// PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-15): SoftRenderer, pantalla principal arriba y SRAM opcional en estados.
#include "penguinds/Emulator.h"
#include "penguinds/GameCompat.h"
#include "penguinds/P2PMultiplayer.h"
#include "FastCoreAffinity.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <numeric>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#include <cerrno>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#endif

// --- Cabeceras del motor melonDS (viven en core/engine) ---
#include "Args.h"
#include "ARMJIT.h"
#include "ARMJIT_Memory.h"
#include "GPU.h"
#include "GPU_Soft.h"
#include "GPU3D_Soft.h"
#include "MemConstants.h"
#include "NDS.h"
#include "NDSCart.h"
#include "Platform.h"
#include "RTC.h"
#include "Savestate.h"
#include "SPI_Firmware.h"
#include "SPU.h"

using namespace std::chrono;

namespace penguinds {

void SetLocalDataDir(const std::string& dir);   // definido en Platform.cpp

namespace {
constexpr int64_t kFrameNs = 16715000;  // 1 / 59.8261 Hz (frecuencia real de la DS)
// Si el hilo se atrasa mas de esto, se resincroniza en lugar de recuperar a toda velocidad
// (recuperar hasta 100 ms producia acelerones audibles y visibles).
constexpr int64_t kMaxCatchUpNs = 33000000;
constexpr int64_t kMaxPhaseWakeLeadNs = 6000000LL;   // hasta 6 ms en single-player (en MP/P2P el ritmo es estricto a 16.715 ms)
constexpr int64_t kSaveDebounceNs = 250000000LL;      // 250 ms tras la ultima escritura de partida
constexpr int64_t kSaveMaxDeferNs = 2000000000LL;     // tope de 2 s para escrituras continuas
// Salto automatico: se activa si el siguiente fotograma empezara mas tarde que esto respecto
// a su reloj y se desactiva al volver por debajo del segundo umbral (histeresis).
constexpr int64_t kAutoSkipStartLagNs = 6000000;
// Los invitados en SoCs big.LITTLE comparten CPU con el Host; una histeresis algo mayor evita
// saltos alternados (~30 fps) ante micro-picos breves manteniendo el ritmo real y sync Ni-Fi.
constexpr int64_t kGuestAutoSkipStartLagNs = 18000000;
// El HUD consulta las metricas cada segundo, pero escribir varias lineas de log cada
// segundo puede introducir microtirones en Android. Se registran cada 5 segundos.
constexpr int64_t kPerfLogIntervalNs = 5000000000LL;
constexpr int64_t kAutoSkipStopLagNs = 1000000;
constexpr int64_t kGuestAutoSkipStopLagNs = 6000000;
// Suavizado para estimar cuanto tarda un frame dibujado o saltado.
constexpr double kAutoSkipWorkSmoothing = 0.25;
constexpr int kAutoSkipInitialConsecutive = 1;
// Sincronizacion de audio: nivel objetivo del buffer de salida del SPU (muestras estereo) y
// variacion maxima de velocidad de remuestreo (+-0,5 % no se aprecia en el tono).
constexpr int kAudioFadeInFrames = 64;
static_assert(kAudioFadeInFrames == 64, "ReadAudio uses >> 6 for fade-in scaling");
constexpr double kAudioMaxSkew = 0.006;
constexpr double kAudioSkewSmoothing = 0.1;

void ComputeAudioTargets(int sampleRate, int oboeBufFrames, int spuCapacity,
                         int& outTarget, int& outTrimThreshold) {
    const int safeRate = sampleRate > 0 ? sampleRate : 48000;
    const int safeCap = spuCapacity > 0 ? spuCapacity : 2048;
    const int desired = std::max({1024, oboeBufFrames * 2, safeRate / 35});
    const int maxTarget = std::max(768, std::min(safeCap / 2, safeRate / 18));
    outTarget = std::clamp(desired, 768, maxTarget);
    const int desiredTrim = std::max(outTarget * 2, outTarget + 1536);
    outTrimThreshold = std::clamp(desiredTrim, outTarget + 256, std::max(outTarget + 256, safeCap - 512));
}

#ifdef __ANDROID__
void ReadProcessRssKb(uint64_t& currentRssKb, uint64_t& peakRssKb) {
    currentRssKb = 0;
    peakRssKb = 0;
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return;
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned long long kb = 0;
        if (std::sscanf(line, "VmRSS: %llu kB", &kb) == 1) {
            currentRssKb = static_cast<uint64_t>(kb);
        } else if (std::sscanf(line, "VmHWM: %llu kB", &kb) == 1) {
            peakRssKb = static_cast<uint64_t>(kb);
        }
    }
    std::fclose(f);
}
#endif

void ComputeTextureCacheBudget(size_t& budgetBytes, size_t& maxEntries, size_t& recycleMaxEntries, bool lowMemGuest = false) noexcept {
    budgetBytes = 8 * 1024 * 1024;
    maxEntries = 4096;
    recycleMaxEntries = 32;
    if (lowMemGuest) {
        budgetBytes = 2 * 1024 * 1024;
        maxEntries = 512;
        recycleMaxEntries = 8;
        return;
    }
#if defined(__arm__) && !defined(__aarch64__)
    // armeabi-v7a: espacio de direcciones 32-bit, mantener cache compacta.
    budgetBytes = 4 * 1024 * 1024;
    maxEntries = 1024;
    recycleMaxEntries = 16;
#endif
#ifdef __ANDROID__
    const long pages = ::sysconf(_SC_PHYS_PAGES);
    const long pageSize = ::sysconf(_SC_PAGE_SIZE);
    if (pages > 0 && pageSize > 0) {
        const uint64_t totalMiB = (static_cast<uint64_t>(pages) * static_cast<uint64_t>(pageSize)) / (1024ull * 1024ull);
        if (totalMiB <= 1200) {
            budgetBytes = 2 * 1024 * 1024;
            maxEntries = 512;
            recycleMaxEntries = 8;
        } else if (totalMiB <= 1800) {
            budgetBytes = std::min(budgetBytes, static_cast<size_t>(4 * 1024 * 1024));
            maxEntries = std::min(maxEntries, static_cast<size_t>(1024));
            recycleMaxEntries = std::min(recycleMaxEntries, static_cast<size_t>(16));
        } else if (totalMiB <= 4608) {
            budgetBytes = std::min(budgetBytes, static_cast<size_t>(8 * 1024 * 1024));
            maxEntries = std::min(maxEntries, static_cast<size_t>(4096));
            recycleMaxEntries = std::min(recycleMaxEntries, static_cast<size_t>(32));
        } else if (sizeof(void*) == 8) {
            budgetBytes = 16 * 1024 * 1024;
            maxEntries = 8192;
            recycleMaxEntries = 64;
        }
    }
#endif
}

constexpr int kAdaptiveLevel1SlowFrames = 10;
constexpr int kAdaptiveLevel2SlowFrames = 24;
constexpr int kAdaptiveRecoverFastFrames = 120;
constexpr int kAdaptiveRecoverMaxFrames = 960;
constexpr int kAdaptiveCooldownFrames = 30;
constexpr int kAdaptiveProbeFrames = 180;
constexpr int64_t kAdaptiveSlowThresholdNs = 18500000LL;
constexpr int64_t kAdaptiveFastThresholdNs = 11500000LL;

int64_t NowNs() {
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

melonDS::AudioInterpolation ToAudioInterpolation(int mode) {
    switch (mode) {
        case 1: return melonDS::AudioInterpolation::Linear;
        case 2: return melonDS::AudioInterpolation::Cosine;
        case 3: return melonDS::AudioInterpolation::Cubic;
        default: return melonDS::AudioInterpolation::None;
    }
}

bool LoadExactFile(const std::string& path, uint8_t* dst, size_t expectedLen) {
    if (path.empty()) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = false;
    if (len == static_cast<long>(expectedLen)) {
        ok = (std::fread(dst, 1, expectedLen, f) == expectedLen);
    }
    std::fclose(f);
    return ok;
}

bool LoadFirmwareFile(const std::string& path, std::vector<uint8_t>& out) {
    if (path.empty()) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len != 0x20000L && len != 0x40000L && len != 0x80000L) {
        std::fclose(f);
        return false;
    }
    out.resize(static_cast<size_t>(len));
    const bool ok = (std::fread(out.data(), 1, out.size(), f) == out.size());
    std::fclose(f);
    if (!ok) out.clear();
    return ok;
}

std::u16string Utf8ToUtf16Max10(const std::string& utf8) {
    std::u16string out;
    out.reserve(10);
    size_t i = 0;
    while (i < utf8.size() && out.size() < 10) {
        const uint8_t b0 = static_cast<uint8_t>(utf8[i]);
        uint32_t cp = 0;
        size_t adv = 1;
        if (b0 < 0x80) {
            cp = b0;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = ((b0 & 0x1Fu) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu);
            adv = 2;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = ((b0 & 0x0Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu);
            adv = 3;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            cp = ((b0 & 0x07u) << 18) |
                 ((static_cast<uint8_t>(utf8[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<uint8_t>(utf8[i + 2]) & 0x3Fu) << 6) |
                 (static_cast<uint8_t>(utf8[i + 3]) & 0x3Fu);
            adv = 4;
        } else {
            ++i;
            continue;
        }
        i += adv;
        if (cp <= 0xFFFF) {
            if (cp != 0) out.push_back(static_cast<char16_t>(cp));
        } else if (cp <= 0x10FFFF && out.size() + 2 <= 10) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

#ifdef __ANDROID__
void LogJitAndFastmemStatus(const melonDS::NDS& nds, bool useJit, const melonDS::JITArgs& jitArgs) {
#if defined(JIT_ENABLED) && (defined(__aarch64__) || defined(__x86_64__))
    if (!useJit) {
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "JIT disabled by user configuration (interpreter mode)");
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "JIT_ENABLED=1 | JITArgs(MaxBlockSize=%u, LiteralOpt=%d, BranchOpt=%d, FastMem=%d)",
        jitArgs.MaxBlockSize,
        jitArgs.LiteralOptimizations ? 1 : 0,
        jitArgs.BranchOptimizations ? 1 : 0,
        jitArgs.FastMemory ? 1 : 0);

    const bool fastmemSupported = melonDS::ARMJIT_Memory::IsFastMemSupported();
    const bool fastmemEnabled = nds.JIT.FastMemoryEnabled();
    const void* mainRamPtr = nds.JIT.Memory.GetMainRAM();
    const bool ptrValid = (mainRamPtr != nullptr && mainRamPtr != MAP_FAILED);

    void* libandroid = ::dlopen("libandroid.so", RTLD_LAZY | RTLD_NOLOAD);
    if (!libandroid) libandroid = ::dlopen("libandroid.so", RTLD_LAZY);
    void* ashmemSym = libandroid ? ::dlsym(libandroid, "ASharedMemory_create") : nullptr;
    if (libandroid) ::dlclose(libandroid);

    bool foundFastmemMap = false;
    char mapInfo[256] = "none";
    if (ptrValid) {
        const uintptr_t addr = reinterpret_cast<uintptr_t>(mainRamPtr);
        if (FILE* f = std::fopen("/proc/self/maps", "r")) {
            char line[512];
            while (std::fgets(line, sizeof(line), f)) {
                uintptr_t start = 0, end = 0;
                if (std::sscanf(line, "%" SCNxPTR "-%" SCNxPTR, &start, &end) == 2) {
                    if (addr >= start && addr < end) {
                        size_t len = std::strlen(line);
                        if (len > 0 && line[len - 1] == '\n') line[len - 1] = '\0';
                        std::snprintf(mapInfo, sizeof(mapInfo), "%s", line);
                        if (std::strstr(line, "melondsfastmem") != nullptr) {
                            foundFastmemMap = true;
                        }
                        break;
                    }
                }
            }
            std::fclose(f);
        }
    }

    __android_log_print(
        (nds.IsJITEnabled() && fastmemEnabled && ptrValid) ? ANDROID_LOG_INFO : ANDROID_LOG_WARN,
        "PenguinDS",
        "JIT runtime: active=%d | maxBlock=%d | litOpt=%d | branchOpt=%d | fastmemSupported=%d (pageSize=%u) | fastmemEnabled=%d | ASharedMemory_create=%p | mainRam=%p | ashmemMapped=%d | map=%s",
        nds.IsJITEnabled() ? 1 : 0,
        nds.JIT.GetMaxBlockSize(),
        nds.JIT.LiteralOptimizationsEnabled() ? 1 : 0,
        nds.JIT.BranchOptimizationsEnabled() ? 1 : 0,
        fastmemSupported ? 1 : 0,
        melonDS::ARMJIT_Memory::PageSize,
        fastmemEnabled ? 1 : 0,
        ashmemSym,
        mainRamPtr,
        foundFastmemMap ? 1 : 0,
        mapInfo);
#else
    (void)nds;
    (void)useJit;
    (void)jitArgs;
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "Interpreter mode active (32-bit armeabi-v7a / non-JIT build).");
#endif
}

void ConfigureEmulationThread(bool isGuest, int guestIndex) {
    char nameBuf[16];
    if (isGuest) {
        std::snprintf(nameBuf, sizeof(nameBuf), "penguinds-g%d", guestIndex);
    } else {
        std::snprintf(nameBuf, sizeof(nameBuf), "penguinds-emu");
    }
    ::pthread_setname_np(::pthread_self(), nameBuf);

    if (isGuest) {
        // En modo dual big-core (Host en A75#0), el invitado P2 toma A75#1 exclusivo con nice=-8.
        // En otros casos, nice=-6 para no quedar por debajo de GLSurfaceView (-4) ni competir con Host (-10).
        const bool dualPin = (guestIndex == 1 && IsHostDualBigCorePinningActive());
        const int targetNice = dualPin ? -8 : ((guestIndex <= 1) ? -6 : -2);
        const int actualPrio = SetCurrentThreadPrioritySafe(targetNice, -4, -2);
        const bool affinityOk = ApplyBalancedAffinityForGuest(guestIndex);
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
            "Guest thread %s: nice=%d | dualPin=%d | balanced_affinity=%s",
            nameBuf, actualPrio, dualPin ? 1 : 0, affinityOk ? "OK" : "FALLBACK");
        return;
    }

    // Prioridad alta para el hilo principal de emulacion (nice negativo; intentamos -10, -8, -4).
    const int actualPrio = SetCurrentThreadPrioritySafe(-10, -8, -4);

    const FastCoreAffinityResult affinity = ApplyFastCoreAffinityToCurrentThread();
    if (affinity.detected) {
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
            "Emu thread: nice=%d | metric=%s | cpus(freq/cap)=[%s] | fastCores=[%s] | sched_setaffinity=%s (errno=%d)",
            actualPrio, affinity.useCapacity ? "cpu_capacity" : "max_freq",
            affinity.cpuSummary.c_str(), affinity.selectedSummary.c_str(),
            affinity.applied ? "OK" : "FAILED", affinity.schedErrno);
        return;
    }

    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "Emu thread: nice=%d | cpus(freq/cap)=[%s] | fast-core affinity not applied (homogeneous or unreadable)",
        actualPrio, affinity.cpuSummary.empty() ? "unavailable" : affinity.cpuSummary.c_str());
}
#endif

int NormalizeFastForwardPercent(int value) noexcept {
    switch (value) {
        case 0:
        case 50:
        case 150:
        case 200:
        case 300:
        case 400:
            return value;
        case 2:
            return 200;
        case 3:
            return 300;
        case 4:
            return 400;
        default:
            return 200;
    }
}

} // namespace

