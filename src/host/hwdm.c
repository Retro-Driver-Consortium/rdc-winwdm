/* WDM 1.10 services no other file of the host carries (design record 0005,
 * section 3.5), and the hooks of the portable routines (kernel/wdmrtl.c,
 * kernel/wdmsvc.c). Used where the running kernel does not export the name.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hpure.h"
#include "hirp.h"
#include "hruntime.h"
#include "../kernel/wdmshutdown.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "../kernel/wdmsd.h"

/* ------------------------------------------------------------------ */
/* Hooks of the portable routines                                      */
/* ------------------------------------------------------------------ */

static KSPIN_LOCK svcLock;             /* zero is free */

void *WkRtlAllocate(unsigned long bytes) { return ExAllocatePool(PagedPool, bytes); }
PVOID WkSvcAllocate(ULONG bytes) { return ExAllocatePool(NonPagedPool, bytes); }
VOID WkSvcFree(PVOID block) { ExFreePool(block); }
/* A hosted image stays mapped until the host itself goes. */
VOID WkSvcHoldDriver(PDRIVER_OBJECT driver) { (void)driver; }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { (void)driver; }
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
    { "PoCallDriver", (PVOID)WhNt3CallDriver },
    { "IoCompleteRequest", (PVOID)WhNt3CompleteRequest },
    { "IofCompleteRequest", (PVOID)WhNt3CompleteRequestFast },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */
/* The current thread                                                  */
/* ------------------------------------------------------------------ */

/* NT 3.1 exports KeLeaveCriticalRegion, not its other half, which its
 * drivers had inline over a field of the thread. The host does not touch
 * that field; it gives a hosted driver both halves as nothing (hexport.c
 * takes this table first there), so that they stay a pair. What is lost is
 * only that a thread may be suspended inside the region. */
static VOID NTAPI criticalRegion(VOID) { }
const WH_EXPORT WhNt31Override[] = {
    { "KeEnterCriticalRegion", (PVOID)criticalRegion },
    { "KeLeaveCriticalRegion", (PVOID)criticalRegion },
    { NULL, NULL }
};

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
 * that does not verify, has the service answer 0, no thread's priority. */
