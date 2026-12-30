package com.penguinds.emu.diagnostics

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.ui.settings.SettingsClickItem
import com.penguinds.emu.ui.settings.SettingsScaffold
import com.penguinds.emu.ui.settings.SettingsSectionHeader
import com.penguinds.emu.ui.settings.SettingsSwitchItem
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.settings.settingsContentPadding
import com.penguinds.emu.ui.theme.PenguinDSActionDialog
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

@Composable
fun DiagnosticsSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val snackbarHostState = remember { SnackbarHostState() }
    SettingsScaffold(
        title = stringResource(R.string.settings_cat_diagnostics),
        snackbarHostState = snackbarHostState,
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        DiagnosticsSettingsPane(
            config = config,
            viewModel = viewModel,
            snackbarHostState = snackbarHostState,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun DiagnosticsSettingsPane(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    snackbarHostState: SnackbarHostState,
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val status by DiagnosticsManager.status.collectAsStateWithLifecycle()

    LaunchedEffect(config.diagnosticsFolderUri) {
        DiagnosticsManager.refreshFolderStatus(context, config.diagnosticsFolderUri)
    }

    val folderPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        if (uri != null) {
            viewModel.onDiagnosticsFolderPicked(uri)
            DiagnosticsManager.refreshFolderStatus(context, uri.toString())
        }
    }

    val folderStatusText = when (status.folderStatus) {
        DiagnosticsFolderStatus.NOT_CONFIGURED -> stringResource(R.string.diag_folder_not_configured)
        DiagnosticsFolderStatus.READY -> stringResource(R.string.diag_folder_ready, status.folderDisplayName.ifBlank { "SAF" })
        DiagnosticsFolderStatus.PERMISSION_REVOKED -> stringResource(R.string.diag_folder_permission_revoked)
        DiagnosticsFolderStatus.DELETED_OR_UNMOUNTED -> stringResource(R.string.diag_folder_missing)
        DiagnosticsFolderStatus.LOW_SPACE -> stringResource(R.string.diag_folder_low_space)
        DiagnosticsFolderStatus.IO_ERROR -> stringResource(R.string.diag_folder_io_error)
    }

    val durationOptions = DiagnosticsLimits.DURATION_PRESETS_MIN.map { preset ->
        preset to if (preset == 0) {
            stringResource(R.string.diag_limit_unlimited)
        } else {
            stringResource(R.string.diag_limit_minutes, preset)
        }
    }
    val sizeOptions = DiagnosticsLimits.SIZE_PRESETS_MB.map { preset ->
        preset to stringResource(R.string.diag_limit_mb, preset)
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item(key = "diag_main") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(R.string.settings_cat_diagnostics))
                    PenguinDSCard {
                        SettingsSwitchItem(
                            title = stringResource(R.string.diag_toggle_title),
                            subtitle = stringResource(R.string.diag_toggle_subtitle),
                            iconPainter = painterResource(R.drawable.ic_info),
                            checked = status.isRecording,
                            wrapText = true,
                            onCheckedChange = { wantOn ->
                                if (wantOn) {
                                    val limits = DiagnosticsLimits(
                                        maxDurationMinutes = config.diagnosticsMaxDurationMinutes,
                                        maxSizeMb = config.diagnosticsMaxSizeMb,
                                        includeGameName = config.diagnosticsIncludeGameName,
                                    )
                                    val ok = DiagnosticsManager.startRecording(
                                        context = context,
                                        folderUriString = config.diagnosticsFolderUri,
                                        limits = limits,
                                    )
                                    if (ok) {
                                        viewModel.setDiagnosticsEnabled(true)
                                        scope.launch {
                                            snackbarHostState.showSnackbar(context.getString(R.string.diag_msg_started))
                                        }
                                    } else {
                                        viewModel.setDiagnosticsEnabled(false)
                                        scope.launch {
                                            snackbarHostState.showSnackbar(context.getString(R.string.diag_msg_pick_folder_first))
                                        }
                                    }
                                } else {
                                    DiagnosticsManager.stopRecording("user_stopped")
                                    viewModel.setDiagnosticsEnabled(false)
                                    scope.launch {
                                        snackbarHostState.showSnackbar(context.getString(R.string.diag_msg_stopped))
                                    }
                                }
                            },
                        )
                        SettingsSwitchItem(
                            title = stringResource(R.string.diag_include_game_title),
                            subtitle = stringResource(R.string.diag_include_game_subtitle),
                            iconPainter = painterResource(R.drawable.ic_info),
                            checked = config.diagnosticsIncludeGameName,
                            wrapText = true,
                            onCheckedChange = { enabled ->
                                viewModel.setDiagnosticsIncludeGameName(enabled)
                                DiagnosticsManager.setIncludeGameName(enabled)
                            },
                        )
                        SettingsClickItem(
                            title = stringResource(R.string.diag_folder_title),
                            subtitle = folderStatusText,
                            iconPainter = painterResource(R.drawable.ic_folder_open),
                            showDivider = false,
                            onClick = { folderPicker.launch(null) },
                        )
                    }
                }
            }
        }

        item(key = "diag_status") {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                    ) {
                        Row(verticalAlignment = Alignment.CenterVertically) {
                            Box(
                                modifier = Modifier
                                    .size(10.dp)
                                    .background(
                                        if (status.isRecording) Color(0xFFEF4444) else Color(0xFF64748B),
                                        CircleShape,
                                    ),
                            )
                            Spacer(modifier = Modifier.width(8.dp))
                            Text(
                                text = if (status.isRecording) {
                                    stringResource(R.string.diag_state_recording)
                                } else {
                                    stringResource(R.string.diag_state_idle)
                                },
                                style = MaterialTheme.typography.titleSmall,
                            )
                        }
                        val elapsedSec = status.elapsedMs / 1000L
                        val sizeMb = status.bytesWritten / (1024f * 1024f)
                        Text(
                            text = stringResource(
                                R.string.diag_stats_line,
                                elapsedSec / 60,
                                elapsedSec % 60,
                                String.format(Locale.US, "%.2f", sizeMb),
                            ),
                            style = MaterialTheme.typography.bodyMedium,
                        )
                        val gameLabel = status.activeGameName.ifBlank { status.lastGameName }
                        if (gameLabel.isNotBlank()) {
                            Text(
                                text = stringResource(R.string.diag_game_line, gameLabel),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        if (status.lastError.isNotBlank()) {
                            Text(
                                text = stringResource(R.string.diag_last_error, status.lastError),
                                color = MaterialTheme.colorScheme.error,
                                style = MaterialTheme.typography.bodySmall,
                            )
                        }
                        Text(
                            text = stringResource(R.string.diag_privacy_notice),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }

        item(key = "diag_limits") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(R.string.diag_limits_title))
                    PenguinDSCard {
                        DiagnosticsLimitSelectorRow(
                            title = stringResource(R.string.diag_limit_duration),
                            options = durationOptions,
                            selected = config.diagnosticsMaxDurationMinutes,
                            showDivider = true,
                            onSelect = { viewModel.setDiagnosticsMaxDurationMinutes(it) },
                        )
                        DiagnosticsLimitSelectorRow(
                            title = stringResource(R.string.diag_limit_size),
                            options = sizeOptions,
                            selected = config.diagnosticsMaxSizeMb,
                            showDivider = false,
                            onSelect = { viewModel.setDiagnosticsMaxSizeMb(it) },
                        )
                    }
                }
            }
        }

        item(key = "diag_actions") {
            PenguinDSMaxWidthContainer {
                Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm)) {
                    PenguinDSPrimaryButton(
                        text = stringResource(R.string.diag_action_share_zip),
                        enabled = status.hasActivePackage,
                        onClick = {
                            scope.launch {
                                val zipUri = withContext(Dispatchers.IO) {
                                    DiagnosticsManager.buildShareZip(context)
                                }
                                if (zipUri == null) {
                                    snackbarHostState.showSnackbar(context.getString(R.string.diag_msg_zip_failed))
                                } else {
                                    val shareIntent = Intent(Intent.ACTION_SEND).apply {
                                        type = "application/zip"
                                        putExtra(Intent.EXTRA_STREAM, zipUri)
                                        addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
                                    }
                                    runCatching {
                                        context.startActivity(
                                            Intent.createChooser(
                                                shareIntent,
                                                context.getString(R.string.diag_action_share_zip),
                                            ),
                                        )
                                    }
                                }
                            }
                        },
                        modifier = Modifier.fillMaxWidth(),
                    )
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.diag_action_open_folder),
                        enabled = !config.diagnosticsFolderUri.isNullOrBlank(),
                        onClick = {
                            val intent = DiagnosticsManager.openFolderIntent(config.diagnosticsFolderUri)
                            if (intent != null) {
                                runCatching { context.startActivity(intent) }.onFailure {
                                    scope.launch {
                                        snackbarHostState.showSnackbar(context.getString(R.string.diag_folder_missing))
                                    }
                                }
                            }
                        },
                        modifier = Modifier.fillMaxWidth(),
                    )
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.diag_action_stop_save),
                        enabled = status.isRecording,
                        onClick = {
                            DiagnosticsManager.stopRecording("user_stopped")
                            viewModel.setDiagnosticsEnabled(false)
                        },
                        modifier = Modifier.fillMaxWidth(),
                    )
                    PenguinDSSecondaryButton(
                        text = stringResource(R.string.diag_action_delete_logs),
                        enabled = status.hasActivePackage || status.isRecording,
                        onClick = {
                            scope.launch {
                                withContext(Dispatchers.IO) {
                                    DiagnosticsManager.deleteActivePackage(context)
                                }
                                viewModel.setDiagnosticsEnabled(false)
                                snackbarHostState.showSnackbar(context.getString(R.string.diag_msg_deleted))
                            }
                        },
                        modifier = Modifier.fillMaxWidth(),
                    )
                }
            }
        }
    }
}