Emulator::Emulator(const Config& cfg)
    : cfg_(cfg),
      fastForwardMultiplier_(NormalizeFastForwardPercent(cfg.fastForwardMultiplier)),
      fastForwardFrameSkip_(cfg.fastForwardFrameSkip),
      adaptivePerformance_(cfg.adaptivePerformance),
      micSource_(static_cast<int>(cfg.micSource)),
      delegateAudioSpu_(cfg.delegateAudioSpu),
      isHeadlessGuest_(cfg.headlessGuest) {
    ComputeTextureCacheBudget(
        texCacheBudgetBytes_, texCacheMaxEntries_, texCacheRecycleMaxEntries_,
        cfg.lowMemGuest || cfg.headlessGuest);
    cfg_.fastForwardMultiplier = NormalizeFastForwardPercent(cfg.fastForwardMultiplier);
    audioSampleRate_.store(cfg_.audioSampleRate > 0 ? cfg_.audioSampleRate : 48000, std::memory_order_relaxed);
    frameSkipMode_.store(std::clamp(static_cast<int>(cfg.frameSkipMode), 0, 2), std::memory_order_relaxed);
    frameSkipMax_.store(std::clamp(cfg.maxConsecutiveFrameSkips, 0, 9), std::memory_order_relaxed);
    frameSkipSafe_.store(cfg.safeFrameSkip, std::memory_order_relaxed);
    SetLocalDataDir(cfg.dataDir);
}

Emulator::~Emulator() {
    Stop();
}

void Emulator::SetFirmwareUsername(const std::string& username) {
    std::lock_guard<std::mutex> lk(configMutex_);
    cfg_.firmwareUsername = username.empty() ? "PenguinDS" : username;
}

void Emulator::ApplyConfig(const Config& cfg) {
    bool syncRtcNow = false;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        const bool oldRtc = cfg_.syncRtc;
        cfg_.firmwareUsername = cfg.firmwareUsername.empty() ? "PenguinDS" : cfg.firmwareUsername;
        cfg_.firmwareLanguage = std::clamp(cfg.firmwareLanguage, 0, 5);
        cfg_.firmwareBirthdayMonth = std::clamp(cfg.firmwareBirthdayMonth, 1, 12);
        cfg_.firmwareBirthdayDay = std::clamp(cfg.firmwareBirthdayDay, 1, 31);
        cfg_.firmwareFavoriteColor = std::clamp(cfg.firmwareFavoriteColor, 0, 15);
        cfg_.arm9BiosPath = cfg.arm9BiosPath;
        cfg_.arm7BiosPath = cfg.arm7BiosPath;
        cfg_.firmwarePath = cfg.firmwarePath;
        cfg_.useJit = cfg.useJit;
        cfg_.syncRtc = cfg.syncRtc;
        cfg_.hardware3D = cfg.hardware3D;
        cfg_.threadedRender = cfg.threadedRender;
        cfg_.disableEdgeMarking = cfg.disableEdgeMarking;
        cfg_.depth16Bit = cfg.depth16Bit;
        cfg_.adaptivePerformance = cfg.adaptivePerformance;
        cfg_.frameSkipMode = static_cast<FrameSkipMode>(
            std::clamp(static_cast<int>(cfg.frameSkipMode), 0, 2));
        cfg_.maxConsecutiveFrameSkips = std::clamp(cfg.maxConsecutiveFrameSkips, 0, 9);
        cfg_.safeFrameSkip = cfg.safeFrameSkip;
        cfg_.audioInterpolation = std::clamp(cfg.audioInterpolation, 0, 3);
        cfg_.audioBitDepth = std::clamp(cfg.audioBitDepth, 0, 2);
        cfg_.fastForwardMultiplier = NormalizeFastForwardPercent(cfg.fastForwardMultiplier);
        cfg_.fastForwardFrameSkip = cfg.fastForwardFrameSkip;
        cfg_.micSource = cfg.micSource;

        fastForwardMultiplier_.store(cfg_.fastForwardMultiplier, std::memory_order_relaxed);
        fastForwardFrameSkip_.store(cfg_.fastForwardFrameSkip, std::memory_order_relaxed);
        adaptivePerformance_.store(cfg_.adaptivePerformance, std::memory_order_relaxed);
        micSource_.store(static_cast<int>(cfg_.micSource), std::memory_order_relaxed);
        frameSkipMode_.store(static_cast<int>(cfg_.frameSkipMode), std::memory_order_relaxed);
        frameSkipMax_.store(cfg_.maxConsecutiveFrameSkips, std::memory_order_relaxed);
        frameSkipSafe_.store(cfg_.safeFrameSkip, std::memory_order_relaxed);
        (void)oldRtc;
    }
    runtimeSettingsDirty_.store(true, std::memory_order_release);
}

void Emulator::SetMicSource(MicSource source) {
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        cfg_.micSource = source;
    }
    micSource_.store(static_cast<int>(source), std::memory_order_relaxed);
}

void Emulator::SetMicCallbacks(MicReadCallback readCb, MicActiveCallback activeCb) {
    std::lock_guard<std::mutex> lk(micMutex_);
    micReadCb_ = std::move(readCb);
    micActiveCb_ = std::move(activeCb);
}

void Emulator::OnMicStart() {
    std::lock_guard<std::mutex> lk(micMutex_);
    if (micActiveCb_) micActiveCb_(true);
}

void Emulator::OnMicStop() {
    std::lock_guard<std::mutex> lk(micMutex_);
    if (micActiveCb_) micActiveCb_(false);
}

int Emulator::ReadMicInput(int16_t* out, int maxSamples) {
    if (!out || maxSamples <= 0) return 0;
    const int src = micSource_.load(std::memory_order_relaxed);
    if (src == static_cast<int>(MicSource::kWhiteNoise)) {
        // Ruido de soplido turbulento de alta energia (picos cercanos a +-32700 + componente grave)
        // para activar juegos estrictos como Mario Kart DS (globos), Zelda PH/ST, Bowser's Inside Story,
        // WarioWare Touched!, Cooking Mama, Mario Party DS, Nintendogs y Resident Evil DS.
        for (int i = 0; i < maxSamples; ++i) {
            noiseState_ = noiseState_ * 1664525u + 1013904223u;
            const int32_t white = static_cast<int32_t>(noiseState_ >> 16) - 32768;
            blowLp_ += (white - blowLp_) >> 2;
            const uint32_t p = (blowPhase_++) & 0x3FFu;
            // Modulacion suave de rafaga para evitar un nivel plano y garantizar cruces por cero y picos.
            const int32_t env = (p < 768u) ? 5 : 3;
            const int32_t mixed = ((white * 2 + blowLp_ * 3) * env) >> 3;
            out[i] = static_cast<int16_t>(std::clamp(mixed, -32767, 32767));
        }
        return maxSamples;
    }
    if (src == static_cast<int>(MicSource::kDevice)) {
        std::lock_guard<std::mutex> lk(micMutex_);
        if (micReadCb_) {
            return micReadCb_(out, maxSamples);
        }
    }
    return 0;
}

void Emulator::SyncRtcToSystemTime() {
    if (!nds_) return;
    std::time_t now = std::time(nullptr);
    std::tm localTm{};
#ifdef _WIN32
    localtime_s(&localTm, &now);
#else
    localtime_r(&now, &localTm);
#endif
    nds_->RTC.SetDateTime(
        localTm.tm_year + 1900,
        localTm.tm_mon + 1,
        localTm.tm_mday,
        localTm.tm_hour,
        localTm.tm_min,
        localTm.tm_sec
    );
}

