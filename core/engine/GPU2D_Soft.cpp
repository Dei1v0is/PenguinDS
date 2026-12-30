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
*/

#include "GPU_Soft.h"
#include "GPU_ColorOp.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace melonDS
{

SoftRenderer2D::SoftRenderer2D(melonDS::GPU2D& gpu2D, SoftRenderer& parent)
    : Renderer2D(gpu2D), Parent(parent)
{
    // mosaic table is initialized at compile-time
}

SoftRenderer2D::~SoftRenderer2D()
{
}

void SoftRenderer2D::Reset()
{
    memset(BGOBJLine, 0, sizeof(BGOBJLine));
    memset(WindowMask, 0, sizeof(WindowMask));
    memset(OBJLine, 0, sizeof(OBJLine));
    memset(OBJWindow, 0, sizeof(OBJWindow));

    NumSprites = 0;
    OBJLineDirty = true;
    OBJWindowDirty = true;
}

u32 SoftRenderer2D::ColorComposite(int i, u32 val1, u32 val2) const
{
    u32 coloreffect = 0;
    u32 eva, evb;

    u32 flag1 = val1 >> 24;
    u32 flag2 = val2 >> 24;

    u32 blendCnt = GPU2D.BlendCnt;

    u32 target2;
    if      (flag2 & 0x80) target2 = 0x1000;
    else if (flag2 & 0x40) target2 = 0x0100;
    else                   target2 = flag2 << 8;

    if ((flag1 & 0x80) && (blendCnt & target2))
    {
        // sprite blending

        coloreffect = 1;

        if (flag1 & 0x40)
        {
            eva = flag1 & 0x1F;
            evb = 16 - eva;
        }
        else
        {
            eva = GPU2D.EVA;
            evb = GPU2D.EVB;
        }
    }
    else if ((flag1 & 0x40) && (blendCnt & target2))
    {
        // 3D layer blending

        coloreffect = 4;
    }
    else
    {
        if      (flag1 & 0x80) flag1 = 0x10;
        else if (flag1 & 0x40) flag1 = 0x01;

        if ((blendCnt & flag1) && (WindowMask[i] & 0x20))
        {
            coloreffect = (blendCnt >> 6) & 0x3;

            if (coloreffect == 1)
            {
                if (blendCnt & target2)
                {
                    eva = GPU2D.EVA;
                    evb = GPU2D.EVB;
                }
                else
                    coloreffect = 0;
            }
        }
    }

    switch (coloreffect)
    {
        case 0: return val1;
        case 1: return ColorBlend4(val1, val2, eva, evb);
        case 2: return ColorBrightnessUp(val1, GPU2D.EVY, 0x8);
        case 3: return ColorBrightnessDown(val1, GPU2D.EVY, 0x7);
        case 4: return ColorBlend5(val1, val2);
    }

    return val1;
}

void SoftRenderer2D::DrawScanline(u32 line)
{
    u32* dst = Parent.Output2D[GPU2D.Num];

    if (!GPU2D.Enabled)
    {
        // if this 2D unit is disabled in POWCNT, the output is a fixed color
        // (black for unit A, white for unit B)
        u32 fillcolor = (GPU2D.Num == 0) ? 0xFF000000 : 0xFF3F3F3F;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t fill = vdupq_n_u32(fillcolor);
        for (int i = 0; i < 256; i += 4)
            vst1q_u32(&dst[i], fill);
#else
        for (int i = 0; i < 256; i++)
            dst[i] = fillcolor;
#endif

        return;
    }

    if (GPU2D.ForcedBlank)
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t white = vdupq_n_u32(0xFF3F3F3Fu);
        for (int i = 0; i < 256; i += 4)
            vst1q_u32(&dst[i], white);
#else
        for (int i = 0; i < 256; i++)
            dst[i] = 0xFF3F3F3F;
#endif

        return;
    }

    if (GPU2D.Num == 0)
    {
        auto bgDirty = GPU.VRAMDirty_ABG.DeriveState(GPU.VRAMMap_ABG, GPU);
        GPU.MakeVRAMFlat_ABGCoherent(bgDirty);
        auto bgExtPalDirty = GPU.VRAMDirty_ABGExtPal.DeriveState(GPU.VRAMMap_ABGExtPal, GPU);
        GPU.MakeVRAMFlat_ABGExtPalCoherent(bgExtPalDirty);
        auto objExtPalDirty = GPU.VRAMDirty_AOBJExtPal.DeriveState(&GPU.VRAMMap_AOBJExtPal, GPU);
        GPU.MakeVRAMFlat_AOBJExtPalCoherent(objExtPalDirty);
    }
    else
    {
        auto bgDirty = GPU.VRAMDirty_BBG.DeriveState(GPU.VRAMMap_BBG, GPU);
        GPU.MakeVRAMFlat_BBGCoherent(bgDirty);
        auto bgExtPalDirty = GPU.VRAMDirty_BBGExtPal.DeriveState(GPU.VRAMMap_BBGExtPal, GPU);
        GPU.MakeVRAMFlat_BBGExtPalCoherent(bgExtPalDirty);
        auto objExtPalDirty = GPU.VRAMDirty_BOBJExtPal.DeriveState(&GPU.VRAMMap_BOBJExtPal, GPU);
        GPU.MakeVRAMFlat_BOBJExtPalCoherent(objExtPalDirty);
    }

    // render BG layers and sprites
    DrawScanline_BGOBJ(line, dst);
}

#define DoDrawBG(type, line, num) \
    do \
    { \
        if ((bgCnt[num] & (1<<6)) && (GPU2D.BGMosaicSize[0] > 0)) \
        { \
            DrawBG_##type<true>(line, num); \
        } \
        else \
        { \
            DrawBG_##type<false>(line, num); \
        } \
    } while (false)

#define DoDrawBG_Large(line) \
    do \
    { \
        if ((bgCnt[2] & (1<<6)) && (GPU2D.BGMosaicSize[0] > 0)) \
        { \
            DrawBG_Large<true>(line); \
        } \
        else \
        { \
            DrawBG_Large<false>(line); \
        } \
    } while (false)

template<u32 bgmode>
void SoftRenderer2D::DrawScanlineBGMode(u32 line)
{
    u32 dispCnt = GPU2D.DispCnt;
    u16* bgCnt = GPU2D.BGCnt;
    for (int i = 3; i >= 0; i--)
    {
        if ((bgCnt[3] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<3))
            {
                if (bgmode >= 3)
                    DoDrawBG(Extended, line, 3);
                else if (bgmode >= 1)
                    DoDrawBG(Affine, line, 3);
                else
                    DoDrawBG(Text, line, 3);
            }
        }
        if ((bgCnt[2] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<2))
            {
                if (bgmode == 5)
                    DoDrawBG(Extended, line, 2);
                else if (bgmode == 4 || bgmode == 2)
                    DoDrawBG(Affine, line, 2);
                else
                    DoDrawBG(Text, line, 2);
            }
        }
        if ((bgCnt[1] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<1))
            {
                DoDrawBG(Text, line, 1);
            }
        }
        if ((bgCnt[0] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<0))
            {
                if (!GPU2D.Num && (dispCnt & 0x8))
                    DrawBG_3D();
                else
                    DoDrawBG(Text, line, 0);
            }
        }
        if ((GPU2D.LayerEnable & (1<<4)) && NumSprites)
        {
            InterleaveSprites(i);
        }

    }
}

void SoftRenderer2D::DrawScanlineBGMode6(u32 line)
{
    u32 dispCnt = GPU2D.DispCnt;
    u16* bgCnt = GPU2D.BGCnt;
    for (int i = 3; i >= 0; i--)
    {
        if ((bgCnt[2] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<2))
            {
                DoDrawBG_Large(line);
            }
        }
        if ((bgCnt[0] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<0))
            {
                if ((!GPU2D.Num) && (dispCnt & 0x8))
                    DrawBG_3D();
            }
        }
        if ((GPU2D.LayerEnable & (1<<4)) && NumSprites)
        {
            InterleaveSprites(i);
        }
    }
}

void SoftRenderer2D::DrawScanlineBGMode7(u32 line)
{
    u32 dispCnt = GPU2D.DispCnt;
    u16* bgCnt = GPU2D.BGCnt;
    // mode 7 only has text-mode BG0 and BG1

    for (int i = 3; i >= 0; i--)
    {
        if ((bgCnt[1] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<1))
            {
                DoDrawBG(Text, line, 1);
            }
        }
        if ((bgCnt[0] & 0x3) == i)
        {
            if (GPU2D.LayerEnable & (1<<0))
            {
                if (!GPU2D.Num && (dispCnt & 0x8))
                    DrawBG_3D();
                else
                    DoDrawBG(Text, line, 0);
            }
        }
        if ((GPU2D.LayerEnable & (1<<4)) && NumSprites)
        {
            InterleaveSprites(i);
        }
    }
}

