// Puente JNI: Kotlin (NativeBridge) <-> C++ (penguinds::Emulator + GlRenderer + Oboe)
// Modificado por PenguinDS (2026-12-15): retiro de la seleccion OpenGL del motor; conserva la presentacion GLES.
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <jni.h>
#include <net/if.h>
#include <netinet/in.h>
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
#include "vk_renderer.h"
#include "ScreenLayout.h"
#include "penguinds/Emulator.h"
#include "penguinds/HardwareProfile.h"
#include "penguinds/P2PMultiplayer.h"

#include <sstream>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS", __VA_ARGS__)

namespace {

// Jerarquia de bloqueos en jni_bridge.cpp (sin inversiones ni bloqueos anidados en rutas calientes):
// 1. g_corePtrMutex (hoja): SOLO para copiar shared_ptr de g_emu / g_audio / g_mic.
//    NUNCA se mantiene durante Stop(), join(), FlushSave(), LoadRom() ni llamadas a g_renderTargetMutex.
// 2. g_renderTargetMutex: callbacks Java de GameLayout.
JavaVM*                                       g_jvm = nullptr;
std::mutex                                    g_corePtrMutex;
std::shared_ptr<penguinds::Emulator>          g_emu;
std::shared_ptr<AudioOutput>                  g_audio;
std::shared_ptr<MicInput>                     g_mic;
std::mutex                                    g_micFallbackMutex;
jclass                                        g_micFallbackCls = nullptr;
jmethodID                                     g_micFallbackStartMid = nullptr;
jmethodID                                     g_micFallbackStopMid = nullptr;
GlRenderer                                    g_glRenderer;
VkRenderer                                    g_vkRenderer;
std::atomic<bool>                             g_useVulkan{false};
std::mutex                                    g_vkWindowMutex;
ANativeWindow*                                g_vkWindow = nullptr;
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

std::mutex        g_hwExtrasMutex;
penguinds::HardwareExtras g_lastHwExtras{};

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
    const bool useVk = g_useVulkan.load(std::memory_order_acquire) && g_vkRenderer.IsReady();
    if (useVk) {
        g_vkRenderer.SubmitFrame(top, bottom);
    } else {
        g_glRenderer.SubmitFrame(top, bottom);
    }
    std::lock_guard<std::mutex> lk(g_renderTargetMutex);
    if (!g_renderTarget || !g_requestRenderMid) return;
    const bool requested = useVk ? g_vkRenderer.TryRequestRender() : g_glRenderer.TryRequestRender();
    if (!requested) return;

