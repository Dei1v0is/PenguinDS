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
import com.penguinds.emu.data.ApkInstallResult
import com.penguinds.emu.data.AudioInterpolationMode
import com.penguinds.emu.data.UpdateManifest
import com.penguinds.emu.data.UpdateNotifier
import com.penguinds.emu.data.UpdateService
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
import com.penguinds.emu.data.MultiplayerJsonParser
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.HardwareSummary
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

sealed interface UpdateUiState {
    data object Idle : UpdateUiState
    data object Checking : UpdateUiState
    data class UpToDate(val installedVersion: String) : UpdateUiState
    data object NoRelease : UpdateUiState
    data class Available(val manifest: UpdateManifest) : UpdateUiState
    data class Downloading(val manifest: UpdateManifest, val progressPercent: Int?) : UpdateUiState
    data class ReadyToInstall(
        val manifest: UpdateManifest,
        val apkPath: String,
        val needsPermission: Boolean = false,
        val installFailed: Boolean = false,
    ) : UpdateUiState
    data class Error(val message: String, val manifest: UpdateManifest? = null) : UpdateUiState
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

    private val _updateState = MutableStateFlow<UpdateUiState>(UpdateUiState.Idle)
    val updateState: StateFlow<UpdateUiState> = _updateState.asStateFlow()

    private val _promptUpdateManifest = MutableStateFlow<UpdateManifest?>(null)
    val promptUpdateManifest: StateFlow<UpdateManifest?> = _promptUpdateManifest.asStateFlow()

