package com.penguinds.emu.data

import android.net.Uri
import java.io.File
import java.nio.file.Files
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.flow.collect
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RuntimeEnvironment
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class RomRepositoryStartupTest {

    @Test
    fun stateWaitsForDirectoryPreferenceToResolve() = runBlocking {
        val repository = RomRepository(RuntimeEnvironment.getApplication())

        assertEquals(RomLibraryLoadState.Loading, repository.state.value)
        repository.loadForDirectory(null)
        assertEquals(RomLibraryLoadState.NoDirectory, repository.state.value)
    }

    @Test
    fun cachedRomsRemainAvailableWhileInaccessibleDirectoryReportsError() = runBlocking {
        val context = RuntimeEnvironment.getApplication()
        val directoryUri = "content://rom-provider/tree/library"
        val cachedRom = RomEntry(
            uriString = "content://rom-provider/tree/library/document/library%3Agame.nds",
            fileName = "game.nds",
            title = "Cached game",
            subtitle = "",
            gameCode = "",
            sizeBytes = 1L,
            lastModified = 1L,
            iconCacheKey = null,
        )
        val cache = RomCache(context)
        cache.saveList(directoryUri, listOf(cachedRom))
        val repository = RomRepository(context, cache)
        val observedStates = mutableListOf<RomLibraryLoadState>()
        val collector = launch(start = CoroutineStart.UNDISPATCHED) {
            repository.state.collect(observedStates::add)
        }

        repository.loadForDirectory(directoryUri)
        collector.cancel()

        assertTrue(
            observedStates.any { state ->
                state is RomLibraryLoadState.Ready &&
                    state.isScanning &&
                    state.roms == listOf(cachedRom)
            },
        )
        val failedState = repository.state.value as RomLibraryLoadState.Ready
        assertEquals(listOf(cachedRom), failedState.roms)
        assertEquals("scan_failed", failedState.errorMessage)
    }

    @Test
    fun scansRomsFromDefaultLocalDirectory() = runBlocking {
        val context = RuntimeEnvironment.getApplication()
        val directory = Files.createTempDirectory(context.cacheDir.toPath(), "rom-library").toFile()
        val nestedDirectory = File(directory, "nested").apply { mkdirs() }
        File(directory, "local-game.nds").writeBytes(byteArrayOf(1, 2, 3))
        File(nestedDirectory, "nested-game.NDS").writeBytes(byteArrayOf(4, 5, 6))
        File(directory, "notes.txt").writeText("not a ROM")
        val directoryUri = Uri.fromFile(directory).toString()
        val repository = RomRepository(context)

        try {
            repository.loadForDirectory(directoryUri)

            val readyState = repository.state.value as RomLibraryLoadState.Ready
            assertEquals(
                setOf("local-game.nds", "nested-game.NDS"),
                readyState.roms.map { it.fileName }.toSet(),
            )
            assertTrue(readyState.roms.all { it.uriString.startsWith("file:") })
        } finally {
            directory.deleteRecursively()
        }
    }
}
