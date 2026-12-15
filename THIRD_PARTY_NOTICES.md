# Third-party notices

## melonDS

- Project: https://github.com/melonDS-emu/melonDS
- License: GNU GPL-3.0-or-later (see `third_party/melonDS/LICENSE`)
- Integrated commit: `068ef39083b4983819ee4ee25c748ff4be59f049`
- Location: `third_party/melonDS`
- Usage: emulation core, JIT, software renderer, audio/SPU, savestates and cartridge handling.
- Locally modified upstream files:
  - `third_party/melonDS/src/GPU3D_Soft.h` (reciprocal-based linear interpolation fast path; modification marker and upstream copyright retained). See `docs/ANALISIS_RENDIMIENTO.md`, section 18. Performance benefit is not yet demonstrated by a comparable A/B run.
  - `third_party/melonDS/src/frontend/glad/glad.h` (removed an unused renderer-related loader typedef; upstream copyright retained).
- PenguinDS integration code: `core/src/Emulator.cpp`, `core/src/Platform.cpp` and `core/include/snods/Emulator.h`.

## melonDS-android and melonDS-android-lib

- Projects: https://github.com/rafaelvcaetano/melonDS-android and https://github.com/rafaelvcaetano/melonDS-android-lib
- License: GNU GPL-3.0 (upstream LICENSE files)
- Reference commits: `909647ba95ce903797e0112fedae570732bfd9cc` and `240e514e9978a1bd3c9c50e00230075f5bf85072`
- Usage: architectural reference only; no source copied or included.

## WatermelonDS

- Project: https://github.com/SapphireRhodonite/WatermelonDS
- License: GNU GPL-3.0 (`LICENSE` in the public source repository)
- Usage: renderer and stability research only; no source copied, binary used, or code decompiled.

## NooDS

- Project: https://github.com/Hydr8gon/NooDS
- License: GNU GPL-3.0 (`LICENSE` in the public source repository)
- Usage: software renderer research only; no source copied or included.

## Dependencies

No dependency was added as a result of the repository study. Keep the license and corresponding source of each existing or future Android/native dependency in the source distribution; record any new dependency here before integrating it. No proprietary emulator core, Nintendo ROM, BIOS or firmware is distributed.
