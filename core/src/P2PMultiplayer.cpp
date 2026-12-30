#include "penguinds/P2PMultiplayer.h"

#include "LAN.h"
#include "MPInterface.h"
#include "WMService.h"
#include "wm_console.h"

#include "NDS.h"
#include "SPI.h"
#include "SPI_Firmware.h"
#include "GPU.h"
#include "ARM.h"
#include "Platform.h"

#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <poll.h>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <time.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

// Symbols referenced by upstream LAN.cpp (WatermelonDS / NucleoDual64-Android).
extern "C" {
volatile int seedless_mp_connect_cancel = 0;
volatile int seedless_mp_version_mismatch = 0;
volatile int seedless_mp_peer_build = 0;
volatile int seedless_mp_rejected_build = 0;
volatile int seedless_mp_rejected_count = 0;
}

namespace melonDS {

WMConsole::WMConsole(NDS& nds, void* userData, const char* dataDir, const uint64_t* framePtr)
    : Machine(nds),
      UserData(userData),
      Host{dataDir, framePtr},
      MainRAM(nds.MainRAM),
      MainRAMMask(nds.MainRAMMask) {}

u64 WMConsole::Timestamp() const {
    return Machine.GetSysClockCycles(0);
}

u16 WMConsole::VCount() const {
    return static_cast<u16>(Machine.GPU.VCount);
}

u16 WMConsole::Control(unsigned cpu) const {
    return cpu == 0 ? Machine.IPCFIFOCnt9 : Machine.IPCFIFOCnt7;
}

unsigned WMConsole::Level(unsigned cpu) const {
    // WMService expects cpu=0 to be ARM9's receive FIFO (ARM7->ARM9 = IPCFIFO7)
    // and cpu=1 to be ARM7's receive FIFO (ARM9->ARM7 = IPCFIFO9).
    return cpu == 0 ? Machine.IPCFIFO7.Level() : Machine.IPCFIFO9.Level();
}

u32 WMConsole::Peek() const {
    return Machine.IPCFIFO9.Peek();
}

void WMConsole::Pop() {
    (void)Machine.IPCFIFO9.Read();
}

void WMConsole::Reply(u32 word) {
    Machine.ARM7IOWrite32(0x04000188, word);
}

void WMConsole::Interrupt(unsigned cpu, unsigned irq) {
    Machine.SetIRQ(cpu, irq);
}

void WMConsole::ARM7Write8(u32 a, u8 v) {
    Machine.ARM7Write8(a, v);
}

void WMConsole::ARM7Write16(u32 a, u16 v) {
    Machine.ARM7Write16(a, v);
}

void WMConsole::ARM7Write32(u32 a, u32 v) {
    Machine.ARM7Write32(a, v);
}

std::array<u8, 6> WMConsole::Mac() const {
    std::array<u8, 6> mac{};
    const auto& fw = Machine.SPI.GetFirmware();
    if (fw.Buffer() && fw.Length() >= 0x40) {
        std::memcpy(mac.data(), fw.Buffer() + 0x36, 6);
    }
    return mac;
}

u8 WMConsole::RFChipType() const {
    const auto& fw = Machine.SPI.GetFirmware();
    return (fw.Buffer() && fw.Length() > 0x40) ? fw.Buffer()[0x40] : 0;
}

u16 WMConsole::Channels() const {
    const auto& fw = Machine.SPI.GetFirmware();
    if (fw.Buffer() && fw.Length() > 0x3D) {
        return static_cast<u16>(fw.Buffer()[0x3C]) |
               (static_cast<u16>(fw.Buffer()[0x3D]) << 8);
    }
    return 0x3FFE;
}

void WMConsole::Stop() {
    Machine.Stop(Platform::StopReason::External);
}

u32 WMConsole::ARM9Reg(unsigned i) const {
    if (i < 16) return Machine.ARM9.R[i];
    if (i == 16) return Machine.ARM9.R[15];
    if (i == 17) return Machine.ARM9.CPSR;
    return 0;
}

} // namespace melonDS

