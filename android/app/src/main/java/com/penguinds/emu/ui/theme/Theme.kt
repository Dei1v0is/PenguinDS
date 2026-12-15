/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 * Sistema de diseño de PenguinDS sobre Material 3 y tokens de marca.
 */
package com.penguinds.emu.ui.theme

import android.app.Activity
import android.graphics.Color as AndroidColor
import android.os.Build
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.ReadOnlyComposable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.colorResource
import androidx.core.view.WindowCompat
import com.penguinds.emu.R
import com.penguinds.emu.data.ThemeMode

@Immutable
data class PenguinDSExtendedColors(
    val isDark: Boolean,
    val tonalContainer: Color,
    val onTonalContainer: Color,
    val accent: Color,
    val success: Color,
    val onSuccess: Color,
    val successContainer: Color,
    val onSuccessContainer: Color,
    val warning: Color,
    val onWarning: Color,
    val warningContainer: Color,
    val onWarningContainer: Color,
    val brandBlue: Color,
    val onBrand: Color,
    val statusBar: Color,
    val surfaceElevated: Color,
    val surfaceHighest: Color,
    val text: Color,
    val textSecondary: Color,
    val textDisabled: Color,
    val divider: Color,
    val outline: Color,
    val iconBox: Color,
    val iconBoxDisabled: Color,
    val iconBoxDestructive: Color,
    val disabledIconTint: Color,
    val chipText: Color,
    val switchThumbOff: Color,
    val switchTrackOff: Color,
    val switchBorderOff: Color,
    val switchDisabledTrack: Color,
    val switchDisabledBorder: Color,
    val switchDisabledThumb: Color,
    val gameIconSurface: Color,
    val gameIconBorder: Color,
    val editorBackground: Color,
    val editorToolbar: Color,
    val editorTopScreen: Color,
    val editorTouchScreen: Color,
    val editorTopStroke: Color,
    val editorTouchStroke: Color,
    val headerSearchScrim: Color,
)

private val LocalPenguinDSColors = staticCompositionLocalOf<PenguinDSExtendedColors> {
    error("PenguinDSTheme is missing")
}

object PenguinDSTheme {
    val colors: PenguinDSExtendedColors
        @Composable
        @ReadOnlyComposable
        get() = LocalPenguinDSColors.current
}

/**
 * Tema Material 3 de PenguinDS. Sin colores dinámicos para preservar los colores de marca.
 */
