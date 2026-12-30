// PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
// Modificado por PenguinDS (2026-12-15): renderer, pantalla principal arriba y opción SRAM en savestates.
// Esta clase NO conoce Android: recibe bytes de ROM y entrega frames/audio.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include "RomBuffer.h"
#include "GameCompat.h"
#include <string>
#include <thread>

namespace melonDS { class NDS; }

namespace penguinds {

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

enum class FrameSkipMode : int {
    kNone = 0,
    kManual = 1,
    kAutomatic = 2,
};

struct Config {
    std::string dataDir;                     // carpeta privada para archivos locales
    std::string firmwareUsername = "PenguinDS";  // nombre de usuario en firmware generado (max 10 UTF-16)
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
    bool hardware3D = true;                  // 3D por hardware OpenGL ES 3.0 (respaldo automatico a SoftRenderer3D)
    bool threadedRender = true;              // renderer 3D por software en hilo aparte
    bool disableEdgeMarking = false;         // conservar el pase de contornos por defecto
    bool depth16Bit = false;                 // buffer de profundidad 3D de 16 bits (ahorro en gama baja)
    bool adaptivePerformance = false;        // gobernador adaptativo opt-in para picos de carga
    bool keepMainScreenTop = false;           // mantener el motor 3D en la pantalla superior
    bool includeSavestateSram = true;          // mantener compatibilidad incluyendo SRAM por defecto
    FrameSkipMode frameSkipMode = FrameSkipMode::kNone;
    int maxConsecutiveFrameSkips = 0;
    bool safeFrameSkip = true;
    int audioSampleRate = 48000;
    int audioInterpolation = 0;              // 0=None, 1=Linear, 2=Cosine, 3=Cubic
    int audioBitDepth = 0;                   // 0=Auto, 1=10-bit, 2=16-bit
    int fastForwardMultiplier = 200;         // speed percent; 0 = unlimited
    bool fastForwardFrameSkip = true;        // salto medido en avance rapido (evita congelar video / acelerar pruebas)
    MicSource micSource = MicSource::kSilence;

    // Opciones de instancia secundaria (Host headless para thin-clients):
    bool headlessGuest = false;              // sin render en Host GPU/Oboe; afina cache y postproceso
    bool disablePostProcess = false;         // desactiva postproceso/brillo en instancias headless
    bool delegateAudioSpu = false;           // salta mezcla pesada blip_buf en Host y sincroniza registros SPU
    int guestIndex = 0;                      // 0 = Host local; 1..7 = invitado
    bool lowMemGuest = false;                // presupuesto reducido de cache de texturas
};

// Se llama desde el hilo de emulacion despues de cada frame renderizado (no omitido).
// top/bottom: 256x192 pixeles, formato 0xAARRGGBB (little endian). Validos solo durante la llamada.
using FrameCallback = std::function<void(const uint32_t* top, const uint32_t* bottom)>;
using MicReadCallback = std::function<int(int16_t* out, int maxSamples)>;
using MicActiveCallback = std::function<void(bool active)>;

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
    bool LoadRom(RomBuffer data, uint32_t size,
                 const std::string& romName, const std::string& savePath,
                 std::string& error);

    // Arranca el menu oficial de la Nintendo DS (incluye Descarga DS / DS Download Play)
    // sin cartucho insertado. Requiere BIOS ARM9/ARM7 nativas y firmware arrancable.
    bool BootFirmware(std::string& error);
    const char* GetLoadedGameCode() const noexcept { return gameCode_; }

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
    void SetFastForward(bool on) { fastForward_.store(on, std::memory_order_release); }
    void SetFirmwareUsername(const std::string& username);
    void ApplyConfig(const Config& cfg);
    void SetMicSource(MicSource source);
    void SetFrameCallback(FrameCallback cb);
    void SetMicCallbacks(MicReadCallback readCb, MicActiveCallback activeCb);

    // --- Savestates y volcado de partida ---
    bool SaveStateToFile(const std::string& path);
    bool LoadStateFromFile(const std::string& path);
    bool FlushSave();

    // Ejecuta UN frame en el hilo que llama (usado por el runner headless).
    void RunOneFrame();

