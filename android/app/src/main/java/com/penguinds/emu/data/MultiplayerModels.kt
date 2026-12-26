package com.penguinds.emu.data

import android.content.Context
import android.net.wifi.WifiManager
import android.os.BatteryManager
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
    val deviceModel: String = Build.MODEL.orEmpty(),
    val socModel: String = "",
    val kernelRelease: String = "",
    val kernelVersion: String = "",
    val totalCores: Int = Runtime.getRuntime().availableProcessors().coerceAtLeast(1),
    val fastCores: Int = 0,
    val littleCores: Int = 0,
    val maxFreqKhz: Long = 0L,
    val coreCapacityCount: Int = 0,
    val coreCapacity: List<Int> = emptyList(),
    val coreMaxFreqKhz: List<Long> = emptyList(),
    val totalRamMiB: Long = 0L,
    val availableRamMiB: Long = 0L,
    val thermalStatus: Int = 0,
    val maxTempC: Float = 0f,
    val batterySaver: Boolean = false,
    val thermalHeadroom: Float = -1f,
    val gles3Available: Boolean = true,
    val glesMaxTextureSize: Int = 4096,
    val gpuRenderer: String = "",
    val avcEncoders: Int = 0,
    val avcDecoders: Int = 0,
    val avcHardwareEncoders: Int = 0,
    val avcHardwareDecoders: Int = 0,
    val avcEncoderMaxInstances: Int = 0,
    val avcDecoderMaxInstances: Int = 0,
    val avcDecoderLowLatency: Boolean = false,
    val avcHardwareEncoderAvailable: Boolean = false,
    val avcHardwareDecoderAvailable: Boolean = false,
    val avcEncoderName: String = "",
    val avcDecoderName: String = "",
    val coreVersion: String = "",
    val coreCommit: String = "",
    val measured: Boolean = false,
    val recommendationSource: String = "estimated",
    val recommendedMaxGuests: Int = 1,
    val recommendedProfile: Int = 0,
    val recommendedKeyframeMs: Int = 1500,
    val recommendDelegateAudio: Boolean = false,
    val netSocketBufferBytes: Int = 512 * 1024,
    val maxVideoEncodeThreads: Int = 1,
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
    val clientName: String = "",
    val rttMs: Float,
    val fps: Float,
    val kbps: Float,
    val skippedFrames: Int,
    val unackedFrames: Int,
    val videoCodec: String = "raw",
    val audioCodec: String = "adpcm",
    val videoFallback: Boolean = false,
    val audioFallback: Boolean = false,
    val encoderName: String = "",
    val convertMs: Float = 0f,
    val h264Frames: Int = 0,
    val videoError: String = "",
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
    val acceptJoins: Boolean = true,
    val governorLoadStage: Int = 0,
    val governorBitrateKbps: Int = 2500,
    val governorLastNotice: String = "",
    val governorLastNoticeEs: String = "",
    val minFps: Float = 0f,
    val frameP95Ms: Float = 0f,
    val maxLatencyMs: Float = 0f,
    val maxLossPercent: Float = 0f,
    val thermalStatus: Int = 0,
    val slots: List<HostSlotSnapshot> = emptyList(),
)

@Immutable
data class DiscoveredRoomInfo(
    val hostIp: String,
    val hostName: String = "",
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
    val hostName: String = "",
    val playerName: String = "",
    val slot: Int = 0,
    val rttMs: Float = 0f,
    val videoFps: Float = 0f,
    val kbps: Float = 0f,
    val lastFrameId: Long = 0L,
    val keyframeRequests: Long = 0L,
    val audioDelegatedSpu: Boolean = false,
    val saveTransferred: Boolean = false,
    val lastError: String = "",
    val lossPercent: Float = 0f,
    val videoCodec: String = "raw",
    val audioCodec: String = "adpcm",
    val videoFallback: Boolean = false,
    val audioFallback: Boolean = false,
    val decoderName: String = "",
    val h264Frames: Int = 0,
    val videoError: String = "",
)

