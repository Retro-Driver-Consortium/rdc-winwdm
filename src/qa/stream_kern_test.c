/* Host test of STREAM.SYS's WDM side (src/kernel/stream.c; design record 0033,
 * sections 3.2, 3.3, 3.5, 3.6 and 8): the image's own source, included here
 * so that the test reads the device, filter, pin and request records, over
 * the stand-in declarations of qa/stream_kern_host/ and the test kernel of
 * qa/stream_kern.c (threads that are coroutines, DPCs, timers and work items
 * run when the test or an idle kernel says, IRQL and spin locks checked), and
 * the class's own core (kernel/stream_core.c). A test minidriver does what
 * each case asks and records what the class sent it.
 *
 * What it covers: registration and its refusals; AddDevice and its failures,
 * the completion thread's start and its failed starts; start, stop and the
 * description; filter, pin create and its refusals; close in every order
 * (the filter's before its pin's, the pin's with reads pending, removal
 * between); the device's completion thread (the IRP of a read or write
 * completed only by it, in order, the thread ending only once no IRP is left
 * to it); the teardown mutex (one close or removal at a time, none waiting on
 * a thread that waits for it); the three shares of a read's IRP (completion,
 * cancel routine, dispatch) in every order and under preemption at every
 * point; cancel before, during and after; admission of creates and controls
 * and the rundown at removal, a create counted in on the FDO's extension
 * after the removal freed the record; surprise removal; the timer's stale
 * DPC; device power requests at PASSIVE_LEVEL and DISPATCH_LEVEL and from a
 * work item, carried out by the device's thread, a power-up the driver below
 * fails, the order of the SRB, PoSetPowerState and the driver below, a
 * removal while a power request's SRB is kept; a stream's open refused by the
 * class closed again.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <ntddk.h>
#include <ks.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

extern PVOID K_ReadOnlyBuffer, K_FailedMapAddress;
extern unsigned K_ExpectedViolations;

/* The image's source: the altered copies of the testing record replace it by -DSTREAM_C. */
#ifndef STREAM_C
#define STREAM_C "../kernel/stream.c"
#endif
#include STREAM_C

static unsigned checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* A scripted line and bus adapter. The line shares the caller's simulated
 * CPU, but its lock and IRQL checks also catch illegal recursion into it. */
struct _KINTERRUPT {
    PKSERVICE_ROUTINE Routine;
    PVOID Context;
    KIRQL Level;
    BOOLEAN Busy;
};

static struct {
    struct _KINTERRUPT Interrupt;
    PDMA_ADAPTER Adapter;
    unsigned Adapters, Common, Lists, Lines, Contiguous;
    unsigned FailAdapter, FailCommon, FailList, FailLine, FailContiguous, MapHigh;
    ULONG Vector, Affinity;
    KINTERRUPT_MODE Mode;
    BOOLEAN Shared, Dma32, Asserted, ProbeStart, ProbedBeforeInitialize;
    PUCHAR LastBounce;
    unsigned Interrupts;
    KIRQL Priorities[4];
} hardware;

NTSTATUS IoConnectInterrupt(PKINTERRUPT *out, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL level, KIRQL synchronize,
    KINTERRUPT_MODE mode, BOOLEAN shared, ULONG affinity, BOOLEAN floating)
{
    K_RequireIrql("IoConnectInterrupt", PASSIVE_LEVEL);
    CHECK(!hardware.Lines && !lock && level == synchronize && !floating);
    if (hardware.FailLine) return STATUS_INSUFFICIENT_RESOURCES;
    hardware.Interrupt.Routine = routine;
    hardware.Interrupt.Context = context;
    hardware.Interrupt.Level = level;
    hardware.Vector = vector;
    hardware.Affinity = affinity;
    hardware.Shared = shared;
    hardware.Mode = mode;
    ++hardware.Lines;
    *out = &hardware.Interrupt;
    return STATUS_SUCCESS;
}

BOOLEAN KeSynchronizeExecution(PKINTERRUPT object, PKSYNCHRONIZE_ROUTINE routine, PVOID context)
{
    KIRQL old;
    BOOLEAN value;
    K_RequireIrql("KeSynchronizeExecution", DISPATCH_LEVEL);
    CHECK(hardware.Lines == 1 && object == &hardware.Interrupt && !object->Busy);
    KeRaiseIrql(object->Level, &old);
    object->Busy = TRUE;
    if (hardware.ProbeStart && routine == extensionAction && !hardware.ProbedBeforeInitialize) {
        hardware.ProbedBeforeInitialize = TRUE;
        CHECK(!object->Routine(object, object->Context) && hardware.Asserted);
    }
    value = routine(context);
    object->Busy = FALSE;
    KeLowerIrql(old);
    return value;
}

VOID IoDisconnectInterrupt(PKINTERRUPT object)
{
    K_RequireIrql("IoDisconnectInterrupt", PASSIVE_LEVEL);
    CHECK(hardware.Lines == 1 && object == &hardware.Interrupt && !object->Busy);
    --hardware.Lines;
}

static BOOLEAN fire(PVOID context)
{
    PKINTERRUPT irq = context;
    return irq->Routine(irq, irq->Context);
}

PVOID MmAllocateContiguousMemory(SIZE_T size, PHYSICAL_ADDRESS highest)
{
    K_RequireIrql("MmAllocateContiguousMemory", APC_LEVEL);
    CHECK(highest.QuadPart == 0x00ffffff || highest.QuadPart == 0xffffffff);
    if (hardware.FailContiguous) return NULL;
    ++hardware.Contiguous;
    hardware.LastBounce = calloc(1, size);
    return hardware.LastBounce;
}

VOID MmFreeContiguousMemory(PVOID address)
{
    K_RequireIrql("MmFreeContiguousMemory", APC_LEVEL);
    CHECK(hardware.Contiguous > 0);
    --hardware.Contiguous;
    if (hardware.LastBounce == address) hardware.LastBounce = NULL;
    free(address);
}

PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID address)
{
    PHYSICAL_ADDRESS physical;
    physical.QuadPart = 0x20000 + (address == hardware.LastBounce ? 0 : ((ULONG_PTR)address & (PAGE_SIZE - 1)));
    return physical;
}

static PVOID fakeCommon(PDMA_ADAPTER adapter, ULONG size, PPHYSICAL_ADDRESS logical, BOOLEAN cache)
{
    K_RequireIrql("AllocateCommonBuffer", PASSIVE_LEVEL);
    CHECK(adapter == hardware.Adapter && cache);
    if (hardware.FailCommon) return NULL;
    ++hardware.Common;
    logical->QuadPart = 0x40000;
    return malloc(size);
}

static VOID freeCommon(PDMA_ADAPTER adapter, ULONG size, PHYSICAL_ADDRESS logical, PVOID buffer, BOOLEAN cache)
{
    K_RequireIrql("FreeCommonBuffer", PASSIVE_LEVEL);
    CHECK(adapter == hardware.Adapter && hardware.Common == 1 && size && logical.QuadPart == 0x40000 && cache);
    --hardware.Common;
    free(buffer);
}

static NTSTATUS fakeList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl, PVOID va,
    ULONG size, PDRIVER_LIST_CONTROL callback, PVOID context, BOOLEAN write)
{
    PSCATTER_GATHER_LIST list;
    ULONG first = PAGE_SIZE - mdl->ByteOffset;
    KIRQL old;
    (void)write;
    CHECK(adapter == hardware.Adapter && va == MmGetMdlVirtualAddress(mdl) &&
          size == mdl->ByteCount && (mdl->MdlFlags & MDL_PAGES_LOCKED));
    if (hardware.FailList && --hardware.FailList == 0) return STATUS_INSUFFICIENT_RESOURCES;
    list = calloc(1, sizeof(*list) + sizeof(list->Elements[0]));
    list->NumberOfElements = first < size ? 2 : 1;
    list->Elements[0].Address.QuadPart = (hardware.MapHigh ? 0x2000000 : 0x80000) + mdl->ByteOffset;
    list->Elements[0].Length = first < size ? first : size;
    if (first < size) {
        list->Elements[1].Address.QuadPart = 0xc0000;
        list->Elements[1].Length = size - first;
    }
    ++hardware.Lists;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    callback(device, NULL, list, context);
    KeLowerIrql(old);
    return STATUS_SUCCESS;
}

static VOID freeList(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list, BOOLEAN write)
{
    (void)write;
    CHECK(adapter == hardware.Adapter && hardware.Lists > 0 && list);
    --hardware.Lists;
    free(list);
}

static VOID putAdapter(PDMA_ADAPTER adapter)
{
    K_RequireIrql("PutDmaAdapter", PASSIVE_LEVEL);
    CHECK(adapter == hardware.Adapter && hardware.Adapters == 1 &&
          !hardware.Common && !hardware.Lists && !hardware.Lines);
    --hardware.Adapters;
    hardware.Adapter = NULL;
}

PVOID WkDmaGetLegacyAdapter(PDMA_ADAPTER adapter)
{
    CHECK(adapter == hardware.Adapter);
    return &hardware.Adapter;
}

PDMA_ADAPTER IoGetDmaAdapter(PDEVICE_OBJECT pdo, DEVICE_DESCRIPTION *description, PULONG registers)
{
    static const DMA_OPERATIONS ops = { putAdapter, fakeCommon, freeCommon, fakeList, freeList };
    static DMA_ADAPTER adapter = { &ops };
    K_RequireIrql("IoGetDmaAdapter", PASSIVE_LEVEL);
    CHECK(pdo && !hardware.Adapters && description->Master && description->ScatterGather);
    if (hardware.FailAdapter) return NULL;
    hardware.Dma32 = description->Dma32BitAddresses;
    ++hardware.Adapters;
    *registers = 4;
    hardware.Adapter = &adapter;
    return &adapter;
}

/* ------------------------------------------------------------- KS, as the image links it */

static ULONG connectCalls;

NTSTATUS NTAPI KsValidateConnectRequest(PIRP irp, ULONG count, const KSPIN_DESCRIPTOR *pins, PKSPIN_CONNECT *result)
{
    PKSPIN_CONNECT copy;
    PKSPIN_CONNECT given = irp->TestConnect;
    (void)pins;
    ++connectCalls;
    if (!given) return STATUS_INVALID_PARAMETER;
    if (given->PinId >= count) return STATUS_INVALID_PARAMETER;
    copy = ExAllocatePoolWithTag(NonPagedPool, irp->TestConnectSize, 0x4b53434eUL);
    if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
    memcpy(copy, given, irp->TestConnectSize);
    *result = copy;
    return STATUS_SUCCESS;
}
NTSTATUS NTAPI KsPinPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, ULONG count, const KSPIN_DESCRIPTOR *pins)
{
    (void)property; (void)output; (void)count; (void)pins;
    irp->IoStatus.Information = 0;
    return STATUS_NOT_FOUND;
}
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, const KSTOPOLOGY *topology)
{
    (void)property; (void)output; (void)topology;
    irp->IoStatus.Information = 0;
    return STATUS_NOT_FOUND;
}

/* ------------------------------------------------------------- the test minidriver */

#define MAXLOG 2048
typedef struct { ULONG Command; ULONG Stream; WKS_SRB *Srb; int Irql; long Locks; PVOID Inst; long Seq; } LOGENT;
static LOGENT mlog[MAXLOG];
static int nlog;

#define MAXHELD 32
static WKS_SRB *held[MAXHELD];
static int nheld;

/* What the minidriver does: set by each case. */
static struct {
    int SizeOfInstance;                 /* FilterInstanceExtensionSize */
    int Sync;
    int CancelMode;                     /* 0: keep the read for the test; 1: complete it inside HwCancelPacket; 2: from a Low routine */
    int StopCompletesReads;             /* SRB_SET_STREAM_STATE to stop gives back the reads held */
    int CloseStreamMode;                /* 0: answered at once; 1: kept for the test; 2: answered from a Low routine */
    int HoldSetState;                   /* SRB_SET_STREAM_STATE kept for the test */
    int NoReceiveRoutines;              /* OPEN_STREAM leaves ReceiveDataPacket null */
    WKS_PORT_CONFIGURATION HardwareConfig;
    int OpenDma;                        /* OPEN_STREAM sets Dma */
    int OpenFailsAfterSet;              /* OPEN_STREAM sets its routines and fails */
    int PowerFromLow;                   /* SRB_CHANGE_POWER_STATE answered from a Low routine */
    int HoldPower;                      /* SRB_CHANGE_POWER_STATE kept for the test */
    int HoldFormat;                     /* SRB_SET_DATA_FORMAT kept for the test */
    WKS_SRB *HeldFormat;
    PIRP UnknownIrp;
    NTSTATUS UnknownStatus;
    ULONG FormatCapacity, FormatBytes;
    NTSTATUS FormatStatus;
    DEVICE_POWER_STATE PowerState;
    WKS_SRB *HeldPower;
    ULONG FailCommand;                  /* this command answered with FailStatus */
    NTSTATUS FailStatus;
    int HaveFail;
    int FailInitializationCompleteAlloc;
    int HoldInitialize;
    unsigned InitializeTimeouts;
    ULONG DescriptorSize;
    int HeaderOnly;
    ULONG StreamInfoBytes;
    int BadDescriptorSize;              /* SRB_INITIALIZE_DEVICE gives a size below the header's */
    int NoReadyOnReceive;               /* a read taken does not ask for the next */
    int CompleteInReceive;              /* a read given back inside HwReceivePacket */
    int HoldUninit;                     /* SRB_UNINITIALIZE_DEVICE kept for the test */
    WKS_SRB *HeldUninit;
    ULONG NumRanges;
    LONGLONG Range0Start;
    ULONG Range0Length;
    int Uninited;                       /* SRB_UNINITIALIZE_DEVICE received */
    int AfterUninit;                    /* SRBs received after it */
    int Cancels;
    WKS_SRB *CancelledSrb[MAXHELD];
    WKS_SRB *HeldClose;                 /* a CLOSE_STREAM kept */
    WKS_SRB *HeldState;
    ULONG State;
    int Pattern;
    PMDL ChainSeen[4];
    int ChainLen;
    PVOID MappedSeen[4];
} mini;

typedef struct {
    WKS_STREAM_HEADER Header;
    WKS_STREAM_INFORMATION Stream[2];
} DESCRIPTOR;

static KSDATARANGE rangeAny;
static PKSDATARANGE rangeList[1];
static GUID categories[2];
static KSTOPOLOGY topology;

static void buildDescriptor(DESCRIPTOR *d)
{
    memset(d, 0, sizeof(*d));
    rangeAny.FormatSize = sizeof(rangeAny);
    rangeList[0] = &rangeAny;
    categories[0].Data1 = 1; categories[1].Data1 = 2;
    topology.CategoriesCount = 2;
    topology.Categories = categories;
    d->Header.NumberOfStreams = 2;
    d->Header.SizeOfHwStreamInformation = sizeof(WKS_STREAM_INFORMATION);
    d->Header.Topology = &topology;
    d->Stream[0].NumberOfPossibleInstances = 2;
    d->Stream[0].DataFlow = KSPIN_DATAFLOW_OUT;       /* reads */
    d->Stream[0].NumberOfFormatArrayEntries = 1;
    d->Stream[0].StreamFormatsArray = (PVOID *)rangeList;
    d->Stream[1].NumberOfPossibleInstances = 1;
    d->Stream[1].DataFlow = KSPIN_DATAFLOW_IN;        /* writes */
    d->Stream[1].NumberOfFormatArrayEntries = 1;
    d->Stream[1].StreamFormatsArray = (PVOID *)rangeList;
}

static VOID WKS_STREAMAPI miniReceive(WKS_SRB *s);

static void srbReady(WKS_SRB *s)
{
    if (!s->StreamObject) StreamClassDeviceNotification(WKS_ReadyForNextDeviceRequest, s->HwDeviceExtension);
    else if (s->Flags & WKS_SRB_HW_FLAGS_DATA_TRANSFER) StreamClassStreamNotification(WKS_ReadyForNextStreamDataRequest, s->StreamObject);
    else StreamClassStreamNotification(WKS_ReadyForNextStreamControlRequest, s->StreamObject);
}
/* An SRB given back, by the one call the DDK gives for both notifications. */
static void srbDone(WKS_SRB *s, NTSTATUS status)
{
    s->Status = status;
    StreamClassCompleteRequestAndMarkQueueReady(s);
}
/* A read or write given back: its queue was made ready when it was taken. */
static void dataDone(WKS_SRB *s, NTSTATUS status)
{
    s->Status = status;
    StreamClassStreamNotification(WKS_StreamRequestComplete, s->StreamObject, s);
}

static int heldFind(WKS_SRB *s) { int i; for (i = 0; i < nheld; ++i) if (held[i] == s) return i; return -1; }
static void heldRemove(WKS_SRB *s)
{
    int i = heldFind(s);
    if (i < 0) return;
    memmove(held + i, held + i + 1, sizeof(held[0]) * (size_t)(nheld - i - 1));
    --nheld;
}

/* A read given back with its frame filled through the headers' Data, the way a minidriver that has the address does. */
static void readFinish(WKS_SRB *s, NTSTATUS status)
{
    PKSSTREAM_HEADER h = s->CommandData.Pointer;
    ULONG i;
    heldRemove(s);
    if (NT_SUCCESS(status) && !(s->Command == WKS_SRB_WRITE_DATA)) {
        PUCHAR at = (PUCHAR)h;
        for (i = 0; i < s->NumberOfBuffers; ++i) {
            PKSSTREAM_HEADER x = (PKSSTREAM_HEADER)at;
            if (x->Data && x->FrameExtent) { memset(x->Data, mini.Pattern + (int)i, x->FrameExtent); x->DataUsed = x->FrameExtent; }
            at += x->Size ? x->Size : sizeof(KSSTREAM_HEADER);
        }
    }
    dataDone(s, status);
}

static void lowAnswer(PVOID context)
{
    WKS_SRB *s = context;
    heldRemove(s);
    if (s->Command == WKS_SRB_READ_DATA || s->Command == WKS_SRB_WRITE_DATA) dataDone(s, STATUS_CANCELLED);
    else srbDone(s, STATUS_SUCCESS);
}

static VOID WKS_STREAMAPI miniCancel(WKS_SRB *s)
{
    if (mini.Cancels < MAXHELD) mini.CancelledSrb[mini.Cancels] = s;
    ++mini.Cancels;
    if (mini.CancelMode == 1) { heldRemove(s); dataDone(s, STATUS_CANCELLED); }
    else if (mini.CancelMode == 2) StreamClassCallAtNewPriority(s->StreamObject, s->HwDeviceExtension, WKS_PRIORITY_LOW, lowAnswer, s);
}

static VOID WKS_STREAMAPI irqHigh(PVOID ext)
{
    (void)ext;
    hardware.Priorities[3] = KeGetCurrentIrql();
    CHECK(hardware.Interrupt.Busy);
}

static VOID WKS_STREAMAPI irqLowToHigh(PVOID ext)
{
    hardware.Priorities[2] = KeGetCurrentIrql();
    CHECK(hardware.Interrupt.Busy);
    StreamClassCallAtNewPriority(NULL, ext, WKS_PRIORITY_HIGH, irqHigh, ext);
}

static VOID WKS_STREAMAPI irqLow(PVOID ext)
{
    hardware.Priorities[1] = KeGetCurrentIrql();
    StreamClassCallAtNewPriority(NULL, ext, WKS_PRIORITY_LOW_TO_HIGH, irqLowToHigh, ext);
}

static VOID WKS_STREAMAPI irqDispatch(PVOID ext)
{
    hardware.Priorities[0] = KeGetCurrentIrql();
    StreamClassCallAtNewPriority(NULL, ext, WKS_PRIORITY_LOW, irqLow, ext);
}

static BOOLEAN WKS_STREAMAPI miniInterrupt(PVOID ext)
{
    CHECK(KeGetCurrentIrql() == hardware.Interrupt.Level && hardware.Interrupt.Busy);
    if (!hardware.Asserted) return FALSE;
    hardware.Asserted = FALSE;
    ++hardware.Interrupts;
    if (nheld) {
        WKS_SRB *r = held[0];
        CHECK(r->HwDeviceExtension == ext);
        if (hardware.LastBounce) memset(hardware.LastBounce, mini.Pattern, 8);
        ((PKSSTREAM_HEADER)r->CommandData.Pointer)->DataUsed = 8;
        heldRemove(r);
        dataDone(r, STATUS_SUCCESS);
    } else {
        StreamClassCallAtNewPriority(NULL, ext, WKS_PRIORITY_DISPATCH, irqDispatch, ext);
    }
    return TRUE;
}

