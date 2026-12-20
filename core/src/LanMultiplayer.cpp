// PenguinDS - motor de multijugador local LAN (UDP) para Nintendo DS (2..16 jugadores).
#include "penguinds/LanMultiplayer.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/ip.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#include <pthread.h>
#endif
#endif

namespace penguinds {
namespace {

constexpr uint32_t kDiscoveryMagic = 0x444E414Cu; // "LAND"
constexpr uint32_t kMpMagic = 0x504D4450u;        // "PDMP"
constexpr uint32_t kCtrlMagic = 0x4C544350u;      // "PCTL"
constexpr const char* kMulticastGroupIp = "239.42.70.63";

constexpr uint64_t kBeaconIntervalMs = 1000;
constexpr uint64_t kHeartbeatIntervalMs = 1000;
constexpr uint64_t kDiscoveryExpireMs = 5000;
constexpr uint64_t kPeerTimeoutMs = 5500;
constexpr uint64_t kRegularStaleMs = 250;
constexpr uint64_t kReplyStaleMs = 120;

constexpr uint8_t kCtrlJoinReq = 1;
constexpr uint8_t kCtrlJoinAccept = 2;
constexpr uint8_t kCtrlJoinReject = 3;
constexpr uint8_t kCtrlPlayerList = 4;
constexpr uint8_t kCtrlPing = 5;
constexpr uint8_t kCtrlPong = 6;
constexpr uint8_t kCtrlLeave = 7;
constexpr uint8_t kCtrlMpState = 8;

#pragma pack(push, 1)
struct DiscoveryBeaconWire {
    uint32_t magic;
    uint32_t version;
    uint32_t sessionId;
    uint32_t tick;
    uint16_t gamePort;
    uint8_t numPlayers;
    uint8_t maxPlayers;
    uint8_t mode;
    uint8_t playing;
    char gameCode[4];
    char sessionName[64];
};

struct MpDataHeaderWire {
    uint32_t magic;
    uint32_t sessionId;
    uint8_t senderId;
    uint8_t type;   // 0=regular, 1=CMD, 2=reply, 3=ack
    uint16_t aid;   // usado cuando type == 2 (1..15)
    uint16_t len;   // bytes de carga util DS
    uint16_t reserved;
    uint64_t timestamp;
};

struct CtrlHeaderWire {
    uint32_t magic;
    uint32_t version;
    uint32_t sessionId;
    uint8_t cmd;
    uint8_t senderId;
    uint16_t payloadLen;
};

struct CtrlJoinReqWire {
    CtrlHeaderWire hdr;
    uint8_t mode;
    uint8_t reserved;
    uint8_t mac[6];
    char name[32];
    char gameCode[4];
};

struct CtrlJoinAcceptWire {
    CtrlHeaderWire hdr;
    uint8_t assignedId;
    uint8_t maxPlayers;
    uint8_t hostMode;
    uint8_t reserved;
    char hostName[32];
    char hostGameCode[4];
};

struct CtrlJoinRejectWire {
    CtrlHeaderWire hdr;
    uint8_t reason; // MpError
    uint8_t reserved[3];
};

struct CtrlPeerWire {
    uint8_t id;
    uint8_t flags; // bit0=host, bit1=wifiActive
    uint8_t mode;
    uint8_t reserved;
    uint32_t ipNet;
    uint16_t portHost;
    int16_t rttMs;
    uint8_t mac[6];
    char name[32];
    char gameCode[4];
};

struct CtrlPlayerListWire {
    CtrlHeaderWire hdr;
    uint8_t count;
    uint8_t maxPlayers;
    uint16_t connectedMask;
    CtrlPeerWire peers[LanMultiplayer::kMaxPlayers];
};

struct CtrlPingWire {
    CtrlHeaderWire hdr;
    uint32_t seq;
    uint32_t sentTickLow;
};

struct CtrlMpStateWire {
    CtrlHeaderWire hdr;
    uint8_t wifiActive;
    uint8_t mode;
    uint8_t mac[6];
    char gameCode[4];
};
#pragma pack(pop)

void CopySafeString(char* dst, size_t dstSize, const std::string& src) noexcept {
    if (dstSize == 0) return;
    const size_t n = std::min(src.size(), dstSize - 1);
    if (n > 0) std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void CopyGameCode(char dst[4], const char* src) noexcept {
    std::memset(dst, 0, 4);
    if (!src) return;
    for (int i = 0; i < 4 && src[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (c >= 0x20 && c < 0x7F) {
            dst[i] = static_cast<char>(c);
        } else {
            dst[i] = ' ';
        }
    }
}

std::string GameCodeToString(const char code[4]) {
    size_t len = 0;
    while (len < 4 && code[len] != '\0' && code[len] != ' ') ++len;
    return std::string(code, len);
}

uint32_t GenerateRandomNonZero() {
    std::random_device rd;
    uint32_t v = rd();
    if (v == 0) v = 0x5A17C3E9u;
    return v;
}

#if !defined(_WIN32)
void LogMp(const char* fmt, ...) {
#ifdef __ANDROID__
    va_list args;
    va_start(args, fmt);
    __android_log_vprint(ANDROID_LOG_INFO, "PenguinDS-mp", fmt, args);
    va_end(args);
#else
    (void)fmt;
#endif
}
#endif

} // namespace

std::atomic<bool> LanMultiplayer::s_sessionActiveFast_{false};

LanMultiplayer& LanMultiplayer::Instance() noexcept {
    static LanMultiplayer instance;
    return instance;
}

LanMultiplayer::LanMultiplayer() {
    macSeed_ = GenerateRandomNonZero() & 0xFFFFFFu;
    DeriveMacFromSeed(macSeed_, localMac_);
}

LanMultiplayer::~LanMultiplayer() {
    Shutdown();
}

uint64_t LanMultiplayer::NowMs() noexcept {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void LanMultiplayer::DeriveMacFromSeed(uint32_t seed, uint8_t outMac[6]) noexcept {
    uint32_t s = seed & 0xFFFFFFu;
    if (s == 0 || s == 0xFFFFFFu || s == 0x112233u) {
        s = (s ^ 0x4A7D21u) & 0xFFFFFFu;
    }
    // Prefijo oficial Nintendo DS (00:09:BF) con sufijo unico por dispositivo.
    outMac[0] = 0x00;
    outMac[1] = 0x09;
    outMac[2] = 0xBF;
    outMac[3] = static_cast<uint8_t>((s >> 16) & 0xFFu);
    outMac[4] = static_cast<uint8_t>((s >> 8) & 0xFFu);
    outMac[5] = static_cast<uint8_t>(s & 0xFFu);
}

std::string LanMultiplayer::IpToString(uint32_t ipNet) {
#if !defined(_WIN32)
    char buf[INET_ADDRSTRLEN]{};
    struct in_addr addr{};
    addr.s_addr = ipNet;
    if (::inet_ntop(AF_INET, &addr, buf, sizeof(buf))) {
        return std::string(buf);
    }
#else
    (void)ipNet;
#endif
    return "";
}

bool LanMultiplayer::ParseIpv4(const std::string& ipStr, uint32_t& outIpNet) noexcept {
#if !defined(_WIN32)
    struct in_addr addr{};
    if (::inet_pton(AF_INET, ipStr.c_str(), &addr) == 1) {
        outIpNet = addr.s_addr;
        return true;
    }
#else
    (void)ipStr;
    (void)outIpNet;
#endif
    return false;
}

std::string LanMultiplayer::MacToString(const uint8_t mac[6]) {
    char buf[18];
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return std::string(buf);
}

std::string LanMultiplayer::EscapeJson(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char esc[7];
                    std::snprintf(esc, sizeof(esc), "\\u%04x", c);
                    out += esc;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

void LanMultiplayer::CloseSocket(int& fd) noexcept {
#if !defined(_WIN32)
    if (fd >= 0) {
        ::shutdown(fd, SHUT_RDWR);
        ::close(fd);
        fd = -1;
    }
#else
    fd = -1;
#endif
}

void LanMultiplayer::ConfigureLowLatencySocket(int fd, bool broadcast) noexcept {
#if !defined(_WIN32)
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (broadcast) {
        ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    }
    const int bufSize = 256 * 1024;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufSize, sizeof(bufSize));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bufSize, sizeof(bufSize));
    const int tos = IPTOS_LOWDELAY;
    ::setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
#else
    (void)fd;
    (void)broadcast;
#endif
}

bool LanMultiplayer::OpenDiscoverySocketLocked() {
#if !defined(_WIN32)
    if (discoveryFd_ >= 0) return true;
    int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return false;
    ConfigureLowLatencySocket(fd, true);

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(kDiscoveryPort));
    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return false;
    }

