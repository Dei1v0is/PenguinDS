package com.penguinds.emu.ui.romlist

import android.text.format.Formatter
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items as gridItems
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.draw.clip
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.tooling.preview.PreviewScreenSizes
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.NdsBannerParser
import com.penguinds.emu.data.RomEntry
import com.penguinds.emu.data.RomSortOrder
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSEmptyState
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSResponsivePreviews
import com.penguinds.emu.ui.theme.PenguinDSScaffold
import com.penguinds.emu.ui.theme.PenguinDSSearchField
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.launch
import java.util.Locale

@Composable
fun RomListScreen(
    viewModel: RomListViewModel,
    onRomSelected: (RomEntry) -> Unit,
    onOpenSettings: () -> Unit,
    onOpenAbout: () -> Unit,
) {
    val state by viewModel.uiState.collectAsStateWithLifecycle()
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val snackbarHostState = remember { SnackbarHostState() }

    var searchExpanded by rememberSaveable { mutableStateOf(false) }

    val directoryPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
    ) { uri ->
        if (uri != null) {
            viewModel.onDirectorySelected(uri)
            scope.launch {
                snackbarHostState.showSnackbar(context.getString(R.string.rom_list_dir_updated))
            }
        }
    }

    RomListScreenContent(
        state = state,
        searchExpanded = searchExpanded,
        onSearchExpandedChange = { searchExpanded = it },
        onSearchQueryChange = viewModel::onSearchQueryChange,
        onSortOrderChange = viewModel::onSortOrderChange,
        onRefreshList = viewModel::refreshList,
        onPickDirectory = { directoryPicker.launch(null) },
        onRomSelected = onRomSelected,
        onOpenSettings = onOpenSettings,
        onOpenAbout = onOpenAbout,
        getCachedIcon = viewModel::getCachedIcon,
        loadRomIcon = viewModel::loadRomIcon,
        snackbarHostState = snackbarHostState,
    )
}

