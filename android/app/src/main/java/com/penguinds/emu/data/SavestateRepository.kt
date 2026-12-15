package com.penguinds.emu.data

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import androidx.compose.runtime.Immutable
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.core.graphics.scale
import androidx.core.net.toUri
import androidx.documentfile.provider.DocumentFile
import com.penguinds.emu.EmulatorBridge
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest
import java.text.DateFormat
import java.util.Date

@Immutable
data class SavestateSlotInfo(
    val slot: Int,
    val exists: Boolean,
    val timestampMs: Long,
    val formattedDate: String,
    val thumbnail: ImageBitmap?,
)

/**
 * Gestiona las 5 ranuras de savestates por juego con miniatura PNG y fecha,
 * sincronizando con la carpeta personalizada SAF si está configurada.
 */
class SavestateRepository(context: Context) {

    private val appContext = context.applicationContext
    private val penguinDsDataDir = File(appContext.filesDir, "PenguinDS").apply { mkdirs() }
    private val defaultStatesRoot = (appContext.getExternalFilesDir("PenguinDS/states")
        ?: File(penguinDsDataDir, "states")).apply { mkdirs() }
    private val stagingStatesRoot = File(penguinDsDataDir, "states_staging").apply { mkdirs() }

    companion object {
        const val SLOT_COUNT = 5
        private const val DS_W = 256
        private const val DS_STACKED_H = 384
        private const val THUMB_W = 128
        private const val THUMB_H = 192
    }

    fun gameKeyFor(romUriString: String, romFileName: String): String {
        val base = romFileName.substringBeforeLast('.')
            .replace(Regex("[^A-Za-z0-9._-]"), "_")
            .take(32)
            .ifBlank { "game" }
        val hash = MessageDigest.getInstance("SHA-256")
            .digest(romUriString.toByteArray())
            .take(4)
            .joinToString("") { "%02x".format(it) }
        return "${base}_$hash"
    }

    suspend fun loadSlots(
        gameKey: String,
        customSavestateTreeUri: String?,
    ): List<SavestateSlotInfo> = withContext(Dispatchers.IO) {
        val localDir = resolveLocalDir(gameKey, customSavestateTreeUri)
        val safTree = customSavestateTreeUri?.takeIf { it.isNotBlank() }?.let { uri ->
            runCatching { DocumentFile.fromTreeUri(appContext, uri.toUri()) }.getOrNull()
        }
        val dateFormat = DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT)

