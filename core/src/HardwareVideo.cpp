// PenguinDS - pipeline H.264 por hardware (MediaCodec) para multijugador (fase 2).
// En Android usa libmediandk (AMediaCodec/AMediaFormat); las claves introducidas
// despues de la API 26 se resuelven con dlsym y se protegen con android_get_device_api_level().
#include "penguinds/HardwareVideo.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#if defined(__ANDROID__)
#include <android/api-level.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#endif

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace penguinds {
namespace {

constexpr std::uint32_t kPtsStepUs = 16667u; // 60 fps: pts = frameId * kPtsStepUs
constexpr int kColorFormatYuv420Planar = 19;
constexpr int kColorFormatYuv420SemiPlanar = 21;
constexpr int kColorFormatYuv420Flexible = 0x7F420888;
constexpr int kBitrateModeCbr = 2;

inline std::uint8_t ClampU8(int v) noexcept
{
    return static_cast<std::uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

inline void RgbToYuv(int r, int g, int b, std::uint8_t& y, std::uint8_t& u, std::uint8_t& v) noexcept
{
    y = ClampU8(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
    u = ClampU8(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    v = ClampU8(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

inline bool FindStartCode(const std::uint8_t* data, std::size_t size, std::size_t from,
                          std::size_t& outPos) noexcept
{
    for (std::size_t i = from; i + 3 <= size; ++i) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
            outPos = i;
            return true;
        }
    }
    return false;
}

bool IsAnnexB(const std::uint8_t* data, std::size_t size) noexcept
{
    if (!data || size < 4) return false;
    if (data[0] == 0 && data[1] == 0 && data[2] == 1) return true;
    return size >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1;
}

std::uint32_t ReadBe32(const std::uint8_t* p) noexcept
{
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

// Acepta Annex B o longitud-prefijado (AVCC, 4 bytes big-endian) y escribe Annex B.
void AppendNormalizedAnnexB(const std::uint8_t* src, std::size_t size,
                            std::vector<std::uint8_t>& out) noexcept
{
    if (!src || size == 0) return;
    if (IsAnnexB(src, size)) {
        out.insert(out.end(), src, src + size);
        return;
    }
    // Probar AVCC: secuencia de [len_be32][NAL]. Si no encaja se copia tal cual.
    std::size_t pos = 0;
    bool valid = true;
    while (pos < size) {
        if (pos + 4 > size) { valid = false; break; }
        const std::uint32_t len = ReadBe32(src + pos);
        if (len == 0 || static_cast<std::size_t>(len) > size - pos - 4) { valid = false; break; }
        pos += 4 + len;
    }
    if (!valid || pos != size) {
        out.insert(out.end(), src, src + size);
        return;
    }
    pos = 0;
    while (pos < size) {
        const std::uint32_t len = ReadBe32(src + pos);
        pos += 4;
        static constexpr std::uint8_t kStartCode[4] = {0, 0, 0, 1};
        out.insert(out.end(), kStartCode, kStartCode + 4);
        out.insert(out.end(), src + pos, src + pos + len);
        pos += len;
    }
}

#if defined(__ANDROID__)
const char* ResolveFormatKey(const char* symbolName, int minApi, const char* fallback) noexcept
{
    if (android_get_device_api_level() < minApi) return fallback;
    void* sym = dlsym(RTLD_DEFAULT, symbolName);
    if (!sym) return fallback;
    // Las claves son variables `extern const char*`: dlsym devuelve la direccion del puntero.
    const char* const* ptr = static_cast<const char* const*>(sym);
    const char* value = *ptr;
    return (value && *value) ? value : fallback;
}

using GetInputFormatFn = AMediaFormat* (*)(AMediaCodec*);
using GetNameFn = media_status_t (*)(AMediaCodec*, char**);
using ReleaseNameFn = void (*)(AMediaCodec*, char*);

std::string QueryCodecName(AMediaCodec* codec, const std::string& fallback)
{
    if (!codec) return fallback;
    // AMediaCodec_getName / AMediaCodec_releaseName: API 28+.
    // Firma real en NdkMediaCodec.h: media_status_t AMediaCodec_getName(AMediaCodec*, char** out_name).
    if (android_get_device_api_level() >= 28) {
        void* getSym = dlsym(RTLD_DEFAULT, "AMediaCodec_getName");
        void* relSym = dlsym(RTLD_DEFAULT, "AMediaCodec_releaseName");
        if (getSym && relSym) {
            auto getFn = reinterpret_cast<GetNameFn>(getSym);
            auto relFn = reinterpret_cast<ReleaseNameFn>(relSym);
            char* name = nullptr;
            if (getFn(codec, &name) == AMEDIA_OK && name) {
                std::string out = (*name != '\0') ? std::string(name) : fallback;
                relFn(codec, name);
                return out;
            }
        }
    }
    return fallback;
}
#endif

} // namespace

bool IsH264AccessUnitKeyframe(const std::uint8_t* data, std::size_t size) noexcept
{
    if (!data || size < 4) return false;
    std::size_t pos = 0;
    while (FindStartCode(data, size, pos, pos)) {
        const std::size_t nalStart = pos + 3;
        if (nalStart >= size) break;
        const std::uint8_t nalType = static_cast<std::uint8_t>(data[nalStart] & 0x1F);
        if (nalType == 5) return true; // IDR
        pos = nalStart + 1;
    }
    return false;
}

bool H264AnnexBHasParameterSets(const std::uint8_t* data, std::size_t size) noexcept
{
    if (!data || size < 4) return false;
    bool hasSps = false;
    bool hasPps = false;
    std::size_t pos = 0;
    while (FindStartCode(data, size, pos, pos)) {
        const std::size_t nalStart = pos + 3;
        if (nalStart >= size) break;
        const std::uint8_t nalType = static_cast<std::uint8_t>(data[nalStart] & 0x1F);
        if (nalType == 7) hasSps = true;
        else if (nalType == 8) hasPps = true;
        if (hasSps && hasPps) return true;
        pos = nalStart + 1;
    }
    return false;
}

// Extrae UNICAMENTE las unidades NAL SPS (7) y PPS (8) en formato Annex B (00 00 00 01).
// Evita almacenar un IDR completo como CSD y anteponer un frame viejo al siguiente keyframe.
static void ExtractParameterSetsAnnexB(const std::uint8_t* data, std::size_t size,
                                       std::vector<std::uint8_t>& out) noexcept
{
    out.clear();
    if (!data || size < 4) return;
    std::size_t pos = 0;
    while (FindStartCode(data, size, pos, pos)) {
        const std::size_t nalStart = pos + 3;
        if (nalStart >= size) break;
        std::size_t nextPos = size;
        std::size_t search = nalStart + 1;
        while (FindStartCode(data, size, search, nextPos)) {
            if (nextPos > 0 && data[nextPos - 1] == 0) --nextPos;
            break;
        }
        const std::size_t nalEnd = (nextPos < size) ? nextPos : size;
        const std::uint8_t nalType = static_cast<std::uint8_t>(data[nalStart] & 0x1F);
        if ((nalType == 7 || nalType == 8) && nalEnd > nalStart) {
            static constexpr std::uint8_t kStartCode[4] = {0, 0, 0, 1};
            out.insert(out.end(), kStartCode, kStartCode + 4);
            out.insert(out.end(), data + nalStart, data + nalEnd);
        }
        if (nalEnd >= size) break;
        pos = (nextPos < size && data[nextPos] == 0) ? nextPos : nalEnd;
    }
}

// ---------------------------------------------------------------------------
// Conversion RGB565/BGRA -> NV12 (NEON en ARM, escalar en el resto)
// ---------------------------------------------------------------------------

static void ConvertBgraToNv12Strided(const std::uint32_t* srcBgra, int width, int height,
                                     std::uint8_t* yPlane, std::size_t yStride,
                                     std::uint8_t* uvPlane, std::size_t uvStride) noexcept
{
    if (!srcBgra || !yPlane || !uvPlane || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    const std::size_t w = static_cast<std::size_t>(width);

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint16x8_t c128 = vdupq_n_u16(128);
    const uint16x8_t c16 = vdupq_n_u16(16);
    const int32x4_t c128s = vdupq_n_s32(128);
    const int32x4_t zero = vdupq_n_s32(0);
    const int32x4_t max255 = vdupq_n_s32(255);
    for (int yy = 0; yy < height; yy += 2) {
        const std::uint8_t* row0 = reinterpret_cast<const std::uint8_t*>(srcBgra + static_cast<std::size_t>(yy) * w);
        const std::uint8_t* row1 = row0 + w * 4;
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uv = uvPlane + static_cast<std::size_t>(yy / 2) * uvStride;
        int x = 0;
        for (; x + 8 <= width; x += 8) {
            const uint8x8x4_t t = vld4_u8(row0 + x * 4);
            const uint8x8x4_t b = vld4_u8(row1 + x * 4);
            const uint16x8_t rt = vmovl_u8(t.val[2]);
            const uint16x8_t gt = vmovl_u8(t.val[1]);
            const uint16x8_t bt = vmovl_u8(t.val[0]);
            const uint16x8_t rb = vmovl_u8(b.val[2]);
            const uint16x8_t gb = vmovl_u8(b.val[1]);
            const uint16x8_t bb = vmovl_u8(b.val[0]);
            auto calcY = [&](uint16x8_t r, uint16x8_t g, uint16x8_t bl) -> uint8x8_t {
                uint16x8_t yv = vmulq_n_u16(r, 66);
                yv = vmlaq_n_u16(yv, g, 129);
                yv = vmlaq_n_u16(yv, bl, 25);
                yv = vaddq_u16(yv, c128);
                yv = vshrq_n_u16(yv, 8);
                yv = vaddq_u16(yv, c16);
                return vqmovn_u16(yv);
            };
            vst1_u8(y0 + x, calcY(rt, gt, bt));
            vst1_u8(y1 + x, calcY(rb, gb, bb));

            const int32x4_t rs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(rt), vpaddlq_u16(rb)), 2));
            const int32x4_t gs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(gt), vpaddlq_u16(gb)), 2));
            const int32x4_t bs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(bt), vpaddlq_u16(bb)), 2));
            int32x4_t u = vmulq_n_s32(rs, -38);
            u = vmlaq_n_s32(u, gs, -74);
            u = vmlaq_n_s32(u, bs, 112);
            u = vaddq_s32(vshrq_n_s32(vaddq_s32(u, c128s), 8), c128s);
            int32x4_t v = vmulq_n_s32(rs, 112);
            v = vmlaq_n_s32(v, gs, -94);
            v = vmlaq_n_s32(v, bs, -18);
            v = vaddq_s32(vshrq_n_s32(vaddq_s32(v, c128s), 8), c128s);
            u = vminq_s32(vmaxq_s32(u, zero), max255);
            v = vminq_s32(vmaxq_s32(v, zero), max255);
            const uint8x8_t u8 = vmovn_u16(vcombine_u16(vqmovun_s32(u), vdup_n_u16(0)));
            const uint8x8_t v8 = vmovn_u16(vcombine_u16(vqmovun_s32(v), vdup_n_u16(0)));
            const uint8x8x2_t zip = vzip_u8(u8, v8);
            vst1_u8(uv + x, zip.val[0]);
        }
        for (; x < width; x += 2) {
            int r[4], g[4], b[4];
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t px = srcBgra[sOff[k]];
                b[k] = static_cast<int>(px & 0xFFu);
                g[k] = static_cast<int>((px >> 8) & 0xFFu);
                r[k] = static_cast<int>((px >> 16) & 0xFFu);
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uv[x] = u;
            uv[x + 1] = v;
            for (int k = 0; k < 4; ++k) {
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                const int dx = x + (k & 1);
                ((k < 2) ? y0 : y1)[dx] = yPx;
            }
        }
    }