    thread_local JniThreadAttacher attacher;
    JNIEnv* env = attacher.Get();
    if (!env) {
        if (useVk) g_vkRenderer.ClearRenderRequest();
        else g_glRenderer.ClearRenderRequest();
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

std::string DetectLocalLanIpv4Local() {
#if defined(__linux__) || defined(__ANDROID__)
    struct ifaddrs* ifaddr = nullptr;
    if (::getifaddrs(&ifaddr) != 0 || !ifaddr) return "127.0.0.1";
    std::string fallback;
    std::string wifiIp;
    std::string hotspotIp;
    for (auto* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) continue;
        char buf[INET_ADDRSTRLEN]{};
        auto* sin = reinterpret_cast<struct sockaddr_in*>(ifa->ifa_addr);
        if (!::inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) continue;
        const std::string ip(buf);
        if (ip.rfind("169.254.", 0) == 0 || ip == "0.0.0.0") continue;
        const std::string name = ifa->ifa_name ? ifa->ifa_name : "";
        // Prefer hotspot / SoftAP interfaces over STA Wi-Fi so dual STA+AP phones show the IP guests reach.
        if (name.rfind("ap", 0) == 0 || name.rfind("swlan", 0) == 0 ||
            name.rfind("softap", 0) == 0 || name.rfind("p2p-wlan", 0) == 0) {
            if (hotspotIp.empty()) hotspotIp = ip;
        } else if (name.rfind("wlan", 0) == 0 || name.rfind("eth", 0) == 0 ||
                   name.rfind("rndis", 0) == 0 || name.rfind("bt-pan", 0) == 0) {
            if (wifiIp.empty()) wifiIp = ip;
        } else if (fallback.empty()) {
            fallback = ip;
        }
    }
    ::freeifaddrs(ifaddr);
    if (!hotspotIp.empty()) return hotspotIp;
    if (!wifiIp.empty()) return wifiIp;
    if (!fallback.empty()) return fallback;
#endif
    return "127.0.0.1";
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
    const std::string localIp = DetectLocalLanIpv4Local();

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
    g_vkRenderer.ResetFrames();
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
    const bool enabled = (linear == JNI_TRUE);
    g_glRenderer.SetFilterLinear(enabled);
    g_vkRenderer.SetFilterLinear(enabled);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setHardware3D(JNIEnv*, jobject, jboolean enabled) {
    penguinds::Config cfgCopy;
    {
        std::lock_guard<std::mutex> lk(g_configStateMutex);
        g_lastConfig.hardware3D = (enabled == JNI_TRUE);
        cfgCopy = g_lastConfig;
    }
    if (auto emu = AcquireEmu()) {
        emu->ApplyConfig(cfgCopy);
    }
    LOGI("Renderer 3D solicitado: %s", (enabled == JNI_TRUE) ? "OpenGL ES 3.0 (hardware)" : "Software (CPU)");
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_isVulkanSupported(JNIEnv*, jobject) {
    return VkRenderer::IsVulkanSupported() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setUseVulkan(JNIEnv*, jobject, jboolean enabled) {
    const bool want = (enabled == JNI_TRUE) && VkRenderer::IsVulkanSupported();
    g_useVulkan.store(want, std::memory_order_release);
    if (!want) {
        g_vkRenderer.ClearRenderRequest();
    }
    LOGI("Backend de presentacion seleccionado: %s", want ? "Vulkan (SPIR-V)" : "OpenGL ES 3.0");
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_onVkSurfaceCreated(
    JNIEnv* env, jobject, jobject surface, jint width, jint height
) {
    if (!surface || width <= 0 || height <= 0) return JNI_FALSE;
    ANativeWindow* nextWin = ANativeWindow_fromSurface(env, surface);
    if (!nextWin) return JNI_FALSE;

    std::lock_guard<std::mutex> lk(g_vkWindowMutex);
    g_vkRenderer.DetachWindow();
    if (g_vkWindow) {
        ANativeWindow_release(g_vkWindow);
        g_vkWindow = nullptr;
    }
    if (!g_useVulkan.load(std::memory_order_acquire)) {
        // Evita reactivar Vulkan si setUseVulkan(false) corrio mientras esperaba el SurfaceHolder.
        ANativeWindow_release(nextWin);
        return JNI_FALSE;
    }
    if (!g_vkRenderer.AttachWindow(nextWin, width, height)) {
        ANativeWindow_release(nextWin);
        g_useVulkan.store(false, std::memory_order_release);
        penguinds::diag::RecordEvent(penguinds::diag::kEventGl, -1, "vk_attach_failed", "fallback_gles");
        return JNI_FALSE;
    }
    g_vkWindow = nextWin;
    penguinds::diag::RecordEvent(penguinds::diag::kEventGl, 2, "vk_surface_created", g_vkRenderer.GetDeviceName().c_str());
    return JNI_TRUE;
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onVkSurfaceChanged(JNIEnv*, jobject, jint width, jint height) {
    std::lock_guard<std::mutex> lk(g_vkWindowMutex);
    if (g_vkRenderer.IsReady() && width > 0 && height > 0) {
        g_vkRenderer.Resize(width, height);
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onVkSurfaceDestroyed(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lk(g_vkWindowMutex);
    g_vkRenderer.DetachWindow();
    if (g_vkWindow) {
        ANativeWindow_release(g_vkWindow);
        g_vkWindow = nullptr;
    }
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_onVkDrawFrame(JNIEnv*, jobject) {
    if (!g_useVulkan.load(std::memory_order_acquire)) return JNI_TRUE;
    int64_t drawNs = 0;
    {
        std::lock_guard<std::mutex> lk(g_vkWindowMutex);
        if (!g_vkRenderer.IsReady()) {
            g_vkRenderer.ClearRenderRequest();
            return JNI_FALSE;
        }
        drawNs = g_vkRenderer.RenderFrame();
    }
    if (drawNs < 0) {
        g_useVulkan.store(false, std::memory_order_release);
        return JNI_FALSE;
    }
    if (drawNs > 0) {
        if (auto emu = AcquireEmu()) {
            emu->RecordPresentFrame(drawNs);
        }
    }
    return JNI_TRUE;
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
    g_vkRenderer.SetScreenRects(topL, topT, topR, topB, botL, botT, botR, botB);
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
    g_vkRenderer.SetScreenTransforms(packed.data(), length, 0, 0);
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
    g_vkRenderer.SetScreenTransforms(packed.data(), length, baseWidth, baseHeight);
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
    g_vkRenderer.ResetFrames();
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

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_bootFirmware(JNIEnv* env, jobject) {
    auto emu = AcquireEmu();
    if (!emu) return env->NewStringUTF("Emulador no inicializado");

    if (auto audio = AcquireAudio()) audio->Stop();
    g_emulationActive.store(false, std::memory_order_release);
    g_micRequestedByCore.store(false, std::memory_order_release);
    if (auto mic = AcquireMic()) mic->Stop();
    g_glRenderer.ResetFrames();
    g_vkRenderer.ResetFrames();

    std::string err;
    if (!emu->BootFirmware(err)) {
        g_romLoaded.store(false, std::memory_order_release);
        penguinds::diag::RecordEvent(penguinds::diag::kEventRom, -3, "firmware_boot_failed", "bios_or_fw_required");
        return env->NewStringUTF(err.empty() ? "No se pudo arrancar el firmware DS" : err.c_str());
    }
    g_romLoaded.store(true, std::memory_order_release);
    penguinds::diag::RecordEvent(penguinds::diag::kEventRom, 0, "firmware_booted", "ok");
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
    g_vkRenderer.ClearRenderRequest();
    const bool useVk = g_useVulkan.load(std::memory_order_acquire);
    const bool hasFrame = useVk ? g_vkRenderer.HasFrame() : g_glRenderer.HasFrame();
    if (hasFrame) {
        const bool req = useVk ? g_vkRenderer.TryRequestRender() : g_glRenderer.TryRequestRender();
        if (req) {
            env->CallVoidMethod(g_renderTarget, g_requestRenderMid);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceCreated(JNIEnv*, jobject) {
    g_glRenderer.OnSurfaceCreated();
    penguinds::diag::RecordEvent(penguinds::diag::kEventGl, 1, "gl_surface_created", "");
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlSurfaceChanged(JNIEnv*, jobject, jint width, jint height) {
    g_glRenderer.OnSurfaceChanged(width, height);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_onGlDrawFrame(JNIEnv* env, jobject) {
    if (g_useVulkan.load(std::memory_order_acquire)) return;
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
    const bool captured = (g_useVulkan.load(std::memory_order_acquire) &&
                           g_vkRenderer.CaptureStackedArgb(pixels)) ||
                          g_glRenderer.CaptureStackedArgb(pixels);
    if (captured && !pixels.empty()) {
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
    if (auto emu = AcquireEmu()) emu->SetButtons((uint32_t)mask);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_touch(JNIEnv*, jobject, jint x, jint y, jboolean down) {
    auto emu = AcquireEmu();
    if (!emu) return;
    if (down) emu->TouchDown(x, y); else emu->TouchUp();
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_setFastForward(JNIEnv*, jobject, jboolean on) {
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

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_destroy(JNIEnv* env, jobject) {
    g_emulationActive.store(false, std::memory_order_release);
    const bool wasRomLoaded = g_romLoaded.exchange(false, std::memory_order_acq_rel);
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
    if (oldMic) oldMic->Stop();
    if (oldEmu) {
        if (wasRomLoaded) oldEmu->FlushSave();
        oldEmu->Stop();
    }
    g_glRenderer.ResetFrames();
    g_vkRenderer.ResetFrames();
    {
        std::lock_guard<std::mutex> lk(g_vkWindowMutex);
        g_vkRenderer.DetachWindow();
        if (g_vkWindow) {
            ANativeWindow_release(g_vkWindow);
            g_vkWindow = nullptr;
        }
    }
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
        << "\"vulkanSupported\":" << (VkRenderer::IsVulkanSupported() ? "true" : "false") << ","
        << "\"vulkanActive\":" << ((g_useVulkan.load(std::memory_order_acquire) && g_vkRenderer.IsReady()) ? "true" : "false") << ","
        << "\"vulkanDevice\":\"" << JsonEscape(g_vkRenderer.GetDeviceName()) << "\","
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
    const bool p2pActive = penguinds::P2PMultiplayer::IsActive();
    std::string mpRole = p2pActive ? "p2p" : "none";
    std::string mpTransport = "p2p_enet";
    bool mpActive = p2pActive;
    uint64_t mpSessionHash = 0;
    int mpPeers = 0;
    float mpRtt = 0.0f, mpLoss = 0.0f, mpKbps = 0.0f;
    uint32_t mpQueueDepth = 0, mpReconnects = 0;
    float mpGuestFps = 0.0f, mpHostEncMs = 0.0f, mpNifiWaitMs = 0.0f;
    uint32_t mpH264Drops = 0, mpH264DupSkips = 0;
    uint64_t mpNifiWaits = 0, mpNifiTimeouts = 0;
    bool mpDedicatedCores = false;
    std::string mpDisconnectCode;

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
        << "\"jitFastMem\":" << (core.jitFastMem ? "true" : "false") << ","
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
        << "\"mpProtocolVersion\":1,"
        << "\"mpTransport\":\"" << mpTransport << "\","
        << "\"mpSessionHash\":\"" << std::hex << mpSessionHash << std::dec << "\","
        << "\"mpPeerCount\":" << mpPeers << ","
        << "\"mpRttMs\":" << mpRtt << ","
        << "\"mpLossPct\":" << mpLoss << ","
        << "\"mpKbps\":" << mpKbps << ","
        << "\"mpQueueDepth\":" << mpQueueDepth << ","
        << "\"mpReconnectOrKfReq\":" << mpReconnects << ","
        << "\"mpGuestFps\":" << mpGuestFps << ","
        << "\"mpHostEncMs\":" << mpHostEncMs << ","
        << "\"mpH264Drops\":" << mpH264Drops << ","
        << "\"mpH264DupSkips\":" << mpH264DupSkips << ","
        << "\"mpNifiWaits\":" << mpNifiWaits << ","
        << "\"mpNifiTimeouts\":" << mpNifiTimeouts << ","
        << "\"mpNifiWaitMs\":" << mpNifiWaitMs << ","
        << "\"mpDedicatedCores\":" << (mpDedicatedCores ? "true" : "false") << ","
        << "\"mpErrorCode\":\"" << mpDisconnectCode << "\""
        << "}";
    return env->NewStringUTF(oss.str().c_str());
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_p2pStartHost(
    JNIEnv* env, jobject, jstring playerName, jint maxPlayers,
    jlong localAddr, jlong ownerAddr, jint ifIndex
) {
    const auto res = penguinds::P2PMultiplayer::StartHost(
        ToStd(env, playerName), static_cast<int>(maxPlayers),
        static_cast<uint32_t>(localAddr), static_cast<uint32_t>(ownerAddr),
        static_cast<unsigned>(std::max(0, static_cast<int>(ifIndex))));
    if (res.code != 0) {
        LOGE("p2pStartHost failed code=%d diag=%s", res.code, res.diagnostic.c_str());
    }
    return static_cast<jint>(res.code);
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_p2pStartClient(
    JNIEnv* env, jobject, jstring playerName, jstring hostIp,
    jlong localAddr, jlong ownerAddr, jint ifIndex
) {
    const auto res = penguinds::P2PMultiplayer::StartClient(
        ToStd(env, playerName), ToStd(env, hostIp),
        static_cast<uint32_t>(localAddr), static_cast<uint32_t>(ownerAddr),
        static_cast<unsigned>(std::max(0, static_cast<int>(ifIndex))));
    if (res.code != 0) {
        LOGE("p2pStartClient failed code=%d diag=%s", res.code, res.diagnostic.c_str());
    }
    return static_cast<jint>(res.code);
}

JNIEXPORT jint JNICALL
Java_com_penguinds_emu_NativeBridge_p2pStartDiscovery(JNIEnv*, jobject) {
    return static_cast<jint>(penguinds::P2PMultiplayer::StartDiscovery().code);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_p2pCancelConnect(JNIEnv*, jobject, jboolean cancel) {
    penguinds::P2PMultiplayer::CancelConnect(cancel == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_penguinds_emu_NativeBridge_p2pStop(JNIEnv*, jobject) {
    penguinds::P2PMultiplayer::Stop();
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_p2pKick(JNIEnv*, jobject, jint playerId) {
    return penguinds::P2PMultiplayer::Kick(static_cast<int>(playerId)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_penguinds_emu_NativeBridge_p2pIsActive(JNIEnv*, jobject) {
    return penguinds::P2PMultiplayer::IsActive() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_penguinds_emu_NativeBridge_p2pGetSnapshotJson(JNIEnv* env, jobject) {
    const std::string json = penguinds::P2PMultiplayer::GetSnapshotJson();
    return env->NewStringUTF(json.c_str());
}

} // extern "C"