bool Emulator::InitConsole(std::string& error) {
    Config localCfg;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        localCfg = cfg_;
    }

    melonDS::NDSArgs args;                 // BIOS y firmware libres por defecto (modo NDS, sin DSi)
    args.BitDepth = static_cast<melonDS::AudioBitDepth>(std::clamp(localCfg.audioBitDepth, 0, 2));
    args.Interpolation = ToAudioInterpolation(localCfg.audioInterpolation);
    args.OutputSampleRate = localCfg.audioSampleRate;
    args.Renderer = nullptr;

    // BIOS opcional aportada por el usuario
    bool customArm9Loaded = false;
    bool customArm7Loaded = false;
    if (!localCfg.arm9BiosPath.empty()) {
        auto bios9 = std::make_unique<melonDS::ARM9BIOSImage>();
        if (LoadExactFile(localCfg.arm9BiosPath, bios9->data(), bios9->size())) {
            args.ARM9BIOS = std::move(bios9);
            customArm9Loaded = true;
        }
    }
    if (!localCfg.arm7BiosPath.empty()) {
        auto bios7 = std::make_unique<melonDS::ARM7BIOSImage>();
        if (LoadExactFile(localCfg.arm7BiosPath, bios7->data(), bios7->size())) {
            args.ARM7BIOS = std::move(bios7);
            customArm7Loaded = true;
        }
    }

    // Firmware opcional aportado por el usuario
    std::vector<uint8_t> customFwBytes;
    if (LoadFirmwareFile(localCfg.firmwarePath, customFwBytes)) {
        args.Firmware = melonDS::Firmware(customFwBytes.data(), static_cast<melonDS::u32>(customFwBytes.size()));
    }

    // Solo modifica datos de usuario en firmware generado (MELN); un firmware real conserva los suyos.
    size_t appliedNameLen = 0;
    const bool isGeneratedFw =
        (args.Firmware.GetHeader().Identifier == melonDS::GENERATED_FIRMWARE_IDENTIFIER);
    if (isGeneratedFw) {
        std::u16string nick = Utf8ToUtf16Max10(localCfg.firmwareUsername);
        if (nick.empty()) nick = u"PenguinDS";
        appliedNameLen = nick.size();
        const int lang = std::clamp(localCfg.firmwareLanguage, 0, 5);
        const int month = std::clamp(localCfg.firmwareBirthdayMonth, 1, 12);
        const int day = std::clamp(localCfg.firmwareBirthdayDay, 1, 31);
        const int favColor = std::clamp(localCfg.firmwareFavoriteColor, 0, 15);

        for (auto& ud : args.Firmware.GetUserData()) {
            std::memset(ud.Nickname, 0, sizeof(ud.Nickname));
            std::memcpy(ud.Nickname, nick.data(), nick.size() * sizeof(char16_t));
            ud.NameLength = static_cast<melonDS::u16>(nick.size());
            ud.FavoriteColor = static_cast<melonDS::u8>(favColor);
            ud.BirthdayMonth = static_cast<melonDS::u8>(month);
            ud.BirthdayDay = static_cast<melonDS::u8>(day);
            ud.Settings = static_cast<melonDS::u16>((ud.Settings & ~0x0007u) | static_cast<melonDS::u16>(lang));
            if (ud.ExtendedSettings.Unknown0 == 0x01) {
                ud.ExtendedSettings.ExtendedLanguage = static_cast<melonDS::Firmware::Language>(lang);
            }
            ud.UpdateChecksum();
        }
    }

    // Evita colisiones de direccion MAC en Wi-Fi/Ni-Fi entre Host (slot 0) e invitados (slots 1..7),
    // o entre telefonos en salas P2P (ENet/WMService) usando el mismo firmware.bin.
    // Solo se modifica en memoria; archivos en disco no cambian.
    if (localCfg.guestIndex > 0) {
        auto& fwHeader = args.Firmware.GetHeader();
        fwHeader.MacAddr[5] = static_cast<melonDS::u8>(
            fwHeader.MacAddr[5] + static_cast<melonDS::u8>(localCfg.guestIndex & 0xFF));
        fwHeader.UpdateChecksum();
    } else if (P2PMultiplayer::IsActive()) {
        auto& fwHeader = args.Firmware.GetHeader();
        uint8_t p2pMac[6]{};
        P2PMultiplayer::CopyAssignedMac(p2pMac);
        std::memcpy(fwHeader.MacAddr.data(), p2pMac, 6);
        fwHeader.UpdateChecksum();
    }

    melonDS::JITArgs jitArgs;
    jitArgs.MaxBlockSize = (localCfg.headlessGuest && localCfg.lowMemGuest) ? 24 : 64;
    jitArgs.LiteralOptimizations = true;
    jitArgs.BranchOptimizations = true;
    // Invitados secundarios en Host evitan reservar 8 GiB de VA fastmem si hay muchos slots.
    jitArgs.FastMemory = !(localCfg.headlessGuest && localCfg.lowMemGuest);
#if defined(JIT_ENABLED) && (defined(__aarch64__) || defined(__x86_64__))
    if (localCfg.useJit) {
        args.JIT = jitArgs;
    } else {
        args.JIT = std::nullopt;
    }
#else
    args.JIT = std::nullopt;
#endif

    auto nds = std::make_unique<melonDS::NDS>(std::move(args), this);
    if (!nds) { error = "No se pudo crear la consola"; return false; }
    nds->SPU.SetHostMixingEnabled(!delegateAudioSpu_.load(std::memory_order_acquire));

#ifdef __ANDROID__
    LogJitAndFastmemStatus(*nds, localCfg.useJit, jitArgs);
#endif

    // SoftRenderer (en hilo aparte cuando threadedRender=true y no es invitado headless)
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "InitConsole: installing software renderer");
#endif
    nds->SetRenderer(std::make_unique<melonDS::SoftRenderer>(*nds));
    melonDS::RendererSettings rs{};
    rs.ScaleFactor = 1;
    const bool dualPin = IsHostDualBigCorePinningActive();
    const bool guestThreaded = localCfg.headlessGuest && !localCfg.lowMemGuest &&
                               localCfg.threadedRender && localCfg.guestIndex <= 2 &&
                               !dualPin;
    // No forzar Threaded=false ni Depth16Bit=true desde el modo MP: llamar a SetupRenderThread()
    // en caliente provoca tirones y anula los ajustes de video que el usuario activo.
    rs.Threaded = localCfg.headlessGuest ? guestThreaded : localCfg.threadedRender;
    rs.DisableEdgeMarking = localCfg.disableEdgeMarking || localCfg.headlessGuest;
    rs.Depth16Bit = localCfg.depth16Bit || localCfg.headlessGuest;
    rs.KeepMainScreenTop = localCfg.keepMainScreenTop;
    rs.HiresCoordinates = false;
    rs.BetterPolygons = false;
    rs.TextureCacheBudgetBytes = texCacheBudgetBytes_;
    rs.TextureCacheMaxEntries = texCacheMaxEntries_;
    rs.TextureCacheRecycleMaxEntries = texCacheRecycleMaxEntries_;
    const int fastCoresInit = GetFastCoreCount();
    const unsigned int hwThreadsInit = std::thread::hardware_concurrency();
    const int idealBandsInit = (fastCoresInit >= 2)
        ? std::clamp(fastCoresInit, 2, 4)
        : (hwThreadsInit >= 6 ? 3 : 2);
    rs.AllowParallelBands = localCfg.headlessGuest ? false : (hwThreadsInit >= 4 || fastCoresInit >= 2);
    rs.MaxParallelBands = idealBandsInit;
    rs.DisablePostProcess = localCfg.disablePostProcess;
    rs.Hardware3D = !localCfg.headlessGuest && localCfg.hardware3D;
    {
        ScopedGuestThreadHint guestHint(localCfg.headlessGuest);
        nds->GetRenderer().SetRenderSettings(rs);
    }
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;

#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "InitConsole: renderer ready (hw3d=%d)", rs.Hardware3D ? 1 : 0);
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "Console config: mode=NDS (DSi=0) | bios9=%s | bios7=%s | firmware=%s (user=%s, len=%zu, lang=%d, color=%d, bday=%02d/%02d) | renderer=%s | scale=%dx | 3dThreaded=%d | bands=%d(%d) | audioRate=%d | audioInterp=%d",
        customArm9Loaded ? "custom" : "free",
        customArm7Loaded ? "custom" : "free",
        isGeneratedFw ? "generated" : "custom",
        localCfg.firmwareUsername.empty() ? "PenguinDS" : localCfg.firmwareUsername.c_str(),
        appliedNameLen,
        localCfg.firmwareLanguage,
        localCfg.firmwareFavoriteColor,
        localCfg.firmwareBirthdayDay,
        localCfg.firmwareBirthdayMonth,
        rs.Hardware3D ? "Soft2D+GLES3_3D" : "SoftRenderer",
        rs.ScaleFactor,
        rs.Threaded ? 1 : 0,
        rs.AllowParallelBands ? 1 : 0,
        rs.MaxParallelBands,
        localCfg.audioSampleRate,
        localCfg.audioInterpolation);
#endif

    // Reemplazo seguro frente a RunOneFrame() (hilo de emulacion o runner headless)
    // y frente a ReadAudio() (que usa try_lock sobre ndsMutex_ y nunca se bloquea).
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    nds_ = std::move(nds);
    if (localCfg.syncRtc) {
        SyncRtcToSystemTime();
    }
    return true;
}

bool Emulator::LoadRom(std::unique_ptr<uint8_t[]> data, uint32_t size,
                       const std::string& romName, const std::string& savePath,
                       std::string& error) {
    return LoadRom(MakeRomBuffer(std::move(data)), size, romName, savePath, error);
}

bool Emulator::LoadRom(RomBuffer data, uint32_t size,
                       const std::string& romName, const std::string& savePath,
                       std::string& error) {
    Stop();   // detiene el hilo de emulacion si estaba corriendo
    manualFrameSkipsRemaining_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
    automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    currentFrameSkipped_ = false;
    runFastForward_ = false;
    lastFastForwardPresentNs_ = 0;
    autoSkipWorkEstimateNs_[0] = 0.0;
    autoSkipWorkEstimateNs_[1] = 0.0;
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;

    // Leer el .sav existente (si lo hay)
    std::unique_ptr<uint8_t[]> sram;
    uint32_t sramLen = 0;
    if (FILE* f = std::fopen(savePath.c_str(), "rb")) {
        std::fseek(f, 0, SEEK_END);
        long len = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (len > 0) {
            sram = std::make_unique<uint8_t[]>(len);
            if (std::fread(sram.get(), 1, len, f) == (size_t)len) sramLen = (uint32_t)len;
            else sram.reset();
        }
        std::fclose(f);
    }
    {
        std::lock_guard<std::mutex> lk(saveMutex_);
        savePath_ = savePath;
        saveFileLen_ = sramLen;
        saveDirty_ = false;
        saveDirtyMin_ = 0;
        saveDirtyMax_ = 0;
        saveFirstDirtyNs_ = 0;
        saveLastWriteNs_ = 0;
    }

    if (!InitConsole(error)) return false;   // consola limpia en cada ROM

    melonDS::NDSCart::NDSCartArgs cartArgs;
    cartArgs.SRAM = std::move(sram);
    cartArgs.SRAMLength = sramLen;

    auto cart = melonDS::NDSCart::ParseROM(std::move(data), size, this, std::move(cartArgs));
    if (!cart) { error = "ROM invalida o no soportada"; return false; }

    {
        const auto& hdr = cart->GetHeader();
        std::memcpy(gameCode_, hdr.GameCode, 4);
        gameCode_[4] = '\0';
        gameCompat_ = LookupGameCompat(hdr.GameCode);
#ifdef __ANDROID__
        if (gameCompat_.title) {
            __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                "GameCompat [%s]: %s | keepEdge=%d | keepDepth24=%d | safeSkip=%d | tightWifi=%d",
                gameCode_, gameCompat_.title,
                gameCompat_.preserveEdgeMarking ? 1 : 0,
                gameCompat_.preserveDepth24Bit ? 1 : 0,
                gameCompat_.enforceSafeFrameSkip ? 1 : 0,
                gameCompat_.tightWifiTiming ? 1 : 0);
        }
#endif
    }

    bool syncRtc = false;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        syncRtc = cfg_.syncRtc;
    }

    {
        std::lock_guard<std::mutex> stepLk(emuStepMutex_);
        std::lock_guard<std::mutex> lk(ndsMutex_);
        romName_ = romName;
        nds_->SetNDSCart(std::move(cart));
        nds_->Reset();
        if (syncRtc) {
            SyncRtcToSystemTime();
        }
        if (nds_->NeedsDirectBoot())
            nds_->SetupDirectBoot(romName);
        if (!isHeadlessGuest_ && P2PMultiplayer::IsActive()) {
            P2PMultiplayer::AttachConsole(nds_.get(), this, /*isFirmwareBoot=*/false);
        }
    }
    return true;
}

