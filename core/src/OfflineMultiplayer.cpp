#include "penguinds/OfflineMultiplayer.h"
#include "penguinds/Capacity.h"
#include "penguinds/HardwareProfile.h"
#include "penguinds/HardwareVideo.h"
#include "FastCoreAffinity.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <fcntl.h>
#include <unistd.h>

#if defined(__linux__) || defined(__ANDROID__)
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#define MP_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "PenguinDS-mp", __VA_ARGS__)
#define MP_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-mp", __VA_ARGS__)
#else
#define MP_LOGI(...) std::fprintf(stderr, __VA_ARGS__)
#define MP_LOGE(...) std::fprintf(stderr, __VA_ARGS__)
#endif
#endif

namespace penguinds {
namespace {

using Clock = std::chrono::steady_clock;

// Tiempos de recuperacion del multijugador (ms).
constexpr std::int64_t kSlotOrphanMs  = 30000; // sin actividad => slot liberado
constexpr std::int64_t kSaveStallMs   = 3000;  // transferencia de .sav sin ACK => abortar
constexpr std::int64_t kKfRetryMinMs  = 250;   // reintento base de keyframe sin ACK
constexpr std::int64_t kKfRetryMaxMs  = 2000;  // tope del backoff de keyframe
constexpr std::size_t   kRepairRing   = 16;    // frames recientes guardados para retransmitir (NACK)
constexpr std::int64_t kNackDelayMs    = 8;    // espera antes de pedir un fragmento (reordenamiento)
constexpr std::int64_t kNackIntervalMs = 20;   // minimo entre NACK del mismo frame (acorde al RTT Wi-Fi)
constexpr int kHighQualityBitrateKbps  = 4500; // tope H.264 para 256x384@60 en LAN/hotspot

int SelectDefaultHostBitrateKbps(int guestCount) noexcept {
    const int fastCores = GetFastCoreCount();
    const bool constrained = (fastCores > 0 && fastCores <= 2) || guestCount >= 2;
    return constrained ? 2600 : 3600;
}

void CopyPlayerName(char dst[kMaxPlayerNameBytes], const std::string& src) noexcept {
    std::memset(dst, 0, kMaxPlayerNameBytes);
    std::size_t out = 0;
    for (unsigned char c : src) {
        if (c < 0x20 || c == 0x7F) continue;
        if (out >= kMaxPlayerNameBytes - 1) break;
        dst[out++] = static_cast<char>(c);
    }
    // No partir una secuencia UTF-8 multibyte al truncar.
    while (out > 0 && (static_cast<unsigned char>(dst[out - 1]) & 0xC0) == 0x80) {
        --out;
    }
    if (out > 0 && (static_cast<unsigned char>(dst[out - 1]) & 0xC0) == 0xC0) {
        --out;
    }
    dst[out] = '\0';
}

std::string ReadPlayerName(const char src[kMaxPlayerNameBytes], const std::string& fallback) {
    std::string out;
    out.reserve(kMaxPlayerNameBytes);
    for (std::size_t i = 0; i < kMaxPlayerNameBytes && src[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (c < 0x20 || c == 0x7F) continue;
        out.push_back(static_cast<char>(c));
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    std::size_t lead = 0;
    while (lead < out.size() && out[lead] == ' ') ++lead;
    if (lead > 0) out.erase(0, lead);
    return out.empty() ? fallback : out;
}

std::int64_t NowMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

std::int64_t NowNs() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

std::uint64_t Fnv1a64(const void* data, std::size_t len) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint64_t h = 14695981039346656037ULL;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ULL;
    }
    return h;
}

std::uint32_t NextPow2(std::uint32_t n) noexcept {
    if (n <= 1) return 1;
    --n;
    n |= n >> 1;
    n |= n >> 2;
    n |= n >> 4;
    n |= n >> 8;
    n |= n >> 16;
    return n + 1;
}

std::uint64_t Random64() noexcept {
    std::uint64_t out = 0;
#if defined(__linux__) || defined(__ANDROID__) || defined(__APPLE__)
    const int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        std::size_t got = 0;
        auto* p = reinterpret_cast<std::uint8_t*>(&out);
        while (got < sizeof(out)) {
            const ssize_t r = ::read(fd, p + got, sizeof(out) - got);
            if (r <= 0) break;
            got += static_cast<std::size_t>(r);
        }
        ::close(fd);
        if (got == sizeof(out) && out != 0) return out;
    }
#endif
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    try {
        std::random_device rd;
        out = (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd());
    } catch (...) {
        out = 0;
    }
    if (out == 0) {
        static std::mt19937_64 fallback(static_cast<std::uint64_t>(NowNs()) ^ 0x9E3779B97F4A7C15ULL);
        out = fallback();
    }
    return out;
}

std::string MakeSaveStem(const std::string& romName) {
    std::string stem = romName;
    const auto slash = stem.find_last_of("/\\");
    if (slash != std::string::npos) stem = stem.substr(slash + 1);
    const auto dot = stem.find_last_of('.');
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    for (char& c : stem) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) c = '_';
    }
    return stem.empty() ? "game" : stem;
}

std::uint16_t ReadLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

std::uint32_t ReadLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

#if defined(__linux__) || defined(__ANDROID__)
std::string AddrToIp(const sockaddr_in& addr) {
    char buf[INET_ADDRSTRLEN]{};
    if (!::inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf))) return {};
    return std::string(buf);
}

int OpenUdpSocket(std::uint16_t bindPort, int bufBytes, bool broadcast, std::uint16_t* outBoundPort = nullptr) noexcept {
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;

    int yes = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    if (broadcast) {
        ::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
    }
    if (bufBytes > 0) {
        ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufBytes, sizeof(bufBytes));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bufBytes, sizeof(bufBytes));
    }
    // Prioridad de red baja latencia DSCP/TOS (IPTOS_LOWDELAY) si el kernel lo permite.
    int tos = 0x10;
    ::setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos));

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(bindPort);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }

    if (outBoundPort) {
        sockaddr_in actual{};
        socklen_t len = sizeof(actual);
        if (::getsockname(fd, reinterpret_cast<sockaddr*>(&actual), &len) == 0) {
            *outBoundPort = ntohs(actual.sin_port);
        }
    }
    return fd;
}

template <typename BodyT>
bool SendControl(int sock, const sockaddr_in& dst, PacketType type, std::uint8_t slot,
                 std::uint32_t session, std::uint16_t seq, const BodyT& body) noexcept {
    if (sock < 0) return false;
    std::uint8_t buf[sizeof(PacketHeader) + sizeof(BodyT)];
    const PacketHeader h = MakeHeader(type, slot, session, seq, sizeof(BodyT));
    std::memcpy(buf, &h, sizeof(h));
    std::memcpy(buf + sizeof(h), &body, sizeof(body));
    const ssize_t sent = ::sendto(sock, buf, sizeof(buf), 0,
                                  reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    return sent == static_cast<ssize_t>(sizeof(buf));
}

void SendHeaderOnly(int sock, const sockaddr_in& dst, PacketType type, std::uint8_t slot,
                    std::uint32_t session, std::uint16_t seq) noexcept {
    if (sock < 0) return;
    const PacketHeader h = MakeHeader(type, slot, session, seq, 0);
    ::sendto(sock, &h, sizeof(h), 0, reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
}

std::vector<sockaddr_in> CollectBroadcastTargets(std::uint16_t port) {
    std::vector<sockaddr_in> targets;
    sockaddr_in global{};
    global.sin_family = AF_INET;
    global.sin_port = htons(port);
    global.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    targets.push_back(global);

    ifaddrs* ifap = nullptr;
    if (::getifaddrs(&ifap) != 0 || !ifap) return targets;
    for (ifaddrs* it = ifap; it != nullptr; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK)) continue;
        if ((it->ifa_flags & IFF_BROADCAST) && it->ifa_broadaddr &&
            it->ifa_broadaddr->sa_family == AF_INET) {
            const auto* b = reinterpret_cast<const sockaddr_in*>(it->ifa_broadaddr);
            if (b->sin_addr.s_addr != 0 && b->sin_addr.s_addr != htonl(INADDR_BROADCAST)) {
                sockaddr_in dst{};
                dst.sin_family = AF_INET;
                dst.sin_port = htons(port);
                dst.sin_addr = b->sin_addr;
                targets.push_back(dst);
            }
        }
    }
    ::freeifaddrs(ifap);
    return targets;
}

void ConfigureNetworkThread(const char* name) noexcept {
#ifdef __ANDROID__
    ::pthread_setname_np(::pthread_self(), name);
    // Prioridad moderada para no quitarle tiempo de CPU a los hilos de emulacion y render 3D.
    SetCurrentThreadPrioritySafe(-2, -1, 0);
#else
    (void)name;
#endif
}

// Envia un datagrama UDP sin esperar. Si el buffer de salida esta lleno el fragmento se descarta
// y el cliente lo vuelve a pedir con NACK en ~1 RTT. Asi el hilo de red nunca se bloquea y sigue
// atendiendo JoinReq, Leave y NACK.
bool SendUdpRetry(int sock, const void* buf, std::size_t len, const sockaddr_in& dst) noexcept {
    for (int attempt = 0; attempt < 2; ++attempt) {
        const ssize_t sent = ::sendto(sock, buf, len, 0,
                                      reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
        if (sent == static_cast<ssize_t>(len)) return true;
        if (sent >= 0) return false;
        if (errno != EINTR) return false;
    }
    return false;
}

void CountFrame565Stats(const std::uint8_t* frame565, std::uint32_t& outWhite, std::uint32_t& outZero) noexcept {
    outWhite = 0;
    outZero = 0;
    if (!frame565) return;
    constexpr std::size_t kPx = kProtoScreenW * kProtoScreenH * 2;
    for (std::size_t i = 0; i < kPx; ++i) {
        const std::uint16_t p = static_cast<std::uint16_t>(frame565[i * 2] | (frame565[i * 2 + 1] << 8));
        if (p == 0xFFFFu) ++outWhite;
        else if (p == 0x0000u) ++outZero;
    }
}
#endif

} // namespace

bool PrepareSharedRom(RomBuffer input, std::uint32_t inputSize,
                      std::shared_ptr<const std::uint8_t[]>& outShared,
                      std::uint32_t& outPaddedSize,
                      std::uint64_t& outHash) {
    if (!input || inputSize < 0x200) return false;
    const std::uint32_t paddedSize = NextPow2(inputSize);
    if (paddedSize == inputSize) {
        // Reutiliza el mismo buffer sin copiar (incluye mmap en solo lectura).
        RomBuffer* rawOwner = new RomBuffer(std::move(input));
        std::shared_ptr<const std::uint8_t[]> shared(
            rawOwner->get(),
            [rawOwner](const std::uint8_t*) { delete rawOwner; });
        outShared = std::move(shared);
        outPaddedSize = inputSize;
    } else {
        std::shared_ptr<std::uint8_t[]> padded(new std::uint8_t[paddedSize]);
        std::memcpy(padded.get(), input.get(), inputSize);
        std::memset(padded.get() + inputSize, 0xFF, paddedSize - inputSize);
        outShared = padded;
        outPaddedSize = paddedSize;
    }
    // Hash completo de la ROM (compartido con capacityRomHash para detectar cambios en cualquier byte).
    outHash = ComputeRomHash(outShared.get(), inputSize);
    return true;
}

std::string DetectLocalLanIpv4() {
#if defined(__linux__) || defined(__ANDROID__)
    ifaddrs* ifap = nullptr;
    if (::getifaddrs(&ifap) != 0 || !ifap) return "127.0.0.1";
    std::string best;
    for (ifaddrs* it = ifap; it != nullptr; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET) continue;
        if (!(it->ifa_flags & IFF_UP) || (it->ifa_flags & IFF_LOOPBACK)) continue;
        const auto* addr = reinterpret_cast<const sockaddr_in*>(it->ifa_addr);
        const std::string ip = AddrToIp(*addr);
        if (ip.empty()) continue;
        const std::string name = it->ifa_name ? it->ifa_name : "";
        // Priorizar interfaces Wi-Fi / Hotspot local (wlan0, ap0, swlan0).
        if (name.find("wlan") == 0 || name.find("ap") == 0 || name.find("swlan") == 0) {
            best = ip;
            break;
        }
        if (best.empty()) best = ip;
    }
    ::freeifaddrs(ifap);
    return best.empty() ? "127.0.0.1" : best;
#else
    return "127.0.0.1";
#endif
}

// =============================================================================
// OfflineHostSession
// =============================================================================

// Copia del payload enviado de un frame de video, para retransmitir fragmentos pedidos con NACK.
struct RepairEntry {
    bool valid = false;
    std::uint32_t frameId = 0;
    std::uint32_t baseFrameId = 0;
    std::uint32_t wireSize = 0;
    std::uint32_t rawSize = 0;
    std::uint32_t crc32c = 0;
    std::uint16_t fragCount = 0;
    VideoFrameType frameType = VideoFrameType::Keyframe;
    VideoCodec codec = VideoCodec::Raw;
    PacketType ptype = PacketType::VideoKeyframe;
    std::vector<std::uint8_t> wire;
};

struct OfflineHostSession::GuestSlot {
    int slot = 0; // 1..7
    std::unique_ptr<Emulator> emu;

    std::atomic<bool> occupied{false};
    std::atomic<bool> ready{false};
    bool emuStarted = false;
    std::uint64_t resumeToken = 0;
    std::uint32_t clientNonce = 0;
    std::uint16_t clientMediaPort = kMediaPort;
    std::uint16_t capabilities = 0;
    std::string clientIp;
    std::string clientName;
    std::string loadedName;
    // Preferencias de Sistema y Video enviadas por el cliente al unirse.
    int clientLang = 5;
    int clientFavColor = 11;
    int clientBirthMonth = 1;
    int clientBirthDay = 1;
    bool clientThreadedRender = true;
    bool clientEdgeMarking = false;
    bool clientDepth16Bit = true;
    int clientFrameSkipMode = 2;
    int clientMaxFrameSkips = 1;
#if defined(__linux__) || defined(__ANDROID__)
    sockaddr_in ctrlAddr{};
    sockaddr_in mediaAddr{};
#endif

    std::int64_t lastRxMs = 0;
    std::uint32_t lastInputSeq = 0;
    std::atomic<std::uint32_t> lastAckVideo{0};
    std::uint16_t lastAckAudio = 0;

    // Triple buffer RGB565 y BGRA directo (para H.264 sin paso intermedio 565) sin asignaciones por frame.
    std::mutex captureMutex;
    std::vector<std::uint8_t> capture565;
    std::vector<std::uint8_t> pending565;
    std::vector<std::uint8_t> captureBgra;
    std::vector<std::uint8_t> pendingBgra;
    std::vector<std::uint8_t> encodeBgra;
    bool pendingIsBgra = false;
    bool encodeIsBgra = false;
    std::atomic<bool> hasPendingFrame{false};
    std::vector<std::uint8_t> encode565;
    std::vector<std::uint8_t> base565;
    std::vector<std::uint8_t> rawPayload;
    std::vector<std::uint8_t> wirePayload;
    std::array<RepairEntry, kRepairRing> repair{};  // ventana de retransmision
    Lz4HashTable lz4Table{};
    VideoFragment fragBuf{};

    std::atomic<std::uint32_t> nextFrameId{1};
    std::uint32_t baseFrameId = 0;
    std::atomic<std::uint32_t> lastKeyframeFrameId{0};
    std::int64_t lastKeyframeMs = 0;
    std::atomic<bool> forceKeyframe{true};
    bool loggedFirstKf = false;

    // Audio reutilizable (sin Oboe en Host para invitados).
    std::uint32_t audioSeq = 0;
    AdpcmEncoderState adpcmState{};
    std::array<std::int16_t, kAudioBlockFrames * 2> audioPcm{};
    AudioPacket audioPkt{};
    bool audioFallback = false;

    // v3: pipeline H.264 hardware por invitado (encoder propio).
    HardwareH264Encoder h264Encoder;
    std::array<HardwareH264Encoder::Packet, 4> h264Pkts{};
    std::vector<std::uint8_t> nv12;
    std::atomic<bool> h264Wanted{false};
    bool h264Enabled = false;
    bool h264OpenTried = false;
    bool h264PendingIdr = true;
    std::atomic<bool> videoFallback{false};
    std::string encoderName;
    std::string videoError;
    float convertMs = 0.0f;
    std::uint32_t h264Frames = 0;
    std::uint32_t h264LastOutputId = 0;
    std::uint32_t h264SubmitCount = 0;
    int h264InFlight = 0;
    std::int64_t h264LastSubmitMs = 0;
    std::int64_t h264LastDrainMs = 0;
    bool h264LastSubmitOk = false;
    std::int64_t lastSpuSendMs = 0;

    // Transferencia opcional de .sav al salir.
    bool saveSending = false;
    std::uint32_t saveId = 0;
    SaveBeginBody saveBegin{};
    std::vector<std::uint8_t> saveWire;
    std::uint16_t saveNextIndex = 0;
    std::uint16_t saveTotalChunks = 0;
    std::int64_t saveLastSendMs = 0;
    std::int64_t saveDeadlineMs = 0; // sin ningun SaveAck antes de esto => abortar transferencia
    std::int64_t kfRetryMs = 500;    // intervalo actual de reenvio de keyframe (backoff si no hay ACK)

    std::int64_t lastPingMs = 0;
    std::uint32_t pingNonce = 0;
    std::int64_t lastPingSentNs = 0;
    // Metricas por slot.
    float rttMs = 0.0f;
    std::uint32_t sentFramesWindow = 0;
    std::uint64_t sentBytesWindow = 0;
    std::uint32_t attemptedFragWindow = 0;
    std::uint32_t failedFragWindow = 0;
    std::int64_t metricsWindowMs = 0;
    float fps = 0.0f;
    float kbps = 0.0f;
    float sendLossPercent = 0.0f;
    std::atomic<std::uint32_t> skippedFrames{0};
    std::uint32_t dirtyTilesLast = 0;
    std::atomic<std::int64_t> lastEncodeUs{0};

    void EnsureBgraBuffers() {
        if (captureBgra.size() != kFrameBytes * 2) captureBgra.resize(kFrameBytes * 2);
        if (pendingBgra.size() != kFrameBytes * 2) pendingBgra.resize(kFrameBytes * 2);
        if (encodeBgra.size() != kFrameBytes * 2) encodeBgra.resize(kFrameBytes * 2);
    }

    void Ensure565Buffers() {
        if (capture565.size() != kFrameBytes) capture565.resize(kFrameBytes);
        if (pending565.size() != kFrameBytes) pending565.resize(kFrameBytes);
        if (encode565.size() != kFrameBytes) encode565.resize(kFrameBytes);
        if (base565.size() != kFrameBytes) base565.resize(kFrameBytes);
        if (rawPayload.capacity() < kMaxDeltaRawSize) rawPayload.reserve(kMaxDeltaRawSize);
        if (wirePayload.capacity() < Lz4CompressBound(kMaxDeltaRawSize)) {
            wirePayload.reserve(Lz4CompressBound(kMaxDeltaRawSize));
        }
    }

    void FreeBuffers() {
        capture565.clear(); capture565.shrink_to_fit();
        pending565.clear(); pending565.shrink_to_fit();
        encode565.clear(); encode565.shrink_to_fit();
        base565.clear(); base565.shrink_to_fit();
        captureBgra.clear(); captureBgra.shrink_to_fit();
        pendingBgra.clear(); pendingBgra.shrink_to_fit();
        encodeBgra.clear(); encodeBgra.shrink_to_fit();
        rawPayload.clear(); rawPayload.shrink_to_fit();
        wirePayload.clear(); wirePayload.shrink_to_fit();
        nv12.clear(); nv12.shrink_to_fit();
        for (auto& r : repair) {
            r.valid = false;
            r.wire.clear();
            r.wire.shrink_to_fit();
        }
        for (auto& p : h264Pkts) {
            p.data.clear();
            p.data.shrink_to_fit();
        }
    }

    void ResetClientState() {
        h264Encoder.Close();
        occupied.store(false, std::memory_order_release);
        ready.store(false, std::memory_order_release);
        clientIp.clear();
        clientName.clear();
        clientNonce = 0;
        lastInputSeq = 0;
        lastAckVideo.store(0, std::memory_order_release);
        lastAckAudio = 0;
        baseFrameId = 0;
        lastKeyframeFrameId.store(0, std::memory_order_release);
        lastKeyframeMs = 0;
        loggedFirstKf = false;
        adpcmState = {};
        forceKeyframe.store(true, std::memory_order_release);
        hasPendingFrame.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(captureMutex);
            pendingIsBgra = false;
        }
        encodeIsBgra = false;
        saveSending = false;
        saveWire.clear();
        saveWire.shrink_to_fit();
        saveDeadlineMs = 0;
        kfRetryMs = 500;
        resumeToken = 0; // el jugador que se fue ya no puede reanudar con su token
        fps = 0.0f;
        kbps = 0.0f;
        rttMs = 0.0f;
        h264Wanted.store(false, std::memory_order_release);
        h264Enabled = false;
        h264OpenTried = false;
        h264PendingIdr = true;
        videoFallback.store(false, std::memory_order_release);
        encoderName.clear();
        videoError.clear();
        convertMs = 0.0f;
        h264Frames = 0;
        h264LastOutputId = 0;
        h264SubmitCount = 0;
        h264InFlight = 0;
        h264LastSubmitMs = 0;
        h264LastDrainMs = 0;
        h264LastSubmitOk = false;
        lastSpuSendMs = 0;
        audioFallback = false;
        for (auto& r : repair) {
            r.valid = false;
            r.wire.clear();
            r.wire.shrink_to_fit();
        }
    }
};

