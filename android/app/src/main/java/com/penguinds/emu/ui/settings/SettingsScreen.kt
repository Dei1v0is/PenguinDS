package com.penguinds.emu.ui.settings

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import androidx.appcompat.app.AppCompatDelegate
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.Crossfade
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.size
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.tooling.preview.PreviewScreenSizes
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.core.os.LocaleListCompat
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.NativeBridge
import com.penguinds.emu.NativeEmulatorBridge
import com.penguinds.emu.PerformanceSnapshot
import com.penguinds.emu.data.AudioInterpolationMode
import com.penguinds.emu.data.AudioBitDepthMode
import com.penguinds.emu.data.AudioLatencyMode
import com.penguinds.emu.data.BiosFileKind
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.FastForwardSpeed
import com.penguinds.emu.data.FrameSkipMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.MultiplayerError
import com.penguinds.emu.data.MultiplayerLatencyPreset
import com.penguinds.emu.data.MultiplayerMode
import com.penguinds.emu.data.MultiplayerStatus
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.ThemeMode
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.about.AboutContent
import com.penguinds.emu.ui.about.GplLicenseDialog
import com.penguinds.emu.ui.about.ThirdPartyNoticesDialog
import com.penguinds.emu.ui.theme.PenguinDSAccordionSection
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSResponsivePreviews
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSelectionChip
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

enum class SettingsCategory {
    GENERAL,
    ROMS,
    SAVES,
    SYSTEM,
    VIDEO,
    AUDIO,
    MULTIPLAYER,
    INPUT,
}

enum class SettingsPane {
    GENERAL,
    ROMS,
    SAVES,
    SYSTEM,
    VIDEO,
    AUDIO,
    MULTIPLAYER,
    INPUT,
    ABOUT,
}

private fun SettingsPane.toCategory(): SettingsCategory = when (this) {
    SettingsPane.GENERAL -> SettingsCategory.GENERAL
    SettingsPane.ROMS -> SettingsCategory.ROMS
    SettingsPane.SAVES -> SettingsCategory.SAVES
    SettingsPane.SYSTEM -> SettingsCategory.SYSTEM
    SettingsPane.VIDEO -> SettingsCategory.VIDEO
    SettingsPane.AUDIO -> SettingsCategory.AUDIO
    SettingsPane.MULTIPLAYER -> SettingsCategory.MULTIPLAYER
    SettingsPane.INPUT -> SettingsCategory.INPUT
    SettingsPane.ABOUT -> SettingsCategory.GENERAL
}

@Composable
fun SettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onSelectCategory: (SettingsCategory) -> Unit,
    onOpenAbout: () -> Unit,
    onRefreshRomList: () -> Unit,
    onNavigateBack: () -> Unit,
    onOpenControlLayout: () -> Unit = {},
    onOpenKeyMapping: () -> Unit = {},
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val snackbarHostState = remember { SnackbarHostState() }
    val biosStatus by viewModel.biosStatus.collectAsStateWithLifecycle()
    val mpStatus by viewModel.mpStatus.collectAsStateWithLifecycle()
    var showLicenseDialog by rememberSaveable { mutableStateOf(false) }
    var showNoticesDialog by rememberSaveable { mutableStateOf(false) }

    val romDirPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        if (uri != null) {
            viewModel.onRomDirectoryPicked(uri)
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.rom_list_dir_updated))
            }
        }
    }
    val saveDirPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        viewModel.onSaveDirectoryPicked(uri)
    }
    val stateDirPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        viewModel.onSavestateDirectoryPicked(uri)
    }
    val arm9Picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.ARM9_BIOS, uri)
    }
    val arm7Picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.ARM7_BIOS, uri)
    }
    val firmwarePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.FIRMWARE, uri)
    }
    val micPermissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission(),
    ) { granted ->
        if (granted) {
            viewModel.setMicSource(MicSourceMode.DEVICE_MIC)
        } else {
            viewModel.setMicSource(MicSourceMode.SILENCE)
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_mic_permission_denied))
            }
        }
    }

    LaunchedEffect(Unit) {
        viewModel.messages.collect { msg ->
            when (msg) {
                SettingsMessage.IconCacheCleared ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_roms_cache_cleared))
                SettingsMessage.BiosImported ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_bios_imported))
                is SettingsMessage.BiosInvalidSize -> {
                    val expected = msg.expectedSizes.sorted().joinToString(" / ")
                    snackbarHostState.showSnackbar(
                        context.getString(R.string.settings_bios_invalid_size, msg.actualBytes, expected),
                    )
                }
                SettingsMessage.BiosImportFailed ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_bios_read_failed))
                SettingsMessage.KeyMappingsReset ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_input_keys_reset_done))
                SettingsMessage.LowEndPresetApplied ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_video_low_end_preset_applied))
                SettingsMessage.TouchLayoutRecentered ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_input_layout_recenter_done))
                SettingsMessage.MpRoomHosted ->
                    snackbarHostState.showSnackbar(context.getString(R.string.mp_room_hosted_msg))
                SettingsMessage.MpRoomJoined ->
                    snackbarHostState.showSnackbar(context.getString(R.string.mp_room_joined_msg))
                SettingsMessage.MpRoomLeft ->
                    snackbarHostState.showSnackbar(context.getString(R.string.mp_room_left_msg))
                is SettingsMessage.MpErrorOccurred -> {
                    val res = when (msg.error) {
                        MultiplayerError.NO_WIFI -> R.string.mp_error_no_wifi
                        MultiplayerError.INVALID_IP -> R.string.mp_error_invalid_ip
                        MultiplayerError.INVALID_PORT -> R.string.mp_error_invalid_port
                        MultiplayerError.ROOM_FULL -> R.string.mp_error_room_full
                        MultiplayerError.TIMEOUT -> R.string.mp_error_timeout
                        MultiplayerError.VERSION_MISMATCH -> R.string.mp_error_version_mismatch
                        MultiplayerError.HOST_DISCONNECTED -> R.string.mp_error_host_disconnected
                        MultiplayerError.BIND_FAILED -> R.string.mp_error_bind_failed
                        else -> R.string.mp_error_generic
                    }
                    snackbarHostState.showSnackbar(context.getString(res))
                }
            }
        }
    }

    SettingsScreenContent(
        config = config,
        biosStatus = biosStatus,
        isSustainedPerformanceSupported = viewModel.isSustainedPerformanceSupported,
        defaultSavesPath = viewModel.defaultSavesPath,
        defaultStatesPath = viewModel.defaultStatesPath,
        snackbarHostState = snackbarHostState,
        onSelectCategory = onSelectCategory,
        onOpenAbout = onOpenAbout,
        onNavigateBack = onNavigateBack,
        onSetThemeMode = viewModel::setThemeMode,
        onSetFastForwardMultiplier = viewModel::setFastForwardMultiplier,
        onSetShowFastForwardIndicator = viewModel::setShowFastForwardIndicator,
        onSetSustainedPerformanceMode = viewModel::setSustainedPerformanceMode,
        onSetReceiveUpdates = viewModel::setReceiveUpdates,
        onPickRomDirectory = { romDirPicker.launch(null) },
        onRefreshRomList = {
            onRefreshRomList()
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_roms_refreshed))
            }
        },
        onClearIconCache = { viewModel.clearIconCache(onRefreshRomList) },
        onSetUseRomFolderForSaves = viewModel::setUseRomFolderForSaves,
        onSetConfirmSavestateOverwrite = viewModel::setConfirmSavestateOverwrite,
        onSetConfirmSavestateLoad = viewModel::setConfirmSavestateLoad,
        onSetIncludeSavestateSram = viewModel::setIncludeSavestateSram,
        onPickSaveDirectory = { saveDirPicker.launch(null) },
        onClearCustomSaveDirectory = viewModel::clearCustomSaveDirectory,
        onPickSavestateDirectory = { stateDirPicker.launch(null) },
        onClearCustomSavestateDirectory = viewModel::clearCustomSavestateDirectory,
        onSetUsername = viewModel::setFirmwareUsername,
        onSetLanguage = viewModel::setFirmwareLanguage,
        onSetBirthday = viewModel::setFirmwareBirthday,
        onSetFavoriteColor = viewModel::setFirmwareFavoriteColor,
        onSetUseCustomBios = viewModel::setUseCustomBios,
        onPickBiosFile = { kind ->
            when (kind) {
                BiosFileKind.ARM9_BIOS -> arm9Picker.launch(arrayOf("*/*"))
                BiosFileKind.ARM7_BIOS -> arm7Picker.launch(arrayOf("*/*"))
                BiosFileKind.FIRMWARE -> firmwarePicker.launch(arrayOf("*/*"))
            }
        },
        onClearBiosFile = viewModel::clearBiosFile,
        onSetUseJit = viewModel::setUseJit,
        onSetSyncRtc = viewModel::setSyncRtc,
        onSetThreadedRender = viewModel::setThreadedRender,
        onSetEdgeMarkingEnabled = viewModel::setEdgeMarkingEnabled,
        onSetDepth16Bit = viewModel::setDepth16Bit,
        onSetLowBandwidthRgb565 = viewModel::setLowBandwidthRgb565,
        onSetAdaptivePerformance = viewModel::setAdaptivePerformance,
        onSetFastForwardFrameSkip = viewModel::setFastForwardFrameSkip,
        onSetFrameSkipMode = viewModel::setFrameSkipMode,
        onSetMaxConsecutiveFrameSkips = viewModel::setMaxConsecutiveFrameSkips,
        onSetSafeFrameSkip = viewModel::setSafeFrameSkip,
        onApplyLowEndPreset = viewModel::applyLowEndPreset,
        onSetVideoFilter = viewModel::setVideoFilter,
        onSetShowFpsCounter = viewModel::setShowFpsCounter,
        onSetFpsPosition = viewModel::setFpsPosition,
        onSetScreenArrangement = viewModel::setScreenArrangement,
        onSetKeepMainScreenTop = viewModel::setKeepMainScreenTop,
        onSetAudioVolume = viewModel::setAudioVolume,
        onPreviewAudioVolume = {
            if (NativeEmulatorBridge.isAvailable) {
                NativeBridge.setAudioVolume(it.roundToInt().coerceIn(0, 100))
            }
        },
        onSetAudioEnabled = viewModel::setAudioEnabled,
        onSetAudioLatency = viewModel::setAudioLatency,
        onSetAudioInterpolation = viewModel::setAudioInterpolation,
        onSetAudioBitDepth = viewModel::setAudioBitDepth,
        onSelectMicSource = { selected ->
            if (selected == MicSourceMode.DEVICE_MIC) {
                val granted = ContextCompat.checkSelfPermission(
                    context,
                    Manifest.permission.RECORD_AUDIO,
                ) == PackageManager.PERMISSION_GRANTED
                if (granted) {
                    viewModel.setMicSource(MicSourceMode.DEVICE_MIC)
                } else {
                    micPermissionLauncher.launch(Manifest.permission.RECORD_AUDIO)
                }
            } else {
                viewModel.setMicSource(selected)
            }
        },
        onSetLeftHandedMode = viewModel::setLeftHandedMode,
        onSetHideControlsWithGamepad = viewModel::setHideControlsWithGamepad,
        onSetHapticFeedback = viewModel::setHapticFeedback,
        onSetDisableBackButton = viewModel::setDisableBackButton,
        onSetDisableMenuButton = viewModel::setDisableMenuButton,
        onOpenControlLayout = onOpenControlLayout,
        onOpenKeyMapping = onOpenKeyMapping,
        mpStatus = mpStatus,
        onSetMpPlayerName = viewModel::setMpPlayerName,
        onSetMpMode = viewModel::setMpMode,
        onSetMpMaxPlayers = viewModel::setMpMaxPlayers,
        onSetMpPort = viewModel::setMpPort,
        onSetMpLatencyPreset = viewModel::setMpLatencyPreset,
        onStartMpDiscovery = viewModel::startMpDiscovery,
        onStopMpDiscovery = viewModel::stopMpDiscovery,
        onRefreshMpStatus = viewModel::refreshMpStatus,
        onHostMpRoom = viewModel::hostMpRoom,
        onJoinMpRoom = viewModel::joinMpRoom,
        onLeaveMpSession = viewModel::leaveMpSession,
        onViewLicense = { showLicenseDialog = true },
        onViewNotices = { showNoticesDialog = true },
        onOpenUrl = { url ->
            runCatching {
                context.startActivity(Intent(Intent.ACTION_VIEW, url.toUri()))
            }
        },
    )

    if (showLicenseDialog) {
        GplLicenseDialog(onDismiss = { showLicenseDialog = false })
    }
    if (showNoticesDialog) {
        ThirdPartyNoticesDialog(onDismiss = { showNoticesDialog = false })
    }
}

