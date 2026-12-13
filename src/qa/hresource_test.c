/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uintptr_t WH_RESOURCE_ID;
#include "../host/hresource.h"

static WH_RESOURCE resource;
static WH_RESOURCE_ID wakeOrder[32];
static unsigned int wakes, blocks;
static int failAllocation;

static void *allocate(unsigned int size)
{
    void *block = failAllocation ? NULL : malloc(size);
    if (block) blocks++;
    return block;
}

static void freeTable(void *block)
{
    assert(blocks > 0);
    blocks--;
    free(block);
}

static void wakeWaiter(WH_RESOURCE_WAIT *waiter)
{
    assert(wakes < sizeof(wakeOrder) / sizeof(wakeOrder[0]));
    assert(whResourceRecursion(&resource, waiter->Thread) > 0);
    wakeOrder[wakes++] = waiter->Thread;
}

static const WH_RESOURCE_OPS ops = { allocate, freeTable, wakeWaiter };

static WH_RESOURCE_RESULT acquire(WH_RESOURCE_ID thread, WH_RESOURCE_MODE mode)
{
    return whResourceAcquire(&resource, &ops, thread, mode, NULL);
}

static void queue(WH_RESOURCE_ID thread, WH_RESOURCE_MODE mode, WH_RESOURCE_WAIT *waiter)
{
    assert(whResourceAcquire(&resource, &ops, thread, mode, waiter) == WhResourceQueued);
}

static void release(WH_RESOURCE_ID thread)
{
    whResourceRelease(&resource, &ops, thread);
}

static unsigned int depth(WH_RESOURCE_ID thread)
{
    return whResourceRecursion(&resource, thread);
}

static void reset(void)
{
    assert(whResourceReset(&resource, &ops));
    assert(!blocks && !resource.OwnerTable && !resource.ActiveCount && !resource.Flag);
    assert(!resource.ContentionCount && !resource.NumberOfSharedWaiters);
    assert(!resource.NumberOfExclusiveWaiters && !resource.SharedWaiters && !resource.ExclusiveWaiters);
    wakes = 0;
}

static void sharedModes(void)
{
    WH_RESOURCE_WAIT writer;

    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    queue(8, WhResourceExclusive, &writer);
    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    assert(acquire(12, WhResourceShared) == WhResourceDenied);
    assert(acquire(4, WhResourceWaitForExclusive) == WhResourceDenied);
    assert(acquire(12, WhResourceWaitForExclusive) == WhResourceDenied);
    assert(acquire(12, WhResourceStarveExclusive) == WhResourceGranted);
    assert(resource.ActiveCount == 2 && resource.ContentionCount == 1);
    assert(depth(4) == 2 && depth(12) == 1 && depth(8) == 0);

    release(16);
    release(12);
    assert(resource.ActiveCount == 1 && depth(4) == 2 && depth(12) == 0);
    release(4);
    assert(!wakes && resource.NumberOfExclusiveWaiters == 1);
    release(4);
    assert(wakes == 1 && wakeOrder[0] == 8 && !resource.NumberOfExclusiveWaiters);
    assert(whResourceIsExclusive(&resource, 8) && !whResourceIsExclusive(&resource, 4));
    release(8);
    reset();
}

static void reservedHandoff(void)
{
    WH_RESOURCE_WAIT writer1, writer2, reader1, reader2;

    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    assert(resource.ActiveCount == 1 && depth(4) == 3);
    queue(8, WhResourceExclusive, &writer1);
    queue(12, WhResourceStarveExclusive, &reader1);
    queue(16, WhResourceExclusive, &writer2);
    queue(20, WhResourceWaitForExclusive, &reader2);
    assert(resource.NumberOfExclusiveWaiters == 2 && resource.NumberOfSharedWaiters == 2);
    assert(resource.ContentionCount == 4 && depth(12) == 0);
    assert(acquire(24, WhResourceExclusive) == WhResourceDenied);
    assert(acquire(24, WhResourceStarveExclusive) == WhResourceDenied);
    release(24);
    release(4);
    release(4);
    assert(!wakes && depth(4) == 1);
    assert(!whResourceReset(&resource, &ops));
    release(4);

    assert(wakes == 2 && wakeOrder[0] == 12 && wakeOrder[1] == 20);
    assert(resource.NumberOfExclusiveWaiters == 2 && !resource.NumberOfSharedWaiters);
    assert(resource.ActiveCount == 2 && resource.ContentionCount == 4);
    assert(depth(12) == 1 && depth(20) == 1 && depth(8) == 0);
    assert(acquire(24, WhResourceExclusive) == WhResourceDenied);
    release(12);
    assert(wakes == 2 && resource.NumberOfExclusiveWaiters == 2);
    release(20);
    assert(wakes == 3 && wakeOrder[2] == 8 && resource.NumberOfExclusiveWaiters == 1);
    release(8);
    assert(wakes == 4 && wakeOrder[3] == 16 && !resource.NumberOfExclusiveWaiters);
    release(16);
    assert(acquire(24, WhResourceExclusive) == WhResourceGranted);
    release(24);
    reset();
}

