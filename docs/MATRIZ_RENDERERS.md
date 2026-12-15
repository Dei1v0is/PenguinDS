# Matriz de renderers y dispositivos

Fecha: 2026-12-15. Esta matriz separa lo implementado de lo no medido; no asigna rendimiento inventado ni declara paridad visual. OpenGL ES es la seleccion predeterminada porque ya es la ruta usada en Android cuando hay contexto EGL; Software sigue disponible como fallback y opcion explicita. Las preferencias existentes usan `video_renderer`; no se cambia ninguna clave.

## Estado de implementacion

| Ruta | Estado comprobado en el codigo | Resolucion / filtro | Benchmark comparable |
|---|---|---|---|
| Software 3D | Opcion disponible; melonDS `SoftRenderer` por hilos. | Escala interna nativa 1x. La opcion 2x aparece desactivada para este renderer; 0,75x es escalado de presentacion, no una reduccion del trabajo 3D. Nearest/Linear se aplican al presentar. | Hay mediciones historicas, pero no un baseline A/B por escena/renderer ni replay registrado. |
| OpenGL ES 3D | Opcion disponible; melonDS `GLRenderer` se crea en el hilo de emulacion con el contexto EGL compartido. La seleccion se respeta desde Video; si falta EGL o falla la inicializacion, melonDS conserva el fallback Software. | Escala interna nativa 1x actualmente; Nearest/Linear se aplican al presentar. | Verificado en TECNO LG6n/Mali-G52 con juego en ejecucion; no hay baseline A/B comparable por escena ni replay registrado. |
| Vulkan 3D | No implementado. No existe backend Vulkan, puente JNI, swapchain ni ruta de recuperacion de `VkDevice`. | No aplica. | Ninguno. |

El selector de Video ofrece **OpenGL** y **Software**. La ruta OpenGL se intenta cuando hay un contexto EGL actual y ante fallo se mantiene o restaura Software. Vulkan sigue desactivado porque no existe backend Vulkan DS.

Las sondas previas sobre variantes upstream de escritorio no son equivalentes al `GLRenderer` GLES integrado en esta aplicacion. El renderer Compute sigue siendo experimental: requiere GLES 3.2 y shaders compatibles, y no se ofrece como opcion.

En el TECNO, un contexto EGL pbuffer ejecuto correctamente un shader minimo `#version 320 es` con SSBO y dispatch directo e indirecto. Esto confirma capacidades GLES 3.2 necesarias del dispositivo, pero no la compatibilidad del pipeline upstream: al compilar sus 33 variantes con perfil ES 3.2 y precision alta, solo 1 enlazo. Un intento aislado con algunas conversiones temporales subio a 4/33; las restantes aun fallaron por tipos `int`/`uint` y parametros `readonly` de SSBO. No se conservo ninguna conversion en el renderer.

## Cobertura disponible

| Nivel | Familia GPU | Software | OpenGL 3D | Vulkan 3D | Default para instalaciones nuevas |
|---|---|---|---|---|---|
| 1 (1-2 GB) | Adreno | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 1 (1-2 GB) | Mali | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 1 (1-2 GB) | PowerVR | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 1 (1-2 GB) | Xclipse | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 2 (media) | Adreno | No identificado | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 2 (media, provisional por SoC) | Mali | TECNO LG6n: Mali-G52 MC2, MT6768; disponible, sin A/B | Verificado en TECNO LG6n; falta matriz A/B | No implementado | OpenGL (ruta existente; falta A/B) |
| 2 (media) | PowerVR | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 2 (media) | Xclipse | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 3 (alta) | Adreno | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 3 (alta) | Mali | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 3 (alta) | PowerVR | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |
| 3 (alta) | Xclipse | Sin dispositivo / escena repetible | Implementado; sin medir en esta familia | No implementado | OpenGL; falta medir |

