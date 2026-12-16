/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 */
package com.penguinds.emu

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import kotlin.math.hypot

@RunWith(AndroidJUnit4::class)
class ScreenLayoutNativeTest {

    @Test
    fun bothScreensAreRenderedForEveryArrangementAndSizing() {
        val layouts = intArrayOf(
            ScreenLayoutOptions.NATURAL,
            ScreenLayoutOptions.VERTICAL,
            ScreenLayoutOptions.HORIZONTAL,
        )
        val sizings = intArrayOf(
            ScreenLayoutOptions.EVEN,
            ScreenLayoutOptions.EMPHASIZE_TOP,
            ScreenLayoutOptions.EMPHASIZE_BOTTOM,
        )
        for (layout in layouts) {
            for (sizing in sizings) {
                setup(layout = layout, sizing = sizing)
                val screens = transforms()
                assertEquals("layout=$layout sizing=$sizing", listOf(0, 1), screens.kinds)
                screens.records.forEach { screen ->
                    val width = hypot(screen.m0, screen.m1) * 256f
                    val height = hypot(screen.m2, screen.m3) * 192f
                    val aspectMultiplier = if (screen.kind == 0) 1f else 1.25f
                    assertEquals(4f / 3f * aspectMultiplier, width / height, 0.01f)
                }
            }
        }

        setup(layout = ScreenLayoutOptions.HYBRID)
        assertEquals(3, transforms().count)
    }

    @Test
    fun nativeTouchCoordinatesRoundTripFloatForEachLayoutAndRotation() {
        val layouts = intArrayOf(
            ScreenLayoutOptions.NATURAL,
            ScreenLayoutOptions.VERTICAL,
            ScreenLayoutOptions.HORIZONTAL,
            ScreenLayoutOptions.HYBRID,
        )
        val sampleX = 37.25f
        val sampleY = 62.75f

        for (layout in layouts) {
            for (rotation in 0..3) {
                for (swapScreens in listOf(false, true)) {
                    setup(layout = layout, rotation = rotation, swapScreens = swapScreens)
                    val bottomTransform = transforms().records.first { it.kind == 1 }
                    val hostX = sampleX * bottomTransform.m0 + sampleY * bottomTransform.m2 + bottomTransform.m4
                    val hostY = sampleX * bottomTransform.m1 + sampleY * bottomTransform.m3 + bottomTransform.m5
                    val mapped = FloatArray(2)

                    assertTrue(
                        "layout=$layout rotation=$rotation swap=$swapScreens",
                        NativeBridge.getTouchCoords(hostX, hostY, false, mapped),
                    )
                    assertEquals("layout=$layout rotation=$rotation x", sampleX, mapped[0], 0.5f)
                    assertEquals("layout=$layout rotation=$rotation y", sampleY, mapped[1], 0.5f)
                }
            }
        }
    }

    @Test
    fun singleScreenDefaultsToTouchScreenAndSwapSelectsUntouchableTopScreen() {
        val sampleX = 37.25f
        val sampleY = 62.75f
        for (rotation in 0..3) {
            setup(layout = ScreenLayoutOptions.SINGLE_SCREEN, rotation = rotation)
            val bottom = transforms()
            assertEquals(listOf(1), bottom.kinds)
            val bottomTransform = bottom.records.single()
            val hostX = sampleX * bottomTransform.m0 + sampleY * bottomTransform.m2 + bottomTransform.m4
            val hostY = sampleX * bottomTransform.m1 + sampleY * bottomTransform.m3 + bottomTransform.m5
            val mapped = FloatArray(2)
            assertTrue(NativeBridge.getTouchCoords(hostX, hostY, false, mapped))
            assertEquals(sampleX, mapped[0], 0.5f)
            assertEquals(sampleY, mapped[1], 0.5f)

            setup(
                layout = ScreenLayoutOptions.SINGLE_SCREEN,
                rotation = rotation,
                swapScreens = true,
            )
            assertEquals(listOf(0), transforms().kinds)
            assertFalse(NativeBridge.getTouchCoords(hostX, hostY, false, mapped))
        }
    }

    private fun setup(
        layout: Int,
        rotation: Int = ScreenLayoutOptions.ROTATION_0,
        sizing: Int = ScreenLayoutOptions.EVEN,
        swapScreens: Boolean = false,
    ) {
        NativeBridge.setupScreenLayout(
            width = 900,
            height = 1200,
            layout = layout,
            rotation = rotation,
            sizing = sizing,
            gapPx = 18,
            integerScale = false,
            swapScreens = swapScreens,
            topAspect = 1f,
            bottomAspect = 1.25f,
        )
    }

    private fun transforms(): TransformSet {
        val packed = requireNotNull(NativeBridge.getScreenTransforms())
        val count = packed[0].toInt()
        val records = (0 until count).map { index ->
            val base = 1 + index * 7
            TransformRecord(
                kind = packed[base].toInt(),
                m0 = packed[base + 1],
                m1 = packed[base + 2],
                m2 = packed[base + 3],
                m3 = packed[base + 4],
                m4 = packed[base + 5],
                m5 = packed[base + 6],
            )
        }
        return TransformSet(count, records.map { it.kind }, records)
    }

    private data class TransformSet(val count: Int, val kinds: List<Int>, val records: List<TransformRecord>)

    private data class TransformRecord(
        val kind: Int,
        val m0: Float,
        val m1: Float,
        val m2: Float,
        val m3: Float,
        val m4: Float,
        val m5: Float,
    )
}
