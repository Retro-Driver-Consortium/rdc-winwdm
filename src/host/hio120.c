/* Hosted I/O ownership (design record 0040, step 9).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hiopure.h"
#include "hapcfind.h"
#include "hdevqueue.h"
#include "hmutex31.h"

#undef KeGetCurrentIrql
NTHALAPI KIRQL NTAPI KeGetCurrentIrql(VOID);
WK_STATIC_ASSERT(sizeof(((WH_IRQ_ENTRY *)0)->OwnLock) == sizeof(KSPIN_LOCK));

static DQ_START *starts;
static KSPIN_LOCK startsLock;
void WhStartRecord(PDEVICE_OBJECT device, DQ_START *record)
{
    KIRQL old;
    WhZero(record, sizeof(*record));
    KeAcquireSpinLock(&startsLock, &old);
    WhStartInsert(&starts, device, record);
    KeReleaseSpinLock(&startsLock, old);
}
void WhForgetStartRecord(PDEVICE_OBJECT device)
{
    KIRQL old;
    KeAcquireSpinLock(&startsLock, &old);
    WhStartRemove(&starts, device);
    KeReleaseSpinLock(&startsLock, old);
}
static DQ_START *dqExtra(PDEVICE_OBJECT device)
{
    DQ_START *p;
    KIRQL old;
    KeAcquireSpinLock(&startsLock, &old);
    p = WhStartFind(starts, device);
    KeReleaseSpinLock(&startsLock, old);
    return p;
}
BOOLEAN WhStartSetPower(PDEVICE_OBJECT device, BOOLEAN system, UCHAR state, UCHAR *kept)
{
    DQ_START *p;
    KIRQL old;
    KeAcquireSpinLock(&startsLock, &old);
    p = WhStartFind(starts, device);
    if (p) *kept = WhStartPower(p, system, state);
    KeReleaseSpinLock(&startsLock, old);
    return (BOOLEAN)(p != NULL);
}
/* The record lives in the device's extension (WhStartLayout), so holding
 * a deletion there needs no allocation and has no table to fill. A PDO the
 * host made itself (a PCI function, a USB device or function) has no
 * start record; its WH_PDO, also in its extension, holds it instead. */
BOOLEAN WhMarkDeletePending(PDEVICE_OBJECT device)
{
    DQ_START *record = dqExtra(device);
    WH_PDO *pdo;
    if (record) {
        record->DeletePending = TRUE;
        return TRUE;
    }
    pdo = WhPdoFromDevice(device);
    if (pdo) pdo->DeletePending = TRUE;
    return (BOOLEAN)(pdo != NULL);
}
BOOLEAN WhDeletePending(PDEVICE_OBJECT device)
{
    DQ_START *record = dqExtra(device);
    WH_PDO *pdo = record ? NULL : WhPdoFromDevice(device);
    return (BOOLEAN)(record ? record->DeletePending : pdo && pdo->DeletePending);
}
BOOLEAN WhTakeDeletePending(PDEVICE_OBJECT device)
{
    DQ_START *record = dqExtra(device);
    WH_PDO *pdo = record ? NULL : WhPdoFromDevice(device);
    BOOLEAN pending = FALSE;
    if (record) {
        pending = record->DeletePending;
        record->DeletePending = FALSE;
    } else if (pdo) {
        pending = pdo->DeletePending;
        pdo->DeletePending = FALSE;
    }
    return pending;
}

void WhRecordPortCls(PDEVICE_OBJECT device, PVOID adapter)
{
    DQ_START *record = dqExtra(device);
    if (record) record->PortCls = adapter;
}

PVOID WhFindPortCls(PDEVICE_OBJECT device)
{
    DQ_START *record = dqExtra(device);
    return record ? record->PortCls : NULL;
}

