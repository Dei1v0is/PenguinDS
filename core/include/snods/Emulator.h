// SNODS - capa propia sobre el nucleo de melonDS (GPLv3).
// Modificado por SNODS (2026-12-12): configuracion de marca, firmware, audio/video/mic y FPS.
// Esta clase NO conoce Android: recibe bytes de ROM y entrega frames/audio.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace melonDS { class NDS; }

namespace snods {

constexpr int kScreenW = 256;
constexpr int kScreenH = 192;

// Botones (1 = pulsado). El orden coincide con el registro KEYINPUT de la DS.
enum Button : uint32_t {
    kA = 1u << 0,  kB = 1u << 1,  kSelect = 1u << 2, kStart = 1u << 3,
    kRight = 1u << 4, kLeft = 1u << 5, kUp = 1u << 6, kDown = 1u << 7,
    kR = 1u << 8,  kL = 1u << 9,  kX = 1u << 10, kY = 1u << 11,
};

enum class MicSource : int {
    kSilence = 0,
    kWhiteNoise = 1,
    kDevice = 2,
};

struct Config {
    std::string dataDir;                     // carpeta privada para archivos locales
    std::string firmwareUsername = "snoDS";  // nombre de usuario en firmware generado (max 10 UTF-16)
    int firmwareLanguage = 5;                // 0=JA, 1=EN, 2=FR, 3=DE, 4=IT, 5=ES
    int firmwareBirthdayMonth = 1;           // 1..12
    int firmwareBirthdayDay = 1;             // 1..31
    int firmwareFavoriteColor = 1;           // 0..15

    // BIOS/Firmware opcionales aportados por el usuario (vacio = usar FreeBIOS/firmware libre)
    std::string arm9BiosPath;
    std::string arm7BiosPath;
    std::string firmwarePath;

    bool useJit = true;                      // activo en arm64 cuando JIT_ENABLED esta definido
    bool syncRtc = true;                     // sincronizar reloj RTC con la hora del sistema
    std::string rendererId = "opengl";       // "software" u "opengl"
    bool threadedRender = true;              // renderer 3D por software en hilo aparte
    int renderScale = 1;                     // escala interna (SoftRenderer = 1x nativo)
    int audioSampleRate = 48000;
    int audioInterpolation = 0;              // 0=None, 1=Linear, 2=Cosine, 3=Cubic
    int audioBitDepth = 0;                   // 0=Auto, 1=10-bit, 2=16-bit
    int fastForwardMultiplier = 2;           // 2, 3, 4 o 0 (sin limite)
    MicSource micSource = MicSource::kSilence;
};

// Se llama desde el hilo de emulacion despues de cada frame.
// top/bottom: 256x192 pixeles, formato 0xAARRGGBB (little endian). Validos solo durante la llamada.
using FrameCallback = std::function<void(const uint32_t* top, const uint32_t* bottom)>;
using SharedFrameCallback = std::function<bool(
    uint32_t texture, int width, int height, uintptr_t producerFence)>;
using MicReadCallback = std::function<int(int16_t* out, int maxSamples)>;
using MicActiveCallback = std::function<void(bool active)>;
using GraphicsContextMakeCurrent = std::function<bool()>;
using GraphicsContextRelease = std::function<void()>;

class Emulator {
public:
    explicit Emulator(const Config& cfg);
    ~Emulator();

    Emulator(const Emulator&) = delete;
    Emulator& operator=(const Emulator&) = delete;

    // Crea la consola (BIOS/firmware libres incluidos en melonDS si el usuario no aporta archivos).
    bool InitConsole(std::string& error);

    // Carga una ROM (.nds). 'savePath' es donde se guarda la partida (.sav).
    bool LoadRom(std::unique_ptr<uint8_t[]> data, uint32_t size,
                 const std::string& romName, const std::string& savePath,
                 std::string& error);

    // Reinicia la consola (como pulsar el boton de reset).
    void Reset();
    // Marca la consola como "encendida"; Start() ya lo hace. Util en el runner headless.
    bool Begin();

    // --- Control del hilo de emulacion ---
    void Start();
    void Pause();
    void Resume();
    void Stop();
    bool IsRunning() const { return running_; }
    void SetFastForward(bool on) { fastForward_ = on; }
    void SetFirmwareUsername(const std::string& username);
    void ApplyConfig(const Config& cfg);
    void SetMicSource(MicSource source);
    void SetFrameCallback(FrameCallback cb);
    void SetSharedFrameCallback(SharedFrameCallback cb);
    void SetPresentationFence(uint32_t texture, uintptr_t fence);
    void SetGraphicsContextCallbacks(
        GraphicsContextMakeCurrent makeCurrent,
        GraphicsContextRelease release
    );
    void SetMicCallbacks(MicReadCallback readCb, MicActiveCallback activeCb);

