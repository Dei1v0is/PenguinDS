package com.penguinds.emu.ui.updates

import android.content.ActivityNotFoundException
import android.content.Intent
import android.util.Log
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.core.net.toUri
import com.penguinds.emu.R
import com.penguinds.emu.data.UpdateManifest
import com.penguinds.emu.data.UpdateService
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun AutomaticUpdatePrompt(
    isConfigLoaded: Boolean,
    enabled: Boolean,
    viewModel: SettingsViewModel,
) {
    val context = LocalContext.current
    var availableUpdate by remember { mutableStateOf<UpdateManifest?>(null) }
    var downloadError by remember { mutableStateOf(false) }

    LaunchedEffect(isConfigLoaded, enabled) {
        availableUpdate = null
        downloadError = false
        if (!isConfigLoaded || !enabled || UpdateService.MANIFEST_URL.isBlank()) {
            return@LaunchedEffect
        }
        if (!viewModel.claimDailyUpdateCheck()) return@LaunchedEffect

        try {
            val installedVersion = context.packageManager
                .getPackageInfo(context.packageName, 0)
                .versionName
                .orEmpty()
            val manifest = withContext(Dispatchers.IO) {
                UpdateService.fetchManifest(UpdateService.MANIFEST_URL)
            }
            if (UpdateService.isNewerVersion(manifest.version, installedVersion)) {
                availableUpdate = manifest
            }
        } catch (cancelled: CancellationException) {
            throw cancelled
        } catch (error: Exception) {
            Log.w("PenguinDS", "No se pudo comprobar si hay actualizaciones.", error)
        }
    }

    availableUpdate?.let { manifest ->
        AlertDialog(
            onDismissRequest = { availableUpdate = null },
            title = {
                Text(stringResource(R.string.settings_updates_available, manifest.version))
            },
            text = {
                Text(
                    if (downloadError) {
                        stringResource(R.string.settings_updates_open_download_error)
                    } else {
                        manifest.notes
                    },
                )
            },
            confirmButton = {
                TextButton(
                    colors = ButtonDefaults.textButtonColors(
                        contentColor = PenguinDSTheme.colors.accent,
                    ),
                    onClick = {
                        try {
                            context.startActivity(
                                Intent(Intent.ACTION_VIEW, manifest.downloadUrl.toUri()),
                            )
                            availableUpdate = null
                        } catch (_: ActivityNotFoundException) {
                            downloadError = true
                        }
                    },
                ) {
                    Text(stringResource(R.string.settings_updates_download))
                }
            },
            dismissButton = {
                TextButton(
                    onClick = { availableUpdate = null },
                    colors = ButtonDefaults.textButtonColors(
                        contentColor = PenguinDSTheme.colors.accent,
                    ),
                ) {
                    Text(stringResource(R.string.action_close))
                }
            },
        )
    }
}
