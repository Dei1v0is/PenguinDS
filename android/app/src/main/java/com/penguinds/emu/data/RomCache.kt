package com.penguinds.emu.data

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.nio.file.AtomicMoveNotSupportedException
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest
import java.util.Collections
import java.util.WeakHashMap

/**
 * Caché en disco (lista JSON + iconos PNG 32x32) y caché en memoria de ImageBitmap
 * para que cada icono se decodifique una sola vez y el segundo arranque sea instantáneo.
 */
class RomCache(context: Context) {

    private val appContext = context.applicationContext
    private val penguinDsCacheDir = File(context.cacheDir, "PenguinDS").apply { mkdirs() }
    private val cacheFile = File(penguinDsCacheDir, "penguinds_rom_list_cache_v2.json")
    private val iconsDir = File(penguinDsCacheDir, "icon_cache").apply { mkdirs() }
    private val memoryIcons = object : LruCache<String, ImageBitmap>(2 * 1024 * 1024) {
        override fun sizeOf(key: String, value: ImageBitmap): Int = value.width * value.height * 4
    }

    init {
        synchronized(instances) {
            instances[this] = Unit
        }
    }

    fun loadList(expectedDirectoryUri: String): List<RomEntry>? {
        if (!cacheFile.exists()) return null
        return runCatching {
            val root = JSONObject(cacheFile.readText())
            if (root.optString("directoryUri") != expectedDirectoryUri) return null
            val arr = root.optJSONArray("roms") ?: return null
            buildList(arr.length()) {
                for (i in 0 until arr.length()) {
                    val obj = arr.getJSONObject(i)
                    val key = obj.optString("iconCacheKey").takeIf { it.isNotEmpty() }
                    val validKey = if (key != null && File(iconsDir, "$key.png").exists()) key else null
                    val langArr = obj.optJSONArray("languages")
                    val langs = buildList {
                        if (langArr != null) {
                            for (j in 0 until langArr.length()) {
                                langArr.optString(j).takeIf { it.isNotBlank() }?.let(::add)
                            }
                        }
                    }
                    add(
                        RomEntry(
                            uriString = obj.getString("uriString"),
                            fileName = obj.getString("fileName"),
                            title = obj.getString("title"),
                            subtitle = obj.optString("subtitle", ""),
                            gameCode = obj.optString("gameCode", ""),
                            sizeBytes = obj.optLong("sizeBytes", 0L),
                            lastModified = obj.optLong("lastModified", 0L),
                            iconCacheKey = validKey,
                            developer = obj.optString("developer", ""),
                            languages = langs,
                        )
                    )
                }
            }
        }.getOrNull()
    }

    fun saveList(directoryUri: String, roms: List<RomEntry>) {
        val saved = runCatching {
            val arr = JSONArray()
            for (rom in roms) {
                arr.put(
                    JSONObject().apply {
                        put("uriString", rom.uriString)
                        put("fileName", rom.fileName)
                        put("title", rom.title)
                        put("subtitle", rom.subtitle)
                        put("gameCode", rom.gameCode)
                        put("sizeBytes", rom.sizeBytes)
                        put("lastModified", rom.lastModified)
                        put("iconCacheKey", rom.iconCacheKey ?: "")
                        put("developer", rom.developer)
                        put("languages", JSONArray(rom.languages))
                    }
                )
            }
            val root = JSONObject().apply {
                put("directoryUri", directoryUri)
                put("roms", arr)
            }
            writeAtomically(cacheFile) { out ->
                out.write(root.toString().toByteArray(Charsets.UTF_8))
            }
            true
        }.getOrDefault(false)
        if (saved) {
            pruneOrphanIcons(roms)
        }
    }

    fun saveIcon(cacheKey: String, bitmap: Bitmap): ImageBitmap {
        val imageBitmap = bitmap.asImageBitmap()
        memoryIcons.put(cacheKey, imageBitmap)
        val file = File(iconsDir, "$cacheKey.png")
        runCatching {
            writeAtomically(file) { out ->
                if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) {
                    throw java.io.IOException("No se pudo codificar el icono")
                }
            }
        }
        return imageBitmap
    }

    private fun pruneOrphanIcons(roms: List<RomEntry>) {
        val keep = HashSet<String>(roms.size * 2)
        for (rom in roms) {
            val key = rom.iconCacheKey?.takeIf { it.isNotBlank() } ?: continue
            keep.add("$key.png")
        }
        runCatching {
            iconsDir.listFiles()?.forEach { file ->
                if (file.isFile && file.name.endsWith(".png") && file.name !in keep) {
                    file.delete()
                }
            }
        }
    }

    private fun writeAtomically(target: File, write: (FileOutputStream) -> Unit) {
        target.parentFile?.mkdirs()
        val temp = File.createTempFile("${target.name}.", ".tmp", target.parentFile)
        try {
            FileOutputStream(temp).use(write)
            try {
                Files.move(
                    temp.toPath(),
                    target.toPath(),
                    StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE,
                )
            } catch (_: AtomicMoveNotSupportedException) {
                Files.move(temp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING)
            }
        } finally {
            if (temp.exists()) temp.delete()
        }
    }

    fun hasIcon(cacheKey: String): Boolean =
        memoryIcons.get(cacheKey) != null || File(iconsDir, "$cacheKey.png").exists()

    fun getMemoryIcon(cacheKey: String): ImageBitmap? = memoryIcons.get(cacheKey)

    suspend fun getOrDecodeIcon(cacheKey: String): ImageBitmap? {
        memoryIcons.get(cacheKey)?.let { return it }
        return withContext(Dispatchers.IO) {
            memoryIcons.get(cacheKey)?.let { return@withContext it }
            val file = File(iconsDir, "$cacheKey.png")
            if (!file.exists()) return@withContext null
            val decoded = BitmapFactory.decodeFile(file.absolutePath)?.asImageBitmap()
            if (decoded != null) {
                memoryIcons.put(cacheKey, decoded)
            }
            decoded
        }
    }

    fun clearAll() {
        memoryIcons.evictAll()
        runCatching { cacheFile.delete() }
        runCatching { iconsDir.listFiles()?.forEach { it.delete() } }
        RomCoverLoader.clearAllDiskAndMemory(appContext)
    }

    fun clearMemoryOnly() {
        memoryIcons.evictAll()
    }

    companion object {
        private val instances = Collections.synchronizedMap(WeakHashMap<RomCache, Unit>())

        fun clearAllMemoryCaches() {
            synchronized(instances) {
                for (cache in instances.keys.toList()) {
                    cache.clearMemoryOnly()
                }
            }
            RomCoverLoader.clearAllMemoryCaches()
        }

        fun keyFor(uriString: String, lastModified: Long, sizeBytes: Long): String {
            val digest = MessageDigest.getInstance("SHA-256")
                .digest("$uriString|$lastModified|$sizeBytes".toByteArray())
            val hex = "0123456789abcdef"
            val chars = CharArray(32)
            for (i in 0 until 16) {
                val value = digest[i].toInt() and 0xFF
                chars[i * 2] = hex[value ushr 4]
                chars[i * 2 + 1] = hex[value and 0x0F]
            }
            return String(chars)
        }
    }
}
