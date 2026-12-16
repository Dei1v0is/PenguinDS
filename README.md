# PenguinDS

Emulador de Nintendo DS para Android, simple, rápido y optimizado para gama baja (`arm64-v8a`).

> PenguinDS es un proyecto independiente, sin relación oficial con Nintendo ni con melonDS. Su motor de emulación (`core/engine/`) se deriva de [melonDS](https://github.com/melonDS-emu/melonDS) y conserva sus avisos de copyright y su licencia, **GNU GPL v3 o posterior**.
> Código fuente: [`core/`](core/) y [`android/`](android/) · Licencia: [LICENSE](LICENSE) ([GNU GPLv3](https://www.gnu.org/licenses/gpl-3.0.html)) · Avisos: [NOTICE.md](NOTICE.md) · Terceros: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) · Origen del motor: [docs/ORIGEN.md](docs/ORIGEN.md).

## Características principales

- **Interfaz Material 3 en Jetpack Compose** con identidad azul PenguinDS (modo claro, oscuro y sistema; interfaz completamente en español).
- **Biblioteca de ROMs**: escaneo en segundo plano por SAF (`ACTION_OPEN_DOCUMENT_TREE`), lectura rápida de título e ícono 32×32 desde el banner `.nds`, búsqueda en vivo, orden A–Z / Z–A y caché en disco + memoria para arranque instantáneo.
- **Emulación optimizada**: JIT ARM64 + FastMemory, `SoftRenderer` con render 3D por hilos y opción para omitir el marcado de bordes 3D, presentación OpenGL ES 3.0 con filtro Nearest/Lineal, audio Oboe de baja latencia y micrófono configurable (silencio, ruido blanco o micrófono del dispositivo).
- **Menú de pausa y estados**: 5 ranuras de savestates por juego con miniatura y fecha, ajustes rápidos en vivo, reinicio y volcado automático + forzado de `.sav` al pausar, pasar a segundo plano y salir.
- **Configuración completa con DataStore**: General, ROMs, Archivos de guardado (incluida opción *Usar carpeta de la ROM*), Sistema (firmware, BIOS/firmware personalizado opcional aportado por el usuario, JIT, RTC), Video (filtro, omisión de fotogramas, marcado de bordes y diagnóstico), Audio y Entrada (diseño/escala/opacidad táctil, háptica y mapeo de teclas físicas).

## Estructura

```
PenguinDS/
├── android/                           # Proyecto Android Studio (Compose + Material 3 + DataStore + R8)
│   └── app/src/main/
│       ├── cpp/                       # jni_bridge.cpp, gl_renderer.cpp (GLES 3.0), audio_oboe.cpp
│       └── java/com/penguinds/emu/    # UI Compose (romlist, settings, emulator, about, theme) + JNI
├── core/                              # C++17 portable (sin Android)
│   ├── engine/                        # Motor de emulación derivado de melonDS (GPLv3+), con su LICENSE y avisos originales
│   ├── include/penguinds/Emulator.h   # API: ROMs, firmware, RTC, savestates, entrada, audio, mic
│   ├── src/Emulator.cpp               # hilo de emulación, JIT, SoftRenderer, savestates y guardado
│   ├── src/Platform.cpp               # implementa melonDS::Platform (archivos, hilos, logs, mic)
│   └── tests/headless_main.cpp        # runner headless para pruebas en PC (Linux/WSL)
├── docs/
│   ├── ARQUITECTURA.md                # capas, flujo de un frame y responsabilidades
│   ├── ORIGEN.md                      # procedencia del motor, commit base y cambios locales
│   ├── ANALISIS_RENDIMIENTO.md
│   ├── RENDIMIENTO.md
│   ├── ESTUDIO_RESOLUCION_3D.md
│   ├── CATALOGO_ESCENAS.md
│   ├── ESTUDIO_REPOSITORIOS.md
│   ├── MATRIZ_RENDERERS.md
│   └── ROADMAP.md                     # hoja de ruta técnica
├── scripts/
├── LICENSE
├── NOTICE.md
└── THIRD_PARTY_NOTICES.md
```

El namespace `melonDS::` se mantiene por ahora en el motor y en `Platform.cpp`; renombrarlo es una tarea planificada aparte.

## Primeros pasos (Windows)

1. Instala **Git para Windows** y **Android Studio**.
2. Clona el repositorio. No se necesitan submódulos: el motor ya está en `core/engine/`.
   ```powershell
   git clone https://github.com/Dei1v0is/PenguinDS.git
   cd PenguinDS
   ```
3. Abre la carpeta **`android`** en Android Studio (`File > Open`) y sincroniza Gradle.
4. En *Settings > Languages & Frameworks > Android SDK > SDK Tools* instala **NDK (Side by side)** y **CMake 3.22.1**.
5. Conecta un dispositivo ARM64 real (Depuración USB) y pulsa **Run** (`debug` o `release` con R8 y resource shrinking). El APK se genera como `android/app/build/outputs/apk/release/PenguinDS-<versión>-arm64-v8a.apk`.
6. En **PenguinDS**, pulsa **ESTABLECER DIRECTORIO DE LA ROM** para elegir la carpeta con tus archivos `.nds`.

No se incluyen ROMs, BIOS ni firmware propietarios en el repositorio; por defecto se usan FreeBIOS y el firmware libre generado que trae el motor.

## Probar el núcleo en PC (Linux o WSL, opcional)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target penguinds_headless
./build/core/penguinds_headless                 # consola sin cartucho, 120 frames
./build/core/penguinds_headless juego.nds 600   # tu ROM, 600 frames, guarda frame_last.ppm
```

## Licencia y origen

PenguinDS se distribuye bajo **GNU GPL v3**. El motor de emulación es una obra derivada de melonDS (GPL-3.0-or-later); sus avisos de copyright se conservan en cada archivo. Los detalles de procedencia, el commit base y los archivos modificados están en [docs/ORIGEN.md](docs/ORIGEN.md). Si distribuyes un APK, debes ofrecer el código fuente completo de esa versión (ver [NOTICE.md](NOTICE.md)).
