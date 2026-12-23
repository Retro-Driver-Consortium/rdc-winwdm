/* Host test of ExSetTimerResolution on the VMM backend (src/kernel/
 * vxd_timeres.c; design record 0184, section 5): the period asked and its
 * limits, counting and unmatched releases, the VTD call sequence of each
 * step with failures injected, calls refused for their context, a call
 * counted while another is in a VTD call, and the exit. The VTD is a model
 * that logs every call; a hook runs code inside a chosen VTD call.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "vxd_host.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

volatile KIRQL WkIrql;
volatile ULONG WkFpuDepth;
volatile ULONG WkVxdInterruptDepth;
static ULONG masked, interruptsOff;
ULONG WkPlatDisable(VOID)
{
    ULONG old = masked ? 0 : (interruptsOff ? 0 : WK_PLAT_INTERRUPT_FLAG);
    masked = 1;
    return old;
}
VOID WkPlatRestore(ULONG token) { if (token & WK_PLAT_INTERRUPT_FLAG) masked = 0; }
VOID WkPlatDebug(PCSTR text) { (void)text; }

/* The VTD: the periods held, every call in order, injectable failures. */
static char calls[256];
static ULONG used, period = 55, holds[8], holdCount;
static int failBegin, failEnd, hookAt;
static void (*hook)(void);
static void logCall(char kind, ULONG ms)
{
    used += (ULONG)snprintf(calls + used, sizeof(calls) - used, "%c%lu ", kind, (unsigned long)ms);
    CHECK(!masked);                    /* never inside WINWDM's mask */
    if (hook && !--hookAt) { void (*h)(void) = hook; hook = NULL; h(); }
}
static void updatePeriod(void)
{
    ULONG i;
    period = 55;
    for (i = 0; i < holdCount; ++i) if (holds[i] < period) period = holds[i];
}
ULONG WK_CDECL WkVtdGetVersion(PULONG fastest, PULONG slowest) { *fastest = 1; *slowest = 55; return 0x0400; }
ULONG WK_CDECL WkVtdInterruptPeriod(VOID) { return period; }
ULONG WK_CDECL WkVtdBeginMinPeriod(ULONG ms)
{
    logCall('B', ms);
    if (failBegin) { --failBegin; return 0; }   /* the next failBegin calls fail */
    holds[holdCount++] = ms;
    updatePeriod();
    return 1;
}
ULONG WK_CDECL WkVtdEndMinPeriod(ULONG ms)
{
    ULONG i;
    logCall('E', ms);
    if (failEnd) { --failEnd; return 0; }
    for (i = 0; i < holdCount && holds[i] != ms; ++i) ;
    CHECK(i < holdCount);
    if (i < holdCount) holds[i] = holds[--holdCount];
    updatePeriod();
    return 1;
}

#ifndef WK_TIMERES_SOURCE
#define WK_TIMERES_SOURCE "../kernel/vxd_timeres.c"
#endif
#include WK_TIMERES_SOURCE

static void reset(void)
{
    count = wantMs = heldMs = periodMs = 0;
    busy = stopping = started = FALSE;
    memset(logged, 0, sizeof(logged));
    used = 0;
    calls[0] = 0;
    holdCount = 0;
    period = 55;
    failBegin = failEnd = 0;
    hook = NULL;
    masked = interruptsOff = 0;
    WkIrql = PASSIVE_LEVEL;
    WkFpuDepth = WkVxdInterruptDepth = 0;
    WkVxdTimerStart();
}
#define SEQUENCE(s) (strcmp(calls, s) == 0)
#define SET(ms) WkVxdSetTimerResolution((ms) * 10000, TRUE)
#define RELEASE() WkVxdSetTimerResolution(0, FALSE)

static void testCounting(void)
{
    reset();
    CHECK(SET(10) == 100000 && SEQUENCE("B10 ") && heldMs == 10 && count == 1);
    CHECK(SET(20) == 100000 && SEQUENCE("B10 ") && count == 2);   /* coarser: no change */
    CHECK(SET(2) == 20000 && SEQUENCE("B10 E10 B2 ") && heldMs == 2);
    CHECK(RELEASE() == 20000 && count == 2 && heldMs == 2);       /* the finest stays */
    CHECK(RELEASE() == 20000 && count == 1);
    CHECK(RELEASE() == 550000 && SEQUENCE("B10 E10 B2 E2 ") && !heldMs && !count);
    CHECK(RELEASE() == 550000 && SEQUENCE("B10 E10 B2 E2 "));    /* unmatched */
    /* Limits: below 1 ms is the fastest, above the slowest is the slowest. */
    reset();
    CHECK(WkVxdSetTimerResolution(5000, TRUE) == 10000 && SEQUENCE("B1 "));
    reset();
    CHECK(WkVxdSetTimerResolution(15000, TRUE) == 10000 && SEQUENCE("B1 "));   /* rounded down */
    reset();
    CHECK(SET(999) == 550000 && SEQUENCE("B55 "));
}

