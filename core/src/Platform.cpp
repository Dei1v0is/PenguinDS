// Implementacion de melonDS::Platform para Android/Linux.
// melonDS declara estas funciones en src/Platform.h y cada "frontend" debe implementarlas.
// Modificado por PenguinDS (2026-12-12): prioridad y nombre de hilo en Android.
// Modificado por PenguinDS (2026-12-17): semaforo atomico y afinidad de cluster rapido.
// Aqui usamos solo C++ estandar + POSIX, asi el mismo archivo compila en PC y en Android.

#include "Platform.h"
#include "penguinds/Emulator.h"
#include "penguinds/NiFiHub.h"
#include "FastCoreAffinity.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#include <cerrno>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#endif

namespace penguinds {
static std::string g_dataDir = ".";
void SetLocalDataDir(const std::string& dir) { g_dataDir = dir.empty() ? "." : dir; }

#ifdef __ANDROID__
namespace {
std::mutex g_affinityCacheMutex;
bool g_affinityCacheInit = false;
bool g_hasBigLittle = false;
cpu_set_t g_fastCoreMask{};
cpu_set_t g_allOnlineCoreMask{};
int g_fastCoreIds[CPU_SETSIZE]{};
int g_fastCoreCount = 0;
long long g_maxFastCmax = 0;
std::atomic<bool> g_hostAffinityThrottled{false};
std::atomic<uint32_t> g_hostAffinityEpoch{0};
thread_local bool t_isHost3dThread = false;
thread_local uint32_t t_appliedAffinityEpoch = 0;
thread_local uint32_t t_waitTick = 0;

long long ReadCpuSysfsLL(int cpu, const char* leaf) {
    char path[160];
    std::snprintf(path, sizeof(path), "/sys/devices/system/cpu/cpu%d/%s", cpu, leaf);
    FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    long long v = -1;
    if (std::fscanf(f, "%lld", &v) != 1) v = -1;
    std::fclose(f);
    return v;
}

void ApplyHostMaskForCurrentState(const cpu_set_t& fastMask, const cpu_set_t& allMask, bool throttled) noexcept {
    const cpu_set_t& target = throttled ? allMask : fastMask;
    ::sched_setaffinity(0, sizeof(target), &target);
}
} // namespace

FastCoreAffinityResult ApplyFastCoreAffinityToCurrentThread() {
    FastCoreAffinityResult result;

    long ncpus = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpus <= 0) ncpus = 8;
    if (ncpus > CPU_SETSIZE) ncpus = CPU_SETSIZE;

    long long freqs[CPU_SETSIZE];
    long long caps[CPU_SETSIZE];
    bool online[CPU_SETSIZE]{};
    bool allHaveCapacity = true;
    int onlineCount = 0;
    cpu_set_t allSet;
    CPU_ZERO(&allSet);

    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        freqs[cpu] = -1;
        caps[cpu] = -1;
        const long long on = ReadCpuSysfsLL(cpu, "online");
        if (on == 0) continue;  // si no existe el archivo (cpu0), se asume en linea
        CPU_SET(cpu, &allSet);

        freqs[cpu] = ReadCpuSysfsLL(cpu, "cpufreq/cpuinfo_max_freq");
        caps[cpu] = ReadCpuSysfsLL(cpu, "cpu_capacity");
        if (freqs[cpu] <= 0 && caps[cpu] <= 0) continue;