Config MakeGuestEmulatorConfig(const Config& baseEmuConfig, const std::string& dataDir,
                               int slotId, int guestCount, bool delegateAudioSpu) noexcept {
    Config gCfg = baseEmuConfig;
    gCfg.dataDir = dataDir;
    gCfg.headlessGuest = true;
    gCfg.adaptivePerformance = false;
    gCfg.disablePostProcess = false;
    gCfg.delegateAudioSpu = delegateAudioSpu;
    gCfg.guestIndex = slotId;
    gCfg.lowMemGuest = (guestCount >= 3 || sizeof(void*) == 4);
    // Compartir render 3D en hilo aparte para 1-2 invitados (evita estrangular ARM9+3D en 1 core)
    // independientemente de la configuracion local del Host o del cliente.
    gCfg.threadedRender = (guestCount <= 2) && !gCfg.lowMemGuest;
    gCfg.disableEdgeMarking = true;
    gCfg.depth16Bit = true;
    gCfg.audioInterpolation = 1; // Linear: audio limpio con coste minimo
    gCfg.audioBitDepth = 2;      // 16-bit limpio (evita aspereza de 10-bit sobre ADPCM)
    gCfg.micSource = MicSource::kSilence;
    gCfg.firmwareUsername = "P" + std::to_string(slotId + 1);
    // Skip automatico (max 1) mantiene velocidad 100% real y sync Ni-Fi si el SoC se satura.
    gCfg.frameSkipMode = FrameSkipMode::kAutomatic;
    gCfg.maxConsecutiveFrameSkips = 1;
    return gCfg;
}

OfflineHostSession::OfflineHostSession() = default;

OfflineHostSession::~OfflineHostSession() {
    Stop();
}

void OfflineHostSession::CloseSockets() noexcept {
#if defined(__linux__) || defined(__ANDROID__)
    if (controlSock_ >= 0) { ::close(controlSock_); controlSock_ = -1; }
    if (mediaSock_ >= 0) { ::close(mediaSock_); mediaSock_ = -1; }
#endif
}

bool OfflineHostSession::Start(Emulator* hostEmulator, const Config& cfg, std::string& error) {
    Stop();
#if !defined(__linux__) && !defined(__ANDROID__)
    (void)hostEmulator;
    (void)cfg;
    error = "Multijugador LAN no soportado en esta plataforma";
    return false;
#else
    if (!hostEmulator || !cfg.sharedRom || cfg.romSize < 0x200) {
        error = "ROM compartida o instancia Host invalida";
        return false;
    }

    cfg_ = cfg;
    cfg_.guestCount = std::clamp(cfg.guestCount, 1, 7);
    cfg_.profile = std::clamp<int>(cfg.profile, kProfileDuo, kProfileMax);
    cfg_.keyframeMs = std::clamp<int>(cfg.keyframeMs, static_cast<int>(kKeyframeMsMin), static_cast<int>(kKeyframeMsMax));
    hostEmu_ = hostEmulator;

    controlSock_ = OpenUdpSocket(cfg_.controlPort, cfg_.socketBufferBytes, true);
    if (controlSock_ < 0) {
        error = "No se pudo abrir puerto UDP de control " + std::to_string(cfg_.controlPort);
        return false;
    }
    mediaSock_ = OpenUdpSocket(cfg_.mediaPort, cfg_.socketBufferBytes, false);
    if (mediaSock_ < 0) {
        CloseSockets();
        error = "No se pudo abrir puerto UDP de media " + std::to_string(cfg_.mediaPort);
        return false;
    }

    // 63 bits positivos: evita overflow en parsers JSON con Long con signo (JVM/Kotlin).
    roomId_ = Random64() & 0x7FFFFFFFFFFFFFFFULL;
    if (roomId_ == 0) roomId_ = 1;
    session_ = static_cast<std::uint32_t>(Random64() & 0xFFFFFFFFu);
    if (session_ == 0) session_ = 1;
    ctrlSeq_ = 0;
    localIp_ = DetectLocalLanIpv4();

    // Hub Ni-Fi asigna colas UNICAMENTE para 1 + guestCount jugadores.
    hub_ = std::make_unique<NiFiHub>(1 + cfg_.guestCount);
    hostEmu_->SetNiFiHub(hub_.get(), 0);
    hub_->SetSlotActive(0, true);

    const std::string slotSaveDir = cfg_.saveDir + "/mp_slots";
    ::mkdir(slotSaveDir.c_str(), 0700);

    // Reservar exactamente cfg_.guestCount ranuras vacias; los emuladores y buffers
    // se cargan al unirse cada cliente con su nombre real del sistema (ahorra RAM en espera).
    guests_.reserve(static_cast<std::size_t>(cfg_.guestCount));
    for (int i = 0; i < cfg_.guestCount; ++i) {
        auto slot = std::make_unique<GuestSlot>();
        slot->slot = i + 1;
        hub_->SetSlotActive(slot->slot, false);
        guests_.push_back(std::move(slot));
    }

    const int autoBitrateKbps = SelectDefaultHostBitrateKbps(cfg_.guestCount);
    const int fastCores = GetFastCoreCount();
    const bool constrainedHost = (fastCores > 0 && fastCores <= 2) || cfg_.guestCount >= 2;
    hostEmu_->SetHostMultiplayerBoost(constrainedHost);
    currentBitrateKbps_ = cfg_.initialBitrateKbps > 0
        ? cfg_.initialBitrateKbps
        : autoBitrateKbps;
    GovernorConfig govCfg{};
    if (constrainedHost && cfg_.initialBitrateKbps <= 0) {
        govCfg.bitrateSteps[0] = 2600;
        govCfg.bitrateSteps[1] = 2100;
        govCfg.bitrateSteps[2] = 1600;
        govCfg.bitrateSteps[3] = 1200;
    } else {
        govCfg.bitrateSteps[0] = std::max(currentBitrateKbps_, 3600);
        govCfg.bitrateSteps[1] = 3000;
        govCfg.bitrateSteps[2] = 2400;
        govCfg.bitrateSteps[3] = 1800;
    }
    // Evita degradar bitrate o cerrar entradas por micro-picos de arranque o jitter breve.
    govCfg.thresholds.minFps = 50.0f;
    govCfg.thresholds.maxFrameP95Ms = 22.0f;
    governor_.Configure(govCfg);
    acceptJoins_.store(true, std::memory_order_release);
    lastGuestJoinMs_.store(NowMs(), std::memory_order_release);
    {
        std::lock_guard<std::mutex> elk(eventsMutex_);
        pendingEvents_.clear();
    }
    {
        const float initHeadroom = -1.0f;
        std::uint32_t bits = 0;
        std::memcpy(&bits, &initHeadroom, sizeof(bits));
        thermalHeadroomBits_.store(static_cast<int>(bits), std::memory_order_release);
    }

    running_.store(true, std::memory_order_release);
    try {
        netThread_ = std::thread([this] { NetworkLoop(); });
    } catch (...) {
        error = "No se pudo crear el hilo de red";
        Stop();
        return false;
    }

    {
        std::lock_guard<std::mutex> lk(statusMutex_);
        cachedStatus_.running = true;
        cachedStatus_.roomId = roomId_;
        cachedStatus_.session = session_;
        cachedStatus_.guestCount = cfg_.guestCount;
        cachedStatus_.connectedGuests = 0;
        cachedStatus_.profile = cfg_.profile;
        cachedStatus_.keyframeMs = cfg_.keyframeMs;
        cachedStatus_.delegateAudioSpu = cfg_.delegateAudioSpu;
        cachedStatus_.adaptiveGuestSkip = cfg_.adaptiveGuestSkip;
        cachedStatus_.localIp = localIp_;
        cachedStatus_.romName = cfg_.romName;
        cachedStatus_.acceptJoins = true;
        cachedStatus_.governorLoadStage = 0;
        cachedStatus_.governorBitrateKbps = currentBitrateKbps_;
        cachedStatus_.governorLastNotice.clear();
        cachedStatus_.governorLastNoticeEs.clear();
        cachedStatus_.lastError.clear();
        cachedStatus_.slots.resize(guests_.size());
        for (std::size_t i = 0; i < guests_.size(); ++i) {
            cachedStatus_.slots[i].slot = guests_[i]->slot;
        }
    }
    MP_LOGI("Host LAN sala lista: %s:%u/%u | invitados=%d | profile=%d | kf=%dms | spuDelegate=%d",
            localIp_.c_str(), cfg_.controlPort, cfg_.mediaPort, cfg_.guestCount,
            cfg_.profile, cfg_.keyframeMs, cfg_.delegateAudioSpu ? 1 : 0);
    return true;
#endif
}

void OfflineHostSession::Stop() {
#if defined(__linux__) || defined(__ANDROID__)
    const bool wasRunning = running_.exchange(false, std::memory_order_acq_rel);
    if (wasRunning) {
        BroadcastRoomClose();
    }
    if (netThread_.joinable()) netThread_.join();
    if (hub_) hub_->Shutdown();
    for (auto& g : guests_) {
        if (g && g->emu) {
            g->emu->SetFrameCallback(nullptr);
            g->emu->FlushSave();
            g->emu->Stop();
            g->emu->SetNiFiHub(nullptr, 0);
        }
    }
    guests_.clear();
    if (hostEmu_) {
        hostEmu_->SetHostMultiplayerBoost(false);
        hostEmu_->SetNiFiHub(nullptr, 0);
        hostEmu_ = nullptr;
    }
    hub_.reset();
    CloseSockets();
    std::lock_guard<std::mutex> lk(statusMutex_);
    cachedStatus_.running = false;
    cachedStatus_.connectedGuests = 0;
    cachedStatus_.slots.clear();
#endif
}

HostRoomStatus OfflineHostSession::GetStatus() const {
    std::lock_guard<std::mutex> lk(statusMutex_);
    return cachedStatus_;
}

void OfflineHostSession::UpdateThermalStatus(int thermalStatus, float thermalHeadroom) noexcept {
    thermalStatusHint_.store(thermalStatus, std::memory_order_release);
    std::uint32_t bits = 0;
    std::memcpy(&bits, &thermalHeadroom, sizeof(bits));
    thermalHeadroomBits_.store(static_cast<int>(bits), std::memory_order_release);
}

std::vector<GovernorEvent> OfflineHostSession::DrainSessionEvents() {
    std::lock_guard<std::mutex> lk(eventsMutex_);
    std::vector<GovernorEvent> out;
    out.swap(pendingEvents_);
    return out;
}

bool OfflineHostSession::EnsureGuestLoaded(GuestSlot& slot) {
#if defined(__linux__) || defined(__ANDROID__)
    const std::string desiredName = slot.clientName.empty()
        ? ("P" + std::to_string(slot.slot + 1))
        : slot.clientName;
    if (slot.h264Wanted.load(std::memory_order_acquire) &&
        !slot.videoFallback.load(std::memory_order_acquire)) {
        slot.EnsureBgraBuffers();
    } else {
        slot.Ensure565Buffers();
    }
    if (slot.emu && slot.loadedName == desiredName) return true;

    if (slot.emu) {
        slot.emu->SetFrameCallback(nullptr);
        slot.emu->FlushSave();
        slot.emu->Stop();
        slot.emu->SetNiFiHub(nullptr, 0);
        slot.emu.reset();
        slot.emuStarted = false;
    }

    penguinds::Config gCfg = penguinds::MakeGuestEmulatorConfig(
        cfg_.baseEmuConfig, cfg_.dataDir, slot.slot, cfg_.guestCount, cfg_.delegateAudioSpu);
    gCfg.firmwareUsername = desiredName;
    gCfg.firmwareLanguage = std::clamp(slot.clientLang, 0, 5);
    gCfg.firmwareFavoriteColor = std::clamp(slot.clientFavColor, 0, 15);
    gCfg.firmwareBirthdayMonth = std::clamp(slot.clientBirthMonth, 1, 12);
    gCfg.firmwareBirthdayDay = std::clamp(slot.clientBirthDay, 1, 31);
    // Politica estricta del Host: las preferencias de render/skip del cliente (JoinReqBody) no deben
    // sobrescribir la emulacion del invitado ni degradar FPS del Host o de la sala.
    // Se mantienen los campos en el protocolo por compatibilidad con v5.
    gCfg.threadedRender = (cfg_.guestCount <= 2) && !gCfg.lowMemGuest;
    gCfg.disableEdgeMarking = true;
    gCfg.depth16Bit = true;
    gCfg.frameSkipMode = FrameSkipMode::kAutomatic;
    gCfg.maxConsecutiveFrameSkips = 1;

    slot.emu = std::make_unique<Emulator>(gCfg);
    slot.emu->SetNiFiHub(hub_.get(), slot.slot);

    const std::string romStem = MakeSaveStem(cfg_.romName);
    const std::string slotSaveDir = cfg_.saveDir + "/mp_slots";
    const std::string slotSavePath = slotSaveDir + "/" + romStem + "_p" + std::to_string(slot.slot + 1) + ".sav";
    RomBuffer sharedBuf = MakeSharedRomBuffer(cfg_.sharedRom, cfg_.romSize);
    std::string loadErr;
    if (!slot.emu->LoadRom(std::move(sharedBuf), cfg_.romSize, cfg_.romName, slotSavePath, loadErr)) {
        MP_LOGE("Error cargando invitado %s (slot %d): %s", desiredName.c_str(), slot.slot, loadErr.c_str());
        slot.emu.reset();
        slot.loadedName.clear();
        return false;
    }
    slot.emu->SetAudioActive(!cfg_.delegateAudioSpu, static_cast<int>(kAudioBlockFrames));
    GuestSlot* slotRaw = &slot;
    slot.emu->SetFrameCallback([this, slotRaw](const std::uint32_t* top, const std::uint32_t* bottom) {
        if (!slotRaw->ready.load(std::memory_order_acquire)) return;
        const std::uint32_t ack = slotRaw->lastAckVideo.load(std::memory_order_acquire);
        const std::uint32_t kfId = slotRaw->lastKeyframeFrameId.load(std::memory_order_acquire);
        const std::uint32_t nextId = slotRaw->nextFrameId.load(std::memory_order_relaxed);
        const std::uint32_t latest = nextId > 1 ? nextId - 1 : 0;
        const std::uint32_t unacked = latest > ack ? latest - ack : 0;
        if (cfg_.adaptiveGuestSkip && kfId > 0 && ack >= kfId && unacked >= 24) {
            slotRaw->skippedFrames.fetch_add(1, std::memory_order_relaxed);
            slotRaw->emu->SetClientSkipRequest(true);
            return;
        }
        if (slotRaw->captureMutex.try_lock()) {
            if (top && bottom &&
                slotRaw->h264Wanted.load(std::memory_order_acquire) &&
                !slotRaw->videoFallback.load(std::memory_order_acquire) &&
                slotRaw->captureBgra.size() == kFrameBytes * 2 &&
                slotRaw->pendingBgra.size() == kFrameBytes * 2) {
                std::memcpy(slotRaw->captureBgra.data(), top, kFrameBytes);
                std::memcpy(slotRaw->captureBgra.data() + kFrameBytes, bottom, kFrameBytes);
                slotRaw->captureBgra.swap(slotRaw->pendingBgra);
                slotRaw->pendingIsBgra = true;
            } else if (slotRaw->capture565.size() == kFrameBytes &&
                       slotRaw->pending565.size() == kFrameBytes) {
                PackFramebuffersTo565(top, bottom, slotRaw->capture565.data());
                slotRaw->capture565.swap(slotRaw->pending565);
                slotRaw->pendingIsBgra = false;
            }
            slotRaw->hasPendingFrame.store(true, std::memory_order_release);
            slotRaw->captureMutex.unlock();
        } else {
            slotRaw->skippedFrames.fetch_add(1, std::memory_order_relaxed);
        }
    });
    slot.loadedName = desiredName;
    slot.emuStarted = false;
    MP_LOGI("Host: invitado slot %d listo con nombre '%s'", slot.slot, desiredName.c_str());
    return true;
#else
    (void)slot;
    return false;
#endif
}

