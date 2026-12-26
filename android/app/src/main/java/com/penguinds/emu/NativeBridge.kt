/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 * Modificado por PenguinDS (2026-12-15): opciones de presentacion de pantalla y configuracion del renderer.
 */
package com.penguinds.emu

import android.util.Log

/**
 * Puente hacia C++ (libpenguinds_android.so). Los nombres de las funciones deben coincidir
 * con los de jni_bridge.cpp: Java_com_penguinds_emu_NativeBridge_<nombre>
 */
object NativeBridge {
    val loadError: LinkageError? = try {
        System.loadLibrary("penguinds_android")
        null
    } catch (error: LinkageError) {
        Log.e("PenguinDS", "No se pudo cargar la biblioteca nativa penguinds_android.", error)
        error
    }

    external fun init(dataDir: String, useJit: Boolean, firmwareUsername: String): Boolean

    external fun configureEngine(
        useJit: Boolean,
        threadedRender: Boolean,
        disableEdgeMarking: Boolean,
        depth16Bit: Boolean,
        adaptivePerformance: Boolean,
        keepMainScreenTop: Boolean,
        includeSavestateSram: Boolean,
        frameSkipMode: Int,
        maxConsecutiveFrameSkips: Int,
        safeFrameSkip: Boolean,
        fastForwardMultiplier: Int,
        fastForwardFrameSkip: Boolean,
        audioEnabled: Boolean,
        audioInterpolation: Int,
        audioBitDepth: Int,
        audioVolume: Int,
        audioLatency: Int,
        micSource: Int,
        syncRtc: Boolean,
        firmwareUsername: String,
        firmwareLanguage: Int,
        firmwareBirthdayMonth: Int,
        firmwareBirthdayDay: Int,
        firmwareFavoriteColor: Int,
        arm9BiosPath: String,
        arm7BiosPath: String,
        firmwarePath: String,
    )

    external fun setFirmwareUsername(username: String)
    external fun setVideoFilterLinear(linear: Boolean)
    external fun setLowBandwidthRgb565(enabled: Boolean)
    external fun setShaderCacheInfo(cacheDir: String, appVersion: String)
    external fun setupScreenLayout(
        width: Int,
        height: Int,
        layout: Int,
        rotation: Int,
        sizing: Int,
        gapPx: Int,
        integerScale: Boolean,
        swapScreens: Boolean,
        topAspect: Float,
        bottomAspect: Float,
    )
    external fun getScreenTransforms(): FloatArray?
    external fun setScreenTransforms(transforms: FloatArray)
    external fun setScreenTransformsWithViewport(transforms: FloatArray, baseWidth: Int, baseHeight: Int)
    external fun getTouchCoords(x: Float, y: Float, clamp: Boolean, out: FloatArray): Boolean
    external fun setScreenRects(
        topL: Float,
        topT: Float,
        topR: Float,
        topB: Float,
        botL: Float,
        botT: Float,
        botR: Float,
        botB: Float,
    )
    external fun setAudioVolume(volumePercent: Int)
    external fun setAudioLatency(latencyMode: Int)
    external fun setMicSource(micSource: Int)
    external fun setMicPermissionGranted(granted: Boolean)
    external fun onMicFallbackStateChanged(active: Boolean, errorCode: Int)
    external fun getMicStatusCode(): Int
    external fun pushMicSamples(samples: ShortArray, count: Int, sampleRate: Int)
    external fun getEmuFps(): Float
    external fun getPresentFps(): Float
    external fun getFrameTimeAverageMs(): Float
    external fun getFrameTimeP50Ms(): Float
    external fun getFrameTimeP95Ms(): Float
    external fun getFrameTimeP99Ms(): Float
    external fun getCpuBusyPercent(): Float
    external fun getLastSecondSkippedFrames(): Int
    external fun getLastSecondSkippedPercent(): Float
    external fun getTotalAudioUnderrunFrames(): Long
    external fun getAudioBufferFrames(): Int
    external fun getAudioQueuedFrames(): Int
    external fun getAudioXRunCount(): Int
    external fun getCurrentRssKb(): Long
    external fun getPeakRssKb(): Long
    external fun isAudioActive(): Boolean
    external fun isEmulationActive(): Boolean
    /** @return null si se cargo bien, o un mensaje de error. Toma posesion del fd (lo cierra). */
    external fun loadRom(fd: Int, romName: String, savePath: String): String?

    /** Registra el GameLayout con metodo `requestRender()` para notificar nuevos frames desde C++. */
    external fun setRenderTarget(target: GameLayout?)

    external fun onGlSurfaceCreated()
    external fun onGlSurfaceChanged(width: Int, height: Int)
    external fun onGlDrawFrame()
    external fun requestScreenshotCapture()

    external fun start()
    external fun pause()
    external fun resume()
    external fun reset()
    external fun flushSave(): Boolean
    external fun saveStateToFile(path: String): Boolean
    external fun loadStateFromFile(path: String): Boolean
    external fun captureScreenshot(): IntArray?

    /** Mascara de botones (1 = pulsado), ver [Buttons]. */
    external fun setButtons(mask: Int)

