/* The 98-family primitives used by the portable WDM 6.00 tier.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stddef.h>
#include "wdm600.h"
#include "wdm600irq.h"
#include "wdmsvc.h"
#include "wkcc.h"

typedef struct WK_GUARDED_THREAD {
    struct WK_GUARDED_THREAD *Next;
    PKTHREAD Thread;
    ULONG Depth;
} WK_GUARDED_THREAD;

static WK_GUARDED_THREAD *guardedThreads;
static KSPIN_LOCK lookasideLock;

/* NTKERN provides the thread identity but no guarded region field. Keep
 * entries only for threads with a nonzero count, under the service lock. */
ULONG Wk600GuardedRegion(LONG change)
{
    KIRQL irql = WkSvcLock();
    PKTHREAD thread = KeGetCurrentThread();
    WK_GUARDED_THREAD **link = &guardedThreads;
    WK_GUARDED_THREAD *entry;
    ULONG depth = 0;

    while (*link && (*link)->Thread != thread) link = &(*link)->Next;
    entry = *link;
    if (!entry && change > 0) {
        entry = WkSvcAllocate(sizeof(*entry));
        if (entry) {
            entry->Thread = thread;
            entry->Depth = 0;
            entry->Next = NULL;
            *link = entry;
        }
    }
    if (entry) {
        if (change > 0) ++entry->Depth;
        else if (change < 0) --entry->Depth;
        depth = entry->Depth;
        if (!depth) {
            *link = entry->Next;
            WkSvcFree(entry);
        }
    }
    WkSvcUnlock(irql);
    return depth;
}

VOID Wk600InitializeGate(PKEVENT gate)
{
    KeInitializeEvent(gate, SynchronizationEvent, FALSE);
}

BOOLEAN Wk600TryMutex(PFAST_MUTEX mutex)
{
    KIRQL irql = WkSvcLock();
    BOOLEAN acquired = mutex->Count == 1;
    if (acquired) {
        mutex->Count = 0;
        mutex->Owner = KeGetCurrentThread();
    }
    WkSvcUnlock(irql);
    return acquired;
}

VOID FASTCALL Wk600AcquireMutex(PFAST_MUTEX mutex)
{
    KIRQL irql = WkSvcLock();
    BOOLEAN wait = mutex->Count != 1;
    if (wait) ++mutex->Contention;
    else mutex->Count = 0;
    WkSvcUnlock(irql);
    if (wait)
        KeWaitForSingleObject(&mutex->Event, Executive, KernelMode, FALSE, NULL);
    mutex->Owner = KeGetCurrentThread();
}

VOID FASTCALL Wk600ReleaseMutex(PFAST_MUTEX mutex)
{
    KIRQL irql = WkSvcLock();
    BOOLEAN wake = mutex->Contention != 0;
    mutex->Owner = NULL;
    if (wake) --mutex->Contention;
    else mutex->Count = 1;
    WkSvcUnlock(irql);
    if (wake) KeSetEvent(&mutex->Event, 0, FALSE);
}

VOID Wk600ReferenceObject(PVOID object) { ObfReferenceObject(object); }
VOID Wk600DereferenceObject(PVOID object) { ObfDereferenceObject(object); }
VOID Wk600QueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type) { ExQueueWorkItem(item, type); }

static VOID NTAPI signalDpc(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc;
    (void)first;
    (void)second;
    KeSetEvent((PKEVENT)context, 0, FALSE);
}

VOID NTAPI Wk600FlushQueuedDpcs(VOID)
{
    typedef VOID (NTAPI *SET_IMPORTANCE)(PKDPC, KDPC_IMPORTANCE);
    SET_IMPORTANCE setImportance = (SET_IMPORTANCE)Wk600LookupBase("KeSetImportanceDpc");
    KDPC dpc;
    KEVENT done;
    /* NTKERN runs the queue on one CPU. A low-importance sentinel waits
     * behind the queued DPCs. The WDK requires PASSIVE_LEVEL here. */
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    KeInitializeDpc(&dpc, signalDpc, &done);
    if (setImportance) setImportance(&dpc, LowImportance);
    if (KeInsertQueueDpc(&dpc, NULL, NULL))
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
}