        online[cpu] = true;
        ++onlineCount;
        if (caps[cpu] <= 0) allHaveCapacity = false;
        char entry[48];
        std::snprintf(entry, sizeof(entry), "cpu%d=%lld/%lld ", cpu, freqs[cpu], caps[cpu]);
        result.cpuSummary += entry;
    }

    result.useCapacity = allHaveCapacity;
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

    if (!metricComplete || maxMetric <= minMetric) {
        return result;
    }

    cpu_set_t set;
    CPU_ZERO(&set);
    int fastIds[CPU_SETSIZE]{};
    int fastCount = 0;
    long long maxFastCmax = 0;
    // Excluye unicamente el cluster mas lento (conserva medios + prime en 1+3+4, etc.).
    const long long threshold = minMetric + 1;
    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        if (online[cpu] && metric[cpu] >= threshold) {
            CPU_SET(cpu, &set);
            if (fastCount < CPU_SETSIZE) fastIds[fastCount++] = cpu;
            if (freqs[cpu] > maxFastCmax) maxFastCmax = freqs[cpu];
            char b[16];
            std::snprintf(b, sizeof(b), "cpu%d ", cpu);
            result.selectedSummary += b;
            ++result.selectedCount;
        }
    }

    if (result.selectedCount > 0) {
        {
            std::lock_guard<std::mutex> lk(g_affinityCacheMutex);
            g_fastCoreMask = set;
            g_allOnlineCoreMask = allSet;
            std::memcpy(g_fastCoreIds, fastIds, sizeof(fastIds));
            g_fastCoreCount = fastCount;
            g_maxFastCmax = maxFastCmax;
            g_hasBigLittle = true;
            g_affinityCacheInit = true;
        }
        result.detected = true;
        const bool throttled = g_hostAffinityThrottled.load(std::memory_order_acquire);
        const cpu_set_t& target = throttled ? allSet : set;
        result.schedResult = ::sched_setaffinity(0, sizeof(target), &target);
        result.schedErrno = result.schedResult == 0 ? 0 : errno;
        result.applied = (result.schedResult == 0);
    }
    return result;
}

void UpdateHostThermalAffinity() noexcept {
    int fastIds[CPU_SETSIZE]{};
    int fastCount = 0;
    long long maxFastCmax = 0;
    cpu_set_t fastMask{};
    cpu_set_t allMask{};
    {
        std::lock_guard<std::mutex> lk(g_affinityCacheMutex);
        if (!g_affinityCacheInit || !g_hasBigLittle || g_fastCoreCount <= 0 || g_maxFastCmax <= 0) {
            return;
        }
        fastCount = g_fastCoreCount;
        maxFastCmax = g_maxFastCmax;
        std::memcpy(fastIds, g_fastCoreIds, sizeof(fastIds));
        fastMask = g_fastCoreMask;
        allMask = g_allOnlineCoreMask;
    }

    long long maxFastSmax = 0;
    for (int i = 0; i < fastCount; ++i) {
        const long long smax = ReadCpuSysfsLL(fastIds[i], "cpufreq/scaling_max_freq");
        if (smax > maxFastSmax) maxFastSmax = smax;
    }
    if (maxFastSmax <= 0) return;

    const bool curThrottled = g_hostAffinityThrottled.load(std::memory_order_acquire);
    // Un A75 a 1.3 GHz (65%) equivale aprox. a un A55 a 1.8 GHz: ampliar con histeresis 65%/78%.
    const long long dropThreshold = (maxFastCmax * 65) / 100;
    const long long restoreThreshold = (maxFastCmax * 78) / 100;
    if (!curThrottled && maxFastSmax <= dropThreshold) {
        g_hostAffinityThrottled.store(true, std::memory_order_release);
        g_hostAffinityEpoch.fetch_add(1, std::memory_order_release);
        ApplyHostMaskForCurrentState(fastMask, allMask, true);
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
            "Host affinity widened to all cores (thermal throttle: fastSmax=%lld/%lld)",
            maxFastSmax, maxFastCmax);
    } else if (curThrottled && maxFastSmax >= restoreThreshold) {
        g_hostAffinityThrottled.store(false, std::memory_order_release);
        g_hostAffinityEpoch.fetch_add(1, std::memory_order_release);
        ApplyHostMaskForCurrentState(fastMask, allMask, false);
        __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
            "Host affinity restored to fastCores (fastSmax=%lld/%lld)",
            maxFastSmax, maxFastCmax);
    } else {
        // Mantener al hilo Host emu alineado tras reinicios si el estado global no cambio.
        ApplyHostMaskForCurrentState(fastMask, allMask, curThrottled);
    }
}

