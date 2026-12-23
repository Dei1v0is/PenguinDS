// Puente JNI: Kotlin (NativeBridge) <-> C++ (penguinds::Emulator + GlRenderer + Oboe)
// Modificado por PenguinDS (2026-12-15): retiro de la seleccion OpenGL del motor; conserva la presentacion GLES.
#include <android/log.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio_oboe.h"
#include "gl_renderer.h"
#include "ScreenLayout.h"
#include "penguinds/Emulator.h"
#include "penguinds/HardwareProfile.h"
#include "penguinds/OfflineMultiplayer.h"

#include <sstream>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS", __VA_ARGS__)

namespace {

JavaVM*                          g_jvm = nullptr;
std::unique_ptr<penguinds::Emulator> g_emu;
std::unique_ptr<AudioOutput>     g_audio;
std::unique_ptr<MicInput>        g_mic;
std::unique_ptr<penguinds::OfflineHostSession> g_mpHost;
std::unique_ptr<penguinds::OfflineClientSession> g_mpClient;
std::mutex                       g_mpMutex;
std::atomic<bool>                g_mpClientMode{false};
GlRenderer                       g_glRenderer;
ScreenLayout                     g_screenLayout;
std::mutex                       g_screenLayoutMutex;
bool                             g_screenLayoutReady = false;
bool                             g_romLoaded = false;
std::atomic<bool>                g_audioEnabled{true};
std::atomic<bool>                g_emulationActive{false};
// Copia atomica de micSource: el callback de micro corre en el hilo de audio/emulacion
// mientras la UI puede cambiar la fuente desde configureEngine/setMicSource.
std::atomic<int>                 g_micSource{static_cast<int>(penguinds::MicSource::kSilence)};
penguinds::Config                    g_lastConfig;

std::mutex g_renderTargetMutex;
jobject    g_renderTarget = nullptr;
jmethodID  g_requestRenderMid = nullptr;
jmethodID  g_captureScreenshotMid = nullptr;
jmethodID  g_screenshotReadyMid = nullptr;

struct JniThreadAttacher {
    bool attached = false;
    JNIEnv* env = nullptr;

    JNIEnv* Get() {
        if (!g_jvm) return nullptr;
        if (env) return env;
        if (g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK) {
            return env;
        }
        if (g_jvm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            attached = true;
            return env;
        }
        env = nullptr;
        return nullptr;
    }

