/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 * Modificado por PenguinDS (2026-12-12): WindowMetrics/Insets, ControlsLayoutCalculator, gamepad y multitouch.
 */
package com.penguinds.emu

import android.app.Activity
import android.content.Context
import android.content.ContextWrapper
import android.graphics.Color
import android.hardware.input.InputManager
import android.opengl.GLSurfaceView
import android.view.InputDevice
import android.view.MotionEvent
import android.widget.FrameLayout
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.window.layout.WindowMetricsCalculator
import com.penguinds.emu.data.TouchControlsLayout
import com.penguinds.emu.data.ControlsScreenMode
import com.penguinds.emu.data.ScreenArrangement
import com.penguinds.emu.data.ScreenAspect
import com.penguinds.emu.data.ScreenRotation
import com.penguinds.emu.data.ScreenSizing
import com.penguinds.emu.ui.emulator.layout.ControlId
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutInput
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutOutput
import com.penguinds.emu.ui.emulator.layout.withoutControls
import com.penguinds.emu.ui.emulator.layout.CustomControlPlacement
import com.penguinds.emu.ui.emulator.layout.EdgeInsetsPx
import com.penguinds.emu.ui.emulator.layout.LayoutRect
import com.penguinds.emu.ui.emulator.layout.LayoutPreset
import com.penguinds.emu.ui.emulator.layout.PlacedControl
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.roundToInt

/**
 * Contenedor de emulación: GLSurfaceView persistente (GLES 3.0) + overlay de controles.
 * Soporta vertical, horizontal (alas o lado a lado), tablets, plegables y ventana dividida sin recrear el core.
 */
class GameLayout(context: Context) : FrameLayout(context) {

    var onPauseRequested: (() -> Unit)? = null
    var onFastForwardToggled: (() -> Unit)? = null
    var onSwapScreensRequested: (() -> Unit)? = null
    var onLayoutComputed: ((ControlsLayoutOutput) -> Unit)? = null

    private val glView = GLSurfaceView(context).apply {
        setEGLContextClientVersion(3)
        preserveEGLContextOnPause = true
        setRenderer(object : GLSurfaceView.Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                NativeBridge.onGlSurfaceCreated()
            }

            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                NativeBridge.onGlSurfaceChanged(width, height)
            }

