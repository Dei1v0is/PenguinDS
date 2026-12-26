// PenguinDS - Hub Ni-Fi local en RAM (Ring Buffers / IPC sincronizado) para Host + N invitados.
// Solo asigna colas para el numero exacto de jugadores seleccionados (2..8).
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace penguinds {

class NiFiHub {
public:
    static constexpr int kMaxPlayers = 8;
    static constexpr std::size_t kMaxFrameBytes = 2048;
    static constexpr std::size_t kReplyStride = 1024;
    static constexpr std::size_t kRingCapacity = 64; // potencia de 2 por slot activo

    explicit NiFiHub(int playerCount);
    ~NiFiHub();

    NiFiHub(const NiFiHub&) = delete;
    NiFiHub& operator=(const NiFiHub&) = delete;

    int PlayerCount() const noexcept { return playerCount_; }
    void SetSlotActive(int slot, bool active) noexcept;
    void Reset() noexcept;
    // Despierta inmediatamente a cualquier hilo esperando en RecvReplies/RecvHostPacket.
    void Shutdown() noexcept;

    // Interfaz equivalente a melonDS::Platform::MP_* pero en RAM sincronizada.
    void Begin(int slot) noexcept;
    void End(int slot) noexcept;
    int SendPacket(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept;
    int RecvPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept;
    int SendCmd(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept;
    int SendReply(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp, std::uint16_t aid) noexcept;
    int SendAck(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept;
    int RecvHostPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept;
    std::uint16_t RecvReplies(int slot, std::uint8_t* outReplies15k, std::uint64_t timestamp, std::uint16_t aidMask) noexcept;

private:
    struct FrameEntry {
        std::uint64_t timestamp = 0;
        std::uint64_t cmdEpoch = 0; // >0 para CMD, 0 para ACK/paquetes regulares
        std::uint16_t length = 0;
        std::uint8_t data[kMaxFrameBytes]{};
    };

    struct RingQueue {
        std::mutex mutex;
        std::condition_variable cv;
        std::atomic<std::size_t> approxCount{0};
        std::array<FrameEntry, kRingCapacity> entries{};
        std::size_t head = 0;
        std::size_t tail = 0;
        std::size_t count = 0;

        void ClearLocked() noexcept {
            head = tail = count = 0;
            approxCount.store(0, std::memory_order_release);
        }
        bool Push(const std::uint8_t* data, int len, std::uint64_t ts, std::uint64_t cmdEpoch = 0) noexcept;
        int Pop(std::uint8_t* outData, std::uint64_t* outTs, std::uint64_t* outCmdEpoch = nullptr) noexcept;
        int PopWait(std::uint8_t* outData, std::uint64_t* outTs, std::uint64_t* outCmdEpoch,
                    const std::atomic<bool>& active, const std::atomic<bool>& shutdown, int timeoutUs) noexcept;
    };

    struct SlotState {
        std::atomic<bool> active{false};
        std::atomic<bool> mpBegun{false};
        std::atomic<bool> mpClientSeen{false};
        std::atomic<std::int64_t> lastHostPollMs{0};
        std::atomic<std::uint64_t> currentCmdEpoch{0};
        std::atomic<std::uint32_t> emptyHostPolls{0};
        std::atomic<std::uint32_t> consecutiveReplyTimeouts{0};
        RingQueue packetRx;
        RingQueue hostRx;
    };

    struct ReplySlot {
        std::uint64_t timestamp = 0;
        std::uint64_t validEpoch = 0;
        std::uint64_t repliedEpoch = 0;
        std::uint16_t length = 0;
        bool valid = false;
        std::uint8_t data[kReplyStride]{};
    };

    const int playerCount_;
    std::atomic<bool> shutdown_{false};
    std::atomic<std::int64_t> lastCmdTimeMs_{0};
    std::vector<std::unique_ptr<SlotState>> slots_;

    std::mutex replyMutex_;
    std::condition_variable replyCv_;
    std::uint64_t cmdEpoch_ = 0;
    std::array<ReplySlot, kMaxPlayers> replies_{};
};

} // namespace penguinds
