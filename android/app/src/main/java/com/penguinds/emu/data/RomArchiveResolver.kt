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
) : java.io.Closeable {
    override fun close() {
        RomArchiveResolver.releaseExtraction(file)
    }
}

internal object RomArchiveResolver {
    private const val MAX_ROM_BYTES = 512L * 1024 * 1024
    private const val MAX_ARCHIVE_EXPANDED_BYTES = 1024L * 1024 * 1024
    private const val MAX_ENTRIES = 4096

    // Los ROM extraidos siguen activos hasta que el llamador los libera (o hasta que
    // desaparecen). La limpieza nunca debe borrar un archivo que aun se esta usando.
    private val activeFiles = HashSet<File>()
    private val activeLock = Any()

    fun containsNdsRom(input: InputStream): Boolean = runCatching {
        ZipInputStream(BufferedInputStream(input)).use { zip ->
            var entryCount = 0
            while (true) {
                val entry = zip.nextEntry ?: break
                entryCount++
                if (entryCount > MAX_ENTRIES) return@runCatching false
                if (!entry.isDirectory && entry.name.endsWith(".nds", ignoreCase = true)) {
                    return@runCatching true
                }
            }
            false
        }
    }.getOrDefault(false)

    fun readFirstNdsHeader(input: InputStream, headerBytes: Int = 0x80): ByteArray? = runCatching {
        ZipInputStream(BufferedInputStream(input)).use { zip ->
            var entryCount = 0
            while (true) {
                val entry = zip.nextEntry ?: break
                entryCount++
                if (entryCount > MAX_ENTRIES) return@runCatching null
                if (!entry.isDirectory && entry.name.endsWith(".nds", ignoreCase = true)) {
                    val buf = ByteArray(headerBytes)
                    var total = 0
                    while (total < headerBytes) {
                        val read = zip.read(buf, total, headerBytes - total)
                        if (read <= 0) break
                        total += read
                    }
                    return@runCatching if (total >= 0x10) buf.copyOf(total) else ByteArray(0)
                }
            }
            null
        }
    }.getOrNull()

    fun extractSingleNds(input: InputStream, cacheDirectory: File): ExtractedRom {
        var extractedFile: File? = null
        var extractedName: String? = null
        try {
            if (!cacheDirectory.isDirectory && !cacheDirectory.mkdirs()) {
                throw IOException("Unable to create ROM extraction cache")
            }
            cleanupOrphanedExtractions(cacheDirectory)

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
                        createExtractionFile(cacheDirectory).also {
                            extractedFile = it
                            extractedName = sanitizeEntryFileName(entry.name)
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
            extractedFile?.let { releaseExtraction(it) }
            throw error
        } catch (error: IOException) {
            extractedFile?.let { releaseExtraction(it) }
            throw RomArchiveException(RomArchiveFailure.INVALID_ARCHIVE, error)
        }
    }

    internal fun releaseExtraction(file: File) {
        synchronized(activeLock) {
            activeFiles.remove(file.absoluteFile)
        }
        file.delete()
    }

    private fun sanitizeEntryFileName(rawName: String): String {
        val base = rawName.substringAfterLast('/').substringAfterLast('\\')
            .replace('\u0000', '_')
            .trim()
        val stem = base.substringBeforeLast('.', base)
            .replace(Regex("[^\\p{L}\\p{N}._ ()-]"), "_")
            .trim('.', ' ')
            .take(120)
            .ifBlank { "rom" }
        return if (stem.endsWith(".nds", ignoreCase = true)) stem else "$stem.nds"
    }

    private fun createExtractionFile(cacheDirectory: File): File = synchronized(activeLock) {
        File.createTempFile("rom-", ".nds", cacheDirectory).also {
            activeFiles.add(it.absoluteFile)
        }
    }

    private fun cleanupOrphanedExtractions(cacheDirectory: File) {
        synchronized(activeLock) {
            val iterator = activeFiles.iterator()
            while (iterator.hasNext()) {
                if (!iterator.next().exists()) iterator.remove()
            }
            val orphans = cacheDirectory.listFiles { file ->
                file.isFile &&
                    file.name.startsWith("rom-") &&
                    file.name.endsWith(".nds", ignoreCase = true)
            } ?: return
            // Best-effort cleanup; never toca extracciones activas.
            orphans.forEach { orphan ->
                if (orphan.absoluteFile !in activeFiles) orphan.delete()
            }
        }
    }
}
