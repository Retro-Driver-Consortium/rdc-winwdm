/* WDM 1.10 services no other file of the host carries (design record 0005,
 * section 3.5), and the hooks of the portable routines (kernel/wdmrtl.c,
 * kernel/wdmsvc.c). Used where the running kernel does not export the name.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "../kernel/wdm600memory.h"
#include "hcov2c.h"
#include "hpure.h"
#include "hirp.h"
#include "hruntime.h"
#include "../kernel/wdmshutdown.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "../kernel/wdmsd.h"

/* The export NT 3.1 has, not the DDK macro over KeTickCount (hkernel3.c). */
#undef KeQueryTickCount
NTKERNELAPI VOID NTAPI KeQueryTickCount(PLARGE_INTEGER count);

/* ------------------------------------------------------------------ */
/* Hooks of the portable routines                                      */
/* ------------------------------------------------------------------ */

static KSPIN_LOCK svcLock;             /* zero is free */

void *WkRtlAllocate(unsigned long bytes) { return ExAllocatePool(PagedPool, bytes); }
PVOID WkSvcAllocate(ULONG bytes) { return ExAllocatePool(NonPagedPool, bytes); }
VOID WkSvcFree(PVOID block) { ExFreePool(block); }
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver)
{
    return WhHoldDriverRegistration(driver);
}

VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver)
{
    WhDropDriverRegistration(driver);
}

static char ordinaryDriverCall;

PVOID WkSvcCallEnter(PDRIVER_OBJECT driver)
{
    WH_DRIVER *owner;
    if (!WhHoldDriverObjectWork(driver, &owner)) return NULL;
    return owner ? (PVOID)owner : &ordinaryDriverCall;
}

VOID WkSvcCallLeave(PVOID token)
{
    if (token != &ordinaryDriverCall) WhDropDriverWork((WH_DRIVER *)token);
}

ULONG WkSvcTimeIncrement(VOID) { return KeQueryTimeIncrement(); }

KIRQL WkSvcLock(VOID)
{
    KIRQL old;
    KeAcquireSpinLock(&svcLock, &old);
    return old;
}
VOID WkSvcUnlock(KIRQL old) { KeReleaseSpinLock(&svcLock, old); }

/* The cache is used at PASSIVE_LEVEL. Initialize its mutex at host start,
 * before any hosted driver can enter the cache. */
static FAST_MUTEX sdMutex;
static void sdInitialize(void)
{
    sdMutex.Count = 1;
    sdMutex.Owner = NULL;
    sdMutex.Contention = 0;
    KeInitializeEvent(&sdMutex.Event, SynchronizationEvent, FALSE);
}
void *WkSdAllocate(unsigned long bytes) { return ExAllocatePool(NonPagedPool, bytes); }
void WkSdFree(void *block) { ExFreePool(block); }
void WkSdLock(void) { WhExAcquireFastMutex(&sdMutex); }
void WkSdUnlock(void) { WhExReleaseFastMutex(&sdMutex); }

void WkRtlPureCall(void) { KeBugCheckEx(0x1e /* KMODE_EXCEPTION_NOT_HANDLED */, 0, 0, 0, 0); }

NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    return WhIoGetDeviceProperty(pdo, DevicePropertyDeviceDescription, bytes, buffer, needed);
}

/* ------------------------------------------------------------------ */
/* Remove locks: kernel/remove_lock.c, under the names drivers import  */
/* ------------------------------------------------------------------ */

