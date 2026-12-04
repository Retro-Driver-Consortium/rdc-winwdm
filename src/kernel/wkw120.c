/* WKW120.SYS: the WDM 1.20 export library that sits beside the system's own
 * WDM on Windows 98, 98 Second Edition, Millennium Edition and 2000 (design
 * record 0039, sections 3.3 and 3.4; design record 0041, sections 3, 4.1,
 * 4.2, 4.6 and 4.7; design record 0042, section 4.9).
 *
 * One image for the four systems, its boot import set from record
 * 0041, section 3.1. Its exports are jump thunks generated from native.csv
 * (build/W120/wkw120x.asm) over _W120Target, which WkW120Initialize fills
 * from the generated table (build/W120/wkw120tab.c): each name either a
 * form of this file (WkW120Forms) or a name looked up in the portable files'
 * export tables. The private exports WkW120Initialize,
 * WkW120SetSystemLookup, WkW120SetOptions, WkW120SetRegistered and
 * WkW120SetPortClsFactory configure the library. The private export
 * W120_PcNewInterruptSync is registered as a PortCls name by the opt-in
 * VxD (0042, section 4.12). The VxD also registers names
 * detected absent and option-gated overrides; on 2000 a stub binds an
 * adopted driver's imports (record 0039, sections 3.5 and 3.6). With the
 * option (record 0042,
 * sections 4.2 to 4.4) the names recorded none are served by the
 * approximations of kernel/wkw120opt.c, and IoIsWdmVersionAvailable reports
 * 1.20 where the running system's opted-in set is complete.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKW120_TEST_HOOKS
/* Hide the DDK declaration so MSVC 6 uses the DATA IAT slot directly. */
#define ExEventObjectType WkDdkExEventObjectType
#include "nt_legacy.h"
#undef ExEventObjectType
extern __declspec(dllimport) POBJECT_TYPE *ExEventObjectType;
#define PC_NO_IMPORTS
#include <portcls.h>
#else
#include <ntddk.h>
#endif
#include "wdmrtl.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wdxpzone.h"
#include "wdmsd.h"
#include "wdmpages.h"
#include "wdmcpu.h"
#include "wdxpntversion.h"
#include "wkcc.h"
#include "wkw120opt.h"
#include "wkw120ask.h"
#include "wkw120_private.h"
#ifdef WK_AVS_QEMU_MAP98
#include "ks_avstream_trace.h"
#endif

/* VMM.H's MAXPRIVATELADDR, the 98-family application's address ceiling.
 * The loader binds the address of this cell, as XP's x86 ntddk.h declares
 * for MmHighestUserAddress (design record 0041, section 4.8). */
PVOID const WkW120HighestUserAddress = (PVOID)0x7fffffffUL;

/* The tag of the pool this image takes. */
#define WK_W120_TAG 0x6b4b7731UL

/* The generated table and the array the thunks jump through: Form 1 a form
 * of this file, 0 a portable table's name, 2 no form but the approximation;
 * In2000 a name answered on 2000 by default; Approx bit 1 the approximation
 * serving the 98 family, bit 2 an option name on 2000 (record 0042, section
 * 4.3); Override a name of the 2000 stub's override set (record 0041,
 * section 4.4); and whether the 2000 opted-in set is complete (section 4.6). */
typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; ULONG Override; } WK_W120_TABENT;
#define WK_W120_2000_DEFAULT_FORM 1
#define WK_W120_2000_OPTION_FORM 2
typedef WCHAR (NTAPI *WK_W120_UPCASE)(WCHAR);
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

/* The build's freestanding memory routines (kernel/memory.c). */
void *WK_CDECL memcpy(void *destination, const void *source, size_t count);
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

/* Record 0041, section 4.2: the zero timeout permits DISPATCH_LEVEL. */
static LONG NTAPI W120_KeReadStateEvent(PRKEVENT event)
{
    LARGE_INTEGER zero;

    zero.QuadPart = 0;
    if (KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &zero) != STATUS_SUCCESS)
        return 0;
    /* Restore a consumed synchronization signal. An already signaled
     * notification event stays signaled. */
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    return 1;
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

BOOLEAN WkW120UsesNtTypeImports(void)
{
    return WkW120SystemLookup != NULL;
}

/* OBJ_OPENIF can return a handle that still needs its type checked.
 * The open handle keeps the event alive after we give back the reference. */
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
    status = ObReferenceObjectByHandle(*handle, EVENT_ALL_ACCESS, W120_TYPE_IMPORT(ExEventObjectType),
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

/* The 2000 stub records the native lookup before initialization.
 * These names sort above the unsafe binary-search range (0039, 3.4). */
static PVOID WkW120AvsMapAddress;
static PVOID WkW120AvsAccessCheckAddress;
static WK_XP_PS_VERSION WkW120PsGetVersion;

static NTSTATUS NTAPI W120_RtlGetVersion(WK_XP_VERSION *version)
{
    /* Windows 2000 DDK 5.00.2195, inc/ddk/ntddk.h:7975-7980,8024-8027.
     * The kernel shared page holds SKU facts regardless of process attach. */
    ULONG product = SharedUserData->ProductTypeIsValid ? SharedUserData->NtProductType : 0;
    return WkXpNtGetVersion(WkW120PsGetVersion, version, product, SharedUserData->SuiteMask);
}

static BOOLEAN NTAPI W120_MmIsThisAnNtAsSystem(VOID) { return FALSE; }

static WK_XP_CONDITIONS NTAPI W120_VerSetConditionMask(WK_XP_CONDITIONS mask, ULONG type, UCHAR condition)
{
    return WkXpSetCondition(mask, type, condition);
}

static NTSTATUS NTAPI W120_RtlVerifyVersionInfo(const WK_XP_VERSION_EX *wanted, ULONG types,
                                               WK_XP_CONDITIONS mask)
{
    WK_XP_VERSION current;
    NTSTATUS status;
    current.Size = sizeof(current);
    status = W120_RtlGetVersion(&current);
    return NT_SUCCESS(status) ? WkXpVerifyBasicVersion(&current, wanted, types, mask) : status;
}

PVOID WkW120AvsSafeMapRoutine(VOID)
{
    return WkW120AvsMapAddress;
}

#ifdef WK_AVS_QEMU_MAP98
BOOLEAN WkW120AvsUses9xMapper(VOID)
{
    return WkW120AvsMapAddress == (PVOID)W120_MmMapLockedPagesSpecifyCache;
}
#endif

PVOID WkW120AvsAccessCheckRoutine(VOID)
{
    return WkW120AvsAccessCheckAddress;
}

static VOID WkW120InitAvsRoutines(PVOID lookup)
{
    static const WCHAR mapName[] = {
        'M','m','M','a','p','L','o','c','k','e','d','P','a','g','e','s','S','p','e','c','i','f','y','C','a','c','h','e',0
    };
    static const WCHAR accessName[] = { 'S','e','A','c','c','e','s','s','C','h','e','c','k',0 };
    UNICODE_STRING name;
    PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))lookup;
    RtlInitUnicodeString(&name, mapName);
    WkW120AvsMapAddress = system(&name);
    RtlInitUnicodeString(&name, accessName);
    WkW120AvsAccessCheckAddress = system(&name);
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

