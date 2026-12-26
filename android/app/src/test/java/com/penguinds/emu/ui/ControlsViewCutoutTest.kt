package com.penguinds.emu.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.view.View
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.penguinds.emu.ControlsView
import com.penguinds.emu.data.ControllerSkin
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutCalculator
import com.penguinds.emu.ui.emulator.layout.ControlsLayoutInput
import com.penguinds.emu.ui.emulator.layout.EdgeInsetsPx
import java.io.File
import java.io.FileOutputStream
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(AndroidJUnit4::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35])
class ControlsViewCutoutTest {

    @Test
    fun portraitAndLandscapeScreenZonesStayCompletelyTransparent() {
        for (skin in listOf(ControllerSkin.DARK, ControllerSkin.WHITE)) {
            assertTransparentScreens(
                name = "${skin.name.lowercase()}_portrait",
                skin = skin,
                widthPx = 1080,
                heightPx = 2400,
                density = 3f,
                isLandscape = false,
                sysInsets = EdgeInsetsPx(top = 72, bottom = 0),
            )
            assertTransparentScreens(
                name = "${skin.name.lowercase()}_landscape",
                skin = skin,
                widthPx = 2400,
                heightPx = 1080,
                density = 3f,
                isLandscape = true,
                sysInsets = EdgeInsetsPx(left = 72, bottom = 0),
            )
            assertTransparentScreens(
                name = "${skin.name.lowercase()}_portrait_fullscreen",
                skin = skin,
                widthPx = 1080,
                heightPx = 2400,
                density = 3f,
                isLandscape = false,
                sysInsets = EdgeInsetsPx(),
            )
            assertTransparentScreens(
                name = "${skin.name.lowercase()}_landscape_fullscreen",
                skin = skin,
                widthPx = 2400,
                heightPx = 1080,
                density = 3f,
                isLandscape = true,
                sysInsets = EdgeInsetsPx(),
            )
        }
    }

    private fun assertTransparentScreens(
        name: String,
        skin: ControllerSkin,
        widthPx: Int,
        heightPx: Int,
        density: Float,
        isLandscape: Boolean,
        sysInsets: EdgeInsetsPx,
    ) {
        val context = RuntimeEnvironment.getApplication()
        val layout = ControlsLayoutCalculator.compute(
            ControlsLayoutInput(
                windowWidthPx = widthPx,
                windowHeightPx = heightPx,
                density = density,
                safeSystemInsetsPx = sysInsets,
                isLandscape = isLandscape,
            ),
        )
        val view = ControlsView(context)
        view.setSkin(skin)
        view.setOpacity(1.0f)
        view.applyLayout(layout)
        view.measure(
            View.MeasureSpec.makeMeasureSpec(widthPx, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(heightPx, View.MeasureSpec.EXACTLY),
        )
        view.layout(0, 0, widthPx, heightPx)

        val overlayBitmap = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888)
        view.draw(Canvas(overlayBitmap))

        val insetPx = 8
        for ((label, rect) in listOf("top" to layout.topScreenPx, "bottom" to layout.bottomScreenPx)) {
            val samples = listOf(
                rect.centerX.toInt() to rect.centerY.toInt(),
                (rect.left + insetPx).toInt() to (rect.top + insetPx).toInt(),
                (rect.right - insetPx).toInt() to (rect.top + insetPx).toInt(),
                (rect.left + insetPx).toInt() to (rect.bottom - insetPx).toInt(),
                (rect.right - insetPx).toInt() to (rect.bottom - insetPx).toInt(),
            )
            for ((sx, sy) in samples) {
                assertEquals(
                    "[$name] Skin covered $label screen at ($sx, $sy)",
                    0,
                    Color.alpha(overlayBitmap.getPixel(sx, sy)),
                )
            }
        }

        assertTrue(Color.alpha(overlayBitmap.getPixel(4, layout.topScreenPx.centerY.toInt())) == 255)
        if (isLandscape) {
            val gapX = ((layout.topScreenPx.right + layout.bottomScreenPx.left) * 0.5f).toInt()
            assertEquals(255, Color.alpha(overlayBitmap.getPixel(gapX, layout.bottomScreenPx.centerY.toInt())))
        } else {
            val gapY = ((layout.topScreenPx.bottom + layout.bottomScreenPx.top) * 0.5f).toInt()
            assertEquals(255, Color.alpha(overlayBitmap.getPixel(layout.topScreenPx.centerX.toInt(), gapY)))
        }
        overlayBitmap.recycle()

        val previewDir = File("C:/Users/Admin/.gemini/antigravity/brain/92f7d751-0fc3-48a7-ae11-98ed366f0958/scratch")
        previewDir.mkdirs()
        if (previewDir.exists()) {
            val composed = Bitmap.createBitmap(widthPx, heightPx, Bitmap.Config.ARGB_8888)
            val c = Canvas(composed)
            c.drawColor(Color.BLACK)
            c.drawRect(
                layout.topScreenPx.left, layout.topScreenPx.top,
                layout.topScreenPx.right, layout.topScreenPx.bottom,
                Paint().apply { color = Color.parseColor("#E67E22") },
            )
            c.drawRect(
                layout.bottomScreenPx.left, layout.bottomScreenPx.top,
                layout.bottomScreenPx.right, layout.bottomScreenPx.bottom,
                Paint().apply { color = Color.parseColor("#2980B9") },
            )
            view.draw(c)
            FileOutputStream(File(previewDir, "cutout_verified_$name.png")).use {
                composed.compress(Bitmap.CompressFormat.PNG, 100, it)
            }
            composed.recycle()
        }
    }
}
