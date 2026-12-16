// PenguinDS - salida de audio y entrada de microfono Oboe sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-12): volumen, latencia configurable y microfono Oboe.
#include "audio_oboe.h"

#include <android/log.h>
#include <algorithm>
#include <thread>

#include "penguinds/Emulator.h"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-audio", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS-audio", __VA_ARGS__)

class AudioOutput::Callback : public oboe::AudioStreamDataCallback,
                              public oboe::AudioStreamErrorCallback {
public:
    explicit Callback(AudioOutput* owner) : owner_(owner) {}

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                          int32_t numFrames) override {
        auto* out = static_cast<int16_t*>(audioData);
        penguinds::Emulator* emu = owner_->emu_.load(std::memory_order_acquire);
        if (emu) {
            emu->ReadAudio(out, numFrames);
            if (owner_->fastForward_.load(std::memory_order_relaxed)) {
                std::fill_n(out, numFrames * 2, static_cast<int16_t>(0));
                return oboe::DataCallbackResult::Continue;
            }
            const int scale = owner_->volumeScaleQ12_.load(std::memory_order_relaxed);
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

    // Auriculares desconectados, cambio de ruta, etc.: reabrimos el stream.
    void onErrorAfterClose(oboe::AudioStream*, oboe::Result error) override {
        LOGE("Audio error: %s", oboe::convertToText(error));
        AudioOutput* o = owner_;
        std::thread([o] {
            std::lock_guard<std::mutex> lk(o->mutex_);
            o->stream_.reset();
            if (o->emu_.load(std::memory_order_acquire)) o->Open();
        }).detach();
    }

private:
    AudioOutput* owner_;
};

void AudioOutput::SetVolume(int volumePercent) {
    const int clamped = std::clamp(volumePercent, 0, 100);
    volumeScaleQ12_.store((clamped * 4096) / 100, std::memory_order_relaxed);
}

void AudioOutput::SetFastForward(bool active) {
    fastForward_.store(active, std::memory_order_relaxed);
}

void AudioOutput::SetLatencyMode(int latencyMode) {
    const int normalized = std::clamp(latencyMode, 0, 2);
    std::shared_ptr<oboe::AudioStream> oldStream;
    penguinds::Emulator* activeEmu = nullptr;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (latencyMode_ == normalized) return;
        latencyMode_ = normalized;
        activeEmu = emu_.load(std::memory_order_acquire);
        if (!stream_) return;
        oldStream = std::move(stream_);
    }
    if (oldStream) {
        oldStream->stop();
        oldStream->close();
    }
    if (activeEmu) {
        std::lock_guard<std::mutex> lk(mutex_);
        if (emu_.load(std::memory_order_acquire) && !stream_) {
            Open();
        }
    }
}

bool AudioOutput::Open() {
    // (se llama con mutex_ tomado)
    if (!callback_) callback_ = std::make_shared<Callback>(this);

    const oboe::PerformanceMode perfMode = (latencyMode_ == 2)
        ? oboe::PerformanceMode::None
        : oboe::PerformanceMode::LowLatency;
    // 768 frames at 48 kHz gives a little headroom during heavy maps without
    // changing the game's output pitch or switching the low-latency AAudio mode.
    const int burstMultiplier = (latencyMode_ == 0) ? 3 : ((latencyMode_ == 1) ? 4 : 6);

    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Output)
        ->setPerformanceMode(perfMode)
        ->setSharingMode(oboe::SharingMode::Shared)
        ->setFormat(oboe::AudioFormat::I16)
        ->setChannelCount(oboe::ChannelCount::Stereo)
        ->setSampleRate(48000)
        ->setSampleRateConversionQuality(oboe::SampleRateConversionQuality::Fastest)
        ->setUsage(oboe::Usage::Game)
        ->setDataCallback(callback_)
        ->setErrorCallback(callback_);

    oboe::Result r = b.openStream(stream_);
    if (r != oboe::Result::OK) {
        LOGE("openStream fallo: %s", oboe::convertToText(r));
        stream_.reset();
        if (auto* emu = emu_.load(std::memory_order_acquire)) emu->SetAudioActive(false, 1024);
        return false;
    }

    const int32_t burst = stream_->getFramesPerBurst();
    if (burst > 0) {
        stream_->setBufferSizeInFrames(burst * burstMultiplier);
    }

    r = stream_->requestStart();
    if (r != oboe::Result::OK) {
        LOGE("requestStart fallo: %s", oboe::convertToText(r));
        stream_->close();
        stream_.reset();
        if (auto* emu = emu_.load(std::memory_order_acquire)) emu->SetAudioActive(false, 1024);
        return false;
    }

    const int32_t actualRate = stream_->getSampleRate();
    const int32_t bufFrames = stream_->getBufferSizeInFrames();
    const char* apiName = (stream_->getAudioApi() == oboe::AudioApi::AAudio) ? "AAudio" : "OpenSLES";
    const char* perfName = (stream_->getPerformanceMode() == oboe::PerformanceMode::LowLatency)
        ? "LowLatency" : "Normal";
    LOGI("Audio OK: api=%s | mode=%s | %d Hz | burst=%d | buf=%d (mult=%d)",
         apiName, perfName, actualRate, burst, bufFrames, burstMultiplier);

    if (auto* emu = emu_.load(std::memory_order_acquire)) {
        emu->SetAudioSampleRate(actualRate);
        emu->SetAudioActive(true, bufFrames > 0 ? bufFrames : 1024);
    }
    return true;
}