@Composable
fun SettingsScreenContent(
    config: PenguinDSConfig,
    biosStatus: CustomBiosStatus,
    isSustainedPerformanceSupported: Boolean,
    defaultSavesPath: String,
    defaultStatesPath: String,
    onSelectCategory: (SettingsCategory) -> Unit,
    onOpenAbout: () -> Unit,
    onNavigateBack: () -> Unit,
    snackbarHostState: SnackbarHostState = remember { SnackbarHostState() },
    initialPane: SettingsPane = SettingsPane.GENERAL,
    onSetThemeMode: (ThemeMode) -> Unit = {},
    onSetFastForwardMultiplier: (Int) -> Unit = {},
    onSetShowFastForwardIndicator: (Boolean) -> Unit = {},
    onSetSustainedPerformanceMode: (Boolean) -> Unit = {},
    onSetReceiveUpdates: (Boolean) -> Unit = {},
    onPickRomDirectory: () -> Unit = {},
    onRefreshRomList: () -> Unit = {},
    onClearIconCache: () -> Unit = {},
    onSetUseRomFolderForSaves: (Boolean) -> Unit = {},
    onSetConfirmSavestateOverwrite: (Boolean) -> Unit = {},
    onSetConfirmSavestateLoad: (Boolean) -> Unit = {},
    onSetIncludeSavestateSram: (Boolean) -> Unit = {},
    onPickSaveDirectory: () -> Unit = {},
    onClearCustomSaveDirectory: () -> Unit = {},
    onPickSavestateDirectory: () -> Unit = {},
    onClearCustomSavestateDirectory: () -> Unit = {},
    onSetUsername: (String) -> Unit = {},
    onSetLanguage: (com.penguinds.emu.data.FirmwareLanguage) -> Unit = {},
    onSetBirthday: (Int, Int) -> Unit = { _, _ -> },
    onSetFavoriteColor: (Int) -> Unit = {},
    onSetUseCustomBios: (Boolean) -> Unit = {},
    onPickBiosFile: (BiosFileKind) -> Unit = {},
    onClearBiosFile: (BiosFileKind) -> Unit = {},
    onSetUseJit: (Boolean) -> Unit = {},
    onSetSyncRtc: (Boolean) -> Unit = {},
    onSetThreadedRender: (Boolean) -> Unit = {},
    onSetVideoFilter: (VideoFilterMode) -> Unit = {},
    onSetShowFpsCounter: (Boolean) -> Unit = {},
    onSetFpsPosition: (FpsCounterPosition) -> Unit = {},
    onSetScreenArrangement: (ScreenArrangement) -> Unit = {},
    onSetKeepMainScreenTop: (Boolean) -> Unit = {},
    onSetAudioVolume: (Int) -> Unit = {},
    onPreviewAudioVolume: (Float) -> Unit = {},
    onSetAudioEnabled: (Boolean) -> Unit = {},
    onSetAudioLatency: (AudioLatencyMode) -> Unit = {},
    onSetAudioInterpolation: (AudioInterpolationMode) -> Unit = {},
    onSetAudioBitDepth: (AudioBitDepthMode) -> Unit = {},
    onSelectMicSource: (MicSourceMode) -> Unit = {},
    onSetLeftHandedMode: (Boolean) -> Unit = {},
    onSetHideControlsWithGamepad: (Boolean) -> Unit = {},
    onSetHapticFeedback: (Boolean) -> Unit = {},
    onSetDisableBackButton: (Boolean) -> Unit = {},
    onSetDisableMenuButton: (Boolean) -> Unit = {},
    onOpenControlLayout: () -> Unit = {},
    onOpenKeyMapping: () -> Unit = {},
    onViewLicense: () -> Unit = {},
    onViewNotices: () -> Unit = {},
    onOpenUrl: (String) -> Unit = {},
    onSetFrameSkipMode: (FrameSkipMode) -> Unit = {},
    onSetMaxConsecutiveFrameSkips: (Int) -> Unit = {},
    onSetEdgeMarkingEnabled: (Boolean) -> Unit = {},
    onSetSafeFrameSkip: (Boolean) -> Unit = {},
    onApplyLowEndPreset: () -> Unit = {},
    onSetDepth16Bit: (Boolean) -> Unit = {},
    onSetLowBandwidthRgb565: (Boolean) -> Unit = {},
    onSetAdaptivePerformance: (Boolean) -> Unit = {},
    onSetFastForwardFrameSkip: (Boolean) -> Unit = {},
    mpStatus: MultiplayerStatus = MultiplayerStatus(),
    onSetMpPlayerName: (String) -> Unit = {},
    onSetMpMode: (MultiplayerMode) -> Unit = {},
    onSetMpMaxPlayers: (Int) -> Unit = {},
    onSetMpPort: (Int) -> Unit = {},
    onSetMpLatencyPreset: (MultiplayerLatencyPreset) -> Unit = {},
    onStartMpDiscovery: () -> Unit = {},
    onStopMpDiscovery: () -> Unit = {},
    onRefreshMpStatus: () -> Unit = {},
    onHostMpRoom: (String, Int, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onJoinMpRoom: (String, String, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onLeaveMpSession: () -> Unit = {},
) {
    var selectedPane by rememberSaveable { mutableStateOf(initialPane) }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_title),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        BoxWithConstraints(modifier = Modifier.fillMaxSize()) {
            val layoutDirection = LocalLayoutDirection.current
            val horizontalInsets = innerPadding.calculateStartPadding(layoutDirection) +
                innerPadding.calculateEndPadding(layoutDirection)
            val availableWidth = maxWidth - horizontalInsets
            val isTwoPane = availableWidth >= PenguinDSDimens.ExpandedMinWidth

            if (!isTwoPane) {
                SettingsListContent(
                    contentPadding = settingsContentPadding(innerPadding),
                    selectedPane = null,
                    onSelectPane = { pane ->
                        if (pane == SettingsPane.ABOUT) {
                            onOpenAbout()
                        } else {
                            onSelectCategory(pane.toCategory())
                        }
                    },
                    modifier = Modifier.consumeWindowInsets(innerPadding),
                )
            } else {
                val sidebarWidth = if (availableWidth >= 800.dp) {
                    PenguinDSDimens.TwoPaneSidebarWidth
                } else {
                    248.dp
                }
                val leftPadding = PaddingValues(
                    start = innerPadding.calculateStartPadding(layoutDirection) + PenguinDSSpacing.lg,
                    top = innerPadding.calculateTopPadding() + PenguinDSSpacing.lg,
                    end = PenguinDSSpacing.md,
                    bottom = innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg,
                )
                val rightPadding = PaddingValues(
                    start = PenguinDSSpacing.lg,
                    top = innerPadding.calculateTopPadding() + PenguinDSSpacing.lg,
                    end = innerPadding.calculateEndPadding(layoutDirection) + PenguinDSSpacing.lg,
                    bottom = innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg,
                )

                Row(
                    modifier = Modifier
                        .fillMaxSize()
                        .consumeWindowInsets(innerPadding),
                ) {
                    SettingsListContent(
                        contentPadding = leftPadding,
                        selectedPane = selectedPane,
                        onSelectPane = { selectedPane = it },
                        modifier = Modifier
                            .width(sidebarWidth)
                            .fillMaxHeight(),
                    )

                    Box(
                        modifier = Modifier
                            .padding(top = innerPadding.calculateTopPadding())
                            .fillMaxHeight()
                            .width(1.dp)
                            .background(MaterialTheme.colorScheme.outlineVariant),
                    )

                    Crossfade(
                        targetState = selectedPane,
                        animationSpec = tween(durationMillis = PenguinDSDimens.MotionDurationMs),
                        label = "settingsDetailPane",
                        modifier = Modifier
                            .weight(1f)
                            .fillMaxHeight(),
                    ) { pane ->
                        when (pane) {
                            SettingsPane.GENERAL -> GeneralSettingsPane(
                                config = config,
                                isSustainedPerformanceSupported = isSustainedPerformanceSupported,
                                onSetThemeMode = onSetThemeMode,
                                onSetSustainedPerformanceMode = onSetSustainedPerformanceMode,
                                onSetReceiveUpdates = onSetReceiveUpdates,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.ROMS -> RomsSettingsPane(
                                config = config,
                                onPickRomDirectory = onPickRomDirectory,
                                onRefreshRomList = onRefreshRomList,
                                onClearIconCache = onClearIconCache,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.SAVES -> SavesSettingsPane(
                                config = config,
                                defaultSavesPath = defaultSavesPath,
                                defaultStatesPath = defaultStatesPath,
                                onSetUseRomFolderForSaves = onSetUseRomFolderForSaves,
                                onSetConfirmSavestateOverwrite = onSetConfirmSavestateOverwrite,
                                onSetConfirmSavestateLoad = onSetConfirmSavestateLoad,
                                onSetIncludeSavestateSram = onSetIncludeSavestateSram,
                                onPickSaveDirectory = onPickSaveDirectory,
                                onClearCustomSaveDirectory = onClearCustomSaveDirectory,
                                onPickSavestateDirectory = onPickSavestateDirectory,
                                onClearCustomSavestateDirectory = onClearCustomSavestateDirectory,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.SYSTEM -> SystemSettingsPane(
                                config = config,
                                biosStatus = biosStatus,
                                onSetUsername = onSetUsername,
                                onSetLanguage = onSetLanguage,
                                onSetBirthday = onSetBirthday,
                                onSetFavoriteColor = onSetFavoriteColor,
                                onSetUseCustomBios = onSetUseCustomBios,
                                onPickBiosFile = onPickBiosFile,
                                onClearBiosFile = onClearBiosFile,
                                onSetUseJit = onSetUseJit,
                                onSetSyncRtc = onSetSyncRtc,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.VIDEO -> VideoSettingsPane(
                                config = config,
                                onSetFastForwardMultiplier = onSetFastForwardMultiplier,
                                onSetShowFastForwardIndicator = onSetShowFastForwardIndicator,
                                onSetThreadedRender = onSetThreadedRender,
                                onSetFrameSkipMode = onSetFrameSkipMode,
                                onSetMaxConsecutiveFrameSkips = onSetMaxConsecutiveFrameSkips,
                                onSetVideoFilter = onSetVideoFilter,
                                onSetShowFpsCounter = onSetShowFpsCounter,
                                onSetFpsPosition = onSetFpsPosition,
                                onSetScreenArrangement = onSetScreenArrangement,
                                onSetKeepMainScreenTop = onSetKeepMainScreenTop,
                                onSetEdgeMarkingEnabled = onSetEdgeMarkingEnabled,
                                onSetDepth16Bit = onSetDepth16Bit,
                                onSetLowBandwidthRgb565 = onSetLowBandwidthRgb565,
                                onSetAdaptivePerformance = onSetAdaptivePerformance,
                                onSetFastForwardFrameSkip = onSetFastForwardFrameSkip,
                                onSetSafeFrameSkip = onSetSafeFrameSkip,
                                onApplyLowEndPreset = onApplyLowEndPreset,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.AUDIO -> AudioSettingsPane(
                                config = config,
                                onSetAudioVolume = onSetAudioVolume,
                                onPreviewAudioVolume = onPreviewAudioVolume,
                                onSetAudioEnabled = onSetAudioEnabled,
                                onSetAudioLatency = onSetAudioLatency,
                                onSetAudioInterpolation = onSetAudioInterpolation,
                                onSetAudioBitDepth = onSetAudioBitDepth,
                                onSelectMicSource = onSelectMicSource,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.MULTIPLAYER -> {
                                androidx.compose.runtime.DisposableEffect(Unit) {
                                    onRefreshMpStatus()
                                    onStartMpDiscovery()
                                    onDispose { onStopMpDiscovery() }
                                }
                                MultiplayerSettingsPane(
                                    config = config,
                                    status = mpStatus,
                                    onSetPlayerName = onSetMpPlayerName,
                                    onSetMode = onSetMpMode,
                                    onSetMaxPlayers = onSetMpMaxPlayers,
                                    onSetPort = onSetMpPort,
                                    onSetLatencyPreset = onSetMpLatencyPreset,
                                    onStartDiscovery = onStartMpDiscovery,
                                    onStopDiscovery = onStopMpDiscovery,
                                    onRefresh = onRefreshMpStatus,
                                    onHostRoom = onHostMpRoom,
                                    onJoinRoom = onJoinMpRoom,
                                    onLeaveSession = onLeaveMpSession,
                                    contentPadding = rightPadding,
                                )
                            }
                            SettingsPane.INPUT -> InputSettingsPane(
                                config = config,
                                onSetLeftHanded = onSetLeftHandedMode,
                                onSetHideGamepad = onSetHideControlsWithGamepad,
                                onSetHaptic = onSetHapticFeedback,
                                onSetDisableBackButton = onSetDisableBackButton,
                                onSetDisableMenuButton = onSetDisableMenuButton,
                                onOpenControlLayout = onOpenControlLayout,
                                onOpenKeyMapping = onOpenKeyMapping,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.ABOUT -> AboutContent(
                                contentPadding = rightPadding,
                                onViewLicense = onViewLicense,
                                onViewNotices = onViewNotices,
                                onOpenUrl = onOpenUrl,
                            )
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun SettingsListContent(
    contentPadding: PaddingValues,
    selectedPane: SettingsPane?,
    onSelectPane: (SettingsPane) -> Unit,
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_general),
                        subtitle = stringResource(id = R.string.settings_cat_general_sub),
                        iconPainter = painterResource(id = R.drawable.ic_settings),
                        selected = selectedPane == SettingsPane.GENERAL,
                        onClick = { onSelectPane(SettingsPane.GENERAL) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_roms),
                        subtitle = stringResource(id = R.string.settings_cat_roms_sub),
                        iconPainter = painterResource(id = R.drawable.ic_folder_open),
                        selected = selectedPane == SettingsPane.ROMS,
                        onClick = { onSelectPane(SettingsPane.ROMS) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_saves),
                        subtitle = stringResource(id = R.string.settings_cat_saves_sub),
                        iconPainter = painterResource(id = R.drawable.ic_save),
                        selected = selectedPane == SettingsPane.SAVES,
                        onClick = { onSelectPane(SettingsPane.SAVES) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_system),
                        subtitle = stringResource(id = R.string.settings_cat_system_sub),
                        iconPainter = painterResource(id = R.drawable.ic_chip),
                        selected = selectedPane == SettingsPane.SYSTEM,
                        onClick = { onSelectPane(SettingsPane.SYSTEM) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_video),
                        subtitle = stringResource(id = R.string.settings_cat_video_sub),
                        iconPainter = painterResource(id = R.drawable.ic_display),
                        selected = selectedPane == SettingsPane.VIDEO,
                        onClick = { onSelectPane(SettingsPane.VIDEO) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_audio),
                        subtitle = stringResource(id = R.string.settings_cat_audio_sub),
                        iconPainter = painterResource(id = R.drawable.ic_volume_up),
                        selected = selectedPane == SettingsPane.AUDIO,
                        showDivider = true,
                        onClick = { onSelectPane(SettingsPane.AUDIO) },
                    )
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_multiplayer),
                        subtitle = stringResource(id = R.string.settings_cat_multiplayer_sub),
                        iconPainter = painterResource(id = R.drawable.ic_wifi_mp),
                        selected = selectedPane == SettingsPane.MULTIPLAYER,
                        showDivider = false,
                        onClick = { onSelectPane(SettingsPane.MULTIPLAYER) },
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.settings_cat_input),
                        subtitle = stringResource(id = R.string.settings_cat_input_sub),
                        iconPainter = painterResource(id = R.drawable.ic_gamepad),
                        selected = selectedPane == SettingsPane.INPUT,
                        showDivider = false,
                        onClick = { onSelectPane(SettingsPane.INPUT) },
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsCategoryRow(
                        title = stringResource(id = R.string.about_title),
                        subtitle = stringResource(id = R.string.about_subtitle),
                        iconPainter = painterResource(id = R.drawable.ic_info),
                        selected = selectedPane == SettingsPane.ABOUT,
                        showDivider = false,
                        onClick = { onSelectPane(SettingsPane.ABOUT) },
                    )
                }
            }
        }
    }
}

@Composable
fun GeneralSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_general),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        GeneralSettingsPane(
            config = config,
            isSustainedPerformanceSupported = viewModel.isSustainedPerformanceSupported,
            onSetThemeMode = viewModel::setThemeMode,
            onSetSustainedPerformanceMode = viewModel::setSustainedPerformanceMode,
            onSetReceiveUpdates = viewModel::setReceiveUpdates,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun GeneralSettingsPane(
    config: PenguinDSConfig,
    isSustainedPerformanceSupported: Boolean,
    onSetThemeMode: (ThemeMode) -> Unit,
    onSetSustainedPerformanceMode: (Boolean) -> Unit,
    contentPadding: PaddingValues,
    onSetReceiveUpdates: (Boolean) -> Unit = {},
    modifier: Modifier = Modifier,
) {
    var showThemeDialog by rememberSaveable { mutableStateOf(false) }
    var showLanguageDialog by rememberSaveable { mutableStateOf(false) }
    val context = LocalContext.current
    val appVersion = remember(context) {
        runCatching {
            context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()
        }.getOrDefault("")
    }
    val applicationLocales = AppCompatDelegate.getApplicationLocales()
    val deviceLanguageTag = if (LocaleListCompat.getDefault().get(0)?.language == "es") "es" else "en"
    val selectedTag = if (applicationLocales.isEmpty) {
        deviceLanguageTag
    } else {
        applicationLocales.toLanguageTags().substringBefore(',').substringBefore('-')
    }
    val selectedLanguage = AppLanguageCatalog.options.firstOrNull { it.localeTag == selectedTag }
        ?: AppLanguageCatalog.options.first { it.localeTag == deviceLanguageTag }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val themeLabel = when (config.themeMode) {
                        ThemeMode.SYSTEM -> stringResource(id = R.string.settings_theme_system)
                        ThemeMode.LIGHT -> stringResource(id = R.string.settings_theme_light)
                        ThemeMode.DARK -> stringResource(id = R.string.settings_theme_dark)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_theme_title),
                        subtitle = themeLabel,
                        iconPainter = painterResource(id = R.drawable.ic_palette),
                        showDivider = false,
                        onClick = { showThemeDialog = true },
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_sustained_perf_title),
                        subtitle = if (isSustainedPerformanceSupported) {
                            stringResource(id = R.string.settings_sustained_perf_sub)
                        } else {
                            stringResource(id = R.string.settings_sustained_perf_unsupported)
                        },
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        checked = config.sustainedPerformanceMode && isSustainedPerformanceSupported,
                        enabled = isSustainedPerformanceSupported,
                        showDivider = false,
                        onCheckedChange = onSetSustainedPerformanceMode,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsClickItem(
                        title = stringResource(R.string.settings_app_language_title),
                        subtitle = selectedLanguage.nativeName,
                        iconPainter = painterResource(R.drawable.ic_language),
                        showDivider = false,
                        onClick = { showLanguageDialog = true },
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_updates_title),
                        subtitle = stringResource(id = R.string.settings_updates_version, appVersion),
                        iconPainter = painterResource(id = R.drawable.ic_refresh),
                        checked = config.receiveUpdates,
                        wrapText = true,
                        showDivider = false,
                        onCheckedChange = onSetReceiveUpdates,
                    )
                }
            }
        }
    }

    if (showThemeDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_theme_title),
            options = listOf(
                ThemeMode.SYSTEM to stringResource(id = R.string.settings_theme_system),
                ThemeMode.LIGHT to stringResource(id = R.string.settings_theme_light),
                ThemeMode.DARK to stringResource(id = R.string.settings_theme_dark),
            ),
            selected = config.themeMode,
            onDismiss = { showThemeDialog = false },
            onSelect = onSetThemeMode,
        )
    }

    if (showLanguageDialog) {
        SingleChoiceDialog(
            title = stringResource(R.string.settings_app_language_title),
            options = AppLanguageCatalog.options.map { option -> option to option.nativeName },
            selected = selectedLanguage,
            onDismiss = { showLanguageDialog = false },
            onSelect = { option ->
                showLanguageDialog = false
                AppCompatDelegate.setApplicationLocales(
                    LocaleListCompat.forLanguageTags(option.localeTag),
                )
            },
        )
    }

}

