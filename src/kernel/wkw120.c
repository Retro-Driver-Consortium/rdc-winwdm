/* WKW120.SYS: the WDM 1.20 export library that sits beside the system's own
 * WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000 (design
 * record 0039, sections 3.3 and 3.4; design record 0041, sections 3, 4.1,
 * 4.2, 4.6 and 4.7; design record 0042, section 4.9).
 *
 * One image for the four systems, its import set the common pairs of record
 * 0041, section 3. Its exports are jump thunks generated from native.csv
 * (build/W120/wkw120x.asm) over _W120Target, which WkW120Initialize fills
 * from the generated table (build/W120/wkw120tab.c): each name either a
 * form of this file (WkW120Forms) or a name looked up in the portable files'
 * export tables. The private exports WkW120Initialize,
 * WkW120SetSystemLookup, WkW120SetOptions and WkW120SetRegistered are real
 * functions, never registered. On the 98 family the VxD registers only the
 * names detected absent; on 2000 a stub binds an adopted driver's imports
 * (record 0039, sections 3.5 and 3.6). With the option (record 0042,
 * sections 4.2 to 4.4) the names recorded none are served by the
 * approximations of kernel/wkw120opt.c, and IoIsWdmVersionAvailable reports
 * 1.20 where the running system's opted-in set is complete.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wdmrtl.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wdmsd.h"
#include "wdmpages.h"
#include "wdmcpu.h"
#include "wkcc.h"
#include "wkw120opt.h"

/* The tag of the pool this image takes. */
#define WK_W120_TAG 0x6b4b7731UL

/* The generated table and the array the thunks jump through: Form 1 a form
 * of this file, 0 a portable table's name, 2 no form but the approximation;
 * In2000 a name answered on 2000 by default; Approx bit 1 the approximation
 * serving the 98 family, bit 2 an option name on 2000 (record 0042, section
 * 4.3); and whether the 2000 opted-in set is complete (section 4.6). */
typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; } WK_W120_TABENT;
#define WK_W120_FORM_APPROX_ONLY 2
#define WK_W120_APPROX_98 1
#define WK_W120_APPROX_2000 2
extern const WK_W120_TABENT WkW120Table[];
extern const ULONG WkW120Count;
extern ULONG WkW120Complete2000;        /* not const: the host test sets it */
extern PVOID W120Target[];

/* The import table over the common set (build/W120/wkw120imp.asm). */
typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
extern const WK_W120_IMPORT WkW120Imports[];

/* The names the VxD registered (record 0042, section 4.9); the host test's
 * ntddk.h declares the type for its callers, so it is defined once. */
#ifndef WK_W120_REGISTERED_DECLARED
typedef struct { const char *Module; const char *Name; PVOID Address; } WK_W120_REGISTERED;
#endif

/* The remove-lock names of kernel/remove_lock.c, its forms as they stand. */
VOID NTAPI WkIoInitializeRemoveLockEx(PIO_REMOVE_LOCK lock, ULONG poolTag,
    ULONG maxMinutes, ULONG highWatermark, ULONG size);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag,
    PCSTR file, ULONG line, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);

/* The build's freestanding memset (kernel/memory.c). */
void *WK_CDECL memset(void *destination, int value, size_t count);

/* ZwCreateEvent, which the 2000 DDK's ntddk.h does not declare (it is
 * ntifs.h's), for W120_IoCreate*Event (design record 0041, section 4.2). */
NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state);

/* ------------------------------------------------------------------ */
/* The private state                                                  */
/* ------------------------------------------------------------------ */

#define WK_W120_NOT_BEGUN 0
#define WK_W120_RUNNING   1
#define WK_W120_DONE      2

/* The state and the kept status are not static: the host test drives them to
 * exercise the three initialization states. */
volatile LONG WkW120State;
volatile NTSTATUS WkW120InitStatus;

/* Every read of the state and of the published snapshot is an interlocked
 * operation that changes nothing (record 0042, section 4.9). */
static LONG WkW120ReadState(void)
{
    return WK_CMPXCHG(&WkW120State, 0, 0);
}
static PVOID WkW120SystemLookup;        /* the 2000 stub's MmGetSystemRoutineAddress */
static ULONG WkW120Options;             /* WkW120SetOptions's value */
/* The option as the initialization froze it (bit 0 of the options), set
 * before the state reads DONE and never after (record 0042, section 4.1). */
static ULONG WkW120Opted;
/* The registered names and count, published to the lookup as one snapshot
 * record by one interlocked exchange (record 0042, section 4.9). */
typedef struct { const WK_W120_REGISTERED *Names; ULONG Count; } WK_W120_REGISTERED_SNAPSHOT;
static WK_W120_REGISTERED_SNAPSHOT WkW120Registered;
static void *volatile WkW120RegisteredPtr;
static void *WkW120ReadPtr(void *volatile *p)
{
    return (void *)WK_CMPXCHG(p, 0, 0);
}
static ULONG WkW120Suites;              /* the 2000 ProductSuite bits */
static KSPIN_LOCK WkW120SvcLock;        /* wdmsvc.c's spin lock */
static FAST_MUTEX WkW120SdMutex;        /* wdmsd.c's fast mutex */
static KSPIN_LOCK WkW120SlistLock;      /* the lock the system's S-list names take */

/* Interrupts masked where the build gives a way; no-op on a host without it. */
static ULONG WkW120Disable(void)
{
#if defined(_MSC_VER) || (defined(__GNUC__) && defined(__i386__))
    return WkCcSaveDisable();
#else
    return 0;
#endif
}

static void WkW120Restore(ULONG flags)
{
#if defined(_MSC_VER) || (defined(__GNUC__) && defined(__i386__))
    WkCcRestore(flags);
#else
    (void)flags;
#endif
}

/* The CPUID leaves and CR4 ExIsProcessorFeaturePresent answers from, read
 * once per call (design record 0040, section 3.3; record 0042, section 3.4),
 * the form of src/host/hkernel2.c's cpuInfo: CPUID only when the EFLAGS ID
 * bit toggles, and CR4 only where leaf 1 reports a feature it controls. */