    // Unirse al grupo multicast para dispositivos/routers que filtran broadcast global.
    struct ip_mreq mreq{};
    if (::inet_pton(AF_INET, kMulticastGroupIp, &mreq.imr_multiaddr) == 1) {
        mreq.imr_interface.s_addr = htonl(INADDR_ANY);
        ::setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
    }
    const unsigned char loop = 0;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    const unsigned char ttl = 2;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));

    discoveryFd_ = fd;
    return true;
#else
    return false;
#endif
}

bool LanMultiplayer::OpenGameSocketLocked(int port, bool bindExactPort) {
#if !defined(_WIN32)
    CloseSocket(gameFd_);
    int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        lastError_ = static_cast<int>(MpError::kSocketFailed);
        return false;
    }
    ConfigureLowLatencySocket(fd, false);

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(bindExactPort ? port : 0));
    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        lastError_ = static_cast<int>(MpError::kBindFailed);
        return false;
    }
    gameFd_ = fd;
    return true;
#else
    (void)port;
    (void)bindExactPort;
    return false;
#endif
}

void LanMultiplayer::EnsureRxThreadLocked() {
    if (rxThread_.joinable()) return;
    stopThread_.store(false, std::memory_order_release);
    rxThread_ = std::thread([this] { RxLoop(); });
}

void LanMultiplayer::StopRxThreadIfIdle() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (discovering_ || inSession_) return;
        stopThread_.store(true, std::memory_order_release);
        if (rxThread_.joinable()) {
            toJoin = std::move(rxThread_);
        }
    }
    if (toJoin.joinable()) {
        toJoin.join();
    }
}

void LanMultiplayer::ResetQueuesLocked() noexcept {
    {
        std::lock_guard<std::mutex> lk(regMutex_);
        regHead_ = regTail_ = regCount_ = 0;
    }
    {
        std::lock_guard<std::mutex> lk(replyMutex_);
        replyHead_ = replyTail_ = replyCount_ = 0;
    }
    regCv_.notify_all();
    replyCv_.notify_all();
}

void LanMultiplayer::SetMacSeed(uint32_t seed) {
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (seed != 0) {
        macSeed_ = seed & 0xFFFFFFu;
        DeriveMacFromSeed(macSeed_, localMac_);
    }
}

void LanMultiplayer::GetLocalMac(uint8_t outMac[6]) const noexcept {
    std::lock_guard<std::mutex> lk(stateMutex_);
    std::memcpy(outMac, localMac_, 6);
}

std::string LanMultiplayer::GetLocalMacString() const {
    uint8_t mac[6];
    GetLocalMac(mac);
    return MacToString(mac);
}

void LanMultiplayer::SetBroadcastAddress(const std::string& broadcastIp) {
    std::lock_guard<std::mutex> lk(stateMutex_);
    uint32_t parsed = 0;
    if (!broadcastIp.empty() && ParseIpv4(broadcastIp, parsed)) {
        broadcastIpNet_ = parsed;
    } else {
        broadcastIpNet_ = htonl(INADDR_BROADCAST);
    }
}

void LanMultiplayer::SetLocalGameInfo(const std::string& gameCode, const std::string& romTitle) {
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        CopyGameCode(localGameCode_, gameCode.c_str());
        CopySafeString(localRomTitle_, sizeof(localRomTitle_), romTitle);
        if (inSession_ && myId_ >= 0 && myId_ < kMaxPlayers) {
            CopyGameCode(peers_[myId_].gameCode, localGameCode_);
            if (isHost_) {
                BroadcastPlayerListLocked(NowMs());
            } else {
                CtrlMpStateWire msg{};
                msg.hdr.magic = kCtrlMagic;
                msg.hdr.version = kProtocolVersion;
                msg.hdr.sessionId = sessionId_;
                msg.hdr.cmd = kCtrlMpState;
                msg.hdr.senderId = static_cast<uint8_t>(myId_);
                msg.hdr.payloadLen = sizeof(msg) - sizeof(CtrlHeaderWire);
                msg.wifiActive = wifiActive_ ? 1 : 0;
                msg.mode = static_cast<uint8_t>(localMode_);
                std::memcpy(msg.mac, localMac_, 6);
                std::memcpy(msg.gameCode, localGameCode_, 4);
                SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&msg), sizeof(msg),
                                     hostIpNet_, hostPortHost_);
            }
        }
    }
}

bool LanMultiplayer::StartDiscovery(int port, const std::string& broadcastIp) {
#if !defined(_WIN32)
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (port >= 1024 && port <= 65535 && !inSession_) {
        port_ = port;
    }
    uint32_t parsed = 0;
    if (!broadcastIp.empty() && ParseIpv4(broadcastIp, parsed)) {
        broadcastIpNet_ = parsed;
    }
    if (!OpenDiscoverySocketLocked()) {
        lastError_ = static_cast<int>(MpError::kBindFailed);
        return false;
    }
    discovering_ = true;
    lastBeaconSentMs_ = 0;
    EnsureRxThreadLocked();
    return true;
#else
    (void)port;
    (void)broadcastIp;
    return false;
#endif
}

void LanMultiplayer::StopDiscovery() {
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        discovering_ = false;
        if (!inSession_) {
            CloseSocket(discoveryFd_);
            discoveryEntries_.clear();
        }
    }
    StopRxThreadIfIdle();
}

bool LanMultiplayer::HostRoom(
    const std::string& playerName,
    int maxPlayers,
    int port,
    int mode,
    int recvTimeoutMs,
    const std::string& broadcastIp
) {
#if !defined(_WIN32)
    LeaveSession();
    std::lock_guard<std::mutex> lk(stateMutex_);
    const int clampedMax = std::clamp(maxPlayers, 2, kMaxPlayers);
    const int clampedPort = (port >= 1024 && port <= 65535) ? port : kDefaultPort;
    const int clampedMode = std::clamp(mode, 0, 2);
    const int clampedTimeout = std::clamp(recvTimeoutMs, 5, 50);

    uint32_t parsed = 0;
    if (!broadcastIp.empty() && ParseIpv4(broadcastIp, parsed)) {
        broadcastIpNet_ = parsed;
    } else {
        broadcastIpNet_ = htonl(INADDR_BROADCAST);
    }

    if (!OpenGameSocketLocked(clampedPort, true)) {
        return false;
    }
    if (!OpenDiscoverySocketLocked()) {
        // Seguir permitiendo sala por IP directa aunque discovery falle por puerto ocupado.
        LogMp("HostRoom: discovery socket unavailable, continuing with direct IP");
    }

    CopySafeString(localName_, sizeof(localName_), playerName.empty() ? "Host" : playerName);
    maxPlayers_ = clampedMax;
    port_ = clampedPort;
    localMode_ = clampedMode;
    recvTimeoutMs_ = clampedTimeout;
    sessionId_ = GenerateRandomNonZero();
    myId_ = 0;
    isHost_ = true;
    inSession_ = true;
    wifiActive_ = false;
    hostLost_ = false;
    lastHostId_ = -1;
    lastError_ = static_cast<int>(MpError::kNone);
    txPackets_.store(0, std::memory_order_relaxed);
    rxPackets_.store(0, std::memory_order_relaxed);
    droppedPackets_.store(0, std::memory_order_relaxed);

    peers_.fill(PeerSlot{});
    PeerSlot& self = peers_[0];
    self.used = true;
    self.id = 0;
    self.mode = localMode_;
    self.rttMs = 0;
    self.wifiActive = false;
    self.portHost = static_cast<uint16_t>(clampedPort);
    self.lastSeenMs = NowMs();
    std::memcpy(self.mac, localMac_, 6);
    CopySafeString(self.name, sizeof(self.name), localName_);
    CopyGameCode(self.gameCode, localGameCode_);
    connectedMask_.store(0, std::memory_order_release);

    ResetQueuesLocked();
    lastBeaconSentMs_ = 0;
    lastPlayerListMs_ = NowMs();
    lastHeartbeatSentMs_ = NowMs();
    SendDiscoveryBeaconLocked(NowMs());

    s_sessionActiveFast_.store(true, std::memory_order_release);
    EnsureRxThreadLocked();
    return true;
#else
    (void)playerName; (void)maxPlayers; (void)port;
    (void)mode; (void)recvTimeoutMs; (void)broadcastIp;
    return false;
#endif
}

