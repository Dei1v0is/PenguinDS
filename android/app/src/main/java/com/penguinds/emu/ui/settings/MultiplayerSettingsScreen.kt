package com.penguinds.emu.ui.settings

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
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.documentfile.provider.DocumentFile
import com.penguinds.emu.R
import com.penguinds.emu.data.ClientStatusSnapshot
import com.penguinds.emu.data.DiscoveredRoomInfo
import com.penguinds.emu.data.HardwareSummary
import com.penguinds.emu.data.HostStatusSnapshot
import com.penguinds.emu.data.MultiplayerJsonParser
import com.penguinds.emu.data.MultiplayerNetProfile
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.MultiplayerRole
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.VideoFilterMode
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDestructiveButton
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

// Pantalla de Multijugador 100% OFFLINE (LAN / Wi-Fi 5 GHz / Hotspot local).
// Usa SettingsScaffold (misma barra azul PenguinDSTopBar y estilo que el resto de Ajustes).
// Dentro del panel no hay iconos, vectores, emojis ni drawables decorativos.
@Composable
fun MultiplayerSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onLaunchHostRoom: (romUri: String, romName: String) -> Unit,
    onLaunchClientSession: (hostIp: String, roomId: Long) -> Unit,
    onNavigateBack: () -> Unit,
) {
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_multiplayer),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        MultiplayerSettingsPane(
            contentPadding = settingsContentPadding(innerPadding),
            config = config,
            viewModel = viewModel,
            onLaunchHostRoom = onLaunchHostRoom,
            onLaunchClientSession = onLaunchClientSession,
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun MultiplayerSettingsPane(
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
    config: PenguinDSConfig = PenguinDSConfig(),
    viewModel: SettingsViewModel? = null,
    onLaunchHostRoom: (romUri: String, romName: String) -> Unit = { _, _ -> },
    onLaunchClientSession: (hostIp: String, roomId: Long) -> Unit = { _, _ -> },
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val bridge = viewModel?.getBridge()
    val isSpanish = remember { Locale.getDefault().language.lowercase(Locale.ROOT).startsWith("es") }

    var hwSummary by remember { mutableStateOf(HardwareSummary()) }
    var hostStatus by remember { mutableStateOf(HostStatusSnapshot()) }
    var clientStatus by remember { mutableStateOf(ClientStatusSnapshot()) }
    var discoveredRooms by remember { mutableStateOf<List<DiscoveredRoomInfo>>(emptyList()) }
    var hostIpInput by remember(config.mpLastHostIp) { mutableStateOf(config.mpLastHostIp) }
    var isScanning by remember { mutableStateOf(false) }
    var statusMessage by remember { mutableStateOf("") }

    val multicastLock = remember(context) { MultiplayerPlatformHelper.acquireMulticastLock(context) }
    DisposableEffect(multicastLock) {
        onDispose {
            runCatching {
                if (multicastLock?.isHeld == true) multicastLock.release()
            }
        }
    }

    val romPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
    ) { uri ->
        if (uri != null) {
            runCatching {
                context.contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION,
                )
            }
            val displayName = DocumentFile.fromSingleUri(context, uri)?.name
                ?: uri.lastPathSegment?.substringAfterLast('/')
                ?: "game.nds"
            viewModel?.setMpLastRom(uri.toString(), displayName)
            statusMessage = context.getString(R.string.mp_rom_selected, displayName)
        }
    }

    LaunchedEffect(viewModel) {
        if (viewModel != null) {
            hwSummary = viewModel.loadHardwareSummary()
        }
    }

    LaunchedEffect(bridge) {
        if (bridge == null || !bridge.isAvailable) return@LaunchedEffect
        while (true) {
            val h = withContext(Dispatchers.IO) {
                MultiplayerJsonParser.parseHostStatus(bridge.mpGetHostStatusJson())
            }
            val c = withContext(Dispatchers.IO) {
                MultiplayerJsonParser.parseClientStatus(bridge.mpGetClientStatusJson())
            }
            hostStatus = h
            clientStatus = c
            delay(600)
        }
    }

    LaunchedEffect(isScanning, bridge) {
        if (!isScanning || bridge == null || !bridge.isAvailable) return@LaunchedEffect
        withContext(Dispatchers.IO) { bridge.mpStartDiscovery() }
        repeat(6) {
            delay(500)
            discoveredRooms = withContext(Dispatchers.IO) {
                MultiplayerJsonParser.parseDiscoveredRooms(bridge.mpGetDiscoveredRoomsJson())
            }
        }
        isScanning = false
        if (discoveredRooms.isEmpty()) {
            statusMessage = context.getString(R.string.mp_no_rooms_found)
        }
    }

    val recommendationLine = remember(hwSummary, isSpanish) {
        val raw = if (isSpanish) hwSummary.recommendationEs else hwSummary.recommendationEn
        if (raw.isNotBlank()) {
            raw
        } else {
            val n = hwSummary.recommendedMaxGuests.coerceIn(1, 7)
            if (isSpanish) {
                "Recomendado para tu dispositivo: hasta $n ${if (n == 1) "invitado" else "invitados"} (Host + $n)."
            } else {
                "Recommended for your device: up to $n ${if (n == 1) "guest" else "guests"} (Host + $n)."
            }
        }
    }

    val thermalLabel = when {
        hwSummary.thermalStatus >= 3 -> stringResource(id = R.string.mp_thermal_high)
        hwSummary.thermalStatus == 2 -> stringResource(id = R.string.mp_thermal_moderate)
        hwSummary.thermalStatus == 1 -> stringResource(id = R.string.mp_thermal_light)
        else -> stringResource(id = R.string.mp_thermal_normal)
    }

    val roleOptions = listOf(
        MultiplayerRole.SINGLE to stringResource(id = R.string.mp_role_single),
        MultiplayerRole.HOST to stringResource(id = R.string.mp_role_host),
        MultiplayerRole.CLIENT to stringResource(id = R.string.mp_role_client),
    )

    val guestOptions = (1..7).map { count ->
        val label = if (count == 1) {
            stringResource(id = R.string.mp_guest_option_singular, count, count + 1)
        } else {
            stringResource(id = R.string.mp_guest_option_plural, count, count + 1)
        }
        count to label
    }

    val profileOptions = listOf(
        MultiplayerNetProfile.LIGHT to stringResource(id = R.string.mp_profile_light),
        MultiplayerNetProfile.BALANCED to stringResource(id = R.string.mp_profile_balanced),
        MultiplayerNetProfile.HIGH_QUALITY to stringResource(id = R.string.mp_profile_high),
    )

    val filterOptions = listOf(
        VideoFilterMode.LINEAR to stringResource(id = R.string.settings_video_filter_linear),
        VideoFilterMode.NEAREST to stringResource(id = R.string.settings_video_filter_nearest),
    )

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        // 1. Resumen de hardware y recomendacion en texto plano (sin bloqueos ni modo Auto)
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    SettingsSectionHeader(title = stringResource(id = R.string.mp_section_offline_lan))
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(
                                start = PenguinDSDimens.RowHorizontalPadding,
                                end = PenguinDSDimens.RowHorizontalPadding,
                                bottom = PenguinDSSpacing.lg,
                            ),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                    ) {
                        Text(
                            text = stringResource(id = R.string.mp_offline_description),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Text(
                            text = recommendationLine,
                            style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                            color = PenguinDSTheme.colors.accent,
                        )
                        Text(
                            text = stringResource(
                                id = R.string.mp_hardware_detail,
                                hwSummary.abi,
                                hwSummary.totalCores,
                                hwSummary.fastCores,
                                hwSummary.availableRamMiB,
                                thermalLabel,
                                if (hwSummary.gles3Available) "GLES 3.0" else "GLES",
                            ),
                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Text(
                            text = stringResource(id = R.string.mp_local_ip_label, hwSummary.localIp),
                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }

        // 2. Rol de sesion (lista desplegable con las 3 opciones)
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    PlainDropdownRow(
                        title = stringResource(id = R.string.mp_section_role),
                        options = roleOptions,
                        selected = config.mpRole,
                        showDivider = false,
                        onSelect = { viewModel?.setMpRole(it) },
                    )
                }
            }
        }

        // 3. Configuracion de Host (listas desplegables + switches + botones alineados)
        if (config.mpRole == MultiplayerRole.HOST) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_host_config))

                        val guestCount = config.mpGuestCount.coerceIn(1, 7)
                        PlainDropdownRow(
                            title = stringResource(id = R.string.mp_guest_count_title),
                            options = guestOptions,
                            selected = guestCount,
                            supportingText = stringResource(id = R.string.mp_guest_count_hint),
                            showDivider = true,
                            onSelect = { viewModel?.setMpGuestCount(it) },
                        )

                        PlainDropdownRow(
                            title = stringResource(id = R.string.mp_profile_title),
                            options = profileOptions,
                            selected = config.mpNetProfile,
                            showDivider = true,
                            onSelect = { viewModel?.setMpNetProfile(it) },
                        )

                        SettingsSwitchItem(
                            title = stringResource(id = R.string.mp_delegate_audio_title),
                            subtitle = stringResource(id = R.string.mp_delegate_audio_sub),
                            checked = config.mpDelegateAudioSpu,
                            wrapText = true,
                            showDivider = true,
                            onCheckedChange = { viewModel?.setMpDelegateAudioSpu(it) },
                        )

                        SettingsSwitchItem(
                            title = stringResource(id = R.string.mp_adaptive_skip_title),
                            subtitle = stringResource(id = R.string.mp_adaptive_skip_sub),
                            checked = config.mpAdaptiveGuestSkip,
                            wrapText = true,
                            showDivider = true,
                            onCheckedChange = { viewModel?.setMpAdaptiveGuestSkip(it) },
                        )

                        SettingsSwitchItem(
                            title = stringResource(id = R.string.mp_allow_save_transfer_title),
                            subtitle = stringResource(id = R.string.mp_allow_save_transfer_sub),
                            checked = config.mpAllowSaveTransfer,
                            wrapText = true,
                            showDivider = true,
                            onCheckedChange = { viewModel?.setMpAllowSaveTransfer(it) },
                        )

                        SettingsClickItem(
                            title = stringResource(id = R.string.mp_action_pick_rom),
                            subtitle = if (!config.mpLastRomName.isNullOrBlank()) {
                                config.mpLastRomName
                            } else {
                                stringResource(id = R.string.mp_rom_none)
                            },
                            showDivider = true,
                            trailing = {
                                PenguinDSBadge(
                                    text = stringResource(id = R.string.mp_action_change),
                                    tone = PenguinDSBadgeTone.NEUTRAL,
                                )
                            },
                            onClick = { romPicker.launch(arrayOf("*/*")) },
                        )

                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSDimens.RowHorizontalPadding),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                        ) {
                            PenguinDSPrimaryButton(
                                text = stringResource(id = R.string.mp_action_start_host),
                                onClick = {
                                    val uri = config.mpLastRomUri
                                    val name = config.mpLastRomName
                                    if (!uri.isNullOrBlank() && !name.isNullOrBlank()) {
                                        onLaunchHostRoom(uri, name)
                                    } else {
                                        statusMessage = context.getString(R.string.mp_error_pick_rom_first)
                                    }
                                },
                                modifier = Modifier.fillMaxWidth(),
                            )
                            if (hostStatus.running) {
                                PenguinDSDestructiveButton(
                                    text = stringResource(id = R.string.mp_action_stop_host),
                                    tonal = true,
                                    onClick = {
                                        scope.launch(Dispatchers.IO) { bridge?.mpStopHost() }
                                    },
                                    modifier = Modifier.fillMaxWidth(),
                                )
                            }
                        }
                    }
                }
            }

            // Estado de sala en vivo (Host)
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_room_status))
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(
                                    start = PenguinDSDimens.RowHorizontalPadding,
                                    end = PenguinDSDimens.RowHorizontalPadding,
                                    bottom = PenguinDSSpacing.lg,
                                ),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            Text(
                                text = if (hostStatus.running) {
                                    stringResource(
                                        id = R.string.mp_room_running,
                                        hostStatus.localIp,
                                        hostStatus.connectedGuests,
                                        hostStatus.guestCount,
                                    )
                                } else {
                                    stringResource(id = R.string.mp_room_idle)
                                },
                                style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            hostStatus.slots.forEach { slot ->
                                val stateText = when {
                                    slot.ready -> stringResource(id = R.string.mp_slot_ready)
                                    slot.connected -> stringResource(id = R.string.mp_slot_connecting)
                                    else -> stringResource(id = R.string.mp_slot_waiting)
                                }
                                Text(
                                    text = "P${slot.slot + 1}: $stateText | ${slot.clientIp.ifBlank { "-" }} | ${"%.1f".format(slot.rttMs)} ms | ${"%.1f".format(slot.fps)} fps | ${"%.0f".format(slot.kbps)} kbps | skip ${slot.skippedFrames}",
                                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                    color = MaterialTheme.colorScheme.onSurface,
                                )
                            }
                        }
                    }
                }
            }
        }

        // 4. Configuracion de Cliente (Thin-Client GLES 3.0)
        if (config.mpRole == MultiplayerRole.CLIENT) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_client_config))

                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(
                                    start = PenguinDSDimens.RowHorizontalPadding,
                                    end = PenguinDSDimens.RowHorizontalPadding,
                                    bottom = PenguinDSSpacing.md,
                                ),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                        ) {
                            OutlinedTextField(
                                value = hostIpInput,
                                onValueChange = {
                                    hostIpInput = it
                                    viewModel?.setMpLastHostIp(it)
                                },
                                label = { Text(text = stringResource(id = R.string.mp_host_ip_label)) },
                                placeholder = { Text(text = "192.168.43.1") },
                                singleLine = true,
                                shape = PenguinDSButtonShape,
                                modifier = Modifier.fillMaxWidth(),
                            )
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            ) {
                                PenguinDSSecondaryButton(
                                    text = if (isScanning) {
                                        stringResource(id = R.string.mp_scanning)
                                    } else {
                                        stringResource(id = R.string.mp_action_scan_lan)
                                    },
                                    outlined = true,
                                    enabled = !isScanning,
                                    onClick = {
                                        statusMessage = ""
                                        isScanning = true
                                    },
                                    modifier = Modifier.weight(1f),
                                )
                                PenguinDSPrimaryButton(
                                    text = stringResource(id = R.string.mp_action_connect),
                                    onClick = {
                                        val target = hostIpInput.trim()
                                        if (target.isNotEmpty()) {
                                            viewModel?.setMpLastHostIp(target)
                                            onLaunchClientSession(target, 0L)
                                        } else {
                                            statusMessage = context.getString(R.string.mp_error_enter_ip)
                                        }
                                    },
                                    modifier = Modifier.weight(1f),
                                )
                            }
                            if (clientStatus.state == 3) {
                                PenguinDSDestructiveButton(
                                    text = stringResource(id = R.string.mp_action_disconnect),
                                    tonal = true,
                                    onClick = {
                                        scope.launch(Dispatchers.IO) {
                                            bridge?.mpDisconnectClient(config.mpWantSaveOnLeave)
                                        }
                                    },
                                    modifier = Modifier.fillMaxWidth(),
                                )
                            }
                        }

                        if (discoveredRooms.isNotEmpty()) {
                            HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
                            SettingsSectionHeader(title = stringResource(id = R.string.mp_discovered_rooms))
                            discoveredRooms.forEachIndexed { idx, room ->
                                PenguinDSListRow(
                                    title = room.hostIp,
                                    subtitle = "Libres: ${room.freeSlots} | KF ${room.keyframeMs} ms",
                                    showDivider = idx < discoveredRooms.lastIndex,
                                    trailing = {
                                        PenguinDSSecondaryButton(
                                            text = stringResource(id = R.string.mp_action_join),
                                            onClick = {
                                                viewModel?.setMpLastHostIp(room.hostIp)
                                                onLaunchClientSession(room.hostIp, room.roomId)
                                            },
                                        )
                                    },
                                )
                            }
                        }

                        HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)

                        PlainDropdownRow(
                            title = stringResource(id = R.string.mp_client_local_render_title),
                            options = filterOptions,
                            selected = config.videoFilter,
                            showDivider = true,
                            onSelect = { viewModel?.setVideoFilter(it) },
                        )

                        SettingsSwitchItem(
                            title = stringResource(id = R.string.mp_want_save_leave_title),
                            subtitle = stringResource(id = R.string.mp_want_save_leave_sub),
                            checked = config.mpWantSaveOnLeave,
                            wrapText = true,
                            showDivider = clientStatus.state > 0 || clientStatus.lastError.isNotBlank(),
                            onCheckedChange = { viewModel?.setMpWantSaveOnLeave(it) },
                        )

                        if (clientStatus.state > 0 || clientStatus.lastError.isNotBlank()) {
                            Column(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(PenguinDSDimens.RowHorizontalPadding),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                Text(
                                    text = "Estado: ${clientStatus.state} | Host: ${clientStatus.hostIp.ifBlank { "-" }} | P${clientStatus.slot + 1} | ${"%.1f".format(clientStatus.rttMs)} ms | ${"%.1f".format(clientStatus.videoFps)} fps | ${"%.0f".format(clientStatus.kbps)} kbps | ${if (clientStatus.audioDelegatedSpu) "SPU" else "ADPCM"}",
                                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                if (clientStatus.lastError.isNotBlank()) {
                                    Text(
                                        text = clientStatus.lastError,
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.error,
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }

        if (statusMessage.isNotBlank()) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        Text(
                            text = statusMessage,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(PenguinDSDimens.RowHorizontalPadding),
                        )
                    }
                }
            }
        }

        item {
            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
        }
    }
}

