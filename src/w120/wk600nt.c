/* NT primitives for the portable WDM 6.00 supplement (record 0088).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stddef.h>
#include "../kernel/wdm600.h"
#include "../kernel/wdm600irq.h"
#include "../kernel/wdmsvc.h"

#define WK600_TAG 0x30366b77UL

#ifndef _WIN64
/* The 2000 DDK names the list entry SINGLE_LIST_ENTRY only (the XP kits add the
 * SLIST names; the x86 stubs are built against the 2000 DDK, record 0088). */
typedef SINGLE_LIST_ENTRY SLIST_ENTRY, *PSLIST_ENTRY;
#endif
#define WK600_THREAD_SLOTS 64

typedef PVOID (NTAPI *WK_LOOKUP)(const char *);
typedef VOID (NTAPI *WK_REGION)(VOID);
typedef BOOLEAN (NTAPI *WK_APC_QUERY)(VOID);
typedef BOOLEAN (NTAPI *WK_THREAD_EXITING)(PETHREAD);
typedef ULONG (NTAPI *WK_ACTIVE_COUNT)(PKAFFINITY);
typedef ULONG (NTAPI *WK_MAXIMUM_COUNT)(VOID);
typedef VOID (NTAPI *WK_TARGET_DPC)(PKDPC, CCHAR);
typedef NTSTATUS (NTAPI *WK_EXPAND)(WK_600_CALLOUT, PVOID, SIZE_T);
typedef NTSTATUS (NTAPI *WK_ACTIVITY)(ULONG, GUID *);
typedef ULONGLONG (NTAPI *WK_CLOCK)(VOID);
typedef ULONG (NTAPI *WK_IO_ACTIVE)(PHYSICAL_ADDRESS, SIZE_T);
typedef PSLIST_ENTRY (FASTCALL *WK_FLUSH_SLIST)(PSLIST_HEADER);
typedef VOID (NTAPI *WK_LOOKASIDE_FREE)(PVOID, PVOID);
typedef VOID (FASTCALL *WK_FAST_MUTEX_OP)(PFAST_MUTEX);
typedef BOOLEAN (NTAPI *WK_RESOURCES)(PDEVICE_OBJECT, const CM_RESOURCE_LIST **, PULONG);

typedef struct {
    GUID Format;
    ULONG Id;
} WK_PROPERTY_KEY;

typedef NTSTATUS (NTAPI *WK_INTERFACE_PROPERTY)(PUNICODE_STRING,
    const WK_PROPERTY_KEY *, ULONG, ULONG, ULONG, PVOID, PULONG, PULONG);

/* Resolve at PASSIVE_LEVEL before publishing the adopted image. Several
 * portable callers need these addresses at DISPATCH_LEVEL or above. */
#define WK_BASE_NAMES(X) \
    X(EtwActivityIdControl) \
    X(ExAcquireFastMutexUnsafe) \
    X(ExAcquireResourceExclusiveLite) \
    X(ExAcquireResourceSharedLite) \
    X(ExAcquireSharedWaitForExclusive) \
    X(ExInterlockedFlushSList) \
    X(ExpInterlockedFlushSList) \
    X(ExReleaseFastMutexUnsafe) \
    X(ExSetResourceOwnerPointer) \
    X(IoGetDeviceInterfacePropertyData) \
    X(IoGetDeviceProperty) \
    X(IoGetStackLimits) \
    X(IoOpenDeviceInterfaceRegistryKey) \
    X(IoOpenDeviceRegistryKey) \
    X(IoSizeofWorkItem) \
    X(KdDebuggerNotPresent) \
    X(KeAreAllApcsDisabled) \
    X(KeAreApcsDisabled) \
    X(KeBugCheckEx) \
    X(KeEnterCriticalRegion) \
    X(KeEnterGuardedRegion) \
    X(KeExpandKernelStackAndCallout) \
    X(KeFlushQueuedDpcs) \
    X(KeGetCurrentIrql) \
    X(KeInitializeDpc) \
    X(KeLeaveCriticalRegion) \
    X(KeLeaveGuardedRegion) \
    X(KeLowerIrql) \
    X(KeQueryActiveProcessorCount) \
    X(KeQueryActiveProcessors) \
    X(KeQueryMaximumProcessorCount) \
    X(KeQueryUnbiasedInterruptTime) \
    X(KeRaiseIrqlToDpcLevel) \
    X(KeSetTargetProcessorDpc) \
    X(KeSetTimerEx) \
    X(ExAllocatePoolWithTag) \
    X(MmAllocatePagesForMdl) \
    X(MmFreePagesFromMdl) \
    X(MmMapLockedPagesSpecifyCache) \
    X(MmUnmapLockedPages) \
    X(MmAllocateContiguousMemorySpecifyCache) \
    X(MmIsIoSpaceActive) \
    X(PoSetDeviceBusy) \
    X(PsIsThreadTerminating) \
    X(RtlGUIDFromString) \
    X(ZwClose) \
    X(ZwDeleteValueKey) \
    X(ZwQueryValueKey) \
    X(ZwSetValueKey)

#define WK_ADDRESS_SLOT(name) static PVOID Base_##name;
WK_BASE_NAMES(WK_ADDRESS_SLOT)
#undef WK_ADDRESS_SLOT

static WK_LOOKUP systemLookup;
static WK_RESOURCES translatedResources;
static KSPIN_LOCK serviceLock;
static KAFFINITY bootMask;
static ULONG bootCount;
static BOOLEAN debuggerAbsent = TRUE;

typedef struct {
    PETHREAD Thread;
    ULONG Guarded;
    ULONG Critical;
} WK_REGION_ENTRY;

typedef struct {
    PETHREAD Thread;
    GUID Id;
} WK_ACTIVITY_ENTRY;

static WK_REGION_ENTRY regions[WK600_THREAD_SLOTS];
static WK_ACTIVITY_ENTRY activities[WK600_THREAD_SLOTS];
static const GUID emptyActivity = { 0 };

