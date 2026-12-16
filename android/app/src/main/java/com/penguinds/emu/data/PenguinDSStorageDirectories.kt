package com.penguinds.emu.data

import android.content.Context
import android.net.Uri
import android.util.Log
import java.io.File
import java.io.IOException

class PenguinDSStorageDirectories(context: Context) {
    private val appContext = context.applicationContext
    private val storageRoot = File(
        appContext.getExternalFilesDir(null) ?: appContext.filesDir,
        "PenguinDS",
    )

    val romsDirectory = File(storageRoot, "ROMs")
    val savesDirectory = File(storageRoot, "saves")
    val statesDirectory = File(storageRoot, "states")
    val biosFirmwareDirectory = File(storageRoot, "BIOS-Firmware")
    private val legacyBiosDirectory = File(appContext.filesDir, "PenguinDS/BIOS")
    private val migrationPreferences = appContext.getSharedPreferences(
        "penguinds_storage_migrations",
        Context.MODE_PRIVATE,
    )

    fun ensureCreated() {
        listOf(romsDirectory, savesDirectory, statesDirectory, biosFirmwareDirectory).forEach { dir ->
            if (!dir.exists() && !dir.mkdirs() && !dir.isDirectory) {
                throw IOException("Unable to create PenguinDS directory: ${dir.absolutePath}")
            }
            if (!dir.isDirectory) {
                throw IOException("PenguinDS storage path is not a directory: ${dir.absolutePath}")
            }
        }
        migrateLegacyBiosFiles()
    }

    fun defaultRomsUri(): String = Uri.fromFile(romsDirectory).toString()

    private fun migrateLegacyBiosFiles() {
        val migrationKey = "bios_files_to_external_storage_v1"
        if (migrationPreferences.getBoolean(migrationKey, false)) return
        if (!legacyBiosDirectory.exists()) {
            migrationPreferences.edit().putBoolean(migrationKey, true).apply()
            return
        }

        val files = legacyBiosDirectory.listFiles()
        if (files == null) {
            Log.w(TAG, "Unable to list legacy BIOS directory: ${legacyBiosDirectory.absolutePath}")
            return
        }

        var complete = true
        files.filter(File::isFile).forEach { source ->
            val destination = File(biosFirmwareDirectory, source.name)
            if (!destination.exists()) {
                try {
                    source.copyTo(destination)
                } catch (error: IOException) {
                    complete = false
                    Log.w(TAG, "Unable to migrate BIOS file: ${source.absolutePath}", error)
                }
            }
        }
        if (complete) migrationPreferences.edit().putBoolean(migrationKey, true).apply()
    }

    private companion object {
        const val TAG = "PenguinDSStorage"
    }
}
