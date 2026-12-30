/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 * Sistema de diseño PenguinDS: componentes base reutilizables (una sola fuente de verdad).
 */
package com.penguinds.emu.ui.theme

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.BoxWithConstraintsScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.layout.statusBarsIgnoringVisibility
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ripple
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.painter.Painter
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import android.view.WindowManager
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.compose.ui.window.DialogWindowProvider
import com.penguinds.emu.R

/**
 * Contenedor que limita el ancho máximo de lectura en pantallas grandes (~640dp).
 */
@Composable
fun PenguinDSMaxWidthContainer(
    modifier: Modifier = Modifier,
    content: @Composable BoxScope.() -> Unit,
) {
    Box(
        modifier = modifier.fillMaxWidth(),
        contentAlignment = Alignment.TopCenter,
    ) {
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .widthIn(max = PenguinDSDimens.MaxContentWidth),
            content = content,
        )
    }
}

/**
 * Cabecera de marca sólida con una franja diferenciada para la barra de estado.
 */
@Composable
fun PenguinDSTopBar(
    title: String,
    modifier: Modifier = Modifier,
    navigationIcon: (@Composable () -> Unit)? = null,
    titleContent: (@Composable () -> Unit)? = null,
    actions: @Composable RowScope.() -> Unit = {},
) {
    val extendedColors = PenguinDSTheme.colors
    val headerInsets = WindowInsets.displayCutout.only(WindowInsetsSides.Horizontal)
        .union(WindowInsets.navigationBars.only(WindowInsetsSides.Horizontal))

    Column(
        modifier = modifier
            .fillMaxWidth()
            .background(extendedColors.brandBlue),
    ) {
        PenguinDSStatusBarStrip()
        Box(
            modifier = Modifier
                .fillMaxWidth()
                .windowInsetsPadding(headerInsets)
                .heightIn(min = PenguinDSDimens.TopBarContentHeight),
        ) {
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(horizontal = PenguinDSSpacing.sm, vertical = PenguinDSSpacing.sm),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                if (navigationIcon != null) {
                    CompositionLocalProvider(LocalContentColor provides extendedColors.onBrand) {
                        navigationIcon()
                    }
                    Spacer(modifier = Modifier.width(PenguinDSSpacing.xs))
                } else {
                    Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                }

                Box(
                    modifier = Modifier.weight(1f),
                    contentAlignment = Alignment.CenterStart,
                ) {
                    if (titleContent != null) {
                        titleContent()
                    } else {
                        Text(
                            text = title,
                            style = MaterialTheme.typography.titleLarge,
                            color = extendedColors.onBrand,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }

                CompositionLocalProvider(LocalContentColor provides extendedColors.onBrand) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        content = actions,
                    )
                }
            }
        }
    }
}

@Composable
@OptIn(ExperimentalLayoutApi::class)
private fun PenguinDSStatusBarStrip() {
    Spacer(
        modifier = Modifier
            .fillMaxWidth()
            .windowInsetsTopHeight(WindowInsets.statusBarsIgnoringVisibility)
            .background(PenguinDSTheme.colors.statusBar),
    )
}

/**
 * Scaffold base edge-to-edge de PenguinDS:
 * - Cabecera sólida integrada tras la barra de estado
 * - Barra de navegación inferior limpia sin velo y respetada en contentPadding / snackbars
 */
@Composable
fun PenguinDSScaffold(
    title: String,
    modifier: Modifier = Modifier,
    navigationIcon: (@Composable () -> Unit)? = null,
    titleContent: (@Composable () -> Unit)? = null,
    actions: @Composable RowScope.() -> Unit = {},
    snackbarHostState: SnackbarHostState? = null,
    floatingActionButton: @Composable () -> Unit = {},
    content: @Composable (PaddingValues) -> Unit,
) {
    val bodyInsets = WindowInsets.navigationBars.union(
        WindowInsets.displayCutout.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom),
    )

    Box(
        modifier = modifier
            .fillMaxSize()
            .background(MaterialTheme.colorScheme.background),
    ) {
        Scaffold(
            modifier = Modifier.fillMaxSize(),
            containerColor = Color.Transparent,
            contentWindowInsets = bodyInsets,
            snackbarHost = {
                if (snackbarHostState != null) {
                    SnackbarHost(hostState = snackbarHostState)
                }
            },
            floatingActionButton = floatingActionButton,
            topBar = {
                PenguinDSTopBar(
                    title = title,
                    navigationIcon = navigationIcon,
                    titleContent = titleContent,
                    actions = actions,
                )
            },
            content = content,
        )
    }
}

/**
 * Botón primario relleno con el degradado de marca PenguinDS (12dp, >=48dp táctil).
 */