void OfflineHostSession::BroadcastRoomClose() {
#if defined(__linux__) || defined(__ANDROID__)
    // Reenviar RoomClose 3 veces para que una perdida UDP no deje al cliente congelado.
    for (int attempt = 0; attempt < 3; ++attempt) {
        bool any = false;
        for (auto& g : guests_) {
            if (g->occupied.load(std::memory_order_acquire)) {
                SendHeaderOnly(controlSock_, g->ctrlAddr, PacketType::RoomClose, 0, session_, ++ctrlSeq_);
                any = true;
            }
        }
        if (!any) break;
        if (attempt < 2) std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
#endif
}

void OfflineHostSession::HandleControlPacket(const std::uint8_t* data, std::size_t len, const void* addrPtr) {
#if defined(__linux__) || defined(__ANDROID__)
    const auto& src = *static_cast<const sockaddr_in*>(addrPtr);
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return;
    const auto type = static_cast<PacketType>(h.type);
    const std::int64_t nowMs = NowMs();

    if (type == PacketType::Discover && h.bodySize == sizeof(DiscoverBody)) {
        DiscoverBody req{};
        std::memcpy(&req, data + sizeof(PacketHeader), sizeof(req));
        // No mezclar versiones de protocolo en la misma sala.
        if (req.version != kVersion) return;
        if (!acceptJoins_.load(std::memory_order_acquire) && req.roomId == 0) return;
        std::uint16_t freeMask = 0;
        for (const auto& g : guests_) {
            if (!g->occupied.load(std::memory_order_acquire)) {
                freeMask = static_cast<std::uint16_t>(freeMask | (1u << g->slot));
            }
        }
        if (freeMask == 0 && req.roomId == 0) return;

        OfferBody offer{};
        offer.roomId = roomId_;
        offer.session = session_;
        offer.clientNonce = req.clientNonce;
        offer.romHash = cfg_.romHash;
        offer.freeMask = freeMask ? freeMask : static_cast<std::uint16_t>(1u << 1);
        offer.keyframeMs = static_cast<std::uint16_t>(cfg_.keyframeMs);
        offer.mediaPort = cfg_.mediaPort;
        offer.profile = static_cast<std::uint8_t>(cfg_.profile);
        offer.flags = kOfferResume;
        CopyPlayerName(offer.hostName, cfg_.hostName.empty() ? "Host" : cfg_.hostName);
        SendControl(controlSock_, src, PacketType::Offer, 0, session_, ++ctrlSeq_, offer);
        return;
    }

    if (type == PacketType::JoinReq) {
        JoinReqBody req{};
        if (!ValidateJoinReqBody(data, len, req)) {
            MP_LOGE("Host: JoinReq invalido desde %s (len=%zu)", AddrToIp(src).c_str(), len);
            return;
        }
        if (req.roomId != 0 && req.roomId != roomId_) {
            MP_LOGE("Host: JoinReq roomId distinto desde %s (req=%llu != host=%llu)",
                    AddrToIp(src).c_str(),
                    static_cast<unsigned long long>(req.roomId),
                    static_cast<unsigned long long>(roomId_));
            return;
        }

        // Idempotencia: un JoinReq repetido del mismo cliente (se perdio o llego tarde el
        // JoinAccept) reutiliza su slot. Antes consumia otro slot y la sala quedaba "llena".
        GuestSlot* chosen = nullptr;
        bool alreadyJoined = false;
        for (auto& g : guests_) {
            if (g->occupied.load(std::memory_order_acquire) &&
                g->clientNonce == req.clientNonce &&
                g->ctrlAddr.sin_addr.s_addr == src.sin_addr.s_addr &&
                g->ctrlAddr.sin_port == src.sin_port) {
                chosen = g.get();
                alreadyJoined = true;
                break;
            }
        }
        if (!chosen && req.requestedSlot >= 1 && req.requestedSlot <= guests_.size()) {
            auto& candidate = guests_[req.requestedSlot - 1];
            if (!candidate->occupied.load(std::memory_order_acquire)) chosen = candidate.get();
        }
        if (!chosen) {
            for (auto& g : guests_) {
                if (!g->occupied.load(std::memory_order_acquire)) {
                    chosen = g.get();
                    break;
                }
            }
        }
        if (!chosen && !alreadyJoined) {
            ErrorBody err{};
            err.code = 1;
            std::strncpy(err.message, "Sala llena", sizeof(err.message) - 1);
            SendControl(controlSock_, src, PacketType::Error, 0, session_, ++ctrlSeq_, err);
            return;
        }
        if (!alreadyJoined && !acceptJoins_.load(std::memory_order_acquire)) {
            ErrorBody err{};
            err.code = 2;
            std::strncpy(err.message, "Sala cerrada por carga", sizeof(err.message) - 1);
            SendControl(controlSock_, src, PacketType::Error, 0, session_, ++ctrlSeq_, err);
            return;
        }

        if (!alreadyJoined) {
            chosen->ResetClientState();
            chosen->occupied.store(true, std::memory_order_release);
            chosen->clientNonce = req.clientNonce;
            chosen->resumeToken = Random64();
            chosen->capabilities = req.capabilities;
            chosen->h264Wanted.store((req.capabilities & kCapH264) != 0, std::memory_order_release);
            chosen->h264PendingIdr = true;
            chosen->clientMediaPort = req.mediaPort;
            chosen->ctrlAddr = src;
            chosen->mediaAddr = src;
            chosen->mediaAddr.sin_port = htons(req.mediaPort);
            chosen->clientIp = AddrToIp(src);
            chosen->clientName = ReadPlayerName(
                req.playerName, "P" + std::to_string(chosen->slot + 1));
            chosen->clientLang = std::clamp<int>(req.firmwareLanguage, 0, 5);
            chosen->clientFavColor = std::clamp<int>(req.firmwareFavoriteColor, 0, 15);
            chosen->clientBirthMonth = std::clamp<int>(req.firmwareBirthdayMonth, 1, 12);
            chosen->clientBirthDay = std::clamp<int>(req.firmwareBirthdayDay, 1, 31);
            chosen->clientThreadedRender = (req.videoFlags & 0x01u) != 0;
            chosen->clientEdgeMarking = (req.videoFlags & 0x02u) != 0;
            chosen->clientDepth16Bit = (req.videoFlags & 0x04u) != 0;
            chosen->clientFrameSkipMode = std::clamp<int>(req.frameSkipMode, 0, 2);
            chosen->clientMaxFrameSkips = std::clamp<int>(req.maxFrameSkips, 0, 9);
            lastGuestJoinMs_.store(nowMs, std::memory_order_release);
            if (!EnsureGuestLoaded(*chosen)) {
                chosen->ResetClientState();
                chosen->FreeBuffers();
                ErrorBody err{};
                err.code = 4;
                std::strncpy(err.message, "Error al cargar ROM invitado", sizeof(err.message) - 1);
                SendControl(controlSock_, src, PacketType::Error, 0, session_, ++ctrlSeq_, err);
                return;
            }
        }
        chosen->lastRxMs = nowMs;

        JoinAcceptBody acc{};
        acc.roomId = roomId_;
        acc.session = session_;
        acc.clientNonce = req.clientNonce;
        acc.resumeToken = chosen->resumeToken;
        acc.keyframeMs = static_cast<std::uint16_t>(cfg_.keyframeMs);
        acc.maxClientKbps = static_cast<std::uint16_t>(std::max(currentBitrateKbps_, 1200));
        acc.slot = static_cast<std::uint8_t>(chosen->slot);
        acc.profile = static_cast<std::uint8_t>(cfg_.profile);
        acc.audioCodec = static_cast<std::uint8_t>(cfg_.delegateAudioSpu ? AudioCodec::ClientSpu : AudioCodec::PcmAdpcm);
        acc.flags = kOfferResume;
        CopyPlayerName(acc.hostName, cfg_.hostName.empty() ? "Host" : cfg_.hostName);
        SendControl(controlSock_, src, PacketType::JoinAccept, static_cast<std::uint8_t>(chosen->slot), session_, ++ctrlSeq_, acc);
        return;
    }

    if (type == PacketType::Reconnect) {
        ReconnectBody req{};
        if (!ValidateReconnectBody(data, len, req)) return;
        if (req.roomId != roomId_ || req.session != session_) return;
        if (req.slot == 0 || req.slot > guests_.size()) return;
        GuestSlot& g = *guests_[req.slot - 1];
        if (g.resumeToken == 0 || g.resumeToken != req.resumeToken) return;

        g.ctrlAddr = src;
        g.mediaAddr = src;
        g.mediaAddr.sin_port = htons(req.mediaPort);
        g.clientMediaPort = req.mediaPort;
        g.clientIp = AddrToIp(src);
        g.lastRxMs = nowMs;
        g.occupied.store(true, std::memory_order_release);
        g.ready.store(true, std::memory_order_release);
        g.forceKeyframe.store(true, std::memory_order_release);
        if (hub_) hub_->SetSlotActive(g.slot, true);
        if (!g.emu) EnsureGuestLoaded(g);
        if (!g.emuStarted && g.emu) {
            g.emu->Start();
            g.emuStarted = true;
        }

        ReconnectOkBody ok{};
        ok.roomId = roomId_;
        ok.session = session_;
        ok.resumeToken = g.resumeToken;
        ok.currentFrameId = g.nextFrameId.load(std::memory_order_relaxed);
        ok.nextAudioSeq = g.audioSeq;
        ok.slot = static_cast<std::uint16_t>(g.slot);
        ok.keyframeMs = static_cast<std::uint16_t>(cfg_.keyframeMs);
        SendControl(controlSock_, src, PacketType::ReconnectOk, static_cast<std::uint8_t>(g.slot), session_, ++ctrlSeq_, ok);
        return;
    }

    if (h.session != session_ || h.slot == 0 || h.slot > guests_.size()) return;
    GuestSlot& g = *guests_[h.slot - 1];
    g.lastRxMs = nowMs;

    if (type == PacketType::JoinConfirm || type == PacketType::Ready) {
        const bool wasReady = g.ready.load(std::memory_order_acquire);
        g.ctrlAddr = src;
        g.mediaAddr.sin_addr = src.sin_addr;
        g.ready.store(true, std::memory_order_release);
        if (!wasReady) {
            g.forceKeyframe.store(true, std::memory_order_release);
            g.adpcmState = {};
            // Cliente nuevo/reconectado: cerrar encoder y garantizar un IDR fresco.
            g.h264Encoder.Close();
            g.h264Enabled = false;
            g.h264OpenTried = false;
            g.h264PendingIdr = true;
            g.videoFallback.store(false, std::memory_order_release);
            g.videoError.clear();
            g.h264LastOutputId = 0;
            g.h264SubmitCount = 0;
        }
        if (hub_) hub_->SetSlotActive(g.slot, true);
        if (!g.emu) EnsureGuestLoaded(g);
        if (!g.emuStarted && g.emu) {
            g.emu->Start();
            g.emuStarted = true;
        } else if (g.emu && !wasReady) {
            g.emu->Resume();
        }
        std::uint8_t readyMask = 1u; // Host P1
        for (const auto& other : guests_) {
            if (other->ready.load(std::memory_order_acquire)) {
                readyMask = static_cast<std::uint8_t>(readyMask | (1u << other->slot));
            }
        }
        StartBody start{};
        start.firstFrameId = g.nextFrameId.load(std::memory_order_relaxed);
        start.readyMask = readyMask;
        SendControl(controlSock_, src, PacketType::Start, static_cast<std::uint8_t>(g.slot), session_, ++ctrlSeq_, start);
        if (!wasReady) {
            const std::string gName = g.clientName.empty()
                ? ("P" + std::to_string(g.slot + 1))
                : g.clientName;
            MP_LOGI("Invitado '%s' (P%d) conectado desde %s",
                    gName.c_str(), g.slot + 1, g.clientIp.c_str());
        }
        return;
    }

    if (type == PacketType::VideoFallback) {
        FallbackBody fb{};
        if (ValidateFallbackBody(data, len, fb)) {
            MP_LOGI("Invitado P%d pidio fallback de video (lastId=%u reason=%u)",
                    g.slot + 1, fb.lastId, fb.reason);
            DisableH264(g, "Cliente pidio fallback de video");
        }
        return;
    }
    if (type == PacketType::AudioFallback) {
        FallbackBody fb{};
        if (ValidateFallbackBody(data, len, fb)) {
            MP_LOGI("Invitado P%d pidio fallback de audio (lastId=%u reason=%u)",
                    g.slot + 1, fb.lastId, fb.reason);
            g.audioFallback = true;
        }
        return;
    }

    if (type == PacketType::Ping && h.bodySize == sizeof(PingBody)) {
        PingBody ping{};
        std::memcpy(&ping, data + sizeof(PacketHeader), sizeof(ping));
        SendControl(controlSock_, src, PacketType::Pong, static_cast<std::uint8_t>(g.slot), session_, ++ctrlSeq_, ping);
        return;
    }

    if (type == PacketType::Pong && h.bodySize == sizeof(PingBody)) {
        PingBody pong{};
        std::memcpy(&pong, data + sizeof(PacketHeader), sizeof(pong));
        if (pong.nonce == g.pingNonce) {
            const float rtt = static_cast<float>(NowNs() - static_cast<std::int64_t>(pong.sentNs)) / 1e6f;
            if (rtt >= 0.0f && rtt < 5000.0f) {
                g.rttMs = (g.rttMs <= 0.0f) ? rtt : (g.rttMs * 0.7f + rtt * 0.3f);
            }
        }
        return;
    }

    if (type == PacketType::Nack) {
        NackBody nack{};
        if (ValidateNackBody(data, len, nack)) ResendFragments(g, nack);
        return;
    }
    if (type == PacketType::KeyframeReq) {
        g.forceKeyframe.store(true, std::memory_order_release);
        return;
    }

    if (type == PacketType::SaveAck) {
        SaveAckBody ack{};
        if (ValidateSaveAckBody(data, len, ack) && g.saveSending && ack.saveId == g.saveId) {
            g.saveDeadlineMs = nowMs + kSaveStallMs;
            if (ack.nextExpected >= g.saveTotalChunks) {
                SaveEndBody end{};
                end.saveId = g.saveId;
                end.rawSize = g.saveBegin.rawSize;
                end.crc32c = g.saveBegin.crc32c;
                SendControl(controlSock_, g.ctrlAddr, PacketType::SaveEnd, static_cast<std::uint8_t>(g.slot), session_, ++ctrlSeq_, end);
                g.saveSending = false;
                if (!g.ready.load(std::memory_order_acquire)) {
                    g.ResetClientState();
                }
            } else {
                g.saveNextIndex = ack.nextExpected;
            }
        }
        return;
    }

    if (type == PacketType::Leave) {
        // Leave se reenvia varias veces: ignorar los repetidos si el slot ya se libero o ya guarda.
        if (!g.occupied.load(std::memory_order_acquire) || g.saveSending) return;
        bool wantSave = false;
        if (h.bodySize == sizeof(LeaveBody)) {
            LeaveBody lb{};
            std::memcpy(&lb, data + sizeof(PacketHeader), sizeof(lb));
            wantSave = (lb.flags & kLeaveWantSave) != 0;
        }
        if (wantSave && cfg_.allowSaveTransfer) {
            SendSaveToClient(g, true);
        }
        if (g.emu) {
            g.emu->FlushSave();
            g.emu->Pause();
        }
        if (hub_) hub_->SetSlotActive(g.slot, false);
        g.ready.store(false, std::memory_order_release);
        if (!g.saveSending) {
            g.ResetClientState();
        }
        return;
    }
#else
    (void)data; (void)len; (void)addrPtr;
#endif
}

// Reenvia solo los fragmentos pedidos de un frame reciente. Si el frame ya salio de la ventana,
// no se responde: el cliente pedira keyframe cuando expire su retencion.
void OfflineHostSession::ResendFragments(GuestSlot& g, const NackBody& nack) {
#if defined(__linux__) || defined(__ANDROID__)
    RepairEntry& rep = g.repair[nack.frameId % kRepairRing];
    if (!rep.valid || rep.frameId != nack.frameId || rep.fragCount != nack.fragCount) return;
    for (std::size_t w = 0; w < 4; ++w) {
        std::uint64_t bits = nack.missing[w];
        while (bits) {
            const unsigned b = static_cast<unsigned>(__builtin_ctzll(bits));
            bits &= bits - 1;
            const std::size_t idx = w * 64 + b;
            if (idx >= rep.fragCount) break;
            const std::size_t off = idx * kVideoFragData;
            const std::size_t chunk = std::min(kVideoFragData, rep.wire.size() - off);
            g.fragBuf.h = MakeHeader(rep.ptype, static_cast<std::uint8_t>(g.slot), session_,
                                     static_cast<std::uint16_t>(idx), 28 + chunk);
            g.fragBuf.frameId = rep.frameId;
            g.fragBuf.baseFrameId = (rep.frameType == VideoFrameType::Keyframe) ? 0u : rep.baseFrameId;
            g.fragBuf.wireSize = rep.wireSize;
            g.fragBuf.rawSize = rep.rawSize;
            g.fragBuf.crc32c = rep.crc32c;
            g.fragBuf.fragIndex = static_cast<std::uint16_t>(idx);
            g.fragBuf.fragCount = rep.fragCount;
            g.fragBuf.frameType = rep.frameType;
            g.fragBuf.codec = rep.codec;
            g.fragBuf.reserved[0] = 0;
            g.fragBuf.reserved[1] = 0;
            std::memcpy(g.fragBuf.data, rep.wire.data() + off, chunk);
            SendUdpRetry(mediaSock_, &g.fragBuf, 44 + chunk, g.mediaAddr);
        }
    }
#else
    (void)g; (void)nack;
#endif
}

void OfflineHostSession::HandleMediaPacket(const std::uint8_t* data, std::size_t len, const void* addrPtr) {
#if defined(__linux__) || defined(__ANDROID__)
    InputPacket pkt{};
    if (!ValidateInputPacket(data, len, pkt)) return;
    if (pkt.h.session != session_ || pkt.h.slot == 0 || pkt.h.slot > guests_.size()) return;
    GuestSlot& g = *guests_[pkt.h.slot - 1];
    if (!g.occupied.load(std::memory_order_acquire)) return;

    const auto& src = *static_cast<const sockaddr_in*>(addrPtr);
    g.mediaAddr = src;
    g.lastRxMs = NowMs();
    std::uint32_t prevAck = g.lastAckVideo.load(std::memory_order_relaxed);
    while (pkt.ackVideo > prevAck &&
           !g.lastAckVideo.compare_exchange_weak(prevAck, pkt.ackVideo, std::memory_order_release, std::memory_order_relaxed)) {}
    g.lastAckAudio = pkt.ackAudio;

    if (pkt.inputSeq > g.lastInputSeq || g.lastInputSeq == 0) {
        const InputState& latest = pkt.state[0];
        if (g.emu) {
            g.emu->SetButtons(latest.buttons);
            if (latest.flags & 0x01u) g.emu->TouchDown(latest.touchX, latest.touchY);
            else g.emu->TouchUp();
            g.emu->SetLidClosed((latest.flags & 0x02u) != 0);
        }
        g.lastInputSeq = pkt.inputSeq;
    }
#else
    (void)data; (void)len; (void)addrPtr;
#endif
}

bool OfflineHostSession::EnsureH264Encoder(GuestSlot& slot) {
#if defined(__linux__) || defined(__ANDROID__)
    if (slot.h264Enabled && slot.h264Encoder.IsOpen()) return true;
    if (slot.h264OpenTried) return false;
    slot.h264OpenTried = true;
    const int bitrateKbps = currentBitrateKbps_ > 0
        ? currentBitrateKbps_
        : SelectDefaultHostBitrateKbps(cfg_.guestCount);
    std::string err;
    if (!slot.h264Encoder.Open(kH264Width, kH264Height, 60, bitrateKbps, cfg_.preferredEncoderName, &err)) {
        // Si el encoder preferido falla, intentar seleccion por tipo MIME antes de caer a Raw/Lz4.
        if (cfg_.preferredEncoderName.empty() ||
            !slot.h264Encoder.Open(kH264Width, kH264Height, 60, bitrateKbps, "", &err)) {
            DisableH264(slot, err.empty() ? "No se pudo abrir encoder H.264" : err.c_str());
            return false;
        }
    }
    slot.h264Enabled = true;
    slot.encoderName = slot.h264Encoder.CodecName();
    if (slot.encoderName.empty()) slot.encoderName = "video/avc";
    slot.h264PendingIdr = true;
    slot.h264LastOutputId = 0;
    slot.h264SubmitCount = 0;
    slot.h264InFlight = 0;
    slot.h264LastSubmitMs = 0;
    slot.h264LastDrainMs = 0;
    MP_LOGI("Host P%d encoder H.264 abierto: %s", slot.slot + 1, slot.encoderName.c_str());
    return true;
#else
    (void)slot;
    return false;
#endif
}

void OfflineHostSession::DisableH264(GuestSlot& slot, const char* reason) {
#if defined(__linux__) || defined(__ANDROID__)
    slot.h264Encoder.Close();
    slot.h264Enabled = false;
    slot.h264OpenTried = true;
    slot.h264PendingIdr = true;
    const bool first = !slot.videoFallback.exchange(true, std::memory_order_acq_rel);
    if (reason && *reason) slot.videoError = reason;
    else if (slot.videoError.empty()) slot.videoError = "Fallback H.264";
    slot.forceKeyframe.store(true, std::memory_order_release);
    if (first && slot.occupied.load(std::memory_order_acquire)) {
        FallbackBody fb{};
        fb.lastId = slot.baseFrameId;
        fb.reason = 1;
        fb.reserved[0] = fb.reserved[1] = fb.reserved[2] = 0;
        SendControl(controlSock_, slot.ctrlAddr, PacketType::VideoFallback,
                    static_cast<std::uint8_t>(slot.slot), session_, ++ctrlSeq_, fb);
        MP_LOGE("Host P%d H.264 desactivado, fallback a pipeline Raw/Lz4: %s",
                slot.slot + 1, slot.videoError.c_str());
    } else {
        MP_LOGI("Host P%d H.264 desactivado: %s", slot.slot + 1, slot.videoError.c_str());
    }
#else
    (void)slot; (void)reason;
#endif
}

bool OfflineHostSession::SendEncodedVideoPayload(GuestSlot& slot, std::uint32_t frameId,
                                                 bool isKeyframe, std::uint32_t baseFrameId,
                                                 VideoCodec codec, const std::uint8_t* wire,
                                                 std::size_t wireSize, std::uint32_t crc,
                                                 std::uint32_t rawSize, std::uint32_t dirtyTiles) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!wire || wireSize == 0) return false;
    const std::uint16_t fragCount = static_cast<std::uint16_t>(
        (wireSize + kVideoFragData - 1) / kVideoFragData);
    if (fragCount == 0 || fragCount > kMaxFragmentCount) return false;

    const PacketType ptype = isKeyframe ? PacketType::VideoKeyframe : PacketType::VideoDelta;
    const VideoFrameType frameType = isKeyframe ? VideoFrameType::Keyframe : VideoFrameType::Delta;
    const std::uint32_t effBase = isKeyframe ? 0u : baseFrameId;

    RepairEntry& rep = slot.repair[frameId % kRepairRing];
    rep.valid = true;
    rep.frameId = frameId;
    rep.baseFrameId = effBase;
    rep.wireSize = static_cast<std::uint32_t>(wireSize);
    rep.rawSize = rawSize;
    rep.crc32c = crc;
    rep.fragCount = fragCount;
    rep.frameType = frameType;
    rep.codec = codec;
    rep.ptype = ptype;
    rep.wire.assign(wire, wire + wireSize);

    bool anySent = false;
    for (std::uint16_t idx = 0; idx < fragCount; ++idx) {
        const std::size_t off = static_cast<std::size_t>(idx) * kVideoFragData;
        const std::size_t chunk = std::min(kVideoFragData, wireSize - off);
        slot.fragBuf.h = MakeHeader(ptype, static_cast<std::uint8_t>(slot.slot), session_, idx + 1, 28 + chunk);
        slot.fragBuf.frameId = frameId;
        slot.fragBuf.baseFrameId = effBase;
        slot.fragBuf.wireSize = static_cast<std::uint32_t>(wireSize);
        slot.fragBuf.rawSize = rawSize;
        slot.fragBuf.crc32c = crc;
        slot.fragBuf.fragIndex = idx;
        slot.fragBuf.fragCount = fragCount;
        slot.fragBuf.frameType = frameType;
        slot.fragBuf.codec = codec;
        slot.fragBuf.reserved[0] = 0;
        slot.fragBuf.reserved[1] = 0;
        std::memcpy(slot.fragBuf.data, wire + off, chunk);
        ++slot.attemptedFragWindow;
        if (SendUdpRetry(mediaSock_, &slot.fragBuf, 44 + chunk, slot.mediaAddr)) {
            anySent = true;
            slot.sentBytesWindow += (44 + chunk);
        } else {
            ++slot.failedFragWindow;
        }
    }
    if (isKeyframe) slot.lastKeyframeFrameId.store(frameId, std::memory_order_release);
    slot.dirtyTilesLast = dirtyTiles;
    return anySent;