static void WkW120CpuInfo(WK_CPU_INFO *info)
{
    ULONG before = 0, after = 0, max = 0, features = 0, featuresEcx = 0, extended = 0, cr4val = 0;
    info->Features = 0;
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->Cr4 = 0;
#if defined(_MSC_VER)
    __asm { pushfd }
    __asm { pop eax }
    __asm { mov ecx, eax }
    __asm { xor eax, 0x200000 }
    __asm { push eax }
    __asm { popfd }
    __asm { pushfd }
    __asm { pop eax }
    __asm { push ecx }
    __asm { popfd }
    __asm { mov before, ecx }
    __asm { mov after, eax }
    if (!((before ^ after) & 0x200000)) return;
    /* CPUID as its two bytes, EBX kept by hand: the compiler does not see
     * what an _emit changes. */
    __asm { push ebx }
    __asm { xor eax, eax }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max < 1) return;
    __asm { push ebx }
    __asm { mov eax, 1 }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { mov features, edx }
    __asm { mov featuresEcx, ecx }
    __asm { pop ebx }
    info->Features = features;
    info->FeaturesEcx = featuresEcx;
    __asm { push ebx }
    __asm { mov eax, 0x80000000 }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max >= 0x80000001UL) {
        __asm { push ebx }
        __asm { mov eax, 0x80000001 }
        __asm { xor ecx, ecx }
        __asm { _emit 0x0f } __asm { _emit 0xa2 }
        __asm { mov extended, edx }
        __asm { pop ebx }
        info->Extended = extended;
    }
    /* MOV EAX, CR4 as its bytes: MSVC 6.0's inline assembler has no CR4. */
    if (features & 0x4EUL) {
        __asm { _emit 0x0f } __asm { _emit 0x20 } __asm { _emit 0xe0 }
        __asm { mov cr4val, eax }
        info->Cr4 = cr4val;
    }
#elif defined(__GNUC__) && defined(__i386__)
    {
        unsigned long ecx = 0;
        (void)features; (void)featuresEcx; (void)extended; (void)cr4val;
        __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                          : "=&r"(before), "=&r"(after));
        if (!((before ^ after) & 0x200000)) return;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0) : "ebx", "ecx", "edx");
        if (max < 1) return;
        __asm__ volatile ("cpuid" : "=d"(info->Features), "+c"(ecx) : "a"(1) : "ebx");
        info->FeaturesEcx = ecx;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0x80000000) : "ebx", "ecx", "edx");
        if (max >= 0x80000001U)
            __asm__ volatile ("cpuid" : "=d"(info->Extended) : "a"(0x80000001), "c"(0) : "ebx");
        if (info->Features & 0x4EUL) __asm__ volatile ("movl %%cr4, %0" : "=r"(info->Cr4));
    }
#else
    (void)before; (void)after; (void)max; (void)features; (void)featuresEcx; (void)extended; (void)cr4val;
#endif
}

/* ------------------------------------------------------------------ */
/* The forms of design record 0041, section 4 (each W120_<Name>)      */
/* ------------------------------------------------------------------ */

/* 4.1: the shared processor-feature core over the CPUID and CR4 read once
 * per call (record 0040, section 3.3; record 0042, section 3.4). */
static BOOLEAN NTAPI W120_ExIsProcessorFeaturePresent(ULONG feature)
{
    WK_CPU_INFO info;
    WkW120CpuInfo(&info);
    return (BOOLEAN)WkCpuFeature(feature, &info);
}

/* 4.1: the tag is not checked, as no free build checks it. */
static VOID NTAPI W120_ExFreePoolWithTag(PVOID block, ULONG tag)
{
    (void)tag;
    ExFreePool(block);
}

/* 4.7: on the 98 family no product suite, FALSE; on 2000 the ProductSuite
 * bits read at initialization, each suite's ordinal its bit (XP wdm.h). */
static BOOLEAN NTAPI W120_ExVerifySuite(ULONG suite)
{
    if (suite >= 16)                     /* SmallBusiness 0 .. WHServer 15 */
        return FALSE;
    return (WkW120Suites & (1UL << suite)) != 0;
}

/* 4.1: the system's own lock-free forms, which these names agree with on one
 * header (design record 0041, section 4.1): a lookaside list the system made
 * is popped by the driver's names and pushed by the system's, so the
 * supplement delegates instead of writing a second form over the same
 * header. */
static PSLIST_ENTRY FASTCALL W120_InterlockedPopEntrySList(PSLIST_HEADER head)
{
    return ExInterlockedPopEntrySList(head, &WkW120SlistLock);
}

static PSLIST_ENTRY FASTCALL W120_InterlockedPushEntrySList(PSLIST_HEADER head, PSLIST_ENTRY entry)
{
    return ExInterlockedPushEntrySList(head, entry, &WkW120SlistLock);
}

/* 4.1: the work items over ExQueueWorkItem, the device object referenced
 * while an item is queued. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device;
} WK_W120_WORK;

static void WkW120Work(PVOID parameter)
{
    WK_W120_WORK *work = parameter;
    PDEVICE_OBJECT device = work->Device;
    PIO_WORKITEM_ROUTINE routine = work->Routine;
    PVOID context = work->Context;
    /* The routine may free its own work item, so nothing of it is read after. */
    routine(device, context);
    ObfDereferenceObject(device);            /* the reference taken by the queue */
}

static PIO_WORKITEM NTAPI W120_IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_W120_WORK *work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*work), WK_W120_TAG);
    if (!work)
        return NULL;
    /* ExInitializeWorkItem's three stores (it is a macro of the kit). */
    work->Item.WorkerRoutine = WkW120Work;
    work->Item.Parameter = work;
    work->Item.List.Flink = NULL;
    work->Routine = NULL;
    work->Context = NULL;
    work->Device = device;
    ObfReferenceObject(device);
    return (PIO_WORKITEM)work;
}

