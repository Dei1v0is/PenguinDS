package com.penguinds.emu.data

import android.content.Context
import android.net.wifi.WifiManager
import android.os.Build
import android.os.PowerManager
import androidx.compose.runtime.Immutable
import org.json.JSONArray
import org.json.JSONObject

enum class MultiplayerRole {
    SINGLE,
    HOST,
    CLIENT,
}

enum class MultiplayerNetProfile(val nativeCode: Int, val keyframeMs: Int) {
    LIGHT(0, 2000),
    BALANCED(1, 1500),
    HIGH_QUALITY(2, 1000),
    ;

    companion object {
        fun fromCode(code: Int): MultiplayerNetProfile =
            entries.firstOrNull { it.nativeCode == code } ?: LIGHT
    }
}

@Immutable
data class HardwareSummary(
    val abi: String = Build.SUPPORTED_ABIS.firstOrNull().orEmpty().ifBlank { "unknown" },
    val is64Bit: Boolean = Build.SUPPORTED_64_BIT_ABIS.isNotEmpty(),
    val jitAvailable: Boolean = Build.SUPPORTED_64_BIT_ABIS.isNotEmpty(),
    val totalCores: Int = Runtime.getRuntime().availableProcessors().coerceAtLeast(1),
    val fastCores: Int = 0,
    val littleCores: Int = 0,
    val maxFreqKhz: Long = 0L,
    val totalRamMiB: Long = 0L,
    val availableRamMiB: Long = 0L,
    val thermalStatus: Int = 0,
    val maxTempC: Float = 0f,
    val gles3Available: Boolean = true,
    val glesMaxTextureSize: Int = 4096,
    val gpuRenderer: String = "",
    val recommendedMaxGuests: Int = 1,
    val recommendedProfile: Int = 0,
    val recommendedKeyframeMs: Int = 1500,
    val recommendDelegateAudio: Boolean = false,
    val localIp: String = "127.0.0.1",
    val recommendationEs: String = "",
    val recommendationEn: String = "",
)

@Immutable
data class HostSlotSnapshot(
    val slot: Int,
    val connected: Boolean,
    val ready: Boolean,
    val clientIp: String,
    val rttMs: Float,
    val fps: Float,
    val kbps: Float,
    val skippedFrames: Int,
    val unackedFrames: Int,
)

@Immutable
data class HostStatusSnapshot(
    val running: Boolean = false,
    val guestCount: Int = 0,
    val connectedGuests: Int = 0,
    val profile: Int = 0,
    val keyframeMs: Int = 2000,
    val delegateAudioSpu: Boolean = false,
    val adaptiveGuestSkip: Boolean = true,
    val localIp: String = "",
    val romName: String = "",
    val slots: List<HostSlotSnapshot> = emptyList(),
)

@Immutable
data class DiscoveredRoomInfo(
    val hostIp: String,
    val roomId: Long,
    val session: Long,
    val romHash: Long,
    val freeSlots: Int,
    val keyframeMs: Int,
    val profile: Int,
)

@Immutable
data class ClientStatusSnapshot(
    val state: Int = 0,
    val hostIp: String = "",
    val slot: Int = 0,
    val rttMs: Float = 0f,
    val videoFps: Float = 0f,
    val kbps: Float = 0f,
    val lastFrameId: Long = 0L,
    val keyframeRequests: Long = 0L,
    val audioDelegatedSpu: Boolean = false,
    val saveTransferred: Boolean = false,
    val lastError: String = "",
)

object MultiplayerJsonParser {
    fun parseHardware(json: String): HardwareSummary = runCatching {
        val o = JSONObject(json)
        HardwareSummary(
            abi = o.optString("abi", "unknown"),
            is64Bit = o.optBoolean("is64Bit", false),
            jitAvailable = o.optBoolean("jitAvailable", false),
            totalCores = o.optInt("totalCores", 1),
            fastCores = o.optInt("fastCores", 0),
            littleCores = o.optInt("littleCores", 0),
            maxFreqKhz = o.optLong("maxFreqKhz", 0L),
            totalRamMiB = o.optLong("totalRamMiB", 0L),
            availableRamMiB = o.optLong("availableRamMiB", 0L),
            thermalStatus = o.optInt("thermalStatus", 0),
            maxTempC = o.optDouble("maxTempC", 0.0).toFloat(),
            gles3Available = o.optBoolean("gles3Available", true),
            glesMaxTextureSize = o.optInt("glesMaxTextureSize", 4096),
            gpuRenderer = o.optString("gpuRenderer", ""),
            recommendedMaxGuests = o.optInt("recommendedMaxGuests", 1).coerceIn(1, 7),
            recommendedProfile = o.optInt("recommendedProfile", 0).coerceIn(0, 2),
            recommendedKeyframeMs = o.optInt("recommendedKeyframeMs", 1500),
            recommendDelegateAudio = o.optBoolean("recommendDelegateAudio", false),
            localIp = o.optString("localIp", "127.0.0.1"),
            recommendationEs = o.optString("recommendationEs", ""),
            recommendationEn = o.optString("recommendationEn", ""),
        )
    }.getOrDefault(HardwareSummary())

