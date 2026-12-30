package com.penguinds.emu.diagnostics

data class DiagnosticsLimits(
    val maxDurationMinutes: Int = DEFAULT_MAX_DURATION_MIN, // 0 = sin limite (con tope duro de tamano)
    val maxSizeMb: Int = DEFAULT_MAX_SIZE_MB,
    val sampleIntervalMs: Long = DEFAULT_SAMPLE_INTERVAL_MS,
    val includeGameName: Boolean = true,
) {
    val maxDurationMs: Long
        get() = if (maxDurationMinutes <= 0) Long.MAX_VALUE else maxDurationMinutes.coerceAtMost(HARD_MAX_DURATION_MIN) * 60_000L

    val maxSizeBytes: Long
        get() = maxSizeMb.coerceIn(MIN_SIZE_MB, HARD_MAX_SIZE_MB).toLong() * 1024L * 1024L

    companion object {
        const val DEFAULT_MAX_DURATION_MIN = 15
        const val DEFAULT_MAX_SIZE_MB = 100
        const val MIN_SIZE_MB = 10
        const val HARD_MAX_SIZE_MB = 500
        const val HARD_MAX_DURATION_MIN = 240
        const val DEFAULT_SAMPLE_INTERVAL_MS = 1000L
        const val MIN_FREE_SPACE_SAFETY_BYTES = 128L * 1024L * 1024L
        const val MAX_SESSION_FILE_ROTATE_BYTES = 8L * 1024L * 1024L
        const val MAX_EXPORT_ZIP_BYTES = 256L * 1024L * 1024L
        val DURATION_PRESETS_MIN = listOf(5, 15, 30, 60, 0)
        val SIZE_PRESETS_MB = listOf(50, 100, 250, 500)
    }
}

enum class DiagnosticsFolderStatus {
    NOT_CONFIGURED,
    READY,
    PERMISSION_REVOKED,
    DELETED_OR_UNMOUNTED,
    LOW_SPACE,
    IO_ERROR,
}

data class DiagnosticsSessionMeta(
    val sessionId: String,
    val startUtcIso: String,
    val startMonoMs: Long,
    val romIdHash: String = "",
    val gameName: String = "",
    val biosPresent: Boolean = false,
    val backend: String = "software+gles3",
    val jitEnabled: Boolean = false,
    val scaleFactor: Int = 1,
    val profileApplied: String = "default",
    val multiplayerRole: String = "none",
)

data class DiagnosticsStatus(
    val isRecording: Boolean = false,
    val activePackageName: String = "",
    val folderUri: String? = null,
    val folderDisplayName: String = "",
    val folderStatus: DiagnosticsFolderStatus = DiagnosticsFolderStatus.NOT_CONFIGURED,
    val elapsedMs: Long = 0L,
    val bytesWritten: Long = 0L,
    val droppedEvents: Long = 0L,
    val droppedSamples: Long = 0L,
    val stopReason: String = "",
    val lastError: String = "",
    val limits: DiagnosticsLimits = DiagnosticsLimits(),
    val pendingCrashImportedCount: Int = 0,
    val availableFreeBytes: Long = -1L,
    val hasActivePackage: Boolean = false,
    val activeGameName: String = "",
    val lastGameName: String = "",
)
