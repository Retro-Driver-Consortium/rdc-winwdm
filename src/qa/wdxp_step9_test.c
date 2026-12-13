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
static TEST_APC expectedApc;
static NTSTATUS setRefusal;
static PVOID expectedContext;

static VOID NTAPI timerApc(PVOID context, ULONG low, LONG high)
{
    (void)context; (void)low; (void)high;
    assert(0 && "the adapter must leave APC delivery to the kernel");
}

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
    assert(due->QuadPart == -100 && apc == expectedApc && context == expectedContext && !wake);
    ++sets;
    if (handle != timer) return STATUS_INVALID_HANDLE;
    if (setRefusal) return setRefusal;
    if (previous) *previous = TRUE;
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
    memset(&zone, 0x5a, sizeof(zone));
    saved = zone;
    assert(wkExInitializeZone(&zone, 16, first, 25) == STATUS_INVALID_PARAMETER);
    assert(!memcmp(&zone, &saved, sizeof(zone)) && first[0] == 0x5a);
    assert(wkExInitializeZone(&zone, 16, first, 24) == STATUS_SUCCESS);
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
    assert(xpCreateTimer351(&handle, 2, NULL, (TIMER_TYPE)2) == STATUS_INVALID_PARAMETER_4);
    assert(xpCreateTimer351(&handle, 2, NULL, SynchronizationTimer) == STATUS_NOT_SUPPORTED);
    attributes.Attributes = OBJ_KERNEL_HANDLE;
    assert(xpCreateTimer351(&handle, 2, &attributes, NotificationTimer) == STATUS_NOT_SUPPORTED);
    assert(!creates && handle == (HANDLE)0x55);
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    expectedAttributes = &attributes;
    assert(xpCreateTimer351(&handle, 2, &attributes, NotificationTimer) == STATUS_SUCCESS);
    assert(creates == 1 && handle == timer && attributes.Attributes == OBJ_CASE_INSENSITIVE);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 1, &previous) == STATUS_NOT_SUPPORTED);
    assert(xpSetTimer351(handle, &due, NULL, NULL, TRUE, -1, &previous) == STATUS_INVALID_PARAMETER_6);
    irql = DISPATCH_LEVEL;
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_INVALID_DEVICE_STATE);
    assert(xpCreateTimer351(&handle, 2, NULL, NotificationTimer) == STATUS_INVALID_DEVICE_STATE);
    assert(!sets && !previous && creates == 1);
    irql = PASSIVE_LEVEL;
    assert(xpSetTimer351(NULL, &due, NULL, NULL, TRUE, 0, &previous) == STATUS_INVALID_HANDLE);
    assert(sets == 1 && !previous);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_SUCCESS);
    assert(sets == 2 && previous);
    assert(xpSetTimer351(handle, &due, NULL, &attributes, FALSE, 0, NULL) == STATUS_SUCCESS);
    expectedApc = timerApc;
    expectedContext = &attributes;
    previous = FALSE;
    assert(xpSetTimer351(handle, &due, timerApc, &attributes, TRUE, 0, &previous) == STATUS_TIMER_RESUME_IGNORED);
    assert(sets == 4 && previous);
    setRefusal = (NTSTATUS)0xc0000022u;   /* native access denial */
    previous = FALSE;
    assert(xpSetTimer351(handle, &due, timerApc, &attributes, TRUE, 0, &previous) == setRefusal);
    assert(sets == 5 && !previous);
    setRefusal = 0;
    present = 0;
    assert(xpCreateTimer351(&handle, 2, NULL, NotificationTimer) == STATUS_NOT_SUPPORTED);
    assert(xpSetTimer351(handle, &due, NULL, NULL, FALSE, 0, &previous) == STATUS_NOT_SUPPORTED);
    assert(creates == 1 && sets == 5 && handle == timer && !previous);
}

static unsigned liveCalls, locked, callbacks;
static int entryReturning, rejectEntry, rejectAllocation;
static DRIVER_EXTENSION ownerExtension, otherExtension, middleExtension;
static DRIVER_OBJECT owner = {.DriverExtension = &ownerExtension};
static DRIVER_OBJECT other = {.DriverExtension = &otherExtension};
static DRIVER_OBJECT middle = {.DriverExtension = &middleExtension};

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
#define WK_KIT_LOAD
#include "wdxpreinit.h"

