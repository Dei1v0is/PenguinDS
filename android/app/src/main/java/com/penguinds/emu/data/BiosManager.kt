package com.penguinds.emu.data

import android.content.Context
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File

enum class BiosFileKind(
    val fileName: String,
    val validSizes: Set<Long>,
) {
    ARM9_BIOS("bios9.bin", setOf(4_096L)),
    ARM7_BIOS("bios7.bin", setOf(16_384L)),
    FIRMWARE("firmware.bin", setOf(131_072L, 262_144L, 524_288L)),
}

data class CustomBiosStatus(
    val hasArm9: Boolean = false,
    val hasArm7: Boolean = false,
    val hasFirmware: Boolean = false,
) {
    val hasAny: Boolean get() = hasArm9 || hasArm7 || hasFirmware
    val isCompleteSet: Boolean get() = hasArm9 && hasArm7 && hasFirmware
}

sealed interface BiosImportResult {
    data object Success : BiosImportResult
    data class InvalidSize(val actualBytes: Long, val expectedSizes: Set<Long>) : BiosImportResult
    data object ReadFailed : BiosImportResult
}

/**
 * Gestiona BIOS y firmware opcionales aportados por el usuario en la carpeta fija de la app.
 * Nunca se incluyen archivos propietarios en la aplicación.
 */
class BiosManager(context: Context) {

    private val appContext = context.applicationContext
    private val biosDir = PenguinDSStorageDirectories(appContext).apply {
        ensureCreated()
    }.biosFirmwareDirectory

    fun getStatus(): CustomBiosStatus = CustomBiosStatus(
        hasArm9 = getFileIfValid(BiosFileKind.ARM9_BIOS) != null,
        hasArm7 = getFileIfValid(BiosFileKind.ARM7_BIOS) != null,
        hasFirmware = getFileIfValid(BiosFileKind.FIRMWARE) != null,
    )

    fun getArm9PathOrNull(useCustom: Boolean): String? =
        if (useCustom) getFileIfValid(BiosFileKind.ARM9_BIOS)?.absolutePath else null

    fun getArm7PathOrNull(useCustom: Boolean): String? =
        if (useCustom) getFileIfValid(BiosFileKind.ARM7_BIOS)?.absolutePath else null

    fun getFirmwarePathOrNull(useCustom: Boolean): String? =
        if (useCustom) getFileIfValid(BiosFileKind.FIRMWARE)?.absolutePath else null

    suspend fun importFile(kind: BiosFileKind, uri: Uri): BiosImportResult = withContext(Dispatchers.IO) {
        val maxAllowed = kind.validSizes.maxOrNull() ?: return@withContext BiosImportResult.ReadFailed
        val bytes = runCatching {
            appContext.contentResolver.openInputStream(uri)?.use { input ->
                val out = java.io.ByteArrayOutputStream()
                val buf = ByteArray(8192)
                var total = 0L
                while (true) {
                    val read = input.read(buf)
                    if (read <= 0) break
                    total += read
                    if (total > maxAllowed + 1L) {
                        return@use ByteArray(maxAllowed.toInt() + 1)
                    }
                    out.write(buf, 0, read)
                }
                out.toByteArray()
            }
        }.getOrNull() ?: return@withContext BiosImportResult.ReadFailed

        val len = bytes.size.toLong()
        if (len !in kind.validSizes) {
            return@withContext BiosImportResult.InvalidSize(len, kind.validSizes)
        }

        val target = File(biosDir, kind.fileName)
        runCatching {
            biosDir.mkdirs()
            val tmp = File(biosDir, "${kind.fileName}.tmp")
            tmp.outputStream().use {
                it.write(bytes)
                it.flush()
                it.fd.sync()
            }
            if (!tmp.renameTo(target)) {
                tmp.copyTo(target, overwrite = true)
                tmp.delete()
            }
        }.fold(
            onSuccess = { BiosImportResult.Success },
            onFailure = { BiosImportResult.ReadFailed },
        )
    }

    suspend fun clearFile(kind: BiosFileKind) = withContext(Dispatchers.IO) {
        runCatching { File(biosDir, kind.fileName).delete() }
    }

    private fun getFileIfValid(kind: BiosFileKind): File? {
        val file = File(biosDir, kind.fileName)
        return if (file.exists() && file.length() in kind.validSizes) file else null
    }
}
