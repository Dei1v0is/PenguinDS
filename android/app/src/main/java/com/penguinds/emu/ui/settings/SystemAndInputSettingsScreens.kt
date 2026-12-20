package com.penguinds.emu.ui.settings

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.tooling.preview.PreviewScreenSizes
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.Buttons
import com.penguinds.emu.R
import com.penguinds.emu.PenguinDSSettings
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.BiosFileKind
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.FirmwareLanguage
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.ui.theme.PenguinDSAccordionSection
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSResponsivePreviews
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme

private val DsFirmwarePalette: List<Color> = listOf(
    Color(0xFF6B7280), // 0 Gris
    Color(0xFF92400E), // 1 Marrón
    Color(0xFFEF4444), // 2 Rojo
    Color(0xFFF472B6), // 3 Rosa claro
    Color(0xFFF97316), // 4 Naranja
    Color(0xFFFACC15), // 5 Amarillo
    Color(0xFF84CC16), // 6 Lima
    Color(0xFF22C55E), // 7 Verde
    Color(0xFF15803D), // 8 Verde oscuro
    Color(0xFF2DD4BF), // 9 Turquesa
    Color(0xFF38BDF8), // 10 Celeste
    Color(0xFF2563EB), // 11 Azul
    Color(0xFF1E3A8A), // 12 Azul oscuro
    Color(0xFF8B5CF6), // 13 Violeta
    Color(0xFFA855F7), // 14 Púrpura
    Color(0xFFEC4899), // 15 Magenta
)

