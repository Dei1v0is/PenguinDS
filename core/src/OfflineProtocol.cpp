// Validacion defensiva del protocolo offline. Un paquete malformado nunca debe
// provocar lecturas fuera de rango ni asignaciones desproporcionadas.
#include "penguinds/OfflineProtocol.h"

#include <algorithm>

namespace penguinds {
namespace {

template <typename T>
bool ReadFixed(const std::uint8_t* data, std::size_t len, PacketType type, T& out) noexcept
{
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return false;
    if (h.type != static_cast<std::uint8_t>(type)) return false;
    if (h.bodySize != sizeof(T) || len != sizeof(PacketHeader) + sizeof(T)) return false;
    std::memcpy(&out, data + sizeof(PacketHeader), sizeof(T));
    return true;
}

} // namespace

bool ParseHeader(const std::uint8_t* data, std::size_t len, PacketHeader& out) noexcept
{
    if (!data || len < sizeof(PacketHeader) || len > kUdpPayloadMax) return false;
    PacketHeader h{};
    std::memcpy(&h, data, sizeof(h));
    if (h.magic != kMagic) return false;
    if (h.version != kVersion) return false;
    if (h.type < kPacketTypeMin || h.type > kPacketTypeMax) return false;
    if (h.slot >= kMaxSlotsCount) return false;
    if (h.bodySize > kUdpPayloadMax - sizeof(PacketHeader)) return false;
    if (len != sizeof(PacketHeader) + static_cast<std::size_t>(h.bodySize)) return false;
    out = h;
    return true;
}

bool ValidateInputPacket(const std::uint8_t* data, std::size_t len, InputPacket& out) noexcept
{
    if (len != sizeof(InputPacket)) return false;
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return false;
    if (h.type != static_cast<std::uint8_t>(PacketType::Input)) return false;
    if (h.bodySize != sizeof(InputPacket) - sizeof(PacketHeader)) return false;
    if (h.slot == 0 || h.slot >= kMaxSlotsCount) return false;
    std::memcpy(&out, data, sizeof(InputPacket));
    for (const auto& st : out.state) {
        if (st.buttons & ~0x0FFFu) return false;
        if (st.touchY >= kProtoScreenH) return false;
        if (st.flags & ~0x03u) return false;
        if (st.pad[0] || st.pad[1] || st.pad[2]) return false;
    }
    return true;
}

bool ValidateVideoFragment(const std::uint8_t* data, std::size_t len, VideoFragment& out) noexcept
{
    if (len < 44 || len > kUdpPayloadMax) return false;
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return false;
    if (h.type != static_cast<std::uint8_t>(PacketType::VideoKeyframe) &&
        h.type != static_cast<std::uint8_t>(PacketType::VideoDelta)) {
        return false;
    }
    if (h.slot == 0 || h.slot >= kMaxSlotsCount) return false;
    const std::size_t body = len - sizeof(PacketHeader);
    if (body < 28) return false;
    if (h.bodySize != body) return false;
    std::memset(&out, 0, sizeof(out));
    std::memcpy(&out, data, len);
    if (out.fragCount == 0 || out.fragCount > kMaxFragmentCount) return false;
    if (out.fragIndex >= out.fragCount) return false;
    if (out.wireSize == 0) return false;
    if (out.wireSize > static_cast<std::size_t>(out.fragCount) * kVideoFragData) return false;
    if (out.fragCount != (out.wireSize + kVideoFragData - 1) / kVideoFragData) return false;
    if (out.codec != VideoCodec::Raw && out.codec != VideoCodec::Lz4) return false;
    if (out.frameType == VideoFrameType::Keyframe) {
        if (out.rawSize != kFrameBytes) return false;
        if (out.baseFrameId != 0) return false;
        if (h.type != static_cast<std::uint8_t>(PacketType::VideoKeyframe)) return false;
    } else if (out.frameType == VideoFrameType::Delta) {
        if (out.rawSize < sizeof(DeltaHeader) || out.rawSize > kMaxDeltaRawSize) return false;
        if (out.baseFrameId == 0 || out.baseFrameId >= out.frameId) return false;
        if (h.type != static_cast<std::uint8_t>(PacketType::VideoDelta)) return false;
    } else {
        return false;
    }
    const std::size_t fragOffset = static_cast<std::size_t>(out.fragIndex) * kVideoFragData;
    const std::size_t expectedFragBytes = std::min(kVideoFragData, out.wireSize - fragOffset);
    const std::size_t actualFragBytes = len - 44;
    if (actualFragBytes != expectedFragBytes) return false;
    if (out.reserved[0] || out.reserved[1]) return false;
    return true;
}

bool ValidateAudioPacket(const std::uint8_t* data, std::size_t len, AudioPacket& out) noexcept
{
    if (len < 16 + 14 || len > kUdpPayloadMax) return false;
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return false;
    if (h.type != static_cast<std::uint8_t>(PacketType::Audio)) return false;
    if (h.slot == 0 || h.slot >= kMaxSlotsCount) return false;
    const std::size_t body = len - sizeof(PacketHeader);
    if (h.bodySize != body) return false;
    std::memset(&out, 0, sizeof(out));
    std::memcpy(&out, data, len);
    if (out.codec == AudioCodec::PcmAdpcm) {
        if (out.channels != 2) return false;
        if (out.frames != kAudioBlockFrames) return false;
        if (out.dataSize != kAudioAdpcmBytes) return false;
        if (body != 14 + sizeof(out.data)) return false;
    } else if (out.codec == AudioCodec::ClientSpu) {
        if (out.channels != 2) return false;
        if (out.dataSize != kAudioSpuStateBytes) return false;
        if (body != 14 + kAudioSpuStateBytes) return false;
    } else {
        return false;
    }
    return true;
}

bool ValidateOfferBody(const std::uint8_t* data, std::size_t len, OfferBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::Offer, out)) return false;
    if (out.profile > kProfileMax) return false;
    if (out.keyframeMs < kKeyframeMsMin || out.keyframeMs > kKeyframeMsMax) return false;
    if ((out.freeMask & 0xFF00u) != 0 || out.freeMask == 0) return false;
    if (out.mediaPort == 0) return false;
    if ((out.flags & ~kOfferResume) != 0) return false;
    return true;
}