    private var updateJob: kotlinx.coroutines.Job? = null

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
        viewModelScope.launch {
            preferences.config
                .map { it.receiveUpdates }
                .distinctUntilChanged()
                .collect { enabled ->
                    if (enabled) {
                        UpdateNotifier.schedulePeriodicCheck(application)
                    } else {
                        UpdateNotifier.cancelPeriodicCheck(application)
                    }
                }
        }
    }

    fun setThemeMode(mode: ThemeMode) = launchUpdate {
        preferences.setThemeMode(mode)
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

    fun getBridge(): EmulatorBridge = bridge

    fun setReceiveUpdates(enabled: Boolean) = launchUpdate {
        preferences.setReceiveUpdates(enabled)
        if (enabled) {
            UpdateNotifier.schedulePeriodicCheck(getApplication())
        } else {
            UpdateNotifier.cancelPeriodicCheck(getApplication())
        }
    }

    suspend fun claimDailyUpdateCheck(nowMillis: Long = System.currentTimeMillis()): Boolean =
        preferences.claimDailyUpdateCheck(nowMillis)

    private fun installedVersionName(): String = runCatching {
        val app = getApplication<Application>()
        app.packageManager.getPackageInfo(app.packageName, 0).versionName.orEmpty()
    }.getOrDefault("")

    fun checkForUpdates(manual: Boolean = true, showPromptIfAvailable: Boolean = !manual) {
        if (updateJob?.isActive == true) return
        val current = _updateState.value
        if (current is UpdateUiState.Downloading) return

        updateJob = viewModelScope.launch {
            val app = getApplication<Application>()
            if (manual) {
                _updateState.value = UpdateUiState.Checking
            }
            try {
                val installedVersion = installedVersionName()
                val preferredAbi = android.os.Build.SUPPORTED_ABIS.firstOrNull()
                val manifest = withContext(Dispatchers.IO) {
                    if (UpdateService.MANIFEST_URL.isNotBlank()) {
                        UpdateService.fetchManifest(UpdateService.MANIFEST_URL)
                    } else {
                        UpdateService.fetchLatestGitHubRelease(preferredAbi = preferredAbi)
                    }
                }
                if (manifest == null) {
                    if (manual) _updateState.value = UpdateUiState.NoRelease
                    return@launch
                }
                if (UpdateService.isNewerVersion(manifest.version, installedVersion)) {
                    val cachedApk = UpdateService.apkFileForVersion(app, manifest.version)
                    if (cachedApk.exists() && cachedApk.length() > 0L) {
                        _updateState.value = UpdateUiState.ReadyToInstall(
                            manifest = manifest,
                            apkPath = cachedApk.absolutePath,
                        )
                    } else {
                        _updateState.value = UpdateUiState.Available(manifest)
                    }
                    if (showPromptIfAvailable) {
                        _promptUpdateManifest.value = manifest
                    }
                    val lastNotified = preferences.getLastNotifiedUpdateVersion()
                    if (!manual && lastNotified != manifest.version) {
                        UpdateNotifier.showUpdateNotification(app, manifest)
                        preferences.setLastNotifiedUpdateVersion(manifest.version)
                    }
                } else {
                    if (manual) {
                        _updateState.value = UpdateUiState.UpToDate(installedVersion)
                    }
                }
            } catch (cancelled: kotlinx.coroutines.CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                android.util.Log.w("PenguinDS", "No se pudo comprobar si hay actualizaciones.", error)
                if (manual) {
                    _updateState.value = UpdateUiState.Error(
                        message = error.localizedMessage ?: error.javaClass.simpleName,
                    )
                }
            }
        }
    }

    fun downloadAndInstallUpdate(manifest: UpdateManifest) {
        if (updateJob?.isActive == true && _updateState.value is UpdateUiState.Downloading) return
        val app = getApplication<Application>()
        _updateState.value = UpdateUiState.Downloading(manifest, progressPercent = null)
        _promptUpdateManifest.value = manifest

        updateJob = viewModelScope.launch {
            try {
                val destFile = UpdateService.apkFileForVersion(app, manifest.version)
                withContext(Dispatchers.IO) {
                    UpdateService.clearStaleApks(app, keepFileName = destFile.name)
                    UpdateService.downloadApkToFile(manifest, destFile) { downloaded, total ->
                        val pct = if (total > 0L) {
                            ((downloaded * 100L) / total).toInt().coerceIn(0, 100)
                        } else {
                            null
                        }
                        _updateState.value = UpdateUiState.Downloading(manifest, pct)
                    }
                }
                val installResult = UpdateService.installApk(app, destFile)
                _updateState.value = UpdateUiState.ReadyToInstall(
                    manifest = manifest,
                    apkPath = destFile.absolutePath,
                    needsPermission = installResult == ApkInstallResult.NEEDS_PERMISSION,
                    installFailed = installResult == ApkInstallResult.FAILED,
                )
                if (installResult == ApkInstallResult.STARTED) {
                    _promptUpdateManifest.value = null
                }
            } catch (cancelled: kotlinx.coroutines.CancellationException) {
                throw cancelled
            } catch (error: Exception) {
                android.util.Log.w("PenguinDS", "Error al descargar la actualización.", error)
                _updateState.value = UpdateUiState.Error(
                    message = error.localizedMessage ?: error.javaClass.simpleName,
                    manifest = manifest,
                )
            }
        }
    }

    fun installDownloadedUpdate() {
        val state = _updateState.value as? UpdateUiState.ReadyToInstall ?: return
        val app = getApplication<Application>()
        val file = java.io.File(state.apkPath)
        if (!file.exists() || file.length() == 0L) {
            downloadAndInstallUpdate(state.manifest)
            return
        }
        val result = UpdateService.installApk(app, file)
        _updateState.value = state.copy(
            needsPermission = result == ApkInstallResult.NEEDS_PERMISSION,
            installFailed = result == ApkInstallResult.FAILED,
        )
        if (result == ApkInstallResult.STARTED) {
            _promptUpdateManifest.value = null
        }
    }

    fun dismissUpdatePrompt() {
        _promptUpdateManifest.value = null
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

    fun setHardware3D(enabled: Boolean) = launchUpdate {
        preferences.setHardware3D(enabled)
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

    fun setUseVulkan(enabled: Boolean) = launchUpdate {
        preferences.setUseVulkan(enabled)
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

    fun setDiagnosticsIncludeGameName(enabled: Boolean) = launchUpdate {
        preferences.setDiagnosticsIncludeGameName(enabled)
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
