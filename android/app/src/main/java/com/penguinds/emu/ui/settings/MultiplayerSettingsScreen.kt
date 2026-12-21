package com.penguinds.emu.ui.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import com.penguinds.emu.R
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSSpacing

@Composable
fun MultiplayerSettingsScreen(
    onNavigateBack: () -> Unit,
) {
    SettingsScaffold(
        title = stringResource(id = R.string.settings_cat_multiplayer),
        onNavigateBack = onNavigateBack,
    ) { innerPadding ->
        MultiplayerSettingsPane(
            contentPadding = settingsContentPadding(innerPadding),
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }
}

@Composable
fun MultiplayerSettingsPane(
    contentPadding: PaddingValues,
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.fillMaxSize(),
        contentPadding = contentPadding,
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        item {
            PenguinDSMaxWidthContainer {
                PenguinDSCard {
                    Text(
                        text = stringResource(id = R.string.settings_multiplayer_unavailable),
                        style = MaterialTheme.typography.bodyLarge,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(PenguinDSSpacing.lg),
                    )
                }
            }
        }
    }
}