#else
    for (int yy = 0; yy < height; yy += 2) {
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uv = uvPlane + static_cast<std::size_t>(yy / 2) * uvStride;
        for (int x = 0; x < width; x += 2) {
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            int r[4], g[4], b[4];
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t px = srcBgra[sOff[k]];
                b[k] = static_cast<int>(px & 0xFFu);
                g[k] = static_cast<int>((px >> 8) & 0xFFu);
                r[k] = static_cast<int>((px >> 16) & 0xFFu);
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                ((k < 2) ? y0 : y1)[x + (k & 1)] = yPx;
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uv[x] = u;
            uv[x + 1] = v;
        }
    }
#endif
}

static void ConvertBgraToI420Strided(const std::uint32_t* srcBgra, int width, int height,
                                     std::uint8_t* yPlane, std::size_t yStride,
                                     std::uint8_t* uPlane, std::uint8_t* vPlane,
                                     std::size_t chromaStride) noexcept
{
    if (!srcBgra || !yPlane || !uPlane || !vPlane || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    const std::size_t w = static_cast<std::size_t>(width);
    for (int yy = 0; yy < height; yy += 2) {
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uRow = uPlane + static_cast<std::size_t>(yy / 2) * chromaStride;
        std::uint8_t* vRow = vPlane + static_cast<std::size_t>(yy / 2) * chromaStride;
        for (int x = 0; x < width; x += 2) {
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            int r[4], g[4], b[4];
            for (int k = 0; k < 4; ++k) {
                const std::uint32_t px = srcBgra[sOff[k]];
                b[k] = static_cast<int>(px & 0xFFu);
                g[k] = static_cast<int>((px >> 8) & 0xFFu);
                r[k] = static_cast<int>((px >> 16) & 0xFFu);
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                ((k < 2) ? y0 : y1)[x + (k & 1)] = yPx;
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uRow[x / 2] = u;
            vRow[x / 2] = v;
        }
    }
}

void ConvertBgraToNv12(const std::uint32_t* srcBgra, int width, int height,
                       std::uint8_t* dstNv12) noexcept
{
    if (!srcBgra || !dstNv12 || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    ConvertBgraToNv12Strided(srcBgra, width, height,
                             dstNv12, static_cast<std::size_t>(width),
                             dstNv12 + static_cast<std::size_t>(width) * height,
                             static_cast<std::size_t>(width));
}

static void ConvertRgb565ToNv12Strided(const std::uint8_t* src565, int width, int height,
                                       std::uint8_t* yPlane, std::size_t yStride,
                                       std::uint8_t* uvPlane, std::size_t uvStride) noexcept
{
    if (!src565 || !yPlane || !uvPlane || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    const std::size_t w = static_cast<std::size_t>(width);

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint16x8_t c128 = vdupq_n_u16(128);
    const uint16x8_t c16 = vdupq_n_u16(16);
    const int32x4_t c128s = vdupq_n_s32(128);
    const int32x4_t zero = vdupq_n_s32(0);
    const int32x4_t max255 = vdupq_n_s32(255);
    for (int yy = 0; yy < height; yy += 2) {
        const std::uint16_t* row0 = reinterpret_cast<const std::uint16_t*>(src565 + static_cast<std::size_t>(yy) * w * 2);
        const std::uint16_t* row1 = row0 + w;
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uv = uvPlane + static_cast<std::size_t>(yy / 2) * uvStride;
        int x = 0;
        for (; x + 8 <= width; x += 8) {
            const uint16x8_t p0 = vld1q_u16(row0 + x);
            const uint16x8_t p1 = vld1q_u16(row1 + x);
            auto expand = [](uint16x8_t p, uint16x8_t& r, uint16x8_t& g, uint16x8_t& b) {
                const uint16x8_t r5 = vandq_u16(vshrq_n_u16(p, 11), vdupq_n_u16(31));
                const uint16x8_t g6 = vandq_u16(vshrq_n_u16(p, 5), vdupq_n_u16(63));
                const uint16x8_t b5 = vandq_u16(p, vdupq_n_u16(31));
                r = vorrq_u16(vshlq_n_u16(r5, 3), vshrq_n_u16(r5, 2));
                g = vorrq_u16(vshlq_n_u16(g6, 2), vshrq_n_u16(g6, 4));
                b = vorrq_u16(vshlq_n_u16(b5, 3), vshrq_n_u16(b5, 2));
            };
            uint16x8_t rt, gt, bt, rb, gb, bb;
            expand(p0, rt, gt, bt);
            expand(p1, rb, gb, bb);
            auto calcY = [&](uint16x8_t r, uint16x8_t g, uint16x8_t bl) -> uint8x8_t {
                uint16x8_t yv = vmulq_n_u16(r, 66);
                yv = vmlaq_n_u16(yv, g, 129);
                yv = vmlaq_n_u16(yv, bl, 25);
                yv = vaddq_u16(yv, c128);
                yv = vshrq_n_u16(yv, 8);
                yv = vaddq_u16(yv, c16);
                return vqmovn_u16(yv);
            };
            vst1_u8(y0 + x, calcY(rt, gt, bt));
            vst1_u8(y1 + x, calcY(rb, gb, bb));
            const int32x4_t rs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(rt), vpaddlq_u16(rb)), 2));
            const int32x4_t gs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(gt), vpaddlq_u16(gb)), 2));
            const int32x4_t bs = vreinterpretq_s32_u32(vrshrq_n_u32(vaddq_u32(vpaddlq_u16(bt), vpaddlq_u16(bb)), 2));
            int32x4_t u = vmulq_n_s32(rs, -38);
            u = vmlaq_n_s32(u, gs, -74);
            u = vmlaq_n_s32(u, bs, 112);
            u = vaddq_s32(vshrq_n_s32(vaddq_s32(u, c128s), 8), c128s);
            int32x4_t v = vmulq_n_s32(rs, 112);
            v = vmlaq_n_s32(v, gs, -94);
            v = vmlaq_n_s32(v, bs, -18);
            v = vaddq_s32(vshrq_n_s32(vaddq_s32(v, c128s), 8), c128s);
            u = vminq_s32(vmaxq_s32(u, zero), max255);
            v = vminq_s32(vmaxq_s32(v, zero), max255);
            const uint8x8_t u8 = vmovn_u16(vcombine_u16(vqmovun_s32(u), vdup_n_u16(0)));
            const uint8x8_t v8 = vmovn_u16(vcombine_u16(vqmovun_s32(v), vdup_n_u16(0)));
            const uint8x8x2_t zip = vzip_u8(u8, v8);
            vst1_u8(uv + x, zip.val[0]);
        }
        for (; x < width; x += 2) {
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            int r[4], g[4], b[4];
            for (int k = 0; k < 4; ++k) {
                const std::uint16_t px = reinterpret_cast<const std::uint16_t*>(src565)[sOff[k]];
                const int r5 = (px >> 11) & 31;
                const int g6 = (px >> 5) & 63;
                const int b5 = px & 31;
                r[k] = (r5 << 3) | (r5 >> 2);
                g[k] = (g6 << 2) | (g6 >> 4);
                b[k] = (b5 << 3) | (b5 >> 2);
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                ((k < 2) ? y0 : y1)[x + (k & 1)] = yPx;
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uv[x] = u;
            uv[x + 1] = v;
        }
    }