/* PortCls on the 98 family (design record 0042, section 4.12). */
typedef NTSTATUS (NTAPI *W120_NEW_INTERRUPT_SYNC)(PINTERRUPTSYNC *, PUNKNOWN,
    PRESOURCELIST, ULONG, INTERRUPTSYNCMODE);
typedef NTSTATUS (NTAPI *W120_INTERRUPT_SYNC_CALL)(PINTERRUPTSYNC,
    PINTERRUPTSYNCROUTINE, PVOID);

typedef struct W120_INTERRUPT_SYNC_TABLE {
    IInterruptSyncVtbl Table;
    PVOID Init;
    const IInterruptSyncVtbl *NativeTable;
    W120_INTERRUPT_SYNC_CALL NativeCall;
    struct W120_INTERRUPT_SYNC_TABLE *Next;
} W120_INTERRUPT_SYNC_TABLE;

static W120_NEW_INTERRUPT_SYNC W120NativeNewInterruptSync;
static W120_INTERRUPT_SYNC_TABLE *W120InterruptSyncTables;
static KSPIN_LOCK W120InterruptSyncTableLock;
static KSPIN_LOCK W120InterruptSyncCallLock;

/* The VxD sets this at Device_Init before publishing its PortCls table.
 * It clears the pointer if registration fails, before releasing PortCls. */
NTSTATUS NTAPI WkW120SetPortClsFactory(PVOID factory)
{
    if (!WkW120OptedIn() || WkW120SystemLookup) return STATUS_UNSUCCESSFUL;
    W120NativeNewInterruptSync = (W120_NEW_INTERRUPT_SYNC)factory;
    return STATUS_SUCCESS;
}

/* Prefixes end before the first relocated operand, so a loader rebase
 * does not affect identification. FE and SE have the same prefix. */
static const UCHAR W120InterruptSync98Prefix[] = {
    0x83, 0xec, 0x10, 0x8b, 0x44, 0x24, 0x18, 0x8b,
    0x4c, 0x24, 0x1c, 0x89, 0x44, 0x24, 0x00, 0x8b,
    0x44, 0x24, 0x14, 0x8d, 0x54, 0x24, 0x00, 0x89,
    0x44, 0x24, 0x08, 0x8b, 0x40, 0x24, 0x52, 0x68
};
static const UCHAR W120InterruptSyncMePrefix[] = {
    0x55, 0x8b, 0xec, 0x83, 0xec, 0x10, 0x53, 0x56,
    0x8b, 0x75, 0x08, 0x8b, 0x46, 0x24, 0x85, 0xc0,
    0x74, 0x2a, 0x8b, 0x4d, 0x0c, 0x89, 0x75, 0xf8,
    0x89, 0x4d, 0xf0, 0x8b, 0x4d, 0x10, 0x89, 0x4d,
    0xf4, 0x8d, 0x4d, 0xf0, 0x51, 0x68
};

#ifdef WKW120_TEST_HOOKS
extern const UCHAR *WkW120TestInterruptSyncCode(PVOID method);
#endif

static BOOLEAN W120InterruptSyncHasPrefix(const UCHAR *code, const UCHAR *prefix, ULONG bytes)
{
    ULONG i;
    for (i = 0; i < bytes; ++i)
        if (code[i] != prefix[i]) return FALSE;
    return TRUE;
}

static BOOLEAN W120InterruptSyncMatches(W120_INTERRUPT_SYNC_CALL method)
{
    const UCHAR *code;
    if (!method) return FALSE;
#ifdef WKW120_TEST_HOOKS
    code = WkW120TestInterruptSyncCode((PVOID)method);
#else
    code = (const UCHAR *)method;
#endif
    return W120InterruptSyncHasPrefix(code, W120InterruptSync98Prefix, sizeof(W120InterruptSync98Prefix)) ||
           W120InterruptSyncHasPrefix(code, W120InterruptSyncMePrefix, sizeof(W120InterruptSyncMePrefix));
}

static NTSTATUS NTAPI W120_InterruptSyncCall(PINTERRUPTSYNC self,
    PINTERRUPTSYNCROUTINE routine, PVOID context)
{
    const W120_INTERRUPT_SYNC_TABLE *entry =
        CONTAINING_RECORD(self->lpVtbl, W120_INTERRUPT_SYNC_TABLE, Table);
    KIRQL old;
    NTSTATUS status;

    if (entry->NativeTable->GetKInterrupt(self))
        return entry->NativeCall(self, routine, context);
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return STATUS_UNSUCCESSFUL;
    old = KfAcquireSpinLock(&W120InterruptSyncCallLock);
    status = routine(self, context);
    KfReleaseSpinLock(&W120InterruptSyncCallLock, old);
    return status;
}

/* Called with the cache lock held. Published tables are never reclaimed. */
static W120_INTERRUPT_SYNC_TABLE *W120FindInterruptSyncTable(const IInterruptSyncVtbl *native)
{
    W120_INTERRUPT_SYNC_TABLE *entry;
    for (entry = W120InterruptSyncTables; entry; entry = entry->Next)
        if (entry->NativeTable == native) break;
    return entry;
}