@Composable
fun PenguinDSPrimaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
    minHeight: Dp = PenguinDSDimens.MinTouchTarget,
) {
    val extendedColors = PenguinDSTheme.colors
    val interactionSource = remember { MutableInteractionSource() }
    val pressed by interactionSource.collectIsPressedAsState()
    val alpha by animateFloatAsState(
        targetValue = when {
            !enabled -> 0.5f
            pressed -> 0.86f
            else -> 1f
        },
        animationSpec = tween(durationMillis = 150),
        label = "primaryButtonAlpha",
    )

    val containerModifier = if (enabled) {
        Modifier.background(extendedColors.brandBlue, PenguinDSButtonShape)
    } else {
        Modifier.background(MaterialTheme.colorScheme.surfaceVariant, PenguinDSButtonShape)
    }
    val contentColor = if (enabled) {
        extendedColors.onBrand
    } else {
        MaterialTheme.colorScheme.onSurfaceVariant
    }

    Box(
        modifier = modifier
            .heightIn(min = minHeight)
            .clip(PenguinDSButtonShape)
            .then(containerModifier)
            .alpha(alpha)
            .clickable(
                enabled = enabled,
                role = Role.Button,
                interactionSource = interactionSource,
                indication = ripple(color = extendedColors.onBrand),
                onClick = onClick,
            )
            .padding(
                horizontal = PenguinDSSpacing.md,
                vertical = if (minHeight < PenguinDSDimens.MinTouchTarget) 4.dp else PenguinDSSpacing.md,
            ),
        contentAlignment = Alignment.Center,
    ) {
        ButtonLabelRow(
            text = text,
            contentColor = contentColor,
            iconVector = iconVector,
            iconPainter = iconPainter,
        )
    }
}

/**
 * Botón secundario tonal o con borde (12dp, >=48dp táctil).
 */
@Composable
fun PenguinDSSecondaryButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    outlined: Boolean = false,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
) {
    val extendedColors = PenguinDSTheme.colors
    if (outlined) {
        OutlinedButton(
            onClick = onClick,
            enabled = enabled,
            shape = PenguinDSButtonShape,
            border = BorderStroke(
                width = 1.dp,
                color = if (enabled) {
                    MaterialTheme.colorScheme.outline
                } else {
                    MaterialTheme.colorScheme.outline.copy(alpha = 0.45f)
                },
            ),
            colors = ButtonDefaults.outlinedButtonColors(
                contentColor = extendedColors.accent,
                disabledContentColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
            ),
            contentPadding = PaddingValues(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.md),
            modifier = modifier.heightIn(min = PenguinDSDimens.MinTouchTarget),
        ) {
            ButtonLabelRow(
                text = text,
                contentColor = LocalContentColor.current,
                iconVector = iconVector,
                iconPainter = iconPainter,
            )
        }
    } else {
        Button(
            onClick = onClick,
            enabled = enabled,
            shape = PenguinDSButtonShape,
            elevation = ButtonDefaults.buttonElevation(
                defaultElevation = 0.dp,
                pressedElevation = 0.dp,
                disabledElevation = 0.dp,
            ),
            colors = ButtonDefaults.buttonColors(
                containerColor = extendedColors.tonalContainer,
                contentColor = extendedColors.onTonalContainer,
                disabledContainerColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f),
                disabledContentColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
            ),
            contentPadding = PaddingValues(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.md),
            modifier = modifier.heightIn(min = PenguinDSDimens.MinTouchTarget),
        ) {
            ButtonLabelRow(
                text = text,
                contentColor = LocalContentColor.current,
                iconVector = iconVector,
                iconPainter = iconPainter,
            )
        }
    }
}

/**
 * Botón destructivo rojo (solo para acciones destructivas, 12dp, >=48dp táctil).
 */
@Composable
fun PenguinDSDestructiveButton(
    text: String,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
    tonal: Boolean = false,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
) {
    val container = if (tonal) MaterialTheme.colorScheme.errorContainer else MaterialTheme.colorScheme.error
    val content = if (tonal) MaterialTheme.colorScheme.onErrorContainer else MaterialTheme.colorScheme.onError

    Button(
        onClick = onClick,
        enabled = enabled,
        shape = PenguinDSButtonShape,
        elevation = ButtonDefaults.buttonElevation(
            defaultElevation = 0.dp,
            pressedElevation = 0.dp,
            disabledElevation = 0.dp,
        ),
        colors = ButtonDefaults.buttonColors(
            containerColor = container,
            contentColor = content,
            disabledContainerColor = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.6f),
            disabledContentColor = MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
        ),
        contentPadding = PaddingValues(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.md),
        modifier = modifier.heightIn(min = PenguinDSDimens.MinTouchTarget),
    ) {
        ButtonLabelRow(
            text = text,
            contentColor = LocalContentColor.current,
            iconVector = iconVector,
            iconPainter = iconPainter,
        )
    }
}