static VOID NTAPI W120_IoFreeWorkItem(PIO_WORKITEM item)
{
    WK_W120_WORK *work = (WK_W120_WORK *)item;
    ObfDereferenceObject(work->Device);
    ExFreePool(work);
}

static VOID NTAPI W120_IoQueueWorkItem(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE routine,
    WORK_QUEUE_TYPE type, PVOID context)
{
    WK_W120_WORK *work = (WK_W120_WORK *)item;
    work->Routine = routine;
    work->Context = context;
    ObfReferenceObject(work->Device);
    ExQueueWorkItem(&work->Item, type);
}

/* 4.1: a completion routine that sets an event, as the backends' form. */
static NTSTATUS WkW120ForwardCompletion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent((PRKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static BOOLEAN NTAPI W120_IoForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT event;
    NTSTATUS status;
    /* The next location is CurrentLocation - 1, which must be at least 1. */
    if (irp->CurrentLocation <= 1)
        return FALSE;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, WkW120ForwardCompletion, &event, TRUE, TRUE, TRUE);
    status = IofCallDriver(device, irp);
    if (status == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return TRUE;
}

/* 4.1: a context holding the device object referenced until the routine
 * returns. */
typedef struct {
    PIO_COMPLETION_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device;
    BOOLEAN OnSuccess, OnError, OnCancel;
} WK_W120_COMPLETION;

/* Installed for every outcome, so that the context and the device's
 * reference are always given back; the driver's routine runs only for the
 * outcomes it asked for, and for the others the wrapper does what the I/O
 * manager does when it skips a routine: the pending mark carried up. */
static NTSTATUS WkW120Completion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_W120_COMPLETION *completion = context;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN run;
    /* The I/O manager runs a routine when the status-selected flag or the
     * cancellation flag matches, not when one of the two replaces the other. */
    run = (NT_SUCCESS(irp->IoStatus.Status) ? completion->OnSuccess : completion->OnError)
        || (irp->Cancel && completion->OnCancel);
    if (run)
        status = completion->Routine(device, irp, completion->Context);
    else if (irp->PendingReturned && irp->CurrentLocation <= irp->StackCount)
        IoMarkIrpPending(irp);
    ObfDereferenceObject(completion->Device);
    ExFreePool(completion);
    return status;
}

static NTSTATUS NTAPI W120_IoSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp,
    PIO_COMPLETION_ROUTINE routine, PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    WK_W120_COMPLETION *completion;
    if (!routine) {
        IoSetCompletionRoutine(irp, NULL, NULL, success, error, cancel);
        return STATUS_SUCCESS;
    }
    completion = ExAllocatePoolWithTag(NonPagedPool, sizeof(*completion), WK_W120_TAG);
    if (!completion)
        return STATUS_INSUFFICIENT_RESOURCES;
    completion->Routine = routine;
    completion->Context = context;
    completion->Device = device;
    completion->OnSuccess = success;
    completion->OnError = error;
    completion->OnCancel = cancel;
    ObfReferenceObject(device);
    IoSetCompletionRoutine(irp, WkW120Completion, completion, TRUE, TRUE, TRUE);
    return STATUS_SUCCESS;
}

/* 4.1: the system's synchronous report made on a work item, then the
 * callback; the notification is the caller's, so its declared bytes are
 * copied into the report's own nonpaged block before the queue returns. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    PDEVICE_CHANGE_COMPLETE_CALLBACK Callback;
    PVOID Context;
} WK_W120_REPORT;

static void WkW120Report(PVOID parameter)
{
    WK_W120_REPORT *report = parameter;
    PDEVICE_CHANGE_COMPLETE_CALLBACK callback = report->Callback;
    PVOID context = report->Context;
    (void)IoReportTargetDeviceChange(report->Device, (PVOID)(report + 1));
    if (callback)
        callback(context);
    ObfDereferenceObject(report->Device);
    ExFreePool(report);
}

static NTSTATUS NTAPI W120_IoReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT device,
    PVOID structure, PDEVICE_CHANGE_COMPLETE_CALLBACK callback, PVOID context)
{
    WK_W120_REPORT *report;
    ULONG size;
    if (!structure)
        return STATUS_INVALID_PARAMETER;
    size = ((PLUGPLAY_NOTIFICATION_HEADER *)structure)->Size;
    if (size < sizeof(PLUGPLAY_NOTIFICATION_HEADER))
        return STATUS_INVALID_PARAMETER;
    report = ExAllocatePoolWithTag(NonPagedPool, sizeof(*report) + size, WK_W120_TAG);
    if (!report)
        return STATUS_INSUFFICIENT_RESOURCES;
    report->Item.WorkerRoutine = WkW120Report;
    report->Item.Parameter = report;
    report->Item.List.Flink = NULL;
    report->Device = device;
    report->Callback = callback;
    report->Context = context;
    {
        UCHAR *to = (UCHAR *)(report + 1);
        const UCHAR *from = (const UCHAR *)structure;
        ULONG i;
        for (i = 0; i < size; ++i)
            to[i] = from[i];
    }
    ObfReferenceObject(device);
    ExQueueWorkItem(&report->Item, CriticalWorkQueue);
    return STATUS_SUCCESS;
}

/* 4.1: the stdcall forms of the system's fastcall routines. */
static VOID NTAPI W120_KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    KefAcquireSpinLockAtDpcLevel(lock);
}

static VOID NTAPI W120_KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock)
{
    KefReleaseSpinLockFromDpcLevel(lock);
}

/* 4.1, under hal.dll: a serializing instruction (the system's own is under
 * ntoskrnl.exe only). */
static VOID NTAPI W120_KeFlushWriteBuffer(void)
{
#if defined(_MSC_VER)
    __asm {
        lock or dword ptr [esp], 0
    }
#elif defined(__GNUC__) && defined(__i386__)
    __asm__ volatile ("lock; orl $0, (%%esp)" : : : "memory");
#endif
}

