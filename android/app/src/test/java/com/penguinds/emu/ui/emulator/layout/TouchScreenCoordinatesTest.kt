package com.penguinds.emu.ui.emulator.layout

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class TouchScreenCoordinatesTest {
    private fun assertPoint(x: Float, y: Float, actual: TouchScreenCoordinates.Point?) {
        assertEquals(x, actual?.x ?: Float.NaN, 0.001f)
        assertEquals(y, actual?.y ?: Float.NaN, 0.001f)
    }

    @Test
    fun mapsCornersCenterAndMidpointsWithoutIntermediateRounding() {
        val original = LayoutRect(10f, 20f, 266f, 212f)
        assertPoint(1f, 1f, TouchScreenCoordinates.map(11f, 21f, original, false))
        assertPoint(255f, 191f, TouchScreenCoordinates.map(265f, 211f, original, false))
        assertPoint(128f, 96f, TouchScreenCoordinates.map(138f, 116f, original, false))
        assertPoint(128f, 0f, TouchScreenCoordinates.map(138f, 20f, original, false))
        assertPoint(128f, 191f, TouchScreenCoordinates.map(138f, 212f, original, false))
        assertPoint(0f, 96f, TouchScreenCoordinates.map(10f, 116f, original, false))
        assertPoint(255f, 96f, TouchScreenCoordinates.map(266f, 116f, original, false))
        assertNull(TouchScreenCoordinates.map(9f, 20f, original, false))

        val insetAndResized = listOf(0.75f, 1f, 2f).map { scale ->
            LayoutRect(35f, 70f, 35f + 256f * scale, 70f + 192f * scale)
        }
        insetAndResized.forEach { rect ->
            assertPoint(128f, 96f, TouchScreenCoordinates.map(rect.centerX, rect.centerY, rect, false))
            assertPoint(255f, 191f, TouchScreenCoordinates.map(rect.right, rect.bottom, rect, true))
        }

        val swappedBottomScreen = LayoutRect(35f, 70f, 291f, 262f)
        assertPoint(0f, 0f, TouchScreenCoordinates.map(35f, 70f, swappedBottomScreen, false))
        assertPoint(255f, 191f, TouchScreenCoordinates.map(291f, 262f, swappedBottomScreen, false))
    }

    @Test
    fun mapsTheNewTouchScreenRectangleWithGapAndScreenSwapping() {
        for (swapped in listOf(false, true)) {
            val layout = ControlsLayoutCalculator.compute(
                ControlsLayoutInput(
                    windowWidthPx = 720,
                    windowHeightPx = 1640,
                    density = 2f,
                    safeSystemInsetsPx = EdgeInsetsPx(top = 96),
                    gestureInsetsPx = EdgeInsetsPx(bottom = 48),
                    swapScreens = swapped,
                ),
            )
            val top = listOf(layout.topScreenPx, layout.bottomScreenPx).minBy { it.top }
            val bottom = listOf(layout.topScreenPx, layout.bottomScreenPx).maxBy { it.top }
            assertEquals(
                ControlsLayoutCalculator.SCREEN_GAP_DP * layout.density,
                bottom.top - top.bottom,
                0.05f,
            )

            val touchRect = layout.bottomScreenPx
            assertPoint(128f, 96f, TouchScreenCoordinates.map(touchRect.centerX, touchRect.centerY, touchRect, false))
            for (scale in listOf(0.75f, 1f, 2f)) {
                val scaledRect = LayoutRect(
                    touchRect.left * scale,
                    touchRect.top * scale,
                    touchRect.left * scale + touchRect.width * scale,
                    touchRect.top * scale + touchRect.height * scale,
                )
                assertPoint(
                    256f / scaledRect.width * scale,
                    192f / scaledRect.height * scale,
                    TouchScreenCoordinates.map(
                        scaledRect.left + scale,
                        scaledRect.top + scale,
                        scaledRect,
                        false,
                    ),
                )
                assertPoint(
                    (256f - 256f / scaledRect.width * scale).coerceAtMost(255f),
                    (192f - 192f / scaledRect.height * scale).coerceAtMost(191f),
                    TouchScreenCoordinates.map(
                        scaledRect.right - scale,
                        scaledRect.bottom - scale,
                        scaledRect,
                        false,
                    ),
                )
                assertPoint(
                    128f,
                    96f,
                    TouchScreenCoordinates.map(scaledRect.centerX, scaledRect.centerY, scaledRect, false),
                )
            }
        }
    }
}
