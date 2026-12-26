// PenguinDS - benchmark de capacidad en segundo plano (fases 2-3).
// Ejecuta instancias headless reales con la ROM del usuario, sin sockets de juego ni audio
// de salida, usando la MISMA configuracion de invitado que OfflineHostSession::Start.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "penguinds/Capacity.h"
#include "penguinds/Emulator.h"
#include "penguinds/HardwareProfile.h"

namespace penguinds {

struct BenchmarkConfig {
    std::shared_ptr<const std::uint8_t[]> sharedRom; // ROM ya rellenada a potencia de 2
    std::uint32_t romSize = 0;
    std::uint64_t romHash = 0;
    std::string romName;
    std::string saveDir;              // se escribe en saveDir/mp_bench (no toca partidas reales)
    std::string dataDir;
    penguinds::Config baseEmuConfig{};
    bool delegateAudioSpu = false;
    int netProfile = kProfileDuo;
    int bitrateKbps = 1600;
    int keyframeMs = 1500;
    int videoFilter = 0;
    bool lowBandwidthRgb565 = false;
    int userMaxGuests = 7;
    int gameMaxPlayers = 8;
    int maxGuests = 7;
    // Duraciones (segundos). <0 usa los valores por defecto de CapacityThresholds (10/60/300).
    int warmupSec = -1;
    int stepSec = -1;
    int confirmSec = -1;
    // Radio simulada: ms por nivel para medir con clientes simulados (0 = usar 500).
    int radioProbeMs = -1;
    // Extras de Android (modelo, SoC, encoders AVC, estado termico).
    HardwareExtras hwExtras{};
    int thermalStatusHint = -1;
    bool batterySaver = false;
    float thermalHeadroom = -1.0f;
    std::string notes;
};

struct BenchmarkStatus {
    bool running = false;
    bool finished = false;
    bool done = false;       // calibracion completada con exito
    bool failed = false;
    bool cancelled = false;
    std::string phase;       // "idle", "warmup", "measure", "confirm", "done", "failed", "cancelled"
    int currentLevel = 0;
    int chosenLevel = 0;
    int measuredGuests = 0;
    std::string failedMetric;
    std::string messageEs;
    std::string messageEn;
    double phaseProgress01 = 0.0;
    double overallProgress01 = 0.0;
    long long elapsedMs = 0;

    // Ultima muestra del sistema (para indicador de diagnostico).
    int activeGuests = 0;
    float minFps = 0.0f;
    float frameP50Ms = 0.0f;
    float frameP95Ms = 0.0f;
    float frameP99Ms = 0.0f;
    int thermalStatus = 0;
    float maxTempC = 0.0f;
    int availableMemMiB = 0;
    int rssMiB = 0;
    float cpuPercent = 0.0f;
    int encoderOpenFailures = 0;
    int encoderCapacity = 0;
    bool encoderFallbackUsed = false;
    int radioCapacity = 0;
    float simulatedLossPercent = 0.0f;
    int simulatedLatencyMs = 0;

    std::string recordJson;  // CalibrationRecord JSON cuando done == true
    std::string logText;     // bitacora del planner
};

class BenchmarkEngine {
public:
    BenchmarkEngine();
    ~BenchmarkEngine();

    BenchmarkEngine(const BenchmarkEngine&) = delete;
    BenchmarkEngine& operator=(const BenchmarkEngine&) = delete;

    // No bloquea: lanza el benchmark en un hilo de fondo.
    bool Start(const BenchmarkConfig& config, std::string& error);
    // Solicita cancelacion y espera al hilo (no bloquea la emulacion mas de lo necesario).
    void Cancel();
    void Stop();
    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }

    // Permite a la capa Android actualizar el estado termico real durante la calibracion.
    void UpdateThermalHint(int thermalStatus, float headroom, bool batterySaver) noexcept;

    BenchmarkStatus GetStatus() const;
    std::string GetStatusJson() const;

private:
    void Worker();
    void TeardownEmulators();
    void UpdateStatusFromPlanner(std::int64_t nowMs, const CalibrationPlanner::Status& ps);
    void PushMessage(const std::string& es, const std::string& en);

    BenchmarkConfig cfg_{};
    mutable std::mutex mutex_;
    BenchmarkStatus status_{};
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<int> thermalOverride_{-1};
    std::atomic<int> thermalHeadroomBits_{0}; // float bits; 0 -> use cfg
    std::atomic<bool> batterySaverOverride_{false};
    std::thread worker_;
    CalibrationPlanner planner_;
    std::unique_ptr<Emulator> probeEmu_; // reservado (no se usa para medir)
};

// Prueba real de apertura de N encoders H.264 (Android MediaCodec) cuando hay hardware.
// Devuelve -1 si no hay encoder hardware / plataforma no Android (fallback al pipeline actual),
// o el numero de fallos de apertura (0 = todos abrieron).
int ProbeH264Encoders(int count, const std::string& codecName, int bitrateKbps,
                      int width = 256, int height = 384) noexcept;

} // namespace penguinds
