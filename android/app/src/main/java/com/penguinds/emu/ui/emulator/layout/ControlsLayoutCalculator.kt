package com.penguinds.emu.ui.emulator.layout

import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sqrt

enum class ControlId {
    DPAD,
    BTN_A,
    BTN_B,
    BTN_X,
    BTN_Y,
    BTN_L,
    BTN_R,
    BTN_START,
    BTN_SELECT,
    BTN_PAUSE,
    BTN_FAST_FORWARD,
    BTN_SWAP_SCREENS,
}

enum class ControlGroupId(
    val placementKey: ControlId,
    val members: List<ControlId>,
) {
    ACTION(
        placementKey = ControlId.BTN_A,
        members = listOf(ControlId.BTN_A, ControlId.BTN_B, ControlId.BTN_X, ControlId.BTN_Y),
    ),
    MENU(
        placementKey = ControlId.BTN_START,
        members = listOf(ControlId.BTN_START, ControlId.BTN_SELECT),
    ),
    SHORTCUTS(
        placementKey = ControlId.BTN_PAUSE,
        members = listOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD, ControlId.BTN_SWAP_SCREENS),
    ),
    ;

    companion object {
        fun forControl(id: ControlId): ControlGroupId? = entries.firstOrNull { id in it.members }
    }
}

enum class ControlShape {
    DPAD,
    CIRCLE,
    PILL,
    ICON,
}

enum class LayoutPreset {
    STANDARD,
    COMPACT,
    SPACED,
}

data class EdgeInsetsPx(
    val left: Int = 0,
    val top: Int = 0,
    val right: Int = 0,
    val bottom: Int = 0,
)

data class LayoutRect(
    val left: Float,
    val top: Float,
    val right: Float,
    val bottom: Float,
) {
    val width: Float get() = right - left
    val height: Float get() = bottom - top
    val centerX: Float get() = (left + right) * 0.5f
    val centerY: Float get() = (top + bottom) * 0.5f

    fun contains(x: Float, y: Float): Boolean =
        x >= left && x <= right && y >= top && y <= bottom

    fun translated(dx: Float, dy: Float): LayoutRect =
        LayoutRect(left + dx, top + dy, right + dx, bottom + dy)

    fun isInside(outer: LayoutRect, eps: Float = 0.01f): Boolean =
        left >= outer.left - eps &&
            top >= outer.top - eps &&
            right <= outer.right + eps &&
            bottom <= outer.bottom + eps

    fun signedGapTo(other: LayoutRect): Float {
        val dx = max(0f, max(left - other.right, other.left - right))
        val dy = max(0f, max(top - other.bottom, other.top - bottom))
        return if (dx == 0f && dy == 0f) {
            // Solapados: devuelve valor negativo igual a la mínima penetración
            val overlapX = min(right, other.right) - max(left, other.left)
            val overlapY = min(bottom, other.bottom) - max(top, other.top)
            -min(overlapX, overlapY)
        } else {
            hypot(dx, dy)
        }
    }

    fun toPx(density: Float): LayoutRect = LayoutRect(
        left = left * density,
        top = top * density,
        right = right * density,
        bottom = bottom * density,
    )

    companion object {
        fun centered(cx: Float, cy: Float, w: Float, h: Float): LayoutRect =
            LayoutRect(cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f)
    }
}

data class ControlPlacement(
    val centerX: Float,
    val centerY: Float,
    val scale: Float,
    val alpha: Float,
    val visible: Boolean,
) {
    constructor(normalizedCenterX: Float, normalizedCenterY: Float) :
        this(normalizedCenterX, normalizedCenterY, 1f, 1f, true)

    constructor(normalizedCenterX: Float, normalizedCenterY: Float, scale: Float) :
        this(normalizedCenterX, normalizedCenterY, scale, 1f, true)

    constructor(normalizedCenterX: Float, normalizedCenterY: Float, scale: Float, hidden: Boolean) :
        this(normalizedCenterX, normalizedCenterY, scale, 1f, !hidden)

    val normalizedCenterX: Float get() = centerX
    val normalizedCenterY: Float get() = centerY
    val hidden: Boolean get() = !visible
}

typealias CustomControlPlacement = ControlPlacement

data class PlacedControl(
    val id: ControlId,
    val shape: ControlShape,
    val visualRectDp: LayoutRect,
    val touchRectDp: LayoutRect,
    val visualRectPx: LayoutRect,
    val touchRectPx: LayoutRect,
    val circleCenterDp: Pair<Float, Float>? = null,
    val circleVisualRadiusDp: Float = 0f,
    val circleTouchRadiusDp: Float = 0f,
    val alpha: Float = 1f,
)

data class ControlsLayoutInput(
    val windowWidthPx: Int,
    val windowHeightPx: Int,
    val density: Float,
    val safeSystemInsetsPx: EdgeInsetsPx = EdgeInsetsPx(),
    val gestureInsetsPx: EdgeInsetsPx = EdgeInsetsPx(),
    val isLandscape: Boolean = windowWidthPx > windowHeightPx,
    val userScale: Float = 1.0f,
    val preset: LayoutPreset = LayoutPreset.STANDARD,
    val leftHanded: Boolean = false,
    val swapScreens: Boolean = false,
    val controlsOverlay: Boolean = false,
    val customPlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
    val componentScales: Map<ControlId, Float> = emptyMap(),
    val buttonScale: Float = 1f,
)

data class ControlsLayoutOutput(
    val windowWidthPx: Int,
    val windowHeightPx: Int,
    val density: Float,
    val safeAreaDp: LayoutRect,
    val safeAreaPx: LayoutRect,
    val topScreenDp: LayoutRect,
    val bottomScreenDp: LayoutRect,
    val topScreenPx: LayoutRect,
    val bottomScreenPx: LayoutRect,
    val controls: Map<ControlId, PlacedControl>,
    val isOverlayMode: Boolean,
    val isCompactMode: Boolean,
    val isSideBySideScreens: Boolean,
    val appliedScaleFactor: Float,
    val validationPassed: Boolean,
)

fun ControlsLayoutOutput.withoutControls(hiddenControls: Set<ControlId>): ControlsLayoutOutput =
    if (hiddenControls.isEmpty()) this else copy(
        controls = controls.filterKeys { it !in hiddenControls },
    )

/**
 * Función pura de layout para pantallas y controles táctiles de PenguinDS.
 * Fuente única de verdad para renderizado, hit-testing y editor de layout.
 */
object ControlsLayoutCalculator {

    const val MIN_TOUCH_DP = 48f
    const val MIN_CONTROL_GAP_DP = 8f
    const val MIN_GROUP_GAP_DP = 12f
    const val SCREEN_GAP_DP = 8f
    const val MIN_BOTTOM_MARGIN_DP = 8f
    const val MIN_ACTION_TOUCH_DP = 44f
    const val MIN_ACTION_GAP_DP = 12f
    const val PORTRAIT_MIN_CONTROLS_H_DP = 220f
    const val LANDSCAPE_MIN_SIDE_W_DP = 200f
    const val MIN_SCALE_FACTOR = 0.75f
    const val MIN_COMPONENT_SCALE = 0.5f
    const val MAX_COMPONENT_SCALE = 2f
    const val TABLET_MIN_SW_DP = 600f
    const val TABLET_MAX_USER_SCALE = 1.25f
    const val PHONE_MAX_USER_SCALE = 1.40f
    const val TABLET_MAX_SCREEN_W_DP = 640f

    private const val DS_W = 256f
    private const val DS_H = 192f
    private const val DS_STACKED_H = 384f
    private val SQRT_2 = sqrt(2f)

    fun compute(input: ControlsLayoutInput): ControlsLayoutOutput {
        val density = input.density.coerceAtLeast(0.75f)
        val winW = (input.windowWidthPx.coerceAtLeast(1) / density)
        val winH = (input.windowHeightPx.coerceAtLeast(1) / density)

        val safeArea = computeSafeAreaDp(
            winW = winW,
            winH = winH,
            density = density,
            sysPx = input.safeSystemInsetsPx,
            gestPx = input.gestureInsetsPx,
        )

        val isTablet = min(winW, winH) >= TABLET_MIN_SW_DP
        val maxUserScale = if (isTablet) TABLET_MAX_USER_SCALE else PHONE_MAX_USER_SCALE
        val effectiveUserScale = input.userScale.coerceIn(MIN_SCALE_FACTOR, maxUserScale)

        val baseLayout = if (input.isLandscape) {
            computeLandscape(
                safe = safeArea,
                userScale = effectiveUserScale,
                isTablet = isTablet,
                preset = input.preset,
                leftHanded = input.leftHanded,
            )
        } else {
            computePortrait(
                safe = safeArea,
                userScale = effectiveUserScale,
                isTablet = isTablet,
                preset = input.preset,
                leftHanded = input.leftHanded,
            )
        }

        // Aplicar espejo zurdo si está activado
        val mirroredControls = if (input.leftHanded) {
            mirrorControlsHorizontally(baseLayout.controls, safeArea)
        } else {
            baseLayout.controls
        }

        // Aplicar posiciones personalizadas (validadas; si alguna invalida, se mantiene la por defecto)
        val finalControlsMap = applyCustomPlacements(
            defaults = mirroredControls,
            customs = input.customPlacements,
            safe = safeArea,
            density = density,
            componentScales = input.componentScales,
            buttonScale = input.buttonScale,
        )

        // Aplicar intercambio de pantallas sin mover los rectángulos asignados
        val (topScreenDp, bottomScreenDp) = if (input.swapScreens) {
            baseLayout.lowerScreen to baseLayout.upperScreen
        } else {
            baseLayout.upperScreen to baseLayout.lowerScreen
        }

        val placedMap = finalControlsMap.mapValues { (_, spec) ->
            PlacedControl(
                id = spec.id,
                shape = spec.shape,
                visualRectDp = spec.visualRect,
                touchRectDp = spec.touchRect,
                visualRectPx = spec.visualRect.toPx(density),
                touchRectPx = spec.touchRect.toPx(density),
                circleCenterDp = spec.circleCenter,
                circleVisualRadiusDp = spec.circleVisualR,
                circleTouchRadiusDp = spec.circleTouchR,
                alpha = spec.alpha,
            )
        }

        val overlayMode = input.controlsOverlay || baseLayout.isOverlayMode
        val valid = validateAll(
            safe = safeArea,
            screens = listOf(topScreenDp, bottomScreenDp),
            controls = placedMap.values.toList(),
            isOverlayMode = overlayMode,
        )

        return ControlsLayoutOutput(
            windowWidthPx = input.windowWidthPx,
            windowHeightPx = input.windowHeightPx,
            density = density,
            safeAreaDp = safeArea,
            safeAreaPx = safeArea.toPx(density),
            topScreenDp = topScreenDp,
            bottomScreenDp = bottomScreenDp,
            topScreenPx = topScreenDp.toPx(density),
            bottomScreenPx = bottomScreenDp.toPx(density),
            controls = placedMap,
            isOverlayMode = overlayMode,
            isCompactMode = baseLayout.isCompactMode,
            isSideBySideScreens = baseLayout.isSideBySide,
            appliedScaleFactor = baseLayout.appliedScale,
            validationPassed = valid,
        )
    }

