package com.penguinds.emu.diagnostics

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.net.Uri
import android.os.BatteryManager
import android.os.Build
import android.os.Debug
import android.os.PowerManager
import android.os.Process
import android.os.StatFs
import android.os.SystemClock
import android.util.Log
import android.view.WindowManager
import androidx.core.content.FileProvider
import androidx.core.net.toUri
import androidx.documentfile.provider.DocumentFile
import com.penguinds.emu.NativeBridge
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

/**
 * Controlador de diagnostico opcional (desactivado por defecto).
 * - Comprobacion atomica barata cuando esta desactivado.
 * - Hilo dedicado de baja prioridad (THREAD_PRIORITY_BACKGROUND) con cola acotada.
 * - Sin I/O ni bloqueos en hilos de emulacion, render, audio o red.
 * - Escribe en carpeta SAF elegida por el usuario (ACTION_OPEN_DOCUMENT_TREE).
 * - Nunca guarda audio del microfono, capturas, pulsaciones concretas, IPs, MAC, SSID/BSSID ni rutas completas de ROM.
 */
object DiagnosticsManager {
    private const val TAG = "PenguinDS-diag"
    private const val EXPORT_DIR_NAME = "diagnostics_exports"
    private const val EVENT_QUEUE_CAP = 512

    private val recordingAtomic = AtomicBoolean(false)
    private val appPausedAtomic = AtomicBoolean(false)
    private val mpActiveAtomic = AtomicBoolean(false)
    private val droppedEventsAtomic = AtomicLong(0L)
    private val droppedSamplesAtomic = AtomicLong(0L)
    private val packageSeqAtomic = AtomicLong(0L)
    private val sessionSeqAtomic = AtomicLong(0L)

    private val _status = MutableStateFlow(DiagnosticsStatus())
    val status: StateFlow<DiagnosticsStatus> = _status.asStateFlow()

    private val eventQueue = ArrayBlockingQueue<String>(EVENT_QUEUE_CAP)

    @Volatile
    private var appContext: Context? = null

    @Volatile
    private var writerThread: Thread? = null

    @Volatile
    private var stopRequested = false

    @Volatile
    private var stopReasonPending = "user_stopped"

    @Volatile
    private var activeLimits = DiagnosticsLimits()

    @Volatile
    private var activeFolderUri: Uri? = null

    @Volatile
    private var activePackageDoc: DocumentFile? = null

    @Volatile
    private var activePackageName: String = ""

    @Volatile
    private var activeSessionDirDoc: DocumentFile? = null
    private var cachedEventsDoc: DocumentFile? = null
    private var cachedEventsDocPart: Int = -1
    private var cachedEventsDocBytes: Long = 0L
    private var cachedSamplesDoc: DocumentFile? = null
    private var cachedSamplesDocPart: Int = -1
    private var cachedSamplesDocBytes: Long = 0L
    private var lastUiUpdateMonoMs: Long = 0L
    private var lastFlushMonoMs: Long = 0L

    @Volatile
    private var activeSessionMeta: DiagnosticsSessionMeta? = null

    private val stateLock = Any()
    private var sessionStartUtc: String = ""
    private var sessionStartMonoMs: Long = 0L
    private var bytesWritten: Long = 0L
    private var lastSampleElapsedMs: Long = 0L
    private var samplePartIndex: Int = 0
    private var eventPartIndex: Int = 0
    private var lastError: String = ""
    private var importedCrashesCount: Int = 0
    private val packageFiles = LinkedHashSet<String>()
    private val gamesPlayed = LinkedHashSet<String>()
    private var lastRecordedGameName: String = ""
    private val fpsSamplesWindow = ArrayList<Float>(120)
    private var minFpsObserved = Float.MAX_VALUE
    private var maxFpsObserved = 0f
    private var totalFramesSamples = 0L
    private var lastProcCpuTicks = -1L
    private var lastProcSampleMonoMs = 0L

    fun init(context: Context) {
        val ctx = context.applicationContext
        appContext = ctx
        DiagnosticsCrashHandler.install(ctx)
        if (NativeBridge.loadError == null) {
            NativeBridge.diagSetEnabled(false)
        }
    }

    fun isRecording(): Boolean = recordingAtomic.get()

    fun setAppPaused(paused: Boolean) {
        appPausedAtomic.set(paused)
        recordEvent("lifecycle", if (paused) "app_paused" else "app_resumed")
    }

    fun setIncludeGameName(enabled: Boolean) {
        synchronized(stateLock) {
            activeLimits = activeLimits.copy(includeGameName = enabled)
            if (!enabled) {
                _status.value = _status.value.copy(
                    limits = activeLimits,
                    activeGameName = "",
                    lastGameName = "",
                )
            } else {
                _status.value = _status.value.copy(limits = activeLimits)
            }
        }
    }

    fun sanitizeGameName(raw: String): String {
        val base = raw.substringAfterLast('/').substringAfterLast('\\')
            .replace(Regex("[\\u0000-\\u001F\\u007F]"), " ")
            .trim()
        val withoutExt = if (base.endsWith(".nds", ignoreCase = true) || base.endsWith(".zip", ignoreCase = true)) {
            base.substringBeforeLast('.')
        } else {
            base
        }
        return withoutExt.replace(Regex("\\s+"), " ").trim().take(80)
    }

    private fun uniqueChildName(parent: DocumentFile, baseName: String): String {
        if (parent.findFile(baseName) == null) return baseName
        for (i in 2..999) {
            val candidate = "$baseName-$i"
            if (parent.findFile(candidate) == null) return candidate
        }
        return "$baseName-${System.nanoTime()}"
    }

