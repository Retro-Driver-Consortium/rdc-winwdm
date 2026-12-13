/* STREAM.SYS, the stream class as a library for hosted minidrivers (design
 * record 0033): its exports, the platform of the core (stream_core.c) over the
 * kernel's spin locks, timers, DPCs and work items, and the WDM side:
 * registration, the device's start, stop, removal and power, the filter and
 * its pins, properties, data intersection, reads and writes. One image for
 * both backends: every call is a WDM routine that WINWDM.386 and the driver
 * host both give (record 0033, section 3.8). Written new for this project
 * from the stream class's documentation; no code of another project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include <ntddk.h>
#include <stdarg.h>
#include "wkddk.h"
#include <ks.h>
#include "stream_core.h"

/* The DDK's stream configuration carries a legacy PADAPTER_OBJECT.
 * WINWDM's WDM adapter owns that handle for the lifetime of the device. */
NTKERNELAPI PVOID NTAPI WkDmaGetLegacyAdapter(PDMA_ADAPTER adapter);

/* KS's own handlers, compiled in from KS.SYS's sources (record 0033, section 3.1). */
NTSTATUS NTAPI KsPinPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, ULONG count, const KSPIN_DESCRIPTOR *pins);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, const KSTOPOLOGY *topology);
NTSTATUS NTAPI KsValidateConnectRequest(PIRP irp, ULONG count, const KSPIN_DESCRIPTOR *pins, PKSPIN_CONNECT *result);

#ifndef STATUS_IO_DEVICE_ERROR
#define STATUS_IO_DEVICE_ERROR ((NTSTATUS)0xC0000185L)
#endif

#define TAG 0x4d525453UL                /* "STRM" */
#define MAX_STREAMS 64
#define MAX_HEADERS 64
#define MAX_DESCRIPTOR 0x10000UL
#define MAX_PROPERTY 0x10000UL
#define MAX_OUTPUT 0x100000UL
#define USER_LIMIT 0x7FFF0000UL

/* The mark the driver host knows this image by (record 0033, section 3.10). */
ULONG WinWdmStreamClass = 0x33335357UL;

static const GUID setPin = { STATIC_KSPROPSETID_Pin };
static const GUID setTopology = { STATIC_KSPROPSETID_Topology };
static const GUID setConnection = { STATIC_KSPROPSETID_Connection };
static const KSPIN_INTERFACE standardInterface = { { STATIC_KSINTERFACESETID_Standard, KSINTERFACE_STANDARD_STREAMING, 0 } };
static const KSPIN_MEDIUM standardMedium = { { STATIC_KSMEDIUMSETID_Standard, KSMEDIUM_TYPE_ANYINSTANCE, 0 } };
static const WCHAR referenceString[] = L"GLOBAL";
/* KSDATAFORMAT_TYPE_WILDCARD and KSDATAFORMAT_SUBTYPE_WILDCARD: GUID_NULL. */
static const GUID wildcardGuid = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };

typedef struct STRM_DRIVER {
    WKS_INIT_DATA Init;
} STRM_DRIVER;

enum {
    IRQ_DEVICE_READY, IRQ_DATA_READY, IRQ_CONTROL_READY, IRQ_PRIORITY, IRQ_PRIORITY_SECOND,
    IRQ_TIMER, IRQ_SLOT_COUNT, IRQ_DEVICE_DONE, IRQ_STREAM_DONE, IRQ_DONE_READY
};

typedef struct STRM_IRQ_ACTION {
    LIST_ENTRY Link;
    WKS_CB *Holder;
    WKS_SRB *Srb;
    WKS_STREAM *Stream;
    WKS_CONTEXT_ROUTINE Routine;
    PVOID Context;
    ULONG Value;
    UCHAR Kind;
} STRM_IRQ_ACTION;

/* The platform objects of a timer and priority holder. */
typedef struct STRM_PLATCB {
    KTIMER Timer;
    KDPC TimerDpc;
    KDPC Dpc;
    PIO_WORKITEM Work;
    volatile ULONG ArmedGeneration;
    /* Under the device's lock. Armed: KeSetTimer made, neither cancelled nor
     * seen by its DPC. InFlight: fired, its DPC queued or running and not yet
     * under the lock. Deferred: an arming held back until that DPC has taken
     * the lock, so that one DPC never stands for two expiries. */
    BOOLEAN TimerArmed, TimerInFlight, TimerDeferred;
    ULONG DeferredMicroseconds, DeferredGeneration;
    WKS_CB *Cb;
    BOOLEAN PriorityClosed;
    STRM_IRQ_ACTION Actions[IRQ_SLOT_COUNT];
    struct STRM_DEV *Dev;
} STRM_PLATCB;

typedef struct STRM_EXTHDR {
    struct STRM_DEV *Dev;
    ULONG Magic;
} STRM_EXTHDR;

/* The FDO's extension. A create reaches the class with nothing but the device
 * object, which the system keeps, with its extension, for as long as a request
 * names it (an open in progress holds a reference to it on NT; on Windows 95
 * WINWDM.386 frees a device object's memory with its last reference), while
 * the device's record goes with its own last reference. So the admission of
 * requests (record 0033, section 3.11) is counted here, before the record is
 * touched; Dev is read only by a request that has been counted in, or that
 * holds a file object of the device. */
typedef struct STRM_FDOEXT {
    struct STRM_DEV *Dev;
    LONG Active;                    /* creates, controls and cleanups in progress */
    LONG Gone;                      /* set by an interlocked exchange */
    LONG PowerActive;               /* power and system-control dispatches in progress */
    LONG PowerClosed;               /* set by the removal, by an interlocked exchange */
} STRM_FDOEXT;

typedef struct STRM_DEV {
    WKS_DEVICE Core;
    LONG Refs;
    KSPIN_LOCK Lock;                    /* the core's */
    KSPIN_LOCK ExtensionLock;           /* IRQ object publication and live SRB extensions */
    KSPIN_LOCK StateLock;               /* the pin list and counts */
    PDEVICE_OBJECT Fdo, Pdo, Lower;
    STRM_FDOEXT *FdoExt;
    STRM_DRIVER *Driver;
    BOOLEAN Started;
    struct STRM_REQ *UninitializeRequest, *SurpriseRequest;
    PKINTERRUPT Interrupt;
    BOOLEAN InterruptEnabled, EnableOnCallback;
    BOOLEAN CommonContiguous;
    volatile LONG DmaActive;
    PVOID volatile IrqOwner;
    KDPC IrqDpc;
    LIST_ENTRY IrqActions;
    LIST_ENTRY Extensions;
    volatile LONG IrqWork;
    PDMA_ADAPTER Adapter;
    PVOID CommonDma;
    PHYSICAL_ADDRESS CommonLogical;
    ULONG DmaLimit, DmaAlignment;
    WKS_STREAM_DESCRIPTOR *Desc;
    ULONG PinCount;
    KSPIN_DESCRIPTOR *Pins;
    ULONG *PinOpen;
    UNICODE_STRING *Links;
    ULONG LinkCount;
    LONG OpenFilters;
    LIST_ENTRY PinList;
    LIST_ENTRY FilterList;
    STRM_PLATCB DevCb;
    KTIMER Tick;
    KDPC TickDpc;
    BOOLEAN Ticking;
    LONG TickOutstanding;           /* the one-second timer set or its DPC to come, under Lock */
    /* Every close of a pin or filter, every finishing of a filter and the
     * device's removal run one at a time, at PASSIVE_LEVEL, under this
     * (a synchronization event used as a mutex), so that none of them works
     * on a pin or filter another is freeing or has not finished closing. */
    KEVENT Teardown;
    /* Every read's and write's IRP is completed by the device's own thread,
     * never in the thread whose notification answered it nor in a work item:
     * a completion routine above the class may close a handle of this device,
     * whose close waits for Teardown, and Teardown's holder may be waiting for
     * a Low routine (a work item; WINWDM.386 runs work items in one thread)
     * or be the removal itself. Nothing waits for this thread. It also
     * carries out a started device's device set-power requests, at
     * PASSIVE_LEVEL (record 0033, section 3.3). Deferred, PowerList and
     * CompleteExit under StateLock. */
    KEVENT CompleteEvent;
    BOOLEAN CompleteExit;
    LONG PowerPending;              /* power requests listed and not yet done with, under StateLock */
    LONG CompletePending;           /* reads and writes sent whose IRP is not yet listed */
    LIST_ENTRY Deferred;
    LIST_ENTRY PowerList;           /* power IRPs, by Tail.Overlay.ListEntry */
    STRM_EXTHDR *ExtHeader;
    PVOID Ext;
} STRM_DEV;

#define OBJ_FILTER 1
#define OBJ_PIN 2

typedef struct STRM_FILTER {
    ULONG Type;
    STRM_DEV *Dev;
    LIST_ENTRY Link;
    LONG Pins;                      /* pins opened on it and not yet freed, under StateLock */
    BOOLEAN Closed, InstanceOpen, Dead, Finishing;
    PVOID InstanceExt;
    struct STRM_REQ *CloseRequest;
} STRM_FILTER;

typedef struct STRM_PIN {
    ULONG Type;
    STRM_DEV *Dev;
    STRM_FILTER *Filter;
    LIST_ENTRY Link;
    WKS_STREAM *Stream;
    STRM_PLATCB *PlatCb;
    struct STRM_REQ *CloseRequest;
    PKSDATAFORMAT Format;
    /* A synchronization event: the format's reads and its replacement, with
     * the minidriver's SRB_SET_DATA_FORMAT, one at a time (record 0033,
     * section 3.6). */
    KEVENT FormatLock;
    ULONG PinId;
    BOOLEAN Closing, Dead;
    ULONG LastState;
} STRM_PIN;

typedef struct STRM_DATA {
    PMDL Mdl;
    ULONG Length;
    PSCATTER_GATHER_LIST Mapping;
    PVOID Bounce;
    PHYSICAL_ADDRESS BounceLogical;
    ULONG FirstElement, Elements;
} STRM_DATA;

typedef struct STRM_REQ {
    WKS_REQ Core;
    STRM_IRQ_ACTION IrqDone;
    LIST_ENTRY ExtensionLink;
    KEVENT Event;
    STRM_DEV *Dev;
    STRM_PIN *Pin;
    PIRP Irp;
    LONG Refs;
    /* A read or write: the IRP is completed by the last of its completion and
     * its cancel routine (IrpRefs), never while the cancel routine may read it. */
    LONG IrpRefs;
    BOOLEAN CancelRoutineGone;
    LIST_ENTRY DeferLink;
    BOOLEAN Async, Write, CallerMdlTaken, Dma;
    PMDL CallerMdl;
    PMDL HeaderMdl;
    PVOID CallerHeaders;                /* mapped (a program's) or as given (a kernel caller's) */
    WKS_SCATTER_GATHER *Scatter;
    PKSSTREAM_HEADER Headers;           /* the class's copy */
    ULONG HeaderBytes, HeaderCount, HeaderSize;
    STRM_DATA Data[MAX_HEADERS];
} STRM_REQ;

/* ------------------------------------------------------------- small helpers */

static PVOID alloc(SIZE_T bytes)
{
    PVOID p = ExAllocatePoolWithTag(NonPagedPool, bytes ? bytes : 1, TAG);
    if (p) RtlZeroMemory(p, bytes);
    return p;
}
static VOID release(PVOID p) { if (p) ExFreePool(p); }
static ULONG round8(ULONG n) { return (n + 7) & ~7UL; }

static VOID note(const char *text) { DbgPrint("STREAM: %s", text); }

static STRM_DEV *devFromExt(PVOID ext)
{
    STRM_EXTHDR *h;
    if (!ext) return NULL;
    h = (STRM_EXTHDR *)ext - 1;
    return h->Magic == WKS_DEVICE_MAGIC ? h->Dev : NULL;
}

static VOID devRef(STRM_DEV *d) { InterlockedIncrement(&d->Refs); }

static VOID freeDescription(STRM_DEV *d)
{
    release(d->Desc); d->Desc = NULL;
    release(d->Pins); d->Pins = NULL;
    release(d->PinOpen); d->PinOpen = NULL;
    d->PinCount = 0;
}

static VOID devRelease(STRM_DEV *d)
{
    if (InterlockedDecrement(&d->Refs)) return;
    freeDescription(d);
    if (d->DevCb.Work) IoFreeWorkItem(d->DevCb.Work);
    release(d->Links);
    release(d);
}

/* The IRQ lock protects this inbox, whose entries live in the SRB or
 * callback holder. The DPC consumes it under the separate queue lock so
 * client completions and kernel timer/work APIs always run below DIRQL. */
static BOOLEAN inIrqCallback(STRM_DEV *d)
{
    return d->Interrupt && KeGetCurrentIrql() > DISPATCH_LEVEL &&
           d->IrqOwner == (PVOID)KeGetCurrentThread();
}

static VOID irqKick(STRM_DEV *d)
{
    if (IsListEmpty(&d->IrqActions)) return;
    InterlockedIncrement((PLONG)&d->IrqWork);
    if (!KeInsertQueueDpc(&d->IrqDpc, NULL, NULL))
        InterlockedDecrement((PLONG)&d->IrqWork);
}

typedef struct STRM_IRQ_READ {
    STRM_DEV *Dev;
    STRM_IRQ_ACTION Action;
} STRM_IRQ_READ;

static BOOLEAN NTAPI readIrqAction(PVOID context)
{
    STRM_IRQ_READ *read = context;
    STRM_IRQ_ACTION *action;
    PLIST_ENTRY entry;
    if (IsListEmpty(&read->Dev->IrqActions)) return FALSE;
    entry = read->Dev->IrqActions.Flink;
    RemoveEntryList(entry);
    action = CONTAINING_RECORD(entry, STRM_IRQ_ACTION, Link);
    read->Action = *action;
    action->Link.Flink = NULL;
    return TRUE;
}

static VOID WKS_STREAMAPI applyIrqActions(PVOID context)
{
    STRM_DEV *d = context;
    STRM_IRQ_READ read;
    STRM_IRQ_ACTION *a = &read.Action;
    read.Dev = d;
    while (KeSynchronizeExecution(d->Interrupt, readIrqAction, &read)) {
        switch (a->Kind) {
        case IRQ_DEVICE_READY: WksDeviceNotify(&d->Core, WKS_ReadyForNextDeviceRequest, NULL); break;
        case IRQ_DATA_READY: WksStreamNotify(a->Stream, WKS_ReadyForNextStreamDataRequest, NULL); break;
        case IRQ_CONTROL_READY: WksStreamNotify(a->Stream, WKS_ReadyForNextStreamControlRequest, NULL); break;
        case IRQ_PRIORITY: WksCallAtPriority(a->Holder, a->Value, a->Routine, a->Context); break;
        case IRQ_TIMER: WksScheduleTimer(a->Holder, a->Value, a->Routine, a->Context); break;
        case IRQ_DEVICE_DONE: WksDeviceNotify(&d->Core, WKS_DeviceRequestComplete, a->Srb); break;
        case IRQ_STREAM_DONE: WksStreamNotify(a->Stream, WKS_StreamRequestComplete, a->Srb); break;
        case IRQ_DONE_READY: WksCompleteAndReady(a->Srb); break;
        }
    }
}

static VOID NTAPI interruptDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    STRM_DEV *d = context;
    (void)dpc; (void)a1; (void)a2;
    WksRunSerialized(&d->Core, applyIrqActions, d);
    InterlockedDecrement((PLONG)&d->IrqWork);
}

static VOID irqAction(STRM_DEV *d, UCHAR kind, WKS_CB *cb, WKS_STREAM *stream, WKS_SRB *srb,
                      ULONG value, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    STRM_IRQ_ACTION *a;
    if (srb) {
        WKS_REQ *r = WksReqFromSrb(srb);
        if (!r || r->Device != &d->Core) return;
        a = &((STRM_REQ *)r)->IrqDone;
    } else {
        STRM_PLATCB *p = cb->PlatDefer;
        a = &p->Actions[kind];
        if (kind == IRQ_PRIORITY) {
            if (p->PriorityClosed) return;
            /* The DDK allows no pool allocation at DIRQL. Reserve room
             * for a pair of requests before the interrupt DPC can run. */
            if (a->Link.Flink) a = &p->Actions[IRQ_PRIORITY_SECOND];
        }
    }
    if (a->Link.Flink) {
        if (kind != IRQ_TIMER) return;
        RemoveEntryList(&a->Link);
    }
    a->Kind = kind;
    a->Holder = cb;
    a->Srb = srb;
    a->Stream = stream;
    a->Routine = routine;
    a->Context = context;
    a->Value = value;
    InsertTailList(&d->IrqActions, &a->Link);
}