static void mixedReleaseOrder(void)
{
    WH_RESOURCE_WAIT writer, reader1, reader2, lateReader;

    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    queue(8, WhResourceExclusive, &writer);
    queue(12, WhResourceShared, &reader1);
    queue(16, WhResourceShared, &reader2);
    release(4);
    assert(wakes == 2 && depth(12) == 1 && depth(16) == 1 && depth(8) == 0);
    queue(20, WhResourceShared, &lateReader);
    release(12);
    assert(wakes == 2);
    release(16);
    assert(wakes == 3 && wakeOrder[2] == 8 && resource.NumberOfSharedWaiters == 1);
    release(8);
    assert(wakes == 4 && wakeOrder[3] == 20);
    release(20);
    reset();
}

static void ownerTransfer(void)
{
    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    assert(acquire(8, WhResourceShared) == WhResourceGranted);
    whResourceTransfer(&resource, 12, 0x103);
    whResourceTransfer(&resource, 4, 0x100);
    assert(depth(4) == 2 && depth(0x103) == 0);
    whResourceTransfer(&resource, 4, 0x103);
    assert(depth(4) == 0 && depth(0x103) == 2 && depth(8) == 1);
    release(4);
    whResourceTransfer(&resource, 8, 0x103);
    assert(resource.ActiveCount == 1 && depth(8) == 0 && depth(0x103) == 3);
    release(0x103);
    release(0x103);
    assert(resource.ActiveCount == 1 && depth(0x103) == 1);
    release(0x103);

    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    whResourceTransfer(&resource, 8, 0x203);
    assert(whResourceIsExclusive(&resource, 4));
    whResourceTransfer(&resource, 4, 0x203);
    release(4);
    assert(whResourceIsExclusive(&resource, 0x203) && depth(0x203) == 2);
    release(0x203);
    assert(depth(0x203) == 1);
    release(0x203);
    reset();
}

static void convertAndGrow(void)
{
    WH_RESOURCE_WAIT writer, readers[8], denied;
    unsigned int i;

    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    assert(acquire(4, WhResourceExclusive) == WhResourceGranted);
    queue(8, WhResourceExclusive, &writer);
    queue(16, WhResourceShared, &readers[0]);
    failAllocation = 1;
    assert(whResourceAcquire(&resource, &ops, 20, WhResourceShared, &denied) == WhResourceDenied);
    assert(resource.NumberOfSharedWaiters == 1 && resource.ContentionCount == 2 && !blocks);
    failAllocation = 0;
    for (i = 1; i < 8; i++) queue(16 + 4 * i, WhResourceShared, &readers[i]);
    assert(blocks == 1 && resource.OwnerTable && resource.OwnerTable[0].OwnerCount >= 8);

    whResourceConvert(&resource, &ops, 12);
    assert(!wakes && whResourceIsExclusive(&resource, 4));
    failAllocation = 1;
    whResourceConvert(&resource, &ops, 4);
    assert(!whResourceIsExclusive(&resource, 4) && depth(4) == 2);
    assert(wakes == 8 && resource.ActiveCount == 9);
    assert(resource.NumberOfExclusiveWaiters == 1 && !resource.NumberOfSharedWaiters);
    assert(acquire(12, WhResourceExclusive) == WhResourceDenied);
    release(4);
    release(4);
    for (i = 0; i < 8; i++) {
        assert(wakeOrder[i] == 16 + 4 * i && depth(16 + 4 * i) == 1);
        release(16 + 4 * i);
    }
    assert(wakes == 9 && wakeOrder[8] == 8);
    release(8);
    reset();
    failAllocation = 0;
}

static void strictRecursionWait(void)
{
    WH_RESOURCE_WAIT writer, reader;

    assert(acquire(4, WhResourceShared) == WhResourceGranted);
    queue(8, WhResourceExclusive, &writer);
    queue(4, WhResourceWaitForExclusive, &reader);
    assert(resource.ActiveCount == 1 && depth(4) == 1);
    release(4);
    assert(wakes == 1 && wakeOrder[0] == 8 && !depth(4));
    assert(resource.NumberOfSharedWaiters == 1);
    release(8);
    assert(wakes == 2 && wakeOrder[1] == 4 && depth(4) == 1);
    release(4);
    reset();
}

int main(int argc, char **argv)
{
    if (argc == 2) {
        if (!strcmp(argv[1], "reserved_handoff")) reservedHandoff();
        else if (!strcmp(argv[1], "mixed_release_order")) mixedReleaseOrder();
        else return 2;
        return 0;
    }
    sharedModes();
    reservedHandoff();
    mixedReleaseOrder();
    ownerTransfer();
    convertAndGrow();
    strictRecursionWait();
    puts("PASS: NT 3.1 executive resource ownership, handoff and cleanup");
    return 0;
}