static std::atomic<int> g_cachedFastCoreCount{-1};

int GetFastCoreCount() {
    const int cached = g_cachedFastCoreCount.load(std::memory_order_acquire);
    if (cached >= 0) return cached;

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

    for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
        freqs[cpu] = -1;
        caps[cpu] = -1;
        if (readSysfsLL(cpu, "online") == 0) continue;
        freqs[cpu] = readSysfsLL(cpu, "cpufreq/cpuinfo_max_freq");
        caps[cpu] = readSysfsLL(cpu, "cpu_capacity");
        if (freqs[cpu] <= 0 && caps[cpu] <= 0) continue;
        online[cpu] = true;
        ++onlineCount;
        if (caps[cpu] <= 0) allHaveCapacity = false;
    }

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

    int fastCount = 0;
    if (metricComplete && maxMetric > minMetric) {
        const long long threshold = minMetric + 1;
        for (int cpu = 0; cpu < (int)ncpus; ++cpu) {
            if (online[cpu] && metric[cpu] >= threshold) ++fastCount;
        }
    }
    g_cachedFastCoreCount.store(fastCount, std::memory_order_release);
    return fastCount;
}

bool ApplyBalancedAffinityForGuest(int /*guestIndex*/) noexcept {
    long ncpus = ::sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpus <= 1) return false;
    if (ncpus > CPU_SETSIZE) ncpus = CPU_SETSIZE;

    // Permitir que el planificador EAS del kernel use todos los nucleos en linea (incluidos
    // los nucleos grandes). En SoCs big.LITTLE (p. ej. mt6768: cpu0..5 A55 + cpu6..7 A75),
    // fijar invitados solo a cpu1..4 los deja atados a los nucleos lentos (~30 fps).
    // La prioridad del Host se protege mediante nice (-10 frente a 0).
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < static_cast<int>(ncpus); ++c) CPU_SET(c, &set);
    return ::sched_setaffinity(0, sizeof(set), &set) == 0;
}

static thread_local bool t_creatingGuestThread = false;

ScopedGuestThreadHint::ScopedGuestThreadHint(bool isGuest) noexcept
    : prev_(t_creatingGuestThread) {
    t_creatingGuestThread = isGuest;
}

ScopedGuestThreadHint::~ScopedGuestThreadHint() noexcept {
    t_creatingGuestThread = prev_;
}

int SetCurrentThreadPrioritySafe(int primaryNice, int fallbackNice1, int fallbackNice2) noexcept {
    const int targets[] = {primaryNice, fallbackNice1, fallbackNice2};
    for (int prio : targets) {
        if (::setpriority(PRIO_PROCESS, 0, prio) == 0) {
            return prio;
        }
    }
    return ::getpriority(PRIO_PROCESS, 0);
}
#else
int GetFastCoreCount() {
    return 0;
}
#endif
}