namespace penguinds {
const std::string& GetLocalDataDir(); // definido en Platform.cpp
namespace {

uint64_t SteadyNowUs() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

constexpr uint64_t kPauseGraceMs = 30000;
constexpr uint64_t kInterruptedDeadline = UINT64_MAX;

uint64_t ElapsedMs() noexcept {
#ifdef __ANDROID__
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);
    return static_cast<uint64_t>(now.tv_sec) * 1000ULL +
           static_cast<uint64_t>(now.tv_nsec) / 1000000ULL;
#else
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
}

std::string JsonQuote(const std::string& value) {
    std::string out = "\"";
    out.reserve(value.size() + 2);
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 32) {
            static const char kHex[] = "0123456789abcdef";
            out += "\\u00";
            out += kHex[c >> 4];
            out += kHex[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    out += '"';
    return out;
}

std::string IpToString(uint32_t raw) {
    in_addr ip{};
    ip.s_addr = raw;
    char buf[INET_ADDRSTRLEN]{};
    inet_ntop(AF_INET, &ip, buf, sizeof(buf));
    return buf;
}

uint32_t Fnv1a(const std::string& s) noexcept {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

struct SocketWake {
    int fds[2] = {-1, -1};
    bool pending = false;

    ~SocketWake() { Close(); }

    void Close() noexcept {
        for (int& fd : fds) {
            if (fd >= 0) ::close(fd);
            fd = -1;
        }
        pending = false;
    }

    bool Open(ENetSocketFailure* failure) noexcept {
        if (fds[0] >= 0) return true;
        if (::pipe(fds) != 0) {
            enet_socket_failure_record(failure, "worker_pipe", errno);
            return false;
        }
        for (int fd : fds) {
            if (::fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
                enet_socket_failure_record(failure, "worker_pipe_nonblock", errno);
                Close();
                return false;
            }
            if (::fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
                enet_socket_failure_record(failure, "worker_pipe_cloexec", errno);
                Close();
                return false;
            }
        }
        return true;
    }

    void Signal() noexcept {
        if (pending || fds[1] < 0) return;
        const uint8_t v = 1;
        ssize_t r;
        do { r = ::write(fds[1], &v, sizeof(v)); } while (r < 0 && errno == EINTR);
        pending = (r > 0) || (r < 0 && errno == EAGAIN);
    }

    void Consume() noexcept {
        uint8_t buf[64];
        ssize_t r;
        do { r = ::read(fds[0], buf, sizeof(buf)); } while (r > 0 || (r < 0 && errno == EINTR));
        pending = false;
    }
};

struct ActiveWM {
    melonDS::NDS* nds = nullptr;
    void* userData = nullptr;
    uint64_t frameCounter = 0;
    std::string dataDir;
    std::unique_ptr<melonDS::WMConsole> console;
    std::unique_ptr<melonDS::WMService> service;
};

struct P2PSession {
    std::mutex mutex;
    std::mutex lifecycle;
    std::condition_variable wake;
    SocketWake socketWake;
    std::shared_ptr<melonDS::LAN> lan;
    std::thread worker;
    std::atomic<bool> enabled{false};
    std::atomic<bool> readable{false};
    std::atomic<bool> game{false};
    std::atomic<bool> clientPacing{false};
    std::atomic<bool> fastForward{false};
    std::atomic<uint64_t> pauseDeadline{0};
    bool stopping = false;
    bool receiving = false;
    int mode = 0;
    uint8_t mac[6]{0x00, 0x09, 0xBF, 0x11, 0x22, 0x33};
    uint64_t sent = 0;
    uint64_t received = 0;
    uint64_t replies = 0;
    std::string error;
    std::string snapshot =
        "{\"mode\":0,\"game\":false,\"players\":[],\"rooms\":[],\"error\":\"\"}";

    // Guarded by wmMutex (separate from mutex to avoid lock inversion with IPC FIFO hooks).
    std::mutex wmMutex;
    std::atomic<melonDS::WMService*> wmServicePtr{nullptr};
    std::atomic<void*> wmOwner{nullptr};
    ActiveWM activeWm;

    // Event wakeup so emu thread avoids blind 200-250 us polling loops during P2P play.
    std::mutex rxCvMutex;
    std::condition_variable rxCv;
    std::atomic<uint64_t> rxSeq{0};
    std::atomic<uint64_t> frameWaitNs{0};

    ~P2PSession() { Stop(); }

    void UpdateSnapshotLocked() {
        char macStr[18];
        std::snprintf(macStr, sizeof(macStr), "%02x:%02x:%02x:%02x:%02x:%02x",
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        const auto wm = lan ? lan->GetWMServiceInfo() : melonDS::WMServiceInfo{};
        std::ostringstream json;
        json << "{\"mode\":" << mode
             << ",\"game\":" << (game.load(std::memory_order_relaxed) ? "true" : "false")
             << ",\"wm_session\":" << wm.Session
             << ",\"wm_peers\":" << wm.Peers
             << ",\"wm_version\":" << static_cast<unsigned>(melonDS::WMServiceVersion)
             << ",\"firmware_boot_mask\":" << (lan ? lan->GetFirmwareBootMask() : 0)
             << ",\"version_mismatch\":" << (seedless_mp_version_mismatch ? "true" : "false")
             << ",\"peer_build\":" << seedless_mp_peer_build
             << ",\"rejected_build\":" << seedless_mp_rejected_build
             << ",\"rejected_count\":" << seedless_mp_rejected_count
             << ",\"mac\":" << JsonQuote(macStr)
             << ",\"sent\":" << sent
             << ",\"received\":" << received
             << ",\"replies\":" << replies
             << ",\"error\":" << JsonQuote(error)
             << ",\"players\":[";
        if (lan && mode != kP2PModeDiscover) {
            const auto players = lan->GetPlayerList();
            for (size_t i = 0; i < players.size(); ++i) {
                const auto& p = players[i];
                if (i > 0) json << ',';
                json << "{\"id\":" << p.ID
                     << ",\"name\":" << JsonQuote(p.Name)
                     << ",\"status\":" << static_cast<int>(p.Status)
                     << ",\"address\":" << JsonQuote(IpToString(p.Address))
                     << ",\"local\":" << (p.IsLocalPlayer ? "true" : "false")
                     << ",\"ping\":" << p.Ping << '}';
            }
        }
        json << "],\"rooms\":[";
        if (lan && mode == kP2PModeDiscover) {
            const auto rooms = lan->GetDiscoveryList();
            size_t idx = 0;
            for (const auto& entry : rooms) {
                if (idx++ > 0) json << ',';
                // LAN::ProcessDiscovery stores the map key in host byte order (ntohl);
                // convert back with htonl before inet_ntop so the IPv4 is not reversed.
                json << "{\"address\":" << JsonQuote(IpToString(htonl(entry.first)))
                     << ",\"name\":" << JsonQuote(entry.second.SessionName)
                     << ",\"players\":" << static_cast<unsigned>(entry.second.NumPlayers)
                     << ",\"max\":" << static_cast<unsigned>(entry.second.MaxPlayers)
                     << ",\"status\":" << static_cast<unsigned>(entry.second.Status) << '}';
            }
        }
        json << "]}";
        snapshot = json.str();
    }

    void RunWorker() {
        std::unique_lock<std::mutex> lock(mutex);
        uint64_t lastSnapshotMs = 0;
        uint64_t lastEventSeq = 0;
        while (!stopping && lan) {
            if (receiving) {
                wake.wait(lock, [this] { return stopping || !receiving || !lan; });
                continue;
            }
            socketWake.Consume();
            lan->Flush();
            lan->Process();
            lan->Flush();
            const uint64_t eventSeq = lan->GetWMServiceEventSeq();
            if (eventSeq != lastEventSeq || lan->HasPendingWMService()) {
                lastEventSeq = eventSeq;
                rxSeq.fetch_add(1, std::memory_order_release);
                rxCv.notify_all();
            }
            readable.store(lan->HasPendingPacket(), std::memory_order_release);
            const bool processAgain = lan->HasPendingWMDispatch();
            const uint64_t nowMs = ElapsedMs();
            if (nowMs - lastSnapshotMs >= 100) {
                UpdateSnapshotLocked();
                lastSnapshotMs = nowMs;
            }
            pollfd fds[2] = {
                {lan->GetSocket(), POLLIN, 0},
                {socketWake.fds[0], POLLIN, 0},
            };
            const int nfds = (fds[0].fd >= 0) ? 2 : 1;
            pollfd* pollPtr = (fds[0].fd >= 0) ? fds : &fds[1];
            const int pollTimeoutMs = game.load(std::memory_order_relaxed) ? 4 : 8;
            lock.unlock();
            if (processAgain) {
                std::this_thread::yield();
            } else {
                ::poll(pollPtr, static_cast<nfds_t>(nfds), pollTimeoutMs);
            }
            lock.lock();
        }
    }

    void Stop() {
        std::thread joinThread;
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
            enabled.store(false, std::memory_order_release);
            readable.store(false, std::memory_order_release);
            clientPacing.store(false, std::memory_order_release);
            rxSeq.fetch_add(1, std::memory_order_release);
            rxCv.notify_all();
            socketWake.Signal();
            wake.notify_all();
            joinThread = std::move(worker);
        }
        if (joinThread.joinable()) {
            joinThread.join();
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (lan) {
                if (mode == kP2PModeDiscover) lan->EndDiscovery();
                else lan->EndSession();
                lan.reset();
            }
            socketWake.Close();
            mode = 0;
            pauseDeadline.store(0, std::memory_order_release);
            sent = received = replies = 0;
            UpdateSnapshotLocked();
        }
    }
};

P2PSession& Session() {
    static P2PSession s;
    return s;
}

std::string FormatDiag(const ENetSocketFailure& f) {
    if (!f.operation) return {};
    char buf[256];
    if (f.retryOperation) {
        std::snprintf(buf, sizeof(buf), "op=%s code=%d retry=%s retry_code=%d",
                      f.operation, f.code, f.retryOperation, f.retryCode);
    } else {
        std::snprintf(buf, sizeof(buf), "op=%s code=%d", f.operation, f.code);
    }
    return buf;
}

struct ReceiveWaitCtx {
    P2PSession& s;
    std::unique_lock<std::mutex>& lock;
    std::shared_ptr<melonDS::LAN> transport;

    bool Valid() const noexcept {
        return s.enabled.load(std::memory_order_acquire) && s.lan == transport;
    }

    static void Wait(void* ctx, int timeoutMs) {
        auto& call = *static_cast<ReceiveWaitCtx*>(ctx);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        call.s.receiving = true;
        while (call.Valid()) {
            call.s.socketWake.Consume();
            call.transport->Flush();
            call.transport->Process();
            call.transport->Flush();
            call.s.readable.store(call.transport->HasPendingPacket(), std::memory_order_release);
            if (call.transport->GetReceiveQueueSize() != 0) break;
            const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (remaining <= 0) break;
            pollfd fds[2] = {
                {call.transport->GetSocket(), POLLIN, 0},
                {call.s.socketWake.fds[0], POLLIN, 0},
            };
            call.lock.unlock();
            const int r = ::poll(fds, 2, static_cast<int>(remaining));
            const int err = errno;
            call.lock.lock();
            if (r < 0 && err != EINTR) break;
        }
        call.s.receiving = false;
        call.s.wake.notify_all();
    }
};

P2PStartResult StartSession(int mode, const std::string& name, const std::string& host,
                            int maxPlayers, uint32_t localAddr, uint32_t ownerAddr,
                            unsigned ifIndex) {
    const int clampedMax = (maxPlayers < 2) ? 2 : (maxPlayers > 16 ? 16 : maxPlayers);
    if (name.size() > 31 || host.size() > 253) {
        return {-1, "invalid_name_or_host"};
    }
    auto& s = Session();
    std::lock_guard<std::mutex> lifeLk(s.lifecycle);
    if (s.game.load(std::memory_order_acquire) && mode != kP2PModeDiscover) {
        return {-2, "game_active"};
    }
    s.Stop();
    seedless_mp_version_mismatch = 0;
    seedless_mp_peer_build = 0;
    seedless_mp_rejected_build = 0;
    seedless_mp_rejected_count = 0;

    uint8_t mac[6]{};
    P2PMultiplayer::PrepareMacForConfig(name.empty() ? "PenguinDS" : name, mac);

    std::lock_guard<std::mutex> lock(s.mutex);
    s.lan = std::make_shared<melonDS::LAN>();
    ENetSocketFailure failure{};
    melonDS::LAN::GroupInterface group{};
    const melonDS::LAN::GroupInterface* groupPtr = nullptr;
    if (ifIndex > 0 && (localAddr != 0 || ownerAddr != 0)) {
        group.LocalAddress = localAddr;
        group.OwnerAddress = ownerAddr;
        group.Index = ifIndex;
        groupPtr = &group;
    }

    bool ok = false;
    if (mode == kP2PModeHost) {
        ok = s.lan->StartHost(name.c_str(), clampedMax, /*hle=*/true, groupPtr, &failure);
    } else if (mode == kP2PModeJoin) {
        ok = s.lan->StartClient(name.c_str(), host.c_str(), /*hle=*/true, groupPtr, &failure);
    } else {
        ok = s.lan->StartDiscovery();
    }

    if (!ok) {
        const std::string diag = FormatDiag(failure);
        s.lan.reset();
        if (mode == kP2PModeJoin && seedless_mp_connect_cancel) {
            s.error.clear();
            s.UpdateSnapshotLocked();
            return {-4, "cancelled"};
        }
        if (mode == kP2PModeJoin && seedless_mp_version_mismatch) {
            s.error = "La sala usa otra versión de PenguinDS.";
            s.UpdateSnapshotLocked();
            return {-5, "version_mismatch"};
        }
        s.error = "No se pudo abrir la sesión multijugador P2P.";
        s.UpdateSnapshotLocked();
        return {-3, diag};
    }

    if (!s.socketWake.Open(&failure)) {
        const std::string diag = FormatDiag(failure);
        s.lan.reset();
        s.error = "No se pudo crear el pipe de señalización P2P.";
        s.UpdateSnapshotLocked();
        return {-3, diag};
    }

    s.lan->SetFlushOnSend(true);
    s.lan->PrioritizeTraffic();
    std::memcpy(s.mac, mac, sizeof(s.mac));
    s.sent = s.received = s.replies = 0;
    s.mode = mode;
    s.error.clear();
    s.stopping = false;
    s.enabled.store(mode != kP2PModeDiscover, std::memory_order_release);
    s.clientPacing.store(mode == kP2PModeJoin, std::memory_order_release);
    s.UpdateSnapshotLocked();
    s.worker = std::thread([&s] { s.RunWorker(); });
    return {0, {}};
}

bool OwnsWm(const P2PSession& s, void* owner) noexcept {
    return owner && s.wmOwner.load(std::memory_order_acquire) == owner &&
           s.enabled.load(std::memory_order_acquire) &&
           s.game.load(std::memory_order_acquire) && s.lan;
}

} // namespace

void P2PMultiplayer::PrepareMacForConfig(const std::string& seedName, uint8_t outMac[6]) noexcept {
    // Generate a stable-per-session, locally administered unicast MAC so two phones
    // sharing the same firmware.bin (or even the same username) never collide.
    static uint32_t sessionSalt = []() noexcept {
        std::random_device rd;
        return rd() ^ static_cast<uint32_t>(::getpid() * 2654435761u);
    }();
    const uint32_t h1 = Fnv1a(seedName.empty() ? "PenguinDS" : seedName);
    const uint32_t h2 = Fnv1a("pds-mac:" + seedName + ":" +
                              std::to_string(ElapsedMs() & 0xFFFFu) + ":" +
                              std::to_string(sessionSalt));
    outMac[0] = 0x02; // locally administered, unicast
    outMac[1] = 0x09;
    outMac[2] = 0xBF;
    outMac[3] = static_cast<uint8_t>(((h1 >> 16) ^ (sessionSalt >> 8)) & 0xFF);
    outMac[4] = static_cast<uint8_t>(((h1 >> 8) ^ sessionSalt) & 0xFF);
    outMac[5] = static_cast<uint8_t>((h1 ^ h2) & 0xFF);
    if (outMac[5] == 0x00) outMac[5] = 0x01;
}

P2PStartResult P2PMultiplayer::StartHost(const std::string& playerName, int maxPlayers,
                                         uint32_t localAddr, uint32_t ownerAddr,
                                         unsigned ifIndex) {
    const std::string safeName = playerName.empty() ? "Host" : playerName.substr(0, 31);
    return StartSession(kP2PModeHost, safeName, "", maxPlayers, localAddr, ownerAddr, ifIndex);
}

P2PStartResult P2PMultiplayer::StartClient(const std::string& playerName, const std::string& hostIp,
                                           uint32_t localAddr, uint32_t ownerAddr,
                                           unsigned ifIndex) {
    const std::string safeName = playerName.empty() ? "Jugador" : playerName.substr(0, 31);
    return StartSession(kP2PModeJoin, safeName, hostIp, 16, localAddr, ownerAddr, ifIndex);
}

P2PStartResult P2PMultiplayer::StartDiscovery() {
    return StartSession(kP2PModeDiscover, "PenguinDS", "", 16, 0, 0, 0);
}

void P2PMultiplayer::CancelConnect(bool cancel) noexcept {
    seedless_mp_connect_cancel = cancel ? 1 : 0;
}

void P2PMultiplayer::Stop() {
    auto& s = Session();
    std::lock_guard<std::mutex> lifeLk(s.lifecycle);
    s.Stop();
}

bool P2PMultiplayer::Kick(int playerId) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!s.lan || s.mode != kP2PModeHost) return false;
    const bool ok = s.lan->Kick(playerId);
    s.UpdateSnapshotLocked();
    s.socketWake.Signal();
    return ok;
}

