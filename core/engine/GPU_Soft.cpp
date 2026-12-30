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

    Modified by PenguinDS (2026-12-15): wire runtime edge-marking and main-screen presentation settings.
*/

#include "NDS.h"
#include "GPU_Soft.h"
#include "GPU_ColorOp.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

namespace melonDS
{

SoftRenderer::SoftRenderer(melonDS::NDS& nds)
    : Renderer(nds.GPU)
{
    const size_t len = 256 * 192;
    Framebuffer[0][0] = new u32[len];
    Framebuffer[0][1] = new u32[len];
    Framebuffer[1][0] = new u32[len];
    Framebuffer[1][1] = new u32[len];
    BackBuffer = 0;

    Rend2D_A = std::make_unique<SoftRenderer2D>(GPU.GPU2D_A, *this);
    Rend2D_B = std::make_unique<SoftRenderer2D>(GPU.GPU2D_B, *this);
    Rend3D = std::make_unique<SoftRenderer3D>(GPU.GPU3D, *this);
}

SoftRenderer::~SoftRenderer()
{
    delete[] Framebuffer[0][0];
    delete[] Framebuffer[0][1];
    delete[] Framebuffer[1][0];
    delete[] Framebuffer[1][1];
}

Renderer3D* SoftRenderer::ActiveRend3D() noexcept
{
#ifdef OGLRENDERER_ENABLED
    if (UseGL3D && GLRend3D && !GLRend3D->IsFailed())
        return GLRend3D.get();
#endif
    return Rend3D.get();
}

void SoftRenderer::Reset()
{
    SkipFrame = false;
    SkipNextFrame = false;
    const size_t len = 256 * 192 * sizeof(u32);
    memset(Framebuffer[0][0], 0, len);
    memset(Framebuffer[0][1], 0, len);
    memset(Framebuffer[1][0], 0, len);
    memset(Framebuffer[1][1], 0, len);

    Rend2D_A->Reset();
    Rend2D_B->Reset();
    if (UseGL3D)
    {
#ifdef OGLRENDERER_ENABLED
        if (GLRend3D) GLRend3D->Reset();
#endif
    }
    else
    {
        Rend3D->Reset();
    }
}

void SoftRenderer::Stop()
{
    // clear framebuffers to black
    const size_t len = 256 * 192 * sizeof(u32);
    memset(Framebuffer[0][0], 0, len);
    memset(Framebuffer[0][1], 0, len);
    memset(Framebuffer[1][0], 0, len);
    memset(Framebuffer[1][1], 0, len);
#ifdef OGLRENDERER_ENABLED
    if (GLRend3D)
    {
        GLRend3D->ReleaseContext();
        GPU.VRAMDirty_Texture.Reset();
        GPU.VRAMDirty_TexPal.Reset();
    }
#endif
}


void SoftRenderer::PreSavestate()
{
    if (UseGL3D) return;
    auto rend3d = dynamic_cast<SoftRenderer3D*>(Rend3D.get());
    if (rend3d->IsThreaded())
        rend3d->SetupRenderThread();
}

void SoftRenderer::PostSavestate()
{
    if (UseGL3D) return;
    auto rend3d = dynamic_cast<SoftRenderer3D*>(Rend3D.get());
    if (rend3d->IsThreaded())
        rend3d->EnableRenderThread();
}


void SoftRenderer::SetRenderSettings(RendererSettings& settings)
{
    auto rend3d = dynamic_cast<SoftRenderer3D*>(Rend3D.get());
    KeepMainScreenTop = settings.KeepMainScreenTop;
    DisablePostProcess = settings.DisablePostProcess;

#ifdef OGLRENDERER_ENABLED
    if (settings.Hardware3D && !GL3DFailed)
    {
        if (!UseGL3D)
        {
            rend3d->SetThreaded(false);
            if (!GLRend3D)
                GLRend3D = std::make_unique<GLRenderer3D>(GPU.GPU3D);
            GPU.VRAMDirty_Texture.Reset();
            GPU.VRAMDirty_TexPal.Reset();
            UseGL3D = true;
        }
        GLRend3D->SetEdgeMarkingEnabled(!settings.DisableEdgeMarking);
        GLRend3D->SetBetterPolygons(settings.BetterPolygons);
        return;
    }
    if (UseGL3D)
    {
        UseGL3D = false;
        if (GLRend3D)
            GLRend3D->ReleaseContext();
        GPU.VRAMDirty_Texture.Reset();
        GPU.VRAMDirty_TexPal.Reset();
        rend3d->Reset();
    }
#endif

    rend3d->SetThreaded(settings.Threaded);
    rend3d->SetAllowParallelBands(settings.AllowParallelBands);
    rend3d->SetMaxParallelBands(settings.MaxParallelBands);
    rend3d->SetEdgeMarkingEnabled(!settings.DisableEdgeMarking);
    rend3d->SetDepth16Bit(settings.Depth16Bit);
    rend3d->SetTextureCacheBudget(
        settings.TextureCacheBudgetBytes,
        settings.TextureCacheMaxEntries,
        settings.TextureCacheRecycleMaxEntries);
}

void SoftRenderer::SetFrameSkipped(bool skipped)
{
    SkipFrame = skipped;
}

void SoftRenderer::SetNextFrameSkipped(bool skipped)
{
    SkipNextFrame = skipped;
}

void SoftRenderer::Start3DRendering()
{
    // Este render se consume en el siguiente frame visible: solo se omite si el
    // siguiente frame tambien se va a saltar.
#ifdef OGLRENDERER_ENABLED
    if (UseGL3D && GLRend3D)
    {
        if (!SkipNextFrame)
        {
            GLRend3D->RenderFrame();
            if (GLRend3D->IsFailed())
            {
                GL3DFailed = true;
                UseGL3D = false;
                GLRend3D.reset();
                GPU.VRAMDirty_Texture.Reset();
                GPU.VRAMDirty_TexPal.Reset();
                Rend3D->Reset();
                Rend3D->RenderFrame();
            }
        }
        else
        {
            GLRend3D->SkipRenderFrame();
        }
        return;
    }
#endif
    if (!SkipNextFrame)
        Rend3D->RenderFrame();
    else
        Rend3D->SkipRenderFrame();
}

void SoftRenderer::Finish3DRendering()
{
    // Cierra el render 3D lanzado al final del frame anterior para este frame.
    if (!SkipFrame)
        ActiveRend3D()->FinishRendering();
}

void SoftRenderer::SwapBuffers()
{
    if (!SkipFrame)
        Renderer::SwapBuffers();
}


void SoftRenderer::DrawScanline(u32 line)
{
    // Fotograma saltado: no se va a presentar, asi que no hace falta componer BG/OBJ ni
    // leer el 3D. El estado por linea del 2D (mosaico, puntos de referencia afines,
    // ventanas) lo actualiza GPU (UpdateRegistersPreDraw/PostDraw y UpdateWindows), no
    // este metodo, y la VRAM sucia se acumula y se resuelve en el siguiente dibujado.
    if (SkipFrame)
        return;

    line = GPU.VCount;

    u32 *dstA, *dstB;
    u32 dstoffset = 256 * line;
    if (GPU.ScreenSwap || KeepMainScreenTop)
    {
        dstA = &Framebuffer[BackBuffer][0][dstoffset];
        dstB = &Framebuffer[BackBuffer][1][dstoffset];
    }
    else
    {
        dstA = &Framebuffer[BackBuffer][1][dstoffset];
        dstB = &Framebuffer[BackBuffer][0][dstoffset];
    }

    if (line < 192)
    {
        // retrieve 3D output
        Output3D = ActiveRend3D()->GetLine(line);

        // draw BG/OBJ layers
        Rend2D_A->DrawScanline(line);
        Rend2D_B->DrawScanline(line);

        // draw the final screen output (fused copy + MasterBrightness + ExpandColor for regular mode)
        DrawScanlineA(line, dstA);
        DrawScanlineB(line, dstB);

        // perform display capture if enabled
        if (GPU.CaptureEnable)
            DoCapture(line);
    }
    else
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t white = vdupq_n_u32(GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF000000u);
        for (int i = 0; i < 256; i += 4)
        {
            vst1q_u32(&dstA[i], white);
            vst1q_u32(&dstB[i], white);
        }
#else
        const u32 fill = GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF000000u;
        for (int i = 0; i < 256; i++)
        {
            dstA[i] = fill;
            dstB[i] = fill;
        }
#endif
        return;
    }