/* 4.2: the kit's DISPATCHER_HEADER SignalState. */
static LONG NTAPI W120_KeReadStateEvent(PRKEVENT event)
{
    return event->Header.SignalState;
}

/* 4.2: the kit's Busy read at DISPATCH_LEVEL, then the system's
 * KeRemoveByKeyDeviceQueue, which on one processor nothing can come between. */
static PKDEVICE_QUEUE_ENTRY NTAPI W120_KeRemoveByKeyDeviceQueueIfBusy(PKDEVICE_QUEUE queue, ULONG key)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    PKDEVICE_QUEUE_ENTRY entry = queue->Busy ? KeRemoveByKeyDeviceQueue(queue, key) : NULL;
    KfLowerIrql(old);
    return entry;
}

/* 4.1: the build's freestanding memset. */
static VOID NTAPI W120_RtlFillMemory(PVOID destination, SIZE_T length, UCHAR fill)
{
    (void)memset(destination, fill, (size_t)length);
}

/* 4.2: IoInitializeIrp keeping AllocationFlags, as kernel/irp.c does. */
static VOID NTAPI W120_IoReuseIrp(PIRP irp, NTSTATUS status)
{
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = allocationFlags;
    irp->IoStatus.Status = status;
}

/* 4.2: ZwCreateEvent with OBJ_OPENIF and ObReferenceObjectByHandle for
 * ExEventObjectType, the event created signaled; the reference is given back
 * at once, the open handle keeping the event, which the caller ends by
 * closing the handle; the handle closed here only when the reference
 * fails. */
static PKEVENT NTAPI WkW120CreateEvent(PUNICODE_STRING name, PHANDLE handle, BOOLEAN notification)
{
    OBJECT_ATTRIBUTES attributes;
    PKEVENT event;
    NTSTATUS status;
    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, NULL);
    status = ZwCreateEvent(handle, EVENT_ALL_ACCESS, &attributes,
        notification ? NotificationEvent : SynchronizationEvent, TRUE);
    if (!NT_SUCCESS(status))
        return NULL;
    status = ObReferenceObjectByHandle(*handle, EVENT_ALL_ACCESS, *ExEventObjectType,
        KernelMode, (PVOID *)&event, NULL);
    if (!NT_SUCCESS(status)) {
        ZwClose(*handle);
        return NULL;
    }
    ObfDereferenceObject(event);
    return event;
}

static PKEVENT NTAPI W120_IoCreateNotificationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return WkW120CreateEvent(name, handle, TRUE);
}

static PKEVENT NTAPI W120_IoCreateSynchronizationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return WkW120CreateEvent(name, handle, FALSE);
}

/* 4.7: MmCached by MmMapLockedPages with MDL_MAPPING_CAN_FAIL set around the
 * call only where the caller's flags lack it, cleared after it only then,
 * every other flag the mapper changed kept; another cache type or a failed
 * map NULL where BugCheckOnFailure allows it, a bug check where it does not
 * (design record 0041, section 4.7). */
static PVOID NTAPI W120_MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugcheck, MM_PAGE_PRIORITY priority)
{
    BOOLEAN setBit;
    PVOID mapped;
    (void)base;
    (void)priority;
    if (cache != MmCached) {
        if (bugcheck)
            KeBugCheckEx(0x3F, 0, 0, 0, 0);     /* NO_MORE_SYSTEM_PTES, as a failed map */
        return NULL;
    }
    /* A user mapping is the system's own, its failure raised as the
     * system raises it; MDL_MAPPING_CAN_FAIL is a kernel mapping's. */
    if (mode != KernelMode)
        return MmMapLockedPages(mdl, mode);
    /* With BugCheckOnFailure the caller's flags are left as they are and a
     * map that fails anyway (the caller's own bit set) bug checks. */
    if (bugcheck) {
        mapped = MmMapLockedPages(mdl, mode);
        if (!mapped)
            KeBugCheckEx(0x3F, 0, 0, 0, 0);     /* NO_MORE_SYSTEM_PTES */
        return mapped;
    }
    setBit = (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL) == 0;
    if (setBit)
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    mapped = MmMapLockedPages(mdl, mode);
    if (setBit)
        mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    return mapped;
}

/* 4.6: pages one at a time by MmAllocateContiguousMemory filtered by
 * MmGetPhysicalAddress against the ranges of wdmpages.h, zeroed, the MDL the
 * supplement's (record 0040, section 4.4). */
typedef struct _WKW120_PAGES {
    struct _WKW120_PAGES *Next;
    PMDL Mdl;
    ULONG Count;
    PVOID Address[1];
} WKW120_PAGES;

static WKW120_PAGES *WkW120Pages;