namespace melonDS::Platform {

using namespace std::chrono;

// ---------------------------------------------------------------- Parada ---
void SignalStop(StopReason reason, void* /*userdata*/) {
    Log(LogLevel::Info, "SignalStop: %d\n", (int)reason);
}

// -------------------------------------------------------------- Archivos ---
std::string GetLocalFilePath(const std::string& filename) {
    if (!filename.empty() && filename[0] == '/') return filename;
    return penguinds::g_dataDir + "/" + filename;
}

static std::string ModeString(FileMode mode, bool exists) {
    char access;
    if (mode & FileMode::Append)                            access = 'a';
    else if (!(mode & FileMode::Write))                     access = 'r';
    else if (mode & FileMode::NoCreate)                     access = 'r';
    else if ((mode & FileMode::Preserve) && exists)         access = 'r';
    else                                                    access = 'w';

    std::string s(1, access);
    if ((mode & FileMode::ReadWrite) == FileMode::ReadWrite) s += '+';
    if (!(mode & FileMode::Text)) s += 'b';
    return s;
}

bool FileExists(const std::string& name) {
    struct stat st;
    return ::stat(name.c_str(), &st) == 0;
}

bool LocalFileExists(const std::string& name) { return FileExists(GetLocalFilePath(name)); }

FileHandle* OpenFile(const std::string& path, FileMode mode) {
    if ((mode & (FileMode::ReadWrite | FileMode::Append)) == FileMode::None) return nullptr;
    std::string m = ModeString(mode, FileExists(path));
    FILE* f = std::fopen(path.c_str(), m.c_str());
    return reinterpret_cast<FileHandle*>(f);
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode) {
    return OpenFile(GetLocalFilePath(path), mode);
}

bool CheckFileWritable(const std::string& filepath) {
    if (FileExists(filepath)) return ::access(filepath.c_str(), W_OK) == 0;
    // No existe: probamos a crearlo y lo borramos para no dejar archivos vacios
    FILE* f = std::fopen(filepath.c_str(), "wb");
    if (!f) return false;
    std::fclose(f);
    std::remove(filepath.c_str());
    return true;
}

bool CheckLocalFileWritable(const std::string& filepath) {
    return CheckFileWritable(GetLocalFilePath(filepath));
}

bool CloseFile(FileHandle* file) { return std::fclose(reinterpret_cast<FILE*>(file)) == 0; }
bool IsEndOfFile(FileHandle* file) { return std::feof(reinterpret_cast<FILE*>(file)) != 0; }
bool FileReadLine(char* str, int count, FileHandle* file) {
    return std::fgets(str, count, reinterpret_cast<FILE*>(file)) != nullptr;
}
u64 FilePosition(FileHandle* file) { return (u64)std::ftell(reinterpret_cast<FILE*>(file)); }

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin) {
    int w = SEEK_SET;
    switch (origin) {
        case FileSeekOrigin::Start:   w = SEEK_SET; break;
        case FileSeekOrigin::Current: w = SEEK_CUR; break;
        case FileSeekOrigin::End:     w = SEEK_END; break;
    }
    return std::fseek(reinterpret_cast<FILE*>(file), (long)offset, w) == 0;
}

void FileRewind(FileHandle* file) { std::rewind(reinterpret_cast<FILE*>(file)); }
u64 FileRead(void* data, u64 size, u64 count, FileHandle* file) {
    return std::fread(data, (size_t)size, (size_t)count, reinterpret_cast<FILE*>(file));
}
bool FileFlush(FileHandle* file) { return std::fflush(reinterpret_cast<FILE*>(file)) == 0; }
u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file) {
    return std::fwrite(data, (size_t)size, (size_t)count, reinterpret_cast<FILE*>(file));
}
u64 FileWriteFormatted(FileHandle* file, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int r = std::vfprintf(reinterpret_cast<FILE*>(file), fmt, args);
    va_end(args);
    return r < 0 ? 0 : (u64)r;
}
u64 FileLength(FileHandle* file) {
    FILE* f = reinterpret_cast<FILE*>(file);
    long pos = std::ftell(f);
    if (pos < 0) return 0;
    if (std::fseek(f, 0, SEEK_END) != 0) return 0;
    long len = std::ftell(f);
    std::fseek(f, pos, SEEK_SET);
    return len < 0 ? 0 : (u64)len;
}

// ------------------------------------------------------------------- Log ---
void Log(LogLevel level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
#ifdef __ANDROID__
    int prio = ANDROID_LOG_INFO;
    switch (level) {
        case LogLevel::Debug: prio = ANDROID_LOG_DEBUG; break;
        case LogLevel::Info:  prio = ANDROID_LOG_INFO;  break;
        case LogLevel::Warn:  prio = ANDROID_LOG_WARN;  break;
        case LogLevel::Error: prio = ANDROID_LOG_ERROR; break;
    }
    __android_log_vprint(prio, "PenguinDS", fmt, args);
#else
    if (level != LogLevel::Debug) std::vfprintf(stderr, fmt, args);
#endif
    va_end(args);
}