#else
    (void)slot; (void)frameId; (void)isKeyframe; (void)baseFrameId; (void)codec;
    (void)wire; (void)wireSize; (void)crc; (void)rawSize; (void)dirtyTiles;
    return false;
#endif
}

void OfflineHostSession::DrainH264Outputs(GuestSlot& slot) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!slot.h264Enabled || !slot.h264Encoder.IsOpen()) return;
    slot.h264LastDrainMs = NowMs();
    for (int round = 0; round < 4; ++round) {
        const std::size_t n = slot.h264Encoder.Drain(slot.h264Pkts.data(), slot.h264Pkts.size(), 0);
        if (slot.h264Encoder.IsErrored()) {
            DisableH264(slot, slot.h264Encoder.LastError().c_str());
            return;
        }
        if (n == 0) break;
        slot.h264InFlight = std::max(0, slot.h264InFlight - static_cast<int>(n));
        for (std::size_t i = 0; i < n; ++i) {
            HardwareH264Encoder::Packet& p = slot.h264Pkts[i];
            if (p.data.empty()) continue;
            const bool kf = p.keyframe || IsH264AccessUnitKeyframe(p.data.data(), p.data.size());
            if (!kf && (slot.h264LastOutputId == 0 || slot.h264LastOutputId >= p.frameId)) {
                // Sin base valida para un delta: forzar IDR en el siguiente frame.
                slot.h264PendingIdr = true;
                slot.forceKeyframe.store(true, std::memory_order_release);
                continue;
            }
            const std::uint32_t base = kf ? 0u : slot.h264LastOutputId;
            const std::uint32_t crc = Crc32c(p.data.data(), p.data.size());
            const bool firstAu = (slot.h264Frames == 0);
            if (SendEncodedVideoPayload(slot, p.frameId, kf, base, VideoCodec::H264,
                                        p.data.data(), p.data.size(), crc,
                                        static_cast<std::uint32_t>(p.data.size()), 0)) {
                slot.h264LastOutputId = p.frameId;
                ++slot.h264Frames;
                if (firstAu) {
                    MP_LOGI("Host P%d primer AU H.264 fid=%u kf=%d bytes=%zu encoder=%s",
                            slot.slot + 1, p.frameId, kf ? 1 : 0, p.data.size(),
                            slot.encoderName.c_str());
                }
            } else {
                // Ningun fragmento salio: pedir IDR en el siguiente frame para no referenciar uno perdido.
                slot.h264PendingIdr = true;
            }
        }
        if (n < 4) break;
    }
#else
    (void)slot;
#endif
}

bool OfflineHostSession::SendVideoFrameH264(GuestSlot& slot, bool isKeyframe, std::uint32_t frameId) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!slot.h264Wanted.load(std::memory_order_acquire) ||
        slot.videoFallback.load(std::memory_order_acquire)) return false;
    if (!EnsureH264Encoder(slot)) return false;

    if (slot.h264InFlight > 0) {
        DrainH264Outputs(slot);
        if (!slot.h264Enabled) return false;
    }

    const bool needIdr = isKeyframe || slot.h264PendingIdr || slot.h264SubmitCount == 0;
    if (needIdr) {
        bool requested = slot.h264Encoder.RequestKeyframe();
        if (!requested && slot.h264SubmitCount > 0) {
            // API <31 (o codec sin request-sync-frame): reabrir encoder para garantizar IDR.
            const int bitrateKbps = currentBitrateKbps_ > 0
                ? currentBitrateKbps_
                : SelectDefaultHostBitrateKbps(cfg_.guestCount);
            std::string err;
            slot.h264Encoder.Close();
            if (!slot.h264Encoder.Open(kH264Width, kH264Height, 60, bitrateKbps, cfg_.preferredEncoderName, &err)) {
                DisableH264(slot, err.empty() ? "No se pudo reabrir encoder H.264" : err.c_str());
                return false;
            }
            slot.encoderName = slot.h264Encoder.CodecName();
            if (slot.encoderName.empty()) slot.encoderName = "video/avc";
            slot.h264LastOutputId = 0;
            slot.h264SubmitCount = 0;
            slot.h264InFlight = 0;
            slot.h264LastSubmitMs = 0;
            slot.h264LastDrainMs = 0;
        }
    }

    auto submitDirect = [&]() -> bool {
        if (slot.encodeIsBgra && slot.encodeBgra.size() == kFrameBytes * 2) {
            return slot.h264Encoder.SubmitBgra(
                reinterpret_cast<const std::uint32_t*>(slot.encodeBgra.data()),
                kH264Width, kH264Height, frameId, false);
        }
        return slot.h264Encoder.SubmitRgb565(
            slot.encode565.data(), kH264Width, kH264Height, frameId, false);
    };

    slot.h264LastSubmitOk = false;
    const auto convStart = NowNs();
    if (!submitDirect()) {
        if (slot.h264Encoder.IsErrored()) {
            DisableH264(slot, slot.h264Encoder.LastError().c_str());
            return false;
        }
        // Drenar salidas y reintentar una vez antes de descartar por backpressure transitorio.
        DrainH264Outputs(slot);
        if (!slot.h264Enabled) return false;
        if (!submitDirect()) {
            if (slot.h264Encoder.IsErrored()) {
                DisableH264(slot, slot.h264Encoder.LastError().c_str());
                return false;
            }
            slot.h264PendingIdr = true;
            return true;
        }
    }
    slot.convertMs = static_cast<float>(NowNs() - convStart) / 1e6f;
    slot.h264PendingIdr = false;
    slot.h264LastSubmitOk = true;
    ++slot.h264SubmitCount;
    ++slot.h264InFlight;
    slot.h264LastSubmitMs = NowMs();
    if (slot.h264InFlight >= 2) {
        DrainH264Outputs(slot);
    }
    return slot.h264Enabled;
#else
    (void)slot; (void)isKeyframe; (void)frameId;
    return false;
#endif
}

void OfflineHostSession::SendVideoFrame(GuestSlot& slot, bool isKeyframe, std::uint32_t frameId) {
#if defined(__linux__) || defined(__ANDROID__)
    const auto t0 = NowNs();
    if (slot.h264Wanted.load(std::memory_order_acquire) &&
        !slot.videoFallback.load(std::memory_order_acquire)) {
        if (SendVideoFrameH264(slot, isKeyframe, frameId)) {
            if (slot.h264LastSubmitOk) {
                if (!slot.encodeIsBgra) {
                    slot.base565.swap(slot.encode565);
                }
                slot.baseFrameId = frameId;
                slot.dirtyTilesLast = kTileCount;
                ++slot.sentFramesWindow;
            }
            slot.lastEncodeUs.store((NowNs() - t0) / 1000, std::memory_order_relaxed);
            return;
        }
        // Fallo del encoder: caer al pipeline Raw/Lz4 en este mismo frame como keyframe.
        isKeyframe = true;
    }
    slot.Ensure565Buffers();
    if (slot.encodeIsBgra && slot.encodeBgra.size() == kFrameBytes * 2) {
        const auto* top = reinterpret_cast<const std::uint32_t*>(slot.encodeBgra.data());
        const auto* bottom = reinterpret_cast<const std::uint32_t*>(slot.encodeBgra.data() + kFrameBytes);
        PackFramebuffersTo565(top, bottom, slot.encode565.data());
        slot.encodeIsBgra = false;
    }
    bool hasPayload = false;
    std::uint32_t dirtyTiles = 0;

    if (isKeyframe) {
        hasPayload = BuildKeyframePayload(slot.encode565.data(), slot.rawPayload);
        dirtyTiles = static_cast<std::uint32_t>(kTileCount);
    } else {
        hasPayload = BuildDeltaPayload(slot.base565.data(), slot.encode565.data(),
                                       slot.baseFrameId, frameId, slot.rawPayload, &dirtyTiles);
        // Si casi toda la pantalla cambio, enviar keyframe limpio mejora recuperacion UDP.
        if (hasPayload && dirtyTiles >= (kTileCount * 3) / 4) {
            isKeyframe = true;
            hasPayload = BuildKeyframePayload(slot.encode565.data(), slot.rawPayload);
        }
    }
    if (!hasPayload) return;

    VideoCodec codec = VideoCodec::Raw;
    std::uint32_t crc = 0;
    CompressMediaPayload(slot.rawPayload.data(), slot.rawPayload.size(),
                         slot.wirePayload, codec, crc, &slot.lz4Table);

    const std::size_t wireSize = slot.wirePayload.size();
    const std::uint16_t fragCount = static_cast<std::uint16_t>((wireSize + kVideoFragData - 1) / kVideoFragData);
    if (fragCount == 0 || fragCount > kMaxFragmentCount) return;

    const PacketType ptype = isKeyframe ? PacketType::VideoKeyframe : PacketType::VideoDelta;

    // Guarda el payload enviado para retransmitir fragmentos que el cliente pida con NACK.
    RepairEntry& rep = slot.repair[frameId % kRepairRing];
    rep.valid = true;
    rep.frameId = frameId;
    rep.baseFrameId = isKeyframe ? 0u : slot.baseFrameId;
    rep.wireSize = static_cast<std::uint32_t>(wireSize);
    rep.rawSize = static_cast<std::uint32_t>(slot.rawPayload.size());
    rep.crc32c = crc;
    rep.fragCount = fragCount;
    rep.frameType = isKeyframe ? VideoFrameType::Keyframe : VideoFrameType::Delta;
    rep.codec = codec;
    rep.ptype = ptype;
    rep.wire.assign(slot.wirePayload.begin(), slot.wirePayload.end());
    std::uint16_t sentFrags = 0;
    for (std::uint16_t idx = 0; idx < fragCount; ++idx) {
        const std::size_t off = static_cast<std::size_t>(idx) * kVideoFragData;
        const std::size_t chunk = std::min(kVideoFragData, wireSize - off);
        slot.fragBuf.h = MakeHeader(ptype, static_cast<std::uint8_t>(slot.slot), session_, idx, 28 + chunk);
        slot.fragBuf.frameId = frameId;
        slot.fragBuf.baseFrameId = isKeyframe ? 0u : slot.baseFrameId;
        slot.fragBuf.wireSize = static_cast<std::uint32_t>(wireSize);
        slot.fragBuf.rawSize = static_cast<std::uint32_t>(slot.rawPayload.size());
        slot.fragBuf.crc32c = crc;
        slot.fragBuf.fragIndex = idx;
        slot.fragBuf.fragCount = fragCount;
        slot.fragBuf.frameType = isKeyframe ? VideoFrameType::Keyframe : VideoFrameType::Delta;
        slot.fragBuf.codec = codec;
        slot.fragBuf.reserved[0] = 0;
        slot.fragBuf.reserved[1] = 0;
        std::memcpy(slot.fragBuf.data, slot.wirePayload.data() + off, chunk);

        ++slot.attemptedFragWindow;
        if (SendUdpRetry(mediaSock_, &slot.fragBuf, 44 + chunk, slot.mediaAddr)) {
            ++sentFrags;
            slot.sentBytesWindow += (44 + chunk);
        } else {
            ++slot.failedFragWindow;
        }
        // Espaciar rafagas grandes Raw/Lz4 para no desbordar la cola Wi-Fi/UDP.
        if (fragCount > 16 && ((idx + 1) % 16) == 0 && idx + 1 < fragCount) {
            ::usleep(150);
        }
    }

    if (sentFrags == 0) return;

    if (isKeyframe && !slot.loggedFirstKf) {
        std::uint32_t whitePx = 0, zeroPx = 0;
        CountFrame565Stats(slot.encode565.data(), whitePx, zeroPx);
        MP_LOGI("Host P%d KF#1 fid=%u frags=%u/%u wire=%zu codec=%d white=%u zero=%u",
                slot.slot + 1, frameId, sentFrags, fragCount, wireSize,
                static_cast<int>(codec), whitePx, zeroPx);
        slot.loggedFirstKf = true;
    }

    slot.base565.swap(slot.encode565);
    slot.baseFrameId = frameId;
    if (isKeyframe) {
        slot.lastKeyframeFrameId.store(frameId, std::memory_order_release);
    }
    slot.dirtyTilesLast = dirtyTiles;
    ++slot.sentFramesWindow;
    slot.lastEncodeUs.store((NowNs() - t0) / 1000, std::memory_order_relaxed);
#else
    (void)slot; (void)isKeyframe; (void)frameId;
#endif
}

void OfflineHostSession::SendAudioForSlot(GuestSlot& slot) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!slot.emu || !slot.ready.load(std::memory_order_acquire)) return;

    if (cfg_.delegateAudioSpu) {
        const std::int64_t nowMs = NowMs();
        if (nowMs - slot.lastSpuSendMs < 16) return;
        std::uint8_t regs[kAudioSpuStateBytes]{};
        if (!slot.emu->ReadSpuRegisterSnapshot(regs)) return;
        slot.lastSpuSendMs = nowMs;
        slot.audioPkt.h = MakeHeader(PacketType::Audio, static_cast<std::uint8_t>(slot.slot),
                                     session_, static_cast<std::uint16_t>(slot.audioSeq),
                                     14 + kAudioSpuStateBytes);
        slot.audioPkt.audioSeq = slot.audioSeq++;
        slot.audioPkt.videoFrameId = slot.baseFrameId;
        slot.audioPkt.frames = 0;
        slot.audioPkt.codec = AudioCodec::ClientSpu;
        slot.audioPkt.channels = 2;
        slot.audioPkt.dataSize = static_cast<std::uint16_t>(kAudioSpuStateBytes);
        std::memcpy(slot.audioPkt.data, regs, kAudioSpuStateBytes);
        const std::size_t bytes = 16 + 14 + kAudioSpuStateBytes;
        if (SendUdpRetry(mediaSock_, &slot.audioPkt, bytes, slot.mediaAddr)) {
            slot.sentBytesWindow += bytes;
        }
        return;
    }

    // Drenar SOLO bloques reales completos del SPU (TryReadAudioBlock nunca rellena silencio ni
    // usa un contador cacheado de audioQueuedFrames_, evitando la tormenta UDP de paquetes vacios).
    int sentBlocks = 0;
    while (sentBlocks < 2 &&
           slot.emu->TryReadAudioBlock(slot.audioPcm.data(), static_cast<int>(kAudioBlockFrames)) ==
               static_cast<int>(kAudioBlockFrames)) {
        AdpcmEncodeBlock(slot.audioPcm.data(), static_cast<std::uint32_t>(kAudioBlockFrames),
                         slot.audioPkt.data, &slot.adpcmState);
        slot.audioPkt.h = MakeHeader(PacketType::Audio, static_cast<std::uint8_t>(slot.slot),
                                     session_, static_cast<std::uint16_t>(slot.audioSeq),
                                     14 + kAudioAdpcmBytes);
        slot.audioPkt.audioSeq = slot.audioSeq++;
        slot.audioPkt.videoFrameId = slot.baseFrameId;
        slot.audioPkt.frames = static_cast<std::uint16_t>(kAudioBlockFrames);
        slot.audioPkt.codec = AudioCodec::PcmAdpcm;
        slot.audioPkt.channels = 2;
        slot.audioPkt.dataSize = static_cast<std::uint16_t>(kAudioAdpcmBytes);
        if (SendUdpRetry(mediaSock_, &slot.audioPkt, sizeof(slot.audioPkt), slot.mediaAddr)) {
            slot.sentBytesWindow += sizeof(slot.audioPkt);
        }
        ++sentBlocks;
    }
#else
    (void)slot;
#endif
}

void OfflineHostSession::SendSaveToClient(GuestSlot& slot, bool wantSave) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!wantSave || !slot.emu) return;
    std::vector<std::uint8_t> raw;
    if (!slot.emu->ReadSaveBytes(raw) || raw.empty() || raw.size() > kMaxSaveBytes) return;

    std::vector<std::uint8_t> comp(Lz4CompressBound(raw.size()));
    const int csize = Lz4Compress(raw.data(), comp.data(), static_cast<int>(raw.size()),
                                  static_cast<int>(comp.size()), &slot.lz4Table);
    const bool useLz4 = (csize > 0 && static_cast<std::size_t>(csize) < raw.size());
    if (useLz4) {
        comp.resize(static_cast<std::size_t>(csize));
        slot.saveWire.swap(comp);
    } else {
        slot.saveWire.swap(raw);
    }

    slot.saveId = static_cast<std::uint32_t>(Random64() & 0xFFFFFFFFu);
    if (slot.saveId == 0) slot.saveId = 1;
    slot.saveBegin.saveId = slot.saveId;
    slot.saveBegin.rawSize = static_cast<std::uint32_t>(useLz4 ? raw.size() : slot.saveWire.size());
    slot.saveBegin.wireSize = static_cast<std::uint32_t>(slot.saveWire.size());
    slot.saveBegin.crc32c = Crc32c(slot.saveWire.data(), slot.saveWire.size());
    slot.saveBegin.chunkSize = static_cast<std::uint16_t>(kSaveChunkBytes);
    slot.saveBegin.codec = static_cast<std::uint8_t>(useLz4 ? SaveCodec::Lz4 : SaveCodec::Raw);
    slot.saveBegin.flags = 0;
    slot.saveTotalChunks = static_cast<std::uint16_t>((slot.saveWire.size() + kSaveChunkBytes - 1) / kSaveChunkBytes);
    slot.saveNextIndex = 0;
    slot.saveLastSendMs = 0;
    slot.saveSending = true;
    slot.saveDeadlineMs = NowMs() + kSaveStallMs;

    SendControl(controlSock_, slot.ctrlAddr, PacketType::SaveBegin,
                static_cast<std::uint8_t>(slot.slot), session_, ++ctrlSeq_, slot.saveBegin);
#else
    (void)slot; (void)wantSave;
#endif
}

void OfflineHostSession::PumpSaveTransfers() {
#if defined(__linux__) || defined(__ANDROID__)
    const std::int64_t nowMs = NowMs();
    for (auto& g : guests_) {
        if (!g->saveSending) continue;
        if (nowMs > g->saveDeadlineMs) {
            // El cliente dejo de responder (se fue o perdio la red): abortar y liberar el slot.
            MP_LOGI("Invitado P%d: transferencia de .sav sin ACK; abortada", g->slot + 1);
            g->saveSending = false;
            if (!g->ready.load(std::memory_order_acquire)) g->ResetClientState();
            continue;
        }
        if (nowMs - g->saveLastSendMs < 8) continue;
        g->saveLastSendMs = nowMs;
        for (std::size_t w = 0; w < kSaveWindow; ++w) {
            const std::uint16_t idx = static_cast<std::uint16_t>(g->saveNextIndex + w);
            if (idx >= g->saveTotalChunks) break;
            const std::size_t off = static_cast<std::size_t>(idx) * kSaveChunkBytes;
            const std::size_t chunk = std::min(kSaveChunkBytes, g->saveWire.size() - off);
            std::uint8_t buf[sizeof(PacketHeader) + 8 + kSaveChunkBytes];
            const PacketHeader h = MakeHeader(PacketType::SaveChunk, static_cast<std::uint8_t>(g->slot),
                                              session_, idx, 8 + chunk);
            std::memcpy(buf, &h, sizeof(h));
            std::memcpy(buf + sizeof(h), &g->saveId, 4);
            std::memcpy(buf + sizeof(h) + 4, &idx, 2);
            const std::uint16_t dsize = static_cast<std::uint16_t>(chunk);
            std::memcpy(buf + sizeof(h) + 6, &dsize, 2);
            std::memcpy(buf + sizeof(h) + 8, g->saveWire.data() + off, chunk);
            ::sendto(controlSock_, buf, sizeof(PacketHeader) + 8 + chunk, 0,
                     reinterpret_cast<const sockaddr*>(&g->ctrlAddr), sizeof(g->ctrlAddr));
        }
    }
#endif
}

void OfflineHostSession::ReleaseSlot(GuestSlot& g) {
    if (g.emu) {
        g.emu->SetFrameCallback(nullptr);
        g.emu->FlushSave();
        g.emu->Stop();
        g.emu->SetNiFiHub(nullptr, 0);
        g.emu.reset();
        g.loadedName.clear();
        g.emuStarted = false;
    }
    if (hub_) hub_->SetSlotActive(g.slot, false);
    g.saveSending = false;
    g.resumeToken = 0; // invalida la reanudacion del jugador anterior
    g.ready.store(false, std::memory_order_release);
    g.ResetClientState(); // occupied = false: el slot vuelve a estar libre
    g.FreeBuffers();
}