@Composable
fun RomsSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onRefreshRomList: () -> Unit,
    onNavigateBack: () -> Unit,
) {
    val snackbarHostState = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()
    val context = LocalContext.current

    val directoryPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        if (uri != null) {
            viewModel.onRomDirectoryPicked(uri)
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.rom_list_dir_updated))
            }
        }
    }

    LaunchedEffect(Unit) {
        viewModel.messages.collect { msg ->
            if (msg == SettingsMessage.IconCacheCleared) {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_roms_cache_cleared))
            }
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_roms),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        RomsSettingsPane(
            config = config,
            onPickRomDirectory = { directoryPicker.launch(null) },
            onRefreshRomList = {
                onRefreshRomList()
                scope.launch {
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_roms_refreshed))
                }
            },
            onClearIconCache = { viewModel.clearIconCache(onRefreshRomList) },
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun RomsSettingsPane(
    config: PenguinDSConfig,
    onPickRomDirectory: () -> Unit,
    onRefreshRomList: () -> Unit,
    onClearIconCache: () -> Unit,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    var showClearCacheConfirm by rememberSaveable { mutableStateOf(false) }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_roms_dir_title),
                        subtitle = formatTreeUriLabel(config.romDirectoryUri)
                            ?: stringResource(id = R.string.settings_roms_dir_unset),
                        iconPainter = painterResource(id = R.drawable.ic_folder_open),
                        onClick = onPickRomDirectory,
                    )
                    SettingsClickItem(
                        title = stringResource(id = R.string.rom_list_refresh),
                        subtitle = stringResource(id = R.string.settings_roms_refresh_sub),
                        iconPainter = painterResource(id = R.drawable.ic_refresh),
                        enabled = !config.romDirectoryUri.isNullOrBlank(),
                        showDivider = false,
                        onClick = onRefreshRomList,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_roms_clear_cache_title),
                        subtitle = stringResource(id = R.string.settings_roms_clear_cache_sub),
                        iconPainter = painterResource(id = R.drawable.ic_delete),
                        isDestructive = true,
                        showDivider = false,
                        onClick = { showClearCacheConfirm = true },
                    )
                }
            }
        }
    }

    if (showClearCacheConfirm) {
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(id = R.string.settings_roms_clear_cache_confirm_title),
            message = stringResource(id = R.string.settings_roms_clear_cache_confirm_msg),
            confirmLabel = stringResource(id = R.string.settings_roms_clear_cache_action),
            cancelLabel = stringResource(id = R.string.action_cancel),
            onConfirm = {
                showClearCacheConfirm = false
                onClearIconCache()
            },
            onDismiss = { showClearCacheConfirm = false },
        )
    }
}

