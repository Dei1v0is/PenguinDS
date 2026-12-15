# Arquitectura de PenguinDS

Este documento describe las capas reales del proyecto y el recorrido de un frame. El motor de emulación vive en `core/engine/` y conserva el namespace `melonDS::`; la capa propia está en `core/`.

## Capas

| Capa | Ubicación | Responsabilidad |
|---|---|---|
| Aplicación Android | `android/app/src/main/java/com/penguinds/emu/` | UI Compose, navegación, biblioteca de ROMs, ajustes, controles y ciclo de vida de la actividad. |
| Puente JNI y plataforma | `android/app/src/main/cpp/` | Traduce llamadas Kotlin a C++, conecta el contexto EGL, presenta el frame y gestiona audio/micrófono. |
| Núcleo propio | `core/include/penguinds/Emulator.h`, `core/src/` | API portable: configuración, ROM, hilo de emulación, entrada, audio, savestates, `.sav` y métricas. |
| Motor | `core/engine/` | Emulación de DS/DSi derivada de melonDS (CPU, GPU, SPU, cartuchos, JIT, renderers). |

La app no incluye cabeceras del motor directamente: habla con `penguinds::Emulator`, y este con `melonDS::NDS`. `core/src/Platform.cpp` implementa las funciones que melonDS espera de la plataforma (archivos, hilos, logs, micrófono y stubs de multijugador).

## Flujo de un frame

1. `MainActivity` monta la navegación Compose. `EmulatorScreen` crea `GameLayout` (un `GLSurfaceView`) y los controles; `NativeBridge` carga `libpenguinds_android.so`.
2. `NativeBridge.init()` crea `penguinds::Emulator`, el renderer de presentación y los objetos de audio/micrófono. En Android se crea un contexto EGL secundario que comparte recursos con el contexto del `GLSurfaceView`.
3. `Emulator::LoadRom()` recibe la ROM desde el descriptor de archivo de Android y prepara el `.sav`; `Start()` lanza `Emulator::ThreadMain()`.
4. `ThreadMain()` fija la afinidad/prioridad del hilo, activa el renderer elegido y repite:
   - `ApplyInput()` vuelca los botones y el toque atómicos en la DS.
   - `melonDS::NDS::RunFrame()` ejecuta un frame.
   - El audio se recorta si el ring buffer se acumula.
   - Si el renderer es OpenGL, el motor entrega su textura compartida y un fence; si es software, `GetFramebuffers()` entrega las dos pantallas de 256×192.
   - `PaceFrame()` mantiene 59.8261 Hz (o el multiplicador de avance rápido).
5. `jni_bridge.cpp` presenta el frame: en OpenGL, `gl_renderer.cpp` dibuja la textura compartida y devuelve un fence de consumo al hilo de emulación; en software, `SubmitFrame()` sube las dos imágenes a una textura.
6. El callback de audio de Oboe llama a `Emulator::ReadAudio()`, que drena el `SPU` de melonDS. El micrófono sigue la ruta inversa: `MicInput` → `Emulator::ReadMicInput()` → `Platform::Mic_*`.

## Dónde vive cada responsabilidad

| Responsabilidad | Archivos principales |
|---|---|
| Pantallas y navegación | `MainActivity.kt`, `ui/navigation/PenguinDSNavGraph.kt`, `ui/romlist/`, `ui/settings/`, `ui/emulator/`, `ui/about/` |
| Biblioteca de ROMs y caché | `data/RomRepository.kt`, `data/RomCache.kt`, `data/NdsBannerParser.kt` |
| Preferencias persistentes | `data/AppPreferences.kt` (DataStore) |
| Guardados y savestates | `data/SaveCoordinator.kt`, `data/SavestateRepository.kt`, `core/src/Emulator.cpp` |
| Controles y pantalla táctil | `GameLayout.kt`, `ControlsView.kt`, `ui/emulator/input/`, `ui/emulator/layout/`, `jni_bridge.cpp` |
| Video | `gl_renderer.cpp`, `core/src/Emulator.cpp`, `core/engine/GPU_OpenGL.*`, `core/engine/GPU3D_OpenGL.cpp` |
| Audio y micrófono | `audio_oboe.cpp`, `core/src/Emulator.cpp`, `core/engine/SPU.cpp` |
| Archivos, hilos y logs del motor | `core/src/Platform.cpp` |
| Configuración del motor | `NativeBridge.kt`, `jni_bridge.cpp`, `core/src/Emulator.cpp`, `core/src/Emulator.h` |

## Build

- `android/app/src/main/cpp/CMakeLists.txt` compila `penguinds_android` (JNI, GLES, Oboe, layout de pantallas) y enlaza `penguinds_core`.
- `core/CMakeLists.txt` agrega `core/engine/` como subdirectorio, configura las opciones del motor y compila `penguinds_core`.
- El `CMakeLists.txt` de la raíz es opcional y solo sirve para compilar el runner headless en PC (`PENGUINDS_BUILD_TESTS`).

El motor mantiene los avisos de copyright de melonDS y la GPLv3 en `core/engine/LICENSE`. Los cambios propios sobre el motor se documentan en `ORIGEN.md`.