@Immutable
data class CapacityBenchmarkRequest(
    val fd: Int,
    val romName: String,
    val saveDir: String,
    val userMaxGuests: Int,
    val gameMaxPlayers: Int,
    val maxGuests: Int,
    val netProfile: Int,
    val bitrateKbps: Int,
    val keyframeMs: Int,
    val delegateAudioSpu: Boolean,
    val videoFilter: Int,
    val lowBandwidthRgb565: Boolean,
    val warmupSec: Int = -1,
    val stepSec: Int = -1,
    val confirmSec: Int = -1,
    val radioProbeMs: Int = -1,
    val thermalStatusHint: Int = -1,
    val extrasJson: String = "{}",
    val batterySaver: Boolean = false,
    val batteryPercent: Float = 100f,
    val charging: Boolean = true,
    val singlePlayerActive: Boolean = false,
    val thermalHeadroom: Float = -1f,
    val notes: String = "",
)

@Immutable
data class CapacityGateResult(
    val allowed: Boolean = false,
    val reasonCode: String = "",
    val reasonEs: String = "",
    val reasonEn: String = "",
)

@Immutable
data class CapacityStartResult(
    val ok: Boolean = false,
    val reasonCode: String = "",
    val reasonEs: String = "",
    val reasonEn: String = "",
)

@Immutable
data class BenchmarkStatusSnapshot(
    val running: Boolean = false,
    val finished: Boolean = false,
    val done: Boolean = false,
    val failed: Boolean = false,
    val cancelled: Boolean = false,
    val phase: String = "idle",
    val currentLevel: Int = 0,
    val chosenLevel: Int = 0,
    val measuredGuests: Int = 0,
    val failedMetric: String = "",
    val messageEs: String = "",
    val messageEn: String = "",
    val phaseProgress01: Double = 0.0,
    val overallProgress01: Double = 0.0,
    val elapsedMs: Long = 0L,
    val activeGuests: Int = 0,
    val minFps: Float = 0f,
    val frameP95Ms: Float = 0f,
    val frameP99Ms: Float = 0f,
    val thermalStatus: Int = 0,
    val maxTempC: Float = 0f,
    val availableMemMiB: Int = 0,
    val rssMiB: Int = 0,
    val cpuPercent: Float = 0f,
    val encoderOpenFailures: Int = 0,
    val encoderCapacity: Int = 0,
    val encoderFallbackUsed: Boolean = false,
    val radioCapacity: Int = 0,
    val simulatedLossPercent: Float = 0f,
    val simulatedLatencyMs: Int = 0,
    val recordJson: String = "",
    val logText: String = "",
)

@Immutable
data class CalibrationValidation(
    val valid: Boolean = false,
    val parsed: Boolean = false,
    val reason: String = "sin_calibracion",
    val measuredGuests: Int = 0,
    val cpuCapacity: Int = 0,
    val ramCapacity: Int = 0,
    val encoderCapacity: Int = 0,
    val radioCapacity: Int = 0,
    val thermalCapacity: Int = 0,
    val limitingFactor: Int = 0,
    val confirmSeconds: Int = 0,
    val timestampMs: Long = 0L,
    val observedMinFps: Float = 0f,
    val observedP95Ms: Float = 0f,
    val observedMaxTempC: Float = 0f,
    val observedThermalStatus: Int = 0,
    val availableEncoders: Int = 0,
    val encoderFallbackUsed: Boolean = false,
    val romHash: Long = 0L,
)

@Immutable
data class CapacitySelectionSnapshot(
    val valid: Boolean = false,
    val reason: String = "sin_calibracion",
    val measured: Boolean = false,
    val guests: Int = 2,
    val limitingFactor: Int = 8,
    val limitingName: String = "uncalibrated",
    val limitingNameEs: String = "calibrando",
    val userLimit: Int = 7,
    val gameLimit: Int = 7,
    val effectiveEncoderLimit: Int = 7,
    val encoderFallbackUsed: Boolean = false,
    val requiresConfirmation: Boolean = false,
    val measuredGuests: Int = 0,
    val cpuCapacity: Int = 0,
    val ramCapacity: Int = 0,
    val encoderCapacity: Int = 0,
    val radioCapacity: Int = 0,
    val thermalCapacity: Int = 0,
    val confirmSeconds: Int = 0,
    val timestampMs: Long = 0L,
    val observedMinFps: Float = 0f,
    val observedP95Ms: Float = 0f,
    val observedMaxTempC: Float = 0f,
)

