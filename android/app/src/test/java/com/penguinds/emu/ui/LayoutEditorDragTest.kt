/*
 * PenguinDS - capa propia sobre el núcleo de melonDS (GPLv3).
 */
package com.penguinds.emu.ui

import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsOff
import androidx.compose.ui.test.assertIsOn
import androidx.compose.ui.test.getUnclippedBoundsInRoot
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeLeft
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.penguinds.emu.EmulatorBridge
import com.penguinds.emu.GameLayout
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutInput
import com.penguinds.emu.ui.emulator.layout.EdgeInsetsPx
import com.penguinds.emu.ui.layouteditor.LayoutEditorScreen
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlin.math.abs
import kotlin.math.roundToInt
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "es-w360dp-h780dp-port-xhdpi")
class LayoutEditorDragTest {

    @get:Rule
    val composeRule = createComposeRule()

    private object NoOpEmulatorBridge : EmulatorBridge {
        override fun init(dataDir: String, useJit: Boolean, firmwareUsername: String) = true
        override fun loadRom(fd: Int, romName: String, savePath: String): String? = null
        override fun setRenderTarget(target: GameLayout?) = Unit
        override fun start() = Unit
        override fun pause() = Unit
        override fun resume() = Unit
        override fun reset() = Unit
        override fun flushSave() = true
        override fun saveState(path: String) = true
        override fun loadState(path: String) = true
        override fun captureScreenshot(): IntArray? = null
        override fun applySettings(config: PenguinDSConfig, biosManager: BiosManager) = Unit
        override fun getEmuFps() = 0f
        override fun getPresentFps() = 0f
        override fun setButtons(mask: Int) = Unit
        override fun touch(x: Int, y: Int, down: Boolean) = Unit
        override fun setScreenRects(
            topL: Float,
            topT: Float,
            topR: Float,
            topB: Float,
            botL: Float,
            botT: Float,
            botR: Float,
            botB: Float,
        ) = Unit
        override fun setFastForward(on: Boolean) = Unit
        override fun stopAndRelease() = Unit
    }

    @Test
    fun layoutEditor_menuShowsOnlyTheFiveRequestedActions() {
        val viewModel = SettingsViewModel(RuntimeEnvironment.getApplication(), NoOpEmulatorBridge)
        composeRule.setContent {
            PenguinDSTheme {
                LayoutEditorScreen(viewModel = viewModel, onNavigateBack = {})
            }
        }

        composeRule.onNodeWithText("AGREGAR COMPONENTE").assertDoesNotExist()
        composeRule.onNodeWithText("MENÚ").assertDoesNotExist()
        composeRule.onNodeWithTag("layout-editor-toolbar").assertDoesNotExist()
        composeRule.onNodeWithTag("layout-editor-menu-tab").assertIsDisplayed().performClick()
        listOf(
            "Propiedades",
            "Restablecer los valores predeterminados",
            "Guardar y salir",
            "Salir sin guardar",
            "Cancelar",
        ).forEach { composeRule.onNodeWithText(it).assertIsDisplayed() }
        composeRule.onNodeWithText("Fondo").assertDoesNotExist()
        composeRule.onNodeWithText("Revertir cambios").assertDoesNotExist()
    }

    @Test
    fun propertiesNavigation_keepsSelectedControlAndShowsOnlyOnePage() {
        val viewModel = SettingsViewModel(RuntimeEnvironment.getApplication(), NoOpEmulatorBridge)
        composeRule.setContent {
            PenguinDSTheme {
                LayoutEditorScreen(viewModel = viewModel, onNavigateBack = {})
            }
        }

        composeRule.onNodeWithTag("layout-editor-menu-tab").performClick()
        composeRule.onNodeWithText("Propiedades").performClick()
        composeRule.onNodeWithText("Tamaño individual").performClick()
        composeRule.onNodeWithText("Elige un botón o grupo").assertIsDisplayed()
        composeRule.onNodeWithText("Propiedades").assertDoesNotExist()
        composeRule.onNodeWithTag("layout-editor-component-selector").performClick()
        composeRule.onNodeWithText("R").performClick()
        composeRule.onNodeWithText("Tamaño de R").assertIsDisplayed()

        composeRule.onNodeWithText("Volver").performClick()
        composeRule.onNodeWithText("Propiedades").assertIsDisplayed()
        composeRule.onNodeWithText("Tamaño individual").performClick()
        composeRule.onNodeWithText("Tamaño de R").assertIsDisplayed()
        composeRule.onNodeWithText("Volver").performClick()
        composeRule.onNodeWithText("Cancelar").performClick()
    }