    if (!GPU.ScreensEnabled)
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t black = vdupq_n_u32(0xFF000000u);
        for (int i = 0; i < 256; i += 4)
        {
            vst1q_u32(&dstA[i], black);
            vst1q_u32(&dstB[i], black);
        }
#else
        for (int i = 0; i < 256; i++)
        {
            dstA[i] = 0xFF000000;
            dstB[i] = 0xFF000000;
        }
#endif
    }
}

void SoftRenderer::DrawSprites(u32 line)
{
    // En un frame saltado no se dibuja ninguna linea 1..191. La linea 0 se
    // prerenderiza en VCount 262 para el frame siguiente, asi que solo se omite si
    // ese frame siguiente tambien se va a saltar.
    if (SkipFrame && line != 0)
        return;
    if (line == 0 && SkipNextFrame)
        return;
    Rend2D_A->DrawSprites(line);
    Rend2D_B->DrawSprites(line);
}

void SoftRenderer::DrawScanlineA(u32 line, u32* dst)
{
    u32 dispcnt = GPU.GPU2D_A.DispCnt;
    switch ((dispcnt >> 16) & 0x3)
    {
    case 0: // screen off
        {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t white = vdupq_n_u32(GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF3F3F3Fu);
            for (int i = 0; i < 256; i += 4)
                vst1q_u32(&dst[i], white);
#else
            const u32 fill = GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF3F3F3Fu;
            for (int i = 0; i < 256; i++)
                dst[i] = fill;
#endif
        }
        return;

    case 1: // regular display
        if (!GPU.ScreensEnabled)
            return;
        {
            const u32* src = Output2D[0];
            const u16 regval = DisablePostProcess ? 0 : GPU.MasterBrightnessA;
            const u16 mode = regval >> 14;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t maskR = vdupq_n_u32(0x00FC0000u);
            const uint32x4_t maskG = vdupq_n_u32(0x0000FC00u);
            const uint32x4_t maskB = vdupq_n_u32(0x000000FCu);
            const uint32x4_t maskLo = vdupq_n_u32(0x00C0C0C0u);
            const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
            if (mode == 1)
            {
                u32 factor = regval & 0x1F;
                if (factor > 16) factor = 16;
                const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
                const uint32x4_t maskG6 = vdupq_n_u32(0x00003F00u);
                for (int i = 0; i < 256; i += 4)
                {
                    uint32x4_t val = vld1q_u32(&src[i]);
                    uint32x4_t rb = vandq_u32(val, maskRB);
                    uint32x4_t g6 = vandq_u32(val, maskG6);
                    uint32x4_t drb = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskRB, rb), factor), 4), maskRB);
                    uint32x4_t dg = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskG6, g6), factor), 4), maskG6);
                    uint32x4_t c = vorrq_u32(vaddq_u32(rb, drb), vaddq_u32(g6, dg));
                    uint32x4_t r = vandq_u32(vshlq_n_u32(c, 18), maskR);
                    uint32x4_t g = vandq_u32(vshlq_n_u32(c, 2), maskG);
                    uint32x4_t b = vandq_u32(vshrq_n_u32(c, 14), maskB);
                    uint32x4_t rgb = vorrq_u32(vorrq_u32(r, g), b);
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb, vshrq_n_u32(vandq_u32(rgb, maskLo), 6)), alphaFF));
                }
            }
            else if (mode == 2)
            {
                u32 factor = regval & 0x1F;
                if (factor > 16) factor = 16;
                const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
                const uint32x4_t maskG6 = vdupq_n_u32(0x00003F00u);
                const uint32x4_t biasRB = vdupq_n_u32(0x000F000Fu);
                const uint32x4_t biasG = vdupq_n_u32(0x00000F00u);
                for (int i = 0; i < 256; i += 4)
                {
                    uint32x4_t val = vld1q_u32(&src[i]);
                    uint32x4_t rb = vandq_u32(val, maskRB);
                    uint32x4_t g6 = vandq_u32(val, maskG6);
                    uint32x4_t drb = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(rb, factor), biasRB), 4), maskRB);
                    uint32x4_t dg = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(g6, factor), biasG), 4), maskG6);
                    uint32x4_t c = vorrq_u32(vsubq_u32(rb, drb), vsubq_u32(g6, dg));
                    uint32x4_t r = vandq_u32(vshlq_n_u32(c, 18), maskR);
                    uint32x4_t g = vandq_u32(vshlq_n_u32(c, 2), maskG);
                    uint32x4_t b = vandq_u32(vshrq_n_u32(c, 14), maskB);
                    uint32x4_t rgb = vorrq_u32(vorrq_u32(r, g), b);
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb, vshrq_n_u32(vandq_u32(rgb, maskLo), 6)), alphaFF));
                }
            }
            else
            {
                for (int i = 0; i < 256; i += 8)
                {
                    uint32x4_t c0 = vld1q_u32(&src[i]);
                    uint32x4_t c1 = vld1q_u32(&src[i + 4]);
                    uint32x4_t rgb0 = vorrq_u32(vorrq_u32(vandq_u32(vshlq_n_u32(c0, 18), maskR), vandq_u32(vshlq_n_u32(c0, 2), maskG)), vandq_u32(vshrq_n_u32(c0, 14), maskB));
                    uint32x4_t rgb1 = vorrq_u32(vorrq_u32(vandq_u32(vshlq_n_u32(c1, 18), maskR), vandq_u32(vshlq_n_u32(c1, 2), maskG)), vandq_u32(vshrq_n_u32(c1, 14), maskB));
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb0, vshrq_n_u32(vandq_u32(rgb0, maskLo), 6)), alphaFF));
                    vst1q_u32(&dst[i + 4], vorrq_u32(vorrq_u32(rgb1, vshrq_n_u32(vandq_u32(rgb1, maskLo), 6)), alphaFF));
                }
            }
            return;