static BOOLEAN sameName(const char *left, const char *right)
{
    while (*left && *left == *right) {
        ++left;
        ++right;
    }
    return (BOOLEAN)(*left == *right);
}

static KIRQL currentIrql(VOID)
{
#ifdef _WIN64
    return KeGetCurrentIrql();
#else
    return ((KIRQL (NTAPI *)(VOID))Base_KeGetCurrentIrql)();
#endif
}

#ifndef _WIN64
/* The x86 lock's IRQL routines, kept from the first lookup for the stub's
 * lifetime: the work lock is taken after the last backend release clears
 * the cache below (a work item queued when no adopted image is left, which
 * is then refused); they are the system's own, or on 2000 those of
 * WKW120.SYS, which this stub imports from and so keeps mapped. */
static PVOID lockRaise, lockLower;

/* The offset of the current thread's KernelApcDisable on Windows 2000, or 0.
 * 2000 exports no KeAreApcsDisabled. The field is what the system's own
 * KeEnterCriticalRegion, KeLeaveCriticalRegion and kernel-mutex waits
 * count. The probe runs once, at load (Wk600NtSetLookup at PASSIVE_LEVEL): it
 * takes 0xD0 only when the loaded kernel image says it is Windows 2000 (5.0),
 * the system's KeEnterCriticalRegion lies with all 13 bytes inside an
 * executable, non-discardable section of that image, and those bytes are
 * exactly "mov eax, fs:[124h]; dec dword ptr [eax+0D0h]; ret" (read in the
 * 2000 RTM, SP3 and SP4 kernels; record 0088, section 4.2). A rewritten or
 * hooked entry, another kernel, or XP and later (which export their own
 * KeAreApcsDisabled) leave 0. */
static ULONG apcDisableOffset;
#if defined(_M_IX86)
/* The Windows 2000 flush's marker routine (flushLegacyDpcQueues), built at
 * the first load that finds no KeFlushQueuedDpcs and never freed. */
static UCHAR *barrierThunk;
static VOID buildBarrierThunk(VOID);
#endif

#include "../kernel/wkmodquery.h"

typedef struct {
    HANDLE Section;
    PVOID MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    UCHAR FullPathName[256];
} WK_MODULE_ENTRY;
typedef struct {
    ULONG Count;
    WK_MODULE_ENTRY Modules[1];
} WK_MODULE_LIST;

static ULONG peU16(const UCHAR *p) { return p[0] | (ULONG)p[1] << 8; }
static ULONG peU32(const UCHAR *p) { return peU16(p) | peU16(p + 2) << 16; }

/* Whether ENTRY's 13 bytes lie in an executable, non-discardable section of
 * the 2000 kernel image at BASE (SIZE bytes, headers resident). */
static BOOLEAN inKernel2000Code(const UCHAR *base, ULONG size, const UCHAR *entry)
{
    ULONG pe, sections, count, optional, i, rva;
    if (!base || size < 0x400 || entry < base || (ULONG_PTR)(entry - base) > size - 13) return FALSE;
    rva = (ULONG)(entry - base);
    if (peU16(base) != 0x5A4D) return FALSE;
    pe = peU32(base + 0x3C);
    if (pe > 0x1000 || pe + 24 + 0x60 > size || peU32(base + pe) != 0x4550 || peU16(base + pe + 4) != 0x14C)
        return FALSE;
    count = peU16(base + pe + 6);
    optional = peU16(base + pe + 20);
    if (peU16(base + pe + 24) != 0x10B || optional < 0x60) return FALSE;
    if (peU16(base + pe + 24 + 40) != 5 || peU16(base + pe + 24 + 42) != 0) return FALSE;
    sections = pe + 24 + optional;
    if (count > 96 || sections + count * 40 > size || sections + count * 40 > 0x1000) return FALSE;
    for (i = 0; i < count; ++i) {
        const UCHAR *h = base + sections + i * 40;
        ULONG span = peU32(h + 8), va = peU32(h + 12), flags = peU32(h + 36);
        if (rva >= va && rva - va <= span && span - (rva - va) >= 13)
            return (flags & 0x20000000) && !(flags & 0x02000000);
    }
    return FALSE;
}

static ULONG kernelApcDisableOffset(PVOID (NTAPI *lookup)(const char *))
{
    static const UCHAR body[13] = { 0x64, 0xA1, 0x24, 0x01, 0x00, 0x00, 0xFF, 0x88, 0xD0, 0x00, 0x00, 0x00, 0xC3 };
    WK_MODQUERY_ROUTINE query;
    WK_MODULE_LIST *list;
    const UCHAR *entry = (const UCHAR *)Base_KeEnterCriticalRegion;
    ULONG bytes = 0, offset = 0, i;
    NTSTATUS status;

    if (!lookup || !entry || !Base_KeGetCurrentIrql || currentIrql() != PASSIVE_LEVEL) return 0;
    query = (WK_MODQUERY_ROUTINE)lookup("ZwQuerySystemInformation");
    if (!query) return 0;
    /* Sized with a buffer that holds the count, re-read a bounded number of times (record 0124). */
    list = (WK_MODULE_LIST *)WkModQueryList(query, (ULONG)offsetof(WK_MODULE_LIST, Modules), WK600_TAG, &bytes, &status);
    if (!list) return 0;
    /* The first module is the kernel. */
    if (list->Count && bytes >= sizeof(WK_MODULE_LIST) &&
        inKernel2000Code((const UCHAR *)list->Modules[0].ImageBase, list->Modules[0].ImageSize, entry)) {
        for (i = 0; i < sizeof(body) && entry[i] == body[i]; ++i) {}
        if (i == sizeof(body)) offset = 0xD0;
    }
    ExFreePool(list);
    return offset;
}
#endif

KIRQL WkSvcLock(VOID)
{
#ifdef _WIN64
    return KeAcquireSpinLockRaiseToDpc(&serviceLock);
#else
    KIRQL old = ((KIRQL (NTAPI *)(VOID))lockRaise)();
    KeAcquireSpinLockAtDpcLevel(&serviceLock);
    return old;
#endif
}

