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

    Modified by PenguinDS (2026-12-29): single shelf-packed GL_TEXTURE_2D atlas
    (GL_RGBA8UI) with exact dirty-range invalidation and same-size free-list reuse.
*/

#include "GPU3D_TexcacheOpenGL.h"

#ifdef OGLRENDERER_ENABLED

#include <algorithm>
#include <cstring>

#define XXH_STATIC_LINKING_ONLY
#include "xxhash/xxhash.h"

namespace melonDS
{

TexAtlasOpenGL::TexAtlasOpenGL(melonDS::GPU& gpu) noexcept
    : GPU(gpu)
{
}

void TexAtlasOpenGL::RecreateAtlasTexture(u32 height)
{
    if (AtlasTex)
    {
        glDeleteTextures(1, &AtlasTex);
        AtlasTex = 0;
    }
    AtlasHeight = height;
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &AtlasTex);
    glBindTexture(GL_TEXTURE_2D, AtlasTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8UI, kAtlasWidth, AtlasHeight);
    CurStats.AtlasBytes = static_cast<u64>(kAtlasWidth) * static_cast<u64>(AtlasHeight) * 4ull;
}

bool TexAtlasOpenGL::Init()
{
    if (DecodingBuffer.size() < 1024 * 1024)
        DecodingBuffer.resize(1024 * 1024);
    ClearCacheState();
    RecreateAtlasTexture(kInitialAtlasHeight);
    return AtlasTex != 0;
}

void TexAtlasOpenGL::ClearCacheState() noexcept
{
    Cache.clear();
    ClearMemo();
    for (u32 i = 0; i < 8; i++)
        for (u32 j = 0; j < 8; j++)
            FreeRects[i][j].clear();
    ShelfX = 0;
    ShelfY = 0;
    ShelfHeight = 0;
    GrowRequested = false;
    FailedWidthLog2 = 0;
    FailedHeightLog2 = 0;
}

u32 TexAtlasOpenGL::EvictStaleEntries(u64 minAgeFrames) noexcept
{
    if (Cache.empty() || FrameCounter <= minAgeFrames)
        return 0;
    const u64 cutoff = FrameCounter - minAgeFrames;
    u32 evicted = 0;
    for (auto it = Cache.begin(); it != Cache.end();)
    {
        if (it->second.LastUsedFrame < cutoff)
        {
            FreeRects[it->second.WidthLog2][it->second.HeightLog2].push_back(it->second.Rect);
            it = Cache.erase(it);
            evicted++;
        }
        else
        {
            ++it;
        }
    }
    if (evicted > 0) ClearMemo();
    return evicted;
}

void TexAtlasOpenGL::Reset()
{
    ClearCacheState();
    if (AtlasTex)
    {
        glDeleteTextures(1, &AtlasTex);
        AtlasTex = 0;
    }
    CurStats = Stats{};
    FrameCounter = 0;
}

bool TexAtlasOpenGL::GrowIfNeeded()
{
    if (!GrowRequested) return false;

    // Try recycling stale same-size slots before wiping the entire atlas (avoids stutter spikes).
    const u32 wLog = FailedWidthLog2 & 7u;
    const u32 hLog = FailedHeightLog2 & 7u;
    if (EvictStaleEntries(120) > 0 && !FreeRects[wLog][hLog].empty())
    {
        GrowRequested = false;
        return AtlasTex != 0;
    }
    if (EvictStaleEntries(2) > 0 && !FreeRects[wLog][hLog].empty())
    {
        GrowRequested = false;
        return AtlasTex != 0;
    }

    const u32 nextH = (AtlasHeight < kMaxAtlasHeight) ? kMaxAtlasHeight : AtlasHeight;
    ClearCacheState();
    RecreateAtlasTexture(nextH);
    CurStats.AtlasResets++;
    return AtlasTex != 0;
}

TexAtlasOpenGL::Stats TexAtlasOpenGL::ConsumeStats() noexcept
{
    Stats s = CurStats;
    s.CacheEntries = Cache.size();
    CurStats.Hits = 0;
    CurStats.Misses = 0;
    CurStats.Invalidations = 0;
    CurStats.AtlasResets = 0;
    return s;
}

