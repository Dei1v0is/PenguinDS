<p align="center">
  <img src="app_icon.png" alt="PenguinDS" width="112" height="112" />
</p>

<h1 align="center">PenguinDS</h1>

<p align="center">
  Emulador de Nintendo DS y DSi para Android.<br>
  Núcleo en C++17 (JIT ARM64 + intérprete ARM/Thumb), renderizado Vulkan / OpenGL ES 3.0 y audio Oboe.
</p>

<p align="center">
  <a href="https://github.com/Dei1v0is/PenguinDS/releases/latest">
    <img src="https://img.shields.io/github/v/release/Dei1v0is/PenguinDS?style=flat-square&color=0057D9&label=versi%C3%B3n" alt="Última versión" />
  </a>
  <a href="https://github.com/Dei1v0is/PenguinDS/issues">
    <img src="https://img.shields.io/github/issues/Dei1v0is/PenguinDS?style=flat-square&color=0E7490&label=reportes" alt="Reportes abiertos" />
  </a>
  <img src="https://img.shields.io/badge/Android-8.0%2B%20(API%2026)-12874A?style=flat-square" alt="Android 8.0+" />
  <img src="https://img.shields.io/badge/ABI-arm64--v8a%20%7C%20armeabi--v7a-4F46E5?style=flat-square" alt="arm64-v8a y armeabi-v7a" />
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/Licencia-GPLv3-24292E?style=flat-square" alt="GNU GPL v3" />
  </a>
</p>

<p align="center">
  <a href="#descarga">Descarga</a> ·
  <a href="#capturas">Capturas</a> ·
  <a href="#cambios-y-correcciones-recientes">Antes y después</a> ·
  <a href="#reportar-errores-y-enviar-registros">Reportar errores</a> ·
  <a href="#requisitos">Requisitos</a> ·
  <a href="#licencia-y-avisos">Licencia</a>
</p>