VOID NTAPI WkIoInitializeRemoveLockEx(PVOID lock, ULONG tag, ULONG minutes, ULONG high, ULONG size);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PVOID lock, PVOID tag, PCSTR file, ULONG line, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockEx(PVOID lock, PVOID tag, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PVOID lock, PVOID tag, ULONG size);
/* kernel/irp.c, under the name a driver imports; no NT release exports it. */
VOID NTAPI WkIoReuseIrp(PIRP irp, NTSTATUS status);
/* These bindings cover allocation ownership through the final free. */
const WH_EXPORT WhNt3IrpOverride[] = {
    { "IoAllocateIrp", (PVOID)WhNt3AllocateIrp },
    { "IoMakeAssociatedIrp", (PVOID)WhNt3MakeAssociatedIrp },
    { "IoInitializeIrp", (PVOID)WkIoInitializeAllocatedIrp },
    { "IoFreeIrp", (PVOID)WhNt3FreeIrp },
    { "IoCallDriver", (PVOID)WhNt3CallDriver },
    { "IofCallDriver", (PVOID)WhNt3CallDriverFast },
    { "IoCompleteRequest", (PVOID)WhNt3CompleteRequest },
    { "IofCompleteRequest", (PVOID)WhNt3CompleteRequestFast },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */
/* The current thread                                                  */
/* ------------------------------------------------------------------ */

/* Where the kernel does not say: a system thread's calls are the kernel's;
 * any other thread's are taken for a user's, so that a driver which probes
 * for users probes (record 0005, question 42). */
static KPROCESSOR_MODE NTAPI exGetPreviousMode(VOID)
{
    return IoGetCurrentProcess() == PsInitialSystemProcess ? KernelMode : UserMode;
}

/* No NT release of the scope exports it, 4.0 included, and none has a
 * documented service that gives a thread's priority without setting one:
 * KeSetPriorityThread's answer would mean setting it and setting it back,
 * which another processor sees and may undo a change by. The priority is a
 * byte of the thread object that each kernel chooses the place of. The places
 * here are read from the kernels' own files, where KeSetPriorityThread loads
 * the priority it returns from that byte of its thread: the byte is the
 * object's (design record 0005, section 3.5). A kernel is known by its
 * image's time stamp and checksum; at the host's start the place is verified
 * at PASSIVE_LEVEL on a thread of the host's own. Another kernel, or a place
 * that does not verify, leaves the fallback unavailable. */
static const struct { ULONG Stamp, Checksum, At; } priorities[] = {
    { 0x2c51c0e8, 0x000c967a, 0x1cd },     /* NT 3.1 */
    { 0x2c51c08a, 0x000ca3d3, 0x1cd },     /* NT 3.1 x86 MP */
    { 0x2c921d20, 0x000c519c, 0x1cd },     /* NT 3.1, as its diskettes install it */
    { 0x2e6a07f7, 0x000bcfce, 0x1a1 },     /* NT 3.5, build 807 */
    { 0x2fc653bc, 0x000cec3e, 0x02f },     /* NT 3.51, build 1057 */
    { 0x3255a915, 0x000d90d0, 0x033 },     /* NT 4.0, build 1381 */
    { 0x3255a937, 0x000e76ab, 0x033 },     /* the same, NTKRNLMP.EXE */
};
typedef KPRIORITY (NTAPI *SET_PRIORITY)(PKTHREAD thread, KPRIORITY priority);
typedef NTSTATUS (NTAPI *CREATE_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
static ULONG priorityAt;
static KEVENT verified;

static WH_WAIT_HANDLE waitHandle;         /* NT 3.1 exports it as NtWaitForSingleObject alone */

/* The host's own threads (hpure.h): the system's side. */
static long ownReference(void *context, void *handle, void **object)
{
    (void)context;
    return ObReferenceObjectByHandle(handle, SYNCHRONIZE, NULL, KernelMode, object, NULL);
}
static void ownWaitObject(void *context, void *object)
{
    (void)context;
    WhWaitForSingleObject(object, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(object);
}
static void ownWaitHandle(void *context, void *handle)
{
    (void)context;
    WhWaitForHandle(waitHandle, handle);
}
static void ownClose(void *context, void *handle) { (void)context; ZwClose(handle); }

static VOID NTAPI verifiedThread(PVOID context)
{
    (void)context;
    KeWaitForSingleObject(&verified, Executive, KernelMode, FALSE, NULL);
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static void verifiedTell(void *context) { (void)context; KeSetEvent(&verified, IO_NO_INCREMENT, FALSE); }
static const WH_OWN_THREAD_OPS verifiedOps = { NULL, ownReference, verifiedTell, ownWaitObject, ownWaitHandle, ownClose };

/* Real-time priorities, which are neither boosted nor lowered, on a thread
 * that waits and that nobody else knows. It has ended when this returns. */
static BOOLEAN verifyPriority(ULONG at)
{
    static const UCHAR tried[] = { 17, 30, 19, 27 };
    SET_PRIORITY set = (SET_PRIORITY)WhSystemRoutine("KeSetPriorityThread");
    CREATE_THREAD create = (CREATE_THREAD)WhSystemRoutine("PsCreateSystemThread");
    HANDLE handle;
    WH_OWN_THREAD thread;
    ULONG i;
    BOOLEAN ok = FALSE;
    if (!set || !create || !waitHandle) return FALSE;
    KeInitializeEvent(&verified, NotificationEvent, FALSE);
    if (!NT_SUCCESS(create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, verifiedThread, NULL))) return FALSE;
    if (NT_SUCCESS(WhOwnThreadTake(&verifiedOps, &thread, handle)))
        for (i = 0, ok = TRUE; ok && i < sizeof(tried); ++i) {
            set(thread.Object, tried[i]);
            ok = ((volatile UCHAR *)thread.Object)[at] == tried[i];
        }
    WhOwnThreadEnd(&verifiedOps, &thread);
    return ok;
}

BOOLEAN WhPriorityAvailable(VOID) { return priorityAt != 0; }
static KPRIORITY NTAPI keQueryPriorityThread(PKTHREAD thread)
{
    return (KPRIORITY)((volatile SCHAR *)thread)[priorityAt];
}

/* ------------------------------------------------------------------ */
/* Interfaces' notices                                                 */
/* ------------------------------------------------------------------ */

/* Their routines run in a thread of the host's own: not inside the
 * IoSetDeviceInterfaceState that makes the change, where the device may not
 * have started, and not in a system worker, which a driver's start may wait
 * for. */
static KEVENT noticesEvent;
static WH_OWN_THREAD notices;
static volatile BOOLEAN noticesStop;

static VOID NTAPI noticesThread(PVOID context)
{
    LARGE_INTEGER again;
    BOOLEAN untold = FALSE;
    (void)context;
    for (;;) {
        again.QuadPart = -500000;      /* 50 ms, when there was no memory to tell with */
        KeWaitForSingleObject(&noticesEvent, Executive, KernelMode, FALSE, untold ? &again : NULL);
        if (noticesStop) break;
        untold = !WkNoticeTell();
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

VOID WhNoticesPending(VOID) { KeSetEvent(&noticesEvent, IO_NO_INCREMENT, FALSE); }
static void noticesTell(void *context)
{
    (void)context;
    noticesStop = TRUE;
    KeSetEvent(&noticesEvent, IO_NO_INCREMENT, FALSE);
}
static const WH_OWN_THREAD_OPS noticesOps = { NULL, ownReference, noticesTell, ownWaitObject, ownWaitHandle, ownClose };

/* ------------------------------------------------------------------ */
/* Idle detection's thread (kernel/wdmpower.c; design record 0185, 1.6) */
/* ------------------------------------------------------------------ */

static KEVENT idleEvent;
static WH_OWN_THREAD idle;

VOID WkSvcIdleWake(VOID) { KeSetEvent(&idleEvent, IO_NO_INCREMENT, FALSE); }

VOID WkSvcIdleWait(ULONG milliseconds)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)milliseconds * 10000;
    KeWaitForSingleObject(&idleEvent, Executive, KernelMode, FALSE,
        milliseconds == WK_IDLE_FOREVER ? NULL : &due);
}

/* The one thread asks: the time gone since it asked last is added up in 100
 * ns and given in milliseconds, so the tick count's wrap costs nothing. */
ULONG WkSvcIdleClock(VOID)
{
    static ULONG last, milliseconds, rest;
    LARGE_INTEGER tick;
    ULONGLONG passed;
    KeQueryTickCount(&tick);
    passed = (ULONGLONG)(ULONG)(tick.LowPart - last) * KeQueryTimeIncrement() + rest;
    last = tick.LowPart;
    milliseconds += (ULONG)(passed / 10000);
    rest = (ULONG)(passed % 10000);
    return milliseconds;
}

static VOID NTAPI idleThread(PVOID context)
{
    (void)context;
    WkPoIdleRun();
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void idleTell(void *context)
{
    (void)context;
    WkPoIdleClose();
}
static const WH_OWN_THREAD_OPS idleOps = { NULL, ownReference, idleTell, ownWaitObject, ownWaitHandle, ownClose };

VOID WkSvcIdleStart(VOID)
{
    CREATE_THREAD create = (CREATE_THREAD)WhSystemRoutine("PsCreateSystemThread");
    HANDLE handle;
    NTSTATUS status = STATUS_PROCEDURE_NOT_FOUND;
    KeInitializeEvent(&idleEvent, SynchronizationEvent, FALSE);
    WkPoIdleOpen();
    if (create) status = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, idleThread, NULL);
    if (NT_SUCCESS(status)) {
        status = WhOwnThreadTake(&idleOps, &idle, handle);
        if (!NT_SUCCESS(status)) WhOwnThreadEnd(&idleOps, &idle);
    } else WkPoIdleClose();
    if (!NT_SUCCESS(status)) WhLog("host: no thread for idle detection -> %x\n", status);
}

/* Before the shutdown's power pass, and when the host's start has failed.
 * The thread calls no driver, so the wait is for its own short work. */
VOID WhIdleEnd(VOID) { WhOwnThreadEnd(&idleOps, &idle); }

static ULONG runtimeAt;
BOOLEAN WhRuntimeAvailable(VOID) { return runtimeAt != 0; }
static ULONG NTAPI keQueryRuntimeThread(PKTHREAD thread, PULONG user)
{
    return WhRuntimeRead(thread, runtimeAt, user);
}

static WK_SHUTDOWN shutdownState;
static KEVENT shutdownEvent, shutdownWake, shutdownPublished, shutdownDrained;
static KTIMER shutdownBarrierTimer;     /* the barrier's one deadline (WhShutdownEvents) */
static WH_OWN_THREAD shutdownCoordinator;
static BOOLEAN shutdownStop;
static NTSTATUS shutdownRegistration = STATUS_DEVICE_NOT_READY;
static KSPIN_LOCK shutdownLock;
static PVOID shutdownAllocate(SIZE_T bytes) { return WhAlloc(NonPagedPool, bytes); }
static ULONG shutdownAcquire(VOID)
{
    KIRQL old;
    KeAcquireSpinLock(&shutdownLock, &old);
    return old;
}
static VOID shutdownRelease(ULONG old) { KeReleaseSpinLock(&shutdownLock, (KIRQL)old); }
static VOID shutdownReference(PVOID object)
{
    ObReferenceObjectByPointer(object, 0, NULL, KernelMode);
}
static VOID shutdownDereference(PVOID object) { ObDereferenceObject(object); }
static VOID shutdownSignal(VOID)
{
    KeSetEvent(&shutdownEvent, IO_NO_INCREMENT, FALSE);
    KeSetEvent(&shutdownPublished, IO_NO_INCREMENT, FALSE);
}
/* Ticks since the first reading, as 100 ns: the tick count's low part
 * wraps after years, not within a shutdown (systemTick, hmain.c). */
static ULONGLONG shutdownNow(VOID)
{
    static ULONG base;
    static BOOLEAN based;
    LARGE_INTEGER tick;
    KeQueryTickCount(&tick);
    if (!based) { base = tick.LowPart; based = TRUE; }
    return (ULONGLONG)(ULONG)(tick.LowPart - base) * KeQueryTimeIncrement();
}
static VOID shutdownWait(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    ULONG i;
    for (i = 0; i < count; ++i)
        KeWaitForSingleObject(objects[i], Executive, KernelMode, FALSE, timeout);
}
static BOOLEAN shutdownEnded(PVOID thread)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return KeWaitForSingleObject(thread, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS;
}
static VOID shutdownLog(PVOID thread)
{
    WhLog("host: shutdown thread %p did not end\n", thread);
}
static const WK_SHUTDOWN_OPS shutdownOps = {
    shutdownAllocate, WhFree, shutdownAcquire, shutdownRelease,
    shutdownReference, shutdownDereference, shutdownNow,
    shutdownSignal, shutdownWait, shutdownEnded, shutdownLog
};

static VOID NTAPI shutdownThread(PVOID context)
{
    (void)context;
    KeWaitForSingleObject(&shutdownWake, Executive, KernelMode, FALSE, NULL);
    if (!shutdownStop)
        WkShutdownDrain(&shutdownState, &shutdownOps, (ULONGLONG)3 * 10000000);
    KeSetEvent(&shutdownDrained, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void shutdownTell(void *context)
{
    (void)context;
    shutdownStop = TRUE;
    KeSetEvent(&shutdownWake, IO_NO_INCREMENT, FALSE);
}
static const WH_OWN_THREAD_OPS shutdownThreadOps = {
    NULL, ownReference, shutdownTell, ownWaitObject, ownWaitHandle, ownClose
};

static NTSTATUS NTAPI poRequestShutdownEvent(PVOID *event)
{
    NTSTATUS status;
    if (event) *event = NULL;
    if (!NT_SUCCESS(shutdownRegistration)) return shutdownRegistration;
    status = WkShutdownRequest(&shutdownState, &shutdownOps, KeGetCurrentThread());
    if (NT_SUCCESS(status) && event) *event = &shutdownEvent;
    return status;
}

VOID WhShutdownNotificationStatus(NTSTATUS status)
{
    if (NT_SUCCESS(shutdownRegistration)) {
        shutdownRegistration = status;
        if (!NT_SUCCESS(status))
            WhOwnThreadEnd(&shutdownThreadOps, &shutdownCoordinator);
    }
}

VOID WhShutdownEvents(VOID)
{
    /* The legacy shutdown callback supplies the trigger. The coordinator
     * publishes the event before the callback proceeds, then waits on its
     * own thread so it cannot block another shutdown IRP callback. */
    /* Record 0040, section 4.5: one deadline of 3 s from the first call,
     * shared by the publication, the drain and every later call (the
     * dispatch's, then the shutdown work's), so the host's shutdown never
     * waits on them longer in all. It is a notification timer armed once:
     * each wait takes it with its event, so no time a caller spends between
     * waits is counted again, and it stays signalled for later calls. The
     * calls come one after another. */
    static BOOLEAN begun, logged;
    PVOID objects[2];
    LARGE_INTEGER due;
    if (!shutdownCoordinator.Object) return;
    if (!begun) {
        due.QuadPart = -WK_S64C(3) * 10000000;
        KeSetTimer(&shutdownBarrierTimer, due, NULL);
        begun = TRUE;
    }
    KeSetEvent(&shutdownWake, IO_NO_INCREMENT, FALSE);
    objects[1] = &shutdownBarrierTimer;
    objects[0] = &shutdownPublished;
    if (KeWaitForMultipleObjects(2, objects, WaitAny, Executive, KernelMode, FALSE, NULL, NULL) == STATUS_WAIT_0) {
        objects[0] = &shutdownDrained;
        if (KeWaitForMultipleObjects(2, objects, WaitAny, Executive, KernelMode, FALSE, NULL, NULL) == STATUS_WAIT_0)
            return;
    }
    if (!logged) WhLog("host: shutdown goes on with registered threads still running\n");
    logged = TRUE;
}

static NTSTATUS probeInitialize(CREATE_THREAD create);
static VOID raiseInit(CREATE_THREAD create);
static void probeExit(void);

/* At the host's start, before any hosted driver is loaded. */
void WhIo120Init(ULONG stamp, ULONG checksum);
void WhNtExecutiveInit(void);
VOID WhUuidInitialize(VOID);
VOID WhObjectTypesInit(VOID);
NTSTATUS WhWdmInit(VOID)
{
    CREATE_THREAD create = (CREATE_THREAD)WhSystemRoutine("PsCreateSystemThread");
    PIMAGE_NT_HEADERS nt = WhImageHeaders(WhFindModule("ntoskrnl.exe")->Base);
    HANDLE handle;
    NTSTATUS status;
    ULONG i;
    sdInitialize();
    WhNtExecutiveInit();
    WhNtVersionInit();
    WhIo120Init(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    WhCov2cInit();
    WhUuidInitialize();
    runtimeAt = WhRuntimeOffset(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    if (!runtimeAt && !WhSystemRoutine("KeQueryRuntimeThread"))
        WhLog("host: KeQueryRuntimeThread unavailable for kernel %08x %08x: unverified thread-time layout\n",
              nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    KeInitializeEvent(&shutdownEvent, NotificationEvent, FALSE);
    KeInitializeEvent(&shutdownWake, NotificationEvent, FALSE);
    KeInitializeEvent(&shutdownPublished, NotificationEvent, FALSE);
    KeInitializeEvent(&shutdownDrained, NotificationEvent, FALSE);
    KeInitializeTimer(&shutdownBarrierTimer);
    KeInitializeSpinLock(&shutdownLock);
    waitHandle = (WH_WAIT_HANDLE)WhSystemRoutine("NtWaitForSingleObject");
    for (i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i)
        if (nt->FileHeader.TimeDateStamp == priorities[i].Stamp && nt->OptionalHeader.CheckSum == priorities[i].Checksum &&
            verifyPriority(priorities[i].At)) priorityAt = priorities[i].At;
    WhLog("host: kernel image %08x %08x, a thread's priority is %s %x\n", nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum,
          priorityAt ? "its byte" : "not known", priorityAt);
    WhObjectTypesInit();
    WhNpxInit(nt);
    KeInitializeEvent(&noticesEvent, SynchronizationEvent, FALSE);
    WhInterfaceLockInit();
    if (!create || !waitHandle) return STATUS_PROCEDURE_NOT_FOUND;
    raiseInit(create);
    status = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, noticesThread, NULL);
    if (!NT_SUCCESS(status)) return status;
    status = WhOwnThreadTake(&noticesOps, &notices, handle);
    if (!NT_SUCCESS(status)) {
        WhOwnThreadEnd(&noticesOps, &notices);
        return status;
    }
    shutdownRegistration = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, shutdownThread, NULL);
    if (NT_SUCCESS(shutdownRegistration)) {
        shutdownRegistration = WhOwnThreadTake(&shutdownThreadOps, &shutdownCoordinator, handle);
        if (!NT_SUCCESS(shutdownRegistration))
            WhOwnThreadEnd(&shutdownThreadOps, &shutdownCoordinator);
    }
    status = probeInitialize(create);
    if (!NT_SUCCESS(status)) WhLog("host: no thread for remote MDLs -> %x\n", status);
    WkSvcIdleStart();
    return STATUS_SUCCESS;
}

/* The host's load has failed after WhWdmInit: the thread ends before the
 * image goes. */
VOID WhWdmExit(VOID)
{
    WhIdleEnd();
    probeExit();
    WhOwnThreadEnd(&shutdownThreadOps, &shutdownCoordinator);
    WhOwnThreadEnd(&noticesOps, &notices);
    /* No timer of the image's own is left queued when it goes. */
    KeCancelTimer(&shutdownBarrierTimer);
}

/* ------------------------------------------------------------------ */
/* Formats                                                             */
/* ------------------------------------------------------------------ */

/* The formatters NT 3.1 to 3.51 export do not know I64, which a WDM 1.10
 * driver prints with (read: docs/testing/wdm-110-surface.md, section 4.2);
 * there the portable ones are taken first (hexport.c). Names only: the
 * addresses are the portable table's. */
const WH_EXPORT WhNt3Formats[] = {
    { "sprintf", NULL }, { "_snprintf", NULL }, { "vsprintf", NULL }, { "_vsnprintf", NULL },
    { "swprintf", NULL }, { "_snwprintf", NULL }, { "_vsnwprintf", NULL },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */
/* Exceptions                                                          */
/* ------------------------------------------------------------------ */

/* NT 3.51 has ExRaiseException. NT 3.1 and 3.5 can raise a status alone,
 * the record's flags and parameters lost; there an image's import is bound to
 * wkseh.asm's WkHostRaiseException instead (hexport.c, WhRaiseRoutine), which
 * dispatches the whole record over the thread's own chain with
 * kernel/wkseh_disp.c, below DISPATCH_LEVEL (design record 0185, section 3).
 * What follows is that dispatcher's backend. */
#include "../kernel/wkseh.h"
#include "../kernel/wkseh_disp.h"

unsigned long WkSehHostReady;          /* the start's check: FS follows the thread (wkseh.asm) */
int WkSehActive(void) { return WkSehHostReady != 0; }

/* SET_OF_INVALID_CONTEXT: a continuation off the raiser's stack. */
void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context)
{
    KeBugCheckEx(0x30, esp, previous, (ULONG_PTR)context, 0);
}

/* A raise that no handler took, or that this dispatcher does not serve: the
 * system's own, of the status alone. */
static VOID raiseStatus(ULONG code)
{
    VOID (NTAPI *raise)(NTSTATUS) = (VOID (NTAPI *)(NTSTATUS))WhSystemRoutine("ExRaiseStatus");
    if (raise) raise((NTSTATUS)code);
    KeBugCheckEx(0x1e, code, 0, 0, 0);
}
void WkSehUnhandled(WK_SEH_RECORD *record) { raiseStatus(record->Code); }

/* Called as the driver called, from wkseh.asm. */
void __stdcall WkHostRaiseFallback(WK_SEH_RECORD *record)
{
    static LONG logged;
    if (KeGetCurrentIrql() == DISPATCH_LEVEL && WhInterlockedAdd(&logged, 1) <= 4)
        WhLog("host: raise of %x at IRQL 2: fallback\n", record->Code);
    raiseStatus(record->Code);
}

/* The chain and the stack's bounds that FS names are this thread's. */
static BOOLEAN raiseFollows(VOID)
{
    ULONG here = (ULONG)&here, base, limit = 0;
    WK_SEH_REG *head = WkSehHead();
    __asm {
        mov eax, fs:[8]
        mov limit, eax
    }
    base = WkSehBase();
    if (here < limit || here >= base || base - here > KERNEL_STACK_SIZE) return FALSE;
    return (BOOLEAN)(head == WK_SEH_END || ((ULONG)head >= here && base - (ULONG)head >= sizeof(WK_SEH_REG) && (ULONG)head < base));
}

static BOOLEAN raiseThreadFollows;
static VOID NTAPI raiseCheckThread(PVOID context)
{
    (void)context;
    raiseThreadFollows = raiseFollows();
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static void raiseTell(void *context) { (void)context; }     /* it ends by itself */
static const WH_OWN_THREAD_OPS raiseThreadOps = {
    NULL, ownReference, raiseTell, ownWaitObject, ownWaitHandle, ownClose
};

/* In the start's thread and in a second one, the host's own: that FS follows
 * the thread. The second has ended before this returns, however late it is
 * run, so that a start that fails later leaves nothing with an address in the
 * image; a work item of the system's could not be waited for so, since its
 * routine is still in the image when it tells. Each raise looks at its own
 * stack again. */
static VOID raiseInit(CREATE_THREAD create)
{
    WH_OWN_THREAD thread;
    HANDLE handle;
    if (WhNtVersion != 0x0310 && WhNtVersion != 0x0350) return;
    if (raiseFollows() && NT_SUCCESS(create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, raiseCheckThread, NULL))) {
        WhOwnThreadTake(&raiseThreadOps, &thread, handle);
        WhOwnThreadEnd(&raiseThreadOps, &thread);
        if (raiseThreadFollows) WkSehHostReady = 1;
    }
    WhLog("host: RtlRaiseException: %s\n", WkSehHostReady ? "the whole record, below DISPATCH_LEVEL" : "the status alone");
}

/* The assembly's own entry, not a routine of C before it: the exception's
 * address and context are the driver's call's. */
PVOID WhRaiseRoutine(VOID)
{
    return WhNtVersion == 0x0310 || WhNtVersion == 0x0350 ? (PVOID)WkHostRaiseException : NULL;
}

typedef VOID (NTAPI *RAISE)(PEXCEPTION_RECORD record);
typedef VOID (NTAPI *RAISE_STATUS)(NTSTATUS status);
static VOID NTAPI rtlRaiseException(PEXCEPTION_RECORD record)
{
    RAISE raise = (RAISE)WhSystemRoutine("ExRaiseException");
    RAISE_STATUS status = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(record);
    else if (status) status(record->ExceptionCode);
}

/* ------------------------------------------------------------------ */
/* Memory                                                              */
/* ------------------------------------------------------------------ */

typedef VOID (NTAPI *WH_ATTACH_PROCESS)(PEPROCESS process);
typedef VOID (NTAPI *WH_DETACH_PROCESS)(VOID);
typedef PEPROCESS (NTAPI *WH_THREAD_PROCESS)(PVOID thread);

typedef struct _WH_PROCESS_PROBE {
    struct _WH_PROCESS_PROBE *Next;
    KEVENT Done;
    PMDL Mdl;
    PEPROCESS Process;
    KPROCESSOR_MODE Mode;
    LOCK_OPERATION Operation;
    BOOLEAN Raised;
    EXCEPTION_RECORD Exception;
} WH_PROCESS_PROBE;

static WH_ATTACH_PROCESS probeAttach;
static WH_DETACH_PROCESS probeDetach;
static WH_THREAD_PROCESS probeThreadProcess;
static RAISE probeRaise;
static RAISE_STATUS probeRaiseStatus;
static WH_OWN_THREAD probeWorker;
static WH_PROCESS_PROBE *probeHead, *probeTail;
static KSPIN_LOCK probeLock;
static KEVENT probeWake;
static BOOLEAN probeStop;

static LONG captureProbeException(WH_PROCESS_PROBE *probe, PEXCEPTION_RECORD record)
{
    probe->Exception = *record;
    /* The native exception chain and its contexts belong to the faulting
     * stack. Only the probe's own exception record survives the unwind. */
    probe->Exception.ExceptionRecord = NULL;
    probe->Raised = TRUE;
    return EXCEPTION_EXECUTE_HANDLER;
}

/* The legacy KeAttachProcess/KeDetachProcess pair in the NT Attach
 * Process Design Note takes a single attachment per thread.
 * Catch the probe locally so caller filters run after the detach, too. */
static VOID attachedProbe(WH_PROCESS_PROBE *probe)
{
    BOOLEAN attached = probe->Process != IoGetCurrentProcess();
    __try {
        if (attached) probeAttach(probe->Process);
        __try {
            MmProbeAndLockPages(probe->Mdl, probe->Mode, probe->Operation);
        } __finally {
            if (attached) probeDetach();
        }
    } __except (captureProbeException(probe,
        ((PEXCEPTION_POINTERS)GetExceptionInformation())->ExceptionRecord)) {
    }
}

static VOID NTAPI processProbeThread(PVOID context)
{
    WH_PROCESS_PROBE *probe;
    KIRQL old;
    (void)context;
    for (;;) {
        KeWaitForSingleObject(&probeWake, Executive, KernelMode, FALSE, NULL);
        if (probeStop) break;
        for (;;) {
            KeAcquireSpinLock(&probeLock, &old);
            probe = probeHead;
            if (probe) {
                probeHead = probe->Next;
                if (!probeHead) probeTail = NULL;
            }
            KeReleaseSpinLock(&probeLock, old);
            if (!probe) break;
            attachedProbe(probe);
            KeSetEvent(&probe->Done, IO_NO_INCREMENT, FALSE);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void probeTell(void *context)
{
    (void)context;
    probeStop = TRUE;
    KeSetEvent(&probeWake, IO_NO_INCREMENT, FALSE);
}
static const WH_OWN_THREAD_OPS probeThreadOps = {
    NULL, ownReference, probeTell, ownWaitObject, ownWaitHandle, ownClose
};

static NTSTATUS probeInitialize(CREATE_THREAD create)
{
    HANDLE handle;
    NTSTATUS status;
    probeAttach = (WH_ATTACH_PROCESS)WhSystemRoutine("KeAttachProcess");
    probeDetach = (WH_DETACH_PROCESS)WhSystemRoutine("KeDetachProcess");
    probeThreadProcess = (WH_THREAD_PROCESS)WhSystemRoutine("IoThreadToProcess");
    probeRaise = (RAISE)WhSystemRoutine("ExRaiseException");
    probeRaiseStatus = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (!probeAttach || !probeDetach || !probeRaiseStatus) return STATUS_PROCEDURE_NOT_FOUND;
    KeInitializeEvent(&probeWake, SynchronizationEvent, FALSE);
    status = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, processProbeThread, NULL);
    if (NT_SUCCESS(status)) {
        status = WhOwnThreadTake(&probeThreadOps, &probeWorker, handle);
        if (!NT_SUCCESS(status)) WhOwnThreadEnd(&probeThreadOps, &probeWorker);
    }
    return status;
}

static void probeExit(void) { WhOwnThreadEnd(&probeThreadOps, &probeWorker); }
BOOLEAN WhProcessProbeAvailable(VOID) { return probeWorker.Object != NULL; }

static VOID NTAPI mmProbeAndLockProcessPages(PMDL mdl, PEPROCESS process, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    WH_PROCESS_PROBE probe;
    PEPROCESS current = IoGetCurrentProcess();
    PVOID thread;
    KIRQL old;
    if (process == current) {
        MmProbeAndLockPages(mdl, mode, operation);
        return;
    }
    /* Another process's pages are reached by attaching to it or by a wait
     * for the probing thread: both need APC_LEVEL or below, as XP's
     * KeStackAttachProcess path does. */
    if (KeGetCurrentIrql() > APC_LEVEL) {
        probeRaiseStatus(STATUS_NOT_SUPPORTED);
        return;
    }
    probe.Next = NULL;
    probe.Mdl = mdl;
    probe.Process = process;
    probe.Mode = mode;
    probe.Operation = operation;
    probe.Raised = FALSE;
    thread = KeGetCurrentThread();
    if (probeThreadProcess && probeThreadProcess(thread) == current)
        attachedProbe(&probe);
    else {
        /* A lower driver entered by a fault on the probing thread must
         * not enqueue another attachment and wait on that same thread. */
        if (thread == probeWorker.Object) {
            probeRaiseStatus(STATUS_NOT_SUPPORTED);
            return;
        }
        /* IoThreadToProcess is absent on NT 3.1. Use a known unattached
         * thread there and for callers already attached on later kernels.
         * The nonalertable KernelMode wait keeps this stack resident. */
        KeInitializeEvent(&probe.Done, NotificationEvent, FALSE);
        KeAcquireSpinLock(&probeLock, &old);
        if (probeTail) probeTail->Next = &probe;
        else probeHead = &probe;
        probeTail = &probe;
        KeReleaseSpinLock(&probeLock, old);
        KeSetEvent(&probeWake, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(&probe.Done, Executive, KernelMode, FALSE, NULL);
    }
    if (probe.Raised) {
        if (probeRaise) probeRaise(&probe.Exception);
        probeRaiseStatus(probe.Exception.ExceptionCode);
    }
}

/* Design record 0063, section 3.4 and question 592. Legacy NT gives us
 * cached contiguous pages and no native way to change their cache type.
 * Retag their existing mapping only on a known UP, non-PAE x86 host.
 * No I/O alias is made. WC/USWC need PAT programming and alias proof. */
NTKERNELAPI PVOID NTAPI MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest);
NTKERNELAPI VOID NTAPI MmFreeContiguousMemory(PVOID base);
NTKERNELAPI BOOLEAN NTAPI MmIsAddressValid(PVOID address);

WK_STATIC_ASSERT(MmNonCached == WH_NONCACHED && MmCached == WH_CACHED &&
    MmWriteCombined == WH_WRITE_COMBINED && MmHardwareCoherentCached == WH_HARDWARE_COHERENT &&
    MmNonCachedUnordered == WH_NONCACHED_UNORDERED && MmUSWCCached == WH_USWC);

#define WH_RETAG_TRIES 8
static KSPIN_LOCK contiguousLock;     /* zero is free */
static WH_CONTIGUOUS contiguous[WH_CONTIGUOUS_SLOTS];

static PVOID contiguousAllocate(void *context, unsigned long bytes, WK_U64 highest)
{
    PHYSICAL_ADDRESS limit;
    (void)context;
    limit.QuadPart = (LONGLONG)highest;
    return MmAllocateContiguousMemory(bytes, limit);
}

static WK_U64 contiguousPhysical(void *context, void *base)
{
    (void)context;
    return (WK_U64)MmGetPhysicalAddress(base).QuadPart;
}

static void contiguousFree(void *context, void *base)
{
    (void)context;
    MmFreeContiguousMemory(base);
}

/* Intel SDM vol. 2, CPUID, and vol. 3A, 32-bit paging and memory cache
 * control. Require CPUID and a CR4-capable CPU, which also gives us
 * INVLPG and WBINVD. If PAT is supported, verify WB at index 0 and UC at
 * index 3: PCD|PWT alone cannot establish UC with a reprogrammed PAT. */
static BOOLEAN contiguousCpu(int *pae)
{
    ULONG changed, maxLeaf, features, cr4value, cr0value, pat = 6;
#if defined(_MSC_VER)
    __asm {
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        mov changed, eax
    }
    if (!(changed & 0x200000UL)) return FALSE;
    /* MSVC sees the parsed register writes, but not the emitted ones. */
    __asm {
        push ebx
        xor eax, eax
        xor ecx, ecx
        xor edx, edx
        _emit 0x0f
        _emit 0xa2
        pop ebx
        mov maxLeaf, eax
    }
    if (!maxLeaf) return FALSE;
    __asm {
        push ebx
        mov eax, 1
        xor ecx, ecx
        xor edx, edx
        _emit 0x0f
        _emit 0xa2
        pop ebx
        mov features, edx
    }
    if (!(*(volatile ULONG *)&features & 0x4eUL)) return FALSE; /* VME, DE, PSE or PAE */
    __asm {
        xor eax, eax
        _emit 0x0f
        _emit 0x20
        _emit 0xe0                       /* mov eax, cr4 */
        mov cr4value, eax
        mov eax, cr0
        mov cr0value, eax
    }
    if (features & 0x10000UL) {
        if (!(features & 0x20UL)) return FALSE;
        __asm {
            mov ecx, 277h                /* IA32_PAT */
            xor eax, eax
            xor edx, edx
            _emit 0x0f
            _emit 0x32                   /* rdmsr */
            mov pat, eax
        }
    }
#else
    {
        ULONG before;
        __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                          : "=&r"(before), "=&r"(changed) : : "cc", "memory");
        changed ^= before;
    }
    if (!(changed & 0x200000UL)) return FALSE;
    __asm__ volatile ("cpuid" : "=a"(maxLeaf) : "a"(0) : "ebx", "ecx", "edx");
    if (!maxLeaf) return FALSE;
    __asm__ volatile ("cpuid" : "=d"(features), "=a"(maxLeaf) : "a"(1) : "ebx", "ecx");
    if (!(features & 0x4eUL)) return FALSE;
    __asm__ volatile ("movl %%cr4, %0" : "=r"(cr4value));
    __asm__ volatile ("movl %%cr0, %0" : "=r"(cr0value));
    if (features & 0x10000UL) {
        if (!(features & 0x20UL)) return FALSE;
        __asm__ volatile ("rdmsr" : "=a"(pat) : "c"(0x277) : "edx");
    }
#endif
    *pae = (cr4value & 0x20UL) != 0;
    if ((cr0value & 0x60000000UL) || (pat & 0xff0000ffUL) != 6)
        WhLog("host: noncached refused: cr0 %08x pat %08x features %08x\n", cr0value, pat, features);
    return !(cr0value & 0x60000000UL) && (pat & 0xff0000ffUL) == 6;
}

static void contiguousFlush(void)
{
#if defined(_MSC_VER)
    __asm { wbinvd }
#else
    __asm__ volatile ("wbinvd" : : : "memory");
#endif
}

void WhX86Invalidate(ULONG address)
{
#if defined(_MSC_VER)
    __asm { mov eax, address }
    __asm { invlpg [eax] }
#else
    __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
#endif
}

static BOOLEAN x86PageCache;

void WhX86Init(void)
{
    x86PageCache = WkCcHasXadd();
}

BOOLEAN WhX86PageCache(void)
{
    return x86PageCache;
}

void WhX86ReloadDirectory(void)
{
#if defined(_MSC_VER)
    __asm { mov eax, cr3 }
    __asm { mov cr3, eax }
#else
    __asm__ volatile ("movl %%cr3, %%eax; movl %%eax, %%cr3" : : : "eax", "memory");
#endif
}

volatile ULONG *WhX86Directory(void)
{
    volatile ULONG *directory = (volatile ULONG *)0xc0300000UL;
    ULONG root;
    PHYSICAL_ADDRESS physical;
#if defined(_MSC_VER)
    __asm { mov eax, cr3 }
    __asm { mov root, eax }
#else
    __asm__ volatile ("movl %%cr3, %0" : "=r"(root));
#endif
    /* Verify the recursive slot against CR3 before trusting the layout. */
    root &= WH_X86_FRAME;
    if (!MmIsAddressValid((PVOID)directory)) { WhLog("host: x86 self-map refused: invalid\n"); return NULL; }
    physical = MmGetPhysicalAddress((PVOID)directory);
    if (physical.HighPart || physical.LowPart != root ||
        (directory[0x300] & (WH_X86_FRAME | WH_X86_PRESENT | WH_X86_WRITE | WH_X86_PS)) !=
        (root | WH_X86_PRESENT | WH_X86_WRITE)) {
        WhLog("host: x86 self-map refused: cr3 %08x phys %08x pde300 %08x\n", root,
              physical.LowPart, (ULONG)directory[0x300]);
        return NULL;
    }
    return directory;
}

volatile ULONG *WhX86Table(ULONG dir)
{
    return (volatile ULONG *)(0xc0000000UL + (dir << 12));
}

/* The new allocation is still private, so other processes cannot have
 * legitimate client mappings of it. Check the active directory, including
 * NT's shared system mappings, for a second mapping of its owned frames
 * (for example a permanent kernel direct map). Any alias bars retagging. */
static BOOLEAN contiguousUnaliased(volatile ULONG *directory, ULONG base, ULONG first, ULONG last)
{
    ULONG dir, index;
    for (dir = 0; dir < 1024; ++dir) {
        ULONG pde = directory[dir];
        volatile ULONG *table;
        if (!(pde & WH_X86_PRESENT)) continue;
        if (pde & WH_X86_PS) {
            if (WhContiguousLargeAlias(pde, first, last)) {
                WhLog("host: noncached refused: large page alias pde[%u] %08x\n", dir, pde);
                return FALSE;
            }
            continue;
        }
        table = WhX86Table(dir);
        for (index = 0; index < 1024; ++index) {
            ULONG pte = table[index], frame = pte & WH_X86_FRAME;
            ULONG address = (dir << 22) | (index << 12);
            if ((pte & WH_X86_PRESENT) && frame >= first && frame <= last &&
                (address < base || address - base != frame - first)) {
                WhLog("host: noncached refused: alias va %08x pte %08x of frame %08x\n", address, pte, frame);
                return FALSE;
            }
        }
    }
    return TRUE;
}

/* Called under contiguousLock on a UP host. Check every leaf and its PFN
 * before writing any PTE. We accept only the native WB selector (all three
 * cache bits clear), so restoring exactly that selector needs no per-page
 * storage. The short update is interrupt-masked to keep the cache and TLB
 * transition together. Native allocation and free run outside the lock. */
static BOOLEAN contiguousRetag(const WH_CONTIGUOUS *block, BOOLEAN uncached)
{
    ULONG base = (ULONG)block->Base, first = (ULONG)block->Physical;
    ULONG offset = 0, last = (block->Bytes - 1) & WH_X86_FRAME;
    ULONG updated, oldBits, pde, pte, address;
    ULONG cacheBits = uncached ? WH_X86_CACHE : 0;
    volatile ULONG *directory = WhX86Directory();
    if (!directory || ((base | first) & 0xfffUL) || base < 0x80000000UL ||
        base + last < base) {
        WhLog("host: noncached refused: dir %p base %08x phys %08x\n", directory, base, first);
        return FALSE;
    }
    if (uncached && !contiguousUnaliased(directory, base, first, first + last)) return FALSE;

    for (;;) {
        address = base + offset;
        pde = directory[address >> 22];
        if ((pde & (WH_X86_PRESENT | WH_X86_WRITE | WH_X86_PS)) !=
            (WH_X86_PRESENT | WH_X86_WRITE)) {
            WhLog("host: retag refused: va %08x pde %08x\n", address, pde);
            return FALSE;
        }
        pte = WhX86Table(address >> 22)[(address >> 12) & 0x3ffUL];
        if (!WhContiguousPte(pde, pte, cacheBits, &updated, &oldBits) ||
            (pte & WH_X86_FRAME) != first + offset ||
            (uncached && ((pte & WH_X86_PS) || oldBits != 0))) {
            WhLog("host: retag refused: va %08x pde %08x pte %08x expect frame %08x\n", address, pde, pte, first + offset);
            return FALSE;
        }
        if (offset == last) break;
        offset += PAGE_SIZE;
    }

    /* Callers cannot access the block during allocation or free. Keep
     * interrupts off only for one batch and its cache/TLB transition. */
    for (offset = 0; offset <= last;) {
        unsigned pages = WhContiguousRetagPages((last - offset) / PAGE_SIZE + 1);
        ULONG flags = WkCcSaveDisable();
        if (!uncached) contiguousFlush();
        while (pages--) {
            volatile ULONG *leaf;
            address = base + offset;
            leaf = &WhX86Table(address >> 22)[(address >> 12) & 0x3ffUL];
            *leaf = WhContiguousCacheBits(*leaf & ~WH_X86_PS, cacheBits);
            WhX86Invalidate(address);
            offset += PAGE_SIZE;
        }
        if (uncached) contiguousFlush();
        WkCcRestore(flags);
    }
    return TRUE;
}

static PVOID NTAPI mmAllocateContiguousMemorySpecifyCache(SIZE_T bytes, PHYSICAL_ADDRESS lowest,
    PHYSICAL_ADDRESS highest, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{
    static const WH_CONTIGUOUS_OPS ops = { NULL, contiguousAllocate, contiguousPhysical, contiguousFree };
    int policy = WhContiguousCache(cache, 1, 0);
    KIRQL old;
    WK_U64 physical;
    PVOID base, result = NULL, held[WH_RETAG_TRIES];
    ULONG attempt, heldCount = 0;
    unsigned remaining;
    WH_CONTIGUOUS *slot;
    if (policy == WH_CACHE_REFUSE || !bytes || lowest.QuadPart < 0 ||
        highest.QuadPart < 0 || boundary.QuadPart < 0) return NULL;
    /* A retagged block must own whole pages: the system hands a sub-page
     * request a pool block that shares its page with other data. */
    if (policy == WH_CACHE_RETAG && bytes > 0x7fffffffUL) return NULL;
    if (policy == WH_CACHE_RETAG) bytes = (bytes + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1);
    if (policy == WH_CACHE_RETAG) {
        PCCHAR count = WhSystemRoutine("KeNumberProcessors");
        int pae = 0;
        /* A missing count cannot establish UP. MP would need a global cache
         * and TLB shootdown. PAE needs a different walk and PTE update. */
        if (!count || *count != 1 || !contiguousCpu(&pae) ||
            WhContiguousCache(cache, 1, pae) != WH_CACHE_RETAG) {
            WhLog("host: noncached refused: cpus %p/%d cpu-ok-or-pae %d\n", count, count ? (int)*count : -1, pae);
            return NULL;
        }
    }

    /* A block the system maps with a 4 MB page (low memory on NT 4.0) cannot
     * be retagged page by page. Keep such blocks while the next try is made, so
     * that it lands elsewhere, then give them all back. */
    remaining = WhContiguousTries((ULONG)bytes);
    for (attempt = 0; attempt < WH_RETAG_TRIES && remaining; ++attempt) {
        base = WhContiguousSearch(&ops, (ULONG)bytes, (WK_U64)lowest.QuadPart,
            (WK_U64)highest.QuadPart, (WK_U64)boundary.QuadPart, &physical, &remaining);
        if (!base) { WhLog("host: contiguous search found no block (cache %d)\n", (int)cache); break; }
        KeAcquireSpinLock(&contiguousLock, &old);
        slot = WhContiguousInsert(contiguous, base, (ULONG)bytes, cache, physical);
        if (slot && policy == WH_CACHE_RETAG && !contiguousRetag(slot, TRUE)) {
            WhContiguousRemove(slot);
            slot = NULL;
        }
        KeReleaseSpinLock(&contiguousLock, old);
        if (slot) { result = base; break; }
        WhLog("host: contiguous block %p refused (table full or retag failed)\n", base);
        if (policy != WH_CACHE_RETAG) { MmFreeContiguousMemory(base); break; }
        held[heldCount++] = base;
    }
    while (heldCount) MmFreeContiguousMemory(held[--heldCount]);
    return result;
}

/* A tracked block belongs to the native allocator even when the caller
 * uses a different free entry point. Restore its recorded cache policy
 * before returning it to the allocator. A recognized base is handled
 * even if it must be retained. */
BOOLEAN WhFreeTrackedContiguousMemory(PVOID base, const SIZE_T *bytes)
{
    WH_CONTIGUOUS *slot;
    KIRQL old;
    int retag;
    SIZE_T size;

    KeAcquireSpinLock(&contiguousLock, &old);
    slot = WhContiguousLookup(contiguous, base);
    if (!slot) {
        KeReleaseSpinLock(&contiguousLock, old);
        return FALSE;
    }
    retag = WhContiguousCache(slot->Cache, 1, 0) == WH_CACHE_RETAG;
    if (bytes) {
        size = *bytes;
        if (retag && size <= 0x7fffffffUL)
            size = (size + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1);
        if (size != slot->Bytes) {
            KeReleaseSpinLock(&contiguousLock, old);
            WhLog("host: contiguous free of %p refused: mismatched size\n", base);
            return TRUE;
        }
    }
    if (retag && !contiguousRetag(slot, FALSE)) {
        KeReleaseSpinLock(&contiguousLock, old);
        /* The allocator must not hand uncached pages to the next caller. */
        WhLog("host: contiguous free of %p refused: cannot restore cached PTEs\n", base);
        return TRUE;
    }
    WhContiguousRemove(slot);
    KeReleaseSpinLock(&contiguousLock, old);
    MmFreeContiguousMemory(base);
    return TRUE;
}

static VOID NTAPI mmFreeContiguousMemorySpecifyCache(PVOID base, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    (void)cache;
    if (!WhFreeTrackedContiguousMemory(base, &bytes))
        WhLog("host: contiguous free of %p refused: unknown base\n", base);
}

/* ------------------------------------------------------------------ */
/* WDM 1.20's MDLs (design record 0040, section 4.4)                   */
/* ------------------------------------------------------------------ */

/* The records of MmAdvanceMdl and of the pages for an MDL, each list under
 * one spin lock. */
static KSPIN_LOCK mdlLock;             /* zero is free */
static WH_ADVANCED *advanced;
static WH_PAGES_RECORD *pagesRecords;

static WH_SPAN spanOf(PMDL mdl)
{
    WH_SPAN s;
    s.StartVa = (unsigned char *)mdl->StartVa;
    s.ByteOffset = mdl->ByteOffset;
    s.ByteCount = mdl->ByteCount;
    s.MappedVa = (unsigned char *)mdl->MappedSystemVa;
    return s;
}

static VOID spanTo(PMDL mdl, const WH_SPAN *s)
{
    mdl->StartVa = s->StartVa;
    mdl->ByteOffset = s->ByteOffset;
    mdl->ByteCount = s->ByteCount;
    mdl->MappedSystemVa = s->MappedVa;
}

static ULONG spanPagesOf(const WH_SPAN *s)
{
    return s->ByteCount ? (s->ByteOffset + s->ByteCount + PAGE_SIZE - 1) >> PAGE_SHIFT : 0;
}

/* The record of mdl as it is now, or NULL; taken off its list when take. */
static WH_ADVANCED *advancedOf(PMDL mdl, BOOLEAN take)
{
    WH_SPAN now = spanOf(mdl);
    WH_ADVANCED *a;
    KIRQL old;
    KeAcquireSpinLock(&mdlLock, &old);
    a = WhAdvancedFind(advanced, mdl, &now);
    if (a && take) WhAdvancedUnlink(&advanced, a);
    KeReleaseSpinLock(&mdlLock, old);
    return a;
}

static BOOLEAN pagesOfMdl(PMDL mdl)
{
    BOOLEAN found;
    KIRQL old;
    KeAcquireSpinLock(&mdlLock, &old);
    found = WhPagesRecordFind(pagesRecords, mdl) != NULL;
    KeReleaseSpinLock(&mdlLock, old);
    return found;
}

/* XP SP3 RVA 0x5f62e and 0x5f751: the end itself is refused and
 * ordinary lock references are released immediately. Native completion
 * can bypass this host, so a private record cannot replace the native
 * partial-unlock protocol. The host can restore mappings of its own
 * MmAllocatePagesForMdl MDLs, for which no probe locks need release. */
static NTSTATUS NTAPI mmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    WH_SPAN s = spanOf(mdl);
    WH_ADVANCED *a;
    BOOLEAN owned, mapped;
    KIRQL old;
    if (bytes >= mdl->ByteCount) return STATUS_INVALID_PARAMETER_2;
    if (!bytes) return STATUS_SUCCESS;
    mapped = (BOOLEAN)((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) != 0);
    owned = pagesOfMdl(mdl);
    if (!owned && (mapped || ((mdl->MdlFlags & MDL_PAGES_LOCKED) &&
        !(mdl->MdlFlags & (MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)) &&
        bytes >= PAGE_SIZE - mdl->ByteOffset))) return STATUS_NOT_SUPPORTED;
    a = advancedOf(mdl, FALSE);
    if (!a && mapped) {
        ULONG pages = spanPagesOf(&s), i;
        a = ExAllocatePool(NonPagedPool, sizeof(WH_ADVANCED) + pages * sizeof(unsigned long));
        if (!a) return STATUS_INSUFFICIENT_RESOURCES;
        a->Mdl = mdl;
        a->Original = s;
        if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) a->Original.MappedVa = NULL;
        a->Pages = pages;
        for (i = 0; i < pages; ++i) a->Frames[i] = MmGetMdlPfnArray(mdl)[i];
        a->Now = s;
        a->Mapping.MappedVa = NULL;
        KeAcquireSpinLock(&mdlLock, &old);
        a->Next = advanced;
        advanced = a;
        KeReleaseSpinLock(&mdlLock, old);
    }
    /* A later map has its own span, independent of the original locks. */
    if (a && !a->Mapping.MappedVa && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) a->Mapping = s;
    /* XP SP3 RVA 0x5f67f and 0x5f6db only move MappedSystemVa
     * when the MDL has MDL_MAPPED_TO_SYSTEM_VA itself. */
    WhSpanAdvance(&s, (unsigned long *)MmGetMdlPfnArray(mdl), bytes, mapped);
    spanTo(mdl, &s);
    if (a) {
        KeAcquireSpinLock(&mdlLock, &old);
        a->Now = s;
        KeReleaseSpinLock(&mdlLock, old);
    }
    return STATUS_SUCCESS;
}

/* Restore the current mapping's span for native unmap, then reapply the
 * full advance. Original retains the locked span for the eventual unlock. */
static VOID unmapAdvanced(PMDL mdl, WH_ADVANCED *a)
{
    WH_SPAN unmap, after;
    KIRQL old;
    if (!WhAdvancedUnmapSpan(a, &unmap, (unsigned long *)MmGetMdlPfnArray(mdl))) {
        /* No advance since this mapping was established. */
        MmUnmapLockedPages(mdl->MappedSystemVa, mdl);
        return;
    }
    spanTo(mdl, &unmap);
    MmUnmapLockedPages(a->Mapping.MappedVa, mdl);
    /* Only now are the frames moved on: the unmap read the mapping's own. */
    WhAdvancedAfterSpan(a, &after, (unsigned long *)MmGetMdlPfnArray(mdl));
    spanTo(mdl, &after);
    KeAcquireSpinLock(&mdlLock, &old);
    a->Mapping.MappedVa = NULL;
    a->Now = after;
    KeReleaseSpinLock(&mdlLock, old);
}

/* XP wdm.h, 9719 to 9739. Keep ownership of the SystemPteSpace range
 * independently of the MDL. The lock order is mappingLock, then mdlLock. */
static KSPIN_LOCK mappingLock;
static WH_MAPPING *mappings;

static PVOID NTAPI mmAllocateMappingAddress(SIZE_T bytes, ULONG tag)
{
    PHYSICAL_ADDRESS physical;
    WH_MAPPING *r;
    ULONG pages, length;
    PVOID base;
    KIRQL old;
    if (!bytes || bytes > WH_X86_FRAME) return NULL;
    pages = WhMdlSpanPages(0, 0, (ULONG)bytes);
    length = pages << PAGE_SHIFT;
    r = ExAllocatePool(NonPagedPool, sizeof(*r));
    if (!r) return NULL;
    physical.QuadPart = 0;
    base = MmMapIoSpace(physical, length, MmCached);
    if (!base) {
        ExFreePool(r);
        return NULL;
    }
    KeAcquireSpinLock(&mappingLock, &old);
    if (!WhEditReservedPages(base, pages, NULL, 0, TRUE)) {
        KeReleaseSpinLock(&mappingLock, old);
        WhReleaseLockedReservation(base, length);
        ExFreePool(r);
        return NULL;
    }
    r->Base = base;
    r->Tag = tag;
    r->Pages = pages;
    r->Used = 0;
    r->Mapped = r->Mdl = NULL;
    r->Next = mappings;
    mappings = r;
    KeReleaseSpinLock(&mappingLock, old);
    return base;
}

static VOID NTAPI mmFreeMappingAddress(PVOID base, ULONG tag)
{
    WH_MAPPING *r, **link;
    KIRQL old;
    KeAcquireSpinLock(&mappingLock, &old);
    for (link = &mappings; *link && (*link)->Base != base; link = &(*link)->Next) { }
    r = *link;
    if (!r || r->Tag != tag || r->Mdl) {
        KeReleaseSpinLock(&mappingLock, old);
        WhLog("host: reserved mapping free refused (address, tag or still mapped)\n");
        return;
    }
    *link = r->Next;
    KeReleaseSpinLock(&mappingLock, old);
    WhReleaseLockedReservation(base, r->Pages << PAGE_SHIFT);
    ExFreePool(r);
}

static PVOID NTAPI mmMapLockedPagesWithReservedMapping(PVOID base, ULONG tag, PMDL mdl,
    MEMORY_CACHING_TYPE cache)
{
    WH_MAPPING *r;
    PVOID mapped = NULL;
    ULONG pages, bits;
    KIRQL old;
    if (!mdl || !mdl->ByteCount || !WhMdlCacheBits(cache, &bits)) return NULL;
    pages = WhMdlSpanPages((ULONG)mdl->StartVa, mdl->ByteOffset, mdl->ByteCount);
    KeAcquireSpinLock(&mappingLock, &old);
    r = WhMappingFind(mappings, base, FALSE);
    if (r && r->Tag == tag && !r->Mdl && pages <= r->Pages &&
        !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) &&
        WhEditReservedPages(base, pages, mdl, bits, FALSE)) {
        mapped = (PUCHAR)base + mdl->ByteOffset;
        /* XP SP3 ntoskrnl RVA 0x5f492: only the return value has the byte offset. */
        mdl->MappedSystemVa = base;
        mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
        if (mdl->MdlFlags & MDL_PARTIAL) mdl->MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
        r->Mapped = mapped;
        r->Mdl = mdl;
        r->Used = pages;
    }
    KeReleaseSpinLock(&mappingLock, old);
    return mapped;
}

static BOOLEAN clearReservedMapping(WH_MAPPING *r, PMDL mdl)
{
    WH_ADVANCED *a;
    KIRQL old;
    if (!WhEditReservedPages(r->Base, r->Used, NULL, 0, FALSE)) return FALSE;
    /* XP SP3 ntoskrnl RVA 0x5f60a leaves the VA field alone. */
    mdl->MdlFlags &= ~(MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED);
    a = advancedOf(mdl, FALSE);
    if (a) {
        KeAcquireSpinLock(&mdlLock, &old);
        a->Mapping.MappedVa = a->Now.MappedVa = NULL;
        KeReleaseSpinLock(&mdlLock, old);
    }
    r->Mapped = r->Mdl = NULL;
    r->Used = 0;
    return TRUE;
}

static VOID NTAPI mmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    WH_MAPPING *r;
    BOOLEAN done;
    KIRQL old;
    KeAcquireSpinLock(&mappingLock, &old);
    r = WhMappingFind(mappings, base, TRUE);
    done = r && r->Tag == tag && mdl && r->Mdl == mdl && clearReservedMapping(r, mdl);
    KeReleaseSpinLock(&mappingLock, old);
    if (!done) WhLog("host: reserved unmap refused\n");
}

typedef enum { WhNoReservedMapping, WhReservedCleared, WhReservedClearFailed } WH_RESERVED_UNMAP;

static WH_RESERVED_UNMAP unmapReservedMdl(PMDL mdl, PVOID base, BOOLEAN byAddress)
{
    WH_MAPPING *r;
    WH_RESERVED_UNMAP result = WhNoReservedMapping;
    KIRQL old;
    if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)) return result;
    KeAcquireSpinLock(&mappingLock, &old);
    for (r = mappings; r; r = r->Next) {
        if (r->Mdl != mdl) continue;
        if (byAddress) {
            ULONG_PTR offset = (ULONG_PTR)base - (ULONG_PTR)r->Base;
            ULONG bytes = r->Pages << PAGE_SHIFT;
            /* An advance of the entire MDL can leave its address just past the reservation. */
            if (offset >= bytes &&
                (offset != bytes || mdl->ByteCount || base != mdl->MappedSystemVa)) continue;
        }
        result = clearReservedMapping(r, mdl) ? WhReservedCleared : WhReservedClearFailed;
        break;
    }
    KeReleaseSpinLock(&mappingLock, old);
    if (result == WhReservedClearFailed) WhLog("host: could not clear reserved mapping; MDL retained\n");
    return result;
}

static VOID NTAPI mmUnmapLockedPages(PVOID base, PMDL mdl)
{
    /* SpecifyCache uses native SystemPteSpace (or a native user mapping).
     * Even an advanced MDL only needs its mapping span restored for native unmap. */
    WH_ADVANCED *a;
    if (unmapReservedMdl(mdl, base, TRUE) != WhNoReservedMapping) return;
    a = advancedOf(mdl, FALSE);
    if (a && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && base == mdl->MappedSystemVa) unmapAdvanced(mdl, a);
    else MmUnmapLockedPages(base, mdl);
}

static VOID NTAPI mmUnlockPages(PMDL mdl)
{
    WH_ADVANCED *a;
    WH_SPAN s;
    if (unmapReservedMdl(mdl, NULL, FALSE) == WhReservedClearFailed) return;
    a = advancedOf(mdl, FALSE);
    if (a) {
        if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) unmapAdvanced(mdl, a);
        a = advancedOf(mdl, TRUE);
        if (a) {
            WhAdvancedRestore(a, &s, (unsigned long *)MmGetMdlPfnArray(mdl));
            s.MappedVa = (unsigned char *)mdl->MappedSystemVa;
            spanTo(mdl, &s);
            MmUnlockPages(mdl);
            WhAdvancedAfterSpan(a, &s, (unsigned long *)MmGetMdlPfnArray(mdl));
            s.MappedVa = (unsigned char *)mdl->MappedSystemVa;
            spanTo(mdl, &s);
            ExFreePool(a);
            return;
        }
    }
    MmUnlockPages(mdl);
}

static VOID NTAPI ioFreeMdl(PMDL mdl)
{
    WH_ADVANCED *a;
    if (unmapReservedMdl(mdl, NULL, FALSE) == WhReservedClearFailed) return;
    a = advancedOf(mdl, FALSE);
    if (a) {
        if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) unmapAdvanced(mdl, a);
        a = advancedOf(mdl, TRUE);
        if (a) ExFreePool(a);
    }
    IoFreeMdl(mdl);
}

