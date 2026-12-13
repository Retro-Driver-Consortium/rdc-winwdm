/* Guest probe for the KS object rules (object bag references, automation
 * table merge, instantiated-pin enumeration, nonrecursive device control,
 * stream pointer clone, IRP and status rules), linked into WKKSK1.SYS.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "../kernel/nt_legacy.h"
#include <ks.h>
#include "../kernel/ks_avstream.h"
#include "avstream_k1.h"

/* Not in every kit ks.h. */
VOID NTAPI KsCompletePendingRequest(PIRP irp);

#define K1_TAG 0x314b734bUL /* 'KsK1' */
#define K1_CONTEXT 0x10000UL /* 64 KiB, above the old 4 KiB ceiling */
#define K1_CLONES 200 /* above the old 128-clone ceiling */
#define K1_WAIT_MS 300
#define K1_LONG_MS 10000

static volatile LONG k1Freed;
static volatile LONG k1LivePins;
static volatile LONG k1StreamRead;

static VOID k1(const char *name, BOOLEAN pass, NTSTATUS status, ULONG value)
{
    DbgPrint("WKKSK1: %s: status=%08lx value=%lu %s\n", name, (ULONG)status, value, pass ? "PASS" : "FAIL");
}

static LARGE_INTEGER k1Ms(ULONG ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)(ms * 10000UL); /* ULONG multiply: no _allmul import */
    return t;
}

static BOOLEAN k1Signalled(PKEVENT event, ULONG ms)
{
    LARGE_INTEGER t = k1Ms(ms);
    return KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &t) == STATUS_SUCCESS;
}

/* PFNKSFREE is cdecl in the XP DDK. */
static VOID __cdecl k1Free(PVOID data)
{
    ++k1Freed;
    ExFreePool(data);
}

/* KsAddItemToObjectBag: the same item added twice holds two references;
 * the first removal must not free it. The old code stored it once. */
static VOID k1Bag(PKSDEVICE device)
{
    PVOID item = ExAllocatePoolWithTag(NonPagedPool, 16, K1_TAG);
    NTSTATUS first, second;
    ULONG left;
    LONG freed;
    if (!item) {
        k1("KsAddItemToObjectBag same item twice", FALSE, STATUS_INSUFFICIENT_RESOURCES, 0);
        return;
    }
    k1Freed = 0;
    first = KsAddItemToObjectBag(device->Bag, item, k1Free);
    if (!NT_SUCCESS(first)) {
        ExFreePool(item);
        k1("KsAddItemToObjectBag same item twice", FALSE, first, 0);
        return;
    }
    second = KsAddItemToObjectBag(device->Bag, item, k1Free);
    k1("KsAddItemToObjectBag same item twice", (BOOLEAN)NT_SUCCESS(second), second, 0);
    left = KsRemoveItemFromObjectBag(device->Bag, item, TRUE);
    freed = k1Freed;
    k1("KsRemoveItemFromObjectBag first of two references keeps the item", (BOOLEAN)(freed == 0),
       STATUS_SUCCESS, left);
    if (freed) return;
    left = KsRemoveItemFromObjectBag(device->Bag, item, TRUE);
    k1("KsRemoveItemFromObjectBag last reference frees the item", (BOOLEAN)(k1Freed == 1), STATUS_SUCCESS, left);
}

static const GUID k1SetA = {0x7a1d0b01, 0x4b31, 0x4f6e, {0x9a, 0x10, 0x52, 0x44, 0x43, 0x4b, 0x31, 0x41}};
static const GUID k1SetB = {0x7a1d0b02, 0x4b31, 0x4f6e, {0x9a, 0x10, 0x52, 0x44, 0x43, 0x4b, 0x31, 0x42}};
static const GUID k1SetC = {0x7a1d0b03, 0x4b31, 0x4f6e, {0x9a, 0x10, 0x52, 0x44, 0x43, 0x4b, 0x31, 0x43}};
static KSPROPERTY_ITEM k1Items[3];
static KSPROPERTY_SET k1Sets[3];
static KSAUTOMATION_TABLE k1Tables[3];