@Composable
fun SavesSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val saveDirPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        viewModel.onSaveDirectoryPicked(uri)
    }
    val stateDirPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        viewModel.onSavestateDirectoryPicked(uri)
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_saves),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        SavesSettingsPane(
            config = config,
            defaultSavesPath = viewModel.defaultSavesPath,
            defaultStatesPath = viewModel.defaultStatesPath,
            onSetUseRomFolderForSaves = viewModel::setUseRomFolderForSaves,
            onSetConfirmSavestateOverwrite = viewModel::setConfirmSavestateOverwrite,
            onSetConfirmSavestateLoad = viewModel::setConfirmSavestateLoad,
            onSetIncludeSavestateSram = viewModel::setIncludeSavestateSram,
            onPickSaveDirectory = { saveDirPicker.launch(null) },
            onClearCustomSaveDirectory = viewModel::clearCustomSaveDirectory,
            onPickSavestateDirectory = { stateDirPicker.launch(null) },
            onClearCustomSavestateDirectory = viewModel::clearCustomSavestateDirectory,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun SavesSettingsPane(
    config: PenguinDSConfig,
    defaultSavesPath: String,
    defaultStatesPath: String,
    onSetUseRomFolderForSaves: (Boolean) -> Unit,
    onPickSaveDirectory: () -> Unit,
    onClearCustomSaveDirectory: () -> Unit,
    onPickSavestateDirectory: () -> Unit,
    onClearCustomSavestateDirectory: () -> Unit,
    contentPadding: PaddingValues,
    onSetConfirmSavestateOverwrite: (Boolean) -> Unit = {},
    onSetConfirmSavestateLoad: (Boolean) -> Unit = {},
    onSetIncludeSavestateSram: (Boolean) -> Unit = {},
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_saves_use_rom_dir_title),
                        subtitle = stringResource(id = R.string.settings_saves_use_rom_dir_sub),
                        iconPainter = painterResource(id = R.drawable.ic_folder_open),
                        checked = config.useRomFolderForSaves,
                        onCheckedChange = onSetUseRomFolderForSaves,
                    )
                    val saveSub = formatTreeUriLabel(config.saveDirectoryUri)
                        ?: stringResource(id = R.string.settings_dir_default, defaultSavesPath)
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_saves_dir_title),
                        subtitle = saveSub,
                        iconPainter = painterResource(id = R.drawable.ic_save),
                        enabled = !config.useRomFolderForSaves,
                        showDivider = false,
                        footer = if (!config.saveDirectoryUri.isNullOrBlank() && !config.useRomFolderForSaves) {
                            {
                                PenguinDSSecondaryButton(
                                    text = stringResource(id = R.string.settings_dir_reset),
                                    onClick = onClearCustomSaveDirectory,
                                    outlined = true,
                                )
                            }
                        } else null,
                        onClick = onPickSaveDirectory,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_saves_confirm_overwrite_title),
                        subtitle = stringResource(id = R.string.settings_saves_confirm_overwrite_sub),
                        iconPainter = painterResource(id = R.drawable.ic_save),
                        checked = config.confirmSavestateOverwrite,
                        onCheckedChange = onSetConfirmSavestateOverwrite,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_saves_confirm_load_title),
                        subtitle = stringResource(id = R.string.settings_saves_confirm_load_sub),
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        checked = config.confirmSavestateLoad,
                        onCheckedChange = onSetConfirmSavestateLoad,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_saves_include_sram_title),
                        subtitle = stringResource(id = R.string.settings_saves_include_sram_sub),
                        iconPainter = painterResource(id = R.drawable.ic_save),
                        checked = config.includeSavestateSram,
                        showDivider = false,
                        onCheckedChange = onSetIncludeSavestateSram,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val stateSub = formatTreeUriLabel(config.savestateDirectoryUri)
                        ?: stringResource(id = R.string.settings_dir_default, defaultStatesPath)
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_states_dir_title),
                        subtitle = stateSub,
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        showDivider = false,
                        footer = if (!config.savestateDirectoryUri.isNullOrBlank()) {
                            {
                                PenguinDSSecondaryButton(
                                    text = stringResource(id = R.string.settings_dir_reset),
                                    onClick = onClearCustomSavestateDirectory,
                                    outlined = true,
                                )
                            }
                        } else null,
                        onClick = onPickSavestateDirectory,
                    )
                }
            }
        }
    }
}

