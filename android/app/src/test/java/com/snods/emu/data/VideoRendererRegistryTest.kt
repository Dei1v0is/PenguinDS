package com.snods.emu.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class VideoRendererRegistryTest {
    @Test
    fun rendererRegistryEnablesOpenGlAndKeepsVulkanUnavailable() {
        val software = VideoRendererRegistry.options.first { it.id == "software" }
        val opengl = VideoRendererRegistry.options.first { it.id == "opengl" }
        val vulkan = VideoRendererRegistry.options.first { it.id == "vulkan" }

        assertTrue(software.available)
        assertTrue(opengl.available)
        assertFalse(vulkan.available)
        assertEquals("opengl", PenguinDSConfig().rendererId)
    }

    @Test
    fun unavailableGpuRenderersRemainPresentForDisabledSelection() {
        val ids = VideoRendererRegistry.options.map { it.id }.toSet()

        assertEquals(setOf("software", "opengl", "vulkan"), ids)
        assertEquals(
            setOf("vulkan"),
            VideoRendererRegistry.options.filterNot { it.available }.map { it.id }.toSet(),
        )
    }
}