u64 TexAtlasOpenGL::MaskedHash(const u8* vram, u32 vramSize, u32 addr, u32 size) noexcept
{
    u64 hash = 0;
    while (size > 0)
    {
        const u32 pieceSize = (addr + size > vramSize) ? (vramSize - addr) : size;
        hash = XXH64(&vram[addr], pieceSize, hash);
        addr = (addr + pieceSize) & (vramSize - 1);
        size -= pieceSize;
    }
    return hash;
}

bool TexAtlasOpenGL::ComputeDirtyRange(const u64* dirty, u32 numWords, u32& minBit, u32& maxBit) noexcept
{
    minBit = 0xFFFFFFFFu;
    maxBit = 0;
    for (u32 w = 0; w < numWords; w++)
    {
        const u64 v = dirty[w];
        if (!v) continue;
        const u32 lo = (w << 6) + static_cast<u32>(__builtin_ctzll(v));
        const u32 hi = (w << 6) + (63u - static_cast<u32>(__builtin_clzll(v)));
        if (lo < minBit) minBit = lo;
        if (hi > maxBit) maxBit = hi;
    }
    return minBit != 0xFFFFFFFFu;
}

bool TexAtlasOpenGL::CheckInvalid(u32 start, u32 size, u64 oldHash, const u64* dirty,
                                  const u8* vram, u32 vramSize, u32 minDirtyBit, u32 maxDirtyBit) noexcept
{
    const u32 startBit = start / VRAMDirtyGranularity;
    const u32 bitsCount = ((start + size + VRAMDirtyGranularity - 1) / VRAMDirtyGranularity) - startBit;
    const u32 endBit = startBit + bitsCount - 1;
    const u32 totalBits = vramSize / VRAMDirtyGranularity;
    if (endBit < totalBits)
    {
        if (endBit < minDirtyBit || startBit > maxDirtyBit)
            return false;
    }

    const u32 startEntry = startBit >> 6;
    const u64 entriesCount = ((startBit + bitsCount + 0x3F) >> 6) - startEntry;
    const u32 wordMask = (totalBits >> 6) - 1;
    for (u32 j = startEntry; j < startEntry + entriesCount; j++)
    {
        if (GetRangedBitMask(j, startBit, bitsCount) & dirty[j & wordMask])
        {
            return MaskedHash(vram, vramSize, start, size) != oldHash;
        }
    }
    return false;
}

bool TexAtlasOpenGL::Update(u8& clrBitmapDirty)
{
    auto textureDirty = GPU.VRAMDirty_Texture.DeriveState(GPU.VRAMMap_Texture, GPU);
    auto texPalDirty = GPU.VRAMDirty_TexPal.DeriveState(GPU.VRAMMap_TexPal, GPU);

    const bool textureChanged = GPU.MakeVRAMFlat_TextureCoherent(textureDirty);
    const bool texPalChanged = GPU.MakeVRAMFlat_TexPalCoherent(texPalDirty);

    clrBitmapDirty = 0;
    if (!textureChanged && !texPalChanged)
        return false;

    u32 texMinBit = 0, texMaxBit = 0;
    u32 palMinBit = 0, palMaxBit = 0;
    const bool hasTexDirty = textureChanged &&
        ComputeDirtyRange(textureDirty.Data, sizeof(GPU.VRAMFlat_Texture) / (VRAMDirtyGranularity * 64), texMinBit, texMaxBit);
    const bool hasPalDirty = texPalChanged &&
        ComputeDirtyRange(texPalDirty.Data, sizeof(GPU.VRAMFlat_TexPal) / (VRAMDirtyGranularity * 64), palMinBit, palMaxBit);

    for (u32 j = (0x40000 / (VRAMDirtyGranularity * 64)); j < (0x60000 / (VRAMDirtyGranularity * 64)); j++)
    {
        if (textureDirty.Data[j]) { clrBitmapDirty |= (1 << 0); break; }
    }
    for (u32 j = (0x60000 / (VRAMDirtyGranularity * 64)); j < (0x80000 / (VRAMDirtyGranularity * 64)); j++)
    {
        if (textureDirty.Data[j]) { clrBitmapDirty |= (1 << 1); break; }
    }

    if ((hasTexDirty || hasPalDirty) && !Cache.empty())
    {
        bool anyInvalid = false;
        for (auto it = Cache.begin(); it != Cache.end();)
        {
            const CacheEntry& entry = it->second;
            bool invalid = false;
            if (hasTexDirty)
            {
                for (u32 i = 0; i < 2; i++)
                {
                    if (entry.TextureRAMSize[i] &&
                        CheckInvalid(entry.TextureRAMStart[i], entry.TextureRAMSize[i],
                                     entry.TextureHash[i], textureDirty.Data,
                                     GPU.VRAMFlat_Texture, sizeof(GPU.VRAMFlat_Texture),
                                     texMinBit, texMaxBit))
                    {
                        invalid = true;
                        break;
                    }
                }
            }
            if (!invalid && hasPalDirty && entry.TexPalSize > 0)
            {
                invalid = CheckInvalid(entry.TexPalStart, entry.TexPalSize,
                                       entry.TexPalHash, texPalDirty.Data,
                                       GPU.VRAMFlat_TexPal, sizeof(GPU.VRAMFlat_TexPal),
                                       palMinBit, palMaxBit);
            }
            if (invalid)
            {
                FreeRects[entry.WidthLog2][entry.HeightLog2].push_back(entry.Rect);
                CurStats.Invalidations++;
                anyInvalid = true;
                it = Cache.erase(it);
            }
            else
            {
                ++it;
            }
        }
        if (anyInvalid) ClearMemo();
    }
    return true;
}