static VOID k1Table(ULONG i, const GUID *set)
{
    k1Items[i].PropertyId = i + 1;
    k1Items[i].MinProperty = sizeof(KSPROPERTY);
    k1Sets[i].Set = set;
    k1Sets[i].PropertiesCount = 1;
    k1Sets[i].PropertyItem = &k1Items[i];
    k1Tables[i].PropertySetsCount = 1;
    k1Tables[i].PropertyItemSize = sizeof(KSPROPERTY_ITEM);
    k1Tables[i].PropertySets = &k1Sets[i];
}

static BOOLEAN k1SameGuid(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a, *y = (const UCHAR *)b;
    ULONG i;
    if (!a || !b) return FALSE;
    for (i = 0; i < sizeof(GUID); ++i)
        if (x[i] != y[i]) return FALSE;
    return TRUE;
}

static BOOLEAN k1HasSet(const KSAUTOMATION_TABLE *table, const GUID *set)
{
    ULONG i;
    for (i = 0; i < table->PropertySetsCount; ++i)
        if (k1SameGuid(table->PropertySets[i].Set, set)) return TRUE;
    return FALSE;
}

/* KsMergeAutomationTables: both inputs NULL succeeds and leaves the result
 * alone (the old code built an empty table); a merged input that sits in
 * the bag is removed from it once the new table is bagged. */
static VOID k1Merge(PKSDEVICE device)
{
    static KSAUTOMATION_TABLE sentinel;
    PKSAUTOMATION_TABLE result = &sentinel, first = NULL, second = NULL;
    NTSTATUS status;
    ULONG left;
    k1Table(0, &k1SetA);
    k1Table(1, &k1SetB);
    k1Table(2, &k1SetC);
    status = KsMergeAutomationTables(&result, NULL, NULL, device->Bag);
    k1("KsMergeAutomationTables both NULL succeeds unchanged",
       (BOOLEAN)(status == STATUS_SUCCESS && result == &sentinel), status, 0);
    status = KsMergeAutomationTables(&first, &k1Tables[0], &k1Tables[1], device->Bag);
    k1("KsMergeAutomationTables two tables into a bag",
       (BOOLEAN)(NT_SUCCESS(status) && first && first->PropertySetsCount == 2),
       status, first ? first->PropertySetsCount : 0);
    if (!NT_SUCCESS(status) || !first) return;
    status = KsMergeAutomationTables(&second, first, &k1Tables[2], device->Bag);
    k1("KsMergeAutomationTables bagged result with a third table",
       (BOOLEAN)(NT_SUCCESS(status) && second && second->PropertySetsCount == 3),
       status, second ? second->PropertySetsCount : 0);
    if (!NT_SUCCESS(status) || !second) {
        KsRemoveItemFromObjectBag(device->Bag, first, TRUE);
        return;
    }
    /* first was freed with its bag entry: only its address is compared. */
    left = KsRemoveItemFromObjectBag(device->Bag, first, FALSE);
    k1("KsMergeAutomationTables removes the bagged input after merging", (BOOLEAN)(left == 0),
       STATUS_SUCCESS, left);
    k1("KsMergeAutomationTables merged sets keep their GUIDs",
       (BOOLEAN)(k1HasSet(second, &k1SetA) && k1HasSet(second, &k1SetB) && k1HasSet(second, &k1SetC)),
       STATUS_SUCCESS, second->PropertySetsCount);
    KsRemoveItemFromObjectBag(device->Bag, second, TRUE);
}

typedef struct {
    PKSDEVICE Device;
    KEVENT First, Second, Done;
    volatile LONG MainReleased;
    WORK_QUEUE_ITEM Work;
} K1_HOLD;

/* Takes the device control twice on one thread. A recursive mutex lets the
 * second acquire through at once; a nonrecursive one blocks it until the
 * probe releases the first hold for it. Runs as a critical work item while
 * the probe runs as a delayed one: two different system threads, and no
 * thread creation from the start path. */
static VOID NTAPI k1Holder(PVOID context)
{
    K1_HOLD *hold = context;
    KsAcquireDevice(hold->Device);
    KeSetEvent(&hold->First, IO_NO_INCREMENT, FALSE);
    KsAcquireDevice(hold->Device);
    KeSetEvent(&hold->Second, IO_NO_INCREMENT, FALSE);
    if (!hold->MainReleased) KsReleaseDevice(hold->Device);
    KsReleaseDevice(hold->Device);
    KeSetEvent(&hold->Done, IO_NO_INCREMENT, FALSE);
}