NTSTATUS NTAPI W120_PcNewInterruptSync(PINTERRUPTSYNC *out, PUNKNOWN outer,
    PRESOURCELIST resources, ULONG index, INTERRUPTSYNCMODE mode)
{
    const IInterruptSyncVtbl *native;
    W120_INTERRUPT_SYNC_TABLE *entry, *fresh;
    NTSTATUS status;
    KIRQL old;

    if (!W120NativeNewInterruptSync) return STATUS_UNSUCCESSFUL;
    status = W120NativeNewInterruptSync(out, outer, resources, index, mode);
    if (!NT_SUCCESS(status) || !out || !*out) return status;
    native = (*out)->lpVtbl;
    if (!W120InterruptSyncMatches(native->CallSynchronizedRoutine)) return status;

    old = KfAcquireSpinLock(&W120InterruptSyncTableLock);
    entry = W120FindInterruptSyncTable(native);
    KfReleaseSpinLock(&W120InterruptSyncTableLock, old);
    if (!entry) {
        fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), WK_W120_TAG);
        old = KfAcquireSpinLock(&W120InterruptSyncTableLock);
        entry = W120FindInterruptSyncTable(native);
        if (!entry && fresh) {
            fresh->Table = *native;
            fresh->Init = ((const PVOID *)native)[8];
            fresh->NativeTable = native;
            fresh->NativeCall = native->CallSynchronizedRoutine;
            fresh->Table.CallSynchronizedRoutine = W120_InterruptSyncCall;
            fresh->Next = W120InterruptSyncTables;
            W120InterruptSyncTables = entry = fresh;
            fresh = NULL;
        }
        KfReleaseSpinLock(&W120InterruptSyncTableLock, old);
        if (fresh) ExFreePool(fresh);
        if (!entry) {
            native->Release(*out);
            *out = NULL;
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    (*out)->lpVtbl = &entry->Table;
    return status;
}

/* XP DDK ntddk.h:6864-6871. The resolver and the 98-family
 * registration pass both require CX8 before publishing the address. */
ULONG NTAPI WkW120HasCx8(VOID)
{
    return W120_ExIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE);
}

static LONGLONG FASTCALL W120_ExfInterlockedCompareExchange64(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    return WkCcCompareExchange64(destination, *exchange, *comparand);
}

static WK_W120_UPCASE WkW120UpcaseUnicodeChar;

static NTSTATUS NTAPI W120_RtlHashUnicodeString(PCUNICODE_STRING text, BOOLEAN insensitive,
                                               ULONG algorithm, PULONG hash)
{
    ULONG h = 0, i;
    if (!text || !hash || algorithm > 1) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < text->Length / sizeof(WCHAR); ++i) {
        WCHAR c = text->Buffer[i];
        if (insensitive) c = WkW120UpcaseUnicodeChar(c);
        h = h * 65599u + c;
    }
    *hash = h;
    return STATUS_SUCCESS;
}

/* A name the supplement answers on 2000: by default its In2000 names, and
 * with the option in force for this load its option names (record 0042,
 * section 4.3). */
static PVOID WkW120LookupOwn2000(PCUNICODE_STRING name)
{
    ULONG i;
    BOOLEAN opted = WkW120OptedIn();
    if (opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlGetVersion")) {
        WK_XP_GET_VERSION version = W120_RtlGetVersion;
        return (PVOID)version;
    }
    if (opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo"))
        return (PVOID)W120_RtlVerifyVersionInfo;
    for (i = 0; i < WkW120Count; ++i)
        if ((WkW120Table[i].In2000 == WK_W120_2000_DEFAULT_FORM ||
             (opted && (WkW120Table[i].In2000 == WK_W120_2000_OPTION_FORM ||
                        (WkW120Table[i].Approx & WK_W120_APPROX_2000)))) &&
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
        ULONG i;
        /* The 2000 override set first (record 0039, section 3.4; record 0041,
         * section 4.4): a name the stub binds to the supplement for the
         * adopted driver answers the supplement's form here too, so that a
         * static import and a run-time lookup agree; the level name is one,
         * its answer following the option (record 0042, section 4.2). The
         * lookup's own name is the supplement's as well, before the system's
         * names, so that a driver that keeps the answer keeps the
         * supplement's names. */
        for (i = 0; i < WkW120Count; ++i)
            if (WkW120Table[i].Override && WkW120NameIs(name, WkW120Table[i].Name))
                return WkW120Table[i].In2000 == WK_W120_2000_OPTION_FORM && !WkW120OptedIn() ? NULL : W120Target[i];
        if (WkW120NameIs(name, "MmGetSystemRoutineAddress"))
            return (PVOID)W120_MmGetSystemRoutineAddress;
        if (WkW120NameIs(name, "ExfInterlockedCompareExchange64"))
            return WkW120HasCx8() ?
                (PVOID)W120_ExfInterlockedCompareExchange64 : NULL;
        /* A name the system's lookup could fault on is not asked
         * (wkw120ask.h). */
        found = WkW120MayAsk(name->Buffer, (name->Length & 1) ? 0 : name->Length / sizeof(WCHAR), 2) ?
            system(name) : NULL;
        if (!found) {
            static const WCHAR process[] = { 'I','o','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s',0 };
            static const WCHAR thread[] = { 'K','e','G','e','t','C','u','r','r','e','n','t','T','h','r','e','a','d',0 };
            UNICODE_STRING alias;
            /* The older spellings return the same borrowed native objects. */
            if (WkW120NameIs(name, "PsGetCurrentProcess")) {
                RtlInitUnicodeString(&alias, process);
                return system(&alias);
            }
            if (WkW120NameIs(name, "PsGetCurrentThread")) {
                RtlInitUnicodeString(&alias, thread);
                return system(&alias);
            }
            if (WkW120NameIs(name, "IoVolumeDeviceToDosName")) {
                static const WCHAR volume[] = {
                    'R','t','l','V','o','l','u','m','e','D','e','v','i','c','e',
                    'T','o','D','o','s','N','a','m','e',0
                };
                /* The two DDIs have the same status and caller-owned pool buffer. */
                RtlInitUnicodeString(&alias, volume);
                return system(&alias);
            }
            found = WkW120LookupOwn2000(name);
        }
        return found;
    }
}

/* NTKERN consumes the handle on success and on NAME_NOT_FOUND (0041,
 * section 4.2). Only pass it a handle this call opened. */
static NTSTATUS NTAPI W120_ZwDeleteValueKey(HANDLE key, PUNICODE_STRING name)
{
    PWSTR buffer;
    HANDLE privateKey = NULL;
    ULONG valueInfo[(sizeof(KEY_VALUE_BASIC_INFORMATION) + 32 * sizeof(WCHAR)) / sizeof(ULONG)];
    ULONG resultLength;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, valueName;
    WCHAR empty = 0;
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
    buffer[i] = 0;
    RtlInitUnicodeString(&valueName, buffer);
    if (valueName.Length != name->Length) {
        ExFreePool(buffer);
        return STATUS_INVALID_PARAMETER;
    }
    RtlInitUnicodeString(&path, &empty);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, key, NULL);
    status = ZwOpenKey(&privateKey, KEY_SET_VALUE | KEY_QUERY_VALUE, &attributes);
    if (NT_SUCCESS(status) && (!privateKey || privateKey == key))
        status = STATUS_INVALID_HANDLE;
    if (NT_SUCCESS(status)) {
        /* Only the name can affect the size of the basic information. */
        status = ZwQueryValueKey(privateKey, &valueName, KeyValueBasicInformation,
            valueInfo, sizeof(valueInfo), &resultLength);
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW ||
            status == STATUS_BUFFER_TOO_SMALL) {
            /* The value can disappear after the query. Other delete failures
             * are unread, and closing could close a reused handle. */
            status = RtlDeleteRegistryValue(RTL_REGISTRY_HANDLE, (PCWSTR)privateKey, buffer);
        } else {
            ZwClose(privateKey);
        }
    }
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

