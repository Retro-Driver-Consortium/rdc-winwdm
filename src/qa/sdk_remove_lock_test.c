/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>
#include "wdm_remove_lock.h"
#include "../kernel/wdremovedbg.h"

typedef union {
    IO_REMOVE_LOCK Lock;
    ULONGLONG Alignment;
    unsigned char Bytes[WK_REMOVE_CHECKED_SIZE];
} LOCK_STORAGE;

static NTSTATUS exerciseLock(ULONG size)
{
    LOCK_STORAGE storage;
    PIO_REMOVE_LOCK lock = &storage.Lock;
    IoInitializeRemoveLockEx(lock, 0x6b4c6d52UL, 2, 7, size);
    if (IoAcquireRemoveLockEx(lock, lock, __FILE__, __LINE__, size) != STATUS_SUCCESS)
        return STATUS_INVALID_PARAMETER;
    if (IoAcquireRemoveLockEx(lock, &storage, __FILE__, __LINE__, size) != STATUS_SUCCESS)
        return STATUS_INVALID_PARAMETER;
    IoReleaseRemoveLockEx(lock, &storage, size);
    IoReleaseRemoveLockAndWaitEx(lock, lock, size);
    return IoAcquireRemoveLockEx(lock, lock, __FILE__, __LINE__, size);
}

#ifdef _MSC_VER
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    if (exerciseLock(WK_REMOVE_RETAIL_SIZE) != STATUS_DELETE_PENDING ||
        exerciseLock(WK_REMOVE_CHECKED_SIZE) != STATUS_DELETE_PENDING)
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}
#else
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int live, allocations, ticks, waits;
static int failAllocate, locked;
static PIO_REMOVE_LOCK waitingLock;
static int waitingTag;

PVOID ExAllocatePoolWithTag(ULONG pool, SIZE_T bytes, ULONG tag)
{
    assert(pool == NonPagedPool && tag == 0x6b4c6d52UL && !locked);
    ++allocations;
    if (failAllocate)
        return NULL;
    ++live;
    return malloc(bytes);
}

VOID ExFreePool(PVOID block)
{
    assert(block && live && !locked);
    --live;
    free(block);
}

ULONG KeQueryTimeIncrement(void) { return 100000; }

VOID KeQueryTickCount(PLARGE_INTEGER count)
{
    assert(!locked);
    count->QuadPart = ++ticks;
}

KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    (void)lock;
    assert(!locked);
    locked = 1;
    return PASSIVE_LEVEL;
}

VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    (void)lock;
    assert(locked && old == PASSIVE_LEVEL);
    locked = 0;
}

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    assert(type == SynchronizationEvent && !state);
    event->Header.SignalState = state;
}

LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    assert(increment == IO_NO_INCREMENT && !wait && !locked);
    event->Header.SignalState = 1;
    return 0;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                               BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    assert(reason == Executive && mode == KernelMode && !alertable && !timeout && !locked);
    assert(waitingLock && object == &waitingLock->Common.RemoveEvent);
    assert(waitingLock->Common.Removed && !waitingLock->Common.RemoveEvent.Header.SignalState);
    assert(live == 2);
    assert(IoAcquireRemoveLockEx(waitingLock, NULL, NULL, 0, WK_REMOVE_CHECKED_SIZE) == STATUS_DELETE_PENDING);
    IoReleaseRemoveLockEx(waitingLock, &waitingTag, WK_REMOVE_CHECKED_SIZE);
    assert(live == 1 && waitingLock->Common.RemoveEvent.Header.SignalState == 1);
    ++waits;
    return STATUS_SUCCESS;
}

int main(void)
{
    LOCK_STORAGE storage;
    PIO_REMOVE_LOCK lock = &storage.Lock;
    WK_REMOVE_DEBUG *debug = (WK_REMOVE_DEBUG *)(storage.Bytes + WK_REMOVE_RETAIL_SIZE);

    memset(&storage, 0x5a, sizeof(storage));
    IoInitializeRemoveLockEx(lock, 0, 0, 0, WK_REMOVE_RETAIL_SIZE - 1);
    assert(storage.Bytes[0] == 0x5a);
    IoInitializeRemoveLockEx(NULL, 0, 0, 0, WK_REMOVE_RETAIL_SIZE);
    assert(exerciseLock(WK_REMOVE_RETAIL_SIZE) == STATUS_DELETE_PENDING);
    assert(!allocations && !ticks && !waits);
    assert(exerciseLock(WK_REMOVE_CHECKED_SIZE) == STATUS_DELETE_PENDING);
    assert(allocations == 2 && ticks == 2 && !waits && !live);

    IoInitializeRemoveLockEx(lock, 0x6b4c6d52UL, 2, 7, WK_REMOVE_CHECKED_SIZE);
    assert(debug->Signature == WK_REMOVE_SIGNATURE && debug->HighWatermark == 7);
    assert(debug->MaxLockedTicks == 120000000000000ULL);
    failAllocate = 1;
    assert(IoAcquireRemoveLockEx(lock, NULL, NULL, 0, WK_REMOVE_CHECKED_SIZE) == STATUS_SUCCESS);
    assert(debug->LowMemory == 1 && !debug->Blocks);
    IoReleaseRemoveLockEx(lock, NULL, WK_REMOVE_CHECKED_SIZE);
    assert(!debug->LowMemory);
    failAllocate = 0;
    assert(IoAcquireRemoveLockEx(lock, &waitingTag, NULL, 0, WK_REMOVE_CHECKED_SIZE) == STATUS_SUCCESS);
    assert(IoAcquireRemoveLockEx(lock, lock, NULL, 0, WK_REMOVE_CHECKED_SIZE) == STATUS_SUCCESS);
    waitingLock = lock;
    IoReleaseRemoveLockAndWaitEx(lock, lock, WK_REMOVE_CHECKED_SIZE);
    assert(waits == 1 && !live && !debug->Blocks && !lock->Common.IoCount);
    puts("PASS: SDK remove locks with public kernel and HAL symbols");
    return 0;
}
#endif
