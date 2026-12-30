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

    Modified by PenguinDS (2026-12-15): added a runtime switch for edge marking.
*/

#include "GPU_Soft.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif
#include "NDS.h"
#include "GPU.h"

namespace melonDS
{

void RenderThreadFunc();


void SoftRenderer3D::PublishReadyScanlines(int count) noexcept
{
    ReadyScanlines.store(count, std::memory_order_seq_cst);
    if (ScanlineWaiter.load(std::memory_order_seq_cst))
    {
        std::lock_guard<std::mutex> lk(ScanlineWaitMutex);
        ScanlineWaitCv.notify_all();
    }
}

void SoftRenderer3D::EnsureBandWorkers(int workerCount)
{
    const int clamped = std::clamp(workerCount, 0, kMaxBandWorkers);
    for (int w = 0; w < clamped; ++w)
    {
        BandWorkerState& st = BandWorkers[w];
        if (st.Running.load(std::memory_order_relaxed))
            continue;
        if (!st.SemaStart) st.SemaStart = Platform::Semaphore_Create();
        if (!st.SemaDone) st.SemaDone = Platform::Semaphore_Create();
        Platform::Semaphore_Reset(st.SemaStart);
        Platform::Semaphore_Reset(st.SemaDone);
        if (st.PolygonList.size() < 2048)
            st.PolygonList.resize(2048);
        st.Running.store(true, std::memory_order_release);
        st.Thread = Platform::Thread_Create([this, w]() {
            BandThreadFunc(w);
        });
    }
}

void SoftRenderer3D::StopBandWorkers()
{
    for (int w = 0; w < kMaxBandWorkers; ++w)
    {
        BandWorkerState& st = BandWorkers[w];
        if (st.Running.load(std::memory_order_relaxed))
        {
            st.Running.store(false, std::memory_order_release);
            if (st.SemaStart) Platform::Semaphore_Post(st.SemaStart);
            if (st.Thread)
            {
                Platform::Thread_Wait(st.Thread);
                Platform::Thread_Free(st.Thread);
                st.Thread = nullptr;
            }
        }
    }
}

void SoftRenderer3D::StopRenderThread()
{
    if (RenderThreadRunning.load(std::memory_order_acquire))
    {
        // Tell the render thread to stop drawing new frames, and finish up the current one.
        RenderThreadRunning.store(false, std::memory_order_release);
        PublishReadyScanlines(192);

        {
            std::lock_guard<std::mutex> lk(RenderJobMutex);
            RenderJobStop = true;
            RenderJobPending = false;
        }
        RenderJobCv.notify_all();

        if (RenderThread)
        {
            Platform::Thread_Wait(RenderThread);
            Platform::Thread_Free(RenderThread);
            RenderThread = nullptr;
        }
        {
            std::lock_guard<std::mutex> lk(RenderJobMutex);
            RenderJobStop = false;
            RenderJobPending = false;
            RenderJobActive = false;
        }
    }
    // Detener el hilo auxiliar solo despues de que RenderThread haya salido:
    // asi RenderPolygons nunca queda esperando Sema_BandDone de un hilo muerto.
    StopBandWorkers();
}

void SoftRenderer3D::SetupRenderThread()
{
    if (Threaded)
    {
        if (!RenderThreadRunning.load(std::memory_order_acquire))
        {
            {
                std::lock_guard<std::mutex> lk(RenderJobMutex);
                RenderJobStop = false;
                RenderJobPending = false;
                RenderJobActive = false;
            }
            RenderThreadRunning.store(true, std::memory_order_release);
            RenderThread = Platform::Thread_Create([this]() {
                RenderThreadFunc();
            });
        }

        // Cancelar cualquier frame pendiente no iniciado y esperar de forma determinista a que
        // termine cualquier render en curso. Elimina la carrera de Semaphore_Reset/RenderThreadRendering.
        {
            std::unique_lock<std::mutex> lk(RenderJobMutex);
            RenderJobPending = false;
            RenderJobCv.wait(lk, [this]() {
                return !RenderJobActive || !RenderThreadRunning.load(std::memory_order_acquire);
            });
        }

        ReadyScanlines.store(0, std::memory_order_release);
    }
    else
    {
        StopRenderThread();
    }
}

void SoftRenderer3D::EnableRenderThread()
{
    if (Threaded)
    {
        ReadyScanlines.store(0, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(RenderJobMutex);
            if (!RenderThreadRunning.load(std::memory_order_acquire)) return;
            RenderJobPending = true;
        }
        RenderJobCv.notify_one();
    }
}

SoftRenderer3D::SoftRenderer3D(melonDS::GPU3D& gpu3D, SoftRenderer& parent) noexcept
    : Renderer3D(gpu3D), Parent(parent)
{
    DepthBuffer = std::make_unique<u32[]>(BufferSize * 2);

    AllowParallelBands.store(false, std::memory_order_relaxed);
    RenderThreadRunning = false;
    RenderThread = nullptr;
}

SoftRenderer3D::~SoftRenderer3D()
{
    StopRenderThread();

    for (auto& st : BandWorkers)
    {
        if (st.SemaStart) Platform::Semaphore_Free(st.SemaStart);
        if (st.SemaDone) Platform::Semaphore_Free(st.SemaDone);
        st.SemaStart = nullptr;
        st.SemaDone = nullptr;
    }
}

void SoftRenderer3D::Reset()
{
    // Detener/esperar al hilo de render antes de liberar texturas decodificadas
    // o limpiar buffers: un frame lanzado en el VBlank anterior puede seguir en curso.
    SetupRenderThread();

    memset(ColorBuffer, 0, BufferSize * 2 * 4);
    ApplyDepthMode();
    if (Depth16Active)
        memset(DepthBuffer16.get(), 0, BufferSize * 2 * sizeof(u16));
    else if (DepthBuffer)
        memset(DepthBuffer.get(), 0, BufferSize * 2 * sizeof(u32));
    memset(AttrBuffer, 0, BufferSize * 2 * 4);

    PrevIsShadowMask = false;
    FrameIdentical = false;
    BufferValid = false;

    for (int i = 0; i < 2048; i++)
    {
        PolygonList[i].DecodedTex.reset();
        PolygonList[i].DecodedTexPtr = nullptr;
        PolygonList[i].TexResolved = false;
    }
    LastRendererPolygonCount = 0;
    ClearTextureCache();

    EnableRenderThread();
}

void SoftRenderer3D::SetThreaded(bool threaded) noexcept
{
    if (Threaded != threaded)
    {
        Threaded = threaded;
        SetupRenderThread();
        // En un frame saltado no habra GetLine/FinishRendering que consuman este
        // render: lanzarlo dejaria tokens de semaforo descompensados.
        if (!Parent.IsCurrentFrameSkipped())
            EnableRenderThread();
    }
}

void SoftRenderer3D::SetAllowParallelBands(bool enabled) noexcept
{
    AllowParallelBands.store(enabled, std::memory_order_relaxed);
}

void SoftRenderer3D::SetMaxParallelBands(int maxBands) noexcept
{
    MaxParallelBands.store(std::clamp(maxBands, 1, kMaxBandWorkers + 1), std::memory_order_relaxed);
}

void SoftRenderer3D::SetEdgeMarkingEnabled(bool enabled) noexcept
{
    EdgeMarkingEnabled.store(enabled, std::memory_order_relaxed);
}

void SoftRenderer3D::SetDepth16Bit(bool enabled) noexcept
{
    Depth16Bit.store(enabled, std::memory_order_relaxed);
}

void SoftRenderer3D::SetTextureCacheBudget(size_t budgetBytes, size_t maxEntries, size_t recycleMaxEntries) noexcept
{
    std::lock_guard<std::mutex> lock(CacheMutex);
    CacheBudgetBytes = std::max<size_t>(budgetBytes, 512 * 1024);
    CacheMaxEntries = std::max<size_t>(maxEntries, 128);
    CacheRecycleMaxEntries = std::max<size_t>(recycleMaxEntries, 4);
    while (TexRecycleTotalCount > CacheRecycleMaxEntries)
    {
        bool popped = false;
        for (int b = static_cast<int>(kRecycleBuckets) - 1; b >= 0; --b)
        {
            if (!TexRecyclePools[b].empty())
            {
                TexRecyclePools[b].pop_back();
                --TexRecycleTotalCount;
                popped = true;
                break;
            }
        }
        if (!popped) break;
    }
}

void SoftRenderer3D::ApplyDepthMode()
{
    const bool want16 = Depth16Bit.load(std::memory_order_relaxed);
    if (want16 == Depth16Active && (want16 ? DepthBuffer16 != nullptr : DepthBuffer != nullptr))
        return;

    // Cambiar el buffer de profundidad mientras el hilo de render usa el anterior
    // seria un use-after-free. SetupRenderThread espera a que termine (o descarta
    // un render pendiente) y deja los semaforos listos para el siguiente frame.
    if (RenderThreadRunning.load(std::memory_order_relaxed))
        SetupRenderThread();

    // Llamado en Reset o al iniciar RenderFrame (el render anterior ya termino):
    // solo se conserva el buffer activo para ahorrar ~200 KB en gama baja.
    if (want16)
    {
        if (!DepthBuffer16)
            DepthBuffer16 = std::make_unique<u16[]>(BufferSize * 2);
        DepthBuffer.reset();
    }
    else
    {
        if (!DepthBuffer)
            DepthBuffer = std::make_unique<u32[]>(BufferSize * 2);
        DepthBuffer16.reset();
    }
    Depth16Active = want16;
    BufferValid = false;
}

namespace
{

inline u32 RGB5ToRGB6A5(u16 color, u8 alpha) noexcept
{
    // Debe coincidir exactamente con la conversion que hacia RenderPixel
    // sobre el color de 15 bits devuelto por TextureLookup.
    u32 r = (color & 0x1F) << 1;
    if (r) r++;
    u32 g = (color & 0x3E0) >> 4;
    if (g) g++;
    u32 b = (color & 0x7C00) >> 9;
    if (b) b++;
    return r | (g << 8) | (b << 16) | ((u32)alpha << 24);
}

inline u16 AverageColor(u16 color0, u16 color1) noexcept
{
    u32 r0 = color0 & 0x001F;
    u32 g0 = color0 & 0x03E0;
    u32 b0 = color0 & 0x7C00;
    u32 r1 = color1 & 0x001F;
    u32 g1 = color1 & 0x03E0;
    u32 b1 = color1 & 0x7C00;

    u32 r = (r0 + r1) >> 1;
    u32 g = ((g0 + g1) >> 1) & 0x03E0;
    u32 b = ((b0 + b1) >> 1) & 0x7C00;
    return (u16)(r | g | b);
}

inline u16 Color5of3(u16 color0, u16 color1) noexcept
{
    u32 r0 = color0 & 0x001F;
    u32 g0 = color0 & 0x03E0;
    u32 b0 = color0 & 0x7C00;
    u32 r1 = color1 & 0x001F;
    u32 g1 = color1 & 0x03E0;
    u32 b1 = color1 & 0x7C00;

    u32 r = (r0*5 + r1*3) >> 3;
    u32 g = ((g0*5 + g1*3) >> 3) & 0x03E0;
    u32 b = ((b0*5 + b1*3) >> 3) & 0x7C00;
    return (u16)(r | g | b);
}

inline u16 Color3of5(u16 color0, u16 color1) noexcept
{
    u32 r0 = color0 & 0x001F;
    u32 g0 = color0 & 0x03E0;
    u32 b0 = color0 & 0x7C00;
    u32 r1 = color1 & 0x001F;
    u32 g1 = color1 & 0x03E0;
    u32 b1 = color1 & 0x7C00;

    u32 r = (r0*3 + r1*5) >> 3;
    u32 g = ((g0*3 + g1*5) >> 3) & 0x03E0;
    u32 b = ((b0*3 + b1*5) >> 3) & 0x7C00;
    return (u16)(r | g | b);
}

// Marca los bloques sucios de 512 bytes que intersectan [addr, addr+size)
// con aritmetica modular sobre vramSize.
inline void MarkByteRange(u64* coverage, u32 addr, u32 size, u32 vramSize) noexcept
{
    if (!size) return;

    addr &= (vramSize - 1);
    while (size)
    {
        u32 chunk = size;
        u32 avail = vramSize - addr;
        if (chunk > avail) chunk = avail;

        u32 firstBlock = addr / VRAMDirtyGranularity;
        u32 lastBlock = (addr + chunk - 1) / VRAMDirtyGranularity;
        for (u32 block = firstBlock; block <= lastBlock; block++)
            coverage[block >> 6] |= (1ull << (block & 63));

        size -= chunk;
        addr = 0;
    }
}

int RecycleBucketForTexels(size_t texels) noexcept
{
    if (texels <= 1024) return 0;
    if (texels <= 4096) return 1;
    if (texels <= 16384) return 2;
    return -1;
}

} // namespace

void SoftRenderer3D::RecycleEntryLocked(std::shared_ptr<DecodedTexture>&& entry) noexcept
{
    if (!entry) return;
    const size_t cap = entry->Pixels.capacity();
    if (cap == 0 || cap > CacheRecycleMaxTexels || TexRecycleTotalCount >= CacheRecycleMaxEntries)
        return;
    const int bucket = RecycleBucketForTexels(cap);
    if (bucket < 0) return;
    TexRecyclePools[bucket].push_back(std::move(entry));
    ++TexRecycleTotalCount;
}

void SoftRenderer3D::ClearTextureCache() noexcept
{
    std::lock_guard<std::mutex> lock(CacheMutex);
    TexCache.clear();
    TexLru.clear();
    for (auto& pool : TexRecyclePools)
        pool.clear();
    TexRecycleTotalCount = 0;
    memset(TexCacheCoverageSummary, 0, sizeof(TexCacheCoverageSummary));
    memset(PalCacheCoverageSummary, 0, sizeof(PalCacheCoverageSummary));
    CoverageSummaryValid = true;
    TexCacheBytes = 0;
    CacheFrame = 0;
    CacheUseTick = 0;
    LastResolvedValid = false;
    LastResolvedPtr = nullptr;
    LastResolvedTex.reset();
    std::fill_n(L1TexFrame, kL1TexCacheSize, 0u);
    std::fill_n(L1TexPtr, kL1TexCacheSize, nullptr);
    L1TexHitsPending = 0;
}

void SoftRenderer3D::FlushL1TexCacheStats() noexcept
{
    if (L1TexHitsPending > 0)
    {
        TexCacheHits.fetch_add(L1TexHitsPending, std::memory_order_relaxed);
        L1TexHitsPending = 0;
    }
}

void SoftRenderer3D::InvalidateTextureCache(
    const NonStupidBitField<512*1024/VRAMDirtyGranularity>& textureDirty,
    const NonStupidBitField<128*1024/VRAMDirtyGranularity>& texPalDirty,
    bool textureChanged, bool texPalChanged)
{
    std::lock_guard<std::mutex> lock(CacheMutex);

    FlushL1TexCacheStats();
    CacheFrame++;
    LastResolvedValid = false;
    LastResolvedPtr = nullptr;
    LastResolvedTex.reset();
    std::fill_n(L1TexFrame, kL1TexCacheSize, 0u);
    std::fill_n(L1TexPtr, kL1TexCacheSize, nullptr);

    if (TexCache.empty() || (!textureChanged && !texPalChanged))
        return;

    constexpr u32 kTexWords = (512*1024/VRAMDirtyGranularity)/64;
    constexpr u32 kPalWords = (128*1024/VRAMDirtyGranularity)/64;

    if (CoverageSummaryValid)
    {
        bool anyOverlap = false;
        if (textureChanged)
        {
            for (u32 i = 0; i < kTexWords; i++)
            {
                if (TexCacheCoverageSummary[i] & textureDirty.Data[i])
                {
                    anyOverlap = true;
                    break;
                }
            }
        }
        if (!anyOverlap && texPalChanged)
        {
            for (u32 i = 0; i < kPalWords; i++)
            {
                if (PalCacheCoverageSummary[i] & texPalDirty.Data[i])
                {
                    anyOverlap = true;
                    break;
                }
            }
        }
        if (!anyOverlap)
            return;
    }

    // Reconstruir los resumenes con las entradas supervivientes en una sola pasada.
    u64 newTexSummary[kTexWords] {};
    u64 newPalSummary[kPalWords] {};

    for (auto it = TexCache.begin(); it != TexCache.end();)
    {
        const DecodedTexture& tex = *it->second;
        bool invalid = false;

        if (textureChanged)
        {
            for (u32 i = 0; i < kTexWords; i++)
            {
                if (tex.TexCoverage[i] & textureDirty.Data[i])
                {
                    invalid = true;
                    break;
                }
            }
        }

        if (!invalid && texPalChanged)
        {
            for (u32 i = 0; i < kPalWords; i++)
            {
                if (tex.PalCoverage[i] & texPalDirty.Data[i])
                {
                    invalid = true;
                    break;
                }
            }
        }

        if (invalid)
        {
            TexCacheBytes -= sizeof(DecodedTexture) + tex.Pixels.size() * sizeof(u32);
            TexLru.erase(tex.LruIt);
            if (it->second.use_count() == 1)
                RecycleEntryLocked(std::move(it->second));
            it = TexCache.erase(it);
            TexCacheInvalidations.fetch_add(1, std::memory_order_relaxed);
        }
        else
        {
            for (u32 i = 0; i < kTexWords; i++)
                newTexSummary[i] |= tex.TexCoverage[i];
            for (u32 i = 0; i < kPalWords; i++)
                newPalSummary[i] |= tex.PalCoverage[i];
            ++it;
        }
    }

    TexCacheBytesAtomic.store(TexCacheBytes, std::memory_order_relaxed);
    TexCacheEntriesAtomic.store(TexCache.size(), std::memory_order_relaxed);
    memcpy(TexCacheCoverageSummary, newTexSummary, sizeof(newTexSummary));
    memcpy(PalCacheCoverageSummary, newPalSummary, sizeof(newPalSummary));
    CoverageSummaryValid = true;
}

inline u32 SoftRenderer3D::SampleDecodedTexture(const DecodedTexView& tex, s16 s, s16 t) noexcept
{
    int ss = s >> 4;
    int tt = t >> 4;
    const u8 wrap = tex.WrapMode;
    // Ruta mas comun en DS 3D: repeat sin flip en potencia de 2 (cero ramas y sin multiplicacion).
    if (wrap == 0x0Au)
    {
        return tex.Pixels[(((tt & tex.HeightMask) << tex.WidthShift) | (ss & tex.WidthMask))];
    }

    const int width = tex.Width;
    const int height = tex.Height;
    const int widthMask = tex.WidthMask;
    const int heightMask = tex.HeightMask;

    if (wrap & 8u)
    {
        if (wrap & 4u)
            ss = (ss & width) ? (widthMask - (ss & widthMask)) : (ss & widthMask);
        else
            ss &= widthMask;
    }
    else
    {
        if (ss < 0) ss = 0;
        else if (ss >= width) ss = widthMask;
    }

    if (wrap & 2u)
    {
        if (wrap & 1u)
            tt = (tt & height) ? (heightMask - (tt & heightMask)) : (tt & heightMask);
        else
            tt &= heightMask;
    }
    else
    {
        if (tt < 0) tt = 0;
        else if (tt >= height) tt = heightMask;
    }

    return tex.Pixels[(tt << tex.WidthShift) | ss];
}

void SoftRenderer3D::DecodeTexture(DecodedTexture& tex, u32 texparam, u32 texpal) const
{
    const u32 fmt = (texparam >> 26) & 0x7;
    const u32 widthShift = 3u + ((texparam >> 20) & 0x7);
    const u32 width = 1u << widthShift;
    const u32 height = 8u << ((texparam >> 23) & 0x7);
    const u32 texelCount = width * height;
    const u32 base = (texparam & 0xFFFF) << 3;

    tex.Width = width;
    tex.Height = height;
    tex.WidthMask = width - 1u;
    tex.HeightMask = height - 1u;
    tex.WidthShift = static_cast<u8>(widthShift);
    tex.RepeatS = (texparam & (1u << 16)) != 0;
    tex.FlipS = (texparam & (1u << 18)) != 0;
    tex.RepeatT = (texparam & (1u << 17)) != 0;
    tex.FlipT = (texparam & (1u << 19)) != 0;
    tex.WrapMode =
        (tex.RepeatS ? 8u : 0u) |
        (tex.FlipS ? 4u : 0u) |
        (tex.RepeatT ? 2u : 0u) |
        (tex.FlipT ? 1u : 0u);
    tex.Pixels.resize(texelCount);
    memset(tex.TexCoverage, 0, sizeof(tex.TexCoverage));
    memset(tex.PalCoverage, 0, sizeof(tex.PalCoverage));

    u32* out = tex.Pixels.data();
    const u32 alpha0 = (texparam & (1u << 29)) ? 0u : 31u;

    switch (fmt)
    {
    case 1: // A3I5
        {
            const u32 palBase = texpal << 4;
            MarkByteRange(tex.TexCoverage, base, texelCount, 512*1024);
            MarkByteRange(tex.PalCoverage, palBase, 32*2, 128*1024);

            for (u32 y = 0; y < height; y++)
            {
                u32 row = y * width;
                u32 addr = base + row;
                for (u32 x = 0; x < width; x++)
                {
                    u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(addr + x);
                    u16 color = GPU.ReadVRAMFlat_TexPal<u16>(palBase + ((pixel & 0x1F) << 1));
                    u8 alpha = ((pixel >> 3) & 0x1C) + (pixel >> 6);
                    out[row + x] = RGB5ToRGB6A5(color, alpha);
                }
            }
        }
        break;

    case 2: // 4-color
        {
            const u32 palBase = texpal << 3;
            const u32 rowBytes = width >> 2;
            MarkByteRange(tex.TexCoverage, base, texelCount >> 2, 512*1024);
            MarkByteRange(tex.PalCoverage, palBase, 4*2, 128*1024);

            for (u32 y = 0; y < height; y++)
            {
                u32 row = y * width;
                u32 addr = base + y * rowBytes;
                for (u32 xb = 0; xb < rowBytes; xb++)
                {
                    u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(addr + xb);
                    u32* dst = out + row + (xb << 2);
                    for (u32 k = 0; k < 4; k++)
                    {
                        u32 idx = (pixel >> (k << 1)) & 0x3;
                        u16 color = GPU.ReadVRAMFlat_TexPal<u16>(palBase + (idx << 1));
                        u8 alpha = (idx == 0) ? (u8)alpha0 : (u8)31;
                        dst[k] = RGB5ToRGB6A5(color, alpha);
                    }
                }
            }
        }
        break;

    case 3: // 16-color
        {
            const u32 palBase = texpal << 4;
            const u32 rowBytes = width >> 1;
            MarkByteRange(tex.TexCoverage, base, texelCount >> 1, 512*1024);
            MarkByteRange(tex.PalCoverage, palBase, 16*2, 128*1024);

            for (u32 y = 0; y < height; y++)
            {
                u32 row = y * width;
                u32 addr = base + y * rowBytes;
                for (u32 xb = 0; xb < rowBytes; xb++)
                {
                    u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(addr + xb);
                    u32 idx0 = pixel & 0xF;
                    u32 idx1 = (pixel >> 4) & 0xF;
                    u16 color0 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + (idx0 << 1));
                    u16 color1 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + (idx1 << 1));
                    u32* dst = out + row + (xb << 1);
                    dst[0] = RGB5ToRGB6A5(color0, (idx0 == 0) ? (u8)alpha0 : (u8)31);
                    dst[1] = RGB5ToRGB6A5(color1, (idx1 == 0) ? (u8)alpha0 : (u8)31);
                }
            }
        }
        break;

