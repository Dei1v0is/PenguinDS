// PenguinDS - Motor multijugador 100% offline sobre LAN / Wi-Fi 5 GHz / Hotspot local.
// Arquitectura Host / Thin-Client sobre UDP local sin Internet, sin servidores externos,
// sin STUN/TURN, sin NAT traversal ni UDP Hole Punching.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "penguinds/Capacity.h"
#include "penguinds/Emulator.h"
#include "penguinds/MediaCodec.h"
#include "penguinds/NiFiHub.h"
#include "penguinds/OfflineProtocol.h"

namespace penguinds {

struct HostSlotStatus {
    int slot = 0;               // 1..7
    bool connected = false;
    bool ready = false;
    std::string clientIp;
    std::string clientName;
    float rttMs = 0.0f;
    float fps = 0.0f;
    float kbps = 0.0f;
    std::uint32_t skippedFrames = 0;
    std::uint32_t dirtyTilesLast = 0;
    std::uint32_t unackedFrames = 0;
    // v3: pipeline realmente activo en este invitado y fallbacks reportados.
    std::string videoCodec = "raw";       // "h264" o "raw"
    std::string audioCodec = "adpcm";     // "aac", "adpcm" o "spu"
    bool videoFallback = false;           // encoder H.264 fallo o cliente lo pidio
    bool audioFallback = false;           // decoder AAC fallo -> ADPCM
    std::string encoderName;              // codec MediaCodec H.264 en uso
    float convertMs = 0.0f;               // ultima conversion RGB565->NV12 medida
    std::uint32_t h264Frames = 0;         // access units H.264 enviados
    std::string videoError;               // motivo del fallback si aplica
};

struct HostRoomStatus {
    bool running = false;
    std::uint64_t roomId = 0;
    std::uint32_t session = 0;
    int guestCount = 0;         // exacto seleccionado (1..7)
    int connectedGuests = 0;
    int profile = kProfileDuo;
    int keyframeMs = 1500;
    bool delegateAudioSpu = false;
    bool adaptiveGuestSkip = true;
    std::string localIp;
    std::string romName;
    bool acceptJoins = true;
    int governorLoadStage = 0;
    int governorBitrateKbps = 2500;
    std::string governorLastNotice;
    std::string governorLastNoticeEs;
    float minFps = 0.0f;
    float frameP95Ms = 0.0f;
    float maxLatencyMs = 0.0f;
    float maxLossPercent = 0.0f;
    int thermalStatus = 0;
    std::vector<HostSlotStatus> slots;
    std::string lastError;
};

struct DiscoveredRoom {
    std::string hostIp;
    std::string hostName;
    std::uint64_t roomId = 0;
    std::uint32_t session = 0;
    std::uint64_t romHash = 0;
    std::uint16_t freeMask = 0;
    std::uint16_t keyframeMs = 1500;
    std::uint16_t mediaPort = kMediaPort;
    std::uint8_t profile = kProfileDuo;
    std::int64_t lastSeenMs = 0;
};

struct ClientStatus {
    int state = 0;              // 0=idle, 1=discovering, 2=connecting, 3=connected, 4=error, 5=closed
    std::string hostIp;
    std::string hostName;
    std::string playerName;
    int slot = 0;               // 1..7
    float rttMs = 0.0f;
    float videoFps = 0.0f;
    float kbps = 0.0f;
    float lossPercent = 0.0f;
    std::uint32_t lastFrameId = 0;
    std::uint32_t keyframeRequests = 0;
    bool audioDelegatedSpu = false;
    bool saveTransferred = false;
    std::string lastError;
    // v3: codec recibido/decodificado y fallbacks del cliente.
    std::string videoCodec = "raw";       // "h264" o "raw"
    std::string audioCodec = "adpcm";     // "aac", "adpcm" o "spu"
    bool videoFallback = false;
    bool audioFallback = false;
    std::string decoderName;              // nombre del decoder H.264 en uso
    std::uint32_t h264Frames = 0;         // access units H.264 decodificados
    std::string videoError;
};

// Prepara una ROM compartida en solo lectura (rellenada a potencia de 2 una sola vez si hace falta).
bool PrepareSharedRom(RomBuffer input, std::uint32_t inputSize,
                      std::shared_ptr<const std::uint8_t[]>& outShared,
                      std::uint32_t& outPaddedSize,
                      std::uint64_t& outHash);

// Configuracion EXACTA de un invitado headless. La usan OfflineHostSession::Start y el
// benchmark de capacidad para garantizar que se mide la misma carga que la sesion real.
Config MakeGuestEmulatorConfig(const Config& baseEmuConfig, const std::string& dataDir,
                               int slotId, int guestCount, bool delegateAudioSpu) noexcept;

// Obtiene la IPv4 local de Wi-Fi/Hotspot (sin Internet).
std::string DetectLocalLanIpv4();

class OfflineHostSession {
public:
    struct Config {
        int guestCount = 1;                 // 1..7 (Host + N invitados = 2..8 totales)
        int profile = kProfileDuo;          // kProfileDuo/Squad/Full
        int keyframeMs = 1500;              // 1000..2000
        bool delegateAudioSpu = false;
        bool adaptiveGuestSkip = true;
        bool allowSaveTransfer = true;
        std::string romName;
        std::string hostName;
        std::string saveDir;
        std::string dataDir;
        penguinds::Config baseEmuConfig{};
        std::shared_ptr<const std::uint8_t[]> sharedRom;
        std::uint32_t romSize = 0;
        std::uint64_t romHash = 0;
        std::uint16_t controlPort = kControlPort;
        std::uint16_t mediaPort = kMediaPort;
        int socketBufferBytes = 512 * 1024;
        std::string preferredEncoderName;
        int initialBitrateKbps = 0; // 0 = derivado del perfil
    };

