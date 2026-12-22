package com.penguinds.emu.data

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class MultiplayerModelsTest {
    @Test
    fun hardwareJsonParsesRecommendationAndClampsGuests() {
        val json = """
            {
              "abi": "arm64-v8a",
              "is64Bit": true,
              "jitAvailable": true,
              "totalCores": 8,
              "fastCores": 4,
              "availableRamMiB": 3500,
              "thermalStatus": 0,
              "recommendedMaxGuests": 99,
              "localIp": "192.168.43.1",
              "recommendationEs": "Recomendado para tu dispositivo: hasta 5 invitados (Host + 5)."
            }
        """.trimIndent()

        val summary = MultiplayerJsonParser.parseHardware(json)
        assertEquals("arm64-v8a", summary.abi)
        assertTrue(summary.is64Bit)
        assertEquals(7, summary.recommendedMaxGuests)
        assertEquals("192.168.43.1", summary.localIp)
    }

    @Test
    fun hostStatusJsonParsesSlots() {
        val json = """
            {
              "running": true,
              "guestCount": 3,
              "connectedGuests": 2,
              "profile": 1,
              "keyframeMs": 1500,
              "delegateAudioSpu": false,
              "adaptiveGuestSkip": true,
              "localIp": "192.168.1.25",
              "slots": [
                {"slot": 1, "connected": true, "ready": true, "clientIp": "192.168.1.30", "rttMs": 2.4, "fps": 59.5, "kbps": 980.0, "skippedFrames": 1, "unackedFrames": 0},
                {"slot": 2, "connected": true, "ready": true, "clientIp": "192.168.1.31", "rttMs": 3.1, "fps": 58.9, "kbps": 1020.0, "skippedFrames": 0, "unackedFrames": 1},
                {"slot": 3, "connected": false, "ready": false, "clientIp": "", "rttMs": 0.0, "fps": 0.0, "kbps": 0.0, "skippedFrames": 0, "unackedFrames": 0}
              ]
            }
        """.trimIndent()

        val st = MultiplayerJsonParser.parseHostStatus(json)
        assertTrue(st.running)
        assertEquals(3, st.guestCount)
        assertEquals(2, st.connectedGuests)
        assertEquals(3, st.slots.size)
        assertEquals("192.168.1.30", st.slots[0].clientIp)
        assertFalse(st.slots[2].ready)
    }

    @Test
    fun netProfilesHaveExplicitNoAutoCodes() {
        assertEquals(MultiplayerNetProfile.LIGHT, MultiplayerNetProfile.fromCode(0))
        assertEquals(MultiplayerNetProfile.BALANCED, MultiplayerNetProfile.fromCode(1))
        assertEquals(MultiplayerNetProfile.HIGH_QUALITY, MultiplayerNetProfile.fromCode(2))
        assertEquals(MultiplayerNetProfile.LIGHT, MultiplayerNetProfile.fromCode(99))
    }
}