static void xpFlushReinit(void)
{
    xpFlushReinitFor(NULL, 0, FALSE);
}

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
    assert(callbacks == 2 && liveCalls == 1 && !xpReinitScopes);
    xpFlushReinit();
    assert(callbacks == 3 && !liveCalls && !xpReinitScopes);
    xpFlushReinit();
    assert(callbacks == 3 && !liveCalls);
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

static NTSTATUS NTAPI middleEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(driver == &middle && path && retries == 1 && !dependencyReady);
    return STATUS_SUCCESS;
}

static void dependency(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = 0;
    assert(xpRunEntry(waitingEntry, &owner, &path) == STATUS_SUCCESS);
    assert(retries == 1 && !dependencySeen && liveCalls == 1);
    assert(xpRunEntry(middleEntry, &middle, &path) == STATUS_SUCCESS);
    assert(retries == 1 && !dependencySeen && liveCalls == 1);
    assert(xpRunEntry(dependencyEntry, &other, &path) == STATUS_SUCCESS);
    assert(retries == 1 && dependencyReady && !dependencySeen && liveCalls == 1);
    xpFlushReinit();
    assert(retries == 2 && dependencySeen && !liveCalls && !xpReinitScopes);
}

static unsigned repeats;

static VOID NTAPI repeat(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && driver == &owner && !context && count == ++repeats);
    if (count < 40) xpQueueReinit(driver, repeat, NULL);
}

static NTSTATUS NTAPI repeatEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, repeat, NULL);
    return STATUS_SUCCESS;
}

static void flushRetries(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = 0;
    assert(xpRunEntry(repeatEntry, &owner, &path) == STATUS_SUCCESS);
    assert(repeats == 1 && liveCalls == 1);
    xpFlushReinit();
    assert(repeats == 40 && !liveCalls && !xpReinitScopes);
    xpFlushReinit();
    assert(repeats == 40 && !liveCalls);
}

static unsigned scopedRepeats, outsideQueued, outsideCalls;

static VOID NTAPI outsideCallback(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && driver == &other && count == ++outsideCalls);
    assert((ULONG_PTR)context == count);
}

static NTSTATUS NTAPI outsideEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, outsideCallback, (PVOID)(ULONG_PTR)++outsideQueued);
    return STATUS_SUCCESS;
}

static VOID NTAPI scopedRepeat(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    UNICODE_STRING path = {0};
    assert(!locked && driver == &owner && !context && count == ++scopedRepeats);
    if (count == 1) assert(xpRunEntry(outsideEntry, &other, &path) == STATUS_SUCCESS);
    if (count < 40) xpQueueReinit(driver, scopedRepeat, NULL);
    if (count <= 2) assert(xpRunEntry(outsideEntry, &other, &path) == STATUS_SUCCESS);
}

static NTSTATUS NTAPI scopedEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, scopedRepeat, NULL);
    return STATUS_SUCCESS;
}

static void scopedFlush(void)
{
    UNICODE_STRING path = {0};
    PDRIVER_OBJECT scope[] = {&owner};
    ownerExtension.Count = otherExtension.Count = 0;
    assert(xpRunEntry(scopedEntry, &owner, &path) == STATUS_SUCCESS);
    assert(scopedRepeats == 1 && outsideQueued == 2 && !outsideCalls && liveCalls == 3);
    xpFlushReinitFor(scope, 1, FALSE);
    assert(scopedRepeats == 40 && outsideQueued == 3 && !outsideCalls && liveCalls == 3);
    xpFlushReinitFor(scope, 1, FALSE);
    assert(scopedRepeats == 40 && !outsideCalls && liveCalls == 3);
    scope[0] = &other;
    xpFlushReinitFor(scope, 1, FALSE);
    assert(outsideCalls == 3 && !liveCalls && !xpReinitScopes);
}

static unsigned isolatedCalls;

static VOID NTAPI isolatedCallback(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    (void)context;
    ++isolatedCalls;
    if (count == 1) xpQueueReinit(driver, isolatedCallback, NULL);
}

