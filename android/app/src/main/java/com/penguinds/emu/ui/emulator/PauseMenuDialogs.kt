package com.penguinds.emu.ui.emulator

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Surface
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
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.KeyboardArrowDown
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
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.settings.SingleChoiceDialog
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
            val colors = PenguinDSTheme.colors
            Surface(
                shape = RoundedCornerShape(16.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = if (colors.isDark) 0.30f else 0.36f),
                border = androidx.compose.foundation.BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(modifier = Modifier.fillMaxWidth()) {
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_resume),
                        iconPainter = painterResource(R.drawable.ic_play),
                        iconContainerColor = colors.iconBox,
                        iconTint = colors.onBrand,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        onClick = onResume,
                    )
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_save_state),
                        iconPainter = painterResource(R.drawable.ic_save),
                        iconContainerColor = colors.tonalContainer,
                        iconTint = colors.accent,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        onClick = onSaveState,
                    )
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_load_state),
                        iconPainter = painterResource(R.drawable.ic_folder_open),
                        iconContainerColor = colors.tonalContainer,
                        iconTint = colors.accent,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        onClick = onLoadState,
                    )
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_quick_settings),
                        iconPainter = painterResource(R.drawable.ic_tune),
                        iconContainerColor = colors.tonalContainer,
                        iconTint = colors.accent,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        onClick = onQuickSettings,
                    )
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_reset),
                        iconPainter = painterResource(R.drawable.ic_refresh),
                        iconContainerColor = colors.tonalContainer,
                        iconTint = colors.accent,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        onClick = onReset,
                    )
                    PenguinDSListRow(
                        title = stringResource(R.string.pause_exit),
                        iconPainter = painterResource(R.drawable.ic_exit),
                        iconContainerColor = MaterialTheme.colorScheme.errorContainer,
                        iconTint = MaterialTheme.colorScheme.error,
                        leadingContentSize = 36.dp,
                        iconSpacing = 12.dp,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        showDivider = false,
                        onClick = onExit,
                    )
                }
            }
        },
        footer = {
            PenguinDSSecondaryButton(
                text = stringResource(R.string.action_cancel),
                onClick = onResume,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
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

            PenguinDSSecondaryButton(
                text = stringResource(id = R.string.action_close),
                onClick = onDismiss,
                enabled = !busy,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
            )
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
    onDepth16BitChange: ((Boolean) -> Unit)? = null,
    onEdgeMarkingChange: ((Boolean) -> Unit)? = null,
    onScreenArrangementChange: ((ScreenArrangement) -> Unit)? = null,
) {
    var showFilterDialog by remember { mutableStateOf(false) }
    var showFpsPosDialog by remember { mutableStateOf(false) }
    var showArrangementDialog by remember { mutableStateOf(false) }

    val normalizedArrangement = if (config.screenArrangement == ScreenArrangement.HORIZONTAL) {
        ScreenArrangement.HORIZONTAL
    } else {
        ScreenArrangement.VERTICAL
    }
    val arrangementLabel = if (normalizedArrangement == ScreenArrangement.HORIZONTAL) {
        stringResource(id = R.string.screen_arrangement_horizontal)
    } else {
        stringResource(id = R.string.screen_arrangement_vertical)
    }

    val filterLabel = when (config.videoFilter) {
        VideoFilterMode.NEAREST -> stringResource(id = R.string.settings_video_filter_nearest)
        VideoFilterMode.LINEAR -> stringResource(id = R.string.settings_video_filter_linear)
    }
    val fpsPosLabel = when (config.fpsPosition) {
        FpsCounterPosition.TOP_LEFT -> stringResource(id = R.string.settings_fps_top_left)
        FpsCounterPosition.TOP_RIGHT -> stringResource(id = R.string.settings_fps_top_right)
        FpsCounterPosition.BOTTOM_LEFT -> stringResource(id = R.string.settings_fps_bottom_left)
        FpsCounterPosition.BOTTOM_RIGHT -> stringResource(id = R.string.settings_fps_bottom_right)
    }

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

            Surface(
                shape = RoundedCornerShape(16.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = if (PenguinDSTheme.colors.isDark) 0.30f else 0.36f),
                border = androidx.compose.foundation.BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant),
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false),
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .verticalScroll(rememberScrollState())
                        .padding(horizontal = 14.dp, vertical = 6.dp),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                ) {
                // Contador de FPS arriba del menú de ajustes rápidos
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
                    QuickSelectorRow(
                        title = stringResource(id = R.string.settings_video_fps_pos_title),
                        value = fpsPosLabel,
                        onClick = { showFpsPosDialog = true },
                    )
                }

                HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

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

                if (onScreenArrangementChange != null) {
                    QuickSelectorRow(
                        title = stringResource(id = R.string.layout_editor_orientation),
                        value = arrangementLabel,
                        onClick = { showArrangementDialog = true },
                    )
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }

                // Selector de filtro de pantalla igual que en el menú de Video
                QuickSelectorRow(
                    title = stringResource(id = R.string.settings_video_filter_title),
                    value = filterLabel,
                    onClick = { showFilterDialog = true },
                )
                }
            }

            PenguinDSSecondaryButton(
                text = stringResource(id = R.string.action_close),
                onClick = onDismiss,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }

    if (showArrangementDialog && onScreenArrangementChange != null) {
        SingleChoiceDialog(
            title = stringResource(id = R.string.layout_editor_orientation),
            options = listOf(
                ScreenArrangement.VERTICAL to stringResource(id = R.string.screen_arrangement_vertical),
                ScreenArrangement.HORIZONTAL to stringResource(id = R.string.screen_arrangement_horizontal),
            ),
            selected = normalizedArrangement,
            onDismiss = { showArrangementDialog = false },
            onSelect = onScreenArrangementChange,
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
            onSelect = onFilterChange,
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
            onSelect = onFpsPositionChange,
        )
    }
}

@Composable
private fun QuickSelectorRow(
    title: String,
    value: String,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = PenguinDSDimens.MinTouchTarget)
            .clip(PenguinDSButtonShape)
            .clickable(onClick = onClick)
            .padding(vertical = PenguinDSSpacing.sm),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
        Surface(
            shape = RoundedCornerShape(8.dp),
            color = PenguinDSTheme.colors.tonalContainer,
        ) {
            Row(
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = value,
                    style = MaterialTheme.typography.labelMedium,
                    color = PenguinDSTheme.colors.onTonalContainer,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Spacer(modifier = Modifier.width(2.dp))
                Icon(
                    imageVector = Icons.Rounded.KeyboardArrowDown,
                    contentDescription = null,
                    tint = PenguinDSTheme.colors.onTonalContainer,
                    modifier = Modifier.size(16.dp),
                )
            }
        }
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
