/* Pure shutdown policy and identified thread-time snapshots, record 0040.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"
#include "../kernel/wdmshutdown.h"
#include "../host/hruntime.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
typedef struct { int Refs, Ended; ULONGLONG At; } THREAD;
static THREAD threads[71];
static WK_SHUTDOWN state;
static const WK_SHUTDOWN_OPS ops;
static ULONGLONG now;
static ULONG capacity = WK_SHUTDOWN_GROUP_MAX;
static int allocations, failAllocation, locks, signals, waits, logs;
static PVOID allocate(SIZE_T bytes)
{
    if (failAllocation) return NULL;
    ++allocations;
    return calloc(1, bytes);
}
static VOID release(PVOID p) { --allocations; free(p); }
static ULONG lock(VOID) { CHECK(!locks); ++locks; return 7; }
static VOID unlock(ULONG token) { CHECK(locks == 1 && token == 7); --locks; }
static VOID reference(PVOID p) { CHECK(locks); ++((THREAD *)p)->Refs; }
static VOID dereference(PVOID p) { CHECK(!locks); --((THREAD *)p)->Refs; }
static ULONGLONG clockNow(VOID) { return now; }
static BOOLEAN ended(PVOID p)
{
    THREAD *t = p;
    return t->Ended || (t->At && now >= t->At);
}
static VOID signalEvent(VOID)
{
    CHECK(!locks);
    ++signals;
    threads[1].Ended = threads[2].Ended = 1;
    /* A late request is refused as begun, whatever the pool does. */
    {
        int fail = failAllocation;
        failAllocation = 0;
        CHECK(WkShutdownRequest(&state, &ops, &threads[3]) == STATUS_UNSUCCESSFUL);
        failAllocation = fail;
    }
}
static VOID waitAll(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    ULONGLONG until = now + (ULONGLONG)-timeout->QuadPart, allAt = now;
    ULONG i, j;
    CHECK(!locks && count && count <= capacity && until == 30000000);
    ++waits;
    for (i = 0; i < count; ++i) {
        THREAD *t = objects[i];
        CHECK(t != &threads[70] && t->Refs > 0);
        for (j = 0; j < i; ++j) CHECK(objects[j] != t);
        if (!t->At) allAt = until;
        else if (t->At > allAt) allAt = t->At;
    }
    now = allAt < until ? allAt : until;
}
static VOID logThread(PVOID p) { CHECK((char *)p >= (char *)&threads[0] && (char *)p < (char *)&threads[71]); ++logs; }
static const WK_SHUTDOWN_OPS ops = {
    allocate, release, lock, unlock, reference, dereference, clockNow,
    signalEvent, waitAll, ended, logThread
};

int main(void)
{
    int i;
    ULONG image[0x180 / 4], user, offset;
    {
        ULONGLONG base = 0;
        CHECK(WkShutdownClock(TRUE, 5, 10000, 0, 1, &base) == 50000);
        CHECK(WkShutdownClock(FALSE, 0, 1, 1000, 1000000, &base) == 0 && base == 1000);
        CHECK(WkShutdownClock(FALSE, 0, 1, 2000000, 1000000, &base) == 19990000);
        base = 0;
        CHECK(WkShutdownClock(FALSE, 0, 1, 2000000, 1000000, &base) == 0 && base == 2000000);
        CHECK(WkShutdownClock(FALSE, 0, 1, 3000000, 1000000, &base) == 10000000);
    }
    CHECK(WkShutdownRequest(&state, &ops, NULL) == STATUS_INVALID_PARAMETER);
    failAllocation = 1;
    CHECK(WkShutdownRequest(&state, &ops, &threads[0]) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = 0;
    for (i = 0; i < 71; ++i) {
        threads[i].At = i ? 10000000 : 0;
        CHECK(WkShutdownRequest(&state, &ops, &threads[i]) == STATUS_SUCCESS);
    }
    CHECK(WkShutdownRequest(&state, &ops, &threads[69]) == STATUS_SUCCESS);
    WkShutdownBegin(&state, &ops, &threads[70], capacity);
    CHECK(signals == 1 && waits == 2 && logs == 1 && now == 30000000);
    CHECK(allocations == 0 && locks == 0 && !state.Threads);
    for (i = 0; i < 71; ++i) CHECK(threads[i].Refs == 0);
    WkShutdownBegin(&state, &ops, &threads[70], capacity);
    CHECK(signals == 1 && waits == 2);

    /* The VMM's four-object inline group: more unfinished threads are split
     * into groups of at most four, so its wait never needs a wait-block
     * allocation, and an allocation failure after registration changes
     * nothing. */
    capacity = 4;
    state.Begun = FALSE;    /* a fresh shutdown pass */
    for (i = 0; i < 7; ++i) {
        threads[i].At = 0; threads[i].Ended = 0; threads[i].Refs = 0;
        CHECK(WkShutdownRequest(&state, &ops, &threads[i]) == STATUS_SUCCESS);
    }
    failAllocation = 1;
    signals = waits = logs = 0;
    now = 0;
    WkShutdownBegin(&state, &ops, &threads[70], capacity);
    CHECK(signals == 1 && waits == 1 && logs == 5 && now == 30000000);
    CHECK(allocations == 0 && locks == 0 && !state.Threads);
    failAllocation = 0;
    capacity = WK_SHUTDOWN_GROUP_MAX;
    for (i = 0; i < 7; ++i) CHECK(threads[i].Refs == 0);

    /* Known stamps require their own checksum. Offsets are used as bytes,
     * the return is kernel ticks alone, and UserTime is a separate output. */
    CHECK(WhRuntimeOffset(0x3255a937, 0x000e76ab) == 0x138);
    CHECK(WhRuntimeOffset(0x37e80077, 0x000f52df) == 0x138);
    CHECK(WhRuntimeOffset(0x37e8005b, 0x000e5e5d) == 0x138);
    CHECK(WhRuntimeOffset(0x3255a937, 0x000f52df) == 0);
    CHECK(WhRuntimeOffset(0, 0) == 0);
    memset(image, 0x55, sizeof(image));
    image[0x138 / 4] = 23;
    image[0x13c / 4] = 9;
    offset = WhRuntimeOffset(0x3255a937, 0x000e76ab);
    CHECK(WhRuntimeRead(image, offset, &user) == 23 && user == 9);
    CHECK(WhRuntimeRead(image, offset, NULL) == 23);
    image[0x138 / 4] = 0xffffffff;
    CHECK(WhRuntimeRead(image, offset, &user) == 0xffffffff && user == 9);
    printf("%s: %d shutdown and runtime checks\n", failures ? "FAIL" : "PASS", checks);
    return failures != 0;
}
