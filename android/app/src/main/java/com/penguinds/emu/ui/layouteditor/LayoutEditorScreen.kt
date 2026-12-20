package com.penguinds.emu.ui.layouteditor

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.graphics.Color as AndroidColor
import android.os.Build
import android.os.SystemClock
import androidx.activity.compose.BackHandler
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.clickable
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.interaction.DragInteraction
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.KeyboardArrowUp
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.colorResource
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextDecoration
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.mandatorySystemGestures
import androidx.compose.foundation.layout.navigationBars
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.systemGestures
import androidx.compose.foundation.layout.union
import androidx.compose.foundation.rememberScrollState
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.ControlLayoutOrientation
import com.penguinds.emu.data.TouchLayoutProfile
import com.penguinds.emu.data.TouchControlsLayout
import com.penguinds.emu.ControlsView
import com.penguinds.emu.ui.emulator.layout.ControlGroupId
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.ControlShape
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutInput
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutOutput
import com.penguinds.emu.ui.emulator.layout.withoutControls
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import com.penguinds.emu.ui.emulator.layout.EdgeInsetsPx
import com.penguinds.emu.ui.emulator.layout.LayoutRect
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.theme.PenguinDSActionDialog
import com.penguinds.emu.ui.theme.PenguinDSDestructiveConfirmDialog
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSTheme
import java.util.UUID
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.flow.collect
import kotlinx.coroutines.launch
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

