/* Hosted I/O ownership (design record 0040, step 9).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hiopure.h"
#include "hdevqueue.h"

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
static void irqSerialize(void) { KeWaitForSingleObject(&interruptMutex, Executive, KernelMode, FALSE, NULL); }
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
static long irqConnect(void *args, void **object, void *lock)
{
    WH_CONNECT *a = args;
    return IoConnectInterrupt((PKINTERRUPT *)object, a->Routine, a->Context, lock, a->Vector,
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
    delay.QuadPart = -10000;
    {
        typedef NTSTATUS (NTAPI *DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
        ((DELAY)WhSystemRoutine("KeDelayExecutionThread"))(KernelMode, FALSE, &delay);
    }
}
static void irqRefused(void) { WhLog("host: interrupt spin lock request outside a connected generation\n"); }
static const WH_IRQ_OPS irqOps = { ioAllocateZero, ioFree, irqSerialize, irqUnserialize, irqConnect,
    irqDisconnect, irqRaise, irqLower, irqLock, irqUnlock, irqWait, irqRefused };
static NTSTATUS NTAPI ioConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    WH_CONNECT a;
    a.Routine = routine; a.Context = context; a.Vector = vector; a.Irql = irql; a.SynchronizeIrql = synchronize;
    a.Mode = mode; a.Share = share; a.Mask = mask; a.Floating = floating;
    return WhIrqConnect(&interrupts, &irqOps, &a, (void **)object, lock, synchronize);
}
static VOID NTAPI ioDisconnectInterrupt(PKINTERRUPT object) { WhIrqDisconnect(&interrupts, &irqOps, object); }
static KIRQL NTAPI keAcquireInterruptSpinLock(PKINTERRUPT object)
{ return WhIrqAcquire(&interrupts, &irqOps, object, KeGetCurrentIrql()); }
static VOID NTAPI keReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{ WhIrqRelease(&interrupts, &irqOps, object, old); }

/* Read from each identified image's own region routine, not inferred from
 * changing memory. NT 3.1 KeLeaveCriticalRegion RVA 16d66 uses a dword at
 * 194; NT 3.5 KeEnterCriticalRegion RVA 1587a a byte at 1ae; NT 3.51 RVA
 * 17334 a byte at 134; NT 4.0 RVA 14096 a dword at d0. Image hashes are in
 * docs/testing/wdm-120-s4.md. Unknown images never bind the query. */
