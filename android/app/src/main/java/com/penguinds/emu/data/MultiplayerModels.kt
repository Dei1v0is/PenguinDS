package com.penguinds.emu.data

import androidx.compose.runtime.Immutable
import org.json.JSONObject

enum class MultiplayerMode(val nativeCode: Int) {
    AUTO(0),
    MULTI_CARD(1),
    DOWNLOAD_PLAY(2),
    ;

    companion object {
        fun fromNative(code: Int): MultiplayerMode =
            entries.firstOrNull { it.nativeCode == code } ?: AUTO
    }
}

enum class MultiplayerLatencyPreset(val recvTimeoutMs: Int) {
    LOW(8),
    BALANCED(15),
    STABLE(25),
    ;

    companion object {
        fun fromTimeout(timeoutMs: Int): MultiplayerLatencyPreset = when {
            timeoutMs <= 10 -> LOW
            timeoutMs >= 20 -> STABLE
            else -> BALANCED
        }
    }
}

enum class MultiplayerError(val nativeCode: Int) {
    NONE(0),
    INVALID_ARGS(1),
    SOCKET_FAILED(2),
    BIND_FAILED(3),
    ALREADY_ACTIVE(4),
    TIMEOUT(5),
    ROOM_FULL(6),
    VERSION_MISMATCH(7),
    REJECTED(8),
    HOST_DISCONNECTED(9),
    NO_WIFI(100),
    INVALID_IP(101),
    INVALID_PORT(102),
    ;

    companion object {
        fun fromNative(code: Int): MultiplayerError =
            entries.firstOrNull { it.nativeCode == code } ?: REJECTED
    }
}

enum class RegionCompatibility {
    UNKNOWN,
    MATCH,
    DOWNLOAD_PLAY,
    DIFFERENT_REGION,
    DIFFERENT_GAME,
}

enum class MultiplayerLinkQuality {
    UNKNOWN,
    GOOD,
    FAIR,
    WEAK,
}

@Immutable
data class MultiplayerPlayer(
    val id: Int,
    val name: String,
    val ip: String,
    val mac: String,
    val gameCode: String,
    val isHost: Boolean,
    val isLocal: Boolean,
    val wifiActive: Boolean,
    val mode: MultiplayerMode,
    val rttMs: Int,
    val jitterMs: Int = -1,
)

@Immutable
data class DiscoveredRoom(
    val hostIp: String,
    val port: Int,
    val sessionName: String,
    val gameCode: String,
    val numPlayers: Int,
    val maxPlayers: Int,
    val mode: MultiplayerMode,
    val playing: Boolean,
)

