// PenguinDS - motor de multijugador local LAN (UDP) para Nintendo DS (2..16 jugadores).
// Disenado sin dependencias externas (sin ENet) y sin asignaciones dinamicas en hot path.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace penguinds {

enum class MpMode : int {
    kAuto = 0,
    kMultiCard = 1,
    kDownloadPlay = 2,
};

enum class MpError : int {
    kNone = 0,
    kInvalidArgs = 1,
    kSocketFailed = 2,
    kBindFailed = 3,
    kAlreadyActive = 4,
    kTimeout = 5,
    kRoomFull = 6,
    kVersionMismatch = 7,
    kRejected = 8,
    kHostDisconnected = 9,
};

struct MpPlayerInfo {
    int id = 0;
    bool isHost = false;
    bool isLocal = false;
    bool wifiActive = false;
    int mode = 0;
    int rttMs = -1;
    int jitterMs = -1;
    std::string name;
    std::string ip;
    std::string mac;
    std::string gameCode; // 4 chars (ej. "AMCE") o vacio
};

struct MpRoomInfo {
    std::string hostIp;
    int port = 7064;
    std::string sessionName;
    std::string gameCode;
    int numPlayers = 0;
    int maxPlayers = 4;
    int mode = 0;
    bool playing = false;
};

struct MpStatusSnapshot {
    bool discovering = false;
    bool inSession = false;
    bool isHost = false;
    int myId = -1;
    int maxPlayers = 4;
    int port = 7064;
    int mode = 0;
    int recvTimeoutMs = 15;
    std::string localGameCode;
    std::string hostGameCode;
    std::string localMac;
    int lastError = 0;
    uint64_t txPackets = 0;
    uint64_t rxPackets = 0;
    uint64_t droppedPackets = 0;
    std::vector<MpPlayerInfo> players;
    std::vector<MpRoomInfo> rooms;
};

class LanMultiplayer {
public:
    static constexpr int kDefaultPort = 7064;
    static constexpr int kDiscoveryPort = 7063;
    static constexpr int kMaxPlayers = 16;
    static constexpr int kMaxFrameSize = 2048;
    static constexpr int kMaxReplySize = 1024;
    static constexpr uint32_t kProtocolVersion = 3;

    static LanMultiplayer& Instance() noexcept;

    // Ruta rapida sin bloqueos para single-player (1 lectura atomica relaxed).
    static bool IsSessionActiveFast() noexcept {
        return s_sessionActiveFast_.load(std::memory_order_relaxed);
    }

    bool StartDiscovery(int port, const std::string& broadcastIp);
    void StopDiscovery();

    bool HostRoom(
        const std::string& playerName,
        int maxPlayers,
        int port,
        int mode,
        int recvTimeoutMs,
        const std::string& broadcastIp
    );

    MpError JoinRoom(
        const std::string& playerName,
        const std::string& hostIp,
        int port,
        int mode,
        int recvTimeoutMs
    );

    void LeaveSession();
    void Shutdown();

    void SetBroadcastAddress(const std::string& broadcastIp);
    void SetNetworkInfo(const std::string& localIp, const std::string& broadcastIp, int64_t networkHandle);
    void SetLocalGameInfo(const std::string& gameCode, const std::string& romTitle);
    void SetMacSeed(uint32_t seed);
    void GetLocalMac(uint8_t outMac[6]) const noexcept;
    std::string GetLocalMacString() const;

    MpStatusSnapshot GetStatusSnapshot() const;
    std::string GetStatusJson() const;

    // Hooks ligeros por frame (1 lectura atomica en single-player).
    void OnFrameStart(int64_t estimatedCpuWorkNs) noexcept;
    void NotePacing(int64_t slackNs) noexcept { paceSlackNs_.store(slackNs, std::memory_order_relaxed); }
    int64_t ConsumeFrameWaitNs() noexcept;
    // --- Hooks de melonDS::Platform::MP_* ---
    void Begin();
    void End();
    int SendPacket(const uint8_t* data, int len, uint64_t timestamp);
    int RecvPacket(uint8_t* data, uint64_t* timestamp);
    int SendCmd(const uint8_t* data, int len, uint64_t timestamp);
    int SendReply(const uint8_t* data, int len, uint64_t timestamp, uint16_t aid);
    int SendAck(const uint8_t* data, int len, uint64_t timestamp);
    int RecvHostPacket(uint8_t* data, uint64_t* timestamp);
    uint16_t RecvReplies(uint8_t* data, uint64_t timestamp, uint16_t aidmask);

