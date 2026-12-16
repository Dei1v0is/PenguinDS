// PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-15): SoftRenderer, pantalla principal arriba y SRAM opcional en estados.
#include "penguinds/Emulator.h"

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
// Salto automatico: se activa si el fotograma empieza mas tarde que esto respecto a su reloj
// y se desactiva al volver por debajo del segundo umbral (histeresis).
constexpr int64_t kAutoSkipStartLagNs = 3000000;
constexpr int64_t kAutoSkipStopLagNs = 1000000;
// Sincronizacion de audio: nivel objetivo del buffer de salida del SPU (muestras estereo) y
// variacion maxima de velocidad de remuestreo (+-0,5 % no se aprecia en el tono).
constexpr int kAudioTargetFrames = 1024;
constexpr int kAudioTrimThresholdFrames = 1792;
constexpr double kAudioMaxSkew = 0.005;
constexpr double kAudioSkewSmoothing = 0.1;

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
#ifdef JIT_ENABLED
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
    __android_log_print(ANDROID_LOG_ERROR, "PenguinDS",
        "JIT_ENABLED=0: running on slow interpreter!");
#endif
}

void ConfigureEmulationThread() {
    ::pthread_setname_np(::pthread_self(), "penguinds-emu");

    // Prioridad alta para el hilo de emulacion (nice negativo; intentamos -10, -8, -4).
    const int targets[] = {-10, -8, -4};
    for (int prio : targets) {
        if (::setpriority(PRIO_PROCESS, 0, prio) == 0) break;
    }
    const int actualPrio = ::getpriority(PRIO_PROCESS, 0);

    // Detectar nucleos rapidos. Se prefiere cpu_capacity (normalizada por el kernel, distingue
    // clusteres aunque compartan frecuencia) y se cae a cpuinfo_max_freq si no existe.
    // Se queda con todo lo que NO sea el cluster mas lento: con un umbral del 90 % de la
    // frecuencia maxima, chips 2+6 como Helio G85 (2,0/1,8 GHz) o G99 (2,2/2,0 GHz) dejaban
    // pasar los A55 y se seleccionaban los 8 nucleos.
    long ncpus = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpus <= 0) ncpus = 8;
    if (ncpus > CPU_SETSIZE) ncpus = CPU_SETSIZE;

    auto readSysfsLL = [](int cpu, const char* leaf) -> long long {
        char path[160];
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", cpu, leaf);
        FILE* f = std::fopen(path, "r");
        if (!f) return -1;
        long long v = -1;
        if (std::fscanf(f, "%lld", &v) != 1) v = -1;
        std::fclose(f);
        return v;
    };

    long long freqs[CPU_SETSIZE];
    long long caps[CPU_SETSIZE];
    bool online[CPU_SETSIZE]{};
    bool allHaveCapacity = true;
    int onlineCount = 0;
    std::string freqSummary;

    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        freqs[cpu] = -1;
        caps[cpu] = -1;
        const long long on = readSysfsLL(cpu, "online");
        if (on == 0) continue;  // si no existe el archivo (cpu0), se asume en linea

        freqs[cpu] = readSysfsLL(cpu, "cpufreq/cpuinfo_max_freq");
        caps[cpu] = readSysfsLL(cpu, "cpu_capacity");
        if (freqs[cpu] <= 0 && caps[cpu] <= 0) continue;

        online[cpu] = true;
        ++onlineCount;
        if (caps[cpu] <= 0) allHaveCapacity = false;
        char entry[48];
        std::snprintf(entry, sizeof(entry), "cpu%d=%lld/%lld ", cpu, freqs[cpu], caps[cpu]);
        freqSummary += entry;
    }

    // Metrica elegida: capacidad si todos los nucleos en linea la tienen; si no, frecuencia.
    const long long* metric = allHaveCapacity ? caps : freqs;
    long long minMetric = -1;
    long long maxMetric = 0;
    bool metricComplete = onlineCount > 0;
    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        if (!online[cpu]) continue;
        if (metric[cpu] <= 0) { metricComplete = false; break; }
        if (metric[cpu] > maxMetric) maxMetric = metric[cpu];
        if (minMetric < 0 || metric[cpu] < minMetric) minMetric = metric[cpu];
    }

    if (metricComplete && maxMetric > minMetric) {
        cpu_set_t set;
        CPU_ZERO(&set);
        std::string bigMask;
        int bigCount = 0;
        // Excluye unicamente el cluster mas lento (conserva medios + prime en 1+3+4, etc.).
        const long long threshold = minMetric + 1;
        for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
            if (online[cpu] && metric[cpu] >= threshold) {
                CPU_SET(cpu, &set);
                char b[16];
                std::snprintf(b, sizeof(b), "cpu%d ", cpu);
                bigMask += b;
                ++bigCount;
            }
        }
        if (bigCount > 0) {
            const int res = ::sched_setaffinity(0, sizeof(set), &set);
            __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                "Emu thread: nice=%d | metric=%s | cpus(freq/cap)=[%s] | fastCores=[%s] | sched_setaffinity=%s (errno=%d)",
                actualPrio, allHaveCapacity ? "cpu_capacity" : "max_freq",
                freqSummary.c_str(), bigMask.c_str(),
                res == 0 ? "OK" : "FAILED", res == 0 ? 0 : errno);
            return;
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "Emu thread: nice=%d | cpus(freq/cap)=[%s] | fast-core affinity not applied (homogeneous or unreadable)",
        actualPrio, freqSummary.empty() ? "unavailable" : freqSummary.c_str());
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
      micSource_(static_cast<int>(cfg.micSource)) {
    cfg_.fastForwardMultiplier = NormalizeFastForwardPercent(cfg.fastForwardMultiplier);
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
        cfg_.threadedRender = cfg.threadedRender;
        cfg_.disableEdgeMarking = cfg.disableEdgeMarking;
        cfg_.frameSkipMode = static_cast<FrameSkipMode>(
            std::clamp(static_cast<int>(cfg.frameSkipMode), 0, 2));
        cfg_.maxConsecutiveFrameSkips = std::clamp(cfg.maxConsecutiveFrameSkips, 0, 9);
        cfg_.safeFrameSkip = cfg.safeFrameSkip;
        cfg_.audioInterpolation = std::clamp(cfg.audioInterpolation, 0, 3);
        cfg_.audioBitDepth = std::clamp(cfg.audioBitDepth, 0, 2);
        cfg_.fastForwardMultiplier = NormalizeFastForwardPercent(cfg.fastForwardMultiplier);
        cfg_.micSource = cfg.micSource;

        fastForwardMultiplier_.store(cfg_.fastForwardMultiplier, std::memory_order_relaxed);
        micSource_.store(static_cast<int>(cfg_.micSource), std::memory_order_relaxed);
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
        for (int i = 0; i < maxSamples; ++i) {
            noiseState_ = noiseState_ * 1664525u + 1013904223u;
            const int16_t sample = static_cast<int16_t>((noiseState_ >> 16) - 32768);
            out[i] = static_cast<int16_t>(sample / 2);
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
    args.GDB = std::nullopt;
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

    melonDS::JITArgs jitArgs;
    jitArgs.MaxBlockSize = 32;
    jitArgs.LiteralOptimizations = true;
    jitArgs.BranchOptimizations = true;
    jitArgs.FastMemory = true;
    if (localCfg.useJit) {
        args.JIT = jitArgs;
    } else {
        args.JIT = std::nullopt;
    }

    auto nds = std::make_unique<melonDS::NDS>(std::move(args), this);
    if (!nds) { error = "No se pudo crear la consola"; return false; }

#ifdef __ANDROID__
    LogJitAndFastmemStatus(*nds, localCfg.useJit, jitArgs);
#endif

    // SoftRenderer (en hilo aparte cuando threadedRender=true)
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "InitConsole: installing software renderer");
#endif
    nds->SetRenderer(std::make_unique<melonDS::SoftRenderer>(*nds));
    melonDS::RendererSettings rs{};
    rs.ScaleFactor = 1;
    rs.Threaded = localCfg.threadedRender;
    rs.DisableEdgeMarking = localCfg.disableEdgeMarking;
    rs.KeepMainScreenTop = localCfg.keepMainScreenTop;
    rs.HiresCoordinates = false;
    rs.BetterPolygons = false;
    nds->GetRenderer().SetRenderSettings(rs);

#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "InitConsole: software renderer ready");
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "Console config: mode=NDS (DSi=0) | bios9=%s | bios7=%s | firmware=%s (user=%s, len=%zu, lang=%d, color=%d, bday=%02d/%02d) | renderer=SoftRenderer | scale=%dx | 3dThreaded=%d | audioRate=%d | audioInterp=%d",
        customArm9Loaded ? "custom" : "free",
        customArm7Loaded ? "custom" : "free",
        isGeneratedFw ? "generated" : "custom",
        localCfg.firmwareUsername.empty() ? "PenguinDS" : localCfg.firmwareUsername.c_str(),
        appliedNameLen,
        localCfg.firmwareLanguage,
        localCfg.firmwareFavoriteColor,
        localCfg.firmwareBirthdayDay,
        localCfg.firmwareBirthdayMonth,
        rs.ScaleFactor,
        rs.Threaded ? 1 : 0,
        localCfg.audioSampleRate,
        localCfg.audioInterpolation);