static const WH_APC_ID apcIds[] = {
    { 0x2c51c0e8, 0x000c967a, 0x194, 4 },
    { 0x2e6a07f7, 0x000bcfce, 0x1ae, 1 },
    { 0x2fc653bc, 0x000cec3e, 0x134, 1 },
    { 0x3255a915, 0x000d90d0, 0x0d0, 4 }
};
static const WH_APC_ID *apcId;
static BOOLEAN apcReady;
typedef VOID (NTAPI *REGION)(VOID);
static REGION apcEnter, apcLeave;
typedef PVOID (NTAPI *CURRENT_THREAD)(VOID);
static CURRENT_THREAD apcCurrent;
static void apcEnterHook(void) { apcEnter(); }
static void apcLeaveHook(void) { apcLeave(); }
static VOID NTAPI apcThread(PVOID unused)
{
    (void)unused;
    apcReady = (BOOLEAN)WhApcVerify(apcId, (volatile unsigned char *)apcCurrent(), apcEnterHook, apcLeaveHook);
    PsTerminateSystemThread(STATUS_SUCCESS);
}
BOOLEAN NTAPI WhAreApcsDisabled(VOID)
{ return apcReady && WhApcValue((volatile unsigned char *)apcCurrent(), apcId) != 0; }
PVOID WhApcRoutine(VOID) { return apcReady ? (PVOID)WhAreApcsDisabled : NULL; }
void WhIo120Init(ULONG stamp, ULONG checksum)
{
    typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
    typedef NTSTATUS (NTAPI *WAIT)(HANDLE, BOOLEAN, PLARGE_INTEGER);
    CREATE create = (CREATE)WhSystemRoutine("PsCreateSystemThread");
    WAIT wait = (WAIT)WhSystemRoutine("NtWaitForSingleObject");
    HANDLE thread;
    KeInitializeEvent(&interruptMutex, SynchronizationEvent, TRUE);
    apcId = WhApcIdentity(apcIds, sizeof(apcIds) / sizeof(apcIds[0]), stamp, checksum);
    apcCurrent = (CURRENT_THREAD)WhSystemRoutine("KeGetCurrentThread");
    apcEnter = (REGION)WhSystemRoutine("KeEnterCriticalRegion");
    apcLeave = (REGION)WhSystemRoutine("KeLeaveCriticalRegion");
    /* NT 3.1 lacks the enter export. Without a verified pair it stays
     * unavailable; hosted regions there are already no-ops (hwdm.c). */
    if (apcId && apcCurrent && apcEnter && apcLeave && create && wait &&
        NT_SUCCESS(create(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, apcThread, NULL))) {
        wait(thread, FALSE, NULL);
        ZwClose(thread);
    }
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

/* WDK 7.1 ntifs.h 11844, 18551. NT 3.1 and 3.5 do not export the query;
 * no import of it is put into the host image. NT 4.0 keeps its native pair. */
typedef NTSTATUS (NTAPI *OPEN_OBJECT)(PVOID, ULONG, PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);
typedef NTSTATUS (NTAPI *QUERY_SECURITY)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, ULONG, PULONG);
static int securityInSystem(void)
{
    /* ObOpenObjectByPointer opens in the current process. Pre-2000 kernels
     * have no OBJ_KERNEL_HANDLE, so the open, query and close must run in the
     * System process; an attach to it when already there would bug check or
     * leave the caller attached, so the work runs directly when this is the
     * System process and on a system worker thread otherwise (record 0040,
     * 4.5). */
    return IoGetCurrentProcess() == PsInitialSystemProcess;
}
static long securityOpen(void *object, void **handle)
{
    OPEN_OBJECT open = (OPEN_OBJECT)WhSystemRoutine("ObOpenObjectByPointer");
    /* Kernel mode bypasses access checks; include the SACL as well as the
     * owner, group and DACL, so that no part of the descriptor is lost. */
    return open(object, 0, NULL, READ_CONTROL | ACCESS_SYSTEM_SECURITY, NULL, KernelMode, handle);
}
static long securityQuery(void *handle, void *buffer, unsigned long bytes, unsigned long *needed)
{
    QUERY_SECURITY query = (QUERY_SECURITY)WhSystemRoutine("ZwQuerySecurityObject");
    return query(handle, OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                 DACL_SECURITY_INFORMATION | SACL_SECURITY_INFORMATION, buffer, bytes, needed);
}
static void securityClose(void *handle) { ZwClose(handle); }
/* The worker record the pure routine owns is laid first, so its address is
 * the context the Queue and Wait hooks take; the work item, the event and
 * the routine to run are the host's own, after it. */
typedef struct {
    WH_SECURITY_WORKER Pure;
    void (*Routine)(void *);
    WORK_QUEUE_ITEM Item;
    KEVENT Done;
} SECURITY_WORKER;
static VOID NTAPI securityWorker(PVOID context)
{
    SECURITY_WORKER *w = context;
    w->Routine(w);
    KeSetEvent(&w->Done, IO_NO_INCREMENT, FALSE);
}
static void *securityAllocate(unsigned long bytes)
{
    (void)bytes;
    return ioAllocate(sizeof(SECURITY_WORKER));
}
static void securityQueue(void *context, void (*routine)(void *))
{
    SECURITY_WORKER *w = context;
    w->Routine = routine;
    KeInitializeEvent(&w->Done, NotificationEvent, FALSE);
    ExInitializeWorkItem(&w->Item, securityWorker, w);
    ExQueueWorkItem(&w->Item, DelayedWorkQueue);
}
static void securityWait(void *context)
{
    SECURITY_WORKER *w = context;
    KeWaitForSingleObject(&w->Done, Executive, KernelMode, FALSE, NULL);
}
static const WH_SECURITY_WORKER_OPS securityWorkerOps = {
    securityAllocate, ioFree, ioReference, ioDereference, securityQueue, securityWait
};
static long securityRunInSystem(WH_SECURITY_WORK *work)
{
    return WhSecurityRunWorker(&securityWorkerOps, work);
}
static const WH_SECURITY_OPS securityOps = { securityInSystem, securityRunInSystem, securityOpen, securityQuery, securityClose, ioAllocate, ioFree };
static NTSTATUS NTAPI obGetObjectSecurity(PVOID object, PSECURITY_DESCRIPTOR *descriptor, PBOOLEAN allocated)
{ return WhSecurityGet(&securityOps, object, (void **)descriptor, allocated); }
static VOID NTAPI obReleaseObjectSecurity(PSECURITY_DESCRIPTOR descriptor, BOOLEAN allocated)
{ WhSecurityRelease(&securityOps, descriptor, allocated); }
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
