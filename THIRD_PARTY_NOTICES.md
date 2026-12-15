# Third-party notices

PenguinDS is distributed under the GNU GPL v3 (see `LICENSE`). This file lists the third-party code that is incorporated into, or required by, PenguinDS, with its license and origin. Record any new dependency here before integrating it.

## melonDS (emulation engine, incorporated in `core/engine/`)

- Project: https://github.com/melonDS-emu/melonDS
- License: GNU GPL-3.0-or-later (full text in `core/engine/LICENSE`)
- Base upstream commit: `068ef39083b4983819ee4ee25c748ff4be59f049` (`1.1-86-g068ef390`, committed 2026-12-10; latest stable release at the time: 1.1)
- Location: `core/engine/`. Source files were imported from the upstream `src/` tree at the base commit. Desktop frontends were not imported. [COMPLETAR: list any files kept from upstream `src/frontend/` and why, or write "none"]
- Usage: emulation core, JIT, software renderer, audio/SPU, savestates and cartridge handling.
- The original copyright and license notices are retained in every imported file, including the files that PenguinDS later modifies.
- Locally modified files (each keeps the upstream copyright and carries a modification marker):
  - `core/engine/GPU3D_Soft.h`: reciprocal-based linear interpolation fast path, with an integer-division fallback. Arithmetic equivalence is documented in `docs/ANALISIS_RENDIMIENTO.md`, section 18. A performance benefit has not yet been demonstrated by a comparable A/B run.
  - `core/engine/frontend/glad/glad.h`: removed an unused renderer-related loader typedef. [COMPLETAR: confirm this file is still part of the engine; if it was not imported, delete this entry]
- Complete provenance and history: `docs/ORIGEN.md`.
- PenguinDS code that integrates the engine: `core/src/Emulator.cpp`, `core/src/Platform.cpp` and `core/include/penguinds/Emulator.h`.

## Libraries bundled inside the engine

The melonDS source tree bundles third-party libraries that keep their own licenses. Their license files and headers are retained in `core/engine/`.

| Library | Path in `core/engine/` | License |
|---------|------------------------|---------|
| [COMPLETAR: one row per bundled library found in the import] | | |

## melonDS Android and melonDS Android Lib

- Projects: https://github.com/rafaelvcaetano/melonDS-android and https://github.com/rafaelvcaetano/melonDS-android-lib
- License: GNU GPL-3.0 (upstream LICENSE files)
- Reference commits: `909647ba95ce903797e0112fedae570732bfd9cc` and `240e514e9978a1bd3c9c50e00230075f5bf85072` (consulted 2026-11-20)
- Usage: architectural reference only; no source copied or included.
- If code from these projects is ever incorporated, move it to its own entry listing the files, the source commit and the license.

## Android and native dependencies

[COMPLETAR: verify against `android/app/build.gradle*` and the CMake files, and list each dependency with its exact version and license. Expected entries, to be confirmed:]

| Dependency | Use | License |
|------------|-----|---------|
| Oboe (Google) | Low-latency audio (`audio_oboe.cpp`) | Apache-2.0 |
| AndroidX / Jetpack Compose, Material 3 | User interface | Apache-2.0 |
| AndroidX DataStore | Settings storage | Apache-2.0 |

## Not distributed

No Nintendo ROM, BIOS or firmware, and no proprietary emulator core, is distributed with PenguinDS.