#else
            for (int i = 0; i < 256; i+=2)
                *(u64*)&dst[i] = *(u64*)&Output2D[0][i];
            if (!DisablePostProcess)
                ApplyMasterBrightness(GPU.MasterBrightnessA, dst);
            ExpandColor(dst);
            return;
#endif
        }

    case 2: // VRAM display
        {
            u32 vrambank = (dispcnt >> 18) & 0x3;
            if (GPU.VRAMMap_LCDC & (1<<vrambank))
            {
                u16* vram = (u16*)GPU.VRAM[vrambank];
                vram = &vram[line * 256];

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
                const uint32x4_t m1F = vdupq_n_u32(0x1Fu);
                for (int i = 0; i < 256; i += 4)
                {
                    uint32x4_t c = vmovl_u16(vld1_u16(&vram[i]));
                    uint32x4_t r = vshlq_n_u32(vandq_u32(c, m1F), 1);
                    uint32x4_t g = vshlq_n_u32(vandq_u32(vshrq_n_u32(c, 5), m1F), 9);
                    uint32x4_t b = vshlq_n_u32(vandq_u32(vshrq_n_u32(c, 10), m1F), 17);
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(r, g), b));
                }
#else
                for (int i = 0; i < 256; i++)
                {
                    u16 color = vram[i];
                    u8 r = (color & 0x001F) << 1;
                    u8 g = (color & 0x03E0) >> 4;
                    u8 b = (color & 0x7C00) >> 9;

                    dst[i] = r | (g << 8) | (b << 16);
                }
