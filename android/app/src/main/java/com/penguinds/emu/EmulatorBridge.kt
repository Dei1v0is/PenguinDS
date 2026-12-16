/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 */
package com.penguinds.emu

import com.penguinds.emu.data.AudioLatencyMode
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.VideoFilterMode
import java.io.File

data class PerformanceSnapshot(
    val emulationSpeedPercent: Float,
    val averageFrameTimeMs: Float,
    val p95FrameTimeMs: Float,
    val activeThreadCount: Int?,
    val audioBufferFrames: Int,
    val audioActive: Boolean,
    val emulationActive: Boolean,
)

/**
 * Interfaz única entre la UI y el núcleo nativo.
 * Conserva exactamente el flujo JIT ARM64, render por software con hilos y GLES 3.0.
 */
interface EmulatorBridge {
    val isAvailable: Boolean get() = true
    fun getPerformanceSnapshot(): PerformanceSnapshot? = null

    fun init(dataDir: String, useJit: Boolean = true, firmwareUsername: String = PenguinDSSettings.DEFAULT_USERNAME): Boolean
    fun loadRom(fd: Int, romName: String, savePath: String): String?
    fun setRenderTarget(target: GameLayout?)
    fun start()
    fun pause()
    fun resume()
    fun reset()
    fun flushSave(): Boolean
    fun saveState(path: String): Boolean
    fun loadState(path: String): Boolean
    fun captureScreenshot(): IntArray?
    fun applySettings(config: PenguinDSConfig, biosManager: BiosManager)
    fun getEmuFps(): Float
    fun getPresentFps(): Float
    fun setButtons(mask: Int)
    fun touch(x: Int, y: Int, down: Boolean)
    fun setScreenRects(
        topL: Float,
        topT: Float,
        topR: Float,
        topB: Float,
        botL: Float,
        botT: Float,
        botR: Float,
        botB: Float,
    )
    fun setFastForward(on: Boolean)
    fun stopAndRelease()
}

object NativeEmulatorBridge : EmulatorBridge {
    override val isAvailable: Boolean
        get() = NativeBridge.loadError == null

    override fun init(dataDir: String, useJit: Boolean, firmwareUsername: String): Boolean =
        NativeBridge.init(dataDir, useJit, firmwareUsername)

    override fun loadRom(fd: Int, romName: String, savePath: String): String? =
        NativeBridge.loadRom(fd, romName, savePath)

    override fun setRenderTarget(target: GameLayout?) {
        NativeBridge.setRenderTarget(target)
    }

    override fun start() = NativeBridge.start()

    override fun pause() = NativeBridge.pause()

    override fun resume() = NativeBridge.resume()

    override fun reset() = NativeBridge.reset()

    override fun flushSave(): Boolean = NativeBridge.flushSave()

    override fun saveState(path: String): Boolean = NativeBridge.saveStateToFile(path)

    override fun loadState(path: String): Boolean = NativeBridge.loadStateFromFile(path)

    override fun captureScreenshot(): IntArray? = NativeBridge.captureScreenshot()

    override fun applySettings(config: PenguinDSConfig, biosManager: BiosManager) {
        val latencyCode = when (config.audioLatency) {
            AudioLatencyMode.LOW -> 0
            AudioLatencyMode.MEDIUM -> 1
            AudioLatencyMode.HIGH -> 2
        }
        NativeBridge.configureEngine(
            useJit = config.useJit,
            threadedRender = config.threadedRender,
            disableEdgeMarking = !config.edgeMarkingEnabled,
            keepMainScreenTop = config.keepMainScreenTop,
            includeSavestateSram = config.includeSavestateSram,
            frameSkipMode = config.frameSkipMode.nativeCode,
            maxConsecutiveFrameSkips = config.maxConsecutiveFrameSkips,
            safeFrameSkip = config.safeFrameSkip,
            fastForwardMultiplier = config.fastForwardMultiplier,
            audioEnabled = config.audioEnabled,
            audioInterpolation = config.audioInterpolation.nativeCode,
            audioBitDepth = config.audioBitDepth.nativeCode,
            audioVolume = config.audioVolume,
            audioLatency = latencyCode,
            micSource = config.micSource.nativeCode,
            syncRtc = config.syncRtc,
            firmwareUsername = config.firmwareUsername,
            firmwareLanguage = config.firmwareLanguage.code,
            firmwareBirthdayMonth = config.firmwareBirthdayMonth,
            firmwareBirthdayDay = config.firmwareBirthdayDay,
            firmwareFavoriteColor = config.firmwareFavoriteColor,
            arm9BiosPath = biosManager.getArm9PathOrNull(config.useCustomBios).orEmpty(),
            arm7BiosPath = biosManager.getArm7PathOrNull(config.useCustomBios).orEmpty(),
            firmwarePath = biosManager.getFirmwarePathOrNull(config.useCustomBios).orEmpty(),
        )
        NativeBridge.setVideoFilterLinear(config.videoFilter == VideoFilterMode.LINEAR)
    }

    override fun getEmuFps(): Float = NativeBridge.getEmuFps()

    override fun getPresentFps(): Float = NativeBridge.getPresentFps()

    override fun getPerformanceSnapshot(): PerformanceSnapshot? {
        if (!isAvailable) return null
        val emuFps = NativeBridge.getEmuFps()
        return PerformanceSnapshot(
            emulationSpeedPercent = emuFps / 59.8261f * 100f,
            averageFrameTimeMs = NativeBridge.getFrameTimeAverageMs(),
            p95FrameTimeMs = NativeBridge.getFrameTimeP95Ms(),
            activeThreadCount = File("/proc/self/task").list()?.size,
            audioBufferFrames = NativeBridge.getAudioBufferFrames(),
            audioActive = NativeBridge.isAudioActive(),
            emulationActive = NativeBridge.isEmulationActive(),
        )
    }

    override fun setButtons(mask: Int) = NativeBridge.setButtons(mask)

    override fun touch(x: Int, y: Int, down: Boolean) = NativeBridge.touch(x, y, down)

    override fun setScreenRects(
        topL: Float,
        topT: Float,
        topR: Float,
        topB: Float,
        botL: Float,
        botT: Float,
        botR: Float,
        botB: Float,
    ) = NativeBridge.setScreenRects(topL, topT, topR, topB, botL, botT, botR, botB)

    override fun setFastForward(on: Boolean) = NativeBridge.setFastForward(on)

    override fun stopAndRelease() {
        NativeBridge.setRenderTarget(null)
        NativeBridge.destroy()
    }
}
