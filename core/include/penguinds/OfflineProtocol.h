// PenguinDS - protocolo binario del multijugador 100% offline por LAN.
// Todas las estructuras van empaquetadas (little-endian, sin relleno).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace penguinds {

#pragma pack(push, 1)

static constexpr std::uint32_t kMagic = 0x53444E50u; // bytes "PNDS" en little-endian
static constexpr std::uint8_t kVersion = 5; // v5: H.264/AAC HW + nombre y ajustes de sistema/video del cliente
static constexpr std::uint16_t kControlPort = 42420;
static constexpr std::uint16_t kMediaPort = 42421;
static constexpr std::size_t kUdpPayloadMax = 1200;
static constexpr std::size_t kMaxSlotsCount = 8;
static constexpr std::size_t kMaxPlayerNameBytes = 24;

struct PacketHeader {
    std::uint32_t magic;
    std::uint8_t version;
    std::uint8_t type; // PacketType
    std::uint8_t flags;
    std::uint8_t slot; // 0 = Host local; 1..7 = cliente
    std::uint32_t session;
    std::uint16_t seq;
    std::uint16_t bodySize;
};
static_assert(sizeof(PacketHeader) == 16, "");

enum class PacketType : std::uint8_t {
    Discover = 1,
    Offer,
    JoinReq,
    JoinAccept,
    JoinConfirm,
    Ready,
    Start,
    Input,
    Ping,
    Pong,
    KeyframeReq,
    Reconnect,
    Leave,
    RoomClose,
    VideoKeyframe,
    VideoDelta,
    Audio,
    SaveBegin,
    SaveChunk,
    SaveAck,
    SaveEnd,
    SaveResult,
    Error,
    // Respuesta al paquete Reconnect (se agrega al final para conservar los valores del spec).
    ReconnectOk,
    // Retransmision selectiva de fragmentos de video (cliente -> host).
    Nack,
    // v3: fallback de video/audio decidido en el cliente (cliente -> host).
    VideoFallback,
    AudioFallback
};

static constexpr std::uint8_t kPacketTypeMin = static_cast<std::uint8_t>(PacketType::Discover);
static constexpr std::uint8_t kPacketTypeMax = static_cast<std::uint8_t>(PacketType::AudioFallback);

struct InputState {
    std::uint16_t buttons; // 12 bits, 1 = pulsado (Emulator::Button)
    std::uint8_t touchX;   // 0..255
    std::uint8_t touchY;   // 0..191
    std::uint8_t flags;    // bit0 = touching; bit1 = lid; resto reservado
    std::uint8_t pad[3];
};
static_assert(sizeof(InputState) == 8, "");

struct InputPacket {
    PacketHeader h;
    std::uint32_t inputSeq;
    std::uint32_t ackVideo;
    std::uint16_t ackAudio;
    std::uint16_t reserved;
    InputState state[3]; // seq, seq-1, seq-2
};
static_assert(sizeof(InputPacket) == 52, "");

enum class VideoFrameType : std::uint8_t { Keyframe = 0, Delta = 1 };
enum class VideoCodec : std::uint8_t { Raw = 0, Lz4 = 1, H264 = 2 };

static constexpr std::size_t kVideoFragData = kUdpPayloadMax - 44; // 1156

struct VideoFragment {
    PacketHeader h;
    std::uint32_t frameId;
    std::uint32_t baseFrameId;
    std::uint32_t wireSize;
    std::uint32_t rawSize;
    std::uint32_t crc32c;
    std::uint16_t fragIndex;
    std::uint16_t fragCount;
    VideoFrameType frameType;
    VideoCodec codec;
    std::uint8_t reserved[2];
    std::uint8_t data[kVideoFragData];
};
static_assert(sizeof(VideoFragment) == 1200, "");