#endif
            }
            else
            {
                memset(dst, 0, 256 * sizeof(u32));
            }
        }
        break;

    case 3: // FIFO display
        {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t m1F = vdupq_n_u32(0x1Fu);
            for (int i = 0; i < 256; i += 4)
            {
                uint32x4_t c = vmovl_u16(vld1_u16(&GPU.DispFIFOBuffer[i]));
                uint32x4_t r = vshlq_n_u32(vandq_u32(c, m1F), 1);
                uint32x4_t g = vshlq_n_u32(vandq_u32(vshrq_n_u32(c, 5), m1F), 9);
                uint32x4_t b = vshlq_n_u32(vandq_u32(vshrq_n_u32(c, 10), m1F), 17);
                vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(r, g), b));
            }
#else
            for (int i = 0; i < 256; i++)
            {
                u16 color = GPU.DispFIFOBuffer[i];
                u8 r = (color & 0x001F) << 1;
                u8 g = (color & 0x03E0) >> 4;
                u8 b = (color & 0x7C00) >> 9;

                dst[i] = r | (g << 8) | (b << 16);
            }
#endif
        }
        break;
    }

    if (!DisablePostProcess)
        ApplyMasterBrightness(GPU.MasterBrightnessA, dst);
    if (GPU.ScreensEnabled)
        ExpandColor(dst);
}

