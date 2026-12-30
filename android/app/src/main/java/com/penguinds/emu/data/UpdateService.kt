package com.penguinds.emu.data

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.core.content.FileProvider
import org.json.JSONException
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

data class UpdateManifest(
    val version: String,
    val downloadUrl: String,
    val notes: String,
    val sha256: String? = null,
    val sizeBytes: Long = 0L,
    val assetName: String = "",
)

enum class ApkInstallResult {
    STARTED,
    NEEDS_PERMISSION,
    FAILED,
}

object UpdateService {
    const val MANIFEST_URL = ""
    const val GITHUB_LATEST_RELEASE_URL =
        "https://api.github.com/repos/Dei1v0is/PenguinDS/releases/latest"

    private const val MAX_MANIFEST_BYTES = 512 * 1024
    private const val MAX_APK_BYTES = 150L * 1024L * 1024L
    private const val MAX_REDIRECTS = 5
    private const val USER_AGENT = "PenguinDS-Android"

    @Throws(IOException::class, JSONException::class)
    fun fetchManifest(manifestUrl: String): UpdateManifest {
        val body = fetchHttpsText(manifestUrl, accept = "application/json")
            ?: throw IOException("Update manifest not found (HTTP 404)")
        val json = JSONObject(body)
        val version = normalizeVersion(json.getString("version"))
        val downloadUrl = json.getString("downloadUrl").trim()
        val notes = json.optString("notes", "").trim()
        val rawSha = json.optString("sha256", "").trim().lowercase()
        val sha256 = parseSha256Hex(rawSha)
        require(version.isNotEmpty() && version.length <= 32) { "Invalid version" }
        val parsedDownloadUrl = URL(downloadUrl)
        require(parsedDownloadUrl.protocol.equals("https", ignoreCase = true)) {
            "Unsupported download URL (HTTPS required)"
        }
        return UpdateManifest(version, downloadUrl, notes, sha256)
    }

    @Throws(IOException::class, JSONException::class)
    fun fetchLatestGitHubRelease(
        preferredAbi: String? = null,
        apiUrl: String = GITHUB_LATEST_RELEASE_URL,
    ): UpdateManifest? {
        val body = fetchHttpsText(apiUrl, accept = "application/vnd.github+json") ?: return null
        return parseGitHubReleaseJson(body, preferredAbi)
    }

    fun parseGitHubReleaseJson(body: String, preferredAbi: String? = null): UpdateManifest? {
        val json = JSONObject(body)
        if (json.optBoolean("draft", false) || json.optBoolean("prerelease", false)) {
            return null
        }
        val tag = json.optString("tag_name", "").trim()
        val version = normalizeVersion(tag)
        if (version.isEmpty() || version.length > 32) return null

        val notes = json.optString("body", "").trim()
        val assets = json.optJSONArray("assets") ?: return null
        if (assets.length() == 0) return null

        var bestAbiMatch: JSONObject? = null
        var bestUniversalMatch: JSONObject? = null
        var firstApkMatch: JSONObject? = null

        val normalizedAbi = preferredAbi?.trim()?.lowercase().orEmpty()
        for (i in 0 until assets.length()) {
            val asset = assets.optJSONObject(i) ?: continue
            val name = asset.optString("name", "").trim()
            val url = asset.optString("browser_download_url", "").trim()
            if (!name.lowercase().endsWith(".apk") || !url.startsWith("https://", ignoreCase = true)) {
                continue
            }
            val size = asset.optLong("size", 0L)
            if (size < 0L || size > MAX_APK_BYTES) continue

            val lowerName = name.lowercase()
            if (firstApkMatch == null) firstApkMatch = asset
            if (normalizedAbi.isNotEmpty() && lowerName.contains(normalizedAbi) && bestAbiMatch == null) {
                bestAbiMatch = asset
            }
            if (lowerName.contains("universal") && bestUniversalMatch == null) {
                bestUniversalMatch = asset
            }
        }

        val chosen = bestAbiMatch ?: bestUniversalMatch ?: firstApkMatch ?: return null
        val downloadUrl = chosen.optString("browser_download_url", "").trim()
        val assetName = chosen.optString("name", "PenguinDS-$version.apk").trim()
        val sizeBytes = chosen.optLong("size", 0L).coerceAtLeast(0L)
        val rawDigest = chosen.optString("digest", "").trim()
        val sha256 = parseSha256Hex(rawDigest)

        return UpdateManifest(
            version = version,
            downloadUrl = downloadUrl,
            notes = notes,
            sha256 = sha256,
            sizeBytes = sizeBytes,
            assetName = assetName,
        )
    }

