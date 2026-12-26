package com.penguinds.emu.ui.navigation

import android.util.Base64
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import androidx.navigation.NavHostController
import androidx.navigation.NavType
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController
import androidx.navigation.navArgument
import com.penguinds.emu.diagnostics.DiagnosticsSettingsScreen
import com.penguinds.emu.ui.about.AboutScreen
import com.penguinds.emu.ui.emulator.EmulatorScreen
import com.penguinds.emu.ui.layouteditor.LayoutEditorScreen
import com.penguinds.emu.ui.romlist.RomListScreen
import com.penguinds.emu.ui.romlist.RomListViewModel
import com.penguinds.emu.ui.settings.AudioSettingsScreen
import com.penguinds.emu.ui.settings.ControlLayoutSettingsScreen
import com.penguinds.emu.ui.settings.GeneralSettingsScreen
import com.penguinds.emu.ui.settings.InputSettingsScreen
import com.penguinds.emu.ui.settings.KeyMappingSettingsScreen
import com.penguinds.emu.ui.settings.MultiplayerSettingsScreen
import com.penguinds.emu.ui.settings.RomsSettingsScreen
import com.penguinds.emu.ui.settings.SavesSettingsScreen
import com.penguinds.emu.ui.settings.SettingsCategory
import com.penguinds.emu.ui.settings.SettingsScreen
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.settings.SystemSettingsScreen
import com.penguinds.emu.ui.settings.VideoSettingsScreen
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ResumeRomRequest

object PenguinDSRoutes {
    const val ROM_LIST = "rom_list"
    const val SETTINGS_HOME = "settings"
    const val SETTINGS_GENERAL = "settings/general"
    const val SETTINGS_ROMS = "settings/roms"
    const val SETTINGS_SAVES = "settings/saves"
    const val SETTINGS_SYSTEM = "settings/system"
    const val SETTINGS_VIDEO = "settings/video"
    const val SETTINGS_AUDIO = "settings/audio"
    const val SETTINGS_MULTIPLAYER = "settings/multiplayer"
    const val SETTINGS_INPUT = "settings/input"
    const val SETTINGS_DIAGNOSTICS = "settings/diagnostics"
    const val SETTINGS_CONTROL_LAYOUT = "settings/input/layout"
    const val SETTINGS_KEY_MAPPING = "settings/input/mapping"
    const val LAYOUT_EDITOR = "settings/input/layout_editor/{layoutId}"
    const val ABOUT = "about"
    const val EMULATOR = "emulator/{romUri}/{romName}?resumeLatestState={resumeLatestState}"
    const val EMULATOR_MP_HOST = "emulator_mp_host/{romUri}/{romName}"
    const val EMULATOR_MP_CLIENT = "emulator_mp_client/{hostIp}/{roomId}"

    private const val ROUTE_B64_FLAGS = Base64.URL_SAFE or Base64.NO_WRAP or Base64.NO_PADDING

    fun emulator(romUri: String, romName: String, resumeLatestState: Boolean = false): String {
        val encodedUri = Base64.encodeToString(romUri.toByteArray(Charsets.UTF_8), ROUTE_B64_FLAGS)
        val encodedName = Base64.encodeToString(romName.toByteArray(Charsets.UTF_8), ROUTE_B64_FLAGS)
        return "emulator/$encodedUri/$encodedName?resumeLatestState=$resumeLatestState"
    }

    fun emulatorMpHost(romUri: String, romName: String): String {
        val encodedUri = Base64.encodeToString(romUri.toByteArray(Charsets.UTF_8), ROUTE_B64_FLAGS)
        val encodedName = Base64.encodeToString(romName.toByteArray(Charsets.UTF_8), ROUTE_B64_FLAGS)
        return "emulator_mp_host/$encodedUri/$encodedName"
    }

    fun emulatorMpClient(hostIp: String, roomId: Long): String {
        val encodedIp = Base64.encodeToString(hostIp.toByteArray(Charsets.UTF_8), ROUTE_B64_FLAGS)
        return "emulator_mp_client/$encodedIp/$roomId"
    }

    fun decodeArg(encoded: String): String = runCatching {
        String(Base64.decode(encoded, ROUTE_B64_FLAGS), Charsets.UTF_8)
    }.getOrDefault("")

    fun settingsCategory(category: SettingsCategory): String = when (category) {
        SettingsCategory.GENERAL -> SETTINGS_GENERAL
        SettingsCategory.ROMS -> SETTINGS_ROMS
        SettingsCategory.SAVES -> SETTINGS_SAVES
        SettingsCategory.SYSTEM -> SETTINGS_SYSTEM
        SettingsCategory.VIDEO -> SETTINGS_VIDEO
        SettingsCategory.AUDIO -> SETTINGS_AUDIO
        SettingsCategory.MULTIPLAYER -> SETTINGS_MULTIPLAYER
        SettingsCategory.INPUT -> SETTINGS_INPUT
        SettingsCategory.DIAGNOSTICS -> SETTINGS_DIAGNOSTICS
    }