// ----------------------------------------------------------------- Hilos ---
struct Thread { std::thread t; };

Thread* Thread_Create(std::function<void()> func) {
#ifdef __ANDROID__
    const bool isGuest3d = penguinds::t_creatingGuestThread;
#endif
    auto* th = new Thread();
    th->t = std::thread([fn = std::move(func)
#ifdef __ANDROID__
        , isGuest3d
#endif
    ]() mutable {
#ifdef __ANDROID__
        ::pthread_setname_np(::pthread_self(), isGuest3d ? "penguinds-g3d" : "penguinds-3d");
        // Host 3D usa nice=-8 (por debajo de penguinds-emu -10 y por encima de invitados -4/-2)
        // para que un invitado nunca expulse al render 3D del Host en los nucleos grandes.
        const int actualNice = isGuest3d
            ? penguinds::SetCurrentThreadPrioritySafe(-2, -1, 0)
            : penguinds::SetCurrentThreadPrioritySafe(-8, -6, -4);
        if (isGuest3d) {
            const bool ok = penguinds::ApplyBalancedAffinityForGuest(1);
            __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                "Guest 3D thread: nice=%d | balanced_affinity=%s",
                actualNice, ok ? "OK" : "FALLBACK");
        } else {
            const penguinds::FastCoreAffinityResult affinity =
                penguinds::ApplyFastCoreAffinityToCurrentThread();
            penguinds::t_isHost3dThread = true;
            penguinds::t_appliedAffinityEpoch = penguinds::g_hostAffinityEpoch.load(std::memory_order_acquire);
            if (affinity.detected) {
                __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                    "3D render thread: nice=%d | metric=%s | fastCores=[%s] | sched_setaffinity=%s (errno=%d)",
                    actualNice, affinity.useCapacity ? "cpu_capacity" : "max_freq",
                    affinity.selectedSummary.c_str(),
                    affinity.applied ? "OK" : "FAILED", affinity.schedErrno);
            } else {
                __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
                    "3D render thread: nice=%d | fast-core affinity not applied (homogeneous or unreadable)",
                    actualNice);
            }
        }
#endif
        fn();
    });
    return th;
}
void Thread_Free(Thread* thread) {
    if (thread->t.joinable()) thread->t.join();
    delete thread;
}
void Thread_Wait(Thread* thread) {
    if (thread->t.joinable()) thread->t.join();
}

// Semaforo contador con ruta rapida atomica. El render 3D hilado hace ~192 post/wait
// por frame (uno por scanline): el caso habitual (contador > 0) se resuelve con un CAS
// sin tomar mutex ni despertar al futex. Solo se entra en mutex+CV cuando hay que dormir.
struct Semaphore {
    std::atomic<int> count{0};
    std::atomic<int> waiters{0}; // hilos esperando en cv (bajo m, lectura atomica en Post)
    std::mutex m;
    std::condition_variable cv;
};

