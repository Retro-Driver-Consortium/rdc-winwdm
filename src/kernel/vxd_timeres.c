/* ExSetTimerResolution on the VMM backend (design record 0184, section 5):
 * one minimum period held with the VTD for every hosted driver, counted as
 * the WDK describes, the finest asked kept until the last release; every
 * VTD call made by the call that needs it, in that call, and never retried
 * later.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"

ULONG WK_CDECL WkVtdGetVersion(PULONG fastest, PULONG slowest);   /* vxd_plat.asm */
ULONG WK_CDECL WkVtdBeginMinPeriod(ULONG ms);
ULONG WK_CDECL WkVtdEndMinPeriod(ULONG ms);
ULONG WK_CDECL WkVtdInterruptPeriod(VOID);

#define WK_TIMER_PASSES 4

#ifdef WK_FPU_COUNT
/* The QA image writes each VTD call with its answer and the three facts
 * section 5.2 tests as they were when it was entered (record 0184, section 7.5). */
static VOID tell(PCSTR text, ...)
{
    char line[96];
    va_list arguments;
    va_start(arguments, text);
    WkFormat(line, sizeof(line), text, arguments);
    va_end(arguments);
    WkPlatDebug(line);
}
static ULONG traced(PCSTR what, ULONG (WK_CDECL *call)(ULONG), ULONG ms)
{
    ULONG flags, irql, depth, done;
    flags = WkPlatDisable();
    irql = WkIrql;
    depth = WkVxdInterruptDepth;
    WkPlatRestore(flags);
    done = call(ms);
    tell("WINWDM: VTD %s %lu ms: %lu, IRQL %lu, IF %lu, depth %lu\r\n", what, ms, done,
        irql, (ULONG)((flags & WK_PLAT_INTERRUPT_FLAG) != 0), depth);
    return done;
}
static ULONG tracedBegin(ULONG ms) { return traced("Begin", WkVtdBeginMinPeriod, ms); }
static ULONG tracedEnd(ULONG ms) { return traced("End", WkVtdEndMinPeriod, ms); }
#define WkVtdBeginMinPeriod tracedBegin
#define WkVtdEndMinPeriod tracedEnd
#endif

static ULONG count, wantMs, heldMs, fastestMs, slowestMs, periodMs;
static BOOLEAN busy, stopping, started, logged[4];

static VOID logOnce(ULONG index, PCSTR text)
{
    if (!logged[index]) {
        logged[index] = TRUE;
        WkPlatDebug(text);
    }
}

static VOID setHeld(ULONG ms)
{
    ULONG flags = WkPlatDisable();
    heldMs = ms;
    WkPlatRestore(flags);
}

static BOOLEAN isStopping(VOID)
{
    ULONG flags = WkPlatDisable();
    BOOLEAN value = stopping;
    WkPlatRestore(flags);
    return value;
}

/* Section 5.3, steps 1 to 3, toward target; FALSE if a VTD call failed. */
static BOOLEAN reach(ULONG target)
{
    ULONG old = heldMs;
    if (target == old) return TRUE;
    if (!target) {
        if (!WkVtdEndMinPeriod(old)) {
            logOnce(0, "WINWDM: VTD_End_Min_Int_Period failed\r\n");
            return FALSE;
        }
        setHeld(0);
        return TRUE;
    }
    if (old) {
        if (!WkVtdEndMinPeriod(old)) {
            logOnce(0, "WINWDM: VTD_End_Min_Int_Period failed\r\n");
            return FALSE;
        }
        setHeld(0);
    }
    if (isStopping()) return TRUE;
    if (WkVtdBeginMinPeriod(target)) {
        setHeld(target);
        return TRUE;
    }
    logOnce(1, "WINWDM: VTD_Begin_Min_Int_Period failed\r\n");
    if (old && !isStopping() && WkVtdBeginMinPeriod(old)) setHeld(old);
    return FALSE;
}

VOID WkVxdTimerStart(VOID)
{
    ULONG fastest = 1, slowest = 1;
    if (started) return;
    started = TRUE;
    (void)WkVtdGetVersion(&fastest, &slowest);
    if (!fastest) fastest = 1;
    if (slowest < fastest) slowest = fastest;
    fastestMs = fastest;
    slowestMs = slowest;
    periodMs = WkVtdInterruptPeriod();
}

ULONG NTAPI WkVxdSetTimerResolution(ULONG desired, BOOLEAN set)
{
    ULONG flags, asked, target, passes = 0;
    BOOLEAN ok;
    flags = WkPlatDisable();
    /* Section 5.2: refused calls change nothing. */
    if (WkIrql > APC_LEVEL || !(flags & WK_PLAT_INTERRUPT_FLAG) || WkVxdInterruptDepth ||
        WkFpuDepth || stopping || !started) {
        ULONG answer = periodMs;
        WkPlatRestore(flags);
        logOnce(2, "WINWDM: ExSetTimerResolution refused in this context\r\n");
        return answer * 10000;
    }
    asked = desired / 10000;
    if (asked < fastestMs) asked = fastestMs;
    if (asked > slowestMs) asked = slowestMs;
    if (set) {
        if (count != 0xffffffffUL) ++count;
        if (!wantMs || asked < wantMs) wantMs = asked;
    } else if (count && !--count) wantMs = 0;
    if (busy) {
        /* Counted; the call in progress reaches the new target (step 4). */
        ULONG answer = periodMs;
        WkPlatRestore(flags);
        return answer * 10000;
    }
    busy = TRUE;
    target = wantMs;
    WkPlatRestore(flags);
    for (;;) {
        ok = reach(target);
        ++passes;
        flags = WkPlatDisable();
        target = stopping ? 0 : wantMs;
        if (target != heldMs && ok && passes < WK_TIMER_PASSES) {
            WkPlatRestore(flags);
            continue;
        }
        busy = FALSE;
        WkPlatRestore(flags);
        break;
    }
    if (target != heldMs) logOnce(3, "WINWDM: the timer period was not reached\r\n");
    if (isStopping() && heldMs && WkVtdEndMinPeriod(heldMs)) setHeld(0);
    target = WkVtdInterruptPeriod();
    flags = WkPlatDisable();
    periodMs = target;
    WkPlatRestore(flags);
    return target * 10000;
}

/* System_Exit (section 5.3, exit): with its entry's flags. */
VOID WkVxdTimerExit(ULONG entryFlags)
{
    ULONG flags = WkPlatDisable();
    BOOLEAN inProgress = busy;
    ULONG held = heldMs;
    stopping = TRUE;
    WkPlatRestore(flags);
    if (inProgress) {
        WkPlatDebug("WINWDM: ExSetTimerResolution was in progress at System_Exit\r\n");
        return;
    }
    if (!held) return;
    if (!(entryFlags & WK_PLAT_INTERRUPT_FLAG)) {
        WkPlatDebug("WINWDM: the timer period is left held at System_Exit (interrupts masked)\r\n");
        return;
    }
    if (WkVtdEndMinPeriod(held)) setHeld(0);
    else WkPlatDebug("WINWDM: VTD_End_Min_Int_Period failed at System_Exit\r\n");
    held = WkVtdInterruptPeriod();
    flags = WkPlatDisable();
    periodMs = held;
    WkPlatRestore(flags);
}
