<p align="center">
  <img src="app_icon.png" alt="PenguinDS" width="128" height="128" />
</p>

<h1 align="center">PenguinDS</h1>

<p align="center">
  Emulador de Nintendo DS y DSi para Android.<br>
  Motor en C++17 con JIT ARM64, intérprete ARM/Thumb acelerado, renderizado OpenGL ES 3.0 y audio Oboe.<br>
  Interfaz Material 3 en Jetpack Compose.
</p>

<p align="center">
  <a href="https://github.com/Dei1v0is/PenguinDS/releases">
    <img src="https://img.shields.io/github/downloads/Dei1v0is/PenguinDS/total?style=flat-square&color=0057D9&label=descargas" alt="Descargas" />
  </a>
  <img src="https://img.shields.io/badge/Android-8.0%2B%20(API%2026)-12874A?style=flat-square&logo=android&logoColor=white" alt="Android 8.0+" />
  <img src="https://img.shields.io/badge/ABI-arm64--v8a%20%7C%20armeabi--v7a-4F46E5?style=flat-square&logo=arm&logoColor=white" alt="arm64-v8a y armeabi-v7a" />
  <img src="https://img.shields.io/badge/OpenGL%20ES-3.0-0E7490?style=flat-square&logo=opengl&logoColor=white" alt="OpenGL ES 3.0" />
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/Licencia-GPLv3-24292E?style=flat-square&logo=gnu&logoColor=white" alt="GNU GPL v3" />
  </a>
</p>

<p align="center">
  <a href="https://github.com/Dei1v0is/PenguinDS/releases/latest">
    <img src="https://img.shields.io/badge/Descargar-APK%20universal-0057D9?style=for-the-badge&logo=android&logoColor=white" alt="Descargar APK universal" />
  </a>
  <a href="https://ko-fi.com/dei1v0is">
    <img src="https://img.shields.io/badge/Ko--fi-Apoyar%20el%20proyecto-C93434?style=for-the-badge&logo=ko-fi&logoColor=white" alt="Apoyar en Ko-fi" />
  </a>
</p>

<p align="center">
  <a href="#descarga">Descarga</a> ·
  <a href="#requisitos-mínimos">Requisitos</a> ·
  <a href="#características">Características</a> ·
  <a href="#compilación">Compilación</a> ·
  <a href="#estructura-del-proyecto">Estructura</a> ·
  <a href="#licencia-y-avisos">Licencia</a>
</p>