@Composable
private fun ButtonLabelRow(
    text: String,
    contentColor: Color,
    iconVector: ImageVector?,
    iconPainter: Painter?,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.Center,
    ) {
        if (iconVector != null) {
            Icon(
                imageVector = iconVector,
                contentDescription = null,
                tint = contentColor,
                modifier = Modifier.size(PenguinDSDimens.ButtonIconSize),
            )
            Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
        } else if (iconPainter != null) {
            Icon(
                painter = iconPainter,
                contentDescription = null,
                tint = contentColor,
                modifier = Modifier.size(PenguinDSDimens.ButtonIconSize),
            )
            Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
        }
        Text(
            text = text,
            style = MaterialTheme.typography.labelLarge,
            color = contentColor,
            textAlign = TextAlign.Center,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

/**
 * Tarjeta plana PenguinDS (16dp, borde sutil, sin sombras costosas).
 */
@Composable
fun PenguinDSCard(
    modifier: Modifier = Modifier,
    onClick: (() -> Unit)? = null,
    containerAlpha: Float = 1f,
    content: @Composable ColumnScope.() -> Unit,
) {
    val cardModifier = modifier
        .fillMaxWidth()
        .clip(PenguinDSCardShape)
        .border(1.dp, MaterialTheme.colorScheme.outlineVariant.copy(alpha = containerAlpha), PenguinDSCardShape)
        .let { if (onClick != null) it.clickable(onClick = onClick) else it }

    Surface(
        shape = PenguinDSCardShape,
        color = MaterialTheme.colorScheme.surface.copy(alpha = containerAlpha),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp,
        modifier = cardModifier,
    ) {
        Column(content = content)
    }
}

/**
 * Encabezado de sección sobre cuadrícula 4/8dp.
 */
@Composable
fun PenguinDSSectionHeader(
    title: String,
    modifier: Modifier = Modifier,
    horizontalPadding: Dp = PenguinDSSpacing.lg,
    topPadding: Dp = PenguinDSSpacing.lg,
    bottomPadding: Dp = PenguinDSSpacing.sm,
) {
    Text(
        text = title,
        style = MaterialTheme.typography.labelLarge,
        color = PenguinDSTheme.colors.accent,
        maxLines = 1,
        overflow = TextOverflow.Ellipsis,
        modifier = modifier
            .fillMaxWidth()
            .semantics { heading() }
            .padding(
                start = horizontalPadding,
                end = horizontalPadding,
                top = topPadding,
                bottom = bottomPadding,
            ),
    )
}

/**
 * Recuadro de marca de 40dp para glifos blancos de 24dp en todas las filas.
 */
@Composable
fun PenguinDSIconBox(
    modifier: Modifier = Modifier,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
    containerColor: Color = PenguinDSTheme.colors.iconBox,
    iconTint: Color = PenguinDSTheme.colors.onBrand,
    contentDescription: String? = null,
    containerSize: Dp = PenguinDSDimens.RowIconContainer,
    enabled: Boolean = true,
) {
    val colors = PenguinDSTheme.colors
    Box(
        modifier = modifier
            .size(containerSize)
            .clip(PenguinDSButtonShape)
            .background(if (enabled) containerColor else colors.iconBoxDisabled),
        contentAlignment = Alignment.Center,
    ) {
        if (iconVector != null) {
            Icon(
                imageVector = iconVector,
                contentDescription = contentDescription,
                tint = if (enabled) iconTint else colors.disabledIconTint,
                modifier = Modifier.size(PenguinDSDimens.RowIconSize),
            )
        } else if (iconPainter != null) {
            Icon(
                painter = iconPainter,
                contentDescription = contentDescription,
                tint = if (enabled) iconTint else colors.disabledIconTint,
                modifier = Modifier.size(PenguinDSDimens.RowIconSize),
            )
        }
    }
}

/**
 * Fila estándar unificada PenguinDS:
 * - Ícono de 24dp dentro de contenedor de 40dp
 * - Padding horizontal de 16dp y vertical mínimo de 12dp
 * - Título a 1 línea con ellipsis; subtítulo a máximo 2 líneas con ellipsis
 * - Insignias en FlowRow para envolver sin cortes
 * - Separador con inset alineado al inicio del texto (72dp)
 */
@Composable
fun PenguinDSSwitch(
    checked: Boolean,
    onCheckedChange: ((Boolean) -> Unit)?,
    enabled: Boolean = true,
    modifier: Modifier = Modifier,
) {
    Switch(
        checked = checked,
        onCheckedChange = onCheckedChange,
        enabled = enabled,
        modifier = modifier,
        colors = SwitchDefaults.colors(
            checkedThumbColor = MaterialTheme.colorScheme.onPrimary,
            checkedTrackColor = MaterialTheme.colorScheme.primary,
            checkedBorderColor = MaterialTheme.colorScheme.primary,
            uncheckedThumbColor = PenguinDSTheme.colors.switchThumbOff,
            uncheckedTrackColor = PenguinDSTheme.colors.switchTrackOff,
            uncheckedBorderColor = PenguinDSTheme.colors.switchBorderOff,
            disabledCheckedThumbColor = PenguinDSTheme.colors.switchDisabledThumb,
            disabledCheckedTrackColor = PenguinDSTheme.colors.switchDisabledTrack,
            disabledCheckedBorderColor = PenguinDSTheme.colors.switchDisabledBorder,
            disabledUncheckedThumbColor = PenguinDSTheme.colors.switchDisabledThumb,
            disabledUncheckedTrackColor = PenguinDSTheme.colors.switchDisabledTrack,
            disabledUncheckedBorderColor = PenguinDSTheme.colors.switchDisabledBorder,
        ),
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PenguinDSListRow(
    title: String,
    modifier: Modifier = Modifier,
    rowModifier: Modifier = Modifier,
    subtitle: String? = null,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
    iconContainerColor: Color = PenguinDSTheme.colors.iconBox,
    iconTint: Color = PenguinDSTheme.colors.onBrand,
    leadingContent: (@Composable BoxScope.() -> Unit)? = null,
    badges: (@Composable () -> Unit)? = null,
    footer: (@Composable () -> Unit)? = null,
    trailing: (@Composable () -> Unit)? = null,
    enabled: Boolean = true,
    selected: Boolean = false,
    showDivider: Boolean = true,
    titleMaxLines: Int = 1,
    subtitleMaxLines: Int = 2,
    textOverflow: TextOverflow = TextOverflow.Ellipsis,
    leadingContentSize: Dp = PenguinDSDimens.RowIconContainer,
    iconSpacing: Dp = PenguinDSDimens.RowIconSpacing,
    rowHorizontalPadding: Dp = PenguinDSDimens.RowHorizontalPadding,
    rowMinHeight: Dp = 64.dp,
    rowVerticalPadding: Dp = PenguinDSDimens.RowVerticalPadding,
    onClick: (() -> Unit)? = null,
) {
    val rowBg = if (selected) {
        PenguinDSTheme.colors.tonalContainer.copy(alpha = 0.65f)
    } else {
        Color.Transparent
    }
    val hasLeadingContent = leadingContent != null || iconVector != null || iconPainter != null
    Column(
        modifier = modifier
            .fillMaxWidth()
            .background(rowBg),
    ) {
        Row(
            modifier = rowModifier
                .fillMaxWidth()
                .heightIn(min = rowMinHeight)
                .let { if (onClick != null) it.clickable(enabled = enabled, onClick = onClick) else it }
                .padding(
                    horizontal = rowHorizontalPadding,
                    vertical = rowVerticalPadding,
                ),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            if (leadingContent != null) {
                Box(
                    modifier = Modifier.size(leadingContentSize),
                    contentAlignment = Alignment.Center,
                    content = leadingContent,
                )
            } else if (iconVector != null || iconPainter != null) {
                PenguinDSIconBox(
                    iconVector = iconVector,
                    iconPainter = iconPainter,
                    containerColor = if (selected) PenguinDSTheme.colors.iconBox else iconContainerColor,
                    iconTint = if (selected) PenguinDSTheme.colors.onBrand else iconTint,
                    containerSize = leadingContentSize,
                    enabled = enabled,
                )
            }
            if (hasLeadingContent) {
                Spacer(modifier = Modifier.width(iconSpacing))
            }

            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleMedium.copy(
                        fontWeight = androidx.compose.ui.text.font.FontWeight.SemiBold,
                    ),
                    color = when {
                        !enabled -> PenguinDSTheme.colors.textDisabled
                        selected -> PenguinDSTheme.colors.accent
                        else -> MaterialTheme.colorScheme.onSurface
                    },
                    maxLines = titleMaxLines,
                    overflow = textOverflow,
                )

                if (!subtitle.isNullOrBlank()) {
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                    Text(
                        text = subtitle,
                        style = MaterialTheme.typography.bodyMedium,
                        color = if (enabled) MaterialTheme.colorScheme.onSurfaceVariant else PenguinDSTheme.colors.textDisabled,
                        maxLines = subtitleMaxLines,
                        overflow = textOverflow,
                    )
                }

                if (badges != null) {
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                    ) {
                        badges()
                    }
                }

                if (footer != null) {
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))
                    footer()
                }
            }

            if (trailing != null) {
                Spacer(modifier = Modifier.width(PenguinDSSpacing.md))
                trailing()
            }
        }

        if (showDivider) {
            HorizontalDivider(
                modifier = Modifier.padding(
                    start = if (hasLeadingContent) {
                        rowHorizontalPadding + leadingContentSize + iconSpacing
                    } else {
                        rowHorizontalPadding
                    },
                ),
                thickness = 0.5.dp,
                color = MaterialTheme.colorScheme.outlineVariant,
            )
        }
    }
}

