"""Exercise VMM fault dispatch, hooks and continuation with altered copies.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import ctypes
import os
import signal
from pathlib import Path
import shlex
import subprocess
import tempfile


SRC = Path(__file__).resolve().parents[1]
C = (
    ("every vector is an access violation", "switch (fault->Vector)", "switch (WK_FAULT_UNKNOWN)",
     "got.Code == cases[i].Code"),
    ("skip the overflow decode", "return value != 0;", "return 0;",
     "WkFaultDivideOverflow(in.Ip, regs, readOperand, &in) == (int)cases[i].Overflow"),
    ("reuse a consumed slot", "slot->Ready = 0;", "slot->Ready = 1;",
     "!WkFaultTake(table, f.Target, f.Esp, &got)"),
    ("publish a fault the VMM handled", "redirected == slot->Fault.Target",
     "redirected != 0", "!WkFaultReady(&table[0], f.Eip)"),
    ("use an unvalidated EIP", "valid ? fault->Eip : 0", "fault->Eip",
     "info.Code == 0xc0000094U && info.Address == 0"),
    ("lose the write indicator", "(fault->Error >> 1) & 1", "0",
     "got.Parameter[0] == cases[i].P0 && got.Parameter[1] == cases[i].P1"),
    ("keep TF in the VMM frame", "frame[WK_FAULT_FLAGS] &= ~WK_FAULT_TF",
     "frame[WK_FAULT_FLAGS] |= WK_FAULT_TF", "*flags == 0x203"),
    ("reject single step at range start", "ip >= start && ip <= end", "ip > start && ip <= end",
     "WkFaultInRange(1, start, start, end)"),
    ("reject single step at range end", "ip >= start && ip <= end", "ip >= start && ip < end",
     "WkFaultInRange(1, end, start, end)"),
    ("use the following instruction address", "info->Address = --info->ContextEip", "info->Address = info->ContextEip",
     "got.Address == 0x1020 - cases[i].Delta"),
    ("reject the last byte", "ip > start && ip <= end", "ip > start && ip < end",
     "WkFaultInRange(3, end, start, end)"),
    ("use the following instruction address for INTO", "info->Address = info->ContextEip - 1",
     "info->Address = info->ContextEip", "info.Address == end - 1 && info.ContextEip == end"),
    ("back up INTO's context EIP", "info->Address = info->ContextEip - 1",
     "info->Address = --info->ContextEip", "info.Address == end - 1 && info.ContextEip == end"),
    ("reject INTO on the last byte", "vector == 3 || vector == 4", "vector == 3",
     "WkFaultValid(&fault, fault.Cs, fault.Esp, start, end)"),
    ("drop the breakpoint parameters", "info->Count = 3;", "info->Count = 0;",
     "got.Count == cases[i].Count"),
    ("give the MSR exception two parameters", "if (!valid) {\n            info->Count = 2;",
     "if (1) {\n            info->Count = 2;", "got.Count == cases[i].Count"),
)

# Call the actual hook macro in ring 3 for vectors 0, 1, 3 and 4. In the
# return trampoline, omit CLI. Stand in for the debugger service and
# model DR6 in memory because ring 3 cannot access debug registers.
HARNESS = """
section .text
bits 32
global _start
_start:
    cmp dword [_WkVmmFaultHook0-8], 0x25ff06eb
    jne failure
    mov eax, [_WkVmmFaultHook0-4]
    mov dword [eax], previous
    mov eax, [_WkVmmFaultHook1-4]
    mov dword [eax], previous
    mov eax, [_WkVmmFaultHook3-4]
    mov dword [eax], previous
    mov eax, [_WkVmmFaultHook4-4]
    mov dword [eax], previous
    lea eax, [esp-4]
    mov [hook_sp], eax
    mov dword [round], 0
    call run
    cmp dword [observed], 1
    jne failure
    cmp dword [chained], 1
    jne failure
    cmp dword [returned], 0
    jne failure
    inc dword [round]
    call run
    cmp dword [observed], 2
    jne failure
    cmp dword [chained], 2
    jne failure
    cmp dword [returned], 1
    jne failure
    mov dword [hook], _WkVmmFaultHook3
    mov dword [round], 2
    call run
    cmp dword [chained], 3
    jne failure
    inc dword [round]
    call run
    cmp dword [observed], 4
    jne failure
    cmp dword [chained], 3
    jne failure
    mov dword [hook], _WkVmmFaultHook1
    inc dword [round]
    call run
    cmp dword [chained], 4
    jne failure
    cmp dword [model_dr6], 0xffffefff
    jne failure
    cmp dword [dr6_writes], 0
    jne failure
    inc dword [round]
    call run
    cmp dword [observed], 6
    jne failure
    cmp dword [chained], 4
    jne failure
    cmp dword [model_dr6], 0xffffaff0
    jne dr6_not_cleared
    cmp dword [dr6_reads], 3
    jne failure
    cmp dword [dr6_writes], 1
    jne failure
    mov dword [debugger], 1
    mov dword [model_dr6], 0xffffefff
    call run
    cmp dword [observed], 6
    jne failure
    cmp dword [chained], 5
    jne failure
    cmp dword [dr6_reads], 3
    jne failure
    cmp dword [dr6_writes], 1
    jne failure
    cmp dword [model_dr6], 0xffffefff
    jne failure
    mov dword [hook], _WkVmmFaultHook4
    inc dword [round]
    call run
    cmp dword [chained], 6
    jne failure
    inc dword [round]
    call run
    cmp dword [observed], 8
    jne failure
    cmp dword [chained], 6
    jne failure
    cmp dword [returned], 1
    jne failure
    xor ebx, ebx
    jmp finish
dr6_not_cleared:
    mov eax, 4
    mov ebx, 1
    mov ecx, dr6_failure
    mov edx, dr6_failure_end - dr6_failure
    int 0x80
failure:
    mov ebx, 1
finish:
    mov eax, 1
    int 0x80