@Composable
fun SystemSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val context = LocalContext.current
    val biosStatus by viewModel.biosStatus.collectAsStateWithLifecycle()
    val snackbarHostState = remember { SnackbarHostState() }

    val arm9Picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.ARM9_BIOS, uri)
    }
    val arm7Picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.ARM7_BIOS, uri)
    }
    val firmwarePicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        viewModel.importBiosFile(BiosFileKind.FIRMWARE, uri)
    }

    LaunchedEffect(Unit) {
        viewModel.messages.collect { msg ->
            when (msg) {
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
                else -> Unit
            }
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_system),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        SystemSettingsPane(
            config = config,
            biosStatus = biosStatus,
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
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SystemSettingsPane(
    config: PenguinDSConfig,
    biosStatus: CustomBiosStatus,
    onSetUsername: (String) -> Unit,
    onSetLanguage: (FirmwareLanguage) -> Unit,
    onSetBirthday: (Int, Int) -> Unit,
    onSetFavoriteColor: (Int) -> Unit,
    onSetUseCustomBios: (Boolean) -> Unit,
    onPickBiosFile: (BiosFileKind) -> Unit,
    onClearBiosFile: (BiosFileKind) -> Unit,
    onSetUseJit: (Boolean) -> Unit,
    onSetSyncRtc: (Boolean) -> Unit,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    var showUsernameDialog by rememberSaveable { mutableStateOf(false) }
    var showLanguageDialog by rememberSaveable { mutableStateOf(false) }
    var showBirthdayDialog by rememberSaveable { mutableStateOf(false) }
    var showColorDialog by rememberSaveable { mutableStateOf(false) }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSectionHeader(title = stringResource(id = R.string.settings_section_firmware))
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_username_title),
                        subtitle = config.firmwareUsername,
                        iconPainter = painterResource(id = R.drawable.ic_person),
                        onClick = { showUsernameDialog = true },
                    )
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_firmware_lang_title),
                        subtitle = languageLabel(config.firmwareLanguage),
                        iconPainter = painterResource(id = R.drawable.ic_language),
                        onClick = { showLanguageDialog = true },
                    )
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_firmware_birthday_title),
                        subtitle = "%02d / %02d".format(config.firmwareBirthdayDay, config.firmwareBirthdayMonth),
                        iconPainter = painterResource(id = R.drawable.ic_calendar),
                        onClick = { showBirthdayDialog = true },
                    )
                    val colorIdx = config.firmwareFavoriteColor.coerceIn(0, DsFirmwarePalette.lastIndex)
                    val colorSwatch = DsFirmwarePalette[colorIdx]
                    val colorName = dsColorName(colorIdx)
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_firmware_color_title),
                        subtitle = "#${colorIdx + 1} · $colorName",
                        iconPainter = painterResource(id = R.drawable.ic_palette),
                        showDivider = false,
                        trailing = {
                            Box(
                                modifier = Modifier
                                    .size(PenguinDSDimens.RowIconSize)
                                    .clip(CircleShape)
                                    .background(colorSwatch)
                                    .border(1.dp, MaterialTheme.colorScheme.outline, CircleShape),
                            )
                        },
                        onClick = { showColorDialog = true },
                    )
                }
            }
        }

        item {
            PenguinDSMaxWidthContainer {
                PenguinDSAccordionSection(
                    title = stringResource(id = R.string.settings_advanced_options),
                    subtitle = stringResource(id = R.string.settings_system_advanced_sub),
                    iconPainter = painterResource(id = R.drawable.ic_tune),
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.sm),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
                    ) {
                        PenguinDSCard {
                            SettingsSwitchItem(
                                title = stringResource(id = R.string.settings_use_custom_bios_title),
                                subtitle = stringResource(id = R.string.settings_use_custom_bios_sub),
                                iconPainter = painterResource(id = R.drawable.ic_chip),
                                checked = config.useCustomBios,
                                badges = {
                                    PenguinDSBadge(
                                        text = stringResource(id = R.string.badge_experimental),
                                        tone = PenguinDSBadgeTone.WARNING,
                                    )
                                },
                                onCheckedChange = onSetUseCustomBios,
                            )
                            BiosRow(
                                title = stringResource(id = R.string.settings_bios_arm9_title),
                                loaded = biosStatus.hasArm9,
                                enabled = config.useCustomBios,
                                onPick = { onPickBiosFile(BiosFileKind.ARM9_BIOS) },
                                onClear = { onClearBiosFile(BiosFileKind.ARM9_BIOS) },
                            )
                            BiosRow(
                                title = stringResource(id = R.string.settings_bios_arm7_title),
                                loaded = biosStatus.hasArm7,
                                enabled = config.useCustomBios,
                                onPick = { onPickBiosFile(BiosFileKind.ARM7_BIOS) },
                                onClear = { onClearBiosFile(BiosFileKind.ARM7_BIOS) },
                            )
                            BiosRow(
                                title = stringResource(id = R.string.settings_bios_firmware_title),
                                loaded = biosStatus.hasFirmware,
                                enabled = config.useCustomBios,
                                onPick = { onPickBiosFile(BiosFileKind.FIRMWARE) },
                                onClear = { onClearBiosFile(BiosFileKind.FIRMWARE) },
                            )
                        }
                        PenguinDSCard {
                            SettingsSwitchItem(
                                title = stringResource(id = R.string.settings_jit_title),
                                subtitle = stringResource(id = R.string.settings_jit_sub),
                                iconPainter = painterResource(id = R.drawable.ic_speed),
                                checked = config.useJit,
                                showDivider = false,
                                badges = {
                                    PenguinDSBadge(
                                        text = stringResource(id = R.string.badge_recommended),
                                        tone = PenguinDSBadgeTone.SUCCESS,
                                    )
                                },
                                onCheckedChange = onSetUseJit,
                            )
                        }
                        PenguinDSCard {
                            SettingsSwitchItem(
                                title = stringResource(id = R.string.settings_rtc_title),
                                subtitle = stringResource(id = R.string.settings_rtc_sub),
                                iconPainter = painterResource(id = R.drawable.ic_schedule),
                                checked = config.syncRtc,
                                showDivider = false,
                                onCheckedChange = onSetSyncRtc,
                            )
                        }
                    }
                }
            }
        }
    }

    if (showUsernameDialog) {
        // Conserva el texto al rotar o abrir teclado aunque config emita en segundo plano.
        var text by rememberSaveable(showUsernameDialog) { mutableStateOf(config.firmwareUsername) }
        PenguinDSModalDialog(onDismissRequest = { showUsernameDialog = false }) {
            Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md)) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f, fill = false)
                        .verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                ) {
                    Text(
                        text = stringResource(id = R.string.settings_username_title),
                        style = MaterialTheme.typography.titleLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                    )
                    Text(
                        text = stringResource(id = R.string.settings_username_note),
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    OutlinedTextField(
                        value = text,
                        onValueChange = { if (it.length <= PenguinDSSettings.MAX_USERNAME_LEN) text = it },
                        singleLine = true,
                        label = { Text(stringResource(id = R.string.settings_username_label)) },
                        placeholder = { Text(stringResource(id = R.string.settings_username_hint)) },
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
                FlowRow(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md, Alignment.End),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    PenguinDSSecondaryButton(
                        text = stringResource(id = R.string.action_cancel),
                        onClick = { showUsernameDialog = false },
                        outlined = true,
                    )
                    PenguinDSPrimaryButton(
                        text = stringResource(id = R.string.action_save),
                        onClick = {
                            onSetUsername(text)
                            showUsernameDialog = false
                        },
                    )
                }
            }
        }
    }

    if (showLanguageDialog) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.settings_firmware_lang_title),
            options = listOf(
                FirmwareLanguage.SPANISH to stringResource(id = R.string.settings_lang_es),
                FirmwareLanguage.ENGLISH to stringResource(id = R.string.settings_lang_en),
                FirmwareLanguage.FRENCH to stringResource(id = R.string.settings_lang_fr),
                FirmwareLanguage.GERMAN to stringResource(id = R.string.settings_lang_de),
                FirmwareLanguage.ITALIAN to stringResource(id = R.string.settings_lang_it),
                FirmwareLanguage.JAPANESE to stringResource(id = R.string.settings_lang_ja),
            ),
            selected = config.firmwareLanguage,
            onDismiss = { showLanguageDialog = false },
            onSelect = onSetLanguage,
        )
    }

    if (showBirthdayDialog) {
        BirthdayPickerDialog(
            initialMonth = config.firmwareBirthdayMonth,
            initialDay = config.firmwareBirthdayDay,
            onDismiss = { showBirthdayDialog = false },
            onSave = { m, d ->
                onSetBirthday(m, d)
                showBirthdayDialog = false
            },
        )
    }

    if (showColorDialog) {
        FavoriteColorPickerDialog(
            selected = config.firmwareFavoriteColor,
            onDismiss = { showColorDialog = false },
            onSelect = { idx ->
                onSetFavoriteColor(idx)
                showColorDialog = false
            },
        )
    }
}

