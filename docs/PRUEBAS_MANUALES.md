# Pruebas manuales posteriores a la eliminacion del renderer OpenGL

Fecha: 2026-12-15

1. Instalar el APK debug o release firmado para prueba.
2. Abrir una ROM 2D y comprobar imagen y audio.
3. Abrir una ROM 3D y comprobar imagen y audio con `SoftRenderer`.
4. Abrir y cerrar el menu de pausa.
5. Crear un savestate y cargarlo.
6. Enviar la app a segundo plano y volver a ella.
7. Confirmar que la pantalla Video ya no muestra un selector de renderer.
8. En Ajustes > Video > opciones avanzadas, alternar «Marcado de bordes 3D» con un juego que muestre contornos de polígonos; comprobar que el aspecto cambia al desactivarlo y vuelve al activarlo.
9. Reiniciar la app y verificar que el valor elegido se conserva. Con la opción activada, comparar visualmente con el comportamiento anterior.