    /** Coordenadas en pixeles de la DS: x 0..255, y 0..191 (pantalla tactil). */
    external fun touch(x: Int, y: Int, down: Boolean)

    external fun setFastForward(on: Boolean)
    external fun getHardwareSummaryJson(thermalStatusHint: Int): String
    external fun getHardwareSummaryJsonExt(thermalStatusHint: Int, extrasJson: String): String
    external fun capacityRomHash(fd: Int): Long
    external fun capacityCheckGate(
        charging: Boolean,
        batteryPercent: Float,
        batterySaver: Boolean,
        thermalStatus: Int,
        singlePlayerActive: Boolean,
    ): String
    external fun capacityStartBenchmark(
        fd: Int,
        romName: String,
        saveDir: String,
        userMaxGuests: Int,
        gameMaxPlayers: Int,
        maxGuests: Int,
        netProfile: Int,
        bitrateKbps: Int,
        keyframeMs: Int,
        delegateAudioSpu: Boolean,
        videoFilter: Int,
        lowBandwidthRgb565: Boolean,
        warmupSec: Int,
        stepSec: Int,
        confirmSec: Int,
        radioProbeMs: Int,
        thermalStatusHint: Int,
        extrasJson: String,
        batterySaver: Boolean,
        batteryPercent: Float,
        charging: Boolean,
        singlePlayerActive: Boolean,
        thermalHeadroom: Float,
        notes: String,
    ): String
    external fun capacityCancelBenchmark()
    external fun capacityStopBenchmark()
    external fun capacityUpdateThermalHint(
        thermalStatus: Int,
        headroom: Float,
        batterySaver: Boolean,
    )
    external fun capacityGetBenchmarkStatusJson(): String
    external fun capacityValidateCalibration(
        recordJson: String,
        romHash: Long,
        videoFilter: Int,
        netProfile: Int,
        bitrateKbps: Int,
        keyframeMs: Int,
        delegateAudioSpu: Boolean,
        lowBandwidthRgb565: Boolean,
        extrasJson: String,
        thermalStatusHint: Int,
    ): String
    external fun capacitySelectGuests(
        recordJson: String,
        romHash: Long,
        videoFilter: Int,
        netProfile: Int,
        bitrateKbps: Int,
        keyframeMs: Int,
        delegateAudioSpu: Boolean,
        lowBandwidthRgb565: Boolean,
        extrasJson: String,
        thermalStatusHint: Int,
        userMaxGuests: Int,
        gameMaxPlayers: Int,
    ): String
    external fun capacityHardwareCsv(extrasJson: String, thermalStatusHint: Int): String
    external fun mpStartHost(
        fd: Int,
        romName: String,
        saveDir: String,
        savePath: String,
        guestCount: Int,
        profile: Int,
        delegateAudioSpu: Boolean,
        adaptiveGuestSkip: Boolean,
        allowSaveTransfer: Boolean,
    ): String?
    external fun mpStopHost()
    external fun mpIsHostActive(): Boolean
    external fun mpGetHostStatusJson(): String
    external fun mpUpdateThermalHint(thermalStatus: Int, headroom: Float)
    external fun mpDrainSessionEventsJsonl(): String
    external fun mpStartDiscovery()
    external fun mpGetDiscoveredRoomsJson(): String
    external fun mpConnectClient(
        hostIp: String,
        roomId: Long,
        wantSaveOnLeave: Boolean,
        saveOutputPath: String,
    ): String?
    external fun mpDisconnectClient(requestSave: Boolean)
    external fun mpIsClientActive(): Boolean
    external fun mpGetClientStatusJson(): String
    external fun diagSetEnabled(enabled: Boolean)
    external fun diagInstallCrashHandler(crashLogPath: String): Boolean
    external fun diagRecordEvent(kind: Int, code: Int, tag: String, detail: String)
    external fun diagDrainEventsJsonl(): String
    external fun diagGetGpuInfoJson(): String
    external fun diagGetSnapshotJson(): String
    external fun destroy()
}

/** Mismo orden que el registro KEYINPUT de la DS (y que penguinds::Button en C++). */
object ScreenLayoutOptions {
    const val NATURAL = 0
    const val VERTICAL = 1
    const val HORIZONTAL = 2
    const val HYBRID = 3
    const val SINGLE_SCREEN = 4

    const val ROTATION_0 = 0
    const val ROTATION_90 = 1
    const val ROTATION_180 = 2
    const val ROTATION_270 = 3

    const val EVEN = 0
    const val EMPHASIZE_TOP = 1
    const val EMPHASIZE_BOTTOM = 2
    const val AUTO = 3
}

object Buttons {
    const val A = 1 shl 0
    const val B = 1 shl 1
    const val SELECT = 1 shl 2
    const val START = 1 shl 3
    const val RIGHT = 1 shl 4
    const val LEFT = 1 shl 5
    const val UP = 1 shl 6
    const val DOWN = 1 shl 7
    const val R = 1 shl 8
    const val L = 1 shl 9
    const val X = 1 shl 10
    const val Y = 1 shl 11
}
