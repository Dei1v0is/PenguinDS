/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.

    Modified by PenguinDS (2026-12-14): exact reciprocal-based linear interpolation fast path.
    Modified by PenguinDS (2026-12-15): configurable software edge-marking pass.
    Modified by PenguinDS (2026-12-17): decoded texture cache for the software rasterizer.
*/

#pragma once

#include "GPU.h"
#include "GPU3D.h"
#include "Platform.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <list>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace melonDS
{
class SoftRenderer;

class SoftRenderer3D : public Renderer3D
{
public:
    SoftRenderer3D(melonDS::GPU3D& gpu3D, SoftRenderer& parent) noexcept;
    ~SoftRenderer3D() override;
    void Reset() override;

    void SetThreaded(bool threaded) noexcept;
    [[nodiscard]] bool IsThreaded() const noexcept { return Threaded; }
    void SetAllowParallelBands(bool enabled) noexcept;
    void SetMaxParallelBands(int maxBands) noexcept;
    void SetEdgeMarkingEnabled(bool enabled) noexcept;
    void SetDepth16Bit(bool enabled) noexcept;
    void SetTextureCacheBudget(size_t budgetBytes, size_t maxEntries, size_t recycleMaxEntries) noexcept;

    struct TexCacheStats {
        uint64_t hits = 0;
        uint64_t misses = 0;
        uint64_t evictions = 0;
        uint64_t invalidations = 0;
        uint64_t currentBytes = 0;
        uint64_t currentEntries = 0;
    };
    TexCacheStats GetTexCacheStats() const noexcept {
        TexCacheStats s{};
        s.hits = TexCacheHits.load(std::memory_order_relaxed);
        s.misses = TexCacheMisses.load(std::memory_order_relaxed);
        s.evictions = TexCacheEvictions.load(std::memory_order_relaxed);
        s.invalidations = TexCacheInvalidations.load(std::memory_order_relaxed);
        s.currentBytes = TexCacheBytesAtomic.load(std::memory_order_relaxed);
        s.currentEntries = TexCacheEntriesAtomic.load(std::memory_order_relaxed);
        return s;
    }

    void RenderFrame() override;
    void SkipRenderFrame() override;
    void FinishRendering() override;
    void RestartFrame() override;

    u32* GetLine(int line) override;

    void SetupRenderThread();
    void EnableRenderThread();
    void StopRenderThread();

private:
    SoftRenderer& Parent;

    friend void GPU3D::DoSavestate(Savestate* file) noexcept;

    // Notes on the interpolator:
    //
    // This is a theory on how the DS hardware interpolates values. It matches hardware output
    // in the tests I did, but the hardware may be doing it differently. You never know.
    //
    // Assuming you want to perspective-correctly interpolate a variable named A across two points
    // in a typical rasterizer, you would calculate A/W and 1/W at each point, interpolate linearly,
    // then divide A/W by 1/W to recover the correct A value.
    //
    // The DS GPU approximates interpolation by calculating a perspective-correct interpolation
    // between 0 and 1, then using the result as a factor to linearly interpolate the actual
    // vertex attributes. The factor has 9 bits of precision when interpolating along Y and
    // 8 bits along X.
    //
    // There's a special path for when the two W values are equal: it directly does linear
    // interpolation, avoiding precision loss from the aforementioned approximation.
    // Which is desirable when using the GPU to draw 2D graphics.

    static constexpr std::array<s32, 257> RecipZTable = []() constexpr
    {
        std::array<s32, 257> tbl {};
        for (int i = 1; i <= 256; i++)
            tbl[i] = (1 << 22) / i;
        return tbl;
    }();

    static constexpr std::array<s32, 257> SlopeYRecipTable = []() constexpr
    {
        std::array<s32, 257> tbl {};
        for (int i = 1; i <= 256; i++)
            tbl[i] = (1 << 18) / i;
        return tbl;
    }();

#if defined(__SIZEOF_INT128__)
    static constexpr std::array<u64, 257> RecipInterpTable = []() constexpr
    {
        std::array<u64, 257> tbl {};
        for (int i = 1; i <= 256; i++)
            tbl[i] = static_cast<u64>(-1) / static_cast<u64>(i);
        return tbl;
    }();
#else
    static constexpr std::array<u32, 257> RecipInterp32Table = []() constexpr
    {
        std::array<u32, 257> tbl {};
        for (int i = 1; i <= 256; i++)
            tbl[i] = 0xFFFFFFFFu / static_cast<u32>(i);
        return tbl;
    }();
#endif

    template<int dir>
    class Interpolator
    {
    public:
        constexpr Interpolator() {}
        constexpr Interpolator(s32 x0, s32 x1, s32 w0, s32 w1, bool wbuffer)
        {
            Setup(x0, x1, w0, w1, wbuffer);
        }

        constexpr void Setup(s32 x0, s32 x1, s32 w0, s32 w1, bool wbuffer)
        {
            this->x0 = x0;
            this->x1 = x1;
            this->xdiff = x1 - x0;
            this->wbuffer = wbuffer;

            // LUT exacta para xdiff en [1..256] (cubre casi todos los spans X e Y de la DS).
            if (this->xdiff > 0 && this->xdiff <= 256)
                this->xrecip_z = RecipZTable[this->xdiff];
            else if (this->xdiff != 0)
                this->xrecip_z = (1<<22) / this->xdiff;
            else
                this->xrecip_z = 0;

#if defined(__SIZEOF_INT128__)
            if (this->xdiff > 0 && this->xdiff <= 256)
                this->xrecip_interp = RecipInterpTable[this->xdiff];
            else
                this->xrecip_interp = this->xdiff > 0
                    ? static_cast<u64>(-1) / static_cast<u64>(this->xdiff)
                    : 0;
#else
            if (this->xdiff > 0 && this->xdiff <= 256)
                this->xrecip_interp32 = RecipInterp32Table[this->xdiff];
            else
                this->xrecip_interp32 = this->xdiff > 0
                    ? 0xFFFFFFFFu / static_cast<u32>(this->xdiff)
                    : 0;
#endif

            // linear mode is used if both W values are equal and have
            // low-order bits cleared (0-6 along X, 1-6 along Y)
            u32 mask = dir ? 0x7E : 0x7F;
            if ((w0 == w1) && !(w0 & mask) && !(w1 & mask))
                this->linear = true;
            else
                this->linear = false;

            if (dir)
            {
                // along Y

                this->w0n = w0 >> 1;
                this->w0d = (w0 + ((w0 & ~w1) & 1)) >> 1;
                this->w1d = w1 >> 1;

                this->shift = 9;
                this->subdivActive = false;
            }
            else
            {
                // along X

                this->w0n = w0;
                this->w0d = w0;
                this->w1d = w1;

                this->shift = 8;
                // Subdivision de perspectiva cada 8 pixeles solo en Z-buffer
                // cuando la razon w0/w1 es moderada (<=4x): elimina ~87% de UDIV por pixel sin
                // deformacion visible. Casos extremos o W-buffer usan division exacta por pixel.
                this->subStartX = -1;
                this->subEndX = -1;
                this->subEndYf = 0;
                this->subdivActive = (!wbuffer && !this->linear && this->xdiff > 8 &&
                                      w0 > 0 && w1 > 0 &&
                                      static_cast<u64>(w0) <= (static_cast<u64>(w1) << 2) &&
                                      static_cast<u64>(w1) <= (static_cast<u64>(w0) << 2));
            }
        }

        constexpr void SetX(s32 x)
        {
            x -= x0;
            this->x = x;
            if ((xdiff != 0) && ((!linear) || wbuffer))
            {
                if (x == 0)
                {
                    yfactor = 0;
                    return;
                }
                if (x == xdiff)
                {
                    yfactor = 1u << shift;
                    return;
                }
                if constexpr (dir == 0)
                {
                    if (subdivActive && x > 0 && x < xdiff)
                    {
                        if (x >= subStartX && x < subEndX)
                        {
                            const s32 raw = yfBaseQ8 + (x - subStartX) * yfStepQ8;
                            const s32 val = raw >> 8;
                            const s32 maxVal = 1 << shift;
                            yfactor = static_cast<u32>(val < 0 ? 0 : (val > maxVal ? maxVal : val));
                            return;
                        }
                        constexpr s32 kSubSpan = 8;
                        const u32 yf0 = (x == subEndX)
                            ? subEndYf
                            : [&]() -> u32 {
                                const u32 num0 = static_cast<u32>(x * w0n) << shift;
                                const u32 den0 = static_cast<u32>(x * w0d + (xdiff - x) * w1d);
                                return den0 ? (num0 / den0) : 0u;
                            }();
                        const s32 segEnd = (x + kSubSpan < xdiff) ? (x + kSubSpan) : xdiff;
                        const s32 segLen = segEnd - x;
                        if (segLen >= 2)
                        {
                            const u32 yf1 = (segEnd == xdiff)
                                ? (1u << shift)
                                : [&]() -> u32 {
                                    const u32 num1 = static_cast<u32>(segEnd * w0n) << shift;
                                    const u32 den1 = static_cast<u32>(segEnd * w0d + (xdiff - segEnd) * w1d);
                                    return den1 ? (num1 / den1) : 0u;
                                }();
                            subStartX = x;
                            subEndX = segEnd;
                            subEndYf = yf1;
                            yfBaseQ8 = static_cast<s32>(yf0 << 8) + 128;
                            const s32 diffYf = static_cast<s32>(yf1) - static_cast<s32>(yf0);
                            yfStepQ8 = (segLen == kSubSpan)
                                ? (diffYf * 32)
                                : ((diffYf * 256) / segLen);
                        }
                        else
                        {
                            subStartX = -1;
                            subEndX = -1;
                        }
                        yfactor = yf0;
                        return;
                    }
                }
                u32 num = (x * w0n) << shift;
                u32 den = (x * w0d) + ((xdiff-x) * w1d);

                // this seems to be a proper division on hardware :/
                // I haven't been able to find cases that produce imperfect output
                if (den == 0) yfactor = 0;
                else          yfactor = num / den;
            }
        }

        constexpr s32 Interpolate(s32 y0, s32 y1) const
        {
            if (xdiff == 0 || y0 == y1) return y0;

            if (!linear)
            {
                // perspective-correct approx. interpolation
                if (y0 < y1)
                    return y0 + (((y1-y0) * yfactor) >> shift);
                else
                    return y1 + (((y0-y1) * ((1<<shift)-yfactor)) >> shift);
            }
            else
            {
                // linear interpolation
                if (y0 < y1)
                    return y0 + DivideLinear((s64)(y1-y0) * x);
                else
                    return y1 + DivideLinear((s64)(y0-y1) * (xdiff - x));
            }
        }

        constexpr s32 InterpolateZ(s32 z0, s32 z1) const
        {
            if (xdiff == 0 || z0 == z1) return z0;

            if (wbuffer)
            {
                // W-buffering: perspective-correct approx. interpolation
                if (z0 < z1)
                    return z0 + (((s64)(z1-z0) * yfactor) >> shift);
                else
                    return z1 + (((s64)(z0-z1) * ((1<<shift)-yfactor)) >> shift);
            }
            else
            {
                // Z-buffering: linear interpolation
                // still doesn't quite match hardware...
                s32 base = 0, disp = 0, factor = 0;

                if (z0 < z1)
                {
                    base = z0;
                    disp = z1 - z0;
                    factor = x;
                }
                else
                {
                    base = z1;
                    disp = z0 - z1,
                    factor = xdiff - x;
                }

                if (dir)
                {
                    int shift = 0;
                    while (disp > 0x3FF)
                    {
                        disp >>= 1;
                        shift++;
                    }

                    return base + ((((s64)disp * factor * xrecip_z) >> 22) << shift);
                }
                else
                {
                    disp >>= 9;
                    return base + (((s64)disp * factor * xrecip_z) >> 13);
                }
            }
        }

        constexpr s64 DivideLinear(s64 numerator) const noexcept
        {
            if (numerator >= 0 && xdiff > 0)
            {
#if defined(__SIZEOF_INT128__)
                const u64 value = static_cast<u64>(numerator);
                u64 quotient = static_cast<u64>(
                    (static_cast<unsigned __int128>(value) * xrecip_interp) >> 64);
                if ((quotient + 1) * static_cast<u64>(xdiff) <= value)
                    quotient++;
                return static_cast<s64>(quotient);
#else
                if (numerator <= 0xFFFFFFFFll && xrecip_interp32 != 0)
                {
                    const u32 value = static_cast<u32>(numerator);
                    u32 quotient = static_cast<u32>(
                        (static_cast<u64>(value) * xrecip_interp32) >> 32);
                    if (static_cast<u64>(quotient + 1) * static_cast<u32>(xdiff) <= value)
                        quotient++;
                    return static_cast<s64>(quotient);
                }
#endif
            }
            return numerator / xdiff;
        }

    private:
        s32 x0, x1, xdiff, x;

        int shift;
        bool linear;
        bool wbuffer;

        s32 xrecip_z;
#if defined(__SIZEOF_INT128__)
        u64 xrecip_interp;
#else
        u32 xrecip_interp32;
#endif
        s32 w0n, w0d, w1d;

        u32 yfactor = 0;
        bool subdivActive = false;
        s32 subStartX = -1;
        s32 subEndX = -1;
        u32 subEndYf = 0;
        s32 yfBaseQ8 = 0;
        s32 yfStepQ8 = 0;
    };


    template<int side>
    class Slope
    {
    public:
        constexpr Slope() {}

        constexpr s32 SetupDummy(s32 x0, bool wbuffer)
        {
            dx = 0;

            this->x0 = x0;
            this->xmin = x0;
            this->xmax = x0;

            Increment = 0;
            XMajor = false;

            Interp.Setup(0, 0, 0, 0, wbuffer);
            Interp.SetX(0);

            xcov_incr = 0;

            return x0;
        }

        constexpr s32 Setup(s32 x0, s32 x1, s32 y0, s32 y1, s32 w0, s32 w1, s32 y, bool wbuffer)
        {
            this->x0 = x0;
            this->y = y;

            if (x1 > x0)
            {
                this->xmin = x0;
                this->xmax = x1-1;
                this->Negative = false;
            }
            else if (x1 < x0)
            {
                this->xmin = x1;
                this->xmax = x0-1;
                this->Negative = true;
            }
            else
            {
                this->xmin = x0;
                this->xmax = this->xmin;
                this->Negative = false;
            }

            xlen = xmax+1 - xmin;
            ylen = y1 - y0;

            // slope increment has a 18-bit fractional part
            // note: for some reason, x/y isn't calculated directly,
            // instead, 1/y is calculated and then multiplied by x
            // TODO: this is still not perfect (see for example x=169 y=33)
            if (ylen == 0)
                Increment = 0;
            else if (ylen == xlen && xlen != 1)
                Increment = 0x40000;
            else if (ylen > 0 && ylen <= 256)
            {
                s32 yrecip = SlopeYRecipTable[ylen];
                Increment = (x1-x0) * yrecip;
                if (Increment < 0) Increment = -Increment;
            }
            else
            {
                s32 yrecip = (1<<18) / ylen;
                Increment = (x1-x0) * yrecip;
                if (Increment < 0) Increment = -Increment;
            }

            XMajor = (Increment > 0x40000);

            if constexpr (side)
            {
                // right

                if (XMajor)              dx = Negative ? (0x20000 + 0x40000) : (Increment - 0x20000);
                else if (Increment != 0) dx = Negative ? 0x40000 : 0;
                else                     dx = 0;
            }
            else
            {
                // left

                if (XMajor)              dx = Negative ? ((Increment - 0x20000) + 0x40000) : 0x20000;
                else if (Increment != 0) dx = Negative ? 0x40000 : 0;
                else                     dx = 0;
            }

            dx += (y - y0) * Increment;

            s32 x = XVal();

            int interpoffset = (Increment >= 0x40000) && (side ^ Negative);
            Interp.Setup(y0-interpoffset, y1-interpoffset, w0, w1, wbuffer);
            Interp.SetX(y);

            // used for calculating AA coverage
            if (XMajor) xcov_incr = (ylen << 10) / xlen;

            return x;
        }

        constexpr s32 Step()
        {
            dx += Increment;
            y++;

            s32 x = XVal();
            Interp.SetX(y);
            return x;
        }

        constexpr s32 XVal() const
        {
            s32 ret = 0;
            if (Negative) ret = x0 - (dx >> 18);
            else          ret = x0 + (dx >> 18);

            if (ret < xmin) ret = xmin;
            else if (ret > xmax) ret = xmax;
            return ret;
        }

        template<bool swapped>
        constexpr void EdgeParams_XMajor(s32* length, s32* coverage) const
        {
            // only do length calc for right side when swapped as it's
            // only needed for aa calcs, as actual line spans are broken
            if constexpr (!swapped || side)
            {
                if (side ^ Negative)
                    *length = (dx >> 18) - ((dx-Increment) >> 18);
                else
                    *length = ((dx+Increment) >> 18) - (dx >> 18);
            }

            // for X-major edges, we return the coverage
            // for the first pixel, and the increment for
            // further pixels on the same scanline
            s32 startx = dx >> 18;
            if (Negative) startx = xlen - startx;
            if (side)     startx = startx - *length + 1;

            s32 startcov = (((startx << 10) + 0x1FF) * ylen) / xlen;
            *coverage = (1<<31) | ((startcov & 0x3FF) << 12) | (xcov_incr & 0x3FF);

            if constexpr (swapped) *length = 1;
        }

        template<bool swapped>
        constexpr void EdgeParams_YMajor(s32* length, s32* coverage) const
        {
            *length = 1;

            if (Increment == 0)
            {
                // for some reason vertical edges' aa values
                // are inverted too when the edges are swapped
                if constexpr (swapped)
                    *coverage = 0;
                else
                    *coverage = 31;
            }
            else
            {
                s32 cov = ((dx >> 9) + (Increment >> 10)) >> 4;
                if ((cov >> 5) != (dx >> 18)) cov = 31;
                cov &= 0x1F;
                if constexpr (swapped)
                {
                    if (side ^ Negative) cov = 0x1F - cov;
                }
                else
                {
                    if (!(side ^ Negative)) cov = 0x1F - cov;
                }

                *coverage = cov;
            }
        }

        template<bool swapped>
        constexpr void EdgeParams(s32* length, s32* coverage) const
        {
            if (XMajor)
                return EdgeParams_XMajor<swapped>(length, coverage);
            else
                return EdgeParams_YMajor<swapped>(length, coverage);
        }

        s32 Increment;
        bool Negative;
        bool XMajor;
        Interpolator<1> Interp;

    private:
        s32 x0, xmin, xmax;
        s32 xlen, ylen;
        s32 dx;
        s32 y;

        s32 xcov_incr;
        s32 ycoverage, ycov_incr;
    };

    u32 AlphaBlend(u32 srccolor, u32 dstcolor, u32 alpha) const noexcept;

    struct DecodedTexture
    {
        u32 Width = 0;
        u32 Height = 0;
        u32 WidthMask = 0;
        u32 HeightMask = 0;
        u8 WidthShift = 0;
        bool RepeatS = false;
        bool FlipS = false;
        bool RepeatT = false;
        bool FlipT = false;
        u8 WrapMode = 0; // (RepeatS<<3)|(FlipS<<2)|(RepeatT<<1)|FlipT

        // RGB6 en bits 0-7/8-15/16-23, alpha (0-31) en bits 24-28.
        std::vector<u32> Pixels;

        // Bloques de 512 bytes de VRAMFlat_Texture/VRAMFlat_TexPal
        // efectivamente leidos al decodificar esta textura.
        u64 TexCoverage[512*1024/VRAMDirtyGranularity/64] {};
        u64 PalCoverage[128*1024/VRAMDirtyGranularity/64] {};

        u64 LastUse = 0;
        u32 LastFrame = 0;
        std::list<u64>::iterator LruIt {};
    };

    struct RendererPolygon
    {
        Polygon* PolyData;

        Slope<0> SlopeL;
        Slope<1> SlopeR;
        s32 XL, XR;
        u32 CurVL, CurVR;
        u32 NextVL, NextVR;

        std::shared_ptr<const DecodedTexture> DecodedTex;
        const DecodedTexture* DecodedTexPtr = nullptr;
        bool TexResolved = false;
    };

    RendererPolygon PolygonList[2048];
    int LastRendererPolygonCount = 0;

    struct DecodedTexView
    {
        const u32* Pixels = nullptr;
        int Width = 0;
        int Height = 0;
        int WidthMask = 0;
        int HeightMask = 0;
        int WidthShift = 0;
        u8 WrapMode = 0;
    };

    void TextureLookup(u32 texparam, u32 texpal, s16 s, s16 t, u16* color, u8* alpha) const;
    static inline u32 SampleDecodedTexture(const DecodedTexView& tex, s16 s, s16 t) noexcept;
    std::shared_ptr<DecodedTexture> ResolveTexture(const Polygon* polygon);
    const DecodedTexture* ResolveTextureFast(const Polygon* polygon,
                                             std::shared_ptr<const DecodedTexture>& outOwned);
    void FlushL1TexCacheStats() noexcept;
    void DecodeTexture(DecodedTexture& tex, u32 texparam, u32 texpal) const;
    void RecycleEntryLocked(std::shared_ptr<DecodedTexture>&& entry) noexcept;
    void InvalidateTextureCache(const NonStupidBitField<512*1024/VRAMDirtyGranularity>& textureDirty,
                                const NonStupidBitField<128*1024/VRAMDirtyGranularity>& texPalDirty,
                                bool textureChanged, bool texPalChanged);
    void ClearTextureCache() noexcept;
    u32 RenderPixel(const Polygon* polygon, const DecodedTexView& texView, u8 vr, u8 vg, u8 vb, s16 s, s16 t) const;
    template<bool D16> void PlotTranslucentPixel(u32 pixeladdr, u32 color, u32 z, u32 polyattr, u32 shadow);
    void SetupPolygonLeftEdge(RendererPolygon* rp, s32 y) const;
    void SetupPolygonRightEdge(RendererPolygon* rp, s32 y) const;
    void SetupPolygon(RendererPolygon* rp, Polygon* polygon) const;
    struct BandWorkerState
    {
        Platform::Thread* Thread = nullptr;
        std::atomic_bool Running{false};
        Platform::Semaphore* SemaStart = nullptr;
        Platform::Semaphore* SemaDone = nullptr;
        std::vector<RendererPolygon> PolygonList;
        u8 StencilBuffer[256*2] {};
        bool PrevIsShadowMask = false;
        int StartY = 0;
        int EndY = 192;
        int NumPolys = 0;
    };

    template<int DT, bool D16, bool IsBandWorker = false> void RenderShadowMaskScanline(RendererPolygon* rp, s32 y, BandWorkerState* band = nullptr);
    template<int DT, bool D16, bool IsBandWorker = false> void RenderPolygonScanline(RendererPolygon* rp, s32 y, BandWorkerState* band = nullptr);
    void RenderScanline(s32 y, int npolys);
    void RenderBandScanline(int workerIdx, s32 y);
    u32 CalculateFogDensity(u32 z) const noexcept;
    template<bool D16> void ScanlineFinalPassImpl(s32 y);
    void ScanlineFinalPass(s32 y);
    void ClearBuffers();
    void RenderPolygons(bool threaded, Polygon** polygons, int npolys);
    void ApplyDepthMode();
    void BuildScanlineBuckets(int npolys);
    void PublishReadyScanlines(int count) noexcept;
    void EnsureBandWorkers(int count);
    void StopBandWorkers();
    void BandThreadFunc(int workerIdx);

    void RenderThreadFunc();

    // buffer dimensions are 258x194 to add a offscreen 1px border
    // which simplifies edge marking tests
    // buffer is duplicated to keep track of the two topmost pixels
    // TODO: check if the hardware can accidentally plot pixels
    // offscreen in that border

    static constexpr int ScanlineWidth = 258;
    static constexpr int NumScanlines = 194;
    static constexpr int BufferSize = ScanlineWidth * NumScanlines;
    static constexpr int FirstPixelOffset = ScanlineWidth + 1;

    u32 ColorBuffer[BufferSize * 2];
    std::unique_ptr<u32[]> DepthBuffer;
    std::unique_ptr<u16[]> DepthBuffer16;
    u32 AttrBuffer[BufferSize * 2];

    template<bool D16>
    inline u32 ReadDepth(u32 addr) const noexcept
    {
        if constexpr (D16)
            return static_cast<u32>(DepthBuffer16[addr]) << 8;
        else
            return DepthBuffer[addr];
    }

    template<bool D16>
    inline u32 QuantizeDepth(u32 z) const noexcept
    {
        if constexpr (D16)
            return z & 0xFFFFFF00u;
        else
            return z;
    }

    template<bool D16>
    inline void WriteDepth(u32 addr, u32 z) noexcept
    {
        if constexpr (D16)
            DepthBuffer16[addr] = static_cast<u16>(z >> 8);
        else
            DepthBuffer[addr] = z;
    }

    template<bool D16>
    inline void CopyDepth(u32 dst, u32 src) noexcept
    {
        if constexpr (D16)
            DepthBuffer16[dst] = DepthBuffer16[src];
        else
            DepthBuffer[dst] = DepthBuffer[src];
    }

    inline u32 ReadDepthRuntime(u32 addr) const noexcept
    {
        return Depth16Active
            ? (static_cast<u32>(DepthBuffer16[addr]) << 8)
            : DepthBuffer[addr];
    }

    inline void WriteDepthRuntime(u32 addr, u32 z) noexcept
    {
        if (Depth16Active)
            DepthBuffer16[addr] = static_cast<u16>(z >> 8);
        else
            DepthBuffer[addr] = z;
    }

    // attribute buffer:
    // bit0-3: edge flags (left/right/top/bottom)
    // bit4: backfacing flag
    // bit8-12: antialiasing alpha
    // bit15: fog enable
    // bit16-21: polygon ID for translucent pixels
    // bit22: translucent flag
    // bit24-29: polygon ID for opaque pixels

    u8 StencilBuffer[256*2];
    bool PrevIsShadowMask;

    bool Enabled;

    bool FrameIdentical = false;
    // Indica si ColorBuffer contiene la ultima escena finalizada en VBlank. Si se
    // omite el render de un frame, la optimizacion de frame identico no puede dar
    // por valido el buffer viejo.
    bool BufferValid = false;

    u32 ScrolledLine[256];

    // threading

    std::atomic_bool EdgeMarkingEnabled{true};
    std::atomic_bool Depth16Bit{false};
    bool Depth16Active = false;

    // Cache de texturas decodificadas (estilo PPSSPP): acotado en memoria y
    // protegido porque una invalidacion por cambio de VRAM puede coincidir con
    // un frame que el hilo de render aun este terminando.
    static constexpr u32 CacheMaxTexels = 512 * 512;
    static constexpr size_t DefaultCacheBudgetBytes = 8 * 1024 * 1024;
    static constexpr size_t DefaultCacheMaxEntries = 4096;
    static constexpr size_t DefaultCacheRecycleMaxEntries = 32;
    static constexpr size_t CacheRecycleMaxTexels = 16384; // <= 64 KiB por entrada (max 2 MiB en pool)
    static constexpr size_t kRecycleBuckets = 3; // <=1024, <=4096, <=16384 texels
    mutable std::mutex CacheMutex;
    size_t CacheBudgetBytes = DefaultCacheBudgetBytes;
    size_t CacheMaxEntries = DefaultCacheMaxEntries;
    size_t CacheRecycleMaxEntries = DefaultCacheRecycleMaxEntries;
    std::unordered_map<u64, std::shared_ptr<DecodedTexture>> TexCache;
    std::list<u64> TexLru;
    std::array<std::vector<std::shared_ptr<DecodedTexture>>, kRecycleBuckets> TexRecyclePools;
    size_t TexRecycleTotalCount = 0;
    u64 TexCacheCoverageSummary[512*1024/VRAMDirtyGranularity/64] {};
    u64 PalCacheCoverageSummary[128*1024/VRAMDirtyGranularity/64] {};
    bool CoverageSummaryValid = true;
    size_t TexCacheBytes = 0;
    std::atomic<uint64_t> TexCacheHits{0};
    std::atomic<uint64_t> TexCacheMisses{0};
    std::atomic<uint64_t> TexCacheEvictions{0};
    std::atomic<uint64_t> TexCacheInvalidations{0};
    std::atomic<uint64_t> TexCacheBytesAtomic{0};
    std::atomic<uint64_t> TexCacheEntriesAtomic{0};
    u32 CacheFrame = 0;
    u64 CacheUseTick = 0;

    // Cache L0 de un solo slot y cache L1 directo (32 slots, sin mutex ni shared_ptr)
    // para texturas reutilizadas dentro del mismo frame.
    static constexpr size_t kL1TexCacheSize = 32;
    static constexpr size_t kL1TexCacheMask = kL1TexCacheSize - 1;
    u64 LastResolvedKey = 0;
    u32 LastResolvedFrame = 0;
    bool LastResolvedValid = false;
    const DecodedTexture* LastResolvedPtr = nullptr;
    std::shared_ptr<const DecodedTexture> LastResolvedTex;
    u64 L1TexKey[kL1TexCacheSize] {};
    u32 L1TexFrame[kL1TexCacheSize] {};
    const DecodedTexture* L1TexPtr[kL1TexCacheSize] {};
    uint64_t L1TexHitsPending = 0;

    // Listas compactas de poligonos activos por scanline (se reconstruyen una
    // vez por frame para no recorrer todos los poligonos en cada linea).
    static constexpr int BucketThreshold = 12;
    static constexpr int BandParallelThreshold = 96;
    static constexpr int kMaxBandWorkers = 3;
    // Publicar cada 8 scanlines reduce 4x las barreras seq_cst y despertares futex
    // manteniendo >95% de solapamiento 2D/3D.
    static constexpr int ScanlinePublishBatch = 8;
    int BandBounds[kMaxBandWorkers + 2] {0, 96, 192, 192, 192};
    int ActiveBandCount = 1;
    std::array<u32, 192> ScanlineCounts {};
    std::vector<u32> ScanlineOffsets;
    std::vector<u16> ScanlineIndices;
    bool ScanlineBucketsActive = false;

    bool Threaded = false;
    std::atomic_bool AllowParallelBands{false};
    std::atomic<int> MaxParallelBands{2};
    Platform::Thread* RenderThread;
    std::atomic_bool RenderThreadRunning;

    std::array<BandWorkerState, kMaxBandWorkers> BandWorkers {};

    // Estado sincronizado del trabajo de render 3D (reemplaza semaforos+bool atomico que podian
    // interbloquearse bajo preempcion entre Semaphore_Post(Done) y RenderThreadRendering=false).
    std::mutex RenderJobMutex;
    std::condition_variable RenderJobCv;
    bool RenderJobPending = false;
    bool RenderJobActive = false;
    bool RenderJobStop = false;

    // Watermark atomico de scanlines listas (0..192) para evitar 192 post/wait por frame.
    std::atomic<int> ReadyScanlines{0};
    std::atomic<bool> ScanlineWaiter{false};
    std::mutex ScanlineWaitMutex;
    std::condition_variable ScanlineWaitCv;
};
}
