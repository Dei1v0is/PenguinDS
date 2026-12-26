// PenguinDS - sistema de capacidad medida por hardware (fases 1-7).
// Logica portable y determinista: huella de calibracion, escalera de benchmark,
// seleccion de N_max, gobernador de sesion con histeresis y persistencia de eventos.
// No depende de Android; se prueba en PC con pruebas unitarias C++.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "penguinds/Emulator.h"
#include "penguinds/OfflineProtocol.h"

namespace penguinds {

// ---------------------------------------------------------------------------
// Umbrales unicos (compartidos por benchmark, seleccion y gobernador)
// ---------------------------------------------------------------------------
struct CapacityThresholds {
    float minFps = 55.0f;                 // FPS minimo por instancia
    float maxFrameP95Ms = 18.0f;          // p95 de frame en ms
    int maxThermalStatus = 2;             // 0..2 permitido; >=3 (severe) falla
    int minAvailableMemMiB = 300;         // RAM disponible minima
    int maxEncoderOpenFailures = 0;       // todos los encoders deben abrir
    int warmupSec = 10;                   // primeros 10 s descartados
    int stepSec = 60;                     // duracion de cada escalon N
    int confirmSec = 300;                 // confirmacion de N elegido (5 min)
    int minGuests = 1;
    int maxGuests = 7;
    int windowSec = 10;                   // ventana movil del gobernador (1 muestra/s)
    int slackSec = 300;                   // 5 min de holgura para subir de nuevo
    int evictCooldownSec = 5;             // separacion minima entre expulsiones
};

struct CapacitySample {
    float minFps = 60.0f;                 // minimo entre todas las instancias activas
    float frameP95Ms = 16.0f;
    float frameP99Ms = 17.0f;
    int thermalStatus = 0;
    int availableMemMiB = 4096;
    int encoderOpenFailures = 0;
    int maxEncoderQueue = 0;
    float networkLatencyMs = 0.0f;
    float lossPercent = 0.0f;
    int rssMiB = 0;
    float tempC = 0.0f;
    float maxThreadUsagePercent = 0.0f;
};

struct SampleEvaluation {
    bool pass = true;
    std::string failedMetric; // "fps", "frame_p95", "thermal", "memory", "encoder", "invalid"
};

SampleEvaluation EvaluateCapacitySample(const CapacitySample& sample,
                                        const CapacityThresholds& thresholds = {}) noexcept;

// ---------------------------------------------------------------------------
// Huella de calibracion: cualquier cambio invalida y obliga a recalibrar
// ---------------------------------------------------------------------------
struct CapacityFingerprint {
    std::string deviceModel;
    std::string socModel;
    std::string abi;
    std::string coreVersion;              // version de PenguinDS (p.ej. "0.1.6")
    std::string coreCommit;               // commit git corto del nucleo (p.ej. "3022430")
    std::string kernelRelease;            // /proc/sys/kernel/osrelease
    std::string kernelVersion;            // /proc/version (incluye build del OS)
    std::uint64_t romHash = 0;            // hash real de la ROM completa, nunca el nombre
    int threadedRender = 1;
    int depth16Bit = 0;
    int videoFilter = 0;                  // 0=linear, 1=nearest
    int frameSkipMode = 0;
    int maxConsecutiveFrameSkips = 0;
    int delegateAudioSpu = 0;
    int netProfile = 0;
    int bitrateKbps = 0;
    int keyframeMs = 0;
    int adaptivePerformance = 0;
    int lowBandwidthRgb565 = 0;
    int useJit = 1;

