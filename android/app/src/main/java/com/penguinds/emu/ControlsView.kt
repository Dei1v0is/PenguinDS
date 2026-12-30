package com.penguinds.emu

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.CornerPathEffect
import android.graphics.DashPathEffect
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.os.Build
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import com.penguinds.emu.data.ControllerSkin
import com.penguinds.emu.ui.emulator.input.DpadInputHandler
import com.penguinds.emu.ui.emulator.layout.ControlGroupId
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.ControlShape
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutOutput
import com.penguinds.emu.ui.emulator.layout.PlacedControl
import com.penguinds.emu.ui.emulator.layout.TouchScreenCoordinates
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Vista overlay ligera de controles táctiles con las skins fieles NotPink DS (Oscuro y Blanco).
 * Usa bandas rectangulares puras sin solapamiento (cero rutas EVEN_ODD / cero overdraw sobre el juego)
 * y cero asignaciones de memoria en [onDraw] y [handleTouchEvent].
 */
class ControlsView(context: Context) : View(context) {

    init {
        layoutDirection = View.LAYOUT_DIRECTION_LTR
        textDirection = View.TEXT_DIRECTION_LTR
    }

    interface Listener {
        fun onButtonsChanged(mask: Int)
        fun onTouchScreen(dsX: Float, dsY: Float, down: Boolean)
        fun onMenuRequested() {}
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
    private var activeMenuPressed: Boolean = false
    private var editorMode = false
    private var editorSelectedControl: ControlId? = null
    private var editorSelectedIds: Set<ControlId> = emptySet()
    private var editorDraggedIds: Set<ControlId> = emptySet()
    private var editorDragActive = false
    private var editorDragOffsetX = 0f
    private var editorDragOffsetY = 0f
    private var editorSelectionColor = COLOR_ACCENT_SKY

    private var activeButtonMask: Int = 0
    private var lastTouchDown: Boolean = false
    private var lastTouchX: Float = 0f
    private var lastTouchY: Float = 0f
    private var screenOriginX = 0f
    private var screenOriginY = 0f
    private var useLayoutScreenRectangles = false
    private var activeDsTouchPointerId = MotionEvent.INVALID_POINTER_ID
    private val mappedTouchCoords = FloatArray(2)
    private var lastGeometryDensity = -1f
    private var gestureEdgeInsetLeftPx = 0
    private var gestureEdgeInsetRightPx = 0
    private val dirtyRect = Rect()

    private var currentSkin: ControllerSkin = ControllerSkin.DARK
    private var skin: SkinPalette = SkinPalette.NOT_PINK_DS

    // Geometría y shaders pre-asignados para 0 alocaciones en onDraw
    private var visualRects: Array<RectF> = emptyArray()
    private var shadowRects: Array<RectF> = emptyArray()
    private var controlPaths: Array<Path?> = emptyArray()
    private var controlShadowPaths: Array<Path?> = emptyArray()
    private var controlShaders: Array<Shader?> = emptyArray()
    private var controlPressedShaders: Array<Shader?> = emptyArray()
    private var controlLabelColors: IntArray = IntArray(0)
    private var controlIsDotLabel: BooleanArray = BooleanArray(0)
    private var controlIsShoulder: BooleanArray = BooleanArray(0)
    private var dotCenterX: FloatArray = FloatArray(0)
    private var dotCenterY: FloatArray = FloatArray(0)
    private var dotRadius: FloatArray = FloatArray(0)
    private var dotLabelX: FloatArray = FloatArray(0)
    private var dotLabelAlignRight: BooleanArray = BooleanArray(0)
    private var dotShaders: Array<Shader?> = emptyArray()
    private var dotPressedShaders: Array<Shader?> = emptyArray()
    private var shoulderHighlightCoords: FloatArray = FloatArray(0)
    private var textBaselineOffsets: FloatArray = FloatArray(0)
    private var cachedTextSizes: FloatArray = FloatArray(0)
    private var cachedCircleRadii: FloatArray = FloatArray(0)

    // Bandas rectangulares sin solapamiento (máximo 7 para pantallas asimétricas en horizontal; 0% overdraw GL)
    private val bezelRects = Array(9) { RectF() }
    private var bezelRectCount = 0
    private val trayRects = Array(5) { RectF() }
    private var trayRectCount = 0
    private val trayCornerCaps = Array(4) { Path() }
    private val trayBorderPath = Path()
    private val trayBorderRect = RectF()
    private val topScreenRect = RectF()
    private val bottomScreenRect = RectF()
    private val screenFrameRect1 = RectF()
    private val screenFrameRect2 = RectF()
    private var frameShader: Shader? = null
    private var hasSkinFrame = false
    private var isLandscapeSkin = false
    private var hasTrayCorners = false

    private var dpadShader: Shader? = null
    private var dpadPressedShader: Shader? = null
    private val dpadShadowPath = Path()
    private val dpadPath = Path()
    private val dpadTopHighlightCoords = FloatArray(12)
    private val dpadTickCoords = FloatArray(16)
    private var pressShiftPx = 0f
    private var labelDropOffsetPx = 0f

    private val mediumTypeface: Typeface =
        Typeface.create("sans-serif-medium", Typeface.NORMAL) ?: Typeface.SANS_SERIF