PenguinDS es un proyecto independiente sin afiliación con Nintendo ni con melonDS. El motor de emulación (`core/engine/`) deriva de [melonDS](https://github.com/melonDS-emu/melonDS) bajo **GNU GPL v3 o posterior** y conserva sus avisos originales. No se incluyen ROMs, BIOS, firmware propietario ni carátulas de juegos.

## Descarga

Las compilaciones oficiales se publican únicamente en [Releases](https://github.com/Dei1v0is/PenguinDS/releases/latest). Para mantener el historial limpio, solo se conserva el APK universal en la versión más reciente (`arm64-v8a` y `armeabi-v7a`).

- **`arm64-v8a` (64 bits):** recompilador ARM64 JIT con `FastMemory` y rutas ARM NEON.
- **`armeabi-v7a` (32 bits):** intérprete ARM/Thumb optimizado con ARM NEON.

## Capturas

Interfaz de PenguinDS en Android (menú principal y ajustes):

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/main-menu.png" alt="Menú principal y biblioteca de ROMs" width="260" /><br>
      <sub><b>Menú principal</b> · 7 ROMs/página y portadas</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-main.png" alt="Configuración principal de PenguinDS" width="260" /><br>
      <sub><b>Configuración</b> · Secciones organizadas</sub>
    </td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/screenshots/settings-video.png" alt="Ajustes de video y rendimiento 3D" width="260" /><br>
      <sub><b>Video y 3D</b> · GLES 3.0 y control adaptativo</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-audio.png" alt="Ajustes de audio y micrófono" width="260" /><br>
      <sub><b>Audio y micrófono</b> · Oboe y captura adaptativa</sub>
    </td>
  </tr>
</table>

## Cambios y correcciones recientes

Ejemplo real del fallo de paletas 2D en compilación `Release` antes y después de la corrección (`memcpy` y `-fno-strict-aliasing`):

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/sonic-before.png" alt="Antes: fallo de paletas con fondo negro y logotipos huecos" width="260" /><br>
      <sub><b>Antes</b> · Paletas corruptas en compilación Release</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/sonic-after.png" alt="Después: paletas y fondo restaurados correctamente" width="260" /><br>
      <sub><b>Después</b> · Paletas y fondo restaurados</sub>
    </td>
  </tr>
</table>

| Área | Antes | Después |
| :--- | :--- | :--- |
| **Paletas y texturas 2D/3D** | En compilación `Release` (`-O3 -flto`), una lectura de paleta con punteros no seguros dejaba entradas impares obsoletas o en cero (textos y contornos vacíos). | Copia segura con `memcpy`, extracción directa del valor de 32 bits y `-fno-strict-aliasing` en el motor. |
| **Backend Vulkan (SPIR-V)** | Shaders de cómputo incompatibles con GPUs móviles y rotaciones invertidas en algunos `swapchain`. | Copia directa `vkCmdCopyBufferToImage` con doble buffer, swizzle en fragment shader, rotación corregida y respaldo automático `MAILBOX → FIFO_RELAXED → FIFO` / GLES 3.0. |
| **Escenas 3D exigentes** | `glClear(GL_STENCIL_BUFFER_BIT)` innecesario en cada pasada y caché de texturas dependiente siempre de `unordered_map`. | Limpieza de stencil bajo demanda (`ShadowMaskDirty`), precisión `mediump` en color, caché memo de 2 ranuras, lotes SPU más amplios, bloques JIT de 64 instrucciones e histéresis adaptativa con backoff. |
| **Multijugador local (P2P)** | Velocidad acelerada (~2×) al despertar antes de tiempo en la espera de red y botones que desaparecían en ciertos layouts. | Ritmo bloqueado a `59.8261 Hz` (`16.715 ms`) mientras atiende paquetes en tramos cortos, mejor capacidad/señal y soporte de `.zip` / Descarga DS. |
| **Micrófono** | Procesado de voz y filtro pasa-altos agresivo que apagaba soplidos suaves en varios dispositivos MediaTek/Qualcomm. | Prioridad `Camcorder`, bloqueo únicamente de DC (`~18 Hz`), estimador de piso de ruido con expansor suave, AGC adaptativo y limitador C1. |
| **Pantalla táctil y orientación** | Toques breves perdidos entre frames y giro automático no deseado al jugar en vertical. | `requestUnbufferedDispatch` + latch mínimo de 1 frame; orientación fija en vertical u horizontal según la disposición elegida. |
| **Biblioteca de ROMs y portadas** | Lista infinita rozando la barra de navegación, portadas pequeñas, subtítulos cortados del banner y portadas bloqueadas 24 h si fallaba internet. | Paginación de **7 ROMs por página** con barra inferior separada de la navegación (`24 dp`), portadas más grandes (`66×60 dp`), empresa/distribuidora desde el `Maker Code` (`0x10`), guardado persistente en `filesDir` y reintento automático al recuperar conexión. |

## Características principales

- **Motor:** JIT ARM64 con `FastMemory` (64 bits), intérprete ARM/Thumb (32 bits), `SoftRenderer` 2D/3D con NEON e hilo dedicado.
- **Video:** presentación con Vulkan (SPIR-V) o OpenGL ES 3.0, 3D híbrido por hardware (`GLES 3.0`) con respaldo automático a software, salida `RGB565` opcional y caché de shaders en disco.
- **Audio y micrófono:** Oboe (`AAudio` / `OpenSL ES`) con sincronización dinámica vía `blip_buf`, interpolación configurable y micrófono con ruido simulado o captura real adaptativa.
- **Multijugador local:** salas Wi-Fi / Hotspot / LAN offline (Host / Cliente y Descarga DS) con ritmo sincronizado a 60 Hz.
- **Biblioteca e interfaz:** Material 3 en Jetpack Compose (claro/oscuro, español/inglés), escaneo SAF, paginación, carátulas persistentes, editor visual de controles táctiles, soporte para mandos físicos, 5 ranuras de savestates por juego y perfiles por ROM.
- **Diagnóstico local:** grabación opcional de métricas (`FPS`, percentiles, CPU, audio/XRuns, RAM/RSS, GPU, eventos de ciclo de vida y crashes) exportables en `.zip`.

## Reportar errores y enviar registros

Si encuentras un fallo gráfico, de audio, micrófono, rendimiento o multijugador, abre un reporte en la sección de **[Issues](https://github.com/Dei1v0is/PenguinDS/issues/new/choose)**:

1. Si puedes reproducir el problema, activa **Configuración → Diagnóstico y soporte** dentro de la app, reproduce el fallo y detén la grabación para generar el archivo `.zip` (consulta los detalles y privacidad en [docs/DIAGNOSTICS.md](docs/DIAGNOSTICS.md)).
2. Entra en **[Issues → Reporte de error](https://github.com/Dei1v0is/PenguinDS/issues/new?template=bug_report.yml)**.
3. Completa el modelo de teléfono, procesador, versión de Android y backend activo (`Vulkan` / `GLES 3.0`, 3D hardware/software).
4. Arrastra directamente tu archivo `.zip` y las capturas o imágenes del problema en el formulario o en los comentarios.

Los paquetes de diagnóstico nunca incluyen audio del micrófono, ROMs, direcciones IP/MAC ni rutas personales. No subas archivos con derechos de autor en los reportes.

## Requisitos

| Componente | Mínimo | Recomendado |
| :--- | :--- | :--- |
| **Android** | Android 8.0 (API 26) | Android 10 o superior |
| **Arquitectura** | `armeabi-v7a` (ARMv7 con NEON) | `arm64-v8a` (habilita JIT ARM64 + `FastMemory`) |
| **RAM** | 2 GB (Modo gama baja) | 4 GB o más |
| **GPU** | OpenGL ES 3.0 estable | Vulkan 1.1+ o OpenGL ES 3.0 clase Adreno 5xx/6xx+, Mali-G52+ |
| **Almacenamiento** | 150 MB libres | 500 MB o más para portadas, shaders y estados |

## Estructura del repositorio

El repositorio almacena el código fuente limpio (sin APKs, claves de firma, `local.properties`, cachés de IDE, ROMs ni BIOS).

```text
PenguinDS/
├── .github/
│   ├── ISSUE_TEMPLATE/        # Formularios para reportes de error (con logs ZIP/imágenes) y mejoras
│   └── FUNDING.yml            # Enlace de apoyo voluntario
├── android/                   # App Android (Kotlin, Jetpack Compose, Material 3, Oboe, JNI)
├── core/                      # Núcleo C++17 portable
│   ├── engine/                # Motor derivado de melonDS (GPLv3+)
│   ├── include/penguinds/     # API pública y perfiles de compatibilidad
│   ├── src/                   # Hilo de emulación, pacing, audio, plataforma y red
│   └── tests/                 # Runner headless para pruebas en PC
├── docs/
│   ├── screenshots/           # Capturas de la app y comparativa gráfica
│   ├── DIAGNOSTICS.md         # Formato de registros y privacidad
│   └── PROTOCOL_V3.md         # Notas del protocolo local
├── LICENSE
├── NOTICE.md
└── THIRD_PARTY_NOTICES.md
```

## Código fuente y compilación

Por cumplimiento de la licencia **GNU GPL v3**, el código fuente correspondiente a cada versión publicada en Releases está disponible aquí. No se distribuyen claves de firma de producción ni binarios compilados dentro del árbol Git. Para compilar en local o probar el núcleo headless se requieren Git, JDK 17, Android SDK 35, NDK r28+ y CMake 3.22.1.

## Apoyar el proyecto

PenguinDS es gratuito y de código abierto. Si quieres apoyar su mantenimiento:

<p>
  <a href="https://ko-fi.com/dei1v0is">
    <img src="https://img.shields.io/badge/Ko--fi-Apoyar%20a%20Dei1v0is-C93434?style=for-the-badge&logo=ko-fi&logoColor=white" alt="Ko-fi" />
  </a>
</p>

## Licencia y avisos

- **Licencia:** GNU GPL v3 o posterior ([LICENSE](LICENSE)).
- **Motor base:** derivado de [melonDS](https://github.com/melonDS-emu/melonDS) (`GPL-3.0-or-later`).
- **Terceros:** ver [NOTICE.md](NOTICE.md) y [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
- Si redistribuyes un APK compilado a partir de este proyecto, debes proporcionar el código fuente correspondiente a esa versión.

<p align="center">
  <sub>Mantenido por <a href="https://github.com/Dei1v0is">Dei1v0is</a> · Sin afiliación con Nintendo ni con melonDS.</sub>
</p>