static KIRQL dqRaise(VOID) { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); return old; }
static VOID dqLower(KIRQL old) { KeLowerIrql(old); }
static ULONG dqQueueLock(PKDEVICE_QUEUE q, BOOLEAN raise)
{
    KIRQL old = DISPATCH_LEVEL;
    if (raise) KeAcquireSpinLock(&q->Lock, &old);
    else KeAcquireSpinLockAtDpcLevel(&q->Lock);
    return old;
}
static VOID dqQueueUnlock(PKDEVICE_QUEUE q, ULONG old, BOOLEAN raise)
{
    if (raise) KeReleaseSpinLock(&q->Lock, (KIRQL)old);
    else KeReleaseSpinLockFromDpcLevel(&q->Lock);
}
static ULONG dqStateLock(DQ_START *s)
{ KIRQL old; KeAcquireSpinLock(&s->StartIoLock, &old); return old; }
static VOID dqStateUnlock(DQ_START *s, ULONG old) { KeReleaseSpinLock(&s->StartIoLock, (KIRQL)old); }
static KIRQL dqCancelLock(VOID) { KIRQL old; IoAcquireCancelSpinLock(&old); return old; }
static VOID dqCancelUnlock(KIRQL old) { IoReleaseCancelSpinLock(old); }
static VOID dqNoRecord(VOID) { WhLog("host: IoSetStartIoAttributes on a device WhIoCreateDevice did not make\n"); }
#define DQ_NEEDS_CANCEL_LOCK(requested) (requested)
#include "../kernel/devqueue.c"

static void *ioAllocate(unsigned long bytes) { return WhAlloc(NonPagedPool, bytes); }
static void *ioAllocateZero(unsigned long bytes)       /* the interrupt records */
{ void *p = ioAllocate(bytes); if (p) WhZero(p, bytes); return p; }
static void ioFree(void *p) { WhFree(p); }
static void ioReference(void *object) { ObReferenceObjectByPointer(object, 0, NULL, KernelMode); }
static void ioDereference(void *object) { ObDereferenceObject(object); }
static void *logAllocate(void *object, unsigned char size) { return IoAllocateErrorLogEntry(object, size); }
static void logWrite(void *p) { IoWriteErrorLogEntry(p); }
static void logCopy(void *to, const void *from, unsigned long size) { WhCopy(to, from, size); }
static void logLost(void) { WhLog("host: error log entry lost: system allocation failed\n"); }
static const WH_LOG_OPS logOps = { ioAllocate, ioFree, ioReference, ioDereference, logAllocate, logWrite, logCopy, logLost };
static PVOID NTAPI ioAllocateErrorLogEntry(PVOID object, UCHAR size)
{ return WhLogAllocate(&logOps, object, size, sizeof(IO_ERROR_LOG_PACKET), ERROR_LOG_MAXIMUM_SIZE); }
static VOID NTAPI ioFreeErrorLogEntry(PVOID packet) { WhLogFree(&logOps, packet); }
static VOID NTAPI ioWriteErrorLogEntry(PVOID packet) { WhLogWrite(&logOps, packet); }

