# PenguinDS R8 / ProGuard keep rules

# Native JNI bridge called from Java/Kotlin and referenced by symbol name in libpenguinds_android.so
-keep class com.penguinds.emu.NativeBridge {
    native <methods>;
}
-keepclassmembers class com.penguinds.emu.NativeBridge {
    *;
}

# Render target looked up via JNI FindClass("com/penguinds/emu/GameLayout") & GetMethodID("requestRender", "()V")
-keep class com.penguinds.emu.GameLayout {
    public void requestRender();
}
