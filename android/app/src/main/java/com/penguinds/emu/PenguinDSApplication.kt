package com.penguinds.emu

import android.app.Application
import com.penguinds.emu.data.PenguinDSStorageDirectories
import com.penguinds.emu.diagnostics.DiagnosticsManager

class PenguinDSApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        PenguinDSStorageDirectories(this).ensureCreated()
        MicCaptureFallback.setContext(this)
        DiagnosticsManager.init(this)
    }
}
