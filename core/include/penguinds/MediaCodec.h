// Codecs ligeros del modo offline: CRC32C, LZ4 block, IMA ADPCM por bloques,
// delta de baldulas RGB565 y reensamblado de fragmentos de video sin asignaciones por frame.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "penguinds/OfflineProtocol.h"

namespace penguinds {

// Tabla de hash reutilizable para LZ4 (evita uso de pila grande en armeabi-v7a y malloc por frame).
struct Lz4HashTable {
    std::array<std::int32_t, 4096> entries{};
};

std::uint32_t Crc32c(const void* data, std::size_t len, std::uint32_t seed = 0) noexcept;

std::size_t Lz4CompressBound(std::size_t size) noexcept;
int Lz4Compress(const std::uint8_t* src, std::uint8_t* dst, int srcSize, int dstCapacity,
                Lz4HashTable* reusableTable = nullptr) noexcept;
int Lz4Decompress(const std::uint8_t* src, std::uint8_t* dst, int srcSize, int dstCapacity) noexcept;

// Estado continuo opcional del codificador ADPCM entre bloques de 20 ms.
// Evita reiniciar stepIndex a 0 en cada frontera (elimina distorsion/zumbido de 50 Hz)
// manteniendo cada paquete 100% autocontenido en el mismo formato de 968 bytes.
struct AdpcmEncoderState {
    std::array<int, 2> stepIndex{0, 0};
};

// IMA ADPCM 4:1 autocontenido: por canal 4 bytes de cabecera + 480 bytes de nibbles.
void AdpcmEncodeBlock(const std::int16_t* interleavedStereo, std::uint32_t frames,
                      std::uint8_t out[kAudioAdpcmBytes],
                      AdpcmEncoderState* state = nullptr) noexcept;
void AdpcmDecodeBlock(const std::uint8_t in[kAudioAdpcmBytes], std::uint32_t frames,
                      std::int16_t* interleavedStereo) noexcept;

// Captura RGB565: pantalla superior seguida de la inferior (kFrameBytes).
// Reutiliza la capacidad de rawOut sin asignaciones por frame tras el calentamiento.
bool BuildKeyframePayload(const std::uint8_t* frame565, std::vector<std::uint8_t>& rawOut);

// Devuelve false si no hay ninguna baldula sucia. rawOut = DeltaHeader + baldulas.
// Escribe directamente sobre rawOut reutilizando su capacidad (cero malloc por frame).
bool BuildDeltaPayload(const std::uint8_t* base565, const std::uint8_t* current565,
                       std::uint32_t baseFrameId, std::uint32_t newFrameId,
                       std::vector<std::uint8_t>& rawOut,
                       std::uint32_t* outDirtyTiles = nullptr);

// Comprime un payload crudo (keyframe o delta) con LZ4, con fallback a Raw.
// Reutiliza la capacidad de wireOut y la tabla hash opcional.
void CompressMediaPayload(const std::uint8_t* raw, std::size_t rawSize,
                          std::vector<std::uint8_t>& wireOut, VideoCodec& codecOut,
                          std::uint32_t& crcOut, Lz4HashTable* hashTable = nullptr);

struct ReassembledVideo {
    std::uint32_t frameId = 0;
    std::uint32_t baseFrameId = 0;
    VideoFrameType frameType = VideoFrameType::Keyframe;
    VideoCodec codec = VideoCodec::Raw;
    std::uint32_t crc32c = 0;
    std::vector<std::uint8_t> rawPayload;
};

// Frame de video con fragmentos pendientes: el cliente pide esos fragmentos con NACK.
struct IncompleteVideo {
    std::uint32_t frameId = 0;
    std::uint16_t fragCount = 0;
    std::array<std::uint64_t, 4> missing{};  // bit i = fragmento i pendiente
};

// Reensambla fragmentos validados reutilizando buffers internos (sin malloc por frame).
// Verifica CRC32C ANTES de descomprimir con LZ4.
class VideoReassembler {
public:
    VideoReassembler();
    void Reset() noexcept;
    bool OnFragment(const VideoFragment& frag, ReassembledVideo& out);
    // Lista frames incompletos que siguen dentro de la ventana de retransmision.
    std::size_t CollectIncomplete(IncompleteVideo* out, std::size_t maxOut) const noexcept;

private:
    static constexpr int kSlots = 4;
    struct Slot {
        bool active = false;
        std::uint32_t frameId = 0;
        std::uint32_t baseFrameId = 0;
        VideoFrameType frameType = VideoFrameType::Keyframe;
        VideoCodec codec = VideoCodec::Raw;
        std::uint32_t wireSize = 0;
        std::uint32_t rawSize = 0;
        std::uint32_t crc32c = 0;
        std::uint16_t fragCount = 0;
        std::array<std::uint64_t, 4> receivedBits{};
        std::uint32_t receivedCount = 0;
        std::vector<std::uint8_t> wire;

        void ClearKeepCapacity() noexcept {
            active = false;
            frameId = 0;
            baseFrameId = 0;
            frameType = VideoFrameType::Keyframe;
            codec = VideoCodec::Raw;
            wireSize = 0;
            rawSize = 0;
            crc32c = 0;
            fragCount = 0;
            receivedBits.fill(0);
            receivedCount = 0;
        }
    };
    Slot slots_[kSlots];
    std::vector<std::uint8_t> decodeScratch_;
    std::uint32_t lastCompletedFrameId_ = 0;
    std::uint32_t maxActiveFrameId_ = 0;
};

// Aplica un frame reensamblado sobre la imagen actual. outFrame565 se actualiza
// solo si el frame es valido. needsKeyframe indica que el cliente debe pedir keyframe.
bool ApplyReassembledVideo(const ReassembledVideo& frame, std::uint8_t* currentFrame565,
                           std::uint32_t& currentFrameId, bool& needsKeyframe) noexcept;

// Utilidades de conversion de framebuffer 0xAARRGGBB (BGRA little-endian) a RGB565 (NEON + escalar).
std::uint16_t PackBgraToRgb565(std::uint32_t bgra) noexcept;
void PackFramebuffersTo565(const std::uint32_t* top, const std::uint32_t* bottom,
                           std::uint8_t* outFrame565) noexcept;

} // namespace penguinds