@Composable
fun LayoutEditorScreen(
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
    layoutId: String? = null,
) {
    val config by viewModel.config.collectAsStateWithLifecycle()
    val newId = remember(layoutId) { layoutId ?: UUID.randomUUID().toString() }
    val newName = stringResource(R.string.settings_input_layout_new_name)
    val initialProfile = config.touchLayoutProfiles.firstOrNull { it.id == layoutId }
        ?: remember(newId, newName) { TouchLayoutProfile.newCustom(newId, newName) }
    var draft by rememberSaveable(layoutId, stateSaver = TouchLayoutProfileStateSaver) {
        mutableStateOf(initialProfile)
    }
    var selectedControl by rememberSaveable(layoutId) { mutableStateOf<ControlId?>(null) }
    var selectedComponent by rememberSaveable(layoutId) {
        mutableStateOf(
            selectedControl?.editorPlacementKey()
                ?.takeUnless { it in draft.hiddenControls }
                ?: ResizableControlIds.firstOrNull { it !in draft.hiddenControls }
                ?: ControlId.DPAD,
        )
    }
    var snapEnabled by rememberSaveable(layoutId) { mutableStateOf(true) }
    var undoStack by remember(layoutId) { mutableStateOf<List<TouchLayoutProfile>>(emptyList()) }
    var redoStack by remember(layoutId) { mutableStateOf<List<TouchLayoutProfile>>(emptyList()) }
    val propertiesScrollState = rememberScrollState()
    val individualSizeScrollState = rememberScrollState()
    val extraButtonsScrollState = rememberScrollState()
    val controlsViewRef = remember { arrayOfNulls<ControlsView>(1) }
    var canvasLayout by remember { mutableStateOf<ControlsLayoutOutput?>(null) }
    var showMenu by rememberSaveable(layoutId) { mutableStateOf(false) }
    var showProperties by rememberSaveable(layoutId) { mutableStateOf(false) }
    var propertiesPage by rememberSaveable(layoutId) { mutableStateOf(LayoutPropertiesPage.MAIN) }
    var showResetConfirmation by rememberSaveable(layoutId) { mutableStateOf(false) }
    var showSaveDialog by rememberSaveable(layoutId) { mutableStateOf(false) }
    var showReplaceDialog by rememberSaveable(layoutId) { mutableStateOf(false) }
    var saveInProgress by remember(layoutId) { mutableStateOf(false) }
    var saveFailed by remember(layoutId) { mutableStateOf(false) }
    var saveName by rememberSaveable(layoutId) {
        mutableStateOf(if (initialProfile.id == TouchLayoutProfile.DEFAULT_ID) newName else initialProfile.name)
    }
    var replaceProfileId by rememberSaveable(layoutId) { mutableStateOf<String?>(null) }
    var propertiesOriginal by rememberSaveable(layoutId, stateSaver = TouchLayoutProfileStateSaver) {
        mutableStateOf(draft)
    }

    fun commitDraft(next: TouchLayoutProfile) {
        if (next == draft) return
        val boundedHistory = if (undoStack.size >= MAX_HISTORY_ENTRIES) {
            undoStack.drop(undoStack.size - MAX_HISTORY_ENTRIES + 1)
        } else {
            undoStack
        }
        undoStack = boundedHistory + draft
        redoStack = emptyList()
        draft = next
    }

    fun undoDraft() {
        val previous = undoStack.lastOrNull() ?: return
        undoStack = undoStack.dropLast(1)
        redoStack = (redoStack + draft).takeLast(MAX_HISTORY_ENTRIES)
        draft = previous
        propertiesOriginal = previous
    }

    fun redoDraft() {
        val next = redoStack.lastOrNull() ?: return
        redoStack = redoStack.dropLast(1)
        undoStack = (undoStack + draft).takeLast(MAX_HISTORY_ENTRIES)
        draft = next
        propertiesOriginal = next
    }
    val scope = rememberCoroutineScope()
    val configuration = LocalConfiguration.current
    val deviceLandscape = configuration.orientation == android.content.res.Configuration.ORIENTATION_LANDSCAPE
    val landscape = when (draft.orientation) {
        ControlLayoutOrientation.FOLLOW_SYSTEM -> deviceLandscape
        ControlLayoutOrientation.PORTRAIT -> false
        ControlLayoutOrientation.LANDSCAPE -> true
    }
    val view = LocalView.current
    val activity = remember(view) { view.context.findActivity() }
    val isDarkTheme = PenguinDSTheme.colors.isDark
    val defaultLayoutName = stringResource(R.string.layout_editor_default_layout)
    val saveNameIsValid = saveName.trim().isNotEmpty() &&
        !saveName.trim().equals(defaultLayoutName, ignoreCase = true) &&
        !saveName.trim().equals("Predeterminado", ignoreCase = true)
    val saveId = remember(layoutId, newId) {
        if (layoutId == TouchLayoutProfile.DEFAULT_ID) UUID.randomUUID().toString() else newId
    }

    DisposableEffect(activity, view, isDarkTheme) {
        val window = activity?.window
        val controller = window?.let { WindowCompat.getInsetsController(it, view) }
        val oldLightStatus = controller?.isAppearanceLightStatusBars
        val oldLightNavigation = controller?.isAppearanceLightNavigationBars
        val oldStatusColor = window?.statusBarColor
        val oldNavigationColor = window?.navigationBarColor
        val oldContrastEnforced = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window?.isNavigationBarContrastEnforced
        } else {
            null
        }
        val wasNavigationVisible = ViewCompat.getRootWindowInsets(view)
            ?.isVisible(WindowInsetsCompat.Type.navigationBars()) ?: true
        val oldSystemBarsBehavior = controller?.systemBarsBehavior
        if (window != null) {
            window.statusBarColor = AndroidColor.TRANSPARENT
            window.navigationBarColor = AndroidColor.TRANSPARENT
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                window.isNavigationBarContrastEnforced = false
            }
            controller?.isAppearanceLightStatusBars = !isDarkTheme
            controller?.isAppearanceLightNavigationBars = !isDarkTheme
            controller?.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            controller?.hide(WindowInsetsCompat.Type.navigationBars())
        }
        onDispose {
            if (wasNavigationVisible) controller?.show(WindowInsetsCompat.Type.navigationBars())
            else controller?.hide(WindowInsetsCompat.Type.navigationBars())
            if (oldSystemBarsBehavior != null) controller?.systemBarsBehavior = oldSystemBarsBehavior
            if (oldLightStatus != null) controller?.isAppearanceLightStatusBars = oldLightStatus
            if (oldLightNavigation != null) controller?.isAppearanceLightNavigationBars = oldLightNavigation
            if (oldStatusColor != null) window?.statusBarColor = oldStatusColor
            if (oldNavigationColor != null) window?.navigationBarColor = oldNavigationColor
            if (oldContrastEnforced != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                window?.isNavigationBarContrastEnforced = oldContrastEnforced
            }
        }
    }

    fun saveLayout(targetId: String) {
        if (saveInProgress || !saveNameIsValid) return
        saveInProgress = true
        saveFailed = false
        val trimmedName = saveName.trim()
        val editedProfile = draft.copy(id = targetId, name = trimmedName, editedByUser = true)
        val draftId = draft.id
        scope.launch {
            try {
                viewModel.updateTouchLayoutProfilesAndAwait { currentProfiles, _ ->
                    val nextProfiles = currentProfiles.filterNot {
                        it.id == targetId || (draftId != TouchLayoutProfile.DEFAULT_ID && it.id == draftId)
                    } + editedProfile
                    nextProfiles to targetId
                }
                showSaveDialog = false
                showReplaceDialog = false
                showMenu = false
                onNavigateBack()
            } catch (error: CancellationException) {
                throw error
            } catch (error: Exception) {
                android.util.Log.e("PenguinDS", "No se pudo guardar el diseño táctil.", error)
                saveInProgress = false
                saveFailed = true
                showReplaceDialog = false
                showSaveDialog = true
            }
        }
    }

    BackHandler {
        when {
            showReplaceDialog -> {
                showReplaceDialog = false
                showSaveDialog = true
            }
            showSaveDialog -> if (!saveInProgress) showSaveDialog = false
            showResetConfirmation -> showResetConfirmation = false
            showProperties && propertiesPage != LayoutPropertiesPage.MAIN -> {
                propertiesPage = LayoutPropertiesPage.MAIN
            }
            showProperties -> {
                draft = propertiesOriginal
                showProperties = false
            }
            showMenu -> showMenu = false
            else -> showMenu = true
        }
    }

    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .background(colorResource(R.color.penguinds_editor_canvas_background)),
        ) {
            LayoutCanvas(
                profile = draft,
                isLandscape = landscape,
                leftHanded = config.leftHandedMode,
                snapEnabled = snapEnabled,
                selectedControl = selectedControl,
                onSelectControl = { id, _ -> selectedControl = id },
                onDeselectControl = { selectedControl = null },
                onPlacementChange = { id, placement, layout ->
                    commitDraft(draft.withPlacement(id, landscape, placement, layout))
                },
                onLayoutComputed = { canvasLayout = it },
                controlsViewRef = controlsViewRef,
            )
            if (!showMenu && !showProperties && !showResetConfirmation &&
                !showSaveDialog && !showReplaceDialog
            ) {
                LayoutEditorMenuTab(
                    modifier = Modifier.align(Alignment.CenterEnd),
                    onOpenMenu = { showMenu = true },
                )
            }
        }

        if (showMenu) {
            LayoutEditorMenuDialog(
                layoutSubtitle = stringResource(
                    R.string.layout_editor_active_layout,
                    if (draft.id == TouchLayoutProfile.DEFAULT_ID) {
                        stringResource(R.string.layout_editor_default_layout)
                    } else draft.name,
                ),
                onDismiss = { showMenu = false },
                onProperties = {
                    propertiesOriginal = draft
                    if (selectedComponent in draft.hiddenControls) {
                        selectedComponent = ResizableControlIds.firstOrNull { it !in draft.hiddenControls }
                            ?: ControlId.DPAD
                    }
                    propertiesPage = LayoutPropertiesPage.MAIN
                    showMenu = false
                    showProperties = true
                },
                onReset = {
                    showMenu = false
                    showResetConfirmation = true
                },
                onSave = {
                    saveFailed = false
                    saveName = if (draft.id == TouchLayoutProfile.DEFAULT_ID) newName else draft.name
                    showMenu = false
                    showSaveDialog = true
                },
                onExitWithoutSaving = {
                    showMenu = false
                    onNavigateBack()
                },
            )
        }

        if (showProperties) {
            LayoutPropertiesFlowDialog(
                profile = draft,
                layout = canvasLayout,
                isLandscape = landscape,
                page = propertiesPage,
                selectedComponent = selectedComponent,
                snapEnabled = snapEnabled,
                canUndo = undoStack.isNotEmpty(),
                canRedo = redoStack.isNotEmpty(),
                propertiesScrollState = propertiesScrollState,
                individualSizeScrollState = individualSizeScrollState,
                extraButtonsScrollState = extraButtonsScrollState,
                onSelectComponent = { selectedComponent = it },
                onSnapEnabledChange = { snapEnabled = it },
                onUndo = { undoDraft() },
                onRedo = { redoDraft() },
                onRecenterControls = {
                    val sanitized = draft.copy(
                        opacity = if (draft.opacity.isFinite()) draft.opacity.coerceIn(0.15f, 1f) else 0.45f,
                        buttonScale = if (draft.buttonScale.isFinite()) draft.buttonScale.coerceIn(0.5f, 2f) else 1f,
                        hiddenControls = draft.hiddenControls - ControlId.BTN_PAUSE,
                        portraitPlacements = ControlsLayoutCalculator.sanitizePlacements(draft.portraitPlacements),
                        landscapePlacements = ControlsLayoutCalculator.sanitizePlacements(draft.landscapePlacements),
                    )
                    commitDraft(sanitized)
                    propertiesOriginal = sanitized
                    selectedControl = null
                },
                onResetCurrentOrientation = {
                    val resetOrientation = if (landscape) {
                        draft.copy(
                            landscapePlacements = emptyMap(),
                            componentScalesLandscape = emptyMap(),
                        )
                    } else {
                        draft.copy(
                            portraitPlacements = emptyMap(),
                            componentScalesPortrait = emptyMap(),
                        )
                    }
                    commitDraft(resetOrientation)
                    propertiesOriginal = resetOrientation
                    selectedControl = null
                },
                onBack = { propertiesPage = LayoutPropertiesPage.MAIN },
                onOpenIndividualSize = { propertiesPage = LayoutPropertiesPage.INDIVIDUAL_SIZE },
                onOpenExtraButtons = { propertiesPage = LayoutPropertiesPage.EXTRA_BUTTONS },
                onDismiss = {
                    draft = propertiesOriginal
                    propertiesPage = LayoutPropertiesPage.MAIN
                    showProperties = false
                },
                onProfilePreview = { draft = it },
                onSave = {
                    val base = propertiesOriginal
                    if (it != base) {
                        undoStack = (undoStack + base).takeLast(MAX_HISTORY_ENTRIES)
                        redoStack = emptyList()
                    }
                    draft = it
                    propertiesOriginal = it
                    propertiesPage = LayoutPropertiesPage.MAIN
                    showProperties = false
                },
            )
        }

        if (showResetConfirmation) {
            ResetLayoutConfirmationDialog(
                onDismiss = { showResetConfirmation = false },
                onConfirm = {
                    commitDraft(draft.resetToDefaults())
                    selectedControl = null
                    showResetConfirmation = false
                },
            )
        }

        if (showSaveDialog) {
            LayoutSaveNameDialog(
                name = saveName,
                isValid = saveNameIsValid,
                saving = saveInProgress,
                error = saveFailed,
                onNameChange = { saveName = it },
                onDismiss = { if (!saveInProgress) showSaveDialog = false },
                onSave = {
                    val normalizedName = saveName.trim()
                    val existing = config.touchLayoutProfiles.firstOrNull {
                        it.id != saveId && it.name.trim().equals(normalizedName, ignoreCase = true)
                    }
                    if (existing == null) saveLayout(saveId) else {
                        replaceProfileId = existing.id
                        showSaveDialog = false
                        showReplaceDialog = true
                    }
                },
            )
        }

        if (showReplaceDialog) {
            LayoutReplaceConfirmationDialog(
                profileName = saveName.trim(),
                saving = saveInProgress,
                onDismiss = {
                    if (!saveInProgress) {
                        showReplaceDialog = false
                        showSaveDialog = true
                    }
                },
                onConfirm = { replaceProfileId?.let(::saveLayout) },
            )
        }
    }
}