void OfflineHostSession::PumpVideoAndAudio() {
    const std::int64_t nowMs = NowMs();
    for (auto& g : guests_) {
        if (!g->occupied.load(std::memory_order_acquire)) continue;
        // Slot huerfano: nunca confirmo o se fue sin Leave. Se libera tras kSlotOrphanMs sin actividad.
        if (g->lastRxMs > 0 && nowMs - g->lastRxMs > kSlotOrphanMs) {
            MP_LOGI("Invitado P%d sin actividad; slot liberado", g->slot + 1);
            ReleaseSlot(*g);
            continue;
        }
        if (!g->ready.load(std::memory_order_acquire)) continue;
        if (g->lastRxMs > 0 && nowMs - g->lastRxMs > 6000) {
            MP_LOGI("Invitado P%d timeout; pausando instancia sin perder token", g->slot + 1);
            g->ready.store(false, std::memory_order_release);
            if (g->emu) g->emu->Pause();
            if (hub_) hub_->SetSlotActive(g->slot, false);
            continue;
        }
        const std::uint32_t lastAck = g->lastAckVideo.load(std::memory_order_acquire);
        const std::uint32_t kfId = g->lastKeyframeFrameId.load(std::memory_order_acquire);
        const bool awaitingKfAck = (kfId > 0 && lastAck < kfId);
        const bool forcedKf = g->forceKeyframe.load(std::memory_order_acquire);
        const bool hasFresh = g->hasPendingFrame.load(std::memory_order_acquire);

        // Mínimo 500 ms entre keyframes H.264 (200 ms si fue solicitado explicitamente y no hay otro en vuelo).
        // Con keyframe en vuelo (sin ACK) se reintenta con backoff hasta kKfRetryMaxMs (2000 ms).
        if (!awaitingKfAck) g->kfRetryMs = g->h264Enabled ? 500 : kKfRetryMinMs;
        const std::int64_t kfGapMs = g->h264Enabled
            ? ((forcedKf && !awaitingKfAck) ? 200 : std::max<std::int64_t>(500, g->kfRetryMs))
            : (awaitingKfAck ? g->kfRetryMs : kKfRetryMinMs);
        const bool kfCooldownOk = (g->baseFrameId == 0) || (nowMs - g->lastKeyframeMs >= kfGapMs);
        const bool shouldSendKf = kfCooldownOk && (
            (g->baseFrameId == 0 && hasFresh) ||
            (forcedKf && (hasFresh || g->baseFrameId > 0)) ||
            (awaitingKfAck && (hasFresh || g->baseFrameId > 0))
        );

        if (shouldSendKf) {
            if (awaitingKfAck) g->kfRetryMs = std::min(g->kfRetryMs * 2, kKfRetryMaxMs);
            g->forceKeyframe.store(false, std::memory_order_release);
            if (g->hasPendingFrame.exchange(false, std::memory_order_acq_rel)) {
                std::lock_guard<std::mutex> lk(g->captureMutex);
                if (g->pendingIsBgra) {
                    g->encodeBgra.swap(g->pendingBgra);
                } else {
                    g->encode565.swap(g->pending565);
                }
                g->encodeIsBgra = g->pendingIsBgra;
            } else if (!g->encodeIsBgra) {
                g->encode565 = g->base565;
            }
            const std::uint32_t frameId = g->nextFrameId.fetch_add(1, std::memory_order_relaxed);
            SendVideoFrame(*g, true, frameId);
            g->lastKeyframeMs = nowMs;
        } else if (hasFresh) {
            if (g->hasPendingFrame.exchange(false, std::memory_order_acq_rel)) {
                {
                    std::lock_guard<std::mutex> lk(g->captureMutex);
                    if (g->pendingIsBgra) {
                        g->encodeBgra.swap(g->pendingBgra);
                    } else {
                        g->encode565.swap(g->pending565);
                    }
                    g->encodeIsBgra = g->pendingIsBgra;
                }
                // En H.264 el GOP interno del encoder (2 s) genera los IDRs periodicos sin forzar reinicios.
                const bool needKf = g->h264Enabled ? false : (nowMs - g->lastKeyframeMs >= cfg_.keyframeMs);
                const std::uint32_t frameId = g->nextFrameId.fetch_add(1, std::memory_order_relaxed);
                SendVideoFrame(*g, needKf, frameId);
                if (needKf) g->lastKeyframeMs = nowMs;
            }
        } else if (g->h264Enabled &&
                   (g->h264InFlight > 0 || (g->h264LastSubmitMs > 0 && nowMs - g->h264LastSubmitMs < 60)) &&
                   (nowMs - g->h264LastDrainMs >= 4)) {
            // Drenar salidas diferidas cada 4 ms solo cuando hay frames en vuelo.
            DrainH264Outputs(*g);
        }
        SendAudioForSlot(*g);
        if (nowMs - g->lastPingMs >= 1000) {
            g->lastPingMs = nowMs;
            PingBody ping{};
            ping.nonce = ++g->pingNonce;
            ping.sentNs = static_cast<std::uint64_t>(NowNs());
            g->lastPingSentNs = static_cast<std::int64_t>(ping.sentNs);
            SendControl(controlSock_, g->ctrlAddr, PacketType::Ping,
                        static_cast<std::uint8_t>(g->slot), session_, ++ctrlSeq_, ping);
        }
        UpdateSlotMetrics(*g, nowMs);
    }
}

void OfflineHostSession::UpdateSlotMetrics(GuestSlot& slot, std::int64_t nowMs) {
    if (slot.metricsWindowMs == 0) {
        slot.metricsWindowMs = nowMs;
        return;
    }
    const std::int64_t elapsed = nowMs - slot.metricsWindowMs;
    if (elapsed >= 1000) {
        const float secs = static_cast<float>(elapsed) / 1000.0f;
        slot.fps = static_cast<float>(slot.sentFramesWindow) / secs;
        slot.kbps = (static_cast<float>(slot.sentBytesWindow) * 8.0f) / (secs * 1000.0f);
        slot.sendLossPercent = slot.attemptedFragWindow > 0
            ? (100.0f * static_cast<float>(slot.failedFragWindow) / static_cast<float>(slot.attemptedFragWindow))
            : 0.0f;
        slot.sentFramesWindow = 0;
        slot.sentBytesWindow = 0;
        slot.attemptedFragWindow = 0;
        slot.failedFragWindow = 0;
        slot.metricsWindowMs = nowMs;
    }
}

void OfflineHostSession::NetworkLoop() {
#if defined(__linux__) || defined(__ANDROID__)
    ConfigureNetworkThread("penguinds-net");
    std::uint8_t rxBuf[kUdpPayloadMax];
    std::int64_t lastStatusUpdateMs = 0;
    std::int64_t lastGovernorTickMs = NowMs();
    std::int64_t lastGovernorObserveMs = 0;
    std::string lastGovNotice;
    std::string lastGovNoticeEs;
    float lastMinFps = 0.0f;
    float lastMaxP95 = 0.0f;
    float lastMaxLatency = 0.0f;
    float lastMaxLoss = 0.0f;
    int lastThermal = 0;

    while (running_.load(std::memory_order_acquire)) {
        pollfd fds[2]{};
        fds[0].fd = controlSock_;
        fds[0].events = POLLIN;
        fds[1].fd = mediaSock_;
        fds[1].events = POLLIN;
        int pollMs = 6;
        for (const auto& gp : guests_) {
            if (gp->ready.load(std::memory_order_relaxed) &&
                (gp->hasPendingFrame.load(std::memory_order_relaxed) || gp->h264InFlight > 0)) {
                pollMs = 4;
                break;
            }
        }
        ::poll(fds, 2, pollMs);

        if (fds[0].revents & POLLIN) {
            for (;;) {
                sockaddr_in src{};
                socklen_t slen = sizeof(src);
                const ssize_t n = ::recvfrom(controlSock_, rxBuf, sizeof(rxBuf), 0,
                                             reinterpret_cast<sockaddr*>(&src), &slen);
                if (n <= 0) break;
                HandleControlPacket(rxBuf, static_cast<std::size_t>(n), &src);
            }
        }
        if (fds[1].revents & POLLIN) {
            for (;;) {
                sockaddr_in src{};
                socklen_t slen = sizeof(src);
                const ssize_t n = ::recvfrom(mediaSock_, rxBuf, sizeof(rxBuf), 0,
                                             reinterpret_cast<sockaddr*>(&src), &slen);
                if (n <= 0) break;
                HandleMediaPacket(rxBuf, static_cast<std::size_t>(n), &src);
            }
        }

        PumpVideoAndAudio();
        PumpSaveTransfers();

        const std::int64_t nowMs = NowMs();
        if (nowMs - lastGovernorTickMs >= 1000) {
            lastGovernorTickMs = nowMs;
            int activeGuests = 0;
            int lowestPrioritySlot = 0;
            float minFps = 1e9f;
            float maxP95 = 0.0f;
            float maxLatency = 0.0f;
            float maxLoss = 0.0f;
            int maxEncQueue = 0;
            int encFailures = 0;

            if (hostEmu_) {
                const float hFps = hostEmu_->GetCurrentEmuFps();
                const float hP95 = hostEmu_->GetCurrentFrameTimeP95Ms();
                if (hFps > 0.0f) minFps = std::min(minFps, hFps);
                maxP95 = std::max(maxP95, hP95);
            }
            for (auto& gp : guests_) {
                GuestSlot& g = *gp;
                if (!g.ready.load(std::memory_order_acquire)) continue;
                ++activeGuests;
                if (g.slot > lowestPrioritySlot) lowestPrioritySlot = g.slot;
                if (g.emu) {
                    const float eFps = g.emu->GetCurrentEmuFps();
                    const float eP95 = g.emu->GetCurrentFrameTimeP95Ms();
                    if (eFps > 0.0f) minFps = std::min(minFps, eFps);
                    maxP95 = std::max(maxP95, eP95);
                }
                maxLatency = std::max(maxLatency, g.rttMs);
                maxLoss = std::max(maxLoss, g.sendLossPercent);
                if (g.h264Enabled) {
                    maxEncQueue = std::max(maxEncQueue, static_cast<int>(g.h264Encoder.PendingFrames()));
                }
                if (g.h264Encoder.IsErrored()) ++encFailures;
            }
            if (minFps > 1e8f) minFps = 60.0f;

            const float headroom = [&]() {
                const std::uint32_t bits = static_cast<std::uint32_t>(thermalHeadroomBits_.load(std::memory_order_acquire));
                float h = -1.0f;
                std::memcpy(&h, &bits, sizeof(h));
                return h;
            }();
            const int thermalHint = thermalStatusHint_.load(std::memory_order_acquire);
            const SystemMetricsSnapshot sys = SampleSystemMetrics(
                thermalHint, false, headroom, thermalHint < 0);
            lastMinFps = minFps;
            lastMaxP95 = maxP95;
            lastMaxLatency = maxLatency;
            lastMaxLoss = maxLoss;
            lastThermal = sys.thermalStatus;

            if (activeGuests == 0) {
                if (!acceptJoins_.load(std::memory_order_relaxed)) {
                    governor_.Reset();
                    currentBitrateKbps_ = cfg_.initialBitrateKbps > 0
                        ? cfg_.initialBitrateKbps
                        : SelectDefaultHostBitrateKbps(cfg_.guestCount);
                    acceptJoins_.store(true, std::memory_order_release);
                }
            } else if (nowMs - lastGuestJoinMs_.load(std::memory_order_acquire) >= 10000) {
                // Evita degradar bitrate de golpe en 3 s ante un unico micro-pico: ante carga leve
                // se evalua cada 5 s; ante eventos severos (termico >= 3, fps < 40, perdida > 10%) se evalua al instante.
                const bool severeNow = (sys.thermalStatus >= 3) || (minFps < 40.0f) ||
                                       (encFailures > 0) || (maxLoss > 10.0f);
                const bool shouldObserve = severeNow || lastGovernorObserveMs == 0 ||
                                           (nowMs - lastGovernorObserveMs >= 5000);
                if (shouldObserve) {
                    lastGovernorObserveMs = nowMs;
                    // Esperar 10 s tras la carga de la ROM del invitado para no castigar el arranque.
                    GovernorInput gin{};
                    gin.nowMs = nowMs;
                    gin.minFps = minFps;
                    gin.frameP95Ms = maxP95;
                    gin.thermalStatus = sys.thermalStatus;
                    gin.thermalHeadroom = headroom;
                    gin.encoderQueue = maxEncQueue;
                    gin.encoderOpenFailures = encFailures;
                    gin.latencyMs = maxLatency;
                    gin.lossPercent = maxLoss;
                    gin.activeGuests = activeGuests;
                    gin.lowestPrioritySlot = lowestPrioritySlot;
                    gin.singlePlayer = false;

                    const GovernorDecision dec = governor_.Observe(gin);
                    acceptJoins_.store(dec.acceptJoins, std::memory_order_release);

                    if (dec.changed) {
                        if (dec.bitrateKbps != currentBitrateKbps_ && dec.bitrateKbps > 0) {
                            currentBitrateKbps_ = dec.bitrateKbps;
                            for (auto& gp : guests_) {
                                if (gp->h264Enabled && gp->h264Encoder.IsOpen()) {
                                    gp->h264Encoder.SetBitrate(currentBitrateKbps_);
                                }
                            }
                        }
                        if (dec.disconnectLowestPriority && dec.disconnectSlot >= 1 &&
                            static_cast<std::size_t>(dec.disconnectSlot) <= guests_.size()) {
                            GuestSlot& victim = *guests_[static_cast<std::size_t>(dec.disconnectSlot - 1)];
                            ErrorBody err{};
                            err.code = 3;
                            std::strncpy(err.message, "Desconectado por carga/calor", sizeof(err.message) - 1);
                            SendControl(controlSock_, victim.ctrlAddr, PacketType::Error,
                                        static_cast<std::uint8_t>(victim.slot), session_, ++ctrlSeq_, err);
                            ReleaseSlot(victim);
                        }
                        auto newEvents = governor_.DrainEvents();
                        for (const auto& ev : newEvents) {
                            MP_LOGI("Governor [%s]: %s", GovernorEventKindName(ev.kind), ev.summary.c_str());
                            lastGovNotice = ev.summary;
                            lastGovNoticeEs = ev.summaryEs;
                        }
                        if (!newEvents.empty()) {
                            std::lock_guard<std::mutex> elk(eventsMutex_);
                            pendingEvents_.insert(pendingEvents_.end(), newEvents.begin(), newEvents.end());
                            if (pendingEvents_.size() > 512) {
                                pendingEvents_.erase(pendingEvents_.begin(),
                                                     pendingEvents_.begin() + (pendingEvents_.size() - 512));
                            }
                        }
                    }
                }
            }
        }
        if (nowMs - lastStatusUpdateMs >= 250) {
            lastStatusUpdateMs = nowMs;
            int connected = 0;
            std::lock_guard<std::mutex> lk(statusMutex_);
            cachedStatus_.acceptJoins = acceptJoins_.load(std::memory_order_acquire);
            cachedStatus_.governorLoadStage = governor_.LoadStage();
            cachedStatus_.governorBitrateKbps = currentBitrateKbps_;
            cachedStatus_.governorLastNotice = lastGovNotice;
            cachedStatus_.governorLastNoticeEs = lastGovNoticeEs;
            cachedStatus_.minFps = lastMinFps;
            cachedStatus_.frameP95Ms = lastMaxP95;
            cachedStatus_.maxLatencyMs = lastMaxLatency;
            cachedStatus_.maxLossPercent = lastMaxLoss;
            cachedStatus_.thermalStatus = lastThermal;
            cachedStatus_.slots.resize(guests_.size());
            for (std::size_t i = 0; i < guests_.size(); ++i) {
                const GuestSlot& g = *guests_[i];
                HostSlotStatus& s = cachedStatus_.slots[i];
                s.slot = g.slot;
                s.connected = g.occupied.load(std::memory_order_acquire);
                s.ready = g.ready.load(std::memory_order_acquire);
                s.clientIp = g.clientIp;
                s.clientName = g.clientName.empty() ? ("P" + std::to_string(g.slot + 1)) : g.clientName;
                s.rttMs = g.rttMs;
                s.fps = g.fps;
                s.kbps = g.kbps;
                s.skippedFrames = g.skippedFrames.load(std::memory_order_relaxed);
                s.dirtyTilesLast = g.dirtyTilesLast;
                const std::uint32_t nextId = g.nextFrameId.load(std::memory_order_relaxed);
                const std::uint32_t latest = nextId > 1 ? nextId - 1 : 0;
                const std::uint32_t ack = g.lastAckVideo.load(std::memory_order_relaxed);
                s.videoCodec = g.h264Enabled ? "h264" : "raw";
                s.audioCodec = cfg_.delegateAudioSpu ? "spu" : "adpcm";
                s.videoFallback = g.videoFallback.load(std::memory_order_relaxed);
                s.audioFallback = g.audioFallback;
                s.encoderName = g.encoderName;
                s.convertMs = g.convertMs;
                s.h264Frames = g.h264Frames;
                s.videoError = g.videoError;
                s.unackedFrames = latest > ack ? latest - ack : 0;
                if (s.ready) ++connected;
            }
            cachedStatus_.connectedGuests = connected;
        }
    }
#endif
}

// =============================================================================
// OfflineClientSession
// =============================================================================

OfflineClientSession::OfflineClientSession()
    : frame565_(kFrameBytes, 0),
      audioRing_(kAudioRingFrames * 2, 0) {}

OfflineClientSession::~OfflineClientSession() {
    discovering_.store(false, std::memory_order_release);
    if (discoverThread_.joinable()) discoverThread_.join();
    Disconnect(false);
}

void OfflineClientSession::CloseSockets() noexcept {
#if defined(__linux__) || defined(__ANDROID__)
    if (controlSock_ >= 0) { ::close(controlSock_); controlSock_ = -1; }
    if (mediaSock_ >= 0) { ::close(mediaSock_); mediaSock_ = -1; }
#endif
}

void OfflineClientSession::SetFrameCallback(Frame565Callback cb) {
    std::lock_guard<std::mutex> lk(cbMutex_);
    frameCb_ = std::move(cb);
}

void OfflineClientSession::SetVideoSurface(void* nativeWindow) {
    bool requestKf = false;
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (videoSurface_ == nativeWindow) return;
        if (h264Decoder_) {
            h264Decoder_->Close();
            h264Decoder_.reset();
            requestKf = (state_.load(std::memory_order_acquire) == 3 && !videoFallback_);
        }
        decoderName_.clear();
        h264HaveKeyframe_ = false;
        h264StallSinceMs_ = 0;
        h264InFlight_ = 0;
        videoSurface_ = nativeWindow;
    }
    if (requestKf) {
        needKeyframeReq_.store(true, std::memory_order_release);
    }
}

void OfflineClientSession::SetVideoReadyCallback(VideoReadyCallback cb) {
    std::lock_guard<std::mutex> lk(videoCbMutex_);
    videoReadyCb_ = std::move(cb);
}

void OfflineClientSession::StartDiscovery(std::uint16_t controlPort) {
#if defined(__linux__) || defined(__ANDROID__)
    discovering_.store(false, std::memory_order_release);
    if (discoverThread_.joinable()) discoverThread_.join();
    {
        std::lock_guard<std::mutex> lk(roomsMutex_);
        discoveredRooms_.clear();
    }
    discovering_.store(true, std::memory_order_release);
    discoverThread_ = std::thread([this, controlPort] { DiscoveryLoop(controlPort); });
#else
    (void)controlPort;
#endif
}

std::vector<DiscoveredRoom> OfflineClientSession::GetDiscoveredRooms() const {
    std::lock_guard<std::mutex> lk(roomsMutex_);
    return discoveredRooms_;
}

void OfflineClientSession::DiscoveryLoop(std::uint16_t controlPort) {
#if defined(__linux__) || defined(__ANDROID__)
    const int fd = OpenUdpSocket(0, 64 * 1024, true);
    if (fd < 0) {
        discovering_.store(false, std::memory_order_release);
        return;
    }
    const std::uint32_t nonce = static_cast<std::uint32_t>(Random64() & 0xFFFFFFFFu);
    const auto targets = CollectBroadcastTargets(controlPort);
    DiscoverBody req{};
    req.clientNonce = nonce;
    req.roomId = 0;
    req.resumeToken = 0;
    req.controlPort = controlPort;
    req.version = kVersion;

    const std::int64_t startMs = NowMs();
    std::int64_t lastSendMs = 0;
    std::uint8_t rxBuf[kUdpPayloadMax];
    while (discovering_.load(std::memory_order_acquire) && (NowMs() - startMs) < 3000) {
        const std::int64_t nowMs = NowMs();
        if (nowMs - lastSendMs >= 500) {
            lastSendMs = nowMs;
            for (const auto& t : targets) {
                SendControl(fd, t, PacketType::Discover, 0, 0, 0, req);
            }
        }
        pollfd pfd{fd, POLLIN, 0};
        if (::poll(&pfd, 1, 50) > 0 && (pfd.revents & POLLIN)) {
            sockaddr_in src{};
            socklen_t slen = sizeof(src);
            const ssize_t n = ::recvfrom(fd, rxBuf, sizeof(rxBuf), 0,
                                         reinterpret_cast<sockaddr*>(&src), &slen);
            if (n > 0) {
                OfferBody offer{};
                if (ValidateOfferBody(rxBuf, static_cast<std::size_t>(n), offer) &&
                    offer.clientNonce == nonce) {
                    DiscoveredRoom room{};
                    room.hostIp = AddrToIp(src);
                    room.hostName = ReadPlayerName(offer.hostName, room.hostIp);
                    room.roomId = offer.roomId;
                    room.session = offer.session;
                    room.romHash = offer.romHash;
                    room.freeMask = offer.freeMask;
                    room.keyframeMs = offer.keyframeMs;
                    room.mediaPort = offer.mediaPort;
                    room.profile = offer.profile;
                    room.lastSeenMs = nowMs;
                    std::lock_guard<std::mutex> lk(roomsMutex_);
                    bool updated = false;
                    for (auto& existing : discoveredRooms_) {
                        if (existing.roomId == room.roomId && existing.hostIp == room.hostIp) {
                            existing = room;
                            updated = true;
                            break;
                        }
                    }
                    if (!updated) discoveredRooms_.push_back(room);
                }
            }
        }
    }
    ::close(fd);
    discovering_.store(false, std::memory_order_release);
#endif
}