static constexpr std::size_t kTileW = 16;
static constexpr std::size_t kTileH = 8;
static constexpr std::size_t kProtoScreenW = 256;
static constexpr std::size_t kProtoScreenH = 192;
static constexpr std::size_t kTilesPerScreen = (kProtoScreenW / kTileW) * (kProtoScreenH / kTileH);
static constexpr std::size_t kTileCount = kTilesPerScreen * 2; // 768
static constexpr std::size_t kDirtyMaskBytes = kTileCount / 8; // 96
static constexpr std::size_t kFrameBytes = kProtoScreenW * kProtoScreenH * 2 * 2; // 196608
static constexpr std::size_t kScreenBytes = kProtoScreenW * kProtoScreenH * 2; // 98304
static constexpr std::size_t kTileBytes = kTileW * kTileH * 2; // 256

struct DeltaHeader {
    std::uint32_t baseFrameId;
    std::uint32_t newFrameId;
    std::uint16_t tileW;   // 16
    std::uint16_t tileH;   // 8
    std::uint16_t screenW; // 256
    std::uint16_t screenH; // 192
    std::uint8_t dirty[kDirtyMaskBytes];
};
static_assert(sizeof(DeltaHeader) == 112, "");

enum class AudioCodec : std::uint8_t { PcmAdpcm = 0, ClientSpu = 1, Aac = 2 };
static constexpr std::size_t kAudioBlockFrames = 960; // 20 ms @ 48 kHz
static constexpr std::size_t kAudioAdpcmBytes = 8 + 960; // 968
static constexpr std::uint32_t kAudioSampleRate = 48000;
// Un access unit H.264 (Annex B) debe caber en un maximo de fragmentos UDP.
static constexpr std::size_t kMaxH264AccessUnitBytes = 256u * 1024u; // 262144 < 256*1156
static constexpr std::size_t kAudioAacMaxConfigBytes = 16;

static constexpr std::size_t kAudioSpuStateBytes = 16 * 16 + 8; // 16 canales * 16B + SPUCNT/BIAS/VOL/MUTE

struct AudioPacket {
    PacketHeader h;
    std::uint32_t audioSeq;
    std::uint32_t videoFrameId;
    std::uint16_t frames;
    AudioCodec codec;
    std::uint8_t channels;
    std::uint16_t dataSize;
    std::uint8_t data[kAudioAdpcmBytes];
};
static_assert(sizeof(AudioPacket) == 998, "");

static constexpr std::uint8_t kProfileDuo = 0;
static constexpr std::uint8_t kProfileSquad = 1;
static constexpr std::uint8_t kProfileFull = 2;
static constexpr std::uint8_t kProfileMax = kProfileFull;

static constexpr std::uint16_t kCapClientSpu = 1u << 0;
static constexpr std::uint16_t kCapGles3 = 1u << 1;
static constexpr std::uint16_t kCapDirectRgb565 = 1u << 2;
static constexpr std::uint16_t kCapH264 = 1u << 3;
static constexpr std::uint16_t kCapAac = 1u << 4;

static constexpr std::uint8_t kOfferResume = 1u << 0;
static constexpr std::uint8_t kLeaveWantSave = 1u << 0;

struct OfferBody {
    std::uint64_t roomId;
    std::uint32_t session;
    std::uint32_t clientNonce;
    std::uint64_t romHash;
    std::uint16_t freeMask;
    std::uint16_t keyframeMs;
    std::uint16_t mediaPort;
    std::uint8_t profile;
    std::uint8_t flags;
    char hostName[kMaxPlayerNameBytes];
};
static_assert(sizeof(OfferBody) == 56, "");

struct JoinReqBody {
    std::uint64_t roomId;
    std::uint32_t session;
    std::uint32_t clientNonce;
    std::uint16_t mediaPort;
    std::uint16_t capabilities;
    std::uint16_t requestedSlot;
    std::uint16_t reserved;
    char playerName[kMaxPlayerNameBytes];
    // Ajustes de Sistema y Video del cliente (aplicados a su instancia invitada en el Host).
    std::uint8_t firmwareLanguage;      // 0..5
    std::uint8_t firmwareFavoriteColor; // 0..15
    std::uint8_t firmwareBirthdayMonth; // 1..12
    std::uint8_t firmwareBirthdayDay;   // 1..31
    std::uint8_t videoFlags;            // bit0=threadedRender, bit1=edgeMarking, bit2=depth16Bit
    std::uint8_t frameSkipMode;         // 0=none, 1=manual, 2=auto
    std::uint8_t maxFrameSkips;         // 0..9
    std::uint8_t pad0;
};
static_assert(sizeof(JoinReqBody) == 56, "");