/* MmAllocatePagesForMdl, MmFreePagesFromMdl (XP wdm.h, 9748, 9757): none of
 * NT 3.1 to 4.0 has them. The pages by WhPagesTake (hpure.h) over
 * MmAllocateContiguousMemory with each range's highest address and
 * MmGetPhysicalAddress (11218), the ranges, SkipBytes, the 4 GB cut and the
 * overflow rules as on the VMM backend (kernel/wdmpages.h); a call above
 * APC_LEVEL refused with NULL, the XP limit, since the host's allocator is
 * not documented for a higher one. The MDL from nonpaged pool with the
 * frames and MDL_PAGES_LOCKED, no address, fewer bytes than asked when the
 * ranges run out; the pages' addresses in the table the free walks. The
 * pages are mapped once already, where XP's are not (inference from
 * ReactOS's MiNotMapped); question 441. */
static PVOID pageAllocate(PVOID context, WK_U64 highest)
{
    PHYSICAL_ADDRESS h;
    (void)context;
    h.QuadPart = (LONGLONG)highest;
    return MmAllocateContiguousMemory(PAGE_SIZE, h);
}
static WK_U64 pagePhysical(PVOID context, PVOID page)
{
    (void)context;
    return (WK_U64)MmGetPhysicalAddress(page).QuadPart;
}
static VOID pageFree(PVOID context, PVOID page)
{
    (void)context;
    MmFreeContiguousMemory(page);
}
static const WH_PAGES_OPS pageOps = { NULL, pageAllocate, pagePhysical, pageFree };