El TECNO LG6n tiene 5.6 GB de RAM (no es Nivel 1), SoC MT6768 y GPU Mali-G52 MC2; se clasifica provisionalmente como Nivel 2 por su plataforma de gama media, no por RAM. Android 12/API 31; GLES 3.2, driver `r32p1-01eac0.2a893c04ca0026c2e6802dbe7d7af5c5`; Vulkan 1.1.177 con `VK_KHR_surface`, `VK_KHR_android_surface` y timeline semaphores disponibles. La deteccion de capacidades no implica paridad visual, rendimiento ni estabilidad en otras familias. Requiere otros dispositivos de Nivel 1 y 3 para cubrir la matriz.

La sonda de capacidades consulta GLES mediante un contexto EGL temporal y enumera el loader, dispositivo fisico, version y extensiones Vulkan en un worker de IO. El resultado se registra en logcat al iniciar; no cambia el renderer, preferencias ni archivos de guardado. Para el detalle del equipo conectado y sus limites, ver la seccion 20 de `docs/ANALISIS_RENDIMIENTO.md`.

## Mediciones existentes (no son una matriz A/B)

Fuente: `docs/ANALISIS_RENDIMIENTO.md`, secciones 14-18. Dispositivo: TECNO LG6n, Android 12/API 31, ARM64, RAM fisica reportada 5,6 GB. Las corridas historicas no equivalen a una comparacion controlada entre renderers.

| Corrida/escena registrada | Resultado que se puede reutilizar | Limitacion |
|---|---|---|
| Mario Kart DS, Desierto Sol-Sol, Grand Prix 50cc, 3 vueltas (~182 s) | Media FPS por ventana 59,41; minimo 47,6. P95 maximo por ventana 25,34 ms; P99 maximo por ventana 34,64 ms. Presentacion media ~1,19 ms. PSS 293-302 MB. | No hay estado/replay archivado. P95/P99 son percentiles por ventanas de 1 s, no percentiles agregados de todos los frames. |
| Corrida posterior con prioridad del worker 3D, ~182 s | Media FPS 59,82; minimo 59,5. | Escena/estado y duracion efectiva no controlados igual que corrida previa; no atribuye causalidad a la prioridad. |
| Corrida posterior a cambio de interpolacion, 180 s | Media FPS 59,18; minimo 43,6. | No es A/B identico; no demuestra la ganancia de la modificacion local. |
| PenguinDS instalado, arranque en Mario Kart DS y carrera/demo observada, 149 ventanas de ~1 s (2026-12-14) | GLES OpenGL seleccionado; FPS/ventana min/mediana/max 34,9/59,8/64,7; mediana de P95 por ventana 16,77 ms (max 31,42); mediana de P99 por ventana 17,92 ms (max 40,55); 49/149 ventanas con P99 >20 ms; presentacion GLES mediana 1,31 ms; PSS puntual 294 MB; sensores CPU/GPU 48,2 C. | Circuito/estado/entrada no identificados, sin replay ni A/B. P95/P99 son de cada ventana de 1 s, no percentiles agregados de frames; termica es puntual. No comparar como la misma escena de las corridas historicas. |

No hay medicion sostenida de temperatura, P99.9, maximo por frame consolidado, conteo exacto de frames >20 ms, SSIM/PSNR, trazas ATrace por subsistema, perfiles de GPU por familia o prueba de 60 minutos. El benchmark headless guarda por frame tiempos y hashes FNV, y reporta promedio/P95/P99; no reproduce el gameplay sin entrada grabada.

## Criterio para cambiar defaults

Mantener `opengl` como seleccion predeterminada en Android para conservar la ruta que ya se usaba y respetar preferencias explicitas existentes. No asignar defaults por Adreno/Mali/PowerVR/Xclipse ni afirmar una ventaja de rendimiento hasta completar, en la misma escena y dispositivo, 3 repeticiones por backend/resolucion con tiempo por frame, P95/P99/P99.9/maximo, cuenta >20 ms, PSS/temperatura y comprobacion visual/audio. Para mantener una ruta GPU se exige ademas prueba de rotacion, pausa/resume, perdida de Surface y resistencia. Una opcion no disponible debe presentarse desactivada (incluida accesibilidad), sin textos explicativos adicionales.
