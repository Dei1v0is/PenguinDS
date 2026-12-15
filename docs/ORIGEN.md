# Origen del motor de PenguinDS

Este documento registra de dónde procede el motor de emulación de PenguinDS (`core/engine/`), qué se cambió respecto a su origen y cómo se mantiene esa trazabilidad. Complementa `../NOTICE.md` y `../THIRD_PARTY_NOTICES.md`.

## Procedencia

El motor se deriva de **melonDS** (https://github.com/melonDS-emu/melonDS), licenciado bajo GPL-3.0-or-later.

- Commit upstream de base: `068ef39083b4983819ee4ee25c748ff4be59f049`.
- Referencia de versión: `1.1-86-g068ef390`; la release estable consultada es 1.1.
- Fecha del commit upstream: 2026-12-10.
- Verificado contra el commit más reciente de `master` el 2026-12-14.
- Licencia: texto original en `core/engine/LICENSE`. Los avisos de copyright que existen upstream se conservan sin cambios.

## Historia de la incorporación

Hasta la reestructuración, el motor estaba en un submódulo Git de melonDS. Esa configuración queda registrada así:

- Commit integrado del submódulo: `065aad70`, derivado del snapshot local `618b376d` sobre la base upstream. Ambos hashes pertenecen al historial del submódulo, que ya no se conserva en el árbol de trabajo.
- El estado inicial del repositorio raíz se preservó en `bcd2b2e`; `cb811ce` registra el snapshot local del submódulo y los cambios originales conservados sobre melonDS.
- Estado previo a la reestructuración: etiqueta `pre-reestructura`, en el commit `2e09630`.

Con la reestructuración, el submódulo se eliminó y el motor pasó a vivir dentro de este repositorio. Fecha de la importación: **2026-12-15**.

- Commit de importación sin modificaciones (base upstream limpia): `c60ece7`.
- Commit que aplica los cambios locales: `ae1f006`.
- Commit que cambia el build y elimina el submódulo: `ecf8531`.
- Commit que ordena la estructura: `016f537`.
- Commit de documentación legal y pantalla "Acerca de": el que contiene este documento.

Primero se importó la base limpia y después se aplicaron los cambios locales en un commit aparte, para que el diff contra upstream siga siendo pequeño y revisable. El commit base de trabajo `d16793b` (renombrado del paquete a `com.penguinds`) es anterior a los cinco commits de la reestructuración.

## Qué se importó y qué se excluyó

- Se importó el árbol `src/` del commit base a `core/engine/`: 515 archivos.
- Se copió `LICENSE` de melonDS a `core/engine/LICENSE`.
- Se copiaron los módulos CMake necesarios a `core/cmake/`: `FixInterfaceIncludes.cmake`, `MakeEmbed.cmake` y `FindVTune.cmake`. Son archivos de build sin cambios; su licencia es la del proyecto melonDS.
- Se excluyó `src/frontend/` completo. No se conservó ningún archivo de ese directorio: el build de Android define `MELONDS_GL_HEADER=<GLES3/gl32.h>`, el build de PC desactiva el renderer OpenGL y `core/engine/CMakeLists.txt` no referencia ningún frontend. Por eso `frontend/glad/glad.h` no se importó y su cambio local (retirar una typedef no usada) no aplica.
- Las bibliotecas de terceros incluidas en el árbol de melonDS se conservan con sus licencias: ver `../THIRD_PARTY_NOTICES.md`.

## Cambios locales sobre la base upstream

Hay 28 archivos del motor modificados. Todos conservan su encabezado original cuando existe y llevan un aviso de modificación fechado: `GPU3D_Soft.h` el 2026-12-14 y el port GLES con sus shaders el 2026-12-15.

1. `core/engine/GPU3D_Soft.h`: `Interpolator::Setup` precalcula un recíproco para la interpolación lineal y conserva una ruta de división entera de respaldo. Su equivalencia aritmética se documenta en `ANALISIS_RENDIMIENTO.md`, sección 18. La ganancia no quedó demostrada por una comparación A/B reproducible, por lo que no se considera una optimización validada.
2. Port GLES 3.2 y presentación por textura compartida:
   - `core/engine/GPU_OpenGL.cpp`, `core/engine/GPU_OpenGL.h`
   - `core/engine/GPU2D_OpenGL.cpp`, `core/engine/GPU2D_OpenGL.h`
   - `core/engine/GPU3D_OpenGL.cpp`
   - `core/engine/OpenGLSupport.cpp`, `core/engine/OpenGLSupport.h`
   - 20 shaders: `2DCompositorFS.glsl`, `2DCompositorVS.glsl`, `2DLayerPreFS.glsl`, `2DLayerPreVS.glsl`, `2DSpriteFS.glsl`, `2DSpritePreFS.glsl`, `2DSpritePreVS.glsl`, `2DSpriteVS.glsl`, `3DClearBitmapFS.glsl`, `3DClearFS.glsl`, `3DFinalPassEdgeFS.glsl`, `3DFinalPassFogFS.glsl`, `3DRenderFS.glsl`, `3DRenderVS.glsl`, `CaptureDownscaleFS.glsl`, `CaptureDownscaleVS.glsl`, `CaptureFS.glsl`, `CaptureVS.glsl`, `FinalPassFS.glsl`, `FinalPassVS.glsl`.
   - Los shaders `3DClearBitmapVS.glsl`, `3DClearVS.glsl` y `3DFinalPassVS.glsl` no se modificaron y permanecen intactos.

El detalle funcional del port GLES, los fences y el readback está en `ANALISIS_RENDIMIENTO.md`, sección 26. No se renombró el namespace `melonDS::` ni se refactorizó lógica del emulador.

## Auditoría de encabezados

- `core/engine/` contiene 516 archivos (515 del árbol `src/` más `LICENSE`).
- Los 28 archivos modificados conservan su encabezado original cuando existe y llevan el aviso de modificación fechado.
- 223 archivos no tienen un encabezado explícito de copyright o licencia en sus primeras líneas. Todos provienen sin cambios de upstream y se agrupan así:
  - `net/`: 91 (libslirp y cabeceras de libpcap; llevan SPDX o texto de licencia en los archivos principales).
  - `teakra/`: 79 (MIT en `teakra/LICENSE`).
  - `OpenGL_shaders/`: 24 (20 shaders modificados con aviso; los otros 4 archivos son 3 shaders y `CMakeLists.txt` de upstream, intactos).
  - `debug/`: 10 (GDB stub de melonDS; no se compila porque `ENABLE_GDBSTUB` está desactivado).
  - `fatfs/`: 5 (FatFs License en `fatfs/LICENSE.txt`).
  - `tiny-AES-c/`: 4 (Unlicense en `tiny-AES-c/unlicense.txt`).
  - Un archivo cada uno: `ARMJIT_Global.cpp`, `blip-buf/blip_buf.h`, `CMakeLists.txt`, `FreeBIOS_Data.h`, `GPU3D_Texcache.cpp`, `GPU3D_Texcache.h`, `GPU3D_TexcacheOpenGL.cpp`, `GPU3D_TexcacheOpenGL.h`, `PlatformOGL.h` y `sha1/sha1.c` (dominio público).
- La ausencia de encabezado por archivo en esos casos es una decisión de upstream (archivos de build, datos generados, shaders y bibliotecas con licencia aparte). No se añadieron ni quitaron encabezados ajenos.

## Bibliotecas incluidas en el motor

| Biblioteca | Ruta | Licencia |
|---|---|---|
| teakra | `core/engine/teakra/` | MIT |
| xxHash | `core/engine/xxhash/` | BSD-2-Clause |
| tiny-AES-c | `core/engine/tiny-AES-c/` | Unlicense (dominio público) |
| FatFs | `core/engine/fatfs/` | FatFs License (BSD-style, 1-clause) |
| SHA-1 (Steve Reid) | `core/engine/sha1/` | Dominio público |
| Dolphin Emulator (helpers de CPU) | `core/engine/dolphin/` | GPL-2.0-or-later |
| Blip_Buffer | `core/engine/blip-buf/` | LGPL-2.1-or-later |
| libslirp | `core/engine/net/libslirp/` | BSD-3-Clause; algunos archivos MIT |
| Cabeceras de libpcap | `core/engine/net/pcap/` | BSD-style (ver cada cabecera) |

`core/engine/net/` está importado pero no se compila en los builds actuales; melonDS lo usa para LAN/netplay/WFC opcional. `core/engine/debug/` tampoco se compila. Los shaders de `core/engine/OpenGL_shaders/` son código de melonDS bajo GPL-3.0-or-later.

## Política de cambios

- El motor es código de PenguinDS y puede evolucionar, pero cada cambio debe poder distinguirse de la base upstream: parches pequeños y revisables, con commits que expliquen el porqué.
- Todo archivo modificado conserva el copyright original y lleva un aviso de modificación con fecha.
- Al incorporar o cambiar código de terceros, se actualiza `../THIRD_PARTY_NOTICES.md` en el mismo commit.
- El namespace `melonDS::` y los nombres de clases del motor se mantienen por ahora. Renombrarlos es un cambio mecánico que se hará en un commit aparte, para no mezclarlo con cambios de lógica ni dificultar la comparación con upstream.

## Verificación

- Build nativo de Android `arm64-v8a` con Gradle y el SDK: `:app:externalNativeBuildRelease` terminó correctamente el 2026-12-15.
- La app completa compiló con `:app:assembleDebug` y `:app:assembleRelease` (R8) el 2026-12-15. Los APK se generan como `PenguinDS-0.1.0-arm64-v8a.apk`; el release incluye los avisos como asset y el texto GPLv3 como recurso.
- La pantalla "Acerca de" muestra los tres párrafos acordados y dos botones: "Código fuente y licencia" y "Avisos de terceros". `penguinds_source_url` apunta a `https://github.com/Dei1v0is/PenguinDS` y `penguinds_notices_url` a `https://github.com/Dei1v0is/PenguinDS/blob/main/THIRD_PARTY_NOTICES.md`; si esas cadenas se vacían, los botones abren la licencia y los avisos incluidos en la app.
- No se ejecutó el runner headless: el entorno de trabajo no tiene un toolchain POSIX/WSL (cmake, ninja, g++/clang o MSVC) y el usuario aprobó omitir esa línea base. La verificación disponible es el build nativo de Android y la revisión de código.
- La antigua ruta del submódulo ya no aparece en ningún archivo del árbol y `.gitmodules` ya no existe.

## Traer arreglos de upstream

Como el motor ya no es un submódulo, los cambios de upstream no llegan solos. Para revisarlos:

1. Clona melonDS en un directorio temporal.
2. Compara el commit base con el que te interese: `git diff 068ef39083b4983819ee4ee25c748ff4be59f049 <commit> -- src`.
3. Desde la raíz del repositorio, aplica solo lo que quieras sobre `core/engine/` (`git apply -p2 --directory=core/engine`, ajustando según las rutas) y resuelve los conflictos con los cambios locales.
4. Actualiza el commit base y la fecha en este documento y en `../THIRD_PARTY_NOTICES.md`.

## Referencias Android (no son la base del motor)

- melonDS-android: https://github.com/rafaelvcaetano/melonDS-android, referencia consultada en `909647ba95ce903797e0112fedae570732bfd9cc` (2026-11-20).
- melonDS-android-lib: https://github.com/rafaelvcaetano/melonDS-android-lib, referencia consultada en `240e514e9978a1bd3c9c50e00230075f5bf85072` (2026-11-20).

Son solo referencia de arquitectura; no se copió ni se incluyó su código. Si en el futuro se incorpora algo, se registra aquí y en `../THIRD_PARTY_NOTICES.md` con los archivos, el commit de origen y la licencia.