#define WH_PAGES_MDL_MAX ((0x7fffUL - sizeof(MDL)) / sizeof(PFN_NUMBER))

static PMDL allocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS skip,
                               SIZE_T total, BOOLEAN zero)
{
    WK_PAGE_RANGES ranges;
    WH_PAGES_RECORD *record;
    PMDL mdl;
    ULONG want, taken, i;
    KIRQL old;
    if (!WhPagesIrqlServed(KeGetCurrentIrql())) return NULL;
    if (!total || !WkPageRangesStart(&ranges, (WK_U64)low.QuadPart, (WK_U64)high.QuadPart, (WK_U64)skip.QuadPart))
        return NULL;
    want = total > WH_PAGES_MDL_MAX * PAGE_SIZE ? (ULONG)WH_PAGES_MDL_MAX : (ULONG)((total + PAGE_SIZE - 1) >> PAGE_SHIFT);
    mdl = ExAllocatePool(NonPagedPool, sizeof(MDL) + want * sizeof(PFN_NUMBER));
    record = ExAllocatePool(NonPagedPool, sizeof(WH_PAGES_RECORD) + want * sizeof(PVOID));
    if (!mdl || !record) {
        if (mdl) ExFreePool(mdl);
        if (record) ExFreePool(record);
        return NULL;
    }
    taken = WhPagesTake(&pageOps, &ranges, want, (unsigned long *)MmGetMdlPfnArray(mdl), record->Pages);
    if (!taken) {
        ExFreePool(mdl);
        ExFreePool(record);
        return NULL;
    }
    mdl->Next = NULL;
    if (zero)
        for (i = 0; i < taken; ++i) RtlZeroMemory(record->Pages[i], PAGE_SIZE);
    mdl->Size = (CSHORT)(sizeof(MDL) + want * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->Process = NULL;
    mdl->MappedSystemVa = NULL;
    mdl->StartVa = NULL;
    mdl->ByteCount = taken * PAGE_SIZE;
    mdl->ByteOffset = 0;
    record->Mdl = mdl;
    record->Count = taken;
    KeAcquireSpinLock(&mdlLock, &old);
    WhPagesRecordPut(&pagesRecords, record);
    KeReleaseSpinLock(&mdlLock, old);
    return mdl;
}

static PMDL NTAPI mmAllocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T total)
{
    return allocatePagesForMdl(low, high, skip, total, FALSE);
}