bool AudioOutput::Start(penguinds::Emulator* emu) {
    std::lock_guard<std::mutex> lk(mutex_);
    emu_.store(emu, std::memory_order_release);
    if (stream_) return true;
    return Open();
}

void AudioOutput::Stop() {
    fastForward_.store(false, std::memory_order_relaxed);
    std::shared_ptr<oboe::AudioStream> s;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        if (auto* emu = emu_.load(std::memory_order_acquire)) {
            emu->SetAudioActive(false, 1024);
        }
        emu_.store(nullptr, std::memory_order_release);
        s = std::move(stream_);
    }
    if (s) { s->stop(); s->close(); }
}

// --- MicInput ---------------------------------------------------------------

class MicInput::Callback : public oboe::AudioStreamDataCallback {
public:
    explicit Callback(MicInput* owner) : owner_(owner) {}

    oboe::DataCallbackResult onAudioReady(oboe::AudioStream*, void* audioData,
                                          int32_t numFrames) override {
        const auto* samples = static_cast<const int16_t*>(audioData);
        size_t wp = owner_->writePos_.load(std::memory_order_relaxed);
        const size_t rp = owner_->readPos_.load(std::memory_order_acquire);
        for (int32_t i = 0; i < numFrames; ++i) {
            const size_t next = (wp + 1) % kRingCapacity;
            if (next == rp) break;
            owner_->ring_[wp] = samples[i];
            wp = next;
        }
        owner_->writePos_.store(wp, std::memory_order_release);
        return oboe::DataCallbackResult::Continue;
    }

private:
    MicInput* owner_;
};

void MicInput::Start() {
    std::lock_guard<std::mutex> lk(mutex_);
    if (stream_) return;
    if (!callback_) callback_ = std::make_shared<Callback>(this);

    writePos_.store(0, std::memory_order_relaxed);
    readPos_.store(0, std::memory_order_relaxed);

    oboe::AudioStreamBuilder b;
    b.setDirection(oboe::Direction::Input)
        ->setPerformanceMode(oboe::PerformanceMode::LowLatency)
        ->setSharingMode(oboe::SharingMode::Shared)
        ->setFormat(oboe::AudioFormat::I16)
        ->setChannelCount(oboe::ChannelCount::Mono)
        ->setSampleRate(48000)
        ->setInputPreset(oboe::InputPreset::Generic)
        ->setDataCallback(callback_);

    oboe::Result r = b.openStream(stream_);
    if (r != oboe::Result::OK) {
        LOGE("Mic openStream fallo: %s", oboe::convertToText(r));
        stream_.reset();
        return;
    }
    r = stream_->requestStart();
    if (r != oboe::Result::OK) {
        LOGE("Mic requestStart fallo: %s", oboe::convertToText(r));
        stream_->close();
        stream_.reset();
    }
}

void MicInput::Stop() {
    std::shared_ptr<oboe::AudioStream> s;
    {
        std::lock_guard<std::mutex> lk(mutex_);
        s = std::move(stream_);
    }
    if (s) {
        s->stop();
        s->close();
    }
}

int MicInput::ReadSamples(int16_t* out, int maxSamples) {
    if (!out || maxSamples <= 0) return 0;
    size_t rp = readPos_.load(std::memory_order_relaxed);
    const size_t wp = writePos_.load(std::memory_order_acquire);
    int count = 0;
    while (count < maxSamples && rp != wp) {
        out[count++] = ring_[rp];
        rp = (rp + 1) % kRingCapacity;
    }
    readPos_.store(rp, std::memory_order_release);
    return count;
}