@Composable
private fun LayoutEditorMenuTab(
    modifier: Modifier = Modifier,
    onOpenMenu: () -> Unit,
) {
    val view = LocalView.current
    val menuDescription = stringResource(R.string.layout_editor_menu_tab_description)
    val lastExcludedRect = remember { arrayOfNulls<android.graphics.Rect>(1) }
    DisposableEffect(view) {
        onDispose {
            lastExcludedRect[0] = null
            ViewCompat.setSystemGestureExclusionRects(view, emptyList())
        }
    }
    Box(
        modifier = modifier
            .onGloballyPositioned { coordinates ->
                if (!coordinates.isAttached || coordinates.size.width <= 0 || coordinates.size.height <= 0) {
                    return@onGloballyPositioned
                }
                val position = coordinates.positionInRoot()
                val nextRect = android.graphics.Rect(
                    position.x.roundToInt(),
                    position.y.roundToInt(),
                    (position.x + coordinates.size.width).roundToInt(),
                    (position.y + coordinates.size.height).roundToInt(),
                )
                if (lastExcludedRect[0] != nextRect) {
                    lastExcludedRect[0] = nextRect
                    ViewCompat.setSystemGestureExclusionRects(view, listOf(nextRect))
                }
            }
            .width(36.dp)
            .heightIn(min = 48.dp)
            .clip(RoundedCornerShape(topStart = 12.dp, bottomStart = 12.dp))
            .background(PenguinDSTheme.colors.iconBox.copy(alpha = 0.55f))
            .pointerInput(onOpenMenu) {
                var dragDistance = 0f
                detectHorizontalDragGestures(
                    onHorizontalDrag = { change, amount ->
                        change.consume()
                        dragDistance += amount
                    },
                    onDragEnd = {
                        if (dragDistance <= -viewConfiguration.touchSlop) onOpenMenu()
                        dragDistance = 0f
                    },
                    onDragCancel = { dragDistance = 0f },
                )
            }
            .clickable(onClick = onOpenMenu)
            .testTag("layout-editor-menu-tab"),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = stringResource(R.string.layout_editor_menu_tab_label),
            color = PenguinDSTheme.colors.onBrand,
            fontWeight = FontWeight.Bold,
            modifier = Modifier.semantics { contentDescription = menuDescription },
        )
    }
}


@Composable
private fun LayoutCanvas(
    profile: TouchLayoutProfile,
    isLandscape: Boolean,
    leftHanded: Boolean,
    snapEnabled: Boolean,
    selectedControl: ControlId?,
    onSelectControl: (ControlId, CustomControlPlacement) -> Unit,
    onDeselectControl: () -> Unit,
    onPlacementChange: (ControlId, CustomControlPlacement, ControlsLayoutOutput) -> Unit,
    onLayoutComputed: (ControlsLayoutOutput) -> Unit,
    controlsViewRef: Array<ControlsView?>,
) {
    val description = stringResource(R.string.layout_editor_canvas_description)
    val density = LocalDensity.current
    val view = LocalView.current
    val layoutDirection = LocalLayoutDirection.current
    val currentProfile by rememberUpdatedState(profile)
    val currentIsLandscape by rememberUpdatedState(isLandscape)
    val currentSnapEnabled by rememberUpdatedState(snapEnabled)
    val currentSelectedControl by rememberUpdatedState(selectedControl)
    val currentOnSelectControl by rememberUpdatedState(onSelectControl)
    val currentOnDeselectControl by rememberUpdatedState(onDeselectControl)
    val currentOnPlacementChange by rememberUpdatedState(onPlacementChange)
    val currentOnLayoutComputed by rememberUpdatedState(onLayoutComputed)
    // Insets reactivos en Compose: se actualizan al rotar, desplegar plegables o cambiar la barra de navegación.
    val sysBarsInsets = WindowInsets.statusBars.union(WindowInsets.displayCutout)
    val navBarsInsets = WindowInsets.navigationBars
    val systemInsets = EdgeInsetsPx(
        left = max(sysBarsInsets.getLeft(density, layoutDirection), navBarsInsets.getLeft(density, layoutDirection)),
        top = max(sysBarsInsets.getTop(density), navBarsInsets.getTop(density)),
        right = max(sysBarsInsets.getRight(density, layoutDirection), navBarsInsets.getRight(density, layoutDirection)),
        bottom = max(sysBarsInsets.getBottom(density), navBarsInsets.getBottom(density)),
    )
    val sysGesturesInsets = WindowInsets.systemGestures.union(WindowInsets.mandatorySystemGestures)
    val gestureInsets = EdgeInsetsPx(
        left = sysGesturesInsets.getLeft(density, layoutDirection),
        top = sysGesturesInsets.getTop(density),
        right = sysGesturesInsets.getRight(density, layoutDirection),
        bottom = sysGesturesInsets.getBottom(density),
    )
    BoxWithConstraints(
        modifier = Modifier
            .fillMaxSize()
            .testTag("layout-editor-canvas")
            .semantics { contentDescription = description },
    ) {
        val canvasWidthPx = with(density) { maxWidth.toPx() }.roundToInt().coerceAtLeast(1)
        val canvasHeightPx = with(density) { maxHeight.toPx() }.roundToInt().coerceAtLeast(1)
        val placements = remember(profile, isLandscape) { profile.placementsFor(isLandscape) }
        val layout = remember(
            canvasWidthPx,
            canvasHeightPx,
            density.density,
            systemInsets,
            gestureInsets,
            isLandscape,
            leftHanded,
            profile.preset,
            profile.components,
            profile.hiddenControls,
            placements,
            profile.componentScalesFor(isLandscape),
            profile.buttonScale,
        ) {
            val base = ControlsLayoutCalculator.compute(
                ControlsLayoutInput(
                    windowWidthPx = canvasWidthPx,
                    windowHeightPx = canvasHeightPx,
                    density = density.density,
                    safeSystemInsetsPx = systemInsets,
                    gestureInsetsPx = gestureInsets,
                    isLandscape = isLandscape,
                    leftHanded = leftHanded,
                    preset = when (profile.preset) {
                        TouchControlsLayout.STANDARD -> com.penguinds.emu.ui.emulator.layout.LayoutPreset.STANDARD
                        TouchControlsLayout.COMPACT -> com.penguinds.emu.ui.emulator.layout.LayoutPreset.COMPACT
                        TouchControlsLayout.SPACED -> com.penguinds.emu.ui.emulator.layout.LayoutPreset.SPACED
                    },
                    customPlacements = placements,
                    componentScales = profile.componentScalesFor(isLandscape),
                    buttonScale = profile.buttonScale,
                ),
            )
            val visibleIds = profile.components.flatMapTo(mutableSetOf()) { id ->
                ControlGroupId.forControl(id)?.members ?: listOf(id)
            }
            base.copy(
                controls = base.controls.filterKeys { it in visibleIds },
            ).withoutControls(profile.hiddenControls)
        }
        val currentLayout by rememberUpdatedState(layout)
        SideEffect { currentOnLayoutComputed(layout) }

        val topScreenColor = colorResource(R.color.penguinds_editor_top_screen)
        val bottomScreenColor = colorResource(R.color.penguinds_editor_bottom_screen)
        Canvas(Modifier.fillMaxSize()) {
            drawScreen(layout.topScreenPx, topScreenColor, Color.DarkGray)
            drawScreen(layout.bottomScreenPx, bottomScreenColor, Color.DarkGray)
        }
        AndroidView(
            modifier = Modifier.fillMaxSize(),
            factory = { context ->
                ControlsView(context).apply {
                    setEditorMode(true)
                    setEditorSelectedControl(selectedControl)
                    setOpacity(profile.opacity)
                    setGestureEdgeInsets(gestureInsets.left, gestureInsets.right)
                    applyLayout(layout)
                }.also { controlsViewRef[0] = it }
            },
            update = { controls ->
                controlsViewRef[0] = controls
                controls.setEditorMode(true)
                controls.setEditorSelectedControl(selectedControl)
                controls.setOpacity(profile.opacity)
                controls.setGestureEdgeInsets(gestureInsets.left, gestureInsets.right)
                controls.applyLayout(layout)
            },
        )

        Box(
            modifier = Modifier
                .fillMaxSize()
                .pointerInput(Unit) {
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        val gestureLayout = currentLayout
                        val gestureProfile = currentProfile
                        val gestureLandscape = currentIsLandscape
                        val downAt = SystemClock.uptimeMillis()
                        val hitId = gestureLayout.hitControl(down.position.x, down.position.y)
                        val placementKey = hitId?.editorPlacementKey()
                        val initialPlacement = placementKey?.let { id ->
                            gestureProfile.placementsFor(gestureLandscape)[id] ?: gestureLayout.defaultPlacementFor(id)
                        }
                        val draggedIds = placementKey?.editorGroupMembers().orEmpty()
                        val dragMembers = if (placementKey != null) {
                            gestureLayout.controls.values.filter { it.id in draggedIds }
                        } else {
                            emptyList()
                        }
                        // Coordenadas en PX consistentes con safeAreaPx y alignmentTargets (elimina la mezcla DP/PX).
                        val dragBoundsPx = if (dragMembers.isNotEmpty()) {
                            ControlsLayoutCalculator.controlGroupBoundsPx(dragMembers)
                        } else {
                            null
                        }
                        val anchorControlPx = placementKey?.let { gestureLayout.controls[it]?.touchRectPx }
                        val safeAreaPx = gestureLayout.safeAreaPx
                        val alignmentTargets = if (placementKey != null) {
                            ArrayList<LayoutRect>(gestureLayout.controls.size + 1).apply {
                                add(safeAreaPx)
                                for (control in gestureLayout.controls.values) {
                                    if (control.id !in draggedIds) add(control.touchRectPx)
                                }
                            }
                        } else {
                            emptyList()
                        }
                        val densityScale = gestureLayout.density
                        val snapDistance = 8f * densityScale
                        val minX = if (dragBoundsPx != null) safeAreaPx.left - dragBoundsPx.left else 0f
                        val maxX = if (dragBoundsPx != null) safeAreaPx.right - dragBoundsPx.right else 0f
                        val minY = if (dragBoundsPx != null) safeAreaPx.top - dragBoundsPx.top else 0f
                        val maxY = if (dragBoundsPx != null) safeAreaPx.bottom - dragBoundsPx.bottom else 0f

                        if (placementKey != null) {
                            controlsViewRef[0]?.setEditorDragControl(placementKey)
                            view.parent?.requestDisallowInterceptTouchEvent(true)
                        }

                        var lastPosition = down.position
                        var rawOffset = Offset.Zero
                        var dragOffset = Offset.Zero
                        var didDrag = false
                        var exceededTouchSlop = false
                        var hadMultiplePointers = false
                        var completed = false

                        try {
                            while (true) {
                                val event = awaitPointerEvent()
                                val pressedCount = event.changes.count { it.pressed }
                                if (pressedCount > 1) {
                                    hadMultiplePointers = true
                                }
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                val delta = change.position - lastPosition
                                if (pressedCount <= 1 && (delta.x != 0f || delta.y != 0f)) {
                                    if (placementKey != null && dragBoundsPx != null) {
                                        didDrag = true
                                        if (!exceededTouchSlop && hypot(
                                                change.position.x - down.position.x,
                                                change.position.y - down.position.y,
                                            ) > viewConfiguration.touchSlop
                                        ) {
                                            exceededTouchSlop = true
                                        }
                                        controlsViewRef[0]?.setEditorDragActive(true)
                                        val proposedX = rawOffset.x + delta.x
                                        val proposedY = rawOffset.y + delta.y
                                        val clampedX = if (minX <= maxX) proposedX.coerceIn(minX, maxX) else 0f
                                        val clampedY = if (minY <= maxY) proposedY.coerceIn(minY, maxY) else 0f
                                        rawOffset = Offset(clampedX, clampedY)

                                        val snapDx = if (currentSnapEnabled) {
                                            snapAxisOffset(
                                                offset = clampedX,
                                                start = dragBoundsPx.left,
                                                center = dragBoundsPx.centerX,
                                                end = dragBoundsPx.right,
                                                targets = alignmentTargets,
                                                horizontal = true,
                                                threshold = snapDistance,
                                            )
                                        } else {
                                            0f
                                        }
                                        val snapDy = if (currentSnapEnabled) {
                                            snapAxisOffset(
                                                offset = clampedY,
                                                start = dragBoundsPx.top,
                                                center = dragBoundsPx.centerY,
                                                end = dragBoundsPx.bottom,
                                                targets = alignmentTargets,
                                                horizontal = false,
                                                threshold = snapDistance,
                                            )
                                        } else {
                                            0f
                                        }
                                        dragOffset = Offset(
                                            if (minX <= maxX) (clampedX + snapDx).coerceIn(minX, maxX) else 0f,
                                            if (minY <= maxY) (clampedY + snapDy).coerceIn(minY, maxY) else 0f,
                                        )
                                        controlsViewRef[0]?.updateEditorDragOffset(dragOffset.x, dragOffset.y)
                                        change.consume()
                                    } else if (placementKey == null && !exceededTouchSlop) {
                                        exceededTouchSlop = hypot(
                                            change.position.x - down.position.x,
                                            change.position.y - down.position.y,
                                        ) > viewConfiguration.touchSlop
                                    }
                                }
                                lastPosition = change.position
                                if (!change.pressed) {
                                    completed = true
                                    change.consume()
                                    break
                                }
                            }
                        } finally {
                            if (placementKey != null) {
                                if (didDrag && exceededTouchSlop && anchorControlPx != null) {
                                    val initial = checkNotNull(initialPlacement)
                                    val safe = gestureLayout.safeAreaDp
                                    val finalCenterXDp = (anchorControlPx.centerX + dragOffset.x) / densityScale
                                    val finalCenterYDp = (anchorControlPx.centerY + dragOffset.y) / densityScale
                                    val (normX, normY) = ControlsLayoutCalculator.normalizedCenter(
                                        finalCenterXDp,
                                        finalCenterYDp,
                                        safe,
                                    )
                                    val updated = initial.copy(
                                        centerX = normX,
                                        centerY = normY,
                                    )
                                    currentOnPlacementChange(placementKey, updated, gestureLayout)
                                }
                                controlsViewRef[0]?.setEditorDragActive(false)
                                controlsViewRef[0]?.setEditorDragControl(null)
                                view.parent?.requestDisallowInterceptTouchEvent(false)
                            }
                        }

                        if (!completed) return@awaitEachGesture
                        val isShortTap = SystemClock.uptimeMillis() - downAt <= 300L
                        val isTap = isShortTap &&
                            !exceededTouchSlop &&
                            !hadMultiplePointers
                        if (placementKey != null && isTap) {
                            if (currentSelectedControl == placementKey) {
                                currentOnDeselectControl()
                                controlsViewRef[0]?.setEditorSelectedControl(null)
                            } else {
                                currentOnSelectControl(placementKey, checkNotNull(initialPlacement))
                                controlsViewRef[0]?.setEditorSelectedControl(placementKey)
                            }
                        }
                        if (placementKey == null && isTap && currentSelectedControl != null) {
                            currentOnDeselectControl()
                        }
                    }
                },
        )
    }
}

