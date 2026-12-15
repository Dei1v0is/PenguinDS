# Analisis de rendimiento y estabilidad - baseline

Estado: corte inicial antes de las optimizaciones; las mediciones posteriores se documentan en las secciones 12-18.

## 1. Alcance y hardware disponible

- En el corte inicial solo se disponia de un emulador Android `sdk_gphone64_x86_64` (`ABI x86_64, arm64-v8a`, API 37).
- En ese corte inicial no habia un dispositivo fisico de Nivel 1 conectado.
- PenguinDS compila exclusivamente para `arm64-v8a`, por lo que el APK no es compatible con ejecucion en ese emulador x86_64 puro.
- En ese corte inicial tampoco habia ROMs legales ni homebrew disponibles en el workspace para una corrida representativa.
- Por tanto, en ese corte no era posible afirmar ni estimar como dato medido los 60 fps, PSS, audio, temperatura, throttling ni resistencia de 60 minutos. Las mediciones posteriores se hicieron en un TECNO LG6n con Mario Kart DS.
- Se conserva el emulador como hardware de referencia limitada solo para gradle/UI/compatibilidad; no se usa como medida de rendimiento ARM64.

## 2. Versiones de codigo

- melonDS integrado: submodulo `third_party/melonDS`, commit `068ef39083b4983819ee4ee25c748ff4be59f049`, tag describe `1.1-86-g068ef390`, remoto `github.com/melonDS-emu/melonDS`.
- melonDS master consultado: commit `068ef39083b4983819ee4ee25c748ff4be59f049` en 2026-12-10. El submodulo esta sincronizado con ese commit.
- melonDS-android master consultado: commit `909647ba95ce903797e0112fedae570732bfd9cc` en 2026-11-20. El proyecto no contiene su submodulo o una integracion externa equivalente; la referencia no se ha copiado sin medir.
- WatermelonDS consulta: licencia GPL-3.0 confirmada en la API publica; se consulto su README. Las ideas de rendimiento se consideran solo como candidatos documentados.
- El repositorio raiz no tiene HEAD Git inicializado en este momento. Las rutas y el estado sucio deben preservarse; no se hizo reset ni checkout.

## 3. Arquitectura actual

| Area | Evidencia | Funcionamiento actual |
|---|---|---|
| Capas | `core/include/penguinds/Emulator.h`, `core/src/Emulator.cpp` | Capa propia sobre melonDS. Conserva consola, ROM, audio, entrada y estado de emulacion. |
| JNI | `android/app/src/main/cpp/jni_bridge.cpp` | Bridging global/llamadas externas, configura motor, video, audio, save states y entrada. |
| Hilo principal nativo | `Emulator::ThreadMain` | Ejecuta un frame de melonDS, actualiza callbacks y pace a 59.8261 Hz. |
| Render 3D | melonDS `SoftRenderer`, `rs.Threaded=true` por defecto | `SoftRenderer` con hilo propio de melonDS segun su implementacion. |
| Presentacion | `gl_renderer.cpp`, `GameLayout.kt` | `GLSurfaceView`, GLES 3.0, `RENDERMODE_WHEN_DIRTY`, textura RGBA unica para ambas pantallas. |
| Audio | `audio_oboe.cpp`, Oboe I16 stereo 48 kHz | Callback de salida Oboe; bufer por burst; baja/media/alta latencia. |
| Microfono | `audio_oboe.cpp` | Ring mono de 8192 muestras y callbacks al nucleo. |
| Entrada | `jni_bridge.cpp`, `Emulator.cpp` | Botones atomicos y coordenadas tactiles; no hay JNI en el RunFrame por cada boton. |
| Carga ROM | `ReadWholeFd` + `LoadRom` | Lee el FD completo a memoria RAM antes de ParseROM. Es el principal candidato a memoria en 1 GB. |
| Savestates | `SaveStateToFile` / `LoadStateFromFile` | melonDS `Savestate::DEFAULT_SIZE`, lectura/escritura de un buffer completo, sin limites ni compresion propia. |
| .sav | `WriteFullSaveLocked`, `OnNdsSaveWrite` | Escritura incremental por offset cuando el tamano no cambia y fsync Android en flujos completos. |
| ROM cache/icons | `RomRepository.kt`, `RomCache.kt` | Escaneo SAF en IO y lista cacheada; iconos cacheados por clave. |
| Guardados SAF | `SaveCoordinator.kt`, `SavestateRepository.kt` | Copia local/SAF en IO para compatibilidad de .sav y estados existentes. |

## 4. Build y configuracion nativa

| Hallazgo | Evidencia | Impacto estimado | Riesgo | Decision |
|---|---|---|---|---|
| ARM64 exclusivo | `android/app/build.gradle.kts` | JIT disponible solo donde el APK puede ejecutarse | Regresion medio en 32 bits al no haber soporte previo | No cambiar hasta medir hardware; documentar limitacion |
| JIT activo por defecto | `PENGUINDS_ENABLE_JIT=ON`, `ENABLE_JIT=ON`, `useJit=true` | Alto potencial 2D/3D en ARM64 | Puede afectar fastmem o compatibilidad | Mantener, medir JIT fastmem |
| JIT fastmem configurado | `LogJitAndFastmemStatus`, `jitArgs.FastMemory=true` | Puede bajar overhead de memoria de CPU | Riesgo de ASHMEM/page-size; exige diagnostico real | Mantener; no cambiar sin fallo medido |
| Render 3D por hilos activo | `threadedRender=true`, `SoftRenderer` | Mejor uso multi-core | Locks/sincronizacion pueden limitar nucleo lento | Medir CPU por hilo primero |
| LTO release activa | core y app CMake | Menor codigo y mejores inline; mejora potencial | LTO falla o aumenta tiempo build | Conservar si builds siguen pasando |
| Release O3 desde melonDS flags | `DefaultBuildFlags.cmake` reemplaza O2 por O3 | Ganancia potencial CPU | Riesgo de estabilidad minimo si NDEBUG correcto | No cambiar sin baseline |
| NEON declarado | `ANDROID_ARM_NEON=TRUE` | Potencial en paths upstream NEON | Puede existir sobredeclaracion en el build melonDS | Verificar banderas por ABI |
| Sin PGO | No hay perfiles de carga en build | PGO no disponible aun | Alto coste y riesgo sin perfiles reales | Diferir |
| Sin sanitizers | No hay ASan/HWASan/UBSan/TSan activos | Baja visibilidad de fallos nativos | Sensible a coste y estabilidad | Agregar perfiles diagnosticos despues del baseline |

