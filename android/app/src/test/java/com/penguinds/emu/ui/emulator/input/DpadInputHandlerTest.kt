package com.penguinds.emu.ui.emulator.input

import com.penguinds.emu.Buttons
import com.penguinds.emu.ui.emulator.layout.LayoutRect
import org.junit.Assert.assertEquals
import org.junit.Test

class DpadInputHandlerTest {

    private val rect = LayoutRect(0f, 0f, 200f, 200f)

    @Test
    fun deadzoneReturnsZero() {
        assertEquals(0, DpadInputHandler.computeDirectionMask(100f, 100f, rect))
        assertEquals(0, DpadInputHandler.computeDirectionMask(110f, 105f, rect))
    }

    @Test
    fun cardinalsAndDiagonalsMatchAngles() {
        assertEquals(Buttons.RIGHT, DpadInputHandler.computeDirectionMask(170f, 100f, rect))
        assertEquals(Buttons.RIGHT or Buttons.DOWN, DpadInputHandler.computeDirectionMask(160f, 160f, rect))
        assertEquals(Buttons.DOWN, DpadInputHandler.computeDirectionMask(100f, 170f, rect))
        assertEquals(Buttons.LEFT or Buttons.DOWN, DpadInputHandler.computeDirectionMask(40f, 160f, rect))
        assertEquals(Buttons.LEFT, DpadInputHandler.computeDirectionMask(30f, 100f, rect))
        assertEquals(Buttons.LEFT or Buttons.UP, DpadInputHandler.computeDirectionMask(40f, 40f, rect))
        assertEquals(Buttons.UP, DpadInputHandler.computeDirectionMask(100f, 30f, rect))
        assertEquals(Buttons.RIGHT or Buttons.UP, DpadInputHandler.computeDirectionMask(160f, 40f, rect))
    }
}
