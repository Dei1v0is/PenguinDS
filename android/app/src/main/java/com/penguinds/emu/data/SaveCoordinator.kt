package com.penguinds.emu.data

import android.content.Context
import androidx.core.net.toUri
import androidx.documentfile.provider.DocumentFile
import java.io.File

/**
 * Coordina la ubicación de guardado (.sav) entre el archivo local rápido que usa C++
 * y la carpeta configurada por el usuario (app local, carpeta SAF personalizada o carpeta de la ROM).
 */
class SaveCoordinator(context: Context) {

    private val appContext = context.applicationContext
    private val penguinDsDataDir = File(appContext.filesDir, "PenguinDS").apply { mkdirs() }
    private val stagingDir = File(penguinDsDataDir, "active_saves").apply { mkdirs() }
    private val defaultSaveDir = (appContext.getExternalFilesDir("PenguinDS/saves")
        ?: File(penguinDsDataDir, "saves")).apply { mkdirs() }
    private val defaultStatesDir = (appContext.getExternalFilesDir("PenguinDS/states")
        ?: File(penguinDsDataDir, "states")).apply { mkdirs() }

    data class ActiveSaveBinding(
        val localPath: String,
        val romFileName: String,
        val targetTreeUri: String?,
    )

    fun prepareSaveBinding(
        romFileName: String,
        config: PenguinDSConfig,
        romUriString: String? = null,
    ): ActiveSaveBinding {
        val baseName = romFileName.substringBeforeLast('.')
        val saveFileName = "$baseName.sav"

        if (config.useRomFolderForSaves && !romUriString.isNullOrBlank()) {
            val romUri = romUriString.toUri()
            if (romUri.scheme == "file") {
                val romFile = romUri.path?.let(::File)
                    ?: throw IllegalArgumentException("Invalid local ROM file URI")
                val romDirectory = if (romFile.isDirectory) romFile else romFile.parentFile
                    ?: throw IllegalArgumentException("Local ROM has no parent directory")
                val saveFile = File(romDirectory, saveFileName)
                return ActiveSaveBinding(
                    localPath = saveFile.absolutePath,
                    romFileName = romFileName,
                    targetTreeUri = null,
                )
            }
        }

        val targetTreeUri = if (config.useRomFolderForSaves) {
            config.romDirectoryUri
        } else {
            config.saveDirectoryUri
        }

        if (targetTreeUri.isNullOrBlank()) {
            val directFile = File(defaultSaveDir, saveFileName)
            return ActiveSaveBinding(
                localPath = directFile.absolutePath,
                romFileName = romFileName,
                targetTreeUri = null,
            )
        }

        val stagedFile = File(stagingDir, saveFileName)
        // Importar .sav existente desde SAF antes de iniciar la ROM
        runCatching {
            val tree = DocumentFile.fromTreeUri(appContext, targetTreeUri.toUri())
            val existing = tree?.findFile(saveFileName)
            if (existing != null && existing.exists()) {
                appContext.contentResolver.openInputStream(existing.uri)?.use { input ->
                    stagedFile.outputStream().use { output ->
                        input.copyTo(output)
                    }
                }
            }
        }

        return ActiveSaveBinding(
            localPath = stagedFile.absolutePath,
            romFileName = romFileName,
            targetTreeUri = targetTreeUri,
        )
    }

    fun syncBackToSaf(binding: ActiveSaveBinding?) {
        if (binding == null) return
        val treeUri = binding.targetTreeUri ?: return
        val localFile = File(binding.localPath)
        if (!localFile.exists() || localFile.length() <= 0L) return

        val saveFileName = binding.romFileName.substringBeforeLast('.') + ".sav"
        runCatching {
            val tree = DocumentFile.fromTreeUri(appContext, treeUri.toUri()) ?: return
            val existing = tree.findFile(saveFileName)
            val targetDoc = existing ?: tree.createFile("application/octet-stream", saveFileName) ?: return
            appContext.contentResolver.openOutputStream(targetDoc.uri, "wt")?.use { output ->
                localFile.inputStream().use { input ->
                    input.copyTo(output)
                }
                output.flush()
            }
        }
    }

    fun getDefaultSavesPath(): String = defaultSaveDir.absolutePath

    fun getDefaultStatesPath(): String = defaultStatesDir.absolutePath
}