VOID WkSvcUnlock(KIRQL old)
{
#ifdef _WIN64
    KeReleaseSpinLock(&serviceLock, old);
#else
    KeReleaseSpinLockFromDpcLevel(&serviceLock);
    ((VOID (NTAPI *)(KIRQL))lockLower)(old);
#endif
}

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name))
{
    ULONG i;

    /* A NULL lookup tears down the cache after all supplement callers drain. */
    if (!lookup) {
        for (i = 0; i < WK600_THREAD_SLOTS; ++i) {
            if (activities[i].Thread)
                ObDereferenceObject(activities[i].Thread);
            activities[i].Thread = NULL;
            regions[i].Thread = NULL;
            regions[i].Guarded = regions[i].Critical = 0;
        }
        translatedResources = NULL;
    } else {
        /* WDK 7.1 ntddk.h: the legacy active-mask query is limited to
         * APC_LEVEL on XP and Server 2003. Cache its load-time result. */
        bootMask = KeQueryActiveProcessors();
        /* The count of the active processors (the data cell KeNumberProcessors is a pointer to the
         * count in the 2000 DDK's declaration and the count itself in WDK 7.1's, and the stub is
         * built on both; the mask is the same on both; reading 0088 on XP). */
        {
            KAFFINITY bits = bootMask;
            for (bootCount = 0; bits; bits &= bits - 1) ++bootCount;
        }
    }
#define WK_LOAD_ADDRESS(name) Base_##name = lookup ? lookup(#name) : NULL;
#if defined(_M_IX86) && !defined(WK_HOST_TEST)
    /* The x86 user-mode ceiling tracks the system's address-space split. */
    if (lookup) {
        PVOID const *highest = lookup("MmHighestUserAddress");
        if (highest) Wk600BadPointer = (PVOID)((ULONG_PTR)*highest + 1);
    }
#endif

    WK_BASE_NAMES(WK_LOAD_ADDRESS)
#undef WK_LOAD_ADDRESS
#ifndef _WIN64
    apcDisableOffset = kernelApcDisableOffset(lookup);
    /* Both or neither, before Wk600NtReady lets a stub publish its hooks. */
    if (!lockRaise && Base_KeRaiseIrqlToDpcLevel && Base_KeLowerIrql) {
        lockRaise = Base_KeRaiseIrqlToDpcLevel;
        lockLower = Base_KeLowerIrql;
    }
#endif
#if defined(_M_IX86)
    if (lookup && !Base_KeFlushQueuedDpcs && !barrierThunk) buildBarrierThunk();
#endif
    systemLookup = lookup;
}

/* Include the primitives the portable DPC, stack-limit and resource
 * wrappers call unconditionally. Both Windows 2000 service-pack catalogs
 * have them, and WKW120.SYS's level 1 lookup passes through those exports. */
BOOLEAN Wk600NtReady(VOID)
{
    return systemLookup &&
#ifndef _WIN64
        Base_KeGetCurrentIrql && Base_KeRaiseIrqlToDpcLevel && Base_KeLowerIrql &&
        Base_ExInterlockedFlushSList &&
        (Base_KeFlushQueuedDpcs || Base_KeSetTargetProcessorDpc) &&
#if defined(_M_IX86)
        (Base_KeFlushQueuedDpcs || barrierThunk) &&
#endif
#else
        Base_ExpInterlockedFlushSList && Base_KeFlushQueuedDpcs &&
#endif
        Base_ExAcquireFastMutexUnsafe && Base_ExReleaseFastMutexUnsafe &&
        Base_KeEnterCriticalRegion && Base_KeLeaveCriticalRegion &&
        Base_KeInitializeDpc && Base_IoGetStackLimits &&
        Base_ExAcquireResourceExclusiveLite && Base_ExAcquireResourceSharedLite &&
        Base_ExAcquireSharedWaitForExclusive;
}

PVOID Wk600LookupBase(const char *name)
{
    if (!name) return NULL;
    if (sameName(name, "KeGetCurrentIrql")) return (PVOID)currentIrql;
    if (sameName(name, "KdDebuggerNotPresent"))
        return Base_KdDebuggerNotPresent ? Base_KdDebuggerNotPresent : &debuggerAbsent;
#define WK_FIND_ADDRESS(symbol) if (sameName(name, #symbol)) return Base_##symbol;
    WK_BASE_NAMES(WK_FIND_ADDRESS)
#undef WK_FIND_ADDRESS
    return systemLookup && currentIrql() == PASSIVE_LEVEL ? systemLookup(name) : NULL;
}

PVOID WkSvcAllocate(ULONG bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK600_TAG);
}

void *WkRtlAllocate(unsigned long bytes)
{
    return ExAllocatePoolWithTag(PagedPool, bytes, WK600_TAG);
}

VOID WkSvcFree(PVOID block) { ExFreePool(block); }

void WkRtlPureCall(void)
{
    KeBugCheckEx(0x1e, 0, 0, 0, 0); /* KMODE_EXCEPTION_NOT_HANDLED */
}

ULONG WkSvcTimeIncrement(VOID) { return KeQueryTimeIncrement(); }

NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    return IoGetDeviceProperty(pdo, DevicePropertyDeviceDescription, bytes, buffer, needed);
}

VOID Wk600ReferenceObject(PVOID object) { ObReferenceObject(object); }
VOID Wk600DereferenceObject(PVOID object) { ObDereferenceObject(object); }
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver) { Wk600ReferenceObject(driver); return TRUE; }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { Wk600DereferenceObject(driver); }
VOID Wk600QueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    ExQueueWorkItem(item, type);
}

/* The kernel's ObfDereferenceObject, which the worker entry jumps to. */
PVOID Wk600NtDereference;

/* The system worker's routine for the portable items of an adopting stub
 * (kernel/wdm600.h, Wk600SetImageHolds). Wk600RunWorkItem runs the item and
 * answers the reference still owed, never NULL; the entry then jumps to the
 * kernel's dereference with the worker's own return address, so that no
 * instruction of the stub runs after that drop, which may be the one that
 * deletes the adopted driver object and unloads the stub: an item queued
 * against another driver's device holds only that driver, and these
 * kernels have no deferred-delete dereference (record 0088). */