    private fun uniqueZipFile(dir: File, baseName: String): File {
        var candidate = File(dir, "$baseName.zip")
        var idx = 2
        while (candidate.exists() && idx < 1000) {
            candidate = File(dir, "$baseName-$idx.zip")
            idx++
        }
        return candidate
    }

    fun hashRomIdentifier(romFileName: String, uriString: String): String {
        // Solo hash anonimo corto; nunca guarda la ruta completa ni el nombre de archivo.
        val md = MessageDigest.getInstance("SHA-256")
        val digest = md.digest("$romFileName|$uriString".toByteArray(Charsets.UTF_8))
        return digest.take(8).joinToString("") { "%02x".format(it) }
    }

    fun validateFolder(context: Context, uriString: String?): Pair<DiagnosticsFolderStatus, String> {
        if (uriString.isNullOrBlank()) return DiagnosticsFolderStatus.NOT_CONFIGURED to ""
        val uri = uriString.toUri()
        val hasPerm = context.contentResolver.persistedUriPermissions.any {
            it.uri == uri && it.isReadPermission && it.isWritePermission
        }
        if (!hasPerm) return DiagnosticsFolderStatus.PERMISSION_REVOKED to ""

        val tree = runCatching { DocumentFile.fromTreeUri(context, uri) }.getOrNull()
        if (tree == null || !tree.exists() || !tree.isDirectory) {
            return DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED to ""
        }
        if (!tree.canWrite()) {
            return DiagnosticsFolderStatus.PERMISSION_REVOKED to (tree.name.orEmpty())
        }
        val freeBytes = queryAvailableBytes(context)
        if (freeBytes in 0L until DiagnosticsLimits.MIN_FREE_SPACE_SAFETY_BYTES) {
            return DiagnosticsFolderStatus.LOW_SPACE to (tree.name.orEmpty())
        }
        return DiagnosticsFolderStatus.READY to (tree.name.orEmpty())
    }

    fun refreshFolderStatus(context: Context, uriString: String?) {
        val (folderSt, name) = validateFolder(context, uriString)
        val freeBytes = queryAvailableBytes(context)
        _status.value = _status.value.copy(
            folderUri = uriString,
            folderDisplayName = name,
            folderStatus = folderSt,
            availableFreeBytes = freeBytes,
        )
    }

    fun startRecording(
        context: Context,
        folderUriString: String?,
        limits: DiagnosticsLimits,
    ): Boolean {
        val appCtx = context.applicationContext
        appContext = appCtx
        if (recordingAtomic.get()) return true

        val (folderSt, displayName) = validateFolder(appCtx, folderUriString)
        if (folderSt != DiagnosticsFolderStatus.READY || folderUriString.isNullOrBlank()) {
            val errMsg = when (folderSt) {
                DiagnosticsFolderStatus.NOT_CONFIGURED -> "no_folder"
                DiagnosticsFolderStatus.PERMISSION_REVOKED -> "permission_revoked"
                DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED -> "folder_missing"
                DiagnosticsFolderStatus.LOW_SPACE -> "low_space"
                else -> "io_error"
            }
            _status.value = _status.value.copy(
                isRecording = false,
                folderUri = folderUriString,
                folderDisplayName = displayName,
                folderStatus = folderSt,
                lastError = errMsg,
                availableFreeBytes = queryAvailableBytes(appCtx),
            )
            return false
        }

        val uri = folderUriString.toUri()
        val tree = runCatching { DocumentFile.fromTreeUri(appCtx, uri) }.getOrNull()
        if (tree == null || !tree.exists() || !tree.canWrite()) {
            _status.value = _status.value.copy(
                isRecording = false,
                folderStatus = DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED,
                lastError = "folder_missing",
            )
            return false
        }

        val stamp = folderStampNow()
        val seq = packageSeqAtomic.incrementAndGet()
        val pkgName = uniqueChildName(tree, "penguinds-diag-$stamp-$seq")
        val pkgDoc = runCatching { tree.createDirectory(pkgName) }.getOrNull()
        if (pkgDoc == null) {
            _status.value = _status.value.copy(
                isRecording = false,
                folderStatus = DiagnosticsFolderStatus.IO_ERROR,
                lastError = "create_dir_failed",
            )
            return false
        }

        synchronized(stateLock) {
            activeFolderUri = uri
            activePackageDoc = pkgDoc
            activePackageName = pkgName
            activeLimits = limits
            sessionStartUtc = utcIsoNow()
            sessionStartMonoMs = SystemClock.elapsedRealtime()
            bytesWritten = 0L
            lastSampleElapsedMs = 0L
            samplePartIndex = 0
            eventPartIndex = 0
            lastError = ""
            importedCrashesCount = 0
            packageFiles.clear()
            gamesPlayed.clear()
            lastRecordedGameName = ""
            fpsSamplesWindow.clear()
            minFpsObserved = Float.MAX_VALUE
            maxFpsObserved = 0f
            totalFramesSamples = 0L
            lastProcCpuTicks = -1L
            lastProcSampleMonoMs = 0L
            stopRequested = false
            stopReasonPending = "user_stopped"
            eventQueue.clear()
            droppedEventsAtomic.set(0L)
            droppedSamplesAtomic.set(0L)
        }

        recordingAtomic.set(true)
        if (NativeBridge.loadError == null) {
            NativeBridge.diagSetEnabled(true)
        }
        DiagnosticsCrashHandler.writeActiveSessionMarker(appCtx, pkgName, "boot", folderUriString)

        val thread = Thread({ writerLoop(appCtx, displayName) }, "penguinds-diag-writer")
        thread.priority = Thread.MIN_PRIORITY
        writerThread = thread
        thread.start()

        recordEvent("support", "recording_started", "maxMin=${limits.maxDurationMinutes};maxMb=${limits.maxSizeMb}")
        _status.value = DiagnosticsStatus(
            isRecording = true,
            activePackageName = pkgName,
            folderUri = folderUriString,
            folderDisplayName = displayName,
            folderStatus = DiagnosticsFolderStatus.READY,
            elapsedMs = 0L,
            bytesWritten = 0L,
            limits = limits,
            availableFreeBytes = queryAvailableBytes(appCtx),
            hasActivePackage = true,
        )
        return true
    }

