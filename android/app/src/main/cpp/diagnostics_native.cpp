// PenguinDS - sistema opcional de diagnostico y captura de crashes nativos (GPLv3).
#include "diagnostics_native.h"

#include <atomic>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__) || defined(__ANDROID__)
#include <sys/ucontext.h>
#endif

namespace penguinds::diag {

std::atomic<bool> g_enabled{false};

namespace {

constexpr size_t kEventCap = 128; // potencia de 2
constexpr size_t kEventMask = kEventCap - 1;

struct DiagEventPod {
    int64_t monoNs = 0;
    int32_t kind = 0;
    int32_t code = 0;
    char tag[32]{};
    char detail[96]{};
};

// Cola acotada MPSC/SPSC sin bloqueos pesados (atomic CAS en indice de escritura).
std::array<DiagEventPod, kEventCap> g_ring{};
std::array<std::atomic<uint32_t>, kEventCap> g_slotSeq{};
std::atomic<uint32_t> g_writeIdx{0};
std::atomic<uint32_t> g_readIdx{0};
std::atomic<uint64_t> g_dropped{0};
std::atomic<bool> g_ringInit{false};

int64_t MonoNowNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

void CopyBounded(char* dst, size_t cap, const char* src) noexcept {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t i = 0;
    while (i + 1 < cap && src[i] != '\0') {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        dst[i] = (c >= 0x20 && c != 0x7F) ? static_cast<char>(c) : ' ';
        ++i;
    }
    dst[i] = '\0';
}

void EnsureRingInit() noexcept {
    bool expected = false;
    if (g_ringInit.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        for (uint32_t i = 0; i < kEventCap; ++i) {
            g_slotSeq[i].store(i, std::memory_order_relaxed);
        }
    }
}

// --- Async-signal-safe crash handler ---
constexpr size_t kAltStackSize = 32768;
alignas(16) uint8_t g_altStack[kAltStackSize];
int g_crashFd = -1;
std::atomic<bool> g_crashHandlerInstalled{false};
std::atomic<int> g_inCrash{0};

constexpr int kCrashSignals[] = {SIGSEGV, SIGBUS, SIGABRT, SIGILL, SIGFPE, SIGTRAP};
constexpr size_t kCrashSignalCount = sizeof(kCrashSignals) / sizeof(kCrashSignals[0]);
struct sigaction g_oldActions[kCrashSignalCount]{};

size_t StrLenSafe(const char* s) noexcept {
    size_t n = 0;
    while (s && s[n] != '\0') ++n;
    return n;
}

void AppendStr(char* buf, size_t cap, size_t& pos, const char* s) noexcept {
    const size_t len = StrLenSafe(s);
    for (size_t i = 0; i < len && pos < cap; ++i) {
        buf[pos++] = s[i];
    }
}

void AppendU64Dec(char* buf, size_t cap, size_t& pos, uint64_t val) noexcept {
    char tmp[24];
    size_t n = 0;
    if (val == 0) {
        tmp[n++] = '0';
    } else {
        while (val > 0 && n < sizeof(tmp)) {
            tmp[n++] = static_cast<char>('0' + (val % 10));
            val /= 10;
        }
    }
    while (n > 0 && pos < cap) {
        buf[pos++] = tmp[--n];
    }
}

void AppendI64Dec(char* buf, size_t cap, size_t& pos, int64_t val) noexcept {
    if (val < 0) {
        AppendStr(buf, cap, pos, "-");
        AppendU64Dec(buf, cap, pos, static_cast<uint64_t>(-(val + 1)) + 1u);
    } else {
        AppendU64Dec(buf, cap, pos, static_cast<uint64_t>(val));
    }
}

void AppendHex64(char* buf, size_t cap, size_t& pos, uint64_t val) noexcept {
    static constexpr char kHex[] = "0123456789abcdef";
    AppendStr(buf, cap, pos, "0x");
    bool started = false;
    for (int shift = 60; shift >= 0; shift -= 4) {
        const unsigned nib = static_cast<unsigned>((val >> shift) & 0xFu);
        if (nib != 0 || started || shift == 0) {
            started = true;
            if (pos < cap) buf[pos++] = kHex[nib];
        }
    }
}

const char* SignalName(int sig) noexcept {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS:  return "SIGBUS";
        case SIGABRT: return "SIGABRT";
        case SIGILL:  return "SIGILL";
        case SIGFPE:  return "SIGFPE";
        case SIGTRAP: return "SIGTRAP";
        default:      return "UNKNOWN";
    }
}

void WriteAllSafe(int fd, const char* buf, size_t len) noexcept {
    size_t off = 0;
    while (off < len) {
        const ssize_t w = ::write(fd, buf + off, len - off);
        if (w <= 0) break;
        off += static_cast<size_t>(w);
    }
}

void CrashSignalHandler(int sig, siginfo_t* info, void* rawCtx) noexcept {
    // Re-entrancia segura: evita bucles infinitos en fallo doble.
    const bool first = (g_inCrash.exchange(1, std::memory_order_acq_rel) == 0);
    if (first && g_crashFd >= 0) {
        char buf[512];
        size_t pos = 0;
        AppendStr(buf, sizeof(buf), pos, "{\"type\":\"native_crash\",\"signal\":");
        AppendI64Dec(buf, sizeof(buf), pos, sig);
        AppendStr(buf, sizeof(buf), pos, ",\"name\":\"");
        AppendStr(buf, sizeof(buf), pos, SignalName(sig));
        AppendStr(buf, sizeof(buf), pos, "\",\"si_code\":");
        AppendI64Dec(buf, sizeof(buf), pos, info ? info->si_code : 0);
        AppendStr(buf, sizeof(buf), pos, ",\"fault_addr\":\"");
        AppendHex64(buf, sizeof(buf), pos, info ? reinterpret_cast<uintptr_t>(info->si_addr) : 0u);
        AppendStr(buf, sizeof(buf), pos, "\",\"pid\":");
        AppendI64Dec(buf, sizeof(buf), pos, static_cast<int64_t>(::getpid()));
        AppendStr(buf, sizeof(buf), pos, ",\"tid\":");
        AppendI64Dec(buf, sizeof(buf), pos, static_cast<int64_t>(::gettid()));
        AppendStr(buf, sizeof(buf), pos, ",\"diag_enabled\":");
        AppendStr(buf, sizeof(buf), pos, g_enabled.load(std::memory_order_relaxed) ? "true" : "false");

#if defined(__aarch64__) && (defined(__linux__) || defined(__ANDROID__))
        if (rawCtx) {
            const auto* uc = static_cast<const ucontext_t*>(rawCtx);
            AppendStr(buf, sizeof(buf), pos, ",\"pc\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.pc));
            AppendStr(buf, sizeof(buf), pos, "\",\"lr\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.regs[30]));
            AppendStr(buf, sizeof(buf), pos, "\",\"sp\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.sp));
            AppendStr(buf, sizeof(buf), pos, "\"");
        }
#elif defined(__arm__) && (defined(__linux__) || defined(__ANDROID__))
        if (rawCtx) {
            const auto* uc = static_cast<const ucontext_t*>(rawCtx);
            AppendStr(buf, sizeof(buf), pos, ",\"pc\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.arm_pc));
            AppendStr(buf, sizeof(buf), pos, "\",\"lr\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.arm_lr));
            AppendStr(buf, sizeof(buf), pos, "\",\"sp\":\"");
            AppendHex64(buf, sizeof(buf), pos, static_cast<uint64_t>(uc->uc_mcontext.arm_sp));
            AppendStr(buf, sizeof(buf), pos, "\"");
        }
#endif
        AppendStr(buf, sizeof(buf), pos, "}\n");
        WriteAllSafe(g_crashFd, buf, pos);
    }

    // Reenviar al manejador anterior sin desinstalar la cadena de señales (crucial para ART/libsigchain).
    for (size_t i = 0; i < kCrashSignalCount; ++i) {
        if (kCrashSignals[i] != sig) continue;
        struct sigaction* old = &g_oldActions[i];
        if ((old->sa_flags & SA_SIGINFO) && old->sa_sigaction) {
            old->sa_sigaction(sig, info, rawCtx);
            return;
        }
        if (old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN && old->sa_handler != nullptr) {
            old->sa_handler(sig);
            return;
        }
        ::sigaction(sig, old, nullptr);
        break;
    }
    ::signal(sig, SIG_DFL);
    ::raise(sig);
    ::_exit(128 + sig);
}

uint64_t InitSessionAnonSalt() noexcept {
    uint64_t salt = 0;
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)::read(fd, &salt, sizeof(salt));
        ::close(fd);
    }
    if (salt == 0) {
        salt = static_cast<uint64_t>(MonoNowNs()) ^ 0xA5A55A5AF0F00F0FULL;
    }
    return salt;
}

} // namespace

void SetEnabled(bool enabled) noexcept {
    EnsureRingInit();
    g_enabled.store(enabled, std::memory_order_release);
}

void RecordEvent(int32_t kind, int32_t code, const char* tag, const char* detail) noexcept {
    if (!g_enabled.load(std::memory_order_relaxed)) return;
    EnsureRingInit();

    uint32_t pos = g_writeIdx.load(std::memory_order_relaxed);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const size_t idx = pos & kEventMask;
        const uint32_t seq = g_slotSeq[idx].load(std::memory_order_acquire);
        const int32_t diff = static_cast<int32_t>(seq - pos);
        if (diff == 0) {
            if (g_writeIdx.compare_exchange_weak(pos, pos + 1u, std::memory_order_relaxed)) {
                DiagEventPod& ev = g_ring[idx];
                ev.monoNs = MonoNowNs();
                ev.kind = kind;
                ev.code = code;
                CopyBounded(ev.tag, sizeof(ev.tag), tag);
                CopyBounded(ev.detail, sizeof(ev.detail), detail);
                g_slotSeq[idx].store(pos + 1u, std::memory_order_release);
                return;
            }
        } else if (diff < 0) {
            g_dropped.fetch_add(1, std::memory_order_relaxed);
            return;
        } else {
            pos = g_writeIdx.load(std::memory_order_relaxed);
        }
    }
    g_dropped.fetch_add(1, std::memory_order_relaxed);
}

uint64_t GetDroppedEventsCount() noexcept {
    return g_dropped.load(std::memory_order_relaxed);
}

std::string EscapeJson(const char* in) {
    if (!in) return {};
    std::string out;
    out.reserve(std::strlen(in) + 8);
    for (const char* p = in; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c >= 0x20 && c != 0x7F) out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

std::string DrainEventsJsonLines() {
    EnsureRingInit();
    std::ostringstream oss;
    uint32_t pos = g_readIdx.load(std::memory_order_relaxed);
    for (size_t count = 0; count < kEventCap; ++count) {
        const size_t idx = pos & kEventMask;
        const uint32_t seq = g_slotSeq[idx].load(std::memory_order_acquire);
        const int32_t diff = static_cast<int32_t>(seq - (pos + 1u));
        if (diff != 0) break;

        const DiagEventPod& ev = g_ring[idx];
        oss << "{\"monoNs\":" << ev.monoNs
            << ",\"kind\":" << ev.kind
            << ",\"code\":" << ev.code
            << ",\"tag\":\"" << EscapeJson(ev.tag) << "\""
            << ",\"detail\":\"" << EscapeJson(ev.detail) << "\"}\n";
        g_slotSeq[idx].store(pos + static_cast<uint32_t>(kEventCap), std::memory_order_release);
        ++pos;
    }
    g_readIdx.store(pos, std::memory_order_release);
    return oss.str();
}

bool InstallNativeCrashHandler(const char* crashLogPath) noexcept {
    if (!crashLogPath || crashLogPath[0] == '\0') return false;
    bool expected = false;
    if (!g_crashHandlerInstalled.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return g_crashFd >= 0;
    }

    const int fd = ::open(crashLogPath, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0) {
        g_crashHandlerInstalled.store(false, std::memory_order_release);
        return false;
    }
    g_crashFd = fd;

    // No reducir el sigaltstack existente de ART/libsigchain en el hilo principal.
    stack_t existing{};
    if (::sigaltstack(nullptr, &existing) != 0 ||
        (existing.ss_flags & SS_DISABLE) != 0 ||
        existing.ss_size < kAltStackSize) {
        stack_t ss{};
        ss.ss_sp = g_altStack;
        ss.ss_size = kAltStackSize;
        ss.ss_flags = 0;
        (void)::sigaltstack(&ss, nullptr);
    }

    struct sigaction sa{};
    sa.sa_sigaction = CrashSignalHandler;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESTART;
    sigemptyset(&sa.sa_mask);

    for (size_t i = 0; i < kCrashSignalCount; ++i) {
        const int sig = kCrashSignals[i];
#if defined(__ANDROID__)
        // En Android, ART/libsigchain y ARMJIT_Memory gestionan SIGSEGV/SIGBUS (null checks implicitos,
        // barreras GC y FastMemory). Envolverlos via sigaction en Application.onCreate interfiere con
        // libsigchain; debuggerd/tombstoned sigue capturando SIGSEGV/SIGBUS reales.
        if (sig == SIGSEGV || sig == SIGBUS) {
            continue;
        }
#endif
        ::sigaction(sig, &sa, &g_oldActions[i]);
    }
    return true;
}

ProcMetrics ReadProcMetrics() noexcept {
    ProcMetrics m{};
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof(line), f)) {
            unsigned long long v = 0;
            int iv = 0;
            if (std::sscanf(line, "VmRSS: %llu kB", &v) == 1) m.rssKb = v;
            else if (std::sscanf(line, "VmHWM: %llu kB", &v) == 1) m.vmHwmKb = v;
            else if (std::sscanf(line, "Threads: %d", &iv) == 1) m.threadCount = iv;
        }
        std::fclose(f);
    }
    if (FILE* f = std::fopen("/proc/self/stat", "r")) {
        char buf[512];
        if (std::fgets(buf, sizeof(buf), f)) {
            const char* rparen = std::strrchr(buf, ')');
            if (rparen && rparen[1] == ' ') {
                unsigned long ut = 0, st = 0;
                // Campo 14 (utime) y 15 (stime); tras ") " el campo 3 es state.
                char state = 0;
                long dummyL = 0;
                unsigned long dummyUL = 0;
                if (std::sscanf(rparen + 2,
                                "%c %ld %ld %ld %ld %ld %lu %lu %lu %lu %lu %lu %lu",
                                &state, &dummyL, &dummyL, &dummyL, &dummyL, &dummyL,
                                &dummyUL, &dummyUL, &dummyUL, &dummyUL, &dummyUL,
                                &ut, &st) == 13) {
                    m.utimeTicks = ut;
                    m.stimeTicks = st;
                }
            }
        }
        std::fclose(f);
    }
    return m;
}

uint64_t SessionAnonSalt() noexcept {
    static const uint64_t kSalt = InitSessionAnonSalt();
    return kSalt;
}

} // namespace penguinds::diag