@Composable
private fun <T> PlainDropdownRow(
    title: String,
    options: List<Pair<T, String>>,
    selected: T,
    showDivider: Boolean,
    supportingText: String? = null,
    onSelect: (T) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    val selectedLabel = options.firstOrNull { it.first == selected }?.second
        ?: options.firstOrNull()?.second.orEmpty()
    val selectedSuffix = stringResource(id = R.string.mp_selected_suffix)

    Box(modifier = Modifier.fillMaxWidth()) {
        PenguinDSListRow(
            title = title,
            subtitle = if (supportingText.isNullOrBlank()) {
                selectedLabel
            } else {
                "$selectedLabel\n$supportingText"
            },
            titleMaxLines = 2,
            subtitleMaxLines = 4,
            showDivider = showDivider,
            trailing = {
                PenguinDSBadge(
                    text = stringResource(id = R.string.mp_action_change),
                    tone = PenguinDSBadgeTone.BRAND,
                )
            },
            onClick = { expanded = true },
        )

        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false },
            modifier = Modifier.background(MaterialTheme.colorScheme.surface),
        ) {
            options.forEach { (value, label) ->
                val isSelected = value == selected
                DropdownMenuItem(
                    text = {
                        Text(
                            text = if (isSelected) "$label $selectedSuffix" else label,
                            style = MaterialTheme.typography.bodyMedium.copy(
                                fontWeight = if (isSelected) FontWeight.SemiBold else FontWeight.Normal,
                            ),
                            color = if (isSelected) {
                                PenguinDSTheme.colors.accent
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    },
                    onClick = {
                        expanded = false
                        onSelect(value)
                    },
                )
            }
        }
    }
}
