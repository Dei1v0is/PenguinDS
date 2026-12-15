# snoDS R8 / ProGuard keep rules

# Native JNI bridge called from Java/Kotlin and referenced by symbol name in libsnods_android.so
-keep class com.snods.emu.NativeBridge {
    native <methods>;
}
-keepclassmembers class com.snods.emu.NativeBridge {
    *;
}

# Render target looked up via JNI FindClass("com/snods/emu/GameLayout") & GetMethodID("requestRender", "()V")
-keep class com.snods.emu.GameLayout {
    public void requestRender();
}
