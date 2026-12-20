package com.penguinds.emu.ui.emulator

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.unit.dp
import com.penguinds.emu.R
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.SavestateSlotInfo
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.theme.PenguinDSActionDialog
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSChipShape
import com.penguinds.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSResponsivePreviews
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSSwitch
import com.penguinds.emu.ui.theme.PenguinDSTheme

enum class SavestateDialogMode {
    SAVE,
    LOAD,
}

@Composable
fun PauseMenuDialog(
    romTitle: String,
    onResume: () -> Unit,
    onSaveState: () -> Unit,
    onLoadState: () -> Unit,
    onReset: () -> Unit,
    onQuickSettings: () -> Unit,
    onExit: () -> Unit,
) {
    PenguinDSActionDialog(
        title = stringResource(R.string.pause_menu_title),
        subtitle = romTitle,
        onDismissRequest = onResume,
        actions = {
            PenguinDSListRow(
                title = stringResource(R.string.pause_resume),
                iconPainter = painterResource(R.drawable.ic_play),
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                onClick = onResume,
            )
            PenguinDSListRow(
                title = stringResource(R.string.pause_save_state),
                iconPainter = painterResource(R.drawable.ic_save),
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                onClick = onSaveState,
            )
            PenguinDSListRow(
                title = stringResource(R.string.pause_load_state),
                iconPainter = painterResource(R.drawable.ic_folder_open),
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                onClick = onLoadState,
            )
            PenguinDSListRow(
                title = stringResource(R.string.pause_quick_settings),
                iconPainter = painterResource(R.drawable.ic_tune),
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                onClick = onQuickSettings,
            )
            PenguinDSListRow(
                title = stringResource(R.string.pause_reset),
                iconPainter = painterResource(R.drawable.ic_refresh),
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                onClick = onReset,
            )
            PenguinDSListRow(
                title = stringResource(R.string.pause_exit),
                iconPainter = painterResource(R.drawable.ic_exit),
                iconContainerColor = PenguinDSTheme.colors.iconBoxDestructive,
                iconTint = PenguinDSTheme.colors.onBrand,
                leadingContentSize = PenguinDSDimens.RowIconContainer,
                iconSpacing = PenguinDSDimens.RowIconSpacing,
                rowMinHeight = 64.dp,
                rowVerticalPadding = 8.dp,
                showDivider = false,
                onClick = onExit,
            )
        },
        footer = {
            PenguinDSSecondaryButton(
                text = stringResource(R.string.action_cancel),
                onClick = onResume,
                outlined = true,
            )
        },
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SavestateSlotsDialog(
    mode: SavestateDialogMode,
    slots: List<SavestateSlotInfo>,
    onSelectSlot: (Int) -> Unit,
    onDeleteSlot: (Int) -> Unit,
    onDismiss: () -> Unit,
    confirmOverwrite: Boolean = false,
    confirmLoad: Boolean = false,
    busy: Boolean = false,
) {
    val title = when (mode) {
        SavestateDialogMode.SAVE -> stringResource(id = R.string.pause_save_state)
        SavestateDialogMode.LOAD -> stringResource(id = R.string.pause_load_state)
    }
    var pendingDeleteSlot by remember { mutableStateOf<Int?>(null) }
    var pendingConfirmSlot by remember { mutableStateOf<Int?>(null) }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
        ) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )

            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                slots.forEach { slotInfo ->
                    val enabled = !busy && (mode == SavestateDialogMode.SAVE || slotInfo.exists)
                    PenguinDSCard(
                        onClick = if (enabled) ({
                            val shouldConfirm = when (mode) {
                                SavestateDialogMode.SAVE -> confirmOverwrite && slotInfo.exists
                                SavestateDialogMode.LOAD -> confirmLoad
                            }
                            if (shouldConfirm) pendingConfirmSlot = slotInfo.slot
                            else onSelectSlot(slotInfo.slot)
                        }) else null,
                    ) {
                        PenguinDSListRow(
                            title = stringResource(id = R.string.savestate_slot_title, slotInfo.slot),
                            subtitle = if (slotInfo.exists && slotInfo.formattedDate.isNotBlank()) {
                                slotInfo.formattedDate
                            } else {
                                stringResource(id = R.string.savestate_slot_empty)
                            },
                            enabled = enabled,
                            showDivider = false,
                            leadingContent = {
                                Box(
                                    modifier = Modifier
                                        .size(PenguinDSDimens.RowIconContainer)
                                        .clip(PenguinDSChipShape)
                                        .background(PenguinDSTheme.colors.tonalContainer)
                                        .border(
                                            1.dp,
                                            MaterialTheme.colorScheme.outlineVariant,
                                            PenguinDSChipShape,
                                        ),
                                    contentAlignment = Alignment.Center,
                                ) {
                                    val thumb = slotInfo.thumbnail
                                    if (thumb != null) {
                                        Image(
                                            bitmap = thumb,
                                            contentDescription = null,
                                            contentScale = ContentScale.Crop,
                                            modifier = Modifier.fillMaxSize(),
                                        )
                                    } else {
                                        Icon(
                                            painter = painterResource(id = R.drawable.ic_display),
                                            contentDescription = null,
                                            tint = PenguinDSTheme.colors.onTonalContainer,
                                            modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                                        )
                                    }
                                }
                            },
                            trailing = if (slotInfo.exists) {
                                {
                                    IconButton(
                                        onClick = { pendingDeleteSlot = slotInfo.slot },
                                        enabled = !busy,
                                        modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                                    ) {
                                        Icon(
                                            painter = painterResource(id = R.drawable.ic_delete),
                                            contentDescription = stringResource(id = R.string.savestate_delete_action),
                                            tint = MaterialTheme.colorScheme.error,
                                            modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                                        )
                                    }
                                }
                            } else null,
                        )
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
                    enabled = !busy,
                    outlined = true,
                )
            }
        }
    }

    val confirmSlot = pendingConfirmSlot
    if (confirmSlot != null) {
        val isOverwrite = mode == SavestateDialogMode.SAVE
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(
                id = if (isOverwrite) R.string.savestate_overwrite_confirm_title
                else R.string.savestate_load_confirm_title,
            ),
            message = stringResource(
                id = if (isOverwrite) R.string.savestate_overwrite_confirm_message
                else R.string.savestate_load_confirm_message,
                confirmSlot,
            ),
            confirmLabel = stringResource(
                id = if (isOverwrite) R.string.pause_save_state else R.string.pause_load_state,
            ),
            cancelLabel = stringResource(id = R.string.action_cancel),
            onConfirm = {
                pendingConfirmSlot = null
                onSelectSlot(confirmSlot)
            },
            onDismiss = { pendingConfirmSlot = null },
        )
    }

    val deleteSlot = pendingDeleteSlot
    if (deleteSlot != null) {
        PenguinDSDestructiveConfirmDialog(
            title = stringResource(id = R.string.savestate_delete_title),
            message = stringResource(id = R.string.savestate_delete_message),
            confirmLabel = stringResource(id = R.string.action_delete),
            cancelLabel = stringResource(id = R.string.action_cancel),
            onConfirm = {
                pendingDeleteSlot = null
                onDeleteSlot(deleteSlot)
            },
            onDismiss = { pendingDeleteSlot = null },
        )
    }
}

