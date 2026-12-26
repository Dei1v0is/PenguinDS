# Diagnóstico y soporte de PenguinDS

## Ubicación y activación
- **Ajustes → Diagnóstico y soporte** (`Settings → Diagnostics and support`).
- Interruptor **“Registrar diagnóstico”** desactivado por defecto.
- Antes de iniciar, el usuario debe seleccionar o crear una carpeta mediante SAF (`ACTION_OPEN_DOCUMENT_TREE`). El permiso URI se persiste entre reinicios; si la carpeta se elimina, se revoca el permiso o baja el espacio libre, la grabación se detiene de forma segura sin redirigir la salida silenciosamente.
- La grabación comienza **en el instante en que se activa el interruptor**. No captura eventos anteriores.
- Un indicador discreto (`DIAG`) aparece en pantalla durante la emulación mientras la grabación está activa.

## Límites y retención
- **Duración máxima:** presets `5 / 15 / 30 / 60 min` o `Sin límite` (valor por defecto: `15 min`, tope duro de seguridad interno: `240 min`).
- **Tamaño máximo:** presets `50 / 100 / 250 MB` (valor por defecto: `100 MB`, tope duro: `500 MB`).
- **Margen de espacio libre:** se comprueba antes de abrir, durante el bucle de escritura y antes de generar el ZIP (`128 MiB` mínimos libres).
- **Rotación de archivos:** `samples.jsonl` y `events.jsonl` rotan al superar `8 MiB`.
- **Pausa automática:** el muestreo periódico (por defecto cada `1000 ms`) se suspende cuando la app pasa a pausa o segundo plano.

## Estructura del paquete
```text
penguinds-diag-AAAAMMDD-HHMMSS/
  manifest.json        # versión del esquema, límites, fechas UTC, motivo de cierre, archivos
  device.json          # build, API Android, modelo, fabricante, SoC, ABIs, pantalla, RAM, almacenamiento, batería, térmico, GPU
  summary.txt          # resumen legible por humanos
  sesiones/
    <sessionId>/
      events.jsonl     # eventos discretos (ciclo de vida, viewport/EGL, ROM hash, mic, permisos, errores)
      samples.jsonl    # muestras periódicas (rendimiento, audio, mic, GPU/GL, texcache, JIT, CPU/mem, multijugador)
      summary.json     # resumen final con FPS medio, 1% low, mín/máx y muestras descartadas
  crashes/             # crashes Java y nativos importados de la ejecución previa (si existen)
```

Al pulsar **Compartir paquete de diagnóstico**, se genera un archivo `.zip` bajo demanda en `cacheDir/diagnostics_exports/` (tope `256 MiB`) y se comparte mediante `FileProvider` (`exported="false"`, `grantUriPermissions="true"`). No se sube nada automáticamente.

## Métricas capturadas
- **Dispositivo y build:** `appVersion`, `versionCode`, Android/SDK, fabricante, modelo, `SoC` (API 31+), ABIs, densidad, resolución, tasa de refresco, RAM total/libre, almacenamiento libre, batería y estado térmico.
- **Sesión:** hash corto (`SHA-256`) de la ROM (nunca ruta completa ni nombre de archivo), presencia de BIOS, backend (`software+gles3`), JIT activo y rol multijugador.
- **Rendimiento:** `emuFps`, `speedPct`, `presentFps`, `frameAvgMs`, `p50/p95/p99`, `1% low` en resumen, `cpuBusyPct`, `skippedFrames/skippedPct`.
- **Audio y micrófono:** `audioActive`, `audioRate`, `audioBufFrames`, `audioQueuedFrames`, `audioLatencyMs`, `audioUnderruns`, `audioXRuns`, `micStatusCode` (`0=off, 1=opening, 2=Oboe, 3=AudioRecord, 4=error/denegado`), `micRate`.
- **GPU y render:** `vendor`, `renderer`, `glesVersion`, muestra acotada de extensiones, `maxTextureSize`, `glDrawCalls`, `glTexUploads`, `glShaderCompiles`, `glShaderFailures`, `glShaderCacheHits/Misses`, `glErrors`, memoria estimada de texturas/FBOs. La **utilización de GPU (%)** se marca explícitamente como no disponible (`gpuUtilizationAvailable: false`) porque Android no expone una API pública fiable entre drivers.
- **Caché de texturas software y JIT:** `texCacheHits/Misses/Evictions/Invalidations/Bytes/Entries`; `jitEnabled`, `jitCompiled`, `jitRestored`, `jitInvalidations`, `jitResets`, `jitCompileTimeNs`.
- **CPU y memoria:** `procRssKb`, `procVmHwmKb`, `procUtimeTicks`, `procStimeTicks`, `procThreads`, `processCpuPctEst`, Java heap, native heap, RAM disponible y `lowMemory`.
- **Ciclo de vida y pantalla:** `activity_start`, `app_paused`, `app_resumed`, `activity_stop`, `config_changed`, `window_focus`, `layout_changed` (w/h/insets/cutout), `egl_surface_created/changed`.
- **Multijugador (sin PII):** rol (`host`/`client`/`none`), versión de protocolo (`5`), transporte (`udp_lan`), hash efímero por sesión (`mpSessionHash`, con salt aleatorio por proceso), `mpPeerCount`, `mpRttMs`, `mpLossPct`, `mpKbps`, `mpQueueDepth`, `mpReconnectOrKfReq`, `mpErrorCode`.

