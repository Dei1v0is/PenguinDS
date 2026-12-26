package com.penguinds.emu.data

import android.app.ActivityManager
import android.content.Context
import android.util.Log
import androidx.datastore.core.DataStore
import androidx.datastore.core.DataMigration
import androidx.datastore.core.handlers.ReplaceFileCorruptionHandler
import androidx.datastore.preferences.core.MutablePreferences
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.emptyPreferences
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.longPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import com.penguinds.emu.PenguinDSSettings
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.ui.emulator.layout.ControlGroupId
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map
import org.json.JSONObject
import org.json.JSONArray

private const val TOUCH_LAYOUT_DATA_VERSION = 8

private val internalResolutionPreferenceKey = intPreferencesKey("video_resolution")

private val removedVideoOptionsMigration = object : DataMigration<Preferences> {
    override suspend fun shouldMigrate(currentData: Preferences): Boolean {
        val resolution = currentData[internalResolutionPreferenceKey]
        val legacyRenderer = currentData[stringPreferencesKey("video_renderer")]
        return legacyRenderer != null || (resolution != null && resolution != 1)
    }

    override suspend fun migrate(currentData: Preferences): Preferences {
        val resolution = currentData[internalResolutionPreferenceKey]
        return currentData.toMutablePreferences().apply {
            remove(stringPreferencesKey("video_renderer"))
            if (resolution != null) {
                this[internalResolutionPreferenceKey] = 1
            }
        }
    }

    override suspend fun cleanUp() = Unit
}

private val Context.penguindsDataStore: DataStore<Preferences> by preferencesDataStore(
    name = "penguinds_settings",
    corruptionHandler = ReplaceFileCorruptionHandler { error ->
        Log.e("PenguinDS", "El archivo de preferencias está dañado; se restablecerá la configuración.", error)
        emptyPreferences()
    },
    produceMigrations = { listOf(removedVideoOptionsMigration) },
)

private inline fun <reified T : Enum<T>> enumPreference(value: String?, default: T): T =
    value?.let { runCatching { enumValueOf<T>(it) }.getOrNull() } ?: default

class AppPreferences(private val context: Context) {
    private val storageDirectories = PenguinDSStorageDirectories(context).apply {
        ensureCreated()
    }

    private object Keys {
        // General
        val THEME_MODE = stringPreferencesKey("theme_mode")
        val RECEIVE_UPDATES = booleanPreferencesKey("receive_updates")
        val LAST_UPDATE_CHECK = longPreferencesKey("last_update_check")
        val FAST_FORWARD_MULTIPLIER = intPreferencesKey("fast_forward_multiplier")
        val FAST_FORWARD_FRAME_SKIP = booleanPreferencesKey("fast_forward_frame_skip")
        val SHOW_FAST_FORWARD_INDICATOR = booleanPreferencesKey("show_fast_forward_indicator")
        val SUSTAINED_PERFORMANCE = booleanPreferencesKey("sustained_performance")

        // ROMs
        val ROM_DIRECTORY_URI = stringPreferencesKey("rom_directory_uri")
        val ROM_SORT_ORDER = stringPreferencesKey("rom_sort_order")

        // Saves
        val USE_ROM_FOLDER_SAVES = booleanPreferencesKey("use_rom_folder_saves")
        val SAVE_DIRECTORY_URI = stringPreferencesKey("save_directory_uri")
        val SAVESTATE_DIRECTORY_URI = stringPreferencesKey("savestate_directory_uri")
        val CONFIRM_SAVESTATE_OVERWRITE = booleanPreferencesKey("confirm_savestate_overwrite")
        val CONFIRM_SAVESTATE_LOAD = booleanPreferencesKey("confirm_savestate_load")
        val INCLUDE_SAVESTATE_SRAM = booleanPreferencesKey("include_savestate_sram")

        // System
        val FIRMWARE_USERNAME = stringPreferencesKey("firmware_username")
        val FIRMWARE_LANGUAGE = intPreferencesKey("firmware_language")
        val FIRMWARE_BIRTHDAY_MONTH = intPreferencesKey("firmware_birthday_month")
        val FIRMWARE_BIRTHDAY_DAY = intPreferencesKey("firmware_birthday_day")
        val FIRMWARE_FAVORITE_COLOR = intPreferencesKey("firmware_favorite_color")
        val USE_CUSTOM_BIOS = booleanPreferencesKey("use_custom_bios")
        val USE_JIT = booleanPreferencesKey("use_jit")
        val SYNC_RTC = booleanPreferencesKey("sync_rtc")

        // Video
        val INTERNAL_RESOLUTION = internalResolutionPreferenceKey
        val THREADED_RENDER = booleanPreferencesKey("threaded_render")
        val EDGE_MARKING_ENABLED = booleanPreferencesKey("edge_marking_enabled")
        val DEPTH_16_BIT = booleanPreferencesKey("depth_16_bit")
        val LOW_BANDWIDTH_RGB565 = booleanPreferencesKey("low_bandwidth_rgb565")
        val ADAPTIVE_PERFORMANCE = booleanPreferencesKey("adaptive_performance")
        val FRAME_SKIP_MODE = stringPreferencesKey("frame_skip_mode")
        val MAX_CONSECUTIVE_FRAME_SKIPS = intPreferencesKey("max_consecutive_frame_skips")
        val SAFE_FRAME_SKIP = booleanPreferencesKey("safe_frame_skip")
        val LOW_END_AUTO_CONFIG_CHECKED = booleanPreferencesKey("low_end_auto_config_checked")
        val VIDEO_FILTER = stringPreferencesKey("video_filter")
        val SHOW_FPS = booleanPreferencesKey("show_fps")
        val FPS_POSITION = stringPreferencesKey("fps_position")
        val SCREEN_ARRANGEMENT = stringPreferencesKey("screen_arrangement")
        val KEEP_MAIN_SCREEN_TOP = booleanPreferencesKey("keep_main_screen_top")
        val SCREEN_ROTATION = stringPreferencesKey("screen_rotation")
        val SCREEN_SIZING = stringPreferencesKey("screen_sizing")
        val SCREEN_GAP_PX = intPreferencesKey("screen_gap_px")
        val INTEGER_SCREEN_SCALE = booleanPreferencesKey("integer_screen_scale")
        val TOP_SCREEN_ASPECT = stringPreferencesKey("top_screen_aspect")
        val BOTTOM_SCREEN_ASPECT = stringPreferencesKey("bottom_screen_aspect")
        val CONTROLS_SCREEN_MODE = stringPreferencesKey("controls_screen_mode")

        // Audio
        val AUDIO_ENABLED = booleanPreferencesKey("audio_enabled")
        val AUDIO_VOLUME = intPreferencesKey("audio_volume")
        val AUDIO_LATENCY = stringPreferencesKey("audio_latency")
        val AUDIO_INTERPOLATION = intPreferencesKey("audio_interpolation")
        val AUDIO_BIT_DEPTH = intPreferencesKey("audio_bit_depth")
        val MIC_SOURCE = intPreferencesKey("mic_source")

        // Input
        val TOUCH_LAYOUT = stringPreferencesKey("touch_layout")
        val CONTROLLER_SKIN = stringPreferencesKey("controller_skin")
        val TOUCH_OPACITY = floatPreferencesKey("touch_opacity")
        val HAPTIC_FEEDBACK = booleanPreferencesKey("haptic_feedback")
        val LEFT_HANDED_MODE = booleanPreferencesKey("left_handed_mode")
        val HIDE_CONTROLS_WITH_GAMEPAD = booleanPreferencesKey("hide_controls_with_gamepad")
        val DISABLE_BACK_BUTTON = booleanPreferencesKey("disable_back_button")
        val DISABLE_MENU_BUTTON = booleanPreferencesKey("disable_menu_button")
        val CUSTOM_PLACEMENTS_PORTRAIT = stringPreferencesKey("custom_placements_portrait")
        val CUSTOM_PLACEMENTS_LANDSCAPE = stringPreferencesKey("custom_placements_landscape")
        val TOUCH_LAYOUT_PROFILES = stringPreferencesKey("touch_layout_profiles")
        val ACTIVE_TOUCH_LAYOUT_ID = stringPreferencesKey("active_touch_layout_id")
        val KEY_MAPPINGS = stringPreferencesKey("key_mappings")
        val GAME_PROFILES = stringPreferencesKey("game_profiles")
        val ROM_LAST_PLAYED = stringPreferencesKey("rom_last_played")
        val LAST_PLAYED_ROM_URI = stringPreferencesKey("last_played_rom_uri")
        val LAST_PLAYED_ROM_NAME = stringPreferencesKey("last_played_rom_name")