MpError LanMultiplayer::JoinRoom(
    const std::string& playerName,
    const std::string& hostIp,
    int port,
    int mode,
    int recvTimeoutMs
) {
#if !defined(_WIN32)
    uint32_t targetIp = 0;
    if (!ParseIpv4(hostIp, targetIp)) {
        std::lock_guard<std::mutex> lk(stateMutex_);
        lastError_ = static_cast<int>(MpError::kInvalidArgs);
        return MpError::kInvalidArgs;
    }

    LeaveSession();

    const int clampedPort = (port >= 1024 && port <= 65535) ? port : kDefaultPort;
    const int clampedMode = std::clamp(mode, 0, 2);
    const int clampedTimeout = std::clamp(recvTimeoutMs, 5, 50);

    CtrlJoinReqWire req{};
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (!OpenGameSocketLocked(clampedPort, false)) {
            return static_cast<MpError>(lastError_);
        }
        CopySafeString(localName_, sizeof(localName_), playerName.empty() ? "Player" : playerName);
        port_ = clampedPort;
        localMode_ = clampedMode;
        recvTimeoutMs_ = clampedTimeout;
        hostIpNet_ = targetIp;
        hostPortHost_ = static_cast<uint16_t>(clampedPort);
        sessionId_ = 0;
        myId_ = -1;
        isHost_ = false;
        inSession_ = true; // temporalmente activo para que RxLoop lea gameFd_
        wifiActive_ = false;
        hostLost_ = false;
        lastHostId_ = 0;
        lastHostSeenMs_ = NowMs();
        lastError_ = static_cast<int>(MpError::kNone);
        joinDone_ = false;
        joinResult_ = MpError::kTimeout;
        peers_.fill(PeerSlot{});
        ResetQueuesLocked();
        txPackets_.store(0, std::memory_order_relaxed);
        rxPackets_.store(0, std::memory_order_relaxed);
        droppedPackets_.store(0, std::memory_order_relaxed);

        req.hdr.magic = kCtrlMagic;
        req.hdr.version = kProtocolVersion;
        req.hdr.sessionId = 0;
        req.hdr.cmd = kCtrlJoinReq;
        req.hdr.senderId = 0xFF;
        req.hdr.payloadLen = sizeof(req) - sizeof(CtrlHeaderWire);
        req.mode = static_cast<uint8_t>(clampedMode);
        std::memcpy(req.mac, localMac_, 6);
        CopySafeString(req.name, sizeof(req.name), localName_);
        CopyGameCode(req.gameCode, localGameCode_);

        EnsureRxThreadLocked();
    }

    // Reintentar JoinReq cada 400 ms hasta 3.2 s para tolerar perdida inicial en Wi-Fi.
    MpError result = MpError::kTimeout;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(3200);
    for (int attempt = 0; attempt < 8; ++attempt) {
        {
            std::lock_guard<std::mutex> lk(stateMutex_);
            SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&req), sizeof(req),
                                 targetIp, static_cast<uint16_t>(clampedPort));
        }
        std::unique_lock<std::mutex> lk(stateMutex_);
        const auto waitUntil = std::min(
            deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(400));
        if (joinCv_.wait_until(lk, waitUntil, [this] { return joinDone_; })) {
            result = joinResult_;
            break;
        }
    }

    if (result != MpError::kNone) {
        LeaveSession();
        std::lock_guard<std::mutex> lk(stateMutex_);
        lastError_ = static_cast<int>(result);
        return result;
    }

    s_sessionActiveFast_.store(true, std::memory_order_release);
    return MpError::kNone;
#else
    (void)playerName; (void)hostIp; (void)port; (void)mode; (void)recvTimeoutMs;
    return MpError::kSocketFailed;
#endif
}

void LanMultiplayer::LeaveSession() {
#if !defined(_WIN32)
    s_sessionActiveFast_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (inSession_ && gameFd_ >= 0 && sessionId_ != 0 && myId_ >= 0) {
            CtrlHeaderWire leave{};
            leave.magic = kCtrlMagic;
            leave.version = kProtocolVersion;
            leave.sessionId = sessionId_;
            leave.cmd = kCtrlLeave;
            leave.senderId = static_cast<uint8_t>(myId_);
            leave.payloadLen = 0;
            if (isHost_) {
                for (int i = 1; i < kMaxPlayers; ++i) {
                    if (peers_[i].used) {
                        SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&leave), sizeof(leave),
                                             peers_[i].ipNet, peers_[i].portHost);
                    }
                }
            } else {
                SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&leave), sizeof(leave),
                                     hostIpNet_, hostPortHost_);
            }
        }
        inSession_ = false;
        isHost_ = false;
        wifiActive_ = false;
        hostLost_ = false;
        myId_ = -1;
        sessionId_ = 0;
        connectedMask_.store(0, std::memory_order_release);
        peers_.fill(PeerSlot{});
        CloseSocket(gameFd_);
        if (!discovering_) {
            CloseSocket(discoveryFd_);
            discoveryEntries_.clear();
        }
        ResetQueuesLocked();
        joinDone_ = true;
        joinCv_.notify_all();
    }
    StopRxThreadIfIdle();
#endif
}

void LanMultiplayer::Shutdown() {
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        discovering_ = false;
    }
    LeaveSession();
}

void LanMultiplayer::SendDiscoveryBeaconLocked(uint64_t nowMs) {
#if !defined(_WIN32)
    if (discoveryFd_ < 0 || !isHost_ || !inSession_) return;
    int count = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (peers_[i].used) ++count;
    }

    DiscoveryBeaconWire beacon{};
    beacon.magic = kDiscoveryMagic;
    beacon.version = kProtocolVersion;
    beacon.sessionId = sessionId_;
    beacon.tick = static_cast<uint32_t>(nowMs & 0xFFFFFFFFu);
    beacon.gamePort = static_cast<uint16_t>(port_);
    beacon.numPlayers = static_cast<uint8_t>(count);
    beacon.maxPlayers = static_cast<uint8_t>(maxPlayers_);
    beacon.mode = static_cast<uint8_t>(localMode_);
    beacon.playing = wifiActive_ ? 1 : 0;
    CopyGameCode(beacon.gameCode, localGameCode_);
    CopySafeString(beacon.sessionName, sizeof(beacon.sessionName),
                   localRomTitle_[0] ? (std::string(localName_) + " · " + localRomTitle_)
                                     : std::string(localName_));

    auto sendTo = [&](uint32_t ipNet) {
        struct sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = ipNet;
        dst.sin_port = htons(static_cast<uint16_t>(kDiscoveryPort));
        ::sendto(discoveryFd_, &beacon, sizeof(beacon), 0,
                 reinterpret_cast<const struct sockaddr*>(&dst), sizeof(dst));
    };

    // Enviar a broadcast de subred, broadcast global y multicast para maxima compatibilidad Android.
    sendTo(broadcastIpNet_);
    const uint32_t globalBcast = htonl(INADDR_BROADCAST);
    if (broadcastIpNet_ != globalBcast) {
        sendTo(globalBcast);
    }
    uint32_t mcastIp = 0;
    if (ParseIpv4(kMulticastGroupIp, mcastIp)) {
        sendTo(mcastIp);
    }
