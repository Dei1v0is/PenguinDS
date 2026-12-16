package com.penguinds.emu.ui.settings

import android.view.KeyEvent
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.penguinds.emu.Buttons
import com.penguinds.emu.R
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.TouchLayoutProfile
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import java.util.UUID

@Composable
fun ControlLayoutSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onOpenLayoutEditor: (String?) -> Unit,
    onNavigateBack: () -> Unit,
) {
    var menuLayoutId by remember { mutableStateOf<String?>(null) }
    var renameLayout by remember { mutableStateOf<TouchLayoutProfile?>(null) }
    var pendingDelete by remember { mutableStateOf<TouchLayoutProfile?>(null) }
    var renameValue by remember { mutableStateOf("") }
    val copySuffix = stringResource(R.string.settings_input_layout_copy_suffix)

    SettingsScaffold(
        title = stringResource(id = R.string.settings_input_layouts_title),
        onNavigateBack = onNavigateBack,
        actions = {
            IconButton(onClick = { onOpenLayoutEditor(null) }) {
                Icon(
                    imageVector = Icons.Default.Add,
                    contentDescription = stringResource(R.string.settings_input_layout_create),
                )
            }
        },
    ) { innerPadding ->
        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = settingsContentPadding(innerPadding),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
        ) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        config.touchLayoutProfiles.forEachIndexed { index, profile ->
                            val isDefault = profile.id == TouchLayoutProfile.DEFAULT_ID
                            val isActive = profile.id == config.activeTouchLayoutId
                            SettingsClickItem(
                                title = if (isDefault) {
                                    stringResource(R.string.settings_input_layout_default)
                                } else {
                                    profile.name
                                },
                                subtitle = stringResource(
                                    id = if (isActive) {
                                        R.string.settings_input_layout_active
                                    } else {
                                        R.string.settings_input_layout_tap_to_activate
                                    },
                                ),
                                showDivider = index < config.touchLayoutProfiles.lastIndex,
                                trailing = {
                                    androidx.compose.foundation.layout.Row(
                                        verticalAlignment = Alignment.CenterVertically,
                                    ) {
                                        RadioButton(selected = isActive, onClick = null)
                                        if (!isDefault) {
                                            androidx.compose.foundation.layout.Box {
                                                IconButton(onClick = { menuLayoutId = profile.id }) {
                                                    Icon(
                                                        imageVector = Icons.Default.MoreVert,
                                                        contentDescription = stringResource(
                                                            R.string.settings_input_layout_options,
                                                        ),
                                                    )
                                                }
                                                DropdownMenu(
                                                    expanded = menuLayoutId == profile.id,
                                                    onDismissRequest = { menuLayoutId = null },
                                                ) {
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_edit)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            onOpenLayoutEditor(profile.id)
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_duplicate)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            val copy = profile.copy(
                                                                id = UUID.randomUUID().toString(),
                                                                name = "${profile.name} $copySuffix",
                                                            )
                                                            viewModel.saveTouchLayoutProfiles(
                                                                config.touchLayoutProfiles + copy,
                                                                copy.id,
                                                            )
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_rename)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            renameValue = profile.name
                                                            renameLayout = profile
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_delete)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            pendingDelete = profile
                                                        },
                                                    )
                                                }
                                            }
                                        }
                                    }
                                },
                                onClick = {
                                    viewModel.saveTouchLayoutProfiles(
                                        config.touchLayoutProfiles,
                                        profile.id,
                                    )
                                },
                            )
                        }
                    }
                }
            }
        }
    }

    renameLayout?.let { profile ->
        PenguinDSModalDialog(onDismissRequest = { renameLayout = null }) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                Text(
                    text = stringResource(R.string.settings_input_layout_rename),
                    style = androidx.compose.material3.MaterialTheme.typography.titleLarge,
                    color = androidx.compose.material3.MaterialTheme.colorScheme.onSurface,
                )
                OutlinedTextField(
                    value = renameValue,
                    onValueChange = { renameValue = it },
                    singleLine = true,
                    label = { Text(stringResource(R.string.settings_input_layout_name)) },
                    modifier = Modifier.fillMaxWidth(),
                )
                androidx.compose.foundation.layout.Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.action_cancel),
                        onClick = { renameLayout = null },
                        outlined = true,
                        modifier = Modifier.weight(1f),
                    )
                    PenguinDSPrimaryButton(
                        text = stringResource(R.string.action_save),
                        enabled = renameValue.isNotBlank(),
                        onClick = {
                            val renamed = config.touchLayoutProfiles.map {
                                if (it.id == profile.id) it.copy(name = renameValue.trim()) else it
                            }
                            viewModel.saveTouchLayoutProfiles(renamed, config.activeTouchLayoutId)
                            renameLayout = null
                        },
                        modifier = Modifier.weight(1f),
                    )
                }
            }
        }
    }

    pendingDelete?.let { profile ->
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(R.string.settings_input_layout_delete),
            message = stringResource(R.string.settings_input_layout_delete_message, profile.name),
            confirmLabel = stringResource(R.string.settings_input_layout_delete),
            cancelLabel = stringResource(R.string.action_cancel),
            onConfirm = {
                val remaining = config.touchLayoutProfiles.filterNot { it.id == profile.id }
                val activeId = if (config.activeTouchLayoutId == profile.id) {
                    TouchLayoutProfile.DEFAULT_ID
                } else {
                    config.activeTouchLayoutId
                }
                viewModel.saveTouchLayoutProfiles(remaining, activeId)
                pendingDelete = null
            },
            onDismiss = { pendingDelete = null },
        )
    }
}