/* ------------------------------------------------------------------ */
/* The 2000 override groups (design record 0041, section 4.4)        */
/* ------------------------------------------------------------------ */

/* 4.4: the interrupt group. The supplement passes its own spin lock to
 * IoConnectInterrupt unless the driver gave one, and records the synchronize
 * level per interrupt object, so that KeAcquireInterruptSpinLock and
 * KeReleaseInterruptSpinLock raise to the recorded level and take that lock.
 *
 * The table's lifetime (record 0041, section 4.4): one spin lock guards the
 * writers, and a reader count guards the readers, which run above
 * DISPATCH_LEVEL and so must not take a DISPATCH_LEVEL spin lock. A record
 * is never unlinked while any record is published or held. A connect or a
 * disconnect takes its record under the lock (Busy) for the whole of the
 * system's call: until the system's IoConnectInterrupt fails or its
 * IoDisconnectInterrupt returns, the system's interrupt object may hold the
 * record's lock and its service routine run on it. A disconnect then marks
 * the record free (the interrupt pointer stored NULL, interlocked) and gives
 * it up; a free record that no call holds is taken again by the next
 * connect, so that the table is no longer than the most interrupts held at
 * once. A record is published by its interrupt pointer, stored last, so
 * that a record a connect is filling, its pointer still NULL, is never
 * answered, and its fields are rewritten only after its interrupt object
 * is gone. Records are freed only when no record is published or held, in a
 * writer path under the lock at PASSIVE_LEVEL, after the reader count has
 * reached zero. Readers traverse by interlocked reads of the next pointers,
 * which a reuse does not change. */
/* The interrupt objects of one connection: on a multiprocessor system the
 * system's IoConnectInterrupt makes one per processor of the affinity and
 * returns the first (2000 wdm.h, 9626: InterruptObject "points to a set of
 * interrupt objects"), and the service routine is called with the object of
 * the processor it runs on. MAXIMUM_PROCESSORS is 32 on x86. */
#define WK_W120_IRQ_SEEN 32
#define WK_W120_CONNECTING 1
#define WK_W120_DISCONNECTING 2

typedef struct WK_W120_IRQ {
    struct WK_W120_IRQ *Next;
    void *Interrupt;                   /* the object connect returned, NULL while free */
    void *Seen[WK_W120_IRQ_SEEN];      /* the objects the service routine was called with */
    PKSPIN_LOCK Lock;
    KSPIN_LOCK OwnLock;
    volatile LONG Busy;                /* 0, or held: WK_W120_CONNECTING or WK_W120_DISCONNECTING */
    volatile LONG Generation;          /* counted up before each change of Busy */
    KIRQL SynchronizeIrql;
    PKSERVICE_ROUTINE Routine;         /* the driver's, called by WkW120Isr */
    PVOID Context;
} WK_W120_IRQ;
WK_W120_IRQ *WkW120Irqs;               /* the head, read interlocked */
static KSPIN_LOCK WkW120IrqLock;
volatile LONG WkW120IrqReaders;        /* the readers traversing now */
volatile LONG WkW120IrqCount;          /* the records held, for the host test */

static void WkW120IrqEnter(void) { (void)WK_ADD_FETCH(&WkW120IrqReaders, 1); }
static void WkW120IrqLeave(void) { (void)WK_ADD_FETCH(&WkW120IrqReaders, -1); }

/* Whether the record answers object: the object connect returned, or one
 * of the set the service routine was called with. */
static int WkW120IrqHas(WK_W120_IRQ *e, PKINTERRUPT object)
{
    ULONG i;
    if ((PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt) == object)
        return 1;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i) {
        PKINTERRUPT seen = (PKINTERRUPT)WK_LOAD_PTR(&e->Seen[i]);
        if (!seen) break;
        if (seen == object) return 1;
    }
    return 0;
}

/* The objects of a record no longer connected, cleared before the record
 * is given up. */
static void WkW120IrqForget(WK_W120_IRQ *e)
{
    ULONG i;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i)
        (void)WK_XCHG_PTR(&e->Seen[i], NULL);
    (void)WK_XCHG_PTR(&e->Interrupt, NULL);
}

/* A change of a record's state, under WkW120IrqLock: the generation is
 * counted first, so that a reader that sees the same generation and the
 * same state on both sides of its reading of the objects read them in one
 * state (WkW120IrqFind). */
static void WkW120IrqSetBusy(WK_W120_IRQ *e, LONG busy)
{
    (void)WK_ADD_FETCH(&e->Generation, 1);
    WK_STORE(&e->Busy, busy);
}

#ifdef WKW120_TEST_HOOKS
/* The host test's hook, called between a reader's reading of a record's
 * objects and its second reading of the state. */
void (*WkW120IrqFindHook)(void);
#endif

/* A record no call holds first, then one a connect holds, then one a
 * disconnect holds, wherever each stands in the table: once the system's
 * disconnect has freed an interrupt object, a new connect may be given its
 * address, and its service routine may enter it, before the disconnect
 * marks the old record free; the new connection's record must answer. */
static WK_W120_IRQ *WkW120IrqFind(PKINTERRUPT object)
{
    WK_W120_IRQ *e, *connecting = NULL, *disconnecting = NULL;
    WkW120IrqEnter();
    for (e = (WK_W120_IRQ *)WK_LOAD_PTR(&WkW120Irqs); e;
         e = (WK_W120_IRQ *)WK_LOAD_PTR(&e->Next)) {
        LONG generation, busy;
        int has;
        /* The state and the objects read as one: the generation and the
         * state the same before and after the objects, else read again. A
         * disconnect ending between the readings would otherwise pass off
         * its record, its objects read before it cleared them and its state
         * after, as one no call holds. */
        for (;;) {
            generation = WK_LOAD(&e->Generation);
            busy = WK_LOAD(&e->Busy);
            has = WkW120IrqHas(e, object);
#ifdef WKW120_TEST_HOOKS
            if (WkW120IrqFindHook) WkW120IrqFindHook();
#endif
            if (WK_LOAD(&e->Busy) == busy && WK_LOAD(&e->Generation) == generation)
                break;
        }
        if (has) {
            if (!busy) {
                WkW120IrqLeave();
                return e;
            }
            if (busy == WK_W120_CONNECTING) {
                if (!connecting) connecting = e;
            } else if (!disconnecting) {
                disconnecting = e;
            }
        }
    }
    WkW120IrqLeave();
    return connecting ? connecting : disconnecting;
}

