// SNODS - capa propia sobre el nucleo de melonDS (GPLv3).
// Modificado por SNODS (2026-12-12): firmware, BIOS opcional, RTC, filtros de audio, mic y FPS.
#include "snods/Emulator.h"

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

// --- Cabeceras de melonDS (vienen de third_party/melonDS/src) ---
#include "Args.h"
#include "ARMJIT.h"
#include "ARMJIT_Memory.h"
#include "GPU.h"
#include "GPU_Soft.h"
#ifdef __ANDROID__
#include "GPU_OpenGL.h"
#endif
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

namespace snods {

void SetLocalDataDir(const std::string& dir);   // definido en Platform.cpp

namespace {
constexpr int64_t kFrameNs = 16715000;  // 1 / 59.8261 Hz (frecuencia real de la DS)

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
        __android_log_print(ANDROID_LOG_INFO, "SNODS", "JIT disabled by user configuration (interpreter mode)");
        return;
    }
    __android_log_print(ANDROID_LOG_INFO, "SNODS",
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
        "SNODS",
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
    __android_log_print(ANDROID_LOG_ERROR, "SNODS",
        "JIT_ENABLED=0: running on slow interpreter!");
#endif
}

void ConfigureEmulationThread() {
    ::pthread_setname_np(::pthread_self(), "snods-emu");

    // Prioridad alta para el hilo de emulacion (nice negativo; intentamos -10, -8, -4).
    const int targets[] = {-10, -8, -4};
    for (int prio : targets) {
        if (::setpriority(PRIO_PROCESS, 0, prio) == 0) break;
    }
    const int actualPrio = ::getpriority(PRIO_PROCESS, 0);

    // Detectar nucleos grandes leyendo /sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq.
    long ncpus = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpus <= 0) ncpus = 8;
    if (ncpus > CPU_SETSIZE) ncpus = CPU_SETSIZE;

    long long freqs[CPU_SETSIZE];
    bool valid[CPU_SETSIZE]{};
    long long maxFreq = 0;
    long long minFreq = -1;
    std::string freqSummary;

    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        char onlinePath[128];
        std::snprintf(onlinePath, sizeof(onlinePath),
                      "/sys/devices/system/cpu/cpu%d/online", cpu);
        if (FILE* of = std::fopen(onlinePath, "r")) {
            int online = 1;
            if (std::fscanf(of, "%d", &online) == 1 && online == 0) {
                std::fclose(of);
                continue;
            }
            std::fclose(of);
        }

        char freqPath[128];
        std::snprintf(freqPath, sizeof(freqPath),
                      "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
        FILE* ff = std::fopen(freqPath, "r");
        if (!ff) continue;
        long long khz = 0;
        if (std::fscanf(ff, "%lld", &khz) == 1 && khz > 0) {
            freqs[cpu] = khz;
            valid[cpu] = true;
            if (khz > maxFreq) maxFreq = khz;
            if (minFreq < 0 || khz < minFreq) minFreq = khz;
            char entry[32];
            std::snprintf(entry, sizeof(entry), "cpu%d=%lld ", cpu, khz);
            freqSummary += entry;
        }
        std::fclose(ff);
    }

    if (maxFreq > 0 && minFreq >= 0 && maxFreq > minFreq) {
        cpu_set_t set;
        CPU_ZERO(&set);
        std::string bigMask;
        int bigCount = 0;
        const long long threshold = (maxFreq * 90) / 100;
        for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
            if (valid[cpu] && freqs[cpu] >= threshold) {
                CPU_SET(cpu, &set);
                char b[16];
                std::snprintf(b, sizeof(b), "cpu%d ", cpu);
                bigMask += b;
                ++bigCount;
            }
        }
        if (bigCount > 0) {
            const int res = ::sched_setaffinity(0, sizeof(set), &set);
            __android_log_print(ANDROID_LOG_INFO, "SNODS",
                "Emu thread: nice=%d | freqs=[%s] | bigCores=[%s] | sched_setaffinity=%s (errno=%d)",
                actualPrio, freqSummary.c_str(), bigMask.c_str(),
                res == 0 ? "OK" : "FAILED", res == 0 ? 0 : errno);
            return;
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "SNODS",
        "Emu thread: nice=%d | freqs=[%s] | big-core affinity not applied (homogeneous or unreadable)",
        actualPrio, freqSummary.empty() ? "unavailable" : freqSummary.c_str());
}
#endif
} // namespace

Emulator::Emulator(const Config& cfg)
    : cfg_(cfg),
      fastForwardMultiplier_(cfg.fastForwardMultiplier),
      micSource_(static_cast<int>(cfg.micSource)) {
    SetLocalDataDir(cfg.dataDir);
}

Emulator::~Emulator() {
    Stop();
}

void Emulator::SetFirmwareUsername(const std::string& username) {
    std::lock_guard<std::mutex> lk(configMutex_);
    cfg_.firmwareUsername = username.empty() ? "snoDS" : username;
}