@Composable
fun VideoSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val context = LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    LaunchedEffect(Unit) {
        viewModel.messages.collect { msg ->
            if (msg == SettingsMessage.LowEndPresetApplied) {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_video_low_end_preset_applied))
            }
        }
    }
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_video),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        VideoSettingsPane(
            config = config,
            onSetFastForwardMultiplier = viewModel::setFastForwardMultiplier,
            onSetFastForwardFrameSkip = viewModel::setFastForwardFrameSkip,
            onSetShowFastForwardIndicator = viewModel::setShowFastForwardIndicator,
            onSetThreadedRender = viewModel::setThreadedRender,
            onSetFrameSkipMode = viewModel::setFrameSkipMode,
            onSetMaxConsecutiveFrameSkips = viewModel::setMaxConsecutiveFrameSkips,
            onSetVideoFilter = viewModel::setVideoFilter,
            onSetShowFpsCounter = viewModel::setShowFpsCounter,
            onSetFpsPosition = viewModel::setFpsPosition,
            onSetScreenArrangement = viewModel::setScreenArrangement,
            onSetKeepMainScreenTop = viewModel::setKeepMainScreenTop,
            onSetEdgeMarkingEnabled = viewModel::setEdgeMarkingEnabled,
            onSetDepth16Bit = viewModel::setDepth16Bit,
            onSetLowBandwidthRgb565 = viewModel::setLowBandwidthRgb565,
            onSetAdaptivePerformance = viewModel::setAdaptivePerformance,
            onSetSafeFrameSkip = viewModel::setSafeFrameSkip,
            onApplyLowEndPreset = viewModel::applyLowEndPreset,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun VideoSettingsPane(
    config: PenguinDSConfig,
    onSetThreadedRender: (Boolean) -> Unit,
    onSetFastForwardMultiplier: (Int) -> Unit = {},
    onSetShowFastForwardIndicator: (Boolean) -> Unit = {},
    onSetVideoFilter: (VideoFilterMode) -> Unit,
    onSetShowFpsCounter: (Boolean) -> Unit,
    onSetFpsPosition: (FpsCounterPosition) -> Unit,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
    onSetFrameSkipMode: (FrameSkipMode) -> Unit = {},
    onSetMaxConsecutiveFrameSkips: (Int) -> Unit = {},
    onSetScreenArrangement: (ScreenArrangement) -> Unit = {},
    onSetKeepMainScreenTop: (Boolean) -> Unit = {},
    onSetEdgeMarkingEnabled: (Boolean) -> Unit = {},
    onSetSafeFrameSkip: (Boolean) -> Unit = {},
    onApplyLowEndPreset: () -> Unit = {},
    onSetDepth16Bit: (Boolean) -> Unit = {},
    onSetLowBandwidthRgb565: (Boolean) -> Unit = {},
    onSetAdaptivePerformance: (Boolean) -> Unit = {},
    onSetFastForwardFrameSkip: (Boolean) -> Unit = {},
    mpStatus: MultiplayerStatus = MultiplayerStatus(),
    onSetMpPlayerName: (String) -> Unit = {},
    onSetMpMode: (MultiplayerMode) -> Unit = {},
    onSetMpMaxPlayers: (Int) -> Unit = {},
    onSetMpPort: (Int) -> Unit = {},
    onSetMpLatencyPreset: (MultiplayerLatencyPreset) -> Unit = {},
    onStartMpDiscovery: () -> Unit = {},
    onStopMpDiscovery: () -> Unit = {},
    onRefreshMpStatus: () -> Unit = {},
    onHostMpRoom: (String, Int, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onJoinMpRoom: (String, String, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onLeaveMpSession: () -> Unit = {},
) {
    var showFilterDialog by rememberSaveable { mutableStateOf(false) }
    var showFpsPosDialog by rememberSaveable { mutableStateOf(false) }
    var showFrameSkipModeDialog by rememberSaveable { mutableStateOf(false) }
    var showFrameSkipLimitDialog by rememberSaveable { mutableStateOf(false) }
    var showArrangementDialog by rememberSaveable { mutableStateOf(false) }
    var showFastForwardSpeedDialog by rememberSaveable { mutableStateOf(false) }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_low_end_preset_title),
                        subtitle = stringResource(id = R.string.settings_video_low_end_preset_sub),
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        showDivider = false,
                        onClick = onApplyLowEndPreset,
                    )
                }
            }
        }

        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val arrangementLabel = when (config.screenArrangement) {
                        ScreenArrangement.NATURAL -> stringResource(id = R.string.screen_arrangement_natural)
                        ScreenArrangement.VERTICAL -> stringResource(id = R.string.screen_arrangement_vertical)
                        ScreenArrangement.HORIZONTAL -> stringResource(id = R.string.screen_arrangement_horizontal)
                        ScreenArrangement.HYBRID -> stringResource(id = R.string.screen_arrangement_hybrid)
                        ScreenArrangement.SINGLE_SCREEN -> stringResource(id = R.string.screen_arrangement_single)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_screen_arrangement_title),
                        subtitle = arrangementLabel,
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        onClick = { showArrangementDialog = true },
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_keep_main_screen_top_title),
                        subtitle = stringResource(id = R.string.settings_keep_main_screen_top_sub),
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        checked = config.keepMainScreenTop,
                        showDivider = false,
                        onCheckedChange = onSetKeepMainScreenTop,
                    )
                }
            }
        }

        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_fps_title),
                        subtitle = stringResource(id = R.string.settings_video_fps_sub),
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        checked = config.showFpsCounter,
                        onCheckedChange = onSetShowFpsCounter,
                    )
                    val posLabel = when (config.fpsPosition) {
                        FpsCounterPosition.TOP_LEFT -> stringResource(id = R.string.settings_fps_top_left)
                        FpsCounterPosition.TOP_RIGHT -> stringResource(id = R.string.settings_fps_top_right)
                        FpsCounterPosition.BOTTOM_LEFT -> stringResource(id = R.string.settings_fps_bottom_left)
                        FpsCounterPosition.BOTTOM_RIGHT -> stringResource(id = R.string.settings_fps_bottom_right)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_fps_pos_title),
                        subtitle = posLabel,
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        enabled = config.showFpsCounter,
                        showDivider = false,
                        onClick = { showFpsPosDialog = true },
                    )
                }
            }
        }

        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val speedLabel = when (config.fastForwardMultiplier) {
                        50 -> stringResource(id = R.string.settings_ff_50)
                        150 -> stringResource(id = R.string.settings_ff_150)
                        200 -> stringResource(id = R.string.settings_ff_200)
                        300 -> stringResource(id = R.string.settings_ff_300)
                        400 -> stringResource(id = R.string.settings_ff_400)
                        else -> stringResource(id = R.string.settings_ff_unlimited)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_ff_multiplier_title),
                        subtitle = speedLabel,
                        iconPainter = painterResource(id = R.drawable.ic_fast_forward),
                        onClick = { showFastForwardSpeedDialog = true },
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_ff_frame_skip_title),
                        subtitle = stringResource(id = R.string.settings_ff_frame_skip_sub),
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        checked = config.fastForwardFrameSkip,
                        onCheckedChange = onSetFastForwardFrameSkip,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_ff_indicator_title),
                        subtitle = stringResource(id = R.string.settings_ff_indicator_sub),
                        iconPainter = painterResource(id = R.drawable.ic_fast_forward),
                        checked = config.showFastForwardIndicator,
                        showDivider = false,
                        onCheckedChange = onSetShowFastForwardIndicator,
                    )
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = PenguinDSSpacing.lg, vertical = PenguinDSSpacing.sm),
                    ) {
                        Text(
                            text = stringResource(id = R.string.settings_ff_physics_warning),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }

        item {
            PenguinDSMaxWidthContainer {
                PenguinDSAccordionSection(
                    title = stringResource(id = R.string.settings_advanced_options),
                    subtitle = stringResource(id = R.string.settings_video_advanced_sub),
                    iconPainter = painterResource(id = R.drawable.ic_tune),
                ) {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_threaded_title),
                        subtitle = stringResource(id = R.string.settings_video_threaded_sub),
                        iconPainter = painterResource(id = R.drawable.ic_chip),
                        checked = config.threadedRender,
                        badges = {
                            PenguinDSBadge(
                                text = stringResource(id = R.string.badge_recommended),
                                tone = PenguinDSBadgeTone.SUCCESS,
                            )
                        },
                        onCheckedChange = onSetThreadedRender,
                    )
                    val frameSkipModeLabel = when (config.frameSkipMode) {
                        FrameSkipMode.NONE -> stringResource(id = R.string.settings_video_frame_skip_none)
                        FrameSkipMode.MANUAL -> stringResource(id = R.string.settings_video_frame_skip_manual)
                        FrameSkipMode.AUTOMATIC -> stringResource(id = R.string.settings_video_frame_skip_automatic)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_frame_skip_mode_title),
                        subtitle = frameSkipModeLabel,
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        onClick = { showFrameSkipModeDialog = true },
                    )
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_frame_skip_limit_title),
                        subtitle = stringResource(
                            id = R.string.settings_video_frame_skip_limit_value,
                            config.maxConsecutiveFrameSkips,
                        ),
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        enabled = config.frameSkipMode != FrameSkipMode.NONE,
                        onClick = { showFrameSkipLimitDialog = true },
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_safe_frame_skip_title),
                        subtitle = stringResource(id = R.string.settings_video_safe_frame_skip_sub),
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        checked = config.safeFrameSkip,
                        enabled = config.frameSkipMode != FrameSkipMode.NONE,
                        onCheckedChange = onSetSafeFrameSkip,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_edge_marking_title),
                        subtitle = stringResource(id = R.string.settings_video_edge_marking_sub),
                        iconPainter = painterResource(id = R.drawable.ic_display),
                        checked = config.edgeMarkingEnabled,
                        onCheckedChange = onSetEdgeMarkingEnabled,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_depth_16bit_title),
                        subtitle = stringResource(id = R.string.settings_video_depth_16bit_sub),
                        iconPainter = painterResource(id = R.drawable.ic_layers),
                        checked = config.depth16Bit,
                        onCheckedChange = onSetDepth16Bit,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_rgb565_title),
                        subtitle = stringResource(id = R.string.settings_video_rgb565_sub),
                        iconPainter = painterResource(id = R.drawable.ic_display),
                        checked = config.lowBandwidthRgb565,
                        onCheckedChange = onSetLowBandwidthRgb565,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_adaptive_perf_title),
                        subtitle = stringResource(id = R.string.settings_video_adaptive_perf_sub),
                        iconPainter = painterResource(id = R.drawable.ic_speed),
                        checked = config.adaptivePerformance,
                        onCheckedChange = onSetAdaptivePerformance,
                    )
                    val filterLabel = when (config.videoFilter) {
                        VideoFilterMode.NEAREST -> stringResource(id = R.string.settings_video_filter_nearest)
                        VideoFilterMode.LINEAR -> stringResource(id = R.string.settings_video_filter_linear)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_filter_title),
                        subtitle = filterLabel,
                        iconPainter = painterResource(id = R.drawable.ic_palette),
                        showDivider = false,
                        onClick = { showFilterDialog = true },
                    )
                }
            }
        }
    }


    if (showFilterDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_filter_title),
            options = listOf(
                VideoFilterMode.NEAREST to stringResource(id = R.string.settings_video_filter_nearest),
                VideoFilterMode.LINEAR to stringResource(id = R.string.settings_video_filter_linear),
            ),
            selected = config.videoFilter,
            onDismiss = { showFilterDialog = false },
            onSelect = onSetVideoFilter,
        )
    }

    if (showFrameSkipModeDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_frame_skip_mode_title),
            options = listOf(
                FrameSkipMode.NONE to stringResource(id = R.string.settings_video_frame_skip_none),
                FrameSkipMode.MANUAL to stringResource(id = R.string.settings_video_frame_skip_manual),
                FrameSkipMode.AUTOMATIC to stringResource(id = R.string.settings_video_frame_skip_automatic),
            ),
            selected = config.frameSkipMode,
            onDismiss = { showFrameSkipModeDialog = false },
            onSelect = onSetFrameSkipMode,
        )
    }

    if (showFrameSkipLimitDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_frame_skip_limit_title),
            options = (0..9).map { count ->
                count to if (count == 0) {
                    stringResource(id = R.string.settings_video_frame_skip_disabled)
                } else {
                    count.toString()
                }
            },
            selected = config.maxConsecutiveFrameSkips,
            onDismiss = { showFrameSkipLimitDialog = false },
            onSelect = onSetMaxConsecutiveFrameSkips,
        )
    }

    if (showArrangementDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_screen_arrangement_title),
            options = listOf(
                ScreenArrangement.NATURAL to stringResource(id = R.string.screen_arrangement_natural),
                ScreenArrangement.VERTICAL to stringResource(id = R.string.screen_arrangement_vertical),
                ScreenArrangement.HORIZONTAL to stringResource(id = R.string.screen_arrangement_horizontal),
                ScreenArrangement.HYBRID to stringResource(id = R.string.screen_arrangement_hybrid),
                ScreenArrangement.SINGLE_SCREEN to stringResource(id = R.string.screen_arrangement_single),
            ),
            selected = config.screenArrangement,
            onDismiss = { showArrangementDialog = false },
            onSelect = onSetScreenArrangement,
        )
    }

    if (showFastForwardSpeedDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_ff_multiplier_title),
            options = FastForwardSpeed.options.map { percent ->
                percent to when (percent) {
                    50 -> stringResource(id = R.string.settings_ff_50)
                    150 -> stringResource(id = R.string.settings_ff_150)
                    200 -> stringResource(id = R.string.settings_ff_200)
                    300 -> stringResource(id = R.string.settings_ff_300)
                    400 -> stringResource(id = R.string.settings_ff_400)
                    else -> stringResource(id = R.string.settings_ff_unlimited)
                }
            },
            selected = config.fastForwardMultiplier,
            onDismiss = { showFastForwardSpeedDialog = false },
            onSelect = onSetFastForwardMultiplier,
        )
    }

    if (showFpsPosDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_fps_pos_title),
            options = listOf(
                FpsCounterPosition.TOP_LEFT to stringResource(id = R.string.settings_fps_top_left),
                FpsCounterPosition.TOP_RIGHT to stringResource(id = R.string.settings_fps_top_right),
                FpsCounterPosition.BOTTOM_LEFT to stringResource(id = R.string.settings_fps_bottom_left),
                FpsCounterPosition.BOTTOM_RIGHT to stringResource(id = R.string.settings_fps_bottom_right),
            ),
            selected = config.fpsPosition,
            onDismiss = { showFpsPosDialog = false },
            onSelect = onSetFpsPosition,
        )
    }

}

