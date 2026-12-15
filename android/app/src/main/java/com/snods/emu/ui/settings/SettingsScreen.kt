package com.snods.emu.ui.settings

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
import com.snods.emu.R
import com.snods.emu.NativeBridge
import com.snods.emu.data.AudioInterpolationMode
import com.snods.emu.data.AudioBitDepthMode
import com.snods.emu.data.AudioLatencyMode
import com.snods.emu.data.BiosFileKind
import com.snods.emu.data.CustomBiosStatus
import com.snods.emu.data.FpsCounterPosition
import com.snods.emu.data.InternalResolution
import com.snods.emu.data.MicSourceMode
import com.snods.emu.data.VideoRendererRegistry
import com.snods.emu.data.PenguinDSConfig
import com.snods.emu.data.ThemeMode
import com.snods.emu.data.VideoFilterMode
import com.snods.emu.ui.about.AboutContent
import com.snods.emu.ui.about.GplLicenseDialog
import com.snods.emu.ui.theme.PenguinDSAccordionSection
import com.snods.emu.ui.theme.PenguinDSBadge
import com.snods.emu.ui.theme.PenguinDSBadgeTone
import com.snods.emu.ui.theme.PenguinDSCard
import com.snods.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.snods.emu.ui.theme.PenguinDSDimens
import com.snods.emu.ui.theme.PenguinDSMaxWidthContainer
import com.snods.emu.ui.theme.PenguinDSResponsivePreviews
import com.snods.emu.ui.theme.PenguinDSSecondaryButton
import com.snods.emu.ui.theme.PenguinDSSelectionChip
import com.snods.emu.ui.theme.PenguinDSSpacing
import com.snods.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

enum class SettingsCategory {
    GENERAL,
    ROMS,
    SAVES,
    SYSTEM,
    VIDEO,
    AUDIO,
    INPUT,
}

