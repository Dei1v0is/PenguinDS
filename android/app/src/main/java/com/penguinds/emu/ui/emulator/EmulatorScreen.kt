package com.penguinds.emu.ui.emulator

import android.Manifest
import android.app.Activity
import android.content.pm.PackageManager
import android.hardware.display.DisplayManager
import android.os.Handler
import android.os.Looper
import android.os.ParcelFileDescriptor
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.focusable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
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
import com.penguinds.emu.NativeEmulatorBridge
import com.penguinds.emu.R
import com.penguinds.emu.data.BiosManager
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.data.FpsCounterPosition
import com.penguinds.emu.data.MicSourceMode
import com.penguinds.emu.data.RomArchiveException
import com.penguinds.emu.data.RomArchiveFailure
import com.penguinds.emu.data.RomArchiveResolver
import com.penguinds.emu.data.SaveCoordinator
import com.penguinds.emu.data.SavestateRepository
import com.penguinds.emu.data.GameProfile
import com.penguinds.emu.data.SavestateSlotInfo
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.settings.EngineSettingsSnapshot
import com.penguinds.emu.ui.theme.PenguinDSChipShape
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import java.util.concurrent.atomic.AtomicBoolean
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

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
    val view = LocalView.current
    val lifecycleOwner = LocalLifecycleOwner.current
    val scope = rememberCoroutineScope()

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
    var fastForward by remember(romUriString) { mutableStateOf(false) }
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
        }
    }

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
        if (fastForward) {
            fastForward = false
            bridge.setFastForward(false)
            gameLayout.setFastForwardActive(false)
        }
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

    fun toggleFastForward() {
        fastForward = !fastForward
        bridge.setFastForward(fastForward)
        gameLayout.setFastForwardActive(fastForward)
    }

    fun toggleSwapScreens() {
        swapScreens = !swapScreens
    }

    LaunchedEffect(config.touchHiddenControls) {
        if (ControlId.BTN_FAST_FORWARD in config.touchHiddenControls) {
            if (fastForward) bridge.setFastForward(false)
            fastForward = false
            gameLayout.setFastForwardActive(false)
        }
        if (ControlId.BTN_SWAP_SCREENS in config.touchHiddenControls) {
            swapScreens = false
        }
    }

    fun exitGame() {
        if (exiting) return
        exiting = true
        gameLayout.releaseAllInputs()
        slots = emptyList()
        pauseOverlay = PauseOverlayState.NONE
        val shouldFlush = started && cleanupDone.compareAndSet(false, true)
        if (shouldFlush) {
            bridge.pause()
            if (isMpClient) {
                bridge.mpDisconnectClient(currentConfig.mpWantSaveOnLeave)
            } else {
                if (mpHostMode) bridge.mpStopHost()
                bridge.flushSave()
            }
        }
        val binding = activeSaveBinding
        scope.launch(Dispatchers.IO) {
            if (shouldFlush && !isMpClient) {
                saveCoordinator.syncBackToSaf(binding)
            }
            withContext(Dispatchers.Main) {
                onExit()
            }
        }
    }

    val micPermissionLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.RequestPermission(),
    ) { granted ->
        if (granted && currentBridge.isAvailable) {
            currentBridge.applySettings(currentConfig, currentBiosManager)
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

    // Modo inmersivo y rendimiento sostenido mientras la emulación está activa
    DisposableEffect(view, config.sustainedPerformanceMode) {
        val window = (view.context as? Activity)?.window
        val controller = window?.let { WindowCompat.getInsetsController(it, view) }
        controller?.apply {
            hide(WindowInsetsCompat.Type.navigationBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        runCatching {
            window?.setSustainedPerformanceMode(config.sustainedPerformanceMode)
        }
        onDispose {
            runCatching { window?.setSustainedPerformanceMode(false) }
            controller?.show(WindowInsetsCompat.Type.navigationBars())
        }
    }

    // Conectar callbacks de GameLayout (Pausa, Avance rápido y pantallas)
    DisposableEffect(gameLayout, config.micSource) {
        gameLayout.onPauseRequested = { openPauseMenu() }
        gameLayout.onFastForwardToggled = { toggleFastForward() }
        gameLayout.onSwapScreensRequested = { toggleSwapScreens() }
        onDispose {
            gameLayout.onPauseRequested = null
            gameLayout.onFastForwardToggled = null
            gameLayout.onSwapScreensRequested = null
        }
    }

    // Aplicar ajustes de layout/controles (sin reiniciar audio ni llamar JNI del core por cambios visuales).
    LaunchedEffect(
        config.touchLayout,
        config.touchOpacity,
        config.touchButtonScale,
        config.touchComponentScalesPortrait,
        config.touchComponentScalesLandscape,
        config.touchHiddenControls,
        config.disableMenuButton,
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
            buttonScale = config.touchButtonScale,
            componentScalesPortrait = config.touchComponentScalesPortrait,
            componentScalesLandscape = config.touchComponentScalesLandscape,
            hiddenControls = config.touchHiddenControls +
                (if (config.disableMenuButton) setOf(ControlId.BTN_PAUSE) else emptySet()),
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
    val engineSettingsKey = remember(effectiveConfig) { EngineSettingsSnapshot.from(effectiveConfig) }
    LaunchedEffect(started, engineSettingsKey) {
        if (!started) return@LaunchedEffect
        if (currentConfig.micSource == MicSourceMode.DEVICE_MIC) {
            val granted = ContextCompat.checkSelfPermission(
                context,
                Manifest.permission.RECORD_AUDIO,
            ) == PackageManager.PERMISSION_GRANTED
            if (!granted) {
                micPermissionLauncher.launch(Manifest.permission.RECORD_AUDIO)
            }
        }
        currentBridge.applySettings(currentConfig, currentBiosManager)
        gameLayout.requestRender()
    }

    // Congela y suelta todos los controles táctiles mientras hay overlay abierto o cargando
    LaunchedEffect(started, pauseOverlay) {
        gameLayout.setGameActive(started && pauseOverlay == PauseOverlayState.NONE)
    }

    // Volcado forzado al pausar y al pasar la app a segundo plano
    DisposableEffect(lifecycleOwner) {
        val observer = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_PAUSE -> {
                    gameLayout.onPause()
                    if (latestStarted && !latestExiting) {
                        currentBridge.pause()
                        flushSaveAsync(latestBinding)
                    }
                }

                Lifecycle.Event.ON_STOP -> {
                    if (latestStarted && !latestExiting) {
                        flushSaveAsync(latestBinding)
                    }
                }

                Lifecycle.Event.ON_RESUME -> {
                    gameLayout.onResume()
                    if (latestStarted && !latestExiting && !isLoading && loadError == null &&
                        pauseOverlay == PauseOverlayState.NONE
                    ) {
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
            if (latestStarted && !latestExiting && cleanupDone.compareAndSet(false, true)) {
                currentBridge.pause()
                if (isMpClient) {
                    currentBridge.mpDisconnectClient(currentConfig.mpWantSaveOnLeave)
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
        fastForward = false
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
                    wantSaveOnLeave = launchConfig.mpWantSaveOnLeave,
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
                        currentBridge.mpStartHost(
                            fd = pfd.detachFd(),
                            romName = launchFileName,
                            saveDir = saveCoordinator.getDefaultSavesPath(),
                            savePath = binding.localPath,
                            guestCount = launchConfig.mpGuestCount.coerceIn(1, 7),
                            profile = launchConfig.mpNetProfile.nativeCode,
                            delegateAudioSpu = launchConfig.mpDelegateAudioSpu,
                            adaptiveGuestSkip = launchConfig.mpAdaptiveGuestSkip,
                            allowSaveTransfer = launchConfig.mpAllowSaveTransfer,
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
            gameLayout.setFastForwardActive(false)
            gameLayout.applyInputSettings(
                layout = config.touchLayout,
                opacity = config.touchOpacity,
                buttonScale = config.touchButtonScale,
                componentScalesPortrait = config.touchComponentScalesPortrait,
                componentScalesLandscape = config.touchComponentScalesLandscape,
                hiddenControls = config.touchHiddenControls +
                    (if (config.disableMenuButton) setOf(ControlId.BTN_PAUSE) else emptySet()),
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
            if (latestResumeSlot != null) {
                pendingResumeSlot = latestResumeSlot
                bridge.pause()
                pauseOverlay = PauseOverlayState.RESUME_STATE_CONFIRM
            }
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Color.Black)
            .focusRequester(focusRequester)
            .focusable()
            .onPreviewKeyEvent { keyEvent ->
                val isDown = when (keyEvent.type) {
                    KeyEventType.KeyDown -> true
                    KeyEventType.KeyUp -> false
                    else -> return@onPreviewKeyEvent false
                }
                val keyCode = keyEvent.nativeKeyEvent.keyCode
                val fastForwardKeyCode = config.keyMappings[PenguinDSConfig.FAST_FORWARD_ACTION]
                if (
                    fastForwardKeyCode != null &&
                    fastForwardKeyCode != android.view.KeyEvent.KEYCODE_UNKNOWN &&
                    keyCode == fastForwardKeyCode
                ) {
                    if (isDown && keyEvent.nativeKeyEvent.repeatCount == 0) toggleFastForward()
                    gameLayout.handleHardwareKey(
                        keyCode = keyCode,
                        isDown = isDown,
                        mappings = config.keyMappings.filterKeys {
                            it != PenguinDSConfig.FAST_FORWARD_ACTION
                        },
                    )
                    true
                } else {
                    gameLayout.handleHardwareKey(
                        keyCode = keyCode,
                        isDown = isDown,
                        mappings = config.keyMappings.filterKeys {
                            it != PenguinDSConfig.FAST_FORWARD_ACTION
                        },
                    )
                }
            },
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

        if (config.showFastForwardIndicator && fastForward && started && !isLoading && loadError == null) {
            Text(
                text = stringResource(R.string.emulator_fast_forward_active),
                color = PenguinDSTheme.colors.accent,
                style = MaterialTheme.typography.labelLarge,
                modifier = Modifier
                    .align(Alignment.TopCenter)
                    .safeDrawingPadding()
                    .padding(PenguinDSSpacing.sm)
                    .background(Color.Black.copy(alpha = 0.65f), PenguinDSChipShape)
                    .padding(horizontal = PenguinDSSpacing.sm, vertical = PenguinDSSpacing.xs),
            )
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
                onEdgeMarkingChange = if (hasProfile && onGameProfileChange != null) {
                    { enabled -> updateProfile { it.copy(edgeMarkingEnabled = enabled) } }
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
                hasGameProfile = hasProfile,
                onToggleGameProfile = if (onGameProfileChange != null) {
                    { enabled ->
                        if (enabled) {
                            onGameProfileChange(
                                gameKey,
                                GameProfile(
                                    threadedRender = effectiveConfig.threadedRender,
                                    depth16Bit = effectiveConfig.depth16Bit,
                                    edgeMarkingEnabled = effectiveConfig.edgeMarkingEnabled,
                                    videoFilter = effectiveConfig.videoFilter,
                                ),
                            )
                        } else {
                            onGameProfileChange(gameKey, null)
                        }
                    }
                } else {
                    null
                },
                onShowFpsChange = onShowFpsChange,
                onFpsPositionChange = onFpsPositionChange,
                onRecenterControls = if (onRecenterControls != null) {
                    {
                        onRecenterControls()
                        gameLayout.forceRecomputeLayout()
                        scope.launch {
                            snackbarHostState.showSnackbar(
                                context.getString(R.string.settings_input_layout_recenter_done),
                            )
                        }
                    }
                } else {
                    null
                },
                onDismiss = { pauseOverlay = PauseOverlayState.MAIN_MENU },
            )
        }
    }
}