## 5. Cuellos de botella candidatos

1. **ROM completa en RAM**: `ReadWholeFd` asigna un buffer de toda la ROM y `ParseROM` recibe ese buffer. Un ROM grande puede superar facilmente el margen objetivo de PSS 300 MB en gama baja.
2. **Dos copias por frame de 256x384 BGRA**: `SubmitFrame` copia a `emuTop_`/`emuBottom_`, luego swap a `shared`, luego a `gl`; hay hasta tres buffers. El coste de memoria es 3 x 786 KB ~2.4 MB antes de objetos auxiliares.
3. **Callbacks JNI por frame**: `OnFrameReady` llama `requestRender()` desde el hilo de emulacion por cada frame. Es necesario notificar, pero el `CallVoidMethod` y el attach thread deben medirse.
4. **Lock de frame por frame**: `SubmitFrame` protege tres swaps y el callback JNI; el GL thread toma otro lock en `OnDrawFrame`. Los locks son breves, pero pueden contender en cuadros lentos.
5. **Pace con sleep_for**: `PaceFrame` usa `std::this_thread::sleep_for` a 16.715 ms y se resynchroniza tras retrasos mayores a 100 ms. Puede acumular deriva en kernels Android.
6. **Audio sin frame pacing adaptativo**: el nucleo pace el emulacion independientemente del callback Oboe. La combinacion debe medirse para underruns y pitch al fast-forward.
7. **Audio I16 y mezcla en callback**: el volumen se escala sample a sample en el callback y `ReadAudio` usa try_lock. La ausencia de lock se completa con cero/muestras previas.
8. **FSync de .sav**: `FlushSave` y escritura completa usan `fsync`. Pausar/salir y cambios grandes pueden causar latencia; `.sav` incremental no hace fsync.
9. **Savestate no comprimido ni limitado**: cada slot puede retener una imagen PNG de 128x192 aparte y el `.state` completo en disco. No hay politica de memoria o limpieza definida.
10. **Escaneo SAF**: recorre recursivamente hasta profundidad 4 y parsea banners. Ya corre en IO, pero hace muchas consultas y actualizaciones; hay margen de pico de memoria en muchas ROMs.
11. **Sin ADPF/PerformanceHintManager**: hay priority/nice y afinitad manual, pero no se usa API Android de hints ni deteccion termica.
12. **Sin onTrimMemory/perfiles automaticos**: no hay liberacion dirigida bajo poca memoria ni perfil inicial por RAM/ABI/nucleos.

## 6. Evidencia de estabilidad existente

- Pause resume usa cv y reset de next frame.
- `emuStepMutex_` serializa reset, save/load y flush contra `RunOneFrame`.
- El callback de frame usa mutex separado y callbacks JNI protegidos.
- Oboe reabre stream despues de errores y usa try_lock en audio.
- `.sav` lee el archivo existente y conserva ruta local/SAF.
- `SavestateRepository` conserva el formato de `.state` y claves de juego existentes.
- AppPreferences usa claves existentes y correccion de tipos.
- Se detectaron 0 modificaciones de codigo de rendimiento realizadas antes de este informe.

## 7. Comparacion con upstream

| Fuente | Mejoras relevantes | Estado en PenguinDS | Decision |
|---|---|---|---|
| melonDS master | JIT ARM64, fastmem, SoftRenderer threaded, LTO y O3 | Submodulo al mismo commit; JIT/LTO/threaded ya activados | No reemplazar pieza equivalente |
| melonDS-android master | Port Android, JIT ARM64, Oboe y render por hilos; compute GLES en dispositivos compatibles | Port propio con Oboe, SoftRenderer y GLES; el compute no existe | No adoptar compute: medicion GPU no disponible |
| WatermelonDS | Frameskip Off/Manual/Auto, DRS, audio pitch/latencia, memoria y escaneo, guardados | No hay frameskip automatico ni DRS | Mantener desactivado hasta medir; considerar solo con hardware |
| FastPath/alta resolucion | Alternativa para GPU con bottleneck | Solo GLES | No adoptar, fuera del cuello de botella confirmado |

## 8. Baseline medible ya disponible