void SoftRenderer2D::DrawScanline_BGOBJ(u32 line, u32* dst)
{
    const u32 blendCnt = GPU2D.BlendCnt;
    const bool hasTarget2 = (blendCnt & 0x3F00u) != 0;
    NeedSecondLayer = hasTarget2;

    const u32 backdrop32 = GPU.PaletteRGB6[GPU2D.Num ? 512 : 0] | 0x20000000u;
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t bdVec = vdupq_n_u32(backdrop32);
        for (int i = 0; i < 256; i += 4)
            vst1q_u32(&BGOBJLine[i], bdVec);
        if (hasTarget2)
        {
            const uint32x4_t zeroVec = vdupq_n_u32(0u);
            for (int i = 256; i < 512; i += 4)
                vst1q_u32(&BGOBJLine[i], zeroVec);
        }
#else
        const u64 backdrop64 = static_cast<u64>(backdrop32) | (static_cast<u64>(backdrop32) << 32);
        for (int i = 0; i < 256; i+=2)
            *(u64*)&BGOBJLine[i] = backdrop64;
        if (hasTarget2)
        {
            for (int i = 256; i < 512; i+=2)
                *(u64*)&BGOBJLine[i] = 0;
        }
#endif
    }

    WindowChecksActive = (GPU2D.DispCnt & 0xE000) != 0;
    if (WindowChecksActive)
        GPU2D.CalculateWindowMask(WindowMask, OBJWindow);
    else
        memset(WindowMask, 0xFF, 256);

    ApplySpriteMosaicX();
    CurBGXMosaicTable = MosaicTable[GPU2D.BGMosaicSize[0]].data();

    switch (GPU2D.DispCnt & 0x7)
    {
        case 0: DrawScanlineBGMode<0>(line); break;
        case 1: DrawScanlineBGMode<1>(line); break;
        case 2: DrawScanlineBGMode<2>(line); break;
        case 3: DrawScanlineBGMode<3>(line); break;
        case 4: DrawScanlineBGMode<4>(line); break;
        case 5: DrawScanlineBGMode<5>(line); break;
        case 6: DrawScanlineBGMode6(line); break;
        case 7: DrawScanlineBGMode7(line); break;
    }

    // color special effects
    const u32 blendMode = (blendCnt >> 6) & 0x3u;
    const bool blendNoOp = (blendCnt == 0) ||
        (!hasTarget2 && (blendMode == 0 || blendMode == 1 ||
            ((blendMode == 2 || blendMode == 3) && GPU2D.EVY == 0)));
    if (blendNoOp)
    {
        // No blending/brightness effects can trigger on any pixel.
        memcpy(dst, BGOBJLine, 256 * sizeof(u32));
    }
    else
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        if (!hasTarget2 && (blendMode == 2 || blendMode == 3))
        {
            const u32 factor = GPU2D.EVY;
            const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
            const uint32x4_t vTarget1 = vdupq_n_u32(blendCnt & 0x3Fu);
            const uint32x4_t vBit80 = vdupq_n_u32(0x80u);
            const uint32x4_t vBit40 = vdupq_n_u32(0x40u);
            const uint32x4_t vBit10 = vdupq_n_u32(0x10u);
            const uint32x4_t vBit01 = vdupq_n_u32(0x01u);
            const uint32x4_t vBit20 = vdupq_n_u32(0x20u);
            if (factor >= 16)
            {
                const uint32x4_t solid = vdupq_n_u32(blendMode == 2 ? 0xFF3F3F3Fu : 0xFF000000u);
                for (int i = 0; i < 256; i += 4)
                {
                    const uint32x4_t v1 = vld1q_u32(&BGOBJLine[i]);
                    const uint32x4_t flag1 = vshrq_n_u32(v1, 24);
                    const uint32x4_t isSpr = vtstq_u32(flag1, vBit80);
                    const uint32x4_t is3d = vtstq_u32(flag1, vBit40);
                    const uint32x4_t mapped = vbslq_u32(isSpr, vBit10, vbslq_u32(is3d, vBit01, flag1));
                    const uint32x4_t hitTarget = vtstq_u32(mapped, vTarget1);
                    if (!WindowChecksActive)
                    {
                        vst1q_u32(&dst[i], vbslq_u32(hitTarget, solid, v1));
                    }
                    else
                    {
                        const uint32_t w4 = WindowMask[i] | (static_cast<uint32_t>(WindowMask[i + 1]) << 8)
                            | (static_cast<uint32_t>(WindowMask[i + 2]) << 16) | (static_cast<uint32_t>(WindowMask[i + 3]) << 24);
                        const uint32x4_t wvec = vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(w4)))));
                        vst1q_u32(&dst[i], vbslq_u32(vandq_u32(hitTarget, vtstq_u32(wvec, vBit20)), solid, v1));
                    }
                }
            }
            else
            {
                const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
                const uint32x4_t maskG = vdupq_n_u32(0x00003F00u);
                const uint32x4_t biasRB = vdupq_n_u32(blendMode == 2 ? 0x00080008u : 0x00070007u);
                const uint32x4_t biasG = vdupq_n_u32(blendMode == 2 ? 0x00000800u : 0x00000700u);
                for (int i = 0; i < 256; i += 4)
                {
                    const uint32x4_t v1 = vld1q_u32(&BGOBJLine[i]);
                    const uint32x4_t rb = vandq_u32(v1, maskRB);
                    const uint32x4_t g = vandq_u32(v1, maskG);
                    uint32x4_t eff;
                    if (blendMode == 2)
                    {
                        const uint32x4_t drb = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(vsubq_u32(maskRB, rb), factor), biasRB), 4), maskRB);
                        const uint32x4_t dg = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(vsubq_u32(maskG, g), factor), biasG), 4), maskG);
                        eff = vorrq_u32(vorrq_u32(vaddq_u32(rb, drb), vaddq_u32(g, dg)), alphaFF);
                    }
                    else
                    {
                        const uint32x4_t drb = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(rb, factor), biasRB), 4), maskRB);
                        const uint32x4_t dg = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(g, factor), biasG), 4), maskG);
                        eff = vorrq_u32(vorrq_u32(vsubq_u32(rb, drb), vsubq_u32(g, dg)), alphaFF);
                    }
                    const uint32x4_t flag1 = vshrq_n_u32(v1, 24);
                    const uint32x4_t isSpr = vtstq_u32(flag1, vBit80);
                    const uint32x4_t is3d = vtstq_u32(flag1, vBit40);
                    const uint32x4_t mapped = vbslq_u32(isSpr, vBit10, vbslq_u32(is3d, vBit01, flag1));
                    const uint32x4_t hitTarget = vtstq_u32(mapped, vTarget1);
                    if (!WindowChecksActive)
                    {
                        vst1q_u32(&dst[i], vbslq_u32(hitTarget, eff, v1));
                    }
                    else
                    {
                        const uint32_t w4 = WindowMask[i] | (static_cast<uint32_t>(WindowMask[i + 1]) << 8)
                            | (static_cast<uint32_t>(WindowMask[i + 2]) << 16) | (static_cast<uint32_t>(WindowMask[i + 3]) << 24);
                        const uint32x4_t wvec = vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(w4)))));
                        const uint32x4_t apply = vandq_u32(hitTarget, vtstq_u32(wvec, vBit20));
                        vst1q_u32(&dst[i], vbslq_u32(apply, eff, v1));
                    }
                }
            }
            return;
        }

        u32 activeTopMask = (blendCnt & 0x3Fu);
        if (hasTarget2 || (blendCnt & 0x11u) != 0)
            activeTopMask |= 0xC0u;
        const uint32x4_t activeFlag = vdupq_n_u32(activeTopMask << 24);
        for (int i = 0; i < 256; i += 8)
        {
            const uint32x4_t v0 = vld1q_u32(&BGOBJLine[i]);
            const uint32x4_t v1 = vld1q_u32(&BGOBJLine[i + 4]);
            const uint32x4_t hit = vandq_u32(vorrq_u32(v0, v1), activeFlag);
#if defined(__aarch64__)
            if (vmaxvq_u32(hit) == 0)
            {
                vst1q_u32(&dst[i], v0);
                vst1q_u32(&dst[i + 4], v1);
                continue;
            }
#else
            uint32x2_t pair = vorr_u32(vget_low_u32(hit), vget_high_u32(hit));
            pair = vpmax_u32(pair, pair);
            if (vget_lane_u32(pair, 0) == 0)
            {
                vst1q_u32(&dst[i], v0);
                vst1q_u32(&dst[i + 4], v1);
                continue;
            }
#endif
            for (int k = i; k < i + 8; ++k)
                dst[k] = ColorComposite(k, BGOBJLine[k], BGOBJLine[256 + k]);
        }
#else
        for (int i = 0; i < 256; i++)
        {
            u32 val1 = BGOBJLine[i];
            u32 val2 = BGOBJLine[256+i];

            dst[i] = ColorComposite(i, val1, val2);
        }
#endif
    }
}


void SoftRenderer2D::DrawPixel(u32* dst, u16 color, u32 flag)
{
    u8 r = (color & 0x001F) << 1;
    u8 g = ((color & 0x03E0) >> 4) | ((color & 0x8000) >> 15);
    u8 b = (color & 0x7C00) >> 9;

    *(dst+256) = *dst;
    *dst = r | (g << 8) | (b << 16) | flag;
}

void SoftRenderer2D::DrawBG_3D()
{
    const u32* src3d = Parent.Output3D;
    const bool needSecond = NeedSecondLayer;
    if (!WindowChecksActive)
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t alphaMask = vdupq_n_u32(0xFF000000u);
        const uint32x4_t flag3D = vdupq_n_u32(0x40000000u);
        for (int i = 0; i < 256; i += 4)
        {
            uint32x4_t c = vld1q_u32(&src3d[i]);
            uint32x4_t alpha = vandq_u32(c, alphaMask);
#if defined(__aarch64__)
            if (vmaxvq_u32(alpha) == 0)
                continue;
#else
            uint32x2_t pair = vorr_u32(vget_low_u32(alpha), vget_high_u32(alpha));
            pair = vpmax_u32(pair, pair);
            if (vget_lane_u32(pair, 0) == 0)
                continue;
#endif

            uint32x4_t nz = vtstq_u32(c, alphaMask);
            uint32x4_t bg = vld1q_u32(&BGOBJLine[i]);
            if (needSecond)
            {
                uint32x4_t oldBot = vld1q_u32(&BGOBJLine[i + 256]);
                vst1q_u32(&BGOBJLine[i + 256], vbslq_u32(nz, bg, oldBot));
            }
            vst1q_u32(&BGOBJLine[i], vbslq_u32(nz, vorrq_u32(c, flag3D), bg));
        }
        return;
#endif
        for (int i = 0; i < 256; i++)
        {
            u32 c = src3d[i];
            if ((c >> 24) == 0) continue;

            if (needSecond) BGOBJLine[i+256] = BGOBJLine[i];
            BGOBJLine[i] = c | 0x40000000;
        }
        return;
    }

    for (int i = 0; i < 256; i++)
    {
        u32 c = src3d[i];

        if ((c >> 24) == 0) continue;
        if (!(WindowMask[i] & 0x01)) continue;

        if (needSecond) BGOBJLine[i+256] = BGOBJLine[i];
        BGOBJLine[i] = c | 0x40000000;
    }
}

template<bool mosaic>
void SoftRenderer2D::DrawBG_Text(u32 line, u32 bgnum)
{
    if (WindowChecksActive)
    {
        if (NeedSecondLayer) DrawBG_TextImpl<mosaic, true, true>(line, bgnum);
        else                 DrawBG_TextImpl<mosaic, true, false>(line, bgnum);
    }
    else
    {
        if (NeedSecondLayer) DrawBG_TextImpl<mosaic, false, true>(line, bgnum);
        else                 DrawBG_TextImpl<mosaic, false, false>(line, bgnum);
    }
}

