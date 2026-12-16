package com.penguinds.emu.ui.navigation

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class PenguinDSRoutesTest {
    @Test
    fun shortcutResumeRouteEncodesRomArgumentsAndResumeFlag() {
        val uri = "content://com.android.externalstorage/tree/primary%3AROMs/game.nds"
        val fileName = "game.nds"
        val route = PenguinDSRoutes.emulator(uri, fileName, resumeLatestState = true)
        val encodedArgs = route.removePrefix("emulator/").substringBefore('?').split('/')

        assertTrue(route.endsWith("?resumeLatestState=true"))
        assertEquals(uri, PenguinDSRoutes.decodeArg(encodedArgs[0]))
        assertEquals(fileName, PenguinDSRoutes.decodeArg(encodedArgs[1]))
    }
}