bool Emulator::BootFirmware(std::string& error) {
    Stop();
    manualFrameSkipsRemaining_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
    automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    currentFrameSkipped_ = false;
    runFastForward_ = false;
    lastFastForwardPresentNs_ = 0;
    autoSkipWorkEstimateNs_[0] = 0.0;
    autoSkipWorkEstimateNs_[1] = 0.0;
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;

    {
        std::lock_guard<std::mutex> lk(saveMutex_);
        savePath_.clear();
        saveFileLen_ = 0;
        saveDirty_ = false;
        saveDirtyMin_ = 0;
        saveDirtyMax_ = 0;
        saveFirstDirtyNs_ = 0;
        saveLastWriteNs_ = 0;
    }

    if (!InitConsole(error)) return false;

    bool syncRtc = false;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        syncRtc = cfg_.syncRtc;
    }

    {
        std::lock_guard<std::mutex> stepLk(emuStepMutex_);
        std::lock_guard<std::mutex> lk(ndsMutex_);
        if (nds_->NeedsDirectBoot()) {
            error = "Descarga DS requiere BIOS ARM9/ARM7 nativas y firmware.bin arrancable de Nintendo DS (no FreeBIOS ni firmware generado).";
            nds_.reset();
            return false;
        }
        romName_ = "DS Firmware";
        std::memset(gameCode_, 0, sizeof(gameCode_));
        gameCompat_ = {};
        nds_->SetNDSCart(nullptr);
        nds_->Reset();
        if (syncRtc) {
            SyncRtcToSystemTime();
        }
        if (!isHeadlessGuest_ && P2PMultiplayer::IsActive()) {
            P2PMultiplayer::AttachConsole(nds_.get(), this, /*isFirmwareBoot=*/true);
        }
    }
    return true;
}

void Emulator::SetFrameCallback(FrameCallback cb) {
    std::lock_guard<std::mutex> lk(cbMutex_);
    frameCb_ = std::move(cb);
}

void Emulator::Reset() {
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return;
    manualFrameSkipsRemaining_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
    automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    currentFrameSkipped_ = false;
    runFastForward_ = false;
    lastFastForwardPresentNs_ = 0;
    autoSkipWorkEstimateNs_[0] = 0.0;
    autoSkipWorkEstimateNs_[1] = 0.0;
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;
    bool syncRtc = false;
    {
        std::lock_guard<std::mutex> cfgLk(configMutex_);
        syncRtc = cfg_.syncRtc;
    }
    nds_->Reset();
    if (syncRtc) {
        SyncRtcToSystemTime();
    }
    // Direct boot necesita un cartucho: sin ROM no hay nada que arrancar
    if (nds_->CartInserted() && nds_->NeedsDirectBoot())
        nds_->SetupDirectBoot(romName_.empty() ? std::string("game.nds") : romName_);
    if (!isHeadlessGuest_ && P2PMultiplayer::IsActive()) {
        P2PMultiplayer::AttachConsole(nds_.get(), this, !nds_->CartInserted());
    }
}

bool Emulator::WriteFullSaveLocked() {
    if (!nds_) return false;
    const uint8_t* data = nds_->GetNDSSave();
    const uint32_t len = nds_->GetNDSSaveLength();
    std::lock_guard<std::mutex> lk(saveMutex_);
    if (savePath_.empty() || !data || len == 0) return false;

    FILE* f = std::fopen(savePath_.c_str(), "wb");
    if (!f) return false;
    const size_t written = std::fwrite(data, 1, len, f);
    std::fflush(f);
#ifdef __ANDROID__
    ::fsync(fileno(f));
#endif
    std::fclose(f);
    saveFileLen_ = len;
    saveDirty_ = false;
    saveDirtyMin_ = 0;
    saveDirtyMax_ = 0;
    saveFirstDirtyNs_ = 0;
    saveLastWriteNs_ = 0;
    return written == len;
}

bool Emulator::FlushDirtySaveLocked() {
    if (!nds_) return false;
    const uint8_t* data = nds_->GetNDSSave();
    const uint32_t len = nds_->GetNDSSaveLength();
    std::lock_guard<std::mutex> lk(saveMutex_);
    if (!saveDirty_ || savePath_.empty() || !data || len == 0) return false;
    if (saveFileLen_ != len) {
        FILE* f = std::fopen(savePath_.c_str(), "wb");
        if (!f) return false;
        const size_t written = std::fwrite(data, 1, len, f);
        std::fflush(f);
        std::fclose(f);
        if (written != len) return false;
        saveFileLen_ = len;
    } else {
        const uint32_t off = std::min(saveDirtyMin_, len);
        const uint32_t end = std::min(saveDirtyMax_, len);
        if (end > off) {
            FILE* f = std::fopen(savePath_.c_str(), "r+b");
            if (!f) {
                f = std::fopen(savePath_.c_str(), "wb");
                if (!f) return false;
                std::fwrite(data, 1, len, f);
            } else {
                std::fseek(f, static_cast<long>(off), SEEK_SET);
                std::fwrite(data + off, 1, end - off, f);
            }
            std::fflush(f);
            std::fclose(f);
        }
    }
    saveDirty_ = false;
    saveDirtyMin_ = 0;
    saveDirtyMax_ = 0;
    saveFirstDirtyNs_ = 0;
    saveLastWriteNs_ = 0;
    return true;
}

void Emulator::FlushDirtySaveIfDue(bool force) {
    bool shouldFlush = false;
    {
        std::lock_guard<std::mutex> lk(saveMutex_);
        if (saveDirty_) {
            if (force) {
                shouldFlush = true;
            } else {
                const int64_t now = NowNs();
                if ((now - saveLastWriteNs_) >= kSaveDebounceNs ||
                    (saveFirstDirtyNs_ > 0 && (now - saveFirstDirtyNs_) >= kSaveMaxDeferNs)) {
                    shouldFlush = true;
                }
            }
        }
    }
    if (shouldFlush) {
        FlushDirtySaveLocked();
    }
}

bool Emulator::FlushSave() {
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    return WriteFullSaveLocked();
}

bool Emulator::SaveStateToFile(const std::string& path) {
    if (path.empty()) return false;
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return false;

    melonDS::Savestate state(melonDS::Savestate::DEFAULT_SIZE);
    if (state.Error) return false;
    {
        std::lock_guard<std::mutex> configLk(configMutex_);
        state.IncludeSRAM = cfg_.includeSavestateSram;
    }
    if (!nds_->DoSavestate(&state) || state.Error) return false;
    state.Finish();
    if (state.Error || !state.Buffer() || state.Length() == 0) return false;

    // Pre/PostSavestate dejan un render 3D listo para el siguiente frame visible:
    // hay que dibujarlo para consumir su imagen y sus semaforos.
    currentFrameSkipped_ = false;
    lastFastForwardPresentNs_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
    automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    autoSkipWorkEstimateNs_[0] = 0.0;
    autoSkipWorkEstimateNs_[1] = 0.0;
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;

    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const size_t written = std::fwrite(state.Buffer(), 1, state.Length(), f);
    std::fflush(f);
#ifdef __ANDROID__
    ::fsync(fileno(f));
#endif
    std::fclose(f);
    return written == state.Length();
}

bool Emulator::LoadStateFromFile(const std::string& path) {
    if (path.empty()) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long len = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (len <= 0) {
        std::fclose(f);
        return false;
    }
    std::vector<uint8_t> buf(static_cast<size_t>(len));
    const size_t readBytes = std::fread(buf.data(), 1, buf.size(), f);
    std::fclose(f);
    if (readBytes != buf.size()) return false;

    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return false;

    melonDS::Savestate state(buf.data(), static_cast<melonDS::u32>(buf.size()), false);
    if (state.Error) return false;
    if (!nds_->DoSavestate(&state) || state.Error) return false;

    if (state.SRAMIncluded)
        WriteFullSaveLocked();

    // PostSavestate deja un render 3D listo para el siguiente frame visible:
    // hay que dibujarlo para consumir su imagen y sus semaforos.
    currentFrameSkipped_ = false;
    lastFastForwardPresentNs_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
    automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    autoSkipWorkEstimateNs_[0] = 0.0;
    autoSkipWorkEstimateNs_[1] = 0.0;
    adaptiveLevel_ = 0;
    adaptiveSlowFrames_ = 0;
    adaptiveFastFrames_ = 0;

    void* top = nullptr;
    void* bottom = nullptr;
    if (nds_->GPU.GetFramebuffers(&top, &bottom) && top && bottom) {
        std::lock_guard<std::mutex> cbLk(cbMutex_);
        if (frameCb_) {
            frameCb_(static_cast<const uint32_t*>(top), static_cast<const uint32_t*>(bottom));
        }
    }
    return true;
}

bool Emulator::Begin() {
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return false;
    nds_->Start();
    return true;
}

void Emulator::Start() {
    std::lock_guard<std::mutex> lifeLk(lifecycleMutex_);
    if (running_.load(std::memory_order_acquire) || thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> stepLk(emuStepMutex_);
        std::lock_guard<std::mutex> lk(ndsMutex_);
        if (!nds_) return;
        nds_->Start();
    }
    {
        std::lock_guard<std::mutex> lk(pauseMutex_);
        paused_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
    }
    try {
        thread_ = std::thread([this] { ThreadMain(); });
    } catch (...) {
        {
            std::lock_guard<std::mutex> lk(pauseMutex_);
            running_.store(false, std::memory_order_release);
        }
        pauseCv_.notify_all();
        throw;
    }
}

void Emulator::Pause() {
    std::unique_lock<std::mutex> lk(pauseMutex_);
    paused_.store(true, std::memory_order_release);
    paceCv_.notify_all();
    if (std::this_thread::get_id() == emuThreadId_) return;
    if (!running_.load(std::memory_order_acquire)) return;
    // Espera acotada hasta que termine el frame activo para evitar carreras con FlushSave/audio/mic
    // sin riesgo de bloqueo indefinido si el sistema pausa un driver de render.
    pauseAckCv_.wait_for(lk, std::chrono::milliseconds(500), [this] {
        return !inFrame_ || !running_.load(std::memory_order_acquire);
    });
    lk.unlock();
    FlushDirtySaveIfDue(true);
}

void Emulator::Resume() {
    {
        std::lock_guard<std::mutex> lk(pauseMutex_);
        paused_.store(false, std::memory_order_release);
    }
    pauseCv_.notify_all();
}

void Emulator::Stop() {
    std::lock_guard<std::mutex> lifeLk(lifecycleMutex_);
    {
        // running_ se cambia con pauseMutex_ tomado: si no, el hilo pausado puede evaluar el
        // predicado, perder este notify y quedarse dormido para siempre (join colgado al salir).
        std::lock_guard<std::mutex> lk(pauseMutex_);
        running_.store(false, std::memory_order_release);
    }
    pauseCv_.notify_all();
    pauseAckCv_.notify_all();
    paceCv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (!isHeadlessGuest_ && nds_) {
        P2PMultiplayer::DetachConsole(nds_.get());
    }
    FlushDirtySaveIfDue(true);
}

void Emulator::WakeFromPace() noexcept {
    paceWakePending_.store(true, std::memory_order_release);
    paceWakeSeq_.fetch_add(1, std::memory_order_release);
    paceCv_.notify_one();
}

void Emulator::SetAudioActive(bool active, int bufferFrames) {
    audioBufFrames_ = bufferFrames > 0 ? bufferFrames : 1024;
    audioActive_ = active;
}