@Composable
fun RomListScreenContent(
    state: RomListUiState,
    searchExpanded: Boolean,
    onSearchExpandedChange: (Boolean) -> Unit,
    onSearchQueryChange: (String) -> Unit,
    onSortOrderChange: (RomSortOrder) -> Unit,
    onRefreshList: () -> Unit,
    onPickDirectory: () -> Unit,
    onRomSelected: (RomEntry) -> Unit,
    onOpenSettings: () -> Unit,
    onOpenAbout: () -> Unit,
    getCachedIcon: (String?) -> ImageBitmap?,
    loadRomIcon: suspend (String?) -> ImageBitmap?,
    snackbarHostState: SnackbarHostState = remember { SnackbarHostState() },
    initialOverflowMenuExpanded: Boolean = false,
    initialSortDialogVisible: Boolean = false,
) {
    var overflowMenuExpanded by remember { mutableStateOf(initialOverflowMenuExpanded) }
    var sortDialogVisible by rememberSaveable { mutableStateOf(initialSortDialogVisible) }
    var selectedRomProperties by remember { mutableStateOf<RomEntry?>(null) }

    val currentContent = when (val current = state) {
        is RomListUiState.Content -> current
        is RomListUiState.Error -> current.cachedContent?.copy(
            isScanning = false,
            errorMessage = current.message,
        )
        else -> null
    }
    val displayState = currentContent ?: state
    val searchQuery = currentContent?.searchQuery.orEmpty()
    val currentSortOrder = currentContent?.sortOrder ?: RomSortOrder.ALPHABETICAL_AZ

    if (searchExpanded) {
        BackHandler {
            onSearchQueryChange("")
            onSearchExpandedChange(false)
        }
    }

    PenguinDSScaffold(
        title = stringResource(id = R.string.app_name),
        snackbarHostState = snackbarHostState,
        navigationIcon = if (searchExpanded) {
            {
                IconButton(
                    onClick = {
                        onSearchQueryChange("")
                        onSearchExpandedChange(false)
                    },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                        contentDescription = stringResource(id = R.string.emulator_back),
                    )
                }
            }
        } else null,
        titleContent = if (searchExpanded) {
            {
                val focusRequester = remember { FocusRequester() }
                LaunchedEffect(Unit) {
                    focusRequester.requestFocus()
                }
                PenguinDSSearchField(
                    query = searchQuery,
                    onQueryChange = onSearchQueryChange,
                    placeholder = stringResource(id = R.string.rom_list_search_hint),
                    clearContentDescription = stringResource(id = R.string.rom_list_clear_search),
                    modifier = Modifier.focusRequester(focusRequester),
                )
            }
        } else {
            {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text(
                        text = stringResource(R.string.app_name),
                        modifier = Modifier.weight(1f),
                        style = MaterialTheme.typography.titleLarge,
                        color = PenguinDSTheme.colors.onBrand,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
        },
        actions = {
            if (!searchExpanded && currentContent != null) {
                IconButton(
                    onClick = { onSearchExpandedChange(true) },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.Search,
                        contentDescription = stringResource(id = R.string.rom_list_search),
                        modifier = Modifier.size(24.dp),
                    )
                }
            }
            if (currentContent != null) {
                IconButton(
                    onClick = { sortDialogVisible = true },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        painter = painterResource(id = R.drawable.ic_sort),
                        contentDescription = stringResource(id = R.string.rom_list_sort),
                        modifier = Modifier.size(24.dp),
                    )
                }
            }
            Box {
                IconButton(
                    onClick = { overflowMenuExpanded = true },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        imageVector = Icons.Rounded.MoreVert,
                        contentDescription = stringResource(id = R.string.rom_list_more_options),
                        modifier = Modifier.size(24.dp),
                    )
                }
                DropdownMenu(
                    expanded = overflowMenuExpanded,
                    onDismissRequest = { overflowMenuExpanded = false },
                ) {
                    if (currentContent != null) {
                        DropdownMenuItem(
                            text = { Text(stringResource(id = R.string.rom_list_refresh)) },
                            leadingIcon = {
                                Icon(
                                    painter = painterResource(id = R.drawable.ic_refresh),
                                    contentDescription = null,
                                    modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                                )
                            },
                            onClick = {
                                overflowMenuExpanded = false
                                onRefreshList()
                            },
                        )
                        DropdownMenuItem(
                            text = { Text(stringResource(id = R.string.rom_list_change_dir)) },
                            leadingIcon = {
                                Icon(
                                    painter = painterResource(id = R.drawable.ic_folder_open),
                                    contentDescription = null,
                                    modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                                )
                            },
                            onClick = {
                                overflowMenuExpanded = false
                                onPickDirectory()
                            },
                        )
                    }
                    DropdownMenuItem(
                        text = { Text(stringResource(id = R.string.settings_button)) },
                        leadingIcon = {
                            Icon(
                                painter = painterResource(id = R.drawable.ic_settings),
                                contentDescription = null,
                                modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                            )
                        },
                        onClick = {
                            overflowMenuExpanded = false
                            onOpenSettings()
                        },
                    )
                    DropdownMenuItem(
                        text = { Text(stringResource(id = R.string.about_button)) },
                        leadingIcon = {
                            Icon(
                                painter = painterResource(id = R.drawable.ic_info),
                                contentDescription = null,
                                modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                            )
                        },
                        onClick = {
                            overflowMenuExpanded = false
                            onOpenAbout()
                        },
                    )
                }
            }
        },
    ) { innerPadding ->
        val layoutDirection = LocalLayoutDirection.current
        Box(modifier = Modifier.fillMaxSize()) {
            when (val ui = displayState) {
                RomListUiState.Loading -> {
                    Column(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding),
                        horizontalAlignment = Alignment.CenterHorizontally,
                        verticalArrangement = Arrangement.Center,
                    ) {
                        CircularProgressIndicator()
                        Text(
                            text = stringResource(id = R.string.rom_list_loading),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            modifier = Modifier.padding(top = PenguinDSSpacing.md),
                        )
                    }
                }

                RomListUiState.NoDirectory -> {
                    NoSearchDirectoriesContent(
                        onSelectDirectoryClick = onPickDirectory,
                        modifier = Modifier
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding),
                    )
                }

                is RomListUiState.ScanningNoResults -> {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .padding(horizontal = PenguinDSSpacing.lg),
                        contentAlignment = Alignment.Center,
                    ) {
                        ScanningProgressBanner(foundCount = ui.foundCount)
                    }
                }

                RomListUiState.Empty -> {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding),
                        contentAlignment = Alignment.Center,
                    ) {
                        PenguinDSEmptyState(
                            title = stringResource(id = R.string.rom_list_no_roms_title),
                            message = stringResource(id = R.string.rom_list_empty_folder),
                            iconPainter = painterResource(id = R.drawable.ic_penguin_empty_state),
                            tintIconPainter = false,
                            iconContainerSize = 80.dp,
                            iconSize = 60.dp,
                            actionLabel = stringResource(id = R.string.rom_list_set_directory),
                            onAction = onPickDirectory,
                        )
                    }
                }

                is RomListUiState.Error -> {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(innerPadding)
                            .consumeWindowInsets(innerPadding),
                        contentAlignment = Alignment.Center,
                    ) {
                        PenguinDSEmptyState(
                            title = stringResource(id = R.string.rom_list_directory_error_title),
                            message = stringResource(id = R.string.rom_list_directory_error),
                            iconPainter = painterResource(id = R.drawable.ic_warning),
                            isError = true,
                            actionLabel = stringResource(id = R.string.rom_list_set_directory),
                            onAction = onPickDirectory,
                        )
                    }
                }

                is RomListUiState.Content -> {
                    Column(
                        modifier = Modifier
                            .fillMaxSize()
                            .padding(top = innerPadding.calculateTopPadding())
                            .consumeWindowInsets(innerPadding)
                            .imePadding(),
                    ) {
                        if (ui.errorMessage != null && ui.totalRomCount > 0) {
                            Row(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(horizontal = PenguinDSSpacing.lg),
                                verticalAlignment = Alignment.CenterVertically,
                            ) {
                                Text(
                                    text = stringResource(id = R.string.rom_list_directory_error),
                                    style = MaterialTheme.typography.bodySmall,
                                    color = MaterialTheme.colorScheme.error,
                                    modifier = Modifier.weight(1f),
                                )
                                TextButton(
                                    onClick = onPickDirectory,
                                    colors = ButtonDefaults.textButtonColors(
                                        contentColor = PenguinDSTheme.colors.accent,
                                    ),
                                ) {
                                    Text(stringResource(id = R.string.rom_list_set_directory))
                                }
                            }
                        }

                        if (ui.isScanning) {
                            ScanningProgressBanner(
                                foundCount = ui.scanFoundCount,
                                modifier = Modifier.padding(
                                    start = innerPadding.calculateStartPadding(layoutDirection),
                                    end = innerPadding.calculateEndPadding(layoutDirection),
                                ),
                            )
                        }

                        val bodyInsetsModifier = Modifier
                            .weight(1f)
                            .fillMaxWidth()
                            .padding(
                                start = innerPadding.calculateStartPadding(layoutDirection),
                                end = innerPadding.calculateEndPadding(layoutDirection),
                                bottom = innerPadding.calculateBottomPadding(),
                            )

                        when {
                            ui.errorMessage != null && ui.totalRomCount == 0 && !ui.isScanning -> {
                                Box(
                                    modifier = bodyInsetsModifier,
                                    contentAlignment = Alignment.Center,
                                ) {
                                    PenguinDSEmptyState(
                                        title = stringResource(id = R.string.rom_list_directory_error_title),
                                        message = stringResource(id = R.string.rom_list_directory_error),
                                        iconPainter = painterResource(id = R.drawable.ic_warning),
                                        isError = true,
                                        actionLabel = stringResource(id = R.string.rom_list_set_directory),
                                        onAction = onPickDirectory,
                                    )
                                }
                            }

                            ui.totalRomCount == 0 && !ui.isScanning -> {
                                Box(
                                    modifier = bodyInsetsModifier,
                                    contentAlignment = Alignment.Center,
                                ) {
                                    PenguinDSEmptyState(
                                        title = stringResource(id = R.string.rom_list_empty_folder),
                                        message = stringResource(id = R.string.rom_list_no_directory_hint),
                                        iconPainter = painterResource(id = R.drawable.ic_folder_open),
                                        actionLabel = stringResource(id = R.string.rom_list_set_directory),
                                        onAction = onPickDirectory,
                                    )
                                }
                            }

                            ui.roms.isEmpty() && ui.searchQuery.isNotBlank() -> {
                                Box(
                                    modifier = bodyInsetsModifier,
                                    contentAlignment = Alignment.Center,
                                ) {
                                    PenguinDSEmptyState(
                                        title = stringResource(
                                            id = R.string.rom_list_no_search_results,
                                            ui.searchQuery.trim(),
                                        ),
                                        message = stringResource(id = R.string.rom_list_no_search_results_hint),
                                        iconVector = Icons.Rounded.Search,
                                    )
                                }
                            }

                            else -> {
                                BoxWithConstraints(
                                    modifier = Modifier
                                        .weight(1f)
                                        .fillMaxWidth(),
                                ) {
                                    val horizontalInsets = innerPadding.calculateStartPadding(layoutDirection) +
                                        innerPadding.calculateEndPadding(layoutDirection)
                                    val availableWidth = maxWidth - horizontalInsets
                                    val useGrid = availableWidth >= PenguinDSDimens.ExpandedMinWidth
                                    val listPadding = PaddingValues(
                                        start = innerPadding.calculateStartPadding(layoutDirection) + PenguinDSSpacing.lg,
                                        top = PenguinDSSpacing.md,
                                        end = innerPadding.calculateEndPadding(layoutDirection) + PenguinDSSpacing.lg,
                                        bottom = innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg,
                                    )

                                    if (useGrid) {
                                        Box(
                                            modifier = Modifier.fillMaxSize(),
                                            contentAlignment = Alignment.TopCenter,
                                        ) {
                                            LazyVerticalGrid(
                                                columns = GridCells.Adaptive(minSize = PenguinDSDimens.RomGridMinCellWidth),
                                                modifier = Modifier
                                                    .fillMaxHeight()
                                                    .fillMaxWidth()
                                                    .widthIn(max = PenguinDSDimens.MaxGridWidth),
                                                contentPadding = listPadding,
                                                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                                                verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                                            ) {
                                                gridItems(
                                                    items = ui.roms,
                                                    key = { it.entry.uriString },
                                                ) { item ->
                                                    RomListItem(
                                                        item = item,
                                                        getMemoryIcon = getCachedIcon,
                                                        loadIcon = loadRomIcon,
                                                        onClick = { onRomSelected(item.entry) },
                                                        onShowProperties = { selectedRomProperties = item.entry },
                                                        modifier = Modifier.heightIn(min = 76.dp),
                                                    )
                                                }
                                            }
                                        }
                                    } else {
                                        LazyColumn(
                                            modifier = Modifier.fillMaxSize(),
                                            contentPadding = listPadding,
                                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                                        ) {
                                            items(
                                                items = ui.roms,
                                                key = { it.entry.uriString },
                                            ) { item ->
                                                PenguinDSMaxWidthContainer {
                                                    RomListItem(
                                                        item = item,
                                                        getMemoryIcon = getCachedIcon,
                                                        loadIcon = loadRomIcon,
                                                        onClick = { onRomSelected(item.entry) },
                                                        onShowProperties = { selectedRomProperties = item.entry },
                                                    )
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (sortDialogVisible) {
        SortSelectionDialog(
            currentOrder = currentSortOrder,
            onDismiss = { sortDialogVisible = false },
            onSelectOrder = { order ->
                onSortOrderChange(order)
                sortDialogVisible = false
            },
        )
    }
    selectedRomProperties?.let { rom ->
        RomPropertiesDialog(
            rom = rom,
            getMemoryIcon = getCachedIcon,
            loadIcon = loadRomIcon,
            onDismiss = { selectedRomProperties = null },
        )
    }
}

@Composable
private fun ScanningProgressBanner(
    foundCount: Int,
    modifier: Modifier = Modifier,
) {
    Column(
        modifier = modifier
            .fillMaxWidth()
            .semantics { liveRegion = LiveRegionMode.Polite },
    ) {
        LinearProgressIndicator(
            modifier = Modifier.fillMaxWidth(),
            color = MaterialTheme.colorScheme.secondary,
            trackColor = MaterialTheme.colorScheme.surfaceVariant,
        )
        Text(
            text = if (foundCount > 0) {
                stringResource(id = R.string.rom_list_scanning_count, foundCount)
            } else {
                stringResource(id = R.string.rom_list_scanning)
            },
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.padding(horizontal = PenguinDSSpacing.lg, vertical = PenguinDSSpacing.xs),
        )
    }
}

@Composable
private fun RomListItem(
    item: RomListItemUi,
    getMemoryIcon: (String?) -> ImageBitmap?,
    loadIcon: suspend (String?) -> ImageBitmap?,
    onClick: () -> Unit,
    onShowProperties: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val rom = item.entry
    var menuExpanded by remember(rom.uriString) { mutableStateOf(false) }
    val context = LocalContext.current
    val sizeText = remember(rom.sizeBytes, context) {
        if (rom.sizeBytes > 0L) Formatter.formatShortFileSize(context, rom.sizeBytes) else ""
    }
    val cleanFileName = remember(rom.fileName) { NdsBannerParser.cleanFileName(rom.fileName) }
    val title = rom.title.takeIf { it.isNotBlank() && it != rom.fileName.substringBeforeLast('.') }
        ?: cleanFileName
    val secondaryLine = buildString {
        if (sizeText.isNotBlank()) append(sizeText)
        val detail = rom.subtitle.ifBlank { cleanFileName }
        if (detail.isNotBlank()) {
            if (isNotEmpty()) append(" · ")
            append(detail)
        }
    }.ifBlank { cleanFileName }
    PenguinDSCard(
        onClick = onClick,
        modifier = modifier,
    ) {
        PenguinDSListRow(
            title = title,
            subtitle = secondaryLine,
            leadingContentSize = 48.dp,
            iconSpacing = 8.dp,
            rowVerticalPadding = 6.dp,
            leadingContent = {
                RomIcon(
                    iconCacheKey = rom.iconCacheKey,
                    contentDescription = null,
                    getMemoryIcon = getMemoryIcon,
                    loadIcon = loadIcon,
                    size = 48.dp,
                )
            },
            titleMaxLines = 2,
            subtitleMaxLines = 1,
            rowMinHeight = 64.dp,
            showDivider = false,
            trailing = {
                Box {
                    IconButton(
                        onClick = { menuExpanded = true },
                        modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                    ) {
                        Icon(
                            imageVector = Icons.Rounded.MoreVert,
                            contentDescription = stringResource(R.string.rom_list_item_options),
                            modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                        )
                    }
                    DropdownMenu(
                        expanded = menuExpanded,
                        onDismissRequest = { menuExpanded = false },
                    ) {
                        DropdownMenuItem(
                            text = { Text(stringResource(R.string.rom_list_properties)) },
                            leadingIcon = {
                                Icon(
                                    painter = painterResource(R.drawable.ic_info),
                                    contentDescription = null,
                                    modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                                )
                            },
                            onClick = {
                                menuExpanded = false
                                onShowProperties()
                            },
                        )
                    }
                }
            },
        )
    }
}

@Composable
private fun RomPropertiesDialog(
    rom: RomEntry,
    getMemoryIcon: (String?) -> ImageBitmap?,
    loadIcon: suspend (String?) -> ImageBitmap?,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val title = rom.title.takeIf { it.isNotBlank() && it != rom.fileName.substringBeforeLast('.') }
        ?: NdsBannerParser.cleanFileName(rom.fileName)
    val size = remember(rom.sizeBytes, context) {
        if (rom.sizeBytes > 0L) Formatter.formatShortFileSize(context, rom.sizeBytes) else "—"
    }
    val region = regionResourceFor(rom.gameCode, rom.fileName)
        ?.let { stringResource(it) }
        ?: stringResource(R.string.rom_region_unknown)

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
        ) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                RomIcon(
                    iconCacheKey = rom.iconCacheKey,
                    contentDescription = null,
                    getMemoryIcon = getMemoryIcon,
                    loadIcon = loadIcon,
                    size = 48.dp,
                )
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleLarge,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f).padding(start = PenguinDSSpacing.md),
                )
            }
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs)) {
                RomPropertyRow(stringResource(R.string.rom_property_file), rom.fileName, maxLines = 2)
                RomPropertyRow(
                    stringResource(R.string.rom_property_game_code),
                    rom.gameCode.ifBlank { "—" },
                )
                RomPropertyRow(stringResource(R.string.rom_property_region), region)
                if (rom.languages.isNotEmpty()) {
                    RomPropertyRow(
                        stringResource(R.string.rom_property_languages),
                        rom.languages.joinToString(", "),
                    )
                }
                RomPropertyRow(stringResource(R.string.rom_property_size), size)
                if (rom.developer.isNotBlank()) {
                    RomPropertyRow(stringResource(R.string.rom_property_developer), rom.developer)
                }
            }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.End,
            ) {
                PenguinDSPrimaryButton(
                    text = stringResource(R.string.action_close),
                    onClick = onDismiss,
                )
            }
        }
    }
}

