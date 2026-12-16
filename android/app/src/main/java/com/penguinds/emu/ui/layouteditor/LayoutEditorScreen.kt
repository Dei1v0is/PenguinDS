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
import androidx.compose.ui.graphics.Shadow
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
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.navigationBars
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
                ?: ResizableControlIds.first { it !in draft.hiddenControls },
        )
    }
    val propertiesScrollState = rememberScrollState()
    val individualSizeScrollState = rememberScrollState()
    val extraButtonsScrollState = rememberScrollState()
    val controlsViewRef = remember { arrayOfNulls<ControlsView>(1) }
    var canvasLayout by remember { mutableStateOf<ControlsLayoutOutput?>(null) }
    var showMenu by rememberSaveable(layoutId) { mutableStateOf(false) }
    var showProperties by rememberSaveable(layoutId) { mutableStateOf(false) }
    var propertiesPage by rememberSaveable(layoutId) { mutableStateOf(LayoutPropertiesPage.MAIN) }
    var showResetConfirmation by remember { mutableStateOf(false) }
    var showSaveDialog by remember { mutableStateOf(false) }
    var showReplaceDialog by remember { mutableStateOf(false) }
    var saveInProgress by remember(layoutId) { mutableStateOf(false) }
    var saveFailed by remember(layoutId) { mutableStateOf(false) }
    var saveName by remember(layoutId, initialProfile) {
        mutableStateOf(if (initialProfile.id == TouchLayoutProfile.DEFAULT_ID) newName else initialProfile.name)
    }
    var replaceProfileId by remember { mutableStateOf<String?>(null) }
    var propertiesOriginal by rememberSaveable(layoutId, stateSaver = TouchLayoutProfileStateSaver) {
        mutableStateOf(draft)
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
        val editedProfile = draft.copy(id = targetId, name = saveName.trim(), editedByUser = true)
        val profiles = config.touchLayoutProfiles
            .filterNot { it.id == targetId || (draft.id != TouchLayoutProfile.DEFAULT_ID && it.id == draft.id) } +
            editedProfile
        scope.launch {
            try {
                viewModel.saveTouchLayoutProfilesAndAwait(profiles, targetId)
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
                selectedControl = selectedControl,
                onSelectControl = { id, _ -> selectedControl = id },
                onDeselectControl = { selectedControl = null },
                onPlacementChange = { id, placement, layout ->
                    draft = draft.withPlacement(id, landscape, placement, layout)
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
                        selectedComponent = ResizableControlIds.first { it !in draft.hiddenControls }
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
                propertiesScrollState = propertiesScrollState,
                individualSizeScrollState = individualSizeScrollState,
                extraButtonsScrollState = extraButtonsScrollState,
                onSelectComponent = { selectedComponent = it },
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
                    draft = it
                    propertiesPage = LayoutPropertiesPage.MAIN
                    showProperties = false
                },
            )
        }

        if (showResetConfirmation) {
            ResetLayoutConfirmationDialog(
                onDismiss = { showResetConfirmation = false },
                onConfirm = {
                    draft = draft.resetToDefaults()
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
                onDismiss = {
                    showReplaceDialog = false
                    showSaveDialog = true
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
    DisposableEffect(view) {
        onDispose { ViewCompat.setSystemGestureExclusionRects(view, emptyList()) }
    }
    Box(
        modifier = modifier
            .onGloballyPositioned { coordinates ->
                val position = coordinates.positionInRoot()
                ViewCompat.setSystemGestureExclusionRects(
                    view,
                    listOf(
                        android.graphics.Rect(
                            position.x.roundToInt(),
                            position.y.roundToInt(),
                            (position.x + coordinates.size.width).roundToInt(),
                            (position.y + coordinates.size.height).roundToInt(),
                        ),
                    ),
                )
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
    val currentSelectedControl by rememberUpdatedState(selectedControl)
    val currentOnSelectControl by rememberUpdatedState(onSelectControl)
    val currentOnDeselectControl by rememberUpdatedState(onDeselectControl)
    val currentOnPlacementChange by rememberUpdatedState(onPlacementChange)
    val currentOnLayoutComputed by rememberUpdatedState(onLayoutComputed)
    val rootInsets = ViewCompat.getRootWindowInsets(view)
    val systemInsets = rootInsets?.getInsetsIgnoringVisibility(
        WindowInsetsCompat.Type.statusBars() or WindowInsetsCompat.Type.displayCutout(),
    )?.let {
        EdgeInsetsPx(left = it.left, top = it.top, right = it.right, bottom = it.bottom)
    } ?: EdgeInsetsPx()
    val gestureInsets = rootInsets?.getInsetsIgnoringVisibility(
        WindowInsetsCompat.Type.systemGestures(),
    )?.let {
        EdgeInsetsPx(left = it.left, top = it.top, right = it.right, bottom = it.bottom)
    } ?: EdgeInsetsPx()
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
                    applyLayout(layout)
                }.also { controlsViewRef[0] = it }
            },
            update = { controls ->
                controlsViewRef[0] = controls
                controls.setEditorMode(true)
                controls.setEditorSelectedControl(selectedControl)
                controls.setOpacity(profile.opacity)
                controls.applyLayout(layout)
            },
        )

        Box(
            modifier = Modifier
                .fillMaxSize()
                .pointerInput(layout, isLandscape) {
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        val downAt = SystemClock.uptimeMillis()
                        val hitId = layout.hitControl(down.position.x, down.position.y)
                        val placementKey = hitId?.editorPlacementKey()
                        val initialPlacement = placementKey?.let { id ->
                            profile.placementsFor(isLandscape)[id] ?: layout.defaultPlacementFor(id)
                        }
                        val draggedIds = placementKey?.let { id ->
                            id.editorGroupMembers()
                        }.orEmpty()
                        val dragBounds = if (placementKey != null) {
                            ControlsLayoutCalculator.controlGroupBounds(
                                layout.controls.values.filter { it.id in draggedIds },
                            )
                        } else {
                            null
                        }

                        if (placementKey != null) {
                            controlsViewRef[0]?.setEditorDragControl(placementKey)
                            view.parent?.requestDisallowInterceptTouchEvent(true)
                        }

                        var lastPosition = down.position
                        var dragOffset = Offset.Zero
                        var didDrag = false
                        var exceededTouchSlop = false
                        var hadMultiplePointers = false
                        var completed = false

                        try {
                            while (true) {
                                val event = awaitPointerEvent()
                                if (event.changes.size > 1) {
                                    hadMultiplePointers = true
                                }
                                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                                val delta = change.position - lastPosition
                                if (!hadMultiplePointers && (delta.x != 0f || delta.y != 0f)) {
                                    if (placementKey != null && dragBounds != null) {
                                        didDrag = true
                                        if (hypot(
                                                change.position.x - down.position.x,
                                                change.position.y - down.position.y,
                                            ) > viewConfiguration.touchSlop
                                        ) {
                                            exceededTouchSlop = true
                                        }
                                        controlsViewRef[0]?.setEditorDragActive(true)
                                        val densityScale = layout.density
                                        val safeAreaPx = layout.safeAreaDp.toPx(densityScale)
                                        val minX = safeAreaPx.left - dragBounds.left
                                        val maxX = safeAreaPx.right - dragBounds.right
                                        val minY = safeAreaPx.top - dragBounds.top
                                        val maxY = safeAreaPx.bottom - dragBounds.bottom
                                        val proposed = dragOffset + delta
                                        val clamped = Offset(
                                            if (minX <= maxX) proposed.x.coerceIn(minX, maxX) else 0f,
                                            if (minY <= maxY) proposed.y.coerceIn(minY, maxY) else 0f,
                                        )
                                        val alignmentTargets = listOf(safeAreaPx) + layout.controls.values
                                            .filterNot { it.id in draggedIds }
                                            .map { it.touchRectPx }
                                        val snapDistance = 8f * densityScale
                                        val snapped = snapAxisOffset(
                                            offset = clamped.x,
                                            start = dragBounds.left,
                                            center = dragBounds.centerX,
                                            end = dragBounds.right,
                                            targets = alignmentTargets,
                                            horizontal = true,
                                            threshold = snapDistance,
                                        )
                                        val snappedY = snapAxisOffset(
                                            offset = clamped.y,
                                            start = dragBounds.top,
                                            center = dragBounds.centerY,
                                            end = dragBounds.bottom,
                                            targets = alignmentTargets,
                                            horizontal = false,
                                            threshold = snapDistance,
                                        )
                                        dragOffset = Offset(
                                            if (minX <= maxX) (clamped.x + snapped).coerceIn(minX, maxX) else 0f,
                                            if (minY <= maxY) (clamped.y + snappedY).coerceIn(minY, maxY) else 0f,
                                        )
                                        controlsViewRef[0]?.updateEditorDragOffset(dragOffset.x, dragOffset.y)
                                        change.consume()
                                    } else if (placementKey == null) {
                                        exceededTouchSlop = exceededTouchSlop ||
                                            hypot(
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
                                if (didDrag && exceededTouchSlop && !hadMultiplePointers) {
                                    val initial = checkNotNull(initialPlacement)
                                    val safe = layout.safeAreaDp
                                    val updated = initial.copy(
                                        centerX = (initial.normalizedCenterX +
                                            dragOffset.x / layout.density / safe.width).coerceIn(0f, 1f),
                                        centerY = (initial.normalizedCenterY +
                                            dragOffset.y / layout.density / safe.height).coerceIn(0f, 1f),
                                    )
                                    currentOnPlacementChange(placementKey, updated, layout)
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
                    outlined = true,
                    modifier = Modifier.weight(1f),
                )
                PenguinDSPrimaryButton(
                    text = stringResource(R.string.layout_editor_replace_action),
                    onClick = onConfirm,
                    modifier = Modifier.weight(1f),
                )
            }
        }
    }
}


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
    propertiesScrollState: androidx.compose.foundation.ScrollState,
    individualSizeScrollState: androidx.compose.foundation.ScrollState,
    extraButtonsScrollState: androidx.compose.foundation.ScrollState,
    onSelectComponent: (ControlId) -> Unit,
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
                                val snapped = layout?.let {
                                    snapControlScale(
                                        layout = it,
                                        controlIds = it.controls.keys,
                                        currentScale = profile.buttonScale,
                                        proposedScale = proposed,
                                        thresholdPx = 8f * it.density,
                                    )
                                } ?: proposed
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
                            showDivider = false,
                            modifier = Modifier.graphicsLayer { alpha = dialogAlpha },
                            onClick = onOpenExtraButtons,
                        )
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
                                val scale = layout?.let {
                                    snapControlScale(
                                        layout = it,
                                        controlIds = selectedComponent.editorGroupMembers().toSet(),
                                        currentScale = currentScale,
                                        proposedScale = proposed,
                                        thresholdPx = 8f * it.density,
                                    )
                                } ?: proposed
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
                                                    ResizableControlIds.first { it !in updated.hiddenControls },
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
                style = MaterialTheme.typography.labelLarge.copy(
                    shadow = if (draggingSlider == sliderId) {
                        Shadow(
                            color = Color.Black.copy(alpha = 0.8f),
                            offset = Offset(0f, 1f),
                            blurRadius = 4f,
                        )
                    } else {
                        null
                    },
                ),
                color = if (draggingSlider == sliderId) Color.White else MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                textAlign = TextAlign.End,
                modifier = Modifier
                    .width(56.dp)
                    .padding(start = PenguinDSSpacing.xs)
                    .graphicsLayer { alpha = if (draggingSlider == sliderId) 1f else idleAlpha },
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
    val sourcePoints = listOf(start + offset, center + offset, end + offset)
    val nearest = targets.asSequence()
        .flatMap { target ->
            val targetPoints = if (horizontal) {
                listOf(target.left, target.centerX, target.right)
            } else {
                listOf(target.top, target.centerY, target.bottom)
            }
            sourcePoints.asSequence().flatMap { source ->
                targetPoints.asSequence().map { it - source }
            }
        }
        .filter { kotlin.math.abs(it) <= threshold }
        .minByOrNull { kotlin.math.abs(it) }
    return nearest ?: 0f
}

private fun snapControlScale(
    layout: ControlsLayoutOutput,
    controlIds: Set<ControlId>,
    currentScale: Float,
    proposedScale: Float,
    thresholdPx: Float,
): Float {
    if (currentScale <= 0f || controlIds.isEmpty()) return proposedScale

    val movingControls = layout.controls.values.filter { it.id in controlIds }
    val targets = listOf(layout.safeAreaDp.toPx(layout.density)) + layout.controls.values
        .filterNot { it.id in controlIds }
        .map { it.touchRectPx }
    val candidates = buildList {
        movingControls.forEach { control ->
            val rect = control.touchRectPx
            val horizontalTargets = targets.flatMap { listOf(it.left, it.centerX, it.right) }
            val verticalTargets = targets.flatMap { listOf(it.top, it.centerY, it.bottom) }
            listOf(rect.left to rect.centerX, rect.right to rect.centerX).forEach { (edge, center) ->
                horizontalTargets.forEach { target ->
                    val proposedEdge = center + (edge - center) * proposedScale / currentScale
                    if (kotlin.math.abs(proposedEdge - target) <= thresholdPx) {
                        val scale = currentScale * (target - center) / (edge - center)
                        if (scale in 0.5f..2f) add(scale)
                    }
                }
            }
            listOf(rect.top to rect.centerY, rect.bottom to rect.centerY).forEach { (edge, center) ->
                verticalTargets.forEach { target ->
                    val proposedEdge = center + (edge - center) * proposedScale / currentScale
                    if (kotlin.math.abs(proposedEdge - target) <= thresholdPx) {
                        val scale = currentScale * (target - center) / (edge - center)
                        if (scale in 0.5f..2f) add(scale)
                    }
                }
            }
        }
    }
    return candidates.minByOrNull { kotlin.math.abs(it - proposedScale) } ?: proposedScale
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
    controls.values.forEach { control ->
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
    return CustomControlPlacement(
        normalizedCenterX = (control.touchRectDp.centerX - safeAreaDp.left) / safeAreaDp.width,
        normalizedCenterY = (control.touchRectDp.centerY - safeAreaDp.top) / safeAreaDp.height,
        scale = 1f,
    )
}
