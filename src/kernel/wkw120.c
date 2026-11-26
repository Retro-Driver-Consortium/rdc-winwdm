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
 * (record 0039, sections 3.5 and 3.6).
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
#include "wkcc.h"

/* The tag of the pool this image takes. */
#define WK_W120_TAG 0x6b4b7731UL

/* The generated table and the array the thunks jump through. */
typedef struct { const char *Name; ULONG Form; ULONG In2000; } WK_W120_TABENT;
extern const WK_W120_TABENT WkW120Table[];
extern const ULONG WkW120Count;
extern PVOID W120Target[];

/* The import table over the common set (build/W120/wkw120imp.asm). */
typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
extern const WK_W120_IMPORT WkW120Imports[];

/* The names the VxD registered (record 0042, section 4.9). */
typedef struct { const char *Module; const char *Name; PVOID Address; } WK_W120_REGISTERED;

/* The remove-lock names of kernel/remove_lock.c, its forms as they stand. */
VOID NTAPI WkIoInitializeRemoveLockEx(PIO_REMOVE_LOCK lock, ULONG poolTag,
    ULONG maxMinutes, ULONG highWatermark, ULONG size);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag,
    PCSTR file, ULONG line, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);

/* The build's freestanding memset (kernel/memory.c). */
void *WK_CDECL memset(void *destination, int value, SIZE_T count);

/* ------------------------------------------------------------------ */
/* The private state                                                  */
/* ------------------------------------------------------------------ */

#define WK_W120_NOT_BEGUN 0
#define WK_W120_RUNNING   1
#define WK_W120_DONE      2

/* The state, the kept status and the CX8 bit are not static: the host test
 * drives them to exercise the three initialization states and the fallback. */
volatile LONG WkW120State;
volatile NTSTATUS WkW120InitStatus;
volatile LONG WkW120Cx8;                /* 1: the processor has CMPXCHG8B */
static PVOID WkW120SystemLookup;        /* the 2000 stub's MmGetSystemRoutineAddress */
static ULONG WkW120Options;             /* WkW120SetOptions's value, kept only */
static const WK_W120_REGISTERED *WkW120Registered;
static ULONG WkW120RegisteredCount;
static ULONG WkW120Suites;              /* the 2000 ProductSuite bits */
static KSPIN_LOCK WkW120SvcLock;        /* wdmsvc.c's spin lock */
static FAST_MUTEX WkW120SdMutex;        /* wdmsd.c's fast mutex */

/* The S-list header's packed first word (design record 0041, section 4.1):
 * the Next pointer in bits 0-31, the depth in bits 32-47, the sequence in
 * bits 48-63, as the x86 lock-free SLIST_HEADER packs them. */
typedef union _WKW120_SLIST {
    WK_U64 Word;
    struct { ULONG Next; USHORT Depth; USHORT Sequence; } x;
} WKW120_SLIST;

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

