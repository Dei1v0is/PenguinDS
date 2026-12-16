package com.penguinds.emu.ui

import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.test.assert
import androidx.compose.ui.test.assertHeightIsAtLeast
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.assertIsSelectable
import androidx.compose.ui.test.assertIsSelected
import androidx.compose.ui.test.assertIsToggleable
import androidx.compose.ui.test.assertWidthIsAtLeast
import androidx.compose.ui.test.junit4.createComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTouchInput
import androidx.compose.ui.test.swipeUp
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.dp
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.github.takahirom.roborazzi.captureRoboImage
import com.penguinds.emu.data.CustomBiosStatus
import com.penguinds.emu.data.SavestateSlotInfo
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.ThemeMode
import com.penguinds.emu.ui.about.AboutScreen
import com.penguinds.emu.ui.emulator.PauseMenuDialog
import com.penguinds.emu.ui.emulator.QuickVideoSettingsDialog
import com.penguinds.emu.ui.emulator.SavestateDialogMode
import com.penguinds.emu.ui.emulator.SavestateSlotsDialog
import com.penguinds.emu.ui.romlist.RomListScreenContent
import com.penguinds.emu.ui.romlist.RomListUiState
import com.penguinds.emu.ui.romlist.SortSelectionDialog
import com.penguinds.emu.ui.romlist.sampleRomListUiState
import com.penguinds.emu.ui.settings.AudioSettingsPane
import com.penguinds.emu.ui.settings.BirthdayPickerDialog
import com.penguinds.emu.ui.settings.FavoriteColorPickerDialog
import com.penguinds.emu.ui.settings.GeneralSettingsPane
import com.penguinds.emu.ui.settings.InputSettingsPane
import com.penguinds.emu.ui.settings.RomsSettingsPane
import com.penguinds.emu.ui.settings.SavesSettingsPane
import com.penguinds.emu.ui.settings.SettingsPane
import com.penguinds.emu.ui.settings.SettingsScaffold
import com.penguinds.emu.ui.settings.SettingsScreenContent
import com.penguinds.emu.ui.settings.SystemSettingsPane
import com.penguinds.emu.ui.settings.VideoSettingsPane
import com.penguinds.emu.ui.settings.settingsContentPadding
import com.penguinds.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.penguinds.emu.ui.theme.PenguinDSTheme
import org.junit.Rule
import org.junit.Test
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.runner.RunWith
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "es-w360dp-h780dp-port-xhdpi")
class ResponsiveScreenshotTest {

    @get:Rule
    val composeRule = createComposeRule()