bool P2PMultiplayer::IsActive() noexcept {
    return Session().enabled.load(std::memory_order_acquire);
}

bool P2PMultiplayer::IsGameAttached() noexcept {
    auto& s = Session();
    return s.enabled.load(std::memory_order_acquire) && s.game.load(std::memory_order_acquire);
}

int P2PMultiplayer::GetMode() noexcept {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    return s.mode;
}

std::string P2PMultiplayer::GetSnapshotJson() {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    s.UpdateSnapshotLocked();
    return s.snapshot;
}

void P2PMultiplayer::CopyAssignedMac(uint8_t outMac[6]) noexcept {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    std::memcpy(outMac, s.mac, 6);
}

void P2PMultiplayer::AttachConsole(melonDS::NDS* nds, void* userData, bool isFirmwareBoot) {
    if (!nds) return;
    auto& s = Session();
    if (!s.enabled.load(std::memory_order_acquire)) return;

    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.lan || !s.enabled.load(std::memory_order_acquire)) return;
        s.lan->SetFirmwareBoot(isFirmwareBoot);
        s.game.store(true, std::memory_order_release);
        s.wmOwner.store(userData, std::memory_order_release);
        s.socketWake.Signal();
        s.UpdateSnapshotLocked();
    }

    std::lock_guard<std::mutex> wlk(s.wmMutex);
    s.activeWm.service.reset();
    s.activeWm.console.reset();
    s.activeWm.nds = nds;
    s.activeWm.userData = userData;
    s.activeWm.frameCounter = 0;
    s.activeWm.dataDir = GetLocalDataDir();
    s.activeWm.console = std::make_unique<melonDS::WMConsole>(
        *nds, userData, s.activeWm.dataDir.c_str(), &s.activeWm.frameCounter);
    s.activeWm.service = std::make_unique<melonDS::WMService>(*s.activeWm.console);
    s.wmServicePtr.store(s.activeWm.service.get(), std::memory_order_release);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "PenguinDS",
        "P2P WMService attached (mode=%d, firmware=%d)", s.mode, isFirmwareBoot ? 1 : 0);
