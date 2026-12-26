package com.penguinds.emu.ui.settings

import android.content.Context
import android.content.ContextWrapper
import android.hardware.input.InputManager
import android.os.Handler
import android.os.Looper
import android.view.KeyEvent
import androidx.compose.foundation.clickable
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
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
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.penguinds.emu.Buttons
import com.penguinds.emu.MainActivity
import com.penguinds.emu.R
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.TouchLayoutProfile
import com.penguinds.emu.ui.emulator.input.GamepadInputMapper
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
    val context = androidx.compose.ui.platform.LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    var menuLayoutId by remember { mutableStateOf<String?>(null) }
    var renameLayoutId by rememberSaveable { mutableStateOf<String?>(null) }
    var pendingDeleteId by rememberSaveable { mutableStateOf<String?>(null) }
    var showResetDefaultConfirm by rememberSaveable { mutableStateOf(false) }
    var renameValue by rememberSaveable { mutableStateOf("") }
    val copySuffix = stringResource(R.string.settings_input_layout_copy_suffix)
    val renameLayout = config.touchLayoutProfiles.firstOrNull { it.id == renameLayoutId }
    val pendingDelete = config.touchLayoutProfiles.firstOrNull { it.id == pendingDeleteId }

    LaunchedEffect(viewModel) {
        viewModel.messages.collect { message ->
            if (message == SettingsMessage.TouchLayoutRecentered) {
                snackbarHostState.showSnackbar(context.getString(R.string.settings_input_layout_recenter_done))
            }
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_input_layouts_title),
        snackbarHostState = snackbarHostState,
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
                                                if (isDefault) {
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_recenter)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            viewModel.updateTouchLayoutProfiles { profiles, activeId ->
                                                                val next = profiles.map {
                                                                    if (it.id == TouchLayoutProfile.DEFAULT_ID) {
                                                                        it.copy(
                                                                            opacity = if (it.opacity.isFinite()) it.opacity.coerceIn(0.15f, 1f) else 0.45f,
                                                                            buttonScale = if (it.buttonScale.isFinite()) it.buttonScale.coerceIn(0.5f, 2f) else 1f,
                                                                            hiddenControls = it.hiddenControls,
                                                                            portraitPlacements = com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator.sanitizePlacements(it.portraitPlacements),
                                                                            landscapePlacements = com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator.sanitizePlacements(it.landscapePlacements),
                                                                        )
                                                                    } else it
                                                                }
                                                                next to activeId
                                                            }
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_reset_default)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            showResetDefaultConfirm = true
                                                        },
                                                    )
                                                } else {
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_duplicate)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            val newId = UUID.randomUUID().toString()
                                                            viewModel.updateTouchLayoutProfiles { profiles, _ ->
                                                                val baseName = "${profile.name} $copySuffix"
                                                                var candidate = baseName
                                                                var suffix = 2
                                                                while (profiles.any { it.name.equals(candidate, ignoreCase = true) }) {
                                                                    candidate = "$baseName $suffix"
                                                                    suffix++
                                                                }
                                                                val copy = profile.copy(
                                                                    id = newId,
                                                                    name = candidate,
                                                                )
                                                                (profiles + copy) to newId
                                                            }
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_rename)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            renameValue = profile.name
                                                            renameLayoutId = profile.id
                                                        },
                                                    )
                                                    DropdownMenuItem(
                                                        text = { Text(stringResource(R.string.settings_input_layout_delete)) },
                                                        onClick = {
                                                            menuLayoutId = null
                                                            pendingDeleteId = profile.id
                                                        },
                                                    )
                                                }
                                            }
                                        }
                                    }
                                },
                                onClick = {
                                    viewModel.updateTouchLayoutProfiles { profiles, _ ->
                                        profiles to profile.id
                                    }
                                },
                            )
                        }
                    }
                }
            }
        }
    }

    renameLayout?.let { profile ->
        PenguinDSModalDialog(onDismissRequest = { renameLayoutId = null }) {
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
                        onClick = { renameLayoutId = null },
                        outlined = true,
                        modifier = Modifier.weight(1f),
                    )
                    PenguinDSPrimaryButton(
                        text = stringResource(R.string.action_save),
                        enabled = renameValue.isNotBlank(),
                        onClick = {
                            val trimmed = renameValue.trim()
                            viewModel.updateTouchLayoutProfiles { profiles, activeId ->
                                val renamed = profiles.map {
                                    if (it.id == profile.id) it.copy(name = trimmed) else it
                                }
                                renamed to activeId
                            }
                            renameLayoutId = null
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
                viewModel.updateTouchLayoutProfiles { profiles, activeId ->
                    val remaining = profiles.filterNot { it.id == profile.id }
                    val nextActiveId = if (activeId == profile.id) {
                        TouchLayoutProfile.DEFAULT_ID
                    } else {
                        activeId
                    }
                    remaining to nextActiveId
                }
                pendingDeleteId = null
            },
            onDismiss = { pendingDeleteId = null },
        )
    }

    if (showResetDefaultConfirm) {
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(R.string.layout_editor_reset_confirm_title),
            message = stringResource(R.string.layout_editor_reset_confirm_message),
            confirmLabel = stringResource(R.string.layout_editor_reset_action),
            cancelLabel = stringResource(R.string.action_cancel),
            onConfirm = {
                showResetDefaultConfirm = false
                viewModel.updateTouchLayoutProfiles { profiles, activeId ->
                    val reset = profiles.map {
                        if (it.id == TouchLayoutProfile.DEFAULT_ID) TouchLayoutProfile.default() else it
                    }
                    reset to activeId
                }
            },
            onDismiss = { showResetDefaultConfirm = false },
        )
    }
}