#else
    for (int yy = 0; yy < height; yy += 2) {
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uv = uvPlane + static_cast<std::size_t>(yy / 2) * uvStride;
        for (int x = 0; x < width; x += 2) {
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            int r[4], g[4], b[4];
            for (int k = 0; k < 4; ++k) {
                const std::uint16_t px = reinterpret_cast<const std::uint16_t*>(src565)[sOff[k]];
                const int r5 = (px >> 11) & 31;
                const int g6 = (px >> 5) & 63;
                const int b5 = px & 31;
                r[k] = (r5 << 3) | (r5 >> 2);
                g[k] = (g6 << 2) | (g6 >> 4);
                b[k] = (b5 << 3) | (b5 >> 2);
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                ((k < 2) ? y0 : y1)[x + (k & 1)] = yPx;
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uv[x] = u;
            uv[x + 1] = v;
        }
    }
#endif
}

static void ConvertRgb565ToI420Strided(const std::uint8_t* src565, int width, int height,
                                       std::uint8_t* yPlane, std::size_t yStride,
                                       std::uint8_t* uPlane, std::uint8_t* vPlane,
                                       std::size_t chromaStride) noexcept
{
    if (!src565 || !yPlane || !uPlane || !vPlane || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    const std::size_t w = static_cast<std::size_t>(width);
    for (int yy = 0; yy < height; yy += 2) {
        std::uint8_t* y0 = yPlane + static_cast<std::size_t>(yy) * yStride;
        std::uint8_t* y1 = y0 + yStride;
        std::uint8_t* uRow = uPlane + static_cast<std::size_t>(yy / 2) * chromaStride;
        std::uint8_t* vRow = vPlane + static_cast<std::size_t>(yy / 2) * chromaStride;
        for (int x = 0; x < width; x += 2) {
            const std::size_t sOff[4] = {
                static_cast<std::size_t>(yy) * w + x,
                static_cast<std::size_t>(yy) * w + x + 1,
                static_cast<std::size_t>(yy + 1) * w + x,
                static_cast<std::size_t>(yy + 1) * w + x + 1,
            };
            int r[4], g[4], b[4];
            for (int k = 0; k < 4; ++k) {
                const std::uint16_t px = reinterpret_cast<const std::uint16_t*>(src565)[sOff[k]];
                const int r5 = (px >> 11) & 31;
                const int g6 = (px >> 5) & 63;
                const int b5 = px & 31;
                r[k] = (r5 << 3) | (r5 >> 2);
                g[k] = (g6 << 2) | (g6 >> 4);
                b[k] = (b5 << 3) | (b5 >> 2);
                std::uint8_t yPx = 0, uDummy = 0, vDummy = 0;
                RgbToYuv(r[k], g[k], b[k], yPx, uDummy, vDummy);
                ((k < 2) ? y0 : y1)[x + (k & 1)] = yPx;
            }
            std::uint8_t yDummy = 0, u = 0, v = 0;
            RgbToYuv((r[0] + r[1] + r[2] + r[3] + 2) >> 2,
                     (g[0] + g[1] + g[2] + g[3] + 2) >> 2,
                     (b[0] + b[1] + b[2] + b[3] + 2) >> 2, yDummy, u, v);
            uRow[x / 2] = u;
            vRow[x / 2] = v;
        }
    }
}

void ConvertRgb565ToNv12(const std::uint8_t* src565, int width, int height,
                         std::uint8_t* dstNv12) noexcept
{
    if (!src565 || !dstNv12 || width <= 0 || height <= 0 || (width & 1) || (height & 1)) return;
    ConvertRgb565ToNv12Strided(src565, width, height,
                               dstNv12, static_cast<std::size_t>(width),
                               dstNv12 + static_cast<std::size_t>(width) * height,
                               static_cast<std::size_t>(width));
}

// ---------------------------------------------------------------------------
// Encoder
// ---------------------------------------------------------------------------

#if defined(__ANDROID__)
struct HardwareH264Encoder::Impl {
    AMediaCodec* codec = nullptr;
    std::string codecName;
    std::string error;
    bool errored = false;
    int width = 0;
    int height = 0;
    int fps = 60;
    int bitrateKbps = 1200;
    std::string preferredName;
    int stride = 0;
    int sliceHeight = 0;
    bool planar = false;
    std::size_t pending = 0;
    std::vector<std::uint8_t> csd;
    std::vector<std::uint8_t> normalized;
    std::vector<std::uint8_t> rawCsdScratch;
    std::vector<std::uint8_t> psScratch;

    void CollectOutputFormatCsd()
    {
        AMediaFormat* fmt = AMediaCodec_getOutputFormat(codec);
        if (!fmt) return;
        std::vector<std::uint8_t> combined;
        const char* keys[2] = {"csd-0", "csd-1"};
        for (const char* key : keys) {
            void* data = nullptr;
            std::size_t size = 0;
            if (AMediaFormat_getBuffer(fmt, key, &data, &size) && data && size > 0) {
                AppendNormalizedAnnexB(static_cast<const std::uint8_t*>(data), size, combined);
            }
        }
        AMediaFormat_delete(fmt);
        if (!combined.empty() && H264AnnexBHasParameterSets(combined.data(), combined.size())) {
            csd = std::move(combined);
        }
    }

    bool ConfigureCodec()
    {
        const int api = android_get_device_api_level();
        // Color formats: SemiPlanar (NV12) y Flexible como respaldo.
        // Baseline (1) evita B-frames incluso en API 26-28; se reintenta sin perfil si el codec lo rechaza.
        const int fmtTry[2] = {kColorFormatYuv420SemiPlanar, kColorFormatYuv420Flexible};
        const bool tryBaseline[2] = {true, false};
        const char* kBitrateMode = ResolveFormatKey("AMEDIAFORMAT_KEY_BITRATE_MODE", 28, "bitrate-mode"); // Java API 21
        const char* kLatency = ResolveFormatKey("AMEDIAFORMAT_KEY_LATENCY", 28, "latency");                // Java API 26
        const char* kPriority = ResolveFormatKey("AMEDIAFORMAT_KEY_PRIORITY", 28, "priority");             // Java API 23
        const char* kProfile = ResolveFormatKey("AMEDIAFORMAT_KEY_PROFILE", 28, "profile");                // Java API 21
        const char* kMaxB = ResolveFormatKey("AMEDIAFORMAT_KEY_MAX_B_FRAMES", 34, "max-bframes");          // Java API 29

        for (int fmtIdx = 0; fmtIdx < 2; ++fmtIdx) {
            for (int profIdx = 0; profIdx < 2; ++profIdx) {
                AMediaFormat* fmt = AMediaFormat_new();
                if (!fmt) { error = "AMediaFormat_new fallo"; return false; }
                AMediaFormat_setString(fmt, AMEDIAFORMAT_KEY_MIME, "video/avc");
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_WIDTH, width);
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_HEIGHT, height);
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_BIT_RATE, std::max(100000, bitrateKbps * 1000));
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_FRAME_RATE, std::max(1, fps));
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 3); // GOP 3 s (menos picos IDR en LAN; perdidas usan RequestKeyframe)
                AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_COLOR_FORMAT, fmtTry[fmtIdx]);
                AMediaFormat_setInt32(fmt, kBitrateMode, kBitrateModeCbr);
                AMediaFormat_setInt32(fmt, kLatency, 1);
                AMediaFormat_setInt32(fmt, kPriority, 0); // 0 = tiempo real
                // Etiquetas BT.601 NTSC rango limitado para igualar la conversion ConvertBgraToNv12
                // y evitar lavado/corrimiento de color (BT.709 por defecto) en MediaTek/Qualcomm.
                AMediaFormat_setInt32(fmt, "color-standard", 4); // COLOR_STANDARD_BT601_NTSC
                AMediaFormat_setInt32(fmt, "color-range", 2);    // COLOR_RANGE_LIMITED
                AMediaFormat_setInt32(fmt, "color-transfer", 3); // COLOR_TRANSFER_SDR_VIDEO
                if (api >= 29) {
                    AMediaFormat_setInt32(fmt, kMaxB, 0);
                }
                if (tryBaseline[profIdx]) {
                    AMediaFormat_setInt32(fmt, kProfile, 1); // AVCProfileBaseline (sin B-frames)
                }
                const media_status_t st = AMediaCodec_configure(
                    codec, fmt, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
                AMediaFormat_delete(fmt);
                if (st == AMEDIA_OK) return true;
            }
        }
        error = "AMediaCodec_configure fallo (H.264 encoder)";
        return false;
    }

    void DetectInputLayout()
    {
        stride = width;
        sliceHeight = height;
        planar = false;
        if (android_get_device_api_level() < 28) return;
        void* sym = dlsym(RTLD_DEFAULT, "AMediaCodec_getInputFormat");
        if (!sym) return;
        auto fn = reinterpret_cast<GetInputFormatFn>(sym);
        AMediaFormat* inFmt = fn(codec);
        if (!inFmt) return;
        int32_t v = 0;
        if (AMediaFormat_getInt32(inFmt, AMEDIAFORMAT_KEY_COLOR_FORMAT, &v)) {
            if (v == kColorFormatYuv420Planar) planar = true;
            else if (v == kColorFormatYuv420SemiPlanar || v == kColorFormatYuv420Flexible) planar = false;
        }
        if (AMediaFormat_getInt32(inFmt, "stride", &v) && v >= width) stride = v;
        if (AMediaFormat_getInt32(inFmt, "slice-height", &v) && v >= height) sliceHeight = v;
        AMediaFormat_delete(inFmt);
    }
};
#else
struct HardwareH264Encoder::Impl {
    std::string codecName;
    std::string error;
    int bitrateKbps = 1200;
    bool errored = false;
    bool open = false;
    std::size_t pending = 0;
};
#endif

