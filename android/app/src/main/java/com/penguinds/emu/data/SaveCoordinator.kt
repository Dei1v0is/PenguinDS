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

    private fun sanitizeSaveFileName(romFileName: String): String {
        val baseOnly = romFileName.substringAfterLast('/').substringAfterLast('\\')
            .replace('\u0000', '_')
            .substringBeforeLast('.')
            .trim()
        val safeBase = baseOnly
            .replace(Regex("[^\\p{L}\\p{N}._ ()-]"), "_")
            .trim('.', ' ')
            .take(120)
            .ifBlank { "game" }
        return "$safeBase.sav"
    }

    private fun resolveContainedFile(dir: File, fileName: String): File {
        val canonicalDir = dir.canonicalFile
        val target = File(canonicalDir, fileName).canonicalFile
        val dirPath = canonicalDir.path.let { if (it.endsWith(File.separator)) it else it + File.separator }
        if (!target.path.startsWith(dirPath)) {
            throw SecurityException("Save path escapes target directory")
        }
        return target
    }

    fun prepareSaveBinding(
        romFileName: String,
        config: PenguinDSConfig,
        romUriString: String? = null,
    ): ActiveSaveBinding {
        val saveFileName = sanitizeSaveFileName(romFileName)

        if (config.useRomFolderForSaves && !romUriString.isNullOrBlank()) {
            val romUri = romUriString.toUri()
            if (romUri.scheme == "file") {
                val romFile = romUri.path?.let(::File)
                    ?: throw IllegalArgumentException("Invalid local ROM file URI")
                val romDirectory = if (romFile.isDirectory) romFile else romFile.parentFile
                    ?: throw IllegalArgumentException("Local ROM has no parent directory")
                val saveFile = resolveContainedFile(romDirectory, saveFileName)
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
            val directFile = resolveContainedFile(defaultSaveDir, saveFileName)
            return ActiveSaveBinding(
                localPath = directFile.absolutePath,
                romFileName = romFileName,
                targetTreeUri = null,
            )
        }

        val stagedFile = resolveContainedFile(stagingDir, saveFileName)
        // Importar .sav existente desde SAF antes de iniciar la ROM (escritura atomica).
        runCatching {
            val tree = DocumentFile.fromTreeUri(appContext, targetTreeUri.toUri())
            val existing = tree?.findFile(saveFileName)
            if (existing != null && existing.exists()) {
                val tmp = File(stagingDir, "$saveFileName.tmp")
                appContext.contentResolver.openInputStream(existing.uri)?.use { input ->
                    tmp.outputStream().use { output ->
                        input.copyTo(output)
                        output.flush()
                        output.fd.sync()
                    }
                }
                if (tmp.exists() && !tmp.renameTo(stagedFile)) {
                    tmp.copyTo(stagedFile, overwrite = true)
                    tmp.delete()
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

        val saveFileName = sanitizeSaveFileName(binding.romFileName)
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