#endif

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
    }

    if (!InitConsole(error)) return false;   // consola limpia en cada ROM

    melonDS::NDSCart::NDSCartArgs cartArgs;
    cartArgs.SRAM = std::move(sram);
    cartArgs.SRAMLength = sramLen;

    auto cart = melonDS::NDSCart::ParseROM(std::move(data), size, this, std::move(cartArgs));
    if (!cart) { error = "ROM invalida o no soportada"; return false; }

    bool syncRtc = false;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        syncRtc = cfg_.syncRtc;
    }

    {
        std::lock_guard<std::mutex> lk(ndsMutex_);
        romName_ = romName;
        nds_->SetNDSCart(std::move(cart));
        nds_->Reset();
        if (syncRtc) {
            SyncRtcToSystemTime();
        }
        if (nds_->NeedsDirectBoot())
            nds_->SetupDirectBoot(romName);
    }
    return true;
}

void Emulator::SetFrameCallback(FrameCallback cb) {
    std::lock_guard<std::mutex> lk(cbMutex_);
    frameCb_ = std::move(cb);
}

void Emulator::SetGraphicsContextCallbacks(
    GraphicsContextMakeCurrent makeCurrent,
    GraphicsContextRelease release
) {
    std::lock_guard<std::mutex> lk(graphicsContextMutex_);
    graphicsContextMakeCurrent_ = std::move(makeCurrent);
    graphicsContextRelease_ = std::move(release);
}