Semaphore* Semaphore_Create() { return new Semaphore(); }
void Semaphore_Free(Semaphore* s) { delete s; }
void Semaphore_Reset(Semaphore* s) {
    std::lock_guard<std::mutex> lk(s->m);
    s->count.store(0, std::memory_order_release);
}
static inline bool Semaphore_TryConsume(Semaphore* s) {
    int c = s->count.load(std::memory_order_relaxed);
    while (c > 0) {
        if (s->count.compare_exchange_weak(c, c - 1,
                std::memory_order_acquire, std::memory_order_relaxed)) {
            return true;
        }
    }
    return false;
}
void Semaphore_Wait(Semaphore* s) {
#ifdef __ANDROID__
    if (penguinds::t_isHost3dThread && (++penguinds::t_waitTick & 255u) == 0u) {
        const uint32_t epoch = penguinds::g_hostAffinityEpoch.load(std::memory_order_acquire);
        if (epoch != penguinds::t_appliedAffinityEpoch) {
            penguinds::t_appliedAffinityEpoch = epoch;
            cpu_set_t fastMask{}, allMask{};
            bool valid = false;
            {
                std::lock_guard<std::mutex> lk(penguinds::g_affinityCacheMutex);
                if (penguinds::g_affinityCacheInit && penguinds::g_hasBigLittle) {
                    fastMask = penguinds::g_fastCoreMask;
                    allMask = penguinds::g_allOnlineCoreMask;
                    valid = true;
                }
            }
            if (valid) {
                penguinds::ApplyHostMaskForCurrentState(
                    fastMask, allMask, penguinds::g_hostAffinityThrottled.load(std::memory_order_acquire));
            }
        }
    }
#endif
    if (Semaphore_TryConsume(s)) return;
    std::unique_lock<std::mutex> lk(s->m);
    s->waiters.fetch_add(1, std::memory_order_seq_cst);
    for (;;) {
        int c = s->count.load(std::memory_order_seq_cst);
        if (c > 0) {
            if (s->count.compare_exchange_weak(c, c - 1,
                    std::memory_order_acquire, std::memory_order_relaxed)) {
                break;
            }
            continue;
        }
        s->cv.wait(lk);
    }
    s->waiters.fetch_sub(1, std::memory_order_relaxed);
}
bool Semaphore_TryWait(Semaphore* s, int timeout_ms) {
    if (timeout_ms <= 0) return Semaphore_TryConsume(s);
    std::unique_lock<std::mutex> lk(s->m);
    s->waiters.fetch_add(1, std::memory_order_seq_cst);
    const auto deadline = steady_clock::now() + milliseconds(timeout_ms);
    bool ok = false;
    for (;;) {
        int c = s->count.load(std::memory_order_seq_cst);
        if (c > 0) {
            if (s->count.compare_exchange_weak(c, c - 1,
                    std::memory_order_acquire, std::memory_order_relaxed)) {
                ok = true;
                break;
            }
            continue;
        }
        if (s->cv.wait_until(lk, deadline) == std::cv_status::timeout) {
            ok = Semaphore_TryConsume(s);
            break;
        }
    }
    s->waiters.fetch_sub(1, std::memory_order_relaxed);
    return ok;
}
void Semaphore_Post(Semaphore* s, int count) {
    if (count <= 0) return;
    s->count.fetch_add(count, std::memory_order_seq_cst);
    // Protocolo Dekker (seq_cst en ambos lados): si el hilo que espera incremento
    // waiters antes de ver count==0, aqui lo vemos y notificamos; si no, el vera count>0.
    if (s->waiters.load(std::memory_order_seq_cst) == 0) return;
    std::lock_guard<std::mutex> lk(s->m);
    if (count > 1) s->cv.notify_all(); else s->cv.notify_one();
}

struct Mutex { std::mutex m; };
Mutex* Mutex_Create() { return new Mutex(); }
void Mutex_Free(Mutex* m) { delete m; }
void Mutex_Lock(Mutex* m) { m->m.lock(); }
void Mutex_Unlock(Mutex* m) { m->m.unlock(); }
bool Mutex_TryLock(Mutex* m) { return m->m.try_lock(); }

// ---------------------------------------------------------------- Tiempo ---
void Sleep(u64 usecs) { std::this_thread::sleep_for(microseconds(usecs)); }

static const steady_clock::time_point g_start = steady_clock::now();
u64 GetMSCount() { return (u64)duration_cast<milliseconds>(steady_clock::now() - g_start).count(); }
u64 GetUSCount() { return (u64)duration_cast<microseconds>(steady_clock::now() - g_start).count(); }

