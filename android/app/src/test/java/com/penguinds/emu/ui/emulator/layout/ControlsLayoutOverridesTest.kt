package com.penguinds.emu.ui.emulator.layout

import com.penguinds.emu.data.AppPreferences
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.annotation.Config
import kotlin.math.hypot
import kotlin.math.sqrt

@RunWith(AndroidJUnit4::class)
@Config(sdk = [35])
class ControlsLayoutOverridesTest {

    @Test
    fun customPositionIsAppliedWhenLayoutIsRecomputed() {
        val input = landscapeInput()
        val base = ControlsLayoutCalculator.compute(input)
        val id = ControlId.BTN_PAUSE
        val placement = CustomControlPlacement(0.3f, 0.7f)

        val recalculated = ControlsLayoutCalculator.compute(
            input.copy(customPlacements = mapOf(id to placement)),
        )
        val control = recalculated.controls.getValue(id)
        val expectedX = recalculated.safeAreaDp.left + recalculated.safeAreaDp.width * 0.3f
        val expectedY = recalculated.safeAreaDp.top + recalculated.safeAreaDp.height * 0.7f

        assertTrue(base.controls.containsKey(id))
        assertEquals(expectedX, control.touchRectDp.centerX, 0.01f)
        assertEquals(expectedY, control.touchRectDp.centerY, 0.01f)
    }

    @Test
    fun selectAndStartPlacementsCanBeRestoredIndependently() {
        val input = landscapeInput()
        val base = ControlsLayoutCalculator.compute(input)
        val select = base.controls.getValue(ControlId.BTN_SELECT).touchRectDp.centerX to
            base.controls.getValue(ControlId.BTN_SELECT).touchRectDp.centerY
        val start = base.controls.getValue(ControlId.BTN_START).touchRectDp.centerX to
            base.controls.getValue(ControlId.BTN_START).touchRectDp.centerY
        val output = ControlsLayoutCalculator.compute(
            input.copy(
                customPlacements = mapOf(
                    ControlId.BTN_SELECT to CustomControlPlacement(
                        ControlsLayoutCalculator.normalizedCenter(select.first, select.second, base.safeAreaDp).first,
                        ControlsLayoutCalculator.normalizedCenter(select.first, select.second, base.safeAreaDp).second,
                    ),
                    ControlId.BTN_START to CustomControlPlacement(
                        ControlsLayoutCalculator.normalizedCenter(start.first, start.second, base.safeAreaDp).first,
                        ControlsLayoutCalculator.normalizedCenter(start.first, start.second, base.safeAreaDp).second,
                    ),
                ),
            ),
        )

        assertEquals(select.first, output.controls.getValue(ControlId.BTN_SELECT).touchRectDp.centerX, 0.01f)
        assertEquals(start.second, output.controls.getValue(ControlId.BTN_START).touchRectDp.centerY, 0.01f)
    }

    @Test
    fun serializedPlacementCanBeReloadedAndRecomputed() {
        val input = landscapeInput()
        val id = ControlId.BTN_PAUSE
        val placements = mapOf(
            id to ControlPlacement(centerX = 0.1234567f, centerY = 0.7654321f, scale = 1.1f, alpha = 0.4242424f, visible = true),
        )

        val reloaded = AppPreferences.deserializeCustomPlacements(
            AppPreferences.serializeCustomPlacements(placements),
        )
        val output = ControlsLayoutCalculator.compute(input.copy(customPlacements = reloaded))
        val control = output.controls.getValue(id)

        assertEquals(0.1234567f, reloaded.getValue(id).centerX, 1e-4f)
        assertEquals(0.7654321f, reloaded.getValue(id).centerY, 1e-4f)
        assertEquals(1.1f, reloaded.getValue(id).scale, 1e-4f)
        assertEquals(0.4242424f, reloaded.getValue(id).alpha, 1e-4f)
        assertEquals(0.4242424f, control.alpha, 1e-4f)
        assertTrue(reloaded.getValue(id).visible)
        assertEquals(
            reloaded.getValue(id).centerX,
            ControlsLayoutCalculator.normalizedCenter(
                control.touchRectDp.centerX,
                control.touchRectDp.centerY,
                output.safeAreaDp,
            ).first,
            1e-4f,
        )
    }