    // --- Entrada (cualquier hilo) ---
    // Orden release/acquire: el hilo de emulacion ve la ultima mascara/coordenada sin carreras.
    void SetButtons(uint32_t pressedMask) { buttons_.store(pressedMask, std::memory_order_release); }
    void TouchDown(int x, int y) {
        touchX_.store(x, std::memory_order_relaxed);
        touchY_.store(y, std::memory_order_relaxed);
        pendingTapX_.store(x, std::memory_order_relaxed);
        pendingTapY_.store(y, std::memory_order_relaxed);
        pendingTap_.store(true, std::memory_order_release);
        touching_.store(true, std::memory_order_release);
    }
    void TouchUp() { touching_.store(false, std::memory_order_release); }
    void SetLidClosed(bool closed) { lidClosed_.store(closed, std::memory_order_release); }

    // --- Multijugador / helpers de sesion ---
    void SetClientSkipRequest(bool skip) noexcept { clientSkipRequested_.store(skip, std::memory_order_release); }
    bool ReadSpuRegisterSnapshot(uint8_t out[264]);
    bool ReadSaveBytes(std::vector<uint8_t>& out);
    bool ReplaceSaveBytes(const uint8_t* data, uint32_t size);
    const std::string& GetSavePath() const noexcept { return savePath_; }
    void SetDelegateAudioSpu(bool enabled) noexcept;
    // Ajusta temporalmente render 3D del Host (Depth16 + sin edge marking + auto-skip max 1)
    // en SoCs con <=2 cores rapidos o salas con multiples invitados, sin alterar preferencias guardadas.
    void SetHostMultiplayerBoost(bool enabled) noexcept;
    // Despierta al hilo de emulacion si esta durmiendo en PaceFrame() (p. ej. al llegar un CMD Ni-Fi).
    // No altera el ritmo promedio de 59.8261 Hz porque nextFrameNs_ avanza con normalidad.
    void WakeFromPace() noexcept;

    // --- Audio (llamado desde el hilo de audio) ---
    void SetAudioActive(bool active, int bufferFrames);
    void SetAudioSampleRate(int sampleRate);
    void ReadAudio(int16_t* out, int frames);   // estereo intercalado, s16
    // Solo consume si hay al menos `frames` disponibles; devuelve 0 sin relleno ni underrun falso.
    int TryReadAudioBlock(int16_t* out, int frames);

    // --- Microfono (llamado desde Platform::Mic_*) ---
    void OnMicStart();
    void OnMicStop();
    int ReadMicInput(int16_t* out, int maxSamples);

    // --- Metricas de presentacion / FPS ---
    void RecordPresentFrame(int64_t durationNs);
    float GetCurrentEmuFps() const { return currentEmuFps_.load(std::memory_order_relaxed); }
    float GetCurrentPresentFps() const { return currentPresentFps_.load(std::memory_order_relaxed); }
    float GetCurrentFrameTimeAverageMs() const { return currentEmuFrameAvgMs_.load(std::memory_order_relaxed); }
    float GetCurrentFrameTimeP50Ms() const { return currentEmuFrameP50Ms_.load(std::memory_order_relaxed); }
    float GetCurrentFrameTimeP95Ms() const { return currentEmuFrameP95Ms_.load(std::memory_order_relaxed); }
    float GetCurrentFrameTimeP99Ms() const { return currentEmuFrameP99Ms_.load(std::memory_order_relaxed); }
    float GetCurrentCpuBusyPercent() const { return currentCpuBusyPercent_.load(std::memory_order_relaxed); }
    uint32_t GetLastSecondSkippedFrames() const { return currentSkippedFrames_.load(std::memory_order_relaxed); }
    float GetLastSecondSkippedPercent() const { return currentSkippedPercent_.load(std::memory_order_relaxed); }
    uint64_t GetTotalAudioUnderrunFrames() const { return audioUnderrunFrames_.load(std::memory_order_relaxed); }
    int GetAudioBufferFrames() const { return audioBufFrames_.load(std::memory_order_relaxed); }
    int GetAudioQueuedFrames() const { return audioQueuedFrames_.load(std::memory_order_relaxed); }
    int32_t GetAudioXRunCount() const { return audioXRunCount_.load(std::memory_order_relaxed); }
    void SetAudioXRunCount(int32_t xruns) { audioXRunCount_.store(xruns, std::memory_order_relaxed); }
    uint64_t GetPeakRssKb() const { return peakRssKb_.load(std::memory_order_relaxed); }
    uint64_t GetCurrentRssKb() const { return currentRssKb_.load(std::memory_order_relaxed); }
    bool IsAudioActive() const { return audioActive_.load(std::memory_order_relaxed); }
    int GetAudioSampleRate() const { return audioSampleRate_.load(std::memory_order_relaxed); }
    bool IsPaused() const { return paused_.load(std::memory_order_acquire); }
    MicSource GetMicSource() const { return static_cast<MicSource>(micSource_.load(std::memory_order_relaxed)); }

