# Third-party notices

PenguinDS is distributed under the GNU GPL v3 (see `LICENSE`). This file lists the third-party code that is incorporated into, or required by, PenguinDS, with its license and origin. Record any new dependency here before integrating it.

## melonDS (emulation engine, incorporated in `core/engine/`)

- Project: https://github.com/melonDS-emu/melonDS
- License: GNU GPL-3.0-or-later (full text in `core/engine/LICENSE`)
- Base upstream commit: `068ef39083b4983819ee4ee25c748ff4be59f049` (`1.1-86-g068ef390`, committed 2026-12-10; latest stable release at the time: 1.1)
- Import commit: `c60ece7` (clean upstream base, imported 2026-12-15)
- Local modifications commit: `ae1f006`
- Location: `core/engine/`. Source files were imported from the upstream `src/` tree at the base commit.
- Import scope: all of upstream `src/` except `src/frontend/`. No file from `src/frontend/` is included. The `GPU3D_OpenGL` renderer and its shaders were imported at the same base commit and ported to Android OpenGL ES 3.0 (`#version 300 es`) with an offscreen EGL context and double-buffered PBO readback; `SoftRenderer3D` remains as automatic fallback.
- Usage: emulation core, JIT, OpenGL ES 3.0 hardware 3D renderer, software 2D/3D renderer, audio/SPU, savestates and cartridge handling.
- Copyright and license notices that exist upstream are retained unchanged, including in the files that PenguinDS later modifies. No notice was removed; some upstream files (build files, generated data, shaders and bundled libraries) never had a per-file header upstream.
- Locally modified files (each keeps its upstream header where present and carries a dated `Modified by PenguinDS` marker):
  - `core/engine/GPU3D_Soft.h`: reciprocal-based linear interpolation fast path, with an integer-division fallback. A performance benefit has not yet been demonstrated by a comparable A/B run.
  - 2026-12-15: `core/engine/GPU.h`, `core/engine/GPU_Soft.cpp`, `core/engine/GPU3D_Soft.cpp` and `core/engine/GPU3D_Soft.h` add a runtime switch for the software rasterizer's edge-marking pass. It is enabled by default to preserve the prior output; performance benefit is pending device testing.
  - 2026-12-15: `core/engine/GPU.h` and `core/engine/GPU_Soft.cpp` add runtime frame skipping. Configurable turbo-button pulses were subsequently removed.
  - 2026-12-29: `core/engine/PlatformOGL.h`, `core/engine/OpenGLSupport.{h,cpp}`, `core/engine/GPU3D_TexcacheOpenGL.{h,cpp}`, `core/engine/GPU3D_OpenGL.{h,cpp}` and `core/engine/OpenGL_shaders/3D*.h` import upstream melonDS GPL-3.0 3D OpenGL rendering and port it to OpenGL ES 3.0 (`EGL` offscreen pbuffer, `glColorMaski` runtime fallback, async PBO readback with ARM64 NEON RGBA8→RGB6A5 conversion). `core/engine/GPU.h`, `core/engine/GPU_Soft.{h,cpp}` wire it as a selectable backend with automatic fallback to `SoftRenderer3D`.
- Complete provenance and history of local changes are tracked in the project's Git history.
- PenguinDS code that integrates the engine: `core/src/Emulator.cpp`, `core/src/Platform.cpp` and `core/include/penguinds/Emulator.h`.

## Libraries bundled inside the engine

The melonDS source tree bundles third-party libraries that keep their own licenses. Their license files and headers are retained in `core/engine/`.

| Library | Path in `core/engine/` | License |
|---------|------------------------|---------|
| teakra | `teakra/` | MIT |
| xxHash | `xxhash/` | BSD-2-Clause |
| tiny-AES-c | `tiny-AES-c/` | Unlicense (public domain) |
| FatFs | `fatfs/` | FatFs License (BSD-style, 1-clause) |
| SHA-1 (Steve Reid) | `sha1/` | Public domain |
| Dolphin Emulator CPU helpers | `dolphin/` | GPL-2.0-or-later |
| Blip_Buffer | `blip-buf/` | LGPL-2.1-or-later |

## melonDS Android and melonDS Android Lib

- Projects: https://github.com/rafaelvcaetano/melonDS-android and https://github.com/rafaelvcaetano/melonDS-android-lib
- License: GNU GPL-3.0 (upstream LICENSE files)
- Reference commits: `909647ba95ce903797e0112fedae570732bfd9cc` and `240e514e9978a1bd3c9c50e00230075f5bf85072` (consulted 2026-11-20)
- Usage: architectural reference only; no source copied or included.
- If code from these projects is ever incorporated, move it to its own entry listing the files, the source commit and the license.

## P2P wireless multiplayer (`core/third_party/p2p_wifi/` and `core/third_party/enet/`)

