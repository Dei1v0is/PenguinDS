package com.penguinds.emu

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.CornerPathEffect
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.drawable.Drawable
import android.os.Build
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import androidx.core.content.ContextCompat
import com.penguinds.emu.ui.emulator.input.DpadInputHandler
import com.penguinds.emu.ui.emulator.layout.ControlGroupId
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.ControlShape
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutOutput
import com.penguinds.emu.ui.emulator.layout.LayoutRect
import com.penguinds.emu.ui.emulator.layout.PlacedControl
import com.penguinds.emu.ui.emulator.layout.TouchScreenCoordinates
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Vista overlay ligera de controles táctiles.
 * Usa [ControlsLayoutOutput] como única fuente de verdad para dibujo y detección multitouch por pointerId.
 * Cero asignaciones de memoria en [onDraw] y [handleTouchEvent].
 */
class ControlsView(context: Context) : View(context) {

    init {
        layoutDirection = View.LAYOUT_DIRECTION_LTR
        textDirection = View.TEXT_DIRECTION_LTR
    }

    interface Listener {
        fun onButtonsChanged(mask: Int)
        fun onTouchScreen(dsX: Float, dsY: Float, down: Boolean)
        fun onPauseRequested()
        fun onFastForwardToggled()
        fun onSwapScreensRequested()
    }

    var listener: Listener? = null

    private var layoutOutput: ControlsLayoutOutput? = null
    private var orderedControls: Array<PlacedControl> = emptyArray()
    private var abxyControls: Array<PlacedControl> = emptyArray()
    private var dpadControl: PlacedControl? = null

    private var touchOpacity: Float = 0.45f
    private var dpadDeadzoneRatio: Float = DpadInputHandler.DEADZONE_RATIO
    private var hapticEnabled: Boolean = true
    private var controlsHidden: Boolean = false
    private var fastForwardActive: Boolean = false
    private var editorMode = false
    private var editorSelectedControl: ControlId? = null
    private var editorSelectedIds: Set<ControlId> = emptySet()
    private var editorDraggedIds: Set<ControlId> = emptySet()
    private var editorDragActive = false
    private var editorDragOffsetX = 0f
    private var editorDragOffsetY = 0f
    private var editorFillColor = COLOR_BUTTON_FILL
    private var editorPressedFillColor = COLOR_BUTTON_FILL_PRESSED
    private var editorStrokeColor = Color.WHITE
    private var editorPressedStrokeColor = COLOR_ACCENT_SKY
    private var editorLabelColor = Color.WHITE
    private var editorSelectionColor = COLOR_ACCENT_SKY

    private var activeButtonMask: Int = 0
    private var activeQuickMask: Int = 0
    private var lastTouchDown: Boolean = false
    private var lastTouchX: Float = 0f
    private var lastTouchY: Float = 0f
    private var screenOriginX = 0f
    private var screenOriginY = 0f
    private var useLayoutScreenRectangles = false
    private val mappedTouchCoords = FloatArray(2)
    private var lastGeometryDensity = -1f
    private var gestureEdgeInsetLeftPx = 0
    private var gestureEdgeInsetRightPx = 0
    private val dirtyRect = Rect()

    // Pre-asignados para 0 alocaciones en onDraw
    private var visualRects: Array<RectF> = emptyArray()
    private var textBaselineOffsets: FloatArray = FloatArray(0)
    private var cachedTextSizes: FloatArray = FloatArray(0)
    private var cachedCornerRadii: FloatArray = FloatArray(0)
    private val dpadPath = Path()
    private val dpadUpArrow = Path()
    private val dpadDownArrow = Path()
    private val dpadLeftArrow = Path()
    private val dpadRightArrow = Path()

