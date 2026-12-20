package com.penguinds.emu.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

@RunWith(RobolectricTestRunner::class)
class GameProfileTest {
    @Test
    fun appliesOnlyOverriddenFieldsToConfig() {
        val base = PenguinDSConfig(
            threadedRender = true,
            depth16Bit = false,
            edgeMarkingEnabled = true,
            videoFilter = VideoFilterMode.LINEAR,
            frameSkipMode = FrameSkipMode.NONE,
            maxConsecutiveFrameSkips = 0,
        )
        val profile = GameProfile(
            threadedRender = false,
            depth16Bit = true,
            maxConsecutiveFrameSkips = 12,
        )
        val resolved = base.withGameProfile(profile)
        assertFalse(resolved.threadedRender)
        assertTrue(resolved.depth16Bit)
        assertTrue(resolved.edgeMarkingEnabled)
        assertEquals(VideoFilterMode.LINEAR, resolved.videoFilter)
        assertEquals(FrameSkipMode.NONE, resolved.frameSkipMode)
        assertEquals(9, resolved.maxConsecutiveFrameSkips)
    }

    @Test
    fun roundTripsSerializationAndIgnoresCorruptEntries() {
        val profiles = mapOf(
            "MKDS_12345678" to GameProfile(
                threadedRender = false,
                depth16Bit = true,
                edgeMarkingEnabled = false,
                frameSkipMode = FrameSkipMode.AUTOMATIC,
                maxConsecutiveFrameSkips = 2,
                safeFrameSkip = true,
                videoFilter = VideoFilterMode.NEAREST,
            ),
            "EMPTY_00000000" to GameProfile(),
        )
        val json = AppPreferences.serializeGameProfiles(profiles)
        val parsed = AppPreferences.deserializeGameProfiles(json)
        assertEquals(1, parsed.size)
        assertEquals(profiles["MKDS_12345678"], parsed["MKDS_12345678"])
        assertNull(parsed["EMPTY_00000000"])
        assertTrue(AppPreferences.deserializeGameProfiles("{not valid json").isEmpty())
    }
}
