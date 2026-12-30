// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-17): reconexion segura de audio sin hilos detached.
#include "audio_oboe.h"

#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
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
    std::atomic<int> actualSampleRate{0};
    std::atomic<int> actualBufferFrames{0};
    std::atomic<bool> streamOpen{false};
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
        state->streamOpen.store(false, std::memory_order_release);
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
        state->streamOpen.store(false, std::memory_order_release);
        if (auto* emu = state->emu.load(std::memory_order_acquire)) emu->SetAudioActive(false, 1024);
        return false;
    }

    const int32_t actualRate = state->stream->getSampleRate();
    const int32_t bufFrames = state->stream->getBufferSizeInFrames();
    const bool xrunOk = state->stream->isXRunCountSupported();
    state->actualSampleRate.store(actualRate > 0 ? actualRate : 48000, std::memory_order_relaxed);
    state->actualBufferFrames.store(bufFrames > 0 ? bufFrames : 1024, std::memory_order_relaxed);
    state->streamOpen.store(true, std::memory_order_release);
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

int AudioOutput::GetSampleRate() const noexcept {
    return state_->actualSampleRate.load(std::memory_order_relaxed);
}

int AudioOutput::GetBufferFrames() const noexcept {
    return state_->actualBufferFrames.load(std::memory_order_relaxed);
}