    /**
     * Valida si un movimiento en el editor (o carga de customPlacements) cumple los invariantes:
     * dentro de zona segura, sin solapamientos con separación >= 8dp, y sin tapar pantallas si no es overlay.
     */
    fun isPlacementValid(
        candidate: PlacedControl,
        otherControls: Collection<PlacedControl>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
    ): Boolean = isSpecPlacementValid(
        candidate = candidate.toControlSpec(),
        otherControls = otherControls.map { it.toControlSpec() },
        safeAreaDp = safeAreaDp,
        screensDp = screensDp,
        isOverlayMode = isOverlayMode,
    )

    fun clampControlToSafeArea(control: PlacedControl, safeAreaDp: LayoutRect): PlacedControl =
        control.withControlSpec(clampSpecToSafeArea(control.toControlSpec(), safeAreaDp))

    fun resolveNearestValidPlacement(
        candidate: PlacedControl,
        fallback: PlacedControl,
        otherControls: Collection<PlacedControl>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
        gridDp: Float = 4f,
    ): PlacedControl {
        val resolved = resolveNearestValidSpec(
            candidate = candidate.toControlSpec(),
            fallback = fallback.toControlSpec(),
            otherControls = otherControls.map { it.toControlSpec() },
            safeAreaDp = safeAreaDp,
            screensDp = screensDp,
            isOverlayMode = isOverlayMode,
            gridDp = gridDp,
        )
        return candidate.withControlSpec(resolved)
    }

    fun normalizedCenter(centerX: Float, centerY: Float, safeAreaDp: LayoutRect): Pair<Float, Float> {
        val nx = if (safeAreaDp.width > 0f && centerX.isFinite() && safeAreaDp.left.isFinite()) {
            ((centerX - safeAreaDp.left) / safeAreaDp.width).coerceIn(0f, 1f)
        } else {
            0.5f
        }
        val ny = if (safeAreaDp.height > 0f && centerY.isFinite() && safeAreaDp.top.isFinite()) {
            ((centerY - safeAreaDp.top) / safeAreaDp.height).coerceIn(0f, 1f)
        } else {
            0.5f
        }
        return nx to ny
    }

    fun denormalizedCenter(normalizedX: Float, normalizedY: Float, safeAreaDp: LayoutRect): Pair<Float, Float> {
        val safeNx = if (normalizedX.isFinite()) normalizedX.coerceIn(0f, 1f) else 0.5f
        val safeNy = if (normalizedY.isFinite()) normalizedY.coerceIn(0f, 1f) else 0.5f
        return (safeAreaDp.left + safeAreaDp.width * safeNx) to
            (safeAreaDp.top + safeAreaDp.height * safeNy)
    }

    fun sanitizePlacements(
        placements: Map<ControlId, CustomControlPlacement>,
    ): Map<ControlId, CustomControlPlacement> = placements.mapValues { (_, placement) ->
        CustomControlPlacement(
            centerX = if (placement.centerX.isFinite()) placement.centerX.coerceIn(0.05f, 0.95f) else 0.5f,
            centerY = if (placement.centerY.isFinite()) placement.centerY.coerceIn(0.05f, 0.95f) else 0.5f,
            scale = if (placement.scale.isFinite()) placement.scale.coerceIn(MIN_COMPONENT_SCALE, MAX_COMPONENT_SCALE) else 1f,
            alpha = if (placement.alpha.isFinite()) {
                if (placement.visible) placement.alpha.coerceIn(0.15f, 1f) else placement.alpha.coerceIn(0f, 1f)
            } else {
                1f
            },
            visible = placement.visible,
        )
    }

    fun controlGroupBounds(controls: Collection<PlacedControl>): LayoutRect {
        require(controls.isNotEmpty())
        return LayoutRect(
            left = controls.minOf { min(it.visualRectDp.left, it.touchRectDp.left) },
            top = controls.minOf { min(it.visualRectDp.top, it.touchRectDp.top) },
            right = controls.maxOf { max(it.visualRectDp.right, it.touchRectDp.right) },
            bottom = controls.maxOf { max(it.visualRectDp.bottom, it.touchRectDp.bottom) },
        )
    }

    fun controlGroupBoundsPx(controls: Collection<PlacedControl>): LayoutRect {
        require(controls.isNotEmpty())
        return LayoutRect(
            left = controls.minOf { min(it.visualRectPx.left, it.touchRectPx.left) },
            top = controls.minOf { min(it.visualRectPx.top, it.touchRectPx.top) },
            right = controls.maxOf { max(it.visualRectPx.right, it.touchRectPx.right) },
            bottom = controls.maxOf { max(it.visualRectPx.bottom, it.touchRectPx.bottom) },
        )
    }

    fun scaleControlGroup(
        baseControls: Map<ControlId, PlacedControl>,
        centerX: Float,
        centerY: Float,
        scale: Float,
        density: Float,
        componentScales: Map<ControlId, Float> = emptyMap(),
        anchorId: ControlId? = null,
    ): Map<ControlId, PlacedControl> {
        if (baseControls.isEmpty()) return emptyMap()
        val groupCenter = controlGroupBounds(baseControls.values)
        val anchorX = groupCenter.centerX
        val anchorY = groupCenter.centerY
        val normalizedScale = scale.coerceIn(MIN_COMPONENT_SCALE, MAX_COMPONENT_SCALE)
        val offsetScale = groupOffsetScale(baseControls.values, normalizedScale, density, componentScales)
        val adjustedCenterX = anchorId?.let { id ->
            centerX - (baseControls.getValue(id).touchRectDp.centerX - anchorX) * offsetScale
        } ?: centerX
        val adjustedCenterY = anchorId?.let { id ->
            centerY - (baseControls.getValue(id).touchRectDp.centerY - anchorY) * offsetScale
        } ?: centerY
        return baseControls.mapValues { (id, control) ->
            val baseX = control.touchRectDp.centerX
            val baseY = control.touchRectDp.centerY
            val newX = adjustedCenterX + (baseX - anchorX) * offsetScale
            val newY = adjustedCenterY + (baseY - anchorY) * offsetScale
            val componentScale = componentScales[id]?.coerceIn(MIN_COMPONENT_SCALE, MAX_COMPONENT_SCALE)
                ?: normalizedScale
            scalePlacedControl(control, newX, newY, componentScale, density)
        }
    }

    fun clampControlGroupToSafeArea(
        controls: Map<ControlId, PlacedControl>,
        safeAreaDp: LayoutRect,
        marginDp: Float = MIN_CONTROL_GAP_DP,
    ): Map<ControlId, PlacedControl> {
        if (controls.isEmpty()) return controls
        val bounds = controlGroupBounds(controls.values)
        val minDx = safeAreaDp.left + marginDp - bounds.left
        val maxDx = safeAreaDp.right - marginDp - bounds.right
        val minDy = safeAreaDp.top + marginDp - bounds.top
        val maxDy = safeAreaDp.bottom - marginDp - bounds.bottom
        val dx = if (minDx <= maxDx) 0f.coerceIn(minDx, maxDx) else safeAreaDp.centerX - bounds.centerX
        val dy = if (minDy <= maxDy) 0f.coerceIn(minDy, maxDy) else safeAreaDp.centerY - bounds.centerY
        return translateControlGroup(controls, dx, dy)
    }

    fun isControlGroupPlacementValid(
        candidate: Map<ControlId, PlacedControl>,
        otherControls: Collection<PlacedControl>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
        marginDp: Float = MIN_CONTROL_GAP_DP,
    ): Boolean {
        if (candidate.isEmpty()) return false
        val bounds = controlGroupBounds(candidate.values)
        if (
            bounds.left < safeAreaDp.left + marginDp - 0.05f ||
            bounds.top < safeAreaDp.top + marginDp - 0.05f ||
            bounds.right > safeAreaDp.right - marginDp + 0.05f ||
            bounds.bottom > safeAreaDp.bottom - marginDp + 0.05f
        ) {
            return false
        }
        val siblings = candidate.values.toList()
        for (index in siblings.indices) {
            if (
                !isPlacementValid(
                    candidate = siblings[index],
                    otherControls = otherControls + siblings.filterIndexed { i, _ -> i != index },
                    safeAreaDp = safeAreaDp,
                    screensDp = screensDp,
                    isOverlayMode = isOverlayMode,
                )
            ) {
                return false
            }
        }
        return true
    }

    fun resolveNearestValidControlGroup(
        candidate: Map<ControlId, PlacedControl>,
        fallback: Map<ControlId, PlacedControl>,
        otherControls: Collection<PlacedControl>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
        marginDp: Float = MIN_CONTROL_GAP_DP,
        gridDp: Float = 4f,
    ): Map<ControlId, PlacedControl> {
        val clamped = clampControlGroupToSafeArea(candidate, safeAreaDp, marginDp)
        if (isControlGroupPlacementValid(clamped, otherControls, safeAreaDp, screensDp, isOverlayMode, marginDp)) {
            return clamped
        }

        val candidateBounds = controlGroupBounds(clamped.values)
        val fallbackBounds = controlGroupBounds(fallback.values)
        val minX = safeAreaDp.left + marginDp - (candidateBounds.left - candidateBounds.centerX)
        val maxX = safeAreaDp.right - marginDp - (candidateBounds.right - candidateBounds.centerX)
        val minY = safeAreaDp.top + marginDp - (candidateBounds.top - candidateBounds.centerY)
        val maxY = safeAreaDp.bottom - marginDp - (candidateBounds.bottom - candidateBounds.centerY)
        val step = gridDp.coerceAtLeast(1f)
        val fallbackIsValid = isControlGroupPlacementValid(
            fallback,
            otherControls,
            safeAreaDp,
            screensDp,
            isOverlayMode,
            marginDp,
        )
        val fallbackDx = fallbackBounds.centerX - candidateBounds.centerX
        val fallbackDy = fallbackBounds.centerY - candidateBounds.centerY
        var best = if (fallbackIsValid) fallback else null
        var bestDistanceSquared = if (fallbackIsValid) {
            fallbackDx * fallbackDx + fallbackDy * fallbackDy
        } else {
            Float.POSITIVE_INFINITY
        }
        var y = snapToGridDp(minY, step)
        while (y <= maxY + 0.001f) {
            val dy = y - candidateBounds.centerY
            val dySq = dy * dy
            if (dySq < bestDistanceSquared) {
                var x = snapToGridDp(minX, step)
                while (x <= maxX + 0.001f) {
                    val dx = x - candidateBounds.centerX
                    val distanceSquared = dx * dx + dySq
                    if (distanceSquared < bestDistanceSquared) {
                        val positioned = translateControlGroup(clamped, dx, dy)
                        if (
                            isControlGroupPlacementValid(
                                positioned,
                                otherControls,
                                safeAreaDp,
                                screensDp,
                                isOverlayMode,
                                marginDp,
                            )
                        ) {
                            best = positioned
                            bestDistanceSquared = distanceSquared
                        }
                    }
                    x += step
                }
            }
            y += step
        }
        return best ?: clamped
    }

