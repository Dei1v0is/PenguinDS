// PenguinDS - benchmark de capacidad en segundo plano (fases 2-3).
#include "penguinds/Benchmark.h"
#include "penguinds/HardwareVideo.h"
#include "penguinds/OfflineMultiplayer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <sstream>
#include <thread>

#if defined(__ANDROID__)
#include <android/api-level.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#endif

#if defined(__linux__) || defined(__ANDROID__)
#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace penguinds {
namespace {

std::int64_t NowMs() noexcept
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::int64_t NowNs() noexcept
{
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
}

std::int64_t WallMs() noexcept
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string JsonEscape(const std::string& in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
                break;
        }
    }
    return out;
}

int ReadProcessRssMiB() noexcept
{
#if defined(__linux__) || defined(__ANDROID__)
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    unsigned long sizePages = 0, residentPages = 0;
    const int got = std::fscanf(f, "%lu %lu", &sizePages, &residentPages);
    std::fclose(f);
    (void)sizePages;
    if (got < 2) return 0;
    const long pageSize = ::sysconf(_SC_PAGE_SIZE);
    if (pageSize <= 0) return 0;
    return static_cast<int>((static_cast<std::uint64_t>(residentPages) *
                             static_cast<std::uint64_t>(pageSize)) / (1024ull * 1024ull));
#else
    return 0;
#endif
}

// Muestrea uso de CPU por hilo (delta de ticks / reloj) para diagnostico.
class ThreadCpuSampler {
public:
    float Sample(int64_t elapsedMs) noexcept
    {
#if defined(__linux__) || defined(__ANDROID__)
        if (elapsedMs <= 0) return 0.0f;
        const long ticks = ::sysconf(_SC_CLK_TCK);
        if (ticks <= 0) return 0.0f;
        std::map<int, std::uint64_t> now;
        DIR* dir = ::opendir("/proc/self/task");
        if (!dir) return 0.0f;
        while (struct dirent* ent = ::readdir(dir)) {
            if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
            const int tid = std::atoi(ent->d_name);
            char path[128];
            std::snprintf(path, sizeof(path), "/proc/self/task/%s/stat", ent->d_name);
            FILE* f = std::fopen(path, "r");
            if (!f) continue;
            char line[512];
            if (std::fgets(line, sizeof(line), f)) {
                const char* rp = std::strrchr(line, ')');
                if (rp) {
                    std::istringstream iss(rp + 1);
                    std::string tok;
                    std::uint64_t utime = 0, stime = 0;
                    int idx = 0;
                    while (iss >> tok) {
                        if (idx == 11) utime = std::strtoull(tok.c_str(), nullptr, 10);
                        else if (idx == 12) { stime = std::strtoull(tok.c_str(), nullptr, 10); break; }
                        ++idx;
                    }
                    now[tid] = utime + stime;
                }
            }
            std::fclose(f);
        }
        ::closedir(dir);
        float maxPct = 0.0f;
        if (!prev_.empty()) {
            for (const auto& kv : now) {
                auto it = prev_.find(kv.first);
                if (it == prev_.end()) continue;
                const std::uint64_t delta = kv.second >= it->second ? kv.second - it->second : 0;
                const float pct = 100.0f * static_cast<float>(delta) /
                                  (static_cast<float>(ticks) * (static_cast<float>(elapsedMs) / 1000.0f));
                if (pct > maxPct) maxPct = pct;
            }
        }
        prev_.swap(now);
        return maxPct;
#else
        (void)elapsedMs;
        return 0.0f;
#endif
    }

private:
    std::map<int, std::uint64_t> prev_;
};

#if defined(__linux__) || defined(__ANDROID__)
struct RadioPacket {
    std::uint32_t seq;
    std::uint32_t reserved;
    std::uint64_t sendNs;
    std::uint8_t data[1024];
};
static_assert(sizeof(RadioPacket) <= kUdpPayloadMax, "");
#endif

// Trafico UDP loopback con N clientes simulados (mismo tamano de fragmento que el protocolo).
// Mide perdidas y latencia del envio; no usa la ROM ni toca la emulacion.
class SimulatedRadio {
public:
    SimulatedRadio() = default;
    ~SimulatedRadio() { Stop(); }
    SimulatedRadio(const SimulatedRadio&) = delete;
    SimulatedRadio& operator=(const SimulatedRadio&) = delete;

