/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 */
package com.penguinds.emu

import com.penguinds.emu.data.AudioLatencyMode
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.CapacityBenchmarkRequest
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
    val p50FrameTimeMs: Float = 0f,
    val p99FrameTimeMs: Float = 0f,
    val presentFps: Float = 0f,
    val cpuBusyPercent: Float = 0f,
    val skippedFramesPerSecond: Int = 0,
    val skippedPercent: Float = 0f,
    val totalAudioUnderrunFrames: Long = 0L,
    val audioQueuedFrames: Int = 0,
    val audioXRunCount: Int = -1,
    val currentRssKb: Long = 0L,
    val peakRssKb: Long = 0L,
)

/**
 * Interfaz única entre la UI y el núcleo nativo.
 * Conserva exactamente el flujo JIT ARM64, render por software con hilos y GLES 3.0.
 */
interface EmulatorBridge {
    val isAvailable: Boolean get() = true
    fun getPerformanceSnapshot(): PerformanceSnapshot? = null

    fun init(dataDir: String, useJit: Boolean = true, firmwareUsername: String = PenguinDSSettings.DEFAULT_USERNAME): Boolean
    fun setShaderCacheInfo(cacheDir: String, appVersion: String) {}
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
    fun setMicPermissionGranted(granted: Boolean) {}
    fun getMicStatusCode(): Int = 0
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
    fun getHardwareSummaryJson(thermalStatusHint: Int = -1): String = "{}"
    fun getHardwareSummaryJsonExt(thermalStatusHint: Int, extrasJson: String): String =
        getHardwareSummaryJson(thermalStatusHint)
    fun isEmulationActive(): Boolean = false
    fun capacityRomHash(fd: Int): Long = 0L
    fun capacityCheckGate(
        charging: Boolean,
        batteryPercent: Float,
        batterySaver: Boolean,
        thermalStatus: Int,
        singlePlayerActive: Boolean,
    ): String = "{\"allowed\":false,\"reasonCode\":\"unavailable\"}"
    fun capacityStartBenchmark(request: CapacityBenchmarkRequest): String =
        "{\"ok\":false,\"reasonCode\":\"unavailable\",\"reasonEs\":\"Calibracion no disponible en este build.\",\"reasonEn\":\"Calibration unavailable in this build.\"}"
    fun capacityCancelBenchmark() {}
    fun capacityStopBenchmark() {}
    fun capacityUpdateThermalHint(thermalStatus: Int, headroom: Float, batterySaver: Boolean) {}
    fun capacityGetBenchmarkStatusJson(): String = "{\"running\":false,\"phase\":\"idle\"}"
    fun capacityValidateCalibration(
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
    ): String = "{\"valid\":false,\"reason\":\"sin_calibracion\"}"
    fun capacitySelectGuests(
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
    ): String = "{\"valid\":false,\"measured\":false,\"guests\":2,\"limitingFactor\":8,\"limitingName\":\"uncalibrated\",\"limitingNameEs\":\"calibrando\",\"requiresConfirmation\":false}"
    fun capacityHardwareCsv(extrasJson: String, thermalStatusHint: Int): String = ""
    fun mpStartHost(
        fd: Int,
        romName: String,
        saveDir: String,
        savePath: String,
        guestCount: Int,
        profile: Int,
        delegateAudioSpu: Boolean,
        adaptiveGuestSkip: Boolean,
        allowSaveTransfer: Boolean,
    ): String? = null
    fun mpStopHost() {}
    fun mpIsHostActive(): Boolean = false
    fun mpGetHostStatusJson(): String = "{}"
    fun mpUpdateThermalHint(thermalStatus: Int, headroom: Float) {}
    fun mpDrainSessionEventsJsonl(): String = ""
    fun mpStartDiscovery() {}
    fun mpGetDiscoveredRoomsJson(): String = "[]"
    fun mpConnectClient(
        hostIp: String,
        roomId: Long,
        wantSaveOnLeave: Boolean,
        saveOutputPath: String,
    ): String? = null
    fun mpDisconnectClient(requestSave: Boolean) {}
    fun mpIsClientActive(): Boolean = false
    fun mpGetClientStatusJson(): String = "{}"
    fun stopAndRelease()
}

