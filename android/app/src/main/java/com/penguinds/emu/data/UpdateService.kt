package com.penguinds.emu.data

import org.json.JSONException
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

data class UpdateManifest(
    val version: String,
    val downloadUrl: String,
    val notes: String,
    val sha256: String? = null,
)

object UpdateService {
    const val MANIFEST_URL = ""
    private const val MAX_MANIFEST_BYTES = 64 * 1024
    private const val MAX_REDIRECTS = 5

    @Throws(IOException::class, JSONException::class)
    fun fetchManifest(manifestUrl: String): UpdateManifest {
        var currentUrl = URL(manifestUrl.trim())
        if (!currentUrl.protocol.equals("https", ignoreCase = true)) {
            throw IOException("Insecure update manifest URL (HTTPS required)")
        }

        for (redirect in 0..MAX_REDIRECTS) {
            val connection = currentUrl.openConnection() as HttpURLConnection
            try {
                connection.connectTimeout = 8_000
                connection.readTimeout = 8_000
                connection.instanceFollowRedirects = false
                connection.requestMethod = "GET"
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
                if (code !in 200..299) {
                    throw IOException("Update server returned HTTP $code")
                }

                val declaredLength = connection.contentLengthLong
                if (declaredLength > MAX_MANIFEST_BYTES) {
                    throw IOException("Update manifest exceeds size limit")
                }
                val body = connection.inputStream.use { input ->
                    val out = ByteArrayOutputStream()
                    val buf = ByteArray(4096)
                    var total = 0
                    while (true) {
                        val read = input.read(buf)
                        if (read <= 0) break
                        total += read
                        if (total > MAX_MANIFEST_BYTES) {
                            throw IOException("Update manifest exceeds size limit")
                        }
                        out.write(buf, 0, read)
                    }
                    out.toString(Charsets.UTF_8.name())
                }

                val json = JSONObject(body)
                val version = json.getString("version").trim()
                val downloadUrl = json.getString("downloadUrl").trim()
                val notes = json.optString("notes", "").trim()
                val rawSha = json.optString("sha256", "").trim().lowercase()
                val sha256 = rawSha.takeIf { it.length == 64 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }
                require(version.isNotEmpty() && version.length <= 32) { "Invalid version" }
                val parsedDownloadUrl = URL(downloadUrl)
                require(parsedDownloadUrl.protocol.equals("https", ignoreCase = true)) {
                    "Unsupported download URL (HTTPS required)"
                }
                return UpdateManifest(version, downloadUrl, notes, sha256)
            } finally {
                connection.disconnect()
            }
        }
        throw IOException("Too many redirects from update server")
    }

    fun verifySha256(bytes: ByteArray, expectedHex: String): Boolean {
        val digest = MessageDigest.getInstance("SHA-256").digest(bytes)
        val actual = digest.joinToString("") { "%02x".format(it) }
        return MessageDigest.isEqual(
            actual.lowercase().toByteArray(Charsets.US_ASCII),
            expectedHex.trim().lowercase().toByteArray(Charsets.US_ASCII),
        )
    }

    fun isNewerVersion(candidate: String, installed: String): Boolean {
        val candidateParts = candidate.split('.').map { it.toIntOrNull() ?: return false }
        val installedParts = installed.split('.').map { it.toIntOrNull() ?: return false }
        for (index in 0 until maxOf(candidateParts.size, installedParts.size)) {
            val candidatePart = candidateParts.getOrElse(index) { 0 }
            val installedPart = installedParts.getOrElse(index) { 0 }
            if (candidatePart != installedPart) return candidatePart > installedPart
        }
        return false
    }
}