run:
    sub dword [hook_sp], 4
    mov eax, 0x11111111
    mov ebx, 0x22222222
    mov ecx, 0x33333333
    mov edx, 0x44444444
    mov esi, 0x55555555
    mov edi, 0x66666666
    mov ebp, 0x77777777
    push dword 0xed7
    popfd
    call dword [hook]
    pushfd
    cmp eax, 0x11111111
    jne failure
    cmp ebx, 0x22222222
    jne failure
    cmp ecx, 0x33333333
    jne failure
    cmp edx, 0x44444444
    jne failure
    cmp esi, 0x55555555
    jne failure
    cmp edi, 0x66666666
    jne failure
    cmp ebp, 0x77777777
    jne failure
    cmp esp, [hook_sp]
    jne failure
    pop eax
    and eax, 0xcd5
    cmp eax, 0xcd5
    jne failure
    add dword [hook_sp], 4
    ret

previous:
    pushfd
    pushad
    cmp dword [esp+28], 0x11111111
    jne failure
    cmp dword [esp+16], 0x22222222
    jne failure
    cmp dword [esp+24], 0x33333333
    jne failure
    cmp dword [esp+20], 0x44444444
    jne failure
    cmp dword [esp+4], 0x55555555
    jne failure
    cmp dword [esp], 0x66666666
    jne failure
    cmp dword [esp+8], 0x77777777
    jne failure
    lea eax, [esp+36]
    cmp eax, [hook_sp]
    jne failure
    mov eax, [esp+32]
    and eax, 0xcd5
    cmp eax, 0xcd5
    jne failure
    inc dword [chained]
    popad
    popfd
    ret

_WkVmmDebuggerPresent:
    mov eax, [debugger]
    ret

_WkSehFaultObserve:
    cmp dword [esp+4], 0x77777777
    jne failure
    mov edx, [esp+8]
    cmp edx, [hook_sp]
    jne failure
    cmp dword [esp+16], 0
    jne failure
    xor eax, eax
    mov ax, cs
    cmp dword [esp+20], eax
    jne failure
    xor eax, eax
    cmp dword [esp+12], 1
    jne .dr6
    mov eax, 0xffffefff
.dr6:
    cmp dword [esp+24], eax
    jne failure
    inc dword [observed]
    cmp dword [round], 2
    jae .trap
    cmp dword [esp+12], 0
    jne failure
    cmp dword [round], 0
    je .skip
    mov eax, [edx]
    mov [saved], eax
    mov dword [edx], _WkSehFaultReturn
.skip:
    xor eax, eax
    xor edx, edx
    xor ecx, ecx
    ret
.trap:
    mov eax, 3
    cmp dword [round], 4
    jb .vector
    mov eax, 1
    cmp dword [round], 6
    jb .vector
    mov eax, 4
.vector:
    cmp dword [esp+12], eax
    jne failure
    xor edx, edx
    xor ecx, ecx
    xor eax, eax
    test byte [round], 1
    setnz al
    ret
_WkSehFaultChained:
    mov eax, [esp+4]
    cmp eax, [hook_sp]
    jne failure
    inc dword [returned]
    mov eax, [saved]
    ret