#if defined(_MSC_VER)
extern PSLIST_ENTRY NTAPI WkW120SlistPop(PSLIST_HEADER head);
extern PSLIST_ENTRY NTAPI WkW120SlistPush(PSLIST_HEADER head, PSLIST_ENTRY entry);
#elif defined(__GNUC__)
static WK_U64 WkW120Cmpxchg8b(volatile WK_U64 *target, WK_U64 exchange, WK_U64 comparand)
{
    return (WK_U64)__sync_val_compare_and_swap(target, comparand, exchange);
}
static PSLIST_ENTRY WkW120SlistPop(PSLIST_HEADER head)
{
    WKW120_SLIST *h = (WKW120_SLIST *)head;
    for (;;) {
        WK_U64 word = h->Word;
        WKW120_SLIST first, next;
        first.Word = word;
        if (!first.x.Next)
            return NULL;
        next.x.Next = *(ULONG *)(ULONG_PTR)first.x.Next;
        next.x.Depth = (USHORT)(first.x.Depth - 1);
        next.x.Sequence = (USHORT)(first.x.Sequence + 1);
        if (WkW120Cmpxchg8b(&h->Word, next.Word, word) == word)
            return (PSLIST_ENTRY)(ULONG_PTR)first.x.Next;
    }
}
static PSLIST_ENTRY WkW120SlistPush(PSLIST_HEADER head, PSLIST_ENTRY entry)
{
    WKW120_SLIST *h = (WKW120_SLIST *)head;
    for (;;) {
        WK_U64 word = h->Word;
        WKW120_SLIST first, next;
        first.Word = word;
        *(ULONG *)entry = first.x.Next;
        next.x.Next = (ULONG)(ULONG_PTR)entry;
        next.x.Depth = (USHORT)(first.x.Depth + 1);
        next.x.Sequence = (USHORT)(first.x.Sequence + 1);
        if (WkW120Cmpxchg8b(&h->Word, next.Word, word) == word)
            return (PSLIST_ENTRY)(ULONG_PTR)first.x.Next;
    }
}
#else
static PSLIST_ENTRY WkW120SlistPop(PSLIST_HEADER head) { (void)head; return NULL; }
static PSLIST_ENTRY WkW120SlistPush(PSLIST_HEADER head, PSLIST_ENTRY entry)
{ (void)head; (void)entry; return NULL; }
#endif

static PSLIST_ENTRY WkW120SlistPopMasked(PSLIST_HEADER head)
{
    WKW120_SLIST *h = (WKW120_SLIST *)head;
    ULONG f = WkW120Disable();
    PSLIST_ENTRY first = (PSLIST_ENTRY)(ULONG_PTR)h->x.Next;
    if (first) {
        h->x.Next = *(ULONG *)first;
        --h->x.Depth;
        ++h->x.Sequence;
    }
    WkW120Restore(f);
    return first;
}

static PSLIST_ENTRY WkW120SlistPushMasked(PSLIST_HEADER head, PSLIST_ENTRY entry)
{
    WKW120_SLIST *h = (WKW120_SLIST *)head;
    ULONG f = WkW120Disable();
    PSLIST_ENTRY first = (PSLIST_ENTRY)(ULONG_PTR)h->x.Next;
    *(ULONG *)entry = (ULONG)(ULONG_PTR)first;
    h->x.Next = (ULONG)(ULONG_PTR)entry;
    ++h->x.Depth;
    ++h->x.Sequence;
    WkW120Restore(f);
    return first;
}

/* The processor's CMPXCHG8B bit, once, by CPUID leaf 1 (EDX bit 8). */
static void WkW120DetectCx8(void)
{
#if defined(_MSC_VER)
    ULONG features = 0;
    __asm {
        mov     eax, 1
        cpuid
        mov     features, edx
    }
    WK_STORE(&WkW120Cx8, (features >> 8) & 1);
#elif defined(__GNUC__) && defined(__i386__)
    ULONG a = 1, b = 0, c = 0, d = 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(a));
    WK_STORE(&WkW120Cx8, (d >> 8) & 1);
#else
    WK_STORE(&WkW120Cx8, 0);
#endif
}

/* ------------------------------------------------------------------ */
/* The forms of design record 0041, section 4 (each W120_<Name>)      */
/* ------------------------------------------------------------------ */

/* 4.1: the tag is not checked, as no free build checks it. */
static VOID NTAPI W120_ExFreePoolWithTag(PVOID block, ULONG tag)
{
    (void)tag;
    ExFreePool(block);
}

/* 4.7: on the 98 family no product suite, FALSE; on 2000 the ProductSuite
 * bits read at initialization. */
static BOOLEAN NTAPI W120_ExVerifySuite(ULONG suite)
{
    return (WkW120Suites & suite) != 0;
}

/* 4.1: lock-free over the kit's SLIST_HEADER by CMPXCHG8B; a processor
 * without the instruction is served with interrupts masked, one processor. */