HardwareH264Encoder::HardwareH264Encoder() : impl_(std::make_unique<Impl>()) {}
HardwareH264Encoder::~HardwareH264Encoder() { Close(); }

bool HardwareH264Encoder::Open(int width, int height, int fps, int bitrateKbps,
                               const std::string& preferredName, std::string* outError)
{
    Close();
#if defined(__ANDROID__)
    if (width <= 0 || height <= 0 || (width & 1) || (height & 1)) {
        impl_->error = "Dimensiones H.264 invalidas";
        if (outError) *outError = impl_->error;
        return false;
    }
    impl_->width = width;
    impl_->height = height;
    impl_->fps = fps > 0 ? fps : 60;
    impl_->bitrateKbps = bitrateKbps > 0 ? bitrateKbps : 1200;
    impl_->preferredName = preferredName;
    impl_->csd.clear();
    impl_->pending = 0;
    impl_->errored = false;
    impl_->error.clear();

    AMediaCodec* codec = preferredName.empty()
        ? AMediaCodec_createEncoderByType("video/avc")
        : AMediaCodec_createCodecByName(preferredName.c_str());
    if (!codec) {
        impl_->error = preferredName.empty()
            ? "No hay encoder H.264 disponible (createEncoderByType)"
            : ("No se pudo abrir el encoder H.264 " + preferredName);
        if (outError) *outError = impl_->error;
        return false;
    }
    impl_->codec = codec;
    if (!impl_->ConfigureCodec()) {
        AMediaCodec_delete(codec);
        impl_->codec = nullptr;
        if (outError) *outError = impl_->error;
        return false;
    }
    const media_status_t st = AMediaCodec_start(codec);
    if (st != AMEDIA_OK) {
        impl_->error = "AMediaCodec_start fallo (H.264 encoder)";
        AMediaCodec_delete(codec);
        impl_->codec = nullptr;
        if (outError) *outError = impl_->error;
        return false;
    }
    // Consultar el formato de entrada tras start(): algunos codecs Codec2 (MTK) no
    // publican el stride/slice-height definitivo hasta que el codec arranca.
    impl_->DetectInputLayout();
    impl_->codecName = QueryCodecName(codec, preferredName.empty() ? std::string("video/avc") : preferredName);
    return true;
#else
    (void)width; (void)height; (void)fps; (void)bitrateKbps; (void)preferredName;
    impl_->error = "H.264 MediaCodec no disponible en esta plataforma";
    if (outError) *outError = impl_->error;
    return false;
#endif
}