#if defined(_MSC_VER) && defined(_M_IX86)
static __declspec(naked) VOID NTAPI workEntry(PVOID parameter)
{
    __asm {
        push dword ptr [esp + 4]
        call Wk600RunWorkItem
        mov ecx, eax
        pop edx
        mov [esp], edx
        jmp dword ptr [Wk600NtDereference]
    }
}
#elif defined(_MSC_VER)
VOID Wk600NtWorkEntryX64(PVOID parameter);     /* wk600nt64.asm */
#define workEntry Wk600NtWorkEntryX64
#else
/* Host builds: the same drop, made on return. */
static VOID NTAPI workEntry(PVOID parameter)
{
    ObDereferenceObject(Wk600RunWorkItem(parameter));
}
#endif

PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID)
{
    Wk600NtDereference = (PVOID)ObfDereferenceObject;
    return (PWORKER_THREAD_ROUTINE)workEntry;
}

ULONG Wk600WorkLock(VOID) { return WkSvcLock(); }
VOID Wk600WorkUnlock(ULONG token) { WkSvcUnlock((KIRQL)token); }
VOID Wk600SignalWork(VOID) { }
BOOLEAN Wk600WorkerAvailable(VOID)
{
    /* The NT executive does not expose direct handoff to a waiting worker. */
    return FALSE;
}

ULONG Wk600ReportedLevel(VOID) { return 0x600; }

ULONGLONG Wk600InterruptTime(VOID)
{
    WK_CLOCK unbiased = (WK_CLOCK)Base_KeQueryUnbiasedInterruptTime;
    /* The legacy clock cannot subtract time spent asleep. */
    return unbiased ? unbiased() : KeQueryInterruptTime();
}

static ULONG regionCount(BOOLEAN guarded, LONG change)
{
    PETHREAD thread = PsGetCurrentThread();
    WK_REGION_ENTRY *entry = NULL, *empty = NULL;
    ULONG i, depth = 0;
    KIRQL old = WkSvcLock();

    for (i = 0; i < WK600_THREAD_SLOTS; ++i) {
        if (regions[i].Thread == thread) {
            entry = &regions[i];
            break;
        }
        if (!regions[i].Thread && !empty) empty = &regions[i];
    }
    if (!entry && empty && change > 0) {
        entry = empty;
        entry->Thread = thread;
    }
    if (entry) {
        PULONG count = guarded ? &entry->Guarded : &entry->Critical;
        if (change > 0) ++*count;
        if (change < 0 && *count) --*count;
        depth = *count;
        if (!entry->Guarded && !entry->Critical) entry->Thread = NULL;
    }
    WkSvcUnlock(old);
    return depth;
}

ULONG Wk600CriticalRegion(LONG change)
{
    WK_APC_QUERY query = (WK_APC_QUERY)Base_KeAreApcsDisabled;
    if (change > 0) KeEnterCriticalRegion();
    if (change < 0) KeLeaveCriticalRegion();
    return !change && query ? query() : regionCount(FALSE, change);
}

/* KeAreApcsDisabled as wdm600.c serves it (normal kernel APCs; IRQL is not
 * read): on x86 2000, once the load probe found the field, the current
 * thread's KernelApcDisable, so a critical region or kernel mutex entered
 * outside the supplement is seen; else the routine the lookup gives (the
 * system's own on XP and later; on 2000 WKW120.SYS's, which reads IRQL
 * alone), else the supplement's critical regions. wdm600.c adds the
 * supplement's guarded regions. */
BOOLEAN NTAPI Wk600NormalApcsDisabled(VOID)
{
#ifndef _WIN64
    ULONG offset = apcDisableOffset;
    if (offset)
        return *(volatile LONG *)((PUCHAR)KeGetCurrentThread() + offset) != 0;
#endif
    return Wk600CriticalRegion(0) != 0;
}

ULONG Wk600GuardedRegion(LONG change)
{
    WK_REGION enter = (WK_REGION)Base_KeEnterGuardedRegion;
    WK_REGION leave = (WK_REGION)Base_KeLeaveGuardedRegion;
    WK_APC_QUERY query = (WK_APC_QUERY)Base_KeAreAllApcsDisabled;
    ULONG depth;

    /* Windows 2000 and XP have only critical regions. Normal kernel APCs
     * are deferred and special kernel APCs can still run. The shadow count
     * describes the supplement's regions and can omit entries when the table
     * fills. */
    if (change > 0) {
        if (enter && leave) enter();
        else KeEnterCriticalRegion();
    }
    depth = regionCount(TRUE, change);
    if (change < 0) {
        if (enter && leave) leave();
        else KeLeaveCriticalRegion();
    }
    if (!change && enter && leave && query) return query();
    return depth;
}

/* The portable initializer uses the FAST_MUTEX fields from WDK 7.1 wdm.h. */
VOID Wk600InitializeGate(PKEVENT gate)
{
    KeInitializeEvent(gate, SynchronizationEvent, FALSE);
}

VOID FASTCALL Wk600AcquireMutex(PFAST_MUTEX mutex)
{
    ((WK_FAST_MUTEX_OP)Base_ExAcquireFastMutexUnsafe)(mutex);
}

VOID FASTCALL Wk600ReleaseMutex(PFAST_MUTEX mutex)
{
    ((WK_FAST_MUTEX_OP)Base_ExReleaseFastMutexUnsafe)(mutex);
}

BOOLEAN Wk600TryMutex(PFAST_MUTEX mutex)
{
    /* Claim the same count used by the unsafe fast-mutex operations.
     * ExTryToAcquireFastMutex would raise IRQL and require a safe release. */
    if (InterlockedCompareExchange(&mutex->Count, 0, 1) != 1) return FALSE;
    mutex->Owner = KeGetCurrentThread();
    return TRUE;
}

