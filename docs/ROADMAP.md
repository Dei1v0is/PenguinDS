# Hoja de ruta

## Fase 0 - Base (hecha)
- Estructura del repo, melonDS como submodulo, `penguinds_core` compila y ejecuta frames en PC.
- App Android minima: abrir ROM, video, audio, botones, pantalla tactil, guardado `.sav`.

## Fase 1 - Que corra en tu movil
1. Compilar en Android Studio y corregir lo que salga (pega los errores y los resolvemos).
2. Medir FPS reales (logcat, etiqueta `PenguinDS`). Objetivo: 59.8 fps estables.
3. Ajustar tamano de buffer de audio (`SetAudioActive(..., 1024)` en `audio_oboe.cpp`).

## Fase 2 - Rendimiento para gama baja
- **JIT ARM64**: compilar con `-DPENGUINDS_ENABLE_JIT=ON` (solo `arm64-v8a`) y poner `USE_JIT = true`.
  melonDS ya contiene `ARMJIT_A64` y soporte Android en `ARMJIT_Memory.cpp` (usa `ASharedMemory`).
  Es la mayor mejora de velocidad posible; probar con cuidado (puede variar por SoC).
- Renderer 3D por software en hilo aparte: `Config.threadedRender = true` (util con 4+ nucleos).
- Frameskip y limitador adaptativo; modo "fast forward" ya soportado (`SetFastForward`).
- LTO/`-O3`: poner `ENABLE_LTO_RELEASE ON` en `core/CMakeLists.txt` una vez estable.
- No habilitar aun los renderers OpenGL de melonDS en Android: el renderer compute actual genera
  shaders GLSL `#version 430 core` y requiere OpenGL de escritorio 4.3; no es compatible directamente
  con GLES 3.2. Portar los shaders y el ciclo de vida del contexto antes de exponerlo. El renderer por
  software sigue siendo la base segura hasta validar esa ruta.
- Pintado con OpenGL ES (texturas) para filtros, layouts horizontales y rotacion.

## Fase 3 - Funciones
- Layout horizontal, pantallas lado a lado, ajustes (volumen, filtro, tamano de botones).
- Savestates (`melonDS::Savestate`), trucos (`AREngine`), biblioteca de ROMs, mandos Bluetooth.
- Microfono: implementar `Mic_*` en `Platform.cpp` con Oboe (permiso `RECORD_AUDIO`).

## Fase 4 - Wi-Fi local (multijugador)
melonDS emula el Wi-Fi de la DS y delega el transporte en las funciones `MP_*` de `Platform.h`
(hoy son stubs en `core/src/Platform.cpp`).
- Codigo reutilizable en `third_party/melonDS/src/net/`: `LAN.cpp/.h` (UDP con ENet, interfaz `MPInterface`).
- Trabajo: añadir ENet al build de Android (CMake `FetchContent`), reenviar `MP_*` a una instancia de `LAN`,
  UI para crear/unirse a una sala, y permiso `INTERNET`/`ACCESS_WIFI_STATE` + `MulticastLock` si se usa descubrimiento por broadcast.

## Fase 5 - Online
Dos enfoques, se pueden hacer por separado:
- **A. Netplay entre usuarios de PenguinDS**: sincroniza entradas entre jugadores; base en
  `third_party/melonDS/src/net/Netplay.cpp` (ENet). Para jugar por Internet hace falta un
  **servidor relay/matchmaking** (carpeta `server/`, por ejemplo Go o Node) porque la mayoria de moviles
  estan detras de CGNAT. Ojo: con sincronizacion por turnos el dispositivo mas lento marca el ritmo del resto.
- **B. Wi-Fi a Internet (WFC)**: `net/Net_Slirp.cpp` (libslirp) da acceso a red a la DS emulada
  mediante `Net_SendPacket/Net_RecvPacket`. Permite usar servidores comunitarios compatibles; no dependemos de ellos ni los alojamos.

## Ideas para mas adelante
Compilar variantes (`armeabi-v7a`), perfiles por juego, logros, nube para saves.