bool OfflineClientSession::Connect(const Config& cfg, std::uint64_t roomId, std::string* outError) {
    Disconnect(false);
#if !defined(__linux__) && !defined(__ANDROID__)
    (void)cfg; (void)roomId;
    if (outError) *outError = "Multijugador LAN no soportado en esta plataforma";
    return false;
#else
    discovering_.store(false, std::memory_order_release);
    if (discoverThread_.joinable()) discoverThread_.join();

    cfg_ = cfg;
    if (cfg_.hostIp.empty()) {
        if (outError) *outError = "IP del Host vacia";
        state_.store(4, std::memory_order_release);
        return false;
    }

    sockaddr_in ctrlAddr{};
    ctrlAddr.sin_family = AF_INET;
    ctrlAddr.sin_port = htons(cfg_.controlPort);
    if (::inet_pton(AF_INET, cfg_.hostIp.c_str(), &ctrlAddr.sin_addr) != 1) {
        if (outError) *outError = "IPv4 invalida";
        state_.store(4, std::memory_order_release);
        return false;
    }
    std::memcpy(hostCtrlAddr_, &ctrlAddr, sizeof(ctrlAddr));

    controlSock_ = OpenUdpSocket(0, cfg_.socketBufferBytes, false);
    mediaSock_ = OpenUdpSocket(cfg_.mediaPort, cfg_.socketBufferBytes, false, &localMediaPort_);
    if (controlSock_ < 0 || mediaSock_ < 0) {
        CloseSockets();
        if (outError) *outError = "No se pudieron abrir los sockets UDP locales";
        state_.store(4, std::memory_order_release);
        return false;
    }

    state_.store(2, std::memory_order_release);
    clientNonce_ = static_cast<std::uint32_t>(Random64() & 0xFFFFFFFFu);
    if (clientNonce_ == 0) clientNonce_ = 1;
    roomId_ = roomId;

    JoinReqBody req{};
    req.roomId = roomId_;
    req.session = 0;
    req.clientNonce = clientNonce_;
    req.mediaPort = localMediaPort_;
    req.capabilities = kCapGles3 | kCapDirectRgb565 | kCapClientSpu;
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (videoSurface_ != nullptr) req.capabilities |= kCapH264;
    }
    req.requestedSlot = 0;
    req.reserved = 0;
    CopyPlayerName(req.playerName, cfg_.playerName);
    req.firmwareLanguage = static_cast<std::uint8_t>(std::clamp(cfg_.firmwareLanguage, 0, 5));
    req.firmwareFavoriteColor = static_cast<std::uint8_t>(std::clamp(cfg_.firmwareFavoriteColor, 0, 15));
    req.firmwareBirthdayMonth = static_cast<std::uint8_t>(std::clamp(cfg_.firmwareBirthdayMonth, 1, 12));
    req.firmwareBirthdayDay = static_cast<std::uint8_t>(std::clamp(cfg_.firmwareBirthdayDay, 1, 31));
    req.videoFlags = static_cast<std::uint8_t>(
        (cfg_.threadedRender ? 0x01u : 0x00u) |
        (cfg_.edgeMarkingEnabled ? 0x02u : 0x00u) |
        (cfg_.depth16Bit ? 0x04u : 0x00u));
    req.frameSkipMode = static_cast<std::uint8_t>(std::clamp(cfg_.frameSkipMode, 0, 2));
    req.maxFrameSkips = static_cast<std::uint8_t>(std::clamp(cfg_.maxFrameSkips, 0, 9));
    req.pad0 = 0;

    bool accepted = false;
    std::uint8_t rxBuf[kUdpPayloadMax];
    const std::int64_t deadlineMs = NowMs() + 3000;
    std::int64_t lastSendMs = 0;
    while (NowMs() < deadlineMs) {
        const std::int64_t nowMs = NowMs();
        if (nowMs - lastSendMs >= 250) {
            lastSendMs = nowMs;
            SendControl(controlSock_, ctrlAddr, PacketType::JoinReq, 0, 0, ++ctrlSeq_, req);
        }
        pollfd pfd{controlSock_, POLLIN, 0};
        if (::poll(&pfd, 1, 25) > 0 && (pfd.revents & POLLIN)) {
            sockaddr_in src{};
            socklen_t slen = sizeof(src);
            const ssize_t n = ::recvfrom(controlSock_, rxBuf, sizeof(rxBuf), 0,
                                         reinterpret_cast<sockaddr*>(&src), &slen);
            if (n <= 0) continue;
            PacketHeader h{};
            if (!ParseHeader(rxBuf, static_cast<std::size_t>(n), h)) continue;
            if (h.type == static_cast<std::uint8_t>(PacketType::Error) && h.bodySize == sizeof(ErrorBody)) {
                ErrorBody err{};
                std::memcpy(&err, rxBuf + sizeof(PacketHeader), sizeof(err));
                err.message[sizeof(err.message) - 1] = '\0';
                lastError_ = err.message;
                if (outError) *outError = lastError_;
                CloseSockets();
                state_.store(4, std::memory_order_release);
                return false;
            }
            JoinAcceptBody acc{};
            if (ValidateJoinAcceptBody(rxBuf, static_cast<std::size_t>(n), acc) &&
                acc.clientNonce == clientNonce_) {
                roomId_ = acc.roomId;
                session_ = acc.session;
                resumeToken_ = acc.resumeToken;
                slot_ = acc.slot;
                hostName_ = ReadPlayerName(acc.hostName, cfg_.hostIp);
                audioDelegatedSpu_.store(acc.audioCodec == static_cast<std::uint8_t>(AudioCodec::ClientSpu),
                                         std::memory_order_release);
                accepted = true;
                break;
            }
        }
    }

    if (!accepted) {
        lastError_ = "Sin respuesta del Host LAN";
        MP_LOGE("Cliente: sin respuesta JoinAccept de %s:%u (roomId=%llu)",
                cfg_.hostIp.c_str(), cfg_.controlPort,
                static_cast<unsigned long long>(roomId_));
        if (outError) *outError = lastError_;
        CloseSockets();
        state_.store(4, std::memory_order_release);
        return false;
    }

    sockaddr_in mediaAddr = ctrlAddr;
    mediaAddr.sin_port = htons(kMediaPort);
    std::memcpy(hostMediaAddr_, &mediaAddr, sizeof(mediaAddr));

    startSeen_.store(false, std::memory_order_release);
    lastReadyTxMs_ = NowMs();
    SendHeaderOnly(controlSock_, ctrlAddr, PacketType::JoinConfirm, slot_, session_, ++ctrlSeq_);
    SendHeaderOnly(controlSock_, ctrlAddr, PacketType::Ready, slot_, session_, ++ctrlSeq_);

    reassembler_.Reset();
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (h264Decoder_) {
            h264Decoder_->Close();
            h264Decoder_.reset();
        }
        decoderName_.clear();
        h264HaveKeyframe_ = false;
        h264StallSinceMs_ = 0;
        h264InFlight_ = 0;
        lastH264SubmitMs_ = 0;
        lastH264DrainMs_ = 0;
        videoH264Seen_ = false;
        videoFallback_ = false;
        videoFallbackSent_ = false;
        videoError_.clear();
    }
    needKeyframeReq_.store(false, std::memory_order_release);
    renderedFramesTick_.store(0, std::memory_order_relaxed);
    audioFallback_ = false;
    h264DecodedFrames_.store(0, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(statusMutex_);
        status_.videoCodec = "raw";
        status_.audioCodec = audioDelegatedSpu_.load(std::memory_order_relaxed) ? "spu" : "adpcm";
        status_.videoFallback = false;
        status_.audioFallback = false;
        status_.decoderName.clear();
        status_.videoError.clear();
    }
    for (auto& h : held_) h.used = false;
    for (auto& t : nackTrack_) t.used = false;
    std::fill(frame565_.begin(), frame565_.end(), 0);
    lastVideoFrameId_.store(0, std::memory_order_release);
    lastAudioSeq_.store(0, std::memory_order_release);
    hasAudioSeq_ = false;
    expectedAudioSeq_ = 0;
    loggedFirstKf_ = false;
    audioWrite_.store(0, std::memory_order_relaxed);
    audioRead_.store(0, std::memory_order_relaxed);
    audioPrimed_.store(false, std::memory_order_release);
    audioFadeInRemaining_ = 0;
    lastAudioL_ = 0;
    lastAudioR_ = 0;
    resamplePrimed_ = false;
    resampleFracQ16_ = 0;
    spuSmoothL_ = 0;
    spuSmoothR_ = 0;
    saveTransferred_.store(false, std::memory_order_relaxed);
    saveDoneFlag_.store(false, std::memory_order_relaxed);
    lastHostRxMs_.store(NowMs(), std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(statusMutex_);
        lastError_.clear();
        status_.lastError.clear();
        status_.state = 3;
    }
    running_.store(true, std::memory_order_release);
    state_.store(3, std::memory_order_release);
    netThread_ = std::thread([this] { NetworkLoop(); });
    MP_LOGI("Cliente conectado como P%d a %s (session=%u, spuDelegate=%d)",
            slot_ + 1, cfg_.hostIp.c_str(), session_, audioDelegatedSpu_.load() ? 1 : 0);
    return true;
#endif
}

void OfflineClientSession::Disconnect(bool requestSave) {
#if defined(__linux__) || defined(__ANDROID__)
    if (running_.load(std::memory_order_acquire) && controlSock_ >= 0 && slot_ > 0) {
        sockaddr_in ctrlAddr{};
        std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
        LeaveBody lb{};
        lb.flags = (requestSave && cfg_.wantSaveOnLeave && !cfg_.saveOutputPath.empty()) ? kLeaveWantSave : 0;
        // Leave es UDP: se reenvia. El Host ignora los repetidos (ya libera o ya guarda).
        for (int i = 0; i < 3; ++i) {
            SendControl(controlSock_, ctrlAddr, PacketType::Leave, slot_, session_, ++ctrlSeq_, lb);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (lb.flags & kLeaveWantSave) {
            const std::int64_t waitEnd = NowMs() + 1500;
            std::int64_t nextTxMs = NowMs() + 200;
            while (!saveDoneFlag_.load(std::memory_order_acquire) && NowMs() < waitEnd) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                if (NowMs() >= nextTxMs) {
                    nextTxMs = NowMs() + 200;
                    SendControl(controlSock_, ctrlAddr, PacketType::Leave, slot_, session_, ++ctrlSeq_, lb);
                }
            }
        }
    }
    running_.store(false, std::memory_order_release);
    if (netThread_.joinable()) netThread_.join();
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (h264Decoder_) {
            h264Decoder_->Close();
            h264Decoder_.reset();
        }
        decoderName_.clear();
        h264HaveKeyframe_ = false;
        h264InFlight_ = 0;
    }
    CloseSockets();
    lastHostRxMs_.store(0, std::memory_order_release);
    saveReceiving_ = false;
    saveWire_.clear();
    saveWire_.shrink_to_fit();
    saveChunkGot_.clear();
    saveChunkGot_.shrink_to_fit();
    state_.store(0, std::memory_order_release);
#else
    (void)requestSave;
#endif
}

void OfflineClientSession::SetButtons(std::uint32_t pressedMask) noexcept {
    buttons_.store(pressedMask & 0x0FFFu, std::memory_order_release);
}

void OfflineClientSession::SetTouch(int x, int y, bool down) noexcept {
    touchX_.store(std::clamp(x, 0, static_cast<int>(kScreenW) - 1), std::memory_order_relaxed);
    touchY_.store(std::clamp(y, 0, static_cast<int>(kScreenH) - 1), std::memory_order_relaxed);
    touching_.store(down, std::memory_order_release);
}

void OfflineClientSession::SetLidClosed(bool closed) noexcept {
    lidClosed_.store(closed, std::memory_order_release);
}

void OfflineClientSession::SendInputPacket() {
#if defined(__linux__) || defined(__ANDROID__)
    InputState st{};
    st.buttons = static_cast<std::uint16_t>(buttons_.load(std::memory_order_acquire) & 0x0FFFu);
    st.touchX = static_cast<std::uint8_t>(touchX_.load(std::memory_order_relaxed));
    st.touchY = static_cast<std::uint8_t>(touchY_.load(std::memory_order_relaxed));
    st.flags = static_cast<std::uint8_t>(
        (touching_.load(std::memory_order_acquire) ? 0x01u : 0x00u) |
        (lidClosed_.load(std::memory_order_acquire) ? 0x02u : 0x00u));

    inputHistory_[2] = inputHistory_[1];
    inputHistory_[1] = inputHistory_[0];
    inputHistory_[0] = st;

    InputPacket pkt{};
    pkt.h = MakeHeader(PacketType::Input, slot_, session_, static_cast<std::uint16_t>(inputSeq_),
                       sizeof(InputPacket) - sizeof(PacketHeader));
    pkt.inputSeq = ++inputSeq_;
    pkt.ackVideo = lastVideoFrameId_.load(std::memory_order_acquire);
    pkt.ackAudio = static_cast<std::uint16_t>(lastAudioSeq_.load(std::memory_order_relaxed));
    pkt.state[0] = inputHistory_[0];
    pkt.state[1] = inputHistory_[1];
    pkt.state[2] = inputHistory_[2];

    sockaddr_in mediaAddr{};
    std::memcpy(&mediaAddr, hostMediaAddr_, sizeof(mediaAddr));
    ::sendto(mediaSock_, &pkt, sizeof(pkt), 0,
             reinterpret_cast<const sockaddr*>(&mediaAddr), sizeof(mediaAddr));
#endif
}

void OfflineClientSession::SendPingPacket(std::int64_t nowNs) {
#if defined(__linux__) || defined(__ANDROID__)
    PingBody ping{};
    ping.nonce = ++pingNonce_;
    ping.sentNs = static_cast<std::uint64_t>(nowNs);
    lastPingSentNs_ = nowNs;
    sockaddr_in ctrlAddr{};
    std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
    SendControl(controlSock_, ctrlAddr, PacketType::Ping, slot_, session_, ++ctrlSeq_, ping);
#else
    (void)nowNs;
#endif
}

void OfflineClientSession::SendKeyframeReq() {
#if defined(__linux__) || defined(__ANDROID__)
    const std::int64_t nowMs = NowMs();
    if (nowMs - lastKeyframeReqMs_ < 250) return;
    lastKeyframeReqMs_ = nowMs;
    KeyframeReqBody req{};
    req.lastGoodFrameId = lastVideoFrameId_.load(std::memory_order_acquire);
    sockaddr_in ctrlAddr{};
    std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
    SendControl(controlSock_, ctrlAddr, PacketType::KeyframeReq, slot_, session_, ++ctrlSeq_, req);
    std::lock_guard<std::mutex> lk(statusMutex_);
    ++status_.keyframeRequests;
#endif
}

void OfflineClientSession::SendFallback(PacketType type, std::uint32_t lastId, std::uint8_t reason) {
#if defined(__linux__) || defined(__ANDROID__)
    if (controlSock_ < 0 || slot_ == 0 || session_ == 0) return;
    FallbackBody fb{};
    fb.lastId = lastId;
    fb.reason = reason;
    sockaddr_in ctrlAddr{};
    std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
    SendControl(controlSock_, ctrlAddr, type, slot_, session_, ++ctrlSeq_, fb);
#else
    (void)type; (void)lastId; (void)reason;
#endif
}

void OfflineClientSession::HandleVideoFallback(const char* reason) {
#if defined(__linux__) || defined(__ANDROID__)
    if (videoFallback_) return;
    videoFallback_ = true;
    videoError_ = (reason && *reason) ? reason : "Fallback de video H.264";
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (h264Decoder_) {
            h264Decoder_->Close();
            h264Decoder_.reset();
        }
        decoderName_.clear();
        h264HaveKeyframe_ = false;
        h264StallSinceMs_ = 0;
        h264InFlight_ = 0;
    }
    loggedFirstKf_ = false;
    MP_LOGE("Cliente P%d fallback H.264 -> pipeline Raw/Lz4: %s",
            slot_ + 1, videoError_.c_str());
    if (!videoFallbackSent_) {
        videoFallbackSent_ = true;
        SendFallback(PacketType::VideoFallback, lastVideoFrameId_.load(std::memory_order_relaxed), 1);
    }
    std::lock_guard<std::mutex> lk(statusMutex_);
    status_.videoCodec = "raw";
    status_.videoFallback = true;
    status_.videoError = videoError_;
#else
    (void)reason;
#endif
}

bool OfflineClientSession::EnsureH264Decoder() {
#if defined(__linux__) || defined(__ANDROID__)
    std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
    if (h264Decoder_ && h264Decoder_->IsOpen()) return true;
    if (videoSurface_ == nullptr) {
        videoError_ = "Sin superficie de video para decoder H.264";
        return false;
    }
    auto dec = std::make_unique<HardwareH264Decoder>();
    std::string err;
    if (!dec->Open(videoSurface_, kH264Width, kH264Height, cfg_.preferredDecoderName, &err,
                   cfg_.decoderLowLatency)) {
        if (cfg_.preferredDecoderName.empty() ||
            !dec->Open(videoSurface_, kH264Width, kH264Height, "", &err, cfg_.decoderLowLatency)) {
            videoError_ = err.empty() ? "No se pudo abrir decoder H.264" : err;
            if (!dec->LastError().empty()) videoError_ = dec->LastError();
            dec->Close();
            return false;
        }
    }
    decoderName_ = dec->CodecName();
    if (decoderName_.empty()) decoderName_ = "video/avc";
    h264Decoder_ = std::move(dec);
    MP_LOGI("Cliente P%d decoder H.264 abierto: %s",
            slot_ + 1, decoderName_.c_str());
    return true;
#else
    return false;
#endif
}

void OfflineClientSession::DrainH264Decoder() {
#if defined(__linux__) || defined(__ANDROID__)
    int rendered = 0;
    std::string error;
    std::string decName;
    bool notifyFirst = false;
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (!h264Decoder_ || !h264Decoder_->IsOpen() || videoFallback_) return;
        rendered = h264Decoder_->Drain(8);
        if (rendered < 0 || h264Decoder_->IsErrored()) {
            error = h264Decoder_->LastError().empty()
                        ? "Decoder H.264 fallo"
                        : h264Decoder_->LastError();
            h264Decoder_->Close();
            h264Decoder_.reset();
            decoderName_.clear();
            h264HaveKeyframe_ = false;
            h264StallSinceMs_ = 0;
            h264InFlight_ = 0;
            videoError_ = error;
            rendered = -1;
        } else {
            h264InFlight_ = std::max(0, h264InFlight_ - rendered);
            lastH264DrainMs_ = NowMs();
            if (rendered > 0) {
                decName = h264Decoder_->CodecName();
                decoderName_ = decName;
                if (!loggedFirstKf_) {
                    loggedFirstKf_ = true;
                    notifyFirst = true;
                }
            }
        }
    }
    if (rendered < 0) {
        HandleVideoFallback(error.c_str());
        return;
    }
    if (rendered > 0) {
        h264DecodedFrames_.fetch_add(static_cast<std::uint32_t>(rendered),
                                     std::memory_order_relaxed);
        renderedFramesTick_.fetch_add(static_cast<std::uint32_t>(rendered),
                                      std::memory_order_relaxed);
        if (notifyFirst) {
            MP_LOGI("Cliente H.264 primer frame renderizado fid=%u decoder=%s",
                    lastVideoFrameId_.load(std::memory_order_relaxed), decName.c_str());
        }
        VideoReadyCallback cb;
        {
            std::lock_guard<std::mutex> lk(videoCbMutex_);
            cb = videoReadyCb_;
        }
        if (cb) cb();
    }
#endif
}