    fun layoutEditor(layoutId: String?): String =
        "settings/input/layout_editor/${layoutId ?: "new"}"
}

@Composable
fun PenguinDSNavGraph(
    settingsViewModel: SettingsViewModel,
    navController: NavHostController = rememberNavController(),
    romListViewModel: RomListViewModel? = null,
    resumeShortcut: ResumeRomRequest? = null,
    onResumeShortcutHandled: () -> Unit = {},
) {
    val activeRomListViewModel = romListViewModel ?: viewModel<RomListViewModel>()
    val config by settingsViewModel.config.collectAsStateWithLifecycle()

    NavHost(
        navController = navController,
        startDestination = PenguinDSRoutes.ROM_LIST,
        enterTransition = { fadeIn(animationSpec = tween(PenguinDSDimens.MotionDurationMs)) },
        exitTransition = { fadeOut(animationSpec = tween(150)) },
        popEnterTransition = { fadeIn(animationSpec = tween(PenguinDSDimens.MotionDurationMs)) },
        popExitTransition = { fadeOut(animationSpec = tween(150)) },
    ) {
        composable(PenguinDSRoutes.ROM_LIST) {
            RomListScreen(
                viewModel = activeRomListViewModel,
                onRomSelected = { rom ->
                    activeRomListViewModel.onRomLaunched(rom)
                    navController.navigate(PenguinDSRoutes.emulator(rom.uriString, rom.fileName)) {
                        launchSingleTop = true
                    }
                },
                onOpenSettings = {
                    navController.navigate(PenguinDSRoutes.SETTINGS_HOME) {
                        launchSingleTop = true
                    }
                },
                onOpenAbout = {
                    navController.navigate(PenguinDSRoutes.ABOUT) {
                        launchSingleTop = true
                    }
                },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_HOME) {
            SettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onSelectCategory = { category ->
                    navController.navigate(PenguinDSRoutes.settingsCategory(category)) {
                        launchSingleTop = true
                    }
                },
                onOpenAbout = {
                    navController.navigate(PenguinDSRoutes.ABOUT) {
                        launchSingleTop = true
                    }
                },
                onOpenControlLayout = {
                    navController.navigate(PenguinDSRoutes.SETTINGS_CONTROL_LAYOUT) {
                        launchSingleTop = true
                    }
                },
                onOpenKeyMapping = {
                    navController.navigate(PenguinDSRoutes.SETTINGS_KEY_MAPPING) {
                        launchSingleTop = true
                    }
                },
                onLaunchMpHost = { romUri, romName ->
                    navController.navigate(PenguinDSRoutes.emulatorMpHost(romUri, romName)) {
                        launchSingleTop = true
                    }
                },
                onLaunchClientSession = { hostIp, roomId ->
                    navController.navigate(PenguinDSRoutes.emulatorMpClient(hostIp, roomId)) {
                        launchSingleTop = true
                    }
                },
                onRefreshRomList = activeRomListViewModel::refreshList,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.ABOUT) {
            AboutScreen(
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_GENERAL) {
            GeneralSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_ROMS) {
            RomsSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onRefreshRomList = activeRomListViewModel::refreshList,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_SAVES) {
            SavesSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_SYSTEM) {
            SystemSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_VIDEO) {
            VideoSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_AUDIO) {
            AudioSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_MULTIPLAYER) {
            MultiplayerSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onLaunchHostRoom = { romUri, romName ->
                    navController.navigate(PenguinDSRoutes.emulatorMpHost(romUri, romName)) {
                        launchSingleTop = true
                    }
                },
                onLaunchClientSession = { hostIp, roomId ->
                    navController.navigate(PenguinDSRoutes.emulatorMpClient(hostIp, roomId)) {
                        launchSingleTop = true
                    }
                },
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_INPUT) {
            InputSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
                onOpenControlLayout = {
                    navController.navigate(PenguinDSRoutes.SETTINGS_CONTROL_LAYOUT) {
                        launchSingleTop = true
                    }
                },
                onOpenKeyMapping = {
                    navController.navigate(PenguinDSRoutes.SETTINGS_KEY_MAPPING) {
                        launchSingleTop = true
                    }
                },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_DIAGNOSTICS) {
            DiagnosticsSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_CONTROL_LAYOUT) {
            ControlLayoutSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onOpenLayoutEditor = { layoutId ->
                    navController.navigate(PenguinDSRoutes.layoutEditor(layoutId)) {
                        launchSingleTop = true
                    }
                },
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(PenguinDSRoutes.SETTINGS_KEY_MAPPING) {
            KeyMappingSettingsScreen(
                config = config,
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
            )
        }

        composable(
            route = PenguinDSRoutes.LAYOUT_EDITOR,
            arguments = listOf(navArgument("layoutId") { type = NavType.StringType }),
        ) { backStackEntry ->
            LayoutEditorScreen(
                viewModel = settingsViewModel,
                onNavigateBack = { navController.popBackStack() },
                layoutId = backStackEntry.arguments?.getString("layoutId")?.takeUnless { it == "new" },
            )
        }

        composable(
            route = PenguinDSRoutes.EMULATOR,
            arguments = listOf(
                navArgument("romUri") { type = NavType.StringType },
                navArgument("romName") { type = NavType.StringType },
                navArgument("resumeLatestState") {
                    type = NavType.BoolType
                    defaultValue = false
                },
            ),
        ) { backStackEntry ->
            val encodedUri = backStackEntry.arguments?.getString("romUri").orEmpty()
            val encodedName = backStackEntry.arguments?.getString("romName").orEmpty()
            EmulatorScreen(
                romUriString = PenguinDSRoutes.decodeArg(encodedUri),
                romFileName = PenguinDSRoutes.decodeArg(encodedName),
                resumeLatestState = backStackEntry.arguments?.getBoolean("resumeLatestState") ?: false,
                config = config,
                biosManager = settingsViewModel.biosManager,
                onThreadedRenderChange = settingsViewModel::setThreadedRender,
                onVideoFilterChange = settingsViewModel::setVideoFilter,
                onShowFpsChange = settingsViewModel::setShowFpsCounter,
                onFpsPositionChange = settingsViewModel::setFpsPosition,
                onScreenArrangementChange = settingsViewModel::setScreenArrangement,
                onRecenterControls = settingsViewModel::recenterActiveTouchLayout,
                onDepth16BitChange = settingsViewModel::setDepth16Bit,
                onGameProfileChange = settingsViewModel::setGameProfile,
                onActiveGameKeyChange = settingsViewModel::setActiveGameKey,
                onExit = { navController.popBackStack() },
            )
        }

        composable(
            route = PenguinDSRoutes.EMULATOR_MP_HOST,
            arguments = listOf(
                navArgument("romUri") { type = NavType.StringType },
                navArgument("romName") { type = NavType.StringType },
            ),
        ) { backStackEntry ->
            val encodedUri = backStackEntry.arguments?.getString("romUri").orEmpty()
            val encodedName = backStackEntry.arguments?.getString("romName").orEmpty()
            EmulatorScreen(
                romUriString = PenguinDSRoutes.decodeArg(encodedUri),
                romFileName = PenguinDSRoutes.decodeArg(encodedName),
                resumeLatestState = false,
                config = config,
                biosManager = settingsViewModel.biosManager,
                onThreadedRenderChange = settingsViewModel::setThreadedRender,
                onVideoFilterChange = settingsViewModel::setVideoFilter,
                onShowFpsChange = settingsViewModel::setShowFpsCounter,
                onFpsPositionChange = settingsViewModel::setFpsPosition,
                onScreenArrangementChange = settingsViewModel::setScreenArrangement,
                onRecenterControls = settingsViewModel::recenterActiveTouchLayout,
                onDepth16BitChange = settingsViewModel::setDepth16Bit,
                onGameProfileChange = settingsViewModel::setGameProfile,
                onActiveGameKeyChange = settingsViewModel::setActiveGameKey,
                mpHostMode = true,
                onExit = { navController.popBackStack() },
            )
        }

        composable(
            route = PenguinDSRoutes.EMULATOR_MP_CLIENT,
            arguments = listOf(
                navArgument("hostIp") { type = NavType.StringType },
                navArgument("roomId") { type = NavType.LongType },
            ),
        ) { backStackEntry ->
            val encodedIp = backStackEntry.arguments?.getString("hostIp").orEmpty()
            val roomId = backStackEntry.arguments?.getLong("roomId") ?: 0L
            EmulatorScreen(
                romUriString = "",
                romFileName = "remote_client.nds",
                resumeLatestState = false,
                config = config,
                biosManager = settingsViewModel.biosManager,
                onThreadedRenderChange = settingsViewModel::setThreadedRender,
                onVideoFilterChange = settingsViewModel::setVideoFilter,
                onShowFpsChange = settingsViewModel::setShowFpsCounter,
                onFpsPositionChange = settingsViewModel::setFpsPosition,
                onScreenArrangementChange = settingsViewModel::setScreenArrangement,
                onRecenterControls = settingsViewModel::recenterActiveTouchLayout,
                onDepth16BitChange = settingsViewModel::setDepth16Bit,
                onGameProfileChange = settingsViewModel::setGameProfile,
                onActiveGameKeyChange = settingsViewModel::setActiveGameKey,
                mpClientHostIp = PenguinDSRoutes.decodeArg(encodedIp),
                mpClientRoomId = roomId,
                onExit = { navController.popBackStack() },
            )
        }

    }

    LaunchedEffect(resumeShortcut) {
        val request = resumeShortcut ?: return@LaunchedEffect
        activeRomListViewModel.onShortcutRomLaunched(request.uri, request.fileName)
        navController.navigate(
            PenguinDSRoutes.emulator(request.uri, request.fileName, resumeLatestState = true),
        ) {
            popUpTo(PenguinDSRoutes.ROM_LIST)
            launchSingleTop = true
        }
        onResumeShortcutHandled()
    }
}