void Emulator::Reset() {
    std::lock_guard<std::mutex> stepLk(emuStepMutex_);
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) return;
    manualFrameSkipsRemaining_ = 0;
    consecutiveFrameSkips_ = 0;
    automaticFrameSkipActive_ = false;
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
    return written == len;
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
    if (!nds_) return false;
    nds_->Start();
    return true;
}

void Emulator::Start() {
    if (running_ || !Begin()) return;
    running_ = true;
    paused_ = false;
    thread_ = std::thread([this] { ThreadMain(); });
}

void Emulator::Pause() {
    paused_ = true;
}

void Emulator::Resume() {
    { std::lock_guard<std::mutex> lk(pauseMutex_); paused_ = false; }
    pauseCv_.notify_all();
}

void Emulator::Stop() {
    if (!running_ && !thread_.joinable()) return;
    running_ = false;
    pauseCv_.notify_all();
    if (thread_.joinable()) thread_.join();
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

    melonDS::RendererSettings rs{};
    rs.ScaleFactor = 1;
    rs.Threaded = localCfg.threadedRender;
    rs.DisableEdgeMarking = localCfg.disableEdgeMarking;
    rs.KeepMainScreenTop = localCfg.keepMainScreenTop;
    rs.HiresCoordinates = false;
    rs.BetterPolygons = false;
    nds_->GetRenderer().SetRenderSettings(rs);

    nds_->SPU.SetInterpolation(ToAudioInterpolation(localCfg.audioInterpolation));
    nds_->SPU.SetDegrade10Bit(static_cast<melonDS::AudioBitDepth>(localCfg.audioBitDepth));

    if (localCfg.syncRtc) {
        SyncRtcToSystemTime();
    }
}