bool OfflineClientSession::ApplyH264Frame(const ReassembledVideo& frame) {
#if defined(__linux__) || defined(__ANDROID__)
    if (frame.codec != VideoCodec::H264 || frame.rawPayload.empty()) return false;
    if (!EnsureH264Decoder()) {
        std::string err;
        {
            std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
            err = videoError_;
        }
        HandleVideoFallback(err.c_str());
        return false;
    }

    int rendered = 0;
    bool transientBusy = false;
    bool needFallback = false;
    std::string error;
    std::string decName;
    bool logFirstRender = false;
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (!h264Decoder_ || !h264Decoder_->IsOpen()) {
            needFallback = true;
            error = "Decoder H.264 no disponible";
        } else {
            // Drenar salidas pendientes solo si hay frames en vuelo (evita IPC HwBinder innecesario).
            const int preRendered = (h264InFlight_ > 0) ? h264Decoder_->Drain(8) : 0;
            if (preRendered < 0 || h264Decoder_->IsErrored()) {
                needFallback = true;
                error = h264Decoder_->LastError().empty()
                            ? "Decoder H.264 fallo"
                            : h264Decoder_->LastError();
            } else {
                rendered += preRendered;
                h264InFlight_ = std::max(0, h264InFlight_ - preRendered);
                const std::int64_t ptsUs = static_cast<std::int64_t>(frame.frameId) * 16667LL;
                bool submitted = h264Decoder_->Submit(
                    frame.rawPayload.data(), frame.rawPayload.size(), ptsUs, 0);
                if (!submitted && !h264Decoder_->IsErrored()) {
                    // Backpressure transitorio (AMEDIACODEC_INFO_TRY_AGAIN_LATER): drenar y reintentar.
                    const int retryDrain = h264Decoder_->Drain(8);
                    if (retryDrain < 0 || h264Decoder_->IsErrored()) {
                        needFallback = true;
                        error = h264Decoder_->LastError().empty()
                                    ? "Decoder H.264 fallo"
                                    : h264Decoder_->LastError();
                    } else {
                        rendered += retryDrain;
                        h264InFlight_ = std::max(0, h264InFlight_ - retryDrain);
                        submitted = h264Decoder_->Submit(
                            frame.rawPayload.data(), frame.rawPayload.size(), ptsUs, 2000);
                    }
                }
                if (!needFallback) {
                    if (!submitted) {
                        if (h264Decoder_->IsErrored()) {
                            needFallback = true;
                            error = h264Decoder_->LastError().empty()
                                        ? "Submit H.264 fallo"
                                        : h264Decoder_->LastError();
                        } else {
                            // No cerrar el decoder por TRY_AGAIN_LATER puntual; solo hacer fallback si
                            // el bloqueo dura >2500 ms seguidos.
                            const std::int64_t nowMs = NowMs();
                            if (h264StallSinceMs_ == 0) h264StallSinceMs_ = nowMs;
                            if (nowMs - h264StallSinceMs_ >= 2500) {
                                needFallback = true;
                                error = "Decoder H.264 sin buffers de entrada (>2.5 s)";
                            } else {
                                transientBusy = true;
                                h264HaveKeyframe_ = false;
                            }
                        }
                    } else {
                        h264StallSinceMs_ = 0;
                        ++h264InFlight_;
                        lastH264SubmitMs_ = NowMs();
                        const int postRendered = h264Decoder_->Drain(8);
                        if (postRendered < 0 || h264Decoder_->IsErrored()) {
                            needFallback = true;
                            error = h264Decoder_->LastError().empty()
                                        ? "Decoder H.264 fallo"
                                        : h264Decoder_->LastError();
                        } else {
                            rendered += postRendered;
                            h264InFlight_ = std::max(0, h264InFlight_ - postRendered);
                        }
                    }
                }
            }
            if (needFallback) {
                if (h264Decoder_) {
                    h264Decoder_->Close();
                    h264Decoder_.reset();
                }
                decoderName_.clear();
                h264HaveKeyframe_ = false;
                h264StallSinceMs_ = 0;
                h264InFlight_ = 0;
                videoError_ = error.empty() ? "Decoder H.264 fallo" : error;
            } else {
                decName = h264Decoder_->CodecName();
                decoderName_ = decName;
                videoError_.clear();
                if (rendered > 0 && !loggedFirstKf_) {
                    loggedFirstKf_ = true;
                    logFirstRender = true;
                }
            }
        }
    }
    if (rendered > 0) {
        h264DecodedFrames_.fetch_add(static_cast<std::uint32_t>(rendered),
                                     std::memory_order_relaxed);
        renderedFramesTick_.fetch_add(static_cast<std::uint32_t>(rendered),
                                      std::memory_order_relaxed);
        if (logFirstRender) {
            MP_LOGI("Cliente H.264 primer frame renderizado fid=%u bytes=%zu decoder=%s",
                    frame.frameId, frame.rawPayload.size(), decName.c_str());
        }
        VideoReadyCallback cb;
        {
            std::lock_guard<std::mutex> lk(videoCbMutex_);
            cb = videoReadyCb_;
        }
        if (cb) cb();
    }
    if (needFallback) {
        if (error.empty()) error = "Decoder H.264 fallo";
        HandleVideoFallback(error.c_str());
        return false;
    }
    if (transientBusy) {
        needKeyframeReq_.store(true, std::memory_order_release);
        return true;
    }

    lastVideoFrameId_.store(frame.frameId, std::memory_order_release);
    if (frame.frameType == VideoFrameType::Keyframe) {
        SendInputPacket();
    }
    {
        std::lock_guard<std::mutex> sm(statusMutex_);
        status_.videoCodec = "h264";
        status_.decoderName = decName;
        status_.videoFallback = false;
        status_.videoError.clear();
    }
    return true;
#else
    (void)frame;
    return false;
#endif
}

void OfflineClientSession::HandleControlPacket(const std::uint8_t* data, std::size_t len) {
#if defined(__linux__) || defined(__ANDROID__)
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return;
    const auto type = static_cast<PacketType>(h.type);
    if (h.session == session_) {
        lastHostRxMs_.store(NowMs(), std::memory_order_release);
    }
    if (type == PacketType::Ping && h.bodySize == sizeof(PingBody)) {
        PingBody ping{};
        std::memcpy(&ping, data + sizeof(PacketHeader), sizeof(ping));
        sockaddr_in ctrlAddr{};
        std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
        SendControl(controlSock_, ctrlAddr, PacketType::Pong, slot_, session_, ++ctrlSeq_, ping);
        return;
    }
    if (type == PacketType::Pong && h.bodySize == sizeof(PingBody)) {
        PingBody pong{};
        std::memcpy(&pong, data + sizeof(PacketHeader), sizeof(pong));
        if (pong.nonce == pingNonce_) {
            const float rtt = static_cast<float>(NowNs() - static_cast<std::int64_t>(pong.sentNs)) / 1e6f;
            std::lock_guard<std::mutex> lk(statusMutex_);
            status_.rttMs = (status_.rttMs <= 0.0f) ? rtt : (status_.rttMs * 0.7f + rtt * 0.3f);
        }
        return;
    }
    if (type == PacketType::VideoFallback) {
        FallbackBody fb{};
        if (ValidateFallbackBody(data, len, fb)) {
            {
                std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
                if (h264Decoder_) {
                    h264Decoder_->Close();
                    h264Decoder_.reset();
                }
                decoderName_.clear();
                h264HaveKeyframe_ = false;
                h264StallSinceMs_ = 0;
                h264InFlight_ = 0;
                videoFallback_ = true;
                loggedFirstKf_ = false;
                videoError_ = "Host pidio fallback H.264 (reason=" +
                              std::to_string(static_cast<unsigned>(fb.reason)) + ")";
                MP_LOGE("Cliente P%d: Host desactivo H.264 (lastId=%u reason=%u) -> Raw/Lz4",
                        slot_ + 1, fb.lastId, fb.reason);
            }
            std::lock_guard<std::mutex> sl(statusMutex_);
            status_.videoCodec = "raw";
            status_.videoFallback = true;
            status_.videoError = videoError_;
        }
        return;
    }
    if (type == PacketType::AudioFallback) {
        FallbackBody fb{};
        if (ValidateFallbackBody(data, len, fb)) {
            audioFallback_ = true;
            MP_LOGI("Cliente P%d: Host desactivo audio delegado/AAC (lastId=%u reason=%u)",
                    slot_ + 1, fb.lastId, fb.reason);
            std::lock_guard<std::mutex> sl(statusMutex_);
            status_.audioFallback = true;
            status_.audioCodec = audioDelegatedSpu_.load(std::memory_order_relaxed) ? "spu" : "adpcm";
        }
        return;
    }
    if (type == PacketType::Start && h.session == session_) {
        startSeen_.store(true, std::memory_order_release);
        return;
    }
    if (type == PacketType::Error) {
        ErrorBody err{};
        if (h.bodySize == sizeof(ErrorBody)) {
            std::memcpy(&err, data + sizeof(PacketHeader), sizeof(err));
            err.message[sizeof(err.message) - 1] = '\0';
            const std::string msg = err.message[0] ? err.message : "Error del Host";
            {
                std::lock_guard<std::mutex> lk(statusMutex_);
                lastError_ = msg;
                status_.lastError = msg;
                if (err.code == 2 || err.code == 3) {
                    status_.state = 4;
                }
            }
            if (err.code == 2 || err.code == 3) {
                state_.store(4, std::memory_order_release);
                running_.store(false, std::memory_order_release);
            }
        }
        return;
    }
    if (type == PacketType::RoomClose) {
        {
            std::lock_guard<std::mutex> lk(statusMutex_);
            lastError_ = "El Host cerro la sala";
            status_.lastError = lastError_;
            status_.state = 5;
        }
        state_.store(5, std::memory_order_release);
        running_.store(false, std::memory_order_release);
        return;
    }
    if (type == PacketType::SaveBegin) {
        SaveBeginBody begin{};
        if (ValidateSaveBeginBody(data, len, begin)) HandleSaveBegin(begin);
        return;
    }
    if (type == PacketType::SaveChunk) {
        SaveChunkBody chunk{};
        if (ValidateSaveChunkBody(data, len, chunk, saveReceiving_ ? &saveBegin_ : nullptr)) {
            HandleSaveChunk(chunk);
        }
        return;
    }
    if (type == PacketType::SaveEnd) {
        SaveEndBody end{};
        if (ValidateSaveEndBody(data, len, end)) HandleSaveEnd(end);
        return;
    }
#else
    (void)data; (void)len;
#endif
}

void OfflineClientSession::HandleSaveBegin(const SaveBeginBody& body) {
    saveBegin_ = body;
    saveWire_.assign(body.wireSize, 0);
    saveTotalChunks_ = static_cast<std::uint32_t>((body.wireSize + body.chunkSize - 1) / body.chunkSize);
    saveChunkGot_.assign(saveTotalChunks_, false);
    saveChunksReceived_ = 0;
    saveReceiving_ = true;
}

void OfflineClientSession::HandleSaveChunk(const SaveChunkBody& body) {
#if defined(__linux__) || defined(__ANDROID__)
    if (!saveReceiving_ || body.saveId != saveBegin_.saveId) return;
    if (body.index >= saveTotalChunks_) return;
    if (!saveChunkGot_[body.index]) {
        const std::size_t off = static_cast<std::size_t>(body.index) * saveBegin_.chunkSize;
        std::memcpy(saveWire_.data() + off, body.data, body.dataSize);
        saveChunkGot_[body.index] = true;
        ++saveChunksReceived_;
    }
    std::uint16_t nextExpected = 0;
    while (nextExpected < saveTotalChunks_ && saveChunkGot_[nextExpected]) ++nextExpected;
    SaveAckBody ack{};
    ack.saveId = saveBegin_.saveId;
    ack.nextExpected = nextExpected;
    sockaddr_in ctrlAddr{};
    std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
    SendControl(controlSock_, ctrlAddr, PacketType::SaveAck, slot_, session_, ++ctrlSeq_, ack);
#else
    (void)body;
#endif
}

void OfflineClientSession::HandleSaveEnd(const SaveEndBody& body) {
    if (!saveReceiving_ || body.saveId != saveBegin_.saveId) return;
    saveReceiving_ = false;
    if (saveChunksReceived_ != saveTotalChunks_ ||
        Crc32c(saveWire_.data(), saveWire_.size()) != saveBegin_.crc32c) {
        saveDoneFlag_.store(true, std::memory_order_release);
        return;
    }
    std::vector<std::uint8_t> finalBytes;
    if (saveBegin_.codec == static_cast<std::uint8_t>(SaveCodec::Lz4)) {
        finalBytes.resize(saveBegin_.rawSize);
        const int got = Lz4Decompress(saveWire_.data(), finalBytes.data(),
                                      static_cast<int>(saveWire_.size()),
                                      static_cast<int>(finalBytes.size()));
        if (got < 0 || static_cast<std::uint32_t>(got) != saveBegin_.rawSize) {
            saveDoneFlag_.store(true, std::memory_order_release);
            return;
        }
    } else {
        finalBytes.swap(saveWire_);
    }
    if (!cfg_.saveOutputPath.empty()) {
        if (FILE* f = std::fopen(cfg_.saveOutputPath.c_str(), "wb")) {
            const bool ok = (std::fwrite(finalBytes.data(), 1, finalBytes.size(), f) == finalBytes.size());
            std::fflush(f);
            std::fclose(f);
            saveTransferred_.store(ok, std::memory_order_release);
        }
    }
#if defined(__linux__) || defined(__ANDROID__)
    SaveResultBody res{};
    res.saveId = body.saveId;
    res.status = static_cast<std::uint8_t>(saveTransferred_.load(std::memory_order_relaxed) ? SaveStatus::Ok : SaveStatus::IoError);
    sockaddr_in ctrlAddr{};
    std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
    SendControl(controlSock_, ctrlAddr, PacketType::SaveResult, slot_, session_, ++ctrlSeq_, res);
#endif
    saveWire_.clear();
    saveWire_.shrink_to_fit();
    saveChunkGot_.clear();
    saveChunkGot_.shrink_to_fit();
    saveDoneFlag_.store(true, std::memory_order_release);
}

void OfflineClientSession::HandleMediaPacket(const std::uint8_t* data, std::size_t len) {
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return;
    if (h.session != session_) return;
    const auto type = static_cast<PacketType>(h.type);

    if (type == PacketType::VideoKeyframe || type == PacketType::VideoDelta) {
        VideoFragment frag{};
        if (!ValidateVideoFragment(data, len, frag)) return;
        lastHostRxMs_.store(NowMs(), std::memory_order_release);
        if (reassembler_.OnFragment(frag, reassembled_)) OnVideoFrameReady(NowMs());
        return;
    }

    if (type == PacketType::Audio) {
        AudioPacket pkt{};
        if (!ValidateAudioPacket(data, len, pkt)) return;
        lastHostRxMs_.store(NowMs(), std::memory_order_release);
        if (hasAudioSeq_) {
            const std::int32_t delta = static_cast<std::int32_t>(pkt.audioSeq - expectedAudioSeq_);
            if (delta < 0) {
                return; // paquete duplicado o desordenado viejo
            }
        }
        hasAudioSeq_ = true;
        expectedAudioSeq_ = pkt.audioSeq + 1u;
        lastAudioSeq_.store(pkt.audioSeq, std::memory_order_relaxed);
        if (pkt.codec == AudioCodec::PcmAdpcm) {
            audioDelegatedSpu_.store(false, std::memory_order_release);
            std::int16_t pcm[kAudioBlockFrames * 2];
            AdpcmDecodeBlock(pkt.data, pkt.frames, pcm);
            PushDecodedAudio(pcm, pkt.frames);
        } else if (pkt.codec == AudioCodec::ClientSpu) {
            audioDelegatedSpu_.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> lk(spuMutex_);
            std::memcpy(spuState_.data(), pkt.data, kAudioSpuStateBytes);
            audioFallback_ = false;
        } else if (pkt.codec == AudioCodec::Aac) {
            // AAC no integrado aun en este cliente: pedir al Host volver a ADPCM.
            if (!audioFallback_) {
                audioFallback_ = true;
                audioDelegatedSpu_.store(false, std::memory_order_release);
                SendFallback(PacketType::AudioFallback, lastAudioSeq_.load(std::memory_order_relaxed), 2);
                MP_LOGE("Cliente P%d: paquete AAC sin decoder integrado -> ADPCM", slot_ + 1);
            }
        }
    }
}

// Aplica un frame reensamblado sobre la imagen actual y lo entrega a la pantalla.
bool OfflineClientSession::ApplyVideoFrame(const ReassembledVideo& frame) {
    bool needsKf = false;
    std::uint32_t curFid = lastVideoFrameId_.load(std::memory_order_relaxed);
    if (!ApplyReassembledVideo(frame, frame565_.data(), curFid, needsKf)) {
        if (needsKf) SendKeyframeReq();
        return false;
    }
    lastVideoFrameId_.store(curFid, std::memory_order_release);
    renderedFramesTick_.fetch_add(1, std::memory_order_relaxed);
    if (frame.frameType == VideoFrameType::Keyframe) {
#if defined(__linux__) || defined(__ANDROID__)
        if (!loggedFirstKf_) {
            std::uint32_t whitePx = 0, zeroPx = 0;
            CountFrame565Stats(frame565_.data(), whitePx, zeroPx);
            MP_LOGI("Cliente KF#1 fid=%u codec=%d white=%u zero=%u\n",
                    curFid, static_cast<int>(frame.codec), whitePx, zeroPx);
        }
#endif
        loggedFirstKf_ = true;
        SendInputPacket();  // confirma el keyframe para que el host reanude sin esperar
    }
    Frame565Callback cb;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        cb = frameCb_;
    }
    if (cb) cb(frame565_.data());
    return true;
}

// Un frame completo: se aplica si su base ya esta en pantalla; si no, se retiene unos ms
// (casi siempre es reordenamiento o un fragmento que ya se esta retransmitiendo).
void OfflineClientSession::OnVideoFrameReady(std::int64_t nowMs) {
    if (reassembled_.codec == VideoCodec::H264) {
        if (videoFallback_) return;  // el Host volvera a enviar Raw tras nuestro fallback
        videoH264Seen_ = true;
        if (reassembled_.frameType == VideoFrameType::Keyframe) {
            for (auto& h : held_) {
                if (h.used && h.frame.frameId <= reassembled_.frameId) h.used = false;
            }
            {
                std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
                h264HaveKeyframe_ = true;
            }
            if (ApplyH264Frame(reassembled_)) DrainHeldVideo();
            return;
        }
        bool haveKf = false;
        {
            std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
            haveKf = h264HaveKeyframe_;
        }
        if (!haveKf) {
            SendKeyframeReq();
            return;
        }
        const std::uint32_t curH264 = lastVideoFrameId_.load(std::memory_order_relaxed);
        if (curH264 != 0 && reassembled_.frameId <= curH264) return;
        // Retener P-frames adelantados para que NACK/reordenamiento recupere el anterior sin pedir IDR.
        if (curH264 != 0 && reassembled_.baseFrameId != curH264) {
            HoldVideoFrame(nowMs);
            return;
        }
        if (ApplyH264Frame(reassembled_)) DrainHeldVideo();
        return;
    }
    if (reassembled_.frameType == VideoFrameType::Keyframe) {
        ApplyVideoFrame(reassembled_);
        DrainHeldVideo();
        return;
    }
    const std::uint32_t cur = lastVideoFrameId_.load(std::memory_order_relaxed);
    if (cur == 0) {
        // Sin keyframe previo no se puede aplicar un delta. El host reenvia el keyframe mientras
        // no reciba ACK, asi que no hace falta pedirlo por cada delta (evita rafagas en la conexion).
        return;
    }
    if (reassembled_.frameId <= cur) return;  // llego tarde y ya fue superado
    if (reassembled_.baseFrameId == cur) {
        if (ApplyVideoFrame(reassembled_)) DrainHeldVideo();
        return;
    }
    HoldVideoFrame(nowMs);
}

void OfflineClientSession::HoldVideoFrame(std::int64_t nowMs) {
    HeldVideo* target = nullptr;
    for (auto& h : held_) {
        if (!h.used) { target = &h; break; }
    }
    if (!target) {  // sin espacio: sustituir el mas antiguo
        target = &held_[0];
        for (auto& h : held_) {
            if (h.recvMs < target->recvMs) target = &h;
        }
    }
    target->used = true;
    target->recvMs = nowMs;
    target->frame = reassembled_;  // reutiliza la capacidad del buffer
}