#else
    (void)nowMs;
#endif
}

void LanMultiplayer::SendCtrlToPeerLocked(
    const uint8_t* buf, size_t len, uint32_t ipNet, uint16_t portHost
) {
#if !defined(_WIN32)
    if (gameFd_ < 0 || !buf || len == 0) return;
    struct sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = ipNet;
    dst.sin_port = htons(portHost);
    ::sendto(gameFd_, buf, len, 0, reinterpret_cast<const struct sockaddr*>(&dst), sizeof(dst));
#else
    (void)buf; (void)len; (void)ipNet; (void)portHost;
#endif
}

void LanMultiplayer::SendCtrlToHostLocked(const uint8_t* buf, size_t len) {
    SendCtrlToPeerLocked(buf, len, hostIpNet_, hostPortHost_);
}

void LanMultiplayer::BroadcastPlayerListLocked(uint64_t nowMs) {
    if (!isHost_ || !inSession_) return;
    CtrlPlayerListWire msg{};
    msg.hdr.magic = kCtrlMagic;
    msg.hdr.version = kProtocolVersion;
    msg.hdr.sessionId = sessionId_;
    msg.hdr.cmd = kCtrlPlayerList;
    msg.hdr.senderId = 0;
    msg.hdr.payloadLen = sizeof(msg) - sizeof(CtrlHeaderWire);
    msg.maxPlayers = static_cast<uint8_t>(maxPlayers_);

    uint8_t count = 0;
    uint16_t mask = 0;
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!peers_[i].used) continue;
        CtrlPeerWire& dst = msg.peers[count++];
        dst.id = static_cast<uint8_t>(i);
        dst.flags = static_cast<uint8_t>((i == 0 ? 1 : 0) | (peers_[i].wifiActive ? 2 : 0));
        dst.mode = static_cast<uint8_t>(peers_[i].mode);
        dst.ipNet = peers_[i].ipNet;
        dst.portHost = peers_[i].portHost;
        dst.rttMs = static_cast<int16_t>(std::clamp(peers_[i].rttMs, -1, 32000));
        std::memcpy(dst.mac, peers_[i].mac, 6);
        std::memcpy(dst.name, peers_[i].name, sizeof(dst.name));
        std::memcpy(dst.gameCode, peers_[i].gameCode, 4);
        if (peers_[i].wifiActive) mask |= static_cast<uint16_t>(1u << i);
    }
    msg.count = count;
    msg.connectedMask = mask;
    connectedMask_.store(mask, std::memory_order_release);
    lastPlayerListMs_ = nowMs;

    for (int i = 1; i < kMaxPlayers; ++i) {
        if (peers_[i].used) {
            SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&msg), sizeof(msg),
                                 peers_[i].ipNet, peers_[i].portHost);
        }
    }
}

void LanMultiplayer::CleanupStalePeersLocked(uint64_t nowMs) {
    if (isHost_) {
        bool changed = false;
        for (int i = 1; i < kMaxPlayers; ++i) {
            if (peers_[i].used && (nowMs - peers_[i].lastSeenMs) > kPeerTimeoutMs) {
                peers_[i] = PeerSlot{};
                changed = true;
            }
        }
        if (changed) {
            BroadcastPlayerListLocked(nowMs);
        }
    } else if (inSession_ && myId_ >= 0 && (nowMs - lastHostSeenMs_) > kPeerTimeoutMs) {
        hostLost_ = true;
        lastError_ = static_cast<int>(MpError::kHostDisconnected);
        connectedMask_.store(0, std::memory_order_release);
        regCv_.notify_all();
    }

    // Limpiar salas de discovery expiradas (>5 s).
    discoveryEntries_.erase(
        std::remove_if(discoveryEntries_.begin(), discoveryEntries_.end(),
                       [nowMs](const DiscoveryEntry& e) {
                           return (nowMs - e.lastSeenMs) > kDiscoveryExpireMs;
                       }),
        discoveryEntries_.end());
}

void LanMultiplayer::HandleDiscoveryDatagramLocked(
    const uint8_t* buf, int len, uint32_t srcIpNet, uint64_t nowMs
) {
    if (len < static_cast<int>(sizeof(DiscoveryBeaconWire))) return;
    DiscoveryBeaconWire beacon{};
    std::memcpy(&beacon, buf, sizeof(beacon));
    if (beacon.magic != kDiscoveryMagic || beacon.version != kProtocolVersion) return;
    if (beacon.maxPlayers < 2 || beacon.maxPlayers > kMaxPlayers) return;
    if (beacon.numPlayers > beacon.maxPlayers) return;
    if (beacon.gamePort < 1024) return;
    if (isHost_ && inSession_ && beacon.sessionId == sessionId_) {
        // Ignorar eco local de nuestra propia sala.
        return;
    }

    beacon.sessionName[63] = '\0';
    for (auto& entry : discoveryEntries_) {
        if (entry.ipNet == srcIpNet && entry.portHost == beacon.gamePort) {
            entry.lastSeenMs = nowMs;
            entry.lastTick = beacon.tick;
            entry.numPlayers = beacon.numPlayers;
            entry.maxPlayers = beacon.maxPlayers;
            entry.mode = beacon.mode;
            entry.playing = beacon.playing;
            CopyGameCode(entry.gameCode, beacon.gameCode);
            std::memcpy(entry.sessionName, beacon.sessionName, sizeof(entry.sessionName));
            return;
        }
    }
    if (discoveryEntries_.size() < 32) {
        DiscoveryEntry entry{};
        entry.ipNet = srcIpNet;
        entry.portHost = beacon.gamePort;
        entry.lastSeenMs = nowMs;
        entry.lastTick = beacon.tick;
        entry.numPlayers = beacon.numPlayers;
        entry.maxPlayers = beacon.maxPlayers;
        entry.mode = beacon.mode;
        entry.playing = beacon.playing;
        CopyGameCode(entry.gameCode, beacon.gameCode);
        std::memcpy(entry.sessionName, beacon.sessionName, sizeof(entry.sessionName));
        discoveryEntries_.push_back(entry);
    }
}