static VOID k1Control(PKSDEVICE device)
{
    static K1_HOLD hold;
    BOOLEAN first, early, second, done;
    hold.Device = device;
    hold.MainReleased = 0;
    KeInitializeEvent(&hold.First, NotificationEvent, FALSE);
    KeInitializeEvent(&hold.Second, NotificationEvent, FALSE);
    KeInitializeEvent(&hold.Done, NotificationEvent, FALSE);
    ExInitializeWorkItem(&hold.Work, k1Holder, &hold);
    ExQueueWorkItem(&hold.Work, CriticalWorkQueue);
    first = k1Signalled(&hold.First, K1_LONG_MS);
    early = first && k1Signalled(&hold.Second, K1_WAIT_MS);
    if (first && !early) {
        /* The holder thread is blocked in its second acquire. */
        hold.MainReleased = 1;
        KsReleaseDevice(device);
    }
    second = k1Signalled(&hold.Second, K1_LONG_MS);
    done = k1Signalled(&hold.Done, K1_LONG_MS);
    k1("KsAcquireDevice nonrecursive", (BOOLEAN)(first && !early && second && done), STATUS_SUCCESS,
       (ULONG)first | (ULONG)early << 1 | (ULONG)second << 2 | (ULONG)done << 3);
    if (!done) return;
    KsAcquireDevice(device);
    KsReleaseDevice(device);
    k1("KsReleaseDevice leaves the device control free", TRUE, STATUS_SUCCESS, 0);
}

/* KsFreeObjectCreateItemsByContext (XP SP3 ks.sys 0x23df5,
 * 0x10a99). Three extra factories A, B, C; the stored create-item context
 * is the factory. */
const KSFILTER_DESCRIPTOR *WkK1FilterDescriptor;
static ULONG k1Marker;

static BOOLEAN k1Listed(PKSDEVICE device, PKSFILTERFACTORY factory)
{
    PVOID f;
    for (f = KsGetFirstChild(device); f; f = KsGetNextSibling(f))
        if (f == (PVOID)factory) return TRUE;
    return FALSE;
}

static VOID k1FreeByContext(PKSDEVICE device)
{
    static WCHAR names[3][4] = {L"k1a", L"k1b", L"k1c"};
    PKSFILTERFACTORY made[3];
    NTSTATUS status = STATUS_SUCCESS;
    ULONG i;
    BOOLEAN listed;
    /* XP: the header is the first pointer of the FDO extension */
    KSDEVICE_HEADER header = *(KSDEVICE_HEADER *)device->FunctionalDeviceObject->DeviceExtension;
    for (i = 0; i < 3; ++i) {
        made[i] = NULL;
        if (NT_SUCCESS(status))
            status = KsCreateFilterFactory(device->FunctionalDeviceObject, WkK1FilterDescriptor, names[i],
                                           NULL, 0, NULL, NULL, &made[i]);
    }
    k1("KsCreateFilterFactory three extra factories", (BOOLEAN)(NT_SUCCESS(status) && made[2]), status, 0);
    if (!NT_SUCCESS(status) || !made[2]) return;
    status = KsFreeObjectCreateItemsByContext(header, made[1]);
    listed = k1Listed(device, made[1]);
    k1("KsFreeObjectCreateItemsByContext frees the factory whose context matches",
       (BOOLEAN)(status == STATUS_SUCCESS && !listed && k1Listed(device, made[0]) && k1Listed(device, made[2])),
       status, listed);
    status = KsFreeObjectCreateItemsByContext(header, made[1]);
    k1("KsFreeObjectCreateItemsByContext nothing left STATUS_OBJECT_NAME_NOT_FOUND",
       (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND), status, 0);
    status = KsFreeObjectCreateItemsByContext(header, &k1Marker);
    k1("KsFreeObjectCreateItemsByContext unmatched context STATUS_OBJECT_NAME_NOT_FOUND",
       (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND && k1Listed(device, made[0])), status, 0);
    status = KsFreeObjectCreateItemsByContext(header, made[0]);
    if (NT_SUCCESS(status)) status = KsFreeObjectCreateItemsByContext(header, made[2]);
    k1("KsFreeObjectCreateItemsByContext frees the other two", (BOOLEAN)(status == STATUS_SUCCESS), status, 0);
}

