#include "penguinds/NiFiHub.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace penguinds {
namespace {

using SteadyClock = std::chrono::steady_clock;

std::int64_t NowMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        SteadyClock::now().time_since_epoch()).count();
}

// Margen de actividad para saber si un invitado/host esta realmente dentro de una sesion MP CMD/REPLY.
constexpr std::int64_t kMpActiveWindowMs = 2000;
// Ventana mas estricta para esperar respuestas de un invitado en RecvReplies (evita congelar al Host
// si un invitado se atraso durante una escena pesada o carga).
constexpr std::int64_t kMpReplyFreshWindowMs = 400;
// Tiempo maximo adaptativo que el Host espera las respuestas CMD de invitados activos:
// 6 ms nominal (cabe dentro de un frame DS de 16.7 ms) y 2 ms de backoff tras 2 timeouts seguidos.
constexpr int kHostReplyWaitMs = 6;
constexpr int kHostReplyBackoffMs = 2;
// Tiempo maximo (us) que un invitado espera un CMD/ACK cuando la cola esta vacia, y frecuencia de espera
// (Wifi::USTimer corre cada 8 us de tiempo DS; bloquear 2 ms por tick congelaba al invitado a ~30 fps).
constexpr int kClientHostWaitUs = 500;
constexpr std::uint32_t kClientEmptyWaitStride = 16;

} // namespace

bool NiFiHub::RingQueue::Push(const std::uint8_t* data, int len, std::uint64_t ts, std::uint64_t cmdEpoch) noexcept {
    if (!data || len <= 0 || static_cast<std::size_t>(len) > kMaxFrameBytes) return false;
    {
        std::lock_guard<std::mutex> lk(mutex);
        if (count == kRingCapacity) {
            // Descartar el paquete mas antiguo para mantener baja latencia.
            head = (head + 1) & (kRingCapacity - 1);
            --count;
        }
        FrameEntry& e = entries[tail];
        e.timestamp = ts;
        e.cmdEpoch = cmdEpoch;
        e.length = static_cast<std::uint16_t>(len);
        std::memcpy(e.data, data, static_cast<std::size_t>(len));
        tail = (tail + 1) & (kRingCapacity - 1);
        ++count;
        approxCount.store(count, std::memory_order_release);
    }
    cv.notify_one();
    return true;
}

int NiFiHub::RingQueue::Pop(std::uint8_t* outData, std::uint64_t* outTs, std::uint64_t* outCmdEpoch) noexcept {
    if (!outData) return 0;
    if (approxCount.load(std::memory_order_acquire) == 0) return 0;
    std::lock_guard<std::mutex> lk(mutex);
    if (count == 0) return 0;
    const FrameEntry& e = entries[head];
    const int len = static_cast<int>(e.length);
    if (outTs) *outTs = e.timestamp;
    if (outCmdEpoch) *outCmdEpoch = e.cmdEpoch;
    std::memcpy(outData, e.data, static_cast<std::size_t>(len));
    head = (head + 1) & (kRingCapacity - 1);
    --count;
    approxCount.store(count, std::memory_order_release);
    return len;
}