static void WkW120IrqFreeDead(void)
{
    WK_W120_IRQ *list, *e;
    KIRQL old;
    LARGE_INTEGER delay;
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (e = WkW120Irqs; e; e = e->Next)
        if (WK_LOAD(&e->Busy) || (PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt)) {
            KfReleaseSpinLock(&WkW120IrqLock, old);
            return;
        }
    list = WkW120Irqs;
    (void)WK_XCHG_PTR(&WkW120Irqs, NULL);
    KfReleaseSpinLock(&WkW120IrqLock, old);
    /* No reader may run while the records are freed: wait for zero. */
    while (WK_LOAD(&WkW120IrqReaders) != 0) {
        delay.QuadPart = -10000;                /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    while (list) { e = list; list = e->Next; ExFreePool(e); (void)WK_ADD_FETCH(&WkW120IrqCount, -1); }
}

/* The service routine given to the system: the object it is called with
 * entered in the record before the driver's routine first runs with it. The
 * system may run the routine before its IoConnectInterrupt returns the
 * object (ReactOS 0.4.16, ntoskrnl/io/iomgr/irq.c, stores the object after
 * KeConnectInterrupt), and on a multiprocessor system with another
 * processor's object of the set; the routine may queue a DPC that takes the
 * interrupt's spin lock by the object it was called with, so the record must
 * answer that object by then. The object connect returns is kept apart, the
 * connection's identity for the disconnect. Each slot is taken by one
 * interlocked compare-exchange, so that two processors at the interrupt's
 * level may enter their objects at once. */
static BOOLEAN NTAPI WkW120Isr(PKINTERRUPT interrupt, PVOID context)
{
    WK_W120_IRQ *entry = (WK_W120_IRQ *)context;
    ULONG i;
    for (i = 0; i < WK_W120_IRQ_SEEN; ++i) {
        PKINTERRUPT seen = (PKINTERRUPT)WK_LOAD_PTR(&entry->Seen[i]);
        if (seen == interrupt)
            break;
        if (!seen) {
            seen = (PKINTERRUPT)WK_CMPXCHG(&entry->Seen[i], interrupt, NULL);
            if (!seen || seen == interrupt)
                break;
        }
    }
    return entry->Routine(interrupt, entry->Context);
}

static NTSTATUS NTAPI W120_IoConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine,
    PVOID context, PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize,
    KINTERRUPT_MODE mode, BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    WK_W120_IRQ *entry, *fresh;
    KIRQL old;
    NTSTATUS status;
    /* A free record no call holds, else a new one, held and linked before
     * the system's call so that no free can take it meanwhile. */
    fresh = ExAllocatePoolWithTag(NonPagedPool, sizeof(*fresh), WK_W120_TAG);
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (entry = WkW120Irqs; entry; entry = entry->Next)
        if (!WK_LOAD(&entry->Busy) && !WK_LOAD_PTR(&entry->Interrupt))
            break;
    if (entry)
        WkW120IrqSetBusy(entry, WK_W120_CONNECTING);
    else if (fresh) {
        entry = fresh;
        fresh = NULL;
        (void)memset(entry, 0, sizeof(*entry));
        WkW120IrqSetBusy(entry, WK_W120_CONNECTING);
        entry->Next = WkW120Irqs;
        (void)WK_XCHG_PTR(&WkW120Irqs, entry);
        (void)WK_ADD_FETCH(&WkW120IrqCount, 1);
    }
    KfReleaseSpinLock(&WkW120IrqLock, old);
    if (fresh) ExFreePool(fresh);
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    entry->OwnLock = 0;
    entry->SynchronizeIrql = synchronize;
    entry->Lock = lock ? lock : &entry->OwnLock;
    entry->Routine = routine;
    entry->Context = context;
    status = IoConnectInterrupt(object, (PKSERVICE_ROUTINE)WkW120Isr, entry, entry->Lock, vector, irql,
                                synchronize, mode, share, mask, floating);
    old = KfAcquireSpinLock(&WkW120IrqLock);
    /* On a failure the system has disconnected what it connected: the
     * record is free, whatever the service routine published meanwhile. */
    if (NT_SUCCESS(status))
        (void)WK_XCHG_PTR(&entry->Interrupt, *object);
    else
        WkW120IrqForget(entry);
    WkW120IrqSetBusy(entry, 0);
    KfReleaseSpinLock(&WkW120IrqLock, old);
    if (!NT_SUCCESS(status))
        WkW120IrqFreeDead();
    return status;
}

static VOID NTAPI W120_IoDisconnectInterrupt(PKINTERRUPT object)
{
    WK_W120_IRQ *e, *mine = NULL;
    KIRQL old;
    /* The record is held, not freed: it stays the system's interrupt
     * object's lock until the system's disconnect has returned. A record
     * another call holds is passed over. */
    old = KfAcquireSpinLock(&WkW120IrqLock);
    for (e = WkW120Irqs; e; e = e->Next)
        if (!WK_LOAD(&e->Busy) && (PKINTERRUPT)WK_LOAD_PTR(&e->Interrupt) == object) {
            WkW120IrqSetBusy(e, WK_W120_DISCONNECTING);
            mine = e;
            break;
        }
    KfReleaseSpinLock(&WkW120IrqLock, old);
    IoDisconnectInterrupt(object);
    if (mine) {
        /* The system's interrupt object is gone: the record is free. The
         * record itself is marked, not one found again by the object's
         * address, which a new connect may already have been given. */
        old = KfAcquireSpinLock(&WkW120IrqLock);
        WkW120IrqForget(mine);
        WkW120IrqSetBusy(mine, 0);
        KfReleaseSpinLock(&WkW120IrqLock, old);
    }
    WkW120IrqFreeDead();
}

static KIRQL NTAPI W120_KeAcquireInterruptSpinLock(PKINTERRUPT object)
{
    WK_W120_IRQ *entry = WkW120IrqFind(object);
    KIRQL old;
    if (!entry) return KeGetCurrentIrql();
    old = KfRaiseIrql(entry->SynchronizeIrql);
    KefAcquireSpinLockAtDpcLevel(entry->Lock);
    return old;
}