    OfflineHostSession();
    ~OfflineHostSession();

    OfflineHostSession(const OfflineHostSession&) = delete;
    OfflineHostSession& operator=(const OfflineHostSession&) = delete;

    // Instancia EXACTAMENTE cfg.guestCount emuladores secundarios headless.
    bool Start(Emulator* hostEmulator, const Config& cfg, std::string& error);
    void Stop();
    bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    void UpdateThermalStatus(int thermalStatus, float thermalHeadroom) noexcept;
    std::vector<GovernorEvent> DrainSessionEvents();
    HostRoomStatus GetStatus() const;

private:
    struct GuestSlot;

    void NetworkLoop();
    void HandleControlPacket(const std::uint8_t* data, std::size_t len, const void* addrPtr);
    void HandleMediaPacket(const std::uint8_t* data, std::size_t len, const void* addrPtr);
    void PumpVideoAndAudio();
    void SendVideoFrame(GuestSlot& slot, bool isKeyframe, std::uint32_t frameId);
    bool SendVideoFrameH264(GuestSlot& slot, bool isKeyframe, std::uint32_t frameId);
    bool EnsureH264Encoder(GuestSlot& slot);
    void DisableH264(GuestSlot& slot, const char* reason);
    void DrainH264Outputs(GuestSlot& slot);
    bool SendEncodedVideoPayload(GuestSlot& slot, std::uint32_t frameId, bool isKeyframe,
                                 std::uint32_t baseFrameId, VideoCodec codec,
                                 const std::uint8_t* wire, std::size_t wireSize,
                                 std::uint32_t crc, std::uint32_t rawSize,
                                 std::uint32_t dirtyTiles);
    void SendAudioForSlot(GuestSlot& slot);
    void SendSaveToClient(GuestSlot& slot, bool wantSave);
    void PumpSaveTransfers();
    void BroadcastRoomClose();
    void UpdateSlotMetrics(GuestSlot& slot, std::int64_t nowMs);
    void ReleaseSlot(GuestSlot& slot);
    bool EnsureGuestLoaded(GuestSlot& slot);
    void ResendFragments(GuestSlot& slot, const NackBody& nack);
    void CloseSockets() noexcept;

