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
static int allocations, failAllocation, locks, signals, waits, logs, beginDuringAllocation;
static PVOID allocate(SIZE_T bytes)
{
    if (failAllocation) return NULL;
    if (beginDuringAllocation) {
        beginDuringAllocation = 0;
        WkShutdownBegin(&state, &ops, &threads[70], capacity);
    }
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
static VOID logThread(PVOID p)
{
    THREAD *thread = p;
    CHECK(thread >= threads && thread < threads + 71 && thread->Refs > 0 && !ended(thread));
    ++logs;
}
static const WK_SHUTDOWN_OPS ops = {
    allocate, release, lock, unlock, reference, dereference, clockNow,
    signalEvent, waitAll, ended, logThread
};

/* The NT coordinator's single wait: up to the deadline left, which never
 * reaches past the one 3 s deadline from the signal. */
static ULONGLONG drainDeadline;
static VOID waitOne(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    THREAD *thread = objects[0];
    ULONGLONG until;
    CHECK(!locks && signals == 1 && count == 1 && timeout && timeout->QuadPart < 0 && thread->Refs > 0);
    if (!timeout) return;
    until = now + (ULONGLONG)-timeout->QuadPart;
    CHECK(until == drainDeadline);
    if (!thread->Ended) {
        if (thread->At && thread->At <= until) {
            now = thread->At;
            thread->Ended = 1;
        } else now = until;
    }
    ++waits;
}

static void coordinator(void)
{
    WK_SHUTDOWN_OPS ntOps = ops;
    ntOps.Wait = waitOne;
    state.Begun = FALSE;
    signals = waits = logs = 0;
    now = 0;
    drainDeadline = 30000000;
    threads[0].At = 10000000;
    threads[0].Ended = 0;
    CHECK(WkShutdownRequest(&state, &ntOps, &threads[0]) == STATUS_SUCCESS);
    CHECK(WkShutdownRequest(&state, &ntOps, &threads[0]) == STATUS_SUCCESS);
    CHECK(signals == 0 && threads[0].Refs == 2);
    WkShutdownDrain(&state, &ntOps, 30000000);
    WkShutdownDrain(&state, &ntOps, 30000000);
    CHECK(signals == 1 && waits == 2 && logs == 0 && now == 10000000);
    CHECK(allocations == 0 && locks == 0 && !state.Threads && threads[0].Refs == 0);

    /* The first unfinished thread uses the deadline. The remaining
     * threads are still checked and released after the deadline. */
    state.Begun = FALSE;
    signals = waits = 0;
    now = 5000000;
    drainDeadline = now + 30000000;
    threads[4].At = 0; threads[4].Ended = 0;
    threads[5].At = 6000000; threads[5].Ended = 0;
    threads[6].At = 0; threads[6].Ended = 0;
    CHECK(WkShutdownRequest(&state, &ntOps, &threads[5]) == STATUS_SUCCESS);
    CHECK(WkShutdownRequest(&state, &ntOps, &threads[6]) == STATUS_SUCCESS);
    CHECK(WkShutdownRequest(&state, &ntOps, &threads[4]) == STATUS_SUCCESS);
    WkShutdownDrain(&state, &ntOps, 30000000);
    CHECK(signals == 1 && waits == 1 && now == drainDeadline && !threads[4].Ended && logs == 2);
    CHECK(allocations == 0 && !state.Threads && threads[4].Refs == 0 && threads[5].Refs == 0 && threads[6].Refs == 0);
}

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
    coordinator();

    /* Shutdown can take ownership while a racing request is allocating.
     * A stop/reboot notification after that cannot claim another rundown. */
    state.Begun = FALSE;
    signals = waits = logs = 0;
    CHECK(WkShutdownRequest(&state, &ops, &threads[1]) == STATUS_SUCCESS);
    beginDuringAllocation = 1;
    CHECK(WkShutdownRequest(&state, &ops, &threads[2]) == STATUS_UNSUCCESSFUL);
    CHECK(signals == 1 && waits == 0 && logs == 0);
    CHECK(!threads[1].Refs && !threads[2].Refs && !allocations && !state.Threads);
    WkShutdownBegin(&state, &ops, &threads[70], capacity);
    CHECK(signals == 1);

    /* Known stamps require their own checksum. Offsets are used as bytes,
     * the return is kernel ticks alone, and UserTime is a separate output. */
    CHECK(WhRuntimeOffset(0x2e6a07f7, 0x000bcfce) == 0x30);
    CHECK(WhRuntimeOffset(0x2e6a0826, 0x000bc81d) == 0x30);
    CHECK(WhRuntimeOffset(0x2fc653bc, 0x000cec3e) == 0x138);
    CHECK(WhRuntimeOffset(0x2fc653e6, 0x000cb271) == 0x138);
    CHECK(WhRuntimeOffset(0x3255a915, 0x000d90d0) == 0x138);
    CHECK(!WhRuntimeOffset(0x2c921d20, 0x000c519c));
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
    image[0x30 / 4] = 120;
    image[0x34 / 4] = 17;
    offset = WhRuntimeOffset(0x2e6a07f7, 0x000bcfce);
    CHECK(WhRuntimeRead(image, offset, &user) == 120 && user == 17);
    printf("%s: %d shutdown and runtime checks\n", failures ? "FAIL" : "PASS", checks);
    return failures != 0;
}