struct JoinAcceptBody {
    std::uint64_t roomId;
    std::uint32_t session;
    std::uint32_t clientNonce;
    std::uint64_t resumeToken;
    std::uint16_t keyframeMs;
    std::uint16_t maxClientKbps;
    std::uint8_t slot;
    std::uint8_t profile;
    std::uint8_t audioCodec;
    std::uint8_t flags;
    char hostName[kMaxPlayerNameBytes];
};
static_assert(sizeof(JoinAcceptBody) == 56, "");

struct StartBody {
    std::uint32_t firstFrameId;
    std::uint8_t readyMask;
    std::uint8_t reserved[3];
};
static_assert(sizeof(StartBody) == 8, "");

struct ReconnectBody {
    std::uint64_t roomId;
    std::uint32_t session;
    std::uint32_t clientNonce;
    std::uint64_t resumeToken;
    std::uint32_t lastVideoFrameId;
    std::uint32_t lastAudioSeq;
    std::uint16_t slot;
    std::uint16_t mediaPort;
};
static_assert(sizeof(ReconnectBody) == 36, "");

struct ReconnectOkBody {
    std::uint64_t roomId;
    std::uint32_t session;
    std::uint64_t resumeToken;
    std::uint32_t currentFrameId;
    std::uint32_t nextAudioSeq;
    std::uint16_t slot;
    std::uint16_t keyframeMs;
};
static_assert(sizeof(ReconnectOkBody) == 32, "");

struct NackBody {
    std::uint32_t frameId;     // frame de video con fragmentos pendientes
    std::uint16_t fragCount;   // fragCount de ese frame (para validar)
    std::uint16_t reserved;
    std::uint64_t missing[4];  // bit i = fragmento i pendiente (hasta 256 fragmentos)
};
static_assert(sizeof(NackBody) == 40, "");

static constexpr std::size_t kSaveChunkBytes = 1024;
static constexpr std::size_t kSaveWindow = 16;
static constexpr std::uint32_t kMaxSaveBytes = 16u * 1024u * 1024u;

enum class SaveCodec : std::uint8_t { Raw = 0, Lz4 = 1 };
enum class SaveStatus : std::uint8_t { Ok = 0, CrcError = 1, IoError = 2, BadRequest = 3 };

struct SaveBeginBody {
    std::uint32_t saveId;
    std::uint32_t rawSize;
    std::uint32_t wireSize;
    std::uint32_t crc32c;
    std::uint16_t chunkSize;
    std::uint8_t codec;
    std::uint8_t flags;
};
static_assert(sizeof(SaveBeginBody) == 20, "");

struct SaveChunkBody {
    std::uint32_t saveId;
    std::uint16_t index;
    std::uint16_t dataSize;
    std::uint8_t data[kSaveChunkBytes];
};
static_assert(sizeof(SaveChunkBody) == 1032, "");

struct SaveAckBody {
    std::uint32_t saveId;
    std::uint16_t nextExpected;
    std::uint16_t reserved;
    std::uint32_t sack;
};
static_assert(sizeof(SaveAckBody) == 12, "");

struct SaveEndBody {
    std::uint32_t saveId;
    std::uint32_t rawSize;
    std::uint32_t crc32c;
};
static_assert(sizeof(SaveEndBody) == 12, "");

struct SaveResultBody {
    std::uint32_t saveId;
    std::uint8_t status;
    std::uint8_t reserved[3];
};
static_assert(sizeof(SaveResultBody) == 8, "");

// Cuerpos pequenos para control (Discover, ping, keyframe request, leave, error).
struct DiscoverBody {
    std::uint32_t clientNonce;
    std::uint64_t roomId;     // 0 = busqueda normal; !=0 = intento de reanudacion
    std::uint64_t resumeToken;
    std::uint16_t controlPort;
    std::uint16_t version;
};
static_assert(sizeof(DiscoverBody) == 24, "");