    private val pauseDrawable: Drawable? = ContextCompat.getDrawable(context, R.drawable.ic_pause)?.mutate()
    private val fastForwardDrawable: Drawable? = ContextCompat.getDrawable(context, R.drawable.ic_fast_forward)?.mutate()
    private val swapScreensDrawable: Drawable? = ContextCompat.getDrawable(context, R.drawable.ic_swap_screens)?.mutate()

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = COLOR_BUTTON_FILL
    }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = Color.WHITE
        strokeWidth = 2.5f * resources.displayMetrics.density
    }
    private val dpadFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = COLOR_BUTTON_FILL
    }
    private val dpadStrokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = Color.WHITE
        strokeWidth = 2.5f * resources.displayMetrics.density
    }
    private val indicatorPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = Color.WHITE
    }
    private val selectionPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = COLOR_ACCENT_SKY
        strokeWidth = 2f * resources.displayMetrics.density
        pathEffect = DashPathEffect(
            floatArrayOf(6f * resources.displayMetrics.density, 4f * resources.displayMetrics.density),
            0f,
        )
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }

    // Seguimiento multitouch por pointerId sin HashMap/boxing (máximo 16 dedos)
    private val maxPointers = 16
    private val ptrIds = IntArray(maxPointers) { MotionEvent.INVALID_POINTER_ID }
    private val ptrKinds = IntArray(maxPointers)
    private val ptrCtrlIndices = IntArray(maxPointers) { -1 }
    private val ptrMasks = IntArray(maxPointers)
    private val ptrDsTouch = BooleanArray(maxPointers) { false }
    private val ptrDsX = FloatArray(maxPointers)
    private val ptrDsY = FloatArray(maxPointers)

    fun setScreenLayoutOrigin(x: Float, y: Float) {
        screenOriginX = x
        screenOriginY = y
    }

    fun setLayoutScreenRectanglesEnabled(enabled: Boolean) {
        useLayoutScreenRectangles = enabled
    }

    fun setGestureEdgeInsets(leftPx: Int, rightPx: Int) {
        val safeL = leftPx.coerceAtLeast(0)
        val safeR = rightPx.coerceAtLeast(0)
        if (gestureEdgeInsetLeftPx != safeL || gestureEdgeInsetRightPx != safeR) {
            gestureEdgeInsetLeftPx = safeL
            gestureEdgeInsetRightPx = safeR
            updateSystemGestureExclusionRects()
        }
    }

    fun setDpadDeadzoneRatio(ratio: Float) {
        val clamped = if (ratio.isFinite()) {
            ratio.coerceIn(DpadInputHandler.MIN_DEADZONE_RATIO, DpadInputHandler.MAX_DEADZONE_RATIO)
        } else {
            DpadInputHandler.DEADZONE_RATIO
        }
        dpadDeadzoneRatio = clamped
    }

    fun applyLayout(output: ControlsLayoutOutput, releaseInputs: Boolean = true) {
        if (output == layoutOutput) return
        val previous = layoutOutput
        layoutOutput = output
        val list = output.controls.values.toList()
        orderedControls = list.toTypedArray()
        abxyControls = list.filter {
            it.id == ControlId.BTN_A || it.id == ControlId.BTN_B ||
                it.id == ControlId.BTN_X || it.id == ControlId.BTN_Y
        }.toTypedArray()
        dpadControl = output.controls[ControlId.DPAD]

        visualRects = Array(orderedControls.size) { i ->
            val r = orderedControls[i].visualRectPx
            RectF(r.left, r.top, r.right, r.bottom)
        }
        textBaselineOffsets = FloatArray(orderedControls.size)
        cachedTextSizes = FloatArray(orderedControls.size)
        cachedCornerRadii = FloatArray(orderedControls.size)

        rebuildPrecomputedGeometry(output.density)
        updateSystemGestureExclusionRects()
        val shouldRelease = releaseInputs && (
            previous == null ||
                previous.windowWidthPx != output.windowWidthPx ||
                previous.windowHeightPx != output.windowHeightPx ||
                previous.controls.keys != output.controls.keys
            )
        if (shouldRelease) {
            releaseAll()
        }
        invalidate()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        updateSystemGestureExclusionRects()
    }

    private fun updateSystemGestureExclusionRects() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || width <= 0 || height <= 0) return
        val output = layoutOutput ?: return
        val baseReachPx = 32f * output.density
        val leftReachPx = max(baseReachPx, gestureEdgeInsetLeftPx.toFloat())
        val rightReachPx = max(baseReachPx, gestureEdgeInsetRightPx.toFloat())
        val maxHeightPx = (200f * output.density).roundToInt()

        fun buildEdgeRects(leftSide: Boolean): List<Rect> {
            val candidates = output.controls.values
                .filter { control ->
                    if (leftSide) control.touchRectPx.left <= leftReachPx
                    else width - control.touchRectPx.right <= rightReachPx
                }
                .sortedBy { control ->
                    // Priorizar cruceta/ABXY primero, luego botones más pegados al borde
                    val priority = when (control.id) {
                        ControlId.DPAD,
                        ControlId.BTN_A, ControlId.BTN_B, ControlId.BTN_X, ControlId.BTN_Y -> 0
                        ControlId.BTN_L, ControlId.BTN_R -> 1
                        else -> 2
                    }
                    priority * 10000f + if (leftSide) control.touchRectPx.left else (width - control.touchRectPx.right)
                }
            val result = ArrayList<Rect>(candidates.size)
            var usedHeight = 0
            for (control in candidates) {
                if (usedHeight >= maxHeightPx) break
                val r = control.touchRectPx
                val top = r.top.roundToInt().coerceIn(0, height)
                var bottom = r.bottom.roundToInt().coerceIn(0, height)
                val remaining = maxHeightPx - usedHeight
                if (bottom - top > remaining) {
                    bottom = (top + remaining).coerceIn(top, height)
                }
                if (bottom <= top) continue
                val rect = if (leftSide) {
                    Rect(0, top, r.right.roundToInt().coerceIn(1, width), bottom)
                } else {
                    Rect(r.left.roundToInt().coerceIn(0, width - 1), top, width, bottom)
                }
                result.add(rect)
                usedHeight += (bottom - top)
            }
            return result
        }

        val exclusions = ArrayList<Rect>(8)
        exclusions.addAll(buildEdgeRects(leftSide = true))
        exclusions.addAll(buildEdgeRects(leftSide = false))
        systemGestureExclusionRects = exclusions
    }

    fun setControlsHidden(hidden: Boolean) {
        if (controlsHidden != hidden) {
            controlsHidden = hidden
            if (hidden) releaseAll()
            invalidate()
        }
    }

    fun setFastForwardActive(active: Boolean) {
        if (fastForwardActive != active) {
            fastForwardActive = active
            invalidateControl(ControlId.BTN_FAST_FORWARD)
        }
    }

    fun setEditorMode(enabled: Boolean) {
        if (editorMode == enabled) return
        editorMode = enabled
        val iconTint = if (enabled) editorLabelColor else Color.WHITE
        pauseDrawable?.setTint(iconTint)
        fastForwardDrawable?.setTint(iconTint)
        swapScreensDrawable?.setTint(iconTint)
        textPaint.color = iconTint
        indicatorPaint.color = iconTint
        if (!enabled) {
            setEditorSelectedControl(null)
            setEditorDragControl(null)
        }
        invalidate()
    }

    fun setEditorSelectedControl(id: ControlId?) {
        if (editorSelectedControl == id) return
        editorSelectedControl = id
        editorSelectedIds = id?.let {
            if (ControlGroupId.forControl(it) == ControlGroupId.ACTION) ControlGroupId.ACTION.members.toSet()
            else setOf(it)
        } ?: emptySet()
        invalidate()
    }

    fun setEditorDragControl(id: ControlId?) {
        val nextIds = id?.let {
            if (ControlGroupId.forControl(it) == ControlGroupId.ACTION) ControlGroupId.ACTION.members.toSet()
            else setOf(it)
        } ?: emptySet()
        if (editorDraggedIds == nextIds && !editorDragActive && editorDragOffsetX == 0f && editorDragOffsetY == 0f) {
            return
        }
        editorDraggedIds = nextIds
        editorDragActive = false
        editorDragOffsetX = 0f
        editorDragOffsetY = 0f
        invalidate()
    }

    fun setEditorDragActive(active: Boolean) {
        if (editorDragActive == active) return
        editorDragActive = active
        postInvalidateOnAnimation()
    }

    fun updateEditorDragOffset(dx: Float, dy: Float) {
        if (!editorMode || !dx.isFinite() || !dy.isFinite()) return
        if (editorDragOffsetX == dx && editorDragOffsetY == dy) return
        editorDragOffsetX = dx
        editorDragOffsetY = dy
        postInvalidateOnAnimation()
    }

    fun setEditorPalette(
        fillColor: Int,
        pressedFillColor: Int,
        strokeColor: Int,
        pressedStrokeColor: Int,
        labelColor: Int,
        selectionColor: Int,
    ) {
        editorFillColor = fillColor
        editorPressedFillColor = pressedFillColor
        editorStrokeColor = strokeColor
        editorPressedStrokeColor = pressedStrokeColor
        editorLabelColor = labelColor
        editorSelectionColor = selectionColor
        textPaint.color = labelColor
        indicatorPaint.color = labelColor
        selectionPaint.color = selectionColor
        pauseDrawable?.setTint(labelColor)
        fastForwardDrawable?.setTint(labelColor)
        swapScreensDrawable?.setTint(labelColor)
        invalidate()
    }

    fun setHapticEnabled(enabled: Boolean) {
        hapticEnabled = enabled
    }

    fun setOpacity(opacity: Float) {
        val clamped = if (opacity.isFinite()) opacity.coerceIn(0.15f, 1.0f) else 0.45f
        if (touchOpacity != clamped) {
            touchOpacity = clamped
            invalidate()
        }
    }

    fun setPressed(mask: Int) {
        if (mask != activeButtonMask) {
            val changed = activeButtonMask xor mask
            activeButtonMask = mask
            invalidateChangedControls(changed)
        }
    }

    fun releaseAll() {
        for (i in 0 until maxPointers) {
            ptrIds[i] = MotionEvent.INVALID_POINTER_ID
            ptrKinds[i] = KIND_NONE
            ptrCtrlIndices[i] = -1
            ptrMasks[i] = 0
            ptrDsTouch[i] = false
        }
        val prevQuick = activeQuickMask
        activeQuickMask = 0
        if (prevQuick != 0) {
            for (c in orderedControls) {
                if ((prevQuick and (1 shl c.id.ordinal)) != 0) {
                    invalidateControl(c.id)
                }
            }
        }
        if (activeButtonMask != 0) {
            val changed = activeButtonMask
            activeButtonMask = 0
            listener?.onButtonsChanged(0)
            invalidateChangedControls(changed)
        }
        if (lastTouchDown) {
            lastTouchDown = false
            lastTouchX = 0f
            lastTouchY = 0f
            listener?.onTouchScreen(0f, 0f, false)
        }
    }

    override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
        super.onWindowFocusChanged(hasWindowFocus)
        if (!hasWindowFocus) {
            releaseAll()
        }
    }

    override fun onDetachedFromWindow() {
        releaseAll()
        super.onDetachedFromWindow()
    }

    fun handleTouchEvent(ev: MotionEvent): Boolean {
        if (layoutOutput == null) return false
        val action = ev.actionMasked
        if (action == MotionEvent.ACTION_CANCEL) {
            releaseAll()
            return true
        }
        val idx = ev.actionIndex
        if (idx < 0 || idx >= ev.pointerCount) return true
        val pointerId = ev.getPointerId(idx)
        val x = ev.getX(idx)
        val y = ev.getY(idx)

        when (action) {
            MotionEvent.ACTION_DOWN -> {
                // Limpieza defensiva si algún OEM omitió un ACTION_UP previo.
                if (ev.pointerCount == 1) {
                    clearOrphanedPointers()
                }
                assignPointer(pointerId, x, y)
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                assignPointer(pointerId, x, y)
            }

            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until ev.pointerCount) {
                    val pid = ev.getPointerId(i)
                    val slot = findPointerSlot(pid)
                    if (slot >= 0) {
                        updatePointerMove(slot, ev.getX(i), ev.getY(i))
                    }
                }
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                val isCanceled = action == MotionEvent.ACTION_POINTER_UP &&
                    (ev.flags and MotionEvent.FLAG_CANCELED) != 0
                val slot = findPointerSlot(pointerId)
                if (slot >= 0) {
                    releasePointerSlot(slot, x, y, canceled = isCanceled)
                }
            }
        }

        dispatchAggregatedState()
        return true
    }

    private fun clearOrphanedPointers() {
        for (i in 0 until maxPointers) {
            ptrIds[i] = MotionEvent.INVALID_POINTER_ID
            ptrKinds[i] = KIND_NONE
            ptrCtrlIndices[i] = -1
            ptrMasks[i] = 0
            ptrDsTouch[i] = false
        }
        activeQuickMask = 0
    }

    private fun assignPointer(pid: Int, x: Float, y: Float) {
        val slot = allocatePointerSlot(pid) ?: return
        ptrIds[slot] = pid
        ptrMasks[slot] = 0
        ptrDsTouch[slot] = false
        ptrCtrlIndices[slot] = -1

        if (!controlsHidden) {
            // 1) Cruceta
            val dpad = dpadControl
            if (dpad != null && dpad.touchRectPx.contains(x, y)) {
                ptrKinds[slot] = KIND_DPAD
                ptrMasks[slot] = DpadInputHandler.computeDirectionMask(x, y, dpad.touchRectPx, dpadDeadzoneRatio)
                return
            }

            // 2) Grupo rombo ABXY (permite deslizar entre botones adyacentes)
            var hitAbxy = false
            var abxyMask = 0
            for (c in abxyControls) {
                if (hitsControl(c, x, y)) {
                    hitAbxy = true
                    abxyMask = abxyMask or dsButtonMaskFor(c.id)
                }
            }
            if (hitAbxy) {
                ptrKinds[slot] = KIND_ABXY
                ptrMasks[slot] = abxyMask
                return
            }

            // 3) Resto de botones físicos o íconos rápidos (orden inverso: el dibujado encima recibe el toque)
            for (i in orderedControls.lastIndex downTo 0) {
                val c = orderedControls[i]
                if (c.id == ControlId.DPAD || c.shape == ControlShape.CIRCLE) continue
                if (hitsControl(c, x, y)) {
                    if (c.shape == ControlShape.ICON) {
                        ptrKinds[slot] = KIND_QUICK_ACTION
                        ptrCtrlIndices[slot] = i
                        ptrMasks[slot] = 1 shl c.id.ordinal
                        recomputeQuickMask()
                        invalidateControl(c.id)
                    } else {
                        ptrKinds[slot] = KIND_DS_BUTTON
                        ptrCtrlIndices[slot] = i
                        ptrMasks[slot] = dsButtonMaskFor(c.id)
                    }
                    return
                }
            }
        }

        // 4) Pantalla táctil inferior (nunca llega si el dedo empezó sobre un control)
        if (mapTouchCoords(x, y, clamp = false)) {
            ptrKinds[slot] = KIND_TOUCHSCREEN
            ptrDsTouch[slot] = true
            ptrDsX[slot] = mappedTouchCoords[0]
            ptrDsY[slot] = mappedTouchCoords[1]
            return
        }

        ptrKinds[slot] = KIND_NONE
    }

    private fun updatePointerMove(slot: Int, x: Float, y: Float) {
        when (ptrKinds[slot]) {
            KIND_DPAD -> {
                val dpad = dpadControl ?: return
                ptrMasks[slot] = DpadInputHandler.computeDirectionMask(x, y, dpad.touchRectPx, dpadDeadzoneRatio)
            }

            KIND_ABXY -> {
                var mask = 0
                for (c in abxyControls) {
                    if (hitsControl(c, x, y)) {
                        mask = mask or dsButtonMaskFor(c.id)
                    }
                }
                ptrMasks[slot] = mask
            }

            KIND_QUICK_ACTION -> {
                val idx = ptrCtrlIndices[slot]
                if (idx in orderedControls.indices) {
                    val c = orderedControls[idx]
                    val bit = 1 shl c.id.ordinal
                    val hit = hitsControl(c, x, y)
                    val prev = ptrMasks[slot]
                    val next = if (hit) bit else 0
                    if (prev != next) {
                        ptrMasks[slot] = next
                        recomputeQuickMask()
                        invalidateControl(c.id)
                    }
                }
            }

            KIND_TOUCHSCREEN -> {
                ptrDsTouch[slot] = mapTouchCoords(x, y, clamp = true)
                if (ptrDsTouch[slot]) {
                    ptrDsX[slot] = mappedTouchCoords[0]
                    ptrDsY[slot] = mappedTouchCoords[1]
                }
            }
        }
    }

    private fun releasePointerSlot(slot: Int, x: Float, y: Float, canceled: Boolean) {
        val releasedKind = ptrKinds[slot]
        val releasedCtrlIdx = ptrCtrlIndices[slot]
        ptrIds[slot] = MotionEvent.INVALID_POINTER_ID
        ptrKinds[slot] = KIND_NONE
        ptrCtrlIndices[slot] = -1
        ptrMasks[slot] = 0
        ptrDsTouch[slot] = false

        if (releasedKind == KIND_QUICK_ACTION) {
            recomputeQuickMask()
            if (releasedCtrlIdx in orderedControls.indices) {
                val c = orderedControls[releasedCtrlIdx]
                invalidateControl(c.id)
                if (!canceled && hitsControl(c, x, y)) {
                    if (hapticEnabled) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    when (c.id) {
                        ControlId.BTN_PAUSE -> listener?.onPauseRequested()
                        ControlId.BTN_FAST_FORWARD -> listener?.onFastForwardToggled()
                        ControlId.BTN_SWAP_SCREENS -> listener?.onSwapScreensRequested()
                        else -> Unit
                    }
                }
            }
        }
    }

    private fun recomputeQuickMask() {
        var mask = 0
        for (i in 0 until maxPointers) {
            if (ptrIds[i] == MotionEvent.INVALID_POINTER_ID || ptrKinds[i] != KIND_QUICK_ACTION) continue
            mask = mask or ptrMasks[i]
        }
        activeQuickMask = mask
    }

    private fun dispatchAggregatedState() {
        var newMask = 0
        var touchDown = false
        var touchX = 0f
        var touchY = 0f

        for (i in 0 until maxPointers) {
            if (ptrIds[i] == MotionEvent.INVALID_POINTER_ID) continue
            if (ptrKinds[i] != KIND_QUICK_ACTION) {
                newMask = newMask or ptrMasks[i]
            }
            if (ptrDsTouch[i]) {
                touchDown = true
                touchX = ptrDsX[i]
                touchY = ptrDsY[i]
            }
        }

        if (newMask != activeButtonMask) {
            val changed = activeButtonMask xor newMask
            val newlyPressed = newMask and activeButtonMask.inv()
            activeButtonMask = newMask
            listener?.onButtonsChanged(newMask)
            invalidateChangedControls(changed)
            if (hapticEnabled && newlyPressed != 0) {
                performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
            }
        }

        if (touchDown != lastTouchDown || (touchDown && (touchX != lastTouchX || touchY != lastTouchY))) {
            lastTouchDown = touchDown
            lastTouchX = touchX
            lastTouchY = touchY
            listener?.onTouchScreen(touchX, touchY, touchDown)
        }
    }

    private fun findPointerSlot(pid: Int): Int {
        for (i in 0 until maxPointers) {
            if (ptrIds[i] == pid) return i
        }
        return -1
    }

    private fun allocatePointerSlot(pid: Int): Int? {
        val existing = findPointerSlot(pid)
        if (existing >= 0) return existing
        for (i in 0 until maxPointers) {
            if (ptrIds[i] == MotionEvent.INVALID_POINTER_ID) return i
        }
        return null
    }

    private fun hitsControl(c: PlacedControl, x: Float, y: Float): Boolean {
        if (c.shape == ControlShape.CIRCLE) {
            val center = c.circleCenterDp ?: return c.touchRectPx.contains(x, y)
            val d = layoutOutput?.density ?: resources.displayMetrics.density
            val cxPx = center.first * d
            val cyPx = center.second * d
            val rPx = c.circleTouchRadiusDp * d
            return hypot(x - cxPx, y - cyPx) <= rPx
        }
        return c.touchRectPx.contains(x, y)
    }

    private fun mapTouchCoords(x: Float, y: Float, clamp: Boolean): Boolean {
        if (useLayoutScreenRectangles) {
            val screenRect = layoutOutput?.bottomScreenPx ?: return false
            val point = TouchScreenCoordinates.map(x, y, screenRect, clamp) ?: return false
            mappedTouchCoords[0] = point.x.toFloat()
            mappedTouchCoords[1] = point.y.toFloat()
            return true
        }
        return NativeBridge.getTouchCoords(x - screenOriginX, y - screenOriginY, clamp, mappedTouchCoords)
    }

    private fun rebuildPrecomputedGeometry(density: Float) {
        dpadPath.reset()
        dpadUpArrow.reset()
        dpadDownArrow.reset()
        dpadLeftArrow.reset()
        dpadRightArrow.reset()

        if (density != lastGeometryDensity) {
            lastGeometryDensity = density
            val cornerR = 6f * density
            dpadFillPaint.pathEffect = CornerPathEffect(cornerR)
            dpadStrokePaint.pathEffect = CornerPathEffect(cornerR)
            strokePaint.strokeWidth = 1.6f * density
            dpadStrokePaint.strokeWidth = 1.6f * density
        }

        dpadControl?.let { dpad ->
            val r = dpad.visualRectPx
            val cx = r.centerX
            val cy = r.centerY
            val halfSide = min(r.width, r.height) * 0.5f
            val armHalf = halfSide * 0.34f

            // Una sola forma continua de 12 vértices (cruz única, sin rectángulos superpuestos)
            dpadPath.moveTo(cx - armHalf, cy - halfSide)
            dpadPath.lineTo(cx + armHalf, cy - halfSide)
            dpadPath.lineTo(cx + armHalf, cy - armHalf)
            dpadPath.lineTo(cx + halfSide, cy - armHalf)
            dpadPath.lineTo(cx + halfSide, cy + armHalf)
            dpadPath.lineTo(cx + armHalf, cy + armHalf)
            dpadPath.lineTo(cx + armHalf, cy + halfSide)
            dpadPath.lineTo(cx - armHalf, cy + halfSide)
            dpadPath.lineTo(cx - armHalf, cy + armHalf)
            dpadPath.lineTo(cx - halfSide, cy + armHalf)
            dpadPath.lineTo(cx - halfSide, cy - armHalf)
            dpadPath.lineTo(cx - armHalf, cy - armHalf)
            dpadPath.close()

            val tip = halfSide * 0.78f
            val base = halfSide * 0.52f
            val aw = armHalf * 0.45f
            buildTriangle(dpadUpArrow, cx, cy - tip, cx - aw, cy - base, cx + aw, cy - base)
            buildTriangle(dpadDownArrow, cx, cy + tip, cx - aw, cy + base, cx + aw, cy + base)
            buildTriangle(dpadLeftArrow, cx - tip, cy, cx - base, cy - aw, cx - base, cy + aw)
            buildTriangle(dpadRightArrow, cx + tip, cy, cx + base, cy - aw, cx + base, cy + aw)
        }

        for (i in orderedControls.indices) {
            val c = orderedControls[i]
            val vr = c.visualRectPx
            when (c.id) {
                ControlId.BTN_PAUSE -> setDrawableBounds(pauseDrawable, vr)
                ControlId.BTN_FAST_FORWARD -> setDrawableBounds(fastForwardDrawable, vr)
                ControlId.BTN_SWAP_SCREENS -> setDrawableBounds(swapScreensDrawable, vr)
                else -> Unit
            }
            val size = when (c.id) {
                ControlId.BTN_START, ControlId.BTN_SELECT -> vr.height * 0.44f
                ControlId.BTN_L, ControlId.BTN_R -> vr.height * 0.42f
                else -> vr.height * 0.46f
            }
            cachedTextSizes[i] = size
            cachedCornerRadii[i] = min(vr.width, vr.height) * 0.5f
            textPaint.textSize = size
            val fm = textPaint.fontMetrics
            textBaselineOffsets[i] = -(fm.ascent + fm.descent) * 0.5f
        }
    }

    private fun buildTriangle(path: Path, x0: Float, y0: Float, x1: Float, y1: Float, x2: Float, y2: Float) {
        path.moveTo(x0, y0)
        path.lineTo(x1, y1)
        path.lineTo(x2, y2)
        path.close()
    }

    private fun setDrawableBounds(drawable: Drawable?, vr: LayoutRect) {
        if (drawable == null) return
        val iconSize = (min(vr.width, vr.height) * 0.58f).roundToInt().coerceAtLeast(1)
        val left = (vr.centerX - iconSize * 0.5f).roundToInt()
        val top = (vr.centerY - iconSize * 0.5f).roundToInt()
        drawable.setBounds(left, top, left + iconSize, top + iconSize)
    }

    private fun invalidateChangedControls(changedMask: Int) {
        if (changedMask == 0) return
        val pad = ((layoutOutput?.density ?: resources.displayMetrics.density) * 6f).roundToInt()
        var foundAny = false
        for (i in orderedControls.indices) {
            val c = orderedControls[i]
            val controlMask = if (c.id == ControlId.DPAD) DPAD_ALL_BITS else dsButtonMaskFor(c.id)
            if ((changedMask and controlMask) != 0) {
                val r = visualRects[i]
                if (!foundAny) {
                    dirtyRect.set(
                        r.left.roundToInt() - pad,
                        r.top.roundToInt() - pad,
                        r.right.roundToInt() + pad,
                        r.bottom.roundToInt() + pad,
                    )
                    foundAny = true
                } else {
                    dirtyRect.union(
                        r.left.roundToInt() - pad,
                        r.top.roundToInt() - pad,
                        r.right.roundToInt() + pad,
                        r.bottom.roundToInt() + pad,
                    )
                }
            }
        }
        if (foundAny) {
            invalidate(dirtyRect)
        } else {
            invalidate()
        }
    }

    private fun invalidateControl(id: ControlId) {
        val pad = ((layoutOutput?.density ?: resources.displayMetrics.density) * 6f).roundToInt()
        for (i in orderedControls.indices) {
            if (orderedControls[i].id == id) {
                val r = visualRects[i]
                dirtyRect.set(
                    r.left.roundToInt() - pad,
                    r.top.roundToInt() - pad,
                    r.right.roundToInt() + pad,
                    r.bottom.roundToInt() + pad,
                )
                invalidate(dirtyRect)
                return
            }
        }
    }

    override fun onDraw(canvas: Canvas) {
        if (controlsHidden || orderedControls.isEmpty()) return

        for (i in orderedControls.indices) {
            val c = orderedControls[i]
            val rect = visualRects[i]
            val isEditorDragged = editorMode && c.id in editorDraggedIds
            val isEditorDragging = isEditorDragged && editorDragActive
            val baseAlpha = (touchOpacity * c.alpha * 255f).roundToInt()
                .let { if (isEditorDragging) (it + 18).coerceAtMost(255) else it }
                .coerceIn(38, 255)
            val pressedFillAlpha = (baseAlpha + 95).coerceAtMost(245)
            val strokeAlpha = (baseAlpha + 70).coerceAtMost(240)
            val labelAlpha = (baseAlpha + 125).coerceIn(150, 255)
            val saveCount = canvas.save()
            if (isEditorDragged) {
                canvas.translate(editorDragOffsetX, editorDragOffsetY)
            }
            try {
                if (c.id == ControlId.DPAD) {
                    val anyDir = (activeButtonMask and DPAD_ALL_BITS) != 0
                    dpadFillPaint.color = if (editorMode) {
                        if (anyDir) editorPressedFillColor else editorFillColor
                    } else if (anyDir) {
                        COLOR_BUTTON_FILL_PRESSED
                    } else {
                        COLOR_BUTTON_FILL
                    }
                    dpadFillPaint.alpha = if (anyDir) pressedFillAlpha else baseAlpha
                    dpadStrokePaint.color = if (editorMode) {
                        if (anyDir) editorPressedStrokeColor else editorStrokeColor
                    } else if (anyDir) {
                        COLOR_ACCENT_SKY
                    } else {
                        Color.WHITE
                    }
                    dpadStrokePaint.alpha = strokeAlpha
                    canvas.drawPath(dpadPath, dpadFillPaint)
                    canvas.drawPath(dpadPath, dpadStrokePaint)

                    drawDirIndicator(dpadUpArrow, (activeButtonMask and Buttons.UP) != 0, labelAlpha, canvas)
                    drawDirIndicator(dpadDownArrow, (activeButtonMask and Buttons.DOWN) != 0, labelAlpha, canvas)
                    drawDirIndicator(dpadLeftArrow, (activeButtonMask and Buttons.LEFT) != 0, labelAlpha, canvas)
                    drawDirIndicator(dpadRightArrow, (activeButtonMask and Buttons.RIGHT) != 0, labelAlpha, canvas)
                    continue
                }

                if (c.shape == ControlShape.ICON) {
                    val isIconPressed = (activeQuickMask and (1 shl c.id.ordinal)) != 0 ||
                        (c.id == ControlId.BTN_FAST_FORWARD && fastForwardActive)
                    fillPaint.color = if (editorMode) {
                        if (isIconPressed) editorPressedFillColor else editorFillColor
                    } else if (isIconPressed) {
                        COLOR_ACCENT_BLUE
                    } else {
                        COLOR_BUTTON_FILL
                    }
                    fillPaint.alpha = if (isIconPressed) pressedFillAlpha else baseAlpha
                    strokePaint.color = if (editorMode) {
                        if (isIconPressed) editorPressedStrokeColor else editorStrokeColor
                    } else if (isIconPressed) {
                        COLOR_ACCENT_SKY
                    } else {
                        Color.WHITE
                    }
                    strokePaint.alpha = strokeAlpha
                    val rad = cachedCornerRadii[i]
                    canvas.drawCircle(rect.centerX(), rect.centerY(), rad, fillPaint)
                    canvas.drawCircle(rect.centerX(), rect.centerY(), rad, strokePaint)

                    val d = when (c.id) {
                        ControlId.BTN_PAUSE -> pauseDrawable
                        ControlId.BTN_FAST_FORWARD -> fastForwardDrawable
                        ControlId.BTN_SWAP_SCREENS -> swapScreensDrawable
                        else -> null
                    }
                    d?.let {
                        it.alpha = labelAlpha
                        it.draw(canvas)
                    }
                    if (d == null) {
                        val label = labelFor(c.id)
                        if (label.isNotEmpty()) {
                            textPaint.alpha = labelAlpha
                            textPaint.textSize = cachedTextSizes[i]
                            canvas.drawText(label, rect.centerX(), rect.centerY() + textBaselineOffsets[i], textPaint)
                        }
                    }
                    continue
                }

                val bit = dsButtonMaskFor(c.id)
                val isPressed = (activeButtonMask and bit) != 0
                fillPaint.color = if (editorMode) {
                    if (isPressed) editorPressedFillColor else editorFillColor
                } else if (isPressed) {
                    COLOR_ACCENT_BLUE
                } else {
                    COLOR_BUTTON_FILL
                }
                fillPaint.alpha = if (isPressed) pressedFillAlpha else baseAlpha
                strokePaint.color = if (editorMode) {
                    if (isPressed) editorPressedStrokeColor else editorStrokeColor
                } else if (isPressed) {
                    COLOR_ACCENT_SKY
                } else {
                    Color.WHITE
                }
                strokePaint.alpha = strokeAlpha

                if (c.shape == ControlShape.CIRCLE) {
                    val rad = cachedCornerRadii[i]
                    canvas.drawCircle(rect.centerX(), rect.centerY(), rad, fillPaint)
                    canvas.drawCircle(rect.centerX(), rect.centerY(), rad, strokePaint)
                } else {
                    val corner = cachedCornerRadii[i]
                    canvas.drawRoundRect(rect, corner, corner, fillPaint)
                    canvas.drawRoundRect(rect, corner, corner, strokePaint)
                }

                val label = labelFor(c.id)
                if (label.isNotEmpty()) {
                    textPaint.alpha = labelAlpha
                    textPaint.textSize = cachedTextSizes[i]
                    canvas.drawText(label, rect.centerX(), rect.centerY() + textBaselineOffsets[i], textPaint)
                }
            } finally {
                canvas.restoreToCount(saveCount)
            }
        }

        if (editorMode && editorSelectedIds.isNotEmpty()) {
            var left = Float.POSITIVE_INFINITY
            var top = Float.POSITIVE_INFINITY
            var right = Float.NEGATIVE_INFINITY
            var bottom = Float.NEGATIVE_INFINITY
            for (i in orderedControls.indices) {
                if (orderedControls[i].id !in editorSelectedIds) continue
                val rect = visualRects[i]
                left = min(left, rect.left)
                top = min(top, rect.top)
                right = max(right, rect.right)
                bottom = max(bottom, rect.bottom)
            }
            if (left.isFinite() && top.isFinite() && right.isFinite() && bottom.isFinite()) {
                val dx = if (editorSelectedIds.any { it in editorDraggedIds }) editorDragOffsetX else 0f
                val dy = if (editorSelectedIds.any { it in editorDraggedIds }) editorDragOffsetY else 0f
                canvas.drawRect(left + dx, top + dy, right + dx, bottom + dy, selectionPaint)
            }
        }
    }

    private fun drawDirIndicator(path: Path, active: Boolean, labelAlpha: Int, canvas: Canvas) {
        indicatorPaint.color = if (editorMode) {
            if (active) editorPressedStrokeColor else editorLabelColor
        } else if (active) {
            COLOR_ACCENT_SKY
        } else {
            Color.WHITE
        }
        indicatorPaint.alpha = labelAlpha
        canvas.drawPath(path, indicatorPaint)
    }

    private fun dsButtonMaskFor(id: ControlId): Int = when (id) {
        ControlId.BTN_A -> Buttons.A
        ControlId.BTN_B -> Buttons.B
        ControlId.BTN_X -> Buttons.X
        ControlId.BTN_Y -> Buttons.Y
        ControlId.BTN_L -> Buttons.L
        ControlId.BTN_R -> Buttons.R
        ControlId.BTN_START -> Buttons.START
        ControlId.BTN_SELECT -> Buttons.SELECT
        else -> 0
    }

    private fun labelFor(id: ControlId): String = when (id) {
        ControlId.BTN_A -> "A"
        ControlId.BTN_B -> "B"
        ControlId.BTN_X -> "X"
        ControlId.BTN_Y -> "Y"
        ControlId.BTN_L -> "L"
        ControlId.BTN_R -> "R"
        ControlId.BTN_START -> "START"
        ControlId.BTN_SELECT -> "SELECT"
        else -> ""
    }

    companion object {
        private const val KIND_NONE = 0
        private const val KIND_DPAD = 1
        private const val KIND_ABXY = 2
        private const val KIND_DS_BUTTON = 3
        private const val KIND_QUICK_ACTION = 4
        private const val KIND_TOUCHSCREEN = 5

        private const val COLOR_BUTTON_FILL = 0xFF1E293B.toInt()
        private const val COLOR_BUTTON_FILL_PRESSED = 0xFF1D4ED8.toInt()
        private const val COLOR_ACCENT_BLUE = 0xFF2563EB.toInt()
        private const val COLOR_ACCENT_SKY = 0xFF38BDF8.toInt()
        private const val DPAD_ALL_BITS = Buttons.UP or Buttons.DOWN or Buttons.LEFT or Buttons.RIGHT
    }
}