float AudioOutput::GetEstimatedLatencyMs() const noexcept {
    if (!state_->streamOpen.load(std::memory_order_acquire)) return 0.0f;
    const int rate = state_->actualSampleRate.load(std::memory_order_relaxed);
    const int buf = state_->actualBufferFrames.load(std::memory_order_relaxed);
    if (rate <= 0 || buf <= 0) return 0.0f;
    return (static_cast<float>(buf) * 1000.0f) / static_cast<float>(rate);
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
        state->streamOpen.store(false, std::memory_order_release);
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

namespace {
int64_t MicNowMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
} // namespace

// El callback de Oboe conserva un weak_ptr al estado del microfono, nunca un
// puntero crudo a MicInput: una callback tardia tras Stop()/destruccion no puede
// tocar el ring ni posiciones ya liberadas.
struct MicInput::State {
    std::mutex mutex;
    std::condition_variable cv;
    std::shared_ptr<oboe::AudioStream> stream;
    std::shared_ptr<Callback> callback;
    JavaFallbackCallback javaFallbackCb;
    std::thread worker;
    bool stopWorker = false;
    bool activeRequested = false;
    bool openRequested = false;
    bool closeRequested = false;
    bool forceOpenSlesNext = false;
    bool requestJavaFallback = false;
    bool openSlesFallbackTried = false;
    bool javaFallbackTried = false;
    bool javaFallbackActive = false;
    bool javaFallbackPending = false;
    int64_t javaFallbackStartMs = 0;
    int64_t idleStopDeadlineMs = 0;
    int64_t nextRetryAtMs = 0;
    std::array<int16_t, kRingCapacity> ring{};
    std::atomic<size_t> writePos{0};
    std::atomic<size_t> readPos{0};
    std::atomic<int> actualSampleRate{48000};
    std::atomic<int> actualChannels{1};
    std::atomic<bool> isOpen{false};
    std::atomic<bool> wantsCapture{false};
    std::atomic<bool> javaActiveAtomic{false};
    std::atomic<bool> permissionDenied{false};
    std::atomic<int> statusCode{0}; // 0=off, 1=opening, 2=oboe, 3=audiorecord, 4=error/denied
    std::atomic<bool> usingOpenSles{false};
    std::atomic<uint32_t> silentCallbacks{0};
    std::atomic<bool> sawSignal{false};
    // Estado de remuestreo y DSP de microfono orientado a soplido y voz en DS.
    double resamplePhase = 0.0;
    int16_t lastSample = 0;
    bool havePrevSample = false;
    int cachedDspRate = 0;
    float dcAlpha = 0.9976f;
    float windLpAlpha = 0.044f;
    float envAttack = 0.010f;
    float envRelease = 0.00035f;
    float floorDownAlpha = 0.00010f;
    float floorUpAlpha = 0.0000025f;
    float gainSmooth = 0.003f;
    float expSmooth = 0.008f;
    float dcPrevX = 0.0f;
    float dcPrevY = 0.0f;
    float windLp = 0.0f;
    float env = 0.0f;
    float windEnv = 0.0f;
    float noiseFloor = 45.0f;
    float dynGain = 6.0f;
    float expander = 0.0f;
    uint32_t diagSamples = 0;
    int32_t diagRawPeak = 0;
    int32_t diagOutPeak = 0;
};

class MicInput::Callback : public oboe::AudioStreamDataCallback,
                           public oboe::AudioStreamErrorCallback {
public:
    explicit Callback(std::weak_ptr<State> state) : state_(std::move(state)) {}

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                          int32_t numFrames) override {
        const auto* samples = static_cast<const int16_t*>(audioData);
        if (!samples || numFrames <= 0) return oboe::DataCallbackResult::Continue;
        const auto state = state_.lock();
        if (!state || state->javaActiveAtomic.load(std::memory_order_acquire)) {
            return oboe::DataCallbackResult::Continue;
        }

        const int channels = std::max(1, state->actualChannels.load(std::memory_order_relaxed));
        int32_t peak = 0;
        size_t wp = state->writePos.load(std::memory_order_relaxed);
        const size_t rp = state->readPos.load(std::memory_order_acquire);
        for (int32_t i = 0; i < numFrames; ++i) {
            int32_t mixed = 0;
            if (channels == 1) {
                mixed = samples[i];
            } else {
                const int base = i * channels;
                for (int ch = 0; ch < channels; ++ch) {
                    mixed += samples[base + ch];
                }
                mixed /= channels;
            }
            const int32_t mag = mixed < 0 ? -mixed : mixed;
            if (mag > peak) peak = mag;

            const size_t next = (wp + 1) & kRingMask;
            if (next == rp) break;
            state->ring[wp] = static_cast<int16_t>(mixed);
            wp = next;
        }
        state->writePos.store(wp, std::memory_order_release);

        if (peak > 24) {
            state->silentCallbacks.store(0, std::memory_order_relaxed);
            if (!state->sawSignal.exchange(true, std::memory_order_relaxed)) {
                LOGI("Mic senal detectada (pico=%d, ch=%d, api=%s)",
                     peak,
                     channels,
                     state->usingOpenSles.load(std::memory_order_relaxed) ? "OpenSLES" : "AAudio");
            }
        } else if (!state->sawSignal.load(std::memory_order_relaxed)) {
            const uint32_t count = state->silentCallbacks.fetch_add(1, std::memory_order_relaxed) + 1;
            if (count == 25) {
                bool notify = false;
                {
                    std::lock_guard<std::mutex> lk(state->mutex);
                    if (state->activeRequested) {
                        if (!state->usingOpenSles.load(std::memory_order_relaxed) &&
                            !state->openSlesFallbackTried) {
                            LOGE("Mic AAudio devolvio %u callbacks en cero; probando OpenSL ES", count);
                            state->openSlesFallbackTried = true;
                            state->forceOpenSlesNext = true;
                            state->openRequested = true;
                            notify = true;
                        } else if (!state->javaFallbackTried && state->javaFallbackCb) {
                            LOGE("Mic Oboe devolvio %u callbacks en cero; activando respaldo AudioRecord", count);
                            state->javaFallbackTried = true;
                            state->requestJavaFallback = true;
                            notify = true;
                        }
                    }
                }
                if (notify) state->cv.notify_one();
            }
        }
        return oboe::DataCallbackResult::Continue;
    }

    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        LOGE("Mic stream error: %s", oboe::convertToText(error));
        const auto state = state_.lock();
        if (!state) return;
        bool notify = false;
        {
            std::lock_guard<std::mutex> lk(state->mutex);
            state->isOpen.store(false, std::memory_order_release);
            if (state->activeRequested && !state->javaFallbackActive) {
                state->openRequested = true;
                notify = true;
            }
        }
        if (notify) state->cv.notify_one();
    }

private:
    std::weak_ptr<State> state_;
};

MicInput::MicInput()
    : state_(std::make_shared<State>()) {}

MicInput::~MicInput() {
    Stop();
    std::thread worker;
    {
        std::lock_guard<std::mutex> lk(state_->mutex);
        state_->stopWorker = true;
        worker = std::move(state_->worker);
    }
    state_->cv.notify_all();
    if (worker.joinable()) worker.join();
}

void MicInput::SetJavaFallbackCallback(JavaFallbackCallback cb) {
    std::lock_guard<std::mutex> lk(state_->mutex);
    state_->javaFallbackCb = std::move(cb);
}

