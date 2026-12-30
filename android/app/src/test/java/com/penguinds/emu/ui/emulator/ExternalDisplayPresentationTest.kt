package com.penguinds.emu.ui.emulator

import android.view.Display
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ExternalDisplayPresentationTest {

    @Test
    fun acceptsValidPublicActiveSecondaryDisplay() {
        assertTrue(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = true,
                state = Display.STATE_ON,
                flags = Display.FLAG_PRESENTATION,
                displayId = 2,
            ),
        )
    }

    @Test
    fun rejectsDefaultInvalidOffOrPrivateDisplays() {
        assertFalse(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = true,
                state = Display.STATE_ON,
                flags = Display.FLAG_PRESENTATION,
                displayId = Display.DEFAULT_DISPLAY,
            ),
        )
        assertFalse(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = false,
                state = Display.STATE_ON,
                flags = Display.FLAG_PRESENTATION,
                displayId = 2,
            ),
        )
        assertFalse(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = true,
                state = Display.STATE_OFF,
                flags = Display.FLAG_PRESENTATION,
                displayId = 2,
            ),
        )
        assertFalse(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = true,
                state = Display.STATE_UNKNOWN,
                flags = Display.FLAG_PRESENTATION,
                displayId = 2,
            ),
        )
        assertFalse(
            ExternalDisplayPresentation.isUsableExternalDisplay(
                isValid = true,
                state = Display.STATE_ON,
                flags = Display.FLAG_PRESENTATION or Display.FLAG_PRIVATE,
                displayId = 2,
            ),
        )
    }
}