// Aplica en orden todos los deltas retenidos cuya base ya esta en pantalla (Raw/Lz4 y H.264).
void OfflineClientSession::DrainHeldVideo() {
    bool progress = true;
    while (progress) {
        progress = false;
        const std::uint32_t cur = lastVideoFrameId_.load(std::memory_order_relaxed);
        for (auto& h : held_) {
            if (!h.used) continue;
            if (h.frame.frameId <= cur) { h.used = false; continue; }  // obsoleto
            if (h.frame.frameType == VideoFrameType::Delta && h.frame.baseFrameId == cur) {
                h.used = false;
                if (h.frame.codec == VideoCodec::H264) {
                    bool canDecode = false;
                    {
                        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
                        canDecode = !videoFallback_ && h264HaveKeyframe_;
                    }
                    if (!canDecode) continue;
                    ApplyH264Frame(h.frame);
                    if (lastVideoFrameId_.load(std::memory_order_relaxed) == cur) return;
                } else {
                    ApplyVideoFrame(h.frame);
                }
                progress = true;
                break;  // volver a evaluar con el nuevo estado
            }
        }
    }
}

// Si un delta lleva demasiado tiempo esperando su base, se descarta lo retenido y se pide keyframe.
void OfflineClientSession::ExpireHeldVideo(std::int64_t nowMs) {
    bool expired = false;
    for (const auto& h : held_) {
        if (h.used && nowMs - h.recvMs >= kHoldMs) { expired = true; break; }
    }
    if (!expired) return;
    for (auto& h : held_) h.used = false;
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (videoH264Seen_ && !videoFallback_) h264HaveKeyframe_ = false;
    }
    SendKeyframeReq();
}

// Pide al host los fragmentos que faltan de frames incompletos (retransmision selectiva).
void OfflineClientSession::SendNacks(std::int64_t nowMs) {
#if defined(__linux__) || defined(__ANDROID__)
    IncompleteVideo inc[8];
    const std::size_t n = reassembler_.CollectIncomplete(inc, 8);

    // Quitar del seguimiento los frames que ya se completaron.
    for (auto& t : nackTrack_) {
        if (!t.used) continue;
        bool still = false;
        for (std::size_t i = 0; i < n; ++i) {
            if (inc[i].frameId == t.frameId) { still = true; break; }
        }
        if (!still) t.used = false;
    }

    for (std::size_t i = 0; i < n; ++i) {
        NackTrack* t = nullptr;
        for (auto& x : nackTrack_) {
            if (x.used && x.frameId == inc[i].frameId) { t = &x; break; }
        }
        if (!t) {
            for (auto& x : nackTrack_) {
                if (!x.used) { t = &x; break; }
            }
            if (!t) t = &nackTrack_[0];
            t->used = true;
            t->frameId = inc[i].frameId;
            t->firstMs = nowMs;
            t->lastNackMs = 0;
        }
        if (nowMs - t->firstMs < kNackDelayMs) continue;        // dar tiempo al reordenamiento
        if (nowMs - t->lastNackMs < kNackIntervalMs) continue;  // no inundar
        t->lastNackMs = nowMs;

        NackBody nb{};
        nb.frameId = inc[i].frameId;
        nb.fragCount = inc[i].fragCount;
        nb.reserved = 0;
        for (std::size_t w = 0; w < 4; ++w) nb.missing[w] = inc[i].missing[w];
        sockaddr_in ctrlAddr{};
        std::memcpy(&ctrlAddr, hostCtrlAddr_, sizeof(ctrlAddr));
        SendControl(controlSock_, ctrlAddr, PacketType::Nack, slot_, session_, ++ctrlSeq_, nb);
    }
#else
    (void)nowMs;
#endif
}

void OfflineClientSession::SetOutputSampleRate(int sampleRate) noexcept {
    if (sampleRate >= 16000 && sampleRate <= 96000) {
        outputSampleRate_.store(sampleRate, std::memory_order_release);
    }
}

void OfflineClientSession::PushDecodedAudio(const std::int16_t* interleavedStereo, std::uint32_t frames) noexcept {
    if (!interleavedStereo || frames == 0) return;
    std::size_t wp = audioWrite_.load(std::memory_order_relaxed);
    const std::size_t rp = audioRead_.load(std::memory_order_acquire);
    const std::size_t used = (wp - rp) & (kAudioRingFrames - 1);
    const std::size_t freeSpace = (kAudioRingFrames - 1) - used;
    const std::size_t toWrite = std::min<std::size_t>(frames, freeSpace);
    for (std::size_t i = 0; i < toWrite; ++i) {
        audioRing_[wp * 2] = interleavedStereo[i * 2];
        audioRing_[wp * 2 + 1] = interleavedStereo[i * 2 + 1];
        wp = (wp + 1) & (kAudioRingFrames - 1);
    }
    audioWrite_.store(wp, std::memory_order_release);
}

void OfflineClientSession::SynthesizeDelegatedSpuAudio(std::int16_t* out, int frames) noexcept {
    std::array<std::uint8_t, kAudioSpuStateBytes> snap{};
    {
        std::lock_guard<std::mutex> lk(spuMutex_);
        snap = spuState_;
    }
    const std::uint8_t* hdr = snap.data() + 16 * 16;
    const std::uint16_t cnt = ReadLe16(hdr + 0);
    const int masterVol = hdr[4] & 0x7F;
    const bool muted = hdr[5] != 0;
    if (!(cnt & (1u << 15)) || muted || masterVol == 0) {
        std::fill_n(out, frames * 2, static_cast<std::int16_t>(0));
        return;
    }
    // Sintesis ligera de canales PSG (8..13) y ruido (14..15) con filtro pasa-bajos suave.
    for (int f = 0; f < frames; ++f) {
        std::int32_t accL = 0;
        std::int32_t accR = 0;
        for (int ch = 8; ch < 16; ++ch) {
            const std::uint8_t* c = snap.data() + ch * 16;
            const std::uint32_t chCnt = ReadLe32(c + 0);
            if (!(chCnt & (1u << 31))) continue;
            const int vol = static_cast<int>(chCnt & 0x7F);
            const int pan = static_cast<int>((chCnt >> 16) & 0x7F);
            const std::uint16_t timer = ReadLe16(c + 8);
            const std::uint32_t denom = 65536u - timer;
            std::int32_t s = 0;
            if (ch < 14) {
                const std::uint32_t step = static_cast<std::uint32_t>((33513982ULL / (denom ? denom : 1u)) * 65536ULL / kAudioSampleRate);
                std::uint32_t& ph = psgPhase_[ch - 8];
                ph += step;
                const int duty = static_cast<int>((chCnt >> 24) & 0x7);
                const std::uint32_t thresh = static_cast<std::uint32_t>((7 - duty) * 8192u);
                s = ((ph & 0xFFFFu) < thresh) ? 10000 : -10000;
            } else {
                const bool bit = (noiseLfsr_ & 1u) != 0;
                noiseLfsr_ >>= 1;
                if (bit) noiseLfsr_ ^= 0x6000u;
                s = bit ? 3072 : -3072;
            }
            const std::int32_t sv = (s * vol) >> 7;
            accL += (sv * (128 - pan)) >> 7;
            accR += (sv * pan) >> 7;
        }
        const int targetL = std::clamp((accL * masterVol) >> 8, -32767, 32767);
        const int targetR = std::clamp((accR * masterVol) >> 8, -32767, 32767);
        spuSmoothL_ += (targetL - spuSmoothL_) >> 1;
        spuSmoothR_ += (targetR - spuSmoothR_) >> 1;
        out[f * 2] = static_cast<std::int16_t>(spuSmoothL_);
        out[f * 2 + 1] = static_cast<std::int16_t>(spuSmoothR_);
    }
}

void OfflineClientSession::ReadAudio(std::int16_t* outInterleavedStereo, int frames) noexcept {
    if (!outInterleavedStereo || frames <= 0) return;
    if (audioDelegatedSpu_.load(std::memory_order_acquire)) {
        SynthesizeDelegatedSpuAudio(outInterleavedStereo, frames);
        return;
    }

    std::size_t rp = audioRead_.load(std::memory_order_relaxed);
    const std::size_t wp = audioWrite_.load(std::memory_order_acquire);
    std::size_t avail = (wp - rp) & (kAudioRingFrames - 1);

    // Esperar prellenado de jitter buffer (60 ms) al inicio o tras un underrun completo.
    if (!audioPrimed_.load(std::memory_order_acquire)) {
        if (avail < kAudioPrefillFrames) {
            std::fill_n(outInterleavedStereo, frames * 2, static_cast<std::int16_t>(0));
            return;
        }
        audioPrimed_.store(true, std::memory_order_release);
        audioFadeInRemaining_ = 64;
        resamplePrimed_ = false;
        resampleFracQ16_ = 0;
    }

    // Recortar exceso si se acumulo >140 ms por pausa/rafaga Wi-Fi, con fade-in de 64 muestras.
    if (avail > kAudioMaxBufferedFrames) {
        const std::size_t drop = avail - kAudioPrefillFrames;
        rp = (rp + drop) & (kAudioRingFrames - 1);
        avail = kAudioPrefillFrames;
        audioFadeInRemaining_ = 64;
        resamplePrimed_ = false;
        resampleFracQ16_ = 0;
    }

    const int outRate = outputSampleRate_.load(std::memory_order_acquire);
    int got = 0;
    if (outRate == static_cast<int>(kAudioSampleRate) || outRate <= 0) {
        while (got < frames && rp != wp) {
            outInterleavedStereo[got * 2] = audioRing_[rp * 2];
            outInterleavedStereo[got * 2 + 1] = audioRing_[rp * 2 + 1];
            rp = (rp + 1) & (kAudioRingFrames - 1);
            ++got;
        }
    } else {
        // Remuestreo lineal entero Q16 (p. ej. 48 kHz -> 44.1 kHz) sin deriva de tono ni buffer.
        const std::uint32_t stepQ16 = static_cast<std::uint32_t>(
            (static_cast<std::uint64_t>(kAudioSampleRate) << 16) / static_cast<std::uint32_t>(outRate));
        if (!resamplePrimed_) {
            if (rp == wp) {
                std::fill_n(outInterleavedStereo, frames * 2, static_cast<std::int16_t>(0));
                return;
            }
            resCurL_ = audioRing_[rp * 2];
            resCurR_ = audioRing_[rp * 2 + 1];
            rp = (rp + 1) & (kAudioRingFrames - 1);
            if (rp != wp) {
                resNextL_ = audioRing_[rp * 2];
                resNextR_ = audioRing_[rp * 2 + 1];
                rp = (rp + 1) & (kAudioRingFrames - 1);
            } else {
                resNextL_ = resCurL_;
                resNextR_ = resCurR_;
            }
            resampleFracQ16_ = 0;
            resamplePrimed_ = true;
        }
        while (got < frames) {
            while (resampleFracQ16_ >= 65536u) {
                if (rp == wp) break;
                resampleFracQ16_ -= 65536u;
                resCurL_ = resNextL_;
                resCurR_ = resNextR_;
                resNextL_ = audioRing_[rp * 2];
                resNextR_ = audioRing_[rp * 2 + 1];
                rp = (rp + 1) & (kAudioRingFrames - 1);
            }
            if (resampleFracQ16_ >= 65536u) break;
            const std::int32_t frac = static_cast<std::int32_t>(resampleFracQ16_);
            const std::int32_t l = resCurL_ + (((resNextL_ - resCurL_) * frac) >> 16);
            const std::int32_t r = resCurR_ + (((resNextR_ - resCurR_) * frac) >> 16);
            outInterleavedStereo[got * 2] = static_cast<std::int16_t>(l);
            outInterleavedStereo[got * 2 + 1] = static_cast<std::int16_t>(r);
            ++got;
            resampleFracQ16_ += stepQ16;
        }
    }
    audioRead_.store(rp, std::memory_order_release);

    if (got > 0 && audioFadeInRemaining_ > 0) {
        const int apply = std::min(audioFadeInRemaining_, got);
        const int start = 64 - audioFadeInRemaining_;
        for (int i = 0; i < apply; ++i) {
            const int gain = start + i + 1;
            outInterleavedStereo[i * 2] = static_cast<std::int16_t>(
                (static_cast<std::int32_t>(outInterleavedStereo[i * 2]) * gain) >> 6);
            outInterleavedStereo[i * 2 + 1] = static_cast<std::int16_t>(
                (static_cast<std::int32_t>(outInterleavedStereo[i * 2 + 1]) * gain) >> 6);
        }
        audioFadeInRemaining_ -= apply;
    }

    if (got > 0) {
        lastAudioL_ = outInterleavedStereo[(got - 1) * 2];
        lastAudioR_ = outInterleavedStereo[(got - 1) * 2 + 1];
    }
    const int missing = frames - got;
    if (missing > 0) {
        const int ramp = std::min(missing, 64);
        for (int i = 0; i < ramp; ++i) {
            const int factor = ramp - 1 - i;
            outInterleavedStereo[(got + i) * 2] =
                static_cast<std::int16_t>((static_cast<std::int32_t>(lastAudioL_) * factor) / ramp);
            outInterleavedStereo[(got + i) * 2 + 1] =
                static_cast<std::int16_t>((static_cast<std::int32_t>(lastAudioR_) * factor) / ramp);
        }
        if (missing > ramp) {
            std::fill_n(outInterleavedStereo + (got + ramp) * 2,
                        (missing - ramp) * 2, static_cast<std::int16_t>(0));
        }
        lastAudioL_ = 0;
        lastAudioR_ = 0;
        if (got == 0) {
            // Se vacio por completo: volver a prellenar suavemente en lugar de tartamudear.
            audioPrimed_.store(false, std::memory_order_release);
            resamplePrimed_ = false;
            resampleFracQ16_ = 0;
        }
    }
}

void OfflineClientSession::NetworkLoop() {
#if defined(__linux__) || defined(__ANDROID__)
    ConfigureNetworkThread("penguinds-cli");
    std::uint8_t rxBuf[kUdpPayloadMax];
    std::int64_t lastInputNs = 0;
    std::int64_t lastPingNs = 0;
    // Ultimo estado de entrada enviado: se reenvia al cambiar (sin esperar 16 ms).
    std::uint32_t lastInBtn = 0xFFFFFFFFu;
    int lastInTx = -1;
    int lastInTy = -1;
    bool lastInTouch = false;
    bool lastInLid = false;
    std::int64_t windowMs = NowMs();
    std::uint64_t bytesInWindow = 0;

    while (running_.load(std::memory_order_acquire)) {
        const std::int64_t nowNs = NowNs();
        // JoinConfirm/Ready son UDP sin confirmacion: si se pierden, el Host no arranca el invitado
        // y el cliente se queda en blanco. Se reenvian hasta recibir Start.
        if (!startSeen_.load(std::memory_order_acquire) && NowMs() - lastReadyTxMs_ >= 200) {
            lastReadyTxMs_ = NowMs();
            sockaddr_in readyAddr{};
            std::memcpy(&readyAddr, hostCtrlAddr_, sizeof(readyAddr));
            SendHeaderOnly(controlSock_, readyAddr, PacketType::JoinConfirm, slot_, session_, ++ctrlSeq_);
            SendHeaderOnly(controlSock_, readyAddr, PacketType::Ready, slot_, session_, ++ctrlSeq_);
        }
        {
            const std::uint32_t btn = buttons_.load(std::memory_order_acquire);
            const int tx = touchX_.load(std::memory_order_relaxed);
            const int ty = touchY_.load(std::memory_order_relaxed);
            const bool touch = touching_.load(std::memory_order_acquire);
            const bool lid = lidClosed_.load(std::memory_order_acquire);
            const bool changed = (btn != lastInBtn) || (tx != lastInTx) || (ty != lastInTy) ||
                                 (touch != lastInTouch) || (lid != lastInLid);
            if (changed || nowNs - lastInputNs >= 16000000LL) {
                lastInputNs = nowNs;
                lastInBtn = btn;
                lastInTx = tx;
                lastInTy = ty;
                lastInTouch = touch;
                lastInLid = lid;
                SendInputPacket();
            }
        }
        if (nowNs - lastPingNs >= 500000000LL) {
            lastPingNs = nowNs;
            SendPingPacket(nowNs);
        }

        pollfd fds[2]{};
        fds[0].fd = controlSock_;
        fds[0].events = POLLIN;
        fds[1].fd = mediaSock_;
        fds[1].events = POLLIN;
        int pollMs = 6;
        {
            std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
            if (h264InFlight_ > 0) pollMs = 4;
        }
        ::poll(fds, 2, pollMs);

        if (fds[0].revents & POLLIN) {
            for (;;) {
                const ssize_t n = ::recvfrom(controlSock_, rxBuf, sizeof(rxBuf), 0, nullptr, nullptr);
                if (n <= 0) break;
                HandleControlPacket(rxBuf, static_cast<std::size_t>(n));
            }
        }
        if (fds[1].revents & POLLIN) {
            for (;;) {
                const ssize_t n = ::recvfrom(mediaSock_, rxBuf, sizeof(rxBuf), 0, nullptr, nullptr);
                if (n <= 0) break;
                bytesInWindow += static_cast<std::uint64_t>(n);
                HandleMediaPacket(rxBuf, static_cast<std::size_t>(n));
            }
        }

        if (needKeyframeReq_.exchange(false, std::memory_order_acq_rel)) {
            SendKeyframeReq();
        }
        const std::int64_t nowMs = NowMs();
        bool shouldDrain = false;
        {
            std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
            shouldDrain = videoH264Seen_ && !videoFallback_ &&
                          (h264InFlight_ > 0 || (lastH264SubmitMs_ > 0 && nowMs - lastH264SubmitMs_ < 60)) &&
                          (nowMs - lastH264DrainMs_ >= 4);
        }
        if (shouldDrain) {
            DrainH264Decoder();
        }

        SendNacks(nowMs);
        ExpireHeldVideo(nowMs);
        // Si el Host desaparecio sin que llegara RoomClose (perdida UDP/app cerrada), desconectar limpio.
        const std::int64_t lastRx = lastHostRxMs_.load(std::memory_order_acquire);
        if (lastRx > 0 && nowMs - lastRx >= 5000) {
            {
                std::lock_guard<std::mutex> lk(statusMutex_);
                lastError_ = "El Host cerro la sala o se perdio la conexion";
                status_.lastError = lastError_;
                status_.state = 5;
            }
            state_.store(5, std::memory_order_release);
            running_.store(false, std::memory_order_release);
            break;
        }
        if (nowMs - windowMs >= 1000) {
            const float secs = static_cast<float>(nowMs - windowMs) / 1000.0f;
            const std::uint32_t framesInWindow = renderedFramesTick_.exchange(0, std::memory_order_acq_rel);
            std::string decName;
            std::string vidErr;
            bool h264Seen = false;
            {
                std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
                decName = decoderName_;
                vidErr = videoError_;
                h264Seen = videoH264Seen_;
            }
            std::lock_guard<std::mutex> lk(statusMutex_);
            status_.state = state_.load(std::memory_order_relaxed);
            status_.hostIp = cfg_.hostIp;
            status_.hostName = hostName_;
            status_.playerName = cfg_.playerName;
            status_.slot = slot_;
            status_.videoFps = static_cast<float>(framesInWindow) / secs;
            status_.kbps = (static_cast<float>(bytesInWindow) * 8.0f) / (secs * 1000.0f);
            status_.lastFrameId = lastVideoFrameId_.load(std::memory_order_relaxed);
            status_.audioDelegatedSpu = audioDelegatedSpu_.load(std::memory_order_relaxed);
            status_.saveTransferred = saveTransferred_.load(std::memory_order_relaxed);
            status_.lastError = lastError_;
            status_.videoCodec = (h264Seen && !videoFallback_) ? "h264" : "raw";
            status_.audioCodec = status_.audioDelegatedSpu ? "spu" : "adpcm";
            status_.videoFallback = videoFallback_;
            status_.audioFallback = audioFallback_;
            status_.decoderName = decName;
            status_.h264Frames = h264DecodedFrames_.load(std::memory_order_relaxed);
            status_.videoError = vidErr;
            bytesInWindow = 0;
            windowMs = nowMs;
        }
    }
    // Liberar decoder HW al salir del bucle (incluye RoomClose/timeout) para evitar buffers congelados.
    {
        std::lock_guard<std::mutex> lk(videoSurfaceMutex_);
        if (h264Decoder_) {
            h264Decoder_->Close();
            h264Decoder_.reset();
        }
        decoderName_.clear();
        h264HaveKeyframe_ = false;
        h264StallSinceMs_ = 0;
        h264InFlight_ = 0;
    }
#endif
}

ClientStatus OfflineClientSession::GetStatus() const {
    std::lock_guard<std::mutex> lk(statusMutex_);
    ClientStatus copy = status_;
    copy.state = state_.load(std::memory_order_relaxed);
    copy.slot = slot_;
    copy.hostIp = cfg_.hostIp;
    copy.hostName = hostName_;
    copy.playerName = cfg_.playerName;
    copy.lastFrameId = lastVideoFrameId_.load(std::memory_order_relaxed);
    copy.audioDelegatedSpu = audioDelegatedSpu_.load(std::memory_order_relaxed);
    copy.saveTransferred = saveTransferred_.load(std::memory_order_relaxed);
    if (!lastError_.empty()) copy.lastError = lastError_;
    return copy;
}

} // namespace penguinds