void HardwareH264Encoder::Close() noexcept
{
#if defined(__ANDROID__)
    if (impl_) {
        if (impl_->codec) {
            AMediaCodec_stop(impl_->codec);
            AMediaCodec_delete(impl_->codec);
            impl_->codec = nullptr;
        }
        impl_->pending = 0;
        impl_->csd.clear(); impl_->csd.shrink_to_fit();
        impl_->normalized.clear(); impl_->normalized.shrink_to_fit();
        impl_->rawCsdScratch.clear(); impl_->rawCsdScratch.shrink_to_fit();
        impl_->psScratch.clear(); impl_->psScratch.shrink_to_fit();
        impl_->error.clear();
        impl_->errored = false;
    }
#else
    if (impl_) {
        impl_->pending = 0;
        impl_->open = false;
        impl_->error.clear();
        impl_->errored = false;
    }
#endif
}

bool HardwareH264Encoder::IsOpen() const noexcept
{
#if defined(__ANDROID__)
    return impl_ && impl_->codec != nullptr && !impl_->errored;
#else
    return impl_ && impl_->open;
#endif
}

const std::string& HardwareH264Encoder::CodecName() const noexcept { return impl_->codecName; }
const std::string& HardwareH264Encoder::LastError() const noexcept { return impl_->error; }
bool HardwareH264Encoder::IsErrored() const noexcept { return impl_ && impl_->errored; }
std::size_t HardwareH264Encoder::PendingFrames() const noexcept { return impl_ ? impl_->pending : 0; }

bool HardwareH264Encoder::Submit(const std::uint8_t* nv12, std::size_t size, std::uint32_t frameId,
                                 bool requestKeyframe)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    if (!nv12 || size < kH264Nv12Bytes || impl_->width <= 0 || impl_->height <= 0) return false;
    if (requestKeyframe) {
        // Si la API no permite pedir sync frame, el llamador debe reabrir el encoder.
        RequestKeyframe();
    }
    const ssize_t idx = AMediaCodec_dequeueInputBuffer(impl_->codec, 0);
    if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
    if (idx < 0) {
        impl_->errored = true;
        impl_->error = "dequeueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    std::size_t bufSize = 0;
    std::uint8_t* dst = AMediaCodec_getInputBuffer(impl_->codec, static_cast<std::size_t>(idx), &bufSize);
    if (!dst) {
        impl_->errored = true;
        impl_->error = "getInputBuffer nulo (H.264 encoder)";
        return false;
    }
    const int w = impl_->width;
    const int h = impl_->height;
    const std::size_t ySize = static_cast<std::size_t>(impl_->stride) * static_cast<std::size_t>(impl_->sliceHeight);
    std::size_t needed = ySize + ySize / 2;
    int stride = impl_->stride;
    int sliceHeight = impl_->sliceHeight;
    if (needed > bufSize) {
        // Algunos codecs reportan stride/slice-height mayores que el buffer real: usar compacto.
        stride = w;
        sliceHeight = h;
        needed = kH264Nv12Bytes;
        if (needed > bufSize) {
            AMediaCodec_queueInputBuffer(impl_->codec, static_cast<std::size_t>(idx), 0, 0, 0, 0);
            impl_->errored = true;
            impl_->error = "buffer de entrada H.264 demasiado pequeno";
            return false;
        }
    }
    if (stride == w && sliceHeight > h) {
        // Solo limpiar las filas de relleno de Y y UV sin reescribir los pixeles visibles.
        std::memset(dst + static_cast<std::size_t>(h) * w, 0,
                    static_cast<std::size_t>(sliceHeight - h) * w);
        const std::size_t uvBase = static_cast<std::size_t>(stride) * sliceHeight;
        const std::size_t uvValid = static_cast<std::size_t>(h / 2) * w;
        if (uvBase + uvValid < needed) {
            std::memset(dst + uvBase + uvValid, 0, needed - (uvBase + uvValid));
        }
    } else if (stride > w || sliceHeight > h) {
        std::memset(dst, 0, needed);
    }
    const std::uint8_t* ySrc = nv12;
    const std::uint8_t* uvSrc = nv12 + static_cast<std::size_t>(w) * h;
    if (!impl_->planar) {
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<std::size_t>(y) * stride,
                        ySrc + static_cast<std::size_t>(y) * w, static_cast<std::size_t>(w));
        }
        std::uint8_t* uvDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        for (int y = 0; y < h / 2; ++y) {
            std::memcpy(uvDst + static_cast<std::size_t>(y) * stride,
                        uvSrc + static_cast<std::size_t>(y) * w, static_cast<std::size_t>(w));
        }
    } else {
        const std::size_t chromaStride = static_cast<std::size_t>(stride) / 2;
        std::uint8_t* uDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        std::uint8_t* vDst = uDst + chromaStride * (static_cast<std::size_t>(sliceHeight) / 2);
        for (int y = 0; y < h; ++y) {
            std::memcpy(dst + static_cast<std::size_t>(y) * stride,
                        ySrc + static_cast<std::size_t>(y) * w, static_cast<std::size_t>(w));
        }
        for (int y = 0; y < h / 2; ++y) {
            const std::uint8_t* srcRow = uvSrc + static_cast<std::size_t>(y) * w;
            std::uint8_t* uRow = uDst + static_cast<std::size_t>(y) * chromaStride;
            std::uint8_t* vRow = vDst + static_cast<std::size_t>(y) * chromaStride;
            for (int x = 0; x < w / 2; ++x) {
                uRow[x] = srcRow[x * 2];
                vRow[x] = srcRow[x * 2 + 1];
            }
        }
    }
    const std::uint64_t pts = static_cast<std::uint64_t>(frameId) * kPtsStepUs;
    const media_status_t st = AMediaCodec_queueInputBuffer(
        impl_->codec, static_cast<std::size_t>(idx), 0, needed, pts, 0);
    if (st != AMEDIA_OK) {
        impl_->errored = true;
        impl_->error = "queueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    ++impl_->pending;
    return true;
#else
    (void)nv12; (void)size; (void)frameId; (void)requestKeyframe;
    return false;
#endif
}

