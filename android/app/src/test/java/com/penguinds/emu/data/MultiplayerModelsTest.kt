package com.penguinds.emu.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

@RunWith(RobolectricTestRunner::class)
@Config(sdk = [35])
class MultiplayerModelsTest {

    @Test
    fun ipv4ValidationAcceptsValidAndRejectsInvalidAddresses() {
        assertTrue(MultiplayerValidation.isValidIpv4("192.168.1.10"))
        assertTrue(MultiplayerValidation.isValidIpv4("10.0.0.1"))
        assertTrue(MultiplayerValidation.isValidIpv4("172.16.254.255"))
        assertFalse(MultiplayerValidation.isValidIpv4(""))
        assertFalse(MultiplayerValidation.isValidIpv4("192.168.1"))
        assertFalse(MultiplayerValidation.isValidIpv4("256.1.1.1"))
        assertFalse(MultiplayerValidation.isValidIpv4("192.168.1.999"))
        assertFalse(MultiplayerValidation.isValidIpv4("abc.def.ghi.jkl"))
    }

    @Test
    fun portValidationAndNormalizationEnforceSafeRange() {
        assertTrue(MultiplayerValidation.isValidPort(7064))
        assertTrue(MultiplayerValidation.isValidPort(1024))
        assertTrue(MultiplayerValidation.isValidPort(65535))
        assertFalse(MultiplayerValidation.isValidPort(0))
        assertFalse(MultiplayerValidation.isValidPort(80))
        assertFalse(MultiplayerValidation.isValidPort(70000))
        assertEquals(7064, MultiplayerStatus.normalizePort(80))
        assertEquals(9000, MultiplayerStatus.normalizePort(9000))
    }

    @Test
    fun maxPlayersNormalizesToSupportedTiersUpTo16() {
        assertEquals(2, MultiplayerStatus.normalizeMaxPlayers(1))
        assertEquals(2, MultiplayerStatus.normalizeMaxPlayers(2))
        assertEquals(4, MultiplayerStatus.normalizeMaxPlayers(3))
        assertEquals(4, MultiplayerStatus.normalizeMaxPlayers(4))
        assertEquals(8, MultiplayerStatus.normalizeMaxPlayers(6))
        assertEquals(8, MultiplayerStatus.normalizeMaxPlayers(8))
        assertEquals(16, MultiplayerStatus.normalizeMaxPlayers(12))
        assertEquals(16, MultiplayerStatus.normalizeMaxPlayers(32))
    }

    @Test
    fun regionCompatibilityDetectsMatchMismatchAndDownloadPlay() {
        assertEquals(
            RegionCompatibility.MATCH,
            MultiplayerValidation.checkCompatibility("AMCE", "AMCE", MultiplayerMode.MULTI_CARD),
        )
        assertEquals(
            RegionCompatibility.DIFFERENT_REGION,
            MultiplayerValidation.checkCompatibility("AMCE", "AMCP", MultiplayerMode.MULTI_CARD),
        )
        assertEquals(
            RegionCompatibility.DIFFERENT_GAME,
            MultiplayerValidation.checkCompatibility("AMCE", "Y7LE", MultiplayerMode.MULTI_CARD),
        )
        assertEquals(
            RegionCompatibility.DOWNLOAD_PLAY,
            MultiplayerValidation.checkCompatibility("AMCE", "", MultiplayerMode.DOWNLOAD_PLAY),
        )
        assertEquals("USA (E)", MultiplayerValidation.regionLabel("AMCE"))
        assertEquals("EUR (P)", MultiplayerValidation.regionLabel("AMCP"))
        assertEquals("JPN (J)", MultiplayerValidation.regionLabel("AMCJ"))
    }

    @Test
    fun statusJsonParsesPlayersRoomsAndCounters() {
        val json = """
            {
              "discovering": true,
              "inSession": true,
              "isHost": true,
              "myId": 0,
              "maxPlayers": 8,
              "port": 7064,
              "mode": 1,
              "recvTimeoutMs": 15,
              "localGameCode": "AMCE",
              "hostGameCode": "AMCE",
              "localMac": "00:09:BF:12:34:56",
              "lastError": 0,
              "txPackets": 120,
              "rxPackets": 95,
              "droppedPackets": 2,
              "players": [
                {"id": 1, "isHost": false, "isLocal": false, "wifiActive": true, "mode": 1, "rttMs": 7, "name": "Invitado", "ip": "192.168.1.25", "mac": "00:09:BF:AA:BB:CC", "gameCode": "AMCE"},
                {"id": 0, "isHost": true, "isLocal": true, "wifiActive": true, "mode": 1, "rttMs": 0, "name": "Host", "ip": "", "mac": "00:09:BF:12:34:56", "gameCode": "AMCE"}
              ],
              "rooms": [
                {"hostIp": "192.168.1.10", "port": 7064, "sessionName": "Host · Mario Kart", "gameCode": "AMCE", "numPlayers": 2, "maxPlayers": 8, "mode": 1, "playing": true}
              ]
            }
        """.trimIndent()

        val status = MultiplayerStatus.fromNativeJson(
            json = json,
            wifiConnected = true,
            localIp = "192.168.1.10",
            broadcastIp = "192.168.1.255",
        )
        assertTrue(status.discovering)
        assertTrue(status.inSession)
        assertTrue(status.isHost)
        assertEquals(8, status.maxPlayers)
        assertEquals(2, status.players.size)
        assertEquals(0, status.players.first().id)
        assertEquals(7, status.players[1].rttMs)
        assertEquals(1, status.rooms.size)
        assertEquals("AMCE", status.rooms.first().gameCode)
        assertEquals(120L, status.txPackets)
        assertEquals(95L, status.rxPackets)
        assertEquals(2L, status.droppedPackets)
    }

