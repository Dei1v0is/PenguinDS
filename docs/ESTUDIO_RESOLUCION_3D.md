# Estudio: resolución 3D superior a la nativa

## Decisión

No se implementa en esta rama. El renderizador OpenGL interno ya no forma parte del motor; GLES 3.0 se conserva únicamente para presentar las dos pantallas. La resolución superior requeriría ampliar el rasterizador por software y mantener explícita la conversión a la resolución que espera el hardware DS.

## Dependencias de resolución observadas

- `SoftRenderer` reserva y alterna framebuffers 2D de 256×192 píxeles por pantalla (`core/engine/GPU_Soft.cpp`). Sus scanlines, destino de composición, captura y salida final están indexados a la geometría DS nativa.
- `SoftRenderer3D` trabaja con buffers de color, profundidad y atributos, y el pase final recorre 256 columnas por scanline (`core/engine/GPU3D_Soft.cpp`). El setup de polígonos, límites de scanline y dirección de los buffers usan anchos/alturas y strides ligados a esa resolución (`core/engine/GPU3D_Soft.h`).
- La composición del plano 3D con BG/OBJ, el display capture hacia VRAM y los consumidores del framebuffer esperan datos compatibles con la pantalla DS. Un buffer 3D de mayor resolución no puede sustituir directamente el formato de captura ni cambiar el tamaño de las pantallas presentadas.

## Coste y reparto del trabajo

Duplicar ambos ejes produciría cuatro veces la cantidad de píxeles rasterizados y almacenados para las superficies que realmente escalen. Es una relación geométrica, no una medición de rendimiento. El coste también depende del número y cobertura de polígonos, texturas, transparencias, niebla y antialiasing; no se estima una ganancia o pérdida en milisegundos sin medirla.

El render 3D actual distribuye scanlines entre un hilo dedicado y sincroniza al hilo principal cuando necesita líneas. Al aumentar el área habría más trabajo por línea; si se amplía también la altura, cambiaría además el número de tareas y notificaciones. El tamaño de bloque y el balance deben medirse en dispositivo, pues más paralelismo no garantiza menor tiempo de frame.

## Esfuerzo y riesgos

Esfuerzo cualitativo: alto. Haría falta parametrizar dimensiones, stride, límites y buffers en el rasterizador; revisar interpolación, cobertura, buffers de profundidad/atributos, acceso a texturas y límites de memoria; definir una conversión correcta al combinar el 3D con el 2D nativo; preservar capturas a VRAM y savestates; y comparar con ROMs representativas. El principal riesgo de compatibilidad es que juegos con mezcla 2D/3D o captura dependan de la alineación de píxeles nativa.

## Recomendación

Tratarlo como proyecto independiente. Primero añadir instrumentación de memoria y tiempo por fase; después prototipar una sola escala detrás de una opción apagada por defecto, con pruebas de captura, transparencia, niebla, antialiasing, savestates y equivalencia a escala 1×. No mantenerlo si no demuestra una mejora visual aceptable en dispositivos objetivo con uso de memoria y tiempo medidos.
