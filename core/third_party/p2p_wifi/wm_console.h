#ifndef PENGUINDS_WM_CONSOLE_H
#define PENGUINDS_WM_CONSOLE_H

#include "WMServiceTrace.h"
#include "types.h"
#include <algorithm>
#include <array>

namespace melonDS {

class NDS;

class WMConsole {
public:
    struct HostInfo {
        const char* directory = nullptr;
        const uint64_t* frame = nullptr;
    };

    explicit WMConsole(NDS& nds, void* userData, const char* dataDir = nullptr, const uint64_t* framePtr = nullptr);

    NDS& Machine;
    void* const UserData;
    HostInfo Host;
    u8* const MainRAM;
    const u32 MainRAMMask;

    u64 Timestamp() const;
    u16 VCount() const;
    u16 Control(unsigned cpu) const;
    unsigned Level(unsigned cpu) const;
    u32 Peek() const;
    void Pop();
    void Reply(u32 word);
    void Interrupt(unsigned cpu, unsigned irq);
    void ARM7Write8(u32 a, u8 v);
    void ARM7Write16(u32 a, u16 v);
    void ARM7Write32(u32 a, u32 v);
    std::array<u8, 6> Mac() const;
    u8 RFChipType() const;
    u16 Channels() const;
    void Stop();
    u32 ARM9Reg(unsigned i) const;
    bool IsWMTraceActive() const { return false; }
    u64 TraceWMServiceEvent(const WMServiceTraceMetadata&, const u8*, u32, const u8*, u32) { return ~u64{0}; }
    void TraceBoundary() {}
    WMServiceTrace Trace;
};

} // namespace melonDS

#endif // PENGUINDS_WM_CONSOLE_H