enum class PenguinDSBadgeTone {
    BRAND,
    SOLID_BRAND,
    NEUTRAL,
    SUCCESS,
    WARNING,
    ERROR,
}

/**
 * Insignia compacta de 8dp (para estados de ROM, Recomendado, Experimental, etc.).
 */
@Composable
fun PenguinDSBadge(
    text: String,
    modifier: Modifier = Modifier,
    tone: PenguinDSBadgeTone = PenguinDSBadgeTone.BRAND,
) {
    val extendedColors = PenguinDSTheme.colors
    val (bg, fg) = when (tone) {
        PenguinDSBadgeTone.BRAND -> extendedColors.tonalContainer to extendedColors.onTonalContainer
        PenguinDSBadgeTone.SOLID_BRAND -> extendedColors.iconBox to extendedColors.onBrand
        PenguinDSBadgeTone.NEUTRAL -> MaterialTheme.colorScheme.surfaceVariant to MaterialTheme.colorScheme.onSurfaceVariant
        PenguinDSBadgeTone.SUCCESS -> extendedColors.successContainer to extendedColors.onSuccessContainer
        PenguinDSBadgeTone.WARNING -> extendedColors.warningContainer to extendedColors.onWarningContainer
        PenguinDSBadgeTone.ERROR -> MaterialTheme.colorScheme.errorContainer to MaterialTheme.colorScheme.onErrorContainer
    }

    Surface(
        color = bg,
        shape = PenguinDSChipShape,
        modifier = modifier,
    ) {
        Text(
            text = text,
            style = MaterialTheme.typography.labelMedium,
            color = fg,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = PenguinDSSpacing.sm, vertical = PenguinDSSpacing.xs),
        )
    }
}