@Composable
fun ResetConfirmDialog(
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
) {
    PenguinDSDestructiveConfirmDialog(
        title = stringResource(id = R.string.pause_reset_confirm_title),
        message = stringResource(id = R.string.pause_reset_confirm),
        confirmLabel = stringResource(id = R.string.pause_reset),
        cancelLabel = stringResource(id = R.string.action_cancel),
        onConfirm = onConfirm,
        onDismiss = onDismiss,
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun QuickVideoSettingsDialog(
    config: PenguinDSConfig,
    onThreadedRenderChange: (Boolean) -> Unit,
    onFilterChange: (VideoFilterMode) -> Unit,
    onShowFpsChange: (Boolean) -> Unit,
    onFpsPositionChange: (FpsCounterPosition) -> Unit,
    onDismiss: () -> Unit,
    onRecenterControls: (() -> Unit)? = null,
    onDepth16BitChange: ((Boolean) -> Unit)? = null,
    onEdgeMarkingChange: ((Boolean) -> Unit)? = null,
    hasGameProfile: Boolean = false,
    onToggleGameProfile: ((Boolean) -> Unit)? = null,
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
        ) {
            Text(
                text = stringResource(id = R.string.pause_quick_settings),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )

            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                if (onToggleGameProfile != null) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = PenguinDSDimens.MinTouchTarget)
                            .clip(PenguinDSButtonShape)
                            .toggleable(
                                value = hasGameProfile,
                                role = Role.Switch,
                                onValueChange = onToggleGameProfile,
                            )
                            .padding(vertical = PenguinDSSpacing.xs),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = stringResource(id = R.string.quick_settings_game_profile_title),
                                style = MaterialTheme.typography.bodyLarge,
                                color = MaterialTheme.colorScheme.onSurface,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                            Text(
                                text = stringResource(id = R.string.quick_settings_game_profile_sub),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        PenguinDSSwitch(
                            checked = hasGameProfile,
                            onCheckedChange = null,
                        )
                    }
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = PenguinDSDimens.MinTouchTarget)
                        .clip(PenguinDSButtonShape)
                        .toggleable(
                            value = config.threadedRender,
                            role = Role.Switch,
                            onValueChange = onThreadedRenderChange,
                        )
                        .padding(vertical = PenguinDSSpacing.xs),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = if (config.threadedRender) {
                            stringResource(id = R.string.quick_settings_renderer_threaded)
                        } else {
                            stringResource(id = R.string.quick_settings_renderer_single)
                        },
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                    PenguinDSSwitch(
                        checked = config.threadedRender,
                        onCheckedChange = null,
                    )
                }

                if (onDepth16BitChange != null) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = PenguinDSDimens.MinTouchTarget)
                            .clip(PenguinDSButtonShape)
                            .toggleable(
                                value = config.depth16Bit,
                                role = Role.Switch,
                                onValueChange = onDepth16BitChange,
                            )
                            .padding(vertical = PenguinDSSpacing.xs),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = stringResource(id = R.string.settings_video_depth_16bit_title),
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurface,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f),
                        )
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        PenguinDSSwitch(
                            checked = config.depth16Bit,
                            onCheckedChange = null,
                        )
                    }
                }

                if (onEdgeMarkingChange != null) {
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = PenguinDSDimens.MinTouchTarget)
                            .clip(PenguinDSButtonShape)
                            .toggleable(
                                value = config.edgeMarkingEnabled,
                                role = Role.Switch,
                                onValueChange = onEdgeMarkingChange,
                            )
                            .padding(vertical = PenguinDSSpacing.xs),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = stringResource(id = R.string.settings_video_edge_marking_title),
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurface,
                            maxLines = 2,
                            overflow = TextOverflow.Ellipsis,
                            modifier = Modifier.weight(1f),
                        )
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        PenguinDSSwitch(
                            checked = config.edgeMarkingEnabled,
                            onCheckedChange = null,
                        )
                    }
                }

                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

                Text(
                    text = stringResource(id = R.string.settings_video_filter_title),
                    style = MaterialTheme.typography.labelLarge,
                    color = PenguinDSTheme.colors.accent,
                    modifier = Modifier.semantics { heading() },
                )
                QuickRadioRow(
                    label = stringResource(id = R.string.settings_video_filter_nearest),
                    selected = config.videoFilter == VideoFilterMode.NEAREST,
                    onClick = { onFilterChange(VideoFilterMode.NEAREST) },
                )
                QuickRadioRow(
                    label = stringResource(id = R.string.settings_video_filter_linear),
                    selected = config.videoFilter == VideoFilterMode.LINEAR,
                    onClick = { onFilterChange(VideoFilterMode.LINEAR) },
                )

                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .heightIn(min = PenguinDSDimens.MinTouchTarget)
                        .clip(PenguinDSButtonShape)
                        .toggleable(
                            value = config.showFpsCounter,
                            role = Role.Switch,
                            onValueChange = onShowFpsChange,
                        )
                        .padding(vertical = PenguinDSSpacing.xs),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = stringResource(id = R.string.settings_video_fps_title),
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                    PenguinDSSwitch(
                        checked = config.showFpsCounter,
                        onCheckedChange = null,
                    )
                }

                if (config.showFpsCounter) {
                    Text(
                        text = stringResource(id = R.string.settings_video_fps_pos_title),
                        style = MaterialTheme.typography.labelLarge,
                        color = PenguinDSTheme.colors.accent,
                        modifier = Modifier.semantics { heading() },
                    )
                    QuickRadioRow(
                        label = stringResource(id = R.string.settings_fps_top_left),
                        selected = config.fpsPosition == FpsCounterPosition.TOP_LEFT,
                        onClick = { onFpsPositionChange(FpsCounterPosition.TOP_LEFT) },
                    )
                    QuickRadioRow(
                        label = stringResource(id = R.string.settings_fps_top_right),
                        selected = config.fpsPosition == FpsCounterPosition.TOP_RIGHT,
                        onClick = { onFpsPositionChange(FpsCounterPosition.TOP_RIGHT) },
                    )
                    QuickRadioRow(
                        label = stringResource(id = R.string.settings_fps_bottom_left),
                        selected = config.fpsPosition == FpsCounterPosition.BOTTOM_LEFT,
                        onClick = { onFpsPositionChange(FpsCounterPosition.BOTTOM_LEFT) },
                    )
                    QuickRadioRow(
                        label = stringResource(id = R.string.settings_fps_bottom_right),
                        selected = config.fpsPosition == FpsCounterPosition.BOTTOM_RIGHT,
                        onClick = { onFpsPositionChange(FpsCounterPosition.BOTTOM_RIGHT) },
                    )
                }

                if (onRecenterControls != null) {
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                    PenguinDSListRow(
                        title = stringResource(id = R.string.layout_editor_recenter_title),
                        subtitle = stringResource(id = R.string.layout_editor_recenter_sub),
                        iconPainter = painterResource(id = R.drawable.ic_restart_alt),
                        showDivider = false,
                        onClick = onRecenterControls,
                    )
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
private fun QuickRadioRow(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = PenguinDSDimens.MinTouchTarget)
            .clip(PenguinDSButtonShape)
            .selectable(
                selected = selected,
                role = Role.RadioButton,
                onClick = onClick,
            )
            .padding(vertical = PenguinDSSpacing.xs),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        RadioButton(selected = selected, onClick = null)
        Spacer(modifier = Modifier.width(PenguinDSSpacing.xs))
        Text(
            text = label,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
    }
}

