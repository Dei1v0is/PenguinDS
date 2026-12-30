package com.penguinds.emu.data

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class UpdateServiceTest {

    @Test
    fun isNewerVersionHandlesOptionalVPrefix() {
        assertTrue(UpdateService.isNewerVersion("v0.1.8", "0.1.7"))
        assertTrue(UpdateService.isNewerVersion("V0.2.0", "0.1.9"))
        assertTrue(UpdateService.isNewerVersion("1.0", "0.9.9"))
        assertFalse(UpdateService.isNewerVersion("v0.1.7", "0.1.7"))
        assertFalse(UpdateService.isNewerVersion("0.1.6", "v0.1.7"))
        assertFalse(UpdateService.isNewerVersion("invalid", "0.1.7"))
    }

    @Test
    fun parseGitHubReleaseJsonPrefersAbiThenUniversalAndExtractsSha256() {
        val sha = "a".repeat(64)
        val json = """
            {
              "tag_name": "v0.1.8",
              "draft": false,
              "prerelease": false,
              "body": "Mejoras en multijugador y audio.",
              "assets": [
                {
                  "name": "PenguinDS-0.1.8-universal.apk",
                  "browser_download_url": "https://github.com/Dei1v0is/PenguinDS/releases/download/v0.1.8/PenguinDS-0.1.8-universal.apk",
                  "size": 24000000,
                  "digest": "sha256:$sha"
                },
                {
                  "name": "PenguinDS-0.1.8-arm64-v8a.apk",
                  "browser_download_url": "https://github.com/Dei1v0is/PenguinDS/releases/download/v0.1.8/PenguinDS-0.1.8-arm64-v8a.apk",
                  "size": 15000000
                }
              ]
            }
        """.trimIndent()

        val universal = UpdateService.parseGitHubReleaseJson(json, preferredAbi = null)
        assertNotNull(universal)
        assertEquals("0.1.8", universal!!.version)
        assertEquals("PenguinDS-0.1.8-universal.apk", universal.assetName)
        assertEquals(sha, universal.sha256)
        assertEquals("Mejoras en multijugador y audio.", universal.notes)

        val arm64 = UpdateService.parseGitHubReleaseJson(json, preferredAbi = "arm64-v8a")
        assertNotNull(arm64)
        assertEquals("PenguinDS-0.1.8-arm64-v8a.apk", arm64!!.assetName)
        assertNull(arm64.sha256)
    }

    @Test
    fun parseGitHubReleaseJsonSkipsDraftPrereleaseAndNonHttpsAssets() {
        val draftJson = """{"tag_name":"v0.2.0","draft":true,"prerelease":false,"assets":[]}"""
        assertNull(UpdateService.parseGitHubReleaseJson(draftJson))

        val preJson = """{"tag_name":"v0.2.0","draft":false,"prerelease":true,"assets":[]}"""
        assertNull(UpdateService.parseGitHubReleaseJson(preJson))

        val httpOnlyJson = """
            {
              "tag_name": "v0.2.0",
              "draft": false,
              "prerelease": false,
              "assets": [
                {
                  "name": "PenguinDS-0.2.0-universal.apk",
                  "browser_download_url": "http://example.com/PenguinDS.apk",
                  "size": 1000
                }
              ]
            }
        """.trimIndent()
        assertNull(UpdateService.parseGitHubReleaseJson(httpOnlyJson))
    }

    @Test
    fun parseSha256HexNormalizesAndValidates() {
        val valid = "0123456789abcdef".repeat(4)
        assertEquals(valid, UpdateService.parseSha256Hex("sha256:${valid.uppercase()}"))
        assertNull(UpdateService.parseSha256Hex("sha256:tooshort"))
        assertNull(UpdateService.parseSha256Hex(""))
    }
}
