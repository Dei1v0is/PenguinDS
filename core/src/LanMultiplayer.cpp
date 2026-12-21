// PenguinDS - motor de multijugador local LAN (UDP) para Nintendo DS (2..16 jugadores).
#include "penguinds/LanMultiplayer.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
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
#include <android/multinetwork.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/system_properties.h>
#endif
#endif

namespace penguinds {
namespace {

constexpr uint32_t kDiscoveryMagic = 0x444E414Cu; // "LAND"
constexpr uint32_t kMpMagic = 0x504D4450u;        // "PDMP"
constexpr uint32_t kCtrlMagic = 0x4C544350u;      // "PCTL"
constexpr const char* kMulticastGroupIp = "239.42.70.63";

constexpr uint64_t kBeaconIntervalMs = 1000;
constexpr uint64_t kBeaconIntervalActiveMs = 2500;
constexpr uint64_t kHeartbeatIntervalMs = 1000;
constexpr uint64_t kMaintenanceIntervalMs = 250;
constexpr uint64_t kDiscoveryExpireMs = 5000;
constexpr uint64_t kPeerTimeoutMs = 5500;
constexpr uint64_t kRegularStaleMs = 250;
constexpr uint64_t kReplyStaleMs = 250;
constexpr uint64_t kExplicitWifiOffGuardMs = 600;
constexpr uint64_t kStallLogMinIntervalMs = 1000;

constexpr int64_t kMsToNs = 1000000LL;
constexpr int64_t kFrameIntervalNs = 16715000LL; // 59.8261 Hz
constexpr uint64_t kStatsLogIntervalMs = 5000;
constexpr int64_t kFrameNs = 16714800LL;
constexpr int64_t kHeadroomMarginNs = 1500000LL;
constexpr int64_t kMinReplyBudgetNs = 2000000LL;
constexpr int64_t kMaxReplyBudgetNs = 30000000LL;
constexpr int64_t kMinLagAllowanceNs = 6000000LL;
constexpr int64_t kMaxLagAllowanceNs = 24000000LL;
constexpr int64_t kRtoMinNs = 2000000LL;
constexpr int64_t kRtoMarginNs = 500000LL;
constexpr int64_t kColdPeerProbeMaxNs = 4000000LL;
constexpr int kStrictPresetTimeoutMs = 20;
constexpr uint32_t kColdPeerMissStreak = 6;
constexpr int kRssiIdeal = 0x80;
constexpr int kRssiFloor = 0x20;
constexpr uint64_t kLinkUpdateIntervalMs = 1000;
constexpr uint64_t kRouteUsed = 1u;
constexpr uint64_t kRouteWifi = 2u;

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
    uint16_t flags;
    uint32_t seq;        // secuencia por flujo para deduplicacion UDP
    uint32_t replyToSeq; // solo type == 2: seq del CMD (type == 1) al que responde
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
    int16_t jitterMs;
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
    ParseIpv4(kMulticastGroupIp, multicastIpNet_);
    for (auto& r : peerRssi_) r.store(static_cast<uint8_t>(kRssiIdeal), std::memory_order_relaxed);
}

LanMultiplayer::~LanMultiplayer() {
    Shutdown();
}

int64_t LanMultiplayer::NowNs() noexcept {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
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

void LanMultiplayer::BindSocketToNetworkLocked(int fd, int64_t networkHandle) noexcept {
#ifdef __ANDROID__
    if (fd < 0) return;
    const net_handle_t handle = networkHandle != 0
        ? static_cast<net_handle_t>(networkHandle)
        : NETWORK_UNSPECIFIED;
    const int rc = ::android_setsocknetwork(handle, fd);
    if (rc != 0) {
        LogMp("BindSocketToNetwork failed fd=%d handle=%lld errno=%d",
              fd, static_cast<long long>(networkHandle), errno);
    }
#else
    (void)fd;
    (void)networkHandle;
#endif
}

void LanMultiplayer::UpdateDiscoveryMulticastLocked() noexcept {
#if !defined(_WIN32)
    if (discoveryFd_ < 0 || multicastIpNet_ == 0) return;
    struct in_addr mcastAddr{};
    mcastAddr.s_addr = multicastIpNet_;

    if (joinedMulticastIfNet_ != 0 && joinedMulticastIfNet_ != localIpNet_) {
        struct ip_mreq dropReq{};
        dropReq.imr_multiaddr = mcastAddr;
        dropReq.imr_interface.s_addr = joinedMulticastIfNet_;
        ::setsockopt(discoveryFd_, IPPROTO_IP, IP_DROP_MEMBERSHIP, &dropReq, sizeof(dropReq));
        joinedMulticastIfNet_ = 0;
    }

    const uint32_t desiredIf = localIpNet_ != 0 ? localIpNet_ : htonl(INADDR_ANY);
    struct ip_mreq addReq{};
    addReq.imr_multiaddr = mcastAddr;
    addReq.imr_interface.s_addr = desiredIf;
    if (::setsockopt(discoveryFd_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &addReq, sizeof(addReq)) == 0) {
        joinedMulticastIfNet_ = desiredIf;
    } else if (desiredIf != htonl(INADDR_ANY)) {
        addReq.imr_interface.s_addr = htonl(INADDR_ANY);
        if (::setsockopt(discoveryFd_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &addReq, sizeof(addReq)) == 0) {
            joinedMulticastIfNet_ = htonl(INADDR_ANY);
        }
    }

    if (localIpNet_ != 0) {
        struct in_addr outIf{};
        outIf.s_addr = localIpNet_;
        ::setsockopt(discoveryFd_, IPPROTO_IP, IP_MULTICAST_IF, &outIf, sizeof(outIf));
    }
#endif
}

void LanMultiplayer::ConfigureLowLatencySocket(int fd, bool broadcast, bool gameQoS) noexcept {
#if !defined(_WIN32)
    const int one = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (broadcast) {
        ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
    }
    const int bufSize = 256 * 1024;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufSize, sizeof(bufSize));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bufSize, sizeof(bufSize));
    // DSCP EF (0xB8) mapea a la cola WMM AC_VO (baja latencia) en drivers/routers Wi-Fi modernos.
    const int tos = gameQoS ? 0xB8 : IPTOS_LOWDELAY;
    ::setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));
    if (gameQoS) {
#ifdef SO_PRIORITY
        const int prio = 6;
        ::setsockopt(fd, SOL_SOCKET, SO_PRIORITY, &prio, sizeof(prio));
#endif
    }
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
#else
    (void)fd;
    (void)broadcast;
    (void)gameQoS;
#endif
}

