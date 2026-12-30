package com.penguinds.emu.data

import androidx.compose.runtime.Immutable
import org.json.JSONArray
import org.json.JSONObject

@Immutable
data class P2PPlayerSnapshot(
    val id: Int = 0,
    val name: String = "",
    val status: Int = 0, // 0=none, 1=client, 2=host, 3=connecting, 4=disconnected
    val address: String = "",
    val isLocal: Boolean = false,
    val pingMs: Int = 0,
)

@Immutable
data class P2PRoomInfo(
    val address: String = "",
    val name: String = "",
    val players: Int = 0,
    val maxPlayers: Int = 2,
    val status: Int = 0, // 0=idle, 1=playing
)

@Immutable
data class P2PSnapshot(
    val mode: Int = 0, // 0=off, 1=host, 2=join, 3=discover
    val gameAttached: Boolean = false,
    val wmSession: Long = 0L,
    val wmPeers: Int = 0,
    val wmVersion: Int = 0,
    val firmwareBootMask: Int = 0,
    val versionMismatch: Boolean = false,
    val peerBuild: Int = 0,
    val rejectedBuild: Int = 0,
    val rejectedCount: Int = 0,
    val mac: String = "",
    val sentPackets: Long = 0L,
    val receivedPackets: Long = 0L,
    val replies: Long = 0L,
    val error: String = "",
    val players: List<P2PPlayerSnapshot> = emptyList(),
    val rooms: List<P2PRoomInfo> = emptyList(),
) {
    val isRoomActive: Boolean get() = mode == 1 || mode == 2
    val isHost: Boolean get() = mode == 1
    val isClient: Boolean get() = mode == 2
    val isDiscovering: Boolean get() = mode == 3
}

object P2PJsonParser {
    fun parseSnapshot(raw: String): P2PSnapshot = parseSnapshotOrNull(raw) ?: P2PSnapshot()

    fun parseSnapshotOrNull(raw: String): P2PSnapshot? {
        if (raw.isBlank()) return null
        return runCatching {
        val o = JSONObject(raw)
        val playersArr = o.optJSONArray("players") ?: JSONArray()
        val players = buildList {
            for (i in 0 until playersArr.length()) {
                val p = playersArr.optJSONObject(i) ?: continue
                add(
                    P2PPlayerSnapshot(
                        id = p.optInt("id", i),
                        name = p.optString("name", ""),
                        status = p.optInt("status", 0),
                        address = p.optString("address", "").ifBlank { p.optString("ip", "") },
                        isLocal = p.optBoolean("local", false),
                        pingMs = p.optInt("ping", 0),
                    ),
                )
            }
        }
        val roomsArr = o.optJSONArray("rooms") ?: JSONArray()
        val rooms = buildList {
            for (i in 0 until roomsArr.length()) {
                val r = roomsArr.optJSONObject(i) ?: continue
                add(
                    P2PRoomInfo(
                        address = r.optString("address", "").ifBlank { r.optString("ip", "") },
                        name = r.optString("name", ""),
                        players = r.optInt("players", 0),
                        maxPlayers = r.optInt("max", r.optInt("maximum", 2)),
                        status = r.optInt("status", 0),
                    ),
                )
            }
        }
        P2PSnapshot(
            mode = o.optInt("mode", 0),
            gameAttached = o.optBoolean("game", false),
            wmSession = o.optLong("wm_session", 0L),
            wmPeers = o.optInt("wm_peers", 0),
            wmVersion = o.optInt("wm_version", 0),
            firmwareBootMask = o.optInt("firmware_boot_mask", 0),
            versionMismatch = o.optBoolean("version_mismatch", false),
            peerBuild = o.optInt("peer_build", 0),
            rejectedBuild = o.optInt("rejected_build", 0),
            rejectedCount = o.optInt("rejected_count", 0),
            mac = o.optString("mac", ""),
            sentPackets = o.optLong("sent", 0L),
            receivedPackets = o.optLong("received", 0L),
            replies = o.optLong("replies", 0L),
            error = o.optString("error", ""),
            players = players,
            rooms = rooms,
        )
    }.getOrNull()
    }
}