- Gradle: `:app:testDebugUnitTest :app:assembleDebug :app:assembleRelease` finalizo exitosamente.
- Artefactos debug/release generados previamente; no se ejecutaron en API ARM64.
- ABI build: solo `arm64-v8a`.
- Emulador disponible: `x86_64`, no permite cargar `libpenguinds_android.so`.
- `dumpsys meminfo com.penguinds.app`: proceso no instalado/no encontrado.
- Benchmarks: `penguinds_headless` no tiene CSV, percentiles, hash del framebuffer ni baseline reproducible. Solo informa frames/segundos promedio y dumpea el ultimo PPM.
- Cambio diagnostico aplicado despues del baseline: `core/tests/headless_main.cpp` ahora genera `benchmark_frames.csv` por frame con frame time y hash FNV del framebuffer superior e inferior, ademas de resumen con promedio, P95, P99 y porcentaje sobre 16.715 ms.
- Medicion ejecutable pendiente: el entorno Windows no tiene WSL ni un toolchain CMake/MSVC configurado para el runner de PC; la compilacion Android/Gradle finalizo, pero el runner headless no pudo iniciarse en esta sesion.
- FPS actual: solo contador por promedio 1 segundo; no registra P95/P99 ni frame time.
- Memoria: no hay medicion PSS/heap nativa integrada ni script de 60 min.
- Audio: no hay contador de underruns ni ruido/pitch comparado.

## 9. Plan priorizado (solo despues de baseline hard)

1. Agregar benchmark debug con frames fijos, frame times P50/P95/P99, hash de framebuffer y CSV. Riesgo bajo. No cambia release.
2. Agregar contador de frame time/P95/P99 y underruns sin cambiar el ritmo actual. Riesgo bajo.
3. Evitar ROM completa a RAM solo si la medicion de PSS y acceso SAF confirma ganancia; requiere reemplazar formato esperado por melonDS o crear mmap/descriptor seguro.
4. Reducir copias del render y/o cambiar callback por invalidacion dirty. Solo si la medicion demuestra CPU o tiempo de presentacion.
5. Medir frame pacing con Choreographer/performance hint antes de cambiar el sleep.
6. Medir 2D/3D threaded vs unthreaded en hardware real antes de tocar defaults.
7. Frameskip automatico solo detras de flag debug y solo si audio/velocidad fallan; conservar Off como default.
8. Perfil automatico por dispositivo solo despues de confirmar que no pisa preferencias existentes.
9. Sanitizers y StrictMode solo como builds separadas y no release.

## 10. Licencias

- PenguinDS: GPL-3.0 segun `LICENSE` y `NOTICE.md`.
- melonDS: GPL-3.0 segun `third_party/melonDS/LICENSE`.
- melonDS-android: GPL-3.0 segun licencia publica.
- WatermelonDS: GPL-3.0 segun licencia publica.
- Compatibilidad entre repositorios confirmada compatible como GPL-3.0. No se copio codigo de binarios ni paquetes sin fuente.
- Falta completar `THIRD_PARTY_NOTICES` con hashes/commits/archivos adaptados. No se realizo adaptacion de codigo externo en esta fase.

## 11. Criterios pendientes antes de declarar rendimiento cumplido

- Conectar al menos un dispositivo ARM64 fisico de Nivel 1.
- Tener 2D ligero, 3D pesado y 3D dual-screen legales o homebrew.
- Guardar un baseline por juego con FPS, P95/P99, PSS, heap nativo, CPU por hilo, audio, arranque y temperatura.
- Ejecutar 60 minutos sin crashes ni crecimiento de memoria.
- Comparar hashes y revision visual.
- Solo entonces aplicar un cambio por commit y conservarlo solo si mejora o reduce memoria sin regresiones.

## 12. Cambio reversible aplicado

| Cambio | Archivo | Comportamiento | Medicion disponible | Hardware pendiente |
|---|---|---|---|---|
| Pace de emulacion con deadline absoluto | `core/src/Emulator.cpp` (`PaceFrame`) | Sustituye sleeps relativos por `sleep_until` sobre un deadline monotónico acumulativo; mantiene 59.8261 Hz y fast-forward existente | Builds debug/release y unit tests Android pasan | FPS P95/P99 y estabilidad real en ARM64, ROM y 60 minutos |

Este cambio no modifica claves de preferencias, formatos `.sav`, formatos `.state`, rutas de guardado, ABI, JIT, renderizado ni UI.

## 14. Verificacion real en TECNO LG6n

Dispositivo medido:

- Modelo: TECNO LG6n
- Serial: `087642532E002942`
- ABI: `arm64-v8a`
- Android: 12, API 31
- RAM fisica: 5,880,704 kB (~5.6 GB)
- CPU: frecuencia maxima reportada de 1.8 GHz

Rom de prueba: Mario Kart DS, cargada desde la biblioteca existente.

| Metrica | Resultado corto |
|---|---|
| Emu | 43.6-65.0 fps por ventanas de un segundo; estabilizacion posterior mayoritariamente cercana a 59.8 fps |
| P95 de trabajo emu | Desde 12.16 ms hasta 26.25 ms por ventanas de un segundo |
| P99 de trabajo emu | Desde 12.52 ms hasta 27.96 ms por ventanas de un segundo |
| Presentacion | 1.01-1.49 ms promedio por ventana, con 59-60 fps en tramos estables |
| PSS | 280-283 MB durante emulacion |
| Heap nativo/Java | ~150 MB nativo y ~12-13 MB Java PSS |
| JIT | Activo, fastmem activo, ASharedMemory/melondsfastmem confirmado |
| Audio | AAudio, 48 kHz, LowLatency, burst 256, buffer 512; sin errores/underruns registrados |
| Crashes/ANR | Ninguno encontrado en la ventana corta |

Limitaciones honestas:

- No existe baseline antes/despues medido en el mismo dispositivo para estas optimizaciones.
- Las ventanas iniciales fluctuaron mas debido a carga de ROM, compilacion Compose y captura de estados.
- No se obtuvo P95/P99 Android agregado de toda la ejecucion; se dispone de percentiles nativos por segundo.
- Temperatura no pudo leerse por permisos del dispositivo.
- No se hizo prueba de resistencia de 60 minutos.
- Se necesita una ventana mas larga controlada y sin otras aplicaciones para calcular una mediana global y confirmar estabilidad.

