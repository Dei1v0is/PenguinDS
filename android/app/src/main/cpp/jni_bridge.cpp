// Puente JNI: Kotlin (NativeBridge) <-> C++ (penguinds::Emulator + GlRenderer + Oboe)
// Modificado por PenguinDS (2026-12-15): retiro de la seleccion OpenGL del motor; conserva la presentacion GLES.
#include <android/log.h>
#include <EGL/egl.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio_oboe.h"
#include "gl_renderer.h"
#include "ScreenLayout.h"
#include "penguinds/Emulator.h"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS", __VA_ARGS__)

namespace {

JavaVM*                          g_jvm = nullptr;
std::unique_ptr<penguinds::Emulator> g_emu;
std::unique_ptr<AudioOutput>     g_audio;
std::unique_ptr<MicInput>        g_mic;
GlRenderer                       g_glRenderer;
ScreenLayout                     g_screenLayout;
std::mutex                       g_screenLayoutMutex;
bool                             g_screenLayoutReady = false;
bool                             g_romLoaded = false;
std::atomic<bool>                g_audioEnabled{true};
std::atomic<bool>                g_emulationActive{false};
penguinds::Config                    g_lastConfig;

std::mutex g_renderTargetMutex;
jobject    g_renderTarget = nullptr;
jmethodID  g_requestRenderMid = nullptr;
jmethodID  g_captureScreenshotMid = nullptr;
jmethodID  g_screenshotReadyMid = nullptr;
std::mutex g_eglMutex;
EGLDisplay g_emuEglDisplay = EGL_NO_DISPLAY;
EGLContext g_emuEglContext = EGL_NO_CONTEXT;
EGLSurface g_emuEglSurface = EGL_NO_SURFACE;
std::atomic<bool> g_emuEglReady{false};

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
    if (!g_glRenderer.TryRequestRender()) return;

    std::lock_guard<std::mutex> lk(g_renderTargetMutex);
    if (!g_renderTarget || !g_requestRenderMid) return;

    thread_local JniThreadAttacher attacher;
    JNIEnv* env = attacher.Get();
    if (!env) return;

    env->CallVoidMethod(g_renderTarget, g_requestRenderMid);
    if (env->ExceptionCheck()) env->ExceptionClear();
}

bool MakeEmulationEglCurrent() {
    std::lock_guard<std::mutex> lk(g_eglMutex);
    if (!g_emuEglReady.load(std::memory_order_acquire)) return false;
    return eglMakeCurrent(
        g_emuEglDisplay, g_emuEglSurface, g_emuEglSurface, g_emuEglContext) == EGL_TRUE;
}

