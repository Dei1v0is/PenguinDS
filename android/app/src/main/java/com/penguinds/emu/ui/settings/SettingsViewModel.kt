package com.penguinds.emu.ui.settings

import android.app.Application
import android.content.Intent
import android.net.Uri
import android.os.PowerManager
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.penguinds.emu.EmulatorBridge
import com.penguinds.emu.NativeEmulatorBridge
import com.penguinds.emu.PerformanceSnapshot
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.AudioInterpolationMode
import com.penguinds.emu.data.AudioBitDepthMode
import com.penguinds.emu.data.AudioLatencyMode
import com.penguinds.emu.data.BiosFileKind
import com.penguinds.emu.data.BiosImportResult
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.ControllerSkin
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.data.FirmwareLanguage
import com.penguinds.emu.data.FrameSkipMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.MultiplayerCapacitySettings
import com.penguinds.emu.data.MultiplayerJsonParser
import com.penguinds.emu.data.MultiplayerNetProfile
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.MultiplayerRole
import com.penguinds.emu.data.HardwareSummary
import com.penguinds.emu.data.BenchmarkStatusSnapshot
import com.penguinds.emu.data.CalibrationValidation
import com.penguinds.emu.data.CapacityBenchmarkRequest
import com.penguinds.emu.data.CapacityGateResult
import com.penguinds.emu.data.CapacitySelectionSnapshot
import com.penguinds.emu.data.CapacityStartResult
import com.penguinds.emu.data.RomCache
import com.penguinds.emu.data.RendererCapabilityProbe
import com.penguinds.emu.data.SaveCoordinator
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.ScreenAspect
import com.penguinds.emu.data.ScreenRotation
import com.penguinds.emu.data.ScreenSizing
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.ThemeMode
import com.penguinds.emu.data.TouchControlsLayout
import com.penguinds.emu.data.TouchLayoutProfile
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.withContext
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

/**
 * Subconjunto de ajustes que realmente afectan al core/audio nativo.
 * Evita llamadas JNI y reinicios de audio cuando solo cambian ajustes de UI (tema, opacidad, layout, etc.).
 */
data class EngineSettingsSnapshot(
    val useJit: Boolean,
    val threadedRender: Boolean,
    val edgeMarkingEnabled: Boolean,
    val depth16Bit: Boolean,
    val lowBandwidthRgb565: Boolean,
    val adaptivePerformance: Boolean,
    val keepMainScreenTop: Boolean,
    val includeSavestateSram: Boolean,
    val frameSkipMode: FrameSkipMode,
    val maxConsecutiveFrameSkips: Int,
    val safeFrameSkip: Boolean,
    val audioEnabled: Boolean,
    val audioInterpolation: AudioInterpolationMode,
    val audioBitDepth: AudioBitDepthMode,
    val audioVolume: Int,
    val audioLatency: AudioLatencyMode,
    val micSource: MicSourceMode,
    val syncRtc: Boolean,
    val firmwareUsername: String,
    val firmwareLanguage: FirmwareLanguage,
    val firmwareBirthdayMonth: Int,
    val firmwareBirthdayDay: Int,
    val firmwareFavoriteColor: Int,
    val useCustomBios: Boolean,
    val videoFilter: VideoFilterMode,
) {
    companion object {
        fun from(config: PenguinDSConfig): EngineSettingsSnapshot = EngineSettingsSnapshot(
            useJit = config.useJit,
            threadedRender = config.threadedRender,
            edgeMarkingEnabled = config.edgeMarkingEnabled,
            depth16Bit = config.depth16Bit,
            lowBandwidthRgb565 = config.lowBandwidthRgb565,
            adaptivePerformance = config.adaptivePerformance,
            keepMainScreenTop = config.keepMainScreenTop,
            includeSavestateSram = config.includeSavestateSram,
            frameSkipMode = config.frameSkipMode,
            maxConsecutiveFrameSkips = config.maxConsecutiveFrameSkips,
            safeFrameSkip = config.safeFrameSkip,
            audioEnabled = config.audioEnabled,
            audioInterpolation = config.audioInterpolation,
            audioBitDepth = config.audioBitDepth,
            audioVolume = config.audioVolume,
            audioLatency = config.audioLatency,
            micSource = config.micSource,
            syncRtc = config.syncRtc,
            firmwareUsername = config.firmwareUsername,
            firmwareLanguage = config.firmwareLanguage,
            firmwareBirthdayMonth = config.firmwareBirthdayMonth,
            firmwareBirthdayDay = config.firmwareBirthdayDay,
            firmwareFavoriteColor = config.firmwareFavoriteColor,
            useCustomBios = config.useCustomBios,
            videoFilter = config.videoFilter,
        )
    }
}