int16_t MicInput::ProcessSample(State& state, int16_t raw) noexcept {
    // Pipeline DSP para microfono DS (conserva turbulencia de soplido 90-4000 Hz sin saturacion plana):
    // 1. Pasa-altos ~90 Hz (similar a la capsula electret de la DS) para quitar DC y presion
    //    subgrave de aire que clava la senal en +-32767 con pocos cruces por cero.
    // 2. Expansor suave con contraste claro entre silencio y soplido/voz.
    // 3. AGC equilibrado (1x..12x) + limitador suave tanh para evitar ondas cuadradas planas
    //    (Mario Kart DS y otros juegos detectan picos rapidos con energia oscilatoria).
    const float x = static_cast<float>(raw);
    const float rawMag = x < 0.0f ? -x : x;
    if (static_cast<int32_t>(rawMag) > state.diagRawPeak) state.diagRawPeak = static_cast<int32_t>(rawMag);

    const float dcClean = state.dcAlpha * (state.dcPrevY + x - state.dcPrevX);
    state.dcPrevX = x;
    state.dcPrevY = dcClean;

    state.windLp += state.windLpAlpha * (dcClean - state.windLp);
    const float hpPart = dcClean - state.windLp;

    const float absSig = dcClean < 0.0f ? -dcClean : dcClean;
    const float absWind = state.windLp < 0.0f ? -state.windLp : state.windLp;
    const float absHigh = hpPart < 0.0f ? -hpPart : hpPart;

    state.env += ((absSig > state.env) ? state.envAttack : state.envRelease) * (absSig - state.env);
    state.windEnv += ((absWind > state.windEnv) ? state.envAttack : state.envRelease) * (absWind - state.windEnv);

    if (state.env < state.noiseFloor) {
        state.noiseFloor += state.floorDownAlpha * (state.env - state.noiseFloor);
    } else if (state.env < state.noiseFloor * 2.0f + 40.0f) {
        state.noiseFloor += state.floorUpAlpha * (state.env - state.noiseFloor);
    }
    state.noiseFloor = std::clamp(state.noiseFloor, 10.0f, 320.0f);

    const float quietTh = state.noiseFloor * 1.55f + 24.0f;
    const float activeTh = state.noiseFloor * 2.40f + 55.0f;
    const float targetExp = (state.env <= quietTh)
        ? 0.0f
        : (state.env >= activeTh ? 1.0f : (state.env - quietTh) / (activeTh - quietTh));
    state.expander += state.expSmooth * (targetExp - state.expander);

    const float targetGain = std::clamp(28000.0f / std::max(state.env, 1800.0f), 1.0f, 12.0f);
    state.dynGain += state.gainSmooth * (targetGain - state.dynGain);

    // Realce leve solo cuando predomina aire/soplido grave (90-350 Hz).
    const bool isWindy = (state.windEnv > absHigh * 0.65f) && (state.windEnv > state.noiseFloor * 1.6f + 24.0f);
    const float windBoost = isWindy ? 1.20f : 1.0f;

    const float norm = (dcClean * state.expander * state.dynGain * windBoost) / 32767.0f;
    const float sat = std::tanh(norm);
    const int16_t outSample = static_cast<int16_t>(std::clamp(sat * 32767.0f, -32767.0f, 32767.0f));
    const int32_t outMag = outSample < 0 ? -static_cast<int32_t>(outSample) : static_cast<int32_t>(outSample);
    if (outMag > state.diagOutPeak) state.diagOutPeak = outMag;

    if (++state.diagSamples >= static_cast<uint32_t>(std::max(1, state.cachedDspRate) * 3)) {
        LOGI("Mic niveles: rawPeak=%d outPeak=%d env=%.1f floor=%.1f gain=%.1f exp=%.2f",
             state.diagRawPeak, state.diagOutPeak, state.env, state.noiseFloor, state.dynGain, state.expander);
        state.diagSamples = 0;
        state.diagRawPeak = 0;
        state.diagOutPeak = 0;
    }
    return outSample;
}