static PMDL NTAPI W120_MmAllocatePagesForMdl(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T total)
{
    WK_PAGE_RANGES ranges;
    WKW120_PAGES *record;
    PMDL mdl;
    ULONG want, taken = 0, token;
    if (!total || !WkPageRangesStart(&ranges, (WK_U64)low.QuadPart, (WK_U64)high.QuadPart,
                                     (WK_U64)skip.QuadPart))
        return NULL;
    want = total > 0x7fff * PAGE_SIZE ? 0x7fff : (ULONG)((total + PAGE_SIZE - 1) / PAGE_SIZE);
    mdl = ExAllocatePoolWithTag(NonPagedPool, sizeof(MDL) + want * sizeof(PFN_NUMBER), WK_W120_TAG);
    record = ExAllocatePoolWithTag(NonPagedPool, sizeof(WKW120_PAGES) + (want - 1) * sizeof(PVOID),
                                   WK_W120_TAG);
    if (!mdl || !record) {
        if (mdl) ExFreePool(mdl);
        if (record) ExFreePool(record);
        return NULL;
    }
    /* The whole MDL header and its frame array: Next, StartVa, MappedSystemVa
     * and ByteOffset must read as no address, not as pool contents. */
    (void)memset(mdl, 0, sizeof(MDL) + want * sizeof(PFN_NUMBER));
    while (taken < want && WkPageRangesNext(&ranges)) {
        while (taken < want) {
            PHYSICAL_ADDRESS highest;
            PVOID page;
            ULONG frame;
            highest.QuadPart = (LONGLONG)ranges.High;
            page = MmAllocateContiguousMemory(PAGE_SIZE, highest);
            if (!page)
                break;
            frame = (ULONG)(MmGetPhysicalAddress(page).QuadPart >> 12);
            if (frame < ranges.First || frame > ranges.Last) {
                MmFreeContiguousMemory(page);
                break;
            }
            (void)memset(page, 0, PAGE_SIZE);
            record->Address[taken] = page;
            ((PFN_NUMBER *)(mdl + 1))[taken] = frame;
            ++taken;
        }
    }
    if (!taken) {
        ExFreePool(mdl);
        ExFreePool(record);
        return NULL;
    }
    mdl->Size = (CSHORT)(sizeof(MDL) + want * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->ByteCount = taken * PAGE_SIZE;
    record->Mdl = mdl;
    record->Count = taken;
    token = WkW120Disable();
    record->Next = WkW120Pages;
    WkW120Pages = record;
    WkW120Restore(token);
    return mdl;
}

static VOID NTAPI W120_MmFreePagesFromMdl(PMDL mdl)
{
    WKW120_PAGES **link, *record = NULL;
    ULONG i, token = WkW120Disable();
    for (link = &WkW120Pages; *link; link = &(*link)->Next)
        if ((*link)->Mdl == mdl) {
            record = *link;
            *link = record->Next;
            break;
        }
    WkW120Restore(token);
    if (!record)
        return;
    for (i = 0; i < record->Count; ++i)
        MmFreeContiguousMemory(record->Address[i]);
    ExFreePool(record);
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
}

/* 4.1 and 3.4: the lookup, decision D. The name is the caller's
 * UNICODE_STRING against ASCII names, exact case. */
static BOOLEAN WkW120NameIs(PCUNICODE_STRING name, const char *ascii)
{
    USHORT i, chars = name->Length / sizeof(WCHAR);
    if (name->Length & 1)
        return FALSE;
    for (i = 0; i < chars; ++i) {
        if (!ascii[i] || name->Buffer[i] != (WCHAR)(unsigned char)ascii[i])
            return FALSE;
    }
    return ascii[chars] == 0;
}

static BOOLEAN WkW120StrEq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static PVOID WkW120LookupCommon(PCUNICODE_STRING name)
{
    const WK_W120_IMPORT *e;
    for (e = WkW120Imports; e->Name; ++e)
        if (WkW120NameIs(name, e->Name))
            return *e->Slot;
    return NULL;
}

static PVOID WkW120LookupRegistered(PCUNICODE_STRING name)
{
    const WK_W120_REGISTERED_SNAPSHOT *snapshot =
        (const WK_W120_REGISTERED_SNAPSHOT *)WkW120ReadPtr(&WkW120RegisteredPtr);
    ULONG i;
    if (!snapshot)
        return NULL;
    for (i = 0; i < snapshot->Count; ++i)
        if (WkW120NameIs(name, snapshot->Names[i].Name))
            return snapshot->Names[i].Address;
    return NULL;
}

/* The option as frozen, read only once the state reads DONE, by the
 * interlocked read every use of an initialized datum takes (record 0042,
 * section 4.9). */
static BOOLEAN WkW120OptedIn(void)
{
    return WkW120ReadState() == WK_W120_DONE && WkW120Opted != 0;
}

/* A name the supplement answers on 2000: by default its In2000 names, and
 * with the option in force for this load its option names (record 0042,
 * section 4.3). */
static PVOID WkW120LookupOwn2000(PCUNICODE_STRING name)
{
    ULONG i;
    BOOLEAN opted = WkW120OptedIn();
    for (i = 0; i < WkW120Count; ++i)
        if ((WkW120Table[i].In2000 || (opted && (WkW120Table[i].Approx & WK_W120_APPROX_2000))) &&
            WkW120NameIs(name, WkW120Table[i].Name))
            return W120Target[i];
    return NULL;
}

/* The level name's entry of the published snapshot, NULL until the VxD has
 * registered it (record 0042, section 4.2). */
static PVOID WkW120LevelRegistered(void)
{
    const WK_W120_REGISTERED_SNAPSHOT *snapshot =
        (const WK_W120_REGISTERED_SNAPSHOT *)WkW120ReadPtr(&WkW120RegisteredPtr);
    ULONG i;
    if (!snapshot)
        return NULL;
    for (i = 0; i < snapshot->Count; ++i)
        if (WkW120StrEq(snapshot->Names[i].Module, "ntoskrnl.exe") &&
            WkW120StrEq(snapshot->Names[i].Name, "IoIsWdmVersionAvailable"))
            return snapshot->Names[i].Address;
    return NULL;
}

static BOOLEAN NTAPI W120_IoIsWdmVersionAvailable(UCHAR major, UCHAR minor);

static PVOID NTAPI W120_MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    if (!WkW120SystemLookup) {
        PVOID found;
        /* The level name is the one system name the supplement's answers
         * before the system's, and only once the VxD registered it, so that
         * a static import and a lookup get the same answer (record 0042,
         * section 4.2). */
        if (WkW120NameIs(name, "IoIsWdmVersionAvailable")) {
            found = WkW120LevelRegistered();
            if (found)
                return found;
        }
        found = WkW120LookupCommon(name);
        if (!found)
            found = WkW120LookupRegistered(name);
        return found;
    } else {
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))WkW120SystemLookup;
        PVOID found;
        /* The lookup's own name is the supplement's (record 0039, section
         * 3.4: an override before the system's names), so that a driver
         * that keeps the answer keeps the supplement's names too; so is the
         * level name, which the stub binds to the supplement's and whose
         * answer follows the option (record 0042, section 4.2). */
        if (WkW120NameIs(name, "MmGetSystemRoutineAddress"))
            return (PVOID)W120_MmGetSystemRoutineAddress;
        if (WkW120NameIs(name, "IoIsWdmVersionAvailable"))
            return (PVOID)W120_IoIsWdmVersionAvailable;
        found = system(name);
        if (!found)
            found = WkW120LookupOwn2000(name);
        return found;
    }
}