    // --- Savestates y volcado de partida ---
    bool SaveStateToFile(const std::string& path);
    bool LoadStateFromFile(const std::string& path);
    bool FlushSave();

    // Ejecuta UN frame en el hilo que llama (usado por el runner headless).
    void RunOneFrame();

    // --- Entrada (cualquier hilo) ---
    void SetButtons(uint32_t pressedMask) { buttons_ = pressedMask; }
    void TouchDown(int x, int y) { touchX_ = x; touchY_ = y; touching_ = true; }
    void TouchUp() { touching_ = false; }

    // --- Audio (llamado desde el hilo de audio) ---
    void SetAudioActive(bool active, int bufferFrames);
    void SetAudioSampleRate(int sampleRate);
    void ReadAudio(int16_t* out, int frames);   // estereo intercalado, s16

    // --- Microfono (llamado desde Platform::Mic_*) ---
    void OnMicStart();
    void OnMicStop();
    int ReadMicInput(int16_t* out, int maxSamples);

    // --- Metricas de presentacion / FPS ---
    void RecordPresentFrame(int64_t durationNs);
    float GetCurrentEmuFps() const { return currentEmuFps_.load(std::memory_order_relaxed); }
    float GetCurrentPresentFps() const { return currentPresentFps_.load(std::memory_order_relaxed); }

    // --- Llamadas desde Platform (no usar directamente) ---
    void OnNdsSaveWrite(const uint8_t* data, uint32_t len, uint32_t offset, uint32_t writeLen);

private:
    void ThreadMain();
    void ApplyInput();
    void ApplyPendingRuntimeSettings();
    void SyncRtcToSystemTime();
    void PaceFrame();
    bool WriteFullSaveLocked();

    Config cfg_;
    std::mutex configMutex_;
    std::atomic<bool> runtimeSettingsDirty_{false};
    std::atomic<bool> rendererSelectionDirty_{false};
    std::atomic<int> fastForwardMultiplier_{2};
    std::atomic<int> micSource_{static_cast<int>(MicSource::kSilence)};

    std::unique_ptr<melonDS::NDS> nds_;
    std::mutex ndsMutex_;       // protege el reemplazo de nds_ frente al hilo de audio
    std::mutex emuStepMutex_;   // serializa un frame frente a Reset / Savestate / FlushSave
    std::string romName_;

    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> fastForward_{false};
    std::mutex pauseMutex_;
    std::condition_variable pauseCv_;

    std::atomic<uint32_t> buttons_{0};
    std::atomic<int> touchX_{0}, touchY_{0};
    std::atomic<bool> touching_{false};
    bool wasTouching_ = false;

    FrameCallback frameCb_;
    SharedFrameCallback sharedFrameCb_;
    std::mutex cbMutex_;
    GraphicsContextMakeCurrent graphicsContextMakeCurrent_;
    GraphicsContextRelease graphicsContextRelease_;
    std::mutex graphicsContextMutex_;
    bool graphicsContextCurrent_ = false;

    MicReadCallback micReadCb_;
    MicActiveCallback micActiveCb_;
    std::mutex micMutex_;
    uint32_t noiseState_ = 0x12345678u;

    // Estado de audio (el hilo de emulacion nunca se bloquea esperando al hilo de audio)
    std::atomic<bool> audioActive_{false};
    std::atomic<int> audioBufFrames_{1024};
    std::atomic<int> pendingSampleRate_{0};
    std::atomic<bool> hasLastAudio_{false};
    std::atomic<int16_t> lastAudioLeft_{0};
    std::atomic<int16_t> lastAudioRight_{0};
    int64_t nextFrameNs_ = 0;

    // Contadores de presentacion para log de rendimiento por segundo y HUD FPS
    std::atomic<uint32_t> presentFrames_{0};
    std::atomic<int64_t> presentWorkNs_{0};
    std::atomic<float> currentEmuFps_{0.0f};
    std::atomic<float> currentPresentFps_{0.0f};

    // Guardado
    std::string savePath_;
    std::mutex saveMutex_;
    uint32_t saveFileLen_ = 0;
};

} // namespace snods