    bool operator==(const CapacityFingerprint& o) const noexcept;
    bool operator!=(const CapacityFingerprint& o) const noexcept { return !(*this == o); }
    std::string CanonicalString() const;
    std::uint64_t Hash() const noexcept;
};

// Construye la huella a partir del perfil de hardware y la configuracion efectiva.
CapacityFingerprint MakeCapacityFingerprint(
    const std::string& deviceModel, const std::string& socModel, const std::string& abi,
    const std::string& coreVersion, const std::string& coreCommit,
    const std::string& kernelRelease, const std::string& kernelVersion,
    std::uint64_t romHash, const Config& emuCfg, int videoFilter, int netProfile,
    int bitrateKbps, int keyframeMs, bool delegateAudioSpu,
    bool lowBandwidthRgb565 = false) noexcept;

// Hash streaming rapido (FNV-1a 64 bits con mezcla de longitud) compartido por
// PrepareSharedRom y capacityRomHash(fd), para detectar cambios en cualquier byte de la ROM.
struct RomHasher {
    std::uint64_t h = 14695981039346656037ULL;
    std::uint64_t total = 0;
    void Update(const std::uint8_t* data, std::size_t len) noexcept;
    std::uint64_t Finish() const noexcept;
};
std::uint64_t ComputeRomHash(const std::uint8_t* data, std::size_t len) noexcept;

// ---------------------------------------------------------------------------
// Escalera de calibracion: N=1,2,3... 60 s (descarta 10 s), primer fallo para,
// luego confirma N durante 5 min. Si la confirmacion falla baja un escalon.
// ---------------------------------------------------------------------------
class CalibrationPlanner {
public:
    enum class Phase { Idle, Warmup, Measure, Confirm, Done, Failed, Cancelled };
    struct Config {
        CapacityThresholds thresholds{};
        int maxGuests = 7;
        int minGuests = 1;
        // Solo para pruebas: sobrescribir duraciones.
        int warmupSec = -1;
        int stepSec = -1;
        int confirmSec = -1;
    };
    struct Status {
        Phase phase = Phase::Idle;
        int currentLevel = 0;       // N que se esta midiendo/confirmando
        int chosenLevel = 0;        // N candidato en confirmacion / resultado
        int measuredGuests = 0;     // valido en Done
        std::string failedMetric;
        double phaseProgress01 = 0.0;
        double overallProgress01 = 0.0;
        std::int64_t elapsedMs = 0;
    };

    void Start(std::int64_t nowMs, const Config& config);
    void Cancel();
    void Observe(std::int64_t nowMs, const CapacitySample& sample);
    Status GetStatus(std::int64_t nowMs) const;
    bool IsFinished() const noexcept {
        return phase_ == Phase::Done || phase_ == Phase::Failed || phase_ == Phase::Cancelled;
    }
    const std::vector<std::string>& Log() const noexcept { return log_; }
    const Config& GetConfig() const noexcept { return config_; }

private:
    void EnterWarmup(int level, std::int64_t nowMs);
    void EnterConfirm(int level, std::int64_t nowMs);
    void Fail(const std::string& metric, std::int64_t nowMs);
    void LogLine(const std::string& line);
    int WarmupMs() const noexcept;
    int MeasureMs() const noexcept;
    int ConfirmMs() const noexcept;

