package com.penguinds.emu.ui.emulator.input

import com.penguinds.emu.Buttons
import com.penguinds.emu.ui.emulator.layout.LayoutRect
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.min

/**
 * Calcula la dirección de la cruceta (8 direcciones por ángulo + zona muerta central ~15%).
 * Inspirado en el comportamiento direccional de melonDS Android (GPLv3).
 */
object DpadInputHandler {

    const val DEADZONE_RATIO = 0.15f

    fun computeDirectionMask(x: Float, y: Float, dpadRect: LayoutRect): Int {
        val half = min(dpadRect.width, dpadRect.height) * 0.5f
        if (half <= 0f) return 0

        val dx = x - dpadRect.centerX
        val dy = y - dpadRect.centerY
        val dist = hypot(dx, dy)
        if (dist <= half * DEADZONE_RATIO) return 0

        val deg = Math.toDegrees(atan2(dy.toDouble(), dx.toDouble())).toFloat()
        return when {
            deg >= -22.5f && deg < 22.5f -> Buttons.RIGHT
            deg >= 22.5f && deg < 67.5f -> Buttons.RIGHT or Buttons.DOWN
            deg >= 67.5f && deg < 112.5f -> Buttons.DOWN
            deg >= 112.5f && deg < 157.5f -> Buttons.LEFT or Buttons.DOWN
            deg >= 157.5f || deg < -157.5f -> Buttons.LEFT
            deg >= -157.5f && deg < -112.5f -> Buttons.LEFT or Buttons.UP
            deg >= -112.5f && deg < -67.5f -> Buttons.UP
            else -> Buttons.RIGHT or Buttons.UP
        }
    }
}
