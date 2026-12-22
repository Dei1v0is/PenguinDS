#include "penguinds/HardwareProfile.h"
#include "penguinds/OfflineProtocol.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

#if defined(__linux__) || defined(__ANDROID__)
#include <dirent.h>
#include <sched.h>
#include <unistd.h>
#endif

namespace penguinds {
namespace {

const char* ActiveAbiName() noexcept {
#if defined(__aarch64__)
    return "arm64-v8a";
#elif defined(__arm__)
    return "armeabi-v7a";
#elif defined(__x86_64__)
    return "x86_64";
#elif defined(__i386__)
    return "x86";
#else
    return "unknown";
#endif
}

bool Is64BitArch() noexcept {
    return sizeof(void*) == 8;
}

bool IsJitCompiledIn() noexcept {
#if defined(JIT_ENABLED) && (defined(__aarch64__) || defined(__x86_64__))
    return true;
#else
    return false;
#endif
}

#if defined(__linux__) || defined(__ANDROID__)
long long ReadSysfsLL(const char* path) noexcept {
    FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    long long v = -1;
    if (std::fscanf(f, "%lld", &v) != 1) v = -1;
    std::fclose(f);
    return v;
}

void ProbeRamMiB(std::uint64_t& totalMiB, std::uint64_t& availMiB) noexcept {
    totalMiB = 0;
    availMiB = 0;
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[256];
        unsigned long long memFreeKb = 0;
        unsigned long long buffersKb = 0;
        unsigned long long cachedKb = 0;
        bool hasMemAvail = false;
        while (std::fgets(line, sizeof(line), f)) {
            unsigned long long kb = 0;
            if (std::sscanf(line, "MemTotal: %llu kB", &kb) == 1) {
                totalMiB = kb / 1024ull;
            } else if (std::sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
                availMiB = kb / 1024ull;
                hasMemAvail = true;
            } else if (std::sscanf(line, "MemFree: %llu kB", &kb) == 1) {
                memFreeKb = kb;
            } else if (std::sscanf(line, "Buffers: %llu kB", &kb) == 1) {
                buffersKb = kb;
            } else if (std::sscanf(line, "Cached: %llu kB", &kb) == 1) {
                cachedKb = kb;
            }
        }
        std::fclose(f);
        if (!hasMemAvail && (memFreeKb || buffersKb || cachedKb)) {
            availMiB = (memFreeKb + buffersKb + cachedKb) / 1024ull;
        }
    }
    if (totalMiB == 0) {
        const long pages = ::sysconf(_SC_PHYS_PAGES);
        const long pageSize = ::sysconf(_SC_PAGE_SIZE);
        if (pages > 0 && pageSize > 0) {
            totalMiB = (static_cast<std::uint64_t>(pages) * static_cast<std::uint64_t>(pageSize)) / (1024ull * 1024ull);
        }
    }
    if (availMiB == 0 && totalMiB > 0) {
        availMiB = totalMiB / 2;
    }
}

void ProbeCpuTopology(int& totalCores, int& fastCores, int& littleCores, std::uint64_t& maxFreqKhz) noexcept {
    long conf = ::sysconf(_SC_NPROCESSORS_ONLN);
    if (conf <= 0) conf = ::sysconf(_SC_NPROCESSORS_CONF);
    if (conf <= 0) conf = 1;
    totalCores = static_cast<int>(conf);
    fastCores = 0;
    littleCores = 0;
    maxFreqKhz = 0;

    const int limit = std::min(totalCores, 64);
    long long freqs[64];
    long long caps[64];
    bool online[64]{};
    bool allHaveCap = true;
    int onlineCount = 0;

    for (int cpu = 0; cpu < limit; ++cpu) {
        char path[160];
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/online", cpu);
        const long long on = ReadSysfsLL(path);
        if (on == 0) {
            freqs[cpu] = -1;
            caps[cpu] = -1;
            continue;
        }
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", cpu);
        freqs[cpu] = ReadSysfsLL(path);
        std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/cpu_capacity", cpu);
        caps[cpu] = ReadSysfsLL(path);
        if (freqs[cpu] > 0 && static_cast<std::uint64_t>(freqs[cpu]) > maxFreqKhz) {
            maxFreqKhz = static_cast<std::uint64_t>(freqs[cpu]);
        }
        if (freqs[cpu] <= 0 && caps[cpu] <= 0) continue;
        online[cpu] = true;
        ++onlineCount;
        if (caps[cpu] <= 0) allHaveCap = false;
    }

    const long long* metric = allHaveCap ? caps : freqs;
    long long minM = -1;
    long long maxM = 0;
    bool complete = onlineCount > 0;
    for (int cpu = 0; cpu < limit; ++cpu) {
        if (!online[cpu]) continue;
        if (metric[cpu] <= 0) { complete = false; break; }
        minM = (minM < 0) ? metric[cpu] : std::min(minM, metric[cpu]);
        maxM = std::max(maxM, metric[cpu]);
    }
    if (complete && maxM > minM) {
        const long long threshold = minM + 1;
        for (int cpu = 0; cpu < limit; ++cpu) {
            if (!online[cpu]) continue;
            if (metric[cpu] >= threshold) ++fastCores;
            else ++littleCores;
        }
    }
}

float ProbeThermalTempC() noexcept {
    DIR* dir = ::opendir("/sys/class/thermal");
    if (!dir) return 0.0f;
    float maxC = 0.0f;
    while (struct dirent* ent = ::readdir(dir)) {
        if (std::strncmp(ent->d_name, "thermal_zone", 12) != 0) continue;
        char path[256];
        std::snprintf(path, sizeof(path), "/sys/class/thermal/%s/type", ent->d_name);
        char typeBuf[64]{};
        if (FILE* tf = std::fopen(path, "r")) {
            if (!std::fgets(typeBuf, sizeof(typeBuf), tf)) typeBuf[0] = '\0';
            std::fclose(tf);
        }
        // Filtrar zonas representativas de CPU/SoC/bateria si hay nombre.
        const bool isCpuOrSoc = (std::strstr(typeBuf, "cpu") != nullptr) ||
                                (std::strstr(typeBuf, "soc") != nullptr) ||
                                (std::strstr(typeBuf, "tsens") != nullptr) ||
                                (std::strstr(typeBuf, "skin") != nullptr) ||
                                (typeBuf[0] == '\0');
        if (!isCpuOrSoc) continue;

        std::snprintf(path, sizeof(path), "/sys/class/thermal/%s/temp", ent->d_name);
        const long long raw = ReadSysfsLL(path);
        if (raw <= 0) continue;
        const float c = (raw > 1000) ? (static_cast<float>(raw) / 1000.0f) : static_cast<float>(raw);
        if (c >= 15.0f && c <= 125.0f && c > maxC) {
            maxC = c;
        }
    }
    ::closedir(dir);
    return maxC;
}
#endif

} // namespace