@Composable
private fun LayoutEditorMenuDialog(
    layoutSubtitle: String,
    onDismiss: () -> Unit,
    onProperties: () -> Unit,
    onReset: () -> Unit,
    onSave: () -> Unit,
    onExitWithoutSaving: () -> Unit,
) {
    PenguinDSActionDialog(
        title = stringResource(R.string.layout_editor_menu),
        subtitle = layoutSubtitle,
        onDismissRequest = onDismiss,
        actions = {
            LayoutEditorActionRow(
                title = stringResource(R.string.layout_editor_properties),
                icon = R.drawable.ic_tune,
                onClick = onProperties,
            )
            LayoutEditorActionRow(
                title = stringResource(R.string.layout_editor_reset_defaults),
                icon = R.drawable.ic_restart_alt,
                titleMaxLines = 2,
                onClick = onReset,
            )
            LayoutEditorActionRow(
                title = stringResource(R.string.layout_editor_save_exit),
                icon = R.drawable.ic_save,
                onClick = onSave,
            )
            LayoutEditorActionRow(
                title = stringResource(R.string.layout_editor_exit_without_saving),
                icon = R.drawable.ic_exit,
                destructive = true,
                showDivider = false,
                onClick = onExitWithoutSaving,
            )
        },
        footer = {
            PenguinDSSecondaryButton(
                text = stringResource(R.string.action_cancel),
                onClick = onDismiss,
                outlined = true,
            )
        },
    )
}

@Composable
private fun LayoutPropertiesNavigationRow(
    title: String,
    subtitle: String,
    showDivider: Boolean = true,
    modifier: Modifier = Modifier,
    onClick: () -> Unit,
) {
    Column(modifier = modifier) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 56.dp)
                .clickable(onClick = onClick)
                .padding(vertical = PenguinDSSpacing.xs),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleSmall,
                    fontWeight = FontWeight.SemiBold,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                )
                Text(
                    text = subtitle,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                )
            }
            Icon(
                imageVector = androidx.compose.material.icons.Icons.Rounded.KeyboardArrowDown,
                contentDescription = null,
                modifier = Modifier.graphicsLayer { rotationZ = -90f },
            )
        }
        if (showDivider) HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
    }
}

