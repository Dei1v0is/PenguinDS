package com.penguinds.emu.ui.emulator.layout

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class CustomPlacementsAndSnapTest {

    private val phoneInput = ControlsLayoutInput(
        windowWidthPx = 1080,
        windowHeightPx = 2400,
        density = 2.625f,
        isLandscape = false,
        userScale = 1.0f,
    )

    @Test
    fun snapToGridDp_alignsTo4dpGrid() {
        assertEquals(0f, ControlsLayoutCalculator.snapToGridDp(1.9f, 4f), 0.001f)
        assertEquals(4f, ControlsLayoutCalculator.snapToGridDp(2.1f, 4f), 0.001f)
        assertEquals(16f, ControlsLayoutCalculator.snapToGridDp(15.2f, 4f), 0.001f)
    }

    @Test
    fun clampControlToSafeArea_keepsControlInsideBounds() {
        val layout = ControlsLayoutCalculator.compute(phoneInput)
        val control = layout.controls.getValue(ControlId.BTN_A)
        val outside = moveControl(control, -200f, -200f, layout.density)

        val clamped = ControlsLayoutCalculator.clampControlToSafeArea(outside, layout.safeAreaDp)

        assertTrue(clamped.touchRectDp.isInside(layout.safeAreaDp))
        assertTrue(clamped.visualRectDp.isInside(layout.safeAreaDp))
    }

    @Test
    fun resolveNearestValidPlacement_avoidsOtherControlsAndScreens() {
        val layout = ControlsLayoutCalculator.compute(phoneInput)
        val buttonA = layout.controls.getValue(ControlId.BTN_A)
        val buttonB = layout.controls.getValue(ControlId.BTN_B)
        val overlapping = moveControl(buttonB, buttonA.touchRectDp.centerX, buttonA.touchRectDp.centerY, layout.density)

        val resolved = ControlsLayoutCalculator.resolveNearestValidPlacement(
            candidate = overlapping,
            fallback = buttonB,
            otherControls = layout.controls.values.filter { it.id != ControlId.BTN_B },
            safeAreaDp = layout.safeAreaDp,
            screensDp = listOf(layout.topScreenDp, layout.bottomScreenDp),
            isOverlayMode = layout.isOverlayMode,
        )

        assertTrue(
            ControlsLayoutCalculator.isPlacementValid(
                candidate = resolved,
                otherControls = layout.controls.values.filter { it.id != ControlId.BTN_B },
                safeAreaDp = layout.safeAreaDp,
                screensDp = listOf(layout.topScreenDp, layout.bottomScreenDp),
                isOverlayMode = layout.isOverlayMode,
            ),
        )
        assertTrue(ControlsLayoutCalculator.snapToGridDp(resolved.touchRectDp.centerX) == resolved.touchRectDp.centerX)
        assertTrue(ControlsLayoutCalculator.snapToGridDp(resolved.touchRectDp.centerY) == resolved.touchRectDp.centerY)
    }

    @Test
    fun normalizedCenter_roundTripsWithinSafeArea() {
        val layout = ControlsLayoutCalculator.compute(phoneInput)
        val expectedX = layout.safeAreaDp.centerX
        val expectedY = layout.safeAreaDp.centerY

        val normalized = ControlsLayoutCalculator.normalizedCenter(expectedX, expectedY, layout.safeAreaDp)
        val restored = ControlsLayoutCalculator.denormalizedCenter(normalized.first, normalized.second, layout.safeAreaDp)

        assertEquals(0.5f, normalized.first, 0.001f)
        assertEquals(0.5f, normalized.second, 0.001f)
        assertEquals(expectedX, restored.first, 0.001f)
        assertEquals(expectedY, restored.second, 0.001f)
    }

    @Test
    fun hiddenCustomPlacement_removesControlAndKeepsValidLayout() {
        val out = ControlsLayoutCalculator.compute(
            phoneInput.copy(
                customPlacements = mapOf(
                    ControlId.BTN_SWAP_SCREENS to CustomControlPlacement(
                        normalizedCenterX = 0.5f,
                        normalizedCenterY = 0.5f,
                        scale = 1.0f,
                        hidden = true,
                    ),
                ),
            ),
        )
        assertTrue(out.validationPassed)
        assertFalse(out.controls.containsKey(ControlId.BTN_SWAP_SCREENS))
        assertTrue(out.controls.containsKey(ControlId.DPAD))
    }

    @Test
    fun overlappingCustomPlacementKeepsTheSavedPosition() {
        val placement = CustomControlPlacement(0.5f, 0.5f)
        val out = ControlsLayoutCalculator.compute(
            phoneInput.copy(
                customPlacements = mapOf(
                    ControlId.BTN_L to placement,
                    ControlId.BTN_R to placement,
                ),
            ),
        )
        val buttonL = out.controls.getValue(ControlId.BTN_L)
        val buttonR = out.controls.getValue(ControlId.BTN_R)

        assertEquals(out.safeAreaDp.centerX, buttonL.touchRectDp.centerX, 0.05f)
        assertEquals(out.safeAreaDp.centerY, buttonL.touchRectDp.centerY, 0.05f)
        assertEquals(buttonL.touchRectDp.centerX, buttonR.touchRectDp.centerX, 0.05f)
        assertEquals(buttonL.touchRectDp.centerY, buttonR.touchRectDp.centerY, 0.05f)
    }

    @Test
    fun leftHanded_mirrorsDpadAndActionButtons() {
        val normal = ControlsLayoutCalculator.compute(phoneInput.copy(leftHanded = false))
        val mirrored = ControlsLayoutCalculator.compute(phoneInput.copy(leftHanded = true))
        val dpadNormal = normal.controls.getValue(ControlId.DPAD)
        val dpadMirrored = mirrored.controls.getValue(ControlId.DPAD)
        assertTrue(mirrored.validationPassed)
        assertTrue(dpadNormal.touchRectDp.centerX < normal.safeAreaDp.centerX)
        assertTrue(dpadMirrored.touchRectDp.centerX > mirrored.safeAreaDp.centerX)
    }

    private fun moveControl(control: PlacedControl, centerX: Float, centerY: Float, density: Float): PlacedControl {
        val dx = centerX - control.touchRectDp.centerX
        val dy = centerY - control.touchRectDp.centerY
        val visualRect = control.visualRectDp.translated(dx, dy)
        val touchRect = control.touchRectDp.translated(dx, dy)
        return control.copy(
            visualRectDp = visualRect,
            touchRectDp = touchRect,
            visualRectPx = visualRect.toPx(density),
            touchRectPx = touchRect.toPx(density),
            circleCenterDp = control.circleCenterDp?.let { (x, y) -> (x + dx) to (y + dy) },
        )
    }
}