    fun stopRecording(reason: String = "user_stopped") {
        if (!recordingAtomic.get() && writerThread == null) return
        stopReasonPending = reason
        stopRequested = true
        if (NativeBridge.loadError == null) {
            NativeBridge.diagSetEnabled(false)
        }
        val t = writerThread
        if (t != null && t !== Thread.currentThread()) {
            runCatching { t.join(2_000L) }
        }
        writerThread = null
    }

    fun startEmulationSession(
        romIdHash: String,
        biosPresent: Boolean,
        jitEnabled: Boolean,
        multiplayerRole: String,
        gameName: String = "",
    ) {
        if (!recordingAtomic.get()) return
        val seq = sessionSeqAtomic.incrementAndGet()
        val sessionId = "s-${folderStampNow()}-$seq"
        val safeGame = synchronized(stateLock) {
            if (activeLimits.includeGameName) sanitizeGameName(gameName) else ""
        }
        val meta = DiagnosticsSessionMeta(
            sessionId = sessionId,
            startUtcIso = utcIsoNow(),
            startMonoMs = SystemClock.elapsedRealtime(),
            romIdHash = romIdHash,
            gameName = safeGame,
            biosPresent = biosPresent,
            backend = "software+gles3",
            jitEnabled = jitEnabled,
            scaleFactor = 1,
            profileApplied = "default",
            multiplayerRole = multiplayerRole,
        )
        synchronized(stateLock) {
            activeSessionMeta = meta
            activeSessionDirDoc = null
            cachedEventsDoc = null
            cachedEventsDocPart = -1
            cachedEventsDocBytes = 0L
            cachedSamplesDoc = null
            cachedSamplesDocPart = -1
            cachedSamplesDocBytes = 0L
            samplePartIndex = 0
            eventPartIndex = 0
            fpsSamplesWindow.clear()
            minFpsObserved = Float.MAX_VALUE
            maxFpsObserved = 0f
            totalFramesSamples = 0L
            if (safeGame.isNotBlank()) {
                gamesPlayed.add(safeGame)
                lastRecordedGameName = safeGame
            }
        }
        mpActiveAtomic.set(multiplayerRole == "host" || multiplayerRole == "client" || multiplayerRole == "p2p")
        _status.value = _status.value.copy(
            activeGameName = safeGame,
            lastGameName = if (safeGame.isNotBlank()) safeGame else _status.value.lastGameName,
        )
        appContext?.let { ctx ->
            activeFolderUri?.toString()?.let { fUri ->
                DiagnosticsCrashHandler.writeActiveSessionMarker(ctx, activePackageName, sessionId, fUri)
            }
        }
        val gameDetail = if (safeGame.isNotBlank()) ";game=${safeGame.replace(';', ',')}" else ""
        recordEvent(
            "session",
            "session_start",
            "id=$sessionId;romHash=$romIdHash$gameDetail;bios=$biosPresent;jit=$jitEnabled;mp=$multiplayerRole",
        )
    }

    fun endEmulationSession(reason: String = "normal") {
        if (!recordingAtomic.get()) return
        val meta = synchronized(stateLock) { activeSessionMeta } ?: return
        recordEvent("session", "session_end", "id=${meta.sessionId};reason=$reason")
        mpActiveAtomic.set(false)
        synchronized(stateLock) {
            activeSessionMeta = null
            activeSessionDirDoc = null
            cachedEventsDoc = null
            cachedEventsDocPart = -1
            cachedEventsDocBytes = 0L
            cachedSamplesDoc = null
            cachedSamplesDocPart = -1
            cachedSamplesDocBytes = 0L
        }
        _status.value = _status.value.copy(activeGameName = "")
    }

    fun recordEvent(category: String, action: String, detail: String = "") {
        // Rama atomica unica cuando esta desactivado.
        if (!recordingAtomic.get()) return
        val obj = JSONObject()
            .put("monoMs", SystemClock.elapsedRealtime())
            .put("utc", utcIsoNow())
            .put("category", category)
            .put("action", action)
        if (detail.isNotEmpty()) {
            obj.put("detail", detail.take(256))
        }
        if (!eventQueue.offer(obj.toString())) {
            droppedEventsAtomic.incrementAndGet()
        }
    }

    fun buildShareZip(context: Context): Uri? {
        val appCtx = context.applicationContext
        val pkgDoc = synchronized(stateLock) { activePackageDoc }
            ?: return null
        val pkgName = synchronized(stateLock) { activePackageName }.ifBlank { "penguinds-diag" }
        val freeBytes = queryAvailableBytes(appCtx)
        if (freeBytes in 0L until DiagnosticsLimits.MIN_FREE_SPACE_SAFETY_BYTES) {
            _status.value = _status.value.copy(lastError = "low_space")
            return null
        }

        val exportDir = File(appCtx.cacheDir, EXPORT_DIR_NAME).apply { mkdirs() }
        // Limpiar ZIPs antiguos para no acumular cache.
        exportDir.listFiles { f -> f.isFile && f.name.endsWith(".zip") }?.forEach {
            if (System.currentTimeMillis() - it.lastModified() > 24 * 60 * 60 * 1000L) it.delete()
        }
        val zipFile = uniqueZipFile(exportDir, pkgName)
        var totalAdded = 0L
        return runCatching {
            ZipOutputStream(BufferedOutputStream(FileOutputStream(zipFile))).use { zos ->
                totalAdded = zipDocumentTree(appCtx, pkgDoc, pkgName, zos, 0L)
            }
            if (totalAdded <= 0L) {
                zipFile.delete()
                return null
            }
            FileProvider.getUriForFile(
                appCtx,
                "${appCtx.packageName}.fileprovider",
                zipFile,
            )
        }.onFailure {
            Log.e(TAG, "Fallo generando ZIP de diagnostico", it)
            zipFile.delete()
            _status.value = _status.value.copy(lastError = "zip_failed")
        }.getOrNull()
    }

