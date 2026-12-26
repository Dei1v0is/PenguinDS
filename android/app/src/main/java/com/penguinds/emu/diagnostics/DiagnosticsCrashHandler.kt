package com.penguinds.emu.diagnostics

import android.content.Context
import android.os.Build
import android.util.Log
import com.penguinds.emu.NativeBridge
import org.json.JSONObject
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/**
 * Captura minima de crashes Java/Kotlin y coordinacion con el archivo de crash nativo
 * (escrito de forma async-signal-safe en C++ mediante sigaltstack + write()).
 * Siempre delega en el handler previo/por defecto.
 */
object DiagnosticsCrashHandler {
    private const val TAG = "PenguinDS-crash"
    private const val PENDING_DIR = "diagnostics_pending_crash"
    private const val JAVA_CRASH_PREFIX = "java_crash_"
    const val NATIVE_CRASH_FILE = "native_crash.log"
    private const val MARKER_FILE = "active_session.json"
    private const val MAX_STACK_CHARS = 8_192

    @Volatile
    private var installed = false
    private var previousHandler: Thread.UncaughtExceptionHandler? = null

    fun pendingDir(context: Context): File =
        File(context.applicationContext.filesDir, PENDING_DIR).apply { mkdirs() }

    fun nativeCrashFile(context: Context): File =
        File(pendingDir(context), NATIVE_CRASH_FILE)

    fun install(context: Context) {
        if (installed) return
        val appCtx = context.applicationContext
        val dir = pendingDir(appCtx)

        // 1. Instalar manejador nativo primero (para que ARMJIT_Memory::RegisterFaultHandler
        //    encadene por encima y capture primero los fallos esperados de FastMemory).
        if (NativeBridge.loadError == null) {
            val nativePath = File(dir, NATIVE_CRASH_FILE).absolutePath
            runCatching {
                NativeBridge.diagInstallCrashHandler(nativePath)
            }.onFailure {
                Log.w(TAG, "No se pudo instalar el manejador nativo de crashes", it)
            }
        }

        // 2. Instalar handler Java/Kotlin delegando siempre en el anterior.
        previousHandler = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
            runCatching { writeJavaCrash(appCtx, thread, throwable) }
            val prev = previousHandler
            if (prev != null) {
                prev.uncaughtException(thread, throwable)
            } else {
                android.os.Process.killProcess(android.os.Process.myPid())
            }
        }
        installed = true
    }

    fun writeActiveSessionMarker(context: Context, packageName: String, sessionId: String, folderUri: String) {
        runCatching {
            val obj = JSONObject()
                .put("packageName", packageName)
                .put("sessionId", sessionId)
                .put("folderUri", folderUri)
                .put("utc", utcIsoNow())
                .put("pid", android.os.Process.myPid())
            File(pendingDir(context), MARKER_FILE).writeText(obj.toString())
        }
    }

    fun clearActiveSessionMarker(context: Context) {
        runCatching {
            File(pendingDir(context), MARKER_FILE).delete()
        }
    }

    fun readActiveSessionMarker(context: Context): JSONObject? {
        val file = File(pendingDir(context), MARKER_FILE)
        if (!file.exists()) return null
        return runCatching { JSONObject(file.readText()) }.getOrNull()
    }

    fun listPendingCrashFiles(context: Context): List<File> {
        val dir = pendingDir(context)
        return dir.listFiles { f ->
            f.isFile && f.length() > 0L &&
                (f.name.startsWith(JAVA_CRASH_PREFIX) || f.name == NATIVE_CRASH_FILE)
        }?.sortedBy { it.lastModified() }.orEmpty()
    }

    private fun writeJavaCrash(context: Context, thread: Thread, throwable: Throwable) {
        val dir = pendingDir(context)
        val ts = System.currentTimeMillis()
        val out = File(dir, "$JAVA_CRASH_PREFIX$ts.json")
        val sw = StringWriter()
        throwable.printStackTrace(PrintWriter(sw))
        val stack = sw.toString().take(MAX_STACK_CHARS)
        val obj = JSONObject()
            .put("type", "java_crash")
            .put("utc", utcIsoNow())
            .put("thread", thread.name.take(64))
            .put("exceptionClass", throwable.javaClass.name)
            .put("message", (throwable.message ?: "").take(512))
            .put("sdkInt", Build.VERSION.SDK_INT)
            .put("stackTrace", stack)
        out.writeText(obj.toString())
    }

    private fun utcIsoNow(): String {
        val fmt = SimpleDateFormat("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'", Locale.US)
        fmt.timeZone = TimeZone.getTimeZone("UTC")
        return fmt.format(Date())
    }
}
