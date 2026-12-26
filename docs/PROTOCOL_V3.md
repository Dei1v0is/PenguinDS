# Protocolo multijugador LAN offline — Versión 3 (`kVersion = 3`)

> **Nota de compatibilidad actual (`core/include/penguinds/OfflineProtocol.h`):** el código activo utiliza actualmente **`kVersion = 5`** (añade nombre del jugador y preferencias de sistema/vídeo del cliente junto con H.264/AAC HW). `ParseHeader` rechaza estrictamente cualquier datagrama con `header.version != kVersion`. La validación de `JoinReqBody` exige ahora rangos válidos en idioma (`0..5`), color favorito (`0..15`), fecha de nacimiento (`1..12` / `1..31`), `videoFlags` (`0..7`), `frameSkipMode` (`0..2`), `maxFrameSkips` (`0..9`) y `pad0 == 0`. Los IDs de sala/sesión/nonce usan ahora entropía del sistema operativo (`/dev/urandom` con respaldo `std::random_device`).

PenguinDS utiliza un protocolo binario UDP local (sin Internet, sin servidores externos) empaquetado en little-endian y alineación de 1 byte (`#pragma pack(push, 1)`).

## Compatibilidad de versiones

- **Magic:** `0x53444E50` (`"PNDS"` en little-endian).
- **Versión:** `kVersion = 3`.
- **Incompatibilidad estricta con v2:** `ParseHeader` rechaza cualquier datagrama con `header.version != 3` (y `Discover` también valida `DiscoverBody.version == 3`). Un host v3 y un cliente v2 nunca pueden mezclarse en la misma sala.

## Puertos y tamaño máximo

- Control UDP: `42420` (`kControlPort`).
- Media UDP: `42421` (`kMediaPort`).
- Tamaño máximo de payload UDP: **`1200` bytes** (`kUdpPayloadMax`).

## Cabecera común (`PacketHeader`, 16 bytes)

| Campo | Tipo | Descripción |
|-------|------|-------------|
| `magic` | `uint32` | `0x53444E50` (`"PNDS"`) |
| `version` | `uint8` | `3` |
| `type` | `uint8` | `PacketType` (`1..27`) |
| `flags` | `uint8` | Reservado |
| `slot` | `uint8` | `0` = Host; `1..7` = cliente invitado |
| `session` | `uint32` | ID de sesión aleatorio por sala |
| `seq` | `uint16` | Número de secuencia |
| `bodySize` | `uint16` | Tamaño exacto del cuerpo (validado contra la longitud del datagrama) |

## Tipos de paquete nuevos en v3

Respecto a v2 se añaden:
- `Nack` (`25`): retransmisión selectiva de fragmentos de vídeo faltantes (`NackBody`, 40 bytes, máscara de hasta 256 fragmentos).
- `VideoFallback` (`26`): notificación bidireccional (`FallbackBody`, 8 bytes) para cambiar un invitado concreto de `H264` al respaldo `Raw/Lz4` con código de motivo.
- `AudioFallback` (`27`): notificación bidireccional (`FallbackBody`, 8 bytes) para cambiar de `Aac` a `PcmAdpcm`.

Capacidades añadidas en `JoinReqBody.capabilities`:
- `kCapH264` (`1 << 3`): el cliente dispone de superficie OES (`SurfaceTexture` + `GL_TEXTURE_EXTERNAL_OES`) y solicita H.264.
- `kCapAac` (`1 << 4`): reservado para negociación AAC cuando el pipeline AAC está activo.

Códecs añadidos:
- `VideoCodec::H264` (`2`): access unit Annex B con SPS/PPS antepuestos a cada IDR.
- `AudioCodec::Aac` (`2`): `[csdSize u16 LE][AudioSpecificConfig][access unit AAC]`.

## Fragmentación de vídeo (`VideoFragment`, máximo 1200 bytes)

- Cabecera + metadatos: `44` bytes.
- Datos por fragmento: hasta `1156` bytes (`kVideoFragData`).
- Campos: `frameId`, `baseFrameId` (`0` en keyframe/IDR), `wireSize`, `rawSize`, `crc32c` (CRC32C sobre el access unit completo verificado antes de decodificar/descomprimir), `fragIndex`, `fragCount`, `frameType` (`Keyframe`/`Delta`), `codec` (`Raw`/`Lz4`/`H264`).
- Tamaño máximo de access unit H.264: `262144` bytes (`kMaxH264AccessUnitBytes`).

## Recuperación ante pérdida y respaldo

1. **Fragmentos perdidos:** el cliente retiene el frame incompleto durante una ventana de retransmisión y envía `Nack` tras `6 ms` (intervalo mínimo `8 ms`). El host reenvía únicamente los fragmentos solicitados desde un anillo de `8` frames.
2. **Pérdida de frame H.264 (hueco en `frameId`) o expiración:** el cliente envía `KeyframeReq` para solicitar un IDR inmediato al host (vía `AMediaCodec_setParameters` con `"request-sync"`/`AMEDIACODEC_KEY_REQUEST_SYNC_FRAME`).
3. **Fallo de encoder o decoder:** la sesión envía `VideoFallback`, cierra el codec H.264 afectado solo para ese invitado y continúa con `Raw/Lz4` reportándolo en `HostSlotStatus`, `ClientStatus`, el indicador en sesión y el registro.

## Perfil de configuración H.264 de baja latencia

- Encoder por invitado (`AMediaCodec`, `video/avc`, `256x384`, NV12/SemiPlanar con respaldo Flexible):
  - CBR (`bitrate-mode = 2`, Java API 21 / NDK symbol API 28).
  - GOP corto (`i-frame-interval = 1`).
  - `latency = 1` (Java API 26 / NDK symbol API 28).
  - `priority = 0` tiempo real (Java API 23 / NDK symbol API 28).
  - Sin B-frames: `max-bframes = 0` (Java API 29 / NDK symbol API 34) y `AVCProfileBaseline` (`1`) con respaldo sin perfil.
  - IDR bajo demanda: `AMediaCodec_setParameters` (API 26) con `"request-sync"` (API 19 Java) / `AMEDIACODEC_KEY_REQUEST_SYNC_FRAME` (API 31 NDK).
  - Bitrate dinámico controlado por `SessionGovernor`: `AMediaCodec_setParameters` con `"video-bitrate"` (API 19 Java).
- Decoder cliente (`AMediaCodec`, salida directa a `ANativeWindow` / `SurfaceTexture` / `GL_TEXTURE_EXTERNAL_OES`):
  - `low-latency = 1` en API 30+ cuando el codec anuncia `FEATURE_LowLatency`, con respaldo automático sin la clave si `configure` la rechaza.

## Control de errores y sala sobrecargada

El host puede rechazar nuevos `JoinReq` con `PacketType::Error` cuando el gobernador de sesión cierra entradas (`Sala sobrecargada` / `Estado termico severo`), y avisar al invitado de menor prioridad antes de desconectarlo.