#endif
}

void P2PMultiplayer::DetachConsole(melonDS::NDS* nds) {
    auto& s = Session();
    {
        std::lock_guard<std::mutex> wlk(s.wmMutex);
        if (nds && s.activeWm.nds != nds) return;
        s.wmServicePtr.store(nullptr, std::memory_order_release);
        if (s.activeWm.service) {
            s.activeWm.service->Reset();
            s.activeWm.service.reset();
        }
        s.activeWm.console.reset();
        s.activeWm.nds = nullptr;
        s.activeWm.userData = nullptr;
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    s.wmOwner.store(nullptr, std::memory_order_release);
    s.game.store(false, std::memory_order_release);
    if (s.lan) s.lan->SetFirmwareBoot(false);
    s.socketWake.Signal();
    s.UpdateSnapshotLocked();
}

void P2PMultiplayer::SetFastForward(bool enabled) noexcept {
    Session().fastForward.store(enabled, std::memory_order_relaxed);
}

void P2PMultiplayer::OnFrame(uint32_t budgetUs) {
    auto& s = Session();
    melonDS::WMService* svc = s.wmServicePtr.load(std::memory_order_acquire);
    if (!svc) return;
    __atomic_fetch_add(&s.activeWm.frameCounter, 1ULL, __ATOMIC_RELEASE);
    const uint64_t nowUs = SteadyNowUs();
    svc->SetFrameDeadline(budgetUs ? (nowUs + budgetUs) : 0);
    svc->Poll();
    if (svc->CanPollHost()) {
        svc->PollHost();
    }
    svc->SetFrameDeadline(0);
}

bool P2PMultiplayer::CanPollHost() noexcept {
    melonDS::WMService* svc = Session().wmServicePtr.load(std::memory_order_acquire);
    return svc && svc->CanPollHost();
}

void P2PMultiplayer::PollHost() noexcept {
    melonDS::WMService* svc = Session().wmServicePtr.load(std::memory_order_acquire);
    if (svc && svc->CanPollHost()) {
        svc->PollHost();
    }
}

void P2PMultiplayer::WaitForHostEvent(uint64_t timeoutNs) noexcept {
    auto& s = Session();
    if (timeoutNs == 0) return;
    const uint64_t observed = s.rxSeq.load(std::memory_order_acquire);
    std::unique_lock<std::mutex> lk(s.rxCvMutex);
    s.rxCv.wait_for(lk, std::chrono::nanoseconds(timeoutNs), [&s, observed] {
        return s.rxSeq.load(std::memory_order_acquire) != observed ||
               !s.enabled.load(std::memory_order_acquire);
    });
}

uint64_t P2PMultiplayer::ConsumeFrameWaitNs() noexcept {
    return Session().frameWaitNs.exchange(0ULL, std::memory_order_relaxed);
}

bool P2PMultiplayer::NeedsGuestCycles() noexcept {
    melonDS::WMService* svc = Session().wmServicePtr.load(std::memory_order_acquire);
    return svc && svc->NeedsGuestCycles();
}

void P2PMultiplayer::OnVBlank(uint64_t edgeUs) {
    auto& s = Session();
    if (s.fastForward.load(std::memory_order_relaxed)) return;
    melonDS::WMService* svc = s.wmServicePtr.load(std::memory_order_acquire);
    if (!svc) return;
    const uint64_t t0 = SteadyNowUs();
    svc->WaitAtVBlank(edgeUs);
    const uint64_t dt = SteadyNowUs() - t0;
    if (dt > 0) s.frameWaitNs.fetch_add(dt * 1000ULL, std::memory_order_relaxed);
}

bool P2PMultiplayer::IsClientPacing() noexcept {
    auto& s = Session();
    return s.enabled.load(std::memory_order_acquire) &&
           s.clientPacing.load(std::memory_order_acquire);
}

void P2PMultiplayer::WmCapture(uint32_t word, void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return;
    if (auto* svc = s.wmServicePtr.load(std::memory_order_acquire)) {
        svc->Capture(word);
    }
}

void P2PMultiplayer::WmClearFifo(void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return;
    if (auto* svc = s.wmServicePtr.load(std::memory_order_acquire)) {
        svc->ClearFIFO();
    }
}

bool P2PMultiplayer::WmBlocksArm7(void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return false;
    if (auto* svc = s.wmServicePtr.load(std::memory_order_acquire)) {
        return svc->BlocksARM7();
    }
    return false;
}

void P2PMultiplayer::WmPoll(void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return;
    if (auto* svc = s.wmServicePtr.load(std::memory_order_acquire)) {
        svc->Poll();
    }
}

void P2PMultiplayer::WmVBlank(void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return;
    if (s.fastForward.load(std::memory_order_relaxed)) return;
    if (auto* svc = s.wmServicePtr.load(std::memory_order_acquire)) {
        const uint64_t t0 = SteadyNowUs();
        svc->WaitAtVBlank(t0);
        const uint64_t dt = SteadyNowUs() - t0;
        if (dt > 0) s.frameWaitNs.fetch_add(dt * 1000ULL, std::memory_order_relaxed);
    }
}

void P2PMultiplayer::WmFinishFrame(void* userData) noexcept {
    auto& s = Session();
    if (s.wmOwner.load(std::memory_order_acquire) != userData) return;
    if (s.wmServicePtr.load(std::memory_order_acquire)) {
        __atomic_fetch_add(&s.activeWm.frameCounter, 1ULL, __ATOMIC_RELEASE);
    }
}

// In HLE WMService mode, LAN is strictly a WMService message transport (WMServiceHLE=true).
// Forwarding raw melonDS::Wifi MP_* frames into LAN::SendPacketGeneric sets WMServiceTerminal=true,
// which triggers Fatal("strict transport violation") -> nds.Stop() (black screen).
void P2PMultiplayer::MpBegin(void*) noexcept {}
void P2PMultiplayer::MpEnd(void*) noexcept {}
int P2PMultiplayer::MpSendPacket(uint8_t*, int, uint64_t, void*) noexcept { return 0; }
int P2PMultiplayer::MpRecvPacket(uint8_t*, uint64_t*, void*) noexcept { return 0; }
int P2PMultiplayer::MpSendCmd(uint8_t*, int, uint64_t, void*) noexcept { return 0; }
int P2PMultiplayer::MpSendReply(uint8_t*, int, uint64_t, uint16_t, void*) noexcept { return 0; }
int P2PMultiplayer::MpSendAck(uint8_t*, int, uint64_t, void*) noexcept { return 0; }
int P2PMultiplayer::MpRecvHostPacket(uint8_t*, uint64_t*, void*) noexcept { return 0; }
uint16_t P2PMultiplayer::MpRecvReplies(uint8_t*, uint64_t, uint16_t, void*) noexcept { return 0; }

bool P2PMultiplayer::OwnsWm(void* owner) noexcept {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    return ::penguinds::OwnsWm(s, owner);
}

melonDS::WMServiceInfo P2PMultiplayer::WmInfo(void* owner) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (::penguinds::OwnsWm(s, owner)) return s.lan->GetWMServiceInfo();
    return melonDS::WMServiceInfo{};
}