/* 4.2: RtlDeleteRegistryValue with RTL_REGISTRY_HANDLE, the name copied to a
 * terminated buffer. */
static NTSTATUS NTAPI W120_ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    PWSTR buffer;
    ULONG bytes, i;
    NTSTATUS status;
    if (!key || !name || !name->Buffer)
        return STATUS_INVALID_PARAMETER;
    bytes = name->Length + sizeof(WCHAR);
    buffer = ExAllocatePoolWithTag(PagedPool, bytes, WK_W120_TAG);
    if (!buffer)
        return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < name->Length / sizeof(WCHAR); ++i)
        buffer[i] = name->Buffer[i];
    buffer[name->Length / sizeof(WCHAR)] = 0;
    status = RtlDeleteRegistryValue(RTL_REGISTRY_HANDLE, (PCWSTR)key, buffer);
    ExFreePool(buffer);
    return status;
}

/* Record 0042, section 4.2: TRUE for major 1 and a minor up to 0x20 with the
 * option on a system whose opted-in binding set is complete, otherwise the
 * system's own answer. On the 98 family the set is complete when the VxD
 * registered this name, which it does only then, so this answers 1.20 only
 * once its own name is in the published snapshot; on 2000 the generated
 * table says whether the 2000 set is complete. */
static BOOLEAN NTAPI W120_IoIsWdmVersionAvailable(UCHAR major, UCHAR minor)
{
    if (major == 1 && minor <= 0x20 && WkW120OptedIn() &&
        (WkW120SystemLookup ? WkW120Complete2000 != 0 : WkW120LevelRegistered() != NULL))
        return TRUE;
    return IoIsWdmVersionAvailable(major, minor);
}

/* ------------------------------------------------------------------ */
/* The export tables the names looked up at initialization live in    */
/* ------------------------------------------------------------------ */

static const WK_RTL_EXPORT *WkW120ExportTables[] = {
    WkRtlExports, WkSvcExports, WkExtExports, WkSdExports, NULL
};

static PVOID WkW120LookupTable(const char *name)
{
    const WK_RTL_EXPORT **table;
    const WK_RTL_EXPORT *e;
    for (table = WkW120ExportTables; *table; ++table)
        for (e = *table; e->Name; ++e)
            if (WkW120StrEq(e->Name, name))
                return e->Address;
    return NULL;
}

/* The forms of this file, by name, for the generated table's Form 1. */
static const WK_RTL_EXPORT WkW120Forms[] = {
    { "ExFreePoolWithTag", (PVOID)W120_ExFreePoolWithTag },
    { "ExIsProcessorFeaturePresent", (PVOID)W120_ExIsProcessorFeaturePresent },
    { "ExVerifySuite", (PVOID)W120_ExVerifySuite },
    { "InterlockedPopEntrySList", (PVOID)W120_InterlockedPopEntrySList },
    { "InterlockedPushEntrySList", (PVOID)W120_InterlockedPushEntrySList },
    { "IoAcquireRemoveLockEx", (PVOID)WkIoAcquireRemoveLockEx },
    { "IoAllocateWorkItem", (PVOID)W120_IoAllocateWorkItem },
    { "IoCreateNotificationEvent", (PVOID)W120_IoCreateNotificationEvent },
    { "IoCreateSynchronizationEvent", (PVOID)W120_IoCreateSynchronizationEvent },
    { "IoForwardIrpSynchronously", (PVOID)W120_IoForwardIrpSynchronously },
    { "IoFreeWorkItem", (PVOID)W120_IoFreeWorkItem },
    { "IoInitializeRemoveLockEx", (PVOID)WkIoInitializeRemoveLockEx },
    { "IoIsWdmVersionAvailable", (PVOID)W120_IoIsWdmVersionAvailable },
    { "IoQueueWorkItem", (PVOID)W120_IoQueueWorkItem },
    { "IoReleaseRemoveLockAndWaitEx", (PVOID)WkIoReleaseRemoveLockAndWaitEx },
    { "IoReleaseRemoveLockEx", (PVOID)WkIoReleaseRemoveLockEx },
    { "IoReportTargetDeviceChangeAsynchronous", (PVOID)W120_IoReportTargetDeviceChangeAsynchronous },
    { "IoReuseIrp", (PVOID)W120_IoReuseIrp },
    { "IoSetCompletionRoutineEx", (PVOID)W120_IoSetCompletionRoutineEx },
    { "KeAcquireSpinLockAtDpcLevel", (PVOID)W120_KeAcquireSpinLockAtDpcLevel },
    { "KeFlushWriteBuffer", (PVOID)W120_KeFlushWriteBuffer },
    { "KeReadStateEvent", (PVOID)W120_KeReadStateEvent },
    { "KeReleaseSpinLockFromDpcLevel", (PVOID)W120_KeReleaseSpinLockFromDpcLevel },
    { "KeRemoveByKeyDeviceQueueIfBusy", (PVOID)W120_KeRemoveByKeyDeviceQueueIfBusy },
    { "MmAllocatePagesForMdl", (PVOID)W120_MmAllocatePagesForMdl },
    { "MmFreePagesFromMdl", (PVOID)W120_MmFreePagesFromMdl },
    { "MmGetSystemRoutineAddress", (PVOID)W120_MmGetSystemRoutineAddress },
    { "MmMapLockedPagesSpecifyCache", (PVOID)W120_MmMapLockedPagesSpecifyCache },
    { "RtlFillMemory", (PVOID)W120_RtlFillMemory },
    { "ZwDeleteValueKey", (PVOID)W120_ZwDeleteValueKey },
    { 0, 0 }
};

