// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-17): reconexion segura de audio sin hilos detached.
#include "audio_oboe.h"

#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <thread>

#include "penguinds/Emulator.h"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-audio", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS-audio", __VA_ARGS__)

// El callback de Oboe solo conserva un weak_ptr a este estado, nunca un puntero
// crudo a AudioOutput: asi una llamada tardia de Oboe tras Stop()/destruccion no
// puede desreferenciar memoria liberada.
struct AudioOutput::State {
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<penguinds::Emulator*> emu{nullptr};
    std::atomic<bool> useExternal{false};
    ExternalPullCallback externalPull;
    SampleRateCallback externalRateCb;
    int externalSampleRate = 48000;
    std::atomic<int> volumeScaleQ12{4096};
    std::atomic<bool> fastForward{false};
    int latencyMode = 0;
    bool active = false;
    bool stopWorker = false;
    bool reconnectRequested = false;
    std::shared_ptr<oboe::AudioStream> stream;
    std::shared_ptr<Callback> callback;
    std::thread worker;
};

class AudioOutput::Callback : public oboe::AudioStreamDataCallback,
                              public oboe::AudioStreamErrorCallback {
public:
    explicit Callback(std::weak_ptr<State> state) : state_(std::move(state)) {}

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream* stream, void* audioData,
                                          int32_t numFrames) override {
        auto* out = static_cast<int16_t*>(audioData);
        if (!out || numFrames <= 0) return oboe::DataCallbackResult::Continue;
        const auto state = state_.lock();
        if (!state) {
            std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
            return oboe::DataCallbackResult::Continue;
        }

        penguinds::Emulator* emu = state->emu.load(std::memory_order_acquire);
        const bool isExternal = state->useExternal.load(std::memory_order_acquire);
        if (emu || isExternal) {
            // En avance rapido se silencia la salida sin consumir el anillo del SPU:
            // asi el audio no se entrecorta ni se vacia a destiempo al volver a velocidad normal.
            if (state->fastForward.load(std::memory_order_acquire)) {
                std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
                return oboe::DataCallbackResult::Continue;
            }
            if (emu) {
                emu->ReadAudio(out, numFrames);
            } else {
                std::unique_lock<std::mutex> lk(state->mutex, std::try_to_lock);
                if (lk.owns_lock() && state->externalPull) {
                    state->externalPull(out, numFrames);
                } else {
                    std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
                }
            }
            const int scale = state->volumeScaleQ12.load(std::memory_order_relaxed);
            if (scale <= 0) {
                std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
            } else if (scale < 4096) {
                const int total = numFrames * 2;
                for (int i = 0; i < total; ++i) {
                    out[i] = static_cast<int16_t>((static_cast<int32_t>(out[i]) * scale) >> 12);
                }
            }
        } else {
            std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
        }
        return oboe::DataCallbackResult::Continue;
    }

    // Auriculares desconectados, cambio de ruta, etc.: pedimos al hilo de
    // reconexion (propiedad de AudioOutput) que reabra el stream.
    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        LOGE("Audio error: %s", oboe::convertToText(error));
        const auto state = state_.lock();
        if (!state) return;
        {
            std::lock_guard<std::mutex> lk(state->mutex);
            if (!state->active || (!state->emu.load(std::memory_order_acquire) &&
                                   !state->useExternal.load(std::memory_order_acquire))) return;
            state->reconnectRequested = true;
        }
        state->cv.notify_one();
    }

private:
    std::weak_ptr<State> state_;
};

AudioOutput::AudioOutput()
    : state_(std::make_shared<State>()) {}

AudioOutput::~AudioOutput() {
    Stop();
}

