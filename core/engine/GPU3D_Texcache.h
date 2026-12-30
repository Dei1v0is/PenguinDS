#ifndef GPU3D_TEXCACHE
#define GPU3D_TEXCACHE

#include "types.h"
#include "GPU.h"

#include <assert.h>
#include <unordered_map>
#include <vector>

#define XXH_STATIC_LINKING_ONLY
#include "xxhash/xxhash.h"

namespace melonDS
{

inline u32 TextureWidth(u32 texparam)
{
    return 8 << ((texparam >> 20) & 0x7);
}

inline u32 TextureHeight(u32 texparam)
{
    return 8 << ((texparam >> 23) & 0x7);
}

enum
{
    outputFmt_RGB6A5,
    outputFmt_RGBA8,
    outputFmt_BGRA8
};

template <int outputFmt>
void ConvertBitmapTexture(u32 width, u32 height, u32* output, u32 addr, GPU& gpu);
template <int outputFmt>
void ConvertCompressedTexture(u32 width, u32 height, u32* output, u32 addr, u32 addrAux, u32 palAddr, GPU& gpu);
template <int outputFmt, int X, int Y>
void ConvertAXIYTexture(u32 width, u32 height, u32* output, u32 addr, u32 palAddr, GPU& gpu);
template <int outputFmt, int colorBits>
void ConvertNColorsTexture(u32 width, u32 height, u32* output, u32 addr, u32 palAddr, bool color0Transparent, GPU& gpu);

template <typename TexLoaderT, typename TexHandleT>
class Texcache
{
public:
    Texcache(melonDS::GPU& gpu, const TexLoaderT& texloader)
        : GPU(gpu), TexLoader(texloader) // probably better if this would be a move constructor???
    {}

    u64 MaskedHash(u8* vram, u32 vramSize, u32 addr, u32 size)
    {
        u64 hash = 0;

        while (size > 0)
        {
            u32 pieceSize;
            if (addr + size > vramSize)
                // wraps around, only do the part inside
                pieceSize = vramSize - addr;
            else
                // fits completely inside
                pieceSize = size;

            hash = XXH64(&vram[addr], pieceSize, hash);

            addr += pieceSize;
            addr &= (vramSize - 1);
            assert(size >= pieceSize);
            size -= pieceSize;
        }

        return hash;
    }

    bool CheckInvalid(u32 start, u32 size, u64 oldHash, u64* dirty, u8* vram, u32 vramSize,
                      u32 minDirtyBit, u32 maxDirtyBit)
    {
        u32 startBit = start / VRAMDirtyGranularity;
        u32 bitsCount = ((start + size + VRAMDirtyGranularity - 1) / VRAMDirtyGranularity) - startBit;
        u32 endBit = startBit + bitsCount - 1;
        const u32 totalBits = vramSize / VRAMDirtyGranularity;
        if (endBit < totalBits)
        {
            if (endBit < minDirtyBit || startBit > maxDirtyBit)
                return false;
        }

        u32 startEntry = startBit >> 6;
        u64 entriesCount = ((startBit + bitsCount + 0x3F) >> 6) - startEntry;
        for (u32 j = startEntry; j < startEntry + entriesCount; j++)
        {
            if (GetRangedBitMask(j, startBit, bitsCount) & dirty[j & ((totalBits >> 6) - 1)])
            {
                // Hash at most once: if the full content still matches oldHash, no later
                // dirty word can make the same buffer hash differ.
                return MaskedHash(vram, vramSize, start, size) != oldHash;
            }
        }

        return false;
    }

    static bool ComputeDirtyRange(const u64* dirty, u32 numWords, u32& minBit, u32& maxBit) noexcept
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

    struct Stats
    {
        u64 Hits = 0;
        u64 Misses = 0;
        u64 Invalidations = 0;
        u64 Evictions = 0;
        u64 ArrayAllocs = 0;
        u64 TotalArrayBytes = 0;
        u64 CacheEntries = 0;
    };