    // RSSI (byte bajo del campo RSSI del header RX). 0x80 = enlace ideal (valor historico de melonDS).
    // Se deriva de la calidad real del enlace (perdida de paquetes, RTT, jitter y fallos de respuesta)
    // del par que envio el ultimo frame entregado al nucleo Wi-Fi.
    uint8_t GetRxRssi() const noexcept;

private:
    LanMultiplayer();
    ~LanMultiplayer();

    LanMultiplayer(const LanMultiplayer&) = delete;
    LanMultiplayer& operator=(const LanMultiplayer&) = delete;

    struct SeqDeduper {
        bool initialized = false;
        uint32_t maxSeq = 0;
        uint32_t seenMask = 0; // bit 0 = maxSeq, bit k = maxSeq - k
        // Contadores acumulados (aceptados / huecos de secuencia) para estimar perdida de paquetes.
        uint32_t recvCount = 0;
        uint32_t lostCount = 0;

        bool Accept(uint32_t seq) noexcept {
            if (!initialized) {
                initialized = true;
                maxSeq = seq;
                seenMask = 1u;
                ++recvCount;
                return true;
            }
            const int32_t diff = static_cast<int32_t>(seq - maxSeq);
            if (diff == 0) {
                return false;
            }
            if (diff > 0) {
                if (diff > 1) {
                    lostCount += static_cast<uint32_t>(diff > 32 ? 31 : diff - 1);
                }
                if (diff >= 32) {
                    seenMask = 1u;
                } else {
                    seenMask = (seenMask << diff) | 1u;
                }
                maxSeq = seq;
                ++recvCount;
                return true;
            }
            const uint32_t behind = static_cast<uint32_t>(-diff);
            if (behind >= 32u) {
                return false;
            }
            const uint32_t bit = 1u << behind;
            if (seenMask & bit) {
                return false;
            }
            seenMask |= bit;
            // Llego fuera de orden: el hueco que se conto como perdido ya no lo es.
            if (lostCount > 0) --lostCount;
            ++recvCount;
            return true;
        }

        void Reset() noexcept {
            initialized = false;
            maxSeq = 0;
            seenMask = 0;
            recvCount = 0;
            lostCount = 0;
        }
    };

    struct PeerSlot {
        bool used = false;
        bool wifiActive = false;
        int id = 0;
        int mode = 0;
        int rttMs = -1;
        int jitterMs = -1;
        int lastRttSampleMs = -1;
        uint32_t ipNet = 0;
        uint16_t portHost = 0;
        uint64_t lastSeenMs = 0;
        uint64_t lastDataSeenMs = 0;
        uint64_t lastExplicitWifiOffMs = 0;
        uint64_t lastPingSentMs = 0;
        uint32_t lastPingSeq = 0;
        SeqDeduper pktDedup{};
        SeqDeduper cmdAckDedup{};
        SeqDeduper replyDedup{};
        uint8_t mac[6]{};
        char name[32]{};
        char gameCode[5]{};
    };

    struct DiscoveryEntry {
        uint32_t ipNet = 0;
        uint16_t portHost = 7064;
        uint64_t lastSeenMs = 0;
        uint32_t lastTick = 0;
        uint8_t numPlayers = 0;
        uint8_t maxPlayers = 4;
        uint8_t mode = 0;
        uint8_t playing = 0;
        char sessionName[64]{};
        char gameCode[5]{};
    };

    struct RegularPacketSlot {
        uint64_t timestamp = 0;
        uint64_t recvMs = 0;
        uint32_t type = 0;
        uint32_t senderId = 0;
        uint32_t cmdSeq = 0;
        uint16_t len = 0;
        uint8_t data[kMaxFrameSize]{};
    };