    case 4: // 256-color
        {
            const u32 palBase = texpal << 4;
            MarkByteRange(tex.TexCoverage, base, texelCount, 512*1024);
            MarkByteRange(tex.PalCoverage, palBase, 256*2, 128*1024);

            for (u32 y = 0; y < height; y++)
            {
                u32 row = y * width;
                for (u32 x = 0; x < width; x++)
                {
                    u32 idx = row + x;
                    u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(base + idx);
                    u16 color = GPU.ReadVRAMFlat_TexPal<u16>(palBase + (pixel << 1));
                    u8 alpha = (pixel == 0) ? (u8)alpha0 : (u8)31;
                    out[idx] = RGB5ToRGB6A5(color, alpha);
                }
            }
        }
        break;

    case 5: // comprimido (bloques 4x4, 2bpp, texeles en slot0/2/3 y paleta auxiliar en slot1)
        {
            const u32 palBase = texpal << 4;

            for (u32 by = 0; by < height; by += 4)
            {
                for (u32 bx = 0; bx < width; bx += 4)
                {
                    u32 addr = (base + by * (width >> 2) + bx) & 0x7FFFF;
                    const bool inSlot1 = (addr >= 0x20000 && addr < 0x40000);

                    u32 slot1addr = 0x20000 + ((addr & 0x1FFFC) >> 1);
                    if (addr >= 0x40000)
                        slot1addr += 0x10000;

                    u16 palinfo = GPU.ReadVRAMFlat_Texture<u16>(slot1addr);
                    u32 paloffset = (palinfo & 0x3FFF) << 2;

                    if (!inSlot1)
                        MarkByteRange(tex.TexCoverage, addr, 4, 512*1024);
                    MarkByteRange(tex.TexCoverage, slot1addr, 2, 512*1024);
                    u32 palStart = (palBase + paloffset) & 0x1FFFF;
                    MarkByteRange(tex.PalCoverage, palStart, 8, 128*1024);

                    u16 color0 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + paloffset);
                    u16 color1 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + paloffset + 2);

                    u32 colors[4];
                    colors[0] = RGB5ToRGB6A5(color0, 31);
                    colors[1] = RGB5ToRGB6A5(color1, 31);

                    u32 mode = palinfo >> 14;
                    if (mode == 1)
                    {
                        colors[2] = RGB5ToRGB6A5(AverageColor(color0, color1), 31);
                        colors[3] = 0;
                    }
                    else if (mode == 3)
                    {
                        colors[2] = RGB5ToRGB6A5(Color5of3(color0, color1), 31);
                        colors[3] = RGB5ToRGB6A5(Color3of5(color0, color1), 31);
                    }
                    else if (mode == 2)
                    {
                        u16 color2 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + paloffset + 4);
                        u16 color3 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + paloffset + 6);
                        colors[2] = RGB5ToRGB6A5(color2, 31);
                        colors[3] = RGB5ToRGB6A5(color3, 31);
                    }
                    else
                    {
                        u16 color2 = GPU.ReadVRAMFlat_TexPal<u16>(palBase + paloffset + 4);
                        colors[2] = RGB5ToRGB6A5(color2, 31);
                        colors[3] = 0;
                    }

                    for (u32 j = 0; j < 4; j++)
                    {
                        u8 val = 0;
                        if (!inSlot1)
                            val = GPU.ReadVRAMFlat_Texture<u8>(addr + j);

                        u32* dst = out + (by + j) * width + bx;
                        dst[0] = colors[val & 0x3];
                        dst[1] = colors[(val >> 2) & 0x3];
                        dst[2] = colors[(val >> 4) & 0x3];
                        dst[3] = colors[(val >> 6) & 0x3];
                    }
                }
            }
        }
        break;

    case 6: // A5I3
        {
            const u32 palBase = texpal << 4;
            MarkByteRange(tex.TexCoverage, base, texelCount, 512*1024);
            MarkByteRange(tex.PalCoverage, palBase, 8*2, 128*1024);

            for (u32 y = 0; y < height; y++)
            {
                u32 row = y * width;
                for (u32 x = 0; x < width; x++)
                {
                    u32 idx = row + x;
                    u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(base + idx);
                    u16 color = GPU.ReadVRAMFlat_TexPal<u16>(palBase + ((pixel & 0x7) << 1));
                    u8 alpha = pixel >> 3;
                    out[idx] = RGB5ToRGB6A5(color, alpha);
                }
            }
        }
        break;

    case 7: // color directo
        {
            MarkByteRange(tex.TexCoverage, base, texelCount * 2, 512*1024);

            for (u32 idx = 0; idx < texelCount; idx++)
            {
                u16 color = GPU.ReadVRAMFlat_Texture<u16>(base + (idx << 1));
                u8 alpha = (color & 0x8000) ? (u8)31 : (u8)0;
                out[idx] = RGB5ToRGB6A5(color, alpha);
            }
        }
        break;

    default:
        break;
    }
}

