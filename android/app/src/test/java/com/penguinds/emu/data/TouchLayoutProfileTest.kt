package com.penguinds.emu.data

import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import androidx.test.ext.junit.runners.AndroidJUnit4
import org.robolectric.annotation.Config

@RunWith(AndroidJUnit4::class)
@Config(sdk = [35])
class TouchLayoutProfileTest {

    @Test
    fun resetToDefaultsRestoresAllControlPlacementsWithoutRemovingComponents() {
        val profile = TouchLayoutProfile.newCustom("custom", "Diseño").copy(
            orientation = ControlLayoutOrientation.LANDSCAPE,
            opacity = 0.25f,
            buttonScale = 1.6f,
            componentScalesPortrait = mapOf(ControlId.DPAD to 1.5f),
            componentScalesLandscape = mapOf(ControlId.BTN_A to 1.25f),
            components = setOf(ControlId.DPAD, ControlId.BTN_A, ControlId.BTN_L),
            portraitPlacements = mapOf(
                ControlId.DPAD to CustomControlPlacement(
                    centerX = 0.9f,
                    centerY = 0.8f,
                    scale = 1.4f,
                    alpha = 0.2f,
                    visible = true,
                ),
            ),
            landscapePlacements = mapOf(
                ControlId.BTN_A to CustomControlPlacement(
                    centerX = 0.1f,
                    centerY = 0.2f,
                    scale = 1.3f,
                    alpha = 0.3f,
                    visible = true,
                ),
            ),
        )

        val reset = profile.resetToDefaults()

        assertEquals(TouchLayoutProfile.DEFAULT_COMPONENTS, reset.components)
        assertEquals(ControlLayoutOrientation.FOLLOW_SYSTEM, reset.orientation)
        assertEquals(TouchControlsLayout.STANDARD, reset.preset)
        assertEquals(0.45f, reset.opacity, 0f)
        assertEquals(1f, reset.buttonScale, 0f)
        assertTrue(reset.portraitPlacements.isEmpty())
        assertTrue(reset.landscapePlacements.isEmpty())
        assertTrue(reset.componentScalesPortrait.isEmpty())
        assertTrue(reset.componentScalesLandscape.isEmpty())
        assertTrue(reset.hiddenControls.isEmpty())
    }

    @Test
    fun hiddenExtraControlsRoundTripAndLegacyLayoutsShowAllExtras() {
        val profile = TouchLayoutProfile.newCustom("hidden", "Ocultos").copy(
            hiddenControls = setOf(ControlId.BTN_SELECT, ControlId.BTN_START),
            portraitPlacements = mapOf(
                ControlId.BTN_START to CustomControlPlacement(0.3f, 0.4f),
                ControlId.BTN_SELECT to CustomControlPlacement(0.7f, 0.6f),
            ),
        )
        val decoded = AppPreferences.deserializeTouchLayoutProfiles(
            AppPreferences.serializeTouchLayoutProfiles(listOf(profile)),
        ).single()

        assertEquals(profile.hiddenControls, decoded.hiddenControls)
        assertEquals(profile.portraitPlacements, decoded.portraitPlacements)
        val legacy = AppPreferences.deserializeTouchLayoutProfiles(
            """{"profiles":[{"id":"legacy","name":"Diseño antiguo"}]}""",
        ).single()
        assertTrue(legacy.hiddenControls.isEmpty())
    }

    @Test
    fun legacyBackgroundColorIsIgnoredWhenLoadingAndNotWrittenAgain() {
        val profiles = AppPreferences.deserializeTouchLayoutProfiles(
            """{"profiles":[{"id":"legacy","name":"Diseño antiguo","backgroundColor":4278190335,"components":["DPAD"]}]}""",
        )

        assertEquals(1, profiles.size)
        assertEquals(setOf(ControlId.DPAD, ControlId.BTN_MENU), profiles.single().components)
        assertTrue("backgroundColor" !in AppPreferences.serializeTouchLayoutProfiles(profiles))
    }

    @Test
    fun oldLayoutVersionResetsDefaultAndIgnoresRemovedActionComponents() {
        val profiles = AppPreferences.deserializeTouchLayoutProfiles(
            """{"version":2,"profiles":[{"id":"default","name":"Predeterminado","opacity":0.6,"components":["DPAD","BTN_FAST_FORWARD","BTN_MICROPHONE","BTN_TOUCHSCREEN"],"portrait":"{\"BTN_MICROPHONE\":{\"centerX\":0.4,\"centerY\":0.5}}","landscape":"{\"BTN_TOUCHSCREEN\":{\"centerX\":0.6,\"centerY\":0.5}}"},{"id":"custom","name":"Diseño antiguo","components":["DPAD","BTN_MICROPHONE","BTN_TOUCHSCREEN"]}]}""",
        )

        val default = profiles.first { it.id == TouchLayoutProfile.DEFAULT_ID }
        assertEquals(TouchLayoutProfile.DEFAULT_COMPONENTS, default.components)
        assertTrue(default.portraitPlacements.isEmpty())
        assertTrue(default.landscapePlacements.isEmpty())
        assertEquals(0.6f, default.opacity, 0f)

        val custom = profiles.first { it.id == "custom" }
        assertEquals(setOf(ControlId.DPAD, ControlId.BTN_MENU), custom.components)
        assertTrue(custom.portraitPlacements.isEmpty())
        assertTrue(custom.landscapePlacements.isEmpty())
        assertTrue(AppPreferences.serializeTouchLayoutProfiles(profiles).contains("\"version\":8"))
    }

