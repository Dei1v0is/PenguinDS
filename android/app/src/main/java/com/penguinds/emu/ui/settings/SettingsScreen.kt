package com.penguinds.emu.ui.settings

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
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
import androidx.compose.material3.LinearProgressIndicator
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
import com.penguinds.emu.data.ControllerSkin
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.FrameSkipMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.ThemeMode
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.diagnostics.DiagnosticsSettingsPane
import com.penguinds.emu.ui.about.AboutContent
import com.penguinds.emu.ui.about.GplLicenseDialog
import com.penguinds.emu.ui.about.ThirdPartyNoticesDialog
import com.penguinds.emu.ui.romlist.RomListViewModel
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
    DIAGNOSTICS,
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
    DIAGNOSTICS,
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
    SettingsPane.DIAGNOSTICS -> SettingsCategory.DIAGNOSTICS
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
    romListViewModel: RomListViewModel? = null,
    onOpenControlLayout: () -> Unit = {},
    onOpenKeyMapping: () -> Unit = {},
    onLaunchP2PGame: (String, String) -> Unit = { _, _ -> },
    onLaunchFirmware: () -> Unit = {},
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val snackbarHostState = remember { SnackbarHostState() }
    val biosStatus by viewModel.biosStatus.collectAsStateWithLifecycle()
    val updateState by viewModel.updateState.collectAsStateWithLifecycle()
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
                SettingsMessage.TouchLayoutRecentered ->
                    snackbarHostState.showSnackbar(context.getString(R.string.settings_input_layout_recenter_done))
                else -> Unit
            }
        }
    }

    SettingsScreenContent(
        config = config,
        biosStatus = biosStatus,
        viewModel = viewModel,
        romListViewModel = romListViewModel,
        updateState = updateState,
        onCheckOrDownloadUpdate = {
            when (val st = updateState) {
                is UpdateUiState.Available -> viewModel.downloadAndInstallUpdate(st.manifest)
                is UpdateUiState.ReadyToInstall -> viewModel.installDownloadedUpdate()
                is UpdateUiState.Error -> if (st.manifest != null) {
                    viewModel.downloadAndInstallUpdate(st.manifest)
                } else {
                    viewModel.checkForUpdates(manual = true, showPromptIfAvailable = true)
                }
                UpdateUiState.Checking, is UpdateUiState.Downloading -> Unit
                else -> viewModel.checkForUpdates(manual = true, showPromptIfAvailable = true)
            }
        },
        onLaunchP2PGame = onLaunchP2PGame,
        onLaunchFirmware = onLaunchFirmware,
        isSustainedPerformanceSupported = viewModel.isSustainedPerformanceSupported,
        defaultSavesPath = viewModel.defaultSavesPath,
        defaultStatesPath = viewModel.defaultStatesPath,
        snackbarHostState = snackbarHostState,
        onSelectCategory = onSelectCategory,
        onOpenAbout = onOpenAbout,
        onNavigateBack = onNavigateBack,
        onSetThemeMode = viewModel::setThemeMode,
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
        onSetHardware3D = viewModel::setHardware3D,
        onSetThreadedRender = viewModel::setThreadedRender,
        onSetEdgeMarkingEnabled = viewModel::setEdgeMarkingEnabled,
        onSetDepth16Bit = viewModel::setDepth16Bit,
        onSetLowBandwidthRgb565 = viewModel::setLowBandwidthRgb565,
        onSetUseVulkan = viewModel::setUseVulkan,
        onSetAdaptivePerformance = viewModel::setAdaptivePerformance,
        onSetFrameSkipMode = viewModel::setFrameSkipMode,
        onSetMaxConsecutiveFrameSkips = viewModel::setMaxConsecutiveFrameSkips,
        onSetSafeFrameSkip = viewModel::setSafeFrameSkip,
        onSetVideoFilter = viewModel::setVideoFilter,
        onSetShowFpsCounter = viewModel::setShowFpsCounter,
        onSetFpsPosition = viewModel::setFpsPosition,
        onSetScreenArrangement = viewModel::setScreenArrangement,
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
        onSetControllerSkin = viewModel::setControllerSkin,
        onSetHideControlsWithGamepad = viewModel::setHideControlsWithGamepad,
        onSetHapticFeedback = viewModel::setHapticFeedback,
        onSetDisableBackButton = viewModel::setDisableBackButton,
        onOpenControlLayout = onOpenControlLayout,
        onOpenKeyMapping = onOpenKeyMapping,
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
    onSetHardware3D: (Boolean) -> Unit = {},
    onSetThreadedRender: (Boolean) -> Unit = {},
    onSetVideoFilter: (VideoFilterMode) -> Unit = {},
    onSetShowFpsCounter: (Boolean) -> Unit = {},
    onSetFpsPosition: (FpsCounterPosition) -> Unit = {},
    onSetScreenArrangement: (ScreenArrangement) -> Unit = {},
    onSetAudioVolume: (Int) -> Unit = {},
    onPreviewAudioVolume: (Float) -> Unit = {},
    onSetAudioEnabled: (Boolean) -> Unit = {},
    onSetAudioLatency: (AudioLatencyMode) -> Unit = {},
    onSetAudioInterpolation: (AudioInterpolationMode) -> Unit = {},
    onSetAudioBitDepth: (AudioBitDepthMode) -> Unit = {},
    onSelectMicSource: (MicSourceMode) -> Unit = {},
    onSetLeftHandedMode: (Boolean) -> Unit = {},
    onSetControllerSkin: (ControllerSkin) -> Unit = {},
    onSetHideControlsWithGamepad: (Boolean) -> Unit = {},
    onSetHapticFeedback: (Boolean) -> Unit = {},
    onSetDisableBackButton: (Boolean) -> Unit = {},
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
    onSetUseVulkan: (Boolean) -> Unit = {},
    onSetAdaptivePerformance: (Boolean) -> Unit = {},
    viewModel: SettingsViewModel? = null,
    romListViewModel: RomListViewModel? = null,
    updateState: UpdateUiState = UpdateUiState.Idle,
    onCheckOrDownloadUpdate: () -> Unit = {},
    onLaunchP2PGame: (String, String) -> Unit = { _, _ -> },
    onLaunchFirmware: () -> Unit = {},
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
                                updateState = updateState,
                                onCheckOrDownloadUpdate = onCheckOrDownloadUpdate,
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
                                onSetHardware3D = onSetHardware3D,
                                onSetThreadedRender = onSetThreadedRender,
                                onSetFrameSkipMode = onSetFrameSkipMode,
                                onSetMaxConsecutiveFrameSkips = onSetMaxConsecutiveFrameSkips,
                                onSetVideoFilter = onSetVideoFilter,
                                onSetShowFpsCounter = onSetShowFpsCounter,
                                onSetFpsPosition = onSetFpsPosition,
                                onSetScreenArrangement = onSetScreenArrangement,
                                onSetEdgeMarkingEnabled = onSetEdgeMarkingEnabled,
                                onSetDepth16Bit = onSetDepth16Bit,
                                onSetLowBandwidthRgb565 = onSetLowBandwidthRgb565,
                                onSetUseVulkan = onSetUseVulkan,
                                onSetAdaptivePerformance = onSetAdaptivePerformance,
                                onSetSafeFrameSkip = onSetSafeFrameSkip,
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
                            SettingsPane.MULTIPLAYER -> MultiplayerSettingsPane(
                                contentPadding = rightPadding,
                                config = config,
                                viewModel = viewModel,
                                romListViewModel = romListViewModel,
                                onLaunchP2PGame = onLaunchP2PGame,
                                onLaunchFirmware = onLaunchFirmware,
                            )
                            SettingsPane.INPUT -> InputSettingsPane(
                                config = config,
                                onSetLeftHanded = onSetLeftHandedMode,
                                onSetControllerSkin = onSetControllerSkin,
                                onSetHideGamepad = onSetHideControlsWithGamepad,
                                onSetHaptic = onSetHapticFeedback,
                                onSetDisableBackButton = onSetDisableBackButton,
                                onOpenControlLayout = onOpenControlLayout,
                                onOpenKeyMapping = onOpenKeyMapping,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.DIAGNOSTICS -> if (viewModel != null) {
                                DiagnosticsSettingsPane(
                                    config = config,
                                    viewModel = viewModel,
                                    snackbarHostState = snackbarHostState,
                                    contentPadding = rightPadding,
                                )
                            }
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
        item(key = "sec_app") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_app))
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
                            showDivider = false,
                            onClick = { onSelectPane(SettingsPane.SAVES) },
                        )
                    }
                }
            }
        }
        item(key = "sec_emu") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_emulation))
                    PenguinDSCard {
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
                            showDivider = false,
                            onClick = { onSelectPane(SettingsPane.AUDIO) },
                        )
                    }
                }
            }
        }
        item(key = "sec_controls") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_controls_net))
                    PenguinDSCard {
                        SettingsCategoryRow(
                            title = stringResource(id = R.string.settings_cat_input),
                            subtitle = stringResource(id = R.string.settings_cat_input_sub),
                            iconPainter = painterResource(id = R.drawable.ic_gamepad),
                            selected = selectedPane == SettingsPane.INPUT,
                            onClick = { onSelectPane(SettingsPane.INPUT) },
                        )
                        SettingsCategoryRow(
                            title = stringResource(id = R.string.settings_cat_multiplayer),
                            subtitle = stringResource(id = R.string.settings_cat_multiplayer_sub),
                            iconPainter = painterResource(id = R.drawable.ic_multiplayer_mp),
                            selected = selectedPane == SettingsPane.MULTIPLAYER,
                            showDivider = false,
                            onClick = { onSelectPane(SettingsPane.MULTIPLAYER) },
                        )
                    }
                }
            }
        }
        item(key = "sec_info") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_info))
                    PenguinDSCard {
                        SettingsCategoryRow(
                            title = stringResource(id = R.string.settings_cat_diagnostics),
                            subtitle = stringResource(id = R.string.settings_cat_diagnostics_sub),
                            iconPainter = painterResource(id = R.drawable.ic_speed),
                            selected = selectedPane == SettingsPane.DIAGNOSTICS,
                            onClick = { onSelectPane(SettingsPane.DIAGNOSTICS) },
                        )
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
}

