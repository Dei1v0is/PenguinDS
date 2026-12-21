package com.penguinds.emu.ui.settings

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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.text.KeyboardOptions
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
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextOverflow
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.DiscoveredRoom
import com.penguinds.emu.data.MultiplayerError
import com.penguinds.emu.data.MultiplayerLatencyPreset
import com.penguinds.emu.data.MultiplayerLinkQuality
import com.penguinds.emu.data.MultiplayerMode
import com.penguinds.emu.data.MultiplayerPlayer
import com.penguinds.emu.data.MultiplayerStatus
import com.penguinds.emu.data.MultiplayerValidation
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.RegionCompatibility
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSelectionChip
import com.penguinds.emu.ui.theme.PenguinDSSpacing

@Composable
fun MultiplayerSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onNavigateBack: () -> Unit,
) {
    val mpStatus by viewModel.mpStatus.collectAsStateWithLifecycle()

    LaunchedEffect(Unit) {
        viewModel.refreshMpStatus()
        viewModel.startMpDiscovery()
    }
    DisposableEffect(Unit) {
        onDispose {
            viewModel.stopMpDiscovery()
        }
    }

    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_multiplayer),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        MultiplayerSettingsPane(
            config = config,
            status = mpStatus,
            onSetPlayerName = viewModel::setMpPlayerName,
            onSetMode = viewModel::setMpMode,
            onSetMaxPlayers = viewModel::setMpMaxPlayers,
            onSetPort = viewModel::setMpPort,
            onSetLatencyPreset = viewModel::setMpLatencyPreset,
            onStartDiscovery = viewModel::startMpDiscovery,
            onStopDiscovery = viewModel::stopMpDiscovery,
            onRefresh = viewModel::refreshMpStatus,
            onHostRoom = viewModel::hostMpRoom,
            onJoinRoom = viewModel::joinMpRoom,
            onLeaveSession = viewModel::leaveMpSession,
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun MultiplayerSettingsPane(
    config: PenguinDSConfig,
    status: MultiplayerStatus,
    onSetPlayerName: (String) -> Unit = {},
    onSetMode: (MultiplayerMode) -> Unit = {},
    onSetMaxPlayers: (Int) -> Unit = {},
    onSetPort: (Int) -> Unit = {},
    onSetLatencyPreset: (MultiplayerLatencyPreset) -> Unit = {},
    onStartDiscovery: () -> Unit = {},
    onStopDiscovery: () -> Unit = {},
    onRefresh: () -> Unit = {},
    onHostRoom: (String, Int, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onJoinRoom: (String, String, Int, MultiplayerMode, MultiplayerLatencyPreset) -> Unit = { _, _, _, _, _ -> },
    onLeaveSession: () -> Unit = {},
    contentPadding: PaddingValues = PaddingValues(PenguinDSSpacing.lg),
    modifier: Modifier = Modifier,
) {
    var nameDraft by rememberSaveable(config.mpPlayerName, config.firmwareUsername) {
        mutableStateOf(config.mpPlayerName.ifBlank { config.firmwareUsername })
    }
    var hostIpDraft by rememberSaveable(config.mpLastHostIp) {
        mutableStateOf(config.mpLastHostIp)
    }
    var portDraft by rememberSaveable(config.mpPort) {
        mutableStateOf(config.mpPort.toString())
    }
    var validationError by remember { mutableStateOf<String?>(null) }

    val invalidIpMsg = stringResource(id = R.string.mp_error_invalid_ip)
    val invalidPortMsg = stringResource(id = R.string.mp_error_invalid_port)
    val noWifiMsg = stringResource(id = R.string.mp_error_no_wifi)

    val parsedPort = portDraft.trim().toIntOrNull()
    val portValid = parsedPort != null && MultiplayerValidation.isValidPort(parsedPort)
    val effectiveMac = status.localMac.ifEmpty {
        if (config.mpMacSeed != 0) MultiplayerValidation.formatMacFromSeed(config.mpMacSeed) else ""
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        // 1. Estado de red Wi-Fi / LAN
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    PenguinDSListRow(
                        title = stringResource(id = R.string.mp_network_section),
                        subtitle = if (status.wifiConnected) {
                            stringResource(
                                id = R.string.mp_network_connected_sub,
                                status.localIp.ifEmpty { "—" },
                                status.port,
                            )
                        } else {
                            stringResource(id = R.string.mp_network_disconnected_sub)
                        },
                        iconPainter = painterResource(id = R.drawable.ic_wifi_mp),
                        trailing = {
                            PenguinDSBadge(
                                text = stringResource(
                                    id = if (status.wifiConnected) R.string.mp_status_ready else R.string.mp_status_offline,
                                ),
                                tone = if (status.wifiConnected) PenguinDSBadgeTone.SUCCESS else PenguinDSBadgeTone.WARNING,
                            )
                        },
                        showDivider = true,
                    )
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                    ) {
                        if (status.wifiConnected) {
                            val linkQuality = MultiplayerValidation.combinedLinkQuality(
                                status.wifiRssiDbm,
                                status.players,
                            )
                            val linkTone = when (linkQuality) {
                                MultiplayerLinkQuality.GOOD -> PenguinDSBadgeTone.SUCCESS
                                MultiplayerLinkQuality.FAIR -> PenguinDSBadgeTone.WARNING
                                MultiplayerLinkQuality.WEAK -> PenguinDSBadgeTone.ERROR
                                MultiplayerLinkQuality.UNKNOWN -> PenguinDSBadgeTone.NEUTRAL
                            }
                            val worstLatency = MultiplayerValidation.worstPeerLatency(status.players)
                            FlowRow(
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                if (status.wifiBandLabel.isNotEmpty()) {
                                    PenguinDSBadge(
                                        text = status.wifiBandLabel,
                                        tone = PenguinDSBadgeTone.NEUTRAL,
                                    )
                                }
                                if (status.wifiRssiDbm in -126..-1) {
                                    PenguinDSBadge(
                                        text = "${status.wifiRssiDbm} dBm",
                                        tone = linkTone,
                                    )
                                } else if (worstLatency != null && worstLatency.first >= 0) {
                                    // Hotspot/AP sin RSSI: usar telemetria real de los pares.
                                    PenguinDSBadge(
                                        text = "RTT ${worstLatency.first} ms",
                                        tone = linkTone,
                                    )
                                }
                                if (status.wifiLinkSpeedMbps > 0) {
                                    PenguinDSBadge(
                                        text = "${status.wifiLinkSpeedMbps} Mbps",
                                        tone = PenguinDSBadgeTone.NEUTRAL,
                                    )
                                }
                                if (status.wifiIsHotspot) {
                                    PenguinDSBadge(
                                        text = stringResource(id = R.string.mp_wifi_hotspot_badge),
                                        tone = PenguinDSBadgeTone.BRAND,
                                    )
                                } else if (!status.wifiHasInternet) {
                                    PenguinDSBadge(
                                        text = stringResource(id = R.string.mp_wifi_local_only_badge),
                                        tone = PenguinDSBadgeTone.BRAND,
                                    )
                                }
                            }
                            if (!status.wifiHasInternet && !status.wifiIsHotspot) {
                                Text(
                                    text = stringResource(id = R.string.mp_wifi_local_only_hint),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                )
                            }
                            if (MultiplayerValidation.isWeakSignal(status.wifiRssiDbm) ||
                                linkQuality == MultiplayerLinkQuality.WEAK
                            ) {
                                Text(
                                    text = stringResource(id = R.string.mp_wifi_weak_signal_warning),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.error,
                                )
                            }
                        }
                        if (effectiveMac.isNotEmpty()) {
                            Text(
                                text = stringResource(id = R.string.mp_local_mac, effectiveMac),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        if (status.localGameCode.isNotEmpty()) {
                            val region = MultiplayerValidation.regionLabel(status.localGameCode)
                            Text(
                                text = stringResource(
                                    id = R.string.mp_local_rom_code,
                                    status.localGameCode,
                                    region.ifEmpty { "—" },
                                ),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                        Text(
                            text = stringResource(id = R.string.mp_region_hint),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        if (status.lastError != MultiplayerError.NONE) {
                            Text(
                                text = mpErrorText(status.lastError),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.error,
                            )
                        }
                        validationError?.let { msg ->
                            Text(
                                text = msg,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.error,
                            )
                        }
                    }
                }
            }
        }

        // 2. Sala activa (cuando ya esta conectado o creando sala)
        if (status.inSession) {
            item {
                PenguinDSMaxWidthContainer {
                    ActiveRoomCard(
                        status = status,
                        onLeaveSession = onLeaveSession,
                    )
                }
            }
        }

        // 3. Salas detectadas en el mismo Wi-Fi y union manual
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    PenguinDSListRow(
                        title = stringResource(id = R.string.mp_discovery_section),
                        subtitle = stringResource(
                            id = if (status.discovering) R.string.mp_discovery_scanning else R.string.mp_discovery_idle,
                        ),
                        iconPainter = painterResource(id = R.drawable.ic_refresh),
                        showDivider = true,
                    )
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                    ) {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            PenguinDSSecondaryButton(
                                text = stringResource(
                                    id = if (status.discovering) R.string.mp_stop_scan else R.string.mp_start_scan,
                                ),
                                onClick = {
                                    validationError = null
                                    if (status.discovering) onStopDiscovery() else onStartDiscovery()
                                },
                                outlined = true,
                            )
                            PenguinDSSecondaryButton(
                                text = stringResource(id = R.string.mp_refresh),
                                onClick = onRefresh,
                                outlined = true,
                            )
                        }

                        if (status.rooms.isEmpty()) {
                            Text(
                                text = stringResource(id = R.string.mp_no_rooms_found),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        } else {
                            status.rooms.forEachIndexed { index, room ->
                                DiscoveredRoomItem(
                                    room = room,
                                    localGameCode = status.localGameCode,
                                    enabled = !status.inSession && room.numPlayers < room.maxPlayers,
                                    onJoin = {
                                        validationError = null
                                        if (!status.wifiConnected) {
                                            validationError = noWifiMsg
                                        } else {
                                            onSetPlayerName(nameDraft)
                                            onJoinRoom(
                                                nameDraft,
                                                room.hostIp,
                                                room.port,
                                                config.mpMode,
                                                config.mpLatencyPreset,
                                            )
                                        }
                                    },
                                )
                                if (index < status.rooms.lastIndex) {
                                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                                }
                            }
                        }

                        HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)

                        Text(
                            text = stringResource(id = R.string.mp_manual_join_title),
                            style = MaterialTheme.typography.titleSmall,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        OutlinedTextField(
                            value = hostIpDraft,
                            onValueChange = {
                                hostIpDraft = it.filter { ch -> ch.isDigit() || ch == '.' }.take(15)
                                validationError = null
                            },
                            label = { Text(stringResource(id = R.string.mp_host_ip_label)) },
                            placeholder = { Text("192.168.1.10") },
                            singleLine = true,
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            modifier = Modifier.fillMaxWidth(),
                        )
                        PenguinDSPrimaryButton(
                            text = stringResource(id = R.string.mp_join_button),
                            enabled = !status.inSession,
                            onClick = {
                                validationError = null
                                when {
                                    !status.wifiConnected -> validationError = noWifiMsg
                                    !MultiplayerValidation.isValidIpv4(hostIpDraft) -> validationError = invalidIpMsg
                                    !portValid -> validationError = invalidPortMsg
                                    else -> {
                                        onSetPlayerName(nameDraft)
                                        onSetPort(parsedPort!!)
                                        onJoinRoom(
                                            nameDraft,
                                            hostIpDraft.trim(),
                                            parsedPort,
                                            config.mpMode,
                                            config.mpLatencyPreset,
                                        )
                                    }
                                }
                            },
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
            }
        }

        // 4. Crear sala (Host) y opciones recomendadas
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    PenguinDSListRow(
                        title = stringResource(id = R.string.mp_options_section),
                        subtitle = stringResource(id = R.string.mp_options_section_sub),
                        iconPainter = painterResource(id = R.drawable.ic_tune),
                        showDivider = true,
                    )
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                    ) {
                        OutlinedTextField(
                            value = nameDraft,
                            onValueChange = { nameDraft = it.take(24) },
                            label = { Text(stringResource(id = R.string.mp_player_name_label)) },
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth(),
                        )

                        Text(
                            text = stringResource(id = R.string.mp_mode_label),
                            style = MaterialTheme.typography.titleSmall,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_mode_auto),
                                selected = config.mpMode == MultiplayerMode.AUTO,
                                onClick = { onSetMode(MultiplayerMode.AUTO) },
                            )
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_mode_multicard),
                                selected = config.mpMode == MultiplayerMode.MULTI_CARD,
                                onClick = { onSetMode(MultiplayerMode.MULTI_CARD) },
                            )
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_mode_download_play),
                                selected = config.mpMode == MultiplayerMode.DOWNLOAD_PLAY,
                                onClick = { onSetMode(MultiplayerMode.DOWNLOAD_PLAY) },
                            )
                        }
                        Text(
                            text = stringResource(id = R.string.mp_download_play_hint),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )

                        Text(
                            text = stringResource(id = R.string.mp_max_players_label),
                            style = MaterialTheme.typography.titleSmall,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            MultiplayerStatus.PLAYER_LIMIT_OPTIONS.forEach { limit ->
                                PenguinDSSelectionChip(
                                    label = limit.toString(),
                                    selected = config.mpMaxPlayers == limit,
                                    onClick = { onSetMaxPlayers(limit) },
                                )
                            }
                        }
                        Text(
                            text = stringResource(id = R.string.mp_max_players_hint),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )

                        Text(
                            text = stringResource(id = R.string.mp_latency_label),
                            style = MaterialTheme.typography.titleSmall,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_latency_low),
                                selected = config.mpLatencyPreset == MultiplayerLatencyPreset.LOW,
                                onClick = { onSetLatencyPreset(MultiplayerLatencyPreset.LOW) },
                            )
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_latency_balanced),
                                selected = config.mpLatencyPreset == MultiplayerLatencyPreset.BALANCED,
                                onClick = { onSetLatencyPreset(MultiplayerLatencyPreset.BALANCED) },
                            )
                            PenguinDSSelectionChip(
                                label = stringResource(id = R.string.mp_latency_stable),
                                selected = config.mpLatencyPreset == MultiplayerLatencyPreset.STABLE,
                                onClick = { onSetLatencyPreset(MultiplayerLatencyPreset.STABLE) },
                            )
                        }

                        OutlinedTextField(
                            value = portDraft,
                            onValueChange = {
                                portDraft = it.filter(Char::isDigit).take(5)
                                validationError = null
                            },
                            label = { Text(stringResource(id = R.string.mp_port_label)) },
                            isError = portDraft.isNotEmpty() && !portValid,
                            singleLine = true,
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            modifier = Modifier.fillMaxWidth(),
                        )

                        PenguinDSPrimaryButton(
                            text = stringResource(id = R.string.mp_host_button),
                            enabled = !status.inSession,
                            onClick = {
                                validationError = null
                                when {
                                    !status.wifiConnected -> validationError = noWifiMsg
                                    !portValid -> validationError = invalidPortMsg
                                    else -> {
                                        onSetPlayerName(nameDraft)
                                        onSetPort(parsedPort!!)
                                        onHostRoom(
                                            nameDraft,
                                            config.mpMaxPlayers,
                                            parsedPort,
                                            config.mpMode,
                                            config.mpLatencyPreset,
                                        )
                                    }
                                }
                            },
                            modifier = Modifier.fillMaxWidth(),
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ActiveRoomCard(
    status: MultiplayerStatus,
    onLeaveSession: () -> Unit,
) {
    PenguinDSCard {
        PenguinDSListRow(
            title = stringResource(
                id = if (status.isHost) R.string.mp_room_hosting else R.string.mp_room_joined,
                status.players.size,
                status.maxPlayers,
            ),
            subtitle = stringResource(
                id = R.string.mp_room_stats_sub,
                status.txPackets,
                status.rxPackets,
                status.droppedPackets,
            ),
            iconPainter = painterResource(id = R.drawable.ic_wifi_mp),
            trailing = {
                PenguinDSBadge(
                    text = stringResource(
                        id = if (status.isHost) R.string.mp_role_host else R.string.mp_role_client,
                    ),
                    tone = PenguinDSBadgeTone.BRAND,
                )
            },
            showDivider = true,
        )
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(PenguinDSSpacing.lg),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
        ) {
            val hostGameCode = status.hostGameCode
            status.players.forEachIndexed { index, player ->
                PlayerRow(
                    player = player,
                    hostGameCode = hostGameCode,
                    roomMode = status.mode,
                )
                if (index < status.players.lastIndex) {
                    HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
                }
            }
            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
            Text(
                text = stringResource(id = R.string.mp_ff_disabled_hint),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            PenguinDSSecondaryButton(
                text = stringResource(id = R.string.mp_leave_button),
                onClick = onLeaveSession,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PlayerRow(
    player: MultiplayerPlayer,
    hostGameCode: String,
    roomMode: MultiplayerMode,
) {
    val compat = if (player.isHost) {
        RegionCompatibility.MATCH
    } else {
        MultiplayerValidation.checkCompatibility(hostGameCode, player.gameCode, roomMode)
    }
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = PenguinDSSpacing.xs),
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            Text(
                text = if (player.isLocal) "${player.name} (${stringResource(R.string.mp_you_label)})" else player.name,
                style = MaterialTheme.typography.bodyLarge,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f),
            )
            if (player.rttMs >= 0 && !player.isLocal) {
                val rttLabel = if (player.jitterMs >= 0) {
                    "${player.rttMs} ms (±${player.jitterMs})"
                } else {
                    "${player.rttMs} ms"
                }
                Text(
                    text = rttLabel,
                    style = MaterialTheme.typography.bodySmall,
                    color = if (MultiplayerValidation.isHighLatency(player.rttMs, player.jitterMs)) {
                        MaterialTheme.colorScheme.error
                    } else {
                        MaterialTheme.colorScheme.onSurfaceVariant
                    },
                )
            }
        }
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
        ) {
            PenguinDSBadge(
                text = stringResource(id = if (player.isHost) R.string.mp_role_host else R.string.mp_role_client),
                tone = if (player.isHost) PenguinDSBadgeTone.BRAND else PenguinDSBadgeTone.NEUTRAL,
            )
            PenguinDSBadge(
                text = stringResource(
                    id = if (player.wifiActive) R.string.mp_wifi_ds_on else R.string.mp_wifi_ds_wait,
                ),
                tone = if (player.wifiActive) PenguinDSBadgeTone.SUCCESS else PenguinDSBadgeTone.NEUTRAL,
            )
            if (player.gameCode.isNotEmpty()) {
                val region = MultiplayerValidation.regionLabel(player.gameCode)
                PenguinDSBadge(
                    text = if (region.isNotEmpty()) "${player.gameCode} · $region" else player.gameCode,
                    tone = when (compat) {
                        RegionCompatibility.DIFFERENT_REGION,
                        RegionCompatibility.DIFFERENT_GAME,
                        -> PenguinDSBadgeTone.WARNING
                        else -> PenguinDSBadgeTone.NEUTRAL
                    },
                )
            }
        }
        if (compat == RegionCompatibility.DIFFERENT_REGION) {
            Text(
                text = stringResource(id = R.string.mp_region_mismatch_warning),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        } else if (compat == RegionCompatibility.DIFFERENT_GAME) {
            Text(
                text = stringResource(id = R.string.mp_game_mismatch_warning),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DiscoveredRoomItem(
    room: DiscoveredRoom,
    localGameCode: String,
    enabled: Boolean,
    onJoin: () -> Unit,
) {
    val compat = MultiplayerValidation.checkCompatibility(room.gameCode, localGameCode, room.mode)
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = PenguinDSSpacing.xs),
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
    ) {
        Text(
            text = room.sessionName,
            style = MaterialTheme.typography.titleSmall,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        Text(
            text = "${room.hostIp}:${room.port} · ${room.numPlayers}/${room.maxPlayers}",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        FlowRow(
            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
        ) {
            if (room.gameCode.isNotEmpty()) {
                val region = MultiplayerValidation.regionLabel(room.gameCode)
                PenguinDSBadge(
                    text = if (region.isNotEmpty()) "${room.gameCode} · $region" else room.gameCode,
                    tone = when (compat) {
                        RegionCompatibility.DIFFERENT_REGION,
                        RegionCompatibility.DIFFERENT_GAME,
                        -> PenguinDSBadgeTone.WARNING
                        else -> PenguinDSBadgeTone.BRAND
                    },
                )
            }
            if (room.playing) {
                PenguinDSBadge(
                    text = stringResource(id = R.string.mp_room_playing),
                    tone = PenguinDSBadgeTone.SUCCESS,
                )
            }
        }
        if (compat == RegionCompatibility.DIFFERENT_REGION) {
            Text(
                text = stringResource(id = R.string.mp_region_mismatch_warning),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
        }
        PenguinDSSecondaryButton(
            text = stringResource(
                id = if (room.numPlayers >= room.maxPlayers) R.string.mp_room_full else R.string.mp_join_button,
            ),
            enabled = enabled,
            onClick = onJoin,
            outlined = true,
        )
    }
}

@Composable
private fun mpErrorText(error: MultiplayerError): String = stringResource(
    id = when (error) {
        MultiplayerError.NO_WIFI -> R.string.mp_error_no_wifi
        MultiplayerError.INVALID_IP -> R.string.mp_error_invalid_ip
        MultiplayerError.INVALID_PORT -> R.string.mp_error_invalid_port
        MultiplayerError.ROOM_FULL -> R.string.mp_error_room_full
        MultiplayerError.TIMEOUT -> R.string.mp_error_timeout
        MultiplayerError.VERSION_MISMATCH -> R.string.mp_error_version_mismatch
        MultiplayerError.HOST_DISCONNECTED -> R.string.mp_error_host_disconnected
        MultiplayerError.BIND_FAILED -> R.string.mp_error_bind_failed
        else -> R.string.mp_error_generic
    },
)
