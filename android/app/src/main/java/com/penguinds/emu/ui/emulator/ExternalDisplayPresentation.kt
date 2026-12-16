package com.penguinds.emu.ui.emulator

import android.app.Presentation
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Color
import android.hardware.display.DisplayManager
import android.view.Display
import android.view.ViewGroup
import android.widget.ImageView

internal class ExternalDisplayPresentation(
    context: Context,
    display: Display,
) : Presentation(context, display) {
    private lateinit var screen: ImageView
    private lateinit var bitmap: Bitmap

    override fun onCreate(savedInstanceState: android.os.Bundle?) {
        super.onCreate(savedInstanceState)
        bitmap = Bitmap.createBitmap(SCREEN_WIDTH, SCREEN_HEIGHT, Bitmap.Config.ARGB_8888)
        screen = ImageView(context).apply {
            setBackgroundColor(Color.BLACK)
            scaleType = ImageView.ScaleType.FIT_CENTER
            setImageBitmap(bitmap)
        }
        setContentView(
            screen,
            ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT,
            ),
        )
    }

    fun updateFrame(pixels: IntArray) {
        if (!::screen.isInitialized || pixels.size != SCREEN_WIDTH * SCREEN_HEIGHT) return
        bitmap.setPixels(pixels, 0, SCREEN_WIDTH, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT)
        screen.invalidate()
    }

    companion object {
        private const val SCREEN_WIDTH = 256
        private const val SCREEN_HEIGHT = 384
    }
}