static STRM_FILTER *checkFilterClose;

static VOID WKS_STREAMAPI miniReceive(WKS_SRB *s)
{
    LOGENT *e = &mlog[nlog < MAXLOG ? nlog++ : MAXLOG - 1];
    e->Command = s->Command;
    e->Stream = s->StreamObject ? s->StreamObject->StreamNumber : 0xFFFF;
    e->Srb = s;
    e->Irql = KeGetCurrentIrql();
    e->Locks = K_SpinLocksHeld();
    e->Inst = s->HwInstanceExtension;
    if (checkFilterClose && s->Command == WKS_SRB_CLOSE_DEVICE_INSTANCE) {
        CHECK(e->Inst == checkFilterClose->InstanceExt);
        CHECK(checkFilterClose->CloseRequest == NULL);
        checkFilterClose = NULL;
    }
    e->Seq = ++K_Seq;
    if (mini.Uninited && s->Command != WKS_SRB_INITIALIZE_DEVICE) ++mini.AfterUninit;
    if (s->Command == WKS_SRB_CHANGE_POWER_STATE) mini.PowerState = (DEVICE_POWER_STATE)s->CommandData.Value;
    if (mini.HaveFail && s->Command == mini.FailCommand) {
        srbDone(s, mini.FailStatus);
        return;
    }
    switch (s->Command) {
    case WKS_SRB_INITIALIZE_DEVICE: {
        WKS_PORT_CONFIGURATION *c = s->CommandData.Pointer;
        mini.Uninited = 0;
        if (hardware.ProbeStart) {
            CHECK(KeGetCurrentIrql() <= DISPATCH_LEVEL && hardware.ProbedBeforeInitialize);
            CHECK(KeSynchronizeExecution(c->InterruptObject, fire, c->InterruptObject));
        }
        mini.HardwareConfig = *c;
        mini.NumRanges = c->NumberOfAccessRanges;
        if (c->NumberOfAccessRanges) { mini.Range0Start = c->AccessRanges[0].RangeStart; mini.Range0Length = c->AccessRanges[0].RangeLength; }
        c->StreamDescriptorSize = mini.DescriptorSize ? mini.DescriptorSize :
                                  (mini.BadDescriptorSize ? 4 : sizeof(DESCRIPTOR));
        if (mini.HoldInitialize) s->TimeoutCounter = 1;
        else srbDone(s, STATUS_SUCCESS);
        break;
    }
    case WKS_SRB_GET_STREAM_INFO:
        mini.StreamInfoBytes = s->NumberOfBytesToTransfer;
        if (mini.DescriptorSize == sizeof(WKS_STREAM_HEADER)) {
            WKS_STREAM_HEADER *h = s->CommandData.Pointer;
            h->SizeOfHwStreamInformation = sizeof(WKS_STREAM_INFORMATION);
            h->NumberOfStreams = mini.HeaderOnly ? 0 : 1;
        } else buildDescriptor(s->CommandData.Pointer);
        if (mini.FailInitializationCompleteAlloc) K_FailAllocAt = 3; /* after the two pin tables */
        srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_UNINITIALIZE_DEVICE:
        mini.Uninited = 1;
        if (mini.HoldUninit) mini.HeldUninit = s;
        else srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_OPEN_STREAM:
        if (!mini.NoReceiveRoutines) {
            s->StreamObject->ReceiveDataPacket = miniReceive;
            s->StreamObject->ReceiveControlPacket = miniReceive;
        }
        if (mini.OpenDma) s->StreamObject->Dma = TRUE;
        srbDone(s, mini.OpenFailsAfterSet ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS);
        break;
    case WKS_SRB_CHANGE_POWER_STATE:
        if (mini.HoldPower) mini.HeldPower = s;
        else if (mini.PowerFromLow) StreamClassCallAtNewPriority(NULL, s->HwDeviceExtension, WKS_PRIORITY_LOW, lowAnswer, s);
        else srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_UNKNOWN_STREAM_COMMAND:
    case WKS_SRB_UNKNOWN_DEVICE_COMMAND:
        mini.UnknownIrp = s->Irp;
        if (s->Irp && NT_SUCCESS(mini.UnknownStatus)) ((PIRP)s->Irp)->IoStatus.Information = 7;
        srbDone(s, mini.UnknownStatus);
        break;
    case WKS_SRB_GET_DATA_FORMAT:
        mini.FormatCapacity = s->NumberOfBytesToTransfer;
        CHECK(!!s->CommandData.OpenFormat == !!mini.FormatCapacity);
        if (mini.FormatStatus == STATUS_NOT_IMPLEMENTED) {
            srbDone(s, STATUS_NOT_IMPLEMENTED);
            break;
        }
        if (NT_SUCCESS(mini.FormatStatus) && mini.FormatBytes <= mini.FormatCapacity)
            memset(s->CommandData.OpenFormat, 0x5a, mini.FormatBytes);
        s->NumberOfBytesToTransfer = mini.FormatBytes;
        srbDone(s, mini.FormatStatus);
        break;
    case WKS_SRB_SET_DATA_FORMAT:
        if (mini.HoldFormat) mini.HeldFormat = s;
        else srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_CLOSE_STREAM:
        if (mini.CloseStreamMode == 1) mini.HeldClose = s;
        else if (mini.CloseStreamMode == 2) StreamClassCallAtNewPriority(s->StreamObject, s->HwDeviceExtension, WKS_PRIORITY_LOW, lowAnswer, s);
        else srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_SET_STREAM_STATE:
        if (mini.HoldSetState) { mini.HeldState = s; break; }
        mini.State = s->CommandData.Value;
        if (mini.StopCompletesReads && mini.State == KSSTATE_STOP) {
            while (nheld) {
                WKS_SRB *r = held[0];
                heldRemove(r);
                dataDone(r, STATUS_CANCELLED);
            }
        }
        srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_GET_STREAM_STATE:
        s->CommandData.Value = mini.State;
        srbDone(s, STATUS_SUCCESS);
        break;
    case WKS_SRB_READ_DATA:
    case WKS_SRB_WRITE_DATA:
        mini.ChainLen = 0;
        if (s->Irp) {
            PMDL m;
            for (m = ((PIRP)s->Irp)->MdlAddress; m && mini.ChainLen < 4; m = m->Next) {
                mini.ChainSeen[mini.ChainLen] = m;
                mini.MappedSeen[mini.ChainLen++] = m->MappedSystemVa;
            }
        }
        if (nheld < MAXHELD) held[nheld++] = s;
        if (!mini.NoReadyOnReceive) srbReady(s);
        if (mini.CompleteInReceive) readFinish(s, STATUS_SUCCESS);
        break;
    default:
        srbDone(s, STATUS_SUCCESS);
        break;
    }
}

static int countCmd(ULONG command)
{
    int i, n = 0;
    for (i = 0; i < nlog; ++i) if (mlog[i].Command == command) ++n;
    return n;
}
/* The position of the nth (from 0) SRB of the command, or -1. */
static int posOf(ULONG command, int nth)
{
    int i;
    for (i = 0; i < nlog; ++i) if (mlog[i].Command == command && nth-- == 0) return i;
    return -1;
}

/* ------------------------------------------------------------- the harness */

typedef struct {
    PDRIVER_OBJECT Driver;
    PDEVICE_OBJECT Pdo, Fdo;
    STRM_DEV *D;
} DEV;

static WKS_INIT_DATA initData;
static unsigned violationsAtStart;
static PIRP completedOrder[64];
static int nCompleted;
static void (*extraHook)(PIRP irp);
static PKTHREAD completionThread;
static long lastTaken;                          /* points at which a thread gave way in the last sweep run */
static PIO_COMPLETION_ROUTINE nextCompletion;   /* set on the next read's IRP by its originator */
static PVOID nextContext;

static void topHook(PIRP irp)
{
    if (nCompleted < 64 && irp->Stack[1].MajorFunction == IRP_MJ_DEVICE_CONTROL &&
        irp->Stack[1].Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_READ_STREAM)
        completedOrder[nCompleted++] = irp;
    if (extraHook) extraHook(irp);
}

/* The driver below the class: completes at once with success, or (Mode 1) returns pending and completes from a thread of its own, or (Mode 2) fails at once. */
static struct { int Mode; NTSTATUS Status; int HoldPower; int InPower; KEVENT PowerGo; } lower;
/* K_Seq when the driver below last carried out a power request (its completion). */
static long lowerPowerSeq;

static void busBody(void *p)
{
    PIRP irp = p;
    K_Yield();
    if (IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_POWER) lowerPowerSeq = ++K_Seq;
    irp->IoStatus.Status = lower.Status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS pdoDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    if (lower.Mode == 1) {
        IoMarkIrpPending(irp);
        K_Spawn("bus", busBody, irp);
        return STATUS_PENDING;
    }
    if (IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_POWER ||
        IoGetCurrentIrpStackLocation(irp)->MajorFunction == IRP_MJ_SYSTEM_CONTROL) {
        /* HoldPower: a power or system-control request kept inside this dispatch until the test sets PowerGo. */
        if (lower.HoldPower) { lower.InPower = 1; KeWaitForSingleObject(&lower.PowerGo, Executive, KernelMode, FALSE, NULL); lower.InPower = 0; }
        lowerPowerSeq = ++K_Seq;
    }
    irp->IoStatus.Status = lower.Mode == 2 ? lower.Status : STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return irp->IoStatus.Status;
}

static void fillInit(void)
{
    memset(&initData, 0, sizeof(initData));
    initData.HwInitializationDataSize = sizeof(initData);
    initData.HwReceivePacket = miniReceive;
    initData.HwCancelPacket = miniCancel;
    initData.DeviceExtensionSize = 32;
    initData.PerRequestExtensionSize = 8;
    initData.PerStreamExtensionSize = 16;
    initData.FilterInstanceExtensionSize = (ULONG)mini.SizeOfInstance;
    initData.TurnOffSynchronization = (BOOLEAN)!mini.Sync;
}

/* A fresh kernel, a driver object, the minidriver registered, a PDO under it. */
static void begin(DEV *x, int sync, int instanceSize)
{
    int i;
    K_Init();
    memset(&mini, 0, sizeof(mini));
    mini.FormatStatus = STATUS_NOT_IMPLEMENTED;
    memset(&hardware, 0, sizeof(hardware));
    memset(hardware.Priorities, 0xff, sizeof(hardware.Priorities));
    mini.Sync = sync;
    mini.SizeOfInstance = instanceSize;
    mini.Pattern = 0x50;
    nlog = 0; nheld = 0; nCompleted = 0; extraHook = NULL; completionThread = NULL;
    lower.Mode = 0; lower.Status = STATUS_SUCCESS; nextCompletion = NULL; lowerPowerSeq = 0;
    lower.HoldPower = 0; lower.InPower = 0;
    KeInitializeEvent(&lower.PowerGo, NotificationEvent, FALSE);
    K_OnTopComplete = topHook;
    violationsAtStart = K_Violations;
    memset(x, 0, sizeof(*x));
    x->Driver = K_NewDriver();
    fillInit();
    CHECK(StreamClassRegisterAdapter(x->Driver, NULL, &initData) == STATUS_SUCCESS);
    {
        PDRIVER_OBJECT pdoDriver = K_NewDriver();
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) pdoDriver->MajorFunction[i] = pdoDispatch;
        x->Pdo = K_NewPdo(pdoDriver);
    }
}

static NTSTATUS addDev(DEV *x)
{
    NTSTATUS st = x->Driver->DriverExtension->AddDevice(x->Driver, x->Pdo);
    if (NT_SUCCESS(st)) {
        x->Fdo = x->Pdo->AttachedDevice;
        x->D = devOf(x->Fdo);
        completionThread = K_LastSystemThread();
    }
    return st;
}

/* An IRP of a major function, ready to send to the device: its location filled in. */
static PIRP newIrp(UCHAR major, UCHAR minor, PFILE_OBJECT file)
{
    PIRP irp = K_NewIrp();
    PIO_STACK_LOCATION s = &irp->Stack[1];
    s->MajorFunction = major;
    s->MinorFunction = minor;
    s->FileObject = file;
    irp->RequestorMode = KernelMode;
    return irp;
}

/* Sent and checked to be answered as its status says: a completed IRP when the status is not pending, pending marked when it is. */
static NTSTATUS sendNow(PDEVICE_OBJECT dev, PIRP irp)
{
    NTSTATUS st = K_Send(dev, irp);
    if (st == STATUS_PENDING) {
        CHECK(irp->MarkedPending);
    } else {
        CHECK(irp->Completed == 1);
        CHECK(irp->IoStatus.Status == st);
    }
    return st;
}

static NTSTATUS pnp(DEV *x, UCHAR minor)
{
    PIRP irp = newIrp(IRP_MJ_PNP, minor, NULL);
    NTSTATUS st = sendNow(x->Fdo, irp);
    K_FreeIrp(irp);
    return st;
}
static NTSTATUS startDev(DEV *x) { return pnp(x, IRP_MN_START_DEVICE); }

typedef struct { PFILE_OBJECT File; NTSTATUS Status; } OPENED;

static PFILE_OBJECT newFile(PFILE_OBJECT related, PCWSTR name)
{
    PFILE_OBJECT f = calloc(1, sizeof(*f));
    f->RelatedFileObject = related;
    if (name) RtlInitUnicodeString(&f->FileName, name);
    return f;
}
static PFILE_OBJECT tOpenFilter(DEV *x, NTSTATUS *st)
{
    PFILE_OBJECT f = newFile(NULL, NULL);
    PIRP irp = newIrp(IRP_MJ_CREATE, 0, f);
    NTSTATUS s = sendNow(x->Fdo, irp);
    if (st) *st = s;
    K_FreeIrp(irp);
    if (!NT_SUCCESS(s)) { free(f); return NULL; }
    return f;
}

