package com.penguinds.emu

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.MediaRecorder
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.util.Log
import androidx.annotation.Keep
import androidx.core.content.ContextCompat
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Respaldo nativo basado en Android AudioRecord para teléfonos OEM donde AAudio/OpenSL ES
 * entregan solo ceros o fallan al abrir captura simultánea con audio de juego.
 * Solo se inicia cuando la capa C++ (Oboe) lo solicita explícitamente.
 */
@Keep
object MicCaptureFallback {
    private const val TAG = "PenguinDS-mic"
    private const val ERR_NO_PERMISSION = 1
    private const val ERR_INIT_FAILED = 2
    private const val ERR_RECORD_STATE = 3
    private const val ERR_READ_FAILED = 4

    private val running = AtomicBoolean(false)
    private val routeRestartRequested = AtomicBoolean(false)

    @Volatile
    private var appContext: Context? = null

    @Volatile
    private var workerThread: Thread? = null

    @Volatile
    private var audioDeviceCallback: AudioDeviceCallback? = null

    fun setContext(context: Context) {
        appContext = context.applicationContext
    }

    private fun hasRecordPermission(): Boolean {
        val ctx = appContext ?: return true // Fallback si aún no se inicializó Application
        return ContextCompat.checkSelfPermission(
            ctx,
            Manifest.permission.RECORD_AUDIO,
        ) == PackageManager.PERMISSION_GRANTED
    }

    private fun notifyNative(active: Boolean, errorCode: Int) {
        if (NativeBridge.loadError != null) return
        runCatching { NativeBridge.onMicFallbackStateChanged(active, errorCode) }
    }

    private fun registerDeviceCallback() {
        val ctx = appContext ?: return
        if (audioDeviceCallback != null) return
        val audioManager = ctx.getSystemService(Context.AUDIO_SERVICE) as? AudioManager ?: return
        val cb = object : AudioDeviceCallback() {
            override fun onAudioDevicesAdded(addedDevices: Array<out AudioDeviceInfo>?) {
                if (addedDevices?.any { it.isSource } == true && running.get()) {
                    Log.i(TAG, "Nueva entrada de audio detectada; solicitando reapertura")
                    routeRestartRequested.set(true)
                }
            }

            override fun onAudioDevicesRemoved(removedDevices: Array<out AudioDeviceInfo>?) {
                if (removedDevices?.any { it.isSource } == true && running.get()) {
                    Log.i(TAG, "Entrada de audio desconectada; solicitando reapertura")
                    routeRestartRequested.set(true)
                }
            }
        }
        runCatching {
            audioManager.registerAudioDeviceCallback(cb, Handler(Looper.getMainLooper()))
            audioDeviceCallback = cb
        }
    }

    private fun unregisterDeviceCallback() {
        val cb = audioDeviceCallback ?: return
        audioDeviceCallback = null
        val ctx = appContext ?: return
        val audioManager = ctx.getSystemService(Context.AUDIO_SERVICE) as? AudioManager ?: return
        runCatching { audioManager.unregisterAudioDeviceCallback(cb) }
    }

    @Keep
    @JvmStatic
    fun start() {
        if (!hasRecordPermission()) {
            Log.w(TAG, "AudioRecord fallback omitido: sin permiso RECORD_AUDIO")
            notifyNative(active = false, errorCode = ERR_NO_PERMISSION)
            return
        }
        if (!running.compareAndSet(false, true)) return
        routeRestartRequested.set(false)
        registerDeviceCallback()
        val thread = Thread({ captureLoop() }, "penguinds-mic-ar")
        workerThread = thread
        thread.start()
    }

    @Keep
    @JvmStatic
    fun stop() {
        running.set(false)
        routeRestartRequested.set(false)
        unregisterDeviceCallback()
        val thread = workerThread
        workerThread = null
        if (thread != null && thread !== Thread.currentThread()) {
            runCatching { thread.join(400) }
        }
    }

    @SuppressLint("MissingPermission")
    private fun captureLoop() {
        Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO)
        var exitErrorCode = 0