void SoftRenderer::DrawScanlineB(u32 line, u32* dst)
{
    u32 dispcnt = GPU.GPU2D_B.DispCnt;
    switch ((dispcnt >> 16) & 0x1)
    {
    case 0: // screen off
        {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t white = vdupq_n_u32(GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF3F3F3Fu);
            for (int i = 0; i < 256; i += 4)
                vst1q_u32(&dst[i], white);
#else
            const u32 fill = GPU.ScreensEnabled ? 0xFFFFFFFFu : 0xFF3F3F3Fu;
            for (int i = 0; i < 256; i++)
                dst[i] = fill;
#endif
        }
        return;

    case 1: // regular display
        if (!GPU.ScreensEnabled)
            return;
        {
            const u32* src = Output2D[1];
            const u16 regval = DisablePostProcess ? 0 : GPU.MasterBrightnessB;
            const u16 mode = regval >> 14;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t maskR = vdupq_n_u32(0x00FC0000u);
            const uint32x4_t maskG = vdupq_n_u32(0x0000FC00u);
            const uint32x4_t maskB = vdupq_n_u32(0x000000FCu);
            const uint32x4_t maskLo = vdupq_n_u32(0x00C0C0C0u);
            const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
            if (mode == 1)
            {
                u32 factor = regval & 0x1F;
                if (factor > 16) factor = 16;
                const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
                const uint32x4_t maskG6 = vdupq_n_u32(0x00003F00u);
                for (int i = 0; i < 256; i += 4)
                {
                    uint32x4_t val = vld1q_u32(&src[i]);
                    uint32x4_t rb = vandq_u32(val, maskRB);
                    uint32x4_t g6 = vandq_u32(val, maskG6);
                    uint32x4_t drb = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskRB, rb), factor), 4), maskRB);
                    uint32x4_t dg = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskG6, g6), factor), 4), maskG6);
                    uint32x4_t c = vorrq_u32(vaddq_u32(rb, drb), vaddq_u32(g6, dg));
                    uint32x4_t r = vandq_u32(vshlq_n_u32(c, 18), maskR);
                    uint32x4_t g = vandq_u32(vshlq_n_u32(c, 2), maskG);
                    uint32x4_t b = vandq_u32(vshrq_n_u32(c, 14), maskB);
                    uint32x4_t rgb = vorrq_u32(vorrq_u32(r, g), b);
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb, vshrq_n_u32(vandq_u32(rgb, maskLo), 6)), alphaFF));
                }
            }
            else if (mode == 2)
            {
                u32 factor = regval & 0x1F;
                if (factor > 16) factor = 16;
                const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
                const uint32x4_t maskG6 = vdupq_n_u32(0x00003F00u);
                const uint32x4_t biasRB = vdupq_n_u32(0x000F000Fu);
                const uint32x4_t biasG = vdupq_n_u32(0x00000F00u);
                for (int i = 0; i < 256; i += 4)
                {
                    uint32x4_t val = vld1q_u32(&src[i]);
                    uint32x4_t rb = vandq_u32(val, maskRB);
                    uint32x4_t g6 = vandq_u32(val, maskG6);
                    uint32x4_t drb = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(rb, factor), biasRB), 4), maskRB);
                    uint32x4_t dg = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(g6, factor), biasG), 4), maskG6);
                    uint32x4_t c = vorrq_u32(vsubq_u32(rb, drb), vsubq_u32(g6, dg));
                    uint32x4_t r = vandq_u32(vshlq_n_u32(c, 18), maskR);
                    uint32x4_t g = vandq_u32(vshlq_n_u32(c, 2), maskG);
                    uint32x4_t b = vandq_u32(vshrq_n_u32(c, 14), maskB);
                    uint32x4_t rgb = vorrq_u32(vorrq_u32(r, g), b);
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb, vshrq_n_u32(vandq_u32(rgb, maskLo), 6)), alphaFF));
                }
            }
            else
            {
                for (int i = 0; i < 256; i += 8)
                {
                    uint32x4_t c0 = vld1q_u32(&src[i]);
                    uint32x4_t c1 = vld1q_u32(&src[i + 4]);
                    uint32x4_t rgb0 = vorrq_u32(vorrq_u32(vandq_u32(vshlq_n_u32(c0, 18), maskR), vandq_u32(vshlq_n_u32(c0, 2), maskG)), vandq_u32(vshrq_n_u32(c0, 14), maskB));
                    uint32x4_t rgb1 = vorrq_u32(vorrq_u32(vandq_u32(vshlq_n_u32(c1, 18), maskR), vandq_u32(vshlq_n_u32(c1, 2), maskG)), vandq_u32(vshrq_n_u32(c1, 14), maskB));
                    vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(rgb0, vshrq_n_u32(vandq_u32(rgb0, maskLo), 6)), alphaFF));
                    vst1q_u32(&dst[i + 4], vorrq_u32(vorrq_u32(rgb1, vshrq_n_u32(vandq_u32(rgb1, maskLo), 6)), alphaFF));
                }
            }
            return;
#else
            for (int i = 0; i < 256; i+=2)
                *(u64*)&dst[i] = *(u64*)&Output2D[1][i];
            if (!DisablePostProcess)
                ApplyMasterBrightness(GPU.MasterBrightnessB, dst);
            ExpandColor(dst);
            return;
#endif
        }
    }
}