static PVOID WkW120LookupForm(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120Forms; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return e->Address;
    return NULL;
}

static PVOID WkW120LookupApprox(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120ApproxForms; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return e->Address;
    return NULL;
}

/* A table entry's default form: a form of this file, a portable table's
 * name, or none for a name served only by its approximation. */
static PVOID WkW120Default(const WK_W120_TABENT *e)
{
    if (e->Form == WK_W120_FORM_APPROX_ONLY)
        return NULL;
    return e->Form ? WkW120LookupForm(e->Name) : WkW120LookupTable(e->Name);
}

/* What a thunk jumps to on this family (record 0042, section 4.3): on the 98
 * family the approximation where it serves the family (the VxD registers it
 * only with the option), else the default; on 2000 the default where the
 * name is answered by default, the approximation for an option name, else
 * whichever exists (a name 2000 has of its own, never bound there). NULL
 * when an implementation the table names is missing, which fails the
 * initialization. */
static PVOID WkW120Choose(const WK_W120_TABENT *e, BOOLEAN family98)
{
    PVOID form = WkW120Default(e);
    PVOID approx = e->Approx ? WkW120LookupApprox(e->Name) : NULL;
    if (e->Form != WK_W120_FORM_APPROX_ONLY && !form)
        return NULL;
    if (e->Approx && !approx)
        return NULL;
    if (family98)
        return (e->Approx & WK_W120_APPROX_98) ? approx : form;
    if (e->In2000)
        return form;
    if (e->Approx & WK_W120_APPROX_2000)
        return approx;
    return form ? form : approx;
}

/* ------------------------------------------------------------------ */
/* The 2000 ProductSuite strings mapped to SUITE_TYPE bits             */
/* ------------------------------------------------------------------ */

/* The suite names are pure ASCII, kept as char so that the host test needs
 * no wide literal; the registry's WCHAR text is compared to each. */
typedef struct { const char *Text; ULONG Bit; } WK_W120_SUITE;

static const WK_W120_SUITE WkW120SuiteMap[] = {
    { "Small Business", 0x0001 },
    { "Enterprise", 0x0002 },
    { "BackOffice", 0x0004 },
    { "Communication Server", 0x0008 },
    { "Terminal Server", 0x0010 },
    { "Small Business(Restricted)", 0x0020 },
    { "EmbeddedNT", 0x0040 },
    { "DataCenter", 0x0080 },
    { "Personal", 0x0200 },
    { "Blade", 0x0400 },
    { "Storage Server", 0x2000 },
    { "Compute Server", 0x4000 },
    { "WH Server", 0x8000 },
    { 0, 0 }
};

static ULONG WkW120SuiteBit(PWSTR text, PWSTR end)
{
    const WK_W120_SUITE *s;
    ULONG chars = (ULONG)(end - text);
    for (s = WkW120SuiteMap; s->Text; ++s) {
        ULONG i;
        for (i = 0; i < chars && text[i] && s->Text[i] &&
                    text[i] == (WCHAR)(unsigned char)s->Text[i]; ++i)
            ;
        if (!s->Text[i] && i < chars && !text[i])
            return s->Bit;
    }
    return 0;
}

/* The registry paths, as WCHAR arrays so that no host needs a wide literal. */
static const WCHAR WkW120ProductOptionsPath[] = {
    '\\', 'R', 'e', 'g', 'i', 's', 't', 'r', 'y', '\\', 'M', 'a', 'c', 'h', 'i', 'n', 'e',
    '\\', 'S', 'y', 's', 't', 'e', 'm', '\\', 'C', 'u', 'r', 'r', 'e', 'n', 't', 'C', 'o',
    'n', 't', 'r', 'o', 'l', 'S', 'e', 't', '\\', 'C', 'o', 'n', 't', 'r', 'o', 'l', '\\',
    'P', 'r', 'o', 'd', 'u', 'c', 't', 'O', 'p', 't', 'i', 'o', 'n', 's', 0
};
static const WCHAR WkW120ProductSuiteValue[] = { 'P', 'r', 'o', 'd', 'u', 'c', 't', 'S', 'u', 'i', 't', 'e', 0 };

static void WkW120ReadProductSuite(void)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, value;
    HANDLE key;
    NTSTATUS status;
    UCHAR buffer[16 + 512];
    KEY_VALUE_PARTIAL_INFORMATION *info = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    ULONG bytes = sizeof(buffer);
    ULONG available;
    PWSTR p, end;
    WkW120Suites = 0;
    RtlInitUnicodeString(&path, WkW120ProductOptionsPath);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (!NT_SUCCESS(status))
        return;
    RtlInitUnicodeString(&value, WkW120ProductSuiteValue);
    status = ZwQueryValueKey(key, &value, KeyValuePartialInformation, info, bytes, &bytes);
    ZwClose(key);
    if (!NT_SUCCESS(status))
        return;
    /* The registry's answer is trusted only within the buffer it was read
     * into: a multi-string of whole WCHARs, none of its strings overrunning. */
    if (info->Type != REG_MULTI_SZ)
        return;
    if (info->DataLength & 1)
        return;
    available = sizeof(buffer) - (ULONG)(info->Data - buffer);
    if (info->DataLength > available)
        return;
    p = (PWSTR)info->Data;
    end = p + info->DataLength / sizeof(WCHAR);
    while (p < end && *p) {
        WkW120Suites |= WkW120SuiteBit(p, end);
        while (p < end && *p) ++p;
        ++p;
    }
}

/* ------------------------------------------------------------------ */
/* The private interfaces (design record 0042, section 4.9)            */
/* ------------------------------------------------------------------ */

/* One guard word over the two settings and the state's 0-to-1 move, taken by
 * an interlocked compare-exchange and spun on by a 1 ms delay (record 0042,
 * section 4.9): a setter either stores before the move, taken whole into the
 * initialization's copy, or sees the state moved and changes nothing. */
static volatile LONG WkW120Guard;