    private fun translateControl(control: PlacedControl, centerX: Float, centerY: Float): PlacedControl {
        val dx = centerX - control.touchRectDp.centerX
        val dy = centerY - control.touchRectDp.centerY
        val visualRect = control.visualRectDp.translated(dx, dy)
        val touchRect = control.touchRectDp.translated(dx, dy)
        val density = safeDensityFrom(control)
        return control.copy(
            visualRectDp = visualRect,
            touchRectDp = touchRect,
            visualRectPx = visualRect.toPx(density),
            touchRectPx = touchRect.toPx(density),
            circleCenterDp = control.circleCenterDp?.let { (x, y) -> (x + dx) to (y + dy) },
        )
    }

    private fun safeDensityFrom(control: PlacedControl): Float {
        if (control.visualRectDp.width > 0f) {
            val ratio = control.visualRectPx.width / control.visualRectDp.width
            if (ratio.isFinite() && ratio > 0f) return ratio.coerceAtLeast(0.75f)
        }
        if (control.touchRectDp.width > 0f) {
            val ratio = control.touchRectPx.width / control.touchRectDp.width
            if (ratio.isFinite() && ratio > 0f) return ratio.coerceAtLeast(0.75f)
        }
        return 1f
    }

    private fun translateControlGroup(
        controls: Map<ControlId, PlacedControl>,
        dx: Float,
        dy: Float,
    ): Map<ControlId, PlacedControl> = controls.mapValues { (_, control) ->
        translateControl(
            control,
            control.touchRectDp.centerX + dx,
            control.touchRectDp.centerY + dy,
        )
    }

    private fun scalePlacedControl(
        control: PlacedControl,
        centerX: Float,
        centerY: Float,
        scale: Float,
        density: Float,
    ): PlacedControl {
        val visualWidth = control.visualRectDp.width * scale
        val visualHeight = control.visualRectDp.height * scale
        val touchWidth = max(MIN_TOUCH_DP, control.touchRectDp.width * scale)
        val touchHeight = max(MIN_TOUCH_DP, control.touchRectDp.height * scale)
        val visualRect = LayoutRect.centered(centerX, centerY, visualWidth, visualHeight)
        val touchRect = LayoutRect.centered(centerX, centerY, touchWidth, touchHeight)
        if (control.shape != ControlShape.CIRCLE) {
            return control.copy(
                visualRectDp = visualRect,
                touchRectDp = touchRect,
                visualRectPx = visualRect.toPx(density),
                touchRectPx = touchRect.toPx(density),
            )
        }

        val visualRadius = control.circleVisualRadiusDp * scale
        val touchRadius = max(MIN_TOUCH_DP * 0.5f, control.circleTouchRadiusDp * scale)
        val circleVisualRect = LayoutRect.centered(centerX, centerY, visualRadius * 2f, visualRadius * 2f)
        val circleTouchRect = LayoutRect.centered(centerX, centerY, touchRadius * 2f, touchRadius * 2f)
        return control.copy(
            visualRectDp = circleVisualRect,
            touchRectDp = circleTouchRect,
            visualRectPx = circleVisualRect.toPx(density),
            touchRectPx = circleTouchRect.toPx(density),
            circleCenterDp = centerX to centerY,
            circleVisualRadiusDp = visualRadius,
            circleTouchRadiusDp = touchRadius,
        )
    }

    private fun groupOffsetScale(
        controls: Collection<PlacedControl>,
        scale: Float,
        density: Float,
        componentScales: Map<ControlId, Float> = emptyMap(),
    ): Float {
        if (controls.size <= 1) return scale
        val bounds = controlGroupBounds(controls)
        val baseCenterX = bounds.centerX
        val baseCenterY = bounds.centerY
        var offsetScale = scale
        repeat(40) {
            val scaled = controls.map { control ->
                scalePlacedControl(
                    control = control,
                    centerX = baseCenterX + (control.touchRectDp.centerX - baseCenterX) * offsetScale,
                    centerY = baseCenterY + (control.touchRectDp.centerY - baseCenterY) * offsetScale,
                    scale = componentScales[control.id]?.coerceIn(MIN_COMPONENT_SCALE, MAX_COMPONENT_SCALE) ?: scale,
                    density = density,
                )
            }
            val noOverlap = scaled.indices.all { i ->
                (i + 1 until scaled.size).all { j ->
                    controlGap(scaled[i], scaled[j]) >= MIN_CONTROL_GAP_DP - 0.05f
                }
            }
            if (noOverlap) return offsetScale
            offsetScale += 0.025f
        }
        return offsetScale
    }

    private fun controlGap(first: PlacedControl, second: PlacedControl): Float =
        gapBetween(first.toControlSpec(), second.toControlSpec())

    fun snapToGridDp(valueDp: Float, gridDp: Float = 4f): Float =
        (valueDp / gridDp).roundToInt() * gridDp

    // --- Internals ----------------------------------------------------------

    private data class ControlSpec(
        val id: ControlId,
        val shape: ControlShape,
        val visualRect: LayoutRect,
        val touchRect: LayoutRect,
        val circleCenter: Pair<Float, Float>? = null,
        val circleVisualR: Float = 0f,
        val circleTouchR: Float = 0f,
        val alpha: Float = 1f,
    )

    private fun PlacedControl.toControlSpec(): ControlSpec = ControlSpec(
        id = id,
        shape = shape,
        visualRect = visualRectDp,
        touchRect = touchRectDp,
        circleCenter = circleCenterDp,
        circleVisualR = circleVisualRadiusDp,
        circleTouchR = circleTouchRadiusDp,
        alpha = alpha,
    )

    private fun PlacedControl.withControlSpec(spec: ControlSpec): PlacedControl {
        val density = safeDensityFrom(this)
        return copy(
            visualRectDp = spec.visualRect,
            touchRectDp = spec.touchRect,
            visualRectPx = spec.visualRect.toPx(density),
            touchRectPx = spec.touchRect.toPx(density),
            circleCenterDp = spec.circleCenter,
            circleVisualRadiusDp = spec.circleVisualR,
            circleTouchRadiusDp = spec.circleTouchR,
            alpha = spec.alpha,
        )
    }

    private fun resolveNearestValidSpec(
        candidate: ControlSpec,
        fallback: ControlSpec,
        otherControls: Collection<ControlSpec>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
        gridDp: Float = 4f,
    ): ControlSpec {
        val clamped = clampSpecToSafeArea(candidate, safeAreaDp)
        if (isSpecPlacementValid(clamped, otherControls, safeAreaDp, screensDp, isOverlayMode)) {
            return clamped
        }

        val step = gridDp.coerceAtLeast(1f)
        val centerX = clamped.touchRect.centerX
        val centerY = clamped.touchRect.centerY
        val leftOffset = min(clamped.touchRect.left, clamped.visualRect.left) - centerX
        val rightOffset = max(clamped.touchRect.right, clamped.visualRect.right) - centerX
        val topOffset = min(clamped.touchRect.top, clamped.visualRect.top) - centerY
        val bottomOffset = max(clamped.touchRect.bottom, clamped.visualRect.bottom) - centerY
        val minX = safeAreaDp.left - leftOffset
        val maxX = safeAreaDp.right - rightOffset
        val minY = safeAreaDp.top - topOffset
        val maxY = safeAreaDp.bottom - bottomOffset
        val fallbackIsValid = isSpecPlacementValid(
            fallback,
            otherControls,
            safeAreaDp,
            screensDp,
            isOverlayMode,
        )
        val fallbackDx = fallback.touchRect.centerX - centerX
        val fallbackDy = fallback.touchRect.centerY - centerY
        var best: ControlSpec? = if (fallbackIsValid) fallback else null
        var bestDistanceSquared = if (fallbackIsValid) {
            fallbackDx * fallbackDx + fallbackDy * fallbackDy
        } else {
            Float.POSITIVE_INFINITY
        }
        var y = snapToGridDp(minY, step)

        while (y <= maxY + 0.001f) {
            val dy = y - centerY
            val dySq = dy * dy
            if (dySq < bestDistanceSquared) {
                var x = snapToGridDp(minX, step)
                while (x <= maxX + 0.001f) {
                    val dx = x - centerX
                    val distanceSquared = dx * dx + dySq
                    if (distanceSquared < bestDistanceSquared) {
                        val positioned = translateSpec(clamped, x, y)
                        if (isSpecPlacementValid(positioned, otherControls, safeAreaDp, screensDp, isOverlayMode)) {
                            best = positioned
                            bestDistanceSquared = distanceSquared
                        }
                    }
                    x += step
                }
            }
            y += step
        }

        return best ?: clamped
    }

    private fun clampSpecToSafeArea(control: ControlSpec, safeAreaDp: LayoutRect): ControlSpec {
        val centerX = control.touchRect.centerX
        val centerY = control.touchRect.centerY
        val leftOffset = min(control.touchRect.left, control.visualRect.left) - centerX
        val rightOffset = max(control.touchRect.right, control.visualRect.right) - centerX
        val topOffset = min(control.touchRect.top, control.visualRect.top) - centerY
        val bottomOffset = max(control.touchRect.bottom, control.visualRect.bottom) - centerY
        val minX = safeAreaDp.left - leftOffset
        val maxX = safeAreaDp.right - rightOffset
        val minY = safeAreaDp.top - topOffset
        val maxY = safeAreaDp.bottom - bottomOffset

        return translateSpec(
            control,
            centerX = if (minX <= maxX) centerX.coerceIn(minX, maxX) else safeAreaDp.centerX,
            centerY = if (minY <= maxY) centerY.coerceIn(minY, maxY) else safeAreaDp.centerY,
        )
    }

    private fun translateSpec(control: ControlSpec, centerX: Float, centerY: Float): ControlSpec {
        val dx = centerX - control.touchRect.centerX
        val dy = centerY - control.touchRect.centerY
        return control.copy(
            visualRect = control.visualRect.translated(dx, dy),
            touchRect = control.touchRect.translated(dx, dy),
            circleCenter = control.circleCenter?.let { (x, y) -> (x + dx) to (y + dy) },
        )
    }

    private fun isSpecPlacementValid(
        candidate: ControlSpec,
        otherControls: Collection<ControlSpec>,
        safeAreaDp: LayoutRect,
        screensDp: List<LayoutRect>,
        isOverlayMode: Boolean,
    ): Boolean {
        if (!candidate.touchRect.isInside(safeAreaDp) || !candidate.visualRect.isInside(safeAreaDp)) return false
        if (!isOverlayMode && screensDp.any { candidate.touchRect.signedGapTo(it) < 0f }) return false
        return otherControls
            .filterNot { it.id == candidate.id }
            .all { gapBetween(candidate, it) >= MIN_CONTROL_GAP_DP - 0.05f }
    }

