package com.penguinds.emu.ui.romlist

import android.app.Application
import android.content.Intent
import android.net.Uri
import androidx.compose.runtime.Immutable
import androidx.compose.ui.graphics.ImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.viewModelScope
import com.penguinds.emu.data.AppPreferences
import com.penguinds.emu.data.RomCoverLoader
import com.penguinds.emu.data.RomEntry
import com.penguinds.emu.data.RomGameCategory
import com.penguinds.emu.data.RomGameCategoryCatalog
import com.penguinds.emu.data.RomLibraryLoadState
import com.penguinds.emu.data.RomRepository
import com.penguinds.emu.data.RomSortOrder
import com.penguinds.emu.LastPlayedRomShortcut
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.util.Locale

@Immutable
data class RomListItemUi(
    val entry: RomEntry,
    val category: RomGameCategory? = null,
)

sealed interface RomListUiState {
    data object Loading : RomListUiState
    data object NoDirectory : RomListUiState
    data class ScanningNoResults(val foundCount: Int) : RomListUiState
    data object Empty : RomListUiState
    data class Content(
        val roms: List<RomListItemUi>,
        val totalRomCount: Int,
        val isScanning: Boolean,
        val searchQuery: String,
        val sortOrder: RomSortOrder,
        val errorMessage: String?,
        val scanFoundCount: Int = totalRomCount,
    ) : RomListUiState
    data class Error(
        val message: String,
        val cachedContent: Content? = null,
    ) : RomListUiState
}