@Immutable
data class MultiplayerStatus(
    val discovering: Boolean = false,
    val inSession: Boolean = false,
    val isHost: Boolean = false,
    val myId: Int = -1,
    val maxPlayers: Int = 4,
    val port: Int = DEFAULT_PORT,
    val mode: MultiplayerMode = MultiplayerMode.AUTO,
    val recvTimeoutMs: Int = MultiplayerLatencyPreset.BALANCED.recvTimeoutMs,
    val localGameCode: String = "",
    val hostGameCode: String = "",
    val localMac: String = "",
    val localIp: String = "",
    val broadcastIp: String = "",
    val wifiConnected: Boolean = false,
    val wifiHasInternet: Boolean = true,
    val wifiIsHotspot: Boolean = false,
    val wifiFrequencyMhz: Int = 0,
    val wifiBandLabel: String = "",
    val wifiRssiDbm: Int = 0,
    val wifiLinkSpeedMbps: Int = 0,
    val lastError: MultiplayerError = MultiplayerError.NONE,
    val txPackets: Long = 0L,
    val rxPackets: Long = 0L,
    val droppedPackets: Long = 0L,
    val players: List<MultiplayerPlayer> = emptyList(),
    val rooms: List<DiscoveredRoom> = emptyList(),
) {
    companion object {
        const val DEFAULT_PORT = 7064
        const val DISCOVERY_PORT = 7063
        const val MIN_PORT = 1024
        const val MAX_PORT = 65535
        val PLAYER_LIMIT_OPTIONS = listOf(2, 4, 8, 16)

        fun normalizeMaxPlayers(value: Int): Int = when {
            value <= 2 -> 2
            value <= 4 -> 4
            value <= 8 -> 8
            else -> 16
        }

        fun normalizePort(port: Int): Int =
            if (port in MIN_PORT..MAX_PORT) port else DEFAULT_PORT

        fun fromNativeJson(
            json: String,
            wifiConnected: Boolean = false,
            localIp: String = "",
            broadcastIp: String = "",
            wifiHasInternet: Boolean = true,
            wifiIsHotspot: Boolean = false,
            wifiFrequencyMhz: Int = 0,
            wifiRssiDbm: Int = 0,
            wifiLinkSpeedMbps: Int = 0,
        ): MultiplayerStatus {
            val bandLabel = MultiplayerValidation.bandLabelFromFrequency(wifiFrequencyMhz)
            if (json.isBlank()) {
                return MultiplayerStatus(
                    wifiConnected = wifiConnected,
                    wifiHasInternet = wifiHasInternet,
                    wifiIsHotspot = wifiIsHotspot,
                    wifiFrequencyMhz = wifiFrequencyMhz,
                    wifiBandLabel = bandLabel,
                    wifiRssiDbm = wifiRssiDbm,
                    wifiLinkSpeedMbps = wifiLinkSpeedMbps,
                    localIp = localIp,
                    broadcastIp = broadcastIp,
                )
            }
            return runCatching {
                val obj = JSONObject(json)
                val playersArr = obj.optJSONArray("players")
                val players = buildList {
                    if (playersArr != null) {
                        for (i in 0 until playersArr.length()) {
                            val p = playersArr.optJSONObject(i) ?: continue
                            add(
                                MultiplayerPlayer(
                                    id = p.optInt("id", i),
                                    name = p.optString("name", "Player"),
                                    ip = p.optString("ip", ""),
                                    mac = p.optString("mac", ""),
                                    gameCode = p.optString("gameCode", ""),
                                    isHost = p.optBoolean("isHost", false),
                                    isLocal = p.optBoolean("isLocal", false),
                                    wifiActive = p.optBoolean("wifiActive", false),
                                    mode = MultiplayerMode.fromNative(p.optInt("mode", 0)),
                                    rttMs = p.optInt("rttMs", -1),
                                    jitterMs = p.optInt("jitterMs", -1),
                                ),
                            )
                        }
                    }
                }
                val roomsArr = obj.optJSONArray("rooms")
                val rooms = buildList {
                    if (roomsArr != null) {
                        for (i in 0 until roomsArr.length()) {
                            val r = roomsArr.optJSONObject(i) ?: continue
                            add(
                                DiscoveredRoom(
                                    hostIp = r.optString("hostIp", ""),
                                    port = r.optInt("port", DEFAULT_PORT),
                                    sessionName = r.optString("sessionName", "PenguinDS"),
                                    gameCode = r.optString("gameCode", ""),
                                    numPlayers = r.optInt("numPlayers", 0),
                                    maxPlayers = r.optInt("maxPlayers", 4),
                                    mode = MultiplayerMode.fromNative(r.optInt("mode", 0)),
                                    playing = r.optBoolean("playing", false),
                                ),
                            )
                        }
                    }
                }
                MultiplayerStatus(
                    discovering = obj.optBoolean("discovering", false),
                    inSession = obj.optBoolean("inSession", false),
                    isHost = obj.optBoolean("isHost", false),
                    myId = obj.optInt("myId", -1),
                    maxPlayers = normalizeMaxPlayers(obj.optInt("maxPlayers", 4)),
                    port = normalizePort(obj.optInt("port", DEFAULT_PORT)),
                    mode = MultiplayerMode.fromNative(obj.optInt("mode", 0)),
                    recvTimeoutMs = obj.optInt("recvTimeoutMs", 15),
                    localGameCode = obj.optString("localGameCode", ""),
                    hostGameCode = obj.optString("hostGameCode", ""),
                    localMac = obj.optString("localMac", ""),
                    localIp = localIp,
                    broadcastIp = broadcastIp,
                    wifiConnected = wifiConnected,
                    wifiHasInternet = wifiHasInternet,
                    wifiIsHotspot = wifiIsHotspot,
                    wifiFrequencyMhz = wifiFrequencyMhz,
                    wifiBandLabel = bandLabel,
                    wifiRssiDbm = wifiRssiDbm,
                    wifiLinkSpeedMbps = wifiLinkSpeedMbps,
                    lastError = MultiplayerError.fromNative(obj.optInt("lastError", 0)),
                    txPackets = obj.optLong("txPackets", 0L),
                    rxPackets = obj.optLong("rxPackets", 0L),
                    droppedPackets = obj.optLong("droppedPackets", 0L),
                    players = players.sortedBy { it.id },
                    rooms = rooms,
                )
            }.getOrElse {
                MultiplayerStatus(
                    wifiConnected = wifiConnected,
                    wifiHasInternet = wifiHasInternet,
                    wifiIsHotspot = wifiIsHotspot,
                    wifiFrequencyMhz = wifiFrequencyMhz,
                    wifiBandLabel = bandLabel,
                    wifiRssiDbm = wifiRssiDbm,
                    wifiLinkSpeedMbps = wifiLinkSpeedMbps,
                    localIp = localIp,
                    broadcastIp = broadcastIp,
                )
            }
        }
    }
}

object MultiplayerValidation {
    private val IPV4_REGEX = Regex("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$")

    fun isValidIpv4(ip: String): Boolean {
        val trimmed = ip.trim()
        val match = IPV4_REGEX.matchEntire(trimmed) ?: return false
        return match.groupValues.drop(1).all { octet ->
            val value = octet.toIntOrNull() ?: return@all false
            value in 0..255
        }
    }