sealed interface SettingsMessage {
    data object IconCacheCleared : SettingsMessage
    data object BiosImported : SettingsMessage
    data class BiosInvalidSize(val actualBytes: Long, val expectedSizes: Set<Long>) : SettingsMessage
    data object BiosImportFailed : SettingsMessage
    data object KeyMappingsReset : SettingsMessage
    data object LowEndPresetApplied : SettingsMessage
    data object TouchLayoutRecentered : SettingsMessage
}

class SettingsViewModel(
    application: Application,
    private val bridge: EmulatorBridge,
) : AndroidViewModel(application) {

    constructor(application: Application) : this(application, NativeEmulatorBridge)

    private val preferences = AppPreferences(application)
    val biosManager = BiosManager(application)
    private val romCache = RomCache(application)
    private val saveCoordinator = SaveCoordinator(application)
    val config: StateFlow<PenguinDSConfig> = preferences.config
        .stateIn(
            scope = viewModelScope,
            started = SharingStarted.Eagerly,
            initialValue = PenguinDSConfig(),
        )

    private val _isConfigLoaded = MutableStateFlow(false)
    val isConfigLoaded: StateFlow<Boolean> = _isConfigLoaded.asStateFlow()

    private val _biosStatus = MutableStateFlow(biosManager.getStatus())
    val biosStatus: StateFlow<CustomBiosStatus> = _biosStatus.asStateFlow()

    private val _activeGameKey = MutableStateFlow<String?>(null)

    private val _messages = MutableSharedFlow<SettingsMessage>()
    val messages: SharedFlow<SettingsMessage> = _messages.asSharedFlow()

    val isSustainedPerformanceSupported: Boolean = runCatching {
        val pm = application.getSystemService(PowerManager::class.java)
        pm?.isSustainedPerformanceModeSupported == true
    }.getOrDefault(false)

    val defaultSavesPath: String = saveCoordinator.getDefaultSavesPath()
    val defaultStatesPath: String = saveCoordinator.getDefaultStatesPath()

    init {
        viewModelScope.launch(Dispatchers.IO) {
            if (NativeEmulatorBridge.isAvailable) {
                val appVersion = runCatching {
                    application.packageManager.getPackageInfo(application.packageName, 0).versionName.orEmpty()
                }.getOrDefault("")
                bridge.setShaderCacheInfo(
                    cacheDir = "${application.cacheDir.absolutePath}/shader_cache",
                    appVersion = appVersion,
                )
                RendererCapabilityProbe.logDeviceCapabilities()
            }
        }
        viewModelScope.launch {
            preferences.migrateLegacySettings()
            preferences.applyLowEndDefaultsIfNeeded()
            combine(
                preferences.config,
                _activeGameKey,
                _biosStatus,
            ) { latestConfig, activeKey, bios ->
                val effective = latestConfig.withGameProfile(activeKey?.let { latestConfig.gameProfiles[it] })
                Triple(EngineSettingsSnapshot.from(effective), bios, effective)
            }
                .distinctUntilChanged { old, new ->
                    old.first == new.first && old.second == new.second
                }
                .collect { (_, _, effective) ->
                    if (bridge.isAvailable) {
                        bridge.applySettings(effective, biosManager)
                    }
                    _isConfigLoaded.value = true
                }
        }
    }

    fun setThemeMode(mode: ThemeMode) = launchUpdate {
        preferences.setThemeMode(mode)
    }

    fun setMpRole(role: MultiplayerRole) = launchUpdate {
        preferences.setMpRole(role)
    }

    fun setMpGuestCount(count: Int) = launchUpdate {
        preferences.setMpGuestCount(count)
    }

    fun setMpNetProfile(profile: MultiplayerNetProfile) = launchUpdate {
        preferences.setMpNetProfile(profile)
    }

    fun setMpDelegateAudioSpu(enabled: Boolean) = launchUpdate {
        preferences.setMpDelegateAudioSpu(enabled)
    }

    fun setMpAdaptiveGuestSkip(enabled: Boolean) = launchUpdate {
        preferences.setMpAdaptiveGuestSkip(enabled)
    }

    fun setMpAllowSaveTransfer(enabled: Boolean) = launchUpdate {
        preferences.setMpAllowSaveTransfer(enabled)
    }

    fun setMpWantSaveOnLeave(enabled: Boolean) = launchUpdate {
        preferences.setMpWantSaveOnLeave(enabled)
    }

    fun setMpLastHostIp(ip: String) = launchUpdate {
        preferences.setMpLastHostIp(ip)
    }

    fun setMpLastRom(uri: String?, name: String?) = launchUpdate {
        preferences.setMpLastRom(uri, name)
    }

    suspend fun loadHardwareSummary(): HardwareSummary = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) {
            return@withContext HardwareSummary()
        }
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(getApplication())
        val extras = runCatching {
            MultiplayerPlatformHelper.collectHardwareProbe(getApplication())
        }.getOrDefault("{}")
        val raw = runCatching {
            bridge.getHardwareSummaryJsonExt(hint, extras)
        }.getOrDefault("{}")
        MultiplayerJsonParser.parseHardware(raw)
    }

    private fun videoFilterCode(config: PenguinDSConfig): Int =
        MultiplayerCapacitySettings.videoFilterCode(config.videoFilter)

    private fun bitrateKbpsFor(profile: MultiplayerNetProfile): Int =
        MultiplayerCapacitySettings.bitrateKbps(profile)

    private suspend fun collectExtras(): String = runCatching {
        MultiplayerPlatformHelper.collectHardwareProbe(getApplication())
    }.getOrDefault("{}")

    private suspend fun romHashFor(uriString: String?): Long {
        if (uriString.isNullOrBlank()) return 0L
        if (!bridge.isAvailable) return 0L
        return runCatching {
            getApplication<Application>().contentResolver
                .openFileDescriptor(Uri.parse(uriString), "r")
                ?.use { pfd -> bridge.capacityRomHash(pfd.fd) } ?: 0L
        }.getOrDefault(0L)
    }

    suspend fun validateCalibration(
        config: PenguinDSConfig = this.config.value,
    ): CalibrationValidation = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) return@withContext CalibrationValidation()
        val extras = collectExtras()
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(getApplication())
        val hash = romHashFor(config.mpLastRomUri)
        val raw = runCatching {
            bridge.capacityValidateCalibration(
                recordJson = config.mpCalibrationRecordJson.orEmpty(),
                romHash = hash,
                videoFilter = videoFilterCode(config),
                netProfile = config.mpNetProfile.nativeCode,
                bitrateKbps = bitrateKbpsFor(config.mpNetProfile),
                keyframeMs = config.mpNetProfile.keyframeMs,
                delegateAudioSpu = config.mpDelegateAudioSpu,
                lowBandwidthRgb565 = config.lowBandwidthRgb565,
                extrasJson = extras,
                thermalStatusHint = hint,
            )
        }.getOrDefault("{}")
        MultiplayerJsonParser.parseCalibrationValidation(raw)
    }

    suspend fun loadCapacitySelection(
        config: PenguinDSConfig = this.config.value,
    ): CapacitySelectionSnapshot = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) return@withContext CapacitySelectionSnapshot()
        val extras = collectExtras()
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(getApplication())
        val hash = romHashFor(config.mpLastRomUri)
        val raw = runCatching {
            bridge.capacitySelectGuests(
                recordJson = config.mpCalibrationRecordJson.orEmpty(),
                romHash = hash,
                videoFilter = videoFilterCode(config),
                netProfile = config.mpNetProfile.nativeCode,
                bitrateKbps = bitrateKbpsFor(config.mpNetProfile),
                keyframeMs = config.mpNetProfile.keyframeMs,
                delegateAudioSpu = config.mpDelegateAudioSpu,
                lowBandwidthRgb565 = config.lowBandwidthRgb565,
                extrasJson = extras,
                thermalStatusHint = hint,
                userMaxGuests = config.mpGuestCount,
                gameMaxPlayers = 8,
            )
        }.getOrDefault("{}")
        MultiplayerJsonParser.parseCapacitySelection(raw)
    }

    suspend fun checkCalibrationGate(): CapacityGateResult = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) {
            return@withContext CapacityGateResult(
                allowed = false,
                reasonCode = "unavailable",
                reasonEs = "Calibracion no disponible en este build.",
                reasonEn = "Calibration unavailable in this build.",
            )
        }
        val app = getApplication<Application>()
        val (batteryPercent, charging) = MultiplayerPlatformHelper.readBatteryStatus(app)
        val batterySaver = runCatching {
            app.getSystemService(PowerManager::class.java)?.isPowerSaveMode == true
        }.getOrDefault(false)
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(app)
        val active = bridge.isEmulationActive() ||
            runCatching { bridge.mpIsHostActive() }.getOrDefault(false) ||
            runCatching { bridge.mpIsClientActive() }.getOrDefault(false)
        val raw = runCatching {
            bridge.capacityCheckGate(charging, batteryPercent, batterySaver, hint, active)
        }.getOrDefault("{}")
        MultiplayerJsonParser.parseGateResult(raw)
    }

    suspend fun startCalibration(): CapacityStartResult = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) {
            return@withContext CapacityStartResult(
                ok = false,
                reasonCode = "unavailable",
                reasonEs = "Calibracion no disponible en este build.",
                reasonEn = "Calibration unavailable in this build.",
            )
        }
        val cfg = config.value
        if (cfg.mpLastRomUri.isNullOrBlank()) {
            return@withContext CapacityStartResult(
                ok = false,
                reasonCode = "no_rom",
                reasonEs = "Elige una ROM antes de calibrar.",
                reasonEn = "Choose a ROM before calibrating.",
            )
        }
        val gate = checkCalibrationGate()
        if (!gate.allowed) {
            return@withContext CapacityStartResult(
                ok = false,
                reasonCode = gate.reasonCode,
                reasonEs = gate.reasonEs,
                reasonEn = gate.reasonEn,
            )
        }
        val app = getApplication<Application>()
        val (batteryPercent, charging) = MultiplayerPlatformHelper.readBatteryStatus(app)
        val batterySaver = runCatching {
            app.getSystemService(PowerManager::class.java)?.isPowerSaveMode == true
        }.getOrDefault(false)
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(app)
        val headroom = MultiplayerPlatformHelper.readThermalHeadroom(app)
        val extras = collectExtras()
        val pfd = runCatching {
            app.contentResolver.openFileDescriptor(Uri.parse(cfg.mpLastRomUri), "r")
        }.getOrNull()
        if (pfd == null) {
            return@withContext CapacityStartResult(
                ok = false,
                reasonCode = "rom_open",
                reasonEs = "No se pudo abrir la ROM seleccionada.",
                reasonEn = "Could not open the selected ROM.",
            )
        }
        // El fd se transfiere al nativo (que lo cierra); detachFd evita doble cierre.
        val fd = pfd.detachFd()
        pfd.close()
        val singlePlayerActive = bridge.isEmulationActive() ||
            runCatching { bridge.mpIsHostActive() }.getOrDefault(false) ||
            runCatching { bridge.mpIsClientActive() }.getOrDefault(false)
        val request = CapacityBenchmarkRequest(
            fd = fd,
            romName = cfg.mpLastRomName.orEmpty().ifBlank { "game.nds" },
            saveDir = defaultSavesPath,
            userMaxGuests = cfg.mpGuestCount.coerceIn(1, 7),
            gameMaxPlayers = 8,
            maxGuests = 7,
            netProfile = cfg.mpNetProfile.nativeCode,
            bitrateKbps = bitrateKbpsFor(cfg.mpNetProfile),
            keyframeMs = cfg.mpNetProfile.keyframeMs,
            delegateAudioSpu = cfg.mpDelegateAudioSpu,
            videoFilter = videoFilterCode(cfg),
            lowBandwidthRgb565 = cfg.lowBandwidthRgb565,
            warmupSec = -1,
            stepSec = -1,
            confirmSec = -1,
            radioProbeMs = -1,
            thermalStatusHint = hint,
            extrasJson = extras,
            batterySaver = batterySaver,
            batteryPercent = batteryPercent,
            charging = charging,
            singlePlayerActive = singlePlayerActive,
            thermalHeadroom = headroom,
            notes = "rom=" + cfg.mpLastRomName.orEmpty(),
        )
        val raw = runCatching { bridge.capacityStartBenchmark(request) }.getOrDefault("{}")
        MultiplayerJsonParser.parseStartResult(raw)
    }

    @Volatile
    private var lastPersistedCalibrationRecord: String? = null

    suspend fun pollBenchmarkStatus(): BenchmarkStatusSnapshot = withContext(Dispatchers.IO) {
        if (!bridge.isAvailable) return@withContext BenchmarkStatusSnapshot()
        val app = getApplication<Application>()
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(app)
        val headroom = MultiplayerPlatformHelper.readThermalHeadroom(app)
        val batterySaver = runCatching {
            app.getSystemService(PowerManager::class.java)?.isPowerSaveMode == true
        }.getOrDefault(false)
        runCatching { bridge.capacityUpdateThermalHint(hint, headroom, batterySaver) }
        val raw = runCatching { bridge.capacityGetBenchmarkStatusJson() }.getOrDefault("{}")
        val status = MultiplayerJsonParser.parseBenchmarkStatus(raw)
        if (status.done && status.recordJson.isNotBlank() &&
            status.recordJson != lastPersistedCalibrationRecord
        ) {
            lastPersistedCalibrationRecord = status.recordJson
            preferences.setMpCalibrationRecord(status.recordJson)
        }
        status
    }

    fun cancelCalibration() {
        if (bridge.isAvailable) runCatching { bridge.capacityCancelBenchmark() }
    }

    fun stopCalibration() {
        if (bridge.isAvailable) runCatching { bridge.capacityStopBenchmark() }
    }

    suspend fun buildDiagnosticsJson(): String = withContext(Dispatchers.IO) {
        val cfg = config.value
        val app = getApplication<Application>()
        val extras = collectExtras()
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(app)
        val hash = romHashFor(cfg.mpLastRomUri)
        val hwRaw = runCatching { bridge.getHardwareSummaryJsonExt(hint, extras) }.getOrDefault("{}")
        val validationRaw = runCatching {
            bridge.capacityValidateCalibration(
                recordJson = cfg.mpCalibrationRecordJson.orEmpty(),
                romHash = hash,
                videoFilter = videoFilterCode(cfg),
                netProfile = cfg.mpNetProfile.nativeCode,
                bitrateKbps = bitrateKbpsFor(cfg.mpNetProfile),
                keyframeMs = cfg.mpNetProfile.keyframeMs,
                delegateAudioSpu = cfg.mpDelegateAudioSpu,
                lowBandwidthRgb565 = cfg.lowBandwidthRgb565,
                extrasJson = extras,
                thermalStatusHint = hint,
            )
        }.getOrDefault("{}")
        val selectionRaw = runCatching {
            bridge.capacitySelectGuests(
                recordJson = cfg.mpCalibrationRecordJson.orEmpty(),
                romHash = hash,
                videoFilter = videoFilterCode(cfg),
                netProfile = cfg.mpNetProfile.nativeCode,
                bitrateKbps = bitrateKbpsFor(cfg.mpNetProfile),
                keyframeMs = cfg.mpNetProfile.keyframeMs,
                delegateAudioSpu = cfg.mpDelegateAudioSpu,
                lowBandwidthRgb565 = cfg.lowBandwidthRgb565,
                extrasJson = extras,
                thermalStatusHint = hint,
                userMaxGuests = cfg.mpGuestCount,
                gameMaxPlayers = 8,
            )
        }.getOrDefault("{}")
        val benchmarkRaw = runCatching { bridge.capacityGetBenchmarkStatusJson() }.getOrDefault("{}")
        val appVersion = runCatching {
            app.packageManager.getPackageInfo(app.packageName, 0).versionName.orEmpty()
        }.getOrDefault("")
        val root = org.json.JSONObject()
        root.put("generatedAtMs", System.currentTimeMillis())
        root.put("appVersion", appVersion)
        root.put("hardware", org.json.JSONObject(hwRaw))
        root.put("calibrationRecord", cfg.mpCalibrationRecordJson?.takeIf { it.isNotBlank() }
            ?.let { runCatching { org.json.JSONObject(it) }.getOrNull() } ?: org.json.JSONObject.NULL)
        root.put("calibrationValidation", org.json.JSONObject(validationRaw))
        root.put("selection", org.json.JSONObject(selectionRaw))
        root.put("benchmarkStatus", org.json.JSONObject(benchmarkRaw))
        val events = org.json.JSONArray()
        cfg.mpSessionEventsJsonl.lineSequence().filter { it.isNotBlank() }.forEach { line ->
            runCatching { org.json.JSONObject(line) }.getOrNull()?.let { events.put(it) }
        }
        root.put("sessionEvents", events)
        val cfgObj = org.json.JSONObject()
        cfgObj.put("mpGuestCount", cfg.mpGuestCount)
        cfgObj.put("mpNetProfile", cfg.mpNetProfile.nativeCode)
        cfgObj.put("mpDelegateAudioSpu", cfg.mpDelegateAudioSpu)
        cfgObj.put("mpAdaptiveGuestSkip", cfg.mpAdaptiveGuestSkip)
        cfgObj.put("mpAllowSaveTransfer", cfg.mpAllowSaveTransfer)
        cfgObj.put("videoFilter", cfg.videoFilter.name)
        cfgObj.put("lowBandwidthRgb565", cfg.lowBandwidthRgb565)
        cfgObj.put("threadedRender", cfg.threadedRender)
        cfgObj.put("depth16Bit", cfg.depth16Bit)
        cfgObj.put("frameSkipMode", cfg.frameSkipMode.name)
        cfgObj.put("maxConsecutiveFrameSkips", cfg.maxConsecutiveFrameSkips)
        cfgObj.put("adaptivePerformance", cfg.adaptivePerformance)
        cfgObj.put("useJit", cfg.useJit)
        cfgObj.put("romName", cfg.mpLastRomName.orEmpty())
        root.put("config", cfgObj)
        val json = root.toString(2)
        preferences.setMpDiagnosticsJson(json)
        json
    }

    suspend fun buildDiagnosticsCsv(): String = withContext(Dispatchers.IO) {
        val app = getApplication<Application>()
        val extras = collectExtras()
        val hint = MultiplayerPlatformHelper.readThermalStatusHint(app)
        val hardwareCsv = runCatching { bridge.capacityHardwareCsv(extras, hint) }.getOrDefault("")
        val cfg = config.value
        val eventsCsv = StringBuilder()
        eventsCsv.append("\ntimestamp_ms,event,bitrate_kbps,resolution_level,accept_joins,guest_slot,min_fps,frame_p95_ms,thermal_status,encoder_queue,latency_ms,loss_percent,active_guests\n")
        cfg.mpSessionEventsJsonl.lineSequence().filter { it.isNotBlank() }.forEach { line ->
            runCatching {
                val o = org.json.JSONObject(line)
                eventsCsv.append(o.optLong("tsMs", 0L)).append(',')
                eventsCsv.append(o.optString("kind", "")).append(',')
                eventsCsv.append(o.optInt("bitrateKbps", 0)).append(',')
                eventsCsv.append(o.optInt("resolutionLevel", 0)).append(',')
                eventsCsv.append(if (o.optBoolean("acceptJoins", true)) 1 else 0).append(',')
                eventsCsv.append(o.optInt("guestSlot", 0)).append(',')
                eventsCsv.append(o.optDouble("minFps", 0.0)).append(',')
                eventsCsv.append(o.optDouble("frameP95Ms", 0.0)).append(',')
                eventsCsv.append(o.optInt("thermalStatus", 0)).append(',')
                eventsCsv.append(o.optInt("encoderQueue", 0)).append(',')
                eventsCsv.append(o.optDouble("latencyMs", 0.0)).append(',')
                eventsCsv.append(o.optDouble("lossPercent", 0.0)).append(',')
                eventsCsv.append(o.optInt("activeGuests", 0)).append('\n')
            }
        }
        val csv = hardwareCsv + eventsCsv.toString()
        preferences.setMpDiagnosticsJson(csv)
        csv
    }

    fun getBridge(): EmulatorBridge = bridge

    fun setReceiveUpdates(enabled: Boolean) = launchUpdate {
        preferences.setReceiveUpdates(enabled)
    }

    suspend fun claimDailyUpdateCheck(nowMillis: Long = System.currentTimeMillis()): Boolean =
        preferences.claimDailyUpdateCheck(nowMillis)

    fun setSustainedPerformanceMode(enabled: Boolean) = launchUpdate {
        preferences.setSustainedPerformanceMode(enabled)
    }

    fun onRomDirectoryPicked(uri: Uri?) {
        if (uri == null) return
        persistTreePermission(uri)
        launchUpdate { preferences.setRomDirectoryUri(uri.toString()) }
    }

    fun clearIconCache(onAfterClear: () -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            romCache.clearAll()
            _messages.emit(SettingsMessage.IconCacheCleared)
            onAfterClear()
        }
    }

    fun setUseRomFolderForSaves(enabled: Boolean) = launchUpdate {
        preferences.setUseRomFolderForSaves(enabled)
    }

    fun setConfirmSavestateOverwrite(enabled: Boolean) = launchUpdate {
        preferences.setConfirmSavestateOverwrite(enabled)
    }

    fun setConfirmSavestateLoad(enabled: Boolean) = launchUpdate {
        preferences.setConfirmSavestateLoad(enabled)
    }

    fun setIncludeSavestateSram(enabled: Boolean) = launchUpdate {
        preferences.setIncludeSavestateSram(enabled)
    }

    fun onSaveDirectoryPicked(uri: Uri?) {
        if (uri == null) return
        persistTreePermission(uri)
        launchUpdate { preferences.setSaveDirectoryUri(uri.toString()) }
    }

    fun clearCustomSaveDirectory() = launchUpdate {
        preferences.setSaveDirectoryUri(null)
    }

    fun onSavestateDirectoryPicked(uri: Uri?) {
        if (uri == null) return
        persistTreePermission(uri)
        launchUpdate { preferences.setSavestateDirectoryUri(uri.toString()) }
    }

    fun clearCustomSavestateDirectory() = launchUpdate {
        preferences.setSavestateDirectoryUri(null)
    }

    fun setFirmwareUsername(name: String) = launchUpdate {
        preferences.setFirmwareUsername(name)
    }

    fun setFirmwareLanguage(language: FirmwareLanguage) = launchUpdate {
        preferences.setFirmwareLanguage(language)
    }

    fun setFirmwareBirthday(month: Int, day: Int) = launchUpdate {
        preferences.setFirmwareBirthday(month, day)
    }

    fun setFirmwareFavoriteColor(colorIndex: Int) = launchUpdate {
        preferences.setFirmwareFavoriteColor(colorIndex)
    }

    fun setUseCustomBios(enabled: Boolean) = launchUpdate {
        preferences.setUseCustomBios(enabled)
    }

    fun importBiosFile(kind: BiosFileKind, uri: Uri?) {
        if (uri == null) return
        viewModelScope.launch {
            when (val res = biosManager.importFile(kind, uri)) {
                BiosImportResult.Success -> {
                    _biosStatus.value = biosManager.getStatus()
                    _messages.emit(SettingsMessage.BiosImported)
                }

                is BiosImportResult.InvalidSize -> {
                    _messages.emit(SettingsMessage.BiosInvalidSize(res.actualBytes, res.expectedSizes))
                }

                BiosImportResult.ReadFailed -> {
                    _messages.emit(SettingsMessage.BiosImportFailed)
                }
            }
        }
    }

    fun clearBiosFile(kind: BiosFileKind) {
        viewModelScope.launch {
            biosManager.clearFile(kind)
            _biosStatus.value = biosManager.getStatus()
        }
    }

    fun setUseJit(enabled: Boolean) = launchUpdate {
        preferences.setUseJit(enabled)
    }

    fun setSyncRtc(enabled: Boolean) = launchUpdate {
        preferences.setSyncRtc(enabled)
    }

    fun setThreadedRender(enabled: Boolean) = launchUpdate {
        preferences.setThreadedRender(enabled)
    }

    fun setEdgeMarkingEnabled(enabled: Boolean) = launchUpdate {
        preferences.setEdgeMarkingEnabled(enabled)
    }

    fun setDepth16Bit(enabled: Boolean) = launchUpdate {
        preferences.setDepth16Bit(enabled)
    }

    fun setLowBandwidthRgb565(enabled: Boolean) = launchUpdate {
        preferences.setLowBandwidthRgb565(enabled)
    }

    fun setAdaptivePerformance(enabled: Boolean) = launchUpdate {
        preferences.setAdaptivePerformance(enabled)
    }

    fun setFrameSkipMode(mode: FrameSkipMode) = launchUpdate {
        preferences.setFrameSkipMode(mode)
    }

    fun setMaxConsecutiveFrameSkips(count: Int) = launchUpdate {
        preferences.setMaxConsecutiveFrameSkips(count)
    }

    fun setSafeFrameSkip(enabled: Boolean) = launchUpdate {
        preferences.setSafeFrameSkip(enabled)
    }

    fun applyLowEndPreset() = launchUpdate {
        preferences.applyLowEndPreset()
        _messages.emit(SettingsMessage.LowEndPresetApplied)
    }

    fun setActiveGameKey(gameKey: String?) {
        _activeGameKey.value = gameKey?.takeIf { it.isNotBlank() }
    }

    fun setGameProfile(gameKey: String, profile: com.penguinds.emu.data.GameProfile?) = launchUpdate {
        preferences.setGameProfile(gameKey, profile)
    }

    fun setVideoFilter(filter: VideoFilterMode) = launchUpdate {
        preferences.setVideoFilter(filter)
    }

    fun setShowFpsCounter(show: Boolean) = launchUpdate {
        preferences.setShowFpsCounter(show)
    }

    fun setFpsPosition(position: FpsCounterPosition) = launchUpdate {
        preferences.setFpsPosition(position)
    }

    fun setScreenArrangement(arrangement: ScreenArrangement) = launchUpdate {
        preferences.setScreenArrangement(arrangement)
    }

    fun setKeepMainScreenTop(enabled: Boolean) = launchUpdate {
        preferences.setKeepMainScreenTop(enabled)
    }

    fun setScreenRotation(rotation: ScreenRotation) = launchUpdate {
        preferences.setScreenRotation(rotation)
    }

    fun setScreenSizing(sizing: ScreenSizing) = launchUpdate {
        preferences.setScreenSizing(sizing)
    }

    fun setScreenGapPx(gapPx: Int) = launchUpdate {
        preferences.setScreenGapPx(gapPx)
    }

    fun setIntegerScreenScale(enabled: Boolean) = launchUpdate {
        preferences.setIntegerScreenScale(enabled)
    }

    fun setScreenAspect(isTop: Boolean, aspect: ScreenAspect) = launchUpdate {
        preferences.setScreenAspect(isTop, aspect)
    }

    fun setControlsScreenMode(mode: ControlsScreenMode) = launchUpdate {
        preferences.setControlsScreenMode(mode)
    }

    fun applyStretchScreenPreset() = launchUpdate {
        preferences.applyStretchScreenPreset()
    }

    fun setAudioVolume(volume: Int) = launchUpdate {
        preferences.setAudioVolume(volume)
    }

    fun setAudioEnabled(enabled: Boolean) = launchUpdate {
        preferences.setAudioEnabled(enabled)
    }

    fun setAudioLatency(latency: AudioLatencyMode) = launchUpdate {
        preferences.setAudioLatency(latency)
    }

    fun setAudioInterpolation(interpolation: AudioInterpolationMode) = launchUpdate {
        preferences.setAudioInterpolation(interpolation)
    }

    fun setAudioBitDepth(bitDepth: AudioBitDepthMode) = launchUpdate {
        preferences.setAudioBitDepth(bitDepth)
    }

    fun setMicSource(source: MicSourceMode) = launchUpdate {
        preferences.setMicSource(source)
    }

    fun setTouchLayout(layout: TouchControlsLayout) = launchUpdate {
        preferences.setTouchLayout(layout)
    }

    fun setTouchOpacity(opacity: Float) = launchUpdate {
        preferences.setTouchOpacity(opacity)
    }

    fun setHapticFeedback(enabled: Boolean) = launchUpdate {
        preferences.setHapticFeedback(enabled)
    }

    fun setControllerSkin(skin: ControllerSkin) = launchUpdate {
        preferences.setControllerSkin(skin)
    }

    fun setLeftHandedMode(enabled: Boolean) = launchUpdate {
        preferences.setLeftHandedMode(enabled)
    }

    fun setHideControlsWithGamepad(enabled: Boolean) = launchUpdate {
        preferences.setHideControlsWithGamepad(enabled)
    }

    fun setDisableBackButton(enabled: Boolean) = launchUpdate {
        preferences.setDisableBackButton(enabled)
    }

    fun saveCustomPlacements(
        isLandscape: Boolean,
        placements: Map<ControlId, CustomControlPlacement>,
    ) = launchUpdate {
        preferences.setCustomPlacements(isLandscape, placements)
    }

    fun resetCustomPlacements(isLandscape: Boolean) = launchUpdate {
        preferences.resetCustomPlacements(isLandscape)
    }

    fun saveTouchLayoutProfiles(profiles: List<TouchLayoutProfile>, activeId: String) = launchUpdate {
        preferences.setTouchLayoutProfiles(profiles, activeId)
    }

    fun updateTouchLayoutProfiles(
        transform: (profiles: List<TouchLayoutProfile>, activeId: String) -> Pair<List<TouchLayoutProfile>, String>,
    ) = launchUpdate {
        preferences.updateTouchLayoutProfiles(transform)
    }

    suspend fun saveTouchLayoutProfilesAndAwait(profiles: List<TouchLayoutProfile>, activeId: String) =
        withContext(Dispatchers.IO) {
            preferences.setTouchLayoutProfiles(profiles, activeId)
        }

    suspend fun updateTouchLayoutProfilesAndAwait(
        transform: (profiles: List<TouchLayoutProfile>, activeId: String) -> Pair<List<TouchLayoutProfile>, String>,
    ) = withContext(Dispatchers.IO) {
        preferences.updateTouchLayoutProfiles(transform)
    }

    fun recenterActiveTouchLayout() = launchUpdate {
        preferences.recenterActiveTouchLayout()
        _messages.emit(SettingsMessage.TouchLayoutRecentered)
    }

    fun resetActiveTouchLayoutToDefaults() = launchUpdate {
        preferences.resetActiveTouchLayoutToDefaults()
    }

    fun setKeyMapping(buttonMask: Int, keyCode: Int) = launchUpdate {
        preferences.setKeyMapping(buttonMask, keyCode)
    }

    fun clearKeyMapping(buttonMask: Int) = launchUpdate {
        preferences.setKeyMapping(buttonMask, android.view.KeyEvent.KEYCODE_UNKNOWN)
    }

    fun resetKeyMappings() = launchUpdate {
        preferences.resetKeyMappings()
        _messages.emit(SettingsMessage.KeyMappingsReset)
    }

    fun setDiagnosticsEnabled(enabled: Boolean) = launchUpdate {
        preferences.setDiagnosticsEnabled(enabled)
    }

    fun onDiagnosticsFolderPicked(uri: Uri?) {
        if (uri == null) return
        persistTreePermission(uri)
        launchUpdate {
            preferences.setDiagnosticsFolderUri(uri.toString())
        }
    }

    fun setDiagnosticsMaxDurationMinutes(minutes: Int) = launchUpdate {
        preferences.setDiagnosticsMaxDurationMinutes(minutes)
    }

    fun setDiagnosticsMaxSizeMb(sizeMb: Int) = launchUpdate {
        preferences.setDiagnosticsMaxSizeMb(sizeMb)
    }

    private fun launchUpdate(block: suspend () -> Unit) {
        viewModelScope.launch { block() }
    }

    private fun persistTreePermission(uri: Uri) {
        val resolver = getApplication<Application>().contentResolver
        val rw = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        runCatching {
            resolver.takePersistableUriPermission(uri, rw)
        }.onFailure {
            runCatching {
                resolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
        }
    }
}