static VOID NTAPI mmFreePagesFromMdl(PMDL mdl)
{
    WH_PAGES_RECORD *record;
    ULONG i;
    KIRQL old;
    KeAcquireSpinLock(&mdlLock, &old);
    record = WhPagesRecordTake(&pagesRecords, mdl);
    KeReleaseSpinLock(&mdlLock, old);
    if (!record) {
        WhLog("host: MmFreePagesFromMdl of an MDL whose frames are not of the table\n");
        return;
    }
    /* Keep the allocation record available for a retry if PTE clearing fails. */
    if (unmapReservedMdl(mdl, NULL, FALSE) == WhReservedClearFailed) {
        KeAcquireSpinLock(&mdlLock, &old);
        WhPagesRecordPut(&pagesRecords, record);
        KeReleaseSpinLock(&mdlLock, old);
        return;
    }
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) mmUnmapLockedPages(mdl->MappedSystemVa, mdl);
    {
        WH_ADVANCED *a = advancedOf(mdl, TRUE);
        if (a) ExFreePool(a);
    }
    /* Every page of the record, those an advance passed included. */
    for (i = 0; i < record->Count; ++i) MmFreeContiguousMemory(record->Pages[i]);
    ExFreePool(record);
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
}

PMDL NTAPI WhAllocatePagesForMdlEx(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T bytes, MEMORY_CACHING_TYPE cache, ULONG flags)
{
    PMDL mdl;
    if (!wk600MdlRequest(bytes, cache, flags)) return NULL;
    mdl = allocatePagesForMdl(low, high, skip, bytes, (BOOLEAN)!(flags & WK600_MDL_DONT_ZERO));
    if (mdl && wk600MdlShort(mdl, bytes, flags)) {
        mmFreePagesFromMdl(mdl);
        ExFreePool(mdl);
        return NULL;
    }
    return mdl;
}