    Config cfg_{};
    Emulator* hostEmu_ = nullptr;
    std::unique_ptr<NiFiHub> hub_;
    std::vector<std::unique_ptr<GuestSlot>> guests_;

    int controlSock_ = -1;
    int mediaSock_ = -1;
    std::uint64_t roomId_ = 0;
    std::uint32_t session_ = 0;
    std::atomic<std::uint16_t> ctrlSeq_{0}; // se toca desde el hilo de red y desde Disconnect/Stop
    std::string localIp_;

    std::atomic<bool> running_{false};
    std::atomic<bool> acceptJoins_{true};
    std::atomic<int> thermalStatusHint_{-1};
    std::atomic<int> thermalHeadroomBits_{0}; // IEEE-754 float bits; <0 desconocido
    std::atomic<std::int64_t> lastGuestJoinMs_{0};
    std::thread netThread_;
    SessionGovernor governor_;
    int currentBitrateKbps_ = 2000;
    std::mutex eventsMutex_;
    std::vector<GovernorEvent> pendingEvents_;
    mutable std::mutex statusMutex_;
    HostRoomStatus cachedStatus_{};
    std::string lastError_;
};

class OfflineClientSession {
public:
    using Frame565Callback = std::function<void(const std::uint8_t* frame565)>;

    struct Config {
        std::string hostIp;                 // vacio = descubrimiento por broadcast LAN
        std::string playerName;
        int firmwareLanguage = 5;
        int firmwareFavoriteColor = 11;
        int firmwareBirthdayMonth = 1;
        int firmwareBirthdayDay = 1;
        bool threadedRender = true;
        bool edgeMarkingEnabled = false;
        bool depth16Bit = true;
        int frameSkipMode = 2;
        int maxFrameSkips = 1;
        std::uint16_t controlPort = kControlPort;
        std::uint16_t mediaPort = 0;        // 0 = efimero automatico
        bool wantSaveOnLeave = true;
        std::string saveOutputPath;
        int socketBufferBytes = 512 * 1024;
        std::string preferredDecoderName;
        bool decoderLowLatency = true;
    };

    OfflineClientSession();
    ~OfflineClientSession();

    OfflineClientSession(const OfflineClientSession&) = delete;
    OfflineClientSession& operator=(const OfflineClientSession&) = delete;

    void SetFrameCallback(Frame565Callback cb);
    // Superficie nativa (ANativeWindow* de SurfaceTexture) para el decoder H.264 -> textura OES.
    void SetVideoSurface(void* nativeWindow);
    // Aviso al hilo GL de que hay un frame H.264 decodificado listo para updateTexImage.
    using VideoReadyCallback = std::function<void()>;
    void SetVideoReadyCallback(VideoReadyCallback cb);
    void StartDiscovery(std::uint16_t controlPort = kControlPort);
    std::vector<DiscoveredRoom> GetDiscoveredRooms() const;

    bool Connect(const Config& cfg, std::uint64_t roomId = 0, std::string* outError = nullptr);
    void Disconnect(bool requestSave = true);
    bool IsConnected() const noexcept { return state_.load(std::memory_order_acquire) == 3; }

    // Entrada local del cliente (cualquier hilo, lock-free).
    void SetButtons(std::uint32_t pressedMask) noexcept;
    void SetTouch(int x, int y, bool down) noexcept;
    void SetLidClosed(bool closed) noexcept;

    // Salida de audio Oboe del cliente (lock-free, cero malloc).
    void SetOutputSampleRate(int sampleRate) noexcept;
    void ReadAudio(std::int16_t* outInterleavedStereo, int frames) noexcept;