static void testFailures(void)
{
    reset();
    (void)SET(10);
    failEnd = 1;                       /* End failing when moving: no Begin */
    (void)SET(2);
    CHECK(SEQUENCE("B10 E10 ") && heldMs == 10);
    (void)SET(2);                      /* the next call compares again */
    CHECK(SEQUENCE("B10 E10 E10 B2 ") && heldMs == 2);
    reset();
    (void)SET(10);
    failBegin = 1;                     /* Begin failing: the old period back */
    (void)SET(2);
    CHECK(SEQUENCE("B10 E10 B2 B10 ") && heldMs == 10 && count == 2);
    reset();
    (void)SET(10);
    failBegin = 2;                     /* both Begins failing: nothing held */
    (void)SET(2);
    CHECK(SEQUENCE("B10 E10 B2 B10 ") && heldMs == 0);
    (void)RELEASE();
    (void)RELEASE();
    CHECK(!count && heldMs == 0);
    reset();
    (void)SET(10);
    failEnd = 1;                       /* the final release failing: no retry */
    (void)RELEASE();
    CHECK(SEQUENCE("B10 E10 ") && heldMs == 10 && !count);
    CHECK(SET(10) == 100000 && SEQUENCE("B10 E10 ") && heldMs == 10);   /* reconciled by the next call */
}

static void testRefused(void)
{
    reset();
    WkIrql = DISPATCH_LEVEL;
    CHECK(SET(2) == 550000 && !count && SEQUENCE(""));
    WkIrql = PASSIVE_LEVEL;
    interruptsOff = 1;
    CHECK(SET(2) == 550000 && !count && SEQUENCE(""));
    interruptsOff = 0;
    masked = 0;                        /* the caller's own mask, ended */
    WkVxdInterruptDepth = 1;
    CHECK(SET(2) == 550000 && !count && SEQUENCE(""));
    WkVxdInterruptDepth = 0;
    WkFpuDepth = 1;
    CHECK(SET(2) == 550000 && !count && SEQUENCE(""));
    WkFpuDepth = 0;
    WkIrql = APC_LEVEL;
    CHECK(SET(2) == 20000 && count == 1);
}

/* Two drivers: A's TRUE is in its Begin when B's TRUE and B's FALSE come. */
static void driverB(void)
{
    CHECK(SET(1) == 550000);           /* counted, answered without a VTD call */
    CHECK(count == 2 && wantMs == 1);
    CHECK(RELEASE() == 550000 && count == 1 && wantMs == 1);
}
static void testOverlap(void)
{
    reset();
    hook = driverB;
    hookAt = 1;
    CHECK(SET(10) == 10000);           /* A's call reaches the finest asked in its step 4 */
    CHECK(SEQUENCE("B10 E10 B1 ") && heldMs == 1 && count == 1 && !busy);
    CHECK(RELEASE() == 550000 && SEQUENCE("B10 E10 B1 E1 ") && !count);   /* A's own release ends it */
}

static void exitInside(void) { WkVxdTimerExit(WK_PLAT_INTERRUPT_FLAG); }
static void testExit(void)
{
    reset();
    (void)SET(10);
    WkVxdTimerExit(WK_PLAT_INTERRUPT_FLAG);
    CHECK(SEQUENCE("B10 E10 ") && !heldMs && stopping);
    CHECK(SET(2) == 550000 && SEQUENCE("B10 E10 "));             /* nothing after stopping */
    reset();
    (void)SET(10);
    failEnd = 1;
    WkVxdTimerExit(WK_PLAT_INTERRUPT_FLAG);                     /* one End, logged */
    CHECK(SEQUENCE("B10 E10 ") && heldMs == 10);
    reset();
    (void)SET(10);
    WkVxdTimerExit(0);                                          /* entered masked: no End */
    CHECK(SEQUENCE("B10 ") && heldMs == 10);
    /* The exit inside End: the masked check sees it, no Begin follows. */
    reset();
    (void)SET(10);
    hook = exitInside;
    hookAt = 1;
    (void)SET(2);
    CHECK(SEQUENCE("B10 E10 ") && !heldMs && !busy);
    /* The exit inside a Begin that succeeds: step 4 ends the new hold. */
    reset();
    hook = exitInside;
    hookAt = 1;
    (void)SET(2);
    CHECK(SEQUENCE("B2 E2 ") && !heldMs);
    /* The exit inside a failing Begin: no rollback Begin. */
    reset();
    (void)SET(10);
    failBegin = 1;
    hook = exitInside;
    hookAt = 2;                        /* inside the Begin that fails */
    (void)SET(2);
    CHECK(SEQUENCE("B10 E10 B2 ") && !heldMs);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    testCounting();
    testFailures();
    testRefused();
    testOverlap();
    testExit();
    printf("vmm_timeres_test: %d of %d checks failed\n", failures, checks);
    return failures != 0;
}