@Composable
private fun LayoutEditorActionRow(
    title: String,
    icon: Int,
    subtitle: String? = null,
    trailing: (@Composable () -> Unit)? = null,
    destructive: Boolean = false,
    enabled: Boolean = true,
    showDivider: Boolean = true,
    titleMaxLines: Int = 1,
    onClick: () -> Unit,
) {
    PenguinDSListRow(
        title = title,
        subtitle = subtitle,
        iconPainter = androidx.compose.ui.res.painterResource(icon),
        iconContainerColor = if (destructive) {
            PenguinDSTheme.colors.iconBoxDestructive
        } else {
            PenguinDSTheme.colors.iconBox
        },
        iconTint = PenguinDSTheme.colors.onBrand,
        enabled = enabled,
        showDivider = showDivider,
        trailing = trailing,
        titleMaxLines = titleMaxLines,
        textOverflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
        leadingContentSize = PenguinDSDimens.RowIconContainer,
        iconSpacing = PenguinDSDimens.RowIconSpacing,
        rowMinHeight = 64.dp,
        rowVerticalPadding = 8.dp,
        onClick = onClick,
    )
}

@Composable
private fun ResetLayoutConfirmationDialog(
    onDismiss: () -> Unit,
    onConfirm: () -> Unit,
) {
    PenguinDSDestructiveConfirmDialog(
        title = stringResource(R.string.layout_editor_reset_confirm_title),
        message = stringResource(R.string.layout_editor_reset_confirm_message),
        confirmLabel = stringResource(R.string.layout_editor_reset_action),
        cancelLabel = stringResource(R.string.action_cancel),
        onDismiss = onDismiss,
        onConfirm = onConfirm,
    )
}