void Emulator::ApplyInput() {
    uint32_t pressed = buttons_.load(std::memory_order_relaxed);
    nds_->SetKeyMask(~pressed & 0xFFF);

    bool touching = touching_;
    if (touching) {
        int x = touchX_, y = touchY_;
        x = x < 0 ? 0 : (x > kScreenW - 1 ? kScreenW - 1 : x);
        y = y < 0 ? 0 : (y > kScreenH - 1 ? kScreenH - 1 : y);
        nds_->TouchScreen((uint16_t)x, (uint16_t)y);
    } else if (wasTouching_) {
        nds_->ReleaseScreen();
    }
    wasTouching_ = touching;
}

bool Emulator::ShouldSkipFrame(const Config& cfg) {
    const auto mode = static_cast<FrameSkipMode>(
        std::clamp(static_cast<int>(cfg.frameSkipMode), 0, 2));
    const int maxSkips = std::clamp(cfg.maxConsecutiveFrameSkips, 0, 9);
    if (mode != lastFrameSkipMode_ ||
        maxSkips != lastMaxConsecutiveFrameSkips_) {
        lastFrameSkipMode_ = mode;
        lastMaxConsecutiveFrameSkips_ = maxSkips;
        manualFrameSkipsRemaining_ = 0;
        consecutiveFrameSkips_ = 0;
        automaticFrameSkipActive_ = false;
    }

    if (mode == FrameSkipMode::kNone || maxSkips == 0) {
        manualFrameSkipsRemaining_ = 0;
        consecutiveFrameSkips_ = 0;
        automaticFrameSkipActive_ = false;
        return false;
    }

    bool wantsSkip = false;
    if (mode == FrameSkipMode::kManual) {
        wantsSkip = manualFrameSkipsRemaining_ > 0;
    } else {
        // Se decide en cada fotograma segun cuanto se ha atrasado el hilo respecto a su reloj
        // (pacingLagNs_), no con los FPS medidos en el ultimo segundo, que reaccionaban tarde
        // y oscilaban. Con histeresis para no alternar saltos y dibujos.
        if (pacingLagNs_ > kAutoSkipStartLagNs) {
            automaticFrameSkipActive_ = true;
        } else if (pacingLagNs_ < kAutoSkipStopLagNs) {
            automaticFrameSkipActive_ = false;
        }
        wantsSkip = automaticFrameSkipActive_ &&
            consecutiveFrameSkips_ < maxSkips;
    }

    const bool captureActive = nds_ &&
        (nds_->GPU.CaptureEnable || (nds_->GPU.CaptureCnt & (1u << 31)));
    const bool skip = wantsSkip && !(cfg.safeFrameSkip && captureActive);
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
    if (!nds_) return;
    const int newRate = pendingSampleRate_.exchange(0, std::memory_order_acquire);
    if (newRate > 0 && newRate != cfg_.audioSampleRate) {
        cfg_.audioSampleRate = newRate;
        nds_->SPU.SetOutputSampleRate(static_cast<double>(newRate));
    }

    ApplyPendingRuntimeSettings();
    Config frameCfg;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        frameCfg = cfg_;
    }
    const bool skipFrame = ShouldSkipFrame(frameCfg);
    nds_->GPU.GetRenderer().SetFrameSkipped(skipFrame);
    ApplyInput();
    nds_->RunFrame();

    // Sincronizacion de audio sin bloquear el hilo de emulacion: se ajusta ligeramente la
    // velocidad de remuestreo del SPU segun el nivel del buffer (buffer lleno -> se producen
    // menos muestras; casi vacio -> mas). Evita que TrimOutput descarte ~16 ms de golpe o que
    // el hilo de audio repita la ultima muestra. Solo corrige derivas de reloj: si la emulacion
    // va mas lenta que el tiempo real, el buffer seguira vaciandose.
    if (audioActive_.load(std::memory_order_relaxed)) {
        const int queued = nds_->SPU.GetOutputSize();
        double desired = 1.0;
        if (!fastForward_.load(std::memory_order_relaxed)) {
            const double error = std::clamp(
                (queued - kAudioTargetFrames) / static_cast<double>(kAudioTargetFrames), -1.0, 1.0);
            desired = 1.0 + error * kAudioMaxSkew;
        }
        audioSkew_ += (desired - audioSkew_) * kAudioSkewSmoothing;
        nds_->SPU.SetOutputSkew(audioSkew_);

        // Red de seguridad si aun asi se llena (p. ej. avance rapido o pausa del hilo de audio).
        if (queued > kAudioTrimThresholdFrames) {
            nds_->SPU.TrimOutput();
        }
    } else if (audioSkew_ != 1.0) {
        audioSkew_ = 1.0;
        nds_->SPU.SetOutputSkew(1.0);
    }

    if (skipFrame) return;

