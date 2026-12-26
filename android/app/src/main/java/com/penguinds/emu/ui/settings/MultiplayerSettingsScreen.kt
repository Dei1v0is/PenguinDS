package com.penguinds.emu.ui.settings

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.documentfile.provider.DocumentFile
import com.penguinds.emu.R
import com.penguinds.emu.data.ClientStatusSnapshot
import com.penguinds.emu.data.DiscoveredRoomInfo
import com.penguinds.emu.data.HardwareSummary
import com.penguinds.emu.data.HostStatusSnapshot
import com.penguinds.emu.data.MultiplayerJsonParser
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.MultiplayerRole
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.ui.theme.PenguinDSActionDialog
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDestructiveButton
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import kotlinx.coroutines.Dispatchers
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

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

    var hwSummary by remember { mutableStateOf(HardwareSummary()) }
    var hostStatus by remember { mutableStateOf(HostStatusSnapshot()) }
    var clientStatus by remember { mutableStateOf(ClientStatusSnapshot()) }
    var discoveredRooms by remember { mutableStateOf<List<DiscoveredRoomInfo>>(emptyList()) }
    var isScanning by remember { mutableStateOf(false) }
    var hasScanned by remember { mutableStateOf(false) }
    var statusMessage by remember { mutableStateOf("") }

    // El selector de multijugador solo expone Host y Cliente (sin afectar el modo individual).
    val activeRole = if (config.mpRole == MultiplayerRole.CLIENT) {
        MultiplayerRole.CLIENT
    } else {
        MultiplayerRole.HOST
    }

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

    val mpLifecycleOwner = LocalLifecycleOwner.current
    LaunchedEffect(bridge, mpLifecycleOwner) {
        if (bridge == null || !bridge.isAvailable) return@LaunchedEffect
        mpLifecycleOwner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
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
    }

    LaunchedEffect(isScanning, bridge) {
        if (!isScanning) return@LaunchedEffect
        hasScanned = true
        if (bridge == null || !bridge.isAvailable) {
            isScanning = false
            discoveredRooms = emptyList()
            return@LaunchedEffect
        }
        withContext(Dispatchers.IO) { bridge.mpStartDiscovery() }
        var found: List<DiscoveredRoomInfo> = emptyList()
        for (attempt in 0 until 6) {
            delay(500)
            found = withContext(Dispatchers.IO) {
                MultiplayerJsonParser.parseDiscoveredRooms(bridge.mpGetDiscoveredRoomsJson())
            }
            discoveredRooms = found
            if (found.isNotEmpty()) break
        }
        isScanning = false
    }

    val roleOptions = listOf(
        MultiplayerRole.HOST to stringResource(id = R.string.mp_role_host),
        MultiplayerRole.CLIENT to stringResource(id = R.string.mp_role_client),
    )

    val guestOptions = (1..7).map { count ->
        count to stringResource(id = R.string.mp_players_option, count + 1)
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        // 1. Informacion LAN offline compacta
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(
                                horizontal = PenguinDSDimens.RowHorizontalPadding,
                                vertical = PenguinDSSpacing.md,
                            ),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                    ) {
                        Text(
                            text = stringResource(id = R.string.mp_offline_description_compact),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurface,
                        )
                        Text(
                            text = stringResource(id = R.string.mp_local_ip_label, hwSummary.localIp.ifBlank { "-" }),
                            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                }
            }
        }

        // 2. Rol de sesion (Host / Cliente)
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    PlainDropdownRow(
                        title = stringResource(id = R.string.mp_section_role),
                        options = roleOptions,
                        selected = activeRole,
                        showDivider = false,
                        onSelect = { viewModel?.setMpRole(it) },
                    )
                }
            }
        }

        // 3. Configuracion de Host y zona de clientes
        if (activeRole == MultiplayerRole.HOST) {
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_host_config))

                        val guestCount = config.mpGuestCount.coerceIn(1, 7)
                        PlainDropdownRow(
                            title = stringResource(id = R.string.mp_players_count_title),
                            options = guestOptions,
                            selected = guestCount,
                            supportingText = stringResource(id = R.string.mp_players_count_hint),
                            showDivider = true,
                            onSelect = { viewModel?.setMpGuestCount(it) },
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

            // Zona visible de jugadores conectados en el Host
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_host_players))
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(
                                    start = PenguinDSDimens.RowHorizontalPadding,
                                    end = PenguinDSDimens.RowHorizontalPadding,
                                    bottom = PenguinDSSpacing.sm,
                                ),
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
                        }
                        val slotCount = if (hostStatus.running && hostStatus.slots.isNotEmpty()) {
                            hostStatus.slots.size
                        } else {
                            config.mpGuestCount.coerceIn(1, 7)
                        }
                        repeat(slotCount) { idx ->
                            val slot = hostStatus.slots.getOrNull(idx)
                            val isReady = slot?.ready == true
                            val isConnecting = slot?.connected == true && !isReady
                            val stateText = when {
                                isReady -> stringResource(id = R.string.mp_slot_ready)
                                isConnecting -> stringResource(id = R.string.mp_slot_connecting)
                                else -> stringResource(id = R.string.mp_slot_waiting)
                            }
                            val badgeTone = when {
                                isReady -> PenguinDSBadgeTone.SUCCESS
                                isConnecting -> PenguinDSBadgeTone.WARNING
                                else -> PenguinDSBadgeTone.NEUTRAL
                            }
                            val displayName = slot?.clientName
                                ?.takeIf { it.isNotBlank() && slot.connected }
                                ?: "P${(slot?.slot ?: (idx + 1)) + 1}"
                            val detail = if (slot != null && slot.connected) {
                                val codecText = if (slot.videoCodec == "h264") {
                                    stringResource(id = R.string.mp_codec_h264)
                                } else {
                                    stringResource(id = R.string.mp_codec_raw)
                                }
                                "${slot.clientIp.ifBlank { "-" }} · $codecText · ${"%.1f".format(slot.rttMs)} ms · ${"%.1f".format(slot.fps)} fps"
                            } else {
                                stringResource(id = R.string.mp_client_slot_empty)
                            }
                            PenguinDSListRow(
                                title = displayName,
                                subtitle = detail,
                                showDivider = idx < slotCount - 1,
                                trailing = {
                                    PenguinDSBadge(text = stateText, tone = badgeTone)
                                },
                            )
                        }
                    }
                }
            }
        }

        // 4. Configuracion de Cliente y tarjeta de cliente (solo visible en modo Cliente)
        if (activeRole == MultiplayerRole.CLIENT) {
            val localUserName = config.firmwareUsername.ifBlank { "PenguinDS" }
            item {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_client_card))

                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(
                                    start = PenguinDSDimens.RowHorizontalPadding,
                                    end = PenguinDSDimens.RowHorizontalPadding,
                                    bottom = PenguinDSSpacing.md,
                                ),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            Text(
                                text = stringResource(id = R.string.mp_client_username_label, localUserName),
                                style = MaterialTheme.typography.titleSmall,
                                color = MaterialTheme.colorScheme.onSurface,
                            )
                            Text(
                                text = stringResource(id = R.string.mp_client_username_hint),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                            PenguinDSPrimaryButton(
                                text = if (isScanning) {
                                    stringResource(id = R.string.mp_scanning)
                                } else {
                                    stringResource(id = R.string.mp_action_scan)
                                },
                                enabled = !isScanning,
                                onClick = {
                                    statusMessage = ""
                                    discoveredRooms = emptyList()
                                    isScanning = true
                                },
                                modifier = Modifier.fillMaxWidth(),
                            )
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

                        if (clientStatus.state > 0 || clientStatus.lastError.isNotBlank()) {
                            HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)
                            Column(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(
                                        horizontal = PenguinDSDimens.RowHorizontalPadding,
                                        vertical = PenguinDSSpacing.sm,
                                    ),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            ) {
                                val cliVideo = if (clientStatus.videoCodec == "h264") {
                                    stringResource(id = R.string.mp_codec_h264)
                                } else {
                                    stringResource(id = R.string.mp_codec_raw)
                                }
                                val cliFb = if (clientStatus.videoFallback) {
                                    " (${stringResource(id = R.string.mp_codec_fallback)})"
                                } else {
                                    ""
                                }
                                val playerTitle = clientStatus.playerName
                                    .ifBlank { localUserName }
                                val hostTitle = clientStatus.hostName
                                    .ifBlank { clientStatus.hostIp.ifBlank { "-" } }
                                Text(
                                    text = "$playerTitle ↔ $hostTitle · $cliVideo$cliFb · ${"%.1f".format(clientStatus.rttMs)} ms · ${"%.1f".format(clientStatus.videoFps)} fps",
                                    style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace),
                                    color = MaterialTheme.colorScheme.onSurface,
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

                        HorizontalDivider(thickness = 0.5.dp, color = MaterialTheme.colorScheme.outlineVariant)

                        if (discoveredRooms.isNotEmpty()) {
                            discoveredRooms.forEachIndexed { idx, room ->
                                val roomTitle = room.hostName.ifBlank { room.hostIp }
                                PenguinDSListRow(
                                    title = roomTitle,
                                    subtitle = stringResource(
                                        id = R.string.mp_discovered_room_detail,
                                        room.hostIp,
                                        room.freeSlots,
                                    ),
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
                        } else {
                            Text(
                                text = when {
                                    isScanning -> stringResource(id = R.string.mp_scanning)
                                    hasScanned -> stringResource(id = R.string.mp_no_rooms_found_clean)
                                    else -> stringResource(id = R.string.mp_client_card_idle)
                                },
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                modifier = Modifier.padding(
                                    horizontal = PenguinDSDimens.RowHorizontalPadding,
                                    vertical = PenguinDSSpacing.md,
                                ),
                            )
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
    }

    if (expanded) {
        PenguinDSActionDialog(
            title = title,
            subtitle = supportingText,
            onDismissRequest = { expanded = false },
            actions = {
                options.forEachIndexed { idx, (value, label) ->
                    val isSelected = value == selected
                    PenguinDSListRow(
                        title = label,
                        selected = isSelected,
                        showDivider = idx < options.lastIndex,
                        titleMaxLines = 2,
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
                    text = stringResource(id = R.string.action_cancel),
                    onClick = { expanded = false },
                    outlined = true,
                    modifier = Modifier.fillMaxWidth(),
                )
            },
        )
    }
}