int NiFiHub::RingQueue::PopWait(std::uint8_t* outData, std::uint64_t* outTs, std::uint64_t* outCmdEpoch,
                                const std::atomic<bool>& active, const std::atomic<bool>& shutdown,
                                int timeoutUs) noexcept {
    if (!outData) return 0;
    std::unique_lock<std::mutex> lk(mutex);
    if (count == 0 && timeoutUs > 0 && active.load(std::memory_order_acquire) &&
        !shutdown.load(std::memory_order_acquire)) {
        const auto deadline = SteadyClock::now() + std::chrono::microseconds(timeoutUs);
        cv.wait_until(lk, deadline, [&] {
            return count > 0 ||
                   !active.load(std::memory_order_acquire) ||
                   shutdown.load(std::memory_order_acquire);
        });
    }
    if (!active.load(std::memory_order_acquire) || shutdown.load(std::memory_order_acquire)) {
        return -1;
    }
    if (count == 0) return 0;
    const FrameEntry& e = entries[head];
    const int len = static_cast<int>(e.length);
    if (outTs) *outTs = e.timestamp;
    if (outCmdEpoch) *outCmdEpoch = e.cmdEpoch;
    std::memcpy(outData, e.data, static_cast<std::size_t>(len));
    head = (head + 1) & (kRingCapacity - 1);
    --count;
    approxCount.store(count, std::memory_order_release);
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

NiFiHub::~NiFiHub() {
    Shutdown();
}

void NiFiHub::Shutdown() noexcept {
    shutdown_.store(true, std::memory_order_release);
    for (auto& s : slots_) {
        s->hostRx.cv.notify_all();
        s->packetRx.cv.notify_all();
    }
    replyCv_.notify_all();
}

void NiFiHub::SetSlotActive(int slot, bool active) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->active.store(active, std::memory_order_release);
    if (!active) {
        slots_[slot]->mpClientSeen.store(false, std::memory_order_release);
        slots_[slot]->lastHostPollMs.store(0, std::memory_order_release);
        slots_[slot]->currentCmdEpoch.store(0, std::memory_order_release);
        slots_[slot]->emptyHostPolls.store(0, std::memory_order_relaxed);
        slots_[slot]->consecutiveReplyTimeouts.store(0, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(slots_[slot]->packetRx.mutex);
            slots_[slot]->packetRx.ClearLocked();
        }
        {
            std::lock_guard<std::mutex> lk(slots_[slot]->hostRx.mutex);
            slots_[slot]->hostRx.ClearLocked();
        }
        slots_[slot]->hostRx.cv.notify_all();
        {
            std::lock_guard<std::mutex> lk(replyMutex_);
            replies_[slot].valid = false;
            replies_[slot].length = 0;
            replies_[slot].validEpoch = 0;
            replies_[slot].repliedEpoch = 0;
        }
        replyCv_.notify_all();
    }
}

void NiFiHub::Reset() noexcept {
    shutdown_.store(false, std::memory_order_release);
    lastCmdTimeMs_.store(0, std::memory_order_release);
    for (auto& s : slots_) {
        s->mpBegun.store(false, std::memory_order_relaxed);
        s->mpClientSeen.store(false, std::memory_order_relaxed);
        s->lastHostPollMs.store(0, std::memory_order_relaxed);
        s->currentCmdEpoch.store(0, std::memory_order_relaxed);
        s->emptyHostPolls.store(0, std::memory_order_relaxed);
        s->consecutiveReplyTimeouts.store(0, std::memory_order_relaxed);
        {
            std::lock_guard<std::mutex> lk(s->packetRx.mutex);
            s->packetRx.ClearLocked();
        }
        {
            std::lock_guard<std::mutex> lk(s->hostRx.mutex);
            s->hostRx.ClearLocked();
        }
        s->hostRx.cv.notify_all();
    }
    {
        std::lock_guard<std::mutex> lk(replyMutex_);
        cmdEpoch_ = 0;
        for (auto& r : replies_) {
            r.valid = false;
            r.length = 0;
            r.timestamp = 0;
            r.validEpoch = 0;
            r.repliedEpoch = 0;
        }
    }
    replyCv_.notify_all();
}

void NiFiHub::Begin(int slot) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->mpBegun.store(true, std::memory_order_release);
}

void NiFiHub::End(int slot) noexcept {
    if (slot < 0 || slot >= playerCount_) return;
    slots_[slot]->mpBegun.store(false, std::memory_order_release);
    slots_[slot]->mpClientSeen.store(false, std::memory_order_release);
    slots_[slot]->lastHostPollMs.store(0, std::memory_order_release);
    slots_[slot]->currentCmdEpoch.store(0, std::memory_order_release);
    slots_[slot]->hostRx.cv.notify_all();
    replyCv_.notify_all();
}