        // Multiplayer offline LAN
        val MP_ROLE = stringPreferencesKey("mp_role")
        val MP_GUEST_COUNT = intPreferencesKey("mp_guest_count")
        val MP_NET_PROFILE = intPreferencesKey("mp_net_profile")
        val MP_DELEGATE_AUDIO_SPU = booleanPreferencesKey("mp_delegate_audio_spu")
        val MP_ADAPTIVE_GUEST_SKIP = booleanPreferencesKey("mp_adaptive_guest_skip")
        val MP_ALLOW_SAVE_TRANSFER = booleanPreferencesKey("mp_allow_save_transfer")
        val MP_WANT_SAVE_ON_LEAVE = booleanPreferencesKey("mp_want_save_on_leave")
        val MP_LAST_HOST_IP = stringPreferencesKey("mp_last_host_ip")
        val MP_LAST_ROM_URI = stringPreferencesKey("mp_last_rom_uri")
        val MP_LAST_ROM_NAME = stringPreferencesKey("mp_last_rom_name")
        val MP_CALIBRATION_RECORD_JSON = stringPreferencesKey("mp_calibration_record_json")
        val MP_DIAGNOSTICS_JSON = stringPreferencesKey("mp_diagnostics_json")
        val MP_SESSION_EVENTS_JSONL = stringPreferencesKey("mp_session_events_jsonl")

        // Diagnostics & support (off by default)
        val DIAG_ENABLED = booleanPreferencesKey("diag_enabled")
        val DIAG_FOLDER_URI = stringPreferencesKey("diag_folder_uri")
        val DIAG_MAX_DURATION_MIN = intPreferencesKey("diag_max_duration_min")
        val DIAG_MAX_SIZE_MB = intPreferencesKey("diag_max_size_mb")

        val expectedTypes = mapOf(
            THEME_MODE.name to String::class.java,
            RECEIVE_UPDATES.name to Boolean::class.javaObjectType,
            LAST_UPDATE_CHECK.name to Long::class.javaObjectType,
            FAST_FORWARD_MULTIPLIER.name to Int::class.javaObjectType,
            FAST_FORWARD_FRAME_SKIP.name to Boolean::class.javaObjectType,
            SHOW_FAST_FORWARD_INDICATOR.name to Boolean::class.javaObjectType,
            SUSTAINED_PERFORMANCE.name to Boolean::class.javaObjectType,
            ROM_DIRECTORY_URI.name to String::class.java,
            ROM_SORT_ORDER.name to String::class.java,
            USE_ROM_FOLDER_SAVES.name to Boolean::class.javaObjectType,
            SAVE_DIRECTORY_URI.name to String::class.java,
            SAVESTATE_DIRECTORY_URI.name to String::class.java,
            CONFIRM_SAVESTATE_OVERWRITE.name to Boolean::class.javaObjectType,
            CONFIRM_SAVESTATE_LOAD.name to Boolean::class.javaObjectType,
            INCLUDE_SAVESTATE_SRAM.name to Boolean::class.javaObjectType,
            FIRMWARE_USERNAME.name to String::class.java,
            FIRMWARE_LANGUAGE.name to Int::class.javaObjectType,
            FIRMWARE_BIRTHDAY_MONTH.name to Int::class.javaObjectType,
            FIRMWARE_BIRTHDAY_DAY.name to Int::class.javaObjectType,
            FIRMWARE_FAVORITE_COLOR.name to Int::class.javaObjectType,
            USE_CUSTOM_BIOS.name to Boolean::class.javaObjectType,
            USE_JIT.name to Boolean::class.javaObjectType,
            SYNC_RTC.name to Boolean::class.javaObjectType,
            INTERNAL_RESOLUTION.name to Int::class.javaObjectType,
            THREADED_RENDER.name to Boolean::class.javaObjectType,
            EDGE_MARKING_ENABLED.name to Boolean::class.javaObjectType,
            DEPTH_16_BIT.name to Boolean::class.javaObjectType,
            LOW_BANDWIDTH_RGB565.name to Boolean::class.javaObjectType,
            ADAPTIVE_PERFORMANCE.name to Boolean::class.javaObjectType,
            FRAME_SKIP_MODE.name to String::class.java,
            MAX_CONSECUTIVE_FRAME_SKIPS.name to Int::class.javaObjectType,
            SAFE_FRAME_SKIP.name to Boolean::class.javaObjectType,
            LOW_END_AUTO_CONFIG_CHECKED.name to Boolean::class.javaObjectType,
            VIDEO_FILTER.name to String::class.java,
            SHOW_FPS.name to Boolean::class.javaObjectType,
            FPS_POSITION.name to String::class.java,
            SCREEN_ARRANGEMENT.name to String::class.java,
            KEEP_MAIN_SCREEN_TOP.name to Boolean::class.javaObjectType,
            SCREEN_ROTATION.name to String::class.java,
            SCREEN_SIZING.name to String::class.java,
            SCREEN_GAP_PX.name to Int::class.javaObjectType,
            INTEGER_SCREEN_SCALE.name to Boolean::class.javaObjectType,
            TOP_SCREEN_ASPECT.name to String::class.java,
            BOTTOM_SCREEN_ASPECT.name to String::class.java,
            CONTROLS_SCREEN_MODE.name to String::class.java,
            AUDIO_ENABLED.name to Boolean::class.javaObjectType,
            AUDIO_VOLUME.name to Int::class.javaObjectType,
            AUDIO_LATENCY.name to String::class.java,
            AUDIO_INTERPOLATION.name to Int::class.javaObjectType,
            AUDIO_BIT_DEPTH.name to Int::class.javaObjectType,
            MIC_SOURCE.name to Int::class.javaObjectType,
            TOUCH_LAYOUT.name to String::class.java,
            CONTROLLER_SKIN.name to String::class.java,
            TOUCH_OPACITY.name to Float::class.javaObjectType,
            HAPTIC_FEEDBACK.name to Boolean::class.javaObjectType,
            LEFT_HANDED_MODE.name to Boolean::class.javaObjectType,
            HIDE_CONTROLS_WITH_GAMEPAD.name to Boolean::class.javaObjectType,
            DISABLE_BACK_BUTTON.name to Boolean::class.javaObjectType,
            DISABLE_MENU_BUTTON.name to Boolean::class.javaObjectType,
            CUSTOM_PLACEMENTS_PORTRAIT.name to String::class.java,
            CUSTOM_PLACEMENTS_LANDSCAPE.name to String::class.java,
            TOUCH_LAYOUT_PROFILES.name to String::class.java,
            ACTIVE_TOUCH_LAYOUT_ID.name to String::class.java,
            KEY_MAPPINGS.name to String::class.java,
            GAME_PROFILES.name to String::class.java,
            ROM_LAST_PLAYED.name to String::class.java,
            LAST_PLAYED_ROM_URI.name to String::class.java,
            LAST_PLAYED_ROM_NAME.name to String::class.java,
            MP_ROLE.name to String::class.java,
            MP_GUEST_COUNT.name to Int::class.javaObjectType,
            MP_NET_PROFILE.name to Int::class.javaObjectType,
            MP_DELEGATE_AUDIO_SPU.name to Boolean::class.javaObjectType,
            MP_ADAPTIVE_GUEST_SKIP.name to Boolean::class.javaObjectType,
            MP_ALLOW_SAVE_TRANSFER.name to Boolean::class.javaObjectType,
            MP_WANT_SAVE_ON_LEAVE.name to Boolean::class.javaObjectType,
            MP_LAST_HOST_IP.name to String::class.java,
            MP_LAST_ROM_URI.name to String::class.java,
            MP_LAST_ROM_NAME.name to String::class.java,
            MP_CALIBRATION_RECORD_JSON.name to String::class.java,
            MP_DIAGNOSTICS_JSON.name to String::class.java,
            MP_SESSION_EVENTS_JSONL.name to String::class.java,
        )
    }