## 15. Correccion dirigida al audio en mapas pesados

- `core/src/Emulator.cpp`: si el SPU no entrega muestras al callback de Oboe, conserva y repite la ultima muestra estereo en vez de emitir ceros. Tambien completa parcialmente los callbacks sin cambiar el muestreo.
- `android/app/src/main/cpp/audio_oboe.cpp`: el modo de baja latencia pasa de 512 a 768 frames con burst 256 (3 bursts). Esto da mas margen ante caidas de FPS sin cambiar tono ni aumentar el pitch.
- No se agrego frameskip ni resolucion dinamica: no hay API upstream segura en el core actual y omitir callbacks visuales no reduce el trabajo CPU que hizo bajar Mario Kart a 43.6-44 fps.

Verificacion corta posterior:

- Mario Kart DS mantuvo ~59.8 fps en una ventana estable de 20 segundos.
- P95 ~11-12 ms y P99 ~12-14 ms en tramos posterior al arranque.
- PSS final ~290 MB.
- No se detectaron crash, ANR ni error de audio en la ventana corta.

## 13. Optimizaciones adicionales aplicadas sin cambiar UI ni formatos

| Cambio | Archivo | Resultado |
|---|---|---|
| Reduccion de buffers de presentacion | `android/app/src/main/cpp/gl_renderer.{h,cpp}` | Elimina dos vectores secundarios por pantalla y usa un unico upload stacked RGBA; cambia solo propiedad interna |
| Subida GL unica | `gl_renderer.cpp` `OnDrawFrame` | Reemplaza dos `glTexSubImage2D` por una unica subida del framebuffer completo |
| Coalescencia JNI | `jni_bridge.cpp`, `gl_renderer.{h,cpp}` | Evita repetir `requestRender` mientras el frame GL pendiente no haya dibujado |
| Limpieza por memoria baja | `MainActivity.kt`, `RomCache.kt` | Evita cache en memoria de iconos con niveles UI oculto/critico; no borra disco, .sav ni estados |
| Cache de iconos reducida | `RomCache.kt` | Baja el limite LRU de 4 MB a 2 MB |
| APK con librerias extraidas desactivadas | `AndroidManifest.xml` | Permite mantener `.so` empaquetados en el APK y reduce copia de instalacion/espacio temporal |

No se aplicaron DRS, frameskip automatico, JIT de 32 bits ni perfiles automaticos sin medicion real.

## 16. Prueba de carrera de tres minutos en TECNO LG6n

- Juego y escena: Mario Kart DS, Grand Prix 50cc, circuito Desierto Sol-Sol, carrera completa de 3 vueltas (tiempo del juego: 2:49.406).
- Captura: 182 s aproximadamente, con 162 ventanas nativas de rendimiento de un segundo. No se hizo una prueba de resistencia de 60 minutos.
- FPS de emulacion por ventana: media 59.41, mediana 59.8 y minimo 47.6. Hubo 8 ventanas por debajo de 55 FPS, 4 por debajo de 52 FPS; se agruparon en unos 8 segundos y despues se recupero a ~60 FPS.
- Tiempos por ventana: P95 medio 13.82 ms y maximo 25.34 ms; P99 medio 15.02 ms y maximo 34.64 ms. Son promedios/maximos de percentiles por ventana, no percentiles agregados de todos los frames.
- Presentacion: media 1.19 ms por ventana. Durante las ventanas mas lentas la emulacion llego a 47.6 FPS mientras la presentacion tomo ~1.3 ms, lo que apunta al trabajo CPU de emulacion/renderizado 3D por software, no a la subida GLES.
- Configuracion confirmada: SoftRenderer a escala 1x, render 3D threaded activo; hilo `penguinds-3d` con prioridad nice -4 y emulacion nice -10. El rasterizador ya ejecuta en su hilo dedicado.
- PSS: 293-302 MB en siete muestras (media ~298 MB), sin crecimiento monotono durante la captura.
- Audio: AAudio a 48 kHz, burst 256 y buffer de 768 frames. No aparecieron errores ni mensajes de underrun en logcat; esto no sustituye una grabacion o escucha objetiva del audio.
- No hubo crash ni ANR durante la prueba.

Conclusion y limite:

- La captura confirma caidas breves en el trabajo de emulacion bajo carga, aunque la mayor parte del recorrido se mantuvo cerca de 60 FPS. Las optimizaciones de buffers/presentacion existentes no explican el minimo observado.
- En esa captura aun no se habia modificado el rasterizador. La optimizacion local posterior de interpolacion se documenta en la seccion 18.
- No se cambio frameskip, escala ni fidelidad: no hay perfil por funcion que justifique sacrificar exactitud visual o alterar el trabajo del juego.
- No se midio objetivamente el sonido ni la temperatura del dispositivo.

## 17. Ajuste de prioridad del worker 3D de PenguinDS

- `core/src/Platform.cpp`: se elevo la prioridad del worker de `nice -4` a `nice -8`. La busqueda de usos confirma que `Platform::Thread_Create` solo lo utiliza `SoftRenderer3D` en este submodulo. Si Android rechaza el ajuste, PenguinDS registra una advertencia en logcat.
- El build debug se compilo y se instalo en el TECNO LG6n; `ps -T` confirmo `penguinds-3d` a nice -8 y el hilo principal a nice -10.
- Captura posterior de ~182 s: 72 ventanas nativas, FPS medio 59.82, mediana 59.8 y minimo 59.5. P95 medio/maximo por ventana: 13.84/17.95 ms; P99 medio/maximo: 15.86/39.11 ms; presentacion media: 1.34 ms.
- PSS: 283.6-290.5 MB. Sin errores de audio ni crashes en los logs.