    @Test
    fun legacyPlacementWithoutVersionRetainsNormalizedCoordinates() {
        val restored = AppPreferences.deserializeCustomPlacements(
            """{"BTN_PAUSE":{"nx":0.23,"ny":0.81,"s":1.1,"h":false}}""",
        )

        assertEquals(0.23f, restored.getValue(ControlId.BTN_PAUSE).normalizedCenterX, 0.001f)
        assertEquals(0.81f, restored.getValue(ControlId.BTN_PAUSE).normalizedCenterY, 0.001f)
        assertEquals(1.1f, restored.getValue(ControlId.BTN_PAUSE).scale, 0.001f)
        assertTrue(restored.getValue(ControlId.BTN_PAUSE).visible)
    }

    @Test
    fun customOpacityAppliesToEveryControlInAGroup() {
        val group = ControlGroupId.ACTION
        val custom = CustomControlPlacement(
            centerX = 0.3f,
            centerY = 0.7f,
            scale = 1f,
            alpha = 0.37f,
            visible = true,
        )
        val output = ControlsLayoutCalculator.compute(
            landscapeInput().copy(customPlacements = mapOf(group.placementKey to custom)),
        )

        group.members.forEach { id ->
            assertEquals(0.37f, output.controls.getValue(id).alpha, 0.001f)
        }
    }

    @Test
    fun individualActionControlScaleDoesNotResizeItsSiblings() {
        val input = landscapeInput()
        val base = ControlsLayoutCalculator.compute(input)
        val actionGroup = ControlGroupId.ACTION
        val anchor = base.controls.getValue(actionGroup.placementKey)
        val anchorCenter = ControlsLayoutCalculator.normalizedCenter(
            anchor.touchRectDp.centerX,
            anchor.touchRectDp.centerY,
            base.safeAreaDp,
        )
        val placements = mapOf(
            actionGroup.placementKey to CustomControlPlacement(anchorCenter.first, anchorCenter.second, scale = 1.2f),
            ControlId.BTN_B to CustomControlPlacement(anchorCenter.first, anchorCenter.second, scale = 1f),
        )

        val output = ControlsLayoutCalculator.compute(input.copy(customPlacements = placements))

        assertEquals(base.controls.getValue(ControlId.BTN_A).circleVisualRadiusDp * 1.2f,
            output.controls.getValue(ControlId.BTN_A).circleVisualRadiusDp, 0.05f)
        actionGroup.members.filterNot { it == actionGroup.placementKey }.forEach { id ->
            assertEquals(base.controls.getValue(id).circleVisualRadiusDp,
                output.controls.getValue(id).circleVisualRadiusDp, 0.05f)
        }
        assertTrue(output.validationPassed)
    }

    @Test
    fun combinedButtonScalesChangeControlsWithoutChangingScreens() {
        val input = landscapeInput()
        val base = ControlsLayoutCalculator.compute(input)
        val actionGroup = ControlGroupId.ACTION
        val individualScales = actionGroup.members.associateWith { 1.5f } + (ControlId.DPAD to 1.5f)

        val scaled = ControlsLayoutCalculator.compute(
            input.copy(buttonScale = 1.2f, componentScales = individualScales),
        )

        assertEquals(base.topScreenDp, scaled.topScreenDp)
        assertEquals(base.bottomScreenDp, scaled.bottomScreenDp)
        assertEquals(
            base.controls.getValue(ControlId.DPAD).visualRectDp.width * 1.8f,
            scaled.controls.getValue(ControlId.DPAD).visualRectDp.width,
            0.1f,
        )
        actionGroup.members.forEach { id ->
            assertEquals(
                base.controls.getValue(id).circleVisualRadiusDp * 1.8f,
                scaled.controls.getValue(id).circleVisualRadiusDp,
                0.1f,
            )
        }
        assertEquals(
            base.controls.getValue(ControlId.BTN_PAUSE).circleVisualRadiusDp * 1.2f,
            scaled.controls.getValue(ControlId.BTN_PAUSE).circleVisualRadiusDp,
            0.1f,
        )
    }

    @Test
    fun hiddenControlsAreRemovedFromTheRenderedAndInteractiveLayout() {
        val output = ControlsLayoutCalculator.compute(landscapeInput())
        val hidden = output.withoutControls(setOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD))