void Emulator::SetAudioSampleRate(int sampleRate) {
    if (sampleRate > 0) {
        pendingSampleRate_.store(sampleRate, std::memory_order_release);
    }
}

void Emulator::ApplyRendererAndAudioSettings(const Config& localCfg, int adaptiveLevel) {
    if (!nds_) return;
    melonDS::RendererSettings rs{};
    rs.ScaleFactor = 1;
    const bool dualPin = IsHostDualBigCorePinningActive();
    const bool guestThreaded = localCfg.headlessGuest && !localCfg.lowMemGuest &&
                               localCfg.threadedRender && localCfg.guestIndex <= 2 &&
                               !dualPin;
    // No forzar Threaded=false ni Depth16Bit=true desde el modo MP: llamar a SetupRenderThread()
    // en caliente provoca tirones y anula los ajustes de video que el usuario activo.
    rs.Threaded = localCfg.headlessGuest ? guestThreaded : localCfg.threadedRender;
    // El gobernador adaptativo no desactiva edge marking en juegos que dependen de contornos.
    const bool allowAdaptiveNoEdge = !gameCompat_.preserveEdgeMarking;
    rs.DisableEdgeMarking = localCfg.disableEdgeMarking || localCfg.headlessGuest ||
                            (adaptiveLevel >= 1 && allowAdaptiveNoEdge);
    rs.Depth16Bit = localCfg.headlessGuest
        ? (localCfg.depth16Bit && !gameCompat_.preserveDepth24Bit)
        : localCfg.depth16Bit;
    rs.KeepMainScreenTop = localCfg.keepMainScreenTop;
    rs.HiresCoordinates = false;
    rs.BetterPolygons = false;
    rs.TextureCacheBudgetBytes = texCacheBudgetBytes_;
    rs.TextureCacheMaxEntries = texCacheMaxEntries_;
    rs.TextureCacheRecycleMaxEntries = texCacheRecycleMaxEntries_;
    const int fastCoresRun = GetFastCoreCount();
    const unsigned int hwThreadsRun = std::thread::hardware_concurrency();
    const int idealBandsRun = (fastCoresRun >= 2)
        ? std::clamp(fastCoresRun, 2, 4)
        : (hwThreadsRun >= 6 ? 3 : 2);
    rs.AllowParallelBands = localCfg.headlessGuest ? false : (hwThreadsRun >= 4 || fastCoresRun >= 2);
    rs.MaxParallelBands = idealBandsRun;
    rs.DisablePostProcess = localCfg.disablePostProcess;
    rs.Hardware3D = !localCfg.headlessGuest && localCfg.hardware3D;
    {
        ScopedGuestThreadHint guestHint(localCfg.headlessGuest);
        nds_->GetRenderer().SetRenderSettings(rs);
    }

    const bool hostMix = !delegateAudioSpu_.load(std::memory_order_acquire);
    nds_->SPU.SetHostMixingEnabled(hostMix);
    // Invitados respetan interpolacion lineal (1) y salida de 16 bits para evitar
    // aspereza/ruido de cuantizacion al comprimir por ADPCM 4:1 en juegos exigentes.
    const int effInterp = localCfg.headlessGuest
        ? std::min(localCfg.audioInterpolation, 1)
        : ((adaptiveLevel >= 2) ? 0 : localCfg.audioInterpolation);
    nds_->SPU.SetInterpolation(ToAudioInterpolation(effInterp));
    nds_->SPU.SetDegrade10Bit(localCfg.headlessGuest
        ? melonDS::AudioBitDepth::_16Bit
        : static_cast<melonDS::AudioBitDepth>(localCfg.audioBitDepth));
}

void Emulator::SetDelegateAudioSpu(bool enabled) noexcept {
    delegateAudioSpu_.store(enabled, std::memory_order_release);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (nds_) nds_->SPU.SetHostMixingEnabled(!enabled);
}

void Emulator::SetHostMultiplayerBoost(bool enabled) noexcept {
    const bool prev = hostMpBoost_.exchange(enabled, std::memory_order_acq_rel);
    if (prev == enabled) return;
    runtimeSettingsDirty_.store(true, std::memory_order_release);
    std::unique_lock<std::mutex> stepLk(emuStepMutex_, std::try_to_lock);
    if (!stepLk.owns_lock()) return;
    Config localCfg;
    {
        std::lock_guard<std::mutex> cfgLk(configMutex_);
        localCfg = cfg_;
    }
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (nds_) {
        ApplyRendererAndAudioSettings(localCfg, adaptiveLevel_);
        runtimeSettingsDirty_.store(false, std::memory_order_release);
    }
}

bool Emulator::ReadSpuRegisterSnapshot(uint8_t out[264]) {
    if (!out) return false;
    std::unique_lock<std::mutex> lk(ndsMutex_, std::try_to_lock);
    if (!lk.owns_lock() || !nds_) return false;
    nds_->SPU.ReadRegisterSnapshot(out);
    return true;
}

bool Emulator::ReadSaveBytes(std::vector<uint8_t>& out) {
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return false;
    const uint8_t* data = nds_->GetNDSSave();
    const uint32_t len = nds_->GetNDSSaveLength();
    if (!data || len == 0) return false;
    out.assign(data, data + len);
    return true;
}

bool Emulator::ReplaceSaveBytes(const uint8_t* data, uint32_t size) {
    if (!data || size == 0) return false;
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return false;
    nds_->SetNDSSave(data, size);
    return WriteFullSaveLocked();
}

void Emulator::UpdateAdaptiveGovernor(int64_t frameWorkNs, bool isFastForward) {
    if (!adaptivePerformance_.load(std::memory_order_relaxed)) {
        if (adaptiveLevel_ != 0) {
            adaptiveLevel_ = 0;
            adaptiveSlowFrames_ = 0;
            adaptiveFastFrames_ = 0;
            Config localCfg;
            {
                std::lock_guard<std::mutex> lk(configMutex_);
                localCfg = cfg_;
            }
            ApplyRendererAndAudioSettings(localCfg, 0);
        }
        return;
    }
    if (isFastForward) return;

    // Histeresis DRS con backoff exponencial (inspirada en NucleoDual64 dynamic_scale.c)
    // para evitar oscilaciones en escenas al limite (p. ej. replays de Mario Kart DS).
    if (adaptiveCooldown_ > 0) --adaptiveCooldown_;

    int newLevel = adaptiveLevel_;
    if (adaptiveProbeLeft_ > 0) {
        --adaptiveProbeLeft_;
        if (frameWorkNs > kAdaptiveSlowThresholdNs) {
            ++adaptiveSlowFrames_;
            adaptiveFastFrames_ = 0;
            if (adaptiveSlowFrames_ >= kAdaptiveLevel1SlowFrames && newLevel < 2) {
                ++newLevel;
                adaptiveProbeLeft_ = 0;
                adaptiveCooldown_ = kAdaptiveCooldownFrames;
                adaptiveDwellNeeded_ = std::min(adaptiveDwellNeeded_ * 2, kAdaptiveRecoverMaxFrames);
                adaptiveSlowFrames_ = 0;
            }
        } else {
            adaptiveSlowFrames_ = 0;
            if (adaptiveProbeLeft_ == 0) {
                adaptiveDwellNeeded_ = kAdaptiveRecoverFastFrames;
            }
        }
    } else if (frameWorkNs > kAdaptiveSlowThresholdNs) {
        ++adaptiveSlowFrames_;
        adaptiveFastFrames_ = 0;
        if (adaptiveCooldown_ == 0) {
            if (adaptiveSlowFrames_ >= kAdaptiveLevel2SlowFrames && newLevel < 2) {
                newLevel = 2;
                adaptiveCooldown_ = kAdaptiveCooldownFrames;
            } else if (adaptiveSlowFrames_ >= kAdaptiveLevel1SlowFrames && newLevel < 1) {
                newLevel = 1;
                adaptiveCooldown_ = kAdaptiveCooldownFrames;
            }
        }
    } else if (frameWorkNs < kAdaptiveFastThresholdNs) {
        ++adaptiveFastFrames_;
        adaptiveSlowFrames_ = 0;
        if (adaptiveFastFrames_ >= adaptiveDwellNeeded_ && newLevel > 0) {
            --newLevel;
            adaptiveFastFrames_ = 0;
            adaptiveProbeLeft_ = kAdaptiveProbeFrames;
        }
    } else {
        adaptiveSlowFrames_ = 0;
        adaptiveFastFrames_ = 0;
    }

    if (newLevel != adaptiveLevel_) {
        adaptiveLevel_ = newLevel;
        Config localCfg;
        {
            std::lock_guard<std::mutex> lk(configMutex_);
            localCfg = cfg_;
        }
        ApplyRendererAndAudioSettings(localCfg, adaptiveLevel_);
    }
}

void Emulator::ApplyPendingRuntimeSettings() {
    const bool runtimeSettingsDirty =
        runtimeSettingsDirty_.exchange(false, std::memory_order_acquire);
    if (!runtimeSettingsDirty || !nds_) {
        return;
    }
    Config localCfg;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        localCfg = cfg_;
    }

    if (!localCfg.adaptivePerformance) {
        adaptiveLevel_ = 0;
        adaptiveSlowFrames_ = 0;
        adaptiveFastFrames_ = 0;
    }
    ApplyRendererAndAudioSettings(localCfg, adaptiveLevel_);
#ifdef __ANDROID__
    if (!isHeadlessGuest_) {
        UpdateHostThermalAffinity();
    }
#endif

    if (localCfg.syncRtc) {
        SyncRtcToSystemTime();
    }
}

void Emulator::ApplyInput() {
    uint32_t pressed = buttons_.load(std::memory_order_acquire);
    nds_->SetKeyMask(~pressed & 0xFFF);

    if (touching_.load(std::memory_order_acquire)) {
        pendingTap_.store(false, std::memory_order_release);
        const int x = touchX_.load(std::memory_order_relaxed);
        const int y = touchY_.load(std::memory_order_relaxed);
        nds_->TouchScreen(
            static_cast<uint16_t>(x < 0 ? 0 : (x > kScreenW - 1 ? kScreenW - 1 : x)),
            static_cast<uint16_t>(y < 0 ? 0 : (y > kScreenH - 1 ? kScreenH - 1 : y)));
        wasTouching_ = true;
    } else if (pendingTap_.exchange(false, std::memory_order_acq_rel)) {
        // Garantiza que toques breves (<1 frame) se registren al menos durante 1 frame DS completo.
        const int x = pendingTapX_.load(std::memory_order_relaxed);
        const int y = pendingTapY_.load(std::memory_order_relaxed);
        nds_->TouchScreen(
            static_cast<uint16_t>(x < 0 ? 0 : (x > kScreenW - 1 ? kScreenW - 1 : x)),
            static_cast<uint16_t>(y < 0 ? 0 : (y > kScreenH - 1 ? kScreenH - 1 : y)));
        wasTouching_ = true;
    } else if (wasTouching_) {
        nds_->ReleaseScreen();
        wasTouching_ = false;
    }

    const bool lid = lidClosed_.load(std::memory_order_acquire);
    if (lid != wasLidClosed_) {
        nds_->SetLidClosed(lid);
        wasLidClosed_ = lid;
    }
}