    private val framePaint = Paint().apply {
        style = Paint.Style.FILL
        color = skin.chassisMid
        isAntiAlias = false
    }
    private val trayPaint = Paint().apply {
        style = Paint.Style.FILL
        color = skin.trayFill
        isAntiAlias = false
    }
    private val trayBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = skin.trayBorder
    }
    private val screenRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = skin.bezelEdge
    }
    private val shadowPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = skin.shadowColor
    }
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = skin.buttonMid
    }
    private val borderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = skin.bezelEdge
    }
    private val highlightPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        color = skin.topHighlight
    }
    private val dpadFillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = skin.dpadMid
    }
    private val dpadBorderPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = skin.bezelEdge
    }
    private val dpadHighlightPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        color = skin.dpadTopHighlight
    }
    private val dpadTickPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        color = skin.dpadTickColor
    }
    private val dotRimPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = skin.dotOuterRing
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
        color = skin.labelColor
        textAlign = Paint.Align.CENTER
        typeface = mediumTypeface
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

    fun setSkin(skinId: ControllerSkin) {
        if (currentSkin == skinId) return
        currentSkin = skinId
        skin = when (skinId) {
            ControllerSkin.DARK -> SkinPalette.NOT_PINK_DS
            ControllerSkin.WHITE -> SkinPalette.NOT_PINK_DS_WHITE
        }
        applySkinColorsToPaints()
        layoutOutput?.let { rebuildPrecomputedGeometry(it.density) }
        invalidate()
    }

    private fun applySkinColorsToPaints() {
        framePaint.color = skin.chassisMid
        trayPaint.color = skin.trayFill
        trayBorderPaint.color = skin.trayBorder
        screenRimPaint.color = skin.bezelEdge
        shadowPaint.color = skin.shadowColor
        fillPaint.color = skin.buttonMid
        borderPaint.color = skin.bezelEdge
        highlightPaint.color = skin.topHighlight
        dpadFillPaint.color = skin.dpadMid
        dpadBorderPaint.color = skin.bezelEdge
        dpadHighlightPaint.color = skin.dpadTopHighlight
        dpadTickPaint.color = skin.dpadTickColor
        dotRimPaint.color = skin.dotOuterRing
        textPaint.color = skin.labelColor
    }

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
        shadowRects = Array(orderedControls.size) { RectF() }
        controlPaths = arrayOfNulls(orderedControls.size)
        controlShadowPaths = arrayOfNulls(orderedControls.size)
        controlShaders = arrayOfNulls(orderedControls.size)
        controlPressedShaders = arrayOfNulls(orderedControls.size)
        controlLabelColors = IntArray(orderedControls.size) { skin.labelColor }
        controlIsDotLabel = BooleanArray(orderedControls.size)
        controlIsShoulder = BooleanArray(orderedControls.size)
        dotCenterX = FloatArray(orderedControls.size)
        dotCenterY = FloatArray(orderedControls.size)
        dotRadius = FloatArray(orderedControls.size)
        dotLabelX = FloatArray(orderedControls.size)
        dotLabelAlignRight = BooleanArray(orderedControls.size)
        dotShaders = arrayOfNulls(orderedControls.size)
        dotPressedShaders = arrayOfNulls(orderedControls.size)
        shoulderHighlightCoords = FloatArray(orderedControls.size * 4)
        textBaselineOffsets = FloatArray(orderedControls.size)
        cachedTextSizes = FloatArray(orderedControls.size)
        cachedCircleRadii = FloatArray(orderedControls.size)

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
        layoutOutput?.let { rebuildPrecomputedGeometry(it.density) }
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

    fun setEditorMode(enabled: Boolean) {
        if (editorMode == enabled) return
        editorMode = enabled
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
        editorSelectionColor = selectionColor
        selectionPaint.color = selectionColor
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
        if (activeMenuPressed) {
            activeMenuPressed = false
        activeDsTouchPointerId = MotionEvent.INVALID_POINTER_ID
            invalidateControl(ControlId.BTN_MENU)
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
        activeDsTouchPointerId = MotionEvent.INVALID_POINTER_ID
    }

    override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
        super.onWindowFocusChanged(hasWindowFocus)
        if (!hasWindowFocus) {
            releaseAll()
        }
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        if (layoutOutput != null) {
            invalidate()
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
                if (ev.pointerCount == 1) {
                    clearOrphanedPointers()
                }
                assignPointer(pointerId, x, y)
                if (isTouchscreenPointer(pointerId)) {
                    requestUnbufferedDispatch(ev)
                }
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                assignPointer(pointerId, x, y)
                if (isTouchscreenPointer(pointerId)) {
                    requestUnbufferedDispatch(ev)
                }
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
                val isCanceled = (ev.flags and MotionEvent.FLAG_CANCELED) != 0
                val slot = findPointerSlot(pointerId)
                if (slot >= 0) {
                    releasePointerSlot(slot, x, y, canceled = isCanceled)
                }
            }
        }

        dispatchAggregatedState()
        return true
    }

    private fun isTouchscreenPointer(pid: Int): Boolean {
        val slot = findPointerSlot(pid)
        return slot >= 0 && ptrKinds[slot] == KIND_TOUCHSCREEN
    }

    private fun clearOrphanedPointers() {
        for (i in 0 until maxPointers) {
            ptrIds[i] = MotionEvent.INVALID_POINTER_ID
            ptrKinds[i] = KIND_NONE
            ptrCtrlIndices[i] = -1
            ptrMasks[i] = 0
            ptrDsTouch[i] = false
        }
        activeMenuPressed = false
        activeDsTouchPointerId = MotionEvent.INVALID_POINTER_ID
    }

    private fun assignPointer(pid: Int, x: Float, y: Float) {
        val slot = allocatePointerSlot(pid) ?: return
        ptrIds[slot] = pid
        ptrMasks[slot] = 0
        ptrDsTouch[slot] = false
        ptrCtrlIndices[slot] = -1

        if (!controlsHidden) {
            val dpad = dpadControl
            if (dpad != null && dpad.touchRectPx.contains(x, y)) {
                ptrKinds[slot] = KIND_DPAD
                ptrMasks[slot] = DpadInputHandler.computeDirectionMask(x, y, dpad.touchRectPx, dpadDeadzoneRatio)
                return
            }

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

            for (i in orderedControls.lastIndex downTo 0) {
                val c = orderedControls[i]
                if (c.id == ControlId.DPAD ||
                    c.id == ControlId.BTN_A || c.id == ControlId.BTN_B ||
                    c.id == ControlId.BTN_X || c.id == ControlId.BTN_Y
                ) continue
                if (hitsControl(c, x, y)) {
                    if (c.id == ControlId.BTN_MENU) {
                        ptrKinds[slot] = KIND_MENU
                        ptrCtrlIndices[slot] = i
                        ptrMasks[slot] = 1
                        activeMenuPressed = true
                        invalidateControl(ControlId.BTN_MENU)
                    } else {
                        ptrKinds[slot] = KIND_DS_BUTTON
                        ptrCtrlIndices[slot] = i
                        ptrMasks[slot] = dsButtonMaskFor(c.id)
                    }
                    return
                }
            }
        }

        if (mapTouchCoords(x, y, clamp = false)) {
            ptrKinds[slot] = KIND_TOUCHSCREEN
            ptrDsTouch[slot] = true
            ptrDsX[slot] = mappedTouchCoords[0]
            ptrDsY[slot] = mappedTouchCoords[1]
            if (activeDsTouchPointerId == MotionEvent.INVALID_POINTER_ID) {
                activeDsTouchPointerId = pid
            }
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

            KIND_MENU -> {
                val idx = ptrCtrlIndices[slot]
                if (idx in orderedControls.indices) {
                    val next = if (hitsControl(orderedControls[idx], x, y)) 1 else 0
                    if (ptrMasks[slot] != next) {
                        ptrMasks[slot] = next
                        recomputeMenuPressed()
                        invalidateControl(ControlId.BTN_MENU)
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
        val kind = ptrKinds[slot]
        val ctrlIdx = ptrCtrlIndices[slot]
        val releasedPid = ptrIds[slot]
        ptrIds[slot] = MotionEvent.INVALID_POINTER_ID
        ptrKinds[slot] = KIND_NONE
        ptrCtrlIndices[slot] = -1
        ptrMasks[slot] = 0
        ptrDsTouch[slot] = false

        if (releasedPid == activeDsTouchPointerId) {
            activeDsTouchPointerId = MotionEvent.INVALID_POINTER_ID
            for (i in 0 until maxPointers) {
                if (ptrIds[i] != MotionEvent.INVALID_POINTER_ID && ptrDsTouch[i]) {
                    activeDsTouchPointerId = ptrIds[i]
                    break
                }
            }
        }

        if (kind == KIND_MENU) {
            recomputeMenuPressed()
            invalidateControl(ControlId.BTN_MENU)
            if (!canceled && ctrlIdx in orderedControls.indices && hitsControl(orderedControls[ctrlIdx], x, y)) {
                if (hapticEnabled) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                listener?.onMenuRequested()
            }
        }
    }

    private fun recomputeMenuPressed() {
        var pressed = false
        for (i in 0 until maxPointers) {
            if (ptrIds[i] != MotionEvent.INVALID_POINTER_ID && ptrKinds[i] == KIND_MENU && ptrMasks[i] != 0) {
                pressed = true
                break
            }
        }
        activeMenuPressed = pressed
    }

    private fun dispatchAggregatedState() {
        var newMask = 0
        var touchDown = false
        var touchX = 0f
        var touchY = 0f
        var fallbackTouchSlot = -1

        for (i in 0 until maxPointers) {
            if (ptrIds[i] == MotionEvent.INVALID_POINTER_ID) continue
            if (ptrKinds[i] != KIND_MENU) {
                newMask = newMask or ptrMasks[i]
            }
            if (ptrDsTouch[i]) {
                if (ptrIds[i] == activeDsTouchPointerId) {
                    touchDown = true
                    touchX = ptrDsX[i]
                    touchY = ptrDsY[i]
                } else if (fallbackTouchSlot < 0) {
                    fallbackTouchSlot = i
                }
            }
        }
        if (!touchDown && fallbackTouchSlot >= 0) {
            activeDsTouchPointerId = ptrIds[fallbackTouchSlot]
            touchDown = true
            touchX = ptrDsX[fallbackTouchSlot]
            touchY = ptrDsY[fallbackTouchSlot]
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
        dpadShadowPath.reset()
        trayBorderPath.reset()
        for (cap in trayCornerCaps) cap.reset()
        bezelRectCount = 0
        trayRectCount = 0
        hasTrayCorners = false

        val output = layoutOutput
        isLandscapeSkin = output != null && output.isSideBySideScreens
        hasSkinFrame = output != null

        if (density != lastGeometryDensity) {
            lastGeometryDensity = density
            val dpadCorner = 3.2f * density
            dpadFillPaint.pathEffect = CornerPathEffect(dpadCorner)
            dpadBorderPaint.pathEffect = CornerPathEffect(dpadCorner)
            shadowPaint.pathEffect = CornerPathEffect(dpadCorner)
            borderPaint.strokeWidth = (1.1f * density).coerceAtLeast(1f)
            dpadBorderPaint.strokeWidth = (1.1f * density).coerceAtLeast(1f)
            dpadHighlightPaint.strokeWidth = (1.0f * density).coerceAtLeast(1f)
            highlightPaint.strokeWidth = (1.0f * density).coerceAtLeast(1f)
            dpadTickPaint.strokeWidth = (2.1f * density).coerceAtLeast(1.5f)
            dotRimPaint.strokeWidth = (1.2f * density).coerceAtLeast(1f)
            trayBorderPaint.strokeWidth = (1.0f * density).coerceAtLeast(1f)
            screenRimPaint.strokeWidth = (1.1f * density).coerceAtLeast(1f)
            pressShiftPx = 1.2f * density
            labelDropOffsetPx = 0.85f * density
        }

        val shadowShiftY = 2.6f * density
        if (output != null) {
            val winW = output.windowWidthPx.toFloat().coerceAtLeast(1f)
            val winH = output.windowHeightPx.toFloat().coerceAtLeast(1f)
            val top = output.topScreenPx
            val bot = output.bottomScreenPx
            topScreenRect.set(top.left, top.top, top.right, top.bottom)
            bottomScreenRect.set(bot.left, bot.top, bot.right, bot.bottom)

            // Orden físico de pantallas (inmune a swapScreens)
            val first = if (isLandscapeSkin) {
                if (top.left <= bot.left) top else bot
            } else {
                if (top.top <= bot.top) top else bot
            }
            val second = if (first === top) bot else top

            if (isLandscapeSkin) {
                // Horizontal asimétrico: 7 bandas rectangulares puras alrededor de [first, second] -> 0% overdraw GL
                val s1L = first.left
                val s1T = first.top
                val s1R = first.right
                val s1B = first.bottom
                val s2L = second.left
                val s2T = second.top
                val s2R = second.right
                val s2B = second.bottom

                // Bandas solapadas solo en costuras exteriores (jamás dentro de s1/s2) para cero líneas AA.
                addBezelRect(0f, 0f, s1L, winH)
                addBezelRect(s2R, 0f, winW, winH)
                addBezelRect(s1R, 0f, s2L, winH)
                addBezelRect(s1L - 0.5f, 0f, s1R + 0.5f, s1T)
                addBezelRect(s1L - 0.5f, s1B, s1R + 0.5f, winH)
                addBezelRect(s2L - 0.5f, 0f, s2R + 0.5f, s2T)
                addBezelRect(s2L - 0.5f, s2B, s2R + 0.5f, winH)

                val framePad = 4f * density
                screenFrameRect1.set(s1L - framePad, s1T - framePad, s1R + framePad, s1B + framePad)
                screenFrameRect2.set(s2L - framePad, s2T - framePad, s2R + framePad, s2B + framePad)
            } else {
                val unionLeft = min(first.left, second.left)
                val unionTop = min(first.top, second.top)
                val unionRight = max(first.right, second.right)
                val unionBottom = max(first.bottom, second.bottom)

                val padX = 6f * density
                val padTop = 6f * density
                val padBot = 6f * density
                val trayL = (unionLeft - padX).coerceAtLeast(2f * density).coerceAtMost(unionLeft)
                val trayT = (unionTop - padTop).coerceAtLeast(2f * density).coerceAtMost(unionTop)
                val trayR = (unionRight + padX).coerceAtMost(winW - 2f * density).coerceAtLeast(unionRight)
                val trayB = (unionBottom + padBot).coerceAtMost(winH - 2f * density).coerceAtLeast(unionBottom)
                trayBorderRect.set(trayL, trayT, trayR, trayB)

                addBezelRect(0f, 0f, winW, trayT)
                addBezelRect(0f, trayB, winW, winH)
                addBezelRect(0f, trayT, trayL, trayB)
                addBezelRect(trayR, trayT, winW, trayB)

                addTrayRect(trayL, trayT, trayR, unionTop)
                addTrayRect(trayL, unionBottom, trayR, trayB)
                addTrayRect(trayL, unionTop, unionLeft, unionBottom)
                addTrayRect(unionRight, unionTop, trayR, unionBottom)
                val gapT = min(first.bottom, second.top)
                val gapB = max(first.bottom, second.top)
                addTrayRect(unionLeft, gapT, unionRight, gapB)

                val cornerMax = 9f * density
                val rTop = min(min(unionLeft - trayL, unionTop - trayT), cornerMax).coerceAtLeast(0f)
                val rBot = min(min(unionLeft - trayL, trayB - unionBottom), cornerMax).coerceAtLeast(0f)
                val safeRTop = if (rTop.isFinite()) rTop else 0f
                val safeRBot = if (rBot.isFinite()) rBot else 0f
                val radii = floatArrayOf(
                    safeRTop, safeRTop,
                    safeRTop, safeRTop,
                    safeRBot, safeRBot,
                    safeRBot, safeRBot,
                )
                trayBorderPath.addRoundRect(trayBorderRect, radii, Path.Direction.CW)
                if (safeRTop >= 1f || safeRBot >= 1f) {
                    hasTrayCorners = true
                    buildCornerCap(trayCornerCaps[0], trayL, trayT, safeRTop, topLeft = true, topRight = false, botLeft = false)
                    buildCornerCap(trayCornerCaps[1], trayR, trayT, safeRTop, topLeft = false, topRight = true, botLeft = false)
                    buildCornerCap(trayCornerCaps[2], trayR, trayB, safeRBot, topLeft = false, topRight = false, botLeft = false)
                    buildCornerCap(trayCornerCaps[3], trayL, trayB, safeRBot, topLeft = false, topRight = false, botLeft = true)
                }
            }

            // Desplaza el borde oscuro medio trazo hacia afuera para no invadir píxeles del juego.
            val halfRim = screenRimPaint.strokeWidth * 0.5f
            topScreenRect.inset(-halfRim, -halfRim)
            bottomScreenRect.inset(-halfRim, -halfRim)

            frameShader = LinearGradient(
                0f, 0f, 0f, winH,
                intArrayOf(skin.chassisTop, skin.chassisMid, skin.chassisBottom),
                floatArrayOf(0f, 0.55f, 1f),
                Shader.TileMode.CLAMP,
            )
        } else {
            frameShader = null
        }

        dpadControl?.let { dpad ->
            val r = dpad.visualRectPx
            val cx = r.centerX
            val cy = r.centerY
            val halfSide = min(r.width, r.height) * 0.5f
            val armHalf = halfSide * 0.335f

            buildCrossPath(dpadShadowPath, cx, cy + shadowShiftY, halfSide, armHalf)
            buildCrossPath(dpadPath, cx, cy, halfSide, armHalf)

            val inset = 4.5f * density
            dpadTopHighlightCoords[0] = cx - armHalf + inset
            dpadTopHighlightCoords[1] = cy - halfSide + 1.4f * density
            dpadTopHighlightCoords[2] = cx + armHalf - inset
            dpadTopHighlightCoords[3] = cy - halfSide + 1.4f * density

            dpadTopHighlightCoords[4] = cx - halfSide + inset
            dpadTopHighlightCoords[5] = cy - armHalf + 1.4f * density
            dpadTopHighlightCoords[6] = cx - armHalf - 2f * density
            dpadTopHighlightCoords[7] = cy - armHalf + 1.4f * density

            dpadTopHighlightCoords[8] = cx + armHalf + 2f * density
            dpadTopHighlightCoords[9] = cy - armHalf + 1.4f * density
            dpadTopHighlightCoords[10] = cx + halfSide - inset
            dpadTopHighlightCoords[11] = cy - armHalf + 1.4f * density

            dpadShader = LinearGradient(
                cx, cy - halfSide, cx, cy + halfSide,
                intArrayOf(skin.dpadTop, skin.dpadMid, skin.dpadBottom),
                floatArrayOf(0f, 0.50f, 1f),
                Shader.TileMode.CLAMP,
            )
            dpadPressedShader = LinearGradient(
                cx, cy - halfSide, cx, cy + halfSide,
                intArrayOf(skin.dpadPressTop, skin.dpadPressBottom),
                null,
                Shader.TileMode.CLAMP,
            )

            val inner = halfSide * 0.45f
            val outer = halfSide * 0.80f
            dpadTickCoords[0] = cx; dpadTickCoords[1] = cy - outer
            dpadTickCoords[2] = cx; dpadTickCoords[3] = cy - inner
            dpadTickCoords[4] = cx; dpadTickCoords[5] = cy + inner
            dpadTickCoords[6] = cx; dpadTickCoords[7] = cy + outer
            dpadTickCoords[8] = cx - outer; dpadTickCoords[9] = cy
            dpadTickCoords[10] = cx - inner; dpadTickCoords[11] = cy
            dpadTickCoords[12] = cx + inner; dpadTickCoords[13] = cy
            dpadTickCoords[14] = cx + outer; dpadTickCoords[15] = cy
        }

        for (i in orderedControls.indices) {
            val c = orderedControls[i]
            val vr = c.visualRectPx
            val rect = visualRects[i]

            val isDotButton = c.id == ControlId.BTN_MENU || c.id == ControlId.BTN_START || c.id == ControlId.BTN_SELECT
            val isShoulder = c.id == ControlId.BTN_L || c.id == ControlId.BTN_R
            controlIsDotLabel[i] = isDotButton
            controlIsShoulder[i] = isShoulder

            if (isDotButton) {
                val rDot = (min(vr.height * 0.30f, 8.0f * density)).coerceAtLeast(5.6f * density)
                val label = labelFor(c.id)
                val textSize = (10.6f * density).coerceIn(vr.height * 0.28f, 12.2f * density)
                cachedTextSizes[i] = textSize
                textPaint.textSize = textSize
                textPaint.textAlign = Paint.Align.LEFT
                val tw = textPaint.measureText(label)
                val gap = 5.5f * density
                val totalW = rDot * 2f + gap + tw
                val startX = rect.centerX() - totalW * 0.5f
                val dcy = rect.centerY()
                // En vertical, SELECT lleva etiqueta a la izquierda y punto a la derecha (fiel a la skin NotPink DS).
                val alignRight = !isLandscapeSkin && c.id == ControlId.BTN_SELECT
                dotLabelAlignRight[i] = alignRight
                val dcx = if (alignRight) {
                    startX + tw + gap + rDot
                } else {
                    startX + rDot
                }
                dotCenterX[i] = dcx
                dotCenterY[i] = dcy
                dotRadius[i] = rDot
                dotLabelX[i] = if (alignRight) {
                    dcx - rDot - gap
                } else {
                    dcx + rDot + gap
                }
                dotShaders[i] = LinearGradient(
                    dcx, dcy - rDot, dcx, dcy + rDot,
                    intArrayOf(skin.dotTop, skin.dotMid, skin.dotBottom),
                    floatArrayOf(0f, 0.45f, 1f),
                    Shader.TileMode.CLAMP,
                )
                dotPressedShaders[i] = LinearGradient(
                    dcx, dcy - rDot, dcx, dcy + rDot,
                    intArrayOf(skin.dotPressTop, skin.dotPressBottom),
                    null,
                    Shader.TileMode.CLAMP,
                )
                controlLabelColors[i] = skin.subtleLabelColor
                val fm = textPaint.fontMetrics
                textBaselineOffsets[i] = -(fm.ascent + fm.descent) * 0.5f
                continue
            }

            if (isShoulder) {
                val isLeft = c.id == ControlId.BTN_L
                val rTop = if (isLandscapeSkin) 6f * density else 5f * density
                val rBottomOuter = if (isLandscapeSkin) 6f * density else min(vr.height * 0.44f, 12f * density)
                val rBottomInner = if (isLandscapeSkin) 6f * density else min(vr.height * 0.28f, 8f * density)
                val blR = if (isLeft) rBottomOuter else rBottomInner
                val brR = if (isLeft) rBottomInner else rBottomOuter

                val path = Path()
                buildShoulderPath(path, rect, rTop, blR, brR)
                controlPaths[i] = path

                shadowRects[i].set(rect.left, rect.top + shadowShiftY, rect.right, rect.bottom + shadowShiftY)
                val shPath = Path()
                buildShoulderPath(shPath, shadowRects[i], rTop, blR, brR)
                controlShadowPaths[i] = shPath

                val hOff = i * 4
                shoulderHighlightCoords[hOff] = rect.left + 3f * density
                shoulderHighlightCoords[hOff + 1] = rect.top + 1.4f * density
                shoulderHighlightCoords[hOff + 2] = rect.right - 3f * density
                shoulderHighlightCoords[hOff + 3] = rect.top + 1.4f * density

                controlShaders[i] = LinearGradient(
                    rect.centerX(), rect.top, rect.centerX(), rect.bottom,
                    intArrayOf(skin.shoulderTop, skin.shoulderMid, skin.shoulderBottom),
                    floatArrayOf(0f, 0.52f, 1f),
                    Shader.TileMode.CLAMP,
                )
                controlPressedShaders[i] = LinearGradient(
                    rect.centerX(), rect.top, rect.centerX(), rect.bottom,
                    intArrayOf(skin.shoulderPressTop, skin.shoulderPressBottom),
                    null,
                    Shader.TileMode.CLAMP,
                )
                controlLabelColors[i] = skin.shoulderLabelColor
                val size = (vr.height * 0.46f).coerceIn(13f * density, 18f * density)
                cachedTextSizes[i] = size
                textPaint.textSize = size
                val fm = textPaint.fontMetrics
                textBaselineOffsets[i] = -(fm.ascent + fm.descent) * 0.5f
                continue
            }

            // Botones X, Y, A, B — círculos mate biselados fieles a NotPinkDS / NotPinkDS-White
            val rad = min(vr.width, vr.height) * 0.5f
            cachedCircleRadii[i] = rad
            shadowRects[i].set(
                rect.left,
                rect.top + shadowShiftY,
                rect.right,
                rect.bottom + shadowShiftY,
            )
            controlShaders[i] = LinearGradient(
                rect.centerX(), rect.top, rect.centerX(), rect.bottom,
                intArrayOf(skin.buttonTop, skin.buttonMid, skin.buttonBottom),
                floatArrayOf(0f, 0.50f, 1f),
                Shader.TileMode.CLAMP,
            )
            controlPressedShaders[i] = LinearGradient(
                rect.centerX(), rect.top, rect.centerX(), rect.bottom,
                intArrayOf(skin.buttonPressTop, skin.buttonPressBottom),
                null,
                Shader.TileMode.CLAMP,
            )
            controlLabelColors[i] = skin.labelColor

            val size = (vr.height * 0.45f).coerceIn(16f * density, 24f * density)
            cachedTextSizes[i] = size
            textPaint.textSize = size
            val fm = textPaint.fontMetrics
            textBaselineOffsets[i] = -(fm.ascent + fm.descent) * 0.5f
        }
    }

    private fun addBezelRect(l: Float, t: Float, r: Float, b: Float) {
        if (r > l && b > t && bezelRectCount < bezelRects.size) {
            bezelRects[bezelRectCount++].set(l, t, r, b)
        }
    }

    private fun addTrayRect(l: Float, t: Float, r: Float, b: Float) {
        if (r > l && b > t && trayRectCount < trayRects.size) {
            trayRects[trayRectCount++].set(l, t, r, b)
        }
    }

    private fun buildCornerCap(
        path: Path,
        cornerX: Float,
        cornerY: Float,
        radius: Float,
        topLeft: Boolean,
        topRight: Boolean,
        botLeft: Boolean,
    ) {
        if (radius < 1f) return
        val rect = when {
            topLeft -> RectF(cornerX, cornerY, cornerX + radius * 2f, cornerY + radius * 2f)
            topRight -> RectF(cornerX - radius * 2f, cornerY, cornerX, cornerY + radius * 2f)
            botLeft -> RectF(cornerX, cornerY - radius * 2f, cornerX + radius * 2f, cornerY)
            else -> RectF(cornerX - radius * 2f, cornerY - radius * 2f, cornerX, cornerY)
        }
        val startAngle = when {
            topLeft -> 180f
            topRight -> 270f
            botLeft -> 90f
            else -> 0f
        }
        path.moveTo(cornerX, cornerY)
        when {
            topLeft -> path.lineTo(cornerX, cornerY + radius)
            topRight -> path.lineTo(cornerX - radius, cornerY)
            botLeft -> path.lineTo(cornerX + radius, cornerY)
            else -> path.lineTo(cornerX, cornerY - radius)
        }
        path.arcTo(rect, startAngle, 90f, false)
        path.close()
    }

    private fun buildShoulderPath(
        path: Path,
        r: RectF,
        topRadius: Float,
        bottomLeftRadius: Float,
        bottomRightRadius: Float,
    ) {
        val radii = floatArrayOf(
            topRadius, topRadius,
            topRadius, topRadius,
            bottomRightRadius, bottomRightRadius,
            bottomLeftRadius, bottomLeftRadius,
        )
        path.addRoundRect(r, radii, Path.Direction.CW)
    }

    private fun buildCrossPath(path: Path, cx: Float, cy: Float, halfSide: Float, armHalf: Float) {
        path.moveTo(cx - armHalf, cy - halfSide)
        path.lineTo(cx + armHalf, cy - halfSide)
        path.lineTo(cx + armHalf, cy - armHalf)
        path.lineTo(cx + halfSide, cy - armHalf)
        path.lineTo(cx + halfSide, cy + armHalf)
        path.lineTo(cx + armHalf, cy + armHalf)
        path.lineTo(cx + armHalf, cy + halfSide)
        path.lineTo(cx - armHalf, cy + halfSide)
        path.lineTo(cx - armHalf, cy + armHalf)
        path.lineTo(cx - halfSide, cy + armHalf)
        path.lineTo(cx - halfSide, cy - armHalf)
        path.lineTo(cx - armHalf, cy - armHalf)
        path.close()
    }

    /**
     * Paletas de skin muestreadas de NotPinkDS.deltaskin y NotPinkDS-White.deltaskin.
     */
    private data class SkinPalette(
        val chassisTop: Int,
        val chassisMid: Int,
        val chassisBottom: Int,
        val trayFill: Int,
        val trayBorder: Int,
        val bezelEdge: Int,
        val topHighlight: Int,
        val shadowColor: Int,
        val dpadTop: Int,
        val dpadMid: Int,
        val dpadBottom: Int,
        val dpadPressTop: Int,
        val dpadPressBottom: Int,
        val dpadTopHighlight: Int,
        val dpadTickColor: Int,
        val shoulderTop: Int,
        val shoulderMid: Int,
        val shoulderBottom: Int,
        val shoulderPressTop: Int,
        val shoulderPressBottom: Int,
        val shoulderLabelColor: Int,
        val shoulderEmbossColor: Int,
        val buttonTop: Int,
        val buttonMid: Int,
        val buttonBottom: Int,
        val buttonPressTop: Int,
        val buttonPressBottom: Int,
        val dotOuterRing: Int,
        val dotTop: Int,
        val dotMid: Int,
        val dotBottom: Int,
        val dotPressTop: Int,
        val dotPressBottom: Int,
        val labelColor: Int,
        val labelShadowColor: Int,
        val subtleLabelColor: Int,
    ) {
        companion object {
            val NOT_PINK_DS = SkinPalette(
                chassisTop = 0xFF3A3A3A.toInt(),
                chassisMid = 0xFF313131.toInt(),
                chassisBottom = 0xFF282828.toInt(),
                trayFill = 0xFF272727.toInt(),
                trayBorder = 0xFF424242.toInt(),
                bezelEdge = 0xFF0C0C0C.toInt(),
                topHighlight = 0xFF6B6B6B.toInt(),
                shadowColor = 0x88050505.toInt(),
                dpadTop = 0xFF464646.toInt(),
                dpadMid = 0xFF363636.toInt(),
                dpadBottom = 0xFF1F1F1F.toInt(),
                dpadPressTop = 0xFF333333.toInt(),
                dpadPressBottom = 0xFF171717.toInt(),
                dpadTopHighlight = 0xFFA2A2A2.toInt(),
                dpadTickColor = 0xFFE2E2E2.toInt(),
                shoulderTop = 0xFF5D5D5D.toInt(),
                shoulderMid = 0xFF393939.toInt(),
                shoulderBottom = 0xFF1A1A1A.toInt(),
                shoulderPressTop = 0xFF404040.toInt(),
                shoulderPressBottom = 0xFF141414.toInt(),
                shoulderLabelColor = 0xFFDCDCDC.toInt(),
                shoulderEmbossColor = 0xFF101010.toInt(),
                buttonTop = 0xFF4B4B4B.toInt(),
                buttonMid = 0xFF343434.toInt(),
                buttonBottom = 0xFF1E1E1E.toInt(),
                buttonPressTop = 0xFF343434.toInt(),
                buttonPressBottom = 0xFF161616.toInt(),
                dotOuterRing = 0xFF090909.toInt(),
                dotTop = 0xFF494949.toInt(),
                dotMid = 0xFF303030.toInt(),
                dotBottom = 0xFF181818.toInt(),
                dotPressTop = 0xFF323232.toInt(),
                dotPressBottom = 0xFF121212.toInt(),
                labelColor = 0xFFECECEC.toInt(),
                labelShadowColor = 0x00000000,
                subtleLabelColor = 0xFF949499.toInt(),
            )

            // Colores muestreados directamente de NotPinkDS-White.deltaskin
            val NOT_PINK_DS_WHITE = SkinPalette(
                chassisTop = 0xFFEAEAEA.toInt(),
                chassisMid = 0xFFDFDFDF.toInt(),
                chassisBottom = 0xFFD1D1D1.toInt(),
                trayFill = 0xFFD3D3D3.toInt(),
                trayBorder = 0xFFB5B5B5.toInt(),
                bezelEdge = 0xFF3A3A3A.toInt(),
                topHighlight = 0xFFFFFFFF.toInt(),
                shadowColor = 0x48000000,
                dpadTop = 0xFFE8E8E8.toInt(),
                dpadMid = 0xFFD6D6D6.toInt(),
                dpadBottom = 0xFFC2C2C2.toInt(),
                dpadPressTop = 0xFFC6C6C6.toInt(),
                dpadPressBottom = 0xFFAEAEAE.toInt(),
                dpadTopHighlight = 0xFFFFFFFF.toInt(),
                dpadTickColor = 0xFFFFFFFF.toInt(),
                shoulderTop = 0xFFF6F6F6.toInt(),
                shoulderMid = 0xFFD8D8D8.toInt(),
                shoulderBottom = 0xFF8F8F8F.toInt(),
                shoulderPressTop = 0xFFC8C8C8.toInt(),
                shoulderPressBottom = 0xFF808080.toInt(),
                shoulderLabelColor = 0xFF424242.toInt(),
                shoulderEmbossColor = 0xFFFFFFFF.toInt(),
                buttonTop = 0xFFF4F4F4.toInt(),
                buttonMid = 0xFFDADADA.toInt(),
                buttonBottom = 0xFFC6C6C6.toInt(),
                buttonPressTop = 0xFFD0D0D0.toInt(),
                buttonPressBottom = 0xFFB0B0B0.toInt(),
                dotOuterRing = 0xFF4A4A4A.toInt(),
                dotTop = 0xFFEBEBEB.toInt(),
                dotMid = 0xFFD3D3D3.toInt(),
                dotBottom = 0xFFB6B6B6.toInt(),
                dotPressTop = 0xFFC8C8C8.toInt(),
                dotPressBottom = 0xFFA4A4A4.toInt(),
                labelColor = 0xFFFFFFFF.toInt(),
                labelShadowColor = 0x55000000,
                subtleLabelColor = 0xFF6B6B70.toInt(),
            )
        }
    }

    private fun invalidateChangedControls(changedMask: Int) {
        if (changedMask == 0) return
        val pad = ((layoutOutput?.density ?: resources.displayMetrics.density) * 9f).roundToInt()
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
        val pad = ((layoutOutput?.density ?: resources.displayMetrics.density) * 9f).roundToInt()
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
        if (layoutOutput == null) return

        // 1) Marco completo con bandas rectangulares puras (cero EVEN_ODD / 0% overdraw dentro del juego)
        if (hasSkinFrame && frameShader != null) {
            framePaint.shader = frameShader
            framePaint.alpha = 255
            for (i in 0 until bezelRectCount) {
                canvas.drawRect(bezelRects[i], framePaint)
            }

            if (isLandscapeSkin) {
                trayBorderPaint.alpha = 255
                canvas.drawRect(screenFrameRect1, trayBorderPaint)
                canvas.drawRect(screenFrameRect2, trayBorderPaint)
            } else {
                trayPaint.alpha = 255
                for (i in 0 until trayRectCount) {
                    canvas.drawRect(trayRects[i], trayPaint)
                }
                if (hasTrayCorners) {
                    for (cap in trayCornerCaps) {
                        if (!cap.isEmpty) canvas.drawPath(cap, framePaint)
                    }
                }
                canvas.drawPath(trayBorderPath, trayBorderPaint)
            }

            canvas.drawRect(topScreenRect, screenRimPaint)
            canvas.drawRect(bottomScreenRect, screenRimPaint)
        }

        if (controlsHidden || orderedControls.isEmpty()) return

        val effectiveOpacityBase = if (editorMode) {
            0.78f + 0.22f * touchOpacity
        } else {
            0.72f + 0.28f * touchOpacity
        }

        for (i in orderedControls.indices) {
            val c = orderedControls[i]
            val rect = visualRects[i]
            val isEditorDragged = editorMode && c.id in editorDraggedIds
            val isEditorDragging = isEditorDragged && editorDragActive
            val baseAlpha = (effectiveOpacityBase * c.alpha * 255f).roundToInt()
                .let { if (isEditorDragging) (it + 18).coerceAtMost(255) else it }
                .coerceIn(72, 255)
            val labelAlpha = (baseAlpha + 35).coerceIn(190, 255)
            val saveCount = canvas.save()
            if (isEditorDragged) {
                canvas.translate(editorDragOffsetX, editorDragOffsetY)
            }
            try {
                if (c.id == ControlId.DPAD) {
                    val anyDir = (activeButtonMask and DPAD_ALL_BITS) != 0
                    if (!anyDir) {
                        shadowPaint.alpha = (baseAlpha * 0.56f).roundToInt().coerceIn(28, 155)
                        canvas.drawPath(dpadShadowPath, shadowPaint)
                    } else {
                        canvas.translate(0f, pressShiftPx)
                    }

                    dpadFillPaint.shader = if (anyDir) dpadPressedShader else dpadShader
                    dpadFillPaint.alpha = baseAlpha
                    dpadBorderPaint.alpha = baseAlpha
                    canvas.drawPath(dpadPath, dpadFillPaint)
                    if (!anyDir) {
                        dpadHighlightPaint.alpha = (baseAlpha * 0.65f).roundToInt().coerceIn(24, 175)
                        canvas.drawLine(
                            dpadTopHighlightCoords[0], dpadTopHighlightCoords[1],
                            dpadTopHighlightCoords[2], dpadTopHighlightCoords[3],
                            dpadHighlightPaint,
                        )
                        canvas.drawLine(
                            dpadTopHighlightCoords[4], dpadTopHighlightCoords[5],
                            dpadTopHighlightCoords[6], dpadTopHighlightCoords[7],
                            dpadHighlightPaint,
                        )
                        canvas.drawLine(
                            dpadTopHighlightCoords[8], dpadTopHighlightCoords[9],
                            dpadTopHighlightCoords[10], dpadTopHighlightCoords[11],
                            dpadHighlightPaint,
                        )
                    }
                    canvas.drawPath(dpadPath, dpadBorderPaint)

                    drawDirTick(0, (activeButtonMask and Buttons.UP) != 0, labelAlpha, canvas)
                    drawDirTick(4, (activeButtonMask and Buttons.DOWN) != 0, labelAlpha, canvas)
                    drawDirTick(8, (activeButtonMask and Buttons.LEFT) != 0, labelAlpha, canvas)
                    drawDirTick(12, (activeButtonMask and Buttons.RIGHT) != 0, labelAlpha, canvas)
                    continue
                }

                if (controlIsDotLabel[i]) {
                    val isPressed = if (c.id == ControlId.BTN_MENU) {
                        activeMenuPressed
                    } else {
                        (activeButtonMask and dsButtonMaskFor(c.id)) != 0
                    }
                    val dcx = dotCenterX[i]
                    val dcy = dotCenterY[i]
                    val rDot = dotRadius[i]
                    val shiftY = if (isPressed) pressShiftPx * 0.6f else 0f

                    if (!isPressed) {
                        shadowPaint.alpha = (baseAlpha * 0.50f).roundToInt().coerceIn(24, 130)
                        canvas.drawCircle(dcx, dcy + 1.5f * lastGeometryDensity, rDot, shadowPaint)
                    }
                    fillPaint.shader = if (isPressed) dotPressedShaders[i] else dotShaders[i]
                    fillPaint.alpha = baseAlpha
                    dotRimPaint.alpha = baseAlpha
                    canvas.drawCircle(dcx, dcy + shiftY, rDot, fillPaint)
                    canvas.drawCircle(dcx, dcy + shiftY, rDot, dotRimPaint)

                    val label = labelFor(c.id)
                    if (label.isNotEmpty()) {
                        textPaint.textAlign = if (dotLabelAlignRight[i]) Paint.Align.RIGHT else Paint.Align.LEFT
                        textPaint.textSize = cachedTextSizes[i]
                        val ty = dcy + textBaselineOffsets[i]
                        textPaint.color = if (isPressed) skin.labelColor else controlLabelColors[i]
                        textPaint.alpha = labelAlpha
                        canvas.drawText(label, dotLabelX[i], ty, textPaint)
                        textPaint.textAlign = Paint.Align.CENTER
                    }
                    continue
                }

                if (controlIsShoulder[i]) {
                    val bit = dsButtonMaskFor(c.id)
                    val isPressed = (activeButtonMask and bit) != 0
                    val path = controlPaths[i] ?: continue
                    val shPath = controlShadowPaths[i]
                    if (!isPressed && shPath != null) {
                        shadowPaint.alpha = (baseAlpha * 0.56f).roundToInt().coerceIn(28, 150)
                        canvas.drawPath(shPath, shadowPaint)
                    } else if (isPressed) {
                        canvas.translate(0f, pressShiftPx)
                    }

                    fillPaint.shader = if (isPressed) controlPressedShaders[i] else controlShaders[i]
                    fillPaint.alpha = baseAlpha
                    borderPaint.alpha = baseAlpha
                    canvas.drawPath(path, fillPaint)

                    if (!isPressed) {
                        val hOff = i * 4
                        highlightPaint.alpha = (baseAlpha * 0.52f).roundToInt().coerceIn(20, 140)
                        canvas.drawLine(
                            shoulderHighlightCoords[hOff],
                            shoulderHighlightCoords[hOff + 1],
                            shoulderHighlightCoords[hOff + 2],
                            shoulderHighlightCoords[hOff + 3],
                            highlightPaint,
                        )
                    }
                    canvas.drawPath(path, borderPaint)

                    val label = labelFor(c.id)
                    if (label.isNotEmpty()) {
                        textPaint.textAlign = Paint.Align.CENTER
                        textPaint.textSize = cachedTextSizes[i]
                        val ty = rect.centerY() + textBaselineOffsets[i]
                        textPaint.color = skin.shoulderEmbossColor
                        textPaint.alpha = (baseAlpha * 0.72f).roundToInt().coerceIn(40, 190)
                        canvas.drawText(label, rect.centerX(), ty + 0.75f * lastGeometryDensity, textPaint)
                        textPaint.color = controlLabelColors[i]
                        textPaint.alpha = (baseAlpha * 0.92f).roundToInt().coerceIn(80, 235)
                        canvas.drawText(label, rect.centerX(), ty, textPaint)
                    }
                    continue
                }

                // X, Y, A, B — puro estilo NotPinkDS / NotPinkDS-White
                val bit = dsButtonMaskFor(c.id)
                val isPressed = (activeButtonMask and bit) != 0
                val rad = cachedCircleRadii[i]
                val cx = rect.centerX()
                val cy = rect.centerY()

                if (!isPressed) {
                    shadowPaint.alpha = (baseAlpha * 0.56f).roundToInt().coerceIn(28, 150)
                    canvas.drawCircle(cx, cy + 2.5f * lastGeometryDensity, rad, shadowPaint)
                } else {
                    canvas.translate(0f, pressShiftPx)
                }

                fillPaint.shader = if (isPressed) controlPressedShaders[i] else controlShaders[i]
                fillPaint.alpha = baseAlpha
                borderPaint.alpha = baseAlpha
                canvas.drawCircle(cx, cy, rad, fillPaint)
                canvas.drawCircle(cx, cy, rad, borderPaint)

                val label = labelFor(c.id)
                if (label.isNotEmpty()) {
                    textPaint.textAlign = Paint.Align.CENTER
                    textPaint.textSize = cachedTextSizes[i]
                    val ty = cy + textBaselineOffsets[i]
                    if (Color.alpha(skin.labelShadowColor) > 0) {
                        textPaint.color = skin.labelShadowColor
                        textPaint.alpha = (labelAlpha * 0.45f).roundToInt().coerceIn(0, 120)
                        canvas.drawText(label, cx, ty + labelDropOffsetPx, textPaint)
                    }
                    textPaint.color = if (isPressed) Color.WHITE else controlLabelColors[i]
                    textPaint.alpha = labelAlpha
                    canvas.drawText(label, cx, ty, textPaint)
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

    private fun drawDirTick(offset: Int, active: Boolean, labelAlpha: Int, canvas: Canvas) {
        dpadTickPaint.color = if (active) Color.WHITE else skin.dpadTickColor
        dpadTickPaint.alpha = if (active) 255 else (labelAlpha * 0.90f).roundToInt().coerceIn(130, 240)
        canvas.drawLine(
            dpadTickCoords[offset],
            dpadTickCoords[offset + 1],
            dpadTickCoords[offset + 2],
            dpadTickCoords[offset + 3],
            dpadTickPaint,
        )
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
        ControlId.BTN_MENU -> "MENU"
        ControlId.BTN_START -> "START"
        ControlId.BTN_SELECT -> "SELECT"
        else -> ""
    }

    companion object {
        private const val KIND_NONE = 0
        private const val KIND_DPAD = 1
        private const val KIND_ABXY = 2
        private const val KIND_DS_BUTTON = 3
        private const val KIND_TOUCHSCREEN = 4
        private const val KIND_MENU = 5

        private const val COLOR_ACCENT_SKY = 0xFF38BDF8.toInt()
        private const val DPAD_ALL_BITS = Buttons.UP or Buttons.DOWN or Buttons.LEFT or Buttons.RIGHT
    }
}
