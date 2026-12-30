package com.penguinds.emu.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DsMultiplayerCatalogTest {

    @Test
    fun knownGamesReturnAccurateMultiCardAndDownloadPlayLimits() {
        val mkds = DsMultiplayerCatalog.lookup("AMCE")
        assertTrue(mkds.isKnown)
        assertEquals(8, mkds.multiCardMaxPlayers)
        assertEquals(8, mkds.downloadPlayMaxPlayers)

        val nsmb = DsMultiplayerCatalog.lookup("a2dp")
        assertTrue(nsmb.isKnown)
        assertEquals(4, nsmb.multiCardMaxPlayers)
        assertEquals(4, nsmb.downloadPlayMaxPlayers)

        val marioParty = DsMultiplayerCatalog.lookup("A8TE")
        assertTrue(marioParty.isKnown)
        assertEquals(4, marioParty.multiCardMaxPlayers)
        assertEquals(4, marioParty.downloadPlayMaxPlayers)

        val dkr = DsMultiplayerCatalog.lookup("ADKE")
        assertTrue(dkr.isKnown)
        assertEquals(8, dkr.multiCardMaxPlayers)
        assertEquals(8, dkr.downloadPlayMaxPlayers)

        val kirbyUltra = DsMultiplayerCatalog.lookup("YKWE")
        assertTrue(kirbyUltra.isKnown)
        assertEquals(4, kirbyUltra.multiCardMaxPlayers)
        assertEquals(4, kirbyUltra.downloadPlayMaxPlayers)

        val kirbySqueak = DsMultiplayerCatalog.lookup("AKQE")
        assertTrue(kirbySqueak.isKnown)
        assertEquals(4, kirbySqueak.multiCardMaxPlayers)
        assertEquals(4, kirbySqueak.downloadPlayMaxPlayers)

        val advanceWars = DsMultiplayerCatalog.lookup("AWRE")
        assertTrue(advanceWars.isKnown)
        assertEquals(8, advanceWars.multiCardMaxPlayers)
        assertEquals(8, advanceWars.downloadPlayMaxPlayers)

        val olympicWinter = DsMultiplayerCatalog.lookup("COLP")
        assertTrue(olympicWinter.isKnown)
        assertEquals(4, olympicWinter.multiCardMaxPlayers)
        assertEquals(4, olympicWinter.downloadPlayMaxPlayers)

        val sonicColors = DsMultiplayerCatalog.lookup("BXSE")
        assertTrue(sonicColors.isKnown)
        assertEquals(2, sonicColors.multiCardMaxPlayers)
        assertEquals(2, sonicColors.downloadPlayMaxPlayers)

        val sonicRacing = DsMultiplayerCatalog.lookup("CS3P")
        assertTrue(sonicRacing.isKnown)
        assertEquals(4, sonicRacing.multiCardMaxPlayers)
        assertEquals(2, sonicRacing.downloadPlayMaxPlayers)

        val sonicRushAdv = DsMultiplayerCatalog.lookup("A3YP")
        assertTrue(sonicRushAdv.isKnown)
        assertEquals(2, sonicRushAdv.multiCardMaxPlayers)
        assertEquals(2, sonicRushAdv.downloadPlayMaxPlayers)

        val khDays = DsMultiplayerCatalog.lookup("YKGP")
        assertTrue(khDays.isKnown)
        assertEquals(4, khDays.multiCardMaxPlayers)
        assertEquals(0, khDays.downloadPlayMaxPlayers)

        val pokemonPlatinum = DsMultiplayerCatalog.lookup("CPUE")
        assertTrue(pokemonPlatinum.isKnown)
        assertEquals(4, pokemonPlatinum.multiCardMaxPlayers)
        assertEquals(0, pokemonPlatinum.downloadPlayMaxPlayers)
        assertEquals(0, pokemonPlatinum.effectiveHostDownloadPlayPlayers())

        val warioWare = DsMultiplayerCatalog.lookup("AZWE")
        assertTrue(warioWare.isKnown)
        assertEquals(1, warioWare.multiCardMaxPlayers)
        assertEquals(0, warioWare.downloadPlayMaxPlayers)
        assertTrue(warioWare.isSinglePlayerOnly)
        assertFalse(warioWare.supportsMultiCard)
        assertFalse(warioWare.supportsDownloadPlay)

        val nfsMw = DsMultiplayerCatalog.lookup("ANWP")
        assertTrue(nfsMw.isKnown)
        assertEquals(2, nfsMw.multiCardMaxPlayers)
        assertEquals(0, nfsMw.downloadPlayMaxPlayers)
        assertTrue(nfsMw.supportsMultiCard)
        assertFalse(nfsMw.supportsDownloadPlay)
        assertFalse(nfsMw.isSinglePlayerOnly)
        assertTrue(nfsMw.supportsMode(downloadPlay = false))
        assertFalse(nfsMw.supportsMode(downloadPlay = true))
        assertEquals(2, nfsMw.maxPlayersForMode(downloadPlay = false))
        assertEquals(0, nfsMw.maxPlayersForMode(downloadPlay = true))
    }

    @Test
    fun gamesAboveHostCapExposeOriginalLimitAndClampedEffectiveLimit() {
        val tetris = DsMultiplayerCatalog.lookup("ATRE")
        assertTrue(tetris.isKnown)
        assertEquals(10, tetris.multiCardMaxPlayers)
        assertEquals(10, tetris.downloadPlayMaxPlayers)
        assertEquals(8, tetris.effectiveHostMultiCardPlayers())
        assertEquals(8, tetris.effectiveHostDownloadPlayPlayers())

        val brainAge = DsMultiplayerCatalog.lookup("ANDE")
        assertTrue(brainAge.isKnown)
        assertEquals(16, brainAge.multiCardMaxPlayers)
        assertEquals(16, brainAge.downloadPlayMaxPlayers)
        assertEquals(8, brainAge.effectiveHostMultiCardPlayers())
        assertEquals(8, brainAge.effectiveHostDownloadPlayPlayers())
    }

    @Test
    fun unknownOrShortCodesAreMarkedUncatalogedWithoutFabricatingLimits() {
        val unknown = DsMultiplayerCatalog.lookup("ZZZZ")
        assertFalse(unknown.isKnown)
        assertEquals(DsMultiplayerCatalog.MAX_HOST_PLAYERS, unknown.effectiveHostMultiCardPlayers())
        assertEquals(DsMultiplayerCatalog.MAX_HOST_PLAYERS, unknown.effectiveHostDownloadPlayPlayers())

        assertFalse(DsMultiplayerCatalog.lookup("").isKnown)
        assertFalse(DsMultiplayerCatalog.lookup("AB").isKnown)
        assertFalse(DsMultiplayerCatalog.lookup(null).isKnown)
    }
}
