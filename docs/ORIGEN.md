# Origen del motor de PenguinDS

Este documento registra de dónde procede el motor de emulación de PenguinDS (`core/engine/`), qué se cambió respecto a su origen y cómo se mantiene esa trazabilidad. Complementa `../NOTICE.md` y `../THIRD_PARTY_NOTICES.md`.

## Procedencia

El motor se deriva de **melonDS** (https://github.com/melonDS-emu/melonDS), licenciado bajo GPL-3.0-or-later.

- Commit upstream de base: `068ef39083b4983819ee4ee25c748ff4be59f049`.
- Referencia de versión: `1.1-86-g068ef390`; la release estable consultada es 1.1.
- Fecha del commit: 2026-12-10.
- Verificado contra el commit más reciente de `master` el 2026-12-14.
- Licencia: texto original en `core/engine/LICENSE`. Los avisos de copyright se conservan en cada archivo.

## Historia de la incorporación

Hasta la reestructuración, el motor estaba en un submódulo Git de melonDS. Esa configuración queda registrada así:

- Commit integrado del submódulo: `065aad70`, derivado del snapshot local `618b376d` sobre la base upstream.
- El estado inicial del repositorio raíz se preservó en `bcd2b2e`; `cb811ce` registra el snapshot local del submódulo y los cambios originales conservados sobre melonDS.
- Estado previo a la reestructuración: etiqueta `pre-reestructura`.

Con la reestructuración, el submódulo se eliminó y el motor pasó a vivir dentro de este repositorio:

- Fecha de la importación: [COMPLETAR: AAAA-MM-DD].
- Commit de importación sin modificaciones (base upstream limpia): [COMPLETAR: hash].
- Commit que aplica los cambios locales: [COMPLETAR: hash].

Primero se importó la base limpia y después se aplicaron los cambios locales en un commit aparte, para que el diff contra upstream siga siendo pequeño y revisable.

## Qué se importó y qué se excluyó

- Se importó el árbol `src/` del commit base a `core/engine/`.
- No se importaron los frontends de escritorio ni nada que PenguinDS no use.
- Archivos conservados de `src/frontend/`: [COMPLETAR: lista y motivo, o "ninguno"].
- Bibliotecas de terceros incluidas en el árbol de melonDS: ver `../THIRD_PARTY_NOTICES.md`.

## Cambios locales sobre la base upstream

- `core/engine/GPU3D_Soft.h` conserva el aviso de copyright y licencia de melonDS y contiene una modificación local identificada en el encabezado del archivo. La modificación precalcula un recíproco para la interpolación lineal y conserva una ruta de división entera de respaldo. Su equivalencia aritmética se documenta en `ANALISIS_RENDIMIENTO.md`, sección 18. Su ganancia no quedó demostrada por una comparación A/B reproducible, por lo que no se considera una optimización validada.
- `core/engine/frontend/glad/glad.h`: se retiró una typedef no utilizada del loader generado, correspondiente a una ruta de renderer que no se integra en Android. [COMPLETAR: confirmar si este archivo sigue en el motor; si no se importó, eliminar esta entrada]

## Política de cambios

- El motor es código de PenguinDS y puede evolucionar, pero cada cambio debe poder distinguirse de la base upstream: parches pequeños y revisables, con commits que expliquen el porqué.
- Todo archivo modificado conserva el copyright original y lleva un aviso de modificación con fecha.
- Al incorporar o cambiar código de terceros, se actualiza `../THIRD_PARTY_NOTICES.md` en el mismo commit.
- El namespace `melonDS::` y los nombres de clases del motor se mantienen por ahora. Renombrarlos es un cambio mecánico que se hará en un commit aparte, para no mezclarlo con cambios de lógica ni dificultar la comparación con upstream.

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