bool Emulator::ShouldSkipFrame() {
    if (clientSkipRequested_.exchange(false, std::memory_order_acq_rel)) {
        const bool captureActive = nds_ &&
            (nds_->GPU.CaptureEnable || (nds_->GPU.CaptureCnt & (1u << 31)));
        if (!captureActive) {
            ++consecutiveFrameSkips_;
            return true;
        }
    }
    auto mode = static_cast<FrameSkipMode>(
        std::clamp(frameSkipMode_.load(std::memory_order_relaxed), 0, 2));
    int maxSkips = std::clamp(frameSkipMax_.load(std::memory_order_relaxed), 0, 9);
    // Respetar FrameSkip=NONE del usuario; solo el gobernador adaptativo opt-in escala saltos.
    if (mode == FrameSkipMode::kAutomatic && adaptiveLevel_ >= 2 && maxSkips < 3) {
        maxSkips = 3;
    }
    const bool safeSkip = frameSkipSafe_.load(std::memory_order_relaxed) || gameCompat_.enforceSafeFrameSkip;
    const bool fastForward = fastForward_.load(std::memory_order_acquire);
    const int mult = fastForwardMultiplier_.load(std::memory_order_relaxed);
    const bool isTrueFastForward = fastForward && (mult == 0 || mult > 100);
    const int64_t targetFrameNs = (fastForward && mult > 0)
        ? (kFrameNs * 100 / mult)
        : kFrameNs;

    const bool configChanged = mode != lastFrameSkipMode_ ||
        maxSkips != lastMaxConsecutiveFrameSkips_;
    if (configChanged) {
        lastFrameSkipMode_ = mode;
        lastMaxConsecutiveFrameSkips_ = maxSkips;
        manualFrameSkipsRemaining_ = mode == FrameSkipMode::kManual ? maxSkips : 0;
        consecutiveFrameSkips_ = 0;
        automaticFrameSkipActive_ = false;
        automaticSkipRamp_ = kAutoSkipInitialConsecutive;
    }

    const bool captureActive = nds_ &&
        (nds_->GPU.CaptureEnable || (nds_->GPU.CaptureCnt & (1u << 31)));

    // En avance rapido (>100% o ilimitado), el frameskip medido omite los frames intermedios
    // y presenta ~1 frame cada 16,7 ms reales para que la pantalla siga fluida sin congelarse
    // ni desperdiciar CPU/GPU en frames que el monitor no puede mostrar.
    if (isTrueFastForward && fastForwardFrameSkip_.load(std::memory_order_relaxed)) {
        const int64_t nowNs = NowNs();
        const bool dueForPresent =
            lastFastForwardPresentNs_ == 0 || (nowNs - lastFastForwardPresentNs_) >= kFrameNs;
        const bool wantsFfSkip = !dueForPresent;
        const bool skip = wantsFfSkip && !(safeSkip && captureActive);
        if (skip) {
            ++consecutiveFrameSkips_;
        } else {
            consecutiveFrameSkips_ = 0;
            if (dueForPresent)
                lastFastForwardPresentNs_ = nowNs;
        }
        return skip;
    }

    if (mode == FrameSkipMode::kNone || maxSkips == 0) {
        manualFrameSkipsRemaining_ = 0;
        consecutiveFrameSkips_ = 0;
        automaticFrameSkipActive_ = false;
        automaticSkipRamp_ = kAutoSkipInitialConsecutive;
        return false;
    }

    bool wantsSkip = false;
    if (mode == FrameSkipMode::kManual) {
        wantsSkip = manualFrameSkipsRemaining_ > 0;
    } else {
        // Se decide el salto del SIGUIENTE frame proyectando el atraso si se dibuja (evita
        // oscilacion tipo diente de sierra 60/30 fps al alternar estimaciones de frame dibujado vs saltado).
        int64_t projectedDrawLagNs = 0;
        if (pacingActive_) {
            const double drawnEstimate = autoSkipWorkEstimateNs_[0] > 0.0
                ? autoSkipWorkEstimateNs_[0]
                : static_cast<double>(targetFrameNs);
            projectedDrawLagNs = std::max<int64_t>(
                0, pacingLagNs_ + static_cast<int64_t>(drawnEstimate) - targetFrameNs);
        }

        const int64_t startLagNs = isHeadlessGuest_ ? kGuestAutoSkipStartLagNs : kAutoSkipStartLagNs;
        const int64_t stopLagNs = isHeadlessGuest_ ? kGuestAutoSkipStopLagNs : kAutoSkipStopLagNs;
        if (!automaticFrameSkipActive_) {
            if (projectedDrawLagNs > startLagNs) {
                automaticFrameSkipActive_ = true;
                automaticSkipRamp_ = kAutoSkipInitialConsecutive;
            }
        } else if (pacingLagNs_ < stopLagNs && projectedDrawLagNs < startLagNs) {
            automaticFrameSkipActive_ = false;
            automaticSkipRamp_ = kAutoSkipInitialConsecutive;
        }

        if (automaticFrameSkipActive_) {
            const int allowedSkips = std::min(maxSkips, automaticSkipRamp_);
            wantsSkip = consecutiveFrameSkips_ < allowedSkips;
            if (!wantsSkip && projectedDrawLagNs > startLagNs &&
                automaticSkipRamp_ < maxSkips) {
                ++automaticSkipRamp_;
            }
        }
    }

    const bool skip = wantsSkip && !(safeSkip && captureActive);
    if (skip) {
        ++consecutiveFrameSkips_;
        if (mode == FrameSkipMode::kManual)
            --manualFrameSkipsRemaining_;
    } else {
        consecutiveFrameSkips_ = 0;
        if (mode == FrameSkipMode::kManual &&
            !wantsSkip && maxSkips > 0) {
            manualFrameSkipsRemaining_ = maxSkips;
        }
    }
    return skip;
}

void Emulator::RunOneFrame() {
    // Serializa un frame completo frente a Reset/Savestate/FlushSave/reemplazo de nds_.
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    if (!nds_) return;
    const int64_t frameStartNs = NowNs();
    const int newRate = pendingSampleRate_.exchange(0, std::memory_order_acquire);
    int audioSampleRate = audioSampleRate_.load(std::memory_order_relaxed);
    if (newRate > 0 && newRate != audioSampleRate) {
        {
            std::lock_guard<std::mutex> lk(configMutex_);
            cfg_.audioSampleRate = newRate;
        }
        audioSampleRate = newRate;
        audioSampleRate_.store(newRate, std::memory_order_relaxed);
        nds_->SPU.SetOutputSampleRate(static_cast<double>(newRate));
    }

    int audioTargetFrames = 1280;
    int audioTrimThresholdFrames = 2816;
    ComputeAudioTargets(
        audioSampleRate,
        audioBufFrames_.load(std::memory_order_relaxed),
        nds_->SPU.GetOutputCapacity(),
        audioTargetFrames,
        audioTrimThresholdFrames);

    const bool fastForwardNow = fastForward_.load(std::memory_order_acquire);
    const int multNow = fastForwardMultiplier_.load(std::memory_order_relaxed);
    const bool isTrueFastForward = fastForwardNow && (multNow == 0 || multNow > 100);
    if (fastForwardNow != runFastForward_) {
        const bool exitingFastForward = runFastForward_ && !fastForwardNow;
        runFastForward_ = fastForwardNow;
        lastFastForwardPresentNs_ = 0;
        consecutiveFrameSkips_ = 0;
        automaticFrameSkipActive_ = false;
        automaticSkipRamp_ = kAutoSkipInitialConsecutive;
        if (exitingFastForward) {
            // Al volver a velocidad normal, descartar exceso viejo del anillo de audio
            // y hacer una rampa corta de entrada para evitar clics o desfase acumulado.
            audioSkew_ = 1.0;
            nds_->SPU.SetOutputSkew(1.0);
            if (nds_->SPU.GetOutputSize() > audioTargetFrames) {
                nds_->SPU.TrimOutput(audioTargetFrames);
            }
            hasLastAudio_.store(false, std::memory_order_release);
            lastAudioLeft_.store(0, std::memory_order_relaxed);
            lastAudioRight_.store(0, std::memory_order_relaxed);
            audioFadeInRemaining_.store(kAudioFadeInFrames, std::memory_order_release);
        }
    }

    const bool skipFrame = currentFrameSkipped_;
    if (skipFrame) skippedFramesCounter_.fetch_add(1, std::memory_order_relaxed);
    const bool nextFrameSkip = ShouldSkipFrame();
    // Los flags de salto deben estar fijados antes de aplicar ajustes en caliente:
    // SetRenderSettings/SetThreaded consulta si el frame actual se salta.
    nds_->GPU.GetRenderer().SetFrameSkipped(skipFrame);
    nds_->GPU.GetRenderer().SetNextFrameSkipped(nextFrameSkip);
    ApplyPendingRuntimeSettings();
    ApplyInput();
    const int64_t runStartNs = NowNs();
    nds_->RunFrame();
    perfRunNs_ += NowNs() - runStartNs;

    // Sincronizacion de audio sin bloquear el hilo de emulacion: se ajusta ligeramente la
    // velocidad de remuestreo del SPU segun el nivel del buffer (buffer lleno -> se producen
    // menos muestras; casi vacio -> mas). Evita que TrimOutput descarte ~16 ms de golpe o que
    // el hilo de audio repita la ultima muestra. Solo corrige derivas de reloj: si la emulacion
    // va mas lenta que el tiempo real, el buffer seguira vaciandose.
    if (audioActive_.load(std::memory_order_relaxed)) {
        const int queued = nds_->SPU.GetOutputSize();
        audioQueuedFrames_.store(queued, std::memory_order_relaxed);
        const bool isGuest = isHeadlessGuest_;
        if (!isGuest) {
            double desired = 1.0;
            if (!fastForwardNow) {
                const double error = std::clamp(
                    (queued - audioTargetFrames) / static_cast<double>(audioTargetFrames), -1.0, 1.0);
                desired = 1.0 + error * kAudioMaxSkew;
            }
            audioSkew_ += (desired - audioSkew_) * kAudioSkewSmoothing;
            nds_->SPU.SetOutputSkew(audioSkew_);
        } else if (audioSkew_ != 1.0) {
            // Los invitados LAN drenan bloques exactos de 960 muestras @ 48 kHz: mantener skew=1.0
            // evita desentonacion y saltos de TrimOutput por desfase del buffer objetivo.
            audioSkew_ = 1.0;
            nds_->SPU.SetOutputSkew(1.0);
        }

        // Red de seguridad si aun asi se llena (p. ej. avance rapido o pausa del hilo de audio).
        if (queued > audioTrimThresholdFrames) {
            nds_->SPU.TrimOutput(audioTargetFrames);
        }
    } else {
        audioQueuedFrames_.store(0, std::memory_order_relaxed);
        if (audioSkew_ != 1.0) {
            audioSkew_ = 1.0;
            nds_->SPU.SetOutputSkew(1.0);
        }
    }

    const auto finishFrame = [&]() {
        const int64_t workNsRaw = NowNs() - frameStartNs;
        const uint64_t p2pWaitNs = (!isHeadlessGuest_ && P2PMultiplayer::IsGameAttached())
            ? P2PMultiplayer::ConsumeFrameWaitNs() : 0ULL;
        const int64_t workNsInt = std::max<int64_t>(0, workNsRaw - static_cast<int64_t>(p2pWaitNs));
        const double workNs = static_cast<double>(workNsInt);
        double& estimate = autoSkipWorkEstimateNs_[skipFrame ? 1 : 0];
        estimate = estimate <= 0.0
            ? workNs
            : estimate + (workNs - estimate) * kAutoSkipWorkSmoothing;
        currentFrameSkipped_ = nextFrameSkip;
        UpdateAdaptiveGovernor(workNsInt, fastForwardNow);
        FlushDirtySaveIfDue(false);
    };

    if (skipFrame) {
        finishFrame();
        return;
    }

    // Si fastForwardFrameSkip_ esta activo, ShouldSkipFrame() ya cadencio los frames a ~60 Hz.
    // Si esta desactivado, todos los frames se renderizan pero solo se presentan a ~60 Hz.
    if (isTrueFastForward && !fastForwardFrameSkip_.load(std::memory_order_relaxed)) {
        const int64_t nowNs = NowNs();
        if (lastFastForwardPresentNs_ != 0 && (nowNs - lastFastForwardPresentNs_) < kFrameNs) {
            finishFrame();
            return;
        }
        lastFastForwardPresentNs_ = nowNs;
    }

    void* top = nullptr; void* bottom = nullptr;
    if (nds_->GPU.GetFramebuffers(&top, &bottom) && top && bottom) {
        FrameCallback frameCb;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            frameCb = frameCb_;
        }
        if (frameCb) {
            const int64_t cbStartNs = NowNs();
            frameCb(static_cast<const uint32_t*>(top), static_cast<const uint32_t*>(bottom));
            perfCallbackNs_ += NowNs() - cbStartNs;
        }
    }
    finishFrame();
}

