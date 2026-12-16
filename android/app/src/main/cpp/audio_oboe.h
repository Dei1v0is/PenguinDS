// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-12): volumen, latencia configurable y microfono Oboe.
#pragma once
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <oboe/Oboe.h>

namespace penguinds { class Emulator; }

// Salida de audio con Oboe (usa AAudio u OpenSL ES segun el dispositivo).
// El callback le pide muestras a Emulator::ReadAudio().
class AudioOutput {
public:
    AudioOutput() = default;
    ~AudioOutput() { Stop(); }

    bool Start(penguinds::Emulator* emu);
    void Stop();
    void SetVolume(int volumePercent);
    void SetLatencyMode(int latencyMode); // 0=Low, 1=Medium, 2=High
    void SetFastForward(bool active);

private:
    class Callback;
    bool Open();

    std::mutex mutex_;
    std::atomic<penguinds::Emulator*> emu_{nullptr};
    std::atomic<int> volumeScaleQ12_{4096};
    std::atomic<bool> fastForward_{false};
    int latencyMode_ = 0;
    std::shared_ptr<oboe::AudioStream> stream_;
    std::shared_ptr<Callback> callback_;
    friend class Callback;
};

// Entrada de microfono del dispositivo con Oboe (para juegos DS que usan microfono).
class MicInput {
public:
    MicInput() = default;
    ~MicInput() { Stop(); }

    void Start();
    void Stop();
    int ReadSamples(int16_t* out, int maxSamples);

private:
    class Callback;
    static constexpr size_t kRingCapacity = 8192;

    std::mutex mutex_;
    std::shared_ptr<oboe::AudioStream> stream_;
    std::shared_ptr<Callback> callback_;
    std::array<int16_t, kRingCapacity> ring_{};
    std::atomic<size_t> writePos_{0};
    std::atomic<size_t> readPos_{0};
    friend class Callback;
};