/**
 * Chip de selección (8dp, >=48dp táctil) pensado para FlowRow.
 */
@Composable
fun PenguinDSSelectionChip(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
    modifier: Modifier = Modifier,
    enabled: Boolean = true,
) {
    val containerColor = when {
        !enabled -> MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.7f)
        selected -> PenguinDSTheme.colors.accent
        else -> PenguinDSTheme.colors.tonalContainer
    }
    val contentColor = when {
        !enabled -> MaterialTheme.colorScheme.onSurfaceVariant
        selected -> MaterialTheme.colorScheme.onPrimary
        else -> PenguinDSTheme.colors.onTonalContainer
    }
    val borderStroke = when {
        !enabled -> BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
        !selected -> BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
        else -> null
    }

    Surface(
        selected = selected,
        onClick = onClick,
        enabled = enabled,
        shape = PenguinDSChipShape,
        color = containerColor,
        border = borderStroke,
        modifier = modifier.defaultMinSize(minHeight = PenguinDSDimens.MinTouchTarget),
    ) {
        Row(
            modifier = Modifier.padding(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.sm),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
        ) {
            if (selected) {
                Icon(
                    imageVector = Icons.Rounded.Check,
                    contentDescription = null,
                    tint = contentColor,
                    modifier = Modifier.size(16.dp),
                )
            }
            Text(
                text = label,
                style = MaterialTheme.typography.labelLarge,
                color = contentColor,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
            )
        }
    }
}

/**
 * Acordeón plegado por defecto (150–250ms) para opciones avanzadas de Video y Sistema.
 */
@Composable
fun PenguinDSAccordionSection(
    title: String,
    modifier: Modifier = Modifier,
    subtitle: String? = null,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
    initiallyExpanded: Boolean = false,
    content: @Composable ColumnScope.() -> Unit,
) {
    var expanded by rememberSaveable { mutableStateOf(initiallyExpanded) }
    val chevronRotation by animateFloatAsState(
        targetValue = if (expanded) 180f else 0f,
        animationSpec = tween(durationMillis = PenguinDSDimens.MotionDurationMs),
        label = "accordionChevron",
    )
    val stateLabel = if (expanded) {
        stringResource(id = R.string.a11y_expanded)
    } else {
        stringResource(id = R.string.a11y_collapsed)
    }

    PenguinDSCard(modifier = modifier) {
        PenguinDSListRow(
            title = title,
            subtitle = subtitle,
            showDivider = expanded,
            rowModifier = Modifier.semantics { stateDescription = stateLabel },
            onClick = { expanded = !expanded },
            trailing = {
                Icon(
                    imageVector = Icons.Rounded.KeyboardArrowDown,
                    contentDescription = null,
                    tint = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier
                        .size(PenguinDSDimens.RowIconSize)
                        .rotate(chevronRotation),
                )
            },
        )

        AnimatedVisibility(
            visible = expanded,
            enter = expandVertically(tween(PenguinDSDimens.MotionDurationMs)) +
                fadeIn(tween(PenguinDSDimens.MotionDurationMs)),
            exit = shrinkVertically(tween(PenguinDSDimens.MotionDurationMs)) +
                fadeOut(tween(PenguinDSDimens.MotionDurationMs)),
        ) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                content = content,
            )
        }
    }
}

/**
 * Campo de búsqueda simple redondeado (12dp) con ícono y botón X para limpiar.
 */