@Composable
fun KeyMappingSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val context = androidx.compose.ui.platform.LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    var mappingButton by remember { mutableStateOf<Int?>(null) }
    var pendingKeyCode by remember(mappingButton) { mutableIntStateOf(KeyEvent.KEYCODE_UNKNOWN) }
    var showResetConfirmation by remember { mutableStateOf(false) }

    LaunchedEffect(viewModel) {
        viewModel.messages.collect { message ->
            if (message == SettingsMessage.KeyMappingsReset) {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_input_keys_reset_done))
            }
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_input_keys_section),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        LazyColumn(
            modifier = Modifier.fillMaxSize(),
            contentPadding = settingsContentPadding(innerPadding),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
        ) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.settings_input_keys_section))
                        val dsButtons = listOf(
                            Buttons.A,
                            Buttons.B,
                            Buttons.X,
                            Buttons.Y,
                            Buttons.L,
                            Buttons.R,
                            Buttons.START,
                            Buttons.SELECT,
                            Buttons.UP,
                            Buttons.DOWN,
                            Buttons.LEFT,
                            Buttons.RIGHT,
                        )
                        dsButtons.forEachIndexed { index, buttonMask ->
                            SettingsKeyMappingRow(
                                title = stringResource(id = buttonNameResource(buttonMask)),
                                keyLabel = keyCodeLabel(
                                    config.keyMappings[buttonMask]
                                        ?: PenguinDSConfig.DefaultKeyMappings.getValue(buttonMask),
                                ),
                                showDivider = index < dsButtons.lastIndex,
                                onClick = { mappingButton = buttonMask },
                            )
                        }
                    }
                }
            }
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsClickItem(
                            title = stringResource(id = R.string.settings_ff_action_name),
                            subtitle = config.keyMappings[PenguinDSConfig.FAST_FORWARD_ACTION]
                                ?.let(::keyCodeLabel)
                                ?: stringResource(id = R.string.settings_ff_key_unassigned),
                            iconPainter = painterResource(id = R.drawable.ic_fast_forward),
                            onClick = { mappingButton = PenguinDSConfig.FAST_FORWARD_ACTION },
                        )
                    }
                }
            }
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsClickItem(
                            title = stringResource(id = R.string.settings_input_keys_reset),
                            subtitle = stringResource(id = R.string.settings_input_keys_reset_sub),
                            iconPainter = painterResource(id = R.drawable.ic_delete),
                            isDestructive = true,
                            showDivider = false,
                            onClick = { showResetConfirmation = true },
                        )
                    }
                }
            }
        }
    }

    val activeButton = mappingButton
    if (activeButton != null) {
        val focusRequester = remember(activeButton) { FocusRequester() }
        LaunchedEffect(activeButton) {
            focusRequester.requestFocus()
        }
        PenguinDSModalDialog(onDismissRequest = { mappingButton = null }) {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .focusRequester(focusRequester)
                    .onPreviewKeyEvent { event ->
                        val keyCode = event.nativeKeyEvent.keyCode
                        if (
                            event.type == KeyEventType.KeyDown &&
                            keyCode != KeyEvent.KEYCODE_UNKNOWN &&
                            keyCode != KeyEvent.KEYCODE_BACK
                        ) {
                            pendingKeyCode = keyCode
                            true
                        } else {
                            false
                        }
                    }
                    .focusable()
                    .padding(PenguinDSSpacing.lg),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                Text(
                    text = stringResource(
                        id = R.string.settings_input_press_key_title,
                        stringResource(id = buttonNameResource(activeButton)),
                    ),
                    style = MaterialTheme.typography.titleLarge,
                    textAlign = TextAlign.Center,
                    modifier = Modifier.fillMaxWidth(),
                )
                Text(
                    text = stringResource(id = R.string.settings_input_press_key_msg),
                    textAlign = TextAlign.Center,
                    modifier = Modifier.fillMaxWidth(),
                )
                if (pendingKeyCode != KeyEvent.KEYCODE_UNKNOWN) {
                    Text(
                        text = keyCodeLabel(pendingKeyCode),
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.primary,
                        textAlign = TextAlign.Center,
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.action_cancel),
                        onClick = { mappingButton = null },
                        outlined = true,
                        modifier = Modifier.weight(1f),
                    )
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.settings_input_key_clear),
                        onClick = {
                            viewModel.setKeyMapping(
                                activeButton,
                                PenguinDSConfig.DefaultKeyMappings.getValue(activeButton),
                            )
                            mappingButton = null
                        },
                        outlined = true,
                        modifier = Modifier.weight(1f),
                    )
                    PenguinDSPrimaryButton(
                        text = stringResource(R.string.action_accept),
                        enabled = pendingKeyCode != KeyEvent.KEYCODE_UNKNOWN,
                        onClick = {
                            if (pendingKeyCode != KeyEvent.KEYCODE_UNKNOWN) {
                                viewModel.setKeyMapping(activeButton, pendingKeyCode)
                            }
                            mappingButton = null
                        },
                        modifier = Modifier.weight(1f),
                    )
                }
            }
        }
    }

    if (showResetConfirmation) {
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(id = R.string.settings_input_keys_reset_confirm_title),
            message = stringResource(id = R.string.settings_input_keys_reset_confirm_msg),
            confirmLabel = stringResource(id = R.string.settings_input_keys_reset_action),
            cancelLabel = stringResource(id = R.string.action_cancel),
            onConfirm = {
                showResetConfirmation = false
                viewModel.resetKeyMappings()
            },
            onDismiss = { showResetConfirmation = false },
        )
    }
}

