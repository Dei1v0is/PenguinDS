/*
    Copyright 2016-2026 melonDS team, RSDuck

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

#include "../ARMJIT_x64/ARMJIT_Offsets.h"

.text

#define RCPSR w27
#define RCycles w28
#define RCPU x29

.p2align 4,,15

// Persistent AArch64 dispatch loop:
// void ARM_DispatchLoop(ARM* cpu, JitBlockEntry entry, u64* tsPtr, u64* targetPtr, const u8* codeBase, void* fastMemBase)
// Saves x19..x30 and initializes RMemBase (x26) ONCE per slice, chaining consecutive
// JIT blocks directly via FastBlockLookup until StopExecution != 0, *tsPtr >= *targetPtr,
// region change, or lookup miss (falls back to C++ compiler).
#ifdef __APPLE__
.global _ARM_DispatchLoop
_ARM_DispatchLoop:
#else
.global ARM_DispatchLoop
ARM_DispatchLoop:
#endif
    sub sp, sp, #128
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp x2,  x3,  [sp, #96]
    str x4,       [sp, #112]

    mov RCPU, x0
    mov x26, x5
    ldr RCycles, [RCPU, ARM_Cycles_offset]
    ldr RCPSR, [RCPU, ARM_CPSR_offset]

    br x1

.p2align 4,,15

#ifdef __APPLE__
.global _ARM_Ret
_ARM_Ret:
#else
.global ARM_Ret
ARM_Ret:
#endif
    ldp x2, x3, [sp, #96]          // x2 = tsPtr, x3 = targetPtr
    ldr x9, [x2]
    add x9, x9, w28, sxtw          // curTs += Cycles
    mov w28, wzr
    str x9, [x2]
    str wzr, [RCPU, ARM_Cycles_offset]
    str RCPSR, [RCPU, ARM_CPSR_offset]

    ldr w10, [RCPU, ARM_StopExecution_offset]
    cbnz w10, .Ldispatch_exit

    ldr x11, [x3]                  // live target (handles Reschedule() mid-block)
    cmp x9, x11
    b.hs .Ldispatch_exit

    ldr w10, [RCPU, ARM_R15_offset]
    mov w11, #4
    mov w12, #2
    tst RCPSR, #0x20
    csel w11, w12, w11, ne
    sub w10, w10, w11              // instrAddr = R[15] - (Thumb ? 2 : 4)

    ldr w11, [RCPU, ARM_FastBlockLookupStart_offset]
    ldr w12, [RCPU, ARM_FastBlockLookupSize_offset]
    sub w13, w10, w11              // offset = instrAddr - Start
    cmp w13, w12
    b.hs .Ldispatch_exit

    ldr x14, [RCPU, ARM_FastBlockLookup_offset]
    lsr w13, w13, #1
    ldr x14, [x14, x13, lsl #3]    // entry = FastBlockLookup[offset / 2]
    ldr w15, [RCPU, ARM_Num_offset]
    orr w10, w10, w15              // addr | num
    lsr x16, x14, #32
    cmp w16, w10
    b.ne .Ldispatch_exit

    ldr x4, [sp, #112]             // codeBase
    add x1, x4, w14, uxtw
    br x1

.Ldispatch_exit:
    ldp x29, x30, [sp, #80]
    ldp x27, x28, [sp, #64]
    ldp x25, x26, [sp, #48]
    ldp x23, x24, [sp, #32]
    ldp x21, x22, [sp, #16]
    ldp x19, x20, [sp, #0]
    add sp, sp, #128
    ret

.p2align 4,,15

.global ARM_RestoreContext
ARM_RestoreContext:
    mov sp, x0

    ldp x0, x1, [sp]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x19, [sp, #144]
    ldp x20, x21, [sp, #160]
    ldp x22, x23, [sp, #176]
    ldp x24, x25, [sp, #192]
    ldp x26, x27, [sp, #208]
    ldp x28, x29, [sp, #224]
    ldr x30, [sp, #240]

    ldp x17, x18, [sp, #248]
    mov sp, x17

    br x18

#if !defined(__APPLE__) && !defined(__WIN32__)
.section .note.GNU-stack,"",@progbits
#endif