static WH_IRQ_TABLE interrupts;
static KEVENT interruptMutex;
static void irqSerialize(void) { WhWaitForSingleObject(&interruptMutex, Executive, KernelMode, FALSE, NULL); }
static void irqUnserialize(void) { KeSetEvent(&interruptMutex, IO_NO_INCREMENT, FALSE); }
typedef struct {
    PKSERVICE_ROUTINE Routine;
    PVOID Context;
    ULONG Vector;
    KIRQL Irql, SynchronizeIrql;
    KINTERRUPT_MODE Mode;
    BOOLEAN Share, Floating;
    KAFFINITY Mask;
} WH_CONNECT;
/* NT 4.0 DDK NTDDK.H, PKSERVICE_ROUTINE and IoConnectInterrupt. */
static BOOLEAN NTAPI irqIsr(PKINTERRUPT interrupt, PVOID context)
{
    return WhIrqDispatch(context, interrupt);
}
static long irqConnect(void *args, WH_IRQ_ENTRY *entry, void **object)
{
    WH_CONNECT *a = args;
    PKSERVICE_ROUTINE routine = a->Routine;
    PVOID context = a->Context;
    entry->Mask = (unsigned long)a->Mask;
    /* On one processor too: the ISR can queue a DPC that synchronizes with
     * the interrupt before the native connect has returned its object. */
    if (routine) {
        entry->Routine = a->Routine;
        entry->Context = context;
        routine = irqIsr;
        context = entry;
    }
    return IoConnectInterrupt((PKINTERRUPT *)object, routine, context, entry->Lock, a->Vector,
                              a->Irql, a->SynchronizeIrql, a->Mode, a->Share, a->Mask, a->Floating);
}
static void irqDisconnect(void *object) { IoDisconnectInterrupt(object); }
static unsigned char irqRaise(unsigned char level) { KIRQL old; KeRaiseIrql(level, &old); return old; }
static void irqLower(unsigned char level) { KeLowerIrql(level); }
static void irqLock(void *lock) { KeAcquireSpinLockAtDpcLevel(lock); }
static void irqUnlock(void *lock) { KeReleaseSpinLockFromDpcLevel(lock); }
static void irqWait(void)
{
    LARGE_INTEGER delay;
    BOOLEAN marked = WhHostOutsideBegin();
    delay.QuadPart = -10000;
    __try {
        typedef NTSTATUS (NTAPI *DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
        ((DELAY)WhSystemRoutine("KeDelayExecutionThread"))(KernelMode, FALSE, &delay);
    } __finally {
        WhHostOutsideEnd(marked);
    }
}
static void irqRefused(void) { WhLog("host: interrupt spin lock request outside a connected generation\n"); }
/* Through the CPU-selected interlock: the thunk runs on one processor
 * too, where the CPU may be a 386 without lock xadd or lock cmpxchg. */
static long irqFetchAdd(volatile long *p, long v)
{
    return WhInterlockedFetchAdd(p, v);
}
static long irqCompareExchange(volatile long *p, long v, long c)
{
    return WhInterlockedCompareExchange(p, v, c);
}
static const WH_IRQ_OPS irqOps = { ioAllocateZero, ioFree, irqSerialize, irqUnserialize, irqConnect,
    irqDisconnect, irqRaise, irqLower, irqLock, irqUnlock, irqWait, irqRefused, irqFetchAdd, irqCompareExchange };
static NTSTATUS NTAPI ioConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    WH_CONNECT a;
    /* A multiprocessor 386 has no form of these atomics the thunk can use. */
    if (!WhInterlockedSupported()) return STATUS_NOT_SUPPORTED;
    a.Routine = routine; a.Context = context; a.Vector = vector; a.Irql = irql; a.SynchronizeIrql = synchronize;
    a.Mode = mode; a.Share = share; a.Mask = mask; a.Floating = floating;
    return WhIrqConnect(&interrupts, &irqOps, &a, (void **)object, lock, synchronize);
}
static VOID NTAPI ioDisconnectInterrupt(PKINTERRUPT object) { WhIrqDisconnect(&interrupts, &irqOps, object); }
KAFFINITY WhInterruptMask(PKINTERRUPT object) { return WhIrqMask(&interrupts, &irqOps, object); }
static KIRQL NTAPI keAcquireInterruptSpinLock(PKINTERRUPT object)
{ return WhIrqAcquire(&interrupts, &irqOps, object, KeGetCurrentIrql()); }
static VOID NTAPI keReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{ WhIrqRelease(&interrupts, &irqOps, object, old); }

/* Read from each identified image's own region routine, not inferred from
 * changing memory. NT 3.1 KeLeaveCriticalRegion RVAs 16d66, 16d56 and
 * 175f6 use a dword at 194; NT 3.5 KeEnterCriticalRegion RVA 1587a uses
 * a byte at 1ae; NT 3.51 RVA 17334 a byte at 134; NT 4.0 RVA 14096 a dword
 * at d0. Image hashes are in docs/testing/wdm-120-s4.md and record 0097. */
