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

#ifndef ARMJIT_H
#define ARMJIT_H

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>
#include <memory>
#include "types.h"
#include "MemConstants.h"
#include "Args.h"
#include "ARMJIT_Memory.h"

#ifdef JIT_ENABLED
#include "JitBlock.h"

#if defined(__APPLE__) && defined(__aarch64__)
    #include <pthread.h>
#endif

#include "ARMJIT_Compiler.h"

namespace melonDS
{
class ARM;

class JitBlock;
class ARMJIT
{
public:
    ARMJIT(melonDS::NDS& nds, std::optional<JITArgs> jit) noexcept;
    ~ARMJIT() noexcept;
    void InvalidateByAddr(u32) noexcept;
    void CheckAndInvalidateWVRAM(int) noexcept;
    void CheckAndInvalidateITCM() noexcept;
    void Reset() noexcept;
    void JitEnableWrite() noexcept;
    void JitEnableExecute() noexcept;
    void CompileBlock(ARM* cpu) noexcept;
    void ResetBlockCache() noexcept;

    template <u32 num, int region>
    void CheckAndInvalidate(u32 addr) noexcept
    {
        if (!LookupTablesAllocated || !CodeMemRegions[region]) return;
        u32 localAddr = Memory.LocaliseAddress(region, num, addr);
        if (CodeMemRegions[region][(localAddr & 0x7FFFFFF) / 512].Code & (1 << ((localAddr & 0x1FF) / 16)))
            InvalidateByAddr(localAddr);
    }
    JitBlockEntry LookUpBlock(u32 num, u64* entries, u32 offset, u32 addr) noexcept;
    bool SetupExecutableRegion(u32 num, u32 blockAddr, u64*& entry, u32& start, u32& size) noexcept;
    u32 LocaliseCodeAddress(u32 num, u32 addr) const noexcept;

    ARMJIT_Memory Memory;
private:
    int MaxBlockSize {};
    bool LiteralOptimizations = false;
    bool BranchOptimizations = false;
    bool FastMemory = false;

public:
    melonDS::NDS& NDS;
    TinyVector<u32> InvalidLiterals {};
    friend class ARMJIT_Memory;
    void blockSanityCheck(u32 num, u32 blockAddr, JitBlockEntry entry) noexcept;
    void RetireJitBlock(JitBlock* block) noexcept;

    int GetMaxBlockSize() const noexcept { return MaxBlockSize; }
    bool LiteralOptimizationsEnabled() const noexcept { return LiteralOptimizations; }
    bool BranchOptimizationsEnabled() const noexcept { return BranchOptimizations; }
    bool FastMemoryEnabled() const noexcept { return FastMemory && Memory.IsFastMemMapped(); }

    struct JitStats {
        uint64_t blocksCompiled = 0;
        uint64_t blocksRestored = 0;
        uint64_t invalidations = 0;
        uint64_t cacheResets = 0;
        uint64_t compileTimeNs = 0;
    };
    JitStats GetStats() const noexcept {
        JitStats s{};
        s.blocksCompiled = StatBlocksCompiled.load(std::memory_order_relaxed);
        s.blocksRestored = StatBlocksRestored.load(std::memory_order_relaxed);
        s.invalidations = StatInvalidations.load(std::memory_order_relaxed);
        s.cacheResets = StatCacheResets.load(std::memory_order_relaxed);
        s.compileTimeNs = StatCompileTimeNs.load(std::memory_order_relaxed);
        return s;
    }

    int JitWriteDepth = 0;
    std::atomic<uint64_t> StatBlocksCompiled{0};
    std::atomic<uint64_t> StatBlocksRestored{0};
    std::atomic<uint64_t> StatInvalidations{0};
    std::atomic<uint64_t> StatCacheResets{0};
    std::atomic<uint64_t> StatCompileTimeNs{0};

    void SetJITArgs(JITArgs args) noexcept;
    void SetMaxBlockSize(int size) noexcept;
    void SetLiteralOptimizations(bool enabled) noexcept;
    void SetBranchOptimizations(bool enabled) noexcept;
    void SetFastMemory(bool enabled) noexcept;

