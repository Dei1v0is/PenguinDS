# Base upstream de PenguinDS

## melonDS

- Repositorio: https://github.com/melonDS-emu/melonDS
- Licencia upstream: GPL-3.0-or-later (`third_party/melonDS/LICENSE`).
- Submodulo: `third_party/melonDS` (URL fijada en `.gitmodules`).
- Commit upstream de base: `068ef39083b4983819ee4ee25c748ff4be59f049`.
- Commit integrado del submodulo: `065aad70` (derivado del snapshot local `618b376d` sobre la base upstream).
- Fecha del commit: 2026-12-10.
- Referencia de version: `1.1-86-g068ef390`; la release estable consultada es 1.1.
- Verificado contra el commit mas reciente de `master` el 2026-12-14. No se movio el submodulo.

## Cambios locales sobre upstream

`third_party/melonDS/src/GPU3D_Soft.h` conserva el aviso de copyright/licencia melonDS y contiene una modificacion local identificada en el encabezado del archivo. La modificacion precalcula un reciproco para la interpolacion lineal y conserva una ruta de division entera de respaldo. Su equivalencia aritmetica se documenta en `docs/ANALISIS_RENDIMIENTO.md`, seccion 18; su ganancia no quedo demostrada por una comparacion A/B reproducible, por lo que no se considera optimizacion validada.

`third_party/melonDS/src/frontend/glad/glad.h` tambien tiene una modificacion local: se retiro una typedef no utilizada del loader generado, correspondiente a una ruta de renderer que no se integra en Android.

El estado inicial del repositorio raiz se preservo en `bcd2b2e`; `cb811ce` registra el snapshot local del submodulo y los cambios originales conservados sobre melonDS. Los cambios de PenguinDS deben mantenerse como parches pequenos y revisables frente a la base upstream, nunca sobrescribiendo el historial upstream.

## Referencias Android (no son la base del submodulo)

- melonDS-android: https://github.com/rafaelvcaetano/melonDS-android, referencia consultada en `909647ba95ce903797e0112fedae570732bfd9cc` (2026-11-20).
- melonDS-android-lib: https://github.com/rafaelvcaetano/melonDS-android-lib, referencia consultada en `240e514e9978a1bd3c9c50e00230075f5bf85072` (2026-11-20).

Estos repositorios no reemplazan el commit fijado del nucleo PenguinDS.