static const WH_APC_ID apcIds[] = {
    { 0x2c51c0e8, 0x000c967a, 0x194, 4 },
    { 0x2c921d20, 0x000c519c, 0x194, 4 },
    { 0x2c51c08a, 0x000ca3d3, 0x194, 4 },
    { 0x2e6a07f7, 0x000bcfce, 0x1ae, 1 },
    { 0x2e6a0826, 0x000bc81d, 0x1ae, 1 },
    { 0x2fc653bc, 0x000cec3e, 0x134, 1 },
    { 0x2fc653e6, 0x000cb271, 0x134, 1 },
    { 0x3255a915, 0x000d90d0, 0x0d0, 4 },
    { 0x3255a937, 0x000e76ab, 0x0d0, 4 },
    { 0x337546bf, 0x000e92eb, 0x0d0, 4 },
    { 0x337546ef, 0x000eabe4, 0x0d0, 4 },
    { 0x37e8005b, 0x000e5e5d, 0x0d0, 4 },
    { 0x37e80077, 0x000f52df, 0x0d0, 4 }
};
/* The 6.00 property lock supplies the missing enter only for the three
 * NT 3.1 identities at the start of the table. */
ULONG WhNt31ApcOffset(ULONG stamp, ULONG checksum)
{
    const WH_APC_ID *id = WhApcIdentity(apcIds, 3, stamp, checksum);
    return id ? id->Offset : 0;
}

static const WH_APC_ID *apcId;
static WH_APC_ID apcFound;
static BOOLEAN apcAgain;                            /* the second thread's look */
static unsigned char apcRoom[2 * WH_APC_BYTES];     /* the host's start, one thread */
static BOOLEAN apcReady;
typedef VOID (NTAPI *REGION)(VOID);
static REGION apcEnter, apcLeave;
typedef PVOID (NTAPI *CURRENT_THREAD)(VOID);
static CURRENT_THREAD apcCurrent;
static VOID NTAPI nt31EnterCriticalRegion(VOID)
{
    WhApcEnterNt31((volatile unsigned char *)apcCurrent(), apcId);
}

static void apcEnterHook(void) { apcEnter(); }
static void apcLeaveHook(void) { apcLeave(); }
static VOID NTAPI apcThread(PVOID unused)
{
    (void)unused;
    /* A kernel with both of its own routines needs no list: the count is
     * found by watching this thread, then a second one, which must give the
     * same place (record 0194). A place that differs from a listed kernel's
     * row withholds the name; where nothing is found the row stays, for the
     * check below. The count is a byte in NT 3.5 and 3.51, a dword in 4.0. */
    if (apcEnter != nt31EnterCriticalRegion) {
        WH_APC_ID place;
        BOOLEAN found = (BOOLEAN)WhApcFind((volatile unsigned char *)apcCurrent(), apcEnterHook, apcLeaveHook,
            WhNtVersion >= 0x0400 ? 4 : 1, apcRoom, apcRoom + WH_APC_BYTES, &place);
        WhLog("host: critical region count %s at %x, width %u, %s\n", found ? "found" : "not found",
              found ? place.Offset : 0, found ? (ULONG)place.Width : 0,
              apcAgain ? "a second thread" : apcId ? "a listed kernel" : "an unlisted kernel");
        if (found && apcId && (place.Offset != apcId->Offset || place.Width != apcId->Width)) apcId = NULL;
        else if (!found && apcId == &apcFound) apcId = NULL;
        else if (found && !apcId) { apcFound = place; apcId = &apcFound; }
    }
    apcReady = (BOOLEAN)WhApcVerify(apcId, (volatile unsigned char *)apcCurrent(), apcEnterHook, apcLeaveHook);
    PsTerminateSystemThread(STATUS_SUCCESS);
}
BOOLEAN NTAPI WhAreApcsDisabled(VOID)
{ return apcReady && WhApcValue((volatile unsigned char *)apcCurrent(), apcId) != 0; }
/* The opt-in can still report APC exclusion through IRQL when the host
 * could not verify that this kernel tracks critical regions. */
static BOOLEAN NTAPI approximateApcsDisabled(VOID)
{ return KeGetCurrentIrql() >= APC_LEVEL || WhAreApcsDisabled(); }
PVOID WhApcRoutine(VOID)
{
    if (apcReady) return (PVOID)WhAreApcsDisabled;
    if (WhApproximate600 && WhSystemLevel == WH_LEVEL_600) return (PVOID)approximateApcsDisabled;
    return NULL;
}
static VOID NTAPI approximateCriticalRegion(VOID) {}