@Composable
fun AudioSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val context = LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    val scope = rememberCoroutineScope()

    val micPermissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission(),
    ) { granted ->
        if (granted) {
            viewModel.setMicSource(MicSourceMode.DEVICE_MIC)
        } else {
            viewModel.setMicSource(MicSourceMode.SILENCE)
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_mic_permission_denied))
            }
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_audio),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        AudioSettingsPane(
            config = config,
            onSetAudioVolume = viewModel::setAudioVolume,
            onPreviewAudioVolume = {
                if (NativeEmulatorBridge.isAvailable) {
                    NativeBridge.setAudioVolume(it.roundToInt().coerceIn(0, 100))
                }
            },
            onSetAudioEnabled = viewModel::setAudioEnabled,
            onSetAudioLatency = viewModel::setAudioLatency,
            onSetAudioInterpolation = viewModel::setAudioInterpolation,
            onSetAudioBitDepth = viewModel::setAudioBitDepth,
            onSelectMicSource = { selected ->
                if (selected == MicSourceMode.DEVICE_MIC) {
                    val granted = ContextCompat.checkSelfPermission(
                        context,
                        Manifest.permission.RECORD_AUDIO,
                    ) == PackageManager.PERMISSION_GRANTED
                    if (granted) {
                        viewModel.setMicSource(MicSourceMode.DEVICE_MIC)
                    } else {
                        micPermissionLauncher.launch(Manifest.permission.RECORD_AUDIO)
                    }
                } else {
                    viewModel.setMicSource(selected)
                }
            },
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun AudioSettingsPane(
    config: PenguinDSConfig,
    onSetAudioVolume: (Int) -> Unit,
    onPreviewAudioVolume: (Float) -> Unit = {},
    onSetAudioLatency: (AudioLatencyMode) -> Unit,
    onSetAudioInterpolation: (AudioInterpolationMode) -> Unit,
    onSelectMicSource: (MicSourceMode) -> Unit,
    onSetAudioEnabled: (Boolean) -> Unit = {},
    onSetAudioBitDepth: (AudioBitDepthMode) -> Unit = {},
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    var showLatencyDialog by rememberSaveable { mutableStateOf(false) }
    var showInterpDialog by rememberSaveable { mutableStateOf(false) }
    var showBitDepthDialog by rememberSaveable { mutableStateOf(false) }
    var showMicDialog by rememberSaveable { mutableStateOf(false) }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_audio_enabled_title),
                        subtitle = stringResource(id = R.string.settings_audio_enabled_sub),
                        checked = config.audioEnabled,
                        iconPainter = painterResource(id = R.drawable.ic_volume_up),
                        onCheckedChange = onSetAudioEnabled,
                    )
                    SnoSlider(
                        title = stringResource(id = R.string.settings_audio_volume_title),
                        value = config.audioVolume.toFloat(),
                        valueRange = 0f..100f,
                        formatValue = { "${it.roundToInt()}%" },
                        iconPainter = painterResource(id = R.drawable.ic_equalizer),
                        enabled = config.audioEnabled,
                        showDivider = false,
                        onValueChangeFinished = { onSetAudioVolume(it.roundToInt()) },
                        onPreviewValueChange = onPreviewAudioVolume,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val latencyLabel = when (config.audioLatency) {
                        AudioLatencyMode.LOW -> stringResource(id = R.string.settings_audio_latency_low)
                        AudioLatencyMode.MEDIUM -> stringResource(id = R.string.settings_audio_latency_medium)
                        AudioLatencyMode.HIGH -> stringResource(id = R.string.settings_audio_latency_high)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_audio_latency_title),
                        subtitle = latencyLabel,
                        iconPainter = painterResource(id = R.drawable.ic_schedule),
                        enabled = config.audioEnabled,
                        onClick = { showLatencyDialog = true },
                    )
                    val interpLabel = when (config.audioInterpolation) {
                        AudioInterpolationMode.NONE -> stringResource(id = R.string.settings_audio_interp_none)
                        AudioInterpolationMode.LINEAR -> stringResource(id = R.string.settings_audio_interp_linear)
                        AudioInterpolationMode.COSINE -> stringResource(id = R.string.settings_audio_interp_cosine)
                        AudioInterpolationMode.CUBIC -> stringResource(id = R.string.settings_audio_interp_cubic)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_audio_interp_title),
                        subtitle = interpLabel,
                        iconPainter = painterResource(id = R.drawable.ic_waves),
                        enabled = config.audioEnabled,
                        onClick = { showInterpDialog = true },
                    )
                    val bitDepthLabel = when (config.audioBitDepth) {
                        AudioBitDepthMode.AUTOMATIC -> stringResource(id = R.string.settings_audio_bit_depth_auto)
                        AudioBitDepthMode.BITS_10 -> stringResource(id = R.string.settings_audio_bit_depth_10)
                        AudioBitDepthMode.BITS_16 -> stringResource(id = R.string.settings_audio_bit_depth_16)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_audio_bit_depth_title),
                        subtitle = bitDepthLabel,
                        iconPainter = painterResource(id = R.drawable.ic_tune),
                        enabled = config.audioEnabled,
                        showDivider = false,
                        onClick = { showBitDepthDialog = true },
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val micLabel = when (config.micSource) {
                        MicSourceMode.SILENCE -> stringResource(id = R.string.settings_mic_silence)
                        MicSourceMode.WHITE_NOISE -> stringResource(id = R.string.settings_mic_noise)
                        MicSourceMode.DEVICE_MIC -> stringResource(id = R.string.settings_mic_device)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_audio_mic_title),
                        subtitle = micLabel,
                        iconPainter = painterResource(id = R.drawable.ic_mic),
                        enabled = config.audioEnabled,
                        showDivider = false,
                        onClick = { showMicDialog = true },
                    )
                }
            }
        }
    }

    if (showLatencyDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_audio_latency_title),
            options = listOf(
                AudioLatencyMode.LOW to stringResource(id = R.string.settings_audio_latency_low),
                AudioLatencyMode.MEDIUM to stringResource(id = R.string.settings_audio_latency_medium),
                AudioLatencyMode.HIGH to stringResource(id = R.string.settings_audio_latency_high),
            ),
            selected = config.audioLatency,
            onDismiss = { showLatencyDialog = false },
            onSelect = onSetAudioLatency,
        )
    }

    if (showInterpDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_audio_interp_title),
            options = listOf(
                AudioInterpolationMode.NONE to stringResource(id = R.string.settings_audio_interp_none),
                AudioInterpolationMode.LINEAR to stringResource(id = R.string.settings_audio_interp_linear),
                AudioInterpolationMode.COSINE to stringResource(id = R.string.settings_audio_interp_cosine),
                AudioInterpolationMode.CUBIC to stringResource(id = R.string.settings_audio_interp_cubic),
            ),
            selected = config.audioInterpolation,
            onDismiss = { showInterpDialog = false },
            onSelect = onSetAudioInterpolation,
        )
    }

    if (showBitDepthDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_audio_bit_depth_title),
            options = listOf(
                AudioBitDepthMode.AUTOMATIC to stringResource(id = R.string.settings_audio_bit_depth_auto),
                AudioBitDepthMode.BITS_10 to stringResource(id = R.string.settings_audio_bit_depth_10),
                AudioBitDepthMode.BITS_16 to stringResource(id = R.string.settings_audio_bit_depth_16),
            ),
            selected = config.audioBitDepth,
            onDismiss = { showBitDepthDialog = false },
            onSelect = onSetAudioBitDepth,
        )
    }

    if (showMicDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_audio_mic_title),
            options = listOf(
                MicSourceMode.SILENCE to stringResource(id = R.string.settings_mic_silence),
                MicSourceMode.WHITE_NOISE to stringResource(id = R.string.settings_mic_noise),
                MicSourceMode.DEVICE_MIC to stringResource(id = R.string.settings_mic_device),
            ),
            selected = config.micSource,
            onDismiss = { showMicDialog = false },
            onSelect = onSelectMicSource,
        )
    }
}