void SoftRenderer::DoCapture(u32 line)
{
    u32 captureCnt = GPU.CaptureCnt;

    u32 width, height;
    u32 sz = (captureCnt >> 20) & 0x3;
    if (sz == 0)
    {
        width = 128;
        height = 128;
    }
    else
    {
        width = 256;
        height = 64 * sz;
    }

    if (line >= height)
        return;

    u32 dstvram = (captureCnt >> 16) & 0x3;
    if (!(GPU.VRAMMap_LCDC & (1<<dstvram)))
        return;

    u16* dst = (u16*)GPU.VRAM[dstvram];
    u32 dstaddr = (((captureCnt >> 18) & 0x3) << 14) + (line * width);
    dst += (dstaddr & 0xFFFF);

    u32* srcA;
    if (captureCnt & (1<<24))
        srcA = Output3D;
    else
        srcA = Output2D[0];

    u16* srcB = nullptr;
    if (captureCnt & (1<<25))
        srcB = GPU.DispFIFOBuffer;
    else
    {
        u32 dispcnt = GPU.GPU2D_A.DispCnt;
        u32 srcvram = (dispcnt >> 18) & 0x3;
        if (GPU.VRAMMap_LCDC & (1<<srcvram))
        {
            srcB = (u16*)GPU.VRAM[srcvram];

            u32 offset = line * 256;
            if (((dispcnt >> 16) & 0x3) != 2)
                offset += (((captureCnt >> 26) & 0x3) << 14);

            srcB += (offset & 0xFFFF);
        }
    }

    static_assert(VRAMDirtyGranularity == 512);
    GPU.VRAMDirty[dstvram][(dstaddr * 2) / VRAMDirtyGranularity] = true;
    GPU.VRAMDirtyBankMask |= (1u << dstvram);

    switch ((captureCnt >> 29) & 0x3)
    {
    case 0: // source A
        {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            const uint32x4_t m1F = vdupq_n_u32(0x1Fu);
            const uint32x4_t aMask = vdupq_n_u32(0xFF000000u);
            const uint32x4_t aBit = vdupq_n_u32(0x8000u);
            for (u32 i = 0; i < width; i += 4)
            {
                uint32x4_t val = vld1q_u32(&srcA[i]);
                uint32x4_t r = vandq_u32(vshrq_n_u32(val, 1), m1F);
                uint32x4_t g = vshlq_n_u32(vandq_u32(vshrq_n_u32(val, 9), m1F), 5);
                uint32x4_t b = vshlq_n_u32(vandq_u32(vshrq_n_u32(val, 17), m1F), 10);
                uint32x4_t a = vandq_u32(vtstq_u32(val, aMask), aBit);
                uint32x4_t out = vorrq_u32(vorrq_u32(r, g), vorrq_u32(b, a));
                vst1_u16(&dst[i], vmovn_u32(out));
            }
#else
            for (u32 i = 0; i < width; i++)
            {
                u32 val = srcA[i];

                u32 r = (val >> 1) & 0x1F;
                u32 g = (val >> 9) & 0x1F;
                u32 b = (val >> 17) & 0x1F;
                u32 a = ((val >> 24) != 0) ? 0x8000 : 0;

                dst[i] = r | (g << 5) | (b << 10) | a;
            }
#endif
        }
        break;

    case 1: // source B
        {
            if (srcB)
                memcpy(dst, srcB, width * sizeof(u16));
            else
                memset(dst, 0, width * sizeof(u16));
        }
        break;

    case 2: // sources A+B
    case 3:
        {
            u32 eva = captureCnt & 0x1F;
            u32 evb = (captureCnt >> 8) & 0x1F;

            // checkme
            if (eva > 16) eva = 16;
            if (evb > 16) evb = 16;

            if (srcB)
            {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
                const uint32x4_t m1F = vdupq_n_u32(0x1Fu);
                const uint32x4_t aMaskA = vdupq_n_u32(0xFF000000u);
                const uint32x4_t vEight = vdupq_n_u32(8u);
                const uint32x4_t vEva = vdupq_n_u32(eva);
                const uint32x4_t vEvb = vdupq_n_u32(evb);
                const uint32x4_t aKeepA = eva > 0 ? vdupq_n_u32(1u) : vdupq_n_u32(0u);
                const uint32x4_t aKeepB = evb > 0 ? vdupq_n_u32(1u) : vdupq_n_u32(0u);
                for (u32 i = 0; i < width; i += 4)
                {
                    uint32x4_t valA = vld1q_u32(&srcA[i]);
                    uint32x4_t aA = vshrq_n_u32(vtstq_u32(valA, aMaskA), 31);
                    uint32x4_t wA = vmulq_u32(aA, vEva);
                    uint32x4_t rA = vandq_u32(vshrq_n_u32(valA, 1), m1F);
                    uint32x4_t gA = vandq_u32(vshrq_n_u32(valA, 9), m1F);
                    uint32x4_t bA = vandq_u32(vshrq_n_u32(valA, 17), m1F);

                    uint32x4_t valB = vmovl_u16(vld1_u16(&srcB[i]));
                    uint32x4_t aB = vshrq_n_u32(valB, 15);
                    uint32x4_t wB = vmulq_u32(aB, vEvb);
                    uint32x4_t rB = vandq_u32(valB, m1F);
                    uint32x4_t gB = vandq_u32(vshrq_n_u32(valB, 5), m1F);
                    uint32x4_t bB = vandq_u32(vshrq_n_u32(valB, 10), m1F);

                    uint32x4_t rD = vminq_u32(vshrq_n_u32(vaddq_u32(vmlaq_u32(vmulq_u32(rA, wA), rB, wB), vEight), 4), m1F);
                    uint32x4_t gD = vminq_u32(vshrq_n_u32(vaddq_u32(vmlaq_u32(vmulq_u32(gA, wA), gB, wB), vEight), 4), m1F);
                    uint32x4_t bD = vminq_u32(vshrq_n_u32(vaddq_u32(vmlaq_u32(vmulq_u32(bA, wA), bB, wB), vEight), 4), m1F);
                    uint32x4_t aD = vshlq_n_u32(vorrq_u32(vandq_u32(aA, aKeepA), vandq_u32(aB, aKeepB)), 15);

                    uint32x4_t out = vorrq_u32(vorrq_u32(rD, vshlq_n_u32(gD, 5)), vorrq_u32(vshlq_n_u32(bD, 10), aD));
                    vst1_u16(&dst[i], vmovn_u32(out));
                }
#else
                for (u32 i = 0; i < width; i++)
                {
                    u32 val = srcA[i];

                    u32 rA = (val >> 1) & 0x1F;
                    u32 gA = (val >> 9) & 0x1F;
                    u32 bA = (val >> 17) & 0x1F;
                    u32 aA = ((val >> 24) != 0) ? 1 : 0;

                    val = srcB[i];

                    u32 rB = val & 0x1F;
                    u32 gB = (val >> 5) & 0x1F;
                    u32 bB = (val >> 10) & 0x1F;
                    u32 aB = val >> 15;

                    u32 rD = ((rA * aA * eva) + (rB * aB * evb) + 8) >> 4;
                    u32 gD = ((gA * aA * eva) + (gB * aB * evb) + 8) >> 4;
                    u32 bD = ((bA * aA * eva) + (bB * aB * evb) + 8) >> 4;
                    u32 aD = (eva>0 ? aA : 0) | (evb>0 ? aB : 0);

                    if (rD > 0x1F) rD = 0x1F;
                    if (gD > 0x1F) gD = 0x1F;
                    if (bD > 0x1F) bD = 0x1F;

                    dst[i] = rD | (gD << 5) | (bD << 10) | (aD << 15);
                }
#endif
            }
            else
            {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
                const uint32x4_t m1F = vdupq_n_u32(0x1Fu);
                const uint32x4_t aMaskA = vdupq_n_u32(0xFF000000u);
                const uint32x4_t vEight = vdupq_n_u32(8u);
                const uint32x4_t vEva = vdupq_n_u32(eva);
                const uint32x4_t aKeepA = eva > 0 ? vdupq_n_u32(1u) : vdupq_n_u32(0u);
                for (u32 i = 0; i < width; i += 4)
                {
                    uint32x4_t valA = vld1q_u32(&srcA[i]);
                    uint32x4_t aA = vshrq_n_u32(vtstq_u32(valA, aMaskA), 31);
                    uint32x4_t wA = vmulq_u32(aA, vEva);
                    uint32x4_t rA = vandq_u32(vshrq_n_u32(valA, 1), m1F);
                    uint32x4_t gA = vandq_u32(vshrq_n_u32(valA, 9), m1F);
                    uint32x4_t bA = vandq_u32(vshrq_n_u32(valA, 17), m1F);

                    uint32x4_t rD = vshrq_n_u32(vaddq_u32(vmulq_u32(rA, wA), vEight), 4);
                    uint32x4_t gD = vshrq_n_u32(vaddq_u32(vmulq_u32(gA, wA), vEight), 4);
                    uint32x4_t bD = vshrq_n_u32(vaddq_u32(vmulq_u32(bA, wA), vEight), 4);
                    uint32x4_t aD = vshlq_n_u32(vandq_u32(aA, aKeepA), 15);

                    uint32x4_t out = vorrq_u32(vorrq_u32(rD, vshlq_n_u32(gD, 5)), vorrq_u32(vshlq_n_u32(bD, 10), aD));
                    vst1_u16(&dst[i], vmovn_u32(out));
                }
#else
                for (u32 i = 0; i < width; i++)
                {
                    u32 val = srcA[i];

                    u32 rA = (val >> 1) & 0x1F;
                    u32 gA = (val >> 9) & 0x1F;
                    u32 bA = (val >> 17) & 0x1F;
                    u32 aA = ((val >> 24) != 0) ? 1 : 0;

                    u32 rD = ((rA * aA * eva) + 8) >> 4;
                    u32 gD = ((gA * aA * eva) + 8) >> 4;
                    u32 bD = ((bA * aA * eva) + 8) >> 4;
                    u32 aD = (eva>0 ? aA : 0);

                    dst[i] = rD | (gD << 5) | (bD << 10) | (aD << 15);
                }
#endif
            }
        }
        break;
    }
}

