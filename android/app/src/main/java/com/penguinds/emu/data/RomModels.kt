package com.penguinds.emu.data

import androidx.compose.runtime.Immutable

@Immutable
data class RomEntry(
    val uriString: String,
    val fileName: String,
    val title: String,
    val subtitle: String,
    val gameCode: String,
    val sizeBytes: Long,
    val lastModified: Long,
    val iconCacheKey: String?,
    val developer: String = "",
    val languages: List<String> = emptyList(),
)

sealed interface RomLibraryLoadState {
    data object Loading : RomLibraryLoadState
    data object NoDirectory : RomLibraryLoadState
    data class Ready(
        val directoryUri: String,
        val roms: List<RomEntry>,
        val isScanning: Boolean,
        val errorMessage: String? = null,
        val scanFoundCount: Int = roms.size,
    ) : RomLibraryLoadState
}
