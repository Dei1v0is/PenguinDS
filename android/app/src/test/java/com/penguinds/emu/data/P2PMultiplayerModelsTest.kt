package com.penguinds.emu.data

import androidx.test.ext.junit.runners.AndroidJUnit4
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class P2PMultiplayerModelsTest {
    @Test
    fun parseHostSnapshotReadsPlayersAndStats() {
        val json = """
            {
              "mode": 1,
              "game": true,
              "wm_session": 7,
              "wm_peers": 2,
              "wm_version": 6,
              "firmware_boot_mask": 1,
              "version_mismatch": false,
              "peer_build": 1,
              "rejected_build": 0,
              "rejected_count": 0,
              "mac": "02:09:BF:11:22:33",
              "sent": 420,
              "received": 390,
              "replies": 180,
              "error": "",
              "players": [
                {"id": 0, "name": "HostPhone", "status": 2, "address": "192.168.43.1", "local": true, "ping": 0},
                {"id": 1, "name": "GuestPhone", "status": 1, "address": "192.168.43.25", "local": false, "ping": 4}
              ],
              "rooms": []
            }
        """.trimIndent()

        val snap = P2PJsonParser.parseSnapshot(json)
        assertTrue(snap.isHost)
        assertTrue(snap.isRoomActive)
        assertFalse(snap.isClient)
        assertTrue(snap.gameAttached)
        assertEquals("02:09:BF:11:22:33", snap.mac)
        assertEquals(420L, snap.sentPackets)
        assertEquals(390L, snap.receivedPackets)
        assertEquals(2, snap.players.size)
        assertTrue(snap.players[0].isLocal)
        assertEquals(4, snap.players[1].pingMs)
    }

    @Test
    fun parseDiscoverySnapshotReadsRooms() {
        val json = """
            {
              "mode": 3,
              "game": false,
              "players": [],
              "rooms": [
                {"address": "192.168.43.1", "name": "MarioRoom", "players": 1, "max": 8, "status": 0}
              ],
              "error": ""
            }
        """.trimIndent()

        val snap = P2PJsonParser.parseSnapshot(json)
        assertTrue(snap.isDiscovering)
        assertFalse(snap.isRoomActive)
        assertEquals(1, snap.rooms.size)
        assertEquals("192.168.43.1", snap.rooms[0].address)
        assertEquals("MarioRoom", snap.rooms[0].name)
        assertEquals(8, snap.rooms[0].maxPlayers)
    }

    @Test
    fun parseVersionMismatchAndMalformedJsonAreSafe() {
        val mismatch = P2PJsonParser.parseSnapshot("""{"mode":0,"version_mismatch":true,"peer_build":2,"error":"Mismatch"}""")
        assertTrue(mismatch.versionMismatch)
        assertEquals(2, mismatch.peerBuild)
        assertEquals("Mismatch", mismatch.error)

        val broken = P2PJsonParser.parseSnapshot("{not-json")
        assertEquals(0, broken.mode)
        assertTrue(broken.players.isEmpty())
        assertTrue(broken.rooms.isEmpty())
    }

    @Test
    fun parseSeedlessSchemaUsesIpAndMaximumKeys() {
        val json = """
            {
              "mode": 3,
              "game": false,
              "players": [
                {"id": 0, "name": "SeedlessHost", "status": 2, "ip": "192.168.43.1", "local": true, "ping": 0}
              ],
              "rooms": [
                {"ip": "192.168.43.1", "name": "SeedlessRoom", "players": 1, "maximum": 4}
              ],
              "error": ""
            }
        """.trimIndent()

        val snap = P2PJsonParser.parseSnapshot(json)
        assertEquals("192.168.43.1", snap.players[0].address)
        assertEquals("192.168.43.1", snap.rooms[0].address)
        assertEquals(4, snap.rooms[0].maxPlayers)
    }
}