    val config: Flow<PenguinDSConfig> = context.penguindsDataStore.data.map { prefs ->
        try {
        val theme = when (prefs[Keys.THEME_MODE]) {
            ThemeMode.LIGHT.name -> ThemeMode.LIGHT
            ThemeMode.DARK.name -> ThemeMode.DARK
            else -> ThemeMode.SYSTEM
        }
        val sort = when (prefs[Keys.ROM_SORT_ORDER]) {
            RomSortOrder.ALPHABETICAL_ZA.name -> RomSortOrder.ALPHABETICAL_ZA
            else -> RomSortOrder.ALPHABETICAL_AZ
        }
        val filter = when (prefs[Keys.VIDEO_FILTER]) {
            VideoFilterMode.NEAREST.name -> VideoFilterMode.NEAREST
            else -> VideoFilterMode.LINEAR
        }
        val fpsPos = runCatching {
            FpsCounterPosition.valueOf(prefs[Keys.FPS_POSITION] ?: FpsCounterPosition.TOP_LEFT.name)
        }.getOrDefault(FpsCounterPosition.TOP_LEFT)
        val latency = runCatching {
            AudioLatencyMode.valueOf(prefs[Keys.AUDIO_LATENCY] ?: AudioLatencyMode.LOW.name)
        }.getOrDefault(AudioLatencyMode.LOW)
        val touchLayout = runCatching {
            TouchControlsLayout.valueOf(prefs[Keys.TOUCH_LAYOUT] ?: TouchControlsLayout.STANDARD.name)
        }.getOrDefault(TouchControlsLayout.STANDARD)
        val defaultTouchLayout = TouchLayoutProfile.default(
            preset = touchLayout,
            opacity = (prefs[Keys.TOUCH_OPACITY] ?: 0.45f)
                .takeIf(Float::isFinite)
                ?.coerceIn(0.15f, 1f)
                ?: 0.45f,
        )
        val storedTouchLayouts = deserializeTouchLayoutProfiles(prefs[Keys.TOUCH_LAYOUT_PROFILES])
        val touchLayoutProfiles = if (storedTouchLayouts.isEmpty()) {
            listOf(defaultTouchLayout)
        } else if (storedTouchLayouts.any { it.id == TouchLayoutProfile.DEFAULT_ID }) {
            storedTouchLayouts
        } else {
            listOf(defaultTouchLayout) + storedTouchLayouts
        }
        val activeTouchLayoutId = prefs[Keys.ACTIVE_TOUCH_LAYOUT_ID]
            ?.takeIf { id -> touchLayoutProfiles.any { it.id == id } }
            ?: TouchLayoutProfile.DEFAULT_ID
        val activeTouchLayout = touchLayoutProfiles.first { it.id == activeTouchLayoutId }
        val activePortraitPlacements = activeTouchLayout.portraitPlacements.toMutableMap()
        val activeLandscapePlacements = activeTouchLayout.landscapePlacements.toMutableMap()
        val activeComponentIds = activeTouchLayout.components.flatMapTo(mutableSetOf()) { id ->
            ControlGroupId.forControl(id)?.members ?: listOf(id)
        }
        ControlId.values().filterNot { it in activeComponentIds }.forEach { id ->
            val existingPortrait = activePortraitPlacements[id]
            val existingLandscape = activeLandscapePlacements[id]
            activePortraitPlacements[id] = existingPortrait?.copy(visible = false)
                ?: CustomControlPlacement(0.5f, 0.5f, 1f, 1f, false)
            activeLandscapePlacements[id] = existingLandscape?.copy(visible = false)
                ?: CustomControlPlacement(0.5f, 0.5f, 1f, 1f, false)
        }
        PenguinDSConfig(
            themeMode = theme,
            receiveUpdates = prefs[Keys.RECEIVE_UPDATES] ?: true,
            sustainedPerformanceMode = prefs[Keys.SUSTAINED_PERFORMANCE] ?: false,
            romDirectoryUri = prefs[Keys.ROM_DIRECTORY_URI] ?: storageDirectories.defaultRomsUri(),
            romSortOrder = sort,
            useRomFolderForSaves = prefs[Keys.USE_ROM_FOLDER_SAVES] ?: false,
            saveDirectoryUri = prefs[Keys.SAVE_DIRECTORY_URI],
            savestateDirectoryUri = prefs[Keys.SAVESTATE_DIRECTORY_URI],
            confirmSavestateOverwrite = prefs[Keys.CONFIRM_SAVESTATE_OVERWRITE] ?: false,
            confirmSavestateLoad = prefs[Keys.CONFIRM_SAVESTATE_LOAD] ?: false,
            includeSavestateSram = prefs[Keys.INCLUDE_SAVESTATE_SRAM] ?: true,
            firmwareUsername = prefs[Keys.FIRMWARE_USERNAME] ?: PenguinDSSettings.getFirmwareUsername(context),
            firmwareLanguage = FirmwareLanguage.fromCode(prefs[Keys.FIRMWARE_LANGUAGE] ?: FirmwareLanguage.SPANISH.code),
            firmwareBirthdayMonth = (prefs[Keys.FIRMWARE_BIRTHDAY_MONTH] ?: 1).coerceIn(1, 12),
            firmwareBirthdayDay = (prefs[Keys.FIRMWARE_BIRTHDAY_DAY] ?: 1).coerceIn(1, 31),
            firmwareFavoriteColor = (prefs[Keys.FIRMWARE_FAVORITE_COLOR] ?: 11).coerceIn(0, 15),
            useCustomBios = prefs[Keys.USE_CUSTOM_BIOS] ?: false,
            useJit = prefs[Keys.USE_JIT] ?: true,
            syncRtc = prefs[Keys.SYNC_RTC] ?: true,
            threadedRender = prefs[Keys.THREADED_RENDER] ?: true,
            edgeMarkingEnabled = prefs[Keys.EDGE_MARKING_ENABLED] ?: true,
            depth16Bit = prefs[Keys.DEPTH_16_BIT] ?: false,
            lowBandwidthRgb565 = prefs[Keys.LOW_BANDWIDTH_RGB565] ?: false,
            adaptivePerformance = prefs[Keys.ADAPTIVE_PERFORMANCE] ?: false,
            frameSkipMode = enumPreference(prefs[Keys.FRAME_SKIP_MODE], FrameSkipMode.NONE),
            maxConsecutiveFrameSkips = (prefs[Keys.MAX_CONSECUTIVE_FRAME_SKIPS] ?: 0).coerceIn(0, 9),
            safeFrameSkip = prefs[Keys.SAFE_FRAME_SKIP] ?: true,
            videoFilter = filter,
            showFpsCounter = prefs[Keys.SHOW_FPS] ?: false,
            fpsPosition = fpsPos,
            screenArrangement = when (enumPreference(
                prefs[Keys.SCREEN_ARRANGEMENT],
                ScreenArrangement.VERTICAL,
            )) {
                ScreenArrangement.HORIZONTAL -> ScreenArrangement.HORIZONTAL
                else -> ScreenArrangement.VERTICAL
            },
            keepMainScreenTop = false,
            screenRotation = enumPreference(
                prefs[Keys.SCREEN_ROTATION],
                ScreenRotation.DEG_0,
            ),
            screenSizing = enumPreference(
                prefs[Keys.SCREEN_SIZING],
                ScreenSizing.EVEN,
            ),
            screenGapPx = (prefs[Keys.SCREEN_GAP_PX] ?: 12).coerceIn(0, 64),
            integerScreenScale = prefs[Keys.INTEGER_SCREEN_SCALE] ?: false,
            topScreenAspect = enumPreference(
                prefs[Keys.TOP_SCREEN_ASPECT],
                ScreenAspect.NATIVE,
            ),
            bottomScreenAspect = enumPreference(
                prefs[Keys.BOTTOM_SCREEN_ASPECT],
                ScreenAspect.NATIVE,
            ),
            controlsScreenMode = enumPreference(
                prefs[Keys.CONTROLS_SCREEN_MODE],
                ControlsScreenMode.BELOW,
            ),
            audioEnabled = prefs[Keys.AUDIO_ENABLED] ?: true,
            audioVolume = (prefs[Keys.AUDIO_VOLUME] ?: 100).coerceIn(0, 100),
            audioLatency = latency,
            audioInterpolation = AudioInterpolationMode.fromNative(
                prefs[Keys.AUDIO_INTERPOLATION] ?: AudioInterpolationMode.NONE.nativeCode,
            ),
            audioBitDepth = AudioBitDepthMode.fromNative(
                prefs[Keys.AUDIO_BIT_DEPTH] ?: AudioBitDepthMode.AUTOMATIC.nativeCode,
            ),
            micSource = MicSourceMode.fromNative(prefs[Keys.MIC_SOURCE] ?: MicSourceMode.SILENCE.nativeCode),
            touchLayout = activeTouchLayout.preset,
            controllerSkin = enumPreference(prefs[Keys.CONTROLLER_SKIN], ControllerSkin.DARK),
            touchOpacity = activeTouchLayout.opacity.coerceIn(0.15f, 1f),
            touchButtonScale = activeTouchLayout.buttonScale.coerceIn(0.5f, 2f),
            touchComponentScalesPortrait = activeTouchLayout.componentScalesPortrait,
            touchComponentScalesLandscape = activeTouchLayout.componentScalesLandscape,
            touchHiddenControls = activeTouchLayout.hiddenControls,
            hapticFeedback = prefs[Keys.HAPTIC_FEEDBACK] ?: true,
            leftHandedMode = prefs[Keys.LEFT_HANDED_MODE] ?: false,
            hideControlsWithGamepad = prefs[Keys.HIDE_CONTROLS_WITH_GAMEPAD] ?: true,
            disableBackButton = prefs[Keys.DISABLE_BACK_BUTTON] ?: false,
            customPlacementsPortrait = activePortraitPlacements,
            customPlacementsLandscape = activeLandscapePlacements,
            touchLayoutProfiles = touchLayoutProfiles,
            activeTouchLayoutId = activeTouchLayoutId,
            keyMappings = deserializeKeyMappings(prefs[Keys.KEY_MAPPINGS]),
            gameProfiles = deserializeGameProfiles(prefs[Keys.GAME_PROFILES]),
            mpRole = enumPreference(prefs[Keys.MP_ROLE], MultiplayerRole.SINGLE),
            mpGuestCount = (prefs[Keys.MP_GUEST_COUNT] ?: 1).coerceIn(1, 7),
            mpNetProfile = MultiplayerNetProfile.HIGH_QUALITY,
            mpDelegateAudioSpu = prefs[Keys.MP_DELEGATE_AUDIO_SPU] ?: false,
            mpAdaptiveGuestSkip = prefs[Keys.MP_ADAPTIVE_GUEST_SKIP] ?: true,
            mpAllowSaveTransfer = prefs[Keys.MP_ALLOW_SAVE_TRANSFER] ?: true,
            mpWantSaveOnLeave = prefs[Keys.MP_WANT_SAVE_ON_LEAVE] ?: true,
            mpLastHostIp = prefs[Keys.MP_LAST_HOST_IP].orEmpty(),
            mpLastRomUri = prefs[Keys.MP_LAST_ROM_URI] ?: prefs[Keys.LAST_PLAYED_ROM_URI],
            mpLastRomName = prefs[Keys.MP_LAST_ROM_NAME] ?: prefs[Keys.LAST_PLAYED_ROM_NAME],
            mpCalibrationRecordJson = prefs[Keys.MP_CALIBRATION_RECORD_JSON],
            mpDiagnosticsJson = prefs[Keys.MP_DIAGNOSTICS_JSON],
            mpSessionEventsJsonl = prefs[Keys.MP_SESSION_EVENTS_JSONL].orEmpty(),
            diagnosticsEnabled = prefs[Keys.DIAG_ENABLED] ?: false,
            diagnosticsFolderUri = prefs[Keys.DIAG_FOLDER_URI],
            diagnosticsMaxDurationMinutes = (prefs[Keys.DIAG_MAX_DURATION_MIN] ?: 15).coerceIn(0, 240),
            diagnosticsMaxSizeMb = (prefs[Keys.DIAG_MAX_SIZE_MB] ?: 100).coerceIn(10, 500),
        )
        } catch (error: Exception) {
            Log.e("PenguinDS", "No se pudieron leer las preferencias; se usarán los valores predeterminados.", error)
            PenguinDSConfig()
        }
    }

