package com.penguinds.emu.ui.romlist

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.penguinds.emu.R
import com.penguinds.emu.data.RomEntry
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme

/**
 * Portada original de Nintendo DS obtenida en línea (GameTDB / Libretro) y cacheada en disco.
 * Mientras descarga o si no hay conexión, muestra el icono real integrado en la ROM.
 */
@Composable
fun RomIcon(
    iconCacheKey: String?,
    contentDescription: String?,
    getMemoryIcon: (String?) -> ImageBitmap?,
    loadIcon: suspend (String?) -> ImageBitmap?,
    modifier: Modifier = Modifier,
    size: Dp = PenguinDSDimens.RowIconContainer,
    rom: RomEntry? = null,
    getMemoryCover: (RomEntry) -> ImageBitmap? = { null },
    loadCover: suspend (RomEntry) -> ImageBitmap? = { null },
    retryEpoch: Int = 0,
    width: Dp = if (rom != null) (size * 1.11f) else size,
    height: Dp = size,
) {
    var coverBitmap by remember(rom?.uriString, rom?.gameCode) {
        mutableStateOf(rom?.let(getMemoryCover))
    }
    var iconBitmap by remember(iconCacheKey) {
        mutableStateOf(getMemoryIcon(iconCacheKey))
    }

    LaunchedEffect(rom?.uriString, rom?.gameCode, retryEpoch) {
        if (rom != null && coverBitmap == null) {
            coverBitmap = loadCover(rom)
        }
    }

    LaunchedEffect(iconCacheKey) {
        if (iconBitmap == null && iconCacheKey != null) {
            iconBitmap = loadIcon(iconCacheKey)
        }
    }

    val shape = RoundedCornerShape(8.dp)
    val loadedCover = coverBitmap
    val loadedIcon = iconBitmap

    Box(
        modifier = modifier
            .size(width = width, height = height)
            .clip(shape)
            .background(
                if (loadedCover != null) Color.White else PenguinDSTheme.colors.gameIconSurface,
            )
            .border(1.dp, PenguinDSTheme.colors.gameIconBorder, shape),
        contentAlignment = Alignment.Center,
    ) {
        when {
            loadedCover != null -> {
                Image(
                    bitmap = loadedCover,
                    contentDescription = contentDescription,
                    contentScale = ContentScale.Crop,
                    filterQuality = FilterQuality.Medium,
                    modifier = Modifier.fillMaxSize(),
                )
            }

            loadedIcon != null -> {
                Image(
                    bitmap = loadedIcon,
                    contentDescription = contentDescription,
                    contentScale = ContentScale.Fit,
                    filterQuality = FilterQuality.None,
                    modifier = Modifier
                        .fillMaxSize()
                        .padding(PenguinDSSpacing.xs),
                )
            }

            else -> {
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
}