            override fun onDrawFrame(gl: GL10?) {
                NativeBridge.onGlDrawFrame()
            }
        })
        renderMode = GLSurfaceView.RENDERMODE_WHEN_DIRTY
    }

    private val screenshotLock = Any()
    private var screenshotLatch: CountDownLatch? = null
    private var screenshotPixels: IntArray? = null

    private val controls = ControlsView(context)

    private var gameActive = false
    private var touchMask = 0
    private var hardwareKeyMask = 0
    private var combinedMask = 0

    private var layoutPreset = LayoutPreset.STANDARD
    private var leftHanded = false
    private var swapScreens = false
    private var screenArrangement = ScreenArrangement.NATURAL
    private var screenRotation = ScreenRotation.DEG_0
    private var screenSizing = ScreenSizing.EVEN
    private var buttonScale = 1f
    private var componentScalesPortrait: Map<ControlId, Float> = emptyMap()
    private var componentScalesLandscape: Map<ControlId, Float> = emptyMap()
    private var hiddenControls: Set<ControlId> = emptySet()
    private var screenGapPx = 0
    private var integerScreenScale = false
    private var topScreenAspect = ScreenAspect.NATIVE
    private var bottomScreenAspect = ScreenAspect.NATIVE
    private var controlsScreenMode = ControlsScreenMode.BELOW
    private var hideWhenGamepadConnected = true
    private var customPlacementsPortrait: Map<ControlId, CustomControlPlacement> = emptyMap()
    private var customPlacementsLandscape: Map<ControlId, CustomControlPlacement> = emptyMap()

    private var sysInsetsPx = EdgeInsetsPx()
    private var gestInsetsPx = EdgeInsetsPx()
    private var lastLayoutW = 0
    private var lastLayoutH = 0

    private val inputManager = context.getSystemService(Context.INPUT_SERVICE) as? InputManager
    private var hasPhysicalGamepad = false

    private val inputDeviceListener = object : InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(deviceId: Int) = refreshGamepadPresence()
        override fun onInputDeviceRemoved(deviceId: Int) = refreshGamepadPresence()
        override fun onInputDeviceChanged(deviceId: Int) = refreshGamepadPresence()
    }

    init {
        setBackgroundColor(Color.BLACK)
        addView(glView, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))
        addView(controls, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT))

        controls.listener = object : ControlsView.Listener {
            override fun onButtonsChanged(mask: Int) {
                touchMask = mask
                syncButtons()
            }

            override fun onTouchScreen(dsX: Float, dsY: Float, down: Boolean) {
                NativeBridge.touch(
                    dsX.roundToInt().coerceIn(0, 255),
                    dsY.roundToInt().coerceIn(0, 191),
                    down,
                )
            }

            override fun onPauseRequested() {
                releaseAllInputs()
                this@GameLayout.onPauseRequested?.invoke()
            }

            override fun onFastForwardToggled() {
                this@GameLayout.onFastForwardToggled?.invoke()
            }

            override fun onSwapScreensRequested() {
                this@GameLayout.onSwapScreensRequested?.invoke()
            }

        }

        ViewCompat.setOnApplyWindowInsetsListener(this) { _, insets ->
            updateInsetsFromCompat(insets)
            insets
        }
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        inputManager?.registerInputDeviceListener(inputDeviceListener, handler)
        refreshGamepadPresence()
        ViewCompat.requestApplyInsets(this)
    }

    override fun onDetachedFromWindow() {
        inputManager?.unregisterInputDeviceListener(inputDeviceListener)
        releaseAllInputs()
        super.onDetachedFromWindow()
    }

    override fun onWindowFocusChanged(hasWindowFocus: Boolean) {
        super.onWindowFocusChanged(hasWindowFocus)
        if (!hasWindowFocus) {
            releaseAllInputs()
        }
    }

    fun requestRender() {
        glView.requestRender()
    }

    fun captureScreenshotSync(): IntArray? {
        val latch = CountDownLatch(1)
        synchronized(screenshotLock) {
            if (screenshotLatch != null) return null
            screenshotPixels = null
            screenshotLatch = latch
        }

        NativeBridge.requestScreenshotCapture()
        glView.requestRender()
        val completed = try {
            latch.await(10, TimeUnit.SECONDS)
        } catch (interrupted: InterruptedException) {
            Thread.currentThread().interrupt()
            false
        }
        return synchronized(screenshotLock) {
            val result = if (completed) screenshotPixels else null
            screenshotLatch = null
            screenshotPixels = null
            result
        }
    }

    fun onScreenshotCaptured(pixels: IntArray?) {
        synchronized(screenshotLock) {
            val latch = screenshotLatch ?: return
            screenshotPixels = pixels
            latch.countDown()
        }
    }

    fun onPause() {
        releaseAllInputs()
        glView.onPause()
    }

    fun onResume() {
        glView.onResume()
        refreshGamepadPresence()
    }

    fun setGameActive(active: Boolean) {
        gameActive = active
        if (!active) releaseAllInputs()
    }

    fun setFastForwardActive(active: Boolean) {
        controls.setFastForwardActive(active)
    }

    fun applyInputSettings(
        layout: TouchControlsLayout,
        opacity: Float,
        buttonScale: Float = 1f,
        componentScalesPortrait: Map<ControlId, Float> = emptyMap(),
        componentScalesLandscape: Map<ControlId, Float> = emptyMap(),
        hiddenControls: Set<ControlId> = emptySet(),
        haptic: Boolean,
        leftHandedMode: Boolean = false,
        swapScreensMode: Boolean = false,
        hideOnGamepad: Boolean = true,
        portraitPlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
        landscapePlacements: Map<ControlId, CustomControlPlacement> = emptyMap(),
        arrangement: ScreenArrangement = ScreenArrangement.NATURAL,
        rotation: ScreenRotation = ScreenRotation.DEG_0,
        sizing: ScreenSizing = ScreenSizing.EVEN,
        gapPx: Int = 0,
        integerScale: Boolean = false,
        topAspect: ScreenAspect = ScreenAspect.NATIVE,
        bottomAspect: ScreenAspect = ScreenAspect.NATIVE,
        controlsMode: ControlsScreenMode = ControlsScreenMode.BELOW,
    ) {
        val mappedPreset = when (layout) {
            TouchControlsLayout.STANDARD -> LayoutPreset.STANDARD
            TouchControlsLayout.COMPACT -> LayoutPreset.COMPACT
            TouchControlsLayout.SPACED -> LayoutPreset.SPACED
        }
        val needRecompute = layoutPreset != mappedPreset ||
            leftHanded != leftHandedMode ||
            swapScreens != swapScreensMode ||
            screenArrangement != arrangement ||
            screenRotation != rotation ||
            screenSizing != sizing ||
            this.buttonScale != buttonScale ||
            this.componentScalesPortrait != componentScalesPortrait ||
            this.componentScalesLandscape != componentScalesLandscape ||
            this.hiddenControls != hiddenControls ||
            screenGapPx != gapPx ||
            integerScreenScale != integerScale ||
            topScreenAspect != topAspect ||
            bottomScreenAspect != bottomAspect ||
            controlsScreenMode != controlsMode ||
            customPlacementsPortrait != portraitPlacements ||
            customPlacementsLandscape != landscapePlacements

        layoutPreset = mappedPreset
        leftHanded = leftHandedMode
        swapScreens = swapScreensMode
        screenArrangement = arrangement
        screenRotation = rotation
        screenSizing = sizing
        this.buttonScale = buttonScale.coerceIn(0.5f, 2f)
        this.componentScalesPortrait = componentScalesPortrait
        this.componentScalesLandscape = componentScalesLandscape
        this.hiddenControls = hiddenControls
        screenGapPx = gapPx.coerceIn(0, 64)
        integerScreenScale = integerScale
        topScreenAspect = topAspect
        bottomScreenAspect = bottomAspect
        controlsScreenMode = controlsMode
        hideWhenGamepadConnected = hideOnGamepad
        customPlacementsPortrait = portraitPlacements
        customPlacementsLandscape = landscapePlacements

        controls.setOpacity(opacity)
        controls.setHapticEnabled(haptic)
        controls.setControlsHidden(hideWhenGamepadConnected && hasPhysicalGamepad)

        if (needRecompute && width > 0 && height > 0) {
            recomputeLayout(width, height)
        }
    }

    fun releaseAllInputs() {
        controls.releaseAll()
        touchMask = 0
        hardwareKeyMask = 0
        if (combinedMask != 0) {
            combinedMask = 0
            NativeBridge.setButtons(0)
        }
        NativeBridge.touch(0, 0, false)
    }

    fun handleHardwareKey(keyCode: Int, isDown: Boolean, mappings: Map<Int, Int>): Boolean {
        if (!gameActive) return false
        var matchedMask = 0
        for ((dsButton, mappedKey) in mappings) {
            if (mappedKey == keyCode) {
                matchedMask = matchedMask or dsButton
            }
        }
        if (matchedMask == 0) return false

        hardwareKeyMask = if (isDown) {
            hardwareKeyMask or matchedMask
        } else {
            hardwareKeyMask and matchedMask.inv()
        }
        syncButtons()
        return true
    }

    private fun syncButtons() {
        val next = touchMask or hardwareKeyMask
        if (next != combinedMask) {
            combinedMask = next
            NativeBridge.setButtons(next)
            controls.setPressed(next)
        }
    }

    private fun refreshGamepadPresence() {
        var found = false
        for (id in InputDevice.getDeviceIds()) {
            val dev = InputDevice.getDevice(id) ?: continue
            if (dev.isVirtual) continue
            val src = dev.sources
            val isGamepad = (src and InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD
            val isJoystick = (src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK
            if (isGamepad || isJoystick) {
                found = true
                break
            }
        }
        if (hasPhysicalGamepad != found) {
            hasPhysicalGamepad = found
            controls.setControlsHidden(hideWhenGamepadConnected && hasPhysicalGamepad)
        }
    }

    private fun updateInsetsFromCompat(insets: WindowInsetsCompat) {
        val systemBarsAndCutout = insets.getInsetsIgnoringVisibility(
            WindowInsetsCompat.Type.statusBars() or WindowInsetsCompat.Type.displayCutout(),
        )
        val gestures = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.systemGestures())

        val newSys = EdgeInsetsPx(
            left = systemBarsAndCutout.left,
            top = systemBarsAndCutout.top,
            right = systemBarsAndCutout.right,
            bottom = systemBarsAndCutout.bottom,
        )
        val newGest = EdgeInsetsPx(
            left = gestures.left,
            top = gestures.top,
            right = gestures.right,
            bottom = gestures.bottom,
        )

        if (newSys != sysInsetsPx || newGest != gestInsetsPx) {
            sysInsetsPx = newSys
            gestInsetsPx = newGest
            if (width > 0 && height > 0) {
                recomputeLayout(width, height)
            }
        }
    }

    override fun onLayout(changed: Boolean, l: Int, t: Int, r: Int, b: Int) {
        super.onLayout(changed, l, t, r, b)
        val w = r - l
        val h = b - t
        if (w <= 0 || h <= 0) return

        glView.layout(0, 0, w, h)
        controls.layout(0, 0, w, h)

        if (changed || w != lastLayoutW || h != lastLayoutH) {
            lastLayoutW = w
            lastLayoutH = h
            ViewCompat.getRootWindowInsets(this)?.let { updateInsetsFromCompat(it) }
            recomputeLayout(w, h)
        }
    }

    private fun recomputeLayout(viewW: Int, viewH: Int) {
        if (viewW <= 0 || viewH <= 0) return

        val metricsBounds = findActivity(context)?.let { activity ->
            runCatching {
                WindowMetricsCalculator.getOrCreate().computeCurrentWindowMetrics(activity).bounds
            }.getOrNull()
        }
        val winW = (metricsBounds?.width()?.takeIf { it > 0 } ?: viewW).coerceAtMost(viewW)
        val winH = (metricsBounds?.height()?.takeIf { it > 0 } ?: viewH).coerceAtMost(viewH)
        val isLandscape = winW > winH

        val activeCustomPlacements = if (isLandscape) customPlacementsLandscape else customPlacementsPortrait
        val computedOutput = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = winW,
                windowHeightPx = winH,
                density = resources.displayMetrics.density,
                safeSystemInsetsPx = sysInsetsPx,
                gestureInsetsPx = gestInsetsPx,
                isLandscape = isLandscape,
                preset = layoutPreset,
                leftHanded = leftHanded,
                swapScreens = swapScreens,
                controlsOverlay = controlsScreenMode == ControlsScreenMode.OVERLAY,
                customPlacements = activeCustomPlacements,
                componentScales = if (isLandscape) componentScalesLandscape else componentScalesPortrait,
                buttonScale = buttonScale,
            ),
        )
        val output = computedOutput.withoutControls(hiddenControls)
        val useLayoutScreenRectangles = screenArrangement == ScreenArrangement.NATURAL &&
            screenRotation == ScreenRotation.DEG_0 &&
            screenSizing == ScreenSizing.EVEN &&
            topScreenAspect == ScreenAspect.NATIVE &&
            bottomScreenAspect == ScreenAspect.NATIVE
        controls.setLayoutScreenRectanglesEnabled(useLayoutScreenRectangles)
        releaseAllInputs()
        controls.applyLayout(output)

        val top = output.topScreenPx
        val bottom = output.bottomScreenPx
        val screenRegion = if (output.isOverlayMode) {
            output.safeAreaPx
        } else {
            com.penguinds.emu.ui.emulator.layout.LayoutRect(
                left = minOf(top.left, bottom.left),
                top = minOf(top.top, bottom.top),
                right = maxOf(top.right, bottom.right),
                bottom = maxOf(top.bottom, bottom.bottom),
            )
        }
        val originX = screenRegion.left
        val originY = screenRegion.top
        val regionRight = screenRegion.right
        val regionBottom = screenRegion.bottom
        val regionWidth = (regionRight - originX).roundToInt().coerceAtLeast(1)
        val regionHeight = (regionBottom - originY).roundToInt().coerceAtLeast(1)
        val nativeRotation = when (screenRotation) {
            ScreenRotation.DEG_0 -> ScreenLayoutOptions.ROTATION_0
            ScreenRotation.DEG_90 -> ScreenLayoutOptions.ROTATION_90
            ScreenRotation.DEG_180 -> ScreenLayoutOptions.ROTATION_180
            ScreenRotation.DEG_270 -> ScreenLayoutOptions.ROTATION_270
        }
        val nativeSizing = when (screenSizing) {
            ScreenSizing.EVEN -> ScreenLayoutOptions.EVEN
            ScreenSizing.EMPHASIZE_TOP -> ScreenLayoutOptions.EMPHASIZE_TOP
            ScreenSizing.EMPHASIZE_BOTTOM -> ScreenLayoutOptions.EMPHASIZE_BOTTOM
        }
        val nativeArrangement = when (screenArrangement) {
            ScreenArrangement.NATURAL -> ScreenLayoutOptions.NATURAL
            ScreenArrangement.VERTICAL -> ScreenLayoutOptions.VERTICAL
            ScreenArrangement.HORIZONTAL -> ScreenLayoutOptions.HORIZONTAL
            ScreenArrangement.HYBRID -> ScreenLayoutOptions.HYBRID
        }
        val gap = if (useLayoutScreenRectangles) 0 else screenGapPx
        val slotCount = 2
        val horizontal = screenArrangement == ScreenArrangement.HORIZONTAL
        val slotWidth = if (horizontal) (regionWidth - gap * (slotCount - 1)).toFloat() / slotCount
        else regionWidth.toFloat()
        val slotHeight = if (horizontal) regionHeight.toFloat()
        else (regionHeight - gap * (slotCount - 1)).toFloat() / slotCount
        val stretchRatio = if (screenRotation == ScreenRotation.DEG_90 ||
            screenRotation == ScreenRotation.DEG_270
        ) {
            slotHeight / slotWidth.coerceAtLeast(1f)
        } else {
            slotWidth / slotHeight.coerceAtLeast(1f)
        } / (256f / 192f)

        NativeBridge.setupScreenLayout(
            width = regionWidth,
            height = regionHeight,
            layout = nativeArrangement,
            rotation = nativeRotation,
            sizing = nativeSizing,
            gapPx = gap,
            integerScale = integerScreenScale,
            swapScreens = swapScreens,
            topAspect = screenAspectMultiplier(topScreenAspect, stretchRatio),
            bottomAspect = screenAspectMultiplier(bottomScreenAspect, stretchRatio),
        )
        controls.setScreenLayoutOrigin(originX, originY)
        if (useLayoutScreenRectangles) {
            val viewWidth = viewW.toFloat().coerceAtLeast(1f)
            val viewHeight = viewH.toFloat().coerceAtLeast(1f)
            NativeBridge.setScreenRects(
                top.left / viewWidth,
                top.top / viewHeight,
                top.right / viewWidth,
                top.bottom / viewHeight,
                bottom.left / viewWidth,
                bottom.top / viewHeight,
                bottom.right / viewWidth,
                bottom.bottom / viewHeight,
            )
        } else {
            val transforms = checkNotNull(NativeBridge.getScreenTransforms()) {
                "ScreenLayout no devolvió transformaciones después de Setup"
            }
            val transformCount = transforms[0].toInt()
            for (index in 0 until transformCount) {
                val matrixOffset = 1 + index * 7 + 1
                transforms[matrixOffset + 4] += originX
                transforms[matrixOffset + 5] += originY
            }
            NativeBridge.setScreenTransforms(transforms)
        }
        glView.requestRender()
        onLayoutComputed?.invoke(output)
    }

    private fun screenAspectMultiplier(aspect: ScreenAspect, stretchRatio: Float): Float = when (aspect) {
        ScreenAspect.NATIVE -> 1f
        ScreenAspect.RATIO_5_3 -> 1.25f
        ScreenAspect.RATIO_16_9 -> 4f / 3f
        ScreenAspect.RATIO_21_9 -> 1.75f
        ScreenAspect.STRETCH -> stretchRatio.coerceIn(0.25f, 4f)
    }

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (!gameActive) return super.dispatchTouchEvent(ev)
        return controls.handleTouchEvent(ev)
    }

    private tailrec fun findActivity(ctx: Context): Activity? = when (ctx) {
        is Activity -> ctx
        is ContextWrapper -> findActivity(ctx.baseContext)
        else -> null
    }
}