void Emulator::PaceFrame() {
    const bool fastForward = fastForward_.load(std::memory_order_acquire);
    if (fastForward != pacingFastForward_) {
        // Al entrar o salir del avance rapido se reinicia el reloj de ritmo: evita
        // arrastrar deuda del modo anterior (acelerones al salir, esperas al entrar).
        pacingFastForward_ = fastForward;
        nextFrameNs_ = NowNs();
        pacingLagNs_ = 0;
    }

    if (fastForward) {
        const int mult = fastForwardMultiplier_.load(std::memory_order_relaxed);
        if (mult <= 0) {
            nextFrameNs_ = NowNs();
            return;
        }
        nextFrameNs_ += (kFrameNs * 100 / mult);
        const int64_t now = NowNs();
        if (nextFrameNs_ > now) {
            const steady_clock::time_point deadline =
                steady_clock::time_point(nanoseconds(nextFrameNs_));
            std::this_thread::sleep_until(deadline);
            perfSleepNs_ += NowNs() - now;
        } else if (now - nextFrameNs_ > kMaxCatchUpNs) {
            nextFrameNs_ = now;  // mismo limite que el ritmo normal: sin rafagas irregulares
        }
        return;
    }

    // Ritmo propio del hilo de emulacion a 59.8261 Hz nativos DS.
    // En MP/P2P el deadline de 16.715 ms es estricto mientras PollHost() atiende red cada <=250 us.
    const bool p2pAttached = !isHeadlessGuest_ && P2PMultiplayer::IsGameAttached();
    nextFrameNs_ += kFrameNs;
    const int64_t now = NowNs();
    if (nextFrameNs_ > now + kFrameNs * 2) {
        nextFrameNs_ = now + kFrameNs;
    }
    if (nextFrameNs_ > now) {
        const steady_clock::time_point deadline =
            steady_clock::time_point(nanoseconds(nextFrameNs_));
        const int64_t maxLead = p2pAttached ? 0LL : kMaxPhaseWakeLeadNs;
        const int64_t wakeWindowStart = nextFrameNs_ - maxLead;
        std::unique_lock<std::mutex> lk(paceMutex_);
        if (p2pAttached && P2PMultiplayer::CanPollHost()) {
            // Wait on worker RX event CV (instant wake on packet) with a 1.5 ms idle cap
            // instead of blind 250 us busy-polling (~40 wakeups/frame causing thermal throttle).
            lk.unlock();
            while (running_.load(std::memory_order_acquire) &&
                   !paused_.load(std::memory_order_acquire)) {
                const int64_t curNs = NowNs();
                if (curNs >= nextFrameNs_) break;
                const int64_t sliceNs = std::min<int64_t>(nextFrameNs_ - curNs, 1500000LL);
                P2PMultiplayer::WaitForHostEvent(static_cast<uint64_t>(sliceNs));
                P2PMultiplayer::PollHost();
            }
            paceWakePending_.store(false, std::memory_order_release);
        } else if (p2pAttached) {
            paceCv_.wait_until(lk, deadline, [this] {
                return !running_.load(std::memory_order_acquire) ||
                       paused_.load(std::memory_order_acquire);
            });
            paceWakePending_.store(false, std::memory_order_release);
        } else {
            if (now < wakeWindowStart) {
                const steady_clock::time_point earlyDeadline =
                    steady_clock::time_point(nanoseconds(wakeWindowStart));
                paceCv_.wait_until(lk, earlyDeadline, [this] {
                    return !running_.load(std::memory_order_acquire) ||
                           paused_.load(std::memory_order_acquire);
                });
            }
            if (running_.load(std::memory_order_acquire) &&
                !paused_.load(std::memory_order_acquire) &&
                !paceWakePending_.exchange(false, std::memory_order_acq_rel) &&
                NowNs() < nextFrameNs_) {
                paceCv_.wait_until(lk, deadline, [this] {
                    return !running_.load(std::memory_order_acquire) ||
                           paused_.load(std::memory_order_acquire) ||
                           paceWakePending_.load(std::memory_order_acquire);
                });
                paceWakePending_.store(false, std::memory_order_release);
            }
        }
        perfSleepNs_ += NowNs() - now;
    } else if (now - nextFrameNs_ > kMaxCatchUpNs) {
        nextFrameNs_ = now;  // nos atrasamos mas de ~2 fotogramas: resincroniza sin acelerar
    }
}

void Emulator::RecordPresentFrame(int64_t durationNs) {
    presentFrames_.fetch_add(1, std::memory_order_relaxed);
    presentWorkNs_.fetch_add(durationNs, std::memory_order_relaxed);
}

void Emulator::ThreadMain() {
#ifdef __ANDROID__
    bool isGuest = false;
    int gIdx = 0;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        isGuest = cfg_.headlessGuest;
        gIdx = cfg_.guestIndex;
    }
    ConfigureEmulationThread(isGuest, gIdx);
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "Renderer selected: Software%s",
        isGuest ? " (headless guest)" : "");
#endif
    nextFrameNs_ = NowNs();
    pacingActive_ = true;
    pacingFastForward_ = false;
    skippedFramesCounter_.store(0, std::memory_order_relaxed);
    int64_t statsLastLogNs = nextFrameNs_;
    int64_t lastThermalAffinityCheckNs = nextFrameNs_;
    int64_t perfLogElapsedNs = 0;
    uint64_t perfLogFrames = 0;
    uint64_t lastUnderrunFrames = audioUnderrunFrames_.load(std::memory_order_relaxed);
    uint32_t emuFrames = 0;
    int64_t emuWorkTotalNs = 0;
    std::array<int64_t, 120> emuFrameTimesNs{};
    size_t emuFrameTimeCount = 0;
    size_t emuFrameTimeIndex = 0;
    presentFrames_.store(0, std::memory_order_relaxed);
    presentWorkNs_.store(0, std::memory_order_relaxed);
    currentEmuFrameAvgMs_.store(0.0f, std::memory_order_relaxed);
    currentEmuFrameP50Ms_.store(0.0f, std::memory_order_relaxed);
    currentEmuFrameP95Ms_.store(0.0f, std::memory_order_relaxed);
    currentEmuFrameP99Ms_.store(0.0f, std::memory_order_relaxed);
    currentCpuBusyPercent_.store(0.0f, std::memory_order_relaxed);
    currentSkippedFrames_.store(0, std::memory_order_relaxed);
    currentSkippedPercent_.store(0.0f, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lk(pauseMutex_);
        emuThreadId_ = std::this_thread::get_id();
    }
    while (running_) {
        bool wasPaused = false;
        {
            std::unique_lock<std::mutex> lk(pauseMutex_);
            if (paused_) {
                wasPaused = true;
                inFrame_ = false;
                pauseAckCv_.notify_all();
                pauseCv_.wait(lk, [this] { return !paused_ || !running_; });
            } else if (!running_) {
                inFrame_ = false;
                pauseAckCv_.notify_all();
                break;
            } else {
                inFrame_ = true;
            }
        }
        if (wasPaused) {
            nextFrameNs_ = NowNs();
            pacingFastForward_ = false;
            runFastForward_ = false;
            lastFastForwardPresentNs_ = 0;
            pacingLagNs_ = 0;
            automaticFrameSkipActive_ = false;
            automaticSkipRamp_ = kAutoSkipInitialConsecutive;
            consecutiveFrameSkips_ = 0;
            autoSkipWorkEstimateNs_[0] = 0.0;
            autoSkipWorkEstimateNs_[1] = 0.0;
            statsLastLogNs = nextFrameNs_;
            perfLogElapsedNs = 0;
            perfLogFrames = 0;
            lastUnderrunFrames = audioUnderrunFrames_.load(std::memory_order_relaxed);
            emuFrames = 0;
            emuWorkTotalNs = 0;
            emuFrameTimeCount = 0;
            emuFrameTimeIndex = 0;
            perfRunNs_ = perfCallbackNs_ = perfSleepNs_ = 0;
            presentFrames_.store(0, std::memory_order_relaxed);
            presentWorkNs_.store(0, std::memory_order_relaxed);
            skippedFramesCounter_.store(0, std::memory_order_relaxed);
            currentEmuFrameAvgMs_.store(0.0f, std::memory_order_relaxed);
            currentEmuFrameP50Ms_.store(0.0f, std::memory_order_relaxed);
            currentEmuFrameP95Ms_.store(0.0f, std::memory_order_relaxed);
            currentEmuFrameP99Ms_.store(0.0f, std::memory_order_relaxed);
            currentCpuBusyPercent_.store(0.0f, std::memory_order_relaxed);
            currentSkippedFrames_.store(0, std::memory_order_relaxed);
            currentSkippedPercent_.store(0.0f, std::memory_order_relaxed);
            continue;
        }

        const int64_t t0 = NowNs();
        // Retraso del inicio real respecto al previsto (lo usa el salto automatico).
        pacingLagNs_ = std::max<int64_t>(0, t0 - nextFrameNs_);
        RunOneFrame();
        if (!isHeadlessGuest_ && P2PMultiplayer::IsGameAttached()) {
            const int64_t frameEndNs = NowNs();
            // Keep 2 ms headroom before the next frame boundary so P2P wait never triggers
            // overruns, audio underruns, or stutter spikes.
            const int64_t remNs = (nextFrameNs_ + kFrameNs) - frameEndNs - 2000000LL;
            const uint32_t budgetUs = remNs > 0
                ? static_cast<uint32_t>(std::min<int64_t>(remNs / 1000LL, 2500))
                : 0u;
            P2PMultiplayer::SetFastForward(fastForward_.load(std::memory_order_relaxed));
            P2PMultiplayer::OnFrame(budgetUs);
        }
        const int64_t t1 = NowNs();
        {
            std::lock_guard<std::mutex> lk(pauseMutex_);
            inFrame_ = false;
            if (paused_) pauseAckCv_.notify_all();
        }

        ++emuFrames;
        emuWorkTotalNs += (t1 - t0);
        emuFrameTimesNs[emuFrameTimeIndex] = t1 - t0;
        emuFrameTimeIndex = (emuFrameTimeIndex + 1) % emuFrameTimesNs.size();
        if (emuFrameTimeCount < emuFrameTimesNs.size()) ++emuFrameTimeCount;

        const int64_t elapsedNs = t1 - statsLastLogNs;
        if (elapsedNs >= 1000000000LL) {
            const uint32_t presFrames = presentFrames_.exchange(0, std::memory_order_relaxed);
            const int64_t presWorkTotalNs = presentWorkNs_.exchange(0, std::memory_order_relaxed);
            const uint32_t skippedFrames = skippedFramesCounter_.exchange(0, std::memory_order_relaxed);
            const double secs = static_cast<double>(elapsedNs) / 1e9;
            const double emuFps = static_cast<double>(emuFrames) / secs;
            const double emuAvgMs = emuFrames > 0
                ? (static_cast<double>(emuWorkTotalNs) / emuFrames) / 1e6
                : 0.0;
            const double presFps = static_cast<double>(presFrames) / secs;
            const double presAvgMs = presFrames > 0
                ? (static_cast<double>(presWorkTotalNs) / presFrames) / 1e6
                : 0.0;
            std::array<int64_t, 120> sortedFrameTimes = emuFrameTimesNs;
            const size_t sortedCount = emuFrameTimeCount;
            std::sort(sortedFrameTimes.begin(), sortedFrameTimes.begin() + sortedCount);
            const auto percentileMs = [&](int pct) -> double {
                return sortedCount > 0
                    ? static_cast<double>(sortedFrameTimes[(sortedCount - 1) * pct / 100]) / 1e6
                    : 0.0;
            };
            const double emuP50Ms = percentileMs(50);
            const double emuP95Ms = percentileMs(95);
            const double emuP99Ms = percentileMs(99);
            const double skipPercent = emuFrames > 0
                ? 100.0 * static_cast<double>(skippedFrames) / emuFrames
                : 0.0;
            const int64_t limitNs = kFrameNs;
            int64_t overLimitCount = 0;
            for (size_t i = 0; i < sortedCount; ++i) {
                if (sortedFrameTimes[i] > limitNs) ++overLimitCount;
            }
            const double overLimitPercent = sortedCount > 0
                ? 100.0 * static_cast<double>(overLimitCount) / sortedCount
                : 0.0;

            currentEmuFps_.store(static_cast<float>(emuFps), std::memory_order_relaxed);
            currentPresentFps_.store(static_cast<float>(presFps), std::memory_order_relaxed);
            currentEmuFrameAvgMs_.store(static_cast<float>(emuAvgMs), std::memory_order_relaxed);
            currentEmuFrameP50Ms_.store(static_cast<float>(emuP50Ms), std::memory_order_relaxed);
            currentEmuFrameP95Ms_.store(static_cast<float>(emuP95Ms), std::memory_order_relaxed);
            currentEmuFrameP99Ms_.store(static_cast<float>(emuP99Ms), std::memory_order_relaxed);
            currentSkippedFrames_.store(skippedFrames, std::memory_order_relaxed);
            currentSkippedPercent_.store(static_cast<float>(skipPercent), std::memory_order_relaxed);

            perfLogElapsedNs += elapsedNs;
            perfLogFrames += emuFrames;
#ifdef __ANDROID__
            if (!isHeadlessGuest_ && (t1 - lastThermalAffinityCheckNs) >= 2000000000LL) {
                lastThermalAffinityCheckNs = t1;
                UpdateHostThermalAffinity();
            }
#endif
            if (perfLogElapsedNs >= kPerfLogIntervalNs) {
                const double busyPct = perfLogElapsedNs > 0
                    ? 100.0 * (1.0 - static_cast<double>(perfSleepNs_) /
                                       static_cast<double>(perfLogElapsedNs))
                    : 0.0;
                currentCpuBusyPercent_.store(static_cast<float>(busyPct), std::memory_order_relaxed);
                const uint64_t underrunNow = audioUnderrunFrames_.load(std::memory_order_relaxed);
                const uint64_t underrunDelta = underrunNow >= lastUnderrunFrames
                    ? underrunNow - lastUnderrunFrames : 0;
                lastUnderrunFrames = underrunNow;
#ifdef __ANDROID__
                uint64_t rssKb = 0, hwmKb = 0;
                ReadProcessRssKb(rssKb, hwmKb);
                currentRssKb_.store(rssKb, std::memory_order_relaxed);
                if (hwmKb > 0) peakRssKb_.store(hwmKb, std::memory_order_relaxed);
                const int queuedAudio = audioQueuedFrames_.load(std::memory_order_relaxed);
                const int32_t xruns = audioXRunCount_.load(std::memory_order_relaxed);
                __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                    "Perf | Emu: %.1f fps (avg %.2f ms/frame, p50 %.2f, p95 %.2f, p99 %.2f, >%.2fms %.2f%%, skip %.1f%% = %u/s) | Present: %.1f fps (avg %.2f ms/frame)",
                    emuFps, emuAvgMs, emuP50Ms, emuP95Ms, emuP99Ms,
                    static_cast<double>(limitNs) / 1e6, overLimitPercent,
                    skipPercent, skippedFrames, presFps, presAvgMs);
                if (perfLogFrames > 0 && perfLogElapsedNs > 0) {
                    const double perFrame = 1.0 / (static_cast<double>(perfLogFrames) * 1e6);
                    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                        "PerfPhases | RunFrame %.2f ms | callback %.2f ms | sleep %.2f ms | CPU ocupada %.0f%% | audio underrun %llu frames, queued=%d, xruns=%d | RSS %.1f MiB (peak %.1f MiB)",
                        static_cast<double>(perfRunNs_) * perFrame,
                        static_cast<double>(perfCallbackNs_) * perFrame,
                        static_cast<double>(perfSleepNs_) * perFrame,
                        busyPct,
                        static_cast<unsigned long long>(underrunDelta),
                        queuedAudio,
                        xruns,
                        static_cast<double>(rssKb) / 1024.0,
                        static_cast<double>(hwmKb) / 1024.0);
                }
#else
                (void)emuAvgMs; (void)presAvgMs; (void)underrunDelta;
#endif
                perfRunNs_ = perfCallbackNs_ = perfSleepNs_ = 0;
                perfLogElapsedNs = 0;
                perfLogFrames = 0;
            }
            statsLastLogNs = t1;
            emuFrames = 0;
            emuWorkTotalNs = 0;
        }

        PaceFrame();
    }
    // Release any thread-owned renderer context (offscreen EGL) on the emulation thread.
    {
        std::lock_guard<std::mutex> stepLk(emuStepMutex_);
        if (nds_) nds_->GPU.GetRenderer().Stop();
    }
    {
        std::lock_guard<std::mutex> lk(pauseMutex_);
        inFrame_ = false;
        emuThreadId_ = {};
        pauseAckCv_.notify_all();
    }
    pacingActive_ = false;
    currentEmuFps_.store(0.0f, std::memory_order_relaxed);
    currentPresentFps_.store(0.0f, std::memory_order_relaxed);
}