const SoftRenderer3D::DecodedTexture* SoftRenderer3D::ResolveTextureFast(
    const Polygon* polygon, std::shared_ptr<const DecodedTexture>& outOwned)
{
    const u32 texparam = polygon->TexParam;
    const u32 fmt = (texparam >> 26) & 0x7;

    if (!(GPU3D.RenderDispCnt & (1u << 0)) || fmt == 0)
        return nullptr;

    const u32 width = 8u << ((texparam >> 20) & 0x7);
    const u32 height = 8u << ((texparam >> 23) & 0x7);
    if ((u64)width * height > CacheMaxTexels)
        return nullptr;

    const u32 texpal = polygon->TexPalette & 0x1FFFu;
    u32 normalized = texparam & 0x3FFFFFFFu;
    if (fmt != 2 && fmt != 3 && fmt != 4)
        normalized &= ~(1u << 29);

    u64 key = normalized;
    if (fmt != 7)
        key |= (u64)texpal << 32;

    if (LastResolvedValid && LastResolvedKey == key && LastResolvedFrame == CacheFrame && LastResolvedPtr)
    {
        ++L1TexHitsPending;
        return LastResolvedPtr;
    }

    const size_t l1Idx = static_cast<size_t>(key ^ (key >> 11) ^ (key >> 32)) & kL1TexCacheMask;
    if (L1TexFrame[l1Idx] == CacheFrame && L1TexKey[l1Idx] == key && L1TexPtr[l1Idx])
    {
        LastResolvedKey = key;
        LastResolvedFrame = CacheFrame;
        LastResolvedPtr = L1TexPtr[l1Idx];
        LastResolvedTex.reset();
        LastResolvedValid = true;
        ++L1TexHitsPending;
        return L1TexPtr[l1Idx];
    }

    const size_t texelCount = (size_t)width * height;
    const size_t entryCost = sizeof(DecodedTexture) + texelCount * sizeof(u32);
    const int recycleBucket = RecycleBucketForTexels(texelCount);
    std::shared_ptr<DecodedTexture> recycled;
    u32 frameNow = 0;
    {
        std::lock_guard<std::mutex> lock(CacheMutex);
        frameNow = CacheFrame;
        if (entryCost > CacheBudgetBytes)
            return nullptr;
        auto it = TexCache.find(key);
        if (it != TexCache.end())
        {
            if (it->second->LastFrame != CacheFrame)
            {
                it->second->LastFrame = CacheFrame;
                it->second->LastUse = ++CacheUseTick;
                TexLru.splice(TexLru.end(), TexLru, it->second->LruIt);
            }
            const DecodedTexture* raw = it->second.get();
            TexCacheHits.fetch_add(1, std::memory_order_relaxed);
            L1TexKey[l1Idx] = key;
            L1TexFrame[l1Idx] = CacheFrame;
            L1TexPtr[l1Idx] = raw;
            LastResolvedKey = key;
            LastResolvedFrame = CacheFrame;
            LastResolvedPtr = raw;
            LastResolvedTex.reset();
            LastResolvedValid = true;
            return raw;
        }
        TexCacheMisses.fetch_add(1, std::memory_order_relaxed);
        if (recycleBucket >= 0 && !TexRecyclePools[recycleBucket].empty())
        {
            recycled = std::move(TexRecyclePools[recycleBucket].back());
            TexRecyclePools[recycleBucket].pop_back();
            --TexRecycleTotalCount;
        }
    }

    auto entry = recycled ? std::move(recycled) : std::make_shared<DecodedTexture>();
    DecodeTexture(*entry, texparam, texpal);

    std::lock_guard<std::mutex> lock(CacheMutex);
    auto existing = TexCache.find(key);
    if (existing != TexCache.end())
    {
        if (existing->second->LastFrame != CacheFrame)
        {
            existing->second->LastFrame = CacheFrame;
            existing->second->LastUse = ++CacheUseTick;
            TexLru.splice(TexLru.end(), TexLru, existing->second->LruIt);
        }
        RecycleEntryLocked(std::move(entry));
        const DecodedTexture* raw = existing->second.get();
        L1TexKey[l1Idx] = key;
        L1TexFrame[l1Idx] = CacheFrame;
        L1TexPtr[l1Idx] = raw;
        LastResolvedKey = key;
        LastResolvedFrame = CacheFrame;
        LastResolvedPtr = raw;
        LastResolvedTex.reset();
        LastResolvedValid = true;
        return raw;
    }

    while (TexCacheBytes + entryCost > CacheBudgetBytes || TexCache.size() >= CacheMaxEntries)
    {
        if (TexLru.empty())
        {
            outOwned = entry;
            LastResolvedKey = key;
            LastResolvedFrame = frameNow;
            LastResolvedPtr = entry.get();
            LastResolvedTex = entry;
            LastResolvedValid = true;
            return entry.get();
        }
        auto lit = TexLru.begin();
        auto vit = TexCache.find(*lit);
        if (vit == TexCache.end())
        {
            TexLru.pop_front();
            continue;
        }
        if (vit->second->LastFrame == CacheFrame)
        {
            outOwned = entry;
            LastResolvedKey = key;
            LastResolvedFrame = frameNow;
            LastResolvedPtr = entry.get();
            LastResolvedTex = entry;
            LastResolvedValid = true;
            return entry.get();
        }
        TexCacheBytes -= sizeof(DecodedTexture) + vit->second->Pixels.size() * sizeof(u32);
        if (vit->second.use_count() == 1)
            RecycleEntryLocked(std::move(vit->second));
        TexCache.erase(vit);
        TexLru.pop_front();
        TexCacheEvictions.fetch_add(1, std::memory_order_relaxed);
    }

    entry->LastFrame = CacheFrame;
    entry->LastUse = ++CacheUseTick;
    TexCacheBytes += entryCost;
    constexpr u32 kTexWords = (512*1024/VRAMDirtyGranularity)/64;
    constexpr u32 kPalWords = (128*1024/VRAMDirtyGranularity)/64;
    for (u32 i = 0; i < kTexWords; i++)
        TexCacheCoverageSummary[i] |= entry->TexCoverage[i];
    for (u32 i = 0; i < kPalWords; i++)
        PalCacheCoverageSummary[i] |= entry->PalCoverage[i];
    TexLru.push_back(key);
    entry->LruIt = std::prev(TexLru.end());
    const DecodedTexture* raw = entry.get();
    TexCache.emplace(key, std::move(entry));
    TexCacheBytesAtomic.store(TexCacheBytes, std::memory_order_relaxed);
    TexCacheEntriesAtomic.store(TexCache.size(), std::memory_order_relaxed);

    L1TexKey[l1Idx] = key;
    L1TexFrame[l1Idx] = CacheFrame;
    L1TexPtr[l1Idx] = raw;
    LastResolvedKey = key;
    LastResolvedFrame = CacheFrame;
    LastResolvedPtr = raw;
    LastResolvedTex.reset();
    LastResolvedValid = true;
    return raw;
}

std::shared_ptr<SoftRenderer3D::DecodedTexture> SoftRenderer3D::ResolveTexture(const Polygon* polygon)
{
    const u32 texparam = polygon->TexParam;
    const u32 fmt = (texparam >> 26) & 0x7;

    if (!(GPU3D.RenderDispCnt & (1u << 0)) || fmt == 0)
        return nullptr;

    const u32 width = 8u << ((texparam >> 20) & 0x7);
    const u32 height = 8u << ((texparam >> 23) & 0x7);
    if ((u64)width * height > CacheMaxTexels)
        return nullptr;

    // El registro TexPalette solo usa los 13 bits bajos (el resto se enmascara
    // al leer la paleta); normalizarlo evita claves duplicadas tras un savestate.
    const u32 texpal = polygon->TexPalette & 0x1FFFu;
    u32 normalized = texparam & 0x3FFFFFFFu;
    if (fmt != 2 && fmt != 3 && fmt != 4)
        normalized &= ~(1u << 29);

    u64 key = normalized;
    if (fmt != 7)
        key |= (u64)texpal << 32;

    if (LastResolvedValid && LastResolvedKey == key && LastResolvedFrame == CacheFrame && LastResolvedTex)
        return std::const_pointer_cast<DecodedTexture>(LastResolvedTex);

    const size_t texelCount = (size_t)width * height;
    const size_t entryCost = sizeof(DecodedTexture) + texelCount * sizeof(u32);
    const int recycleBucket = RecycleBucketForTexels(texelCount);
    std::shared_ptr<DecodedTexture> recycled;
    u32 frameNow = 0;
    {
        std::lock_guard<std::mutex> lock(CacheMutex);
        frameNow = CacheFrame;
        if (entryCost > CacheBudgetBytes)
            return nullptr;
        auto it = TexCache.find(key);
        if (it != TexCache.end())
        {
            if (it->second->LastFrame != CacheFrame)
            {
                it->second->LastFrame = CacheFrame;
                it->second->LastUse = ++CacheUseTick;
                TexLru.splice(TexLru.end(), TexLru, it->second->LruIt);
            }
            TexCacheHits.fetch_add(1, std::memory_order_relaxed);
            LastResolvedKey = key;
            LastResolvedFrame = CacheFrame;
            LastResolvedTex = it->second;
            LastResolvedValid = true;
            return it->second;
        }
        TexCacheMisses.fetch_add(1, std::memory_order_relaxed);
        if (recycleBucket >= 0 && !TexRecyclePools[recycleBucket].empty())
        {
            recycled = std::move(TexRecyclePools[recycleBucket].back());
            TexRecyclePools[recycleBucket].pop_back();
            --TexRecycleTotalCount;
        }
    }

    // Decodificar fuera del mutex reutilizando un buffer del pool de su clase de tamano.
    auto entry = recycled ? std::move(recycled) : std::make_shared<DecodedTexture>();
    DecodeTexture(*entry, texparam, texpal);

    std::lock_guard<std::mutex> lock(CacheMutex);
    auto existing = TexCache.find(key);
    if (existing != TexCache.end())
    {
        if (existing->second->LastFrame != CacheFrame)
        {
            existing->second->LastFrame = CacheFrame;
            existing->second->LastUse = ++CacheUseTick;
            TexLru.splice(TexLru.end(), TexLru, existing->second->LruIt);
        }
        RecycleEntryLocked(std::move(entry));
        LastResolvedKey = key;
        LastResolvedFrame = CacheFrame;
        LastResolvedTex = existing->second;
        LastResolvedValid = true;
        return existing->second;
    }

    // Presupuesto acotado: solo se expulsan entradas de frames anteriores.
    // Si el frame actual llena el presupuesto, devolvemos igualmente la textura
    // ya decodificada (sin guardarla en el cache) para evitar caer a TextureLookup
    // por pixel y sin desperdiciar el trabajo de decodificacion.
    while (TexCacheBytes + entryCost > CacheBudgetBytes || TexCache.size() >= CacheMaxEntries)
    {
        if (TexLru.empty())
        {
            LastResolvedKey = key;
            LastResolvedFrame = frameNow;
            LastResolvedTex = entry;
            LastResolvedValid = true;
            return entry;
        }
        auto lit = TexLru.begin();
        auto vit = TexCache.find(*lit);
        if (vit == TexCache.end())
        {
            TexLru.pop_front();
            continue;
        }
        if (vit->second->LastFrame == CacheFrame)
        {
            LastResolvedKey = key;
            LastResolvedFrame = frameNow;
            LastResolvedTex = entry;
            LastResolvedValid = true;
            return entry;
        }
        TexCacheBytes -= sizeof(DecodedTexture) + vit->second->Pixels.size() * sizeof(u32);
        if (vit->second.use_count() == 1)
            RecycleEntryLocked(std::move(vit->second));
        TexCache.erase(vit);
        TexLru.pop_front();
        TexCacheEvictions.fetch_add(1, std::memory_order_relaxed);
    }

    entry->LastFrame = CacheFrame;
    entry->LastUse = ++CacheUseTick;
    TexCacheBytes += entryCost;
    constexpr u32 kTexWords = (512*1024/VRAMDirtyGranularity)/64;
    constexpr u32 kPalWords = (128*1024/VRAMDirtyGranularity)/64;
    for (u32 i = 0; i < kTexWords; i++)
        TexCacheCoverageSummary[i] |= entry->TexCoverage[i];
    for (u32 i = 0; i < kPalWords; i++)
        PalCacheCoverageSummary[i] |= entry->PalCoverage[i];
    TexLru.push_back(key);
    entry->LruIt = std::prev(TexLru.end());
    TexCache.emplace(key, entry);
    TexCacheBytesAtomic.store(TexCacheBytes, std::memory_order_relaxed);
    TexCacheEntriesAtomic.store(TexCache.size(), std::memory_order_relaxed);

    LastResolvedKey = key;
    LastResolvedFrame = CacheFrame;
    LastResolvedTex = entry;
    LastResolvedValid = true;
    return entry;
}

void SoftRenderer3D::TextureLookup(u32 texparam, u32 texpal, s16 s, s16 t, u16* color, u8* alpha) const
{
    // TODO: consider using texture cache
    // however, I like the idea of having a "hardware accurate" path

    u32 vramaddr = (texparam & 0xFFFF) << 3;

    s32 width = 8 << ((texparam >> 20) & 0x7);
    s32 height = 8 << ((texparam >> 23) & 0x7);

    s >>= 4;
    t >>= 4;

    // texture wrapping
    // TODO: optimize this somehow
    // testing shows that it's hardly worth optimizing, actually

    if (texparam & (1<<16))
    {
        if (texparam & (1<<18))
        {
            if (s & width) s = (width-1) - (s & (width-1));
            else           s = (s & (width-1));
        }
        else
            s &= width-1;
    }
    else
    {
        if (s < 0) s = 0;
        else if (s >= width) s = width-1;
    }

    if (texparam & (1<<17))
    {
        if (texparam & (1<<19))
        {
            if (t & height) t = (height-1) - (t & (height-1));
            else            t = (t & (height-1));
        }
        else
            t &= height-1;
    }
    else
    {
        if (t < 0) t = 0;
        else if (t >= height) t = height-1;
    }

    u8 alpha0;
    if (texparam & (1<<29)) alpha0 = 0;
    else                    alpha0 = 31;

    switch ((texparam >> 26) & 0x7)
    {
    case 1: // A3I5
        {
            vramaddr += ((t * width) + s);
            u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);

            texpal <<= 4;
            *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + ((pixel&0x1F)<<1));
            *alpha = ((pixel >> 3) & 0x1C) + (pixel >> 6);
        }
        break;

    case 2: // 4-color
        {
            vramaddr += (((t * width) + s) >> 2);
            u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);
            pixel >>= ((s & 0x3) << 1);
            pixel &= 0x3;

            texpal <<= 3;
            *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + (pixel<<1));
            *alpha = (pixel==0) ? alpha0 : 31;
        }
        break;

    case 3: // 16-color
        {
            vramaddr += (((t * width) + s) >> 1);
            u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);
            if (s & 0x1) pixel >>= 4;
            else         pixel &= 0xF;

            texpal <<= 4;
            *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + (pixel<<1));
            *alpha = (pixel==0) ? alpha0 : 31;
        }
        break;

    case 4: // 256-color
        {
            vramaddr += ((t * width) + s);
            u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);

            texpal <<= 4;
            *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + (pixel<<1));
            *alpha = (pixel==0) ? alpha0 : 31;
        }
        break;

    case 5: // compressed
        {
            vramaddr += ((t & 0x3FC) * (width>>2)) + (s & 0x3FC);
            vramaddr += (t & 0x3);
            vramaddr &= 0x7FFFF; // address used for all calcs wraps around after slot 3

            u32 slot1addr = 0x20000 + ((vramaddr & 0x1FFFC) >> 1);
            if (vramaddr >= 0x40000)
                slot1addr += 0x10000;

            u8 val;
            if (vramaddr >= 0x20000 && vramaddr < 0x40000) // reading slot 1 for texels should always read 0
                val = 0;
            else
            {
                val = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);
                val >>= (2 * (s & 0x3));
            }

            u16 palinfo = GPU.ReadVRAMFlat_Texture<u16>(slot1addr);
            u32 paloffset = (palinfo & 0x3FFF) << 2;
            texpal <<= 4;

            switch (val & 0x3)
            {
            case 0:
                *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset);
                *alpha = 31;
                break;

            case 1:
                *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 2);
                *alpha = 31;
                break;

            case 2:
                if ((palinfo >> 14) == 1)
                {
                    u16 color0 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset);
                    u16 color1 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 2);

                    u32 r0 = color0 & 0x001F;
                    u32 g0 = color0 & 0x03E0;
                    u32 b0 = color0 & 0x7C00;
                    u32 r1 = color1 & 0x001F;
                    u32 g1 = color1 & 0x03E0;
                    u32 b1 = color1 & 0x7C00;

                    u32 r = (r0 + r1) >> 1;
                    u32 g = ((g0 + g1) >> 1) & 0x03E0;
                    u32 b = ((b0 + b1) >> 1) & 0x7C00;

                    *color = r | g | b;
                }
                else if ((palinfo >> 14) == 3)
                {
                    u16 color0 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset);
                    u16 color1 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 2);

                    u32 r0 = color0 & 0x001F;
                    u32 g0 = color0 & 0x03E0;
                    u32 b0 = color0 & 0x7C00;
                    u32 r1 = color1 & 0x001F;
                    u32 g1 = color1 & 0x03E0;
                    u32 b1 = color1 & 0x7C00;

                    u32 r = (r0*5 + r1*3) >> 3;
                    u32 g = ((g0*5 + g1*3) >> 3) & 0x03E0;
                    u32 b = ((b0*5 + b1*3) >> 3) & 0x7C00;

                    *color = r | g | b;
                }
                else
                    *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 4);
                *alpha = 31;
                break;

            case 3:
                if ((palinfo >> 14) == 2)
                {
                    *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 6);
                    *alpha = 31;
                }
                else if ((palinfo >> 14) == 3)
                {
                    u16 color0 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset);
                    u16 color1 = GPU.ReadVRAMFlat_TexPal<u16>(texpal + paloffset + 2);

                    u32 r0 = color0 & 0x001F;
                    u32 g0 = color0 & 0x03E0;
                    u32 b0 = color0 & 0x7C00;
                    u32 r1 = color1 & 0x001F;
                    u32 g1 = color1 & 0x03E0;
                    u32 b1 = color1 & 0x7C00;

                    u32 r = (r0*3 + r1*5) >> 3;
                    u32 g = ((g0*3 + g1*5) >> 3) & 0x03E0;
                    u32 b = ((b0*3 + b1*5) >> 3) & 0x7C00;

                    *color = r | g | b;
                    *alpha = 31;
                }
                else
                {
                    *color = 0;
                    *alpha = 0;
                }
                break;
            }
        }
        break;

    case 6: // A5I3
        {
            vramaddr += ((t * width) + s);
            u8 pixel = GPU.ReadVRAMFlat_Texture<u8>(vramaddr);

            texpal <<= 4;
            *color = GPU.ReadVRAMFlat_TexPal<u16>(texpal + ((pixel&0x7)<<1));
            *alpha = (pixel >> 3);
        }
        break;

    case 7: // direct color
        {
            vramaddr += (((t * width) + s) << 1);
            *color = GPU.ReadVRAMFlat_Texture<u16>(vramaddr);
            *alpha = (*color & 0x8000) ? 31 : 0;
        }
        break;
    }
}