section .data
hook: dd _WkVmmFaultHook0
hook_sp: dd 0
round: dd 0
observed: dd 0
chained: dd 0
returned: dd 0
saved: dd 0
debugger: dd 0
model_dr6: dd 0xffffefff
dr6_reads: dd 0
dr6_writes: dd 0
dr6_failure: db "FAIL i386 hook: claimed #DB did not clear BS and B0-B3 in DR6", 10
dr6_failure_end:
"""


# Run the production observer with a VMM frame in low static storage.
OBSERVE_HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include "vxd_fault.h"

#define __cdecl
typedef unsigned long ULONG, *PULONG;
typedef struct WK_SEH_RANGE {
    unsigned int Start, End, Handler;
    struct WK_SEH_RANGE *Next;
} WK_SEH_RANGE;

static WK_SEH_RANGE first = {0x1000, 0x1100, 0x2000, NULL};
static WK_SEH_RANGE second = {0x1100, 0x1200, 0x2100, NULL};
static WK_SEH_RANGE *ranges;
static WK_FAULT_SLOT faultSlots[WK_FAULT_SLOTS];
static int WkSehBlock = 1, debugger, debuggerCalls;
static union {
    ULONG words[5];
    unsigned int frame[12 + 8];
} vmm;

static int WkVmmDebuggerPresent(void)
{
    ++debuggerCalls;
    return debugger;
}

static void WkSehFaultReturn(void) {}

OBSERVE

int main(void)
{
    static const struct {
        const char *Name;
        unsigned int Vector, Ip, Cs, Flags, Target, Dr6;
        int Reverse, Adjacent, Debugger, ExtraDepth;
    } cases[] = {
        {"adjacent #DB", 1, 0x1100, 0x28, 0x302, 0x2100, 0x4000, 0, 1, 0, 0},
        {"reverse adjacent #DB", 1, 0x1100, 0x28, 0x302, 0x2100, 0x4000, 1, 1, 0, 0},
        {"single step out", 1, 0x1100, 0x28, 0x302, 0x2000, 0x4000, 0, 0, 0, 0},
        {"INT 3", 3, 0x1100, 0x28, 0x202, 0x2000, 0, 0, 1, 0, 0},
        {"reverse INT 3", 3, 0x1100, 0x28, 0x202, 0x2000, 0, 1, 1, 0, 0},
        {"INTO", 4, 0x1100, 0x28, 0x202, 0x2000, 0, 0, 0, 1, 0},
        {"adjacent INTO", 4, 0x1100, 0x28, 0x202, 0x2000, 0, 0, 1, 0, 0},
        {"reverse INTO", 4, 0x1100, 0x28, 0x202, 0x2000, 0, 1, 1, 0, 0},
        {"INTO outside", 4, 0x1000, 0x28, 0x202, 0, 0, 0, 1, 0, 0},
        {"user CS", 4, 0x1100, 0x2b, 0x202, 0, 0, 0, 1, 0, 0},
        {"VM set", 4, 0x1100, 0x28, 0x20202, 0, 0, 0, 1, 0, 0},
        {"flags bit 1 clear", 4, 0x1100, 0x28, 0x200, 0, 0, 0, 1, 0, 0},
        {"different ring-0 CS", 3, 0x1080, 0x30, 0x202, 0, 0, 0, 0, 0, 0},
        {"call through another hook", 4, 0x1080, 0x28, 0x202, 0, 0, 0, 0, 0, 4},
        {"debug VMM depth", 4, 0x1080, 0x28, 0x202, 0, 0, 0, 0, 0, 12},
        {"debugger #DB", 1, 0x1080, 0x28, 0x302, 0, 0x4000, 0, 0, 1, 0},
        {"debugger #BP", 3, 0x1080, 0x28, 0x202, 0, 0, 0, 0, 1, 0},
        {"breakpoint at uncovered end", 1, 0x1100, 0x28, 0x202, 0, 1, 0, 0, 0, 0},
        {"BS and B0 at uncovered end", 1, 0x1100, 0x28, 0x302, 0, 0x4001, 0, 0, 0, 0},
        {"BS and BD at uncovered end", 1, 0x1100, 0x28, 0x302, 0, 0x6000, 0, 0, 0, 0},
        {"BS and BT at uncovered end", 1, 0x1100, 0x28, 0x302, 0, 0xc000, 0, 0, 0, 0},
        {"no BS at uncovered end", 1, 0x1100, 0x28, 0x302, 0, 0, 0, 0, 0, 0},
        {"in-range instruction breakpoint", 1, 0x1080, 0x28, 0x202, 0x2000, 1, 0, 0, 0, 0},
        {"breakpoint at adjacent start", 1, 0x1100, 0x28, 0x202, 0x2100, 1, 0, 1, 0, 0},
    };
    unsigned int i;
    int failures = 0;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        WK_FAULT fault;
        WK_FAULT_SLOT saved[WK_FAULT_SLOTS];
        ULONG *ret = &vmm.words[0];
        unsigned int *frame = vmm.frame + (0x14 + cases[i].ExtraDepth) / 4;
        unsigned int target = cases[i].Target, vector = cases[i].Vector;
        unsigned int esp = (ULONG)frame + WK_FAULT_ESP_BYTES;
        int redirected, ready;
        memset(faultSlots, 0, sizeof(faultSlots));
        /* Refusal must also leave an existing slot untouched. */
        if (!target) {
            faultSlots[0].Ready = 1;
            faultSlots[0].Fault.Esp = esp;
        }
        memcpy(saved, faultSlots, sizeof(saved));
        ranges = cases[i].Reverse ? &second : &first;
        first.Next = cases[i].Adjacent && !cases[i].Reverse ? &second : NULL;
        second.Next = cases[i].Reverse ? &first : NULL;
        *ret = 0x1234;
        frame[WK_FAULT_EIP] = cases[i].Ip;
        frame[WK_FAULT_CS] = cases[i].Cs;
        frame[WK_FAULT_FLAGS] = cases[i].Flags;
        debuggerCalls = 0;
        debugger = cases[i].Debugger;
        redirected = WkSehFaultObserve(frame, ret, vector, 0, 0x28, cases[i].Dr6);
        ready = target && WkFaultTake(faultSlots, target, esp, &fault);
        if (redirected != !!target || ready != !!target || *ret != 0x1234 ||
            frame[WK_FAULT_EIP] != (target ? target : cases[i].Ip) ||
            frame[WK_FAULT_FLAGS] != (cases[i].Flags & ~(target && vector == 1 ? WK_FAULT_TF : 0)) ||
            debuggerCalls != (vector != 4) ||
            (!target && memcmp(saved, faultSlots, sizeof(saved))) ||
            (target && (fault.Eip != cases[i].Ip || fault.Vector != vector))) {
            printf("FAIL observer %s\n", cases[i].Name);
            ++failures;
        }
    }
    printf("vmm_fault_observe: %u cases, %d failed\n", i, failures);
    return failures != 0;
}
'''


# Exercise WkSehFaultCore from its ESP snapshot through dispatch, with
# stand-ins for the VMM, the chain and the terminal paths.
CORE_HARNESS = r'''
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "vxd_fault.h"
#include "wkseh.h"
#include "wkseh_disp.h"

typedef unsigned int ULONG, *PULONG;
typedef unsigned long ULONG_PTR;
typedef struct { ULONG Start, End, Handler; } WK_SEH_RANGE;
typedef struct { const ULONG *Context; ULONG StackBase; } WK_FAULT_MEMORY;

#define WkPlatDisable() 0U
#define WkPlatRestore(token) ((void)(token))
#define say(line, size, format, ...) strcpy(line, format)
#define WkPlatDebugPair(port, ring) ((void)(port), (void)(ring))
#define WkPlatDebugPort(line) (logged = !strcmp(line, \
    "WINWDM: fault vector %lx frame EIP %lx error %lx valid %lu\r\n"))

static ULONG WkSehBlock[2];
static WK_FAULT_SLOT faultSlots[WK_FAULT_SLOTS];
static jmp_buf terminal;
static int expect_continue, calls, lower, omit_control;
static int active, registered, logged, readable;
static unsigned int opcode, reads, trap, expect_p1;
static unsigned int expect_flags, expect_ip, expect_code, expect_count, expect_eflags;
static void *expected_context;

static int faultRead(void *opaque, unsigned int segment, unsigned int address,
    unsigned int bytes, unsigned int *value)
{
    const WK_FAULT_MEMORY *memory = opaque;
    if (memory->Context != expected_context || segment != WK_FAULT_CS_SEG ||
        address != 0x1234 || bytes != 2)
        longjmp(terminal, 3);
    ++reads;
    if (!readable) return 0;
    *value = opcode & 0xffff;
    return 1;
}

int WkSehActive(void)
{
    return active;
}

WK_SEH_REG *WkSehHead(void)
{
    static WK_SEH_REG reg;
    return registered ? &reg : WK_SEH_END;
}

int WkSehDispatch(WK_SEH_RECORD *record, void *context)
{
    if (context != expected_context || record->Flags != expect_flags ||
        record->Code != expect_code || record->NumberParameters != expect_count ||
        record->Information[0] != 0 || record->Information[1] != expect_p1 ||
        (unsigned long)record->Address != expect_ip || WkSehContextEip(context) != expect_ip ||
        ((ULONG *)context)[0xc0 / 4] != expect_eflags)
        longjmp(terminal, 3);
    ++calls;
    WkSehContextEip(context) = 0x3456;
    if (omit_control) ((unsigned int *)context)[0] &= ~1U;
    if (lower) ((unsigned int *)context)[0xc4 / 4] -= 4;
    return expect_continue;
}

/* SET_OF_INVALID_CONTEXT with the new and the previous ESP. */
static void bugCheck(unsigned int code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    if (code == 0x7f)
        longjmp(terminal, logged && trap && p1 == trap && !p2 && !p3 && !p4 ? 5 : 3);
    longjmp(terminal, code == 0x30 && p1 == 0x7ffc && p2 == 0x8000 &&
        p3 == (ULONG_PTR)expected_context && !p4 ? 4 : 3);
}

void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context)
{
    bugCheck(0x30, esp, previous, (ULONG_PTR)context, 0);
}

DISPATCH_CONTINUE

static void WkSehContinue(void *context)
{
    unsigned int *c = context;
    longjmp(terminal, context == expected_context && c[0xc4 / 4] == 0x8000 &&
        WkSehContextEip(context) == (omit_control ? expect_ip : 0x3456) &&
        c[0xc0 / 4] == expect_eflags ? 1 : 3);
}

RECORD_AND_DISPATCH
    longjmp(terminal, 2);
}

static int trial(unsigned int vector, int valid, int continuation, int lowered, int control)
{
    ULONG context[(WK_SEH_CONTEXT_BYTES + 3) / 4] = {0};
    WK_SEH_RANGE range = {0x1000, 0x1234, 0x2000};
    WK_FAULT fault = {vector, 0x8000, 0x1234, 0x28, 0x303, 0, 0, 0x2000};
    int outcome;
    if (!control) fault.Flags |= 0x10000;
    expected_context = context;
    expect_flags = valid ? 0 : WK_SEH_NONCONTINUABLE;
    expect_ip = valid ? fault.Eip - (vector == 3) : 0;
    expect_code = vector == 3 ? 0x80000003U : 0x80000004U;
    expect_count = vector == 3 ? 3 : 0;
    expect_eflags = valid ? (vector == 3 ? 0x303 : 0x203) : 0x202;
    expect_continue = continuation;
    lower = lowered;
    omit_control = !control;
    context[0] = 0x10007;
    context[0xbc / 4] = valid ? 0x28 : 0x30;
    context[0xc0 / 4] = 0x202;
    context[0xc4 / 4] = 0x8000;
    faultSlots[0].Fault = fault;
    faultSlots[0].Ready = 1;
    calls = 0;
    active = registered = 1;
    outcome = setjmp(terminal);
    if (!outcome) WkSehFaultCore(context, &range);
    return calls == 1 && outcome == (lowered && control ? 4 : continuation ? 1 : 2);
}

static int kernelTrap(const char *name, unsigned int vector, int valid,
    unsigned int bytes, int can_read, int fs, int chain, unsigned int bug_trap)
{
    ULONG context[(WK_SEH_CONTEXT_BYTES + 3) / 4] = {0};
    WK_SEH_RANGE range = {0x1000, 0x1240, 0x2000};
    WK_FAULT fault = {vector, 0x8000, 0x1234, 0x28, 0x303, 0, 0, 0x2000};
    int outcome;
    int expected = bug_trap ? 5 : 2;
    unsigned int expected_reads = valid && vector == 13;
    expected_context = context;
    expect_flags = valid ? 0 : WK_SEH_NONCONTINUABLE;
    expect_ip = valid ? fault.Eip : 0;
    expect_code = vector == 5 ? 0xc000008cU : 0xc0000005U;
    expect_count = !valid && vector == 13 ? 2 : 0;
    expect_p1 = expect_count ? 0xffffffffU : 0;
    expect_eflags = valid ? fault.Flags : 0x202;
    expect_continue = lower = calls = logged = 0;
    trap = bug_trap;
    opcode = bytes;
    readable = can_read;
    reads = 0;
    active = fs;
    registered = chain;
    context[0xbc / 4] = valid ? 0x28 : 0x30;
    context[0xc0 / 4] = 0x202;
    context[0xc4 / 4] = 0x8000;
    faultSlots[0].Fault = fault;
    faultSlots[0].Ready = vector != WK_FAULT_UNKNOWN;
    outcome = setjmp(terminal);
    if (!outcome) WkSehFaultCore(context, &range);
    if (outcome == expected && calls == !bug_trap && reads == expected_reads) return 1;
    printf("FAIL %s (outcome %d, dispatches %d, reads %u)\n", name, outcome, calls, reads);
    return 0;
}

int main(void)
{
    int passed = trial(3, 1, 0, 0, 1) && trial(3, 0, 0, 0, 1) && trial(3, 1, 1, 0, 1) &&
        trial(3, 1, 1, 1, 1) && trial(1, 1, 1, 0, 1);
    passed &= trial(3, 1, 1, 1, 0);
    if (!passed) puts("FAIL dispatch and continuation");
    passed &= kernelTrap("BOUND", 5, 1, 0, 0, 1, 1, 5);
    passed &= kernelTrap("RDMSR", 13, 1, 0x320f, 1, 1, 1, 0);
    passed &= kernelTrap("WRMSR", 13, 1, 0x300f, 1, 1, 1, 0);
    passed &= kernelTrap("MOV ES", 13, 1, 0xc08e, 1, 1, 1, 13);
    passed &= kernelTrap("prefixed RDMSR", 13, 1, 0x320f66, 1, 1, 1, 13);
    passed &= kernelTrap("RDTSC", 13, 1, 0x310f, 1, 1, 1, 13);
    passed &= kernelTrap("unreadable EIP", 13, 1, 0x320f, 0, 1, 1, 13);
    passed &= kernelTrap("BOUND with empty chain", 5, 1, 0, 0, 1, 0, 5);
    passed &= kernelTrap("#GP with foreign FS", 13, 1, 0xc08e, 1, 0, 1, 13);
    passed &= kernelTrap("invalid BOUND frame", 5, 0, 0, 0, 1, 1, 0);
    passed &= kernelTrap("invalid #GP frame", 13, 0, 0x320f, 1, 1, 1, 0);
    passed &= kernelTrap("missing fault record", WK_FAULT_UNKNOWN, 0, 0, 0, 1, 1, 0);
    return !passed;
}
'''

# The real fault entry and restore, with a stand-in for the C dispatcher.
# Ring 3 allows arithmetic flags and DF to be restored with IRETD.
CONTINUE_HARNESS = r'''
section .text
global _start
_start:
    lea eax, [esp-64]
    mov [fault_sp], eax
    mov ax, cs
    mov [saved_cs], ax
    mov ax, ss
    mov [saved_ss], ax
trial:
    mov esp, [fault_sp]
    mov ax, ss
    mov ds, ax
    mov es, ax
    xor eax, eax
    mov fs, ax
    mov gs, ax
    mov eax, [round]
    push dword [flag_patterns+eax*4]
    popfd
    pushfd
    pop dword [expected_flags]
    push dword 0x12345678
    jmp _WkSehFaultEntry

_WkSehFaultCore:
    mov eax, [esp+4]
    mov edx, [fault_sp]
    lea ecx, [edx-FX_BYTES-4]
    cmp eax, ecx
    jne failure
    cmp [eax+CX_ESP], edx
    jne failure
    cmp dword [eax+CX_EIP], 0
    jne failure
    cmp dword [esp+8], 0x12345678
    jne failure
    mov ecx, [round]
    add edx, [stack_moves+ecx*4]
    mov [target_sp], edx
    mov [eax+CX_ESP], edx
    mov dword [eax+CX_EIP], resumed
    mov dword [eax+CX_EAX], 0x11111111
    mov dword [eax+CX_EBX], 0x22222222
    mov dword [eax+CX_ECX], 0x33333333
    mov dword [eax+CX_EDX], 0x44444444
    mov dword [eax+CX_ESI], 0x55555555
    mov dword [eax+CX_EDI], 0x66666666
    mov dword [eax+CX_EBP], 0x77777777
    mov ecx, [expected_flags]
    mov [eax+CX_EFLAGS], ecx
    mov dword [eax+CX_DS], 0
    mov dword [eax+CX_ES], 0
    xor ecx, ecx
    mov cx, ss
    mov [eax+CX_FS], ecx
    mov [eax+CX_GS], ecx
    push eax
    call _WkSehContinue
    jmp failure

%macro expect 2
    cmp %1, %2
    jne failure
%endmacro

resumed:
    pushfd
    expect eax, 0x11111111
    expect ebx, 0x22222222
    expect ecx, 0x33333333
    expect edx, 0x44444444
    expect esi, 0x55555555
    expect edi, 0x66666666
    expect ebp, 0x77777777
    pop eax
    expect eax, [ss:expected_flags]
    expect esp, [ss:target_sp]
    mov ax, ds
    expect ax, 0
    mov ax, es
    expect ax, 0
    mov ax, fs
    expect ax, [ss:saved_ss]
    mov ax, gs
    expect ax, [ss:saved_ss]
    mov ax, ss
    expect ax, [ss:saved_ss]
    mov ax, cs
    expect ax, [ss:saved_cs]
    cld
    mov ax, ss
    mov ds, ax
    inc dword [round]
    cmp dword [round], 3
    jb trial
    xor ebx, ebx
    jmp finish
failure:
    mov ebx, 1
finish:
    mov eax, 1
    int 0x80

section .data
fault_sp: dd 0
target_sp: dd 0
expected_flags: dd 0
round: dd 0
stack_moves: dd 0, 4, 32
flag_patterns: dd 0xed7, 0x202, 0x683
saved_cs: dw 0
saved_ss: dw 0
'''


# Run one trace from the real restore. The tracer gets the i386 EIP from
# NT_PRSTATUS; the expected address is after the first resumed instruction.
def trace_resume(image):
    symbols = run(["nm", str(image)]).stdout.splitlines()
    expected = next(int(line.split()[0], 16) for line in symbols if line.endswith(" first_step"))
    pid = os.fork()
    if pid == 0:
        os.execl(str(image), str(image))
    _, status = os.waitpid(pid, 0)
    if not os.WIFSTOPPED(status):
        return subprocess.CompletedProcess([], 1, f"no trace stop (status {status})")

    class IoVec(ctypes.Structure):
        _fields_ = [("base", ctypes.c_void_p), ("length", ctypes.c_size_t)]

    regs = (ctypes.c_uint32 * 17)()
    vec = IoVec(ctypes.addressof(regs), ctypes.sizeof(regs))
    ptrace = ctypes.CDLL(None).ptrace
    ptrace.argtypes = (ctypes.c_uint, ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)
    try:
        rc = ptrace(0x4204, pid, 1, ctypes.byref(vec))  # PTRACE_GETREGSET, NT_PRSTATUS
        if rc or vec.length != ctypes.sizeof(regs) or os.WSTOPSIG(status) != signal.SIGTRAP:
            raise RuntimeError(f"unexpected trace stop (status {status}, getregset {rc})")
        return subprocess.CompletedProcess([], int(regs[12] != expected),
                                           f"TF trapped at {regs[12]:#x}, expected {expected:#x}")
    finally:
        os.kill(pid, signal.SIGKILL)
        os.waitpid(pid, 0)


def run(command):
    return subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def changed(source, before, after):
    if source.count(before) != 1:
        raise RuntimeError(f"expected one copy of {before!r}")
    return source.replace(before, after)


def compile_run(directory, source, asm=False, core=False, observe=False, fault=None, trace=False):
    image = directory / "fault"
    if asm:
        code, obj = directory / "fault.asm", directory / "fault.o"
        code.write_text(source, encoding="ascii")
        commands = ([os.environ.get("NASM", "nasm"), "-f", "elf32", str(code), "-o", str(obj)],
                    [os.environ.get("LD", "ld"), "-m", "elf_i386", "-N", str(obj), "-o", str(image)])
    elif core or observe:
        code = directory / "fault_core.c"
        code.write_text(source, encoding="ascii")
        flags = ["-no-pie"] if observe else []
        fault_code = SRC / "kernel/vxd_fault.c"
        if fault is not None:
            fault_code = directory / "vxd_fault.c"
            fault_code.write_text(fault, encoding="ascii")
        commands = ([*shlex.split(os.environ.get("CC", "cc")), "-Wall", "-Wextra", "-Werror",
                     *flags, "-I" + str(SRC / "kernel"), str(code), str(fault_code),
                     "-o", str(image)],)
    else:
        code = directory / "vxd_fault.c"
        code.write_text(source, encoding="ascii")
        commands = ([*shlex.split(os.environ.get("CC", "cc")), "-Wall", "-Wextra", "-Werror",
                     "-I" + str(SRC / "kernel"), str(code), str(SRC / "qa/vmm_fault_test.c"),
                     "-o", str(image)],)
    for command in commands:
        built = run(command)
        if built.returncode:
            raise RuntimeError(built.stdout)
    return trace_resume(image) if trace else run([str(image)])


def mock_debug_register(asm):
    return asm.replace("    mov ecx, dr6", "    inc dword [dr6_reads]\n    mov ecx, [model_dr6]").replace(
        "    mov dr6, ecx", "    inc dword [dr6_writes]\n    mov [model_dr6], ecx"
    )


def selftest():
    c = (SRC / "kernel/vxd_fault.c").read_text(encoding="ascii")
    asm = (SRC / "kernel/vxd_plat.asm").read_text(encoding="ascii")
    asm = asm[asm.index("%macro FAULT_HOOK"):asm.index("; KERNEL.DOC: Hook_VMM_Fault and Unhook")]
    asm = changed(asm, "    cli\n", "")
    asm = mock_debug_register(asm) + HARNESS
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        for source, assembly in ((c, False), (asm, True)):
            result = compile_run(directory, source, assembly)
            if result.returncode:
                raise RuntimeError(f"control failed ({result.returncode}): {result.stdout}")
        for label, before, after, expected in C:
            result = compile_run(directory, changed(c, before, after))
            if result.returncode != 1 or "FAIL " + expected not in result.stdout:
                raise RuntimeError(f"{label}: {result.stdout}")
        debug_gate = "    call _WkVmmDebuggerPresent\n    test eax, eax\n    jnz %%chain\n"
        read_dr6 = "    inc dword [dr6_reads]\n    mov ecx, [model_dr6]\n"
        mutations = (
            ("omit DR6 write", "    inc dword [dr6_writes]\n    mov [model_dr6], ecx\n", ""),
            ("read DR6 before checking for the debugger", debug_gate, ""),
            ("always chain vector 1 in the hook",
             "%if %1 = 1 || %1 = 3 || %1 = 4\n    test eax, eax",
             "%if %1 = 1 || %1 = 3 || %1 = 4\n%if %1 = 1\n    jmp %%chain\n%endif\n    test eax, eax"),
            ("always chain vector 4 in the hook", "%if %1 = 1 || %1 = 3 || %1 = 4", "%if %1 = 1 || %1 = 3"),
            ("chain after dispatch", "    jz %%chain", "    jmp %%chain"),
            ("skip the previous hook", "    jmp dword [%%previous]\n%%previous:", "    ret\n%%previous:"),
            ("leak modified flags", "    popfd\n    jmp dword [%%previous]", "    lea esp, [esp+4]\n    jmp dword [%%previous]"),
        )
        for label, before, after in mutations:
            altered = changed(asm, before, after)
            if before == debug_gate:
                altered = changed(altered, read_dr6 + "    push ecx", read_dr6 + debug_gate + "    push ecx")
            result = compile_run(directory, altered, asm=True)
            if result.returncode != 1:
                raise RuntimeError(f"{label}: unexpected exit {result.returncode}: {result.stdout}")
    print(f"vmm_fault_alter: C and i386 controls passed, {len(C)} C and {len(mutations)} asm alterations caught")


GATE_HARNESS = r'''
#include <stdio.h>
#include "vxd_fault.h"

typedef unsigned long ULONG;
typedef void VOID;
#define WK_PLATFORM_95 1
static unsigned int platform, version, hooks, logs, debugCalls;
static ULONG installed, refused;
static const struct { ULONG Vector; void (*Hook)(void); } faultHooks[] = {
    {0, NULL}, {1, NULL}, {3, NULL}, {4, NULL}, {5, NULL}, {6, NULL}, {13, NULL}, {14, NULL}
};

ULONG WkPlatKind(void) { return platform; }
ULONG WkPlat31VmmVersion(void) { return version; }
static ULONG WkVmmDebuggerPresent(void) { ++debugCalls; return 0; }
static ULONG WkVmmHookFault(ULONG vector, void (*hook)(void))
{
    (void)vector; (void)hook;
    ++hooks;
    return 1;
}
static void WkPlatDebug(const char *line) { (void)line; ++logs; }
#define say(line, size, ...) snprintf(line, size, __VA_ARGS__)

HOOKS

int main(void)
{
    static const unsigned int cases[][3] = {
        {1, 0x0400, 1}, {1, 0x040a, 0}, {1, 0x045a, 0}, {2, 0x0400, 0},
        {2, 0x030a, 0}, {0, 0, 0}
    };
    unsigned int i, failures = 0;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        unsigned int supported = cases[i][2];
        platform = cases[i][0];
        version = cases[i][1];
        hooks = logs = debugCalls = installed = 0;
        WkSehHookFaults();
        if (hooks != 8 * supported || logs != !supported || debugCalls != supported) {
            printf("FAIL hook gate platform %u VMM %04x: %u hooks, %u logs, %u debugger calls\n",
                platform, version, hooks, logs, debugCalls);
            ++failures;
        }
    }
    printf("vmm_fault_gate: %u cases, %u failed\n", i, failures);
    return failures != 0;
}
'''


def hook_gate(source):
    hooks = source[source.index("VOID WkSehHookFaults("):source.index("VOID WkSehUnhookFaults(")]
    return changed(GATE_HARNESS, "\nHOOKS\n", hooks)


def test_gate():
    hook = hook_gate((SRC / "kernel/vxd_sehx.c").read_text(encoding="ascii"))
    fault = (SRC / "kernel/vxd_fault.c").read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        control = compile_run(directory, hook, observe=True)
        if control.returncode:
            raise RuntimeError(control.stdout)
        print(control.stdout, end="")
        for before, after in (("!WkFaultHooksSupported(WkPlatKind()", "0 && !WkFaultHooksSupported(WkPlatKind()"),
                              ("version == 0x0400", "version >= 0x0400")):
            code = hook if before in hook else fault
            altered = changed(code, before, after)
            result = compile_run(directory, altered if code is hook else hook, observe=True,
                                 fault=altered if code is fault else None)
            if result.returncode != 1 or "FAIL hook gate platform 1 VMM 040a" not in result.stdout:
                raise RuntimeError(result.stdout)
    print("vmm_fault_alter: 2 C hook gate alterations caught")


def test_raise():
    dispatcher = (SRC / "kernel/wkseh_disp.c").read_text(encoding="ascii")
    save = "    for (i = GS; i <= SS; ++i) saved[i - GS] = c[i];\n"
    dispatch = "    if (!WkSehDispatch(record, context)) return 0;\n"
    esp_check = "        if (c[ESP] < saved[ESP - GS]) WkSehInvalidContext(c[ESP], saved[ESP - GS], context);\n"
    mutations = (
        ("c[FLAGS] &= WK_SEH_FLAGS_MASK;", "(void)c[FLAGS];", "mask flags"),
        ("c[FLAGS] &= WK_SEH_FLAGS_MASK;", "c[FLAGS] &= 0x001e0fd7;", "mask flags"),
        ("c[FLAGS] &= ~0x00020000U;", "(void)c[FLAGS];", "clear VM"),
        ("if ((c[0] & 0x10001) == 0x10001)", "if (1)", "no bug check"),
        ("if ((c[0] & 0x10002) != 0x10002)", "if (0)", "retain original integer"),
        ("c[CS] = saved[CS - GS];", "(void)c[CS];", "retain all six selectors"),
        ("c[i] = saved[i - GS];\n    c[CS]", "(void)c[i];\n    c[CS]", "retain all six selectors"),
        ("    if ((c[0] & 0x10001) == 0x10001) {",
         esp_check + "    if ((c[0] & 0x10001) == 0x10001) {", "no bug check"),
        (save + dispatch, dispatch + save, "reject a lower ESP"),
    )
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        source, image = directory / "wkseh_disp.c", directory / "wkseh_disp_test"
        for before, after, expected in ((None, None, None), *mutations):
            source.write_text(changed(dispatcher, before, after) if before else dispatcher, encoding="ascii")
            command = [*shlex.split(os.environ.get("CC", "cc")), "-DWK_HOST_TEST", "-std=c99", "-Wall",
                       "-Wextra", "-Werror", "-O2", "-I" + str(SRC / "kernel"), str(source),
                       str(SRC / "qa/wkseh_disp_test.c"), "-o", str(image)]
            built = run(command)
            if built.returncode:
                raise RuntimeError(built.stdout)
            result = run([str(image)])
            if expected:
                if result.returncode != 1 or "FAIL: raise: " + expected not in result.stdout:
                    raise RuntimeError(f"{expected}: {result.stdout}")
            elif result.returncode:
                raise RuntimeError(result.stdout)
    print(f"vmm_fault_alter: {len(mutations)} C context alterations caught")


def observer(source):
    observe = source[source.index("int __cdecl WkSehFaultObserve("):source.index("/* A previous handler")]
    return changed(OBSERVE_HARNESS, "\nOBSERVE\n", observe)


def test_observe():
    source = observer((SRC / "kernel/vxd_sehx.c").read_text(encoding="ascii"))
    fault = (SRC / "kernel/vxd_fault.c").read_text(encoding="ascii")
    mutations = (
        (source, "if (vector != 1 || ip != range->End) break;",
         "if (vector != 1 || ip == range->End) break;", "adjacent #DB"),
        (source, "if (!range) range = stepEnd;",
         "if (!range && vector != 1) range = stepEnd;", "single step out"),
        (source, "int direct = vector == 1 || vector == 3 || vector == 4;",
         "int direct = vector == 1 || vector == 3;", "INTO"),
        (source, "(vector == 1 || vector == 3) && WkVmmDebuggerPresent()",
         "WkVmmDebuggerPresent()", "INTO"),
        (source, "&& WkVmmDebuggerPresent()) return 0;",
         "&& WkVmmDebuggerPresent()) direct = 0;", "debugger #DB"),
        (source, "&& WkVmmDebuggerPresent()) return 0;",
         "&& WkVmmDebuggerPresent() && vector == 1) return 0;", "debugger #BP"),
        (source, "(dr6 & 0xe00f) == 0x4000", "(dr6 & 0xc00f) == 0x4000", "BS and BD at uncovered end"),
        (source, "(dr6 & 0xe00f) == 0x4000", "(dr6 & 0x600f) == 0x4000", "BS and BT at uncovered end"),
        (source, "(dr6 & 0xe00f) == 0x4000", "(dr6 & 0x4000) == 0x4000", "BS and B0 at uncovered end"),
        (source, "(dr6 & 0xe00f) == 0x4000", "(dr6 & 0xf) == 0", "no BS at uncovered end"),
        (source, "(dr6 & 0xe00f) == 0x4000", "(dr6 || !dr6)", "breakpoint at uncovered end"),
        (fault, "WkFaultValid(fault, cs, key + 0x14 + WK_FAULT_ESP_BYTES",
         "WkFaultValid(fault, (cs = fault->Cs & 0xffff), key + 0x14 + WK_FAULT_ESP_BYTES",
         "different ring-0 CS"),
        (fault, "WkFaultValid(fault, cs, key + 0x14 + WK_FAULT_ESP_BYTES",
         "WkFaultValid(fault, cs, fault->Esp", "call through another hook"),
    )
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        control = compile_run(directory, source, observe=True)
        if control.returncode:
            raise RuntimeError(f"observer control failed ({control.returncode}): {control.stdout}")
        print(control.stdout, end="")
        for code, before, after, case in mutations:
            altered = changed(code, before, after)
            result = compile_run(directory, altered if code is source else source, observe=True,
                                 fault=altered if code is fault else None)
            if result.returncode != 1 or f"FAIL observer {case}\n" not in result.stdout:
                raise RuntimeError(f"{case}: {result.stdout}")
    print(f"vmm_fault_alter: {len(mutations)} C observer alterations caught")


def dispatch_core(core, dispatcher):
    core = core[core.index("void __cdecl WkSehFaultCore("):]
    core = core[:core.index('    say(line, sizeof(line), "WINWDM: a fault in')]
    # The harness stops after dispatch, before the fatal stack dump.
    core = changed(core, "PULONG c = (PULONG)context, top;", "PULONG c = (PULONG)context;")
    core = changed(core, "ULONG base, words, i, token", "ULONG i, token")
    # The host's pointers may be wider than the fault's i386 address.
    core = changed(core, "(PVOID)info.Address", "(void *)(unsigned long)info.Address")
    harness = changed(CORE_HARNESS, "RECORD_AND_DISPATCH", core)
    return changed(harness, "DISPATCH_CONTINUE", dispatcher)


def test_kernel_traps(directory, core):
    fault = (SRC / "kernel/vxd_fault.c").read_text(encoding="ascii")
    fatal = "    if (fatalTrap) bugCheck(0x7f, fatalTrap, 0, 0, 0);"
    mutations = (
        ("deliver BOUND", fault, "if (fault->Vector == 5) return 5;",
         "if (fault->Vector == 5) return 0;", "BOUND"),
        ("stop on MSR", fault, "(opcode == 0x300f || opcode == 0x320f)) return 0;",
         "(opcode == 0x300f || opcode == 0x320f)) return 13;", "RDMSR"),
        ("treat every #GP as MSR", fault, "    return 13;\n}",
         "    return 0;\n}", "MOV ES"),
        ("stop on an invalid BOUND record", fault, "if (!valid) return 0;",
         "if (!valid && fault->Vector != 5) return 0;", "invalid BOUND frame"),
        ("read the opcode through DS", fault, "read(opaque, WK_FAULT_CS_SEG, fault->Eip, 2, &opcode)",
         "read(opaque, WK_FAULT_DS, fault->Eip, 2, &opcode)", "RDMSR"),
        ("pass the wrong trap parameter", core, fatal,
         "    if (fatalTrap) bugCheck(0x7f, 0, fatalTrap, 0, 0);", "BOUND"),
        ("check the registration before stopping", core, fatal,
         "    if (WkSehActive() && WkSehHead() != WK_SEH_END && fatalTrap)\n"
         "        bugCheck(0x7f, fatalTrap, 0, 0, 0);", "BOUND with empty chain"),
        ("stop before logging the fault", core, "    WkPlatDebugPort(line);\n" + fatal,
         fatal + "\n    WkPlatDebugPort(line);", "BOUND"),
    )
    for label, source, before, after, case in mutations:
        altered = changed(source, before, after)
        result = compile_run(directory, altered if source is core else core, core=True,
                             fault=altered if source is fault else None)
        if result.returncode != 1 or f"FAIL {case} (" not in result.stdout:
            raise RuntimeError(f"{label}: unexpected exit {result.returncode}: {result.stdout}")
    print(f"vmm_fault_alter: 12 kernel trap cases passed, {len(mutations)} C kernel trap alterations caught")


def tf_resume(asm):
    asm = changed(asm, "_start:\n", """_start:
    xor ebx, ebx                   ; PTRACE_TRACEME
    mov eax, 26
    int 0x80
    test eax, eax
    jnz failure
