#include "penguinds/NiFiHub.h"

#include <algorithm>
#include <cstring>

namespace penguinds {

bool NiFiHub::RingQueue::Push(const std::uint8_t* data, int len, std::uint64_t ts) noexcept {
    if (!data || len <= 0 || static_cast<std::size_t>(len) > kMaxFrameBytes) return false;
    std::lock_guard<std::mutex> lk(mutex);
    if (count == kRingCapacity) {
        // Descartar el paquete mas antiguo para mantener baja latencia (~0 ms).
        head = (head + 1) & (kRingCapacity - 1);
        --count;
    }
    FrameEntry& e = entries[tail];
    e.timestamp = ts;
    e.length = static_cast<std::uint16_t>(len);
    std::memcpy(e.data, data, static_cast<std::size_t>(len));
    tail = (tail + 1) & (kRingCapacity - 1);
    ++count;
    return true;
}

int NiFiHub::RingQueue::Pop(std::uint8_t* outData, std::uint64_t* outTs) noexcept {
    if (!outData) return 0;
    std::lock_guard<std::mutex> lk(mutex);
    if (count == 0) return 0;
    const FrameEntry& e = entries[head];
    const int len = static_cast<int>(e.length);
    if (outTs) *outTs = e.timestamp;
    std::memcpy(outData, e.data, static_cast<std::size_t>(len));
    head = (head + 1) & (kRingCapacity - 1);
    --count;
    return len;
}

NiFiHub::NiFiHub(int playerCount)
    : playerCount_(std::clamp(playerCount, 2, kMaxPlayers)) {
    slots_.reserve(static_cast<std::size_t>(playerCount_));
    for (int i = 0; i < playerCount_; ++i) {
        auto s = std::make_unique<SlotState>();
        s->active.store(true, std::memory_order_relaxed);
        slots_.push_back(std::move(s));
    }
}

void NiFiHub::SetSlotActive(int slot, bool active) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->active.store(active, std::memory_order_release);
    if (!active) {
        {
            std::lock_guard<std::mutex> lk(slots_[slot]->packetRx.mutex);
            slots_[slot]->packetRx.Clear();
        }
        {
            std::lock_guard<std::mutex> lk(slots_[slot]->hostRx.mutex);
            slots_[slot]->hostRx.Clear();
        }
        std::lock_guard<std::mutex> lk(replyMutex_);
        replies_[slot].valid = false;
        replies_[slot].length = 0;
    }
}

void NiFiHub::Reset() noexcept {
    for (auto& s : slots_) {
        s->mpBegun.store(false, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(s->packetRx.mutex);
            s->packetRx.Clear();
        }
        {
            std::lock_guard<std::mutex> lk(s->hostRx.mutex);
            s->hostRx.Clear();
        }
    }
    std::lock_guard<std::mutex> lk(replyMutex_);
    for (auto& r : replies_) {
        r.valid = false;
        r.length = 0;
        r.timestamp = 0;
    }
}

void NiFiHub::Begin(int slot) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->mpBegun.store(true, std::memory_order_release);
}

void NiFiHub::End(int slot) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->mpBegun.store(false, std::memory_order_release);
}

int NiFiHub::SendPacket(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->packetRx.Push(data, len, timestamp);
    }
    return len;
}

int NiFiHub::RecvPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    return slots_[slot]->packetRx.Pop(outData, outTimestamp);
}

int NiFiHub::SendCmd(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->hostRx.Push(data, len, timestamp);
    }
    return len;
}

int NiFiHub::SendReply(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp, std::uint16_t aid) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    // Guardar respuesta indexada por slot del invitado (y mantener compatibilidad con AID 1..7).
    const int idx = (aid >= 1 && aid < kMaxPlayers) ? static_cast<int>(aid) : slot;
    if (idx < 0 || idx >= kMaxPlayers) return 0;

    std::lock_guard<std::mutex> lk(replyMutex_);
    ReplySlot& r = replies_[idx];
    if (!data || len <= 0) {
        r.valid = false;
        r.length = 0;
        r.timestamp = timestamp;
        return 0;
    }
    const std::size_t copyLen = std::min<std::size_t>(static_cast<std::size_t>(len), kReplyStride);
    std::memcpy(r.data, data, copyLen);
    r.length = static_cast<std::uint16_t>(copyLen);
    r.timestamp = timestamp;
    r.valid = true;
    return static_cast<int>(copyLen);
}

int NiFiHub::SendAck(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->hostRx.Push(data, len, timestamp);
    }
    return len;
}

int NiFiHub::RecvHostPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    if (!slots_[slot]->active.load(std::memory_order_acquire)) return -1;
    return slots_[slot]->hostRx.Pop(outData, outTimestamp);
}

std::uint16_t NiFiHub::RecvReplies(int /*slot*/, std::uint8_t* outReplies15k,
                                   std::uint64_t /*timestamp*/, std::uint16_t aidMask) noexcept {
    if (!outReplies15k || aidMask == 0) return 0;
    std::uint16_t receivedMask = 0;
    std::lock_guard<std::mutex> lk(replyMutex_);
    for (int aid = 1; aid < playerCount_; ++aid) {
        const std::uint16_t bit = static_cast<std::uint16_t>(1u << aid);
        if (!(aidMask & bit)) continue;
        ReplySlot& r = replies_[aid];
        if (!r.valid || r.length == 0) continue;
        std::uint8_t* dst = outReplies15k + static_cast<std::size_t>(aid - 1) * kReplyStride;
        std::memcpy(dst, r.data, r.length);
        receivedMask |= bit;
        r.valid = false;
        r.length = 0;
    }
    return receivedMask;
}

} // namespace penguinds
