package com.penguinds.emu.ui.settings

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

// Pantalla de Multijugador 100% OFFLINE (LAN / Wi-Fi 5 GHz / Hotspot local).
// Restriccion de diseno obligatoria: SIN iconos, vectores, emojis ni drawables decorativos.
@Composable
fun MultiplayerSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onLaunchHostRoom: (romUri: String, romName: String) -> Unit,
    onLaunchClientSession: (hostIp: String, roomId: Long) -> Unit,
    onNavigateBack: () -> Unit,
) {
    Scaffold(
        topBar = {
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(MaterialTheme.colorScheme.surface)
                    .statusBarsPadding(),
            ) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = PenguinDSSpacing.md, vertical = PenguinDSSpacing.sm),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                ) {
                    TextButton(onClick = onNavigateBack) {
                        Text(
                            text = stringResource(id = R.string.mp_action_back),
                            style = MaterialTheme.typography.labelLarge,
                        )
                    }
                    Text(
                        text = stringResource(id = R.string.settings_cat_multiplayer),
                        style = MaterialTheme.typography.titleLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                    )
                }
                HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
            }
        },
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

@OptIn(ExperimentalLayoutApi::class)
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

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
    ) {
        // 1. Resumen de hardware y recomendacion en texto plano (sin bloqueos ni modo Auto)
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                    ) {
                        Text(
                            text = stringResource(id = R.string.mp_section_offline_lan),
                            style = MaterialTheme.typography.titleMedium,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        Text(
                            text = stringResource(id = R.string.mp_offline_description),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                        Text(
                            text = recommendationLine,
                            style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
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

        // 2. Selector de rol (Individual / Host / Cliente)
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                    ) {
                        Text(
                            text = stringResource(id = R.string.mp_section_role),
                            style = MaterialTheme.typography.titleMedium,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            PlainSelectButton(
                                label = stringResource(id = R.string.mp_role_single),
                                selected = config.mpRole == MultiplayerRole.SINGLE,
                                onClick = { viewModel?.setMpRole(MultiplayerRole.SINGLE) },
                            )
                            PlainSelectButton(
                                label = stringResource(id = R.string.mp_role_host),
                                selected = config.mpRole == MultiplayerRole.HOST,
                                onClick = { viewModel?.setMpRole(MultiplayerRole.HOST) },
                            )
                            PlainSelectButton(
                                label = stringResource(id = R.string.mp_role_client),
                                selected = config.mpRole == MultiplayerRole.CLIENT,
                                onClick = { viewModel?.setMpRole(MultiplayerRole.CLIENT) },
                            )
                        }
                    }
                }
            }
        }

        // 3. Configuracion de Anfitrion (Host): selector libre 1..7 invitados + perfiles + estado de sala
        if (config.mpRole == MultiplayerRole.HOST) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSSpacing.lg),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                        ) {
                            Text(
                                text = stringResource(id = R.string.mp_section_host_config),
                                style = MaterialTheme.typography.titleMedium,
                                color = MaterialTheme.colorScheme.onSurface,
                            )

                            val guestCount = config.mpGuestCount.coerceIn(1, 7)
                            Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs)) {
                                Text(
                                    text = stringResource(
                                        id = R.string.mp_guest_count_summary,
                                        guestCount,
                                        guestCount + 1,
                                    ),
                                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
                                    color = MaterialTheme.colorScheme.onSurface,
                                )
                                Text(
                                    text = stringResource(id = R.string.mp_guest_count_hint),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                ) {
                                    OutlinedButton(
                                        onClick = { viewModel?.setMpGuestCount((guestCount - 1).coerceIn(1, 7)) },
                                        enabled = guestCount > 1,
                                    ) {
                                        Text(text = "-")
                                    }
                                    Text(
                                        text = "$guestCount",
                                        style = MaterialTheme.typography.titleLarge.copy(fontFamily = FontFamily.Monospace),
                                        color = MaterialTheme.colorScheme.onSurface,
                                        modifier = Modifier.padding(horizontal = PenguinDSSpacing.sm),
                                    )
                                    OutlinedButton(
                                        onClick = { viewModel?.setMpGuestCount((guestCount + 1).coerceIn(1, 7)) },
                                        enabled = guestCount < 7,
                                    ) {
                                        Text(text = "+")
                                    }
                                }
                                FlowRow(
                                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                ) {
                                    for (n in 1..7) {
                                        PlainSelectButton(
                                            label = "$n",
                                            selected = guestCount == n,
                                            onClick = { viewModel?.setMpGuestCount(n) },
                                        )
                                    }
                                }
                            }

                            HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)

                            Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs)) {
                                Text(
                                    text = stringResource(id = R.string.mp_profile_title),
                                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
                                )
                                FlowRow(
                                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                ) {
                                    PlainSelectButton(
                                        label = stringResource(id = R.string.mp_profile_light),
                                        selected = config.mpNetProfile == MultiplayerNetProfile.LIGHT,
                                        onClick = { viewModel?.setMpNetProfile(MultiplayerNetProfile.LIGHT) },
                                    )
                                    PlainSelectButton(
                                        label = stringResource(id = R.string.mp_profile_balanced),
                                        selected = config.mpNetProfile == MultiplayerNetProfile.BALANCED,
                                        onClick = { viewModel?.setMpNetProfile(MultiplayerNetProfile.BALANCED) },
                                    )
                                    PlainSelectButton(
                                        label = stringResource(id = R.string.mp_profile_high),
                                        selected = config.mpNetProfile == MultiplayerNetProfile.HIGH_QUALITY,
                                        onClick = { viewModel?.setMpNetProfile(MultiplayerNetProfile.HIGH_QUALITY) },
                                    )
                                }
                            }

                            PlainSwitchRow(
                                title = stringResource(id = R.string.mp_delegate_audio_title),
                                subtitle = stringResource(id = R.string.mp_delegate_audio_sub),
                                checked = config.mpDelegateAudioSpu,
                                onCheckedChange = { viewModel?.setMpDelegateAudioSpu(it) },
                            )
                            PlainSwitchRow(
                                title = stringResource(id = R.string.mp_adaptive_skip_title),
                                subtitle = stringResource(id = R.string.mp_adaptive_skip_sub),
                                checked = config.mpAdaptiveGuestSkip,
                                onCheckedChange = { viewModel?.setMpAdaptiveGuestSkip(it) },
                            )
                            PlainSwitchRow(
                                title = stringResource(id = R.string.mp_allow_save_transfer_title),
                                subtitle = stringResource(id = R.string.mp_allow_save_transfer_sub),
                                checked = config.mpAllowSaveTransfer,
                                onCheckedChange = { viewModel?.setMpAllowSaveTransfer(it) },
                            )

                            HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)

                            Text(
                                text = if (!config.mpLastRomName.isNullOrBlank()) {
                                    stringResource(id = R.string.mp_rom_selected, config.mpLastRomName)
                                } else {
                                    stringResource(id = R.string.mp_rom_none)
                                },
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )

                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                OutlinedButton(onClick = { romPicker.launch(arrayOf("*/*")) }) {
                                    Text(text = stringResource(id = R.string.mp_action_pick_rom))
                                }
                                Button(
                                    onClick = {
                                        val uri = config.mpLastRomUri
                                        val name = config.mpLastRomName
                                        if (!uri.isNullOrBlank() && !name.isNullOrBlank()) {
                                            onLaunchHostRoom(uri, name)
                                        } else {
                                            statusMessage = context.getString(R.string.mp_error_pick_rom_first)
                                        }
                                    },
                                ) {
                                    Text(text = stringResource(id = R.string.mp_action_start_host))
                                }
                                if (hostStatus.running) {
                                    OutlinedButton(
                                        onClick = {
                                            scope.launch(Dispatchers.IO) { bridge?.mpStopHost() }
                                        },
                                    ) {
                                        Text(text = stringResource(id = R.string.mp_action_stop_host))
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // Estado de sala en vivo (Host)
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSSpacing.lg),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            Text(
                                text = stringResource(id = R.string.mp_section_room_status),
                                style = MaterialTheme.typography.titleMedium,
                            )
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
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSSpacing.lg),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                        ) {
                            Text(
                                text = stringResource(id = R.string.mp_section_client_config),
                                style = MaterialTheme.typography.titleMedium,
                            )
                            OutlinedTextField(
                                value = hostIpInput,
                                onValueChange = {
                                    hostIpInput = it
                                    viewModel?.setMpLastHostIp(it)
                                },
                                label = { Text(text = stringResource(id = R.string.mp_host_ip_label)) },
                                placeholder = { Text(text = "192.168.43.1") },
                                singleLine = true,
                                modifier = Modifier.fillMaxWidth(),
                            )
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                OutlinedButton(
                                    onClick = {
                                        statusMessage = ""
                                        isScanning = true
                                    },
                                    enabled = !isScanning,
                                ) {
                                    Text(
                                        text = if (isScanning) {
                                            stringResource(id = R.string.mp_scanning)
                                        } else {
                                            stringResource(id = R.string.mp_action_scan_lan)
                                        },
                                    )
                                }
                                Button(
                                    onClick = {
                                        val target = hostIpInput.trim()
                                        if (target.isNotEmpty()) {
                                            viewModel?.setMpLastHostIp(target)
                                            onLaunchClientSession(target, 0L)
                                        } else {
                                            statusMessage = context.getString(R.string.mp_error_enter_ip)
                                        }
                                    },
                                ) {
                                    Text(text = stringResource(id = R.string.mp_action_connect))
                                }
                                if (clientStatus.state == 3) {
                                    OutlinedButton(
                                        onClick = {
                                            scope.launch(Dispatchers.IO) {
                                                bridge?.mpDisconnectClient(config.mpWantSaveOnLeave)
                                            }
                                        },
                                    ) {
                                        Text(text = stringResource(id = R.string.mp_action_disconnect))
                                    }
                                }
                            }

                            if (discoveredRooms.isNotEmpty()) {
                                HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
                                Text(
                                    text = stringResource(id = R.string.mp_discovered_rooms),
                                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
                                )
                                discoveredRooms.forEach { room ->
                                    Row(
                                        modifier = Modifier.fillMaxWidth(),
                                        verticalAlignment = Alignment.CenterVertically,
                                        horizontalArrangement = Arrangement.SpaceBetween,
                                    ) {
                                        Text(
                                            text = "${room.hostIp} | libres: ${room.freeSlots} | KF ${room.keyframeMs} ms",
                                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                            modifier = Modifier.weight(1f),
                                        )
                                        TextButton(
                                            onClick = {
                                                viewModel?.setMpLastHostIp(room.hostIp)
                                                onLaunchClientSession(room.hostIp, room.roomId)
                                            },
                                        ) {
                                            Text(text = stringResource(id = R.string.mp_action_join))
                                        }
                                    }
                                }
                            }

                            HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)

                            Text(
                                text = stringResource(id = R.string.mp_client_local_render_title),
                                style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium),
                            )
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                PlainSelectButton(
                                    label = stringResource(id = R.string.settings_video_filter_nearest),
                                    selected = config.videoFilter == VideoFilterMode.NEAREST,
                                    onClick = { viewModel?.setVideoFilter(VideoFilterMode.NEAREST) },
                                )
                                PlainSelectButton(
                                    label = stringResource(id = R.string.settings_video_filter_linear),
                                    selected = config.videoFilter == VideoFilterMode.LINEAR,
                                    onClick = { viewModel?.setVideoFilter(VideoFilterMode.LINEAR) },
                                )
                            }
                            PlainSwitchRow(
                                title = stringResource(id = R.string.mp_want_save_leave_title),
                                subtitle = stringResource(id = R.string.mp_want_save_leave_sub),
                                checked = config.mpWantSaveOnLeave,
                                onCheckedChange = { viewModel?.setMpWantSaveOnLeave(it) },
                            )

                            if (clientStatus.state > 0 || clientStatus.lastError.isNotBlank()) {
                                HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
                                Text(
                                    text = "Estado: ${clientStatus.state} | Host: ${clientStatus.hostIp.ifBlank { "-" }} | P${clientStatus.slot + 1} | ${"%.1f".format(clientStatus.rttMs)} ms | ${"%.1f".format(clientStatus.videoFps)} fps | ${"%.0f".format(clientStatus.kbps)} kbps | ${if (clientStatus.audioDelegatedSpu) "SPU" else "ADPCM"}",
                                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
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
                    Text(
                        text = statusMessage,
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = PenguinDSSpacing.sm),
                    )
                }
            }
        }
    }
}

@Composable
private fun PlainSelectButton(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    val bg = if (selected) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.surface
    val fg = if (selected) MaterialTheme.colorScheme.onPrimary else MaterialTheme.colorScheme.onSurface
    val border = if (selected) null else BorderStroke(1.dp, MaterialTheme.colorScheme.outlineVariant)
    Surface(
        shape = RoundedCornerShape(8.dp),
        color = bg,
        border = border,
        onClick = onClick,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelLarge,
            color = fg,
            modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
        )
    }
}

@Composable
private fun PlainSwitchRow(
    title: String,
    subtitle: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
    ) {
        Column(modifier = Modifier.weight(1f)) {
            Text(
                text = title,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Text(
                text = subtitle,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Switch(
            checked = checked,
            onCheckedChange = onCheckedChange,
        )
    }
}