void SoftRenderer::ApplyMasterBrightness(u16 regval, u32* dst)
{
    u16 mode = regval >> 14;
    if (mode == 1)
    {
        // up
        u32 factor = regval & 0x1F;
        if (factor > 16) factor = 16;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
        const uint32x4_t maskG = vdupq_n_u32(0x00003F00u);
        const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
        for (int i = 0; i < 256; i += 4)
        {
            uint32x4_t val = vld1q_u32(&dst[i]);
            uint32x4_t rb = vandq_u32(val, maskRB);
            uint32x4_t g = vandq_u32(val, maskG);
            uint32x4_t drb = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskRB, rb), factor), 4), maskRB);
            uint32x4_t dg = vandq_u32(vshrq_n_u32(vmulq_n_u32(vsubq_u32(maskG, g), factor), 4), maskG);
            vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(vaddq_u32(rb, drb), vaddq_u32(g, dg)), alphaFF));
        }
#else
        for (int i = 0; i < 256; i++)
            dst[i] = ColorBrightnessUp(dst[i], factor, 0x0);
#endif
    }
    else if (mode == 2)
    {
        // down
        u32 factor = regval & 0x1F;
        if (factor > 16) factor = 16;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t maskRB = vdupq_n_u32(0x003F003Fu);
        const uint32x4_t maskG = vdupq_n_u32(0x00003F00u);
        const uint32x4_t biasRB = vdupq_n_u32(0x000F000Fu);
        const uint32x4_t biasG = vdupq_n_u32(0x00000F00u);
        const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
        for (int i = 0; i < 256; i += 4)
        {
            uint32x4_t val = vld1q_u32(&dst[i]);
            uint32x4_t rb = vandq_u32(val, maskRB);
            uint32x4_t g = vandq_u32(val, maskG);
            uint32x4_t drb = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(rb, factor), biasRB), 4), maskRB);
            uint32x4_t dg = vandq_u32(vshrq_n_u32(vaddq_u32(vmulq_n_u32(g, factor), biasG), 4), maskG);
            vst1q_u32(&dst[i], vorrq_u32(vorrq_u32(vsubq_u32(rb, drb), vsubq_u32(g, dg)), alphaFF));
        }