La captura posterior no reprodujo el mismo circuito/estado que la anterior y contiene menos ventanas, por lo que no demuestra que la prioridad -8 haya causado la mejora del minimo. El cambio queda como ajuste conservador del worker dedicado, sin regresion visible en esta corrida; hace falta una comparacion A/B del mismo circuito y carga para atribuir una mejora.

## 18. Interpolacion lineal en el rasterizador SoftRenderer3D

- `third_party/melonDS/src/GPU3D_Soft.h`: `Interpolator::Setup` precalcula un reciproco para la distancia en X. La interpolacion lineal usa el producto alto de 128 bits y corrige el cociente para conservar exactamente el resultado de la division entera; en compiladores sin `__int128` se mantiene la division original. La ruta de interpolacion Z no cambia.
- La aritmetica se verifico contra division entera para divisores de 1 a 65,536, con casos frontera y numeradores aleatorios hasta `INT64_MAX`.
- El build debug Android se compilo y desplego al TECNO LG6n. En una corrida de 180 segundos de Mario Kart DS se registraron 180 ventanas de rendimiento: FPS medio 59.18, minimo 43.6; 11 ventanas bajo 55 FPS y 7 bajo 52 FPS. P95 por ventana: media 15.10 ms, maximo 26.01 ms; P99: media 16.19 ms, maximo 29.83 ms. Presentacion: media 1.25 ms.
- No se encontraron mensajes de underrun de audio, crash ni ANR durante esa ventana; esto no verifica subjetivamente la calidad del sonido.

La corrida confirma que la caida bajo carga aun puede alcanzar 43.6 FPS; no demuestra una mejora frente a la captura previa (media 59.41, minimo 47.6), porque no se repitio una comparacion A/B con el mismo estado y carga. La optimizacion conserva la equivalencia numerica, pero su beneficio de rendimiento queda sin demostrar hasta una medicion comparable.

## 19. Inicio de Fase A: comprobacion upstream y lectura en hardware (2026-12-14)

### Base y estado guardado

- El submodulo local `third_party/melonDS` y `origin/master` apuntan ambos a `068ef39083b4983819ee4ee25c748ff4be59f049` (2026-12-10). El tag estable `1.1` apunta a `b86390e4428bf38ce4c1ce0e9ca446d6d25955e8`; la base ya esta en `1.1-86`, no hay commits upstream nuevos que integrar.
- `melonDS-android` y su `melonDS-android-lib` se mantienen como referencias Android; no son la base del submodulo de PenguinDS. Ninguno de sus cambios se incorpora sin medicion equivalente.
- El unico delta local bajo `third_party/melonDS` sigue siendo `src/GPU3D_Soft.h` (reciproco de interpolacion lineal). No se amplia en esta fase: la captura de juego no tiene estado/replay determinista ni A/B del mismo binario y escena para atribuir ganancia.
- El formato de estado actual ya lleva cabecera upstream `MELN` y version interna 14.0 (`SAVESTATE_MAJOR=14`, `SAVESTATE_MINOR=0`). El lector requiere el mismo major y rechaza minors futuros; los campos pueden migrar condicionalmente con `IsAtLeastVersion`. No se cambio el core ni el formato `.state` o `.sav`; por ello esta ejecucion no introduce una nueva incompatibilidad. No se verifico un archivo antiguo real de otra version, y un estado con major distinto no tiene migracion confirmada. Ante carga invalida, el puente retorna fallo y la operacion no borra el archivo; no se debe eliminar ni sobrescribirlo para “migrar”.

### Equipo y configuracion comprobados

- TECNO LG6n, placa/SoC `mt6768`, Mali-G52 MC2; Android 12 / API 31; ABI primaria `arm64-v8a`, RAM fisica reportada 5,880,704 kB (~5.6 GB). Es un dispositivo de Nivel 2 provisional por clase de SoC; no es Nivel 1 de 1-2 GB. La clasificacion de nivel no sustituye pruebas en dispositivos Nivel 1 reales.
- GLES de sistema: 3.2, driver `r32p1-01eac0.2a893c04ca0026c2e6802dbe7d7af5c5`; renderer usado por el nucleo: SoftRenderer a 1x, 3D threaded. GLES solo presenta/composita los frames.
- Se abrio la app ya instalada sin reinstalar, borrar datos ni cambiar preferencias. ROM reconocida por log: Mario Kart DS, codigo `AMCP`. La pantalla observada fue una escena de carrera/demo; circuito, entrada y estado guardado no se identificaron.
- Log de JIT: `active=1`, MaxBlockSize=32, LiteralOpt=1, BranchOpt=1, FastMem=1, pagina 4096, `fastmemSupported=1`, `fastmemEnabled=1`, `ashmemMapped=1`. La compilacion del APK sigue limitada a ARM64, no se midio soporte de ABI de 32 bits.
- Aparece `Failed to allocate memory using ftruncate! (Invalid argument)` durante la creacion de fastmem. En la misma inicializacion el log confirma fastmem habilitada y mapeada; por tanto no se atribuye fallo de JIT a este mensaje, pero queda como aviso de asignacion Android que debe corregirse/verificarse sin alterar el mapeo funcional. No se cambio la implementacion.
- Oboe abrio AAudio, LowLatency, 48 kHz, burst 256, buffer 768. No se observo una linea explicita de underrun en los logs consultados; no es una prueba auditiva ni un contador exhaustivo.

### Lectura de rendimiento actual (no es A/B ni escena catalogada)

Se agregaron 149 ventanas consecutivas de telemetria de aproximadamente un segundo desde el arranque y la escena de carrera/demo. Son percentiles por ventana tomados del log del emulador, no percentiles calculados sobre todos los frames de la ejecucion.