bool LanMultiplayer::OpenDiscoverySocketLocked() {
#if !defined(_WIN32)
    if (discoveryFd_ >= 0) return true;
    int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return false;
    ConfigureLowLatencySocket(fd, true, false);
    if (networkHandle_ != 0) {
        BindSocketToNetworkLocked(fd, networkHandle_);
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(kDiscoveryPort));
    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        LogMp("OpenDiscoverySocket bind failed port=%d errno=%d", kDiscoveryPort, errno);
        ::close(fd);
        return false;
    }

    const unsigned char loop = 0;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
    const unsigned char ttl = 2;
    ::setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));

    discoveryFd_ = fd;
    joinedMulticastIfNet_ = 0;
    UpdateDiscoveryMulticastLocked();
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
    ConfigureLowLatencySocket(fd, false, true);
    if (networkHandle_ != 0) {
        BindSocketToNetworkLocked(fd, networkHandle_);
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(bindExactPort ? port : 0));
    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        LogMp("OpenGameSocket bind failed port=%d errno=%d", bindExactPort ? port : 0, errno);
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
        regPendingCmdCount_ = 0;
        regCountFast_.store(0, std::memory_order_release);
    }
    {
        std::lock_guard<std::mutex> lk(replyMutex_);
        for (auto& q : peerReplies_) {
            q.head = q.tail = q.count = 0;
        }
        replyReadyMask_.store(0, std::memory_order_release);
    }
    isDsClientFast_.store(false, std::memory_order_release);
    currentCmdSeq_.store(0, std::memory_order_release);
    activeRxCmdSeq_.store(0, std::memory_order_release);
    frameMpWaitNs_.store(0, std::memory_order_relaxed);
    frameWaitBudgetUsedNs_ = 0;
    consecutiveReplyTimeouts_ = 0;
    consecutivePartialTimeouts_ = 0;
    anyReplySeenSinceTimeout_.store(false, std::memory_order_release);
    for (int i = 0; i < kMaxPlayers; ++i) {
        peerMissStreak_[i].store(0, std::memory_order_relaxed);
        peerReplySeenCtr_[i].store(peerReplyCtr_[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
        peerMissPermille_[i].store(0, std::memory_order_relaxed);
        peerSrttNs_[i].store(0, std::memory_order_relaxed);
        peerRttVarNs_[i].store(0, std::memory_order_relaxed);
    }
    statColdProbe_.store(0, std::memory_order_relaxed);
    statBudgetClip_.store(0, std::memory_order_relaxed);
    statReplyQueueHit_.store(0, std::memory_order_relaxed);
    statReplyWaitHit_.store(0, std::memory_order_relaxed);
    statReplyPartial_.store(0, std::memory_order_relaxed);
    statReplyTimeout_.store(0, std::memory_order_relaxed);
    statReplyRealRx_.store(0, std::memory_order_relaxed);
    statReplyEmptyRx_.store(0, std::memory_order_relaxed);
    statReplyBlankRx_.store(0, std::memory_order_relaxed);
    statReplyBlankMismatch_.store(0, std::memory_order_relaxed);
    statReplyExactHit_.store(0, std::memory_order_relaxed);
    statLateReplyDropped_.store(0, std::memory_order_relaxed);
    statDupDropped_.store(0, std::memory_order_relaxed);
    statEmptySkipped_.store(0, std::memory_order_relaxed);
    statRxGapMaxMs_.store(0, std::memory_order_relaxed);
    lastDataRxMs_ = 0;
    lastStallLogMs_ = 0;
    statReplyWaitTotalUs_.store(0, std::memory_order_relaxed);
    statReplyWaitMaxUs_.store(0, std::memory_order_relaxed);
    statTxPkt_.store(0, std::memory_order_relaxed);
    statTxCmd_.store(0, std::memory_order_relaxed);
    statTxAck_.store(0, std::memory_order_relaxed);
    statTxReply_.store(0, std::memory_order_relaxed);
    statSendFail_.store(0, std::memory_order_relaxed);
    statLastSendErrno_.store(0, std::memory_order_relaxed);
    regCv_.notify_all();
    replyCv_.notify_all();
}

void LanMultiplayer::ClearReplyQueue() noexcept {
    std::lock_guard<std::mutex> lk(replyMutex_);
    for (auto& q : peerReplies_) {
        q.head = q.tail = q.count = 0;
    }
    replyReadyMask_.store(0, std::memory_order_release);
}

void LanMultiplayer::ClearPeerReplyQueue(int peerId) noexcept {
    if (peerId < 0 || peerId >= kMaxPlayers) return;
    std::lock_guard<std::mutex> lk(replyMutex_);
    PeerReplyQueue& q = peerReplies_[peerId];
    q.head = q.tail = q.count = 0;
    const uint16_t bit = static_cast<uint16_t>(1u << peerId);
    replyReadyMask_.fetch_and(static_cast<uint16_t>(~bit), std::memory_order_release);
}

void LanMultiplayer::ResetPeerDedupLocked(int peerId) noexcept {
    if (peerId < 0 || peerId >= kMaxPlayers) return;
    peers_[peerId].pktDedup.Reset();
    peers_[peerId].cmdAckDedup.Reset();
    peers_[peerId].replyDedup.Reset();
}

bool LanMultiplayer::IsEmptyDefaultReply(const uint8_t* data, uint16_t len) noexcept {
    if (len == 0) return true;
    // Wifi::SendMPDefaultReply envia 12+28=40 bytes con framectl 0x0158 y payload 0x00000000.
    if (len == 40 && data != nullptr) {
        uint16_t fc = 0;
        uint32_t body = 0;
        std::memcpy(&fc, data + 12, sizeof(fc));
        std::memcpy(&body, data + 36, sizeof(body));
        return fc == 0x0158 && body == 0u;
    }
    return false;
}

void LanMultiplayer::EnqueueReplyLocked(const ReplyPacketSlot& slot, bool isEmptyDefault) noexcept {
    if (slot.senderId >= kMaxPlayers) return;
    PeerReplyQueue& q = peerReplies_[slot.senderId];
    const uint16_t bit = static_cast<uint16_t>(1u << slot.senderId);

    // Evitar que una respuesta vacia/blank desplace una real del mismo CMD (replyToSeq).
    if (slot.replyToSeq != 0) {
        const bool incomingReal = (slot.len > 0 && !isEmptyDefault);
        for (size_t i = 0; i < q.count; ++i) {
            const size_t idx = (q.head + i) & (kPeerReplyCap - 1);
            ReplyPacketSlot& existing = q.slots[idx];
            if (existing.replyToSeq == slot.replyToSeq) {
                const bool existingReal = (existing.len > 0 && !existing.isEmptyDefault);
                if (incomingReal && !existingReal) {
                    existing = slot;
                } else if (!incomingReal && existingReal) {
                    return;
                } else {
                    existing = slot;
                }
                replyReadyMask_.fetch_or(bit, std::memory_order_release);
                return;
            }
        }
    }

    // Mantener FIFO ordenada por replyToSeq entre CMDs y respuestas (incluyendo default/empty).
    if (q.count >= kPeerReplyCap) {
        if (isEmptyDefault) {
            // Cola llena: no desplazar datos reales con un keepalive vacio.
            return;
        }
        // Intentar descartar primero el keepalive vacio mas antiguo.
        size_t evictPos = kPeerReplyCap;
        for (size_t i = 0; i < q.count; ++i) {
            const size_t idx = (q.head + i) & (kPeerReplyCap - 1);
            if (q.slots[idx].isEmptyDefault) {
                evictPos = i;
                break;
            }
        }
        if (evictPos < q.count) {
            for (size_t i = evictPos; i + 1 < q.count; ++i) {
                const size_t dst = (q.head + i) & (kPeerReplyCap - 1);
                const size_t src = (q.head + i + 1) & (kPeerReplyCap - 1);
                q.slots[dst] = q.slots[src];
            }
            q.tail = (q.tail + kPeerReplyCap - 1) & (kPeerReplyCap - 1);
            --q.count;
        } else {
            q.head = (q.head + 1) & (kPeerReplyCap - 1);
            --q.count;
            droppedPackets_.fetch_add(1, std::memory_order_relaxed);
        }
    }
    q.slots[q.tail] = slot;
    q.tail = (q.tail + 1) & (kPeerReplyCap - 1);
    ++q.count;
    replyReadyMask_.fetch_or(bit, std::memory_order_release);
}

void LanMultiplayer::SendCtrlMpStateLocked() {
    if (!inSession_ || myId_ < 0 || myId_ >= kMaxPlayers || isHost_) return;
    CtrlMpStateWire st{};
    st.hdr.magic = kCtrlMagic;
    st.hdr.version = kProtocolVersion;
    st.hdr.sessionId = sessionId_;
    st.hdr.cmd = kCtrlMpState;
    st.hdr.senderId = static_cast<uint8_t>(myId_);
    st.hdr.payloadLen = sizeof(st) - sizeof(CtrlHeaderWire);
    st.wifiActive = wifiActive_ ? 1 : 0;
    st.mode = static_cast<uint8_t>(localMode_);
    std::memcpy(st.mac, localMac_, 6);
    std::memcpy(st.gameCode, localGameCode_, 4);
    SendCtrlToHostLocked(reinterpret_cast<const uint8_t*>(&st), sizeof(st));
}

void LanMultiplayer::OnFrameStart(int64_t estimatedCpuWorkNs) noexcept {
    if (!IsSessionActiveFast()) return;
    frameMpWaitNs_.store(0, std::memory_order_relaxed);
    frameWaitBudgetUsedNs_ = 0;
    const int64_t workNs = std::max<int64_t>(0, estimatedCpuWorkNs);
    const int64_t headroom = kFrameNs - workNs - kHeadroomMarginNs;
    frameHeadroomNs_.store(
        std::clamp<int64_t>(headroom, kMinReplyBudgetNs, kMaxReplyBudgetNs),
        std::memory_order_relaxed);
}

int64_t LanMultiplayer::ConsumeFrameWaitNs() noexcept {
    if (!IsSessionActiveFast()) return 0;
    return frameMpWaitNs_.exchange(0, std::memory_order_relaxed);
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

void LanMultiplayer::SetNetworkInfo(
    const std::string& localIp, const std::string& broadcastIp, int64_t networkHandle
) {
#if !defined(_WIN32)
    std::lock_guard<std::mutex> lk(stateMutex_);
    uint32_t newLocal = 0;
    if (!localIp.empty()) {
        ParseIpv4(localIp, newLocal);
    }
    uint32_t newBroadcast = htonl(INADDR_BROADCAST);
    if (!broadcastIp.empty()) {
        uint32_t parsed = 0;
        if (ParseIpv4(broadcastIp, parsed)) {
            newBroadcast = parsed;
        }
    }
    const bool localChanged = (newLocal != localIpNet_);
    const bool bcastChanged = (newBroadcast != broadcastIpNet_);
    const bool handleChanged = (networkHandle != networkHandle_);

    localIpNet_ = newLocal;
    broadcastIpNet_ = newBroadcast;
    networkHandle_ = networkHandle;

    if (handleChanged) {
        if (gameFd_ >= 0) BindSocketToNetworkLocked(gameFd_, networkHandle_);
        if (discoveryFd_ >= 0) BindSocketToNetworkLocked(discoveryFd_, networkHandle_);
    }
    if ((localChanged || handleChanged) && discoveryFd_ >= 0) {
        UpdateDiscoveryMulticastLocked();
    }
    if (localChanged || bcastChanged || handleChanged) {
        LogMp("SetNetworkInfo local=%s bcast=%s handle=%lld",
              newLocal ? IpToString(newLocal).c_str() : "none",
              IpToString(newBroadcast).c_str(),
              static_cast<long long>(networkHandle));
    }
#else
    (void)localIp; (void)broadcastIp; (void)networkHandle;
#endif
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
                SendCtrlMpStateLocked();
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
            joinedMulticastIfNet_ = 0;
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
    isHostFast_.store(true, std::memory_order_release);
    hostLostFast_.store(false, std::memory_order_release);
    wifiActiveFast_.store(false, std::memory_order_release);
    myIdFast_.store(0, std::memory_order_release);
    recvTimeoutMsFast_.store(clampedTimeout, std::memory_order_release);
    lastHostId_ = -1;
    lastError_ = static_cast<int>(MpError::kNone);
    txPackets_.store(0, std::memory_order_relaxed);
    rxPackets_.store(0, std::memory_order_relaxed);
    droppedPackets_.store(0, std::memory_order_relaxed);
    txPktSeq_.store(1, std::memory_order_relaxed);
    txCmdAckSeq_.store(1, std::memory_order_relaxed);
    txReplySeq_.store(1, std::memory_order_relaxed);

    peers_.fill(PeerSlot{});
    PeerSlot& self = peers_[0];
    self.used = true;
    self.id = 0;
    self.mode = localMode_;
    self.rttMs = 0;
    self.jitterMs = 0;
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

    PublishRoutesLocked();
    s_sessionActiveFast_.store(true, std::memory_order_release);
    EnsureRxThreadLocked();
    LogMp("HostRoom started port=%d max=%d mode=%d timeout=%dms local=%s bcast=%s handle=%lld sid=0x%08X",
          clampedPort, clampedMax, clampedMode, clampedTimeout,
          localIpNet_ ? IpToString(localIpNet_).c_str() : "any",
          IpToString(broadcastIpNet_).c_str(),
          static_cast<long long>(networkHandle_), sessionId_);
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
        isHostFast_.store(false, std::memory_order_release);
        hostLostFast_.store(false, std::memory_order_release);
        wifiActiveFast_.store(false, std::memory_order_release);
        myIdFast_.store(-1, std::memory_order_release);
        recvTimeoutMsFast_.store(clampedTimeout, std::memory_order_release);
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
        txPktSeq_.store(1, std::memory_order_relaxed);
        txCmdAckSeq_.store(1, std::memory_order_relaxed);
        txReplySeq_.store(1, std::memory_order_relaxed);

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

        LogMp("JoinRoom connecting host=%s:%d mode=%d timeout=%dms local=%s handle=%lld",
              hostIp.c_str(), clampedPort, clampedMode, clampedTimeout,
              localIpNet_ ? IpToString(localIpNet_).c_str() : "any",
              static_cast<long long>(networkHandle_));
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
    txFdFast_.store(-1, std::memory_order_release);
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
        isHostFast_.store(false, std::memory_order_release);
        hostLostFast_.store(false, std::memory_order_release);
        wifiActiveFast_.store(false, std::memory_order_release);
        myIdFast_.store(-1, std::memory_order_release);
        connectedMask_.store(0, std::memory_order_release);
        peers_.fill(PeerSlot{});
        linkAcc_.fill(LinkAcc{});
        CloseSocket(gameFd_);
        PublishRoutesLocked();
        if (!discovering_) {
            CloseSocket(discoveryFd_);
            joinedMulticastIfNet_ = 0;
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
    if (multicastIpNet_ != 0) {
        sendTo(multicastIpNet_);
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
        dst.jitterMs = static_cast<int16_t>(std::clamp(peers_[i].jitterMs, -1, 32000));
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
                LogMp("PeerTimeout evicting id=%d ip=%s idle=%llums",
                      i, IpToString(peers_[i].ipNet).c_str(),
                      static_cast<unsigned long long>(nowMs - peers_[i].lastSeenMs));
                peers_[i] = PeerSlot{};
                ClearPeerReplyQueue(i);
                changed = true;
            }
        }
        if (changed) {
            BroadcastPlayerListLocked(nowMs);
        }
    } else if (inSession_ && myId_ >= 0 && (nowMs - lastHostSeenMs_) > kPeerTimeoutMs) {
        if (!hostLost_) {
            LogMp("HostLost timeout idle=%llums",
                  static_cast<unsigned long long>(nowMs - lastHostSeenMs_));
        }
        hostLost_ = true;
        hostLostFast_.store(true, std::memory_order_release);
        lastError_ = static_cast<int>(MpError::kHostDisconnected);
        connectedMask_.store(0, std::memory_order_release);
        regCv_.notify_all();
        replyCv_.notify_all();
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

            const bool wasUsed = peers_[slot].used;
            PeerSlot& p = peers_[slot];
            if (!wasUsed) {
                p = PeerSlot{};
                ClearPeerReplyQueue(slot);
            }
            p.used = true;
            p.id = slot;
            p.ipNet = srcIpNet;
            p.portHost = srcPortHost;
            p.mode = std::clamp(static_cast<int>(req.mode), 0, 2);
            p.lastSeenMs = nowMs;
            std::memcpy(p.mac, req.mac, 6);
            CopySafeString(p.name, sizeof(p.name), req.name);
            CopyGameCode(p.gameCode, req.gameCode);

            if (!wasUsed) {
                LogMp("JoinReq accepted id=%d ip=%s:%u name=%s mac=%s code=%s",
                      slot, IpToString(srcIpNet).c_str(), static_cast<unsigned>(srcPortHost),
                      p.name, MacToString(p.mac).c_str(), GameCodeToString(req.gameCode).c_str());
            }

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
            myIdFast_.store(myId_, std::memory_order_release);
            hostLostFast_.store(false, std::memory_order_release);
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
            LogMp("JoinAccept id=%d sid=0x%08X host=%s max=%d",
                  myId_, sessionId_, peers_[0].name, maxPlayers_);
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
            LogMp("JoinReject reason=%d", static_cast<int>(joinResult_));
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
            const uint32_t savedHostPingSeq = peers_[0].lastPingSeq;
            const uint64_t savedHostPingSentMs = peers_[0].lastPingSentMs;
            const int savedHostRttMs = peers_[0].rttMs;
            const int savedHostJitterMs = peers_[0].jitterMs;
            const int savedHostLastRttSampleMs = peers_[0].lastRttSampleMs;
            std::array<SeqDeduper, kMaxPlayers> savedPktDedup{};
            std::array<SeqDeduper, kMaxPlayers> savedCmdAckDedup{};
            std::array<SeqDeduper, kMaxPlayers> savedReplyDedup{};
            std::array<uint64_t, kMaxPlayers> savedExplicitOff{};
            std::array<uint64_t, kMaxPlayers> savedLastDataSeen{};
            std::array<bool, kMaxPlayers> savedWifiActive{};
            for (int i = 0; i < kMaxPlayers; ++i) {
                savedPktDedup[i] = peers_[i].pktDedup;
                savedCmdAckDedup[i] = peers_[i].cmdAckDedup;
                savedReplyDedup[i] = peers_[i].replyDedup;
                savedExplicitOff[i] = peers_[i].lastExplicitWifiOffMs;
                savedLastDataSeen[i] = peers_[i].lastDataSeenMs;
                savedWifiActive[i] = peers_[i].wifiActive;
            }
            peers_.fill(PeerSlot{});
            for (int i = 0; i < list.count; ++i) {
                const CtrlPeerWire& src = list.peers[i];
                if (src.id >= kMaxPlayers) continue;
                PeerSlot& dst = peers_[src.id];
                dst.used = true;
                dst.id = src.id;
                if (src.id == myId_) {
                    dst.wifiActive = wifiActive_;
                } else {
                    const bool remoteWifi = (src.flags & 2) != 0;
                    const bool recentlyActiveData = savedWifiActive[src.id] &&
                        savedLastDataSeen[src.id] != 0 &&
                        nowMs >= savedLastDataSeen[src.id] &&
                        (nowMs - savedLastDataSeen[src.id]) <= 1500;
                    dst.wifiActive = remoteWifi || recentlyActiveData;
                }
                dst.mode = src.mode;
                dst.ipNet = (src.id == 0) ? hostIpNet_ : src.ipNet;
                dst.portHost = (src.id == 0) ? hostPortHost_ : src.portHost;
                dst.rttMs = src.rttMs;
                dst.jitterMs = src.jitterMs;
                dst.lastSeenMs = nowMs;
                dst.pktDedup = savedPktDedup[src.id];
                dst.cmdAckDedup = savedCmdAckDedup[src.id];
                dst.replyDedup = savedReplyDedup[src.id];
                dst.lastExplicitWifiOffMs = savedExplicitOff[src.id];
                dst.lastDataSeenMs = savedLastDataSeen[src.id];
                std::memcpy(dst.mac, src.mac, 6);
                CopySafeString(dst.name, sizeof(dst.name), src.name);
                CopyGameCode(dst.gameCode, src.gameCode);
            }
            if (peers_[0].used) {
                peers_[0].lastPingSeq = savedHostPingSeq;
                peers_[0].lastPingSentMs = savedHostPingSentMs;
                peers_[0].lastRttSampleMs = savedHostLastRttSampleMs;
                // Preservar siempre la medicion local cliente->host (el host reporta su propio rtt=0).
                if (savedHostRttMs >= 0) {
                    peers_[0].rttMs = savedHostRttMs;
                }
                if (savedHostJitterMs >= 0) {
                    peers_[0].jitterMs = savedHostJitterMs;
                }
            }
            uint16_t recomputedMask = 0;
            for (int i = 0; i < kMaxPlayers; ++i) {
                if (peers_[i].used && peers_[i].wifiActive) {
                    recomputedMask |= static_cast<uint16_t>(1u << i);
                }
            }
            connectedMask_.store(recomputedMask, std::memory_order_release);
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
                    const int sample = static_cast<int>(std::min<uint64_t>(rtt, 9999));
                    if (p.lastRttSampleMs >= 0) {
                        const int delta = std::abs(sample - p.lastRttSampleMs);
                        p.jitterMs = (p.jitterMs < 0)
                            ? delta
                            : (p.jitterMs * 3 + delta + 2) / 4;
                    } else if (p.jitterMs < 0) {
                        p.jitterMs = 0;
                    }
                    p.lastRttSampleMs = sample;
                    p.rttMs = sample;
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
                    LogMp("PeerLeave id=%d name=%s", hdr.senderId, peers_[hdr.senderId].name);
                    peers_[hdr.senderId] = PeerSlot{};
                    ClearPeerReplyQueue(hdr.senderId);
                    BroadcastPlayerListLocked(nowMs);
                    SendDiscoveryBeaconLocked(nowMs);
                }
            } else if (hdr.senderId == 0) {
                LogMp("HostLeave received");
                hostLost_ = true;
                hostLostFast_.store(true, std::memory_order_release);
                lastError_ = static_cast<int>(MpError::kHostDisconnected);
                connectedMask_.store(0, std::memory_order_release);
                replyCv_.notify_all();
            }
            break;
        }
        case kCtrlMpState: {
            if (!inSession_ || hdr.sessionId != sessionId_ || len < static_cast<int>(sizeof(CtrlMpStateWire))) return;
            CtrlMpStateWire st{};
            std::memcpy(&st, buf, sizeof(st));
            if (hdr.senderId < kMaxPlayers && peers_[hdr.senderId].used) {
                PeerSlot& p = peers_[hdr.senderId];
                const bool prevWifi = p.wifiActive;
                const bool newWifi = (st.wifiActive != 0);
                p.wifiActive = newWifi;
                p.mode = std::clamp(static_cast<int>(st.mode), 0, 2);
                std::memcpy(p.mac, st.mac, 6);
                CopyGameCode(p.gameCode, st.gameCode);
                p.lastSeenMs = nowMs;
                if (prevWifi != newWifi) {
                    ClearPeerReplyQueue(hdr.senderId);
                    p.replyDedup.Reset();
                    if (!newWifi) {
                        p.lastExplicitWifiOffMs = nowMs;
                    } else {
                        p.lastExplicitWifiOffMs = 0;
                    }
                    LogMp("MpState id=%d wifi=%d->%d mode=%d code=%s",
                          hdr.senderId, prevWifi ? 1 : 0, newWifi ? 1 : 0,
                          p.mode, GameCodeToString(st.gameCode).c_str());
                }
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
    const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs,
    bool& outNotifyReg, bool& outNotifyReply
) {
    if (!inSession_ || len < static_cast<int>(sizeof(MpDataHeaderWire))) return;
    MpDataHeaderWire hdr{};
    std::memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != kMpMagic || hdr.sessionId != sessionId_) return;
    if (hdr.senderId >= kMaxPlayers || static_cast<int>(hdr.senderId) == myId_) return;
    PeerSlot& sender = peers_[hdr.senderId];
    if (!sender.used) return;
    // Validar IP:puerto real del emisor para evitar inyeccion/cruce en LAN o Hotspot compartido.
    if (sender.ipNet != 0 && (sender.ipNet != srcIpNet || sender.portHost != srcPortHost)) {
        return;
    }

    if (hdr.senderId == 0) {
        lastHostSeenMs_ = nowMs;
    }
    if (lastDataRxMs_ != 0 && nowMs >= lastDataRxMs_) {
        const uint64_t gap = nowMs - lastDataRxMs_;
        const uint32_t gap32 = static_cast<uint32_t>(std::min<uint64_t>(gap, 99999u));
        uint32_t prevGap = statRxGapMaxMs_.load(std::memory_order_relaxed);
        while (gap32 > prevGap &&
               !statRxGapMaxMs_.compare_exchange_weak(prevGap, gap32, std::memory_order_relaxed)) {}
    }
    lastDataRxMs_ = nowMs;

    sender.lastSeenMs = nowMs;
    // Deduplicar paquetes UDP repetidos (frecuentes en Wi-Fi) para no desfasar la cola FIFO.
    bool accepted = true;
    if (hdr.seq != 0) {
        if (hdr.type == 2) {
            accepted = sender.replyDedup.Accept(hdr.seq);
        } else if (hdr.type == 1 || hdr.type == 3) {
            accepted = sender.cmdAckDedup.Accept(hdr.seq);
        } else {
            accepted = sender.pktDedup.Accept(hdr.seq);
        }
    }
    if (!accepted) {
        statDupDropped_.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const bool explicitOffGuardActive = sender.lastExplicitWifiOffMs != 0 &&
        (nowMs - sender.lastExplicitWifiOffMs) <= kExplicitWifiOffGuardMs;
    if (!sender.wifiActive && !explicitOffGuardActive) {
        sender.wifiActive = true;
        uint16_t mask = connectedMask_.load(std::memory_order_acquire);
        mask |= static_cast<uint16_t>(1u << hdr.senderId);
        connectedMask_.store(mask, std::memory_order_release);
    } else if (!sender.wifiActive && explicitOffGuardActive) {
        // Paquete retrasado despues de un MP_End() explicito: ignorarlo.
        return;
    }
    sender.lastDataSeenMs = nowMs;

    const int payloadOffset = static_cast<int>(sizeof(MpDataHeaderWire));
    const int avail = len - payloadOffset;
    if (hdr.len > avail) return;

    if (hdr.type == 2) {
        // Respuesta de cliente MP (AID 1..15 o 0 para respuesta vacia)
        if (hdr.len > kMaxReplySize || hdr.aid > 15) return;
        const uint32_t expectedSeq = currentCmdSeq_.load(std::memory_order_acquire);
        if (expectedSeq != 0 && hdr.replyToSeq != 0 &&
            static_cast<int32_t>(hdr.replyToSeq - expectedSeq) < 0) {
            statLateReplyDropped_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        const bool isEmptyDef = IsEmptyDefaultReply(buf + payloadOffset, hdr.len);
        {
            std::lock_guard<std::mutex> qlk(replyMutex_);
            ReplyPacketSlot slot{};
            slot.timestamp = hdr.timestamp;
            slot.recvMs = nowMs;
            slot.recvNs = NowNs();
            slot.senderId = hdr.senderId;
            slot.replyToSeq = hdr.replyToSeq;
            slot.aid = hdr.aid;
            slot.len = hdr.len;
            slot.isEmptyDefault = isEmptyDef;
            if (hdr.len > 0) {
                std::memcpy(slot.data, buf + payloadOffset, hdr.len);
            }
            EnqueueReplyLocked(slot, isEmptyDef);
        }
        if (hdr.len == 0) {
            statReplyBlankRx_.fetch_add(1, std::memory_order_relaxed);
        } else if (isEmptyDef) {
            statReplyEmptyRx_.fetch_add(1, std::memory_order_relaxed);
        } else {
            statReplyRealRx_.fetch_add(1, std::memory_order_relaxed);
        }
        anyReplySeenSinceTimeout_.store(true, std::memory_order_release);
        peerReplyCtr_[hdr.senderId].fetch_add(1, std::memory_order_relaxed);
        rxPackets_.fetch_add(1, std::memory_order_relaxed);
        outNotifyReply = true;
    } else if (hdr.type <= 3) {
        if (hdr.len > kMaxFrameSize) return;
        if (hdr.type == 1) {
            lastHostId_ = hdr.senderId;
            txHostIdFast_.store(hdr.senderId, std::memory_order_release);
            isDsClientFast_.store(true, std::memory_order_release);
        }
        {
            std::lock_guard<std::mutex> qlk(regMutex_);
            if (regCount_ >= kRegularRingCap) {
                if (regRing_[regHead_].type == 1 && regPendingCmdCount_ > 0) {
                    --regPendingCmdCount_;
                }
                regHead_ = (regHead_ + 1) & (kRegularRingCap - 1);
                --regCount_;
                droppedPackets_.fetch_add(1, std::memory_order_relaxed);
            }
            RegularPacketSlot& slot = regRing_[regTail_];
            slot.timestamp = hdr.timestamp;
            slot.recvMs = nowMs;
            slot.type = hdr.type;
            slot.senderId = hdr.senderId;
            slot.cmdSeq = hdr.seq;
            slot.len = hdr.len;
            if (hdr.len > 0) {
                std::memcpy(slot.data, buf + payloadOffset, hdr.len);
            }
            regTail_ = (regTail_ + 1) & (kRegularRingCap - 1);
            ++regCount_;
            if (hdr.type == 1) {
                ++regPendingCmdCount_;
            }
            regCountFast_.store(regCount_, std::memory_order_release);
        }
        rxPackets_.fetch_add(1, std::memory_order_relaxed);
        outNotifyReg = true;
    }
}

void LanMultiplayer::HandleGameDatagramLocked(
    const uint8_t* buf, int len, uint32_t srcIpNet, uint16_t srcPortHost, uint64_t nowMs,
    bool& outNotifyReg, bool& outNotifyReply
) {
    if (len < 4) return;
    uint32_t magic = 0;
    std::memcpy(&magic, buf, 4);
    if (magic == kMpMagic) {
        HandleMpDataDatagramLocked(buf, len, srcIpNet, srcPortHost, nowMs,
                                   outNotifyReg, outNotifyReply);
    } else if (magic == kCtrlMagic) {
        HandleControlDatagramLocked(buf, len, srcIpNet, srcPortHost, nowMs);
    }
}

void LanMultiplayer::RxLoop() {
#if !defined(_WIN32)
#ifdef __ANDROID__
    ::pthread_setname_np(::pthread_self(), "penguinds-mp");
    // Prioridad ligeramente elevada (debajo de penguinds-emu) para minimizar jitter de red.
    if (::setpriority(PRIO_PROCESS, 0, -4) != 0) {
        LogMp("RxLoop: setpriority(-4) rechazado errno=%d (se mantiene prioridad normal)", errno);
    }
#endif
    uint8_t rxBuf[2304];
    uint64_t lastMaintenanceMs = 0;
    uint64_t lastStatsLogMs = 0;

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

        const int pr = ::poll(fds, nfds, 20);
        const uint64_t nowMs = NowMs();
        bool notifyReg = false;
        bool notifyReply = false;

        if (pr > 0) {
            for (nfds_t i = 0; i < nfds; ++i) {
                if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    continue;
                }
                if (!(fds[i].revents & POLLIN)) continue;
                const bool isDisc = (fds[i].fd == dFd);
                // Limita la contencion del hilo de emulacion a un datagrama cada vez.
                for (int burst = 0; burst < 8; ++burst) {
                    std::lock_guard<std::mutex> lk(stateMutex_);
                    const int currentFd = isDisc ? discoveryFd_ : gameFd_;
                    if (currentFd != fds[i].fd) break;
                    struct sockaddr_in src{};
                    socklen_t srclen = sizeof(src);
                    const ssize_t n = ::recvfrom(
                        fds[i].fd, rxBuf, sizeof(rxBuf), 0,
                        reinterpret_cast<struct sockaddr*>(&src), &srclen);
                    if (n <= 0) break;

                    if (isDisc) {
                        HandleDiscoveryDatagramLocked(
                            rxBuf, static_cast<int>(n), src.sin_addr.s_addr, nowMs);
                    } else {
                        HandleGameDatagramLocked(
                            rxBuf, static_cast<int>(n), src.sin_addr.s_addr,
                            ntohs(src.sin_port), nowMs, notifyReg, notifyReply);
                        PublishRoutesLocked();
                    }
                }
            }
        }

        // Notificar fuera de stateMutex_ y una sola vez por rafaga.
        if (notifyReg) {
            regCv_.notify_one();
        }
        if (notifyReply) {
            replyCv_.notify_one();
        }

        if (pr == 0 || (nowMs - lastMaintenanceMs) >= kMaintenanceIntervalMs) {
            lastMaintenanceMs = nowMs;
            bool logStats = false;
            bool hostLog = false;
            int myIdLog = -1;
            uint16_t maskLog = 0;
            uint64_t txPacketsLog = 0;
            uint64_t rxPacketsLog = 0;
            uint64_t droppedLog = 0;
            uint64_t qHit = 0, wHit = 0, partial = 0, timeout = 0;
            uint64_t exactHit = 0, blankMis = 0, lateDrop = 0, dupDrop = 0, emptySkip = 0;
            uint64_t realRx = 0, emptyRx = 0, blankRx = 0;
            uint32_t gapMax = 0, maxWaitUs = 0;
            double avgWaitMs = 0.0;
            uint64_t txPkt = 0, txCmd = 0, txAck = 0, txRep = 0, sendFail = 0;
            int lastErr = 0;
            int peerRtt = -1;
            int peerJit = -1;
            int rssiMin = 255;
            int lossMax = 0;
            int missMax = 0;
            uint64_t coldProbeCount = 0;
            uint64_t budgetClipCount = 0;
            int64_t lastBudgetNs = 0;
            {
                std::lock_guard<std::mutex> lk(stateMutex_);
                const uint64_t beaconInterval = wifiActive_
                    ? kBeaconIntervalActiveMs
                    : kBeaconIntervalMs;
                if (isHost_ && inSession_ && (nowMs - lastBeaconSentMs_) >= beaconInterval) {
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
                        // Reenviar estado Wi-Fi DS por si el datagrama inicial de Begin()/End() se perdio.
                        if (wifiActive_) {
                            SendCtrlMpStateLocked();
                        }
                    }
                }
                if (isHost_ && inSession_ && (nowMs - lastPlayerListMs_) >= 2000) {
                    BroadcastPlayerListLocked(nowMs);
                }
                if (inSession_ && wifiActive_ && (nowMs - lastStatsLogMs) >= kStatsLogIntervalMs) {
                    lastStatsLogMs = nowMs;
                    logStats = true;
                    hostLog = isHost_;
                    myIdLog = myId_;
                    maskLog = connectedMask_.load(std::memory_order_relaxed);
                    txPacketsLog = txPackets_.load(std::memory_order_relaxed);
                    rxPacketsLog = rxPackets_.load(std::memory_order_relaxed);
                    droppedLog = droppedPackets_.load(std::memory_order_relaxed);
                    qHit = statReplyQueueHit_.exchange(0, std::memory_order_relaxed);
                    wHit = statReplyWaitHit_.exchange(0, std::memory_order_relaxed);
                    partial = statReplyPartial_.exchange(0, std::memory_order_relaxed);
                    timeout = statReplyTimeout_.exchange(0, std::memory_order_relaxed);
                    realRx = statReplyRealRx_.exchange(0, std::memory_order_relaxed);
                    emptyRx = statReplyEmptyRx_.exchange(0, std::memory_order_relaxed);
                    blankRx = statReplyBlankRx_.exchange(0, std::memory_order_relaxed);
                    exactHit = statReplyExactHit_.exchange(0, std::memory_order_relaxed);
                    blankMis = statReplyBlankMismatch_.exchange(0, std::memory_order_relaxed);
                    lateDrop = statLateReplyDropped_.exchange(0, std::memory_order_relaxed);
                    dupDrop = statDupDropped_.exchange(0, std::memory_order_relaxed);
                    emptySkip = statEmptySkipped_.exchange(0, std::memory_order_relaxed);
                    gapMax = statRxGapMaxMs_.exchange(0, std::memory_order_relaxed);
                    const uint64_t totalWaitUs = statReplyWaitTotalUs_.exchange(0, std::memory_order_relaxed);
                    maxWaitUs = statReplyWaitMaxUs_.exchange(0, std::memory_order_relaxed);
                    txPkt = statTxPkt_.exchange(0, std::memory_order_relaxed);
                    txCmd = statTxCmd_.exchange(0, std::memory_order_relaxed);
                    txAck = statTxAck_.exchange(0, std::memory_order_relaxed);
                    txRep = statTxReply_.exchange(0, std::memory_order_relaxed);
                    sendFail = statSendFail_.exchange(0, std::memory_order_relaxed);
                    lastErr = statLastSendErrno_.exchange(0, std::memory_order_relaxed);
                    const uint64_t totalCalls = qHit + wHit + partial + timeout;
                    avgWaitMs = totalCalls > 0
                        ? (static_cast<double>(totalWaitUs) / static_cast<double>(totalCalls)) / 1000.0
                        : 0.0;
                    for (int i = 0; i < kMaxPlayers; ++i) {
                        if (peers_[i].used && i != myId_) {
                            if (peers_[i].rttMs > peerRtt) peerRtt = peers_[i].rttMs;
                            if (peers_[i].jitterMs > peerJit) peerJit = peers_[i].jitterMs;
                            rssiMin = std::min<int>(
                                rssiMin, peerRssi_[i].load(std::memory_order_relaxed));
                            lossMax = std::max(lossMax, linkAcc_[i].lossPermille);
                            missMax = std::max<int>(
                                missMax, peerMissPermille_[i].load(std::memory_order_relaxed));
                        }
                    }
                    coldProbeCount = statColdProbe_.load(std::memory_order_relaxed);
                    budgetClipCount = statBudgetClip_.load(std::memory_order_relaxed);
                    lastBudgetNs = statLastBudgetNs_.load(std::memory_order_relaxed);
                }
                CleanupStalePeersLocked(nowMs);
                if (inSession_ && (nowMs - lastLinkUpdateMs_) >= kLinkUpdateIntervalMs) {
                    lastLinkUpdateMs_ = nowMs;
                    UpdateLinkQualityLocked(nowMs);
                }
                PublishRoutesLocked();
            }
            // LogMp puede bloquear en logd; siempre fuera de stateMutex_.
            if (logStats) {
                LogMp("MPStats | role=%s ds=%s id=%d mask=0x%04X tx=%llu(p=%llu c=%llu a=%llu r=%llu fail=%llu e=%d) rx=%llu drop=%llu dup=%llu skip=%llu gapMax=%ums rtt=%dms jit=%dms | replies qHit=%llu wHit=%llu partial=%llu miss=%llu exact=%llu bMis=%llu late=%llu real=%llu empty=%llu blank=%llu avg=%.2fms max=%.2fms",
                      hostLog ? "host" : "client",
                      isDsClientFast_.load(std::memory_order_relaxed) ? "cli" : "host",
                      myIdLog,
                      static_cast<unsigned>(maskLog),
                      static_cast<unsigned long long>(txPacketsLog),
                      static_cast<unsigned long long>(txPkt),
                      static_cast<unsigned long long>(txCmd),
                      static_cast<unsigned long long>(txAck),
                      static_cast<unsigned long long>(txRep),
                      static_cast<unsigned long long>(sendFail),
                      lastErr,
                      static_cast<unsigned long long>(rxPacketsLog),
                      static_cast<unsigned long long>(droppedLog),
                      static_cast<unsigned long long>(dupDrop),
                      static_cast<unsigned long long>(emptySkip),
                      gapMax,
                      peerRtt,
                      peerJit,
                      static_cast<unsigned long long>(qHit),
                      static_cast<unsigned long long>(wHit),
                      static_cast<unsigned long long>(partial),
                      static_cast<unsigned long long>(timeout),
                      static_cast<unsigned long long>(exactHit),
                      static_cast<unsigned long long>(blankMis),
                      static_cast<unsigned long long>(lateDrop),
                      static_cast<unsigned long long>(realRx),
                      static_cast<unsigned long long>(emptyRx),
                      static_cast<unsigned long long>(blankRx),
                      avgWaitMs,
                      static_cast<double>(maxWaitUs) / 1000.0);
                LogMp("MPLink | rssiMin=0x%02X lossMax=%d.%d%% replyMissMax=%d.%d%% budget=%.1fms clip=%llu coldProbe=%llu mode=%s",
                      rssiMin == 255 ? kRssiIdeal : rssiMin,
                      lossMax / 10, lossMax % 10, missMax / 10, missMax % 10,
                      static_cast<double>(lastBudgetNs) / 1e6,
                      static_cast<unsigned long long>(budgetClipCount),
                      static_cast<unsigned long long>(coldProbeCount),
                      rssiMode_.load(std::memory_order_relaxed) ? "dyn" : "fixed");
            }
        }
    }