int Emulator::TryReadAudioBlock(int16_t* out, int frames) {
    if (!out || frames <= 0) return 0;
    std::unique_lock<std::mutex> lk(ndsMutex_, std::try_to_lock);
    if (!lk.owns_lock() || !nds_) return 0;
    const int avail = nds_->SPU.GetOutputSize();
    if (avail < frames) {
        audioQueuedFrames_.store(avail, std::memory_order_relaxed);
        return 0;
    }
    const int got = nds_->SPU.ReadOutput(out, frames);
    audioQueuedFrames_.store(nds_->SPU.GetOutputSize(), std::memory_order_relaxed);
    return got;
}

void Emulator::ReadAudio(int16_t* out, int frames) {
    if (!out || frames <= 0) return;
    std::unique_lock<std::mutex> lk(ndsMutex_, std::try_to_lock);
    int got = 0;
    if (lk.owns_lock() && nds_) {
        got = nds_->SPU.ReadOutput(out, frames);
        audioQueuedFrames_.store(nds_->SPU.GetOutputSize(), std::memory_order_relaxed);
    }

    if (got >= frames) {
        int fadeRem = audioFadeInRemaining_.load(std::memory_order_acquire);
        if (fadeRem > 0) {
            const int apply = std::min(fadeRem, frames);
            const int start = kAudioFadeInFrames - fadeRem;
            for (int i = 0; i < apply; ++i) {
                const int gain = start + i + 1;
                out[i * 2] = static_cast<int16_t>(
                    (static_cast<int32_t>(out[i * 2]) * gain) >> 6);
                out[i * 2 + 1] = static_cast<int16_t>(
                    (static_cast<int32_t>(out[i * 2 + 1]) * gain) >> 6);
            }
            audioFadeInRemaining_.store(fadeRem - apply, std::memory_order_release);
        }
        lastAudioLeft_.store(out[(frames - 1) * 2], std::memory_order_relaxed);
        lastAudioRight_.store(out[(frames - 1) * 2 + 1], std::memory_order_relaxed);
        hasLastAudio_.store(true, std::memory_order_release);
        return;
    }

    const int missing = frames - got;
    audioUnderrunFrames_.fetch_add(static_cast<uint64_t>(missing), std::memory_order_relaxed);

    // Sin muestras suficientes: desvanecer la ultima muestra hacia silencio en vez de
    // repetirla (DC) o cortar en seco; asi no hay clic audible al recuperarse.
    const bool wasActive = hasLastAudio_.load(std::memory_order_acquire);
    int16_t left = 0, right = 0;
    if (wasActive) {
        if (got > 0) {
            left = out[(got - 1) * 2];
            right = out[(got - 1) * 2 + 1];
        } else {
            left = lastAudioLeft_.load(std::memory_order_relaxed);
            right = lastAudioRight_.load(std::memory_order_relaxed);
        }
    }
    for (int i = 0; i < missing; ++i) {
        const int factor = missing - 1 - i;  // (missing-1)/missing ... 0
        out[(got + i) * 2] = factor > 0
            ? static_cast<int16_t>((static_cast<int32_t>(left) * factor) / missing)
            : 0;
        out[(got + i) * 2 + 1] = factor > 0
            ? static_cast<int16_t>((static_cast<int32_t>(right) * factor) / missing)
            : 0;
    }
    hasLastAudio_.store(false, std::memory_order_release);
    lastAudioLeft_.store(0, std::memory_order_relaxed);
    lastAudioRight_.store(0, std::memory_order_relaxed);
    // Solo armar rampa de entrada tras silencio prolongado (dos callbacks vacios seguidos);
    // en micro-underruns sueltos la muestra ya decayo suavemente a 0 y repetir el fade-in
    // provoca tremolo/crujidos audibles cuando caen los FPS.
    if (got == 0 && !wasActive) {
        audioFadeInRemaining_.store(kAudioFadeInFrames, std::memory_order_release);
    }
}

Emulator::CoreDiagCounters Emulator::GetDiagCounters() noexcept {
    CoreDiagCounters out{};
    std::unique_lock<std::mutex> lk(ndsMutex_, std::try_to_lock);
    if (!lk.owns_lock() || !nds_) return out;
    const auto* softRend = dynamic_cast<const melonDS::SoftRenderer*>(&nds_->GPU.GetRenderer());
    if (softRend) {
        const auto ts = softRend->GetTexCacheStats();
        out.texHits = ts.hits;
        out.texMisses = ts.misses;
        out.texEvictions = ts.evictions;
        out.texInvalidations = ts.invalidations;
        out.texBytes = ts.currentBytes;
        out.texEntries = ts.currentEntries;
    }
#ifdef JIT_ENABLED
    out.jitEnabled = nds_->IsJITEnabled();
    out.jitFastMem = nds_->JIT.FastMemoryEnabled();
    const auto js = nds_->JIT.GetStats();
    out.jitCompiled = js.blocksCompiled;
    out.jitRestored = js.blocksRestored;
    out.jitInvalidations = js.invalidations;
    out.jitResets = js.cacheResets;
    out.jitCompileTimeNs = js.compileTimeNs;
#else
    out.jitEnabled = false;
    out.jitFastMem = false;
#endif
    return out;
}

void Emulator::OnNdsSaveWrite(const uint8_t* data, uint32_t len, uint32_t offset, uint32_t writeLen) {
    bool writeFullNow = false;
    {
        std::lock_guard<std::mutex> lk(saveMutex_);
        if (savePath_.empty() || !data || len == 0) return;
        if (saveFileLen_ != len) {
            writeFullNow = true;
        } else {
            if (offset < len) {
                const uint32_t clampedLen = std::min(writeLen, len - offset);
                const uint32_t end = offset + clampedLen;
                if (!saveDirty_) {
                    saveDirty_ = true;
                    saveDirtyMin_ = offset;
                    saveDirtyMax_ = end;
                    saveFirstDirtyNs_ = NowNs();
                } else {
                    saveDirtyMin_ = std::min(saveDirtyMin_, offset);
                    saveDirtyMax_ = std::max(saveDirtyMax_, end);
                }
                saveLastWriteNs_ = NowNs();
            }
            return;
        }
    }
    if (writeFullNow) {
        WriteFullSaveLocked();
    }
}

} // namespace penguinds