void MicInput::UpdateDspRate(State& state, int sampleRate) noexcept {
    const int safeRate = std::clamp(sampleRate > 0 ? sampleRate : 47605, 8000, 96000);
    if (state.cachedDspRate == safeRate) return;
    state.cachedDspRate = safeRate;
    const float fs = static_cast<float>(safeRate);
    constexpr float kTwoPi = 6.2831853f;
    // Pasa-altos ~90 Hz para eliminar DC y golpe subgrave de aire al soplar cerca del telefono.
    state.dcAlpha = std::exp(-kTwoPi * 90.0f / fs);
    state.windLpAlpha = 1.0f - std::exp(-kTwoPi * 350.0f / fs);
    state.envAttack = 1.0f - std::exp(-1.0f / (0.002f * fs));
    state.envRelease = 1.0f - std::exp(-1.0f / (0.060f * fs));
    state.floorDownAlpha = 1.0f - std::exp(-1.0f / (0.20f * fs));
    state.floorUpAlpha = 1.0f - std::exp(-1.0f / (8.00f * fs));
    state.gainSmooth = 1.0f - std::exp(-1.0f / (0.015f * fs));
    state.expSmooth = 1.0f - std::exp(-1.0f / (0.004f * fs));
}

void MicInput::ResetDspState(State& state) noexcept {
    state.dcPrevX = 0.0f;
    state.dcPrevY = 0.0f;
    state.windLp = 0.0f;
    state.env = 0.0f;
    state.windEnv = 0.0f;
    state.noiseFloor = 45.0f;
    state.dynGain = 6.0f;
    state.expander = 0.0f;
    state.diagSamples = 0;
    state.diagRawPeak = 0;
    state.diagOutPeak = 0;
}

bool MicInput::OpenStreamLocked(const std::shared_ptr<State>& state, bool forceOpenSles) {
    if (!state->callback) state->callback = std::make_shared<Callback>(state);

    state->writePos.store(0, std::memory_order_relaxed);
    state->readPos.store(0, std::memory_order_relaxed);
    state->silentCallbacks.store(0, std::memory_order_relaxed);
    state->sawSignal.store(false, std::memory_order_relaxed);
    state->resamplePhase = 0.0;
    state->lastSample = 0;
    state->havePrevSample = false;
    ResetDspState(*state);

    struct MicAttempt {
        oboe::AudioApi api;
        int32_t sampleRate;
        oboe::PerformanceMode perfMode;
        oboe::InputPreset preset;
        int32_t channels;
        const char* label;
    };
    const MicAttempt aaAttempts[] = {
        // Priorizar Camcorder (mayor sensibilidad de preamplificador y sin cancelacion de eco
        // agresiva en MediaTek/Qualcomm); respaldar con Generic y Unprocessed.
        {oboe::AudioApi::Unspecified, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Camcorder, oboe::ChannelCount::Mono, "auto-none-camcorder-mono"},
        {oboe::AudioApi::Unspecified, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::ChannelCount::Mono, "auto-none-generic-mono"},
        {oboe::AudioApi::Unspecified, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Unprocessed, oboe::ChannelCount::Mono, "auto-none-unproc-mono"},
        {oboe::AudioApi::Unspecified, 48000, oboe::PerformanceMode::LowLatency, oboe::InputPreset::Generic, oboe::ChannelCount::Mono, "48k-lowlat-generic-mono"},
        {oboe::AudioApi::Unspecified, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::VoiceRecognition, oboe::ChannelCount::Mono, "auto-none-voicerec-mono"},
        {oboe::AudioApi::Unspecified, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::kUnspecified, "auto-none-generic-any"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Camcorder, oboe::ChannelCount::Mono, "opensles-camcorder-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::ChannelCount::Mono, "opensles-generic-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Unprocessed, oboe::ChannelCount::Mono, "opensles-unproc-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::VoiceRecognition, oboe::ChannelCount::Mono, "opensles-voicerec-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::kUnspecified, "opensles-generic-any"},
    };
    const MicAttempt slAttempts[] = {
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Camcorder, oboe::ChannelCount::Mono, "opensles-camcorder-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::ChannelCount::Mono, "opensles-generic-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Unprocessed, oboe::ChannelCount::Mono, "opensles-unproc-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::VoiceRecognition, oboe::ChannelCount::Mono, "opensles-voicerec-mono"},
        {oboe::AudioApi::OpenSLES, oboe::kUnspecified, oboe::PerformanceMode::None, oboe::InputPreset::Generic, oboe::kUnspecified, "opensles-generic-any"},
    };
    const MicAttempt* attempts = forceOpenSles ? slAttempts : aaAttempts;
    const size_t attemptCount = forceOpenSles
        ? (sizeof(slAttempts) / sizeof(slAttempts[0]))
        : (sizeof(aaAttempts) / sizeof(aaAttempts[0]));

    oboe::Result lastResult = oboe::Result::ErrorInternal;
    for (size_t i = 0; i < attemptCount; ++i) {
        const auto& attempt = attempts[i];
        oboe::AudioStreamBuilder b;
        b.setDirection(oboe::Direction::Input)
            ->setAudioApi(attempt.api)
            ->setPerformanceMode(attempt.perfMode)
            ->setSharingMode(oboe::SharingMode::Shared)
            ->setFormat(oboe::AudioFormat::I16)
            ->setChannelCount(attempt.channels)
            ->setSampleRate(attempt.sampleRate)
            ->setInputPreset(attempt.preset)
            ->setDataCallback(state->callback)
            ->setErrorCallback(state->callback);

        std::shared_ptr<oboe::AudioStream> candidate;
        oboe::Result r = b.openStream(candidate);
        if (r != oboe::Result::OK || !candidate) {
            LOGE("Mic openStream (%s) fallo: %s", attempt.label, oboe::convertToText(r));
            lastResult = r;
            continue;
        }
        const int rate = candidate->getSampleRate() > 0 ? candidate->getSampleRate() : 48000;
        const int ch = candidate->getChannelCount() > 0 ? candidate->getChannelCount() : 1;
        state->actualSampleRate.store(rate, std::memory_order_release);
        state->actualChannels.store(ch, std::memory_order_release);
        state->usingOpenSles.store(candidate->getAudioApi() == oboe::AudioApi::OpenSLES, std::memory_order_release);

        r = candidate->requestStart();
        if (r != oboe::Result::OK) {
            LOGE("Mic requestStart (%s) fallo: %s", attempt.label, oboe::convertToText(r));
            candidate->close();
            lastResult = r;
            continue;
        }
        LOGI("Mic abierto (%s): api=%s rate=%d ch=%d sharing=%s framesPerBurst=%d",
             attempt.label,
             oboe::convertToText(candidate->getAudioApi()),
             rate,
             ch,
             oboe::convertToText(candidate->getSharingMode()),
             candidate->getFramesPerBurst());
        state->stream = std::move(candidate);
        state->isOpen.store(true, std::memory_order_release);
        state->statusCode.store(2, std::memory_order_release);
        return true;
    }
    LOGE("Mic no pudo abrirse tras todos los intentos: %s", oboe::convertToText(lastResult));
    state->isOpen.store(false, std::memory_order_release);
    state->statusCode.store(4, std::memory_order_release);
    return false;
}