    struct CoreDiagCounters {
        uint64_t texHits = 0;
        uint64_t texMisses = 0;
        uint64_t texEvictions = 0;
        uint64_t texInvalidations = 0;
        uint64_t texBytes = 0;
        uint64_t texEntries = 0;
        uint64_t jitCompiled = 0;
        uint64_t jitRestored = 0;
        uint64_t jitInvalidations = 0;
        uint64_t jitResets = 0;
        uint64_t jitCompileTimeNs = 0;
        bool jitEnabled = false;
        bool jitFastMem = false;
    };
    CoreDiagCounters GetDiagCounters() noexcept;

    // --- Llamadas desde Platform (no usar directamente) ---
    void OnNdsSaveWrite(const uint8_t* data, uint32_t len, uint32_t offset, uint32_t writeLen);

private:
    void ThreadMain();
    void ApplyInput();
    void ApplyPendingRuntimeSettings();
    void ApplyRendererAndAudioSettings(const Config& localCfg, int adaptiveLevel);
    void UpdateAdaptiveGovernor(int64_t frameWorkNs, bool isFastForward);
    bool ShouldSkipFrame();
    void SyncRtcToSystemTime();
    void PaceFrame();
    bool WriteFullSaveLocked();

    Config cfg_;
    std::mutex configMutex_;
    std::atomic<bool> runtimeSettingsDirty_{false};
    std::atomic<int> fastForwardMultiplier_{200};
    std::atomic<bool> fastForwardFrameSkip_{true};
    std::atomic<bool> adaptivePerformance_{false};
    int adaptiveLevel_ = 0;
    int adaptiveSlowFrames_ = 0;
    int adaptiveFastFrames_ = 0;
    int adaptiveCooldown_ = 0;
    int adaptiveDwellNeeded_ = 120;
    int adaptiveProbeLeft_ = 0;
    size_t texCacheBudgetBytes_ = 8 * 1024 * 1024;
    size_t texCacheMaxEntries_ = 4096;
    size_t texCacheRecycleMaxEntries_ = 32;
    std::atomic<int> micSource_{static_cast<int>(MicSource::kSilence)};
    // Parametros de salto de fotogramas que lee el hilo de emulacion en cada frame
    // (evita copiar toda la Config, con sus std::string, bajo mutex 60 veces por segundo).
    std::atomic<int> frameSkipMode_{static_cast<int>(FrameSkipMode::kNone)};
    std::atomic<int> frameSkipMax_{0};
    std::atomic<bool> frameSkipSafe_{true};
    FrameSkipMode lastFrameSkipMode_ = FrameSkipMode::kNone;
    int lastMaxConsecutiveFrameSkips_ = 0;
    int manualFrameSkipsRemaining_ = 0;
    int consecutiveFrameSkips_ = 0;
    bool automaticFrameSkipActive_ = false;
    int automaticSkipRamp_ = 1;      // limite inicial de saltos seguidos; sube si el atraso persiste
    bool currentFrameSkipped_ = false; // salto ya decidido para este frame (y su 3D ya se lanzo acorde)
    double autoSkipWorkEstimateNs_[2] = {0.0, 0.0}; // [0]=con dibujado, [1]=saltado
    bool pacingActive_ = false;      // solo hilo de emulacion; el runner headless no salta solo
    bool pacingFastForward_ = false; // ultimo estado de avance rapido visto por PaceFrame
    bool runFastForward_ = false;    // ultimo estado de avance rapido visto por RunOneFrame
    int64_t lastFastForwardPresentNs_ = 0; // cadencia de presentacion (~60 Hz) durante avance rapido
    int64_t pacingLagNs_ = 0;        // solo hilo de emulacion; 0 en el runner headless (sin salto automatico)
    double audioSkew_ = 1.0;    // velocidad de remuestreo actual del SPU (1.0 = nominal)

    std::unique_ptr<melonDS::NDS> nds_;
    std::mutex ndsMutex_;       // protege el reemplazo de nds_ frente al hilo de audio
    std::mutex emuStepMutex_;   // serializa un frame frente a Reset / Savestate / FlushSave
    std::string romName_;
    char gameCode_[5]{};
    GameCompatHints gameCompat_{};