static PSLIST_ENTRY NTAPI W120_InterlockedPopEntrySList(PSLIST_HEADER head)
{
    if (WK_LOAD(&WkW120Cx8))
        return WkW120SlistPop(head);
    return WkW120SlistPopMasked(head);
}

static PSLIST_ENTRY NTAPI W120_InterlockedPushEntrySList(PSLIST_HEADER head, PSLIST_ENTRY entry)
{
    if (WK_LOAD(&WkW120Cx8))
        return WkW120SlistPush(head, entry);
    return WkW120SlistPushMasked(head, entry);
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
    work->Routine(work->Device, work->Context);
    ObfDereferenceObject(work->Device);      /* the reference taken by the queue */
}

static PIO_WORKITEM NTAPI W120_IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    WK_W120_WORK *work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*work), WK_W120_TAG);
    if (!work)
        return NULL;
    work->Item.WorkerRoutine = WkW120Work;
    work->Item.Parameter = work;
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

static NTSTATUS NTAPI W120_IoForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT event;
    NTSTATUS status;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, WkW120ForwardCompletion, &event, TRUE, TRUE, TRUE);
    status = IofCallDriver(device, irp);
    if (status == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return status;
}

/* 4.1: a context holding the device object referenced until the routine
 * returns. */
typedef struct {
    PIO_COMPLETION_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device;
} WK_W120_COMPLETION;

static NTSTATUS WkW120Completion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_W120_COMPLETION *completion = context;
    NTSTATUS status = completion->Routine(device, irp, completion->Context);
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
    ObfReferenceObject(device);
    IoSetCompletionRoutine(irp, WkW120Completion, completion, success, error, cancel);
    return STATUS_SUCCESS;
}

/* 4.1: the system's synchronous report made on a work item, then the
 * callback. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    PDEVICE_OBJECT Device;
    PVOID Structure;
    PDEVICE_CHANGE_COMPLETE_CALLBACK Callback;
    PVOID Context;
    NTSTATUS Status;
} WK_W120_REPORT;

static void WkW120Report(PVOID parameter)
{
    WK_W120_REPORT *report = parameter;
    report->Status = IoReportTargetDeviceChange(report->Device, report->Structure);
    report->Callback(report->Device, report->Context, report->Status);
    ObfDereferenceObject(report->Device);
    ExFreePool(report);
}

static NTSTATUS NTAPI W120_IoReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT device,
    PVOID structure, PDEVICE_CHANGE_COMPLETE_CALLBACK callback, PVOID context)
{
    WK_W120_REPORT *report = ExAllocatePoolWithTag(NonPagedPool, sizeof(*report), WK_W120_TAG);
    if (!report)
        return STATUS_INSUFFICIENT_RESOURCES;
    report->Item.WorkerRoutine = WkW120Report;
    report->Item.Parameter = report;
    report->Device = device;
    report->Structure = structure;
    report->Callback = callback;
    report->Context = context;
    report->Status = STATUS_UNSUCCESSFUL;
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
    (void)memset(destination, fill, length);
}

/* 4.2: IoInitializeIrp keeping AllocationFlags, as kernel/irp.c does. */
static VOID NTAPI W120_IoReuseIrp(PIRP irp, NTSTATUS status)
{
    UCHAR allocationFlags = irp->AllocationFlags;
    IoInitializeIrp(irp, irp->Size, irp->StackCount);
    irp->AllocationFlags = allocationFlags;
    irp->IoStatus.Status = status;
}

/* 4.2: ZwCreateEvent with OBJ_OPENIF, ObReferenceObjectByHandle for
 * ExEventObjectType, ZwClose. */