class RomListViewModel(
    application: Application,
    private val savedState: SavedStateHandle,
) : AndroidViewModel(application) {

    private val preferences = AppPreferences(application)
    private val repository = RomRepository(application)
    private val coverLoader = RomCoverLoader(application)
    private val _coverRetryEpoch = MutableStateFlow(0)
    val coverRetryEpoch: StateFlow<Int> = _coverRetryEpoch
    private val searchQuery = MutableStateFlow(savedState.get<String>("rom_search_query").orEmpty())
    private val categories = MutableStateFlow<Map<String, RomGameCategory>>(emptyMap())
    private var currentDirectoryUri: String? = null
    private var prewarmJob: kotlinx.coroutines.Job? = null

    val uiState: StateFlow<RomListUiState> = combine(
        repository.state,
        searchQuery,
        preferences.romSortOrder,
        categories,
    ) { loadState, query, sortOrder, categoryByGameCode ->
        when (loadState) {
            RomLibraryLoadState.Loading -> RomListUiState.Loading
            RomLibraryLoadState.NoDirectory -> RomListUiState.NoDirectory
            is RomLibraryLoadState.Ready -> {
                val filtered = if (query.isBlank()) {
                    loadState.roms
                } else {
                    val q = query.trim()
                    loadState.roms.filter { rom ->
                        rom.title.contains(q, ignoreCase = true) ||
                            rom.subtitle.contains(q, ignoreCase = true) ||
                            rom.fileName.contains(q, ignoreCase = true)
                    }
                }
                val sorted = when (sortOrder) {
                    RomSortOrder.ALPHABETICAL_AZ -> filtered.sortedBy { it.title.lowercase() }
                    RomSortOrder.ALPHABETICAL_ZA -> filtered.sortedByDescending { it.title.lowercase() }
                }
                val items = sorted.map { rom ->
                    RomListItemUi(
                        entry = rom,
                        category = categoryByGameCode[rom.gameCode.uppercase(Locale.ROOT)],
                    )
                }
                val content = RomListUiState.Content(
                    roms = items,
                    totalRomCount = loadState.roms.size,
                    isScanning = loadState.isScanning,
                    searchQuery = query,
                    sortOrder = sortOrder,
                    errorMessage = loadState.errorMessage,
                    scanFoundCount = loadState.scanFoundCount,
                )
                when {
                    loadState.errorMessage != null -> RomListUiState.Error(
                        message = loadState.errorMessage,
                        cachedContent = content.takeIf { it.totalRomCount > 0 },
                    )
                    loadState.isScanning && loadState.roms.isEmpty() -> {
                        RomListUiState.ScanningNoResults(loadState.scanFoundCount)
                    }
                    !loadState.isScanning && loadState.roms.isEmpty() -> RomListUiState.Empty
                    else -> content
                }
            }
        }
    }.stateIn(
        scope = viewModelScope,
        started = SharingStarted.Eagerly,
        initialValue = RomListUiState.Loading,
    )

    val isInitialLibraryLoadComplete: StateFlow<Boolean> = uiState
        .map { it !is RomListUiState.Loading }
        .stateIn(viewModelScope, SharingStarted.Eagerly, false)

    init {
        viewModelScope.launch {
            categories.value = withContext(Dispatchers.IO) {
                RomGameCategoryCatalog.load(getApplication())
            }
        }
        viewModelScope.launch {
            preferences.ensureLegacyMigrated()
        }
        viewModelScope.launch {
            preferences.romDirectoryUri
                .distinctUntilChanged()
                .collect { uriString ->
                    currentDirectoryUri = uriString
                    repository.loadForDirectory(uriString)
                }
        }
        viewModelScope.launch {
            repository.state.collect { loadState ->
                if (loadState is RomLibraryLoadState.Ready && !loadState.isScanning && loadState.roms.isNotEmpty()) {
                    prewarmMissingCovers(loadState.roms)
                }
            }
        }
        viewModelScope.launch {
            coverLoader.connectivityEpoch.collect { epoch ->
                if (epoch > 0) {
                    _coverRetryEpoch.value += 1
                    val current = repository.state.value
                    if (current is RomLibraryLoadState.Ready && !current.isScanning && current.roms.isNotEmpty()) {
                        prewarmMissingCovers(current.roms)
                    }
                }
            }
        }
    }

    override fun onCleared() {
        coverLoader.release()
        super.onCleared()
    }

    private fun prewarmMissingCovers(roms: List<RomEntry>) {
        prewarmJob?.cancel()
        prewarmJob = viewModelScope.launch(Dispatchers.IO) {
            for (rom in roms) {
                if (coverLoader.getMemoryCover(rom) != null) continue
                launch { coverLoader.loadCover(rom) }
            }
        }
    }

    fun onSearchQueryChange(query: String) {
        savedState["rom_search_query"] = query
        searchQuery.value = query
    }

    fun onSortOrderChange(order: RomSortOrder) {
        viewModelScope.launch {
            preferences.setRomSortOrder(order)
        }
    }

    fun onDirectorySelected(uri: Uri?) {
        if (uri == null) return
        val contentResolver = getApplication<Application>().contentResolver
        val flags = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
        runCatching {
            contentResolver.takePersistableUriPermission(uri, flags)
        }.onFailure {
            runCatching {
                contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
        }
        viewModelScope.launch {
            preferences.setRomDirectoryUri(uri.toString())
        }
    }

    fun onRomLaunched(rom: RomEntry) {
        viewModelScope.launch {
            preferences.recordRomLaunched(rom.uriString)
            preferences.setLastPlayedRom(rom.uriString, rom.fileName)
            LastPlayedRomShortcut.publish(getApplication(), rom)
        }
    }

    fun onShortcutRomLaunched(uriString: String, fileName: String) {
        viewModelScope.launch {
            preferences.recordRomLaunched(uriString)
            preferences.setLastPlayedRom(uriString, fileName)
        }
    }

    fun refreshList() {
        val dir = currentDirectoryUri ?: return
        viewModelScope.launch {
            withContext(Dispatchers.IO) {
                coverLoader.clearMisses()
            }
            _coverRetryEpoch.value += 1
            repository.loadForDirectory(dir)
        }
    }

    suspend fun loadRomIcon(cacheKey: String?): ImageBitmap? {
        if (cacheKey == null) return null
        return repository.cache.getOrDecodeIcon(cacheKey)
    }

    fun getCachedIcon(cacheKey: String?): ImageBitmap? {
        if (cacheKey == null) return null
        return repository.cache.getMemoryIcon(cacheKey)
    }

    fun getCachedCover(rom: RomEntry): ImageBitmap? = coverLoader.getMemoryCover(rom)

    suspend fun loadRomCover(rom: RomEntry): ImageBitmap? = coverLoader.loadCover(rom)

}
