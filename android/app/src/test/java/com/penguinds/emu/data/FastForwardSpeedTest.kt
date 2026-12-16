package com.penguinds.emu.data

import org.junit.Assert.assertEquals
import org.junit.Test

class FastForwardSpeedTest {
    @Test
    fun exposesDrasticStyleSpeedOptions() {
        assertEquals(listOf(50, 150, 200, 300, 400, 0), FastForwardSpeed.options)
    }

    @Test
    fun normalizesLegacyMultipliersAndInvalidValues() {
        assertEquals(200, FastForwardSpeed.normalize(2))
        assertEquals(300, FastForwardSpeed.normalize(3))
        assertEquals(400, FastForwardSpeed.normalize(4))
        assertEquals(200, FastForwardSpeed.normalize(999))
    }
}