    Compiler JITCompiler;
    std::unordered_map<u32, JitBlock*> JitBlocks9 {};
    std::unordered_map<u32, JitBlock*> JitBlocks7 {};

    std::unordered_map<u32, JitBlock*> RestoreCandidates {};

    u32 RegionSizes[ARMJIT_Memory::memregions_Count] {};
    bool LookupTablesAllocated = false;
    bool LookupTablesAreMmap[ARMJIT_Memory::memregions_Count] {};

    AddressRange* CodeIndexITCM = nullptr;
    AddressRange* CodeIndexMainRAM = nullptr;
    AddressRange* CodeIndexSWRAM = nullptr;
    AddressRange* CodeIndexVRAM = nullptr;
    AddressRange* CodeIndexARM9BIOS = nullptr;
    AddressRange* CodeIndexARM7BIOS = nullptr;
    AddressRange* CodeIndexARM7WRAM = nullptr;
    AddressRange* CodeIndexARM7WVRAM = nullptr;
    AddressRange* CodeIndexBIOS9DSi = nullptr;
    AddressRange* CodeIndexBIOS7DSi = nullptr;
    AddressRange* CodeIndexNWRAM_A = nullptr;
    AddressRange* CodeIndexNWRAM_B = nullptr;
    AddressRange* CodeIndexNWRAM_C = nullptr;

    u64* FastBlockLookupITCM = nullptr;
    u64* FastBlockLookupMainRAM = nullptr;
    u64* FastBlockLookupSWRAM = nullptr;
    u64* FastBlockLookupVRAM = nullptr;
    u64* FastBlockLookupARM9BIOS = nullptr;
    u64* FastBlockLookupARM7BIOS = nullptr;
    u64* FastBlockLookupARM7WRAM = nullptr;
    u64* FastBlockLookupARM7WVRAM = nullptr;
    u64* FastBlockLookupBIOS9DSi = nullptr;
    u64* FastBlockLookupBIOS7DSi = nullptr;
    u64* FastBlockLookupNWRAM_A = nullptr;
    u64* FastBlockLookupNWRAM_B = nullptr;
    u64* FastBlockLookupNWRAM_C = nullptr;

    AddressRange* CodeMemRegions[ARMJIT_Memory::memregions_Count] {};
    u64* FastBlockLookupRegions[ARMJIT_Memory::memregions_Count] {};

    void AllocateLookupTables() noexcept;
    void FreeLookupTables() noexcept;
};
}

// Defined in assembly
#if defined(__aarch64__)
extern "C" void ARM_DispatchLoop(
    melonDS::ARM* cpu,
    melonDS::JitBlockEntry entry,
    melonDS::u64* tsPtr,
    melonDS::u64* targetPtr,
    const melonDS::u8* codeBase,
    void* fastMemBase
);
#else
extern "C" void ARM_Dispatch(melonDS::ARM* cpu, melonDS::JitBlockEntry entry);
#endif
#else
namespace melonDS
{
class ARM;

// This version is a stub; the methods all do nothing,
// but there's still a Memory member.
class ARMJIT
{
public:
    ARMJIT(melonDS::NDS& nds, std::optional<JITArgs>) noexcept : Memory(nds) {}
    ~ARMJIT() noexcept {}
    void InvalidateByAddr(u32) noexcept {}
    void CheckAndInvalidateWVRAM(int) noexcept {}
    void CheckAndInvalidateITCM() noexcept {}
    void Reset() noexcept {}
    void JitEnableWrite() noexcept {}
    void JitEnableExecute() noexcept {}
    void CompileBlock(ARM*) noexcept {}
    void ResetBlockCache() noexcept {}
    template <u32, int>
    void CheckAndInvalidate(u32 addr) noexcept {}

    ARMJIT_Memory Memory;
};
}
#endif // JIT_ENABLED

#endif // ARMJIT_H