void LanMultiplayer::HandleControlDatagramLocked(
    const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs
) {
    if (len < static_cast<int>(sizeof(CtrlHeaderWire))) return;
    CtrlHeaderWire hdr{};
    std::memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != kCtrlMagic || hdr.version != kProtocolVersion) return;

    switch (hdr.cmd) {
        case kCtrlJoinReq: {
            if (!isHost_ || !inSession_ || len < static_cast<int>(sizeof(CtrlJoinReqWire))) return;
            CtrlJoinReqWire req{};
            std::memcpy(&req, buf, sizeof(req));
            req.name[31] = '\0';

            // Si ya existe ese mismo ip:port (reintento UDP), devolver el mismo ID asignado.
            int slot = -1;
            int activeCount = 0;
            for (int i = 0; i < kMaxPlayers; ++i) {
                if (!peers_[i].used) continue;
                ++activeCount;
                if (i > 0 && peers_[i].ipNet == srcIpNet && peers_[i].portHost == srcPortHost) {
                    slot = i;
                }
            }
            if (slot < 0) {
                if (activeCount >= maxPlayers_) {
                    CtrlJoinRejectWire rej{};
                    rej.hdr.magic = kCtrlMagic;
                    rej.hdr.version = kProtocolVersion;
                    rej.hdr.sessionId = sessionId_;
                    rej.hdr.cmd = kCtrlJoinReject;
                    rej.hdr.senderId = 0;
                    rej.hdr.payloadLen = sizeof(rej) - sizeof(CtrlHeaderWire);
                    rej.reason = static_cast<uint8_t>(MpError::kRoomFull);
                    SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&rej), sizeof(rej),
                                         srcIpNet, srcPortHost);
                    return;
                }
                for (int i = 1; i < maxPlayers_; ++i) {
                    if (!peers_[i].used) {
                        slot = i;
                        break;
                    }
                }
            }
            if (slot < 1 || slot >= kMaxPlayers) return;

            PeerSlot& p = peers_[slot];
            p.used = true;
            p.id = slot;
            p.ipNet = srcIpNet;
            p.portHost = srcPortHost;
            p.mode = std::clamp(static_cast<int>(req.mode), 0, 2);
            p.lastSeenMs = nowMs;
            std::memcpy(p.mac, req.mac, 6);
            CopySafeString(p.name, sizeof(p.name), req.name);
            CopyGameCode(p.gameCode, req.gameCode);

            CtrlJoinAcceptWire acc{};
            acc.hdr.magic = kCtrlMagic;
            acc.hdr.version = kProtocolVersion;
            acc.hdr.sessionId = sessionId_;
            acc.hdr.cmd = kCtrlJoinAccept;
            acc.hdr.senderId = 0;
            acc.hdr.payloadLen = sizeof(acc) - sizeof(CtrlHeaderWire);
            acc.assignedId = static_cast<uint8_t>(slot);
            acc.maxPlayers = static_cast<uint8_t>(maxPlayers_);
            acc.hostMode = static_cast<uint8_t>(localMode_);
            CopySafeString(acc.hostName, sizeof(acc.hostName), localName_);
            CopyGameCode(acc.hostGameCode, localGameCode_);
            SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&acc), sizeof(acc),
                                 srcIpNet, srcPortHost);
            BroadcastPlayerListLocked(nowMs);
            SendDiscoveryBeaconLocked(nowMs);
            break;
        }
        case kCtrlJoinAccept: {
            if (isHost_ || !inSession_ || len < static_cast<int>(sizeof(CtrlJoinAcceptWire))) return;
            if (srcIpNet != hostIpNet_ || srcPortHost != hostPortHost_) return;
            CtrlJoinAcceptWire acc{};
            std::memcpy(&acc, buf, sizeof(acc));
            if (acc.assignedId < 1 || acc.assignedId >= kMaxPlayers ||
                acc.maxPlayers < 2 || acc.maxPlayers > kMaxPlayers) {
                return;
            }
            sessionId_ = hdr.sessionId;
            myId_ = acc.assignedId;
            maxPlayers_ = acc.maxPlayers;
            lastHostId_ = 0;
            lastHostSeenMs_ = nowMs;
            hostLost_ = false;
            peers_[0] = PeerSlot{};
            peers_[0].used = true;
            peers_[0].id = 0;
            peers_[0].mode = acc.hostMode;
            peers_[0].ipNet = hostIpNet_;
            peers_[0].portHost = hostPortHost_;
            peers_[0].lastSeenMs = nowMs;
            acc.hostName[31] = '\0';
            CopySafeString(peers_[0].name, sizeof(peers_[0].name), acc.hostName);
            CopyGameCode(peers_[0].gameCode, acc.hostGameCode);
            joinResult_ = MpError::kNone;
            joinDone_ = true;
            joinCv_.notify_all();
            break;
        }
        case kCtrlJoinReject: {
            if (isHost_ || !inSession_ || len < static_cast<int>(sizeof(CtrlJoinRejectWire))) return;
            CtrlJoinRejectWire rej{};
            std::memcpy(&rej, buf, sizeof(rej));
            joinResult_ = static_cast<MpError>(rej.reason);
            if (joinResult_ == MpError::kNone) joinResult_ = MpError::kRejected;
            joinDone_ = true;
            joinCv_.notify_all();
            break;
        }
        case kCtrlPlayerList: {
            if (isHost_ || !inSession_ || hdr.sessionId != sessionId_) return;
            if (len < static_cast<int>(sizeof(CtrlPlayerListWire))) return;
            CtrlPlayerListWire list{};
            std::memcpy(&list, buf, sizeof(list));
            if (list.count > kMaxPlayers || list.maxPlayers < 2 || list.maxPlayers > kMaxPlayers) return;
            lastHostSeenMs_ = nowMs;
            maxPlayers_ = list.maxPlayers;
            peers_.fill(PeerSlot{});
            for (int i = 0; i < list.count; ++i) {
                const CtrlPeerWire& src = list.peers[i];
                if (src.id >= kMaxPlayers) continue;
                PeerSlot& dst = peers_[src.id];
                dst.used = true;
                dst.id = src.id;
                dst.wifiActive = (src.flags & 2) != 0;
                dst.mode = src.mode;
                dst.ipNet = (src.id == 0) ? hostIpNet_ : src.ipNet;
                dst.portHost = (src.id == 0) ? hostPortHost_ : src.portHost;
                dst.rttMs = src.rttMs;
                dst.lastSeenMs = nowMs;
                std::memcpy(dst.mac, src.mac, 6);
                CopySafeString(dst.name, sizeof(dst.name), src.name);
                CopyGameCode(dst.gameCode, src.gameCode);
            }
            connectedMask_.store(list.connectedMask, std::memory_order_release);
            break;
        }
        case kCtrlPing: {
            if (!inSession_ || hdr.sessionId != sessionId_) return;
            if (len < static_cast<int>(sizeof(CtrlPingWire))) return;
            CtrlPingWire ping{};
            std::memcpy(&ping, buf, sizeof(ping));
            if (isHost_ && hdr.senderId >= 1 && hdr.senderId < kMaxPlayers && peers_[hdr.senderId].used) {
                peers_[hdr.senderId].lastSeenMs = nowMs;
            } else if (!isHost_) {
                lastHostSeenMs_ = nowMs;
            }
            ping.hdr.cmd = kCtrlPong;
            ping.hdr.senderId = static_cast<uint8_t>(std::max(0, myId_));
            SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&ping), sizeof(ping),
                                 srcIpNet, srcPortHost);
            break;
        }
        case kCtrlPong: {
            if (!inSession_ || hdr.sessionId != sessionId_) return;
            if (len < static_cast<int>(sizeof(CtrlPingWire))) return;
            CtrlPingWire pong{};
            std::memcpy(&pong, buf, sizeof(pong));
            if (hdr.senderId < kMaxPlayers && peers_[hdr.senderId].used) {
                PeerSlot& p = peers_[hdr.senderId];
                p.lastSeenMs = nowMs;
                if (pong.seq == p.lastPingSeq && p.lastPingSentMs > 0) {
                    const uint64_t rtt = nowMs >= p.lastPingSentMs ? (nowMs - p.lastPingSentMs) : 0;
                    p.rttMs = static_cast<int>(std::min<uint64_t>(rtt, 9999));
                }
            }
            if (!isHost_ && hdr.senderId == 0) {
                lastHostSeenMs_ = nowMs;
            }
            break;
        }
        case kCtrlLeave: {
            if (!inSession_ || hdr.sessionId != sessionId_) return;
            if (isHost_) {
                if (hdr.senderId >= 1 && hdr.senderId < kMaxPlayers && peers_[hdr.senderId].used) {
                    peers_[hdr.senderId] = PeerSlot{};
                    BroadcastPlayerListLocked(nowMs);
                    SendDiscoveryBeaconLocked(nowMs);
                }
            } else if (hdr.senderId == 0) {
                hostLost_ = true;
                lastError_ = static_cast<int>(MpError::kHostDisconnected);
                connectedMask_.store(0, std::memory_order_release);
                regCv_.notify_all();
            }
            break;
        }
        case kCtrlMpState: {
            if (!inSession_ || hdr.sessionId != sessionId_ || len < static_cast<int>(sizeof(CtrlMpStateWire))) return;
            CtrlMpStateWire st{};
            std::memcpy(&st, buf, sizeof(st));
            if (hdr.senderId < kMaxPlayers && peers_[hdr.senderId].used) {
                PeerSlot& p = peers_[hdr.senderId];
                p.wifiActive = st.wifiActive != 0;
                p.mode = std::clamp(static_cast<int>(st.mode), 0, 2);
                std::memcpy(p.mac, st.mac, 6);
                CopyGameCode(p.gameCode, st.gameCode);
                p.lastSeenMs = nowMs;
                if (isHost_) {
                    BroadcastPlayerListLocked(nowMs);
                } else {
                    uint16_t mask = connectedMask_.load(std::memory_order_acquire);
                    if (p.wifiActive) mask |= static_cast<uint16_t>(1u << hdr.senderId);
                    else mask &= static_cast<uint16_t>(~(1u << hdr.senderId));
                    connectedMask_.store(mask, std::memory_order_release);
                }
            }
            break;
        }
        default:
            break;
    }
}