@Composable
private fun DiagnosticsLimitSelectorRow(
    title: String,
    options: List<Pair<Int, String>>,
    selected: Int,
    showDivider: Boolean,
    onSelect: (Int) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    val selectedLabel = options.firstOrNull { it.first == selected }?.second
        ?: options.firstOrNull()?.second.orEmpty()

    PenguinDSListRow(
        title = title,
        subtitle = selectedLabel,
        showDivider = showDivider,
        trailing = {
            PenguinDSBadge(
                text = stringResource(R.string.mp_action_change),
                tone = PenguinDSBadgeTone.BRAND,
            )
        },
        onClick = { expanded = true },
    )

    if (expanded) {
        PenguinDSActionDialog(
            title = title,
            onDismissRequest = { expanded = false },
            actions = {
                options.forEachIndexed { idx, (value, label) ->
                    val isSelected = value == selected
                    PenguinDSListRow(
                        title = label,
                        selected = isSelected,
                        showDivider = idx < options.lastIndex,
                        rowMinHeight = 56.dp,
                        rowVerticalPadding = 8.dp,
                        trailing = {
                            RadioButton(
                                selected = isSelected,
                                onClick = null,
                            )
                        },
                        onClick = {
                            expanded = false
                            onSelect(value)
                        },
                    )
                }
            },
            footer = {
                PenguinDSSecondaryButton(
                    text = stringResource(R.string.action_cancel),
                    onClick = { expanded = false },
                    outlined = true,
                    modifier = Modifier.fillMaxWidth(),
                )
            },
        )
    }
}