| Medida | Resultado |
|---|---:|
| FPS emulador por ventana | minimo 34.9, mediana 59.8, maximo 64.7 |
| Promedio del tiempo de frame, mediana de ventanas | 14.36 ms |
| P95 por ventana | mediana 16.77 ms; maximo 31.42 ms |
| P99 por ventana | mediana 17.92 ms; maximo 40.55 ms |
| Ventanas con P99 >20 ms | 49 de 149 |
| Frames >16.715 ms, porcentaje por ventana | mediana 5.83% |
| Presentacion GLES, tiempo medio por ventana | mediana 1.31 ms |
| PSS al muestreo | 294 MB (heap nativo reportado ~151 MB) |
| Termica al muestreo | status 0; CPU/GPU 48.2 C, piel 40.0 C |

Durante los picos, el tiempo de presentacion GLES permanecio alrededor de 1.0-1.5 ms, mientras el tiempo de emulacion y sus percentiles subieron. Esto refuerza como hipotesis el trabajo CPU/3D del SoftRenderer, pero no identifica el subsistema causante: no hubo Perfetto por hilo, replay, escena/circuito confirmado, temperatura sostenida ni comparacion antes/despues. El muestreo termico es puntual, no una prueba de throttling.

### Puerta de la actualizacion

Decision: **no actualizar ni reescribir melonDS**. El SHA local ya es el `master` upstream observado; una sincronizacion no cambiaria el codigo. El binario instalado inicia el juego y conserva JIT/fastmem. No se modificaron savestates, `.sav`, claves de ajustes, UI ni dependencias. La optimizacion previa de interpolacion permanece sin evidencia comparativa suficiente y requiere A/B determinista antes de aceptarse como mejora. No se declara cumplida la meta de rendimiento; la escena de carrera/demo aun tuvo minimos de 34.9 FPS y P99 por ventana de hasta 40.55 ms.

## 20. Fase B: deteccion de capacidades del dispositivo (2026-12-14)

La app consulta GLES mediante un contexto EGL pbuffer temporal en `Dispatchers.IO`; el resultado se escribe en logcat y no cambia la configuracion, el renderer, `.sav` ni savestates.

| Capacidad observada en TECNO LG6n | Resultado |
|---|---|
| Android | 12 / API 31 |
| EGL / GLES | EGL 1.0; OpenGL ES 3.2 |
| GPU / driver GLES | ARM Mali-G52 MC2 / `v1.r32p1-01eac0.2a893c04ca0026c2e6802dbe7d7af5c5` |
| Ruta grafica activa | OpenGL ES; el render 3D del juego puede usar Software o el renderer OpenGL ES de melonDS |

La capacidad EGL/GLES observada no demuestra por si sola rendimiento o estabilidad de OpenGL ES en otras familias de GPU. Si la inicializacion del renderer falla, melonDS restaura Software.

La auditoria del renderer OpenGL upstream encontro otra incompatibilidad: `ComputeRenderer3D` construye shaders con `#version 430 core` y llama a compute/SSBO desktop GL. GLES 3.2 del telefono no ejecuta esos shaders tal cual; hace falta portar el codigo a GLSL ES, adaptar funciones/recursos y resolver el acceso al contexto EGL desde el hilo de emulacion. El renderer no se puede activar con solo cambiar `ENABLE_OGLRENDERER`.

El siguiente umbral para esta fase es implementar un backend real detras de la abstraccion de melonDS, comprobar paridad de imagen/guardados y ciclo de vida de superficie, y comparar con Software en una escena reproducible. La sonda por si sola no completa la Fase B ni habilita una comparacion de rendimiento.

## 21. Perfil y prueba A/B headless de Software (2026-12-14)

- Equipo y ROM: TECNO LG6n, Mario Kart DS (`benchmark_mkds.nds`). Runner headless ARM64, JIT y render 3D threaded activos, escala 1x, RTC sin sincronizar; 10.800 frames desde arranque en frio, sin savestate ni entradas (`replayFrames=0`). La captura final confirma que el juego llega a un demo automatico de carrera en una pista desertica; no es una carrera controlada ni una medicion de FPS de la app.
- Perfil `simpleperf`: 2.557 muestras, sin perdidas. Entre los simbolos con mayor coste: `SoftRenderer3D::RenderPolygonScanline` 10,87%, `RenderPixel` 6,70%, `SoftRenderer2D::DrawBG_Text<false>` 8,92% y `SoftRenderer2D::DrawScanline` 7,45%. El callback de benchmark tambien aparece en el perfil; el tiempo por frame se toma al entrar al callback, antes de calcular y escribir hashes.

| Corrida | FPS throughput | Frame medio | P95 | P99 | Frames >16,715 ms |
|---|---:|---:|---:|---:|---:|
| Base | 87,4 | 10,207 ms | 14,385 ms | 18,941 ms | 2,31% |
| Candidato temporal | 86,6 | 10,316 ms | 14,567 ms | 18,220 ms | 2,16% |

- Se probo un retorno temprano en `RenderPixel` para poligonos de blend normal sin textura. Los hashes superior e inferior coincidieron en los 10.800 frames; hash final `top=941d711ccffebdbe`, `bottom=25e9ef53324803b6`.
- El candidato no se conserva: el tiempo medio emparejado empeoro 0,109 ms; fue mas lento en 7.835 frames y mas rapido en 2.964. P99 y el porcentaje sobre 16,715 ms mejoraron ligeramente, pero una corrida por version y un throughput menor no prueban una ganancia reproducible.
- La ruta rapida para poligonos sin textura no se retuvo y `GPU3D_Soft.cpp` queda sin cambios locales. Para elegir otro cambio se necesita perfilar una escena reproducible de gameplay; el replay disponible solo contiene entradas sin pulsaciones y no representa una carrera controlada.

