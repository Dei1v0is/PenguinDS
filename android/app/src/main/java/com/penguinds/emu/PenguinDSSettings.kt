/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 * Creado por PenguinDS (2026-12-12).
 */
package com.penguinds.emu

import android.content.Context
import java.io.File

/**
 * Ajustes persistentes de PenguinDS con migracion automatica de configuraciones previas.
 */
object PenguinDSSettings {
    const val DEFAULT_USERNAME = "PenguinDS"
    const val MAX_USERNAME_LEN = 10

    private const val PREFS_NAME = "penguinds_prefs"
    private const val LEGACY_PREFS_NAME = "melonds_prefs"
    private const val KEY_USERNAME = "firmware_username"
    private const val LEGACY_KEY_USERNAME = "Instance0.Firmware.Username"

    fun loadAndMigrate(context: Context): String {
        migrateLegacyConfigFiles(context.filesDir)

        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        var username = prefs.getString(KEY_USERNAME, null)

        if (username == null) {
            // Revisa claves de firmware y configuraciones heredadas compatibles.
            val legacyPrefs = context.getSharedPreferences(LEGACY_PREFS_NAME, Context.MODE_PRIVATE)
            username = prefs.getString(LEGACY_KEY_USERNAME, null)
                ?: legacyPrefs.getString(LEGACY_KEY_USERNAME, null)
                ?: legacyPrefs.getString(KEY_USERNAME, null)
                ?: readUsernameFromToml(File(context.filesDir, "PenguinDS/penguinds.toml"))
        }

        val migrated = normalizeOrMigrateUsername(username)
        if (prefs.getString(KEY_USERNAME, null) != migrated) {
            prefs.edit().putString(KEY_USERNAME, migrated).apply()
        }
        return migrated
    }

    fun getFirmwareUsername(context: Context): String {
        val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
        return normalizeOrMigrateUsername(prefs.getString(KEY_USERNAME, null))
    }

    fun setFirmwareUsername(context: Context, rawUsername: String): String {
        val clean = normalizeOrMigrateUsername(rawUsername)
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit()
            .putString(KEY_USERNAME, clean)
            .apply()
        return clean
    }

    private fun normalizeOrMigrateUsername(raw: String?): String {
        val trimmed = raw?.trim().orEmpty()
        if (trimmed.isEmpty() || trimmed == "melonDS") {
            return DEFAULT_USERNAME
        }
        return trimmed.take(MAX_USERNAME_LEN)
    }

    private fun migrateLegacyConfigFiles(filesDir: File) {
        val targetDir = File(filesDir, "PenguinDS").apply { mkdirs() }
        val targetToml = File(targetDir, "penguinds.toml")
        if (targetToml.exists()) return

        for (legacyName in listOf("melonDS.toml", "melonds.toml", "melonDS.ini")) {
            val legacyFile = File(filesDir, legacyName)
            if (legacyFile.exists()) {
                runCatching {
                    val content = legacyFile.readText()
                    val updated = content.replace("Username = \"melonDS\"", "Username = \"$DEFAULT_USERNAME\"")
                    targetToml.writeText(updated)
                }
                break
            }
        }
    }

    private fun readUsernameFromToml(tomlFile: File): String? {
        if (!tomlFile.exists()) return null
        return runCatching {
            val regex = Regex("""^\s*Username\s*=\s*"([^"]*)"""", RegexOption.MULTILINE)
            regex.find(tomlFile.readText())?.groupValues?.getOrNull(1)
        }.getOrNull()
    }
}
