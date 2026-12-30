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

Las compilaciones oficiales se publican únicamente en [Releases](https://github.com/Dei1v0is/PenguinDS/releases/latest). Para mantener el historial de descargas limpio, solo se conserva el APK universal en la versión más reciente (`arm64-v8a` y `armeabi-v7a`), aunque el código fuente de cada versión sigue accesible mediante su *tag* o *commit* en Git.

- **`arm64-v8a` (64 bits):** recompilador ARM64 JIT con `FastMemory` y rutas ARM NEON.
- **`armeabi-v7a` (32 bits):** intérprete ARM/Thumb optimizado con ARM NEON.

## Capturas

Interfaz actual de PenguinDS en Android (`v0.1.9` — biblioteca equilibrada, ajustes y multijugador P2P responsivo):

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/main-menu.png" alt="Menú principal y biblioteca de ROMs equilibrada" width="240" /><br>
      <sub><b>Menú principal</b> · Espaciado simétrico y portadas</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-main.png" alt="Configuración principal de PenguinDS" width="240" /><br>
      <sub><b>Configuración</b> · Secciones organizadas</sub>
    </td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/screenshots/settings-multiplayer.png" alt="Sala multijugador P2P con botones responsivos" width="240" /><br>
      <sub><b>Sala P2P</b> · Botones apilados en pantallas compactas</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-multiplayer-picker.png" alt="Selector de ROMs P2P con validación Multi-tarjeta y Descarga DS" width="240" /><br>
      <sub><b>Selector P2P</b> · Validación Multi-tarjeta / Descarga DS</sub>
    </td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/screenshots/settings-video.png" alt="Ajustes de video y rendimiento 3D" width="240" /><br>
      <sub><b>Video y 3D</b> · GLES 3.0 y control adaptativo</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-audio.png" alt="Ajustes de audio y micrófono" width="240" /><br>
      <sub><b>Audio y micrófono</b> · Oboe y captura adaptativa</sub>
    </td>
  </tr>
</table>

> [!TIP]
> **Recomendación para multijugador:** usa un **anclaje / punto de acceso Wi-Fi directo** (punto a punto entre los teléfonos, **sin depender de un router ni de internet**) para obtener la menor latencia posible (~3–8 ms). Jugar a través de un router suele generar inestabilidad, picos de latencia y desconexiones a menos que tengas una red e internet muy estables.
>
> *Nota:* Algunos fabricantes de Android restringen el tráfico local entre dispositivos conectados al mismo punto de acceso; si los teléfonos no se detectan, prueba a invertir el rol de host/cliente o desactivar el aislamiento de clientes/ahorro de energía Wi-Fi.

## Cambios y correcciones recientes

### 1. *Sonic Rush* — Pérdida de conexión al iniciar batalla
Anteriormente, *Sonic Rush* detectaba la sala tanto en Descarga DS como en conexión inalámbrica, pero al pulsar **Iniciar** el cambio de `tgid |= 0x8000` dejaba el `BSS` anterior obsoleto y cerraba la sesión con el mensaje *«ESTA SALA YA NO EXISTE.»*. Se limpió el estado `BSS`/`BSSTime` en `Disconnect()`, se rechazaron mensajes `Accepted` obsoletos y se envió el beacon de inmediato en `StartParent`.

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/sonic-rush-mp-before.png" alt="Antes: Sonic Rush mostraba Esta sala ya no existe al iniciar" width="240" /><br>
      <sub><b>Antes</b> · «ESTA SALA YA NO EXISTE.» al iniciar</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/sonic-rush-mp-after.png" alt="Después: Sonic Rush corriendo carrera 2P sincronizada" width="240" /><br>
      <sub><b>Después</b> · Carrera 2P sincronizada (<i>Leaf Storm</i>)</sub>
    </td>
  </tr>
</table>

### 2. *Mario & Sonic* (Beijing 2008 / Vancouver 2010) — Sala no detectada
Anteriormente, ninguno de los dos juegos detectaba la sala en inalámbrico ni en Descarga DS (el lobby quedaba estancado en `1/4 · Esperando oponentes`) debido a máscaras LDR rígidas en `WMService::Impl::Detect()`. Se generalizó la detección de patrones LDR relativos al PC y ambos títulos ahora enlazan y entran al lobby con ambos jugadores (también verificado en *Vancouver 2010*).

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/mario-sonic-mp-before.png" alt="Antes: Mario & Sonic estancado en 1/4 Esperando oponentes" width="240" /><br>
      <sub><b>Antes</b> · Estancado en 1/4 sin detectar la sala</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/mario-sonic-mp-after.png" alt="Después: Mario & Sonic conectado 2/4 con Confirmar activo" width="240" /><br>
      <sub><b>Después</b> · 2/4 conectados y botón <b>Confirmar</b> activo</sub>
    </td>
  </tr>
</table>

### 3. Interfaz multijugador — Botón «Abrir juego en P2P» desaparecido
Anteriormente, al crear o unirse a una sala en algunos dispositivos Android 12, el botón **Abrir juego en P2P** aparecía completamente en blanco/invisible aunque seguía siendo pulsable. Se reemplazó la capa `Box + clip + alpha` animada de `PenguinDSPrimaryButton` por un `Button` de Material 3, se añadió `key(p2pSnap.isRoomActive)` y se apilaron los botones en pantallas compactas o con fuente grande.

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/p2p-button-before.png" alt="Antes: botón Abrir juego en P2P invisible en blanco" width="240" /><br>
      <sub><b>Antes</b> · Botón «Abrir juego en P2P» en blanco</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/settings-multiplayer.png" alt="Después: botón Abrir juego en P2P visible y responsivo" width="240" /><br>
      <sub><b>Después</b> · Botón visible, sólido y responsivo</sub>
    </td>
  </tr>
</table>

### 4. Paletas 2D corruptas en compilación `Release`
Ejemplo real del fallo de paletas 2D bajo `-O3 -flto` antes y después de aplicar `memcpy` y `-fno-strict-aliasing`:

<table align="center">
  <tr>
    <td align="center">
      <img src="docs/screenshots/sonic-before.png" alt="Antes: fallo de paletas con fondo negro y logotipos huecos" width="240" /><br>
      <sub><b>Antes</b> · Paletas corruptas en compilación Release</sub>
    </td>
    <td align="center">
      <img src="docs/screenshots/sonic-after.png" alt="Después: paletas y fondo restaurados correctamente" width="240" /><br>
      <sub><b>Después</b> · Paletas y fondo restaurados</sub>
    </td>
  </tr>
</table>

| Área | Antes | Después |
| :--- | :--- | :--- |
| **Multijugador P2P (rendimiento)** | Ralentizaciones intermitentes en cualquier juego durante sesiones P2P, saltos de frame falsos y alternancia térmica de afinidad de CPU cada pocos segundos. | Despertado por eventos (`WaitForHostEvent`), contabilidad exacta `ConsumeFrameWaitNs`, sin skip en pacing de cliente, `WifiLock` de baja latencia e histéresis térmica (~6 s). |
| **Compatibilidad y salas entre teléfonos** | *Sonic Rush* cerraba la sala al iniciar; *Mario & Sonic* (Beijing 2008 / Vancouver 2010) no detectaban salas; problemas al hospedar por punto de acceso en distintos teléfonos. | Corrección en `WMService` (`tgid |= 0x8000` + `Detect()` generalizado), prioridad a interfaces SoftAP (`ap*`, `swlan*`, `softap*`), omisión de `bindProcessToNetwork` al ser host hotspot y `sessionSalt` por proceso para MACs únicas. |
| **Selector P2P y notas de versión** | El selector mostraba jugadores sin validar **Multi-tarjeta** ni **Descarga DS**; las notas de actualización eran extensas. | Validación real de compatibilidad y límite por modo (bloquea juegos solo de 1 jugador, sin Descarga DS o sala llena) + notas de actualización compactas y directas. |
| **Diseño responsivo y lista de ROMs** | Distancia desigual entre la tarjeta «Ordenar ROMs», la primera ROM y la paginación; recorte en horizontal y botón «Abrir juego en P2P» invisible en algunos teléfonos. | `PenguinDSPrimaryButton` con Material 3 `Button`, paginación dinámica según alto disponible (1 fila en horizontal sin recortes) y espaciado superior/inferior simétrico (`40/40 px` en `720×1640`, `82/82 px` en `720×1280`, `24/24 px` en `1440×720`). |
| **Micrófono (*Mario Kart DS*)** | Sin remuestreo entre `48 kHz` y `47 605 Hz` (causaba desbordes del ring y reinicios del DSP en pleno soplido) y recorte plano a `±32767`. | Remuestreo continuo a `47 605 Hz`, pasa-altos a `90 Hz`, expansor de mayor contraste y AGC `1x–12x` con saturación suave `tanh` sin reinicios de piso. |
| **Paletas y texturas 2D/3D** | En compilación `Release` (`-O3 -flto`), una lectura de paleta con punteros no seguros dejaba entradas impares obsoletas o en cero. | Copia segura con `memcpy`, extracción directa del valor de 32 bits y `-fno-strict-aliasing` en el motor. |
| **Backend Vulkan (SPIR-V)** | Shaders de cómputo incompatibles con GPUs móviles y rotaciones invertidas en algunos `swapchain`. | Copia directa `vkCmdCopyBufferToImage` con doble buffer, swizzle en fragment shader, rotación corregida y respaldo automático a GLES 3.0. |
| **Biblioteca de ROMs y portadas** | Lista infinita rozando la barra de navegación, portadas pequeñas y portadas bloqueadas 24 h si fallaba internet. | Portadas de `66×60 dp`, distribuidora desde `Maker Code` (`0x10`), guardado persistente en `filesDir` y reintento automático al recuperar conexión. |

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

Por cumplimiento de la licencia **GNU GPL v3**, el código fuente correspondiente a cada versión publicada en Releases está disponible aquí mediante su *tag* o *commit* correspondiente. No se distribuyen claves de firma de producción ni binarios compilados dentro del árbol Git.

Para compilar en local o probar el núcleo headless se requieren:
- **Git**, **JDK 17**, **Android SDK 35**, **NDK r28+** y **CMake 3.22.1**.

```bash
git clone https://github.com/Dei1v0is/PenguinDS.git
cd PenguinDS
# Abre android/ en Android Studio o compila con Gradle desde la carpeta android/
```

## Apoyar el proyecto

PenguinDS es gratuito y de código abierto. Si quieres apoyar su mantenimiento:

<p>
  <a href="https://ko-fi.com/Dei1v0is">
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
