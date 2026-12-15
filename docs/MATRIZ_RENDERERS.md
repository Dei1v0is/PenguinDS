# Matriz de renderers y dispositivos

Fecha: 2026-12-15. Esta matriz separa lo implementado de lo no medido y no asigna rendimiento inventado. Android mantiene dos rutas 3D: Software y OpenGL ES.

## Estado de implementacion

| Ruta | Estado comprobado | Resolucion | Medicion comparable |
|---|---|---|---|
| Software 3D | melonDS `SoftRenderer`, con render por hilos configurable. | Fija: 256x192 por pantalla DS. | Hay mediciones historicas en `docs/ANALISIS_RENDIMIENTO.md`, pero no una comparacion A/B reproducible por escena. |
| OpenGL ES 3D | melonDS `GLRenderer`; se activa con contexto EGL compartido. Si la inicializacion falla, `GPU::SetRenderer` usa `SoftRenderer` como respaldo. | Fija: 256x192 por pantalla DS. | Verificado historicamente en TECNO LG6n/Mali-G52; no hay una matriz A/B comparable por escena. |

La seleccion de renderer ofrece unicamente **OpenGL** y **Software**. La resolucion interna queda fija en la resolucion nativa de Nintendo DS; se eliminaron sus opciones de escalado. El arreglo de pantallas, su encuadre y el tamano de los controles tactiles son ajustes de presentacion independientes y se conservan.

El fallback OpenGL a Software ya existe en melonDS y queda registrado en logcat. La interfaz aun no presenta un aviso visible al usuario cuando ocurre el fallback.

## Cobertura disponible

| Nivel | Familia GPU | Software | OpenGL ES | Dispositivo de referencia |
|---|---|---|---|---|
| Baja | Adreno, Mali, PowerVR, Xclipse | Sin medir | Sin medir | Pendiente |
| Media | Adreno, Mali, PowerVR, Xclipse | Sin matriz A/B | TECNO LG6n: Mali-G52 MC2; sin A/B controlado | TECNO LG6n conectado, pantalla bloqueada durante esta auditoria |
| Alta | Adreno, Mali, PowerVR, Xclipse | Sin medir | Sin medir | Pendiente |

El TECNO LG6n tiene 5.6 GB de RAM, SoC MT6768, Android 12/API 31 y GLES 3.2. Se clasifica provisionalmente como gama media por la plataforma; no se infieren resultados para otras familias de GPU.

## Mediciones historicas (no son una matriz A/B)

Fuente: `docs/ANALISIS_RENDIMIENTO.md`. Las corridas historicas no equivalen a comparaciones controladas entre renderers.

| Corrida/escena registrada | Resultado registrado | Limitacion |
|---|---|---|
| Mario Kart DS, Desierto Sol-Sol, Grand Prix 50cc, 3 vueltas (~182 s) | Media 59.41 FPS; minimo 47.6 FPS; P95 maximo por ventana 25.34 ms; P99 maximo por ventana 34.64 ms; presentacion media ~1.19 ms. | Sin estado/replay archivado; percentiles calculados por ventanas de 1 s. |
| Corrida posterior con prioridad del worker 3D (~182 s) | Media 59.82 FPS; minimo 59.5 FPS. | Escena/estado y duracion no controlados igual que la corrida anterior. |
| PenguinDS instalado, arranque en Mario Kart DS y carrera/demo observada (149 ventanas, 2026-12-14) | FPS/ventana min/mediana/max 34.9/59.8/64.7; P95 mediano por ventana 16.77 ms; P99 mediano 17.92 ms; presentacion GLES mediana 1.31 ms; PSS puntual 294 MB. | Sin replay ni A/B; percentiles por ventana y temperatura puntual. |

No hay medicion agregada de P99.9, prueba sostenida de 60 minutos, perfiles de GPU por familia ni conteo validado de frames lentos para todas las escenas solicitadas. La pantalla del TECNO estaba bloqueada durante esta auditoria, por lo que no se pudo repetir la escena como baseline actual.

## Criterio para cambiar defaults

Mantener OpenGL ES como predeterminado para instalaciones nuevas y conservar preferencias validas. No asignar defaults por familia de GPU ni declarar una ganancia sin comparar el mismo dispositivo, escena, entradas y duracion; registrar tiempo por frame, percentiles, memoria, temperatura y validacion visual/audio.