// depth test is 'less or equal' instead of 'less than' under the following conditions:
// * when drawing a front-facing pixel over an opaque back-facing pixel
// * when drawing wireframe edges, under certain conditions (TODO)
//
// range is different based on depth-buffering mode
// Z-buffering: +-0x200
// W-buffering: +-0xFF

bool DepthTest_Equal_Z(s32 dstz, s32 z, u32 dstattr)
{
    s32 diff = dstz - z;
    if ((u32)(diff + 0x200) <= 0x400)
        return true;

    return false;
}

bool DepthTest_Equal_W(s32 dstz, s32 z, u32 dstattr)
{
    s32 diff = dstz - z;
    if ((u32)(diff + 0xFF) <= 0x1FE)
        return true;

    return false;
}

bool DepthTest_LessThan(s32 dstz, s32 z, u32 dstattr)
{
    if (z < dstz)
        return true;

    return false;
}

bool DepthTest_LessThan_FrontFacing(s32 dstz, s32 z, u32 dstattr)
{
    if ((dstattr & 0x00400010) == 0x00000010) // opaque, back facing
    {
        if (z <= dstz)
            return true;
    }
    else
    {
        if (z < dstz)
            return true;
    }

    return false;
}

// Select the depth test mode once per polygon/scanline and specialize the rasterizer
// on it, so the per-pixel depth test is inlined instead of going through a function pointer.
inline int GetDepthTestMode(const Polygon* polygon)
{
    if (polygon->Attr & (1<<14))
        return polygon->WBuffer ? 1 : 0;
    if (polygon->FacingView)
        return 3;
    return 2;
}

template<int DT>
static inline bool DepthTest_ByMode(s32 dstz, s32 z, u32 dstattr)
{
    if constexpr (DT == 0) return DepthTest_Equal_Z(dstz, z, dstattr);
    else if constexpr (DT == 1) return DepthTest_Equal_W(dstz, z, dstattr);
    else if constexpr (DT == 2) return DepthTest_LessThan(dstz, z, dstattr);
    else return DepthTest_LessThan_FrontFacing(dstz, z, dstattr);
}

u32 SoftRenderer3D::AlphaBlend(u32 srccolor, u32 dstcolor, u32 alpha) const noexcept
{
    u32 dstalpha = dstcolor >> 24;

    if (dstalpha == 0)
        return srccolor;

    u32 rgb = srccolor & 0x003F3F3Fu;

    if (GPU3D.RenderDispCnt & (1<<3))
    {
        // SWAR en R/B (bits 0..5 y 16..21): 63 * 32 = 2016 (< 2^11), no hay acarreo entre canales.
        const u32 a = alpha + 1u;
        const u32 invA = 32u - a;
        const u32 srcRB = srccolor & 0x003F003Fu;
        const u32 dstRB = dstcolor & 0x003F003Fu;
        const u32 srcG = (srccolor >> 8) & 0x3Fu;
        const u32 dstG = (dstcolor >> 8) & 0x3Fu;

        const u32 outRB = ((srcRB * a + dstRB * invA) >> 5) & 0x003F003Fu;
        const u32 outG = (srcG * a + dstG * invA) >> 5;
        rgb = outRB | (outG << 8);
    }

    if (alpha > dstalpha)
        dstalpha = alpha;

    return rgb | (dstalpha << 24);
}

u32 SoftRenderer3D::RenderPixel(const Polygon* polygon, const DecodedTexView& texView, u8 vr, u8 vg, u8 vb, s16 s, s16 t) const
{
    u8 r, g, b, a;

    u32 blendmode = (polygon->Attr >> 4) & 0x3;
    u32 polyalpha = (polygon->Attr >> 16) & 0x1F;
    bool wireframe = (polyalpha == 0);

    if (blendmode == 2)
    {
        if (GPU3D.RenderDispCnt & (1<<1))
        {
            // highlight mode: color is calculated normally
            // except all vertex color components are set
            // to the red component
            // the toon color is added to the final color

            vg = vr;
            vb = vr;
        }
        else
        {
            // toon mode: vertex color is replaced by toon color

            u16 tooncolor = GPU3D.RenderToonTable[vr >> 1];

            vr = (tooncolor << 1) & 0x3E; if (vr) vr++;
            vg = (tooncolor >> 4) & 0x3E; if (vg) vg++;
            vb = (tooncolor >> 9) & 0x3E; if (vb) vb++;
        }
    }

    if ((GPU3D.RenderDispCnt & (1<<0)) && (((polygon->TexParam >> 26) & 0x7) != 0))
    {
        u8 tr, tg, tb, talpha;
        if (texView.Pixels)
        {
            u32 tcolor = SampleDecodedTexture(texView, s, t);
            tr = tcolor & 0xFF;
            tg = (tcolor >> 8) & 0xFF;
            tb = (tcolor >> 16) & 0xFF;
            talpha = (tcolor >> 24) & 0xFF;
        }
        else
        {
            u16 tcolor;
            TextureLookup(polygon->TexParam, polygon->TexPalette, s, t, &tcolor, &talpha);

            tr = (tcolor << 1) & 0x3E; if (tr) tr++;
            tg = (tcolor >> 4) & 0x3E; if (tg) tg++;
            tb = (tcolor >> 9) & 0x3E; if (tb) tb++;
        }

        if (blendmode & 0x1)
        {
            // decal

            if (talpha == 0)
            {
                r = vr;
                g = vg;
                b = vb;
            }
            else if (talpha == 31)
            {
                r = tr;
                g = tg;
                b = tb;
            }
            else
            {
                r = ((tr * talpha) + (vr * (31-talpha))) >> 5;
                g = ((tg * talpha) + (vg * (31-talpha))) >> 5;
                b = ((tb * talpha) + (vb * (31-talpha))) >> 5;
            }
            a = polyalpha;
        }
        else
        {
            // modulate

            r = ((tr+1) * (vr+1) - 1) >> 6;
            g = ((tg+1) * (vg+1) - 1) >> 6;
            b = ((tb+1) * (vb+1) - 1) >> 6;
            a = ((talpha+1) * (polyalpha+1) - 1) >> 5;
        }
    }
    else
    {
        r = vr;
        g = vg;
        b = vb;
        a = polyalpha;
    }

    if ((blendmode == 2) && (GPU3D.RenderDispCnt & (1<<1)))
    {
        u16 tooncolor = GPU3D.RenderToonTable[vr >> 1];

        vr = (tooncolor << 1) & 0x3E; if (vr) vr++;
        vg = (tooncolor >> 4) & 0x3E; if (vg) vg++;
        vb = (tooncolor >> 9) & 0x3E; if (vb) vb++;

        r += vr;
        g += vg;
        b += vb;

        if (r > 63) r = 63;
        if (g > 63) g = 63;
        if (b > 63) b = 63;
    }

    // checkme: can wireframe polygons use texture alpha?
    if (wireframe) a = 31;

    return r | (g << 8) | (b << 16) | (a << 24);
}

template<bool D16>
void SoftRenderer3D::PlotTranslucentPixel(u32 pixeladdr, u32 color, u32 z, u32 polyattr, u32 shadow)
{
    u32 dstattr = AttrBuffer[pixeladdr];
    u32 attr = (polyattr & 0xE0F0) | ((polyattr >> 8) & 0xFF0000) | (1<<22) | (dstattr & 0xFF001F0F);

    if (shadow)
    {
        // for shadows, opaque pixels are also checked
        if (dstattr & (1<<22))
        {
            if ((dstattr & 0x007F0000) == (attr & 0x007F0000))
                return;
        }
        else
        {
            if ((dstattr & 0x3F000000) == (polyattr & 0x3F000000))
                return;
        }
    }
    else
    {
        // skip if translucent polygon IDs are equal
        if ((dstattr & 0x007F0000) == (attr & 0x007F0000))
            return;
    }

    // fog flag
    if (!(dstattr & (1<<15)))
        attr &= ~(1<<15);

    color = AlphaBlend(color, ColorBuffer[pixeladdr], color>>24);

    if (z != -1)
        WriteDepth<D16>(pixeladdr, z);

    ColorBuffer[pixeladdr] = color;
    AttrBuffer[pixeladdr] = attr;
}

void SoftRenderer3D::SetupPolygonLeftEdge(SoftRenderer3D::RendererPolygon* rp, s32 y) const
{
    Polygon* polygon = rp->PolyData;

    while (y >= polygon->Vertices[rp->NextVL]->FinalPosition[1] && rp->CurVL != polygon->VBottom)
    {
        rp->CurVL = rp->NextVL;

        if (polygon->FacingView)
        {
            rp->NextVL = rp->CurVL + 1;
            if (rp->NextVL >= polygon->NumVertices)
                rp->NextVL = 0;
        }
        else
        {
            rp->NextVL = rp->CurVL - 1;
            if ((s32)rp->NextVL < 0)
                rp->NextVL = polygon->NumVertices - 1;
        }
    }

    rp->XL = rp->SlopeL.Setup(polygon->Vertices[rp->CurVL]->FinalPosition[0], polygon->Vertices[rp->NextVL]->FinalPosition[0],
                              polygon->Vertices[rp->CurVL]->FinalPosition[1], polygon->Vertices[rp->NextVL]->FinalPosition[1],
                              polygon->FinalW[rp->CurVL], polygon->FinalW[rp->NextVL], y, polygon->WBuffer);
}

void SoftRenderer3D::SetupPolygonRightEdge(SoftRenderer3D::RendererPolygon* rp, s32 y) const
{
    Polygon* polygon = rp->PolyData;

    while (y >= polygon->Vertices[rp->NextVR]->FinalPosition[1] && rp->CurVR != polygon->VBottom)
    {
        rp->CurVR = rp->NextVR;

        if (polygon->FacingView)
        {
            rp->NextVR = rp->CurVR - 1;
            if ((s32)rp->NextVR < 0)
                rp->NextVR = polygon->NumVertices - 1;
        }
        else
        {
            rp->NextVR = rp->CurVR + 1;
            if (rp->NextVR >= polygon->NumVertices)
                rp->NextVR = 0;
        }
    }

    rp->XR = rp->SlopeR.Setup(polygon->Vertices[rp->CurVR]->FinalPosition[0], polygon->Vertices[rp->NextVR]->FinalPosition[0],
                              polygon->Vertices[rp->CurVR]->FinalPosition[1], polygon->Vertices[rp->NextVR]->FinalPosition[1],
                              polygon->FinalW[rp->CurVR], polygon->FinalW[rp->NextVR], y, polygon->WBuffer);
}

void SoftRenderer3D::SetupPolygon(SoftRenderer3D::RendererPolygon* rp, Polygon* polygon) const
{
    u32 nverts = polygon->NumVertices;

    u32 vtop = polygon->VTop, vbot = polygon->VBottom;
    s32 ytop = polygon->YTop, ybot = polygon->YBottom;

    rp->PolyData = polygon;
    rp->DecodedTex.reset();
    rp->DecodedTexPtr = nullptr;
    rp->TexResolved = false;

    rp->CurVL = vtop;
    rp->CurVR = vtop;

    if (polygon->FacingView)
    {
        rp->NextVL = rp->CurVL + 1;
        if (rp->NextVL >= nverts) rp->NextVL = 0;
        rp->NextVR = rp->CurVR - 1;
        if ((s32)rp->NextVR < 0) rp->NextVR = nverts - 1;
    }
    else
    {
        rp->NextVL = rp->CurVL - 1;
        if ((s32)rp->NextVL < 0) rp->NextVL = nverts - 1;
        rp->NextVR = rp->CurVR + 1;
        if (rp->NextVR >= nverts) rp->NextVR = 0;
    }

    if (ybot == ytop)
    {
        vtop = 0; vbot = 0;
        int i;

        i = 1;
        if (polygon->Vertices[i]->FinalPosition[0] < polygon->Vertices[vtop]->FinalPosition[0]) vtop = i;
        if (polygon->Vertices[i]->FinalPosition[0] > polygon->Vertices[vbot]->FinalPosition[0]) vbot = i;

        i = nverts - 1;
        if (polygon->Vertices[i]->FinalPosition[0] < polygon->Vertices[vtop]->FinalPosition[0]) vtop = i;
        if (polygon->Vertices[i]->FinalPosition[0] > polygon->Vertices[vbot]->FinalPosition[0]) vbot = i;

        rp->CurVL = vtop; rp->NextVL = vtop;
        rp->CurVR = vbot; rp->NextVR = vbot;

        rp->XL = rp->SlopeL.SetupDummy(polygon->Vertices[rp->CurVL]->FinalPosition[0], polygon->WBuffer);
        rp->XR = rp->SlopeR.SetupDummy(polygon->Vertices[rp->CurVR]->FinalPosition[0], polygon->WBuffer);
    }
    else
    {
        SetupPolygonLeftEdge(rp, ytop);
        SetupPolygonRightEdge(rp, ytop);
    }
}