    fun deleteActivePackage(context: Context): Boolean {
        stopRecording("deleted_by_user")
        val doc = synchronized(stateLock) {
            val d = activePackageDoc
            activePackageDoc = null
            activePackageName = ""
            activeSessionDirDoc = null
            activeSessionMeta = null
            packageFiles.clear()
            gamesPlayed.clear()
            lastRecordedGameName = ""
            bytesWritten = 0L
            lastSampleElapsedMs = 0L
            d
        }
        val deleted = runCatching { doc?.delete() == true }.getOrDefault(false)
        val exportDir = File(context.applicationContext.cacheDir, EXPORT_DIR_NAME)
        runCatching { exportDir.listFiles()?.forEach { it.delete() } }
        DiagnosticsCrashHandler.clearActiveSessionMarker(context)
        _status.value = _status.value.copy(
            isRecording = false,
            activePackageName = "",
            bytesWritten = 0L,
            elapsedMs = 0L,
            stopReason = "deleted_by_user",
            hasActivePackage = false,
            activeGameName = "",
            lastGameName = "",
        )
        return deleted
    }

    fun openFolderIntent(folderUriString: String?): Intent? {
        if (folderUriString.isNullOrBlank()) return null
        return Intent(Intent.ACTION_VIEW).apply {
            setDataAndType(folderUriString.toUri(), "vnd.android.document/directory")
            addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
    }

    private fun writerLoop(context: Context, folderDisplayName: String) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND)
        val pkgDoc = synchronized(stateLock) { activePackageDoc } ?: return
        val limits = activeLimits
        val sessionsDir = runCatching { pkgDoc.createDirectory("sesiones") }.getOrNull()
        val crashesDir = runCatching { pkgDoc.createDirectory("crashes") }.getOrNull()

        // Escribir device.json al inicio.
        val deviceJson = buildDeviceJson(context)
        writeDocumentBytes(context, pkgDoc, "device.json", "application/json", deviceJson.toString(2).toByteArray(Charsets.UTF_8))
        synchronized(stateLock) { packageFiles.add("device.json") }

        // Importar crashes pendientes de ejecuciones previas si existen.
        if (crashesDir != null) {
            importPendingCrashes(context, crashesDir)
        }

        val eventBatch = ArrayList<String>(128)
        val sampleBatch = StringBuilder(4096)
        var lastSpaceCheckMonoMs = 0L
        var lastFreeBytes = queryAvailableBytes(context)
        var finalReason = "user_stopped"
        lastFlushMonoMs = SystemClock.elapsedRealtime()
        lastUiUpdateMonoMs = lastFlushMonoMs

