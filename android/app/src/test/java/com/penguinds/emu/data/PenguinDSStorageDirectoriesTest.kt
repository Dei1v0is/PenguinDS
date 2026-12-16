package com.penguinds.emu.data

import android.net.Uri
import java.io.File
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class PenguinDSStorageDirectoriesTest {

    @Test
    fun createsDefaultDirectoriesAndProvidesRomFolderUri() {
        val directories = PenguinDSStorageDirectories(RuntimeEnvironment.getApplication())

        directories.ensureCreated()

        listOf(
            directories.romsDirectory,
            directories.savesDirectory,
            directories.statesDirectory,
            directories.biosFirmwareDirectory,
        ).forEach { directory ->
            assertTrue(directory.isDirectory)
        }
        assertEquals(Uri.fromFile(directories.romsDirectory).toString(), directories.defaultRomsUri())
    }

    @Test
    fun migratesExistingBiosFilesToFixedDirectory() {
        val context = RuntimeEnvironment.getApplication()
        context.getSharedPreferences("penguinds_storage_migrations", 0).edit().clear().commit()
        val directories = PenguinDSStorageDirectories(context)
        File(directories.biosFirmwareDirectory, "bios9.bin").delete()
        val legacyBiosDirectory = File(context.filesDir, "PenguinDS/BIOS").apply { mkdirs() }
        val existingBios = File(legacyBiosDirectory, "bios9.bin").apply {
            writeBytes(byteArrayOf(1, 2, 3))
        }

        directories.ensureCreated()

        assertArrayEquals(
            existingBios.readBytes(),
            File(directories.biosFirmwareDirectory, "bios9.bin").readBytes(),
        )
    }
}
