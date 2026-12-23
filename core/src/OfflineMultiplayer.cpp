#include "penguinds/OfflineMultiplayer.h"
#include "FastCoreAffinity.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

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
    static std::mt19937_64 rng(static_cast<std::uint64_t>(NowNs()) ^ 0x9E3779B97F4A7C15ULL);
    static std::mutex m;
    std::lock_guard<std::mutex> lk(m);
    return rng();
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
    SetCurrentThreadPrioritySafe(-10, -8, -4);
#else
    (void)name;
#endif
}

bool SendUdpRetry(int sock, const void* buf, std::size_t len, const sockaddr_in& dst) noexcept {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const ssize_t sent = ::sendto(sock, buf, len, 0,
                                      reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
        if (sent == static_cast<ssize_t>(len)) return true;
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != ENOBUFS && errno != EINTR) {
            return false;
        }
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
    // Hash rapido sobre cabecera + muestras iniciales (suficiente y O(1) para ROMs de 512 MiB).
    const std::size_t sampleLen = std::min<std::size_t>(inputSize, 64 * 1024);
    outHash = Fnv1a64(outShared.get(), sampleLen) ^ (static_cast<std::uint64_t>(inputSize) << 32);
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
#if defined(__linux__) || defined(__ANDROID__)
    sockaddr_in ctrlAddr{};
    sockaddr_in mediaAddr{};
#endif

    std::int64_t lastRxMs = 0;
    std::uint32_t lastInputSeq = 0;
    std::atomic<std::uint32_t> lastAckVideo{0};
    std::uint16_t lastAckAudio = 0;

    // Triple buffer RGB565 reutilizable sin asignaciones por frame.
    std::mutex captureMutex;
    std::vector<std::uint8_t> capture565;
    std::vector<std::uint8_t> pending565;
    std::atomic<bool> hasPendingFrame{false};
    std::vector<std::uint8_t> encode565;
    std::vector<std::uint8_t> base565;
    std::vector<std::uint8_t> rawPayload;
    std::vector<std::uint8_t> wirePayload;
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

    // Transferencia opcional de .sav al salir.
    bool saveSending = false;
    std::uint32_t saveId = 0;
    SaveBeginBody saveBegin{};
    std::vector<std::uint8_t> saveWire;
    std::uint16_t saveNextIndex = 0;
    std::uint16_t saveTotalChunks = 0;
    std::int64_t saveLastSendMs = 0;

    std::int64_t lastPingMs = 0;
    std::uint32_t pingNonce = 0;
    std::int64_t lastPingSentNs = 0;
    // Metricas por slot.
    float rttMs = 0.0f;
    std::uint32_t sentFramesWindow = 0;
    std::uint64_t sentBytesWindow = 0;
    std::int64_t metricsWindowMs = 0;
    float fps = 0.0f;
    float kbps = 0.0f;
    std::atomic<std::uint32_t> skippedFrames{0};
    std::uint32_t dirtyTilesLast = 0;
    std::atomic<std::int64_t> lastEncodeUs{0};

    void AllocateBuffers() {
        capture565.resize(kFrameBytes);
        pending565.resize(kFrameBytes);
        encode565.resize(kFrameBytes);
        base565.resize(kFrameBytes);
        rawPayload.reserve(kMaxDeltaRawSize);
        wirePayload.reserve(Lz4CompressBound(kMaxDeltaRawSize));
    }

    void ResetClientState() {
        occupied.store(false, std::memory_order_release);
        ready.store(false, std::memory_order_release);
        clientIp.clear();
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
        saveSending = false;
        saveWire.clear();
        fps = 0.0f;
        kbps = 0.0f;
        rttMs = 0.0f;
    }
};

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

    roomId_ = Random64();
    if (roomId_ == 0) roomId_ = 1;
    session_ = static_cast<std::uint32_t>(Random64() & 0xFFFFFFFFu);
    if (session_ == 0) session_ = 1;
    ctrlSeq_ = 0;
    localIp_ = DetectLocalLanIpv4();

    // Hub Ni-Fi asigna colas UNICAMENTE para 1 + guestCount jugadores.
    hub_ = std::make_unique<NiFiHub>(1 + cfg_.guestCount);
    hostEmu_->SetNiFiHub(hub_.get(), 0);
    hub_->SetSlotActive(0, true);

    const std::string romStem = MakeSaveStem(cfg_.romName);
    const std::string slotSaveDir = cfg_.saveDir + "/mp_slots";
    ::mkdir(slotSaveDir.c_str(), 0700);

    // Instanciar EXACTAMENTE cfg_.guestCount invitados (cero pre-asignacion de slots no elegidos).
    guests_.reserve(static_cast<std::size_t>(cfg_.guestCount));
    for (int i = 0; i < cfg_.guestCount; ++i) {
        const int slotId = i + 1;
        auto slot = std::make_unique<GuestSlot>();
        slot->slot = slotId;
        slot->AllocateBuffers();

        penguinds::Config gCfg = cfg_.baseEmuConfig;
        gCfg.dataDir = cfg_.dataDir;
        gCfg.headlessGuest = true;
        gCfg.adaptivePerformance = false;
        gCfg.disablePostProcess = false;
        gCfg.delegateAudioSpu = cfg_.delegateAudioSpu;
        gCfg.guestIndex = slotId;
        gCfg.lowMemGuest = (cfg_.guestCount >= 3 || sizeof(void*) == 4);
        gCfg.threadedRender = false;
        gCfg.disableEdgeMarking = true;
        gCfg.depth16Bit = true;
        gCfg.audioInterpolation = 1; // Linear: audio limpio con coste minimo
        gCfg.audioBitDepth = 2;      // 16-bit limpio (evita aspereza de 10-bit sobre ADPCM)
        gCfg.micSource = MicSource::kSilence;
        gCfg.firmwareUsername = "P" + std::to_string(slotId + 1);
        gCfg.frameSkipMode = FrameSkipMode::kNone;
        gCfg.maxConsecutiveFrameSkips = 0;

        slot->emu = std::make_unique<Emulator>(gCfg);
        slot->emu->SetNiFiHub(hub_.get(), slotId);
        hub_->SetSlotActive(slotId, false);

        const std::string slotSavePath = slotSaveDir + "/" + romStem + "_p" + std::to_string(slotId + 1) + ".sav";
        RomBuffer sharedBuf = MakeSharedRomBuffer(cfg_.sharedRom, cfg_.romSize);
        std::string loadErr;
        if (!slot->emu->LoadRom(std::move(sharedBuf), cfg_.romSize, cfg_.romName, slotSavePath, loadErr)) {
            error = "Error cargando invitado P" + std::to_string(slotId + 1) + ": " + loadErr;
            Stop();
            return false;
        }
        slot->emu->SetAudioActive(!cfg_.delegateAudioSpu, static_cast<int>(kAudioBlockFrames));

        GuestSlot* slotRaw = slot.get();
        slot->emu->SetFrameCallback([this, slotRaw](const std::uint32_t* top, const std::uint32_t* bottom) {
            if (!slotRaw->ready.load(std::memory_order_acquire)) return;
            const std::uint32_t ack = slotRaw->lastAckVideo.load(std::memory_order_acquire);
            const std::uint32_t kfId = slotRaw->lastKeyframeFrameId.load(std::memory_order_acquire);
            const std::uint32_t nextId = slotRaw->nextFrameId.load(std::memory_order_relaxed);
            const std::uint32_t latest = nextId > 1 ? nextId - 1 : 0;
            const std::uint32_t unacked = latest > ack ? latest - ack : 0;
            // No activar skip agresivo mientras el cliente aun espera el Keyframe inicial.
            if (cfg_.adaptiveGuestSkip && kfId > 0 && ack >= kfId && unacked >= 8) {
                slotRaw->skippedFrames.fetch_add(1, std::memory_order_relaxed);
                slotRaw->emu->SetClientSkipRequest(true);
                return;
            }
            if (slotRaw->captureMutex.try_lock()) {
                PackFramebuffersTo565(top, bottom, slotRaw->capture565.data());
                slotRaw->capture565.swap(slotRaw->pending565);
                slotRaw->hasPendingFrame.store(true, std::memory_order_release);
                slotRaw->captureMutex.unlock();
            } else {
                slotRaw->skippedFrames.fetch_add(1, std::memory_order_relaxed);
            }
        });

        guests_.push_back(std::move(slot));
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

void OfflineHostSession::BroadcastRoomClose() {
#if defined(__linux__) || defined(__ANDROID__)
    for (auto& g : guests_) {
        if (g->occupied.load(std::memory_order_acquire)) {
            SendHeaderOnly(controlSock_, g->ctrlAddr, PacketType::RoomClose, 0, session_, ++ctrlSeq_);
        }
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
        SendControl(controlSock_, src, PacketType::Offer, 0, session_, ++ctrlSeq_, offer);
        return;
    }

    if (type == PacketType::JoinReq) {
        JoinReqBody req{};
        if (!ValidateJoinReqBody(data, len, req)) return;
        if (req.roomId != 0 && req.roomId != roomId_) return;

        GuestSlot* chosen = nullptr;
        if (req.requestedSlot >= 1 && req.requestedSlot <= guests_.size()) {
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
        if (!chosen) {
            ErrorBody err{};
            err.code = 1;
            std::strncpy(err.message, "Sala llena", sizeof(err.message) - 1);
            SendControl(controlSock_, src, PacketType::Error, 0, session_, ++ctrlSeq_, err);
            return;
        }

        chosen->ResetClientState();
        chosen->occupied.store(true, std::memory_order_release);
        chosen->clientNonce = req.clientNonce;
        chosen->resumeToken = Random64();
        chosen->capabilities = req.capabilities;
        chosen->clientMediaPort = req.mediaPort;
        chosen->ctrlAddr = src;
        chosen->mediaAddr = src;
        chosen->mediaAddr.sin_port = htons(req.mediaPort);
        chosen->clientIp = AddrToIp(src);
        chosen->lastRxMs = nowMs;

        JoinAcceptBody acc{};
        acc.roomId = roomId_;
        acc.session = session_;
        acc.clientNonce = req.clientNonce;
        acc.resumeToken = chosen->resumeToken;
        acc.keyframeMs = static_cast<std::uint16_t>(cfg_.keyframeMs);
        acc.maxClientKbps = static_cast<std::uint16_t>(cfg_.profile == kProfileFull ? 3200 : (cfg_.profile == kProfileSquad ? 2000 : 1200));
        acc.slot = static_cast<std::uint8_t>(chosen->slot);
        acc.profile = static_cast<std::uint8_t>(cfg_.profile);
        acc.audioCodec = static_cast<std::uint8_t>(cfg_.delegateAudioSpu ? AudioCodec::ClientSpu : AudioCodec::PcmAdpcm);
        acc.flags = kOfferResume;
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
        }
        if (hub_) hub_->SetSlotActive(g.slot, true);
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
            MP_LOGI("Invitado P%d conectado desde %s", g.slot + 1, g.clientIp.c_str());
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

    if (type == PacketType::KeyframeReq) {
        g.forceKeyframe.store(true, std::memory_order_release);
        return;
    }

    if (type == PacketType::SaveAck) {
        SaveAckBody ack{};
        if (ValidateSaveAckBody(data, len, ack) && g.saveSending && ack.saveId == g.saveId) {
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

void OfflineHostSession::SendVideoFrame(GuestSlot& slot, bool isKeyframe, std::uint32_t frameId) {
#if defined(__linux__) || defined(__ANDROID__)
    const auto t0 = NowNs();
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

        if (SendUdpRetry(mediaSock_, &slot.fragBuf, 44 + chunk, slot.mediaAddr)) {
            ++sentFrags;
            slot.sentBytesWindow += (44 + chunk);
        }
    }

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
        std::uint8_t regs[kAudioSpuStateBytes]{};
        if (!slot.emu->ReadSpuRegisterSnapshot(regs)) return;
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

    // Drenar directamente segun las muestras disponibles del SPU (sin gate de reloj de pared que
    // introduce deriva/perdida de bloques y cortes de TrimOutput).
    int sentBlocks = 0;
    while (sentBlocks < 2 && slot.emu->GetAudioQueuedFrames() >= static_cast<int>(kAudioBlockFrames)) {
        slot.emu->ReadAudio(slot.audioPcm.data(), static_cast<int>(kAudioBlockFrames));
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

void OfflineHostSession::PumpVideoAndAudio() {
    const std::int64_t nowMs = NowMs();
    for (auto& g : guests_) {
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

        // Mínimo 500 ms entre keyframes para no saturar Wi-Fi ni reiniciar el reensamblador.
        const bool kfCooldownOk = (g->baseFrameId == 0) || (nowMs - g->lastKeyframeMs >= 500);
        const bool shouldSendKf = kfCooldownOk && (
            (g->baseFrameId == 0 && hasFresh) ||
            (forcedKf && (hasFresh || g->baseFrameId > 0)) ||
            (awaitingKfAck && (hasFresh || g->baseFrameId > 0))
        );

        if (shouldSendKf) {
            g->forceKeyframe.store(false, std::memory_order_release);
            if (g->hasPendingFrame.exchange(false, std::memory_order_acq_rel)) {
                std::lock_guard<std::mutex> lk(g->captureMutex);
                g->encode565.swap(g->pending565);
            } else {
                g->encode565 = g->base565;
            }
            const std::uint32_t frameId = g->nextFrameId.fetch_add(1, std::memory_order_relaxed);
            SendVideoFrame(*g, true, frameId);
            g->lastKeyframeMs = nowMs;
        } else if (!awaitingKfAck && hasFresh) {
            if (g->hasPendingFrame.exchange(false, std::memory_order_acq_rel)) {
                {
                    std::lock_guard<std::mutex> lk(g->captureMutex);
                    g->encode565.swap(g->pending565);
                }
                const bool needKf = (nowMs - g->lastKeyframeMs >= cfg_.keyframeMs);
                const std::uint32_t frameId = g->nextFrameId.fetch_add(1, std::memory_order_relaxed);
                SendVideoFrame(*g, needKf, frameId);
                if (needKf) g->lastKeyframeMs = nowMs;
            }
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
        slot.sentFramesWindow = 0;
        slot.sentBytesWindow = 0;
        slot.metricsWindowMs = nowMs;
    }
}

void OfflineHostSession::NetworkLoop() {
#if defined(__linux__) || defined(__ANDROID__)
    ConfigureNetworkThread("penguinds-net");
    std::uint8_t rxBuf[kUdpPayloadMax];
    std::int64_t lastStatusUpdateMs = 0;

    while (running_.load(std::memory_order_acquire)) {
        pollfd fds[2]{};
        fds[0].fd = controlSock_;
        fds[0].events = POLLIN;
        fds[1].fd = mediaSock_;
        fds[1].events = POLLIN;
        ::poll(fds, 2, 1);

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
        if (nowMs - lastStatusUpdateMs >= 250) {
            lastStatusUpdateMs = nowMs;
            int connected = 0;
            std::lock_guard<std::mutex> lk(statusMutex_);
            cachedStatus_.slots.resize(guests_.size());
            for (std::size_t i = 0; i < guests_.size(); ++i) {
                const GuestSlot& g = *guests_[i];
                HostSlotStatus& s = cachedStatus_.slots[i];
                s.slot = g.slot;
                s.connected = g.occupied.load(std::memory_order_acquire);
                s.ready = g.ready.load(std::memory_order_acquire);
                s.clientIp = g.clientIp;
                s.rttMs = g.rttMs;
                s.fps = g.fps;
                s.kbps = g.kbps;
                s.skippedFrames = g.skippedFrames.load(std::memory_order_relaxed);
                s.dirtyTilesLast = g.dirtyTilesLast;
                const std::uint32_t nextId = g.nextFrameId.load(std::memory_order_relaxed);
                const std::uint32_t latest = nextId > 1 ? nextId - 1 : 0;
                const std::uint32_t ack = g.lastAckVideo.load(std::memory_order_relaxed);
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
    req.requestedSlot = 0;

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
                audioDelegatedSpu_.store(acc.audioCodec == static_cast<std::uint8_t>(AudioCodec::ClientSpu),
                                         std::memory_order_release);
                accepted = true;
                break;
            }
        }
    }

    if (!accepted) {
        lastError_ = "Sin respuesta del Host LAN";
        if (outError) *outError = lastError_;
        CloseSockets();
        state_.store(4, std::memory_order_release);
        return false;
    }

    sockaddr_in mediaAddr = ctrlAddr;
    mediaAddr.sin_port = htons(kMediaPort);
    std::memcpy(hostMediaAddr_, &mediaAddr, sizeof(mediaAddr));

    SendHeaderOnly(controlSock_, ctrlAddr, PacketType::JoinConfirm, slot_, session_, ++ctrlSeq_);
    SendHeaderOnly(controlSock_, ctrlAddr, PacketType::Ready, slot_, session_, ++ctrlSeq_);

    reassembler_.Reset();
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
        SendControl(controlSock_, ctrlAddr, PacketType::Leave, slot_, session_, ++ctrlSeq_, lb);
        if (lb.flags & kLeaveWantSave) {
            const std::int64_t waitEnd = NowMs() + 1200;
            while (!saveDoneFlag_.load(std::memory_order_acquire) && NowMs() < waitEnd) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
    }
    running_.store(false, std::memory_order_release);
    if (netThread_.joinable()) netThread_.join();
    CloseSockets();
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
    if (nowMs - lastKeyframeReqMs_ < 600) return;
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

void OfflineClientSession::HandleControlPacket(const std::uint8_t* data, std::size_t len) {
#if defined(__linux__) || defined(__ANDROID__)
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return;
    const auto type = static_cast<PacketType>(h.type);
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
    if (type == PacketType::RoomClose) {
        lastError_ = "El Host cerro la sala";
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
        if (reassembler_.OnFragment(frag, reassembled_)) {
            bool needsKf = false;
            std::uint32_t curFid = lastVideoFrameId_.load(std::memory_order_relaxed);
            if (ApplyReassembledVideo(reassembled_, frame565_.data(), curFid, needsKf)) {
                lastVideoFrameId_.store(curFid, std::memory_order_release);
                if (reassembled_.frameType == VideoFrameType::Keyframe) {
                    if (!loggedFirstKf_) {
#if defined(__linux__) || defined(__ANDROID__)
                        std::uint32_t whitePx = 0, zeroPx = 0;
                        CountFrame565Stats(frame565_.data(), whitePx, zeroPx);
                        MP_LOGI("Cliente KF#1 fid=%u codec=%d white=%u zero=%u",
                                curFid, static_cast<int>(reassembled_.codec), whitePx, zeroPx);
#endif
                        loggedFirstKf_ = true;
                    }
                    // Confirmar Keyframe de inmediato para que el Host reanude deltas sin esperar 16 ms.
                    SendInputPacket();
                }
                Frame565Callback cb;
                {
                    std::lock_guard<std::mutex> lk(cbMutex_);
                    cb = frameCb_;
                }
                if (cb) cb(frame565_.data());
            } else if (needsKf) {
                SendKeyframeReq();
            }
        }
        return;
    }

    if (type == PacketType::Audio) {
        AudioPacket pkt{};
        if (!ValidateAudioPacket(data, len, pkt)) return;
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
        }
    }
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
    std::int64_t windowMs = NowMs();
    std::uint32_t framesInWindow = 0;
    std::uint32_t lastFrameCounted = 0;
    std::uint64_t bytesInWindow = 0;

    while (running_.load(std::memory_order_acquire)) {
        const std::int64_t nowNs = NowNs();
        if (nowNs - lastInputNs >= 16666667LL) {
            lastInputNs = nowNs;
            SendInputPacket();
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
        ::poll(fds, 2, 1);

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
                const std::uint32_t curFid = lastVideoFrameId_.load(std::memory_order_relaxed);
                if (curFid != lastFrameCounted) {
                    lastFrameCounted = curFid;
                    ++framesInWindow;
                }
            }
        }

        const std::int64_t nowMs = NowMs();
        if (nowMs - windowMs >= 1000) {
            const float secs = static_cast<float>(nowMs - windowMs) / 1000.0f;
            std::lock_guard<std::mutex> lk(statusMutex_);
            status_.state = state_.load(std::memory_order_relaxed);
            status_.hostIp = cfg_.hostIp;
            status_.slot = slot_;
            status_.videoFps = static_cast<float>(framesInWindow) / secs;
            status_.kbps = (static_cast<float>(bytesInWindow) * 8.0f) / (secs * 1000.0f);
            status_.lastFrameId = lastVideoFrameId_.load(std::memory_order_relaxed);
            status_.audioDelegatedSpu = audioDelegatedSpu_.load(std::memory_order_relaxed);
            status_.saveTransferred = saveTransferred_.load(std::memory_order_relaxed);
            status_.lastError = lastError_;
            framesInWindow = 0;
            bytesInWindow = 0;
            windowMs = nowMs;
        }
    }
#endif
}

ClientStatus OfflineClientSession::GetStatus() const {
    std::lock_guard<std::mutex> lk(statusMutex_);
    ClientStatus copy = status_;
    copy.state = state_.load(std::memory_order_relaxed);
    copy.slot = slot_;
    copy.hostIp = cfg_.hostIp;
    copy.lastFrameId = lastVideoFrameId_.load(std::memory_order_relaxed);
    copy.audioDelegatedSpu = audioDelegatedSpu_.load(std::memory_order_relaxed);
    copy.saveTransferred = saveTransferred_.load(std::memory_order_relaxed);
    if (!lastError_.empty()) copy.lastError = lastError_;
    return copy;
}

} // namespace penguinds