static NTSTATUS NTAPI testEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, isolatedCallback, NULL);
    xpQueueReinit(driver, isolatedCallback, NULL);
    return STATUS_SUCCESS;
}

static VOID NTAPI overlappingLoad(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    UNICODE_STRING path = {0};
    DRIVER_OBJECT *temporary;
    DRIVER_EXTENSION extension = {0};
    assert(driver == &owner && !context);
    if (count == 1) {
        xpQueueReinit(driver, overlappingLoad, NULL);
        return;
    }
    temporary = calloc(1, sizeof(*temporary));
    assert(temporary);
    temporary->DriverExtension = &extension;
    assert(xpRunTestEntry(testEntry, temporary, &path) == STATUS_SUCCESS);
    assert(!extension.Count && !isolatedCalls && liveCalls == 1);
    assert(xpRunEntry(testEntry, temporary, &path) == STATUS_SUCCESS);
    assert(liveCalls == 3);
    xpDropReinit(temporary);
    assert(liveCalls == 1);
    free(temporary);
    /* Appending after dropping the tail must preserve this callback. */
    if (count == 2) xpQueueReinit(driver, overlappingLoad, NULL);
}

static NTSTATUS NTAPI overlappingEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(!locked && path);
    xpQueueReinit(driver, overlappingLoad, NULL);
    return STATUS_SUCCESS;
}

static void dropPending(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = 0;
    assert(xpRunEntry(overlappingEntry, &owner, &path) == STATUS_SUCCESS);
    assert(liveCalls == 1);
    xpFlushReinit();
    assert(ownerExtension.Count == 3 && !isolatedCalls && !liveCalls);
    assert(xpRunTestEntry(testEntry, &middle, &path) == STATUS_SUCCESS);
    assert(middleExtension.Count == 3 && isolatedCalls == 3 && !liveCalls);
    xpFlushReinit();
    assert(isolatedCalls == 3 && !liveCalls);
}

static unsigned phaseCalls, otherPhaseCalls, startedDevices;

static VOID NTAPI normalPhase(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && irql == PASSIVE_LEVEL && entryReturning);
    assert(driver == &owner && context == &phaseCalls);
    assert(startedDevices == 2 && otherPhaseCalls >= 1);
    assert(count == ++phaseCalls && count >= 41 && count <= 42);
    if (count == 41) xpQueueReinit(driver, normalPhase, context);
}

static VOID NTAPI bootPhase(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && irql == PASSIVE_LEVEL && entryReturning);
    assert(driver == &owner && context == &phaseCalls);
    assert(startedDevices == 2);
    assert(count == ++phaseCalls && count <= 40);
    if (count < 40) xpQueueBootReinit(driver, bootPhase, context);
}

static NTSTATUS NTAPI bothPhases(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    DRIVER_OBJECT noExtension = {0};
    assert(driver == &owner && path && !phaseCalls && !entryReturning);
    xpQueueBootReinit(NULL, bootPhase, &phaseCalls);
    xpQueueBootReinit(&noExtension, bootPhase, &phaseCalls);
    xpQueueBootReinit(driver, NULL, &phaseCalls);
    xpQueueBootReinit(&other, bootPhase, &phaseCalls);
    irql = DISPATCH_LEVEL;
    xpQueueBootReinit(driver, bootPhase, &phaseCalls);
    irql = PASSIVE_LEVEL;
    rejectAllocation = 1;
    xpQueueBootReinit(driver, bootPhase, &phaseCalls);
    rejectAllocation = 0;
    assert(!liveCalls);
    xpQueueReinit(driver, normalPhase, &phaseCalls);
    xpQueueBootReinit(driver, bootPhase, &phaseCalls);
    assert(liveCalls == 2 && !phaseCalls);
    entryReturning = 1;
    return rejectEntry ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

static VOID NTAPI laterBoot(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && irql == PASSIVE_LEVEL && startedDevices == 2);
    assert(driver == &other && !context && count == 1 && phaseCalls == 1);
    ++otherPhaseCalls;
}

static VOID NTAPI laterNormal(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && irql == PASSIVE_LEVEL && startedDevices == 2);
    assert(driver == &other && !context && count == 2 && phaseCalls == 41);
    ++otherPhaseCalls;
    xpQueueBootReinit(driver, laterBoot, NULL);  /* The boot phase is over. */
}