        try {
            while (!stopRequested) {
                val nowMono = SystemClock.elapsedRealtime()
                val elapsed = nowMono - sessionStartMonoMs
                if (elapsed >= limits.maxDurationMs) {
                    finalReason = "max_duration_reached"
                    break
                }
                if (bytesWritten >= limits.maxSizeBytes) {
                    finalReason = "max_size_reached"
                    break
                }
                val isMp = mpActiveAtomic.get()
                // En multijugador reducir drasticamente llamadas IPC SAF/ContentProvider para no bajar FPS.
                val flushIntervalMs = if (isMp) 6_000L else 4_000L
                val sampleIntervalMs = if (isMp) maxOf(limits.sampleIntervalMs, 2_000L) else limits.sampleIntervalMs

                if (nowMono - lastSpaceCheckMonoMs >= 10_000L) {
                    lastSpaceCheckMonoMs = nowMono
                    lastFreeBytes = queryAvailableBytes(context)
                    if (lastFreeBytes in 0L until DiagnosticsLimits.MIN_FREE_SPACE_SAFETY_BYTES) {
                        finalReason = "low_space"
                        lastError = "low_space"
                        break
                    }
                    if (!pkgDoc.exists() || !pkgDoc.canWrite()) {
                        finalReason = "folder_unavailable"
                        lastError = "folder_missing"
                        _status.value = _status.value.copy(
                            folderStatus = DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED,
                            lastError = "folder_missing",
                        )
                        break
                    }
                }

                // Drenar eventos discretos Kotlin + nativos al buffer en RAM.
                while (eventBatch.size < 256) {
                    val line = eventQueue.poll() ?: break
                    eventBatch.add(line)
                }
                if (NativeBridge.loadError == null && (eventBatch.size < 256) &&
                    (nowMono - lastFlushMonoMs >= flushIntervalMs || !isMp)) {
                    val nativeEvents = runCatching { NativeBridge.diagDrainEventsJsonl() }.getOrDefault("")
                    if (nativeEvents.isNotBlank()) {
                        nativeEvents.lineSequence().filter { it.isNotBlank() }.forEach {
                            eventBatch.add(it)
                        }
                    }
                }

                // Muestreo periodico suspendido cuando la app esta en pausa (cero CPU en segundo plano).
                if (!appPausedAtomic.get() && (nowMono - lastSampleElapsedMs) >= sampleIntervalMs) {
                    lastSampleElapsedMs = nowMono
                    sampleBatch.append(buildSampleJson(context, nowMono, skipHeavyHeapWalk = isMp)).append('\n')
                }

                val shouldFlush = (nowMono - lastFlushMonoMs >= flushIntervalMs) ||
                    eventBatch.size >= 64 || sampleBatch.length >= 16_384
                if (shouldFlush && (eventBatch.isNotEmpty() || sampleBatch.isNotEmpty())) {
                    lastFlushMonoMs = nowMono
                    val currentSessionDir = ensureSessionDir(sessionsDir)
                    if (currentSessionDir != null) {
                        if (eventBatch.isNotEmpty()) {
                            val payload = eventBatch.joinToString("\n", postfix = "\n").toByteArray(Charsets.UTF_8)
                            eventBatch.clear()
                            val evDoc = getOrCreateEventsDoc(currentSessionDir)
                            if (evDoc == null || !appendToCachedDoc(context, evDoc, payload, isEvents = true)) {
                                finalReason = "io_error"
                                lastError = "write_failed"
                                break
                            }
                        }
                        if (sampleBatch.isNotEmpty()) {
                            val payload = sampleBatch.toString().toByteArray(Charsets.UTF_8)
                            sampleBatch.setLength(0)
                            val sDoc = getOrCreateSamplesDoc(currentSessionDir)
                            if (sDoc == null || !appendToCachedDoc(context, sDoc, payload, isEvents = false)) {
                                finalReason = "io_error"
                                lastError = "write_failed"
                                break
                            }
                        }
                    }
                }

                if (nowMono - lastUiUpdateMonoMs >= 2_000L) {
                    lastUiUpdateMonoMs = nowMono
                    updateUiStatus(folderDisplayName, elapsed, lastFreeBytes, isRec = true, reason = "")
                }
                Thread.sleep(if (isMp) 1_000L else 500L)
            }
            // Volcar remanente pendiente al detener grabacion.
            val currentSessionDir = ensureSessionDir(sessionsDir)
            if (currentSessionDir != null) {
                if (NativeBridge.loadError == null) {
                    val nativeEvents = runCatching { NativeBridge.diagDrainEventsJsonl() }.getOrDefault("")
                    if (nativeEvents.isNotBlank()) {
                        nativeEvents.lineSequence().filter { it.isNotBlank() }.forEach { eventBatch.add(it) }
                    }
                }
                if (eventBatch.isNotEmpty()) {
                    val payload = eventBatch.joinToString("\n", postfix = "\n").toByteArray(Charsets.UTF_8)
                    getOrCreateEventsDoc(currentSessionDir)?.let { appendToCachedDoc(context, it, payload, isEvents = true) }
                }
                if (sampleBatch.isNotEmpty()) {
                    val payload = sampleBatch.toString().toByteArray(Charsets.UTF_8)
                    getOrCreateSamplesDoc(currentSessionDir)?.let { appendToCachedDoc(context, it, payload, isEvents = false) }
                }
            }
            if (stopRequested) {
                finalReason = stopReasonPending
            }
        } catch (t: Throwable) {
            Log.e(TAG, "Error en hilo de diagnostico", t)
            finalReason = "io_error"
            lastError = t.javaClass.simpleName
        } finally {
            recordingAtomic.set(false)
            if (NativeBridge.loadError == null) {
                runCatching { NativeBridge.diagSetEnabled(false) }
            }
            val endMono = SystemClock.elapsedRealtime()
            val totalElapsed = (endMono - sessionStartMonoMs).coerceAtLeast(0L)
            runCatching { writeFinalSummaries(context, pkgDoc, sessionsDir, finalReason, totalElapsed) }
            DiagnosticsCrashHandler.clearActiveSessionMarker(context)
            updateUiStatus(
                folderDisplayName,
                totalElapsed,
                queryAvailableBytes(context),
                isRec = false,
                reason = finalReason,
            )
        }
    }

    private fun ensureSessionDir(sessionsDir: DocumentFile?): DocumentFile? {
        if (sessionsDir == null) return null
        synchronized(stateLock) {
            activeSessionDirDoc?.let { return it }
            val desired = activeSessionMeta?.sessionId ?: "general"
            val name = if (activeSessionMeta == null) {
                desired
            } else {
                uniqueChildName(sessionsDir, desired)
            }
            val created = runCatching {
                sessionsDir.findFile(name) ?: sessionsDir.createDirectory(name)
            }.getOrNull()
            if (created != null) {
                activeSessionDirDoc = created
                packageFiles.add("sesiones/$name/")
            }
            return created
        }
    }

    private fun importPendingCrashes(context: Context, crashesDir: DocumentFile) {
        val marker = DiagnosticsCrashHandler.readActiveSessionMarker(context)
        val pendingFiles = DiagnosticsCrashHandler.listPendingCrashFiles(context)
        var imported = 0
        for (file in pendingFiles) {
            val content = runCatching { file.readBytes() }.getOrNull() ?: continue
            if (content.isEmpty()) continue
            val ok = writeDocumentBytes(context, crashesDir, file.name, "text/plain", content)
            if (ok) {
                synchronized(stateLock) { packageFiles.add("crashes/${file.name}") }
                file.delete()
                imported++
            }
        }
        if (marker != null && imported > 0) {
            val note = marker.put("abnormalExit", true).toString(2).toByteArray(Charsets.UTF_8)
            writeDocumentBytes(context, crashesDir, "previous_session_abnormal.json", "application/json", note)
            synchronized(stateLock) { packageFiles.add("crashes/previous_session_abnormal.json") }
        }
        synchronized(stateLock) { importedCrashesCount = imported }
    }

    private fun buildDeviceJson(context: Context): JSONObject {
        val pkgInfo = runCatching {
            context.packageManager.getPackageInfo(context.packageName, 0)
        }.getOrNull()
        val versionCode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            pkgInfo?.longVersionCode ?: 0L
        } else {
            @Suppress("DEPRECATION")
            pkgInfo?.versionCode?.toLong() ?: 0L
        }
        val dm = context.resources.displayMetrics
        val wm = context.getSystemService(Context.WINDOW_SERVICE) as? WindowManager
        val refreshRate = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            runCatching {
                @Suppress("DEPRECATION")
                wm?.defaultDisplay?.refreshRate ?: 0f
            }.getOrDefault(0f)
        } else {
            runCatching {
                @Suppress("DEPRECATION")
                wm?.defaultDisplay?.refreshRate ?: 0f
            }.getOrDefault(0f)
        }
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        am?.getMemoryInfo(memInfo)

        val gpuJson = if (NativeBridge.loadError == null) {
            runCatching { JSONObject(NativeBridge.diagGetGpuInfoJson()) }.getOrDefault(JSONObject())
        } else {
            JSONObject()
        }

        val batteryIntent = runCatching {
            context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        }.getOrNull()
        val level = batteryIntent?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
        val scale = batteryIntent?.getIntExtra(BatteryManager.EXTRA_SCALE, -1) ?: -1
        val batteryPct = if (level >= 0 && scale > 0) (level * 100f) / scale else -1f
        val powerMgr = context.getSystemService(Context.POWER_SERVICE) as? PowerManager
        val thermalStatus = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            runCatching { powerMgr?.currentThermalStatus ?: -1 }.getOrDefault(-1)
        } else -1

        return JSONObject()
            .put("appVersion", pkgInfo?.versionName.orEmpty())
            .put("versionCode", versionCode)
            .put("androidVersion", Build.VERSION.RELEASE)
            .put("sdkInt", Build.VERSION.SDK_INT)
            .put("manufacturer", Build.MANUFACTURER)
            .put("model", Build.MODEL)
            .put("socModel", if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) Build.SOC_MODEL else "unavailable")
            .put("abis", JSONArray(Build.SUPPORTED_ABIS.toList()))
            .put("densityDpi", dm.densityDpi)
            .put("density", dm.density.toDouble())
            .put("widthPx", dm.widthPixels)
            .put("heightPx", dm.heightPixels)
            .put("refreshRateHz", refreshRate.toDouble())
            .put("totalRamBytes", memInfo.totalMem)
            .put("availableRamBytes", memInfo.availMem)
            .put("availableStorageBytes", queryAvailableBytes(context))
            .put("batteryPercent", batteryPct.toDouble())
            .put("thermalStatus", thermalStatus)
            .put("gpu", gpuJson)
            .put("gpuUtilizationNote", "unavailable_no_public_api")
    }

    private fun buildSampleJson(context: Context, nowMonoMs: Long, skipHeavyHeapWalk: Boolean = false): String {
        val obj = JSONObject()
            .put("monoMs", nowMonoMs)
            .put("elapsedMs", nowMonoMs - sessionStartMonoMs)
        val activeGame = synchronized(stateLock) { activeSessionMeta?.gameName.orEmpty() }
        if (activeGame.isNotBlank()) {
            obj.put("game", activeGame)
        }

        val nativeSnap = if (NativeBridge.loadError == null) {
            runCatching { JSONObject(NativeBridge.diagGetSnapshotJson()) }.getOrNull()
        } else null
        if (nativeSnap != null) {
            obj.put("native", nativeSnap)
            val fps = nativeSnap.optDouble("emuFps", 0.0).toFloat()
            if (nativeSnap.optBoolean("emuActive", false) && fps > 0f) {
                synchronized(stateLock) {
                    if (fpsSamplesWindow.size < 3600) fpsSamplesWindow.add(fps)
                    if (fps < minFpsObserved) minFpsObserved = fps
                    if (fps > maxFpsObserved) maxFpsObserved = fps
                    totalFramesSamples++
                }
            }
            val ticks = nativeSnap.optLong("procUtimeTicks", 0L) + nativeSnap.optLong("procStimeTicks", 0L)
            if (lastProcCpuTicks >= 0L && nowMonoMs > lastProcSampleMonoMs) {
                val deltaTicks = (ticks - lastProcCpuTicks).coerceAtLeast(0L)
                val deltaSec = (nowMonoMs - lastProcSampleMonoMs) / 1000.0
                // CLK_TCK tipico en Android Linux = 100 Hz.
                val cpuPct = if (deltaSec > 0.0) (deltaTicks / 100.0 / deltaSec) * 100.0 else 0.0
                obj.put("processCpuPctEst", cpuPct)
            }
            lastProcCpuTicks = ticks
            lastProcSampleMonoMs = nowMonoMs
        }

        val rt = Runtime.getRuntime()
        val am = context.getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager
        val memInfo = ActivityManager.MemoryInfo()
        am?.getMemoryInfo(memInfo)
        obj.put("javaHeapUsedBytes", rt.totalMemory() - rt.freeMemory())
        obj.put("javaHeapMaxBytes", rt.maxMemory())
        if (!skipHeavyHeapWalk) {
            obj.put("nativeHeapAllocatedBytes", Debug.getNativeHeapAllocatedSize())
        }
        obj.put("sysAvailMemBytes", memInfo.availMem)
        obj.put("sysLowMemory", memInfo.lowMemory)
        obj.put("droppedKotlinEvents", droppedEventsAtomic.get())
        obj.put("droppedSamples", droppedSamplesAtomic.get())
        return obj.toString()
    }

    private fun writeFinalSummaries(
        context: Context,
        pkgDoc: DocumentFile,
        sessionsDir: DocumentFile?,
        reason: String,
        elapsedMs: Long,
    ) {
        val avgFps: Float
        val low1Pct: Float
        val minFps: Float
        val maxFps: Float
        val crashesImported: Int
        val filesList: List<String>
        val gamesList: List<String>
        val sessionGameName: String
        synchronized(stateLock) {
            crashesImported = importedCrashesCount
            filesList = packageFiles.toList()
            gamesList = gamesPlayed.toList()
            sessionGameName = activeSessionMeta?.gameName.orEmpty()
            if (fpsSamplesWindow.isEmpty()) {
                avgFps = 0f; low1Pct = 0f; minFps = 0f; maxFps = 0f
            } else {
                val sorted = fpsSamplesWindow.sorted()
                avgFps = sorted.average().toFloat()
                val idx = ((sorted.size - 1) * 0.01f).toInt().coerceIn(0, sorted.lastIndex)
                low1Pct = sorted[idx]
                minFps = minFpsObserved
                maxFps = maxFpsObserved
            }
        }

        val summaryObj = JSONObject()
            .put("packageName", activePackageName)
            .put("gameName", sessionGameName)
            .put("gamesPlayed", JSONArray(gamesList))
            .put("startUtc", sessionStartUtc)
            .put("endUtc", utcIsoNow())
            .put("elapsedMs", elapsedMs)
            .put("bytesWritten", bytesWritten)
            .put("stopReason", reason)
            .put("avgFps", avgFps.toDouble())
            .put("low1PctFps", low1Pct.toDouble())
            .put("minFps", minFps.toDouble())
            .put("maxFps", maxFps.toDouble())
            .put("droppedEvents", droppedEventsAtomic.get())
            .put("droppedSamples", droppedSamplesAtomic.get())
            .put("crashesImported", crashesImported)

        val currentSessDir = synchronized(stateLock) { activeSessionDirDoc }
            ?: sessionsDir?.findFile("general")
        if (currentSessDir != null) {
            writeDocumentBytes(
                context,
                currentSessDir,
                "summary.json",
                "application/json",
                summaryObj.toString(2).toByteArray(Charsets.UTF_8),
            )
        }

        val manifestObj = JSONObject()
            .put("schemaVersion", 1)
            .put("packageName", activePackageName)
            .put("gameName", sessionGameName)
            .put("gamesPlayed", JSONArray(gamesList))
            .put("startUtc", sessionStartUtc)
            .put("endUtc", utcIsoNow())
            .put("elapsedMs", elapsedMs)
            .put("bytesWritten", bytesWritten)
            .put("maxDurationMinutes", activeLimits.maxDurationMinutes)
            .put("maxSizeMb", activeLimits.maxSizeMb)
            .put("sampleIntervalMs", activeLimits.sampleIntervalMs)
            .put("includeGameName", activeLimits.includeGameName)
            .put("stopReason", reason)
            .put("files", JSONArray(filesList))
        writeDocumentBytes(
            context,
            pkgDoc,
            "manifest.json",
            "application/json",
            manifestObj.toString(2).toByteArray(Charsets.UTF_8),
        )

        val txt = buildString {
            appendLine("PenguinDS Diagnostic Package")
            appendLine("Package: $activePackageName")
            appendLine("Start (UTC): $sessionStartUtc")
            appendLine("End (UTC): ${utcIsoNow()}")
            appendLine("Duration: ${elapsedMs / 1000}s")
            appendLine("Stop reason: $reason")
            appendLine("Bytes written: $bytesWritten")
            appendLine("Games played: ${if (gamesList.isEmpty()) "none" else gamesList.joinToString(", ")}")
            appendLine("FPS avg/1%low/min/max: %.1f / %.1f / %.1f / %.1f".format(Locale.US, avgFps, low1Pct, minFps, maxFps))
            appendLine("Dropped events/samples: ${droppedEventsAtomic.get()} / ${droppedSamplesAtomic.get()}")
            appendLine("Imported crashes: $crashesImported")
            appendLine("GPU utilization: unavailable (no reliable public Android API)")
            appendLine("Privacy: no mic audio, screen contents, keypresses, IPs, MAC, SSID, BSSID or full ROM paths recorded.")
        }
        writeDocumentBytes(context, pkgDoc, "summary.txt", "text/plain", txt.toByteArray(Charsets.UTF_8))
    }

    private fun getOrCreateEventsDoc(dir: DocumentFile): DocumentFile? {
        synchronized(stateLock) {
            if (cachedEventsDoc != null && cachedEventsDocPart == eventPartIndex) return cachedEventsDoc
            val name = if (eventPartIndex == 0) "events.jsonl" else "events_$eventPartIndex.jsonl"
            val doc = runCatching { dir.findFile(name) ?: dir.createFile("application/x-ndjson", name) }.getOrNull()
            cachedEventsDoc = doc
            cachedEventsDocPart = eventPartIndex
            cachedEventsDocBytes = 0L
            return doc
        }
    }

    private fun getOrCreateSamplesDoc(dir: DocumentFile): DocumentFile? {
        synchronized(stateLock) {
            if (cachedSamplesDoc != null && cachedSamplesDocPart == samplePartIndex) return cachedSamplesDoc
            val name = if (samplePartIndex == 0) "samples.jsonl" else "samples_$samplePartIndex.jsonl"
            val doc = runCatching { dir.findFile(name) ?: dir.createFile("application/x-ndjson", name) }.getOrNull()
            cachedSamplesDoc = doc
            cachedSamplesDocPart = samplePartIndex
            cachedSamplesDocBytes = 0L
            return doc
        }
    }

    private fun appendToCachedDoc(
        context: Context,
        target: DocumentFile,
        data: ByteArray,
        isEvents: Boolean,
    ): Boolean = runCatching {
        context.contentResolver.openOutputStream(target.uri, "wa")?.use { out ->
            out.write(data)
            out.flush()
        } ?: return false
        synchronized(stateLock) {
            bytesWritten += data.size.toLong()
            if (isEvents) {
                cachedEventsDocBytes += data.size.toLong()
                if (cachedEventsDocBytes >= DiagnosticsLimits.MAX_SESSION_FILE_ROTATE_BYTES) {
                    eventPartIndex++
                    cachedEventsDoc = null
                    cachedEventsDocPart = -1
                    cachedEventsDocBytes = 0L
                }
            } else {
                cachedSamplesDocBytes += data.size.toLong()
                if (cachedSamplesDocBytes >= DiagnosticsLimits.MAX_SESSION_FILE_ROTATE_BYTES) {
                    samplePartIndex++
                    cachedSamplesDoc = null
                    cachedSamplesDocPart = -1
                    cachedSamplesDocBytes = 0L
                }
            }
        }
        true
    }.getOrDefault(false)

    private fun writeDocumentBytes(
        context: Context,
        dir: DocumentFile,
        fileName: String,
        mime: String,
        data: ByteArray,
    ): Boolean = runCatching {
        val target = dir.findFile(fileName) ?: dir.createFile(mime, fileName) ?: return false
        context.contentResolver.openOutputStream(target.uri, "wt")?.use { out ->
            out.write(data)
            out.flush()
        } ?: return false
        synchronized(stateLock) { bytesWritten += data.size.toLong() }
        true
    }.getOrDefault(false)

    private fun appendDocumentBytes(
        context: Context,
        dir: DocumentFile,
        fileName: String,
        mime: String,
        data: ByteArray,
    ): Boolean = runCatching {
        val target = dir.findFile(fileName) ?: dir.createFile(mime, fileName) ?: return false
        context.contentResolver.openOutputStream(target.uri, "wa")?.use { out ->
            out.write(data)
            out.flush()
        } ?: return false
        synchronized(stateLock) { bytesWritten += data.size.toLong() }
        true
    }.getOrDefault(false)

    private fun zipDocumentTree(
        context: Context,
        doc: DocumentFile,
        prefix: String,
        zos: ZipOutputStream,
        currentBytes: Long,
    ): Long {
        var total = currentBytes
        val children = runCatching { doc.listFiles() }.getOrNull() ?: return total
        for (child in children) {
            val childName = child.name ?: continue
            val entryPath = "$prefix/$childName"
            if (child.isDirectory) {
                total = zipDocumentTree(context, child, entryPath, zos, total)
            } else if (child.isFile) {
                if (total + child.length() > DiagnosticsLimits.MAX_EXPORT_ZIP_BYTES) break
                val entry = ZipEntry(entryPath)
                zos.putNextEntry(entry)
                context.contentResolver.openInputStream(child.uri)?.use { input ->
                    val buf = ByteArray(8192)
                    while (true) {
                        val read = input.read(buf)
                        if (read <= 0) break
                        total += read
                        if (total > DiagnosticsLimits.MAX_EXPORT_ZIP_BYTES) break
                        zos.write(buf, 0, read)
                    }
                }
                zos.closeEntry()
            }
        }
        return total
    }

    private fun queryAvailableBytes(context: Context): Long = runCatching {
        StatFs(context.filesDir.absolutePath).availableBytes
    }.getOrDefault(-1L)

    private fun updateUiStatus(
        folderDisplayName: String,
        elapsedMs: Long,
        freeBytes: Long,
        isRec: Boolean,
        reason: String,
    ) {
        _status.value = DiagnosticsStatus(
            isRecording = isRec,
            activePackageName = synchronized(stateLock) { activePackageName },
            folderUri = synchronized(stateLock) { activeFolderUri?.toString() },
            folderDisplayName = folderDisplayName,
            folderStatus = if (lastError == "folder_missing") {
                DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED
            } else if (lastError == "low_space") {
                DiagnosticsFolderStatus.LOW_SPACE
            } else {
                DiagnosticsFolderStatus.READY
            },
            elapsedMs = elapsedMs,
            bytesWritten = synchronized(stateLock) { bytesWritten },
            droppedEvents = droppedEventsAtomic.get(),
            droppedSamples = droppedSamplesAtomic.get(),
            stopReason = reason,
            lastError = synchronized(stateLock) { lastError },
            limits = activeLimits,
            pendingCrashImportedCount = synchronized(stateLock) { importedCrashesCount },
            availableFreeBytes = freeBytes,
            hasActivePackage = synchronized(stateLock) { activePackageDoc != null },
            activeGameName = synchronized(stateLock) { activeSessionMeta?.gameName.orEmpty() },
            lastGameName = synchronized(stateLock) { lastRecordedGameName },
        )
    }

    private fun utcIsoNow(): String {
        val fmt = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'", Locale.US)
        fmt.timeZone = TimeZone.getTimeZone("UTC")
        return fmt.format(Date())
    }

    private fun folderStampNow(): String {
        val fmt = SimpleDateFormat("yyyyMMdd-HHmmss-SSS", Locale.US)
        fmt.timeZone = TimeZone.getTimeZone("UTC")
        return fmt.format(Date())
    }
}
