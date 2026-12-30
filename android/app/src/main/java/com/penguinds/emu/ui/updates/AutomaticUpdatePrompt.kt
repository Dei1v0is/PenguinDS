package com.penguinds.emu.ui.updates

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.UpdateService
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.settings.UpdateUiState
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme

@Composable
fun AutomaticUpdatePrompt(
    isConfigLoaded: Boolean,
    enabled: Boolean,
    viewModel: SettingsViewModel,
    forceCheckNonce: Int = 0,
) {
    val promptManifest by viewModel.promptUpdateManifest.collectAsStateWithLifecycle()
    val updateState by viewModel.updateState.collectAsStateWithLifecycle()

    LaunchedEffect(isConfigLoaded, enabled) {
        if (!isConfigLoaded || !enabled) return@LaunchedEffect
        if (!viewModel.claimDailyUpdateCheck()) return@LaunchedEffect
        viewModel.checkForUpdates(manual = false, showPromptIfAvailable = true)
    }

    LaunchedEffect(isConfigLoaded, forceCheckNonce) {
        if (!isConfigLoaded || forceCheckNonce <= 0) return@LaunchedEffect
        viewModel.checkForUpdates(manual = true, showPromptIfAvailable = true)
    }

    promptManifest?.let { manifest ->
        val downloading = updateState as? UpdateUiState.Downloading
        val ready = updateState as? UpdateUiState.ReadyToInstall
        val error = updateState as? UpdateUiState.Error

        AlertDialog(
            onDismissRequest = {
                if (downloading == null) {
                    viewModel.dismissUpdatePrompt()
                }
            },
            title = {
                Text(stringResource(R.string.settings_updates_available, manifest.version))
            },
            text = {
                Column(
                    modifier = Modifier.verticalScroll(rememberScrollState()),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                ) {
                    val bodyText = when {
                        downloading != null -> if (downloading.progressPercent != null) {
                            stringResource(
                                R.string.settings_updates_action_downloading,
                                manifest.version,
                                downloading.progressPercent,
                            )
                        } else {
                            stringResource(
                                R.string.settings_updates_action_downloading_indeterminate,
                                manifest.version,
                            )
                        }
                        ready?.needsPermission == true ->
                            stringResource(R.string.settings_updates_action_needs_permission)
                        ready?.installFailed == true ->
                            stringResource(R.string.settings_updates_action_install_failed)
                        ready != null ->
                            stringResource(R.string.settings_updates_action_install_ready_sub)
                        error != null ->
                            stringResource(R.string.settings_updates_action_error, error.message)
                        else -> UpdateService.summarizeNotes(manifest.notes)
                            .ifBlank { stringResource(R.string.settings_updates_notes_empty) }
                    }
                    val sizeLabel = if (downloading == null && ready == null && error == null) {
                        UpdateService.formatFileSize(manifest.sizeBytes)
                    } else ""
                    if (sizeLabel.isNotBlank()) {
                        Text(
                            text = sizeLabel,
                            style = MaterialTheme.typography.labelSmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Text(
                        text = bodyText,
                        style = MaterialTheme.typography.bodyMedium,
                        maxLines = 6,
                    )
                    if (downloading != null) {
                        val pct = downloading.progressPercent
                        if (pct != null) {
                            LinearProgressIndicator(
                                progress = { pct / 100f },
                                modifier = Modifier.fillMaxWidth(),
                                color = PenguinDSTheme.colors.accent,
                            )
                        } else {
                            LinearProgressIndicator(
                                modifier = Modifier.fillMaxWidth(),
                                color = PenguinDSTheme.colors.accent,
                            )
                        }
                    }
                }
            },
            confirmButton = {
                TextButton(
                    enabled = downloading == null,
                    colors = ButtonDefaults.textButtonColors(
                        contentColor = PenguinDSTheme.colors.accent,
                    ),
                    onClick = {
                        if (ready != null) {
                            viewModel.installDownloadedUpdate()
                        } else {
                            viewModel.downloadAndInstallUpdate(manifest)
                        }
                    },
                ) {
                    Text(
                        when {
                            ready != null -> stringResource(
                                R.string.settings_updates_action_install_ready,
                                manifest.version,
                            )
                            else -> stringResource(R.string.settings_updates_download_install)
                        },
                    )
                }
            },
            dismissButton = {
                if (downloading == null) {
                    TextButton(
                        onClick = { viewModel.dismissUpdatePrompt() },
                        colors = ButtonDefaults.textButtonColors(
                            contentColor = PenguinDSTheme.colors.accent,
                        ),
                    ) {
                        Text(stringResource(R.string.action_close))
                    }
                }
            },
        )
    }
}