/* These bindings serialize kernel maps and restore advanced MDLs for
 * native teardown (hexport.c). */
const WH_EXPORT WhMdlOverride[] = {
    { "MmMapLockedPages", (PVOID)WhMapLockedPages },
    { "MmUnlockPages", (PVOID)mmUnlockPages },
    { "MmUnmapLockedPages", (PVOID)mmUnmapLockedPages },
    { "IoFreeMdl", (PVOID)ioFreeMdl },
    { "MmAllocateMappingAddress", (PVOID)mmAllocateMappingAddress },
    { "MmFreeMappingAddress", (PVOID)mmFreeMappingAddress },
    { "MmMapLockedPagesWithReservedMapping", (PVOID)mmMapLockedPagesWithReservedMapping },
    { "MmUnmapReservedMapping", (PVOID)mmUnmapReservedMapping },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */

NTSTATUS NTAPI WhIoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key);

/* Where the kernel does not export its types: its own, once verified
 * (hobjtype.c). A type of NULL is not checked by ObReferenceObjectByHandle. */
extern POBJECT_TYPE WhEventType, WhSemaphoreType;

#define E(name, fn) { name, (PVOID)(fn) }
const WH_EXPORT WhKernelFallback5[] = {
    E("IoInitializeRemoveLockEx", WkIoInitializeRemoveLockEx),
    E("IoAcquireRemoveLockEx", WkIoAcquireRemoveLockEx),
    E("IoReleaseRemoveLockEx", WkIoReleaseRemoveLockEx),
    E("IoReleaseRemoveLockAndWaitEx", WkIoReleaseRemoveLockAndWaitEx),
    E("IoReuseIrp", WkIoReuseIrp),
    E("ExGetPreviousMode", exGetPreviousMode),
    E("PoRequestShutdownEvent", poRequestShutdownEvent),
    E("KeQueryRuntimeThread", keQueryRuntimeThread),
    E("KeQueryPriorityThread", keQueryPriorityThread),
    E("RtlRaiseException", rtlRaiseException),
    E("MmProbeAndLockProcessPages", mmProbeAndLockProcessPages),
    E("MmAllocateContiguousMemorySpecifyCache", mmAllocateContiguousMemorySpecifyCache),
    E("MmFreeContiguousMemorySpecifyCache", mmFreeContiguousMemorySpecifyCache),
    E("MmAdvanceMdl", mmAdvanceMdl),
    E("MmAllocatePagesForMdl", mmAllocatePagesForMdl),
    E("MmFreePagesFromMdl", mmFreePagesFromMdl),
    E("IoOpenDeviceInterfaceRegistryKey", WhIoOpenDeviceInterfaceRegistryKey),
    E("ExEventObjectType", &WhEventType),
    E("ExSemaphoreObjectType", &WhSemaphoreType),
    { NULL, NULL }
};