void LanMultiplayer::HandleMpDataDatagramLocked(
    const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs
) {
    (void)srcIpNet;
    (void)srcPortHost;
    if (!inSession_ || len < static_cast<int>(sizeof(MpDataHeaderWire))) return;
    MpDataHeaderWire hdr{};
    std::memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != kMpMagic || hdr.sessionId != sessionId_) return;
    if (hdr.senderId >= kMaxPlayers || static_cast<int>(hdr.senderId) == myId_) return;

    if (hdr.senderId == 0) {
        lastHostSeenMs_ = nowMs;
    }
    if (peers_[hdr.senderId].used) {
        peers_[hdr.senderId].lastSeenMs = nowMs;
    }

    const int payloadOffset = static_cast<int>(sizeof(MpDataHeaderWire));
    const int avail = len - payloadOffset;
    if (hdr.len > avail) return;

    if (hdr.type == 2) {
        // Respuesta de cliente MP (AID 1..15 o 0 para respuesta vacia)
        if (hdr.len > kMaxReplySize || hdr.aid > 15) return;
        {
            std::lock_guard<std::mutex> qlk(replyMutex_);
            if (replyCount_ >= kReplyRingCap) {
                replyHead_ = (replyHead_ + 1) & (kReplyRingCap - 1);
                --replyCount_;
                droppedPackets_.fetch_add(1, std::memory_order_relaxed);
            }
            ReplyPacketSlot& slot = replyRing_[replyTail_];
            slot.timestamp = hdr.timestamp;
            slot.recvMs = nowMs;
            slot.senderId = hdr.senderId;
            slot.aid = hdr.aid;
            slot.len = hdr.len;
            if (hdr.len > 0) {
                std::memcpy(slot.data, buf + payloadOffset, hdr.len);
            }
            replyTail_ = (replyTail_ + 1) & (kReplyRingCap - 1);
            ++replyCount_;
        }
        rxPackets_.fetch_add(1, std::memory_order_relaxed);
        replyCv_.notify_one();
    } else if (hdr.type <= 3) {
        if (hdr.len > kMaxFrameSize) return;
        if (hdr.type == 1) {
            lastHostId_ = hdr.senderId;
        }
        {
            std::lock_guard<std::mutex> qlk(regMutex_);
            if (regCount_ >= kRegularRingCap) {
                regHead_ = (regHead_ + 1) & (kRegularRingCap - 1);
                --regCount_;
                droppedPackets_.fetch_add(1, std::memory_order_relaxed);
            }
            RegularPacketSlot& slot = regRing_[regTail_];
            slot.timestamp = hdr.timestamp;
            slot.recvMs = nowMs;
            slot.type = hdr.type;
            slot.senderId = hdr.senderId;
            slot.len = hdr.len;
            if (hdr.len > 0) {
                std::memcpy(slot.data, buf + payloadOffset, hdr.len);
            }
            regTail_ = (regTail_ + 1) & (kRegularRingCap - 1);
            ++regCount_;
        }
        rxPackets_.fetch_add(1, std::memory_order_relaxed);
        regCv_.notify_one();
    }
}

void LanMultiplayer::HandleGameDatagramLocked(
    const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs
) {
    if (len < 4) return;
    uint32_t magic = 0;
    std::memcpy(&magic, buf, 4);
    if (magic == kMpMagic) {
        HandleMpDataDatagramLocked(buf, len, srcIpNet, srcPortHost, nowMs);
    } else if (magic == kCtrlMagic) {
        HandleControlDatagramLocked(buf, len, srcIpNet, srcPortHost, nowMs);
    }
}