@Composable
private fun SettingsKeyMappingRow(
    title: String,
    keyLabel: String,
    showDivider: Boolean,
    onClick: () -> Unit,
) {
    Column {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .height(56.dp)
                .clickable(onClick = onClick)
                .padding(horizontal = PenguinDSSpacing.md),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            Text(
                text = keyLabel,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
        }
        if (showDivider) {
            HorizontalDivider(modifier = Modifier.padding(start = PenguinDSSpacing.md))
        }
    }
}

private fun buttonNameResource(buttonMask: Int): Int = when (buttonMask) {
    PenguinDSConfig.FAST_FORWARD_ACTION -> R.string.settings_ff_action_name
    Buttons.UP -> R.string.ds_btn_up
    Buttons.DOWN -> R.string.ds_btn_down
    Buttons.LEFT -> R.string.ds_btn_left
    Buttons.RIGHT -> R.string.ds_btn_right
    Buttons.A -> R.string.ds_btn_a
    Buttons.B -> R.string.ds_btn_b
    Buttons.X -> R.string.ds_btn_x
    Buttons.Y -> R.string.ds_btn_y
    Buttons.L -> R.string.ds_btn_l
    Buttons.R -> R.string.ds_btn_r
    Buttons.START -> R.string.ds_btn_start
    Buttons.SELECT -> R.string.ds_btn_select
    else -> R.string.settings_input_keys_section
}

private fun keyCodeLabel(keyCode: Int): String = when (keyCode) {
    KeyEvent.KEYCODE_DPAD_UP -> "↑"
    KeyEvent.KEYCODE_DPAD_DOWN -> "↓"
    KeyEvent.KEYCODE_DPAD_LEFT -> "←"
    KeyEvent.KEYCODE_DPAD_RIGHT -> "→"
    else -> KeyEvent.keyCodeToString(keyCode)
        .removePrefix("KEYCODE_")
        .replace('_', ' ')
}

