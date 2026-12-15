package com.penguinds.emu.ui.emulator.layout

internal object TouchScreenCoordinates {
    data class Point(val x: Float, val y: Float)

    fun map(x: Float, y: Float, rect: LayoutRect, clamp: Boolean): Point? {
        if (rect.width <= 0f || rect.height <= 0f) return null
        if (!clamp && !rect.contains(x, y)) return null

        val localX = (x - rect.left).coerceIn(0f, rect.width)
        val localY = (y - rect.top).coerceIn(0f, rect.height)
        return Point(
            x = (localX / rect.width * 256f).coerceIn(0f, 255f),
            y = (localY / rect.height * 192f).coerceIn(0f, 191f),
        )
    }
}