enum class SettingsPane {
    GENERAL,
    ROMS,
    SAVES,
    SYSTEM,
    VIDEO,
    AUDIO,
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
    var showLicenseDialog by remember { mutableStateOf(false) }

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
        onSetRenderer = viewModel::setRenderer,
        onSetInternalResolution = viewModel::setInternalResolution,
        onSetThreadedRender = viewModel::setThreadedRender,
        onSetVideoFilter = viewModel::setVideoFilter,
        onSetShowFpsCounter = viewModel::setShowFpsCounter,
        onSetFpsPosition = viewModel::setFpsPosition,
        onSetAudioVolume = viewModel::setAudioVolume,
        onPreviewAudioVolume = { NativeBridge.setAudioVolume(it.roundToInt()) },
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
        onOpenControlLayout = onOpenControlLayout,
        onOpenKeyMapping = onOpenKeyMapping,
        onViewLicense = { showLicenseDialog = true },
        onOpenUrl = { url ->
            runCatching {
                context.startActivity(Intent(Intent.ACTION_VIEW, url.toUri()))
            }
        },
    )

    if (showLicenseDialog) {
        GplLicenseDialog(onDismiss = { showLicenseDialog = false })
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
    onSetSustainedPerformanceMode: (Boolean) -> Unit = {},
    onSetReceiveUpdates: (Boolean) -> Unit = {},
    onPickRomDirectory: () -> Unit = {},
    onRefreshRomList: () -> Unit = {},
    onClearIconCache: () -> Unit = {},
    onSetUseRomFolderForSaves: (Boolean) -> Unit = {},
    onPickSaveDirectory: () -> Unit = {},
    onClearCustomSaveDirectory: () -> Unit = {},
    onPickSavestateDirectory: () -> Unit = {},
    onClearCustomSavestateDirectory: () -> Unit = {},
    onSetUsername: (String) -> Unit = {},
    onSetLanguage: (com.snods.emu.data.FirmwareLanguage) -> Unit = {},
    onSetBirthday: (Int, Int) -> Unit = { _, _ -> },
    onSetFavoriteColor: (Int) -> Unit = {},
    onSetUseCustomBios: (Boolean) -> Unit = {},
    onPickBiosFile: (BiosFileKind) -> Unit = {},
    onClearBiosFile: (BiosFileKind) -> Unit = {},
    onSetUseJit: (Boolean) -> Unit = {},
    onSetSyncRtc: (Boolean) -> Unit = {},
    onSetRenderer: (String) -> Unit = {},
    onSetInternalResolution: (InternalResolution) -> Unit = {},
    onSetThreadedRender: (Boolean) -> Unit = {},
    onSetVideoFilter: (VideoFilterMode) -> Unit = {},
    onSetShowFpsCounter: (Boolean) -> Unit = {},
    onSetFpsPosition: (FpsCounterPosition) -> Unit = {},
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
    onOpenControlLayout: () -> Unit = {},
    onOpenKeyMapping: () -> Unit = {},
    onViewLicense: () -> Unit = {},
    onOpenUrl: (String) -> Unit = {},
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
                                onSetFastForwardMultiplier = onSetFastForwardMultiplier,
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
                                onSetRenderer = onSetRenderer,
                                onSetInternalResolution = onSetInternalResolution,
                                onSetThreadedRender = onSetThreadedRender,
                                onSetVideoFilter = onSetVideoFilter,
                                onSetShowFpsCounter = onSetShowFpsCounter,
                                onSetFpsPosition = onSetFpsPosition,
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
                            SettingsPane.INPUT -> InputSettingsPane(
                                config = config,
                                onSetLeftHanded = onSetLeftHandedMode,
                                onSetHideGamepad = onSetHideControlsWithGamepad,
                                onSetHaptic = onSetHapticFeedback,
                                onOpenControlLayout = onOpenControlLayout,
                                onOpenKeyMapping = onOpenKeyMapping,
                                contentPadding = rightPadding,
                            )
                            SettingsPane.ABOUT -> AboutContent(
                                contentPadding = rightPadding,
                                onViewLicense = onViewLicense,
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
                        showDivider = false,
                        onClick = { onSelectPane(SettingsPane.AUDIO) },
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
            onSetFastForwardMultiplier = viewModel::setFastForwardMultiplier,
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
    onSetFastForwardMultiplier: (Int) -> Unit,
    onSetSustainedPerformanceMode: (Boolean) -> Unit,
    contentPadding: PaddingValues,
    onSetReceiveUpdates: (Boolean) -> Unit = {},
    modifier: Modifier = Modifier,
) {
    var showThemeDialog by remember { mutableStateOf(false) }
    var showFfDialog by remember { mutableStateOf(false) }
    var showLanguageDialog by remember { mutableStateOf(false) }
    val context = LocalContext.current
    val appVersion = remember(context) {
        context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()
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
                    val ffLabel = when (config.fastForwardMultiplier) {
                        2 -> stringResource(id = R.string.settings_ff_2x)
                        3 -> stringResource(id = R.string.settings_ff_3x)
                        4 -> stringResource(id = R.string.settings_ff_4x)
                        else -> stringResource(id = R.string.settings_ff_unlimited)
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_ff_multiplier_title),
                        subtitle = ffLabel,
                        iconPainter = painterResource(id = R.drawable.ic_fast_forward),
                        onClick = { showFfDialog = true },
                    )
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

    if (showFfDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_ff_multiplier_title),
            options = listOf(
                2 to stringResource(id = R.string.settings_ff_2x),
                3 to stringResource(id = R.string.settings_ff_3x),
                4 to stringResource(id = R.string.settings_ff_4x),
                0 to stringResource(id = R.string.settings_ff_unlimited),
            ),
            selected = config.fastForwardMultiplier,
            onDismiss = { showFfDialog = false },
            onSelect = onSetFastForwardMultiplier,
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
    var showClearCacheConfirm by remember { mutableStateOf(false) }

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
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_video),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        VideoSettingsPane(
            config = config,
            onSetRenderer = viewModel::setRenderer,
            onSetInternalResolution = viewModel::setInternalResolution,
            onSetThreadedRender = viewModel::setThreadedRender,
            onSetVideoFilter = viewModel::setVideoFilter,
            onSetShowFpsCounter = viewModel::setShowFpsCounter,
            onSetFpsPosition = viewModel::setFpsPosition,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun VideoSettingsPane(
    config: PenguinDSConfig,
    onSetRenderer: (String) -> Unit,
    onSetInternalResolution: (InternalResolution) -> Unit,
    onSetThreadedRender: (Boolean) -> Unit,
    onSetVideoFilter: (VideoFilterMode) -> Unit,
    onSetShowFpsCounter: (Boolean) -> Unit,
    onSetFpsPosition: (FpsCounterPosition) -> Unit,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    var showRendererDialog by remember { mutableStateOf(false) }
    var showResolutionDialog by remember { mutableStateOf(false) }
    var showFilterDialog by remember { mutableStateOf(false) }
    var showFpsPosDialog by remember { mutableStateOf(false) }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    val resolutionLabel = when (config.internalResolution) {
                        InternalResolution.THREE_QUARTER -> "0,75x"
                        InternalResolution.NATIVE -> "1x"
                        InternalResolution.DOUBLE -> "2x"
                    }
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_scale_title),
                        subtitle = stringResource(id = R.string.settings_video_scale_sub),
                        iconPainter = painterResource(id = R.drawable.ic_display),
                        trailing = {
                            Text(
                                text = resolutionLabel,
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        },
                        subtitleMaxLines = 2,
                        textOverflow = TextOverflow.Clip,
                        footer = if (config.internalResolution == InternalResolution.THREE_QUARTER) {
                            {
                                Text(
                                    text = stringResource(id = R.string.settings_video_scale_75_note),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                        } else {
                            null
                        },
                        showDivider = false,
                        onClick = { showResolutionDialog = true },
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
                PenguinDSAccordionSection(
                    title = stringResource(id = R.string.settings_advanced_options),
                    subtitle = stringResource(id = R.string.settings_video_advanced_sub),
                    iconPainter = painterResource(id = R.drawable.ic_tune),
                ) {
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_video_renderer_title),
                        subtitle = VideoRendererRegistry.options
                            .firstOrNull { it.id == config.rendererId && it.available }
                            ?.let { "${it.name} · ${it.description}" }.orEmpty(),
                        iconPainter = painterResource(id = R.drawable.ic_display),
                        onClick = { showRendererDialog = true },
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_video_threaded_title),
                        subtitle = stringResource(id = R.string.settings_video_threaded_sub),
                        iconPainter = painterResource(id = R.drawable.ic_chip),
                        checked = config.threadedRender,
                        enabled = config.rendererId == "software",
                        badges = {
                            PenguinDSBadge(
                                text = stringResource(id = R.string.badge_recommended),
                                tone = PenguinDSBadgeTone.SUCCESS,
                            )
                        },
                        onCheckedChange = onSetThreadedRender,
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

    if (showRendererDialog) {
        val allRenderers = VideoRendererRegistry.options
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_renderer_title),
            options = allRenderers.map { it.id to it.name },
            selected = config.rendererId,
            onDismiss = { showRendererDialog = false },
            onSelect = onSetRenderer,
            disabledOptions = allRenderers
                .filterNot { it.available }
                .map { it.id }
                .toSet(),
        )
    }

    if (showResolutionDialog) {
        val resolutions = buildList {
            add(InternalResolution.THREE_QUARTER to "0,75x")
            add(InternalResolution.NATIVE to "1x")
            add(InternalResolution.DOUBLE to "2x")
        }
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_video_scale_title),
            options = resolutions,
            selected = config.internalResolution,
            onDismiss = { showResolutionDialog = false },
            onSelect = {
                onSetInternalResolution(it)
                showResolutionDialog = false
            },
            disabledOptions = if (config.rendererId == "software") {
                setOf(InternalResolution.DOUBLE)
            } else {
                emptySet()
            },
        )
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
            onPreviewAudioVolume = { NativeBridge.setAudioVolume(it.roundToInt()) },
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
    var showLatencyDialog by remember { mutableStateOf(false) }
    var showInterpDialog by remember { mutableStateOf(false) }
    var showBitDepthDialog by remember { mutableStateOf(false) }
    var showMicDialog by remember { mutableStateOf(false) }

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
            defaultSavesPath = "/Android/data/com.snods.emu/files/saves",
            defaultStatesPath = "/Android/data/com.snods.emu/files/states",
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
                onSetRenderer = {},
                onSetInternalResolution = {},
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
                onSetFastForwardMultiplier = {},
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
                defaultSavesPath = "/Android/data/com.snods.emu/files/saves",
                defaultStatesPath = "/Android/data/com.snods.emu/files/states",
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