## Privacidad y sobrecoste
- **Nunca registra:** audio del micrófono, capturas/contenido de pantalla, pulsaciones concretas, IPs, direcciones MAC, SSID/BSSID, rutas completas de ROM, nombres de archivo personales ni identificadores persistentes.
- **Sobrecoste desactivado:** una única lectura atómica relajada (`g_enabled` en C++ y `recordingAtomic` en Kotlin). Sin I/O, sin locks y sin asignaciones en los hilos de emulación, render, audio o red.
- **Colas acotadas:** buffer circular lock-free de `128` eventos en nativo (`g_dropped`) y `ArrayBlockingQueue(512)` en Kotlin (`droppedEventsAtomic`). Los eventos/muestras que no caben se descartan contando el total.

## Captura de crashes
- **Java/Kotlin:** `UncaughtExceptionHandler` escribe un JSON acotado (`stackTrace <= 8192` chars) en `filesDir/diagnostics_pending_crash/` y siempre delega en el handler previo.
- **Nativo (C/C++):** manejador `sigaction` con `sigaltstack` (`32 KiB`) que escribe solo con `write()` async-signal-safe (sin `malloc`, locks ni `stdio`) sobre un descriptor preabierto (`native_crash.log`) y reenvía la señal al handler previo / por defecto. En Android gestiona `SIGABRT`, `SIGILL`, `SIGFPE` y `SIGTRAP` sin interceptar `SIGSEGV`/`SIGBUS` para no interferir con `ART/libsigchain` ni con `ARMJIT_Memory` (FastMemory); los `SIGSEGV`/`SIGBUS` reales siguen siendo registrados por `debuggerd`/`tombstoned`.
- Al iniciar una grabación posterior, se importan los archivos pendientes a `crashes/` y se marca `previous_session_abnormal.json` si existía un marcador de sesión activa.

## Plan de verificación manual recomendado (fase de pruebas posterior)
1. **Micrófono — Mario Party DS** (p. ej. minijuegos de soplido):
   - Seleccionar **Micrófono del dispositivo** en Ajustes → Audio.
   - Iniciar el juego sin conceder permiso primero: comprobar que no bloquea el arranque, aparece el indicador discreto de permiso necesario y al concederlo se activa `MIC` (verde) solo cuando el juego abre el ADC (`SPI.cpp` / `Mic::Start`).
   - Soplar en el micrófono: verificar respuesta en juego, cierre del indicador al salir del minijuego (~3 s de margen), cierre inmediato al pausar la app y comportamiento seguro con auriculares/Bluetooth y al revocar el permiso desde Ajustes del sistema.
2. **Segundo título con micrófono** (p. ej. *Nintendogs*, *The Legend of Zelda: Phantom Hourglass* o *New Super Mario Bros.* en menús/puzzles de voz): repetir el ciclo permiso denegado → concedido → pausa → reanudación → desconexión de auriculares.
3. **Ciclo de vida/viewport/diagnóstico:** activar grabación, jugar, rotar, usar pantalla dividida, salir/volver varias veces, detener y compartir ZIP; comprobar `events.jsonl` (`layout_changed`, `egl_surface_*`, `app_paused`, `app_resumed`) y `summary.txt`.