static BOOLEAN NTAPI streamInterrupt(PKINTERRUPT interrupt, PVOID context)
{
    STRM_DEV *d = context;
    BOOLEAN claimed;
    (void)interrupt;
    if (!d->Interrupt || !d->InterruptEnabled) return FALSE;
    d->IrqOwner = KeGetCurrentThread();
    claimed = d->Driver->Init.HwInterrupt(d->Ext);
    d->IrqOwner = NULL;
    irqKick(d);
    return claimed;
}

typedef struct STRM_IRQ_CALL {
    STRM_DEV *Dev;
    WKS_CONTEXT_ROUTINE Routine;
    PVOID Context;
} STRM_IRQ_CALL;

static BOOLEAN NTAPI irqInvoke(PVOID context)
{
    STRM_IRQ_CALL *call = context;
    STRM_DEV *d = call->Dev;
    if (d->EnableOnCallback) {
        d->EnableOnCallback = FALSE;
        d->InterruptEnabled = TRUE;
    }
    d->IrqOwner = KeGetCurrentThread();
    call->Routine(call->Context);
    d->IrqOwner = NULL;
    return TRUE;
}

static VOID synchronizedCallback(WKS_DEVICE *core, WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    STRM_DEV *d = core->PlatContext;
    STRM_IRQ_CALL call;
    call.Dev = d;
    call.Routine = routine;
    call.Context = context;
    KeSynchronizeExecution(d->Interrupt, irqInvoke, &call);
    applyIrqActions(d);
}

static BOOLEAN NTAPI setInterruptEnabled(PVOID context)
{
    STRM_IRQ_CALL *call = context;
    call->Dev->EnableOnCallback = FALSE;
    call->Dev->InterruptEnabled = call->Context != NULL;
    return TRUE;
}

static VOID enableInitializeInterrupt(WKS_DEVICE *core)
{
    STRM_DEV *d = core->PlatContext;
    STRM_IRQ_CALL call;
    call.Dev = d;
    call.Context = d;
    KeSynchronizeExecution(d->Interrupt, setInterruptEnabled, &call);
}

/* ------------------------------------------------------------- the platform */

static VOID pLock(PVOID c, PUCHAR old) { KIRQL k; KeAcquireSpinLock(&((STRM_DEV *)c)->Lock, &k); *old = k; }
static VOID pUnlock(PVOID c, UCHAR old) { KeReleaseSpinLock(&((STRM_DEV *)c)->Lock, (KIRQL)old); }
static PVOID pOwner(VOID) { return (PVOID)KeGetCurrentThread(); }

static VOID armTimer(STRM_PLATCB *p, ULONG microseconds, ULONG generation)
{
    LARGE_INTEGER due;
    p->ArmedGeneration = generation;
    p->TimerArmed = TRUE;
    due.QuadPart = -(LONGLONG)microseconds * 10;
    if (!due.QuadPart) due.QuadPart = -1;
    KeSetTimer(&p->Timer, due, &p->TimerDpc);
}

/* Under the device's lock, as every arming and cancel is made. The core
 * cancels an arming it still holds before it sets the next (WksScheduleTimer,
 * WksDrain), so an arming is set only when none is armed or held back here,
 * and the DPC of a fired one has either taken the lock or was marked in
 * flight by that cancel. While such a DPC has still to take the lock the
 * arming waits for it: set now, it could fire again while that DPC is queued,
 * and the kernel would run the one DPC for both. */
static VOID pSetTimer(PVOID c, WKS_CB *cb, ULONG microseconds, ULONG generation)
{
    STRM_PLATCB *p = cb->PlatTimer;
    (void)c;
    if (p->TimerInFlight) {
        p->TimerDeferred = TRUE;
        p->DeferredMicroseconds = microseconds;
        p->DeferredGeneration = generation;
        return;
    }
    armTimer(p, microseconds, generation);
}

/* TRUE only when WksTimerFire will not come for the arming. A fired timer's
 * DPC is never taken back: on the NT 5 kernels KeRemoveQueueDpc answers TRUE
 * also for a DPC another processor has just dequeued and is about to run, so
 * the DPC is left to run, and its WksTimerFire finds the arming gone. */
static BOOLEAN pCancelTimer(PVOID c, WKS_CB *cb)
{
    STRM_PLATCB *p = cb->PlatTimer;
    (void)c;
    if (p->TimerDeferred) {
        p->TimerDeferred = FALSE;
        return TRUE;
    }
    if (!p->TimerArmed) return FALSE;   /* its DPC holds or has had the lock */
    p->TimerArmed = FALSE;
    if (KeCancelTimer(&p->Timer)) return TRUE;
    p->TimerInFlight = TRUE;
    return FALSE;
}

/* Each run is for the one arming the kernel holds, whose generation was
 * recorded under the lock when it was set: no arming is made while a DPC of
 * an earlier expiry has still to take the lock (pSetTimer). An arming held
 * back for this DPC is set here, its time counted from now. */
static VOID NTAPI timerDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    STRM_PLATCB *p = context;
    KIRQL k;
    ULONG generation;
    (void)dpc; (void)a1; (void)a2;
    KeAcquireSpinLock(&p->Dev->Lock, &k);
    generation = p->ArmedGeneration;
    p->TimerArmed = FALSE;
    p->TimerInFlight = FALSE;
    if (p->TimerDeferred) {
        p->TimerDeferred = FALSE;
        armTimer(p, p->DeferredMicroseconds, p->DeferredGeneration);
    }
    KeReleaseSpinLock(&p->Dev->Lock, k);
    WksTimerFire(p->Cb, generation);
}

static VOID NTAPI priorityDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    WksPriorityRun(((STRM_PLATCB *)context)->Cb);
}

static VOID NTAPI priorityWork(PDEVICE_OBJECT device, PVOID context)
{
    (void)device;
    WksPriorityRun(((STRM_PLATCB *)context)->Cb);
}

static VOID pDefer(PVOID c, WKS_CB *cb, BOOLEAN passive)
{
    STRM_PLATCB *p = cb->PlatDefer;
    (void)c;
    if (passive) IoQueueWorkItem(p->Work, priorityWork, DelayedWorkQueue, p);
    else KeInsertQueueDpc(&p->Dpc, NULL, NULL);
}