template<bool mosaic, bool windows, bool needSecond>
void SoftRenderer2D::DrawBG_TextImpl(u32 line, u32 bgnum)
{
    // workaround for backgrounds missing on aarch64 with lto build
    asm volatile ("" : : : "memory");

    u16 bgcnt = GPU2D.BGCnt[bgnum];

    u32 tilesetaddr, tilemapaddr;
    const u32* pal6;
    u32 extpal, extpalslot;

    u16 xoff = GPU2D.BGXPos[bgnum];
    u16 yoff = GPU2D.BGYPos[bgnum];

    if (bgcnt & (1<<6))
        yoff += GPU2D.BGMosaicLine;
    else
        yoff += line;

    u32 widexmask = (bgcnt & (1<<14)) ? 0x100 : 0;

    extpal = (GPU2D.DispCnt & (1<<30));
    if (extpal) extpalslot = ((bgnum<2) && (bgcnt&0x2000)) ? (2+bgnum) : bgnum;

    u8* bgvram;
    u32 bgvrammask;
    GPU2D.GetBGVRAM(bgvram, bgvrammask);
    if (GPU2D.Num)
    {
        tilesetaddr = ((bgcnt & 0x003C) << 12);
        tilemapaddr = ((bgcnt & 0x1F00) << 3);

        pal6 = &GPU.PaletteRGB6[512];
    }
    else
    {
        tilesetaddr = ((GPU2D.DispCnt & 0x07000000) >> 8) + ((bgcnt & 0x003C) << 12);
        tilemapaddr = ((GPU2D.DispCnt & 0x38000000) >> 11) + ((bgcnt & 0x1F00) << 3);

        pal6 = &GPU.PaletteRGB6[0];
    }

    // adjust Y position in tilemap
    if (bgcnt & (1<<15))
    {
        tilemapaddr += ((yoff & 0x1F8) << 3);
        if (bgcnt & (1<<14))
            tilemapaddr += ((yoff & 0x100) << 3);
    }
    else
        tilemapaddr += ((yoff & 0xF8) << 3);

    const u32 bgflag = 0x01000000u << bgnum;
    const u32 bgbit = 1u << bgnum;
    const u32 yrow = yoff & 0x7;

    if constexpr (!mosaic)
    {
        if (bgcnt & (1<<7))
        {
            // 256-color
            int i = 0;
            u32 xpos = xoff;
            while (i < 256)
            {
                u16 curtile = *(u16*)&bgvram[(tilemapaddr + ((xpos & 0xF8) >> 2) + ((xpos & widexmask) << 3)) & bgvrammask];
                u32 pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 6)
                                 + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 3);
                u32 count = 8 - (xpos & 7);
                if (count > (u32)(256 - i)) count = (u32)(256 - i);

                const u8* rowPtr = &bgvram[pixelsaddr & bgvrammask];
                if (count == 8)
                {
                    u64 rowWord;
                    memcpy(&rowWord, rowPtr, sizeof(rowWord));
                    if (rowWord == 0)
                    {
                        i += 8;
                        xpos += 8;
                        continue;
                    }

                    if constexpr (!windows)
                    {
                        const bool xflip = (curtile & (1<<10)) != 0;
                        u32* out = &BGOBJLine[i];
                        if (!extpal)
                        {
                            if (!xflip)
                            {
                                if (rowPtr[0]) DrawPixelPre<needSecond>(out + 0, pal6[rowPtr[0]], bgflag);
                                if (rowPtr[1]) DrawPixelPre<needSecond>(out + 1, pal6[rowPtr[1]], bgflag);
                                if (rowPtr[2]) DrawPixelPre<needSecond>(out + 2, pal6[rowPtr[2]], bgflag);
                                if (rowPtr[3]) DrawPixelPre<needSecond>(out + 3, pal6[rowPtr[3]], bgflag);
                                if (rowPtr[4]) DrawPixelPre<needSecond>(out + 4, pal6[rowPtr[4]], bgflag);
                                if (rowPtr[5]) DrawPixelPre<needSecond>(out + 5, pal6[rowPtr[5]], bgflag);
                                if (rowPtr[6]) DrawPixelPre<needSecond>(out + 6, pal6[rowPtr[6]], bgflag);
                                if (rowPtr[7]) DrawPixelPre<needSecond>(out + 7, pal6[rowPtr[7]], bgflag);
                            }
                            else
                            {
                                if (rowPtr[7]) DrawPixelPre<needSecond>(out + 0, pal6[rowPtr[7]], bgflag);
                                if (rowPtr[6]) DrawPixelPre<needSecond>(out + 1, pal6[rowPtr[6]], bgflag);
                                if (rowPtr[5]) DrawPixelPre<needSecond>(out + 2, pal6[rowPtr[5]], bgflag);
                                if (rowPtr[4]) DrawPixelPre<needSecond>(out + 3, pal6[rowPtr[4]], bgflag);
                                if (rowPtr[3]) DrawPixelPre<needSecond>(out + 4, pal6[rowPtr[3]], bgflag);
                                if (rowPtr[2]) DrawPixelPre<needSecond>(out + 5, pal6[rowPtr[2]], bgflag);
                                if (rowPtr[1]) DrawPixelPre<needSecond>(out + 6, pal6[rowPtr[1]], bgflag);
                                if (rowPtr[0]) DrawPixelPre<needSecond>(out + 7, pal6[rowPtr[0]], bgflag);
                            }
                            i += 8;
                            xpos += 8;
                            continue;
                        }
                    }
                }

                const bool xflip = (curtile & (1<<10)) != 0;
                if (!extpal)
                {
                    for (u32 k = 0; k < count; k++, i++, xpos++)
                    {
                        if constexpr (windows)
                        {
                            if (!(WindowMask[i] & bgbit)) continue;
                        }
                        u32 tilexoff = xflip ? (7 - (xpos & 7)) : (xpos & 7);
                        u8 color = rowPtr[tilexoff];
                        if (color)
                            DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
                    }
                }
                else
                {
                    u16* curpal = GPU2D.GetBGExtPal(extpalslot, curtile>>12);
                    for (u32 k = 0; k < count; k++, i++, xpos++)
                    {
                        if constexpr (windows)
                        {
                            if (!(WindowMask[i] & bgbit)) continue;
                        }
                        u32 tilexoff = xflip ? (7 - (xpos & 7)) : (xpos & 7);
                        u8 color = rowPtr[tilexoff];
                        if (color)
                            DrawPixel15<needSecond>(&BGOBJLine[i], curpal[color], bgflag);
                    }
                }
            }
        }
        else
        {
            // 16-color
            int i = 0;
            u32 xpos = xoff;
            while (i < 256)
            {
                u16 curtile = *(u16*)&bgvram[(tilemapaddr + ((xpos & 0xF8) >> 2) + ((xpos & widexmask) << 3)) & bgvrammask];
                const u32* curpal6 = pal6 + ((curtile & 0xF000) >> 8);
                u32 pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 5)
                                 + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 2);
                u32 count = 8 - (xpos & 7);
                if (count > (u32)(256 - i)) count = (u32)(256 - i);

                const u8* rowPtr = &bgvram[pixelsaddr & bgvrammask];
                if (count == 8)
                {
                    u32 rowWord;
                    memcpy(&rowWord, rowPtr, sizeof(rowWord));
                    if (rowWord == 0)
                    {
                        i += 8;
                        xpos += 8;
                        continue;
                    }

                    if constexpr (!windows)
                    {
                        u32* out = &BGOBJLine[i];
                        if (!(curtile & (1<<10)))
                        {
                            if (rowWord & 0x0000000Fu) DrawPixelPre<needSecond>(out + 0, curpal6[(rowWord      ) & 0xFu], bgflag);
                            if (rowWord & 0x000000F0u) DrawPixelPre<needSecond>(out + 1, curpal6[(rowWord >>  4) & 0xFu], bgflag);
                            if (rowWord & 0x00000F00u) DrawPixelPre<needSecond>(out + 2, curpal6[(rowWord >>  8) & 0xFu], bgflag);
                            if (rowWord & 0x0000F000u) DrawPixelPre<needSecond>(out + 3, curpal6[(rowWord >> 12) & 0xFu], bgflag);
                            if (rowWord & 0x000F0000u) DrawPixelPre<needSecond>(out + 4, curpal6[(rowWord >> 16) & 0xFu], bgflag);
                            if (rowWord & 0x00F00000u) DrawPixelPre<needSecond>(out + 5, curpal6[(rowWord >> 20) & 0xFu], bgflag);
                            if (rowWord & 0x0F000000u) DrawPixelPre<needSecond>(out + 6, curpal6[(rowWord >> 24) & 0xFu], bgflag);
                            if (rowWord & 0xF0000000u) DrawPixelPre<needSecond>(out + 7, curpal6[(rowWord >> 28)       ], bgflag);
                        }
                        else
                        {
                            if (rowWord & 0xF0000000u) DrawPixelPre<needSecond>(out + 0, curpal6[(rowWord >> 28)       ], bgflag);
                            if (rowWord & 0x0F000000u) DrawPixelPre<needSecond>(out + 1, curpal6[(rowWord >> 24) & 0xFu], bgflag);
                            if (rowWord & 0x00F00000u) DrawPixelPre<needSecond>(out + 2, curpal6[(rowWord >> 20) & 0xFu], bgflag);
                            if (rowWord & 0x000F0000u) DrawPixelPre<needSecond>(out + 3, curpal6[(rowWord >> 16) & 0xFu], bgflag);
                            if (rowWord & 0x0000F000u) DrawPixelPre<needSecond>(out + 4, curpal6[(rowWord >> 12) & 0xFu], bgflag);
                            if (rowWord & 0x00000F00u) DrawPixelPre<needSecond>(out + 5, curpal6[(rowWord >>  8) & 0xFu], bgflag);
                            if (rowWord & 0x000000F0u) DrawPixelPre<needSecond>(out + 6, curpal6[(rowWord >>  4) & 0xFu], bgflag);
                            if (rowWord & 0x0000000Fu) DrawPixelPre<needSecond>(out + 7, curpal6[(rowWord      ) & 0xFu], bgflag);
                        }
                        i += 8;
                        xpos += 8;
                        continue;
                    }
                }

                const bool xflip = (curtile & (1<<10)) != 0;
                for (u32 k = 0; k < count; k++, i++, xpos++)
                {
                    if constexpr (windows)
                    {
                        if (!(WindowMask[i] & bgbit)) continue;
                    }
                    u32 tilexoff = xflip ? (7 - (xpos & 7)) : (xpos & 7);
                    u8 color = rowPtr[tilexoff >> 1];
                    color = (tilexoff & 1) ? (color >> 4) : (color & 0x0F);
                    if (color)
                        DrawPixelPre<needSecond>(&BGOBJLine[i], curpal6[color], bgflag);
                }
            }
        }
    }
    else
    {
        u16 curtile = 0;
        u16* curpal = nullptr;
        const u32* curpal6 = nullptr;
        u32 pixelsaddr = 0;
        u8 color;
        u32 lastxpos = xoff;

        if (bgcnt & (1<<7))
        {
            // 256-color (mosaic)
            curtile = *(u16*)&bgvram[(tilemapaddr + ((xoff & 0xF8) >> 2) + ((xoff & widexmask) << 3)) & bgvrammask];
            if (extpal) curpal = GPU2D.GetBGExtPal(extpalslot, curtile>>12);
            else        curpal6 = pal6;
            pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 6)
                                     + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 3);

            for (int i = 0; i < 256; i++)
            {
                u32 xpos = xoff - CurBGXMosaicTable[i];

                if ((xpos >> 3) != (lastxpos >> 3))
                {
                    curtile = *(u16*)&bgvram[(tilemapaddr + ((xpos & 0xF8) >> 2) + ((xpos & widexmask) << 3)) & bgvrammask];
                    if (extpal) curpal = GPU2D.GetBGExtPal(extpalslot, curtile>>12);
                    else        curpal6 = pal6;
                    pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 6)
                                             + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 3);
                    lastxpos = xpos;
                }

                if (!windows || (WindowMask[i] & bgbit))
                {
                    u32 tilexoff = (curtile & (1<<10)) ? (7-(xpos&0x7)) : (xpos&0x7);
                    color = bgvram[(pixelsaddr + tilexoff) & bgvrammask];
                    if (color)
                    {
                        if (extpal) DrawPixel15<needSecond>(&BGOBJLine[i], curpal[color], bgflag);
                        else        DrawPixelPre<needSecond>(&BGOBJLine[i], curpal6[color], bgflag);
                    }
                }

                xoff++;
            }
        }
        else
        {
            // 16-color (mosaic)
            curtile = *(u16*)&bgvram[((tilemapaddr + ((xoff & 0xF8) >> 2) + ((xoff & widexmask) << 3))) & bgvrammask];
            curpal6 = pal6 + ((curtile & 0xF000) >> 8);
            pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 5)
                                     + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 2);

            for (int i = 0; i < 256; i++)
            {
                u32 xpos = xoff - CurBGXMosaicTable[i];

                if ((xpos >> 3) != (lastxpos >> 3))
                {
                    curtile = *(u16*)&bgvram[(tilemapaddr + ((xpos & 0xF8) >> 2) + ((xpos & widexmask) << 3)) & bgvrammask];
                    curpal6 = pal6 + ((curtile & 0xF000) >> 8);
                    pixelsaddr = tilesetaddr + ((curtile & 0x03FF) << 5)
                                             + (((curtile & (1<<11)) ? (7-yrow) : yrow) << 2);
                    lastxpos = xpos;
                }

                if (!windows || (WindowMask[i] & bgbit))
                {
                    u32 tilexoff = (curtile & (1<<10)) ? (7-(xpos&0x7)) : (xpos&0x7);
                    color = bgvram[(pixelsaddr + (tilexoff >> 1)) & bgvrammask];
                    color = (tilexoff & 1) ? (color >> 4) : (color & 0x0F);
                    if (color)
                        DrawPixelPre<needSecond>(&BGOBJLine[i], curpal6[color], bgflag);
                }

                xoff++;
            }
        }
    }
}

static inline bool ClipBGAxis(s64 pos, s64 step, s64 limit, s64& lo, s64& hi) noexcept
{
    if (step == 0)
        return pos >= 0 && pos < limit;
    if (step > 0)
    {
        if (pos >= limit) return false;
        if (pos < 0)
        {
            const s64 need = (-pos + step - 1) / step;
            if (need > lo) lo = need;
        }
        const s64 maxExcl = (limit - pos + step - 1) / step;
        if (maxExcl < hi) hi = maxExcl;
    }
    else
    {
        const s64 neg = -step;
        if (pos < 0) return false;
        if (pos >= limit)
        {
            const s64 need = (pos - (limit - 1) + neg - 1) / neg;
            if (need > lo) lo = need;
        }
        const s64 maxExcl = (pos / neg) + 1;
        if (maxExcl < hi) hi = maxExcl;
    }
    return lo < hi;
}

template<bool mosaic>
void SoftRenderer2D::DrawBG_Affine(u32 line, u32 bgnum)
{
    if (WindowChecksActive)
    {
        if (NeedSecondLayer) DrawBG_AffineImpl<mosaic, true, true>(line, bgnum);
        else                 DrawBG_AffineImpl<mosaic, true, false>(line, bgnum);
    }
    else
    {
        if (NeedSecondLayer) DrawBG_AffineImpl<mosaic, false, true>(line, bgnum);
        else                 DrawBG_AffineImpl<mosaic, false, false>(line, bgnum);
    }
}