    ClientStatus GetStatus() const;

private:
    void DiscoveryLoop(std::uint16_t controlPort);
    void NetworkLoop();
    void SendInputPacket();
    void SendPingPacket(std::int64_t nowNs);
    void SendKeyframeReq();
    void HandleControlPacket(const std::uint8_t* data, std::size_t len);
    void HandleMediaPacket(const std::uint8_t* data, std::size_t len);
    void OnVideoFrameReady(std::int64_t nowMs);
    bool ApplyVideoFrame(const ReassembledVideo& frame);
    bool ApplyH264Frame(const ReassembledVideo& frame);
    bool EnsureH264Decoder();
    void HandleVideoFallback(const char* reason);
    void SendFallback(PacketType type, std::uint32_t lastId, std::uint8_t reason);
    void HoldVideoFrame(std::int64_t nowMs);
    void DrainHeldVideo();
    void ExpireHeldVideo(std::int64_t nowMs);
    void DrainH264Decoder();
    void SendNacks(std::int64_t nowMs);
    void PushDecodedAudio(const std::int16_t* interleavedStereo, std::uint32_t frames) noexcept;
    void SynthesizeDelegatedSpuAudio(std::int16_t* out, int frames) noexcept;
    void HandleSaveBegin(const SaveBeginBody& body);
    void HandleSaveChunk(const SaveChunkBody& body);
    void HandleSaveEnd(const SaveEndBody& body);
    void CloseSockets() noexcept;

    Config cfg_{};
    int controlSock_ = -1;
    int mediaSock_ = -1;
    std::uint16_t localMediaPort_ = 0;

    std::uint64_t roomId_ = 0;
    std::uint32_t session_ = 0;
    std::uint32_t clientNonce_ = 0;
    std::uint64_t resumeToken_ = 0;
    std::uint8_t slot_ = 0;
    std::uint16_t hostMediaPort_ = kMediaPort;
    std::atomic<std::uint16_t> ctrlSeq_{0}; // se toca desde el hilo de red y desde Disconnect/Stop
    std::uint32_t inputSeq_ = 0;
    std::atomic<std::uint32_t> lastVideoFrameId_{0};
    std::atomic<std::uint32_t> lastAudioSeq_{0};
    bool hasAudioSeq_ = false;
    std::uint32_t expectedAudioSeq_ = 0;
    bool loggedFirstKf_ = false;
    std::uint32_t pingNonce_ = 0;
    std::int64_t lastPingSentNs_ = 0;
    std::int64_t lastKeyframeReqMs_ = 0;
    std::atomic<bool> startSeen_{false};   // true al recibir Start del Host
    std::int64_t lastReadyTxMs_ = 0;       // ultimo reenvio de JoinConfirm/Ready
    std::atomic<std::int64_t> lastHostRxMs_{0}; // ultimo paquete valido recibido del Host

    // Deltas que llegaron antes que su base (reordenados o con fragmentos pendientes).
    static constexpr std::size_t kHoldSlots = 8;
    static constexpr std::int64_t kHoldMs = 100; // margen para recuperacion por NACK antes de pedir keyframe
    struct HeldVideo {
        bool used = false;
        std::int64_t recvMs = 0;
        ReassembledVideo frame;
    };
    std::array<HeldVideo, kHoldSlots> held_{};

    // Seguimiento de frames incompletos para pedir fragmentos con NACK.
    struct NackTrack {
        bool used = false;
        std::uint32_t frameId = 0;
        std::int64_t firstMs = 0;
        std::int64_t lastNackMs = 0;
    };
    std::array<NackTrack, 8> nackTrack_{};

    std::array<InputState, 3> inputHistory_{};
    std::atomic<std::uint32_t> buttons_{0};
    std::atomic<int> touchX_{0};
    std::atomic<int> touchY_{0};
    std::atomic<bool> touching_{false};
    std::atomic<bool> lidClosed_{false};

    // Buffers reutilizables de video (cero malloc por frame).
    VideoReassembler reassembler_;
    ReassembledVideo reassembled_;
    std::vector<std::uint8_t> frame565_;

