package com.penguinds.emu.data

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.core.net.toUri
import com.penguinds.emu.R
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext

/**
 * Escanea en segundo plano la carpeta SAF o local configurada y mantiene la lista en caché.
 */
class RomRepository(
    context: Context,
    val cache: RomCache = RomCache(context),
) {
    private val appContext = context.applicationContext
    private val _state = MutableStateFlow<RomLibraryLoadState>(RomLibraryLoadState.Loading)
    val state: StateFlow<RomLibraryLoadState> = _state.asStateFlow()

    suspend fun loadForDirectory(directoryUriString: String?) {
        if (directoryUriString.isNullOrBlank()) {
            _state.value = RomLibraryLoadState.NoDirectory
            return
        }

        val cached = withContext(Dispatchers.IO) {
            cache.loadList(directoryUriString)
        }
        val previousList = cached.orEmpty()
        _state.value = RomLibraryLoadState.Ready(
            directoryUri = directoryUriString,
            roms = previousList,
            isScanning = true,
            scanFoundCount = 0,
        )

        refreshDirectory(directoryUriString, previousList)
    }

    private suspend fun refreshDirectory(
        directoryUriString: String,
        previousList: List<RomEntry>,
    ) {
        val directoryUri = runCatching { directoryUriString.toUri() }.getOrNull()
        if (directoryUri == null) {
            _state.value = RomLibraryLoadState.Ready(
                directoryUri = directoryUriString,
                roms = previousList,
                isScanning = false,
                errorMessage = "invalid_uri",
            )
            return
        }

        val previousByUri = previousList.associateBy { it.uriString }
        val onFound: (Int) -> Unit = { foundCount ->
            _state.value = RomLibraryLoadState.Ready(
                directoryUri = directoryUriString,
                roms = previousList,
                isScanning = true,
                scanFoundCount = foundCount,
            )
        }

        val scanResult = withContext(Dispatchers.IO) {
            runCatching {
                val scanned = ArrayList<RomEntry>()
                if (directoryUri.scheme == "file") {
                    val rootDirectory = directoryUri.path?.let(::File)
                        ?: throw SecurityException("Invalid local ROM directory")
                    scanFileRecursive(rootDirectory, previousByUri, 0, scanned, onFound)
                } else {
                    val rootDocId = DocumentsContract.getTreeDocumentId(directoryUri)
                    scanTreeRecursive(directoryUri, rootDocId, previousByUri, 0, scanned, onFound)
                }
                cache.saveList(directoryUriString, scanned)
                scanned
            }
        }

        scanResult.fold(
            onSuccess = { scanned ->
                _state.value = RomLibraryLoadState.Ready(
                    directoryUri = directoryUriString,
                    roms = scanned,
                    isScanning = false,
                    scanFoundCount = scanned.size,
                )
            },
            onFailure = {
                _state.value = RomLibraryLoadState.Ready(
                    directoryUri = directoryUriString,
                    roms = previousList,
                    isScanning = false,
                    errorMessage = "scan_failed",
                    scanFoundCount = previousList.size,
                )
            },
        )
    }

    private fun isDiagnosticDirectory(name: String): Boolean {
        val lower = name.lowercase()
        return lower.startsWith("penguinds-diag-") || lower == "diagnostics_exports"
    }

    private fun isDiagnosticArchiveName(name: String): Boolean {
        val lower = name.lowercase()
        return lower.endsWith(".zip") &&
            (lower.startsWith("penguinds-diag-") || lower.startsWith("penguinds_diag_"))
    }

    private fun readZipNdsHeader(uri: Uri): ByteArray? = runCatching {
        appContext.contentResolver.openInputStream(uri)?.use { input ->
            RomArchiveResolver.readFirstNdsHeader(input)
        }
    }.getOrNull()

    private fun scanFileRecursive(
        directory: File,
        previousByUri: Map<String, RomEntry>,
        depth: Int,
        out: MutableList<RomEntry>,
        onFound: (Int) -> Unit,
    ) {
        if (depth > 4) return
        val children = directory.listFiles()
            ?: throw SecurityException("Unable to access ROM directory: ${directory.absolutePath}")
        children.forEach { child ->
            if (child.isDirectory) {
                if (!child.name.startsWith(".") && !isDiagnosticDirectory(child.name)) {
                    scanFileRecursive(child, previousByUri, depth + 1, out, onFound)
                }
                return@forEach
            }
            val isArchive = child.name.endsWith(".zip", ignoreCase = true)
            if (!child.name.endsWith(".nds", ignoreCase = true) && !isArchive) return@forEach
            if (isArchive && isDiagnosticArchiveName(child.name)) return@forEach
            appendRomEntry(
                uri = Uri.fromFile(child),
                fileName = child.name,
                sizeBytes = child.length(),
                lastModified = child.lastModified(),
                previousByUri = previousByUri,
                out = out,
                onFound = onFound,
            )
        }
    }

    private fun scanTreeRecursive(
        treeUri: Uri,
        parentDocId: String,
        previousByUri: Map<String, RomEntry>,
        depth: Int,
        out: MutableList<RomEntry>,
        onFound: (Int) -> Unit,
    ) {
        if (depth > 4) return
        val childrenUri = DocumentsContract.buildChildDocumentsUriUsingTree(treeUri, parentDocId)
        val projection = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE,
            DocumentsContract.Document.COLUMN_LAST_MODIFIED,
        )

        val cursor = appContext.contentResolver.query(childrenUri, projection, null, null, null)
            ?: throw SecurityException("Unable to access ROM directory")
        cursor.use {
            val idCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DOCUMENT_ID)
            val nameCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_DISPLAY_NAME)
            val mimeCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_MIME_TYPE)
            val sizeCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_SIZE)
            val modCol = cursor.getColumnIndexOrThrow(DocumentsContract.Document.COLUMN_LAST_MODIFIED)

            while (cursor.moveToNext()) {
                val docId = cursor.getString(idCol) ?: continue
                val displayName = cursor.getString(nameCol) ?: continue
                val mime = cursor.getString(mimeCol) ?: ""

                if (mime == DocumentsContract.Document.MIME_TYPE_DIR) {
                    if (!displayName.startsWith(".") && !isDiagnosticDirectory(displayName)) {
                        scanTreeRecursive(treeUri, docId, previousByUri, depth + 1, out, onFound)
                    }
                    continue
                }

                val isArchive = displayName.endsWith(".zip", ignoreCase = true)
                if (!displayName.endsWith(".nds", ignoreCase = true) && !isArchive) continue
                if (isArchive && isDiagnosticArchiveName(displayName)) continue

                val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                val sizeBytes = if (!cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else 0L
                val lastModified = if (!cursor.isNull(modCol)) cursor.getLong(modCol) else 0L
                appendRomEntry(
                    uri = docUri,
                    fileName = displayName,
                    sizeBytes = sizeBytes,
                    lastModified = lastModified,
                    previousByUri = previousByUri,
                    out = out,
                    onFound = onFound,
                )
            }
        }
    }

    private fun appendRomEntry(
        uri: Uri,
        fileName: String,
        sizeBytes: Long,
        lastModified: Long,
        previousByUri: Map<String, RomEntry>,
        out: MutableList<RomEntry>,
        onFound: (Int) -> Unit,
    ) {
        val uriString = uri.toString()
        val actualSizeBytes = resolveRomSize(uri, sizeBytes)
        val cached = previousByUri[uriString]
        val isArchive = fileName.endsWith(".zip", ignoreCase = true)
        if (cached != null &&
            !isDiagnosticArchiveName(cached.fileName) &&
            cached.lastModified == lastModified &&
            cached.sizeBytes == actualSizeBytes &&
            (cached.iconCacheKey == null || cache.hasIcon(cached.iconCacheKey)) &&
            (!isArchive || cached.gameCode.isNotBlank())
        ) {
            out.add(cached)
            onFound(out.size)
            return
        }

        val zipHeader = if (isArchive) readZipNdsHeader(uri) ?: return else null
        val parsed = if (isArchive) {
            zipHeader?.let { NdsBannerParser.parseHeaderBytes(it, fileName) }
        } else {
            NdsBannerParser.parse(appContext.contentResolver, uri, fileName)
        }
        val iconKey = if (parsed?.iconBitmap != null) {
            val key = RomCache.keyFor(uriString, lastModified, actualSizeBytes)
            cache.saveIcon(key, parsed.iconBitmap)
            key
        } else {
            null
        }
        out.add(
            RomEntry(
                uriString = uriString,
                fileName = fileName,
                title = if (isArchive) fileName.substringBeforeLast('.') else (parsed?.title ?: fileName.substringBeforeLast('.')),
                subtitle = if (isArchive) "" else parsed?.subtitle.orEmpty(),
                gameCode = parsed?.gameCode.orEmpty(),
                sizeBytes = actualSizeBytes,
                lastModified = lastModified,
                iconCacheKey = iconKey,
                developer = parsed?.developer.orEmpty(),
                languages = parsed?.languages.orEmpty(),
            ),
        )
        onFound(out.size)
    }

    private fun resolveRomSize(uri: Uri, reportedSize: Long): Long {
        if (reportedSize > 0L) return reportedSize
        val descriptorSize = appContext.contentResolver.openFileDescriptor(uri, "r")?.use { it.statSize }
        if (descriptorSize != null && descriptorSize > 0L) return descriptorSize

        var actualSize = 0L
        appContext.contentResolver.openInputStream(uri)?.use { input ->
            val buffer = ByteArray(DEFAULT_BUFFER_SIZE)
            while (true) {
                val bytesRead = input.read(buffer)
                if (bytesRead < 0) break
                actualSize += bytesRead
            }
        }
        return actualSize
    }
}