    @Test
    fun macSeedDerivationUsesNintendoOuiAndAvoidsDefault() {
        val defaultDerived = MultiplayerValidation.formatMacFromSeed(0x112233)
        assertTrue(defaultDerived.startsWith("00:09:BF:"))
        assertFalse(defaultDerived == "00:09:BF:11:22:33")
    }

    @Test
    fun networkDiagnosticsClassifyBandSignalAndLatency() {
        assertEquals("2.4 GHz", MultiplayerValidation.bandLabelFromFrequency(2437))
        assertEquals("5 GHz", MultiplayerValidation.bandLabelFromFrequency(5240))
        assertEquals("6 GHz", MultiplayerValidation.bandLabelFromFrequency(6115))
        assertEquals("", MultiplayerValidation.bandLabelFromFrequency(0))

        assertTrue(MultiplayerValidation.isWeakSignal(-80))
        assertTrue(MultiplayerValidation.isWeakSignal(-73))
        assertFalse(MultiplayerValidation.isWeakSignal(-65))
        assertFalse(MultiplayerValidation.isWeakSignal(0))

        assertTrue(MultiplayerValidation.isHighLatency(25, 2))
        assertTrue(MultiplayerValidation.isHighLatency(5, 18))
        assertFalse(MultiplayerValidation.isHighLatency(6, 4))

        val json = """
            {
              "inSession": true,
              "players": [
                {"id": 1, "isHost": false, "isLocal": false, "wifiActive": true, "mode": 1, "rttMs": 8, "jitterMs": 3, "name": "P2", "ip": "192.168.0.2", "mac": "00:09:BF:AA:BB:CC", "gameCode": "AMCP"}
              ]
            }
        """.trimIndent()
        val parsed = MultiplayerStatus.fromNativeJson(
            json = json,
            wifiConnected = true,
            localIp = "192.168.0.10",
            broadcastIp = "192.168.0.255",
            wifiHasInternet = false,
            wifiIsHotspot = false,
            wifiFrequencyMhz = 5240,
            wifiRssiDbm = -78,
            wifiLinkSpeedMbps = 117,
        )
        assertEquals("5 GHz", parsed.wifiBandLabel)
        assertFalse(parsed.wifiHasInternet)
        assertEquals(-78, parsed.wifiRssiDbm)
        assertEquals(3, parsed.players.first().jitterMs)
    }

    @Test
    fun linkQualityUsesRssiAndPeerTelemetryFallbackForHotspot() {
        val local = MultiplayerPlayer(
            id = 0, name = "Host", ip = "192.168.43.1", mac = "", gameCode = "AMCE",
            isHost = true, isLocal = true, wifiActive = true, mode = MultiplayerMode.AUTO,
            rttMs = 0, jitterMs = 0,
        )
        val remote = local.copy(
            id = 1, name = "P2", isHost = false, isLocal = false, rttMs = 8, jitterMs = 3,
        )
        assertEquals(Pair(8, 3), MultiplayerValidation.worstPeerLatency(listOf(local, remote)))
        assertEquals(MultiplayerLinkQuality.GOOD, MultiplayerValidation.latencyQuality(8, 3))
        assertEquals(MultiplayerLinkQuality.FAIR, MultiplayerValidation.latencyQuality(12, 7))
        assertEquals(MultiplayerLinkQuality.WEAK, MultiplayerValidation.latencyQuality(25, 3))
        assertEquals(MultiplayerLinkQuality.WEAK, MultiplayerValidation.latencyQuality(6, 18))
        assertEquals(MultiplayerLinkQuality.UNKNOWN, MultiplayerValidation.latencyQuality(-1, -1))

        // Hotspot: RSSI 0 no debe dejar el indicador muerto si hay telemetria de pares.
        assertEquals(
            MultiplayerLinkQuality.GOOD,
            MultiplayerValidation.combinedLinkQuality(0, listOf(local, remote)),
        )
        assertEquals(
            MultiplayerLinkQuality.WEAK,
            MultiplayerValidation.combinedLinkQuality(0, listOf(local, remote.copy(rttMs = 35))),
        )
        // Wi-Fi normal: se queda con la peor calidad entre RSSI y latencia.
        assertEquals(
            MultiplayerLinkQuality.WEAK,
            MultiplayerValidation.combinedLinkQuality(-84, listOf(local, remote)),
        )
        assertEquals(
            MultiplayerLinkQuality.WEAK,
            MultiplayerValidation.combinedLinkQuality(-55, listOf(local, remote.copy(jitterMs = 20))),
        )
        assertEquals(
            MultiplayerLinkQuality.GOOD,
            MultiplayerValidation.combinedLinkQuality(-55, listOf(local, remote)),
        )
        assertEquals(
            MultiplayerLinkQuality.UNKNOWN,
            MultiplayerValidation.combinedLinkQuality(0, emptyList()),
        )
    }
}
