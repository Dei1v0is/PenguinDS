package com.penguinds.emu.ui.romlist

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import com.penguinds.emu.R
import com.penguinds.emu.ui.theme.PenguinDSEmptyState

@Composable
fun NoSearchDirectoriesContent(
    onSelectDirectoryClick: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Box(
        modifier = modifier.fillMaxSize(),
        contentAlignment = Alignment.Center,
    ) {
        PenguinDSEmptyState(
            title = stringResource(id = R.string.rom_list_no_directory),
            message = stringResource(id = R.string.rom_list_no_directory_hint),
            iconPainter = painterResource(id = R.drawable.ic_folder_open),
            actionLabel = stringResource(id = R.string.rom_list_set_directory),
            onAction = onSelectDirectoryClick,
        )
    }
}