object NativeEmulatorBridge : EmulatorBridge {
    override val isAvailable: Boolean
        get() = NativeBridge.loadError == null

    override fun init(dataDir: String, useJit: Boolean, firmwareUsername: String): Boolean =
        NativeBridge.init(dataDir, useJit, firmwareUsername)

    override fun setShaderCacheInfo(cacheDir: String, appVersion: String) {
        NativeBridge.setShaderCacheInfo(cacheDir, appVersion)
    }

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
            depth16Bit = config.depth16Bit,
            adaptivePerformance = config.adaptivePerformance,
            keepMainScreenTop = config.keepMainScreenTop,
            includeSavestateSram = config.includeSavestateSram,
            frameSkipMode = config.frameSkipMode.nativeCode,
            maxConsecutiveFrameSkips = config.maxConsecutiveFrameSkips,
            safeFrameSkip = config.safeFrameSkip,
            fastForwardMultiplier = 200,
            fastForwardFrameSkip = true,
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
        NativeBridge.setLowBandwidthRgb565(config.lowBandwidthRgb565)
    }

    override fun getEmuFps(): Float = NativeBridge.getEmuFps()

    override fun getPresentFps(): Float = NativeBridge.getPresentFps()

    override fun setMicPermissionGranted(granted: Boolean) {
        if (isAvailable) NativeBridge.setMicPermissionGranted(granted)
    }

    override fun getMicStatusCode(): Int =
        if (isAvailable) NativeBridge.getMicStatusCode() else 0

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
            p50FrameTimeMs = NativeBridge.getFrameTimeP50Ms(),
            p99FrameTimeMs = NativeBridge.getFrameTimeP99Ms(),
            presentFps = NativeBridge.getPresentFps(),
            cpuBusyPercent = NativeBridge.getCpuBusyPercent(),
            skippedFramesPerSecond = NativeBridge.getLastSecondSkippedFrames(),
            skippedPercent = NativeBridge.getLastSecondSkippedPercent(),
            totalAudioUnderrunFrames = NativeBridge.getTotalAudioUnderrunFrames(),
            audioQueuedFrames = NativeBridge.getAudioQueuedFrames(),
            audioXRunCount = NativeBridge.getAudioXRunCount(),
            currentRssKb = NativeBridge.getCurrentRssKb(),
            peakRssKb = NativeBridge.getPeakRssKb(),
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

    override fun getHardwareSummaryJson(thermalStatusHint: Int): String =
        NativeBridge.getHardwareSummaryJson(thermalStatusHint)

    override fun getHardwareSummaryJsonExt(thermalStatusHint: Int, extrasJson: String): String =
        NativeBridge.getHardwareSummaryJsonExt(thermalStatusHint, extrasJson)

    override fun isEmulationActive(): Boolean = NativeBridge.isEmulationActive()

    override fun capacityRomHash(fd: Int): Long = NativeBridge.capacityRomHash(fd)

    override fun capacityCheckGate(
        charging: Boolean,
        batteryPercent: Float,
        batterySaver: Boolean,
        thermalStatus: Int,
        singlePlayerActive: Boolean,
    ): String = NativeBridge.capacityCheckGate(
        charging, batteryPercent, batterySaver, thermalStatus, singlePlayerActive,
    )

    override fun capacityStartBenchmark(request: CapacityBenchmarkRequest): String =
        NativeBridge.capacityStartBenchmark(
            fd = request.fd,
            romName = request.romName,
            saveDir = request.saveDir,
            userMaxGuests = request.userMaxGuests,
            gameMaxPlayers = request.gameMaxPlayers,
            maxGuests = request.maxGuests,
            netProfile = request.netProfile,
            bitrateKbps = request.bitrateKbps,
            keyframeMs = request.keyframeMs,
            delegateAudioSpu = request.delegateAudioSpu,
            videoFilter = request.videoFilter,
            lowBandwidthRgb565 = request.lowBandwidthRgb565,
            warmupSec = request.warmupSec,
            stepSec = request.stepSec,
            confirmSec = request.confirmSec,
            radioProbeMs = request.radioProbeMs,
            thermalStatusHint = request.thermalStatusHint,
            extrasJson = request.extrasJson,
            batterySaver = request.batterySaver,
            batteryPercent = request.batteryPercent,
            charging = request.charging,
            singlePlayerActive = request.singlePlayerActive,
            thermalHeadroom = request.thermalHeadroom,
            notes = request.notes,
        )

    override fun capacityCancelBenchmark() = NativeBridge.capacityCancelBenchmark()
    override fun capacityStopBenchmark() = NativeBridge.capacityStopBenchmark()

    override fun capacityUpdateThermalHint(
        thermalStatus: Int,
        headroom: Float,
        batterySaver: Boolean,
    ) = NativeBridge.capacityUpdateThermalHint(thermalStatus, headroom, batterySaver)

    override fun capacityGetBenchmarkStatusJson(): String =
        NativeBridge.capacityGetBenchmarkStatusJson()

    override fun capacityValidateCalibration(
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
    ): String = NativeBridge.capacityValidateCalibration(
        recordJson, romHash, videoFilter, netProfile, bitrateKbps, keyframeMs,
        delegateAudioSpu, lowBandwidthRgb565, extrasJson, thermalStatusHint,
    )

    override fun capacitySelectGuests(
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
    ): String = NativeBridge.capacitySelectGuests(
        recordJson, romHash, videoFilter, netProfile, bitrateKbps, keyframeMs,
        delegateAudioSpu, lowBandwidthRgb565, extrasJson, thermalStatusHint,
        userMaxGuests, gameMaxPlayers,
    )

    override fun capacityHardwareCsv(extrasJson: String, thermalStatusHint: Int): String =
        NativeBridge.capacityHardwareCsv(extrasJson, thermalStatusHint)

    override fun mpStartHost(
        fd: Int,
        romName: String,
        saveDir: String,
        savePath: String,
        guestCount: Int,
        profile: Int,
        delegateAudioSpu: Boolean,
        adaptiveGuestSkip: Boolean,
        allowSaveTransfer: Boolean,
    ): String? = NativeBridge.mpStartHost(
        fd, romName, saveDir, savePath, guestCount, profile,
        delegateAudioSpu, adaptiveGuestSkip, allowSaveTransfer,
    )

    override fun mpStopHost() = NativeBridge.mpStopHost()
    override fun mpIsHostActive(): Boolean = NativeBridge.mpIsHostActive()
    override fun mpGetHostStatusJson(): String = NativeBridge.mpGetHostStatusJson()
    override fun mpUpdateThermalHint(thermalStatus: Int, headroom: Float) =
        NativeBridge.mpUpdateThermalHint(thermalStatus, headroom)
    override fun mpDrainSessionEventsJsonl(): String = NativeBridge.mpDrainSessionEventsJsonl()
    override fun mpStartDiscovery() = NativeBridge.mpStartDiscovery()
    override fun mpGetDiscoveredRoomsJson(): String = NativeBridge.mpGetDiscoveredRoomsJson()
    override fun mpConnectClient(
        hostIp: String,
        roomId: Long,
        wantSaveOnLeave: Boolean,
        saveOutputPath: String,
    ): String? = NativeBridge.mpConnectClient(hostIp, roomId, wantSaveOnLeave, saveOutputPath)

    override fun mpDisconnectClient(requestSave: Boolean) = NativeBridge.mpDisconnectClient(requestSave)
    override fun mpIsClientActive(): Boolean = NativeBridge.mpIsClientActive()
    override fun mpGetClientStatusJson(): String = NativeBridge.mpGetClientStatusJson()

    override fun stopAndRelease() {
        NativeBridge.setRenderTarget(null)
        NativeBridge.destroy()
    }
}