template<int DT, bool D16, bool IsBandWorker>
void SoftRenderer3D::RenderShadowMaskScanline(RendererPolygon* rp, s32 y, BandWorkerState* band)
{
    Polygon* polygon = rp->PolyData;
    u8* stencilBuf = IsBandWorker ? band->StencilBuffer : StencilBuffer;
    bool& prevShadow = IsBandWorker ? band->PrevIsShadowMask : PrevIsShadowMask;

    u32 polyattr = (polygon->Attr & 0x3F008000);
    if (!polygon->FacingView) polyattr |= (1<<4);

    u32 polyalpha = (polygon->Attr >> 16) & 0x1F;
    bool wireframe = (polyalpha == 0);

    auto fnDepthTest = [](s32 dstz, s32 z, u32 dstattr) -> bool {
        return DepthTest_ByMode<DT>(dstz, z, dstattr);
    };

    if (!prevShadow)
        memset(&stencilBuf[256 * (y&0x1)], 0, 256);

    prevShadow = true;

    if (polygon->YTop != polygon->YBottom)
    {
        if (y >= polygon->Vertices[rp->NextVL]->FinalPosition[1] && rp->CurVL != polygon->VBottom)
        {
            SetupPolygonLeftEdge(rp, y);
        }

        if (y >= polygon->Vertices[rp->NextVR]->FinalPosition[1] && rp->CurVR != polygon->VBottom)
        {
            SetupPolygonRightEdge(rp, y);
        }
    }

    Vertex *vlcur, *vlnext, *vrcur, *vrnext;
    s32 xstart, xend;
    bool l_filledge, r_filledge;
    s32 l_edgelen, r_edgelen;
    s32 l_edgecov, r_edgecov;
    Interpolator<1>* interp_start;
    Interpolator<1>* interp_end;

    xstart = rp->XL;
    xend = rp->XR;

    s32 wl = rp->SlopeL.Interp.Interpolate(polygon->FinalW[rp->CurVL], polygon->FinalW[rp->NextVL]);
    s32 wr = rp->SlopeR.Interp.Interpolate(polygon->FinalW[rp->CurVR], polygon->FinalW[rp->NextVR]);

    s32 zl = rp->SlopeL.Interp.InterpolateZ(polygon->FinalZ[rp->CurVL], polygon->FinalZ[rp->NextVL]);
    s32 zr = rp->SlopeR.Interp.InterpolateZ(polygon->FinalZ[rp->CurVR], polygon->FinalZ[rp->NextVR]);

    // right vertical edges are pushed 1px to the left as long as either:
    // the left edge slope is not 0, or the span is not 0 pixels wide, and it is not at the leftmost pixel of the screen
    if (rp->SlopeR.Increment==0 && (rp->SlopeL.Increment!=0 || xstart != xend) && (xend != 0))
        xend--;

    // if the left and right edges are swapped, render backwards.
    if (xstart > xend)
    {
        vlcur = polygon->Vertices[rp->CurVR];
        vlnext = polygon->Vertices[rp->NextVR];
        vrcur = polygon->Vertices[rp->CurVL];
        vrnext = polygon->Vertices[rp->NextVL];

        interp_start = &rp->SlopeR.Interp;
        interp_end = &rp->SlopeL.Interp;

        rp->SlopeR.EdgeParams<true>(&l_edgelen, &l_edgecov);
        rp->SlopeL.EdgeParams<true>(&r_edgelen, &r_edgecov);

        std::swap(xstart, xend);
        std::swap(wl, wr);
        std::swap(zl, zr);

        // CHECKME: edge fill rules for swapped opaque shadow mask polygons
        if ((GPU3D.RenderDispCnt & ((1<<4)|(1<<5))) || ((polyalpha < 31) && (GPU3D.RenderDispCnt & (1<<3))) || wireframe)
        {
            l_filledge = true;
            r_filledge = true;
        }
        else
        {
            l_filledge = (rp->SlopeR.Negative || !rp->SlopeR.XMajor)
                || (y == polygon->YBottom-1) && rp->SlopeR.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
            r_filledge = (!rp->SlopeL.Negative && rp->SlopeL.XMajor)
                || (!(rp->SlopeL.Negative && rp->SlopeL.XMajor) && rp->SlopeR.Increment==0)
                || (y == polygon->YBottom-1) && rp->SlopeL.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
        }
    }
    else
    {
        vlcur = polygon->Vertices[rp->CurVL];
        vlnext = polygon->Vertices[rp->NextVL];
        vrcur = polygon->Vertices[rp->CurVR];
        vrnext = polygon->Vertices[rp->NextVR];

        interp_start = &rp->SlopeL.Interp;
        interp_end = &rp->SlopeR.Interp;

        rp->SlopeL.EdgeParams<false>(&l_edgelen, &l_edgecov);
        rp->SlopeR.EdgeParams<false>(&r_edgelen, &r_edgecov);

        // CHECKME: edge fill rules for unswapped opaque shadow mask polygons
        if ((GPU3D.RenderDispCnt & ((1<<4)|(1<<5))) || ((polyalpha < 31) && (GPU3D.RenderDispCnt & (1<<3))) || wireframe)
        {
            l_filledge = true;
            r_filledge = true;
        }
        else
        {
            l_filledge = ((rp->SlopeL.Negative || !rp->SlopeL.XMajor)
                || (y == polygon->YBottom-1) && rp->SlopeL.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]))
                || (rp->SlopeL.Increment == rp->SlopeR.Increment) && (xstart+l_edgelen == xend+1);
            r_filledge = (!rp->SlopeR.Negative && rp->SlopeR.XMajor) || (rp->SlopeR.Increment==0)
                || (y == polygon->YBottom-1) && rp->SlopeR.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
        }
    }

    // color/texcoord attributes aren't needed for shadow masks
    // all the pixels are guaranteed to have the same alpha
    // even if a texture is used (decal blending is used for shadows)
    // similarly, we can perform alpha test early (checkme)

    if (wireframe) polyalpha = 31;
    if (polyalpha <= GPU3D.RenderAlphaRef) return;

    // in wireframe mode, there are special rules for equal Z (TODO)

    int yedge = 0;
    if (y == polygon->YTop)           yedge = 0x4;
    else if (y == polygon->YBottom-1) yedge = 0x8;
    int edge;

    s32 x = xstart;
    Interpolator<0> interpX(xstart, xend+1, wl, wr, polygon->WBuffer);

    if (x < 0) x = 0;
    s32 xlimit;

    // for shadow masks: set stencil bits where the depth test fails.
    // draw nothing.

    // part 1: left edge
    edge = yedge | 0x1;
    xlimit = xstart+l_edgelen;
    if (xlimit > xend+1) xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;

    if (!l_filledge) x = xlimit;
    else
    for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);
        u32 dstattr = AttrBuffer[pixeladdr];

        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
            stencilBuf[256*(y&0x1) + x] = 1;

        if (dstattr & 0xF)
        {
            pixeladdr += BufferSize;
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), AttrBuffer[pixeladdr]))
                stencilBuf[256*(y&0x1) + x] |= 0x2;
        }
    }

    // part 2: polygon inside
    edge = yedge;
    xlimit = xend-r_edgelen+1;
    if (xlimit > xend+1) xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;
    if (wireframe && !edge) x = std::max(x, xlimit);
    else for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);
        u32 dstattr = AttrBuffer[pixeladdr];

        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
            stencilBuf[256*(y&0x1) + x] = 1;

        if (dstattr & 0xF)
        {
            pixeladdr += BufferSize;
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), AttrBuffer[pixeladdr]))
                stencilBuf[256*(y&0x1) + x] |= 0x2;
        }
    }

    // part 3: right edge
    edge = yedge | 0x2;
    xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;

    if (r_filledge)
    for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);
        u32 dstattr = AttrBuffer[pixeladdr];

        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
            stencilBuf[256*(y&0x1) + x] = 1;

        if (dstattr & 0xF)
        {
            pixeladdr += BufferSize;
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), AttrBuffer[pixeladdr]))
                stencilBuf[256*(y&0x1) + x] |= 0x2;
        }
    }

    rp->XL = rp->SlopeL.Step();
    rp->XR = rp->SlopeR.Step();
}