    Config config_{};
    Phase phase_ = Phase::Idle;
    int currentLevel_ = 0;
    int chosenLevel_ = 0;
    int measuredGuests_ = 0;
    std::int64_t startedMs_ = 0;
    std::int64_t phaseStartMs_ = 0;
    std::int64_t completedWorkMs_ = 0;
    std::int64_t finishedMs_ = 0;
    std::string failedMetric_;
    std::vector<std::string> log_;
};

// ---------------------------------------------------------------------------
// Seleccion de N_max: min(capacidades medidas, encoders, radio, usuario, juego)
// Sin calibracion: max 2 invitados y estado "calibrando" (nunca heuristica medida).
// ---------------------------------------------------------------------------
enum class LimitingFactor {
    None = 0,
    Cpu,
    Ram,
    Encoders,
    Radio,
    Thermal,
    UserLimit,
    GameLimit,
    Uncalibrated,
};

const char* LimitingFactorName(LimitingFactor f) noexcept;
const char* LimitingFactorNameEs(LimitingFactor f) noexcept;

struct CapacityFactors {
    bool calibrated = false;
    int cpuCapacity = 0;        // invitados que sostiene la CPU (medido)
    int ramCapacity = 0;        // invitados en RAM (medido)
    int encoderCapacity = 0;    // encoders hardware AVC disponibles (0 = ninguno => fallback)
    int radioCapacity = 0;      // invitados que sostiene la radio medidos con N clientes simulados
    int thermalCapacity = 0;    // invitados sostenibles termicamente (0 = no limita)
    int userMaxGuests = 7;      // maximo configurado por el usuario (1..7)
    int gameMaxPlayers = 8;     // limite del juego, incluye Host (2..8)
    bool encoderFallbackUsed = false; // 0 encoders => pipeline actual como fallback
};

struct SelectionResult {
    int guests = 1;
    LimitingFactor limiting = LimitingFactor::Uncalibrated;
    bool measured = false;      // true solo con calibracion valida
    int userLimit = 7;
    int gameLimit = 7;
    int effectiveEncoderLimit = 1;
    bool encoderFallbackUsed = false; // sin encoder AVC hardware: pipeline actual
    bool requiresConfirmation = false; // usuario pidio mas invitados que la capacidad medida
};

SelectionResult SelectGuestCount(const CapacityFactors& factors,
                                 const CapacityThresholds& thresholds = {}) noexcept;

// ---------------------------------------------------------------------------
// Registro de calibracion persistido y validacion por huella
// ---------------------------------------------------------------------------
struct CalibrationRecord {
    bool valid = false;
    CapacityFingerprint fingerprint{};
    int measuredGuests = 0;
    int cpuCapacity = 0;
    int ramCapacity = 0;
    int encoderCapacity = 0;
    int radioCapacity = 0;
    int thermalCapacity = 0;
    int limitingFactor = 0;     // LimitingFactor
    int confirmSeconds = 0;
    std::int64_t timestampMs = 0;
    float observedMinFps = 0.0f;
    float observedP95Ms = 0.0f;
    float observedMaxTempC = 0.0f;
    int observedThermalStatus = 0;
    int availableEncoders = 0;
    bool encoderFallbackUsed = false;
    std::string notes;
};

bool IsCalibrationValid(const CalibrationRecord& record,
                        const CapacityFingerprint& current) noexcept;
std::string CalibrationInvalidationReason(const CalibrationRecord& record,
                                          const CapacityFingerprint& current);

std::string CalibrationToJson(const CalibrationRecord& record);
bool CalibrationFromJson(const std::string& json, CalibrationRecord& out);

// ---------------------------------------------------------------------------
// Gobernador de sesion multijugador (1 muestra/s, ventana movil)
// Orden: bajar bitrate/resolucion -> cerrar entradas -> expulsar menor prioridad.
// Histeresis: solo sube tras 5 min continuos de holgura. Nunca degrada en silencio.
// ---------------------------------------------------------------------------
enum class GovernorEventKind {
    None = 0,
    BitrateReduced,
    ResolutionReduced,
    JoinsClosed,
    GuestDisconnected,
    ThermalSevere,
    BitrateRaised,
    JoinsReopened,
};

const char* GovernorEventKindName(GovernorEventKind kind) noexcept;
const char* GovernorEventKindNameEs(GovernorEventKind kind) noexcept;

struct GovernorConfig {
    CapacityThresholds thresholds{};
    int bitrateSteps[4] = {2500, 1600, 1100, 800}; // kbps; indice = carga
    int resolutionLevels[4] = {0, 1, 1, 2};         // 0=256x384, 1/2 reduccion H.264
    int loadSteps = 4;
    float maxLatencyMs = 150.0f;
    float maxLossPercent = 5.0f;
    int maxEncoderQueue = 4;
    // Margenes de holgura para considerar "slack" antes de recuperar.
    float slackMinFps = 57.0f;
    float slackMaxP95Ms = 16.0f;
    int slackMaxThermalStatus = 1;
    float slackMaxLatencyMs = 100.0f;
    float slackMaxLossPercent = 1.0f;
    int slackMaxEncoderQueue = 1;
};

struct GovernorInput {
    std::int64_t nowMs = 0;
    float minFps = 60.0f;
    float frameP95Ms = 16.0f;
    int thermalStatus = 0;
    float thermalHeadroom = -1.0f; // <0 = no disponible
    int encoderQueue = 0;
    int encoderOpenFailures = 0;
    float latencyMs = 0.0f;
    float lossPercent = 0.0f;
    int activeGuests = 0;
    int lowestPrioritySlot = 0; // slot (1..7) del invitado de menor prioridad; 0 = desconocido
    bool singlePlayer = false;
};

struct GovernorEvent {
    std::int64_t timestampMs = 0;
    GovernorEventKind kind = GovernorEventKind::None;
    std::string summary;       // ingles, para log
    std::string summaryEs;     // espanol, para log/UI
    int bitrateKbps = 0;
    int resolutionLevel = 0;
    bool acceptJoins = true;
    int guestSlot = 0;         // 1..7 si aplica
    float minFps = 0.0f;
    float frameP95Ms = 0.0f;
    int thermalStatus = 0;
    int encoderQueue = 0;
    float latencyMs = 0.0f;
    float lossPercent = 0.0f;
    int activeGuests = 0;
};

struct GovernorDecision {
    bool changed = false;
    bool degraded = false;
    GovernorEventKind event = GovernorEventKind::None;
    int bitrateKbps = 2500;
    int resolutionLevel = 0;
    bool acceptJoins = true;
    bool disconnectLowestPriority = false;
    int disconnectSlot = 0;
    bool slackActive = false;
    int loadStage = 0;
};

class SessionGovernor {
public:
    void Configure(const GovernorConfig& config);
    void Reset();