static NTSTATUS WkW120CreateEvent(PUNICODE_STRING name, PRKEVENT event, BOOLEAN notification)
{
    OBJECT_ATTRIBUTES attributes;
    HANDLE handle;
    NTSTATUS status;
    InitializeObjectAttributes(&attributes, name, OBJ_CASE_INSENSITIVE | OBJ_OPENIF, NULL, NULL);
    status = ZwCreateEvent(&handle, EVENT_ALL_ACCESS, &attributes,
        notification ? NotificationEvent : SynchronizationEvent, FALSE);
    if (!NT_SUCCESS(status))
        return status;
    status = ObReferenceObjectByHandle(handle, EVENT_ALL_ACCESS, ExEventObjectType,
        KernelMode, (PVOID *)event, NULL);
    ZwClose(handle);
    return status;
}

static NTSTATUS NTAPI W120_IoCreateNotificationEvent(PUNICODE_STRING name, PRKEVENT event)
{
    return WkW120CreateEvent(name, event, TRUE);
}

static NTSTATUS NTAPI W120_IoCreateSynchronizationEvent(PUNICODE_STRING name, PRKEVENT event)
{
    return WkW120CreateEvent(name, event, FALSE);
}

/* 4.7: MmCached by MmMapLockedPages with MDL_MAPPING_CAN_FAIL set around the
 * call only where the caller's flags lack it, cleared after it only then,
 * every other flag the mapper changed kept; another cache type NULL. */
