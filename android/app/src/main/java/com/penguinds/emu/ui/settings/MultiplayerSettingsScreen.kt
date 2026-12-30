package com.penguinds.emu.ui.settings

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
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
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.repeatOnLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.DsMultiplayerCatalog
import com.penguinds.emu.data.DsMultiplayerSupport
import com.penguinds.emu.data.HardwareSummary
import com.penguinds.emu.data.MultiplayerPlatformHelper
import com.penguinds.emu.data.P2PJsonParser
import com.penguinds.emu.data.P2PPlayerSnapshot
import com.penguinds.emu.data.P2PSnapshot
import com.penguinds.emu.data.PenguinDSConfig
import com.penguinds.emu.data.RomEntry
import com.penguinds.emu.ui.romlist.RomIcon
import com.penguinds.emu.ui.romlist.RomListUiState
import com.penguinds.emu.ui.romlist.RomListViewModel
import com.penguinds.emu.ui.theme.PenguinDSActionDialog
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSCardShape
import com.penguinds.emu.ui.theme.PenguinDSDestructiveButton
import com.penguinds.emu.ui.theme.PenguinDSDialogButtonRow
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import java.io.File
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@Composable
fun MultiplayerSettingsScreen(
    config: PenguinDSConfig,
    viewModel: SettingsViewModel,
    onLaunchP2PGame: (romUri: String, romName: String) -> Unit = { _, _ -> },
    onLaunchFirmware: () -> Unit = {},
    romListViewModel: RomListViewModel? = null,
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
            romListViewModel = romListViewModel,
            onLaunchP2PGame = onLaunchP2PGame,
            onLaunchFirmware = onLaunchFirmware,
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
    romListViewModel: RomListViewModel? = null,
    onLaunchP2PGame: (romUri: String, romName: String) -> Unit = { _, _ -> },
    onLaunchFirmware: () -> Unit = {},
) {
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = rememberCoroutineScope()
    val bridge = viewModel?.getBridge()
    val p2pBackendReady = (bridge != null && bridge.isAvailable)
    val engineShortName = stringResource(id = R.string.mp_engine_short_melonds)

    var hwSummary by remember { mutableStateOf(HardwareSummary()) }
    var p2pSnap by remember { mutableStateOf(P2PSnapshot()) }
    var p2pMaxPlayers by rememberSaveable { mutableIntStateOf(8) }
    var p2pIsScanning by remember { mutableStateOf(false) }
    var p2pHasScanned by remember { mutableStateOf(false) }
    var p2pBusy by remember { mutableStateOf(false) }
    var statusMessage by remember { mutableStateOf("") }
    var showP2PRomPicker by remember { mutableStateOf(false) }
    var showManualIpDialog by remember { mutableStateOf(false) }
    var manualHostIp by rememberSaveable { mutableStateOf("") }
    var showBiosRequiredDialog by remember { mutableStateOf(false) }

    val biosStatus = if (viewModel != null) {
        viewModel.biosStatus.collectAsStateWithLifecycle().value
    } else {
        null
    }
    val firmwareLength = remember(config.useCustomBios, biosStatus) {
        if (!config.useCustomBios || biosStatus?.isCompleteSet != true) 0L
        else viewModel?.biosManager?.getFirmwarePathOrNull(true)?.let { File(it).length() } ?: 0L
    }
    val hasBootableFirmware = firmwareLength >= 0x40000L

    fun p2pReadSnapshotOrNull(): P2PSnapshot? = P2PJsonParser.parseSnapshotOrNull(
        bridge?.p2pGetSnapshotJson().orEmpty(),
    )

    DisposableEffect(context) {
        val multicastLock = MultiplayerPlatformHelper.acquireMulticastLock(context)
        val wifiBound = MultiplayerPlatformHelper.acquireWifiNetworkBinding(context)
        onDispose {
            if (wifiBound) MultiplayerPlatformHelper.releaseWifiNetworkBinding(context)
            if (multicastLock != null) MultiplayerPlatformHelper.releaseMulticastLock()
        }
    }

    LaunchedEffect(viewModel) {
        if (viewModel != null) hwSummary = viewModel.loadHardwareSummary()
    }

    val mpLifecycleOwner = LocalLifecycleOwner.current
    DisposableEffect(context, p2pSnap.isRoomActive) {
        if (!p2pSnap.isRoomActive) {
            onDispose { }
        } else {
            val wifiLock = MultiplayerPlatformHelper.acquireLowLatencyWifiLock(context)
            onDispose {
                if (wifiLock != null) MultiplayerPlatformHelper.releaseLowLatencyWifiLock()
            }
        }
    }

    LaunchedEffect(bridge, mpLifecycleOwner) {
        if (bridge == null || !bridge.isAvailable) return@LaunchedEffect
        var tick = 0
        mpLifecycleOwner.lifecycle.repeatOnLifecycle(Lifecycle.State.RESUMED) {
            while (true) {
                val snap = withContext(Dispatchers.IO) { p2pReadSnapshotOrNull() }
                if (snap != null) {
                    p2pSnap = snap
                }
                if (viewModel != null && tick % 4 == 0) {
                    hwSummary = viewModel.loadHardwareSummary()
                }
                tick++
                delay(500)
            }
        }
    }

    LaunchedEffect(p2pIsScanning, bridge) {
        if (!p2pIsScanning) return@LaunchedEffect
        p2pHasScanned = true
        if (!p2pBackendReady) {
            p2pIsScanning = false
            return@LaunchedEffect
        }
        val rc = withContext(Dispatchers.IO) {
            bridge?.p2pStartDiscovery() ?: -3
        }
        if (rc != 0) {
            statusMessage = context.getString(R.string.mp_p2p_error_open)
            p2pIsScanning = false
            return@LaunchedEffect
        }
        for (attempt in 0 until 12) {
            delay(500)
            val snap = withContext(Dispatchers.IO) { p2pReadSnapshotOrNull() }
            if (snap != null) {
                p2pSnap = snap
                if (snap.isRoomActive) break
            }
        }
        p2pIsScanning = false
    }

    val p2pCapacityOptions = (2..16).map { count ->
        count to stringResource(id = R.string.mp_players_option, count)
    }
    val localUserName = config.firmwareUsername.ifBlank { "PenguinDS" }
    val activeP2PPlayers = p2pSnap.players.filter { it.status in 1..3 }

    fun joinRoomByAddress(hostIp: String) {
        val targetIp = hostIp.trim()
        if (targetIp.isBlank() || !p2pBackendReady) return
        p2pBusy = true
        p2pIsScanning = false
        statusMessage = ""
        scope.launch {
            val rc = withContext(Dispatchers.IO) {
                bridge?.p2pStartClient(localUserName, targetIp, 0L, 0L, 0) ?: -3
            }
            val snap = withContext(Dispatchers.IO) { p2pReadSnapshotOrNull() }
            if (snap != null) p2pSnap = snap
            if (rc == -5) {
                statusMessage = context.getString(R.string.mp_p2p_version_mismatch)
            } else if (rc != 0) {
                statusMessage = snap?.error?.ifBlank { context.getString(R.string.mp_p2p_error_open) }
                    ?: context.getString(R.string.mp_p2p_error_open)
            }
            p2pBusy = false
            if (viewModel != null) hwSummary = viewModel.loadHardwareSummary()
        }
    }

    fun startHostRoom() {
        if (!p2pBackendReady) return
        p2pBusy = true
        p2pIsScanning = false
        statusMessage = ""
        scope.launch {
            val rc = withContext(Dispatchers.IO) {
                val maxP = p2pMaxPlayers.coerceIn(2, 16)
                bridge?.p2pStartHost(localUserName, maxP, 0L, 0L, 0) ?: -3
            }
            p2pReadSnapshotOrNull()?.let { p2pSnap = it }
            if (rc != 0) statusMessage = context.getString(R.string.mp_p2p_error_open)
            p2pBusy = false
            if (viewModel != null) hwSummary = viewModel.loadHardwareSummary()
        }
    }

    fun stopActiveRoom() {
        p2pBusy = true
        statusMessage = ""
        scope.launch {
            withContext(Dispatchers.IO) {
                bridge?.p2pCancelConnect(true)
                bridge?.p2pStop()
            }
            p2pReadSnapshotOrNull()?.let { p2pSnap = it }
            p2pBusy = false
        }
    }

    fun openDownloadPlayMenu() {
        if (!hasBootableFirmware) showBiosRequiredDialog = true
        else onLaunchFirmware()
    }

    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
    ) {
        // 1. Local status hero card
        item(key = "mp_local_status") {
            PenguinDSMaxWidthContainer {
                val active = p2pSnap.isRoomActive
                Surface(
                    modifier = Modifier.fillMaxWidth(),
                    shape = PenguinDSCardShape,
                    color = if (active) {
                        PenguinDSTheme.colors.accent.copy(alpha = 0.12f)
                    } else {
                        MaterialTheme.colorScheme.surfaceContainerLow
                    },
                    border = BorderStroke(
                        width = 1.dp,
                        color = if (active) {
                            PenguinDSTheme.colors.accent.copy(alpha = 0.45f)
                        } else {
                            MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.6f)
                        },
                    ),
                ) {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSDimens.RowHorizontalPadding),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.SpaceBetween,
                        ) {
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                modifier = Modifier.weight(1f),
                            ) {
                                Box(
                                    modifier = Modifier
                                        .size(8.dp)
                                        .clip(CircleShape)
                                        .background(
                                            if (active) PenguinDSTheme.colors.accent
                                            else MaterialTheme.colorScheme.onSurfaceVariant.copy(alpha = 0.5f),
                                        ),
                                )
                                Text(
                                    text = when {
                                        p2pSnap.isHost -> stringResource(
                                            id = R.string.mp_p2p_room_active_host,
                                            activeP2PPlayers.size,
                                            p2pMaxPlayers.coerceIn(2, 16),
                                        )
                                        p2pSnap.isClient -> stringResource(
                                            id = R.string.mp_p2p_room_active_client,
                                            activeP2PPlayers.size,
                                        )
                                        else -> stringResource(id = R.string.mp_mode_local_title)
                                    },
                                    style = MaterialTheme.typography.titleSmall,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    maxLines = 2,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                            Spacer(modifier = Modifier.width(PenguinDSSpacing.xs))
                            PenguinDSBadge(
                                text = engineShortName,
                                tone = PenguinDSBadgeTone.BRAND,
                            )
                        }
                        Text(
                            text = stringResource(id = R.string.mp_local_desc_compact),
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            InfoPill(label = "IP ${hwSummary.localIp.ifBlank { "-" }}")
                            InfoPill(label = "UDP 7063/7064")
                            if (p2pSnap.mac.isNotBlank() && p2pSnap.mac != "00:00:00:00:00:00") {
                                InfoPill(label = "MAC ${p2pSnap.mac}")
                            }
                            if (p2pSnap.sentPackets > 0L || p2pSnap.receivedPackets > 0L) {
                                InfoPill(
                                    label = stringResource(
                                        id = R.string.mp_p2p_packets_label,
                                        p2pSnap.sentPackets,
                                        p2pSnap.receivedPackets,
                                    ),
                                )
                            }
                        }
                        when {
                            p2pSnap.versionMismatch -> Text(
                                text = stringResource(id = R.string.mp_p2p_version_mismatch),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.error,
                            )
                            p2pSnap.error.isNotBlank() -> Text(
                                text = p2pSnap.error,
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.error,
                            )
                        }
                    }
                }
            }
        }

        // 2. Room controls (Crear sala / Buscar en LAN)
        item(key = "mp_local_actions") {
            val fontScale = androidx.compose.ui.platform.LocalDensity.current.fontScale
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    key(p2pSnap.isRoomActive) {
                        if (!p2pSnap.isRoomActive) {
                            PlainDropdownRow(
                                title = stringResource(id = R.string.mp_p2p_max_players),
                                options = p2pCapacityOptions,
                                selected = p2pMaxPlayers.coerceIn(2, 16),
                                showDivider = true,
                                onSelect = { p2pMaxPlayers = it.coerceIn(2, 16) },
                            )
                            Column(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(PenguinDSDimens.RowHorizontalPadding),
                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            ) {
                                BoxWithConstraints(modifier = Modifier.fillMaxWidth()) {
                                    val stackButtons = maxWidth < 310.dp || fontScale >= 1.3f
                                    if (stackButtons) {
                                        Column(
                                            modifier = Modifier.fillMaxWidth(),
                                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                        ) {
                                            PenguinDSPrimaryButton(
                                                text = stringResource(id = R.string.mp_p2p_create_room),
                                                enabled = !p2pBusy && p2pBackendReady,
                                                onClick = ::startHostRoom,
                                                modifier = Modifier
                                                    .fillMaxWidth()
                                                    .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                            )
                                            PenguinDSSecondaryButton(
                                                text = if (p2pIsScanning) {
                                                    stringResource(id = R.string.mp_scanning)
                                                } else {
                                                    stringResource(id = R.string.mp_p2p_scan_rooms)
                                                },
                                                outlined = true,
                                                enabled = !p2pIsScanning && !p2pBusy && p2pBackendReady,
                                                onClick = {
                                                    statusMessage = ""
                                                    p2pIsScanning = true
                                                },
                                                modifier = Modifier
                                                    .fillMaxWidth()
                                                    .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                            )
                                        }
                                    } else {
                                        Row(
                                            modifier = Modifier.fillMaxWidth(),
                                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                            verticalAlignment = Alignment.CenterVertically,
                                        ) {
                                            PenguinDSPrimaryButton(
                                                text = stringResource(id = R.string.mp_p2p_create_room),
                                                enabled = !p2pBusy && p2pBackendReady,
                                                onClick = ::startHostRoom,
                                                modifier = Modifier
                                                    .weight(1f)
                                                    .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                            )
                                            PenguinDSSecondaryButton(
                                                text = if (p2pIsScanning) {
                                                    stringResource(id = R.string.mp_scanning)
                                                } else {
                                                    stringResource(id = R.string.mp_p2p_scan_rooms)
                                                },
                                                outlined = true,
                                                enabled = !p2pIsScanning && !p2pBusy && p2pBackendReady,
                                                onClick = {
                                                    statusMessage = ""
                                                    p2pIsScanning = true
                                                },
                                                modifier = Modifier
                                                    .weight(1f)
                                                    .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                            )
                                        }
                                    }
                                }
                                PenguinDSSecondaryButton(
                                    text = stringResource(id = R.string.mp_p2p_join_by_ip),
                                    outlined = true,
                                    enabled = !p2pBusy && p2pBackendReady,
                                    onClick = {
                                        statusMessage = ""
                                        showManualIpDialog = true
                                    },
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                )
                            }
                        } else {
                            BoxWithConstraints(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(PenguinDSDimens.RowHorizontalPadding),
                            ) {
                                val stackButtons = maxWidth < 310.dp || fontScale >= 1.3f
                                if (stackButtons) {
                                    Column(
                                        modifier = Modifier.fillMaxWidth(),
                                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                    ) {
                                        PenguinDSPrimaryButton(
                                            text = stringResource(id = R.string.mp_p2p_launch_game),
                                            enabled = !p2pBusy,
                                            onClick = { showP2PRomPicker = true },
                                            modifier = Modifier
                                                .fillMaxWidth()
                                                .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                        )
                                        PenguinDSDestructiveButton(
                                            text = stringResource(
                                                id = if (p2pSnap.isHost) R.string.mp_p2p_close_room else R.string.mp_p2p_leave_room,
                                            ),
                                            enabled = !p2pBusy,
                                            onClick = ::stopActiveRoom,
                                            modifier = Modifier
                                                .fillMaxWidth()
                                                .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                        )
                                    }
                                } else {
                                    Row(
                                        modifier = Modifier.fillMaxWidth(),
                                        horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                        verticalAlignment = Alignment.CenterVertically,
                                    ) {
                                        PenguinDSPrimaryButton(
                                            text = stringResource(id = R.string.mp_p2p_launch_game),
                                            enabled = !p2pBusy,
                                            onClick = { showP2PRomPicker = true },
                                            modifier = Modifier
                                                .weight(1f)
                                                .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                        )
                                        PenguinDSDestructiveButton(
                                            text = stringResource(
                                                id = if (p2pSnap.isHost) R.string.mp_p2p_close_room else R.string.mp_p2p_leave_room,
                                            ),
                                            enabled = !p2pBusy,
                                            onClick = ::stopActiveRoom,
                                            modifier = Modifier
                                                .weight(1f)
                                                .heightIn(min = PenguinDSDimens.MinTouchTarget),
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 3. Discovered LAN rooms (with auto Join button + ping)
        if (!p2pSnap.isRoomActive && (p2pSnap.rooms.isNotEmpty() || p2pHasScanned)) {
            item(key = "mp_local_rooms") {
                PenguinDSMaxWidthContainer {
                    Column {
                        SettingsSectionHeader(title = stringResource(id = R.string.mp_discovered_rooms))
                        PenguinDSCard {
                            if (p2pSnap.rooms.isEmpty()) {
                                Text(
                                    text = stringResource(id = R.string.mp_p2p_no_rooms),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.padding(PenguinDSDimens.RowHorizontalPadding),
                                )
                            } else {
                                p2pSnap.rooms.forEachIndexed { idx, room ->
                                    Row(
                                        modifier = Modifier
                                            .fillMaxWidth()
                                            .padding(
                                                horizontal = PenguinDSDimens.RowHorizontalPadding,
                                                vertical = PenguinDSSpacing.sm,
                                            ),
                                        verticalAlignment = Alignment.CenterVertically,
                                    ) {
                                        Column(
                                            modifier = Modifier.weight(1f),
                                            verticalArrangement = Arrangement.spacedBy(2.dp),
                                        ) {
                                            Text(
                                                text = room.name.ifBlank { room.address },
                                                style = MaterialTheme.typography.titleSmall,
                                                color = MaterialTheme.colorScheme.onSurface,
                                                maxLines = 1,
                                                overflow = TextOverflow.Ellipsis,
                                            )
                                            Text(
                                                text = stringResource(
                                                    id = R.string.mp_p2p_room_detail,
                                                    room.address,
                                                    room.players,
                                                    room.maxPlayers,
                                                ),
                                                style = MaterialTheme.typography.bodySmall,
                                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                                            )
                                        }
                                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                                        PenguinDSSecondaryButton(
                                            text = stringResource(id = R.string.mp_action_join),
                                            outlined = true,
                                            enabled = !p2pBusy,
                                            onClick = { joinRoomByAddress(room.address) },
                                        )
                                    }
                                    if (idx < p2pSnap.rooms.lastIndex) {
                                        HorizontalDivider(
                                            modifier = Modifier.padding(horizontal = PenguinDSDimens.RowHorizontalPadding),
                                            thickness = 0.5.dp,
                                            color = MaterialTheme.colorScheme.outlineVariant,
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // 4. Connected players
        if (p2pSnap.isRoomActive) {
            item(key = "mp_local_players") {
                PenguinDSMaxWidthContainer {
                    ConnectedPlayersSection(
                        players = activeP2PPlayers,
                        isHost = p2pSnap.isHost,
                        onKick = { id ->
                            scope.launch(Dispatchers.IO) {
                                bridge?.p2pKick(id)
                            }
                        },
                    )
                }
            }
        }

        // 5. DS Download Play card
        item(key = "mp_local_dlp") {
            PenguinDSMaxWidthContainer {
                Column {
                    SettingsSectionHeader(title = stringResource(id = R.string.mp_host_picker_mode_dlp))
                    PenguinDSCard {
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSDimens.RowHorizontalPadding),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                        ) {
                            Row(
                                modifier = Modifier.fillMaxWidth(),
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.SpaceBetween,
                            ) {
                                Text(
                                    text = stringResource(id = R.string.mp_local_dlp_compact),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    modifier = Modifier.weight(1f),
                                )
                                Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                                PenguinDSBadge(
                                    text = stringResource(
                                        id = if (hasBootableFirmware) {
                                            R.string.badge_active
                                        } else {
                                            R.string.mp_dlp_bios_missing_badge
                                        },
                                    ),
                                    tone = if (hasBootableFirmware) {
                                        PenguinDSBadgeTone.SUCCESS
                                    } else {
                                        PenguinDSBadgeTone.WARNING
                                    },
                                )
                            }
                            PenguinDSSecondaryButton(
                                text = stringResource(id = R.string.mp_action_open_firmware),
                                outlined = true,
                                onClick = ::openDownloadPlayMenu,
                                modifier = Modifier.fillMaxWidth(),
                            )
                        }
                    }
                }
            }
        }

        if (statusMessage.isNotBlank()) {
            item(key = "mp_error") {
                PenguinDSMaxWidthContainer {
                    PenguinDSCard {
                        Text(
                            text = statusMessage,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.error,
                            modifier = Modifier.padding(PenguinDSDimens.RowHorizontalPadding),
                        )
                    }
                }
            }
        }

        item(key = "mp_bottom_spacer") { Spacer(modifier = Modifier.height(PenguinDSSpacing.xs)) }
    }

    if (showP2PRomPicker) {
        MpP2PRomPickerDialog(
            romListViewModel = romListViewModel,
            connectedPlayers = activeP2PPlayers.size.coerceAtLeast(1),
            roomMaxPlayers = p2pMaxPlayers.coerceIn(2, 16),
            hasBootableFirmware = hasBootableFirmware,
            onDismiss = { showP2PRomPicker = false },
            onSelectRom = { entry ->
                showP2PRomPicker = false
                viewModel?.setMpLastRom(entry.uriString, entry.fileName)
                onLaunchP2PGame(entry.uriString, entry.fileName)
            },
        )
    }

    if (showManualIpDialog) {
        val trimmedIp = manualHostIp.trim()
        val ipLooksValid = trimmedIp.isNotEmpty() && !trimmedIp.any { it.isWhitespace() } && trimmedIp.length <= 253
        PenguinDSModalDialog(onDismissRequest = { showManualIpDialog = false }) {
            Column(
                modifier = Modifier.fillMaxWidth(),
                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                Text(
                    text = stringResource(id = R.string.mp_p2p_join_by_ip),
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface,
                )
                OutlinedTextField(
                    value = manualHostIp,
                    onValueChange = { manualHostIp = it },
                    singleLine = true,
                    label = { Text(text = stringResource(id = R.string.mp_p2p_host_ip_label)) },
                    placeholder = { Text(text = stringResource(id = R.string.mp_p2p_host_ip_hint)) },
                    modifier = Modifier.fillMaxWidth(),
                )
                PenguinDSDialogButtonRow(
                    cancelLabel = stringResource(id = R.string.action_cancel),
                    confirmLabel = stringResource(id = R.string.mp_action_join),
                    confirmEnabled = ipLooksValid && !p2pBusy && p2pBackendReady,
                    onCancel = { showManualIpDialog = false },
                    onConfirm = {
                        showManualIpDialog = false
                        joinRoomByAddress(trimmedIp)
                    },
                )
            }
        }
    }

    if (showBiosRequiredDialog) {
        AlertDialog(
            onDismissRequest = { showBiosRequiredDialog = false },
            title = { Text(text = stringResource(id = R.string.mp_dlp_bios_required_title)) },
            text = { Text(text = stringResource(id = R.string.mp_dlp_bios_required_msg)) },
            confirmButton = {
                TextButton(
                    onClick = { showBiosRequiredDialog = false },
                    colors = ButtonDefaults.textButtonColors(contentColor = PenguinDSTheme.colors.accent),
                ) {
                    Text(text = stringResource(id = R.string.mp_action_understood))
                }
            },
        )
    }
}

@Composable
private fun ConnectedPlayersSection(
    players: List<P2PPlayerSnapshot>,
    isHost: Boolean,
    onKick: (Int) -> Unit,
) {
    Column {
        SettingsSectionHeader(title = stringResource(id = R.string.mp_section_host_players))
        PenguinDSCard {
            if (players.isEmpty()) {
                Text(
                    text = stringResource(id = R.string.mp_slot_waiting),
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(PenguinDSDimens.RowHorizontalPadding),
                )
            } else {
                players.forEachIndexed { idx, player ->
                    val statusLabel = when {
                        player.status == 2 -> stringResource(id = R.string.mp_p2p_status_host)
                        player.status == 3 -> stringResource(id = R.string.mp_p2p_status_connecting)
                        player.pingMs > 0 -> stringResource(id = R.string.mp_p2p_ping, player.pingMs)
                        else -> stringResource(id = R.string.mp_p2p_status_connected)
                    }
                    val tone = when (player.status) {
                        2 -> PenguinDSBadgeTone.BRAND
                        3 -> PenguinDSBadgeTone.WARNING
                        else -> PenguinDSBadgeTone.SUCCESS
                    }
                    val displayName = player.name.ifBlank { "Player ${player.id}" }
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(horizontal = PenguinDSDimens.RowHorizontalPadding, vertical = PenguinDSSpacing.sm),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Box(
                            modifier = Modifier
                                .size(34.dp)
                                .clip(CircleShape)
                                .background(PenguinDSTheme.colors.tonalContainer),
                            contentAlignment = Alignment.Center,
                        ) {
                            Text(
                                text = displayName.first().uppercase(),
                                style = MaterialTheme.typography.labelLarge.copy(fontWeight = FontWeight.Bold),
                                color = PenguinDSTheme.colors.accent,
                            )
                        }
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        Column(modifier = Modifier.weight(1f)) {
                            Text(
                                text = displayName,
                                style = MaterialTheme.typography.titleSmall,
                                color = MaterialTheme.colorScheme.onSurface,
                                maxLines = 1,
                                overflow = TextOverflow.Ellipsis,
                            )
                        }
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.xs))
                        Box(modifier = Modifier.widthIn(max = 120.dp)) {
                            PenguinDSBadge(text = statusLabel, tone = tone)
                        }
                        if (isHost && !player.isLocal && player.status != 2) {
                            TextButton(onClick = { onKick(player.id) }) {
                                Text(
                                    text = stringResource(id = R.string.mp_p2p_kick),
                                    style = MaterialTheme.typography.labelMedium,
                                    color = MaterialTheme.colorScheme.error,
                                )
                            }
                        }
                    }
                    if (idx < players.lastIndex) {
                        HorizontalDivider(
                            modifier = Modifier.padding(horizontal = PenguinDSDimens.RowHorizontalPadding),
                            thickness = 0.5.dp,
                            color = MaterialTheme.colorScheme.outlineVariant,
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun InfoPill(label: String) {
    Surface(
        shape = RoundedCornerShape(8.dp),
        color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.72f),
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.labelSmall.copy(fontFamily = FontFamily.Monospace),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun MpP2PRomPickerDialog(
    romListViewModel: RomListViewModel?,
    connectedPlayers: Int,
    roomMaxPlayers: Int,
    hasBootableFirmware: Boolean,
    onDismiss: () -> Unit,
    onSelectRom: (entry: RomEntry) -> Unit,
) {
    val uiState = if (romListViewModel != null) {
        romListViewModel.uiState.collectAsStateWithLifecycle().value
    } else {
        RomListUiState.NoDirectory
    }
    val retryEpoch = if (romListViewModel != null) {
        romListViewModel.coverRetryEpoch.collectAsStateWithLifecycle().value
    } else {
        0
    }
    val roms = remember(uiState) {
        when (uiState) {
            is RomListUiState.Content -> uiState.roms.map { it.entry }
            is RomListUiState.Error -> uiState.cachedContent?.roms?.map { it.entry }.orEmpty()
            else -> emptyList()
        }
    }
    var selectedDownloadPlay by rememberSaveable { mutableStateOf(false) }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Text(
            text = stringResource(id = R.string.mp_p2p_launch_game),
            style = MaterialTheme.typography.titleLarge,
            color = MaterialTheme.colorScheme.onSurface,
        )
        Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
        Text(
            text = stringResource(id = R.string.mp_p2p_picker_mode_hint),
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
        ) {
            FilterChip(
                selected = !selectedDownloadPlay,
                onClick = { selectedDownloadPlay = false },
                label = {
                    Text(
                        text = stringResource(id = R.string.mp_mode_multicard),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                modifier = Modifier.weight(1f),
            )
            FilterChip(
                selected = selectedDownloadPlay,
                onClick = { selectedDownloadPlay = true },
                label = {
                    Text(
                        text = stringResource(id = R.string.mp_host_picker_mode_dlp),
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                },
                modifier = Modifier.weight(1f),
            )
        }
        if (selectedDownloadPlay && !hasBootableFirmware) {
            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
            Text(
                text = stringResource(id = R.string.mp_p2p_picker_dlp_bios_note),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.tertiary,
            )
        }
        Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))
        when {
            uiState is RomListUiState.NoDirectory -> {
                Text(
                    text = stringResource(id = R.string.mp_host_picker_no_dir),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(vertical = PenguinDSSpacing.md),
                )
            }
            uiState is RomListUiState.Loading || uiState is RomListUiState.ScanningNoResults -> {
                Text(
                    text = stringResource(id = R.string.mp_host_picker_loading),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(vertical = PenguinDSSpacing.md),
                )
            }
            roms.isEmpty() -> {
                Text(
                    text = stringResource(id = R.string.mp_host_picker_empty),
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(vertical = PenguinDSSpacing.md),
                )
            }
            else -> {
                LazyColumn(
                    modifier = Modifier
                        .fillMaxWidth()
                        .weight(1f, fill = false),
                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                ) {
                    itemsIndexed(
                        items = roms,
                        key = { _, entry -> entry.uriString },
                    ) { idx, entry ->
                        val support = remember(entry.gameCode) {
                            DsMultiplayerCatalog.lookup(entry.gameCode)
                        }
                        val modeSupported = support.supportsMode(selectedDownloadPlay)
                        val maxPlayersForMode = support.maxPlayersForMode(selectedDownloadPlay)
                        val exceedsConnected = support.isKnown && modeSupported && connectedPlayers > maxPlayersForMode
                        val canLaunch = modeSupported && !exceedsConnected
                        val roomOverLimit = support.isKnown && modeSupported && !exceedsConnected && roomMaxPlayers > maxPlayersForMode

                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .alpha(if (canLaunch) 1f else 0.55f)
                                .clickable(enabled = canLaunch) { onSelectRom(entry) }
                                .padding(vertical = PenguinDSSpacing.sm),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            RomIcon(
                                iconCacheKey = entry.iconCacheKey,
                                contentDescription = entry.title,
                                getMemoryIcon = { key -> romListViewModel?.getCachedIcon(key) },
                                loadIcon = { key -> romListViewModel?.loadRomIcon(key) },
                                rom = entry,
                                getMemoryCover = { r -> romListViewModel?.getCachedCover(r) },
                                loadCover = { r -> romListViewModel?.loadRomCover(r) },
                                retryEpoch = retryEpoch,
                                size = 52.dp,
                            )
                            Spacer(modifier = Modifier.width(PenguinDSSpacing.md))
                            Column(
                                modifier = Modifier.weight(1f),
                                verticalArrangement = Arrangement.spacedBy(4.dp),
                            ) {
                                Text(
                                    text = entry.title,
                                    style = MaterialTheme.typography.titleSmall,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    maxLines = 2,
                                    overflow = TextOverflow.Ellipsis,
                                )
                                FlowRow(
                                    horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                    verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                ) {
                                    PenguinDSBadge(
                                        text = multiCardCapacityLabel(support),
                                        tone = when {
                                            !support.isKnown -> PenguinDSBadgeTone.WARNING
                                            !support.supportsMultiCard -> PenguinDSBadgeTone.ERROR
                                            !selectedDownloadPlay -> PenguinDSBadgeTone.SUCCESS
                                            else -> PenguinDSBadgeTone.NEUTRAL
                                        },
                                    )
                                    PenguinDSBadge(
                                        text = downloadPlayCapacityLabel(support),
                                        tone = when {
                                            !support.isKnown -> PenguinDSBadgeTone.WARNING
                                            !support.supportsDownloadPlay -> PenguinDSBadgeTone.ERROR
                                            selectedDownloadPlay -> PenguinDSBadgeTone.SUCCESS
                                            else -> PenguinDSBadgeTone.NEUTRAL
                                        },
                                    )
                                }
                                when {
                                    support.isSinglePlayerOnly -> Text(
                                        text = stringResource(id = R.string.mp_p2p_blocked_solo),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.error,
                                    )
                                    selectedDownloadPlay && support.isKnown && !support.supportsDownloadPlay -> Text(
                                        text = stringResource(id = R.string.mp_p2p_blocked_no_dlp),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.error,
                                    )
                                    exceedsConnected -> Text(
                                        text = stringResource(
                                            id = R.string.mp_p2p_blocked_room_full,
                                            maxPlayersForMode,
                                            connectedPlayers,
                                        ),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.error,
                                    )
                                    roomOverLimit -> Text(
                                        text = stringResource(
                                            id = R.string.mp_p2p_warn_room_limit,
                                            maxPlayersForMode,
                                        ),
                                        style = MaterialTheme.typography.bodySmall,
                                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    )
                                }
                            }
                        }
                        if (idx < roms.lastIndex) {
                            HorizontalDivider(
                                thickness = 0.5.dp,
                                color = MaterialTheme.colorScheme.outlineVariant,
                            )
                        }
                    }
                }
            }
        }
        Spacer(modifier = Modifier.height(PenguinDSSpacing.sm))
        PenguinDSSecondaryButton(
            text = stringResource(id = R.string.action_cancel),
            outlined = true,
            onClick = onDismiss,
            modifier = Modifier.fillMaxWidth(),
        )
    }
}

@Composable
private fun multiCardCapacityLabel(support: DsMultiplayerSupport): String =
    when {
        !support.isKnown -> stringResource(id = R.string.mp_cap_multicard_unknown)
        support.multiCardMaxPlayers <= 1 -> stringResource(id = R.string.mp_cap_multicard_solo)
        else -> stringResource(id = R.string.mp_cap_multicard_players, support.multiCardMaxPlayers)
    }

@Composable
private fun downloadPlayCapacityLabel(support: DsMultiplayerSupport): String =
    when {
        !support.isKnown -> stringResource(id = R.string.mp_cap_dlp_unknown)
        support.downloadPlayMaxPlayers <= 0 -> stringResource(id = R.string.mp_cap_dlp_none)
        else -> stringResource(id = R.string.mp_cap_dlp_players, support.downloadPlayMaxPlayers)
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