@Composable
fun KeyMappingSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val context = LocalContext.current
    val snackbarHostState = remember { SnackbarHostState() }
    var mappingButton by rememberSaveable { mutableStateOf<Int?>(null) }
    var pendingKeyCode by rememberSaveable(mappingButton) { mutableIntStateOf(KeyEvent.KEYCODE_UNKNOWN) }
    var showResetConfirmation by rememberSaveable { mutableStateOf(false) }
    var connectedControllers by remember(context) {
        mutableStateOf(GamepadInputMapper.connectedGamepads(context))
    }
    val unassignedLabel = stringResource(id = R.string.settings_input_key_unassigned)

    DisposableEffect(context) {
        val inputManager = context.getSystemService(Context.INPUT_SERVICE) as? InputManager
        val listener = object : InputManager.InputDeviceListener {
            override fun onInputDeviceAdded(deviceId: Int) {
                connectedControllers = GamepadInputMapper.connectedGamepads(context)
            }

            override fun onInputDeviceRemoved(deviceId: Int) {
                connectedControllers = GamepadInputMapper.connectedGamepads(context)
            }

            override fun onInputDeviceChanged(deviceId: Int) {
                connectedControllers = GamepadInputMapper.connectedGamepads(context)
            }
        }
        inputManager?.registerInputDeviceListener(listener, Handler(Looper.getMainLooper()))
        connectedControllers = GamepadInputMapper.connectedGamepads(context)
        onDispose {
            inputManager?.unregisterInputDeviceListener(listener)
        }
    }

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
                        SettingsSectionHeader(title = stringResource(id = R.string.settings_input_controllers_connected))
                        if (connectedControllers.isEmpty()) {
                            Text(
                                text = stringResource(id = R.string.settings_input_controllers_none),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.padding(
                                    horizontal = PenguinDSSpacing.md,
                                    vertical = PenguinDSSpacing.sm,
                                ),
                            )
                        } else {
                            connectedControllers.forEachIndexed { index, device ->
                                val typeLabel = if (GamepadInputMapper.isUsbDevice(device)) {
                                    stringResource(id = R.string.settings_input_controller_type_usb)
                                } else {
                                    stringResource(id = R.string.settings_input_controller_type_bt)
                                }
                                SettingsKeyMappingRow(
                                    title = device.name.ifBlank { typeLabel },
                                    keyLabel = typeLabel,
                                    showDivider = index < connectedControllers.lastIndex,
                                    onClick = {},
                                )
                            }
                        }
                    }
                }
            }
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
                                keyLabel = GamepadInputMapper.formatKeyCode(
                                    config.keyMappings[buttonMask]
                                        ?: PenguinDSConfig.DefaultKeyMappings.getValue(buttonMask),
                                    unassignedLabel,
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
        val conflictButton = remember(pendingKeyCode, activeButton, config.keyMappings) {
            if (pendingKeyCode == KeyEvent.KEYCODE_UNKNOWN) {
                null
            } else {
                config.keyMappings.entries.firstOrNull { (btn, code) ->
                    btn != activeButton && code == pendingKeyCode
                }?.key
            }
        }
        LaunchedEffect(activeButton) {
            focusRequester.requestFocus()
        }
        DisposableEffect(activeButton, context) {
            val mainActivity = context.findMainActivity()
            if (mainActivity != null) {
                mainActivity.activeHardwareKeyHandler = { ev ->
                    if (ev.action == KeyEvent.ACTION_DOWN &&
                        ev.repeatCount == 0 &&
                        ev.keyCode != KeyEvent.KEYCODE_UNKNOWN &&
                        !GamepadInputMapper.shouldIgnoreSystemKey(ev.keyCode)
                    ) {
                        pendingKeyCode = ev.keyCode
                        true
                    } else {
                        ev.action == KeyEvent.ACTION_UP &&
                            ev.keyCode != KeyEvent.KEYCODE_UNKNOWN &&
                            !GamepadInputMapper.shouldIgnoreSystemKey(ev.keyCode)
                    }
                }
                mainActivity.activeGenericMotionHandler = { ev ->
                    val captured = GamepadInputMapper.detectCapturedAxisCode(ev)
                    if (captured != null) {
                        pendingKeyCode = captured
                        true
                    } else {
                        false
                    }
                }
            }
            onDispose {
                if (mainActivity != null) {
                    mainActivity.activeHardwareKeyHandler = null
                    mainActivity.activeGenericMotionHandler = null
                }
            }
        }
        PenguinDSModalDialog(onDismissRequest = { mappingButton = null }) {
            @OptIn(ExperimentalLayoutApi::class)
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .focusRequester(focusRequester)
                    .onPreviewKeyEvent { event ->
                        val keyCode = event.nativeKeyEvent.keyCode
                        if (
                            event.type == KeyEventType.KeyDown &&
                            event.nativeKeyEvent.repeatCount == 0 &&
                            keyCode != KeyEvent.KEYCODE_UNKNOWN &&
                            !GamepadInputMapper.shouldIgnoreSystemKey(keyCode)
                        ) {
                            pendingKeyCode = keyCode
                            true
                        } else {
                            false
                        }
                    }
                    .focusable(),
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
                        text = GamepadInputMapper.formatKeyCode(pendingKeyCode, unassignedLabel),
                        style = MaterialTheme.typography.titleMedium,
                        color = MaterialTheme.colorScheme.primary,
                        textAlign = TextAlign.Center,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    if (conflictButton != null) {
                        Text(
                            text = stringResource(
                                id = R.string.settings_input_key_conflict,
                                stringResource(id = buttonNameResource(conflictButton)),
                            ),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error,
                            textAlign = TextAlign.Center,
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
                FlowRow(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm, Alignment.End),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.action_cancel),
                        onClick = { mappingButton = null },
                        outlined = true,
                    )
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.settings_input_key_clear),
                        onClick = {
                            viewModel.clearKeyMapping(activeButton)
                            mappingButton = null
                        },
                        outlined = true,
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

private tailrec fun Context.findMainActivity(): MainActivity? = when (this) {
    is MainActivity -> this
    is ContextWrapper -> baseContext.findMainActivity()
    else -> null
}