static VOID NTAPI W120_KeReleaseInterruptSpinLock(PKINTERRUPT object, KIRQL old)
{
    WK_W120_IRQ *entry = WkW120IrqFind(object);
    if (!entry) return;
    KefReleaseSpinLockFromDpcLevel(entry->Lock);
    KfLowerIrql(old);
}

/* 4.4: the packet start and device queue group, kernel/devqueue.c's forms,
 * with the start record in a table of the supplement's by device object,
 * entered at the bound IoCreateDevice and taken out at the bound
 * IoDeleteDevice. The bound IoCreateDevice fails, creating nothing, when
 * nonpaged pool gives no record, so that IoSetStartIoAttributes always has
 * the record to keep its attributes in: a record lost there would lose them
 * to a later start's fresh record, and StartIo would be entered again from
 * within IoStartNextPacket, the recursion the deferred attribute is asked
 * to stop. A device of the driver's not made by the bound IoCreateDevice
 * gets its record at its first use, as before. */
typedef struct DQ_START {
    struct DQ_START *Next;
    PDEVICE_OBJECT Device;
    KSPIN_LOCK StartIoLock;
    ULONG StartIoCount, StartIoKey;
    UCHAR StartIoFlags;
} DQ_START;
static DQ_START *WkW120Starts;
static KSPIN_LOCK WkW120StartsLock;

static void WkW120StartInsert(DQ_START **list, PDEVICE_OBJECT device, DQ_START *record)
{ record->Device = device; record->Next = *list; *list = record; }
static DQ_START *WkW120StartFind(DQ_START *list, PDEVICE_OBJECT device)
{ for (; list && list->Device != device; list = list->Next) ; return list; }

static DQ_START *dqExtra(PDEVICE_OBJECT device)
{
    DQ_START *p;
    KIRQL old;
    old = KfAcquireSpinLock(&WkW120StartsLock);
    p = WkW120StartFind(WkW120Starts, device);
    if (!p) {
        p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), WK_W120_TAG);
        if (p) { (void)memset(p, 0, sizeof(*p)); WkW120StartInsert(&WkW120Starts, device, p); }
    }
    KfReleaseSpinLock(&WkW120StartsLock, old);
    return p;
}
static KIRQL dqRaise(VOID) { return KfRaiseIrql(DISPATCH_LEVEL); }
static VOID dqLower(KIRQL old) { KfLowerIrql(old); }
static ULONG dqQueueLock(PKDEVICE_QUEUE q, BOOLEAN raise)
{
    KIRQL old = DISPATCH_LEVEL;
    if (raise) old = KfAcquireSpinLock(&q->Lock);
    else KefAcquireSpinLockAtDpcLevel(&q->Lock);
    return old;
}
static VOID dqQueueUnlock(PKDEVICE_QUEUE q, ULONG old, BOOLEAN raise)
{
    if (raise) KfReleaseSpinLock(&q->Lock, (KIRQL)old);
    else KefReleaseSpinLockFromDpcLevel(&q->Lock);
}
static ULONG dqStateLock(DQ_START *s) { return KfAcquireSpinLock(&s->StartIoLock); }
static VOID dqStateUnlock(DQ_START *s, ULONG old) { KfReleaseSpinLock(&s->StartIoLock, (KIRQL)old); }
static KIRQL dqCancelLock(VOID) { KIRQL old; IoAcquireCancelSpinLock(&old); return old; }
static VOID dqCancelUnlock(KIRQL old) { IoReleaseCancelSpinLock(old); }
static VOID dqNoRecord(VOID) { DbgPrint("WKW120: IoSetStartIoAttributes on a device without a start record\n"); }
#include "devqueue.c"

static NTSTATUS NTAPI W120_IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    DQ_START *p, **link, *stale = NULL;
    NTSTATUS status;
    KIRQL old;
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p), WK_W120_TAG);
    if (!p) return STATUS_INSUFFICIENT_RESOURCES;
    status = IoCreateDevice(driver, extension, name, type, characteristics, exclusive, device);
    if (!NT_SUCCESS(status)) {
        ExFreePool(p);
        return status;
    }
    (void)memset(p, 0, sizeof(*p));
    old = KfAcquireSpinLock(&WkW120StartsLock);
    /* A record left at this address by a device deleted without the bound
     * IoDeleteDevice is another device's: dropped. */
    for (link = &WkW120Starts; *link; link = &(*link)->Next)
        if ((*link)->Device == *device) { stale = *link; *link = stale->Next; break; }
    WkW120StartInsert(&WkW120Starts, *device, p);
    KfReleaseSpinLock(&WkW120StartsLock, old);
    if (stale) ExFreePool(stale);
    return status;
}

static VOID NTAPI W120_IoDeleteDevice(PDEVICE_OBJECT device)
{
    DQ_START **link, *p = NULL;
    KIRQL old;
    old = KfAcquireSpinLock(&WkW120StartsLock);
    for (link = &WkW120Starts; *link; link = &(*link)->Next)
        if ((*link)->Device == device) { p = *link; *link = p->Next; break; }
    KfReleaseSpinLock(&WkW120StartsLock, old);
    if (p) ExFreePool(p);
    IoDeleteDevice(device);
}

/* 4.4: the error log group. The supplement's own packets, copied to the
 * system's at the write, so that no field of the system's packet is touched. */
typedef struct { PVOID Object; UCHAR Size; } WK_W120_LOG_PACKET;

static PVOID NTAPI W120_IoAllocateErrorLogEntry(PVOID object, UCHAR size)
{
    WK_W120_LOG_PACKET *p;
    UCHAR i;
    if (!size || size < sizeof(IO_ERROR_LOG_PACKET) || size > ERROR_LOG_MAXIMUM_SIZE)
        return NULL;
    p = ExAllocatePoolWithTag(NonPagedPool, sizeof(*p) + size, WK_W120_TAG);
    if (!p) return NULL;
    for (i = 0; i < size; ++i) ((PUCHAR)(p + 1))[i] = 0;
    p->Object = object;
    p->Size = size;
    ObfReferenceObject(object);
    return p + 1;
}

static VOID NTAPI W120_IoFreeErrorLogEntry(PVOID packet)
{
    WK_W120_LOG_PACKET *p;
    if (!packet) return;
    p = (WK_W120_LOG_PACKET *)packet - 1;
    ObfDereferenceObject(p->Object);
    ExFreePool(p);
}

