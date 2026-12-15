// Versiones conservadoras. Si Android Studio sugiere actualizar AGP/Kotlin,
// usa "Tools > AGP Upgrade Assistant".
plugins {
    id("com.android.application") version "9.5.3" apply false
    id("org.jetbrains.kotlin.android") version "2.2.10" apply false
    id("org.jetbrains.kotlin.plugin.compose") version "2.2.10" apply false
    id("io.github.takahirom.roborazzi") version "1.81.0" apply false
}
