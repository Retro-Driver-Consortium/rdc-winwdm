/* The chain's dispatcher and unwinding on the VMM backend (design record
 * 0007, section 4, steps 5 and 6): RtlRaiseException, RtlUnwind,
 * ExRaiseStatus and the probes over the chain at FS:[0], WINWDM's segment
 * there (step 2). Plain C over registrations; what needs a register is in
 * wkseh.asm (the context of a raise, the continuing, the head). Built into
 * WINWDM.386, into WDMHOST.SYS (WK_HOST: the raise alone, for NT 3.1 and
 * 3.5, over the kernel's chain and with the kernel's RtlUnwind; design record
 * 0185, section 3), into the build host's Win32 test (src/qa/sehw32.c, where the
 * chain is the thread's own) and into the host test (src/qa/wkseh_disp_test.c,
 * WK_HOST_TEST, the registers' part stubbed).
 *
 * The order is that of ReactOS's RtlDispatchException and RtlUnwind (record
 * 0007, section 2), read as documentation of the interface; nothing of their
 * code is taken.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkseh.h"
#include "wkseh_disp.h"

/* The status codes NT gives these cases (ntstatus.h). */
#define WK_STATUS_UNWIND                0x80000027UL
#define WK_STATUS_BAD_STACK             0xC0000028UL
#define WK_STATUS_INVALID_UNWIND_TARGET 0xC0000029UL
#define WK_STATUS_NONCONTINUABLE        0xC0000025UL
#define WK_STATUS_INVALID_DISPOSITION   0xC0000026UL
#define WK_STATUS_ACCESS_VIOLATION      0xC0000005UL
#define WK_STATUS_MISALIGNMENT          0x80000002UL
#define WK_SEH_STACK_INVALID 0x08

/* A registration of the dispatcher's own, round each handler it calls: met
 * by a raise from inside that handler (nested), or by an unwind while it
 * runs (collided), it gives the registration whose handler was running. */
typedef struct {
    WK_SEH_REG Reg;
    WK_SEH_REG *Establisher;
} WK_SEH_WRAP;