#else
        for (int i = 0; i < 256; i++)
            dst[i] = ColorBrightnessDown(dst[i], factor, 0xF);
#endif
    }
}

void SoftRenderer::ExpandColor(u32* dst)
{
    // convert to 32-bit BGRA
    // note: 32-bit RGBA would be more straightforward, but
    // BGRA seems to be more compatible (Direct2D soft, cairo...)
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint32x4_t maskR = vdupq_n_u32(0x00FC0000u);
    const uint32x4_t maskG = vdupq_n_u32(0x0000FC00u);
    const uint32x4_t maskB = vdupq_n_u32(0x000000FCu);
    const uint32x4_t maskLo = vdupq_n_u32(0x00C0C0C0u);
    const uint32x4_t alphaFF = vdupq_n_u32(0xFF000000u);
    for (int i = 0; i < 256; i += 4)
    {
        uint32x4_t c = vld1q_u32(&dst[i]);
        uint32x4_t r = vandq_u32(vshlq_n_u32(c, 18), maskR);
        uint32x4_t g = vandq_u32(vshlq_n_u32(c, 2), maskG);
        uint32x4_t b = vandq_u32(vshrq_n_u32(c, 14), maskB);
        uint32x4_t rgb = vorrq_u32(vorrq_u32(r, g), b);
        uint32x4_t out = vorrq_u32(vorrq_u32(rgb, vshrq_n_u32(vandq_u32(rgb, maskLo), 6)), alphaFF);
        vst1q_u32(&dst[i], out);
    }
#else
    for (int i = 0; i < 256; i+=2)
    {
        u64 c = *(u64*)&dst[i];

        u64 r = (c << 18) & 0xFC000000FC0000;
        u64 g = (c << 2) & 0xFC000000FC00;
        u64 b = (c >> 14) & 0xFC000000FC;
        c = r | g | b;

        *(u64*)&dst[i] = c | ((c & 0x00C0C0C000C0C0C0) >> 6) | 0xFF000000FF000000;
    }
#endif
}


bool SoftRenderer::GetFramebuffers(void** top, void** bottom)
{
    int frontbuf = BackBuffer ^ 1;
    *top = Framebuffer[frontbuf][0];
    *bottom = Framebuffer[frontbuf][1];
    return true;
}

}