PenguinDS es un proyecto independiente, sin afiliación con Nintendo ni con melonDS. El motor de emulación (`core/engine/`) está basado en [melonDS](https://github.com/melonDS-emu/melonDS) y conserva sus avisos de copyright originales bajo GPLv3 o posterior. La aplicación no incluye ROMs, BIOS ni firmware propietarios.

## Descarga

El APK universal funciona en `arm64-v8a` y `armeabi-v7a`. Puedes descargarlo desde [Releases](https://github.com/Dei1v0is/PenguinDS/releases/latest); el historial completo está en [Todas las versiones](https://github.com/Dei1v0is/PenguinDS/releases).

- **64 bits (`arm64-v8a`)**: recompilador ARM64 JIT con FastMemory y rutas ARM NEON.
- **32 bits (`armeabi-v7a`)**: intérprete ARM/Thumb optimizado con bucles directos y ARM NEON.

## Requisitos mínimos

| Componente | Mínimo | Recomendado |
| :--- | :--- | :--- |
| **Sistema operativo** | Android 8.0 Oreo (API 26) | Android 10 o superior (API 29+) |
| **Arquitectura** | `armeabi-v7a` (ARMv7-A de 32 bits con NEON) | `arm64-v8a` (ARMv8-A/AArch64; habilita JIT ARM64 + FastMemory) |
| **Procesador** | 4 núcleos ARMv7-A o superior (Cortex-A7 / A9 / A15 / A17, o Cortex-A53 en modo 32 bits). Ejemplos: Snapdragon 400/410/425, Exynos 4/5, MediaTek MT6580/MT6735 | 4 o más núcleos ARMv8-A de 64 bits (Cortex-A55 / A76 / A77 / A78 o superior). Ejemplos: Snapdragon 660/680/695/7xx/8xx, Exynos 7xxx/9xxx, Dimensity 700/900/1200+ |
| **Memoria RAM** | 2 GB (con el Modo gama baja activo) | 4 GB o más |
| **Gráficos (GPU)** | OpenGL ES 3.0 con driver estable. Clase Adreno 3xx/4xx, Mali-T720/T760/T830 o PowerVR Rogue GE8100 en adelante | Clase Adreno 5xx/6xx/7xx, Mali-G51/G52/G57/G68/G7xx o PowerVR Series8/9 en adelante |
| **Almacenamiento** | 150 MB libres para la app y su caché, más espacio para ROMs y guardados | 500 MB o más para biblioteca, portadas, shaders y savestates |
| **Entrada** | Pantalla táctil | Pantalla táctil y mando Bluetooth/USB (opcional) |

La frecuencia en GHz no basta para medir compatibilidad: importan la arquitectura ARMv8-A/AArch64, el soporte ARM NEON y un driver conforme a OpenGL ES 3.0. Los SoC mencionados son ejemplos orientativos de cada gama.

En equipos con 2 GB de RAM o procesadores de 32 bits (`armeabi-v7a`), conviene activar el **Modo gama baja** en *Ajustes > Vídeo / Rendimiento*: reduce el ancho de banda a 16 bits, usa salida `RGB565` y filtro `Nearest`, y salta fotogramas automáticamente.

## Características

### Emulación y rendimiento

- Recompilador ARM64 JIT con FastMemory en dispositivos de 64 bits.
- Intérprete ARM/Thumb acelerado con bucles directos a memoria en 32 bits (`armeabi-v7a`).
- `SoftRenderer` 2D/3D con ARM NEON, caché LRU de texturas decodificadas con invalidación `O(1)` por bloques de VRAM, pool por clases de tamaño, renderizado 3D en hilo aparte y bandas paralelas automáticas en equipos con 4 o más núcleos rápidos.
- Presentación OpenGL ES 3.0 con triple buffer sin bloqueos, empaquetado `RGB565` con NEON, precarga y caché persistente en disco para ambos shaders (`RGBA8` y `RGB565`), con invalidación automática al cambiar la versión o el driver de la GPU.

### Audio

- Salida Oboe (AAudio / OpenSL ES) a la frecuencia nativa del dispositivo, con sincronización dinámica mediante `blip_buf` para evitar bloqueos y clics en micro-underruns.
- Micrófono configurable: silencio, ruido blanco o micrófono real del dispositivo.

### Interfaz y controles

- Interfaz Material 3 en Jetpack Compose, con tema claro, oscuro o del sistema, en español e inglés.
- Biblioteca de ROMs vía SAF con escaneo en segundo plano, lectura de banners e iconos de 32×32, búsqueda, ordenamiento y caché en disco.
- Editor visual libre de controles táctiles: escala, opacidad, perfiles por orientación, multitouch y vibración háptica; también admite mandos físicos.
- 5 ranuras de savestates por juego con miniatura y fecha, además de volcado automático de archivos `.sav`.

### Ajustes avanzados y perfiles por juego

- Perfiles por ROM (`GameProfile`): renderizado con hilos, profundidad de 16 bits, contornos, salto de fotogramas y filtro.
- Avance rápido configurable (hasta 400 % o ilimitado) con frameskip medido, y cámara lenta al 50 %.
- Métricas de diagnóstico opcionales: percentiles `p50`/`p95`/`p99`, FPS, fotogramas saltados, CPU, audio/XRuns y RAM/RSS.

Algunos trucos o parches externos de FPS pueden alterar la física, el audio o la velocidad real de ciertos juegos.

## Compilación

### Android (Windows, Linux o macOS)

Requisitos: Git, JDK 17, Android Studio con Android SDK 35, NDK r28 o superior (Side by side) y CMake 3.22.1.

```bash
git clone https://github.com/Dei1v0is/PenguinDS.git
cd PenguinDS/android
./gradlew assembleRelease
```

El APK universal se genera en `android/app/build/outputs/apk/release/PenguinDS-<versión>-universal.apk`.

También puedes abrir la carpeta `android` en Android Studio, sincronizar Gradle e instalar NDK (Side by side) y CMake 3.22.1 desde *Settings > Languages & Frameworks > Android SDK > SDK Tools*.

### Núcleo headless en PC (Linux / WSL, opcional)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target penguinds_headless
./build/core/penguinds_headless                 # Consola sin cartucho (120 frames)
./build/core/penguinds_headless juego.nds 600   # Tu ROM (600 frames -> frame_last.ppm)
```

## Estructura del proyecto

```text
PenguinDS/
├── .github/
│   └── FUNDING.yml                    # Enlace de patrocinio en GitHub (Ko-fi)
├── android/                           # Proyecto Android (Kotlin + Jetpack Compose + Material 3 + R8)
│   └── app/src/main/
│       ├── cpp/                       # Puente JNI, gl_renderer (GLES 3.0 + NEON) y audio_oboe
│       └── java/com/penguinds/emu/    # UI Compose, DataStore, biblioteca, controles y perfiles
├── core/                              # Núcleo C++17 portable (sin dependencias de Android)
│   ├── engine/                        # Motor derivado de melonDS (GPLv3+) con su LICENSE original
│   ├── include/penguinds/Emulator.h   # API pública: ROMs, RTC, savestates, entrada, audio y micrófono
│   ├── src/Emulator.cpp               # Hilo de emulación, pacing, frame-skip, gobernador y audio
│   ├── src/Platform.cpp               # Implementación de melonDS::Platform y núcleos rápidos
│   └── tests/headless_main.cpp        # Runner headless para pruebas en PC (Linux/WSL)
├── app_icon.png                       # Icono de PenguinDS (512×512)
├── app_icon.svg                       # Fuente vectorial del icono
├── LICENSE                            # Licencia GNU GPL v3
├── NOTICE.md                          # Avisos de autoría y origen
└── THIRD_PARTY_NOTICES.md             # Licencias de terceros
```

## Apoyar el proyecto

PenguinDS es gratuito y de código abierto. Si te resulta útil y quieres apoyar su desarrollo, puedes hacer una donación voluntaria en Ko-fi:

<p>
  <a href="https://ko-fi.com/dei1v0is">
    <img src="https://img.shields.io/badge/Ko--fi-Apoyar%20a%20Dei1v0is-C93434?style=for-the-badge&logo=ko-fi&logoColor=white" alt="Apoyar a Dei1v0is en Ko-fi" />
  </a>
</p>

## Licencia y avisos

- **Licencia:** GNU GPL v3 o posterior ([LICENSE](LICENSE) · [gpl-3.0.html](https://www.gnu.org/licenses/gpl-3.0.html)).
- **Motor base:** derivado de [melonDS](https://github.com/melonDS-emu/melonDS) (`GPL-3.0-or-later`), conservando sus avisos de copyright originales.
- **Terceros y avisos:** consulta [NOTICE.md](NOTICE.md) y [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Si redistribuyes un APK compilado, debes ofrecer el código fuente completo correspondiente a esa versión.

<p align="center">
  <sub>Mantenido por <a href="https://github.com/Dei1v0is">Dei1v0is</a> · PenguinDS no está afiliado a Nintendo ni a melonDS.</sub>
</p>