    ~JniThreadAttacher() {
        if (attached && g_jvm) {
            g_jvm->DetachCurrentThread();
        }
    }
};

// Se llama desde el hilo de emulacion al terminar cada frame presentado.
void OnFrameReady(const uint32_t* top, const uint32_t* bottom) {
    g_glRenderer.SubmitFrame(top, bottom);
    std::lock_guard<std::mutex> lk(g_renderTargetMutex);
    if (!g_renderTarget || !g_requestRenderMid) return;
    if (!g_glRenderer.TryRequestRender()) return;

    thread_local JniThreadAttacher attacher;
    JNIEnv* env = attacher.Get();
    if (!env) {
        g_glRenderer.ClearRenderRequest();
        return;
    }

    env->CallVoidMethod(g_renderTarget, g_requestRenderMid);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

// Se llama desde el hilo de red del Thin-Client al reconstruir un frame RGB565.
void OnRemoteFrame565Ready(const uint8_t* frame565) {
    g_glRenderer.SubmitFrameRgb565(frame565);
    std::lock_guard<std::mutex> lk(g_renderTargetMutex);
    if (!g_renderTarget || !g_requestRenderMid) return;
    if (!g_glRenderer.TryRequestRender()) return;

    thread_local JniThreadAttacher attacher;
    JNIEnv* env = attacher.Get();
    if (!env) {
        g_glRenderer.ClearRenderRequest();
        return;
    }

    env->CallVoidMethod(g_renderTarget, g_requestRenderMid);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

std::string JsonEscape(const std::string& in) {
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

void BindMicCallbacks(penguinds::Emulator* emu) {
    if (!emu) return;
    emu->SetMicCallbacks(
        [](int16_t* out, int maxSamples) -> int {
            return g_mic ? g_mic->ReadSamples(out, maxSamples) : 0;
        },
        [](bool active) {
            if (!g_mic) return;
            const bool useDevice =
                g_micSource.load(std::memory_order_relaxed) == static_cast<int>(penguinds::MicSource::kDevice);
            if (active && useDevice) {
                g_mic->Start();
            } else {
                g_mic->Stop();
            }
        }
    );
}

void FreeRomBuffer(uint8_t* data, size_t) noexcept {
    std::free(data);
}

void UnmapRomBuffer(uint8_t* data, size_t length) noexcept {
    if (munmap(data, length) != 0) {
        LOGE("UnmapRomBuffer: munmap failed errno=%d", errno);
    }
}

constexpr size_t kMaxRomBytes = 512u * 1024u * 1024u;

penguinds::RomBuffer ReadWholeFd(int fd, uint32_t& outSize, bool readOnlyMap = false) {
    lseek(fd, 0, SEEK_SET);
    struct stat st{};
    if (fstat(fd, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            LOGE("ReadWholeFd: fd=%d points to a directory, not a ROM file", fd);
            return nullptr;
        }
        if (st.st_size > 0) {
            size_t len = (size_t)st.st_size;
            if (len > kMaxRomBytes) {
                LOGE("ReadWholeFd: ROM exceeds the 512 MiB core limit");
                return nullptr;
            }
            if (S_ISREG(st.st_mode)) {
                const int prot = readOnlyMap ? PROT_READ : (PROT_READ | PROT_WRITE);
                void* mapping = mmap(nullptr, len, prot, MAP_PRIVATE, fd, 0);
                if (mapping != MAP_FAILED) {
                    outSize = static_cast<uint32_t>(len);
                    return penguinds::RomBuffer(
                        static_cast<uint8_t*>(mapping),
                        penguinds::RomBufferDeleter(&UnmapRomBuffer, len));
                }
                LOGE("ReadWholeFd: mmap failed errno=%d, falling back to read", errno);
            }
            auto buf = std::make_unique<uint8_t[]>(len);
            size_t off = 0;
            while (off < len) {
                ssize_t r = read(fd, buf.get() + off, len - off);
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) {
                    LOGE("ReadWholeFd: short read off=%zu/%zu r=%zd errno=%d", off, len, r, errno);
                    break;
                }
                off += (size_t)r;
            }
            if (off == len) {
                outSize = (uint32_t)len;
                return penguinds::MakeRomBuffer(std::move(buf));
            }
            lseek(fd, 0, SEEK_SET);   // algo fallo: probamos leyendo hasta EOF
        }
    }
    // Algunos proveedores de documentos no informan el tamano: leer hasta EOF en un solo buffer
    // creciente para evitar el pico de 2x RAM al copiar desde vector a unique_ptr.
    uint8_t* buf = nullptr;
    size_t len = 0;
    size_t cap = 0;
    uint8_t tmp[1 << 16];
    for (;;) {
        ssize_t r = read(fd, tmp, sizeof(tmp));
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            LOGE("ReadWholeFd: stream read error errno=%d", errno);
            std::free(buf);
            return nullptr;
        }
        if (r == 0) break;
        const size_t chunk = static_cast<size_t>(r);
        if (chunk > kMaxRomBytes - len) {
            LOGE("ReadWholeFd: stream ROM exceeds the 512 MiB core limit");
            std::free(buf);
            return nullptr;
        }
        if (len + chunk > cap) {
            size_t newCap = cap == 0 ? std::max<size_t>(chunk, 1u << 20) : cap + (cap >> 1);
            if (newCap < len + chunk) newCap = len + chunk;
            if (newCap > kMaxRomBytes) newCap = kMaxRomBytes;
            auto* resized = static_cast<uint8_t*>(std::realloc(buf, newCap));
            if (!resized) {
                LOGE("ReadWholeFd: realloc failed for %zu bytes", newCap);
                std::free(buf);
                return nullptr;
            }
            buf = resized;
            cap = newCap;
        }
        std::memcpy(buf + len, tmp, chunk);
        len += chunk;
    }
    if (len == 0) {
        LOGE("ReadWholeFd: empty or unreadable fd=%d", fd);
        std::free(buf);
        return nullptr;
    }
    if (cap - len > (1u << 20)) {
        if (auto* shrunk = static_cast<uint8_t*>(std::realloc(buf, len))) {
            buf = shrunk;
        }
    }
    outSize = static_cast<uint32_t>(len);
    return penguinds::RomBuffer(buf, penguinds::RomBufferDeleter(&FreeRomBuffer, len));
}

std::string ToStd(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out(c ? c : "");
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_jvm = vm;
    return JNI_VERSION_1_6;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_init(JNIEnv* env, jobject, jstring dataDir, jboolean useJit, jstring firmwareUsername) {
#if defined(JIT_ENABLED) && (defined(__aarch64__) || defined(__x86_64__))
    LOGI("Startup: JIT_ENABLED=1 (requested useJit=%d)", useJit ? 1 : 0);
#else
    LOGI("Startup: interpreter mode active (armeabi-v7a / non-JIT build).");
#endif
    g_glRenderer.ResetFrames();
    g_lastConfig.dataDir = ToStd(env, dataDir);
    const std::string username = ToStd(env, firmwareUsername);
    g_lastConfig.firmwareUsername = username.empty() ? "PenguinDS" : username;
    g_lastConfig.useJit = (useJit == JNI_TRUE);
    g_lastConfig.threadedRender = true;
    g_emu = std::make_unique<penguinds::Emulator>(g_lastConfig);
    g_audio = std::make_unique<AudioOutput>();
    g_mic = std::make_unique<MicInput>();
    BindMicCallbacks(g_emu.get());
    g_romLoaded = false;
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_configureEngine(
    JNIEnv* env,
    jobject,
    jboolean useJit,
    jboolean threadedRender,
    jboolean disableEdgeMarking,
    jboolean depth16Bit,
    jboolean adaptivePerformance,
    jboolean keepMainScreenTop,
    jboolean includeSavestateSram,
    jint frameSkipMode,
    jint maxConsecutiveFrameSkips,
    jboolean safeFrameSkip,
    jint fastForwardMultiplier,
    jboolean fastForwardFrameSkip,
    jboolean audioEnabled,
    jint audioInterpolation,
    jint audioBitDepth,
    jint audioVolume,
    jint audioLatency,
    jint micSource,
    jboolean syncRtc,
    jstring firmwareUsername,
    jint firmwareLanguage,
    jint firmwareBirthdayMonth,
    jint firmwareBirthdayDay,
    jint firmwareFavoriteColor,
    jstring arm9BiosPath,
    jstring arm7BiosPath,
    jstring firmwarePath
) {
    const std::string username = ToStd(env, firmwareUsername);
    g_lastConfig.useJit = (useJit == JNI_TRUE);
    g_lastConfig.threadedRender = (threadedRender == JNI_TRUE);
    g_lastConfig.disableEdgeMarking = (disableEdgeMarking == JNI_TRUE);
    g_lastConfig.depth16Bit = (depth16Bit == JNI_TRUE);
    g_lastConfig.adaptivePerformance = (adaptivePerformance == JNI_TRUE);
    g_lastConfig.keepMainScreenTop = (keepMainScreenTop == JNI_TRUE);
    g_lastConfig.includeSavestateSram = (includeSavestateSram == JNI_TRUE);
    g_lastConfig.frameSkipMode = static_cast<penguinds::FrameSkipMode>(
        std::clamp<int>(frameSkipMode, 0, 2));
    g_lastConfig.maxConsecutiveFrameSkips = std::clamp<int>(maxConsecutiveFrameSkips, 0, 9);
    g_lastConfig.safeFrameSkip = (safeFrameSkip == JNI_TRUE);
    g_lastConfig.fastForwardMultiplier = fastForwardMultiplier;
    g_lastConfig.fastForwardFrameSkip = (fastForwardFrameSkip == JNI_TRUE);
    g_lastConfig.audioInterpolation = std::clamp<int>(audioInterpolation, 0, 3);
    g_lastConfig.audioBitDepth = std::clamp<int>(audioBitDepth, 0, 2);
    g_audioEnabled = audioEnabled == JNI_TRUE;
    g_lastConfig.syncRtc = (syncRtc == JNI_TRUE);
    g_lastConfig.firmwareUsername = username.empty() ? "PenguinDS" : username;
    g_lastConfig.firmwareLanguage = std::clamp<int>(firmwareLanguage, 0, 5);
    g_lastConfig.firmwareBirthdayMonth = std::clamp<int>(firmwareBirthdayMonth, 1, 12);
    g_lastConfig.firmwareBirthdayDay = std::clamp<int>(firmwareBirthdayDay, 1, 31);
    g_lastConfig.firmwareFavoriteColor = std::clamp<int>(firmwareFavoriteColor, 0, 15);
    g_lastConfig.arm9BiosPath = ToStd(env, arm9BiosPath);
    g_lastConfig.arm7BiosPath = ToStd(env, arm7BiosPath);
    g_lastConfig.firmwarePath = ToStd(env, firmwarePath);
    const int clampedMicSource = std::clamp<int>(micSource, 0, 2);
    g_lastConfig.micSource = static_cast<penguinds::MicSource>(clampedMicSource);
    g_micSource.store(clampedMicSource, std::memory_order_relaxed);

    if (g_emu) {
        g_emu->ApplyConfig(g_lastConfig);
    }
    if (g_audio) {
        g_audio->SetVolume(audioVolume);
        g_audio->SetLatencyMode(audioLatency);
        if (g_romLoaded && g_emulationActive) {
            if (g_audioEnabled) g_audio->Start(g_emu.get());
            else g_audio->Stop();
        }
    }
    if (g_mic && g_lastConfig.micSource != penguinds::MicSource::kDevice) {
        g_mic->Stop();
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFirmwareUsername(JNIEnv* env, jobject, jstring username) {
    const std::string name = ToStd(env, username);
    g_lastConfig.firmwareUsername = name.empty() ? "PenguinDS" : name;
    if (g_emu) {
        g_emu->SetFirmwareUsername(g_lastConfig.firmwareUsername);
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setVideoFilterLinear(JNIEnv*, jobject, jboolean linear) {
    g_glRenderer.SetFilterLinear(linear == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setLowBandwidthRgb565(JNIEnv*, jobject, jboolean enabled) {
    g_glRenderer.SetLowBandwidthRgb565(enabled == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setShaderCacheInfo(
    JNIEnv* env, jobject, jstring cacheDir, jstring appVersion
) {
    g_glRenderer.SetShaderCacheInfo(ToStd(env, cacheDir), ToStd(env, appVersion));
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setScreenRects(
    JNIEnv*,
    jobject,
    jfloat topL, jfloat topT, jfloat topR, jfloat topB,
    jfloat botL, jfloat botT, jfloat botR, jfloat botB
) {
    g_glRenderer.SetScreenRects(topL, topT, topR, topB, botL, botT, botR, botB);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setupScreenLayout(
    JNIEnv*, jobject,
    jint width, jint height, jint layout, jint rotation, jint sizing, jint gapPx,
    jboolean integerScale, jboolean swapScreens, jfloat topAspect, jfloat bottomAspect
) {
    const auto safeLayout = static_cast<ScreenLayoutType>(std::clamp<int>(layout, 0, screenLayout_MAX - 1));
    const auto safeRotation = static_cast<ScreenRotation>(std::clamp<int>(rotation, 0, screenRot_MAX - 1));
    const int clampedSizing = std::clamp<int>(sizing, 0, screenSizing_MAX - 1);
    const auto safeSizing = static_cast<ScreenSizing>(
        clampedSizing == screenSizing_Auto ? screenSizing_Even : clampedSizing);
    std::lock_guard<std::mutex> lock(g_screenLayoutMutex);
    g_screenLayout.Setup(
        std::max(width, 1), std::max(height, 1), safeLayout, safeRotation, safeSizing,
        std::max(gapPx, 0), integerScale == JNI_TRUE, swapScreens == JNI_TRUE,
        std::isfinite(topAspect) ? std::max(topAspect, 0.01f) : 1.0f,
        std::isfinite(bottomAspect) ? std::max(bottomAspect, 0.01f) : 1.0f);
    g_screenLayoutReady = true;
}

JNIEXPORT jfloatArray JNICALL
Java_com_penguinds_emu_NativeBridge_getScreenTransforms(JNIEnv* env, jobject) {
    float matrices[kMaxScreenTransforms * 6]{};
    int kinds[kMaxScreenTransforms]{};
    std::lock_guard<std::mutex> lock(g_screenLayoutMutex);
    if (!g_screenLayoutReady) return nullptr;
    const int count = g_screenLayout.GetScreenTransforms(matrices, kinds);
    const jsize length = 1 + count * 7;
    jfloatArray output = env->NewFloatArray(length);
    if (!output) return nullptr;
    std::vector<jfloat> packed(static_cast<size_t>(length));
    packed[0] = static_cast<jfloat>(count);
    for (int i = 0; i < count; ++i) {
        const size_t base = 1 + static_cast<size_t>(i) * 7;
        packed[base] = static_cast<jfloat>(kinds[i]);
        for (int j = 0; j < 6; ++j) packed[base + 1 + j] = matrices[i * 6 + j];
    }
    env->SetFloatArrayRegion(output, 0, length, packed.data());
    return output;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_getTouchCoords(
    JNIEnv* env, jobject, jfloat x, jfloat y, jboolean clamp, jfloatArray out
) {
    if (!out || env->GetArrayLength(out) < 2) return JNI_FALSE;
    std::lock_guard<std::mutex> lock(g_screenLayoutMutex);
    if (!g_screenLayoutReady || !g_screenLayout.GetTouchCoords(x, y, clamp == JNI_TRUE)) return JNI_FALSE;
    const jfloat coords[] = {x, y};
    env->SetFloatArrayRegion(out, 0, 2, coords);
    return env->ExceptionCheck() ? JNI_FALSE : JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setScreenTransforms(JNIEnv* env, jobject, jfloatArray transforms) {
    if (!transforms) return;
    const jsize length = env->GetArrayLength(transforms);
    if (length < 1 || length > 22) return;
    std::vector<float> packed(static_cast<size_t>(length));
    env->GetFloatArrayRegion(transforms, 0, length, packed.data());
    if (env->ExceptionCheck()) return;
    g_glRenderer.SetScreenTransforms(packed.data(), length);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setAudioVolume(JNIEnv*, jobject, jint volumePercent) {
    if (g_audio) g_audio->SetVolume(volumePercent);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setAudioLatency(JNIEnv*, jobject, jint latencyMode) {
    if (g_audio) g_audio->SetLatencyMode(latencyMode);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setMicSource(JNIEnv*, jobject, jint micSource) {
    const int clampedMicSource = std::clamp<int>(micSource, 0, 2);
    g_lastConfig.micSource = static_cast<penguinds::MicSource>(clampedMicSource);
    g_micSource.store(clampedMicSource, std::memory_order_relaxed);
    if (g_emu) g_emu->SetMicSource(g_lastConfig.micSource);
    if (g_mic && clampedMicSource != static_cast<int>(penguinds::MicSource::kDevice)) {
        g_mic->Stop();
    }
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getEmuFps(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentEmuFps() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getPresentFps(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentPresentFps() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeAverageMs(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentFrameTimeAverageMs() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP50Ms(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentFrameTimeP50Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP95Ms(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentFrameTimeP95Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP99Ms(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentFrameTimeP99Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getCpuBusyPercent(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentCpuBusyPercent() : 0.0f;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getLastSecondSkippedFrames(JNIEnv*, jobject) {
    return g_emu ? static_cast<jint>(g_emu->GetLastSecondSkippedFrames()) : 0;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getLastSecondSkippedPercent(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetLastSecondSkippedPercent() : 0.0f;
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getTotalAudioUnderrunFrames(JNIEnv*, jobject) {
    return g_emu ? static_cast<jlong>(g_emu->GetTotalAudioUnderrunFrames()) : 0L;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioQueuedFrames(JNIEnv*, jobject) {
    return g_emu ? static_cast<jint>(g_emu->GetAudioQueuedFrames()) : 0;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioXRunCount(JNIEnv*, jobject) {
    if (!g_emu) return -1;
    if (g_audio) {
        const int32_t xr = g_audio->GetXRunCount();
        g_emu->SetAudioXRunCount(xr);
        return static_cast<jint>(xr);
    }
    return static_cast<jint>(g_emu->GetAudioXRunCount());
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getCurrentRssKb(JNIEnv*, jobject) {
    return g_emu ? static_cast<jlong>(g_emu->GetCurrentRssKb()) : 0L;
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getPeakRssKb(JNIEnv*, jobject) {
    return g_emu ? static_cast<jlong>(g_emu->GetPeakRssKb()) : 0L;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioBufferFrames(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetAudioBufferFrames() : 0;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_isAudioActive(JNIEnv*, jobject) {
    return g_emu && g_emu->IsAudioActive() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_isEmulationActive(JNIEnv*, jobject) {
    return g_emulationActive.load(std::memory_order_relaxed) ? JNI_TRUE : JNI_FALSE;
}

// Devuelve null si todo va bien, o un mensaje de error.
JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_loadRom(JNIEnv* env, jobject, jint fd, jstring romName, jstring savePath) {
    if (!g_emu) { close(fd); return env->NewStringUTF("Emulador no inicializado"); }

    if (g_audio) g_audio->Stop();
    g_emulationActive = false;
    if (g_mic) g_mic->Stop();
    g_glRenderer.ResetFrames();
    uint32_t size = 0;
    auto data = ReadWholeFd(fd, size);
    close(fd);
    if (!data) return env->NewStringUTF("No se pudo leer el archivo de la ROM");

    std::string err;
    if (!g_emu->LoadRom(std::move(data), size, ToStd(env, romName), ToStd(env, savePath), err)) {
        g_romLoaded = false;
        return env->NewStringUTF(err.c_str());
    }
    g_romLoaded = true;
    return nullptr;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setRenderTarget(JNIEnv* env, jobject, jobject target) {
    std::lock_guard<std::mutex> lk(g_renderTargetMutex);
    if (g_renderTarget) {
        env->DeleteGlobalRef(g_renderTarget);
        g_renderTarget = nullptr;
    }
    g_requestRenderMid = nullptr;
    g_captureScreenshotMid = nullptr;
    g_screenshotReadyMid = nullptr;

    if (!target) return;

    jclass cls = env->GetObjectClass(target);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("Cannot resolve GameLayout class for JNI callbacks");
        return;
    }

    auto findMethod = [&](const char* name, const char* signature) -> jmethodID {
        jmethodID method = env->GetMethodID(cls, name, signature);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            LOGE("Missing GameLayout JNI callback: %s %s", name, signature);
            return nullptr;
        }
        return method;
    };

    g_requestRenderMid = findMethod("requestRender", "()V");
    g_captureScreenshotMid = findMethod("captureScreenshotSync", "()[I");
    g_screenshotReadyMid = findMethod("onScreenshotCaptured", "([I)V");
    env->DeleteLocalRef(cls);

    if (!g_requestRenderMid || !g_captureScreenshotMid || !g_screenshotReadyMid) {
        g_requestRenderMid = nullptr;
        g_captureScreenshotMid = nullptr;
        g_screenshotReadyMid = nullptr;
        return;
    }

    g_renderTarget = env->NewGlobalRef(target);
    g_glRenderer.ClearRenderRequest();
    if (g_glRenderer.HasFrame() && g_glRenderer.TryRequestRender()) {
        env->CallVoidMethod(g_renderTarget, g_requestRenderMid);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceCreated(JNIEnv*, jobject) {
    g_glRenderer.OnSurfaceCreated();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceChanged(JNIEnv*, jobject, jint width, jint height) {
    g_glRenderer.OnSurfaceChanged(width, height);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlDrawFrame(JNIEnv* env, jobject) {
    const int64_t drawNs = g_glRenderer.OnDrawFrame();
    if (drawNs > 0 && g_emu) {
        g_emu->RecordPresentFrame(drawNs);
    }

    std::vector<int32_t> pixels;
    if (!g_glRenderer.TakeScreenshotCapture(pixels)) return;

    jobject target = nullptr;
    jmethodID readyMethod = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_renderTargetMutex);
        if (g_renderTarget && g_screenshotReadyMid) {
            target = env->NewLocalRef(g_renderTarget);
            readyMethod = g_screenshotReadyMid;
        }
    }
    if (!target || !readyMethod) return;

    jintArray result = nullptr;
    if (!pixels.empty()) {
        result = env->NewIntArray(static_cast<jsize>(pixels.size()));
        if (result) env->SetIntArrayRegion(result, 0, static_cast<jsize>(pixels.size()), pixels.data());
    }
    env->CallVoidMethod(target, readyMethod, result);
    if (env->ExceptionCheck()) env->ExceptionClear();
    if (result) env->DeleteLocalRef(result);
    env->DeleteLocalRef(target);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_start(JNIEnv*, jobject) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive = true;
        if (g_audio && g_audioEnabled) {
            std::lock_guard<std::mutex> lk(g_mpMutex);
            if (g_mpClient) {
                penguinds::OfflineClientSession* cli = g_mpClient.get();
                g_audio->StartExternal(
                    [cli](int16_t* out, int frames) {
                        cli->ReadAudio(out, frames);
                    },
                    static_cast<int>(penguinds::kAudioSampleRate),
                    [cli](int actualRate) {
                        cli->SetOutputSampleRate(actualRate);
                    });
            }
        }
        return;
    }
    if (!g_emu || !g_romLoaded) return;
    g_emu->SetFrameCallback(OnFrameReady);
    g_emulationActive = true;
    if (g_audio && g_audioEnabled) g_audio->Start(g_emu.get());
    g_emu->Start();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_pause(JNIEnv*, jobject) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive = false;
        if (g_audio) g_audio->Stop();
        return;
    }
    if (!g_emu) return;
    g_emu->Pause();
    g_emulationActive = false;
    if (g_audio) g_audio->Stop();
    if (g_mic) g_mic->Stop();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_resume(JNIEnv*, jobject) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive = true;
        if (g_audio && g_audioEnabled) {
            std::lock_guard<std::mutex> lk(g_mpMutex);
            if (g_mpClient) {
                penguinds::OfflineClientSession* cli = g_mpClient.get();
                g_audio->StartExternal(
                    [cli](int16_t* out, int frames) {
                        cli->ReadAudio(out, frames);
                    },
                    static_cast<int>(penguinds::kAudioSampleRate),
                    [cli](int actualRate) {
                        cli->SetOutputSampleRate(actualRate);
                    });
            }
        }
        return;
    }
    if (!g_emu || !g_romLoaded) return;
    g_emulationActive = true;
    if (g_audio && g_audioEnabled) g_audio->Start(g_emu.get());
    g_emu->Resume();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_reset(JNIEnv*, jobject) {
    if (!g_emu || !g_romLoaded) return;
    g_emu->Reset();
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_flushSave(JNIEnv*, jobject) {
    if (!g_emu || !g_romLoaded) return JNI_FALSE;
    return g_emu->FlushSave() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_saveStateToFile(JNIEnv* env, jobject, jstring path) {
    if (!g_emu || !g_romLoaded) return JNI_FALSE;
    return g_emu->SaveStateToFile(ToStd(env, path)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_loadStateFromFile(JNIEnv* env, jobject, jstring path) {
    if (!g_emu || !g_romLoaded) return JNI_FALSE;
    return g_emu->LoadStateFromFile(ToStd(env, path)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_requestScreenshotCapture(JNIEnv*, jobject) {
    g_glRenderer.RequestScreenshotCapture();
}

JNIEXPORT jintArray JNICALL
Java_com_penguinds_emu_NativeBridge_captureScreenshot(JNIEnv* env, jobject) {
    std::vector<int32_t> pixels;
    if (g_glRenderer.CaptureStackedArgb(pixels) && !pixels.empty()) {
        jintArray out = env->NewIntArray(static_cast<jsize>(pixels.size()));
        if (!out) return nullptr;
        env->SetIntArrayRegion(out, 0, static_cast<jsize>(pixels.size()), pixels.data());
        return out;
    }

    jobject target = nullptr;
    jmethodID captureMethod = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_renderTargetMutex);
        if (g_renderTarget && g_captureScreenshotMid) {
            target = env->NewLocalRef(g_renderTarget);
            captureMethod = g_captureScreenshotMid;
        }
    }
    if (!target || !captureMethod) return nullptr;
    auto result = static_cast<jintArray>(env->CallObjectMethod(target, captureMethod));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        result = nullptr;
    }
    env->DeleteLocalRef(target);
    return result;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setButtons(JNIEnv*, jobject, jint mask) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) g_mpClient->SetButtons(static_cast<uint32_t>(mask));
        return;
    }
    if (g_emu) g_emu->SetButtons((uint32_t)mask);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_touch(JNIEnv*, jobject, jint x, jint y, jboolean down) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) g_mpClient->SetTouch(x, y, down == JNI_TRUE);
        return;
    }
    if (!g_emu) return;
    if (down) g_emu->TouchDown(x, y); else g_emu->TouchUp();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFastForward(JNIEnv*, jobject, jboolean on) {
    if (g_mpClientMode.load(std::memory_order_acquire)) return;
    if (g_emu) g_emu->SetFastForward(on);
    if (g_audio) g_audio->SetFastForward(on == JNI_TRUE);
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_getHardwareSummaryJson(JNIEnv* env, jobject, jint thermalStatusHint) {
    const auto info = penguinds::DetectHardwareProfile(
        thermalStatusHint,
        true,
        g_glRenderer.GetMaxTextureSize(),
        g_glRenderer.GetGpuRendererName());
    const std::string recEs = penguinds::FormatRecommendationText(info, true);
    const std::string recEn = penguinds::FormatRecommendationText(info, false);
    const std::string localIp = penguinds::DetectLocalLanIpv4();

    std::ostringstream oss;
    oss << "{"
        << "\"abi\":\"" << JsonEscape(info.abi) << "\","
        << "\"is64Bit\":" << (info.is64Bit ? "true" : "false") << ","
        << "\"jitAvailable\":" << (info.jitAvailable ? "true" : "false") << ","
        << "\"totalCores\":" << info.totalCores << ","
        << "\"fastCores\":" << info.fastCores << ","
        << "\"littleCores\":" << info.littleCores << ","
        << "\"maxFreqKhz\":" << info.maxFreqKhz << ","
        << "\"totalRamMiB\":" << info.totalRamMiB << ","
        << "\"availableRamMiB\":" << info.availableRamMiB << ","
        << "\"thermalStatus\":" << info.thermalStatus << ","
        << "\"maxTempC\":" << info.maxTempC << ","
        << "\"gles3Available\":" << (info.gles3Available ? "true" : "false") << ","
        << "\"glesMaxTextureSize\":" << info.glesMaxTextureSize << ","
        << "\"gpuRenderer\":\"" << JsonEscape(info.gpuRenderer) << "\","
        << "\"recommendedMaxGuests\":" << info.recommendedMaxGuests << ","
        << "\"recommendedProfile\":" << info.recommendedProfile << ","
        << "\"recommendedKeyframeMs\":" << info.recommendedKeyframeMs << ","
        << "\"recommendDelegateAudio\":" << (info.recommendDelegateAudio ? "true" : "false") << ","
        << "\"localIp\":\"" << JsonEscape(localIp) << "\","
        << "\"recommendationEs\":\"" << JsonEscape(recEs) << "\","
        << "\"recommendationEn\":\"" << JsonEscape(recEn) << "\""
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpStartHost(
    JNIEnv* env, jobject,
    jint fd, jstring romName, jstring saveDir, jstring savePath,
    jint guestCount, jint profile,
    jboolean delegateAudioSpu, jboolean adaptiveGuestSkip, jboolean allowSaveTransfer
) {
    if (!g_emu) { close(fd); return env->NewStringUTF("Emulador no inicializado"); }
    if (g_audio) g_audio->Stop();
    g_emulationActive = false;
    g_mpClientMode.store(false, std::memory_order_release);
    if (g_mic) g_mic->Stop();
    g_glRenderer.ResetFrames();

    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) { g_mpClient->Disconnect(false); g_mpClient.reset(); }
        if (g_mpHost) { g_mpHost->Stop(); g_mpHost.reset(); }
    }

    uint32_t rawSize = 0;
    // MAP_PRIVATE con PROT_READ|PROT_WRITE: las paginas fisicas del archivo se comparten
    // sin modificar el .nds en disco y permiten que melonDS re-encripte la secure area (0x4000)
    // o parchee DLDI via Copy-On-Write sin provocar SIGSEGV (SEGV_ACCERR).
    auto rawBuf = ReadWholeFd(fd, rawSize, false);
    close(fd);
    if (!rawBuf) return env->NewStringUTF("No se pudo leer la ROM compartida");

    std::shared_ptr<const uint8_t[]> sharedRom;
    uint32_t paddedSize = 0;
    uint64_t romHash = 0;
    if (!penguinds::PrepareSharedRom(std::move(rawBuf), rawSize, sharedRom, paddedSize, romHash)) {
        return env->NewStringUTF("ROM invalida para modo Host");
    }

    const std::string romNameStr = ToStd(env, romName);
    const std::string saveDirStr = ToStd(env, saveDir);
    const std::string savePathStr = ToStd(env, savePath);

    std::string err;
    penguinds::RomBuffer hostRom = penguinds::MakeSharedRomBuffer(sharedRom, paddedSize);
    if (!g_emu->LoadRom(std::move(hostRom), paddedSize, romNameStr, savePathStr, err)) {
        g_romLoaded = false;
        return env->NewStringUTF(err.c_str());
    }
    g_romLoaded = true;

    const auto hw = penguinds::DetectHardwareProfile();
    penguinds::OfflineHostSession::Config hCfg{};
    hCfg.guestCount = std::clamp<int>(guestCount, 1, 7);
    hCfg.profile = std::clamp<int>(profile, penguinds::kProfileDuo, penguinds::kProfileMax);
    hCfg.keyframeMs = (hCfg.profile == penguinds::kProfileFull) ? 1000 :
                      (hCfg.profile == penguinds::kProfileSquad ? 1500 : 2000);
    hCfg.delegateAudioSpu = (delegateAudioSpu == JNI_TRUE);
    hCfg.adaptiveGuestSkip = (adaptiveGuestSkip == JNI_TRUE);
    hCfg.allowSaveTransfer = (allowSaveTransfer == JNI_TRUE);
    hCfg.romName = romNameStr;
    hCfg.saveDir = saveDirStr;
    hCfg.dataDir = g_lastConfig.dataDir;
    hCfg.baseEmuConfig = g_lastConfig;
    hCfg.sharedRom = sharedRom;
    hCfg.romSize = paddedSize;
    hCfg.romHash = romHash;
    hCfg.socketBufferBytes = hw.netSocketBufferBytes;

    auto host = std::make_unique<penguinds::OfflineHostSession>();
    if (!host->Start(g_emu.get(), hCfg, err)) {
        return env->NewStringUTF(err.c_str());
    }
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        g_mpHost = std::move(host);
    }
    return nullptr;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_mpStopHost(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_mpMutex);
    if (g_mpHost) {
        g_mpHost->Stop();
        g_mpHost.reset();
    }
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_mpIsHostActive(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_mpMutex);
    return (g_mpHost && g_mpHost->IsRunning()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpGetHostStatusJson(JNIEnv* env, jobject) {
    penguinds::HostRoomStatus st{};
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpHost) st = g_mpHost->GetStatus();
    }
    std::ostringstream oss;
    oss << "{"
        << "\"running\":" << (st.running ? "true" : "false") << ","
        << "\"guestCount\":" << st.guestCount << ","
        << "\"connectedGuests\":" << st.connectedGuests << ","
        << "\"profile\":" << st.profile << ","
        << "\"keyframeMs\":" << st.keyframeMs << ","
        << "\"delegateAudioSpu\":" << (st.delegateAudioSpu ? "true" : "false") << ","
        << "\"adaptiveGuestSkip\":" << (st.adaptiveGuestSkip ? "true" : "false") << ","
        << "\"localIp\":\"" << JsonEscape(st.localIp) << "\","
        << "\"romName\":\"" << JsonEscape(st.romName) << "\","
        << "\"slots\":[";
    for (size_t i = 0; i < st.slots.size(); ++i) {
        const auto& s = st.slots[i];
        if (i > 0) oss << ",";
        oss << "{"
            << "\"slot\":" << s.slot << ","
            << "\"connected\":" << (s.connected ? "true" : "false") << ","
            << "\"ready\":" << (s.ready ? "true" : "false") << ","
            << "\"clientIp\":\"" << JsonEscape(s.clientIp) << "\","
            << "\"rttMs\":" << s.rttMs << ","
            << "\"fps\":" << s.fps << ","
            << "\"kbps\":" << s.kbps << ","
            << "\"skippedFrames\":" << s.skippedFrames << ","
            << "\"unackedFrames\":" << s.unackedFrames
            << "}";
    }
    oss << "]}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_mpStartDiscovery(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_mpMutex);
    if (!g_mpClient) {
        g_mpClient = std::make_unique<penguinds::OfflineClientSession>();
    }
    g_mpClient->StartDiscovery(penguinds::kControlPort);
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpGetDiscoveredRoomsJson(JNIEnv* env, jobject) {
    std::vector<penguinds::DiscoveredRoom> rooms;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) rooms = g_mpClient->GetDiscoveredRooms();
    }
    std::ostringstream oss;
    oss << "[";
    for (size_t i = 0; i < rooms.size(); ++i) {
        const auto& r = rooms[i];
        if (i > 0) oss << ",";
        int freeSlots = 0;
        for (int b = 1; b <= 7; ++b) if (r.freeMask & (1u << b)) ++freeSlots;
        oss << "{"
            << "\"hostIp\":\"" << JsonEscape(r.hostIp) << "\","
            << "\"roomId\":" << r.roomId << ","
            << "\"session\":" << r.session << ","
            << "\"romHash\":" << r.romHash << ","
            << "\"freeSlots\":" << freeSlots << ","
            << "\"keyframeMs\":" << r.keyframeMs << ","
            << "\"profile\":" << static_cast<int>(r.profile)
            << "}";
    }
    oss << "]";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpConnectClient(
    JNIEnv* env, jobject,
    jstring hostIp, jlong roomId, jboolean wantSaveOnLeave, jstring saveOutputPath
) {
    if (g_audio) g_audio->Stop();
    if (g_emu) g_emu->Stop();
    g_emulationActive = false;
    g_glRenderer.ResetFrames();
    if (!g_audio) g_audio = std::make_unique<AudioOutput>();

    const auto hw = penguinds::DetectHardwareProfile();
    penguinds::OfflineClientSession::Config cCfg{};
    cCfg.hostIp = ToStd(env, hostIp);
    cCfg.controlPort = penguinds::kControlPort;
    cCfg.mediaPort = 0;
    cCfg.wantSaveOnLeave = (wantSaveOnLeave == JNI_TRUE);
    cCfg.saveOutputPath = ToStd(env, saveOutputPath);
    cCfg.socketBufferBytes = hw.netSocketBufferBytes;

    std::unique_ptr<penguinds::OfflineClientSession> cli;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpHost) { g_mpHost->Stop(); g_mpHost.reset(); }
        if (g_mpClient) { g_mpClient->Disconnect(false); }
        cli = std::make_unique<penguinds::OfflineClientSession>();
    }
    cli->SetFrameCallback(OnRemoteFrame565Ready);
    std::string err;
    if (!cli->Connect(cCfg, static_cast<uint64_t>(roomId), &err)) {
        g_mpClientMode.store(false, std::memory_order_release);
        return env->NewStringUTF(err.empty() ? "No se pudo conectar al Host" : err.c_str());
    }
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        g_mpClient = std::move(cli);
    }
    g_mpClientMode.store(true, std::memory_order_release);
    g_emulationActive = true;
    return nullptr;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_mpDisconnectClient(JNIEnv*, jobject, jboolean requestSave) {
    g_mpClientMode.store(false, std::memory_order_release);
    g_emulationActive = false;
    if (g_audio) g_audio->Stop();
    std::lock_guard<std::mutex> lk(g_mpMutex);
    if (g_mpClient) {
        g_mpClient->Disconnect(requestSave == JNI_TRUE);
        g_mpClient.reset();
    }
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_mpIsClientActive(JNIEnv*, jobject) {
    return g_mpClientMode.load(std::memory_order_acquire) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpGetClientStatusJson(JNIEnv* env, jobject) {
    penguinds::ClientStatus st{};
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) st = g_mpClient->GetStatus();
    }
    std::ostringstream oss;
    oss << "{"
        << "\"state\":" << st.state << ","
        << "\"hostIp\":\"" << JsonEscape(st.hostIp) << "\","
        << "\"slot\":" << st.slot << ","
        << "\"rttMs\":" << st.rttMs << ","
        << "\"videoFps\":" << st.videoFps << ","
        << "\"kbps\":" << st.kbps << ","
        << "\"lastFrameId\":" << st.lastFrameId << ","
        << "\"keyframeRequests\":" << st.keyframeRequests << ","
        << "\"audioDelegatedSpu\":" << (st.audioDelegatedSpu ? "true" : "false") << ","
        << "\"saveTransferred\":" << (st.saveTransferred ? "true" : "false") << ","
        << "\"lastError\":\"" << JsonEscape(st.lastError) << "\""
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_destroy(JNIEnv* env, jobject) {
    g_emulationActive = false;
    g_mpClientMode.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(g_renderTargetMutex);
        if (g_renderTarget) {
            env->DeleteGlobalRef(g_renderTarget);
            g_renderTarget = nullptr;
            g_requestRenderMid = nullptr;
            g_captureScreenshotMid = nullptr;
            g_screenshotReadyMid = nullptr;
        }
    }
    if (g_audio) g_audio->Stop();
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) {
            g_mpClient->Disconnect(false);
            g_mpClient.reset();
        }
        if (g_mpHost) {
            g_mpHost->Stop();
            g_mpHost.reset();
        }
    }
    if (g_emu) {
        if (g_romLoaded) g_emu->FlushSave();
        g_emu->Stop();
    }
    if (g_mic) g_mic->Stop();
    g_glRenderer.ResetFrames();
    g_emu.reset();
    g_audio.reset();
    g_mic.reset();
    g_romLoaded = false;
}

} // extern "C"
