package com.penguinds.emu.ui.emulator

import android.Manifest
import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.ContextWrapper
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ActivityInfo
import android.content.pm.PackageManager
import android.hardware.display.DisplayManager
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.provider.Settings
import android.view.ViewTreeObserver
import androidx.core.app.ActivityCompat
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.content.ContextCompat
import androidx.core.net.toUri
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.currentStateAsState
import androidx.lifecycle.repeatOnLifecycle
import android.util.Log
import android.view.WindowManager
import com.penguinds.emu.EmulatorBridge
import com.penguinds.emu.GameLayout
import com.penguinds.emu.MainActivity
import com.penguinds.emu.NativeEmulatorBridge
import com.penguinds.emu.R
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.ClientStatusSnapshot
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.HostStatusSnapshot
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.MultiplayerCapacitySettings
import com.penguinds.emu.data.MultiplayerJsonParser
import com.penguinds.emu.data.MultiplayerNetProfile
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.RomArchiveException
import com.penguinds.emu.data.RomArchiveFailure
import com.penguinds.emu.data.RomArchiveResolver
import com.penguinds.emu.data.RomCache
import com.penguinds.emu.data.SaveCoordinator
import com.penguinds.emu.data.SavestateRepository
import com.penguinds.emu.data.GameProfile
import com.penguinds.emu.data.SavestateSlotInfo
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.diagnostics.DiagnosticsManager
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.settings.EngineSettingsSnapshot
import com.penguinds.emu.ui.theme.PenguinDSChipShape
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import java.util.concurrent.atomic.AtomicBoolean
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}

private enum class PauseOverlayState {
    NONE,
    MAIN_MENU,
    SAVE_SLOTS,
    LOAD_SLOTS,
    QUICK_SETTINGS,
    RESET_CONFIRM,
    RESUME_STATE_CONFIRM,
}

@Composable
private fun FpsCounterOverlay(
    bridge: EmulatorBridge,
    isActive: Boolean,
    modifier: Modifier = Modifier,
) {
    val lifecycleOwner = LocalLifecycleOwner.current
    val lifecycleState by lifecycleOwner.lifecycle.currentStateAsState()
    val shouldPoll = isActive && lifecycleState.isAtLeast(Lifecycle.State.RESUMED)
    var emuFps by remember { mutableFloatStateOf(0f) }

    // Mantiene el sondeo local y pausado fuera de primer plano para no cargar CPU en gama baja.
    LaunchedEffect(bridge, shouldPoll) {
        if (shouldPoll) {
            while (true) {
                emuFps = bridge.getEmuFps()
                delay(500)
            }
        } else {
            emuFps = 0f
        }
    }

    Box(modifier = modifier) {
        Text(
            text = "${(emuFps * 10f).roundToInt() / 10f} FPS",
            color = PenguinDSTheme.colors.accent,
            style = MaterialTheme.typography.labelLarge.copy(fontFamily = FontFamily.Monospace),
        )
    }
}

/**
 * Pantalla de emulación (Fase 3):
 * - GameLayout con SurfaceView (GLSurfaceView) persistente en vertical/horizontal/plegables.
 * - ControlsView integrado con botones rápidos (Pausa, Avance rápido, Intercambiar pantallas).
 * - Menú de pausa, 5 ranuras de savestates, ajustes rápidos y volcado forzado de .sav.
 */
