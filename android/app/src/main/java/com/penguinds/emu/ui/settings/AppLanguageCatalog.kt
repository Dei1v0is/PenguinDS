package com.penguinds.emu.ui.settings

internal data class AppLanguageOption(
    val localeTag: String,
    val nativeName: String,
)

internal object AppLanguageCatalog {
    val options = listOf(
        AppLanguageOption("es", "Español"),
        AppLanguageOption("en", "English"),
    )
}
