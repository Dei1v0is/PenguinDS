package com.penguinds.emu.data

import java.io.BufferedInputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.util.zip.ZipInputStream

internal enum class RomArchiveFailure {
    INVALID_ARCHIVE,
    NO_NDS_ROM,
    MULTIPLE_NDS_ROMS,
    ARCHIVE_TOO_LARGE,
}

internal class RomArchiveException(
    val failure: RomArchiveFailure,
    cause: Throwable? = null,
) : IOException(failure.name, cause)

internal data class ExtractedRom(
    val file: File,
    val fileName: String,
)

internal object RomArchiveResolver {
    private const val MAX_ROM_BYTES = 512L * 1024 * 1024
    private const val MAX_ARCHIVE_EXPANDED_BYTES = 1024L * 1024 * 1024
    private const val MAX_ENTRIES = 4096

    fun extractSingleNds(input: InputStream, cacheDirectory: File): ExtractedRom {
        var extractedFile: File? = null
        var extractedName: String? = null
        try {
            if (!cacheDirectory.isDirectory && !cacheDirectory.mkdirs()) {
                throw IOException("Unable to create ROM extraction cache")
            }

            ZipInputStream(BufferedInputStream(input)).use { zip ->
                var entryCount = 0
                var expandedBytes = 0L
                while (true) {
                    val entry = zip.nextEntry ?: break
                    entryCount++
                    if (entryCount > MAX_ENTRIES) {
                        throw RomArchiveException(RomArchiveFailure.ARCHIVE_TOO_LARGE)
                    }

                    val isRom = !entry.isDirectory && entry.name.endsWith(".nds", ignoreCase = true)
                    if (isRom && extractedFile != null) {
                        throw RomArchiveException(RomArchiveFailure.MULTIPLE_NDS_ROMS)
                    }

                    val target = if (isRom) {
                        File.createTempFile("rom-", ".nds", cacheDirectory).also {
                            extractedFile = it
                            extractedName = entry.name.substringAfterLast('/').substringAfterLast('\\')
                        }
                    } else {
                        null
                    }
                    val output = target?.let(::FileOutputStream)
                    try {
                        val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
                        var romBytes = 0L
                        while (true) {
                            val bytesRead = zip.read(buffer)
                            if (bytesRead < 0) break
                            expandedBytes += bytesRead
                            romBytes += bytesRead
                            if (expandedBytes > MAX_ARCHIVE_EXPANDED_BYTES ||
                                (isRom && romBytes > MAX_ROM_BYTES)
                            ) {
                                throw RomArchiveException(RomArchiveFailure.ARCHIVE_TOO_LARGE)
                            }
                            output?.write(buffer, 0, bytesRead)
                        }
                    } finally {
                        output?.close()
                    }
                    zip.closeEntry()
                }
            }

            val file = extractedFile ?: throw RomArchiveException(RomArchiveFailure.NO_NDS_ROM)
            return ExtractedRom(file, extractedName ?: file.name)
        } catch (error: RomArchiveException) {
            extractedFile?.delete()
            throw error
        } catch (error: IOException) {
            extractedFile?.delete()
            throw RomArchiveException(RomArchiveFailure.INVALID_ARCHIVE, error)
        }
    }
}