void LanMultiplayer::RxLoop() {
#if !defined(_WIN32)
#ifdef __ANDROID__
    ::pthread_setname_np(::pthread_self(), "penguinds-mp");
#endif
    uint8_t rxBuf[2304];

    while (!stopThread_.load(std::memory_order_acquire)) {
        int gFd = -1;
        int dFd = -1;
        {
            std::lock_guard<std::mutex> lk(stateMutex_);
            gFd = gameFd_;
            dFd = discoveryFd_;
        }

        struct pollfd fds[2]{};
        nfds_t nfds = 0;
        if (gFd >= 0) {
            fds[nfds].fd = gFd;
            fds[nfds].events = POLLIN;
            ++nfds;
        }
        if (dFd >= 0) {
            fds[nfds].fd = dFd;
            fds[nfds].events = POLLIN;
            ++nfds;
        }
        if (nfds == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        const int pr = ::poll(fds, nfds, 50);
        const uint64_t nowMs = NowMs();

        if (pr > 0) {
            for (nfds_t i = 0; i < nfds; ++i) {
                if (!(fds[i].revents & POLLIN)) continue;
                const bool isDisc = (fds[i].fd == dFd);
                for (int burst = 0; burst < 64; ++burst) {
                    struct sockaddr_in src{};
                    socklen_t srclen = sizeof(src);
                    const ssize_t n = ::recvfrom(
                        fds[i].fd, rxBuf, sizeof(rxBuf), 0,
                        reinterpret_cast<struct sockaddr*>(&src), &srclen);
                    if (n <= 0) break;

                    std::lock_guard<std::mutex> lk(stateMutex_);
                    if (isDisc) {
                        HandleDiscoveryDatagramLocked(
                            rxBuf, static_cast<int>(n), src.sin_addr.s_addr, nowMs);
                    } else {
                        HandleGameDatagramLocked(
                            rxBuf, static_cast<int>(n), src.sin_addr.s_addr,
                            ntohs(src.sin_port), nowMs);
                    }
                }
            }
        }

        std::lock_guard<std::mutex> lk(stateMutex_);
        if (isHost_ && inSession_ && (nowMs - lastBeaconSentMs_) >= kBeaconIntervalMs) {
            lastBeaconSentMs_ = nowMs;
            SendDiscoveryBeaconLocked(nowMs);
        }
        if (inSession_ && sessionId_ != 0 && (nowMs - lastHeartbeatSentMs_) >= kHeartbeatIntervalMs) {
            lastHeartbeatSentMs_ = nowMs;
            ++pingCounter_;
            CtrlPingWire ping{};
            ping.hdr.magic = kCtrlMagic;
            ping.hdr.version = kProtocolVersion;
            ping.hdr.sessionId = sessionId_;
            ping.hdr.cmd = kCtrlPing;
            ping.hdr.senderId = static_cast<uint8_t>(std::max(0, myId_));
            ping.hdr.payloadLen = sizeof(ping) - sizeof(CtrlHeaderWire);
            ping.seq = pingCounter_;
            ping.sentTickLow = static_cast<uint32_t>(nowMs & 0xFFFFFFFFu);

            if (isHost_) {
                for (int i = 1; i < kMaxPlayers; ++i) {
                    if (!peers_[i].used) continue;
                    peers_[i].lastPingSeq = pingCounter_;
                    peers_[i].lastPingSentMs = nowMs;
                    SendCtrlToPeerLocked(reinterpret_cast<const uint8_t*>(&ping), sizeof(ping),
                                         peers_[i].ipNet, peers_[i].portHost);
                }
            } else if (myId_ >= 0) {
                peers_[0].lastPingSeq = pingCounter_;
                peers_[0].lastPingSentMs = nowMs;
                SendCtrlToHostLocked(reinterpret_cast<const uint8_t*>(&ping), sizeof(ping));
            }
        }
        if (isHost_ && inSession_ && (nowMs - lastPlayerListMs_) >= 2000) {
            BroadcastPlayerListLocked(nowMs);
        }
        CleanupStalePeersLocked(nowMs);
    }
#endif
}

// --- Hooks de melonDS::Platform::MP_* ---

void LanMultiplayer::Begin() {
    if (!IsSessionActiveFast()) return;
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (!inSession_ || myId_ < 0 || myId_ >= kMaxPlayers) return;
    wifiActive_ = true;
    peers_[myId_].wifiActive = true;
    ResetQueuesLocked();
    uint16_t mask = connectedMask_.load(std::memory_order_acquire);
    mask |= static_cast<uint16_t>(1u << myId_);
    connectedMask_.store(mask, std::memory_order_release);

    if (isHost_) {
        BroadcastPlayerListLocked(NowMs());
        SendDiscoveryBeaconLocked(NowMs());
    } else {
        CtrlMpStateWire st{};
        st.hdr.magic = kCtrlMagic;
        st.hdr.version = kProtocolVersion;
        st.hdr.sessionId = sessionId_;
        st.hdr.cmd = kCtrlMpState;
        st.hdr.senderId = static_cast<uint8_t>(myId_);
        st.hdr.payloadLen = sizeof(st) - sizeof(CtrlHeaderWire);
        st.wifiActive = 1;
        st.mode = static_cast<uint8_t>(localMode_);
        std::memcpy(st.mac, localMac_, 6);
        std::memcpy(st.gameCode, localGameCode_, 4);
        SendCtrlToHostLocked(reinterpret_cast<const uint8_t*>(&st), sizeof(st));
    }
}

void LanMultiplayer::End() {
    if (!IsSessionActiveFast()) return;
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (!inSession_ || myId_ < 0 || myId_ >= kMaxPlayers) return;
    wifiActive_ = false;
    peers_[myId_].wifiActive = false;
    ResetQueuesLocked();
    uint16_t mask = connectedMask_.load(std::memory_order_acquire);
    mask &= static_cast<uint16_t>(~(1u << myId_));
    connectedMask_.store(mask, std::memory_order_release);

    if (isHost_) {
        BroadcastPlayerListLocked(NowMs());
        SendDiscoveryBeaconLocked(NowMs());
    } else {
        CtrlMpStateWire st{};
        st.hdr.magic = kCtrlMagic;
        st.hdr.version = kProtocolVersion;
        st.hdr.sessionId = sessionId_;
        st.hdr.cmd = kCtrlMpState;
        st.hdr.senderId = static_cast<uint8_t>(myId_);
        st.hdr.payloadLen = sizeof(st) - sizeof(CtrlHeaderWire);
        st.wifiActive = 0;
        st.mode = static_cast<uint8_t>(localMode_);
        std::memcpy(st.mac, localMac_, 6);
        std::memcpy(st.gameCode, localGameCode_, 4);
        SendCtrlToHostLocked(reinterpret_cast<const uint8_t*>(&st), sizeof(st));
    }
}

void LanMultiplayer::SendMpFrame(
    uint32_t type, uint16_t aid, const uint8_t* data, int len, uint64_t timestamp
) {
#if !defined(_WIN32)
    if (!IsSessionActiveFast()) return;
    const int maxLen = (type == 2) ? kMaxReplySize : kMaxFrameSize;
    if (len < 0 || len > maxLen || (len > 0 && !data)) return;

    struct Dest {
        uint32_t ipNet;
        uint16_t portHost;
    };
    std::array<Dest, kMaxPlayers> dests{};
    size_t destCount = 0;
    int fd = -1;
    uint32_t sid = 0;
    int myId = -1;

    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (!inSession_ || gameFd_ < 0 || sessionId_ == 0 || myId_ < 0) return;
        fd = gameFd_;
        sid = sessionId_;
        myId = myId_;
        if (type == 2) {
            const int target = (lastHostId_ >= 0 && lastHostId_ < kMaxPlayers && peers_[lastHostId_].used)
                ? lastHostId_ : 0;
            if (target != myId_ && peers_[target].used) {
                dests[destCount++] = Dest{peers_[target].ipNet, peers_[target].portHost};
            }
        } else {
            for (int i = 0; i < kMaxPlayers; ++i) {
                if (i == myId_ || !peers_[i].used) continue;
                dests[destCount++] = Dest{peers_[i].ipNet, peers_[i].portHost};
            }
        }
    }
    if (destCount == 0 || fd < 0) return;

    uint8_t packet[sizeof(MpDataHeaderWire) + kMaxFrameSize];
    MpDataHeaderWire hdr{};
    hdr.magic = kMpMagic;
    hdr.sessionId = sid;
    hdr.senderId = static_cast<uint8_t>(myId);
    hdr.type = static_cast<uint8_t>(type);
    hdr.aid = aid;
    hdr.len = static_cast<uint16_t>(len);
    hdr.timestamp = timestamp;
    std::memcpy(packet, &hdr, sizeof(hdr));
    if (len > 0) {
        std::memcpy(packet + sizeof(hdr), data, static_cast<size_t>(len));
    }
    const size_t totalLen = sizeof(hdr) + static_cast<size_t>(len);

    for (size_t i = 0; i < destCount; ++i) {
        struct sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = dests[i].ipNet;
        dst.sin_port = htons(dests[i].portHost);
        ::sendto(fd, packet, totalLen, 0,
                 reinterpret_cast<const struct sockaddr*>(&dst), sizeof(dst));
    }
    txPackets_.fetch_add(destCount, std::memory_order_relaxed);
#else
    (void)type; (void)aid; (void)data; (void)len; (void)timestamp;
#endif
}

int LanMultiplayer::SendPacket(const uint8_t* data, int len, uint64_t timestamp) {
    if (!IsSessionActiveFast()) return 0;
    SendMpFrame(0, 0, data, len, timestamp);
    return len;
}

int LanMultiplayer::SendCmd(const uint8_t* data, int len, uint64_t timestamp) {
    if (!IsSessionActiveFast()) return 0;
    SendMpFrame(1, 0, data, len, timestamp);
    return len;
}

int LanMultiplayer::SendReply(const uint8_t* data, int len, uint64_t timestamp, uint16_t aid) {
    if (!IsSessionActiveFast()) return 0;
    if (aid > 15) return 0;
    SendMpFrame(2, aid, data, len, timestamp);
    return len;
}

int LanMultiplayer::SendAck(const uint8_t* data, int len, uint64_t timestamp) {
    if (!IsSessionActiveFast()) return 0;
    SendMpFrame(3, 0, data, len, timestamp);
    return len;
}

int LanMultiplayer::RecvPacket(uint8_t* data, uint64_t* timestamp) {
    if (!IsSessionActiveFast() || !data) return 0;
    const uint64_t nowMs = NowMs();
    std::lock_guard<std::mutex> lk(regMutex_);
    while (regCount_ > 0) {
        const RegularPacketSlot& slot = regRing_[regHead_];
        regHead_ = (regHead_ + 1) & (kRegularRingCap - 1);
        --regCount_;
        if (nowMs > slot.recvMs && (nowMs - slot.recvMs) > kRegularStaleMs) continue;
        if (slot.len == 0) continue;
        std::memcpy(data, slot.data, slot.len);
        if (timestamp) *timestamp = slot.timestamp;
        return static_cast<int>(slot.len);
    }
    return 0;
}

