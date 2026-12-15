# Licencia y avisos

PenguinDS es un proyecto independiente. Su motor de emulación (`core/engine/`) se deriva de **melonDS** (https://github.com/melonDS-emu/melonDS), licenciado bajo **GNU GPL v3 o posterior**. El código de integración con Android, la interfaz y las mejoras son de PenguinDS.

Consecuencias prácticas (resumen, no es asesoría legal):

- **PenguinDS también se distribuye bajo GPLv3.** El texto completo se encuentra en [LICENSE](LICENSE) y en https://www.gnu.org/licenses/gpl-3.0.html. La licencia original del motor se conserva en `core/engine/LICENSE`.
- **Los avisos de copyright de melonDS se conservan** en cada archivo del motor, incluso en los que PenguinDS modifica. Los archivos modificados llevan además un aviso de modificación con fecha.
- Si publicas un APK, debes ofrecer el **código fuente completo** de esa versión (por ejemplo, un repositorio público).
- No puedes hacer una versión cerrada que oculte el código fuente.
- Deja claro que PenguinDS **no es un proyecto oficial** de melonDS ni de Nintendo. No uses logos ni marcas de Nintendo.
- Las ROMs, BIOS y firmware propietarios de Nintendo **no se incluyen** ni se distribuyen. El motor incluye FreeBIOS y firmware libre generado para arrancar juegos sin archivos externos.

## Dónde encontrar el detalle

- Procedencia del motor, commit base y archivos modificados: [docs/ORIGEN.md](docs/ORIGEN.md).
- Código y bibliotecas de terceros, con su licencia: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Agradecimientos

Gracias a los autores y colaboradores de **melonDS**, cuyo trabajo hace posible este proyecto. El proyecto **melonDS Android** (https://github.com/rafaelvcaetano/melonDS-android) se ha consultado como referencia de arquitectura; PenguinDS no incorpora su código. Si esto cambia, se registrará en `THIRD_PARTY_NOTICES.md`.
