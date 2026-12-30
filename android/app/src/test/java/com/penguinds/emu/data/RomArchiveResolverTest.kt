package com.penguinds.emu.data

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.nio.file.Files
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Before
import org.junit.Test

class RomArchiveResolverTest {
    private lateinit var cacheDirectory: java.io.File

    @Before
    fun setUp() {
        cacheDirectory = Files.createTempDirectory("penguinds-rom-archive-test").toFile()
    }

    @After
    fun tearDown() {
        cacheDirectory.deleteRecursively()
    }

    @Test
    fun extractsSingleNdsAndUsesOnlyEntryFileName() {
        val romBytes = byteArrayOf(1, 2, 3, 4)
        val archive = createArchive("../../game.nds" to romBytes)

        val result = RomArchiveResolver.extractSingleNds(
            ByteArrayInputStream(archive),
            cacheDirectory,
        )

        assertEquals("game.nds", result.fileName)
        assertArrayEquals(romBytes, result.file.readBytes())
        assertEquals(cacheDirectory, result.file.parentFile)
        result.close()
        assertEquals(false, result.file.exists())
    }

    @Test
    fun readsFirstNdsHeaderWithoutExtractingFullArchive() {
        val fakeRom = ByteArray(256)
        "WINTERGAMES\u0000".toByteArray(Charsets.US_ASCII).copyInto(fakeRom, 0)
        "COLP".toByteArray(Charsets.US_ASCII).copyInto(fakeRom, 0x0C)
        val archive = createArchive("Mario & Sonic.nds" to fakeRom)

        val header = RomArchiveResolver.readFirstNdsHeader(ByteArrayInputStream(archive))

        assertEquals(0x80, header?.size)
        val parsed = NdsBannerParser.parseHeaderBytes(header!!, "Mario & Sonic.zip")
        assertEquals("COLP", parsed.gameCode)
    }

    @Test
    fun doesNotRemoveActiveExtractionWhenExtractingAnotherArchive() {
        val first = RomArchiveResolver.extractSingleNds(
            ByteArrayInputStream(createArchive("first.nds" to byteArrayOf(1, 2))),
            cacheDirectory,
        )
        val second = RomArchiveResolver.extractSingleNds(
            ByteArrayInputStream(createArchive("second.nds" to byteArrayOf(3, 4))),
            cacheDirectory,
        )
        try {
            assertEquals(true, first.file.exists())
            assertArrayEquals(byteArrayOf(1, 2), first.file.readBytes())
            assertArrayEquals(byteArrayOf(3, 4), second.file.readBytes())
        } finally {
            first.close()
            second.close()
        }
    }

    @Test
    fun rejectsArchivesWithoutNdsFiles() {
        val error = assertThrows(RomArchiveException::class.java) {
            RomArchiveResolver.extractSingleNds(
                ByteArrayInputStream(createArchive("readme.txt" to byteArrayOf(7))),
                cacheDirectory,
            )
        }

        assertEquals(RomArchiveFailure.NO_NDS_ROM, error.failure)
    }

    @Test
    fun rejectsArchivesWithMultipleNdsFilesAndRemovesPartialExtraction() {
        val error = assertThrows(RomArchiveException::class.java) {
            RomArchiveResolver.extractSingleNds(
                ByteArrayInputStream(
                    createArchive(
                        "one.nds" to byteArrayOf(1),
                        "two.nds" to byteArrayOf(2),
                    ),
                ),
                cacheDirectory,
            )
        }

        assertEquals(RomArchiveFailure.MULTIPLE_NDS_ROMS, error.failure)
        assertEquals(0, cacheDirectory.listFiles()?.size)
    }

    @Test
    fun removesOrphanedExtractionsButKeepsUnrelatedFiles() {
        val orphan = java.io.File.createTempFile("rom-", ".nds", cacheDirectory).apply {
            writeBytes(byteArrayOf(9, 9))
        }
        val keep = java.io.File(cacheDirectory, "session-notes.txt").apply {
            writeText("keep")
        }

        val result = RomArchiveResolver.extractSingleNds(
            ByteArrayInputStream(createArchive("game.nds" to byteArrayOf(1, 2, 3))),
            cacheDirectory,
        )

        assertEquals(false, orphan.exists())
        assertEquals(true, keep.exists())
        assertEquals("game.nds", result.fileName)
        result.close()
        keep.delete()
    }

    private fun createArchive(vararg entries: Pair<String, ByteArray>): ByteArray {
        val output = ByteArrayOutputStream()
        ZipOutputStream(output).use { zip ->
            entries.forEach { (name, contents) ->
                zip.putNextEntry(ZipEntry(name))
                zip.write(contents)
                zip.closeEntry()
            }
        }
        return output.toByteArray()
    }
}