HardwareInfo DetectHardwareProfile(int thermalStatusHint,
                                   bool gles3Available,
                                   int glesMaxTextureSize,
                                   const std::string& gpuRenderer) noexcept {
    HardwareInfo info{};
    info.abi = ActiveAbiName();
    info.is64Bit = Is64BitArch();
    info.jitAvailable = IsJitCompiledIn();
    info.gles3Available = gles3Available;
    info.glesMaxTextureSize = glesMaxTextureSize > 0 ? glesMaxTextureSize : 4096;
    info.gpuRenderer = gpuRenderer;

#if defined(__linux__) || defined(__ANDROID__)
    ProbeCpuTopology(info.totalCores, info.fastCores, info.littleCores, info.maxFreqKhz);
    ProbeRamMiB(info.totalRamMiB, info.availableRamMiB);
    info.maxTempC = ProbeThermalTempC();
#else
    info.totalCores = 4;
    info.fastCores = 2;
    info.littleCores = 2;
    info.totalRamMiB = 4096;
    info.availableRamMiB = 2048;
#endif

    if (thermalStatusHint >= 0) {
        info.thermalStatus = thermalStatusHint;
    } else if (info.maxTempC >= 82.0f) {
        info.thermalStatus = 3; // severe
    } else if (info.maxTempC >= 70.0f) {
        info.thermalStatus = 2; // moderate
    } else if (info.maxTempC >= 58.0f) {
        info.thermalStatus = 1; // light
    } else {
        info.thermalStatus = 0;
    }

    // Estimacion conservadora de invitados recomendados (1..7). NUNCA bloquea al usuario.
    int rec = 1;
    if (!info.jitAvailable || !info.is64Bit) {
        // armeabi-v7a usa interprete 32 bits y espacio de direcciones mas limitado.
        if (info.availableRamMiB >= 2048 && info.totalCores >= 8) {
            rec = 2;
        } else {
            rec = 1;
        }
    } else {
        const int effFast = (info.fastCores > 0) ? info.fastCores : std::max(1, info.totalCores / 2);
        int cpuCap = 1;
        if (info.totalCores >= 8 && effFast >= 4 && info.maxFreqKhz >= 2600000) {
            cpuCap = 7;
        } else if (info.totalCores >= 8 && effFast >= 4) {
            cpuCap = 5;
        } else if (info.totalCores >= 8 && effFast >= 2) {
            cpuCap = 3;
        } else if (info.totalCores >= 6) {
            cpuCap = 2;
        } else {
            cpuCap = 1;
        }

        // ~120-160 MiB estimados por instancia invitada adicional + margen del sistema.
        int ramCap = 1;
        if (info.availableRamMiB >= 4096) ramCap = 7;
        else if (info.availableRamMiB >= 3072) ramCap = 5;
        else if (info.availableRamMiB >= 2048) ramCap = 3;
        else if (info.availableRamMiB >= 1400) ramCap = 2;
        else ramCap = 1;

        rec = std::min(cpuCap, ramCap);
    }

    if (info.thermalStatus >= 3) {
        rec = 1;
    } else if (info.thermalStatus == 2) {
        rec = std::max(1, rec - 2);
    } else if (info.thermalStatus == 1) {
        rec = std::max(1, rec - 1);
    }

    info.recommendedMaxGuests = std::clamp(rec, 1, 7);
    if (info.recommendedMaxGuests >= 5) {
        info.recommendedProfile = kProfileFull;
        info.recommendedKeyframeMs = 2000;
        info.recommendDelegateAudio = true;
    } else if (info.recommendedMaxGuests >= 3) {
        info.recommendedProfile = kProfileSquad;
        info.recommendedKeyframeMs = 1500;
        info.recommendDelegateAudio = false;
    } else {
        info.recommendedProfile = kProfileDuo;
        info.recommendedKeyframeMs = 1000;
        info.recommendDelegateAudio = false;
    }

    info.recommendGuestAdaptiveSkip = true;
    info.netSocketBufferBytes = info.is64Bit ? (1024 * 1024) : (384 * 1024);
    info.maxVideoEncodeThreads = (info.totalCores >= 6) ? 2 : 1;
    return info;
}