static PVOID NTAPI W120_MmMapLockedPagesSpecifyCache(PMDL mdl, PVOID address,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG access)
{
    BOOLEAN setBit;
    PVOID mapped;
    (void)address;
    (void)base;
    (void)access;
    if (cache != MmCached)
        return NULL;
    setBit = (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL) == 0;
    if (setBit)
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    mapped = MmMapLockedPages(mdl, KernelMode);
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
    while (taken < want && WkPageRangesNext(&ranges)) {
        while (taken < want) {
            PVOID page = MmAllocateContiguousMemory(PAGE_SIZE, ranges.High);
            ULONG frame;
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
    ULONG i;
    for (i = 0; i < WkW120RegisteredCount; ++i)
        if (WkW120NameIs(name, WkW120Registered[i].Name))
            return WkW120Registered[i].Address;
    return NULL;
}

static PVOID WkW120LookupOwn2000(PCUNICODE_STRING name)
{
    ULONG i;
    for (i = 0; i < WkW120Count; ++i)
        if (WkW120Table[i].In2000 && WkW120NameIs(name, WkW120Table[i].Name))
            return W120Target[i];
    return NULL;
}

static PVOID NTAPI W120_MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    if (!WkW120SystemLookup) {
        PVOID found = WkW120LookupCommon(name);
        if (!found)
            found = WkW120LookupRegistered(name);
        return found;
    } else {
        PVOID (NTAPI *system)(PUNICODE_STRING) = (PVOID (NTAPI *)(PUNICODE_STRING))WkW120SystemLookup;
        PVOID found = system(name);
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

/* The system's answer, on both families; the option of record 0042 is a
 * later step. */
static BOOLEAN NTAPI W120_IoIsWdmVersionAvailable(USHORT major, USHORT minor)
{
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

/* ------------------------------------------------------------------ */
/* The 2000 ProductSuite strings mapped to SUITE_TYPE bits             */
/* ------------------------------------------------------------------ */

typedef struct { const WCHAR *Text; ULONG Bit; } WK_W120_SUITE;

static const WK_W120_SUITE WkW120SuiteMap[] = {
    { L"Small Business", 0x0001 },
    { L"Enterprise", 0x0002 },
    { L"BackOffice", 0x0004 },
    { L"Communication Server", 0x0008 },
    { L"Terminal Server", 0x0010 },
    { L"Small Business(Restricted)", 0x0020 },
    { L"EmbeddedNT", 0x0040 },
    { L"DataCenter", 0x0080 },
    { L"Personal", 0x0200 },
    { L"Blade", 0x0400 },
    { L"Storage Server", 0x2000 },
    { L"Compute Server", 0x4000 },
    { L"WH Server", 0x8000 },
    { 0, 0 }
};

static ULONG WkW120SuiteBit(PWSTR text)
{
    const WK_W120_SUITE *s;
    for (s = WkW120SuiteMap; s->Text; ++s) {
        ULONG i;
        for (i = 0; text[i] && text[i] == s->Text[i]; ++i) ;
        if (!text[i] && !s->Text[i])
            return s->Bit;
    }
    return 0;
}

static void WkW120ReadProductSuite(void)
{
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING path, value;
    HANDLE key;
    NTSTATUS status;
    UCHAR buffer[16 + 512];
    KEY_VALUE_PARTIAL_INFORMATION *info = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    ULONG bytes = sizeof(buffer);
    PWSTR p, end;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\ProductOptions");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_READ, &attributes);
    if (!NT_SUCCESS(status))
        return;
    RtlInitUnicodeString(&value, L"ProductSuite");
    status = ZwQueryValueKey(key, &value, KeyValuePartialInformation, info, bytes, &bytes);
    ZwClose(key);
    if (!NT_SUCCESS(status))
        return;
    WkW120Suites = 0;
    p = (PWSTR)info->Data;
    end = p + info->DataLength / sizeof(WCHAR);
    while (p < end && *p) {
        WkW120Suites |= WkW120SuiteBit(p);
        while (p < end && *p) ++p;
        ++p;
    }
}

/* ------------------------------------------------------------------ */
/* The private interfaces (design record 0042, section 4.9)            */
/* ------------------------------------------------------------------ */

VOID NTAPI WkW120SetSystemLookup(PVOID routine)
{
    if (WK_LOAD(&WkW120State) == WK_W120_NOT_BEGUN)
        WkW120SystemLookup = routine;
}

VOID NTAPI WkW120SetOptions(ULONG options)
{
    if (WK_LOAD(&WkW120State) == WK_W120_NOT_BEGUN)
        WkW120Options = options;
}

VOID NTAPI WkW120SetRegistered(const WK_W120_REGISTERED *names, ULONG count)
{
    if (WK_LOAD(&WkW120State) == WK_W120_NOT_BEGUN) {
        WkW120Registered = names;
        WkW120RegisteredCount = count;
    }
}

/* Serialized and idempotent: the first caller runs, a caller seeing RUNNING
 * waits for the first's status, a later call returns the kept status, a
 * failure is never retried (record 0039, section 3.5). */
NTSTATUS NTAPI WkW120Initialize(void)
{
    NTSTATUS status;
    LARGE_INTEGER delay;
    for (;;) {
        LONG state = WK_LOAD(&WkW120State);
        if (state == WK_W120_NOT_BEGUN) {
            LONG before = WK_CMPXCHG(&WkW120State, WK_W120_RUNNING, WK_W120_NOT_BEGUN);
            if (before == WK_W120_NOT_BEGUN)
                break;
            continue;
        }
        if (state == WK_W120_DONE)
            return WkW120InitStatus;
        /* RUNNING: wait on one processor by yielding. */
        delay.QuadPart = -10000;                    /* 1 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }

    status = STATUS_UNSUCCESSFUL;
    WkW120DetectCx8();
    if (WkW120SystemLookup)
        WkW120ReadProductSuite();
    {
        ULONG i;
        for (i = 0; i < WkW120Count; ++i) {
            PVOID address = WkW120Table[i].Form ? WkW120LookupForm(WkW120Table[i].Name)
                                                : WkW120LookupTable(WkW120Table[i].Name);
            if (!address) {
                WkW120InitStatus = status;
                WK_STORE(&WkW120State, WK_W120_DONE);
                return status;
            }
        }
        for (i = 0; i < WkW120Count; ++i)
            W120Target[i] = WkW120Table[i].Form ? WkW120LookupForm(WkW120Table[i].Name)
                                                : WkW120LookupTable(WkW120Table[i].Name);
    }
    status = STATUS_SUCCESS;
    WkW120InitStatus = status;
    WK_STORE(&WkW120State, WK_W120_DONE);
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
