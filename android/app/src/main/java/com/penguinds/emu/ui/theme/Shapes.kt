/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 * Sistema de diseño PenguinDS: formas, espaciado en cuadrícula 4/8dp y dimensiones base.
 */
package com.penguinds.emu.ui.theme

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Shapes
import androidx.compose.ui.unit.dp

val PenguinDSChipShape = RoundedCornerShape(8.dp)
val PenguinDSButtonShape = RoundedCornerShape(12.dp)
val PenguinDSCardShape = RoundedCornerShape(16.dp)
val PenguinDSDialogShape = RoundedCornerShape(28.dp)

val PenguinDSShapes = Shapes(
    extraSmall = RoundedCornerShape(4.dp),
    small = PenguinDSChipShape,
    medium = PenguinDSButtonShape,
    large = PenguinDSCardShape,
    extraLarge = PenguinDSDialogShape,
)

object PenguinDSSpacing {
    val xs = 4.dp
    val sm = 8.dp
    val md = 12.dp
    val lg = 16.dp
    val xl = 24.dp
    val xxl = 32.dp
}

object PenguinDSDimens {
    val MinTouchTarget = 48.dp
    val RowIconContainer = 40.dp
    val RowIconSize = 24.dp
    val ButtonIconSize = 20.dp
    val RowHorizontalPadding = 16.dp
    val RowVerticalPadding = 12.dp
    val RowIconSpacing = 16.dp
    val RowDividerInset = 72.dp // 16dp padding + 40dp icon box + 16dp spacing
    val MaxContentWidth = 640.dp
    val MaxDialogWidth = 480.dp
    val MaxGridWidth = 960.dp
    val RomGridMinCellWidth = 260.dp
    val ExpandedMinWidth = 600.dp
    val CompactWidthThreshold = 360.dp
    val TwoPaneSidebarWidth = 280.dp
    val TopBarContentHeight = 64.dp
    val EmptyStateIconContainer = 72.dp
    val EmptyStateIconSize = 32.dp
    val DialogDestructiveIconContainer = 56.dp
    val DialogDestructiveIconSize = 24.dp
    val MotionDurationMs = 200
}