    @Throws(IOException::class)
    fun downloadApkToFile(
        manifest: UpdateManifest,
        destFile: File,
        onProgress: (downloadedBytes: Long, totalBytes: Long) -> Unit = { _, _ -> },
    ): File {
        var currentUrl = URL(manifest.downloadUrl.trim())
        if (!currentUrl.protocol.equals("https", ignoreCase = true)) {
            throw IOException("Insecure APK download URL (HTTPS required)")
        }

        destFile.parentFile?.mkdirs()
        val partFile = File(destFile.parentFile, "${destFile.name}.part")
        if (partFile.exists()) partFile.delete()

        for (redirect in 0..MAX_REDIRECTS) {
            val connection = currentUrl.openConnection() as HttpURLConnection
            try {
                connection.connectTimeout = 15_000
                connection.readTimeout = 30_000
                connection.instanceFollowRedirects = false
                connection.requestMethod = "GET"
                connection.setRequestProperty("User-Agent", USER_AGENT)
                connection.connect()

                val code = connection.responseCode
                if (code in 300..399) {
                    val location = connection.getHeaderField("Location")?.trim().orEmpty()
                    if (location.isEmpty() || redirect >= MAX_REDIRECTS) {
                        throw IOException("Invalid or excessive redirect while downloading APK")
                    }
                    val nextUrl = URL(currentUrl, location)
                    if (!nextUrl.protocol.equals("https", ignoreCase = true)) {
                        throw IOException("Blocked redirect downgrade to non-HTTPS URL")
                    }
                    currentUrl = nextUrl
                    continue
                }
                if (code !in 200..299) {
                    throw IOException("APK download returned HTTP $code")
                }

                val declaredLength = connection.contentLengthLong
                val expectedTotal = when {
                    declaredLength > 0L -> declaredLength
                    manifest.sizeBytes > 0L -> manifest.sizeBytes
                    else -> -1L
                }
                if (declaredLength > MAX_APK_BYTES) {
                    throw IOException("APK exceeds maximum allowed size")
                }

                val digest = MessageDigest.getInstance("SHA-256")
                val header = ByteArray(4)
                var headerRead = 0
                var downloaded = 0L
                var lastReported = -1L

                connection.inputStream.use { input ->
                    FileOutputStream(partFile).use { output ->
                        val buffer = ByteArray(16 * 1024)
                        while (true) {
                            val read = input.read(buffer)
                            if (read <= 0) break
                            downloaded += read
                            if (downloaded > MAX_APK_BYTES) {
                                throw IOException("APK exceeds maximum allowed size")
                            }
                            if (headerRead < 4) {
                                val copyLen = minOf(4 - headerRead, read)
                                System.arraycopy(buffer, 0, header, headerRead, copyLen)
                                headerRead += copyLen
                            }
                            digest.update(buffer, 0, read)
                            output.write(buffer, 0, read)
                            if (downloaded - lastReported >= 64 * 1024 || downloaded == expectedTotal) {
                                lastReported = downloaded
                                onProgress(downloaded, expectedTotal)
                            }
                        }
                        output.flush()
                        output.fd.sync()
                    }
                }

                if (headerRead < 4 ||
                    header[0] != 0x50.toByte() ||
                    header[1] != 0x4B.toByte() ||
                    header[2] != 0x03.toByte() ||
                    header[3] != 0x04.toByte()
                ) {
                    partFile.delete()
                    throw IOException("Downloaded file is not a valid APK archive")
                }

                val expectedSha = manifest.sha256
                if (!expectedSha.isNullOrEmpty()) {
                    val actualHex = digest.digest().joinToString("") { "%02x".format(it) }
                    val matches = MessageDigest.isEqual(
                        actualHex.lowercase().toByteArray(Charsets.US_ASCII),
                        expectedSha.trim().lowercase().toByteArray(Charsets.US_ASCII),
                    )
                    if (!matches) {
                        partFile.delete()
                        throw IOException("APK SHA-256 verification failed")
                    }
                }

                if (destFile.exists()) destFile.delete()
                if (!partFile.renameTo(destFile)) {
                    partFile.copyTo(destFile, overwrite = true)
                    partFile.delete()
                }
                onProgress(downloaded, if (expectedTotal > 0L) expectedTotal else downloaded)
                return destFile
            } catch (error: Exception) {
                if (partFile.exists()) partFile.delete()
                throw error
            } finally {
                connection.disconnect()
            }
        }
        throw IOException("Too many redirects while downloading APK")
    }