static NTSTATUS NTAPI laterEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(driver == &other && path && !phaseCalls && !startedDevices);
    xpQueueReinit(driver, laterNormal, NULL);
    xpQueueBootReinit(driver, laterBoot, NULL);
    return STATUS_SUCCESS;
}

static void bootAndNormal(void)
{
    UNICODE_STRING path = {0};
    PDRIVER_OBJECT drivers[] = {&owner, &other};
    ownerExtension.Count = otherExtension.Count = 0;
    xpQueueBootReinit(&owner, bootPhase, &phaseCalls);
    assert(!liveCalls);
    entryReturning = 0;
    rejectEntry = 1;
    xpBeginStartup();
    assert(xpRunEntry(bothPhases, &owner, &path) == STATUS_UNSUCCESSFUL);
    xpEndStartupFor(drivers, 2);
    assert(!ownerExtension.Count && !phaseCalls && !liveCalls);
    entryReturning = rejectEntry = 0;
    xpBeginStartup();
    assert(xpRunEntry(bothPhases, &owner, &path) == STATUS_SUCCESS);
    assert(xpRunEntry(laterEntry, &other, &path) == STATUS_SUCCESS);
    xpFlushBeforeStartFor(drivers, 2);
    assert(!phaseCalls && !otherPhaseCalls && liveCalls == 4);
    ++startedDevices;
    assert(!phaseCalls && !otherPhaseCalls);
    ++startedDevices;
    xpEndStartupFor(drivers, 2);
    assert(ownerExtension.Count == 42 && phaseCalls == 42 && !liveCalls);
    assert(otherExtension.Count == 2 && otherPhaseCalls == 2);
    ownerExtension.Count = phaseCalls = 0;
    entryReturning = 0;
    assert(xpRunTestEntry(bothPhases, &owner, &path) == STATUS_SUCCESS);
    assert(ownerExtension.Count == 42 && phaseCalls == 42 && !liveCalls);
}

static unsigned deferredOrder;

static VOID NTAPI deferredOrderCall(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    assert(!locked && count == 1 && driver == context);
    assert(++deferredOrder == (driver == &owner ? 1 : 2));
    assert(startedDevices == (driver == &owner ? 0 : 2));
}

static NTSTATUS NTAPI deferredOrderEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(path && !deferredOrder && !startedDevices);
    if (driver == &owner) xpQueueReinit(driver, deferredOrderCall, driver);
    else xpQueueBootReinit(driver, deferredOrderCall, driver);
    return STATUS_SUCCESS;
}

static void normalBeforeUnrelatedBoot(void)
{
    UNICODE_STRING path = {0};
    ownerExtension.Count = otherExtension.Count = startedDevices = 0;
    xpBeginStartup();
    assert(xpRunEntry(deferredOrderEntry, &owner, &path) == STATUS_SUCCESS);
    assert(xpRunEntry(deferredOrderEntry, &other, &path) == STATUS_SUCCESS);
    xpFlushBeforeStartFor(NULL, 0);
    assert(deferredOrder == 1 && liveCalls == 1);
    startedDevices = 2;
    xpEndStartupFor(NULL, 0);
    assert(deferredOrder == 2 && !liveCalls);
}

static NTSTATUS NTAPI reloadEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    assert(path && !locked);
    xpQueueBootReinit(driver, laterBoot, NULL);
    assert(!liveCalls);
    return STATUS_SUCCESS;
}

static void refuseLateBoot(void)
{
    UNICODE_STRING path = {0};
    otherExtension.Count = 0;
    xpEndStartupFor(NULL, 0);
    assert(!xpReinitStartupDepth && !locked);
    assert(xpRunEntry(reloadEntry, &other, &path) == STATUS_SUCCESS);
    xpFlushReinit();
    assert(!otherExtension.Count && !liveCalls);
}

int main(void)
{
    zones();
    timers();
    startup();
    dependency();
    flushRetries();
    scopedFlush();
    dropPending();
    bootAndNormal();
    normalBeforeUnrelatedBoot();
    refuseLateBoot();
    puts("wdxp_step9_test: startup order, scoped boot and normal reinit, x86 zone bounds and NT 3.51 timer ABI passed");
    return 0;
}
