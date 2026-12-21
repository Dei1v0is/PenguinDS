package com.penguinds.emu.data

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.NetworkRequest
import android.net.wifi.WifiInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.SystemClock
import android.util.Log
import com.penguinds.emu.NativeBridge
import com.penguinds.emu.NativeEmulatorBridge
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.net.Inet4Address
import java.net.NetworkInterface

data class WifiNetworkInfo(
    val connected: Boolean,
    val localIp: String,
    val broadcastIp: String,
    val interfaceName: String = "",
    val networkHandle: Long = 0L,
    val hasInternet: Boolean = true,
    val isHotspot: Boolean = false,
    val frequencyMhz: Int = 0,
    val rssiDbm: Int = 0,
    val linkSpeedMbps: Int = 0,
)

class MultiplayerManager(private val context: Context) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val _status = MutableStateFlow(MultiplayerStatus())
    val status: StateFlow<MultiplayerStatus> = _status.asStateFlow()

    private val cm: ConnectivityManager? =
        context.applicationContext.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
    private var pollJob: Job? = null
    private var multicastLock: WifiManager.MulticastLock? = null
    private var wifiLock: WifiManager.WifiLock? = null
    private val lockGuard = Any()
    private val callbacks = mutableListOf<ConnectivityManager.NetworkCallback>()
    private var callbacksRegistered = false

    @Volatile
    private var cachedNetworkInfo: WifiNetworkInfo? = null
    @Volatile
    private var lastNetworkInfoAtMs: Long = 0L
    @Volatile
    private var lastLoggedNetworkKey: String = ""
    @Volatile
    private var lastNativeNetworkKey: String = ""
    @Volatile
    private var smoothedRssiDbm: Int = 0

    private fun registerNetworkCallbacksIfNeeded() {
        val manager = cm ?: return
        synchronized(lockGuard) {
            if (callbacksRegistered) return
            callbacksRegistered = true
            val transports = listOf(
                NetworkCapabilities.TRANSPORT_WIFI,
                NetworkCapabilities.TRANSPORT_ETHERNET,
            )
            for (transport in transports) {
                runCatching {
                    // Quitar NET_CAPABILITY_INTERNET para detectar routers Wi-Fi sin salida a internet.
                    val request = NetworkRequest.Builder()
                        .addTransportType(transport)
                        .removeCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                        .build()
                    val callback = object : ConnectivityManager.NetworkCallback() {
                        override fun onAvailable(network: Network) {
                            onNetworkChanged()
                        }

                        override fun onCapabilitiesChanged(network: Network, caps: NetworkCapabilities) {
                            onNetworkChanged()
                        }

                        override fun onLinkPropertiesChanged(network: Network, lp: android.net.LinkProperties) {
                            onNetworkChanged()
                        }

                        override fun onLost(network: Network) {
                            onNetworkChanged()
                        }
                    }
                    manager.registerNetworkCallback(request, callback)
                    callbacks.add(callback)
                }.onFailure { err ->
                    Log.w("PenguinDS-mp", "No se pudo registrar NetworkCallback($transport)", err)
                }
            }
        }
    }

    private fun unregisterNetworkCallbacks() {
        val manager = cm ?: return
        synchronized(lockGuard) {
            for (callback in callbacks) {
                runCatching { manager.unregisterNetworkCallback(callback) }
            }
            callbacks.clear()
            callbacksRegistered = false
        }
    }

    private fun onNetworkChanged() {
        val net = getNetworkInfo()
        syncNetworkToNative(net, force = false)
        if (_status.value.inSession || _status.value.discovering) {
            val json = if (NativeEmulatorBridge.isAvailable) NativeBridge.mpGetStatusJson() else ""
            _status.value = statusFromNetAndJson(net, json)
        }
    }

    private fun computeBroadcastIpv4(inet: Inet4Address, prefixLen: Int): String {
        val bytes = inet.address
        val ipInt = ((bytes[0].toInt() and 0xFF) shl 24) or
            ((bytes[1].toInt() and 0xFF) shl 16) or
            ((bytes[2].toInt() and 0xFF) shl 8) or
            (bytes[3].toInt() and 0xFF)
        val mask = when {
            prefixLen in 1..30 -> (-1 shl (32 - prefixLen))
            prefixLen == 31 -> 0xFFFFFFFE.toInt()
            prefixLen >= 32 -> 0xFFFFFFFF.toInt()
            else -> 0xFFFFFF00.toInt()
        }
        val bcast = ipInt or mask.inv()
        return "${(bcast ushr 24) and 0xFF}.${(bcast ushr 16) and 0xFF}.${(bcast ushr 8) and 0xFF}.${bcast and 0xFF}"
    }

    private fun findLanNetworkFromConnectivity(): Pair<Network, NetworkCapabilities>? {
        val manager = cm ?: return null
        var wifiFallback: Pair<Network, NetworkCapabilities>? = null
        @Suppress("DEPRECATION")
        val all = runCatching { manager.allNetworks }.getOrNull().orEmpty()
        for (net in all) {
            val caps = manager.getNetworkCapabilities(net) ?: continue
            if (!caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)) continue
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) {
                return net to caps
            }
            if (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && wifiFallback == null) {
                wifiFallback = net to caps
            }
        }
        val active = manager.activeNetwork
        if (active != null) {
            val caps = manager.getNetworkCapabilities(active)
            if (caps != null && caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN) &&
                (caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                    caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET))
            ) {
                return active to caps
            }
        }
        return wifiFallback
    }

    private fun readWifiTelemetry(caps: NetworkCapabilities?): Triple<Int, Int, Int> {
        var freqMhz = 0
        var rssiDbm = 0
        var linkSpeedMbps = 0
        runCatching {
            val infoFromCaps = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                caps?.transportInfo as? WifiInfo
            } else {
                null
            }
            val wm = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
            @Suppress("DEPRECATION")
            val wifiInfo = infoFromCaps ?: wm?.connectionInfo
            if (wifiInfo != null) {
                if (wifiInfo.frequency > 0) freqMhz = wifiInfo.frequency
                if (wifiInfo.rssi in -126..-1) rssiDbm = wifiInfo.rssi
                if (wifiInfo.linkSpeed > 0) linkSpeedMbps = wifiInfo.linkSpeed
            }
            if (rssiDbm == 0 && Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                val sig = caps?.signalStrength ?: NetworkCapabilities.SIGNAL_STRENGTH_UNSPECIFIED
                if (sig in -126..-1) rssiDbm = sig
            }
        }
        // Suavizado EMA para evitar que el badge de senal parpadee con el RSSI instantaneo.
        val rawRssi = rssiDbm
        if (rawRssi in -126..-1) {
            val prev = smoothedRssiDbm
            smoothedRssiDbm = if (prev !in -126..-1) rawRssi else (prev * 3 + rawRssi + 2) / 4
            rssiDbm = smoothedRssiDbm
        } else {
            smoothedRssiDbm = 0
        }
        return Triple(freqMhz, rssiDbm, linkSpeedMbps)
    }

    private fun isHotspotInterfaceName(name: String): Boolean =
        name.startsWith("ap") || name.startsWith("swlan") ||
            name.startsWith("softap") || name.startsWith("rndis")

    private fun isLanInterfaceName(name: String): Boolean =
        name.startsWith("wlan") || name.startsWith("eth") || isHotspotInterfaceName(name)

    fun getNetworkInfo(): WifiNetworkInfo {
        registerNetworkCallbacksIfNeeded()
        val lanPair = findLanNetworkFromConnectivity()
        val lanNetwork = lanPair?.first
        val lanCaps = lanPair?.second
        val lanLinkProps = lanNetwork?.let { runCatching { cm?.getLinkProperties(it) }.getOrNull() }
        val lanIfaceName = lanLinkProps?.interfaceName?.lowercase().orEmpty()

        var foundIp = ""
        var foundBroadcast = ""
        var foundIface = ""
        var foundFromLanNetwork = false

        // Priorizar la direccion IPv4 de la interfaz LAN reportada por ConnectivityManager
        // (funciona incluso en routers sin internet aunque datos moviles 4G/5G sigan activos).
        runCatching {
            val interfaces = NetworkInterface.getNetworkInterfaces() ?: return@runCatching
            val ifaceList = interfaces.toList()

            fun extractIpv4(iface: NetworkInterface): Pair<String, String>? {
                if (!iface.isUp || iface.isLoopback) return null
                for (addr in iface.interfaceAddresses) {
                    val inet = addr.address
                    if (inet is Inet4Address && !inet.isLoopbackAddress) {
                        val ip = inet.hostAddress.orEmpty()
                        if (ip.isEmpty() || ip.startsWith("169.254.")) continue
                        val bcast = addr.broadcast?.hostAddress
                            ?.takeIf { it.isNotEmpty() }
                            ?: computeBroadcastIpv4(inet, addr.networkPrefixLength.toInt())
                        return ip to bcast
                    }
                }
                return null
            }

            if (lanIfaceName.isNotEmpty()) {
                val exact = ifaceList.firstOrNull { it.name.lowercase() == lanIfaceName }
                val pair = exact?.let(::extractIpv4)
                if (pair != null) {
                    foundIp = pair.first
                    foundBroadcast = pair.second
                    foundIface = exact.name.lowercase()
                    foundFromLanNetwork = true
                }
            }

            if (foundIp.isEmpty() && lanLinkProps != null) {
                for (la in lanLinkProps.linkAddresses) {
                    val inet = la.address
                    if (inet is Inet4Address && !inet.isLoopbackAddress) {
                        val ip = inet.hostAddress.orEmpty()
                        if (ip.isNotEmpty() && !ip.startsWith("169.254.")) {
                            foundIp = ip
                            foundBroadcast = computeBroadcastIpv4(inet, la.prefixLength)
                            foundIface = lanIfaceName
                            foundFromLanNetwork = true
                            break
                        }
                    }
                }
            }

            // Fallback para Hotspot / SoftAP (ap0, swlan0, wlan1) o dispositivos sin ConnectivityManager LAN.
            if (foundIp.isEmpty()) {
                for (iface in ifaceList) {
                    val name = iface.name.lowercase()
                    if (!isLanInterfaceName(name)) continue
                    val pair = extractIpv4(iface) ?: continue
                    foundIp = pair.first
                    foundBroadcast = pair.second
                    foundIface = name
                    if (isHotspotInterfaceName(name)) break
                }
            }
        }

        val isHotspot = !foundFromLanNetwork && isHotspotInterfaceName(foundIface)
        val hasInternet = foundFromLanNetwork && lanCaps != null &&
            lanCaps.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET) &&
            lanCaps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
        val isPrivateIpv4 = foundIp.startsWith("192.168.") ||
            foundIp.startsWith("10.") ||
            Regex("^172\\.(1[6-9]|2\\d|3[01])\\.").containsMatchIn(foundIp)
        val connected = foundFromLanNetwork || (foundIp.isNotEmpty() && (isLanInterfaceName(foundIface) || isPrivateIpv4))

        val (freqMhz, rssiDbm, linkSpeedMbps) = if (foundFromLanNetwork &&
            lanCaps?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true
        ) {
            readWifiTelemetry(lanCaps)
        } else {
            smoothedRssiDbm = 0
            Triple(0, 0, 0)
        }

        val handle = if (foundFromLanNetwork && lanNetwork != null) {
            runCatching { lanNetwork.networkHandle }.getOrDefault(0L)
        } else {
            0L
        }

        val info = WifiNetworkInfo(
            connected = connected,
            localIp = foundIp,
            broadcastIp = foundBroadcast.ifEmpty { "255.255.255.255" },
            interfaceName = foundIface,
            networkHandle = handle,
            hasInternet = hasInternet,
            isHotspot = isHotspot,
            frequencyMhz = freqMhz,
            rssiDbm = rssiDbm,
            linkSpeedMbps = linkSpeedMbps,
        )
        cachedNetworkInfo = info
        lastNetworkInfoAtMs = SystemClock.elapsedRealtime()

        val logKey = "${info.connected}|${info.localIp}|${info.broadcastIp}|${info.interfaceName}|${info.networkHandle}|${info.hasInternet}|${info.isHotspot}|${info.frequencyMhz}|${info.rssiDbm / 5}"
        if (logKey != lastLoggedNetworkKey) {
            lastLoggedNetworkKey = logKey
            Log.i(
                "PenguinDS-mp",
                "NetInfo conn=${info.connected} iface=${info.interfaceName.ifEmpty { "-" }} " +
                    "ip=${info.localIp.ifEmpty { "-" }} bcast=${info.broadcastIp} handle=${info.networkHandle} " +
                    "internet=${info.hasInternet} hotspot=${info.isHotspot} freq=${info.frequencyMhz}MHz " +
                    "rssi=${info.rssiDbm}dBm link=${info.linkSpeedMbps}Mbps",
            )
        }
        return info
    }

    private fun syncNetworkToNative(net: WifiNetworkInfo, force: Boolean) {
        if (!NativeEmulatorBridge.isAvailable) return
        val key = "${net.localIp}|${net.broadcastIp}|${net.networkHandle}"
        if (force || key != lastNativeNetworkKey) {
            lastNativeNetworkKey = key
            NativeBridge.mpSetNetworkInfo(net.localIp, net.broadcastIp, net.networkHandle)
        }
    }

    private fun statusFromNetAndJson(net: WifiNetworkInfo, json: String): MultiplayerStatus =
        MultiplayerStatus.fromNativeJson(
            json = json,
            wifiConnected = net.connected,
            localIp = net.localIp,
            broadcastIp = net.broadcastIp,
            wifiHasInternet = net.hasInternet,
            wifiIsHotspot = net.isHotspot,
            wifiFrequencyMhz = net.frequencyMhz,
            wifiRssiDbm = net.rssiDbm,
            wifiLinkSpeedMbps = net.linkSpeedMbps,
        )

    private fun getCachedNetworkInfo(maxAgeMs: Long): WifiNetworkInfo {
        val cached = cachedNetworkInfo
        val age = SystemClock.elapsedRealtime() - lastNetworkInfoAtMs
        return if (cached != null && age in 0L..maxAgeMs) cached else getNetworkInfo()
    }

    private fun acquireNetworkLocks() {
        synchronized(lockGuard) {
            val wm = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
            if (multicastLock?.isHeld != true) {
                runCatching {
                    val lock = multicastLock ?: wm?.createMulticastLock("penguinds-mp-discovery")?.apply {
                        setReferenceCounted(false)
                    }
                    lock?.acquire()
                    multicastLock = lock
                }.onFailure { err ->
                    Log.w("PenguinDS-mp", "No se pudo adquirir MulticastLock", err)
                }
            }
            if (wifiLock?.isHeld != true) {
                runCatching {
                    @Suppress("DEPRECATION")
                    val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                        WifiManager.WIFI_MODE_FULL_LOW_LATENCY
                    } else {
                        WifiManager.WIFI_MODE_FULL_HIGH_PERF
                    }
                    val lock = wifiLock ?: wm?.createWifiLock(mode, "penguinds-mp-low-latency")?.apply {
                        setReferenceCounted(false)
                    }
                    lock?.acquire()
                    wifiLock = lock
                }.onFailure { err ->
                    Log.w("PenguinDS-mp", "No se pudo adquirir WifiLock de baja latencia", err)
                }
            }
        }
    }

    private fun releaseNetworkLocks() {
        synchronized(lockGuard) {
            runCatching {
                if (wifiLock?.isHeld == true) {
                    wifiLock?.release()
                }
            }
            runCatching {
                if (multicastLock?.isHeld == true) {
                    multicastLock?.release()
                }
            }
        }
    }

    fun applyMacSeed(seed: Int) {
        if (!NativeEmulatorBridge.isAvailable || seed == 0) return
        NativeBridge.mpSetMacSeed(seed)
    }

    fun startDiscovery(port: Int) {
        val net = getNetworkInfo()
        if (!net.connected) {
            _status.value = _status.value.copy(
                wifiConnected = false,
                wifiHasInternet = net.hasInternet,
                wifiIsHotspot = net.isHotspot,
                wifiFrequencyMhz = net.frequencyMhz,
                wifiBandLabel = MultiplayerValidation.bandLabelFromFrequency(net.frequencyMhz),
                wifiRssiDbm = net.rssiDbm,
                wifiLinkSpeedMbps = net.linkSpeedMbps,
                localIp = net.localIp,
                broadcastIp = net.broadcastIp,
                lastError = MultiplayerError.NO_WIFI,
            )
            return
        }
        if (!NativeEmulatorBridge.isAvailable) return
        acquireNetworkLocks()
        syncNetworkToNative(net, force = true)
        val safePort = MultiplayerStatus.normalizePort(port)
        val started = NativeBridge.mpStartDiscovery(safePort, net.broadcastIp)
        if (!started) {
            if (!_status.value.inSession) {
                releaseNetworkLocks()
            }
            _status.value = _status.value.copy(
                discovering = false,
                lastError = MultiplayerError.BIND_FAILED,
            )
            refreshNow()
            return
        }
        startPolling()
        refreshNow()
    }

    fun stopDiscovery() {
        if (NativeEmulatorBridge.isAvailable) {
            NativeBridge.mpStopDiscovery()
        }
        val active = _status.value.inSession
        if (!active) {
            stopPolling()
            releaseNetworkLocks()
        }
        refreshNow()
    }

    suspend fun hostRoom(
        playerName: String,
        maxPlayers: Int,
        port: Int,
        mode: MultiplayerMode,
        latencyPreset: MultiplayerLatencyPreset,
    ): MultiplayerError = withContext(Dispatchers.IO) {
        val net = getNetworkInfo()
        if (!net.connected) {
            _status.value = _status.value.copy(
                wifiConnected = false,
                wifiHasInternet = net.hasInternet,
                wifiIsHotspot = net.isHotspot,
                wifiFrequencyMhz = net.frequencyMhz,
                wifiBandLabel = MultiplayerValidation.bandLabelFromFrequency(net.frequencyMhz),
                wifiRssiDbm = net.rssiDbm,
                wifiLinkSpeedMbps = net.linkSpeedMbps,
                localIp = net.localIp,
                broadcastIp = net.broadcastIp,
                lastError = MultiplayerError.NO_WIFI,
            )
            return@withContext MultiplayerError.NO_WIFI
        }
        if (!MultiplayerValidation.isValidPort(port)) {
            return@withContext MultiplayerError.INVALID_PORT
        }
        if (!NativeEmulatorBridge.isAvailable) return@withContext MultiplayerError.SOCKET_FAILED
        acquireNetworkLocks()
        syncNetworkToNative(net, force = true)
        val ok = NativeBridge.mpHostRoom(
            playerName = playerName.trim().ifEmpty { "Host" },
            maxPlayers = MultiplayerStatus.normalizeMaxPlayers(maxPlayers),
            port = port,
            mode = mode.nativeCode,
            recvTimeoutMs = latencyPreset.recvTimeoutMs,
            broadcastIp = net.broadcastIp,
        )
        if (ok) {
            startPolling()
            refreshNow()
            MultiplayerError.NONE
        } else {
            refreshNow()
            val err = _status.value.lastError
            if (err != MultiplayerError.NONE) err else MultiplayerError.BIND_FAILED
        }
    }

    suspend fun joinRoom(
        playerName: String,
        hostIp: String,
        port: Int,
        mode: MultiplayerMode,
        latencyPreset: MultiplayerLatencyPreset,
    ): MultiplayerError = withContext(Dispatchers.IO) {
        val net = getNetworkInfo()
        if (!net.connected) {
            _status.value = _status.value.copy(
                wifiConnected = false,
                wifiHasInternet = net.hasInternet,
                wifiIsHotspot = net.isHotspot,
                wifiFrequencyMhz = net.frequencyMhz,
                wifiBandLabel = MultiplayerValidation.bandLabelFromFrequency(net.frequencyMhz),
                wifiRssiDbm = net.rssiDbm,
                wifiLinkSpeedMbps = net.linkSpeedMbps,
                localIp = net.localIp,
                broadcastIp = net.broadcastIp,
                lastError = MultiplayerError.NO_WIFI,
            )
            return@withContext MultiplayerError.NO_WIFI
        }
        val cleanIp = hostIp.trim()
        if (!MultiplayerValidation.isValidIpv4(cleanIp)) {
            return@withContext MultiplayerError.INVALID_IP
        }
        if (!MultiplayerValidation.isValidPort(port)) {
            return@withContext MultiplayerError.INVALID_PORT
        }
        if (!NativeEmulatorBridge.isAvailable) return@withContext MultiplayerError.SOCKET_FAILED
        acquireNetworkLocks()
        syncNetworkToNative(net, force = true)
        val code = NativeBridge.mpJoinRoom(
            playerName = playerName.trim().ifEmpty { "Player" },
            hostIp = cleanIp,
            port = port,
            mode = mode.nativeCode,
            recvTimeoutMs = latencyPreset.recvTimeoutMs,
        )
        val result = MultiplayerError.fromNative(code)
        if (result == MultiplayerError.NONE) {
            startPolling()
        } else if (!_status.value.discovering) {
            releaseNetworkLocks()
        }
        refreshNow()
        result
    }

    fun leaveSession() {
        if (NativeEmulatorBridge.isAvailable) {
            NativeBridge.mpLeaveSession()
        }
        if (!_status.value.discovering) {
            stopPolling()
            releaseNetworkLocks()
        }
        refreshNow()
    }

    fun refreshNow() {
        refreshInternal(forceNetwork = true)
    }

    private fun refreshInternal(forceNetwork: Boolean) {
        val net = if (forceNetwork) getNetworkInfo() else getCachedNetworkInfo(maxAgeMs = 10_000L)
        syncNetworkToNative(net, force = false)
        val json = if (NativeEmulatorBridge.isAvailable) NativeBridge.mpGetStatusJson() else ""
        _status.value = statusFromNetAndJson(net, json)
    }

    fun startPolling() {
        if (pollJob?.isActive == true) return
        pollJob = scope.launch {
            while (isActive) {
                refreshInternal(forceNetwork = false)
                // En partida (fuera del escaner de salas) reducir polling para no cargar CPU/GC.
                val intervalMs = if (_status.value.discovering) 750L else 3000L
                delay(intervalMs)
            }
        }
    }

    fun stopPollingIfIdle() {
        if (!_status.value.inSession && !_status.value.discovering) {
            stopPolling()
            releaseNetworkLocks()
        }
    }

    private fun stopPolling() {
        pollJob?.cancel()
        pollJob = null
    }

    fun release() {
        stopPolling()
        unregisterNetworkCallbacks()
        if (NativeEmulatorBridge.isAvailable) {
            NativeBridge.mpStopDiscovery()
            NativeBridge.mpLeaveSession()
        }
        releaseNetworkLocks()
    }
}
