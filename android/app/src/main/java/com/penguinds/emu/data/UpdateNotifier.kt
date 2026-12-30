package com.penguinds.emu.data

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.job.JobInfo
import android.app.job.JobParameters
import android.app.job.JobScheduler
import android.app.job.JobService
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.util.Log
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import com.penguinds.emu.MainActivity
import com.penguinds.emu.R
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

object UpdateNotifier {
    const val CHANNEL_ID = "penguinds_updates"
    const val EXTRA_OPEN_UPDATES = "com.penguinds.app.OPEN_UPDATES"
    private const val JOB_ID = 4201
    private const val NOTIFICATION_ID = 4202
    private const val CHECK_INTERVAL_MS = 6L * 60L * 60L * 1000L
    private const val CHECK_FLEX_MS = 60L * 60L * 1000L

    fun ensureChannel(context: Context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val manager = context.getSystemService(NotificationManager::class.java) ?: return
        val existing = manager.getNotificationChannel(CHANNEL_ID)
        if (existing != null) return
        val channel = NotificationChannel(
            CHANNEL_ID,
            context.getString(R.string.settings_updates_channel_name),
            NotificationManager.IMPORTANCE_DEFAULT,
        ).apply {
            description = context.getString(R.string.settings_updates_channel_desc)
        }
        manager.createNotificationChannel(channel)
    }

    fun hasNotificationPermission(context: Context): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return true
        return ContextCompat.checkSelfPermission(
            context,
            Manifest.permission.POST_NOTIFICATIONS,
        ) == PackageManager.PERMISSION_GRANTED
    }

    fun showUpdateNotification(context: Context, manifest: UpdateManifest) {
        if (!hasNotificationPermission(context)) return
        ensureChannel(context)

        val openIntent = Intent(context, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
            putExtra(EXTRA_OPEN_UPDATES, true)
        }
        val pendingIntent = PendingIntent.getActivity(
            context,
            NOTIFICATION_ID,
            openIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )

        val bodyText = manifest.notes.lineSequence()
            .map { it.trim() }
            .firstOrNull { it.isNotEmpty() }
            ?.take(140)
            ?: context.getString(R.string.settings_updates_notif_body)

        val notification = NotificationCompat.Builder(context, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_refresh)
            .setContentTitle(context.getString(R.string.settings_updates_available, manifest.version))
            .setContentText(bodyText)
            .setStyle(NotificationCompat.BigTextStyle().bigText(bodyText))
            .setPriority(NotificationCompat.PRIORITY_DEFAULT)
            .setAutoCancel(true)
            .setContentIntent(pendingIntent)
            .build()

        runCatching {
            NotificationManagerCompat.from(context).notify(NOTIFICATION_ID, notification)
        }.onFailure { error ->
            Log.w("PenguinDS", "No se pudo mostrar la notificación de actualización.", error)
        }
    }

    fun schedulePeriodicCheck(context: Context) {
        val scheduler = context.getSystemService(JobScheduler::class.java) ?: return
        if (scheduler.getPendingJob(JOB_ID) != null) return

        val component = ComponentName(context, UpdateCheckJobService::class.java)
        val builder = JobInfo.Builder(JOB_ID, component)
            .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY)
            .setPersisted(false)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            builder.setPeriodic(CHECK_INTERVAL_MS, CHECK_FLEX_MS)
        } else {
            builder.setPeriodic(CHECK_INTERVAL_MS)
        }

        runCatching { scheduler.schedule(builder.build()) }
            .onFailure { Log.w("PenguinDS", "No se pudo programar la comprobación de actualizaciones.", it) }
    }

    fun cancelPeriodicCheck(context: Context) {
        val scheduler = context.getSystemService(JobScheduler::class.java) ?: return
        runCatching { scheduler.cancel(JOB_ID) }
    }
}

class UpdateCheckJobService : JobService() {
    private val serviceScope = CoroutineScope(SupervisorJob() + Dispatchers.IO)
    private var activeJob: Job? = null

    override fun onStartJob(params: JobParameters): Boolean {
        activeJob?.cancel()
        activeJob = serviceScope.launch {
            try {
                val prefs = AppPreferences(applicationContext)
                val cfg = prefs.config.first()
                if (!cfg.receiveUpdates) {
                    jobFinished(params, false)
                    return@launch
                }

                val installedVersion = runCatching {
                    packageManager.getPackageInfo(packageName, 0).versionName.orEmpty()
                }.getOrDefault("")
                val preferredAbi = Build.SUPPORTED_ABIS.firstOrNull()
                val manifest = if (UpdateService.MANIFEST_URL.isNotBlank()) {
                    UpdateService.fetchManifest(UpdateService.MANIFEST_URL)
                } else {
                    UpdateService.fetchLatestGitHubRelease(preferredAbi = preferredAbi)
                }

                if (manifest != null &&
                    UpdateService.isNewerVersion(manifest.version, installedVersion)
                ) {
                    val lastNotified = prefs.getLastNotifiedUpdateVersion()
                    if (lastNotified != manifest.version) {
                        UpdateNotifier.showUpdateNotification(applicationContext, manifest)
                        prefs.setLastNotifiedUpdateVersion(manifest.version)
                    }
                }
            } catch (error: Exception) {
                Log.w("PenguinDS", "Fallo en comprobación periódica de actualizaciones.", error)
            } finally {
                jobFinished(params, false)
            }
        }
        return true
    }

    override fun onStopJob(params: JobParameters): Boolean {
        activeJob?.cancel()
        activeJob = null
        return true
    }

    override fun onDestroy() {
        serviceScope.cancel()
        super.onDestroy()
    }
}
