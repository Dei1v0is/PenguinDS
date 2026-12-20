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
    static constexpr uint32_t kProtocolVersion = 1;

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
    void SetLocalGameInfo(const std::string& gameCode, const std::string& romTitle);
    void SetMacSeed(uint32_t seed);
    void GetLocalMac(uint8_t outMac[6]) const noexcept;
    std::string GetLocalMacString() const;

    MpStatusSnapshot GetStatusSnapshot() const;
    std::string GetStatusJson() const;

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

private:
    LanMultiplayer();
    ~LanMultiplayer();

    LanMultiplayer(const LanMultiplayer&) = delete;
    LanMultiplayer& operator=(const LanMultiplayer&) = delete;

    struct PeerSlot {
        bool used = false;
        bool wifiActive = false;
        int id = 0;
        int mode = 0;
        int rttMs = -1;
        uint32_t ipNet = 0;
        uint16_t portHost = 0;
        uint64_t lastSeenMs = 0;
        uint64_t lastPingSentMs = 0;
        uint32_t lastPingSeq = 0;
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
        uint16_t len = 0;
        uint8_t data[kMaxFrameSize]{};
    };

    struct ReplyPacketSlot {
        uint64_t timestamp = 0;
        uint64_t recvMs = 0;
        uint32_t senderId = 0;
        uint16_t aid = 0;
        uint16_t len = 0;
        uint8_t data[kMaxReplySize]{};
    };

    static constexpr size_t kRegularRingCap = 64; // potencia de 2
    static constexpr size_t kReplyRingCap = 32;   // potencia de 2

    static std::atomic<bool> s_sessionActiveFast_;

    void EnsureRxThreadLocked();
    void StopRxThreadIfIdle();
    void RxLoop();

    void CloseSocket(int& fd) noexcept;
    bool OpenDiscoverySocketLocked();
    bool OpenGameSocketLocked(int port, bool bindExactPort);
    void ConfigureLowLatencySocket(int fd, bool broadcast) noexcept;

    void SendDiscoveryBeaconLocked(uint64_t nowMs);
    void HandleDiscoveryDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint64_t nowMs);
    void HandleGameDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs);
    void HandleControlDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs);
    void HandleMpDataDatagramLocked(const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs);

    void BroadcastPlayerListLocked(uint64_t nowMs);
    void SendCtrlToPeerLocked(const uint8_t* buf, size_t len, uint32_t ipNet, uint16_t portHost);
    void SendCtrlToHostLocked(const uint8_t* buf, size_t len);
    void SendMpFrame(uint32_t type, uint16_t aid, const uint8_t* data, int len, uint64_t timestamp);
    void CleanupStalePeersLocked(uint64_t nowMs);
    void ResetQueuesLocked() noexcept;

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
    uint32_t broadcastIpNet_ = 0xFFFFFFFFu; // INADDR_BROADCAST
    uint64_t lastBeaconSentMs_ = 0;
    uint64_t lastPlayerListMs_ = 0;
    uint64_t lastHeartbeatSentMs_ = 0;
    uint64_t lastHostSeenMs_ = 0;
    uint32_t pingCounter_ = 0;
    uint32_t macSeed_ = 0x112233u;
    uint8_t localMac_[6]{0x00, 0x09, 0xBF, 0x11, 0x22, 0x33};
    char localName_[32]{"PenguinDS"};
    char localGameCode_[5]{};
    char localRomTitle_[64]{};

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

    std::mutex replyMutex_;
    std::condition_variable replyCv_;
    std::array<ReplyPacketSlot, kReplyRingCap> replyRing_{};
    size_t replyHead_ = 0;
    size_t replyTail_ = 0;
    size_t replyCount_ = 0;

    std::atomic<uint64_t> txPackets_{0};
    std::atomic<uint64_t> rxPackets_{0};
    std::atomic<uint64_t> droppedPackets_{0};

    // Copia rapida de destinos de pares para enviar MP frames sin bloquear stateMutex_ mucho tiempo
    int lastHostId_ = -1;
};

} // namespace penguinds