typedef struct { KSPIN_CONNECT C; KSDATAFORMAT F; } CONNECT;
static PFILE_OBJECT tOpenPin(DEV *x, PFILE_OBJECT filter, ULONG pinId, NTSTATUS *st)
{
    static CONNECT blob;
    PFILE_OBJECT f = newFile(filter, L"Pin");
    PIRP irp = newIrp(IRP_MJ_CREATE, 0, f);
    NTSTATUS s;
    memset(&blob, 0, sizeof(blob));
    blob.C.PinId = pinId;
    blob.F.FormatSize = sizeof(KSDATAFORMAT);
    irp->TestConnect = &blob;
    irp->TestConnectSize = sizeof(blob);
    s = sendNow(x->Fdo, irp);
    if (st) *st = s;
    K_FreeIrp(irp);
    if (!NT_SUCCESS(s)) { free(f); return NULL; }
    return f;
}
static void cleanupFile(DEV *x, PFILE_OBJECT f)
{
    PIRP irp = newIrp(IRP_MJ_CLEANUP, 0, f);
    CHECK(sendNow(x->Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
}
static void closeFile(DEV *x, PFILE_OBJECT f)
{
    PIRP irp = newIrp(IRP_MJ_CLOSE, 0, f);
    CHECK(sendNow(x->Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    free(f);
}
static void cleanupAndClose(DEV *x, PFILE_OBJECT f) { cleanupFile(x, f); closeFile(x, f); }


/* A read: one header over a buffer of the given size. */
typedef struct {
    KSSTREAM_HEADER Header;
    unsigned char Buffer[256];
    PIRP Irp;
} READ;

static PIRP sendReadC(DEV *x, PFILE_OBJECT pin, READ *r, ULONG frame, NTSTATUS *st, int preCancel)
{
    PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, pin);
    PIO_STACK_LOCATION s = &irp->Stack[1];
    NTSTATUS status;
    irp->Cancel = (BOOLEAN)preCancel;
    if (nextCompletion) {
        IoSetCompletionRoutine(irp, nextCompletion, nextContext, TRUE, TRUE, TRUE);
        nextCompletion = NULL;
    }
    memset(&r->Header, 0, sizeof(r->Header));
    memset(r->Buffer, 0xEE, sizeof(r->Buffer));
    r->Header.Size = sizeof(KSSTREAM_HEADER);
    r->Header.FrameExtent = frame;
    r->Header.Data = r->Buffer;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
    s->Parameters.DeviceIoControl.OutputBufferLength = sizeof(KSSTREAM_HEADER);
    irp->UserBuffer = &r->Header;
    r->Irp = irp;
    status = sendNow(x->Fdo, irp);
    if (st) *st = status;
    return irp;
}

static PIRP sendRead(DEV *x, PFILE_OBJECT pin, READ *r, ULONG frame, NTSTATUS *st) { return sendReadC(x, pin, r, frame, st, 0); }

static PIRP sendPinState(PFILE_OBJECT pin, KSSTATE state, KSSTATE *storage)
{
    static KSPROPERTY prop;
    PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, pin);
    PIO_STACK_LOCATION s = &irp->Stack[1];
    static const GUID connection = { STATIC_KSPROPSETID_Connection };
    memset(&prop, 0, sizeof(prop));
    prop.Set = connection;
    prop.Id = KSPROPERTY_CONNECTION_STATE;
    prop.Flags = KSPROPERTY_TYPE_SET;
    *storage = state;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_PROPERTY;
    s->Parameters.DeviceIoControl.InputBufferLength = sizeof(prop);
    s->Parameters.DeviceIoControl.Type3InputBuffer = &prop;
    s->Parameters.DeviceIoControl.OutputBufferLength = sizeof(KSSTATE);
    irp->UserBuffer = storage;
    return irp;
}

/* What every scenario ends with: everything removed, closed and settled, nothing the image holds still held. */
static void finishN(DEV *x, const char *name, long poolLeft)
{
    K_Settle();
    K_PreemptAt = 0;
    K_DestroyDriver(x->Driver);
    K_FreeDevices();
    if (K_PoolLive() != poolLeft) { printf("FAIL %s: pool left: %ld blocks, not %ld\n", name, K_PoolLive(), poolLeft); ++failures; }
    CHECK(K_MdlLive() == 0);
    CHECK(K_MdlLocked() == 0);
    CHECK(K_MdlMapped() == 0);
    CHECK(K_WorkItemsLive() == poolLeft);                  /* the one record a failed thread creation keeps has its work item */
    CHECK(K_InterfacesLive() == 0);
    CHECK(K_SpinLocksHeld() == 0);
    if (K_Violations != violationsAtStart) { printf("FAIL %s: %u kernel violations\n", name, K_Violations - violationsAtStart); ++failures; }
    CHECK(mini.AfterUninit == 0);
    K_Shutdown();
}
static void finish(DEV *x, const char *name) { finishN(x, name, 0); }

/* ------------------------------------------------------------- cases */

static void removeDev(DEV *x);

static PIRP submitDmaRead(DEV *x, PFILE_OBJECT pin, PKSSTREAM_HEADER headers, ULONG count, NTSTATUS *status)
{
    PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, pin);
    PIO_STACK_LOCATION stack = &irp->Stack[1];
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
    stack->Parameters.DeviceIoControl.OutputBufferLength = count * sizeof(*headers);
    irp->UserBuffer = headers;
    *status = sendNow(x->Fdo, irp);
    return irp;
}

static NTSTATUS startHardware(DEV *x)
{
    CM_RESOURCE_LIST list;
    CM_PARTIAL_RESOURCE_DESCRIPTOR *irq;
    PIRP irp;
    NTSTATUS status;
    memset(&list, 0, sizeof(list));
    list.Count = 1;
    list.List[0].InterfaceType = PCIBus;
    list.List[0].PartialResourceList.Count = 1;
    irq = &list.List[0].PartialResourceList.PartialDescriptors[0];
    irq->Type = CmResourceTypeInterrupt;
    irq->ShareDisposition = CmResourceShareShared;
    irq->u.Interrupt.Level = 8;
    irq->u.Interrupt.Vector = 0x3b;
    irq->u.Interrupt.Affinity = 1;
    irp = newIrp(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    irp->Stack[1].Parameters.StartDevice.AllocatedResourcesTranslated = &list;
    status = sendNow(x->Fdo, irp);
    K_FreeIrp(irp);
    return status;
}

static void hardwareStream(void)
{
    DEV x;
    PFILE_OBJECT filter, pin;
    PHYSICAL_ADDRESS address;
    PUCHAR common;
    ULONG length, i;
    NTSTATUS status;
    READ rd;
    WKS_SRB *srb;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    x.D->Driver->Init.HwInterrupt = miniInterrupt;
    x.D->Driver->Init.BusMasterDMA = TRUE;
    x.D->Driver->Init.Dma24BitAddresses = TRUE;
    x.D->Driver->Init.DmaBufferSize = 16384;
    CHECK(startHardware(&x) == STATUS_SUCCESS);
    CHECK(mini.HardwareConfig.InterruptObject == &hardware.Interrupt && hardware.Vector == 0x3b &&
          hardware.Affinity == 1 && hardware.Mode == LevelSensitive && hardware.Shared &&
          mini.HardwareConfig.BusInterruptLevel == 8 && mini.HardwareConfig.BusInterruptVector == 0x3b);
    CHECK(mini.HardwareConfig.DmaAdapterObject == &hardware.Adapter && !hardware.Dma32);
    CHECK(nlog == 3 && mlog[0].Irql == 8 && mlog[1].Irql == 8 && mlog[2].Irql == 8);
    common = StreamClassGetDmaBuffer(x.D->Ext);
    CHECK(common != NULL && common[0] == 0 && common[16383] == 0);
    address = StreamClassGetPhysicalAddress(x.D->Ext, NULL, common + 17, WKS_DMA_COMMON_BUFFER, &length);
    CHECK(address.QuadPart == 0x40011 && length == 16384 - 17);
    address = StreamClassGetPhysicalAddress(x.D->Ext, NULL, common + 16384, WKS_DMA_COMMON_BUFFER, &length);
    CHECK(address.QuadPart == 0 && !length);
    CHECK(!KeSynchronizeExecution(&hardware.Interrupt, fire, &hardware.Interrupt));
    hardware.Asserted = TRUE;
    CHECK(KeSynchronizeExecution(&hardware.Interrupt, fire, &hardware.Interrupt));
    K_Settle();
    CHECK(hardware.Priorities[0] == DISPATCH_LEVEL && hardware.Priorities[1] == PASSIVE_LEVEL &&
          hardware.Priorities[2] == 8 && hardware.Priorities[3] == 8);

    mini.OpenDma = 1;
    filter = tOpenFilter(&x, &status);
    CHECK(filter && status == STATUS_SUCCESS);
    pin = tOpenPin(&x, filter, 0, &status);
    CHECK(pin && status == STATUS_SUCCESS);
    if (pin) {
        PHYSICAL_ADDRESS translated;
        hardware.FailList = 1;
        sendRead(&x, pin, &rd, 64, &status);
        CHECK(status == STATUS_INSUFFICIENT_RESOURCES && !hardware.Lists && !K_MdlLive() && !nheld);
        K_FreeIrp(rd.Irp);
        {
            UCHAR data[2 * PAGE_SIZE + 64];
            PUCHAR at = (PUCHAR)(((ULONG_PTR)data + PAGE_SIZE - 1) & ~(ULONG_PTR)(PAGE_SIZE - 1)) + PAGE_SIZE - 16;
            KSSTREAM_HEADER headers[2];
            PIRP irp;
            memset(headers, 0, sizeof(headers));
            for (i = 0; i < 2; ++i) {
                headers[i].Size = sizeof(headers[0]);
                headers[i].FrameExtent = 64;
                headers[i].Data = at + i * 64;
            }
            hardware.FailList = 2;
            irp = submitDmaRead(&x, pin, headers, 2, &status);
            CHECK(status == STATUS_INSUFFICIENT_RESOURCES && !hardware.Lists && !K_MdlLive() && !nheld);
            K_FreeIrp(irp);
            irp = submitDmaRead(&x, pin, headers, 1, &status);
            CHECK(status == STATUS_PENDING && nheld == 1);
            srb = held[0];
            CHECK(srb->NumberOfPhysicalPages == 2 && srb->NumberOfScatterGatherElements == 2 && hardware.Lists == 1);
            CHECK(srb->ScatterGatherBuffer[0].PhysicalAddress == 0x80ff0 &&
                  srb->ScatterGatherBuffer[0].Length == 16);
            CHECK(srb->ScatterGatherBuffer[1].PhysicalAddress == 0xc0000 &&
                  srb->ScatterGatherBuffer[1].Length == 48);
            address = StreamClassGetPhysicalAddress(x.D->Ext, srb, at + 20, WKS_DMA_SRB_DATA, &length);
            CHECK(address.QuadPart == 0xc0004 && length == 44);
            translated = StreamClassGetPhysicalAddress(x.D->Ext, NULL, srb->SRBExtension,
                                                       WKS_DMA_REQUEST_EXTENSION, &length);
            CHECK(translated.QuadPart != 0 && length == 8);
            hardware.Asserted = TRUE;
            CHECK(KeSynchronizeExecution(&hardware.Interrupt, fire, &hardware.Interrupt));
            CHECK(!irp->Completed && hardware.Lists == 1);
            K_Settle();
            CHECK(irp->Completed && irp->IoStatus.Status == STATUS_SUCCESS && !hardware.Lists);
            K_FreeIrp(irp);
        }

        hardware.MapHigh = TRUE;
        hardware.FailContiguous = TRUE;
        sendRead(&x, pin, &rd, 64, &status);
        CHECK(status == STATUS_INSUFFICIENT_RESOURCES && !hardware.Lists && !K_MdlLive() && !nheld);
        K_FreeIrp(rd.Irp);
        hardware.FailContiguous = FALSE;
        sendRead(&x, pin, &rd, 64, &status);
        CHECK(status == STATUS_PENDING && nheld == 1 && hardware.Contiguous == 1);
        CHECK(held[0]->NumberOfScatterGatherElements == 1 &&
              held[0]->ScatterGatherBuffer[0].PhysicalAddress == 0x20000 &&
              held[0]->ScatterGatherBuffer[0].Length == 64);
        hardware.Asserted = TRUE;
        CHECK(KeSynchronizeExecution(&hardware.Interrupt, fire, &hardware.Interrupt));
        K_Settle();
        CHECK(rd.Irp->Completed && rd.Irp->IoStatus.Status == STATUS_SUCCESS && !hardware.Contiguous);
        CHECK(rd.Header.DataUsed == 8 && rd.Buffer[8] == 0xee && hardware.Interrupts == 3);
        for (i = 0; i < 8; ++i) CHECK(rd.Buffer[i] == mini.Pattern);
        K_FreeIrp(rd.Irp);
        cleanupAndClose(&x, pin);
    }
    cleanupAndClose(&x, filter);
    CHECK(pnp(&x, IRP_MN_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(!x.D->Interrupt && !x.D->Adapter && !StreamClassGetDmaBuffer(x.D->Ext));
    CHECK(!hardware.Adapters && !hardware.Lines && !hardware.Common && !hardware.Lists);
    x.D->Driver->Init.Dma24BitAddresses = FALSE;
    CHECK(startHardware(&x) == STATUS_SUCCESS && hardware.Dma32);
    removeDev(&x);
    CHECK(!hardware.Adapters && !hardware.Lines && !hardware.Common && !hardware.Lists);
    finish(&x, "stream hardware");
}

static BOOLEAN NTAPI notifyFromMiniSync(PVOID context)
{
    StreamClassCallAtNewPriority(NULL, context, WKS_PRIORITY_DISPATCH, irqDispatch, context);
    return TRUE;
}

static void unsynchronizedHardware(void)
{
    DEV x;
    begin(&x, 0, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    x.D->Driver->Init.HwInterrupt = miniInterrupt;
    hardware.ProbeStart = hardware.Asserted = TRUE;
    CHECK(startHardware(&x) == STATUS_SUCCESS);
    CHECK(hardware.Interrupts == 1 && !hardware.Asserted);
    CHECK(nlog == 3 && mlog[0].Irql <= DISPATCH_LEVEL);
    K_Settle();
    CHECK(hardware.Priorities[0] == DISPATCH_LEVEL && hardware.Priorities[1] == PASSIVE_LEVEL);
    CHECK(hardware.Priorities[2] == 8 && hardware.Priorities[3] == 8);
    hardware.Priorities[0] = (KIRQL)0xff;
    CHECK(KeSynchronizeExecution(&hardware.Interrupt, notifyFromMiniSync, x.D->Ext));
    K_Settle();
    CHECK(hardware.Priorities[0] == (KIRQL)0xff);
    removeDev(&x);
    CHECK(!hardware.Lines);
    finish(&x, "unsynchronized stream interrupt");
}

static void hardwareErrors(void)
{
    unsigned scenario;
    for (scenario = 0; scenario < 5; ++scenario) {
        DEV x;
        begin(&x, (scenario != 4), 0);
        CHECK(addDev(&x) == STATUS_SUCCESS);
        x.D->Driver->Init.HwInterrupt = miniInterrupt;
        x.D->Driver->Init.BusMasterDMA = TRUE;
        x.D->Driver->Init.DmaBufferSize = 256;
        hardware.FailAdapter = scenario == 0;
        hardware.FailCommon = scenario == 1;
        hardware.FailLine = scenario == 2;
        mini.HaveFail = scenario >= 3;
        mini.FailCommand = scenario == 3 ? WKS_SRB_INITIALIZE_DEVICE : WKS_SRB_GET_STREAM_INFO;
        mini.FailStatus = STATUS_UNSUCCESSFUL;
        CHECK(startHardware(&x) == (scenario >= 3 ? STATUS_UNSUCCESSFUL : STATUS_INSUFFICIENT_RESOURCES));
        CHECK(!x.D->Interrupt && !x.D->Adapter && !StreamClassGetDmaBuffer(x.D->Ext) && !x.D->Started);
        CHECK(!hardware.Lines && !hardware.Adapters && !hardware.Common && !hardware.Lists);
        CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == (scenario == 4 ? 1 : 0));
        if (scenario == 4) CHECK(mlog[0].Irql == PASSIVE_LEVEL);
        removeDev(&x);
        finish(&x, "stream hardware errors");
    }
}

static void registration(void)
{
    DEV x;
    WKS_INIT_DATA data;
    PDRIVER_OBJECT drv;
    begin(&x, 1, 0);
    drv = K_NewDriver();
    data = initData;
    CHECK(StreamClassRegisterAdapter(NULL, NULL, &data) == STATUS_INVALID_PARAMETER);
    CHECK(StreamClassRegisterAdapter(drv, NULL, NULL) == STATUS_INVALID_PARAMETER);
    data.HwInitializationDataSize = WKS_INIT_DATA_MINIMUM - 1;
    CHECK(StreamClassRegisterAdapter(drv, NULL, &data) == STATUS_REVISION_MISMATCH);
    data = initData;
    data.HwReceivePacket = NULL;
    CHECK(StreamClassRegisterAdapter(drv, NULL, &data) == STATUS_INVALID_PARAMETER);
    CHECK(IoGetDriverObjectExtension(drv, (PVOID)StreamClassRegisterAdapter) == NULL);
    CHECK(drv->DriverExtension->AddDevice == NULL && drv->MajorFunction[IRP_MJ_PNP] == NULL);
    K_FailExtensionAlloc = 1;
    data = initData;
    CHECK(StreamClassRegisterAdapter(drv, NULL, &data) == STATUS_INSUFFICIENT_RESOURCES);
    K_FailExtensionAlloc = 0;
    CHECK(drv->DriverExtension->AddDevice == NULL);
    /* A larger structure is accepted and only the known part read. */
    {
        union { WKS_INIT_DATA D; unsigned char Raw[sizeof(WKS_INIT_DATA) + 16]; } big;
        STRM_DRIVER *ext;
        memset(&big, 0, sizeof(big));
        big.D = initData;
        big.D.HwInitializationDataSize = sizeof(big);
        CHECK(StreamClassRegisterAdapter(drv, NULL, &big.D) == STATUS_SUCCESS);
        ext = IoGetDriverObjectExtension(drv, (PVOID)StreamClassRegisterAdapter);
        CHECK(ext && ext->Init.HwInitializationDataSize == sizeof(WKS_INIT_DATA) && ext->Init.HwReceivePacket == miniReceive);
    }
    CHECK(drv->DriverExtension->AddDevice == addDevice);
    CHECK(drv->DriverUnload == unload);
    CHECK(drv->MajorFunction[IRP_MJ_CREATE] == dispatchCreate && drv->MajorFunction[IRP_MJ_CLEANUP] == dispatchCleanup);
    CHECK(drv->MajorFunction[IRP_MJ_CLOSE] == dispatchClose && drv->MajorFunction[IRP_MJ_DEVICE_CONTROL] == dispatchControl);
    CHECK(drv->MajorFunction[IRP_MJ_PNP] == dispatchPnp && drv->MajorFunction[IRP_MJ_POWER] == dispatchPower);
    CHECK(drv->MajorFunction[IRP_MJ_SYSTEM_CONTROL] == dispatchPass);
    /* The second registration of a driver object is refused, and leaves the first. */
    CHECK(StreamClassRegisterAdapter(drv, NULL, &initData) == STATUS_OBJECT_NAME_COLLISION);
    /* A driver object that never registered has no device made for it. */
    {
        PDRIVER_OBJECT bare = K_NewDriver();
        CHECK(addDevice(bare, x.Pdo) == STATUS_INVALID_DEVICE_REQUEST);
        K_DestroyDriver(bare);
    }
    K_DestroyDriver(drv);
    finish(&x, "registration");
}

/* A device made, removed and everything of it given back. */
static void removeDev(DEV *x) { CHECK(pnp(x, IRP_MN_REMOVE_DEVICE) == STATUS_SUCCESS); }

static void addDevice_(void)
{
    DEV x;
    PDEVICE_OBJECT pdo;
    /* The made device: its flags, its reference for the FDO and one for the thread, the thread running. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(x.Fdo->DeviceType == FILE_DEVICE_KS);
    CHECK((x.Fdo->Flags & DO_DIRECT_IO) && !(x.Fdo->Flags & DO_DEVICE_INITIALIZING));
    CHECK(x.Fdo->AttachedTo == x.Pdo);
    CHECK(x.D->Refs == 2);
    CHECK(completionThread && !K_Ended(completionThread));
    CHECK(!x.D->Started && !x.D->FdoExt->Gone);
    pdo = x.Pdo;
    removeDev(&x);
    CHECK(pdo->AttachedDevice == NULL);
    K_Settle();
    CHECK(K_Ended(completionThread));       /* removal asks the thread to end; it drops the reference it was made with */
    finish(&x, "addDevice");

    /* IoCreateDevice fails: nothing of the class is left. */
    begin(&x, 1, 0);
    K_FailCreateDeviceAt = 2;
    CHECK(addDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_PoolLive() == 1 && K_LastSystemThread() == NULL);   /* the driver extension */
    finish(&x, "addDevice: create");

    /* The record's allocation fails: the device object deleted. */
    begin(&x, 1, 0);
    K_FailAllocAt = 1;
    CHECK(addDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_PoolLive() == 1 && K_LastSystemThread() == NULL);       /* the driver's extension */
    finishN(&x, "addDevice: alloc", 0);

    /* The work item of the device's timer fails: the record freed, no thread made. */
    begin(&x, 1, 0);
    K_FailWorkItemAt = 1;
    CHECK(addDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_PoolLive() == 1 && K_LastSystemThread() == NULL);
    finish(&x, "addDevice: work item");

}

static void addDeviceNoThread(void)
{
    DEV x;
    /* The thread cannot be made: it is told to end and the record kept for the session, as nothing runs on it. */
    begin(&x, 1, 0);
    K_FailThread = 1;
    CHECK(addDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_LastSystemThread() == NULL);
    CHECK(K_PoolLive() == 2);               /* the driver's extension and the kept record */
    finishN(&x, "addDevice: no thread", 1);

}

static void addDeviceThreadFails(void)
{
    DEV x;
    /* The creation fails after the thread was made runnable (WINWDM.386's order): the thread ends and frees the record, nothing runs on freed memory. */
    begin(&x, 1, 0);
    K_FailThread = 2;
    CHECK(addDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_LastSystemThread() != NULL && !K_Ended(K_LastSystemThread()));
    CHECK(K_PoolLive() == 2);               /* the record, still held by the thread */
    K_Settle();
    CHECK(K_Ended(K_LastSystemThread()));
    CHECK(K_PoolLive() == 1);
    finish(&x, "addDevice: thread then failure");

    /* The attach fails: the thread made is told to end, and frees the record when it does. */
    begin(&x, 1, 0);
    K_FailAttach = 1;
    CHECK(addDev(&x) == STATUS_NO_SUCH_DEVICE);
    CHECK(K_PoolLive() == 2);
    K_Settle();
    CHECK(K_Ended(K_LastSystemThread()));
    CHECK(K_PoolLive() == 1);
    finish(&x, "addDevice: attach");
}

static void startStop(void)
{
    DEV x;
    int i;
    CM_RESOURCE_LIST list;
    PIRP irp;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    CHECK(x.D->Started && x.D->PinCount == 2);
    CHECK(mini.StreamInfoBytes == sizeof(DESCRIPTOR));
    CHECK(nlog == 3 && mlog[0].Command == WKS_SRB_INITIALIZE_DEVICE && mlog[1].Command == WKS_SRB_GET_STREAM_INFO && mlog[2].Command == WKS_SRB_INITIALIZATION_COMPLETE);
    for (i = 0; i < nlog; ++i) CHECK(mlog[i].Irql == DISPATCH_LEVEL && mlog[i].Locks == 1);   /* under the class's synchronization */
    CHECK(K_InterfacesLive() == 2 && K_InterfacesOn() == 2);
    CHECK(x.D->Ticking && x.D->TickOutstanding == 1);
    CHECK(mini.NumRanges == 0);
    /* The second second of the tick runs the time-out pass; stopping ends the tick. */
    K_Advance(2500000);
    CHECK(x.D->TickOutstanding == 1);
    CHECK(pnp(&x, IRP_MN_QUERY_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(pnp(&x, IRP_MN_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(!x.D->Started && x.D->PinCount == 0 && x.D->Desc == NULL);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
    CHECK(K_InterfacesLive() == 0 && K_InterfacesOn() == 0);
    CHECK(!x.D->Ticking && x.D->TickOutstanding == 0);
    K_Advance(5000000);
    CHECK(x.D->TickOutstanding == 0 && !x.D->TickDpc.Queued);
    /* A create on a stopped device is not served. */
    {
        NTSTATUS st;
        CHECK(tOpenFilter(&x, &st) == NULL && st == STATUS_DEVICE_NOT_READY);
    }
    /* A start again runs the sequence again. */
    CHECK(startDev(&x) == STATUS_SUCCESS);
    CHECK(countCmd(WKS_SRB_INITIALIZE_DEVICE) == 2 && countCmd(WKS_SRB_GET_STREAM_INFO) == 2);
    CHECK(x.D->Started && x.D->PinCount == 2 && K_InterfacesOn() == 2);
    removeDev(&x);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 2 && mini.AfterUninit == 0);
    finish(&x, "start and stop");

    /* The port resource becomes an access range. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    memset(&list, 0, sizeof(list));
    list.Count = 1;
    list.List[0].PartialResourceList.Count = 1;
    list.List[0].PartialResourceList.PartialDescriptors[0].Type = CmResourceTypePort;
    list.List[0].PartialResourceList.PartialDescriptors[0].u.Generic.Start.QuadPart = 0x1234;
    list.List[0].PartialResourceList.PartialDescriptors[0].u.Generic.Length = 8;
    irp = newIrp(IRP_MJ_PNP, IRP_MN_START_DEVICE, NULL);
    irp->Stack[1].Parameters.StartDevice.AllocatedResourcesTranslated = &list;
    CHECK(sendNow(x.Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(mini.NumRanges == 1 && mini.Range0Start == 0x1234 && mini.Range0Length == 8);
    removeDev(&x);
    finish(&x, "start: resources");

    /* The device's own refusal of its initialization: no uninitialize follows, nothing was initialized. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    mini.HaveFail = 1; mini.FailCommand = WKS_SRB_INITIALIZE_DEVICE; mini.FailStatus = STATUS_UNSUCCESSFUL;
    CHECK(startDev(&x) == STATUS_UNSUCCESSFUL);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0 && !x.D->Started && !x.D->Ticking);
    removeDev(&x);
    finish(&x, "start: initialize fails");

    /* A failure after it initialized uninitializes: a description it cannot give, and a size below the header's. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    mini.HaveFail = 1; mini.FailCommand = WKS_SRB_GET_STREAM_INFO; mini.FailStatus = STATUS_UNSUCCESSFUL;
    CHECK(startDev(&x) == STATUS_UNSUCCESSFUL);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1 && !x.D->Started && x.D->Desc == NULL && x.D->TickOutstanding == 0);
    removeDev(&x);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);      /* removal of a device not started sends none */
    finish(&x, "start: description fails");

    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    mini.BadDescriptorSize = 1;
    CHECK(startDev(&x) == STATUS_INVALID_PARAMETER);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1 && !x.D->Started && K_InterfacesLive() == 0);
    removeDev(&x);
    finish(&x, "start: descriptor size");
}

/* A started device with a filter and a pin of the first stream (reads) open. */
typedef struct {
    DEV X;
    PFILE_OBJECT Filter, Pin;
} RIG;

static STRM_PIN *pinOf(PFILE_OBJECT f) { return f->FsContext; }
static STRM_FILTER *filterOf(PFILE_OBJECT f) { return f->FsContext; }

static void rigUp(RIG *r, int sync, int instance)
{
    NTSTATUS st;
    begin(&r->X, sync, instance);
    CHECK(addDev(&r->X) == STATUS_SUCCESS);
    CHECK(startDev(&r->X) == STATUS_SUCCESS);
    r->Filter = tOpenFilter(&r->X, &st);
    CHECK(r->Filter != NULL);
    r->Pin = tOpenPin(&r->X, r->Filter, 0, &st);
    CHECK(r->Pin != NULL);
}

static NTSTATUS setState(RIG *r, KSSTATE state)
{
    KSSTATE storage;
    PIRP irp = sendPinState(r->Pin, state, &storage);
    NTSTATUS st = sendNow(r->X.Fdo, irp);
    K_FreeIrp(irp);
    return st;
}

static void descriptorBuffer(void)
{
    DEV x;
    int mode;
    for (mode = 0; mode < 3; ++mode) {
        begin(&x, 1, 0);
        CHECK(addDev(&x) == STATUS_SUCCESS);
        mini.DescriptorSize = mode == 2 ? MAX_DESCRIPTOR + 1 : sizeof(WKS_STREAM_HEADER);
        mini.HeaderOnly = mode == 0;
        CHECK(startDev(&x) == (mode == 0 ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER));
        if (mode == 0) CHECK(x.D->Started && x.D->PinCount == 0);
        else CHECK(!x.D->Started && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
        CHECK(mini.StreamInfoBytes == (mode == 2 ? 0 : sizeof(WKS_STREAM_HEADER)));
        removeDev(&x);
        finish(&x, "descriptor buffer");
    }
}

static void streamState(void)
{
    RIG r;
    PIRP irp;
    KSSTATE state;
    PKSPROPERTY prop;
    unsigned i;
    const ULONG invalid[] = { 0, KSPROPERTY_TYPE_GET | KSPROPERTY_TYPE_SET };
    rigUp(&r, 0, 0);
    CHECK(setState(&r, KSSTATE_PAUSE) == STATUS_SUCCESS);
    CHECK(mini.State == KSSTATE_PAUSE && pinOf(r.Pin)->LastState == KSSTATE_PAUSE);
    CHECK(setState(&r, (KSSTATE)(KSSTATE_RUN + 1)) == STATUS_INVALID_PARAMETER);
    CHECK(setState(&r, (KSSTATE)-1) == STATUS_INVALID_PARAMETER);
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        irp = sendPinState(r.Pin, KSSTATE_RUN, &state);
        prop = irp->Stack[1].Parameters.DeviceIoControl.Type3InputBuffer;
        prop->Flags = invalid[i];
        CHECK(sendNow(r.X.Fdo, irp) == STATUS_INVALID_PARAMETER);
        K_FreeIrp(irp);
    }
    CHECK(countCmd(WKS_SRB_SET_STREAM_STATE) == 1 && countCmd(WKS_SRB_GET_STREAM_STATE) == 0);
    CHECK(mini.State == KSSTATE_PAUSE && pinOf(r.Pin)->LastState == KSSTATE_PAUSE);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "stream state validation");
}

static VOID WKS_STREAMAPI initializeTimeout(WKS_SRB *s)
{
    CHECK(s->Command == WKS_SRB_INITIALIZE_DEVICE && s->TimeoutCounter == 0);
    ++mini.InitializeTimeouts;
    srbDone(s, STATUS_UNSUCCESSFUL);
}

static void startupRequests(void)
{
    DEV x;
    int sync;
    for (sync = 0; sync <= 1; ++sync) {
        begin(&x, sync, 0);
        CHECK(addDev(&x) == STATUS_SUCCESS);
        x.D->Driver->Init.HwRequestTimeoutHandler = initializeTimeout;
        mini.HoldInitialize = 1;
        CHECK(startDev(&x) == STATUS_UNSUCCESSFUL);
        CHECK(mini.InitializeTimeouts == 1 && !x.D->Started && !x.D->Ticking && !x.D->TickOutstanding);
        CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0);
        mini.HoldInitialize = 0;
        mini.FailInitializationCompleteAlloc = 1;
        CHECK(startDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(countCmd(WKS_SRB_INITIALIZATION_COMPLETE) == 0 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
        CHECK(!x.D->Started && !x.D->Ticking && K_InterfacesLive() == 0);
        mini.FailInitializationCompleteAlloc = 0;
        CHECK(startDev(&x) == STATUS_SUCCESS);
        CHECK(countCmd(WKS_SRB_INITIALIZATION_COMPLETE) == 1);
        removeDev(&x);
        finish(&x, "startup requests");
    }
}

static void closeUnderMemoryPressure(void)
{
    DEV x;
    NTSTATUS status;
    PFILE_OBJECT filter, pin;
    SIZE_T requestSize;
    begin(&x, 1, 16);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    requestSize = round8(sizeof(STRM_REQ)) + x.D->Driver->Init.PerRequestExtensionSize;
    K_FailAllocBytes = requestSize;
    CHECK(startDev(&x) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!x.D->Started && countCmd(WKS_SRB_INITIALIZE_DEVICE) == 0);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    K_FailAllocBytes = requestSize;
    CHECK(!tOpenFilter(&x, &status) && status == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(countCmd(WKS_SRB_OPEN_DEVICE_INSTANCE) == 0);
    filter = tOpenFilter(&x, &status);
    CHECK(filter && status == STATUS_SUCCESS);
    K_FailAllocBytes = requestSize;
    CHECK(!tOpenPin(&x, filter, 0, &status) && status == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(countCmd(WKS_SRB_OPEN_STREAM) == 0 && x.D->PinOpen[0] == 0);
    pin = tOpenPin(&x, filter, 0, &status);
    CHECK(pin && status == STATUS_SUCCESS);
    K_FailAllocBytes = requestSize;
    cleanupAndClose(&x, pin);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && K_FailAllocBytes == requestSize);
    K_FailAllocBytes = requestSize;
    checkFilterClose = filterOf(filter);
    CHECK(checkFilterClose->CloseRequest != NULL);
    closeFile(&x, filter);
    CHECK(checkFilterClose == NULL);
    checkFilterClose = NULL;
    CHECK(countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1 && K_FailAllocBytes == requestSize);
    K_FailAllocBytes = requestSize;
    CHECK(pnp(&x, IRP_MN_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1 && K_FailAllocBytes == requestSize);
    K_FailAllocBytes = 0;
    CHECK(startDev(&x) == STATUS_SUCCESS);
    K_FailAllocBytes = requestSize;
    CHECK(pnp(&x, IRP_MN_SURPRISE_REMOVAL) == STATUS_SUCCESS);
    CHECK(countCmd(WKS_SRB_SURPRISE_REMOVAL) == 1 && K_FailAllocBytes == requestSize);
    removeDev(&x);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 2 && K_FailAllocBytes == requestSize);
    K_FailAllocBytes = 0;
    finish(&x, "close under memory pressure");
}

static void filterAndPins(void)
{
    DEV x;
    NTSTATUS st;
    PFILE_OBJECT f, p0, p1, bad;
    STRM_FILTER *fp;
    PVOID inst;

    /* The filter closed before its pin: the instance stays open until the pin's close has come, which sends the stream's close first. */
    begin(&x, 1, 16);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    f = tOpenFilter(&x, &st);
    CHECK(f && countCmd(WKS_SRB_OPEN_DEVICE_INSTANCE) == 1);
    fp = filterOf(f);
    inst = mlog[posOf(WKS_SRB_OPEN_DEVICE_INSTANCE, 0)].Inst;
    CHECK(inst && inst == fp->InstanceExt && x.D->OpenFilters == 1);
    p0 = tOpenPin(&x, f, 0, &st);
    CHECK(p0 && countCmd(WKS_SRB_OPEN_STREAM) == 1 && mlog[posOf(WKS_SRB_OPEN_STREAM, 0)].Inst == inst);
    CHECK(x.D->PinOpen[0] == 1 && fp->Pins == 1);
    CHECK(x.D->Refs == 4);                  /* the FDO, the thread, the filter, the pin */
    CHECK(pnp(&x, IRP_MN_QUERY_REMOVE_DEVICE) == STATUS_DEVICE_BUSY);
    closeFile(&x, f);
    CHECK(fp->Closed && fp->Pins == 1 && x.D->OpenFilters == 1);
    CHECK(countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 0);
    CHECK(pnp(&x, IRP_MN_QUERY_REMOVE_DEVICE) == STATUS_DEVICE_BUSY);   /* the instance is still open */
    cleanupFile(&x, p0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 0);                         /* a cleanup closes nothing */
    closeFile(&x, p0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    CHECK(posOf(WKS_SRB_CLOSE_STREAM, 0) < posOf(WKS_SRB_CLOSE_DEVICE_INSTANCE, 0));
    CHECK(mlog[posOf(WKS_SRB_CLOSE_STREAM, 0)].Inst == inst && mlog[posOf(WKS_SRB_CLOSE_DEVICE_INSTANCE, 0)].Inst == inst);
    CHECK(x.D->OpenFilters == 0 && x.D->PinOpen[0] == 0 && x.D->Refs == 2);
    CHECK(IsListEmpty(&x.D->PinList) && IsListEmpty(&x.D->FilterList));
    CHECK(pnp(&x, IRP_MN_QUERY_REMOVE_DEVICE) == STATUS_SUCCESS);
    removeDev(&x);
    finish(&x, "filter closed before its pin");

    /* The usual order, and two pins on the one filter with the filter closed between them. */
    begin(&x, 1, 16);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    f = tOpenFilter(&x, &st);
    p0 = tOpenPin(&x, f, 0, &st);
    p1 = tOpenPin(&x, f, 0, &st);
    CHECK(p0 && p1 && x.D->PinOpen[0] == 2);
    cleanupAndClose(&x, p0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 0);
    closeFile(&x, f);
    CHECK(countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 0 && x.D->OpenFilters == 1);
    cleanupAndClose(&x, p1);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 2 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    CHECK(posOf(WKS_SRB_CLOSE_STREAM, 1) < posOf(WKS_SRB_CLOSE_DEVICE_INSTANCE, 0));
    removeDev(&x);
    finish(&x, "two pins");

    /* A filter with no instance extension sends nothing for its instance. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    f = tOpenFilter(&x, &st);
    CHECK(f && filterOf(f)->InstanceExt == NULL && !filterOf(f)->InstanceOpen);
    p0 = tOpenPin(&x, f, 0, &st);
    cleanupAndClose(&x, p0);
    closeFile(&x, f);
    CHECK(countCmd(WKS_SRB_OPEN_DEVICE_INSTANCE) == 0 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 0);
    CHECK(x.D->OpenFilters == 0);
    removeDev(&x);
    finish(&x, "no instance");

    /* The refusals of a create. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    bad = tOpenFilter(&x, &st);
    CHECK(bad == NULL && st == STATUS_DEVICE_NOT_READY);                /* before the start */
    CHECK(startDev(&x) == STATUS_SUCCESS);
    {
        PFILE_OBJECT g = newFile(NULL, L"\\GLOBAL");                    /* the reference string, in either case */
        PIRP irp = newIrp(IRP_MJ_CREATE, 0, g);
        CHECK(sendNow(x.Fdo, irp) == STATUS_SUCCESS);
        K_FreeIrp(irp);
        closeFile(&x, g);
        g = newFile(NULL, L"\\other");
        irp = newIrp(IRP_MJ_CREATE, 0, g);
        CHECK(sendNow(x.Fdo, irp) == STATUS_OBJECT_NAME_NOT_FOUND);
        K_FreeIrp(irp);
        free(g);
        g = newFile(NULL, L"GLOBAL");
        irp = newIrp(IRP_MJ_CREATE, 0, g);
        CHECK(sendNow(x.Fdo, irp) == STATUS_OBJECT_NAME_NOT_FOUND);
        K_FreeIrp(irp);
        free(g);
    }
    f = tOpenFilter(&x, &st);
    CHECK(f != NULL);
    p1 = tOpenPin(&x, f, 1, &st);                                       /* the second stream has one instance */
    CHECK(p1 && x.D->PinOpen[1] == 1);
    bad = tOpenPin(&x, f, 1, &st);
    CHECK(bad == NULL && st == STATUS_TOO_MANY_NODES && x.D->PinOpen[1] == 1);
    bad = tOpenPin(&x, f, 7, &st);
    CHECK(bad == NULL && st == STATUS_INVALID_PARAMETER);
    {
        PFILE_OBJECT g = newFile(NULL, L"Pin");                         /* related to a pin, not a filter */
        PIRP irp;
        g->RelatedFileObject = p1;
        irp = newIrp(IRP_MJ_CREATE, 0, g);
        CHECK(sendNow(x.Fdo, irp) == STATUS_OBJECT_NAME_NOT_FOUND);
        K_FreeIrp(irp);
        free(g);
    }
    /* An open the minidriver fails gets no close; one it answers with success and the class refuses is closed
     * again, with no receive routines set as with a stream the class does not serve (record 0033, section 3.6). */
    mini.HaveFail = 1; mini.FailCommand = WKS_SRB_OPEN_STREAM; mini.FailStatus = STATUS_UNSUCCESSFUL;
    bad = tOpenPin(&x, f, 0, &st);
    CHECK(bad == NULL && st == STATUS_UNSUCCESSFUL && x.D->PinOpen[0] == 0 && x.D->Refs == 4);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 0);
    mini.HaveFail = 0;
    mini.OpenFailsAfterSet = 1;                                         /* its routines set, and the open failed */
    bad = tOpenPin(&x, f, 0, &st);
    CHECK(bad == NULL && st == STATUS_UNSUCCESSFUL && x.D->PinOpen[0] == 0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 0);
    mini.OpenFailsAfterSet = 0;
    mini.NoReceiveRoutines = 1;
    bad = tOpenPin(&x, f, 0, &st);
    CHECK(bad == NULL && st == STATUS_INVALID_DEVICE_REQUEST && x.D->PinOpen[0] == 0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    CHECK(mlog[posOf(WKS_SRB_CLOSE_STREAM, 0)].Stream == 0 && posOf(WKS_SRB_CLOSE_STREAM, 0) == posOf(WKS_SRB_OPEN_STREAM, 3) + 1);
    mini.NoReceiveRoutines = 0;
    mini.OpenDma = 1;
    bad = tOpenPin(&x, f, 0, &st);
    CHECK(bad == NULL && st == STATUS_NOT_SUPPORTED && x.D->PinOpen[0] == 0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 2);
    mini.OpenDma = 0;
    CHECK(IsListEmpty(&x.D->PinList) == 0 && x.D->Refs == 4);           /* only the one pin of the stream 1 */
    cleanupAndClose(&x, p1);
    closeFile(&x, f);
    removeDev(&x);
    finish(&x, "create refusals");
}

/* The request record a read's IRP carries while the class owns it, and its SRB. */
static STRM_REQ *reqOf(PIRP irp) { return irp->Tail.Overlay.DriverContext[0]; }
static WKS_SRB *srbOf(PIRP irp) { return &reqOf(irp)->Core.Srb; }

typedef struct {
    DEV *X;
    PFILE_OBJECT File;
    PIRP Irp;
    WKS_SRB *Srb;
    NTSTATUS Status;
    int Done;
} ASYNC;
static void asyncClose(void *p) { ASYNC *a = p; closeFile(a->X, a->File); a->Done = 1; }
static void asyncCleanupClose(void *p) { ASYNC *a = p; cleanupFile(a->X, a->File); closeFile(a->X, a->File); a->Done = 1; }
static void asyncSend(void *p) { ASYNC *a = p; a->Status = K_Send(a->X->Fdo, a->Irp); a->Done = 1; }
static void asyncRemove(void *p)
{
    ASYNC *a = p;
    PIRP irp = newIrp(IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE, NULL);
    a->Status = sendNow(a->X->Fdo, irp);
    K_FreeIrp(irp);
    a->Done = 1;
}
static void asyncCancel(void *p) { ASYNC *a = p; K_CancelIrp(a->Irp); a->Done = 1; }
static void asyncFinishRead(void *p)
{
    ASYNC *a = p;
    if (heldFind(a->Srb) >= 0) readFinish(a->Srb, STATUS_SUCCESS);
    a->Done = 1;
}
static void asyncCreate(void *p)
{
    ASYNC *a = p;
    a->File = tOpenFilter(a->X, &a->Status);
    a->Done = 1;
}

static void completedChecks(PIRP irp, NTSTATUS status)
{
    CHECK(irp->Completed == 1);
    CHECK(irp->IoStatus.Status == status);
    CHECK(irp->CompletedBy == completionThread);
    CHECK(irp->CancelRoutine == NULL);
}

static void readsPending(void)
{
    RIG r;
    READ rd[3];
    PIRP irp[3];
    NTSTATUS st;
    ASYNC closer;
    int i;

    /* The stop a cleanup sends gives the reads back: each IRP completed once, by the completion thread, in the order given back. */
    rigUp(&r, 1, 16);
    mini.StopCompletesReads = 1;
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    CHECK(pinOf(r.Pin)->LastState == KSSTATE_RUN && mini.State == KSSTATE_RUN);
    for (i = 0; i < 3; ++i) { irp[i] = sendRead(&r.X, r.Pin, &rd[i], 64, &st); CHECK(st == STATUS_PENDING); }
    CHECK(nheld == 3 && r.X.D->CompletePending == 3 && K_MdlLive() == 3);
    cleanupFile(&r.X, r.Pin);
    CHECK(mini.Cancels == 3 && mini.State == KSSTATE_STOP && pinOf(r.Pin)->Closing);
    CHECK(countCmd(WKS_SRB_SET_STREAM_STATE) == 2);
    for (i = 0; i < 3; ++i) CHECK(irp[i]->Completed == 0);     /* the thread has not run */
    K_Settle();
    for (i = 0; i < 3; ++i) {
        completedChecks(irp[i], STATUS_CANCELLED);
        CHECK(irp[i]->IoStatus.Information == 0);
    }
    CHECK(nCompleted == 3 && completedOrder[0] == irp[0] && completedOrder[1] == irp[1] && completedOrder[2] == irp[2]);
    CHECK(r.X.D->CompletePending == 0 && K_MdlLive() == 0 && K_MdlMapped() == 0);
    /* A read on a pin that is closing is answered at once. */
    {
        READ more;
        PIRP late = sendRead(&r.X, r.Pin, &more, 64, &st);
        CHECK(st == STATUS_CANCELLED && late->Completed == 1);
        K_FreeIrp(late);
    }
    closeFile(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    removeDev(&r.X);
    for (i = 0; i < 3; ++i) K_FreeIrp(irp[i]);
    finish(&r.X, "close: stop gives the reads back");

    /* The reads kept by the minidriver after the cleanup: the cleanup returns; the close waits for them, then closes the stream. */
    rigUp(&r, 1, 16);
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    for (i = 0; i < 3; ++i) irp[i] = sendRead(&r.X, r.Pin, &rd[i], 64, &st);
    cleanupFile(&r.X, r.Pin);
    CHECK(mini.Cancels == 3 && nheld == 3);
    memset(&closer, 0, sizeof(closer));
    closer.X = &r.X; closer.File = r.Pin;
    K_Spawn("closer", asyncClose, &closer);
    K_Settle();
    CHECK(!closer.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 0);
    while (nheld) readFinish(held[0], STATUS_CANCELLED);
    K_Settle();
    CHECK(!closer.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 0);          /* asleep until its next look */
    K_Advance(50000);
    CHECK(closer.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    for (i = 0; i < 3; ++i) completedChecks(irp[i], STATUS_CANCELLED);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    for (i = 0; i < 3; ++i) K_FreeIrp(irp[i]);
    finish(&r.X, "close: reads still held");

    /* Removal with reads held: the minidriver is asked to give them back, the stream closed, the instance closed once; the handles' own closes send nothing. */
    rigUp(&r, 1, 16);
    mini.CancelMode = 1;
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    for (i = 0; i < 2; ++i) irp[i] = sendRead(&r.X, r.Pin, &rd[i], 64, &st);
    removeDev(&r.X);
    CHECK(mini.Cancels == 2 && nheld == 0);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
    CHECK(posOf(WKS_SRB_CLOSE_STREAM, 0) < posOf(WKS_SRB_CLOSE_DEVICE_INSTANCE, 0) && posOf(WKS_SRB_CLOSE_DEVICE_INSTANCE, 0) < posOf(WKS_SRB_UNINITIALIZE_DEVICE, 0));
    K_Settle();
    for (i = 0; i < 2; ++i) completedChecks(irp[i], STATUS_CANCELLED);
    CHECK(K_Ended(completionThread));
    {
        READ more;
        PIRP late = sendRead(&r.X, r.Pin, &more, 64, &st);
        CHECK(st == STATUS_DEVICE_REMOVED);
        K_FreeIrp(late);
    }
    cleanupFile(&r.X, r.Pin);
    closeFile(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    for (i = 0; i < 2; ++i) K_FreeIrp(irp[i]);
    finish(&r.X, "close: removal with reads held");
}

static NTSTATUS keepRoutine(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    ++*(int *)context;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static void completionThread_(void)
{
    RIG r;
    READ rd[3];
    PIRP irp[3];
    NTSTATUS st;
    int i;

    /* A read is given back by the minidriver and completed by the thread alone, later, in the order given back. */
    rigUp(&r, 1, 0);
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    for (i = 0; i < 3; ++i) { irp[i] = sendRead(&r.X, r.Pin, &rd[i], 64, &st); CHECK(st == STATUS_PENDING && irp[i]->CancelRoutine == cancelStream); }
    readFinish(srbOf(irp[2]), STATUS_SUCCESS);
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    readFinish(srbOf(irp[1]), STATUS_SUCCESS);
    for (i = 0; i < 3; ++i) CHECK(irp[i]->Completed == 0);
    CHECK(!IsListEmpty(&r.X.D->Deferred));
    K_Settle();
    for (i = 0; i < 3; ++i) {
        completedChecks(irp[i], STATUS_SUCCESS);
        CHECK(irp[i]->IoStatus.Information == sizeof(KSSTREAM_HEADER));
        CHECK(rd[i].Header.DataUsed == 64 && rd[i].Header.Data == rd[i].Buffer);
        CHECK(rd[i].Buffer[0] == 0x50 && rd[i].Buffer[63] == 0x50 && rd[i].Buffer[64] == 0xEE);
    }
    CHECK(nCompleted == 3 && completedOrder[0] == irp[2] && completedOrder[1] == irp[0] && completedOrder[2] == irp[1]);
    CHECK(IsListEmpty(&r.X.D->Deferred) && r.X.D->CompletePending == 0);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    for (i = 0; i < 3; ++i) K_FreeIrp(irp[i]);
    finish(&r.X, "completion thread: order");

    /* The thread, asked to end while a read is still to come to it, waits for that read, completes it, then ends. */
    rigUp(&r, 1, 0);
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    stopCompleteThread(r.X.D);
    K_Settle();
    CHECK(!K_Ended(completionThread));
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    K_Settle();
    completedChecks(irp[0], STATUS_SUCCESS);
    CHECK(K_Ended(completionThread));
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "completion thread: waits for a read to come");

    /* An upper driver's completion routine keeps the IRP: the thread's completion ends there, and the class does not touch the IRP again. */
    {
        int calls = 0;
        rigUp(&r, 1, 0);
        CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
        nextCompletion = keepRoutine; nextContext = &calls;
        irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
        readFinish(srbOf(irp[0]), STATUS_SUCCESS);
        K_Settle();
        CHECK(calls == 1 && irp[0]->Completed == 0 && irp[0]->IoStatus.Status == STATUS_SUCCESS);
        cleanupAndClose(&r.X, r.Pin);
        closeFile(&r.X, r.Filter);
        removeDev(&r.X);
        K_Settle();
        IoCompleteRequest(irp[0], IO_NO_INCREMENT);
        CHECK(irp[0]->Completed == 1);
        K_FreeIrp(irp[0]);
        finish(&r.X, "completion thread: IRP kept by an upper driver");
    }

    /* A read given back inside HwReceivePacket: still completed by the thread. */
    rigUp(&r, 1, 0);
    mini.CompleteInReceive = 1;
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    CHECK(st == STATUS_PENDING && irp[0]->Completed == 0);
    K_Settle();
    completedChecks(irp[0], STATUS_SUCCESS);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "completion thread: given back in the routine");
}

static void shares(void)
{
    RIG r;
    READ rd[2];
    PIRP irp[2];
    STRM_REQ *req;
    NTSTATUS st;

    /* Dispatch's share first, then the completion's: the IRP comes to the thread after the last. */
    rigUp(&r, 1, 0);
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    req = reqOf(irp[0]);
    CHECK(st == STATUS_PENDING && req->IrpRefs == 2 && r.X.D->CompletePending == 1 && irp[0]->CancelRoutine == cancelStream);
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    CHECK(req->IrpRefs == 0 && irp[0]->Completed == 0 && irp[0]->CancelRoutine == NULL && r.X.D->CompletePending == 0);
    K_Settle();
    completedChecks(irp[0], STATUS_SUCCESS);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "shares: dispatch then completion");

    /* Cancelled before the cancel routine was set: it never runs, the request is cancelled in the class and never reaches the minidriver. */
    rigUp(&r, 1, 0);
    irp[0] = sendReadC(&r.X, r.Pin, &rd[0], 64, &st, 1);
    CHECK(st == STATUS_PENDING && countCmd(WKS_SRB_READ_DATA) == 0 && mini.Cancels == 0);
    K_Settle();
    completedChecks(irp[0], STATUS_CANCELLED);
    CHECK(irp[0]->IoStatus.Information == 0 && r.X.D->CompletePending == 0);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "shares: cancelled before the routine");

    /* Cancelled while held, the minidriver giving it back inside the cancel: its completion runs inside the cancel routine. */
    rigUp(&r, 1, 0);
    mini.CancelMode = 1;
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    K_CancelIrp(irp[0]);
    CHECK(mini.Cancels == 1 && irp[0]->Completed == 0);
    K_Settle();
    completedChecks(irp[0], STATUS_CANCELLED);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "shares: cancel, given back inside it");

    /* Cancelled while held, the minidriver giving it back later: the IRP waits for it. */
    rigUp(&r, 1, 0);
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    K_CancelIrp(irp[0]);
    CHECK(mini.Cancels == 1 && mini.CancelledSrb[0] == srbOf(irp[0]));
    K_Settle();
    CHECK(irp[0]->Completed == 0);
    readFinish(srbOf(irp[0]), STATUS_CANCELLED);
    K_Settle();
    completedChecks(irp[0], STATUS_CANCELLED);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "shares: cancel, given back later");

    /* Cancelled while queued behind a read the minidriver holds: the class completes it, the minidriver sees one read only. */
    rigUp(&r, 1, 0);
    mini.NoReadyOnReceive = 1;
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    irp[1] = sendRead(&r.X, r.Pin, &rd[1], 64, &st);
    CHECK(countCmd(WKS_SRB_READ_DATA) == 1);
    K_CancelIrp(irp[1]);
    K_Settle();
    completedChecks(irp[1], STATUS_CANCELLED);
    CHECK(mini.Cancels == 0 && countCmd(WKS_SRB_READ_DATA) == 1 && irp[0]->Completed == 0);
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    K_Settle();
    completedChecks(irp[0], STATUS_SUCCESS);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]); K_FreeIrp(irp[1]);
    finish(&r.X, "shares: cancel while queued");

    /* Given back, then cancelled before the thread ran: the routine is gone, nothing is sent to the minidriver. */
    rigUp(&r, 1, 0);
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    K_CancelIrp(irp[0]);
    CHECK(mini.Cancels == 0);
    K_Settle();
    completedChecks(irp[0], STATUS_SUCCESS);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp[0]);
    finish(&r.X, "shares: cancel after completion");
}

/* The completion and the cancel of one read on two threads, each preempted at every point in turn. */
static int raceCase(long at, int completerFirst)
{
    RIG r;
    READ rd;
    PIRP irp;
    NTSTATUS st;
    ASYNC cancel, finishing;
    long seen;
    rigUp(&r, 1, 0);
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    irp = sendRead(&r.X, r.Pin, &rd, 64, &st);
    memset(&cancel, 0, sizeof(cancel)); memset(&finishing, 0, sizeof(finishing));
    cancel.Irp = irp;
    finishing.Srb = srbOf(irp);
    K_PreemptSeen = 0;
    K_PreemptAt = at;
    if (completerFirst) { K_Spawn("completer", asyncFinishRead, &finishing); K_Spawn("canceller", asyncCancel, &cancel); }
    else { K_Spawn("canceller", asyncCancel, &cancel); K_Spawn("completer", asyncFinishRead, &finishing); }
    K_Settle();
    seen = K_PreemptSeen;
    lastTaken = K_PreemptTaken;
    K_PreemptAt = 0;
    CHECK(cancel.Done && finishing.Done);
    completedChecks(irp, STATUS_SUCCESS);
    CHECK(mini.Cancels <= 1 && r.X.D->CompletePending == 0);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp);
    finish(&r.X, "race");
    return seen >= at;
}

/* Two reads, one of them cancelled on a thread of its own whose last act is the listing of its IRP; the other given back by the test.
 * With suspend, the thread that gives way at the chosen point is kept from running until the test lets it: the test then runs on, and
 * when the cancelled read's IRP has been completed by the completion thread closes the handles and removes the device (the thread ends
 * and frees the record) before the cancel routine's thread goes on. What it does after its last share must not touch what the thread
 * freed. Without suspend the thread only gives way once. */
static int endgameCase(long at, int suspend)
{
    RIG r;
    READ rd[2];
    PIRP irp[2];
    NTSTATUS st;
    ASYNC cancel;
    KT *canceller;
    long seen;
    int closed = 0;
    rigUp(&r, 1, 0);
    mini.CancelMode = 1;
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
    irp[1] = sendRead(&r.X, r.Pin, &rd[1], 64, &st);
    memset(&cancel, 0, sizeof(cancel));
    cancel.Irp = irp[1];
    canceller = K_Spawn("canceller", asyncCancel, &cancel);
    K_PreemptSeen = 0;
    K_PreemptAt = at;
    K_PreemptSuspend = suspend;
    K_PreemptThread = canceller;
    K_Settle();
    readFinish(srbOf(irp[0]), STATUS_SUCCESS);
    K_Settle();
    seen = K_PreemptSeen;
    lastTaken = K_PreemptTaken;
    K_PreemptAt = 0;
    K_PreemptThread = NULL;
    if (irp[1]->Completed) {
        completedChecks(irp[1], STATUS_CANCELLED);
        completedChecks(irp[0], STATUS_SUCCESS);
        cleanupAndClose(&r.X, r.Pin);
        closeFile(&r.X, r.Filter);
        removeDev(&r.X);
        K_Settle();
        closed = 1;
    }
    K_Resume(canceller);
    K_Settle();
    CHECK(cancel.Done);
    completedChecks(irp[0], STATUS_SUCCESS);
    completedChecks(irp[1], STATUS_CANCELLED);
    if (!closed) {
        cleanupAndClose(&r.X, r.Pin);
        closeFile(&r.X, r.Filter);
        removeDev(&r.X);
    }
    K_FreeIrp(irp[0]); K_FreeIrp(irp[1]);
    finish(&r.X, "endgame");
    return seen >= at;
}

static void sweeps(void)
{
    long at, points[3], taken[3] = { 0, 0, 0 };
    int order;
    for (order = 0; order < 2; ++order)
        for (at = 1; at < 400; ++at) {
            int more = raceCase(at, order);
            taken[0] += lastTaken > 0;
            if (!more) break;
        }
    points[0] = at - 1;
    for (at = 1; at < 400; ++at) { int more = endgameCase(at, 0); taken[1] += lastTaken > 0; if (!more) break; }
    points[1] = at - 1;
    for (at = 1; at < 400; ++at) { int more = endgameCase(at, 1); taken[2] += lastTaken > 0; if (!more) break; }
    points[2] = at - 1;
    CHECK(points[0] > 8 && points[1] > 4 && points[2] > 4);
    CHECK(taken[0] > 8 && taken[1] > 4 && taken[2] > 4);        /* the runs in which a thread really gave way */
    printf("sweeps: %ld points of the cancel and completion (%ld runs in which a thread gave way), %ld (%ld) and %ld (%ld) of the cancel's end\n",
           points[0], taken[0], points[1], taken[1], points[2], taken[2]);
}

static int asyncDone(void *p) { return ((ASYNC *)p)->Done; }

/* One close or removal at a time. */
static void teardown(void)
{
    RIG r;
    PFILE_OBJECT pinB;
    ASYNC a, b, rem;
    WKS_SRB *s;
    NTSTATUS st;

    /* Two closes: the second sends nothing to the minidriver until the first has finished. */
    rigUp(&r, 1, 0);
    pinB = tOpenPin(&r.X, r.Filter, 0, &st);
    CHECK(pinB != NULL);
    mini.CloseStreamMode = 1;
    memset(&a, 0, sizeof(a)); memset(&b, 0, sizeof(b));
    a.X = &r.X; a.File = r.Pin;
    b.X = &r.X; b.File = pinB;
    K_Spawn("close-a", asyncCleanupClose, &a);
    K_Settle();
    CHECK(!a.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1 && mini.HeldClose && r.X.D->Teardown.State == 0);
    K_Spawn("close-b", asyncCleanupClose, &b);
    K_Settle();
    CHECK(!b.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    s = mini.HeldClose; mini.HeldClose = NULL;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(a.Done && !b.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 2 && mini.HeldClose);
    CHECK(mlog[posOf(WKS_SRB_CLOSE_STREAM, 0)].Srb == s);
    s = mini.HeldClose; mini.HeldClose = NULL;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(b.Done && r.X.D->Teardown.State == 1);
    mini.CloseStreamMode = 0;
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "teardown: two closes");

    /* A removal while a close is in progress: it waits, then closes what is left, once. */
    rigUp(&r, 1, 16);
    mini.CloseStreamMode = 1;
    memset(&a, 0, sizeof(a)); memset(&rem, 0, sizeof(rem));
    a.X = &r.X; a.File = r.Pin;
    rem.X = &r.X;
    K_Spawn("close-a", asyncCleanupClose, &a);
    K_Settle();
    K_Spawn("remove", asyncRemove, &rem);
    K_Settle();
    CHECK(!rem.Done && r.X.D->FdoExt->Gone && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 0);
    s = mini.HeldClose; mini.HeldClose = NULL;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(a.Done && rem.Done && rem.Status == STATUS_SUCCESS);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
    closeFile(&r.X, r.Filter);
    CHECK(countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    finish(&r.X, "teardown: removal after a close");

    /* A close while the removal is closing the same pin: the pin is closed once, the close finds it so. */
    rigUp(&r, 1, 16);
    mini.CloseStreamMode = 1;
    memset(&a, 0, sizeof(a)); memset(&rem, 0, sizeof(rem));
    a.X = &r.X; a.File = r.Pin;
    rem.X = &r.X;
    K_Spawn("remove", asyncRemove, &rem);
    K_Settle();
    CHECK(!rem.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1 && mini.HeldClose);
    K_Spawn("close-a", asyncCleanupClose, &a);
    K_Settle();
    CHECK(!a.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    s = mini.HeldClose; mini.HeldClose = NULL;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(a.Done && rem.Done);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
    closeFile(&r.X, r.Filter);
    finish(&r.X, "teardown: close after removal began");
}

/* A completion routine above the class that closes a handle of the device, run where a Low routine the close's holder waits for cannot run. */
typedef struct { DEV *X; PFILE_OBJECT Victim; int Closed; PKTHREAD By; } HOOK;
static HOOK hook;
static NTSTATUS closeRoutine(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp; (void)context;
    if (hook.Victim) {
        PFILE_OBJECT v = hook.Victim;
        hook.Victim = NULL;
        hook.By = K_ThreadCurrent();
        closeFile(hook.X, v);
        hook.Closed = 1;
    }
    return STATUS_SUCCESS;
}

static void teardownHook(void)
{
    RIG r;
    READ rd;
    PIRP irp;
    NTSTATUS st;
    ASYNC u;
    PFILE_OBJECT f2;
    rigUp(&r, 1, 0);
    f2 = tOpenFilter(&r.X, &st);
    CHECK(f2 != NULL);
    mini.CancelMode = 2;                    /* the held read is given back, and the stream's close answered, by Low routines: the work item thread */
    mini.CloseStreamMode = 2;
    CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
    memset(&hook, 0, sizeof(hook));
    hook.X = &r.X; hook.Victim = f2;
    nextCompletion = closeRoutine;
    irp = sendRead(&r.X, r.Pin, &rd, 64, &st);
    memset(&u, 0, sizeof(u));
    u.X = &r.X; u.File = r.Pin;
    K_Spawn("close", asyncCleanupClose, &u);
    K_WaitFor(asyncDone, &u, "the close of a pin");
    K_Settle();
    CHECK(u.Done && hook.Closed);
    completedChecks(irp, STATUS_CANCELLED);
    CHECK(hook.By == completionThread);
    CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    K_FreeIrp(irp);
    finish(&r.X, "teardown: completion routine closes a handle");
}

/* A create and a control in flight when the device is removed. */
static void admission(void)
{
    RIG r;
    KSSTATE st1;
    PIRP sirp;
    ASYNC c, rem;
    READ more;
    PIRP late;
    PFILE_OBJECT nf;
    NTSTATUS st;
    WKS_SRB *s;

    rigUp(&r, 1, 0);
    mini.HoldSetState = 1;
    sirp = sendPinState(r.Pin, KSSTATE_RUN, &st1);
    memset(&c, 0, sizeof(c)); memset(&rem, 0, sizeof(rem));
    c.X = &r.X; c.Irp = sirp;
    rem.X = &r.X;
    K_Spawn("control", asyncSend, &c);
    K_Settle();
    CHECK(!c.Done && r.X.D->FdoExt->Active == 1 && mini.HeldState);
    K_Spawn("remove", asyncRemove, &rem);
    K_Settle();
    CHECK(r.X.D->FdoExt->Gone && !rem.Done && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0 && countCmd(WKS_SRB_CLOSE_STREAM) == 0);
    CHECK(r.X.D->Teardown.State == 1);              /* the removal is still before the mutex: it waits for the control */
    nf = tOpenFilter(&r.X, &st);                    /* refused, and the count of those in progress left as it was */
    CHECK(nf == NULL && st == STATUS_DEVICE_REMOVED && r.X.D->FdoExt->Active == 1);
    late = sendRead(&r.X, r.Pin, &more, 64, &st);
    CHECK(st == STATUS_DEVICE_REMOVED && r.X.D->FdoExt->Active == 1);
    K_FreeIrp(late);
    s = mini.HeldState; mini.HeldState = NULL; mini.HoldSetState = 0;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(c.Done && c.Status == STATUS_SUCCESS && sirp->IoStatus.Status == STATUS_SUCCESS && r.X.D->FdoExt->Active == 0);
    CHECK(!rem.Done);                               /* asleep until its next look */
    K_Advance(50000);
    CHECK(rem.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
    CHECK(posOf(WKS_SRB_SET_STREAM_STATE, 0) < posOf(WKS_SRB_CLOSE_STREAM, 0));
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    K_FreeIrp(sirp);
    finish(&r.X, "admission: control in flight");

    /* A surprise removal, then the removal: reads queued are failed, the one held is given back at removal; one SRB for each. */
    rigUp(&r, 1, 16);
    mini.NoReadyOnReceive = 1;
    mini.CancelMode = 1;
    {
        READ rd[2];
        PIRP irp[2];
        PIRP sr = newIrp(IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL, NULL);
        CHECK(setState(&r, KSSTATE_RUN) == STATUS_SUCCESS);
        irp[0] = sendRead(&r.X, r.Pin, &rd[0], 64, &st);
        irp[1] = sendRead(&r.X, r.Pin, &rd[1], 64, &st);
        CHECK(sendNow(r.X.Fdo, sr) == STATUS_SUCCESS);
        K_FreeIrp(sr);
        CHECK(r.X.D->FdoExt->Gone && K_InterfacesOn() == 0 && K_InterfacesLive() == 2 && countCmd(WKS_SRB_SURPRISE_REMOVAL) == 1);
        K_Settle();
        completedChecks(irp[1], STATUS_DEVICE_REMOVED);
        CHECK(irp[0]->Completed == 0 && mini.Cancels == 0);
        nf = tOpenFilter(&r.X, &st);
        CHECK(nf == NULL && st == STATUS_DEVICE_REMOVED);
        late = sendRead(&r.X, r.Pin, &more, 64, &st);
        CHECK(st == STATUS_DEVICE_REMOVED);
        K_FreeIrp(late);
        removeDev(&r.X);
        K_Settle();
        completedChecks(irp[0], STATUS_CANCELLED);
        CHECK(countCmd(WKS_SRB_SURPRISE_REMOVAL) == 1 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1 && countCmd(WKS_SRB_CLOSE_STREAM) == 1);
        cleanupAndClose(&r.X, r.Pin);
        closeFile(&r.X, r.Filter);
        CHECK(countCmd(WKS_SRB_CLOSE_STREAM) == 1 && countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE) == 1);
        K_FreeIrp(irp[0]); K_FreeIrp(irp[1]);
        finish(&r.X, "admission: surprise removal");
    }
}

/* A create racing the removal, each preempted at every point in turn; the removal's last SRB is held, so that a create that gets in late shows. */
static int lateCreateCase(long at)
{
    DEV x;
    ASYNC cr, rem;
    long seen;
    int i;
    begin(&x, 1, 16);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    mini.HoldUninit = 1;
    memset(&cr, 0, sizeof(cr)); memset(&rem, 0, sizeof(rem));
    cr.X = &x; rem.X = &x;
    K_PreemptSeen = 0;
    K_PreemptAt = at;
    K_Spawn("create", asyncCreate, &cr);
    K_Spawn("remove", asyncRemove, &rem);
    for (i = 0; i < 4; ++i) {
        K_Settle();
        if (mini.HeldUninit) { WKS_SRB *s = mini.HeldUninit; mini.HeldUninit = NULL; srbDone(s, STATUS_SUCCESS); }
        K_Advance(30000);
    }
    seen = K_PreemptSeen;
    lastTaken = K_PreemptTaken;
    K_PreemptAt = 0;
    CHECK(cr.Done && rem.Done && rem.Status == STATUS_SUCCESS);
    CHECK(cr.Status == STATUS_SUCCESS || cr.Status == STATUS_DEVICE_REMOVED || cr.Status == STATUS_DEVICE_NOT_READY);
    CHECK(cr.Status != STATUS_SUCCESS || cr.File != NULL);
    if (cr.File) closeFile(&x, cr.File);
    CHECK(countCmd(WKS_SRB_OPEN_DEVICE_INSTANCE) == countCmd(WKS_SRB_CLOSE_DEVICE_INSTANCE));
    finish(&x, "late create");
    return seen >= at;
}

static struct { int Calls; PVOID Ctx[8]; int Irql[8]; long Locks[8]; } tim;
static DEV *timerDev;
/* The tick fires and its DPC is queued when the stop comes, and KeRemoveQueueDpc would answer TRUE as NT 5 can while
 * another processor takes the DPC to run it: the stop does not ask it, and waits for that DPC to return. */
static void tickRace(void)
{
    DEV x;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    CHECK(x.D->Ticking && x.D->TickOutstanding == 1);
    K_AdvanceHold(1000000);
    CHECK(x.D->TickDpc.Queued);
    K_RemoveQueueDpcRaces = 1;
    CHECK(pnp(&x, IRP_MN_QUERY_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(pnp(&x, IRP_MN_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(!x.D->Ticking && x.D->TickOutstanding == 0 && !x.D->TickDpc.Queued);
    K_RemoveQueueDpcRaces = 0;
    K_Advance(5000000);
    CHECK(x.D->TickOutstanding == 0 && !x.D->TickDpc.Queued);
    removeDev(&x);
    finish(&x, "tick race");
}

static int hookArmed;

static VOID WKS_STREAMAPI timerRoutine(PVOID context)
{
    if (tim.Calls < 8) {
        tim.Ctx[tim.Calls] = context;
        tim.Irql[tim.Calls] = KeGetCurrentIrql();
        tim.Locks[tim.Calls] = K_SpinLocksHeld();
    }
    ++tim.Calls;
}
static void sched(DEV *x, ULONG us, int ctx) { StreamClassScheduleTimer(NULL, x->D->Ext, us, timerRoutine, (PVOID)(ULONG_PTR)ctx); }
/* Another processor's moment: the timer set again after its DPC left the queue and before the DPC took the lock. */
static void dpcHook(PKDPC dpc)
{
    if (hookArmed && dpc == &timerDev->D->DevCb.TimerDpc) {
        int mode = hookArmed;
        hookArmed = 0;
        if (mode == 2) { sched(timerDev, 50, 2); K_AdvanceHold(50); }
        else sched(timerDev, 500, 2);
    }
}

static void staleTimer(void)
{
    DEV x;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    timerDev = &x;

    /* Set and fired: the routine runs once, at DISPATCH_LEVEL, under the class's lock. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_Advance(50);
    CHECK(tim.Calls == 0);
    K_Advance(100);
    CHECK(tim.Calls == 1 && tim.Ctx[0] == (PVOID)1 && tim.Irql[0] == DISPATCH_LEVEL && tim.Locks[0] == 1);
    K_Advance(1000);
    CHECK(tim.Calls == 1);

    /* Replaced before it fires: the later one only. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    sched(&x, 300, 2);
    K_Advance(200);
    CHECK(tim.Calls == 0);
    K_Advance(200);
    CHECK(tim.Calls == 1 && tim.Ctx[0] == (PVOID)2);

    /* Fired, its DPC queued, and the timer set again before the DPC runs: the DPC that was queued is the old one's, and is not signalled. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_AdvanceHold(100);
    CHECK(x.D->DevCb.TimerDpc.Queued);
    hookArmed = 1;
    K_BeforeDpc = dpcHook;
    K_Settle();
    K_BeforeDpc = NULL;
    CHECK(!hookArmed);
    CHECK(tim.Calls == 0);                          /* the old DPC ran and found the timer not fired */
    K_Advance(400);
    CHECK(tim.Calls == 0);
    K_Advance(200);
    CHECK(tim.Calls == 1 && tim.Ctx[0] == (PVOID)2);

    /* Fired, its DPC queued, then cancelled: the DPC is left to run (a fired timer's DPC is never taken back) and
     * finds the timer cancelled; the routine never runs, and the holder's count comes back to zero. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_AdvanceHold(100);
    CHECK(x.D->DevCb.TimerDpc.Queued);
    StreamClassScheduleTimer(NULL, x.D->Ext, 0, NULL, NULL);
    CHECK(x.D->DevCb.TimerDpc.Queued && x.D->Core.Cb.Outstanding == 1);
    K_Settle();
    CHECK(x.D->Core.Cb.Outstanding == 0);
    K_Advance(1000);
    CHECK(tim.Calls == 0);

    /* The same with KeRemoveQueueDpc answering TRUE as NT 5 can while another processor takes the DPC to run it:
     * the cancel does not count the DPC out, so the count does not go below zero when it runs. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_AdvanceHold(100);
    K_RemoveQueueDpcRaces = 1;
    StreamClassScheduleTimer(NULL, x.D->Ext, 0, NULL, NULL);
    CHECK(x.D->Core.Cb.Outstanding == 1);
    K_Settle();
    K_RemoveQueueDpcRaces = 0;
    CHECK(x.D->Core.Cb.Outstanding == 0 && tim.Calls == 0);
    K_Advance(1000);
    CHECK(tim.Calls == 0);

    /* Fired, its DPC queued, set again before the DPC ran: the new arming waits for the old DPC, which sets it, so
     * it cannot fire into the DPC still queued; one call, the new routine, its time counted from that DPC. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_AdvanceHold(100);
    K_RemoveQueueDpcRaces = 1;
    sched(&x, 50, 2);
    K_AdvanceHold(50);
    K_Settle();
    K_RemoveQueueDpcRaces = 0;
    CHECK(tim.Calls == 0 && x.D->Core.Cb.Outstanding == 1);
    K_Advance(50);
    CHECK(tim.Calls == 1 && tim.Ctx[0] == (PVOID)2 && x.D->Core.Cb.Outstanding == 0);
    K_Advance(1000);
    CHECK(tim.Calls == 1);

    /* A DPC that left the queue, the timer set again before the DPC took the lock: the arming waits for that DPC,
     * which runs for the old expiry and finds it replaced, then sets the new one; one call, the new routine. */
    memset(&tim, 0, sizeof(tim));
    sched(&x, 100, 1);
    K_AdvanceHold(100);
    hookArmed = 2;
    K_BeforeDpc = dpcHook;
    K_Settle();
    K_BeforeDpc = NULL;
    CHECK(tim.Calls == 0);
    K_Advance(1000);
    CHECK(tim.Calls == 1 && tim.Ctx[0] == (PVOID)2 && x.D->Core.Cb.Outstanding == 0);
    K_Advance(1000);
    CHECK(tim.Calls == 1);

    removeDev(&x);
    finish(&x, "timer");
}

/* A device power request, its location filled in. */
static PIRP powerIrp(DEVICE_POWER_STATE state)
{
    PIRP irp = newIrp(IRP_MJ_POWER, IRP_MN_SET_POWER, NULL);
    irp->Stack[1].Parameters.Power.Type = DevicePowerState;
    irp->Stack[1].Parameters.Power.State.DeviceState = state;
    return irp;
}

/* Sent at the IRQL given, as a power manager or a policy owner's completion routine may send it. */
static NTSTATUS sendPowerAt(DEV *x, PIRP irp, KIRQL irql)
{
    NTSTATUS st;
    KIRQL o;
    KeRaiseIrql(irql, &o);
    st = K_Send(x->Fdo, irp);
    KeLowerIrql(o);
    if (st == STATUS_PENDING) CHECK(irp->MarkedPending);
    return st;
}

typedef struct { DEV *X; PIRP Irp; NTSTATUS Status; int Done; } POWERSEND;
static void powerFromWork(PDEVICE_OBJECT device, PVOID context)
{
    POWERSEND *p = context;
    (void)device;
    p->Status = K_Send(p->X->Fdo, p->Irp);
    p->Done = 1;
}

/* A started device's device power request: marked pending at any IRQL and carried out by the device's thread at
 * PASSIVE_LEVEL, never waited for in the dispatch (record 0033, section 3.3). */
static void power(void)
{
    DEV x;
    PIRP irp;
    int i;
    static const KIRQL irqls[2] = { PASSIVE_LEVEL, DISPATCH_LEVEL };

    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(!(x.Fdo->Flags & DO_POWER_PAGABLE));          /* as the device below has it */
    /* Before the start: passed down at once, nothing sent to the minidriver. */
    irp = powerIrp(PowerDeviceD3);
    CHECK(sendNow(x.Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == 0 && K_PoStartNext == 1);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    for (i = 0; i < 2; ++i) {
        int n = countCmd(WKS_SRB_CHANGE_POWER_STATE), sets = K_PoSetState, starts = K_PoStartNext;
        /* Down: the minidriver first, then the power manager, then passed down. */
        irp = powerIrp(PowerDeviceD3);
        CHECK(sendPowerAt(&x, irp, irqls[i]) == STATUS_PENDING);
        CHECK(irp->Completed == 0 && countCmd(WKS_SRB_CHANGE_POWER_STATE) == n);   /* nothing waited for in the dispatch */
        K_Settle();
        CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_SUCCESS && irp->CompletedBy == completionThread);
        CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == n + 1);
        CHECK(mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, n)].Srb && mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, n)].Irql == DISPATCH_LEVEL);
        CHECK(K_PoSetState == sets + 1 && K_PoSetStateBy == completionThread && K_PoStartNext == starts + 1);
        CHECK(mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, n)].Seq < K_PoSetStateSeq && K_PoSetStateSeq < lowerPowerSeq);
        K_FreeIrp(irp);
        /* Up: passed down and waited for, then the minidriver and the power manager. */
        irp = powerIrp(PowerDeviceD0);
        CHECK(sendPowerAt(&x, irp, irqls[i]) == STATUS_PENDING);
        CHECK(irp->Completed == 0);
        K_Settle();
        CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_SUCCESS && irp->CompletedBy == completionThread);
        CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == n + 2);
        CHECK(K_PoSetState == sets + 2 && K_PoStartNext == starts + 2);
        CHECK(lowerPowerSeq < mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, n + 1)].Seq && mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, n + 1)].Seq < K_PoSetStateSeq);
        K_FreeIrp(irp);
    }
    /* A system state is passed down at once. */
    irp = newIrp(IRP_MJ_POWER, IRP_MN_SET_POWER, NULL);
    irp->Stack[1].Parameters.Power.Type = SystemPowerState;
    CHECK(sendNow(x.Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == 4);
    removeDev(&x);
    finish(&x, "power");

    /* Sent from a work item, as WINWDM.386 sends it, to a minidriver that answers from a Low routine, which runs
     * in the same one thread: the work item returns at once and the Low routine runs. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    mini.PowerFromLow = 1;
    {
        POWERSEND p;
        PIO_WORKITEM item = IoAllocateWorkItem(x.Fdo);
        memset(&p, 0, sizeof(p));
        p.X = &x;
        p.Irp = powerIrp(PowerDeviceD3);
        IoQueueWorkItem(item, powerFromWork, DelayedWorkQueue, &p);
        K_Settle();
        CHECK(p.Done && p.Status == STATUS_PENDING);
        CHECK(p.Irp->Completed == 1 && p.Irp->IoStatus.Status == STATUS_SUCCESS && countCmd(WKS_SRB_CHANGE_POWER_STATE) == 1);
        IoFreeWorkItem(item);
        K_FreeIrp(p.Irp);
    }
    mini.PowerFromLow = 0;
    removeDev(&x);
    finish(&x, "power: from a work item");

    /* A device below with DO_POWER_PAGABLE: the FDO has it too. */
    begin(&x, 1, 0);
    x.Pdo->Flags |= DO_POWER_PAGABLE;
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(x.Fdo->Flags & DO_POWER_PAGABLE);
    removeDev(&x);
    finish(&x, "power: pagable");
}

