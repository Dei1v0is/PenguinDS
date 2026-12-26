package com.penguinds.emu.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Slider
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.penguinds.emu.R
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSScaffold
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSectionHeader
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSSwitch
import com.penguinds.emu.ui.theme.PenguinDSTheme
import com.penguinds.emu.ui.theme.PenguinDSIconBox
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.concurrent.atomic.AtomicReference
import kotlin.math.roundToInt

@Composable
fun SettingsScaffold(
    title: String,
    onNavigateBack: () -> Unit,
    snackbarHostState: SnackbarHostState? = null,
    actions: @Composable RowScope.() -> Unit = {},
    content: @Composable (PaddingValues) -> Unit,
) {
    PenguinDSScaffold(
        title = title,
        snackbarHostState = snackbarHostState,
        actions = actions,
        navigationIcon = {
            IconButton(
                onClick = onNavigateBack,
                modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
            ) {
                Icon(
                    imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                    contentDescription = stringResource(id = R.string.emulator_back),
                )
            }
        },
        content = content,
    )
}

@Composable
fun SettingsSectionHeader(title: String) {
    PenguinDSSectionHeader(
        title = title,
        horizontalPadding = 4.dp,
        topPadding = 0.dp,
        bottomPadding = 8.dp,
    )
}

@Composable
fun SettingsCategoryRow(
    title: String,
    subtitle: String,
    iconPainter: Painter? = null,
    iconVector: ImageVector? = null,
    selected: Boolean = false,
    showDivider: Boolean = true,
    onClick: () -> Unit,
) {
    PenguinDSListRow(
        title = title,
        subtitle = subtitle,
        iconPainter = iconPainter,
        iconVector = iconVector,
        selected = selected,
        rowModifier = Modifier.semantics { this.selected = selected },
        rowMinHeight = 60.dp,
        showDivider = showDivider,
        onClick = onClick,
    )
}

@Composable
fun SettingsClickItem(
    title: String,
    subtitle: String,
    iconPainter: Painter? = null,
    iconVector: ImageVector? = null,
    enabled: Boolean = true,
    isDestructive: Boolean = false,
    showDivider: Boolean = true,
    badges: (@Composable () -> Unit)? = null,
    footer: (@Composable () -> Unit)? = null,
    trailing: (@Composable () -> Unit)? = null,
    subtitleMaxLines: Int = 2,
    textOverflow: TextOverflow = TextOverflow.Ellipsis,
    onClick: () -> Unit,
) {
    val colors = PenguinDSTheme.colors
    val containerColor = if (isDestructive) {
        MaterialTheme.colorScheme.errorContainer
    } else {
        colors.tonalContainer
    }
    val tint = if (isDestructive) {
        MaterialTheme.colorScheme.error
    } else {
        colors.accent
    }
    PenguinDSListRow(
        title = title,
        subtitle = subtitle.takeIf { it.isNotBlank() },
        iconPainter = iconPainter,
        iconVector = iconVector,
        iconContainerColor = containerColor,
        iconTint = tint,
        leadingContentSize = 36.dp,
        iconSpacing = 12.dp,
        badges = badges,
        footer = footer,
        trailing = trailing,
        enabled = enabled,
        showDivider = showDivider,
        titleMaxLines = 2,
        subtitleMaxLines = subtitleMaxLines,
        textOverflow = textOverflow,
        rowMinHeight = 58.dp,
        onClick = onClick,
    )
}

@Composable
fun SettingsSwitchItem(
    title: String,
    subtitle: String,
    checked: Boolean,
    iconPainter: Painter? = null,
    iconVector: ImageVector? = null,
    enabled: Boolean = true,
    showDivider: Boolean = true,
    wrapText: Boolean = false,
    badges: (@Composable () -> Unit)? = null,
    onCheckedChange: (Boolean) -> Unit,
) {
    val colors = PenguinDSTheme.colors
    PenguinDSListRow(
        title = title,
        subtitle = subtitle,
        iconPainter = iconPainter,
        iconVector = iconVector,
        iconContainerColor = colors.tonalContainer,
        iconTint = colors.accent,
        leadingContentSize = 36.dp,
        iconSpacing = 12.dp,
        badges = badges,
        enabled = enabled,
        showDivider = showDivider,
        titleMaxLines = if (wrapText) Int.MAX_VALUE else 2,
        subtitleMaxLines = if (wrapText) Int.MAX_VALUE else 2,
        textOverflow = if (wrapText) TextOverflow.Clip else TextOverflow.Ellipsis,
        rowMinHeight = 58.dp,
        rowModifier = Modifier.toggleable(
            value = checked,
            enabled = enabled,
            role = Role.Switch,
            onValueChange = onCheckedChange,
        ),
        trailing = {
            PenguinDSSwitch(
                checked = checked,
                enabled = enabled,
                onCheckedChange = null,
            )
        },
    )
}