template<int DT, bool D16, bool IsBandWorker>
void SoftRenderer3D::RenderPolygonScanline(RendererPolygon* rp, s32 y, BandWorkerState* band)
{
    Polygon* polygon = rp->PolyData;

    const DecodedTexture* decodedTex;
    if constexpr (IsBandWorker)
    {
        decodedTex = rp->DecodedTexPtr;
    }
    else
    {
        if (!rp->TexResolved)
        {
            rp->DecodedTexPtr = ResolveTextureFast(polygon, rp->DecodedTex);
            rp->TexResolved = true;
        }
        decodedTex = rp->DecodedTexPtr;
    }

    const DecodedTexView texView = decodedTex
        ? DecodedTexView{decodedTex->Pixels.data(), static_cast<int>(decodedTex->Width), static_cast<int>(decodedTex->Height),
                         static_cast<int>(decodedTex->WidthMask), static_cast<int>(decodedTex->HeightMask),
                         static_cast<int>(decodedTex->WidthShift), decodedTex->WrapMode}
        : DecodedTexView{};
    const u32 dispCnt = GPU3D.RenderDispCnt;
    const u32 alphaRef = GPU3D.RenderAlphaRef;
    const bool aaEnabled = (dispCnt & (1u << 4)) != 0;
    const bool isShadow = polygon->IsShadow;
    const bool updateTranslucentZ = (polygon->Attr & (1u << 11)) != 0;

    u32 polyattr = (polygon->Attr & 0x3F008000);
    if (!polygon->FacingView) polyattr |= (1<<4);

    u32 polyalpha = (polygon->Attr >> 16) & 0x1F;
    bool wireframe = (polyalpha == 0);

    auto fnDepthTest = [](s32 dstz, s32 z, u32 dstattr) -> bool {
        return DepthTest_ByMode<DT>(dstz, z, dstattr);
    };

    if constexpr (IsBandWorker)
    {
        band->PrevIsShadowMask = false;
    }
    else
    {
        PrevIsShadowMask = false;
    }
    const u8* stencilBuf = IsBandWorker ? band->StencilBuffer : StencilBuffer;

    if (polygon->YTop != polygon->YBottom)
    {
        if (y >= polygon->Vertices[rp->NextVL]->FinalPosition[1] && rp->CurVL != polygon->VBottom)
        {
            SetupPolygonLeftEdge(rp, y);
        }

        if (y >= polygon->Vertices[rp->NextVR]->FinalPosition[1] && rp->CurVR != polygon->VBottom)
        {
            SetupPolygonRightEdge(rp, y);
        }
    }

    Vertex *vlcur, *vlnext, *vrcur, *vrnext;
    s32 xstart, xend;
    bool l_filledge, r_filledge;
    s32 l_edgelen, r_edgelen;
    s32 l_edgecov, r_edgecov;
    Interpolator<1>* interp_start;
    Interpolator<1>* interp_end;

    xstart = rp->XL;
    xend = rp->XR;

    s32 wl = rp->SlopeL.Interp.Interpolate(polygon->FinalW[rp->CurVL], polygon->FinalW[rp->NextVL]);
    s32 wr = rp->SlopeR.Interp.Interpolate(polygon->FinalW[rp->CurVR], polygon->FinalW[rp->NextVR]);

    s32 zl = rp->SlopeL.Interp.InterpolateZ(polygon->FinalZ[rp->CurVL], polygon->FinalZ[rp->NextVL]);
    s32 zr = rp->SlopeR.Interp.InterpolateZ(polygon->FinalZ[rp->CurVR], polygon->FinalZ[rp->NextVR]);

    // right vertical edges are pushed 1px to the left as long as either:
    // the left edge slope is not 0, or the span is not 0 pixels wide, and it is not at the leftmost pixel of the screen
    if (rp->SlopeR.Increment==0 && (rp->SlopeL.Increment!=0 || xstart != xend) && (xend != 0))
        xend--;

    // if the left and right edges are swapped, render backwards.
    // on hardware, swapped edges seem to break edge length calculation,
    // causing X-major edges to be rendered wrong when filled,
    // and resulting in buggy looking anti-aliasing on X-major edges

    if (xstart > xend)
    {
        vlcur = polygon->Vertices[rp->CurVR];
        vlnext = polygon->Vertices[rp->NextVR];
        vrcur = polygon->Vertices[rp->CurVL];
        vrnext = polygon->Vertices[rp->NextVL];

        interp_start = &rp->SlopeR.Interp;
        interp_end = &rp->SlopeL.Interp;

        rp->SlopeR.EdgeParams<true>(&l_edgelen, &l_edgecov);
        rp->SlopeL.EdgeParams<true>(&r_edgelen, &r_edgecov);

        std::swap(xstart, xend);
        std::swap(wl, wr);
        std::swap(zl, zr);

        // edge fill rules for swapped opaque edges:
        // * right edge is filled if slope > 1, or if the left edge = 0, but is never filled if it is < -1
        // * left edge is filled if slope <= 1
        // * the bottom-most pixel of negative x-major slopes are filled if they are next to a flat bottom edge
        // edges are always filled if antialiasing/edgemarking are enabled,
        // if the pixels are translucent and alpha blending is enabled, or if the polygon is wireframe
        // checkme: do swapped line polygons exist?
        if ((GPU3D.RenderDispCnt & ((1<<4)|(1<<5))) || ((polyalpha < 31) && (GPU3D.RenderDispCnt & (1<<3))) || wireframe)
        {
            l_filledge = true;
            r_filledge = true;
        }
        else
        {
            l_filledge = (rp->SlopeR.Negative || !rp->SlopeR.XMajor)
                || (y == polygon->YBottom-1) && rp->SlopeR.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
            r_filledge = (!rp->SlopeL.Negative && rp->SlopeL.XMajor)
                || (!(rp->SlopeL.Negative && rp->SlopeL.XMajor) && rp->SlopeR.Increment==0)
                || (y == polygon->YBottom-1) && rp->SlopeL.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
        }
    }
    else
    {
        vlcur = polygon->Vertices[rp->CurVL];
        vlnext = polygon->Vertices[rp->NextVL];
        vrcur = polygon->Vertices[rp->CurVR];
        vrnext = polygon->Vertices[rp->NextVR];

        interp_start = &rp->SlopeL.Interp;
        interp_end = &rp->SlopeR.Interp;

        rp->SlopeL.EdgeParams<false>(&l_edgelen, &l_edgecov);
        rp->SlopeR.EdgeParams<false>(&r_edgelen, &r_edgecov);

        // edge fill rules for unswapped opaque edges:
        // * right edge is filled if slope > 1
        // * left edge is filled if slope <= 1
        // * edges with slope = 0 are always filled
        // * the bottom-most pixel of negative x-major slopes are filled if they are next to a flat bottom edge
        // * edges are filled if both sides are identical and fully overlapping
        // edges are always filled if antialiasing/edgemarking are enabled,
        // if the pixels are translucent and alpha blending is enabled, or if the polygon is wireframe
        if ((GPU3D.RenderDispCnt & ((1<<4)|(1<<5))) || ((polyalpha < 31) && (GPU3D.RenderDispCnt & (1<<3))) || wireframe)
        {
            l_filledge = true;
            r_filledge = true;
        }
        else
        {
            l_filledge = ((rp->SlopeL.Negative || !rp->SlopeL.XMajor)
                || (y == polygon->YBottom-1) && rp->SlopeL.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]))
                || (rp->SlopeL.Increment == rp->SlopeR.Increment) && (xstart+l_edgelen == xend+1);
            r_filledge = (!rp->SlopeR.Negative && rp->SlopeR.XMajor) || (rp->SlopeR.Increment==0)
                || (y == polygon->YBottom-1) && rp->SlopeR.XMajor && (vlnext->FinalPosition[0] != vrnext->FinalPosition[0]);
        }
    }

    // interpolate attributes along Y

    s32 rl = interp_start->Interpolate(vlcur->FinalColor[0], vlnext->FinalColor[0]);
    s32 gl = interp_start->Interpolate(vlcur->FinalColor[1], vlnext->FinalColor[1]);
    s32 bl = interp_start->Interpolate(vlcur->FinalColor[2], vlnext->FinalColor[2]);

    s32 sl = interp_start->Interpolate(vlcur->TexCoords[0], vlnext->TexCoords[0]);
    s32 tl = interp_start->Interpolate(vlcur->TexCoords[1], vlnext->TexCoords[1]);

    s32 rr = interp_end->Interpolate(vrcur->FinalColor[0], vrnext->FinalColor[0]);
    s32 gr = interp_end->Interpolate(vrcur->FinalColor[1], vrnext->FinalColor[1]);
    s32 br = interp_end->Interpolate(vrcur->FinalColor[2], vrnext->FinalColor[2]);

    s32 sr = interp_end->Interpolate(vrcur->TexCoords[0], vrnext->TexCoords[0]);
    s32 tr = interp_end->Interpolate(vrcur->TexCoords[1], vrnext->TexCoords[1]);

    // in wireframe mode, there are special rules for equal Z (TODO)

    int yedge = 0;
    if (y == polygon->YTop)           yedge = 0x4;
    else if (y == polygon->YBottom-1) yedge = 0x8;
    int edge;

    s32 x = xstart;
    Interpolator<0> interpX(xstart, xend+1, wl, wr, polygon->WBuffer);

    if (x < 0) x = 0;
    s32 xlimit;

    s32 xcov = 0;

    // part 1: left edge
    edge = yedge | 0x1;
    xlimit = xstart+l_edgelen;
    if (xlimit > xend+1) xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;
    if (l_edgecov & (1<<31))
    {
        xcov = (l_edgecov >> 12) & 0x3FF;
        if (xcov == 0x3FF) xcov = 0;
    }

    if (!l_filledge) x = xlimit;
    else
    for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
        u32 dstattr = AttrBuffer[pixeladdr];

        // check stencil buffer for shadows
        if (isShadow)
        {
            u8 stencil = stencilBuf[256*(y&0x1) + x];
            if (!stencil)
                continue;
            if (!(stencil & 0x1))
                pixeladdr += BufferSize;
            if (!(stencil & 0x2))
                dstattr &= ~0xF; // quick way to prevent drawing the shadow under antialiased edges
        }

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);

        // if depth test against the topmost pixel fails, test
        // against the pixel underneath
        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
        {
            if (!(dstattr & 0xF) || pixeladdr >= BufferSize) continue;

            pixeladdr += BufferSize;
            dstattr = AttrBuffer[pixeladdr];
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                continue;
        }

        u32 vr = interpX.Interpolate(rl, rr);
        u32 vg = interpX.Interpolate(gl, gr);
        u32 vb = interpX.Interpolate(bl, br);

        s16 s = interpX.Interpolate(sl, sr);
        s16 t = interpX.Interpolate(tl, tr);

        u32 color = RenderPixel(polygon, texView, vr>>3, vg>>3, vb>>3, s, t);
        u8 alpha = color >> 24;

        // alpha test
        if (alpha <= alphaRef) continue;

        if (alpha == 31)
        {
            u32 attr = polyattr | edge;

            if (aaEnabled)
            {
                // anti-aliasing: all edges are rendered

                // calculate coverage
                s32 cov = l_edgecov;
                if (cov & (1<<31))
                {
                    cov = xcov >> 5;
                    if (cov > 31) cov = 31;
                    xcov += (l_edgecov & 0x3FF);
                }
                attr |= (cov << 8);

                // push old pixel down if needed
                if (pixeladdr < BufferSize)
                {
                    ColorBuffer[pixeladdr+BufferSize] = ColorBuffer[pixeladdr];
                    CopyDepth<D16>(pixeladdr + BufferSize, pixeladdr);
                    AttrBuffer[pixeladdr+BufferSize] = AttrBuffer[pixeladdr];
                }
            }

            WriteDepth<D16>(pixeladdr, z);
            ColorBuffer[pixeladdr] = color;
            AttrBuffer[pixeladdr] = attr;
        }
        else
        {
            if (!updateTranslucentZ) z = -1;
            PlotTranslucentPixel<D16>(pixeladdr, color, z, polyattr, isShadow);

            // blend with bottom pixel too, if needed
            if ((dstattr & 0xF) && (pixeladdr < BufferSize))
                PlotTranslucentPixel<D16>(pixeladdr+BufferSize, color, z, polyattr, isShadow);
        }
    }

    // part 2: polygon inside
    edge = yedge;
    xlimit = xend-r_edgelen+1;
    if (xlimit > xend+1) xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;

    const u32 blendmode = (polygon->Attr >> 4) & 0x3u;
    const bool texEnabled = (dispCnt & (1u << 0)) && (((polygon->TexParam >> 26) & 0x7u) != 0);
    if (wireframe && !edge)
    {
        x = std::max(x, xlimit);
    }
    else if (!isShadow && !aaEnabled && polyalpha == 31 && blendmode == 0 &&
             texEnabled && texView.Pixels && texView.WrapMode == 0x0Au)
    {
        // Ruta rapida interior (~90% de los pixeles 3D): textura decodificada repeat-only,
        // modulate, poligono opaco, sin AA ni shadow ni wireframe.
        const u32 attrOpaque = polyattr | edge;
        const u32* texPixels = texView.Pixels;
        const int wMask = texView.WidthMask;
        const int hMask = texView.HeightMask;
        const int wShift = texView.WidthShift;
        for (; x < xlimit; x++)
        {
            u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
            u32 dstattr = AttrBuffer[pixeladdr];
            interpX.SetX(x);
            s32 z = interpX.InterpolateZ(zl, zr);
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
            {
                if (!(dstattr & 0xF) || pixeladdr >= BufferSize) continue;
                pixeladdr += BufferSize;
                dstattr = AttrBuffer[pixeladdr];
                if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                    continue;
            }
            const u32 vr = interpX.Interpolate(rl, rr) >> 3;
            const u32 vg = interpX.Interpolate(gl, gr) >> 3;
            const u32 vb = interpX.Interpolate(bl, br) >> 3;
            const s16 s = interpX.Interpolate(sl, sr);
            const s16 t = interpX.Interpolate(tl, tr);
            const u32 tcolor = texPixels[(((t >> 4) & hMask) << wShift) | ((s >> 4) & wMask)];
            const u32 talpha = tcolor >> 24;
            if (talpha <= alphaRef) continue;
            const u32 texR = tcolor & 0xFFu;
            const u32 texG = (tcolor >> 8) & 0xFFu;
            const u32 texB = (tcolor >> 16) & 0xFFu;
            const u32 r = ((texR + 1u) * (vr + 1u) - 1u) >> 6;
            const u32 g = ((texG + 1u) * (vg + 1u) - 1u) >> 6;
            const u32 b = ((texB + 1u) * (vb + 1u) - 1u) >> 6;
            const u32 color = r | (g << 8) | (b << 16) | (talpha << 24);
            if (talpha == 31u)
            {
                WriteDepth<D16>(pixeladdr, z);
                ColorBuffer[pixeladdr] = color;
                AttrBuffer[pixeladdr] = attrOpaque;
            }
            else
            {
                if (!updateTranslucentZ) z = -1;
                PlotTranslucentPixel<D16>(pixeladdr, color, z, polyattr, 0);
                if ((dstattr & 0xF) && (pixeladdr < BufferSize))
                    PlotTranslucentPixel<D16>(pixeladdr+BufferSize, color, z, polyattr, 0);
            }
        }
    }
    else if (!isShadow && !aaEnabled && polyalpha == 31 && blendmode != 2 && !texEnabled)
    {
        // Ruta rapida interior para poligonos opacos sin textura ni toon shading.
        if (31u <= alphaRef)
        {
            x = std::max(x, xlimit);
        }
        else
        {
            const u32 attrOpaque = polyattr | edge;
            for (; x < xlimit; x++)
            {
                u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
                u32 dstattr = AttrBuffer[pixeladdr];
                interpX.SetX(x);
                s32 z = interpX.InterpolateZ(zl, zr);
                if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                {
                    if (!(dstattr & 0xF) || pixeladdr >= BufferSize) continue;
                    pixeladdr += BufferSize;
                    dstattr = AttrBuffer[pixeladdr];
                    if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                        continue;
                }
                const u32 vr = interpX.Interpolate(rl, rr) >> 3;
                const u32 vg = interpX.Interpolate(gl, gr) >> 3;
                const u32 vb = interpX.Interpolate(bl, br) >> 3;
                WriteDepth<D16>(pixeladdr, z);
                ColorBuffer[pixeladdr] = vr | (vg << 8) | (vb << 16) | (31u << 24);
                AttrBuffer[pixeladdr] = attrOpaque;
            }
        }
    }
    else
    for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
        u32 dstattr = AttrBuffer[pixeladdr];

        // check stencil buffer for shadows
        if (isShadow)
        {
            u8 stencil = stencilBuf[256*(y&0x1) + x];
            if (!stencil)
                continue;
            if (!(stencil & 0x1))
                pixeladdr += BufferSize;
            if (!(stencil & 0x2))
                dstattr &= ~0xF; // quick way to prevent drawing the shadow under antialiased edges
        }

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);

        // if depth test against the topmost pixel fails, test
        // against the pixel underneath
        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
        {
            if (!(dstattr & 0xF) || pixeladdr >= BufferSize) continue;

            pixeladdr += BufferSize;
            dstattr = AttrBuffer[pixeladdr];
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                continue;
        }

        u32 vr = interpX.Interpolate(rl, rr);
        u32 vg = interpX.Interpolate(gl, gr);
        u32 vb = interpX.Interpolate(bl, br);

        s16 s = interpX.Interpolate(sl, sr);
        s16 t = interpX.Interpolate(tl, tr);

        u32 color = RenderPixel(polygon, texView, vr>>3, vg>>3, vb>>3, s, t);
        u8 alpha = color >> 24;

        // alpha test
        if (alpha <= alphaRef) continue;

        if (alpha == 31)
        {
            u32 attr = polyattr | edge;

            if (aaEnabled && (attr & 0xF))
            {
                // anti-aliasing: all edges are rendered

                // set coverage to avoid black lines from anti-aliasing
                attr |= (0x1F << 8);

                // push old pixel down if needed
                if (pixeladdr < BufferSize)
                {
                    ColorBuffer[pixeladdr+BufferSize] = ColorBuffer[pixeladdr];
                    CopyDepth<D16>(pixeladdr + BufferSize, pixeladdr);
                    AttrBuffer[pixeladdr+BufferSize] = AttrBuffer[pixeladdr];
                }
            }

            WriteDepth<D16>(pixeladdr, z);
            ColorBuffer[pixeladdr] = color;
            AttrBuffer[pixeladdr] = attr;
        }
        else
        {
            if (!updateTranslucentZ) z = -1;
            PlotTranslucentPixel<D16>(pixeladdr, color, z, polyattr, isShadow);

            // blend with bottom pixel too, if needed
            if ((dstattr & 0xF) && (pixeladdr < BufferSize))
                PlotTranslucentPixel<D16>(pixeladdr+BufferSize, color, z, polyattr, isShadow);
        }
    }

    // part 3: right edge
    edge = yedge | 0x2;
    xlimit = xend+1;
    if (xlimit > 256) xlimit = 256;
    if (r_edgecov & (1<<31))
    {
        xcov = (r_edgecov >> 12) & 0x3FF;
        if (xcov == 0x3FF) xcov = 0;
    }

    if (r_filledge)
    for (; x < xlimit; x++)
    {
        u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
        u32 dstattr = AttrBuffer[pixeladdr];

        // check stencil buffer for shadows
        if (isShadow)
        {
            u8 stencil = stencilBuf[256*(y&0x1) + x];
            if (!stencil)
                continue;
            if (!(stencil & 0x1))
                pixeladdr += BufferSize;
            if (!(stencil & 0x2))
                dstattr &= ~0xF; // quick way to prevent drawing the shadow under antialiased edges
        }

        interpX.SetX(x);

        s32 z = interpX.InterpolateZ(zl, zr);

        // if depth test against the topmost pixel fails, test
        // against the pixel underneath
        if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
        {
            if (!(dstattr & 0xF) || pixeladdr >= BufferSize) continue;

            pixeladdr += BufferSize;
            dstattr = AttrBuffer[pixeladdr];
            if (!fnDepthTest(ReadDepth<D16>(pixeladdr), QuantizeDepth<D16>(z), dstattr))
                continue;
        }

        u32 vr = interpX.Interpolate(rl, rr);
        u32 vg = interpX.Interpolate(gl, gr);
        u32 vb = interpX.Interpolate(bl, br);

        s16 s = interpX.Interpolate(sl, sr);
        s16 t = interpX.Interpolate(tl, tr);

        u32 color = RenderPixel(polygon, texView, vr>>3, vg>>3, vb>>3, s, t);
        u8 alpha = color >> 24;

        // alpha test
        if (alpha <= alphaRef) continue;

        if (alpha == 31)
        {
            u32 attr = polyattr | edge;

            if (aaEnabled)
            {
                // anti-aliasing: all edges are rendered

                // calculate coverage
                s32 cov = r_edgecov;
                if (cov & (1<<31))
                {
                    cov = 0x1F - (xcov >> 5);
                    if (cov < 0) cov = 0;
                    xcov += (r_edgecov & 0x3FF);
                }
                attr |= (cov << 8);

                // push old pixel down if needed
                if (pixeladdr < BufferSize)
                {
                    ColorBuffer[pixeladdr+BufferSize] = ColorBuffer[pixeladdr];
                    CopyDepth<D16>(pixeladdr + BufferSize, pixeladdr);
                    AttrBuffer[pixeladdr+BufferSize] = AttrBuffer[pixeladdr];
                }
            }

            WriteDepth<D16>(pixeladdr, z);
            ColorBuffer[pixeladdr] = color;
            AttrBuffer[pixeladdr] = attr;
        }
        else
        {
            if (!updateTranslucentZ) z = -1;
            PlotTranslucentPixel<D16>(pixeladdr, color, z, polyattr, isShadow);

            // blend with bottom pixel too, if needed
            if ((dstattr & 0xF) && (pixeladdr < BufferSize))
                PlotTranslucentPixel<D16>(pixeladdr+BufferSize, color, z, polyattr, isShadow);
        }
    }

    rp->XL = rp->SlopeL.Step();
    rp->XR = rp->SlopeR.Step();
}

void SoftRenderer3D::RenderScanline(s32 y, int npolys)
{
    auto drawPolygon = [&](RendererPolygon* rp)
    {
        Polygon* polygon = rp->PolyData;
        const int dt = GetDepthTestMode(polygon);
        if (polygon->IsShadowMask)
        {
            if (Depth16Active)
            {
                switch (dt)
                {
                case 0: RenderShadowMaskScanline<0, true>(rp, y); break;
                case 1: RenderShadowMaskScanline<1, true>(rp, y); break;
                case 2: RenderShadowMaskScanline<2, true>(rp, y); break;
                default: RenderShadowMaskScanline<3, true>(rp, y); break;
                }
            }
            else
            {
                switch (dt)
                {
                case 0: RenderShadowMaskScanline<0, false>(rp, y); break;
                case 1: RenderShadowMaskScanline<1, false>(rp, y); break;
                case 2: RenderShadowMaskScanline<2, false>(rp, y); break;
                default: RenderShadowMaskScanline<3, false>(rp, y); break;
                }
            }
        }
        else
        {
            if (Depth16Active)
            {
                switch (dt)
                {
                case 0: RenderPolygonScanline<0, true>(rp, y); break;
                case 1: RenderPolygonScanline<1, true>(rp, y); break;
                case 2: RenderPolygonScanline<2, true>(rp, y); break;
                default: RenderPolygonScanline<3, true>(rp, y); break;
                }
            }
            else
            {
                switch (dt)
                {
                case 0: RenderPolygonScanline<0, false>(rp, y); break;
                case 1: RenderPolygonScanline<1, false>(rp, y); break;
                case 2: RenderPolygonScanline<2, false>(rp, y); break;
                default: RenderPolygonScanline<3, false>(rp, y); break;
                }
            }
        }
    };

    if (ScanlineBucketsActive && y >= 0 && y < 192)
    {
        const u32 begin = ScanlineOffsets[y];
        const u32 end = ScanlineOffsets[y + 1];
        for (u32 k = begin; k < end; ++k)
            drawPolygon(&PolygonList[ScanlineIndices[k]]);
        return;
    }

    for (int i = 0; i < npolys; i++)
    {
        RendererPolygon* rp = &PolygonList[i];
        Polygon* polygon = rp->PolyData;

        if (y >= polygon->YTop && (y < polygon->YBottom || (y == polygon->YTop && polygon->YBottom == polygon->YTop)))
            drawPolygon(rp);
    }
}

