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
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.data.FirmwareLanguage
import com.penguinds.emu.data.FrameSkipMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.MultiplayerError
import com.penguinds.emu.data.MultiplayerLatencyPreset
import com.penguinds.emu.data.MultiplayerManager
import com.penguinds.emu.data.MultiplayerMode
import com.penguinds.emu.data.MultiplayerStatus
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
    val fastForwardMultiplier: Int,
    val fastForwardFrameSkip: Boolean,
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
            fastForwardMultiplier = config.fastForwardMultiplier,
            fastForwardFrameSkip = config.fastForwardFrameSkip,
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
    data object MpRoomHosted : SettingsMessage
    data object MpRoomJoined : SettingsMessage
    data object MpRoomLeft : SettingsMessage
    data class MpErrorOccurred(val error: MultiplayerError) : SettingsMessage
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
    private val multiplayerManager = MultiplayerManager(application)
    val mpStatus: StateFlow<MultiplayerStatus> = multiplayerManager.status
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
            val macSeed = preferences.ensureMpMacSeed()
            multiplayerManager.applyMacSeed(macSeed)
            multiplayerManager.refreshNow()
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

    fun setReceiveUpdates(enabled: Boolean) = launchUpdate {
        preferences.setReceiveUpdates(enabled)
    }

    suspend fun claimDailyUpdateCheck(nowMillis: Long = System.currentTimeMillis()): Boolean =
        preferences.claimDailyUpdateCheck(nowMillis)

    fun setFastForwardMultiplier(multiplier: Int) = launchUpdate {
        preferences.setFastForwardMultiplier(multiplier)
    }

    fun setFastForwardFrameSkip(enabled: Boolean) = launchUpdate {
        preferences.setFastForwardFrameSkip(enabled)
    }

    fun setShowFastForwardIndicator(enabled: Boolean) = launchUpdate {
        preferences.setShowFastForwardIndicator(enabled)
    }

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

    fun setLeftHandedMode(enabled: Boolean) = launchUpdate {
        preferences.setLeftHandedMode(enabled)
    }

    fun setHideControlsWithGamepad(enabled: Boolean) = launchUpdate {
        preferences.setHideControlsWithGamepad(enabled)
    }

    fun setDisableBackButton(enabled: Boolean) = launchUpdate {
        preferences.setDisableBackButton(enabled)
    }

    fun setDisableMenuButton(enabled: Boolean) = launchUpdate {
        preferences.setDisableMenuButton(enabled)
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
        val defaultKey = if (buttonMask == PenguinDSConfig.FAST_FORWARD_ACTION) {
            android.view.KeyEvent.KEYCODE_UNKNOWN
        } else {
            PenguinDSConfig.DefaultKeyMappings[buttonMask] ?: android.view.KeyEvent.KEYCODE_UNKNOWN
        }
        preferences.setKeyMapping(buttonMask, defaultKey)
    }

    fun resetKeyMappings() = launchUpdate {
        preferences.resetKeyMappings()
        _messages.emit(SettingsMessage.KeyMappingsReset)
    }

    // --- Multijugador local (LAN Wi-Fi) ---
    fun setMpPlayerName(name: String) = launchUpdate {
        preferences.setMpPlayerName(name)
    }

    fun setMpMode(mode: MultiplayerMode) = launchUpdate {
        preferences.setMpMode(mode)
    }

    fun setMpMaxPlayers(maxPlayers: Int) = launchUpdate {
        preferences.setMpMaxPlayers(maxPlayers)
    }

    fun setMpPort(port: Int) = launchUpdate {
        preferences.setMpPort(port)
    }

    fun setMpLatencyPreset(preset: MultiplayerLatencyPreset) = launchUpdate {
        preferences.setMpLatencyPreset(preset)
    }

    fun startMpDiscovery() {
        multiplayerManager.startDiscovery(config.value.mpPort)
    }

    fun stopMpDiscovery() {
        multiplayerManager.stopDiscovery()
    }

    fun refreshMpStatus() {
        multiplayerManager.refreshNow()
    }

    fun hostMpRoom(
        playerName: String,
        maxPlayers: Int,
        port: Int,
        mode: MultiplayerMode,
        latencyPreset: MultiplayerLatencyPreset,
    ) {
        viewModelScope.launch {
            val effectiveName = playerName.trim().ifEmpty { config.value.firmwareUsername }
            val result = multiplayerManager.hostRoom(
                playerName = effectiveName,
                maxPlayers = maxPlayers,
                port = port,
                mode = mode,
                latencyPreset = latencyPreset,
            )
            if (result == MultiplayerError.NONE) {
                _messages.emit(SettingsMessage.MpRoomHosted)
            } else {
                _messages.emit(SettingsMessage.MpErrorOccurred(result))
            }
        }
    }

    fun joinMpRoom(
        playerName: String,
        hostIp: String,
        port: Int,
        mode: MultiplayerMode,
        latencyPreset: MultiplayerLatencyPreset,
    ) {
        viewModelScope.launch {
            val effectiveName = playerName.trim().ifEmpty { config.value.firmwareUsername }
            val result = multiplayerManager.joinRoom(
                playerName = effectiveName,
                hostIp = hostIp,
                port = port,
                mode = mode,
                latencyPreset = latencyPreset,
            )
            if (result == MultiplayerError.NONE) {
                preferences.setMpLastHostIp(hostIp)
                _messages.emit(SettingsMessage.MpRoomJoined)
            } else {
                _messages.emit(SettingsMessage.MpErrorOccurred(result))
            }
        }
    }

    fun leaveMpSession() {
        multiplayerManager.leaveSession()
        viewModelScope.launch {
            _messages.emit(SettingsMessage.MpRoomLeft)
        }
    }

    override fun onCleared() {
        multiplayerManager.release()
        super.onCleared()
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