        (1..SLOT_COUNT).map { slot ->
            val stateName = stateFileName(gameKey, slot)
            val thumbName = thumbFileName(gameKey, slot)
            val localState = File(localDir, stateName)
            val localThumb = File(localDir, thumbName)

            var exists = localState.exists() && localState.length() > 0L
            var timestamp = if (exists) localState.lastModified() else 0L

            if (safTree != null) {
                val safState = safTree.findFile(stateName)
                if (safState != null && safState.exists() && safState.length() > 0L) {
                    val safMod = safState.lastModified()
                    if (!exists || safMod > timestamp) {
                        copySafToLocal(safState, localState)
                        safTree.findFile(thumbName)?.let { copySafToLocal(it, localThumb) }
                        exists = localState.exists() && localState.length() > 0L
                        timestamp = if (safMod > 0L) safMod else localState.lastModified()
                    }
                }
            }

            val thumbBitmap = if (exists && localThumb.exists()) {
                runCatching {
                    BitmapFactory.decodeFile(localThumb.absolutePath)?.asImageBitmap()
                }.getOrNull()
            } else {
                null
            }

            SavestateSlotInfo(
                slot = slot,
                exists = exists,
                timestampMs = timestamp,
                formattedDate = if (exists && timestamp > 0L) dateFormat.format(Date(timestamp)) else "",
                thumbnail = thumbBitmap,
            )
        }
    }

    suspend fun saveToSlot(
        slot: Int,
        gameKey: String,
        customSavestateTreeUri: String?,
        bridge: EmulatorBridge,
    ): Boolean = withContext(Dispatchers.IO) {
        val localDir = resolveLocalDir(gameKey, customSavestateTreeUri)
        val stateName = stateFileName(gameKey, slot)
        val thumbName = thumbFileName(gameKey, slot)
        val stateFile = File(localDir, stateName)
        val thumbFile = File(localDir, thumbName)

        val pixels = bridge.captureScreenshot()
        val saved = bridge.saveState(stateFile.absolutePath)
        if (!saved) return@withContext false

        if (pixels != null && pixels.size == DS_W * DS_STACKED_H) {
            runCatching {
                val full = Bitmap.createBitmap(pixels, DS_W, DS_STACKED_H, Bitmap.Config.ARGB_8888)
                val thumb = full.scale(THUMB_W, THUMB_H, filter = true)
                FileOutputStream(thumbFile).use { out ->
                    thumb.compress(Bitmap.CompressFormat.PNG, 90, out)
                }
                if (thumb !== full) thumb.recycle()
                full.recycle()
            }
        }

        if (!customSavestateTreeUri.isNullOrBlank()) {
            copyLocalToSaf(customSavestateTreeUri, stateName, stateFile)
            if (thumbFile.exists()) {
                copyLocalToSaf(customSavestateTreeUri, thumbName, thumbFile)
            }
        }
        true
    }

    suspend fun loadFromSlot(
        slot: Int,
        gameKey: String,
        customSavestateTreeUri: String?,
        bridge: EmulatorBridge,
    ): Boolean = withContext(Dispatchers.IO) {
        val localDir = resolveLocalDir(gameKey, customSavestateTreeUri)
        val stateName = stateFileName(gameKey, slot)
        val stateFile = File(localDir, stateName)

        if (!customSavestateTreeUri.isNullOrBlank()) {
            runCatching {
                val safTree = DocumentFile.fromTreeUri(appContext, customSavestateTreeUri.toUri())
                val safState = safTree?.findFile(stateName)
                if (safState != null && safState.exists() && safState.length() > 0L) {
                    if (!stateFile.exists() || safState.lastModified() > stateFile.lastModified()) {
                        copySafToLocal(safState, stateFile)
                    }
                }
            }
        }

        if (!stateFile.exists() || stateFile.length() <= 0L) return@withContext false
        bridge.loadState(stateFile.absolutePath)
    }

    suspend fun deleteSlot(
        slot: Int,
        gameKey: String,
        customSavestateTreeUri: String?,
    ): Boolean = withContext(Dispatchers.IO) {
        val localDir = resolveLocalDir(gameKey, customSavestateTreeUri)
        val stateName = stateFileName(gameKey, slot)
        val thumbName = thumbFileName(gameKey, slot)
        val localState = File(localDir, stateName)
        val localThumb = File(localDir, thumbName)

        var deleted = false
        if (localState.exists()) {
            deleted = localState.delete() || deleted
        }
        if (localThumb.exists()) {
            localThumb.delete()
        }

        if (!customSavestateTreeUri.isNullOrBlank()) {
            runCatching {
                val safTree = DocumentFile.fromTreeUri(appContext, customSavestateTreeUri.toUri())
                safTree?.findFile(stateName)?.let { doc ->
                    if (doc.delete()) deleted = true
                }
                safTree?.findFile(thumbName)?.delete()
            }
        }
        deleted
    }

    private fun resolveLocalDir(gameKey: String, customSavestateTreeUri: String?): File {
        val base = if (customSavestateTreeUri.isNullOrBlank()) defaultStatesRoot else stagingStatesRoot
        return File(base, gameKey).apply { mkdirs() }
    }

    private fun stateFileName(gameKey: String, slot: Int): String = "${gameKey}_slot$slot.state"

    private fun thumbFileName(gameKey: String, slot: Int): String = "${gameKey}_slot$slot.png"

    private fun copySafToLocal(src: DocumentFile, dst: File) {
        runCatching {
            appContext.contentResolver.openInputStream(src.uri)?.use { input ->
                FileOutputStream(dst).use { output ->
                    input.copyTo(output)
                }
            }
        }
    }

    private fun copyLocalToSaf(treeUriString: String, fileName: String, src: File) {
        runCatching {
            val tree = DocumentFile.fromTreeUri(appContext, treeUriString.toUri()) ?: return
            val existing = tree.findFile(fileName)
            val target = existing ?: tree.createFile("application/octet-stream", fileName) ?: return
            appContext.contentResolver.openOutputStream(target.uri, "wt")?.use { output ->
                src.inputStream().use { input ->
                    input.copyTo(output)
                }
                output.flush()
            }
        }
    }
}