int NiFiHub::SendPacket(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->packetRx.Push(data, len, timestamp, 0);
    }
    return len;
}

int NiFiHub::RecvPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    return slots_[slot]->packetRx.Pop(outData, outTimestamp, nullptr);
}

int NiFiHub::SendCmd(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    std::uint64_t epoch = 0;
    {
        std::lock_guard<std::mutex> lk(replyMutex_);
        ++cmdEpoch_;
        if (cmdEpoch_ == 0) cmdEpoch_ = 1;
        epoch = cmdEpoch_;
    }
    lastCmdTimeMs_.store(NowMs(), std::memory_order_release);
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->hostRx.Push(data, len, timestamp, epoch);
    }
    return len;
}

int NiFiHub::SendReply(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp, std::uint16_t aid) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    const int idx = (aid >= 1 && aid < kMaxPlayers) ? static_cast<int>(aid) : slot;
    if (idx < 0 || idx >= kMaxPlayers) return 0;

    int ret = 0;
    {
        std::lock_guard<std::mutex> lk(replyMutex_);
        std::uint64_t epoch = slots_[slot]->currentCmdEpoch.load(std::memory_order_acquire);
        if (epoch == 0) epoch = cmdEpoch_;
        ReplySlot& r = replies_[idx];
        if (!data || len <= 0) {
            // Respuesta en blanco (Wifi.cpp cuando el cliente no era objetivo del clientmask):
            // notificar finalizacion de este epoch sin sobrescribir una respuesta real ya recibida.
            if (r.repliedEpoch != epoch || !r.valid) {
                r.repliedEpoch = epoch;
                r.timestamp = timestamp;
            }
            ret = 0;
        } else {
            const std::size_t copyLen = std::min<std::size_t>(static_cast<std::size_t>(len), kReplyStride);
            std::memcpy(r.data, data, copyLen);
            r.length = static_cast<std::uint16_t>(copyLen);
            r.timestamp = timestamp;
            r.valid = true;
            r.validEpoch = epoch;
            r.repliedEpoch = epoch;
            ret = static_cast<int>(copyLen);
        }
    }
    replyCv_.notify_all();
    return ret;
}

int NiFiHub::SendAck(int slot, const std::uint8_t* data, int len, std::uint64_t timestamp) noexcept {
    if (slot < 0 || slot >= playerCount_ || !data || len <= 0) return 0;
    if (static_cast<std::size_t>(len) > kMaxFrameBytes) return 0;
    lastCmdTimeMs_.store(NowMs(), std::memory_order_release);
    for (int dst = 0; dst < playerCount_; ++dst) {
        if (dst == slot) continue;
        if (!slots_[dst]->active.load(std::memory_order_acquire)) continue;
        slots_[dst]->hostRx.Push(data, len, timestamp, 0);
    }
    return len;
}

int NiFiHub::RecvHostPacket(int slot, std::uint8_t* outData, std::uint64_t* outTimestamp) noexcept {
    if (slot < 0 || slot >= playerCount_) return 0;
    SlotState& s = *slots_[slot];
    if (!s.active.load(std::memory_order_acquire) || shutdown_.load(std::memory_order_acquire)) {
        return -1;
    }
    const std::int64_t nowMs = NowMs();
    s.mpClientSeen.store(true, std::memory_order_release);
    s.lastHostPollMs.store(nowMs, std::memory_order_release);

    std::uint64_t cmdEpoch = 0;
    int len = s.hostRx.Pop(outData, outTimestamp, &cmdEpoch);
    if (len > 0) {
        s.emptyHostPolls.store(0, std::memory_order_relaxed);
    } else {
        const std::uint32_t empty = s.emptyHostPolls.fetch_add(1, std::memory_order_relaxed);
        const std::int64_t lastCmd = lastCmdTimeMs_.load(std::memory_order_acquire);
        const bool hostActive = (lastCmd > 0 && (nowMs - lastCmd) <= kMpActiveWindowMs);
        if (hostActive && (empty & (kClientEmptyWaitStride - 1u)) == 0u) {
            len = s.hostRx.PopWait(outData, outTimestamp, &cmdEpoch,
                                   s.active, shutdown_, kClientHostWaitUs);
            if (len > 0) {
                s.emptyHostPolls.store(0, std::memory_order_relaxed);
            }
        }
    }
    if (len > 0 && cmdEpoch != 0) {
        s.currentCmdEpoch.store(cmdEpoch, std::memory_order_release);
    }
    return len;
}