@Composable
fun SnoSlider(
    title: String,
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    formatValue: (Float) -> String,
    iconPainter: Painter? = null,
    iconVector: ImageVector? = null,
    steps: Int = 0,
    enabled: Boolean = true,
    showDivider: Boolean = true,
    modifier: Modifier = Modifier,
    onValueChange: (Float) -> Unit = {},
    onValueChangeFinished: (Float) -> Unit = {},
    onPreviewValueChange: ((Float) -> Unit)? = null,
    resolveValueAfterFinish: (Float) -> Float = { it },
    horizontalContentPadding: Dp = PenguinDSDimens.RowHorizontalPadding,
) {
    var sliderValue by remember(valueRange.start, valueRange.endInclusive) {
        mutableFloatStateOf(value.coerceIn(valueRange))
    }
    var isDragging by remember { mutableStateOf(false) }
    var lastExternalValue by remember(valueRange.start, valueRange.endInclusive) {
        mutableFloatStateOf(value.coerceIn(valueRange))
    }

    androidx.compose.runtime.LaunchedEffect(value) {
        if (value != lastExternalValue) {
            lastExternalValue = value
            if (!isDragging) {
                sliderValue = value.coerceIn(valueRange)
            }
        }
    }

    val previewCallback = remember { AtomicReference(onPreviewValueChange) }
    SideEffect { previewCallback.set(onPreviewValueChange) }
    val pendingPreview = remember { AtomicReference<Float?>(null) }
    val previewJob = remember { arrayOfNulls<Job>(1) }
    val previewScope = androidx.compose.runtime.rememberCoroutineScope()

    DisposableEffect(Unit) {
        onDispose {
            pendingPreview.set(null)
            previewJob[0]?.cancel()
            previewJob[0] = null
        }
    }

    fun schedulePreview(nextValue: Float) {
        if (onPreviewValueChange == null) return
        pendingPreview.set(nextValue)
        if (previewJob[0]?.isActive == true) return

        previewJob[0] = previewScope.launch {
            while (true) {
                delay(40)
                val latestValue = pendingPreview.getAndSet(null) ?: break
                withContext(Dispatchers.IO) {
                    previewCallback.get()?.invoke(latestValue)
                }
            }
            previewJob[0] = null
        }
    }

    Column(modifier = modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(
                    horizontal = horizontalContentPadding,
                    vertical = PenguinDSDimens.RowVerticalPadding,
                ),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (iconVector != null || iconPainter != null) {
                PenguinDSIconBox(
                    iconVector = iconVector,
                    iconPainter = iconPainter,
                    containerColor = PenguinDSTheme.colors.tonalContainer,
                    iconTint = PenguinDSTheme.colors.accent,
                    containerSize = 36.dp,
                    enabled = enabled,
                )
                Spacer(modifier = Modifier.width(12.dp))
            }
            Column(modifier = Modifier.weight(1f)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = title,
                        style = MaterialTheme.typography.titleMedium,
                        color = if (enabled) MaterialTheme.colorScheme.onSurface else PenguinDSTheme.colors.textDisabled,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.weight(1f),
                    )
                    Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                    Surface(
                        shape = RoundedCornerShape(8.dp),
                        color = PenguinDSTheme.colors.tonalContainer,
                    ) {
                        Text(
                            text = formatValue(sliderValue),
                            style = MaterialTheme.typography.labelLarge,
                            color = PenguinDSTheme.colors.onTonalContainer,
                            maxLines = 1,
                            modifier = Modifier.padding(horizontal = 8.dp, vertical = 2.dp),
                        )
                    }
                }
                Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                Slider(
                    value = sliderValue,
                    onValueChange = { nextValue ->
                        isDragging = true
                        sliderValue = nextValue
                        onValueChange(nextValue)
                        schedulePreview(nextValue)
                    },
                    valueRange = valueRange,
                    steps = steps,
                    enabled = enabled,
                    onValueChangeFinished = {
                        isDragging = false
                        pendingPreview.set(null)
                        previewJob[0]?.cancel()
                        previewJob[0] = null
                        onValueChangeFinished(sliderValue)
                        sliderValue = resolveValueAfterFinish(sliderValue).coerceIn(valueRange)
                    },
                    modifier = Modifier
                        .heightIn(min = PenguinDSDimens.MinTouchTarget)
                        .semantics { contentDescription = title },
                )
            }
        }
        if (showDivider) {
            HorizontalDivider(
                modifier = Modifier.padding(
                    start = if (iconVector != null || iconPainter != null) {
                        horizontalContentPadding + 36.dp + 12.dp
                    } else {
                        horizontalContentPadding
                    },
                ),
                thickness = 0.5.dp,
                color = MaterialTheme.colorScheme.outlineVariant,
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun <T> SingleChoiceDialog(
    title: String,
    options: List<Pair<T, String>>,
    selected: T,
    onDismiss: () -> Unit,
    onSelect: (T) -> Unit,
    disabledOptions: Set<T> = emptySet(),
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm)) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
            ) {
                options.forEach { (value, label) ->
                    val optionEnabled = value !in disabledOptions
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .heightIn(min = PenguinDSDimens.MinTouchTarget)
                            .selectable(
                                selected = value == selected,
                                enabled = optionEnabled,
                                role = Role.RadioButton,
                                onClick = {
                                    onSelect(value)
                                    onDismiss()
                                },
                            )
                            .padding(vertical = PenguinDSSpacing.xs),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        RadioButton(
                            selected = value == selected,
                            enabled = optionEnabled,
                            onClick = null,
                        )
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = label,
                                style = MaterialTheme.typography.bodyLarge,
                                color = if (optionEnabled) {
                                    MaterialTheme.colorScheme.onSurface
                                } else {
                                    PenguinDSTheme.colors.textDisabled
                                },
                                maxLines = 2,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                    }
                }
            }
            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
            PenguinDSSecondaryButton(
                text = stringResource(id = R.string.action_close),
                onClick = onDismiss,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }
}

fun formatPercent(fraction: Float): String = "${(fraction * 100f).roundToInt()}%"