void ReleaseEmulationEglCurrent() {
    std::lock_guard<std::mutex> lk(g_eglMutex);
    if (g_emuEglDisplay != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_emuEglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
}

bool CreateEmulationEglContext() {
    std::lock_guard<std::mutex> lk(g_eglMutex);
    if (g_emuEglReady.load(std::memory_order_acquire)) return true;

    const EGLDisplay display = eglGetCurrentDisplay();
    const EGLContext shareContext = eglGetCurrentContext();
    if (display == EGL_NO_DISPLAY || shareContext == EGL_NO_CONTEXT) {
        LOGE("Cannot create emulation EGL context: no current GLSurfaceView context");
        return false;
    }

    EGLint configId = 0;
    if (eglQueryContext(display, shareContext, EGL_CONFIG_ID, &configId) != EGL_TRUE) {
        LOGE("Cannot query GLSurfaceView EGL config: 0x%x", eglGetError());
        return false;
    }

    const EGLint configAttrs[] = {EGL_CONFIG_ID, configId, EGL_NONE};
    EGLConfig config = nullptr;
    EGLint configCount = 0;
    if (eglChooseConfig(display, configAttrs, &config, 1, &configCount) != EGL_TRUE ||
        configCount != 1) {
        LOGE("Cannot find GLSurfaceView EGL config %d", configId);
        return false;
    }

    EGLint surfaceType = 0;
    if (eglGetConfigAttrib(display, config, EGL_SURFACE_TYPE, &surfaceType) != EGL_TRUE) {
        LOGE("Cannot query EGL surface capabilities: 0x%x", eglGetError());
        return false;
    }

    EGLSurface surface = EGL_NO_SURFACE;
    if ((surfaceType & EGL_PBUFFER_BIT) != 0) {
        const EGLint pbufferAttrs[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        surface = eglCreatePbufferSurface(display, config, pbufferAttrs);
    }

    const EGLint contextAttrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, shareContext, contextAttrs);
    if (context == EGL_NO_CONTEXT) {
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        LOGE("Cannot create shared GLES context: 0x%x", eglGetError());
        return false;
    }

    g_emuEglDisplay = display;
    g_emuEglContext = context;
    g_emuEglSurface = surface;
    g_emuEglReady.store(true, std::memory_order_release);
    LOGI("Created shared GLES context for the emulation thread");
    return true;
}

void DestroyEmulationEglContext() {
    std::lock_guard<std::mutex> lk(g_eglMutex);
    if (g_emuEglDisplay != EGL_NO_DISPLAY) {
        if (eglGetCurrentContext() == g_emuEglContext) {
            eglMakeCurrent(g_emuEglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        if (g_emuEglSurface != EGL_NO_SURFACE &&
            eglDestroySurface(g_emuEglDisplay, g_emuEglSurface) != EGL_TRUE) {
            LOGE("Failed to destroy emulation EGL surface: 0x%x", eglGetError());
        }
        if (g_emuEglContext != EGL_NO_CONTEXT &&
            eglDestroyContext(g_emuEglDisplay, g_emuEglContext) != EGL_TRUE) {
            LOGE("Failed to destroy emulation EGL context: 0x%x", eglGetError());
        }
    }
    g_emuEglDisplay = EGL_NO_DISPLAY;
    g_emuEglContext = EGL_NO_CONTEXT;
    g_emuEglSurface = EGL_NO_SURFACE;
    g_emuEglReady.store(false, std::memory_order_release);
}

void InstallEmulationEglCallbacks() {
    if (g_emu && g_emuEglReady.load(std::memory_order_acquire)) {
        g_emu->SetGraphicsContextCallbacks(
            MakeEmulationEglCurrent, ReleaseEmulationEglCurrent);
    }
}

void BindMicCallbacks(penguinds::Emulator* emu) {
    if (!emu) return;
    emu->SetMicCallbacks(
        [](int16_t* out, int maxSamples) -> int {
            return g_mic ? g_mic->ReadSamples(out, maxSamples) : 0;
        },
        [](bool active) {
            if (!g_mic) return;
            if (active && g_lastConfig.micSource == penguinds::MicSource::kDevice) {
                g_mic->Start();
            } else {
                g_mic->Stop();
            }
        }
    );
}

void UnmapRomBuffer(uint8_t* data, size_t length) noexcept {
    if (munmap(data, length) != 0) {
        LOGE("UnmapRomBuffer: munmap failed errno=%d", errno);
    }
}

penguinds::RomBuffer ReadWholeFd(int fd, uint32_t& outSize) {
    lseek(fd, 0, SEEK_SET);
    struct stat st{};
    if (fstat(fd, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            LOGE("ReadWholeFd: fd=%d points to a directory, not a ROM file", fd);
            return nullptr;
        }
        if (st.st_size > 0) {
            size_t len = (size_t)st.st_size;
            if (len > 512u * 1024u * 1024u) {
                LOGE("ReadWholeFd: ROM exceeds the 512 MiB core limit");
                return nullptr;
            }
            if (S_ISREG(st.st_mode)) {
                void* mapping = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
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
    // Algunos proveedores de documentos no informan el tamano: leer hasta EOF
    std::vector<uint8_t> v;
    uint8_t tmp[1 << 16];
    for (;;) {
        ssize_t r = read(fd, tmp, sizeof(tmp));
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) {
            LOGE("ReadWholeFd: stream read error errno=%d", errno);
            break;
        }
        if (r == 0) break;
        v.insert(v.end(), tmp, tmp + r);
    }
    if (v.empty()) {
        LOGE("ReadWholeFd: empty or unreadable fd=%d", fd);
        return nullptr;
    }
    auto buf = std::make_unique<uint8_t[]>(v.size());
    std::copy(v.begin(), v.end(), buf.get());
    outSize = (uint32_t)v.size();
    return penguinds::MakeRomBuffer(std::move(buf));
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
#ifdef JIT_ENABLED
    LOGI("Startup: JIT_ENABLED=1 (requested useJit=%d)", useJit ? 1 : 0);
#else
    LOGE("Startup: JIT_ENABLED is NOT defined! JIT disabled at compile time.");
#endif
    g_glRenderer.ResetFrames();
    g_lastConfig.dataDir = ToStd(env, dataDir);
    const std::string username = ToStd(env, firmwareUsername);
    g_lastConfig.firmwareUsername = username.empty() ? "PenguinDS" : username;
    g_lastConfig.useJit = (useJit == JNI_TRUE);
    g_lastConfig.threadedRender = true;
    g_emu = std::make_unique<penguinds::Emulator>(g_lastConfig);
    InstallEmulationEglCallbacks();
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
    jboolean keepMainScreenTop,
    jboolean includeSavestateSram,
    jint frameSkipMode,
    jint maxConsecutiveFrameSkips,
    jboolean safeFrameSkip,
    jint fastForwardMultiplier,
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
    g_lastConfig.keepMainScreenTop = (keepMainScreenTop == JNI_TRUE);
    g_lastConfig.includeSavestateSram = (includeSavestateSram == JNI_TRUE);
    g_lastConfig.frameSkipMode = static_cast<penguinds::FrameSkipMode>(
        std::clamp<int>(frameSkipMode, 0, 2));
    g_lastConfig.maxConsecutiveFrameSkips = std::clamp<int>(maxConsecutiveFrameSkips, 0, 9);
    g_lastConfig.safeFrameSkip = (safeFrameSkip == JNI_TRUE);
    g_lastConfig.fastForwardMultiplier = fastForwardMultiplier;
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
    g_lastConfig.micSource = static_cast<penguinds::MicSource>(std::clamp<int>(micSource, 0, 2));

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
    g_lastConfig.micSource = static_cast<penguinds::MicSource>(std::clamp<int>(micSource, 0, 2));
    if (g_emu) g_emu->SetMicSource(g_lastConfig.micSource);
    if (g_mic && g_lastConfig.micSource != penguinds::MicSource::kDevice) {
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
Java_com_penguinds_emu_NativeBridge_getFrameTimeP95Ms(JNIEnv*, jobject) {
    return g_emu ? g_emu->GetCurrentFrameTimeP95Ms() : 0.0f;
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
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceCreated(JNIEnv*, jobject) {
    g_glRenderer.OnSurfaceCreated();
    CreateEmulationEglContext();
    InstallEmulationEglCallbacks();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceChanged(JNIEnv*, jobject, jint width, jint height) {
    g_glRenderer.OnSurfaceChanged(width, height);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlDrawFrame(JNIEnv* env, jobject) {
    const int64_t drawNs = g_glRenderer.OnDrawFrame(!g_emulationActive.load());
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
    if (!g_emu || !g_romLoaded) return;
    g_emu->SetFrameCallback(OnFrameReady);
    g_emulationActive = true;
    if (g_audio && g_audioEnabled) g_audio->Start(g_emu.get());
    g_emu->Start();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_pause(JNIEnv*, jobject) {
    if (!g_emu) return;
    g_emu->Pause();
    g_emulationActive = false;
    if (g_audio) g_audio->Stop();
    if (g_mic) g_mic->Stop();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_resume(JNIEnv*, jobject) {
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
    if (g_emu) g_emu->SetButtons((uint32_t)mask);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_touch(JNIEnv*, jobject, jint x, jint y, jboolean down) {
    if (!g_emu) return;
    if (down) g_emu->TouchDown(x, y); else g_emu->TouchUp();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFastForward(JNIEnv*, jobject, jboolean on) {
    if (g_emu) g_emu->SetFastForward(on);
    if (g_audio) g_audio->SetFastForward(on == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_destroy(JNIEnv* env, jobject) {
    g_emulationActive = false;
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
    if (g_mic) g_mic->Stop();
    if (g_audio) g_audio->Stop();
    if (g_emu) {
        if (g_romLoaded) g_emu->FlushSave();
        g_emu->Stop();
    }
    g_glRenderer.ResetFrames();
    g_emu.reset();
    DestroyEmulationEglContext();
    g_audio.reset();
    g_mic.reset();
    g_romLoaded = false;
}

} // extern "C"
