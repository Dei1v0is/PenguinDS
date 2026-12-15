# Video y rendimiento

## Inventario actual

| Área | Opciones que ya existen | Estado en esta rama |
|---|---|---|
| General | Avance rápido con multiplicadores 2×, 3×, 4× o sin límite; modo de rendimiento sostenido cuando Android lo admite | No duplicadas; aún falta revisar indicador, audio y límites desde el menú de pausa |
| Video | Render 3D por software con hilos activables, filtro Nearest/Lineal, contador y posición de FPS, distribución, tamaño, rotación, separación, escala y relación de aspecto de pantallas | Se añade el interruptor de marcado de bordes 3D descrito abajo |
| Sistema | BIOS opcional aportada por el usuario, JIT y sincronización RTC | Sin cambios |
| Entrada | Diseños táctiles, controles físicos y mapeos | Sin cambios |
| Audio | Activación, volumen, latencia, interpolación, profundidad y fuente de micrófono | Sin cambios |

## Cambio implementado

**Marcado de bordes 3D:** el ajuste de Video puede omitir el pase de contornos del `SoftRenderer` cuando un juego lo solicita. Está activado por defecto y el cambio se limita a ese pase; puede modificar la apariencia. El coste real del pase y el beneficio de desactivarlo quedan **pendientes de medir en dispositivo**. No se afirma una mejora de rendimiento.

## Protocolo de medición

1. Usar la misma versión de cada ROM legalmente obtenida, el mismo dispositivo, resolución, orientación, brillo, configuración de audio y estado de carga.
2. Dejar que el dispositivo alcance la misma condición térmica antes de cada serie; alternar el orden de las opciones para reducir sesgo.
3. Ejecutar tres repeticiones por ajuste con la misma secuencia de entrada y duración. Registrar las tres ejecuciones, no solo el mejor resultado.
4. Anotar velocidad de emulación (% del ritmo DS), tiempo medio y p95 de frame, hilos activos y tamaño del búfer de audio. Registrar además si hay artefactos, interrupciones de audio o cambios visuales.
5. En host, `penguinds_headless` genera `benchmark_frames.csv`, tiempos medio/p95/p99, FPS y hashes de framebuffer. Usar `--edge-marking 1` y `--edge-marking 0` para comparar el valor activado y desactivado; el runner no sustituye la medición móvil.

| Ajuste | Estado | Velocidad emulación | Frame medio | Frame p95 | Hilos / búfer audio | Resultado visual y notas |
|---|---|---:|---:|---:|---|---|
| Marcado de bordes activado | Predeterminado | Pendiente de medir en dispositivo | Pendiente | Pendiente | Pendiente | Referencia visual |
| Marcado de bordes desactivado | Opcional | Pendiente de medir en dispositivo | Pendiente | Pendiente | Pendiente | Puede eliminar contornos en juegos que los usan |

## Línea base de este trabajo

- `assembleDebug`: completado con Gradle 9.6.0; APK debug generado el 2026-12-15.
- APK debug: 18 911 776 bytes. Biblioteca `libpenguinds_android.so` de la salida nativa debug (stripped): 3 269 440 bytes.
- Hash de `frame_last.ppm` (120 frames sin cartucho): **pendiente**. Este entorno Windows no tiene WSL ni toolchain C++ host; no se generó el archivo y no se inventa una línea base. Repetir antes de aceptar cambios con el runner headless en Linux/WSL.
- La app muestra FPS, y el runner headless ya calcula tiempos de frame; aún no existe el panel móvil de velocidad móvil, percentil, hilos activos y búfer de audio solicitado en el prompt.

## Alcance pendiente

La omisión segura/automática de frames, el indicador del avance rápido, estabilización de ritmo, modo de hilos automático/fijo, controles de niebla/antialiasing, formato de 16 bits, auditoría de copias GLES, pantalla externa, carga por mapeo, perfiles rápidos completos y las mejoras de calidad de vida no se implementan en este cambio. Requieren instrumentación y verificación separada; cualquier rendimiento medido solo en dispositivo debe seguir marcado como pendiente hasta disponer de resultados repetibles.