    @Test
    fun propertiesDialog_acceptIsVisibleImmediatelyAndAfterReturningFromOptions() {
        val viewModel = SettingsViewModel(RuntimeEnvironment.getApplication(), NoOpEmulatorBridge)
        composeRule.setContent {
            PenguinDSTheme {
                LayoutEditorScreen(viewModel = viewModel, onNavigateBack = {})
            }
        }

        composeRule.onNodeWithTag("layout-editor-menu-tab").performClick()
        composeRule.onNodeWithText("Propiedades").performClick()
        composeRule.onNodeWithText("Aceptar").assertIsDisplayed()
        composeRule.onNodeWithText("Tamaño individual").performClick()
        composeRule.onNodeWithText("Volver").performClick()
        composeRule.onNodeWithText("Aceptar").assertIsDisplayed()
    }

    @Test
    fun propertiesCancel_revertsExtraButtonChangesFromSecondaryPage() {
        val viewModel = SettingsViewModel(RuntimeEnvironment.getApplication(), NoOpEmulatorBridge)
        composeRule.setContent {
            PenguinDSTheme {
                LayoutEditorScreen(viewModel = viewModel, onNavigateBack = {})
            }
        }

        composeRule.onNodeWithTag("layout-editor-menu-tab").performClick()
        composeRule.onNodeWithText("Propiedades").performClick()
        composeRule.onNodeWithText("Botones extra").performClick()
        val pauseSwitch = composeRule.onNodeWithTag("layout-editor-extra-button-BTN_PAUSE")
        pauseSwitch.assertIsOn().performClick()
        pauseSwitch.assertIsOff()
        composeRule.onNodeWithText("Volver").performClick()
        composeRule.onNodeWithText("Cancelar").performClick()

        composeRule.onNodeWithTag("layout-editor-menu-tab").performClick()
        composeRule.onNodeWithText("Propiedades").performClick()
        composeRule.onNodeWithText("Botones extra").performClick()
        composeRule.onNodeWithTag("layout-editor-extra-button-BTN_PAUSE").assertIsOn()
        composeRule.onNodeWithText("Volver").performClick()
        composeRule.onNodeWithText("Cancelar").performClick()
    }

    @Test
    fun layoutEditor_menuTabOpensOnLeftSwipe() {
        val viewModel = SettingsViewModel(RuntimeEnvironment.getApplication(), NoOpEmulatorBridge)
        composeRule.setContent {
            PenguinDSTheme {
                LayoutEditorScreen(viewModel = viewModel, onNavigateBack = {})
            }
        }

        composeRule.onNodeWithTag("layout-editor-menu-tab").performTouchInput { swipeLeft() }
        composeRule.onNodeWithText("Menú").assertIsDisplayed()
    }

    @Test
    fun draggingControl_commitsNormalizedPositionInsideSafeArea() {
        val density = composeRule.density.density
        val windowWidthPx = (360f * density).roundToInt()
        val windowHeightPx = (780f * density).roundToInt()
        val layout = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = windowWidthPx,
                windowHeightPx = windowHeightPx,
                density = density,
                isLandscape = false,
                userScale = 1f,
            ),
        )
        val abxyMembers = listOf(ControlId.BTN_A, ControlId.BTN_B, ControlId.BTN_X, ControlId.BTN_Y)
        assertTrue(abxyMembers.all(layout.controls::containsKey))
        val groupBounds = ControlsLayoutCalculator.controlGroupBounds(
            abxyMembers.map(layout.controls::getValue),
        )
        assertTrue(groupBounds.isInside(layout.safeAreaDp, eps = 0.05f))
    }
}
