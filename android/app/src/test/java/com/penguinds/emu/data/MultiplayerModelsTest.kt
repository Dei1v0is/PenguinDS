package com.penguinds.emu.data

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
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
}