void MicInput::WorkerLoop(std::shared_ptr<State> state) {
    for (;;) {
        std::shared_ptr<oboe::AudioStream> oldStream;
        JavaFallbackCallback javaCb;
        bool stopJava = false;
        bool startJava = false;
        bool doOpen = false;
        bool forceOpenSles = false;

        {
            std::unique_lock<std::mutex> lk(state->mutex);
            for (;;) {
                if (state->stopWorker) {
                    oldStream = std::move(state->stream);
                    state->isOpen.store(false, std::memory_order_release);
                    if (state->javaFallbackActive) {
                        state->javaFallbackActive = false;
                        state->javaFallbackPending = false;
                        state->javaActiveAtomic.store(false, std::memory_order_release);
                        javaCb = state->javaFallbackCb;
                        stopJava = true;
                    }
                    state->statusCode.store(0, std::memory_order_release);
                    break;
                }
                if (state->closeRequested) {
                    state->closeRequested = false;
                    state->openRequested = false;
                    state->requestJavaFallback = false;
                    oldStream = std::move(state->stream);
                    state->isOpen.store(false, std::memory_order_release);
                    if (state->javaFallbackActive) {
                        state->javaFallbackActive = false;
                        state->javaFallbackPending = false;
                        state->javaActiveAtomic.store(false, std::memory_order_release);
                        javaCb = state->javaFallbackCb;
                        stopJava = true;
                    }
                    state->statusCode.store(
                        state->permissionDenied.load(std::memory_order_relaxed) ? 4 : 0,
                        std::memory_order_release);
                    break;
                }
                if (state->requestJavaFallback) {
                    state->requestJavaFallback = false;
                    state->openRequested = false;
                    oldStream = std::move(state->stream);
                    state->isOpen.store(false, std::memory_order_release);
                    if (state->activeRequested && !state->javaFallbackActive && state->javaFallbackCb) {
                        state->javaFallbackActive = true;
                        state->javaFallbackPending = true;
                        state->javaFallbackStartMs = MicNowMs();
                        state->javaActiveAtomic.store(true, std::memory_order_release);
                        state->statusCode.store(1, std::memory_order_release);
                        javaCb = state->javaFallbackCb;
                        startJava = true;
                    }
                    break;
                }
                if (state->openRequested) {
                    state->openRequested = false;
                    if (!state->activeRequested || state->javaFallbackActive) continue;
                    oldStream = std::move(state->stream);
                    state->isOpen.store(false, std::memory_order_release);
                    forceOpenSles = state->forceOpenSlesNext;
                    state->forceOpenSlesNext = false;
                    doOpen = true;
                    break;
                }
                if (state->idleStopDeadlineMs > 0 && state->activeRequested) {
                    const int64_t now = MicNowMs();
                    if (now >= state->idleStopDeadlineMs) {
                        state->idleStopDeadlineMs = 0;
                        state->activeRequested = false;
                        state->wantsCapture.store(false, std::memory_order_release);
                        oldStream = std::move(state->stream);
                        state->isOpen.store(false, std::memory_order_release);
                        if (state->javaFallbackActive) {
                            state->javaFallbackActive = false;
                            state->javaFallbackPending = false;
                            state->javaActiveAtomic.store(false, std::memory_order_release);
                            javaCb = state->javaFallbackCb;
                            stopJava = true;
                        }
                        state->statusCode.store(0, std::memory_order_release);
                        break;
                    }
                    state->cv.wait_for(lk, std::chrono::milliseconds(state->idleStopDeadlineMs - now));
                    continue;
                }
                state->cv.wait(lk);
            }
        }

        if (oldStream) {
            oldStream->stop();
            oldStream->close();
            oldStream.reset();
        }
        if (stopJava && javaCb) {
            javaCb(false);
        }
        if (startJava && javaCb) {
            state->writePos.store(0, std::memory_order_relaxed);
            state->readPos.store(0, std::memory_order_relaxed);
            state->resamplePhase = 0.0;
            state->lastSample = 0;
            state->havePrevSample = false;
            ResetDspState(*state);
            javaCb(true);
            continue;
        }
        if (doOpen) {
            bool opened = false;
            JavaFallbackCallback fallbackToStart;
            {
                std::lock_guard<std::mutex> lk(state->mutex);
                if (state->stopWorker || !state->activeRequested || state->javaFallbackActive) {
                    continue;
                }
                opened = OpenStreamLocked(state, forceOpenSles);
                if (!opened && !state->javaFallbackTried && state->javaFallbackCb) {
                    LOGE("Oboe mic fallo; activando respaldo AudioRecord");
                    state->javaFallbackTried = true;
                    state->javaFallbackActive = true;
                    state->javaFallbackPending = true;
                    state->javaFallbackStartMs = MicNowMs();
                    state->javaActiveAtomic.store(true, std::memory_order_release);
                    state->statusCode.store(1, std::memory_order_release);
                    fallbackToStart = state->javaFallbackCb;
                }
            }
            if (fallbackToStart) {
                state->writePos.store(0, std::memory_order_relaxed);
                state->readPos.store(0, std::memory_order_relaxed);
                state->resamplePhase = 0.0;
                state->lastSample = 0;
                state->havePrevSample = false;
                ResetDspState(*state);
                fallbackToStart(true);
            }
        }

        {
            std::lock_guard<std::mutex> lk(state->mutex);
            if (state->stopWorker) return;
        }
    }
}