void Emulator::ApplyConfig(const Config& cfg) {
    bool syncRtcNow = false;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        const bool oldRtc = cfg_.syncRtc;
        cfg_.firmwareUsername = cfg.firmwareUsername.empty() ? "snoDS" : cfg.firmwareUsername;
        cfg_.firmwareLanguage = std::clamp(cfg.firmwareLanguage, 0, 5);
        cfg_.firmwareBirthdayMonth = std::clamp(cfg.firmwareBirthdayMonth, 1, 12);
        cfg_.firmwareBirthdayDay = std::clamp(cfg.firmwareBirthdayDay, 1, 31);
        cfg_.firmwareFavoriteColor = std::clamp(cfg.firmwareFavoriteColor, 0, 15);
        cfg_.arm9BiosPath = cfg.arm9BiosPath;
        cfg_.arm7BiosPath = cfg.arm7BiosPath;
        cfg_.firmwarePath = cfg.firmwarePath;
        cfg_.useJit = cfg.useJit;
        cfg_.syncRtc = cfg.syncRtc;
        const std::string rendererId = cfg.rendererId == "opengl" ? "opengl" : "software";
        if (cfg_.rendererId != rendererId) {
            cfg_.rendererId = rendererId;
            rendererSelectionDirty_.store(true, std::memory_order_release);
        }
        cfg_.threadedRender = cfg.threadedRender;
        cfg_.renderScale = std::clamp(cfg.renderScale, 1, 4);
        cfg_.audioInterpolation = std::clamp(cfg.audioInterpolation, 0, 3);
        cfg_.audioBitDepth = std::clamp(cfg.audioBitDepth, 0, 2);
        cfg_.fastForwardMultiplier = cfg.fastForwardMultiplier;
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
        if (nick.empty()) nick = u"snoDS";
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
    __android_log_print(ANDROID_LOG_INFO, "SNODS", "InitConsole: installing software renderer");
#endif
    nds->SetRenderer(std::make_unique<melonDS::SoftRenderer>(*nds));
    melonDS::RendererSettings rs{};
    rs.ScaleFactor = std::clamp(localCfg.renderScale, 1, 4);
    rs.Threaded = localCfg.threadedRender;
    rs.HiresCoordinates = false;
    rs.BetterPolygons = false;
    nds->GetRenderer().SetRenderSettings(rs);

#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "SNODS", "InitConsole: software renderer ready");
    __android_log_print(ANDROID_LOG_INFO, "SNODS",
        "Console config: mode=NDS (DSi=0) | bios9=%s | bios7=%s | firmware=%s (user=%s, len=%zu, lang=%d, color=%d, bday=%02d/%02d) | renderer=SoftRenderer | scale=%dx | 3dThreaded=%d | audioRate=%d | audioInterp=%d",
        customArm9Loaded ? "custom" : "free",
        customArm7Loaded ? "custom" : "free",
        isGeneratedFw ? "generated" : "custom",
        localCfg.firmwareUsername.empty() ? "snoDS" : localCfg.firmwareUsername.c_str(),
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
    Stop();   // detiene el hilo de emulacion si estaba corriendo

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

void Emulator::SetSharedFrameCallback(SharedFrameCallback cb) {
    std::lock_guard<std::mutex> lk(cbMutex_);
    sharedFrameCb_ = std::move(cb);
}

void Emulator::SetPresentationFence(uint32_t texture, uintptr_t fence) {
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (!nds_) {
        if (fence) glDeleteSync(reinterpret_cast<GLsync>(fence));
        return;
    }
    auto* glRenderer = dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer());
    if (!glRenderer) {
        if (fence) glDeleteSync(reinterpret_cast<GLsync>(fence));
        return;
    }
    glRenderer->SetPresentationFence(texture, reinterpret_cast<GLsync>(fence));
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
#ifdef __ANDROID__
    std::lock_guard<std::mutex> lk(ndsMutex_);
    if (nds_) {
        if (auto* glRenderer = dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer())) {
            glRenderer->CancelPresentationFrames();
        }
    }
#endif
}

void Emulator::Resume() {
    { std::lock_guard<std::mutex> lk(pauseMutex_); paused_ = false; }
    pauseCv_.notify_all();
}

void Emulator::Stop() {
    if (!running_ && !thread_.joinable()) return;
#ifdef __ANDROID__
    {
        std::lock_guard<std::mutex> lk(ndsMutex_);
        if (nds_) {
            if (auto* glRenderer = dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer())) {
                glRenderer->CancelPresentationFrames();
            }
        }
    }
