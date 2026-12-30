package com.penguinds.emu.data

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.util.LruCache
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.Locale
import java.util.Collections
import java.util.WeakHashMap
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Deferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.async
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.sync.Semaphore
import kotlinx.coroutines.sync.withPermit

/**
 * Descarga y cachea en disco/memoria portadas originales de Nintendo DS (GameTDB y Libretro).
 * - Guarda en filesDir para evitar que Android borre portadas descargadas al liberar cache,
 *   manteniendo lectura de respaldo desde la ruta antigua en cacheDir.
 * - Solo marca .miss ante HTTP 404/410 reales (nunca sin internet o por errores de red/timeout).
 * - Reintenta automáticamente las portadas pendientes en cuanto vuelve la conexión a internet.
 */
class RomCoverLoader(context: Context) {

    private sealed interface FetchResult {
        data class Found(val bytes: ByteArray) : FetchResult
        data object NotFound : FetchResult
        data object NetworkError : FetchResult
    }

    private val appContext = context.applicationContext
    private val coversDir = File(appContext.filesDir, "PenguinDS/cover_cache").apply { mkdirs() }
    private val legacyCoversDir = File(appContext.cacheDir, "PenguinDS/cover_cache")
    private val memoryCovers = object : LruCache<String, ImageBitmap>(8 * 1024 * 1024) {
        override fun sizeOf(key: String, value: ImageBitmap): Int = value.width * value.height * 4
    }
    private val inFlight = ConcurrentHashMap<String, Deferred<ImageBitmap?>>()
    private val networkSemaphore = Semaphore(6)
    private val loaderScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)

    private val connectivityManager =
        runCatching { appContext.getSystemService(ConnectivityManager::class.java) }.getOrNull()
    private val lastOnline = AtomicBoolean(hasValidatedInternet())
    private val _connectivityEpoch = MutableStateFlow(0)
    val connectivityEpoch: StateFlow<Int> = _connectivityEpoch.asStateFlow()
    private var networkCallbackRegistered = false

    private val networkCallback = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) {
            // Confirmamos capacidad validada en onCapabilitiesChanged; si ya está lista aquí, disparamos.
            if (hasValidatedInternet()) {
                onNetworkBecameAvailable()
            }
        }

        override fun onCapabilitiesChanged(network: Network, capabilities: NetworkCapabilities) {
            val online = capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) &&
                capabilities.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
            if (online) {
                onNetworkBecameAvailable()
            } else {
                lastOnline.set(hasValidatedInternet())
            }
        }

        override fun onLost(network: Network) {
            lastOnline.set(hasValidatedInternet())
        }
    }

    init {
        synchronized(instances) {
            instances[this] = Unit
        }
        connectivityManager?.let { cm ->
            runCatching {
                cm.registerDefaultNetworkCallback(networkCallback)
                networkCallbackRegistered = true
            }
        }
    }

    private fun onNetworkBecameAvailable() {
        if (!lastOnline.getAndSet(true)) {
            clearMisses()
            _connectivityEpoch.value += 1
        }
    }

    private fun hasValidatedInternet(): Boolean {
        val cm = connectivityManager ?: return true
        return runCatching {
            val network = cm.activeNetwork ?: return@runCatching false
            val caps = cm.getNetworkCapabilities(network) ?: return@runCatching false
            caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) &&
                caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
        }.getOrDefault(false)
    }

    fun release() {
        if (networkCallbackRegistered) {
            networkCallbackRegistered = false
            runCatching { connectivityManager?.unregisterNetworkCallback(networkCallback) }
        }
        synchronized(instances) {
            instances.remove(this)
        }
    }

    fun cacheKeyFor(rom: RomEntry): String {
        val cleanCode = rom.gameCode.trim().uppercase(Locale.ROOT)
        if (cleanCode.length == 4 && cleanCode.all { it.isLetterOrDigit() }) {
            return cleanCode
        }
        val stem = NdsBannerParser.cleanFileName(rom.fileName)
            .lowercase(Locale.ROOT)
            .replace(Regex("[^a-z0-9]+"), "_")
            .trim('_')
        return "rom_${stem.take(48).ifBlank { rom.uriString.hashCode().toUInt().toString(16) }}"
    }

    fun getMemoryCover(rom: RomEntry): ImageBitmap? = memoryCovers.get(cacheKeyFor(rom))

    suspend fun loadCover(rom: RomEntry): ImageBitmap? {
        val key = cacheKeyFor(rom)
        memoryCovers.get(key)?.let { return it }

        val localFile = File(coversDir, "$key.jpg")
        val legacyFile = File(legacyCoversDir, "$key.jpg")
        val missFile = File(coversDir, "$key.miss")

        val job = inFlight.computeIfAbsent(key) {
            loaderScope.async {
                try {
                    for (candidate in listOf(localFile, legacyFile)) {
                        if (candidate.exists() && candidate.length() > 256L) {
                            val cachedBytes = candidate.readBytes()
                            decodeSampled(cachedBytes)?.also { bmp ->
                                if (candidate == legacyFile && !localFile.exists()) {
                                    saveAtomic(localFile, cachedBytes)
                                }
                                memoryCovers.put(key, bmp)
                            }?.let { return@async it }
                            candidate.delete()
                        }
                    }
                    // Sin conexión validada: no esperar timeouts ni escribir .miss para poder descargar al reconectar.
                    if (!hasValidatedInternet()) {
                        lastOnline.set(false)
                        return@async null
                    }
                    lastOnline.set(true)
                    if (missFile.exists()) {
                        val ageMs = System.currentTimeMillis() - missFile.lastModified()
                        if (ageMs in 0L until MISS_RETRY_MS) {
                            return@async null
                        }
                    }

                    networkSemaphore.withPermit {
                        when (val result = fetchCoverBytes(rom)) {
                            is FetchResult.Found -> {
                                val decoded = decodeSampled(result.bytes)
                                if (decoded != null) {
                                    saveAtomic(localFile, result.bytes)
                                    missFile.delete()
                                    memoryCovers.put(key, decoded)
                                    return@withPermit decoded
                                }
                                null
                            }
                            FetchResult.NotFound -> {
                                runCatching {
                                    missFile.parentFile?.mkdirs()
                                    missFile.writeText("0")
                                }
                                null
                            }
                            FetchResult.NetworkError -> {
                                // Error temporal de red: no grabar .miss para reintentar automáticamente.
                                null
                            }
                        }
                    }
                } finally {
                    inFlight.remove(key)
                }
            }
        }
        return job.await()
    }

    private fun fetchCoverBytes(rom: RomEntry): FetchResult {
        val urls = buildCandidateUrls(rom)
        if (urls.isEmpty()) return FetchResult.NotFound
        var hadNetworkError = false
        for (urlStr in urls) {
            when (val res = downloadBytes(urlStr)) {
                is FetchResult.Found -> if (res.bytes.size > 512) return res
                FetchResult.NetworkError -> hadNetworkError = true
                FetchResult.NotFound -> Unit
            }
        }
        return if (hadNetworkError) FetchResult.NetworkError else FetchResult.NotFound
    }

    private fun buildCandidateUrls(rom: RomEntry): List<String> {
        val urls = LinkedHashSet<String>()
        val code = rom.gameCode.trim().uppercase(Locale.ROOT)
        if (code.length == 4 && code.all { it.isLetterOrDigit() }) {
            val regions = preferredRegionsFor(code[3])
            val primaryRegions = regions.take(2)
            // Priorizamos las 2 regiones más probables en coverM/coverS para evitar cadenas largas de 404.
            for (region in primaryRegions) {
                urls.add("https://art.gametdb.com/ds/coverM/$region/$code.jpg")
            }
            for (region in primaryRegions) {
                urls.add("https://art.gametdb.com/ds/cover/$region/$code.jpg")
            }
            for (region in primaryRegions) {
                urls.add("https://art.gametdb.com/ds/coverS/$region/$code.png")
            }
            for (region in regions.drop(2)) {
                urls.add("https://art.gametdb.com/ds/coverM/$region/$code.jpg")
            }
            for (region in regions.drop(2)) {
                urls.add("https://art.gametdb.com/ds/coverS/$region/$code.png")
            }
        }

        // Respaldo: repositorio oficial de carátulas No-Intro de Libretro
        // (quitamos prefijos numéricos como "0201 - " que muchos volcados añaden al nombre).
        val rawStem = rom.fileName.substringBeforeLast('.', rom.fileName)
            .replace('&', '_')
            .replace('/', '_')
            .trim()
        val strippedStem = rawStem.replace(Regex("^\\d+\\s*-\\s*"), "").trim()
        for (stem in listOf(strippedStem, rawStem).distinct()) {
            if (stem.isNotEmpty()) {
                val encoded = URLEncoder.encode(stem, "UTF-8").replace("+", "%20")
                urls.add("https://raw.githubusercontent.com/libretro-thumbnails/Nintendo_-_Nintendo_DS/master/Named_Boxarts/$encoded.png")
            }
        }
        return urls.toList()
    }

    private fun preferredRegionsFor(regionChar: Char): List<String> {
        val deviceLang = Locale.getDefault().language.lowercase(Locale.ROOT)
        val europeOrder = when (deviceLang) {
            "es" -> listOf("ES", "EN", "FR", "DE", "IT")
            "fr" -> listOf("FR", "EN", "ES", "DE", "IT")
            "de" -> listOf("DE", "EN", "ES", "FR", "IT")
            "it" -> listOf("IT", "EN", "ES", "FR", "DE")
            else -> listOf("EN", "ES", "FR", "DE", "IT")
        }
        return when (regionChar) {
            'E' -> listOf("US", "EN")
            'P', 'X', 'Y', 'V' -> europeOrder + "US"
            'S' -> listOf("ES", "EN", "US")
            'D' -> listOf("DE", "EN", "US")
            'F' -> listOf("FR", "EN", "US")
            'I' -> listOf("IT", "EN", "US")
            'H' -> listOf("NL", "EN", "US")
            'J' -> listOf("JA", "US", "EN")
            'K' -> listOf("KO", "US", "EN")
            'C' -> listOf("ZH", "US", "EN")
            'U' -> listOf("AU", "EN", "US")
            else -> listOf("US", "EN", "ES", "JA")
        }.distinct()
    }

    private fun downloadBytes(urlString: String): FetchResult {
        return try {
            var currentUrl = URL(urlString)
            if (!currentUrl.protocol.equals("https", ignoreCase = true)) return FetchResult.NotFound
            for (hop in 0..3) {
                val conn = (currentUrl.openConnection() as HttpURLConnection).apply {
                    connectTimeout = 4500
                    readTimeout = 6000
                    instanceFollowRedirects = false
                    requestMethod = "GET"
                    setRequestProperty("User-Agent", "PenguinDS/0.1.8 (Android)")
                }
                try {
                    val code = conn.responseCode
                    if (code in 300..399) {
                        val loc = conn.getHeaderField("Location")?.trim().orEmpty()
                        if (loc.isEmpty() || hop >= 3) return FetchResult.NetworkError
                        val next = URL(currentUrl, loc)
                        if (!next.protocol.equals("https", ignoreCase = true)) return FetchResult.NetworkError
                        currentUrl = next
                        continue
                    }
                    if (code == HttpURLConnection.HTTP_NOT_FOUND || code == HttpURLConnection.HTTP_GONE) {
                        return FetchResult.NotFound
                    }
                    if (code != HttpURLConnection.HTTP_OK) {
                        return FetchResult.NetworkError
                    }
                    val contentType = conn.contentType.orEmpty().lowercase(Locale.ROOT)
                    if (contentType.isNotEmpty() && !contentType.startsWith("image/")) {
                        return FetchResult.NotFound
                    }
                    val contentLen = conn.contentLengthLong
                    if (contentLen > MAX_COVER_BYTES) return FetchResult.NotFound
                    return conn.inputStream.use { input ->
                        val out = java.io.ByteArrayOutputStream()
                        val buf = ByteArray(8192)
                        var total = 0
                        while (true) {
                            val read = input.read(buf)
                            if (read <= 0) break
                            total += read
                            if (total > MAX_COVER_BYTES) return@use FetchResult.NotFound
                            out.write(buf, 0, read)
                        }
                        FetchResult.Found(out.toByteArray())
                    }
                } finally {
                    conn.disconnect()
                }
            }
            FetchResult.NetworkError
        } catch (_: Throwable) {
            FetchResult.NetworkError
        }
    }

    private fun decodeSampled(bytes: ByteArray): ImageBitmap? {
        return runCatching {
            val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
            BitmapFactory.decodeByteArray(bytes, 0, bytes.size, bounds)
            if (bounds.outWidth <= 0 || bounds.outHeight <= 0) return@runCatching null
            var sample = 1
            while (bounds.outWidth / (sample * 2) >= TARGET_SIZE_PX &&
                bounds.outHeight / (sample * 2) >= TARGET_SIZE_PX
            ) {
                sample *= 2
            }
            val opts = BitmapFactory.Options().apply {
                inSampleSize = sample
                inPreferredConfig = Bitmap.Config.RGB_565
            }
            val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts)
                ?: return@runCatching null
            bmp.asImageBitmap()
        }.getOrNull()
    }

    private fun saveAtomic(target: File, data: ByteArray) {
        runCatching {
            target.parentFile?.mkdirs()
            val tmp = File.createTempFile("${target.name}.", ".tmp", target.parentFile)
            try {
                FileOutputStream(tmp).use { it.write(data) }
                if (!tmp.renameTo(target)) {
                    target.writeBytes(data)
                    tmp.delete()
                }
            } finally {
                if (tmp.exists()) tmp.delete()
            }
        }
    }

    fun clearMisses() {
        runCatching {
            coversDir.listFiles { f -> f.name.endsWith(".miss") }?.forEach { it.delete() }
            legacyCoversDir.listFiles { f -> f.name.endsWith(".miss") }?.forEach { it.delete() }
        }
    }

    fun clearMemoryOnly() {
        memoryCovers.evictAll()
    }

    fun clearDiskAndMemory() {
        memoryCovers.evictAll()
        runCatching { coversDir.listFiles()?.forEach { it.delete() } }
        runCatching { legacyCoversDir.listFiles()?.forEach { it.delete() } }
    }

    companion object {
        private const val TARGET_SIZE_PX = 256
        private const val MAX_COVER_BYTES = 1_500_000
        private const val MISS_RETRY_MS = 6L * 60L * 60L * 1000L

        private val instances = Collections.synchronizedMap(WeakHashMap<RomCoverLoader, Unit>())

        fun clearAllMemoryCaches() {
            synchronized(instances) {
                for (loader in instances.keys.toList()) {
                    loader.clearMemoryOnly()
                }
            }
        }

        fun clearAllDiskAndMemory(context: Context) {
            clearAllMemoryCaches()
            runCatching {
                File(context.filesDir, "PenguinDS/cover_cache").listFiles()?.forEach { it.delete() }
                File(context.cacheDir, "PenguinDS/cover_cache").listFiles()?.forEach { it.delete() }
            }
        }
    }
}