void MicInput::Start() {
    auto state = state_;
    if (state->permissionDenied.load(std::memory_order_acquire)) {
        state->statusCode.store(4, std::memory_order_release);
        return;
    }
    state->wantsCapture.store(true, std::memory_order_release);
    if (state->isOpen.load(std::memory_order_acquire) ||
        state->javaActiveAtomic.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(state->mutex);
        state->idleStopDeadlineMs = 0;
        return;
    }

    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        const bool wasInactive = !state->activeRequested;
        state->activeRequested = true;
        state->idleStopDeadlineMs = 0;
        if (wasInactive) {
            state->openSlesFallbackTried = false;
            state->javaFallbackTried = false;
            state->forceOpenSlesNext = false;
            state->nextRetryAtMs = MicNowMs() + 1500;
            state->openRequested = true;
            state->statusCode.store(1, std::memory_order_release);
            notify = true;
        }
        if (!state->worker.joinable()) {
            state->stopWorker = false;
            try {
                state->worker = std::thread([state] { WorkerLoop(state); });
            } catch (...) {
                LOGE("No se pudo crear el hilo de microfono");
                state->stopWorker = true;
                state->statusCode.store(4, std::memory_order_release);
            }
        }
    }
    if (notify) state->cv.notify_one();
}

void MicInput::RequestStopDelayed() {
    auto state = state_;
    if (!state->wantsCapture.load(std::memory_order_acquire)) return;
    // Mantiene el stream caliente ~3 s entre lecturas de Mario Party DS y juegos similares.
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        if (!state->activeRequested) return;
        state->idleStopDeadlineMs = MicNowMs() + 3000;
    }
    state->cv.notify_one();
}