/* Start left pending (XP SP3 ks.sys 0x1e2a5). PostStart is queued
 * when Start returns, before the minidriver completes the PnP IRP, which it
 * does with KsCompletePendingRequest (0x12efb). The completion waits for
 * PostStart, at most K1_LONG_MS. */
typedef struct {
    WORK_QUEUE_ITEM Work;
    KEVENT PostStarted;
    PIRP Irp;
    volatile LONG Completed;
} K1_START;
static K1_START k1Start;

static VOID NTAPI k1CompleteStart(PVOID context)
{
    K1_START *start = context;
    BOOLEAN early = k1Signalled(&start->PostStarted, K1_LONG_MS);
    start->Irp->IoStatus.Status = STATUS_SUCCESS;
    start->Completed = 1;
    KsCompletePendingRequest(start->Irp);
    k1("KsCompletePendingRequest completes the pending Start IRP", early, STATUS_SUCCESS, early);
}

NTSTATUS NTAPI WkK1Start(PKSDEVICE device, PIRP irp, PCM_RESOURCE_LIST translated, PCM_RESOURCE_LIST raw)
{
    (void)device; (void)translated; (void)raw;
    DbgPrint("WKKSK1: Start returns STATUS_PENDING\n");
    KeInitializeEvent(&k1Start.PostStarted, NotificationEvent, FALSE);
    k1Start.Irp = irp;
    k1Start.Completed = 0;
    IoMarkIrpPending(irp);
    ExInitializeWorkItem(&k1Start.Work, k1CompleteStart, &k1Start);
    ExQueueWorkItem(&k1Start.Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

static VOID NTAPI k1Thread(PVOID context)
{
    PKSDEVICE device = context;
    /* Waits until the start that queued this item has let control go. */
    KsAcquireDevice(device);
    k1Bag(device);
    k1Merge(device);
    KsReleaseDevice(device);
    k1Control(device);
    k1FreeByContext(device);
    DbgPrint("WKKSK1: device checks done\n");
}

NTSTATUS NTAPI WkK1PostStart(PKSDEVICE device)
{
    static WORK_QUEUE_ITEM work;
    LONG completed = k1Start.Completed;
    DbgPrint("WKKSK1: PostStart queues the device checks\n");
    k1("PostStart runs before the pending Start IRP is completed", (BOOLEAN)(k1Start.Irp && !completed),
       STATUS_SUCCESS, (ULONG)completed);
    KeSetEvent(&k1Start.PostStarted, IO_NO_INCREMENT, FALSE);
    ExInitializeWorkItem(&work, k1Thread, device);
    ExQueueWorkItem(&work, DelayedWorkQueue);
    return STATUS_SUCCESS;
}

/* Called from the pin's create dispatch: the pin being created is reserved
 * in the filter but not yet instantiated. The old enumeration counted it. */
VOID WkK1PinCreate(PKSPIN pin)
{
    PKSFILTER filter = KsPinGetParentFilter(pin);
    LONG live = k1LivePins;
    ULONG count = filter ? KsFilterGetChildPinCount(filter, pin->Id) : MAXULONG;
    PKSPIN first = filter ? KsFilterGetFirstChildPin(filter, pin->Id) : NULL;
    if (live == 0) {
        k1("KsFilterGetChildPinCount excludes a pin still being created", (BOOLEAN)(count == 0),
           STATUS_SUCCESS, count);
        k1("KsFilterGetFirstChildPin skips a pin still being created", (BOOLEAN)(first == NULL),
           STATUS_SUCCESS, first == pin);
    } else if (live == 1) {
        PKSPIN next = first ? KsPinGetNextSiblingPin(first) : NULL;
        k1("KsFilterGetChildPinCount counts only the instantiated pin", (BOOLEAN)(count == 1),
           STATUS_SUCCESS, count);
        k1("KsPinGetNextSiblingPin skips a pin still being created",
           (BOOLEAN)(first && first != pin && next == NULL), STATUS_SUCCESS, next == pin);
    }
    ++k1LivePins;
}

VOID WkK1PinClose(PKSPIN pin)
{
    (void)pin;
    if (k1LivePins) --k1LivePins;
}

/* An unlocked clone has a frame but no IRP; locking gives the IRP back. */
static VOID k1Unlocked(PKSPIN pin)
{
    PKSSTREAM_POINTER edge = KsPinGetLeadingEdgeStreamPointer(pin, KSSTREAM_POINTER_STATE_UNLOCKED);
    PKSSTREAM_POINTER clone = NULL;
    BOOLEAN first = TRUE, last = TRUE;
    NTSTATUS status;
    PIRP irp;
    if (!edge) {
        k1("KsPinGetLeadingEdgeStreamPointer unlocked", FALSE, STATUS_DEVICE_NOT_READY, 0);
        return;
    }
    status = KsStreamPointerClone(edge, NULL, 0, &clone);
    if (!NT_SUCCESS(status) || !clone) {
        k1("KsStreamPointerClone unlocked edge", FALSE, status, 0);
        return;
    }
    irp = KsStreamPointerGetIrp(clone, &first, &last);
    k1("KsStreamPointerGetIrp NULL for an unlocked stream pointer",
       (BOOLEAN)(irp == NULL && !first && !last), STATUS_SUCCESS, irp != NULL);
    status = KsStreamPointerLock(clone);
    irp = NT_SUCCESS(status) ? KsStreamPointerGetIrp(clone, NULL, NULL) : NULL;
    k1("KsStreamPointerGetIrp after KsStreamPointerLock", (BOOLEAN)(status == STATUS_SUCCESS && irp != NULL),
       status, irp != NULL);
    if (NT_SUCCESS(status)) KsStreamPointerUnlock(clone, FALSE);
    status = KsStreamPointerSetStatusCode(clone, STATUS_SUCCESS);
    k1("KsStreamPointerSetStatusCode accepted on a live frame", (BOOLEAN)(status == STATUS_SUCCESS), status, 0);
    KsStreamPointerDelete(clone);
}

/* The clone's context is the caller's size; no clone-count ceiling. */
static VOID k1Clones(PKSPIN pin)
{
    PKSSTREAM_POINTER edge = KsPinGetLeadingEdgeStreamPointer(pin, KSSTREAM_POINTER_STATE_LOCKED);
    PKSSTREAM_POINTER clone = NULL, clones[K1_CLONES];
    NTSTATUS status = STATUS_SUCCESS;
    ULONG i, made;
    BOOLEAN ok;
    if (!edge) {
        k1("KsPinGetLeadingEdgeStreamPointer locked", FALSE, STATUS_DEVICE_NOT_READY, 0);
        return;
    }
    k1("KsStreamPointerGetIrp locked leading edge", (BOOLEAN)(KsStreamPointerGetIrp(edge, NULL, NULL) != NULL),
       STATUS_SUCCESS, 0);
    status = KsStreamPointerClone(edge, NULL, K1_CONTEXT, &clone);
    ok = NT_SUCCESS(status) && clone && clone->Context;
    if (ok) {
        UCHAR *context = clone->Context;
        for (i = 0; i < K1_CONTEXT; ++i) context[i] = (UCHAR)(i * 7 + 1);
        for (i = 0; i < K1_CONTEXT && context[i] == (UCHAR)(i * 7 + 1); ++i) ;
        ok = i == K1_CONTEXT;
    }
    k1("KsStreamPointerClone 64 KiB caller context", ok, status, K1_CONTEXT);
    if (clone) KsStreamPointerDelete(clone);
    for (made = 0; made < K1_CLONES; ++made) {
        status = KsStreamPointerClone(edge, NULL, 16, &clones[made]);
        if (!NT_SUCCESS(status)) break;
    }
    k1("KsStreamPointerClone 200 clones of one frame", (BOOLEAN)(made == K1_CLONES), status, made);
    while (made) KsStreamPointerDelete(clones[--made]);
    KsStreamPointerUnlock(edge, FALSE);
}

/* Processing passes (XP SP3 ks.sys 0x14ac4): a pass that returns
 * STATUS_PENDING after a KsPinAttemptProcessing during it runs again at
 * once, in the same loop (the same thread), however many times in a row.
 * On the frame after the stream checks, two such passes, then the source
 * takes the frame. The old WINWDM loop stopped after the first rerun, so
 * the third pass waited for another trigger. */
static PKTHREAD k1PassThread;
static volatile LONG k1PassStep;

static BOOLEAN k1Passes(PKSPIN pin, NTSTATUS *status)
{
    PKTHREAD thread = KeGetCurrentThread();
    switch (k1PassStep) {
    case 0:
        k1PassThread = thread;
        k1PassStep = 1;
        KsPinAttemptProcessing(pin, FALSE);
        *status = STATUS_PENDING;
        return TRUE;
    case 1:
        k1PassStep = 2;
        k1("KsPinAttemptProcessing during a pending pass runs the pass again in the same loop",
           (BOOLEAN)(thread == k1PassThread), STATUS_PENDING, 1);
        KsPinAttemptProcessing(pin, FALSE);
        *status = STATUS_PENDING;
        return TRUE;
    case 2:
        k1PassStep = 3;
        k1("KsPinAttemptProcessing during a second pending pass runs it again too",
           (BOOLEAN)(thread == k1PassThread), STATUS_PENDING, 2);
        DbgPrint("WKKSK1: processing checks done\n");
        return FALSE;
    }
    return FALSE;
}

/* Called first in the pin's process dispatch; reads once, on the first
 * call with a frame queued, then the processing passes on the next. */
BOOLEAN WkK1Process(PKSPIN pin, NTSTATUS *status)
{
    if (!KsPinGetLeadingEdgeStreamPointer(pin, KSSTREAM_POINTER_STATE_UNLOCKED)) return FALSE;
    if (k1StreamRead) return k1Passes(pin, status);
    k1StreamRead = 1;
    k1Unlocked(pin);
    k1Clones(pin);
    DbgPrint("WKKSK1: stream checks done\n");
    return FALSE;
}

/* QueryStop and QueryRemove left pending (XP SP3 ks.sys 0x2190d
 * / 0x218da): the class asks the lower driver first, sets Information 0,
 * and leaves a STATUS_PENDING answer to the minidriver, which completes the
 * PnP IRP with KsCompletePendingRequest. The removal that follows comes
 * only after that completion. */
typedef struct {
    WORK_QUEUE_ITEM Work;
    PIRP Irp;
    const char *Name;
} K1_QUERY;
static K1_QUERY k1Query;
static volatile LONG k1QueryRemoved;

static VOID NTAPI k1CompleteQuery(PVOID context)
{
    K1_QUERY *query = context;
    LARGE_INTEGER t = k1Ms(K1_WAIT_MS);
    KeDelayExecutionThread(KernelMode, FALSE, &t);
    query->Irp->IoStatus.Status = STATUS_SUCCESS;
    KsCompletePendingRequest(query->Irp);
    DbgPrint("WKKSK1: %s completed with KsCompletePendingRequest\n", query->Name);
    if (query->Name[5] == 'R') k1QueryRemoved = 1;
}

static NTSTATUS k1PendQuery(PIRP irp, const char *name, const char *check)
{
    k1(check, (BOOLEAN)(irp->IoStatus.Information == 0), irp->IoStatus.Status,
       (ULONG)irp->IoStatus.Information);
    k1Query.Irp = irp;
    k1Query.Name = name;
    IoMarkIrpPending(irp);
    ExInitializeWorkItem(&k1Query.Work, k1CompleteQuery, &k1Query);
    ExQueueWorkItem(&k1Query.Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

NTSTATUS NTAPI WkK1QueryStop(PKSDEVICE device, PIRP irp)
{
    (void)device;
    return k1PendQuery(irp, "QueryStop", "QueryStop reaches the minidriver with Information 0");
}

NTSTATUS NTAPI WkK1QueryRemove(PKSDEVICE device, PIRP irp)
{
    (void)device;
    k1QueryRemoved = 0;
    return k1PendQuery(irp, "QueryRemove", "QueryRemove reaches the minidriver with Information 0");
}

VOID NTAPI WkK1Remove(PKSDEVICE device, PIRP irp)
{
    (void)device;
    (void)irp;
    k1("Remove comes after the pending QueryRemove was completed", (BOOLEAN)(k1QueryRemoved == 1),
       STATUS_SUCCESS, (ULONG)k1QueryRemoved);
}
