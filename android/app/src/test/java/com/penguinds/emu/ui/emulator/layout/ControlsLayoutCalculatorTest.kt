package com.penguinds.emu.ui.emulator.layout

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.junit.runners.Parameterized
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

@RunWith(Parameterized::class)
class ControlsLayoutCalculatorTest(
    private val caseName: String,
    private val input: ControlsLayoutInput,
) {

    @Test
    fun layoutSatisfiesAllInvariants() {
        val out = ControlsLayoutCalculator.compute(input)
        val outAgain = ControlsLayoutCalculator.compute(input)

        // (6) Resultado determinista
        assertEquals("[$caseName] Determinism failed", out, outAgain)
        assertTrue("[$caseName] Internal validation failed", out.validationPassed)

        // Al menos los controles esenciales siempre deben estar colocados
        val required = listOf(
            ControlId.DPAD,
            ControlId.BTN_A,
            ControlId.BTN_B,
            ControlId.BTN_X,
            ControlId.BTN_Y,
            ControlId.BTN_L,
            ControlId.BTN_R,
            ControlId.BTN_START,
            ControlId.BTN_SELECT,
            ControlId.BTN_PAUSE,
            ControlId.BTN_FAST_FORWARD,
            ControlId.BTN_SWAP_SCREENS,
        )
        for (id in required) {
            assertTrue("[$caseName] Missing required control $id", out.controls.containsKey(id))
        }

        // (1) Pantallas y controles dentro de la zona segura
        assertTrue(
            "[$caseName] topScreen ${out.topScreenDp} outside safeArea ${out.safeAreaDp}",
            out.topScreenDp.isInside(out.safeAreaDp),
        )
        assertTrue(
            "[$caseName] bottomScreen ${out.bottomScreenDp} outside safeArea ${out.safeAreaDp}",
            out.bottomScreenDp.isInside(out.safeAreaDp),
        )

        // (4) Pantallas con relación exacta 4:3 (256:192) y sin solaparse entre sí
        val expectedRatio = 256f / 192f
        val topRatio = out.topScreenDp.width / out.topScreenDp.height
        val botRatio = out.bottomScreenDp.width / out.bottomScreenDp.height
        assertTrue("[$caseName] topScreen ratio $topRatio != $expectedRatio", abs(topRatio - expectedRatio) < 0.01f)
        assertTrue("[$caseName] bottomScreen ratio $botRatio != $expectedRatio", abs(botRatio - expectedRatio) < 0.01f)
        assertTrue(
            "[$caseName] topScreen and bottomScreen overlap",
            out.topScreenDp.signedGapTo(out.bottomScreenDp) >= -0.05f,
        )
        val orderedScreens = if (input.isLandscape) {
            listOf(out.topScreenDp, out.bottomScreenDp).sortedBy { it.left }
        } else {
            listOf(out.topScreenDp, out.bottomScreenDp).sortedBy { it.top }
        }
        val screenGap = if (input.isLandscape) {
            orderedScreens[1].left - orderedScreens[0].right
        } else {
            orderedScreens[1].top - orderedScreens[0].bottom
        }
        assertEquals(
            "[$caseName] SCREEN_GAP_DP was not applied",
            ControlsLayoutCalculator.SCREEN_GAP_DP,
            screenGap,
            0.05f,
        )
        assertTrue(
            "[$caseName] safeArea leaves less than the required bottom margin",
            out.safeAreaDp.bottom <= input.windowHeightPx / input.density -
                ControlsLayoutCalculator.MIN_BOTTOM_MARGIN_DP + 0.05f,
        )

        val placed = out.controls.values.toList()
        for (ctrl in placed) {
            // (1) Control dentro de la zona segura
            assertTrue(
                "[$caseName] ${ctrl.id} visualRect ${ctrl.visualRectDp} outside safeArea ${out.safeAreaDp}",
                ctrl.visualRectDp.isInside(out.safeAreaDp),
            )
            assertTrue(
                "[$caseName] ${ctrl.id} touchRect ${ctrl.touchRectDp} outside safeArea ${out.safeAreaDp}",
                ctrl.touchRectDp.isInside(out.safeAreaDp),
            )

            // (3) Objetivo táctil >= 48dp
            val minTouch = if (ctrl.shape == ControlShape.ICON) {
                ControlsLayoutCalculator.MIN_ACTION_TOUCH_DP
            } else {
                ControlsLayoutCalculator.MIN_TOUCH_DP
            }
            assertTrue(
                "[$caseName] ${ctrl.id} touch width ${ctrl.touchRectDp.width} < ${minTouch}dp",
                ctrl.touchRectDp.width >= minTouch - 0.05f,
            )
            assertTrue(
                "[$caseName] ${ctrl.id} touch height ${ctrl.touchRectDp.height} < ${minTouch}dp",
                ctrl.touchRectDp.height >= minTouch - 0.05f,
            )

            // (5) Controles no tapan pantallas salvo en modo overlay explícito
            if (!out.isOverlayMode) {
                assertTrue(
                    "[$caseName] ${ctrl.id} overlaps topScreen in non-overlay mode",
                    ctrl.touchRectDp.signedGapTo(out.topScreenDp) >= -0.05f,
                )
                assertTrue(
                    "[$caseName] ${ctrl.id} overlaps bottomScreen in non-overlay mode",
                    ctrl.touchRectDp.signedGapTo(out.bottomScreenDp) >= -0.05f,
                )
            }
        }

        // (2) Cero solapamientos, separación >= 8dp entre cualquier par de controles
        for (i in placed.indices) {
            for (j in i + 1 until placed.size) {
                val a = placed[i]
                val b = placed[j]
                val gap = gapBetween(a, b)
                assertTrue(
                    "[$caseName] Overlap/small gap ($gap dp) between ${a.id} and ${b.id}",
                    gap >= 8f - 0.05f,
                )
            }
        }

        // Verificar que en vertical nunca se solapan controles con pantallas
        if (!input.isLandscape) {
            assertFalse(
                "[$caseName] Portrait full-screen layout unexpectedly entered overlay mode",
                out.isOverlayMode,
            )
        }

        // Verificar que en tablets el tamaño de los controles no crece más allá del límite 1.25x
        val winMinDp = min(input.windowWidthPx, input.windowHeightPx) / input.density
        if (winMinDp >= 600f) {
            val dpad = out.controls.getValue(ControlId.DPAD)
            assertTrue(
                "[$caseName] Tablet DPAD ${dpad.visualRectDp.width} exceeds max 210dp",
                dpad.visualRectDp.width <= 168f * 1.25f + 0.1f,
            )
        }
    }

    @Test
    fun customPlacementRejectionCheckWorks() {
        val out = ControlsLayoutCalculator.compute(input)
        val a = out.controls.getValue(ControlId.BTN_A)
        val b = out.controls.getValue(ControlId.BTN_B)

        // Mover A encima de B debe ser rechazado
        val overlappingA = a.copy(
            visualRectDp = b.visualRectDp,
            touchRectDp = b.touchRectDp,
            circleCenterDp = b.circleCenterDp,
        )
        assertFalse(
            "[$caseName] Overlapping custom placement must be rejected",
            ControlsLayoutCalculator.isPlacementValid(
                candidate = overlappingA,
                otherControls = out.controls.values,
                safeAreaDp = out.safeAreaDp,
                screensDp = listOf(out.topScreenDp, out.bottomScreenDp),
                isOverlayMode = out.isOverlayMode,
            ),
        )

        // Mover A fuera de safeArea debe ser rechazado
        val outsideA = a.copy(
            visualRectDp = a.visualRectDp.translated(-1000f, 0f),
            touchRectDp = a.touchRectDp.translated(-1000f, 0f),
            circleCenterDp = a.circleCenterDp?.let { (x, y) -> (x - 1000f) to y },
        )
        assertFalse(
            "[$caseName] Out-of-bounds custom placement must be rejected",
            ControlsLayoutCalculator.isPlacementValid(
                candidate = outsideA,
                otherControls = out.controls.values,
                safeAreaDp = out.safeAreaDp,
                screensDp = listOf(out.topScreenDp, out.bottomScreenDp),
                isOverlayMode = out.isOverlayMode,
            ),
        )
    }

    @Test
    fun portraitDefaultUsesWideScreensAndKeepsActionButtonsCenteredBetweenLR() {
        val input = ControlsLayoutInput(
            windowWidthPx = 1080,
            windowHeightPx = 2400,
            density = 3f,
            safeSystemInsetsPx = EdgeInsetsPx(top = 72, bottom = 72),
            gestureInsetsPx = EdgeInsetsPx(left = 24, right = 24, bottom = 24),
        )
        val out = ControlsLayoutCalculator.compute(input)
        val icons = listOf(
            out.controls.getValue(ControlId.BTN_PAUSE),
            out.controls.getValue(ControlId.BTN_FAST_FORWARD),
            out.controls.getValue(ControlId.BTN_SWAP_SCREENS),
        )

        assertTrue(out.topScreenDp.width / (input.windowWidthPx / input.density) >= 0.90f)
        assertEquals(icons[0].touchRectDp.width, icons[1].touchRectDp.width, 0.01f)
        assertEquals(icons[1].touchRectDp.width, icons[2].touchRectDp.width, 0.01f)
        assertEquals(icons[0].touchRectDp.centerY, icons[1].touchRectDp.centerY, 0.01f)
        assertEquals(icons[1].touchRectDp.centerY, icons[2].touchRectDp.centerY, 0.01f)
        assertEquals(
            ControlsLayoutCalculator.MIN_ACTION_GAP_DP,
            icons[1].touchRectDp.left - icons[0].touchRectDp.right,
            0.05f,
        )
        assertEquals(
            ControlsLayoutCalculator.MIN_ACTION_GAP_DP,
            icons[2].touchRectDp.left - icons[1].touchRectDp.right,
            0.05f,
        )
        assertTrue(
            icons.first().touchRectDp.left -
                out.controls.getValue(ControlId.BTN_L).touchRectDp.right >=
                ControlsLayoutCalculator.MIN_GROUP_GAP_DP - 0.05f,
        )
        assertTrue(
            out.controls.getValue(ControlId.BTN_R).touchRectDp.left -
                icons.last().touchRectDp.right >=
                ControlsLayoutCalculator.MIN_GROUP_GAP_DP - 0.05f,
        )
        assertTrue(
            out.controls.getValue(ControlId.BTN_L).touchRectDp.signedGapTo(out.bottomScreenDp) >=
                ControlsLayoutCalculator.MIN_GROUP_GAP_DP - 0.05f,
        )
        assertTrue(
            out.controls.getValue(ControlId.BTN_R).touchRectDp.signedGapTo(out.bottomScreenDp) >=
                ControlsLayoutCalculator.MIN_GROUP_GAP_DP - 0.05f,
        )
        assertEquals(72f, out.topScreenPx.top, 0.05f)
        assertEquals(
            ControlsLayoutCalculator.SCREEN_GAP_DP * input.density,
            out.bottomScreenPx.top - out.topScreenPx.bottom,
            0.05f,
        )
        assertTrue(
            out.controls.values.maxOf { it.touchRectPx.bottom } <=
                input.windowHeightPx - ControlsLayoutCalculator.MIN_BOTTOM_MARGIN_DP * input.density + 0.05f,
        )
    }

    @Test
    fun landscapeDefaultKeepsScreensAndControlsSeparate() {
        val out = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = 2400,
                windowHeightPx = 1080,
                density = 3f,
                safeSystemInsetsPx = EdgeInsetsPx(left = 72, bottom = 72),
                gestureInsetsPx = EdgeInsetsPx(left = 24, right = 24, bottom = 24),
                isLandscape = true,
            ),
        )

        assertFalse(out.isOverlayMode)
        assertTrue(out.validationPassed)
        assertEquals(out.topScreenDp.width, out.bottomScreenDp.width, 0.01f)
        assertEquals(out.topScreenDp.height, out.bottomScreenDp.height, 0.01f)
        assertEquals(out.topScreenDp.width / out.topScreenDp.height, 256f / 192f, 0.01f)
        for (control in out.controls.values) {
            assertTrue(control.touchRectDp.signedGapTo(out.topScreenDp) >= -0.05f)
            assertTrue(control.touchRectDp.signedGapTo(out.bottomScreenDp) >= -0.05f)
        }
    }

    private fun gapBetween(a: PlacedControl, b: PlacedControl): Float {
        if (a.shape == ControlShape.CIRCLE && b.shape == ControlShape.CIRCLE) {
            val ca = a.circleCenterDp!!
            val cb = b.circleCenterDp!!
            return hypot(ca.first - cb.first, ca.second - cb.second) - a.circleTouchRadiusDp - b.circleTouchRadiusDp
        }
        if (a.shape == ControlShape.CIRCLE) {
            return circleToRectGap(a.circleCenterDp!!, a.circleTouchRadiusDp, b.touchRectDp)
        }
        if (b.shape == ControlShape.CIRCLE) {
            return circleToRectGap(b.circleCenterDp!!, b.circleTouchRadiusDp, a.touchRectDp)
        }
        return a.touchRectDp.signedGapTo(b.touchRectDp)
    }

    private fun circleToRectGap(center: Pair<Float, Float>, radius: Float, rect: LayoutRect): Float {
        val closestX = center.first.coerceIn(rect.left, rect.right)
        val closestY = center.second.coerceIn(rect.top, rect.bottom)
        return hypot(center.first - closestX, center.second - closestY) - radius
    }

    companion object {
        private data class DeviceProfile(
            val name: String,
            val widthPx: Int,
            val heightPx: Int,
            val density: Float,
        )

        private enum class InsetVariant {
            NONE,
            CUTOUT_AND_BARS,
            CUTOUT_AND_GESTURES,
        }

        @JvmStatic
        @Parameterized.Parameters(name = "{0}")
        fun data(): Collection<Array<Any>> {
            val profiles = listOf(
                DeviceProfile("320x480dp", 640, 960, 2.0f),
                DeviceProfile("360x640dp", 720, 1280, 2.0f),
                DeviceProfile("360x800dp", 1080, 2400, 3.0f),
                DeviceProfile("393x851dp", 1080, 2340, 2.75f),
                DeviceProfile("411x891dp", 1080, 2340, 2.625f),
                DeviceProfile("412x915dp", 1080, 2400, 2.62f),
                DeviceProfile("PovaNeo2_720x1640px_2x", 720, 1640, 2.0f),
                DeviceProfile("PovaNeo2_720x1640px_MaxDisplay", 720, 1640, 2.5f),
                DeviceProfile("Tablet_768x1024dp", 1536, 2048, 2.0f),
                DeviceProfile("Tablet_800x1280dp", 1600, 2560, 2.0f),
                DeviceProfile("Foldable_673x841dp", 1346, 1682, 2.0f),
                DeviceProfile("Foldable_884x1104dp", 1768, 2208, 2.0f),
            )

            val cases = ArrayList<Array<Any>>()
            for (p in profiles) {
                for (landscape in listOf(false, true)) {
                    val wPx = if (landscape) max(p.widthPx, p.heightPx) else min(p.widthPx, p.heightPx)
                    val hPx = if (landscape) min(p.widthPx, p.heightPx) else max(p.widthPx, p.heightPx)

                    for (insetVar in InsetVariant.entries) {
                        val (sysPx, gestPx) = insetsFor(insetVar, p.density, landscape)
                        for (userScale in listOf(1.0f, 1.40f)) {
                            val label = "${p.name}_${if (landscape) "land" else "port"}_${insetVar.name}_s$userScale"
                            cases += arrayOf(
                                label,
                                ControlsLayoutInput(
                                    windowWidthPx = wPx,
                                    windowHeightPx = hPx,
                                    density = p.density,
                                    safeSystemInsetsPx = sysPx,
                                    gestureInsetsPx = gestPx,
                                    isLandscape = landscape,
                                    userScale = userScale,
                                    leftHanded = (insetVar == InsetVariant.CUTOUT_AND_GESTURES && userScale > 1.0f),
                                    swapScreens = (insetVar == InsetVariant.CUTOUT_AND_BARS && landscape),
                                ),
                            )
                        }
                    }
                }
            }
            return cases
        }

        private fun insetsFor(
            variant: InsetVariant,
            density: Float,
            landscape: Boolean,
        ): Pair<EdgeInsetsPx, EdgeInsetsPx> {
            fun dp(v: Float): Int = (v * density).roundToInt()
            return when (variant) {
                InsetVariant.NONE -> EdgeInsetsPx() to EdgeInsetsPx()
                InsetVariant.CUTOUT_AND_BARS -> {
                    val sys = if (landscape) {
                        EdgeInsetsPx(left = dp(32f), top = dp(24f), right = dp(0f))
                    } else {
                        EdgeInsetsPx(left = dp(0f), top = dp(32f), right = dp(0f))
                    }
                    sys to EdgeInsetsPx()
                }
                InsetVariant.CUTOUT_AND_GESTURES -> {
                    val sys = if (landscape) {
                        EdgeInsetsPx(left = dp(32f), top = dp(24f), right = dp(0f))
                    } else {
                        EdgeInsetsPx(left = dp(0f), top = dp(32f), right = dp(0f))
                    }
                    val gest = EdgeInsetsPx(left = dp(24f), top = dp(0f), right = dp(24f), bottom = dp(24f))
                    sys to gest
                }
            }
        }
    }
}
