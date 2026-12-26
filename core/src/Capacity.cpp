#include "penguinds/Capacity.h"
#include "penguinds/HardwareProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace penguinds {
namespace {

std::uint64_t Fnv1a64(const void* data, std::size_t len) noexcept
{
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = 14695981039346656037ULL;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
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

std::string CsvEscape(const std::string& in)
{
    std::string out = "\"";
    for (char c : in) {
        if (c == '"') out += "\"\"";
        else if (c == '\n' || c == '\r') out.push_back(' ');
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

// --- parser JSON minimo para registros planos (sin dependencias) -----------
std::size_t FindJsonKey(const std::string& json, const std::string& key, std::size_t start = 0)
{
    const std::string needle = "\"" + key + "\"";
    std::size_t pos = json.find(needle, start);
    while (pos != std::string::npos) {
        std::size_t p = pos + needle.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\n' || json[p] == '\r')) ++p;
        if (p < json.size() && json[p] == ':') return p + 1;
        pos = json.find(needle, pos + needle.size());
    }
    return std::string::npos;
}

bool JsonReadRawToken(const std::string& json, const std::string& key, std::string& token, std::size_t start = 0)
{
    const std::size_t pos = FindJsonKey(json, key, start);
    if (pos == std::string::npos) return false;
    std::size_t p = pos;
    while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\n' || json[p] == '\r')) ++p;
    if (p >= json.size()) return false;
    if (json[p] == '"') {
        ++p;
        std::string out;
        while (p < json.size()) {
            char c = json[p++];
            if (c == '\\' && p < json.size()) {
                char e = json[p++];
                switch (e) {
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    default: out.push_back(e); break;
                }
            } else if (c == '"') {
                token = out;
                return true;
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    std::size_t e = p;
    while (e < json.size() && json[e] != ',' && json[e] != '}' && json[e] != ']' &&
           json[e] != ' ' && json[e] != '\n' && json[e] != '\r' && json[e] != '\t') {
        ++e;
    }
    token = json.substr(p, e - p);
    return !token.empty();
}

std::string JsonReadString(const std::string& json, const std::string& key, const std::string& def = {})
{
    std::string token;
    if (!JsonReadRawToken(json, key, token)) return def;
    return token;
}

bool JsonReadBool(const std::string& json, const std::string& key, bool def = false)
{
    std::string token;
    if (!JsonReadRawToken(json, key, token)) return def;
    if (token == "true" || token == "1") return true;
    if (token == "false" || token == "0") return false;
    return def;
}

long long JsonReadInt(const std::string& json, const std::string& key, long long def = 0)
{
    std::string token;
    if (!JsonReadRawToken(json, key, token)) return def;
    char* end = nullptr;
    const long long v = std::strtoll(token.c_str(), &end, 10);
    if (!end || *end != '\0') return def;
    return v;
}

std::uint64_t JsonReadUInt64(const std::string& json, const std::string& key, std::uint64_t def = 0)
{
    std::string token;
    if (!JsonReadRawToken(json, key, token)) return def;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(token.c_str(), &end, 10);
    if (!end || *end != '\0') return def;
    return static_cast<std::uint64_t>(v);
}

double JsonReadDouble(const std::string& json, const std::string& key, double def = 0.0)
{
    std::string token;
    if (!JsonReadRawToken(json, key, token)) return def;
    char* end = nullptr;
    const double v = std::strtod(token.c_str(), &end);
    if (!end || *end != '\0') return def;
    return v;
}

} // namespace

SampleEvaluation EvaluateCapacitySample(const CapacitySample& sample,
                                        const CapacityThresholds& t) noexcept
{
    SampleEvaluation out{};
    if (!std::isfinite(sample.minFps) || sample.minFps <= 0.0f ||
        !std::isfinite(sample.frameP95Ms) || sample.frameP95Ms <= 0.0f) {
        out.pass = false;
        out.failedMetric = "invalid";
        return out;
    }
    if (sample.minFps < t.minFps) {
        out.pass = false;
        out.failedMetric = "fps";
        return out;
    }
    if (sample.frameP95Ms > t.maxFrameP95Ms) {
        out.pass = false;
        out.failedMetric = "frame_p95";
        return out;
    }
    if (sample.thermalStatus >= t.maxThermalStatus + 1) { // >= 3 severe
        out.pass = false;
        out.failedMetric = "thermal";
        return out;
    }
    if (sample.availableMemMiB < t.minAvailableMemMiB) {
        out.pass = false;
        out.failedMetric = "memory";
        return out;
    }
    if (sample.encoderOpenFailures > t.maxEncoderOpenFailures) {
        out.pass = false;
        out.failedMetric = "encoder";
        return out;
    }
    return out;
}

void RomHasher::Update(const std::uint8_t* data, std::size_t len) noexcept
{
    if (!data || len == 0) return;
    // Procesa en bloques de 8 bytes para mantener bajo costo en ARM64/x86_64 incluso en ROMs de 512 MiB.
    std::size_t i = 0;
    while (i + 8 <= len) {
        std::uint64_t word = 0;
        std::memcpy(&word, data + i, 8);
        h ^= word;
        h *= 1099511628211ULL;
        h ^= h >> 32;
        i += 8;
    }
    while (i < len) {
        h ^= static_cast<std::uint64_t>(data[i]);
        h *= 1099511628211ULL;
        ++i;
    }
    total += static_cast<std::uint64_t>(len);
}

std::uint64_t RomHasher::Finish() const noexcept
{
    std::uint64_t x = h ^ (total * 0x9E3779B97F4A7C15ULL);
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    x *= 0xc4ceb9fe1a85ec53ULL;
    x ^= x >> 33;
    return x;
}

std::uint64_t ComputeRomHash(const std::uint8_t* data, std::size_t len) noexcept
{
    RomHasher hasher;
    hasher.Update(data, len);
    return hasher.Finish();
}

// ---------------------------------------------------------------------------
// CapacityFingerprint
// ---------------------------------------------------------------------------
bool CapacityFingerprint::operator==(const CapacityFingerprint& o) const noexcept
{
    return deviceModel == o.deviceModel &&
           socModel == o.socModel &&
           abi == o.abi &&
           coreVersion == o.coreVersion &&
           coreCommit == o.coreCommit &&
           kernelRelease == o.kernelRelease &&
           kernelVersion == o.kernelVersion &&
           romHash == o.romHash &&
           threadedRender == o.threadedRender &&
           depth16Bit == o.depth16Bit &&
           videoFilter == o.videoFilter &&
           frameSkipMode == o.frameSkipMode &&
           maxConsecutiveFrameSkips == o.maxConsecutiveFrameSkips &&
           delegateAudioSpu == o.delegateAudioSpu &&
           netProfile == o.netProfile &&
           bitrateKbps == o.bitrateKbps &&
           keyframeMs == o.keyframeMs &&
           adaptivePerformance == o.adaptivePerformance &&
           lowBandwidthRgb565 == o.lowBandwidthRgb565 &&
           useJit == o.useJit;
}

std::string CapacityFingerprint::CanonicalString() const
{
    std::ostringstream oss;
    oss << "model=" << deviceModel
        << "|soc=" << socModel
        << "|abi=" << abi
        << "|core_version=" << coreVersion
        << "|core_commit=" << coreCommit
        << "|kernel_release=" << kernelRelease
        << "|kernel_version=" << kernelVersion
        << "|rom_hash=" << romHash
        << "|threaded=" << threadedRender
        << "|depth16=" << depth16Bit
        << "|filter=" << videoFilter
        << "|skip_mode=" << frameSkipMode
        << "|skip_max=" << maxConsecutiveFrameSkips
        << "|delegate_audio=" << delegateAudioSpu
        << "|net_profile=" << netProfile
        << "|bitrate_kbps=" << bitrateKbps
        << "|keyframe_ms=" << keyframeMs
        << "|adaptive=" << adaptivePerformance
        << "|rgb565=" << lowBandwidthRgb565
        << "|jit=" << useJit;
    return oss.str();
}

std::uint64_t CapacityFingerprint::Hash() const noexcept
{
    const std::string canonical = CanonicalString();
    return Fnv1a64(canonical.data(), canonical.size());
}

CapacityFingerprint MakeCapacityFingerprint(
    const std::string& deviceModel, const std::string& socModel, const std::string& abi,
    const std::string& coreVersion, const std::string& coreCommit,
    const std::string& kernelRelease, const std::string& kernelVersion,
    std::uint64_t romHash, const Config& emuCfg, int videoFilter, int netProfile,
    int bitrateKbps, int keyframeMs, bool delegateAudioSpu,
    bool lowBandwidthRgb565) noexcept
{
    CapacityFingerprint fp;
    fp.deviceModel = deviceModel;
    fp.socModel = socModel;
    fp.abi = abi;
    fp.coreVersion = coreVersion;
    fp.coreCommit = coreCommit;
    fp.kernelRelease = kernelRelease;
    fp.kernelVersion = kernelVersion;
    fp.romHash = romHash;
    fp.threadedRender = emuCfg.threadedRender ? 1 : 0;
    fp.depth16Bit = emuCfg.depth16Bit ? 1 : 0;
    fp.videoFilter = videoFilter;
    fp.frameSkipMode = static_cast<int>(emuCfg.frameSkipMode);
    fp.maxConsecutiveFrameSkips = emuCfg.maxConsecutiveFrameSkips;
    fp.delegateAudioSpu = delegateAudioSpu ? 1 : 0;
    fp.netProfile = netProfile;
    fp.bitrateKbps = bitrateKbps;
    fp.keyframeMs = keyframeMs;
    fp.adaptivePerformance = emuCfg.adaptivePerformance ? 1 : 0;
    fp.lowBandwidthRgb565 = lowBandwidthRgb565 ? 1 : 0;
    fp.useJit = emuCfg.useJit ? 1 : 0;
    return fp;
}

// ---------------------------------------------------------------------------
// CalibrationPlanner
// ---------------------------------------------------------------------------
int CalibrationPlanner::WarmupMs() const noexcept
{
    const int sec = config_.warmupSec >= 0 ? config_.warmupSec : config_.thresholds.warmupSec;
    return std::max(0, sec) * 1000;
}

int CalibrationPlanner::MeasureMs() const noexcept
{
    const int step = config_.stepSec >= 0 ? config_.stepSec : config_.thresholds.stepSec;
    const int warm = config_.warmupSec >= 0 ? config_.warmupSec : config_.thresholds.warmupSec;
    return std::max(0, step - std::max(0, warm)) * 1000;
}

int CalibrationPlanner::ConfirmMs() const noexcept
{
    const int sec = config_.confirmSec >= 0 ? config_.confirmSec : config_.thresholds.confirmSec;
    return std::max(0, sec) * 1000;
}

void CalibrationPlanner::LogLine(const std::string& line)
{
    log_.push_back(line);
}

void CalibrationPlanner::Start(std::int64_t nowMs, const Config& config)
{
    config_ = config;
    config_.minGuests = std::clamp(config_.minGuests, 1, 7);
    config_.maxGuests = std::clamp(config_.maxGuests, config_.minGuests, 7);
    currentLevel_ = config_.minGuests;
    chosenLevel_ = 0;
    measuredGuests_ = 0;
    failedMetric_.clear();
    log_.clear();
    startedMs_ = nowMs;
    finishedMs_ = 0;
    completedWorkMs_ = 0;
    EnterWarmup(currentLevel_, nowMs);
    {
        std::ostringstream oss;
        oss << "calibration_start min=" << config_.minGuests << " max=" << config_.maxGuests
            << " step_ms=" << (WarmupMs() + MeasureMs()) << " confirm_ms=" << ConfirmMs();
        LogLine(oss.str());
    }
}

void CalibrationPlanner::EnterWarmup(int level, std::int64_t nowMs)
{
    currentLevel_ = level;
    phase_ = Phase::Warmup;
    phaseStartMs_ = nowMs;
    {
        std::ostringstream oss;
        oss << "level_start n=" << level << " phase=warmup";
        LogLine(oss.str());
    }
}

void CalibrationPlanner::EnterConfirm(int level, std::int64_t nowMs)
{
    chosenLevel_ = level;
    currentLevel_ = level;
    phase_ = Phase::Confirm;
    phaseStartMs_ = nowMs;
    {
        std::ostringstream oss;
        oss << "confirm_start n=" << level << " duration_ms=" << ConfirmMs();
        LogLine(oss.str());
    }
}

void CalibrationPlanner::Fail(const std::string& metric, std::int64_t nowMs)
{
    phase_ = Phase::Failed;
    failedMetric_ = metric;
    finishedMs_ = nowMs;
    {
        std::ostringstream oss;
        oss << "calibration_failed n=" << currentLevel_ << " metric=" << metric;
        LogLine(oss.str());
    }
}

void CalibrationPlanner::Cancel()
{
    if (IsFinished()) return;
    phase_ = Phase::Cancelled;
    failedMetric_ = "cancelled";
    LogLine("calibration_cancelled");
}

void CalibrationPlanner::Observe(std::int64_t nowMs, const CapacitySample& sample)
{
    if (phase_ == Phase::Idle || IsFinished()) return;
    if (nowMs < phaseStartMs_) nowMs = phaseStartMs_; // reloj monotonico defensivo

    const std::int64_t elapsed = nowMs - phaseStartMs_;
    if (phase_ == Phase::Warmup) {
        if (elapsed >= WarmupMs()) {
            completedWorkMs_ += WarmupMs();
            phase_ = Phase::Measure;
            phaseStartMs_ = nowMs;
            LogLine("level_measure n=" + std::to_string(currentLevel_));
        }
        return;
    }

    if (phase_ == Phase::Measure) {
        const SampleEvaluation eval = EvaluateCapacitySample(sample, config_.thresholds);
        if (!eval.pass) {
            completedWorkMs_ += std::min<std::int64_t>(elapsed, MeasureMs());
            {
                std::ostringstream oss;
                oss << "level_failed n=" << currentLevel_ << " metric=" << eval.failedMetric
                    << " at_ms=" << elapsed;
                LogLine(oss.str());
            }
            if (currentLevel_ > config_.minGuests) {
                EnterConfirm(currentLevel_ - 1, nowMs);
            } else {
                Fail(eval.failedMetric, nowMs);
            }
            return;
        }
        if (elapsed >= MeasureMs()) {
            completedWorkMs_ += MeasureMs();
            if (currentLevel_ >= config_.maxGuests) {
                EnterConfirm(currentLevel_, nowMs);
            } else {
                EnterWarmup(currentLevel_ + 1, nowMs);
            }
        }
        return;
    }

    if (phase_ == Phase::Confirm) {
        const SampleEvaluation eval = EvaluateCapacitySample(sample, config_.thresholds);
        if (!eval.pass) {
            completedWorkMs_ += std::min<std::int64_t>(elapsed, ConfirmMs());
            {
                std::ostringstream oss;
                oss << "confirm_failed n=" << chosenLevel_ << " metric=" << eval.failedMetric;
                LogLine(oss.str());
            }
            if (chosenLevel_ > config_.minGuests) {
                EnterConfirm(chosenLevel_ - 1, nowMs);
            } else {
                Fail(eval.failedMetric, nowMs);
            }
            return;
        }
        if (elapsed >= ConfirmMs()) {
            completedWorkMs_ += ConfirmMs();
            measuredGuests_ = chosenLevel_;
            phase_ = Phase::Done;
            finishedMs_ = nowMs;
            LogLine("calibration_done n=" + std::to_string(measuredGuests_));
        }
    }
}

CalibrationPlanner::Status CalibrationPlanner::GetStatus(std::int64_t nowMs) const
{
    Status st{};
    st.phase = phase_;
    st.currentLevel = currentLevel_;
    st.chosenLevel = chosenLevel_;
    st.measuredGuests = (phase_ == Phase::Done) ? measuredGuests_ : 0;
    st.failedMetric = failedMetric_;
    const std::int64_t endMs = IsFinished() ? (finishedMs_ > 0 ? finishedMs_ : std::max(nowMs, phaseStartMs_))
                                            : std::max(nowMs, phaseStartMs_);
    st.elapsedMs = std::max<std::int64_t>(0, endMs - startedMs_);

    auto phaseDuration = [&]() -> std::int64_t {
        switch (phase_) {
            case Phase::Warmup: return WarmupMs();
            case Phase::Measure: return MeasureMs();
            case Phase::Confirm: return ConfirmMs();
            default: return 1;
        }
    };
    const std::int64_t duration = phaseDuration();
    if (phase_ == Phase::Done || phase_ == Phase::Failed || phase_ == Phase::Cancelled) {
        st.phaseProgress01 = 1.0;
        st.overallProgress01 = 1.0;
    } else {
        const std::int64_t inPhase = std::clamp<std::int64_t>(endMs - phaseStartMs_, 0, std::max<std::int64_t>(1, duration));
        st.phaseProgress01 = duration > 0 ? static_cast<double>(inPhase) / static_cast<double>(duration) : 0.0;
        const std::int64_t stepMs = WarmupMs() + MeasureMs();
        const std::int64_t budget = static_cast<std::int64_t>(config_.maxGuests) * stepMs + ConfirmMs();
        const std::int64_t done = completedWorkMs_ + inPhase;
        st.overallProgress01 = budget > 0 ? std::clamp(static_cast<double>(done) / static_cast<double>(budget), 0.0, 1.0) : 0.0;
    }
    return st;
}

// ---------------------------------------------------------------------------
// Seleccion N_max
// ---------------------------------------------------------------------------
const char* LimitingFactorName(LimitingFactor f) noexcept
{
    switch (f) {
        case LimitingFactor::Cpu: return "cpu";
        case LimitingFactor::Ram: return "ram";
        case LimitingFactor::Encoders: return "encoders";
        case LimitingFactor::Radio: return "radio";
        case LimitingFactor::Thermal: return "thermal";
        case LimitingFactor::UserLimit: return "user_limit";
        case LimitingFactor::GameLimit: return "game_limit";
        case LimitingFactor::Uncalibrated: return "uncalibrated";
        case LimitingFactor::None: default: return "none";
    }
}

const char* LimitingFactorNameEs(LimitingFactor f) noexcept
{
    switch (f) {
        case LimitingFactor::Cpu: return "CPU";
        case LimitingFactor::Ram: return "RAM";
        case LimitingFactor::Encoders: return "codificadores";
        case LimitingFactor::Radio: return "radio";
        case LimitingFactor::Thermal: return "temperatura";
        case LimitingFactor::UserLimit: return "limite de usuario";
        case LimitingFactor::GameLimit: return "limite del juego";
        case LimitingFactor::Uncalibrated: return "calibrando";
        case LimitingFactor::None: default: return "ninguno";
    }
}

SelectionResult SelectGuestCount(const CapacityFactors& f,
                                 const CapacityThresholds& t) noexcept
{
    SelectionResult res{};
    const int userLimit = std::clamp(f.userMaxGuests, t.minGuests, t.maxGuests);
    const int gameLimit = std::clamp(f.gameMaxPlayers - 1, t.minGuests, t.maxGuests);
    res.userLimit = userLimit;
    res.gameLimit = gameLimit;

    // Encoders AVC hardware: 0 = no hay; se usa el pipeline actual como fallback explicito
    // y no se reduce N por debajo de lo que permita el resto (se informa en UI).
    const int hwEnc = std::max(0, f.encoderCapacity);
    res.encoderFallbackUsed = (hwEnc == 0);
    res.effectiveEncoderLimit = hwEnc > 0 ? hwEnc : t.maxGuests;

    int base = 1;
    LimitingFactor limiting = LimitingFactor::None;
    bool measured = false;
    if (f.calibrated) {
        const int cCpu = f.cpuCapacity;
        const int cRam = f.ramCapacity;
        const int cRadio = f.radioCapacity;
        const int cThermal = f.thermalCapacity; // 0 = no limita
        if (cCpu > 0 && cRam > 0 && cRadio > 0) {
            measured = true;
            base = cCpu;
            limiting = LimitingFactor::Cpu;
            if (cRam < base) { base = cRam; limiting = LimitingFactor::Ram; }
            if (cThermal > 0 && cThermal < base) { base = cThermal; limiting = LimitingFactor::Thermal; }
            if (hwEnc > 0 && hwEnc < base) { base = hwEnc; limiting = LimitingFactor::Encoders; }
            if (cRadio < base) { base = cRadio; limiting = LimitingFactor::Radio; }
            if (userLimit < base) { base = userLimit; limiting = LimitingFactor::UserLimit; }
            if (gameLimit < base) { base = gameLimit; limiting = LimitingFactor::GameLimit; }
            base = std::clamp(base, t.minGuests, t.maxGuests);
        }
    }

    if (!measured) {
        // Sin calibracion valida: maximo 2 invitados y estado "calibrando".
        // Nunca se presenta la heuristica como capacidad medida.
        base = std::min(2, t.maxGuests);
        limiting = LimitingFactor::Uncalibrated;
        res.measured = false;
    } else {
        res.measured = true;
        res.limiting = limiting;
    }
    if (userLimit < base) { base = userLimit; limiting = LimitingFactor::UserLimit; }
    if (gameLimit < base) { base = gameLimit; limiting = LimitingFactor::GameLimit; }
    res.guests = std::clamp(base, t.minGuests, t.maxGuests);
    res.limiting = measured ? limiting : LimitingFactor::Uncalibrated;

    // Si el usuario pide mas invitados que la capacidad medida, la UI debe pedir
    // confirmacion explicita; la seleccion automatica nunca supera lo medido.
    if (measured) {
        const int measuredPhysical = std::min({f.cpuCapacity, f.ramCapacity, f.radioCapacity,
                                               f.thermalCapacity > 0 ? f.thermalCapacity : t.maxGuests,
                                               hwEnc > 0 ? hwEnc : t.maxGuests});
        res.requiresConfirmation = f.userMaxGuests > measuredPhysical;
    }
    return res;
}

// ---------------------------------------------------------------------------
// Calibracion persistida e invalidacion por huella
// ---------------------------------------------------------------------------
bool IsCalibrationValid(const CalibrationRecord& record,
                        const CapacityFingerprint& current) noexcept
{
    return record.valid && record.measuredGuests >= 1 &&
           record.fingerprint == current;
}

std::string CalibrationInvalidationReason(const CalibrationRecord& record,
                                          const CapacityFingerprint& current)
{
    if (!record.valid) return "sin_calibracion";
    const auto& a = record.fingerprint;
    const auto& b = current;
    if (a.deviceModel != b.deviceModel) return "modelo_dispositivo";
    if (a.socModel != b.socModel) return "soc";
    if (a.abi != b.abi) return "abi";
    if (a.coreVersion != b.coreVersion || a.coreCommit != b.coreCommit) return "version_nucleo";
    if (a.kernelRelease != b.kernelRelease || a.kernelVersion != b.kernelVersion) return "kernel";
    if (a.romHash != b.romHash) return "rom";
    if (a.threadedRender != b.threadedRender) return "threaded_render";
    if (a.depth16Bit != b.depth16Bit) return "depth_16";
    if (a.videoFilter != b.videoFilter) return "filtro_video";
    if (a.frameSkipMode != b.frameSkipMode || a.maxConsecutiveFrameSkips != b.maxConsecutiveFrameSkips)
        return "frame_skip";
    if (a.delegateAudioSpu != b.delegateAudioSpu) return "audio_delegado";
    if (a.netProfile != b.netProfile || a.bitrateKbps != b.bitrateKbps || a.keyframeMs != b.keyframeMs)
        return "perfil_red";
    if (a.adaptivePerformance != b.adaptivePerformance) return "adaptive_performance";
    if (a.lowBandwidthRgb565 != b.lowBandwidthRgb565) return "rgb565";
    if (a.useJit != b.useJit) return "jit";
    return {};
}

std::string CalibrationToJson(const CalibrationRecord& r)
{
    std::ostringstream o;
    o << "{"
      << "\"version\":1,"
      << "\"valid\":" << (r.valid ? "true" : "false") << ","
      << "\"measuredGuests\":" << r.measuredGuests << ","
      << "\"cpuCapacity\":" << r.cpuCapacity << ","
      << "\"ramCapacity\":" << r.ramCapacity << ","
      << "\"encoderCapacity\":" << r.encoderCapacity << ","
      << "\"radioCapacity\":" << r.radioCapacity << ","
      << "\"thermalCapacity\":" << r.thermalCapacity << ","
      << "\"limitingFactor\":" << r.limitingFactor << ","
      << "\"confirmSeconds\":" << r.confirmSeconds << ","
      << "\"timestampMs\":" << r.timestampMs << ","
      << "\"observedMinFps\":" << r.observedMinFps << ","
      << "\"observedP95Ms\":" << r.observedP95Ms << ","
      << "\"observedMaxTempC\":" << r.observedMaxTempC << ","
      << "\"observedThermalStatus\":" << r.observedThermalStatus << ","
      << "\"availableEncoders\":" << r.availableEncoders << ","
      << "\"encoderFallbackUsed\":" << (r.encoderFallbackUsed ? "true" : "false") << ","
      << "\"notes\":\"" << JsonEscape(r.notes) << "\","
      << "\"fingerprint\":{"
      << "\"deviceModel\":\"" << JsonEscape(r.fingerprint.deviceModel) << "\","
      << "\"socModel\":\"" << JsonEscape(r.fingerprint.socModel) << "\","
      << "\"abi\":\"" << JsonEscape(r.fingerprint.abi) << "\","
      << "\"coreVersion\":\"" << JsonEscape(r.fingerprint.coreVersion) << "\","
      << "\"coreCommit\":\"" << JsonEscape(r.fingerprint.coreCommit) << "\","
      << "\"kernelRelease\":\"" << JsonEscape(r.fingerprint.kernelRelease) << "\","
      << "\"kernelVersion\":\"" << JsonEscape(r.fingerprint.kernelVersion) << "\","
      << "\"romHash\":" << r.fingerprint.romHash << ","
      << "\"threadedRender\":" << r.fingerprint.threadedRender << ","
      << "\"depth16Bit\":" << r.fingerprint.depth16Bit << ","
      << "\"videoFilter\":" << r.fingerprint.videoFilter << ","
      << "\"frameSkipMode\":" << r.fingerprint.frameSkipMode << ","
      << "\"maxConsecutiveFrameSkips\":" << r.fingerprint.maxConsecutiveFrameSkips << ","
      << "\"delegateAudioSpu\":" << r.fingerprint.delegateAudioSpu << ","
      << "\"netProfile\":" << r.fingerprint.netProfile << ","
      << "\"bitrateKbps\":" << r.fingerprint.bitrateKbps << ","
      << "\"keyframeMs\":" << r.fingerprint.keyframeMs << ","
      << "\"adaptivePerformance\":" << r.fingerprint.adaptivePerformance << ","
      << "\"lowBandwidthRgb565\":" << r.fingerprint.lowBandwidthRgb565 << ","
      << "\"useJit\":" << r.fingerprint.useJit
      << "}}";
    return o.str();
}

bool CalibrationFromJson(const std::string& json, CalibrationRecord& out)
{
    if (json.empty() || json.find('{') == std::string::npos) return false;
    if (json.find("\"valid\"") == std::string::npos &&
        json.find("\"measuredGuests\"") == std::string::npos &&
        json.find("\"fingerprint\"") == std::string::npos &&
        json.find("\"romHash\"") == std::string::npos) {
        return false;
    }
    out = CalibrationRecord{};
    out.valid = JsonReadBool(json, "valid", false);
    out.measuredGuests = static_cast<int>(JsonReadInt(json, "measuredGuests", 0));
    out.cpuCapacity = static_cast<int>(JsonReadInt(json, "cpuCapacity", 0));
    out.ramCapacity = static_cast<int>(JsonReadInt(json, "ramCapacity", 0));
    out.encoderCapacity = static_cast<int>(JsonReadInt(json, "encoderCapacity", 0));
    out.radioCapacity = static_cast<int>(JsonReadInt(json, "radioCapacity", 0));
    out.thermalCapacity = static_cast<int>(JsonReadInt(json, "thermalCapacity", 0));
    out.limitingFactor = static_cast<int>(JsonReadInt(json, "limitingFactor", 0));
    out.confirmSeconds = static_cast<int>(JsonReadInt(json, "confirmSeconds", 0));
    out.timestampMs = JsonReadInt(json, "timestampMs", 0);
    out.observedMinFps = static_cast<float>(JsonReadDouble(json, "observedMinFps", 0.0));
    out.observedP95Ms = static_cast<float>(JsonReadDouble(json, "observedP95Ms", 0.0));
    out.observedMaxTempC = static_cast<float>(JsonReadDouble(json, "observedMaxTempC", 0.0));
    out.observedThermalStatus = static_cast<int>(JsonReadInt(json, "observedThermalStatus", 0));
    out.availableEncoders = static_cast<int>(JsonReadInt(json, "availableEncoders", 0));
    out.encoderFallbackUsed = JsonReadBool(json, "encoderFallbackUsed", false);
    out.notes = JsonReadString(json, "notes", "");
    auto& fp = out.fingerprint;
    fp.deviceModel = JsonReadString(json, "deviceModel", "");
    fp.socModel = JsonReadString(json, "socModel", "");
    fp.abi = JsonReadString(json, "abi", "");
    fp.coreVersion = JsonReadString(json, "coreVersion", "");
    fp.coreCommit = JsonReadString(json, "coreCommit", "");
    fp.kernelRelease = JsonReadString(json, "kernelRelease", "");
    fp.kernelVersion = JsonReadString(json, "kernelVersion", "");
    fp.romHash = JsonReadUInt64(json, "romHash", 0);
    fp.threadedRender = static_cast<int>(JsonReadInt(json, "threadedRender", 0));
    fp.depth16Bit = static_cast<int>(JsonReadInt(json, "depth16Bit", 0));
    fp.videoFilter = static_cast<int>(JsonReadInt(json, "videoFilter", 0));
    fp.frameSkipMode = static_cast<int>(JsonReadInt(json, "frameSkipMode", 0));
    fp.maxConsecutiveFrameSkips = static_cast<int>(JsonReadInt(json, "maxConsecutiveFrameSkips", 0));
    fp.delegateAudioSpu = static_cast<int>(JsonReadInt(json, "delegateAudioSpu", 0));
    fp.netProfile = static_cast<int>(JsonReadInt(json, "netProfile", 0));
    fp.bitrateKbps = static_cast<int>(JsonReadInt(json, "bitrateKbps", 0));
    fp.keyframeMs = static_cast<int>(JsonReadInt(json, "keyframeMs", 0));
    fp.adaptivePerformance = static_cast<int>(JsonReadInt(json, "adaptivePerformance", 0));
    fp.lowBandwidthRgb565 = static_cast<int>(JsonReadInt(json, "lowBandwidthRgb565", 0));
    fp.useJit = static_cast<int>(JsonReadInt(json, "useJit", 1));
    // Un objeto sin huella no puede ser valido.
    if (fp.deviceModel.empty() && fp.abi.empty() && fp.kernelVersion.empty()) {
        out.valid = false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// SessionGovernor
// ---------------------------------------------------------------------------
const char* GovernorEventKindName(GovernorEventKind kind) noexcept
{
    switch (kind) {
        case GovernorEventKind::BitrateReduced: return "bitrate_reduced";
        case GovernorEventKind::ResolutionReduced: return "resolution_reduced";
        case GovernorEventKind::JoinsClosed: return "joins_closed";
        case GovernorEventKind::GuestDisconnected: return "guest_disconnected";
        case GovernorEventKind::ThermalSevere: return "thermal_severe";
        case GovernorEventKind::BitrateRaised: return "bitrate_raised";
        case GovernorEventKind::JoinsReopened: return "joins_reopened";
        case GovernorEventKind::None: default: return "none";
    }
}

const char* GovernorEventKindNameEs(GovernorEventKind kind) noexcept
{
    switch (kind) {
        case GovernorEventKind::BitrateReduced: return "bitrate_reducido";
        case GovernorEventKind::ResolutionReduced: return "resolucion_reducida";
        case GovernorEventKind::JoinsClosed: return "entradas_cerradas";
        case GovernorEventKind::GuestDisconnected: return "invitado_expulsado";
        case GovernorEventKind::ThermalSevere: return "termico_severo";
        case GovernorEventKind::BitrateRaised: return "bitrate_restaurado";
        case GovernorEventKind::JoinsReopened: return "entradas_abiertas";
        case GovernorEventKind::None: default: return "ninguno";
    }
}

void SessionGovernor::Configure(const GovernorConfig& config)
{
    cfg_ = config;
    cfg_.loadSteps = std::clamp(cfg_.loadSteps, 1, 4);
    cfg_.thresholds.windowSec = std::max(1, cfg_.thresholds.windowSec);
    cfg_.thresholds.slackSec = std::max(0, cfg_.thresholds.slackSec);
    cfg_.thresholds.evictCooldownSec = std::max(0, cfg_.thresholds.evictCooldownSec);
    Reset();
}

void SessionGovernor::Reset()
{
    window_.clear();
    agg_ = GovernorInput{};
    loadStage_ = 0;
    joinsClosed_ = false;
    thermalSevereActive_ = false;
    hasEvicted_ = false;
    slackSinceMs_ = 0;
    lastEvictMs_ = 0;
    lastNowMs_ = 0;
    events_.clear();
}

int SessionGovernor::BitrateKbps() const noexcept
{
    return cfg_.bitrateSteps[std::clamp(loadStage_, 0, cfg_.loadSteps - 1)];
}

int SessionGovernor::ResolutionLevel() const noexcept
{
    return cfg_.resolutionLevels[std::clamp(loadStage_, 0, cfg_.loadSteps - 1)];
}

std::int64_t SessionGovernor::SlackRemainingMs(std::int64_t nowMs) const noexcept
{
    if (slackSinceMs_ <= 0) return static_cast<std::int64_t>(cfg_.thresholds.slackSec) * 1000;
    const std::int64_t elapsed = nowMs - slackSinceMs_;
    return std::max<std::int64_t>(0, static_cast<std::int64_t>(cfg_.thresholds.slackSec) * 1000 - elapsed);
}

void SessionGovernor::UpdateAggregate()
{
    if (window_.empty()) {
        agg_ = GovernorInput{};
        return;
    }
    GovernorInput a = window_.back();
    a.encoderOpenFailures = 0;
    a.thermalHeadroom = window_.back().thermalHeadroom;
    for (const auto& s : window_) {
        a.minFps = std::min(a.minFps, s.minFps);
        a.frameP95Ms = std::max(a.frameP95Ms, s.frameP95Ms);
        a.thermalStatus = std::max(a.thermalStatus, s.thermalStatus);
        a.encoderQueue = std::max(a.encoderQueue, s.encoderQueue);
        a.encoderOpenFailures += s.encoderOpenFailures;
        a.latencyMs = std::max(a.latencyMs, s.latencyMs);
        a.lossPercent = std::max(a.lossPercent, s.lossPercent);
        a.activeGuests = std::max(a.activeGuests, s.activeGuests);
    }
    a.nowMs = window_.back().nowMs;
    a.lowestPrioritySlot = window_.back().lowestPrioritySlot;
    agg_ = a;
}

void SessionGovernor::FillSummary(GovernorEvent& ev, GovernorEventKind kind) const
{
    std::ostringstream en;
    std::ostringstream es;
    switch (kind) {
        case GovernorEventKind::BitrateReduced:
            en << "Session quality reduced: bitrate " << ev.bitrateKbps << " kbps (resolution level "
               << ev.resolutionLevel << ") because of low FPS/frame time";
            es << "Calidad de sesion reducida: bitrate " << ev.bitrateKbps << " kbps (resolucion nivel "
               << ev.resolutionLevel << ") por FPS/tiempo de frame bajos";
            break;
        case GovernorEventKind::ResolutionReduced:
            en << "Session resolution reduced to level " << ev.resolutionLevel
               << " (bitrate " << ev.bitrateKbps << " kbps)";
            es << "Resolucion de sesion reducida a nivel " << ev.resolutionLevel
               << " (bitrate " << ev.bitrateKbps << " kbps)";
            break;
        case GovernorEventKind::JoinsClosed:
            en << "New guests blocked: session under sustained load (thermal=" << ev.thermalStatus
               << ", minFPS=" << ev.minFps << ", p95=" << ev.frameP95Ms << " ms)";
            es << "Entradas de nuevos invitados cerradas: sesion sobrecargada (termico=" << ev.thermalStatus
               << ", minFPS=" << ev.minFps << ", p95=" << ev.frameP95Ms << " ms)";
            break;
        case GovernorEventKind::GuestDisconnected:
            en << "Lowest-priority guest disconnected to protect session (slot P" << (ev.guestSlot + 1)
               << ", minFPS=" << ev.minFps << ", p95=" << ev.frameP95Ms << " ms)";
            es << "Invitado de menor prioridad desconectado para proteger la sesion (slot P" << (ev.guestSlot + 1)
               << ", minFPS=" << ev.minFps << ", p95=" << ev.frameP95Ms << " ms)";
            break;
        case GovernorEventKind::ThermalSevere:
            en << "Severe thermal state (" << ev.thermalStatus
               << "): new guests blocked and load reduced (bitrate " << ev.bitrateKbps
               << " kbps, resolution level " << ev.resolutionLevel << ")";
            es << "Estado termico severo (" << ev.thermalStatus
               << "): entradas cerradas y carga reducida (bitrate " << ev.bitrateKbps
               << " kbps, resolucion nivel " << ev.resolutionLevel << ")";
            break;
        case GovernorEventKind::BitrateRaised:
            en << "Slack confirmed for 5 min: quality restored to " << ev.bitrateKbps
               << " kbps (resolution level " << ev.resolutionLevel << ")";
            es << "Holgura confirmada 5 min: calidad restaurada a " << ev.bitrateKbps
               << " kbps (resolucion nivel " << ev.resolutionLevel << ")";
            break;
        case GovernorEventKind::JoinsReopened:
            en << "Slack confirmed for 5 min: new guests accepted again";
            es << "Holgura confirmada 5 min: se aceptan nuevos invitados de nuevo";
            break;
        case GovernorEventKind::None:
        default:
            break;
    }
    ev.summary = en.str();
    ev.summaryEs = es.str();
}

GovernorEvent SessionGovernor::MakeEvent(const GovernorInput& in, GovernorEventKind kind) const
{
    GovernorEvent ev{};
    ev.timestampMs = in.nowMs;
    ev.kind = kind;
    ev.bitrateKbps = BitrateKbps();
    ev.resolutionLevel = ResolutionLevel();
    ev.acceptJoins = !joinsClosed_;
    ev.minFps = in.minFps;
    ev.frameP95Ms = in.frameP95Ms;
    ev.thermalStatus = in.thermalStatus;
    ev.encoderQueue = in.encoderQueue;
    ev.latencyMs = in.latencyMs;
    ev.lossPercent = in.lossPercent;
    ev.activeGuests = in.activeGuests;
    FillSummary(ev, kind);
    return ev;
}

void SessionGovernor::PushEvent(const GovernorEvent& ev)
{
    events_.push_back(ev);
    if (events_.size() > 4096) {
        events_.erase(events_.begin(), events_.begin() + 1024);
    }
}

std::vector<GovernorEvent> SessionGovernor::DrainEvents()
{
    std::vector<GovernorEvent> out;
    out.swap(events_);
    return out;
}

GovernorDecision SessionGovernor::GetState() const noexcept
{
    GovernorDecision d{};
    d.changed = false;
    d.degraded = loadStage_ > 0 || joinsClosed_;
    d.bitrateKbps = BitrateKbps();
    d.resolutionLevel = ResolutionLevel();
    d.acceptJoins = !joinsClosed_;
    d.loadStage = loadStage_;
    d.slackActive = slackSinceMs_ > 0;
    return d;
}

GovernorDecision SessionGovernor::Observe(const GovernorInput& input)
{
    GovernorDecision dec{};
    dec.bitrateKbps = BitrateKbps();
    dec.resolutionLevel = ResolutionLevel();
    dec.acceptJoins = !joinsClosed_;
    dec.loadStage = loadStage_;

    // Modo un jugador: el gobernador no toca nada (comportamiento intacto).
    if (input.singlePlayer) {
        dec.slackActive = slackSinceMs_ > 0;
        return dec;
    }

    lastNowMs_ = input.nowMs;
    window_.push_back(input);
    const std::size_t maxSamples = static_cast<std::size_t>(std::max(1, cfg_.thresholds.windowSec));
    while (window_.size() > maxSamples) window_.pop_front();
    UpdateAggregate();

    const GovernorInput& a = agg_;
    const auto& t = cfg_.thresholds;
    const bool severeThermal = a.thermalStatus >= t.maxThermalStatus + 1; // >=3
    const bool violation =
        !std::isfinite(a.minFps) || a.minFps < t.minFps ||
        a.frameP95Ms > t.maxFrameP95Ms ||
        a.thermalStatus >= t.maxThermalStatus || // moderate (2) degrada
        a.encoderQueue > cfg_.maxEncoderQueue ||
        a.encoderOpenFailures > 0 ||
        a.latencyMs > cfg_.maxLatencyMs ||
        a.lossPercent > cfg_.maxLossPercent;

    auto emit = [&](GovernorEventKind kind, bool disconnect, int slot) {
        GovernorEvent ev = MakeEvent(a, kind);
        ev.guestSlot = slot;
        PushEvent(ev);
        dec.changed = true;
        dec.degraded = true;
        dec.event = kind;
        dec.disconnectLowestPriority = disconnect;
        dec.disconnectSlot = slot;
    };

    if (violation) {
        slackSinceMs_ = 0;

        if (severeThermal) {
            loadStage_ = cfg_.loadSteps - 1;
            if (!thermalSevereActive_) {
                // Transicion a termico severo: cierra entradas y reduce carga de golpe.
                thermalSevereActive_ = true;
                joinsClosed_ = true;
                emit(GovernorEventKind::ThermalSevere, false, 0);
            } else if (a.activeGuests > 1 &&
                       a.nowMs - lastEvictMs_ >= static_cast<std::int64_t>(t.evictCooldownSec) * 1000) {
                // Termico severo persistente: reducir carga expulsando al de menor prioridad.
                const int victimSlot = a.lowestPrioritySlot > 0 ? a.lowestPrioritySlot : a.activeGuests;
                lastEvictMs_ = a.nowMs;
                emit(GovernorEventKind::GuestDisconnected, true, victimSlot);
            }
        } else {
            thermalSevereActive_ = false;
            if (loadStage_ < cfg_.loadSteps - 1) {
                // Paso 1: bajar bitrate/resolucion de forma escalonada.
                const int oldResolution = ResolutionLevel();
                ++loadStage_;
                dec.bitrateKbps = BitrateKbps();
                dec.resolutionLevel = ResolutionLevel();
                dec.loadStage = loadStage_;
                dec.acceptJoins = !joinsClosed_;
                emit(dec.resolutionLevel != oldResolution ? GovernorEventKind::ResolutionReduced
                                                           : GovernorEventKind::BitrateReduced,
                     false, 0);
            } else if (!joinsClosed_) {
                // Paso 2: dejar de aceptar nuevos invitados.
                joinsClosed_ = true;
                dec.acceptJoins = false;
                emit(GovernorEventKind::JoinsClosed, false, 0);
            } else if (a.activeGuests > 1 &&
                       a.nowMs - lastEvictMs_ >= static_cast<std::int64_t>(t.evictCooldownSec) * 1000) {
                // Paso 3: desconectar al invitado de menor prioridad (slot mas alto).
                const int victimSlot = a.lowestPrioritySlot > 0 ? a.lowestPrioritySlot : a.activeGuests;
                lastEvictMs_ = a.nowMs;
                hasEvicted_ = true;
                emit(GovernorEventKind::GuestDisconnected, true, victimSlot);
            }
        }
    } else {
        thermalSevereActive_ = false;
        // Sin violacion: evaluar holgura con margenes de histeresis.
        const bool slack =
            a.minFps >= cfg_.slackMinFps &&
            a.frameP95Ms <= cfg_.slackMaxP95Ms &&
            a.thermalStatus <= cfg_.slackMaxThermalStatus &&
            a.encoderQueue <= cfg_.slackMaxEncoderQueue &&
            a.encoderOpenFailures == 0 &&
            a.latencyMs <= cfg_.slackMaxLatencyMs &&
            a.lossPercent <= cfg_.slackMaxLossPercent;

        if (!slack) {
            slackSinceMs_ = 0;
        } else if (loadStage_ > 0 || joinsClosed_) {
            if (slackSinceMs_ == 0) slackSinceMs_ = a.nowMs;
            const std::int64_t needMs = static_cast<std::int64_t>(t.slackSec) * 1000;
            if (a.nowMs - slackSinceMs_ >= needMs) {
                // Subir un escalon como maximo por evento de 5 min.
                if (joinsClosed_) {
                    joinsClosed_ = false;
                    dec.acceptJoins = true;
                    emit(GovernorEventKind::JoinsReopened, false, 0);
                } else {
                    --loadStage_;
                    dec.loadStage = loadStage_;
                    dec.bitrateKbps = BitrateKbps();
                    dec.resolutionLevel = ResolutionLevel();
                    emit(GovernorEventKind::BitrateRaised, false, 0);
                }
                slackSinceMs_ = 0;
            }
        } else {
            slackSinceMs_ = 0;
        }
    }

    dec.bitrateKbps = BitrateKbps();
    dec.resolutionLevel = ResolutionLevel();
    dec.acceptJoins = !joinsClosed_;
    dec.loadStage = loadStage_;
    dec.slackActive = slackSinceMs_ > 0;
    if (dec.changed) {
        dec.degraded = (dec.event != GovernorEventKind::BitrateRaised &&
                        dec.event != GovernorEventKind::JoinsReopened);
    }
    return dec;
}

std::string GovernorEventToJsonLine(const GovernorEvent& ev)
{
    std::ostringstream o;
    o << "{"
      << "\"tsMs\":" << ev.timestampMs << ","
      << "\"kind\":\"" << GovernorEventKindName(ev.kind) << "\","
      << "\"kindEs\":\"" << GovernorEventKindNameEs(ev.kind) << "\","
      << "\"bitrateKbps\":" << ev.bitrateKbps << ","
      << "\"resolutionLevel\":" << ev.resolutionLevel << ","
      << "\"acceptJoins\":" << (ev.acceptJoins ? "true" : "false") << ","
      << "\"guestSlot\":" << ev.guestSlot << ","
      << "\"minFps\":" << ev.minFps << ","
      << "\"frameP95Ms\":" << ev.frameP95Ms << ","
      << "\"thermalStatus\":" << ev.thermalStatus << ","
      << "\"encoderQueue\":" << ev.encoderQueue << ","
      << "\"latencyMs\":" << ev.latencyMs << ","
      << "\"lossPercent\":" << ev.lossPercent << ","
      << "\"activeGuests\":" << ev.activeGuests << ","
      << "\"summary\":\"" << JsonEscape(ev.summary) << "\","
      << "\"summaryEs\":\"" << JsonEscape(ev.summaryEs) << "\""
      << "}";
    return o.str();
}

std::string GovernorEventsToJsonLines(const std::vector<GovernorEvent>& events)
{
    std::ostringstream o;
    for (const auto& e : events) {
        o << GovernorEventToJsonLine(e) << "\n";
    }
    return o.str();
}

std::string GovernorEventsCsvHeader()
{
    return "timestamp_ms,event,event_es,bitrate_kbps,resolution_level,accept_joins,guest_slot,"
           "min_fps,frame_p95_ms,thermal_status,encoder_queue,latency_ms,loss_percent,active_guests,summary\n";
}

std::string GovernorEventToCsvRow(const GovernorEvent& ev)
{
    std::ostringstream o;
    o << ev.timestampMs << ","
      << GovernorEventKindName(ev.kind) << ","
      << GovernorEventKindNameEs(ev.kind) << ","
      << ev.bitrateKbps << ","
      << ev.resolutionLevel << ","
      << (ev.acceptJoins ? 1 : 0) << ","
      << ev.guestSlot << ","
      << ev.minFps << ","
      << ev.frameP95Ms << ","
      << ev.thermalStatus << ","
      << ev.encoderQueue << ","
      << ev.latencyMs << ","
      << ev.lossPercent << ","
      << ev.activeGuests << ","
      << CsvEscape(ev.summary) << "\n";
    return o.str();
}

std::string GovernorEventsToCsv(const std::vector<GovernorEvent>& events)
{
    std::string out = GovernorEventsCsvHeader();
    for (const auto& e : events) out += GovernorEventToCsvRow(e);
    return out;
}

// ---------------------------------------------------------------------------
// Puerta del benchmark
// ---------------------------------------------------------------------------
BenchmarkGateResult CheckBenchmarkGate(const BenchmarkGateInput& in)
{
    BenchmarkGateResult r{};
    if (in.singlePlayerActive) {
        r.allowed = false;
        r.reasonCode = "single_player";
        r.reasonEs = "No se puede calibrar mientras hay una partida en curso.";
        r.reasonEn = "Calibration cannot run while a game is active.";
        return r;
    }
    if (in.calibrationAlreadyRunning) {
        r.allowed = false;
        r.reasonCode = "busy";
        r.reasonEs = "Ya hay una calibracion en curso.";
        r.reasonEn = "A calibration is already running.";
        return r;
    }
    if (in.thermalStatus >= 2) {
        r.allowed = false;
        r.reasonCode = "thermal";
        r.reasonEs = "Calibracion bloqueada: estado termico moderado o superior. Espera a que el telefono enfrie.";
        r.reasonEn = "Calibration blocked: moderate or higher thermal state. Wait for the phone to cool down.";
        return r;
    }
    if (in.batterySaver) {
        r.allowed = false;
        r.reasonCode = "battery_saver";
        r.reasonEs = "Calibracion bloqueada: ahorro de bateria activo.";
        r.reasonEn = "Calibration blocked: battery saver is active.";
        return r;
    }
    if (in.batteryPercent < 20.0f) {
        r.allowed = false;
        r.reasonCode = "low_battery";
        r.reasonEs = "Calibracion bloqueada: bateria baja. Conecta el cargador.";
        r.reasonEn = "Calibration blocked: low battery. Connect the charger.";
        return r;
    }
    r.allowed = true;
    return r;
}

std::string FormatHardwareCsvHeader()
{
    return "device_model,soc_model,abi,core_version,core_commit,is64,jit,total_cores,fast_cores,little_cores,max_freq_khz,"
           "cpu_capacity_per_core,total_ram_mib,available_ram_mib,thermal_status,max_temp_c,"
           "battery_saver,thermal_headroom,avc_hw_encoders,avc_hw_decoders,avc_encoders,avc_decoders,"
           "avc_enc_max_instances,avc_dec_max_instances,avc_dec_low_latency,"
           "gles3,gpu_renderer,estimated_guests,recommendation_source\n";
}

std::string FormatHardwareCsvRow(const HardwareInfo& info)
{
    std::ostringstream caps;
    for (int i = 0; i < info.coreCapacityCount; ++i) {
        if (i > 0) caps << "|";
        caps << info.coreCapacity[i];
    }
    std::ostringstream o;
    o << CsvEscape(info.deviceModel) << ","
      << CsvEscape(info.socModel) << ","
      << CsvEscape(info.abi) << ","
      << CsvEscape(info.coreVersion) << ","
      << CsvEscape(info.coreCommit) << ","
      << (info.is64Bit ? 1 : 0) << ","
      << (info.jitAvailable ? 1 : 0) << ","
      << info.totalCores << ","
      << info.fastCores << ","
      << info.littleCores << ","
      << info.maxFreqKhz << ","
      << CsvEscape(caps.str()) << ","
      << info.totalRamMiB << ","
      << info.availableRamMiB << ","
      << info.thermalStatus << ","
      << info.maxTempC << ","
      << (info.batterySaver ? 1 : 0) << ","
      << info.thermalHeadroom << ","
      << info.avcHardwareEncoders << ","
      << info.avcHardwareDecoders << ","
      << info.avcEncoders << ","
      << info.avcDecoders << ","
      << info.avcEncoderMaxInstances << ","
      << info.avcDecoderMaxInstances << ","
      << (info.avcDecoderLowLatency ? 1 : 0) << ","
      << (info.gles3Available ? 1 : 0) << ","
      << CsvEscape(info.gpuRenderer) << ","
      << info.recommendedMaxGuests << ","
      << "estimated\n";
    return o.str();
}

} // namespace penguinds