    fun parseHostStatus(json: String): HostStatusSnapshot = runCatching {
        val o = JSONObject(json)
        val arr = o.optJSONArray("slots") ?: JSONArray()
        val slots = buildList {
            for (i in 0 until arr.length()) {
                val s = arr.optJSONObject(i) ?: continue
                add(
                    HostSlotSnapshot(
                        slot = s.optInt("slot", i + 1),
                        connected = s.optBoolean("connected", false),
                        ready = s.optBoolean("ready", false),
                        clientIp = s.optString("clientIp", ""),
                        rttMs = s.optDouble("rttMs", 0.0).toFloat(),
                        fps = s.optDouble("fps", 0.0).toFloat(),
                        kbps = s.optDouble("kbps", 0.0).toFloat(),
                        skippedFrames = s.optInt("skippedFrames", 0),
                        unackedFrames = s.optInt("unackedFrames", 0),
                    ),
                )
            }
        }
        HostStatusSnapshot(
            running = o.optBoolean("running", false),
            guestCount = o.optInt("guestCount", 0),
            connectedGuests = o.optInt("connectedGuests", 0),
            profile = o.optInt("profile", 0),
            keyframeMs = o.optInt("keyframeMs", 2000),
            delegateAudioSpu = o.optBoolean("delegateAudioSpu", false),
            adaptiveGuestSkip = o.optBoolean("adaptiveGuestSkip", true),
            localIp = o.optString("localIp", ""),
            romName = o.optString("romName", ""),
            slots = slots,
        )
    }.getOrDefault(HostStatusSnapshot())

    fun parseDiscoveredRooms(json: String): List<DiscoveredRoomInfo> = runCatching {
        val arr = JSONArray(json)
        buildList {
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                add(
                    DiscoveredRoomInfo(
                        hostIp = o.optString("hostIp", ""),
                        roomId = o.optLong("roomId", 0L),
                        session = o.optLong("session", 0L),
                        romHash = o.optLong("romHash", 0L),
                        freeSlots = o.optInt("freeSlots", 0),
                        keyframeMs = o.optInt("keyframeMs", 1500),
                        profile = o.optInt("profile", 0),
                    ),
                )
            }
        }
    }.getOrDefault(emptyList())

    fun parseClientStatus(json: String): ClientStatusSnapshot = runCatching {
        val o = JSONObject(json)
        ClientStatusSnapshot(
            state = o.optInt("state", 0),
            hostIp = o.optString("hostIp", ""),
            slot = o.optInt("slot", 0),
            rttMs = o.optDouble("rttMs", 0.0).toFloat(),
            videoFps = o.optDouble("videoFps", 0.0).toFloat(),
            kbps = o.optDouble("kbps", 0.0).toFloat(),
            lastFrameId = o.optLong("lastFrameId", 0L),
            keyframeRequests = o.optLong("keyframeRequests", 0L),
            audioDelegatedSpu = o.optBoolean("audioDelegatedSpu", false),
            saveTransferred = o.optBoolean("saveTransferred", false),
            lastError = o.optString("lastError", ""),
        )
    }.getOrDefault(ClientStatusSnapshot())
}

object MultiplayerPlatformHelper {
    fun readThermalStatusHint(context: Context): Int {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return -1
        return runCatching {
            val pm = context.getSystemService(PowerManager::class.java)
            pm?.currentThermalStatus ?: -1
        }.getOrDefault(-1)
    }

    fun acquireMulticastLock(context: Context): WifiManager.MulticastLock? = runCatching {
        val wm = context.applicationContext.getSystemService(WifiManager::class.java) ?: return null
        wm.createMulticastLock("penguinds_lan_mp").apply {
            setReferenceCounted(false)
            acquire()
        }
    }.getOrNull()
}