NTSTATUS Wk600ExpandStack(WK_600_CALLOUT routine, PVOID argument, SIZE_T bytes)
{
    WK_EXPAND expand = (WK_EXPAND)Base_KeExpandKernelStackAndCallout;
    SIZE_T remaining;

    if (!routine) return STATUS_INVALID_PARAMETER;
    if (currentIrql() > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (expand) return expand(routine, argument, bytes);

    /* The XP path can call on the existing stack with room for its own
     * call frame. It cannot grow the stack. See WDK 7.1 wdm.h. */
    remaining = IoGetRemainingStackSize();
    if (remaining <= 256 || bytes > remaining - 256)
        return STATUS_INSUFFICIENT_RESOURCES;
    routine(argument);
    return STATUS_SUCCESS;
}

NTSTATUS Wk600ThreadActivity(PVOID previous, const VOID *next)
{
    WK_ACTIVITY native = (WK_ACTIVITY)Base_EtwActivityIdControl;
    WK_THREAD_EXITING exiting = (WK_THREAD_EXITING)Base_PsIsThreadTerminating;
    GUID before = emptyActivity, after = emptyActivity;
    WK_ACTIVITY_ENTRY *slot = NULL, *empty = NULL;
    PETHREAD thread, released[WK600_THREAD_SLOTS];
    ULONG i, count = 0;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    BOOLEAN set;

    if (!previous && !next) return STATUS_INVALID_PARAMETER;
    if (currentIrql() > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (next) after = *(const GUID *)next;
    if (native) {
        /* WDK 7.1 etwtypes.h: GET_ID, SET_ID and GET_SET_ID. */
        status = native(previous ? (next ? 4 : 1) : 2, &after);
        if (NT_SUCCESS(status) && previous) *(GUID *)previous = after;
        return status;
    }

    /* XP activity IDs are private to the supplement. Referenced thread
     * objects prevent recycled thread addresses from inheriting an ID. */
    set = (BOOLEAN)(next &&
        RtlCompareMemory(&after, &emptyActivity, sizeof(after)) != sizeof(after));
    thread = PsGetCurrentThread();
    old = WkSvcLock();
    for (i = 0; i < WK600_THREAD_SLOTS; ++i) {
        WK_ACTIVITY_ENTRY *entry = &activities[i];
        if (entry->Thread == thread) {
            slot = entry;
            continue;
        }
        if (entry->Thread && exiting && exiting(entry->Thread)) {
            released[count++] = entry->Thread;
            entry->Thread = NULL;
        }
        if (!entry->Thread && !empty) empty = entry;
    }
    if (slot) before = slot->Id;
    if (set) {
        if (!slot && empty) {
            slot = empty;
            ObReferenceObject(thread);
            slot->Thread = thread;
        }
        if (slot) slot->Id = after;
        else status = STATUS_INSUFFICIENT_RESOURCES;
    } else if (next && slot) {
        released[count++] = slot->Thread;
        slot->Thread = NULL;
    }
    WkSvcUnlock(old);
    for (i = 0; i < count; ++i) ObDereferenceObject(released[i]);
    if (NT_SUCCESS(status) && previous) *(GUID *)previous = before;
    return status;
}

ULONG Wk600IoSpaceActive(LARGE_INTEGER start, SIZE_T bytes)
{
    WK_IO_ACTIVE active = (WK_IO_ACTIVE)Base_MmIsIoSpaceActive;
    /* XP provides no query for the memory manager's existing I/O mappings. */
    return active && bytes ? active(start, bytes) : FALSE;
}

NTSTATUS Wk600InterfaceProperty(PUNICODE_STRING link, ULONG id, ULONG size,
    PVOID data, PULONG required)
{
    WK_INTERFACE_PROPERTY get = (WK_INTERFACE_PROPERTY)Base_IoGetDeviceInterfacePropertyData;
    WK_PROPERTY_KEY key = {
        { 0x026e516e, 0xb814, 0x414b, { 0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22 } }, 0
    };
    ULONG type;

    if (!link || !required || (size && !data)) return STATUS_INVALID_PARAMETER;
    *required = 0;
    if (currentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    /* The portable code opens the device or interface key for friendly
     * names. Those keys provide no documented enabled-state or class query. */
    if (!get || (id != 3 && id != 4)) return STATUS_NOT_SUPPORTED;
    key.Id = id;
    return get(link, &key, 0, 0, size, data, required, &type);
}

static PVOID NTAPI allocateLookaside(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    (void)list;
    return ExAllocatePoolWithTag(type, bytes, tag);
}

static VOID NTAPI freeLookaside(PVOID block, PVOID list)
{
    (void)list;
    ExFreePool(block);
}

VOID Wk600InitLookaside(PVOID storage, ULONG type, PVOID allocate, PVOID release,
    SIZE_T size, ULONG tag, USHORT depth)
{
    PGENERAL_LOOKASIDE list = storage;

    /* WDK 7.1 wdm.h: the EX list shares this prefix. The XP fallback
     * uses a private cache with a fixed depth and no system registration. */
    ExInitializeSListHead(&list->ListHead);
    list->Depth = depth ? depth : 4;
    list->MaximumDepth = list->Depth;
    list->TotalAllocates = list->AllocateMisses = 0;
    list->TotalFrees = list->FreeMisses = 0;
    list->Type = (POOL_TYPE)type;
    list->Tag = tag;
    list->Size = (ULONG)(size < sizeof(SLIST_ENTRY) ? sizeof(SLIST_ENTRY) :
        (size > MAXULONG ? MAXULONG : size));
    list->Allocate = (PALLOCATE_FUNCTION)(allocate ? allocate : (PVOID)allocateLookaside);
    list->Free = (PFREE_FUNCTION)(release ? release : (PVOID)freeLookaside);
}

VOID Wk600EmptyLookaside(PVOID storage)
{
    PGENERAL_LOOKASIDE list = storage;
    WK_LOOKASIDE_FREE release = (WK_LOOKASIDE_FREE)list->Free;
#ifdef _WIN64
    WK_FLUSH_SLIST flush = (WK_FLUSH_SLIST)Base_ExpInterlockedFlushSList;
#else
    WK_FLUSH_SLIST flush = (WK_FLUSH_SLIST)Base_ExInterlockedFlushSList;
#endif
    PSLIST_ENTRY entry = flush(&list->ListHead);

    while (entry) {
        PSLIST_ENTRY next = entry->Next;
        release(entry, storage);
        entry = next;
    }
}

#if !defined(_WIN64) && !defined(_M_IX86)
static VOID NTAPI signalDpcBarrier(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc;
    (void)first;
    (void)second;
    KeSetEvent((PKEVENT)context, 0, FALSE);
}
#endif
#ifndef _WIN64

/* The marker's routine signals the flush from inside itself, so with a
 * routine of this image the processor that ran it may still be returning
 * through the image when the flush returns, and a caller may unload the
 * image then. On x86 the routine is a thunk in nonpaged pool that calls
 * KeSetEvent(context, 0, FALSE) and returns to the kernel: once the event
 * is signalled only the thunk's own return is left, and the thunk is never
 * freed (one per load of an image, built when the backend is set up).
 * Windows 2000 does not mark pool no-execute, and only
 * a system without KeFlushQueuedDpcs, which is 2000, runs this path.
 *
 *   8B 44 24 08        mov eax, [esp + 8]      ; DeferredContext
 *   6A 00              push 0                  ; Wait = FALSE
 *   6A 00              push 0                  ; Increment = 0
 *   50                 push eax                ; Event
 *   FF 15 <slot>       call dword ptr [slot]   ; KeSetEvent, stdcall
 *   C2 10 00           ret 16                  ; the DPC routine's 4 arguments
 *   CC CC              int 3, padding to the slot
 *   <slot>             the address of KeSetEvent
 */
#define WK_BARRIER_CODE 20
#define WK_BARRIER_BYTES (WK_BARRIER_CODE + 4)

VOID Wk600BuildBarrierThunk(UCHAR *code, ULONG slotAddress, ULONG setEvent)
{
    static const UCHAR head[] = { 0x8B, 0x44, 0x24, 0x08, 0x6A, 0x00, 0x6A, 0x00, 0x50, 0xFF, 0x15 };
    static const UCHAR tail[] = { 0xC2, 0x10, 0x00 };
    ULONG i;

    for (i = 0; i < sizeof(head); ++i) code[i] = head[i];
    for (i = 0; i < 4; ++i) code[sizeof(head) + i] = (UCHAR)(slotAddress >> (8 * i));
    for (i = 0; i < sizeof(tail); ++i) code[sizeof(head) + 4 + i] = tail[i];
    for (i = sizeof(head) + 4 + sizeof(tail); i < WK_BARRIER_CODE; ++i) code[i] = 0xCC;   /* int 3, never reached */
    for (i = 0; i < 4; ++i) code[WK_BARRIER_CODE + i] = (UCHAR)(setEvent >> (8 * i));
}

#if defined(_M_IX86)
/* At load, at PASSIVE_LEVEL, under the caller's backend lock: without the
 * thunk Wk600NtReady refuses the backend, so the flush never runs a routine
 * of this image. KeSetEvent's address is the system's, read from the
 * import table. */
static VOID buildBarrierThunk(VOID)
{
    LONG (NTAPI *setEvent)(PRKEVENT, KPRIORITY, BOOLEAN) = KeSetEvent;
    UCHAR *code = (UCHAR *)ExAllocatePoolWithTag(NonPagedPool, WK_BARRIER_BYTES, 'b006');

    if (!code) return;
    Wk600BuildBarrierThunk(code, (ULONG)(ULONG_PTR)(code + WK_BARRIER_CODE),
                           (ULONG)(ULONG_PTR)setEvent);
    barrierThunk = code;
}
#endif

static VOID flushLegacyDpcQueues(VOID)
{
#if defined(_M_IX86)
    PKDEFERRED_ROUTINE routine = (PKDEFERRED_ROUTINE)barrierThunk;
#else
    /* The host test runs the routine itself. */
    PKDEFERRED_ROUTINE routine = signalDpcBarrier;
#endif
    WK_TARGET_DPC target = (WK_TARGET_DPC)Base_KeSetTargetProcessorDpc;
    KAFFINITY active = KeQueryActiveProcessors();
    ULONG cpu;

    /* The Windows 2000 DDK provides a target for ordinary DPCs.
     * MediumImportance inserts at the tail (Organization of DPC Queues,
     * Microsoft Learn). Each marker follows the DPCs already queued on
     * that CPU. A KernelMode wait keeps the stack objects resident. */
    for (cpu = 0; active; ++cpu, active >>= 1) {
        KDPC marker;
        KEVENT done;

        if (!(active & 1)) continue;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        KeInitializeDpc(&marker, routine, &done);
        target(&marker, (CCHAR)cpu);
        KeSetImportanceDpc(&marker, MediumImportance);
        /* A freshly initialized private marker cannot already be queued. */
        KeInsertQueueDpc(&marker, NULL, NULL);
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    }
}
#endif

VOID NTAPI Wk600FlushQueuedDpcs(VOID)
{
    WK_REGION native = (WK_REGION)Base_KeFlushQueuedDpcs;

    /* Windows 2000 lacks this export. The x64 minimum target has it. */
#ifndef _WIN64
    if (!native) {
        flushLegacyDpcQueues();
        return;
    }
#endif
    native();
}

/* Install before dispatch starts. The provider lends the current, bounded
 * IRP_MN_START_DEVICE translated list for the duration of the query. */
VOID Wk600NtSetResourceLookup(WK_RESOURCES lookup)
{
    translatedResources = lookup;
}

static VOID copyBytes(PVOID to, const VOID *from, SIZE_T bytes)
{
    PUCHAR dest = to;
    const UCHAR *source = from;
    while (bytes--) *dest++ = *source++;
}

static BOOLEAN interruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line, PKAFFINITY affinity)
{
    const CM_RESOURCE_LIST *list;
    const UCHAR *cursor;
    const ULONG prefix = offsetof(CM_RESOURCE_LIST, List);
    const ULONG header = offsetof(CM_FULL_RESOURCE_DESCRIPTOR,
        PartialResourceList.PartialDescriptors);
    const ULONG countOffset = offsetof(CM_FULL_RESOURCE_DESCRIPTOR,
        PartialResourceList.Count);
    ULONG bytes, i, j;
    BOOLEAN found = FALSE;

    /* BootConfigurationTranslated describes the boot assignment. The
     * current start assignment is required after PnP can rebalance it. */
    if (!pdo || currentIrql() != PASSIVE_LEVEL || !translatedResources ||
        !translatedResources(pdo, &list, &bytes) || !list || bytes < prefix)
        return FALSE;

    cursor = (const UCHAR *)list + prefix;
    bytes -= prefix;
    for (i = 0; i < list->Count; ++i) {
        ULONG count, tail = 0;
        if (bytes < header) return FALSE;
        copyBytes(&count, cursor + countOffset, sizeof(count));
        cursor += header;
        bytes -= header;
        if (count > bytes / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)) return FALSE;
        for (j = 0; j < count; ++j) {
            CM_PARTIAL_RESOURCE_DESCRIPTOR descriptor;
            copyBytes(&descriptor, cursor, sizeof(descriptor));
            cursor += sizeof(descriptor);
            bytes -= sizeof(descriptor);
            if (descriptor.Type == CmResourceTypeDeviceSpecific)
                tail = descriptor.u.DeviceSpecificData.DataSize;
            if (descriptor.Type != CmResourceTypeInterrupt ||
                (descriptor.Flags & 0x0002)) continue; /* CM_RESOURCE_INTERRUPT_MESSAGE */
            if (found || descriptor.u.Interrupt.Level > HIGH_LEVEL ||
                !descriptor.u.Interrupt.Affinity) return FALSE;
            line->Vector = descriptor.u.Interrupt.Vector;
            line->Irql = (KIRQL)descriptor.u.Interrupt.Level;
            line->Latched = (descriptor.Flags & CM_RESOURCE_INTERRUPT_LATCHED) != 0;
            line->Shared = descriptor.ShareDisposition == CmResourceShareShared;
            *affinity = descriptor.u.Interrupt.Affinity;
            found = TRUE;
        }
        if (tail > bytes) return FALSE;
        cursor += tail;
        bytes -= tail;
    }
    return found;
}

NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line)
{
    KAFFINITY affinity;
    if (!line || !interruptLine(pdo, line, &affinity)) return STATUS_NOT_FOUND;
    /* The portable caller passes bit zero. Use that path only when the
     * translated assignment permits CPU 0. */
    return (affinity & 1) ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI Wk600ConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine,
    PVOID context, PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize,
    KINTERRUPT_MODE mode, BOOLEAN share, KAFFINITY processors, BOOLEAN floatingSave)
{
    return IoConnectInterrupt(result, routine, context, lock, vector, irql,
        synchronize, mode, share, processors, floatingSave);
}

