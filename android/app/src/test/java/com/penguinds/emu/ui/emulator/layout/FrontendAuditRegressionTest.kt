package com.penguinds.emu.ui.emulator.layout

import android.view.KeyEvent
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.penguinds.emu.Buttons
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.TouchControlsLayout
import com.penguinds.emu.ui.emulator.input.DpadInputHandler
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [35])
class FrontendAuditRegressionTest {

    @Test
    fun extremeSmallAndSplitScreenWindowsNeverCrash() {
        val extremeInputs = listOf(
            ControlsLayoutInput(windowWidthPx = 480, windowHeightPx = 560, density = 2f, isLandscape = false),
            ControlsLayoutInput(windowWidthPx = 560, windowHeightPx = 480, density = 2f, isLandscape = true),
            ControlsLayoutInput(windowWidthPx = 320, windowHeightPx = 640, density = 2f, isLandscape = false),
            ControlsLayoutInput(windowWidthPx = 640, windowHeightPx = 320, density = 2f, isLandscape = true),
            ControlsLayoutInput(windowWidthPx = 1080, windowHeightPx = 900, density = 3.5f, isLandscape = true),
            ControlsLayoutInput(
                windowWidthPx = 2520,
                windowHeightPx = 1080,
                density = 2.75f,
                safeSystemInsetsPx = EdgeInsetsPx(left = 96, top = 48, right = 48, bottom = 0),
                gestureInsetsPx = EdgeInsetsPx(left = 64, right = 64, bottom = 72),
                isLandscape = true,
            ),
        )

        extremeInputs.forEach { input ->
            val out = ControlsLayoutCalculator.compute(input)
            assertTrue("Expected controls to exist for $input", out.controls.isNotEmpty())
            assertTrue(out.safeAreaDp.width > 0f && out.safeAreaDp.height > 0f)
            out.controls.values.forEach { ctrl ->
                assertTrue(ctrl.visualRectDp.width.isFinite() && ctrl.visualRectDp.height.isFinite())
                assertTrue(ctrl.touchRectPx.left.isFinite() && ctrl.touchRectPx.top.isFinite())
            }
        }
    }

