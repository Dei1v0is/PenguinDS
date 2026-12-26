// PenguinDS - deteccion dinamica de hardware y calculo de recomendacion (sin bloquear al usuario).
#pragma once

#include <cstdint>
#include <string>

namespace penguinds {

// Datos que solo Android puede consultar con API guardada (MediaCodecList, PowerManager, Build).
// Se pasan desde Kotlin; el perfil JAMAS presenta la recomendacion estatica como medida.
struct HardwareExtras {
    std::string deviceModel;
    std::string socModel;
    bool batterySaver = false;
    float thermalHeadroom = -1.0f; // 0..1 segun PowerManager.getThermalHeadroom (API 30+); <0 desconocido
    int avcEncoders = 0;
    int avcDecoders = 0;
    int avcHardwareEncoders = 0;
    int avcHardwareDecoders = 0;
    int avcEncoderMaxInstances = 0; // MediaCodecInfo.CodecCapabilities.getMaxSupportedInstances() (API 23+)
    int avcDecoderMaxInstances = 0;
    bool avcDecoderLowLatency = false; // FEATURE_LowLatency (API 30+)
    std::string avcEncoderName;
    std::string avcDecoderName;
};

struct HardwareInfo {
    std::string abi;                 // "arm64-v8a", "armeabi-v7a", "x86_64", etc.
    bool is64Bit = false;
    bool jitAvailable = false;
    std::string deviceModel;
    std::string socModel;
    std::string coreVersion;         // version de PenguinDS (p.ej. "0.1.6")
    std::string coreCommit;          // commit git corto del nucleo (p.ej. "3022430")
    std::string kernelRelease;       // /proc/sys/kernel/osrelease
    std::string kernelVersion;       // /proc/version (build/commit incluido)
    int totalCores = 1;
    int fastCores = 0;               // 0 si es homogeneo o no legible
    int littleCores = 0;
    std::uint64_t maxFreqKhz = 0;
    // Capacidad y frecuencia maxima por nucleo (indice = cpuN). 0 = no legible.
    int coreCapacityCount = 0;
    int coreCapacity[64]{};
    std::uint64_t coreMaxFreqKhz[64]{};
    std::uint64_t totalRamMiB = 0;
    std::uint64_t availableRamMiB = 0;
    int thermalStatus = 0;           // 0=none, 1=light, 2=moderate, 3=severe, 4+=critical
    float maxTempC = 0.0f;
    bool batterySaver = false;
    float thermalHeadroom = -1.0f;   // <0 = API no disponible
    bool gles3Available = true;
    int glesMaxTextureSize = 4096;
    std::string gpuRenderer;

    // Capacidades multimedia detectadas con MediaCodecList (API Android).
    int avcEncoders = 0;             // total codecs AVC (hardware + software)
    int avcDecoders = 0;
    int avcHardwareEncoders = 0;     // isHardwareAccelerated() (API 29+) o filtro vendor/fallback
    int avcHardwareDecoders = 0;
    int avcEncoderMaxInstances = 0;  // hint de CodecCapabilities.getMaxSupportedInstances() (API 23+)
    int avcDecoderMaxInstances = 0;
    bool avcDecoderLowLatency = false; // FEATURE_LowLatency (API 30+)
    bool avcHardwareEncoderAvailable = false;
    bool avcHardwareDecoderAvailable = false;
    std::string avcEncoderName;
    std::string avcDecoderName;

    // Calculados dinamicamente; SOLO informativos, nunca bloquean la seleccion 1..7.
    // Esta recomendacion es ESTIMADA; la capacidad medida vive en CalibrationRecord.
    int recommendedMaxGuests = 1;    // rango 1..7 (Host + N invitados = 2..8 jugadores)
    int recommendedProfile = 0;      // kProfileDuo=0, kProfileSquad=1, kProfileFull=2
    int recommendedKeyframeMs = 1500;
    bool recommendDelegateAudio = false;
    bool recommendGuestAdaptiveSkip = true;
    int netSocketBufferBytes = 512 * 1024;
    int maxVideoEncodeThreads = 1;
    bool measured = false;           // siempre false: el perfil es una estimacion
    const char* recommendationSource = "estimated";
};

// Detecta ABI, nucleos, topologia big/LITTLE, RAM disponible y sensores termicos.
// thermalStatusHint: opcional desde Android PowerManager (-1 = auto desde sysfs).
HardwareInfo DetectHardwareProfile(int thermalStatusHint = -1,
                                   bool gles3Available = true,
                                   int glesMaxTextureSize = 4096,
                                   const std::string& gpuRenderer = {}) noexcept;

// Variante con extras de Android (modelo, SoC, MediaCodecList, ahorro bateria, headroom).
HardwareInfo DetectHardwareProfile(const HardwareExtras& extras,
                                   int thermalStatusHint = -1,
                                   bool gles3Available = true,
                                   int glesMaxTextureSize = 4096,
                                   const std::string& gpuRenderer = {}) noexcept;

// Parsea el JSON que genera MultiplayerPlatformHelper.collectHardwareProbe (Kotlin).
// Campos desconocidos se ignoran; un JSON invalido devuelve extras vacios.
HardwareExtras ParseHardwareExtrasJson(const std::string& json) noexcept;

// Instantanea ligera de sensores del sistema (termica y memoria) para benchmark/gobernador.
struct SystemMetricsSnapshot {
    int thermalStatus = 0;
    float maxTempC = 0.0f;
    std::uint64_t totalRamMiB = 0;
    std::uint64_t availableRamMiB = 0;
    bool batterySaver = false;
    float thermalHeadroom = -1.0f;
};

SystemMetricsSnapshot SampleSystemMetrics(int thermalStatusHint = -1,
                                          bool batterySaver = false,
                                          float thermalHeadroom = -1.0f,
                                          bool readTempC = true) noexcept;

// Devuelve un texto breve plano (sin iconos ni emojis) con la recomendacion estimada.
std::string FormatRecommendationText(const HardwareInfo& info, bool spanish = true);

} // namespace penguinds
