package com.penguinds.emu.data

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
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
)

class MultiplayerManager(private val context: Context) {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private val _status = MutableStateFlow(MultiplayerStatus())
    val status: StateFlow<MultiplayerStatus> = _status.asStateFlow()

    private var pollJob: Job? = null
    private var multicastLock: WifiManager.MulticastLock? = null
    private val lockGuard = Any()

    fun getNetworkInfo(): WifiNetworkInfo {
        val cm = context.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
        val network = cm?.activeNetwork
        val caps = network?.let { cm.getNetworkCapabilities(it) }
        val isLanTransport = caps != null && (
            caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                caps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
            )
        var foundIp = ""
        var foundBroadcast = ""
        runCatching {
            val interfaces = NetworkInterface.getNetworkInterfaces() ?: return@runCatching
            while (interfaces.hasMoreElements()) {
                val iface = interfaces.nextElement()
                if (!iface.isUp || iface.isLoopback) continue
                val name = iface.name.lowercase()
                val looksWifi = name.startsWith("wlan") || name.startsWith("eth") ||
                    name.startsWith("ap") || name.startsWith("swlan")
                for (addr in iface.interfaceAddresses) {
                    val inet = addr.address
                    if (inet is Inet4Address && !inet.isLoopbackAddress) {
                        val ip = inet.hostAddress.orEmpty()
                        val bcast = addr.broadcast?.hostAddress.orEmpty()
                        if (looksWifi || foundIp.isEmpty()) {
                            foundIp = ip
                            foundBroadcast = bcast
                            if (looksWifi) break
                        }
                    }
                }
                if (foundIp.isNotEmpty() && looksWifi) break
            }
        }
        return WifiNetworkInfo(
            connected = isLanTransport || foundIp.startsWith("192.168.") || foundIp.startsWith("10."),
            localIp = foundIp,
            broadcastIp = foundBroadcast.ifEmpty { "255.255.255.255" },
        )
    }

    private fun acquireMulticastLock() {
        synchronized(lockGuard) {
            if (multicastLock?.isHeld == true) return
            runCatching {
                val wm = context.applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
                val lock = multicastLock ?: wm?.createMulticastLock("penguinds-mp-discovery")?.apply {
                    setReferenceCounted(false)
                }
                lock?.acquire()
                multicastLock = lock
            }.onFailure { err ->
                Log.w("PenguinDS-mp", "No se pudo adquirir MulticastLock", err)
            }
        }
    }

    private fun releaseMulticastLock() {
        synchronized(lockGuard) {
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
                localIp = net.localIp,
                broadcastIp = net.broadcastIp,
                lastError = MultiplayerError.NO_WIFI,
            )
            return
        }
        if (!NativeEmulatorBridge.isAvailable) return
        acquireMulticastLock()
        val safePort = MultiplayerStatus.normalizePort(port)
        NativeBridge.mpStartDiscovery(safePort, net.broadcastIp)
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
            releaseMulticastLock()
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
        acquireMulticastLock()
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
        acquireMulticastLock()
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
            releaseMulticastLock()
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
            releaseMulticastLock()
        }
        refreshNow()
    }

    fun refreshNow() {
        val net = getNetworkInfo()
        val json = if (NativeEmulatorBridge.isAvailable) NativeBridge.mpGetStatusJson() else ""
        _status.value = MultiplayerStatus.fromNativeJson(
            json = json,
            wifiConnected = net.connected,
            localIp = net.localIp,
            broadcastIp = net.broadcastIp,
        )
    }

    fun startPolling() {
        if (pollJob?.isActive == true) return
        pollJob = scope.launch {
            while (isActive) {
                refreshNow()
                delay(750L)
            }
        }
    }

    fun stopPollingIfIdle() {
        if (!_status.value.inSession && !_status.value.discovering) {
            stopPolling()
            releaseMulticastLock()
        }
    }

    private fun stopPolling() {
        pollJob?.cancel()
        pollJob = null
    }

    fun release() {
        stopPolling()
        if (NativeEmulatorBridge.isAvailable) {
            NativeBridge.mpStopDiscovery()
            NativeBridge.mpLeaveSession()
        }
        releaseMulticastLock()
    }
}