@Composable
internal fun settingsContentPadding(innerPadding: PaddingValues): PaddingValues {
    val layoutDirection = LocalLayoutDirection.current
    return PaddingValues(
        start = innerPadding.calculateStartPadding(layoutDirection) + PenguinDSSpacing.lg,
        top = innerPadding.calculateTopPadding() + PenguinDSSpacing.lg,
        end = innerPadding.calculateEndPadding(layoutDirection) + PenguinDSSpacing.lg,
        bottom = innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg,
    )
}

private fun formatTreeUriLabel(uriString: String?): String? {
    if (uriString.isNullOrBlank()) return null
    val decoded = Uri.decode(uriString)
    val afterTree = decoded.substringAfter("/tree/", missingDelimiterValue = decoded)
    return afterTree.ifBlank { decoded }
}

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun SettingsHomeAndTwoPanePreview() {
    PenguinDSTheme {
        SettingsScreenContent(
            config = PenguinDSConfig(),
            biosStatus = CustomBiosStatus(hasArm9 = false, hasArm7 = false, hasFirmware = false),
            isSustainedPerformanceSupported = true,
            defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
            defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
            initialPane = SettingsPane.VIDEO,
            onSelectCategory = {},
            onOpenAbout = {},
            onNavigateBack = {},
        )
    }
}

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun VideoSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "Video", onNavigateBack = {}) { innerPadding ->
            VideoSettingsPane(
                config = PenguinDSConfig(),
                onSetThreadedRender = {},
                onSetVideoFilter = {},
                onSetShowFpsCounter = {},
                onSetFpsPosition = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun GeneralSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "General", onNavigateBack = {}) { innerPadding ->
            GeneralSettingsPane(
                config = PenguinDSConfig(),
                isSustainedPerformanceSupported = true,
                onSetThemeMode = {},
                onSetSustainedPerformanceMode = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun RomsSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "ROMs", onNavigateBack = {}) { innerPadding ->
            RomsSettingsPane(
                config = PenguinDSConfig(romDirectoryUri = "content://com.android.externalstorage/tree/primary%3AROMs"),
                onPickRomDirectory = {},
                onRefreshRomList = {},
                onClearIconCache = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun SavesSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "Guardado", onNavigateBack = {}) { innerPadding ->
            SavesSettingsPane(
                config = PenguinDSConfig(saveDirectoryUri = "content://com.android.externalstorage/tree/primary%3APenguinDS%2FSaves"),
                defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
                defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
                onSetUseRomFolderForSaves = {},
                onPickSaveDirectory = {},
                onClearCustomSaveDirectory = {},
                onPickSavestateDirectory = {},
                onClearCustomSavestateDirectory = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun AudioSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "Audio", onNavigateBack = {}) { innerPadding ->
            AudioSettingsPane(
                config = PenguinDSConfig(),
                onSetAudioVolume = {},
                onSetAudioLatency = {},
                onSetAudioInterpolation = {},
                onSetAudioBitDepth = {},
                onSelectMicSource = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}