@Composable
private fun RomPropertyRow(
    label: String,
    value: String,
    maxLines: Int = 1,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(
            text = label,
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            modifier = Modifier.width(104.dp),
        )
        Text(
            text = value,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurface,
            textAlign = TextAlign.End,
            maxLines = maxLines,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
    }
}

private fun regionResourceFor(gameCode: String, fileName: String): Int? {
    val headerRegion: Int? = when (gameCode.getOrNull(3)?.uppercaseChar()) {
        'E' -> R.string.rom_region_usa
        'P' -> R.string.rom_region_europe
        'J' -> R.string.rom_region_japan
        'K' -> R.string.rom_region_korea
        'C' -> R.string.rom_region_china
        'U' -> R.string.rom_region_australia
        'D' -> R.string.rom_region_germany
        'F' -> R.string.rom_region_france
        'I' -> R.string.rom_region_italy
        'S' -> R.string.rom_region_spain
        'H' -> R.string.rom_region_netherlands
        else -> null
    }
    if (headerRegion != null) return headerRegion

    return Regex("\\(([^)]+)\\)").findAll(fileName).firstNotNullOfOrNull { match ->
        when (match.groupValues[1].trim().lowercase(Locale.ROOT)) {
            "usa", "u.s.a.", "us", "united states" -> R.string.rom_region_usa
            "europe", "eur", "eu" -> R.string.rom_region_europe
            "japan", "jpn" -> R.string.rom_region_japan
            "korea", "kor" -> R.string.rom_region_korea
            "china", "chn" -> R.string.rom_region_china
            "australia", "aus" -> R.string.rom_region_australia
            "germany", "deu" -> R.string.rom_region_germany
            "france", "fra" -> R.string.rom_region_france
            "italy", "ita" -> R.string.rom_region_italy
            "spain", "esp" -> R.string.rom_region_spain
            "netherlands", "nld" -> R.string.rom_region_netherlands
            else -> null
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun SortSelectionDialog(
    currentOrder: RomSortOrder,
    onDismiss: () -> Unit,
    onSelectOrder: (RomSortOrder) -> Unit,
) {
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm)) {
            Text(
                text = stringResource(id = R.string.rom_list_sort),
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
            ) {
                SortOptionRow(
                    label = stringResource(id = R.string.rom_list_sort_az),
                    selected = currentOrder == RomSortOrder.ALPHABETICAL_AZ,
                    onClick = { onSelectOrder(RomSortOrder.ALPHABETICAL_AZ) },
                )
                SortOptionRow(
                    label = stringResource(id = R.string.rom_list_sort_za),
                    selected = currentOrder == RomSortOrder.ALPHABETICAL_ZA,
                    onClick = { onSelectOrder(RomSortOrder.ALPHABETICAL_ZA) },
                )
            }
            FlowRow(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.End,
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(id = R.string.action_close),
                    onClick = onDismiss,
                    outlined = true,
                )
            }
        }
    }
}