VOID NTAPI Wk600DisconnectInterrupt(PKINTERRUPT interrupt)
{
    IoDisconnectInterrupt(interrupt);
}

static NTSTATUS connectAssignedLine(const WK_600_LINE_BASED *request)
{
    WK_600_IRQ line;
    KAFFINITY affinity;
    KIRQL synchronize;

    if (!request->Interrupt || !request->Routine) return STATUS_INVALID_PARAMETER;
    if (!interruptLine(request->Pdo, &line, &affinity)) return STATUS_NOT_FOUND;
    synchronize = request->Synchronize > line.Irql ? request->Synchronize : line.Irql;
    return Wk600ConnectInterrupt(request->Interrupt, request->Routine,
        request->Context, request->Lock, line.Vector, line.Irql, synchronize,
        line.Latched ? Latched : LevelSensitive, line.Shared, affinity, request->FloatingSave);
}

static NTSTATUS NTAPI connectInterruptEx(WK_600_CONNECT *request)
{
    const WK_600_FULLY_SPECIFIED *full;
    const WK_600_MESSAGE_BASED *message;
    WK_600_LINE_BASED line;
    NTSTATUS status;

    if (!request) return STATUS_INVALID_PARAMETER;
    switch (request->Version) {
    case WK_600_CONNECT_FULLY:
    case WK_600_CONNECT_GROUP:
        full = &request->u.fully;
        if (!full->Interrupt || !full->Routine || !full->Mask ||
            (request->Version == WK_600_CONNECT_GROUP && full->Group))
            return STATUS_INVALID_PARAMETER;
        return Wk600ConnectInterrupt(full->Interrupt, full->Routine, full->Context,
            full->Lock, full->Vector, full->Irql, full->Synchronize, full->Mode,
            full->Shared, full->Mask, full->FloatingSave);
    case WK_600_CONNECT_LINE:
        return connectAssignedLine(&request->u.line);
    case WK_600_CONNECT_MESSAGE:
        /* XP can connect a line fallback only. */
        message = &request->u.message;
        if (!message->Fallback) return STATUS_NOT_SUPPORTED;
        line.Pdo = message->Pdo;
        line.Interrupt = message->Interrupt;
        line.Routine = message->Fallback;
        line.Context = message->Context;
        line.Lock = message->Lock;
        line.Synchronize = message->Synchronize;
        line.FloatingSave = message->FloatingSave;
        status = connectAssignedLine(&line);
        if (NT_SUCCESS(status)) request->Version = WK_600_CONNECT_LINE;
        return status;
    default:
        request->Version = WK_600_CONNECT_GROUP;
        return STATUS_NOT_SUPPORTED;
    }
}

