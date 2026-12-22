// PenguinDS - deteccion dinamica de hardware y calculo de recomendacion (sin bloquear al usuario).
#pragma once

#include <cstdint>
#include <string>

namespace penguinds {

struct HardwareInfo {
    std::string abi;                 // "arm64-v8a", "armeabi-v7a", "x86_64", etc.
    bool is64Bit = false;
    bool jitAvailable = false;
    int totalCores = 1;
    int fastCores = 0;               // 0 si es homogeneo o no legible
    int littleCores = 0;
    std::uint64_t maxFreqKhz = 0;
    std::uint64_t totalRamMiB = 0;
    std::uint64_t availableRamMiB = 0;
    int thermalStatus = 0;           // 0=none, 1=light, 2=moderate, 3=severe, 4+=critical
    float maxTempC = 0.0f;
    bool gles3Available = true;
    int glesMaxTextureSize = 4096;
    std::string gpuRenderer;

    // Calculados dinamicamente; SOLO informativos, nunca bloquean la seleccion 1..7.
    int recommendedMaxGuests = 1;    // rango 1..7 (Host + N invitados = 2..8 jugadores)
    int recommendedProfile = 0;      // kProfileDuo=0, kProfileSquad=1, kProfileFull=2
    int recommendedKeyframeMs = 1500;
    bool recommendDelegateAudio = false;
    bool recommendGuestAdaptiveSkip = true;
    int netSocketBufferBytes = 512 * 1024;
    int maxVideoEncodeThreads = 1;
};

// Detecta ABI, nucleos, topologia big/LITTLE, RAM disponible y sensores termicos.
// thermalStatusHint: opcional desde Android PowerManager (-1 = auto desde sysfs).
HardwareInfo DetectHardwareProfile(int thermalStatusHint = -1,
                                   bool gles3Available = true,
                                   int glesMaxTextureSize = 4096,
                                   const std::string& gpuRenderer = {}) noexcept;

// Devuelve un texto breve plano (sin iconos ni emojis) con la recomendacion.
std::string FormatRecommendationText(const HardwareInfo& info, bool spanish = true);

} // namespace penguinds
