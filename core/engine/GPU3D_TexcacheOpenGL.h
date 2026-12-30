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

    Modified by PenguinDS (2026-12-29): replaced per-size GL_TEXTURE_2D_ARRAY
    buckets with a single shelf-packed GL_TEXTURE_2D atlas (GL_RGBA8UI) to
    eliminate texture-switch batch breaks and shrink mobile VRAM/RSS usage.
*/

#ifndef GPU3D_TEXCACHEOPENGL
#define GPU3D_TEXCACHEOPENGL

#ifdef OGLRENDERER_ENABLED

#include <unordered_map>
#include <vector>

#include "GPU3D_Texcache.h"
#include "OpenGLSupport.h"

namespace melonDS
{

class TexAtlasOpenGL
{
public:
    static constexpr u32 kAtlasWidth = 2048;
    static constexpr u32 kInitialAtlasHeight = 1024;
    static constexpr u32 kMaxAtlasHeight = 2048;

    struct Stats
    {
        u64 Hits = 0;
        u64 Misses = 0;
        u64 Invalidations = 0;
        u64 AtlasResets = 0;
        u64 AtlasBytes = 0;
        u64 CacheEntries = 0;
    };

    explicit TexAtlasOpenGL(melonDS::GPU& gpu) noexcept;
    ~TexAtlasOpenGL() = default;

    bool Init();
    void Reset();
    void BeginFrame() noexcept { FrameCounter++; }
    bool Update(u8& clrBitmapDirty);

    // Returns true and packs (x | (y << 16)) into outPackedOrigin.
    // Returns false only if the atlas needs a rebuild/grow (caller resets and retries once).
    bool GetTexture(u32 texParam, u32 palBase, u32& outPackedOrigin);

    [[nodiscard]] GLuint GetTextureID() const noexcept { return AtlasTex; }
    [[nodiscard]] bool NeedsGrow() const noexcept { return GrowRequested; }
    bool GrowIfNeeded();
    Stats ConsumeStats() noexcept;

private:
    struct AtlasRect
    {
        u16 X = 0;
        u16 Y = 0;
    };

    struct CacheEntry
    {
        u32 TextureRAMStart[2] {};
        u32 TextureRAMSize[2] {};
        u32 TexPalStart = 0;
        u32 TexPalSize = 0;
        u8 WidthLog2 = 0;
        u8 HeightLog2 = 0;
        AtlasRect Rect {};
        u64 TextureHash[2] {};
        u64 TexPalHash = 0;
        u64 LastUsedFrame = 0;
    };

    static u64 MaskedHash(const u8* vram, u32 vramSize, u32 addr, u32 size) noexcept;
    static bool ComputeDirtyRange(const u64* dirty, u32 numWords, u32& minBit, u32& maxBit) noexcept;
    static bool CheckInvalid(u32 start, u32 size, u64 oldHash, const u64* dirty,
                             const u8* vram, u32 vramSize, u32 minDirtyBit, u32 maxDirtyBit) noexcept;
    bool AllocateRect(u32 width, u32 height, u32 widthLog2, u32 heightLog2, AtlasRect& outRect);
    u32 EvictStaleEntries(u64 minAgeFrames) noexcept;
    void ClearCacheState() noexcept;
    void RecreateAtlasTexture(u32 height);

    melonDS::GPU& GPU;
    GLuint AtlasTex = 0;
    u32 AtlasHeight = kInitialAtlasHeight;
    u32 ShelfX = 0;
    u32 ShelfY = 0;
    u32 ShelfHeight = 0;
    bool GrowRequested = false;
    u8 FailedWidthLog2 = 0;
    u8 FailedHeightLog2 = 0;

    // Two-slot direct-mapped memoization cache ahead of unordered_map lookups.
    static constexpr u32 kMemoSlots = 2;
    u64 MemoKey[kMemoSlots] {0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull};
    u32 MemoOrigin[kMemoSlots] {0, 0};
    bool MemoValid[kMemoSlots] {false, false};
    void ClearMemo() noexcept {
        MemoValid[0] = false;
        MemoValid[1] = false;
    }

    std::unordered_map<u64, CacheEntry> Cache;
    std::vector<AtlasRect> FreeRects[8][8] {};
    std::vector<u32> DecodingBuffer;
    u64 FrameCounter = 0;
    Stats CurStats {};
};

} // namespace melonDS

#endif // OGLRENDERER_ENABLED

#endif // GPU3D_TEXCACHEOPENGL