@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun PauseMenuDialogPreview() {
    PenguinDSTheme {
        PauseMenuDialog(
            romTitle = "New Super Mario Bros.",
            onResume = {},
            onSaveState = {},
            onLoadState = {},
            onReset = {},
            onQuickSettings = {},
            onExit = {},
        )
    }
}

@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun SavestateSlotsDialogPreview() {
    PenguinDSTheme {
        SavestateSlotsDialog(
            mode = SavestateDialogMode.SAVE,
            slots = listOf(
                SavestateSlotInfo(slot = 1, exists = true, timestampMs = 1L, formattedDate = "12 dic 2026 · 20:14", thumbnail = null),
                SavestateSlotInfo(slot = 2, exists = false, timestampMs = 0L, formattedDate = "", thumbnail = null),
                SavestateSlotInfo(slot = 3, exists = true, timestampMs = 1L, formattedDate = "10 dic 2026 · 18:02", thumbnail = null),
            ),
            onSelectSlot = {},
            onDeleteSlot = {},
            onDismiss = {},
        )
    }
}

@PreviewFontScale
@PreviewLightDark
@Composable
private fun QuickVideoSettingsDialogPreview() {
    PenguinDSTheme {
        QuickVideoSettingsDialog(
            config = PenguinDSConfig(showFpsCounter = true),
            onThreadedRenderChange = {},
            onFilterChange = {},
            onShowFpsChange = {},
            onFpsPositionChange = {},
            onDismiss = {},
        )
    }
}