/* A removal while the device's thread carries out a power request whose SRB the minidriver keeps: the removal waits
 * for that request before it takes the teardown mutex, uninitializes or detaches; a power request that comes once the
 * removal has closed the power gate is refused with STATUS_DELETE_PENDING, nothing sent to the minidriver (record
 * 0033, sections 3.3 and 3.11). */
static void powerVsRemoval(void)
{
    DEV x;
    ASYNC rem;
    PIRP irp, late;
    WKS_SRB *s;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    mini.HoldPower = 1;
    irp = powerIrp(PowerDeviceD3);
    CHECK(sendNow(x.Fdo, irp) == STATUS_PENDING);
    K_Settle();
    CHECK(mini.HeldPower && irp->Completed == 0 && countCmd(WKS_SRB_CHANGE_POWER_STATE) == 1);
    memset(&rem, 0, sizeof(rem));
    rem.X = &x;
    K_Spawn("remove", asyncRemove, &rem);
    K_Settle();
    CHECK(!rem.Done && x.D->FdoExt->Gone && x.D->Teardown.State == 1);
    CHECK(countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0 && x.Pdo->AttachedDevice == x.Fdo);
    late = powerIrp(PowerDeviceD3);
    CHECK(sendNow(x.Fdo, late) == STATUS_DELETE_PENDING);
    CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == 1 && K_PoStartNext == 1);
    K_FreeIrp(late);
    s = mini.HeldPower; mini.HeldPower = NULL; mini.HoldPower = 0;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_SUCCESS && irp->CompletedBy == completionThread);
    CHECK(!rem.Done);                               /* asleep until its next look */
    K_Advance(50000);
    CHECK(rem.Done && rem.Status == STATUS_SUCCESS && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1 && mini.AfterUninit == 0);
    CHECK(posOf(WKS_SRB_CHANGE_POWER_STATE, 0) < posOf(WKS_SRB_UNINITIALIZE_DEVICE, 0));
    K_FreeIrp(irp);
    finish(&x, "power against removal");
}