@Composable
fun GeneralSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val updateState by viewModel.updateState.collectAsStateWithLifecycle()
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
            updateState = updateState,
            onCheckOrDownloadUpdate = {
                when (val st = updateState) {
                    is UpdateUiState.Available -> viewModel.downloadAndInstallUpdate(st.manifest)
                    is UpdateUiState.ReadyToInstall -> viewModel.installDownloadedUpdate()
                    is UpdateUiState.Error -> if (st.manifest != null) {
                        viewModel.downloadAndInstallUpdate(st.manifest)
                    } else {
                        viewModel.checkForUpdates(manual = true, showPromptIfAvailable = true)
                    }
                    UpdateUiState.Checking, is UpdateUiState.Downloading -> Unit
                    else -> viewModel.checkForUpdates(manual = true, showPromptIfAvailable = true)
                }
            },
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
    updateState: UpdateUiState = UpdateUiState.Idle,
    onCheckOrDownloadUpdate: () -> Unit = {},
    modifier: Modifier = Modifier,
) {
    var showThemeDialog by rememberSaveable { mutableStateOf(false) }
    var showLanguageDialog by rememberSaveable { mutableStateOf(false) }
    val context = LocalContext.current
    val notifPermissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission(),
    ) { _ ->
        // Even if notification permission is denied, manual in-app updates remain active.
    }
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
        item(key = "gen_ui") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_interface))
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
                            onClick = { showThemeDialog = true },
                        )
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
        }
        item(key = "gen_perf") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_perf))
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
                            onCheckedChange = onSetSustainedPerformanceMode,
                        )
                        SettingsSwitchItem(
                            title = stringResource(id = R.string.settings_updates_title),
                            subtitle = stringResource(id = R.string.settings_updates_version, appVersion),
                            iconPainter = painterResource(id = R.drawable.ic_refresh),
                            checked = config.receiveUpdates,
                            wrapText = true,
                            onCheckedChange = { enabled ->
                                onSetReceiveUpdates(enabled)
                                if (enabled && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                                    val granted = ContextCompat.checkSelfPermission(
                                        context,
                                        Manifest.permission.POST_NOTIFICATIONS,
                                    ) == PackageManager.PERMISSION_GRANTED
                                    if (!granted) {
                                        notifPermissionLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
                                    }
                                }
                            },
                        )
                        val updateTitle = when (val st = updateState) {
                            is UpdateUiState.Available -> stringResource(
                                id = R.string.settings_updates_action_title_version,
                                st.manifest.version,
                            )
                            is UpdateUiState.Downloading -> stringResource(
                                id = R.string.settings_updates_action_title_version,
                                st.manifest.version,
                            )
                            is UpdateUiState.ReadyToInstall -> stringResource(
                                id = R.string.settings_updates_action_install_ready,
                                st.manifest.version,
                            )
                            else -> stringResource(id = R.string.settings_updates_action_title)
                        }
                        val updateSubtitle = when (val st = updateState) {
                            UpdateUiState.Idle -> stringResource(id = R.string.settings_updates_action_sub_idle)
                            UpdateUiState.Checking -> stringResource(id = R.string.settings_updates_action_checking)
                            is UpdateUiState.UpToDate -> stringResource(
                                id = R.string.settings_updates_action_up_to_date,
                                st.installedVersion,
                            )
                            UpdateUiState.NoRelease -> stringResource(id = R.string.settings_updates_action_no_release)
                            is UpdateUiState.Available -> st.manifest.notes.lineSequence()
                                .map { it.trim() }
                                .firstOrNull { it.isNotEmpty() }
                                ?: stringResource(id = R.string.settings_updates_notes_empty)
                            is UpdateUiState.Downloading -> if (st.progressPercent != null) {
                                stringResource(
                                    id = R.string.settings_updates_action_downloading,
                                    st.manifest.version,
                                    st.progressPercent,
                                )
                            } else {
                                stringResource(
                                    id = R.string.settings_updates_action_downloading_indeterminate,
                                    st.manifest.version,
                                )
                            }
                            is UpdateUiState.ReadyToInstall -> when {
                                st.needsPermission -> stringResource(
                                    id = R.string.settings_updates_action_needs_permission,
                                )
                                st.installFailed -> stringResource(
                                    id = R.string.settings_updates_action_install_failed,
                                )
                                else -> stringResource(
                                    id = R.string.settings_updates_action_install_ready_sub,
                                )
                            }
                            is UpdateUiState.Error -> stringResource(
                                id = R.string.settings_updates_action_error,
                                st.message,
                            )
                        }
                        val updateBusy = updateState is UpdateUiState.Checking ||
                            updateState is UpdateUiState.Downloading
                        SettingsClickItem(
                            title = updateTitle,
                            subtitle = updateSubtitle,
                            iconPainter = painterResource(id = R.drawable.ic_refresh),
                            enabled = !updateBusy,
                            showDivider = false,
                            subtitleMaxLines = 3,
                            footer = if (updateState is UpdateUiState.Downloading) {
                                {
                                    val pct = updateState.progressPercent
                                    if (pct != null) {
                                        LinearProgressIndicator(
                                            progress = { pct / 100f },
                                            modifier = Modifier
                                                .fillMaxWidth()
                                                .padding(top = PenguinDSSpacing.xs),
                                            color = PenguinDSTheme.colors.accent,
                                        )
                                    } else {
                                        LinearProgressIndicator(
                                            modifier = Modifier
                                                .fillMaxWidth()
                                                .padding(top = PenguinDSSpacing.xs),
                                            color = PenguinDSTheme.colors.accent,
                                        )
                                    }
                                }
                            } else {
                                null
                            },
                            onClick = onCheckOrDownloadUpdate,
                        )
                    }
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
        item(key = "roms_lib") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_library))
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
        }
        item(key = "roms_maint") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_maintenance))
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
        item(key = "saves_paths") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_paths))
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
        item(key = "saves_states") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_savestates))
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
                            iconPainter = painterResource(id = R.drawable.ic_chip),
                            checked = config.includeSavestateSram,
                            showDivider = false,
                            onCheckedChange = onSetIncludeSavestateSram,
                        )
                    }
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
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_video),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        VideoSettingsPane(
            config = config,
            onSetHardware3D = viewModel::setHardware3D,
            onSetThreadedRender = viewModel::setThreadedRender,
            onSetFrameSkipMode = viewModel::setFrameSkipMode,
            onSetMaxConsecutiveFrameSkips = viewModel::setMaxConsecutiveFrameSkips,
            onSetVideoFilter = viewModel::setVideoFilter,
            onSetShowFpsCounter = viewModel::setShowFpsCounter,
            onSetFpsPosition = viewModel::setFpsPosition,
            onSetScreenArrangement = viewModel::setScreenArrangement,
            onSetEdgeMarkingEnabled = viewModel::setEdgeMarkingEnabled,
            onSetDepth16Bit = viewModel::setDepth16Bit,
            onSetLowBandwidthRgb565 = viewModel::setLowBandwidthRgb565,
            onSetUseVulkan = viewModel::setUseVulkan,
            onSetAdaptivePerformance = viewModel::setAdaptivePerformance,
            onSetSafeFrameSkip = viewModel::setSafeFrameSkip,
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
    onSetVideoFilter: (VideoFilterMode) -> Unit,
    onSetShowFpsCounter: (Boolean) -> Unit,
    onSetFpsPosition: (FpsCounterPosition) -> Unit,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
    onSetHardware3D: (Boolean) -> Unit = {},
    onSetFrameSkipMode: (FrameSkipMode) -> Unit = {},
    onSetMaxConsecutiveFrameSkips: (Int) -> Unit = {},
    onSetScreenArrangement: (ScreenArrangement) -> Unit = {},
    onSetEdgeMarkingEnabled: (Boolean) -> Unit = {},
    onSetSafeFrameSkip: (Boolean) -> Unit = {},
    onSetDepth16Bit: (Boolean) -> Unit = {},
    onSetLowBandwidthRgb565: (Boolean) -> Unit = {},
    onSetUseVulkan: (Boolean) -> Unit = {},
    onSetAdaptivePerformance: (Boolean) -> Unit = {},
    viewModel: SettingsViewModel? = null,
    romListViewModel: RomListViewModel? = null,
    updateState: UpdateUiState = UpdateUiState.Idle,
    onCheckOrDownloadUpdate: () -> Unit = {},
) {
    var showFilterDialog by rememberSaveable { mutableStateOf(false) }
    var showFpsPosDialog by rememberSaveable { mutableStateOf(false) }
    var showFrameSkipModeDialog by rememberSaveable { mutableStateOf(false) }
    var showFrameSkipLimitDialog by rememberSaveable { mutableStateOf(false) }
    var showArrangementDialog by rememberSaveable { mutableStateOf(false) }
    val normalizedArrangement = if (config.screenArrangement == ScreenArrangement.HORIZONTAL) {
        ScreenArrangement.HORIZONTAL
    } else {
        ScreenArrangement.VERTICAL
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item(key = "vid_screen") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_screen))
                    PenguinDSCard {
                        val arrangementLabel = if (normalizedArrangement == ScreenArrangement.HORIZONTAL) {
                            stringResource(id = R.string.screen_arrangement_horizontal)
                        } else {
                            stringResource(id = R.string.screen_arrangement_vertical)
                        }
                        SettingsClickItem(
                            title = stringResource(id = R.string.settings_screen_arrangement_title),
                            subtitle = arrangementLabel,
                            iconPainter = painterResource(id = R.drawable.ic_layers),
                            onClick = { showArrangementDialog = true },
                        )
                        val filterLabel = when (config.videoFilter) {
                            VideoFilterMode.NEAREST -> stringResource(id = R.string.settings_video_filter_nearest)
                            VideoFilterMode.LINEAR -> stringResource(id = R.string.settings_video_filter_linear)
                        }
                        SettingsClickItem(
                            title = stringResource(id = R.string.settings_video_filter_title),
                            subtitle = filterLabel,
                            iconPainter = painterResource(id = R.drawable.ic_palette),
                            onClick = { showFilterDialog = true },
                        )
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
                            iconPainter = painterResource(id = R.drawable.ic_tune),
                            enabled = config.showFpsCounter,
                            showDivider = false,
                            onClick = { showFpsPosDialog = true },
                        )
                    }
                }
            }
        }
        item(key = "vid_perf") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_perf))
                    PenguinDSCard {
                        SettingsSwitchItem(
                            title = stringResource(id = R.string.settings_video_hardware_3d_title),
                            subtitle = stringResource(id = R.string.settings_video_hardware_3d_sub),
                            iconPainter = painterResource(id = R.drawable.ic_chip),
                            checked = config.hardware3D,
                            badges = {
                                PenguinDSBadge(
                                    text = stringResource(id = R.string.badge_recommended),
                                    tone = PenguinDSBadgeTone.SUCCESS,
                                )
                            },
                            onCheckedChange = onSetHardware3D,
                        )
                        SettingsSwitchItem(
                            title = stringResource(id = R.string.settings_video_threaded_title),
                            subtitle = stringResource(id = R.string.settings_video_threaded_sub),
                            iconPainter = painterResource(id = R.drawable.ic_chip),
                            checked = config.threadedRender,
                            enabled = !config.hardware3D,
                            onCheckedChange = onSetThreadedRender,
                        )
                        SettingsSwitchItem(
                            title = stringResource(id = R.string.settings_video_adaptive_perf_title),
                            subtitle = stringResource(id = R.string.settings_video_adaptive_perf_sub),
                            iconPainter = painterResource(id = R.drawable.ic_speed),
                            checked = config.adaptivePerformance,
                            onCheckedChange = onSetAdaptivePerformance,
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
                            showDivider = false,
                            onCheckedChange = onSetSafeFrameSkip,
                        )
                    }
                }
            }
        }
        item(key = "vid_quality") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_quality))
                    PenguinDSCard {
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
                            enabled = !config.hardware3D,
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
                            title = stringResource(id = R.string.settings_video_use_vulkan_title),
                            subtitle = stringResource(id = R.string.settings_video_use_vulkan_sub),
                            iconPainter = painterResource(id = R.drawable.ic_speed),
                            checked = config.useVulkan,
                            showDivider = false,
                            onCheckedChange = onSetUseVulkan,
                        )
                    }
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
                ScreenArrangement.VERTICAL to stringResource(id = R.string.screen_arrangement_vertical),
                ScreenArrangement.HORIZONTAL to stringResource(id = R.string.screen_arrangement_horizontal),
            ),
            selected = normalizedArrangement,
            onDismiss = { showArrangementDialog = false },
            onSelect = onSetScreenArrangement,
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
        item(key = "aud_out") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_audio_out))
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
                            onValueChangeFinished = { onSetAudioVolume(it.roundToInt()) },
                            onPreviewValueChange = onPreviewAudioVolume,
                        )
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
                            showDivider = false,
                            onClick = { showLatencyDialog = true },
                        )
                    }
                }
            }
        }
        item(key = "aud_synth") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_audio_synth))
                    PenguinDSCard {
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
        }
        item(key = "aud_mic") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_group_audio_mic))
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
                            enabled = true,
                            showDivider = false,
                            onClick = { showMicDialog = true },
                        )
                    }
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
