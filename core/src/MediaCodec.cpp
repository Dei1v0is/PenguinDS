#include "penguinds/MediaCodec.h"

#include <algorithm>
#include <cstring>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace penguinds {
namespace {

std::uint32_t MakeCrc32cTableEntry(std::uint32_t n) noexcept
{
    std::uint32_t c = n;
    for (int k = 0; k < 8; ++k) {
        c = (c & 1u) ? (0x82F63B78u ^ (c >> 1)) : (c >> 1);
    }
    return c;
}

const std::array<std::array<std::uint32_t, 256>, 4>& Crc32cTables() noexcept
{
    static const std::array<std::array<std::uint32_t, 256>, 4> tables = [] {
        std::array<std::array<std::uint32_t, 256>, 4> t{};
        for (std::uint32_t i = 0; i < 256; ++i) t[0][i] = MakeCrc32cTableEntry(i);
        for (std::uint32_t k = 1; k < 4; ++k) {
            for (std::uint32_t i = 0; i < 256; ++i) {
                const std::uint32_t prev = t[k - 1][i];
                t[k][i] = (prev >> 8) ^ t[0][prev & 0xFFu];
            }
        }
        return t;
    }();
    return tables;
}

inline std::uint16_t Read16(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

inline std::uint32_t Read32(const std::uint8_t* p) noexcept
{
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline void Write16(std::uint8_t* p, std::uint16_t v) noexcept
{
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

inline std::uint32_t Hash4(const std::uint8_t* p) noexcept
{
    std::uint32_t v = Read32(p);
    return (v * 2654435761u) >> 20; // tabla de 4096 entradas
}

constexpr int kAdpcmIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

constexpr int kAdpcmStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31,
    34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143,
    157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
    598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707,
    1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
    13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

inline std::int16_t ClampI16(int v) noexcept
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return static_cast<std::int16_t>(v);
}

inline void PackSpanBgraToRgb565(const std::uint32_t* src, std::uint16_t* dst, std::size_t count) noexcept
{
    std::size_t i = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    for (; i + 8 <= count; i += 8) {
        const uint8x8x4_t p = vld4_u8(reinterpret_cast<const std::uint8_t*>(src + i));
        const uint16x8_t r = vshll_n_u8(p.val[2], 8);
        const uint16x8_t g = vshll_n_u8(p.val[1], 8);
        const uint16x8_t b = vshll_n_u8(p.val[0], 8);
        uint16x8_t out = vsriq_n_u16(r, g, 5);
        out = vsriq_n_u16(out, b, 11);
        vst1q_u16(dst + i, out);
    }
#endif
    for (; i < count; ++i) {
        dst[i] = PackBgraToRgb565(src[i]);
    }
}

bool DecodeRawPayload(VideoFrameType type, const std::uint8_t* wire, std::size_t wireSize,
                      VideoCodec codec, std::uint32_t rawSize, std::uint32_t expectedCrc,
                      std::vector<std::uint8_t>& rawOut)
{
    if (rawSize == 0) return false;
    if (codec == VideoCodec::H264) {
        // H.264 Annex B: wire == raw y CRC32C sobre el access unit completo.
        if (wireSize != rawSize || rawSize > kMaxH264AccessUnitBytes) return false;
        if (Crc32c(wire, wireSize) != expectedCrc) return false;
        rawOut.assign(wire, wire + wireSize);
        return true;
    }
    const std::size_t maxRaw = (type == VideoFrameType::Keyframe) ? kFrameBytes : kMaxDeltaRawSize;
    if (rawSize > maxRaw) return false;
    // Verificar CRC32C ANTES de descomprimir para descartar paquetes danados sin trabajo extra.
    if (Crc32c(wire, wireSize) != expectedCrc) return false;

    if (codec == VideoCodec::Raw) {
        if (wireSize != rawSize) return false;
        rawOut.assign(wire, wire + wireSize);
    } else if (codec == VideoCodec::Lz4) {
        rawOut.resize(rawSize);
        const int got = Lz4Decompress(wire, rawOut.data(), static_cast<int>(wireSize),
                                      static_cast<int>(rawSize));
        if (got < 0 || static_cast<std::uint32_t>(got) != rawSize) return false;
    } else {
        return false;
    }
    return true;
}

} // namespace

std::uint32_t Crc32c(const void* data, std::size_t len, std::uint32_t seed) noexcept
{
    const auto* p = static_cast<const std::uint8_t*>(data);
    std::uint32_t crc = ~seed;
    const auto& t = Crc32cTables();
    // Slicing-by-4: 4x menos iteraciones que la tabla byte-a-byte, portable en ARM32/ARM64.
    while (len >= 4) {
        std::uint32_t w = 0;
        std::memcpy(&w, p, 4);
        crc ^= w;
        crc = t[3][crc & 0xFFu] ^
              t[2][(crc >> 8) & 0xFFu] ^
              t[1][(crc >> 16) & 0xFFu] ^
              t[0][(crc >> 24) & 0xFFu];
        p += 4;
        len -= 4;
    }
    while (len > 0) {
        crc = t[0][(crc ^ *p++) & 0xFFu] ^ (crc >> 8);
        --len;
    }
    return ~crc;
}

std::size_t Lz4CompressBound(std::size_t size) noexcept
{
    return size + size / 255 + 16;
}

int Lz4Compress(const std::uint8_t* src, std::uint8_t* dst, int srcSize, int dstCapacity,
                Lz4HashTable* reusableTable) noexcept
{
    if (!src || !dst || srcSize < 0 || dstCapacity < 0) return -1;
    if (srcSize == 0) return 0;
    const std::size_t bound = Lz4CompressBound(static_cast<std::size_t>(srcSize));
    if (static_cast<std::size_t>(dstCapacity) < bound) return -1;

    const auto* base = src;
    const auto* ip = src;
    const auto* anchor = src;
    const auto* iend = src + srcSize;
    auto* op = dst;
    auto* oend = dst + dstCapacity;

    thread_local Lz4HashTable tlsTable;
    Lz4HashTable& tableObj = reusableTable ? *reusableTable : tlsTable;
    tableObj.entries.fill(-1);
    auto& table = tableObj.entries;

    auto writeLength = [&](std::size_t length) -> bool {
        while (length >= 255) {
            if (op >= oend) return false;
            *op++ = 255;
            length -= 255;
        }
        if (op >= oend) return false;
        *op++ = static_cast<std::uint8_t>(length);
        return true;
    };

    auto emitSequence = [&](const std::uint8_t* matchStart, const std::uint8_t* ref,
                            std::size_t matchLength) -> bool {
        const std::size_t literalLength = static_cast<std::size_t>(matchStart - anchor);
        const std::size_t matchCode = matchLength - 4;
        if (op >= oend) return false;
        auto* tokenPos = op++;
        const std::uint8_t litNibble = static_cast<std::uint8_t>(std::min<std::size_t>(literalLength, 15));
        const std::uint8_t matchNibble = static_cast<std::uint8_t>(std::min<std::size_t>(matchCode, 15));
        if (literalLength >= 15) {
            if (!writeLength(literalLength - 15)) return false;
        }
        if (static_cast<std::size_t>(oend - op) < literalLength + 2) return false;
        if (literalLength) std::memcpy(op, anchor, literalLength);
        op += literalLength;
        const std::ptrdiff_t offset = matchStart - ref;
        if (offset <= 0 || offset > 65535) return false;
        Write16(op, static_cast<std::uint16_t>(offset));
        op += 2;
        if (matchCode >= 15) {
            if (!writeLength(matchCode - 15)) return false;
        }
        *tokenPos = static_cast<std::uint8_t>((litNibble << 4) | matchNibble);
        return true;
    };

    if (srcSize >= 13) {
        const std::uint8_t* mflimit = iend - 12;
        const std::uint8_t* matchlimit = iend - 5;
        ip++;
        while (ip < mflimit) {
            const std::uint32_t h = Hash4(ip);
            const std::int32_t refOffset = table[h];
            table[h] = static_cast<std::int32_t>(ip - base);
            if (refOffset >= 0) {
                const std::uint8_t* ref = base + refOffset;
                if (ref < ip && (ip - ref) <= 65535 && Read32(ref) == Read32(ip)) {
                    while (ip > anchor && ref > base && ip[-1] == ref[-1]) {
                        --ip;
                        --ref;
                    }
                    const std::uint8_t* matchStart = ip;
                    const std::uint8_t* refStart = ref;
                    ip += 4;
                    ref += 4;
                    while (ip < matchlimit && *ip == *ref) {
                        ++ip;
                        ++ref;
                    }
                    const std::size_t matchLength = static_cast<std::size_t>(ip - matchStart);
                    if (!emitSequence(matchStart, refStart, matchLength)) return -1;
                    anchor = ip;
                    if (ip < mflimit) {
                        const std::uint32_t h2 = Hash4(ip - 2);
                        table[h2] = static_cast<std::int32_t>((ip - 2) - base);
                    }
                    continue;
                }
            }
            ++ip;
        }
    }

    const std::size_t lastLiterals = static_cast<std::size_t>(iend - anchor);
    if (op >= oend) return -1;
    auto* tokenPos = op++;
    const std::uint8_t litNibble = static_cast<std::uint8_t>(std::min<std::size_t>(lastLiterals, 15));
    if (lastLiterals >= 15) {
        if (!writeLength(lastLiterals - 15)) return -1;
    }
    if (static_cast<std::size_t>(oend - op) < lastLiterals) return -1;
    if (lastLiterals) std::memcpy(op, anchor, lastLiterals);
    op += lastLiterals;
    *tokenPos = static_cast<std::uint8_t>(litNibble << 4);
    return static_cast<int>(op - dst);
}

int Lz4Decompress(const std::uint8_t* src, std::uint8_t* dst, int srcSize, int dstCapacity) noexcept
{
    if (!src || !dst || srcSize < 0 || dstCapacity < 0) return -1;
    const auto* ip = src;
    const auto* iend = src + srcSize;
    auto* op = dst;
    auto* oend = dst + dstCapacity;

    while (ip < iend) {
        const std::uint8_t token = *ip++;
        std::size_t literalLength = token >> 4;
        if (literalLength == 15) {
            std::uint8_t b = 0;
            do {
                if (ip >= iend) return -1;
                b = *ip++;
                literalLength += b;
                if (literalLength > static_cast<std::size_t>(dstCapacity)) return -1;
            } while (b == 255);
        }
        if (static_cast<std::size_t>(iend - ip) < literalLength) return -1;
        if (static_cast<std::size_t>(oend - op) < literalLength) return -1;
        if (literalLength) std::memcpy(op, ip, literalLength);
        ip += literalLength;
        op += literalLength;

        if (ip >= iend) break;
        if (static_cast<std::size_t>(iend - ip) < 2) return -1;
        const std::size_t offset = Read16(ip);
        ip += 2;
        if (offset == 0 || offset > static_cast<std::size_t>(op - dst)) return -1;

        std::size_t matchLength = token & 0x0Fu;
        if (matchLength == 15) {
            std::uint8_t b = 0;
            do {
                if (ip >= iend) return -1;
                b = *ip++;
                matchLength += b;
                if (matchLength > static_cast<std::size_t>(dstCapacity)) return -1;
            } while (b == 255);
        }
        matchLength += 4;
        if (matchLength > static_cast<std::size_t>(oend - op)) return -1;
        for (std::size_t i = 0; i < matchLength; ++i) {
            op[i] = op[i - offset];
        }
        op += matchLength;
    }
    return static_cast<int>(op - dst);
}

void AdpcmEncodeBlock(const std::int16_t* interleavedStereo, std::uint32_t frames,
                      std::uint8_t out[kAudioAdpcmBytes],
                      AdpcmEncoderState* state) noexcept
{
    std::memset(out, 0, kAudioAdpcmBytes);
    const std::uint32_t n = std::min<std::uint32_t>(frames, kAudioBlockFrames);
    for (int ch = 0; ch < 2; ++ch) {
        std::uint8_t* hdr = out + ch * 484;
        std::uint8_t* nib = hdr + 4;
        int predictor = interleavedStereo ? interleavedStereo[ch] : 0;
        int stepIndex = state ? std::clamp(state->stepIndex[ch], 0, 88) : 0;
        if (!state && interleavedStereo && n > 1) {
            int maxDiff = 0;
            const std::uint32_t probe = std::min<std::uint32_t>(n, 16);
            for (std::uint32_t i = 1; i < probe; ++i) {
                int d = static_cast<int>(interleavedStereo[i * 2 + ch]) -
                        static_cast<int>(interleavedStereo[(i - 1) * 2 + ch]);
                if (d < 0) d = -d;
                if (d > maxDiff) maxDiff = d;
            }
            while (stepIndex < 88 && kAdpcmStepTable[stepIndex] < maxDiff) ++stepIndex;
        }
        Write16(hdr, static_cast<std::uint16_t>(static_cast<std::int16_t>(predictor)));
        hdr[2] = static_cast<std::uint8_t>(stepIndex);
        hdr[3] = 0;
        for (std::uint32_t i = 0; i < kAudioBlockFrames; ++i) {
            int code = 0;
            if (i < n && interleavedStereo) {
                const int sample = interleavedStereo[i * 2 + ch];
                int diff = sample - predictor;
                const bool sign = diff < 0;
                if (sign) diff = -diff;
                const int step = kAdpcmStepTable[stepIndex];
                int vpdiff = step >> 3;
                if (diff >= step) { code |= 4; diff -= step; vpdiff += step; }
                if (diff >= (step >> 1)) { code |= 2; diff -= step >> 1; vpdiff += step >> 1; }
                if (diff >= (step >> 2)) { code |= 1; vpdiff += step >> 2; }
                if (sign) {
                    code |= 8;
                    predictor -= vpdiff;
                } else {
                    predictor += vpdiff;
                }
                predictor = ClampI16(predictor);
                stepIndex += kAdpcmIndexTable[code];
                stepIndex = std::clamp(stepIndex, 0, 88);
            }
            const std::uint8_t nibble = static_cast<std::uint8_t>(code & 0x0F);
            if ((i & 1u) == 0) {
                nib[i >> 1] = static_cast<std::uint8_t>(nib[i >> 1] | nibble);
            } else {
                nib[i >> 1] = static_cast<std::uint8_t>(nib[i >> 1] | (nibble << 4));
            }
        }
        if (state) state->stepIndex[ch] = stepIndex;
    }
}

void AdpcmDecodeBlock(const std::uint8_t in[kAudioAdpcmBytes], std::uint32_t frames,
                      std::int16_t* interleavedStereo) noexcept
{
    const std::uint32_t n = std::min<std::uint32_t>(frames, kAudioBlockFrames);
    if (!interleavedStereo) return;
    for (int ch = 0; ch < 2; ++ch) {
        const std::uint8_t* hdr = in + ch * 484;
        const std::uint8_t* nib = hdr + 4;
        int predictor = static_cast<std::int16_t>(Read16(hdr));
        int stepIndex = std::clamp<int>(hdr[2], 0, 88);
        for (std::uint32_t i = 0; i < kAudioBlockFrames; ++i) {
            if (i < n) {
                const std::uint8_t byte = nib[i >> 1];
                const int code = (i & 1u) ? (byte >> 4) : (byte & 0x0F);
                const int step = kAdpcmStepTable[stepIndex];
                int vpdiff = step >> 3;
                if (code & 4) vpdiff += step;
                if (code & 2) vpdiff += step >> 1;
                if (code & 1) vpdiff += step >> 2;
                predictor += (code & 8) ? -vpdiff : vpdiff;
                predictor = ClampI16(predictor);
                stepIndex += kAdpcmIndexTable[code];
                stepIndex = std::clamp(stepIndex, 0, 88);
                interleavedStereo[i * 2 + ch] = static_cast<std::int16_t>(predictor);
            }
        }
    }
}

bool BuildKeyframePayload(const std::uint8_t* frame565, std::vector<std::uint8_t>& rawOut)
{
    if (!frame565) return false;
    if (rawOut.capacity() < kFrameBytes) rawOut.reserve(kMaxDeltaRawSize);
    rawOut.resize(kFrameBytes);
    std::memcpy(rawOut.data(), frame565, kFrameBytes);
    return true;
}

bool BuildDeltaPayload(const std::uint8_t* base565, const std::uint8_t* current565,
                       std::uint32_t baseFrameId, std::uint32_t newFrameId,
                       std::vector<std::uint8_t>& rawOut,
                       std::uint32_t* outDirtyTiles)
{
    if (!base565 || !current565 || baseFrameId == 0 || newFrameId <= baseFrameId) return false;

    if (rawOut.capacity() < kMaxDeltaRawSize) {
        rawOut.reserve(kMaxDeltaRawSize);
    }
    rawOut.resize(kMaxDeltaRawSize);

    DeltaHeader hdr{};
    hdr.baseFrameId = baseFrameId;
    hdr.newFrameId = newFrameId;
    hdr.tileW = static_cast<std::uint16_t>(kTileW);
    hdr.tileH = static_cast<std::uint16_t>(kTileH);
    hdr.screenW = static_cast<std::uint16_t>(kProtoScreenW);
    hdr.screenH = static_cast<std::uint16_t>(kProtoScreenH);

    std::uint8_t* writePtr = rawOut.data() + sizeof(DeltaHeader);
    std::uint32_t dirtyTiles = 0;

    for (std::size_t t = 0; t < kTileCount; ++t) {
        const std::size_t screen = t / kTilesPerScreen;
        const std::size_t local = t % kTilesPerScreen;
        const std::size_t ty = local / (kProtoScreenW / kTileW);
        const std::size_t tx = local % (kProtoScreenW / kTileW);
        const std::size_t baseOff = screen * kScreenBytes +
                                    (ty * kTileH) * kProtoScreenW * 2 + tx * kTileW * 2;
        bool changed = false;
        for (std::size_t row = 0; row < kTileH; ++row) {
            const std::size_t rowOff = baseOff + row * kProtoScreenW * 2;
            if (std::memcmp(base565 + rowOff, current565 + rowOff, kTileW * 2) != 0) {
                changed = true;
                break;
            }
        }
        if (changed) {
            hdr.dirty[t >> 3] = static_cast<std::uint8_t>(hdr.dirty[t >> 3] | (1u << (t & 7u)));
            for (std::size_t row = 0; row < kTileH; ++row) {
                const std::size_t rowOff = baseOff + row * kProtoScreenW * 2;
                std::memcpy(writePtr + row * kTileW * 2, current565 + rowOff, kTileW * 2);
            }
            writePtr += kTileBytes;
            ++dirtyTiles;
        }
    }

    if (outDirtyTiles) *outDirtyTiles = dirtyTiles;
    if (dirtyTiles == 0) {
        rawOut.clear();
        return false;
    }
    const std::size_t totalSize = sizeof(DeltaHeader) + static_cast<std::size_t>(dirtyTiles) * kTileBytes;
    std::memcpy(rawOut.data(), &hdr, sizeof(hdr));
    rawOut.resize(totalSize);
    return true;
}

void CompressMediaPayload(const std::uint8_t* raw, std::size_t rawSize,
                          std::vector<std::uint8_t>& wireOut, VideoCodec& codecOut,
                          std::uint32_t& crcOut, Lz4HashTable* hashTable)
{
    if (!raw || rawSize == 0) {
        wireOut.clear();
        codecOut = VideoCodec::Raw;
        crcOut = 0;
        return;
    }
    const std::size_t bound = Lz4CompressBound(rawSize);
    if (wireOut.capacity() < bound) wireOut.reserve(Lz4CompressBound(kMaxDeltaRawSize));
    wireOut.resize(bound);
    const int compressed = Lz4Compress(raw, wireOut.data(), static_cast<int>(rawSize),
                                       static_cast<int>(bound), hashTable);
    if (compressed > 0 && static_cast<std::size_t>(compressed) < rawSize) {
        wireOut.resize(static_cast<std::size_t>(compressed));
        codecOut = VideoCodec::Lz4;
    } else {
        wireOut.resize(rawSize);
        std::memcpy(wireOut.data(), raw, rawSize);
        codecOut = VideoCodec::Raw;
    }
    crcOut = Crc32c(wireOut.data(), wireOut.size());
}

// Ventana de retransmision: un delta incompleto se conserva 16 frames (~266 ms a 60 fps) y un
// keyframe incompleto 16 frames (proteccion ya existente), para recibir sus fragmentos repetidos.
constexpr std::uint32_t kRepairWindow = 16;

VideoReassembler::VideoReassembler()
{
    for (auto& slot : slots_) {
        slot.wire.reserve(kMaxH264AccessUnitBytes);
    }
    decodeScratch_.reserve(kMaxH264AccessUnitBytes);
}

void VideoReassembler::Reset() noexcept
{
    for (auto& slot : slots_) slot.ClearKeepCapacity();
    lastCompletedFrameId_ = 0;
    maxActiveFrameId_ = 0;
}

bool VideoReassembler::OnFragment(const VideoFragment& frag, ReassembledVideo& out)
{
    if (frag.fragCount == 0 || frag.fragCount > kMaxFragmentCount) return false;
    if (frag.fragIndex >= frag.fragCount || frag.wireSize == 0) return false;
    if (frag.fragCount != (frag.wireSize + kVideoFragData - 1) / kVideoFragData) return false;
    if (frag.frameId == 0 || frag.frameId <= lastCompletedFrameId_) return false;
    if (frag.wireSize > (frag.codec == VideoCodec::H264 ? kMaxH264AccessUnitBytes : kMaxDeltaRawSize)) {
        return false;
    }

    if (frag.frameId > maxActiveFrameId_) {
        for (auto& slot : slots_) {
            if (!slot.active || slot.frameId == frag.frameId) continue;
            // No descartar un Keyframe en curso por la llegada de un Delta posterior;
            // tampoco descartar un Keyframe mas reciente por paquetes viejos.
            if (slot.frameType == VideoFrameType::Keyframe &&
                frag.frameType == VideoFrameType::Delta &&
                frag.frameId - slot.frameId < 16) {
                continue;
            }
            if (frag.frameId - slot.frameId >= kRepairWindow) {
                slot.ClearKeepCapacity();
            }
        }
        maxActiveFrameId_ = frag.frameId;
    } else if (frag.frameId < maxActiveFrameId_) {
        bool hasSlot = false;
        for (const auto& slot : slots_) {
            if (slot.active && slot.frameId == frag.frameId) hasSlot = true;
        }
        if (!hasSlot && frag.frameType != VideoFrameType::Keyframe) return false;
        if (!hasSlot && maxActiveFrameId_ - frag.frameId >= 16) return false;
    }

    Slot* slot = nullptr;
    for (auto& s : slots_) {
        if (s.active && s.frameId == frag.frameId) {
            slot = &s;
            break;
        }
    }
    if (!slot) {
        for (auto& s : slots_) {
            if (!s.active) {
                slot = &s;
                break;
            }
        }
    }
    if (!slot) {
        // Evitar sobrescribir un Keyframe activo si existe un slot de Delta descartable.
        slot = &slots_[0];
        for (auto& s : slots_) {
            if (slot->frameType == VideoFrameType::Keyframe &&
                s.frameType == VideoFrameType::Delta) {
                slot = &s;
            } else if (slot->frameType == s.frameType && s.frameId < slot->frameId) {
                slot = &s;
            }
        }
        slot->ClearKeepCapacity();
    }

    if (!slot->active) {
        if (frag.wireSize > static_cast<std::size_t>(frag.fragCount) * kVideoFragData) return false;
        const bool h264 = frag.codec == VideoCodec::H264;
        if (frag.frameType == VideoFrameType::Keyframe) {
            if (h264) {
                if (frag.rawSize != frag.wireSize || frag.baseFrameId != 0 ||
                    frag.rawSize > kMaxH264AccessUnitBytes) return false;
            } else if (frag.rawSize != kFrameBytes || frag.baseFrameId != 0) {
                return false;
            }
        } else if (frag.frameType == VideoFrameType::Delta) {
            if (h264) {
                if (frag.rawSize != frag.wireSize || frag.rawSize > kMaxH264AccessUnitBytes) return false;
                if (frag.baseFrameId == 0 || frag.baseFrameId >= frag.frameId) return false;
            } else {
                if (frag.rawSize < sizeof(DeltaHeader) || frag.rawSize > kMaxDeltaRawSize) return false;
                if (frag.baseFrameId == 0 || frag.baseFrameId >= frag.frameId) return false;
            }
        } else {
            return false;
        }
        slot->active = true;
        slot->frameId = frag.frameId;
        slot->baseFrameId = frag.baseFrameId;
        slot->frameType = frag.frameType;
        slot->codec = frag.codec;
        slot->wireSize = frag.wireSize;
        slot->rawSize = frag.rawSize;
        slot->crc32c = frag.crc32c;
        slot->fragCount = frag.fragCount;
        slot->receivedBits.fill(0);
        slot->receivedCount = 0;
        if (slot->wire.capacity() < frag.wireSize) slot->wire.reserve(kMaxH264AccessUnitBytes);
        slot->wire.resize(frag.wireSize);
    } else {
        if (slot->baseFrameId != frag.baseFrameId ||
            slot->frameType != frag.frameType ||
            slot->codec != frag.codec ||
            slot->wireSize != frag.wireSize ||
            slot->rawSize != frag.rawSize ||
            slot->crc32c != frag.crc32c ||
            slot->fragCount != frag.fragCount) {
            return false;
        }
    }

    const std::size_t bitWord = frag.fragIndex / 64;
    const std::uint64_t bitMask = 1ull << (frag.fragIndex % 64);
    if (slot->receivedBits[bitWord] & bitMask) {
        return false; // duplicado
    }
    const std::size_t offset = static_cast<std::size_t>(frag.fragIndex) * kVideoFragData;
    const std::size_t count = std::min(kVideoFragData, static_cast<std::size_t>(frag.wireSize) - offset);
    std::memcpy(slot->wire.data() + offset, frag.data, count);
    slot->receivedBits[bitWord] |= bitMask;
    ++slot->receivedCount;
    if (slot->receivedCount != slot->fragCount) return false;
    if (slot->wire.size() != slot->wireSize) return false;

    if (!DecodeRawPayload(slot->frameType, slot->wire.data(), slot->wireSize, slot->codec,
                          slot->rawSize, slot->crc32c, decodeScratch_)) {
        slot->ClearKeepCapacity();
        return false;
    }
    out.frameId = slot->frameId;
    out.baseFrameId = slot->baseFrameId;
    out.frameType = slot->frameType;
    out.codec = slot->codec;
    out.crc32c = slot->crc32c;
    out.rawPayload.swap(decodeScratch_);
    if (slot->frameType == VideoFrameType::Keyframe || slot->baseFrameId == lastCompletedFrameId_) {
        lastCompletedFrameId_ = slot->frameId;
    }
    slot->ClearKeepCapacity();
    return true;
}

std::size_t VideoReassembler::CollectIncomplete(IncompleteVideo* out, std::size_t maxOut) const noexcept
{
    if (!out) return 0;
    std::size_t n = 0;
    for (const auto& s : slots_) {
        if (n >= maxOut) break;
        if (!s.active || s.fragCount == 0 || s.receivedCount >= s.fragCount) continue;
        IncompleteVideo& v = out[n++];
        v.frameId = s.frameId;
        v.fragCount = s.fragCount;
        for (std::size_t w = 0; w < 4; ++w) {
            const std::size_t start = w * 64;
            std::uint64_t miss = 0;
            if (start < s.fragCount) {
                const std::size_t valid = s.fragCount - start;
                const std::uint64_t mask = valid >= 64 ? ~0ull : ((1ull << valid) - 1ull);
                miss = (~s.receivedBits[w]) & mask;
            }
            v.missing[w] = miss;
        }
    }
    return n;
}

bool ApplyReassembledVideo(const ReassembledVideo& frame, std::uint8_t* currentFrame565,
                           std::uint32_t& currentFrameId, bool& needsKeyframe) noexcept
{
    if (!currentFrame565) return false;
    if (frame.codec == VideoCodec::H264) return false; // ruta H.264: decoder hardware aparte
    if (frame.frameType == VideoFrameType::Keyframe) {
        if (frame.rawPayload.size() != kFrameBytes) return false;
        std::memcpy(currentFrame565, frame.rawPayload.data(), kFrameBytes);
        currentFrameId = frame.frameId;
        needsKeyframe = false;
        return true;
    }
    if (frame.frameType != VideoFrameType::Delta) return false;
    if (currentFrameId == 0 || currentFrameId != frame.baseFrameId) {
        needsKeyframe = true;
        return false;
    }
    if (frame.frameId <= currentFrameId) return false;
    if (frame.rawPayload.size() < sizeof(DeltaHeader)) return false;

    DeltaHeader hdr{};
    std::memcpy(&hdr, frame.rawPayload.data(), sizeof(hdr));
    if (hdr.tileW != kTileW || hdr.tileH != kTileH ||
        hdr.screenW != kProtoScreenW || hdr.screenH != kProtoScreenH) {
        return false;
    }
    if (hdr.newFrameId != frame.frameId || hdr.baseFrameId != currentFrameId) {
        needsKeyframe = true;
        return false;
    }
    std::size_t dirtyCount = 0;
    for (std::size_t t = 0; t < kTileCount; ++t) {
        if (hdr.dirty[t >> 3] & (1u << (t & 7u))) ++dirtyCount;
    }
    if (frame.rawPayload.size() != sizeof(DeltaHeader) + dirtyCount * kTileBytes) {
        return false;
    }
    const std::uint8_t* tileData = frame.rawPayload.data() + sizeof(DeltaHeader);
    for (std::size_t t = 0; t < kTileCount; ++t) {
        if (!(hdr.dirty[t >> 3] & (1u << (t & 7u)))) continue;
        const std::size_t screen = t / kTilesPerScreen;
        const std::size_t local = t % kTilesPerScreen;
        const std::size_t ty = local / (kProtoScreenW / kTileW);
        const std::size_t tx = local % (kProtoScreenW / kTileW);
        const std::size_t base = screen * kScreenBytes +
                                 (ty * kTileH) * kProtoScreenW * 2 + tx * kTileW * 2;
        for (std::size_t row = 0; row < kTileH; ++row) {
            std::memcpy(currentFrame565 + base + row * kProtoScreenW * 2,
                        tileData + row * kTileW * 2, kTileW * 2);
        }
        tileData += kTileBytes;
    }
    currentFrameId = frame.frameId;
    needsKeyframe = false;
    return true;
}

std::uint16_t PackBgraToRgb565(std::uint32_t bgra) noexcept
{
    const std::uint32_t b = bgra & 0xFFu;
    const std::uint32_t g = (bgra >> 8) & 0xFFu;
    const std::uint32_t r = (bgra >> 16) & 0xFFu;
    return static_cast<std::uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

void PackFramebuffersTo565(const std::uint32_t* top, const std::uint32_t* bottom,
                           std::uint8_t* outFrame565) noexcept
{
    if (!top || !bottom || !outFrame565) return;
    auto* dst = reinterpret_cast<std::uint16_t*>(outFrame565);
    constexpr std::size_t pixels = kProtoScreenW * kProtoScreenH;
    PackSpanBgraToRgb565(top, dst, pixels);
    PackSpanBgraToRgb565(bottom, dst + pixels, pixels);
}

} // namespace penguinds