## 22. Perfil de CPU dentro del demo automatico de carrera

- Se adjunto `simpleperf` al runner entre los segundos 90 y 110 de la ejecucion de 10.800 frames; el framebuffer final de esa corrida muestra el demo automatico de carrera. Se registraron 66.060 muestras y no hubo perdidas.
- Simbolos principales: `SoftRenderer3D::RenderPolygonScanline` 15,52%, `RenderPixel` 11,48%, `SoftRenderer2D::DrawBG_Extended<false>` 6,25%, `SoftRenderer3D::RenderPolygons` 5,67% y `SoftRenderer2D::DrawScanline` 4,95%. El callback de benchmark represento 5,20%.
- El perfil identifica el rasterizador 3D por software como el mayor objetivo medido en esta corrida. El demo automatico es reproducible desde arranque en frio y puede servir para A/B sin savestate; una entrada controlada solo seria necesaria para comparar una carrera jugada por una persona.
- El call graph confirma que `DrawBG_Extended<false>` es el principal subcamino 2D. `TextureLookup` no aparece como simbolo top independiente; ademas, el comentario upstream en el ajuste de wrapping indica que su microoptimizacion aporta poco. No se justifica una cache de texturas ni cambios de fidelidad sin una nueva medicion.

## 23. Evaluacion de flags precalculados en RenderPixel

- Se precalcularon modo de mezcla, alpha, uso de textura y highlight una vez por poligono/scanline y se pasaron empaquetados a `RenderPixel`. El runner ARM64 Release compilo y los hashes por frame coincidieron en ambos pares de 10.800 frames.

| Par | FPS base/candidato | Frame medio base/candidato | P99 base/candidato |
|---|---:|---:|---:|
| 1 | 84,4 / 82,0 | 10,610 / 10,938 ms | 20,179 / 29,759 ms |
| 2 | 82,8 / 82,8 | 10,828 / 10,837 ms | 21,745 / 18,096 ms |

- En conjunto, el candidato fue 0,168 ms mas lento por frame (1,57%). La propia base vario 0,218 ms entre pares consecutivos, por lo que no se atribuye el cambio a una regresion cierta; tampoco hay mejora reproducible que justifique conservarlo.
- Se retiro el cambio de `RenderPixel`; `GPU3D_Soft.cpp` queda sin esta optimizacion y se conserva intacta la modificacion previa de interpolacion en `GPU3D_Soft.h`.

## 24. Validacion de savestate y replay en Android (2026-12-15)

- Se uso el state de Mario Kart DS proporcionado en `Downloads/Roms`, junto a la ROM europea y `replay.csv`. La cabecera `MELN` declara version 14.0 y 19,481,997 bytes, igual al tamano real; coincide con `SAVESTATE_MAJOR/MINOR` del core actual.
- El runner headless ARM64 se compilo temporalmente con NDK 28.2 y se ejecuto en el TECNO LG6n (Android 12/API 31). `LoadStateFromFile` acepto el state despues de cargar la ROM. El replay tiene 600 frames consecutivos (0-599), sin botones ni tacto.
- Dos corridas JIT=1 y render 3D threaded produjeron hashes iguales en cada uno de los 600 frames (cero diferencias). Hash final: top `65c65b714a02b1bd`, bottom `dd794f868b57aadb`. El modo sin JIT tambien termino correctamente y produjo el mismo hash final.
- Un probe temporal con EGL pbuffer confirmo en Mali-G52 la ejecucion de un compute shader ES 3.2 con SSBO, `glDispatchCompute` y `glDispatchComputeIndirect`; fue una prueba de capacidad, no del codigo o shaders de melonDS.
- Se intento compilar las 33 variantes Compute upstream despues de cambiar solo el prologo a `#version 320 es` y agregar precision alta. Solo 1/33 enlazo; las otras fallaron por conversiones implicitas `int`/`uint` en tablas/constantes y operaciones con `gl_GlobalInvocationID`. Con conversiones temporales en el probe se alcanzo 4/33, pero quedaron mas errores de tipos y parametros `readonly` de SSBO. Portar el prologo no basta; cada cambio de tipos debe conservar la paridad del renderer. El probe no altero los shaders del repo.

| Corrida headless en dispositivo | Tiempo de 600 frames | Promedio por frame | P95 | P99 | Frames >16.715 ms |
|---|---:|---:|---:|---:|---:|
| JIT=1, repeticion A | 11.42 s (52.6 FPS) | 17.77 ms | 21.01 ms | 26.73 ms | 55.83% |
| JIT=1, repeticion B | 11.89 s (50.4 FPS) | 18.56 ms | 23.22 ms | 25.95 ms | 67.33% |

Estas corridas validan que el state y replay sirven para reiniciar una escena determinista en el core, pero son un smoke test headless de Software: no incluyen GLSurfaceView ni miden GLES/OpenGL. Los tiempos varian y no se usan como resultado A/B de rendimiento; la prueba no demuestra paridad visual del renderer GPU.

## 25. Perfil del renderer GLES y comprobaciones de framebuffer (2026-12-15)

- La preferencia persistida del dispositivo todavia era Software. Se selecciono OpenGL en Video y el log del mismo arranque confirmo `Renderer selected: GLES OpenGL`; los perfiles anteriores de `SoftRenderer3D` no correspondian a OpenGL.
- En el TECNO LG6n se capturaron perfiles `simpleperf` de 30 s a 500 Hz durante el demo de Mario Kart DS. Ambos tuvieron cero muestras perdidas. `GLRenderer::GetFramebuffers` aparecio como coste relevante en el hilo de emulacion y la funcion incluye dos `glReadPixels`, conversion de pixels y comprobaciones de framebuffer por capa.