    std::mutex lifecycleMutex_; // serializa Start()/Stop() frente al hilo de emulacion
    std::thread thread_;
    std::thread::id emuThreadId_{};
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    bool inFrame_ = false;      // protegido por pauseMutex_
    std::atomic<bool> fastForward_{false};
    std::mutex pauseMutex_;
    std::condition_variable pauseCv_;
    std::condition_variable pauseAckCv_;
    std::mutex paceMutex_;
    std::condition_variable paceCv_;
    std::atomic<uint64_t> paceWakeSeq_{0};
    std::atomic<bool> paceWakePending_{false};

    std::atomic<uint32_t> buttons_{0};
    std::atomic<int> touchX_{0}, touchY_{0};
    std::atomic<bool> touching_{false};
    std::atomic<int> pendingTapX_{0}, pendingTapY_{0};
    std::atomic<bool> pendingTap_{false};
    std::atomic<bool> lidClosed_{false};
    bool wasTouching_ = false;
    bool wasLidClosed_ = false;

    std::atomic<bool> clientSkipRequested_{false};
    std::atomic<bool> delegateAudioSpu_{false};
    std::atomic<bool> hostMpBoost_{false};
    bool isHeadlessGuest_ = false;

    FrameCallback frameCb_;
    std::mutex cbMutex_;

    MicReadCallback micReadCb_;
    MicActiveCallback micActiveCb_;
    std::mutex micMutex_;
    uint32_t noiseState_ = 0x12345678u;
    int32_t blowLp_ = 0;
    uint32_t blowPhase_ = 0;

    // Estado de audio (el hilo de emulacion nunca se bloquea esperando al hilo de audio)
    std::atomic<bool> audioActive_{false};
    std::atomic<int> audioBufFrames_{1024};
    std::atomic<int> audioSampleRate_{48000};
    std::atomic<int> audioQueuedFrames_{0};
    std::atomic<int32_t> audioXRunCount_{-1};
    std::atomic<int> pendingSampleRate_{0};
    std::atomic<bool> hasLastAudio_{false};
    std::atomic<int16_t> lastAudioLeft_{0};
    std::atomic<int16_t> lastAudioRight_{0};
    std::atomic<int> audioFadeInRemaining_{0};
    std::atomic<uint64_t> audioUnderrunFrames_{0};
    std::atomic<uint64_t> peakRssKb_{0};
    std::atomic<uint64_t> currentRssKb_{0};
    int64_t nextFrameNs_ = 0;

    // Desglose de tiempo por fase (solo hilo de emulacion); se vuelca en el log "PerfPhases" cada segundo.
    int64_t perfRunNs_ = 0;        // nds_->RunFrame(): ARM9 + ARM7 + 2D + 3D + SPU + DMA/timers/IPC
    int64_t perfCallbackNs_ = 0;   // frameCb_: copia del frame + aviso al hilo GL (incluye espera de mutex)
    int64_t perfSleepNs_ = 0;      // tiempo dormido en PaceFrame = margen real de CPU

    // Contadores de presentacion para log de rendimiento por segundo y HUD FPS
    std::atomic<uint32_t> presentFrames_{0};
    std::atomic<int64_t> presentWorkNs_{0};
    std::atomic<uint32_t> skippedFramesCounter_{0};
    std::atomic<float> currentEmuFps_{0.0f};
    std::atomic<float> currentPresentFps_{0.0f};
    std::atomic<float> currentEmuFrameAvgMs_{0.0f};
    std::atomic<float> currentEmuFrameP50Ms_{0.0f};
    std::atomic<float> currentEmuFrameP95Ms_{0.0f};
    std::atomic<float> currentEmuFrameP99Ms_{0.0f};
    std::atomic<float> currentCpuBusyPercent_{0.0f};
    std::atomic<uint32_t> currentSkippedFrames_{0};
    std::atomic<float> currentSkippedPercent_{0.0f};

    // Guardado
    void FlushDirtySaveIfDue(bool force = false);
    bool FlushDirtySaveLocked();
    std::string savePath_;
    std::mutex saveMutex_;
    uint32_t saveFileLen_ = 0;
    bool saveDirty_ = false;
    uint32_t saveDirtyMin_ = 0;
    uint32_t saveDirtyMax_ = 0;
    int64_t saveFirstDirtyNs_ = 0;
    int64_t saveLastWriteNs_ = 0;
};

} // namespace penguinds