PVOID WhNt3RegionOverride(BOOLEAN enter)
{
    if (apcEnter && apcLeave) {
        if (apcEnter != nt31EnterCriticalRegion) return NULL;
        if (apcReady) return enter ? (PVOID)apcEnter : NULL;
    }
    return (PVOID)approximateCriticalRegion;
}

BOOLEAN WhNt3RegionIsApproximate(void)
{
    return WhNtVersion < 0x0400 && WhNt3RegionOverride(FALSE) == (PVOID)approximateCriticalRegion;
}

/* NT 3.1 only (record 0200). The kernel's two routines are exported by its
 * three known images; without them the names stay the kernel's own. */
static BOOLEAN mutexReady;
static void mutexInit(void)
{
    BOOLEAN approximate = WhNt3RegionIsApproximate();
    if (WhNtVersion != 0x0310) return;
    mutantInit = (WH_MUTANT_INIT)WhSystemRoutine("KeInitializeMutant");
    mutantRelease = (WH_MUTANT_RELEASE)WhSystemRoutine("KeReleaseMutant");
    mutexEnter = (WH_MUTEX_REGION)WhNt3RegionOverride(TRUE);
    mutexLeave = approximate ? approximateCriticalRegion : (WH_MUTEX_REGION)apcLeave;
    mutexReady = (BOOLEAN)(mutantInit && mutantRelease && mutexEnter && mutexLeave);
    if (mutantRelease) mutexWaitIrql = mutexFindWaitIrql((const UCHAR *)mutantRelease, 0xc0);
    WhLog("host: kernel mutexes for drivers: %s\n", !mutexReady ? "the kernel's own, by level" :
          approximate ? "without levels, kernel APCs not held back" : "without levels");
    WhLog("host: a mutex released for a wait: the wait's IRQL at %x of the thread\n", mutexWaitIrql);
}

PVOID WhMutexRoutine(const char *name)
{
    if (!mutexReady) return NULL;
    if (!WhStrICmp(name, "KeInitializeMutex")) return (PVOID)mutexInitialize;
    if (!WhStrICmp(name, "KeReleaseMutex")) return (PVOID)mutexRelease;
    if (!WhStrICmp(name, "KeWaitForSingleObject") || !WhStrICmp(name, "KeWaitForMutexObject"))
        return (PVOID)mutexWaitOne;
    if (!WhStrICmp(name, "KeWaitForMultipleObjects")) return (PVOID)mutexWaitMany;
    return NULL;
}

/* The same for a mutex of the host's own. The kernel's own mutex gets the
 * highest level: NT 3.1 then takes it whatever the caller owns. */
VOID WhMutexInitialize(PRKMUTEX mutex)
{
    if (mutexReady) mutexInitialize(mutex, 0);
    else KeInitializeMutex(mutex, (ULONG)-1);
}

VOID WhMutexAcquire(PRKMUTEX mutex)
{
    if (mutexReady) mutexWaitOne(mutex, Executive, KernelMode, FALSE, NULL);
    else KeWaitForSingleObject(mutex, Executive, KernelMode, FALSE, NULL);
}

VOID WhMutexRelease(PRKMUTEX mutex)
{
    if (mutexReady) mutexRelease(mutex, FALSE);
    else KeReleaseMutex(mutex, FALSE);
}

