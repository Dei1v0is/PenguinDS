<p align="center">
  <img src="app_icon.svg" alt="PenguinDS" width="128" height="128" />
</p>

<h1 align="center">PenguinDS</h1>

<p align="center">
  <strong>Emulador de Nintendo DS para Android — ligero, rápido y optimizado para gama baja, media y alta</strong>
</p>

<p align="center">
  <a href="https://github.com/Dei1v0is/PenguinDS/releases">
    <img src="https://img.shields.io/github/downloads/Dei1v0is/PenguinDS/total?style=flat-square&color=0066FF&label=Descargas" alt="Descargas" />
  </a>
  <img src="https://img.shields.io/badge/Android-8.0%2B%20(API%2026)-3DDC84?style=flat-square&logo=android&logoColor=white" alt="Android 8.0+" />
  <img src="https://img.shields.io/badge/ABI-arm64--v8a%20%7C%20armeabi--v7a-0066FF?style=flat-square&logo=arm&logoColor=white" alt="ABI Universal" />
  <img src="https://img.shields.io/badge/OpenGL%20ES-3.0-5586A4?style=flat-square&logo=opengl&logoColor=white" alt="OpenGL ES 3.0" />
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/Licencia-GPLv3-blue?style=flat-square&logo=gnu&logoColor=white" alt="Licencia GPLv3" />
  </a>
  <a href="https://ko-fi.com/dei1v0is">
    <img src="https://img.shields.io/badge/Ko--fi-Apoyar%20el%20proyecto-FF5E5B?style=flat-square&logo=ko-fi&logoColor=white" alt="Apoyar en Ko-fi" />
  </a>
</p>

<p align="center">
  <a href="#descarga">Descarga</a> ·
  <a href="#requisitos-mínimos">Requisitos mínimos</a> ·
  <a href="#características">Características</a> ·
  <a href="#estructura-del-proyecto">Estructura</a> ·
  <a href="#compilación">Compilación</a> ·
  <a href="#apoyar-el-proyecto">Apoyar</a> ·
  <a href="#licencia-y-avisos">Licencia</a>
</p>

---