template<bool mosaic, bool windows, bool needSecond>
void SoftRenderer2D::DrawBG_AffineImpl(u32 line, u32 bgnum)
{
    u16 bgcnt = GPU2D.BGCnt[bgnum];

    u32 tilesetaddr, tilemapaddr;
    const u32* pal6;

    u32 coordmask;
    u32 yshift;
    switch ((bgcnt >> 14) & 0x3)
    {
        case 0: coordmask = 0x07800; yshift = 7; break;
        case 1: coordmask = 0x0F800; yshift = 8; break;
        case 2: coordmask = 0x1F800; yshift = 9; break;
        case 3: coordmask = 0x3F800; yshift = 10; break;
    }

    const bool wrap = (bgcnt & (1<<13)) != 0;
    const u32 overflowmask = wrap ? 0u : ~(coordmask | 0x7FFu);

    s16 rotA = GPU2D.BGRotA[bgnum-2];
    s16 rotC = GPU2D.BGRotC[bgnum-2];

    s32 rotX = GPU2D.BGXRefInternal[bgnum-2];
    s32 rotY = GPU2D.BGYRefInternal[bgnum-2];

    u8* bgvram;
    u32 bgvrammask;
    GPU2D.GetBGVRAM(bgvram, bgvrammask);

    if (GPU2D.Num)
    {
        tilesetaddr = ((bgcnt & 0x003C) << 12);
        tilemapaddr = ((bgcnt & 0x1F00) << 3);

        pal6 = &GPU.PaletteRGB6[512];
    }
    else
    {
        tilesetaddr = ((GPU2D.DispCnt & 0x07000000) >> 8) + ((bgcnt & 0x003C) << 12);
        tilemapaddr = ((GPU2D.DispCnt & 0x38000000) >> 11) + ((bgcnt & 0x1F00) << 3);

        pal6 = &GPU.PaletteRGB6[0];
    }

    yshift -= 3;
    const u32 bgflag = 0x01000000u << bgnum;
    const u32 bgbit = 1u << bgnum;

    int iStart = 0;
    int iEnd = 256;
    if constexpr (!mosaic)
    {
        if (!wrap)
        {
            const s64 limit = static_cast<s64>(coordmask) + 0x800;
            s64 lo = 0, hi = 256;
            if (!ClipBGAxis(rotX, rotA, limit, lo, hi) || !ClipBGAxis(rotY, rotC, limit, lo, hi))
                return;
            iStart = static_cast<int>(lo);
            iEnd = static_cast<int>(hi);
            rotX += static_cast<s32>(lo * rotA);
            rotY += static_cast<s32>(lo * rotC);
        }

        if (rotC == 0)
        {
            const u32 tilemapRow = tilemapaddr + (((rotY & coordmask) >> 11) << yshift);
            const u32 tileyOff = ((rotY >> 8) & 0x7) << 3;
            for (int i = iStart; i < iEnd; i++, rotX += rotA)
            {
                if constexpr (windows)
                {
                    if (!(WindowMask[i] & bgbit)) continue;
                }
                const u32 curtile = bgvram[(tilemapRow + ((rotX & coordmask) >> 11)) & bgvrammask];
                const u32 tilexoff = (rotX >> 8) & 0x7;
                const u8 color = bgvram[(tilesetaddr + (curtile << 6) + tileyOff + tilexoff) & bgvrammask];
                if (color)
                    DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
            }
            return;
        }
    }

    for (int i = iStart; i < iEnd; i++, rotX += rotA, rotY += rotC)
    {
        if constexpr (windows)
        {
            if (!(WindowMask[i] & bgbit)) continue;
        }
        s32 finalX, finalY;
        if constexpr (mosaic)
        {
            int im = CurBGXMosaicTable[i];
            finalX = rotX - (im * rotA);
            finalY = rotY - (im * rotC);
            if (((finalX | finalY) & overflowmask))
                continue;
        }
        else
        {
            finalX = rotX;
            finalY = rotY;
        }

        u16 curtile = bgvram[(tilemapaddr + ((((finalY & coordmask) >> 11) << yshift) + ((finalX & coordmask) >> 11))) & bgvrammask];
        u32 tilexoff = (finalX >> 8) & 0x7;
        u32 tileyoff = (finalY >> 8) & 0x7;
        u8 color = bgvram[(tilesetaddr + (curtile << 6) + (tileyoff << 3) + tilexoff) & bgvrammask];

        if (color)
            DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
    }
}

template<bool mosaic>
void SoftRenderer2D::DrawBG_Extended(u32 line, u32 bgnum)
{
    if (WindowChecksActive)
    {
        if (NeedSecondLayer) DrawBG_ExtendedImpl<mosaic, true, true>(line, bgnum);
        else                 DrawBG_ExtendedImpl<mosaic, true, false>(line, bgnum);
    }
    else
    {
        if (NeedSecondLayer) DrawBG_ExtendedImpl<mosaic, false, true>(line, bgnum);
        else                 DrawBG_ExtendedImpl<mosaic, false, false>(line, bgnum);
    }
}