#endif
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
    const bool rendererSelectionDirty =
        rendererSelectionDirty_.exchange(false, std::memory_order_acquire);
    if ((!runtimeSettingsDirty && !rendererSelectionDirty) || !nds_) {
        return;
    }
    Config localCfg;
    {
        std::lock_guard<std::mutex> lk(configMutex_);
        localCfg = cfg_;
    }

    if (rendererSelectionDirty) {
#ifdef __ANDROID__
        std::lock_guard<std::mutex> ndsLk(ndsMutex_);
        const bool usingOpenGL =
            dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer()) != nullptr;
        if (localCfg.rendererId == "opengl" && !usingOpenGL) {
            if (graphicsContextCurrent_) {
                nds_->SetRenderer(std::make_unique<melonDS::GLRenderer>(*nds_, false));
                if (dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer())) {
                    __android_log_print(ANDROID_LOG_INFO, "SNODS", "Renderer selected: GLES OpenGL");
                } else {
                    __android_log_print(ANDROID_LOG_ERROR, "SNODS",
                        "GLES initialization failed; using software renderer");
                }
            } else {
                __android_log_print(ANDROID_LOG_WARN, "SNODS",
                    "OpenGL requested but EGL context is unavailable; using software renderer");
            }
        } else if (localCfg.rendererId == "software" && usingOpenGL) {
            nds_->SetRenderer(std::make_unique<melonDS::SoftRenderer>(*nds_));
            __android_log_print(ANDROID_LOG_INFO, "SNODS", "Renderer selected: Software");
        }
#endif
    }

    melonDS::RendererSettings rs{};
    rs.ScaleFactor = std::clamp(localCfg.renderScale, 1, 4);
    rs.Threaded = localCfg.threadedRender &&
        dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer()) == nullptr;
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
    // active-low: 1 = suelto
    nds_->SetKeyMask(~buttons_.load() & 0xFFF);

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

void Emulator::RunOneFrame() {
    if (!nds_) return;
    const int newRate = pendingSampleRate_.exchange(0, std::memory_order_acquire);
    if (newRate > 0 && newRate != cfg_.audioSampleRate) {
        cfg_.audioSampleRate = newRate;
        nds_->SPU.SetOutputSampleRate(static_cast<double>(newRate));
    }

    ApplyPendingRuntimeSettings();
    ApplyInput();
    nds_->RunFrame();

    // Evita acumulacion excesiva en el ring buffer de audio sin bloquear el hilo de emulacion.
    if (audioActive_.load(std::memory_order_relaxed) && nds_->SPU.GetOutputSize() > 1792) {
        nds_->SPU.TrimOutput();
    }

#ifdef __ANDROID__
    if (fastForward_.load(std::memory_order_relaxed)) return;

    SharedFrameCallback sharedFrameCb;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        sharedFrameCb = sharedFrameCb_;
    }
    auto* glRenderer = dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer());
    if (sharedFrameCb && glRenderer) {
        GLuint texture = 0;
        GLsync producerFence = nullptr;
        int width = 0;
        int height = 0;
        if (glRenderer->GetSharedFrame(&texture, &width, &height, &producerFence)) {
            if (sharedFrameCb(
                    texture, width, height, reinterpret_cast<uintptr_t>(producerFence))) {
                return;
            }
            glRenderer->DiscardSharedFrame(texture, producerFence);
        }
    }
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
        if (mult <= 1) {
            nextFrameNs_ = NowNs();
            return;
        }
        nextFrameNs_ += (kFrameNs / mult);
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
    } else if (now - nextFrameNs_ > 100000000) {
        nextFrameNs_ = now;  // nos atrasamos mucho: resincroniza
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
    if (graphicsContextCurrent) {
        std::lock_guard<std::mutex> ndsLk(ndsMutex_);
        if (nds_ && localCfg.rendererId == "opengl") {
            __android_log_print(ANDROID_LOG_INFO, "SNODS", "Activating GLES renderer on emulation thread");
            nds_->SetRenderer(std::make_unique<melonDS::GLRenderer>(*nds_, false));
            __android_log_print(ANDROID_LOG_INFO, "SNODS", "GLES renderer initialization returned");
            melonDS::RendererSettings rs{};
            {
                std::lock_guard<std::mutex> configLk(configMutex_);
                rs.ScaleFactor = std::clamp(cfg_.renderScale, 1, 4);
                rs.Threaded = false;
            }
            rs.HiresCoordinates = false;
            rs.BetterPolygons = false;
            nds_->GetRenderer().SetRenderSettings(rs);
            if (dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer())) {
                __android_log_print(ANDROID_LOG_INFO, "SNODS", "Renderer selected: GLES OpenGL");
            } else {
                __android_log_print(ANDROID_LOG_ERROR, "SNODS", "GLES initialization failed; using software renderer");
            }
        } else if (nds_) {
            __android_log_print(ANDROID_LOG_INFO, "SNODS", "Renderer selected: Software");
        }
    } else if (localCfg.rendererId == "opengl") {
        __android_log_print(ANDROID_LOG_WARN, "SNODS", "EGL context unavailable; using software renderer");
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

    while (running_) {
        if (paused_) {
            std::unique_lock<std::mutex> lk(pauseMutex_);
            pauseCv_.wait(lk, [this] { return !paused_ || !running_; });
            nextFrameNs_ = NowNs();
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

#ifdef __ANDROID__
            __android_log_print(ANDROID_LOG_INFO, "SNODS",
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
        {
            std::lock_guard<std::mutex> ndsLk(ndsMutex_);
            if (nds_ && dynamic_cast<melonDS::GLRenderer*>(&nds_->GetRenderer())) {
                nds_->SetRenderer(std::make_unique<melonDS::SoftRenderer>(*nds_));
            }
        }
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

} // namespace snods
