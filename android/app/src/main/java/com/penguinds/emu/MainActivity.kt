/*
 * PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
 * Modificado por PenguinDS (2026-12-12): ajustes persistentes, migracion PenguinDS y pantalla Acerca de.
 * Actualizado Fase 1-2: Compose + Material 3 + DataStore + Configuración completa.
 */
package com.penguinds.emu

import android.graphics.Color
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.content.pm.ActivityInfo
import android.content.ComponentCallbacks2
import android.content.Intent
import android.content.res.Configuration
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.app.AppCompatDelegate
import androidx.core.os.LocaleListCompat
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.ButtonDefaults
import androidx.compose.runtime.getValue
import androidx.compose.ui.res.stringResource
import androidx.core.splashscreen.SplashScreen.Companion.installSplashScreen
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.flow.MutableStateFlow
import com.penguinds.emu.ui.navigation.PenguinDSNavGraph
import com.penguinds.emu.ui.romlist.RomListViewModel
import com.penguinds.emu.ui.settings.SettingsViewModel
import com.penguinds.emu.ui.theme.PenguinDSTheme
import com.penguinds.emu.ui.updates.AutomaticUpdatePrompt
import com.penguinds.emu.data.RomCache
import com.penguinds.emu.data.UpdateNotifier
import com.penguinds.emu.diagnostics.DiagnosticsManager

class MainActivity : AppCompatActivity() {
    private val resumeShortcut = MutableStateFlow<ResumeRomRequest?>(null)
    private val updateCheckNonce = MutableStateFlow(0)
    var activeHardwareKeyHandler: ((KeyEvent) -> Boolean)? = null
    var activeGenericMotionHandler: ((MotionEvent) -> Boolean)? = null

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val handler = activeHardwareKeyHandler
        if (handler != null && handler(event)) {
            return true
        }
        return super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        val handler = activeGenericMotionHandler
        if (handler != null && handler(event)) {
            return true
        }
        return super.dispatchGenericMotionEvent(event)
    }

    object GameOrientationPolicy {
        fun requestedOrientation(): Int = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
    }

    var onLifecycleDiagEvent: ((String) -> Unit)? = null

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        val orient = if (newConfig.orientation == Configuration.ORIENTATION_LANDSCAPE) "landscape" else "portrait"
        onLifecycleDiagEvent?.invoke("config_changed:$orient:mw=${isInMultiWindowMode}")
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        onLifecycleDiagEvent?.invoke("window_focus:$hasFocus")
    }

    private fun normalizeApplicationLocale() {
        val locales = AppCompatDelegate.getApplicationLocales()
        if (locales.isEmpty) return

        val storedLanguage = locales.toLanguageTags().substringBefore(',').substringBefore('-')
        if (storedLanguage == "en" || storedLanguage == "es") return

        val deviceLanguage = LocaleListCompat.getDefault().toLanguageTags()
            .substringBefore(',')
            .substringBefore('-')
        val fallbackTag = if (deviceLanguage == "es") "es" else "en"
        AppCompatDelegate.setApplicationLocales(LocaleListCompat.forLanguageTags(fallbackTag))
    }

    override fun onTrimMemory(level: Int) {
        super.onTrimMemory(level)
        if (level >= ComponentCallbacks2.TRIM_MEMORY_UI_HIDDEN) {
            RomCache.clearAllMemoryCaches()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        val splashScreen = installSplashScreen()
        super.onCreate(savedInstanceState)
        onLifecycleDiagEvent = { event ->
            DiagnosticsManager.recordEvent("lifecycle", event)
        }
        resumeShortcut.value = LastPlayedRomShortcut.request(intent)
        if (intent.getBooleanExtra(UpdateNotifier.EXTRA_OPEN_UPDATES, false)) {
            updateCheckNonce.value += 1
        }
        normalizeApplicationLocale()
        val startupTime = SystemClock.uptimeMillis()
        val settingsViewModel = ViewModelProvider(this)[SettingsViewModel::class.java]
        val romListViewModel = ViewModelProvider(this)[RomListViewModel::class.java]
        splashScreen.setKeepOnScreenCondition {
            val startupReady = settingsViewModel.isConfigLoaded.value &&
                romListViewModel.isInitialLibraryLoadComplete.value
            !startupReady && SystemClock.uptimeMillis() - startupTime < 1_000L
        }

        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.dark(Color.TRANSPARENT),
        )
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            window.isNavigationBarContrastEnforced = false
        }
        title = getString(R.string.app_name)

        setContent {
            val config by settingsViewModel.config.collectAsStateWithLifecycle()
            val isConfigLoaded by settingsViewModel.isConfigLoaded.collectAsStateWithLifecycle()
            val shortcutRequest by resumeShortcut.collectAsStateWithLifecycle()
            val forceUpdateCheckNonce by updateCheckNonce.collectAsStateWithLifecycle()

            PenguinDSTheme(themeMode = config.themeMode) {
                if (!NativeEmulatorBridge.isAvailable) {
                    AlertDialog(
                        onDismissRequest = { finish() },
                        title = { Text(stringResource(R.string.unsupported_device_title)) },
                        text = { Text(stringResource(R.string.unsupported_device_message)) },
                        confirmButton = {
                            TextButton(
                                onClick = { finish() },
                                colors = ButtonDefaults.textButtonColors(
                                    contentColor = PenguinDSTheme.colors.accent,
                                ),
                            ) {
                                Text(stringResource(R.string.action_close))
                            }
                        },
                    )
                } else {
                    PenguinDSNavGraph(
                        settingsViewModel = settingsViewModel,
                        romListViewModel = romListViewModel,
                        resumeShortcut = shortcutRequest,
                        onResumeShortcutHandled = { resumeShortcut.value = null },
                    )
                    AutomaticUpdatePrompt(
                        isConfigLoaded = isConfigLoaded,
                        enabled = config.receiveUpdates,
                        viewModel = settingsViewModel,
                        forceCheckNonce = forceUpdateCheckNonce,
                    )
                }
            }
        }
    }

    override fun onStart() {
        super.onStart()
        DiagnosticsManager.recordEvent("lifecycle", "activity_start")
    }

    override fun onResume() {
        super.onResume()
        DiagnosticsManager.setAppPaused(false)
    }

    override fun onPause() {
        DiagnosticsManager.setAppPaused(true)
        super.onPause()
    }

    override fun onStop() {
        DiagnosticsManager.recordEvent("lifecycle", "activity_stop")
        super.onStop()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        resumeShortcut.value = LastPlayedRomShortcut.request(intent)
        if (intent.getBooleanExtra(UpdateNotifier.EXTRA_OPEN_UPDATES, false)) {
            updateCheckNonce.value += 1
        }
    }
}