void P2PMultiplayer::WmAbort(void* owner) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!::penguinds::OwnsWm(s, owner)) return;
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "PenguinDS",
        "P2P WMService abort requested (mode=%d, sent=%llu, recv=%llu)",
        s.mode, static_cast<unsigned long long>(s.sent), static_cast<unsigned long long>(s.received));
#endif
    s.lan->EndSession();
    s.enabled.store(false, std::memory_order_release);
    s.readable.store(false, std::memory_order_release);
    s.stopping = true;
    s.error = "Este modo inalámbrico no es compatible con esta sala P2P.";
    s.wake.notify_all();
    s.socketWake.Signal();
    s.UpdateSnapshotLocked();
}

uint16_t P2PMultiplayer::WmSend(uint16_t peers, const uint8_t* data, uint16_t length, void* owner) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!::penguinds::OwnsWm(s, owner)) return 0;
    const uint16_t sent = s.lan->SendWMService(peers, data, length);
    if (sent) {
        ++s.sent;
        s.socketWake.Signal();
    }
    return sent;
}

int P2PMultiplayer::WmReceive(melonDS::WMServicePacket& packet, void* owner) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (!::penguinds::OwnsWm(s, owner)) return -1;
    const int r = s.lan->ReceiveWMService(packet);
    if (s.lan->HasPendingWMDispatch()) s.socketWake.Signal();
    if (r > 0) ++s.received;
    return r;
}