struct PingBody {
    std::uint32_t nonce;
    std::uint64_t sentNs;
};
static_assert(sizeof(PingBody) == 12, "");

struct KeyframeReqBody {
    std::uint32_t lastGoodFrameId;
};
static_assert(sizeof(KeyframeReqBody) == 4, "");

struct LeaveBody {
    std::uint8_t flags;
    std::uint8_t reserved[3];
};
static_assert(sizeof(LeaveBody) == 4, "");

struct ErrorBody {
    std::uint16_t code;
    std::uint16_t reserved;
    char message[28];
};
static_assert(sizeof(ErrorBody) == 32, "");

struct FallbackBody {
    std::uint32_t lastId; // video: ultimo frameId bueno; audio: ultimo audioSeq
    std::uint8_t reason;  // motivo reportado en diagnostico
    std::uint8_t reserved[3];
};
static_assert(sizeof(FallbackBody) == 8, "");

#pragma pack(pop)

// Limites de validacion (compartidos por host, cliente y pruebas).
static constexpr std::size_t kMaxFragmentCount = 256;
static constexpr std::size_t kMaxDeltaRawSize = sizeof(DeltaHeader) + kFrameBytes;
static constexpr std::size_t kKeyframeMsMin = 1000;
static constexpr std::size_t kKeyframeMsMax = 2000;

// Validacion defensiva de todos los paquetes. Las funciones nunca leen fuera de [data, data+len).
bool ParseHeader(const std::uint8_t* data, std::size_t len, PacketHeader& out) noexcept;

bool ValidateInputPacket(const std::uint8_t* data, std::size_t len, InputPacket& out) noexcept;
bool ValidateVideoFragment(const std::uint8_t* data, std::size_t len, VideoFragment& out) noexcept;
bool ValidateAudioPacket(const std::uint8_t* data, std::size_t len, AudioPacket& out) noexcept;
bool ValidateOfferBody(const std::uint8_t* data, std::size_t len, OfferBody& out) noexcept;
bool ValidateJoinReqBody(const std::uint8_t* data, std::size_t len, JoinReqBody& out) noexcept;
bool ValidateJoinAcceptBody(const std::uint8_t* data, std::size_t len, JoinAcceptBody& out) noexcept;
bool ValidateStartBody(const std::uint8_t* data, std::size_t len, StartBody& out) noexcept;
bool ValidateReconnectBody(const std::uint8_t* data, std::size_t len, ReconnectBody& out) noexcept;
bool ValidateReconnectOkBody(const std::uint8_t* data, std::size_t len, ReconnectOkBody& out) noexcept;
bool ValidateSaveBeginBody(const std::uint8_t* data, std::size_t len, SaveBeginBody& out) noexcept;
bool ValidateSaveChunkBody(const std::uint8_t* data, std::size_t len, SaveChunkBody& out,
                           const SaveBeginBody* begin = nullptr) noexcept;
bool ValidateSaveAckBody(const std::uint8_t* data, std::size_t len, SaveAckBody& out) noexcept;
bool ValidateSaveEndBody(const std::uint8_t* data, std::size_t len, SaveEndBody& out) noexcept;
bool ValidateSaveResultBody(const std::uint8_t* data, std::size_t len, SaveResultBody& out) noexcept;
bool ValidateNackBody(const std::uint8_t* data, std::size_t len, NackBody& out) noexcept;
bool ValidateFallbackBody(const std::uint8_t* data, std::size_t len, FallbackBody& out) noexcept;

// Helpers de construccion de cabeceras.
inline PacketHeader MakeHeader(PacketType type, std::uint8_t slot, std::uint32_t session,
                               std::uint16_t seq, std::size_t bodySize) noexcept
{
    PacketHeader h{};
    h.magic = kMagic;
    h.version = kVersion;
    h.type = static_cast<std::uint8_t>(type);
    h.slot = slot;
    h.session = session;
    h.seq = seq;
    h.bodySize = static_cast<std::uint16_t>(bodySize);
    return h;
}

} // namespace penguinds
