/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 * Anotaciones multi-configuración para auditoría responsive y visual en Android Studio.
 */
package com.penguinds.emu.ui.theme

import androidx.compose.ui.tooling.preview.Preview

@Preview(name = "320dp Compacto", widthDp = 320, heightDp = 640)
@Preview(name = "360dp Estándar", widthDp = 360, heightDp = 780)
@Preview(name = "411dp Grande", widthDp = 411, heightDp = 891)
@Preview(name = "600dp Tablet / Plegable", widthDp = 600, heightDp = 900)
@Preview(name = "840dp Expandido Horizontal", widthDp = 840, heightDp = 540)
@Preview(name = "Horizontal 360dp", widthDp = 720, heightDp = 360)
@Preview(name = "Fuente 1.3x (360dp)", widthDp = 360, heightDp = 780, fontScale = 1.3f)
@Preview(name = "Fuente 2.0x (360dp)", widthDp = 360, heightDp = 780, fontScale = 2.0f)
@Preview(name = "Máximo zoom (320dp · 2.0x)", widthDp = 320, heightDp = 640, fontScale = 2.0f)
annotation class PenguinDSResponsivePreviews