void P2PMultiplayer::WmReset(void* owner) {
    auto& s = Session();
    std::lock_guard<std::mutex> lock(s.mutex);
    if (::penguinds::OwnsWm(s, owner)) s.lan->ResetWMService();
}

} // namespace penguinds

namespace melonDS::Platform {

void WM_Capture(u32 word, void* userdata) {
    penguinds::P2PMultiplayer::WmCapture(word, userdata);
}

void WM_ClearFIFO(void* userdata) {
    penguinds::P2PMultiplayer::WmClearFifo(userdata);
}

bool WM_BlocksARM7(void* userdata) {
    return penguinds::P2PMultiplayer::WmBlocksArm7(userdata);
}

void WM_Poll(void* userdata) {
    penguinds::P2PMultiplayer::WmPoll(userdata);
}

void WM_VBlank(void* userdata) {
    penguinds::P2PMultiplayer::WmVBlank(userdata);
}

void WM_FinishFrame(void* userdata) {
    penguinds::P2PMultiplayer::WmFinishFrame(userdata);
}

WMServiceInfo MP_WMInfo(void* owner) {
    return penguinds::P2PMultiplayer::WmInfo(owner);
}

void MP_WMAbort(void* owner) {
    penguinds::P2PMultiplayer::WmAbort(owner);
}

u16 MP_WMSend(u16 peers, const u8* data, u16 length, void* owner) {
    return penguinds::P2PMultiplayer::WmSend(peers, data, length, owner);
}

int MP_WMReceive(WMServicePacket& packet, void* owner) {
    return penguinds::P2PMultiplayer::WmReceive(packet, owner);
}

void MP_WMReset(void* owner) {
    penguinds::P2PMultiplayer::WmReset(owner);
}

} // namespace melonDS::Platform