#ifdef __ANDROID__
    if (fastForward_.load(std::memory_order_relaxed)) return;

#endif

    void* top = nullptr; void* bottom = nullptr;
    if (nds_->GPU.GetFramebuffers(&top, &bottom) && top && bottom) {
        FrameCallback frameCb;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            frameCb = frameCb_;
        }
        if (frameCb) frameCb(static_cast<const uint32_t*>(top), static_cast<const uint32_t*>(bottom));
    }
}

void Emulator::PaceFrame() {
    if (fastForward_) {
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
        } else if (now - nextFrameNs_ > 100000000) {
            nextFrameNs_ = now;
        }
        return;
    }

    // Ritmo propio del hilo de emulacion a 59.8261 Hz: nunca espera ni se bloquea por el audio.
    nextFrameNs_ += kFrameNs;
    const int64_t now = NowNs();
    if (nextFrameNs_ > now) {
        const steady_clock::time_point deadline =
            steady_clock::time_point(nanoseconds(nextFrameNs_));
        std::this_thread::sleep_until(deadline);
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
    ConfigureEmulationThread();
    GraphicsContextMakeCurrent makeCurrent;
    GraphicsContextRelease release;
    {
        std::lock_guard<std::mutex> lk(graphicsContextMutex_);
        makeCurrent = graphicsContextMakeCurrent_;
        release = graphicsContextRelease_;
    }

    Config localCfg;
    {
        std::lock_guard<std::mutex> configLk(configMutex_);
        localCfg = cfg_;
    }

    bool graphicsContextCurrent = makeCurrent && makeCurrent();
    graphicsContextCurrent_ = graphicsContextCurrent;
    if (graphicsContextCurrent && nds_) {
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS", "Renderer selected: Software");
    }
#endif
    nextFrameNs_ = NowNs();
    int64_t statsLastLogNs = nextFrameNs_;
    uint32_t emuFrames = 0;
    int64_t emuWorkTotalNs = 0;
    std::array<int64_t, 120> emuFrameTimesNs{};
    size_t emuFrameTimeCount = 0;
    size_t emuFrameTimeIndex = 0;
    presentFrames_.store(0, std::memory_order_relaxed);
    presentWorkNs_.store(0, std::memory_order_relaxed);
    currentEmuFrameAvgMs_.store(0.0f, std::memory_order_relaxed);
    currentEmuFrameP95Ms_.store(0.0f, std::memory_order_relaxed);

    while (running_) {
        if (paused_) {
            std::unique_lock<std::mutex> lk(pauseMutex_);
            pauseCv_.wait(lk, [this] { return !paused_ || !running_; });
            nextFrameNs_ = NowNs();
            pacingLagNs_ = 0;
            statsLastLogNs = nextFrameNs_;
            emuFrames = 0;
            emuWorkTotalNs = 0;
            emuFrameTimeCount = 0;
            emuFrameTimeIndex = 0;
            presentFrames_.store(0, std::memory_order_relaxed);
            presentWorkNs_.store(0, std::memory_order_relaxed);
            continue;
        }

        const int64_t t0 = NowNs();
        // Retraso del inicio real respecto al previsto (lo usa el salto automatico).
        pacingLagNs_ = std::max<int64_t>(0, t0 - nextFrameNs_);
        {
            std::lock_guard<std::mutex> stepLk(emuStepMutex_);
            RunOneFrame();
        }
        const int64_t t1 = NowNs();

        ++emuFrames;
        emuWorkTotalNs += (t1 - t0);
        emuFrameTimesNs[emuFrameTimeIndex] = t1 - t0;
        emuFrameTimeIndex = (emuFrameTimeIndex + 1) % emuFrameTimesNs.size();
        if (emuFrameTimeCount < emuFrameTimesNs.size()) ++emuFrameTimeCount;

        const int64_t elapsedNs = t1 - statsLastLogNs;
        if (elapsedNs >= 1000000000LL) {
            const uint32_t presFrames = presentFrames_.exchange(0, std::memory_order_relaxed);
            const int64_t presWorkTotalNs = presentWorkNs_.exchange(0, std::memory_order_relaxed);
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
            const double emuP95Ms = sortedCount > 0
                ? static_cast<double>(sortedFrameTimes[(sortedCount - 1) * 95 / 100]) / 1e6
                : 0.0;
            const double emuP99Ms = sortedCount > 0
                ? static_cast<double>(sortedFrameTimes[(sortedCount - 1) * 99 / 100]) / 1e6
                : 0.0;
            int64_t overLimitCount = 0;
            for (size_t i = 0; i < sortedCount; ++i) {
                if (sortedFrameTimes[i] > 16715000LL) ++overLimitCount;
            }
            const double overLimitPercent = sortedCount > 0
                ? 100.0 * static_cast<double>(overLimitCount) / sortedCount
                : 0.0;

            currentEmuFps_.store(static_cast<float>(emuFps), std::memory_order_relaxed);
            currentPresentFps_.store(static_cast<float>(presFps), std::memory_order_relaxed);
            currentEmuFrameAvgMs_.store(static_cast<float>(emuAvgMs), std::memory_order_relaxed);
            currentEmuFrameP95Ms_.store(static_cast<float>(emuP95Ms), std::memory_order_relaxed);

#ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                "Perf | Emu: %.1f fps (avg %.2f ms/frame, p95 %.2f, p99 %.2f, >16.715ms %.2f%%) | Present: %.1f fps (avg %.2f ms/frame)",
                emuFps, emuAvgMs, emuP95Ms, emuP99Ms, overLimitPercent, presFps, presAvgMs);
#else
            (void)emuAvgMs; (void)presAvgMs;
#endif
            statsLastLogNs = t1;
            emuFrames = 0;
            emuWorkTotalNs = 0;
        }

        PaceFrame();
    }
    currentEmuFps_.store(0.0f, std::memory_order_relaxed);
    currentPresentFps_.store(0.0f, std::memory_order_relaxed);