/* hexport.c still uses the table pointer to test the level opt-in. */
const WH_EXPORT WhApproximateExports[] = {
    { NULL, NULL }
};

/* ------------------------------------------------------------ self test */

typedef int (__cdecl *SNPRINTF)(char *, SIZE_T, const char *, ...);
typedef VOID (NTAPI *TO_FIELDS)(PLARGE_INTEGER, PTIME_FIELDS);
typedef ULONG (FASTCALL *SWAP32)(ULONG);
typedef ULONGLONG (FASTCALL *SWAP64)(ULONGLONG);
typedef ULONG (FASTCALL *ADD_ULONG)(PULONG, ULONG, PKSPIN_LOCK);
typedef VOID (NTAPI *REGION)(VOID);
typedef KPRIORITY (NTAPI *PRIORITY)(PVOID);
typedef PVOID (NTAPI *THREAD)(VOID);
typedef NTSTATUS (NTAPI *INSTANCE_IDS)(GUID *, ULONG, ULONG *);
typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);
typedef VOID (NTAPI *LOCK_INIT)(PVOID, ULONG, ULONG, ULONG, ULONG);
typedef NTSTATUS (NTAPI *LOCK_ACQUIRE)(PVOID, PVOID, PCSTR, ULONG, ULONG);
typedef VOID (NTAPI *LOCK_RELEASE)(PVOID, PVOID, ULONG);