template<bool mosaic, bool windows, bool needSecond>
void SoftRenderer2D::DrawBG_ExtendedImpl(u32 line, u32 bgnum)
{
    u16 bgcnt = GPU2D.BGCnt[bgnum];

    u32 tilesetaddr, tilemapaddr;
    const u32* pal6;
    u32 extpal;

    u8* bgvram;
    u32 bgvrammask;
    GPU2D.GetBGVRAM(bgvram, bgvrammask);

    extpal = (GPU2D.DispCnt & (1<<30));

    s16 rotA = GPU2D.BGRotA[bgnum-2];
    s16 rotC = GPU2D.BGRotC[bgnum-2];

    s32 rotX = GPU2D.BGXRefInternal[bgnum-2];
    s32 rotY = GPU2D.BGYRefInternal[bgnum-2];

    const u32 bgflag = 0x01000000u << bgnum;
    const u32 bgbit = 1u << bgnum;

    if (bgcnt & (1<<7))
    {
        // bitmap modes
        u32 xmask, ymask;
        u32 yshift;
        switch ((bgcnt >> 14) & 0x3)
        {
            case 0: xmask = 0x07FFF; ymask = 0x07FFF; yshift = 7; break;
            case 1: xmask = 0x0FFFF; ymask = 0x0FFFF; yshift = 8; break;
            case 2: xmask = 0x1FFFF; ymask = 0x0FFFF; yshift = 9; break;
            case 3: xmask = 0x1FFFF; ymask = 0x1FFFF; yshift = 9; break;
        }

        const bool wrap = (bgcnt & (1<<13)) != 0;
        const u32 ofxmask = wrap ? 0u : ~xmask;
        const u32 ofymask = wrap ? 0u : ~ymask;

        tilemapaddr = ((bgcnt & 0x1F00) << 6);

        int iStart = 0;
        int iEnd = 256;
        if constexpr (!mosaic)
        {
            if (!wrap)
            {
                s64 lo = 0, hi = 256;
                if (!ClipBGAxis(rotX, rotA, static_cast<s64>(xmask) + 1, lo, hi)
                    || !ClipBGAxis(rotY, rotC, static_cast<s64>(ymask) + 1, lo, hi))
                    return;
                iStart = static_cast<int>(lo);
                iEnd = static_cast<int>(hi);
                rotX += static_cast<s32>(lo * rotA);
                rotY += static_cast<s32>(lo * rotC);
            }
        }

        if (bgcnt & (1<<2))
        {
            // direct color bitmap
            if constexpr (!mosaic)
            {
                if (rotC == 0)
                {
                    const u32 rowAddr = tilemapaddr + ((((rotY & ymask) >> 8) << yshift) << 1);
                    if (rotA == 0x100 && !wrap)
                    {
                        u32 px = (rowAddr + (((rotX & xmask) >> 8) << 1)) & bgvrammask;
                        for (int i = iStart; i < iEnd; i++, px = (px + 2) & bgvrammask)
                        {
                            if constexpr (windows)
                            {
                                if (!(WindowMask[i] & bgbit)) continue;
                            }
                            const u16 color = *(u16*)&bgvram[px];
                            if (color & 0x8000)
                                DrawPixel15<needSecond>(&BGOBJLine[i], color & 0x7FFF, bgflag);
                        }
                        return;
                    }
                    for (int i = iStart; i < iEnd; i++, rotX += rotA)
                    {
                        if constexpr (windows)
                        {
                            if (!(WindowMask[i] & bgbit)) continue;
                        }
                        const u16 color = *(u16*)&bgvram[(rowAddr + (((rotX & xmask) >> 8) << 1)) & bgvrammask];
                        if (color & 0x8000)
                            DrawPixel15<needSecond>(&BGOBJLine[i], color & 0x7FFF, bgflag);
                    }
                    return;
                }
            }

            for (int i = iStart; i < iEnd; i++, rotX += rotA, rotY += rotC)
            {
                if constexpr (windows)
                {
                    if (!(WindowMask[i] & bgbit)) continue;
                }
                s32 finalX, finalY;
                if constexpr (mosaic)
                {
                    int im = CurBGXMosaicTable[i];
                    finalX = rotX - (im * rotA);
                    finalY = rotY - (im * rotC);
                    if ((finalX & ofxmask) || (finalY & ofymask))
                        continue;
                }
                else
                {
                    finalX = rotX;
                    finalY = rotY;
                }

                u16 color = *(u16*)&bgvram[(tilemapaddr + (((((finalY & ymask) >> 8) << yshift) + ((finalX & xmask) >> 8)) << 1)) & bgvrammask];
                if (color & 0x8000)
                    DrawPixel15<needSecond>(&BGOBJLine[i], color & 0x7FFF, bgflag);
            }
        }
        else
        {
            // 256-color bitmap
            pal6 = GPU2D.Num ? &GPU.PaletteRGB6[512] : &GPU.PaletteRGB6[0];

            if constexpr (!mosaic)
            {
                if (rotC == 0)
                {
                    const u32 rowAddr = tilemapaddr + (((rotY & ymask) >> 8) << yshift);
                    if (rotA == 0x100 && !wrap)
                    {
                        u32 px = (rowAddr + ((rotX & xmask) >> 8)) & bgvrammask;
                        for (int i = iStart; i < iEnd; i++, px = (px + 1) & bgvrammask)
                        {
                            if constexpr (windows)
                            {
                                if (!(WindowMask[i] & bgbit)) continue;
                            }
                            const u8 color = bgvram[px];
                            if (color)
                                DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
                        }
                        return;
                    }
                    for (int i = iStart; i < iEnd; i++, rotX += rotA)
                    {
                        if constexpr (windows)
                        {
                            if (!(WindowMask[i] & bgbit)) continue;
                        }
                        const u8 color = bgvram[(rowAddr + ((rotX & xmask) >> 8)) & bgvrammask];
                        if (color)
                            DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
                    }
                    return;
                }
            }

            for (int i = iStart; i < iEnd; i++, rotX += rotA, rotY += rotC)
            {
                if constexpr (windows)
                {
                    if (!(WindowMask[i] & bgbit)) continue;
                }
                s32 finalX, finalY;
                if constexpr (mosaic)
                {
                    int im = CurBGXMosaicTable[i];
                    finalX = rotX - (im * rotA);
                    finalY = rotY - (im * rotC);
                    if ((finalX & ofxmask) || (finalY & ofymask))
                        continue;
                }
                else
                {
                    finalX = rotX;
                    finalY = rotY;
                }

                u8 color = bgvram[(tilemapaddr + (((finalY & ymask) >> 8) << yshift) + ((finalX & xmask) >> 8)) & bgvrammask];
                if (color)
                    DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
            }
        }
    }
    else
    {
        // mixed affine/text mode
        u32 coordmask;
        u32 yshift;
        switch ((bgcnt >> 14) & 0x3)
        {
            case 0: coordmask = 0x07800; yshift = 7; break;
            case 1: coordmask = 0x0F800; yshift = 8; break;
            case 2: coordmask = 0x1F800; yshift = 9; break;
            case 3: coordmask = 0x3F800; yshift = 10; break;
        }

        const bool wrap = (bgcnt & (1<<13)) != 0;
        const u32 overflowmask = wrap ? 0u : ~(coordmask | 0x7FFu);

        if (GPU2D.Num)
        {
            tilesetaddr = ((bgcnt & 0x003C) << 12);
            tilemapaddr = ((bgcnt & 0x1F00) << 3);

            pal6 = &GPU.PaletteRGB6[512];
        }
        else
        {
            tilesetaddr = ((GPU2D.DispCnt & 0x07000000) >> 8) + ((bgcnt & 0x003C) << 12);
            tilemapaddr = ((GPU2D.DispCnt & 0x38000000) >> 11) + ((bgcnt & 0x1F00) << 3);

            pal6 = &GPU.PaletteRGB6[0];
        }

        yshift -= 3;

        int iStart = 0;
        int iEnd = 256;
        if constexpr (!mosaic)
        {
            if (!wrap)
            {
                const s64 limit = static_cast<s64>(coordmask) + 0x800;
                s64 lo = 0, hi = 256;
                if (!ClipBGAxis(rotX, rotA, limit, lo, hi) || !ClipBGAxis(rotY, rotC, limit, lo, hi))
                    return;
                iStart = static_cast<int>(lo);
                iEnd = static_cast<int>(hi);
                rotX += static_cast<s32>(lo * rotA);
                rotY += static_cast<s32>(lo * rotC);
            }

            if (rotC == 0)
            {
                const u32 tilemapRow = tilemapaddr + ((((rotY & coordmask) >> 11) << yshift) << 1);
                const u32 baseTy = (rotY >> 8) & 0x7;

                // Fast unrolled tile-row path for unscaled, unrotated Mode 5 extended tilemaps (e.g. NSMB).
                if (rotA == 0x100)
                {
                    int i = iStart;
                    u32 pxPos = static_cast<u32>(rotX >> 8);
                    while (i < iEnd)
                    {
                        const u32 tileX = (pxPos << 8) & coordmask;
                        const u16 curtile = *(u16*)&bgvram[(tilemapRow + ((tileX >> 11) << 1)) & bgvrammask];
                        const u32 tileyoff = (curtile & (1<<11)) ? (7 - baseTy) : baseTy;
                        const u8* rowPtr = &bgvram[(tilesetaddr + ((curtile & 0x03FF) << 6) + (tileyoff << 3)) & bgvrammask];
                        u32 count = 8 - (pxPos & 7);
                        if (count > static_cast<u32>(iEnd - i)) count = static_cast<u32>(iEnd - i);

                        if (count == 8)
                        {
                            u64 rowWord;
                            memcpy(&rowWord, rowPtr, sizeof(rowWord));
                            if (rowWord == 0)
                            {
                                i += 8;
                                pxPos += 8;
                                continue;
                            }
                        }

                        const bool xflip = (curtile & (1<<10)) != 0;
                        if (extpal)
                        {
                            const u16* curpal = GPU2D.GetBGExtPal(bgnum, curtile >> 12);
                            if (count == 8 && !windows)
                            {
                                u32* out = &BGOBJLine[i];
                                if (!xflip)
                                {
                                    if (rowPtr[0]) DrawPixel15<needSecond>(out + 0, curpal[rowPtr[0]], bgflag);
                                    if (rowPtr[1]) DrawPixel15<needSecond>(out + 1, curpal[rowPtr[1]], bgflag);
                                    if (rowPtr[2]) DrawPixel15<needSecond>(out + 2, curpal[rowPtr[2]], bgflag);
                                    if (rowPtr[3]) DrawPixel15<needSecond>(out + 3, curpal[rowPtr[3]], bgflag);
                                    if (rowPtr[4]) DrawPixel15<needSecond>(out + 4, curpal[rowPtr[4]], bgflag);
                                    if (rowPtr[5]) DrawPixel15<needSecond>(out + 5, curpal[rowPtr[5]], bgflag);
                                    if (rowPtr[6]) DrawPixel15<needSecond>(out + 6, curpal[rowPtr[6]], bgflag);
                                    if (rowPtr[7]) DrawPixel15<needSecond>(out + 7, curpal[rowPtr[7]], bgflag);
                                }
                                else
                                {
                                    if (rowPtr[7]) DrawPixel15<needSecond>(out + 0, curpal[rowPtr[7]], bgflag);
                                    if (rowPtr[6]) DrawPixel15<needSecond>(out + 1, curpal[rowPtr[6]], bgflag);
                                    if (rowPtr[5]) DrawPixel15<needSecond>(out + 2, curpal[rowPtr[5]], bgflag);
                                    if (rowPtr[4]) DrawPixel15<needSecond>(out + 3, curpal[rowPtr[4]], bgflag);
                                    if (rowPtr[3]) DrawPixel15<needSecond>(out + 4, curpal[rowPtr[3]], bgflag);
                                    if (rowPtr[2]) DrawPixel15<needSecond>(out + 5, curpal[rowPtr[2]], bgflag);
                                    if (rowPtr[1]) DrawPixel15<needSecond>(out + 6, curpal[rowPtr[1]], bgflag);
                                    if (rowPtr[0]) DrawPixel15<needSecond>(out + 7, curpal[rowPtr[0]], bgflag);
                                }
                                i += 8;
                                pxPos += 8;
                                continue;
                            }
                            for (u32 k = 0; k < count; k++, i++, pxPos++)
                            {
                                if constexpr (windows)
                                {
                                    if (!(WindowMask[i] & bgbit)) continue;
                                }
                                const u32 tx = xflip ? (7 - (pxPos & 7)) : (pxPos & 7);
                                const u8 color = rowPtr[tx];
                                if (color) DrawPixel15<needSecond>(&BGOBJLine[i], curpal[color], bgflag);
                            }
                        }
                        else
                        {
                            if (count == 8 && !windows)
                            {
                                u32* out = &BGOBJLine[i];
                                if (!xflip)
                                {
                                    if (rowPtr[0]) DrawPixelPre<needSecond>(out + 0, pal6[rowPtr[0]], bgflag);
                                    if (rowPtr[1]) DrawPixelPre<needSecond>(out + 1, pal6[rowPtr[1]], bgflag);
                                    if (rowPtr[2]) DrawPixelPre<needSecond>(out + 2, pal6[rowPtr[2]], bgflag);
                                    if (rowPtr[3]) DrawPixelPre<needSecond>(out + 3, pal6[rowPtr[3]], bgflag);
                                    if (rowPtr[4]) DrawPixelPre<needSecond>(out + 4, pal6[rowPtr[4]], bgflag);
                                    if (rowPtr[5]) DrawPixelPre<needSecond>(out + 5, pal6[rowPtr[5]], bgflag);
                                    if (rowPtr[6]) DrawPixelPre<needSecond>(out + 6, pal6[rowPtr[6]], bgflag);
                                    if (rowPtr[7]) DrawPixelPre<needSecond>(out + 7, pal6[rowPtr[7]], bgflag);
                                }
                                else
                                {
                                    if (rowPtr[7]) DrawPixelPre<needSecond>(out + 0, pal6[rowPtr[7]], bgflag);
                                    if (rowPtr[6]) DrawPixelPre<needSecond>(out + 1, pal6[rowPtr[6]], bgflag);
                                    if (rowPtr[5]) DrawPixelPre<needSecond>(out + 2, pal6[rowPtr[5]], bgflag);
                                    if (rowPtr[4]) DrawPixelPre<needSecond>(out + 3, pal6[rowPtr[4]], bgflag);
                                    if (rowPtr[3]) DrawPixelPre<needSecond>(out + 4, pal6[rowPtr[3]], bgflag);
                                    if (rowPtr[2]) DrawPixelPre<needSecond>(out + 5, pal6[rowPtr[2]], bgflag);
                                    if (rowPtr[1]) DrawPixelPre<needSecond>(out + 6, pal6[rowPtr[1]], bgflag);
                                    if (rowPtr[0]) DrawPixelPre<needSecond>(out + 7, pal6[rowPtr[0]], bgflag);
                                }
                                i += 8;
                                pxPos += 8;
                                continue;
                            }
                            for (u32 k = 0; k < count; k++, i++, pxPos++)
                            {
                                if constexpr (windows)
                                {
                                    if (!(WindowMask[i] & bgbit)) continue;
                                }
                                const u32 tx = xflip ? (7 - (pxPos & 7)) : (pxPos & 7);
                                const u8 color = rowPtr[tx];
                                if (color) DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
                            }
                        }
                    }
                    return;
                }

                if (!extpal)
                {
                    u32 lastTileX = ~0u;
                    const u8* rowPtr = nullptr;
                    bool xflip = false;
                    for (int i = iStart; i < iEnd; i++, rotX += rotA)
                    {
                        if constexpr (windows)
                        {
                            if (!(WindowMask[i] & bgbit)) continue;
                        }
                        const u32 tileX = (rotX & coordmask) >> 11;
                        if (tileX != lastTileX)
                        {
                            lastTileX = tileX;
                            const u16 curtile = *(u16*)&bgvram[(tilemapRow + (tileX << 1)) & bgvrammask];
                            xflip = (curtile & (1<<10)) != 0;
                            const u32 tileyoff = (curtile & (1<<11)) ? (7 - baseTy) : baseTy;
                            rowPtr = &bgvram[(tilesetaddr + ((curtile & 0x03FF) << 6) + (tileyoff << 3)) & bgvrammask];
                        }
                        const u32 tilexoff = xflip ? (7 - ((rotX >> 8) & 0x7)) : ((rotX >> 8) & 0x7);
                        const u8 color = rowPtr[tilexoff];
                        if (color)
                            DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
                    }
                    return;
                }
            }
        }

        // General rotated/scaled mixed affine/text mode with per-tile cache & hoisted extpal check.
        u32 lastTileIdx = ~0u;
        const u8* tileBase = nullptr;
        const u16* curpal = nullptr;
        bool xflip = false;
        bool yflip = false;

        if (!extpal)
        {
            for (int i = iStart; i < iEnd; i++, rotX += rotA, rotY += rotC)
            {
                if constexpr (windows)
                {
                    if (!(WindowMask[i] & bgbit)) continue;
                }
                s32 finalX, finalY;
                if constexpr (mosaic)
                {
                    int im = CurBGXMosaicTable[i];
                    finalX = rotX - (im * rotA);
                    finalY = rotY - (im * rotC);
                    if (((finalX | finalY) & overflowmask))
                        continue;
                }
                else
                {
                    finalX = rotX;
                    finalY = rotY;
                }

                const u32 tileIdx = (((finalY & coordmask) >> 11) << yshift) + ((finalX & coordmask) >> 11);
                if (tileIdx != lastTileIdx)
                {
                    lastTileIdx = tileIdx;
                    const u16 curtile = *(u16*)&bgvram[(tilemapaddr + (tileIdx << 1)) & bgvrammask];
                    xflip = (curtile & (1<<10)) != 0;
                    yflip = (curtile & (1<<11)) != 0;
                    tileBase = &bgvram[(tilesetaddr + ((curtile & 0x03FF) << 6)) & bgvrammask];
                }
                u32 tilexoff = (finalX >> 8) & 0x7;
                u32 tileyoff = (finalY >> 8) & 0x7;
                if (xflip) tilexoff = 7 - tilexoff;
                if (yflip) tileyoff = 7 - tileyoff;

                const u8 color = tileBase[(tileyoff << 3) + tilexoff];
                if (color)
                    DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[color], bgflag);
            }
        }
        else
        {
            for (int i = iStart; i < iEnd; i++, rotX += rotA, rotY += rotC)
            {
                if constexpr (windows)
                {
                    if (!(WindowMask[i] & bgbit)) continue;
                }
                s32 finalX, finalY;
                if constexpr (mosaic)
                {
                    int im = CurBGXMosaicTable[i];
                    finalX = rotX - (im * rotA);
                    finalY = rotY - (im * rotC);
                    if (((finalX | finalY) & overflowmask))
                        continue;
                }
                else
                {
                    finalX = rotX;
                    finalY = rotY;
                }

                const u32 tileIdx = (((finalY & coordmask) >> 11) << yshift) + ((finalX & coordmask) >> 11);
                if (tileIdx != lastTileIdx)
                {
                    lastTileIdx = tileIdx;
                    const u16 curtile = *(u16*)&bgvram[(tilemapaddr + (tileIdx << 1)) & bgvrammask];
                    xflip = (curtile & (1<<10)) != 0;
                    yflip = (curtile & (1<<11)) != 0;
                    tileBase = &bgvram[(tilesetaddr + ((curtile & 0x03FF) << 6)) & bgvrammask];
                    curpal = GPU2D.GetBGExtPal(bgnum, curtile >> 12);
                }
                u32 tilexoff = (finalX >> 8) & 0x7;
                u32 tileyoff = (finalY >> 8) & 0x7;
                if (xflip) tilexoff = 7 - tilexoff;
                if (yflip) tileyoff = 7 - tileyoff;

                const u8 color = tileBase[(tileyoff << 3) + tilexoff];
                if (color)
                    DrawPixel15<needSecond>(&BGOBJLine[i], curpal[color], bgflag);
            }
        }
    }
}

