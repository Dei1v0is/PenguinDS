package com.penguinds.emu.data

import android.view.KeyEvent
import androidx.compose.runtime.Immutable
import com.penguinds.emu.Buttons
import com.penguinds.emu.PenguinDSSettings
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement

enum class ThemeMode {
    SYSTEM,
    LIGHT,
    DARK,
}

enum class RomSortOrder {
    ALPHABETICAL_AZ,
    ALPHABETICAL_ZA,
}

enum class FirmwareLanguage(val code: Int) {
    JAPANESE(0),
    ENGLISH(1),
    FRENCH(2),
    GERMAN(3),
    ITALIAN(4),
    SPANISH(5),
    ;

    companion object {
        fun fromCode(code: Int): FirmwareLanguage =
            entries.firstOrNull { it.code == code } ?: SPANISH
    }
}

enum class VideoFilterMode {
    NEAREST,
    LINEAR,
}

enum class FrameSkipMode(val nativeCode: Int) {
    NONE(0),
    MANUAL(1),
    AUTOMATIC(2),
    ;

    companion object {
        fun fromNative(code: Int): FrameSkipMode =
            entries.firstOrNull { it.nativeCode == code } ?: NONE
    }
}

object FastForwardSpeed {
    val options = listOf(50, 150, 200, 300, 400, 0)

    fun normalize(value: Int): Int = when (value) {
        0, 50, 150, 200, 300, 400 -> value
        2 -> 200
        3 -> 300
        4 -> 400
        else -> 200
    }
}

enum class FpsCounterPosition {
    TOP_LEFT,
    TOP_RIGHT,
    BOTTOM_LEFT,
    BOTTOM_RIGHT,
}

enum class AudioLatencyMode {
    LOW,
    MEDIUM,
    HIGH,
}

enum class AudioInterpolationMode(val nativeCode: Int) {
    NONE(0),
    LINEAR(1),
    COSINE(2),
    CUBIC(3),
    ;

    companion object {
        fun fromNative(code: Int): AudioInterpolationMode =
            entries.firstOrNull { it.nativeCode == code } ?: NONE
    }
}

enum class AudioBitDepthMode(val nativeCode: Int) {
    AUTOMATIC(0),
    BITS_10(1),
    BITS_16(2),
    ;

    companion object {
        fun fromNative(code: Int): AudioBitDepthMode =
            entries.firstOrNull { it.nativeCode == code } ?: AUTOMATIC
    }
}

enum class MicSourceMode(val nativeCode: Int) {
    SILENCE(0),
    WHITE_NOISE(1),
    DEVICE_MIC(2),
    ;

    companion object {
        fun fromNative(code: Int): MicSourceMode =
            entries.firstOrNull { it.nativeCode == code } ?: SILENCE
    }
}

enum class TouchControlsLayout {
    STANDARD,
    COMPACT,
    SPACED,
}

enum class ScreenArrangement {
    NATURAL,
    VERTICAL,
    HORIZONTAL,
    HYBRID,
    SINGLE_SCREEN,
}

enum class ScreenRotation {
    DEG_0,
    DEG_90,
    DEG_180,
    DEG_270,
}

enum class ScreenSizing {
    EVEN,
    EMPHASIZE_TOP,
    EMPHASIZE_BOTTOM,
}

enum class ScreenAspect {
    NATIVE,
    RATIO_5_3,
    RATIO_16_9,
    RATIO_21_9,
    STRETCH,
}

enum class ControlsScreenMode {
    BELOW,
    OVERLAY,
}

enum class ControlLayoutOrientation {
    FOLLOW_SYSTEM,
    PORTRAIT,
    LANDSCAPE,
}