    @Test
    fun layoutVersionThreePreservesSavedControlPlacements() {
        val profiles = AppPreferences.deserializeTouchLayoutProfiles(
            """{"version":3,"profiles":[{"id":"default","name":"Predeterminado","components":["DPAD"],"portrait":"{\"DPAD\":{\"nx\":0.72,\"ny\":0.64,\"s\":1.2,\"v\":true}}"}]}""",
        )

        assertEquals(0.72f, profiles.single().portraitPlacements.getValue(ControlId.DPAD).centerX, 0f)
        assertEquals(0.64f, profiles.single().portraitPlacements.getValue(ControlId.DPAD).centerY, 0f)
    }

    @Test
    fun versionSevenMigrationResetsOnlyTheDefaultAndMarksLegacyCustomLayoutsEdited() {
        val savedDefault = TouchLayoutProfile.default(
            opacity = 0.25f,
            portraitPlacements = mapOf(
                ControlId.DPAD to CustomControlPlacement(0.9f, 0.8f),
            ),
        )
        val savedCustom = TouchLayoutProfile.newCustom("custom", "Diseño").copy(
            opacity = 0.3f,
            portraitPlacements = mapOf(
                ControlId.BTN_A to CustomControlPlacement(0.2f, 0.7f),
            ),
        )

        val migrated = AppPreferences.migrateTouchLayoutProfiles(
            storedVersion = 6,
            profiles = listOf(savedDefault, savedCustom),
        ).orEmpty()
        val migratedDefault = migrated.first { it.id == TouchLayoutProfile.DEFAULT_ID }
        val migratedCustom = migrated.first { it.id == "custom" }

        assertEquals(0.45f, migratedDefault.opacity, 0f)
        assertTrue(migratedDefault.portraitPlacements.isEmpty())
        assertTrue(!migratedDefault.editedByUser)
        assertEquals(savedCustom.portraitPlacements, migratedCustom.portraitPlacements)
        assertTrue(migratedCustom.editedByUser)
    }

    @Test
    fun futureMigrationPreservesEditedProfilesAndRegeneratesUneditedOnes() {
        val editedDefault = TouchLayoutProfile.default(
            opacity = 0.25f,
            portraitPlacements = mapOf(
                ControlId.DPAD to CustomControlPlacement(0.9f, 0.8f),
            ),
        ).copy(editedByUser = true)
        val uneditedCustom = TouchLayoutProfile.newCustom("custom", "Diseño").copy(opacity = 0.3f)

        val migrated = AppPreferences.migrateTouchLayoutProfiles(
            storedVersion = 7,
            profiles = listOf(editedDefault, uneditedCustom),
        ).orEmpty()

        assertEquals(0.25f, migrated.first { it.id == TouchLayoutProfile.DEFAULT_ID }.opacity, 0f)
        assertEquals(
            editedDefault.portraitPlacements,
            migrated.first { it.id == TouchLayoutProfile.DEFAULT_ID }.portraitPlacements,
        )
        assertEquals(0.45f, migrated.first { it.id == "custom" }.opacity, 0f)
    }

    @Test
    fun missingAndSavedButtonScalesRoundTripWithCompatibleDefaults() {
        val legacy = AppPreferences.deserializeTouchLayoutProfiles(
            """{"version":7,"profiles":[{"id":"legacy","name":"Legacy"}]}""",
        ).single()
        assertEquals(1f, legacy.buttonScale, 0f)
        assertTrue(legacy.componentScalesPortrait.isEmpty())
        assertTrue(legacy.componentScalesLandscape.isEmpty())

        val profile = TouchLayoutProfile.newCustom("scaled", "Scaled").copy(
            buttonScale = 1.35f,
            componentScalesPortrait = mapOf(ControlId.DPAD to 1.75f),
            componentScalesLandscape = mapOf(ControlId.BTN_A to 0.65f, ControlId.BTN_B to 0.65f),
        )
        val decoded = AppPreferences.deserializeTouchLayoutProfiles(
            AppPreferences.serializeTouchLayoutProfiles(listOf(profile)),
        ).single()

        assertEquals(profile.buttonScale, decoded.buttonScale, 0f)
        assertEquals(profile.componentScalesPortrait, decoded.componentScalesPortrait)
        assertEquals(profile.componentScalesLandscape, decoded.componentScalesLandscape)
    }

    @Test
    fun editedByUserMarkerSurvivesSerialization() {
        val profile = TouchLayoutProfile.newCustom("custom", "Diseño").copy(editedByUser = true)

        val decoded = AppPreferences.deserializeTouchLayoutProfiles(
            AppPreferences.serializeTouchLayoutProfiles(listOf(profile)),
        )

        assertTrue(decoded.single().editedByUser)
    }

    @Test
    fun emptyOrLegacyOnlyComponentsFallbackToDefaultControls() {
        val emptyComponents = AppPreferences.deserializeTouchLayoutProfiles(
            """{"version":8,"profiles":[{"id":"default","name":"Predeterminado","components":[]}]}""",
        ).single()
        assertEquals(TouchLayoutProfile.DEFAULT_COMPONENTS, emptyComponents.components)

        val legacyOnly = AppPreferences.deserializeTouchLayoutProfiles(
            """{"version":8,"profiles":[{"id":"custom","name":"Legacy","components":["BTN_FAST_FORWARD","BTN_MENU"]}]}""",
        ).single()
        assertEquals(TouchLayoutProfile.DEFAULT_COMPONENTS, legacyOnly.components)
    }
}