bool HardwareH264Encoder::SubmitBgra(const std::uint32_t* srcBgra, int width, int height,
                                     std::uint32_t frameId, bool requestKeyframe)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    if (!srcBgra || width != impl_->width || height != impl_->height || width <= 0 || height <= 0) return false;
    if (requestKeyframe) RequestKeyframe();
    const ssize_t idx = AMediaCodec_dequeueInputBuffer(impl_->codec, 0);
    if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
    if (idx < 0) {
        impl_->errored = true;
        impl_->error = "dequeueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    std::size_t bufSize = 0;
    std::uint8_t* dst = AMediaCodec_getInputBuffer(impl_->codec, static_cast<std::size_t>(idx), &bufSize);
    if (!dst) {
        impl_->errored = true;
        impl_->error = "getInputBuffer nulo (H.264 encoder)";
        return false;
    }
    const int w = impl_->width;
    const int h = impl_->height;
    const std::size_t ySize = static_cast<std::size_t>(impl_->stride) * static_cast<std::size_t>(impl_->sliceHeight);
    std::size_t needed = ySize + ySize / 2;
    int stride = impl_->stride;
    int sliceHeight = impl_->sliceHeight;
    if (needed > bufSize) {
        stride = w;
        sliceHeight = h;
        needed = kH264Nv12Bytes;
        if (needed > bufSize) {
            AMediaCodec_queueInputBuffer(impl_->codec, static_cast<std::size_t>(idx), 0, 0, 0, 0);
            impl_->errored = true;
            impl_->error = "buffer de entrada H.264 demasiado pequeno";
            return false;
        }
    }
    if (stride == w && sliceHeight > h) {
        std::memset(dst + static_cast<std::size_t>(h) * w, 0,
                    static_cast<std::size_t>(sliceHeight - h) * w);
        const std::size_t uvBase = static_cast<std::size_t>(stride) * sliceHeight;
        const std::size_t uvValid = static_cast<std::size_t>(h / 2) * w;
        if (uvBase + uvValid < needed) {
            std::memset(dst + uvBase + uvValid, 0, needed - (uvBase + uvValid));
        }
    } else if (stride > w || sliceHeight > h) {
        std::memset(dst, 0, needed);
    }
    if (!impl_->planar) {
        std::uint8_t* uvDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        ConvertBgraToNv12Strided(srcBgra, w, h, dst, static_cast<std::size_t>(stride),
                                 uvDst, static_cast<std::size_t>(stride));
    } else {
        const std::size_t chromaStride = static_cast<std::size_t>(stride) / 2;
        std::uint8_t* uDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        std::uint8_t* vDst = uDst + chromaStride * (static_cast<std::size_t>(sliceHeight) / 2);
        ConvertBgraToI420Strided(srcBgra, w, h, dst, static_cast<std::size_t>(stride),
                                 uDst, vDst, chromaStride);
    }
    const std::uint64_t pts = static_cast<std::uint64_t>(frameId) * kPtsStepUs;
    const media_status_t st = AMediaCodec_queueInputBuffer(
        impl_->codec, static_cast<std::size_t>(idx), 0, needed, pts, 0);
    if (st != AMEDIA_OK) {
        impl_->errored = true;
        impl_->error = "queueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    ++impl_->pending;
    return true;
#else
    (void)srcBgra; (void)width; (void)height; (void)frameId; (void)requestKeyframe;
    return false;
#endif
}

bool HardwareH264Encoder::SubmitRgb565(const std::uint8_t* src565, int width, int height,
                                       std::uint32_t frameId, bool requestKeyframe)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    if (!src565 || width != impl_->width || height != impl_->height || width <= 0 || height <= 0) return false;
    if (requestKeyframe) RequestKeyframe();
    const ssize_t idx = AMediaCodec_dequeueInputBuffer(impl_->codec, 0);
    if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
    if (idx < 0) {
        impl_->errored = true;
        impl_->error = "dequeueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    std::size_t bufSize = 0;
    std::uint8_t* dst = AMediaCodec_getInputBuffer(impl_->codec, static_cast<std::size_t>(idx), &bufSize);
    if (!dst) {
        impl_->errored = true;
        impl_->error = "getInputBuffer nulo (H.264 encoder)";
        return false;
    }
    const int w = impl_->width;
    const int h = impl_->height;
    const std::size_t ySize = static_cast<std::size_t>(impl_->stride) * static_cast<std::size_t>(impl_->sliceHeight);
    std::size_t needed = ySize + ySize / 2;
    int stride = impl_->stride;
    int sliceHeight = impl_->sliceHeight;
    if (needed > bufSize) {
        stride = w;
        sliceHeight = h;
        needed = kH264Nv12Bytes;
        if (needed > bufSize) {
            AMediaCodec_queueInputBuffer(impl_->codec, static_cast<std::size_t>(idx), 0, 0, 0, 0);
            impl_->errored = true;
            impl_->error = "buffer de entrada H.264 demasiado pequeno";
            return false;
        }
    }
    if (stride == w && sliceHeight > h) {
        std::memset(dst + static_cast<std::size_t>(h) * w, 0,
                    static_cast<std::size_t>(sliceHeight - h) * w);
        const std::size_t uvBase = static_cast<std::size_t>(stride) * sliceHeight;
        const std::size_t uvValid = static_cast<std::size_t>(h / 2) * w;
        if (uvBase + uvValid < needed) {
            std::memset(dst + uvBase + uvValid, 0, needed - (uvBase + uvValid));
        }
    } else if (stride > w || sliceHeight > h) {
        std::memset(dst, 0, needed);
    }
    if (!impl_->planar) {
        std::uint8_t* uvDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        ConvertRgb565ToNv12Strided(src565, w, h, dst, static_cast<std::size_t>(stride),
                                   uvDst, static_cast<std::size_t>(stride));
    } else {
        const std::size_t chromaStride = static_cast<std::size_t>(stride) / 2;
        std::uint8_t* uDst = dst + static_cast<std::size_t>(stride) * sliceHeight;
        std::uint8_t* vDst = uDst + chromaStride * (static_cast<std::size_t>(sliceHeight) / 2);
        ConvertRgb565ToI420Strided(src565, w, h, dst, static_cast<std::size_t>(stride),
                                   uDst, vDst, chromaStride);
    }
    const std::uint64_t pts = static_cast<std::uint64_t>(frameId) * kPtsStepUs;
    const media_status_t st = AMediaCodec_queueInputBuffer(
        impl_->codec, static_cast<std::size_t>(idx), 0, needed, pts, 0);
    if (st != AMEDIA_OK) {
        impl_->errored = true;
        impl_->error = "queueInputBuffer fallo (H.264 encoder)";
        return false;
    }
    ++impl_->pending;
    return true;
#else
    (void)src565; (void)width; (void)height; (void)frameId; (void)requestKeyframe;
    return false;
#endif
}

std::size_t HardwareH264Encoder::Drain(Packet* out, std::size_t maxOut, int timeoutUs)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored || !out || maxOut == 0) return 0;
    std::size_t count = 0;
    while (count < maxOut) {
        AMediaCodecBufferInfo info{};
        const ssize_t idx = AMediaCodec_dequeueOutputBuffer(
            impl_->codec, &info, count == 0 ? static_cast<int64_t>(timeoutUs) : 0);
        if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) break;
        if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
            impl_->CollectOutputFormatCsd();
            continue;
        }
        if (idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) continue;
        if (idx < 0) {
            impl_->errored = true;
            impl_->error = "dequeueOutputBuffer fallo (H.264 encoder)";
            break;
        }
        std::size_t bufSize = 0;
        std::uint8_t* buf = AMediaCodec_getOutputBuffer(
            impl_->codec, static_cast<std::size_t>(idx), &bufSize);
        const std::uint32_t flags = info.flags;
        if (!buf) {
            AMediaCodec_releaseOutputBuffer(impl_->codec, static_cast<std::size_t>(idx), false);
            continue;
        }
        const std::size_t offset = static_cast<std::size_t>(std::max(info.offset, 0));
        const std::size_t avail = offset < bufSize ? (bufSize - offset) : 0;
        const std::size_t size = std::min<std::size_t>(static_cast<std::size_t>(std::max(info.size, 0)), avail);
        const std::uint8_t* ptr = buf + offset;
        if (flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) {
            if (size > 0) {
                impl_->rawCsdScratch.clear();
                AppendNormalizedAnnexB(ptr, size, impl_->rawCsdScratch);
                ExtractParameterSetsAnnexB(impl_->rawCsdScratch.data(), impl_->rawCsdScratch.size(),
                                           impl_->psScratch);
                if (H264AnnexBHasParameterSets(impl_->psScratch.data(), impl_->psScratch.size())) {
                    impl_->csd.assign(impl_->psScratch.begin(), impl_->psScratch.end());
                }
            }
            AMediaCodec_releaseOutputBuffer(impl_->codec, static_cast<std::size_t>(idx), false);
            continue;
        }
        if (impl_->pending > 0) --impl_->pending;
        if ((flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) || size == 0) {
            AMediaCodec_releaseOutputBuffer(impl_->codec, static_cast<std::size_t>(idx), false);
            continue;
        }
        const std::uint8_t* srcData = nullptr;
        std::size_t srcSize = 0;
        if (IsAnnexB(ptr, size)) {
            // Ruta comun (codecs HW Android): evita copiar al buffer intermedio impl_->normalized.
            srcData = ptr;
            srcSize = size;
        } else {
            impl_->normalized.clear();
            AppendNormalizedAnnexB(ptr, size, impl_->normalized);
            srcData = impl_->normalized.data();
            srcSize = impl_->normalized.size();
        }
        if (srcData && srcSize > 0) {
            Packet& pkt = out[count];
            pkt.frameId = static_cast<std::uint32_t>(info.presentationTimeUs / kPtsStepUs);
            pkt.keyframe = (flags & AMEDIACODEC_BUFFER_FLAG_KEY_FRAME) != 0 ||
                           IsH264AccessUnitKeyframe(srcData, srcSize);
            // Reutiliza la capacidad del buffer out[count].data sin malloc/free por frame.
            pkt.data.clear();
            if (pkt.keyframe &&
                !H264AnnexBHasParameterSets(srcData, srcSize) &&
                !impl_->csd.empty()) {
                pkt.data.reserve(impl_->csd.size() + srcSize);
                pkt.data.insert(pkt.data.end(), impl_->csd.begin(), impl_->csd.end());
                pkt.data.insert(pkt.data.end(), srcData, srcData + srcSize);
            } else {
                pkt.data.insert(pkt.data.end(), srcData, srcData + srcSize);
            }
            // Extraer solo SPS/PPS para no arrastrar el frame IDR completo como CSD.
            if (pkt.keyframe && H264AnnexBHasParameterSets(srcData, srcSize)) {
                ExtractParameterSetsAnnexB(srcData, srcSize, impl_->psScratch);
                if (H264AnnexBHasParameterSets(impl_->psScratch.data(), impl_->psScratch.size())) {
                    impl_->csd.assign(impl_->psScratch.begin(), impl_->psScratch.end());
                }
            }
            ++count;
        }
        AMediaCodec_releaseOutputBuffer(impl_->codec, static_cast<std::size_t>(idx), false);
    }
    return count;