@Composable
fun PenguinDSSearchField(
    query: String,
    onQueryChange: (String) -> Unit,
    placeholder: String,
    clearContentDescription: String,
    modifier: Modifier = Modifier,
    onSearchAction: () -> Unit = {},
) {
    val extendedColors = PenguinDSTheme.colors
    Surface(
        shape = PenguinDSButtonShape,
        color = PenguinDSTheme.colors.headerSearchScrim,
        modifier = modifier
            .fillMaxWidth()
            .heightIn(min = PenguinDSDimens.MinTouchTarget),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(start = PenguinDSSpacing.md, end = PenguinDSSpacing.xs),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Icon(
                imageVector = Icons.Outlined.Search,
                contentDescription = null,
                tint = extendedColors.onBrand.copy(alpha = 0.92f),
                modifier = Modifier.size(PenguinDSDimens.ButtonIconSize),
            )
            Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
            Box(
                modifier = Modifier
                    .weight(1f)
                    .padding(vertical = PenguinDSSpacing.sm),
                contentAlignment = Alignment.CenterStart,
            ) {
                if (query.isEmpty()) {
                    Text(
                        text = placeholder,
                        style = MaterialTheme.typography.bodyLarge,
                        color = extendedColors.onBrand.copy(alpha = 0.85f),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
                BasicTextField(
                    value = query,
                    onValueChange = onQueryChange,
                    singleLine = true,
                    textStyle = MaterialTheme.typography.bodyLarge.copy(
                        color = extendedColors.onBrand,
                    ),
                    cursorBrush = SolidColor(extendedColors.onBrand),
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                    keyboardActions = KeyboardActions(onSearch = { onSearchAction() }),
                    modifier = Modifier.fillMaxWidth(),
                )
            }
            if (query.isNotEmpty()) {
                IconButton(
                    onClick = { onQueryChange("") },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Close,
                        contentDescription = clearContentDescription,
                        tint = extendedColors.onBrand,
                    )
                }
            }
        }
    }
}

/**
 * Diálogo modal PenguinDS con forma de 24dp y ancho máximo adaptado.
 */