    struct ReplyPacketSlot {
        uint64_t timestamp = 0;
        uint64_t recvMs = 0;
        int64_t recvNs = 0; // instante de llegada (steady_clock, ns) para medir la latencia CMD->reply
        uint32_t senderId = 0;
        uint32_t replyToSeq = 0;
        uint16_t aid = 0;
        uint16_t len = 0;
        bool isEmptyDefault = false;
        uint8_t data[kMaxReplySize]{};
    };

    static constexpr size_t kRegularRingCap = 256; // potencia de 2
    static constexpr size_t kPeerReplyCap = 64;    // potencia de 2, cola FIFO por par

    static std::atomic<bool> s_sessionActiveFast_;

    void EnsureRxThreadLocked();
    void StopRxThreadIfIdle();
    void RxLoop();

    void CloseSocket(int& fd) noexcept;
    void BindSocketToNetworkLocked(int fd, int64_t networkHandle) noexcept;
    void UpdateDiscoveryMulticastLocked() noexcept;
    bool OpenDiscoverySocketLocked();
    bool OpenGameSocketLocked(int port, bool bindExactPort);
    void ConfigureLowLatencySocket(int fd, bool broadcast, bool gameQoS) noexcept;

    void SendDiscoveryBeaconLocked(uint64_t nowMs);
    void HandleDiscoveryDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint64_t nowMs);
    void HandleGameDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs, bool& outNotifyReg, bool& outNotifyReply);
    void HandleControlDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs);
    void HandleMpDataDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs, bool& outNotifyReg, bool& outNotifyReply);
    int PopRegularPacket(uint8_t* data, uint64_t* timestamp) noexcept;
    int PopRegularPacketLocked(uint8_t* data, uint64_t* timestamp, uint64_t nowMs) noexcept;
    void ClearReplyQueue() noexcept;
    void ClearPeerReplyQueue(int peerId) noexcept;
    void ResetPeerDedupLocked(int peerId) noexcept;
    void EnqueueReplyLocked(const ReplyPacketSlot& slot, bool isEmptyDefault) noexcept;
    static bool IsEmptyDefaultReply(const uint8_t* data, uint16_t len) noexcept;
    uint16_t DrainPeerRepliesLocked(uint8_t* data, uint16_t expectedMask, uint16_t aidmask, uint32_t expectedCmdSeq, uint16_t& seenPeers, uint64_t nowMs) noexcept;
    int64_t ComputeReplyWaitNs(int baseTimeoutMs, int64_t budgetNs, uint16_t waitMask) noexcept;
    int64_t ComputeFrameWaitBudgetNs(int baseTimeoutMs) noexcept;
    void UpdateReplyHealth(uint16_t expectedMask, uint16_t seenPeers) noexcept;
    void PublishRoutesLocked() noexcept;
    void UpdateLinkQualityLocked(uint64_t nowMs) noexcept;
    void LoadDebugPropsLocked() noexcept;
    static uint8_t QualityToRssi(int qualityPermille) noexcept;

    void BroadcastPlayerListLocked(uint64_t nowMs);
    void SendCtrlToPeerLocked(const uint8_t* buf, size_t len, uint32_t ipNet, uint16_t portHost);
    void SendCtrlToHostLocked(const uint8_t* buf, size_t len);
    void SendMpFrame(uint32_t type, uint16_t aid, const uint8_t* data, int len, uint64_t timestamp);
    void SendCtrlMpStateLocked();
    void CleanupStalePeersLocked(uint64_t nowMs);
    void ResetQueuesLocked() noexcept;

    static int64_t NowNs() noexcept;
    static uint64_t NowMs() noexcept;
    static std::string IpToString(uint32_t ipNet);
    static bool ParseIpv4(const std::string& ipStr, uint32_t& outIpNet) noexcept;
    static std::string MacToString(const uint8_t mac[6]);
    static std::string EscapeJson(const std::string& in);
    static void DeriveMacFromSeed(uint32_t seed, uint8_t outMac[6]) noexcept;

    mutable std::mutex stateMutex_;
    int gameFd_ = -1;
    int discoveryFd_ = -1;
    std::atomic<bool> stopThread_{false};
    std::thread rxThread_;

    bool discovering_ = false;
    bool inSession_ = false;
    bool isHost_ = false;
    bool wifiActive_ = false;
    bool hostLost_ = false;
    int myId_ = -1;
    int maxPlayers_ = 4;
    int port_ = kDefaultPort;
    int localMode_ = static_cast<int>(MpMode::kAuto);
    int recvTimeoutMs_ = 15;
    int lastError_ = static_cast<int>(MpError::kNone);
    uint32_t sessionId_ = 0;
    uint32_t hostIpNet_ = 0;
    uint16_t hostPortHost_ = kDefaultPort;
    uint32_t localIpNet_ = 0;
    uint32_t broadcastIpNet_ = 0xFFFFFFFFu; // INADDR_BROADCAST
    uint32_t multicastIpNet_ = 0;
    uint32_t joinedMulticastIfNet_ = 0;
    int64_t networkHandle_ = 0;
    uint64_t lastBeaconSentMs_ = 0;
    uint64_t lastPlayerListMs_ = 0;
    uint64_t lastHeartbeatSentMs_ = 0;
    uint64_t lastHostSeenMs_ = 0;
    uint64_t lastDataRxMs_ = 0;
    uint64_t lastStallLogMs_ = 0;
    uint32_t pingCounter_ = 0;
    uint32_t macSeed_ = 0x112233u;
    std::atomic<uint32_t> txPktSeq_{1};
    std::atomic<uint32_t> txCmdAckSeq_{1};
    std::atomic<uint32_t> txReplySeq_{1};
    std::atomic<uint32_t> currentCmdSeq_{0};
    std::atomic<uint32_t> activeRxCmdSeq_{0};
    uint8_t localMac_[6]{0x00, 0x09, 0xBF, 0x11, 0x22, 0x33};
    char localName_[32]{"PenguinDS"};
    char localGameCode_[5]{};
    char localRomTitle_[64]{};

    // Mirrors atomicos para evitar bloquear stateMutex_ en el hot path de MP_*.
    std::atomic<bool> isHostFast_{false};
    std::atomic<bool> isDsClientFast_{false};
    std::atomic<bool> hostLostFast_{false};
    std::atomic<bool> wifiActiveFast_{false};
    std::atomic<int> myIdFast_{-1};
    std::atomic<int> recvTimeoutMsFast_{15};

    // --- Ruta TX sin bloqueo: cada entrada empaqueta ipNet(32) | portHost(16) | flags(16) ---
    // flags: bit0 = par usado, bit1 = Wi-Fi DS activo. Escrita por hilos de red/JNI (bajo stateMutex_),
    // leida por el hilo de emulacion sin locks (SendMpFrame).
    std::array<std::atomic<uint64_t>, kMaxPlayers> routes_{};
    std::atomic<int> txFdFast_{-1};
    std::atomic<uint32_t> txSidFast_{0};
    std::atomic<int> txHostIdFast_{0};

    // --- Presupuesto de espera por frame (se ajusta con la holgura real de CPU del frame) ---
    std::atomic<int64_t> frameHeadroomNs_{8000000};
    std::atomic<int64_t> paceSlackNs_{0};
    std::atomic<int64_t> lastCmdSendNs_{0};
    // Latencia CMD->reply por par (suavizada, estilo RTO de TCP): srtt y desviacion media en ns.
    std::array<std::atomic<int64_t>, kMaxPlayers> peerSrttNs_{};
    std::array<std::atomic<int64_t>, kMaxPlayers> peerRttVarNs_{};
    // Salud de respuesta por par (hilo de emulacion). "Frio" = varios CMD seguidos sin respuesta.
    std::array<std::atomic<uint32_t>, kMaxPlayers> peerMissStreak_{};
    std::array<std::atomic<uint32_t>, kMaxPlayers> peerReplySeenCtr_{};
    std::array<std::atomic<uint32_t>, kMaxPlayers> peerReplyCtr_{};     // +1 por cada respuesta recibida (RX)
    std::array<std::atomic<uint16_t>, kMaxPlayers> peerMissPermille_{}; // EWMA de CMD sin respuesta a tiempo

    // --- Calidad de enlace / RSSI ---
    struct LinkAcc {
        uint32_t snapRecv = 0;
        uint32_t snapLost = 0;
        int lossPermille = 0;
        int qualityPermille = 1000;
    };
    std::array<LinkAcc, kMaxPlayers> linkAcc_{};                  // bajo stateMutex_
    std::array<std::atomic<uint8_t>, kMaxPlayers> peerRssi_{};
    std::atomic<uint8_t> lastRxRssi_{0x80};
    std::atomic<int> rssiMode_{1};      // 1 = dinamico, 0 = valor fijo (rssiFixed_)
    std::atomic<int> rssiFixed_{0x80};
    uint64_t lastLinkUpdateMs_ = 0;
    std::atomic<uint64_t> statColdProbe_{0};
    std::atomic<uint64_t> statBudgetClip_{0};
    std::atomic<int64_t> statLastBudgetNs_{0};

    // Control de presupuesto de espera por frame y backoff adaptativo suave.
    std::atomic<int64_t> frameMpWaitNs_{0};
    int64_t frameWaitBudgetUsedNs_ = 0;
    int64_t frameWaitBudgetNs_ = 9000000LL;
    uint32_t consecutiveReplyTimeouts_ = 0;
    uint32_t consecutivePartialTimeouts_ = 0;
    std::atomic<bool> anyReplySeenSinceTimeout_{false};

    // Contadores ligeros de diagnostico (solo se imprimen cada 5 s con Wi-Fi DS activo).
    std::atomic<uint64_t> statReplyQueueHit_{0};
    std::atomic<uint64_t> statReplyWaitHit_{0};
    std::atomic<uint64_t> statReplyPartial_{0};
    std::atomic<uint64_t> statReplyTimeout_{0};
    std::atomic<uint64_t> statReplyRealRx_{0};
    std::atomic<uint64_t> statReplyEmptyRx_{0};
    std::atomic<uint64_t> statReplyBlankRx_{0};
    std::atomic<uint64_t> statReplyBlankMismatch_{0};
    std::atomic<uint64_t> statReplyExactHit_{0};
    std::atomic<uint64_t> statLateReplyDropped_{0};
    std::atomic<uint64_t> statDupDropped_{0};
    std::atomic<uint64_t> statEmptySkipped_{0};
    std::atomic<uint32_t> statRxGapMaxMs_{0};
    std::atomic<uint64_t> statReplyWaitTotalUs_{0};
    std::atomic<uint32_t> statReplyWaitMaxUs_{0};
    std::atomic<uint64_t> statTxPkt_{0};
    std::atomic<uint64_t> statTxCmd_{0};
    std::atomic<uint64_t> statTxAck_{0};
    std::atomic<uint64_t> statTxReply_{0};
    std::atomic<uint64_t> statSendFail_{0};
    std::atomic<int> statLastSendErrno_{0};

    // Estado handshake de cliente
    bool joinDone_ = false;
    MpError joinResult_ = MpError::kTimeout;
    std::condition_variable joinCv_;

    std::array<PeerSlot, kMaxPlayers> peers_{};
    std::vector<DiscoveryEntry> discoveryEntries_;
    std::atomic<uint16_t> connectedMask_{0};

    // Colas de paquetes MP separadas (cero malloc/free por paquete)
    std::mutex regMutex_;
    std::condition_variable regCv_;
    std::array<RegularPacketSlot, kRegularRingCap> regRing_{};
    size_t regHead_ = 0;
    size_t regTail_ = 0;
    size_t regCount_ = 0;
    uint32_t regPendingCmdCount_ = 0;
    std::atomic<size_t> regCountFast_{0};

    struct PeerReplyQueue {
        size_t head = 0;
        size_t tail = 0;
        size_t count = 0;
        std::array<ReplyPacketSlot, kPeerReplyCap> slots{};
    };

    std::mutex replyMutex_;
    std::condition_variable replyCv_;
    std::array<PeerReplyQueue, kMaxPlayers> peerReplies_{};
    std::atomic<uint16_t> replyReadyMask_{0};

    std::atomic<uint64_t> txPackets_{0};
    std::atomic<uint64_t> rxPackets_{0};
    std::atomic<uint64_t> droppedPackets_{0};

    // Copia rapida de destinos de pares para enviar MP frames sin bloquear stateMutex_ mucho tiempo
    int lastHostId_ = -1;
};

} // namespace penguinds