#else
    (void)out; (void)maxOut; (void)timeoutUs;
    return 0;
#endif
}

bool HardwareH264Encoder::RequestKeyframe() noexcept
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    // AMediaCodec_setParameters: API 26+.
    // MediaCodec.PARAMETER_KEY_REQUEST_SYNC_FRAME ("request-sync"): Java API 19+.
    // El simbolo NDK AMEDIACODEC_KEY_REQUEST_SYNC_FRAME se anadio en API 31.
    const char* key = ResolveFormatKey("AMEDIACODEC_KEY_REQUEST_SYNC_FRAME", 31, "request-sync");
    AMediaFormat* params = AMediaFormat_new();
    if (!params) return false;
    AMediaFormat_setInt32(params, key, 0);
    const media_status_t st = AMediaCodec_setParameters(impl_->codec, params);
    AMediaFormat_delete(params);
    return st == AMEDIA_OK;
#else
    return false;
#endif
}

bool HardwareH264Encoder::SetBitrate(int bitrateKbps) noexcept
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    const int clamped = std::max(100, bitrateKbps);
    // AMediaCodec_setParameters: API 26+.
    // MediaCodec.PARAMETER_KEY_VIDEO_BITRATE ("video-bitrate"): Java API 19+.
    const char* key = ResolveFormatKey("AMEDIACODEC_KEY_VIDEO_BITRATE", 26, "video-bitrate");
    AMediaFormat* params = AMediaFormat_new();
    if (!params) return false;
    AMediaFormat_setInt32(params, key, clamped * 1000);
    const media_status_t st = AMediaCodec_setParameters(impl_->codec, params);
    AMediaFormat_delete(params);
    if (st == AMEDIA_OK) impl_->bitrateKbps = clamped;
    return st == AMEDIA_OK;
#else
    if (!impl_) return false;
    impl_->bitrateKbps = std::max(100, bitrateKbps);
    return false;
#endif
}

int HardwareH264Encoder::BitrateKbps() const noexcept
{
    return impl_ ? impl_->bitrateKbps : 0;
}

// ---------------------------------------------------------------------------
// Decoder
// ---------------------------------------------------------------------------

#if defined(__ANDROID__)
struct HardwareH264Decoder::Impl {
    AMediaCodec* codec = nullptr;
    std::string codecName;
    std::string error;
    bool errored = false;
    int width = 0;
    int height = 0;
};
#else
struct HardwareH264Decoder::Impl {
    std::string codecName;
    std::string error;
    bool errored = false;
    bool open = false;
};
#endif

