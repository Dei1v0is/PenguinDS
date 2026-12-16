package com.penguinds.emu.data

import android.net.Uri
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.StandardCharsets
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class NdsBannerParserTest {

    @Test
    fun parsesTitleDeveloperAndLanguagesForBannerVersions() {
        val version1 = parseBanner(version = 1)
        assertEquals("Game title", version1.title)
        assertEquals("Subtitle", version1.subtitle)
        assertEquals("Studio", version1.developer)
        assertEquals("ABCD", version1.gameCode)
        assertEquals(listOf("JP", "EN", "FR", "DE", "IT", "ES"), version1.languages)

        val version2 = parseBanner(version = 2)
        assertEquals("ZH", version2.languages.last())

        val version3 = parseBanner(version = 3)
        assertEquals("KO", version3.languages.last())
    }

    private fun parseBanner(version: Int): ParsedRomBanner {
        val bannerOffset = 0x200
        val rom = ByteArray(bannerOffset + 0x840)
        ByteBuffer.wrap(rom)
            .order(ByteOrder.LITTLE_ENDIAN)
            .putInt(0x68, bannerOffset)

        "ABCD".toByteArray(StandardCharsets.US_ASCII).copyInto(rom, 0x0C)
        ByteBuffer.wrap(rom, bannerOffset, 2)
            .order(ByteOrder.LITTLE_ENDIAN)
            .putShort(version.toShort())
        val title = "Game title\nSubtitle\nStudio".toByteArray(StandardCharsets.UTF_16LE)
        title.copyInto(rom, bannerOffset + 0x340)
        title.copyInto(rom, bannerOffset + 0x740)

        val file = File.createTempFile("penguinds-banner-", ".nds")
        return try {
            file.writeBytes(rom)
            NdsBannerParser.parse(
                contentResolver = RuntimeEnvironment.getApplication().contentResolver,
                uri = Uri.fromFile(file),
                fileName = "fixture.nds",
            )
        } finally {
            file.delete()
        }
    }
}