#ifdef __ANDROID__
    if (graphicsContextCurrent) {
        if (release) release();
    }
    graphicsContextCurrent_ = false;
#endif
}

void Emulator::ReadAudio(int16_t* out, int frames) {
    if (!out || frames <= 0) return;
    std::unique_lock<std::mutex> lk(ndsMutex_, std::try_to_lock);
    int got = 0;
    if (lk.owns_lock() && nds_) {
        got = nds_->SPU.ReadOutput(out, frames);
    }

    if (got > 0) {
        lastAudioLeft_.store(out[(got - 1) * 2], std::memory_order_relaxed);
        lastAudioRight_.store(out[(got - 1) * 2 + 1], std::memory_order_relaxed);
        hasLastAudio_.store(true, std::memory_order_release);
    }

    int16_t left = hasLastAudio_.load(std::memory_order_acquire)
        ? lastAudioLeft_.load(std::memory_order_relaxed) : 0;
    int16_t right = hasLastAudio_.load(std::memory_order_acquire)
        ? lastAudioRight_.load(std::memory_order_relaxed) : 0;
    if (got < 1) {
        for (int i = 0; i < frames; ++i) {
            out[i * 2] = left;
            out[i * 2 + 1] = right;
        }
        return;
    }
    for (int i = got; i < frames; ++i) {
        out[i * 2] = left;
        out[i * 2 + 1] = right;
    }
}

void Emulator::OnNdsSaveWrite(const uint8_t* data, uint32_t len, uint32_t offset, uint32_t writeLen) {
    std::lock_guard<std::mutex> lk(saveMutex_);
    if (savePath_.empty() || !data || len == 0) return;

    FILE* f = nullptr;
    if (saveFileLen_ != len) {
        // Archivo nuevo o de otro tamano: escribimos el buffer completo
        f = std::fopen(savePath_.c_str(), "wb");
        if (!f) return;
        std::fwrite(data, 1, len, f);
        saveFileLen_ = len;
    } else {
        f = std::fopen(savePath_.c_str(), "r+b");
        if (!f) f = std::fopen(savePath_.c_str(), "wb");
        if (!f) return;
        if (offset + writeLen > len) writeLen = len - offset;
        std::fseek(f, (long)offset, SEEK_SET);
        std::fwrite(data + offset, 1, writeLen, f);
    }
    std::fflush(f);
    std::fclose(f);
}

} // namespace penguinds
