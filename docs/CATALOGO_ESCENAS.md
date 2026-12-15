# Catalogo inicial de escenas problematicas

Estado: inicial. Este catalogo no sustituye estados guardados ni replays. Las escenas siguientes solo pueden confirmar una causa despues de una reproduccion identica con el mismo juego, estado, entrada y dispositivo.

| ID | Juego | Lugar/escena | Estado/replay | Hardware objetivo | Estado de medicion |
|---|---|---|---|---|---|
| MKDS-SUN-DESERT-GP50 | Mario Kart DS | Grand Prix 50cc, Desierto Sol-Sol, carrera completa de tres vueltas | Pendiente de exportar a un archivo y grabacion reproducible; el dispositivo conserva una corrida historica pero no un estado/replay archivado | TECNO LG6n, Android 12/API 31, ARM64 (solo referencia); Niveles 1/2/3 pendientes | Hay 182 s historicos y un pico observado hasta 43.6-47.6 FPS segun corrida; no es comparacion A/B ni baseline por estado. |
| PENDIENTE-USUARIO | Por indicar | Lugar que el usuario indique | Requeridos: savestate justo antes de cargar la escena y replay de entrada; no se copian ni descargan ROM/estado ajenos | Por dispositivo real del usuario | Pendiente |
| PENDIENTE-HOMEBREW | ROM homebrew libre | 2D ligero, 3D pesado y doble pantalla | Pendiente de seleccionar ROM licenciada libremente | Arm64, Niveles 1/2/3 | Pendiente |

## Requisitos del registro

- Juego identificado por nombre, region y revision si el usuario aporta una copia legal.
- Estado guardado inmediatamente antes de la escena y sin RNG dependiente no reproducible.
- Grabacion de entrada en un formato propio, sin modificar el emulador ni depender de binarios DraStic.
- Un savestate es opcional: `penguinds_headless ROM.nds --frames 10800` arranca desde reset, con botones sueltos;
  para reproducir una escena se puede añadir `--replay entrada.csv` y, si se dispone de uno, `--state escena.state`.
  Tambien se pueden fijar `--jit 0|1` y `--threaded-render 0|1`. El CSV contiene una fila por frame
  (`frame,buttons,touch_x,touch_y,touch_down`), indices consecutivos desde 0 y valores decimales; la mascara
  de botones usa los bits de `penguinds::Button`. La ROM, el estado y el replay se leen, pero el runner no lee ni
  modifica `.sav`; usa RTC no sincronizado y reporta configuracion, tiempos y hashes por frame. Sin estado,
  solo se acepta una corrida como repetible despues de confirmar que sus hashes coinciden entre arranques.
- Captura Perfetto/ATrace y logcat de arranque/fallo.
- Mismo firmware, JIT, resolucion, renderer, filtro, diseño y estado termico para todos los intentos.
- Medidas: promedio, P95, P99, P99.9, maximo, cuenta de frames >20 ms, PSS pico, CPU por hilo, temperatura a 30 minutos y sonido.

## Supuestos iniciales y atribucion

La captura actual apunta al trabajo de emulacion/rasterizado 3D por software: la presentacion GLES solo tomo alrededor de 1-1.5 ms por ventana y no aparecieron underruns logueados. No se atribuye formalmente a JIT, compilacion de shaders/pipelines, espera del hilo de render, texturas, GC, ROM SAF, temperatura o CPU lenta sin trazas y comparacion A/B repetida.
