// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-12): volumen, latencia configurable y microfono Oboe.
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

private:
    struct State;
    class Callback;
    static bool OpenLocked(const std::shared_ptr<State>& state);
    static void ReconnectLoop(std::shared_ptr<State> state);
    std::shared_ptr<State> state_;
};

// Entrada de microfono del dispositivo con Oboe (para juegos DS que usan microfono).
class MicInput {
public:
    MicInput();
    ~MicInput();

    MicInput(const MicInput&) = delete;
    MicInput& operator=(const MicInput&) = delete;

    void Start();
    void Stop();
    int ReadSamples(int16_t* out, int maxSamples);

private:
    struct State;
    class Callback;
    static constexpr size_t kRingCapacity = 8192;

    std::shared_ptr<State> state_;
};