@Composable
fun PenguinDSTheme(
    themeMode: ThemeMode = ThemeMode.SYSTEM,
    content: @Composable () -> Unit,
) {
    val darkTheme = when (themeMode) {
        ThemeMode.SYSTEM -> isSystemInDarkTheme()
        ThemeMode.LIGHT -> false
        ThemeMode.DARK -> true
    }
    val white = themeColor(darkTheme, R.color.penguinds_light_white, R.color.penguinds_dark_white)
    val brand = themeColor(darkTheme, R.color.penguinds_light_brand, R.color.penguinds_dark_brand)
    val statusBar = themeColor(darkTheme, R.color.penguinds_light_status_bar, R.color.penguinds_dark_status_bar)
    val primary = themeColor(darkTheme, R.color.penguinds_light_primary, R.color.penguinds_dark_primary)
    val background = themeColor(darkTheme, R.color.penguinds_light_background, R.color.penguinds_dark_background)
    val surface = themeColor(darkTheme, R.color.penguinds_light_surface, R.color.penguinds_dark_surface)
    val elevated = themeColor(darkTheme, R.color.penguinds_light_surface_elevated, R.color.penguinds_dark_surface_elevated)
    val highest = themeColor(darkTheme, R.color.penguinds_light_surface_highest, R.color.penguinds_dark_surface_highest)
    val tonal = themeColor(darkTheme, R.color.penguinds_light_tonal_container, R.color.penguinds_dark_tonal_container)
    val onTonal = themeColor(darkTheme, R.color.penguinds_light_on_tonal_container, R.color.penguinds_dark_on_tonal_container)
    val text = themeColor(darkTheme, R.color.penguinds_light_text, R.color.penguinds_dark_text)
    val textSecondary = themeColor(darkTheme, R.color.penguinds_light_text_secondary, R.color.penguinds_dark_text_secondary)
    val textDisabled = themeColor(darkTheme, R.color.penguinds_light_text_disabled, R.color.penguinds_dark_text_disabled)
    val divider = themeColor(darkTheme, R.color.penguinds_light_divider, R.color.penguinds_dark_divider)
    val outline = themeColor(darkTheme, R.color.penguinds_light_outline, R.color.penguinds_dark_outline)
    val error = themeColor(darkTheme, R.color.penguinds_light_error, R.color.penguinds_dark_error)
    val onError = themeColor(darkTheme, R.color.penguinds_light_on_error, R.color.penguinds_dark_on_error)
    val errorContainer = themeColor(darkTheme, R.color.penguinds_light_error_container, R.color.penguinds_dark_error_container)
    val onErrorContainer = themeColor(darkTheme, R.color.penguinds_light_on_error_container, R.color.penguinds_dark_on_error_container)
    val success = themeColor(darkTheme, R.color.penguinds_light_success, R.color.penguinds_dark_success)
    val successContainer = themeColor(darkTheme, R.color.penguinds_light_success_container, R.color.penguinds_dark_success_container)
    val onSuccessContainer = themeColor(darkTheme, R.color.penguinds_light_on_success_container, R.color.penguinds_dark_on_success_container)
    val warning = themeColor(darkTheme, R.color.penguinds_light_warning, R.color.penguinds_dark_warning)
    val warningContainer = themeColor(darkTheme, R.color.penguinds_light_warning_container, R.color.penguinds_dark_warning_container)
    val onWarningContainer = themeColor(darkTheme, R.color.penguinds_light_on_warning_container, R.color.penguinds_dark_on_warning_container)
    val iconBox = themeColor(darkTheme, R.color.penguinds_light_icon_box, R.color.penguinds_dark_icon_box)
    val iconBoxDisabled = themeColor(darkTheme, R.color.penguinds_light_icon_box_disabled, R.color.penguinds_dark_icon_box_disabled)
    val iconBoxDestructive = themeColor(darkTheme, R.color.penguinds_light_icon_box_destructive, R.color.penguinds_dark_icon_box_destructive)
    val accent = themeColor(darkTheme, R.color.penguinds_light_accent, R.color.penguinds_dark_accent)
    val chipText = themeColor(darkTheme, R.color.penguinds_light_chip_text, R.color.penguinds_dark_chip_text)
    val switchTrackOff = themeColor(darkTheme, R.color.penguinds_light_switch_track_off, R.color.penguinds_dark_switch_track_off)
    val switchBorderOff = themeColor(darkTheme, R.color.penguinds_light_switch_border_off, R.color.penguinds_dark_switch_border_off)
    val switchThumbOff = themeColor(darkTheme, R.color.penguinds_light_switch_thumb_off, R.color.penguinds_dark_switch_thumb_off)
    val switchDisabledTrack = themeColor(darkTheme, R.color.penguinds_light_switch_disabled_track, R.color.penguinds_dark_switch_disabled_track)
    val switchDisabledBorder = themeColor(darkTheme, R.color.penguinds_light_switch_disabled_border, R.color.penguinds_dark_switch_disabled_border)
    val switchDisabledThumb = themeColor(darkTheme, R.color.penguinds_light_switch_disabled_thumb, R.color.penguinds_dark_switch_disabled_thumb)
    val gameIconSurface = themeColor(darkTheme, R.color.penguinds_light_game_icon_surface, R.color.penguinds_dark_game_icon_surface)
    val gameIconBorder = themeColor(darkTheme, R.color.penguinds_light_game_icon_border, R.color.penguinds_dark_game_icon_border)
    val editorBackground = themeColor(darkTheme, R.color.penguinds_light_editor_background, R.color.penguinds_dark_editor_background)
    val editorToolbar = themeColor(darkTheme, R.color.penguinds_light_editor_toolbar, R.color.penguinds_dark_editor_toolbar)
    val editorTopScreen = themeColor(darkTheme, R.color.penguinds_light_editor_top_screen, R.color.penguinds_dark_editor_top_screen)
    val editorTouchScreen = themeColor(darkTheme, R.color.penguinds_light_editor_touch_screen, R.color.penguinds_dark_editor_touch_screen)
    val editorTopStroke = themeColor(darkTheme, R.color.penguinds_light_editor_top_stroke, R.color.penguinds_dark_editor_top_stroke)
    val editorTouchStroke = themeColor(darkTheme, R.color.penguinds_light_editor_touch_stroke, R.color.penguinds_dark_editor_touch_stroke)
    val headerSearchScrim = themeColor(darkTheme, R.color.penguinds_light_header_search_scrim, R.color.penguinds_dark_header_search_scrim)

    val colorScheme = if (darkTheme) {
        darkColorScheme(
            primary = primary,
            onPrimary = background,
            primaryContainer = tonal,
            onPrimaryContainer = onTonal,
            secondary = primary,
            onSecondary = background,
            secondaryContainer = tonal,
            onSecondaryContainer = onTonal,
            tertiary = accent,
            onTertiary = background,
            background = background,
            onBackground = text,
            surface = surface,
            onSurface = text,
            surfaceVariant = tonal,
            onSurfaceVariant = textSecondary,
            surfaceContainerLowest = background,
            surfaceContainerLow = background,
            surfaceContainer = surface,
            surfaceContainerHigh = elevated,
            surfaceContainerHighest = highest,
            outline = outline,
            outlineVariant = divider,
            error = error,
            onError = onError,
            errorContainer = errorContainer,
            onErrorContainer = onErrorContainer,
        )
    } else {
        lightColorScheme(
            primary = primary,
            onPrimary = white,
            primaryContainer = tonal,
            onPrimaryContainer = onTonal,
            secondary = primary,
            onSecondary = white,
            secondaryContainer = tonal,
            onSecondaryContainer = onTonal,
            tertiary = brand,
            onTertiary = text,
            background = background,
            onBackground = text,
            surface = surface,
            onSurface = text,
            surfaceVariant = tonal,
            onSurfaceVariant = textSecondary,
            surfaceContainerLowest = surface,
            surfaceContainerLow = background,
            surfaceContainer = surface,
            surfaceContainerHigh = tonal,
            surfaceContainerHighest = highest,
            outline = outline,
            outlineVariant = divider,
            error = error,
            onError = onError,
            errorContainer = errorContainer,
            onErrorContainer = onErrorContainer,
        )
    }
    val extendedColors = PenguinDSExtendedColors(
        isDark = darkTheme,
        tonalContainer = tonal,
        onTonalContainer = onTonal,
        accent = accent,
        success = success,
        onSuccess = white,
        successContainer = successContainer,
        onSuccessContainer = onSuccessContainer,
        warning = warning,
        onWarning = text,
        warningContainer = warningContainer,
        onWarningContainer = onWarningContainer,
        brandBlue = brand,
        onBrand = white,
        statusBar = statusBar,
        surfaceElevated = elevated,
        surfaceHighest = highest,
        text = text,
        textSecondary = textSecondary,
        textDisabled = textDisabled,
        divider = divider,
        outline = outline,
        iconBox = iconBox,
        iconBoxDisabled = iconBoxDisabled,
        iconBoxDestructive = iconBoxDestructive,
        disabledIconTint = white.copy(alpha = 0.6f),
        chipText = chipText,
        switchThumbOff = switchThumbOff,
        switchTrackOff = switchTrackOff,
        switchBorderOff = switchBorderOff,
        switchDisabledTrack = switchDisabledTrack,
        switchDisabledBorder = switchDisabledBorder,
        switchDisabledThumb = switchDisabledThumb,
        gameIconSurface = gameIconSurface,
        gameIconBorder = gameIconBorder,
        editorBackground = editorBackground,
        editorToolbar = editorToolbar,
        editorTopScreen = editorTopScreen,
        editorTouchScreen = editorTouchScreen,
        editorTopStroke = editorTopStroke,
        editorTouchStroke = editorTouchStroke,
        headerSearchScrim = headerSearchScrim,
    )

    val view = LocalView.current
    if (!view.isInEditMode) {
        DisposableEffect(view, darkTheme) {
            val window = (view.context as? Activity)?.window
            if (window != null) {
                window.statusBarColor = AndroidColor.TRANSPARENT
                window.navigationBarColor = AndroidColor.TRANSPARENT
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    window.isNavigationBarContrastEnforced = false
                }
                WindowCompat.getInsetsController(window, view).apply {
                    isAppearanceLightStatusBars = false
                    isAppearanceLightNavigationBars = !darkTheme
                }
            }
            onDispose {}
        }
    }

    CompositionLocalProvider(LocalPenguinDSColors provides extendedColors) {
        MaterialTheme(
            colorScheme = colorScheme,
            typography = PenguinDSTypography,
            shapes = PenguinDSShapes,
            content = content,
        )
    }
}

@Composable
private fun themeColor(darkTheme: Boolean, lightRes: Int, darkRes: Int): Color =
    colorResource(if (darkTheme) darkRes else lightRes)