@Composable
fun PenguinDSModalDialog(
    onDismissRequest: () -> Unit,
    modifier: Modifier = Modifier,
    alignment: Alignment = Alignment.Center,
    scrimAlpha: Float = 0.6f,
    surfaceAlpha: Float = 1f,
    overlay: (@Composable BoxWithConstraintsScope.() -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) {
    Dialog(
        onDismissRequest = onDismissRequest,
        properties = DialogProperties(usePlatformDefaultWidth = false),
    ) {
        val dialogWindow = (LocalView.current.parent as? DialogWindowProvider)?.window
        DisposableEffect(dialogWindow) {
            val originalDimAmount = dialogWindow?.attributes?.dimAmount
            onDispose {
                if (originalDimAmount != null) {
                    dialogWindow?.setDimAmount(originalDimAmount)
                }
            }
        }
        SideEffect {
            if (dialogWindow != null) {
                if (dialogWindow.attributes.dimAmount != scrimAlpha) {
                    dialogWindow.setDimAmount(scrimAlpha)
                }
                if ((dialogWindow.attributes.flags and WindowManager.LayoutParams.FLAG_DIM_BEHIND) == 0) {
                    dialogWindow.addFlags(WindowManager.LayoutParams.FLAG_DIM_BEHIND)
                }
            }
        }
        BoxWithConstraints(
            modifier = Modifier
                .fillMaxSize()
                .windowInsetsPadding(WindowInsets.safeDrawing)
                .imePadding(),
            contentAlignment = alignment,
        ) {
            val isCompactWidth = maxWidth < PenguinDSDimens.CompactWidthThreshold
            val outerPadding = if (isCompactWidth) PenguinDSSpacing.md else PenguinDSSpacing.lg
            val innerPadding = if (isCompactWidth) PenguinDSSpacing.lg else PenguinDSSpacing.xl
            val maxDialogHeight = (maxHeight - outerPadding * 2).coerceAtLeast(160.dp)

            Surface(
                shape = PenguinDSDialogShape,
                color = PenguinDSTheme.colors.surfaceElevated.copy(alpha = surfaceAlpha),
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                modifier = modifier
                    .padding(outerPadding)
                    .fillMaxWidth()
                    .widthIn(max = PenguinDSDimens.MaxDialogWidth)
                    .heightIn(max = maxDialogHeight)
                    .border(
                        1.dp,
                        MaterialTheme.colorScheme.outlineVariant.copy(alpha = surfaceAlpha),
                        PenguinDSDialogShape,
                    ),
            ) {
                Column(
                    modifier = Modifier.padding(innerPadding),
                    content = content,
                )
            }
            overlay?.invoke(this)
        }
    }
}

/**
 * Diálogo de acciones compartido por los menús de pausa y editor.
 */
@Composable
fun PenguinDSActionDialog(
    title: String,
    subtitle: String? = null,
    onDismissRequest: () -> Unit,
    modifier: Modifier = Modifier,
    alignment: Alignment = Alignment.Center,
    scrimAlpha: Float = 0.6f,
    surfaceAlpha: Float = 1f,
    headerAlpha: Float = 1f,
    actionsContainerAlpha: Float = 1f,
    footerAlpha: Float = 1f,
    actions: @Composable ColumnScope.() -> Unit,
    footer: @Composable RowScope.() -> Unit,
) {
    PenguinDSModalDialog(
        onDismissRequest = onDismissRequest,
        alignment = alignment,
        scrimAlpha = scrimAlpha,
        surfaceAlpha = surfaceAlpha,
    ) {
        Column(
            modifier = modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
        ) {
            Column(
                modifier = if (headerAlpha < 0.999f) Modifier.graphicsLayer { alpha = headerAlpha } else Modifier,
            ) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleLarge,
                    fontWeight = androidx.compose.ui.text.font.FontWeight.Bold,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                if (!subtitle.isNullOrBlank()) {
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                    Text(
                        text = subtitle,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .let { if (actionsContainerAlpha < 0.999f) it.graphicsLayer { alpha = actionsContainerAlpha } else it }
                    .verticalScroll(rememberScrollState()),
                content = actions,
            )
            Row(
                modifier = Modifier
                    .fillMaxWidth()
                    .let { if (footerAlpha < 0.999f) it.graphicsLayer { alpha = footerAlpha } else it },
                horizontalArrangement = Arrangement.End,
                content = footer,
            )
        }
    }
}

/**
 * Diálogo modal de confirmación para decisiones importantes o destructivas:
 * - Ícono en círculo tonal rojo
 * - Pregunta como título
 * - Una frase con la consecuencia
 * - Botones Cancelar + acción destructiva en rojo (nunca Sí/No)
 */
/**
 * Fila adaptativa de botones para diálogos: usa 2 columnas en pantallas normales y apila
 * verticalmente a ancho completo cuando el ancho es compacto, la fuente del sistema es grande
 * o las etiquetas son largas, evitando que "Aceptar" / "Cancelar" se corten o rompan en otros teléfonos.
 */
@Composable
fun PenguinDSDialogButtonRow(
    cancelLabel: String,
    confirmLabel: String,
    onCancel: () -> Unit,
    onConfirm: () -> Unit,
    modifier: Modifier = Modifier,
    cancelEnabled: Boolean = true,
    confirmEnabled: Boolean = true,
    destructive: Boolean = false,
    cancelModifier: Modifier = Modifier,
    confirmModifier: Modifier = Modifier,
) {
    val fontScale = androidx.compose.ui.platform.LocalDensity.current.fontScale
    BoxWithConstraints(modifier = modifier.fillMaxWidth()) {
        val longestChars = maxOf(cancelLabel.length, confirmLabel.length)
        val stackVertically = maxWidth < 260.dp || fontScale >= 1.25f || (maxWidth < 320.dp && longestChars > 11)
        if (stackVertically) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                if (destructive) {
                    PenguinDSDestructiveButton(
                        text = confirmLabel,
                        onClick = onConfirm,
                        enabled = confirmEnabled,
                        modifier = confirmModifier.fillMaxWidth(),
                    )
                } else {
                    PenguinDSPrimaryButton(
                        text = confirmLabel,
                        onClick = onConfirm,
                        enabled = confirmEnabled,
                        modifier = confirmModifier.fillMaxWidth(),
                    )
                }
                PenguinDSSecondaryButton(
                    text = cancelLabel,
                    onClick = onCancel,
                    enabled = cancelEnabled,
                    outlined = true,
                    modifier = cancelModifier.fillMaxWidth(),
                )
            }
        } else {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSSecondaryButton(
                    text = cancelLabel,
                    onClick = onCancel,
                    enabled = cancelEnabled,
                    outlined = true,
                    modifier = cancelModifier.weight(1f),
                )
                if (destructive) {
                    PenguinDSDestructiveButton(
                        text = confirmLabel,
                        onClick = onConfirm,
                        enabled = confirmEnabled,
                        modifier = confirmModifier.weight(1f),
                    )
                } else {
                    PenguinDSPrimaryButton(
                        text = confirmLabel,
                        onClick = onConfirm,
                        enabled = confirmEnabled,
                        modifier = confirmModifier.weight(1f),
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PenguinDSDestructiveConfirmDialog(
    title: String,
    message: String,
    confirmLabel: String,
    cancelLabel: String,
    onConfirm: () -> Unit,
    onDismiss: () -> Unit,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
) {
    val resolvedPainter = if (iconVector == null && iconPainter == null) {
        painterResource(id = R.drawable.ic_delete)
    } else {
        iconPainter
    }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
                horizontalAlignment = Alignment.CenterHorizontally,
            ) {
                Box(
                    modifier = Modifier
                        .size(PenguinDSDimens.DialogDestructiveIconContainer)
                        .clip(CircleShape)
                        .background(PenguinDSTheme.colors.iconBoxDestructive),
                    contentAlignment = Alignment.Center,
                ) {
                    if (iconVector != null) {
                        Icon(
                            imageVector = iconVector,
                            contentDescription = null,
                            tint = PenguinDSTheme.colors.onBrand,
                            modifier = Modifier.size(PenguinDSDimens.DialogDestructiveIconSize),
                        )
                    } else if (resolvedPainter != null) {
                        Icon(
                            painter = resolvedPainter,
                            contentDescription = null,
                            tint = PenguinDSTheme.colors.onBrand,
                            modifier = Modifier.size(PenguinDSDimens.DialogDestructiveIconSize),
                        )
                    }
                }

                Spacer(modifier = Modifier.height(PenguinDSSpacing.lg))

                Text(
                    text = title,
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface,
                    textAlign = TextAlign.Center,
                )

                Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))

                Text(
                    text = message,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textAlign = TextAlign.Center,
                )
            }

            Spacer(modifier = Modifier.height(PenguinDSSpacing.xl))

            PenguinDSDialogButtonRow(
                cancelLabel = cancelLabel,
                confirmLabel = confirmLabel,
                onCancel = onDismiss,
                onConfirm = onConfirm,
                destructive = true,
            )
        }
    }
}