std::string FormatRecommendationText(const HardwareInfo& info, bool spanish) {
    const int n = std::clamp(info.recommendedMaxGuests, 1, 7);
    const char* thermalEs = "normal";
    const char* thermalEn = "normal";
    if (info.thermalStatus == 1) { thermalEs = "leve"; thermalEn = "light"; }
    else if (info.thermalStatus == 2) { thermalEs = "moderada"; thermalEn = "moderate"; }
    else if (info.thermalStatus >= 3) { thermalEs = "alta"; thermalEn = "high"; }

    std::ostringstream oss;
    if (spanish) {
        oss << "Recomendado para tu dispositivo: hasta " << n
            << (n == 1 ? " invitado" : " invitados")
            << " (Host + " << n << ") — "
            << info.abi << ", " << info.totalCores << " nucleos";
        if (info.fastCores > 0) oss << " (" << info.fastCores << " rapidos)";
        if (info.availableRamMiB > 0) oss << ", " << info.availableRamMiB << " MiB RAM libre";
        oss << ", termico: " << thermalEs << ".";
    } else {
        oss << "Recommended for your device: up to " << n
            << (n == 1 ? " guest" : " guests")
            << " (Host + " << n << ") — "
            << info.abi << ", " << info.totalCores << " cores";
        if (info.fastCores > 0) oss << " (" << info.fastCores << " fast)";
        if (info.availableRamMiB > 0) oss << ", " << info.availableRamMiB << " MiB free RAM";
        oss << ", thermal: " << thermalEn << ".";
    }
    return oss.str();
}

} // namespace penguinds