/* Calls the services above as a hosted driver does, by what its import
 * resolves to on the running system (the kernel's own routine or the
 * host's); returns the number of failed checks. */
ULONG WhWdmSelfTest(void)
{
    static const char *const names[] = {
        "strcat", "wcsncat", "_strrev", "wctomb", "qsort", "vsprintf", "IoInitializeRemoveLockEx",
        "ExfInterlockedInsertTailList", "KeSaveFloatingPointState", "MmLockPagableDataSection", "RtlRaiseException",
        "MmProbeAndLockProcessPages", "ExGetPreviousMode", "ExEventObjectType", "ExSetTimerResolution", "PoSetSystemState",
        "Mm64BitPhysicalAddress", "IoOpenDeviceInterfaceRegistryKey", "IoWMISuggestInstanceName", "ZwPowerInformation",
        "RtlCopyMemory", "ExInterlockedCompareExchange64",
        "IoCsqInitialize", "IoCsqInsertIrp", "IoCsqRemoveIrp", "IoCsqRemoveNextIrp", "RtlInitializeBitMap", "RtlSetBit", "RtlTestBit",
        "RtlFindClearRuns", "IoWMIOpenBlock", "IoWMIQueryAllData", "ExAllocatePoolWithTagPriority", "IoReuseIrp",
        "MmIsVerifierEnabled", "RtlPrefetchMemoryNonTemporal", "MmAllocateContiguousMemorySpecifyCache",
        "MmFreeContiguousMemorySpecifyCache", "MmAdvanceMdl", "MmAllocatePagesForMdl", "MmFreePagesFromMdl",
        "ObLogSecurityDescriptor", "RtlValidRelativeSecurityDescriptor", "RtlValidSecurityDescriptor", NULL
    };
    ULONG failures = 0, i, value = 5, first = 9, second = 9;
    KSPIN_LOCK lock = 0;
    char text[40];
    LARGE_INTEGER time;
    TIME_FIELDS fields;
    GUID guid = { 0x57444d31, 0x3130, 0x7374, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    UNICODE_STRING name;
    HANDLE handle = NULL;
    PKEVENT event;
    IO_REMOVE_LOCK removeLock;
    PVOID p;
#define CHECK(c, what) do { if (!(c)) { ++failures; WhLog("selftest: %s FAILED\n", what); } else WhLog("selftest: %s ok\n", what); } while (0)
    for (i = 0; names[i]; ++i) if (!WhResolveImport("ntoskrnl.exe", names[i])) CHECK(FALSE, names[i]);
    /* Each call's import is looked up first: a name that does not resolve
     * is a failed check, not a call. */
#define IMPORT(name) ((p = WhResolveImport("ntoskrnl.exe", name)) != NULL)
    CHECK(IMPORT("_snprintf") && ((SNPRINTF)p)(text, sizeof(text), "%04x %s", 0x1f, "ok") == 7 && text[2] == '1' && text[6] == 'k',
          "_snprintf");
    CHECK(IMPORT("RtlUlongByteSwap") && ((SWAP32)p)(0x11223344) == 0x44332211, "RtlUlongByteSwap");
    CHECK(IMPORT("RtlUlonglongByteSwap") && ((SWAP64)p)(WK_U64C(0x1122334455667788)) == WK_U64C(0x8877665544332211), "RtlUlonglongByteSwap");
    CHECK(IMPORT("ExfInterlockedAddUlong") && ((ADD_ULONG)p)(&value, 3, &lock) == 5 && value == 8 && !lock, "ExfInterlockedAddUlong");
    time.QuadPart = 0;
    CHECK(IMPORT("RtlTimeToTimeFields") && (((TO_FIELDS)p)(&time, &fields), fields.Year == 1601 && fields.Month == 1 &&
          fields.Day == 1 && fields.Weekday == 1), "RtlTimeToTimeFields");
    CHECK(IMPORT("KeEnterCriticalRegion") && (((REGION)p)(), IMPORT("KeLeaveCriticalRegion")) && (((REGION)p)(), TRUE),
          "critical region");
    {
        PVOID thread = IMPORT("KeGetCurrentThread") ? ((THREAD)p)() : NULL;
        PRIORITY priority = (PRIORITY)WhResolveImport("ntoskrnl.exe", "KeQueryPriorityThread");
        if (priority && thread) {
            KPRIORITY once = priority(thread);
            CHECK(once >= 0 && once < 32 && priority(thread) == once, "KeQueryPriorityThread twice the same");
        } else {
            CHECK(!priority && !WhPriorityAvailable(), "KeQueryPriorityThread refused on unverified layout");
        }
    }
    if (WhNpxAvailable()) {
        typedef NTSTATUS (NTAPI *FLOAT_STATE)(PVOID);
        ULONG save[8];
        FLOAT_STATE keep = (FLOAT_STATE)WhResolveImport("ntoskrnl.exe", "KeSaveFloatingPointState");
        FLOAT_STATE back = (FLOAT_STATE)WhResolveImport("ntoskrnl.exe", "KeRestoreFloatingPointState");
        CHECK(keep && back && NT_SUCCESS(keep(save)) && NT_SUCCESS(back(save)), "floating point save and restore (record 0183)");
    }
    CHECK(IMPORT("IoWMIAllocateInstanceIds") && NT_SUCCESS(((INSTANCE_IDS)p)(&guid, 3, &first)) &&
          NT_SUCCESS(((INSTANCE_IDS)p)(&guid, 1, &second)) && second == first + 3, "IoWMIAllocateInstanceIds");
    CHECK(IMPORT("IoInitializeRemoveLockEx") && (((LOCK_INIT)p)(&removeLock, 0, 0, 0, sizeof(removeLock)),
          IMPORT("IoAcquireRemoveLockEx")) && NT_SUCCESS(((LOCK_ACQUIRE)p)(&removeLock, NULL, "", 1, sizeof(removeLock))) &&
          IMPORT("IoReleaseRemoveLockAndWaitEx") && (((LOCK_RELEASE)p)(&removeLock, NULL, sizeof(removeLock)), TRUE) &&
          IMPORT("IoAcquireRemoveLockEx") &&
          ((LOCK_ACQUIRE)p)(&removeLock, NULL, "", 1, sizeof(removeLock)) == STATUS_DELETE_PENDING, "remove lock");
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\WinwdmSelfTest");
    event = IMPORT("IoCreateNotificationEvent") ? ((CREATE_EVENT)p)(&name, &handle) : NULL;
    /* The System helper serves program-thread requests on every version. */
    CHECK(event != NULL && KeReadStateEvent(event) != 0, "IoCreateNotificationEvent, signaled through the System helper on every version");
    if (event) ZwClose(handle);
    return failures;
#undef IMPORT
#undef CHECK
}