    val themeMode: Flow<ThemeMode> = config.map { it.themeMode }
    val romDirectoryUri: Flow<String?> = config.map { it.romDirectoryUri }
    val romSortOrder: Flow<RomSortOrder> = config.map { it.romSortOrder }
    val firmwareUsername: Flow<String> = config.map { it.firmwareUsername }
    val lastPlayedByRomUri: Flow<Map<String, Long>> = context.penguindsDataStore.data.map { prefs ->
        deserializeLastPlayed(prefs[Keys.ROM_LAST_PLAYED])
    }

    suspend fun setThemeMode(mode: ThemeMode) {
        context.penguindsDataStore.edit { it[Keys.THEME_MODE] = mode.name }
    }

    suspend fun setDiagnosticsEnabled(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.DIAG_ENABLED] = enabled }
    }

    suspend fun setDiagnosticsFolderUri(uri: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (uri.isNullOrBlank()) prefs.remove(Keys.DIAG_FOLDER_URI)
            else prefs[Keys.DIAG_FOLDER_URI] = uri
        }
    }

    suspend fun setDiagnosticsMaxDurationMinutes(minutes: Int) {
        context.penguindsDataStore.edit { it[Keys.DIAG_MAX_DURATION_MIN] = minutes.coerceIn(0, 240) }
    }

    suspend fun setDiagnosticsMaxSizeMb(sizeMb: Int) {
        context.penguindsDataStore.edit { it[Keys.DIAG_MAX_SIZE_MB] = sizeMb.coerceIn(10, 500) }
    }

    suspend fun setMpRole(role: MultiplayerRole) {
        context.penguindsDataStore.edit { it[Keys.MP_ROLE] = role.name }
    }

    suspend fun setMpGuestCount(count: Int) {
        context.penguindsDataStore.edit { it[Keys.MP_GUEST_COUNT] = count.coerceIn(1, 7) }
    }

    suspend fun setMpNetProfile(profile: MultiplayerNetProfile) {
        context.penguindsDataStore.edit { it[Keys.MP_NET_PROFILE] = profile.nativeCode }
    }

    suspend fun setMpDelegateAudioSpu(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.MP_DELEGATE_AUDIO_SPU] = enabled }
    }

    suspend fun setMpAdaptiveGuestSkip(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.MP_ADAPTIVE_GUEST_SKIP] = enabled }
    }

    suspend fun setMpAllowSaveTransfer(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.MP_ALLOW_SAVE_TRANSFER] = enabled }
    }

    suspend fun setMpWantSaveOnLeave(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.MP_WANT_SAVE_ON_LEAVE] = enabled }
    }

    suspend fun setMpLastHostIp(ip: String) {
        context.penguindsDataStore.edit { it[Keys.MP_LAST_HOST_IP] = ip.trim() }
    }

    suspend fun setMpLastRom(uri: String?, name: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (uri.isNullOrBlank()) prefs.remove(Keys.MP_LAST_ROM_URI) else prefs[Keys.MP_LAST_ROM_URI] = uri
            if (name.isNullOrBlank()) prefs.remove(Keys.MP_LAST_ROM_NAME) else prefs[Keys.MP_LAST_ROM_NAME] = name
        }
    }

    suspend fun setMpCalibrationRecord(json: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (json.isNullOrBlank()) prefs.remove(Keys.MP_CALIBRATION_RECORD_JSON)
            else prefs[Keys.MP_CALIBRATION_RECORD_JSON] = json
        }
    }

    suspend fun setMpDiagnosticsJson(json: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (json.isNullOrBlank()) prefs.remove(Keys.MP_DIAGNOSTICS_JSON)
            else prefs[Keys.MP_DIAGNOSTICS_JSON] = json
        }
    }

    suspend fun setMpSessionEventsJsonl(jsonl: String) {
        context.penguindsDataStore.edit { prefs ->
            if (jsonl.isBlank()) prefs.remove(Keys.MP_SESSION_EVENTS_JSONL)
            else prefs[Keys.MP_SESSION_EVENTS_JSONL] = jsonl
        }
    }

    suspend fun appendMpSessionEventsJsonl(newLines: String) {
        if (newLines.isBlank()) return
        context.penguindsDataStore.edit { prefs ->
            val current = prefs[Keys.MP_SESSION_EVENTS_JSONL].orEmpty()
            val combined = if (current.isBlank()) newLines.trim() else current.trimEnd() + "\n" + newLines.trim()
            // Limite defensivo de persistencia local (~256 KiB).
            prefs[Keys.MP_SESSION_EVENTS_JSONL] = if (combined.length > 262_144) {
                combined.takeLast(262_144).substringAfter('\n', combined.takeLast(262_144))
            } else {
                combined
            }
        }
    }

    suspend fun setReceiveUpdates(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.RECEIVE_UPDATES] = enabled }
    }

    suspend fun claimDailyUpdateCheck(nowMillis: Long): Boolean {
        var claimed = false
        context.penguindsDataStore.edit { prefs ->
            val lastCheck = prefs[Keys.LAST_UPDATE_CHECK] ?: 0L
            if (nowMillis >= lastCheck && nowMillis - lastCheck >= UPDATE_CHECK_INTERVAL_MILLIS) {
                prefs[Keys.LAST_UPDATE_CHECK] = nowMillis
                claimed = true
            }
        }
        return claimed
    }

    suspend fun migrateLegacySettings() {
        val legacyKeys = setOf("renderer_mode", "internal_resolution", "screen_display_mode")
        context.penguindsDataStore.edit { prefs ->
            val invalidTypeKeys = prefs.asMap().filter { (key, value) ->
                Keys.expectedTypes[key.name]?.isInstance(value) == false
            }.keys
            if (invalidTypeKeys.isNotEmpty()) {
                Log.e("PenguinDS", "Se eliminarán ${invalidTypeKeys.size} preferencias con tipos incompatibles.")
                invalidTypeKeys.forEach { key -> prefs.remove(key) }
            }
            prefs.asMap().keys
                .filter { it.name in legacyKeys }
                .forEach { prefs.remove(it) }

            val storedLayout = prefs[Keys.TOUCH_LAYOUT_PROFILES]
            if (storedLayout != null) {
                val storedVersion = try {
                    JSONObject(storedLayout).optInt("version", 0)
                } catch (_: org.json.JSONException) {
                    0
                }
                val profiles = deserializeTouchLayoutProfiles(storedLayout)
                if (
                    storedVersion <= TOUCH_LAYOUT_DATA_VERSION &&
                    (storedVersion < TOUCH_LAYOUT_DATA_VERSION || profiles.isEmpty())
                ) {
                    if (profiles.isEmpty()) {
                        Log.w("PenguinDS", "El diseño táctil guardado no es válido; se restaurará el predeterminado.")
                    }
                    migrateTouchLayoutProfiles(storedVersion, profiles)?.let { migrated ->
                        prefs[Keys.TOUCH_LAYOUT_PROFILES] = serializeTouchLayoutProfiles(migrated)
                    }
                }
            }
        }
    }

    suspend fun setSustainedPerformanceMode(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.SUSTAINED_PERFORMANCE] = enabled }
    }

    suspend fun setRomDirectoryUri(uri: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (uri.isNullOrBlank()) prefs.remove(Keys.ROM_DIRECTORY_URI)
            else prefs[Keys.ROM_DIRECTORY_URI] = uri
        }
    }

    suspend fun setRomSortOrder(order: RomSortOrder) {
        context.penguindsDataStore.edit { it[Keys.ROM_SORT_ORDER] = order.name }
    }

    suspend fun setUseRomFolderForSaves(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.USE_ROM_FOLDER_SAVES] = enabled }
    }

    suspend fun setSaveDirectoryUri(uri: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (uri.isNullOrBlank()) prefs.remove(Keys.SAVE_DIRECTORY_URI)
            else prefs[Keys.SAVE_DIRECTORY_URI] = uri
        }
    }

    suspend fun setSavestateDirectoryUri(uri: String?) {
        context.penguindsDataStore.edit { prefs ->
            if (uri.isNullOrBlank()) prefs.remove(Keys.SAVESTATE_DIRECTORY_URI)
            else prefs[Keys.SAVESTATE_DIRECTORY_URI] = uri
        }
    }

    suspend fun setConfirmSavestateOverwrite(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.CONFIRM_SAVESTATE_OVERWRITE] = enabled }
    }

    suspend fun setConfirmSavestateLoad(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.CONFIRM_SAVESTATE_LOAD] = enabled }
    }

    suspend fun setIncludeSavestateSram(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.INCLUDE_SAVESTATE_SRAM] = enabled }
    }

    suspend fun setFirmwareUsername(rawName: String) {
        val clean = PenguinDSSettings.setFirmwareUsername(context, rawName)
        context.penguindsDataStore.edit { it[Keys.FIRMWARE_USERNAME] = clean }
    }

    suspend fun setFirmwareLanguage(language: FirmwareLanguage) {
        context.penguindsDataStore.edit { it[Keys.FIRMWARE_LANGUAGE] = language.code }
    }

    suspend fun setFirmwareBirthday(month: Int, day: Int) {
        val safeMonth = month.coerceIn(1, 12)
        val safeDay = day.coerceIn(1, maxDaysInMonth(safeMonth))
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.FIRMWARE_BIRTHDAY_MONTH] = safeMonth
            prefs[Keys.FIRMWARE_BIRTHDAY_DAY] = safeDay
        }
    }

    suspend fun setFirmwareFavoriteColor(colorIndex: Int) {
        context.penguindsDataStore.edit { it[Keys.FIRMWARE_FAVORITE_COLOR] = colorIndex.coerceIn(0, 15) }
    }

    suspend fun setUseCustomBios(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.USE_CUSTOM_BIOS] = enabled }
    }

    suspend fun setUseJit(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.USE_JIT] = enabled }
    }

    suspend fun setSyncRtc(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.SYNC_RTC] = enabled }
    }

    suspend fun setThreadedRender(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.THREADED_RENDER] = enabled }
    }

    suspend fun setEdgeMarkingEnabled(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.EDGE_MARKING_ENABLED] = enabled }
    }

    suspend fun setDepth16Bit(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.DEPTH_16_BIT] = enabled }
    }

    suspend fun setLowBandwidthRgb565(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.LOW_BANDWIDTH_RGB565] = enabled }
    }

    suspend fun setAdaptivePerformance(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.ADAPTIVE_PERFORMANCE] = enabled }
    }

    suspend fun setFrameSkipMode(mode: FrameSkipMode) {
        context.penguindsDataStore.edit { it[Keys.FRAME_SKIP_MODE] = mode.name }
    }

    suspend fun setMaxConsecutiveFrameSkips(count: Int) {
        context.penguindsDataStore.edit { it[Keys.MAX_CONSECUTIVE_FRAME_SKIPS] = count.coerceIn(0, 9) }
    }

    suspend fun setSafeFrameSkip(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.SAFE_FRAME_SKIP] = enabled }
    }

    suspend fun applyLowEndPreset() {
        context.penguindsDataStore.edit { prefs ->
            applyLowEndPresetTo(prefs)
        }
    }

    suspend fun applyLowEndDefaultsIfNeeded() {
        // Desactivado: el usuario ajusta manualmente las opciones de rendimiento.
    }

    private fun applyLowEndPresetTo(prefs: MutablePreferences) {
        prefs[Keys.THREADED_RENDER] = true
        prefs[Keys.EDGE_MARKING_ENABLED] = false
        prefs[Keys.DEPTH_16_BIT] = true
        prefs[Keys.LOW_BANDWIDTH_RGB565] = true
        prefs[Keys.ADAPTIVE_PERFORMANCE] = false
        prefs[Keys.FRAME_SKIP_MODE] = FrameSkipMode.AUTOMATIC.name
        prefs[Keys.MAX_CONSECUTIVE_FRAME_SKIPS] = 3
        prefs[Keys.SAFE_FRAME_SKIP] = true
        prefs[Keys.FAST_FORWARD_FRAME_SKIP] = true
        prefs[Keys.VIDEO_FILTER] = VideoFilterMode.NEAREST.name
        prefs[Keys.AUDIO_INTERPOLATION] = AudioInterpolationMode.NONE.nativeCode
        prefs[Keys.AUDIO_LATENCY] = AudioLatencyMode.HIGH.name
    }

    private fun isLowEndDevice(): Boolean {
        val activityManager = context.getSystemService(ActivityManager::class.java) ?: return false
        if (activityManager.isLowRamDevice) return true
        val memoryInfo = ActivityManager.MemoryInfo()
        activityManager.getMemoryInfo(memoryInfo)
        if (memoryInfo.totalMem <= 0L) return false
        val totalGiB = memoryInfo.totalMem / (1024.0 * 1024.0 * 1024.0)
        val cores = Runtime.getRuntime().availableProcessors()
        return totalGiB <= 2.2 || (cores <= 4 && totalGiB <= 3.2)
    }

    suspend fun setVideoFilter(filter: VideoFilterMode) {
        context.penguindsDataStore.edit { it[Keys.VIDEO_FILTER] = filter.name }
    }

    suspend fun setGameProfile(gameKey: String, profile: GameProfile?) {
        if (gameKey.isBlank()) return
        context.penguindsDataStore.edit { prefs ->
            val current = deserializeGameProfiles(prefs[Keys.GAME_PROFILES]).toMutableMap()
            if (profile == null || profile.isEmpty()) {
                current.remove(gameKey)
            } else {
                current[gameKey] = profile
            }
            if (current.isEmpty()) {
                prefs.remove(Keys.GAME_PROFILES)
            } else {
                prefs[Keys.GAME_PROFILES] = serializeGameProfiles(current)
            }
        }
    }

    suspend fun setShowFpsCounter(show: Boolean) {
        context.penguindsDataStore.edit { it[Keys.SHOW_FPS] = show }
    }

    suspend fun setFpsPosition(position: FpsCounterPosition) {
        context.penguindsDataStore.edit { it[Keys.FPS_POSITION] = position.name }
    }

    suspend fun setScreenArrangement(arrangement: ScreenArrangement) {
        context.penguindsDataStore.edit { it[Keys.SCREEN_ARRANGEMENT] = arrangement.name }
    }

    suspend fun setKeepMainScreenTop(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.KEEP_MAIN_SCREEN_TOP] = enabled }
    }

    suspend fun setScreenRotation(rotation: ScreenRotation) {
        context.penguindsDataStore.edit { it[Keys.SCREEN_ROTATION] = rotation.name }
    }

    suspend fun setScreenSizing(sizing: ScreenSizing) {
        context.penguindsDataStore.edit { it[Keys.SCREEN_SIZING] = sizing.name }
    }

    suspend fun setScreenGapPx(gapPx: Int) {
        context.penguindsDataStore.edit { it[Keys.SCREEN_GAP_PX] = gapPx.coerceIn(0, 64) }
    }

    suspend fun setIntegerScreenScale(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.INTEGER_SCREEN_SCALE] = enabled }
    }

    suspend fun setScreenAspect(isTop: Boolean, aspect: ScreenAspect) {
        context.penguindsDataStore.edit { prefs ->
            prefs[if (isTop) Keys.TOP_SCREEN_ASPECT else Keys.BOTTOM_SCREEN_ASPECT] = aspect.name
        }
    }

    suspend fun setControlsScreenMode(mode: ControlsScreenMode) {
        context.penguindsDataStore.edit { it[Keys.CONTROLS_SCREEN_MODE] = mode.name }
    }

    suspend fun applyStretchScreenPreset() {
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.TOP_SCREEN_ASPECT] = ScreenAspect.STRETCH.name
            prefs[Keys.BOTTOM_SCREEN_ASPECT] = ScreenAspect.STRETCH.name
            prefs[Keys.SCREEN_GAP_PX] = 0
            prefs[Keys.INTEGER_SCREEN_SCALE] = false
            prefs[Keys.CONTROLS_SCREEN_MODE] = ControlsScreenMode.OVERLAY.name
        }
    }

    suspend fun setAudioVolume(volume: Int) {
        context.penguindsDataStore.edit { it[Keys.AUDIO_VOLUME] = volume.coerceIn(0, 100) }
    }

    suspend fun setAudioEnabled(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.AUDIO_ENABLED] = enabled }
    }

    suspend fun setAudioLatency(latency: AudioLatencyMode) {
        context.penguindsDataStore.edit { it[Keys.AUDIO_LATENCY] = latency.name }
    }

    suspend fun setAudioInterpolation(interpolation: AudioInterpolationMode) {
        context.penguindsDataStore.edit { it[Keys.AUDIO_INTERPOLATION] = interpolation.nativeCode }
    }

    suspend fun setAudioBitDepth(bitDepth: AudioBitDepthMode) {
        context.penguindsDataStore.edit { it[Keys.AUDIO_BIT_DEPTH] = bitDepth.nativeCode }
    }

    suspend fun setMicSource(source: MicSourceMode) {
        context.penguindsDataStore.edit { it[Keys.MIC_SOURCE] = source.nativeCode }
    }

    suspend fun setTouchLayout(layout: TouchControlsLayout) {
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.TOUCH_LAYOUT] = layout.name
            updateActiveProfileLocked(prefs) { active ->
                active.copy(preset = layout, editedByUser = true)
            }
        }
    }

    suspend fun setTouchOpacity(opacity: Float) {
        val safeOpacity = if (opacity.isFinite()) opacity.coerceIn(0.15f, 1.0f) else 0.45f
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.TOUCH_OPACITY] = safeOpacity
            updateActiveProfileLocked(prefs) { active ->
                active.copy(opacity = safeOpacity, editedByUser = true)
            }
        }
    }

    suspend fun setHapticFeedback(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.HAPTIC_FEEDBACK] = enabled }
    }

    suspend fun setControllerSkin(skin: ControllerSkin) {
        context.penguindsDataStore.edit { it[Keys.CONTROLLER_SKIN] = skin.name }
    }

    suspend fun setLeftHandedMode(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.LEFT_HANDED_MODE] = enabled }
    }

    suspend fun setHideControlsWithGamepad(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.HIDE_CONTROLS_WITH_GAMEPAD] = enabled }
    }

    suspend fun setDisableBackButton(enabled: Boolean) {
        context.penguindsDataStore.edit { it[Keys.DISABLE_BACK_BUTTON] = enabled }
    }

    suspend fun setCustomPlacements(
        isLandscape: Boolean,
        placements: Map<ControlId, CustomControlPlacement>,
    ) {
        context.penguindsDataStore.edit { prefs ->
            val key = if (isLandscape) Keys.CUSTOM_PLACEMENTS_LANDSCAPE else Keys.CUSTOM_PLACEMENTS_PORTRAIT
            if (placements.isEmpty()) {
                prefs.remove(key)
            } else {
                prefs[key] = serializeCustomPlacements(placements)
            }
            updateActiveProfileLocked(prefs) { active ->
                if (isLandscape) {
                    active.copy(landscapePlacements = placements, editedByUser = true)
                } else {
                    active.copy(portraitPlacements = placements, editedByUser = true)
                }
            }
        }
    }

    suspend fun setTouchLayoutProfiles(profiles: List<TouchLayoutProfile>, activeId: String) {
        val (normalizedProfiles, selectedId) = normalizeProfiles(profiles, activeId)
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.TOUCH_LAYOUT_PROFILES] = serializeTouchLayoutProfiles(normalizedProfiles)
            prefs[Keys.ACTIVE_TOUCH_LAYOUT_ID] = selectedId
        }
    }

    suspend fun updateTouchLayoutProfiles(
        transform: (profiles: List<TouchLayoutProfile>, activeId: String) -> Pair<List<TouchLayoutProfile>, String>,
    ) {
        context.penguindsDataStore.edit { prefs ->
            val (currentProfiles, currentActiveId) = readProfilesLocked(prefs)
            val (nextProfiles, nextActiveId) = transform(currentProfiles, currentActiveId)
            val (normalizedProfiles, selectedId) = normalizeProfiles(nextProfiles, nextActiveId)
            prefs[Keys.TOUCH_LAYOUT_PROFILES] = serializeTouchLayoutProfiles(normalizedProfiles)
            prefs[Keys.ACTIVE_TOUCH_LAYOUT_ID] = selectedId
        }
    }

    suspend fun resetCustomPlacements(isLandscape: Boolean) {
        context.penguindsDataStore.edit { prefs ->
            val key = if (isLandscape) Keys.CUSTOM_PLACEMENTS_LANDSCAPE else Keys.CUSTOM_PLACEMENTS_PORTRAIT
            prefs.remove(key)
            updateActiveProfileLocked(prefs) { active ->
                if (isLandscape) {
                    active.copy(
                        landscapePlacements = emptyMap(),
                        componentScalesLandscape = emptyMap(),
                    )
                } else {
                    active.copy(
                        portraitPlacements = emptyMap(),
                        componentScalesPortrait = emptyMap(),
                    )
                }
            }
        }
    }

    suspend fun recenterActiveTouchLayout() {
        context.penguindsDataStore.edit { prefs ->
            updateActiveProfileLocked(prefs) { active ->
                active.copy(
                    opacity = if (active.opacity.isFinite()) active.opacity.coerceIn(0.15f, 1f) else 0.45f,
                    buttonScale = if (active.buttonScale.isFinite()) active.buttonScale.coerceIn(0.5f, 2f) else 1f,
                    hiddenControls = active.hiddenControls,
                    portraitPlacements = sanitizePlacements(active.portraitPlacements),
                    landscapePlacements = sanitizePlacements(active.landscapePlacements),
                    componentScalesPortrait = active.componentScalesPortrait.mapValues { (_, s) ->
                        if (s.isFinite()) s.coerceIn(0.5f, 2f) else 1f
                    },
                    componentScalesLandscape = active.componentScalesLandscape.mapValues { (_, s) ->
                        if (s.isFinite()) s.coerceIn(0.5f, 2f) else 1f
                    },
                )
            }
        }
    }

    suspend fun resetActiveTouchLayoutToDefaults() {
        context.penguindsDataStore.edit { prefs ->
            updateActiveProfileLocked(prefs) { active ->
                active.resetToDefaults()
            }
            prefs.remove(Keys.CUSTOM_PLACEMENTS_PORTRAIT)
            prefs.remove(Keys.CUSTOM_PLACEMENTS_LANDSCAPE)
        }
    }

    private fun readProfilesLocked(prefs: Preferences): Pair<List<TouchLayoutProfile>, String> {
        val touchLayout = runCatching {
            TouchControlsLayout.valueOf(prefs[Keys.TOUCH_LAYOUT] ?: TouchControlsLayout.STANDARD.name)
        }.getOrDefault(TouchControlsLayout.STANDARD)
        val defaultOpacity = (prefs[Keys.TOUCH_OPACITY] ?: 0.45f)
            .takeIf(Float::isFinite)
            ?.coerceIn(0.15f, 1f)
            ?: 0.45f
        val defaultTouchLayout = TouchLayoutProfile.default(preset = touchLayout, opacity = defaultOpacity)
        val storedTouchLayouts = deserializeTouchLayoutProfiles(prefs[Keys.TOUCH_LAYOUT_PROFILES])
        val normalized = normalizeProfiles(
            if (storedTouchLayouts.isEmpty()) listOf(defaultTouchLayout) else storedTouchLayouts,
            prefs[Keys.ACTIVE_TOUCH_LAYOUT_ID] ?: TouchLayoutProfile.DEFAULT_ID,
            fallbackDefault = defaultTouchLayout,
        )
        return normalized
    }

    private fun updateActiveProfileLocked(
        prefs: MutablePreferences,
        transform: (TouchLayoutProfile) -> TouchLayoutProfile,
    ) {
        val (profiles, activeId) = readProfilesLocked(prefs)
        val updated = profiles.map { profile ->
            if (profile.id == activeId) transform(profile) else profile
        }
        val (normalizedProfiles, selectedId) = normalizeProfiles(updated, activeId)
        prefs[Keys.TOUCH_LAYOUT_PROFILES] = serializeTouchLayoutProfiles(normalizedProfiles)
        prefs[Keys.ACTIVE_TOUCH_LAYOUT_ID] = selectedId
    }

    private fun normalizeProfiles(
        profiles: List<TouchLayoutProfile>,
        activeId: String,
        fallbackDefault: TouchLayoutProfile = TouchLayoutProfile.default(),
    ): Pair<List<TouchLayoutProfile>, String> {
        val defaultProfile = profiles.firstOrNull { it.id == TouchLayoutProfile.DEFAULT_ID }
            ?: fallbackDefault
        val normalizedProfiles = (listOf(defaultProfile) + profiles.filter {
            it.id != TouchLayoutProfile.DEFAULT_ID
        }).distinctBy { it.id }
        val selectedId = activeId.takeIf { id -> normalizedProfiles.any { it.id == id } }
            ?: TouchLayoutProfile.DEFAULT_ID
        return normalizedProfiles to selectedId
    }

    private fun sanitizePlacements(
        placements: Map<ControlId, CustomControlPlacement>,
    ): Map<ControlId, CustomControlPlacement> = placements.mapValues { (_, placement) ->
        val safeX = if (placement.centerX.isFinite()) placement.centerX.coerceIn(0.05f, 0.95f) else 0.5f
        val safeY = if (placement.centerY.isFinite()) placement.centerY.coerceIn(0.05f, 0.95f) else 0.5f
        val safeScale = if (placement.scale.isFinite()) placement.scale.coerceIn(0.5f, 2f) else 1f
        val safeAlpha = if (placement.alpha.isFinite()) placement.alpha.coerceIn(0.15f, 1f) else 1f
        placement.copy(
            centerX = safeX,
            centerY = safeY,
            scale = safeScale,
            alpha = safeAlpha,
        )
    }

    suspend fun setKeyMapping(buttonMask: Int, keyCode: Int) {
        context.penguindsDataStore.edit { prefs ->
            val current = deserializeKeyMappings(prefs[Keys.KEY_MAPPINGS]).toMutableMap()
            if (com.penguinds.emu.ui.emulator.input.GamepadInputMapper.isValidPersistedCode(keyCode)) {
                current[buttonMask] = keyCode
            }
            prefs[Keys.KEY_MAPPINGS] = serializeKeyMappings(current)
        }
    }

    suspend fun resetKeyMappings() {
        context.penguindsDataStore.edit { prefs ->
            prefs.remove(Keys.KEY_MAPPINGS)
        }
    }

    suspend fun recordRomLaunched(uriString: String, timestampMs: Long = System.currentTimeMillis()) {
        context.penguindsDataStore.edit { prefs ->
            val current = deserializeLastPlayed(prefs[Keys.ROM_LAST_PLAYED]).toMutableMap()
            current[uriString] = timestampMs
            prefs[Keys.ROM_LAST_PLAYED] = serializeLastPlayed(current)
        }
    }

    suspend fun setLastPlayedRom(uriString: String, fileName: String) {
        context.penguindsDataStore.edit { prefs ->
            prefs[Keys.LAST_PLAYED_ROM_URI] = uriString
            prefs[Keys.LAST_PLAYED_ROM_NAME] = fileName
        }
    }

    private fun serializeLastPlayed(map: Map<String, Long>): String {
        val obj = JSONObject()
        map.forEach { (k, v) -> obj.put(k, v) }
        return obj.toString()
    }

    private fun deserializeLastPlayed(raw: String?): Map<String, Long> {
        if (raw.isNullOrBlank()) return emptyMap()
        return runCatching {
            val obj = JSONObject(raw)
            buildMap {
                val keys = obj.keys()
                while (keys.hasNext()) {
                    val key = keys.next()
                    val ts = obj.optLong(key, 0L)
                    if (ts > 0L) put(key, ts)
                }
            }
        }.getOrDefault(emptyMap())
    }

    suspend fun ensureLegacyMigrated() {
        val migratedName = PenguinDSSettings.loadAndMigrate(context)
        context.penguindsDataStore.edit { prefs ->
            if (prefs[Keys.FIRMWARE_USERNAME] == null) {
                prefs[Keys.FIRMWARE_USERNAME] = migratedName
            }
        }
    }

    private fun serializeKeyMappings(map: Map<Int, Int>): String =
        map.entries.joinToString(",") { "${it.key}:${it.value}" }

    private fun deserializeKeyMappings(raw: String?): Map<Int, Int> {
        if (raw.isNullOrBlank()) return PenguinDSConfig.DefaultKeyMappings
        val allowedButtons = PenguinDSConfig.DefaultKeyMappings.keys
        val result = PenguinDSConfig.DefaultKeyMappings.toMutableMap()
        raw.split(",").forEach { pair ->
            val parts = pair.split(":")
            if (parts.size == 2) {
                val btn = parts[0].toIntOrNull()
                val key = parts[1].toIntOrNull()
                if (btn != null && key != null && btn in allowedButtons &&
                    com.penguinds.emu.ui.emulator.input.GamepadInputMapper.isValidPersistedCode(key)
                ) {
                    result[btn] = key
                }
            }
        }
        return result
    }

    companion object {
        private const val UPDATE_CHECK_INTERVAL_MILLIS = 24 * 60 * 60 * 1000L
        private const val CUSTOM_PLACEMENTS_VERSION = 2

        fun serializeCustomPlacements(placements: Map<ControlId, CustomControlPlacement>): String {
            val entries = JSONObject()
            for ((controlId, placement) in placements) {
                val safeX = if (placement.centerX.isFinite()) placement.centerX.coerceIn(0f, 1f) else 0.5f
                val safeY = if (placement.centerY.isFinite()) placement.centerY.coerceIn(0f, 1f) else 0.5f
                val safeScale = if (placement.scale.isFinite()) placement.scale.coerceIn(0.5f, 2f) else 1f
                val safeAlpha = if (placement.alpha.isFinite()) {
                    if (placement.visible) placement.alpha.coerceIn(0.15f, 1f) else placement.alpha.coerceIn(0f, 1f)
                } else 1f
                val obj = JSONObject()
                obj.put("nx", safeX.toDouble())
                obj.put("ny", safeY.toDouble())
                obj.put("s", safeScale.toDouble())
                obj.put("a", safeAlpha.toDouble())
                obj.put("v", placement.visible)
                entries.put(controlId.name, obj)
            }
            return JSONObject()
                .put("version", CUSTOM_PLACEMENTS_VERSION)
                .put("placements", entries)
                .toString()
        }

        private fun serializeComponentScales(scales: Map<ControlId, Float>): JSONObject = JSONObject().apply {
            scales.forEach { (id, scale) -> put(id.name, scale.coerceIn(0.5f, 2f).toDouble()) }
        }

        private fun deserializeComponentScales(obj: JSONObject?): Map<ControlId, Float> {
            if (obj == null) return emptyMap()
            val result = LinkedHashMap<ControlId, Float>()
            val keys = obj.keys()
            while (keys.hasNext()) {
                val id = runCatching { ControlId.valueOf(keys.next()) }.getOrNull() ?: continue
                val scale = obj.optDouble(id.name, Double.NaN).toFloat()
                if (scale.isFinite()) result[id] = scale.coerceIn(0.5f, 2f)
            }
            return result
        }

        fun deserializeCustomPlacements(raw: String?): Map<ControlId, CustomControlPlacement> {
            if (raw.isNullOrBlank()) return emptyMap()
            return try {
                val container = JSONObject(raw)
                val root = container.optJSONObject("placements") ?: container
                val result = LinkedHashMap<ControlId, CustomControlPlacement>()
                val keys = root.keys()
                while (keys.hasNext()) {
                    val key = keys.next()
                    val controlId = runCatching { ControlId.valueOf(key) }.getOrNull() ?: continue
                    val obj = root.optJSONObject(key) ?: continue
                    val nx = obj.optDouble("nx", 0.5).toFloat()
                    val ny = obj.optDouble("ny", 0.5).toFloat()
                    val scale = obj.optDouble("s", 1.0).toFloat()
                    val alpha = obj.optDouble("a", 1.0).toFloat()
                    val visible = obj.optBoolean("v", !obj.optBoolean("h", false))
                    if (!nx.isFinite() || !ny.isFinite() || !scale.isFinite() || !alpha.isFinite()) continue
                    result[controlId] = CustomControlPlacement(
                        centerX = nx.coerceIn(0f, 1f),
                        centerY = ny.coerceIn(0f, 1f),
                        scale = scale.coerceIn(0.5f, 2f),
                        alpha = if (visible) alpha.coerceIn(0.15f, 1f) else alpha.coerceIn(0f, 1f),
                        visible = visible,
                    )
                }
                result
            } catch (error: org.json.JSONException) {
                Log.w("PenguinDS", "Se ignoró una preferencia de controles personalizada dañada.", error)
                emptyMap()
            }
        }

        fun serializeTouchLayoutProfiles(profiles: List<TouchLayoutProfile>): String {
            val entries = JSONArray()
            profiles.forEach { profile ->
                entries.put(
                    JSONObject()
                        .put("id", profile.id)
                        .put("name", profile.name)
                        .put("preset", profile.preset.name)
                        .put("orientation", profile.orientation.name)
                        .put("opacity", profile.opacity.coerceIn(0.15f, 1f).toDouble())
                        .put("buttonScale", profile.buttonScale.coerceIn(0.5f, 2f).toDouble())
                        .put("componentScalesPortrait", serializeComponentScales(profile.componentScalesPortrait))
                        .put("componentScalesLandscape", serializeComponentScales(profile.componentScalesLandscape))
                        .put("editedByUser", profile.editedByUser)
                        .put("components", JSONArray().apply {
                            profile.components.forEach { id ->
                                if (ControlGroupId.forControl(id)?.placementKey == id || ControlGroupId.forControl(id) == null) {
                                    put(id.name)
                                }
                            }
                        })
                        .put("hiddenControls", JSONArray().apply {
                            profile.hiddenControls.forEach { put(it.name) }
                        })
                        .put("portrait", serializeCustomPlacements(profile.portraitPlacements.filterKeys {
                            val group = ControlGroupId.forControl(it)
                            group == ControlGroupId.MENU || group?.placementKey == it || group == null
                        }))
                        .put("landscape", serializeCustomPlacements(profile.landscapePlacements.filterKeys {
                            val group = ControlGroupId.forControl(it)
                            group == ControlGroupId.MENU || group?.placementKey == it || group == null
                        })),
                )
            }
            return JSONObject()
                .put("version", TOUCH_LAYOUT_DATA_VERSION)
                .put("profiles", entries)
                .toString()
        }

        fun deserializeTouchLayoutProfiles(raw: String?): List<TouchLayoutProfile> {
            if (raw.isNullOrBlank()) return emptyList()
            return try {
                val root = JSONObject(raw)
                val storedVersion = root.optInt("version", 0)
                if (storedVersion > TOUCH_LAYOUT_DATA_VERSION) {
                    Log.w("PenguinDS", "La versión del diseño guardado no es compatible: $storedVersion.")
                    return emptyList()
                }
                val resetsDefaultLayout = storedVersion < 3
                val entries = root.optJSONArray("profiles") ?: return emptyList()
                buildList {
                    for (index in 0 until entries.length()) {
                        val obj = entries.optJSONObject(index) ?: continue
                        val id = obj.optString("id").takeIf(String::isNotBlank) ?: continue
                        val name = obj.optString("name").takeIf(String::isNotBlank) ?: continue
                        val components = obj.optJSONArray("components")?.let { componentArray ->
                            buildSet {
                                for (componentIndex in 0 until componentArray.length()) {
                                    runCatching {
                                        ControlId.valueOf(componentArray.getString(componentIndex))
                                    }.getOrNull()?.let { id ->
                                        if (ControlGroupId.forControl(id)?.placementKey == id || ControlGroupId.forControl(id) == null) {
                                            add(id)
                                        }
                                    }
                                }
                            }
                        } ?: ControlId.values().toSet()
                        val profile = TouchLayoutProfile(
                            id = id,
                            name = name,
                            preset = enumPreference(
                                obj.optString("preset"),
                                TouchControlsLayout.STANDARD,
                            ),
                            orientation = enumPreference(
                                obj.optString("orientation"),
                                ControlLayoutOrientation.FOLLOW_SYSTEM,
                            ),
                            opacity = obj.optDouble("opacity", 0.45)
                                .toFloat()
                                .takeIf(Float::isFinite)
                                ?.coerceIn(0.15f, 1f)
                                ?: 0.45f,
                            buttonScale = obj.optDouble("buttonScale", 1.0)
                                .toFloat()
                                .takeIf(Float::isFinite)
                                ?.coerceIn(0.5f, 2f)
                                ?: 1f,
                            componentScalesPortrait = deserializeComponentScales(
                                obj.optJSONObject("componentScalesPortrait"),
                            ),
                            componentScalesLandscape = deserializeComponentScales(
                                obj.optJSONObject("componentScalesLandscape"),
                            ),
                            components = components + ControlId.BTN_MENU,
                            hiddenControls = obj.optJSONArray("hiddenControls")?.let { hiddenArray ->
                                buildSet {
                                    for (hiddenIndex in 0 until hiddenArray.length()) {
                                        runCatching { ControlId.valueOf(hiddenArray.getString(hiddenIndex)) }
                                            .getOrNull()?.let(::add)
                                    }
                                }
                            } ?: emptySet(),
                            portraitPlacements = deserializeCustomPlacements(obj.optString("portrait")),
                            landscapePlacements = deserializeCustomPlacements(obj.optString("landscape")),
                            editedByUser = obj.optBoolean("editedByUser", false),
                        )
                        add(
                            if (resetsDefaultLayout && id == TouchLayoutProfile.DEFAULT_ID) {
                                TouchLayoutProfile.default(opacity = profile.opacity)
                            } else {
                                profile
                            },
                        )
                    }

                }.distinctBy { it.id }
            } catch (error: org.json.JSONException) {
                Log.w("PenguinDS", "Se ignoró un archivo de diseños táctiles dañado.", error)
                emptyList()
            }
        }

        internal fun migrateTouchLayoutProfiles(
            storedVersion: Int,
            profiles: List<TouchLayoutProfile>,
        ): List<TouchLayoutProfile>? {
            if (storedVersion > TOUCH_LAYOUT_DATA_VERSION) return null
            val defaultProfile = TouchLayoutProfile.default()
            val currentDefault = profiles.firstOrNull { it.id == TouchLayoutProfile.DEFAULT_ID }
            val migratedDefault = if (storedVersion < 7 || currentDefault?.editedByUser != true) {
                defaultProfile
            } else {
                completeMissingProfileData(currentDefault, defaultProfile)
            }
            val migratedCustomProfiles = profiles
                .filterNot { it.id == TouchLayoutProfile.DEFAULT_ID }
                .map { profile ->
                    if (storedVersion < 7) {
                        profile.copy(editedByUser = true)
                    } else if (profile.editedByUser) {
                        completeMissingProfileData(
                            profile,
                            defaultProfile.copy(id = profile.id, name = profile.name),
                        )
                    } else {
                        defaultProfile.copy(id = profile.id, name = profile.name)
                    }
                }
            return (listOf(migratedDefault) + migratedCustomProfiles).distinctBy { it.id }
        }

        private fun completeMissingProfileData(
            profile: TouchLayoutProfile,
            defaults: TouchLayoutProfile,
        ): TouchLayoutProfile = profile.copy(
            components = profile.components.ifEmpty { defaults.components },
            portraitPlacements = defaults.portraitPlacements + profile.portraitPlacements,
            landscapePlacements = defaults.landscapePlacements + profile.landscapePlacements,
        )

        fun serializeGameProfiles(profiles: Map<String, GameProfile>): String {
            val root = JSONObject()
            for ((key, profile) in profiles) {
                if (key.isBlank() || profile.isEmpty()) continue
                val obj = JSONObject()
                profile.threadedRender?.let { obj.put("threadedRender", it) }
                profile.depth16Bit?.let { obj.put("depth16Bit", it) }
                profile.edgeMarkingEnabled?.let { obj.put("edgeMarkingEnabled", it) }
                profile.frameSkipMode?.let { obj.put("frameSkipMode", it.name) }
                profile.maxConsecutiveFrameSkips?.let { obj.put("maxConsecutiveFrameSkips", it.coerceIn(0, 9)) }
                profile.safeFrameSkip?.let { obj.put("safeFrameSkip", it) }
                profile.videoFilter?.let { obj.put("videoFilter", it.name) }
                if (obj.length() > 0) root.put(key, obj)
            }
            return root.toString()
        }

        fun deserializeGameProfiles(raw: String?): Map<String, GameProfile> {
            if (raw.isNullOrBlank()) return emptyMap()
            return try {
                val root = JSONObject(raw)
                buildMap {
                    val keys = root.keys()
                    while (keys.hasNext()) {
                        val key = keys.next()
                        if (key.isBlank()) continue
                        val obj = root.optJSONObject(key) ?: continue
                        val profile = GameProfile(
                            threadedRender = if (obj.has("threadedRender")) obj.optBoolean("threadedRender") else null,
                            depth16Bit = if (obj.has("depth16Bit")) obj.optBoolean("depth16Bit") else null,
                            edgeMarkingEnabled = if (obj.has("edgeMarkingEnabled")) obj.optBoolean("edgeMarkingEnabled") else null,
                            frameSkipMode = if (obj.has("frameSkipMode")) {
                                runCatching { FrameSkipMode.valueOf(obj.getString("frameSkipMode")) }.getOrNull()
                            } else null,
                            maxConsecutiveFrameSkips = if (obj.has("maxConsecutiveFrameSkips")) {
                                obj.optInt("maxConsecutiveFrameSkips").coerceIn(0, 9)
                            } else null,
                            safeFrameSkip = if (obj.has("safeFrameSkip")) obj.optBoolean("safeFrameSkip") else null,
                            videoFilter = if (obj.has("videoFilter")) {
                                runCatching { VideoFilterMode.valueOf(obj.getString("videoFilter")) }.getOrNull()
                            } else null,
                        )
                        if (!profile.isEmpty()) put(key, profile)
                    }
                }
            } catch (error: org.json.JSONException) {
                Log.w("PenguinDS", "Se ignoró la configuración corrupta de perfiles por juego.", error)
                emptyMap()
            }
        }

        fun maxDaysInMonth(month: Int): Int = when (month) {
            2 -> 29
            4, 6, 9, 11 -> 30
            else -> 31
        }
    }
}