    void Start(int clients, int bitrateKbps)
    {
        Stop();
        targetClients_ = std::max(0, clients);
        bitrateKbps_ = std::max(64, bitrateKbps);
#if defined(__linux__) || defined(__ANDROID__)
        clients_.resize(static_cast<std::size_t>(targetClients_));
        for (int i = 0; i < targetClients_; ++i) {
            Client& c = clients_[static_cast<std::size_t>(i)];
            c.rx = ::socket(AF_INET, SOCK_DGRAM, 0);
            c.tx = ::socket(AF_INET, SOCK_DGRAM, 0);
            if (c.rx < 0 || c.tx < 0) continue;
            int rcvbuf = 1024 * 1024;
            ::setsockopt(c.rx, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = 0;
            if (::bind(c.rx, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) continue;
            socklen_t alen = sizeof(addr);
            if (::getsockname(c.rx, reinterpret_cast<sockaddr*>(&addr), &alen) != 0) continue;
            c.dst = addr;
            const int flags = ::fcntl(c.rx, F_GETFL, 0);
            if (flags >= 0) ::fcntl(c.rx, F_SETFL, flags | O_NONBLOCK);
        }
        lastTickMs_ = NowMs();
        startedMs_ = lastTickMs_;
#else
        startedMs_ = lastTickMs_ = NowMs();
#endif
    }

    void Tick()
    {
#if defined(__linux__) || defined(__ANDROID__)
        if (clients_.empty()) return;
        const std::int64_t nowMs = NowMs();
        const double dtSec = std::clamp(static_cast<double>(nowMs - lastTickMs_) / 1000.0, 0.0, 0.25);
        lastTickMs_ = nowMs;
        if (dtSec <= 0.0) return;
        const double bytesPerClient = (static_cast<double>(bitrateKbps_) * 1000.0 / 8.0) * dtSec;
        RadioPacket pkt{};
        for (auto& c : clients_) {
            if (c.rx < 0 || c.tx < 0) continue;
            c.accum += bytesPerClient;
            while (c.accum >= static_cast<double>(sizeof(pkt))) {
                c.accum -= static_cast<double>(sizeof(pkt));
                pkt.seq = ++c.seq;
                pkt.reserved = 0;
                pkt.sendNs = static_cast<std::uint64_t>(NowNs());
                if (::sendto(c.tx, &pkt, sizeof(pkt), 0,
                             reinterpret_cast<const sockaddr*>(&c.dst), sizeof(c.dst)) >= 0) {
                    ++c.sent;
                }
            }
            for (int drain = 0; drain < 512; ++drain) {
                RadioPacket rx{};
                const ssize_t n = ::recv(c.rx, &rx, sizeof(rx), 0);
                if (n <= 0) break;
                ++c.recv;
                if (n >= 16) {
                    const std::int64_t sentNs = static_cast<std::int64_t>(rx.sendNs);
                    const std::int64_t nowNs = NowNs();
                    const double ms = std::max(0.0, static_cast<double>(nowNs - sentNs) / 1e6);
                    c.latSumMs += ms;
                    ++c.latCount;
                }
            }
        }
#endif
    }

    void Stop()
    {
#if defined(__linux__) || defined(__ANDROID__)
        for (auto& c : clients_) {
            if (c.rx >= 0) ::close(c.rx);
            if (c.tx >= 0) ::close(c.tx);
            c.rx = c.tx = -1;
        }
        clients_.clear();
#endif
        targetClients_ = 0;
    }

    float LossPercent() const noexcept
    {
#if defined(__linux__) || defined(__ANDROID__)
        std::uint64_t sent = 0, recv = 0;
        for (const auto& c : clients_) { sent += c.sent; recv += c.recv; }
        if (sent == 0) return 0.0f;
        const double lost = sent > recv ? static_cast<double>(sent - recv) : 0.0;
        return static_cast<float>(100.0 * lost / static_cast<double>(sent));
#else
        return 0.0f;
#endif
    }

    float AverageLatencyMs() const noexcept
    {
#if defined(__linux__) || defined(__ANDROID__)
        double sum = 0.0;
        std::uint64_t count = 0;
        for (const auto& c : clients_) { sum += c.latSumMs; count += c.latCount; }
        return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
#else
        return 0.0f;
#endif
    }

    int Clients() const noexcept { return targetClients_; }

private:
#if defined(__linux__) || defined(__ANDROID__)
    struct Client {
        int rx = -1;
        int tx = -1;
        sockaddr_in dst{};
        std::uint32_t seq = 0;
        std::uint64_t sent = 0;
        std::uint64_t recv = 0;
        double accum = 0.0;
        double latSumMs = 0.0;
        std::uint64_t latCount = 0;
    };
    std::vector<Client> clients_;
#endif
    int targetClients_ = 0;
    int bitrateKbps_ = 1600;
    std::int64_t startedMs_ = 0;
    std::int64_t lastTickMs_ = 0;
};

const char* PhaseName(CalibrationPlanner::Phase p) noexcept
{
    switch (p) {
        case CalibrationPlanner::Phase::Idle: return "idle";
        case CalibrationPlanner::Phase::Warmup: return "warmup";
        case CalibrationPlanner::Phase::Measure: return "measure";
        case CalibrationPlanner::Phase::Confirm: return "confirm";
        case CalibrationPlanner::Phase::Done: return "done";
        case CalibrationPlanner::Phase::Failed: return "failed";
        case CalibrationPlanner::Phase::Cancelled: return "cancelled";
    }
    return "idle";
}

LimitingFactor FactorFromMetric(const std::string& metric) noexcept
{
    if (metric == "fps" || metric == "frame_p95" || metric == "invalid") return LimitingFactor::Cpu;
    if (metric == "memory") return LimitingFactor::Ram;
    if (metric == "thermal") return LimitingFactor::Thermal;
    if (metric == "encoder") return LimitingFactor::Encoders;
    if (metric == "network" || metric == "radio") return LimitingFactor::Radio;
    return LimitingFactor::Cpu;
}

std::string LastFailedMetricFromLog(const std::vector<std::string>& log)
{
    std::string last;
    for (const auto& line : log) {
        if (line.rfind("level_failed", 0) == 0 || line.rfind("confirm_failed", 0) == 0) {
            const std::size_t p = line.find("metric=");
            if (p != std::string::npos) {
                last = line.substr(p + 7);
                const std::size_t sp = last.find(' ');
                if (sp != std::string::npos) last.resize(sp);
            }
        }
    }
    return last;
}

} // namespace

// ---------------------------------------------------------------------------
// Sonda real de encoders H.264 (Android)
// ---------------------------------------------------------------------------
int ProbeH264Encoders(int count, const std::string& codecName, int bitrateKbps,
                      int width, int height) noexcept
{
#if defined(__ANDROID__)
    if (count <= 0) return 0;
    if (codecName.empty()) return -1; // sin encoder hardware identificado: fallback
    // Reutiliza HardwareH264Encoder para medir exactamente la misma configuracion de sesion real.
    std::vector<std::unique_ptr<HardwareH264Encoder>> opened;
    opened.reserve(static_cast<std::size_t>(count));
    int failures = 0;
    for (int i = 0; i < count; ++i) {
        auto enc = std::make_unique<HardwareH264Encoder>();
        if (enc->Open(width, height, 60, bitrateKbps, codecName, nullptr)) {
            opened.push_back(std::move(enc));
        } else {
            ++failures;
        }
    }
    opened.clear();
    return failures;
#else
    (void)count; (void)codecName; (void)bitrateKbps; (void)width; (void)height;
    return -1;
#endif
}

// ---------------------------------------------------------------------------
// BenchmarkEngine
// ---------------------------------------------------------------------------
BenchmarkEngine::BenchmarkEngine() = default;

BenchmarkEngine::~BenchmarkEngine()
{
    Stop();
}

bool BenchmarkEngine::Start(const BenchmarkConfig& config, std::string& error)
{
    if (running_.load(std::memory_order_acquire)) {
        error = "Ya hay una calibracion en curso";
        return false;
    }
    if (!config.sharedRom || config.romSize < 0x200) {
        error = "ROM invalida para calibracion";
        return false;
    }
    if (worker_.joinable()) worker_.join();
    cfg_ = config;
    cfg_.maxGuests = std::clamp(cfg_.maxGuests, 1, 7);
    cfg_.userMaxGuests = std::clamp(cfg_.userMaxGuests, 1, 7);
    cfg_.gameMaxPlayers = std::clamp(cfg_.gameMaxPlayers, 2, 8);
    cfg_.netProfile = std::clamp<int>(cfg_.netProfile, kProfileDuo, kProfileMax);
    if (cfg_.bitrateKbps <= 0) cfg_.bitrateKbps = 1600;
    if (cfg_.keyframeMs <= 0) cfg_.keyframeMs = 1500;
    cancel_.store(false, std::memory_order_release);
    thermalOverride_.store(config.thermalStatusHint, std::memory_order_release);
    batterySaverOverride_.store(config.batterySaver, std::memory_order_release);
    {
        const float h = config.thermalHeadroom;
        std::uint32_t bits = 0;
        std::memcpy(&bits, &h, sizeof(bits));
        thermalHeadroomBits_.store(static_cast<int>(bits), std::memory_order_release);
    }
    {
        std::lock_guard<std::mutex> lk(mutex_);
        status_ = BenchmarkStatus{};
        status_.running = true;
        status_.phase = "warmup";
        status_.currentLevel = 1;
        status_.messageEs = "Calibrando en segundo plano...";
        status_.messageEn = "Calibrating in background...";
    }
    running_.store(true, std::memory_order_release);
    try {
        worker_ = std::thread([this] { Worker(); });
    } catch (...) {
        running_.store(false, std::memory_order_release);
        error = "No se pudo lanzar el hilo de calibracion";
        return false;
    }
    return true;
}

void BenchmarkEngine::Cancel()
{
    cancel_.store(true, std::memory_order_release);
}

void BenchmarkEngine::Stop()
{
    cancel_.store(true, std::memory_order_release);
    if (worker_.joinable()) worker_.join();
    running_.store(false, std::memory_order_release);
}

void BenchmarkEngine::UpdateThermalHint(int thermalStatus, float headroom, bool batterySaver) noexcept
{
    thermalOverride_.store(thermalStatus, std::memory_order_release);
    batterySaverOverride_.store(batterySaver, std::memory_order_release);
    std::uint32_t bits = 0;
    std::memcpy(&bits, &headroom, sizeof(bits));
    thermalHeadroomBits_.store(static_cast<int>(bits), std::memory_order_release);
}

void BenchmarkEngine::PushMessage(const std::string& es, const std::string& en)
{
    std::lock_guard<std::mutex> lk(mutex_);
    status_.messageEs = es;
    status_.messageEn = en;
}

BenchmarkStatus BenchmarkEngine::GetStatus() const
{
    std::lock_guard<std::mutex> lk(mutex_);
    return status_;
}

std::string BenchmarkEngine::GetStatusJson() const
{
    const BenchmarkStatus st = GetStatus();
    std::ostringstream o;
    o << "{"
      << "\"running\":" << (st.running ? "true" : "false") << ","
      << "\"finished\":" << (st.finished ? "true" : "false") << ","
      << "\"done\":" << (st.done ? "true" : "false") << ","
      << "\"failed\":" << (st.failed ? "true" : "false") << ","
      << "\"cancelled\":" << (st.cancelled ? "true" : "false") << ","
      << "\"phase\":\"" << JsonEscape(st.phase) << "\","
      << "\"currentLevel\":" << st.currentLevel << ","
      << "\"chosenLevel\":" << st.chosenLevel << ","
      << "\"measuredGuests\":" << st.measuredGuests << ","
      << "\"failedMetric\":\"" << JsonEscape(st.failedMetric) << "\","
      << "\"messageEs\":\"" << JsonEscape(st.messageEs) << "\","
      << "\"messageEn\":\"" << JsonEscape(st.messageEn) << "\","
      << "\"phaseProgress01\":" << st.phaseProgress01 << ","
      << "\"overallProgress01\":" << st.overallProgress01 << ","
      << "\"elapsedMs\":" << st.elapsedMs << ","
      << "\"activeGuests\":" << st.activeGuests << ","
      << "\"minFps\":" << st.minFps << ","
      << "\"frameP50Ms\":" << st.frameP50Ms << ","
      << "\"frameP95Ms\":" << st.frameP95Ms << ","
      << "\"frameP99Ms\":" << st.frameP99Ms << ","
      << "\"thermalStatus\":" << st.thermalStatus << ","
      << "\"maxTempC\":" << st.maxTempC << ","
      << "\"availableMemMiB\":" << st.availableMemMiB << ","
      << "\"rssMiB\":" << st.rssMiB << ","
      << "\"cpuPercent\":" << st.cpuPercent << ","
      << "\"encoderOpenFailures\":" << st.encoderOpenFailures << ","
      << "\"encoderCapacity\":" << st.encoderCapacity << ","
      << "\"encoderFallbackUsed\":" << (st.encoderFallbackUsed ? "true" : "false") << ","
      << "\"radioCapacity\":" << st.radioCapacity << ","
      << "\"simulatedLossPercent\":" << st.simulatedLossPercent << ","
      << "\"simulatedLatencyMs\":" << st.simulatedLatencyMs << ","
      << "\"recordJson\":\"" << JsonEscape(st.recordJson) << "\","
      << "\"logText\":\"" << JsonEscape(st.logText) << "\""
      << "}";
    return o.str();
}

void BenchmarkEngine::TeardownEmulators()
{
    // Implementado en Worker con el vector local; este metodo existe para mantener el API.
}

void BenchmarkEngine::UpdateStatusFromPlanner(std::int64_t nowMs, const CalibrationPlanner::Status& ps)
{
    const char* phase = PhaseName(ps.phase);
    const std::string msgEs =
        (ps.phase == CalibrationPlanner::Phase::Warmup) ? "Calentando y preparando instancias..." :
        (ps.phase == CalibrationPlanner::Phase::Measure) ? "Midiendo rendimiento sostenido..." :
        (ps.phase == CalibrationPlanner::Phase::Confirm) ? "Confirmando capacidad (5 min)..." :
        (ps.phase == CalibrationPlanner::Phase::Done) ? "Calibracion completada." :
        (ps.phase == CalibrationPlanner::Phase::Failed) ? "Calibracion fallida: " + ps.failedMetric :
        (ps.phase == CalibrationPlanner::Phase::Cancelled) ? "Calibracion cancelada." : "En espera.";
    const std::string msgEn =
        (ps.phase == CalibrationPlanner::Phase::Warmup) ? "Warming up instances..." :
        (ps.phase == CalibrationPlanner::Phase::Measure) ? "Measuring sustained performance..." :
        (ps.phase == CalibrationPlanner::Phase::Confirm) ? "Confirming capacity (5 min)..." :
        (ps.phase == CalibrationPlanner::Phase::Done) ? "Calibration complete." :
        (ps.phase == CalibrationPlanner::Phase::Failed) ? "Calibration failed: " + ps.failedMetric :
        (ps.phase == CalibrationPlanner::Phase::Cancelled) ? "Calibration cancelled." : "Idle.";
    (void)nowMs;
    std::lock_guard<std::mutex> lk(mutex_);
    status_.phase = phase;
    status_.currentLevel = ps.currentLevel;
    status_.chosenLevel = ps.chosenLevel;
    status_.measuredGuests = ps.measuredGuests;
    status_.failedMetric = ps.failedMetric;
    status_.phaseProgress01 = ps.phaseProgress01;
    status_.overallProgress01 = ps.overallProgress01;
    status_.elapsedMs = ps.elapsedMs;
    status_.messageEs = msgEs;
    status_.messageEn = msgEn;
}

void BenchmarkEngine::Worker()
{
    const BenchmarkConfig cfg = cfg_;
    const std::int64_t monoStart = NowMs();
    HardwareInfo hw = DetectHardwareProfile(cfg.hwExtras, cfg.thermalStatusHint, true, 4096, std::string());
    const CapacityFingerprint fingerprint = MakeCapacityFingerprint(
        hw.deviceModel, hw.socModel, hw.abi, hw.coreVersion, hw.coreCommit,
        hw.kernelRelease, hw.kernelVersion,
        cfg.romHash, cfg.baseEmuConfig, cfg.videoFilter, cfg.netProfile,
        cfg.bitrateKbps, cfg.keyframeMs, cfg.delegateAudioSpu, cfg.lowBandwidthRgb565);

    // Directorio de guardado aislado para el benchmark (no toca partidas del usuario).
    std::error_code ec;
    std::filesystem::create_directories(cfg.saveDir + "/mp_bench", ec);

    // ---- Sonda de radio con N clientes simulados (loopback UDP) ----
    int radioCapacity = 0;
    {
        const int probeMs = cfg.radioProbeMs >= 0 ? cfg.radioProbeMs : 500;
        if (probeMs <= 0) {
            radioCapacity = cfg.maxGuests;
        } else {
            int best = 0;
            for (int n = 1; n <= cfg.maxGuests; ++n) {
                if (cancel_.load(std::memory_order_acquire)) break;
                SimulatedRadio sim;
                sim.Start(n, cfg.bitrateKbps);
                const std::int64_t until = NowMs() + probeMs;
                while (NowMs() < until && !cancel_.load(std::memory_order_acquire)) {
                    sim.Tick();
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
                sim.Tick();
                const float loss = sim.LossPercent();
                sim.Stop();
                if (loss <= 5.0f) best = n;
                else break;
                {
                    std::lock_guard<std::mutex> lk(mutex_);
                    status_.radioCapacity = best;
                }
            }
            radioCapacity = std::max(1, best);
        }
    }

    // ---- Configuracion del planner (escalera N=1..max) ----
    CalibrationPlanner::Config pc{};
    pc.minGuests = 1;
    pc.maxGuests = cfg.maxGuests;
    pc.thresholds.minGuests = 1;
    pc.thresholds.maxGuests = cfg.maxGuests;
    if (cfg.warmupSec >= 0) pc.warmupSec = cfg.warmupSec;
    if (cfg.stepSec >= 0) pc.stepSec = cfg.stepSec;
    if (cfg.confirmSec >= 0) pc.confirmSec = cfg.confirmSec;
    planner_.Start(NowMs(), pc);

    int activeLevel = 0;
    std::vector<std::unique_ptr<Emulator>> emus;
    std::vector<std::vector<std::int16_t>> audioScratch;
    SimulatedRadio activeSim;
    int levelOpenFailures = 0;
    int encoderCapacityMeasured = 0;
    bool encoderFallbackUsed = (hw.avcHardwareEncoders <= 0 || hw.avcEncoderName.empty());
    ThreadCpuSampler cpuSampler;
    float lastCpuPercent = 0.0f;
    float worstMinFps = 1e9f;
    float worstP95 = 0.0f;
    float worstP99 = 0.0f;
    float maxObservedTempC = 0.0f;
    int worstThermalStatus = 0;
    int minObservedMem = 1 << 30;
    float latestSimLoss = 0.0f;
    int latestSimLatency = 0;
    std::int64_t lastSampleMs = NowMs();
    std::int64_t lastThermalLogMs = lastSampleMs;
    std::int64_t lastUiMs = 0;
    std::int64_t lastSimTickMs = NowMs();
    std::string thermalLog;
    bool cancelled = false;
    bool failed = false;
    std::string failedMetric;
    int measuredGuests = 0;
    CalibrationRecord record{};

    auto teardownEmulators = [&]() {
        activeSim.Stop();
        for (auto& e : emus) {
            if (!e) continue;
            e->SetFrameCallback(nullptr);
            // No se llama FlushSave para no crear .sav utiles; el runner headless guarda en mp_bench.
            e->Stop();
        }
        emus.clear();
        audioScratch.clear();
        activeLevel = 0;
    };

    while (true) {
        const std::int64_t now = NowMs();
        if (cancel_.load(std::memory_order_acquire)) {
            planner_.Cancel();
            cancelled = true;
            break;
        }
        auto ps = planner_.GetStatus(now);
        if (ps.phase == CalibrationPlanner::Phase::Done ||
            ps.phase == CalibrationPlanner::Phase::Failed ||
            ps.phase == CalibrationPlanner::Phase::Cancelled) {
            if (ps.phase == CalibrationPlanner::Phase::Done) measuredGuests = ps.measuredGuests;
            else if (ps.phase == CalibrationPlanner::Phase::Failed) {
                failed = true;
                failedMetric = ps.failedMetric;
            } else {
                cancelled = true;
            }
            UpdateStatusFromPlanner(now, ps);
            break;
        }

        const int wantLevel = std::clamp(ps.currentLevel > 0 ? ps.currentLevel : 1, 1, cfg.maxGuests);
        if (wantLevel != activeLevel) {
            teardownEmulators();
            activeLevel = wantLevel;
            levelOpenFailures = 0;
            std::string startErr;
            for (int slotId = 1; slotId <= activeLevel; ++slotId) {
                Config gCfg = MakeGuestEmulatorConfig(cfg.baseEmuConfig, cfg.dataDir, slotId,
                                                     activeLevel, cfg.delegateAudioSpu);
                auto emu = std::make_unique<Emulator>(gCfg);
                const std::string savePath = cfg.saveDir + "/mp_bench/bench_p" +
                                             std::to_string(slotId + 1) + ".sav";
                RomBuffer buf = MakeSharedRomBuffer(cfg.sharedRom, cfg.romSize);
                if (!emu->LoadRom(std::move(buf), cfg.romSize, cfg.romName, savePath, startErr)) {
                    failed = true;
                    failedMetric = "rom";
                    break;
                }
                // Sin audio de salida (no Oboe): el SPU se emula igual que en el Host real.
                emu->SetAudioActive(!cfg.delegateAudioSpu, static_cast<int>(kAudioBlockFrames));
                emu->Start();
                emus.push_back(std::move(emu));
                if (!cfg.delegateAudioSpu) {
                    audioScratch.emplace_back(static_cast<std::size_t>(kAudioBlockFrames * 2), 0);
                }
            }
            if (failed) break;

            // Sonda de apertura de N encoders AVC hardware (real en Android; fallback si no hay).
            if (hw.avcHardwareEncoders > 0 && !hw.avcEncoderName.empty()) {
                const int failures = ProbeH264Encoders(activeLevel, hw.avcEncoderName, cfg.bitrateKbps);
                if (failures < 0) {
                    encoderFallbackUsed = true;
                    encoderCapacityMeasured = 0;
                    levelOpenFailures = 0;
                } else {
                    encoderFallbackUsed = false;
                    levelOpenFailures = failures;
                    if (failures == 0) encoderCapacityMeasured = activeLevel;
                    else if (encoderCapacityMeasured == 0) encoderCapacityMeasured = std::max(0, activeLevel - failures);
                }
            } else {
                encoderFallbackUsed = true;
                encoderCapacityMeasured = 0;
                levelOpenFailures = 0;
            }

            activeSim.Start(activeLevel, cfg.bitrateKbps);
            {
                std::lock_guard<std::mutex> lk(mutex_);
                status_.activeGuests = activeLevel;
                status_.encoderOpenFailures = levelOpenFailures;
                status_.encoderCapacity = encoderCapacityMeasured;
                status_.encoderFallbackUsed = encoderFallbackUsed;
                status_.radioCapacity = radioCapacity;
            }
            lastSimTickMs = now;
        }

        // Simulacion de trafico de clientes y drenado de audio headless.
        if (now - lastSimTickMs >= 20) {
            lastSimTickMs = now;
            if (activeSim.Clients() > 0) activeSim.Tick();
            for (std::size_t i = 0; i < emus.size() && i < audioScratch.size(); ++i) {
                if (emus[i]->GetAudioQueuedFrames() >= static_cast<int>(kAudioBlockFrames)) {
                    emus[i]->ReadAudio(audioScratch[i].data(), static_cast<int>(kAudioBlockFrames));
                }
            }
        }
        if (activeSim.Clients() > 0 && (now - monoStart) >= 0) {
            latestSimLoss = activeSim.LossPercent();
            latestSimLatency = static_cast<int>(std::lround(activeSim.AverageLatencyMs()));
        }

        if (now - lastUiMs >= 200) {
            lastUiMs = now;
            ps = planner_.GetStatus(now);
            UpdateStatusFromPlanner(now, ps);
        }

        // Muestra de 1 Hz para el planner (metricas reales de las instancias).
        if (now - lastSampleMs >= 1000) {
            const int64_t sampleDelta = now - lastSampleMs;
            lastSampleMs = now;

            float minFps = 1e9f;
            float maxP50 = 0.0f;
            float maxP95 = 0.0f;
            float maxP99 = 0.0f;
            float maxFps = 0.0f;
            int alive = 0;
            for (auto& e : emus) {
                if (!e) continue;
                ++alive;
                const float fps = e->GetCurrentEmuFps();
                const float p50 = e->GetCurrentFrameTimeP50Ms();
                const float p95 = e->GetCurrentFrameTimeP95Ms();
                const float p99 = e->GetCurrentFrameTimeP99Ms();
                minFps = std::min(minFps, fps);
                maxP50 = std::max(maxP50, p50);
                maxP95 = std::max(maxP95, p95);
                maxP99 = std::max(maxP99, p99);
                maxFps = std::max(maxFps, fps);
            }
            if (alive == 0 || minFps > 1e8f) {
                minFps = 0.0f;
                maxP50 = 0.0f;
                maxP95 = 0.0f;
                maxP99 = 0.0f;
            }
            if (maxFps > 0.0f && minFps > maxFps) minFps = maxFps;

            const float headroom = [&]() {
                const std::uint32_t bits = static_cast<std::uint32_t>(thermalHeadroomBits_.load(std::memory_order_acquire));
                float h = -1.0f;
                std::memcpy(&h, &bits, sizeof(h));
                return h;
            }();
            SystemMetricsSnapshot sys = SampleSystemMetrics(
                thermalOverride_.load(std::memory_order_acquire),
                batterySaverOverride_.load(std::memory_order_acquire), headroom);
            lastCpuPercent = cpuSampler.Sample(sampleDelta);

            CapacitySample sample{};
            sample.minFps = minFps;
            sample.frameP95Ms = maxP95;
            sample.frameP99Ms = maxP99;
            sample.thermalStatus = sys.thermalStatus;
            sample.availableMemMiB = static_cast<int>(std::min<std::uint64_t>(sys.availableRamMiB, 1000000ull));
            sample.encoderOpenFailures = levelOpenFailures;
            sample.maxEncoderQueue = 0; // sin cola de encoder en el benchmark headless
            sample.networkLatencyMs = static_cast<float>(latestSimLatency);
            sample.lossPercent = latestSimLoss;
            sample.rssMiB = ReadProcessRssMiB();
            sample.tempC = sys.maxTempC;
            sample.maxThreadUsagePercent = lastCpuPercent;

            if (ps.phase == CalibrationPlanner::Phase::Measure ||
                ps.phase == CalibrationPlanner::Phase::Confirm) {
                worstMinFps = std::min(worstMinFps, minFps);
                worstP95 = std::max(worstP95, maxP95);
                worstP99 = std::max(worstP99, maxP99);
                maxObservedTempC = std::max(maxObservedTempC, sys.maxTempC);
                worstThermalStatus = std::max(worstThermalStatus, sys.thermalStatus);
                minObservedMem = std::min(minObservedMem, sample.availableMemMiB);
            }

            planner_.Observe(now, sample);
            if (now - lastThermalLogMs >= 10000) {
                lastThermalLogMs = now;
                std::ostringstream tline;
                tline << "sample_10s n=" << activeLevel
                      << " thermal=" << sys.thermalStatus
                      << " temp_c=" << sys.maxTempC
                      << " mem_mib=" << sample.availableMemMiB
                      << " rss_mib=" << sample.rssMiB
                      << " min_fps=" << minFps
                      << " p50_ms=" << maxP50
                      << " p95_ms=" << maxP95
                      << " p99_ms=" << maxP99
                      << " max_thr_pct=" << lastCpuPercent << "\n";
                thermalLog += tline.str();
            }

            {
                std::lock_guard<std::mutex> lk(mutex_);
                status_.activeGuests = activeLevel;
                status_.minFps = minFps;
                status_.frameP50Ms = maxP50;
                status_.frameP95Ms = maxP95;
                status_.frameP99Ms = maxP99;
                status_.thermalStatus = sys.thermalStatus;
                status_.maxTempC = sys.maxTempC;
                status_.availableMemMiB = sample.availableMemMiB;
                status_.rssMiB = sample.rssMiB;
                status_.cpuPercent = lastCpuPercent;
                status_.encoderOpenFailures = levelOpenFailures;
                status_.encoderCapacity = encoderCapacityMeasured;
                status_.encoderFallbackUsed = encoderFallbackUsed;
                status_.radioCapacity = radioCapacity;
                status_.simulatedLossPercent = latestSimLoss;
                status_.simulatedLatencyMs = latestSimLatency;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    teardownEmulators();
    activeSim.Stop();

    // Construir registro final de calibracion.
    if (!cancelled && !failed && measuredGuests > 0) {
        const std::string log = [&]() {
            std::string s;
            for (const auto& l : planner_.Log()) { s += l; s += "\n"; }
            return s;
        }();
        const std::string metric = LastFailedMetricFromLog(planner_.Log());
        LimitingFactor lf = !metric.empty() ? FactorFromMetric(metric) : LimitingFactor::Cpu;

        // Registrar SOLO hasta lo realmente medido y confirmado; nunca inflar a cfg.maxGuests.
        int effectiveMeasured = measuredGuests;
        if (radioCapacity > 0 && radioCapacity < effectiveMeasured) {
            effectiveMeasured = radioCapacity;
            lf = LimitingFactor::Radio;
        }
        if (!encoderFallbackUsed && encoderCapacityMeasured > 0 && encoderCapacityMeasured < effectiveMeasured) {
            effectiveMeasured = encoderCapacityMeasured;
            lf = LimitingFactor::Encoders;
        }
        record.valid = true;
        record.fingerprint = fingerprint;
        record.measuredGuests = effectiveMeasured;
        record.cpuCapacity = measuredGuests;
        record.ramCapacity = measuredGuests;
        record.thermalCapacity = measuredGuests;
        record.encoderCapacity = encoderFallbackUsed ? 0 : encoderCapacityMeasured;
        record.radioCapacity = radioCapacity > 0 ? radioCapacity : 1;
        record.limitingFactor = static_cast<int>(lf);
        record.confirmSeconds = planner_.GetConfig().confirmSec >= 0
            ? planner_.GetConfig().confirmSec : planner_.GetConfig().thresholds.confirmSec;
        record.timestampMs = WallMs();
        record.observedMinFps = (worstMinFps < 1e8f) ? worstMinFps : 0.0f;
        record.observedP95Ms = worstP95;
        record.observedMaxTempC = maxObservedTempC;
        record.observedThermalStatus = worstThermalStatus;
        record.availableEncoders = hw.avcHardwareEncoders;
        record.encoderFallbackUsed = encoderFallbackUsed;
        record.notes = cfg.notes;
        (void)worstP99; (void)minObservedMem; (void)log;
    }

    {
        std::lock_guard<std::mutex> lk(mutex_);
        status_.running = false;
        status_.finished = true;
        status_.cancelled = cancelled;
        status_.failed = failed;
        status_.done = (!cancelled && !failed && record.valid);
        status_.phase = cancelled ? "cancelled" : (failed ? "failed" : (record.valid ? "done" : "failed"));
        status_.failedMetric = failed ? failedMetric : (cancelled ? "cancelled" : status_.failedMetric);
        status_.measuredGuests = record.valid ? record.measuredGuests : 0;
        status_.recordJson = record.valid ? CalibrationToJson(record) : std::string();
        status_.elapsedMs = NowMs() - monoStart;
        status_.overallProgress01 = (cancelled || failed) ? status_.overallProgress01 : 1.0;
        status_.phaseProgress01 = (cancelled || failed) ? status_.phaseProgress01 : 1.0;
        if (status_.done) {
            status_.messageEs = "Calibracion completada: " + std::to_string(record.measuredGuests) +
                                " invitados sostenidos.";
            status_.messageEn = "Calibration complete: " + std::to_string(record.measuredGuests) +
                                " guests sustained.";
        } else if (cancelled) {
            status_.messageEs = "Calibracion cancelada.";
            status_.messageEn = "Calibration cancelled.";
        } else if (failed) {
            status_.messageEs = "Calibracion fallida (" + failedMetric + ").";
            status_.messageEn = "Calibration failed (" + failedMetric + ").";
        }
        std::string log;
        for (const auto& l : planner_.Log()) { log += l; log += "\n"; }
        log += thermalLog;
        status_.logText = log;
    }
    running_.store(false, std::memory_order_release);
}

} // namespace penguinds