| Perfil | Muestras totales | Muestras hilo emulador | `GetFramebuffers` en ese hilo | `GLThread` | Driver Mali |
|---|---:|---:|---:|---:|---:|
| Antes | 15.652 | 10.676 (71,96%) | 4,02% (502 muestras) | 11,69% | 11,19% |
| Despues | 15.937 | 11.559 (76,26%) | 2,38% (274 muestras) | 9,17% | 9,08% |

- `third_party/melonDS/src/GPU_OpenGL.cpp` ahora valida al cambiar la escala la completitud de las cuatro combinaciones de textura/capa y conserva `GL_COLOR_ATTACHMENT0` como read buffer. Se quitaron `glCheckFramebufferStatus` y `glReadBuffer` redundantes de la ruta por frame; el readback y la conversion de color no cambiaron.
- La pantalla del juego volvio a presentar colores y texturas correctos y el build debug se instalo. El FPS siguio cerca de 59,8-59,9 tanto antes como despues, limitado por el ritmo de pantalla; por la diferencia de punto/estado de la carrera no se atribuye una mejora global de FPS a este cambio. El perfil indica una reduccion del coste relativo de `GetFramebuffers`, no una comparacion A/B determinista.
## 26. Presentacion GLES con textura compartida (2026-12-15)

- En Android, el renderer OpenGL publica directamente la textura `GL_TEXTURE_2D_ARRAY` final de melonDS. El contexto de `GLSurfaceView` espera el fence productor y presenta las capas de ambas pantallas; devuelve un fence consumidor antes de que el hilo de emulacion reutilice esa textura.
- Se corrigio un caso de pantalla negra al salir y volver a abrir un juego despues de cambiar de renderer: `NativeBridge.destroy()` ahora destruye el contexto EGL secundario tras parar el hilo de emulacion. La siguiente `GLSurfaceView` crea un contexto nuevo compartido con su contexto actual. En el TECNO se verifico imagen correcta en dos sesiones OpenGL consecutivas.
- La ruta normal de OpenGL ya no llama a `GetFramebuffers()` ni copia el frame por CPU. Al cambiar la escala, melonDS espera los fences consumidores antes de reasignar las texturas compartidas.
- Software conserva el callback CPU existente. Durante fast-forward se omite la presentacion de frames para evitar readback/subida por frame y se muestra el siguiente frame normal al terminar.
- Se comprobo en el TECNO LG6n una imagen de juego correcta cerca de 59,8 FPS y ~1,1 ms por presentacion en las pruebas iniciales; el build posterior registro aproximadamente 0,8-1,1 ms por presentacion. Se guardo un estado nuevo en la ranura 2 y su miniatura muestra la pantalla del juego; la captura puntual de miniatura mantiene el readback bajo demanda.
- Tras desplegar el build actualizado, se comprobo la pausa/reanudacion del juego, el ciclo de background/foreground, fast-forward y el renderer Software. Software presento correctamente el menu de Mario Kart; se restauro OpenGL y tambien volvio a mostrar el juego tras salir y reabrirlo.
- El resultado confirma funcionamiento visual y del guardado, no una mejora global de FPS: la presentacion sigue limitada a la frecuencia de pantalla y no se hizo una comparacion A/B determinista del consumo de CPU/GPU. Software conserva su ruta de buffers CPU y copia de subida.

## 27. Aislamiento del contador FPS en Compose (2026-12-15)

- El estado y el sondeo de 500 ms del contador FPS se movieron a `FpsCounterOverlay` en `EmulatorScreen.kt`. Las actualizaciones del contador ya no invalidan la composicion de toda la pantalla; el overlay sigue mostrando 0 FPS cuando se pausa.
- Se compararon dos trazas Perfetto de unos 10 s en el TECNO LG6n: antes (10,017 s) y despues (10,032 s). Ambas registraron cero eventos perdidos y cero LMK. La escena de carrera no fue identica, por lo que estos datos muestran una señal localizada, no una comparacion A/B controlada.

| Medicion | Antes | Despues |
|---|---:|---:|
| `Recomposer:recompose` (cantidad; total; media; maximo) | 10; 174,85 ms; 17,48 ms; 22,85 ms | 10; 88,77 ms; 8,88 ms; 12,90 ms |
| `AndroidOwner:measureAndLayout` (cantidad; total; media; maximo) | 9; 57,33 ms; 6,37 ms; 8,89 ms | 6; 43,07 ms; 7,18 ms; 9,15 ms |
| Frames de la capa de la app con `App Deadline Missed` (cantidad; media; maximo) | 9; 37,14 ms; 46,06 ms | 6; 31,27 ms; 34,21 ms |

- En ambas trazas, los frames de la app marcados tarde coinciden en el tiempo con slices de recomposicion. En la traza posterior hubo 10 recomposiciones y 6 frames tardios; aun queda trabajo de UI asociado a esos intervalos.
- `android_frames` no produjo filas para estas trazas. Los conteos de frames anteriores vienen de `actual_frame_timeline_slice`, filtrado por el proceso y la capa `TX - com.penguinds.app/com.penguinds.emu.MainActivity#0`; por tanto, no se presenta una tasa global de frames perdidos.
- La duracion total de `Recomposer:recompose` bajo aproximadamente 49%, pero las carreras distintas impiden atribuirle de forma concluyente la reduccion de frames tardios o afirmar una mejora global de FPS. En el dispositivo se comprobo que el overlay se actualiza y que el juego sigue funcionando al pausar y reanudar.
