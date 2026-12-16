package com.penguinds.emu

import android.content.Context
import android.content.Intent
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.drawable.Icon
import android.os.Build
import com.penguinds.emu.data.RomEntry

data class ResumeRomRequest(
    val uri: String,
    val fileName: String,
)

internal object LastPlayedRomShortcut {
    const val ACTION = "com.penguinds.emu.action.RESUME_LAST_ROM"
    const val EXTRA_ROM_URI = "com.penguinds.emu.extra.ROM_URI"
    const val EXTRA_ROM_NAME = "com.penguinds.emu.extra.ROM_NAME"
    private const val ID = "resume_last_rom"

    fun publish(context: Context, rom: RomEntry) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.N_MR1) return
        val manager = context.getSystemService(ShortcutManager::class.java) ?: return
        val intent = Intent(context, MainActivity::class.java)
            .setAction(ACTION)
            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(EXTRA_ROM_URI, rom.uriString)
            .putExtra(EXTRA_ROM_NAME, rom.fileName)
        val shortTitle = rom.title.take(30)
        val shortcut = ShortcutInfo.Builder(context, ID)
            .setShortLabel(context.getString(R.string.shortcut_resume_short_label))
            .setLongLabel(context.getString(R.string.shortcut_resume_long_label, shortTitle))
            .setIcon(Icon.createWithResource(context, R.mipmap.ic_launcher))
            .setIntent(intent)
            .build()
        manager.dynamicShortcuts = listOf(shortcut)
    }

    fun request(intent: Intent?): ResumeRomRequest? {
        if (intent?.action != ACTION) return null
        val uri = intent.getStringExtra(EXTRA_ROM_URI)?.takeIf(String::isNotBlank) ?: return null
        val name = intent.getStringExtra(EXTRA_ROM_NAME)?.takeIf(String::isNotBlank) ?: return null
        return ResumeRomRequest(uri, name)
    }
}