void WhIo120Init(ULONG stamp, ULONG checksum)
{
    typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
    CREATE create = (CREATE)WhSystemRoutine("PsCreateSystemThread");
    WH_WAIT_HANDLE wait = (WH_WAIT_HANDLE)WhSystemRoutine("NtWaitForSingleObject");
    HANDLE thread;
    KeInitializeEvent(&interruptMutex, SynchronizationEvent, TRUE);
    apcId = WhApcIdentity(apcIds, sizeof(apcIds) / sizeof(apcIds[0]), stamp, checksum);
    apcCurrent = (CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    apcEnter = (REGION)WhSystemRoutine("KeEnterCriticalRegion");
    apcLeave = (REGION)WhSystemRoutine("KeLeaveCriticalRegion");
    /* The native NT 3.1 leave routine owns the final APC delivery.
     * Only build its inline enter for an identified thread layout. */
    if (WhNtVersion == 0x0310 && !apcEnter && apcId && apcId->Width == 4)
        apcEnter = nt31EnterCriticalRegion;
    if ((apcId || (apcEnter && WhNtVersion >= 0x0350)) && apcCurrent && apcEnter && apcLeave && create && wait) {
        for (;;) {
            apcReady = FALSE;
            if (!NT_SUCCESS(create(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, apcThread, NULL))) break;
            __try {
                WhWaitForHandle(wait, thread);
            } __finally {
                ZwClose(thread);
            }
            /* NT 3.1's place is the list's alone: one check, as before. */
            if (!apcReady || apcAgain || apcEnter == nt31EnterCriticalRegion) break;
            apcAgain = TRUE;
        }
    }
    if (WhNt3RegionIsApproximate())
        WhLog("host: critical regions on kernel %08x %08x omit APC-disable accounting\n", stamp, checksum);
    mutexInit();
}

#define E(n, f) { n, (PVOID)f }
const WH_EXPORT WhIo120Override[] = {
    E("KeInitializeDeviceQueue", keInitializeDeviceQueue),
    E("KeInsertDeviceQueue", keInsertDeviceQueue),
    E("KeInsertByKeyDeviceQueue", keInsertByKeyDeviceQueue),
    E("KeRemoveDeviceQueue", keRemoveDeviceQueue),
    E("KeRemoveByKeyDeviceQueue", keRemoveByKeyDeviceQueue),
    E("KeRemoveByKeyDeviceQueueIfBusy", keRemoveByKeyDeviceQueueIfBusy),
    E("KeRemoveEntryDeviceQueue", keRemoveEntryDeviceQueue),
    E("IoStartPacket", ioStartPacket),
    E("IoStartNextPacket", ioStartNextPacket),
    E("IoStartNextPacketByKey", ioStartNextPacketByKey),
    E("IoSetStartIoAttributes", ioSetStartIoAttributes),
    E("IoAllocateErrorLogEntry", ioAllocateErrorLogEntry),
    E("IoWriteErrorLogEntry", ioWriteErrorLogEntry),
    E("IoFreeErrorLogEntry", ioFreeErrorLogEntry),
    E("IoConnectInterrupt", ioConnectInterrupt),
    E("IoDisconnectInterrupt", ioDisconnectInterrupt),
    E("KeAcquireInterruptSpinLock", keAcquireInterruptSpinLock),
    E("KeReleaseInterruptSpinLock", keReleaseInterruptSpinLock),
    { NULL, NULL }
};

/* WDK 7.1 ntifs.h 11844, 18551. The NT 3.1 and 3.50 kernels
 * export NtQuerySecurityObject. Require KernelMode before calling that
 * entry, including on a fallback worker. */
typedef NTSTATUS (NTAPI *OPEN_OBJECT)(PVOID, ULONG, PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);
typedef NTSTATUS (NTAPI *QUERY_SECURITY)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, ULONG, PULONG);
typedef KPROCESSOR_MODE (NTAPI *SECURITY_PREVIOUS_MODE)(VOID);

static int securityKernelMode(void)
{
    SECURITY_PREVIOUS_MODE mode = (SECURITY_PREVIOUS_MODE)WhSystemRoutine("KeGetPreviousMode");
    return mode && mode() == KernelMode;
}