/* A power dispatch kept at each point where it can give way while a removal runs as far as it can, then let go:
 * one kept before it is admitted finds the gate closed and is refused with STATUS_DELETE_PENDING, touching nothing of
 * the device (whose record the removal may have freed); one kept after holds the removal before its teardown until
 * it has listed or passed down its request. A device state of the started device, a system state, and a system
 * control (IRP_MJ_SYSTEM_CONTROL, passed down through the same gate), each in turn. */
static void asyncPowerSend(void *p) { ASYNC *a = p; a->Status = K_Send(a->X->Fdo, a->Irp); a->Done = 1; }

static const char *const passKinds[3] = { "device state", "system state", "system control" };
static PIRP passIrp(int kind)
{
    PIRP irp;
    if (kind == 2) return newIrp(IRP_MJ_SYSTEM_CONTROL, 0, NULL);
    irp = powerIrp(PowerDeviceD3);
    if (kind) irp->Stack[1].Parameters.Power.Type = SystemPowerState;
    return irp;
}

static int powerDispatchCase(long at, int system)
{
    DEV x;
    ASYNC ps, rem;
    KT *sender;
    int kept, i;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    memset(&ps, 0, sizeof(ps)); memset(&rem, 0, sizeof(rem));
    ps.X = &x; rem.X = &x;
    ps.Irp = passIrp(system);
    sender = K_Spawn("power", asyncPowerSend, &ps);
    K_PreemptThread = sender; K_PreemptAt = at; K_PreemptSuspend = 1; K_PreemptSeen = 0;
    K_Settle();
    K_PreemptAt = 0; K_PreemptThread = NULL;
    kept = K_Suspended == sender;
    if (kept) {
        K_Spawn("remove", asyncRemove, &rem);
        for (i = 0; i < 3; ++i) { K_Settle(); K_Advance(30000); }
        K_Resume(sender);
    } else {
        K_Spawn("remove", asyncRemove, &rem);
    }
    for (i = 0; i < 4; ++i) { K_Settle(); K_Advance(30000); }
    K_PreemptSuspend = 0;
    CHECK(ps.Done && rem.Done && rem.Status == STATUS_SUCCESS);
    CHECK(ps.Irp->Completed == 1);
    CHECK(ps.Irp->IoStatus.Status == STATUS_SUCCESS || ps.Irp->IoStatus.Status == STATUS_DELETE_PENDING);
    if (ps.Irp->IoStatus.Status == STATUS_DELETE_PENDING) CHECK(ps.Status == STATUS_DELETE_PENDING && countCmd(WKS_SRB_CHANGE_POWER_STATE) == 0);
    else if (!system) CHECK(posOf(WKS_SRB_CHANGE_POWER_STATE, 0) >= 0 && posOf(WKS_SRB_CHANGE_POWER_STATE, 0) < posOf(WKS_SRB_UNINITIALIZE_DEVICE, 0));
    CHECK(K_PoStartNext == (system == 2 ? 0 : 1) && mini.AfterUninit == 0);
    K_FreeIrp(ps.Irp);
    finish(&x, system == 2 ? "dispatch against removal: system control" : system ? "power dispatch against removal: system state" : "power dispatch against removal: device state");
    return kept;
}

