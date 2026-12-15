# PenguinDS

Emulador de Nintendo DS para Android, simple, rápido y optimizado para gama baja (`arm64-v8a`).

> PenguinDS está basado en [melonDS](https://github.com/melonDS-emu/melonDS) y [melonDS Android](https://github.com/rafaelvcaetano/melonDS-android), licenciados bajo GPLv3.
> Código fuente de PenguinDS: [carpeta `core/`](core/) y [carpeta `android/`](android/) (raíz del repositorio) · Texto completo de la licencia: [LICENSE](LICENSE) ([GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html)) · Avisos: [NOTICE.md](NOTICE.md).

## Características principales

- **Interfaz Material 3 en Jetpack Compose** con identidad azul PenguinDS (modo claro, oscuro y sistema; interfaz completamente en español).
- **Biblioteca de ROMs**: escaneo en segundo plano por SAF (`ACTION_OPEN_DOCUMENT_TREE`), lectura rápida de título e ícono 32×32 desde el banner `.nds`, búsqueda en vivo, orden A–Z / Z–A y caché en disco + memoria para arranque instantáneo.
- **Emulación optimizada**: JIT ARM64 + FastMemory, `SoftRenderer` con render 3D por hilos, presentación OpenGL ES 3.0 con filtro Nearest/Lineal, audio Oboe de baja latencia y micrófono configurable (silencio, ruido blanco o micrófono del dispositivo).
- **Menú de pausa y estados**: 5 ranuras de savestates por juego con miniatura y fecha, ajustes rápidos en vivo, reinicio y volcado automático + forzado de `.sav` al pausar, pasar a segundo plano y salir.
- **Configuración completa con DataStore**: General, ROMs, Archivos de guardado (incluida opción *Usar carpeta de la ROM*), Sistema (firmware, BIOS/firmware personalizado opcional aportado por el usuario, JIT, RTC), Video (perfiles rápidos), Audio y Entrada (diseño/escala/opacidad táctil, háptica y mapeo de teclas físicas).

## Estructura

```
SNODS/
├── core/                      # C++17 portable (sin Android): capa propia sobre melonDS
│   ├── include/snods/Emulator.h   API: ROMs, firmware, RTC, savestates, entrada, audio, mic
│   ├── src/Emulator.cpp           hilo de emulación, JIT, SoftRenderer, savestates y guardado
│   ├── src/Platform.cpp           implementa melonDS::Platform (archivos, hilos, logs, mic)
│   └── tests/headless_main.cpp    runner headless para pruebas en PC (Linux/WSL)
├── android/                   # Proyecto Android Studio (Compose + Material 3 + DataStore + R8)
│   └── app/src/main/
│       ├── cpp/                   jni_bridge.cpp, gl_renderer.cpp (GLES 3.0), audio_oboe.cpp
│       └── java/com/snods/emu/    UI Compose (romlist, settings, emulator, about, theme) + JNI
├── third_party/melonDS/       # submódulo git upstream (sin modificar)
├── scripts/setup.ps1          # prepara git + submódulo + licencia
└── docs/ROADMAP.md            # hoja de ruta técnica
```

## Primeros pasos (Windows)

1. Instala **Git para Windows** y **Android Studio**.
2. En PowerShell, dentro de la carpeta del proyecto:
   ```powershell
   powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
   ```
   Esto descarga `melonDS` en `third_party/melonDS`.
3. Abre la carpeta **`android`** en Android Studio (`File > Open`) y sincroniza Gradle.
4. En *Settings > Languages & Frameworks > Android SDK > SDK Tools* instala **NDK (Side by side)** y **CMake 3.22.1**.
5. Conecta un dispositivo ARM64 real (Depuración USB) y pulsa **Run** (`debug` o `release` con R8 y resource shrinking).
6. En **PenguinDS**, pulsa **ESTABLECER DIRECTORIO DE LA ROM** para elegir la carpeta con tus archivos `.nds`.

No se incluyen ROMs, BIOS ni firmware propietarios en el repositorio; por defecto se usan FreeBIOS y el firmware libre generado de `melonDS`.

## Probar el núcleo en PC (Linux o WSL, opcional)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target snods_headless
./build/core/penguinds_headless                 # consola sin cartucho, 120 frames
./build/core/penguinds_headless juego.nds 600   # tu ROM, 600 frames, guarda frame_last.ppm
```
