/* Host fixtures for the Group 2 power worker and private I/O admission.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <ntddk.h>
#include "wdxppower.h"
#include "wdxproute.h"

static unsigned failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

static WK_XP_POWER state;
static WK_XP_POWER_OPS ops;
static unsigned locks, queued, delivered, calls;
static ULONG activityDuringDrain;

static ULONG lock(VOID) { CHECK(!locks); ++locks; return 5; }
static VOID unlock(ULONG old) { CHECK(locks == 1 && old == 5); --locks; }
static VOID schedule(VOID) { CHECK(!locks); ++queued; }
static VOID NTAPI activity(ULONG flags)
{
    CHECK(!locks && flags <= 0xf);
    delivered |= flags;
    ++calls;
    if (activityDuringDrain) {
        ULONG next = activityDuringDrain;
        activityDuringDrain = 0;
        WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL, next);
    }
}

int main(void)
{
    unsigned bits, route;
    ops.Lock = lock;
    ops.Unlock = unlock;
    ops.Schedule = schedule;
    ops.Supported = 0xf;
    WkXpPowerRequest(&state, &ops, PASSIVE_LEVEL, 1);
    CHECK(!queued && !calls);
    ops.Activity = activity;
    for (bits = 0; bits < 16; ++bits) {
        queued = delivered = calls = 0;
        WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL + 1, bits);
        WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL, bits | 0x80000000UL);
        CHECK(!queued && !state.Armed);
        WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL, bits);
        WkXpPowerRequest(&state, &ops, PASSIVE_LEVEL, bits);
        CHECK(queued == !!bits && !calls);
        WkXpPowerDrain(&state, &ops);
        CHECK(delivered == bits && calls == !!bits && !state.Armed);
    }
    queued = delivered = calls = 0;
    ops.Supported = 7;
    WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL, 1);
    WkXpPowerRequest(&state, &ops, DISPATCH_LEVEL, 2);
    activityDuringDrain = 12;
    WkXpPowerDrain(&state, &ops);
    CHECK(queued == 1 && calls == 2 && delivered == 7);
    WkXpPowerRequest(&state, &ops, PASSIVE_LEVEL, 4);
    CHECK(queued == 2);
    WkXpPowerDrain(&state, &ops);
    CHECK(calls == 3 && !locks && !state.Pending);

    CHECK(WkXpFamilyName("IoAllocateErrorLogEntry") == WK_XP_LOG_ALLOC);
    CHECK(WkXpFamilyName("ioAllocateErrorLogEntry") == 0);
    CHECK(WkXpFamilyName(NULL) == 0);
    CHECK(WkXpFamilyPlan(WK_XP_LOG_ALLOC, 0, 0, &route) && route == 0);
    CHECK(!WkXpFamilyPlan(WK_XP_LOG_FREE, 0, 0, &route));
    CHECK(!WkXpFamilyPlan(WK_XP_LOG_FAMILY, 0, 1, &route));
    CHECK(!WkXpFamilyPlan(WK_XP_LOG_FAMILY, WK_XP_LOG_ALLOC, 0, &route));
    CHECK(WkXpFamilyPlan(WK_XP_LOG_FAMILY, 0, 0, &route) && route == WK_XP_LOG_FAMILY);
    CHECK(!WkXpFamilyPlan(WK_XP_QUEUE_ATTRS | WK_XP_QUEUE_LIFE, 0, 0, &route));
    CHECK(!WkXpFamilyPlan(WK_XP_QUEUE_ATTRS | WK_XP_QUEUE_START, 0, 0, &route));
    CHECK(!WkXpFamilyPlan(WK_XP_QUEUE_FAMILY, WK_XP_QUEUE_START, 0, &route));
    CHECK(WkXpFamilyPlan(WK_XP_QUEUE_FAMILY, 0, 0, &route) && route == WK_XP_QUEUE_FAMILY);
    CHECK(WkXpFamilyPlan(WK_XP_QUEUE_FAMILY | WK_XP_LOG_FAMILY, 0, 0, &route) &&
        route == (WK_XP_QUEUE_FAMILY | WK_XP_LOG_FAMILY));
    printf("%s: %u power and import-family checks\n", failures ? "FAIL" : "PASS", checks);
    return failures != 0;
}
