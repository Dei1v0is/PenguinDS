// Puente JNI: Kotlin (NativeBridge) <-> C++ (penguinds::Emulator + GlRenderer + Oboe)
// Modificado por PenguinDS (2026-12-15): retiro de la seleccion OpenGL del motor; conserva la presentacion GLES.
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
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
#include "diagnostics_native.h"
#include "gl_renderer.h"
#include "ScreenLayout.h"
#include "penguinds/Emulator.h"
#include "penguinds/Benchmark.h"
#include "penguinds/Capacity.h"
#include "penguinds/HardwareProfile.h"
#include "penguinds/OfflineMultiplayer.h"

#include <sstream>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS", __VA_ARGS__)

namespace {

// Jerarquia de bloqueos en jni_bridge.cpp (sin inversiones ni bloqueos anidados en rutas calientes):
// 1. g_corePtrMutex (hoja): SOLO para copiar shared_ptr de g_emu / g_audio / g_mic.
//    NUNCA se mantiene durante Stop(), join(), FlushSave(), LoadRom() ni llamadas a g_mpMutex/g_renderTargetMutex.
// 2. g_mpMutex: lifetime de g_mpHost / g_mpClient.
// 3. g_renderTargetMutex: callbacks Java de GameLayout.
// 4. g_videoSurfaceMutex: SurfaceTexture / ANativeWindow OES.
JavaVM*                                       g_jvm = nullptr;
std::mutex                                    g_corePtrMutex;
std::shared_ptr<penguinds::Emulator>          g_emu;
std::shared_ptr<AudioOutput>                  g_audio;
std::shared_ptr<MicInput>                     g_mic;
std::mutex                                    g_micFallbackMutex;
jclass                                        g_micFallbackCls = nullptr;
jmethodID                                     g_micFallbackStartMid = nullptr;
jmethodID                                     g_micFallbackStopMid = nullptr;
std::unique_ptr<penguinds::OfflineHostSession> g_mpHost;
std::unique_ptr<penguinds::OfflineClientSession> g_mpClient;
std::mutex                                    g_mpMutex;
std::atomic<bool>                             g_mpClientMode{false};
std::unique_ptr<penguinds::BenchmarkEngine>   g_benchmark;
std::mutex                                    g_benchmarkMutex;
GlRenderer                                    g_glRenderer;
ScreenLayout                                  g_screenLayout;
std::mutex                                    g_screenLayoutMutex;
bool                                          g_screenLayoutReady = false;
std::atomic<bool>                             g_romLoaded{false};
std::atomic<bool>                             g_audioEnabled{true};
std::atomic<bool>                             g_emulationActive{false};
std::atomic<bool>                             g_micPermissionGranted{false};
// Copia atomica de micSource: el callback de micro corre en el hilo de audio/emulacion
// mientras la UI puede cambiar la fuente desde configureEngine/setMicSource.
std::atomic<int>                              g_micSource{static_cast<int>(penguinds::MicSource::kSilence)};
std::atomic<bool>                             g_micRequestedByCore{false};
std::mutex                                    g_configStateMutex;
penguinds::Config                             g_lastConfig;

std::shared_ptr<penguinds::Emulator> AcquireEmu() {
    std::lock_guard<std::mutex> lk(g_corePtrMutex);
    return g_emu;
}

std::shared_ptr<AudioOutput> AcquireAudio() {
    std::lock_guard<std::mutex> lk(g_corePtrMutex);
    return g_audio;
}

std::shared_ptr<MicInput> AcquireMic() {
    std::lock_guard<std::mutex> lk(g_corePtrMutex);
    return g_mic;
}

penguinds::Config CopyLastConfig() {
    std::lock_guard<std::mutex> lk(g_configStateMutex);
    return g_lastConfig;
}

uint64_t HashEphemeralId(uint64_t raw) noexcept {
    uint64_t h = raw ^ penguinds::diag::SessionAnonSalt();
    h *= 0x9E3779B97F4A7C15ULL;
    h ^= (h >> 30);
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= (h >> 27);
    return h;
}

std::mutex g_renderTargetMutex;
jobject    g_renderTarget = nullptr;
jmethodID  g_requestRenderMid = nullptr;
jmethodID  g_captureScreenshotMid = nullptr;
jmethodID  g_screenshotReadyMid = nullptr;

// v3: superficie SurfaceTexture/ANativeWindow para el decoder H.264 HardwareH264Decoder.
// La textura OES vive en el contexto GL de GlRenderer; SurfaceTexture.updateTexImage()
// y getTransformMatrix() se invocan en el hilo GL dentro de onGlDrawFrame.
std::mutex     g_videoSurfaceMutex;
jobject        g_videoSurfaceTexture = nullptr;
jobject        g_videoSurfaceObj = nullptr;
ANativeWindow* g_videoWindow = nullptr;
std::atomic<bool> g_useOesVideo{false};
std::atomic<bool> g_oesHasValidFrame{false};
std::atomic<int>  g_oesFramePending{0};
std::mutex        g_hwExtrasMutex;
penguinds::HardwareExtras g_lastHwExtras{};
jmethodID      g_stUpdateTexImageMid = nullptr;
jmethodID      g_stGetTransformMatrixMid = nullptr;
jmethodID      g_stSetDefaultBufferSizeMid = nullptr;
jfloatArray    g_stMatrixArr = nullptr;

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
    g_useOesVideo.store(false, std::memory_order_release);
    g_oesHasValidFrame.store(false, std::memory_order_release);
    g_oesFramePending.store(0, std::memory_order_release);
    g_glRenderer.SetVideoOesActive(false);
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

// Se llama desde el hilo de red del cliente al decodificar un AU H.264 hacia SurfaceTexture.
// La textura OES solo se activa en GlRenderer tras el primer updateTexImage() exitoso.
void OnRemoteH264Ready() {
    g_oesFramePending.fetch_add(1, std::memory_order_release);
    g_useOesVideo.store(true, std::memory_order_release);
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

// Debe llamarse con g_videoSurfaceMutex tomado.
void ReleaseVideoSurfaceLocked(JNIEnv* env) {
    {
        std::lock_guard<std::mutex> mlk(g_mpMutex);
        if (g_mpClient) g_mpClient->SetVideoSurface(nullptr);
    }
    if (env && g_videoSurfaceObj) {
        jclass cls = env->GetObjectClass(g_videoSurfaceObj);
        if (cls) {
            jmethodID relMid = env->GetMethodID(cls, "release", "()V");
            if (env->ExceptionCheck()) { env->ExceptionClear(); relMid = nullptr; }
            if (relMid) {
                env->CallVoidMethod(g_videoSurfaceObj, relMid);
                if (env->ExceptionCheck()) env->ExceptionClear();
            }
            env->DeleteLocalRef(cls);
        }
    }
    if (g_videoWindow) {
        ANativeWindow_release(g_videoWindow);
        g_videoWindow = nullptr;
    }
    if (env) {
        if (g_videoSurfaceObj) {
            env->DeleteGlobalRef(g_videoSurfaceObj);
            g_videoSurfaceObj = nullptr;
        }
        if (g_videoSurfaceTexture) {
            env->DeleteGlobalRef(g_videoSurfaceTexture);
            g_videoSurfaceTexture = nullptr;
        }
        if (g_stMatrixArr) {
            env->DeleteGlobalRef(g_stMatrixArr);
            g_stMatrixArr = nullptr;
        }
    }
    g_stUpdateTexImageMid = nullptr;
    g_stGetTransformMatrixMid = nullptr;
    g_stSetDefaultBufferSizeMid = nullptr;
    g_useOesVideo.store(false, std::memory_order_release);
    g_oesHasValidFrame.store(false, std::memory_order_release);
    g_oesFramePending.store(0, std::memory_order_release);
    g_glRenderer.SetVideoOesActive(false);
}

void ReleaseVideoSurface(JNIEnv* env) {
    std::lock_guard<std::mutex> vlk(g_videoSurfaceMutex);
    ReleaseVideoSurfaceLocked(env);
}

// Crea SurfaceTexture(texName OES) + Surface + ANativeWindow en el hilo GL.
void CreateVideoSurface(JNIEnv* env) {
    if (!env) return;
    std::lock_guard<std::mutex> vlk(g_videoSurfaceMutex);
    ReleaseVideoSurfaceLocked(env);

    const GLuint texName = g_glRenderer.GetVideoOesTextureName();
    if (texName == 0) {
        LOGI("Sin textura OES aun; no se crea SurfaceTexture para H.264");
        return;
    }

    jclass stCls = env->FindClass("android/graphics/SurfaceTexture");
    if (!stCls) { if (env->ExceptionCheck()) env->ExceptionClear(); return; }
    jmethodID stCtor = env->GetMethodID(stCls, "<init>", "(I)V");
    if (!stCtor) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(stCls);
        return;
    }
    jobject stLocal = env->NewObject(stCls, stCtor, static_cast<jint>(texName));
    if (!stLocal) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(stCls);
        return;
    }
    g_stUpdateTexImageMid = env->GetMethodID(stCls, "updateTexImage", "()V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_stUpdateTexImageMid = nullptr; }
    g_stGetTransformMatrixMid = env->GetMethodID(stCls, "getTransformMatrix", "([F)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_stGetTransformMatrixMid = nullptr; }
    g_stSetDefaultBufferSizeMid = env->GetMethodID(stCls, "setDefaultBufferSize", "(II)V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); g_stSetDefaultBufferSizeMid = nullptr; }
    if (g_stSetDefaultBufferSizeMid) {
        env->CallVoidMethod(stLocal, g_stSetDefaultBufferSizeMid, 256, 384);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(stCls);

    jobject stGlobal = env->NewGlobalRef(stLocal);
    env->DeleteLocalRef(stLocal);
    if (!stGlobal) return;

    jclass surfCls = env->FindClass("android/view/Surface");
    if (!surfCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteGlobalRef(stGlobal);
        return;
    }
    jmethodID surfCtor = env->GetMethodID(surfCls, "<init>",
                                          "(Landroid/graphics/SurfaceTexture;)V");
    if (!surfCtor) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteLocalRef(surfCls);
        env->DeleteGlobalRef(stGlobal);
        return;
    }
    jobject surfLocal = env->NewObject(surfCls, surfCtor, stGlobal);
    env->DeleteLocalRef(surfCls);
    if (!surfLocal) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteGlobalRef(stGlobal);
        return;
    }
    ANativeWindow* win = ANativeWindow_fromSurface(env, surfLocal);
    if (!win) {
        env->DeleteLocalRef(surfLocal);
        env->DeleteGlobalRef(stGlobal);
        return;
    }
    g_videoSurfaceTexture = stGlobal;
    g_videoSurfaceObj = env->NewGlobalRef(surfLocal);
    env->DeleteLocalRef(surfLocal);
    g_videoWindow = win;
    {
        jfloatArray localMat = env->NewFloatArray(16);
        if (localMat) {
            g_stMatrixArr = static_cast<jfloatArray>(env->NewGlobalRef(localMat));
            env->DeleteLocalRef(localMat);
        }
    }
    {
        std::lock_guard<std::mutex> mlk(g_mpMutex);
        if (g_mpClient) g_mpClient->SetVideoSurface(g_videoWindow);
    }
    LOGI("SurfaceTexture OES creada para H.264 (tex=%u)", texName);
}

void UpdateVideoOesTexture(JNIEnv* env) {
    if (!env) return;
    const int pending = g_oesFramePending.exchange(0, std::memory_order_acq_rel);
    if (pending <= 0) return;
    jobject st = nullptr;
    jmethodID updMid = nullptr;
    jmethodID matMid = nullptr;
    jfloatArray matArr = nullptr;
    {
        std::lock_guard<std::mutex> vlk(g_videoSurfaceMutex);
        if (!g_videoSurfaceTexture) return;
        st = env->NewLocalRef(g_videoSurfaceTexture);
        updMid = g_stUpdateTexImageMid;
        matMid = g_stGetTransformMatrixMid;
        if (g_stMatrixArr) matArr = static_cast<jfloatArray>(env->NewLocalRef(g_stMatrixArr));
    }
    if (!st) {
        if (matArr) env->DeleteLocalRef(matArr);
        return;
    }
    bool updatedAny = false;
    if (updMid) {
        // Consumir hasta 4 buffers acumulados para presentar siempre el frame mas reciente
        // y no bloquear la cola de salida del decoder H.264.
        const int loops = std::clamp(pending, 1, 4);
        for (int i = 0; i < loops; ++i) {
            env->CallVoidMethod(st, updMid);
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                break;
            }
            updatedAny = true;
        }
    }
    if (!updatedAny) {
        if (matArr) env->DeleteLocalRef(matArr);
        env->DeleteLocalRef(st);
        if (!g_oesHasValidFrame.load(std::memory_order_acquire)) {
            g_glRenderer.SetVideoOesActive(false);
        }
        return;
    }
    if (matMid && matArr) {
        env->CallVoidMethod(st, matMid, matArr);
        if (!env->ExceptionCheck()) {
            float m[16]{};
            env->GetFloatArrayRegion(matArr, 0, 16, m);
            g_glRenderer.SetVideoOesTransform(m);
        } else {
            env->ExceptionClear();
        }
    }
    if (matArr) env->DeleteLocalRef(matArr);
    env->DeleteLocalRef(st);
    g_oesHasValidFrame.store(true, std::memory_order_release);
    if (g_useOesVideo.load(std::memory_order_acquire)) {
        g_glRenderer.SetVideoOesActive(true);
    }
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

void ReleaseMicFallbackClassLocked(JNIEnv* env) {
    if (env && g_micFallbackCls) {
        env->DeleteGlobalRef(g_micFallbackCls);
    }
    g_micFallbackCls = nullptr;
    g_micFallbackStartMid = nullptr;
    g_micFallbackStopMid = nullptr;
}

void CacheMicFallbackClass(JNIEnv* env) {
    if (!env) return;
    std::lock_guard<std::mutex> lk(g_micFallbackMutex);
    ReleaseMicFallbackClassLocked(env);
    jclass localCls = env->FindClass("com/penguinds/emu/MicCaptureFallback");
    if (!localCls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        LOGE("MicCaptureFallback: no se encontro la clase Java");
        return;
    }
    jmethodID startMid = env->GetStaticMethodID(localCls, "start", "()V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); startMid = nullptr; }
    jmethodID stopMid = env->GetStaticMethodID(localCls, "stop", "()V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); stopMid = nullptr; }
    if (startMid && stopMid) {
        g_micFallbackCls = static_cast<jclass>(env->NewGlobalRef(localCls));
        g_micFallbackStartMid = startMid;
        g_micFallbackStopMid = stopMid;
    } else {
        LOGE("MicCaptureFallback: no se encontraron los metodos start/stop");
    }
    env->DeleteLocalRef(localCls);
}

void InvokeMicFallback(bool start) {
    JniThreadAttacher attacher;
    JNIEnv* env = attacher.Get();
    if (!env) return;
    jclass localCls = nullptr;
    jmethodID mid = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_micFallbackMutex);
        if (!g_micFallbackCls) return;
        mid = start ? g_micFallbackStartMid : g_micFallbackStopMid;
        if (!mid) return;
        localCls = static_cast<jclass>(env->NewLocalRef(g_micFallbackCls));
    }
    if (!localCls) return;
    env->CallStaticVoidMethod(localCls, mid);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(localCls);
}

void BindMicCallbacks(const std::shared_ptr<penguinds::Emulator>& emu,
                      const std::shared_ptr<MicInput>& mic) {
    if (mic) {
        mic->SetJavaFallbackCallback([](bool start) {
            InvokeMicFallback(start);
        });
    }
    if (!emu) return;
    emu->SetMicCallbacks(
        [](int16_t* out, int maxSamples) -> int {
            auto m = AcquireMic();
            return m ? m->ReadSamples(out, maxSamples) : 0;
        },
        [](bool active) {
            g_micRequestedByCore.store(active, std::memory_order_release);
            auto m = AcquireMic();
            if (!m) return;
            const bool useDevice =
                g_micSource.load(std::memory_order_relaxed) == static_cast<int>(penguinds::MicSource::kDevice);
            const bool permOk = g_micPermissionGranted.load(std::memory_order_acquire);
            if (active && useDevice) {
                if (permOk && g_emulationActive.load(std::memory_order_acquire)) {
                    m->Start();
                    penguinds::diag::RecordEvent(penguinds::diag::kEventMic, 1, "mic_start", "core_request");
                } else {
                    m->SetPermissionDenied(!permOk);
                    penguinds::diag::RecordEvent(penguinds::diag::kEventMic, 4, "mic_blocked", permOk ? "inactive" : "no_permission");
                }
            } else if (useDevice) {
                m->RequestStopDelayed();
                penguinds::diag::RecordEvent(penguinds::diag::kEventMic, 0, "mic_idle_close", "core_release");
            } else {
                m->Stop();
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
    if (!env || !s) return {};
    const char* c = env->GetStringUTFChars(s, nullptr);
    if (!c) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return {};
    }
    std::string out(c);
    env->ReleaseStringUTFChars(s, c);
    return out;
}

std::string BuildGateResultJson(const penguinds::BenchmarkGateResult& gate) {
    std::ostringstream oss;
    oss << "{\"allowed\":" << (gate.allowed ? "true" : "false")
        << ",\"reasonCode\":\"" << JsonEscape(gate.reasonCode) << "\""
        << ",\"reasonEs\":\"" << JsonEscape(gate.reasonEs) << "\""
        << ",\"reasonEn\":\"" << JsonEscape(gate.reasonEn) << "\"}";
    return oss.str();
}

std::string BuildStartResultJson(bool ok, const std::string& reasonCode,
                                 const std::string& reasonEs, const std::string& reasonEn) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (ok ? "true" : "false")
        << ",\"reasonCode\":\"" << JsonEscape(reasonCode) << "\""
        << ",\"reasonEs\":\"" << JsonEscape(reasonEs) << "\""
        << ",\"reasonEn\":\"" << JsonEscape(reasonEn) << "\"}";
    return oss.str();
}

jlong ComputeRomHashFd(int fd, bool* ok) {
    if (ok) *ok = false;
#if defined(__linux__) || defined(__ANDROID__)
    struct stat st{};
    if (::fstat(fd, &st) != 0 || S_ISDIR(st.st_mode) || st.st_size < 0x200) return 0;
    if (::lseek(fd, 0, SEEK_SET) < 0) return 0;
    std::vector<std::uint8_t> buf(64 * 1024);
    penguinds::RomHasher hasher;
    std::uint64_t totalRead = 0;
    for (;;) {
        const ssize_t r = ::read(fd, buf.data(), buf.size());
        if (r < 0 && errno == EINTR) continue;
        if (r < 0) return 0;
        if (r == 0) break;
        hasher.Update(buf.data(), static_cast<std::size_t>(r));
        totalRead += static_cast<std::uint64_t>(r);
    }
    if (totalRead < 0x200) return 0;
    if (ok) *ok = true;
    return static_cast<jlong>(hasher.Finish());
#else
    (void)fd;
    return 0;
#endif
}

std::string BuildHardwareSummaryJson(int thermalStatusHint, const std::string& extrasJson) {
    const penguinds::HardwareExtras extras = penguinds::ParseHardwareExtrasJson(extrasJson);
    if (!extrasJson.empty() && extrasJson.find('{') != std::string::npos) {
        std::lock_guard<std::mutex> lk(g_hwExtrasMutex);
        g_lastHwExtras = extras;
    }
    const auto info = penguinds::DetectHardwareProfile(
        extras,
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
        << "\"deviceModel\":\"" << JsonEscape(info.deviceModel) << "\","
        << "\"socModel\":\"" << JsonEscape(info.socModel) << "\","
        << "\"coreVersion\":\"" << JsonEscape(info.coreVersion) << "\","
        << "\"coreCommit\":\"" << JsonEscape(info.coreCommit) << "\","
        << "\"kernelRelease\":\"" << JsonEscape(info.kernelRelease) << "\","
        << "\"kernelVersion\":\"" << JsonEscape(info.kernelVersion) << "\","
        << "\"totalCores\":" << info.totalCores << ","
        << "\"fastCores\":" << info.fastCores << ","
        << "\"littleCores\":" << info.littleCores << ","
        << "\"maxFreqKhz\":" << info.maxFreqKhz << ","
        << "\"coreCapacityCount\":" << info.coreCapacityCount << ","
        << "\"coreCapacity\":[";
    for (int i = 0; i < info.coreCapacityCount; ++i) {
        if (i > 0) oss << ",";
        oss << info.coreCapacity[i];
    }
    oss << "],\"coreMaxFreqKhz\":[";
    for (int i = 0; i < info.coreCapacityCount; ++i) {
        if (i > 0) oss << ",";
        oss << info.coreMaxFreqKhz[i];
    }
    oss << "],"
        << "\"totalRamMiB\":" << info.totalRamMiB << ","
        << "\"availableRamMiB\":" << info.availableRamMiB << ","
        << "\"thermalStatus\":" << info.thermalStatus << ","
        << "\"maxTempC\":" << info.maxTempC << ","
        << "\"batterySaver\":" << (info.batterySaver ? "true" : "false") << ","
        << "\"thermalHeadroom\":" << info.thermalHeadroom << ","
        << "\"gles3Available\":" << (info.gles3Available ? "true" : "false") << ","
        << "\"glesMaxTextureSize\":" << info.glesMaxTextureSize << ","
        << "\"gpuRenderer\":\"" << JsonEscape(info.gpuRenderer) << "\","
        << "\"avcEncoders\":" << info.avcEncoders << ","
        << "\"avcDecoders\":" << info.avcDecoders << ","
        << "\"avcHardwareEncoders\":" << info.avcHardwareEncoders << ","
        << "\"avcHardwareDecoders\":" << info.avcHardwareDecoders << ","
        << "\"avcEncoderMaxInstances\":" << info.avcEncoderMaxInstances << ","
        << "\"avcDecoderMaxInstances\":" << info.avcDecoderMaxInstances << ","
        << "\"avcDecoderLowLatency\":" << (info.avcDecoderLowLatency ? "true" : "false") << ","
        << "\"avcHardwareEncoderAvailable\":" << (info.avcHardwareEncoderAvailable ? "true" : "false") << ","
        << "\"avcHardwareDecoderAvailable\":" << (info.avcHardwareDecoderAvailable ? "true" : "false") << ","
        << "\"avcEncoderName\":\"" << JsonEscape(info.avcEncoderName) << "\","
        << "\"avcDecoderName\":\"" << JsonEscape(info.avcDecoderName) << "\","
        << "\"measured\":false,"
        << "\"recommendationSource\":\"estimated\","
        << "\"recommendedMaxGuests\":" << info.recommendedMaxGuests << ","
        << "\"recommendedProfile\":" << info.recommendedProfile << ","
        << "\"recommendedKeyframeMs\":" << info.recommendedKeyframeMs << ","
        << "\"recommendDelegateAudio\":" << (info.recommendDelegateAudio ? "true" : "false") << ","
        << "\"netSocketBufferBytes\":" << info.netSocketBufferBytes << ","
        << "\"maxVideoEncodeThreads\":" << info.maxVideoEncodeThreads << ","
        << "\"localIp\":\"" << JsonEscape(localIp) << "\","
        << "\"recommendationEs\":\"" << JsonEscape(recEs) << "\","
        << "\"recommendationEn\":\"" << JsonEscape(recEn) << "\""
        << "}";
    return oss.str();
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
    penguinds::Config cfgCopy;
    {
        std::lock_guard<std::mutex> lk(g_configStateMutex);
        g_lastConfig.dataDir = ToStd(env, dataDir);
        const std::string username = ToStd(env, firmwareUsername);
        g_lastConfig.firmwareUsername = username.empty() ? "PenguinDS" : username;
        g_lastConfig.useJit = (useJit == JNI_TRUE);
        g_lastConfig.threadedRender = true;
        cfgCopy = g_lastConfig;
    }
    auto newEmu = std::make_shared<penguinds::Emulator>(cfgCopy);
    auto newAudio = std::make_shared<AudioOutput>();
    CacheMicFallbackClass(env);
    auto newMic = std::make_shared<MicInput>();
    newMic->SetPermissionDenied(!g_micPermissionGranted.load(std::memory_order_acquire));
    newMic->SetJavaFallbackCallback([](bool start) {
        InvokeMicFallback(start);
    });
    std::shared_ptr<penguinds::Emulator> oldEmu;
    std::shared_ptr<AudioOutput> oldAudio;
    std::shared_ptr<MicInput> oldMic;
    {
        std::lock_guard<std::mutex> lk(g_corePtrMutex);
        oldEmu = std::move(g_emu);
        oldAudio = std::move(g_audio);
        oldMic = std::move(g_mic);
        g_emu = newEmu;
        g_audio = newAudio;
        g_mic = newMic;
    }
    if (oldAudio) oldAudio->Stop();
    if (oldMic) oldMic->Stop();
    if (oldEmu) oldEmu->Stop();
    oldAudio.reset();
    oldMic.reset();
    oldEmu.reset();
    BindMicCallbacks(newEmu, newMic);
    g_romLoaded.store(false, std::memory_order_release);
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
    const int clampedMicSource = std::clamp<int>(micSource, 0, 2);
    penguinds::Config cfgCopy;
    {
        std::lock_guard<std::mutex> lk(g_configStateMutex);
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
        g_audioEnabled.store(audioEnabled == JNI_TRUE, std::memory_order_release);
        g_lastConfig.syncRtc = (syncRtc == JNI_TRUE);
        g_lastConfig.firmwareUsername = username.empty() ? "PenguinDS" : username;
        g_lastConfig.firmwareLanguage = std::clamp<int>(firmwareLanguage, 0, 5);
        g_lastConfig.firmwareBirthdayMonth = std::clamp<int>(firmwareBirthdayMonth, 1, 12);
        g_lastConfig.firmwareBirthdayDay = std::clamp<int>(firmwareBirthdayDay, 1, 31);
        g_lastConfig.firmwareFavoriteColor = std::clamp<int>(firmwareFavoriteColor, 0, 15);
        g_lastConfig.arm9BiosPath = ToStd(env, arm9BiosPath);
        g_lastConfig.arm7BiosPath = ToStd(env, arm7BiosPath);
        g_lastConfig.firmwarePath = ToStd(env, firmwarePath);
        g_lastConfig.micSource = static_cast<penguinds::MicSource>(clampedMicSource);
        cfgCopy = g_lastConfig;
    }
    g_micSource.store(clampedMicSource, std::memory_order_relaxed);

    auto emu = AcquireEmu();
    auto audio = AcquireAudio();
    auto mic = AcquireMic();
    if (emu) {
        emu->ApplyConfig(cfgCopy);
    }
    if (audio) {
        audio->SetVolume(audioVolume);
        audio->SetLatencyMode(audioLatency);
        if (g_romLoaded.load(std::memory_order_acquire) &&
            g_emulationActive.load(std::memory_order_acquire)) {
            if (g_audioEnabled.load(std::memory_order_acquire)) audio->Start(emu.get());
            else audio->Stop();
        }
    }
    if (mic) {
        const bool permOk = g_micPermissionGranted.load(std::memory_order_acquire);
        mic->SetPermissionDenied(!permOk);
        if (cfgCopy.micSource == penguinds::MicSource::kDevice && permOk) {
            if (g_emulationActive.load(std::memory_order_acquire) &&
                g_micRequestedByCore.load(std::memory_order_acquire)) {
                mic->Start();
            }
        } else {
            mic->Stop();
        }
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFirmwareUsername(JNIEnv* env, jobject, jstring username) {
    const std::string name = ToStd(env, username);
    std::string finalName;
    {
        std::lock_guard<std::mutex> lk(g_configStateMutex);
        g_lastConfig.firmwareUsername = name.empty() ? "PenguinDS" : name;
        finalName = g_lastConfig.firmwareUsername;
    }
    if (auto emu = AcquireEmu()) {
        emu->SetFirmwareUsername(finalName);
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
    g_glRenderer.SetScreenTransforms(packed.data(), length, 0, 0);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setScreenTransformsWithViewport(
    JNIEnv* env, jobject, jfloatArray transforms, jint baseWidth, jint baseHeight
) {
    if (!transforms) return;
    const jsize length = env->GetArrayLength(transforms);
    if (length < 1 || length > 22) return;
    std::vector<float> packed(static_cast<size_t>(length));
    env->GetFloatArrayRegion(transforms, 0, length, packed.data());
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return;
    }
    g_glRenderer.SetScreenTransforms(packed.data(), length, baseWidth, baseHeight);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setAudioVolume(JNIEnv*, jobject, jint volumePercent) {
    if (auto audio = AcquireAudio()) audio->SetVolume(volumePercent);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setAudioLatency(JNIEnv*, jobject, jint latencyMode) {
    if (auto audio = AcquireAudio()) audio->SetLatencyMode(latencyMode);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setMicSource(JNIEnv*, jobject, jint micSource) {
    const int clampedMicSource = std::clamp<int>(micSource, 0, 2);
    const auto srcEnum = static_cast<penguinds::MicSource>(clampedMicSource);
    {
        std::lock_guard<std::mutex> lk(g_configStateMutex);
        g_lastConfig.micSource = srcEnum;
    }
    g_micSource.store(clampedMicSource, std::memory_order_relaxed);
    if (auto emu = AcquireEmu()) emu->SetMicSource(srcEnum);
    if (auto mic = AcquireMic()) {
        const bool permOk = g_micPermissionGranted.load(std::memory_order_acquire);
        mic->SetPermissionDenied(!permOk);
        if (clampedMicSource == static_cast<int>(penguinds::MicSource::kDevice) && permOk) {
            if (g_emulationActive.load(std::memory_order_acquire) &&
                g_micRequestedByCore.load(std::memory_order_acquire)) {
                mic->Start();
            }
        } else {
            mic->Stop();
        }
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setMicPermissionGranted(JNIEnv*, jobject, jboolean granted) {
    const bool ok = (granted == JNI_TRUE);
    g_micPermissionGranted.store(ok, std::memory_order_release);
    penguinds::diag::RecordEvent(penguinds::diag::kEventMic, ok ? 1 : 0, "mic_permission", ok ? "granted" : "denied");
    if (auto mic = AcquireMic()) {
        mic->SetPermissionDenied(!ok);
        if (ok &&
            g_emulationActive.load(std::memory_order_acquire) &&
            g_micRequestedByCore.load(std::memory_order_acquire) &&
            g_micSource.load(std::memory_order_relaxed) == static_cast<int>(penguinds::MicSource::kDevice)) {
            mic->Start();
        }
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onMicFallbackStateChanged(
    JNIEnv*, jobject, jboolean active, jint errorCode
) {
    if (auto mic = AcquireMic()) {
        mic->NotifyJavaFallbackState(active == JNI_TRUE, static_cast<int>(errorCode));
    }
    if (errorCode != 0) {
        penguinds::diag::RecordEvent(penguinds::diag::kEventMic, errorCode, "mic_fallback_error", "audiorecord");
    } else {
        penguinds::diag::RecordEvent(penguinds::diag::kEventMic, active == JNI_TRUE ? 3 : 0, "mic_fallback_state", active == JNI_TRUE ? "active" : "stopped");
    }
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getMicStatusCode(JNIEnv*, jobject) {
    if (auto mic = AcquireMic()) return static_cast<jint>(mic->GetStatusCode());
    return 0;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getEmuFps(JNIEnv*, jobject) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        return g_mpClient ? g_mpClient->GetStatus().videoFps : 0.0f;
    }
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentEmuFps() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getPresentFps(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentPresentFps() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeAverageMs(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentFrameTimeAverageMs() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP50Ms(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentFrameTimeP50Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP95Ms(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentFrameTimeP95Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getFrameTimeP99Ms(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentFrameTimeP99Ms() : 0.0f;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getCpuBusyPercent(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetCurrentCpuBusyPercent() : 0.0f;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getLastSecondSkippedFrames(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? static_cast<jint>(emu->GetLastSecondSkippedFrames()) : 0;
}

JNIEXPORT jfloat JNICALL
Java_com_penguinds_emu_NativeBridge_getLastSecondSkippedPercent(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetLastSecondSkippedPercent() : 0.0f;
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getTotalAudioUnderrunFrames(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? static_cast<jlong>(emu->GetTotalAudioUnderrunFrames()) : 0L;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioQueuedFrames(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? static_cast<jint>(emu->GetAudioQueuedFrames()) : 0;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioXRunCount(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    if (!emu) return -1;
    if (auto audio = AcquireAudio()) {
        const int32_t xr = audio->GetXRunCount();
        emu->SetAudioXRunCount(xr);
        return static_cast<jint>(xr);
    }
    return static_cast<jint>(emu->GetAudioXRunCount());
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getCurrentRssKb(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? static_cast<jlong>(emu->GetCurrentRssKb()) : 0L;
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_getPeakRssKb(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? static_cast<jlong>(emu->GetPeakRssKb()) : 0L;
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_getAudioBufferFrames(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu ? emu->GetAudioBufferFrames() : 0;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_isAudioActive(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    return emu && emu->IsAudioActive() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_isEmulationActive(JNIEnv*, jobject) {
    return g_emulationActive.load(std::memory_order_relaxed) ? JNI_TRUE : JNI_FALSE;
}

// Devuelve null si todo va bien, o un mensaje de error.
JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_loadRom(JNIEnv* env, jobject, jint fd, jstring romName, jstring savePath) {
    if (fd < 0) return env->NewStringUTF("Descriptor de archivo invalido");
    auto emu = AcquireEmu();
    if (!emu) { close(fd); return env->NewStringUTF("Emulador no inicializado"); }

    if (auto audio = AcquireAudio()) audio->Stop();
    g_emulationActive.store(false, std::memory_order_release);
    g_micRequestedByCore.store(false, std::memory_order_release);
    if (auto mic = AcquireMic()) mic->Stop();
    g_glRenderer.ResetFrames();
    uint32_t size = 0;
    auto data = ReadWholeFd(fd, size);
    close(fd);
    if (!data) {
        penguinds::diag::RecordEvent(penguinds::diag::kEventRom, -1, "rom_read_failed", "fd_read");
        return env->NewStringUTF("No se pudo leer el archivo de la ROM");
    }

    std::string err;
    if (!emu->LoadRom(std::move(data), size, ToStd(env, romName), ToStd(env, savePath), err)) {
        g_romLoaded.store(false, std::memory_order_release);
        penguinds::diag::RecordEvent(penguinds::diag::kEventRom, -2, "rom_load_failed", "core_error");
        return env->NewStringUTF(err.c_str());
    }
    g_romLoaded.store(true, std::memory_order_release);
    penguinds::diag::RecordEvent(penguinds::diag::kEventRom, 0, "rom_loaded", "ok");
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
Java_com_penguinds_emu_NativeBridge_onGlSurfaceCreated(JNIEnv* env, jobject) {
    g_glRenderer.OnSurfaceCreated();
    CreateVideoSurface(env);
    penguinds::diag::RecordEvent(penguinds::diag::kEventGl, 1, "gl_surface_created", "");
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceChanged(JNIEnv*, jobject, jint width, jint height) {
    g_glRenderer.OnSurfaceChanged(width, height);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlDrawFrame(JNIEnv* env, jobject) {
    if (g_useOesVideo.load(std::memory_order_acquire)) {
        UpdateVideoOesTexture(env);
    }
    const int64_t drawNs = g_glRenderer.OnDrawFrame();
    if (drawNs > 0) {
        if (auto emu = AcquireEmu()) {
            emu->RecordPresentFrame(drawNs);
        }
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
    auto audio = AcquireAudio();
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive.store(true, std::memory_order_release);
        if (audio && g_audioEnabled.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(g_mpMutex);
            if (g_mpClient) {
                penguinds::OfflineClientSession* cli = g_mpClient.get();
                audio->StartExternal(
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
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return;
    emu->SetFrameCallback(OnFrameReady);
    g_emulationActive.store(true, std::memory_order_release);
    if (audio && g_audioEnabled.load(std::memory_order_acquire)) audio->Start(emu.get());
    if (auto mic = AcquireMic()) {
        if (g_micPermissionGranted.load(std::memory_order_acquire) &&
            g_micSource.load(std::memory_order_relaxed) == static_cast<int>(penguinds::MicSource::kDevice) &&
            g_micRequestedByCore.load(std::memory_order_acquire)) {
            mic->Start();
        }
    }
    emu->Start();
    penguinds::diag::RecordEvent(penguinds::diag::kEventLifecycle, 1, "emu_start", "");
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_pause(JNIEnv*, jobject) {
    auto audio = AcquireAudio();
    auto mic = AcquireMic();
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive.store(false, std::memory_order_release);
        if (audio) audio->Stop();
        if (mic) mic->Stop();
        return;
    }
    auto emu = AcquireEmu();
    if (!emu) return;
    g_emulationActive.store(false, std::memory_order_release);
    if (mic) mic->Stop();
    if (audio) audio->Stop();
    emu->Pause();
    penguinds::diag::RecordEvent(penguinds::diag::kEventLifecycle, 2, "emu_pause", "");
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_resume(JNIEnv*, jobject) {
    auto audio = AcquireAudio();
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        g_emulationActive.store(true, std::memory_order_release);
        if (audio && g_audioEnabled.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lk(g_mpMutex);
            if (g_mpClient) {
                penguinds::OfflineClientSession* cli = g_mpClient.get();
                audio->StartExternal(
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
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return;
    g_emulationActive.store(true, std::memory_order_release);
    if (audio && g_audioEnabled.load(std::memory_order_acquire)) audio->Start(emu.get());
    if (auto mic = AcquireMic()) {
        if (g_micPermissionGranted.load(std::memory_order_acquire) &&
            g_micSource.load(std::memory_order_relaxed) == static_cast<int>(penguinds::MicSource::kDevice) &&
            g_micRequestedByCore.load(std::memory_order_acquire)) {
            mic->Start();
        }
    }
    emu->Resume();
    penguinds::diag::RecordEvent(penguinds::diag::kEventLifecycle, 3, "emu_resume", "");
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_reset(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return;
    emu->Reset();
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_flushSave(JNIEnv*, jobject) {
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return JNI_FALSE;
    return emu->FlushSave() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_saveStateToFile(JNIEnv* env, jobject, jstring path) {
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return JNI_FALSE;
    return emu->SaveStateToFile(ToStd(env, path)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_loadStateFromFile(JNIEnv* env, jobject, jstring path) {
    auto emu = AcquireEmu();
    if (!emu || !g_romLoaded.load(std::memory_order_acquire)) return JNI_FALSE;
    return emu->LoadStateFromFile(ToStd(env, path)) ? JNI_TRUE : JNI_FALSE;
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
    if (auto emu = AcquireEmu()) emu->SetButtons((uint32_t)mask);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_touch(JNIEnv*, jobject, jint x, jint y, jboolean down) {
    if (g_mpClientMode.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpClient) g_mpClient->SetTouch(x, y, down == JNI_TRUE);
        return;
    }
    auto emu = AcquireEmu();
    if (!emu) return;
    if (down) emu->TouchDown(x, y); else emu->TouchUp();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFastForward(JNIEnv*, jobject, jboolean on) {
    if (g_mpClientMode.load(std::memory_order_acquire)) return;
    if (auto emu = AcquireEmu()) emu->SetFastForward(on);
    if (auto audio = AcquireAudio()) audio->SetFastForward(on == JNI_TRUE);
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_getHardwareSummaryJson(JNIEnv* env, jobject, jint thermalStatusHint) {
    return env->NewStringUTF(BuildHardwareSummaryJson(thermalStatusHint, "").c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_getHardwareSummaryJsonExt(
    JNIEnv* env, jobject, jint thermalStatusHint, jstring extrasJson) {
    const std::string extras = ToStd(env, extrasJson);
    return env->NewStringUTF(BuildHardwareSummaryJson(thermalStatusHint, extras).c_str());
}

JNIEXPORT jlong JNICALL
Java_com_penguinds_emu_NativeBridge_capacityRomHash(JNIEnv*, jobject, jint fd) {
    bool ok = false;
    const jlong hash = ComputeRomHashFd(fd, &ok);
    return ok ? hash : 0;
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacityCheckGate(
    JNIEnv* env, jobject,
    jboolean charging, jfloat batteryPercent, jboolean batterySaver,
    jint thermalStatus, jboolean singlePlayerActive) {
    penguinds::BenchmarkGateInput in{};
    in.charging = (charging == JNI_TRUE);
    in.batteryPercent = batteryPercent;
    in.batterySaver = (batterySaver == JNI_TRUE);
    in.thermalStatus = thermalStatus;
    in.singlePlayerActive = (singlePlayerActive == JNI_TRUE);
    {
        std::lock_guard<std::mutex> lk(g_benchmarkMutex);
        in.calibrationAlreadyRunning = (g_benchmark && g_benchmark->IsRunning());
    }
    return env->NewStringUTF(BuildGateResultJson(penguinds::CheckBenchmarkGate(in)).c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacityStartBenchmark(
    JNIEnv* env, jobject,
    jint fd, jstring romName, jstring saveDir,
    jint userMaxGuests, jint gameMaxPlayers, jint maxGuests,
    jint netProfile, jint bitrateKbps, jint keyframeMs,
    jboolean delegateAudioSpu, jint videoFilter, jboolean lowBandwidthRgb565,
    jint warmupSec, jint stepSec, jint confirmSec, jint radioProbeMs,
    jint thermalStatusHint, jstring extrasJson,
    jboolean batterySaver, jfloat batteryPercent, jboolean charging,
    jboolean singlePlayerActive, jfloat thermalHeadroom, jstring notes) {
    const std::string extrasRaw = ToStd(env, extrasJson);

    // Puerta obligatoria antes de tocar la ROM o lanzar el hilo.
    {
        penguinds::BenchmarkGateInput gate{};
        gate.charging = (charging == JNI_TRUE);
        gate.batteryPercent = batteryPercent;
        gate.batterySaver = (batterySaver == JNI_TRUE);
        gate.thermalStatus = thermalStatusHint;
        gate.singlePlayerActive = (singlePlayerActive == JNI_TRUE);
        bool running = false;
        {
            std::lock_guard<std::mutex> lk(g_benchmarkMutex);
            running = (g_benchmark && g_benchmark->IsRunning());
        }
        gate.calibrationAlreadyRunning = running;
        const auto gateRes = penguinds::CheckBenchmarkGate(gate);
        if (!gateRes.allowed) {
            close(fd);
            return env->NewStringUTF(
                BuildStartResultJson(false, gateRes.reasonCode, gateRes.reasonEs, gateRes.reasonEn).c_str());
        }
    }

    uint32_t rawSize = 0;
    auto rawBuf = ReadWholeFd(fd, rawSize, false);
    close(fd);
    if (!rawBuf) {
        return env->NewStringUTF(BuildStartResultJson(
            false, "rom_read", "No se pudo leer la ROM para calibrar.",
            "Could not read the ROM for calibration.").c_str());
    }

    std::shared_ptr<const uint8_t[]> sharedRom;
    uint32_t paddedSize = 0;
    uint64_t romHash = 0;
    if (!penguinds::PrepareSharedRom(std::move(rawBuf), rawSize, sharedRom, paddedSize, romHash)) {
        return env->NewStringUTF(BuildStartResultJson(
            false, "rom_invalid", "ROM invalida para calibracion.",
            "Invalid ROM for calibration.").c_str());
    }

    penguinds::BenchmarkConfig cfg{};
    cfg.sharedRom = sharedRom;
    cfg.romSize = paddedSize;
    cfg.romHash = romHash;
    cfg.romName = ToStd(env, romName);
    cfg.saveDir = ToStd(env, saveDir);
    cfg.dataDir = g_lastConfig.dataDir;
    cfg.baseEmuConfig = g_lastConfig;
    cfg.delegateAudioSpu = (delegateAudioSpu == JNI_TRUE);
    cfg.netProfile = netProfile;
    cfg.bitrateKbps = bitrateKbps;
    cfg.keyframeMs = keyframeMs;
    cfg.videoFilter = videoFilter;
    cfg.lowBandwidthRgb565 = (lowBandwidthRgb565 == JNI_TRUE);
    cfg.userMaxGuests = userMaxGuests;
    cfg.gameMaxPlayers = gameMaxPlayers;
    cfg.maxGuests = maxGuests;
    cfg.warmupSec = warmupSec;
    cfg.stepSec = stepSec;
    cfg.confirmSec = confirmSec;
    cfg.radioProbeMs = radioProbeMs;
    cfg.hwExtras = penguinds::ParseHardwareExtrasJson(extrasRaw);
    cfg.thermalStatusHint = thermalStatusHint;
    cfg.batterySaver = (batterySaver == JNI_TRUE);
    cfg.thermalHeadroom = thermalHeadroom;
    cfg.notes = ToStd(env, notes);

    std::string err;
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(g_benchmarkMutex);
        if (g_benchmark && g_benchmark->IsRunning()) {
            return env->NewStringUTF(BuildStartResultJson(
                false, "busy", "Ya hay una calibracion en curso.",
                "A calibration is already running.").c_str());
        }
        if (!g_benchmark) g_benchmark = std::make_unique<penguinds::BenchmarkEngine>();
        ok = g_benchmark->Start(cfg, err);
    }
    if (!ok) {
        return env->NewStringUTF(BuildStartResultJson(false, "error", err, err).c_str());
    }
    return env->NewStringUTF(BuildStartResultJson(true, "", "", "").c_str());
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_capacityCancelBenchmark(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_benchmarkMutex);
    if (g_benchmark) g_benchmark->Cancel();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_capacityStopBenchmark(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_benchmarkMutex);
    if (g_benchmark) g_benchmark->Stop();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_capacityUpdateThermalHint(
    JNIEnv*, jobject, jint thermalStatus, jfloat headroom, jboolean batterySaver) {
    std::lock_guard<std::mutex> lk(g_benchmarkMutex);
    if (g_benchmark) {
        g_benchmark->UpdateThermalHint(thermalStatus, headroom, batterySaver == JNI_TRUE);
    }
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacityGetBenchmarkStatusJson(JNIEnv* env, jobject) {
    std::string json;
    {
        std::lock_guard<std::mutex> lk(g_benchmarkMutex);
        if (g_benchmark) json = g_benchmark->GetStatusJson();
    }
    if (json.empty()) {
        json = "{\"running\":false,\"finished\":false,\"done\":false,\"failed\":false,"
               "\"cancelled\":false,\"phase\":\"idle\"}";
    }
    return env->NewStringUTF(json.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacityValidateCalibration(
    JNIEnv* env, jobject,
    jstring recordJson, jlong romHash, jint videoFilter, jint netProfile,
    jint bitrateKbps, jint keyframeMs, jboolean delegateAudioSpu,
    jboolean lowBandwidthRgb565, jstring extrasJson, jint thermalStatusHint) {
    penguinds::CalibrationRecord record{};
    bool parsed = false;
    if (recordJson) parsed = penguinds::CalibrationFromJson(ToStd(env, recordJson), record);

    const penguinds::HardwareExtras extras = penguinds::ParseHardwareExtrasJson(ToStd(env, extrasJson));
    {
        std::lock_guard<std::mutex> lk(g_hwExtrasMutex);
        g_lastHwExtras = extras;
    }
    const auto hw = penguinds::DetectHardwareProfile(
        extras, thermalStatusHint, true, 4096, std::string());
    const auto current = penguinds::MakeCapacityFingerprint(
        hw.deviceModel, hw.socModel, hw.abi, hw.coreVersion, hw.coreCommit,
        hw.kernelRelease, hw.kernelVersion,
        static_cast<std::uint64_t>(romHash), g_lastConfig, videoFilter, netProfile,
        bitrateKbps, keyframeMs, delegateAudioSpu == JNI_TRUE,
        lowBandwidthRgb565 == JNI_TRUE);

    std::string reason = "sin_calibracion";
    if (parsed) reason = penguinds::CalibrationInvalidationReason(record, current);
    const bool valid = parsed && penguinds::IsCalibrationValid(record, current);

    std::ostringstream oss;
    oss << "{\"valid\":" << (valid ? "true" : "false")
        << ",\"parsed\":" << (parsed ? "true" : "false")
        << ",\"reason\":\"" << JsonEscape(reason) << "\""
        << ",\"measuredGuests\":" << (parsed ? record.measuredGuests : 0)
        << ",\"cpuCapacity\":" << (parsed ? record.cpuCapacity : 0)
        << ",\"ramCapacity\":" << (parsed ? record.ramCapacity : 0)
        << ",\"encoderCapacity\":" << (parsed ? record.encoderCapacity : 0)
        << ",\"radioCapacity\":" << (parsed ? record.radioCapacity : 0)
        << ",\"thermalCapacity\":" << (parsed ? record.thermalCapacity : 0)
        << ",\"limitingFactor\":" << (parsed ? record.limitingFactor : 0)
        << ",\"confirmSeconds\":" << (parsed ? record.confirmSeconds : 0)
        << ",\"timestampMs\":" << (parsed ? record.timestampMs : 0)
        << ",\"observedMinFps\":" << (parsed ? record.observedMinFps : 0.0f)
        << ",\"observedP95Ms\":" << (parsed ? record.observedP95Ms : 0.0f)
        << ",\"observedMaxTempC\":" << (parsed ? record.observedMaxTempC : 0.0f)
        << ",\"observedThermalStatus\":" << (parsed ? record.observedThermalStatus : 0)
        << ",\"availableEncoders\":" << (parsed ? record.availableEncoders : 0)
        << ",\"encoderFallbackUsed\":" << ((parsed && record.encoderFallbackUsed) ? "true" : "false")
        << ",\"romHash\":" << static_cast<long long>(static_cast<std::uint64_t>(romHash))
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacitySelectGuests(
    JNIEnv* env, jobject,
    jstring recordJson, jlong romHash, jint videoFilter, jint netProfile,
    jint bitrateKbps, jint keyframeMs, jboolean delegateAudioSpu,
    jboolean lowBandwidthRgb565, jstring extrasJson, jint thermalStatusHint,
    jint userMaxGuests, jint gameMaxPlayers) {
    penguinds::CalibrationRecord record{};
    const bool parsed = recordJson &&
        penguinds::CalibrationFromJson(ToStd(env, recordJson), record);
    const penguinds::HardwareExtras extras = penguinds::ParseHardwareExtrasJson(ToStd(env, extrasJson));
    {
        std::lock_guard<std::mutex> lk(g_hwExtrasMutex);
        g_lastHwExtras = extras;
    }
    const auto hw = penguinds::DetectHardwareProfile(
        extras, thermalStatusHint, true, 4096, std::string());
    const auto current = penguinds::MakeCapacityFingerprint(
        hw.deviceModel, hw.socModel, hw.abi, hw.coreVersion, hw.coreCommit,
        hw.kernelRelease, hw.kernelVersion,
        static_cast<std::uint64_t>(romHash), g_lastConfig, videoFilter, netProfile,
        bitrateKbps, keyframeMs, delegateAudioSpu == JNI_TRUE,
        lowBandwidthRgb565 == JNI_TRUE);
    const bool valid = parsed && penguinds::IsCalibrationValid(record, current);
    const std::string reason = parsed
        ? penguinds::CalibrationInvalidationReason(record, current)
        : std::string("sin_calibracion");

    penguinds::CapacityFactors factors{};
    factors.calibrated = valid;
    factors.cpuCapacity = valid ? record.cpuCapacity : 0;
    factors.ramCapacity = valid ? record.ramCapacity : 0;
    factors.encoderCapacity = valid ? record.encoderCapacity : 0;
    factors.radioCapacity = valid ? record.radioCapacity : 0;
    factors.thermalCapacity = valid ? record.thermalCapacity : 0;
    factors.userMaxGuests = userMaxGuests;
    factors.gameMaxPlayers = gameMaxPlayers;
    factors.encoderFallbackUsed = valid
        ? record.encoderFallbackUsed
        : (extras.avcHardwareEncoders <= 0);
    const auto sel = penguinds::SelectGuestCount(factors);

    std::ostringstream oss;
    oss << "{\"valid\":" << (valid ? "true" : "false")
        << ",\"reason\":\"" << JsonEscape(reason) << "\""
        << ",\"measured\":" << (sel.measured ? "true" : "false")
        << ",\"guests\":" << sel.guests
        << ",\"limitingFactor\":" << static_cast<int>(sel.limiting)
        << ",\"limitingName\":\""
        << JsonEscape(penguinds::LimitingFactorName(sel.limiting)) << "\""
        << ",\"limitingNameEs\":\""
        << JsonEscape(penguinds::LimitingFactorNameEs(sel.limiting)) << "\""
        << ",\"userLimit\":" << sel.userLimit
        << ",\"gameLimit\":" << sel.gameLimit
        << ",\"effectiveEncoderLimit\":" << sel.effectiveEncoderLimit
        << ",\"encoderFallbackUsed\":" << (sel.encoderFallbackUsed ? "true" : "false")
        << ",\"requiresConfirmation\":" << (sel.requiresConfirmation ? "true" : "false")
        << ",\"measuredGuests\":" << (valid ? record.measuredGuests : 0)
        << ",\"cpuCapacity\":" << factors.cpuCapacity
        << ",\"ramCapacity\":" << factors.ramCapacity
        << ",\"encoderCapacity\":" << factors.encoderCapacity
        << ",\"radioCapacity\":" << factors.radioCapacity
        << ",\"thermalCapacity\":" << factors.thermalCapacity
        << ",\"confirmSeconds\":" << (valid ? record.confirmSeconds : 0)
        << ",\"timestampMs\":" << (valid ? record.timestampMs : 0)
        << ",\"observedMinFps\":" << (valid ? record.observedMinFps : 0.0f)
        << ",\"observedP95Ms\":" << (valid ? record.observedP95Ms : 0.0f)
        << ",\"observedMaxTempC\":" << (valid ? record.observedMaxTempC : 0.0f)
        << ",\"encoderOpenFallback\":" << (sel.encoderFallbackUsed ? "true" : "false")
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_capacityHardwareCsv(
    JNIEnv* env, jobject, jstring extrasJson, jint thermalStatusHint) {
    const penguinds::HardwareExtras extras = penguinds::ParseHardwareExtrasJson(ToStd(env, extrasJson));
    const auto hw = penguinds::DetectHardwareProfile(
        extras, thermalStatusHint, true, g_glRenderer.GetMaxTextureSize(),
        g_glRenderer.GetGpuRendererName());
    const std::string csv = penguinds::FormatHardwareCsvHeader() +
                            penguinds::FormatHardwareCsvRow(hw);
    return env->NewStringUTF(csv.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpStartHost(
    JNIEnv* env, jobject,
    jint fd, jstring romName, jstring saveDir, jstring savePath,
    jint guestCount, jint profile,
    jboolean delegateAudioSpu, jboolean adaptiveGuestSkip, jboolean allowSaveTransfer
) {
    if (fd < 0) return env->NewStringUTF("Descriptor de archivo invalido");
    auto emu = AcquireEmu();
    if (!emu) { close(fd); return env->NewStringUTF("Emulador no inicializado"); }
    if (auto audio = AcquireAudio()) audio->Stop();
    g_emulationActive.store(false, std::memory_order_release);
    g_mpClientMode.store(false, std::memory_order_release);
    g_useOesVideo.store(false, std::memory_order_release);
    g_oesHasValidFrame.store(false, std::memory_order_release);
    g_oesFramePending.store(0, std::memory_order_release);
    g_glRenderer.SetVideoOesActive(false);
    if (auto mic = AcquireMic()) mic->Stop();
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
    if (!emu->LoadRom(std::move(hostRom), paddedSize, romNameStr, savePathStr, err)) {
        g_romLoaded.store(false, std::memory_order_release);
        return env->NewStringUTF(err.c_str());
    }
    g_romLoaded.store(true, std::memory_order_release);

    const penguinds::Config cfgCopy = CopyLastConfig();
    penguinds::HardwareExtras lastExtras{};
    {
        std::lock_guard<std::mutex> lk(g_hwExtrasMutex);
        lastExtras = g_lastHwExtras;
    }
    const auto hw = penguinds::DetectHardwareProfile(lastExtras);
    penguinds::OfflineHostSession::Config hCfg{};
    hCfg.guestCount = std::clamp<int>(guestCount, 1, 7);
    hCfg.profile = penguinds::kProfileFull;
    hCfg.keyframeMs = 1000;
    hCfg.initialBitrateKbps = 0; // auto segun topologia CPU y numero de invitados
    hCfg.hostName = cfgCopy.firmwareUsername.empty() ? "Host" : cfgCopy.firmwareUsername;
    // Audio ADPCM completo en salas de 2-3 jugadores; delegar registros SPU automaticamente en 4-8.
    hCfg.delegateAudioSpu = (hCfg.guestCount >= 3);
    hCfg.adaptiveGuestSkip = true;
    hCfg.allowSaveTransfer = true;
    hCfg.romName = romNameStr;
    hCfg.saveDir = saveDirStr;
    hCfg.dataDir = cfgCopy.dataDir;
    hCfg.baseEmuConfig = cfgCopy;
    hCfg.sharedRom = sharedRom;
    hCfg.romSize = paddedSize;
    hCfg.romHash = romHash;
    hCfg.socketBufferBytes = hw.netSocketBufferBytes;
    if (lastExtras.avcHardwareEncoders > 0 &&
        lastExtras.avcEncoderName.find(".secure") == std::string::npos) {
        hCfg.preferredEncoderName = lastExtras.avcEncoderName;
    }

    auto host = std::make_unique<penguinds::OfflineHostSession>();
    if (!host->Start(emu.get(), hCfg, err)) {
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
    std::unique_ptr<penguinds::OfflineHostSession> oldHost;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        oldHost = std::move(g_mpHost);
    }
    if (oldHost) {
        oldHost->Stop();
    }
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_mpIsHostActive(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_mpMutex);
    return (g_mpHost && g_mpHost->IsRunning()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_mpUpdateThermalHint(
    JNIEnv*, jobject, jint thermalStatus, jfloat headroom) {
    std::lock_guard<std::mutex> lk(g_mpMutex);
    if (g_mpHost) g_mpHost->UpdateThermalStatus(thermalStatus, headroom);
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpDrainSessionEventsJsonl(JNIEnv* env, jobject) {
    std::vector<penguinds::GovernorEvent> events;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpHost) events = g_mpHost->DrainSessionEvents();
    }
    const std::string jsonl = events.empty() ? std::string() : penguinds::GovernorEventsToJsonLines(events);
    return env->NewStringUTF(jsonl.c_str());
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
        << "\"acceptJoins\":" << (st.acceptJoins ? "true" : "false") << ","
        << "\"governorLoadStage\":" << st.governorLoadStage << ","
        << "\"governorBitrateKbps\":" << st.governorBitrateKbps << ","
        << "\"governorLastNotice\":\"" << JsonEscape(st.governorLastNotice) << "\","
        << "\"governorLastNoticeEs\":\"" << JsonEscape(st.governorLastNoticeEs) << "\","
        << "\"minFps\":" << st.minFps << ","
        << "\"frameP95Ms\":" << st.frameP95Ms << ","
        << "\"maxLatencyMs\":" << st.maxLatencyMs << ","
        << "\"maxLossPercent\":" << st.maxLossPercent << ","
        << "\"thermalStatus\":" << st.thermalStatus << ","
        << "\"slots\":[";
    for (size_t i = 0; i < st.slots.size(); ++i) {
        const auto& s = st.slots[i];
        if (i > 0) oss << ",";
        oss << "{"
            << "\"slot\":" << s.slot << ","
            << "\"connected\":" << (s.connected ? "true" : "false") << ","
            << "\"ready\":" << (s.ready ? "true" : "false") << ","
            << "\"clientIp\":\"" << JsonEscape(s.clientIp) << "\","
            << "\"clientName\":\"" << JsonEscape(s.clientName) << "\","
            << "\"rttMs\":" << s.rttMs << ","
            << "\"fps\":" << s.fps << ","
            << "\"kbps\":" << s.kbps << ","
            << "\"skippedFrames\":" << s.skippedFrames << ","
            << "\"dirtyTilesLast\":" << s.dirtyTilesLast << ","
            << "\"unackedFrames\":" << s.unackedFrames << ","
            << "\"videoCodec\":\"" << JsonEscape(s.videoCodec) << "\","
            << "\"audioCodec\":\"" << JsonEscape(s.audioCodec) << "\","
            << "\"videoFallback\":" << (s.videoFallback ? "true" : "false") << ","
            << "\"audioFallback\":" << (s.audioFallback ? "true" : "false") << ","
            << "\"encoderName\":\"" << JsonEscape(s.encoderName) << "\","
            << "\"convertMs\":" << s.convertMs << ","
            << "\"h264Frames\":" << s.h264Frames << ","
            << "\"videoError\":\"" << JsonEscape(s.videoError) << "\""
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
            << "\"hostName\":\"" << JsonEscape(r.hostName) << "\","
            << "\"roomId\":" << static_cast<long long>(static_cast<std::int64_t>(r.roomId)) << ","
            << "\"session\":" << r.session << ","
            << "\"romHash\":" << static_cast<long long>(static_cast<std::int64_t>(r.romHash)) << ","
            << "\"freeSlots\":" << freeSlots << ","
            << "\"keyframeMs\":" << r.keyframeMs << ","
            << "\"profile\":" << static_cast<int>(r.profile)
            << "}";
    }
    oss << "]";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_pushMicSamples(
    JNIEnv* env, jobject, jshortArray samples, jint count, jint sampleRate
) {
    if (!env || !samples || count <= 0) return;
    const jsize arrLen = env->GetArrayLength(samples);
    const int n = std::min<int>(static_cast<int>(count), static_cast<int>(arrLen));
    if (n <= 0) return;

    auto mic = AcquireMic();
    if (!mic) return;
    int16_t chunk[1024];
    int offset = 0;
    while (offset < n) {
        const int batch = std::min<int>(1024, n - offset);
        env->GetShortArrayRegion(samples, offset, batch, chunk);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            break;
        }
        mic->PushExternalSamples(chunk, batch, static_cast<int>(sampleRate));
        offset += batch;
    }
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_mpConnectClient(
    JNIEnv* env, jobject,
    jstring hostIp, jlong roomId, jboolean wantSaveOnLeave, jstring saveOutputPath
) {
    std::shared_ptr<penguinds::Emulator> oldEmu;
    std::shared_ptr<AudioOutput> audio;
    std::shared_ptr<MicInput> oldMic;
    {
        std::lock_guard<std::mutex> lk(g_corePtrMutex);
        oldEmu = std::move(g_emu);
        oldMic = std::move(g_mic);
        if (!g_audio) g_audio = std::make_shared<AudioOutput>();
        audio = g_audio;
    }
    if (audio) audio->Stop();
    if (oldMic) oldMic->Stop();
    if (oldEmu) oldEmu->Stop();
    oldMic.reset();
    oldEmu.reset();
    g_romLoaded.store(false, std::memory_order_release);
    g_emulationActive.store(false, std::memory_order_release);
    g_glRenderer.ResetFrames();

    const penguinds::Config cfgCopy = CopyLastConfig();
    penguinds::HardwareExtras lastExtras{};
    {
        std::lock_guard<std::mutex> lk(g_hwExtrasMutex);
        lastExtras = g_lastHwExtras;
    }
    const auto hw = penguinds::DetectHardwareProfile(lastExtras);
    penguinds::OfflineClientSession::Config cCfg{};
    cCfg.hostIp = ToStd(env, hostIp);
    cCfg.playerName = cfgCopy.firmwareUsername;
    cCfg.firmwareLanguage = cfgCopy.firmwareLanguage;
    cCfg.firmwareFavoriteColor = cfgCopy.firmwareFavoriteColor;
    cCfg.firmwareBirthdayMonth = cfgCopy.firmwareBirthdayMonth;
    cCfg.firmwareBirthdayDay = cfgCopy.firmwareBirthdayDay;
    cCfg.threadedRender = cfgCopy.threadedRender;
    cCfg.edgeMarkingEnabled = !cfgCopy.disableEdgeMarking;
    cCfg.depth16Bit = cfgCopy.depth16Bit;
    cCfg.frameSkipMode = static_cast<int>(cfgCopy.frameSkipMode);
    cCfg.maxFrameSkips = cfgCopy.maxConsecutiveFrameSkips;
    cCfg.controlPort = penguinds::kControlPort;
    cCfg.mediaPort = 0;
    cCfg.wantSaveOnLeave = true;
    cCfg.saveOutputPath = ToStd(env, saveOutputPath);
    cCfg.socketBufferBytes = hw.netSocketBufferBytes;
    if (lastExtras.avcHardwareDecoders > 0 &&
        lastExtras.avcDecoderName.find(".secure") == std::string::npos) {
        cCfg.preferredDecoderName = lastExtras.avcDecoderName;
    }
    cCfg.decoderLowLatency = lastExtras.avcDecoderLowLatency;

    std::unique_ptr<penguinds::OfflineClientSession> cli;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpHost) { g_mpHost->Stop(); g_mpHost.reset(); }
        if (g_mpClient) { g_mpClient->Disconnect(false); }
        cli = std::make_unique<penguinds::OfflineClientSession>();
    }
    cli->SetFrameCallback(OnRemoteFrame565Ready);
    cli->SetVideoReadyCallback(OnRemoteH264Ready);
    g_useOesVideo.store(false, std::memory_order_release);
    g_oesHasValidFrame.store(false, std::memory_order_release);
    g_oesFramePending.store(0, std::memory_order_release);
    g_glRenderer.SetVideoOesActive(false);
    // La conexion anuncia kCapH264 solo si ya hay superficie OES; el hilo IO espera
    // brevemente a que el hilo GL cree la SurfaceTexture del GameLayout.
    void* videoWin = nullptr;
    for (int attempt = 0; attempt < 120; ++attempt) {
        {
            std::lock_guard<std::mutex> vlk(g_videoSurfaceMutex);
            videoWin = g_videoWindow;
            if (videoWin) {
                cli->SetVideoSurface(videoWin);
                break;
            }
        }
        usleep(10000);
    }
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
    g_useOesVideo.store(false, std::memory_order_release);
    g_oesHasValidFrame.store(false, std::memory_order_release);
    g_oesFramePending.store(0, std::memory_order_release);
    g_glRenderer.SetVideoOesActive(false);
    g_emulationActive.store(false, std::memory_order_release);
    if (auto audio = AcquireAudio()) audio->Stop();
    // Sacar el cliente del mutex antes de desconectar: Disconnect puede esperar ~1.5 s el .sav
    // y, mientras tanto, setButtons/touch no deben quedar bloqueados.
    std::unique_ptr<penguinds::OfflineClientSession> cli;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        cli = std::move(g_mpClient);
    }
    if (cli) cli->Disconnect(requestSave == JNI_TRUE);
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
        << "\"hostName\":\"" << JsonEscape(st.hostName) << "\","
        << "\"playerName\":\"" << JsonEscape(st.playerName) << "\","
        << "\"slot\":" << st.slot << ","
        << "\"rttMs\":" << st.rttMs << ","
        << "\"videoFps\":" << st.videoFps << ","
        << "\"kbps\":" << st.kbps << ","
        << "\"lastFrameId\":" << st.lastFrameId << ","
        << "\"keyframeRequests\":" << st.keyframeRequests << ","
        << "\"lossPercent\":" << st.lossPercent << ","
        << "\"audioDelegatedSpu\":" << (st.audioDelegatedSpu ? "true" : "false") << ","
        << "\"saveTransferred\":" << (st.saveTransferred ? "true" : "false") << ","
        << "\"videoCodec\":\"" << JsonEscape(st.videoCodec) << "\","
        << "\"audioCodec\":\"" << JsonEscape(st.audioCodec) << "\","
        << "\"videoFallback\":" << (st.videoFallback ? "true" : "false") << ","
        << "\"audioFallback\":" << (st.audioFallback ? "true" : "false") << ","
        << "\"decoderName\":\"" << JsonEscape(st.decoderName) << "\","
        << "\"h264Frames\":" << st.h264Frames << ","
        << "\"videoError\":\"" << JsonEscape(st.videoError) << "\","
        << "\"lastError\":\"" << JsonEscape(st.lastError) << "\""
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_destroy(JNIEnv* env, jobject) {
    g_emulationActive.store(false, std::memory_order_release);
    g_mpClientMode.store(false, std::memory_order_release);
    const bool wasRomLoaded = g_romLoaded.exchange(false, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> lk(g_benchmarkMutex);
        if (g_benchmark) {
            g_benchmark->Stop();
            g_benchmark.reset();
        }
    }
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
    std::shared_ptr<penguinds::Emulator> oldEmu;
    std::shared_ptr<AudioOutput> oldAudio;
    std::shared_ptr<MicInput> oldMic;
    {
        std::lock_guard<std::mutex> lk(g_corePtrMutex);
        oldEmu = std::move(g_emu);
        oldAudio = std::move(g_audio);
        oldMic = std::move(g_mic);
    }
    if (oldAudio) oldAudio->Stop();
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
    ReleaseVideoSurface(env);
    if (oldMic) oldMic->Stop();
    if (oldEmu) {
        if (wasRomLoaded) oldEmu->FlushSave();
        oldEmu->Stop();
    }
    g_glRenderer.ResetFrames();
    oldAudio.reset();
    oldMic.reset();
    oldEmu.reset();
    {
        std::lock_guard<std::mutex> lk(g_micFallbackMutex);
        ReleaseMicFallbackClassLocked(env);
    }
}

// --- Diagnostico y soporte (bajo coste, desactivado por defecto) ---

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_diagSetEnabled(JNIEnv*, jobject, jboolean enabled) {
    penguinds::diag::SetEnabled(enabled == JNI_TRUE);
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_diagInstallCrashHandler(JNIEnv* env, jobject, jstring path) {
    const std::string p = ToStd(env, path);
    return penguinds::diag::InstallNativeCrashHandler(p.c_str()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_diagRecordEvent(
    JNIEnv* env, jobject, jint kind, jint code, jstring tag, jstring detail
) {
    if (!penguinds::diag::IsEnabled()) return;
    penguinds::diag::RecordEvent(kind, code, ToStd(env, tag).c_str(), ToStd(env, detail).c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_diagDrainEventsJsonl(JNIEnv* env, jobject) {
    return env->NewStringUTF(penguinds::diag::DrainEventsJsonLines().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_diagGetGpuInfoJson(JNIEnv* env, jobject) {
    std::ostringstream oss;
    oss << "{\"vendor\":\"" << JsonEscape(g_glRenderer.GetGpuVendorName()) << "\","
        << "\"renderer\":\"" << JsonEscape(g_glRenderer.GetGpuRendererName()) << "\","
        << "\"glesVersion\":\"" << JsonEscape(g_glRenderer.GetGlVersionString()) << "\","
        << "\"extensionsSample\":\"" << JsonEscape(g_glRenderer.GetGlExtensionsSummary()) << "\","
        << "\"maxTextureSize\":" << g_glRenderer.GetMaxTextureSize() << ","
        << "\"gles3Ready\":" << (g_glRenderer.IsGles3Ready() ? "true" : "false") << ","
        << "\"gpuUtilizationAvailable\":false}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_diagGetSnapshotJson(JNIEnv* env, jobject) {
    const auto gl = g_glRenderer.GetStats();
    const auto proc = penguinds::diag::ReadProcMetrics();
    auto emu = AcquireEmu();
    auto audio = AcquireAudio();
    auto mic = AcquireMic();

    penguinds::Emulator::CoreDiagCounters core{};
    float emuFps = 0.0f, presFps = 0.0f, avgMs = 0.0f, p50Ms = 0.0f, p95Ms = 0.0f, p99Ms = 0.0f;
    float cpuBusy = 0.0f, skipPct = 0.0f;
    uint32_t skipFrames = 0;
    uint64_t underruns = 0;
    int queuedAudio = 0, xruns = -1, bufFrames = 0, audioRate = 0;
    float audioLatencyMs = 0.0f;
    bool audioActive = false, emuPaused = false;
    if (emu) {
        core = emu->GetDiagCounters();
        emuFps = emu->GetCurrentEmuFps();
        presFps = emu->GetCurrentPresentFps();
        avgMs = emu->GetCurrentFrameTimeAverageMs();
        p50Ms = emu->GetCurrentFrameTimeP50Ms();
        p95Ms = emu->GetCurrentFrameTimeP95Ms();
        p99Ms = emu->GetCurrentFrameTimeP99Ms();
        cpuBusy = emu->GetCurrentCpuBusyPercent();
        skipFrames = emu->GetLastSecondSkippedFrames();
        skipPct = emu->GetLastSecondSkippedPercent();
        underruns = emu->GetTotalAudioUnderrunFrames();
        queuedAudio = emu->GetAudioQueuedFrames();
        audioActive = emu->IsAudioActive();
        emuPaused = emu->IsPaused();
    }
    if (audio) {
        xruns = audio->GetXRunCount();
        bufFrames = audio->GetBufferFrames();
        audioRate = audio->GetSampleRate();
        audioLatencyMs = audio->GetEstimatedLatencyMs();
    }
    const int micCode = mic ? mic->GetStatusCode() : 0;
    const int micRate = mic ? mic->GetSampleRate() : 0;

    // Multijugador sin PII: nunca incluir IPs, MAC, SSID/BSSID ni nombres persistentes.
    std::string mpRole = "none";
    bool mpActive = false;
    uint64_t mpSessionHash = 0;
    int mpPeers = 0;
    float mpRtt = 0.0f, mpLoss = 0.0f, mpKbps = 0.0f;
    uint32_t mpQueueDepth = 0, mpReconnects = 0;
    std::string mpDisconnectCode;
    {
        std::lock_guard<std::mutex> lk(g_mpMutex);
        if (g_mpHost && g_mpHost->IsRunning()) {
            const auto st = g_mpHost->GetStatus();
            mpRole = "host";
            mpActive = true;
            mpSessionHash = HashEphemeralId(st.roomId ^ static_cast<uint64_t>(st.session));
            mpPeers = st.connectedGuests;
            mpRtt = st.maxLatencyMs;
            mpLoss = st.maxLossPercent;
            for (const auto& s : st.slots) {
                if (!s.connected) continue;
                mpKbps += s.kbps;
                mpQueueDepth += s.unackedFrames;
            }
            if (!st.lastError.empty()) mpDisconnectCode = "host_error";
        } else if (g_mpClient && g_mpClientMode.load(std::memory_order_acquire)) {
            const auto st = g_mpClient->GetStatus();
            mpRole = "client";
            mpActive = st.state == 3;
            mpSessionHash = HashEphemeralId(static_cast<uint64_t>(st.slot) ^ (static_cast<uint64_t>(st.state) << 8));
            mpPeers = st.state == 3 ? 1 : 0;
            mpRtt = st.rttMs;
            mpLoss = st.lossPercent;
            mpKbps = st.kbps;
            mpReconnects = st.keyframeRequests;
            if (st.videoFps > 0.0f) presFps = st.videoFps;
            if (!st.lastError.empty()) mpDisconnectCode = "client_error";
        }
    }

    std::ostringstream oss;
    oss << "{"
        << "\"emuActive\":" << (g_emulationActive.load(std::memory_order_relaxed) ? "true" : "false") << ","
        << "\"emuPaused\":" << (emuPaused ? "true" : "false") << ","
        << "\"emuFps\":" << emuFps << ","
        << "\"speedPct\":" << (emuFps / 59.8261f * 100.0f) << ","
        << "\"presentFps\":" << presFps << ","
        << "\"frameAvgMs\":" << avgMs << ","
        << "\"frameP50Ms\":" << p50Ms << ","
        << "\"frameP95Ms\":" << p95Ms << ","
        << "\"frameP99Ms\":" << p99Ms << ","
        << "\"cpuBusyPct\":" << cpuBusy << ","
        << "\"skippedFrames\":" << skipFrames << ","
        << "\"skippedPct\":" << skipPct << ","
        << "\"audioActive\":" << (audioActive ? "true" : "false") << ","
        << "\"audioRate\":" << audioRate << ","
        << "\"audioBufFrames\":" << bufFrames << ","
        << "\"audioQueuedFrames\":" << queuedAudio << ","
        << "\"audioLatencyMs\":" << audioLatencyMs << ","
        << "\"audioUnderruns\":" << underruns << ","
        << "\"audioXRuns\":" << xruns << ","
        << "\"micStatusCode\":" << micCode << ","
        << "\"micRate\":" << micRate << ","
        << "\"glDrawCalls\":" << gl.drawCalls << ","
        << "\"glTexUploads\":" << gl.texUploads << ","
        << "\"glShaderCompiles\":" << gl.shaderCompiles << ","
        << "\"glShaderFailures\":" << gl.shaderFailures << ","
        << "\"glShaderCacheHits\":" << gl.shaderCacheHits << ","
        << "\"glShaderCacheMisses\":" << gl.shaderCacheMisses << ","
        << "\"glErrors\":" << gl.glErrors << ","
        << "\"glEstTexBytes\":" << gl.estTextureBytes << ","
        << "\"glEstFboBytes\":" << gl.estFboBytes << ","
        << "\"texCacheHits\":" << core.texHits << ","
        << "\"texCacheMisses\":" << core.texMisses << ","
        << "\"texCacheEvictions\":" << core.texEvictions << ","
        << "\"texCacheInvalidations\":" << core.texInvalidations << ","
        << "\"texCacheBytes\":" << core.texBytes << ","
        << "\"texCacheEntries\":" << core.texEntries << ","
        << "\"jitEnabled\":" << (core.jitEnabled ? "true" : "false") << ","
        << "\"jitCompiled\":" << core.jitCompiled << ","
        << "\"jitRestored\":" << core.jitRestored << ","
        << "\"jitInvalidations\":" << core.jitInvalidations << ","
        << "\"jitResets\":" << core.jitResets << ","
        << "\"jitCompileTimeNs\":" << core.jitCompileTimeNs << ","
        << "\"procRssKb\":" << proc.rssKb << ","
        << "\"procVmHwmKb\":" << proc.vmHwmKb << ","
        << "\"procUtimeTicks\":" << proc.utimeTicks << ","
        << "\"procStimeTicks\":" << proc.stimeTicks << ","
        << "\"procThreads\":" << proc.threadCount << ","
        << "\"droppedNativeEvents\":" << penguinds::diag::GetDroppedEventsCount() << ","
        << "\"mpRole\":\"" << mpRole << "\","
        << "\"mpActive\":" << (mpActive ? "true" : "false") << ","
        << "\"mpProtocolVersion\":" << static_cast<int>(penguinds::kVersion) << ","
        << "\"mpTransport\":\"udp_lan\","
        << "\"mpSessionHash\":\"" << std::hex << mpSessionHash << std::dec << "\","
        << "\"mpPeerCount\":" << mpPeers << ","
        << "\"mpRttMs\":" << mpRtt << ","
        << "\"mpLossPct\":" << mpLoss << ","
        << "\"mpKbps\":" << mpKbps << ","
        << "\"mpQueueDepth\":" << mpQueueDepth << ","
        << "\"mpReconnectOrKfReq\":" << mpReconnects << ","
        << "\"mpErrorCode\":\"" << mpDisconnectCode << "\""
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

} // extern "C"
