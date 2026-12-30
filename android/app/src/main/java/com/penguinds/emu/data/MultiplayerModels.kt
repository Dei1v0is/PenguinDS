package com.penguinds.emu.data

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
import android.os.BatteryManager
import android.os.Build
import android.os.PowerManager
import androidx.compose.runtime.Immutable
import java.util.concurrent.atomic.AtomicInteger
import org.json.JSONArray
import org.json.JSONObject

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
        var encoderFallbackName = ""
        var decoderName = ""
        var decoderFallbackName = ""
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
                val supportsDsSize = runCatching {
                    caps?.videoCapabilities?.isSizeSupported(256, 384) ?: true
                }.getOrDefault(true)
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
                        if (supportsDsSize && encoderName.isBlank()) encoderName = info.name
                        if (encoderFallbackName.isBlank()) encoderFallbackName = info.name
                        if (supportsDsSize && maxInst > encoderMaxInstances) encoderMaxInstances = maxInst
                    }
                    if (encoderFallbackName.isBlank()) encoderFallbackName = info.name
                } else {
                    ++totalDecoders
                    if (hw) {
                        ++hwDecoders
                        if (supportsDsSize && decoderName.isBlank()) decoderName = info.name
                        if (decoderFallbackName.isBlank()) decoderFallbackName = info.name
                        if (supportsDsSize && maxInst > decoderMaxInstances) decoderMaxInstances = maxInst
                        if (lowLat && supportsDsSize) decoderLowLatency = true
                    }
                    if (decoderFallbackName.isBlank()) decoderFallbackName = info.name
                }
            }
            if (encoderName.isBlank()) encoderName = encoderFallbackName
            if (decoderName.isBlank()) decoderName = decoderFallbackName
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

    private val wifiBindRefCount = AtomicInteger(0)
    private val multicastLockLock = Any()
    private var sharedMulticastLock: WifiManager.MulticastLock? = null
    private var multicastLockRefCount = 0
    private val wifiLockLock = Any()
    private var sharedWifiLock: WifiManager.WifiLock? = null
    private var wifiLockRefCount = 0

    /**
     * En Android, un hotspot/Wi-Fi sin acceso a internet suele marcarse como no validado
     * y el sistema puede desviar paquetes UDP locales hacia datos moviles.
     * Vincula el proceso a la red TRANSPORT_WIFI activa mediante contador de referencias,
     * pero evita forzar el vinculo cuando el telefono actua como punto de acceso (Hotspot/SoftAP)
     * para no desviar trafico de ap0/swlan0 hacia una interfaz wlan0 paralela (STA+AP).
     */
    private fun hasActiveHotspotInterface(): Boolean = runCatching {
        val interfaces = java.net.NetworkInterface.getNetworkInterfaces() ?: return false
        while (interfaces.hasMoreElements()) {
            val nif = interfaces.nextElement()
            if (!nif.isUp || nif.isLoopback) continue
            val name = nif.name.lowercase(java.util.Locale.ROOT)
            val isSoftAp = name.startsWith("ap") || name.startsWith("swlan") ||
                name.startsWith("softap") || name.startsWith("p2p-wlan")
            if (!isSoftAp) continue
            val addrs = nif.inetAddresses
            while (addrs.hasMoreElements()) {
                val addr = addrs.nextElement()
                if (addr is java.net.Inet4Address && !addr.isLoopbackAddress && !addr.isLinkLocalAddress) {
                    return true
                }
            }
        }
        false
    }.getOrDefault(false)

    fun acquireWifiNetworkBinding(context: Context): Boolean = runCatching {
        if (hasActiveHotspotInterface()) {
            return false
        }
        val cm = context.applicationContext.getSystemService(ConnectivityManager::class.java)
            ?: return false
        @Suppress("DEPRECATION")
        val wifiNetwork = cm.allNetworks.firstOrNull { net ->
            val caps = cm.getNetworkCapabilities(net) ?: return@firstOrNull false
            if (!caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                !caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
            ) {
                return@firstOrNull false
            }
            val linkProps = cm.getLinkProperties(net) ?: return@firstOrNull false
            linkProps.linkAddresses.any { la ->
                val addr = la.address
                addr is java.net.Inet4Address && !addr.isLoopbackAddress && !addr.isLinkLocalAddress
            }
        } ?: return false
        if (cm.bindProcessToNetwork(wifiNetwork)) {
            wifiBindRefCount.incrementAndGet()
            true
        } else {
            false
        }
    }.getOrDefault(false)

    fun releaseWifiNetworkBinding(context: Context) {
        val remaining = wifiBindRefCount.updateAndGet { cur -> if (cur > 0) cur - 1 else 0 }
        if (remaining > 0) return
        runCatching {
            val cm = context.applicationContext.getSystemService(ConnectivityManager::class.java)
            cm?.bindProcessToNetwork(null)
        }
    }

    fun acquireMulticastLock(context: Context): WifiManager.MulticastLock? = synchronized(multicastLockLock) {
        val current = sharedMulticastLock
        if (current != null && current.isHeld) {
            multicastLockRefCount++
            return current
        }
        val wm = runCatching { context.applicationContext.getSystemService(WifiManager::class.java) }.getOrNull()
            ?: return null
        val lock = runCatching {
            wm.createMulticastLock("penguinds_lan_mp").apply {
                setReferenceCounted(false)
                acquire()
            }
        }.getOrNull() ?: return null
        sharedMulticastLock = lock
        multicastLockRefCount = 1
        lock
    }

    fun releaseMulticastLock() = synchronized(multicastLockLock) {
        if (multicastLockRefCount > 0) multicastLockRefCount--
        if (multicastLockRefCount == 0) {
            runCatching {
                if (sharedMulticastLock?.isHeld == true) sharedMulticastLock?.release()
            }
            sharedMulticastLock = null
        }
    }

    fun acquireLowLatencyWifiLock(context: Context): WifiManager.WifiLock? = synchronized(wifiLockLock) {
        val current = sharedWifiLock
        if (current != null && current.isHeld) {
            wifiLockRefCount++
            return current
        }
        val wm = runCatching { context.applicationContext.getSystemService(WifiManager::class.java) }.getOrNull()
            ?: return null
        val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            WifiManager.WIFI_MODE_FULL_LOW_LATENCY
        } else {
            @Suppress("DEPRECATION")
            WifiManager.WIFI_MODE_FULL_HIGH_PERF
        }
        val lock = runCatching {
            wm.createWifiLock(mode, "penguinds_lan_low_latency").apply {
                setReferenceCounted(false)
                acquire()
            }
        }.getOrNull() ?: return null
        sharedWifiLock = lock
        wifiLockRefCount = 1
        lock
    }

    fun releaseLowLatencyWifiLock() = synchronized(wifiLockLock) {
        if (wifiLockRefCount > 0) wifiLockRefCount--
        if (wifiLockRefCount == 0) {
            runCatching {
                if (sharedWifiLock?.isHeld == true) sharedWifiLock?.release()
            }
            sharedWifiLock = null
        }
    }
}