static void powerDispatchVsRemoval(void)
{
    int system;
    for (system = 0; system < 3; ++system) {
        long at, kept = 0;
        for (at = 1; at < 40; ++at) { if (!powerDispatchCase(at, system)) break; ++kept; }
        CHECK(kept >= 2);
        printf("dispatch against removal (%s): kept at %ld points\n", passKinds[system], kept);
    }

    /* A system state, and a system control, kept inside the driver below: the removal waits for its dispatch to
     * leave before it tears down and detaches. */
    for (system = 1; system < 3; ++system) {
        DEV x;
        ASYNC ps, rem;
        int i;
        begin(&x, 1, 0);
        CHECK(addDev(&x) == STATUS_SUCCESS);
        CHECK(startDev(&x) == STATUS_SUCCESS);
        memset(&ps, 0, sizeof(ps)); memset(&rem, 0, sizeof(rem));
        ps.X = &x; rem.X = &x;
        ps.Irp = passIrp(system);
        lower.HoldPower = 1;
        K_Spawn("power", asyncPowerSend, &ps);
        K_Settle();
        CHECK(lower.InPower && !ps.Done);
        K_Spawn("remove", asyncRemove, &rem);
        for (i = 0; i < 3; ++i) { K_Settle(); K_Advance(30000); }
        CHECK(!rem.Done && x.D->Teardown.State == 1 && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 0 && x.Pdo->AttachedDevice == x.Fdo);
        lower.HoldPower = 0;
        KeSetEvent(&lower.PowerGo, IO_NO_INCREMENT, FALSE);
        for (i = 0; i < 3; ++i) { K_Settle(); K_Advance(30000); }
        CHECK(ps.Done && ps.Status == STATUS_SUCCESS && ps.Irp->Completed == 1);
        CHECK(rem.Done && rem.Status == STATUS_SUCCESS && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
        K_FreeIrp(ps.Irp);
        finish(&x, system == 2 ? "dispatch against removal: system control inside the driver below" : "power dispatch against removal: inside the driver below");
    }
}

/* A pin's data format got and set on two threads: a get that comes while a set waits for the minidriver's
 * SRB_SET_DATA_FORMAT waits for the set, so that the set never frees the format it replaces under the get's copy, and
 * it gives the format the set made; a second set waits for the first (record 0033, section 3.6). */
static PIRP sendPinFormat(PFILE_OBJECT pin, ULONG flags, KSPROPERTY *prop, KSDATAFORMAT *buffer)
{
    PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, pin);
    PIO_STACK_LOCATION s = &irp->Stack[1];
    static const GUID connection = { STATIC_KSPROPSETID_Connection };
    memset(prop, 0, sizeof(*prop));
    prop->Set = connection;
    prop->Id = KSPROPERTY_CONNECTION_DATAFORMAT;
    prop->Flags = flags;
    s->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_PROPERTY;
    s->Parameters.DeviceIoControl.InputBufferLength = sizeof(*prop);
    s->Parameters.DeviceIoControl.Type3InputBuffer = prop;
    s->Parameters.DeviceIoControl.OutputBufferLength = sizeof(*buffer);
    irp->UserBuffer = buffer;
    return irp;
}