static int securityInSystem(void)
{
    /* ObOpenObjectByPointer opens in the current process. Pre-2000 kernels
     * have no OBJ_KERNEL_HANDLE, so the open, query and close must run in the
     * System process; an attach to it when already there would bug check or
     * leave the caller attached, so the work runs directly when this is the
     * System process at PASSIVE_LEVEL and on a System thread otherwise (record 0040,
     * 4.5). */
    PVOID zwQuery = WhSystemRoutine("ZwQuerySecurityObject");
    return WhSecurityQueryInContext(IoGetCurrentProcess() == PsInitialSystemProcess &&
                                    KeGetCurrentIrql() == PASSIVE_LEVEL,
                                    zwQuery != NULL, zwQuery ? FALSE : securityKernelMode());
}
static long securityOpen(void *object, void **handle)
{
    OPEN_OBJECT open = (OPEN_OBJECT)WhSystemRoutine("ObOpenObjectByPointer");
    /* Kernel mode bypasses access checks; include the SACL as well as the
     * owner, group and DACL, so that no part of the descriptor is lost. */
    if (!open || IoGetCurrentProcess() != PsInitialSystemProcess) return STATUS_NOT_SUPPORTED;
    return open(object, 0, NULL, READ_CONTROL | ACCESS_SYSTEM_SECURITY, NULL, KernelMode, handle);
}
static long securityQuery(void *handle, void *buffer, unsigned long bytes, unsigned long *needed)
{
    QUERY_SECURITY query = (QUERY_SECURITY)WhSystemRoutine("ZwQuerySecurityObject");
    if (!query && WhSecurityQueryInContext(IoGetCurrentProcess() == PsInitialSystemProcess,
                                            FALSE, securityKernelMode()))
        query = (QUERY_SECURITY)WhSystemRoutine("NtQuerySecurityObject");
    if (!query) return STATUS_NOT_SUPPORTED;
    return query(handle, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                 DACL_SECURITY_INFORMATION | SACL_SECURITY_INFORMATION, buffer, bytes, needed);
}
static void securityClose(void *handle) { ZwClose(handle); }
static NTSTATUS securityInSystemAction(PVOID context)
{
    return WhSecurityWork(context);
}
static long securityRunInSystem(WH_SECURITY_WORK *work)
{
    long status;
    ioReference(work->Object);
    status = WhRunInSystem(securityInSystemAction, work);
    ioDereference(work->Object);
    return status;
}
/* ObGetObjectSecurity requires PASSIVE_LEVEL with APCs enabled.
 * ObReleaseObjectSecurity permits APC_LEVEL. XP uses paged pool for the
 * descriptor buffer; the worker and event stay resident. */
static void *securityAllocateDescriptor(unsigned long bytes)
{
    return WhAlloc(PagedPool, bytes);
}

static const WH_SECURITY_OPS securityOps = { securityInSystem, securityRunInSystem, securityOpen,
    securityQuery, securityClose, securityAllocateDescriptor, ioFree };
#include "hsecurityloan.h"

static KSPIN_LOCK securityLoanLock;
static WH_SECURITY_LOAN *securityLoans;

static long securityReference(void *object)
{
    return ObReferenceObjectByPointer(object, 0, NULL, KernelMode);
}
static unsigned char securityLock(void)
{
    KIRQL irql;
    KeAcquireSpinLock(&securityLoanLock, &irql);
    return irql;
}
static void securityUnlock(unsigned char irql)
{
    KeReleaseSpinLock(&securityLoanLock, irql);
}
static const WH_SECURITY_LOAN_OPS securityLoanOps = {
    &securityOps, ioAllocate, securityReference, ioDereference,
    securityLock, securityUnlock, &securityLoans
};

static NTSTATUS NTAPI obGetObjectSecurity(PVOID object, PSECURITY_DESCRIPTOR *descriptor, PBOOLEAN allocated)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (WhNtVersion == 0x0310 || WhNtVersion == 0x0350)
        return WhSecurityBorrow(&securityLoanOps, object, (void **)descriptor, allocated);
    return WhSecurityGet(&securityOps, object, (void **)descriptor, allocated);
}
static VOID NTAPI obReleaseObjectSecurity(PSECURITY_DESCRIPTOR descriptor, BOOLEAN allocated)
{
    if (WhNtVersion == 0x0310 || WhNtVersion == 0x0350) {
        if (!allocated) WhSecurityReturn(&securityLoanOps, descriptor);
    } else {
        WhSecurityRelease(&securityOps, descriptor, allocated);
    }
}
const WH_EXPORT WhSecurityFallback[] = {
    E("ObGetObjectSecurity", obGetObjectSecurity),
    E("ObReleaseObjectSecurity", obReleaseObjectSecurity),
    { NULL, NULL }
};
/* A conditional export: the resolver binds it only after the identity and
 * nested-region check succeeded. Partial, including the NT 3.1 no-op pair. */
const WH_EXPORT WhApcExports[] = {
    E("KeAreApcsDisabled", WhAreApcsDisabled),
    { NULL, NULL }
};
