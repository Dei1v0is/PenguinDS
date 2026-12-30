package com.penguinds.emu.ui.emulator

import android.app.Presentation
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Color
import android.util.Log
import android.view.Display
import android.view.ViewGroup
import android.widget.ImageView

internal class ExternalDisplayPresentation(
    context: Context,
    display: Display,
) : Presentation(context, display) {
    private var screen: ImageView? = null
    private var bitmap: Bitmap? = null

    override fun onCreate(savedInstanceState: android.os.Bundle?) {
        super.onCreate(savedInstanceState)
        val createdBitmap = ensureBitmap()
        val imageView = ImageView(context).apply {
            setBackgroundColor(Color.BLACK)
            scaleType = ImageView.ScaleType.FIT_CENTER
            if (createdBitmap != null) {
                setImageBitmap(createdBitmap)
            }
        }
        screen = imageView
        setContentView(
            imageView,
            ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT,
            ),
        )
    }

    override fun onStart() {
        super.onStart()
        val imageView = screen ?: return
        val activeBitmap = ensureBitmap() ?: return
        runCatching { imageView.setImageBitmap(activeBitmap) }
    }

    override fun onStop() {
        screen?.setImageBitmap(null)
        val activeBitmap = bitmap
        bitmap = null
        if (activeBitmap != null && !activeBitmap.isRecycled) {
            runCatching { activeBitmap.recycle() }
        }
        super.onStop()
    }

    fun updateFrame(pixels: IntArray): Boolean {
        if (!isShowing || pixels.size != SCREEN_WIDTH * SCREEN_HEIGHT) return false
        val imageView = screen ?: return false
        val activeBitmap = ensureBitmap() ?: return false
        if (activeBitmap.isRecycled) return false
        return try {
            activeBitmap.setPixels(pixels, 0, SCREEN_WIDTH, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT)
            imageView.setImageBitmap(activeBitmap)
            imageView.invalidate()
            true
        } catch (error: RuntimeException) {
            Log.w(TAG, "Unable to update external display frame", error)
            false
        }
    }

    fun safeDismiss() {
        runCatching {
            screen?.setImageBitmap(null)
            if (isShowing) {
                dismiss()
            }
        }.onFailure { error ->
            Log.w(TAG, "Unable to dismiss external display presentation", error)
        }
        val activeBitmap = bitmap
        bitmap = null
        if (activeBitmap != null && !activeBitmap.isRecycled) {
            runCatching { activeBitmap.recycle() }
        }
    }

    private fun ensureBitmap(): Bitmap? {
        val existing = bitmap
        if (existing != null && !existing.isRecycled) return existing
        val created = try {
            Bitmap.createBitmap(SCREEN_WIDTH, SCREEN_HEIGHT, Bitmap.Config.ARGB_8888)
        } catch (error: OutOfMemoryError) {
            Log.w(TAG, "Unable to allocate external display bitmap", error)
            null
        } catch (error: RuntimeException) {
            Log.w(TAG, "Unable to allocate external display bitmap", error)
            null
        }
        bitmap = created
        return created
    }

    companion object {
        private const val TAG = "PenguinDS"
        private const val SCREEN_WIDTH = 256
        private const val SCREEN_HEIGHT = 384

        fun isUsableExternalDisplay(
            isValid: Boolean,
            state: Int,
            flags: Int,
            displayId: Int,
        ): Boolean {
            if (!isValid || displayId == Display.DEFAULT_DISPLAY) return false
            if (state == Display.STATE_OFF || state == Display.STATE_UNKNOWN) return false
            if ((flags and Display.FLAG_PRIVATE) != 0) return false
            return true
        }
    }
}