    @Test
    fun hidingOneShortcutKeepsOtherShortcutsVisible() {
        val out = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = 1080,
                windowHeightPx = 2400,
                density = 3f,
                customPlacements = mapOf(
                    ControlId.BTN_PAUSE to CustomControlPlacement(
                        centerX = 0.5f,
                        centerY = 0.5f,
                        scale = 1f,
                        alpha = 1f,
                        visible = false,
                    ),
                ),
            ),
        )

        assertFalse(ControlId.BTN_PAUSE in out.controls)
        assertTrue(ControlId.BTN_FAST_FORWARD in out.controls)
        assertTrue(ControlId.BTN_SWAP_SCREENS in out.controls)
    }

    @Test
    fun oversizedScaledControlOnNarrowViewportDoesNotCrash() {
        val out = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = 600,
                windowHeightPx = 1000,
                density = 3f,
                buttonScale = 2f,
                customPlacements = mapOf(
                    ControlId.BTN_L to CustomControlPlacement(0.1f, 0.2f, scale = 2f, alpha = 1f, visible = true),
                    ControlId.DPAD to CustomControlPlacement(Float.NaN, Float.POSITIVE_INFINITY, scale = Float.NaN, alpha = 0f, visible = true),
                ),
            ),
        )

        assertTrue(out.controls.containsKey(ControlId.BTN_L))
        assertTrue(out.controls.containsKey(ControlId.DPAD))
        val dpad = out.controls.getValue(ControlId.DPAD)
        assertTrue(dpad.touchRectPx.centerX.isFinite())
        assertTrue(dpad.touchRectPx.centerY.isFinite())
        assertTrue(dpad.alpha >= 0.15f)
    }

    @Test
    fun gestureBottomInsetIsRespectedInSafeArea() {
        val out = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = 1080,
                windowHeightPx = 2400,
                density = 3f,
                safeSystemInsetsPx = EdgeInsetsPx(top = 96, bottom = 0),
                gestureInsetsPx = EdgeInsetsPx(left = 48, right = 48, bottom = 90),
            ),
        )
        assertEquals(770f, out.safeAreaDp.bottom, 0.05f)
    }

    @Test
    fun controlGroupBoundsPxMatchesDpTimesDensity() {
        val out = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(windowWidthPx = 1080, windowHeightPx = 2400, density = 3f),
        )
        val abxy = ControlGroupId.ACTION.members.map(out.controls::getValue)
        val boundsDp = ControlsLayoutCalculator.controlGroupBounds(abxy)
        val boundsPx = ControlsLayoutCalculator.controlGroupBoundsPx(abxy)

        assertEquals(boundsDp.left * out.density, boundsPx.left, 0.05f)
        assertEquals(boundsDp.top * out.density, boundsPx.top, 0.05f)
        assertEquals(boundsDp.right * out.density, boundsPx.right, 0.05f)
        assertEquals(boundsDp.bottom * out.density, boundsPx.bottom, 0.05f)
    }

    @Test
    fun sanitizePlacementsClampsInvalidAndEdgeCoordinates() {
        val sanitized = ControlsLayoutCalculator.sanitizePlacements(
            mapOf(
                ControlId.DPAD to CustomControlPlacement(Float.NaN, -2f, Float.POSITIVE_INFINITY, 0f, true),
                ControlId.BTN_L to CustomControlPlacement(1.5f, 0.99f, 5f, 2f, true),
            ),
        )

        val dpad = sanitized.getValue(ControlId.DPAD)
        assertEquals(0.5f, dpad.centerX, 0.001f)
        assertEquals(0.05f, dpad.centerY, 0.001f)
        assertEquals(1f, dpad.scale, 0.001f)
        assertEquals(0.15f, dpad.alpha, 0.001f)

        val btnL = sanitized.getValue(ControlId.BTN_L)
        assertEquals(0.95f, btnL.centerX, 0.001f)
        assertEquals(0.95f, btnL.centerY, 0.001f)
        assertEquals(2f, btnL.scale, 0.001f)
        assertEquals(1f, btnL.alpha, 0.001f)
    }

    @Test
    fun customPlacementScaleRangeRoundTripsFullCalculatorRange() {
        val placements = mapOf(
            ControlId.DPAD to CustomControlPlacement(0.25f, 0.75f, scale = 0.5f, alpha = 0.6f, visible = true),
            ControlId.BTN_L to CustomControlPlacement(0.15f, 0.5f, scale = 1.9f, alpha = 0.8f, visible = true),
        )
        val reloaded = AppPreferences.deserializeCustomPlacements(
            AppPreferences.serializeCustomPlacements(placements),
        )
        assertEquals(0.5f, reloaded.getValue(ControlId.DPAD).scale, 1e-4f)
        assertEquals(1.9f, reloaded.getValue(ControlId.BTN_L).scale, 1e-4f)
    }

    @Test
    fun dpadDeadzoneClampsSafelyAndIgnoresNaN() {
        val rect = LayoutRect(0f, 0f, 200f, 200f)
        assertEquals(0, DpadInputHandler.computeDirectionMask(110f, 100f, rect, Float.NaN))
        assertEquals(Buttons.RIGHT, DpadInputHandler.computeDirectionMask(115f, 100f, rect, 0.05f))
        assertEquals(0, DpadInputHandler.computeDirectionMask(135f, 100f, rect, 0.99f))
    }

    @Test
    fun preferencesKeepActiveProfileSyncedWithQuickSettersAndFastForwardClear() = runBlocking {
        val app = RuntimeEnvironment.getApplication()
        val prefs = AppPreferences(app)

        prefs.setTouchOpacity(0.72f)
        prefs.setTouchLayout(TouchControlsLayout.COMPACT)
        prefs.setCustomPlacements(false, mapOf(ControlId.DPAD to CustomControlPlacement(0.2f, 0.8f)))

        var cfg = prefs.config.first()
        assertEquals(0.72f, cfg.touchOpacity, 1e-4f)
        assertEquals(TouchControlsLayout.COMPACT, cfg.touchLayout)
        assertEquals(0.2f, cfg.customPlacementsPortrait.getValue(ControlId.DPAD).centerX, 1e-4f)

        prefs.resetCustomPlacements(false)
        cfg = prefs.config.first()
        assertTrue(cfg.customPlacementsPortrait.isEmpty())

        prefs.setKeyMapping(-1, KeyEvent.KEYCODE_BUTTON_R2)
        assertEquals(KeyEvent.KEYCODE_BUTTON_R2, prefs.config.first().keyMappings[-1])

        prefs.setKeyMapping(-1, KeyEvent.KEYCODE_UNKNOWN)
        assertNull(prefs.config.first().keyMappings[-1])
    }
}