    private fun setPenguinDSContent(
        fontScale: Float = 1.0f,
        themeMode: ThemeMode = ThemeMode.LIGHT,
        content: @androidx.compose.runtime.Composable () -> Unit,
    ) {
        RuntimeEnvironment.setFontScale(fontScale)
        composeRule.setContent {
            val current = LocalDensity.current
            CompositionLocalProvider(
                LocalDensity provides Density(density = current.density, fontScale = fontScale),
            ) {
                PenguinDSTheme(themeMode = themeMode) {
                    content()
                }
            }
        }
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun romList_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            RomListScreenContent(
                state = sampleRomListUiState(isScanning = true),
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onNodeWithText("New Super Mario Bros.").assertIsDisplayed()
        composeRule.onNodeWithText("Buscando ROMs… 3 encontradas").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun romList_360dp_searchEmpty() {
        setPenguinDSContent {
            RomListScreenContent(
                state = sampleRomListUiState(searchQuery = "Metroid", emptyResults = true),
                searchExpanded = true,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onNodeWithText("Sin resultados para «Metroid»").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w411dp-h891dp-port-xhdpi")
    fun romList_411dp_portrait() {
        setPenguinDSContent {
            RomListScreenContent(
                state = sampleRomListUiState(),
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onNodeWithText("New Super Mario Bros.").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w600dp-h900dp-port-xhdpi")
    fun romList_600dp_adaptiveGrid() {
        setPenguinDSContent {
            RomListScreenContent(
                state = sampleRomListUiState(),
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onNodeWithText("New Super Mario Bros.").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w840dp-h540dp-land-xhdpi")
    fun romList_840dp_landscape_dark_adaptiveGrid() {
        setPenguinDSContent(themeMode = ThemeMode.DARK) {
            RomListScreenContent(
                state = sampleRomListUiState(),
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    fun romList_startupStatesShowProgressEmptyAndError() {
        val state = mutableStateOf<RomListUiState>(RomListUiState.Loading)
        setPenguinDSContent {
            RomListScreenContent(
                state = state.value,
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }

        composeRule.onNodeWithText("Cargando biblioteca de ROMs…").assertIsDisplayed()
        composeRule.runOnIdle { state.value = RomListUiState.ScanningNoResults(foundCount = 2) }
        composeRule.onNodeWithText("Buscando ROMs… 2 encontradas").assertIsDisplayed()
        composeRule.runOnIdle { state.value = RomListUiState.Empty }
        composeRule.onNodeWithText("No se encontraron ROMs").assertIsDisplayed()
        composeRule.onNodeWithText("Establecer directorio").assertIsDisplayed()
        composeRule.runOnIdle { state.value = RomListUiState.Error(message = "scan_failed") }
        composeRule.onNodeWithText("Error al leer las ROMs").assertIsDisplayed()
        composeRule.onNodeWithText("Establecer directorio").assertIsDisplayed()
        composeRule.runOnIdle {
            state.value = RomListUiState.Error(
                message = "scan_failed",
                cachedContent = sampleRomListUiState(),
            )
        }
        composeRule.onNodeWithText("No se pudo acceder a la carpeta seleccionada.").assertIsDisplayed()
        composeRule.onNodeWithText("Establecer directorio").assertIsDisplayed()
    }

    @Test
    @Config(qualifiers = "es-w720dp-h360dp-land-xhdpi")
    fun romList_empty_landscape360dp() {
        setPenguinDSContent(fontScale = 1.3f) {
            RomListScreenContent(
                state = RomListUiState.NoDirectory,
                searchExpanded = false,
                onSearchExpandedChange = {},
                onSearchQueryChange = {},
                onSortOrderChange = {},
                onRefreshList = {},
                onPickDirectory = {},
                onRomSelected = {},
                onOpenSettings = {},
                onOpenAbout = {},
                getCachedIcon = { null },
                loadRomIcon = { null },
            )
        }
        composeRule.onNodeWithText("Establecer directorio").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun settings_360dp_singlePane() {
        setPenguinDSContent {
            SettingsScreenContent(
                config = PenguinDSConfig(),
                biosStatus = CustomBiosStatus(hasArm9 = false, hasArm7 = false, hasFirmware = false),
                isSustainedPerformanceSupported = true,
                defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
                defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
                onSelectCategory = {},
                onOpenAbout = {},
                onNavigateBack = {},
            )
        }
        composeRule.onNodeWithText("General").assertIsDisplayed()
        composeRule.onNodeWithText("Perfiles rápidos").assertDoesNotExist()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w600dp-h900dp-port-xhdpi")
    fun settings_600dp_twoPane() {
        setPenguinDSContent {
            SettingsScreenContent(
                config = PenguinDSConfig(),
                biosStatus = CustomBiosStatus(hasArm9 = false, hasArm7 = false, hasFirmware = false),
                isSustainedPerformanceSupported = true,
                defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
                defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
                initialPane = SettingsPane.VIDEO,
                onSelectCategory = {},
                onOpenAbout = {},
                onNavigateBack = {},
            )
        }
        composeRule.onNodeWithText("General").assertIsDisplayed()
        composeRule.onNodeWithText("Resolución interna").assertDoesNotExist()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w840dp-h540dp-land-xhdpi")
    fun settings_840dp_landscape_twoPane_dark() {
        setPenguinDSContent(themeMode = ThemeMode.DARK) {
            SettingsScreenContent(
                config = PenguinDSConfig(),
                biosStatus = CustomBiosStatus(hasArm9 = true, hasArm7 = false, hasFirmware = false),
                isSustainedPerformanceSupported = true,
                defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
                defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
                initialPane = SettingsPane.SYSTEM,
                onSelectCategory = {},
                onOpenAbout = {},
                onNavigateBack = {},
            )
        }
        composeRule.onNodeWithText("Configuración del firmware").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun videoSettings_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            SettingsScaffold(title = "Video", onNavigateBack = {}) { innerPadding ->
                VideoSettingsPane(
                    config = PenguinDSConfig(),
                    onSetThreadedRender = {},
                    onSetVideoFilter = {},
                    onSetShowFpsCounter = {},
                    onSetFpsPosition = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Resolución interna").assertDoesNotExist()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun savesSettings_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            SettingsScaffold(title = "Guardado", onNavigateBack = {}) { innerPadding ->
                SavesSettingsPane(
                    config = PenguinDSConfig(
                        saveDirectoryUri = "content://com.android.externalstorage/tree/primary%3APenguinDS%2FSaves",
                    ),
                    defaultSavesPath = "/Android/data/com.penguinds.emu/files/saves",
                    defaultStatesPath = "/Android/data/com.penguinds.emu/files/states",
                    onSetUseRomFolderForSaves = {},
                    onPickSaveDirectory = {},
                    onClearCustomSaveDirectory = {},
                    onPickSavestateDirectory = {},
                    onClearCustomSavestateDirectory = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Restablecer").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun generalRomsAudioInputSystem_smoke() {
        var updatesEnabled: Boolean? = null
        setPenguinDSContent {
            SettingsScaffold(title = "General", onNavigateBack = {}) { innerPadding ->
                GeneralSettingsPane(
                    config = PenguinDSConfig(),
                    isSustainedPerformanceSupported = true,
                    onSetThemeMode = {},
                    onSetSustainedPerformanceMode = {},
                    contentPadding = settingsContentPadding(innerPadding),
                    onSetReceiveUpdates = { updatesEnabled = it },
                )
            }
        }
        composeRule.onNodeWithText("Tema").assertIsDisplayed()
        composeRule.onNodeWithText("Recibir actualizaciones")
            .assertIsDisplayed()
            .assertIsToggleable()
            .performClick()
        composeRule.runOnIdle { assertTrue(updatesEnabled == false) }
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun romsSettings_360dp() {
        setPenguinDSContent {
            SettingsScaffold(title = "ROMs", onNavigateBack = {}) { innerPadding ->
                RomsSettingsPane(
                    config = PenguinDSConfig(),
                    onPickRomDirectory = {},
                    onRefreshRomList = {},
                    onClearIconCache = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Directorio de búsqueda de ROMs").assertIsDisplayed()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun audioSettings_360dp() {
        setPenguinDSContent {
            SettingsScaffold(title = "Audio", onNavigateBack = {}) { innerPadding ->
                AudioSettingsPane(
                    config = PenguinDSConfig(),
                    onSetAudioVolume = {},
                    onSetAudioLatency = {},
                    onSetAudioInterpolation = {},
                    onSelectMicSource = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Volumen").assertIsDisplayed()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun systemSettings_360dp() {
        setPenguinDSContent {
            SettingsScaffold(title = "Sistema", onNavigateBack = {}) { innerPadding ->
                SystemSettingsPane(
                    config = PenguinDSConfig(useCustomBios = true),
                    biosStatus = CustomBiosStatus(hasArm9 = true, hasArm7 = false, hasFirmware = false),
                    onSetUsername = {},
                    onSetLanguage = {},
                    onSetBirthday = { _, _ -> },
                    onSetFavoriteColor = {},
                    onSetUseCustomBios = {},
                    onPickBiosFile = {},
                    onClearBiosFile = {},
                    onSetUseJit = {},
                    onSetSyncRtc = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Nombre de usuario").assertIsDisplayed()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun inputSettings_360dp() {
        var openedControlLayout = false
        var openedKeyMapping = false
        setPenguinDSContent {
            SettingsScaffold(title = "Entrada", onNavigateBack = {}) { innerPadding ->
                InputSettingsPane(
                    config = PenguinDSConfig(),
                    onSetLeftHanded = {},
                    onSetHideGamepad = {},
                    onSetHaptic = {},
                    onOpenControlLayout = { openedControlLayout = true },
                    onOpenKeyMapping = { openedKeyMapping = true },
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Diseños").assertIsDisplayed()
        composeRule.onNodeWithText("Mapeo de teclas físicas").assertIsDisplayed()
        composeRule.onNodeWithText("Ocultar con mando físico").assertIsDisplayed()
        composeRule.onNodeWithText("Vibración háptica").assertIsDisplayed()
        composeRule.onNodeWithText("Modo zurdo").assertIsDisplayed()
        composeRule.onNodeWithText("Diseños").performClick()
        composeRule.onNodeWithText("Mapeo de teclas físicas").performClick()
        composeRule.runOnIdle {
            assertTrue(openedControlLayout)
            assertTrue(openedKeyMapping)
        }
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun about_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            AboutScreen(onNavigateBack = {})
        }
        composeRule.onNodeWithText("ARM64").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun pauseMenuDialog_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            PauseMenuDialog(
                romTitle = "New Super Mario Bros.",
                onResume = {},
                onSaveState = {},
                onLoadState = {},
                onReset = {},
                onQuickSettings = {},
                onExit = {},
            )
        }
        composeRule.onNodeWithText("Emulación en pausa").assertIsDisplayed()
        listOf(
            "Reanudar",
            "Guardar estado",
            "Cargar estado",
            "Ajustes rápidos",
            "Reiniciar",
            "Salir",
        ).forEach { composeRule.onNodeWithText(it).performScrollTo().assertIsDisplayed() }
        composeRule.onNodeWithText("Mostrar pantallas: Ambas").assertDoesNotExist()
        composeRule.onNodeWithText("Controles: Debajo").assertDoesNotExist()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun pauseMenuDialog_320dp_showsEveryActionWithoutScrolling() {
        setPenguinDSContent {
            PauseMenuDialog(
                romTitle = "New Super Mario Bros.",
                onResume = {},
                onSaveState = {},
                onLoadState = {},
                onReset = {},
                onQuickSettings = {},
                onExit = {},
            )
        }

        listOf(
            "Reanudar",
            "Guardar estado",
            "Cargar estado",
            "Ajustes rápidos",
            "Reiniciar",
            "Salir",
        ).forEach { composeRule.onNodeWithText(it).assertIsDisplayed() }
    }

    @Test
    @Config(qualifiers = "es-w720dp-h360dp-land-xhdpi")
    fun savestateSlotsDialog_landscape360dp() {
        setPenguinDSContent {
            SavestateSlotsDialog(
                mode = SavestateDialogMode.SAVE,
                slots = listOf(
                    SavestateSlotInfo(1, true, 1L, "12 dic 2026 · 20:14", null),
                    SavestateSlotInfo(2, false, 0L, "", null),
                    SavestateSlotInfo(3, true, 1L, "10 dic 2026 · 18:02", null),
                ),
                onSelectSlot = {},
                onDeleteSlot = {},
                onDismiss = {},
            )
        }
        composeRule.onNodeWithText("Ranura 1").assertIsDisplayed()
        composeRule.onNodeWithText("Cerrar").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w720dp-h360dp-land-xhdpi")
    fun quickVideoDialog_landscape360dp() {
        setPenguinDSContent {
            QuickVideoSettingsDialog(
                config = PenguinDSConfig(showFpsCounter = true),
                onThreadedRenderChange = {},
                onFilterChange = {},
                onShowFpsChange = {},
                onFpsPositionChange = {},
                onDismiss = {},
            )
        }
        composeRule.onNodeWithText("Ajustes rápidos").assertIsDisplayed()
        composeRule.onNodeWithText("Cerrar").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun destructiveDialog_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            PenguinDSDestructiveConfirmDialog(
                title = "¿Eliminar este estado?",
                message = "Se borrará la partida guardada en esta ranura. Esta acción no se puede deshacer.",
                confirmLabel = "Eliminar",
                cancelLabel = "Cancelar",
                onConfirm = {},
                onDismiss = {},
            )
        }
        composeRule.onNodeWithText("Cancelar").assertIsDisplayed()
        composeRule.onNodeWithText("Eliminar").assertIsDisplayed()
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun birthdayDialog_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            BirthdayPickerDialog(
                initialMonth = 12,
                initialDay = 13,
                onDismiss = {},
                onSave = { _, _ -> },
            )
        }
        composeRule.onNodeWithText("Guardar").assertIsDisplayed().assertHeightIsAtLeast(48.dp)
        composeRule.onNodeWithContentDescription("Reducir Día").assertIsDisplayed()
            .assertWidthIsAtLeast(48.dp)
            .assertHeightIsAtLeast(48.dp)
        composeRule.onNodeWithContentDescription("Aumentar Mes").assertIsDisplayed()
            .assertWidthIsAtLeast(48.dp)
            .assertHeightIsAtLeast(48.dp)
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun favoriteColorAndSortDialogs_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            FavoriteColorPickerDialog(
                selected = 11,
                onDismiss = {},
                onSelect = {},
            )
        }
        composeRule.onNodeWithText("Cerrar").assertIsDisplayed().assertHeightIsAtLeast(48.dp)
        composeRule.onNodeWithContentDescription("Azul")
            .assertIsDisplayed()
            .assertIsSelectable()
            .assertIsSelected()
            .assertWidthIsAtLeast(48.dp)
            .assertHeightIsAtLeast(48.dp)
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w320dp-h640dp-port-xhdpi")
    fun sortDialog_320dp_font2x() {
        setPenguinDSContent(fontScale = 2.0f) {
            SortSelectionDialog(
                currentOrder = com.penguinds.emu.data.RomSortOrder.ALPHABETICAL_AZ,
                onDismiss = {},
                onSelectOrder = {},
            )
        }
        composeRule.onNodeWithText("Alfabético (A–Z)")
            .assertIsDisplayed()
            .assertIsSelectable()
            .assertIsSelected()
            .assertHeightIsAtLeast(48.dp)
        composeRule.onNodeWithText("Cerrar").assertIsDisplayed().assertHeightIsAtLeast(48.dp)
        composeRule.onRoot().captureRoboImage()
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun videoSettingsExposePercentageFastForwardSpeeds() {
        var selectedSpeed: Int? = null
        setPenguinDSContent {
            SettingsScaffold(title = "Video", onNavigateBack = {}) { innerPadding ->
                VideoSettingsPane(
                    config = PenguinDSConfig(),
                    onSetThreadedRender = {},
                    onSetFastForwardMultiplier = { selectedSpeed = it },
                    onSetVideoFilter = {},
                    onSetShowFpsCounter = {},
                    onSetFpsPosition = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }

        composeRule.onNodeWithText("Velocidad de avance rápido")
            .performScrollTo()
            .performClick()
        composeRule.onNodeWithText("50%").assertIsDisplayed()
        composeRule.onNodeWithText("150%").performClick()
        composeRule.runOnIdle { assertEquals(150, selectedSpeed) }
    }

    @Test
    @Config(qualifiers = "es-w360dp-h780dp-port-xhdpi")
    fun accessibility_videoSettingsHideResolutionSelector_360dp() {
        setPenguinDSContent {
            SettingsScaffold(title = "Video", onNavigateBack = {}) { innerPadding ->
                VideoSettingsPane(
                    config = PenguinDSConfig(),
                    onSetThreadedRender = {},
                    onSetVideoFilter = {},
                    onSetShowFpsCounter = {},
                    onSetFpsPosition = {},
                    contentPadding = settingsContentPadding(innerPadding),
                )
            }
        }
        composeRule.onNodeWithText("Resolución interna").assertDoesNotExist()
        composeRule.onNodeWithText("Contador de FPS")
            .performScrollTo()
            .assertIsToggleable()
            .assertHeightIsAtLeast(48.dp)
        composeRule.onNodeWithContentDescription("Volver")
            .assertWidthIsAtLeast(48.dp)
            .assertHeightIsAtLeast(48.dp)
    }
}