bool AudioOutput::OpenLocked(const std::shared_ptr<State>& state) {
    // (se llama con state->mutex tomado)
    if (!state->callback) {
        state->callback = std::make_shared<Callback>(state);
    }

    const bool isExternal = state->useExternal.load(std::memory_order_acquire);
    const oboe::PerformanceMode perfMode = (state->latencyMode == 2 || (isExternal && state->latencyMode >= 1))
        ? oboe::PerformanceMode::None
        : oboe::PerformanceMode::LowLatency;
    // Clientes LAN reciben bloques por Wi-Fi (20 ms): dar mayor margen evita underruns/chasquidos.
    const int burstMultiplier = isExternal
        ? ((state->latencyMode == 0) ? 4 : ((state->latencyMode == 1) ? 5 : 7))
        : ((state->latencyMode == 0) ? 3 : ((state->latencyMode == 1) ? 4 : 6));
    const int32_t requestedRate = (isExternal && state->externalSampleRate > 0)
        ? state->externalSampleRate
        : oboe::kUnspecified;

    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Output)
        ->setPerformanceMode(perfMode)
        ->setSharingMode(oboe::SharingMode::Shared)
        ->setFormat(oboe::AudioFormat::I16)
        ->setChannelCount(oboe::ChannelCount::Stereo)
        // En local se usa la frecuencia nativa para evitar SRC extra; en Thin-Client LAN se solicita
        // 48 kHz (tasa de los paquetes ADPCM del Host) y se notifica la tasa real para remuestreo.
        ->setSampleRate(requestedRate)
        ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Medium)
        ->setUsage(oboe::Usage::Game)
        ->setDataCallback(state->callback)
        ->setErrorCallback(state->callback);

    oboe::Result r = b.openStream(state->stream);
    if (r != oboe::Result::OK) {
        LOGE("openStream fallo: %s", oboe::convertToText(r));
        state->stream.reset();
        if (auto* emu = state->emu.load(std::memory_order_acquire)) emu->SetAudioActive(false, 1024);
        return false;
    }

    const int32_t burst = state->stream->getFramesPerBurst();
    const int32_t capacity = state->stream->getBufferCapacityInFrames();
    if (burst > 0) {
        int32_t desired = burst * burstMultiplier;
        if (isExternal) {
            desired = std::max(desired, 1024);
        }
        if (capacity > 0) {
            desired = std::min(desired, capacity);
            desired = std::max(desired, std::min(burst * 2, capacity));
        }
        state->stream->setBufferSizeInFrames(desired);
    }

    r = state->stream->requestStart();
    if (r != oboe::Result::OK) {
        LOGE("requestStart fallo: %s", oboe::convertToText(r));
        state->stream->close();
        state->stream.reset();
        if (auto* emu = state->emu.load(std::memory_order_acquire)) emu->SetAudioActive(false, 1024);
        return false;
    }

    const int32_t actualRate = state->stream->getSampleRate();
    const int32_t bufFrames = state->stream->getBufferSizeInFrames();
    const bool xrunOk = state->stream->isXRunCountSupported();
    const char* apiName = (state->stream->getAudioApi() == oboe::AudioApi::AAudio) ? "AAudio" : "OpenSLES";
    const char* perfName = (state->stream->getPerformanceMode() == oboe::PerformanceMode::LowLatency)
        ? "LowLatency" : "Normal";
    LOGI("Audio OK: api=%s | mode=%s | %d Hz | burst=%d | buf=%d | cap=%d (mult=%d, xrun=%d)",
         apiName, perfName, actualRate, burst, bufFrames, capacity, burstMultiplier, xrunOk ? 1 : 0);

    if (auto* emu = state->emu.load(std::memory_order_acquire)) {
        emu->SetAudioXRunCount(xrunOk ? 0 : -1);
        if (actualRate >= 16000 && actualRate <= 96000) {
            emu->SetAudioSampleRate(actualRate);
        }
        emu->SetAudioActive(true, bufFrames > 0 ? bufFrames : 1024);
    } else if (isExternal && state->externalRateCb && actualRate >= 16000 && actualRate <= 96000) {
        state->externalRateCb(actualRate);
    }
    return true;
}