@Composable
fun EmulatorScreen(
    romUriString: String,
    romFileName: String,
    resumeLatestState: Boolean = false,
    config: PenguinDSConfig,
    biosManager: BiosManager,
    onThreadedRenderChange: (Boolean) -> Unit,
    onVideoFilterChange: (VideoFilterMode) -> Unit,
    onShowFpsChange: (Boolean) -> Unit,
    onFpsPositionChange: (FpsCounterPosition) -> Unit,
    onExit: () -> Unit,
    onScreenArrangementChange: ((ScreenArrangement) -> Unit)? = null,
    onRecenterControls: (() -> Unit)? = null,
    onDepth16BitChange: ((Boolean) -> Unit)? = null,
    onGameProfileChange: ((String, GameProfile?) -> Unit)? = null,
    onActiveGameKeyChange: ((String?) -> Unit)? = null,
    bridge: EmulatorBridge = NativeEmulatorBridge,
    mpHostMode: Boolean = false,
    mpClientHostIp: String? = null,
    mpClientRoomId: Long = 0L,
) {
    val isMpClient = !mpClientHostIp.isNullOrBlank()
    val context = LocalContext.current
    val appPreferences = remember(context) { AppPreferences(context.applicationContext) }
    val isSpanishLocale = remember { java.util.Locale.getDefault().language.lowercase(java.util.Locale.ROOT).startsWith("es") }
    var hostHudStatus by remember { mutableStateOf(HostStatusSnapshot()) }
    var clientHudStatus by remember { mutableStateOf(ClientStatusSnapshot()) }
    var clientThermalHint by remember { mutableStateOf(0) }
    val view = LocalView.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val scope = rememberCoroutineScope()

    DisposableEffect(context, mpHostMode, isMpClient) {
        if (!mpHostMode && !isMpClient) {
            onDispose { }
        } else {
            val wifiLock = MultiplayerPlatformHelper.acquireLowLatencyWifiLock(context)
            onDispose {
                runCatching {
                    if (wifiLock?.isHeld == true) wifiLock.release()
                }
            }
        }
    }

    DisposableEffect(view) {
        val window = (view.context as? Activity)?.window
        val controller = window?.let { WindowCompat.getInsetsController(it, view) }
        val previousLightNavigationBars = controller?.isAppearanceLightNavigationBars
        if (window != null) {
            window.navigationBarColor = android.graphics.Color.TRANSPARENT
            if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.Q) {
                window.isNavigationBarContrastEnforced = false
            }
            controller?.isAppearanceLightNavigationBars = false
        }
        onDispose {
            if (previousLightNavigationBars != null) {
                controller?.isAppearanceLightNavigationBars = previousLightNavigationBars
            }
        }
    }

    val saveCoordinator = remember(context) { SaveCoordinator(context) }
    val savestateRepo = remember(context) { SavestateRepository(context) }
    val gameKey = remember(romUriString, romFileName) {
        savestateRepo.gameKeyFor(romUriString, romFileName)
    }
    val gameProfile = config.gameProfiles[gameKey]
    val effectiveConfig = remember(config, gameProfile) {
        config.withGameProfile(gameProfile)
    }
    val currentConfig by rememberUpdatedState(effectiveConfig)
    val currentBiosManager by rememberUpdatedState(biosManager)
    val currentBridge by rememberUpdatedState(bridge)

    DisposableEffect(gameKey, onActiveGameKeyChange) {
        onActiveGameKeyChange?.invoke(gameKey)
        onDispose {
            onActiveGameKeyChange?.invoke(null)
        }
    }

    val focusRequester = remember { FocusRequester() }
    val snackbarHostState = remember { SnackbarHostState() }

    var isLoading by remember(romUriString) { mutableStateOf(true) }
    var loadError by remember(romUriString) { mutableStateOf<String?>(null) }
    var started by remember(romUriString) { mutableStateOf(false) }
    var exiting by remember(romUriString) { mutableStateOf(false) }
    var swapScreens by remember(romUriString) { mutableStateOf(false) }
    var pauseOverlay by rememberSaveable(romUriString) { mutableStateOf(PauseOverlayState.NONE) }
    var slots by remember { mutableStateOf<List<SavestateSlotInfo>>(emptyList()) }
    var slotOperationInProgress by remember { mutableStateOf(false) }
    var pendingResumeSlot by remember { mutableStateOf<Int?>(null) }
    var activeSaveBinding by remember(romUriString) {
        mutableStateOf<SaveCoordinator.ActiveSaveBinding?>(null)
    }
    val cleanupDone = remember(romUriString) { AtomicBoolean(false) }
    val latestStarted by rememberUpdatedState(started)
    val latestExiting by rememberUpdatedState(exiting)
    val latestBinding by rememberUpdatedState(activeSaveBinding)
    val gameLayout = remember {
        if (bridge.isAvailable) {
            val appVersion = runCatching {
                context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty()
            }.getOrDefault("")
            bridge.setShaderCacheInfo(
                cacheDir = "${context.cacheDir.absolutePath}/shader_cache",
                appVersion = appVersion,
            )
        }
        GameLayout(context).apply {
            setGameActive(true)
            onViewportChanged = { w, h, iL, iT, iR, iB, cutT ->
                DiagnosticsManager.recordEvent(
                    "viewport",
                    "layout_changed",
                    "w=$w;h=$h;insets=$iL,$iT,$iR,$iB;cutoutT=$cutT",
                )
            }
            onSurfaceEvent = { ev, w, h ->
                DiagnosticsManager.recordEvent("egl", ev, "w=$w;h=$h")
            }
        }
    }
    var micStatusCode by remember(romUriString) { mutableIntStateOf(0) }
    var micPermissionMissing by remember(romUriString) { mutableStateOf(false) }
    var micPermissionPermanentlyDenied by remember(romUriString) { mutableStateOf(false) }
    val diagStatus by DiagnosticsManager.status.collectAsStateWithLifecycle()

    val presentationState = remember { mutableStateOf<ExternalDisplayPresentation?>(null) }
    DisposableEffect(context, started) {
        val activity = context as? Activity
        if (activity == null || !started) {
            onDispose { }
        } else {
            val displayManager = activity.getSystemService(DisplayManager::class.java)
            fun updatePresentation() {
                val display = displayManager?.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)
                    ?.firstOrNull()
                if (presentationState.value?.display?.displayId == display?.displayId) return
                presentationState.value?.dismiss()
                presentationState.value = null
                if (display != null) {
                    try {
                        presentationState.value = ExternalDisplayPresentation(activity, display).also { it.show() }
                    } catch (error: WindowManager.InvalidDisplayException) {
                        Log.w("PenguinDS", "Unable to show emulator on external display", error)
                    }
                }
            }

            val listener = object : DisplayManager.DisplayListener {
                override fun onDisplayAdded(displayId: Int) = updatePresentation()
                override fun onDisplayRemoved(displayId: Int) = updatePresentation()
                override fun onDisplayChanged(displayId: Int) = updatePresentation()
            }
            displayManager?.registerDisplayListener(listener, Handler(Looper.getMainLooper()))
            updatePresentation()
            onDispose {
                displayManager?.unregisterDisplayListener(listener)
                presentationState.value?.dismiss()
                presentationState.value = null
            }
        }
    }

    LaunchedEffect(lifecycleOwner, started, pauseOverlay) {
        if (!started || pauseOverlay != PauseOverlayState.NONE) return@LaunchedEffect
        lifecycleOwner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                val activePresentation = presentationState.value
                if (activePresentation != null) {
                    val pixels = withContext(Dispatchers.IO) { currentBridge.captureScreenshot() }
                    pixels?.let { activePresentation.updateFrame(it) }
                }
                delay(250)
            }
        }
    }

    fun requestGameFocus() {
        runCatching { focusRequester.requestFocus() }
    }

    fun flushSaveAsync(binding: SaveCoordinator.ActiveSaveBinding?) {
        if (!started) return
        scope.launch(Dispatchers.IO) {
            currentBridge.flushSave()
            saveCoordinator.syncBackToSaf(binding)
        }
    }

    fun openPauseMenu() {
        if (!started || isLoading || loadError != null || exiting) return
        gameLayout.releaseAllInputs()
        bridge.pause()
        flushSaveAsync(activeSaveBinding)
        pauseOverlay = PauseOverlayState.MAIN_MENU
    }

    fun resumeEmulation() {
        gameLayout.releaseAllInputs()
        slots = emptyList()
        pauseOverlay = PauseOverlayState.NONE
        if (started && !exiting) {
            bridge.resume()
            requestGameFocus()
        }
    }

    fun declineResumeState() {
        pendingResumeSlot = null
        slots = emptyList()
        pauseOverlay = PauseOverlayState.NONE
        if (started && !exiting) bridge.resume()
        requestGameFocus()
    }

    fun restoreResumeState() {
        if (slotOperationInProgress) return
        val slot = pendingResumeSlot ?: return declineResumeState()
        pendingResumeSlot = null
        slotOperationInProgress = true
        scope.launch {
            try {
                val restored = savestateRepo.loadFromSlot(
                    slot = slot,
                    gameKey = gameKey,
                    customSavestateTreeUri = currentConfig.savestateDirectoryUri,
                    bridge = currentBridge,
                )
                pauseOverlay = PauseOverlayState.NONE
                if (started && !exiting) currentBridge.resume()
                requestGameFocus()
                snackbarHostState.showSnackbar(
                    context.getString(
                        if (restored) R.string.resume_state_restored else R.string.resume_state_failed,
                        slot,
                    ),
                )
            } finally {
                slotOperationInProgress = false
            }
        }
    }

    fun exitGame(requestSaveOnLeave: Boolean = true) {
        if (exiting) return
        exiting = true
        gameLayout.releaseAllInputs()
        slots = emptyList()
        pauseOverlay = PauseOverlayState.NONE
        val shouldFlush = started && cleanupDone.compareAndSet(false, true)
        val wantSave = requestSaveOnLeave && currentConfig.mpWantSaveOnLeave
        val binding = activeSaveBinding
        if (shouldFlush && isMpClient) {
            bridge.pause()
            // Hilo propio: mpDisconnectClient puede esperar el .sav y no debe congelar la UI.
            Thread({ bridge.mpDisconnectClient(wantSave) }, "mp-disconnect").start()
        }
        scope.launch(Dispatchers.IO) {
            if (shouldFlush && !isMpClient) {
                withContext(kotlinx.coroutines.NonCancellable) {
                    // Ejecutar pause/mpStopHost/flushSave fuera del hilo UI para evitar ANRs
                    // si el hilo de emulacion o el guardado tardan en responder.
                    currentBridge.pause()
                    if (mpHostMode) currentBridge.mpStopHost()
                    currentBridge.flushSave()
                    saveCoordinator.syncBackToSaf(binding)
                }
            }
            withContext(Dispatchers.Main) {
                onExit()
            }
        }
    }

    val micPermissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission(),
    ) { granted ->
        currentBridge.setMicPermissionGranted(granted)
        micPermissionMissing = !granted
        if (granted) {
            micPermissionPermanentlyDenied = false
            if (currentBridge.isAvailable) {
                currentBridge.applySettings(currentConfig, currentBiosManager)
            }
        } else {
            val activity = view.context.findActivity()
            micPermissionPermanentlyDenied = activity != null &&
                !ActivityCompat.shouldShowRequestPermissionRationale(activity, Manifest.permission.RECORD_AUDIO)
            DiagnosticsManager.recordEvent("permission", "mic_denied", "permDenied=$micPermissionPermanentlyDenied")
        }
    }

    BackHandler {
        if (!(config.disableBackButton && started && pauseOverlay == PauseOverlayState.NONE)) {
            when (pauseOverlay) {
                PauseOverlayState.NONE -> {
                    if (started && !isLoading && loadError == null) {
                        openPauseMenu()
                    } else {
                        onExit()
                    }
                }

                PauseOverlayState.MAIN_MENU -> resumeEmulation()
                PauseOverlayState.SAVE_SLOTS,
                PauseOverlayState.LOAD_SLOTS,
                -> if (!slotOperationInProgress) pauseOverlay = PauseOverlayState.MAIN_MENU
                PauseOverlayState.QUICK_SETTINGS,
                PauseOverlayState.RESET_CONFIRM,
                -> pauseOverlay = PauseOverlayState.MAIN_MENU
                PauseOverlayState.RESUME_STATE_CONFIRM -> declineResumeState()
            }
        }
    }

    // Permite rotar libremente en pantallas plegables/multiwindow respetando la disposicion elegida.
    DisposableEffect(view, config.screenArrangement) {
        val activity = view.context.findActivity()
        if (activity != null && !activity.isInMultiWindowMode) {
            activity.requestedOrientation = when (config.screenArrangement) {
                ScreenArrangement.HORIZONTAL -> ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
                else -> ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
            }
        }
        onDispose {
            activity?.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
        }
    }

    // Modo inmersivo completo (oculta barra de estado y de navegación en vertical y horizontal),
    // pantalla encendida, rendimiento sostenido y sesión de sugerencia de rendimiento (API 31+).
    DisposableEffect(view, config.sustainedPerformanceMode, config.screenArrangement) {
        val window = view.context.findActivity()?.window
        val controller = window?.let { WindowCompat.getInsetsController(it, view) }
        val previousCutoutMode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window?.attributes?.layoutInDisplayCutoutMode
        } else {
            null
        }
        fun applyImmersiveMode() {
            controller?.apply {
                hide(WindowInsetsCompat.Type.systemBars())
                systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        }
        if (window != null) {
            window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                window.attributes = window.attributes.apply {
                    layoutInDisplayCutoutMode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                        WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
                    } else {
                        WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
                    }
                }
            }
        }
        applyImmersiveMode()
        val focusListener = ViewTreeObserver.OnWindowFocusChangeListener { hasFocus ->
            if (hasFocus) applyImmersiveMode()
        }
        view.viewTreeObserver.addOnWindowFocusChangeListener(focusListener)
        runCatching {
            window?.setSustainedPerformanceMode(config.sustainedPerformanceMode)
        }
        val perfHintSession = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            runCatching {
                val hintMgr = context.getSystemService(android.os.PerformanceHintManager::class.java)
                val tids = intArrayOf(android.os.Process.myTid())
                hintMgr?.createHintSession(tids, 16_715_000L)
            }.getOrNull()
        } else {
            null
        }
        onDispose {
            runCatching { perfHintSession?.close() }
            if (view.viewTreeObserver.isAlive) {
                view.viewTreeObserver.removeOnWindowFocusChangeListener(focusListener)
            }
            window?.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            runCatching { window?.setSustainedPerformanceMode(false) }
            if (window != null && previousCutoutMode != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
                window.attributes = window.attributes.apply {
                    layoutInDisplayCutoutMode = previousCutoutMode
                }
            }
            controller?.show(WindowInsetsCompat.Type.systemBars())
        }
    }

    // Liberamos cachés de iconos/portadas al iniciar una partida para reducir GC y uso de RAM.
    DisposableEffect(romUriString) {
        RomCache.clearAllMemoryCaches()
        onDispose { }
    }

    // Intercepta botones y ejes analógicos de mandos USB/Bluetooth a nivel de Activity mientras
    // el juego está activo y no hay menús abiertos, evitando pérdidas de foco de Compose.
    DisposableEffect(started, pauseOverlay, isLoading, loadError, effectiveConfig.keyMappings) {
        val mainActivity = view.context.findActivity() as? MainActivity
        val activeForInput = started && !isLoading && loadError == null && pauseOverlay == PauseOverlayState.NONE
        if (mainActivity != null && activeForInput) {
            val mappings = effectiveConfig.keyMappings
            mainActivity.activeHardwareKeyHandler = { ev ->
                when (ev.action) {
                    android.view.KeyEvent.ACTION_DOWN -> gameLayout.handleHardwareKey(
                        keyCode = ev.keyCode,
                        isDown = true,
                        mappings = mappings,
                        repeatCount = ev.repeatCount,
                    )
                    android.view.KeyEvent.ACTION_UP -> gameLayout.handleHardwareKey(
                        keyCode = ev.keyCode,
                        isDown = false,
                        mappings = mappings,
                        repeatCount = ev.repeatCount,
                    )
                    else -> false
                }
            }
            mainActivity.activeGenericMotionHandler = { ev ->
                gameLayout.handleGenericMotionEvent(ev, mappings)
            }
        }
        onDispose {
            if (mainActivity != null) {
                mainActivity.activeHardwareKeyHandler = null
                mainActivity.activeGenericMotionHandler = null
            }
        }
    }

    // Conectar botón MENU de la skin al menú de pausa de emulación
    DisposableEffect(gameLayout) {
        gameLayout.onMenuRequested = { openPauseMenu() }
        onDispose {
            gameLayout.onMenuRequested = null
            gameLayout.onViewportChanged = null
            gameLayout.onSurfaceEvent = null
        }
    }

    // Foco de audio (llamadas/otras apps), desconexion de auriculares y pantalla apagada:
    // pausan de forma idempotente y muestran el menu de pausa al volver.
    DisposableEffect(context, started) {
        if (!started) {
            onDispose { }
        } else {
            val audioManager = context.getSystemService(Context.AUDIO_SERVICE) as? AudioManager
            val focusListener = AudioManager.OnAudioFocusChangeListener { change ->
                when (change) {
                    AudioManager.AUDIOFOCUS_LOSS,
                    AudioManager.AUDIOFOCUS_LOSS_TRANSIENT,
                    AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK,
                    -> {
                        if (latestStarted && !latestExiting && pauseOverlay == PauseOverlayState.NONE) {
                            DiagnosticsManager.recordEvent("audio", "focus_lost", "change=$change")
                            openPauseMenu()
                        }
                    }
                }
            }
            val focusRequest = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(
                        AudioAttributes.Builder()
                            .setUsage(AudioAttributes.USAGE_GAME)
                            .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                            .build(),
                    )
                    .setOnAudioFocusChangeListener(focusListener, Handler(Looper.getMainLooper()))
                    .build()
            } else {
                null
            }
            runCatching {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && focusRequest != null) {
                    audioManager?.requestAudioFocus(focusRequest)
                } else {
                    @Suppress("DEPRECATION")
                    audioManager?.requestAudioFocus(
                        focusListener,
                        AudioManager.STREAM_MUSIC,
                        AudioManager.AUDIOFOCUS_GAIN,
                    )
                }
            }
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(ctx: Context?, intent: Intent?) {
                    when (intent?.action) {
                        AudioManager.ACTION_AUDIO_BECOMING_NOISY,
                        Intent.ACTION_SCREEN_OFF,
                        -> {
                            if (latestStarted && !latestExiting && pauseOverlay == PauseOverlayState.NONE) {
                                DiagnosticsManager.recordEvent("lifecycle", "system_pause", intent.action.orEmpty())
                                openPauseMenu()
                            }
                        }
                    }
                }
            }
            val filter = IntentFilter().apply {
                addAction(AudioManager.ACTION_AUDIO_BECOMING_NOISY)
                addAction(Intent.ACTION_SCREEN_OFF)
            }
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                context.registerReceiver(receiver, filter, Context.RECEIVER_NOT_EXPORTED)
            } else {
                context.registerReceiver(receiver, filter)
            }
            onDispose {
                runCatching { context.unregisterReceiver(receiver) }
                runCatching {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && focusRequest != null) {
                        audioManager?.abandonAudioFocusRequest(focusRequest)
                    } else {
                        @Suppress("DEPRECATION")
                        audioManager?.abandonAudioFocus(focusListener)
                    }
                }
            }
        }
    }

    // Aplicar ajustes de layout/controles (sin reiniciar audio ni llamar JNI del core por cambios visuales).
    LaunchedEffect(
        config.touchLayout,
        config.controllerSkin,
        config.touchOpacity,
        config.touchButtonScale,
        config.touchComponentScalesPortrait,
        config.touchComponentScalesLandscape,
        config.touchHiddenControls,
        config.hapticFeedback,
        config.leftHandedMode,
        config.hideControlsWithGamepad,
        config.customPlacementsPortrait,
        config.customPlacementsLandscape,
        config.screenArrangement,
        config.screenRotation,
        config.screenSizing,
        config.screenGapPx,
        config.integerScreenScale,
        config.topScreenAspect,
        config.bottomScreenAspect,
        config.controlsScreenMode,
        swapScreens,
    ) {
        gameLayout.applyInputSettings(
            layout = config.touchLayout,
            opacity = config.touchOpacity,
            controllerSkin = config.controllerSkin,
            buttonScale = config.touchButtonScale,
            componentScalesPortrait = config.touchComponentScalesPortrait,
            componentScalesLandscape = config.touchComponentScalesLandscape,
            hiddenControls = config.touchHiddenControls,
            haptic = config.hapticFeedback,
            leftHandedMode = config.leftHandedMode,
            swapScreensMode = swapScreens,
            hideOnGamepad = config.hideControlsWithGamepad,
            portraitPlacements = config.customPlacementsPortrait,
            landscapePlacements = config.customPlacementsLandscape,
            arrangement = config.screenArrangement,
            rotation = config.screenRotation,
            sizing = config.screenSizing,
            gapPx = config.screenGapPx,
            integerScale = config.integerScreenScale,
            topAspect = config.topScreenAspect,
            bottomAspect = config.bottomScreenAspect,
            controlsMode = config.controlsScreenMode,
        )
        gameLayout.requestRender()
    }

    // Aplicar ajustes del core/audio únicamente cuando cambian valores relevantes del motor.
    // No lanza dialogos de permiso automaticamente al arrancar: informa al nativo y muestra aviso contextual.
    val engineSettingsKey = remember(effectiveConfig) { EngineSettingsSnapshot.from(effectiveConfig) }
    LaunchedEffect(started, engineSettingsKey) {
        if (!started) return@LaunchedEffect
        val micGranted = ContextCompat.checkSelfPermission(
            context,
            Manifest.permission.RECORD_AUDIO,
        ) == PackageManager.PERMISSION_GRANTED
        currentBridge.setMicPermissionGranted(micGranted)
        micPermissionMissing = currentConfig.micSource == MicSourceMode.DEVICE_MIC && !micGranted
        if (micGranted) micPermissionPermanentlyDenied = false
        currentBridge.applySettings(currentConfig, currentBiosManager)
        gameLayout.requestRender()
    }

    // Sondeo ligero del estado real del microfono solo en primer plano mientras hay juego activo.
    LaunchedEffect(lifecycleOwner, started, pauseOverlay, effectiveConfig.micSource) {
        if (!started || pauseOverlay != PauseOverlayState.NONE ||
            effectiveConfig.micSource != MicSourceMode.DEVICE_MIC
        ) {
            micStatusCode = 0
            return@LaunchedEffect
        }
        lifecycleOwner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                micStatusCode = currentBridge.getMicStatusCode()
                delay(500)
            }
        }
    }

    // Congela y suelta todos los controles táctiles mientras hay overlay abierto o cargando
    LaunchedEffect(started, pauseOverlay) {
        gameLayout.setGameActive(started && pauseOverlay == PauseOverlayState.NONE)
    }

    // Volcado forzado al pausar y al pasar la app a segundo plano; al volver se muestra el menu de pausa.
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_PAUSE -> {
                    DiagnosticsManager.setAppPaused(true)
                    gameLayout.onPause()
                    if (latestStarted && !latestExiting) {
                        currentBridge.pause()
                        flushSaveAsync(latestBinding)
                        if (pauseOverlay == PauseOverlayState.NONE) {
                            pauseOverlay = PauseOverlayState.MAIN_MENU
                        }
                    }
                }

                Lifecycle.Event.ON_STOP -> {
                    DiagnosticsManager.recordEvent("lifecycle", "emu_on_stop")
                    if (latestStarted && !latestExiting) {
                        flushSaveAsync(latestBinding)
                    }
                }

                Lifecycle.Event.ON_RESUME -> {
                    DiagnosticsManager.setAppPaused(false)
                    gameLayout.onResume()
                    val micGranted = ContextCompat.checkSelfPermission(
                        context,
                        Manifest.permission.RECORD_AUDIO,
                    ) == PackageManager.PERMISSION_GRANTED
                    currentBridge.setMicPermissionGranted(micGranted)
                    micPermissionMissing = currentConfig.micSource == MicSourceMode.DEVICE_MIC && !micGranted
                    if (micGranted) micPermissionPermanentlyDenied = false
                    if (latestStarted && !latestExiting && !isLoading && loadError == null &&
                        pauseOverlay == PauseOverlayState.NONE
                    ) {
                        currentBridge.applySettings(currentConfig, currentBiosManager)
                        currentBridge.resume()
                    }
                }

                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(observer)
        onDispose {
            lifecycleOwner.lifecycle.removeObserver(observer)
        }
    }

    // Volcado forzado final al salir de la pantalla (usa valores actualizados, evita cierres obsoletos).
    DisposableEffect(Unit) {
        onDispose {
            DiagnosticsManager.endEmulationSession(reason = if (latestExiting) "user_exit" else "disposed")
            gameLayout.onPause()
            if (latestStarted && !latestExiting && cleanupDone.compareAndSet(false, true)) {
                currentBridge.pause()
                if (isMpClient) {
                    val wantSave = currentConfig.mpWantSaveOnLeave
                    val leavingBridge = currentBridge
                    Thread({ leavingBridge.mpDisconnectClient(wantSave) }, "mp-disconnect").start()
                } else {
                    if (mpHostMode) currentBridge.mpStopHost()
                    currentBridge.flushSave()
                    saveCoordinator.syncBackToSaf(latestBinding)
                }
            }
            currentBridge.stopAndRelease()
        }
    }

    LaunchedEffect(romUriString) {
        isLoading = true
        loadError = null
        started = false
        swapScreens = false
        slots = emptyList()
        pauseOverlay = PauseOverlayState.NONE
        cleanupDone.set(false)
        requestGameFocus()

        val launchConfig = currentConfig
        val result = withContext(Dispatchers.IO) {
            if (isMpClient) {
                currentBridge.init(
                    dataDir = context.getDir("PenguinDS", android.content.Context.MODE_PRIVATE).absolutePath,
                    useJit = launchConfig.useJit,
                    firmwareUsername = launchConfig.firmwareUsername,
                )
                currentBridge.applySettings(launchConfig, currentBiosManager)
                currentBridge.setRenderTarget(gameLayout)
                val saveOut = java.io.File(saveCoordinator.getDefaultSavesPath(), "mp_client_last.sav").absolutePath
                val err = currentBridge.mpConnectClient(
                    hostIp = mpClientHostIp.orEmpty(),
                    roomId = mpClientRoomId,
                    wantSaveOnLeave = true,
                    saveOutputPath = saveOut,
                )
                return@withContext null to err
            }
            val uri = romUriString.toUri()
            var extractedRom: com.penguinds.emu.data.ExtractedRom? = null
            try {
                val launchFileName = if (romFileName.endsWith(".zip", ignoreCase = true)) {
                    val extracted = context.contentResolver.openInputStream(uri)?.use { input ->
                        RomArchiveResolver.extractSingleNds(input, context.cacheDir)
                    } ?: return@withContext null to context.getString(R.string.error_open_file)
                    extractedRom = extracted
                    extracted.fileName
                } else {
                    romFileName
                }
                val pfd = if (extractedRom != null) {
                    ParcelFileDescriptor.open(extractedRom.file, ParcelFileDescriptor.MODE_READ_ONLY)
                } else {
                    context.contentResolver.openFileDescriptor(uri, "r")
                } ?: return@withContext null to context.getString(R.string.error_open_file)
                try {
                    val binding = saveCoordinator.prepareSaveBinding(
                        romFileName = launchFileName,
                        config = launchConfig,
                        romUriString = romUriString,
                    )
                    currentBridge.init(
                        dataDir = context.getDir("PenguinDS", android.content.Context.MODE_PRIVATE).absolutePath,
                        useJit = launchConfig.useJit,
                        firmwareUsername = launchConfig.firmwareUsername,
                    )
                    currentBridge.applySettings(launchConfig, currentBiosManager)
                    val err = if (mpHostMode) {
                        val romFd = pfd.detachFd()
                        val romHash = runCatching { currentBridge.capacityRomHash(romFd) }.getOrDefault(0L)
                        val extras = runCatching { MultiplayerPlatformHelper.collectHardwareProbe(context) }.getOrDefault("{}")
                        val thermalHint = MultiplayerPlatformHelper.readThermalStatusHint(context)
                        val autoDelegateAudio = launchConfig.mpGuestCount.coerceIn(1, 7) >= 3
                        val selectionRaw = runCatching {
                            currentBridge.capacitySelectGuests(
                                recordJson = launchConfig.mpCalibrationRecordJson.orEmpty(),
                                romHash = romHash,
                                videoFilter = MultiplayerCapacitySettings.videoFilterCode(launchConfig.videoFilter),
                                netProfile = MultiplayerNetProfile.HIGH_QUALITY.nativeCode,
                                bitrateKbps = MultiplayerCapacitySettings.HIGH_QUALITY_BITRATE_KBPS,
                                keyframeMs = MultiplayerNetProfile.HIGH_QUALITY.keyframeMs,
                                delegateAudioSpu = autoDelegateAudio,
                                lowBandwidthRgb565 = launchConfig.lowBandwidthRgb565,
                                extrasJson = extras,
                                thermalStatusHint = thermalHint,
                                userMaxGuests = launchConfig.mpGuestCount.coerceIn(1, 7),
                                gameMaxPlayers = 8,
                            )
                        }.getOrDefault("{}")
                        val selection = MultiplayerJsonParser.parseCapacitySelection(selectionRaw)
                        // Si existe una calibracion valida se respeta su limite; sin calibracion UI se usa la eleccion del Host.
                        val effectiveGuestCount = if (selection.valid && selection.measured) {
                            selection.guests.coerceIn(1, 7)
                        } else {
                            launchConfig.mpGuestCount.coerceIn(1, 7)
                        }
                        currentBridge.mpStartHost(
                            fd = romFd,
                            romName = launchFileName,
                            saveDir = saveCoordinator.getDefaultSavesPath(),
                            savePath = binding.localPath,
                            guestCount = effectiveGuestCount,
                            profile = MultiplayerNetProfile.HIGH_QUALITY.nativeCode,
                            delegateAudioSpu = effectiveGuestCount >= 3,
                            adaptiveGuestSkip = true,
                            allowSaveTransfer = true,
                        )
                    } else {
                        currentBridge.loadRom(
                            pfd.detachFd(),
                            launchFileName,
                            binding.localPath,
                        )
                    }
                    binding to err
                } finally {
                    pfd.close()
                }
            } catch (error: RomArchiveException) {
                val message = when (error.failure) {
                    RomArchiveFailure.INVALID_ARCHIVE -> R.string.error_archive_invalid
                    RomArchiveFailure.NO_NDS_ROM -> R.string.error_archive_no_rom
                    RomArchiveFailure.MULTIPLE_NDS_ROMS -> R.string.error_archive_multiple_roms
                    RomArchiveFailure.ARCHIVE_TOO_LARGE -> R.string.error_archive_too_large
                }
                null to context.getString(message)
            } catch (error: SecurityException) {
                null to context.getString(R.string.error_open_file)
            } catch (error: java.io.IOException) {
                null to context.getString(R.string.error_open_file)
            } catch (error: IllegalArgumentException) {
                null to context.getString(R.string.error_open_file)
            } catch (error: IllegalStateException) {
                null to context.getString(R.string.error_open_file)
            } catch (error: UnsatisfiedLinkError) {
                null to context.getString(R.string.unsupported_device_message)
            } finally {
                extractedRom?.close()
            }
        }

        isLoading = false
        val binding = result.first
        val error = result.second
        if (error != null) {
            loadError = error
        } else {
            activeSaveBinding = binding
            bridge.setRenderTarget(gameLayout)
            gameLayout.setGameActive(true)
            gameLayout.applyInputSettings(
                layout = config.touchLayout,
                opacity = config.touchOpacity,
                controllerSkin = config.controllerSkin,
                buttonScale = config.touchButtonScale,
                componentScalesPortrait = config.touchComponentScalesPortrait,
                componentScalesLandscape = config.touchComponentScalesLandscape,
                hiddenControls = config.touchHiddenControls,
                haptic = config.hapticFeedback,
                leftHandedMode = config.leftHandedMode,
                swapScreensMode = swapScreens,
                hideOnGamepad = config.hideControlsWithGamepad,
                portraitPlacements = config.customPlacementsPortrait,
                landscapePlacements = config.customPlacementsLandscape,
                arrangement = config.screenArrangement,
                rotation = config.screenRotation,
                sizing = config.screenSizing,
                gapPx = config.screenGapPx,
                integerScale = config.integerScreenScale,
                topAspect = config.topScreenAspect,
                bottomAspect = config.bottomScreenAspect,
                controlsMode = config.controlsScreenMode,
            )
            val latestResumeSlot = if (resumeLatestState) {
                savestateRepo.loadSlots(gameKey, config.savestateDirectoryUri)
                    .asSequence()
                    .filter { it.exists }
                    .maxWithOrNull(compareBy<SavestateSlotInfo> { it.timestampMs }.thenBy { it.slot })
                    ?.slot
            } else {
                null
            }
            bridge.start()
            started = true
            DiagnosticsManager.startEmulationSession(
                romIdHash = DiagnosticsManager.hashRomIdentifier(romFileName, romUriString),
                biosPresent = currentBiosManager.getStatus().hasAny,
                jitEnabled = effectiveConfig.useJit,
                multiplayerRole = when {
                    mpHostMode -> "host"
                    isMpClient -> "client"
                    else -> "none"
                },
            )
            if (latestResumeSlot != null) {
                pendingResumeSlot = latestResumeSlot
                bridge.pause()
                pauseOverlay = PauseOverlayState.RESUME_STATE_CONFIRM
            }
        }
    }

    // Control en sesion (Fase 5): pausado fuera de primer plano para no consumir CPU/IPC.
    LaunchedEffect(lifecycleOwner, started, mpHostMode, isMpClient) {
        if (!started || (!mpHostMode && !isMpClient)) return@LaunchedEffect
        lifecycleOwner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                if (mpHostMode) {
                    val (statusSnap, eventsJsonl) = withContext(Dispatchers.IO) {
                        val thermalHint = MultiplayerPlatformHelper.readThermalStatusHint(context)
                        val headroom = MultiplayerPlatformHelper.readThermalHeadroom(context)
                        runCatching { currentBridge.mpUpdateThermalHint(thermalHint, headroom) }
                        val st = MultiplayerJsonParser.parseHostStatus(currentBridge.mpGetHostStatusJson())
                        val ev = runCatching { currentBridge.mpDrainSessionEventsJsonl() }.getOrDefault("")
                        st to ev
                    }
                    hostHudStatus = statusSnap
                    if (eventsJsonl.isNotBlank()) {
                        withContext(Dispatchers.IO) {
                            appPreferences.appendMpSessionEventsJsonl(eventsJsonl)
                        }
                        val lastLine = eventsJsonl.lineSequence().filter { it.isNotBlank() }.lastOrNull()
                        if (!lastLine.isNullOrBlank()) {
                            val notice = runCatching {
                                val o = org.json.JSONObject(lastLine)
                                if (isSpanishLocale) o.optString("summaryEs").ifBlank { o.optString("summary") }
                                else o.optString("summary").ifBlank { o.optString("summaryEs") }
                            }.getOrDefault("")
                            if (notice.isNotBlank()) {
                                snackbarHostState.showSnackbar(notice)
                            }
                        }
                    }
                } else {
                    val (cliSnap, thermal) = withContext(Dispatchers.IO) {
                        val st = MultiplayerJsonParser.parseClientStatus(currentBridge.mpGetClientStatusJson())
                        val th = MultiplayerPlatformHelper.readThermalStatusHint(context)
                        st to th
                    }
                    clientHudStatus = cliSnap
                    clientThermalHint = thermal
                    if (cliSnap.state == 4 || cliSnap.state == 5) {
                        val msg = cliSnap.lastError.ifBlank {
                            if (isSpanishLocale) "El Host cerró la sala" else "Host closed the room"
                        }
                        android.widget.Toast.makeText(context, msg, android.widget.Toast.LENGTH_SHORT).show()
                        exitGame(requestSaveOnLeave = false)
                        break
                    }
                }
                delay(if (isMpClient) 500 else 1000)
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black)
            .focusRequester(focusRequester)
            .focusable(),
    ) {
        AndroidView(
            factory = { gameLayout },
            modifier = Modifier.fillMaxSize(),
        )

        if (config.showFpsCounter && started && !isLoading && loadError == null) {
            val fpsAlign = when (config.fpsPosition) {
                FpsCounterPosition.TOP_LEFT -> Alignment.TopStart
                FpsCounterPosition.TOP_RIGHT -> Alignment.TopEnd
                FpsCounterPosition.BOTTOM_LEFT -> Alignment.BottomStart
                FpsCounterPosition.BOTTOM_RIGHT -> Alignment.BottomEnd
            }
            FpsCounterOverlay(
                bridge = bridge,
                isActive = pauseOverlay == PauseOverlayState.NONE,
                modifier = Modifier
                    .align(fpsAlign)
                    .safeDrawingPadding()
                    .padding(PenguinDSSpacing.sm)
                    .background(Color.Black.copy(alpha = 0.65f), PenguinDSChipShape)
                    .padding(horizontal = PenguinDSSpacing.sm, vertical = PenguinDSSpacing.xs),
            )
        }

        if ((mpHostMode || isMpClient) && started && !isLoading && loadError == null) {
            val hudText = if (mpHostMode) {
                val thermalText = when {
                    hostHudStatus.thermalStatus >= 3 -> stringResource(R.string.mp_thermal_high)
                    hostHudStatus.thermalStatus == 2 -> stringResource(R.string.mp_thermal_moderate)
                    hostHudStatus.thermalStatus == 1 -> stringResource(R.string.mp_thermal_light)
                    else -> stringResource(R.string.mp_thermal_normal)
                }
                val anyH264 = hostHudStatus.slots.any { it.ready && it.videoCodec == "h264" }
                val anyFallback = hostHudStatus.slots.any { it.videoFallback }
                val codecBase = if (anyH264) stringResource(R.string.mp_codec_h264) else stringResource(R.string.mp_codec_raw)
                val extra = buildString {
                    append(codecBase)
                    if (anyFallback) append(" ").append(stringResource(R.string.mp_codec_fallback))
                    if (!hostHudStatus.acceptJoins) append(" · ").append(stringResource(R.string.mp_hud_joins_closed))
                }
                val connectedNames = hostHudStatus.slots
                    .filter { it.ready && it.clientName.isNotBlank() }
                    .joinToString(", ") { it.clientName }
                val hostLabel = if (connectedNames.isNotBlank()) {
                    "Host ($connectedNames)"
                } else {
                    "Host ${hostHudStatus.connectedGuests}/${hostHudStatus.guestCount}"
                }
                stringResource(
                    R.string.mp_hud_host_named,
                    hostLabel,
                    hostHudStatus.minFps,
                    hostHudStatus.maxLatencyMs,
                    hostHudStatus.maxLossPercent,
                    thermalText,
                    extra,
                )
            } else {
                val thermalText = when {
                    clientThermalHint >= 3 -> stringResource(R.string.mp_thermal_high)
                    clientThermalHint == 2 -> stringResource(R.string.mp_thermal_moderate)
                    clientThermalHint == 1 -> stringResource(R.string.mp_thermal_light)
                    else -> stringResource(R.string.mp_thermal_normal)
                }
                val codecBase = if (clientHudStatus.videoCodec == "h264") {
                    stringResource(R.string.mp_codec_h264)
                } else {
                    stringResource(R.string.mp_codec_raw)
                }
                val codecText = if (clientHudStatus.videoFallback) {
                    "$codecBase ${stringResource(R.string.mp_codec_fallback)}"
                } else {
                    codecBase
                }
                val displayName = clientHudStatus.playerName
                    .ifBlank { config.firmwareUsername }
                    .ifBlank { "P${clientHudStatus.slot + 1}" }
                stringResource(
                    R.string.mp_hud_client,
                    displayName,
                    clientHudStatus.videoFps,
                    clientHudStatus.rttMs,
                    clientHudStatus.lossPercent,
                    thermalText,
                    codecText,
                )
            }
            Text(
                text = hudText,
                color = PenguinDSTheme.colors.accent,
                style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Monospace),
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .safeDrawingPadding()
                    .padding(top = PenguinDSSpacing.xs)
                    .background(Color.Black.copy(alpha = 0.65f), PenguinDSChipShape)
                    .padding(horizontal = PenguinDSSpacing.sm, vertical = PenguinDSSpacing.xs),
            )
        }

        if (started && !isLoading && loadError == null &&
            (micStatusCode == 2 || micStatusCode == 3 || micStatusCode == 4 || micPermissionMissing || diagStatus.isRecording)
        ) {
            Column(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .safeDrawingPadding()
                    .padding(PenguinDSSpacing.sm),
                horizontalAlignment = Alignment.End,
                verticalArrangement = Arrangement.spacedBy(4.dp),
            ) {
                if (diagStatus.isRecording) {
                    Row(
                        modifier = Modifier
                            .background(Color.Black.copy(alpha = 0.72f), PenguinDSChipShape)
                            .padding(horizontal = PenguinDSSpacing.sm, vertical = 3.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(
                            modifier = Modifier
                                .size(8.dp)
                                .background(Color(0xFFEF4444), CircleShape),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(
                            text = stringResource(R.string.diag_indicator_active),
                            color = Color.White,
                            style = MaterialTheme.typography.labelSmall,
                        )
                    }
                }
                if (micStatusCode == 2 || micStatusCode == 3) {
                    Row(
                        modifier = Modifier
                            .background(Color.Black.copy(alpha = 0.72f), PenguinDSChipShape)
                            .padding(horizontal = PenguinDSSpacing.sm, vertical = 3.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(
                            modifier = Modifier
                                .size(8.dp)
                                .background(Color(0xFF22C55E), CircleShape),
                        )
                        Spacer(modifier = Modifier.width(6.dp))
                        Text(
                            text = stringResource(R.string.mic_indicator_active),
                            color = Color.White,
                            style = MaterialTheme.typography.labelSmall,
                        )
                    }
                } else if (micPermissionMissing || micStatusCode == 4) {
                    Row(
                        modifier = Modifier
                            .background(Color.Black.copy(alpha = 0.80f), PenguinDSChipShape)
                            .padding(horizontal = PenguinDSSpacing.sm, vertical = 2.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = stringResource(
                                if (micPermissionMissing) R.string.mic_indicator_permission_needed
                                else R.string.mic_indicator_fallback_error,
                            ),
                            color = Color(0xFFFBBF24),
                            style = MaterialTheme.typography.labelSmall,
                        )
                        if (micPermissionMissing) {
                            TextButton(
                                onClick = {
                                    if (micPermissionPermanentlyDenied) {
                                        runCatching {
                                            context.startActivity(
                                                Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS).apply {
                                                    data = android.net.Uri.fromParts("package", context.packageName, null)
                                                },
                                            )
                                        }
                                    } else {
                                        micPermissionLauncher.launch(Manifest.permission.RECORD_AUDIO)
                                    }
                                },
                            ) {
                                Text(
                                    text = stringResource(
                                        if (micPermissionPermanentlyDenied) R.string.mic_action_open_settings
                                        else R.string.mic_action_grant,
                                    ),
                                    style = MaterialTheme.typography.labelSmall,
                                )
                            }
                        }
                    }
                }
            }
        }

        SnackbarHost(
            hostState = snackbarHostState,
            modifier = Modifier
                .align(Alignment.BottomCenter)
                .safeDrawingPadding()
                .padding(bottom = PenguinDSSpacing.lg),
        )

        if (isLoading) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color.Black.copy(alpha = 0.78f))
                    .safeDrawingPadding()
                    .padding(PenguinDSSpacing.xl),
                contentAlignment = Alignment.Center,
            ) {
                Column(
                    modifier = Modifier.verticalScroll(rememberScrollState()),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    CircularProgressIndicator(color = MaterialTheme.colorScheme.secondary)
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.lg))
                    Text(
                        text = stringResource(id = R.string.emulator_loading_rom, romFileName),
                        style = MaterialTheme.typography.bodyLarge,
                        color = Color.White,
                        textAlign = TextAlign.Center,
                    )
                }
            }
        }

        val err = loadError
        if (err != null) {
            Box(
                modifier = Modifier
                    .fillMaxSize()
                    .background(Color.Black.copy(alpha = 0.9f))
                    .safeDrawingPadding()
                    .padding(PenguinDSSpacing.xl),
                contentAlignment = Alignment.Center,
            ) {
                Column(
                    modifier = Modifier.verticalScroll(rememberScrollState()),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.Center,
                ) {
                    Text(
                        text = err,
                        style = MaterialTheme.typography.bodyLarge,
                        color = Color.White,
                        textAlign = TextAlign.Center,
                    )
                    Spacer(modifier = Modifier.height(PenguinDSSpacing.lg))
                    PenguinDSPrimaryButton(
                        text = stringResource(id = R.string.emulator_back),
                        onClick = onExit,
                    )
                }
            }
        }
    }

    when (pauseOverlay) {
        PauseOverlayState.NONE -> Unit
        PauseOverlayState.RESUME_STATE_CONFIRM -> {
            pendingResumeSlot?.let { slot ->
                AlertDialog(
                    onDismissRequest = { declineResumeState() },
                    title = { Text(stringResource(R.string.resume_state_dialog_title)) },
                    text = {
                        Text(
                            stringResource(
                                R.string.resume_state_dialog_message,
                                romFileName.substringBeforeLast('.'),
                                slot,
                            ),
                        )
                    },
                    confirmButton = {
                        TextButton(onClick = { restoreResumeState() }) {
                            Text(stringResource(R.string.resume_state_action_restore))
                        }
                    },
                    dismissButton = {
                        TextButton(onClick = { declineResumeState() }) {
                            Text(stringResource(R.string.resume_state_action_fresh))
                        }
                    },
                )
            }
        }

        PauseOverlayState.MAIN_MENU -> {
            PauseMenuDialog(
                romTitle = romFileName.substringBeforeLast('.'),
                onResume = { resumeEmulation() },
                onSaveState = {
                    scope.launch {
                        slots = savestateRepo.loadSlots(gameKey, config.savestateDirectoryUri)
                        pauseOverlay = PauseOverlayState.SAVE_SLOTS
                    }
                },
                onLoadState = {
                    scope.launch {
                        slots = savestateRepo.loadSlots(gameKey, config.savestateDirectoryUri)
                        pauseOverlay = PauseOverlayState.LOAD_SLOTS
                    }
                },
                onReset = { pauseOverlay = PauseOverlayState.RESET_CONFIRM },
                onQuickSettings = { pauseOverlay = PauseOverlayState.QUICK_SETTINGS },
                onExit = { exitGame() },
            )
        }

        PauseOverlayState.SAVE_SLOTS -> {
            SavestateSlotsDialog(
                mode = SavestateDialogMode.SAVE,
                slots = slots,
                busy = slotOperationInProgress,
                onSelectSlot = { slot ->
                    if (slotOperationInProgress) return@SavestateSlotsDialog
                    slotOperationInProgress = true
                    scope.launch {
                        try {
                            val ok = savestateRepo.saveToSlot(
                                slot = slot,
                                gameKey = gameKey,
                                customSavestateTreeUri = currentConfig.savestateDirectoryUri,
                                bridge = currentBridge,
                            )
                            if (ok) {
                                slots = savestateRepo.loadSlots(gameKey, currentConfig.savestateDirectoryUri)
                                pauseOverlay = PauseOverlayState.MAIN_MENU
                                snackbarHostState.showSnackbar(
                                    context.getString(R.string.savestate_saved_msg, slot),
                                )
                            } else {
                                snackbarHostState.showSnackbar(context.getString(R.string.savestate_error_msg))
                            }
                        } finally {
                            slotOperationInProgress = false
                        }
                    }
                },
                onDeleteSlot = { slot ->
                    if (slotOperationInProgress) return@SavestateSlotsDialog
                    slotOperationInProgress = true
                    scope.launch {
                        try {
                            val ok = savestateRepo.deleteSlot(
                                slot = slot,
                                gameKey = gameKey,
                                customSavestateTreeUri = currentConfig.savestateDirectoryUri,
                            )
                            slots = savestateRepo.loadSlots(gameKey, currentConfig.savestateDirectoryUri)
                            snackbarHostState.showSnackbar(
                                if (ok) {
                                    context.getString(R.string.savestate_deleted_msg, slot)
                                } else {
                                    context.getString(R.string.savestate_error_msg)
                                },
                            )
                        } finally {
                            slotOperationInProgress = false
                        }
                    }
                },
                onDismiss = { if (!slotOperationInProgress) pauseOverlay = PauseOverlayState.MAIN_MENU },
                confirmOverwrite = config.confirmSavestateOverwrite,
            )
        }

        PauseOverlayState.LOAD_SLOTS -> {
            SavestateSlotsDialog(
                mode = SavestateDialogMode.LOAD,
                slots = slots,
                busy = slotOperationInProgress,
                onSelectSlot = { slot ->
                    if (slotOperationInProgress) return@SavestateSlotsDialog
                    slotOperationInProgress = true
                    scope.launch {
                        try {
                            val ok = savestateRepo.loadFromSlot(
                                slot = slot,
                                gameKey = gameKey,
                                customSavestateTreeUri = currentConfig.savestateDirectoryUri,
                                bridge = currentBridge,
                            )
                            if (ok) {
                                resumeEmulation()
                                snackbarHostState.showSnackbar(
                                    context.getString(R.string.savestate_loaded_msg, slot),
                                )
                            } else {
                                snackbarHostState.showSnackbar(context.getString(R.string.savestate_error_msg))
                            }
                        } finally {
                            slotOperationInProgress = false
                        }
                    }
                },
                onDeleteSlot = { slot ->
                    if (slotOperationInProgress) return@SavestateSlotsDialog
                    slotOperationInProgress = true
                    scope.launch {
                        try {
                            val ok = savestateRepo.deleteSlot(
                                slot = slot,
                                gameKey = gameKey,
                                customSavestateTreeUri = currentConfig.savestateDirectoryUri,
                            )
                            slots = savestateRepo.loadSlots(gameKey, currentConfig.savestateDirectoryUri)
                            snackbarHostState.showSnackbar(
                                if (ok) {
                                    context.getString(R.string.savestate_deleted_msg, slot)
                                } else {
                                    context.getString(R.string.savestate_error_msg)
                                },
                            )
                        } finally {
                            slotOperationInProgress = false
                        }
                    }
                },
                onDismiss = { if (!slotOperationInProgress) pauseOverlay = PauseOverlayState.MAIN_MENU },
                confirmLoad = config.confirmSavestateLoad,
            )
        }

        PauseOverlayState.RESET_CONFIRM -> {
            ResetConfirmDialog(
                onConfirm = {
                    bridge.reset()
                    resumeEmulation()
                },
                onDismiss = { pauseOverlay = PauseOverlayState.MAIN_MENU },
            )
        }

        PauseOverlayState.QUICK_SETTINGS -> {
            val hasProfile = gameProfile != null && !gameProfile.isEmpty()
            val updateProfile: ((GameProfile) -> GameProfile) -> Unit = { transform ->
                val base = gameProfile ?: GameProfile(
                    threadedRender = config.threadedRender,
                    depth16Bit = config.depth16Bit,
                    edgeMarkingEnabled = config.edgeMarkingEnabled,
                    videoFilter = config.videoFilter,
                )
                onGameProfileChange?.invoke(gameKey, transform(base))
            }
            QuickVideoSettingsDialog(
                config = effectiveConfig,
                onThreadedRenderChange = { enabled ->
                    if (hasProfile && onGameProfileChange != null) {
                        updateProfile { it.copy(threadedRender = enabled) }
                    } else {
                        onThreadedRenderChange(enabled)
                    }
                },
                onDepth16BitChange = if (onDepth16BitChange != null || (hasProfile && onGameProfileChange != null)) {
                    { enabled ->
                        if (hasProfile && onGameProfileChange != null) {
                            updateProfile { it.copy(depth16Bit = enabled) }
                        } else {
                            onDepth16BitChange?.invoke(enabled)
                        }
                    }
                } else {
                    null
                },
                onFilterChange = { filter ->
                    if (hasProfile && onGameProfileChange != null) {
                        updateProfile { it.copy(videoFilter = filter) }
                    } else {
                        onVideoFilterChange(filter)
                    }
                },
                onShowFpsChange = onShowFpsChange,
                onFpsPositionChange = onFpsPositionChange,
                onScreenArrangementChange = onScreenArrangementChange,
                onDismiss = { pauseOverlay = PauseOverlayState.MAIN_MENU },
            )
        }
    }
}