    private data class InternalLayout(
        val upperScreen: LayoutRect,
        val lowerScreen: LayoutRect,
        val controls: Map<ControlId, ControlSpec>,
        val isOverlayMode: Boolean,
        val isCompactMode: Boolean,
        val isSideBySide: Boolean,
        val appliedScale: Float,
    )

    private fun computeSafeAreaDp(
        winW: Float,
        winH: Float,
        density: Float,
        sysPx: EdgeInsetsPx,
        gestPx: EdgeInsetsPx,
    ): LayoutRect {
        val sysL = sysPx.left.coerceAtLeast(0) / density
        val sysT = sysPx.top.coerceAtLeast(0) / density
        val sysR = sysPx.right.coerceAtLeast(0) / density
        val sysB = sysPx.bottom.coerceAtLeast(0) / density

        val gestT = gestPx.top.coerceAtLeast(0) / density
        val gestB = gestPx.bottom.coerceAtLeast(0) / density

        val sideMarginBase = max(6f, 0.02f * winW)
        val left = maxOf(sysL, sideMarginBase)
        val right = winW - maxOf(sysR, sideMarginBase)
        val top = maxOf(sysT, gestT, 8f)
        val bottom = winH - maxOf(sysB, gestB, MIN_BOTTOM_MARGIN_DP)

        return LayoutRect(
            left = left.coerceIn(0f, winW * 0.45f),
            top = top.coerceIn(0f, winH * 0.45f),
            right = right.coerceAtLeast(left + 1f).coerceAtMost(winW),
            bottom = bottom.coerceAtLeast(top + 1f).coerceAtMost(winH),
        )
    }

    private fun computePortrait(
        safe: LayoutRect,
        userScale: Float,
        isTablet: Boolean,
        preset: LayoutPreset,
        leftHanded: Boolean,
    ): InternalLayout {
        val maxScreenW = if (isTablet) min(safe.width, TABLET_MAX_SCREEN_W_DP) else safe.width
        val screenGapBelow = MIN_GROUP_GAP_DP
        val idealScreenScale = min(
            maxScreenW / DS_W,
            (
                safe.height - PORTRAIT_MIN_CONTROLS_H_DP - screenGapBelow - SCREEN_GAP_DP
                ).coerceAtLeast(80f) / DS_STACKED_H,
        )

        val screenMultipliers = floatArrayOf(1.0f, 0.95f, 0.90f, 0.85f, 0.78f, 0.70f, 0.60f, 0.50f, 0.35f, 0.20f)
        val totalScales = buildScaleCandidates(userScale, isTablet)
        val preferredScales = totalScales.filter { it >= max(MIN_SCALE_FACTOR, userScale * 0.90f) }
        val compactModes = booleanArrayOf(false, true)

        for (compact in compactModes) {
            for (scrMult in screenMultipliers.take(3)) {
                val scrScale = idealScreenScale * scrMult
                val scrW = DS_W * scrScale
                val scrTopH = DS_H * scrScale
                val scrLeft = safe.centerX - scrW * 0.5f
                val upper = LayoutRect(scrLeft, safe.top, scrLeft + scrW, safe.top + scrTopH)
                val lower = LayoutRect(
                    scrLeft,
                    upper.bottom + SCREEN_GAP_DP,
                    scrLeft + scrW,
                    upper.bottom + SCREEN_GAP_DP + scrTopH,
                )
                val ctrlTop = lower.bottom + screenGapBelow
                if (ctrlTop >= safe.bottom - MIN_TOUCH_DP) continue

                val ctrlZone = LayoutRect(safe.left, ctrlTop, safe.right, safe.bottom)
                for (totalScale in preferredScales) {
                    val placed = tryLayoutPortraitControls(
                        zone = ctrlZone,
                        safe = safe,
                        totalScale = totalScale,
                        isTablet = isTablet,
                        preset = preset,
                        compactMode = compact,
                    )
                    if (placed != null) {
                        val candidate = if (leftHanded) mirrorControlsHorizontally(placed, safe) else placed
                        if (isSetValid(safe, listOf(upper, lower), candidate.values, isOverlay = false)) {
                            return InternalLayout(
                                upperScreen = upper,
                                lowerScreen = lower,
                                controls = placed,
                                isOverlayMode = false,
                                isCompactMode = compact,
                                isSideBySide = false,
                                appliedScale = (totalScale / userScale).coerceIn(MIN_SCALE_FACTOR, 1.0f),
                            )
                        }
                    }
                }
            }
        }

        for (compact in compactModes) {
            for (scrMult in screenMultipliers.drop(3)) {
                val scrScale = idealScreenScale * scrMult
                val scrW = DS_W * scrScale
                val scrTopH = DS_H * scrScale
                val scrLeft = safe.centerX - scrW * 0.5f
                val upper = LayoutRect(scrLeft, safe.top, scrLeft + scrW, safe.top + scrTopH)
                val lower = LayoutRect(
                    scrLeft,
                    upper.bottom + SCREEN_GAP_DP,
                    scrLeft + scrW,
                    upper.bottom + SCREEN_GAP_DP + scrTopH,
                )
                val ctrlTop = lower.bottom + screenGapBelow
                if (ctrlTop >= safe.bottom - MIN_TOUCH_DP) continue

                val ctrlZone = LayoutRect(safe.left, ctrlTop, safe.right, safe.bottom)
                for (totalScale in totalScales) {
                    val placed = tryLayoutPortraitControls(
                        zone = ctrlZone,
                        safe = safe,
                        totalScale = totalScale,
                        isTablet = isTablet,
                        preset = preset,
                        compactMode = compact,
                    )
                    if (placed != null) {
                        val candidate = if (leftHanded) mirrorControlsHorizontally(placed, safe) else placed
                        if (isSetValid(safe, listOf(upper, lower), candidate.values, isOverlay = false)) {
                            return InternalLayout(
                                upperScreen = upper,
                                lowerScreen = lower,
                                controls = placed,
                                isOverlayMode = false,
                                isCompactMode = compact,
                                isSideBySide = false,
                                appliedScale = (totalScale / userScale).coerceIn(MIN_SCALE_FACTOR, 1.0f),
                            )
                        }
                    }
                }
            }
        }

        return fallbackOverlayLayout(
            safe = safe,
            userScale = userScale,
            isTablet = isTablet,
            preset = preset,
            sideBySide = false,
        )
    }

    private fun tryLayoutPortraitControls(
        zone: LayoutRect,
        safe: LayoutRect,
        totalScale: Float,
        isTablet: Boolean,
        preset: LayoutPreset,
        compactMode: Boolean,
    ): Map<ControlId, ControlSpec>? {
        val m = computeControlMetrics(safe.width, totalScale, isTablet)
        val map = LinkedHashMap<ControlId, ControlSpec>(12)

        // Fila superior de la zona de controles: L a la izquierda, R a la derecha, 3 íconos en el centro
        val topRowCenterY = zone.top + max(m.lrTouchH, m.iconTouchSize) * 0.5f
        val lTouch = LayoutRect(zone.left, topRowCenterY - m.lrTouchH * 0.5f, zone.left + m.lrTouchW, topRowCenterY + m.lrTouchH * 0.5f)
        val lVis = LayoutRect.centered(lTouch.centerX, lTouch.centerY, m.lrVisW, m.lrVisH)
        val rTouch = LayoutRect(zone.right - m.lrTouchW, topRowCenterY - m.lrTouchH * 0.5f, zone.right, topRowCenterY + m.lrTouchH * 0.5f)
        val rVis = LayoutRect.centered(rTouch.centerX, rTouch.centerY, m.lrVisW, m.lrVisH)

        if (lTouch.signedGapTo(rTouch) < MIN_GROUP_GAP_DP) return null
        map[ControlId.BTN_L] = ControlSpec(ControlId.BTN_L, ControlShape.PILL, lVis, lTouch)
        map[ControlId.BTN_R] = ControlSpec(ControlId.BTN_R, ControlShape.PILL, rVis, rTouch)

        var topRowBottom = max(lTouch.bottom, rTouch.bottom)

        run {
            val iconIds = listOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD, ControlId.BTN_SWAP_SCREENS)
            val totalIconsW = iconIds.size * m.iconTouchSize + (iconIds.size - 1) * MIN_ACTION_GAP_DP
            val availBetweenLr = (rTouch.left - MIN_GROUP_GAP_DP) - (lTouch.right + MIN_GROUP_GAP_DP)
            if (totalIconsW > availBetweenLr) return null

            var curX = zone.centerX - totalIconsW * 0.5f
            for (id in iconIds) {
                val tRect = LayoutRect(
                    curX,
                    topRowCenterY - m.iconTouchSize * 0.5f,
                    curX + m.iconTouchSize,
                    topRowCenterY + m.iconTouchSize * 0.5f,
                )
                val vRect = LayoutRect.centered(tRect.centerX, tRect.centerY, m.iconVisSize, m.iconVisSize)
                map[id] = ControlSpec(id, ControlShape.ICON, vRect, tRect)
                topRowBottom = max(topRowBottom, tRect.bottom)
                curX += m.iconTouchSize + MIN_ACTION_GAP_DP
            }
        }

        val edgeInset = when (preset) {
            LayoutPreset.STANDARD -> 0f
            LayoutPreset.COMPACT -> min(12f, max(0f, (zone.width - m.dpadSide - m.diamondSpan - MIN_GROUP_GAP_DP) * 0.10f))
            LayoutPreset.SPACED -> 0f
        }

        // ¿Caben SELECT y START centrados entre Cruceta y ABXY en una misma fila?
        val centerSysW = m.sysTouchW * 2f + MIN_GROUP_GAP_DP
        val centerGapAvailable = zone.width - (m.dpadSide + m.diamondSpan + edgeInset * 2f + MIN_GROUP_GAP_DP * 2f)
        val canPlaceSysPairInMiddle = !compactMode && centerGapAvailable >= centerSysW
        val canStackSysPairInMiddle = !compactMode &&
            centerGapAvailable >= m.sysTouchW &&
            zone.height >= topRowBottom - zone.top + max(
                max(m.dpadSide, m.diamondSpan),
                m.sysTouchH * 2f + MIN_CONTROL_GAP_DP,
            ) + MIN_GROUP_GAP_DP
        val placeSysInMiddle = canPlaceSysPairInMiddle || canStackSysPairInMiddle

        val mainAreaTop = topRowBottom + MIN_CONTROL_GAP_DP
        val bottomRowHeight = if (placeSysInMiddle) 0f else (m.sysTouchH + MIN_CONTROL_GAP_DP)
        val mainAreaBottom = zone.bottom - bottomRowHeight
        val mainAreaH = mainAreaBottom - mainAreaTop
        val neededMainH = max(m.dpadSide, m.diamondSpan)
        if (mainAreaH < neededMainH) return null

        val padCenterY = mainAreaTop + mainAreaH * 0.52f
        val clampedPadY = padCenterY.coerceIn(
            mainAreaTop + neededMainH * 0.5f,
            mainAreaBottom - neededMainH * 0.5f,
        )