void MicInput::NotifyJavaFallbackState(bool active, int errorCode) {
    auto state = state_;
    std::lock_guard<std::mutex> lk(state->mutex);
    state->javaFallbackPending = false;
    if (active) {
        if (!state->activeRequested) {
            // Stop() se llamo mientras arrancaba: pedir cierre ordenado.
            state->javaFallbackActive = true;
            state->javaActiveAtomic.store(false, std::memory_order_release);
            state->closeRequested = true;
            state->cv.notify_one();
            return;
        }
        state->javaFallbackActive = true;
        state->javaActiveAtomic.store(true, std::memory_order_release);
        state->statusCode.store(3, std::memory_order_release);
    } else {
        // Evita el latch permanente cuando AudioRecord falla o falta permiso:
        // libera el estado y permite reintentar mas adelante si el juego sigue pidiendo micro.
        state->javaFallbackActive = false;
        state->javaActiveAtomic.store(false, std::memory_order_release);
        if (errorCode != 0) {
            state->statusCode.store(4, std::memory_order_release);
            state->nextRetryAtMs = MicNowMs() + 2500;
        } else if (!state->isOpen.load(std::memory_order_relaxed)) {
            state->statusCode.store(0, std::memory_order_release);
        }
    }
}

void MicInput::SetPermissionDenied(bool denied) noexcept {
    state_->permissionDenied.store(denied, std::memory_order_release);
    if (denied) {
        Stop();
        state_->statusCode.store(4, std::memory_order_release);
    } else if (state_->statusCode.load(std::memory_order_relaxed) == 4 &&
               !state_->wantsCapture.load(std::memory_order_relaxed)) {
        state_->statusCode.store(0, std::memory_order_release);
    }
}

int MicInput::GetStatusCode() const noexcept {
    return state_->statusCode.load(std::memory_order_relaxed);
}

int MicInput::GetSampleRate() const noexcept {
    return state_->actualSampleRate.load(std::memory_order_relaxed);
}

void MicInput::Stop() {
    auto state = state_;
    state->wantsCapture.store(false, std::memory_order_release);
    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(state->mutex);
        state->activeRequested = false;
        state->idleStopDeadlineMs = 0;
        state->openRequested = false;
        state->requestJavaFallback = false;
        state->openSlesFallbackTried = false;
        state->javaFallbackTried = false;
        state->javaFallbackPending = false;
        state->nextRetryAtMs = 0;
        if (state->stream || state->javaFallbackActive || state->isOpen.load(std::memory_order_acquire)) {
            state->closeRequested = true;
            notify = true;
        }
        state->statusCode.store(0, std::memory_order_release);
    }
    if (notify) state->cv.notify_one();
}

void MicInput::PushExternalSamples(const int16_t* samples, int count, int sampleRate) {
    if (!samples || count <= 0) return;
    auto state = state_;
    if (!state->javaActiveAtomic.load(std::memory_order_acquire)) return;
    if (sampleRate >= 8000 && sampleRate <= 96000) {
        state->actualSampleRate.store(sampleRate, std::memory_order_release);
    }
    state->actualChannels.store(1, std::memory_order_relaxed);
    size_t wp = state->writePos.load(std::memory_order_relaxed);
    const size_t rp = state->readPos.load(std::memory_order_acquire);
    for (int i = 0; i < count; ++i) {
        const size_t next = (wp + 1) & kRingMask;
        if (next == rp) break;
        state->ring[wp] = samples[i];
        wp = next;
    }
    state->writePos.store(wp, std::memory_order_release);
}

