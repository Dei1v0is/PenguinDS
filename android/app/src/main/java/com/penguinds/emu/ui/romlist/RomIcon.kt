package com.penguinds.emu.ui.romlist

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.penguinds.emu.R
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme

@Composable
fun RomIcon(
    iconCacheKey: String?,
    contentDescription: String?,
    getMemoryIcon: (String?) -> ImageBitmap?,
    loadIcon: suspend (String?) -> ImageBitmap?,
    modifier: Modifier = Modifier,
    size: Dp = PenguinDSDimens.RowIconContainer,
) {
    var bitmap by remember(iconCacheKey) {
        mutableStateOf(getMemoryIcon(iconCacheKey))
    }

    LaunchedEffect(iconCacheKey) {
        if (bitmap == null && iconCacheKey != null) {
            bitmap = loadIcon(iconCacheKey)
        }
    }

    Box(
        modifier = modifier
            .size(size)
            .clip(PenguinDSButtonShape)
            .background(PenguinDSTheme.colors.gameIconSurface)
            .border(1.dp, PenguinDSTheme.colors.gameIconBorder, PenguinDSButtonShape),
        contentAlignment = Alignment.Center,
    ) {
        // FilterQuality.None realiza el escalado nearest-neighbor en GPU sin crear bitmaps intermedios en el hilo UI.
        val loaded = bitmap
        if (loaded != null) {
            Image(
                bitmap = loaded,
                contentDescription = contentDescription,
                contentScale = ContentScale.Fit,
                filterQuality = FilterQuality.None,
                modifier = Modifier
                    .fillMaxSize()
                    .padding(PenguinDSSpacing.xs),
            )
        } else {
            Image(
                painter = painterResource(id = R.drawable.ic_rom_placeholder),
                contentDescription = contentDescription,
                contentScale = ContentScale.Fit,
                modifier = Modifier
                    .fillMaxSize()
                    .padding(PenguinDSSpacing.sm),
            )
        }
    }
}