void AudioOutput::ReconnectLoop(std::shared_ptr<State> state) {
    using namespace std::chrono;
    constexpr auto kRetryDelay = milliseconds(500);

    for (;;) {
        std::shared_ptr<oboe::AudioStream> oldStream;
        bool needOpen = false;
        {
            std::unique_lock<std::mutex> lk(state->mutex);
            for (;;) {
                if (state->stopWorker) return;
                if (state->reconnectRequested) {
                    state->reconnectRequested = false;
                    if (!state->active || (!state->emu.load(std::memory_order_acquire) &&
                                           !state->useExternal.load(std::memory_order_acquire))) continue;
                    oldStream = std::move(state->stream);
                    needOpen = true;
                    break;
                }
                // Tambien reintenta si una apertura anterior fallo y no hay stream.
                if (state->active && (state->emu.load(std::memory_order_acquire) ||
                                      state->useExternal.load(std::memory_order_acquire)) && !state->stream) {
                    needOpen = true;
                    break;
                }
                state->cv.wait(lk);
            }
        }
        if (oldStream) {
            oldStream->stop();
            oldStream->close();
            oldStream.reset();
        }

        bool opened = false;
        bool skipAttempt = false;
        {
            std::lock_guard<std::mutex> lk(state->mutex);
            if (state->stopWorker || !state->active ||
                (!state->emu.load(std::memory_order_acquire) &&
                 !state->useExternal.load(std::memory_order_acquire))) {
                skipAttempt = true;
            } else if (state->stream) {
                opened = true;
            } else if (needOpen) {
                opened = OpenLocked(state);
            }
        }
        if (skipAttempt || opened) continue;

        // La tarjeta de audio puede tardar en quedar disponible tras un cambio de
        // ruta o de auriculares: esperamos un poco y reintentamos solos.
        std::unique_lock<std::mutex> lk(state->mutex);
        state->cv.wait_for(lk, kRetryDelay, [&state] {
            return state->stopWorker || state->reconnectRequested;
        });
    }
}

void AudioOutput::SetVolume(int volumePercent) {
    const int clamped = std::clamp(volumePercent, 0, 100);
    state_->volumeScaleQ12.store((clamped * 4096) / 100, std::memory_order_relaxed);
}

void AudioOutput::SetFastForward(bool active) {
    state_->fastForward.store(active, std::memory_order_release);
}

int32_t AudioOutput::GetXRunCount() const {
    auto state = state_;
    std::lock_guard<std::mutex> lk(state->mutex);
    if (!state->stream || !state->stream->isXRunCountSupported()) return -1;
    const auto xr = state->stream->getXRunCount();
    return (xr.error() == oboe::Result::OK) ? xr.value() : -1;
}

void AudioOutput::SetLatencyMode(int latencyMode) {
    const int normalized = std::clamp(latencyMode, 0, 2);
    auto state = state_;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        if (state->latencyMode == normalized) return;
        state->latencyMode = normalized;
        if (!state->active || (!state->emu.load(std::memory_order_acquire) &&
                               !state->useExternal.load(std::memory_order_acquire))) return;
        // El hilo de reconexion cierra el stream actual y lo reabre con la nueva
        // latencia; asi no compite con el por abrir dos streams a la vez.
        state->reconnectRequested = true;
        notify = true;
    }
    if (notify) state->cv.notify_one();
}

bool AudioOutput::Start(penguinds::Emulator* emu) {
    auto state = state_;
    std::lock_guard<std::mutex> lk(state->mutex);
    state->useExternal.store(false, std::memory_order_release);
    state->externalPull = nullptr;
    state->externalRateCb = nullptr;
    state->emu.store(emu, std::memory_order_release);
    state->active = emu != nullptr;
    if (!state->active) return false;
    if (!state->worker.joinable()) {
        state->stopWorker = false;
        state->reconnectRequested = false;
        try {
            state->worker = std::thread([state] { ReconnectLoop(state); });
        } catch (...) {
            LOGE("No se pudo crear el hilo de reconexion de audio");
            state->stopWorker = true;
        }
    }
    if (state->stream) return true;
    return OpenLocked(state);
}

bool AudioOutput::StartExternal(ExternalPullCallback pullCb, int sampleRate,
                                SampleRateCallback onRateChanged) {
    auto state = state_;
    std::lock_guard<std::mutex> lk(state->mutex);
    state->emu.store(nullptr, std::memory_order_release);
    state->externalPull = std::move(pullCb);
    state->externalRateCb = std::move(onRateChanged);
    state->externalSampleRate = (sampleRate >= 16000 && sampleRate <= 96000) ? sampleRate : 48000;
    state->useExternal.store(static_cast<bool>(state->externalPull), std::memory_order_release);
    state->active = static_cast<bool>(state->externalPull);
    if (!state->active) return false;
    if (!state->worker.joinable()) {
        state->stopWorker = false;
        state->reconnectRequested = false;
        try {
            state->worker = std::thread([state] { ReconnectLoop(state); });
        } catch (...) {
            LOGE("No se pudo crear el hilo de reconexion de audio");
            state->stopWorker = true;
        }
    }
    if (state->stream) return true;
    return OpenLocked(state);
}