        try {
            while (running.get()) {
                routeRestartRequested.set(false)
                if (!hasRecordPermission()) {
                    Log.w(TAG, "Permiso RECORD_AUDIO revocado durante captura")
                    exitErrorCode = ERR_NO_PERMISSION
                    break
                }

                val record = openBestAudioRecord()
                if (record == null) {
                    Log.e(TAG, "AudioRecord fallback no pudo inicializarse en ninguna fuente")
                    exitErrorCode = ERR_INIT_FAILED
                    break
                }

                val sampleRate = record.sampleRate
                val chunkFrames = (sampleRate / 50).coerceIn(256, 1024) // ~20 ms por lectura
                val buffer = ShortArray(chunkFrames)
                var loggedSignal = false
                var shouldRestart = false

                try {
                    record.startRecording()
                    if (record.recordingState != AudioRecord.RECORDSTATE_RECORDING) {
                        Log.e(TAG, "AudioRecord fallback no entro en estado RECORDING")
                        exitErrorCode = ERR_RECORD_STATE
                        break
                    }
                    notifyNative(active = true, errorCode = 0)
                    Log.i(TAG, "AudioRecord fallback activo: source=${record.audioSource} rate=$sampleRate Hz")

                    while (running.get()) {
                        if (routeRestartRequested.compareAndSet(true, false)) {
                            shouldRestart = true
                            break
                        }
                        if (!hasRecordPermission()) {
                            exitErrorCode = ERR_NO_PERMISSION
                            break
                        }
                        val read = record.read(buffer, 0, buffer.size)
                        if (read > 0) {
                            if (!loggedSignal) {
                                var peak = 0
                                for (i in 0 until read) {
                                    val mag = kotlin.math.abs(buffer[i].toInt())
                                    if (mag > peak) peak = mag
                                }
                                if (peak > 0) {
                                    loggedSignal = true
                                    Log.i(TAG, "AudioRecord fallback recibio senal (pico=$peak, rate=$sampleRate)")
                                }
                            }
                            NativeBridge.pushMicSamples(buffer, read, sampleRate)
                        } else if (read < 0) {
                            Log.e(TAG, "AudioRecord fallback read error=$read")
                            exitErrorCode = ERR_READ_FAILED
                            break
                        }
                    }
                } finally {
                    runCatching {
                        if (record.recordingState == AudioRecord.RECORDSTATE_RECORDING) {
                            record.stop()
                        }
                    }
                    runCatching { record.release() }
                }

                if (!shouldRestart || exitErrorCode != 0) break
            }
        } catch (error: SecurityException) {
            Log.e(TAG, "AudioRecord fallback denegado por seguridad", error)
            exitErrorCode = ERR_NO_PERMISSION
        } catch (error: Throwable) {
            Log.e(TAG, "AudioRecord fallback fallo", error)
            exitErrorCode = ERR_INIT_FAILED
        } finally {
            running.set(false)
            unregisterDeviceCallback()
            notifyNative(active = false, errorCode = exitErrorCode)
            Log.i(TAG, "AudioRecord fallback detenido (code=$exitErrorCode)")
        }
    }

    @SuppressLint("MissingPermission")
    private fun openBestAudioRecord(): AudioRecord? {
        val sources = buildList {
            add(MediaRecorder.AudioSource.CAMCORDER)
            add(MediaRecorder.AudioSource.MIC)
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.N) {
                add(MediaRecorder.AudioSource.UNPROCESSED)
            }
            add(MediaRecorder.AudioSource.VOICE_RECOGNITION)
            add(MediaRecorder.AudioSource.DEFAULT)
        }.toIntArray()
        val rates = intArrayOf(48000, 44100, 16000)

        for (source in sources) {
            for (rate in rates) {
                val minBuf = AudioRecord.getMinBufferSize(
                    rate,
                    AudioFormat.CHANNEL_IN_MONO,
                    AudioFormat.ENCODING_PCM_16BIT,
                )
                if (minBuf <= 0) continue
                val bufBytes = maxOf(minBuf * 2, rate / 10 * 2)
                val record = runCatching {
                    AudioRecord(
                        source,
                        rate,
                        AudioFormat.CHANNEL_IN_MONO,
                        AudioFormat.ENCODING_PCM_16BIT,
                        bufBytes,
                    )
                }.getOrNull() ?: continue

                if (record.state == AudioRecord.STATE_INITIALIZED) {
                    return record
                }
                runCatching { record.release() }
            }
        }
        return null
    }
}
