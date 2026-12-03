/* XP zone and NT 3.51 timer ABI contract checks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ntddk.h>

#undef NTAPI
#define NTAPI __attribute__((stdcall))
#include "wdxpzone.h"

static KIRQL irql;
static unsigned creates, sets;
static int present = 1;
static HANDLE timer = (HANDLE)0x44;
static POBJECT_ATTRIBUTES expectedAttributes;

KIRQL KeGetCurrentIrql(void) { return irql; }

typedef VOID (NTAPI *TEST_APC)(PVOID, ULONG, LONG);

static NTSTATUS NTAPI create351(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    assert(access == 2 && attributes == expectedAttributes);
    ++creates;
    *result = timer;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI set351(HANDLE handle, PLARGE_INTEGER due, TEST_APC apc,
    PVOID context, BOOLEAN wake, PBOOLEAN previous)
{
    assert(due->QuadPart == -100 && !apc && !context && !wake);
    ++sets;
    if (handle != timer) return STATUS_INVALID_HANDLE;
    *previous = TRUE;
    return STATUS_SUCCESS;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (!present) return NULL;
    if (!strcmp(name, "ZwCreateTimer")) return (PVOID)create351;
    assert(!strcmp(name, "ZwSetTimer"));
    return (PVOID)set351;
}

#include "hxptimer.h"

static void zones(void)
{
    _Alignas(8) UCHAR first[48], next[48];
    WK_ZONE zone, saved;
    WK_ZONE_SEGMENT *segment = (WK_ZONE_SEGMENT *)next;
    assert(sizeof(WK_ZONE) == 16 && sizeof(WK_ZONE_SEGMENT) == 8);
    assert(offsetof(WK_ZONE, BlockSize) == 8 && offsetof(WK_ZONE, TotalSegmentSize) == 12);
    memset(first, 0x5a, sizeof(first));
    memset(next, 0x5a, sizeof(next));
    assert(wkExInitializeZone(&zone, 16, first, 25) == STATUS_SUCCESS);
    assert(zone.TotalSegmentSize == 24 && zone.FreeList.Next == (WK_SINGLE *)(first + 8));
    assert(!((WK_ZONE_SEGMENT *)first)->Reserved && first[24] == 0x5a);
    saved = zone;
    assert(wkExInitializeZone(&zone, 12, next, 40) == STATUS_INVALID_PARAMETER);
    assert(wkExExtendZone(&zone, next + 4, 32) == STATUS_UNSUCCESSFUL);
    assert(wkExExtendZone(&zone, next, 25) == STATUS_UNSUCCESSFUL);
    assert(!memcmp(&zone, &saved, sizeof(zone)) && next[0] == 0x5a && next[8] == 0x5a);
    assert(wkExExtendZone(&zone, next, 40) == STATUS_SUCCESS);
    assert(zone.TotalSegmentSize == 64 && zone.SegmentList.Next == &segment->SegmentList);
    assert(segment->SegmentList.Next == saved.SegmentList.Next);
    assert(zone.FreeList.Next == (WK_SINGLE *)(next + 24));
    assert(zone.FreeList.Next->Next->Next == saved.FreeList.Next && next[40] == 0x5a);
}

static void timers(void)
{
    OBJECT_ATTRIBUTES attributes = {0};
    LARGE_INTEGER due;
    HANDLE handle = (HANDLE)0x55;
    BOOLEAN previous = FALSE;
    due.QuadPart = -100;
    assert(xpCreateTimer351(&handle, 2, NULL, SynchronizationTimer) == STATUS_NOT_SUPPORTED);
    attributes.Attributes = OBJ_KERNEL_HANDLE;
    assert(xpCreateTimer351(&handle, 2, &attributes, NotificationTimer) == STATUS_NOT_SUPPORTED);
    assert(!creates && handle == (HANDLE)0x55);
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    expectedAttributes = &attributes;
    assert(xpCreateTimer351(&handle, 2, &attributes, NotificationTimer) == STATUS_SUCCESS);
    assert(creates == 1 && handle == timer && attributes.Attributes == OBJ_CASE_INSENSITIVE);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 1, &previous) == STATUS_NOT_SUPPORTED);
    assert(xpSetTimer351(handle, &due, NULL, NULL, TRUE, 0, &previous) == STATUS_NOT_SUPPORTED);
    irql = DISPATCH_LEVEL;
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_INVALID_DEVICE_STATE);
    assert(xpCreateTimer351(&handle, 2, NULL, NotificationTimer) == STATUS_INVALID_DEVICE_STATE);
    assert(!sets && !previous && creates == 1);
    irql = PASSIVE_LEVEL;
    assert(xpSetTimer351(NULL, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_INVALID_HANDLE);
    assert(sets == 1 && !previous);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_SUCCESS);
    assert(sets == 2 && previous);
    present = 0;
    assert(xpCreateTimer351(&handle, 2, NULL, NotificationTimer) == STATUS_NOT_SUPPORTED);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_NOT_SUPPORTED);
    assert(creates == 1 && sets == 2 && handle == timer && previous);
}

static unsigned liveCalls, locked, callbacks;
static int entryReturning, rejectEntry, rejectAllocation;
static DRIVER_EXTENSION ownerExtension, otherExtension;
static DRIVER_OBJECT owner = {.DriverExtension = &ownerExtension};
static DRIVER_OBJECT other = {.DriverExtension = &otherExtension};

static ULONG xpReinitLock(void)
{
    assert(!locked);
    locked = 1;
    return 0;
}

static void xpReinitUnlock(ULONG token)
{
    assert(locked && !token);
    locked = 0;
}

static void *xpReinitAlloc(size_t bytes)
{
    void *block;
    if (rejectAllocation) return NULL;
    block = malloc(bytes);
    assert(block);
    ++liveCalls;
    return block;
}

static void xpReinitFree(void *block)
{
    assert(!locked && liveCalls);
    --liveCalls;
    free(block);
}

#define xpReinitIrql KeGetCurrentIrql
#include "wdxpreinit.h"

static VOID NTAPI reinitialize(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(entryReturning && !locked && !rejectEntry && irql == PASSIVE_LEVEL);
    assert(driver == &owner && (ULONG_PTR)context == count && count == callbacks + 1);
    ++callbacks;
    if (count == 1) xpQueueReinit(driver, reinitialize, (PVOID)3);
}

static NTSTATUS NTAPI driverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(driver == &owner && path && !locked);
    xpQueueReinit(driver, reinitialize, (PVOID)1);
    xpQueueReinit(driver, reinitialize, (PVOID)2);
    xpQueueReinit(&other, reinitialize, NULL);
    irql = DISPATCH_LEVEL;
    xpQueueReinit(driver, reinitialize, NULL);
    irql = PASSIVE_LEVEL;
    rejectAllocation = 1;
    xpQueueReinit(driver, reinitialize, NULL);
    rejectAllocation = 0;
    assert(liveCalls == 2 && !callbacks);
    entryReturning = 1;
    return rejectEntry ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

static NTSTATUS NTAPI failedEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(driver == &other && path && !locked);
    xpQueueReinit(driver, reinitialize, NULL);
    return STATUS_UNSUCCESSFUL;
}

static void startup(void)
{
    UNICODE_STRING path = {0};
    xpQueueReinit(&owner, reinitialize, NULL);
    assert(!liveCalls);
    rejectEntry = 1;
    assert(xpRunEntry(driverEntry, &owner, &path) == STATUS_UNSUCCESSFUL);
    assert(!callbacks && !liveCalls && !xpReinitScopes);
    rejectEntry = entryReturning = 0;
    assert(xpRunEntry(driverEntry, &owner, &path) == STATUS_SUCCESS);
    assert(callbacks == 2 && liveCalls == 1 && !xpReinitScopes);
    assert(xpRunEntry(failedEntry, &other, &path) == STATUS_UNSUCCESSFUL);
    assert(callbacks == 3 && !liveCalls && !xpReinitScopes);
    assert(ownerExtension.Count == 3 && otherExtension.Count == 0);
}

static unsigned retries;
static int dependencyReady, dependencySeen;

static VOID NTAPI waitForDependency(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && driver == &owner && !context && count == ++retries);
    if (dependencyReady) dependencySeen = 1;
    else if (count < 2) xpQueueReinit(driver, waitForDependency, NULL);
}

static VOID NTAPI publishDependency(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && driver == &other && !context && count == 1);
    assert(retries == 1 && !dependencySeen);
    dependencyReady = 1;
}

static NTSTATUS NTAPI waitingEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, waitForDependency, NULL);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI dependencyEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path && retries == 1 && !dependencyReady);
    xpQueueReinit(driver, publishDependency, NULL);
    return STATUS_SUCCESS;
}

static void dependency(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = 0;
    assert(xpRunEntry(waitingEntry, &owner, &path) == STATUS_SUCCESS);
    assert(retries == 1 && !dependencySeen && liveCalls == 1);
    assert(xpRunEntry(dependencyEntry, &other, &path) == STATUS_SUCCESS);
    assert(retries == 2 && dependencySeen && !liveCalls && !xpReinitScopes);
}

static unsigned repeats;

static VOID NTAPI repeat(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && driver == &owner && !context && count == ++repeats);
    xpQueueReinit(driver, repeat, NULL);
}

static NTSTATUS NTAPI repeatEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, repeat, NULL);
    return STATUS_SUCCESS;
}

static void flushBound(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = 0;
    assert(xpRunEntry(repeatEntry, &owner, &path) == STATUS_SUCCESS);
    assert(repeats == 1 && liveCalls == 1);
    xpFlushReinit();
    assert(repeats == 17 && !liveCalls && !xpReinitScopes);
    xpFlushReinit();
    assert(repeats == 17 && !liveCalls);
}

int main(void)
{
    zones();
    timers();
    startup();
    dependency();
    flushBound();
    puts("wdxp_step9_test: startup order, x86 zone bounds and NT 3.51 timer ABI passed");
    return 0;
}