static void WkW120TakeGuard(void)
{
    LARGE_INTEGER delay;
    for (;;) {
        if (WK_CMPXCHG(&WkW120Guard, 1, 0) == 0)
            return;
        delay.QuadPart = -10000;                    /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
}

VOID NTAPI WkW120SetSystemLookup(PVOID routine)
{
    WkW120TakeGuard();
    if (WkW120ReadState() == WK_W120_NOT_BEGUN)
        WkW120SystemLookup = routine;
    WK_STORE(&WkW120Guard, 0);
}

VOID NTAPI WkW120SetOptions(ULONG options)
{
    WkW120TakeGuard();
    if (WkW120ReadState() == WK_W120_NOT_BEGUN)
        WkW120Options = options;
    WK_STORE(&WkW120Guard, 0);
}

/* The VxD calls it once, after the library's tables are in and so after
 * WkW120Initialize (record 0042, section 4.9): it is not frozen by the
 * initialization as the two setters are. The first call publishes; the
 * snapshot is filled before its address is stored by one interlocked
 * operation, which a second call finds taken and leaves alone. */
static LONG WkW120RegisteredTaken;
VOID NTAPI WkW120SetRegistered(const WK_W120_REGISTERED *names, ULONG count)
{
    if (WK_CMPXCHG(&WkW120RegisteredTaken, 1, 0) != 0)
        return;
    WkW120Registered.Names = names;
    WkW120Registered.Count = count;
    (void)WK_XCHG_PTR(&WkW120RegisteredPtr, &WkW120Registered);
}

/* Serialized and idempotent: the first caller runs, a caller seeing RUNNING
 * waits for the first's status, a later call returns the kept status, a
 * failure is never retried (record 0039, section 3.5). The two settings are
 * copied under the guard before the state is moved, and DONE is published by
 * an interlocked exchange (record 0042, section 4.9). */
NTSTATUS NTAPI WkW120Initialize(void)
{
    NTSTATUS status;
    PVOID systemLookup = NULL;
    ULONG options = 0;
    LARGE_INTEGER delay;
    for (;;) {
        LONG state = WkW120ReadState();
        if (state == WK_W120_DONE)
            return WkW120InitStatus;
        if (state == WK_W120_NOT_BEGUN) {
            WkW120TakeGuard();
            state = WkW120ReadState();
            if (state == WK_W120_DONE) {
                WK_STORE(&WkW120Guard, 0);
                return WkW120InitStatus;
            }
            if (state == WK_W120_NOT_BEGUN) {
                systemLookup = WkW120SystemLookup;
                options = WkW120Options;
                WK_STORE(&WkW120State, WK_W120_RUNNING);
                WK_STORE(&WkW120Guard, 0);
                break;
            }
            WK_STORE(&WkW120Guard, 0);
        }
        /* RUNNING: wait on one processor by yielding. */
        delay.QuadPart = -10000;                    /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }

    status = STATUS_UNSUCCESSFUL;
    {
        ULONG i;
        BOOLEAN family98 = (BOOLEAN)(systemLookup == NULL);
        for (i = 0; i < WkW120Count; ++i) {
            if (!WkW120Choose(&WkW120Table[i], family98)) {
                WkW120InitStatus = status;
                (void)WK_XCHG(&WkW120State, WK_W120_DONE);
                return status;
            }
        }
        for (i = 0; i < WkW120Count; ++i)
            W120Target[i] = WkW120Choose(&WkW120Table[i], family98);
    }
    if (systemLookup)
        WkW120ReadProductSuite();
    WkW120OptInitialize((BOOLEAN)(systemLookup == NULL), options);
    WkW120Opted = options & 1;
    KeInitializeSpinLock(&WkW120SlistLock);
    /* wdmsd.c's cache lock, made ready before any name that uses it can run. */
    WkW120SdMutex.Count = 1;
    WkW120SdMutex.Owner = NULL;
    WkW120SdMutex.Contention = 0;
    KeInitializeEvent(&WkW120SdMutex.Event, SynchronizationEvent, FALSE);
    status = STATUS_SUCCESS;
    WkW120InitStatus = status;
    (void)WK_XCHG(&WkW120State, WK_W120_DONE);
    return status;
}

/* ------------------------------------------------------------------ */
/* The adapters the portable files' backend hooks take                 */
/* ------------------------------------------------------------------ */

void *WkRtlAllocate(unsigned long bytes)
{
    return ExAllocatePoolWithTag(PagedPool, bytes, WK_W120_TAG);
}

void WkRtlPureCall(void)
{
    KeBugCheckEx(0xC0000005, 0, 0, 0, 0);
}

PVOID WkSvcAllocate(ULONG bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
}

VOID WkSvcFree(PVOID block)
{
    ExFreePool(block);
}

ULONG WkSvcTimeIncrement(VOID)
{
    return KeQueryTimeIncrement();
}

KIRQL WkSvcLock(VOID)
{
    KIRQL old = KfRaiseIrql(DISPATCH_LEVEL);
    KefAcquireSpinLockAtDpcLevel(&WkW120SvcLock);
    return old;
}

VOID WkSvcUnlock(KIRQL old)
{
    KefReleaseSpinLockFromDpcLevel(&WkW120SvcLock);
    KfLowerIrql(old);
}

NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    (void)pdo;
    (void)bytes;
    (void)buffer;
    (void)needed;
    return STATUS_NOT_IMPLEMENTED;
}

VOID WkSvcHoldDriver(PDRIVER_OBJECT driver)
{
    (void)driver;
}

VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver)
{
    (void)driver;
}

void *WkSdAllocate(unsigned long bytes)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, WK_W120_TAG);
}

void WkSdFree(void *block)
{
    ExFreePool(block);
}

void WkSdLock(void)
{
    ExAcquireFastMutex(&WkW120SdMutex);
}

void WkSdUnlock(void)
{
    ExReleaseFastMutex(&WkW120SdMutex);
}

/* ------------------------------------------------------------------ */
/* The entry point                                                     */
/* ------------------------------------------------------------------ */

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}