u32 SoftRenderer3D::CalculateFogDensity(u32 z) const noexcept
{
    u32 densityid, densityfrac;

    if (z < GPU3D.RenderFogOffset)
    {
        densityid = 0;
        densityfrac = 0;
    }
    else
    {
        // technically: Z difference is shifted right by two, then shifted left by fog shift
        // then bit 0-16 are the fractional part and bit 17-31 are the density index
        // on hardware, the final value can overflow the 32-bit range with a shift big enough,
        // causing fog to 'wrap around' and accidentally apply to larger Z ranges

        z -= GPU3D.RenderFogOffset;
        z = (z >> 2) << GPU3D.RenderFogShift;

        densityid = z >> 17;
        if (densityid >= 32)
        {
            densityid = 32;
            densityfrac = 0;
        }
        else
            densityfrac = z & 0x1FFFF;
    }

    // checkme (may be too precise?)
    u32 density =
        ((GPU3D.RenderFogDensityTable[densityid] * (0x20000-densityfrac)) +
         (GPU3D.RenderFogDensityTable[densityid+1] * densityfrac)) >> 17;
    if (density >= 127) density = 128;

    return density;
}

template<bool D16>
void SoftRenderer3D::ScanlineFinalPassImpl(s32 y)
{
    const u32 dispCnt = GPU3D.RenderDispCnt;

    if (EdgeMarkingEnabled.load(std::memory_order_relaxed) &&
        (dispCnt & (1<<5)))
    {
        // edge marking
        // only applied to topmost pixels
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t edgeMask = vdupq_n_u32(0xFu);
        for (int bx = 0; bx < 256; bx += 4)
        {
            const u32 baseAddr = FirstPixelOffset + (y * ScanlineWidth) + bx;
            const uint32x4_t hit = vandq_u32(vld1q_u32(&AttrBuffer[baseAddr]), edgeMask);
#if defined(__aarch64__)
            if (vmaxvq_u32(hit) == 0)
                continue;
#else
            uint32x2_t pair = vorr_u32(vget_low_u32(hit), vget_high_u32(hit));
            pair = vpmax_u32(pair, pair);
            if (vget_lane_u32(pair, 0) == 0)
                continue;
#endif
            for (int x = bx; x < bx + 4; x++)
#else
        for (int x = 0; x < 256; x++)
#endif
        {
            u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;

            u32 attr = AttrBuffer[pixeladdr];
            if (!(attr & 0xF)) continue;

            u32 polyid = attr >> 24; // opaque polygon IDs are used for edgemarking
            u32 z = ReadDepth<D16>(pixeladdr);

            if (((polyid != (AttrBuffer[pixeladdr-1] >> 24)) && (z < ReadDepth<D16>(pixeladdr-1))) ||
                ((polyid != (AttrBuffer[pixeladdr+1] >> 24)) && (z < ReadDepth<D16>(pixeladdr+1))) ||
                ((polyid != (AttrBuffer[pixeladdr-ScanlineWidth] >> 24)) && (z < ReadDepth<D16>(pixeladdr-ScanlineWidth))) ||
                ((polyid != (AttrBuffer[pixeladdr+ScanlineWidth] >> 24)) && (z < ReadDepth<D16>(pixeladdr+ScanlineWidth))))
            {
                u16 edgecolor = GPU3D.RenderEdgeTable[polyid >> 3];
                u32 edgeR = (edgecolor << 1) & 0x3E; if (edgeR) edgeR++;
                u32 edgeG = (edgecolor >> 4) & 0x3E; if (edgeG) edgeG++;
                u32 edgeB = (edgecolor >> 9) & 0x3E; if (edgeB) edgeB++;

                ColorBuffer[pixeladdr] = edgeR | (edgeG << 8) | (edgeB << 16) | (ColorBuffer[pixeladdr] & 0xFF000000);

                // break antialiasing coverage (checkme)
                AttrBuffer[pixeladdr] = (AttrBuffer[pixeladdr] & 0xFFFFE0FF) | 0x00001000;
            }
        }
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        }
#endif
    }

    if (dispCnt & (1<<7))
    {
        bool fogcolor = !(dispCnt & (1<<6));

        u32 fogR = (GPU3D.RenderFogColor << 1) & 0x3E; if (fogR) fogR++;
        u32 fogG = (GPU3D.RenderFogColor >> 4) & 0x3E; if (fogG) fogG++;
        u32 fogB = (GPU3D.RenderFogColor >> 9) & 0x3E; if (fogB) fogB++;
        u32 fogA = (GPU3D.RenderFogColor >> 16) & 0x1F;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t fogOrEdgeMask = vdupq_n_u32((1u << 15) | 0xFu);
        for (int bx = 0; bx < 256; bx += 4)
        {
            const u32 baseAddr = FirstPixelOffset + (y * ScanlineWidth) + bx;
            const uint32x4_t hit = vandq_u32(vld1q_u32(&AttrBuffer[baseAddr]), fogOrEdgeMask);
#if defined(__aarch64__)
            if (vmaxvq_u32(hit) == 0)
                continue;
#else
            uint32x2_t pair = vorr_u32(vget_low_u32(hit), vget_high_u32(hit));
            pair = vpmax_u32(pair, pair);
            if (vget_lane_u32(pair, 0) == 0)
                continue;
#endif

            for (int x = bx; x < bx + 4; x++)
#else
        for (int x = 0; x < 256; x++)
#endif
        {
            u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;
            u32 density, srccolor, srcR, srcG, srcB, srcA;

            u32 attr = AttrBuffer[pixeladdr];
            if (attr & (1<<15))
            {
                density = CalculateFogDensity(ReadDepth<D16>(pixeladdr));

                srccolor = ColorBuffer[pixeladdr];
                srcR = srccolor & 0x3F;
                srcG = (srccolor >> 8) & 0x3F;
                srcB = (srccolor >> 16) & 0x3F;
                srcA = (srccolor >> 24) & 0x1F;

                if (fogcolor)
                {
                    srcR = ((fogR * density) + (srcR * (128-density))) >> 7;
                    srcG = ((fogG * density) + (srcG * (128-density))) >> 7;
                    srcB = ((fogB * density) + (srcB * (128-density))) >> 7;
                }

                srcA = ((fogA * density) + (srcA * (128-density))) >> 7;

                ColorBuffer[pixeladdr] = srcR | (srcG << 8) | (srcB << 16) | (srcA << 24);
            }

            if (!(attr & 0xF)) continue;
            pixeladdr += BufferSize;

            attr = AttrBuffer[pixeladdr];
            if (!(attr & (1<<15))) continue;

            density = CalculateFogDensity(ReadDepth<D16>(pixeladdr));

            srccolor = ColorBuffer[pixeladdr];
            srcR = srccolor & 0x3F;
            srcG = (srccolor >> 8) & 0x3F;
            srcB = (srccolor >> 16) & 0x3F;
            srcA = (srccolor >> 24) & 0x1F;

            if (fogcolor)
            {
                srcR = ((fogR * density) + (srcR * (128-density))) >> 7;
                srcG = ((fogG * density) + (srcG * (128-density))) >> 7;
                srcB = ((fogB * density) + (srcB * (128-density))) >> 7;
            }

            srcA = ((fogA * density) + (srcA * (128-density))) >> 7;

            ColorBuffer[pixeladdr] = srcR | (srcG << 8) | (srcB << 16) | (srcA << 24);
        }
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        }
#endif
    }

    if (dispCnt & (1<<4))
    {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t edgeMaskVec = vdupq_n_u32(0xFu);
        for (int bx = 0; bx < 256; bx += 4)
        {
            const u32 baseAddr = FirstPixelOffset + (y * ScanlineWidth) + bx;
            const uint32x4_t hit = vandq_u32(vld1q_u32(&AttrBuffer[baseAddr]), edgeMaskVec);
#if defined(__aarch64__)
            if (vmaxvq_u32(hit) == 0)
                continue;
#else
            uint32x2_t pair = vorr_u32(vget_low_u32(hit), vget_high_u32(hit));
            pair = vpmax_u32(pair, pair);
            if (vget_lane_u32(pair, 0) == 0)
                continue;
#endif

            for (int x = bx; x < bx + 4; x++)
#else
        for (int x = 0; x < 256; x++)
#endif
        {
            u32 pixeladdr = FirstPixelOffset + (y*ScanlineWidth) + x;

            u32 attr = AttrBuffer[pixeladdr];
            if (!(attr & 0xF)) continue;

            u32 coverage = (attr >> 8) & 0x1F;
            if (coverage == 0x1F) continue;

            if (coverage == 0)
            {
                ColorBuffer[pixeladdr] = ColorBuffer[pixeladdr+BufferSize];
                continue;
            }

            u32 topcolor = ColorBuffer[pixeladdr];
            u32 topR = topcolor & 0x3F;
            u32 topG = (topcolor >> 8) & 0x3F;
            u32 topB = (topcolor >> 16) & 0x3F;
            u32 topA = (topcolor >> 24) & 0x1F;

            u32 botcolor = ColorBuffer[pixeladdr+BufferSize];
            u32 botR = botcolor & 0x3F;
            u32 botG = (botcolor >> 8) & 0x3F;
            u32 botB = (botcolor >> 16) & 0x3F;
            u32 botA = (botcolor >> 24) & 0x1F;

            coverage++;

            if (botA > 0)
            {
                topR = ((topR * coverage) + (botR * (32-coverage))) >> 5;
                topG = ((topG * coverage) + (botG * (32-coverage))) >> 5;
                topB = ((topB * coverage) + (botB * (32-coverage))) >> 5;
            }

            topA = ((topA * coverage) + (botA * (32-coverage))) >> 5;

            ColorBuffer[pixeladdr] = topR | (topG << 8) | (topB << 16) | (topA << 24);
        }
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        }
#endif
    }
}

void SoftRenderer3D::ScanlineFinalPass(s32 y)
{
    if (Depth16Active)
        ScanlineFinalPassImpl<true>(y);
    else
        ScanlineFinalPassImpl<false>(y);
}

void SoftRenderer3D::ClearBuffers()
{
    u32 clearz = ((GPU3D.RenderClearAttr2 & 0x7FFF) * 0x200) + 0x1FF;
    u32 polyid = GPU3D.RenderClearAttr1 & 0x3F000000; // this sets the opaque polygonID

    // fill screen borders for edge marking

    for (int x = 0; x < ScanlineWidth; x++)
    {
        ColorBuffer[x] = 0;
        WriteDepthRuntime(x, clearz);
        AttrBuffer[x] = polyid;
    }

    for (int x = ScanlineWidth; x < ScanlineWidth*193; x+=ScanlineWidth)
    {
        ColorBuffer[x] = 0;
        WriteDepthRuntime(x, clearz);
        AttrBuffer[x] = polyid;
        ColorBuffer[x+257] = 0;
        WriteDepthRuntime(x+257, clearz);
        AttrBuffer[x+257] = polyid;
    }

    for (int x = ScanlineWidth*193; x < ScanlineWidth*194; x++)
    {
        ColorBuffer[x] = 0;
        WriteDepthRuntime(x, clearz);
        AttrBuffer[x] = polyid;
    }

    // clear the screen

    if (GPU3D.RenderDispCnt & (1<<14))
    {
        u8 xoff = (GPU3D.RenderClearAttr2 >> 16) & 0xFF;
        u8 yoff = (GPU3D.RenderClearAttr2 >> 24) & 0xFF;

        for (int y = 0; y < ScanlineWidth*192; y+=ScanlineWidth)
        {
            for (int x = 0; x < 256; x++)
            {
                u16 val2 = GPU.ReadVRAMFlat_Texture<u16>(0x40000 + (yoff << 9) + (xoff << 1));
                u16 val3 = GPU.ReadVRAMFlat_Texture<u16>(0x60000 + (yoff << 9) + (xoff << 1));

                // TODO: confirm color conversion
                u32 r = (val2 << 1) & 0x3E; if (r) r++;
                u32 g = (val2 >> 4) & 0x3E; if (g) g++;
                u32 b = (val2 >> 9) & 0x3E; if (b) b++;
                u32 a = (val2 & 0x8000) ? 0x1F000000 : 0;
                u32 color = r | (g << 8) | (b << 16) | a;

                u32 z = ((val3 & 0x7FFF) * 0x200) + 0x1FF;

                u32 pixeladdr = FirstPixelOffset + y + x;
                ColorBuffer[pixeladdr] = color;
                WriteDepthRuntime(pixeladdr, z);
                AttrBuffer[pixeladdr] = polyid | (val3 & 0x8000);

                xoff++;
            }

            yoff++;
        }
    }
    else
    {
        // TODO: confirm color conversion
        u32 r = (GPU3D.RenderClearAttr1 << 1) & 0x3E; if (r) r++;
        u32 g = (GPU3D.RenderClearAttr1 >> 4) & 0x3E; if (g) g++;
        u32 b = (GPU3D.RenderClearAttr1 >> 9) & 0x3E; if (b) b++;
        u32 a = (GPU3D.RenderClearAttr1 >> 16) & 0x1F;
        u32 color = r | (g << 8) | (b << 16) | (a << 24);

        polyid |= (GPU3D.RenderClearAttr1 & 0x8000);

        // Rellenos vectoriales NEON (4 pixeles/iteracion en ARM64 y ARMv7 NEON).
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint32x4_t colorVec = vdupq_n_u32(color);
        const uint32x4_t attrVec = vdupq_n_u32(polyid);
        const uint16x8_t depth16Vec = vdupq_n_u16(static_cast<u16>(clearz >> 8));
        const uint32x4_t depth32Vec = vdupq_n_u32(clearz);
        for (int y = 0; y < 192; y++)
        {
            const int pixeladdr = FirstPixelOffset + y * ScanlineWidth;
            u32* cDst = &ColorBuffer[pixeladdr];
            u32* aDst = &AttrBuffer[pixeladdr];
            for (int x = 0; x < 256; x += 4)
            {
                vst1q_u32(cDst + x, colorVec);
                vst1q_u32(aDst + x, attrVec);
            }
            if (Depth16Active)
            {
                u16* dDst = DepthBuffer16.get() + pixeladdr;
                for (int x = 0; x < 256; x += 8)
                    vst1q_u16(dDst + x, depth16Vec);
            }
            else
            {
                u32* dDst = DepthBuffer.get() + pixeladdr;
                for (int x = 0; x < 256; x += 4)
                    vst1q_u32(dDst + x, depth32Vec);
            }
        }
#else
        for (int y = 0; y < 192; y++)
        {
            const int pixeladdr = FirstPixelOffset + y * ScanlineWidth;
            std::fill_n(&ColorBuffer[pixeladdr], 256, color);
            if (Depth16Active)
                std::fill_n(DepthBuffer16.get() + pixeladdr, 256, static_cast<u16>(clearz >> 8));
            else
                std::fill_n(DepthBuffer.get() + pixeladdr, 256, clearz);
            std::fill_n(&AttrBuffer[pixeladdr], 256, polyid);
        }
#endif
    }
}