object MultiplayerJsonParser {
    fun parseHardware(json: String): HardwareSummary = runCatching {
        val o = JSONObject(json)
        val capArr = o.optJSONArray("coreCapacity") ?: JSONArray()
        val freqArr = o.optJSONArray("coreMaxFreqKhz") ?: JSONArray()
        val caps = buildList { for (i in 0 until capArr.length()) add(capArr.optInt(i, 0)) }
        val freqs = buildList { for (i in 0 until freqArr.length()) add(freqArr.optLong(i, 0L)) }
        HardwareSummary(
            abi = o.optString("abi", "unknown"),
            is64Bit = o.optBoolean("is64Bit", false),
            jitAvailable = o.optBoolean("jitAvailable", false),
            deviceModel = o.optString("deviceModel", ""),
            socModel = o.optString("socModel", ""),
            kernelRelease = o.optString("kernelRelease", ""),
            kernelVersion = o.optString("kernelVersion", ""),
            totalCores = o.optInt("totalCores", 1),
            fastCores = o.optInt("fastCores", 0),
            littleCores = o.optInt("littleCores", 0),
            maxFreqKhz = o.optLong("maxFreqKhz", 0L),
            coreCapacityCount = o.optInt("coreCapacityCount", caps.size),
            coreCapacity = caps,
            coreMaxFreqKhz = freqs,
            totalRamMiB = o.optLong("totalRamMiB", 0L),
            availableRamMiB = o.optLong("availableRamMiB", 0L),
            thermalStatus = o.optInt("thermalStatus", 0),
            maxTempC = o.optDouble("maxTempC", 0.0).toFloat(),
            batterySaver = o.optBoolean("batterySaver", false),
            thermalHeadroom = o.optDouble("thermalHeadroom", -1.0).toFloat(),
            gles3Available = o.optBoolean("gles3Available", true),
            glesMaxTextureSize = o.optInt("glesMaxTextureSize", 4096),
            gpuRenderer = o.optString("gpuRenderer", ""),
            avcEncoders = o.optInt("avcEncoders", 0),
            avcDecoders = o.optInt("avcDecoders", 0),
            avcHardwareEncoders = o.optInt("avcHardwareEncoders", 0),
            avcHardwareDecoders = o.optInt("avcHardwareDecoders", 0),
            avcEncoderMaxInstances = o.optInt("avcEncoderMaxInstances", 0),
            avcDecoderMaxInstances = o.optInt("avcDecoderMaxInstances", 0),
            avcDecoderLowLatency = o.optBoolean("avcDecoderLowLatency", false),
            avcHardwareEncoderAvailable = o.optBoolean("avcHardwareEncoderAvailable", false),
            avcHardwareDecoderAvailable = o.optBoolean("avcHardwareDecoderAvailable", false),
            avcEncoderName = o.optString("avcEncoderName", ""),
            avcDecoderName = o.optString("avcDecoderName", ""),
            coreVersion = o.optString("coreVersion", ""),
            coreCommit = o.optString("coreCommit", ""),
            measured = o.optBoolean("measured", false),
            recommendationSource = o.optString("recommendationSource", "estimated"),
            recommendedMaxGuests = o.optInt("recommendedMaxGuests", 1).coerceIn(1, 7),
            recommendedProfile = o.optInt("recommendedProfile", 0).coerceIn(0, 2),
            recommendedKeyframeMs = o.optInt("recommendedKeyframeMs", 1500),
            recommendDelegateAudio = o.optBoolean("recommendDelegateAudio", false),
            netSocketBufferBytes = o.optInt("netSocketBufferBytes", 512 * 1024),
            maxVideoEncodeThreads = o.optInt("maxVideoEncodeThreads", 1),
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
                        clientName = s.optString("clientName", ""),
                        rttMs = s.optDouble("rttMs", 0.0).toFloat(),
                        fps = s.optDouble("fps", 0.0).toFloat(),
                        kbps = s.optDouble("kbps", 0.0).toFloat(),
                        skippedFrames = s.optInt("skippedFrames", 0),
                        unackedFrames = s.optInt("unackedFrames", 0),
                        videoCodec = s.optString("videoCodec", "raw"),
                        audioCodec = s.optString("audioCodec", "adpcm"),
                        videoFallback = s.optBoolean("videoFallback", false),
                        audioFallback = s.optBoolean("audioFallback", false),
                        encoderName = s.optString("encoderName", ""),
                        convertMs = s.optDouble("convertMs", 0.0).toFloat(),
                        h264Frames = s.optInt("h264Frames", 0),
                        videoError = s.optString("videoError", ""),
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
            acceptJoins = o.optBoolean("acceptJoins", true),
            governorLoadStage = o.optInt("governorLoadStage", 0),
            governorBitrateKbps = o.optInt("governorBitrateKbps", 2500),
            governorLastNotice = o.optString("governorLastNotice", ""),
            governorLastNoticeEs = o.optString("governorLastNoticeEs", ""),
            minFps = o.optDouble("minFps", 0.0).toFloat(),
            frameP95Ms = o.optDouble("frameP95Ms", 0.0).toFloat(),
            maxLatencyMs = o.optDouble("maxLatencyMs", 0.0).toFloat(),
            maxLossPercent = o.optDouble("maxLossPercent", 0.0).toFloat(),
            thermalStatus = o.optInt("thermalStatus", 0),
            slots = slots,
        )
    }.getOrDefault(HostStatusSnapshot())