int MicInput::ReadSamples(int16_t* out, int maxSamples) {
    if (!out || maxSamples <= 0) return 0;
    auto state = state_;
    if (state->javaActiveAtomic.load(std::memory_order_acquire)) {
        // Guarda de seguridad si el fallback Java nunca confirmo ni reporto error tras 2.5 s.
        const int64_t now = MicNowMs();
        bool timedOut = false;
        {
            std::lock_guard<std::mutex> lk(state->mutex);
            if (state->javaFallbackPending && (now - state->javaFallbackStartMs) > 2500) {
                state->javaFallbackPending = false;
                state->javaFallbackActive = false;
                state->javaActiveAtomic.store(false, std::memory_order_release);
                state->statusCode.store(4, std::memory_order_release);
                state->nextRetryAtMs = now + 2000;
                timedOut = true;
            }
        }
        if (timedOut) return 0;
    }
    if (!state->isOpen.load(std::memory_order_acquire) &&
        !state->javaActiveAtomic.load(std::memory_order_acquire)) {
        // Recupera casos donde Mic::OpenMask quedo activo tras un fallo transitorio o permiso tardio.
        if (state->wantsCapture.load(std::memory_order_acquire) &&
            !state->permissionDenied.load(std::memory_order_acquire)) {
            const int64_t now = MicNowMs();
            bool notify = false;
            {
                std::lock_guard<std::mutex> lk(state->mutex);
                if (state->activeRequested && !state->isOpen.load(std::memory_order_relaxed) &&
                    !state->javaFallbackActive && now >= state->nextRetryAtMs) {
                    state->nextRetryAtMs = now + 2000;
                    state->openSlesFallbackTried = false;
                    state->javaFallbackTried = false;
                    state->forceOpenSlesNext = false;
                    state->openRequested = true;
                    state->statusCode.store(1, std::memory_order_release);
                    notify = true;
                }
            }
            if (notify) state->cv.notify_one();
        }
        return 0;
    }

    size_t rp = state->readPos.load(std::memory_order_relaxed);
    const size_t wp = state->writePos.load(std::memory_order_acquire);
    const int actualRate = state->actualSampleRate.load(std::memory_order_acquire);

    // Si hay audio viejo acumulado (>4096 muestras ~85 ms), saltar a lo mas reciente
    // sin borrar env/floor/expander para no cortar un soplido en curso.
    const size_t avail = (wp - rp) & kRingMask;
    if (avail > 4096) {
        rp = (wp - 1024) & kRingMask;
        state->havePrevSample = false;
        state->resamplePhase = 0.0;
    }

    // El nucleo DS consume ~47.605 kHz (704 ciclos @ 33.513982 MHz), asi que ProcessSample
    // siempre corre a esa frecuencia de salida.
    constexpr int kDsMicRateInt = 47605;
    UpdateDspRate(*state, kDsMicRateInt);

    // Remuestreo lineal siempre que haya deriva >100 Hz (incluso 48 kHz vs 47.605 kHz,
    // que de otro modo desborda el ring cada ~5-7 s).
    if (std::abs(actualRate - kDsMicRateInt) <= 100) {
        int count = 0;
        while (count < maxSamples && rp != wp) {
            out[count++] = ProcessSample(*state, state->ring[rp]);
            rp = (rp + 1) & kRingMask;
        }
        state->readPos.store(rp, std::memory_order_release);
        return count;
    }

    constexpr double kDsMicRate = 47605.0;
    const double step = static_cast<double>(actualRate) / kDsMicRate;
    int count = 0;
    if (!state->havePrevSample) {
        if (rp == wp) return 0;
        state->lastSample = state->ring[rp];
        rp = (rp + 1) & kRingMask;
        state->havePrevSample = true;
    }
    while (count < maxSamples) {
        while (state->resamplePhase >= 1.0 && rp != wp) {
            state->resamplePhase -= 1.0;
            state->lastSample = state->ring[rp];
            rp = (rp + 1) & kRingMask;
        }
        if (rp == wp || state->resamplePhase >= 1.0) break;
        const int16_t nextSample = state->ring[rp];
        const double frac = std::clamp(state->resamplePhase, 0.0, 1.0);
        const double interp = state->lastSample + (nextSample - state->lastSample) * frac;
        const int16_t raw = static_cast<int16_t>(std::clamp(interp, -32768.0, 32767.0));
        out[count++] = ProcessSample(*state, raw);
        state->resamplePhase += step;
    }
    state->readPos.store(rp, std::memory_order_release);
    return count;
}