void SoftRenderer3D::BuildScanlineBuckets(int npolys)
{
    ScanlineBucketsActive = false;
    if (npolys < BucketThreshold)
        return;

    ScanlineCounts.fill(0);
    for (int i = 0; i < npolys; i++)
    {
        const Polygon* polygon = PolygonList[i].PolyData;
        const int y0 = polygon->YTop;
        const int y1 = polygon->YBottom;
        if (y1 < y0) continue;
        int start = y0;
        int end = (y1 == y0) ? (y0 + 1) : y1;
        if (start < 0) start = 0;
        if (end > 192) end = 192;
        if (start >= end) continue;
        for (int y = start; y < end; y++)
            ScanlineCounts[y]++;
    }

    ScanlineOffsets.resize(193);
    u32 total = 0;
    for (int y = 0; y < 192; y++)
    {
        ScanlineOffsets[y] = total;
        total += ScanlineCounts[y];
    }
    ScanlineOffsets[192] = total;

    if (ScanlineIndices.size() < total)
        ScanlineIndices.resize(total);
    u32 writePos[192];
    memcpy(writePos, ScanlineOffsets.data(), sizeof(writePos));

    for (int i = 0; i < npolys; i++)
    {
        const Polygon* polygon = PolygonList[i].PolyData;
        const int y0 = polygon->YTop;
        const int y1 = polygon->YBottom;
        if (y1 < y0) continue;
        int start = y0;
        int end = (y1 == y0) ? (y0 + 1) : y1;
        if (start < 0) start = 0;
        if (end > 192) end = 192;
        if (start >= end) continue;
        for (int y = start; y < end; y++)
            ScanlineIndices[writePos[y]++] = static_cast<u16>(i);
    }

    // Balancear los cortes de banda por cantidad de poligonos activos en cada fila
    // (soporta 2..4 bandas paralelas con carga equitativa entre hilos).
    int numBands = 1;
    if (AllowParallelBands.load(std::memory_order_relaxed) && npolys >= BandParallelThreshold)
        numBands = std::clamp(MaxParallelBands.load(std::memory_order_relaxed), 1, kMaxBandWorkers + 1);
    BandBounds[0] = 0;
    if (total > 0 && numBands >= 2)
    {
        int prevSplit = 0;
        u32 accum = 0;
        int y = 0;
        for (int b = 1; b < numBands; ++b)
        {
            const u32 target = static_cast<u32>((static_cast<u64>(total) * b) / numBands);
            const int minY = prevSplit + 8;
            const int maxY = 192 - (numBands - b) * 8;
            int split = std::clamp(minY, 8, 184);
            while (y < 192)
            {
                accum += ScanlineCounts[y++];
                if (accum >= target)
                {
                    split = std::clamp(y, minY, maxY);
                    break;
                }
            }
            if (y < split) y = split;
            BandBounds[b] = split;
            prevSplit = split;
        }
        BandBounds[numBands] = 192;
        ActiveBandCount = numBands;
    }
    else
    {
        BandBounds[1] = 192;
        ActiveBandCount = 1;
    }
    ScanlineBucketsActive = true;
}

void SoftRenderer3D::RenderBandScanline(int workerIdx, s32 y)
{
    BandWorkerState& st = BandWorkers[workerIdx];
    if (!ScanlineBucketsActive || y < st.StartY || y >= st.EndY)
        return;

    st.PrevIsShadowMask = false;
    const u32 begin = ScanlineOffsets[y];
    const u32 end = ScanlineOffsets[y + 1];
    if (Depth16Active)
    {
        for (u32 k = begin; k < end; ++k)
        {
            RendererPolygon* rp = &st.PolygonList[ScanlineIndices[k]];
            const int dt = GetDepthTestMode(rp->PolyData);
            if (rp->PolyData->IsShadowMask)
            {
                switch (dt)
                {
                case 0: RenderShadowMaskScanline<0, true, true>(rp, y, &st); break;
                case 1: RenderShadowMaskScanline<1, true, true>(rp, y, &st); break;
                case 2: RenderShadowMaskScanline<2, true, true>(rp, y, &st); break;
                default: RenderShadowMaskScanline<3, true, true>(rp, y, &st); break;
                }
            }
            else
            {
                switch (dt)
                {
                case 0: RenderPolygonScanline<0, true, true>(rp, y, &st); break;
                case 1: RenderPolygonScanline<1, true, true>(rp, y, &st); break;
                case 2: RenderPolygonScanline<2, true, true>(rp, y, &st); break;
                default: RenderPolygonScanline<3, true, true>(rp, y, &st); break;
                }
            }
        }
    }
    else
    {
        for (u32 k = begin; k < end; ++k)
        {
            RendererPolygon* rp = &st.PolygonList[ScanlineIndices[k]];
            const int dt = GetDepthTestMode(rp->PolyData);
            if (rp->PolyData->IsShadowMask)
            {
                switch (dt)
                {
                case 0: RenderShadowMaskScanline<0, false, true>(rp, y, &st); break;
                case 1: RenderShadowMaskScanline<1, false, true>(rp, y, &st); break;
                case 2: RenderShadowMaskScanline<2, false, true>(rp, y, &st); break;
                default: RenderShadowMaskScanline<3, false, true>(rp, y, &st); break;
                }
            }
            else
            {
                switch (dt)
                {
                case 0: RenderPolygonScanline<0, false, true>(rp, y, &st); break;
                case 1: RenderPolygonScanline<1, false, true>(rp, y, &st); break;
                case 2: RenderPolygonScanline<2, false, true>(rp, y, &st); break;
                default: RenderPolygonScanline<3, false, true>(rp, y, &st); break;
                }
            }
        }
    }
}

void SoftRenderer3D::BandThreadFunc(int workerIdx)
{
    BandWorkerState& st = BandWorkers[workerIdx];
    for (;;)
    {
        Platform::Semaphore_Wait(st.SemaStart);
        if (!st.Running.load(std::memory_order_acquire))
            return;

        const int startY = st.StartY;
        const int endY = st.EndY;
        st.PrevIsShadowMask = false;
        RenderBandScanline(workerIdx, startY);
        for (s32 y = startY + 1; y < endY; ++y)
        {
            RenderBandScanline(workerIdx, y);
            // Finalizar solo filas interiores (y-1 esta en [startY+1..endY-2]);
            // las costuras startY y endY-1 se finalizan tras esperar a todas las bandas.
            if (y >= startY + 2)
                ScanlineFinalPass(y - 1);
        }
        if (endY == 192 && endY - 1 > startY)
            ScanlineFinalPass(191);

        Platform::Semaphore_Post(st.SemaDone);
    }
}

void SoftRenderer3D::RenderPolygons(bool threaded, Polygon** polygons, int npolys)
{
    int j = 0;
    for (int i = 0; i < npolys; i++)
    {
        if (polygons[i]->Degenerate) continue;
        SetupPolygon(&PolygonList[j++], polygons[i]);
    }
    for (int i = j; i < LastRendererPolygonCount; i++)
    {
        PolygonList[i].DecodedTex.reset();
        PolygonList[i].DecodedTexPtr = nullptr;
        PolygonList[i].TexResolved = false;
    }
    LastRendererPolygonCount = j;

    BuildScanlineBuckets(j);

    const int numBands = ActiveBandCount;
    const bool useParallelBands = threaded && AllowParallelBands.load(std::memory_order_relaxed) &&
        ScanlineBucketsActive && j >= BandParallelThreshold && numBands >= 2;

    if (useParallelBands)
    {
        const int numWorkers = numBands - 1;
        EnsureBandWorkers(numWorkers);

        // Pre-resolver texturas en un solo hilo antes de despachar las bandas auxiliares,
        // asi DecodedTexPtr es estrictamente de solo lectura durante el raster paralelo.
        for (int i = 0; i < j; ++i)
        {
            RendererPolygon* rp = &PolygonList[i];
            Polygon* poly = rp->PolyData;
            if (poly->YBottom < 0 || poly->YTop >= 192) continue;
            if (!rp->TexResolved)
            {
                rp->DecodedTexPtr = ResolveTextureFast(poly, rp->DecodedTex);
                rp->TexResolved = true;
            }
            for (int w = 0; w < numWorkers; ++w)
            {
                const int startY = BandBounds[w + 1];
                const int endY = BandBounds[w + 2];
                const bool activeInBand =
                    (poly->YTop < endY) &&
                    ((poly->YBottom > startY) || (poly->YTop == poly->YBottom && poly->YTop >= startY));
                if (!activeInBand) continue;
                RendererPolygon* brp = &BandWorkers[w].PolygonList[i];
                if (poly->YTop >= startY)
                {
                    brp->PolyData = rp->PolyData;
                    brp->SlopeL = rp->SlopeL;
                    brp->SlopeR = rp->SlopeR;
                    brp->XL = rp->XL;
                    brp->XR = rp->XR;
                    brp->CurVL = rp->CurVL;
                    brp->CurVR = rp->CurVR;
                    brp->NextVL = rp->NextVL;
                    brp->NextVR = rp->NextVR;
                }
                else
                {
                    SetupPolygon(brp, poly);
                    if (poly->YBottom != poly->YTop)
                    {
                        SetupPolygonLeftEdge(brp, startY);
                        SetupPolygonRightEdge(brp, startY);
                    }
                }
                brp->DecodedTexPtr = rp->DecodedTexPtr;
                brp->TexResolved = true;
            }
        }

        for (int w = 0; w < numWorkers; ++w)
        {
            BandWorkerState& st = BandWorkers[w];
            st.StartY = BandBounds[w + 1];
            st.EndY = BandBounds[w + 2];
            st.NumPolys = j;
            Platform::Semaphore_Post(st.SemaStart);
        }

        // Banda 0 [0..BandBounds[1]-1] en este hilo mientras los auxiliares dibujan [BandBounds[1]..191].
        const int band0End = BandBounds[1];
        RenderScanline(0, j);
        for (s32 y = 1; y < band0End; ++y)
        {
            RenderScanline(y, j);
            ScanlineFinalPass(y - 1);
            if ((y & (ScanlinePublishBatch - 1)) == 0)
                PublishReadyScanlines(y);
        }
        PublishReadyScanlines(band0End - 1);

        for (int w = 0; w < numWorkers; ++w)
            Platform::Semaphore_Wait(BandWorkers[w].SemaDone);

        // Costuras entre bandas: todas las filas ya estan completamente rasterizadas.
        for (int b = 1; b < numBands; ++b)
        {
            const int boundary = BandBounds[b];
            ScanlineFinalPass(boundary - 1);
            ScanlineFinalPass(boundary);
        }
        PrevIsShadowMask = false;
        FlushL1TexCacheStats();
        PublishReadyScanlines(192);
        return;
    }

    RenderScanline(0, j);

    for (s32 y = 1; y < 192; y++)
    {
        RenderScanline(y, j);
        ScanlineFinalPass(y-1);

        if (threaded && (y & (ScanlinePublishBatch - 1)) == 0)
            PublishReadyScanlines(y);
    }

    ScanlineFinalPass(191);
    FlushL1TexCacheStats();

    if (threaded)
        PublishReadyScanlines(192);
}

void SoftRenderer3D::FinishRendering()
{
    if (RenderThreadRunning.load(std::memory_order_acquire) && !GPU3D.AbortFrame)
    {
        std::unique_lock<std::mutex> lk(RenderJobMutex);
        RenderJobCv.wait(lk, [this]() {
            return (!RenderJobPending && !RenderJobActive) ||
                   !RenderThreadRunning.load(std::memory_order_acquire);
        });
    }
}

void SoftRenderer3D::RenderFrame()
{
    ApplyDepthMode();
    auto textureDirty = GPU.VRAMDirty_Texture.DeriveState(GPU.VRAMMap_Texture, GPU);
    auto texPalDirty = GPU.VRAMDirty_TexPal.DeriveState(GPU.VRAMMap_TexPal, GPU);

    bool textureChanged = GPU.MakeVRAMFlat_TextureCoherent(textureDirty);
    bool texPalChanged = GPU.MakeVRAMFlat_TexPalCoherent(texPalDirty);

    InvalidateTextureCache(textureDirty, texPalDirty, textureChanged, texPalChanged);

    FrameIdentical = !(textureChanged || texPalChanged) && GPU3D.RenderFrameIdentical
        && BufferValid;

    if (RenderThreadRunning.load(std::memory_order_acquire))
    {
        ReadyScanlines.store(0, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(RenderJobMutex);
            RenderJobPending = true;
        }
        RenderJobCv.notify_one();
        BufferValid = true;
    }
    else if (!FrameIdentical)
    {
        ClearBuffers();
        RenderPolygons(false, &GPU3D.RenderPolygonRAM[0], GPU3D.RenderNumPolygons);
        BufferValid = true;
    }
}

void SoftRenderer3D::SkipRenderFrame()
{
    // No se lanza este render. Si la escena no era identica a la ultima, ColorBuffer
    // queda obsoleto y el proximo RenderFrame debe rasterizar aunque GPU3D crea que
    // el frame nuevo es identico al que se acaba de saltar.
    BufferValid = BufferValid && GPU3D.RenderFrameIdentical;
}

void SoftRenderer3D::RestartFrame()
{
    SetupRenderThread();
    // Con el siguiente frame saltado no se lanza un render que nadie va a
    // consumir (Finish3DRendering no se ejecuta en frames saltados y quedarian
    // semaforos descompensados). Al limpiar, ColorBuffer ya no es confiable
    // tras un aborto de VCount.
    if (Parent.IsNextFrameSkipped())
    {
        BufferValid = false;
        return;
    }
    EnableRenderThread();
}

void SoftRenderer3D::RenderThreadFunc()
{
    for (;;)
    {
        {
            std::unique_lock<std::mutex> lk(RenderJobMutex);
            RenderJobCv.wait(lk, [this]() {
                return RenderJobPending || RenderJobStop ||
                       !RenderThreadRunning.load(std::memory_order_acquire);
            });
            if (RenderJobStop || !RenderThreadRunning.load(std::memory_order_acquire))
                return;
            RenderJobPending = false;
            RenderJobActive = true;
        }

        if (FrameIdentical)
        { // If no rendering is needed, just say we're done.
            PublishReadyScanlines(192);
        }
        else
        {
            ClearBuffers();
            RenderPolygons(true, &GPU3D.RenderPolygonRAM[0], GPU3D.RenderNumPolygons);
        }

        {
            std::lock_guard<std::mutex> lk(RenderJobMutex);
            RenderJobActive = false;
        }
        RenderJobCv.notify_all();
    }
}

u32* SoftRenderer3D::GetLine(int line)
{
    if (GPU3D.AbortFrame)
    {
        // TODO this isn't accurate
        memset(ScrolledLine, 0, sizeof(ScrolledLine));
        return ScrolledLine;
    }

    if (RenderThreadRunning.load(std::memory_order_relaxed))
    {
        if (line < 192 && ReadyScanlines.load(std::memory_order_acquire) <= line)
        {
            std::unique_lock<std::mutex> lk(ScanlineWaitMutex);
            ScanlineWaiter.store(true, std::memory_order_seq_cst);
            while (ReadyScanlines.load(std::memory_order_seq_cst) <= line &&
                   RenderThreadRunning.load(std::memory_order_acquire) &&
                   !GPU3D.AbortFrame)
            {
                ScanlineWaitCv.wait(lk);
            }
            ScanlineWaiter.store(false, std::memory_order_relaxed);
        }
    }

    u32* rawline = &ColorBuffer[(line * ScanlineWidth) + FirstPixelOffset];
    u16 xpos = GPU3D.RenderXPos;
    if (xpos == 0)
        return rawline;

    // apply X scroll

    if (xpos & 0x100)
    {
        int i = 0, j = xpos;
        for (; j < 512; i++, j++)
            ScrolledLine[i] = 0;
        for (j = 0; i < 256; i++, j++)
            ScrolledLine[i] = rawline[j];
    }
    else
    {
        int i = 0, j = xpos;
        for (; j < 256; i++, j++)
            ScrolledLine[i] = rawline[j];
        for (; i < 256; i++)
            ScrolledLine[i] = 0;
    }

    return ScrolledLine;
}

}
