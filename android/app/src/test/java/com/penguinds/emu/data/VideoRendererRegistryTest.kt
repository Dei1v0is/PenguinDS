package com.penguinds.emu.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class VideoRendererRegistryTest {
    @Test
    fun rendererRegistryOffersOnlySoftwareAndOpenGl() {
        val software = VideoRendererRegistry.options.first { it.id == "software" }
        val opengl = VideoRendererRegistry.options.first { it.id == "opengl" }

        assertTrue(software.available)
        assertTrue(opengl.available)
        assertEquals("opengl", PenguinDSConfig().rendererId)
        assertEquals("software", VideoRendererRegistry.normalizeId("software"))
        assertEquals("opengl", VideoRendererRegistry.normalizeId("removed-renderer"))
    }

    @Test
    fun rendererRegistryContainsNoUnavailableOptions() {
        val ids = VideoRendererRegistry.options.map { it.id }.toSet()

        assertEquals(setOf("software", "opengl"), ids)
        assertTrue(VideoRendererRegistry.options.all { it.available })
    }
}