    fun isValidPort(port: Int): Boolean =
        port in MultiplayerStatus.MIN_PORT..MultiplayerStatus.MAX_PORT

    fun regionCode(gameCode: String): String {
        val normalized = gameCode.trim().uppercase()
        return if (normalized.length == 4) normalized[3].toString() else ""
    }

    fun regionLabel(gameCode: String): String = when (regionCode(gameCode)) {
        "E" -> "USA (E)"
        "P", "X", "Y", "Z" -> "EUR (${regionCode(gameCode)})"
        "J" -> "JPN (J)"
        "K" -> "KOR (K)"
        "C" -> "CHN (C)"
        "D" -> "DEU (D)"
        "F" -> "FRA (F)"
        "I" -> "ITA (I)"
        "S" -> "ESP (S)"
        "" -> ""
        else -> regionCode(gameCode)
    }

    fun checkCompatibility(
        hostGameCode: String,
        peerGameCode: String,
        mode: MultiplayerMode,
    ): RegionCompatibility {
        val host = hostGameCode.trim().uppercase()
        val peer = peerGameCode.trim().uppercase()
        if (mode == MultiplayerMode.DOWNLOAD_PLAY && peer.isEmpty()) {
            return RegionCompatibility.DOWNLOAD_PLAY
        }
        if (host.length != 4 || peer.length != 4) {
            return RegionCompatibility.UNKNOWN
        }
        if (host == peer) {
            return RegionCompatibility.MATCH
        }
        return if (host.substring(0, 3) == peer.substring(0, 3)) {
            RegionCompatibility.DIFFERENT_REGION
        } else {
            RegionCompatibility.DIFFERENT_GAME
        }
    }

    fun formatMacFromSeed(seed: Int): String {
        var s = seed and 0xFFFFFF
        if (s == 0 || s == 0xFFFFFF || s == 0x112233) {
            s = (s xor 0x4A7D21) and 0xFFFFFF
        }
        val b3 = (s ushr 16) and 0xFF
        val b4 = (s ushr 8) and 0xFF
        val b5 = s and 0xFF
        return String.format(java.util.Locale.ROOT, "00:09:BF:%02X:%02X:%02X", b3, b4, b5)
    }

    fun bandLabelFromFrequency(frequencyMhz: Int): String = when (frequencyMhz) {
        in 2400..2500 -> "2.4 GHz"
        in 4900..5900 -> "5 GHz"
        in 5925..7125 -> "6 GHz"
        else -> ""
    }

    fun isWeakSignal(rssiDbm: Int): Boolean = rssiDbm in -126..-73

    fun isHighLatency(rttMs: Int, jitterMs: Int): Boolean = rttMs >= 20 || jitterMs >= 15

    // Peor RTT/jitter entre los pares remotos de la sala (los locales no cuentan).
    fun worstPeerLatency(players: List<MultiplayerPlayer>): Pair<Int, Int>? {
        var rtt = -1
        var jitter = -1
        for (p in players) {
            if (p.isLocal) continue
            if (p.rttMs < 0 && p.jitterMs < 0) continue
            if (p.rttMs > rtt) rtt = p.rttMs
            if (p.jitterMs > jitter) jitter = p.jitterMs
        }
        return if (rtt >= 0 || jitter >= 0) Pair(rtt, jitter) else null
    }

    fun rssiQuality(rssiDbm: Int): MultiplayerLinkQuality = when {
        rssiDbm !in -126..-1 -> MultiplayerLinkQuality.UNKNOWN
        rssiDbm <= -80 -> MultiplayerLinkQuality.WEAK
        rssiDbm <= -70 -> MultiplayerLinkQuality.FAIR
        else -> MultiplayerLinkQuality.GOOD
    }

    fun latencyQuality(rttMs: Int, jitterMs: Int): MultiplayerLinkQuality {
        if (rttMs < 0 && jitterMs < 0) return MultiplayerLinkQuality.UNKNOWN
        return when {
            isHighLatency(rttMs.coerceAtLeast(0), jitterMs.coerceAtLeast(0)) ->
                MultiplayerLinkQuality.WEAK
            rttMs >= 10 || jitterMs >= 6 -> MultiplayerLinkQuality.FAIR
            else -> MultiplayerLinkQuality.GOOD
        }
    }

    fun combinedLinkQuality(
        rssiDbm: Int,
        players: List<MultiplayerPlayer>,
    ): MultiplayerLinkQuality {
        val rssiQ = rssiQuality(rssiDbm)
        val latency = worstPeerLatency(players) ?: return rssiQ
        val latencyQ = latencyQuality(latency.first, latency.second)
        val rank = { q: MultiplayerLinkQuality ->
            when (q) {
                MultiplayerLinkQuality.UNKNOWN -> 0
                MultiplayerLinkQuality.GOOD -> 1
                MultiplayerLinkQuality.FAIR -> 2
                MultiplayerLinkQuality.WEAK -> 3
            }
        }
        return if (rank(latencyQ) > rank(rssiQ)) latencyQ else rssiQ
    }
}