@Composable
private fun LayoutSaveNameDialog(
    name: String,
    isValid: Boolean,
    saving: Boolean,
    error: Boolean,
    onNameChange: (String) -> Unit,
    onDismiss: () -> Unit,
    onSave: () -> Unit,
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
        ) {
            Text(
                text = stringResource(R.string.settings_input_layout_name),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            OutlinedTextField(
                value = name,
                onValueChange = onNameChange,
                singleLine = true,
                enabled = !saving,
                label = { Text(stringResource(R.string.settings_input_layout_name)) },
                isError = !isValid && name.isNotBlank(),
                modifier = Modifier.fillMaxWidth(),
            )
            if (error || (!isValid && name.isNotBlank())) {
                Text(
                    text = stringResource(
                        if (error) R.string.layout_editor_save_failed
                        else R.string.layout_editor_invalid_name,
                    ),
                    color = MaterialTheme.colorScheme.error,
                    style = MaterialTheme.typography.bodySmall,
                )
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(R.string.action_cancel),
                    onClick = onDismiss,
                    enabled = !saving,
                    outlined = true,
                    modifier = Modifier.weight(1f),
                )
                PenguinDSPrimaryButton(
                    text = stringResource(R.string.action_save),
                    onClick = onSave,
                    enabled = isValid && !saving,
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}

@Composable
private fun LayoutReplaceConfirmationDialog(
    profileName: String,
    saving: Boolean,
    onDismiss: () -> Unit,
    onConfirm: () -> Unit,
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md)) {
            Text(
                text = stringResource(R.string.layout_editor_replace_title),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Text(
                text = stringResource(R.string.layout_editor_replace_message, profileName),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(R.string.action_cancel),
                    onClick = onDismiss,
                    enabled = !saving,
                    outlined = true,
                    modifier = Modifier.weight(1f),
                )
                PenguinDSPrimaryButton(
                    text = stringResource(R.string.layout_editor_replace_action),
                    onClick = onConfirm,
                    enabled = !saving,
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}


private const val MAX_HISTORY_ENTRIES = 20
private enum class LayoutSliderId { OPACITY, BUTTON_SCALE, INDIVIDUAL_SCALE }
private enum class LayoutPropertiesPage { MAIN, INDIVIDUAL_SIZE, EXTRA_BUTTONS }

private val TouchLayoutProfileStateSaver = androidx.compose.runtime.saveable.Saver<TouchLayoutProfile, String>(
    save = { AppPreferences.serializeTouchLayoutProfiles(listOf(it)) },
    restore = { AppPreferences.deserializeTouchLayoutProfiles(it).firstOrNull() },
)

@Composable
private fun LayoutPropertiesFlowDialog(
    profile: TouchLayoutProfile,
    layout: ControlsLayoutOutput?,
    isLandscape: Boolean,
    page: LayoutPropertiesPage,
    selectedComponent: ControlId,
    snapEnabled: Boolean,
    canUndo: Boolean,
    canRedo: Boolean,
    propertiesScrollState: androidx.compose.foundation.ScrollState,
    individualSizeScrollState: androidx.compose.foundation.ScrollState,
    extraButtonsScrollState: androidx.compose.foundation.ScrollState,
    onSelectComponent: (ControlId) -> Unit,
    onSnapEnabledChange: (Boolean) -> Unit,
    onUndo: () -> Unit,
    onRedo: () -> Unit,
    onRecenterControls: () -> Unit,
    onResetCurrentOrientation: () -> Unit,
    onBack: () -> Unit,
    onOpenIndividualSize: () -> Unit,
    onOpenExtraButtons: () -> Unit,
    onDismiss: () -> Unit,
    onProfilePreview: (TouchLayoutProfile) -> Unit,
    onSave: (TouchLayoutProfile) -> Unit,
) {
    var menuExpanded by remember { mutableStateOf(false) }
    var draggingSlider by remember { mutableStateOf<LayoutSliderId?>(null) }
    val currentScale = profile.componentScaleFor(selectedComponent, isLandscape)
    val selectedDescription = stringResource(R.string.layout_editor_select_component)
    val dialogAlpha by animateFloatAsState(
        targetValue = if (draggingSlider == null) 1f else 0f,
        animationSpec = tween(150),
        label = "layoutEditorDragFade",
    )
    val scrollState = when (page) {
        LayoutPropertiesPage.MAIN -> propertiesScrollState
        LayoutPropertiesPage.INDIVIDUAL_SIZE -> individualSizeScrollState
        LayoutPropertiesPage.EXTRA_BUTTONS -> extraButtonsScrollState
    }
    val pageTitle = when (page) {
        LayoutPropertiesPage.MAIN -> stringResource(R.string.layout_editor_properties)
        LayoutPropertiesPage.INDIVIDUAL_SIZE -> stringResource(R.string.layout_editor_individual_size_title)
        LayoutPropertiesPage.EXTRA_BUTTONS -> stringResource(R.string.layout_editor_extra_buttons_title)
    }

    fun restoreDragVisuals() {
        draggingSlider = null
    }

    fun setDragging(slider: LayoutSliderId, dragging: Boolean) {
        if (dragging) draggingSlider = slider
        else if (draggingSlider == slider) restoreDragVisuals()
    }

    DisposableEffect(Unit) {
        onDispose { restoreDragVisuals() }
    }

    PenguinDSModalDialog(
        onDismissRequest = {
            if (draggingSlider == null) {
                restoreDragVisuals()
                if (page == LayoutPropertiesPage.MAIN) onDismiss() else onBack()
            }
        },
        alignment = Alignment.Center,
        scrimAlpha = 0.2f * dialogAlpha,
        surfaceAlpha = dialogAlpha,
    ) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
        ) {
            if (page == LayoutPropertiesPage.MAIN) {
                Text(
                    text = pageTitle,
                    style = MaterialTheme.typography.titleLarge,
                    fontWeight = FontWeight.Bold,
                    color = MaterialTheme.colorScheme.onSurface,
                    modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                )
            } else {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                ) {
                    androidx.compose.material3.IconButton(
                        onClick = onBack,
                        modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                    ) {
                        Icon(
                            imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                            contentDescription = stringResource(R.string.emulator_back),
                        )
                    }
                    Text(
                        text = pageTitle,
                        style = MaterialTheme.typography.titleLarge,
                        fontWeight = FontWeight.Bold,
                        color = MaterialTheme.colorScheme.onSurface,
                    )
                }
            }

            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(scrollState),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                when (page) {
                    LayoutPropertiesPage.MAIN -> {
                        LayoutEditorSlider(
                            title = stringResource(R.string.layout_editor_opacity_section),
                            value = profile.opacity,
                            valueRange = 0.15f..1f,
                            sliderId = LayoutSliderId.OPACITY,
                            draggingSlider = draggingSlider,
                            idleAlpha = dialogAlpha,
                            showReset = true,
                            onDraggingChanged = { setDragging(LayoutSliderId.OPACITY, it) },
                            onValueChange = { onProfilePreview(profile.copy(opacity = it)) },
                            onResetValue = { onProfilePreview(profile.copy(opacity = 0.45f)) },
                        )
                        HorizontalDivider(
                            color = MaterialTheme.colorScheme.outlineVariant,
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                        )
                        LayoutEditorSlider(
                            title = stringResource(R.string.layout_editor_component_size_section),
                            value = profile.buttonScale,
                            valueRange = 0.5f..2f,
                            sliderId = LayoutSliderId.BUTTON_SCALE,
                            draggingSlider = draggingSlider,
                            idleAlpha = dialogAlpha,
                            showReset = true,
                            onDraggingChanged = { setDragging(LayoutSliderId.BUTTON_SCALE, it) },
                            onResetValue = { onProfilePreview(profile.copy(buttonScale = 1f)) },
                            onValueChange = { value ->
                                val proposed = (value * 20f).roundToInt() / 20f
                                val snapped = if (snapEnabled) {
                                    layout?.let {
                                        snapControlScale(
                                            layout = it,
                                            controlIds = it.controls.keys,
                                            currentScale = profile.buttonScale,
                                            proposedScale = proposed,
                                            thresholdPx = 8f * it.density,
                                        )
                                    } ?: proposed
                                } else {
                                    proposed
                                }
                                onProfilePreview(profile.copy(buttonScale = snapped))
                            },
                        )
                        LayoutPropertiesNavigationRow(
                            title = stringResource(R.string.layout_editor_individual_size_title),
                            subtitle = stringResource(R.string.layout_editor_individual_size_subtitle),
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                            onClick = onOpenIndividualSize,
                        )
                        LayoutPropertiesNavigationRow(
                            title = stringResource(R.string.layout_editor_extra_buttons_title),
                            subtitle = stringResource(R.string.layout_editor_extra_buttons_subtitle),
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                            onClick = onOpenExtraButtons,
                        )
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .heightIn(min = 56.dp)
                                .graphicsLayer { alpha = dialogAlpha }
                                .clickable { onSnapEnabledChange(!snapEnabled) }
                                .padding(vertical = PenguinDSSpacing.xs),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = stringResource(R.string.layout_editor_snap_toggle_title),
                                    style = MaterialTheme.typography.titleSmall,
                                    fontWeight = FontWeight.SemiBold,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    maxLines = 1,
                                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                                )
                                Text(
                                    text = stringResource(R.string.layout_editor_snap_toggle_sub),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 2,
                                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                                )
                            }
                            Switch(
                                checked = snapEnabled,
                                onCheckedChange = onSnapEnabledChange,
                            )
                        }
                        HorizontalDivider(
                            color = MaterialTheme.colorScheme.outlineVariant,
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                        )
                        LayoutPropertiesNavigationRow(
                            title = stringResource(R.string.layout_editor_recenter_title),
                            subtitle = stringResource(R.string.layout_editor_recenter_sub),
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                            onClick = onRecenterControls,
                        )
                        LayoutPropertiesNavigationRow(
                            title = stringResource(R.string.layout_editor_reset_orientation_title),
                            subtitle = stringResource(R.string.layout_editor_reset_orientation_sub),
                            showDivider = canUndo || canRedo,
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                            onClick = onResetCurrentOrientation,
                        )
                        if (canUndo || canRedo) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .graphicsLayer { alpha = dialogAlpha },
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            ) {
                                PenguinDSSecondaryButton(
                                    text = stringResource(R.string.layout_editor_undo),
                                    onClick = onUndo,
                                    enabled = canUndo,
                                    outlined = true,
                                    modifier = Modifier.weight(1f),
                                )
                                PenguinDSSecondaryButton(
                                    text = stringResource(R.string.layout_editor_redo),
                                    onClick = onRedo,
                                    enabled = canRedo,
                                    outlined = true,
                                    modifier = Modifier.weight(1f),
                                )
                            }
                        }
                    }

                    LayoutPropertiesPage.INDIVIDUAL_SIZE -> {
                        Text(
                            text = stringResource(R.string.layout_editor_select_component),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                        )
                        Box(modifier = Modifier.graphicsLayer { alpha = dialogAlpha }) {
                            OutlinedButton(
                                onClick = { menuExpanded = true },
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .testTag("layout-editor-component-selector")
                                    .semantics { contentDescription = selectedDescription },
                                colors = ButtonDefaults.outlinedButtonColors(
                                    contentColor = MaterialTheme.colorScheme.onSurface,
                                ),
                                shape = RoundedCornerShape(12.dp),
                            ) {
                                Text(
                                    text = stringResource(componentLabel(selectedComponent)),
                                    modifier = Modifier.weight(1f),
                                    maxLines = 1,
                                    overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                                )
                                Icon(
                                    imageVector = androidx.compose.material.icons.Icons.Rounded.KeyboardArrowDown,
                                    contentDescription = null,
                                )
                            }
                            DropdownMenu(
                                expanded = menuExpanded,
                                onDismissRequest = { menuExpanded = false },
                            ) {
                                ResizableControlIds.filterNot { it in profile.hiddenControls }.forEach { id ->
                                    DropdownMenuItem(
                                        text = { Text(stringResource(componentLabel(id))) },
                                        onClick = {
                                            onSelectComponent(id)
                                            menuExpanded = false
                                        },
                                    )
                                }
                            }
                        }
                        LayoutEditorSlider(
                            title = stringResource(
                                R.string.layout_editor_individual_size_section,
                                stringResource(componentLabel(selectedComponent)),
                            ),
                            value = currentScale,
                            valueRange = 0.5f..2f,
                            sliderId = LayoutSliderId.INDIVIDUAL_SCALE,
                            draggingSlider = draggingSlider,
                            idleAlpha = dialogAlpha,
                            onDraggingChanged = { setDragging(LayoutSliderId.INDIVIDUAL_SCALE, it) },
                            onValueChange = { value ->
                                val proposed = (value * 20f).roundToInt() / 20f
                                val scale = if (snapEnabled) {
                                    layout?.let {
                                        snapControlScale(
                                            layout = it,
                                            controlIds = selectedComponent.editorGroupMembers().toSet(),
                                            currentScale = currentScale,
                                            proposedScale = proposed,
                                            thresholdPx = 8f * it.density,
                                        )
                                    } ?: proposed
                                } else {
                                    proposed
                                }
                                onProfilePreview(profile.withComponentScale(selectedComponent, scale, isLandscape))
                            },
                        )
                    }

                    LayoutPropertiesPage.EXTRA_BUTTONS -> {
                        listOf(
                            Triple(ControlId.BTN_PAUSE, R.string.layout_editor_control_pause, R.drawable.ic_pause),
                            Triple(ControlId.BTN_FAST_FORWARD, R.string.layout_editor_control_fast_forward, R.drawable.ic_fast_forward),
                            Triple(ControlId.BTN_SWAP_SCREENS, R.string.layout_editor_control_swap_screens, R.drawable.ic_swap_screens),
                        ).forEachIndexed { index, (id, label, icon) ->
                            PenguinDSListRow(
                                title = stringResource(label),
                                iconPainter = painterResource(icon),
                                trailing = {
                                    Switch(
                                        checked = id !in profile.hiddenControls,
                                        modifier = Modifier.testTag("layout-editor-extra-button-${id.name}"),
                                        onCheckedChange = { visible ->
                                            val updated = profile.copy(
                                                hiddenControls = if (visible) {
                                                    profile.hiddenControls - id
                                                } else {
                                                    profile.hiddenControls + id
                                                },
                                            )
                                            onProfilePreview(updated)
                                            if (!visible && selectedComponent == id) {
                                                onSelectComponent(
                                                    ResizableControlIds.firstOrNull { it !in updated.hiddenControls }
                                                        ?: ControlId.DPAD,
                                                )
                                            }
                                        },
                                    )
                                },
                                showDivider = index < 2,
                            )
                        }
                    }
                }
            }

            if (page == LayoutPropertiesPage.MAIN) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .graphicsLayer { alpha = dialogAlpha },
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.action_cancel),
                        onClick = onDismiss,
                        enabled = draggingSlider == null,
                        outlined = true,
                        modifier = Modifier.weight(1f),
                    )
                    PenguinDSPrimaryButton(
                        text = stringResource(R.string.action_accept),
                        onClick = { onSave(profile) },
                        enabled = draggingSlider == null,
                        modifier = Modifier.weight(1f),
                    )
                }
            } else {
                PenguinDSSecondaryButton(
                    text = stringResource(R.string.layout_editor_return),
                    onClick = onBack,
                    outlined = true,
                    modifier = Modifier.fillMaxWidth().graphicsLayer { alpha = dialogAlpha },
                )
            }
        }
    }
}