        assertTrue(ControlId.BTN_PAUSE !in hidden.controls)
        assertTrue(ControlId.BTN_FAST_FORWARD !in hidden.controls)
        assertTrue(ControlId.BTN_SWAP_SCREENS in hidden.controls)
    }

    @Test
    fun controlsCanExplicitlyOverlayScreens() {
        val output = ControlsLayoutCalculator.compute(
            landscapeInput().copy(controlsOverlay = true),
        )

        assertTrue(output.isOverlayMode)
        assertTrue(output.validationPassed)
    }

    @Test
    fun orientationRoundTripPreservesNormalizedPlacement() {
        val placement = CustomControlPlacement(0.3f, 0.7f)
        val portrait = portraitInput().copy(customPlacements = mapOf(ControlId.BTN_PAUSE to placement))
        val landscape = landscapeInput().copy(customPlacements = mapOf(ControlId.BTN_PAUSE to placement))

        val firstPortrait = ControlsLayoutCalculator.compute(portrait)
        ControlsLayoutCalculator.compute(landscape)
        val secondPortrait = ControlsLayoutCalculator.compute(portrait)
        val firstCenter = firstPortrait.controls.getValue(ControlId.BTN_PAUSE).touchRectDp.centerX to
            firstPortrait.controls.getValue(ControlId.BTN_PAUSE).touchRectDp.centerY
        val secondCenter = secondPortrait.controls.getValue(ControlId.BTN_PAUSE).touchRectDp.centerX to
            secondPortrait.controls.getValue(ControlId.BTN_PAUSE).touchRectDp.centerY

        assertEquals(firstCenter.first, secondCenter.first, 0.01f)
        assertEquals(firstCenter.second, secondCenter.second, 0.01f)
    }

    @Test
    fun edgePlacementSurvivesSerializationAndRecomputation() {
        val input = landscapeInput()
        val id = ControlId.BTN_PAUSE
        val first = ControlsLayoutCalculator.compute(
            input.copy(customPlacements = mapOf(id to CustomControlPlacement(0f, 0f))),
        )
        val firstControl = first.controls.getValue(id)
        val savedCenter = ControlsLayoutCalculator.normalizedCenter(
            firstControl.touchRectDp.centerX,
            firstControl.touchRectDp.centerY,
            first.safeAreaDp,
        )
        val reloaded = AppPreferences.deserializeCustomPlacements(
            AppPreferences.serializeCustomPlacements(mapOf(id to CustomControlPlacement(savedCenter.first, savedCenter.second))),
        )
        val second = ControlsLayoutCalculator.compute(input.copy(customPlacements = reloaded))
        val secondControl = second.controls.getValue(id)

        assertEquals(firstControl.touchRectDp.centerX, secondControl.touchRectDp.centerX, 1e-4f)
        assertEquals(firstControl.touchRectDp.centerY, secondControl.touchRectDp.centerY, 1e-4f)
    }

    @Test
    fun overlappingDropResolvesToNearestValidPositionInsteadOfOriginal() {
        val layout = ControlsLayoutCalculator.compute(landscapeInput())
        val dragged = layout.controls.getValue(ControlId.BTN_A)
        val other = layout.controls.getValue(ControlId.DPAD)
        val targetCenterX = other.touchRectDp.centerX
        val targetCenterY = other.touchRectDp.centerY
        val candidate = dragged.copy(
            visualRectDp = dragged.visualRectDp.translated(
                targetCenterX - dragged.touchRectDp.centerX,
                targetCenterY - dragged.touchRectDp.centerY,
            ),
            touchRectDp = dragged.touchRectDp.translated(
                targetCenterX - dragged.touchRectDp.centerX,
                targetCenterY - dragged.touchRectDp.centerY,
            ),
            circleCenterDp = targetCenterX to targetCenterY,
        )
        val others = layout.controls.values.filter { it.id != dragged.id }
        val resolved = ControlsLayoutCalculator.resolveNearestValidPlacement(
            candidate = candidate,
            fallback = dragged,
            otherControls = others,
            safeAreaDp = layout.safeAreaDp,
            screensDp = listOf(layout.topScreenDp, layout.bottomScreenDp),
            isOverlayMode = layout.isOverlayMode,
        )

        val originalDistance = hypot(
            resolved.touchRectDp.centerX - dragged.touchRectDp.centerX,
            resolved.touchRectDp.centerY - dragged.touchRectDp.centerY,
        )
        val droppedDistance = hypot(
            resolved.touchRectDp.centerX - candidate.touchRectDp.centerX,
            resolved.touchRectDp.centerY - candidate.touchRectDp.centerY,
        )
        assertNotEquals(dragged.touchRectDp.centerX, resolved.touchRectDp.centerX, 0.01f)
        assertTrue(
            "resolved=$resolved original=$dragged candidate=$candidate",
            droppedDistance < originalDistance,
        )
        assertTrue(
            "resolved placement must be valid",
            ControlsLayoutCalculator.isPlacementValid(
                candidate = resolved,
                otherControls = others,
                safeAreaDp = layout.safeAreaDp,
                screensDp = listOf(layout.topScreenDp, layout.bottomScreenDp),
                isOverlayMode = layout.isOverlayMode,
            ),
        )
    }

    @Test
    fun actionButtonsMoveAndScaleAsOneDiamondPlacement() {
        val input = landscapeInput()
        val base = ControlsLayoutCalculator.compute(input)
        val actionGroup = ControlGroupId.ACTION
        val groupControls = actionGroup.members.associateWith(base.controls::getValue)
        val baseBounds = ControlsLayoutCalculator.controlGroupBounds(groupControls.values)
        val custom = CustomControlPlacement(0.3f, 0.7f, scale = 1.1f)

        val output = ControlsLayoutCalculator.compute(
            input.copy(customPlacements = mapOf(actionGroup.placementKey to custom)),
        )
        val moved = actionGroup.members.associateWith(output.controls::getValue)
        val movedBounds = ControlsLayoutCalculator.controlGroupBounds(moved.values)
        val a = moved.getValue(ControlId.BTN_A)
        val c = a.touchRectDp.centerX - movedBounds.centerX
        val radius = a.circleTouchRadiusDp
        val persisted = AppPreferences.deserializeCustomPlacements(
            AppPreferences.serializeCustomPlacements(mapOf(actionGroup.placementKey to custom)),
        )

        assertTrue(c >= (2f * radius + 8f) / sqrt(2f) - 0.05f)
        assertEquals(1, persisted.size)
        assertEquals(custom, persisted.getValue(actionGroup.placementKey))
        assertEquals(
            (base.controls.getValue(ControlId.BTN_A).circleVisualRadiusDp * 1.1f),
            a.circleVisualRadiusDp,
            0.05f,
        )
        assertTrue(baseBounds.width > 0f && movedBounds.width > 0f)
    }

    @Test
    fun menuAndShortcutControlsShareOnePlacementEach() {
        val input = landscapeInput()
        for (group in listOf(ControlGroupId.MENU, ControlGroupId.SHORTCUTS)) {
            val placement = CustomControlPlacement(0.3f, 0.7f, scale = 1.15f)
            val output = ControlsLayoutCalculator.compute(
                input.copy(customPlacements = mapOf(group.placementKey to placement)),
            )
            val controls = group.members.mapNotNull(output.controls::get)
            val bounds = ControlsLayoutCalculator.controlGroupBounds(controls)
            val serialized = AppPreferences.deserializeCustomPlacements(
                AppPreferences.serializeCustomPlacements(mapOf(group.placementKey to placement)),
            )

            assertEquals(group.members.size, controls.size)
            assertEquals(1, serialized.size)
            assertTrue(bounds.isInside(output.safeAreaDp, eps = 0.05f))
            val anchor = output.controls.getValue(group.placementKey)
            assertEquals(
                output.safeAreaDp.left + output.safeAreaDp.width * 0.3f,
                anchor.touchRectDp.centerX,
                0.3f,
            )
            assertEquals(
                output.safeAreaDp.top + output.safeAreaDp.height * 0.7f,
                anchor.touchRectDp.centerY,
                0.3f,
            )
        }
    }

    private fun portraitInput() = ControlsLayoutInput(
        windowWidthPx = 1200,
        windowHeightPx = 2400,
        density = 2f,
        isLandscape = false,
    )

    private fun landscapeInput() = ControlsLayoutInput(
        windowWidthPx = 1200,
        windowHeightPx = 800,
        density = 2f,
        isLandscape = true,
    )
}