/**
 * Estado vacío o de error con ícono tonal, explicación y acción principal (p. ej. Reintentar).
 */
@Composable
fun PenguinDSEmptyState(
    title: String,
    message: String,
    modifier: Modifier = Modifier,
    iconVector: ImageVector? = null,
    iconPainter: Painter? = null,
    tintIconPainter: Boolean = true,
    iconContainerSize: Dp = PenguinDSDimens.EmptyStateIconContainer,
    iconSize: Dp = PenguinDSDimens.EmptyStateIconSize,
    isError: Boolean = false,
    actionLabel: String? = null,
    onAction: (() -> Unit)? = null,
) {
    val extendedColors = PenguinDSTheme.colors
    val circleBg = if (isError) MaterialTheme.colorScheme.errorContainer else extendedColors.tonalContainer
    val circleFg = if (isError) MaterialTheme.colorScheme.onErrorContainer else extendedColors.onTonalContainer

    PenguinDSMaxWidthContainer(modifier = modifier) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = PenguinDSSpacing.xl, vertical = PenguinDSSpacing.xl),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.Center,
        ) {
            Box(
                modifier = Modifier
                    .size(iconContainerSize)
                    .clip(CircleShape)
                    .background(circleBg),
                contentAlignment = Alignment.Center,
            ) {
                if (iconVector != null) {
                    Icon(
                        imageVector = iconVector,
                        contentDescription = null,
                        tint = circleFg,
                        modifier = Modifier.size(iconSize),
                    )
                } else if (iconPainter != null) {
                    Icon(
                        painter = iconPainter,
                        contentDescription = null,
                        tint = if (tintIconPainter) circleFg else Color.Unspecified,
                        modifier = Modifier.size(iconSize),
                    )
                }
            }

            Spacer(modifier = Modifier.height(PenguinDSSpacing.lg))

            Text(
                text = title,
                style = MaterialTheme.typography.titleMedium,
                color = MaterialTheme.colorScheme.onBackground,
                textAlign = TextAlign.Center,
            )

            Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))

            Text(
                text = message,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center,
            )

            if (actionLabel != null && onAction != null) {
                Spacer(modifier = Modifier.height(PenguinDSSpacing.xl))
                PenguinDSPrimaryButton(
                    text = actionLabel,
                    onClick = onAction,
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@PreviewLightDark
@Composable
private fun PenguinDSComponentsPreview() {
    PenguinDSTheme {
        Column(
            modifier = Modifier
                .background(MaterialTheme.colorScheme.background)
                .padding(PenguinDSSpacing.lg),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
        ) {
            PenguinDSTopBar(
                title = "PenguinDS",
                navigationIcon = {
                    IconButton(onClick = {}) {
                        Icon(
                            imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                            contentDescription = "Volver",
                        )
                    }
                },
            )

            PenguinDSCard {
                PenguinDSListRow(
                    title = "Video",
                    subtitle = "Perfiles rápidos, renderizado, filtro y FPS",
                    iconPainter = painterResource(id = R.drawable.ic_warning),
                    badges = {
                        PenguinDSBadge(text = "Recomendado", tone = PenguinDSBadgeTone.SUCCESS)
                        PenguinDSBadge(text = "Experimental", tone = PenguinDSBadgeTone.WARNING)
                    },
                    showDivider = false,
                    onClick = {},
                )
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSSelectionChip(label = "Equilibrado", selected = true, onClick = {})
                PenguinDSSelectionChip(label = "Calidad", selected = false, onClick = {})
                PenguinDSSelectionChip(label = "No disponible", selected = false, enabled = false, onClick = {})
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSPrimaryButton(text = "Guardar", onClick = {})
                PenguinDSSecondaryButton(text = "Cancelar", onClick = {})
                PenguinDSDestructiveButton(text = "Eliminar estado", onClick = {})
            }
        }
    }
}

@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun PenguinDSDestructiveDialogPreview() {
    PenguinDSTheme {
        PenguinDSDestructiveConfirmDialog(
            title = "¿Eliminar este estado?",
            message = "Se borrará la partida guardada en esta ranura. Esta acción no se puede deshacer.",
            confirmLabel = "Eliminar",
            cancelLabel = "Cancelar",
            onConfirm = {},
            onDismiss = {},
        )
    }
}