> [!NOTE]
> **PenguinDS** es un proyecto independiente sin afiliación con Nintendo ni con melonDS. El motor de emulación (`core/engine/`) deriva de [melonDS](https://github.com/melonDS-emu/melonDS) y conserva sus avisos de copyright originales bajo **GNU GPL v3 o posterior**. No se incluyen ROMs, BIOS ni firmware propietarios.

## Descarga

Descarga el **APK universal** (compatible con `arm64-v8a` y `armeabi-v7a`) desde la sección de lanzamientos:

| Versión | Archivo | Arquitecturas | Estado |
| :--- | :--- | :--- | :--- |
| **Versión más reciente** | [`PenguinDS-universal.apk`](https://github.com/Dei1v0is/PenguinDS/releases/latest) | `arm64-v8a` + `armeabi-v7a` | Recomendada |
| **Historial** | [Todas las versiones](https://github.com/Dei1v0is/PenguinDS/releases) | — | Archivo |

- **64 bits (`arm64-v8a`)**: utiliza el recompilador **ARM64 JIT + FastMemory** y kernels **ARM NEON** para el máximo rendimiento.
- **32 bits (`armeabi-v7a`)**: utiliza un **intérprete ARM/Thumb optimizado** con bucles directos y **ARM NEON** (APK portable universal).

## Requisitos mínimos

| Componente | Mínimo | Recomendado |
| :--- | :--- | :--- |
| **Sistema operativo** | **Android 8.0 Oreo (API 26)** | Android 10 o superior |
| **Arquitectura CPU** | `armeabi-v7a` (32 bits) o `arm64-v8a` (64 bits) | **`arm64-v8a`** (habilita JIT ARM64 + FastMemory) |
| **Procesador** | **1.0 GHz** (doble núcleo o superior, con soporte NEON) | 4+ núcleos ARMv8 (2.0 GHz o superior) |
| **Memoria RAM** | **1 GB** (con *Modo gama baja* activo) | **2 GB o más** (ideal para juegos 3D exigentes) |
| **Gráficos (GPU)** | **OpenGL ES 3.0** | GPU compatible con *program binaries* (caché de shaders) |
| **Almacenamiento** | ~30 MB para la app + espacio para tus ROMs y guardados | 100 MB+ libres para caché de portadas, shaders y estados |

> [!TIP]
> En teléfonos con **1 GB – 2 GB de RAM** o procesadores de **32 bits (`armeabi-v7a`)**, activa el **Modo gama baja** en *Ajustes → Vídeo / Rendimiento*: reduce el ancho de banda con profundidad 16 bits, salida `RGB565`, filtro `Nearest` y salto automático de fotogramas.

## Características

### Emulación y rendimiento
- Recompilador **ARM64 JIT** con *FastMemory* en dispositivos de 64 bits.
- Intérprete **ARM/Thumb** acelerado con bucles directos a memoria en 32 bits (`armeabi-v7a`).
- `SoftRenderer` 2D/3D con **ARM NEON**, caché LRU de texturas decodificadas con invalidación `O(1)` por bloques VRAM, pool por clases de tamaño, renderizado 3D en hilo aparte y bandas paralelas automáticas en equipos con `>=4` núcleos rápidos.
- Presentación **OpenGL ES 3.0** con triple buffer sin bloqueos, empaquetado `RGB565` con NEON, precarga y caché persistente en disco para ambos shaders (`RGBA8` y `RGB565`) e invalidación automática al cambiar la versión o el driver GPU.

### Audio y multijugador local
- Salida **Oboe** (AAudio / OpenSL ES) a frecuencia nativa del dispositivo con sincronización dinámica mediante `blip_buf` (sin bloqueos ni clics en micro-underruns).
- Micrófono configurable: silencio, ruido blanco o micrófono real del dispositivo.
- **Multijugador local LAN (Wi-Fi)** para **2 a 16 jugadores** (sin dependencias externas, POSIX UDP de baja latencia): descubrimiento automático broadcast/multicast en la misma red Wi-Fi, unión manual por IPv4, MAC DS única por dispositivo, validación de región/juego, monitoreo de RTT y modos Automático / Multitarjeta / Descarga DS.

### Interfaz y controles
- UI **Material 3** en **Jetpack Compose** (tema claro, oscuro y sistema; español e inglés).
- Biblioteca de ROMs vía SAF con escaneo en segundo plano, lectura de banners e íconos `32×32`, búsqueda, ordenamiento y caché en disco.
- Editor visual libre de controles táctiles (escala, opacidad, perfiles por orientación, multitouch, háptica) y soporte para mandos físicos.
- **5 ranuras de savestates** por juego con miniatura y fecha, además de volcado automático y seguro de `.sav`.

### Ajustes avanzados y perfiles por juego
- Perfiles por ROM (`GameProfile`): render con hilos, profundidad 16 bits, contornos, salto de fotogramas y filtro.
- Avance rápido configurable (hasta 400% o ilimitado) con *frameskip* medido y cámara lenta al 50%.
- Métricas de diagnóstico opcionales (`p50`/`p95`/`p99`, FPS, frames saltados, CPU, audio/XRuns y RAM/RSS).

> [!WARNING]
> Algunos trucos o parches de FPS externos pueden alterar la física, el audio o la velocidad real de ciertos juegos.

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
│   ├── include/penguinds/Emulator.h   # API pública: ROMs, RTC, savestates, entrada, audio y mic
│   ├── include/penguinds/LanMultiplayer.h # Motor LAN UDP local (2–16 jugadores)
│   ├── src/Emulator.cpp               # Hilo de emulación, pacing, frame-skip, gobernador y audio
│   ├── src/LanMultiplayer.cpp         # Descubrimiento, sesiones, heartbeat y colas MP sin malloc
│   ├── src/Platform.cpp               # Implementación de melonDS::Platform y núcleos rápidos
│   └── tests/headless_main.cpp        # Runner headless para pruebas en PC (Linux/WSL)
├── app_icon.svg                       # Ícono vectorial de PenguinDS
├── LICENSE                            # Licencia GNU GPL v3
├── NOTICE.md                          # Avisos de autoría y origen
└── THIRD_PARTY_NOTICES.md             # Licencias de terceros
```

## Compilación

### Android (Windows / Android Studio)

**Requisitos de desarrollo:** Git, Android Studio, **NDK (r28+ / Side by side)** y **CMake 3.22.1**.

```powershell
git clone https://github.com/Dei1v0is/PenguinDS.git
cd PenguinDS
```

1. Abre la carpeta **`android`** en Android Studio (`File > Open`) y sincroniza Gradle.
2. En *Settings > Languages & Frameworks > Android SDK > SDK Tools*, instala **NDK (Side by side)** y **CMake 3.22.1**.
3. Ejecuta la variante `debug` o `release` (R8 + *resource shrinking*). El APK universal se genera en:
   ```text
   android/app/build/outputs/apk/release/PenguinDS-<versión>-universal.apk
   ```
4. En **PenguinDS**, pulsa **Establecer directorio de la ROM** y selecciona la carpeta con tus archivos `.nds`.

### Núcleo headless en PC (Linux / WSL, opcional)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target penguinds_headless
./build/core/penguinds_headless                 # Consola sin cartucho (120 frames)
./build/core/penguinds_headless juego.nds 600   # Tu ROM (600 frames -> frame_last.ppm)
```

## Apoyar el proyecto

PenguinDS es gratuito y de código abierto. Si te resulta útil y deseas apoyar su desarrollo continuo, puedes hacerlo mediante una donación voluntaria en Ko-fi:

<p>
  <a href="https://ko-fi.com/dei1v0is">
    <img src="https://img.shields.io/badge/Ko--fi-Apoyar%20a%20Dei1v0is-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white" alt="Apoyar a Dei1v0is en Ko-fi" />
  </a>
</p>

## Licencia y avisos

- **Licencia:** **GNU GPL v3** ([LICENSE](LICENSE) · [gpl-3.0.html](https://www.gnu.org/licenses/gpl-3.0.html)).
- **Motor base:** derivado de [melonDS](https://github.com/melonDS-emu/melonDS) (`GPL-3.0-or-later`), conservando sus avisos de copyright originales.
- **Terceros y avisos:** consulta [NOTICE.md](NOTICE.md) y [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Si redistribuyes un APK compilado, debes ofrecer el código fuente completo correspondiente a esa versión.

<p align="center">
  <sub>Mantenido por <a href="https://github.com/Dei1v0is">Dei1v0is</a> · PenguinDS no está afiliado a Nintendo ni a melonDS.</sub>
</p>
