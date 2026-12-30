package com.penguinds.emu.ui.romlist

import android.content.Intent
import android.text.format.Formatter
import androidx.core.net.toUri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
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
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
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
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.Search
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.FloatingActionButtonDefaults
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.sp
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.tooling.preview.PreviewScreenSizes
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.penguinds.emu.R
import com.penguinds.emu.data.NdsBannerParser
import com.penguinds.emu.data.RomEntry
import com.penguinds.emu.data.RomSortOrder
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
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
        getCachedCover = viewModel::getCachedCover,
        loadRomCover = viewModel::loadRomCover,
        coverRetryEpoch = viewModel.coverRetryEpoch.collectAsStateWithLifecycle().value,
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
    getCachedCover: (RomEntry) -> ImageBitmap? = { null },
    loadRomCover: suspend (RomEntry) -> ImageBitmap? = { null },
    coverRetryEpoch: Int = 0,
    snackbarHostState: SnackbarHostState = remember { SnackbarHostState() },
    initialOverflowMenuExpanded: Boolean = false,
    initialSortDialogVisible: Boolean = false,
) {
    var overflowMenuExpanded by remember { mutableStateOf(initialOverflowMenuExpanded) }
    var sortDialogVisible by rememberSaveable { mutableStateOf(initialSortDialogVisible) }
    var selectedRomProperties by remember { mutableStateOf<RomEntry?>(null) }
    var showKofiDialog by rememberSaveable { mutableStateOf(false) }
    val context = LocalContext.current
    val kofiUrl = stringResource(id = R.string.penguinds_kofi_url).trim()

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
                    PenguinDSBrandTitle(
                        appName = stringResource(R.string.app_name),
                        modifier = Modifier.weight(1f),
                    )
                }
            }
        },
        actions = {
            if (!searchExpanded && kofiUrl.isNotEmpty()) {
                IconButton(
                    onClick = { showKofiDialog = true },
                    modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
                ) {
                    Icon(
                        painter = painterResource(id = R.drawable.ic_kofi),
                        contentDescription = stringResource(id = R.string.about_support_section),
                        modifier = Modifier.size(22.dp),
                    )
                }
            }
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
                                    val fontScale = LocalDensity.current.fontScale
                                    val startInset = innerPadding.calculateStartPadding(layoutDirection)
                                    val endInset = innerPadding.calculateEndPadding(layoutDirection)
                                    val horizontalInsets = startInset + endInset
                                    val availableWidth = (maxWidth - horizontalInsets).coerceAtLeast(0.dp)
                                    val useGrid = availableWidth >= PenguinDSDimens.ExpandedMinWidth
                                    val contentInnerWidth = (availableWidth - PenguinDSSpacing.lg * 2)
                                        .coerceAtLeast(0.dp)
                                        .let {
                                            it.coerceAtMost(
                                                if (useGrid) PenguinDSDimens.MaxGridWidth else PenguinDSDimens.MaxContentWidth,
                                            )
                                        }
                                    val minEdgeGap = PenguinDSSpacing.sm
                                    val listItemSpacing = 6.dp
                                    val gridRowSpacing = PenguinDSSpacing.sm
                                    val gridColumns = if (useGrid) {
                                        (((contentInnerWidth + PenguinDSSpacing.md) /
                                            (PenguinDSDimens.RomGridMinCellWidth + PenguinDSSpacing.md)).toInt())
                                            .coerceAtLeast(2)
                                    } else {
                                        1
                                    }
                                    val estCardHeight = (if (useGrid) 84.dp else 68.dp) *
                                        if (fontScale > 1.15f) fontScale.coerceAtMost(1.4f) else 1f
                                    val isCompactHeight = maxHeight < 420.dp
                                    val sortBottomTouchInset = if (fontScale >= 1.2f) 0.dp else 4.dp
                                    val paginationBottomPad = if (isCompactHeight) 12.dp else 24.dp
                                    // Match visible height of SortToolbar (8dp top + 48dp touch slot) and PaginationBar (4dp/0dp top + 52dp bar + bottom pad)
                                    val estSortReserve = 56.dp
                                    val estPaginationReserve = sortBottomTouchInset + 52.dp + paginationBottomPad
                                    val rowSpacing = if (useGrid) gridRowSpacing else listItemSpacing
                                    val maxRowsCap = if (useGrid) 12 else 7
                                    val availNoPag = (maxHeight - estSortReserve - innerPadding.calculateBottomPadding())
                                        .coerceAtLeast(estCardHeight + minEdgeGap * 2)
                                    val rowsNoPag = (((availNoPag - minEdgeGap * 2 + rowSpacing) /
                                        (estCardHeight + rowSpacing)).toInt())
                                        .coerceIn(1, maxRowsCap)
                                    val needsPagination = ui.roms.size > rowsNoPag * gridColumns
                                    val rowsPerPage = if (needsPagination) {
                                        val estBodyHeight = (maxHeight - estSortReserve - estPaginationReserve - innerPadding.calculateBottomPadding())
                                            .coerceAtLeast(estCardHeight + minEdgeGap * 2)
                                        (((estBodyHeight - minEdgeGap * 2 + rowSpacing) /
                                            (estCardHeight + rowSpacing)).toInt())
                                            .coerceIn(1, maxRowsCap)
                                    } else {
                                        rowsNoPag
                                    }
                                    val romsPerPage = (rowsPerPage * gridColumns).coerceAtLeast(1)
                                    val totalPages = ((ui.roms.size + romsPerPage - 1) / romsPerPage).coerceAtLeast(1)
                                    var currentPage by rememberSaveable(ui.searchQuery, currentSortOrder, romsPerPage) {
                                        mutableIntStateOf(0)
                                    }
                                    val safePage = currentPage.coerceIn(0, totalPages - 1)
                                    val pageStart = safePage * romsPerPage
                                    val pageEnd = (pageStart + romsPerPage).coerceAtMost(ui.roms.size)
                                    val pageRoms = ui.roms.subList(pageStart, pageEnd)
                                    val hasPagination = totalPages > 1

                                    Column(modifier = Modifier.fillMaxSize()) {
                                        RomListSortToolbar(
                                            romCount = ui.roms.size,
                                            sortOrder = currentSortOrder,
                                            onSortClick = { sortDialogVisible = true },
                                            useGridWidth = useGrid,
                                            modifier = Modifier
                                                .fillMaxWidth()
                                                .padding(
                                                    start = startInset + PenguinDSSpacing.lg,
                                                    end = endInset + PenguinDSSpacing.lg,
                                                    top = if (isCompactHeight) PenguinDSSpacing.xs else PenguinDSSpacing.sm,
                                                    bottom = 0.dp,
                                                ),
                                        )
                                        BoxWithConstraints(
                                            modifier = Modifier
                                                .weight(1f)
                                                .fillMaxWidth(),
                                        ) {
                                            val pageRows = (pageRoms.size + gridColumns - 1) / gridColumns
                                            val fullGridRows = (romsPerPage + gridColumns - 1) / gridColumns
                                            val isFullPage = pageRows >= fullGridRows
                                            val fullContentHeight = estCardHeight * fullGridRows +
                                                rowSpacing * (fullGridRows - 1).coerceAtLeast(0)
                                            val balancedEdgeGap = ((maxHeight - fullContentHeight) / 2f)
                                                .coerceAtLeast(if (isCompactHeight) 2.dp else minEdgeGap)
                                            val listTopPadding = if (hasPagination) balancedEdgeGap else minEdgeGap
                                            val listBottomPadding = if (hasPagination) {
                                                balancedEdgeGap
                                            } else {
                                                innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg
                                            }
                                            val listPadding = PaddingValues(
                                                start = startInset + PenguinDSSpacing.lg,
                                                top = if (hasPagination && isFullPage) {
                                                    if (isCompactHeight) 2.dp else minEdgeGap
                                                } else {
                                                    listTopPadding
                                                },
                                                end = endInset + PenguinDSSpacing.lg,
                                                bottom = if (hasPagination && isFullPage) {
                                                    if (isCompactHeight) 2.dp else minEdgeGap
                                                } else {
                                                    listBottomPadding
                                                },
                                            )
                                            val verticalAlign = if (hasPagination && isFullPage) {
                                                Alignment.CenterVertically
                                            } else {
                                                Alignment.Top
                                            }
                                            if (useGrid) {
                                                Box(
                                                    modifier = Modifier.fillMaxSize(),
                                                    contentAlignment = Alignment.TopCenter,
                                                ) {
                                                    LazyVerticalGrid(
                                                        columns = GridCells.Fixed(gridColumns),
                                                        modifier = Modifier
                                                            .fillMaxHeight()
                                                            .fillMaxWidth()
                                                            .widthIn(max = PenguinDSDimens.MaxGridWidth),
                                                        contentPadding = listPadding,
                                                        horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                                                        verticalArrangement = Arrangement.spacedBy(
                                                            PenguinDSSpacing.sm,
                                                            verticalAlign,
                                                        ),
                                                    ) {
                                                        gridItems(
                                                            items = pageRoms,
                                                            key = { it.entry.uriString },
                                                        ) { item ->
                                                            RomListItem(
                                                                item = item,
                                                                getMemoryIcon = getCachedIcon,
                                                                loadIcon = loadRomIcon,
                                                                getMemoryCover = getCachedCover,
                                                                loadCover = loadRomCover,
                                                                coverRetryEpoch = coverRetryEpoch,
                                                                onClick = { onRomSelected(item.entry) },
                                                                onShowProperties = { selectedRomProperties = item.entry },
                                                                modifier = Modifier.heightIn(min = 84.dp),
                                                            )
                                                        }
                                                    }
                                                }
                                            } else {
                                                LazyColumn(
                                                    modifier = Modifier.fillMaxSize(),
                                                    contentPadding = listPadding,
                                                    horizontalAlignment = Alignment.CenterHorizontally,
                                                    verticalArrangement = Arrangement.spacedBy(
                                                        listItemSpacing,
                                                        verticalAlign,
                                                    ),
                                                ) {
                                                    items(
                                                        items = pageRoms,
                                                        key = { it.entry.uriString },
                                                    ) { item ->
                                                        PenguinDSMaxWidthContainer {
                                                            RomListItem(
                                                                item = item,
                                                                getMemoryIcon = getCachedIcon,
                                                                loadIcon = loadRomIcon,
                                                                getMemoryCover = getCachedCover,
                                                                loadCover = loadRomCover,
                                                                coverRetryEpoch = coverRetryEpoch,
                                                                onClick = { onRomSelected(item.entry) },
                                                                onShowProperties = { selectedRomProperties = item.entry },
                                                            )
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        if (hasPagination) {
                                            RomListPaginationBar(
                                                currentPage = safePage,
                                                totalPages = totalPages,
                                                useGridWidth = useGrid,
                                                onPrev = { currentPage = (safePage - 1).coerceAtLeast(0) },
                                                onNext = { currentPage = (safePage + 1).coerceAtMost(totalPages - 1) },
                                                modifier = Modifier
                                                    .fillMaxWidth()
                                                    .padding(
                                                        start = startInset + PenguinDSSpacing.lg,
                                                        end = endInset + PenguinDSSpacing.lg,
                                                        top = sortBottomTouchInset,
                                                        bottom = innerPadding.calculateBottomPadding() + paginationBottomPad,
                                                    ),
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

    if (showKofiDialog && kofiUrl.isNotEmpty()) {
        KofiSupportDialog(
            onOpenKofi = {
                showKofiDialog = false
                runCatching {
                    context.startActivity(Intent(Intent.ACTION_VIEW, kofiUrl.toUri()))
                }
            },
            onDismiss = { showKofiDialog = false },
        )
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
            getMemoryCover = getCachedCover,
            loadCover = loadRomCover,
            coverRetryEpoch = coverRetryEpoch,
            onDismiss = { selectedRomProperties = null },
        )
    }
}

@Composable
internal fun PenguinDSBrandTitle(
    appName: String,
    modifier: Modifier = Modifier,
) {
    val isDark = PenguinDSTheme.colors.isDark
    val dsGradientBrush = remember(isDark) {
        if (isDark) {
            Brush.linearGradient(
                colors = listOf(
                    Color(0xFF93C5FD),
                    Color(0xFFFFFFFF),
                    Color(0xFF22D3EE),
                ),
            )
        } else {
            Brush.linearGradient(
                colors = listOf(
                    Color(0xFFFFFFFF),
                    Color(0xFFA5F3FC),
                    Color(0xFF22D3EE),
                ),
            )
        }
    }
    val onBrand = PenguinDSTheme.colors.onBrand
    val titleStyle = MaterialTheme.typography.titleLarge
    val annotated = remember(appName, onBrand, dsGradientBrush) {
        buildAnnotatedString {
            if (appName.endsWith("DS", ignoreCase = false) && appName.length > 2) {
                val prefix = appName.substring(0, appName.length - 2)
                withStyle(
                    SpanStyle(
                        color = onBrand,
                        fontWeight = FontWeight.Bold,
                    ),
                ) {
                    append(prefix)
                }
                withStyle(
                    SpanStyle(
                        brush = dsGradientBrush,
                        fontWeight = FontWeight.ExtraBold,
                        letterSpacing = 0.6.sp,
                    ),
                ) {
                    append("DS")
                }
            } else {
                withStyle(SpanStyle(color = onBrand, fontWeight = FontWeight.Bold)) {
                    append(appName)
                }
            }
        }
    }
    Text(
        text = annotated,
        modifier = modifier,
        style = titleStyle,
        maxLines = 1,
        overflow = TextOverflow.Ellipsis,
    )
}

@Composable
private fun KofiSupportDialog(
    onOpenKofi: () -> Unit,
    onDismiss: () -> Unit,
) {
    val kofiColor = Color(0xFFFF5E5B)
    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = PenguinDSSpacing.sm),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
        ) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                Box(
                    modifier = Modifier
                        .size(PenguinDSDimens.RowIconContainer)
                        .clip(CircleShape),
                    contentAlignment = Alignment.Center,
                ) {
                    androidx.compose.foundation.Canvas(modifier = Modifier.fillMaxSize()) {
                        drawCircle(color = kofiColor)
                    }
                    Icon(
                        painter = painterResource(id = R.drawable.ic_kofi),
                        contentDescription = null,
                        tint = Color.White,
                        modifier = Modifier.size(PenguinDSDimens.RowIconSize),
                    )
                }
                Column(modifier = Modifier.weight(1f)) {
                    Text(
                        text = stringResource(id = R.string.about_support_section),
                        style = MaterialTheme.typography.titleLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Text(
                        text = stringResource(id = R.string.about_support_subtitle),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }

            Text(
                text = stringResource(id = R.string.about_support_description),
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.padding(vertical = PenguinDSSpacing.xs),
            )

            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))

            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md, Alignment.CenterHorizontally),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                PenguinDSSecondaryButton(
                    text = stringResource(id = R.string.action_close),
                    onClick = onDismiss,
                    outlined = true,
                    modifier = Modifier.weight(1f),
                )
                Button(
                    onClick = onOpenKofi,
                    shape = PenguinDSButtonShape,
                    colors = ButtonDefaults.buttonColors(
                        containerColor = kofiColor,
                        contentColor = Color.White,
                    ),
                    contentPadding = PaddingValues(
                        horizontal = PenguinDSSpacing.md,
                        vertical = PenguinDSSpacing.md,
                    ),
                    modifier = Modifier
                        .weight(1f)
                        .heightIn(min = PenguinDSDimens.MinTouchTarget),
                ) {
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.Center,
                    ) {
                        Icon(
                            painter = painterResource(id = R.drawable.ic_kofi),
                            contentDescription = null,
                            modifier = Modifier.size(PenguinDSDimens.ButtonIconSize),
                        )
                        Spacer(modifier = Modifier.width(PenguinDSSpacing.sm))
                        Text(
                            text = stringResource(id = R.string.about_kofi_button),
                            style = MaterialTheme.typography.labelLarge,
                            maxLines = 1,
                            softWrap = false,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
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
    getMemoryCover: (RomEntry) -> ImageBitmap?,
    loadCover: suspend (RomEntry) -> ImageBitmap?,
    coverRetryEpoch: Int,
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
    val rawTitle = rom.title.takeIf { it.isNotBlank() && it != rom.fileName.substringBeforeLast('.') }
        ?: cleanFileName
    val title = remember(rawTitle) { NdsBannerParser.formatDisplayTitle(rawTitle) }
    val publisher = remember(rom.developer) { rom.developer.trim() }
    val secondaryLine = buildString {
        if (sizeText.isNotBlank()) append(sizeText)
        if (publisher.isNotBlank()) {
            if (isNotEmpty()) append(" · ")
            append(publisher)
        }
    }
    PenguinDSCard(
        onClick = onClick,
        modifier = modifier,
    ) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .heightIn(min = 68.dp)
                .padding(start = 10.dp, end = 2.dp, top = 4.dp, bottom = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            RomIcon(
                iconCacheKey = rom.iconCacheKey,
                contentDescription = null,
                getMemoryIcon = getMemoryIcon,
                loadIcon = loadIcon,
                rom = rom,
                getMemoryCover = getMemoryCover,
                loadCover = loadCover,
                retryEpoch = coverRetryEpoch,
                width = 66.dp,
                height = 60.dp,
            )
            Spacer(modifier = Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = title,
                    style = MaterialTheme.typography.titleMedium.copy(
                        fontWeight = FontWeight.SemiBold,
                    ),
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                if (secondaryLine.isNotBlank()) {
                    Spacer(modifier = Modifier.height(2.dp))
                    Text(
                        text = secondaryLine,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                }
            }
            Box {
                IconButton(
                    onClick = { menuExpanded = true },
                    modifier = Modifier.size(44.dp),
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
        }
    }
}

@Composable
private fun RomListPaginationBar(
    currentPage: Int,
    totalPages: Int,
    useGridWidth: Boolean,
    onPrev: () -> Unit,
    onNext: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Box(
        modifier = modifier,
        contentAlignment = Alignment.Center,
    ) {
        val innerModifier = if (useGridWidth) {
            Modifier.fillMaxWidth().widthIn(max = PenguinDSDimens.MaxGridWidth)
        } else {
            Modifier.fillMaxWidth().widthIn(max = PenguinDSDimens.MaxContentWidth)
        }
        Surface(
            modifier = innerModifier,
            shape = RoundedCornerShape(14.dp),
            color = MaterialTheme.colorScheme.surface,
            border = androidx.compose.foundation.BorderStroke(
                width = 1.dp,
                color = MaterialTheme.colorScheme.outlineVariant,
            ),
            tonalElevation = 0.dp,
            shadowElevation = 0.dp,
        ) {
            BoxWithConstraints(modifier = Modifier.fillMaxWidth()) {
                val compact = maxWidth < 330.dp || LocalDensity.current.fontScale >= 1.25f
                val btnPadding = PaddingValues(
                    horizontal = if (compact) PenguinDSSpacing.xs else PenguinDSSpacing.md,
                    vertical = PenguinDSSpacing.xs,
                )
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = if (compact) PenguinDSSpacing.xs else PenguinDSSpacing.sm, vertical = 2.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    TextButton(
                        onClick = onPrev,
                        enabled = currentPage > 0,
                        contentPadding = btnPadding,
                    ) {
                        Text(
                            text = stringResource(id = R.string.rom_list_page_prev),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                    Text(
                        text = stringResource(id = R.string.rom_list_page_indicator, currentPage + 1, totalPages),
                        style = MaterialTheme.typography.labelLarge,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                        modifier = Modifier.padding(horizontal = PenguinDSSpacing.xs),
                    )
                    TextButton(
                        onClick = onNext,
                        enabled = currentPage < totalPages - 1,
                        contentPadding = btnPadding,
                    ) {
                        Text(
                            text = stringResource(id = R.string.rom_list_page_next),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun RomListSortToolbar(
    romCount: Int,
    sortOrder: RomSortOrder,
    onSortClick: () -> Unit,
    useGridWidth: Boolean,
    modifier: Modifier = Modifier,
) {
    val countText = if (romCount == 1) {
        stringResource(id = R.string.rom_list_count_singular, romCount)
    } else {
        stringResource(id = R.string.rom_list_count_plural, romCount)
    }
    val shortOrderText = when (sortOrder) {
        RomSortOrder.ALPHABETICAL_AZ -> stringResource(id = R.string.rom_list_sort_short_az)
        RomSortOrder.ALPHABETICAL_ZA -> stringResource(id = R.string.rom_list_sort_short_za)
    }
    val pillShape = RoundedCornerShape(12.dp)
    Box(
        modifier = modifier,
        contentAlignment = Alignment.Center,
    ) {
        val innerModifier = if (useGridWidth) {
            Modifier.fillMaxWidth().widthIn(max = PenguinDSDimens.MaxGridWidth)
        } else {
            Modifier.fillMaxWidth().widthIn(max = PenguinDSDimens.MaxContentWidth)
        }
        FlowRow(
            modifier = innerModifier,
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
            itemVerticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                text = countText,
                style = MaterialTheme.typography.labelLarge,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
            )
            Surface(
                onClick = onSortClick,
                shape = pillShape,
                color = MaterialTheme.colorScheme.surface,
                border = androidx.compose.foundation.BorderStroke(
                    width = 1.dp,
                    color = MaterialTheme.colorScheme.outlineVariant,
                ),
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
            ) {
                Row(
                    modifier = Modifier
                        .heightIn(min = 40.dp)
                        .padding(horizontal = 12.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Icon(
                        painter = painterResource(id = R.drawable.ic_sort),
                        contentDescription = null,
                        tint = PenguinDSTheme.colors.accent,
                        modifier = Modifier.size(18.dp),
                    )
                    Text(
                        text = stringResource(id = R.string.rom_list_sort),
                        style = MaterialTheme.typography.labelLarge,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 1,
                        overflow = TextOverflow.Ellipsis,
                    )
                    Surface(
                        shape = RoundedCornerShape(6.dp),
                        color = PenguinDSTheme.colors.tonalContainer,
                    ) {
                        Text(
                            text = shortOrderText,
                            style = MaterialTheme.typography.labelSmall,
                            fontWeight = FontWeight.SemiBold,
                            color = PenguinDSTheme.colors.onTonalContainer,
                            maxLines = 1,
                            modifier = Modifier.padding(horizontal = 6.dp, vertical = 2.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun RomPropertiesDialog(
    rom: RomEntry,
    getMemoryIcon: (String?) -> ImageBitmap?,
    loadIcon: suspend (String?) -> ImageBitmap?,
    getMemoryCover: (RomEntry) -> ImageBitmap?,
    loadCover: suspend (RomEntry) -> ImageBitmap?,
    coverRetryEpoch: Int,
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    val rawTitle = rom.title.takeIf { it.isNotBlank() && it != rom.fileName.substringBeforeLast('.') }
        ?: NdsBannerParser.cleanFileName(rom.fileName)
    val title = remember(rawTitle) { NdsBannerParser.formatDisplayTitle(rawTitle) }
    val subtitle = remember(rom.subtitle) { NdsBannerParser.formatDisplayTitle(rom.subtitle) }
    val developer = remember(rom.developer) { NdsBannerParser.formatDisplayTitle(rom.developer) }
    val size = remember(rom.sizeBytes, context) {
        if (rom.sizeBytes > 0L) Formatter.formatShortFileSize(context, rom.sizeBytes) else "—"
    }
    val region = regionResourceFor(rom.gameCode, rom.fileName)
        ?.let { stringResource(it) }
        ?: stringResource(R.string.rom_region_unknown)

    val rows = buildList {
        add(Triple(stringResource(R.string.rom_property_file), rom.fileName, false))
        add(Triple(stringResource(R.string.rom_property_game_code), rom.gameCode.ifBlank { "—" }, true))
        add(Triple(stringResource(R.string.rom_property_region), region, false))
        if (rom.languages.isNotEmpty()) {
            add(Triple(stringResource(R.string.rom_property_languages), rom.languages.joinToString(", "), false))
        }
        add(Triple(stringResource(R.string.rom_property_size), size, false))
        if (developer.isNotBlank()) {
            add(Triple(stringResource(R.string.rom_property_developer), developer, false))
        }
    }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.fillMaxWidth(),
            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
            ) {
                Box(
                    modifier = Modifier
                        .size(width = 72.dp, height = 65.dp)
                        .clip(RoundedCornerShape(14.dp))
                        .background(MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.45f))
                        .border(
                            width = 1.dp,
                            color = MaterialTheme.colorScheme.outlineVariant,
                            shape = RoundedCornerShape(14.dp),
                        ),
                    contentAlignment = Alignment.Center,
                ) {
                    RomIcon(
                        iconCacheKey = rom.iconCacheKey,
                        contentDescription = null,
                        getMemoryIcon = getMemoryIcon,
                        loadIcon = loadIcon,
                        rom = rom,
                        getMemoryCover = getMemoryCover,
                        loadCover = loadCover,
                        retryEpoch = coverRetryEpoch,
                        width = 66.dp,
                        height = 60.dp,
                    )
                }
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Text(
                        text = title,
                        style = MaterialTheme.typography.titleLarge,
                        fontWeight = FontWeight.Bold,
                        color = MaterialTheme.colorScheme.onSurface,
                        maxLines = 2,
                        overflow = TextOverflow.Ellipsis,
                    )
                    val headerMeta = subtitle.ifBlank { developer }
                    if (headerMeta.isNotBlank()) {
                        Text(
                            text = headerMeta,
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }

            Surface(
                shape = RoundedCornerShape(16.dp),
                color = MaterialTheme.colorScheme.surfaceVariant.copy(alpha = 0.35f),
                border = androidx.compose.foundation.BorderStroke(
                    width = 1.dp,
                    color = MaterialTheme.colorScheme.outlineVariant,
                ),
                tonalElevation = 0.dp,
                shadowElevation = 0.dp,
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false),
            ) {
                Column(
                    modifier = Modifier
                        .fillMaxWidth()
                        .verticalScroll(rememberScrollState()),
                ) {
                    rows.forEachIndexed { index, (label, value, isCode) ->
                        RomPropertyRow(
                            label = label,
                            value = value,
                            isCode = isCode,
                            maxLines = if (index == 0) 3 else 2,
                        )
                        if (index < rows.lastIndex) {
                            HorizontalDivider(
                                color = MaterialTheme.colorScheme.outlineVariant.copy(alpha = 0.7f),
                                modifier = Modifier.padding(horizontal = 16.dp),
                            )
                        }
                    }
                }
            }

            PenguinDSPrimaryButton(
                text = stringResource(R.string.action_close),
                onClick = onDismiss,
                modifier = Modifier.fillMaxWidth(),
            )
        }
    }
}

@Composable
private fun RomPropertyRow(
    label: String,
    value: String,
    isCode: Boolean = false,
    maxLines: Int = 2,
) {
    val stackVertically = LocalDensity.current.fontScale >= 1.5f
    if (stackVertically) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            Text(
                text = label,
                style = MaterialTheme.typography.labelMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
            Text(
                text = value,
                style = if (isCode) {
                    MaterialTheme.typography.bodyMedium.copy(fontFamily = FontFamily.Monospace)
                } else {
                    MaterialTheme.typography.bodyMedium
                },
                fontWeight = FontWeight.Medium,
                color = MaterialTheme.colorScheme.onSurface,
                maxLines = maxLines,
                overflow = TextOverflow.Ellipsis,
            )
        }
    } else {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp),
        ) {
            Text(
                text = label,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                maxLines = 2,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(0.40f),
            )
            if (isCode && value != "—") {
                Box(
                    modifier = Modifier.weight(0.60f),
                    contentAlignment = Alignment.CenterEnd,
                ) {
                    Surface(
                        shape = RoundedCornerShape(8.dp),
                        color = PenguinDSTheme.colors.tonalContainer,
                    ) {
                        Text(
                            text = value,
                            style = MaterialTheme.typography.labelLarge.copy(fontFamily = FontFamily.Monospace),
                            fontWeight = FontWeight.SemiBold,
                            color = PenguinDSTheme.colors.onTonalContainer,
                            maxLines = 1,
                            modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                        )
                    }
                }
            } else {
                Text(
                    text = value,
                    style = MaterialTheme.typography.bodyMedium,
                    fontWeight = FontWeight.Medium,
                    color = MaterialTheme.colorScheme.onSurface,
                    textAlign = TextAlign.End,
                    maxLines = maxLines,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(0.60f),
                )
            }
        }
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
            Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
            PenguinDSSecondaryButton(
                text = stringResource(id = R.string.action_close),
                onClick = onDismiss,
                outlined = true,
                modifier = Modifier.fillMaxWidth(),
            )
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
