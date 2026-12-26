// PenguinDS - pipeline H.264 por hardware (MediaCodec) para multijugador (fase 2).
// Envuelve AMediaCodec en Android y ofrece stubs portables para compilar/pruebas en PC.
// La salida del encoder es Annex B (con SPS/PPS antepuestos a cada IDR); la entrada del
// encoder es NV12 (YUV420 semiplanar) convertida con NEON desde RGB565/BGRA.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace penguinds {

constexpr int kH264Width = 256;
constexpr int kH264Height = 384; // dos pantallas DS apiladas (256x192 cada una)
constexpr std::size_t kH264Nv12Bytes =
    static_cast<std::size_t>(kH264Width) * kH264Height * 3 / 2;

// Conversion medida (ms) en el host antes de entregar el frame al encoder.
void ConvertBgraToNv12(const std::uint32_t* srcBgra, int width, int height,
                       std::uint8_t* dstNv12) noexcept;
void ConvertRgb565ToNv12(const std::uint8_t* src565, int width, int height,
                         std::uint8_t* dstNv12) noexcept;

// Utilidades Annex B para saber si un access unit contiene un IDR (NAL type 5).
bool IsH264AccessUnitKeyframe(const std::uint8_t* data, std::size_t size) noexcept;
bool H264AnnexBHasParameterSets(const std::uint8_t* data, std::size_t size) noexcept;

class HardwareH264Encoder {
public:
    struct Packet {
        std::uint32_t frameId = 0;
        bool keyframe = false;
        std::vector<std::uint8_t> data;
    };

    HardwareH264Encoder();
    ~HardwareH264Encoder();
    HardwareH264Encoder(const HardwareH264Encoder&) = delete;
    HardwareH264Encoder& operator=(const HardwareH264Encoder&) = delete;

    // preferredName vacio => AMediaCodec_createEncoderByType("video/avc").
    bool Open(int width, int height, int fps, int bitrateKbps,
              const std::string& preferredName, std::string* outError = nullptr);
    void Close() noexcept;
    bool IsOpen() const noexcept;
    const std::string& CodecName() const noexcept;
    const std::string& LastError() const noexcept;

    // Encola un frame NV12. Devuelve false si no hay buffer de entrada disponible
    // o si el codec fallo (consultar LastError()/IsErrored()).
    bool Submit(const std::uint8_t* nv12, std::size_t size, std::uint32_t frameId,
                bool requestKeyframe);
    // Convierte BGRA/RGB565 directamente dentro del buffer de entrada de MediaCodec
    // (evita buffer intermedio NV12 y copia extra por frame).
    bool SubmitBgra(const std::uint32_t* srcBgra, int width, int height,
                    std::uint32_t frameId, bool requestKeyframe);
    bool SubmitRgb565(const std::uint8_t* src565, int width, int height,
                      std::uint32_t frameId, bool requestKeyframe);
    // Extrae access units completos ya codificados. Devuelve cuantos escribio en out.
    std::size_t Drain(Packet* out, std::size_t maxOut, int timeoutUs = 0);
    bool RequestKeyframe() noexcept;
    bool SetBitrate(int bitrateKbps) noexcept;
    int BitrateKbps() const noexcept;

    bool IsErrored() const noexcept;
    std::size_t PendingFrames() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class HardwareH264Decoder {
public:
    HardwareH264Decoder();
    ~HardwareH264Decoder();
    HardwareH264Decoder(const HardwareH264Decoder&) = delete;
    HardwareH264Decoder& operator=(const HardwareH264Decoder&) = delete;

    // nativeWindow es un ANativeWindow* (superficie de SurfaceTexture para textura OES).
    bool Open(void* nativeWindow, int width, int height,
              const std::string& preferredName, std::string* outError = nullptr,
              bool allowLowLatency = true);
    void Close() noexcept;
    bool IsOpen() const noexcept;
    const std::string& CodecName() const noexcept;
    const std::string& LastError() const noexcept;

    // Encola un access unit Annex B. Si no hay buffer de entrada disponible devuelve false
    // con IsErrored()==false (backpressure transitorio, NO es un fallo del decoder).
    bool Submit(const std::uint8_t* data, std::size_t size, std::int64_t ptsUs, int timeoutUs = 0);
    // Devuelve buffers renderizados (>=0) o -1 si el decoder fallo.
    int Drain(int maxBuffers = 8);
    bool IsErrored() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace penguinds