    Stats ConsumeStats() noexcept
    {
        Stats s = CurStats;
        s.CacheEntries = Cache.size();
        CurStats.Hits = 0;
        CurStats.Misses = 0;
        CurStats.Invalidations = 0;
        CurStats.Evictions = 0;
        CurStats.ArrayAllocs = 0;
        return s;
    }

    void BeginFrame() noexcept
    {
        FrameCounter++;
    }

    void EvictStaleIfOverBudget(u64 maxArrayBytes = 24ull * 1024ull * 1024ull)
    {
        if (CurStats.TotalArrayBytes <= maxArrayBytes || Cache.empty())
            return;
        // Evict entries untouched for >= 120 frames (~2 seconds) so their array layers
        // can be reused without allocating more GPU texture arrays during long sessions.
        const u64 cutoff = (FrameCounter > 120) ? (FrameCounter - 120) : 0;
        if (cutoff == 0) return;
        for (auto it = Cache.begin(); it != Cache.end();)
        {
            if (it->second.LastUsedFrame < cutoff)
            {
                FreeTextures[it->second.WidthLog2][it->second.HeightLog2].push_back(it->second.Texture);
                CurStats.Evictions++;
                it = Cache.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    bool Update(u8& clrBitmapDirty)
    {
        auto textureDirty = GPU.VRAMDirty_Texture.DeriveState(GPU.VRAMMap_Texture, GPU);
        auto texPalDirty = GPU.VRAMDirty_TexPal.DeriveState(GPU.VRAMMap_TexPal, GPU);

        bool textureChanged = GPU.MakeVRAMFlat_TextureCoherent(textureDirty);
        bool texPalChanged = GPU.MakeVRAMFlat_TexPalCoherent(texPalDirty);

        clrBitmapDirty = 0;

        if (textureChanged || texPalChanged)
        {
            u32 texMinBit = 0, texMaxBit = 0;
            u32 palMinBit = 0, palMaxBit = 0;
            const bool hasTexDirty = textureChanged &&
                ComputeDirtyRange(textureDirty.Data, sizeof(GPU.VRAMFlat_Texture) / (VRAMDirtyGranularity * 64), texMinBit, texMaxBit);
            const bool hasPalDirty = texPalChanged &&
                ComputeDirtyRange(texPalDirty.Data, sizeof(GPU.VRAMFlat_TexPal) / (VRAMDirtyGranularity * 64), palMinBit, palMaxBit);

            // check if slots 2 and 3 are dirty (for the clear bitmap)
            for (u32 j = (0x40000/(VRAMDirtyGranularity*64)); j < (0x60000/(VRAMDirtyGranularity*64)); j++)
            {
                if (textureDirty.Data[j])
                {
                    clrBitmapDirty |= (1<<0);
                    break;
                }
            }
            for (u32 j = (0x60000/(VRAMDirtyGranularity*64)); j < (0x80000/(VRAMDirtyGranularity*64)); j++)
            {
                if (textureDirty.Data[j])
                {
                    clrBitmapDirty |= (1<<1);
                    break;
                }
            }

            if (hasTexDirty || hasPalDirty)
            {
                for (auto it = Cache.begin(); it != Cache.end();)
                {
                    TexCacheEntry& entry = it->second;
                    if (hasTexDirty)
                    {
                        for (u32 i = 0; i < 2; i++)
                        {
                            if (entry.TextureRAMSize[i] &&
                                CheckInvalid(entry.TextureRAMStart[i], entry.TextureRAMSize[i],
                                        entry.TextureHash[i],
                                        textureDirty.Data,
                                        GPU.VRAMFlat_Texture, sizeof(GPU.VRAMFlat_Texture),
                                        texMinBit, texMaxBit))
                                goto invalidate;
                        }
                    }

                    if (hasPalDirty && entry.TexPalSize > 0)
                    {
                        if (CheckInvalid(entry.TexPalStart, entry.TexPalSize,
                                entry.TexPalHash,
                                texPalDirty.Data,
                                GPU.VRAMFlat_TexPal, sizeof(GPU.VRAMFlat_TexPal),
                                palMinBit, palMaxBit))
                            goto invalidate;
                    }

                    it++;
                    continue;
                invalidate:
                    FreeTextures[entry.WidthLog2][entry.HeightLog2].push_back(entry.Texture);
                    CurStats.Invalidations++;
                    it = Cache.erase(it);
                }
            }

            return true;
        }

        return false;
    }

    void GetTexture(u32 texParam, u32 palBase, TexHandleT& textureHandle, u32& layer, u32*& helper)
    {
        // remove sampling and texcoord gen params
        texParam &= ~0xC00F0000;

        u32 fmt = (texParam >> 26) & 0x7;
        u64 key = texParam;
        if (fmt != 7)
        {
            key |= (u64)palBase << 32;
            if (fmt == 5)
                key &= ~((u64)1 << 29);
        }
        //printf("%" PRIx64 " %" PRIx32 " %" PRIx32 "\n", key, texParam, palBase);

        assert(fmt != 0 && "no texture is not a texture format!");

        auto it = Cache.find(key);

        if (it != Cache.end())
        {
            it->second.LastUsedFrame = FrameCounter;
            CurStats.Hits++;
            textureHandle = it->second.Texture.TextureID;
            layer = it->second.Texture.Layer;
            helper = &it->second.LastVariant;
            return;
        }
        CurStats.Misses++;

        u32 widthLog2 = (texParam >> 20) & 0x7;
        u32 heightLog2 = (texParam >> 23) & 0x7;
        u32 width = 8 << widthLog2;
        u32 height = 8 << heightLog2;

        u32 addr = (texParam & 0xFFFF) * 8;

        TexCacheEntry entry = {0};

        entry.TextureRAMStart[0] = addr;
        entry.WidthLog2 = widthLog2;
        entry.HeightLog2 = heightLog2;

        // apparently a new texture
        if (fmt == 7)
        {
            entry.TextureRAMSize[0] = width*height*2;

            ConvertBitmapTexture<outputFmt_RGB6A5>(width, height, DecodingBuffer, addr, GPU);
        }
        else if (fmt == 5)
        {
            u32 slot1addr = 0x20000 + ((addr & 0x1FFFC) >> 1);
            if (addr >= 0x40000)
                slot1addr += 0x10000;

            entry.TextureRAMSize[0] = width*height/16*4;
            entry.TextureRAMStart[1] = slot1addr;
            entry.TextureRAMSize[1] = width*height/16*2;
            entry.TexPalStart = palBase*16;
            entry.TexPalSize = 0x10000;

            ConvertCompressedTexture<outputFmt_RGB6A5>(width, height, DecodingBuffer, addr, slot1addr, entry.TexPalStart, GPU);
        }
        else
        {
            u32 texSize, palAddr = palBase*16, numPalEntries;
            switch (fmt)
            {
            case 1: texSize = width*height; numPalEntries = 32; break;
            case 6: texSize = width*height; numPalEntries = 8; break;
            case 2: texSize = width*height/4; numPalEntries = 4; palAddr >>= 1; break;
            case 3: texSize = width*height/2; numPalEntries = 16; break;
            case 4: texSize = width*height; numPalEntries = 256; break;
            }

            palAddr &= 0x1FFFF;

            /*printf("creating texture | fmt: %d | %dx%d | %08x | %08x\n", fmt, width, height, addr, palAddr);
            svcSleepThread(1000*1000);*/

            entry.TextureRAMSize[0] = texSize;
            entry.TexPalStart = palAddr;
            entry.TexPalSize = numPalEntries*2;

            //assert(entry.TexPalStart+entry.TexPalSize <= 128*1024*1024);

            bool color0Transparent = texParam & (1 << 29);

            switch (fmt)
            {
            case 1: ConvertAXIYTexture<outputFmt_RGB6A5, 3, 5>(width, height, DecodingBuffer, addr, palAddr, GPU); break;
            case 6: ConvertAXIYTexture<outputFmt_RGB6A5, 5, 3>(width, height, DecodingBuffer, addr, palAddr, GPU); break;
            case 2: ConvertNColorsTexture<outputFmt_RGB6A5, 2>(width, height, DecodingBuffer, addr, palAddr, color0Transparent, GPU); break;
            case 3: ConvertNColorsTexture<outputFmt_RGB6A5, 4>(width, height, DecodingBuffer, addr, palAddr, color0Transparent, GPU); break;
            case 4: ConvertNColorsTexture<outputFmt_RGB6A5, 8>(width, height, DecodingBuffer, addr, palAddr, color0Transparent, GPU); break;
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

        auto& texArrays = TexArrays[widthLog2][heightLog2];
        auto& freeTextures = FreeTextures[widthLog2][heightLog2];

        if (freeTextures.size() == 0)
        {
            EvictStaleIfOverBudget();
        }
        if (freeTextures.size() == 0)
        {
            texArrays.resize(texArrays.size()+1);
            TexHandleT& array = texArrays[texArrays.size()-1];

            // Allocate compact 2 MiB chunks (up to 32 layers) instead of 8 MiB bursts
            // to keep RSS/VRAM lean on mobile devices.
            const u32 layerBytes = width * height * 4;
            u32 layers = std::clamp<u32>((2 * 1024 * 1024) / layerBytes, 1u, 32u);

            array = TexLoader.GenerateTexture(width, height, layers);
            CurStats.ArrayAllocs++;
            CurStats.TotalArrayBytes += static_cast<u64>(layerBytes) * static_cast<u64>(layers);

            for (u32 i = 0; i < layers; i++)
            {
                freeTextures.push_back(TexArrayEntry{array, i});
            }
        }

        TexArrayEntry storagePlace = freeTextures[freeTextures.size()-1];
        freeTextures.pop_back();

        entry.Texture = storagePlace;
        entry.LastUsedFrame = FrameCounter;

        TexLoader.UploadTexture(storagePlace.TextureID, width, height, storagePlace.Layer, DecodingBuffer);
        //printf("using storage place %d %d | %d %d (%d)\n", width, height, storagePlace.TexArrayIdx, storagePlace.LayerIdx, array.ImageDescriptor);

        textureHandle = storagePlace.TextureID;
        layer = storagePlace.Layer;
        helper = &Cache.emplace(std::make_pair(key, entry)).first->second.LastVariant;
    }

    void Reset()
    {
        for (u32 i = 0; i < 8; i++)
        {
            for (u32 j = 0; j < 8; j++)
            {
                for (u32 k = 0; k < TexArrays[i][j].size(); k++)
                    TexLoader.DeleteTexture(TexArrays[i][j][k]);
                TexArrays[i][j].clear();
                FreeTextures[i][j].clear();
            }
        }
        Cache.clear();
        CurStats = Stats{};
        FrameCounter = 0;
    }

private:
    melonDS::GPU& GPU;

    struct TexArrayEntry
    {
        TexHandleT TextureID;
        u32 Layer;
    };

    struct TexCacheEntry
    {
        u32 LastVariant {}; // very cheap way to make variant lookup faster

        u32 TextureRAMStart[2] {}, TextureRAMSize[2] {};
        u32 TexPalStart {}, TexPalSize {};
        u8 WidthLog2 {}, HeightLog2 {};
        TexArrayEntry Texture {};
        u64 LastUsedFrame {};

        u64 TextureHash[2] {};
        u64 TexPalHash {};
    };
    std::unordered_map<u64, TexCacheEntry> Cache;
    Stats CurStats {};
    u64 FrameCounter = 0;

    TexLoaderT TexLoader;

    std::vector<TexArrayEntry> FreeTextures[8][8] {};
    std::vector<TexHandleT> TexArrays[8][8] {};

    u32 DecodingBuffer[1024*1024] {};
};

}

#endif