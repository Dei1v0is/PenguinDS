package com.penguinds.emu.ui.about

import android.content.Intent
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.calculateEndPadding
import androidx.compose.foundation.layout.calculateStartPadding
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.requiredSize
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.tooling.preview.PreviewFontScale
import androidx.compose.ui.tooling.preview.PreviewLightDark
import androidx.compose.ui.tooling.preview.PreviewScreenSizes
import androidx.core.net.toUri
import com.penguinds.emu.R
import com.penguinds.emu.ui.theme.PenguinDSBadge
import com.penguinds.emu.ui.theme.PenguinDSBadgeTone
import com.penguinds.emu.ui.theme.PenguinDSButtonShape
import com.penguinds.emu.ui.theme.PenguinDSCard
import com.penguinds.emu.ui.theme.PenguinDSCardShape
import com.penguinds.emu.ui.theme.PenguinDSDimens
import com.penguinds.emu.ui.theme.PenguinDSListRow
import com.penguinds.emu.ui.theme.PenguinDSMaxWidthContainer
import com.penguinds.emu.ui.theme.PenguinDSModalDialog
import com.penguinds.emu.ui.theme.PenguinDSPrimaryButton
import com.penguinds.emu.ui.theme.PenguinDSResponsivePreviews
import com.penguinds.emu.ui.theme.PenguinDSScaffold
import com.penguinds.emu.ui.theme.PenguinDSSecondaryButton
import com.penguinds.emu.ui.theme.PenguinDSSpacing
import com.penguinds.emu.ui.theme.PenguinDSTheme
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