    fun installApk(context: Context, apkFile: File): ApkInstallResult {
        if (!apkFile.exists() || apkFile.length() == 0L) {
            return ApkInstallResult.FAILED
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O &&
            !context.packageManager.canRequestPackageInstalls()
        ) {
            return try {
                val permIntent = Intent(
                    Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.parse("package:${context.packageName}"),
                ).apply {
                    addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                }
                context.startActivity(permIntent)
                ApkInstallResult.NEEDS_PERMISSION
            } catch (_: ActivityNotFoundException) {
                ApkInstallResult.FAILED
            }
        }

        return try {
            val uri = FileProvider.getUriForFile(
                context,
                "${context.packageName}.fileprovider",
                apkFile,
            )
            val intent = Intent(Intent.ACTION_VIEW).apply {
                setDataAndType(uri, "application/vnd.android.package-archive")
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
            context.startActivity(intent)
            ApkInstallResult.STARTED
        } catch (_: Exception) {
            ApkInstallResult.FAILED
        }
    }

    fun updatesCacheDir(context: Context): File = File(context.cacheDir, "updates")

    fun apkFileForVersion(context: Context, version: String): File {
        val safeVersion = normalizeVersion(version).replace(Regex("[^A-Za-z0-9._-]"), "_")
        return File(updatesCacheDir(context), "PenguinDS-$safeVersion.apk")
    }

    fun clearStaleApks(context: Context, keepFileName: String? = null) {
        val dir = updatesCacheDir(context)
        if (!dir.isDirectory) return
        dir.listFiles()?.forEach { file ->
            if (keepFileName == null || file.name != keepFileName) {
                file.delete()
            }
        }
    }

    fun normalizeVersion(raw: String): String =
        raw.trim().removePrefix("v").removePrefix("V")

    /**
     * Compacts verbose Markdown/HTML GitHub release notes into at most [maxItems] direct bullet
     * points with boilerplate sections (hashes, sizes, licenses, screenshots, bug templates) removed.
     */
    fun summarizeNotes(
        rawNotes: String,
        maxItems: Int = 3,
        maxItemChars: Int = 88,
        maxTotalChars: Int = 240,
    ): String {
        if (rawNotes.isBlank() || maxItems <= 0) return ""
        val skipSectionPattern = Regex(
            "(?i)(detalles del archivo|file details|reportar errores|report bugs|c[oó]digo fuente|source code|licen[cs]e|licencia|correcci[oó]n destacada|nota de instalaci[oó]n|install note|requisitos|requirements|checksum|sha-?256|capturas|screenshots)",
        )
        val prioritySectionPattern = Regex(
            "(?i)(novedades|cambios|mejoras|resumen|what'?s new|changes|highlights|summary|fixes|correcciones)",
        )
        val boilerplateLinePattern = Regex(
            "(?i)^(sha-?256|tama[nñ]o|size|archivo|file|arquitecturas?|architectures?|requisitos|requirements|nota de instalaci[oó]n|distribuido bajo|si encuentras|si ten[ií]as|no subas|ejemplo real|c[oó]digo fuente)\\b",
        )

        val cleanedText = rawNotes
            .replace(Regex("(?s)<p[^>]*>.*?</p>"), "\n")
            .replace(Regex("(?i)<br\\s*/?>"), "\n")
            .replace(Regex("<[^>]+>"), " ")
            .replace("&nbsp;", " ")
            .replace("&amp;", "&")
            .replace("&lt;", "<")
            .replace("&gt;", ">")
            .replace("&quot;", "\"")

        val priorityBullets = mutableListOf<String>()
        val otherBullets = mutableListOf<String>()
        val fallbackLines = mutableListOf<String>()
        var inSkippedSection = false
        var inPrioritySection = false

        for (rawLine in cleanedText.lineSequence()) {
            val trimmed = rawLine.trim()
            if (trimmed.isEmpty()) continue
            if (trimmed.startsWith("#")) {
                val heading = trimmed.trimStart('#').trim()
                inSkippedSection = skipSectionPattern.containsMatchIn(heading)
                inPrioritySection = !inSkippedSection && prioritySectionPattern.containsMatchIn(heading)
                continue
            }
            if (inSkippedSection) continue
            if (trimmed.startsWith("```") || trimmed.startsWith("|") || trimmed == "---") continue

            val isBullet = trimmed.startsWith("- ") || trimmed.startsWith("* ") ||
                trimmed.startsWith("• ") || Regex("^\\d+\\.\\s+").containsMatchIn(trimmed)
            val stripped = trimmed
                .replace(Regex("^([-*•]|\\d+\\.)\\s+"), "")
                .replace(Regex("!\\[[^\\]]*]\\([^)]*\\)"), "")
                .replace(Regex("\\[([^\\]]+)]\\([^)]*\\)"), "$1")
                .replace(Regex("\\*\\*([^*]+)\\*\\*"), "$1")
                .replace(Regex("\\*([^*]+)\\*"), "$1")
                .replace("`", "")
                .replace(Regex("\\s+"), " ")
                .trim()
            if (stripped.length < 4) continue
            if (boilerplateLinePattern.containsMatchIn(stripped)) continue
            if (stripped.startsWith("http://") || stripped.startsWith("https://")) continue

            val concise = truncateAtWordBoundary(stripped, maxItemChars)
            if (isBullet) {
                if (inPrioritySection) priorityBullets.add(concise) else otherBullets.add(concise)
            } else {
                fallbackLines.add(concise)
            }
        }

        val chosen = when {
            priorityBullets.isNotEmpty() -> priorityBullets
            otherBullets.isNotEmpty() -> otherBullets
            else -> fallbackLines
        }.distinct().take(maxItems)

        if (chosen.isEmpty()) return ""
        val sb = StringBuilder()
        for (item in chosen) {
            val line = if (chosen.size > 1 || item.length <= maxItemChars) "• $item" else item
            val needed = if (sb.isEmpty()) line.length else sb.length + 1 + line.length
            if (sb.isNotEmpty() && needed > maxTotalChars) break
            if (sb.isNotEmpty()) sb.append('\n')
            sb.append(line)
        }
        return sb.toString()
    }

    fun summarizeNotesOneLine(rawNotes: String, maxChars: Int = 110): String {
        val compact = summarizeNotes(rawNotes, maxItems = 1, maxItemChars = maxChars, maxTotalChars = maxChars)
        return compact.removePrefix("• ").trim()
    }

    fun formatFileSize(bytes: Long): String {
        if (bytes <= 0L) return ""
        val mb = bytes / (1024.0 * 1024.0)
        return if (mb >= 1.0) String.format(java.util.Locale.US, "%.1f MB", mb)
        else "${(bytes / 1024L).coerceAtLeast(1L)} KB"
    }

    private fun truncateAtWordBoundary(text: String, maxChars: Int): String {
        if (text.length <= maxChars) return text
        val cut = text.substring(0, maxChars.coerceAtLeast(1))
        val lastSpace = cut.lastIndexOf(' ')
        val base = if (lastSpace >= maxChars / 2) cut.substring(0, lastSpace) else cut
        return base.trimEnd(' ', ',', ';', ':', '-', '·') + "…"
    }

    fun parseSha256Hex(raw: String): String? {
        val cleaned = raw.trim()
            .removePrefix("sha256:")
            .removePrefix("SHA256:")
            .lowercase()
        return cleaned.takeIf { it.length == 64 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }
    }

    fun verifySha256(bytes: ByteArray, expectedHex: String): Boolean {
        val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
        val actual = digest.joinToString("") { "%02x".format(it) }
        return MessageDigest.isEqual(
            actual.lowercase().toByteArray(Charsets.US_ASCII),
            expectedHex.trim().removePrefix("sha256:").lowercase().toByteArray(Charsets.US_ASCII),
        )
    }

    fun isNewerVersion(candidate: String, installed: String): Boolean {
        val candidateParts = normalizeVersion(candidate).split('.').map { it.toIntOrNull() ?: return false }
        val installedParts = normalizeVersion(installed).split('.').map { it.toIntOrNull() ?: return false }
        if (candidateParts.isEmpty() || installedParts.isEmpty()) return false
        for (index in 0 until maxOf(candidateParts.size, installedParts.size)) {
            val candidatePart = candidateParts.getOrElse(index) { 0 }
            val installedPart = installedParts.getOrElse(index) { 0 }
            if (candidatePart != installedPart) return candidatePart > installedPart
        }
        return false
    }

    @Throws(IOException::class)
    private fun fetchHttpsText(urlString: String, accept: String): String? {
        var currentUrl = URL(urlString.trim())
        if (!currentUrl.protocol.equals("https", ignoreCase = true)) {
            throw IOException("Insecure update URL (HTTPS required)")
        }

        for (redirect in 0..MAX_REDIRECTS) {
            val connection = currentUrl.openConnection() as HttpURLConnection
            try {
                connection.connectTimeout = 8_000
                connection.readTimeout = 8_000
                connection.instanceFollowRedirects = false
                connection.requestMethod = "GET"
                connection.setRequestProperty("Accept", accept)
                connection.setRequestProperty("User-Agent", USER_AGENT)
                connection.setRequestProperty("X-GitHub-Api-Version", "2022-11-28")
                connection.connect()

                val code = connection.responseCode
                if (code in 300..399) {
                    val location = connection.getHeaderField("Location")?.trim().orEmpty()
                    if (location.isEmpty() || redirect >= MAX_REDIRECTS) {
                        throw IOException("Invalid or excessive redirect from update server")
                    }
                    val nextUrl = URL(currentUrl, location)
                    if (!nextUrl.protocol.equals("https", ignoreCase = true)) {
                        throw IOException("Blocked redirect downgrade to non-HTTPS URL")
                    }
                    currentUrl = nextUrl
                    continue
                }
                if (code == HttpURLConnection.HTTP_NOT_FOUND) {
                    return null
                }
                if (code !in 200..299) {
                    throw IOException("Update server returned HTTP $code")
                }

                val declaredLength = connection.contentLengthLong
                if (declaredLength > MAX_MANIFEST_BYTES) {
                    throw IOException("Update response exceeds size limit")
                }
                return connection.inputStream.use { input ->
                    val out = ByteArrayOutputStream()
                    val buf = ByteArray(4096)
                    var total = 0
                    while (true) {
                        val read = input.read(buf)
                        if (read <= 0) break
                        total += read
                        if (total > MAX_MANIFEST_BYTES) {
                            throw IOException("Update response exceeds size limit")
                        }
                        out.write(buf, 0, read)
                    }
                    out.toString(Charsets.UTF_8.name())
                }
            } finally {
                connection.disconnect()
            }
        }
        throw IOException("Too many redirects from update server")
    }
}