void AudioOutput::Stop() {
    auto state = state_;
    state->fastForward.store(false, std::memory_order_release);
    std::shared_ptr<oboe::AudioStream> stream;
    std::thread worker;
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        if (auto* emu = state->emu.load(std::memory_order_acquire)) {
            emu->SetAudioActive(false, 1024);
        }
        state->emu.store(nullptr, std::memory_order_release);
        state->useExternal.store(false, std::memory_order_release);
        state->externalPull = nullptr;
        state->externalRateCb = nullptr;
        state->active = false;
        state->reconnectRequested = false;
        state->stopWorker = true;
        stream = std::move(state->stream);
        worker = std::move(state->worker);
    }
    state->cv.notify_all();
    if (worker.joinable()) worker.join();
    if (stream) {
        stream->stop();
        stream->close();
    }
}

// --- MicInput ---------------------------------------------------------------

// El callback de Oboe conserva un weak_ptr al estado del microfono, nunca un
// puntero crudo a MicInput: una callback tardia tras Stop()/destruccion no puede
// tocar el ring ni posiciones ya liberadas.
struct MicInput::State {
    std::mutex mutex;
    std::shared_ptr<oboe::AudioStream> stream;
    std::shared_ptr<Callback> callback;
    std::array<int16_t, kRingCapacity> ring{};
    std::atomic<size_t> writePos{0};
    std::atomic<size_t> readPos{0};
};

class MicInput::Callback : public oboe::AudioStreamDataCallback {
public:
    explicit Callback(std::weak_ptr<State> state) : state_(std::move(state)) {}

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                          int32_t numFrames) override {
        const auto* samples = static_cast<const int16_t*>(audioData);
        if (!samples || numFrames <= 0) return oboe::DataCallbackResult::Continue;
        const auto state = state_.lock();
        if (!state) return oboe::DataCallbackResult::Continue;

        size_t wp = state->writePos.load(std::memory_order_relaxed);
        const size_t rp = state->readPos.load(std::memory_order_acquire);
        for (int32_t i = 0; i < numFrames; ++i) {
            const size_t next = (wp + 1) % kRingCapacity;
            if (next == rp) break;
            state->ring[wp] = samples[i];
            wp = next;
        }
        state->writePos.store(wp, std::memory_order_release);
        return oboe::DataCallbackResult::Continue;
    }

private:
    std::weak_ptr<State> state_;
};

MicInput::MicInput()
    : state_(std::make_shared<State>()) {}

MicInput::~MicInput() {
    Stop();
}

void MicInput::Start() {
    auto state = state_;
    std::lock_guard<std::mutex> lk(state->mutex);
    if (state->stream) return;
    if (!state->callback) state->callback = std::make_shared<Callback>(state);

    state->writePos.store(0, std::memory_order_relaxed);
    state->readPos.store(0, std::memory_order_relaxed);

    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Input)
        ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
        ->setSharingMode(oboe::SharingMode::Shared)
        ->setFormat(oboe::AudioFormat::I16)
        ->setChannelCount(oboe::ChannelCount::Mono)
        ->setSampleRate(48000)
        ->setInputPreset(oboe::InputPreset::Generic)
        ->setDataCallback(state->callback);

    oboe::Result r = b.openStream(state->stream);
    if (r != oboe::Result::OK) {
        LOGE("Mic openStream fallo: %s", oboe::convertToText(r));
        state->stream.reset();
        return;
    }
    r = state->stream->requestStart();
    if (r != oboe::Result::OK) {
        LOGE("Mic requestStart fallo: %s", oboe::convertToText(r));
        state->stream->close();
        state->stream.reset();
    }
}

void MicInput::Stop() {
    auto state = state_;
    std::shared_ptr<oboe::AudioStream> s;
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        s = std::move(state->stream);
    }
    if (s) {
        s->stop();
        s->close();
    }
}

int MicInput::ReadSamples(int16_t* out, int maxSamples) {
    if (!out || maxSamples <= 0) return 0;
    auto state = state_;
    size_t rp = state->readPos.load(std::memory_order_relaxed);
    const size_t wp = state->writePos.load(std::memory_order_acquire);
    int count = 0;
    while (count < maxSamples && rp != wp) {
        out[count++] = state->ring[rp];
        rp = (rp + 1) % kRingCapacity;
    }
    state->readPos.store(rp, std::memory_order_release);
    return count;
}