@Composable
fun AboutScreen(
    onNavigateBack: () -> Unit,
) {
    val context = LocalContext.current
    var showLicenseDialog by rememberSaveable { mutableStateOf(false) }
    var showNoticesDialog by rememberSaveable { mutableStateOf(false) }

    fun openUrl(url: String) {
        runCatching {
            context.startActivity(Intent(Intent.ACTION_VIEW, url.toUri()))
        }
    }

    PenguinDSScaffold(
        title = stringResource(id = R.string.about_title),
        navigationIcon = {
            IconButton(
                onClick = onNavigateBack,
                modifier = Modifier.size(PenguinDSDimens.MinTouchTarget),
            ) {
                Icon(
                    imageVector = Icons.AutoMirrored.Rounded.ArrowBack,
                    contentDescription = stringResource(id = R.string.emulator_back),
                )
            }
        },
    ) { innerPadding ->
        val layoutDirection = LocalLayoutDirection.current
        val contentPadding = PaddingValues(
            start = innerPadding.calculateStartPadding(layoutDirection) + PenguinDSSpacing.lg,
            top = innerPadding.calculateTopPadding() + PenguinDSSpacing.lg,
            end = innerPadding.calculateEndPadding(layoutDirection) + PenguinDSSpacing.lg,
            bottom = innerPadding.calculateBottomPadding() + PenguinDSSpacing.lg,
        )
        AboutContent(
            contentPadding = contentPadding,
            onViewLicense = { showLicenseDialog = true },
            onViewNotices = { showNoticesDialog = true },
            onOpenUrl = ::openUrl,
            modifier = Modifier.consumeWindowInsets(innerPadding),
        )
    }

    if (showLicenseDialog) {
        GplLicenseDialog(onDismiss = { showLicenseDialog = false })
    }
    if (showNoticesDialog) {
        ThirdPartyNoticesDialog(onDismiss = { showNoticesDialog = false })
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun AboutContent(
    contentPadding: PaddingValues,
    onViewLicense: () -> Unit,
    onViewNotices: () -> Unit,
    onOpenUrl: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    val context = LocalContext.current
    val versionName = remember(context) {
        runCatching {
            @Suppress("DEPRECATION")
            context.packageManager.getPackageInfo(context.packageName, 0).versionName ?: "0.1.0"
        }.getOrDefault("0.1.0")
    }
    val sourceRepoUrl = stringResource(id = R.string.penguinds_source_url).trim()
    val noticesUrl = stringResource(id = R.string.penguinds_notices_url).trim()
    val kofiUrl = stringResource(id = R.string.penguinds_kofi_url).trim()
    val archBadges = stringResource(id = R.string.about_arch_badge)
        .split("·")
        .map { it.trim() }
        .filter { it.isNotEmpty() }

    Column(
        modifier = modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(contentPadding),
        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg),
    ) {
        PenguinDSMaxWidthContainer {
            Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.lg)) {
                PenguinDSCard {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                    ) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Box(
                                modifier = Modifier
                                    .size(PenguinDSDimens.TopBarContentHeight)
                                    .clip(PenguinDSCardShape)
                                    .background(Color.White),
                                contentAlignment = Alignment.Center,
                            ) {
                                Image(
                                    painter = painterResource(id = R.drawable.ic_launcher_foreground),
                                    contentDescription = stringResource(id = R.string.app_name),
                                    modifier = Modifier.requiredSize(PenguinDSDimens.TopBarContentHeight * 1.5f),
                                )
                            }
                            Spacer(modifier = Modifier.width(PenguinDSSpacing.lg))
                            Column(modifier = Modifier.weight(1f)) {
                                Text(
                                    text = stringResource(id = R.string.app_name),
                                    style = MaterialTheme.typography.titleLarge,
                                    color = MaterialTheme.colorScheme.onSurface,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis,
                                )
                                Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))
                                Text(
                                    text = stringResource(id = R.string.about_version, versionName),
                                    style = MaterialTheme.typography.bodyMedium,
                                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                                    maxLines = 2,
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }

                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(PenguinDSSpacing.sm),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.xs),
                        ) {
                            archBadges.forEach { badge ->
                                PenguinDSBadge(
                                    text = badge,
                                    tone = PenguinDSBadgeTone.BRAND,
                                )
                            }
                        }
                    }
                }

                PenguinDSCard {
                    PenguinDSListRow(
                        title = stringResource(id = R.string.about_legal_section),
                        subtitle = stringResource(id = R.string.about_subtitle),
                        iconPainter = painterResource(id = R.drawable.ic_info),
                        showDivider = true,
                    )
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(PenguinDSSpacing.lg),
                        verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                    ) {
                        Text(
                            text = stringResource(id = R.string.about_description),
                            style = MaterialTheme.typography.bodyLarge,
                            color = MaterialTheme.colorScheme.onSurface,
                        )

                        Text(
                            text = stringResource(id = R.string.about_engine_note),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )

                        Text(
                            text = stringResource(id = R.string.about_disclaimer),
                            style = MaterialTheme.typography.bodyMedium,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )

                        Spacer(modifier = Modifier.height(PenguinDSSpacing.xs))

                        PenguinDSPrimaryButton(
                            text = stringResource(id = R.string.about_open_source),
                            onClick = {
                                if (sourceRepoUrl.isNotEmpty()) {
                                    onOpenUrl(sourceRepoUrl)
                                } else {
                                    onViewLicense()
                                }
                            },
                            modifier = Modifier.fillMaxWidth(),
                        )

                        PenguinDSSecondaryButton(
                            text = stringResource(id = R.string.about_open_third_party),
                            onClick = {
                                if (noticesUrl.isNotEmpty()) {
                                    onOpenUrl(noticesUrl)
                                } else {
                                    onViewNotices()
                                }
                            },
                            outlined = true,
                            modifier = Modifier.fillMaxWidth(),
                        )

                        if (sourceRepoUrl.isEmpty() || noticesUrl.isEmpty()) {
                            Text(
                                text = stringResource(id = R.string.about_source_pending),
                                style = MaterialTheme.typography.bodySmall,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                        }
                    }
                }

                if (kofiUrl.isNotEmpty()) {
                    val kofiColor = Color(0xFFFF5E5B)
                    PenguinDSCard {
                        PenguinDSListRow(
                            title = stringResource(id = R.string.about_support_section),
                            subtitle = stringResource(id = R.string.about_support_subtitle),
                            iconPainter = painterResource(id = R.drawable.ic_kofi),
                            iconContainerColor = kofiColor,
                            iconTint = Color.White,
                            showDivider = true,
                        )
                        Column(
                            modifier = Modifier
                                .fillMaxWidth()
                                .padding(PenguinDSSpacing.lg),
                            verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md),
                        ) {
                            Text(
                                text = stringResource(id = R.string.about_support_description),
                                style = MaterialTheme.typography.bodyMedium,
                                color = MaterialTheme.colorScheme.onSurfaceVariant,
                            )
                            Button(
                                onClick = { onOpenUrl(kofiUrl) },
                                shape = PenguinDSButtonShape,
                                colors = ButtonDefaults.buttonColors(
                                    containerColor = kofiColor,
                                    contentColor = Color.White,
                                ),
                                contentPadding = PaddingValues(
                                    horizontal = PenguinDSSpacing.lg,
                                    vertical = PenguinDSSpacing.md,
                                ),
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .heightIn(min = PenguinDSDimens.MinTouchTarget),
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
                                    overflow = TextOverflow.Ellipsis,
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun GplLicenseDialog(
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    LegalDocumentDialog(
        title = stringResource(id = R.string.license_title),
        loadText = {
            context.resources.openRawResource(R.raw.gplv3_license)
                .bufferedReader()
                .use { it.readText() }
        },
        onDismiss = onDismiss,
    )
}

@Composable
fun ThirdPartyNoticesDialog(
    onDismiss: () -> Unit,
) {
    val context = LocalContext.current
    LegalDocumentDialog(
        title = stringResource(id = R.string.about_notices_title),
        loadText = {
            context.assets.open("THIRD_PARTY_NOTICES.md")
                .bufferedReader()
                .use { it.readText() }
        },
        onDismiss = onDismiss,
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun LegalDocumentDialog(
    title: String,
    loadText: () -> String,
    onDismiss: () -> Unit,
) {
    val fallbackText = stringResource(id = R.string.about_document_error)
    var documentText by remember { mutableStateOf("") }

    LaunchedEffect(Unit) {
        documentText = withContext(Dispatchers.IO) {
            runCatching { loadText() }.getOrDefault(fallbackText)
        }
    }

    PenguinDSModalDialog(onDismissRequest = onDismiss) {
        Column(verticalArrangement = Arrangement.spacedBy(PenguinDSSpacing.md)) {
            Text(
                text = title,
                style = MaterialTheme.typography.titleLarge,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Box(
                modifier = Modifier
                    .fillMaxWidth()
                    .weight(1f, fill = false)
                    .verticalScroll(rememberScrollState()),
            ) {
                Text(
                    text = documentText.ifEmpty { fallbackText },
                    style = MaterialTheme.typography.bodySmall.copy(
                        fontFamily = FontFamily.Monospace,
                    ),
                    color = MaterialTheme.colorScheme.onSurface,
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

@PreviewScreenSizes
@PreviewFontScale
@PreviewLightDark
@PenguinDSResponsivePreviews
@Composable
private fun AboutScreenPreview() {
    PenguinDSTheme {
        AboutScreen(onNavigateBack = {})
    }
}