bool ValidateJoinReqBody(const std::uint8_t* data, std::size_t len, JoinReqBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::JoinReq, out)) return false;
    if (out.mediaPort == 0) return false;
    if (out.capabilities & ~(kCapClientSpu | kCapGles3 | kCapDirectRgb565)) return false;
    if (out.requestedSlot >= kMaxSlotsCount) return false;
    if (out.reserved != 0) return false;
    return true;
}

bool ValidateJoinAcceptBody(const std::uint8_t* data, std::size_t len, JoinAcceptBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::JoinAccept, out)) return false;
    if (out.slot == 0 || out.slot >= kMaxSlotsCount) return false;
    if (out.profile > kProfileMax) return false;
    if (out.keyframeMs < kKeyframeMsMin || out.keyframeMs > kKeyframeMsMax) return false;
    if (out.audioCodec != static_cast<std::uint8_t>(AudioCodec::PcmAdpcm) &&
        out.audioCodec != static_cast<std::uint8_t>(AudioCodec::ClientSpu)) {
        return false;
    }
    return true;
}

bool ValidateStartBody(const std::uint8_t* data, std::size_t len, StartBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::Start, out)) return false;
    if (out.readyMask == 0 || (out.readyMask & 0x01u) == 0) return false;
    if (out.reserved[0] || out.reserved[1] || out.reserved[2]) return false;
    return true;
}

bool ValidateReconnectBody(const std::uint8_t* data, std::size_t len, ReconnectBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::Reconnect, out)) return false;
    if (out.slot == 0 || out.slot >= kMaxSlotsCount) return false;
    if (out.mediaPort == 0) return false;
    return true;
}

bool ValidateReconnectOkBody(const std::uint8_t* data, std::size_t len, ReconnectOkBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::ReconnectOk, out)) return false;
    if (out.slot == 0 || out.slot >= kMaxSlotsCount) return false;
    if (out.keyframeMs < kKeyframeMsMin || out.keyframeMs > kKeyframeMsMax) return false;
    return true;
}

bool ValidateSaveBeginBody(const std::uint8_t* data, std::size_t len, SaveBeginBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::SaveBegin, out)) return false;
    if (out.rawSize > kMaxSaveBytes) return false;
    if (out.wireSize == 0 && out.rawSize != 0) return false;
    if (out.wireSize > kMaxSaveBytes + (kMaxSaveBytes / 255u) + 64u) return false;
    if (out.chunkSize != kSaveChunkBytes) return false;
    if (out.codec != static_cast<std::uint8_t>(SaveCodec::Raw) &&
        out.codec != static_cast<std::uint8_t>(SaveCodec::Lz4)) {
        return false;
    }
    if (out.codec == static_cast<std::uint8_t>(SaveCodec::Raw) && out.wireSize != out.rawSize) {
        return false;
    }
    return true;
}

bool ValidateSaveChunkBody(const std::uint8_t* data, std::size_t len, SaveChunkBody& out,
                           const SaveBeginBody* begin) noexcept
{
    PacketHeader h{};
    if (!ParseHeader(data, len, h)) return false;
    if (h.type != static_cast<std::uint8_t>(PacketType::SaveChunk)) return false;
    if (h.bodySize < 8 || h.bodySize > sizeof(SaveChunkBody)) return false;
    if (len != sizeof(PacketHeader) + h.bodySize) return false;
    std::memset(&out, 0, sizeof(out));
    std::memcpy(&out, data, len);
    if (out.dataSize == 0 || out.dataSize > kSaveChunkBytes) return false;
    if (h.bodySize != 8 + out.dataSize) return false;
    if (begin) {
        const std::uint64_t offset = static_cast<std::uint64_t>(out.index) * begin->chunkSize;
        if (offset >= begin->wireSize) return false;
        const std::uint64_t remaining = begin->wireSize - offset;
        if (out.dataSize > remaining) return false;
    }
    return true;
}

bool ValidateSaveAckBody(const std::uint8_t* data, std::size_t len, SaveAckBody& out) noexcept
{
    return ReadFixed(data, len, PacketType::SaveAck, out);
}

bool ValidateSaveEndBody(const std::uint8_t* data, std::size_t len, SaveEndBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::SaveEnd, out)) return false;
    if (out.rawSize > kMaxSaveBytes) return false;
    return true;
}

bool ValidateSaveResultBody(const std::uint8_t* data, std::size_t len, SaveResultBody& out) noexcept
{
    if (!ReadFixed(data, len, PacketType::SaveResult, out)) return false;
    return out.status <= static_cast<std::uint8_t>(SaveStatus::BadRequest);
}

} // namespace penguinds