template<bool mosaic>
void SoftRenderer2D::DrawBG_Large(u32 line) // BG is always BG2
{
    u16 bgcnt = GPU2D.BGCnt[2];

    u16* pal;

    // large BG sizes:
    // 0: 512x1024
    // 1: 1024x512
    // 2: 512x256
    // 3: 512x512
    u32 xmask, ymask;
    u32 yshift;
    switch ((bgcnt >> 14) & 0x3)
    {
        case 0: xmask = 0x1FFFF; ymask = 0x3FFFF; yshift = 9; break;
        case 1: xmask = 0x3FFFF; ymask = 0x1FFFF; yshift = 10; break;
        case 2: xmask = 0x1FFFF; ymask = 0x0FFFF; yshift = 9; break;
        case 3: xmask = 0x1FFFF; ymask = 0x1FFFF; yshift = 9; break;
    }

    u32 ofxmask, ofymask;
    if (bgcnt & (1<<13))
    {
        ofxmask = 0;
        ofymask = 0;
    }
    else
    {
        ofxmask = ~xmask;
        ofymask = ~ymask;
    }

    s16 rotA = GPU2D.BGRotA[0];
    s16 rotC = GPU2D.BGRotC[0];

    s32 rotX = GPU2D.BGXRefInternal[0];
    s32 rotY = GPU2D.BGYRefInternal[0];

    u8* bgvram;
    u32 bgvrammask;
    GPU2D.GetBGVRAM(bgvram, bgvrammask);

    // 256-color bitmap

    if (GPU2D.Num) pal = (u16*)&GPU.Palette[0x400];
    else           pal = (u16*)&GPU.Palette[0];

    u8 color;

    if (WindowChecksActive)
    {
        for (int i = 0; i < 256; i++)
        {
            if (WindowMask[i] & (1<<2))
            {
                s32 finalX, finalY;
                if constexpr (mosaic)
                {
                    int im = CurBGXMosaicTable[i];
                    finalX = rotX - (im * rotA);
                    finalY = rotY - (im * rotC);
                }
                else
                {
                    finalX = rotX;
                    finalY = rotY;
                }

                if (!(finalX & ofxmask) && !(finalY & ofymask))
                {
                    color = bgvram[((((finalY & ymask) >> 8) << yshift) + ((finalX & xmask) >> 8)) & bgvrammask];

                    if (color)
                        DrawPixel(&BGOBJLine[i], pal[color], 0x01000000<<2);
                }
            }

            rotX += rotA;
            rotY += rotC;
        }
    }
    else
    {
        for (int i = 0; i < 256; i++)
        {
            s32 finalX, finalY;
            if constexpr (mosaic)
            {
                int im = CurBGXMosaicTable[i];
                finalX = rotX - (im * rotA);
                finalY = rotY - (im * rotC);
            }
            else
            {
                finalX = rotX;
                finalY = rotY;
            }

            if (!(finalX & ofxmask) && !(finalY & ofymask))
            {
                color = bgvram[((((finalY & ymask) >> 8) << yshift) + ((finalX & xmask) >> 8)) & bgvrammask];

                if (color)
                    DrawPixel(&BGOBJLine[i], pal[color], 0x01000000<<2);
            }

            rotX += rotA;
            rotY += rotC;
        }
    }
}


void SoftRenderer2D::ApplySpriteMosaicX()
{
    /*
     * apply X mosaic if needed
     * X mosaic for sprites is applied after all sprites are rendered
     *
     * rules:
     * pixels are processed from left to right
     * current pixel value is latched if:
     * - the X mosaic counter is 0
     * - the current pixel doesn't receive sprite mosaic
     * - the current pixel receives sprite mosaic and the previous one didn't, or vice versa
     * - the current BG-relative priority value is lower than the previous one
     */

    u8 mosw = GPU2D.OBJMosaicSize[0];
    if (mosw == 0) return;

    u8 mosx = 0;
    u32 latchcolor;
    for (int i = 0; i < 256; i++)
    {
        u32 curcolor = OBJLine[i];
        bool latch = false;

        if (mosx == 0)
            latch = true;
        else if (!(curcolor & OBJ_Mosaic))
            latch = true;
        else if (!(latchcolor & OBJ_Mosaic))
            latch = true;
        else if ((curcolor & OBJ_BGPrioMask) < (latchcolor & OBJ_BGPrioMask))
            latch = true;

        if (latch)
            latchcolor = curcolor;

        OBJLine[i] = latchcolor;

        if (mosx == mosw)
            mosx = 0;
        else
            mosx++;
    }
}

template<bool windows, bool needSecond>
void SoftRenderer2D::InterleaveSpritesImpl(u32 prio)
{
    u32 attrmask = (prio << 16) | OBJ_IsOpaque;
    const u32* pal6 = &GPU.PaletteRGB6[GPU2D.Num ? 768 : 256];
    u16* extpal = GPU2D.GetOBJExtPal();
    const u32 start = SpriteMinX[prio];
    const u32 end = SpriteMaxX[prio];

    for (u32 i = start; i <= end; i++)
    {
        const u32 pixel = OBJLine[i];
        if ((pixel & OBJ_OpaPrioMask) != attrmask)
            continue;
        if constexpr (windows)
        {
            if (!(WindowMask[i] & 0x10))
                continue;
        }

        if (pixel & OBJ_DirectColor)
            DrawPixel15<needSecond>(&BGOBJLine[i], static_cast<u16>(pixel & 0x7FFF), pixel & 0xFF000000);
        else if (pixel & OBJ_StandardPal)
            DrawPixelPre<needSecond>(&BGOBJLine[i], pal6[pixel & 0xFF], pixel & 0xFF000000);
        else
            DrawPixel15<needSecond>(&BGOBJLine[i], extpal[pixel & 0xFFF], pixel & 0xFF000000);
    }
}

void SoftRenderer2D::InterleaveSprites(u32 prio)
{
    if (!(SpritePrioMask & (1u << prio)))
        return;

    if (WindowChecksActive)
    {
        if (NeedSecondLayer) InterleaveSpritesImpl<true, true>(prio);
        else                 InterleaveSpritesImpl<true, false>(prio);
    }
    else
    {
        if (NeedSecondLayer) InterleaveSpritesImpl<false, true>(prio);
        else                 InterleaveSpritesImpl<false, false>(prio);
    }
}

#define DoDrawSprite(type, ...) \
    do \
    { \
        if (iswin) \
        { \
            DrawSprite_##type<true>(__VA_ARGS__); \
        } \
        else \
        { \
            DrawSprite_##type<false>(__VA_ARGS__); \
        } \
    } while (0)

void SoftRenderer2D::DrawSprites(u32 line)
{
    // the OBJ buffers don't get updated at all if the 2D engine is disabled
    if (!GPU2D.Enabled)
        return;

    if (GPU2D.Num == 0)
    {
        auto objDirty = GPU.VRAMDirty_AOBJ.DeriveState(GPU.VRAMMap_AOBJ, GPU);
        GPU.MakeVRAMFlat_AOBJCoherent(objDirty);
    }
    else
    {
        auto objDirty = GPU.VRAMDirty_BOBJ.DeriveState(GPU.VRAMMap_BOBJ, GPU);
        GPU.MakeVRAMFlat_BOBJCoherent(objDirty);
    }

    NumSprites = 0;
    SpritePrioMask = 0;
    for (int p = 0; p < 4; p++)
    {
        SpriteMinX[p] = 256;
        SpriteMaxX[p] = 0;
    }
    if (OBJLineDirty)
    {
        memset(OBJLine, 0, sizeof(OBJLine));
        OBJLineDirty = false;
    }
    if (OBJWindowDirty)
    {
        memset(OBJWindow, 0, sizeof(OBJWindow));
        OBJWindowDirty = false;
    }

    if (!GPU2D.OBJEnable)
        return;

    u16* oam = (u16*)&GPU.OAM[GPU2D.Num ? 0x400 : 0];

    const s32 spritewidth[16] =
    {
        8, 16, 8, 8,
        16, 32, 8, 8,
        32, 32, 16, 8,
        64, 64, 32, 8
    };
    const s32 spriteheight[16] =
    {
        8, 8, 16, 8,
        16, 8, 32, 8,
        32, 16, 32, 8,
        64, 32, 64, 8
    };

    for (int sprnum = 0; sprnum < 128; sprnum++)
    {
        u16* attrib = &oam[sprnum*4];

        u16 sprtype = (attrib[0] >> 8) & 0x3;
        if (sprtype == 2) // disabled
            continue;

        bool iswin = (((attrib[0] >> 10) & 0x3) == 2);

        u32 sizeparam = (attrib[0] >> 14) | ((attrib[1] & 0xC000) >> 12);
        s32 width = spritewidth[sizeparam];
        s32 height = spriteheight[sizeparam];
        s32 boundwidth = width;
        s32 boundheight = height;

        if (sprtype == 3) // double-size rotscale sprite
        {
            boundwidth <<= 1;
            boundheight <<= 1;
        }

        // TODO checkme (128-tall sprite overflow thing)
        s32 ypos = attrib[0] & 0xFF;
        if (((line - ypos) & 0xFF) >= boundheight)
            continue;

        s32 xpos = (s32)(attrib[1] << 23) >> 23;
        if (xpos <= -boundwidth)
            continue;

        if ((attrib[0] & (1<<12)) && (!iswin))
        {
            // adjust Y position for sprite mosaic
            // (sprite mosaic does not apply to OBJ-window sprites)
            // a ypos greater than the sprite height means we underflowed, due to OBJMosaicLine being
            // latched before the sprite's top, so we clamp it to 0
            ypos = (GPU2D.OBJMosaicLine - ypos) & 0xFF;
            if (ypos >= boundheight) ypos = 0;
        }
        else
            ypos = (line - ypos) & 0xFF;

        if (iswin)
            OBJWindowDirty = true;
        else
            OBJLineDirty = true;

        if (sprtype & 1)
            DoDrawSprite(Rotscale, sprnum, boundwidth, boundheight, width, height, xpos, ypos);
        else
            DoDrawSprite(Normal, sprnum, width, height, xpos, ypos);

        NumSprites++;
    }

    // El mosaico horizontal puede propagar pixeles opacos hacia la derecha hasta OBJMosaicSize[0].
    const u8 mosw = GPU2D.OBJMosaicSize[0];
    if (mosw > 0 && SpritePrioMask)
    {
        for (int p = 0; p < 4; p++)
        {
            if (SpritePrioMask & (1u << p))
            {
                const u32 expanded = static_cast<u32>(SpriteMaxX[p]) + mosw;
                SpriteMaxX[p] = expanded > 255u ? 255u : static_cast<u16>(expanded);
            }
        }
    }
}

template<bool window>
void SoftRenderer2D::DrawSpritePixel(int color, u32 pixelattr, s32 xpos)
{
    if constexpr (window)
    {
        if (color != -1)
            OBJWindow[xpos] = 1;
    }
    else
    {
        u32 oldpixel = OBJLine[xpos];
        bool oldisopaque = !!(oldpixel & OBJ_IsOpaque);
        bool newisopaque = (color != -1);
        bool priocheck = (pixelattr & OBJ_BGPrioMask) < (oldpixel & OBJ_BGPrioMask);

        if (newisopaque && (!oldisopaque || priocheck))
        {
            OBJLine[xpos] = color | pixelattr;
            const u32 prio = (pixelattr >> 16) & 0x3;
            const u8 bit = static_cast<u8>(1u << prio);
            if (!(SpritePrioMask & bit))
            {
                SpritePrioMask |= bit;
                SpriteMinX[prio] = static_cast<u16>(xpos);
                SpriteMaxX[prio] = static_cast<u16>(xpos);
            }
            else
            {
                if (static_cast<u16>(xpos) < SpriteMinX[prio]) SpriteMinX[prio] = static_cast<u16>(xpos);
                if (static_cast<u16>(xpos) > SpriteMaxX[prio]) SpriteMaxX[prio] = static_cast<u16>(xpos);
            }
        }
        else if (!newisopaque && !oldisopaque)
        {
            OBJLine[xpos] &= ~(OBJ_Mosaic | OBJ_BGPrioMask);
            OBJLine[xpos] |= (pixelattr & (OBJ_IsSprite | OBJ_Mosaic | OBJ_BGPrioMask));
        }
    }
}