HardwareH264Decoder::HardwareH264Decoder() : impl_(std::make_unique<Impl>()) {}
HardwareH264Decoder::~HardwareH264Decoder() { Close(); }

bool HardwareH264Decoder::Open(void* nativeWindow, int width, int height,
                               const std::string& preferredName, std::string* outError,
                               bool allowLowLatency)
{
    Close();
#if defined(__ANDROID__)
    impl_->errored = false;
    impl_->error.clear();
    impl_->width = width;
    impl_->height = height;
    if (!nativeWindow) {
        impl_->error = "Decoder H.264 sin ANativeWindow";
        if (outError) *outError = impl_->error;
        return false;
    }
    if (width <= 0 || height <= 0) {
        impl_->error = "Dimensiones H.264 invalidas (decoder)";
        if (outError) *outError = impl_->error;
        return false;
    }
    AMediaCodec* codec = preferredName.empty()
        ? AMediaCodec_createDecoderByType("video/avc")
        : AMediaCodec_createCodecByName(preferredName.c_str());
    if (!codec) {
        impl_->error = preferredName.empty()
            ? "No hay decoder H.264 disponible (createDecoderByType)"
            : ("No se pudo abrir el decoder H.264 " + preferredName);
        if (outError) *outError = impl_->error;
        return false;
    }
    const bool tryLowLat = allowLowLatency && android_get_device_api_level() >= 30;
    media_status_t cfg = AMEDIA_ERROR_UNKNOWN;
    for (int attempt = 0; attempt < (tryLowLat ? 2 : 1); ++attempt) {
        AMediaFormat* fmt = AMediaFormat_new();
        if (!fmt) {
            AMediaCodec_delete(codec);
            impl_->error = "AMediaFormat_new fallo (decoder)";
            if (outError) *outError = impl_->error;
            return false;
        }
        AMediaFormat_setString(fmt, AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_WIDTH, width);
        AMediaFormat_setInt32(fmt, AMEDIAFORMAT_KEY_HEIGHT, height);
        if (tryLowLat && attempt == 0) {
            const char* kLowLatency = ResolveFormatKey("AMEDIAFORMAT_KEY_LOW_LATENCY", 30, "low-latency");
            AMediaFormat_setInt32(fmt, kLowLatency, 1);
        }
        cfg = AMediaCodec_configure(
            codec, fmt, static_cast<ANativeWindow*>(nativeWindow), nullptr, 0);
        AMediaFormat_delete(fmt);
        if (cfg == AMEDIA_OK) break;
    }
    if (cfg != AMEDIA_OK) {
        AMediaCodec_delete(codec);
        impl_->error = "AMediaCodec_configure fallo (H.264 decoder)";
        if (outError) *outError = impl_->error;
        return false;
    }
    const media_status_t st = AMediaCodec_start(codec);
    if (st != AMEDIA_OK) {
        AMediaCodec_delete(codec);
        impl_->error = "AMediaCodec_start fallo (H.264 decoder)";
        if (outError) *outError = impl_->error;
        return false;
    }
    impl_->codec = codec;
    impl_->codecName = QueryCodecName(codec, preferredName.empty() ? std::string("video/avc") : preferredName);
    return true;
#else
    (void)nativeWindow; (void)width; (void)height; (void)preferredName; (void)allowLowLatency;
    impl_->error = "H.264 MediaCodec no disponible en esta plataforma";
    if (outError) *outError = impl_->error;
    return false;
#endif
}

void HardwareH264Decoder::Close() noexcept
{
#if defined(__ANDROID__)
    if (impl_) {
        if (impl_->codec) {
            AMediaCodec_stop(impl_->codec);
            AMediaCodec_delete(impl_->codec);
            impl_->codec = nullptr;
        }
        impl_->error.clear();
        impl_->errored = false;
    }
#else
    if (impl_) {
        impl_->open = false;
        impl_->error.clear();
        impl_->errored = false;
    }
#endif
}

bool HardwareH264Decoder::IsOpen() const noexcept
{
#if defined(__ANDROID__)
    return impl_ && impl_->codec != nullptr && !impl_->errored;
#else
    return impl_ && impl_->open;
#endif
}

const std::string& HardwareH264Decoder::CodecName() const noexcept { return impl_->codecName; }
const std::string& HardwareH264Decoder::LastError() const noexcept { return impl_->error; }
bool HardwareH264Decoder::IsErrored() const noexcept { return impl_ && impl_->errored; }

bool HardwareH264Decoder::Submit(const std::uint8_t* data, std::size_t size, std::int64_t ptsUs,
                                 int timeoutUs)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return false;
    if (!data || size == 0) return false;
    const ssize_t idx = AMediaCodec_dequeueInputBuffer(
        impl_->codec, timeoutUs > 0 ? static_cast<int64_t>(timeoutUs) : 0);
    if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) return false;
    if (idx < 0) {
        impl_->errored = true;
        impl_->error = "dequeueInputBuffer fallo (H.264 decoder)";
        return false;
    }
    std::size_t bufSize = 0;
    std::uint8_t* dst = AMediaCodec_getInputBuffer(impl_->codec, static_cast<std::size_t>(idx), &bufSize);
    if (!dst || bufSize < size) {
        AMediaCodec_queueInputBuffer(impl_->codec, static_cast<std::size_t>(idx), 0, 0, 0, 0);
        impl_->errored = true;
        impl_->error = "buffer de entrada H.264 insuficiente (decoder)";
        return false;
    }
    std::memcpy(dst, data, size);
    const media_status_t st = AMediaCodec_queueInputBuffer(
        impl_->codec, static_cast<std::size_t>(idx), 0, size,
        ptsUs > 0 ? static_cast<std::uint64_t>(ptsUs) : 0, 0);
    if (st != AMEDIA_OK) {
        impl_->errored = true;
        impl_->error = "queueInputBuffer fallo (H.264 decoder)";
        return false;
    }
    return true;
#else
    (void)data; (void)size; (void)ptsUs; (void)timeoutUs;
    return false;
#endif
}

int HardwareH264Decoder::Drain(int maxBuffers)
{
#if defined(__ANDROID__)
    if (!impl_ || !impl_->codec || impl_->errored) return -1;
    int rendered = 0;
    const int limit = maxBuffers > 0 ? maxBuffers : 8;
    while (rendered < limit) {
        AMediaCodecBufferInfo info{};
        const ssize_t idx = AMediaCodec_dequeueOutputBuffer(impl_->codec, &info, 0);
        if (idx == AMEDIACODEC_INFO_TRY_AGAIN_LATER) break;
        if (idx == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED ||
            idx == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED) {
            continue;
        }
        if (idx < 0) {
            impl_->errored = true;
            impl_->error = "dequeueOutputBuffer fallo (H.264 decoder)";
            return -1;
        }
        const bool hasFrame = info.size > 0 &&
            (info.flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG) == 0 &&
            (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) == 0;
        const media_status_t st = AMediaCodec_releaseOutputBuffer(
            impl_->codec, static_cast<std::size_t>(idx), hasFrame);
        if (st != AMEDIA_OK) {
            impl_->errored = true;
            impl_->error = "releaseOutputBuffer fallo (H.264 decoder)";
            return -1;
        }
        if (hasFrame) ++rendered;
    }
    return rendered;
#else
    (void)maxBuffers;
    return -1;
#endif
}

} // namespace penguinds