        val dpadCenterX = zone.left + edgeInset + m.dpadSide * 0.5f
        val dpadRect = LayoutRect.centered(dpadCenterX, clampedPadY, m.dpadSide, m.dpadSide)
        map[ControlId.DPAD] = ControlSpec(ControlId.DPAD, ControlShape.DPAD, dpadRect, dpadRect)

        val diamondCenterX = zone.right - edgeInset - m.diamondHalfSpan
        if (dpadRect.right + MIN_GROUP_GAP_DP > diamondCenterX - m.diamondHalfSpan) return null
        addDiamondControls(map, diamondCenterX, clampedPadY, m)

        val sysCenterY = if (placeSysInMiddle) clampedPadY else (zone.bottom - m.sysTouchH * 0.5f)
        val selectTouch = if (canStackSysPairInMiddle && !canPlaceSysPairInMiddle) {
            LayoutRect.centered(
                (dpadRect.right + diamondCenterX - m.diamondHalfSpan) * 0.5f,
                sysCenterY - (m.sysTouchH + MIN_CONTROL_GAP_DP) * 0.5f,
                m.sysTouchW,
                m.sysTouchH,
            )
        } else {
            LayoutRect(
                zone.centerX - MIN_GROUP_GAP_DP * 0.5f - m.sysTouchW,
                sysCenterY - m.sysTouchH * 0.5f,
                zone.centerX - MIN_GROUP_GAP_DP * 0.5f,
                sysCenterY + m.sysTouchH * 0.5f,
            )
        }
        val selectVis = LayoutRect.centered(selectTouch.centerX, selectTouch.centerY, m.sysVisW, m.sysVisH)
        val startTouch = if (canStackSysPairInMiddle && !canPlaceSysPairInMiddle) {
            LayoutRect.centered(
                selectTouch.centerX,
                sysCenterY + (m.sysTouchH + MIN_CONTROL_GAP_DP) * 0.5f,
                m.sysTouchW,
                m.sysTouchH,
            )
        } else {
            LayoutRect(
                zone.centerX + MIN_GROUP_GAP_DP * 0.5f,
                sysCenterY - m.sysTouchH * 0.5f,
                zone.centerX + MIN_GROUP_GAP_DP * 0.5f + m.sysTouchW,
                sysCenterY + m.sysTouchH * 0.5f,
            )
        }
        val startVis = LayoutRect.centered(startTouch.centerX, startTouch.centerY, m.sysVisW, m.sysVisH)

        map[ControlId.BTN_SELECT] = ControlSpec(ControlId.BTN_SELECT, ControlShape.PILL, selectVis, selectTouch)
        map[ControlId.BTN_START] = ControlSpec(ControlId.BTN_START, ControlShape.PILL, startVis, startTouch)