@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun LayoutEditorSlider(
    title: String,
    value: Float,
    valueRange: ClosedFloatingPointRange<Float>,
    sliderId: LayoutSliderId,
    draggingSlider: LayoutSliderId?,
    idleAlpha: Float,
    onDraggingChanged: (Boolean) -> Unit,
    showReset: Boolean = false,
    onResetValue: () -> Unit = {},
    onValueChange: (Float) -> Unit,
) {
    val interactionSource = remember { MutableInteractionSource() }
    val currentOnDraggingChanged by rememberUpdatedState(onDraggingChanged)
    val hostView = LocalView.current
    LaunchedEffect(interactionSource) {
        try {
            interactionSource.interactions.collect { interaction ->
                when (interaction) {
                    is DragInteraction.Start -> {
                        hostView.parent?.requestDisallowInterceptTouchEvent(true)
                        currentOnDraggingChanged(true)
                    }
                    is DragInteraction.Stop, is DragInteraction.Cancel -> {
                        hostView.parent?.requestDisallowInterceptTouchEvent(false)
                        currentOnDraggingChanged(false)
                    }
                }
            }
        } finally {
            hostView.parent?.requestDisallowInterceptTouchEvent(false)
            currentOnDraggingChanged(false)
        }
    }
    Column(
        modifier = Modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(2.dp),
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .graphicsLayer {
                    alpha = if (draggingSlider == sliderId) 0f else idleAlpha
                },
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleSmall,
                fontWeight = FontWeight.SemiBold,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis,
                modifier = Modifier
                    .weight(1f)
                    .padding(end = PenguinDSSpacing.sm),
            )
            if (showReset) {
                Text(
                    text = stringResource(R.string.action_reset),
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    textDecoration = TextDecoration.Underline,
                    modifier = Modifier
                        .padding(start = PenguinDSSpacing.sm)
                        .clickable(onClick = onResetValue),
                )
            }
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            Slider(
                value = value,
                onValueChange = onValueChange,
                onValueChangeFinished = {
                    hostView.parent?.requestDisallowInterceptTouchEvent(false)
                    currentOnDraggingChanged(false)
                },
                valueRange = valueRange,
                steps = 0,
                enabled = draggingSlider == null || draggingSlider == sliderId,
                interactionSource = interactionSource,
                colors = androidx.compose.material3.SliderDefaults.colors(
                    thumbColor = PenguinDSTheme.colors.accent,
                    activeTrackColor = PenguinDSTheme.colors.accent,
                    inactiveTrackColor = MaterialTheme.colorScheme.outlineVariant,
                ),
                modifier = Modifier
                    .weight(1f)
                    .heightIn(min = 48.dp)
                    .graphicsLayer { alpha = if (draggingSlider == sliderId) 1f else idleAlpha }
                    .drawBehind {
                        if (draggingSlider == sliderId) {
                            drawRoundRect(
                                color = Color.White.copy(alpha = 0.7f),
                                cornerRadius = CornerRadius(8.dp.toPx()),
                                style = Stroke(width = 1.dp.toPx()),
                            )
                        }
                    }
                    .testTag("layout-editor-slider-$sliderId"),
                thumb = {
                    Box(
                        Modifier
                            .size(20.dp)
                            .clip(CircleShape)
                            .background(PenguinDSTheme.colors.accent),
                    )
                },
            )
            Text(
                text = stringResource(R.string.layout_editor_size_percent, (value * 100).roundToInt()),
                style = MaterialTheme.typography.labelLarge,
                color = if (draggingSlider == sliderId) Color.White else MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                textAlign = TextAlign.End,
                modifier = Modifier
                    .width(56.dp)
                    .padding(start = PenguinDSSpacing.xs)
                    .graphicsLayer { alpha = if (draggingSlider == sliderId) 1f else idleAlpha }
                    .let { mod ->
                        if (draggingSlider == sliderId) {
                            mod
                                .clip(RoundedCornerShape(6.dp))
                                .background(Color.Black.copy(alpha = 0.72f))
                                .padding(horizontal = 4.dp, vertical = 2.dp)
                        } else {
                            mod
                        }
                    },
            )
        }
    }
}

private fun TouchLayoutProfile.placementsFor(isLandscape: Boolean) =
    if (isLandscape) landscapePlacements else portraitPlacements

private fun TouchLayoutProfile.componentScalesFor(isLandscape: Boolean) =
    if (isLandscape) componentScalesLandscape else componentScalesPortrait

private fun TouchLayoutProfile.withPlacement(
    id: ControlId,
    isLandscape: Boolean,
    placement: CustomControlPlacement,
    currentLayout: ControlsLayoutOutput,
): TouchLayoutProfile {
    var placements = placementsFor(isLandscape)
    var scales = componentScalesFor(isLandscape)
    val menuGroup = ControlGroupId.MENU
    if (id in menuGroup.members && menuGroup.members.any { it !in placements }) {
        val legacyScale = placements[menuGroup.placementKey]?.scale
        if (menuGroup.members.all { it in currentLayout.controls }) {
            placements = placements + menuGroup.members.associateWith { controlId ->
                val control = currentLayout.controls.getValue(controlId)
                currentLayout.defaultPlacementFor(controlId).copy(alpha = control.alpha)
            }
            if (legacyScale != null) {
                scales = scales + menuGroup.members.associateWith { scales[it] ?: legacyScale }
            }
        }
    }
    placements = placements + (id to placement)
    return if (isLandscape) {
        copy(landscapePlacements = placements, componentScalesLandscape = scales)
    } else {
        copy(portraitPlacements = placements, componentScalesPortrait = scales)
    }
}

private fun snapAxisOffset(
    offset: Float,
    start: Float,
    center: Float,
    end: Float,
    targets: List<LayoutRect>,
    horizontal: Boolean,
    threshold: Float,
): Float {
    val s0 = start + offset
    val s1 = center + offset
    val s2 = end + offset
    var bestDelta = 0f
    var bestAbs = threshold + 0.001f

    for (i in targets.indices) {
        val t = targets[i]
        val t0 = if (horizontal) t.left else t.top
        val t1 = if (horizontal) t.centerX else t.centerY
        val t2 = if (horizontal) t.right else t.bottom

        val d00 = t0 - s0; val a00 = abs(d00); if (a00 < bestAbs) { bestAbs = a00; bestDelta = d00 }
        val d01 = t1 - s0; val a01 = abs(d01); if (a01 < bestAbs) { bestAbs = a01; bestDelta = d01 }
        val d02 = t2 - s0; val a02 = abs(d02); if (a02 < bestAbs) { bestAbs = a02; bestDelta = d02 }
        val d10 = t0 - s1; val a10 = abs(d10); if (a10 < bestAbs) { bestAbs = a10; bestDelta = d10 }
        val d11 = t1 - s1; val a11 = abs(d11); if (a11 < bestAbs) { bestAbs = a11; bestDelta = d11 }
        val d12 = t2 - s1; val a12 = abs(d12); if (a12 < bestAbs) { bestAbs = a12; bestDelta = d12 }
        val d20 = t0 - s2; val a20 = abs(d20); if (a20 < bestAbs) { bestAbs = a20; bestDelta = d20 }
        val d21 = t1 - s2; val a21 = abs(d21); if (a21 < bestAbs) { bestAbs = a21; bestDelta = d21 }
        val d22 = t2 - s2; val a22 = abs(d22); if (a22 < bestAbs) { bestAbs = a22; bestDelta = d22 }
    }
    return bestDelta
}

