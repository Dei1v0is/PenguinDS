package com.penguinds.emu.data

import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract
import androidx.core.net.toUri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext

/**
 * Escanea la carpeta SAF configurada en segundo plano y mantiene la lista en caché.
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

        refreshFromSaf(directoryUriString, previousList)
    }

    private suspend fun refreshFromSaf(
        directoryUriString: String,
        previousList: List<RomEntry>,
    ) {
        val treeUri = runCatching { directoryUriString.toUri() }.getOrNull()
        if (treeUri == null) {
            _state.value = RomLibraryLoadState.Ready(
                directoryUri = directoryUriString,
                roms = previousList,
                isScanning = false,
                errorMessage = "invalid_uri",
            )
            return
        }

        val previousByUri = previousList.associateBy { it.uriString }

        val scanResult = withContext(Dispatchers.IO) {
            runCatching {
                val scanned = ArrayList<RomEntry>()
                val rootDocId = DocumentsContract.getTreeDocumentId(treeUri)
                scanTreeRecursive(
                    treeUri = treeUri,
                    parentDocId = rootDocId,
                    previousByUri = previousByUri,
                    depth = 0,
                    out = scanned,
                    onFound = { foundCount ->
                        _state.value = RomLibraryLoadState.Ready(
                            directoryUri = directoryUriString,
                            roms = previousList,
                            isScanning = true,
                            scanFoundCount = foundCount,
                        )
                    },
                )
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
                    if (!displayName.startsWith(".")) {
                        scanTreeRecursive(treeUri, docId, previousByUri, depth + 1, out, onFound)
                    }
                    continue
                }

                if (!displayName.endsWith(".nds", ignoreCase = true)) continue

                val docUri = DocumentsContract.buildDocumentUriUsingTree(treeUri, docId)
                val uriString = docUri.toString()
                val sizeBytes = if (!cursor.isNull(sizeCol)) cursor.getLong(sizeCol) else 0L
                val lastModified = if (!cursor.isNull(modCol)) cursor.getLong(modCol) else 0L

                val cached = previousByUri[uriString]
                if (cached != null &&
                    cached.lastModified == lastModified &&
                    cached.sizeBytes == sizeBytes &&
                    (cached.iconCacheKey == null || cache.hasIcon(cached.iconCacheKey))
                ) {
                    out.add(cached)
                    onFound(out.size)
                    continue
                }

                val parsed = NdsBannerParser.parse(appContext.contentResolver, docUri, displayName)
                val iconKey = if (parsed.iconBitmap != null) {
                    val key = RomCache.keyFor(uriString, lastModified, sizeBytes)
                    cache.saveIcon(key, parsed.iconBitmap)
                    key
                } else {
                    null
                }

                out.add(
                    RomEntry(
                        uriString = uriString,
                        fileName = displayName,
                        title = parsed.title,
                        subtitle = parsed.subtitle,
                        gameCode = parsed.gameCode,
                        sizeBytes = sizeBytes,
                        lastModified = lastModified,
                        iconCacheKey = iconKey,
                    )
                )
                onFound(out.size)
            }
        }
    }
}