static ULONG NTAPI activeCount(PKAFFINITY mask)
{
    WK_ACTIVE_COUNT native = (WK_ACTIVE_COUNT)Base_KeQueryActiveProcessorCount;
    KAFFINITY bits = bootMask;
    ULONG count = 0;

    if (native) return native(mask);
    if (mask) *mask = bits;
    while (bits) {
        bits &= bits - 1;
        ++count;
    }
    return count;
}

static ULONG NTAPI activeCountEx(USHORT group)
{
    return group == 0 || group == 0xffff ? activeCount(NULL) : 0;
}

static ULONG NTAPI maximumCount(VOID)
{
    WK_MAXIMUM_COUNT native = (WK_MAXIMUM_COUNT)Base_KeQueryMaximumProcessorCount;
    /* The oldest targets only expose the boot processor count. */
    return native ? native() : bootCount;
}

static ULONG NTAPI maximumCountEx(USHORT group)
{
    return group == 0 || group == 0xffff ? maximumCount() : 0;
}

static KAFFINITY NTAPI groupAffinity(USHORT group)
{
    KAFFINITY mask = 0;
    if (group == 0) (void)activeCount(&mask);
    return mask;
}

static ULONG NTAPI currentProcessor(WK_600_PROCESSOR_NUMBER *number)
{
    ULONG cpu = KeGetCurrentProcessorNumber();
    if (number) {
        number->Group = 0;
        number->Number = (UCHAR)cpu;
        number->Reserved = 0;
    }
    return cpu;
}