        return map
    }

    private fun computeLandscape(
        safe: LayoutRect,
        userScale: Float,
        isTablet: Boolean,
        preset: LayoutPreset,
        leftHanded: Boolean,
    ): InternalLayout {
        for (totalScale in buildScaleCandidates(userScale, isTablet)) {
            val m = computeControlMetrics(safe.width * 0.45f, totalScale, isTablet)
            val actionRowHeight = max(m.lrTouchH, m.iconTouchSize)
            val actionRowBottom = safe.top + actionRowHeight
            val menuTop = safe.bottom - m.sysTouchH
            val screenTop = actionRowBottom + MIN_GROUP_GAP_DP
            val screenBottom = menuTop - MIN_GROUP_GAP_DP
            val screenArea = LayoutRect(safe.left, screenTop, safe.right, screenBottom)
            val controlTop = actionRowBottom + MIN_CONTROL_GAP_DP
            val controlBottom = menuTop - MIN_CONTROL_GAP_DP
            if (screenArea.height <= 0f || controlBottom <= controlTop) continue

            val wingWidth = max(m.dpadSide, m.diamondSpan) + MIN_GROUP_GAP_DP
            val screenLeft = safe.left + wingWidth + MIN_GROUP_GAP_DP
            val screenRight = safe.right - wingWidth - MIN_GROUP_GAP_DP
            val screenWidthAvailable = screenRight - screenLeft
            if (screenWidthAvailable <= 0f) continue

            val screenScale = min(
                (screenWidthAvailable - SCREEN_GAP_DP) / (DS_W * 2f),
                screenArea.height / DS_H,
            )
            if (screenScale <= 0f) continue

            val screenWidth = DS_W * screenScale
            val screenHeight = DS_H * screenScale
            val startX = (screenLeft + screenRight - screenWidth * 2f) * 0.5f
            val startY = screenArea.centerY - screenHeight * 0.5f
            val leftScreen = LayoutRect(startX, startY, startX + screenWidth, startY + screenHeight)
            val rightScreen = LayoutRect(
                leftScreen.right + SCREEN_GAP_DP,
                startY,
                leftScreen.right + SCREEN_GAP_DP + screenWidth,
                startY + screenHeight,
            )

            val map = LinkedHashMap<ControlId, ControlSpec>(12)
            val actionCenterY = safe.top + actionRowHeight * 0.5f
            val lTouch = LayoutRect(
                safe.left,
                actionCenterY - m.lrTouchH * 0.5f,
                safe.left + m.lrTouchW,
                actionCenterY + m.lrTouchH * 0.5f,
            )
            val rTouch = LayoutRect(
                safe.right - m.lrTouchW,
                actionCenterY - m.lrTouchH * 0.5f,
                safe.right,
                actionCenterY + m.lrTouchH * 0.5f,
            )
            map[ControlId.BTN_L] = ControlSpec(
                ControlId.BTN_L,
                ControlShape.PILL,
                LayoutRect.centered(lTouch.centerX, lTouch.centerY, m.lrVisW, m.lrVisH),
                lTouch,
            )
            map[ControlId.BTN_R] = ControlSpec(
                ControlId.BTN_R,
                ControlShape.PILL,
                LayoutRect.centered(rTouch.centerX, rTouch.centerY, m.lrVisW, m.lrVisH),
                rTouch,
            )

            val actionIds = listOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD, ControlId.BTN_SWAP_SCREENS)
            val actionsWidth = actionIds.size * m.iconTouchSize + (actionIds.size - 1) * MIN_ACTION_GAP_DP
            val actionStartX = safe.centerX - actionsWidth * 0.5f
            if (
                actionStartX - lTouch.right < MIN_GROUP_GAP_DP ||
                rTouch.left - (actionStartX + actionsWidth) < MIN_GROUP_GAP_DP
            ) {
                continue
            }
            actionIds.forEachIndexed { index, id ->
                val left = actionStartX + index * (m.iconTouchSize + MIN_ACTION_GAP_DP)
                val touchRect = LayoutRect(
                    left,
                    actionCenterY - m.iconTouchSize * 0.5f,
                    left + m.iconTouchSize,
                    actionCenterY + m.iconTouchSize * 0.5f,
                )
                map[id] = ControlSpec(
                    id,
                    ControlShape.ICON,
                    LayoutRect.centered(touchRect.centerX, touchRect.centerY, m.iconVisSize, m.iconVisSize),
                    touchRect,
                )
            }

            val controlHalfHeight = max(m.dpadSide * 0.5f, m.diamondHalfSpan)
            val minControlCenterY =
                safe.top + actionRowHeight + MIN_CONTROL_GAP_DP + controlHalfHeight
            val maxControlCenterY = safe.bottom - controlHalfHeight
            if (minControlCenterY > maxControlCenterY) continue
            val controlCenterY = ((controlTop + controlBottom) * 0.5f)
                .coerceAtLeast(minControlCenterY)
                .coerceAtMost(maxControlCenterY)
            val dpad = LayoutRect.centered(
                safe.left + wingWidth * 0.5f,
                controlCenterY,
                m.dpadSide,
                m.dpadSide,
            )
            map[ControlId.DPAD] = ControlSpec(ControlId.DPAD, ControlShape.DPAD, dpad, dpad)
            val diamondCenterX = safe.right - wingWidth * 0.5f
            addDiamondControls(map, diamondCenterX, controlCenterY, m)

            val menuCenterY = menuTop + m.sysTouchH * 0.5f
            val menuCenterX = (dpad.right + diamondCenterX - m.diamondHalfSpan) * 0.5f
            val selectTouch = LayoutRect(
                menuCenterX - MIN_GROUP_GAP_DP * 0.5f - m.sysTouchW,
                menuCenterY - m.sysTouchH * 0.5f,
                menuCenterX - MIN_GROUP_GAP_DP * 0.5f,
                menuCenterY + m.sysTouchH * 0.5f,
            )
            val startTouch = LayoutRect(
                menuCenterX + MIN_GROUP_GAP_DP * 0.5f,
                menuCenterY - m.sysTouchH * 0.5f,
                menuCenterX + MIN_GROUP_GAP_DP * 0.5f + m.sysTouchW,
                menuCenterY + m.sysTouchH * 0.5f,
            )
            map[ControlId.BTN_SELECT] = ControlSpec(
                ControlId.BTN_SELECT,
                ControlShape.PILL,
                LayoutRect.centered(selectTouch.centerX, selectTouch.centerY, m.sysVisW, m.sysVisH),
                selectTouch,
            )
            map[ControlId.BTN_START] = ControlSpec(
                ControlId.BTN_START,
                ControlShape.PILL,
                LayoutRect.centered(startTouch.centerX, startTouch.centerY, m.sysVisW, m.sysVisH),
                startTouch,
            )

            val candidate = if (leftHanded) mirrorControlsHorizontally(map, safe) else map
            if (isSetValid(safe, listOf(leftScreen, rightScreen), candidate.values, isOverlay = false)) {
                return InternalLayout(
                    upperScreen = leftScreen,
                    lowerScreen = rightScreen,
                    controls = map,
                    isOverlayMode = false,
                    isCompactMode = false,
                    isSideBySide = true,
                    appliedScale = (totalScale / userScale).coerceIn(MIN_SCALE_FACTOR, 1.0f),
                )
            }
        }

        return fallbackOverlayLayout(
            safe = safe,
            userScale = userScale,
            isTablet = isTablet,
            preset = preset,
            sideBySide = true,
        )
    }

    /**
     * Red de seguridad para ventanas extremas (split-screen, pop-up view, plegables compactos):
     * garantiza pantallas y controles dentro del área segura sin lanzar excepciones.
     */
    private fun fallbackOverlayLayout(
        safe: LayoutRect,
        userScale: Float,
        isTablet: Boolean,
        preset: LayoutPreset,
        sideBySide: Boolean,
    ): InternalLayout {
        val (upper, lower) = if (sideBySide) {
            val scale = min(
                ((safe.width - SCREEN_GAP_DP).coerceAtLeast(2f)) / (DS_W * 2f),
                safe.height / DS_H,
            ).coerceAtLeast(0.05f)
            val w = DS_W * scale
            val h = DS_H * scale
            val startX = safe.centerX - (w * 2f + SCREEN_GAP_DP) * 0.5f
            val startY = safe.centerY - h * 0.5f
            val left = LayoutRect(startX, startY, startX + w, startY + h)
            val right = LayoutRect(left.right + SCREEN_GAP_DP, startY, left.right + SCREEN_GAP_DP + w, startY + h)
            left to right
        } else {
            val scale = min(
                safe.width / DS_W,
                ((safe.height - SCREEN_GAP_DP).coerceAtLeast(2f)) / DS_STACKED_H,
            ).coerceAtLeast(0.05f)
            val w = DS_W * scale
            val h = DS_H * scale
            val startX = safe.centerX - w * 0.5f
            val startY = safe.centerY - (h * 2f + SCREEN_GAP_DP) * 0.5f
            val top = LayoutRect(startX, startY, startX + w, startY + h)
            val bot = LayoutRect(startX, top.bottom + SCREEN_GAP_DP, startX + w, top.bottom + SCREEN_GAP_DP + h)
            top to bot
        }
        val overlayControls = layoutCornerOverlay(safe, userScale, isTablet, preset)
            .ifEmpty { emergencyMinimalControls(safe) }
            .mapValues { (_, spec) -> clampSpecToSafeArea(spec, safe) }
        return InternalLayout(
            upperScreen = upper,
            lowerScreen = lower,
            controls = overlayControls,
            isOverlayMode = true,
            isCompactMode = true,
            isSideBySide = sideBySide,
            appliedScale = MIN_SCALE_FACTOR,
        )
    }

    private fun emergencyMinimalControls(safe: LayoutRect): Map<ControlId, ControlSpec> {
        val m = computeControlMetrics(min(safe.width * 0.55f, 360f), MIN_SCALE_FACTOR, isTablet = false)
        val map = LinkedHashMap<ControlId, ControlSpec>(12)
        val topY = (safe.top + m.lrTouchH * 0.5f).coerceAtMost(safe.centerY)
        val botY = (safe.bottom - m.dpadSide * 0.5f).coerceAtLeast(safe.centerY)
        val lTouch = LayoutRect.centered(safe.left + m.lrTouchW * 0.5f, topY, m.lrTouchW, m.lrTouchH)
        val rTouch = LayoutRect.centered(safe.right - m.lrTouchW * 0.5f, topY, m.lrTouchW, m.lrTouchH)
        map[ControlId.BTN_L] = ControlSpec(ControlId.BTN_L, ControlShape.PILL, LayoutRect.centered(lTouch.centerX, lTouch.centerY, m.lrVisW, m.lrVisH), lTouch)
        map[ControlId.BTN_R] = ControlSpec(ControlId.BTN_R, ControlShape.PILL, LayoutRect.centered(rTouch.centerX, rTouch.centerY, m.lrVisW, m.lrVisH), rTouch)
        val iconIds = listOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD, ControlId.BTN_SWAP_SCREENS)
        iconIds.forEachIndexed { idx, id ->
            val fraction = (idx + 1f) / (iconIds.size + 1f)
            val cx = safe.left + safe.width * fraction
            val t = LayoutRect.centered(cx, topY, m.iconTouchSize, m.iconTouchSize)
            val v = LayoutRect.centered(cx, topY, m.iconVisSize, m.iconVisSize)
            map[id] = ControlSpec(id, ControlShape.ICON, v, t)
        }
        val dpad = LayoutRect.centered(safe.left + m.dpadSide * 0.5f, botY, m.dpadSide, m.dpadSide)
        map[ControlId.DPAD] = ControlSpec(ControlId.DPAD, ControlShape.DPAD, dpad, dpad)
        addDiamondControls(map, (safe.right - m.diamondHalfSpan).coerceAtLeast(safe.centerX), botY, m)
        val sel = LayoutRect.centered(safe.centerX - m.sysTouchW * 0.55f, safe.bottom - m.sysTouchH * 0.5f, m.sysTouchW, m.sysTouchH)
        val sta = LayoutRect.centered(safe.centerX + m.sysTouchW * 0.55f, safe.bottom - m.sysTouchH * 0.5f, m.sysTouchW, m.sysTouchH)
        map[ControlId.BTN_SELECT] = ControlSpec(ControlId.BTN_SELECT, ControlShape.PILL, LayoutRect.centered(sel.centerX, sel.centerY, m.sysVisW, m.sysVisH), sel)
        map[ControlId.BTN_START] = ControlSpec(ControlId.BTN_START, ControlShape.PILL, LayoutRect.centered(sta.centerX, sta.centerY, m.sysVisW, m.sysVisH), sta)
        return map
    }

    private fun tryLayoutLandscapeWings(
        leftWing: LayoutRect,
        rightWing: LayoutRect,
        safe: LayoutRect,
        totalScale: Float,
        isTablet: Boolean,
        compactMode: Boolean,
    ): Map<ControlId, ControlSpec>? {
        val m = computeControlMetrics(safe.width * 0.45f, totalScale, isTablet)
        val map = LinkedHashMap<ControlId, ControlSpec>(12)

        // Ala izquierda: L arriba-izquierda, Cruceta centrada verticalmente, SELECT abajo
        val lTouch = LayoutRect(leftWing.left, leftWing.top, leftWing.left + m.lrTouchW, leftWing.top + m.lrTouchH)
        val lVis = LayoutRect.centered(lTouch.centerX, lTouch.centerY, m.lrVisW, m.lrVisH)
        val rTouch = LayoutRect(rightWing.right - m.lrTouchW, rightWing.top, rightWing.right, rightWing.top + m.lrTouchH)
        val rVis = LayoutRect.centered(rTouch.centerX, rTouch.centerY, m.lrVisW, m.lrVisH)
        if (!lTouch.isInside(leftWing) || !rTouch.isInside(rightWing)) return null

        map[ControlId.BTN_L] = ControlSpec(ControlId.BTN_L, ControlShape.PILL, lVis, lTouch)
        map[ControlId.BTN_R] = ControlSpec(ControlId.BTN_R, ControlShape.PILL, rVis, rTouch)

        val selectTouch = LayoutRect(
            leftWing.centerX - m.sysTouchW * 0.5f,
            leftWing.bottom - m.sysTouchH,
            leftWing.centerX + m.sysTouchW * 0.5f,
            leftWing.bottom,
        )
        val selectVis = LayoutRect.centered(selectTouch.centerX, selectTouch.centerY, m.sysVisW, m.sysVisH)
        val startTouch = LayoutRect(
            rightWing.centerX - m.sysTouchW * 0.5f,
            rightWing.bottom - m.sysTouchH,
            rightWing.centerX + m.sysTouchW * 0.5f,
            rightWing.bottom,
        )
        val startVis = LayoutRect.centered(startTouch.centerX, startTouch.centerY, m.sysVisW, m.sysVisH)
        map[ControlId.BTN_SELECT] = ControlSpec(ControlId.BTN_SELECT, ControlShape.PILL, selectVis, selectTouch)
        map[ControlId.BTN_START] = ControlSpec(ControlId.BTN_START, ControlShape.PILL, startVis, startTouch)

        if (!compactMode) {
            // 2 íconos en ala izquierda (derecha de L) y 1 en ala derecha (izquierda de R), o todos repartidos arriba
            val iconsLeftX = lTouch.right + MIN_GROUP_GAP_DP
            val pauseTouch = LayoutRect(iconsLeftX, leftWing.top, iconsLeftX + m.iconTouchSize, leftWing.top + m.iconTouchSize)
            val ffLeftX = pauseTouch.right + MIN_CONTROL_GAP_DP
            val ffTouch = LayoutRect(ffLeftX, leftWing.top, ffLeftX + m.iconTouchSize, leftWing.top + m.iconTouchSize)
            val swapTouch = LayoutRect(
                rTouch.left - MIN_GROUP_GAP_DP - m.iconTouchSize,
                rightWing.top,
                rTouch.left - MIN_GROUP_GAP_DP,
                rightWing.top + m.iconTouchSize,
            )
            if (!pauseTouch.isInside(leftWing) || !ffTouch.isInside(leftWing) || !swapTouch.isInside(rightWing)) {
                return null
            }
            map[ControlId.BTN_FAST_FORWARD] = ControlSpec(
                ControlId.BTN_FAST_FORWARD,
                ControlShape.ICON,
                LayoutRect.centered(ffTouch.centerX, ffTouch.centerY, m.iconVisSize, m.iconVisSize),
                ffTouch,
            )
            map[ControlId.BTN_SWAP_SCREENS] = ControlSpec(
                ControlId.BTN_SWAP_SCREENS,
                ControlShape.ICON,
                LayoutRect.centered(swapTouch.centerX, swapTouch.centerY, m.iconVisSize, m.iconVisSize),
                swapTouch,
            )
        }

        val leftMainTop = max(lTouch.bottom, map[ControlId.BTN_PAUSE]?.touchRect?.bottom ?: lTouch.bottom) + MIN_GROUP_GAP_DP
        val leftMainBottom = selectTouch.top - MIN_GROUP_GAP_DP
        if (leftMainBottom - leftMainTop < m.dpadSide || leftWing.width < m.dpadSide) return null

        val dpadRect = LayoutRect.centered(leftWing.centerX, (leftMainTop + leftMainBottom) * 0.5f, m.dpadSide, m.dpadSide)
        map[ControlId.DPAD] = ControlSpec(ControlId.DPAD, ControlShape.DPAD, dpadRect, dpadRect)

        val rightMainTop = max(rTouch.bottom, map[ControlId.BTN_SWAP_SCREENS]?.touchRect?.bottom ?: rTouch.bottom) + MIN_GROUP_GAP_DP
        val rightMainBottom = startTouch.top - MIN_GROUP_GAP_DP
        if (rightMainBottom - rightMainTop < m.diamondSpan || rightWing.width < m.diamondSpan) return null

        addDiamondControls(map, rightWing.centerX, (rightMainTop + rightMainBottom) * 0.5f, m)
        return map
    }

    private fun layoutCornerOverlay(
        safe: LayoutRect,
        userScale: Float,
        isTablet: Boolean,
        preset: LayoutPreset = LayoutPreset.STANDARD,
    ): Map<ControlId, ControlSpec> {
        val refW = min(safe.width * 0.55f, 420f)
        val totalScales = buildScaleCandidates(userScale, isTablet)
        for (compact in booleanArrayOf(false, true)) {
            for (totalScale in totalScales) {
                val m = computeControlMetrics(refW, totalScale, isTablet)
                val map = LinkedHashMap<ControlId, ControlSpec>(12)

                val lTouch = LayoutRect(safe.left, safe.top, safe.left + m.lrTouchW, safe.top + m.lrTouchH)
                val rTouch = LayoutRect(safe.right - m.lrTouchW, safe.top, safe.right, safe.top + m.lrTouchH)
                map[ControlId.BTN_L] = ControlSpec(
                    ControlId.BTN_L,
                    ControlShape.PILL,
                    LayoutRect.centered(lTouch.centerX, lTouch.centerY, m.lrVisW, m.lrVisH),
                    lTouch,
                )
                map[ControlId.BTN_R] = ControlSpec(
                    ControlId.BTN_R,
                    ControlShape.PILL,
                    LayoutRect.centered(rTouch.centerX, rTouch.centerY, m.lrVisW, m.lrVisH),
                    rTouch,
                )

                if (!compact) {
                    val iconIds = listOf(ControlId.BTN_PAUSE, ControlId.BTN_FAST_FORWARD, ControlId.BTN_SWAP_SCREENS)
                    val totalIconsW = iconIds.size * m.iconTouchSize + (iconIds.size - 1) * MIN_CONTROL_GAP_DP
                    if (totalIconsW <= (rTouch.left - MIN_GROUP_GAP_DP) - (lTouch.right + MIN_GROUP_GAP_DP)) {
                        var curX = safe.centerX - totalIconsW * 0.5f
                        val cy = safe.top + m.iconTouchSize * 0.5f
                        for (id in iconIds) {
                            val t = LayoutRect(curX, safe.top, curX + m.iconTouchSize, safe.top + m.iconTouchSize)
                            map[id] = ControlSpec(
                                id,
                                ControlShape.ICON,
                                LayoutRect.centered(t.centerX, cy, m.iconVisSize, m.iconVisSize),
                                t,
                            )
                            curX += m.iconTouchSize + MIN_CONTROL_GAP_DP
                        }
                    } else {
                        continue
                    }
                }

                val inset = if (preset == LayoutPreset.COMPACT) 8f else 0f
                val dpadRect = LayoutRect(
                    safe.left + inset,
                    safe.bottom - m.dpadSide,
                    safe.left + inset + m.dpadSide,
                    safe.bottom,
                )
                map[ControlId.DPAD] = ControlSpec(ControlId.DPAD, ControlShape.DPAD, dpadRect, dpadRect)

                val diamondCx = safe.right - inset - m.diamondHalfSpan
                val diamondCy = safe.bottom - m.diamondHalfSpan
                addDiamondControls(map, diamondCx, diamondCy, m)

                val bottomGapAvail = (diamondCx - m.diamondHalfSpan - MIN_GROUP_GAP_DP) - (dpadRect.right + MIN_GROUP_GAP_DP)
                val sysPairW = m.sysTouchW * 2f + MIN_GROUP_GAP_DP
                if (bottomGapAvail >= sysPairW) {
                    val selT = LayoutRect(
                        safe.centerX - MIN_GROUP_GAP_DP * 0.5f - m.sysTouchW,
                        safe.bottom - m.sysTouchH,
                        safe.centerX - MIN_GROUP_GAP_DP * 0.5f,
                        safe.bottom,
                    )
                    val staT = LayoutRect(
                        safe.centerX + MIN_GROUP_GAP_DP * 0.5f,
                        safe.bottom - m.sysTouchH,
                        safe.centerX + MIN_GROUP_GAP_DP * 0.5f + m.sysTouchW,
                        safe.bottom,
                    )
                    map[ControlId.BTN_SELECT] = ControlSpec(
                        ControlId.BTN_SELECT,
                        ControlShape.PILL,
                        LayoutRect.centered(selT.centerX, selT.centerY, m.sysVisW, m.sysVisH),
                        selT,
                    )
                    map[ControlId.BTN_START] = ControlSpec(
                        ControlId.BTN_START,
                        ControlShape.PILL,
                        LayoutRect.centered(staT.centerX, staT.centerY, m.sysVisW, m.sysVisH),
                        staT,
                    )
                } else {
                    // Coloca SELECT sobre la cruceta y START sobre ABXY si abajo no hay espacio horizontal
                    val selT = LayoutRect(
                        dpadRect.left,
                        dpadRect.top - MIN_CONTROL_GAP_DP - m.sysTouchH,
                        dpadRect.left + m.sysTouchW,
                        dpadRect.top - MIN_CONTROL_GAP_DP,
                    )
                    val staT = LayoutRect(
                        safe.right - inset - m.sysTouchW,
                        (diamondCy - m.diamondHalfSpan) - MIN_CONTROL_GAP_DP - m.sysTouchH,
                        safe.right - inset,
                        (diamondCy - m.diamondHalfSpan) - MIN_CONTROL_GAP_DP,
                    )
                    map[ControlId.BTN_SELECT] = ControlSpec(
                        ControlId.BTN_SELECT,
                        ControlShape.PILL,
                        LayoutRect.centered(selT.centerX, selT.centerY, m.sysVisW, m.sysVisH),
                        selT,
                    )
                    map[ControlId.BTN_START] = ControlSpec(
                        ControlId.BTN_START,
                        ControlShape.PILL,
                        LayoutRect.centered(staT.centerX, staT.centerY, m.sysVisW, m.sysVisH),
                        staT,
                    )
                }

                if (isSetValid(safe, emptyList(), map.values, isOverlay = true)) {
                    return map
                }
            }
        }
        return emptyMap()
    }

    private fun buildScaleCandidates(userScale: Float, isTablet: Boolean): List<Float> {
        val start = if (isTablet) userScale.coerceIn(MIN_SCALE_FACTOR, TABLET_MAX_USER_SCALE) else userScale
        val raw = listOf(start, start * 0.95f, start * 0.90f, start * 0.84f, 1.0f, 0.95f, 0.90f, 0.84f, MIN_SCALE_FACTOR)
        return raw
            .map { it.coerceIn(MIN_SCALE_FACTOR, if (isTablet) TABLET_MAX_USER_SCALE else PHONE_MAX_USER_SCALE) }
            .distinct()
            .sortedDescending()
    }

    private data class ControlMetrics(
        val dpadSide: Float,
        val abxyVisR: Float,
        val abxyTouchR: Float,
        val abxyOffsetC: Float,
        val diamondHalfSpan: Float,
        val diamondSpan: Float,
        val lrVisW: Float,
        val lrVisH: Float,
        val lrTouchW: Float,
        val lrTouchH: Float,
        val sysVisW: Float,
        val sysVisH: Float,
        val sysTouchW: Float,
        val sysTouchH: Float,
        val iconVisSize: Float,
        val iconTouchSize: Float,
    )

    private fun computeControlMetrics(
        referenceWidthDp: Float,
        totalScale: Float,
        isTablet: Boolean,
    ): ControlMetrics {
        val clampedTotal = if (isTablet) {
            totalScale.coerceIn(MIN_SCALE_FACTOR, TABLET_MAX_USER_SCALE)
        } else {
            totalScale.coerceIn(MIN_SCALE_FACTOR, PHONE_MAX_USER_SCALE)
        }
        val dpadBase = (0.32f * referenceWidthDp).coerceIn(120f, 168f)
        val dpadSide = (dpadBase * clampedTotal).coerceIn(88f, if (isTablet) 168f * TABLET_MAX_USER_SCALE else 220f)

        val rBase = (0.075f * referenceWidthDp).coerceIn(26f, 34f)
        val abxyVisR = (rBase * clampedTotal).coerceIn(20f, if (isTablet) 34f * TABLET_MAX_USER_SCALE else 44f)
        val abxyTouchR = max(abxyVisR, MIN_TOUCH_DP * 0.5f)
        val minOffsetC = (2f * abxyTouchR + MIN_CONTROL_GAP_DP) / SQRT_2 + 0.5f
        val abxyOffsetC = max(abxyVisR * 1.65f, minOffsetC)
        val diamondHalfSpan = abxyOffsetC + abxyTouchR

        val lrBaseW = (0.22f * referenceWidthDp).coerceIn(48f, 112f)
        val lrVisW = (lrBaseW * clampedTotal).coerceIn(48f, if (isTablet) 112f * TABLET_MAX_USER_SCALE else 150f)
        val lrVisH = (44f * clampedTotal).coerceIn(34f, if (isTablet) 44f * TABLET_MAX_USER_SCALE else 56f)
        val lrTouchW = max(lrVisW, MIN_TOUCH_DP)
        val lrTouchH = max(lrVisH, MIN_TOUCH_DP)

        val sysVisW = (72f * clampedTotal).coerceIn(52f, if (isTablet) 72f * TABLET_MAX_USER_SCALE else 96f)
        val sysVisH = (32f * clampedTotal).coerceIn(24f, if (isTablet) 32f * TABLET_MAX_USER_SCALE else 42f)
        val sysTouchW = max(88f * min(1f, clampedTotal), max(sysVisW + 12f, MIN_TOUCH_DP))
        val sysTouchH = max(MIN_TOUCH_DP, sysVisH + 12f)

        val iconVisSize = (40f * min(clampedTotal, 1.15f)).coerceIn(30f, 46f)
        val iconTouchSize = max(MIN_ACTION_TOUCH_DP, iconVisSize + 8f)

        return ControlMetrics(
            dpadSide = dpadSide,
            abxyVisR = abxyVisR,
            abxyTouchR = abxyTouchR,
            abxyOffsetC = abxyOffsetC,
            diamondHalfSpan = diamondHalfSpan,
            diamondSpan = diamondHalfSpan * 2f,
            lrVisW = lrVisW,
            lrVisH = lrVisH,
            lrTouchW = lrTouchW,
            lrTouchH = lrTouchH,
            sysVisW = sysVisW,
            sysVisH = sysVisH,
            sysTouchW = sysTouchW,
            sysTouchH = sysTouchH,
            iconVisSize = iconVisSize,
            iconTouchSize = iconTouchSize,
        )
    }

    private fun addDiamondControls(
        map: MutableMap<ControlId, ControlSpec>,
        cx: Float,
        cy: Float,
        m: ControlMetrics,
    ) {
        val c = m.abxyOffsetC
        val vr = m.abxyVisR
        val tr = m.abxyTouchR
        val entries = listOf(
            Triple(ControlId.BTN_X, cx, cy - c),
            Triple(ControlId.BTN_B, cx, cy + c),
            Triple(ControlId.BTN_Y, cx - c, cy),
            Triple(ControlId.BTN_A, cx + c, cy),
        )
        for ((id, bx, by) in entries) {
            map[id] = ControlSpec(
                id = id,
                shape = ControlShape.CIRCLE,
                visualRect = LayoutRect.centered(bx, by, vr * 2f, vr * 2f),
                touchRect = LayoutRect.centered(bx, by, tr * 2f, tr * 2f),
                circleCenter = bx to by,
                circleVisualR = vr,
                circleTouchR = tr,
            )
        }
    }

    private fun mirrorControlsHorizontally(
        controls: Map<ControlId, ControlSpec>,
        safe: LayoutRect,
    ): Map<ControlId, ControlSpec> {
        fun mirrorRect(r: LayoutRect): LayoutRect = LayoutRect(
            left = safe.right - (r.right - safe.left),
            top = r.top,
            right = safe.right - (r.left - safe.left),
            bottom = r.bottom,
        )
        return controls.mapValues { (id, spec) ->
            if (id != ControlId.DPAD && ControlGroupId.forControl(id) != ControlGroupId.ACTION) {
                return@mapValues spec
            }
            val mirCenter = spec.circleCenter?.let { (cx, cy) ->
                (safe.right - (cx - safe.left)) to cy
            }
            spec.copy(
                visualRect = mirrorRect(spec.visualRect),
                touchRect = mirrorRect(spec.touchRect),
                circleCenter = mirCenter,
            )
        }
    }

    private fun applyCustomPlacements(
        defaults: Map<ControlId, ControlSpec>,
        customs: Map<ControlId, CustomControlPlacement>,
        safe: LayoutRect,
        density: Float,
        componentScales: Map<ControlId, Float>,
        buttonScale: Float,
    ): Map<ControlId, ControlSpec> {
        val result = defaults.toMutableMap()
        val globalScale = if (buttonScale.isFinite()) buttonScale.coerceIn(MIN_COMPONENT_SCALE, MAX_COMPONENT_SCALE) else 1f

        // Ocultar cada control explícitamente marcado como oculto sin hacer desaparecer hermanos por error.
        customs.forEach { (id, custom) ->
            if (custom.hidden) result.remove(id)
        }

        val minScale = MIN_COMPONENT_SCALE
        val maxScale = MAX_COMPONENT_SCALE
        for (group in ControlGroupId.entries) {
            if (group == ControlGroupId.MENU && group.members.all { customs[it] != null }) continue
            val presentMembers = group.members.filter { result.containsKey(it) }
            if (presentMembers.isEmpty()) continue
            val anchorId = group.placementKey.takeIf { customs[it]?.hidden == false && it in presentMembers }
                ?: presentMembers.firstOrNull { customs[it]?.hidden == false }
            val custom = anchorId?.let(customs::get)
            val baseControls = presentMembers.mapNotNull { id -> result[id]?.toPlacedControl(density)?.let { id to it } }
                .toMap()
            if (baseControls.isEmpty()) continue
            val hasLegacyIndividualSizes = presentMembers.any {
                it != group.placementKey && customs[it]?.hidden == false
            }
            val baseGroupScale = customs[group.placementKey]?.scale?.takeIf(Float::isFinite) ?: 1f
            val groupScales = presentMembers.associateWith { id ->
                val rawCustomScale = customs[id]?.scale?.takeIf(Float::isFinite)
                val defaultScale = if (hasLegacyIndividualSizes && id != group.placementKey) {
                    rawCustomScale ?: 1f
                } else {
                    rawCustomScale ?: baseGroupScale
                }
                val resolvedIndividual = componentScales[id]?.takeIf(Float::isFinite) ?: defaultScale
                resolvedIndividual.coerceIn(minScale, maxScale)
            }
            val hasIndividualScales = groupScales.values.distinct().size > 1
            if (custom == null && globalScale == 1f && presentMembers.none { it in componentScales }) continue
            val scale = if (hasIndividualScales) {
                ((if (hasLegacyIndividualSizes) 1f else baseGroupScale) * globalScale)
                    .coerceIn(minScale, maxScale)
            } else {
                (groupScales.values.first() * globalScale).coerceIn(minScale, maxScale)
            }
            val scaledComponentScales = if (hasIndividualScales) {
                groupScales.mapValues { (_, value) -> (value * globalScale).coerceIn(minScale, maxScale) }
            } else {
                emptyMap()
            }
            val baseBounds = controlGroupBounds(baseControls.values)
            val centerScale = if (hasLegacyIndividualSizes) 1f else custom?.scale?.takeIf(Float::isFinite) ?: 1f
            val centerX = custom?.let {
                val safeNx = if (it.normalizedCenterX.isFinite()) it.normalizedCenterX.coerceIn(0f, 1f) else 0.5f
                val targetX = safe.left + safeNx * safe.width
                val anchor = baseControls.getValue(checkNotNull(anchorId))
                targetX - (anchor.touchRectDp.centerX - baseBounds.centerX) * centerScale
            } ?: baseBounds.centerX
            val centerY = custom?.let {
                val safeNy = if (it.normalizedCenterY.isFinite()) it.normalizedCenterY.coerceIn(0f, 1f) else 0.5f
                val targetY = safe.top + safeNy * safe.height
                val anchor = baseControls.getValue(checkNotNull(anchorId))
                targetY - (anchor.touchRectDp.centerY - baseBounds.centerY) * centerScale
            } ?: baseBounds.centerY
            val safeAlpha = custom?.alpha?.takeIf(Float::isFinite)?.coerceIn(0.15f, 1f) ?: 1f
            val candidate = scaleControlGroup(
                baseControls,
                centerX,
                centerY,
                scale,
                density,
                scaledComponentScales,
            ).mapValues { (_, control) ->
                control.copy(alpha = safeAlpha)
            }
            val clamped = clampControlGroupToSafeArea(candidate, safe, 0.5f / density)
            clamped.forEach { (id, control) -> result[id] = control.toControlSpec() }
        }

        for (id in ControlId.values()) {
            val group = ControlGroupId.forControl(id)
            val independentlyPlacedMenuButton = group == ControlGroupId.MENU &&
                group.members.all { customs[it] != null }
            if (group != null && !independentlyPlacedMenuButton) continue
            val custom = customs[id]
            if (custom?.hidden == true) continue
            if (custom == null && globalScale == 1f && id !in componentScales) continue
            val base = result[id] ?: continue
            val rawScale = (componentScales[id] ?: custom?.scale ?: 1f).takeIf(Float::isFinite) ?: 1f
            val s = (rawScale * globalScale).coerceIn(minScale, maxScale)

            val cx = custom?.let {
                val safeNx = if (it.normalizedCenterX.isFinite()) it.normalizedCenterX.coerceIn(0f, 1f) else 0.5f
                safe.left + safeNx * safe.width
            } ?: base.touchRect.centerX
            val cy = custom?.let {
                val safeNy = if (it.normalizedCenterY.isFinite()) it.normalizedCenterY.coerceIn(0f, 1f) else 0.5f
                safe.top + safeNy * safe.height
            } ?: base.touchRect.centerY

            val newVisW = base.visualRect.width * s
            val newVisH = base.visualRect.height * s
            val newTouchW = max(MIN_TOUCH_DP, base.touchRect.width * s)
            val newTouchH = max(MIN_TOUCH_DP, base.touchRect.height * s)

            val halfTw = newTouchW * 0.5f
            val halfTh = newTouchH * 0.5f
            val minCx = safe.left + halfTw
            val maxCx = safe.right - halfTw
            val minCy = safe.top + halfTh
            val maxCy = safe.bottom - halfTh
            val clampedCx = if (minCx <= maxCx) cx.coerceIn(minCx, maxCx) else safe.centerX
            val clampedCy = if (minCy <= maxCy) cy.coerceIn(minCy, maxCy) else safe.centerY

            val safeAlpha = custom?.alpha?.takeIf(Float::isFinite)?.coerceIn(0.15f, 1f) ?: 1f
            val newVis = LayoutRect.centered(clampedCx, clampedCy, newVisW, newVisH)
            val newTouch = LayoutRect.centered(clampedCx, clampedCy, newTouchW, newTouchH)
            val candidate = if (base.shape == ControlShape.CIRCLE) {
                val vr = base.circleVisualR * s
                val tr = max(MIN_TOUCH_DP * 0.5f, base.circleTouchR * s)
                base.copy(
                    visualRect = LayoutRect.centered(clampedCx, clampedCy, vr * 2f, vr * 2f),
                    touchRect = LayoutRect.centered(clampedCx, clampedCy, tr * 2f, tr * 2f),
                    circleCenter = clampedCx to clampedCy,
                    circleVisualR = vr,
                    circleTouchR = tr,
                    alpha = safeAlpha,
                )
            } else {
                base.copy(
                    visualRect = newVis,
                    touchRect = newTouch,
                    alpha = safeAlpha,
                )
            }

            result[id] = clampSpecToSafeArea(candidate, safe)
        }
        return result
    }

    private fun ControlSpec.toPlacedControl(density: Float): PlacedControl = PlacedControl(
        id = id,
        shape = shape,
        visualRectDp = visualRect,
        touchRectDp = touchRect,
        visualRectPx = visualRect.toPx(density),
        touchRectPx = touchRect.toPx(density),
        circleCenterDp = circleCenter,
        circleVisualRadiusDp = circleVisualR,
        circleTouchRadiusDp = circleTouchR,
        alpha = alpha,
    )

    private fun isSetValid(
        safe: LayoutRect,
        screens: List<LayoutRect>,
        controls: Collection<ControlSpec>,
        isOverlay: Boolean,
    ): Boolean {
        val list = controls.toList()
        for (i in list.indices) {
            val a = list[i]
            if (!a.touchRect.isInside(safe) || !a.visualRect.isInside(safe)) return false
            val minTouch = if (a.shape == ControlShape.ICON) MIN_ACTION_TOUCH_DP else MIN_TOUCH_DP
            if (a.touchRect.width < minTouch - 0.05f || a.touchRect.height < minTouch - 0.05f) {
                return false
            }
            if (!isOverlay) {
                for (scr in screens) {
                    if (a.touchRect.signedGapTo(scr) < 0f) return false
                }
            }
            for (j in i + 1 until list.size) {
                val gap = gapBetween(a, list[j])
                if (gap < MIN_CONTROL_GAP_DP - 0.05f) return false
            }
        }
        return true
    }

    private fun validateAll(
        safe: LayoutRect,
        screens: List<LayoutRect>,
        controls: Collection<PlacedControl>,
        isOverlayMode: Boolean,
    ): Boolean {
        for (scr in screens) {
            if (!scr.isInside(safe) || scr.height <= 0f) return false
            val ratio = scr.width / scr.height
            if (!ratio.isFinite() || abs(ratio - (DS_W / DS_H)) > 0.02f) return false
        }
        val specs = controls.map {
            ControlSpec(
                id = it.id,
                shape = it.shape,
                visualRect = it.visualRectDp,
                touchRect = it.touchRectDp,
                circleCenter = it.circleCenterDp,
                circleVisualR = it.circleVisualRadiusDp,
                circleTouchR = it.circleTouchRadiusDp,
            )
        }
        return isSetValid(safe, screens, specs, isOverlay = isOverlayMode)
    }

    private fun gapBetween(a: ControlSpec, b: ControlSpec): Float {
        if (a.shape == ControlShape.CIRCLE && b.shape == ControlShape.CIRCLE) {
            val ca = a.circleCenter!!
            val cb = b.circleCenter!!
            return hypot(ca.first - cb.first, ca.second - cb.second) - a.circleTouchR - b.circleTouchR
        }
        if (a.shape == ControlShape.CIRCLE) {
            return circleToRectGap(a.circleCenter!!, a.circleTouchR, b.touchRect)
        }
        if (b.shape == ControlShape.CIRCLE) {
            return circleToRectGap(b.circleCenter!!, b.circleTouchR, a.touchRect)
        }
        return a.touchRect.signedGapTo(b.touchRect)
    }

    private fun circleToRectGap(center: Pair<Float, Float>, radius: Float, rect: LayoutRect): Float {
        val closestX = center.first.coerceIn(rect.left, rect.right)
        val closestY = center.second.coerceIn(rect.top, rect.bottom)
        val dist = hypot(center.first - closestX, center.second - closestY)
        return dist - radius
    }
}
