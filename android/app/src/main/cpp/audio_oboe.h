// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-25): worker de apertura/reconexion no bloqueante, ErrorCallback y respaldo AudioRecord.
#pragma once
#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <oboe/Oboe.h>

namespace penguinds { class Emulator; }

// Salida de audio con Oboe (usa AAudio u OpenSL ES segun el dispositivo).
// El callback le pide muestras a Emulator::ReadAudio() o al pull callback del cliente remoto.
class AudioOutput {
public:
    using ExternalPullCallback = std::function<void(int16_t* out, int frames)>;
    using SampleRateCallback = std::function<void(int sampleRate)>;

    AudioOutput();
    ~AudioOutput();

    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    bool Start(penguinds::Emulator* emu);
    bool StartExternal(ExternalPullCallback pullCb, int sampleRate = 48000,
                       SampleRateCallback onRateChanged = nullptr);
    void Stop();
    void SetVolume(int volumePercent);
    void SetLatencyMode(int latencyMode); // 0=Low, 1=Medium, 2=High
    void SetFastForward(bool active);
    int32_t GetXRunCount() const;
    int GetSampleRate() const noexcept;
    int GetBufferFrames() const noexcept;
    float GetEstimatedLatencyMs() const noexcept;

private:
    struct State;
    class Callback;
    static bool OpenLocked(const std::shared_ptr<State>& state);
    static void ReconnectLoop(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

// Entrada de microfono del dispositivo con Oboe + respaldo automatico Android AudioRecord.
class MicInput {
public:
    using JavaFallbackCallback = std::function<void(bool start)>;

    MicInput();
    ~MicInput();

    MicInput(const MicInput&) = delete;
    MicInput& operator=(const MicInput&) = delete;

    void SetJavaFallbackCallback(JavaFallbackCallback cb);
    void Start();
    void Stop();
    void RequestStopDelayed();
    void NotifyJavaFallbackState(bool active, int errorCode);
    void SetPermissionDenied(bool denied) noexcept;
    // 0=off, 1=opening, 2=active Oboe, 3=active AudioRecord fallback, 4=error/denied fallback
    int GetStatusCode() const noexcept;
    int GetSampleRate() const noexcept;
    void PushExternalSamples(const int16_t* samples, int count, int sampleRate);
    int ReadSamples(int16_t* out, int maxSamples);

private:
    struct State;
    class Callback;
    static constexpr size_t kRingCapacity = 16384; // potencia de 2
    static constexpr size_t kRingMask = kRingCapacity - 1;

    static void WorkerLoop(std::shared_ptr<State> state);
    static bool OpenStreamLocked(const std::shared_ptr<State>& state, bool forceOpenSles);
    static int16_t ProcessSample(State& state, int16_t raw) noexcept;
    static void UpdateDspRate(State& state, int sampleRate) noexcept;
    static void ResetDspState(State& state) noexcept;

    std::shared_ptr<State> state_;
};