static int __cdecl dispatchWrap(void *record, void *frame, void *context, void *dispatcher)
{
    (void)context;
    if (((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWIND_FLAGS) return WK_SEH_CONTINUE_SEARCH;
    *(void **)dispatcher = ((WK_SEH_WRAP *)frame)->Establisher;
    return WK_SEH_NESTED;
}

#ifndef WK_HOST
static int __cdecl unwindWrap(void *record, void *frame, void *context, void *dispatcher)
{
    (void)context;
    if (!(((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWIND_FLAGS)) return WK_SEH_CONTINUE_SEARCH;
    *(void **)dispatcher = ((WK_SEH_WRAP *)frame)->Establisher;
    return WK_SEH_COLLIDED;
}
#endif

/* Each handler is called through wkseh.asm's WkSehCallHandler, which puts
 * ESP and the registers a C caller keeps back after it, as NT's own
 * dispatcher does: a handler may pop its four arguments (the system's own
 * handlers on the chain do) or not (the compiler's _except_handler3). */
static int callHandler(WK_SEH_REG *reg, WK_SEH_RECORD *record, void *context, void **dispatcher,
    int (__cdecl *wrap)(void *, void *, void *, void *))
{
    WK_SEH_WRAP w;
    int answer;
    w.Reg.Next = WkSehHead();
    w.Reg.Handler = (void *)wrap;
    w.Establisher = reg;
    WkSehSetHead(&w.Reg);
    answer = WkSehCallHandler(reg->Handler, record, reg, context, dispatcher);
    WkSehSetHead(w.Reg.Next);
    return answer;
}

/* A live registration lies whole, aligned, above the walker's ESP (low) and
 * below the stack's base. */
static int inBounds(const WK_SEH_REG *reg, unsigned long low, unsigned long high)
{
    unsigned long at = (unsigned long)reg;
    if (at & 3) return 0;
    if (at < low) return 0;
    if (at > high || high - at < sizeof(WK_SEH_REG)) return 0;
    return 1;
}

/* Walks the chain for record; returns 1 when a handler asked to continue
 * execution (the caller then resumes context), 0 when none took it. */
int WkSehDispatch(WK_SEH_RECORD *record, void *context)
{
    unsigned long low = (unsigned long)&record, high = WkSehBase();
    WK_SEH_REG *reg = WkSehHead(), *nested = 0;
    while (reg != WK_SEH_END) {
        void *dispatcher = 0;
        int answer;
        if (!inBounds(reg, low, high)) {
            record->Flags |= WK_SEH_STACK_INVALID;
            return 0;
        }
        answer = callHandler(reg, record, context, &dispatcher, dispatchWrap);
        if (nested == reg) {
            record->Flags &= ~(unsigned int)WK_SEH_NESTED_CALL;
            nested = 0;
        }
        switch (answer) {
        case WK_SEH_CONTINUE_EXECUTION:
            if (record->Flags & WK_SEH_NONCONTINUABLE) {
                WK_SEH_RECORD again;
                WkSehZero(&again, sizeof(again));
                again.Code = WK_STATUS_NONCONTINUABLE;
                again.Flags = WK_SEH_NONCONTINUABLE;
                again.Record = record;
                WkSehRaiseRecord(&again);
                return 0;
            }
            return 1;
        case WK_SEH_CONTINUE_SEARCH:
            /* A handler that found the stack bad ends the walk there. */
            if (record->Flags & WK_SEH_STACK_INVALID) return 0;
            break;
        case WK_SEH_NESTED:
            record->Flags |= WK_SEH_NESTED_CALL;
            if ((unsigned long)dispatcher > (unsigned long)nested) nested = (WK_SEH_REG *)dispatcher;
            break;
        default: {
            WK_SEH_RECORD again;
            WkSehZero(&again, sizeof(again));
            again.Code = WK_STATUS_INVALID_DISPOSITION;
            again.Flags = WK_SEH_NONCONTINUABLE;
            again.Record = record;
            WkSehRaiseRecord(&again);
            return 0;
        }
        }
        /* Each registration lies above the one before it: a link to itself,
         * back or round a cycle fails the bounds. */
        low = (unsigned long)reg + sizeof(WK_SEH_REG);
        reg = reg->Next;
    }
    return 0;
}

/* Apply the kernel-mode CONTEXT groups only after a handler continues.
 * KeContextToTrapFrame uses 003E0FD7h in Windows 2000 (+2fa77h) and XP,
 * 001E0FD7h in NT 3.51 and 4.0 (NT 4.0 +17939h), and 00060FD7h in NT 3.1
 * (file offsets where given). NT forces DS/ES to flat data and GS to 0
 * and accepts FS from the context. WINWDM keeps all its own selectors,
 * including CS and SS, so IRETD stays within the original privilege level.
 * Register offsets are from the DDK's i386 CONTEXT. */
int WkSehDispatchContinue(WK_SEH_RECORD *record, void *context)
{
    enum {
        GS = 0x8c / 4, DS = 0x98 / 4, EDI = 0x9c / 4,
        EAX = WK_SEH_CONTEXT_EAX / 4, EBP = 0xb4 / 4,
        EIP = WK_SEH_CONTEXT_EIP / 4, CS = 0xbc / 4, FLAGS = 0xc0 / 4,
        ESP = WK_SEH_CONTEXT_ESP / 4, SS = 0xc8 / 4
    };
    unsigned int *c = context, saved[SS - GS + 1], i;

    for (i = GS; i <= SS; ++i) saved[i - GS] = c[i];
    if (!WkSehDispatch(record, context)) return 0;
    if ((c[0] & 0x10001) == 0x10001) {
        c[FLAGS] &= WK_SEH_FLAGS_MASK;
        /* At CPL 0, IRETD with VM set consumes a virtual-8086 frame
         * (Intel SDM Vol. 2, IRET). Keep the three-word ring-0 return. */
        c[FLAGS] &= ~0x00020000U;
        if (c[ESP] < saved[ESP - GS]) WkSehInvalidContext(c[ESP], saved[ESP - GS], context);
#ifdef WK_HOST
        /* The 20-byte return frame goes just below the new ESP, and is to
         * lie in this stack too. */
        if (c[ESP] > WkSehBase() - 0x20) WkSehInvalidContext(c[ESP], saved[ESP - GS], context);
#endif
    } else {
        c[EBP] = saved[EBP - GS];
        c[EIP] = saved[EIP - GS];
        c[ESP] = saved[ESP - GS];
        c[FLAGS] = saved[FLAGS - GS];
    }
    if ((c[0] & 0x10002) != 0x10002)
        for (i = EDI; i <= EAX; ++i) c[i] = saved[i - GS];
    for (i = GS; i <= DS; ++i) c[i] = saved[i - GS];
    c[CS] = saved[CS - GS];
    c[SS] = saved[SS - GS];
    return 1;
}

/* A raise that cannot be continued: dispatched, and with no handler that
 * takes it, the documented end (KeBugCheckEx 1Eh on the VMM backend). The
 * driver host's goes by its own entry, which looks at the stack's room again:
 * the dispatch that makes this raise has used some, and a handler that gives
 * the same answer each time makes one raise inside another. */
#ifdef WK_HOST
#define WK_SEH_RAISE_AGAIN WkHostRaiseException
#else
#define WK_SEH_RAISE_AGAIN WkRtlRaiseException
#endif
void WkSehRaiseRecord(WK_SEH_RECORD *record)
{
    WK_SEH_RAISE_AGAIN(record);
    WkSehUnhandled(record);            /* a non-continuable raise does not come back */
}

/* RtlRaiseException's core, after wkseh.asm has captured the caller's
 * context: returns only with a sanitised continuation. */
void __cdecl WkSehRaiseCore(WK_SEH_RECORD *record, void *context)
{
    record->Address = (void *)(unsigned long)WkSehContextEip(context);
    /* With no chain of WINWDM's in FS (VMM 3.x, the segment refused, or
     * code the switch does not reach) FS:[0] is no chain to walk. */
    if (!WkSehActive()) WkSehUnhandled(record);
    if (WkSehDispatchContinue(record, context)) return;
    WkSehUnhandled(record);
}

#ifndef WK_HOST                       /* the kernel's own on NT: the unwinding, the other raises, the probes */
/* RtlUnwind's core (record 0007, section 4, step 5), after wkseh.asm has
 * captured its caller's context; returning returns to that caller. */
void __cdecl WkSehUnwindCore(WK_SEH_REG *target, WK_SEH_RECORD *given, void *context)
{
    WK_SEH_RECORD own, *record = given;
    unsigned long low = (unsigned long)&own, high;
    WK_SEH_REG *reg;
    if (!WkSehActive()) {
        WkSehZero(&own, sizeof(own));
        own.Code = WK_STATUS_UNWIND;
        own.Flags = WK_SEH_NONCONTINUABLE;
        WkSehUnhandled(&own);
    }
    high = WkSehBase();
    if (!record) {
        WkSehZero(&own, sizeof(own));
        own.Code = WK_STATUS_UNWIND;
        own.Address = (void *)(unsigned long)WkSehContextEip(context);
        record = &own;
    }
    record->Flags |= WK_SEH_UNWINDING;
    if (!target) record->Flags |= WK_SEH_EXIT_UNWIND;
    reg = WkSehHead();
    while (reg != WK_SEH_END) {
        void *dispatcher = 0;
        int answer;
        if (reg == target) return;
        if (target && (unsigned long)target < (unsigned long)reg) {
            WK_SEH_RECORD bad;
            WkSehZero(&bad, sizeof(bad));
            bad.Code = WK_STATUS_INVALID_UNWIND_TARGET;
            bad.Flags = WK_SEH_NONCONTINUABLE;
            bad.Record = record;
            WkSehRaiseRecord(&bad);
            return;
        }
        if (!inBounds(reg, low, high)) {
            WK_SEH_RECORD bad;
            WkSehZero(&bad, sizeof(bad));
            bad.Code = WK_STATUS_BAD_STACK;
            bad.Flags = WK_SEH_NONCONTINUABLE;
            bad.Record = record;
            WkSehRaiseRecord(&bad);
            return;
        }
        answer = callHandler(reg, record, context, &dispatcher, unwindWrap);
        if (answer == WK_SEH_COLLIDED) reg = (WK_SEH_REG *)dispatcher;
        else if (answer != WK_SEH_CONTINUE_SEARCH) {
            WK_SEH_RECORD bad;
            WkSehZero(&bad, sizeof(bad));
            bad.Code = WK_STATUS_INVALID_DISPOSITION;
            bad.Flags = WK_SEH_NONCONTINUABLE;
            bad.Record = record;
            WkSehRaiseRecord(&bad);
            return;
        }
        /* Taken off: the head is what follows the one just handled, which
         * is to lie above it (as in the dispatch). */
        WkSehSetHead(reg->Next);
        low = (unsigned long)reg + sizeof(WK_SEH_REG);
        reg = reg->Next;
    }
    if (target == WK_SEH_END) return;
    /* An exit unwind, or a target not met: the record raised, not to be continued. */
    record->Flags |= WK_SEH_NONCONTINUABLE;
    WkSehRaiseRecord(record);
}

/* XP DDK ExRaiseAccessViolation and ExRaiseDatatypeMisalignment use
 * noncontinuable records. The VMM dispatcher requires its own FS chain. */
void __stdcall WkExRaiseAccessViolation(void)
{
    WkExRaiseStatus(WK_STATUS_ACCESS_VIOLATION);
}

void __stdcall WkExRaiseDatatypeMisalignment(void)
{
    WkExRaiseStatus(WK_STATUS_MISALIGNMENT);
}

/* ExRaiseStatus: a record of that status alone, not continuable. */
void __stdcall WkExRaiseStatus(unsigned long status)
{
    WK_SEH_RECORD record;
    WkSehZero(&record, sizeof(record));
    record.Code = (unsigned int)status;
    record.Flags = WK_SEH_NONCONTINUABLE;
    WkSehRaiseRecord(&record);
}

/* The probes (record 0007, section 4, step 6; question 336): a length of
 * zero is never checked; then the alignment, then a range that wraps or
 * whose last byte is at or above the system arena. */
#ifdef WK_HOST_TEST
extern unsigned long WkProbeLimit;     /* the host test's: its own buffers lie above C0000000h */
#define WK_PROBE_LIMIT WkProbeLimit
#else
#include "wdxp9x.h"
#define WK_PROBE_LIMIT WK_9X_USER_PROBE
#endif

static void probeRange(const void *address, unsigned long length, unsigned long alignment)
{
    unsigned long at = (unsigned long)address;
    if (!length) return;
    if (alignment > 1 && (at & (alignment - 1))) WkExRaiseStatus(WK_STATUS_MISALIGNMENT);
    if (at + length - 1 < at || at + length - 1 >= WK_PROBE_LIMIT) WkExRaiseStatus(WK_STATUS_ACCESS_VIOLATION);
}

void __stdcall WkProbeForRead(const void *address, unsigned long length, unsigned long alignment)
{
    probeRange(address, length, alignment);
}

/* Each page written back as read, as NT's does, so that a page not there
 * faults here (step 7 delivers that fault to the caller's chain). */
void __stdcall WkProbeForWrite(void *address, unsigned long length, unsigned long alignment)
{
    volatile unsigned char *p, *last;
    probeRange(address, length, alignment);
    if (!length) return;
    p = (volatile unsigned char *)address;
    last = p + length - 1;
    for (;;) {
        *p = *p;
        if ((unsigned long)last - (unsigned long)p < 4096 - ((unsigned long)p & 4095)) break;
        p = (volatile unsigned char *)(((unsigned long)p & ~4095UL) + 4096);
    }
    *last = *last;
}
#endif
