package com.penguinds.emu.data

import org.json.JSONException
import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL

data class UpdateManifest(
    val version: String,
    val downloadUrl: String,
    val notes: String,
)

object UpdateService {
    const val MANIFEST_URL = ""

    @Throws(IOException::class, JSONException::class)
    fun fetchManifest(manifestUrl: String): UpdateManifest {
        val connection = URL(manifestUrl).openConnection() as HttpURLConnection
        try {
            connection.connectTimeout = 8_000
            connection.readTimeout = 8_000
            connection.requestMethod = "GET"
            connection.connect()
            if (connection.responseCode !in 200..299) {
                throw IOException("Update server returned HTTP ${connection.responseCode}")
            }

            val json = JSONObject(connection.inputStream.bufferedReader().use { it.readText() })
            val version = json.getString("version").trim()
            val downloadUrl = json.getString("downloadUrl").trim()
            val notes = json.optString("notes", "").trim()
            require(version.isNotEmpty()) { "Missing version" }
            val parsedDownloadUrl = URL(downloadUrl)
            require(parsedDownloadUrl.protocol == "https" || parsedDownloadUrl.protocol == "http") {
                "Unsupported download URL"
            }
            return UpdateManifest(version, downloadUrl, notes)
        } finally {
            connection.disconnect()
        }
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