#endif
}

// --- Hooks de melonDS::Platform::MP_* ---

void LanMultiplayer::Begin() {
    if (!IsSessionActiveFast()) return;
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (!inSession_ || myId_ < 0 || myId_ >= kMaxPlayers) return;
    wifiActive_ = true;
    wifiActiveFast_.store(true, std::memory_order_release);
    peers_[myId_].wifiActive = true;
    ResetQueuesLocked();
    LoadDebugPropsLocked();
    uint16_t mask = connectedMask_.load(std::memory_order_acquire);
    mask |= static_cast<uint16_t>(1u << myId_);
    connectedMask_.store(mask, std::memory_order_release);
    PublishRoutesLocked();
    LogMp("Begin role=%s id=%d mask=0x%04X", isHost_ ? "host" : "client", myId_, static_cast<unsigned>(mask));

    if (isHost_) {
        BroadcastPlayerListLocked(NowMs());
        SendDiscoveryBeaconLocked(NowMs());
    } else {
        SendCtrlMpStateLocked();
    }
}

void LanMultiplayer::End() {
    if (!IsSessionActiveFast()) return;
    std::lock_guard<std::mutex> lk(stateMutex_);
    if (!inSession_ || myId_ < 0 || myId_ >= kMaxPlayers) return;
    wifiActive_ = false;
    wifiActiveFast_.store(false, std::memory_order_release);
    peers_[myId_].wifiActive = false;
    ResetQueuesLocked();
    uint16_t mask = connectedMask_.load(std::memory_order_acquire);
    mask &= static_cast<uint16_t>(~(1u << myId_));
    connectedMask_.store(mask, std::memory_order_release);
    PublishRoutesLocked();
    LogMp("End role=%s id=%d mask=0x%04X", isHost_ ? "host" : "client", myId_, static_cast<unsigned>(mask));

    if (isHost_) {
        BroadcastPlayerListLocked(NowMs());
        SendDiscoveryBeaconLocked(NowMs());
    } else {
        SendCtrlMpStateLocked();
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

    // Ruta TX lock-free: el hilo de emulacion NUNCA toma stateMutex_ para enviar. Asi una rafaga de RX o
    // una llamada JNI que tenga el lock ya no puede detener RunFrame() (inversion de prioridad).
    fd = txFdFast_.load(std::memory_order_acquire);
    sid = txSidFast_.load(std::memory_order_acquire);
    myId = myIdFast_.load(std::memory_order_acquire);
    if (fd < 0 || sid == 0 || myId < 0 || myId >= kMaxPlayers) return;
    {
        const auto decode = [](uint64_t r) {
            return Dest{static_cast<uint32_t>(r >> 32), static_cast<uint16_t>((r >> 16) & 0xFFFFu)};
        };
        if (type == 2) {
            int target = txHostIdFast_.load(std::memory_order_acquire);
            if (target < 0 || target >= kMaxPlayers) target = 0;
            const uint64_t r = routes_[target].load(std::memory_order_acquire);
            if (target != myId && (r & kRouteUsed)) {
                dests[destCount++] = decode(r);
            }
        } else {
            // Para beacons/auth/assoc (type 0) enviar a todos los usados;
            // para CMD/ACK (type 1/3) solo a pares con Wi-Fi DS activo.
            const bool requireWifiActive = (type == 1 || type == 3);
            for (int i = 0; i < kMaxPlayers; ++i) {
                if (i == myId) continue;
                const uint64_t r = routes_[i].load(std::memory_order_acquire);
                if (!(r & kRouteUsed)) continue;
                if (requireWifiActive && !(r & kRouteWifi)) continue;
                dests[destCount++] = decode(r);
            }
        }
    }
    if (destCount == 0) return;

    uint8_t packet[sizeof(MpDataHeaderWire) + kMaxFrameSize];
    MpDataHeaderWire hdr{};
    hdr.magic = kMpMagic;
    hdr.sessionId = sid;
    hdr.senderId = static_cast<uint8_t>(myId);
    hdr.type = static_cast<uint8_t>(type);
    hdr.aid = aid;
    hdr.len = static_cast<uint16_t>(len);
    hdr.flags = 0;
    hdr.replyToSeq = 0;
    if (type == 2) {
        hdr.seq = txReplySeq_.fetch_add(1, std::memory_order_relaxed);
        hdr.replyToSeq = activeRxCmdSeq_.load(std::memory_order_acquire);
    } else if (type == 1 || type == 3) {
        hdr.seq = txCmdAckSeq_.fetch_add(1, std::memory_order_relaxed);
    } else {
        hdr.seq = txPktSeq_.fetch_add(1, std::memory_order_relaxed);
    }
    if (hdr.seq == 0) hdr.seq = 1;
    if (type == 1) {
        // Publicar currentCmdSeq_ antes de sendto() para que RxLoop nunca descarte la respuesta.
        currentCmdSeq_.store(hdr.seq, std::memory_order_release);
        lastCmdSendNs_.store(NowNs(), std::memory_order_release);
    }
    hdr.timestamp = timestamp;
    std::memcpy(packet, &hdr, sizeof(hdr));
    if (len > 0) {
        std::memcpy(packet + sizeof(hdr), data, static_cast<size_t>(len));
    }
    const size_t totalLen = sizeof(hdr) + static_cast<size_t>(len);

    uint64_t sentOk = 0;
    uint64_t sentFail = 0;
    int lastErrno = 0;
    for (size_t i = 0; i < destCount; ++i) {
        struct sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = dests[i].ipNet;
        dst.sin_port = htons(dests[i].portHost);
        if (::sendto(fd, packet, totalLen, 0,
                     reinterpret_cast<const struct sockaddr*>(&dst), sizeof(dst)) >= 0) {
            ++sentOk;
        } else {
            ++sentFail;
            lastErrno = errno;
        }
    }
    if (sentOk > 0) {
        txPackets_.fetch_add(sentOk, std::memory_order_relaxed);
        switch (type) {
            case 0: statTxPkt_.fetch_add(sentOk, std::memory_order_relaxed); break;
            case 1: statTxCmd_.fetch_add(sentOk, std::memory_order_relaxed); break;
            case 2: statTxReply_.fetch_add(sentOk, std::memory_order_relaxed); break;
            case 3: statTxAck_.fetch_add(sentOk, std::memory_order_relaxed); break;
            default: break;
        }
    }
    if (sentFail > 0) {
        droppedPackets_.fetch_add(sentFail, std::memory_order_relaxed);
        statSendFail_.fetch_add(sentFail, std::memory_order_relaxed);
        statLastSendErrno_.store(lastErrno, std::memory_order_relaxed);
    }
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
    // Este dispositivo actua como DS Host; NO limpiar las colas por par para que las
    // respuestas en vuelo de clientes LAN (pipelined 1 CMD) nunca se desperdicien.
    isDsClientFast_.store(false, std::memory_order_release);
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

int LanMultiplayer::PopRegularPacketLocked(uint8_t* data, uint64_t* timestamp, uint64_t nowMs) noexcept {
    while (regCount_ > 0) {
        const RegularPacketSlot& slot = regRing_[regHead_];
        if (slot.type == 1 && regPendingCmdCount_ > 0) {
            --regPendingCmdCount_;
        }
        regHead_ = (regHead_ + 1) & (kRegularRingCap - 1);
        --regCount_;
        if (nowMs > slot.recvMs && (nowMs - slot.recvMs) > kRegularStaleMs) continue;
        if (slot.len == 0) continue;
        if (slot.type == 1) {
            activeRxCmdSeq_.store(slot.cmdSeq, std::memory_order_release);
        }
        if (slot.senderId < static_cast<uint32_t>(kMaxPlayers)) {
            lastRxRssi_.store(peerRssi_[slot.senderId].load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
        }
        std::memcpy(data, slot.data, slot.len);
        if (timestamp) *timestamp = slot.timestamp;
        regCountFast_.store(regCount_, std::memory_order_release);
        return static_cast<int>(slot.len);
    }
    regCountFast_.store(0, std::memory_order_release);
    return 0;
}

int LanMultiplayer::PopRegularPacket(uint8_t* data, uint64_t* timestamp) noexcept {
    // Ruta rapida lock-free cuando la cola esta vacia (~99% de llamadas de CheckRX).
    if (regCountFast_.load(std::memory_order_acquire) == 0) return 0;
    const uint64_t nowMs = NowMs();
    std::lock_guard<std::mutex> lk(regMutex_);
    return PopRegularPacketLocked(data, timestamp, nowMs);
}

int LanMultiplayer::RecvPacket(uint8_t* data, uint64_t* timestamp) {
    if (!IsSessionActiveFast() || !data) return 0;
    return PopRegularPacket(data, timestamp);
}

int LanMultiplayer::RecvHostPacket(uint8_t* data, uint64_t* timestamp) {
    if (!IsSessionActiveFast() || !data) return -1;
    if (hostLostFast_.load(std::memory_order_acquire)) return -1;
    // Polling no bloqueante en USTimer: el CMD se consume desde regRing en el frame actual
    // sin despertar antes el hilo de emulacion ni romper el pacing de 59.8261 Hz.
    return PopRegularPacket(data, timestamp);
}

int64_t LanMultiplayer::ComputeFrameWaitBudgetNs(int baseTimeoutMs) noexcept {
    if (baseTimeoutMs >= kStrictPresetTimeoutMs) {
        statLastBudgetNs_.store(kMaxReplyBudgetNs, std::memory_order_relaxed);
        return kMaxReplyBudgetNs;
    }

    const int64_t headroom = frameHeadroomNs_.load(std::memory_order_relaxed);
    const int64_t lagCap = baseTimeoutMs <= 10 ? kMinLagAllowanceNs
                         : (kMinLagAllowanceNs + kMaxLagAllowanceNs) / 2;
    const int64_t lag = std::max<int64_t>(0, -paceSlackNs_.load(std::memory_order_relaxed));
    const int64_t allowance = std::clamp<int64_t>(lagCap - lag, 0, lagCap);
    const int64_t budget = std::min<int64_t>(headroom + allowance, kMaxReplyBudgetNs);
    statLastBudgetNs_.store(budget, std::memory_order_relaxed);
    return budget;
}

int64_t LanMultiplayer::ComputeReplyWaitNs(
    int baseTimeoutMs, int64_t budgetNs, uint16_t waitMask
) noexcept {
    const int64_t remainingBudgetNs = budgetNs - frameWaitBudgetUsedNs_;
    if (remainingBudgetNs <= 0) return 0;

    const int64_t userTimeoutNs = static_cast<int64_t>(baseTimeoutMs) * kMsToNs;
    int64_t callNs = userTimeoutNs;
    if (frameWaitBudgetUsedNs_ > 0) {
        callNs = std::min<int64_t>(callNs, remainingBudgetNs);
    }
    if (baseTimeoutMs >= kStrictPresetTimeoutMs) return callNs;

    bool anyWarm = false;
    int64_t rtoNs = 0;
    int64_t rtoAny = 0;
    for (int p = 0; p < kMaxPlayers; ++p) {
        if ((waitMask & (1u << p)) == 0) continue;
        const int64_t srtt = peerSrttNs_[p].load(std::memory_order_relaxed);
        const int64_t r = srtt > 0
            ? srtt + 4 * peerRttVarNs_[p].load(std::memory_order_relaxed) + kRtoMarginNs
            : userTimeoutNs;
        rtoAny = std::max(rtoAny, r);
        if (peerMissStreak_[p].load(std::memory_order_relaxed) < kColdPeerMissStreak) {
            anyWarm = true;
            rtoNs = std::max(rtoNs, r);
        }
    }
    if (anyWarm) {
        callNs = std::min<int64_t>(callNs, std::max<int64_t>(rtoNs, kRtoMinNs));
    } else if (waitMask != 0) {
        callNs = std::min<int64_t>(
            callNs, std::clamp<int64_t>(rtoAny, kRtoMinNs, kColdPeerProbeMaxNs));
        statColdProbe_.fetch_add(1, std::memory_order_relaxed);
    }
    return callNs;
}

void LanMultiplayer::UpdateReplyHealth(uint16_t expectedMask, uint16_t seenPeers) noexcept {
    for (int p = 0; p < kMaxPlayers; ++p) {
        const uint16_t bit = static_cast<uint16_t>(1u << p);
        if ((expectedMask & bit) == 0) continue;

        const uint32_t ctr = peerReplyCtr_[p].load(std::memory_order_acquire);
        const bool lateActivity = ctr != peerReplySeenCtr_[p].load(std::memory_order_relaxed);
        peerReplySeenCtr_[p].store(ctr, std::memory_order_relaxed);

        int miss = peerMissPermille_[p].load(std::memory_order_relaxed);
        uint32_t streak = peerMissStreak_[p].load(std::memory_order_relaxed);
        if ((seenPeers & bit) != 0) {
            streak = 0;
            miss -= miss / 8;
        } else {
            if (lateActivity && streak >= kColdPeerMissStreak) streak = 0;
            if (streak < 1000) ++streak;
            miss += (1000 - miss) / 8;
        }
        peerMissStreak_[p].store(streak, std::memory_order_relaxed);
        peerMissPermille_[p].store(
            static_cast<uint16_t>(std::clamp(miss, 0, 1000)), std::memory_order_relaxed);
    }
}

void LanMultiplayer::PublishRoutesLocked() noexcept {
    for (int i = 0; i < kMaxPlayers; ++i) {
        const PeerSlot& peer = peers_[i];
        uint64_t route = 0;
        if (peer.used) {
            route = (static_cast<uint64_t>(peer.ipNet) << 32) |
                (static_cast<uint64_t>(peer.portHost) << 16) |
                kRouteUsed | (peer.wifiActive ? kRouteWifi : 0u);
        }
        routes_[i].store(route, std::memory_order_release);
    }
    txSidFast_.store(inSession_ ? sessionId_ : 0u, std::memory_order_release);
    txFdFast_.store(inSession_ ? gameFd_ : -1, std::memory_order_release);
    if (lastHostId_ >= 0 && lastHostId_ < kMaxPlayers) {
        txHostIdFast_.store(lastHostId_, std::memory_order_release);
    }
}

uint8_t LanMultiplayer::QualityToRssi(int qualityPermille) noexcept {
    const int quality = std::clamp(qualityPermille, 0, 1000);
    return static_cast<uint8_t>(
        kRssiFloor + ((kRssiIdeal - kRssiFloor) * quality) / 1000);
}

void LanMultiplayer::UpdateLinkQualityLocked(uint64_t nowMs) noexcept {
    (void)nowMs;
    for (int i = 0; i < kMaxPlayers; ++i) {
        LinkAcc& acc = linkAcc_[i];
        if (i == myId_ || !peers_[i].used) {
            acc = LinkAcc{};
            peerRssi_[i].store(static_cast<uint8_t>(kRssiIdeal), std::memory_order_relaxed);
            continue;
        }

        const PeerSlot& peer = peers_[i];
        const uint32_t received =
            peer.pktDedup.recvCount + peer.cmdAckDedup.recvCount + peer.replyDedup.recvCount;
        const uint32_t lost =
            peer.pktDedup.lostCount + peer.cmdAckDedup.lostCount + peer.replyDedup.lostCount;
        const uint32_t deltaReceived = received >= acc.snapRecv ? received - acc.snapRecv : received;
        const uint32_t deltaLost = lost >= acc.snapLost ? lost - acc.snapLost : lost;
        acc.snapRecv = received;
        acc.snapLost = lost;
        if (deltaReceived + deltaLost >= 4) {
            const int sample = static_cast<int>(
                (static_cast<uint64_t>(deltaLost) * 1000u) / (deltaReceived + deltaLost));
            acc.lossPermille += (sample - acc.lossPermille) / 3;
        }

        int penalty = 4 * acc.lossPermille;
        penalty += (static_cast<int>(peerMissPermille_[i].load(std::memory_order_relaxed)) * 8) / 10;
        penalty += std::clamp(((std::max(0, peer.rttMs) - 10) * 1000) / 90, 0, 400);
        penalty += std::clamp(((std::max(0, peer.jitterMs) - 5) * 1000) / 60, 0, 300);
        const int target = std::clamp(1000 - penalty, 0, 1000);
        acc.qualityPermille += (target - acc.qualityPermille) / 2;
        peerRssi_[i].store(QualityToRssi(acc.qualityPermille), std::memory_order_relaxed);
    }
}

void LanMultiplayer::LoadDebugPropsLocked() noexcept {
#ifdef __ANDROID__
    char value[PROP_VALUE_MAX] = {0};
    if (::__system_property_get("debug.penguinds.mp_rssi", value) > 0) {
        if (std::strcmp(value, "dyn") == 0) {
            rssiMode_.store(1, std::memory_order_relaxed);
        } else if (std::strcmp(value, "off") == 0) {
            rssiMode_.store(0, std::memory_order_relaxed);
            rssiFixed_.store(kRssiIdeal, std::memory_order_relaxed);
        } else {
            const long parsed = std::strtol(value, nullptr, 0);
            rssiMode_.store(0, std::memory_order_relaxed);
            rssiFixed_.store(
                static_cast<int>(std::clamp<long>(parsed, 0, 255)), std::memory_order_relaxed);
        }
        LogMp("debug.penguinds.mp_rssi=%s -> mode=%s fixed=0x%02X", value,
              rssiMode_.load() ? "dyn" : "fixed",
              static_cast<unsigned>(rssiFixed_.load()));
    }
#endif
}

uint8_t LanMultiplayer::GetRxRssi() const noexcept {
    if (!IsSessionActiveFast()) return static_cast<uint8_t>(kRssiIdeal);
    if (rssiMode_.load(std::memory_order_relaxed) == 0) {
        return static_cast<uint8_t>(rssiFixed_.load(std::memory_order_relaxed));
    }
    return lastRxRssi_.load(std::memory_order_relaxed);
}

uint16_t LanMultiplayer::DrainPeerRepliesLocked(
    uint8_t* data, uint16_t expectedMask, uint16_t aidmask, uint32_t expectedCmdSeq,
    uint16_t& seenPeers, uint64_t nowMs
) noexcept {
    uint16_t ret = 0;
    uint16_t pendingMask = static_cast<uint16_t>(expectedMask & ~seenPeers);
    uint16_t readyMask = replyReadyMask_.load(std::memory_order_relaxed);
    while (pendingMask != 0) {
        int p = 0;
        while ((pendingMask & (1u << p)) == 0) ++p;
        const uint16_t bit = static_cast<uint16_t>(1u << p);
        pendingMask = static_cast<uint16_t>(pendingMask & ~bit);

        PeerReplyQueue& q = peerReplies_[p];
        while (q.count > 0) {
            const ReplyPacketSlot& headSlot = q.slots[q.head];
            if (expectedCmdSeq != 0 && headSlot.replyToSeq != 0) {
                const int32_t diff = static_cast<int32_t>(headSlot.replyToSeq - expectedCmdSeq);
                if (diff < 0) {
                    q.head = (q.head + 1) & (kPeerReplyCap - 1);
                    --q.count;
                    statLateReplyDropped_.fetch_add(1, std::memory_order_relaxed);
                    continue;
                }
                if (diff > 0) {
                    // Respuesta de un CMD futuro: conservarla para el siguiente RecvReplies.
                    break;
                }
            }
            const ReplyPacketSlot slot = headSlot;
            q.head = (q.head + 1) & (kPeerReplyCap - 1);
            --q.count;

            // Muestra de latencia CMD->reply solo para la respuesta exacta del CMD en curso.
            if (expectedCmdSeq != 0 && slot.replyToSeq == expectedCmdSeq && slot.recvNs > 0) {
                const int64_t sendNs = lastCmdSendNs_.load(std::memory_order_acquire);
                const int64_t sample = slot.recvNs - sendNs;
                if (sample >= 0 && sample < 1000000000LL) {
                    const int64_t srtt = peerSrttNs_[p].load(std::memory_order_relaxed);
                    if (srtt <= 0) {
                        peerSrttNs_[p].store(std::max<int64_t>(sample, 1), std::memory_order_relaxed);
                        peerRttVarNs_[p].store(sample / 2, std::memory_order_relaxed);
                    } else {
                        const int64_t var = peerRttVarNs_[p].load(std::memory_order_relaxed);
                        const int64_t err = sample > srtt ? sample - srtt : srtt - sample;
                        peerRttVarNs_[p].store(var - var / 4 + err / 4, std::memory_order_relaxed);
                        peerSrttNs_[p].store(srtt - srtt / 8 + sample / 8, std::memory_order_relaxed);
                    }
                }
            }

            if (nowMs > slot.recvMs && (nowMs - slot.recvMs) > kReplyStaleMs) {
                continue;
            }
            if (slot.len > 0 && slot.aid >= 1 && slot.aid <= 15) {
                std::memcpy(&data[(slot.aid - 1) * kMaxReplySize], slot.data, slot.len);
                ret |= static_cast<uint16_t>(1u << slot.aid);
                statReplyExactHit_.fetch_add(1, std::memory_order_relaxed);
            } else if (aidmask != 0) {
                statReplyBlankMismatch_.fetch_add(1, std::memory_order_relaxed);
            }
            seenPeers = static_cast<uint16_t>(seenPeers | bit);
            break;
        }
        if (q.count == 0) {
            readyMask = static_cast<uint16_t>(readyMask & ~bit);
        } else {
            readyMask = static_cast<uint16_t>(readyMask | bit);
        }
    }
    replyReadyMask_.store(readyMask, std::memory_order_release);
    return ret;
}

uint16_t LanMultiplayer::RecvReplies(uint8_t* data, uint64_t timestamp, uint16_t aidmask) {
    (void)timestamp;
    if (!IsSessionActiveFast() || !data) return 0;
    const int myId = myIdFast_.load(std::memory_order_acquire);
    if (myId < 0 || myId >= kMaxPlayers) return 0;

    const uint16_t connMask = connectedMask_.load(std::memory_order_acquire);
    const uint16_t expectedMask = static_cast<uint16_t>(connMask & ~(1u << myId));
    if (expectedMask == 0) {
        return 0;
    }

    if (anyReplySeenSinceTimeout_.exchange(false, std::memory_order_acquire)) {
        consecutiveReplyTimeouts_ = 0;
    }

    const uint32_t expectedCmdSeq = currentCmdSeq_.load(std::memory_order_acquire);
    uint16_t seenPeers = 0;
    uint16_t ret = 0;
    bool gotAll = false;

    // Ruta rapida: si la respuesta exacta ya llego en la cola por par, devolver en ~0.01 ms.
    if ((replyReadyMask_.load(std::memory_order_acquire) & expectedMask) != 0) {
        const uint64_t nowMs = NowMs();
        std::lock_guard<std::mutex> lk(replyMutex_);
        ret |= DrainPeerRepliesLocked(data, expectedMask, aidmask, expectedCmdSeq, seenPeers, nowMs);
        gotAll = ((seenPeers & expectedMask) == expectedMask) ||
            (aidmask != 0 && (ret & aidmask) == aidmask);
        if (gotAll) {
            consecutiveReplyTimeouts_ = 0;
            consecutivePartialTimeouts_ = 0;
            statReplyQueueHit_.fetch_add(1, std::memory_order_relaxed);
            UpdateReplyHealth(expectedMask, seenPeers);
            return ret;
        }
    }

    const int baseTimeoutMs = recvTimeoutMsFast_.load(std::memory_order_relaxed);
    const int64_t budgetNs = ComputeFrameWaitBudgetNs(baseTimeoutMs);
    const int64_t callWaitNs = ComputeReplyWaitNs(baseTimeoutMs, budgetNs, expectedMask);

    if (callWaitNs <= 0) {
        // Presupuesto del frame agotado: no bloquear mas el hilo de emulacion. El host DS lo ve como un
        // CMD sin respuesta (MPClientFail) y el propio protocolo del juego lo reintenta.
        statBudgetClip_.fetch_add(1, std::memory_order_relaxed);
        if (ret != 0) {
            statReplyPartial_.fetch_add(1, std::memory_order_relaxed);
        } else {
            statReplyTimeout_.fetch_add(1, std::memory_order_relaxed);
        }
        UpdateReplyHealth(expectedMask, seenPeers);
        return ret;
    }

    const int64_t waitStartNs = NowNs();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::nanoseconds(callWaitNs);
    {
        std::unique_lock<std::mutex> lk(replyMutex_);
        for (;;) {
            if ((replyReadyMask_.load(std::memory_order_relaxed) & (expectedMask & ~seenPeers)) != 0) {
                ret |= DrainPeerRepliesLocked(data, expectedMask, aidmask, expectedCmdSeq, seenPeers, NowMs());
                if (((seenPeers & expectedMask) == expectedMask) ||
                    (aidmask != 0 && (ret & aidmask) == aidmask)) {
                    gotAll = true;
                    break;
                }
            }
            if (!IsSessionActiveFast()) break;
            if (replyCv_.wait_until(lk, deadline) == std::cv_status::timeout) {
                if ((replyReadyMask_.load(std::memory_order_relaxed) & (expectedMask & ~seenPeers)) != 0) {
                    ret |= DrainPeerRepliesLocked(data, expectedMask, aidmask, expectedCmdSeq, seenPeers, NowMs());
                    gotAll = ((seenPeers & expectedMask) == expectedMask) ||
                        (aidmask != 0 && (ret & aidmask) == aidmask);
                }
                break;
            }
        }
    }

    const int64_t waitedNs = std::max<int64_t>(0, NowNs() - waitStartNs);
    if (!gotAll) frameWaitBudgetUsedNs_ += waitedNs; // solo espera desperdiciada (ver ComputeReplyWaitNs)
    frameMpWaitNs_.fetch_add(waitedNs, std::memory_order_relaxed);
    const uint64_t waitedUs = static_cast<uint64_t>(waitedNs / 1000LL);
    statReplyWaitTotalUs_.fetch_add(waitedUs, std::memory_order_relaxed);
    uint32_t prevMax = statReplyWaitMaxUs_.load(std::memory_order_relaxed);
    while (waitedUs > prevMax &&
           !statReplyWaitMaxUs_.compare_exchange_weak(
               prevMax, static_cast<uint32_t>(std::min<uint64_t>(waitedUs, UINT32_MAX)),
               std::memory_order_relaxed)) {}

    UpdateReplyHealth(expectedMask, seenPeers);
    if (gotAll) {
        consecutiveReplyTimeouts_ = 0;
        consecutivePartialTimeouts_ = 0;
        statReplyWaitHit_.fetch_add(1, std::memory_order_relaxed);
    } else if (ret != 0) {
        consecutiveReplyTimeouts_ = 0;
        if (consecutivePartialTimeouts_ < 1000) {
            ++consecutivePartialTimeouts_;
        }
        statReplyPartial_.fetch_add(1, std::memory_order_relaxed);
    } else {
        if (consecutiveReplyTimeouts_ < 1000) {
            ++consecutiveReplyTimeouts_;
        }
        statReplyTimeout_.fetch_add(1, std::memory_order_relaxed);
    }
    if (waitedUs >= 12000 || (!gotAll && consecutiveReplyTimeouts_ >= 3) ||
        (aidmask != 0 && (ret & aidmask) != aidmask)) {
        const uint64_t nowMs = NowMs();
        if (nowMs - lastStallLogMs_ >= kStallLogMinIntervalMs) {
            lastStallLogMs_ = nowMs;
            LogMp("ReplyStall cmdSeq=%u mask=0x%04X aid=0x%04X ret=0x%04X wait=%.2fms consec=%u partialConsec=%u qReady=0x%04X",
                  expectedCmdSeq,
                  static_cast<unsigned>(expectedMask), static_cast<unsigned>(aidmask),
                  static_cast<unsigned>(ret), static_cast<double>(waitedUs) / 1000.0,
                  consecutiveReplyTimeouts_, consecutivePartialTimeouts_,
                  static_cast<unsigned>(replyReadyMask_.load(std::memory_order_relaxed)));
        }
    }
    return ret;
}

MpStatusSnapshot LanMultiplayer::GetStatusSnapshot() const {
    MpStatusSnapshot snap{};
    std::array<PeerSlot, kMaxPlayers> peersCopy{};
    std::vector<DiscoveryEntry> discCopy;
    uint8_t macCopy[6]{};
    char localGameCodeCopy[5]{};
    {
        std::lock_guard<std::mutex> lk(stateMutex_);
        snap.discovering = discovering_;
        snap.inSession = inSession_ && (isHost_ || myId_ >= 0);
        snap.isHost = isHost_;
        snap.myId = myId_;
        snap.maxPlayers = maxPlayers_;
        snap.port = port_;
        snap.mode = localMode_;
        snap.recvTimeoutMs = recvTimeoutMs_;
        snap.lastError = lastError_;
        std::memcpy(localGameCodeCopy, localGameCode_, 5);
        std::memcpy(macCopy, localMac_, 6);
        peersCopy = peers_;
        discCopy = discoveryEntries_;
    }

    snap.localGameCode = GameCodeToString(localGameCodeCopy);
    if (peersCopy[0].used) {
        snap.hostGameCode = GameCodeToString(peersCopy[0].gameCode);
    }
    snap.localMac = MacToString(macCopy);
    snap.txPackets = txPackets_.load(std::memory_order_relaxed);
    snap.rxPackets = rxPackets_.load(std::memory_order_relaxed);
    snap.droppedPackets = droppedPackets_.load(std::memory_order_relaxed);

    snap.players.reserve(kMaxPlayers);
    for (int i = 0; i < kMaxPlayers; ++i) {
        if (!peersCopy[i].used) continue;
        MpPlayerInfo p{};
        p.id = peersCopy[i].id;
        p.isHost = (i == 0);
        p.isLocal = (i == snap.myId);
        p.wifiActive = peersCopy[i].wifiActive;
        p.mode = peersCopy[i].mode;
        p.rttMs = peersCopy[i].rttMs;
        p.jitterMs = peersCopy[i].jitterMs;
        p.name = peersCopy[i].name;
        p.ip = IpToString(peersCopy[i].ipNet);
        p.mac = MacToString(peersCopy[i].mac);
        p.gameCode = GameCodeToString(peersCopy[i].gameCode);
        snap.players.push_back(std::move(p));
    }

    snap.rooms.reserve(discCopy.size());
    for (const auto& entry : discCopy) {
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
             + ",\"jitterMs\":" + std::to_string(p.jitterMs)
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