private fun snapControlScale(
    layout: ControlsLayoutOutput,
    controlIds: Set<ControlId>,
    currentScale: Float,
    proposedScale: Float,
    thresholdPx: Float,
): Float {
    if (currentScale <= 0f || !currentScale.isFinite() || !proposedScale.isFinite() || controlIds.isEmpty()) {
        return proposedScale
    }

    val ratio = proposedScale / currentScale
    val safePx = layout.safeAreaPx
    var bestScale = proposedScale
    var bestDiff = Float.POSITIVE_INFINITY

    fun considerEdge(edge: Float, center: Float, target: Float) {
        val dist = edge - center
        if (abs(dist) < 0.001f) return
        val proposedEdge = center + dist * ratio
        if (abs(proposedEdge - target) <= thresholdPx) {
            val scale = currentScale * (target - center) / dist
            if (scale in 0.5f..2f) {
                val diff = abs(scale - proposedScale)
                if (diff < bestDiff) {
                    bestDiff = diff
                    bestScale = scale
                }
            }
        }
    }

    for (control in layout.controls.values) {
        if (control.id !in controlIds) continue
        val rect = control.touchRectPx
        val cx = rect.centerX
        val cy = rect.centerY

        // Safe area targets
        considerEdge(rect.left, cx, safePx.left)
        considerEdge(rect.left, cx, safePx.centerX)
        considerEdge(rect.left, cx, safePx.right)
        considerEdge(rect.right, cx, safePx.left)
        considerEdge(rect.right, cx, safePx.centerX)
        considerEdge(rect.right, cx, safePx.right)
        considerEdge(rect.top, cy, safePx.top)
        considerEdge(rect.top, cy, safePx.centerY)
        considerEdge(rect.top, cy, safePx.bottom)
        considerEdge(rect.bottom, cy, safePx.top)
        considerEdge(rect.bottom, cy, safePx.centerY)
        considerEdge(rect.bottom, cy, safePx.bottom)

        for (other in layout.controls.values) {
            if (other.id in controlIds) continue
            val t = other.touchRectPx
            considerEdge(rect.left, cx, t.left)
            considerEdge(rect.left, cx, t.centerX)
            considerEdge(rect.left, cx, t.right)
            considerEdge(rect.right, cx, t.left)
            considerEdge(rect.right, cx, t.centerX)
            considerEdge(rect.right, cx, t.right)
            considerEdge(rect.top, cy, t.top)
            considerEdge(rect.top, cy, t.centerY)
            considerEdge(rect.top, cy, t.bottom)
            considerEdge(rect.bottom, cy, t.top)
            considerEdge(rect.bottom, cy, t.centerY)
            considerEdge(rect.bottom, cy, t.bottom)
        }
    }
    return bestScale
}

private fun componentSize(id: ControlId) = when (id) {
    ControlId.DPAD -> 68.dp to 68.dp
    ControlId.BTN_START -> 64.dp to 36.dp
    ControlId.BTN_SELECT -> 64.dp to 36.dp
    ControlId.BTN_L -> 48.dp to 38.dp
    ControlId.BTN_R -> 48.dp to 38.dp
    ControlId.BTN_PAUSE -> 42.dp to 42.dp
    ControlId.BTN_FAST_FORWARD -> 42.dp to 42.dp
    ControlId.BTN_SWAP_SCREENS -> 42.dp to 42.dp
    else -> 46.dp to 46.dp
}

private fun componentLabel(id: ControlId): Int {
    if (ControlGroupId.forControl(id) == ControlGroupId.ACTION) {
        return R.string.layout_editor_control_action_group
    }
    return when (id) {
        ControlId.DPAD -> R.string.layout_editor_control_dpad
        ControlId.BTN_A -> R.string.layout_editor_control_action_group
        ControlId.BTN_B -> R.string.layout_editor_control_action_group
        ControlId.BTN_X -> R.string.layout_editor_control_action_group
        ControlId.BTN_Y -> R.string.layout_editor_control_action_group
        ControlId.BTN_L -> R.string.layout_editor_control_l
        ControlId.BTN_R -> R.string.layout_editor_control_r
        ControlId.BTN_START -> R.string.layout_editor_control_start
        ControlId.BTN_SELECT -> R.string.layout_editor_control_select
        ControlId.BTN_PAUSE -> R.string.layout_editor_control_pause
        ControlId.BTN_FAST_FORWARD -> R.string.layout_editor_control_fast_forward
        ControlId.BTN_SWAP_SCREENS -> R.string.layout_editor_control_swap_screens
    }
}

private val ResizableControlIds = listOf(
    ControlId.BTN_L,
    ControlId.BTN_R,
    ControlId.DPAD,
    ControlId.BTN_A,
    ControlId.BTN_SELECT,
    ControlId.BTN_START,
    ControlId.BTN_PAUSE,
    ControlId.BTN_FAST_FORWARD,
    ControlId.BTN_SWAP_SCREENS,
)

private fun TouchLayoutProfile.componentScaleFor(id: ControlId, isLandscape: Boolean): Float {
    val scales = componentScalesFor(isLandscape)
    val placements = placementsFor(isLandscape)
    val group = ControlGroupId.forControl(id)
    return scales[id]
        ?: placements[id]?.scale
        ?: group?.let { scales[it.placementKey] ?: placements[it.placementKey]?.scale }
        ?: 1f
}

private fun TouchLayoutProfile.withComponentScale(
    id: ControlId,
    scale: Float,
    isLandscape: Boolean,
): TouchLayoutProfile {
    val targetIds = if (ControlGroupId.forControl(id) == ControlGroupId.ACTION) {
        ControlGroupId.ACTION.members
    } else {
        listOf(id)
    }
    val updated = componentScalesFor(isLandscape) + targetIds.associateWith { scale.coerceIn(0.5f, 2f) }
    return if (isLandscape) {
        copy(componentScalesLandscape = updated)
    } else {
        copy(componentScalesPortrait = updated)
    }
}

private fun Context.findActivity(): Activity? {
    var current: Context = this
    while (current is ContextWrapper) {
        if (current is Activity) return current
        current = current.baseContext
    }
    return null
}

private fun androidx.compose.ui.graphics.drawscope.DrawScope.drawScreen(
    rect: LayoutRect,
    fill: Color,
    stroke: Color,
) {
    val left = rect.left
    val top = rect.top
    val width = rect.width
    val height = rect.height
    drawRect(
        color = fill,
        topLeft = Offset(left, top),
        size = androidx.compose.ui.geometry.Size(width, height),
    )
    drawRect(
        color = stroke,
        topLeft = Offset(left, top),
        size = androidx.compose.ui.geometry.Size(width, height),
        style = Stroke(width = 1.dp.toPx()),
    )
}

private fun ControlsLayoutOutput.hitControl(x: Float, y: Float): ControlId? {
    val entries = controls.values.toList()
    for (i in entries.lastIndex downTo 0) {
        val control = entries[i]
        val center = control.circleCenterDp
        if (control.shape == ControlShape.CIRCLE && center != null) {
            val dx = x - center.first * density
            val dy = y - center.second * density
            if (hypot(dx, dy) <= control.circleTouchRadiusDp * density) return control.id
        } else if (control.touchRectPx.contains(x, y)) {
            return control.id
        }
    }
    return null
}

private fun ControlId.editorPlacementKey(): ControlId =
    if (ControlGroupId.forControl(this) == ControlGroupId.ACTION) ControlGroupId.ACTION.placementKey else this

private fun ControlId.editorGroupMembers(): List<ControlId> =
    if (ControlGroupId.forControl(this) == ControlGroupId.ACTION) ControlGroupId.ACTION.members else listOf(this)

private fun ControlsLayoutOutput.defaultPlacementFor(id: ControlId): CustomControlPlacement {
    val control = controls[id] ?: return CustomControlPlacement(0.5f, 0.5f)
    val (nx, ny) = ControlsLayoutCalculator.normalizedCenter(
        control.touchRectDp.centerX,
        control.touchRectDp.centerY,
        safeAreaDp,
    )
    return CustomControlPlacement(
        normalizedCenterX = nx,
        normalizedCenterY = ny,
        scale = 1f,
    )
}
