# PenguinDS R8 / ProGuard keep rules

# Native JNI bridge called from Java/Kotlin and referenced by symbol name in libpenguinds_android.so
-keep class com.penguinds.emu.NativeBridge {
    native <methods>;
}
-keepclassmembers class com.penguinds.emu.NativeBridge {
    *;
}

# Render target looked up by name from JNI; keep the callback names stable in release builds.
-keep class com.penguinds.emu.GameLayout {
    public void requestRender();
    public int[] captureScreenshotSync();
    public void onScreenshotCaptured(int[]);
}