""")
    asm = changed(asm, "    mov [eax+CX_EFLAGS], ecx", "    or ecx, 0x100\n    mov [eax+CX_EFLAGS], ecx")
    return changed(asm, "resumed:\n    pushfd", "resumed:\n    nop\nfirst_step:\n    pushfd")


def test_continue():
    dispatcher = (SRC / "kernel/wkseh_disp.c").read_text(encoding="ascii")
    shared = dispatcher[dispatcher.index("int WkSehDispatchContinue("):
                        dispatcher.index("/* A raise that cannot be continued:")]
    core = dispatch_core((SRC / "kernel/vxd_sehx.c").read_text(encoding="ascii"), shared)
    entry = (SRC / "kernel/vxd_plat.asm").read_text(encoding="ascii")
    entry = entry[entry.index("FX_BYTES equ"):entry.index("; WkSehFlatFs()")]
    restore = (SRC / "kernel/wkseh.asm").read_text(encoding="ascii")
    offsets = restore[restore.index("CONTEXT_BYTES equ"):restore.index("_WkSehBase:")]
    restore = restore[restore.index("_WkSehContinue:"):restore.index("%endif", restore.index("continue_context:"))]
    asm = "bits 32\nsection .text\n" + offsets + entry + restore + CONTINUE_HARNESS
    trials = (
        ("fault dispatch control", core, False, 0),
        ("validated record marked noncontinuable",
         changed(core, "if (!valid) record.Flags", "if (valid || !valid) record.Flags"), False, 1),
        ("keep TF in the dispatch context",
         changed(core, "c[0xc0 / 4] &= ~WK_FAULT_TF;", "c[0xc0 / 4] |= WK_FAULT_TF;"), False, 1),
        ("skip the continuation",
         changed(core, "        WkSehContinue(context);",
                 "        (void)WkSehContinue;"), False, 1),
        ("i386 restore control", asm, True, 0),
        ("skip EDI restore", changed(asm, "    mov edi, [ebx+CX_EDI]", "    xor edi, edi"), True, 1),
    )
    with tempfile.TemporaryDirectory() as tmp:
        for label, source, assembly, expected in trials:
            result = compile_run(Path(tmp), source, asm=assembly, core=not assembly)
            if result.returncode != expected:
                raise RuntimeError(f"{label}: unexpected exit {result.returncode}: {result.stdout}")
        test_kernel_traps(Path(tmp), core)
        trace = tf_resume(asm)
        control = compile_run(Path(tmp), trace, asm=True, trace=True)
        old_return = changed(trace, "    sub ecx, 20", "    sub ecx, 16")
        old_return = changed(old_return, """    mov eax, [ebx+CX_EIP]
    mov [ecx+8], eax
    mov eax, [ebx+CX_CS]
    mov [ecx+12], eax
    mov eax, [ebx+CX_EFLAGS]
    mov [ecx+16], eax""", """    mov eax, [ebx+CX_EFLAGS]
    mov [ecx+8], eax
    mov eax, [ebx+CX_EIP]
    mov [ecx+12], eax""")
        old_return = changed(old_return, "    iretd", "    popfd\n    ret")
        altered = compile_run(Path(tmp), old_return, asm=True, trace=True)
        if control.returncode or altered.returncode != 1 or "TF trapped at" not in altered.stdout:
            raise RuntimeError(f"IRETD: {control.stdout}; POPFD/RET: {altered.stdout}")
    print("vmm_fault_alter: TF trapped after the first resumed instruction, 1 asm return alteration caught")
    print("vmm_fault_alter: 6 dispatch and 3 i386 resume cases passed, 3 C and 1 asm continuation alterations caught")


if __name__ == "__main__":
    selftest()
    test_gate()
    test_observe()
    test_continue()
    test_raise()