@Composable
private fun BiosRow(
    title: String,
    loaded: Boolean,
    enabled: Boolean,
    onPick: () -> Unit,
    onClear: () -> Unit,
) {
    SettingsClickItem(
        title = title,
        subtitle = if (loaded) {
            stringResource(id = R.string.settings_bios_loaded)
        } else {
            stringResource(id = R.string.settings_bios_missing)
        },
        iconPainter = painterResource(id = R.drawable.ic_save),
        enabled = enabled,
        footer = if (loaded && enabled) {
            {
                PenguinDSSecondaryButton(
                    text = stringResource(id = R.string.settings_bios_clear),
                    onClick = onClear,
                    outlined = true,
                )
            }
        } else null,
        onClick = onPick,
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun BirthdayPickerDialog(
    initialMonth: Int,
    initialDay: Int,
    onDismiss: () -> Unit,
    onSave: (Int, Int) -> Unit,
) {
    var month by rememberSaveable(initialMonth, initialDay) { mutableIntStateOf(initialMonth.coerceIn(1, 12)) }
    var day by rememberSaveable(initialMonth, initialDay) {
        mutableIntStateOf(initialDay.coerceIn(1, AppPreferences.maxDaysInMonth(month)))
    }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md)) {
            Text(
                text = stringResource(id = R.string.settings_firmware_birthday_title),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )

            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                BirthdayStepperRow(
                    label = stringResource(id = R.string.settings_birthday_day),
                    valueText = "%02d".format(day),
                    onDecrement = {
                        val max = AppPreferences.maxDaysInMonth(month)
                        day = if (day <= 1) max else day - 1
                    },
                    onIncrement = {
                        val max = AppPreferences.maxDaysInMonth(month)
                        day = if (day >= max) 1 else day + 1
                    },
                )

                BirthdayStepperRow(
                    label = stringResource(id = R.string.settings_birthday_month),
                    valueText = "%02d".format(month),
                    onDecrement = {
                        month = if (month <= 1) 12 else month - 1
                        day = day.coerceAtMost(AppPreferences.maxDaysInMonth(month))
                    },
                    onIncrement = {
                        month = if (month >= 12) 1 else month + 1
                        day = day.coerceAtMost(AppPreferences.maxDaysInMonth(month))
                    },
                )
            }

            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md, Alignment.End),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(id = R.string.action_cancel),
                    onClick = onDismiss,
                    outlined = true,
                )
                PenguinDSPrimaryButton(
                    text = stringResource(id = R.string.action_save),
                    onClick = { onSave(month, day) },
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun BirthdayStepperRow(
    label: String,
    valueText: String,
    onDecrement: () -> Unit,
    onIncrement: () -> Unit,
) {
    FlowRow(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
    ) {
        Box(
            modifier = Modifier.defaultMinSize(minHeight = PenguinDSDimens.MinTouchTarget),
            contentAlignment = Alignment.CenterStart,
        ) {
            Text(
                text = label,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
        }
        Row(
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
        ) {
            StepperButton(
                label = "-",
                contentDescription = stringResource(id = R.string.a11y_decrement_value, label),
                onClick = onDecrement,
            )
            Text(
                text = valueText,
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.onSurface,
                modifier = Modifier.padding(horizontal = PenguinDSSpacing.xs),
            )
            StepperButton(
                label = "+",
                contentDescription = stringResource(id = R.string.a11y_increment_value, label),
                onClick = onIncrement,
            )
        }
    }
}

@Composable
private fun StepperButton(
    label: String,
    contentDescription: String,
    onClick: () -> Unit,
) {
    Surface(
        onClick = onClick,
        shape = PenguinDSButtonShape,
        color = PenguinDSTheme.colors.tonalContainer,
        contentColor = PenguinDSTheme.colors.onTonalContainer,
        modifier = Modifier
            .defaultMinSize(
                minWidth = PenguinDSDimens.MinTouchTarget,
                minHeight = PenguinDSDimens.MinTouchTarget,
            )
            .semantics { this.contentDescription = contentDescription },
    ) {
        Box(
            modifier = Modifier.padding(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.sm),
            contentAlignment = Alignment.Center,
        ) {
            Text(
                text = label,
                style = MaterialTheme.typography.titleMedium,
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun FavoriteColorPickerDialog(
    selected: Int,
    onDismiss: () -> Unit,
    onSelect: (Int) -> Unit,
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg)) {
            Text(
                text = stringResource(id = R.string.settings_firmware_color_title),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            FlowRow(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm, Alignment.CenterHorizontally),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                DsFirmwarePalette.forEachIndexed { idx, color ->
                    val isSelected = idx == selected
                    val colorName = dsColorName(idx)
                    Box(
                        modifier = Modifier
                            .size(PenguinDSDimens.MinTouchTarget)
                            .clip(CircleShape)
                            .selectable(
                                selected = isSelected,
                                role = Role.RadioButton,
                                onClick = { onSelect(idx) },
                            )
                            .semantics { contentDescription = colorName }
                            .padding(PenguinDSSpacing.xs),
                        contentAlignment = Alignment.Center,
                    ) {
                        Box(
                            modifier = Modifier
                                .size(PenguinDSDimens.RowIconContainer)
                                .clip(CircleShape)
                                .background(color)
                                .border(
                                    width = if (isSelected) 3.dp else 1.dp,
                                    color = if (isSelected) {
                                        MaterialTheme.colorScheme.onSurface
                                    } else {
                                        MaterialTheme.colorScheme.outlineVariant
                                    },
                                    shape = CircleShape,
                                ),
                            contentAlignment = Alignment.Center,
                        ) {
                            if (isSelected) {
                                Icon(
                                    imageVector = Icons.Rounded.Check,
                                    contentDescription = null,
                                    tint = Color.White,
                                    modifier = Modifier.size(PenguinDSDimens.ButtonIconSize),
                                )
                            }
                        }
                    }
                }
            }
            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.End,
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(id = R.string.action_close),
                    onClick = onDismiss,
                    outlined = true,
                )
            }
        }
    }
}

@Composable
private fun dsColorName(index: Int): String = when (index) {
    0 -> stringResource(id = R.string.ds_color_0)
    1 -> stringResource(id = R.string.ds_color_1)
    2 -> stringResource(id = R.string.ds_color_2)
    3 -> stringResource(id = R.string.ds_color_3)
    4 -> stringResource(id = R.string.ds_color_4)
    5 -> stringResource(id = R.string.ds_color_5)
    6 -> stringResource(id = R.string.ds_color_6)
    7 -> stringResource(id = R.string.ds_color_7)
    8 -> stringResource(id = R.string.ds_color_8)
    9 -> stringResource(id = R.string.ds_color_9)
    10 -> stringResource(id = R.string.ds_color_10)
    11 -> stringResource(id = R.string.ds_color_11)
    12 -> stringResource(id = R.string.ds_color_12)
    13 -> stringResource(id = R.string.ds_color_13)
    14 -> stringResource(id = R.string.ds_color_14)
    else -> stringResource(id = R.string.ds_color_15)
}

@Composable
private fun languageLabel(language: FirmwareLanguage): String = when (language) {
    FirmwareLanguage.JAPANESE -> stringResource(id = R.string.settings_lang_ja)
    FirmwareLanguage.ENGLISH -> stringResource(id = R.string.settings_lang_en)
    FirmwareLanguage.FRENCH -> stringResource(id = R.string.settings_lang_fr)
    FirmwareLanguage.GERMAN -> stringResource(id = R.string.settings_lang_de)
    FirmwareLanguage.ITALIAN -> stringResource(id = R.string.settings_lang_it)
    FirmwareLanguage.SPANISH -> stringResource(id = R.string.settings_lang_es)
}

@Composable
fun InputSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
    onOpenControlLayout: () -> Unit,
    onOpenKeyMapping: () -> Unit,
) {
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_input),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        InputSettingsPane(
            config = config,
            onSetLeftHanded = viewModel::setLeftHandedMode,
            onSetHideGamepad = viewModel::setHideControlsWithGamepad,
            onSetHaptic = viewModel::setHapticFeedback,
            onSetDisableBackButton = viewModel::setDisableBackButton,
            onSetDisableMenuButton = viewModel::setDisableMenuButton,
            onOpenControlLayout = onOpenControlLayout,
            onOpenKeyMapping = onOpenKeyMapping,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun InputSettingsPane(
    config: PenguinDSConfig,
    onSetLeftHanded: (Boolean) -> Unit,
    onSetHideGamepad: (Boolean) -> Unit,
    onSetHaptic: (Boolean) -> Unit,
    onOpenControlLayout: () -> Unit = {},
    onOpenKeyMapping: () -> Unit = {},
    contentPadding: PaddingValues,
    onSetDisableBackButton: (Boolean) -> Unit = {},
    onSetDisableMenuButton: (Boolean) -> Unit = {},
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
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_input_layout_title),
                        subtitle = stringResource(id = R.string.settings_input_layout_sub),
                        iconPainter = painterResource(id = R.drawable.ic_gamepad),
                        showDivider = false,
                        onClick = onOpenControlLayout,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsClickItem(
                        title = stringResource(id = R.string.settings_input_keys_section),
                        subtitle = stringResource(id = R.string.settings_input_mapping_sub),
                        iconPainter = painterResource(id = R.drawable.ic_tune),
                        onClick = onOpenKeyMapping,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_input_hide_gamepad_title),
                        subtitle = stringResource(id = R.string.settings_input_hide_gamepad_sub),
                        iconPainter = painterResource(id = R.drawable.ic_gamepad),
                        checked = config.hideControlsWithGamepad,
                        showDivider = false,
                        onCheckedChange = onSetHideGamepad,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_input_haptic_title),
                        subtitle = stringResource(id = R.string.settings_input_haptic_sub),
                        iconPainter = painterResource(id = R.drawable.ic_vibration),
                        checked = config.hapticFeedback,
                        showDivider = false,
                        onCheckedChange = onSetHaptic,
                    )
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_input_disable_back_title),
                        subtitle = stringResource(id = R.string.settings_input_disable_back_sub),
                        iconPainter = painterResource(id = R.drawable.ic_pause),
                        checked = config.disableBackButton,
                        onCheckedChange = onSetDisableBackButton,
                    )
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_input_disable_menu_title),
                        subtitle = stringResource(id = R.string.settings_input_disable_menu_sub),
                        iconPainter = painterResource(id = R.drawable.ic_pause),
                        checked = config.disableMenuButton,
                        showDivider = config.disableBackButton && config.disableMenuButton,
                        onCheckedChange = onSetDisableMenuButton,
                    )
                    if (config.disableBackButton && config.disableMenuButton) {
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(horizontal = PenguinDSSpacing.lg, vertical = PenguinDSSpacing.sm),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                        ) {
                            PenguinDSBadge(
                                text = stringResource(id = R.string.settings_input_pause_access_warning),
                                tone = PenguinDSBadgeTone.WARNING,
                            )
                        }
                    }
                }
            }
        }
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSwitchItem(
                        title = stringResource(id = R.string.settings_input_left_handed_title),
                        subtitle = stringResource(id = R.string.settings_input_left_handed_sub),
                        iconPainter = painterResource(id = R.drawable.ic_swap_screens),
                        checked = config.leftHandedMode,
                        showDivider = false,
                        onCheckedChange = onSetLeftHanded,
                    )
                }
            }
        }
    }

}

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun SystemSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "Sistema", onNavigateBack = {}) { innerPadding ->
            SystemSettingsPane(
                config = PenguinDSConfig(useCustomBios = true),
                biosStatus = CustomBiosStatus(hasArm9 = true, hasArm7 = false, hasFirmware = false),
                onSetUsername = {},
                onSetLanguage = {},
                onSetBirthday = { _, _ -> },
                onSetFavoriteColor = {},
                onSetUseCustomBios = {},
                onPickBiosFile = {},
                onClearBiosFile = {},
                onSetUseJit = {},
                onSetSyncRtc = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun InputSettingsPreview() {
    PenguinDSTheme {
        SettingsScaffold(title = "Entrada", onNavigateBack = {}) { innerPadding ->
            InputSettingsPane(
                config = PenguinDSConfig(),
                onSetLeftHanded = {},
                onSetHideGamepad = {},
                onSetHaptic = {},
                contentPadding = settingsContentPadding(innerPadding),
            )
        }
    }
}