static BOOLEAN validProcessor(ULONG cpu)
{
    return (BOOLEAN)(cpu < sizeof(KAFFINITY) * 8 &&
        (groupAffinity(0) & ((KAFFINITY)1 << cpu)) != 0);
}

static ULONG NTAPI processorIndex(const WK_600_PROCESSOR_NUMBER *number)
{
    return number && !number->Group && validProcessor(number->Number)
        ? number->Number : MAXULONG;
}

static NTSTATUS NTAPI processorNumber(ULONG index, WK_600_PROCESSOR_NUMBER *number)
{
    if (!number || !validProcessor(index)) return STATUS_INVALID_PARAMETER;
    number->Group = 0;
    number->Number = (UCHAR)index;
    number->Reserved = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI targetDpc(PKDPC dpc, const WK_600_PROCESSOR_NUMBER *number)
{
    WK_TARGET_DPC set = (WK_TARGET_DPC)Base_KeSetTargetProcessorDpc;
    ULONG cpu = processorIndex(number);
    if (!dpc || cpu == MAXULONG) return STATUS_INVALID_PARAMETER;
    if (!set) return STATUS_NOT_SUPPORTED;
    set(dpc, (CCHAR)cpu);
    return STATUS_SUCCESS;
}

static BOOLEAN NTAPI tryNativeWorkItem(PVOID item, WK_600_WORK_ROUTINE routine,
    WORK_QUEUE_TYPE queue, PVOID context)
{
    /* Vista supplies the work-item family without a try-queue operation.
     * The portable private queue flag cannot be read from a native item. */
    (void)item;
    (void)routine;
    (void)queue;
    (void)context;
    return FALSE;
}

/* RtlRandomEx, which Windows XP and later export and Windows 2000 lacks: the
 * WDK documents it as returning a random number in [0, MAXLONG - 1] and
 * updating the caller's seed, not its algorithm. Park and Miller's minimal
 * standard generator (Lehmer, multiplier 16807, modulus 2^31 - 1) meets that
 * contract; the sequence is not the one Windows' own generator gives for a
 * seed. Schrage's form keeps every product in 31 bits, so no 64-bit helper
 * of the compiler is needed. A seed congruent to 0 is the generator's fixed
 * point and is taken as 1. Like Windows' own, for callers below DISPATCH_LEVEL
 * (the seed may be pageable); it touches nothing but the seed. */
#define WK_RANDOM_M 2147483647UL
#define WK_RANDOM_A 16807UL
#define WK_RANDOM_Q 127773UL                 /* M / A */
#define WK_RANDOM_R 2836UL                   /* M % A */

static ULONG NTAPI randomEx(PULONG seed)
{
    ULONG x = *seed % WK_RANDOM_M, high, low, up, down;
    if (!x) x = 1;
    high = x / WK_RANDOM_Q;
    low = x % WK_RANDOM_Q;
    up = WK_RANDOM_A * low;                  /* below 16807 * 127773 < 2^31 */
    down = WK_RANDOM_R * high;               /* below 2836 * 16808 < 2^31 */
    /* A * x mod M, never 0 for x in [1, M - 1] (M is prime): [1, MAXLONG - 1]. */
    x = up >= down ? up - down : up + (WK_RANDOM_M - down);
    *seed = x;
    return x;
}

/* Native imports take precedence. These entries replace portable wrappers
 * whose single-processor assumptions or object layouts are specific to 9x. */
PVOID Wk600NtLookupSupplement(const char *name)
{
    static const WK_RTL_EXPORT exports[] = {
        { "IoConnectInterruptEx", (PVOID)connectInterruptEx },
        { "KeGetCurrentProcessorNumberEx", (PVOID)currentProcessor },
        { "KeGetProcessorIndexFromNumber", (PVOID)processorIndex },
        { "KeGetProcessorNumberFromIndex", (PVOID)processorNumber },
        { "KeQueryActiveProcessorCount", (PVOID)activeCount },
        { "KeQueryActiveProcessorCountEx", (PVOID)activeCountEx },
        { "KeQueryGroupAffinity", (PVOID)groupAffinity },
        { "KeQueryMaximumProcessorCount", (PVOID)maximumCount },
        { "KeQueryMaximumProcessorCountEx", (PVOID)maximumCountEx },
        { "KeSetTargetProcessorDpcEx", (PVOID)targetDpc },
        { "RtlRandomEx", (PVOID)randomEx },
        { NULL, NULL }
    };
    const WK_RTL_EXPORT *entry;

    if (!name) return NULL;
    if (Base_IoSizeofWorkItem && sameName(name, "IoTryQueueWorkItem"))
        return (PVOID)tryNativeWorkItem;
    for (entry = exports; entry->Name; ++entry)
        if (sameName(name, entry->Name)) return entry->Address;
    return NULL;
}