int LanMultiplayer::RecvHostPacket(uint8_t* data, uint64_t* timestamp) {
    if (!IsSessionActiveFast() || !data) return 0;
    int timeoutMs = 15;
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (hostLost_ || !inSession_) return -1;
        timeoutMs = recvTimeoutMs_;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::unique_lock<std::mutex> lk(regMutex_);
    for (;;) {
        const uint64_t nowMs = NowMs();
        while (regCount_ > 0) {
            const RegularPacketSlot& slot = regRing_[regHead_];
            regHead_ = (regHead_ + 1) & (kRegularRingCap - 1);
            --regCount_;
            if (nowMs > slot.recvMs && (nowMs - slot.recvMs) > kRegularStaleMs) continue;
            if (slot.len == 0) continue;
            std::memcpy(data, slot.data, slot.len);
            if (timestamp) *timestamp = slot.timestamp;
            return static_cast<int>(slot.len);
        }
        if (!IsSessionActiveFast()) return -1;
        if (regCv_.wait_until(lk, deadline) == std::cv_status::timeout) {
            break;
        }
    }
    return 0;
}

uint16_t LanMultiplayer::RecvReplies(uint8_t* data, uint64_t timestamp, uint16_t aidmask) {
    if (!IsSessionActiveFast() || !data) return 0;
    int timeoutMs = 15;
    int myId = -1;
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        if (!inSession_) return 0;
        timeoutMs = recvTimeoutMs_;
        myId = myId_;
    }
    if (myId < 0) return 0;

    const uint16_t connMask = connectedMask_.load(std::memory_order_acquire);
    uint16_t seenPeers = static_cast<uint16_t>(1u << myId);
    if ((seenPeers & connMask) == connMask) {
        return 0;
    }

    uint16_t ret = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::unique_lock<std::mutex> lk(replyMutex_);
    for (;;) {
        const uint64_t nowMs = NowMs();
        while (replyCount_ > 0) {
            const ReplyPacketSlot& slot = replyRing_[replyHead_];
            replyHead_ = (replyHead_ + 1) & (kReplyRingCap - 1);
            --replyCount_;

            if (nowMs > slot.recvMs && (nowMs - slot.recvMs) > kReplyStaleMs) continue;
            if (timestamp >= 32 && slot.timestamp < (timestamp - 32)) continue;
            if (slot.len > 0 && slot.aid >= 1 && slot.aid <= 15) {
                std::memcpy(&data[(slot.aid - 1) * kMaxReplySize], slot.data, slot.len);
                ret |= static_cast<uint16_t>(1u << slot.aid);
            }
            if (slot.senderId < kMaxPlayers) {
                seenPeers |= static_cast<uint16_t>(1u << slot.senderId);
            }
            if (((seenPeers & connMask) == connMask) || (aidmask != 0 && (ret & aidmask) == aidmask)) {
                return ret;
            }
        }
        if (!IsSessionActiveFast()) return ret;
        if (replyCv_.wait_until(lk, deadline) == std::cv_status::timeout) {
            return ret;
        }
    }
}

MpStatusSnapshot LanMultiplayer::GetStatusSnapshot() const {
    MpStatusSnapshot snap{};
    std::lock_guard<std::mutex> lk(stateMutex_);
    snap.discovering = discovering_;
    snap.inSession = inSession_ && (isHost_ || myId_ >= 0);
    snap.isHost = isHost_;
    snap.myId = myId_;
    snap.maxPlayers = maxPlayers_;
    snap.port = port_;
    snap.mode = localMode_;
    snap.recvTimeoutMs = recvTimeoutMs_;
    snap.localGameCode = GameCodeToString(localGameCode_);
    if (peers_[0].used) {
        snap.hostGameCode = GameCodeToString(peers_[0].gameCode);
    }
    snap.localMac = MacToString(localMac_);
    snap.lastError = lastError_;
    snap.txPackets = txPackets_.load(std::memory_order_relaxed);
    snap.rxPackets = rxPackets_.load(std::memory_order_relaxed);
    snap.droppedPackets = droppedPackets_.load(std::memory_order_relaxed);

    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!peers_[i].used) continue;
        MpPlayerInfo p{};
        p.id = peers_[i].id;
        p.isHost = (i == 0);
        p.isLocal = (i == myId_);
        p.wifiActive = peers_[i].wifiActive;
        p.mode = peers_[i].mode;
        p.rttMs = peers_[i].rttMs;
        p.name = peers_[i].name;
        p.ip = IpToString(peers_[i].ipNet);
        p.mac = MacToString(peers_[i].mac);
        p.gameCode = GameCodeToString(peers_[i].gameCode);
        snap.players.push_back(std::move(p));
    }

    for (const auto& entry : discoveryEntries_) {
        MpRoomInfo r{};
        r.hostIp = IpToString(entry.ipNet);
        r.port = entry.portHost;
        r.sessionName = entry.sessionName;
        r.gameCode = GameCodeToString(entry.gameCode);
        r.numPlayers = entry.numPlayers;
        r.maxPlayers = entry.maxPlayers;
        r.mode = entry.mode;
        r.playing = entry.playing != 0;
        snap.rooms.push_back(std::move(r));
    }
    return snap;
}

std::string LanMultiplayer::GetStatusJson() const {
    const MpStatusSnapshot s = GetStatusSnapshot();
    std::string out;
    out.reserve(1024);
    out += "{";
    out += "\"discovering\":" + std::string(s.discovering ? "true" : "false");
    out += ",\"inSession\":" + std::string(s.inSession ? "true" : "false");
    out += ",\"isHost\":" + std::string(s.isHost ? "true" : "false");
    out += ",\"myId\":" + std::to_string(s.myId);
    out += ",\"maxPlayers\":" + std::to_string(s.maxPlayers);
    out += ",\"port\":" + std::to_string(s.port);
    out += ",\"mode\":" + std::to_string(s.mode);
    out += ",\"recvTimeoutMs\":" + std::to_string(s.recvTimeoutMs);
    out += ",\"localGameCode\":\"" + EscapeJson(s.localGameCode) + "\"";
    out += ",\"hostGameCode\":\"" + EscapeJson(s.hostGameCode) + "\"";
    out += ",\"localMac\":\"" + EscapeJson(s.localMac) + "\"";
    out += ",\"lastError\":" + std::to_string(s.lastError);
    out += ",\"txPackets\":" + std::to_string(s.txPackets);
    out += ",\"rxPackets\":" + std::to_string(s.rxPackets);
    out += ",\"droppedPackets\":" + std::to_string(s.droppedPackets);

    out += ",\"players\":[";
    for (size_t i = 0; i < s.players.size(); ++i) {
        if (i > 0) out += ",";
        const auto& p = s.players[i];
        out += "{\"id\":" + std::to_string(p.id)
             + ",\"isHost\":" + (p.isHost ? "true" : "false")
             + ",\"isLocal\":" + (p.isLocal ? "true" : "false")
             + ",\"wifiActive\":" + (p.wifiActive ? "true" : "false")
             + ",\"mode\":" + std::to_string(p.mode)
             + ",\"rttMs\":" + std::to_string(p.rttMs)
             + ",\"name\":\"" + EscapeJson(p.name) + "\""
             + ",\"ip\":\"" + EscapeJson(p.ip) + "\""
             + ",\"mac\":\"" + EscapeJson(p.mac) + "\""
             + ",\"gameCode\":\"" + EscapeJson(p.gameCode) + "\"}";
    }
    out += "]";

    out += ",\"rooms\":[";
    for (size_t i = 0; i < s.rooms.size(); ++i) {
        if (i > 0) out += ",";
        const auto& r = s.rooms[i];
        out += "{\"hostIp\":\"" + EscapeJson(r.hostIp) + "\""
             + ",\"port\":" + std::to_string(r.port)
             + ",\"sessionName\":\"" + EscapeJson(r.sessionName) + "\""
             + ",\"gameCode\":\"" + EscapeJson(r.gameCode) + "\""
             + ",\"numPlayers\":" + std::to_string(r.numPlayers)
             + ",\"maxPlayers\":" + std::to_string(r.maxPlayers)
             + ",\"mode\":" + std::to_string(r.mode)
             + ",\"playing\":" + (r.playing ? "true" : "false") + "}";
    }
    out += "]}";
    return out;
}

} // namespace penguinds