data class TouchLayoutProfile(
    val id: String,
    val name: String,
    val preset: TouchControlsLayout = TouchControlsLayout.STANDARD,
    val orientation: ControlLayoutOrientation = ControlLayoutOrientation.FOLLOW_SYSTEM,
    val opacity: Float = 0.45f,
    val components: Set<ControlId> = setOf(
        ControlId.DPAD,
        ControlId.BTN_A,
        ControlId.BTN_L,
        ControlId.BTN_R,
        ControlId.BTN_START,
        ControlId.BTN_SELECT,
        ControlId.BTN_PAUSE,
        ControlId.BTN_FAST_FORWARD,
        ControlId.BTN_SWAP_SCREENS,
    ),
    val hiddenControls: Set<ControlId> = emptySet(),
    val portraitPlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
    val landscapePlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
    val editedByUser: Boolean = false,
    val buttonScale: Float = 1f,
    val componentScalesPortrait: Map<ControlId, Float> = emptyMap(),
    val componentScalesLandscape: Map<ControlId, Float> = emptyMap(),
) {
    companion object {
        const val DEFAULT_ID = "default"
        val DEFAULT_COMPONENTS = setOf(
            ControlId.DPAD,
            ControlId.BTN_A,
            ControlId.BTN_L,
            ControlId.BTN_R,
            ControlId.BTN_START,
            ControlId.BTN_SELECT,
            ControlId.BTN_PAUSE,
            ControlId.BTN_FAST_FORWARD,
            ControlId.BTN_SWAP_SCREENS,
        )
        val CUSTOM_STARTER_COMPONENTS = DEFAULT_COMPONENTS

        fun default(
            preset: TouchControlsLayout = TouchControlsLayout.STANDARD,
            opacity: Float = 0.45f,
            portraitPlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
            landscapePlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
        ) = TouchLayoutProfile(
            id = DEFAULT_ID,
            name = "Predeterminado",
            preset = preset,
            opacity = opacity,
            portraitPlacements = portraitPlacements,
            landscapePlacements = landscapePlacements,
        )

        fun newCustom(id: String, name: String) = TouchLayoutProfile(
            id = id,
            name = name,
            components = CUSTOM_STARTER_COMPONENTS,
        )
    }

    fun resetToDefaults() = copy(
        preset = TouchControlsLayout.STANDARD,
        orientation = ControlLayoutOrientation.FOLLOW_SYSTEM,
        opacity = 0.45f,
        buttonScale = 1f,
        components = DEFAULT_COMPONENTS,
        hiddenControls = emptySet(),
        portraitPlacements = emptyMap(),
        landscapePlacements = emptyMap(),
        componentScalesPortrait = emptyMap(),
        componentScalesLandscape = emptyMap(),
    )
}

@Immutable
data class GameProfile(
    val threadedRender: Boolean? = null,
    val depth16Bit: Boolean? = null,
    val edgeMarkingEnabled: Boolean? = null,
    val frameSkipMode: FrameSkipMode? = null,
    val maxConsecutiveFrameSkips: Int? = null,
    val safeFrameSkip: Boolean? = null,
    val videoFilter: VideoFilterMode? = null,
) {
    fun isEmpty(): Boolean =
        threadedRender == null &&
            depth16Bit == null &&
            edgeMarkingEnabled == null &&
            frameSkipMode == null &&
            maxConsecutiveFrameSkips == null &&
            safeFrameSkip == null &&
            videoFilter == null
}