static VOID pPause(PVOID c)
{
    LARGE_INTEGER t;
    (void)c;
    t.QuadPart = -100000;               /* 10 ms */
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

static VOID pLog(PVOID c, const char *text) { (void)c; note(text); }
static VOID pRaise(PUCHAR old) { KIRQL k; KeRaiseIrql(DISPATCH_LEVEL, &k); *old = k; }
static VOID pLower(UCHAR old) { KeLowerIrql((KIRQL)old); }
static PVOID pAllocatePriority(ULONG size) { return alloc(size); }
static VOID pRef(PVOID c) { devRef(c); }
static VOID pUnref(PVOID c) { devRelease(c); }

static const WKS_PLAT platform = { pLock, pUnlock, pOwner, pSetTimer, pCancelTimer, pDefer, pPause, pLog,
                                   pRaise, pLower, pRef, pUnref };

static BOOLEAN platCbInit(STRM_PLATCB *p, WKS_CB *cb, PDEVICE_OBJECT fdo, struct STRM_DEV *d)
{
    p->Dev = d;
    KeInitializeTimer(&p->Timer);
    KeInitializeDpc(&p->TimerDpc, timerDpc, p);
    p->TimerArmed = p->TimerInFlight = p->TimerDeferred = FALSE;
    KeInitializeDpc(&p->Dpc, priorityDpc, p);
    p->Work = IoAllocateWorkItem(fdo);
    p->Cb = cb;
    cb->PlatTimer = p;
    cb->PlatDefer = p;
    return p->Work != NULL;
}

/* ------------------------------------------------------------- the one-second pass */

static VOID armTick(STRM_DEV *d)
{
    LARGE_INTEGER due;
    due.QuadPart = -10000000;           /* one second */
    KeSetTimer(&d->Tick, due, &d->TickDpc);
}

/* Set again from its own DPC while the device ticks; every arming counted
 * until its DPC has returned or its timer was cancelled before it fired, so
 * that stopTick waits out the last one. A fired timer's DPC is not taken
 * back (KeRemoveQueueDpc's TRUE does not prove it will not run). */
static VOID NTAPI tickDpc(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    STRM_DEV *d = context;
    KIRQL k;
    BOOLEAN ticking;
    (void)dpc; (void)a1; (void)a2;
    KeAcquireSpinLock(&d->Lock, &k);
    ticking = d->Ticking;
    KeReleaseSpinLock(&d->Lock, k);
    if (ticking) WksTick(&d->Core);
    KeAcquireSpinLock(&d->Lock, &k);
    if (d->Ticking) armTick(d);
    else --d->TickOutstanding;
    KeReleaseSpinLock(&d->Lock, k);
}

static VOID startTick(STRM_DEV *d)
{
    KIRQL k;
    KeAcquireSpinLock(&d->Lock, &k);
    if (!d->Ticking) {
        d->Ticking = TRUE;
        ++d->TickOutstanding;
        armTick(d);
    }
    KeReleaseSpinLock(&d->Lock, k);
}

static VOID stopTick(STRM_DEV *d)
{
    KIRQL k;
    LONG left;
    KeAcquireSpinLock(&d->Lock, &k);
    if (d->Ticking) {
        d->Ticking = FALSE;
        if (KeCancelTimer(&d->Tick)) --d->TickOutstanding;
    }
    KeReleaseSpinLock(&d->Lock, k);
    for (;;) {
        KeAcquireSpinLock(&d->Lock, &k);
        left = d->TickOutstanding;
        KeReleaseSpinLock(&d->Lock, k);
        if (!left) break;
        pPause(d);
    }
}

/* Creates, controls and cleanups are admitted only while the device is not
 * gone; removal waits for those already admitted. The count is the FDO
 * extension's, raised before the gone flag is read and before the record is
 * touched (record 0033, section 3.11). */
static BOOLEAN enterActive(STRM_FDOEXT *x)
{
    InterlockedIncrement(&x->Active);
    if (!x->Gone) return TRUE;
    InterlockedDecrement(&x->Active);
    return FALSE;
}
static VOID leaveActive(STRM_FDOEXT *x) { InterlockedDecrement(&x->Active); }
static BOOLEAN isGone(STRM_DEV *d) { return d->FdoExt->Gone != 0; }

/* The interlocked exchange orders the flag before the removal's look at the
 * count, as the raise of the count orders it before a request's look at the
 * flag: either the request is counted when the removal looks, or it sees the
 * flag. */
static VOID markGone(STRM_DEV *d) { (void)InterlockedExchange(&d->FdoExt->Gone, 1); }

/* Power and system-control dispatches are admitted the same way, by a
 * gate of their own that only the removal closes: after a surprise removal the device is still
 * attached and these requests are still passed down (section 3.3). */
static BOOLEAN enterPower(STRM_FDOEXT *x)
{
    InterlockedIncrement(&x->PowerActive);
    if (!x->PowerClosed) return TRUE;
    InterlockedDecrement(&x->PowerActive);
    return FALSE;
}
static VOID leavePower(STRM_FDOEXT *x) { InterlockedDecrement(&x->PowerActive); }

/* ------------------------------------------------------------- requests */

typedef struct STRM_EXTENSION {
    STRM_DEV *Dev;
    STRM_REQ *Request;
    PVOID Address;
    ULONG Offset;
    BOOLEAN Insert;
} STRM_EXTENSION;

static BOOLEAN NTAPI extensionAction(PVOID context)
{
    STRM_EXTENSION *op = context;
    PLIST_ENTRY e;
    if (op->Request) {
        if (op->Insert) {
            InsertTailList(&op->Dev->Extensions, &op->Request->ExtensionLink);
        } else {
            RemoveEntryList(&op->Request->ExtensionLink);
        }
        return TRUE;
    }
    for (e = op->Dev->Extensions.Flink; e != &op->Dev->Extensions; e = e->Flink) {
        STRM_REQ *r = CONTAINING_RECORD(e, STRM_REQ, ExtensionLink);
        ULONG_PTR offset = (ULONG_PTR)op->Address - (ULONG_PTR)r->Core.Srb.SRBExtension;
        if (offset < op->Dev->Driver->Init.PerRequestExtensionSize) {
            op->Offset = (ULONG)offset;
            return TRUE;
        }
    }
    return FALSE;
}

static BOOLEAN accessExtensions(STRM_EXTENSION *op)
{
    STRM_DEV *d = op->Dev;
    BOOLEAN result;
    KIRQL old;
    if (inIrqCallback(d)) return extensionAction(op);
    KeAcquireSpinLock(&d->ExtensionLock, &old);
    result = d->Interrupt ? KeSynchronizeExecution(d->Interrupt, extensionAction, op) : extensionAction(op);
    KeReleaseSpinLock(&d->ExtensionLock, old);
    return result;
}

static VOID linkExtension(STRM_REQ *r, BOOLEAN insert)
{
    STRM_EXTENSION op;
    op.Dev = r->Dev;
    op.Request = r;
    op.Insert = insert;
    (void)accessExtensions(&op);
}

static VOID reqRelease(STRM_REQ *r)
{
    if (InterlockedDecrement(&r->Refs)) return;
    if (r->Core.Srb.SRBExtension) linkExtension(r, FALSE);
    devRelease(r->Dev);
    release(r);
}

static VOID syncDone(WKS_REQ *core)
{
    STRM_REQ *r = (STRM_REQ *)core;
    KeSetEvent(&r->Event, IO_NO_INCREMENT, FALSE);
}

static STRM_REQ *allocReq(STRM_DEV *d)
{
    return alloc(round8(sizeof(STRM_REQ)) + d->Driver->Init.PerRequestExtensionSize);
}

static VOID initReq(STRM_REQ *r, STRM_DEV *d, STRM_PIN *pin, UCHAR queue, ULONG command, WKS_DONE done)
{
    ULONG extSize = d->Driver->Init.PerRequestExtensionSize;
    WksReqInit(&r->Core, &d->Core, pin ? pin->Stream : NULL, queue, command, done ? done : syncDone, r);
    if (extSize) r->Core.Srb.SRBExtension = (PUCHAR)r + round8(sizeof(STRM_REQ));
    KeInitializeEvent(&r->Event, NotificationEvent, FALSE);
    r->Dev = d;
    r->Pin = pin;
    r->Refs = 1;
    if (pin && pin->Filter) r->Core.Srb.HwInstanceExtension = pin->Filter->InstanceExt;
    devRef(d);
    if (r->Core.Srb.SRBExtension) linkExtension(r, TRUE);
}

static STRM_REQ *newReq(STRM_DEV *d, STRM_PIN *pin, UCHAR queue, ULONG command, WKS_DONE done)
{
    STRM_REQ *r = allocReq(d);
    if (r) initReq(r, d, pin, queue, command, done);
    return r;
}

/* Sends and waits at PASSIVE_LEVEL. The status is the SRB's. */
static NTSTATUS runSync(STRM_REQ *r)
{
    WksSubmit(&r->Core);
    KeWaitForSingleObject(&r->Event, Executive, KernelMode, FALSE, NULL);
    return r->Core.Srb.Status;
}

/* Takes ownership of a prepared device request. */
static NTSTATUS runDeviceSrb(STRM_REQ *r, PVOID data, STRM_PIN *pin, PVOID instance)
{
    NTSTATUS status;
    r->Core.Srb.CommandData.Pointer = data;
    if (pin) r->Core.Srb.StreamObject = &pin->Stream->Object;
    if (instance) r->Core.Srb.HwInstanceExtension = instance;
    status = runSync(r);
    reqRelease(r);
    return status;
}

static NTSTATUS deviceSrb(STRM_DEV *d, ULONG command, PVOID data, STRM_PIN *pin, PVOID instance, STRM_REQ *reserved)
{
    STRM_REQ *r = reserved ? reserved : allocReq(d);
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    initReq(r, d, NULL, WKS_Q_DEVICE, command, NULL);
    return runDeviceSrb(r, data, pin, instance);
}

static BOOLEAN dmaFits(STRM_DEV *d, PHYSICAL_ADDRESS logical, ULONG length)
{
    return length && !logical.HighPart && logical.LowPart <= d->DmaLimit &&
           length - 1 <= d->DmaLimit - logical.LowPart;
}

static BOOLEAN dmaAligned(STRM_DEV *d, PHYSICAL_ADDRESS logical)
{
    return !(logical.LowPart & (d->DmaAlignment - 1));
}

static PVOID allocateBelow(STRM_DEV *d, ULONG length, PPHYSICAL_ADDRESS logical)
{
    PHYSICAL_ADDRESS highest;
    PVOID p;
    if (!length || length - 1 > d->DmaLimit) return NULL;
    highest.QuadPart = d->DmaLimit;
    p = MmAllocateContiguousMemory(length, highest);
    if (!p) return NULL;
    *logical = MmGetPhysicalAddress(p);
    if (dmaFits(d, *logical, length) && dmaAligned(d, *logical)) return p;
    MmFreeContiguousMemory(p);
    return NULL;
}

static BOOLEAN offsetWithin(PVOID base, ULONG size, PVOID address, PULONG offset)
{
    ULONG_PTR start = (ULONG_PTR)base, at = (ULONG_PTR)address;
    if (!base || at < start || at - start >= size) return FALSE;
    *offset = (ULONG)(at - start);
    return TRUE;
}

/* ------------------------------------------------------------- the exports */

NTSTATUS WKS_STREAMAPI StreamClassRegisterAdapter(PVOID argument1, PVOID argument2, WKS_INIT_DATA *data);

static NTSTATUS NTAPI dispatchCreate(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchCleanup(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchClose(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT fdo, PIRP irp);
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo);
static BOOLEAN startCompleteThread(struct STRM_DEV *d);
static VOID stopCompleteThread(struct STRM_DEV *d);
static VOID powerRundown(struct STRM_DEV *d);

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS WKS_STREAMAPI StreamClassRegisterAdapter(PVOID argument1, PVOID argument2, WKS_INIT_DATA *data)
{
    PDRIVER_OBJECT driver = argument1;
    STRM_DRIVER *ext;
    ULONG size;
    NTSTATUS status;
    (void)argument2;
    if (!driver || !data) return STATUS_INVALID_PARAMETER;
    if (data->HwInitializationDataSize < WKS_INIT_DATA_MINIMUM) return STATUS_REVISION_MISMATCH;
    if (!data->HwReceivePacket) return STATUS_INVALID_PARAMETER;
    status = IoAllocateDriverObjectExtension(driver, (PVOID)StreamClassRegisterAdapter, sizeof(*ext), (PVOID *)&ext);
    if (!NT_SUCCESS(status)) return status == STATUS_OBJECT_NAME_COLLISION ? status : STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(ext, sizeof(*ext));
    size = data->HwInitializationDataSize < sizeof(WKS_INIT_DATA) ? data->HwInitializationDataSize : sizeof(WKS_INIT_DATA);
    RtlCopyMemory(&ext->Init, data, size);
    ext->Init.HwInitializationDataSize = size;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    driver->MajorFunction[IRP_MJ_CREATE] = dispatchCreate;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatchCleanup;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatchClose;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = dispatchControl;
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = dispatchControl;
    driver->MajorFunction[IRP_MJ_PNP] = dispatchPnp;
    driver->MajorFunction[IRP_MJ_POWER] = dispatchPower;
    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = dispatchPass;
    return STATUS_SUCCESS;
}

VOID __cdecl StreamClassDeviceNotification(ULONG type, PVOID hwDeviceExtension, ...)
{
    STRM_DEV *d = devFromExt(hwDeviceExtension);
    WKS_SRB *srb = NULL;
    va_list args;
    if (!d) { note("a device notification for an extension the class did not give, ignored\n"); return; }
    if (type == WKS_DeviceRequestComplete) {
        va_start(args, hwDeviceExtension);
        srb = va_arg(args, WKS_SRB *);
        va_end(args);
    }
    if (inIrqCallback(d)) {
        if (type == WKS_DeviceRequestComplete && srb)
            irqAction(d, IRQ_DEVICE_DONE, NULL, NULL, srb, 0, NULL, NULL);
        else if (type == WKS_ReadyForNextDeviceRequest)
            irqAction(d, IRQ_DEVICE_READY, &d->Core.Cb, NULL, NULL, 0, NULL, NULL);
        return;
    }
    if (KeGetCurrentIrql() <= DISPATCH_LEVEL) WksDeviceNotify(&d->Core, type, srb);
}

VOID __cdecl StreamClassStreamNotification(ULONG type, WKS_STREAM_OBJECT *object, ...)
{
    WKS_STREAM *s = WksStreamFromObject(object);
    WKS_SRB *srb = NULL;
    STRM_DEV *d;
    va_list args;
    if (!s) { note("a stream notification for a stream the class did not give, ignored\n"); return; }
    if (type == WKS_StreamRequestComplete) {
        va_start(args, object);
        srb = va_arg(args, WKS_SRB *);
        va_end(args);
    }
    d = s->Device->PlatContext;
    if (inIrqCallback(d)) {
        if (type == WKS_StreamRequestComplete && srb)
            irqAction(d, IRQ_STREAM_DONE, NULL, s, srb, 0, NULL, NULL);
        else if (type == WKS_ReadyForNextStreamDataRequest || type == WKS_ReadyForNextStreamControlRequest)
            irqAction(d, (UCHAR)(type == WKS_ReadyForNextStreamDataRequest ? IRQ_DATA_READY : IRQ_CONTROL_READY),
                      &s->Cb, s, NULL, 0, NULL, NULL);
        return;
    }
    if (KeGetCurrentIrql() <= DISPATCH_LEVEL) WksStreamNotify(s, type, srb);
}

VOID WKS_STREAMAPI StreamClassCompleteRequestAndMarkQueueReady(WKS_SRB *srb)
{
    WKS_REQ *r = WksReqFromSrb(srb);
    STRM_DEV *d;
    if (!r) { note("a completion of an SRB the class did not give, ignored\n"); return; }
    d = r->Device->PlatContext;
    if (inIrqCallback(d)) irqAction(d, IRQ_DONE_READY, NULL, NULL, srb, 0, NULL, NULL);
    else if (KeGetCurrentIrql() <= DISPATCH_LEVEL) WksCompleteAndReady(srb);
}

VOID WKS_STREAMAPI StreamClassScheduleTimer(WKS_STREAM_OBJECT *object, PVOID hwDeviceExtension, ULONG microseconds,
                                            WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    STRM_DEV *d = devFromExt(hwDeviceExtension);
    WKS_CB *cb = d ? WksCbFor(&d->Core, object) : NULL;
    if (!cb) { note("a timer for an object the class did not give, ignored\n"); return; }
    if (inIrqCallback(d)) irqAction(d, IRQ_TIMER, cb, NULL, NULL, microseconds, routine, context);
    else if (KeGetCurrentIrql() <= DISPATCH_LEVEL) WksScheduleTimer(cb, microseconds, routine, context);
}

static BOOLEAN NTAPI queuePriorityAction(PVOID context)
{
    STRM_IRQ_ACTION *action = context;
    STRM_PLATCB *p = action->Holder->PlatDefer;
    InsertTailList(&p->Dev->IrqActions, &action->Link);
    return TRUE;
}

static VOID WKS_STREAMAPI submitPriority(PVOID context)
{
    STRM_IRQ_ACTION *action = context;
    STRM_PLATCB *p = action->Holder->PlatDefer;
    STRM_DEV *d = p->Dev;
    if (p->PriorityClosed) return;
    if (d->Interrupt) {
        /* Use the interrupt inbox for both callers, in one FIFO. The
         * queue lock keeps the stack entry owned here until it is read. */
        if (KeSynchronizeExecution(d->Interrupt, queuePriorityAction, action)) applyIrqActions(d);
    } else {
        WksCallAtPriority(action->Holder, action->Value, action->Routine, action->Context);
    }
}

VOID WKS_STREAMAPI StreamClassCallAtNewPriority(WKS_STREAM_OBJECT *object, PVOID hwDeviceExtension, ULONG priority,
                                                WKS_CONTEXT_ROUTINE routine, PVOID context)
{
    STRM_DEV *d = devFromExt(hwDeviceExtension);
    WKS_CB *cb = d ? WksCbFor(&d->Core, object) : NULL;
    STRM_IRQ_ACTION action;
    if (!cb) { note("a priority routine for an object the class did not give, ignored\n"); return; }
    if (!routine || priority > WKS_PRIORITY_LOW_TO_HIGH) return;
    if (inIrqCallback(d)) irqAction(d, IRQ_PRIORITY, cb, NULL, NULL, priority, routine, context);
    else if (KeGetCurrentIrql() <= DISPATCH_LEVEL) {
        RtlZeroMemory(&action, sizeof(action));
        action.Kind = IRQ_PRIORITY;
        action.Holder = cb;
        action.Value = priority;
        action.Routine = routine;
        action.Context = context;
        WksRunSerialized(&d->Core, submitPriority, &action);
    }
}

PVOID WKS_STREAMAPI StreamClassGetDmaBuffer(PVOID hwDeviceExtension)
{
    STRM_DEV *d = devFromExt(hwDeviceExtension);
    return d ? d->CommonDma : NULL;
}

PHYSICAL_ADDRESS WKS_STREAMAPI StreamClassGetPhysicalAddress(PVOID hwDeviceExtension,
    WKS_SRB *srb, PVOID address, ULONG type, PULONG length)
{
    STRM_DEV *d = devFromExt(hwDeviceExtension);
    PHYSICAL_ADDRESS result;
    ULONG offset, i, j, remaining;
    WKS_REQ *core;
    STRM_REQ *r;
    result.QuadPart = 0;
    if (!length) return result;
    *length = 0;
    if (!d || !address) return result;
    if (type == WKS_DMA_COMMON_BUFFER &&
        offsetWithin(d->CommonDma, d->Driver->Init.DmaBufferSize, address, &offset)) {
        result = d->CommonLogical;
        result.LowPart += offset;
        *length = d->Driver->Init.DmaBufferSize - offset;
    } else if (type == WKS_DMA_REQUEST_EXTENSION && d->Driver->Init.PerRequestExtensionSize) {
        STRM_EXTENSION op;
        op.Dev = d;
        op.Request = NULL;
        op.Address = address;
        if (!accessExtensions(&op)) return result;
        remaining = d->Driver->Init.PerRequestExtensionSize - op.Offset;
        i = PAGE_SIZE - ((ULONG_PTR)address & (PAGE_SIZE - 1));
        if (remaining > i) remaining = i;
        result = MmGetPhysicalAddress(address);
        if (dmaFits(d, result, remaining)) *length = remaining;
        else result.QuadPart = 0;
    } else if (type == WKS_DMA_SRB_DATA && (core = WksReqFromSrb(srb)) != NULL && core->Device == &d->Core) {
        r = (STRM_REQ *)core;
        for (i = 0; i < r->HeaderCount; ++i) {
            STRM_DATA *b = &r->Data[i];
            if (!b->Mdl || !offsetWithin(b->Mdl->MappedSystemVa, b->Length, address, &offset)) continue;
            for (j = 0; j < b->Elements; ++j) {
                const WKS_SCATTER_GATHER *segment = &r->Scatter[b->FirstElement + j];
                if (offset < segment->Length) {
                    result.QuadPart = segment->PhysicalAddress;
                    result.LowPart += offset;
                    *length = segment->Length - offset;
                    return result;
                }
                offset -= segment->Length;
            }
        }
    }
    return result;
}

/* A free build of the class: both are ignored (record 0033, section 3.4). */
VOID __cdecl StreamClassDebugPrint(ULONG level, PCHAR format, ...) { (void)level; (void)format; }
VOID WKS_STREAMAPI StreamClassDebugAssert(PCHAR file, ULONG line, PCHAR text, ULONG value)
{
    (void)file; (void)line; (void)text; (void)value;
}

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING registryPath) { (void)registryPath; return STATUS_SUCCESS; }

/* The image's entry: a library is never started as a driver of its own. */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    (void)driver; (void)registryPath;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------- AddDevice */

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    STRM_DRIVER *drv = IoGetDriverObjectExtension(driver, (PVOID)StreamClassRegisterAdapter);
    PDEVICE_OBJECT fdo;
    STRM_DEV *d;
    ULONG head;
    NTSTATUS status;
    if (!drv) return STATUS_INVALID_DEVICE_REQUEST;
    status = IoCreateDevice(driver, sizeof(STRM_FDOEXT), NULL, FILE_DEVICE_KS, 0, FALSE, &fdo);
    if (!NT_SUCCESS(status)) return status;
    head = round8(sizeof(STRM_DEV));
    d = alloc(head + sizeof(STRM_EXTHDR) + drv->Init.DeviceExtensionSize);
    if (!d) { IoDeleteDevice(fdo); return STATUS_INSUFFICIENT_RESOURCES; }
    d->Refs = 1;
    d->Fdo = fdo;
    d->FdoExt = fdo->DeviceExtension;
    RtlZeroMemory(d->FdoExt, sizeof(STRM_FDOEXT));
    d->FdoExt->Dev = d;
    d->Pdo = pdo;
    d->Driver = drv;
    KeInitializeSpinLock(&d->Lock);
    KeInitializeSpinLock(&d->StateLock);
    KeInitializeSpinLock(&d->ExtensionLock);
    KeInitializeEvent(&d->Teardown, SynchronizationEvent, TRUE);
    InitializeListHead(&d->Deferred);
    InitializeListHead(&d->PowerList);
    InitializeListHead(&d->PinList);
    InitializeListHead(&d->FilterList);
    KeInitializeTimer(&d->Tick);
    KeInitializeDpc(&d->TickDpc, tickDpc, d);
    KeInitializeDpc(&d->IrqDpc, interruptDpc, d);
    InitializeListHead(&d->IrqActions);
    InitializeListHead(&d->Extensions);
    d->ExtHeader = (STRM_EXTHDR *)((PUCHAR)d + head);
    d->ExtHeader->Dev = d;
    d->ExtHeader->Magic = WKS_DEVICE_MAGIC;
    d->Ext = d->ExtHeader + 1;
    WksDeviceInit(&d->Core, &platform, d, &drv->Init, d->Ext);
    d->Core.AllocatePriority = pAllocatePriority;
    d->Core.FreePriority = release;
    KeInitializeEvent(&d->CompleteEvent, SynchronizationEvent, FALSE);
    if (!platCbInit(&d->DevCb, &d->Core.Cb, fdo, d)) { devRelease(d); IoDeleteDevice(fdo); return STATUS_INSUFFICIENT_RESOURCES; }
    if (!startCompleteThread(d)) { devRelease(d); IoDeleteDevice(fdo); return STATUS_INSUFFICIENT_RESOURCES; }
    d->Lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    if (!d->Lower) { stopCompleteThread(d); devRelease(d); IoDeleteDevice(fdo); return STATUS_NO_SUCH_DEVICE; }
    fdo->Flags |= DO_DIRECT_IO;
    /* The stack's power flag, as the device below has it: the flags are to be
     * the same throughout the stack, and a driver never sets DO_POWER_PAGABLE
     * where a lower one has it clear (record 0033, section 3.3). */
    fdo->Flags |= d->Lower->Flags & DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static STRM_FDOEXT *extOf(PDEVICE_OBJECT fdo) { return fdo->DeviceExtension; }
/* For a request that cannot outlive the record: Plug and Play, which the
 * system does not send once the removal is done, power and system control
 * once admitted (enterPower), and requests on
 * a file object of the device, which holds a reference to the record. */
static STRM_DEV *devOf(PDEVICE_OBJECT fdo) { return extOf(fdo)->Dev; }

/* ------------------------------------------------------------- passing down */

static NTSTATUS NTAPI syncCompletion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS forwardSync(STRM_DEV *d, PIRP irp)
{
    KEVENT event;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, syncCompletion, &event, TRUE, TRUE, TRUE);
    if (IoCallDriver(d->Lower, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

static NTSTATUS passDown(STRM_DEV *d, PIRP irp)
{
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(d->Lower, irp);
}

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* IRP_MJ_SYSTEM_CONTROL, passed down: admitted as a power request is, the
 * record read only once admitted and the gate left once the driver below has
 * returned, so that the removal does not free the record or detach under it;
 * refused with STATUS_DELETE_PENDING once the removal has closed the gate. */
static NTSTATUS NTAPI dispatchPass(PDEVICE_OBJECT fdo, PIRP irp)
{
    STRM_FDOEXT *x = extOf(fdo);
    NTSTATUS status;
    if (!enterPower(x)) return complete(irp, STATUS_DELETE_PENDING, 0);
    status = passDown(x->Dev, irp);
    leavePower(x);
    return status;
}

/* ------------------------------------------------------------- the description */

static NTSTATUS buildPins(STRM_DEV *d, ULONG size)
{
    WKS_STREAM_HEADER *h = &d->Desc->StreamHeader;
    ULONG i, stride = h->SizeOfHwStreamInformation;
    if (stride < sizeof(WKS_STREAM_INFORMATION) || h->NumberOfStreams > MAX_STREAMS ||
        h->NumberOfStreams > (size - sizeof(WKS_STREAM_HEADER)) / stride) return STATUS_INVALID_PARAMETER;
    if (h->NumDevPropArrayEntries && !h->DevicePropertiesArray) return STATUS_INVALID_PARAMETER;
    d->PinCount = h->NumberOfStreams;
    d->Pins = alloc(sizeof(KSPIN_DESCRIPTOR) * (d->PinCount ? d->PinCount : 1));
    d->PinOpen = alloc(sizeof(ULONG) * (d->PinCount ? d->PinCount : 1));
    if (!d->Pins || !d->PinOpen) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < d->PinCount; ++i) {
        WKS_STREAM_INFORMATION *s = (WKS_STREAM_INFORMATION *)((PUCHAR)&d->Desc->StreamInfo + i * stride);
        KSPIN_DESCRIPTOR *p = &d->Pins[i];
        if ((s->NumberOfFormatArrayEntries && !s->StreamFormatsArray) ||
            (s->NumStreamPropArrayEntries && !s->StreamPropertiesArray)) return STATUS_INVALID_PARAMETER;
        p->InterfacesCount = 1;
        p->Interfaces = &standardInterface;
        p->MediumsCount = s->MediumsCount && s->Mediums ? s->MediumsCount : 1;
        p->Mediums = s->MediumsCount && s->Mediums ? (const KSPIN_MEDIUM *)s->Mediums : &standardMedium;
        p->DataRangesCount = s->NumberOfFormatArrayEntries;
        p->DataRanges = (const PKSDATARANGE *)s->StreamFormatsArray;
        p->DataFlow = (KSPIN_DATAFLOW)s->DataFlow;
        p->Communication = s->BridgeStream ? KSPIN_COMMUNICATION_BRIDGE : KSPIN_COMMUNICATION_SINK;
        p->Category = s->Category;
        p->Name = s->Name;
    }
    return STATUS_SUCCESS;
}

static WKS_STREAM_INFORMATION *streamInfo(STRM_DEV *d, ULONG id)
{
    return (WKS_STREAM_INFORMATION *)((PUCHAR)&d->Desc->StreamInfo + id * d->Desc->StreamHeader.SizeOfHwStreamInformation);
}

static VOID setInterfaces(STRM_DEV *d, BOOLEAN on)
{
    ULONG i;
    for (i = 0; i < d->LinkCount; ++i)
        if (d->Links[i].Buffer) IoSetDeviceInterfaceState(&d->Links[i], on);
}

static VOID dropInterfaces(STRM_DEV *d)
{
    ULONG i;
    setInterfaces(d, FALSE);
    for (i = 0; i < d->LinkCount; ++i) RtlFreeUnicodeString(&d->Links[i]);
    release(d->Links);
    d->Links = NULL;
    d->LinkCount = 0;
}

static VOID registerInterfaces(STRM_DEV *d)
{
    const KSTOPOLOGY *t = d->Desc->StreamHeader.Topology;
    UNICODE_STRING ref;
    ULONG i;
    if (!t || !t->CategoriesCount || !t->Categories) return;
    d->Links = alloc(sizeof(UNICODE_STRING) * t->CategoriesCount);
    if (!d->Links) return;
    d->LinkCount = t->CategoriesCount;
    RtlInitUnicodeString(&ref, referenceString);
    for (i = 0; i < t->CategoriesCount; ++i)
        if (!NT_SUCCESS(IoRegisterDeviceInterface(d->Pdo, &t->Categories[i], &ref, &d->Links[i])))
            d->Links[i].Buffer = NULL;
    setInterfaces(d, TRUE);
}

/* ------------------------------------------------------------- start and stop */

static BOOLEAN NTAPI closePriorityInbox(PVOID context)
{
    STRM_PLATCB *p = context;
    UCHAR i;
    p->PriorityClosed = TRUE;
    for (i = IRQ_PRIORITY; i <= IRQ_PRIORITY_SECOND; ++i) {
        PLIST_ENTRY link = &p->Actions[i].Link;
        if (link->Flink) { RemoveEntryList(link); link->Flink = NULL; }
    }
    return TRUE;
}

static VOID WKS_STREAMAPI closePriority(PVOID context)
{
    STRM_PLATCB *p = context;
    if (p->Dev->Interrupt) KeSynchronizeExecution(p->Dev->Interrupt, closePriorityInbox, p);
    else (void)closePriorityInbox(p);
}

static VOID drainCallbacks(STRM_PLATCB *p)
{
    WksRunSerialized(&p->Dev->Core, closePriority, p);
    WksDrain(p->Cb);
}

static VOID releaseHardware(STRM_DEV *d)
{
    PKINTERRUPT object = d->Interrupt;
    if (object) {
        STRM_IRQ_CALL call;
        call.Dev = d;
        call.Context = NULL;
        KeSynchronizeExecution(object, setInterruptEnabled, &call);
        while (d->IrqWork) pPause(d);
    }
    drainCallbacks(&d->DevCb);
    if (object) {
        KIRQL old, extensionIrql;
        KeAcquireSpinLock(&d->Lock, &old);
        d->Core.Invoke = NULL;
        d->Core.InvokePriority = NULL;
        d->Core.BeforeInitialize = NULL;
        KeAcquireSpinLock(&d->ExtensionLock, &extensionIrql);
        d->Interrupt = NULL;
        KeReleaseSpinLock(&d->ExtensionLock, extensionIrql);
        KeReleaseSpinLock(&d->Lock, old);
        IoDisconnectInterrupt(object);
    }
    if (d->Adapter) {
        const DMA_OPERATIONS *ops = d->Adapter->DmaOperations;
        while (d->DmaActive) pPause(d);
        if (d->CommonDma) {
            if (d->CommonContiguous) MmFreeContiguousMemory(d->CommonDma);
            else ops->FreeCommonBuffer(d->Adapter, d->Driver->Init.DmaBufferSize,
                                       d->CommonLogical, d->CommonDma, TRUE);
            d->CommonDma = NULL;
            d->CommonContiguous = FALSE;
        }
        ops->PutDmaAdapter(d->Adapter);
        d->Adapter = NULL;
    }
}

static NTSTATUS acquireDma(STRM_DEV *d, WKS_PORT_CONFIGURATION *config, BOOLEAN slave)
{
    const WKS_INIT_DATA *init = &d->Driver->Init;
    DEVICE_DESCRIPTION desc;
    const DMA_OPERATIONS *ops;
    ULONG registers;
    if (!init->BusMasterDMA && !init->DmaBufferSize) return STATUS_SUCCESS;
    if (slave && !init->BusMasterDMA) return STATUS_NOT_SUPPORTED;
    d->DmaAlignment = init->BufferAlignment ? init->BufferAlignment : 1;
    if (d->DmaAlignment & (d->DmaAlignment - 1)) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&desc, sizeof(desc));
    desc.Version = DEVICE_DESCRIPTION_VERSION;
    desc.Master = TRUE;
    desc.ScatterGather = init->BusMasterDMA;
    desc.Dma32BitAddresses = !init->Dma24BitAddresses;
    desc.InterfaceType = config->AdapterInterfaceType;
    desc.BusNumber = config->SystemIoBusNumber;
    desc.DmaChannel = config->DmaChannel;
    desc.MaximumLength = init->DmaBufferSize > 0x10000UL ? init->DmaBufferSize : 0x10000UL;
    d->Adapter = IoGetDmaAdapter(d->Pdo, &desc, &registers);
    if (!d->Adapter) return STATUS_INSUFFICIENT_RESOURCES;
    config->DmaAdapterObject = WkDmaGetLegacyAdapter(d->Adapter);
    if (!init->DmaBufferSize) return STATUS_SUCCESS;
    ops = d->Adapter->DmaOperations;
    d->CommonDma = ops->AllocateCommonBuffer(d->Adapter, init->DmaBufferSize, &d->CommonLogical, TRUE);
    if (d->CommonDma && (!dmaFits(d, d->CommonLogical, init->DmaBufferSize) ||
                         !dmaAligned(d, d->CommonLogical))) {
        ops->FreeCommonBuffer(d->Adapter, init->DmaBufferSize, d->CommonLogical, d->CommonDma, TRUE);
        d->CommonDma = NULL;
    }
    if (!d->CommonDma && init->Dma24BitAddresses) {
        d->CommonDma = allocateBelow(d, init->DmaBufferSize, &d->CommonLogical);
        d->CommonContiguous = d->CommonDma != NULL;
    }
    if (!d->CommonDma) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(d->CommonDma, init->DmaBufferSize);
    return STATUS_SUCCESS;
}

static NTSTATUS uninitialize(STRM_DEV *d)
{
    STRM_REQ *r = d->UninitializeRequest;
    NTSTATUS status;
    d->UninitializeRequest = NULL;
    status = deviceSrb(d, WKS_SRB_UNINITIALIZE_DEVICE, NULL, NULL, NULL, r);
    release(d->SurpriseRequest);
    d->SurpriseRequest = NULL;
    /* The device's timer and priority queue stayed usable until it was answered. */
    stopTick(d);
    releaseHardware(d);
    WksResetDeviceQueue(&d->Core);
    d->Started = FALSE;
    return status;
}

static NTSTATUS startDevice(STRM_DEV *d, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PCM_RESOURCE_LIST list = s->Parameters.StartDevice.AllocatedResourcesTranslated;
    WKS_PORT_CONFIGURATION *config;
    WKS_ACCESS_RANGE *ranges = NULL;
    STRM_REQ *request;
    ULONG count = 0, i, size;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR interrupt = NULL;
    BOOLEAN slave = FALSE;
    NTSTATUS status;
    const WKS_INIT_DATA *init = &d->Driver->Init;
    d->DmaLimit = init->Dma24BitAddresses ? 0x00ffffffUL : 0xffffffffUL;
    config = alloc(sizeof(*config));
    if (!config) return STATUS_INSUFFICIENT_RESOURCES;
    if (list && list->Count) {
        PCM_PARTIAL_RESOURCE_LIST partial = &list->List[0].PartialResourceList;
        ranges = alloc(sizeof(WKS_ACCESS_RANGE) * (partial->Count ? partial->Count : 1));
        if (!ranges) { release(config); return STATUS_INSUFFICIENT_RESOURCES; }
        config->SystemIoBusNumber = list->List[0].BusNumber;
        config->AdapterInterfaceType = list->List[0].InterfaceType;
        for (i = 0; i < partial->Count; ++i) {
            PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &partial->PartialDescriptors[i];
            if (r->Type == CmResourceTypePort || r->Type == CmResourceTypeMemory) {
                ranges[count].RangeStart = r->u.Generic.Start.QuadPart;
                ranges[count].RangeLength = r->u.Generic.Length;
                ranges[count].RangeInMemory = r->Type == CmResourceTypeMemory;
                ++count;
            } else if (r->Type == CmResourceTypeInterrupt) {
                interrupt = r;
                config->BusInterruptLevel = r->u.Interrupt.Level;
                config->BusInterruptVector = r->u.Interrupt.Vector;
                config->InterruptMode = (r->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
            } else if (r->Type == CmResourceTypeDma) {
                config->DmaChannel = r->u.Dma.Channel;
                slave = TRUE;
            }
        }
    } else {
        config->AdapterInterfaceType = Internal;
    }
    config->SizeOfThisPacket = sizeof(*config);
    config->HwDeviceExtension = d->Ext;
    config->ClassDeviceObject = d->Fdo;
    config->PhysicalDeviceObject = d->Lower;
    config->RealPhysicalDeviceObject = d->Pdo;
    config->NumberOfAccessRanges = count;
    config->AccessRanges = count ? ranges : NULL;
    config->Irp = irp;
    status = acquireDma(d, config, slave);
    if (!NT_SUCCESS(status)) goto failedHardware;
    if (interrupt && init->HwInterrupt) {
        PKINTERRUPT object;
        KIRQL old, level = (KIRQL)config->BusInterruptLevel;
        status = IoConnectInterrupt(&object, streamInterrupt, d, NULL, config->BusInterruptVector,
                                    level, level, (KINTERRUPT_MODE)config->InterruptMode,
                                    (BOOLEAN)(interrupt->ShareDisposition == CmResourceShareShared),
                                    interrupt->u.Interrupt.Affinity, FALSE);
        if (!NT_SUCCESS(status)) goto failedHardware;
        KeAcquireSpinLock(&d->ExtensionLock, &old);
        d->Interrupt = object;
        KeReleaseSpinLock(&d->ExtensionLock, old);
        config->InterruptObject = object;
        d->Core.InvokePriority = synchronizedCallback;
        if (d->Core.Sync) {
            d->EnableOnCallback = TRUE;
            d->Core.Invoke = synchronizedCallback;
        } else d->Core.BeforeInitialize = enableInitializeInterrupt;
    }
    d->DevCb.PriorityClosed = FALSE;
    WksResetDeviceQueue(&d->Core);
    /* Initialization commits the minidriver to an uninitialize callback. */
    d->UninitializeRequest = allocReq(d);
    if (!d->UninitializeRequest) { status = STATUS_INSUFFICIENT_RESOURCES; goto failedHardware; }
    d->SurpriseRequest = allocReq(d);
    if (!d->SurpriseRequest) {
        release(d->UninitializeRequest);
        d->UninitializeRequest = NULL;
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto failedHardware;
    }
    /* A minidriver may hold the first request until its timeout handler runs. */
    startTick(d);
    status = deviceSrb(d, WKS_SRB_INITIALIZE_DEVICE, config, NULL, NULL, NULL);
    size = config->StreamDescriptorSize;
    release(ranges);
    release(config);
    if (!NT_SUCCESS(status)) {
        release(d->UninitializeRequest);
        d->UninitializeRequest = NULL;
        release(d->SurpriseRequest);
        d->SurpriseRequest = NULL;
        stopTick(d);
        releaseHardware(d);
        WksResetDeviceQueue(&d->Core);
        return status;
    }
    if (size < sizeof(WKS_STREAM_HEADER) || size > MAX_DESCRIPTOR) { status = STATUS_INVALID_PARAMETER; goto failed; }
    d->Desc = alloc(size);
    if (!d->Desc) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    request = newReq(d, NULL, WKS_Q_DEVICE, WKS_SRB_GET_STREAM_INFO, NULL);
    if (!request) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    /* The DDK's SRB_GET_STREAM_INFO contract requires the minidriver to
     * verify that the buffer can hold the descriptor it intends to return. */
    request->Core.Srb.NumberOfBytesToTransfer = size;
    status = runDeviceSrb(request, d->Desc, NULL, NULL);
    if (NT_SUCCESS(status)) status = buildPins(d, size);
    if (!NT_SUCCESS(status)) goto failed;
    request = newReq(d, NULL, WKS_Q_DEVICE, WKS_SRB_INITIALIZATION_COMPLETE, NULL);
    if (!request) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    registerInterfaces(d);
    (void)runDeviceSrb(request, NULL, NULL, NULL);
    d->Started = TRUE;
    return STATUS_SUCCESS;
failed:
    uninitialize(d);
    freeDescription(d);
    return status;
failedHardware:
    release(ranges);
    release(config);
    releaseHardware(d);
    return status;
}

static VOID stopDevice(STRM_DEV *d)
{
    dropInterfaces(d);
    if (d->Started) uninitialize(d);
    freeDescription(d);
}

/* ------------------------------------------------------------- pins: closing */

static VOID filterFinish(STRM_FILTER *f);

static VOID teardownEnter(STRM_DEV *d) { KeWaitForSingleObject(&d->Teardown, Executive, KernelMode, FALSE, NULL); }
static VOID teardownLeave(STRM_DEV *d) { KeSetEvent(&d->Teardown, IO_NO_INCREMENT, FALSE); }
static VOID formatEnter(STRM_PIN *pin) { KeWaitForSingleObject(&pin->FormatLock, Executive, KernelMode, FALSE, NULL); }
static VOID formatLeave(STRM_PIN *pin) { KeSetEvent(&pin->FormatLock, IO_NO_INCREMENT, FALSE); }

/* Under Teardown: the stream's last SRBs back, SRB_CLOSE_STREAM, its holder drained. */
static VOID closeStream(STRM_PIN *pin)
{
    STRM_DEV *d = pin->Dev;
    KIRQL old;
    WksFailQueued(&d->Core, pin->Stream, STATUS_CANCELLED);
    WksCancelHeld(&d->Core, pin->Stream);
    while (WksStreamRequests(pin->Stream)) pPause(d);
    (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM, NULL, pin, pin->Filter->InstanceExt, pin->CloseRequest);
    pin->CloseRequest = NULL;
    drainCallbacks(pin->PlatCb);
    WksStreamRemove(pin->Stream);
    KeAcquireSpinLock(&d->StateLock, &old);
    if (d->PinOpen && pin->PinId < d->PinCount && d->PinOpen[pin->PinId]) --d->PinOpen[pin->PinId];
    KeReleaseSpinLock(&d->StateLock, old);
    pin->Dead = TRUE;
}

/* Under Teardown. */
static VOID pinFree(STRM_PIN *pin)
{
    STRM_DEV *d = pin->Dev;
    STRM_FILTER *f = pin->Filter;
    KIRQL old;
    KeAcquireSpinLock(&d->StateLock, &old);
    RemoveEntryList(&pin->Link);
    if (f) --f->Pins;
    KeReleaseSpinLock(&d->StateLock, old);
    if (pin->PlatCb && pin->PlatCb->Work) IoFreeWorkItem(pin->PlatCb->Work);
    release(pin->Stream);
    release(pin->Format);
    release(pin);
    if (f) filterFinish(f);
    devRelease(d);
}

/* Under Teardown: a filter is done once its own close has come and every pin
 * opened on it has been freed (record 0033, section 3.6); whichever of the
 * two comes last finishes it, once. */
static VOID filterFinish(STRM_FILTER *f)
{
    STRM_DEV *d = f->Dev;
    KIRQL old;
    BOOLEAN done;
    KeAcquireSpinLock(&d->StateLock, &old);
    done = f->Closed && !f->Pins && !f->Finishing;
    if (done) f->Finishing = TRUE;
    KeReleaseSpinLock(&d->StateLock, old);
    if (!done) return;
    /* Dead: removal has sent its SRB_CLOSE_DEVICE_INSTANCE already. */
    if (f->InstanceOpen && !f->Dead) {
        STRM_REQ *request = f->CloseRequest;
        f->CloseRequest = NULL;
        (void)deviceSrb(d, WKS_SRB_CLOSE_DEVICE_INSTANCE, NULL, NULL, f->InstanceExt, request);
    }
    f->Dead = TRUE;
    InterlockedDecrement(&d->OpenFilters);
    KeAcquireSpinLock(&d->StateLock, &old);
    RemoveEntryList(&f->Link);
    KeReleaseSpinLock(&d->StateLock, old);
    release(f->InstanceExt);
    release(f);
    devRelease(d);
}

/* ------------------------------------------------------------- removal and power */

/* Under Teardown: no close runs meanwhile, so every pin and filter on the
 * lists stays until this returns. */
static VOID closeEverything(STRM_DEV *d)
{
    KIRQL old;
    for (;;) {
        PLIST_ENTRY l;
        STRM_PIN *pin = NULL;
        KeAcquireSpinLock(&d->StateLock, &old);
        for (l = d->PinList.Flink; l != &d->PinList; l = l->Flink) {
            STRM_PIN *p = CONTAINING_RECORD(l, STRM_PIN, Link);
            if (!p->Dead) { pin = p; break; }
        }
        KeReleaseSpinLock(&d->StateLock, old);
        if (!pin) break;
        closeStream(pin);
    }
    for (;;) {
        PLIST_ENTRY l;
        STRM_FILTER *f = NULL;
        KeAcquireSpinLock(&d->StateLock, &old);
        for (l = d->FilterList.Flink; l != &d->FilterList; l = l->Flink) {
            STRM_FILTER *x = CONTAINING_RECORD(l, STRM_FILTER, Link);
            if (!x->Dead) { f = x; break; }
        }
        KeReleaseSpinLock(&d->StateLock, old);
        if (!f) break;
        /* The filter's record stays: its own close frees it. */
        if (f->InstanceOpen) {
            (void)deviceSrb(d, WKS_SRB_CLOSE_DEVICE_INSTANCE, NULL, NULL, f->InstanceExt, f->CloseRequest);
            f->CloseRequest = NULL;
        }
        f->Dead = TRUE;
    }
}

static NTSTATUS NTAPI dispatchPnp(PDEVICE_OBJECT fdo, PIRP irp)
{
    STRM_DEV *d = devOf(fdo);
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE:
        status = forwardSync(d, irp);
        if (NT_SUCCESS(status)) status = isGone(d) ? STATUS_DELETE_PENDING : startDevice(d, irp);
        return complete(irp, status, 0);
    case IRP_MN_QUERY_STOP_DEVICE:
    case IRP_MN_QUERY_REMOVE_DEVICE:
        if (d->OpenFilters) return complete(irp, STATUS_DEVICE_BUSY, 0);
        irp->IoStatus.Status = STATUS_SUCCESS;
        return passDown(d, irp);
    case IRP_MN_STOP_DEVICE:
        stopDevice(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
        return passDown(d, irp);
    case IRP_MN_SURPRISE_REMOVAL:
        markGone(d);
        setInterfaces(d, FALSE);
        WksFailQueued(&d->Core, NULL, STATUS_DEVICE_REMOVED);
        if (d->Started && d->SurpriseRequest) {
            STRM_REQ *r = d->SurpriseRequest;
            d->SurpriseRequest = NULL;
            (void)deviceSrb(d, WKS_SRB_SURPRISE_REMOVAL, NULL, NULL, NULL, r);
        }
        irp->IoStatus.Status = STATUS_SUCCESS;
        return passDown(d, irp);
    case IRP_MN_REMOVE_DEVICE:
        markGone(d);
        /* Every create, control and cleanup already admitted ends first, and
         * every power request handed to the thread, which may be sending the
         * minidriver an SRB or the driver below the request. */
        while (d->FdoExt->Active) pPause(d);
        powerRundown(d);
        teardownEnter(d);
        if (d->Started) closeEverything(d);
        stopDevice(d);
        teardownLeave(d);
        irp->IoStatus.Status = STATUS_SUCCESS;
        status = passDown(d, irp);
        IoDetachDevice(d->Lower);
        IoDeleteDevice(fdo);
        stopCompleteThread(d);              /* every stream is closed: no IRP of the device is left to it but those listed */
        devRelease(d);
        return status;
    default: {
        STRM_REQ *r = newReq(d, NULL, WKS_Q_DEVICE, WKS_SRB_UNKNOWN_DEVICE_COMMAND, NULL);
        if (r) {
            r->Core.Srb.Irp = irp;
            (void)runSync(r);
            reqRelease(r);
        }
        return passDown(d, irp);
    }
    }
}

static NTSTATUS changePower(STRM_DEV *d, DEVICE_POWER_STATE state)
{
    NTSTATUS status = STATUS_SUCCESS;
    if (d->Started)
        status = deviceSrb(d, WKS_SRB_CHANGE_POWER_STATE, (PVOID)(ULONG_PTR)state, NULL, NULL, NULL);
    if (!NT_SUCCESS(status) && status != STATUS_NOT_IMPLEMENTED) note("SRB_CHANGE_POWER_STATE failed\n");
    return status;
}

/* A started device's device set-power request, in the device's thread at
 * PASSIVE_LEVEL (record 0033, section 3.3). To D0: passed down and waited
 * for, and only a power-up the driver below carried out is told to the
 * minidriver and to the power manager; one it failed is completed with its
 * status and nothing else. To a lower state: the minidriver first, then the
 * power manager, then passed down. */
/* A request this dispatch marked pending is passed down in a stack location
 * of its own: one shared by skipping would carry the pending mark to the
 * driver below (the DDK's page of IoSkipCurrentIrpStackLocation). */
static VOID passPending(STRM_DEV *d, PIRP irp)
{
    IoCopyCurrentIrpStackLocationToNext(irp);
    (void)PoCallDriver(d->Lower, irp);
}

static VOID powerJob(STRM_DEV *d, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    POWER_STATE state = s->Parameters.Power.State;
    NTSTATUS status;
    if (state.DeviceState == PowerDeviceD0) {
        KEVENT event;
        KeInitializeEvent(&event, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, syncCompletion, &event, TRUE, TRUE, TRUE);
        if (PoCallDriver(d->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        if (NT_SUCCESS(irp->IoStatus.Status)) {
            changePower(d, state.DeviceState);
            PoSetPowerState(d->Fdo, DevicePowerState, state);
        }
        PoStartNextPowerIrp(irp);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return;
    }
    status = changePower(d, state.DeviceState);
    if (status == STATUS_IO_DEVICE_ERROR) {
        PoStartNextPowerIrp(irp);
        (void)complete(irp, status, 0);
        return;
    }
    PoSetPowerState(d->Fdo, DevicePowerState, state);
    PoStartNextPowerIrp(irp);
    passPending(d, irp);
}

/* Done with a listed power request: the removal may go on. */
static VOID powerDone(STRM_DEV *d)
{
    KIRQL old;
    KeAcquireSpinLock(&d->StateLock, &old);
    --d->PowerPending;
    KeReleaseSpinLock(&d->StateLock, old);
}

/* At removal: no power dispatch is admitted from here, those admitted are
 * waited out (each has listed its request or passed it down when it leaves),
 * and then the requests listed, before the device is uninitialized and
 * detached. */
static VOID powerRundown(STRM_DEV *d)
{
    KIRQL old;
    LONG left;
    (void)InterlockedExchange(&d->FdoExt->PowerClosed, 1);
    while (d->FdoExt->PowerActive) pPause(d);
    for (;;) {
        KeAcquireSpinLock(&d->StateLock, &old);
        left = d->PowerPending;
        KeReleaseSpinLock(&d->StateLock, old);
        if (!left) break;
        pPause(d);
    }
}

/* A device set-power request of a started device waits for the minidriver's
 * SRB and, going to D0, for the driver below; it may come at DISPATCH_LEVEL
 * (a stack without DO_POWER_PAGABLE, an inrush device, a power policy owner's
 * request from a completion routine), and on Windows 95 it comes in the one
 * thread that runs every work item, in which a minidriver's Low routine would
 * then never run. So it is marked pending and carried out by the device's own
 * thread, at PASSIVE_LEVEL: a power-up it completes there, as Windows 98
 * asks ("Windows 98/Me drivers must not complete power IRPs at IRQL
 * DISPATCH_LEVEL"); a power-down it passes down from there, for the driver
 * below to complete. The system sends one such request per device at a time.
 * Every power dispatch is admitted before it reads the device record and
 * leaves only once it has listed or passed down its request; one that comes
 * once the removal has closed the gate touches nothing of the device and is
 * completed with STATUS_DELETE_PENDING, as a driver whose remove lock is
 * taken refuses it (record 0033, sections 3.3 and 3.11). */
static NTSTATUS NTAPI dispatchPower(PDEVICE_OBJECT fdo, PIRP irp)
{
    STRM_FDOEXT *x = extOf(fdo);
    STRM_DEV *d;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    if (!enterPower(x)) {
        PoStartNextPowerIrp(irp);
        return complete(irp, STATUS_DELETE_PENDING, 0);
    }
    d = x->Dev;
    if (s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState && d->Started) {
        KIRQL old;
        IoMarkIrpPending(irp);
        KeAcquireSpinLock(&d->StateLock, &old);
        ++d->PowerPending;
        InsertTailList(&d->PowerList, &irp->Tail.Overlay.ListEntry);
        /* Signalled under the lock, as finishIrp signals (section 3.11). */
        KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&d->StateLock, old);
        leavePower(x);
        return STATUS_PENDING;
    }
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    status = PoCallDriver(d->Lower, irp);
    leavePower(x);
    return status;
}

/* ------------------------------------------------------------- a caller's buffers */

/* Locks a buffer and maps it (record 0033, section 3.10). For a kernel caller
 * with nolock, the address is used as given and no MDL is made. */
static NTSTATUS takeBuffer(KPROCESSOR_MODE mode, PVOID address, ULONG length, BOOLEAN deviceWrites, STRM_DATA *out)
{
    PMDL mdl;
    PVOID va;
    RtlZeroMemory(out, sizeof(*out));
    if (!length) return STATUS_SUCCESS;
    if (!address) return STATUS_INVALID_USER_BUFFER;
    if (mode != KernelMode && ((ULONG_PTR)address >= USER_LIMIT || length > USER_LIMIT - (ULONG_PTR)address))
        return STATUS_INVALID_USER_BUFFER;
    mdl = IoAllocateMdl(address, length, FALSE, FALSE, NULL);
    if (!mdl) return STATUS_INSUFFICIENT_RESOURCES;
    MmProbeAndLockPages(mdl, mode, deviceWrites ? IoWriteAccess : IoReadAccess);
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) { IoFreeMdl(mdl); return STATUS_INVALID_USER_BUFFER; }
    va = MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
    if (!va) { MmUnlockPages(mdl); IoFreeMdl(mdl); return STATUS_INSUFFICIENT_RESOURCES; }
    out->Mdl = mdl;
    out->Length = length;
    return STATUS_SUCCESS;
}

static PVOID bufferAddress(const STRM_DATA *b) { return b->Mdl ? b->Mdl->MappedSystemVa : NULL; }

static VOID giveBuffer(STRM_DATA *b)
{
    if (!b->Mdl) return;
    if (b->Mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA)
        MmUnmapLockedPages(b->Mdl->MappedSystemVa, b->Mdl);
    MmUnlockPages(b->Mdl);
    IoFreeMdl(b->Mdl);
    RtlZeroMemory(b, sizeof(*b));
}

/* Both hosted DMA backends deliver the list before returning success.
 * Keep each mapping until completion and convert into the stream ABI's
 * compact format, which differs from DMA_OPERATIONS' element layout. */
static VOID NTAPI receiveMapping(PDEVICE_OBJECT device, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    (void)device; (void)irp;
    ((STRM_DATA *)context)->Mapping = list;
}

static BOOLEAN usableMapping(STRM_DEV *d, STRM_DATA *b)
{
    ULONG i, left = b->Length;
    for (i = 0; i < b->Mapping->NumberOfElements; ++i) {
        const SCATTER_GATHER_ELEMENT *e = &b->Mapping->Elements[i];
        if (e->Length > left || !dmaFits(d, e->Address, e->Length)) return FALSE;
        left -= e->Length;
    }
    return !left && dmaAligned(d, b->Mapping->Elements[0].Address);
}

static VOID giveMappings(STRM_REQ *r, BOOLEAN copy)
{
    const DMA_OPERATIONS *ops = r->Dev->Adapter->DmaOperations;
    ULONG i;
    for (i = 0; i < r->HeaderCount; ++i) {
        STRM_DATA *b = &r->Data[i];
        if (b->Mapping) {
            /* An unsubmitted or failed read has no device data to copy back. */
            ops->PutScatterGatherList(r->Dev->Adapter, b->Mapping, (BOOLEAN)(r->Write || !copy));
            b->Mapping = NULL;
        }
        if (b->Bounce) {
            if (copy && !r->Write) {
                PKSSTREAM_HEADER h = (PKSSTREAM_HEADER)((PUCHAR)r->Headers + i * r->HeaderSize);
                ULONG used = h->DataUsed < b->Length ? h->DataUsed : b->Length;
                RtlCopyMemory(bufferAddress(b), b->Bounce, used);
            }
            MmFreeContiguousMemory(b->Bounce);
            b->Bounce = NULL;
        }
    }
    release(r->Scatter);
    r->Scatter = NULL;
}

static NTSTATUS makeMappings(STRM_REQ *r)
{
    STRM_DEV *d = r->Dev;
    const DMA_OPERATIONS *ops = d->Adapter->DmaOperations;
    ULONG i, j, pages = 0, count = 0;
    NTSTATUS status;
    for (i = 0; i < r->HeaderCount; ++i) {
        STRM_DATA *b = &r->Data[i];
        ULONG pageCount;
        if (!b->Mdl) continue;
        pageCount = 1 + ((b->Length - 1) >> PAGE_SHIFT) +
                    ((b->Mdl->ByteOffset + ((b->Length - 1) & (PAGE_SIZE - 1))) >= PAGE_SIZE);
        if (pages > 0xffffffffUL - pageCount) return STATUS_INVALID_BUFFER_SIZE;
        pages += pageCount;
        status = ops->GetScatterGatherList(d->Adapter, d->Fdo, b->Mdl, MmGetMdlVirtualAddress(b->Mdl),
                                          b->Length, receiveMapping, b, r->Write);
        if (!NT_SUCCESS(status)) return status;
        if (!b->Mapping) return STATUS_UNSUCCESSFUL;
        b->FirstElement = count;
        if (usableMapping(d, b)) {
            b->Elements = b->Mapping->NumberOfElements;
        } else {
            /* Early NT HALs can describe a PCI mapping above the device's
             * ceiling. Bounce it in addressable memory before issuing the SRB. */
            ops->PutScatterGatherList(d->Adapter, b->Mapping, TRUE);
            b->Mapping = NULL;
            if (KeGetCurrentIrql() > APC_LEVEL) return STATUS_CONFLICTING_ADDRESSES;
            b->Bounce = allocateBelow(d, b->Length, &b->BounceLogical);
            if (!b->Bounce) return STATUS_INSUFFICIENT_RESOURCES;
            /* Seed short reads, as the VMM adapter does for bounced pages. */
            RtlCopyMemory(b->Bounce, bufferAddress(b), b->Length);
            b->Elements = 1;
        }
        if (count > 0xffffffffUL - b->Elements) return STATUS_INVALID_BUFFER_SIZE;
        count += b->Elements;
    }
    if (count) {
        if (count > 0xffffffffUL / sizeof(*r->Scatter)) return STATUS_INVALID_BUFFER_SIZE;
        r->Scatter = alloc(count * sizeof(*r->Scatter));
        if (!r->Scatter) return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (i = 0; i < r->HeaderCount; ++i) {
        STRM_DATA *b = &r->Data[i];
        for (j = 0; j < b->Elements; ++j) {
            WKS_SCATTER_GATHER *e = &r->Scatter[b->FirstElement + j];
            if (b->Bounce) {
                e->PhysicalAddress = b->BounceLogical.QuadPart;
                e->Length = b->Length;
            } else {
                e->PhysicalAddress = b->Mapping->Elements[j].Address.QuadPart;
                e->Length = b->Mapping->Elements[j].Length;
            }
        }
    }
    r->Core.Srb.ScatterGatherBuffer = r->Scatter;
    r->Core.Srb.NumberOfPhysicalPages = pages;
    r->Core.Srb.NumberOfScatterGatherElements = count;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------- the filter and pins: create */

static BOOLEAN filterName(PUNICODE_STRING name)
{
    UNICODE_STRING ref, given;
    if (!name->Length) return TRUE;
    if (name->Length < sizeof(WCHAR) || name->Buffer[0] != L'\\') return FALSE;
    given.Buffer = name->Buffer + 1;
    given.Length = given.MaximumLength = (USHORT)(name->Length - sizeof(WCHAR));
    RtlInitUnicodeString(&ref, referenceString);
    return RtlEqualUnicodeString(&given, &ref, TRUE);
}

static NTSTATUS openFilter(STRM_DEV *d, PFILE_OBJECT file)
{
    STRM_FILTER *f = alloc(sizeof(*f));
    ULONG size = d->Driver->Init.FilterInstanceExtensionSize;
    KIRQL old;
    if (!f) return STATUS_INSUFFICIENT_RESOURCES;
    f->Type = OBJ_FILTER;
    f->Dev = d;
    if (size) {
        NTSTATUS status;
        f->InstanceExt = alloc(size);
        if (!f->InstanceExt) { release(f); return STATUS_INSUFFICIENT_RESOURCES; }
        f->CloseRequest = allocReq(d);
        status = f->CloseRequest ? deviceSrb(d, WKS_SRB_OPEN_DEVICE_INSTANCE, NULL, NULL, f->InstanceExt, NULL) :
                                  STATUS_INSUFFICIENT_RESOURCES;
        if (!NT_SUCCESS(status)) {
            if (f->CloseRequest) release(f->CloseRequest);
            release(f->InstanceExt);
            release(f);
            return status;
        }
        f->InstanceOpen = TRUE;
    }
    devRef(d);
    InterlockedIncrement(&d->OpenFilters);
    KeAcquireSpinLock(&d->StateLock, &old);
    InsertTailList(&d->FilterList, &f->Link);
    KeReleaseSpinLock(&d->StateLock, old);
    file->FsContext = f;
    return STATUS_SUCCESS;
}

static NTSTATUS openPin(STRM_DEV *d, STRM_FILTER *f, PIRP irp, PFILE_OBJECT file)
{
    PKSPIN_CONNECT connect = NULL;
    PKSDATAFORMAT format;
    WKS_STREAM_INFORMATION *info;
    STRM_PIN *pin;
    ULONG head, extSize = d->Driver->Init.PerStreamExtensionSize;
    NTSTATUS status;
    BOOLEAN opened;
    KIRQL old;
    status = KsValidateConnectRequest(irp, d->PinCount, d->Pins, &connect);
    if (!NT_SUCCESS(status)) return status;
    format = (PKSDATAFORMAT)(connect + 1);
    info = streamInfo(d, connect->PinId);
    KeAcquireSpinLock(&d->StateLock, &old);
    if (d->PinOpen[connect->PinId] >= info->NumberOfPossibleInstances) status = STATUS_TOO_MANY_NODES;
    else ++d->PinOpen[connect->PinId];
    KeReleaseSpinLock(&d->StateLock, old);
    if (!NT_SUCCESS(status)) { ExFreePool(connect); return status; }
    pin = alloc(sizeof(*pin));
    head = round8(sizeof(WKS_STREAM)) + round8(sizeof(STRM_PLATCB));
    if (pin) pin->Stream = alloc(head + extSize);
    if (pin && pin->Stream) pin->Format = alloc(format->FormatSize);
    if (!pin || !pin->Stream || !pin->Format) { status = STATUS_INSUFFICIENT_RESOURCES; goto undo; }
    RtlCopyMemory(pin->Format, format, format->FormatSize);
    pin->Type = OBJ_PIN;
    pin->Dev = d;
    pin->Filter = f;
    pin->PinId = connect->PinId;
    pin->LastState = KSSTATE_STOP;
    KeInitializeEvent(&pin->FormatLock, SynchronizationEvent, TRUE);
    pin->PlatCb = (STRM_PLATCB *)((PUCHAR)pin->Stream + round8(sizeof(WKS_STREAM)));
    pin->Stream->Object.SizeOfThisPacket = sizeof(WKS_STREAM_OBJECT);
    pin->Stream->Object.StreamNumber = connect->PinId;
    pin->Stream->Object.HwStreamExtension = extSize ? (PUCHAR)pin->Stream + head : NULL;
    pin->Stream->Object.HwDeviceExtension = d->Ext;
    pin->Stream->Context = pin;
    WksStreamInit(&d->Core, pin->Stream);
    if (!platCbInit(pin->PlatCb, &pin->Stream->Cb, d->Fdo, d)) { WksStreamRemove(pin->Stream); status = STATUS_INSUFFICIENT_RESOURCES; goto undo; }
    pin->CloseRequest = allocReq(d);
    status = pin->CloseRequest ? deviceSrb(d, WKS_SRB_OPEN_STREAM, pin->Format, pin, f->InstanceExt, NULL) :
                                STATUS_INSUFFICIENT_RESOURCES;
    opened = NT_SUCCESS(status);
    if (opened && (!pin->Stream->Object.ReceiveDataPacket || !pin->Stream->Object.ReceiveControlPacket))
        status = STATUS_INVALID_DEVICE_REQUEST;
    else if (opened && (pin->Stream->Object.Allocator ||
                        (pin->Stream->Object.Dma && (!d->Adapter || !d->Driver->Init.BusMasterDMA))))
        status = STATUS_NOT_SUPPORTED;
    if (!NT_SUCCESS(status)) {
        /* A stream the minidriver opened and the class refuses is closed
         * again, whatever routines it set (record 0033, section 3.6); one
         * whose open the minidriver failed was never opened, and gets no close. */
        if (opened) (void)deviceSrb(d, WKS_SRB_CLOSE_STREAM, NULL, pin, f->InstanceExt, pin->CloseRequest);
        else if (pin->CloseRequest) release(pin->CloseRequest);
        drainCallbacks(pin->PlatCb);
        WksStreamRemove(pin->Stream);
        goto undo;
    }
    ExFreePool(connect);
    devRef(d);
    KeAcquireSpinLock(&d->StateLock, &old);
    ++f->Pins;
    InsertTailList(&d->PinList, &pin->Link);
    KeReleaseSpinLock(&d->StateLock, old);
    file->FsContext = pin;
    return STATUS_SUCCESS;
undo:
    KeAcquireSpinLock(&d->StateLock, &old);
    --d->PinOpen[connect->PinId];
    KeReleaseSpinLock(&d->StateLock, old);
    ExFreePool(connect);
    if (pin) {
        if (pin->PlatCb && pin->PlatCb->Work) IoFreeWorkItem(pin->PlatCb->Work);
        release(pin->Stream);
        release(pin->Format);
        release(pin);
    }
    return status;
}

/* A create holds no file object of the device yet: it is counted in on the
 * FDO's extension before it reads the record, which a removal finished
 * meanwhile may have freed. */
static NTSTATUS NTAPI dispatchCreate(PDEVICE_OBJECT fdo, PIRP irp)
{
    STRM_FDOEXT *x = extOf(fdo);
    STRM_DEV *d;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT file = s->FileObject;
    NTSTATUS status;
    if (!enterActive(x)) return complete(irp, STATUS_DEVICE_REMOVED, 0);
    d = x->Dev;
    if (!d->Started || !file) { leaveActive(x); return complete(irp, STATUS_DEVICE_NOT_READY, 0); }
    if (file->RelatedFileObject && file->RelatedFileObject->FsContext &&
        *(ULONG *)file->RelatedFileObject->FsContext == OBJ_FILTER)
        status = openPin(d, file->RelatedFileObject->FsContext, irp, file);
    else if (!file->RelatedFileObject && filterName(&file->FileName))
        status = openFilter(d, file);
    else
        status = STATUS_OBJECT_NAME_NOT_FOUND;
    leaveActive(x);
    return complete(irp, status, 0);
}

static NTSTATUS controlSrb(STRM_PIN *pin, ULONG command, ULONG value, PVOID pointer, PULONG actual);

static NTSTATUS NTAPI dispatchCleanup(PDEVICE_OBJECT fdo, PIRP irp)
{
    PFILE_OBJECT file = IoGetCurrentIrpStackLocation(irp)->FileObject;
    STRM_PIN *pin = file ? file->FsContext : NULL;
    (void)fdo;
    if (pin && pin->Type == OBJ_PIN && !pin->Dead && enterActive(pin->Dev->FdoExt)) {
        STRM_DEV *d = pin->Dev;
        pin->Closing = TRUE;
        WksFailQueued(&d->Core, pin->Stream, STATUS_CANCELLED);
        WksCancelHeld(&d->Core, pin->Stream);
        if (pin->LastState != KSSTATE_STOP) {
            (void)controlSrb(pin, WKS_SRB_SET_STREAM_STATE, KSSTATE_STOP, NULL, NULL);
            pin->LastState = KSSTATE_STOP;
        }
        leaveActive(d->FdoExt);
    }
    return complete(irp, STATUS_SUCCESS, 0);
}

static NTSTATUS NTAPI dispatchClose(PDEVICE_OBJECT fdo, PIRP irp)
{
    PFILE_OBJECT file = IoGetCurrentIrpStackLocation(irp)->FileObject;
    PVOID context = file ? file->FsContext : NULL;
    (void)fdo;
    if (context && *(ULONG *)context == OBJ_PIN) {
        STRM_PIN *pin = context;
        STRM_DEV *d = pin->Dev;
        devRef(d);                          /* the pin's own reference goes in pinFree */
        teardownEnter(d);
        if (!pin->Dead) closeStream(pin);
        pinFree(pin);
        teardownLeave(d);
        devRelease(d);
    } else if (context && *(ULONG *)context == OBJ_FILTER) {
        STRM_FILTER *f = context;
        STRM_DEV *d = f->Dev;
        KIRQL old;
        devRef(d);
        teardownEnter(d);
        KeAcquireSpinLock(&d->StateLock, &old);
        f->Closed = TRUE;
        KeReleaseSpinLock(&d->StateLock, old);
        filterFinish(f);
        teardownLeave(d);
        devRelease(d);
    }
    return complete(irp, STATUS_SUCCESS, 0);
}

/* ------------------------------------------------------------- properties */

static NTSTATUS controlSrb(STRM_PIN *pin, ULONG command, ULONG value, PVOID pointer, PULONG actual)
{
    STRM_REQ *r = newReq(pin->Dev, pin, WKS_Q_CONTROL, command, NULL);
    NTSTATUS status;
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    if (pointer) r->Core.Srb.CommandData.Pointer = pointer;
    else r->Core.Srb.CommandData.Value = value;
    status = runSync(r);
    if (actual) *actual = r->Core.Srb.NumberOfBytesToTransfer;
    if (command == WKS_SRB_GET_STREAM_STATE && actual) *actual = r->Core.Srb.CommandData.Value;
    reqRelease(r);
    return status;
}

typedef struct {
    PIRP Irp;
    PKSPROPERTY Property;
    ULONG InputLength;
    PVOID Output;
    ULONG OutputLength;
    ULONG_PTR Information;
    BOOLEAN ReportRequiredSize;
} PROP;

static const KSPROPERTY_ITEM *findItem(const KSPROPERTY_SET *sets, ULONG count, const KSPROPERTY *p, PULONG index)
{
    ULONG i, j;
    for (i = 0; i < count; ++i) {
        if (!sets[i].Set || !IsEqualGUID(sets[i].Set, &p->Set)) continue;
        for (j = 0; j < sets[i].PropertiesCount; ++j)
            if (sets[i].PropertyItem && sets[i].PropertyItem[j].PropertyId == p->Id) { *index = i; return &sets[i].PropertyItem[j]; }
        return NULL;
    }
    return NULL;
}

/* Basic support answered from the item (record 0033, section 3.6). */
static NTSTATUS basicSupport(const KSPROPERTY_ITEM *item, PROP *r)
{
    ULONG flags = (item->GetPropertyHandler ? KSPROPERTY_TYPE_GET : 0) | (item->SetPropertyHandler ? KSPROPERTY_TYPE_SET : 0);
    ULONG total = sizeof(KSPROPERTY_DESCRIPTION), i;
    const KSPROPERTY_VALUES *v = item->Values;
    if (!r->OutputLength) { r->Information = sizeof(ULONG); return STATUS_BUFFER_OVERFLOW; }
    if (r->OutputLength < sizeof(KSPROPERTY_DESCRIPTION)) {
        if (r->OutputLength < sizeof(ULONG)) return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)r->Output = flags;
        r->Information = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    if (v) for (i = 0; i < v->MembersListCount; ++i) {
        /* Each list: its header, then MembersCount members of MembersSize bytes. */
        const KSPROPERTY_MEMBERSHEADER *m = &v->MembersList[i].MembersHeader;
        ULONG bytes;
        if (m->MembersCount && m->MembersSize > (MAX_OUTPUT / m->MembersCount)) return STATUS_INVALID_PARAMETER;
        bytes = m->MembersSize * m->MembersCount;
        if (total > MAX_OUTPUT - sizeof(*m) || bytes > MAX_OUTPUT - sizeof(*m) - total) return STATUS_INVALID_PARAMETER;
        total += sizeof(*m) + bytes;
    }
    {
        PKSPROPERTY_DESCRIPTION desc = r->Output;
        desc->AccessFlags = flags;
        desc->DescriptionSize = total;
        if (v) { desc->PropTypeSet = v->PropTypeSet; desc->MembersListCount = v->MembersListCount; }
        else { RtlZeroMemory(&desc->PropTypeSet, sizeof(desc->PropTypeSet)); desc->MembersListCount = 0; }
        desc->Reserved = 0;
        r->Information = sizeof(*desc);
        if (v && r->OutputLength >= total) {
            PUCHAR at = (PUCHAR)(desc + 1);
            for (i = 0; i < v->MembersListCount; ++i) {
                const KSPROPERTY_MEMBERSLIST *m = &v->MembersList[i];
                RtlCopyMemory(at, &m->MembersHeader, sizeof(m->MembersHeader));
                at += sizeof(m->MembersHeader);
                if (m->MembersHeader.MembersSize * m->MembersHeader.MembersCount)
                    RtlCopyMemory(at, m->Members, m->MembersHeader.MembersSize * m->MembersHeader.MembersCount);
                at += m->MembersHeader.MembersSize * m->MembersHeader.MembersCount;
            }
            r->Information = total;
        }
    }
    return STATUS_SUCCESS;
}

/* A property of the minidriver's tables: the device's (pin NULL) or a stream's. */
static NTSTATUS minidriverProperty(STRM_DEV *d, STRM_PIN *pin, PROP *r)
{
    const KSPROPERTY_SET *sets;
    ULONG count, index = 0, command;
    const KSPROPERTY_ITEM *item;
    WKS_PROPERTY_DESCRIPTOR desc;
    STRM_REQ *q;
    NTSTATUS status;
    BOOLEAN get = (r->Property->Flags & KSPROPERTY_TYPE_GET) != 0, set = (r->Property->Flags & KSPROPERTY_TYPE_SET) != 0;
    if (pin) {
        WKS_STREAM_INFORMATION *info = streamInfo(d, pin->PinId);
        sets = info->StreamPropertiesArray;
        count = info->NumStreamPropArrayEntries;
    } else {
        sets = d->Desc->StreamHeader.DevicePropertiesArray;
        count = d->Desc->StreamHeader.NumDevPropArrayEntries;
    }
    item = sets ? findItem(sets, count, r->Property, &index) : NULL;
    if (!item) return STATUS_NOT_FOUND;
    if (r->Property->Flags & KSPROPERTY_TYPE_BASICSUPPORT) return basicSupport(item, r);
    if (get == set) return STATUS_INVALID_PARAMETER;
    if ((get && !item->GetPropertyHandler) || (set && !item->SetPropertyHandler)) return STATUS_NOT_SUPPORTED;
    if (r->InputLength < item->MinProperty) return STATUS_INVALID_BUFFER_SIZE;
    if (item->MinData && r->OutputLength < item->MinData) {
        if (!r->OutputLength && get) { r->Information = item->MinData; return STATUS_BUFFER_OVERFLOW; }
        return STATUS_BUFFER_TOO_SMALL;
    }
    if (pin) command = get ? WKS_SRB_GET_STREAM_PROPERTY : WKS_SRB_SET_STREAM_PROPERTY;
    else command = get ? WKS_SRB_GET_DEVICE_PROPERTY : WKS_SRB_SET_DEVICE_PROPERTY;
    desc.Property = r->Property;
    desc.PropertySetID = index;
    desc.PropertyInfo = r->Output;
    desc.PropertyInputSize = r->InputLength;
    desc.PropertyOutputSize = r->OutputLength;
    q = newReq(d, pin, (UCHAR)(pin ? WKS_Q_CONTROL : WKS_Q_DEVICE), command, NULL);
    if (!q) return STATUS_INSUFFICIENT_RESOURCES;
    q->Core.Srb.CommandData.Pointer = &desc;
    status = runSync(q);
    r->Information = q->Core.Srb.NumberOfBytesToTransfer;
    if (r->Information > r->OutputLength && status != STATUS_BUFFER_OVERFLOW) r->Information = r->OutputLength;
    reqRelease(q);
    return status;
}

/* KSPROPERTY_PIN_DATAINTERSECTION: one range at a time (record 0033, section 3.6). */
static NTSTATUS intersect(STRM_DEV *d, PROP *r)
{
    PKSP_PIN pin = (PKSP_PIN)r->Property;
    PKSMULTIPLE_ITEM list;
    PUCHAR at, end;
    ULONG i, sizeOnly = 0;
    if (r->InputLength < sizeof(KSP_PIN) + sizeof(KSMULTIPLE_ITEM)) return STATUS_INVALID_BUFFER_SIZE;
    if (pin->PinId >= d->PinCount) return STATUS_INVALID_PARAMETER;
    list = (PKSMULTIPLE_ITEM)(pin + 1);
    if (list->Size < sizeof(*list) || list->Size > r->InputLength - sizeof(KSP_PIN)) return STATUS_INVALID_BUFFER_SIZE;
    at = (PUCHAR)(list + 1);
    end = (PUCHAR)list + list->Size;
    for (i = 0; i < list->Count; ++i) {
        PKSDATARANGE range = (PKSDATARANGE)at;
        WKS_INTERSECT_INFO info;
        STRM_REQ *q;
        NTSTATUS status;
        if ((ULONG)(end - at) < sizeof(KSDATARANGE) || range->FormatSize < sizeof(KSDATARANGE) ||
            range->FormatSize > (ULONG)(end - at)) return STATUS_INVALID_BUFFER_SIZE;
        info.StreamNumber = pin->PinId;
        info.DataRange = range;
        if (r->OutputLength) { info.DataFormatBuffer = r->Output; info.SizeOfDataFormatBuffer = r->OutputLength; }
        else { info.DataFormatBuffer = &sizeOnly; info.SizeOfDataFormatBuffer = sizeof(ULONG); }
        q = newReq(d, NULL, WKS_Q_DEVICE, WKS_SRB_GET_DATA_INTERSECTION, NULL);
        if (!q) return STATUS_INSUFFICIENT_RESOURCES;
        q->Core.Srb.CommandData.Pointer = &info;
        status = runSync(q);
        r->Information = q->Core.Srb.NumberOfBytesToTransfer;
        reqRelease(q);
        if (status == STATUS_SUCCESS) {
            if (!r->OutputLength) { r->Information = sizeOnly; return STATUS_BUFFER_OVERFLOW; }
            return STATUS_SUCCESS;
        }
        if (status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW) return status;
        r->Information = 0;
        at += (range->FormatSize + 7) & ~7UL;
        if (at > end) break;
    }
    return STATUS_NO_MATCH;
}

static NTSTATUS filterProperty(STRM_DEV *d, STRM_FILTER *f, PROP *r)
{
    NTSTATUS status;
    (void)f;
    if (IsEqualGUID(&r->Property->Set, &setPin)) {
        if (r->Property->Id == KSPROPERTY_PIN_DATAINTERSECTION) return intersect(d, r);
        if (r->Property->Id == KSPROPERTY_PIN_CINSTANCES || r->Property->Id == KSPROPERTY_PIN_GLOBALCINSTANCES) {
            PKSP_PIN p = (PKSP_PIN)r->Property;
            PKSPIN_CINSTANCES c = r->Output;
            if (r->InputLength < sizeof(KSP_PIN)) return STATUS_INVALID_BUFFER_SIZE;
            if (p->PinId >= d->PinCount) return STATUS_INVALID_PARAMETER;
            r->Information = sizeof(*c);
            if (!r->OutputLength) return STATUS_BUFFER_OVERFLOW;
            if (r->OutputLength < sizeof(*c)) return STATUS_BUFFER_TOO_SMALL;
            c->PossibleCount = streamInfo(d, p->PinId)->NumberOfPossibleInstances;
            c->CurrentCount = d->PinOpen[p->PinId];
            return STATUS_SUCCESS;
        }
        status = KsPinPropertyHandler(r->Irp, r->Property, r->Output, d->PinCount, d->Pins);
        r->Information = r->Irp->IoStatus.Information;
        return status;
    }
    if (IsEqualGUID(&r->Property->Set, &setTopology)) {
        if (!d->Desc->StreamHeader.Topology) return STATUS_NOT_FOUND;
        status = KsTopologyPropertyHandler(r->Irp, r->Property, r->Output, d->Desc->StreamHeader.Topology);
        r->Information = r->Irp->IoStatus.Information;
        return status;
    }
    return minidriverProperty(d, NULL, r);
}

static NTSTATUS checkFormat(STRM_DEV *d, STRM_PIN *pin, PKSDATAFORMAT format, ULONG length)
{
    const KSPIN_DESCRIPTOR *p = &d->Pins[pin->PinId];
    ULONG i;
    if (length < sizeof(KSDATAFORMAT) || format->FormatSize < sizeof(KSDATAFORMAT) || format->FormatSize > length)
        return STATUS_INVALID_BUFFER_SIZE;
    for (i = 0; i < p->DataRangesCount; ++i) {
        const KSDATARANGE *range = p->DataRanges[i];
        if (IsEqualGUID(&range->MajorFormat, &wildcardGuid)) return STATUS_SUCCESS;
        if (!IsEqualGUID(&range->MajorFormat, &format->MajorFormat)) continue;
        if (IsEqualGUID(&range->SubFormat, &wildcardGuid)) return STATUS_SUCCESS;
        if (IsEqualGUID(&range->SubFormat, &format->SubFormat) && IsEqualGUID(&range->Specifier, &format->Specifier))
            return STATUS_SUCCESS;
    }
    return STATUS_NO_MATCH;
}

static NTSTATUS getDataFormat(STRM_PIN *pin, PROP *p)
{
    STRM_REQ *r = newReq(pin->Dev, pin, WKS_Q_CONTROL, WKS_SRB_GET_DATA_FORMAT, NULL);
    NTSTATUS status;
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    r->Core.Srb.CommandData.OpenFormat = p->OutputLength ? p->Output : NULL;
    r->Core.Srb.NumberOfBytesToTransfer = p->OutputLength;
    status = runSync(r);
    if (NT_SUCCESS(status) && r->Core.Srb.NumberOfBytesToTransfer > p->OutputLength)
        status = STATUS_INVALID_BUFFER_SIZE;
    if (NT_SUCCESS(status) || status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) {
        p->Information = r->Core.Srb.NumberOfBytesToTransfer;
        p->ReportRequiredSize = TRUE;
    }
    reqRelease(r);
    return status;
}

static NTSTATUS pinProperty(STRM_DEV *d, STRM_PIN *pin, PROP *r)
{
    if (IsEqualGUID(&r->Property->Set, &setConnection) && !(r->Property->Flags & KSPROPERTY_TYPE_BASICSUPPORT)) {
        BOOLEAN get = (r->Property->Flags & KSPROPERTY_TYPE_GET) != 0;
        NTSTATUS status;
        switch (r->Property->Id) {
        case KSPROPERTY_CONNECTION_STATE: {
            BOOLEAN set = (r->Property->Flags & KSPROPERTY_TYPE_SET) != 0;
            ULONG state;
            if (get == set) return STATUS_INVALID_PARAMETER;
            r->Information = sizeof(KSSTATE);
            if (r->OutputLength < sizeof(KSSTATE)) return r->OutputLength ? STATUS_BUFFER_TOO_SMALL : STATUS_BUFFER_OVERFLOW;
            if (get) {
                state = 0;
                status = controlSrb(pin, WKS_SRB_GET_STREAM_STATE, 0, NULL, &state);
                if (NT_SUCCESS(status)) *(PKSSTATE)r->Output = (KSSTATE)state;
                return status;
            }
            state = (ULONG)*(PKSSTATE)r->Output;
            if (state > KSSTATE_RUN) {
                r->Information = 0;
                return STATUS_INVALID_PARAMETER;
            }
            status = controlSrb(pin, WKS_SRB_SET_STREAM_STATE, state, NULL, NULL);
            if (NT_SUCCESS(status)) pin->LastState = state;
            return status;
        }
        case KSPROPERTY_CONNECTION_DATAFORMAT:
            /* A get and a set on two threads: the set's free of the format
             * it replaces never under the get's copy, and two sets in the
             * order the minidriver saw them. */
            formatEnter(pin);
            if (get) {
                status = getDataFormat(pin, r);
                if (status != STATUS_NOT_IMPLEMENTED) {
                    formatLeave(pin);
                    return status;
                }
                r->Information = pin->Format->FormatSize;
                if (!r->OutputLength) status = STATUS_BUFFER_OVERFLOW;
                else if (r->OutputLength < pin->Format->FormatSize) status = STATUS_BUFFER_TOO_SMALL;
                else { RtlCopyMemory(r->Output, pin->Format, pin->Format->FormatSize); status = STATUS_SUCCESS; }
                formatLeave(pin);
                return status;
            }
            /* The copy to cache is made before the minidriver is told, so
             * that a format it took is never left uncached: with no copy
             * the set fails and the minidriver is not told. */
            status = checkFormat(d, pin, r->Output, r->OutputLength);
            if (NT_SUCCESS(status)) {
                PKSDATAFORMAT copy = alloc(((PKSDATAFORMAT)r->Output)->FormatSize);
                if (!copy) status = STATUS_INSUFFICIENT_RESOURCES;
                else {
                    RtlCopyMemory(copy, r->Output, ((PKSDATAFORMAT)r->Output)->FormatSize);
                    status = controlSrb(pin, WKS_SRB_SET_DATA_FORMAT, 0, r->Output, NULL);
                    if (NT_SUCCESS(status)) {
                        release(pin->Format);
                        pin->Format = copy;
                    } else release(copy);
                }
            }
            formatLeave(pin);
            r->Information = 0;
            return status;
        case KSPROPERTY_CONNECTION_PROPOSEDATAFORMAT:
            if (get) break;
            status = checkFormat(d, pin, r->Output, r->OutputLength);
            r->Information = 0;
            return NT_SUCCESS(status) ? controlSrb(pin, WKS_SRB_PROPOSE_DATA_FORMAT, 0, r->Output, NULL) : status;
        default:
            break;
        }
    }
    return minidriverProperty(d, pin, r);
}

static NTSTATUS propertyIoctl(STRM_DEV *d, PIRP irp, PIO_STACK_LOCATION s, PVOID object)
{
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength, out = s->Parameters.DeviceIoControl.OutputBufferLength;
    STRM_DATA inBuf, outBuf;
    PUCHAR copy;
    PROP r;
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (in < sizeof(KSPROPERTY) || in > MAX_PROPERTY || out > MAX_OUTPUT) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&inBuf, sizeof(inBuf));
    RtlZeroMemory(&outBuf, sizeof(outBuf));
    if (irp->RequestorMode != KernelMode) {
        status = takeBuffer(irp->RequestorMode, s->Parameters.DeviceIoControl.Type3InputBuffer, in, FALSE, &inBuf);
        if (NT_SUCCESS(status) && out) status = takeBuffer(irp->RequestorMode, irp->UserBuffer, out, TRUE, &outBuf);
        if (!NT_SUCCESS(status)) { giveBuffer(&inBuf); return status; }
    }
    copy = alloc(round8(in) + out);
    if (!copy) { giveBuffer(&outBuf); giveBuffer(&inBuf); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlCopyMemory(copy, inBuf.Mdl ? bufferAddress(&inBuf) : s->Parameters.DeviceIoControl.Type3InputBuffer, in);
    if (out) RtlCopyMemory(copy + round8(in), outBuf.Mdl ? bufferAddress(&outBuf) : irp->UserBuffer, out);
    r.Irp = irp;
    r.Property = (PKSPROPERTY)copy;
    r.InputLength = in;
    r.Output = copy + round8(in);
    r.OutputLength = out;
    r.Information = 0;
    r.ReportRequiredSize = FALSE;
    if (*(ULONG *)object == OBJ_FILTER) status = filterProperty(d, object, &r);
    else status = pinProperty(d, object, &r);
    if (NT_SUCCESS(status) && out && r.Information)
        RtlCopyMemory(outBuf.Mdl ? bufferAddress(&outBuf) : irp->UserBuffer, r.Output, r.Information < out ? r.Information : out);
    if (!NT_SUCCESS(status) && status != STATUS_BUFFER_OVERFLOW && !r.ReportRequiredSize) r.Information = 0;
    release(copy);
    giveBuffer(&outBuf);
    giveBuffer(&inBuf);
    irp->IoStatus.Information = r.Information;
    return status;
}

/* ------------------------------------------------------------- reads and writes */

/* The last of the request's completion and its cancel routine completes the IRP. */
/* The device's completion thread: every IRP handed to it completed, in
 * order, and every device set-power request handed to it carried out; it
 * ends once removal has asked it to and none is left, dropping the device's
 * reference it was made with last. */
static VOID finishStreamBuffers(STRM_REQ *r);

static VOID NTAPI completeThread(PVOID context)
{
    STRM_DEV *d = context;
    KIRQL old;
    BOOLEAN exit = FALSE;
    while (!exit) {
        KeWaitForSingleObject(&d->CompleteEvent, Executive, KernelMode, FALSE, NULL);
        for (;;) {
            PLIST_ENTRY e;
            STRM_REQ *r;
            KeAcquireSpinLock(&d->StateLock, &old);
            if (!IsListEmpty(&d->Deferred)) {
                e = RemoveHeadList(&d->Deferred);
                KeReleaseSpinLock(&d->StateLock, old);
                r = CONTAINING_RECORD(e, STRM_REQ, DeferLink);
                if (r->Dma) {
                    finishStreamBuffers(r);
                    InterlockedDecrement((PLONG)&d->DmaActive);
                }
                IoCompleteRequest(r->Irp, IO_NO_INCREMENT);
                reqRelease(r);
            } else if (!IsListEmpty(&d->PowerList)) {
                e = RemoveHeadList(&d->PowerList);
                KeReleaseSpinLock(&d->StateLock, old);
                powerJob(d, CONTAINING_RECORD(e, IRP, Tail.Overlay.ListEntry));
                powerDone(d);
            } else {
                /* Ends only once no IRP is left to come to it. */
                exit = d->CompleteExit && !d->CompletePending;
                KeReleaseSpinLock(&d->StateLock, old);
                break;
            }
        }
    }
    devRelease(d);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID stopCompleteThread(STRM_DEV *d)
{
    KIRQL old;
    KeAcquireSpinLock(&d->StateLock, &old);
    d->CompleteExit = TRUE;
    KeReleaseSpinLock(&d->StateLock, old);
    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
}

static BOOLEAN startCompleteThread(STRM_DEV *d)
{
    HANDLE thread;
    devRef(d);
    if (!NT_SUCCESS(PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, completeThread, d))) {
        /* A failure may still leave a thread running (WINWDM.386 makes the
         * thread runnable before its handle): it is told to end, and its
         * reference is not dropped here, so that it never runs on a freed
         * record; where no thread runs the record is kept for the session. */
        stopCompleteThread(d);
        return FALSE;
    }
    ZwClose(thread);
    return TRUE;
}

static VOID finishIrp(STRM_REQ *r)
{
    STRM_DEV *d = r->Dev;
    KIRQL old;
    if (InterlockedDecrement(&r->IrpRefs)) return;
    if (r->Core.Srb.Command == WKS_SRB_UNKNOWN_DEVICE_COMMAND ||
        r->Core.Srb.Command == WKS_SRB_UNKNOWN_STREAM_COMMAND) leaveActive(d->FdoExt);
    KeAcquireSpinLock(&d->StateLock, &old);
    InsertTailList(&d->Deferred, &r->DeferLink);
    --d->CompletePending;
    /* Signalled under the lock: once it is let go the thread may complete
     * this request, end and free the device. */
    KeSetEvent(&d->CompleteEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&d->StateLock, old);
}

static VOID finishStreamBuffers(STRM_REQ *r)
{
    PIRP irp = r->Irp;
    ULONG i, information = r->HeaderBytes;
    NTSTATUS status = r->Core.Srb.Status;
    if (r->Dma) giveMappings(r, (BOOLEAN)NT_SUCCESS(status));
    /* XP DDK stream.chm, KSSTREAM_HEADER: writes return payload bytes
     * and leave the caller's headers alone. Reads return header bytes. */
    if (r->Write) {
        information = 0;
        for (i = 0; i < r->HeaderCount; ++i) information += r->Data[i].Length;
        if (r->Core.Srb.NumberOfBytesToTransfer < information)
            information = r->Core.Srb.NumberOfBytesToTransfer; /* ActualBytesTransferred */
    }
    for (i = 0; !r->Write && i < r->HeaderCount; ++i) {
        PKSSTREAM_HEADER mine = (PKSSTREAM_HEADER)((PUCHAR)r->Headers + i * r->HeaderSize);
        PKSSTREAM_HEADER theirs = (PKSSTREAM_HEADER)((PUCHAR)r->CallerHeaders + i * r->HeaderSize);
        PVOID data = theirs->Data;
        if (mine->DataUsed > r->Data[i].Length) mine->DataUsed = r->Data[i].Length;
        RtlCopyMemory(theirs, mine, r->HeaderSize);
        theirs->Data = data;
    }
    if (r->CallerMdlTaken) { irp->MdlAddress = r->CallerMdl; r->CallerMdlTaken = FALSE; }
    for (i = 0; i < r->HeaderCount; ++i) {
        if (r->Data[i].Mdl) r->Data[i].Mdl->Next = NULL;
        giveBuffer(&r->Data[i]);
    }
    giveBuffer(&r->Data[MAX_HEADERS - 1]);
    r->HeaderMdl = NULL;
    release(r->Headers);
    r->Headers = NULL;
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = NT_SUCCESS(status) ? information : 0;
}

static VOID streamDone(WKS_REQ *core)
{
    STRM_REQ *r = (STRM_REQ *)core;
    if (!r->CancelRoutineGone && IoSetCancelRoutine(r->Irp, NULL)) InterlockedDecrement(&r->IrpRefs);
    if (!r->Dma) finishStreamBuffers(r);
    finishIrp(r);
}

static VOID NTAPI cancelStream(PDEVICE_OBJECT device, PIRP irp)
{
    /* The IRP is not completed before finishIrp below: its fields stay readable. */
    STRM_REQ *r = irp->Tail.Overlay.DriverContext[0];
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    WksCancel(&r->Core);
    finishIrp(r);
}

/* A read or write sent: STATUS_PENDING, *started the request, whose IRP the
 * dispatch completes (finishIrp) only after it has left its admission, so that
 * a completion inside the submission never runs within it. */
static NTSTATUS streamIoctl(STRM_DEV *d, STRM_PIN *pin, PIRP irp, PIO_STACK_LOCATION s, BOOLEAN write, STRM_REQ **started)
{
    ULONG bytes = s->Parameters.DeviceIoControl.OutputBufferLength, size, count, i, total = 0;
    PVOID headers = irp->UserBuffer;
    WKS_STREAM_INFORMATION *info = streamInfo(d, pin->PinId);
    STRM_REQ *r;
    NTSTATUS status;
    PMDL chain = NULL, last = NULL;
    if (pin->Closing || pin->Dead || isGone(d)) return isGone(d) ? STATUS_DEVICE_REMOVED : STATUS_CANCELLED;
    if ((write && info->DataFlow != KSPIN_DATAFLOW_IN) || (!write && info->DataFlow != KSPIN_DATAFLOW_OUT))
        return STATUS_INVALID_DEVICE_REQUEST;
    if (bytes < sizeof(KSSTREAM_HEADER)) {
        headers = s->Parameters.DeviceIoControl.Type3InputBuffer;
        bytes = s->Parameters.DeviceIoControl.InputBufferLength;
    }
    if (bytes < sizeof(KSSTREAM_HEADER) || bytes > MAX_HEADERS * 0x1000UL) return STATUS_INVALID_BUFFER_SIZE;
    r = newReq(d, pin, WKS_Q_DATA, write ? WKS_SRB_WRITE_DATA : WKS_SRB_READ_DATA, streamDone);
    if (!r) return STATUS_INSUFFICIENT_RESOURCES;
    r->Irp = irp;
    r->Async = TRUE;
    r->Write = write;
    r->Dma = pin->Stream->Object.Dma;
    r->Core.Srb.Irp = irp;
    /* The header array: a program's locked and mapped (Data[MAX_HEADERS - 1]
     * keeps its MDL), a kernel caller's as given. */
    if (irp->RequestorMode != KernelMode) {
        status = takeBuffer(irp->RequestorMode, headers, bytes, (BOOLEAN)!write, &r->Data[MAX_HEADERS - 1]);
        if (!NT_SUCCESS(status)) { reqRelease(r); return status; }
        r->HeaderMdl = r->Data[MAX_HEADERS - 1].Mdl;
        r->CallerHeaders = bufferAddress(&r->Data[MAX_HEADERS - 1]);
    } else {
        r->CallerHeaders = headers;
    }
    r->Headers = alloc(bytes);
    if (!r->Headers) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
    /* Copied once; from here only the copy is read. */
    RtlCopyMemory(r->Headers, r->CallerHeaders, bytes);
    size = r->Headers->Size ? r->Headers->Size : sizeof(KSSTREAM_HEADER);
    status = STATUS_INVALID_BUFFER_SIZE;
    if (size < sizeof(KSSTREAM_HEADER) + pin->Stream->Object.StreamHeaderMediaSpecific || bytes % size) goto fail;
    count = bytes / size;
    if (count > MAX_HEADERS - 1) goto fail;
    for (i = 0; i < count; ++i) {
        PKSSTREAM_HEADER h = (PKSSTREAM_HEADER)((PUCHAR)r->Headers + i * size);
        if ((h->Size ? h->Size : sizeof(KSSTREAM_HEADER)) != size) goto fail;
    }
    r->HeaderSize = size;
    r->HeaderBytes = bytes;
    for (i = 0; i < count; ++i) {
        PKSSTREAM_HEADER h = (PKSSTREAM_HEADER)((PUCHAR)r->Headers + i * size);
        ULONG length = write ? h->DataUsed : h->FrameExtent;
        r->HeaderCount = i + 1;
        status = takeBuffer(irp->RequestorMode, h->Data, length, (BOOLEAN)!write, &r->Data[i]);
        if (!NT_SUCCESS(status)) goto fail;
        if (length && !r->Data[i].Mdl) { status = STATUS_INVALID_USER_BUFFER; goto fail; }
        h->Data = bufferAddress(&r->Data[i]);
        if (!write) h->DataUsed = 0;
        if (total > 0xffffffffUL - length) { status = STATUS_INVALID_BUFFER_SIZE; goto fail; }
        total += length;
        if (r->Data[i].Mdl) {
            r->Data[i].Mdl->Next = NULL;
            if (last) last->Next = r->Data[i].Mdl; else chain = r->Data[i].Mdl;
            last = r->Data[i].Mdl;
        }
    }
    if (r->Dma) {
        status = makeMappings(r);
        if (!NT_SUCCESS(status)) goto fail;
        InterlockedIncrement((PLONG)&d->DmaActive);
    }
    r->CallerMdl = irp->MdlAddress;
    r->CallerMdlTaken = TRUE;
    irp->MdlAddress = chain;
    r->Core.Srb.CommandData.Pointer = r->Headers;
    r->Core.Srb.NumberOfBuffers = count;
    r->Core.Srb.NumberOfBytesToTransfer = total;
    irp->Tail.Overlay.DriverContext[0] = r;
    IoMarkIrpPending(irp);
    r->IrpRefs = 3;                             /* the completion's, the cancel routine's and the dispatch's */
    {
        KIRQL k;
        KeAcquireSpinLock(&d->StateLock, &k);
        ++d->CompletePending;                   /* the thread waits for it before it may end */
        KeReleaseSpinLock(&d->StateLock, k);
    }
    IoSetCancelRoutine(irp, cancelStream);
    if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {
        /* Cancelled before the routine was set: it will not run. The request
         * is marked cancelled, and its submission answers it. */
        r->CancelRoutineGone = TRUE;
        InterlockedDecrement(&r->IrpRefs);
        WksCancel(&r->Core);
    }
    WksSubmit(&r->Core);
    *started = r;
    return STATUS_PENDING;
fail:
    if (r->Dma) giveMappings(r, FALSE);
    for (i = 0; i < r->HeaderCount; ++i) {
        if (r->Data[i].Mdl) r->Data[i].Mdl->Next = NULL;
        giveBuffer(&r->Data[i]);
    }
    giveBuffer(&r->Data[MAX_HEADERS - 1]);
    release(r->Headers);
    r->Headers = NULL;
    reqRelease(r);
    return status;
}

static VOID unknownControlDone(WKS_REQ *core)
{
    STRM_REQ *r = (STRM_REQ *)core;
    NTSTATUS status = core->Srb.Status;
    if (status == STATUS_NOT_IMPLEMENTED) {
        status = STATUS_INVALID_DEVICE_REQUEST;
        r->Irp->IoStatus.Information = 0;
    }
    r->Irp->IoStatus.Status = status;
    finishIrp(r);
}

/* Internal controls can arrive at DISPATCH_LEVEL. Keep the admission until
 * the SRB comes back, and complete outside the minidriver's callback. */
static NTSTATUS unknownControl(STRM_DEV *d, PVOID object, PIRP irp)
{
    STRM_PIN *pin = *(ULONG *)object == OBJ_PIN ? object : NULL;
    STRM_REQ *r = newReq(d, pin, (UCHAR)(pin ? WKS_Q_CONTROL : WKS_Q_DEVICE),
                        pin ? WKS_SRB_UNKNOWN_STREAM_COMMAND : WKS_SRB_UNKNOWN_DEVICE_COMMAND,
                        unknownControlDone);
    KIRQL old;
    if (!r) {
        leaveActive(d->FdoExt);
        return complete(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    }
    r->Irp = r->Core.Srb.Irp = irp;
    if (!pin) r->Core.Srb.HwInstanceExtension = ((STRM_FILTER *)object)->InstanceExt;
    irp->IoStatus.Information = 0;
    IoMarkIrpPending(irp);
    r->IrpRefs = 2;    /* submission and SRB completion */
    KeAcquireSpinLock(&d->StateLock, &old);
    ++d->CompletePending;
    KeReleaseSpinLock(&d->StateLock, old);
    WksSubmit(&r->Core);
    finishIrp(r);
    return STATUS_PENDING;
}

static NTSTATUS NTAPI dispatchControl(PDEVICE_OBJECT fdo, PIRP irp)
{
    STRM_DEV *d = devOf(fdo);
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PVOID object = s->FileObject ? s->FileObject->FsContext : NULL;
    NTSTATUS status;
    if (!object || (*(ULONG *)object != OBJ_FILTER && *(ULONG *)object != OBJ_PIN))
        return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    if (!enterActive(d->FdoExt)) return complete(irp, STATUS_DEVICE_REMOVED, 0);
    if (!d->Started) { leaveActive(d->FdoExt); return complete(irp, STATUS_DEVICE_REMOVED, 0); }
    if (*(ULONG *)object == OBJ_PIN && (((STRM_PIN *)object)->Dead || ((STRM_PIN *)object)->Closing)) {
        leaveActive(d->FdoExt);
        return complete(irp, STATUS_CANCELLED, 0);
    }
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_KS_PROPERTY:
        status = propertyIoctl(d, irp, s, object);
        irp->IoStatus.Status = status;
        leaveActive(d->FdoExt);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    case IOCTL_KS_READ_STREAM:
    case IOCTL_KS_WRITE_STREAM:
        if (*(ULONG *)object != OBJ_PIN) return unknownControl(d, object, irp);
        {
            STRM_REQ *started = NULL;
            status = streamIoctl(d, object, irp, s, (BOOLEAN)(s->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_WRITE_STREAM), &started);
            leaveActive(d->FdoExt);
            if (status == STATUS_PENDING) { finishIrp(started); return status; }
        }
        return complete(irp, status, 0);
    default:
        return unknownControl(d, object, irp);
    }
}