static VOID NTAPI W120_IoWriteErrorLogEntry(PVOID packet)
{
    WK_W120_LOG_PACKET *p = (WK_W120_LOG_PACKET *)packet - 1;
    PVOID system = IoAllocateErrorLogEntry(p->Object, p->Size);
    if (system) {
        UCHAR i;
        for (i = 0; i < p->Size; ++i) ((PUCHAR)system)[i] = ((PUCHAR)packet)[i];
        IoWriteErrorLogEntry(system);
    }
    W120_IoFreeErrorLogEntry(packet);
}

/* 4.4: the MDL group, MmAdvanceMdl partial. The span and frames move as the
 * driver host's span helper moves them (host/hpure.h), and the pages passed
 * stay locked for good: the system's MmUnlockPages, at the driver's unlock or
 * the I/O manager's at an IRP's completion, unlocks only what is left. No
 * record of the MDL as it was is kept, since the system frees an IRP's MDLs
 * without the supplement's names, so that no record's lifetime could be told
 * from the MDL; an MDL mapped to a system address is refused with
 * STATUS_NOT_SUPPORTED and left unchanged, since the system's unmap of a
 * moved mapping would release the wrong system addresses (record 0041,
 * section 4.4, as record 0042 has it on the 98 family). */
typedef struct {
    unsigned char *StartVa;
    unsigned long ByteOffset, ByteCount;
    unsigned char *MappedVa;
} WH_SPAN;

static __inline int WkW120SpanAdvance(WH_SPAN *s, PFN_NUMBER *frames, unsigned long bytes, int movesMapped)
{
    unsigned long offset, passed, count, pages, i;
    if (bytes > s->ByteCount) return 0;
    offset = s->ByteOffset + bytes;
    passed = offset >> 12;
    count = s->ByteCount - bytes;
    pages = count ? ((offset & 4095) + count + 4095) >> 12 : 0;
    for (i = 0; i < pages; ++i) frames[i] = frames[i + passed];
    s->StartVa += passed * 4096;
    s->ByteOffset = offset & 4095;
    s->ByteCount = count;
    if (movesMapped) s->MappedVa += bytes;
    return 1;
}

static NTSTATUS NTAPI W120_MmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    WH_SPAN s;
    if (bytes > mdl->ByteCount) return STATUS_INVALID_PARAMETER_2;
    if (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) return STATUS_NOT_SUPPORTED;
    s.StartVa = (unsigned char *)mdl->StartVa;
    s.ByteOffset = mdl->ByteOffset;
    s.ByteCount = mdl->ByteCount;
    s.MappedVa = (unsigned char *)mdl->MappedSystemVa;
    /* A nonpaged pool MDL's and a parent-mapped partial MDL's system address
     * is no mapping of this MDL's own: it moves with the span. */
    (void)WkW120SpanAdvance(&s, MmGetMdlPfnArray(mdl), bytes,
        (mdl->MdlFlags & (MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARENT_MAPPED_SYSTEM_VA)) != 0);
    mdl->StartVa = s.StartVa;
    mdl->ByteOffset = s.ByteOffset;
    mdl->ByteCount = s.ByteCount;
    mdl->MappedSystemVa = s.MappedVa;
    return STATUS_SUCCESS;
}

/* XP DDK ntddk.h:19843-19864. The running HAL owns the transaction
 * and its byte count, including a short or refused write. */
static ULONG NTAPI W120_HalSetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG length)
{
    return HalSetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

/* XP DDK inc/win_me/wdm.h:5562-5569,5636-5642,5793,6053-6059.
 * The native mutex owns its state and the native HAL owns IRQL. */
static LONG NTAPI W120_KeReadStateMutex(PRKMUTEX mutex)
{
    return mutex->Header.SignalState;
}

static KIRQL NTAPI W120_KeRaiseIrqlToDpcLevel(VOID)
{
    return KfRaiseIrql(DISPATCH_LEVEL);
}

static VOID NTAPI W120_KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old)
{
    *old = KfAcquireSpinLock(lock);
}

static VOID NTAPI W120_KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    KfReleaseSpinLock(lock, old);
}

static LONG FASTCALL W120_Exfi386InterlockedDecrementLong(PLONG value)
{
    return WkCcDecrementResult(value);
}

/* XP DDK ntddk.h:6844-6847. Addition wraps in 32 bits, and a retry
 * starts from the value that the failed compare-exchange observed. */
static LONG FASTCALL W120_InterlockedExchangeAdd(volatile LONG *value, LONG increment)
{
    LONG before = *value, observed;
    for (;;) {
        LONG updated = (LONG)((ULONG)before + (ULONG)increment);
        observed = WK_CMPXCHG(value, updated, before);
        if (observed == before) return observed;
        before = observed;
    }
}

/* XP DDK ZwOpenFile is the FILE_OPEN form of ZwCreateFile. NTKERN
 * owns the handles, object namespace, I/O status and allocation. */
static NTSTATUS NTAPI W120_ZwOpenFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, ULONG share, ULONG options)
{
    return ZwCreateFile(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN, options, NULL, 0);
}

/* The native terminal path owns crash dispatch and receives the four
 * zero parameters implied by the XP DDK's one-argument entry. */
static VOID NTAPI W120_KeBugCheck(ULONG code)
{
    KeBugCheckEx(code, 0, 0, 0, 0);
}