static void formatRace(void)
{
    RIG r;
    ASYNC set1, set2, get;
    KSPROPERTY p1, p2, p3;
    KSDATAFORMAT f1, f2, g;
    WKS_SRB *s;
    rigUp(&r, 1, 0);
    memset(&f1, 0, sizeof(f1)); f1.FormatSize = sizeof(f1); f1.SampleSize = 77;
    memset(&f2, 0, sizeof(f2)); f2.FormatSize = sizeof(f2); f2.SampleSize = 88;
    memset(&g, 0, sizeof(g));
    memset(&set1, 0, sizeof(set1)); memset(&set2, 0, sizeof(set2)); memset(&get, 0, sizeof(get));
    set1.X = set2.X = get.X = &r.X;
    set1.Irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_SET, &p1, &f1);
    get.Irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_GET, &p2, &g);
    set2.Irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_SET, &p3, &f2);
    mini.HoldFormat = 1;
    K_Spawn("set-1", asyncSend, &set1);
    K_Settle();
    CHECK(!set1.Done && mini.HeldFormat && countCmd(WKS_SRB_SET_DATA_FORMAT) == 1);
    K_Spawn("get", asyncSend, &get);
    K_Spawn("set-2", asyncSend, &set2);
    K_Settle();
    CHECK(!get.Done && !set2.Done && countCmd(WKS_SRB_SET_DATA_FORMAT) == 1);
    /* The SRB queue also serializes delivery. Verify that neither competing
     * operation could reach that queue before the format lock was released. */
    CHECK(WksStreamRequests(pinOf(r.Pin)->Stream) == 1);
    s = mini.HeldFormat; mini.HeldFormat = NULL;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(set1.Done && set1.Status == STATUS_SUCCESS && get.Done && get.Status == STATUS_SUCCESS);
    CHECK(g.SampleSize == 77 && g.FormatSize == sizeof(g));
    CHECK(!set2.Done && countCmd(WKS_SRB_SET_DATA_FORMAT) == 2 && mini.HeldFormat);
    s = mini.HeldFormat; mini.HeldFormat = NULL; mini.HoldFormat = 0;
    srbDone(s, STATUS_SUCCESS);
    K_Settle();
    CHECK(set2.Done && set2.Status == STATUS_SUCCESS && pinOf(r.Pin)->Format->SampleSize == 88);
    K_FreeIrp(set1.Irp); K_FreeIrp(get.Irp); K_FreeIrp(set2.Irp);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "format: get and set on two threads");
}

/* A pin's data format set when the copy the class caches cannot be allocated: the set fails with
 * STATUS_INSUFFICIENT_RESOURCES and the minidriver is not sent SRB_SET_DATA_FORMAT, so the format cached, and what a get
 * gives, stays the one it accepted last (record 0033, section 3.6). The larger format's size is one no other allocation
 * of the path has, so only the copy's allocation fails. */
typedef struct { KSDATAFORMAT F; unsigned char Extra[36]; } BIGFORMAT;

static void formatAllocFails(void)
{
    RIG r;
    KSPROPERTY p;
    KSDATAFORMAT f1, g;
    BIGFORMAT f2;
    PIRP irp;
    NTSTATUS st;
    rigUp(&r, 1, 0);
    memset(&f1, 0, sizeof(f1)); f1.FormatSize = sizeof(f1); f1.SampleSize = 77;
    irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_SET, &p, &f1);
    CHECK(sendNow(r.X.Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(countCmd(WKS_SRB_SET_DATA_FORMAT) == 1 && pinOf(r.Pin)->Format->SampleSize == 77);
    memset(&f2, 0, sizeof(f2)); f2.F.FormatSize = sizeof(f2); f2.F.SampleSize = 88;
    irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_SET, &p, &f2.F);
    irp->Stack[1].Parameters.DeviceIoControl.OutputBufferLength = sizeof(f2);
    K_FailAllocBytes = sizeof(f2);
    st = sendNow(r.X.Fdo, irp);
    K_FreeIrp(irp);
    CHECK(K_FailAllocBytes == 0);                       /* the copy's allocation was the one failed */
    CHECK(st == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(countCmd(WKS_SRB_SET_DATA_FORMAT) == 1);
    CHECK(pinOf(r.Pin)->Format->SampleSize == 77 && pinOf(r.Pin)->Format->FormatSize == sizeof(f1));
    memset(&g, 0, sizeof(g));
    irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_GET, &p, &g);
    CHECK(sendNow(r.X.Fdo, irp) == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(g.SampleSize == 77 && g.FormatSize == sizeof(g));
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "format: set whose copy cannot be allocated");
}

/* Reads and writes: their checks, the MDL chain, the mapping, the copies. */
typedef struct {
    KSSTREAM_HEADER H[2];
    unsigned char A[64], B[32];
} TWO;

static PIRP sendHeaders(DEV *x, PFILE_OBJECT pin, ULONG code, PVOID headers, ULONG bytes, KPROCESSOR_MODE mode, NTSTATUS *st)
{
    PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, pin);
    irp->RequestorMode = mode;
    irp->Stack[1].Parameters.DeviceIoControl.IoControlCode = code;
    irp->Stack[1].Parameters.DeviceIoControl.OutputBufferLength = bytes;
    irp->UserBuffer = headers;
    *st = sendNow(x->Fdo, irp);
    return irp;
}

static void mappingMock(void)
{
    /* XP DDK wdm.h MDL bits omitted from the STREAM.SYS shim. */
    const CSHORT partial = 0x0010, partialMapped = 0x0020;
    unsigned violations;
    char data[16];
    PMDL mdl;

    K_Init();
    mdl = IoAllocateMdl(data, sizeof(data), FALSE, FALSE, NULL);
    CHECK(mdl != NULL);
    if (!mdl) return;

    violations = K_Violations;
    K_ExpectedViolations = 1;
    K_FailMapAt = 1;
    CHECK(!MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority));
    CHECK(K_ExpectedViolations == 0 && K_Violations == violations + 1 && !K_FailedMapAddress);
    K_ExpectedViolations = 0;
    K_Violations = violations;

    MmProbeAndLockPages(mdl, KernelMode, IoReadAccess);
    CHECK(!MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority));
    CHECK(K_FailedMapAddress == data && K_MdlMapped() == 0);
    K_FailMapAt = 0;

    mdl->MdlFlags |= partial;
    CHECK(MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) == data);
    CHECK(mdl->MdlFlags & partialMapped);
    MmUnmapLockedPages(data, mdl);
    CHECK((mdl->MdlFlags & (partial | partialMapped | MDL_MAPPED_TO_SYSTEM_VA)) == partial);
    MmUnlockPages(mdl);
    IoFreeMdl(mdl);
    CHECK(K_MdlLive() == 0 && K_MdlLocked() == 0 && K_MdlMapped() == 0 && K_Violations == violations);
}

static void dataPath(void)
{
    RIG r;
    TWO t;
    PIRP irp;
    NTSTATUS st;
    MDL caller;
    PFILE_OBJECT w;
    KSSTREAM_HEADER bad[2];
    TWO *user;

    rigUp(&r, 1, 0);
    w = tOpenPin(&r.X, r.Filter, 1, &st);
    CHECK(w != NULL);
    memset(&t, 0, sizeof(t));
    t.H[0].Size = sizeof(KSSTREAM_HEADER); t.H[0].FrameExtent = 64; t.H[0].Data = t.A;
    irp = sendHeaders(&r.X, w, IOCTL_KS_READ_STREAM, &t, sizeof(KSSTREAM_HEADER), KernelMode, &st);
    CHECK(st == STATUS_INVALID_DEVICE_REQUEST);                         /* a read on a stream that takes data */
    K_FreeIrp(irp);
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_WRITE_STREAM, &t, sizeof(KSSTREAM_HEADER), KernelMode, &st);
    CHECK(st == STATUS_INVALID_DEVICE_REQUEST);                         /* a write on a stream that gives it */
    K_FreeIrp(irp);
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, &t, 8, KernelMode, &st);
    CHECK(st == STATUS_INVALID_BUFFER_SIZE);
    K_FreeIrp(irp);
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, &t, sizeof(KSSTREAM_HEADER) + 4, KernelMode, &st);
    CHECK(st == STATUS_INVALID_BUFFER_SIZE);                            /* not a whole number of headers */
    K_FreeIrp(irp);
    memset(bad, 0, sizeof(bad));
    bad[0].Size = sizeof(KSSTREAM_HEADER); bad[1].Size = sizeof(KSSTREAM_HEADER) + 8;
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, bad, 2 * sizeof(KSSTREAM_HEADER), KernelMode, &st);
    CHECK(st == STATUS_INVALID_BUFFER_SIZE);                            /* sizes that differ */
    K_FreeIrp(irp);
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, (PVOID)(ULONG_PTR)0x80000000UL, sizeof(KSSTREAM_HEADER), UserMode, &st);
    CHECK(st == STATUS_INVALID_USER_BUFFER && K_MdlLive() == 0);        /* an address above a program's */
    K_FreeIrp(irp);
    t.H[0].Data = NULL;
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, &t, sizeof(KSSTREAM_HEADER), KernelMode, &st);
    CHECK(st == STATUS_INVALID_USER_BUFFER && K_MdlLive() == 0);        /* a frame with no address */
    K_FreeIrp(irp);
    t.H[0].Data = t.A;
    K_FailLockAt = 1;
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, &t, sizeof(KSSTREAM_HEADER), KernelMode, &st);
    CHECK(st == STATUS_INVALID_USER_BUFFER);                            /* pages that do not lock */
    CHECK(K_MdlLive() == 0 && K_MdlLocked() == 0 && K_MdlMapped() == 0 && r.X.D->CompletePending == 0 && countCmd(WKS_SRB_READ_DATA) == 0);
    K_FreeIrp(irp);
    K_FailLockAt = 0;

    t.H[1].Size = sizeof(KSSTREAM_HEADER); t.H[1].FrameExtent = 32; t.H[1].Data = t.B;
    user = mmap((PVOID)0x10000000UL, sizeof(*user), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(user != MAP_FAILED && (ULONG_PTR)user < USER_LIMIT - sizeof(*user));
    if (user == MAP_FAILED || (ULONG_PTR)user >= USER_LIMIT - sizeof(*user)) {
        if (user != MAP_FAILED) munmap(user, sizeof(*user));
        goto cleanup;
    }
    *user = t;
    user->H[0].Data = user->A;
    user->H[1].Data = user->B;
    K_FailMapAt = 3;                  /* The header array and first frame map before the second frame fails. */
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, user, sizeof(user->H), UserMode, &st);
    CHECK(K_FailedMapAddress == user->B);
    CHECK(st == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(K_MdlLive() == 0 && K_MdlLocked() == 0 && K_MdlMapped() == 0 && r.X.D->CompletePending == 0);
    CHECK(K_LegacyMapCalls == 0 && countCmd(WKS_SRB_READ_DATA) == 0);
    if (st == STATUS_PENDING) { readFinish(srbOf(irp), STATUS_SUCCESS); K_Settle(); }
    K_FreeIrp(irp);
    K_FailMapAt = 0;

    /* A pair of frames at their byte-offset addresses, chained in header order. */
    memset(&t, 0, sizeof(t));
    memset(t.A, 0xEE, sizeof(t.A)); memset(t.B, 0xEE, sizeof(t.B));
    t.H[0].Size = t.H[1].Size = sizeof(KSSTREAM_HEADER);
    t.H[0].FrameExtent = 64; t.H[0].Data = t.A;
    t.H[1].FrameExtent = 32; t.H[1].Data = t.B;
    memset(&caller, 0, sizeof(caller));
    caller.Owner = 1;
    nlog = 0;
    irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, r.Pin);
    irp->MdlAddress = &caller;
    irp->Stack[1].Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
    irp->Stack[1].Parameters.DeviceIoControl.OutputBufferLength = sizeof(t.H);
    irp->UserBuffer = t.H;
    CHECK(sendNow(r.X.Fdo, irp) == STATUS_PENDING);
    CHECK(mini.ChainLen == 2 && mini.ChainSeen[0]->ByteCount == 64 && mini.ChainSeen[1]->ByteCount == 32);
    CHECK(mini.ChainSeen[0]->Next == mini.ChainSeen[1] && mini.ChainSeen[1]->Next == NULL);
    CHECK(mini.MappedSeen[0] == t.A && mini.MappedSeen[1] == t.B);
    CHECK(irp->MdlAddress == mini.ChainSeen[0]);                    /* the class's chain in place of the caller's while the minidriver holds it */
    /* The caller changes its header array: the copy's values stand. */
    t.H[0].FrameExtent = 9999; t.H[0].Data = NULL; t.H[1].DataUsed = 12345;
    readFinish(srbOf(irp), STATUS_SUCCESS);
    K_Settle();
    completedChecks(irp, STATUS_SUCCESS);
    CHECK(irp->MdlAtCompletion == &caller);
    CHECK(irp->IoStatus.Information == sizeof(t.H));
    CHECK(t.H[0].FrameExtent == 64 && t.H[0].DataUsed == 64 && t.H[1].DataUsed == 32 && t.H[0].Data == NULL && t.H[1].Data == t.B);
    CHECK(t.A[0] == 0x50 && t.A[63] == 0x50 && t.B[0] == 0x51 && t.B[31] == 0x51);
    CHECK(K_MdlLive() == 0 && K_MdlLocked() == 0 && K_MdlMapped() == 0);
    K_FreeIrp(irp);

    /* A write accepts a read-only header and leaves it untouched at completion. */
    memset(user, 0, sizeof(*user));
    user->H[0].Size = sizeof(KSSTREAM_HEADER); user->H[0].FrameExtent = 64;
    user->H[0].DataUsed = 16; user->H[0].Data = user->A;
    CHECK(mprotect(user, sizeof(*user), PROT_READ) == 0);
    K_ReadOnlyBuffer = user->H;
    irp = sendHeaders(&r.X, r.Pin, IOCTL_KS_READ_STREAM, user, sizeof(KSSTREAM_HEADER), UserMode, &st);
    CHECK(st == STATUS_INVALID_USER_BUFFER);
    if (st == STATUS_PENDING) {
        CHECK(mprotect(user, sizeof(*user), PROT_READ | PROT_WRITE) == 0);
        readFinish(srbOf(irp), STATUS_CANCELLED);
        K_Settle();
        CHECK(mprotect(user, sizeof(*user), PROT_READ) == 0);
    }
    K_FreeIrp(irp);
    irp = sendHeaders(&r.X, w, IOCTL_KS_WRITE_STREAM, user, sizeof(KSSTREAM_HEADER), UserMode, &st);
    CHECK(st == STATUS_PENDING && mini.ChainLen == 1 && mini.ChainSeen[0]->ByteCount == 16);
    if (st == STATUS_PENDING) {
        srbOf(irp)->NumberOfBytesToTransfer = 9;
        ((PKSSTREAM_HEADER)srbOf(irp)->CommandData.Pointer)->DataUsed = 8;
        readFinish(srbOf(irp), STATUS_SUCCESS);
        K_Settle();
        completedChecks(irp, STATUS_SUCCESS);
        CHECK(irp->IoStatus.Information == 9 && user->H[0].DataUsed == 16 && K_MdlLive() == 0);
    }
    K_FreeIrp(irp);
    K_ReadOnlyBuffer = NULL;
    CHECK(munmap(user, sizeof(*user)) == 0);
cleanup:
    cleanupAndClose(&r.X, w);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "data path");
}

static void lowerDriver(void)
{
    DEV x;
    PIRP irp;
    int pass;
    /* The start passed down: the driver below answers later, the class waits for it. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    lower.Mode = 1;
    CHECK(startDev(&x) == STATUS_SUCCESS && x.D->Started);
    /* The power-up passed down first and waited for, then the SRB. */
    irp = powerIrp(PowerDeviceD0);
    CHECK(sendNow(x.Fdo, irp) == STATUS_PENDING);
    K_Settle();
    CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_SUCCESS);
    K_FreeIrp(irp);
    CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == 1 && K_PoSetState == 1);
    CHECK(lowerPowerSeq < mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, 0)].Seq && mlog[posOf(WKS_SRB_CHANGE_POWER_STATE, 0)].Seq < K_PoSetStateSeq);
    lower.Mode = 0;
    removeDev(&x);
    finish(&x, "lower driver: pending");

    /* A power-up the driver below fails, at once and later: completed with its status, and neither the minidriver
     * nor the power manager is told of a power state the device did not reach. */
    for (pass = 0; pass < 2; ++pass) {
        begin(&x, 1, 0);
        CHECK(addDev(&x) == STATUS_SUCCESS);
        CHECK(startDev(&x) == STATUS_SUCCESS);
        lower.Mode = pass ? 1 : 2; lower.Status = STATUS_UNSUCCESSFUL;
        irp = powerIrp(PowerDeviceD0);
        CHECK(sendNow(x.Fdo, irp) == STATUS_PENDING);
        K_Settle();
        lower.Mode = 0; lower.Status = STATUS_SUCCESS;
        CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_UNSUCCESSFUL && irp->CompletedBy == completionThread);
        CHECK(countCmd(WKS_SRB_CHANGE_POWER_STATE) == 0);
        CHECK(K_PoSetState == 0 && K_PoStartNext == 1);
        K_FreeIrp(irp);
        removeDev(&x);
        finish(&x, pass ? "lower driver: power-up fails later" : "lower driver: power-up fails");
    }

    /* The driver below refuses the start: nothing is sent to the minidriver. */
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    lower.Mode = 2; lower.Status = STATUS_UNSUCCESSFUL;
    CHECK(startDev(&x) == STATUS_UNSUCCESSFUL);
    CHECK(nlog == 0 && !x.D->Started);
    lower.Mode = 0;
    removeDev(&x);
    finish(&x, "lower driver: refuses");
}