// --------------------------------------------------------------- Guardado ---
void WriteNDSSave(const u8* savedata, u32 savelen, u32 writeoffset, u32 writelen, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata))
        emu->OnNdsSaveWrite(savedata, savelen, writeoffset, writelen);
}
void WriteGBASave(const u8*, u32, u32, u32, void*) {}                    // TODO: slot GBA
void WriteFirmware(const Firmware&, u32, u32, void*) {}                  // firmware generado: no se persiste
void WriteDateTime(int, int, int, int, int, int, void*) {}

// ---------------------------------------------------- Multijugador local ---
// Enrutado a NiFiHub en RAM (~0 ms) cuando la instancia pertenece a una sala Host.
// En single-player (GetNiFiHub() == nullptr) devuelve 0 de inmediato sin sobrecarga.
void MP_Begin(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) hub->Begin(emu->GetNiFiSlot());
    }
}
void MP_End(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) hub->End(emu->GetNiFiSlot());
    }
}
int MP_SendPacket(u8* data, int len, u64 timestamp, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->SendPacket(emu->GetNiFiSlot(), data, len, timestamp);
        }
    }
    return 0;
}
int MP_RecvPacket(u8* data, u64* timestamp, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->RecvPacket(emu->GetNiFiSlot(), data, timestamp);
        }
    }
    return 0;
}
int MP_SendCmd(u8* data, int len, u64 timestamp, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->SendCmd(emu->GetNiFiSlot(), data, len, timestamp);
        }
    }
    return 0;
}
int MP_SendReply(u8* data, int len, u64 timestamp, u16 aid, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->SendReply(emu->GetNiFiSlot(), data, len, timestamp, aid);
        }
    }
    return 0;
}
int MP_SendAck(u8* data, int len, u64 timestamp, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->SendAck(emu->GetNiFiSlot(), data, len, timestamp);
        }
    }
    return 0;
}
int MP_RecvHostPacket(u8* data, u64* timestamp, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->RecvHostPacket(emu->GetNiFiSlot(), data, timestamp);
        }
    }
    return 0;
}
u16 MP_RecvReplies(u8* data, u64 timestamp, u16 aidmask, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        if (auto* hub = emu->GetNiFiHub()) {
            return hub->RecvReplies(emu->GetNiFiSlot(), data, timestamp, aidmask);
        }
    }
    return 0;
}

// -------------------------------------------------------- Red (Wi-Fi DS) ---
int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

// ------------------------------------------------------ Camara / Microfono ---
void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}

void Mic_Start(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        emu->OnMicStart();
    }
}
void Mic_Stop(void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        emu->OnMicStop();
    }
}
int Mic_ReadInput(s16* data, int maxlength, void* userdata) {
    if (auto* emu = static_cast<penguinds::Emulator*>(userdata)) {
        return emu->ReadMicInput(data, maxlength);
    }
    return 0;
}

// ------------------------------------------------------------- AAC (DSi) ---
AACDecoder* AAC_Init() { return nullptr; }
void AAC_DeInit(AACDecoder*) {}
bool AAC_Configure(AACDecoder*, int, int) { return false; }
bool AAC_DecodeFrame(AACDecoder*, const void*, int, void*, int) { return false; }

// ---------------------------------------------------------------- Addons ---
bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32, void*) {}
void Addon_RumbleStop(void*) {}
float Addon_MotionQuery(MotionQueryType, void*) { return 0.0f; }

// -------------------------------------------------- Librerias dinamicas ---
// El JIT en Android usa libandroid.so (ASharedMemory_create) via estas funciones.
struct DynamicLibrary { void* handle; };

DynamicLibrary* DynamicLibrary_Load(const char* lib) {
    void* h = ::dlopen(lib, RTLD_NOW);
    if (!h) return nullptr;
    return new DynamicLibrary{h};
}
void DynamicLibrary_Unload(DynamicLibrary* lib) {
    if (!lib) return;
    ::dlclose(lib->handle);
    delete lib;
}
void* DynamicLibrary_LoadFunction(DynamicLibrary* lib, const char* name) {
    return lib ? ::dlsym(lib->handle, name) : nullptr;
}

} // namespace melonDS::Platform
