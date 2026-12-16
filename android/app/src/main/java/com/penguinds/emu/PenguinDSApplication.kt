package com.penguinds.emu

import android.app.Application
import com.penguinds.emu.data.PenguinDSStorageDirectories

class PenguinDSApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        PenguinDSStorageDirectories(this).ensureCreated()
    }
}