- **ENet 1.3.18** (`core/third_party/enet/`)
  - License: MIT (see `core/third_party/enet/LICENSE` where present / upstream http://enet.bespin.org/)
  - Usage: reliable/unreliable UDP transport for peer-to-peer local multiplayer rooms (ports 7063/7064).
- **Wireless Manager HLE & LAN transport** (`core/third_party/p2p_wifi/`: `LAN.*`, `MPInterface.h`, `WMService.*`, `WMServiceTrace.h`, `infra_stack.*`, `tls_probe.h`)
  - License: GNU GPL-3.0-or-later (see `core/third_party/p2p_wifi/LICENSE`)
  - Provenance: adapted from melonDS / WatermelonDS via `manu5429/NucleoDual64-Android` (https://github.com/manu5429/NucleoDual64-Android).
  - Usage: instance-free peer-to-peer DS local wireless and Download Play over Wi-Fi LAN, Hotspot, ZeroTier, or interface-bound Wi-Fi Direct.
  - PenguinDS adapter files: `core/third_party/p2p_wifi/wm_console.h`, `core/include/penguinds/P2PMultiplayer.h`, `core/src/P2PMultiplayer.cpp`.

## Other projects consulted (no code included)

- WatermelonDS (https://github.com/SapphireRhodonite/WatermelonDS): GNU GPL-3.0. Renderer research only in earlier phases; P2P Wi-Fi stack listed above.
- NooDS (https://github.com/Hydr8gon/NooDS): GNU GPL-3.0. Software renderer research only; no source copied or included.

## Android and native dependencies

Versions verified against `android/app/build.gradle.kts`, `android/build.gradle.kts`, `android/gradle/wrapper/gradle-wrapper.properties` and the CMake files.

| Dependency | Version | Use | License |
|------------|---------|-----|---------|
| AndroidX Core KTX | 1.13.1 | Android compatibility | Apache-2.0 |
| AndroidX Core Splashscreen | 1.2.0 | Startup screen | Apache-2.0 |
| AndroidX Activity | 1.9.3 (`activity-ktx`), 1.10.1 (`activity-compose`) | Activity/Compose integration | Apache-2.0 |
| AndroidX AppCompat | 1.7.1 | Compatibility | Apache-2.0 |
| Jetpack Compose BOM | 2025.08.00 | Compose UI, Material 3, icons and tooling preview | Apache-2.0 |
| AndroidX Lifecycle | 2.9.2 (`viewmodel-compose`, `runtime-compose`) | Lifecycle-aware state | Apache-2.0 |
| AndroidX Navigation Compose | 2.9.3 | In-app navigation | Apache-2.0 |
| AndroidX DataStore Preferences | 1.1.7 | Settings storage | Apache-2.0 |
| AndroidX DocumentFile | 1.1.0 | SAF document access | Apache-2.0 |
| AndroidX Window | 1.5.1 | Window/layout support | Apache-2.0 |
| Kotlin standard library | 2.2.10 | Kotlin runtime shipped in the APK | Apache-2.0 |
| Oboe (Google) | 1.9.0 | Low-latency audio and microphone (`audio_oboe.cpp`) | Apache-2.0 |

System NDK libraries linked by the Android target (`EGL`, `GLESv3`, `android`, `dl`, `log`) are part of the Android OS/NDK toolchain and introduce no additional third-party dependency.

Transitive AndroidX, Jetpack and Kotlin Coroutines artifacts shipped by these dependencies use Apache-2.0 as well.

The debug and test variants add these non-shipping dependencies:

| Dependency | Version | Use | License |
|------------|---------|-----|---------|
| JUnit | 4.13.2 | Unit tests | EPL-1.0 |
| Robolectric | 4.18.1 | Android unit tests | MIT |
| Roborazzi | 1.81.0 | Screenshot tests | Apache-2.0 |
| AndroidX Test Ext JUnit | 1.3.0 | Instrumentation tests | Apache-2.0 |
| AndroidX Test Runner | 1.7.0 | Instrumentation tests | Apache-2.0 |
| Compose UI Test JUnit4 | 2025.08.00 (BOM) | Compose tests | Apache-2.0 |

Build tooling (Android Gradle Plugin 9.5.3, Kotlin 2.2.10, Gradle 9.6.0, SDK CMake 3.22.1 and the bundled Ninja) is used to produce the app but is not distributed inside the APK. AGP, Kotlin, Gradle and Ninja are Apache-2.0; CMake is BSD-3-Clause.

## Access from the app

The Android build bundles this document as an asset (`THIRD_PARTY_NOTICES.md`) and the GPLv3 text as `res/raw/gplv3_license.txt`. The About screen links "Source code and license" to https://github.com/Dei1v0is/PenguinDS and "Third-party notices" to https://github.com/Dei1v0is/PenguinDS/blob/main/THIRD_PARTY_NOTICES.md. If those URLs are cleared from the resources, it opens the bundled copies instead.

## Not distributed

No Nintendo ROM, BIOS or firmware, and no proprietary emulator core, is distributed with PenguinDS.