    GovernorDecision Observe(const GovernorInput& input);
    GovernorDecision GetState() const noexcept;

    int LoadStage() const noexcept { return loadStage_; }
    int BitrateKbps() const noexcept;
    int ResolutionLevel() const noexcept;
    bool AcceptsJoins() const noexcept { return !joinsClosed_; }
    std::int64_t SlackRemainingMs(std::int64_t nowMs) const noexcept;

    std::vector<GovernorEvent> DrainEvents();
    std::size_t EventCount() const noexcept { return events_.size(); }
    const std::vector<GovernorEvent>& Events() const noexcept { return events_; }

private:
    void PushEvent(const GovernorEvent& ev);
    GovernorEvent MakeEvent(const GovernorInput& in, GovernorEventKind kind) const;
    void FillSummary(GovernorEvent& ev, GovernorEventKind kind) const;
    void UpdateAggregate();

    GovernorConfig cfg_{};
    std::deque<GovernorInput> window_;
    GovernorInput agg_{};
    int loadStage_ = 0;      // 0..loadSteps-1 reduccion de bitrate/resolucion
    bool joinsClosed_ = false;
    bool thermalSevereActive_ = false;
    bool hasEvicted_ = false;
    std::int64_t slackSinceMs_ = 0;
    std::int64_t lastEvictMs_ = 0;
    std::int64_t lastNowMs_ = 0;
    std::vector<GovernorEvent> events_;
};

std::string GovernorEventToJsonLine(const GovernorEvent& ev);
std::string GovernorEventsToJsonLines(const std::vector<GovernorEvent>& events);
std::string GovernorEventsCsvHeader();
std::string GovernorEventToCsvRow(const GovernorEvent& ev);
std::string GovernorEventsToCsv(const std::vector<GovernorEvent>& events);

// ---------------------------------------------------------------------------
// Puerta de inicio de benchmark (no bloquea emulacion/UI)
// ---------------------------------------------------------------------------
struct BenchmarkGateInput {
    bool charging = true;
    float batteryPercent = 100.0f;
    bool batterySaver = false;
    int thermalStatus = 0;
    bool singlePlayerActive = false;
    bool calibrationAlreadyRunning = false;
};

struct BenchmarkGateResult {
    bool allowed = true;
    std::string reasonCode;   // "low_battery", "battery_saver", "thermal", "single_player", "busy"
    std::string reasonEs;
    std::string reasonEn;
};

BenchmarkGateResult CheckBenchmarkGate(const BenchmarkGateInput& input);

// Formato de diagnostico CSV (hardware) para exportacion.
std::string FormatHardwareCsvHeader();
std::string FormatHardwareCsvRow(const struct HardwareInfo& info);

} // namespace penguinds
