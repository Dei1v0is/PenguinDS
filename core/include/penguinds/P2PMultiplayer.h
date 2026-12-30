#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace melonDS { class NDS; struct WMServiceInfo; struct WMServicePacket; }

namespace penguinds {

constexpr int kP2PModeHost = 1;
constexpr int kP2PModeJoin = 2;
constexpr int kP2PModeDiscover = 3;

struct P2PStartResult {
    int code = 0; // 0=ok, -1=args, -2=game_active, -3=network, -4=cancelled, -5=version_mismatch
    std::string diagnostic;
};

// Peer-to-peer multiplayer session powered by WatermelonDS/melonDS WMService (HLE) + ENet 1.3.18.
// Each phone runs its own console and ROM independently — zero extra instances on Host.
class P2PMultiplayer {
public:
    static P2PStartResult StartHost(const std::string& playerName, int maxPlayers,
                                    uint32_t localAddr = 0, uint32_t ownerAddr = 0,
                                    unsigned ifIndex = 0);
    static P2PStartResult StartClient(const std::string& playerName, const std::string& hostIp,
                                      uint32_t localAddr = 0, uint32_t ownerAddr = 0,
                                      unsigned ifIndex = 0);
    static P2PStartResult StartDiscovery();
    static void CancelConnect(bool cancel) noexcept;
    static void Stop();
    static bool Kick(int playerId);
    static bool IsActive() noexcept;
    static bool IsGameAttached() noexcept;
    static int GetMode() noexcept;
    static std::string GetSnapshotJson();
    static void CopyAssignedMac(uint8_t outMac[6]) noexcept;
    static void PrepareMacForConfig(const std::string& seedName, uint8_t outMac[6]) noexcept;

    // Lifecycle hooks called by penguinds::Emulator (zero overhead when inactive).
    static void AttachConsole(melonDS::NDS* nds, void* userData, bool isFirmwareBoot);
    static void DetachConsole(melonDS::NDS* nds);
    static void SetFastForward(bool enabled) noexcept;
    static void OnFrame(uint32_t budgetUs);
    static void OnVBlank(uint64_t edgeUs);
    static bool CanPollHost() noexcept;
    static void PollHost() noexcept;
    static void WaitForHostEvent(uint64_t timeoutNs) noexcept;
    static uint64_t ConsumeFrameWaitNs() noexcept;
    static bool NeedsGuestCycles() noexcept;
    static bool IsClientPacing() noexcept;

    // IPC FIFO and scheduler hooks called from melonDS::NDS/GPU via Platform::WM_*.
    static void WmCapture(uint32_t word, void* userData) noexcept;
    static void WmClearFifo(void* userData) noexcept;
    static bool WmBlocksArm7(void* userData) noexcept;
    static void WmPoll(void* userData) noexcept;
    static void WmVBlank(void* userData) noexcept;
    static void WmFinishFrame(void* userData) noexcept;

    static bool OwnsWm(void* owner) noexcept;
    static melonDS::WMServiceInfo WmInfo(void* owner);
    static void WmAbort(void* owner);
    static uint16_t WmSend(uint16_t peers, const uint8_t* data, uint16_t length, void* owner);
    static int WmReceive(melonDS::WMServicePacket& packet, void* owner);
    static void WmReset(void* owner);

    // Transport hooks called from melonDS::Wifi / WMService via Platform::MP_*.
    static void MpBegin(void* userData) noexcept;
    static void MpEnd(void* userData) noexcept;
    static int MpSendPacket(uint8_t* data, int len, uint64_t timestamp, void* userData) noexcept;
    static int MpRecvPacket(uint8_t* data, uint64_t* timestamp, void* userData) noexcept;
    static int MpSendCmd(uint8_t* data, int len, uint64_t timestamp, void* userData) noexcept;
    static int MpSendReply(uint8_t* data, int len, uint64_t timestamp, uint16_t aid, void* userData) noexcept;
    static int MpSendAck(uint8_t* data, int len, uint64_t timestamp, void* userData) noexcept;
    static int MpRecvHostPacket(uint8_t* data, uint64_t* timestamp, void* userData) noexcept;
    static uint16_t MpRecvReplies(uint8_t* data, uint64_t timestamp, uint16_t aidmask, void* userData) noexcept;
};

} // namespace penguinds