/* A create that has the FDO and has not yet been counted in, kept there while a removal runs to its end and the
 * device's record is freed: it is counted in on the FDO's extension, which the device object keeps, finds the device
 * gone and is refused, never touching the record (record 0033, section 3.11). */
static void createVsRemoval(void)
{
    DEV x;
    ASYNC cr;
    KT *creator;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    CHECK(startDev(&x) == STATUS_SUCCESS);
    memset(&cr, 0, sizeof(cr));
    cr.X = &x;
    creator = K_Spawn("create", asyncCreate, &cr);
    K_PreemptThread = creator; K_PreemptAt = 1; K_PreemptSuspend = 1; K_PreemptSeen = 0;
    K_Settle();
    K_PreemptAt = 0; K_PreemptThread = NULL;
    CHECK(K_Suspended == creator && !cr.Done);
    removeDev(&x);
    K_Settle();
    CHECK(K_Ended(completionThread) && K_PoolLive() == 1);  /* the record freed; the driver's extension is left */
    K_Resume(creator);
    K_Settle();
    CHECK(cr.Done && cr.Status == STATUS_DEVICE_REMOVED && cr.File == NULL);
    CHECK(x.Fdo->Deleted && extOf(x.Fdo)->Active == 0);
    finish(&x, "create against removal");
}

static void lateCreates(void)
{
    long at;
    long taken = 0;
    for (at = 1; at < 400; ++at) { int more = lateCreateCase(at); taken += lastTaken > 0; if (!more) break; }
    CHECK(at > 6 && taken > 3);
}

static void powerVeto(void)
{
    static const NTSTATUS answers[] = { STATUS_IO_DEVICE_ERROR, STATUS_NOT_IMPLEMENTED,
                                        STATUS_UNSUCCESSFUL, STATUS_SUCCESS };
    DEV x;
    PIRP irp;
    unsigned i;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS && startDev(&x) == STATUS_SUCCESS);
    mini.HaveFail = 1;
    mini.FailCommand = WKS_SRB_CHANGE_POWER_STATE;
    for (i = 0; i < sizeof(answers) / sizeof(answers[0]); ++i) {
        int sets = K_PoSetState, starts = K_PoStartNext;
        long seq = lowerPowerSeq;
        DEVICE_POWER_STATE requested = PowerDeviceD3;
        mini.FailStatus = answers[i];
        irp = powerIrp(requested);
        CHECK(sendPowerAt(&x, irp, DISPATCH_LEVEL) == STATUS_PENDING);
        K_Settle();
        CHECK(irp->Completed == 1 && mini.PowerState == requested && K_PoStartNext == starts + 1);
        if (mini.FailStatus == STATUS_IO_DEVICE_ERROR) {
            CHECK(irp->IoStatus.Status == STATUS_IO_DEVICE_ERROR);
            CHECK(K_PoSetState == sets && lowerPowerSeq == seq);
        } else {
            CHECK(irp->IoStatus.Status == STATUS_SUCCESS);
            CHECK(K_PoSetState == sets + 1 && lowerPowerSeq > seq);
        }
        K_FreeIrp(irp);
    }
    mini.FailStatus = STATUS_IO_DEVICE_ERROR;
    irp = powerIrp(PowerDeviceD0);
    CHECK(sendNow(x.Fdo, irp) == STATUS_PENDING);
    K_Settle();
    CHECK(irp->Completed == 1 && irp->IoStatus.Status == STATUS_SUCCESS && mini.PowerState == PowerDeviceD0);
    CHECK(K_PoSetState == 4 && K_PoStartNext == 5);
    K_FreeIrp(irp);
    removeDev(&x);
    finish(&x, "power: minidriver veto");
}

static void formatGet(void)
{
    static const struct { NTSTATUS Status; ULONG Capacity, Bytes, Information; } cases[] = {
        { STATUS_SUCCESS, sizeof(KSDATAFORMAT), 20, 20 },
        { STATUS_BUFFER_OVERFLOW, 0, 96, 96 },
        { STATUS_BUFFER_TOO_SMALL, sizeof(KSDATAFORMAT), 96, 96 },
        { STATUS_UNSUCCESSFUL, sizeof(KSDATAFORMAT), 96, 0 },
        { STATUS_NOT_IMPLEMENTED, sizeof(KSDATAFORMAT), 0, sizeof(KSDATAFORMAT) },
        { STATUS_NOT_IMPLEMENTED, 0, 0, sizeof(KSDATAFORMAT) },
        { STATUS_NOT_IMPLEMENTED, 8, 0, 0 },
        { STATUS_SUCCESS, 8, 96, 0 },
    };
    RIG r;
    KSPROPERTY prop;
    KSDATAFORMAT format;
    PIRP irp;
    unsigned i;
    rigUp(&r, 1, 0);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        NTSTATUS expected = cases[i].Status;
        mini.FormatStatus = expected;
        mini.FormatBytes = cases[i].Bytes;
        mini.FormatCapacity = (ULONG)-1;
        memset(&format, 0xee, sizeof(format));
        irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_GET, &prop, &format);
        irp->Stack[1].Parameters.DeviceIoControl.OutputBufferLength = cases[i].Capacity;
        if (expected == STATUS_NOT_IMPLEMENTED)
            expected = !cases[i].Capacity ? STATUS_BUFFER_OVERFLOW :
                       cases[i].Capacity < sizeof(format) ? STATUS_BUFFER_TOO_SMALL : STATUS_SUCCESS;
        else if (NT_SUCCESS(expected) && cases[i].Bytes > cases[i].Capacity) expected = STATUS_INVALID_BUFFER_SIZE;
        CHECK(sendNow(r.X.Fdo, irp) == expected);
        CHECK(countCmd(WKS_SRB_GET_DATA_FORMAT) == (int)i + 1 && mini.FormatCapacity == cases[i].Capacity);
        CHECK(irp->IoStatus.Information == cases[i].Information);
        if (i == 0) {
            CHECK(((UCHAR *)&format)[19] == 0x5a && ((UCHAR *)&format)[20] == 0xee);
        } else if (i == 4) CHECK(format.FormatSize == sizeof(format));
        else CHECK(((UCHAR *)&format)[0] == 0xee);
        K_FreeIrp(irp);
    }
    irp = sendPinFormat(r.Pin, KSPROPERTY_TYPE_GET, &prop, &format);
    K_FailAllocAt = 2;   /* property buffer succeeds, SRB allocation fails */
    CHECK(sendNow(r.X.Fdo, irp) == STATUS_INSUFFICIENT_RESOURCES && irp->IoStatus.Information == 0);
    CHECK(countCmd(WKS_SRB_GET_DATA_FORMAT) == (int)i);
    K_FreeIrp(irp);
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "format: minidriver get");
}

static void unknownControls(void)
{
    static const NTSTATUS answers[] = { STATUS_SUCCESS, STATUS_NOT_IMPLEMENTED, STATUS_UNSUCCESSFUL };
    static const UCHAR majors[] = { IRP_MJ_DEVICE_CONTROL, IRP_MJ_INTERNAL_DEVICE_CONTROL };
    RIG r;
    unsigned kind, major, i;
    rigUp(&r, 1, 8);
    for (kind = 0; kind < 2; ++kind) {
        ULONG command = kind ? 0x008 : 0x10a;  /* XP DDK SRB_COMMAND */
        PFILE_OBJECT file = kind ? r.Pin : r.Filter;
        for (major = 0; major < sizeof(majors); ++major) {
            for (i = 0; i < sizeof(answers) / sizeof(answers[0]); ++i) {
                PIRP irp = newIrp(majors[major], 0, file);
                NTSTATUS status;
                KIRQL old;
                int count = countCmd(command);
                irp->Stack[1].Parameters.DeviceIoControl.IoControlCode = 0xeeee;
                mini.UnknownIrp = NULL;
                mini.UnknownStatus = answers[i];
                KeRaiseIrql(major ? DISPATCH_LEVEL : PASSIVE_LEVEL, &old);
                status = K_Send(r.X.Fdo, irp);
                KeLowerIrql(old);
                CHECK(status == STATUS_PENDING);
                K_Settle();
                CHECK(mini.UnknownIrp == irp && countCmd(command) == count + 1);
                CHECK(irp->Completed == 1 &&
                      irp->IoStatus.Status == (i == 1 ? STATUS_INVALID_DEVICE_REQUEST : answers[i]));
                CHECK(irp->IoStatus.Information == (i == 0 ? 7 : 0));
                K_FreeIrp(irp);
            }
        }
    }
    {
        PIRP irp = newIrp(IRP_MJ_DEVICE_CONTROL, 0, r.Pin);
        irp->Stack[1].Parameters.DeviceIoControl.IoControlCode = 0xeeee;
        K_FailAllocAt = 1;
        CHECK(sendNow(r.X.Fdo, irp) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(countCmd(WKS_SRB_UNKNOWN_STREAM_COMMAND) == 6);
        K_FreeIrp(irp);
    }
    {
        PIRP irp = newIrp(IRP_MJ_QUERY_INFORMATION, 0, r.Pin);
        CHECK(!NT_SUCCESS(sendNow(r.X.Fdo, irp)));
        CHECK(countCmd(WKS_SRB_UNKNOWN_STREAM_COMMAND) == 6 && countCmd(WKS_SRB_UNKNOWN_DEVICE_COMMAND) == 6);
        K_FreeIrp(irp);
    }
    cleanupAndClose(&r.X, r.Pin);
    closeFile(&r.X, r.Filter);
    removeDev(&r.X);
    finish(&r.X, "unknown stream and device controls");
}

static void unknownPnp(void)
{
    static const NTSTATUS answers[] = { STATUS_SUCCESS, STATUS_NOT_IMPLEMENTED, STATUS_UNSUCCESSFUL };
    DEV x;
    unsigned i;
    begin(&x, 1, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS && startDev(&x) == STATUS_SUCCESS);
    for (i = 0; i < sizeof(answers) / sizeof(answers[0]); ++i) {
        PIRP irp = newIrp(IRP_MJ_PNP, 0xff, NULL);
        mini.UnknownIrp = NULL;
        mini.UnknownStatus = answers[i];
        lower.Mode = i == 0 ? 0 : (i == 1 ? 1 : 2);
        lower.Status = STATUS_INVALID_PARAMETER;
        CHECK(sendNow(x.Fdo, irp) == (i == 0 ? STATUS_SUCCESS : i == 1 ? STATUS_PENDING : lower.Status));
        K_Settle();
        CHECK(mini.UnknownIrp == irp && countCmd(0x10a) == (int)i + 1 && irp->Completed == 1);
        CHECK(irp->IoStatus.Status == (i == 0 ? STATUS_SUCCESS : lower.Status));
        K_FreeIrp(irp);
    }
    lower.Mode = 0;
    K_FailAllocAt = 1;
    CHECK(pnp(&x, 0xff) == STATUS_SUCCESS && countCmd(WKS_SRB_UNKNOWN_DEVICE_COMMAND) == (int)i);
    removeDev(&x);
    finish(&x, "unknown PnP requests");
}

static struct {
    int Count;
    ULONG Values[16];
    KIRQL Irql[16];
    long Locks[16];
    KEVENT Release;
} priorityLog;

static VOID WKS_STREAMAPI recordPriority(PVOID context)
{
    int index = priorityLog.Count++;
    CHECK(index < 16);
    if (index >= 16) return;
    priorityLog.Values[index] = (ULONG)(ULONG_PTR)context;
    priorityLog.Irql[index] = KeGetCurrentIrql();
    priorityLog.Locks[index] = K_SpinLocksHeld();
}

static VOID WKS_STREAMAPI holdPriority(PVOID context)
{
    recordPriority(context);
    KeWaitForSingleObject(&priorityLog.Release, Executive, KernelMode, FALSE, NULL);
}

static void enqueuePriority(DEV *x, WKS_STREAM_OBJECT *stream, ULONG priority, ULONG context)
{
    StreamClassCallAtNewPriority(stream, x->D->Ext, priority, recordPriority, (PVOID)(ULONG_PTR)context);
}

static void priorityFifo(void)
{
    RIG r;
    ASYNC close;
    WKS_STREAM_OBJECT *stream;
    unsigned i;
    static const ULONG priorities[] = { WKS_PRIORITY_HIGH, WKS_PRIORITY_LOW, WKS_PRIORITY_DISPATCH,
                                         WKS_PRIORITY_LOW_TO_HIGH };
    rigUp(&r, 0, 0);
    memset(&priorityLog, 0, sizeof(priorityLog));
    stream = &pinOf(r.Pin)->Stream->Object;
    for (i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i)
        enqueuePriority(&r.X, stream, priorities[i], i);
    enqueuePriority(&r.X, stream, WKS_PRIORITY_LOW_TO_HIGH + 1, 40);
    StreamClassCallAtNewPriority(stream, r.X.D->Ext, WKS_PRIORITY_LOW, NULL, NULL);
    StreamClassCallAtNewPriority(NULL, NULL, WKS_PRIORITY_LOW, recordPriority, NULL);
    K_FailAllocAt = 1;
    enqueuePriority(&r.X, stream, WKS_PRIORITY_LOW, 41);
    K_Settle();
    CHECK(priorityLog.Count == 4);
    for (i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i) {
        ULONG priority = priorities[i];
        CHECK(priorityLog.Values[i] == i);
        CHECK(priorityLog.Irql[i] == (priority == WKS_PRIORITY_LOW ? PASSIVE_LEVEL : DISPATCH_LEVEL));
        CHECK(priorityLog.Locks[i] == (priority == WKS_PRIORITY_HIGH || priority == WKS_PRIORITY_LOW_TO_HIGH));
    }

    memset(&close, 0, sizeof(close));
    close.X = &r.X;
    close.File = r.Pin;
    KeInitializeEvent(&priorityLog.Release, NotificationEvent, FALSE);
    StreamClassCallAtNewPriority(stream, r.X.D->Ext, WKS_PRIORITY_LOW, holdPriority, (PVOID)4);
    enqueuePriority(&r.X, stream, WKS_PRIORITY_HIGH, 5);
    enqueuePriority(&r.X, stream, WKS_PRIORITY_LOW, 6);
    K_Settle();
    CHECK(priorityLog.Count == 5 && priorityLog.Values[4] == 4);
    K_Spawn("close with Low running", asyncCleanupClose, &close);
    K_Settle();
    CHECK(!close.Done && countCmd(WKS_SRB_CLOSE_STREAM) == 1);
    enqueuePriority(&r.X, stream, WKS_PRIORITY_LOW, 7);
    enqueuePriority(&r.X, NULL, WKS_PRIORITY_DISPATCH, 8);
    KeSetEvent(&priorityLog.Release, IO_NO_INCREMENT, FALSE);
    K_Settle();
    K_WaitFor(asyncDone, &close, "priority drain to finish");
    CHECK(priorityLog.Count == 6 && priorityLog.Values[5] == 8);
    closeFile(&r.X, r.Filter);

    memset(&close, 0, sizeof(close));
    close.X = &r.X;
    KeInitializeEvent(&priorityLog.Release, NotificationEvent, FALSE);
    StreamClassCallAtNewPriority(NULL, r.X.D->Ext, WKS_PRIORITY_LOW, holdPriority, (PVOID)9);
    enqueuePriority(&r.X, NULL, WKS_PRIORITY_HIGH, 10);
    K_Settle();
    CHECK(priorityLog.Count == 7 && priorityLog.Values[6] == 9);
    K_Spawn("remove with Low running", asyncRemove, &close);
    K_Settle();
    CHECK(!close.Done && countCmd(WKS_SRB_UNINITIALIZE_DEVICE) == 1);
    KeSetEvent(&priorityLog.Release, IO_NO_INCREMENT, FALSE);
    K_WaitFor(asyncDone, &close, "device priority drain to finish");
    CHECK(priorityLog.Count == 7 && close.Status == STATUS_SUCCESS);
    finish(&r.X, "priority FIFO and close drain");
}

static BOOLEAN NTAPI queueInterruptPair(PVOID context)
{
    DEV *x = context;
    /* Enter as the adapter ISR for two requests before its DPC runs. */
    x->D->IrqOwner = KeGetCurrentThread();
    enqueuePriority(x, NULL, WKS_PRIORITY_HIGH, 1);
    enqueuePriority(x, NULL, WKS_PRIORITY_LOW_TO_HIGH, 2);
    enqueuePriority(x, NULL, WKS_PRIORITY_LOW, 99); /* DIRQL reserve exhausted until the DPC */
    x->D->IrqOwner = NULL;
    irqKick(x->D);
    return TRUE;
}

static void interruptPriorityFifo(void)
{
    DEV x;
    begin(&x, 0, 0);
    CHECK(addDev(&x) == STATUS_SUCCESS);
    x.D->Driver->Init.HwInterrupt = miniInterrupt;
    CHECK(startHardware(&x) == STATUS_SUCCESS);
    memset(&priorityLog, 0, sizeof(priorityLog));
    CHECK(KeSynchronizeExecution(&hardware.Interrupt, queueInterruptPair, &x));
    enqueuePriority(&x, NULL, WKS_PRIORITY_DISPATCH, 3);
    K_Settle();
    CHECK(priorityLog.Count == 3 && priorityLog.Values[0] == 1 &&
          priorityLog.Values[1] == 2 && priorityLog.Values[2] == 3);
    CHECK(priorityLog.Irql[0] == 8 && priorityLog.Irql[1] == 8 && priorityLog.Irql[2] == DISPATCH_LEVEL);
    removeDev(&x);
    CHECK(!hardware.Lines);
    finish(&x, "interrupt priority FIFO");
}

typedef struct { const char *Name; void (*Run)(void); } CASE;
static const CASE cases[] = {
    { "hardware", hardwareStream }, { "unsynchronizedHardware", unsynchronizedHardware },
    { "hardwareErrors", hardwareErrors },
    { "registration", registration }, { "addDevice", addDevice_ }, { "addDeviceNoThread", addDeviceNoThread },
    { "addDeviceThreadFails", addDeviceThreadFails }, { "startStop", startStop }, { "filterAndPins", filterAndPins },
    { "readsPending", readsPending }, { "completionThread", completionThread_ }, { "shares", shares }, { "sweeps", sweeps },
    { "teardown", teardown }, { "teardownHook", teardownHook }, { "admission", admission }, { "lateCreate", lateCreates },
    { "staleTimer", staleTimer }, { "tickRace", tickRace }, { "power", power }, { "mappingMock", mappingMock }, { "dataPath", dataPath }, { "lowerDriver", lowerDriver },
    { "createVsRemoval", createVsRemoval }, { "powerVsRemoval", powerVsRemoval },
    { "powerDispatchVsRemoval", powerDispatchVsRemoval }, { "formatRace", formatRace },
    { "formatAllocFails", formatAllocFails }, { "streamState", streamState },
    { "descriptorBuffer", descriptorBuffer }, { "closeUnderMemoryPressure", closeUnderMemoryPressure },
    { "startupRequests", startupRequests }, { "powerVeto", powerVeto },
    { "priorityFifo", priorityFifo }, { "interruptPriorityFifo", interruptPriorityFifo },
    { "formatGet", formatGet }, { "unknownControls", unknownControls }, { "unknownPnp", unknownPnp },
};

int main(int argc, char **argv)
{
    size_t i;
    int a;
    if (argc > 1) {
        for (a = 1; a < argc; ++a) {
            int found = 0;
            for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
                if (!strcmp(argv[a], cases[i].Name)) { cases[i].Run(); found = 1; }
            if (!found) { printf("no case %s\n", argv[a]); return 2; }
        }
    } else {
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) cases[i].Run();
    }
    printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