std::uint16_t NiFiHub::RecvReplies(int /*slot*/, std::uint8_t* outReplies15k,
                                   std::uint64_t /*timestamp*/, std::uint16_t aidMask) noexcept {
    if (!outReplies15k || aidMask == 0) return 0;
    const std::int64_t nowMs = NowMs();
    std::uint16_t waitMask = 0;
    bool anyLagging = false;
    for (int aid = 1; aid < playerCount_; ++aid) {
        const std::uint16_t bit = static_cast<std::uint16_t>(1u << aid);
        if (!(aidMask & bit)) continue;
        const SlotState& s = *slots_[aid];
        const std::int64_t lastPoll = s.lastHostPollMs.load(std::memory_order_acquire);
        if (s.active.load(std::memory_order_acquire) &&
            s.mpBegun.load(std::memory_order_acquire) &&
            s.mpClientSeen.load(std::memory_order_acquire) &&
            lastPoll > 0 && (nowMs - lastPoll) <= kMpReplyFreshWindowMs) {
            waitMask |= bit;
            if (s.consecutiveReplyTimeouts.load(std::memory_order_relaxed) >= 2u) {
                anyLagging = true;
            }
        }
    }

    std::uint16_t receivedMask = 0;
    std::unique_lock<std::mutex> lk(replyMutex_);
    const std::uint64_t targetEpoch = cmdEpoch_;
    auto allDone = [&]() -> bool {
        if (shutdown_.load(std::memory_order_acquire)) return true;
        for (int aid = 1; aid < playerCount_; ++aid) {
            const std::uint16_t bit = static_cast<std::uint16_t>(1u << aid);
            if (!(waitMask & bit)) continue;
            if (!slots_[aid]->active.load(std::memory_order_acquire)) continue;
            if (replies_[aid].repliedEpoch != targetEpoch) return false;
        }
        return true;
    };
    if (targetEpoch != 0 && waitMask != 0 && !allDone()) {
        const int waitMs = anyLagging ? kHostReplyBackoffMs : kHostReplyWaitMs;
        const auto deadline = SteadyClock::now() + std::chrono::milliseconds(waitMs);
        replyCv_.wait_until(lk, deadline, allDone);
    }

    for (int aid = 1; aid < playerCount_; ++aid) {
        const std::uint16_t bit = static_cast<std::uint16_t>(1u << aid);
        if (!(aidMask & bit)) continue;
        ReplySlot& r = replies_[aid];
        if (waitMask & bit) {
            if (r.repliedEpoch == targetEpoch) {
                slots_[aid]->consecutiveReplyTimeouts.store(0, std::memory_order_relaxed);
            } else {
                const std::uint32_t prev = slots_[aid]->consecutiveReplyTimeouts.load(std::memory_order_relaxed);
                if (prev < 100u) {
                    slots_[aid]->consecutiveReplyTimeouts.store(prev + 1u, std::memory_order_relaxed);
                }
            }
        }
        if (!r.valid || r.length == 0 || r.validEpoch != targetEpoch) continue;
        std::uint8_t* dst = outReplies15k + static_cast<std::size_t>(aid - 1) * kReplyStride;
        std::memcpy(dst, r.data, r.length);
        receivedMask |= bit;
        r.valid = false;
        r.length = 0;
    }
    return receivedMask;
}

} // namespace penguinds