    private fun parseU64AsLong(o: JSONObject, key: String): Long {
        val raw = o.optString(key, "").trim()
        if (raw.isEmpty()) return 0L
        return raw.toLongOrNull() ?: raw.toULongOrNull()?.toLong() ?: o.optLong(key, 0L)
    }

    fun parseDiscoveredRooms(json: String): List<DiscoveredRoomInfo> = runCatching {
        val arr = JSONArray(json)
        buildList {
            for (i in 0 until arr.length()) {
                val o = arr.optJSONObject(i) ?: continue
                add(
                    DiscoveredRoomInfo(
                        hostIp = o.optString("hostIp", ""),
                        hostName = o.optString("hostName", ""),
                        roomId = parseU64AsLong(o, "roomId"),
                        session = o.optLong("session", 0L),
                        romHash = parseU64AsLong(o, "romHash"),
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
            hostName = o.optString("hostName", ""),
            playerName = o.optString("playerName", ""),
            slot = o.optInt("slot", 0),
            rttMs = o.optDouble("rttMs", 0.0).toFloat(),
            videoFps = o.optDouble("videoFps", 0.0).toFloat(),
            kbps = o.optDouble("kbps", 0.0).toFloat(),
            lastFrameId = o.optLong("lastFrameId", 0L),
            keyframeRequests = o.optLong("keyframeRequests", 0L),
            audioDelegatedSpu = o.optBoolean("audioDelegatedSpu", false),
            saveTransferred = o.optBoolean("saveTransferred", false),
            lastError = o.optString("lastError", ""),
            lossPercent = o.optDouble("lossPercent", 0.0).toFloat(),
            videoCodec = o.optString("videoCodec", "raw"),
            audioCodec = o.optString("audioCodec", "adpcm"),
            videoFallback = o.optBoolean("videoFallback", false),
            audioFallback = o.optBoolean("audioFallback", false),
            decoderName = o.optString("decoderName", ""),
            h264Frames = o.optInt("h264Frames", 0),
            videoError = o.optString("videoError", ""),
        )
    }.getOrDefault(ClientStatusSnapshot())

    fun parseGateResult(json: String): CapacityGateResult = runCatching {
        val o = JSONObject(json)
        CapacityGateResult(
            allowed = o.optBoolean("allowed", false),
            reasonCode = o.optString("reasonCode", ""),
            reasonEs = o.optString("reasonEs", ""),
            reasonEn = o.optString("reasonEn", ""),
        )
    }.getOrDefault(CapacityGateResult())

    fun parseStartResult(json: String): CapacityStartResult = runCatching {
        val o = JSONObject(json)
        CapacityStartResult(
            ok = o.optBoolean("ok", false),
            reasonCode = o.optString("reasonCode", ""),
            reasonEs = o.optString("reasonEs", ""),
            reasonEn = o.optString("reasonEn", ""),
        )
    }.getOrDefault(CapacityStartResult())

    fun parseBenchmarkStatus(json: String): BenchmarkStatusSnapshot = runCatching {
        val o = JSONObject(json)
        BenchmarkStatusSnapshot(
            running = o.optBoolean("running", false),
            finished = o.optBoolean("finished", false),
            done = o.optBoolean("done", false),
            failed = o.optBoolean("failed", false),
            cancelled = o.optBoolean("cancelled", false),
            phase = o.optString("phase", "idle"),
            currentLevel = o.optInt("currentLevel", 0),
            chosenLevel = o.optInt("chosenLevel", 0),
            measuredGuests = o.optInt("measuredGuests", 0),
            failedMetric = o.optString("failedMetric", ""),
            messageEs = o.optString("messageEs", ""),
            messageEn = o.optString("messageEn", ""),
            phaseProgress01 = o.optDouble("phaseProgress01", 0.0),
            overallProgress01 = o.optDouble("overallProgress01", 0.0),
            elapsedMs = o.optLong("elapsedMs", 0L),
            activeGuests = o.optInt("activeGuests", 0),
            minFps = o.optDouble("minFps", 0.0).toFloat(),
            frameP95Ms = o.optDouble("frameP95Ms", 0.0).toFloat(),
            frameP99Ms = o.optDouble("frameP99Ms", 0.0).toFloat(),
            thermalStatus = o.optInt("thermalStatus", 0),
            maxTempC = o.optDouble("maxTempC", 0.0).toFloat(),
            availableMemMiB = o.optInt("availableMemMiB", 0),
            rssMiB = o.optInt("rssMiB", 0),
            cpuPercent = o.optDouble("cpuPercent", 0.0).toFloat(),
            encoderOpenFailures = o.optInt("encoderOpenFailures", 0),
            encoderCapacity = o.optInt("encoderCapacity", 0),
            encoderFallbackUsed = o.optBoolean("encoderFallbackUsed", false),
            radioCapacity = o.optInt("radioCapacity", 0),
            simulatedLossPercent = o.optDouble("simulatedLossPercent", 0.0).toFloat(),
            simulatedLatencyMs = o.optInt("simulatedLatencyMs", 0),
            recordJson = o.optString("recordJson", ""),
            logText = o.optString("logText", ""),
        )
    }.getOrDefault(BenchmarkStatusSnapshot())

    fun parseCalibrationValidation(json: String): CalibrationValidation = runCatching {
        val o = JSONObject(json)
        CalibrationValidation(
            valid = o.optBoolean("valid", false),
            parsed = o.optBoolean("parsed", false),
            reason = o.optString("reason", "sin_calibracion"),
            measuredGuests = o.optInt("measuredGuests", 0),
            cpuCapacity = o.optInt("cpuCapacity", 0),
            ramCapacity = o.optInt("ramCapacity", 0),
            encoderCapacity = o.optInt("encoderCapacity", 0),
            radioCapacity = o.optInt("radioCapacity", 0),
            thermalCapacity = o.optInt("thermalCapacity", 0),
            limitingFactor = o.optInt("limitingFactor", 0),
            confirmSeconds = o.optInt("confirmSeconds", 0),
            timestampMs = o.optLong("timestampMs", 0L),
            observedMinFps = o.optDouble("observedMinFps", 0.0).toFloat(),
            observedP95Ms = o.optDouble("observedP95Ms", 0.0).toFloat(),
            observedMaxTempC = o.optDouble("observedMaxTempC", 0.0).toFloat(),
            observedThermalStatus = o.optInt("observedThermalStatus", 0),
            availableEncoders = o.optInt("availableEncoders", 0),
            encoderFallbackUsed = o.optBoolean("encoderFallbackUsed", false),
            romHash = o.optLong("romHash", 0L),
        )
    }.getOrDefault(CalibrationValidation())

    fun parseCapacitySelection(json: String): CapacitySelectionSnapshot = runCatching {
        val o = JSONObject(json)
        CapacitySelectionSnapshot(
            valid = o.optBoolean("valid", false),
            reason = o.optString("reason", "sin_calibracion"),
            measured = o.optBoolean("measured", false),
            guests = o.optInt("guests", 2).coerceIn(1, 7),
            limitingFactor = o.optInt("limitingFactor", 8),
            limitingName = o.optString("limitingName", "uncalibrated"),
            limitingNameEs = o.optString("limitingNameEs", "calibrando"),
            userLimit = o.optInt("userLimit", 7),
            gameLimit = o.optInt("gameLimit", 7),
            effectiveEncoderLimit = o.optInt("effectiveEncoderLimit", 7),
            encoderFallbackUsed = o.optBoolean("encoderFallbackUsed", false),
            requiresConfirmation = o.optBoolean("requiresConfirmation", false),
            measuredGuests = o.optInt("measuredGuests", 0),
            cpuCapacity = o.optInt("cpuCapacity", 0),
            ramCapacity = o.optInt("ramCapacity", 0),
            encoderCapacity = o.optInt("encoderCapacity", 0),
            radioCapacity = o.optInt("radioCapacity", 0),
            thermalCapacity = o.optInt("thermalCapacity", 0),
            confirmSeconds = o.optInt("confirmSeconds", 0),
            timestampMs = o.optLong("timestampMs", 0L),
            observedMinFps = o.optDouble("observedMinFps", 0.0).toFloat(),
            observedP95Ms = o.optDouble("observedP95Ms", 0.0).toFloat(),
            observedMaxTempC = o.optDouble("observedMaxTempC", 0.0).toFloat(),
        )
    }.getOrDefault(CapacitySelectionSnapshot())
}

object MultiplayerCapacitySettings {
    const val MAX_GUESTS = 7
    const val MAX_PLAYERS = 8
    const val HIGH_QUALITY_BITRATE_KBPS = 4500

    fun bitrateKbps(@Suppress("UNUSED_PARAMETER") profile: MultiplayerNetProfile): Int =
        HIGH_QUALITY_BITRATE_KBPS

    fun keyframeMs(profile: MultiplayerNetProfile): Int = profile.keyframeMs

    fun videoFilterCode(filter: VideoFilterMode): Int =
        if (filter == VideoFilterMode.NEAREST) 1 else 0
}

object MultiplayerPlatformHelper {
    fun readThermalStatusHint(context: Context): Int {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return -1
        return runCatching {
            val pm = context.getSystemService(PowerManager::class.java)
            pm?.currentThermalStatus ?: -1
        }.getOrDefault(-1)
    }

    fun readThermalHeadroom(context: Context): Float {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return -1f
        val pm = runCatching { context.getSystemService(PowerManager::class.java) }.getOrNull()
            ?: return -1f
        return runCatching {
            val h = pm.getThermalHeadroom(0)
            if (h.isFinite()) h else -1f
        }.getOrDefault(-1f)
    }

    fun readBatteryStatus(context: Context): Pair<Float, Boolean> {
        val bm = runCatching { context.getSystemService(BatteryManager::class.java) }.getOrNull()
            ?: return 100f to false
        val percent = runCatching {
            bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY).toFloat()
        }.getOrDefault(100f).coerceIn(0f, 100f)
        val charging = runCatching { bm.isCharging }.getOrDefault(false)
        return percent to charging
    }

    private fun readCpuHardwareName(): String {
        return runCatching {
            java.io.File("/proc/cpuinfo").readLines().firstNotNullOfOrNull { line ->
                val parts = line.split(':', limit = 2)
                if (parts.size == 2) {
                    val key = parts[0].trim()
                    if (key.equals("Hardware", true) || key.equals("model name", true)) {
                        parts[1].trim().takeIf { it.isNotEmpty() }
                    } else null
                } else null
            }.orEmpty()
        }.getOrDefault("")
    }

    /**
     * Recoge datos que solo Android puede consultar (modelo, SoC, MediaCodecList, ahorro
     * de bateria y headroom termico). Se pasa a C++ como JSON; todas las APIs tienen guarda
     * de nivel para minSdk 26.
     */
    fun collectHardwareProbe(context: Context): String {
        val pm = runCatching { context.getSystemService(PowerManager::class.java) }.getOrNull()
        val batterySaver = runCatching { pm?.isPowerSaveMode == true }.getOrDefault(false)
        val thermalStatus = readThermalStatusHint(context)
        val thermalHeadroom = readThermalHeadroom(context)
        val socModel = when {
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && Build.SOC_MODEL.isNotBlank() -> Build.SOC_MODEL
            else -> readCpuHardwareName().ifBlank { Build.HARDWARE.orEmpty() }
        }
        var totalEncoders = 0
        var totalDecoders = 0
        var hwEncoders = 0
        var hwDecoders = 0
        var encoderMaxInstances = 0
        var decoderMaxInstances = 0
        var decoderLowLatency = false
        var encoderName = ""
        var decoderName = ""
        runCatching {
            val infos = android.media.MediaCodecList(android.media.MediaCodecList.REGULAR_CODECS).codecInfos
            for (info in infos) {
                if (info.name.lowercase(java.util.Locale.ROOT).endsWith(".secure")) continue
                val matchedType = info.supportedTypes.firstOrNull { it.equals("video/avc", ignoreCase = true) }
                    ?: continue
                val hw = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                    // MediaCodecInfo.isHardwareAccelerated() / isSoftwareOnly(): API 29+
                    info.isHardwareAccelerated && !info.isSoftwareOnly
                } else {
                    val n = info.name.lowercase(java.util.Locale.ROOT)
                    !n.startsWith("omx.google.") && !n.startsWith("c2.android.") &&
                        !n.startsWith("c2.google.") && !n.contains("software") && !n.contains("ffmpeg")
                }
                val caps = runCatching { info.getCapabilitiesForType(matchedType) }.getOrNull()
                // CodecCapabilities.getMaxSupportedInstances(): API 23+ (minSdk es 26)
                val maxInst = runCatching { caps?.maxSupportedInstances ?: 0 }.getOrDefault(0).coerceAtLeast(0)
                // CodecCapabilities.FEATURE_LowLatency: API 30+ (isFeatureSupported: API 21+)
                val lowLat = Build.VERSION.SDK_INT >= Build.VERSION_CODES.R && runCatching {
                    caps?.isFeatureSupported(android.media.MediaCodecInfo.CodecCapabilities.FEATURE_LowLatency) == true
                }.getOrDefault(false)
                if (info.isEncoder) {
                    ++totalEncoders
                    if (hw) {
                        ++hwEncoders
                        if (encoderName.isBlank()) encoderName = info.name
                        if (maxInst > encoderMaxInstances) encoderMaxInstances = maxInst
                    }
                    if (encoderName.isBlank()) encoderName = info.name
                } else {
                    ++totalDecoders
                    if (hw) {
                        ++hwDecoders
                        if (decoderName.isBlank()) decoderName = info.name
                        if (maxInst > decoderMaxInstances) decoderMaxInstances = maxInst
                        if (lowLat) decoderLowLatency = true
                    }
                    if (decoderName.isBlank()) decoderName = info.name
                }
            }
        }
        val o = JSONObject()
        o.put("deviceModel", "${Build.MANUFACTURER.orEmpty()} ${Build.MODEL.orEmpty()}".trim())
        o.put("socModel", socModel)
        o.put("batterySaver", batterySaver)
        o.put("thermalStatusHint", thermalStatus)
        o.put("thermalHeadroom", thermalHeadroom.toDouble())
        o.put("avcEncoders", totalEncoders)
        o.put("avcDecoders", totalDecoders)
        o.put("avcHardwareEncoders", hwEncoders)
        o.put("avcHardwareDecoders", hwDecoders)
        o.put("avcEncoderMaxInstances", encoderMaxInstances)
        o.put("avcDecoderMaxInstances", decoderMaxInstances)
        o.put("avcDecoderLowLatency", decoderLowLatency)
        o.put("avcEncoderName", encoderName)
        o.put("avcDecoderName", decoderName)
        return o.toString()
    }

    fun acquireMulticastLock(context: Context): WifiManager.MulticastLock? = runCatching {
        val wm = context.applicationContext.getSystemService(WifiManager::class.java) ?: return null
        wm.createMulticastLock("penguinds_lan_mp").apply {
            setReferenceCounted(false)
            acquire()
        }
    }.getOrNull()

    fun acquireLowLatencyWifiLock(context: Context): WifiManager.WifiLock? = runCatching {
        val wm = context.applicationContext.getSystemService(WifiManager::class.java) ?: return null
        val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            WifiManager.WIFI_MODE_FULL_LOW_LATENCY
        } else {
            @Suppress("DEPRECATION")
            WifiManager.WIFI_MODE_FULL_HIGH_PERF
        }
        wm.createWifiLock(mode, "penguinds_lan_low_latency").apply {
            setReferenceCounted(false)
            acquire()
        }
    }.getOrNull()
}