/* The forms of this file, by name, for the generated table's Form 1. */
static const WK_RTL_EXPORT WkW120Forms[] = {
    { "KeBugCheck", (PVOID)W120_KeBugCheck },
    { "ZwOpenFile", (PVOID)W120_ZwOpenFile },
    { "ExInitializeZone", (PVOID)wkExInitializeZone },
    { "ExExtendZone", (PVOID)wkExExtendZone },
    { "ExFreePoolWithTag", (PVOID)W120_ExFreePoolWithTag },
    { "ExIsProcessorFeaturePresent", (PVOID)W120_ExIsProcessorFeaturePresent },
    { "ExVerifySuite", (PVOID)W120_ExVerifySuite },
    { "HalSetBusData", (PVOID)W120_HalSetBusData },
    { "ExfInterlockedCompareExchange64", (PVOID)W120_ExfInterlockedCompareExchange64 },
    { "MmIsThisAnNtAsSystem", (PVOID)W120_MmIsThisAnNtAsSystem },
    { "VerSetConditionMask", (PVOID)W120_VerSetConditionMask },
    { "Exfi386InterlockedDecrementLong", (PVOID)W120_Exfi386InterlockedDecrementLong },
    { "InterlockedExchangeAdd", (PVOID)W120_InterlockedExchangeAdd },
    { "KeAcquireSpinLock", (PVOID)W120_KeAcquireSpinLock },
    { "KeRaiseIrqlToDpcLevel", (PVOID)W120_KeRaiseIrqlToDpcLevel },
    { "KeReadStateMutex", (PVOID)W120_KeReadStateMutex },
    { "KeReleaseSpinLock", (PVOID)W120_KeReleaseSpinLock },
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
    { "IoAllocateErrorLogEntry", (PVOID)W120_IoAllocateErrorLogEntry },
    { "IoConnectInterrupt", (PVOID)W120_IoConnectInterrupt },
    { "IoCreateDevice", (PVOID)W120_IoCreateDevice },
    { "IoDeleteDevice", (PVOID)W120_IoDeleteDevice },
    { "IoDisconnectInterrupt", (PVOID)W120_IoDisconnectInterrupt },
    { "IoFreeErrorLogEntry", (PVOID)W120_IoFreeErrorLogEntry },
    { "IoSetStartIoAttributes", (PVOID)ioSetStartIoAttributes },
    { "IoStartNextPacket", (PVOID)ioStartNextPacket },
    { "IoStartNextPacketByKey", (PVOID)ioStartNextPacketByKey },
    { "IoStartPacket", (PVOID)ioStartPacket },
    { "IoWriteErrorLogEntry", (PVOID)W120_IoWriteErrorLogEntry },
    { "KeAcquireInterruptSpinLock", (PVOID)W120_KeAcquireInterruptSpinLock },
    { "KeInitializeDeviceQueue", (PVOID)keInitializeDeviceQueue },
    { "KeInsertByKeyDeviceQueue", (PVOID)keInsertByKeyDeviceQueue },
    { "KeInsertDeviceQueue", (PVOID)keInsertDeviceQueue },
    { "KeReadStateEvent", (PVOID)W120_KeReadStateEvent },
    { "KeReleaseInterruptSpinLock", (PVOID)W120_KeReleaseInterruptSpinLock },
    { "KeReleaseSpinLockFromDpcLevel", (PVOID)W120_KeReleaseSpinLockFromDpcLevel },
    { "KeRemoveByKeyDeviceQueue", (PVOID)keRemoveByKeyDeviceQueue },
    { "KeRemoveByKeyDeviceQueueIfBusy", (PVOID)keRemoveByKeyDeviceQueueIfBusy },
    { "KeRemoveDeviceQueue", (PVOID)keRemoveDeviceQueue },
    { "KeRemoveEntryDeviceQueue", (PVOID)keRemoveEntryDeviceQueue },
    { "MmAdvanceMdl", (PVOID)W120_MmAdvanceMdl },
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

/* NTKERN owns the key and its handle. This bridge covers absolute machine
 * paths. A different root or borrowed handle must never reach ZwClose. */
static NTSTATUS W120RegistryKey(ULONG relative, PCWSTR path, BOOLEAN create)
{
    static const char machine[] = "\\registry\\machine\\";
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG chars;
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (relative != RTL_REGISTRY_ABSOLUTE) return STATUS_NOT_SUPPORTED;
    if (!path) return STATUS_INVALID_PARAMETER;
    for (chars = 0; machine[chars]; ++chars) {
        WCHAR c = path[chars];
        if (c >= 'A' && c <= 'Z') c = (WCHAR)(c + ('a' - 'A'));
        if (c != (WCHAR)machine[chars]) return STATUS_NOT_SUPPORTED;
    }
    if (!path[chars]) return STATUS_INVALID_PARAMETER;
    while (chars < 0x7fff && path[chars]) ++chars;
    if (chars == 0x7fff && path[chars]) return STATUS_NAME_TOO_LONG;
    name.Buffer = (PWSTR)path;
    name.Length = name.MaximumLength = (USHORT)(chars * sizeof(WCHAR));
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (create)
        status = ZwCreateKey(&key, KEY_WRITE, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL);
    else
        status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (!NT_SUCCESS(status)) return status;
    ZwClose(key);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI W120_RtlCheckRegistryKey(ULONG relative, PCWSTR path)
{
    return W120RegistryKey(relative, path, FALSE);
}

NTSTATUS NTAPI W120_RtlCreateRegistryKey(ULONG relative, PCWSTR path)
{
    return W120RegistryKey(relative, path, TRUE);
}

static PVOID WkW120LookupApprox(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120ApproxForms; e->Name; ++e)
        if (WkW120StrEq(e->Name, name))
            return e->Address;
    if (WkW120StrEq(name, "RtlCheckRegistryKey")) return (PVOID)W120_RtlCheckRegistryKey;
    if (WkW120StrEq(name, "RtlCreateRegistryKey")) return (PVOID)W120_RtlCreateRegistryKey;
    return WkRtlXpApproximateLookup(name, TRUE);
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
    if (WkW120StrEq(e->Name, "RtlHashUnicodeString"))
        return (PVOID)W120_RtlHashUnicodeString;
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

    WkW120UpcaseUnicodeChar = NULL;
    if (systemLookup) {
        static const WCHAR upcase[] = { 'R','t','l','U','p','c','a','s','e','U','n','i','c','o','d','e','C','h','a','r',0 };
        UNICODE_STRING name;
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))systemLookup;
        RtlInitUnicodeString(&name, upcase);
        WkW120UpcaseUnicodeChar = (WK_W120_UPCASE)system(&name);
        if (!WkW120UpcaseUnicodeChar) {
            WkW120InitStatus = STATUS_UNSUCCESSFUL;
            (void)WK_XCHG(&WkW120State, WK_W120_DONE);
            return WkW120InitStatus;
        }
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
    WkW120AvsMapAddress = NULL;
    WkW120AvsAccessCheckAddress = NULL;
    WkW120PsGetVersion = NULL;
    if (systemLookup) {
        static const WCHAR psVersion[] = { 'P','s','G','e','t','V','e','r','s','i','o','n',0 };
        UNICODE_STRING name;
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))systemLookup;
        RtlInitUnicodeString(&name, psVersion);
        WkW120PsGetVersion = (WK_XP_PS_VERSION)system(&name);
        WkW120InitAvsRoutines(systemLookup);
        WkW120ReadProductSuite();
    }
#ifdef WK_AVS_QEMU_MAP98
    /* Qualification only: record 0050 keeps private 98-family user
     * capture off until the failure behavior of this mapper is read. */
    else WkW120AvsMapAddress = (PVOID)W120_MmMapLockedPagesSpecifyCache;
#endif
    WkW120OptInitialize((BOOLEAN)(systemLookup == NULL), options);
    WkW120Opted = options & 1;
    KeInitializeSpinLock(&WkW120SlistLock);
    KeInitializeSpinLock(&W120InterruptSyncTableLock);
    KeInitializeSpinLock(&W120InterruptSyncCallLock);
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