@Composable
private fun SortOptionRow(
    label: String,
    selected: Boolean,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = PenguinDSDimens.MinTouchTarget)
            .selectable(
                selected = selected,
                role = Role.RadioButton,
                onClick = onClick,
            )
            .padding(vertical = PenguinDSSpacing.xs),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        RadioButton(selected = selected, onClick = null)
        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
        Text(
            text = label,
            style = MaterialTheme.typography.bodyLarge,
            color = MaterialTheme.colorScheme.onSurface,
            maxLines = 2,
            overflow = TextOverflow.Ellipsis,
            modifier = Modifier.weight(1f),
        )
    }
}

internal fun sampleRomListUiState(
    isScanning: Boolean = false,
    searchQuery: String = "",
    emptyResults: Boolean = false,
): RomListUiState.Content {
    val entries = if (emptyResults) {
        emptyList()
    } else {
        listOf(
            RomListItemUi(
                entry = RomEntry(
                    uriString = "content://roms/mario.nds",
                    fileName = "New Super Mario Bros.nds",
                    title = "New Super Mario Bros.",
                    subtitle = "Nintendo",
                    gameCode = "A2DE",
                    sizeBytes = 33_554_432L,
                    lastModified = 0L,
                    iconCacheKey = null,
                ),

            ),
            RomListItemUi(
                entry = RomEntry(
                    uriString = "content://roms/mario_kart.nds",
                    fileName = "Mario Kart DS (Europe) (En,Fr,De,Es,It).nds",
                    title = "Mario Kart DS (Edición Europea Multilenguaje)",
                    subtitle = "Nintendo",
                    gameCode = "AMCP",
                    sizeBytes = 67_108_864L,
                    lastModified = 0L,
                    iconCacheKey = null,
                ),

            ),
            RomListItemUi(
                entry = RomEntry(
                    uriString = "content://roms/zelda.nds",
                    fileName = "Zelda Phantom Hourglass.nds",
                    title = "The Legend of Zelda: Phantom Hourglass",
                    subtitle = "Nintendo",
                    gameCode = "AZEP",
                    sizeBytes = 67_108_864L,
                    lastModified = 0L,
                    iconCacheKey = null,
                ),

            ),
        )
    }
    return RomListUiState.Content(
        roms = entries,
        totalRomCount = 3,
        isScanning = isScanning,
        searchQuery = searchQuery,
        sortOrder = RomSortOrder.ALPHABETICAL_AZ,
        errorMessage = null,
    )
}

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun RomListScreenPreview() {
    PenguinDSTheme {
        RomListScreenContent(
            state = sampleRomListUiState(isScanning = true),
            searchExpanded = false,
            onSearchExpandedChange = {},
            onSearchQueryChange = {},
            onSortOrderChange = {},
            onRefreshList = {},
            onPickDirectory = {},
            onRomSelected = {},
            onOpenSettings = {},
            onOpenAbout = {},
            getCachedIcon = { null },
            loadRomIcon = { null },
        )
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun RomListEmptyPreview() {
    PenguinDSTheme {
        RomListScreenContent(
            state = RomListUiState.NoDirectory,
            searchExpanded = false,
            onSearchExpandedChange = {},
            onSearchQueryChange = {},
            onSortOrderChange = {},
            onRefreshList = {},
            onPickDirectory = {},
            onRomSelected = {},
            onOpenSettings = {},
            onOpenAbout = {},
            getCachedIcon = { null },
            loadRomIcon = { null },
        )
    }
}

@PenguinDSResponsivePreviews
@PreviewLightDark
@Composable
private fun RomListSearchEmptyPreview() {
    PenguinDSTheme {
        RomListScreenContent(
            state = sampleRomListUiState(searchQuery = "Metroid Prime", emptyResults = true),
            searchExpanded = true,
            onSearchExpandedChange = {},
            onSearchQueryChange = {},
            onSortOrderChange = {},
            onRefreshList = {},
            onPickDirectory = {},
            onRomSelected = {},
            onOpenSettings = {},
            onOpenAbout = {},
            getCachedIcon = { null },
            loadRomIcon = { null },
        )
    }
}