static const struct { ULONG Stamp, Checksum, At; } priorities[] = {
    { 0x2c51c0e8, 0x000c967a, 0x1cd },     /* NT 3.1 */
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

typedef NTSTATUS (NTAPI *WAIT_HANDLE)(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER timeout);
static WAIT_HANDLE waitHandle;         /* NT 3.1 exports it as NtWaitForSingleObject alone */

/* The host's own threads (hpure.h): the system's side. */
static long ownReference(void *context, void *handle, void **object)
{
    (void)context;
    return ObReferenceObjectByHandle(handle, SYNCHRONIZE, NULL, KernelMode, object, NULL);
}
static void ownWaitObject(void *context, void *object)
{
    (void)context;
    KeWaitForSingleObject(object, Executive, KernelMode, FALSE, NULL);
    ObDereferenceObject(object);
}
static void ownWaitHandle(void *context, void *handle) { (void)context; waitHandle(handle, FALSE, NULL); }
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

static KPRIORITY NTAPI keQueryPriorityThread(PKTHREAD thread)
{
    return priorityAt ? (KPRIORITY)((volatile SCHAR *)thread)[priorityAt] : 0;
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

static ULONG runtimeAt;
BOOLEAN WhRuntimeAvailable(VOID) { return runtimeAt != 0; }
static ULONG NTAPI keQueryRuntimeThread(PKTHREAD thread, PULONG user)
{
    return WhRuntimeRead(thread, runtimeAt, user);
}

typedef VOID (NTAPI *SHUTDOWN_TICK)(PLARGE_INTEGER);
typedef PVOID (NTAPI *SHUTDOWN_SELF)(VOID);
typedef NTSTATUS (NTAPI *SHUTDOWN_WAIT)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
static SHUTDOWN_TICK shutdownTick;
static SHUTDOWN_SELF shutdownSelf;
static SHUTDOWN_WAIT shutdownWaitAll;
static WK_SHUTDOWN shutdownState;
static KEVENT shutdownEvent;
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
static ULONGLONG shutdownNow(VOID)
{
    LARGE_INTEGER ticks;
    static ULONGLONG counterBase;
    /* The tick count where the kernel exports it (it does not move back);
     * the performance counter otherwise, also monotonic. The system time is
     * not used: it can move backwards. */
    if (shutdownTick) {
        shutdownTick(&ticks);
        return WkShutdownClock(TRUE, (ULONGLONG)ticks.QuadPart, KeQueryTimeIncrement(), 0, 1, &counterBase);
    }
    {
        LARGE_INTEGER frequency, counter = KeQueryPerformanceCounter(&frequency);
        return WkShutdownClock(FALSE, 0, 1, (ULONGLONG)counter.QuadPart, (ULONGLONG)frequency.QuadPart, &counterBase);
    }
}
static VOID shutdownSignal(VOID) { KeSetEvent(&shutdownEvent, IO_NO_INCREMENT, FALSE); }
static VOID shutdownWait(ULONG count, PVOID *objects, PLARGE_INTEGER timeout)
{
    KWAIT_BLOCK blocks[64];
    shutdownWaitAll(count, objects, WaitAll, Executive, KernelMode, FALSE, timeout, blocks);
}
static BOOLEAN shutdownEnded(PVOID thread)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return KeWaitForSingleObject(thread, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS;
}
static VOID shutdownLog(PVOID thread) { WhLog("host: shutdown thread %p did not end\n", thread); }
static const WK_SHUTDOWN_OPS shutdownOps = {
    shutdownAllocate, WhFree, shutdownAcquire, shutdownRelease,
    shutdownReference, shutdownDereference, shutdownNow,
    shutdownSignal, shutdownWait, shutdownEnded, shutdownLog
};
static NTSTATUS NTAPI poRequestShutdownEvent(PVOID *event)
{
    NTSTATUS status;
    if (event) *event = NULL;
    if (!shutdownSelf || !shutdownWaitAll) return STATUS_NOT_IMPLEMENTED;
    status = WkShutdownRequest(&shutdownState, &shutdownOps, shutdownSelf());
    if (NT_SUCCESS(status) && event) *event = &shutdownEvent;
    return status;
}
VOID WhShutdownEvents(VOID)
{
    if (shutdownSelf && shutdownWaitAll)
        WkShutdownBegin(&shutdownState, &shutdownOps, shutdownSelf(), WK_SHUTDOWN_GROUP_MAX);
}

/* At the host's start, before any hosted driver is loaded. */
void WhIo120Init(ULONG stamp, ULONG checksum);
NTSTATUS WhWdmInit(VOID)
{
    CREATE_THREAD create = (CREATE_THREAD)WhSystemRoutine("PsCreateSystemThread");
    PIMAGE_NT_HEADERS nt = WhImageHeaders(WhFindModule("ntoskrnl.exe")->Base);
    HANDLE handle;
    NTSTATUS status;
    ULONG i;
    sdInitialize();
    WhIo120Init(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    runtimeAt = WhRuntimeOffset(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    KeInitializeEvent(&shutdownEvent, NotificationEvent, FALSE);
    KeInitializeSpinLock(&shutdownLock);
    shutdownSelf = (SHUTDOWN_SELF)WhSystemRoutine("KeGetCurrentThread");
    shutdownTick = (SHUTDOWN_TICK)WhSystemRoutine("KeQueryTickCount");
    shutdownWaitAll = (SHUTDOWN_WAIT)WhSystemRoutine("KeWaitForMultipleObjects");
    waitHandle = (WAIT_HANDLE)WhSystemRoutine("NtWaitForSingleObject");
    for (i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i)
        if (nt->FileHeader.TimeDateStamp == priorities[i].Stamp && nt->OptionalHeader.CheckSum == priorities[i].Checksum &&
            verifyPriority(priorities[i].At)) priorityAt = priorities[i].At;
    WhLog("host: kernel image %08x %08x, a thread's priority is %s %x\n", nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum,
          priorityAt ? "its byte" : "not known", priorityAt);
    KeInitializeEvent(&noticesEvent, SynchronizationEvent, FALSE);
    KeInitializeEvent(&WhInterfaceLock, SynchronizationEvent, TRUE);
    if (!create || !waitHandle) return STATUS_PROCEDURE_NOT_FOUND;
    status = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, noticesThread, NULL);
    if (!NT_SUCCESS(status)) return status;
    status = WhOwnThreadTake(&noticesOps, &notices, handle);
    if (!NT_SUCCESS(status)) WhOwnThreadEnd(&noticesOps, &notices);   /* by its handle, so that the host can go */
    return status;
}

/* The host's load has failed after WhWdmInit: the thread ends before the
 * image goes. */
VOID WhWdmExit(VOID) { WhOwnThreadEnd(&noticesOps, &notices); }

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

/* NT 3.51 has ExRaiseException; before it only the status can be raised,
 * and the record's flags and parameters are lost. */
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

/* Another process's pages would be locked attached to it, and a probe that
 * raises there would leave the thread attached: refused with the exception
 * a caller of this routine handles. */
static VOID NTAPI mmProbeAndLockProcessPages(PMDL mdl, PEPROCESS process, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    RAISE_STATUS raise;
    if (process == IoGetCurrentProcess()) {
        MmProbeAndLockPages(mdl, mode, operation);
        return;
    }
    raise = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(STATUS_NOT_SUPPORTED);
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
    __asm {
        push ebx
        xor eax, eax
        _emit 0x0f
        _emit 0xa2
        pop ebx
        mov maxLeaf, eax
        xor ecx, ecx
        xor edx, edx
    }
    if (!maxLeaf) return FALSE;
    __asm {
        push ebx
        mov eax, 1
        _emit 0x0f
        _emit 0xa2
        pop ebx
        mov features, edx
        xor ecx, ecx
        xor edx, edx
    }
    if (!(features & 0x4eUL)) return FALSE; /* VME, DE, PSE or PAE */
    __asm {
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
            _emit 0x0f
            _emit 0x32                   /* rdmsr */
            mov pat, eax
            xor edx, edx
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

static void contiguousInvalidate(ULONG address)
{
#if defined(_MSC_VER)
    __asm { mov eax, address }
    __asm { invlpg [eax] }
#else
    __asm__ volatile ("invlpg (%0)" : : "r"(address) : "memory");
#endif
}

static volatile ULONG *contiguousDirectory(void)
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
    if (!MmIsAddressValid((PVOID)directory)) { WhLog("host: noncached refused: self-map invalid\n"); return NULL; }
    physical = MmGetPhysicalAddress((PVOID)directory);
    if (physical.HighPart || physical.LowPart != root ||
        (directory[0x300] & (WH_X86_FRAME | WH_X86_PRESENT | WH_X86_WRITE | WH_X86_PS)) !=
        (root | WH_X86_PRESENT | WH_X86_WRITE)) {
        WhLog("host: noncached refused: self-map cr3 %08x phys %08x pde300 %08x\n", root,
              physical.LowPart, (ULONG)directory[0x300]);
        return NULL;
    }
    return directory;
}

static volatile ULONG *contiguousTable(ULONG dir)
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
        table = contiguousTable(dir);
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
    volatile ULONG *directory = contiguousDirectory();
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
        pte = contiguousTable(address >> 22)[(address >> 12) & 0x3ffUL];
        if (!WhContiguousPte(pde, pte, cacheBits, &updated, &oldBits) ||
            (pte & WH_X86_PS) || (pte & WH_X86_FRAME) != first + offset ||
            oldBits != (uncached ? 0 : WH_X86_CACHE)) {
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
            leaf = &contiguousTable(address >> 22)[(address >> 12) & 0x3ffUL];
            *leaf = WhContiguousCacheBits(*leaf, cacheBits);
            contiguousInvalidate(address);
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

static VOID NTAPI mmFreeContiguousMemorySpecifyCache(PVOID base, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    WH_CONTIGUOUS *slot;
    KIRQL old;
    BOOLEAN freeBlock = FALSE, restoreFailed = FALSE;
    if (WhContiguousCache(cache, 1, 0) == WH_CACHE_RETAG) bytes = (bytes + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1);
    KeAcquireSpinLock(&contiguousLock, &old);
    slot = WhContiguousMatch(contiguous, base, (ULONG)bytes, cache);
    if (slot) {
        if (WhContiguousCache(cache, 1, 0) == WH_CACHE_RETAG && !contiguousRetag(slot, FALSE))
            restoreFailed = TRUE;
        else {
            WhContiguousRemove(slot);
            freeBlock = TRUE;
        }
    }
    KeReleaseSpinLock(&contiguousLock, old);
    if (freeBlock) MmFreeContiguousMemory(base);
    /* A block whose pages could not be put back as cached is kept, not freed: the system would hand
     * uncached pages to the next cached allocation. */
    else if (restoreFailed) WhLog("host: contiguous free of %p refused: cannot restore cached PTEs\n", base);
    else WhLog("host: contiguous free of %p refused: unknown base or mismatched size/cache\n", base);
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

/* MmAdvanceMdl (XP wdm.h, 9657): section 3.6's routine, but for the
 * unlock. NT 3.1 to 4.0's DDK documents no way for a driver to unlock some
 * of an MDL's pages (MmUnlockPages takes an MDL whose pages the system
 * locked), so the pages passed stay locked until the final unlock (question
 * 433, partial against the contract's immediate unlock): the MDL as it was
 * is recorded at its first advance, for one whose pages MmProbeAndLockPages
 * locked or that is mapped, and the host's MmUnlockPages, MmUnmapLockedPages
 * and IoFreeMdl are bound for hosted images (hexport.c). Unmap restores
 * the current mapping, unlock restores the original locked span, and free
 * discards tracking after any unmap. The limit: an MDL the I/O manager unlocks itself at
 * an IRP's completion is unlocked by its span then, the pages passed left
 * locked. */
static NTSTATUS NTAPI mmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    WH_SPAN s = spanOf(mdl);
    WH_ADVANCED *a;
    BOOLEAN probed = (mdl->MdlFlags & MDL_PAGES_LOCKED) && !(mdl->MdlFlags & (MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)) &&
        !pagesOfMdl(mdl);
    KIRQL old;
    if (bytes > mdl->ByteCount) return STATUS_INVALID_PARAMETER_2;
    a = advancedOf(mdl, FALSE);
    if (!a && (probed || (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))) {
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
    WhSpanAdvance(&s, (unsigned long *)MmGetMdlPfnArray(mdl), bytes,
        (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA)) != 0);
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

static VOID NTAPI mmUnmapLockedPages(PVOID base, PMDL mdl)
{
    WH_ADVANCED *a = advancedOf(mdl, FALSE);
    if (a && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && base == mdl->MappedSystemVa) unmapAdvanced(mdl, a);
    else MmUnmapLockedPages(base, mdl);
}

static VOID NTAPI mmUnlockPages(PMDL mdl)
{
    WH_ADVANCED *a = advancedOf(mdl, FALSE);
    WH_SPAN s;
    if (a) {
        if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) unmapAdvanced(mdl, a);
        a = advancedOf(mdl, TRUE);
        if (a) {
            WhAdvancedRestore(a, &s, (unsigned long *)MmGetMdlPfnArray(mdl));
            s.MappedVa = (unsigned char *)mdl->MappedSystemVa;
            spanTo(mdl, &s);
            ExFreePool(a);
        }
    }
    MmUnlockPages(mdl);
}

static VOID NTAPI ioFreeMdl(PMDL mdl)
{
    WH_ADVANCED *a = advancedOf(mdl, FALSE);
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

static PMDL NTAPI mmAllocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS skip, SIZE_T total)
{
    WK_PAGE_RANGES ranges;
    WH_PAGES_RECORD *record;
    PMDL mdl;
    ULONG want, taken;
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
    /* A mapping left over the pages would outlive them. */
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

/* The system's MDL routines a hosted image's imports are bound to the
 * host's for (hexport.c), so that an advanced MDL is put back first. */
const WH_EXPORT WhMdlOverride[] = {
    { "MmUnlockPages", (PVOID)mmUnlockPages },
    { "MmUnmapLockedPages", (PVOID)mmUnmapLockedPages },
    { "IoFreeMdl", (PVOID)ioFreeMdl },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */

NTSTATUS NTAPI WhIoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key);

/* Where the kernel does not export its types: a type of NULL is not checked
 * by its ObReferenceObjectByHandle. */
static POBJECT_TYPE anyType;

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
    E("ExEventObjectType", &anyType),
    E("ExSemaphoreObjectType", &anyType),
    { NULL, NULL }
};


/* Approximate only: NT 4.0 NTDDK.H, 11173, MmMapLockedPages maps
 * now; it reserves no address at allocation time. The failure behaviour
 * in KernelMode on NT 3.1 to 4.0 still needs a guest reading. Both the
 * map and the unmap run under mappingLock, at DISPATCH_LEVEL, which NT 4.0
 * documents for both in kernel mode (IRQL <= DISPATCH_LEVEL); the order is
 * mappingLock, then mdlLock (mmUnmapLockedPages), then the system's own. */
static void *reservedMap(void *mdl) { return MmMapLockedPages((PMDL)mdl, KernelMode); }
static unsigned long reservedOffset(void *mdl) { return ((PMDL)mdl)->ByteOffset; }
static void reservedUnmap(void *base, void *mdl)
{
    WH_ADVANCED *a = advancedOf((PMDL)mdl, FALSE);
    /* The record's Mapping is the native base from the map. After an
     * advance the MDL's span has moved on, so restore and unmap the
     * complete mapping, then reapply the advance; without one the current
     * span is the whole mapping. */
    if (a && (((PMDL)mdl)->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        unmapAdvanced((PMDL)mdl, a);
    else
        mmUnmapLockedPages(base, (PMDL)mdl);
}
static const WH_MAPPING_OPS reservedOps = { reservedMap, reservedUnmap, reservedOffset };

static KSPIN_LOCK mappingLock;
static WH_MAPPING *mappings;
static PVOID NTAPI mmAllocateMappingAddress(SIZE_T bytes, ULONG tag)
{
    WH_MAPPING *r;
    KIRQL old;
    if (!bytes) return NULL;
    r = ExAllocatePool(NonPagedPool, sizeof(*r));
    if (r) {
        WhMappingInit(r, tag, (ULONG)bytes);
        KeAcquireSpinLock(&mappingLock, &old);
        r->Next=mappings; mappings=r;
        KeReleaseSpinLock(&mappingLock, old);
    }
    return r;
}
static VOID NTAPI mmFreeMappingAddress(PVOID base, ULONG tag)
{
    WH_MAPPING *r, **link;
    KIRQL old;
    KeAcquireSpinLock(&mappingLock, &old);
    r=WhMappingFind(mappings,base,0);
    if (!WhMappingFreeable(r,tag)) {
        KeReleaseSpinLock(&mappingLock, old);
        WhLog("host: approximate mapping free refused (tag or still mapped)\n");
        return;
    }
    for (link=&mappings; *link!=r; link=&(*link)->Next) { }
    *link=r->Next;
    KeReleaseSpinLock(&mappingLock, old);
    ExFreePool(r);
}
static PVOID NTAPI mmMapLockedPagesWithReservedMapping(PVOID base, ULONG tag, PMDL mdl,
    MEMORY_CACHING_TYPE cache)
{
    PVOID p;
    KIRQL old;
    KeAcquireSpinLock(&mappingLock, &old);
    p=WhMappingMap(WhMappingFind(mappings,base,0), tag,
        mdl ? MmGetMdlByteCount(mdl) : 0, (int)cache, mdl, &reservedOps);
    KeReleaseSpinLock(&mappingLock, old);
    if (!p) WhLog("host: approximate reserved mapping refused or failed\n");
    return p;
}
static VOID NTAPI mmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    WH_MAPPING *r;
    KIRQL old;
    int done=0;
    /* BaseAddress: the address the map gave or the reservation's (hpure.h). */
    KeAcquireSpinLock(&mappingLock, &old);
    r=WhMappingFind(mappings,base,1);
    if (!r) r=WhMappingFind(mappings,base,0);
    done=WhMappingUnmap(r,tag,base,mdl,&reservedOps);
    KeReleaseSpinLock(&mappingLock, old);
    if (!done) WhLog("host: approximate reserved unmap refused\n");
}
const WH_EXPORT WhApproximateExports[] = {
    { "MmAllocateMappingAddress", (PVOID)mmAllocateMappingAddress },
    { "MmFreeMappingAddress", (PVOID)mmFreeMappingAddress },
    { "MmMapLockedPagesWithReservedMapping", (PVOID)mmMapLockedPagesWithReservedMapping },
    { "MmUnmapReservedMapping", (PVOID)mmUnmapReservedMapping },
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
        KPRIORITY once = thread && IMPORT("KeQueryPriorityThread") ? ((PRIORITY)p)(thread) : -1;
        CHECK(once > 0 && once < 32 && ((PRIORITY)p)(thread) == once, "KeQueryPriorityThread twice the same");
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
    /* The self test runs in its caller's thread, a user's: NT 3.1's
     * NtCreateEvent refuses the kernel's pointers there (hkernel2.c). */
    CHECK(event ? KeReadStateEvent(event) != 0 : WhNtVersion < 0x0350, "IoCreateNotificationEvent, signaled (refused on NT 3.1)");
    if (event) ZwClose(handle);
    return failures;
#undef IMPORT
#undef CHECK
}
