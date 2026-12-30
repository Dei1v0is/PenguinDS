import com.android.build.api.variant.FilterConfiguration

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
    id("io.github.takahirom.roborazzi")
}

// Los documentos legales del repositorio se empaquetan como assets para que la
// pantalla "Acerca de" pueda mostrarlos aunque el repositorio aún no tenga URL pública.
val legalDocumentsDir = layout.buildDirectory.dir("generated/legalDocuments").get().asFile

val syncLegalDocuments = tasks.register<Copy>("syncLegalDocuments") {
    from(rootProject.projectDir.parentFile) {
        include("THIRD_PARTY_NOTICES.md")
    }
    into(legalDocumentsDir)
}

android {
    namespace = "com.penguinds.emu"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.penguinds.app"
        minSdk = 26          // Android 8.0+: cubre casi toda la gama baja actual
        targetSdk = 35
        versionCode = 10
        versionName = "0.1.8"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        ndk {
            // APK universal: arm64-v8a (con JIT ARM64) y armeabi-v7a (interprete 32 bits).
            abiFilters.clear()
            abiFilters += listOf("arm64-v8a", "armeabi-v7a")
        }

        externalNativeBuild {
            cmake {
                cppFlags += "-std=c++17"
                arguments += listOf(
                    "-DCMAKE_BUILD_TYPE=Release",
                    "-DPENGUINDS_ENABLE_JIT=ON",
                    "-DANDROID_STL=c++_shared",   // requerido por Oboe
                    "-DANDROID_ARM_NEON=TRUE"
                )
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildFeatures {
        compose = true
        prefab = true         // Oboe se distribuye como paquete "prefab"
    }

    buildTypes {
        release {
            isDebuggable = false
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro"
            )
            // Para probar el release rapido sin crear un keystore propio:
            signingConfig = signingConfigs.getByName("debug")
        }
        create("benchmark") {
            initWith(getByName("release"))
            isDebuggable = false
            isMinifyEnabled = false
            isShrinkResources = false
            signingConfig = signingConfigs.getByName("debug")
            matchingFallbacks += listOf("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }

    testOptions {
        unitTests {
            isIncludeAndroidResources = true
        }
    }

    sourceSets {
        getByName("main").assets.srcDir(legalDocumentsDir)
    }
}

// Genera el APK con nombre de distribución: PenguinDS-<version>-<abi>.apk
androidComponents {
    onVariants { variant ->
        val configuredAbis = android.defaultConfig.ndk.abiFilters
        val defaultAbi = if (configuredAbis.size == 1) configuredAbis.first() else "universal"
        variant.outputs.forEach { output ->
            val splitAbi = output.filters
                .firstOrNull { it.filterType == FilterConfiguration.FilterType.ABI }
                ?.identifier
            output.outputFileName.set(
                output.versionName.map { version ->
                    "PenguinDS-$version-${splitAbi ?: defaultAbi}.apk"
                }
            )
        }
    }
}

tasks.named("preBuild") {
    dependsOn(syncLegalDocuments)
}

roborazzi {
    outputDir.set(file("src/test/snapshots/images"))
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2025.08.00")
    implementation(composeBom)

    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.core:core-splashscreen:1.2.0")
    implementation("androidx.activity:activity-ktx:1.9.3")
    implementation("androidx.activity:activity-compose:1.10.1")
    implementation("androidx.appcompat:appcompat:1.7.1")

    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-graphics")
    implementation("androidx.compose.ui:ui-tooling-preview")
    debugImplementation("androidx.compose.ui:ui-tooling")
    debugImplementation("androidx.compose.ui:ui-test-manifest")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")

    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.9.2")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.9.2")
    implementation("androidx.navigation:navigation-compose:2.9.3")

    implementation("androidx.datastore:datastore-preferences:1.1.7")
    implementation("androidx.documentfile:documentfile:1.1.0")
    implementation("androidx.window:window:1.5.1")

    implementation("com.google.oboe:oboe:1.9.0")

    testImplementation("junit:junit:4.13.2")
    testImplementation(composeBom)
    testImplementation("androidx.compose.ui:ui-test-junit4")
    testImplementation("androidx.test.ext:junit:1.3.0")
    androidTestImplementation("androidx.test.ext:junit:1.3.0")
    androidTestImplementation("androidx.test:runner:1.7.0")
    testImplementation("org.robolectric:robolectric:4.18.1")
    testImplementation("io.github.takahirom.roborazzi:roborazzi:1.81.0")
    testImplementation("io.github.takahirom.roborazzi:roborazzi-compose:1.81.0")
    testImplementation("io.github.takahirom.roborazzi:roborazzi-junit-rule:1.81.0")
}