template<bool window>
void SoftRenderer2D::DrawSprite_Rotscale(u32 num, u32 boundwidth, u32 boundheight, u32 width, u32 height, s32 xpos, s32 ypos)
{
    u16* oam = (u16*)&GPU.OAM[GPU2D.Num ? 0x400 : 0];
    u16* attrib = &oam[num * 4];
    u16* rotparams = &oam[(((attrib[1] >> 9) & 0x1F) * 16) + 3];

    u32 pixelattr = ((attrib[2] & 0x0C00) << 6) | OBJ_IsSprite | OBJ_IsOpaque;
    u32 tilenum = attrib[2] & 0x03FF;
    u32 spritemode = window ? 0 : ((attrib[0] >> 10) & 0x3);

    u32 ytilefactor;

    u8* objvram;
    u32 objvrammask;
    GPU2D.GetOBJVRAM(objvram, objvrammask);

    s32 centerX = boundwidth >> 1;
    s32 centerY = boundheight >> 1;

    if ((attrib[0] & (1<<12)) && !window)
    {
        // apply Y mosaic
        pixelattr |= OBJ_Mosaic;
    }

    u32 xoff;
    if (xpos >= 0)
    {
        xoff = 0;
        if ((xpos+boundwidth) > 256)
            boundwidth = 256-xpos;
    }
    else
    {
        xoff = -xpos;
        xpos = 0;
    }

    s16 rotA = (s16)rotparams[0];
    s16 rotB = (s16)rotparams[4];
    s16 rotC = (s16)rotparams[8];
    s16 rotD = (s16)rotparams[12];

    s32 rotX = ((xoff-centerX) * rotA) + ((ypos-centerY) * rotB) + (width << 7);
    s32 rotY = ((xoff-centerX) * rotC) + ((ypos-centerY) * rotD) + (height << 7);

    width <<= 8;
    height <<= 8;

    // Recortar [xoff, boundwidth) antes del bucle para evitar comprobar limites en cada pixel
    // (especialmente util en explosiones/particulas rotadas o escaladas).
    auto clipRotAxis = [](s64 pos, s64 step, s64 limit, s64& lo, s64& hi) -> bool {
        if (step == 0)
            return pos >= 0 && pos < limit;
        if (step > 0)
        {
            if (pos >= limit) return false;
            if (pos < 0)
            {
                const s64 need = (-pos + step - 1) / step;
                if (need > lo) lo = need;
            }
            const s64 maxExcl = (limit - pos + step - 1) / step;
            if (maxExcl < hi) hi = maxExcl;
        }
        else
        {
            const s64 neg = -step;
            if (pos < 0) return false;
            if (pos >= limit)
            {
                const s64 need = (pos - (limit - 1) + neg - 1) / neg;
                if (need > lo) lo = need;
            }
            const s64 maxExcl = (pos / neg) + 1;
            if (maxExcl < hi) hi = maxExcl;
        }
        return lo < hi;
    };

    const s64 count = static_cast<s64>(boundwidth) - static_cast<s64>(xoff);
    if (count <= 0)
        return;
    s64 tLo = 0;
    s64 tHi = count;
    if (!clipRotAxis(rotX, rotA, width, tLo, tHi) || !clipRotAxis(rotY, rotC, height, tLo, tHi))
        return;
    if (tLo > 0)
    {
        rotX += static_cast<s32>(tLo * rotA);
        rotY += static_cast<s32>(tLo * rotC);
        xoff += static_cast<u32>(tLo);
        xpos += static_cast<s32>(tLo);
    }
    boundwidth = xoff + static_cast<u32>(tHi - tLo);

    u16 color = 0; // transparent in all cases

    const u32 bgPrioAttr = pixelattr & OBJ_BGPrioMask;
    const u32 transSet = pixelattr & (OBJ_IsSprite | OBJ_Mosaic | OBJ_BGPrioMask);
    u32 drawnMinX = 256, drawnMaxX = 0;
    bool drewOpaque = false;
    auto commitBounds = [&]() noexcept
    {
        if constexpr (!window)
        {
            if (drewOpaque)
            {
                const u32 prio = (pixelattr >> 16) & 0x3;
                const u8 bit = static_cast<u8>(1u << prio);
                if (!(SpritePrioMask & bit))
                {
                    SpritePrioMask |= bit;
                    SpriteMinX[prio] = static_cast<u16>(drawnMinX);
                    SpriteMaxX[prio] = static_cast<u16>(drawnMaxX);
                }
                else
                {
                    if (drawnMinX < SpriteMinX[prio]) SpriteMinX[prio] = static_cast<u16>(drawnMinX);
                    if (drawnMaxX > SpriteMaxX[prio]) SpriteMaxX[prio] = static_cast<u16>(drawnMaxX);
                }
            }
        }
    };
    auto putPx = [&](u32 c, s32 x) noexcept
    {
        if constexpr (window)
        {
            if (c) OBJWindow[x] = 1;
        }
        else
        {
            const u32 oldpx = OBJLine[x];
            const bool oldOpa = (oldpx & OBJ_IsOpaque) != 0;
            if (c)
            {
                if (!oldOpa || bgPrioAttr < (oldpx & OBJ_BGPrioMask))
                {
                    OBJLine[x] = c | pixelattr;
                    if (!drewOpaque)
                    {
                        drewOpaque = true;
                        drawnMinX = drawnMaxX = static_cast<u32>(x);
                    }
                    else
                    {
                        if (static_cast<u32>(x) < drawnMinX) drawnMinX = static_cast<u32>(x);
                        if (static_cast<u32>(x) > drawnMaxX) drawnMaxX = static_cast<u32>(x);
                    }
                }
            }
            else if (!oldOpa)
            {
                OBJLine[x] = (oldpx & ~(OBJ_Mosaic | OBJ_BGPrioMask)) | transSet;
            }
        }
    };

    if (spritemode == 3)
    {
        u32 alpha = attrib[2] >> 12;
        if (!alpha) return;
        alpha++;

        pixelattr |= (0xC0000000 | (alpha << 24));

        u32 pixelsaddr;
        if (GPU2D.DispCnt & 0x40)
        {
            if (GPU2D.DispCnt & 0x20)
                return;
            pixelsaddr = tilenum << (7 + ((GPU2D.DispCnt >> 22) & 0x1));
            ytilefactor = ((width >> 8) * 2);
        }
        else
        {
            if (GPU2D.DispCnt & 0x20)
            {
                pixelsaddr = ((tilenum & 0x01F) << 4) + ((tilenum & 0x3E0) << 7);
                ytilefactor = (256 * 2);
            }
            else
            {
                pixelsaddr = ((tilenum & 0x00F) << 4) + ((tilenum & 0x3F0) << 7);
                ytilefactor = (128 * 2);
            }
        }

        if (rotC == 0)
        {
            const u32 rowBase = pixelsaddr + static_cast<u32>((rotY >> 8) * static_cast<s32>(ytilefactor));
            for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA)
            {
                color = *(u16*)&objvram[(rowBase + ((rotX >> 8) << 1)) & objvrammask];
                putPx((color & 0x8000) ? color : 0u, xpos);
            }
        }
        else
        {
            for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA, rotY += rotC)
            {
                color = *(u16*)&objvram[(pixelsaddr + ((rotY >> 8) * ytilefactor) + ((rotX >> 8) << 1)) & objvrammask];
                putPx((color & 0x8000) ? color : 0u, xpos);
            }
        }
        commitBounds();
    }
    else
    {
        u32 pixelsaddr = tilenum;
        if (GPU2D.DispCnt & (1<<4))
        {
            pixelsaddr <<= ((GPU2D.DispCnt >> 20) & 0x3);
            ytilefactor = (width >> 11) << ((attrib[0] & 0x2000) ? 1:0);
        }
        else
        {
            ytilefactor = 0x20;
        }

        if (spritemode == 1) pixelattr |= 0x80000000;
        else                 pixelattr |= 0x10000000;

        ytilefactor <<= 5;
        pixelsaddr <<= 5;

        if (attrib[0] & (1<<13))
        {
            // 256-color
            if (!window)
            {
                if (!(GPU2D.DispCnt & (1<<31)))
                    pixelattr |= OBJ_StandardPal;
                else
                    pixelattr |= ((attrib[2] & 0xF000) >> 4);
            }

            if (rotC == 0)
            {
                const u32 yBase = pixelsaddr + ((rotY >> 11) * ytilefactor) + ((rotY & 0x700) >> 5);
                for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA)
                {
                    color = objvram[(yBase + ((rotX >> 11) * 64) + ((rotX & 0x700) >> 8)) & objvrammask];
                    putPx(color, xpos);
                }
            }
            else
            {
                s32 lastTileKey = -1;
                const u8* tileBase = nullptr;
                for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA, rotY += rotC)
                {
                    const s32 tileKey = ((rotY >> 11) << 8) | (rotX >> 11);
                    if (tileKey != lastTileKey)
                    {
                        lastTileKey = tileKey;
                        tileBase = &objvram[(pixelsaddr + ((rotY >> 11) * ytilefactor) + ((rotX >> 11) * 64)) & objvrammask];
                    }
                    color = tileBase[((rotY & 0x700) >> 5) + ((rotX & 0x700) >> 8)];
                    putPx(color, xpos);
                }
            }
            commitBounds();
        }
        else
        {
            // 16-color
            if (!window)
            {
                pixelattr |= OBJ_StandardPal;
                pixelattr |= ((attrib[2] & 0xF000) >> 8);
            }

            if (rotC == 0)
            {
                const u32 yBase = pixelsaddr + ((rotY >> 11) * ytilefactor) + ((rotY & 0x700) >> 6);
                for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA)
                {
                    color = objvram[(yBase + ((rotX >> 11) * 32) + ((rotX & 0x700) >> 9)) & objvrammask];
                    color = (rotX & 0x100) ? (color >> 4) : (color & 0x0F);
                    putPx(color, xpos);
                }
            }
            else
            {
                s32 lastTileKey = -1;
                const u8* tileBase = nullptr;
                for (; xoff < boundwidth; xoff++, xpos++, rotX += rotA, rotY += rotC)
                {
                    const s32 tileKey = ((rotY >> 11) << 8) | (rotX >> 11);
                    if (tileKey != lastTileKey)
                    {
                        lastTileKey = tileKey;
                        tileBase = &objvram[(pixelsaddr + ((rotY >> 11) * ytilefactor) + ((rotX >> 11) * 32)) & objvrammask];
                    }
                    color = tileBase[((rotY & 0x700) >> 6) + ((rotX & 0x700) >> 9)];
                    color = (rotX & 0x100) ? (color >> 4) : (color & 0x0F);
                    putPx(color, xpos);
                }
            }
            commitBounds();
        }
    }
}