bool TexAtlasOpenGL::AllocateRect(u32 width, u32 height, u32 widthLog2, u32 heightLog2, AtlasRect& outRect)
{
    auto& freeList = FreeRects[widthLog2][heightLog2];
    if (!freeList.empty())
    {
        outRect = freeList.back();
        freeList.pop_back();
        return true;
    }

    if (ShelfX + width > kAtlasWidth)
    {
        ShelfY += ShelfHeight;
        ShelfX = 0;
        ShelfHeight = 0;
    }
    if (ShelfY + height > AtlasHeight)
    {
        FailedWidthLog2 = static_cast<u8>(widthLog2);
        FailedHeightLog2 = static_cast<u8>(heightLog2);
        GrowRequested = true;
        return false;
    }

    outRect.X = static_cast<u16>(ShelfX);
    outRect.Y = static_cast<u16>(ShelfY);
    ShelfX += width;
    if (height > ShelfHeight) ShelfHeight = height;
    return true;
}

bool TexAtlasOpenGL::GetTexture(u32 texParam, u32 palBase, u32& outPackedOrigin)
{
    texParam &= ~0xC00F0000u;
    const u32 fmt = (texParam >> 26) & 0x7;
    u64 key = texParam;
    if (fmt != 7)
    {
        key |= static_cast<u64>(palBase) << 32;
        if (fmt == 5)
            key &= ~(static_cast<u64>(1) << 29);
    }

    const u32 memoIdx = static_cast<u32>((key ^ (key >> 11)) & (kMemoSlots - 1));
    if (MemoValid[memoIdx] && MemoKey[memoIdx] == key)
    {
        CurStats.Hits++;
        outPackedOrigin = MemoOrigin[memoIdx];
        return true;
    }

    auto it = Cache.find(key);
    if (it != Cache.end())
    {
        it->second.LastUsedFrame = FrameCounter;
        CurStats.Hits++;
        outPackedOrigin = static_cast<u32>(it->second.Rect.X) | (static_cast<u32>(it->second.Rect.Y) << 16);
        MemoKey[memoIdx] = key;
        MemoOrigin[memoIdx] = outPackedOrigin;
        MemoValid[memoIdx] = true;
        return true;
    }
    CurStats.Misses++;

    const u32 widthLog2 = (texParam >> 20) & 0x7;
    const u32 heightLog2 = (texParam >> 23) & 0x7;
    const u32 width = 8u << widthLog2;
    const u32 height = 8u << heightLog2;

    AtlasRect rect{};
    if (!AllocateRect(width, height, widthLog2, heightLog2, rect))
        return false;

    const u32 addr = (texParam & 0xFFFFu) * 8u;
    CacheEntry entry{};
    entry.TextureRAMStart[0] = addr;
    entry.WidthLog2 = static_cast<u8>(widthLog2);
    entry.HeightLog2 = static_cast<u8>(heightLog2);
    entry.Rect = rect;
    entry.LastUsedFrame = FrameCounter;

    u32* decodePtr = DecodingBuffer.data();
    if (fmt == 7)
    {
        entry.TextureRAMSize[0] = width * height * 2;
        ConvertBitmapTexture<outputFmt_RGB6A5>(width, height, decodePtr, addr, GPU);
    }
    else if (fmt == 5)
    {
        u32 slot1addr = 0x20000u + ((addr & 0x1FFFCu) >> 1);
        if (addr >= 0x40000u)
            slot1addr += 0x10000u;
        entry.TextureRAMSize[0] = (width * height / 16u) * 4u;
        entry.TextureRAMStart[1] = slot1addr;
        entry.TextureRAMSize[1] = (width * height / 16u) * 2u;
        entry.TexPalStart = palBase * 16u;
        entry.TexPalSize = 0x10000u;
        ConvertCompressedTexture<outputFmt_RGB6A5>(width, height, decodePtr, addr, slot1addr, entry.TexPalStart, GPU);
    }
    else
    {
        u32 texSize = 0;
        u32 palAddr = palBase * 16u;
        u32 numPalEntries = 0;
        switch (fmt)
        {
        case 1: texSize = width * height; numPalEntries = 32; break;
        case 6: texSize = width * height; numPalEntries = 8; break;
        case 2: texSize = width * height / 4u; numPalEntries = 4; palAddr >>= 1; break;
        case 3: texSize = width * height / 2u; numPalEntries = 16; break;
        case 4: texSize = width * height; numPalEntries = 256; break;
        default: break;
        }
        palAddr &= 0x1FFFFu;
        entry.TextureRAMSize[0] = texSize;
        entry.TexPalStart = palAddr;
        entry.TexPalSize = numPalEntries * 2u;
        const bool color0Transparent = (texParam & (1u << 29)) != 0;

        switch (fmt)
        {
        case 1: ConvertAXIYTexture<outputFmt_RGB6A5, 3, 5>(width, height, decodePtr, addr, palAddr, GPU); break;
        case 6: ConvertAXIYTexture<outputFmt_RGB6A5, 5, 3>(width, height, decodePtr, addr, palAddr, GPU); break;
        case 2: ConvertNColorsTexture<outputFmt_RGB6A5, 2>(width, height, decodePtr, addr, palAddr, color0Transparent, GPU); break;
        case 3: ConvertNColorsTexture<outputFmt_RGB6A5, 4>(width, height, decodePtr, addr, palAddr, color0Transparent, GPU); break;
        case 4: ConvertNColorsTexture<outputFmt_RGB6A5, 8>(width, height, decodePtr, addr, palAddr, color0Transparent, GPU); break;
        default: break;
        }
    }

    for (int i = 0; i < 2; i++)
    {
        if (entry.TextureRAMSize[i])
            entry.TextureHash[i] = MaskedHash(GPU.VRAMFlat_Texture, sizeof(GPU.VRAMFlat_Texture),
                                              entry.TextureRAMStart[i], entry.TextureRAMSize[i]);
    }
    if (entry.TexPalSize)
        entry.TexPalHash = MaskedHash(GPU.VRAMFlat_TexPal, sizeof(GPU.VRAMFlat_TexPal),
                                      entry.TexPalStart, entry.TexPalSize);

    if (!AtlasTex)
        RecreateAtlasTexture(AtlasHeight);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, AtlasTex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, rect.X, rect.Y, width, height,
                    GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, decodePtr);

    Cache.emplace(key, entry);
    outPackedOrigin = static_cast<u32>(rect.X) | (static_cast<u32>(rect.Y) << 16);
    MemoKey[memoIdx] = key;
    MemoOrigin[memoIdx] = outPackedOrigin;
    MemoValid[memoIdx] = true;
    return true;
}

} // namespace melonDS

#endif // OGLRENDERER_ENABLED