    // Ring buffer SPSC para audio Oboe (estereo intercalado, ~341 ms @ 48 kHz = 64 KiB).
    static constexpr std::size_t kAudioRingFrames = 16384;
    static constexpr std::size_t kAudioPrefillFrames = 1920;      // 40 ms antes de iniciar salida
    static constexpr std::size_t kAudioMaxBufferedFrames = 3840;  // 80 ms maximo antes de recortar
    std::vector<std::int16_t> audioRing_;
    std::atomic<std::size_t> audioWrite_{0};
    std::atomic<std::size_t> audioRead_{0};
    std::atomic<int> outputSampleRate_{static_cast<int>(kAudioSampleRate)};
    std::atomic<bool> audioPrimed_{false};
    int audioFadeInRemaining_ = 0;
    std::int16_t lastAudioL_ = 0;
    std::int16_t lastAudioR_ = 0;
    bool resamplePrimed_ = false;
    std::int16_t resCurL_ = 0;
    std::int16_t resCurR_ = 0;
    std::int16_t resNextL_ = 0;
    std::int16_t resNextR_ = 0;
    std::uint32_t resampleFracQ16_ = 0;
    int spuSmoothL_ = 0;
    int spuSmoothR_ = 0;

    // Estado SPU delegado (solo PSG/ruido cuando Host activa delegateAudioSpu).
    std::mutex spuMutex_;
    std::array<std::uint8_t, kAudioSpuStateBytes> spuState_{};
    std::array<std::uint32_t, 8> psgPhase_{};
    std::uint16_t noiseLfsr_ = 0x7FFFu;
    std::atomic<bool> audioDelegatedSpu_{false};

    // Recepcion opcional de .sav al salir.
    bool saveReceiving_ = false;
    SaveBeginBody saveBegin_{};
    std::vector<std::uint8_t> saveWire_;
    std::vector<bool> saveChunkGot_;
    std::uint32_t saveChunksReceived_ = 0;
    std::uint32_t saveTotalChunks_ = 0;
    std::atomic<bool> saveTransferred_{false};
    std::atomic<bool> saveDoneFlag_{false};

    Frame565Callback frameCb_;
    std::mutex cbMutex_;
    VideoReadyCallback videoReadyCb_;
    std::mutex videoCbMutex_;

    // v3: decoder H.264 hardware -> ANativeWindow/SurfaceTexture (textura OES).
    std::mutex videoSurfaceMutex_;
    void* videoSurface_ = nullptr;
    std::unique_ptr<class HardwareH264Decoder> h264Decoder_;
    bool videoH264Seen_ = false;
    bool videoFallback_ = false;
    bool videoFallbackSent_ = false;
    bool audioFallback_ = false;
    bool h264HaveKeyframe_ = false;
    std::int64_t h264StallSinceMs_ = 0;
    int h264InFlight_ = 0;
    std::int64_t lastH264SubmitMs_ = 0;
    std::int64_t lastH264DrainMs_ = 0;
    std::atomic<bool> needKeyframeReq_{false};
    std::atomic<std::uint32_t> renderedFramesTick_{0};
    std::atomic<std::uint32_t> h264DecodedFrames_{0};
    std::string videoError_;
    std::string decoderName_;
    std::string hostName_;

    std::atomic<int> state_{0};
    std::atomic<bool> running_{false};
    std::atomic<bool> discovering_{false};
    std::thread netThread_;
    std::thread discoverThread_;

    mutable std::mutex roomsMutex_;
    std::vector<DiscoveredRoom> discoveredRooms_;

    mutable std::mutex statusMutex_;
    ClientStatus status_{};
    std::string lastError_;

    // Almacenamiento opaco para sockaddr_in del Host (evita exponer cabeceras POSIX en el .h).
    alignas(8) std::uint8_t hostCtrlAddr_[32]{};
    alignas(8) std::uint8_t hostMediaAddr_[32]{};
};

} // namespace penguinds