template<bool window>
void SoftRenderer2D::DrawSprite_Normal(u32 num, u32 width, u32 height, s32 xpos, s32 ypos)
{
    u16* oam = (u16*)&GPU.OAM[GPU2D.Num ? 0x400 : 0];
    u16* attrib = &oam[num * 4];

    u32 pixelattr = ((attrib[2] & 0x0C00) << 6) | OBJ_IsSprite | OBJ_IsOpaque;
    u32 tilenum = attrib[2] & 0x03FF;
    u32 spritemode = window ? 0 : ((attrib[0] >> 10) & 0x3);

    u32 wmask = width - 8; // really ((width - 1) & ~0x7)

    if ((attrib[0] & (1<<12)) && !window)
    {
        // apply Y mosaic
        pixelattr |= OBJ_Mosaic;
    }

    u8* objvram;
    u32 objvrammask;
    GPU2D.GetOBJVRAM(objvram, objvrammask);

    // yflip
    if (attrib[1] & (1<<13))
        ypos = height-1 - ypos;

    u32 xoff;
    u32 xend = width;
    if (xpos >= 0)
    {
        xoff = 0;
        if ((xpos+xend) > 256)
            xend = 256-xpos;
    }
    else
    {
        xoff = -xpos;
        xpos = 0;
    }

    u16 color = 0; // transparent in all cases

    const u32 bgPrioAttr = pixelattr & OBJ_BGPrioMask;
    const u32 transSet = pixelattr & (OBJ_IsSprite | OBJ_Mosaic | OBJ_BGPrioMask);
    u32 drawnMinX = 256, drawnMaxX = 0;
    bool drewOpaque = false;
    auto commitBounds = [&]() noexcept
    {
        if constexpr (!window)
        {
            if (drewOpaque)
            {
                const u32 prio = (pixelattr >> 16) & 0x3;
                const u8 bit = static_cast<u8>(1u << prio);
                if (!(SpritePrioMask & bit))
                {
                    SpritePrioMask |= bit;
                    SpriteMinX[prio] = static_cast<u16>(drawnMinX);
                    SpriteMaxX[prio] = static_cast<u16>(drawnMaxX);
                }
                else
                {
                    if (drawnMinX < SpriteMinX[prio]) SpriteMinX[prio] = static_cast<u16>(drawnMinX);
                    if (drawnMaxX > SpriteMaxX[prio]) SpriteMaxX[prio] = static_cast<u16>(drawnMaxX);
                }
            }
        }
    };
    auto putPx = [&](u32 c, s32 x) noexcept
    {
        if constexpr (window)
        {
            if (c) OBJWindow[x] = 1;
        }
        else
        {
            const u32 oldpx = OBJLine[x];
            const bool oldOpa = (oldpx & OBJ_IsOpaque) != 0;
            if (c)
            {
                if (!oldOpa || bgPrioAttr < (oldpx & OBJ_BGPrioMask))
                {
                    OBJLine[x] = c | pixelattr;
                    if (!drewOpaque)
                    {
                        drewOpaque = true;
                        drawnMinX = drawnMaxX = static_cast<u32>(x);
                    }
                    else
                    {
                        if (static_cast<u32>(x) < drawnMinX) drawnMinX = static_cast<u32>(x);
                        if (static_cast<u32>(x) > drawnMaxX) drawnMaxX = static_cast<u32>(x);
                    }
                }
            }
            else if (!oldOpa)
            {
                OBJLine[x] = (oldpx & ~(OBJ_Mosaic | OBJ_BGPrioMask)) | transSet;
            }
        }
    };
    auto fillTrans8 = [&](s32 x) noexcept
    {
        if constexpr (!window)
        {
            for (int k = 0; k < 8; k++)
            {
                const u32 oldpx = OBJLine[x + k];
                if (!(oldpx & OBJ_IsOpaque))
                    OBJLine[x + k] = (oldpx & ~(OBJ_Mosaic | OBJ_BGPrioMask)) | transSet;
            }
        }
    };

    if (spritemode == 3)
    {
        // bitmap sprite
        u32 alpha = attrib[2] >> 12;
        if (!alpha) return;
        alpha++;

        pixelattr |= (0xC0000000 | (alpha << 24));

        u32 pixelsaddr = tilenum;
        if (GPU2D.DispCnt & 0x40)
        {
            if (GPU2D.DispCnt & 0x20)
                return;
            pixelsaddr <<= (7 + ((GPU2D.DispCnt >> 22) & 0x1));
            pixelsaddr += (ypos * width * 2);
        }
        else
        {
            if (GPU2D.DispCnt & 0x20)
            {
                pixelsaddr = ((tilenum & 0x01F) << 4) + ((tilenum & 0x3E0) << 7);
                pixelsaddr += (ypos * 256 * 2);
            }
            else
            {
                pixelsaddr = ((tilenum & 0x00F) << 4) + ((tilenum & 0x3F0) << 7);
                pixelsaddr += (ypos * 128 * 2);
            }
        }

        s32 pixelstride;
        if (attrib[1] & (1<<12)) // xflip
        {
            pixelsaddr += ((width-1) << 1);
            pixelsaddr -= (xoff << 1);
            pixelstride = -2;
        }
        else
        {
            pixelsaddr += (xoff << 1);
            pixelstride = 2;
        }

        for (; xoff < xend; xoff++, xpos++, pixelsaddr += pixelstride)
        {
            color = *(u16*)&objvram[pixelsaddr & objvrammask];
            putPx((color & 0x8000) ? color : 0u, xpos);
        }
        commitBounds();
    }
    else
    {
        u32 pixelsaddr = tilenum;
        if (GPU2D.DispCnt & (1<<4))
        {
            pixelsaddr <<= ((GPU2D.DispCnt >> 20) & 0x3);
            pixelsaddr += ((ypos >> 3) * (width >> 3)) << ((attrib[0] & 0x2000) ? 1:0);
        }
        else
        {
            pixelsaddr += ((ypos >> 3) * 0x20);
        }

        if (spritemode == 1) pixelattr |= 0x80000000;
        else                 pixelattr |= 0x10000000;

        if (attrib[0] & (1<<13))
        {
            // 256-color
            pixelsaddr <<= 5;
            pixelsaddr += ((ypos & 0x7) << 3);

            if (!window)
            {
                if (!(GPU2D.DispCnt & (1<<31)))
                    pixelattr |= OBJ_StandardPal;
                else
                    pixelattr |= ((attrib[2] & 0xF000) >> 4);
            }

            if (attrib[1] & (1<<12)) // xflip
            {
                pixelsaddr += (((width-1) & wmask) << 3);
                pixelsaddr += ((width-1) & 0x7);
                pixelsaddr -= ((xoff & wmask) << 3);
                pixelsaddr -= (xoff & 0x7);

                while (xoff < xend)
                {
                    if ((xoff & 0x7) == 0 && (xend - xoff) >= 8)
                    {
                        const u8* rowPtr = &objvram[(pixelsaddr - 7) & objvrammask];
                        u64 rowWord;
                        memcpy(&rowWord, rowPtr, sizeof(rowWord));
                        if (rowWord == 0)
                        {
                            fillTrans8(xpos);
                        }
                        else
                        {
                            putPx(rowPtr[7], xpos + 0);
                            putPx(rowPtr[6], xpos + 1);
                            putPx(rowPtr[5], xpos + 2);
                            putPx(rowPtr[4], xpos + 3);
                            putPx(rowPtr[3], xpos + 4);
                            putPx(rowPtr[2], xpos + 5);
                            putPx(rowPtr[1], xpos + 6);
                            putPx(rowPtr[0], xpos + 7);
                        }
                        xoff += 8;
                        xpos += 8;
                        pixelsaddr -= 64;
                        continue;
                    }
                    color = objvram[pixelsaddr & objvrammask];
                    putPx(color, xpos);
                    pixelsaddr--;
                    xoff++;
                    xpos++;
                    if (!(xoff & 0x7)) pixelsaddr -= 56;
                }
            }
            else
            {
                pixelsaddr += ((xoff & wmask) << 3);
                pixelsaddr += (xoff & 0x7);

                while (xoff < xend)
                {
                    if ((xoff & 0x7) == 0 && (xend - xoff) >= 8)
                    {
                        const u8* rowPtr = &objvram[pixelsaddr & objvrammask];
                        u64 rowWord;
                        memcpy(&rowWord, rowPtr, sizeof(rowWord));
                        if (rowWord == 0)
                        {
                            fillTrans8(xpos);
                        }
                        else
                        {
                            putPx(rowPtr[0], xpos + 0);
                            putPx(rowPtr[1], xpos + 1);
                            putPx(rowPtr[2], xpos + 2);
                            putPx(rowPtr[3], xpos + 3);
                            putPx(rowPtr[4], xpos + 4);
                            putPx(rowPtr[5], xpos + 5);
                            putPx(rowPtr[6], xpos + 6);
                            putPx(rowPtr[7], xpos + 7);
                        }
                        xoff += 8;
                        xpos += 8;
                        pixelsaddr += 64;
                        continue;
                    }
                    color = objvram[pixelsaddr & objvrammask];
                    putPx(color, xpos);
                    pixelsaddr++;
                    xoff++;
                    xpos++;
                    if (!(xoff & 0x7)) pixelsaddr += 56;
                }
            }
            commitBounds();
        }
        else
        {
            // 16-color
            pixelsaddr <<= 5;
            pixelsaddr += ((ypos & 0x7) << 2);

            if (!window)
            {
                pixelattr |= OBJ_StandardPal;
                pixelattr |= ((attrib[2] & 0xF000) >> 8);
            }

            if (attrib[1] & (1<<12)) // xflip
            {
                pixelsaddr += (((width-1) & wmask) << 2);
                pixelsaddr += (((width-1) & 0x7) >> 1);
                pixelsaddr -= ((xoff & wmask) << 2);
                pixelsaddr -= ((xoff & 0x7) >> 1);

                while (xoff < xend)
                {
                    if ((xoff & 0x7) == 0 && (xend - xoff) >= 8)
                    {
                        u32 rowWord;
                        memcpy(&rowWord, &objvram[(pixelsaddr - 3) & objvrammask], sizeof(rowWord));
                        if (rowWord == 0)
                        {
                            fillTrans8(xpos);
                        }
                        else
                        {
                            putPx((rowWord >> 28)       , xpos + 0);
                            putPx((rowWord >> 24) & 0xFu, xpos + 1);
                            putPx((rowWord >> 20) & 0xFu, xpos + 2);
                            putPx((rowWord >> 16) & 0xFu, xpos + 3);
                            putPx((rowWord >> 12) & 0xFu, xpos + 4);
                            putPx((rowWord >>  8) & 0xFu, xpos + 5);
                            putPx((rowWord >>  4) & 0xFu, xpos + 6);
                            putPx((rowWord      ) & 0xFu, xpos + 7);
                        }
                        xoff += 8;
                        xpos += 8;
                        pixelsaddr -= 32;
                        continue;
                    }
                    if (xoff & 0x1) { color = objvram[pixelsaddr & objvrammask] & 0x0F; pixelsaddr--; }
                    else              color = objvram[pixelsaddr & objvrammask] >> 4;
                    putPx(color, xpos);
                    xoff++;
                    xpos++;
                    if (!(xoff & 0x7)) pixelsaddr -= 28;
                }
            }
            else
            {
                pixelsaddr += ((xoff & wmask) << 2);
                pixelsaddr += ((xoff & 0x7) >> 1);

                while (xoff < xend)
                {
                    if ((xoff & 0x7) == 0 && (xend - xoff) >= 8)
                    {
                        u32 rowWord;
                        memcpy(&rowWord, &objvram[pixelsaddr & objvrammask], sizeof(rowWord));
                        if (rowWord == 0)
                        {
                            fillTrans8(xpos);
                        }
                        else
                        {
                            putPx((rowWord      ) & 0xFu, xpos + 0);
                            putPx((rowWord >>  4) & 0xFu, xpos + 1);
                            putPx((rowWord >>  8) & 0xFu, xpos + 2);
                            putPx((rowWord >> 12) & 0xFu, xpos + 3);
                            putPx((rowWord >> 16) & 0xFu, xpos + 4);
                            putPx((rowWord >> 20) & 0xFu, xpos + 5);
                            putPx((rowWord >> 24) & 0xFu, xpos + 6);
                            putPx((rowWord >> 28)       , xpos + 7);
                        }
                        xoff += 8;
                        xpos += 8;
                        pixelsaddr += 32;
                        continue;
                    }
                    if (xoff & 0x1) { color = objvram[pixelsaddr & objvrammask] >> 4; pixelsaddr++; }
                    else              color = objvram[pixelsaddr & objvrammask] & 0x0F;
                    putPx(color, xpos);
                    xoff++;
                    xpos++;
                    if (!(xoff & 0x7)) pixelsaddr += 28;
                }
            }
            commitBounds();
        }
    }
}

}