static PVOID NTAPI allocateLookaside(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    typedef VOID (NTAPI *RAISE)(NTSTATUS);
    PVOID block = ExAllocatePoolWithTag((POOL_TYPE)(type & 7), bytes, tag);
    (void)list;
    if (!block && (type & WK_600_POOL_RAISE)) {
        RAISE raise = (RAISE)Wk600LookupBase("ExRaiseStatus");
        if (raise) raise(STATUS_INSUFFICIENT_RESOURCES);
    }
    return block;
}

typedef VOID (NTAPI *WK_LOOKASIDE_FREE)(PVOID block, PVOID list);

static VOID NTAPI freeLookaside(PVOID block, PVOID list)
{
    (void)list;
    ExFreePool(block);
}

VOID Wk600InitLookaside(PVOID storage, ULONG type, PVOID allocate, PVOID release,
    SIZE_T size, ULONG tag, USHORT depth)
{
    PGENERAL_LOOKASIDE list = (PGENERAL_LOOKASIDE)storage;
    ULONG i;
    /* WDK 7.1 wdm.h: GENERAL_LOOKASIDE_POOL inline allocation fields. */
    WK_STATIC_ASSERT(sizeof(GENERAL_LOOKASIDE) == 72);
    WK_STATIC_ASSERT(offsetof(GENERAL_LOOKASIDE, Allocate) == 40);
    for (i = 0; i < sizeof(*list); ++i) ((PUCHAR)list)[i] = 0;
    list->Type = (POOL_TYPE)type;
    list->Tag = tag;
    list->Size = size < sizeof(SINGLE_LIST_ENTRY) ? sizeof(SINGLE_LIST_ENTRY) : size;
    list->Depth = 4;
    list->MaximumDepth = depth ? depth : 256;
    list->Allocate = (PALLOCATE_FUNCTION)(allocate ? allocate : (PVOID)allocateLookaside);
    list->Free = (PFREE_FUNCTION)(release ? release : (PVOID)freeLookaside);
}

VOID Wk600EmptyLookaside(PVOID storage)
{
    PGENERAL_LOOKASIDE list = (PGENERAL_LOOKASIDE)storage;
    PSINGLE_LIST_ENTRY entry;
    while ((entry = ExInterlockedPopEntrySList(&list->ListHead, &lookasideLock)) != NULL)
        ((WK_LOOKASIDE_FREE)list->Free)(entry, storage);
}

NTSTATUS NTAPI Wk600ConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY processors, BOOLEAN floatingSave)
{
    return IoConnectInterrupt(result, routine, context, lock, vector, irql, synchronize,
                              mode, share, processors, floatingSave);
}

VOID NTAPI Wk600DisconnectInterrupt(PKINTERRUPT object) { IoDisconnectInterrupt(object); }

/* The native PDO query exposes boot resources only. The translated current
 * allocation belongs to the device's start IRP. Use CONNECT_FULLY_SPECIFIED
 * with the interrupt from that IRP when attaching on this backend. */
NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line)
{
    (void)line;
    return pdo ? STATUS_NOT_SUPPORTED : (NTSTATUS)0xc0000225UL; /* STATUS_NOT_FOUND */
}

PVOID NTAPI WkW600AllocateContiguous(SIZE_T bytes, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    PHYSICAL_ADDRESS start;
    ULONGLONG first, last, span;
    PVOID memory;

    if (!bytes || cache != MmCached || high.QuadPart < 0 || low.QuadPart < 0 || boundary.QuadPart < 0)
        return NULL;
    if (high.QuadPart > 0xffffffffUL) high.QuadPart = 0xffffffffUL;
    memory = MmAllocateContiguousMemory(bytes, high);
    if (!memory) return NULL;
    start = MmGetPhysicalAddress(memory);
    first = (ULONGLONG)start.QuadPart;
    last = first + bytes - 1;
    span = (ULONGLONG)boundary.QuadPart;
    if (first < (ULONGLONG)low.QuadPart || last < first || last > (ULONGLONG)high.QuadPart ||
        (span && ((span & (span - 1)) || ((first ^ last) & ~(span - 1))))) {
        MmFreeContiguousMemory(memory);
        return NULL;
    }
    return memory;
}