@Immutable
data class PenguinDSConfig(
    // General
    val themeMode: ThemeMode = ThemeMode.SYSTEM,
    val receiveUpdates: Boolean = true,
    val fastForwardMultiplier: Int = 200, // porcentaje; 0 = sin límite
    val fastForwardFrameSkip: Boolean = true, // salto medido en avance rápido
    val showFastForwardIndicator: Boolean = false,
    val sustainedPerformanceMode: Boolean = false,

    // ROMs
    val romDirectoryUri: String? = null,
    val romSortOrder: RomSortOrder = RomSortOrder.ALPHABETICAL_AZ,

    // Archivos de guardado
    val useRomFolderForSaves: Boolean = false,
    val saveDirectoryUri: String? = null,
    val savestateDirectoryUri: String? = null,
    val confirmSavestateOverwrite: Boolean = false,
    val confirmSavestateLoad: Boolean = false,
    val includeSavestateSram: Boolean = true,

    // Sistema
    val firmwareUsername: String = PenguinDSSettings.DEFAULT_USERNAME,
    val firmwareLanguage: FirmwareLanguage = FirmwareLanguage.SPANISH,
    val firmwareBirthdayMonth: Int = 1,
    val firmwareBirthdayDay: Int = 1,
    val firmwareFavoriteColor: Int = 11, // Azul NDS por defecto
    val useCustomBios: Boolean = false,
    val useJit: Boolean = true,
    val syncRtc: Boolean = true,

    // Video
    val threadedRender: Boolean = true,
    val edgeMarkingEnabled: Boolean = true,
    val depth16Bit: Boolean = false,
    val lowBandwidthRgb565: Boolean = false,
    val adaptivePerformance: Boolean = false,
    val frameSkipMode: FrameSkipMode = FrameSkipMode.NONE,
    val maxConsecutiveFrameSkips: Int = 0,
    val safeFrameSkip: Boolean = true,
    val videoFilter: VideoFilterMode = VideoFilterMode.LINEAR,
    val showFpsCounter: Boolean = false,
    val fpsPosition: FpsCounterPosition = FpsCounterPosition.TOP_LEFT,
    val screenArrangement: ScreenArrangement = ScreenArrangement.NATURAL,
    val keepMainScreenTop: Boolean = false,
    val screenRotation: ScreenRotation = ScreenRotation.DEG_0,
    val screenSizing: ScreenSizing = ScreenSizing.EVEN,
    val screenGapPx: Int = 12,
    val integerScreenScale: Boolean = false,
    val topScreenAspect: ScreenAspect = ScreenAspect.NATIVE,
    val bottomScreenAspect: ScreenAspect = ScreenAspect.NATIVE,
    val controlsScreenMode: ControlsScreenMode = ControlsScreenMode.BELOW,

    // Audio
    val audioEnabled: Boolean = true,
    val audioVolume: Int = 100,
    val audioLatency: AudioLatencyMode = AudioLatencyMode.LOW,
    val audioInterpolation: AudioInterpolationMode = AudioInterpolationMode.NONE,
    val audioBitDepth: AudioBitDepthMode = AudioBitDepthMode.AUTOMATIC,
    val micSource: MicSourceMode = MicSourceMode.SILENCE,

    // Entrada
    val touchLayout: TouchControlsLayout = TouchControlsLayout.STANDARD,
    val touchOpacity: Float = 0.45f,
    val touchButtonScale: Float = 1f,
    val touchComponentScalesPortrait: Map<ControlId, Float> = emptyMap(),
    val touchComponentScalesLandscape: Map<ControlId, Float> = emptyMap(),
    val touchHiddenControls: Set<ControlId> = emptySet(),
    val hapticFeedback: Boolean = true,
    val leftHandedMode: Boolean = false,
    val hideControlsWithGamepad: Boolean = true,
    val disableBackButton: Boolean = false,
    val disableMenuButton: Boolean = false,
    val customPlacementsPortrait: Map<ControlId, CustomControlPlacement> = emptyMap(),
    val customPlacementsLandscape: Map<ControlId, CustomControlPlacement> = emptyMap(),
    val touchLayoutProfiles: List<TouchLayoutProfile> = listOf(TouchLayoutProfile.default()),
    val activeTouchLayoutId: String = TouchLayoutProfile.DEFAULT_ID,
    val keyMappings: Map<Int, Int> = DefaultKeyMappings,
    val gameProfiles: Map<String, GameProfile> = emptyMap(),

    // Multijugador 100% offline (LAN / Wi-Fi 5 GHz / Hotspot local)
    val mpRole: MultiplayerRole = MultiplayerRole.SINGLE,
    val mpGuestCount: Int = 1,                  // selector libre exacto 1..7 (Host + N invitados = 2..8)
    val mpNetProfile: MultiplayerNetProfile = MultiplayerNetProfile.LIGHT,
    val mpDelegateAudioSpu: Boolean = false,
    val mpAdaptiveGuestSkip: Boolean = true,
    val mpAllowSaveTransfer: Boolean = true,
    val mpWantSaveOnLeave: Boolean = true,
    val mpLastHostIp: String = "",
    val mpLastRomUri: String? = null,
    val mpLastRomName: String? = null,
) {
    fun withGameProfile(profile: GameProfile?): PenguinDSConfig {
        if (profile == null || profile.isEmpty()) return this
        return copy(
            threadedRender = profile.threadedRender ?: threadedRender,
            depth16Bit = profile.depth16Bit ?: depth16Bit,
            edgeMarkingEnabled = profile.edgeMarkingEnabled ?: edgeMarkingEnabled,
            frameSkipMode = profile.frameSkipMode ?: frameSkipMode,
            maxConsecutiveFrameSkips = (profile.maxConsecutiveFrameSkips ?: maxConsecutiveFrameSkips).coerceIn(0, 9),
            safeFrameSkip = profile.safeFrameSkip ?: safeFrameSkip,
            videoFilter = profile.videoFilter ?: videoFilter,
        )
    }
    companion object {
        const val FAST_FORWARD_ACTION = -1

        val DefaultKeyMappings: Map<Int, Int> = linkedMapOf(
            Buttons.UP to KeyEvent.KEYCODE_DPAD_UP,
            Buttons.DOWN to KeyEvent.KEYCODE_DPAD_DOWN,
            Buttons.LEFT to KeyEvent.KEYCODE_DPAD_LEFT,
            Buttons.RIGHT to KeyEvent.KEYCODE_DPAD_RIGHT,
            Buttons.A to KeyEvent.KEYCODE_BUTTON_B,
            Buttons.B to KeyEvent.KEYCODE_BUTTON_A,
            Buttons.X to KeyEvent.KEYCODE_BUTTON_Y,
            Buttons.Y to KeyEvent.KEYCODE_BUTTON_X,
            Buttons.L to KeyEvent.KEYCODE_BUTTON_L1,
            Buttons.R to KeyEvent.KEYCODE_BUTTON_R1,
            Buttons.START to KeyEvent.KEYCODE_BUTTON_START,
            Buttons.SELECT to KeyEvent.KEYCODE_BUTTON_SELECT,
        )

        val OrderedButtons: List<Int> = listOf(
            Buttons.UP,
            Buttons.DOWN,
            Buttons.LEFT,
            Buttons.RIGHT,
            Buttons.A,
            Buttons.B,
            Buttons.X,
            Buttons.Y,
            Buttons.L,
            Buttons.R,
            Buttons.START,
            Buttons.SELECT,
        )
    }
}
