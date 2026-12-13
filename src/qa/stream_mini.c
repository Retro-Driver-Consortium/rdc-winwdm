/* WKSTRM.SYS and WKSTRMU.SYS - the test minidriver of STREAM.SYS (design
 * record 0033, section 8, step 6; question 329): a capture minidriver of this
 * project's own with no hardware, bound to QEMU's edu PCI device (1234:11E8)
 * by qa/wkstrm.inf and touching no register of it.
 *
 *   - Its SRB_INITIALIZE_DEVICE is answered as usb-wdm-free's uvcwork.c
 *     answers it: held, a Low routine scheduled, which runs at PASSIVE_LEVEL
 *     and returns to the class's synchronization by LowToHigh; the High
 *     routine completes the SRB and arms the device's timer.
 *   - The device's timer sets itself again each time it runs, until
 *     SRB_UNINITIALIZE_DEVICE.
 *   - One stream, pin 0, capture, of one fixed format (qa/stream_pattern.h):
 *     its reads are held and filled, one each time the timer runs while the
 *     stream is in KSSTATE_RUN, each frame with the counted pattern; a stop
 *     gives every held read back with no data; a cancel gives back the one
 *     cancelled. Surprise removal gives the held reads back with
 *     STATUS_DEVICE_REMOVED. The test pin exposes the held count so the
 *     kernel client can withdraw the child only after all its reads arrive.
 *   - Each frame is reached through the request's MDL chain,
 *     Srb->Irp->MdlAddress, one MDL per header with data, as usb-wdm-free's
 *     uvcportn.c (UvPortNtMap) maps one: MappedSystemVa where the MDL says it
 *     is mapped, else its own MmMapLockedPages, put right for the start of
 *     the page that NT before 4.0 Service Pack 4 returns (record 0033,
 *     section 3.10). That the address so found is the header's Data, and
 *     that the MDL holds the frame, is checked and counted.
 *
 * Built twice (src/installer/build_msvc.py, tests group): WKSTRM.SYS with the
 * class's synchronization on, and with WK_STRM_UNSYNC, WKSTRMU.SYS with it
 * off (TurnOffSynchronization). With it on, every routine the class calls but
 * the Low one is checked to run alone and at DISPATCH_LEVEL; a fault is
 * logged and counted. Each line goes to the debug port through DbgPrint:
 * every SRB as it comes, the IRQL of the Low and High routines, every
 * thirtieth tick, and the counts at SRB_UNINITIALIZE_DEVICE.
 *
 * WKSTRMD.SYS uses the same pin and pattern with edu DMA and INTx.
 *
 * Declarations from the Windows 2000 DDK's inc/ddk/wdm/strmini.h and
 * inc/ks.h; the routines' IRQLs and synchronization from the class's
 * documentation as record 0033, section 2, cites it. usb-wdm-free's
 * uvcwork.c and uvcportn.c were read for how a minidriver uses the class;
 * nothing of them is taken.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <strmini.h>
#include "stream_pattern.h"
#ifdef WK_STRM_SECTION11
#include "stream_section11.h"
#endif

#if defined(WK_STRM_DMA)
#define NAME "WKSTRMD"
#define UNSYNC FALSE
#elif defined(WK_STRM_UNSYNC)
#define NAME "WKSTRMU"
#define UNSYNC TRUE
#elif defined(WK_STRM_SECTION11)
#define NAME "WKSTRM"
#define UNSYNC TRUE
#else
#define NAME "WKSTRM"
#define UNSYNC FALSE
#endif

#define LOG(text) DbgPrint(NAME ": " text "\n")
#define LOG1(text, a) DbgPrint(NAME ": " text "\n", a)
#define LOG2(text, a, b) DbgPrint(NAME ": " text "\n", a, b)

/* 30 frames a second. */
#define TICK_US 33333UL
/* The reads a stream holds at once. */
#define HELD 64

typedef struct {
    KSSTATE State;
    ULONG Frame;                        /* the number of the next frame */
    ULONG Count;
    PHW_STREAM_REQUEST_BLOCK Held[HELD];    /* oldest first */
} STRX;

typedef struct {
    KSPIN_LOCK Lock;                    /* the fields below with the class's synchronization off */
    PHW_STREAM_REQUEST_BLOCK Initialize;    /* held until the High routine */
    PHW_STREAM_OBJECT Stream;           /* the open stream, or NULL */
    BOOLEAN TimerOn;
    ULONG Ticks;
    ULONG Frames;
    LONG InRoutine;
    ULONG Overlaps;                     /* two routines at once, synchronization on */
    ULONG IrqlFaults;                   /* a routine not at DISPATCH_LEVEL, synchronization on */
    ULONG MapFaults;                    /* a frame with no MDL, or an MDL short of it */
#ifdef WK_STRM_DMA
    KIRQL Dirql;
    ULONG BarLength, Tx, Rx, Header, Offset, Chunk, Destination;
    PDEVICE_OBJECT Lower;
    USHORT Command;
    BOOLEAN Master, Reading;
    PULONG Registers, RemovedRegisters;
    PUCHAR Common;
    ULONG CommonBus;
    PHYSICAL_ADDRESS Bar;
    PHW_STREAM_REQUEST_BLOCK Active;
    NTSTATUS ActiveError;
#endif
    ULONG DataFaults;                   /* the MDL's address not the header's Data */
#ifdef WK_STRM_SECTION11
    PDEVICE_OBJECT ProbePdo;
    PHW_STREAM_OBJECT ProbeStream;
    LONG PriorityNext;
    LONG ProbeStarted;
    volatile LONG PowerReply;
    volatile ULONG DownSeen, UpSeen;
    WKST_REPORT Report;
#endif
} DEVX;

#ifdef WK_STRM_LARGE
#define FRAME_BYTES WKSP_LARGE_FRAME_BYTES
#else
#define FRAME_BYTES WKSP_FRAME_BYTES
#endif

static KSDATARANGE range = { {
    sizeof(KSDATARANGE), 0, FRAME_BYTES, 0,
    { WKSP_MAJOR_GUID }, { WKSP_SUB_GUID }, { STATIC_KSDATAFORMAT_SPECIFIER_NONE }
} };
static PKSDATAFORMAT formats[] = { &range };
/* PINNAME_VIDEO_CAPTURE, the 2000 DDK's inc/ksmedia.h. */
static GUID pinCategory = { 0xfb6c4281, 0x353, 0x11d1, { 0x90, 0x5f, 0x0, 0x0, 0xc0, 0xcc, 0x16, 0xba } };
static const GUID categories[] = { { STATIC_KSCATEGORY_CAPTURE } };
static const GUID heldSet = { WKSP_HELD_GUID };
static const KSPROPERTY_ITEM heldItem[] = {
    {0, {(PFNKSHANDLER)1}, sizeof(KSPROPERTY), sizeof(ULONG), {NULL}, NULL, 0, NULL, NULL, 0}
};
#ifdef WK_STRM_SECTION11
static const GUID probeSet = WKST_SET;
static const KSPROPERTY_ITEM probeItem[] = {
    {0, {(PFNKSHANDLER)1}, sizeof(KSPROPERTY), sizeof(WKST_REPORT), {NULL}, NULL, 0, NULL, NULL, 0}
};
#endif
static KSPROPERTY_SET streamProps[] = {
    {&heldSet, 1, heldItem, 0, NULL},
#ifdef WK_STRM_SECTION11
    {&probeSet, 1, probeItem, 0, NULL},
#endif
};
static const GUID wildcard = { STATIC_GUID_NULL };
static KSTOPOLOGY topology = { 1, categories, 0, NULL, 0, NULL, NULL, 0 };

typedef struct {
    HW_STREAM_HEADER Header;
    HW_STREAM_INFORMATION Info;         /* HW_STREAM_DESCRIPTOR's first entry */
} DESCRIPTOR;

static BOOLEAN sameGuid(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

#ifdef WK_STRM_SECTION11
/* The PCI fixture supplies the vector. It does not generate interrupts for
 * this reading, so the shared ISR never claims one. */
static BOOLEAN STREAMAPI probeInterrupt(PVOID context)
{
    (void)context;
    return FALSE;
}

static VOID recordPriority(DEVX *x, ULONG id)
{
    LONG slot = InterlockedIncrement(&x->PriorityNext) - 1;
    if (slot < WKST_CALLBACKS)
        InterlockedExchange((PLONG)&x->Report.Priority[slot], (LONG)((id << 8) | KeGetCurrentIrql()));
}

static VOID STREAMAPI probeLowToHigh(PVOID context) { recordPriority(context, WkstLowToHigh); }
static VOID STREAMAPI probeHigh(PVOID context) { recordPriority(context, WkstHigh); }
static VOID STREAMAPI probeDispatch(PVOID context) { recordPriority(context, WkstDispatch); }
static VOID STREAMAPI probeLastLow(PVOID context) { recordPriority(context, WkstLastLow); }

/* Enqueue all four while this holder is running. No callback can consume
 * a slot before this Low returns if the class serializes the holder. */
static VOID STREAMAPI probePriority(PVOID context)
{
    DEVX *x = context;
    PHW_STREAM_OBJECT s = x->ProbeStream;
    recordPriority(x, WkstLow);
    StreamClassCallAtNewPriority(s, x, LowToHigh, probeLowToHigh, x);
    StreamClassCallAtNewPriority(s, x, High, probeHigh, x);
    StreamClassCallAtNewPriority(s, x, Dispatch, probeDispatch, x);
    StreamClassCallAtNewPriority(s, x, Low, probeLastLow, x);
}

typedef struct {
    KEVENT Done;
    NTSTATUS Status;
} PROBE_POWER;

static VOID NTAPI probePowerDone(PDEVICE_OBJECT pdo, UCHAR minor, POWER_STATE state,
                                PVOID context, PIO_STATUS_BLOCK io)
{
    PROBE_POWER *p = context;
    (void)pdo; (void)minor; (void)state;
    p->Status = io->Status;
    KeSetEvent(&p->Done, IO_NO_INCREMENT, FALSE);
}

static NTSTATUS requestProbePower(DEVX *x, DEVICE_POWER_STATE state)
{
    PROBE_POWER p;
    POWER_STATE request;
    NTSTATUS status;
    if (!x->ProbePdo) return STATUS_NO_SUCH_DEVICE;
    KeInitializeEvent(&p.Done, NotificationEvent, FALSE);
    request.DeviceState = state;
    status = PoRequestPowerIrp(x->ProbePdo, IRP_MN_SET_POWER, request, probePowerDone, &p, NULL);
    if (status != STATUS_PENDING) return status;
    KeWaitForSingleObject(&p.Done, Executive, KernelMode, FALSE, NULL);
    return p.Status;
}

/* This runs on the device priority holder at PASSIVE_LEVEL, independently
 * of both the pin's callbacks and the class's device power thread. */
static VOID STREAMAPI probePower(PVOID context)
{
    static const NTSTATUS replies[WKST_POWER_CASES] = {
        STATUS_SUCCESS, STATUS_NOT_IMPLEMENTED, STATUS_IO_DEVICE_ERROR, STATUS_ACCESS_DENIED
    };
    DEVX *x = context;
    ULONG i;
    for (i = 0; i < WKST_POWER_CASES; ++i) {
        x->DownSeen = x->UpSeen = 0;
        x->PowerReply = replies[i];
        x->Report.Power[i].DownStatus = requestProbePower(x, PowerDeviceD3);
        x->Report.Power[i].UpStatus = requestProbePower(x, PowerDeviceD0);
        x->Report.Power[i].DownSeen = x->DownSeen;
        x->Report.Power[i].UpSeen = x->UpSeen;
    }
    InterlockedExchange((PLONG)&x->Report.PowerDone, 1);
}

static NTSTATUS probeReport(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    WKST_REPORT *out = srb->CommandData.PropertyInfo->PropertyInfo;
    ULONG i;
    if (!InterlockedExchange(&x->ProbeStarted, 1)) {
        x->ProbeStream = srb->StreamObject;
        StreamClassCallAtNewPriority(x->ProbeStream, x, Low, probePriority, x);
        StreamClassCallAtNewPriority(NULL, x, Low, probePower, x);
    }
    RtlZeroMemory(out, sizeof(*out));
    out->Connected = x->Report.Connected;
    out->Dirql = x->Report.Dirql;
    for (i = 0; i < WKST_CALLBACKS; ++i)
        out->Priority[i] = *(volatile ULONG *)&x->Report.Priority[i];
    out->PriorityCount = *(volatile ULONG *)&x->PriorityNext;
    out->PinUnhandled = x->Report.PinUnhandled;
    out->DeviceUnhandled = x->Report.DeviceUnhandled;
    out->FormatFallback = x->Report.FormatFallback;
    out->FormatSmall = x->Report.FormatSmall;
    out->PowerDone = *(volatile ULONG *)&x->Report.PowerDone;
    if (out->PowerDone) RtlCopyMemory(out->Power, x->Report.Power, sizeof(out->Power));
    srb->ActualBytesTransferred = sizeof(*out);
    return STATUS_SUCCESS;
}

static NTSTATUS probeUnknown(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb, BOOLEAN pin)
{
    PIRP irp = srb->Irp;
    PIO_STACK_LOCATION stack;
    PULONG word;
    ULONG code;
    if (!irp || (srb->StreamObject != NULL) != pin) return STATUS_INVALID_PARAMETER;
    stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->MajorFunction != IRP_MJ_DEVICE_CONTROL) return STATUS_NOT_IMPLEMENTED;
    word = irp->AssociatedIrp.SystemBuffer;
    code = stack->Parameters.DeviceIoControl.IoControlCode;
    if (code != WKST_ECHO && code != WKST_REFUSE && code != WKST_UNHANDLED) return STATUS_NOT_IMPLEMENTED;
    if (!stack->FileObject || stack->Parameters.DeviceIoControl.InputBufferLength != sizeof(*word) ||
        stack->Parameters.DeviceIoControl.OutputBufferLength != sizeof(*word) || !word || *word != WKST_TOKEN)
        return STATUS_INVALID_PARAMETER;
    if (code == WKST_UNHANDLED) {
        if (pin) ++x->Report.PinUnhandled; else ++x->Report.DeviceUnhandled;
        return STATUS_NOT_IMPLEMENTED;
    }
    if (code == WKST_REFUSE) return STATUS_ACCESS_DENIED;
    *word = pin ? WKST_PIN_REPLY : WKST_DEVICE_REPLY;
    irp->IoStatus.Information = sizeof(*word);
    return STATUS_SUCCESS;
}

static NTSTATUS probeFormat(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    PKSDATAFORMAT f = srb->CommandData.OpenFormat;
    ULONG bytes = srb->NumberOfBytesToTransfer;
    if (!bytes && !f) {
        srb->ActualBytesTransferred = sizeof(*f) + WKST_FORMAT_EXTRA;
        return STATUS_BUFFER_OVERFLOW;
    }
    if (!f) return STATUS_INVALID_PARAMETER;
    switch (bytes) {
    case sizeof(*f) - 1:
        ++x->Report.FormatSmall;
        srb->ActualBytesTransferred = sizeof(*f) + WKST_FORMAT_EXTRA;
        return STATUS_BUFFER_TOO_SMALL;
    case sizeof(*f) + 1:
        ++x->Report.FormatFallback;
        return STATUS_NOT_IMPLEMENTED;
    case sizeof(*f) + 2:
        return STATUS_IO_DEVICE_ERROR;
    case sizeof(*f):
        *f = range;
        f->SampleSize = WKST_FORMAT_SAMPLE;
        srb->ActualBytesTransferred = sizeof(*f);
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}
#endif

/* A caller's GUID matches ours, or is the wildcard. */
static BOOLEAN matches(const GUID *theirs, const GUID *ours) { return sameGuid(theirs, ours) || sameGuid(theirs, &wildcard); }

static BOOLEAN ourFormat(const KSDATAFORMAT *f)
{
    return f && f->FormatSize >= sizeof(KSDATAFORMAT) && sameGuid(&f->MajorFormat, &range.MajorFormat) &&
           sameGuid(&f->SubFormat, &range.SubFormat) && sameGuid(&f->Specifier, &range.Specifier);
}

#ifdef WK_STRM_DMA
/* The interrupt gate already excludes the other minidriver callbacks. */
#define miniLock(x, old) ((old) = 0, (VOID)(x))
#define miniUnlock(x, old) ((VOID)(old), (VOID)(x))
#else
#define miniLock(x, old) KeAcquireSpinLock(&(x)->Lock, &(old))
#define miniUnlock(x, old) KeReleaseSpinLock(&(x)->Lock, (old))
#endif

/* The check of a routine the class calls under its synchronization: alone,
 * at DISPATCH_LEVEL. Without it nothing is checked. */
static VOID enter(DEVX *x)
{
    if (UNSYNC) return;
    if (InterlockedIncrement(&x->InRoutine) != 1) { ++x->Overlaps; LOG("FAIL two routines at once"); }
#ifdef WK_STRM_DMA
    if (KeGetCurrentIrql() != x->Dirql) {
#else
    if (KeGetCurrentIrql() != DISPATCH_LEVEL) {
#endif
        ++x->IrqlFaults; LOG1("FAIL a routine at IRQL %u", KeGetCurrentIrql()); }
}

static VOID leave(DEVX *x)
{
    if (!UNSYNC) InterlockedDecrement(&x->InRoutine);
}

static VOID noData(PHW_STREAM_REQUEST_BLOCK srb)
{
    ULONG i;
    for (i = 0; i < srb->NumberOfBuffers; ++i) srb->CommandData.DataBufferArray[i].DataUsed = 0;
}

/* ------------------------------------------------------------- frames */

#ifdef WK_STRM_DMA
/* QEMU edu's BAR: https://www.qemu.org/docs/master/specs/edu.html. The
 * device's page stages a round trip from the class common buffer to the
 * stream's mapped pages. Every half of the trip generates an INTx. */
#define EDU_BUFFER 0x40000UL
#define EDU_DMA_INTERRUPT 0x100UL
#define EDU_DMA_LIMIT 0x00ffffffUL

static VOID eduStart(DEVX *x, ULONG from, ULONG to, ULONG length, BOOLEAN fromEdu)
{
    WRITE_REGISTER_ULONG(x->Registers + 0x80 / 4, from);
    WRITE_REGISTER_ULONG(x->Registers + 0x88 / 4, to);
    WRITE_REGISTER_ULONG(x->Registers + 0x90 / 4, length);
    WRITE_REGISTER_ULONG(x->Registers + 0x98 / 4, fromEdu ? 7 : 5);
}

static VOID finishDma(DEVX *x, NTSTATUS status)
{
    PHW_STREAM_REQUEST_BLOCK srb = x->Active;
    x->Active = NULL;
    if (!NT_SUCCESS(status)) noData(srb);
    srb->Status = status;
    StreamClassStreamNotification(StreamRequestComplete, srb->StreamObject, srb);
}

static VOID nextDma(DEVX *x)
{
    PHW_STREAM_REQUEST_BLOCK srb = x->Active;
    STRX *s = srb->StreamObject->HwStreamExtension;
    while (x->Header < srb->NumberOfBuffers) {
        PKSSTREAM_HEADER h = &srb->CommandData.DataBufferArray[x->Header];
        ULONG n = h->FrameExtent < FRAME_BYTES ? h->FrameExtent : FRAME_BYTES;
        ULONG bytes, i;
        PHYSICAL_ADDRESS address;
        if (!n || x->Offset == n) {
            h->DataUsed = n;
            h->OptionsFlags = 0;
            if (n) { ++s->Frame; ++x->Frames; }
            ++x->Header;
            x->Offset = 0;
            continue;
        }
        address = StreamClassGetPhysicalAddress(x, srb, (PUCHAR)h->Data + x->Offset, SRBDataBuffer, &bytes);
        if (!bytes || address.HighPart || address.LowPart > EDU_DMA_LIMIT ||
            bytes - 1 > EDU_DMA_LIMIT - address.LowPart) break;
        x->Chunk = n - x->Offset;
        if (x->Chunk > PAGE_SIZE) x->Chunk = PAGE_SIZE;
        if (x->Chunk > bytes) x->Chunk = bytes;
        x->Destination = address.LowPart;
        for (i = 0; i < x->Chunk; ++i) x->Common[i] = wkspByte(s->Frame, x->Offset + i);
        x->Reading = FALSE;
        eduStart(x, x->CommonBus, EDU_BUFFER, x->Chunk, FALSE);
        return;
    }
    if (x->Header == srb->NumberOfBuffers) finishDma(x, STATUS_SUCCESS);
    else {
        ++x->MapFaults;
        finishDma(x, STATUS_INVALID_PARAMETER);
    }
}

static BOOLEAN STREAMAPI eduInterrupt(PVOID context)
{
    DEVX *x = context;
    ULONG causes;
    if (!x->Registers) return FALSE;
    causes = READ_REGISTER_ULONG(x->Registers + 0x24 / 4);
    if (!(causes & EDU_DMA_INTERRUPT)) return FALSE;
    enter(x);
    WRITE_REGISTER_ULONG(x->Registers + 0x64 / 4, EDU_DMA_INTERRUPT);
    if (!x->Active) {
        ++x->DataFaults;
    } else if (!x->Reading) {
        ++x->Tx;
        if (!NT_SUCCESS(x->ActiveError)) finishDma(x, x->ActiveError);
        else {
            x->Reading = TRUE;
            eduStart(x, EDU_BUFFER, x->Destination, x->Chunk, TRUE);
        }
    } else {
        ++x->Rx;
        x->Offset += x->Chunk;
        if (!NT_SUCCESS(x->ActiveError)) finishDma(x, x->ActiveError);
        else nextDma(x);
    }
    leave(x);
    return TRUE;
}

static VOID beginDma(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    ULONG i, left = srb->NumberOfBytesToTransfer;
    x->Active = srb;
    x->ActiveError = STATUS_SUCCESS;
    x->Header = x->Offset = 0;
    if (srb->NumberOfScatterGatherElements && srb->ScatterGatherBuffer) {
        for (i = 0; i < srb->NumberOfScatterGatherElements; ++i) {
            const KSSCATTER_GATHER *e = &srb->ScatterGatherBuffer[i];
            if (!e->Length || e->Length > left || e->PhysicalAddress.HighPart ||
                e->PhysicalAddress.LowPart > EDU_DMA_LIMIT ||
                e->Length - 1 > EDU_DMA_LIMIT - e->PhysicalAddress.LowPart) break;
            left -= e->Length;
        }
        if (!left && i == srb->NumberOfScatterGatherElements) {
            nextDma(x);
            return;
        }
    }
    ++x->MapFaults;
    finishDma(x, STATUS_INVALID_PARAMETER);
}

static NTSTATUS NTAPI configDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static BOOLEAN pciCommand(DEVX *x, PUSHORT command, BOOLEAN write)
{
    PIRP irp = IoAllocateIrp(x->Lower->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    KEVENT done;
    BOOLEAN ok;
    if (!irp) return FALSE;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp->RequestorMode = KernelMode;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_PNP;
    stack->MinorFunction = write ? IRP_MN_WRITE_CONFIG : IRP_MN_READ_CONFIG;
    stack->Parameters.ReadWriteConfig.WhichSpace = 0;   /* PCI_WHICHSPACE_CONFIG */
    stack->Parameters.ReadWriteConfig.Buffer = command;
    stack->Parameters.ReadWriteConfig.Offset = 4;       /* PCI command word */
    stack->Parameters.ReadWriteConfig.Length = sizeof(*command);
    IoSetCompletionRoutine(irp, configDone, &done, TRUE, TRUE, TRUE);
    IoCallDriver(x->Lower, irp);
    KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    ok = (BOOLEAN)(NT_SUCCESS(irp->IoStatus.Status) && irp->IoStatus.Information == sizeof(*command));
    IoFreeIrp(irp);
    return ok;
}

static VOID cleanupEdu(DEVX *x, PULONG registers)
{
    if (x->Master) {
        USHORT command;
        if (!pciCommand(x, &x->Command, TRUE) || !pciCommand(x, &command, FALSE) ||
            command != x->Command) ++x->DataFaults;
        x->Master = FALSE;
    }
    if (registers) MmUnmapIoSpace(registers, x->BarLength);
}

static NTSTATUS prepareEdu(DEVX *x, PPORT_CONFIGURATION_INFORMATION c)
{
    ULONG i, size;
    USHORT command;
    PULONG registers;
    PHYSICAL_ADDRESS logical;
    x->Lower = c->PhysicalDeviceObject;
    if (!c->InterruptObject || !c->DmaAdapterObject) return STATUS_DEVICE_CONFIGURATION_ERROR;
    for (i = 0; i < c->NumberOfAccessRanges; ++i)
        if (c->AccessRanges[i].RangeInMemory && c->AccessRanges[i].RangeLength >= 0x100) break;
    if (i == c->NumberOfAccessRanges) return STATUS_DEVICE_CONFIGURATION_ERROR;
    x->Bar = c->AccessRanges[i].RangeStart;
    x->BarLength = c->AccessRanges[i].RangeLength;
    x->Common = StreamClassGetDmaBuffer(x);
    logical = StreamClassGetPhysicalAddress(x, NULL, x->Common, DmaBuffer, &size);
    if (!x->Common || size != PAGE_SIZE || logical.HighPart || logical.LowPart > EDU_DMA_LIMIT - (PAGE_SIZE - 1))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    x->CommonBus = logical.LowPart;
    registers = MmMapIoSpace(x->Bar, x->BarLength, MmNonCached);
    if (!registers) return STATUS_INSUFFICIENT_RESOURCES;
    if ((READ_REGISTER_ULONG(registers) & 0xffff) != 0x00ed ||
        !pciCommand(x, &x->Command, FALSE)) {
        cleanupEdu(x, registers);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    x->Master = TRUE;
    command = (USHORT)((x->Command | PCI_ENABLE_BUS_MASTER | PCI_ENABLE_MEMORY_SPACE) & ~0x400);
    if (!pciCommand(x, &command, TRUE) || !pciCommand(x, &command, FALSE) ||
        !(command & PCI_ENABLE_BUS_MASTER) || (command & 0x400)) {
        cleanupEdu(x, registers);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    x->Registers = registers;
    return STATUS_SUCCESS;
}

static VOID STREAMAPI uninitLow(PVOID context)
{
    PHW_STREAM_REQUEST_BLOCK srb = context;
    DEVX *x = srb->HwDeviceExtension;
    cleanupEdu(x, x->RemovedRegisters);
    x->RemovedRegisters = NULL;
    DbgPrint(NAME ": DMA summary tx=%lu rx=%lu frames=%lu irqfaults=%lu overlaps=%lu mapping=%lu data=%lu\n",
             x->Tx, x->Rx, x->Frames, x->IrqlFaults, x->Overlaps, x->MapFaults, x->DataFaults);
    srb->Status = STATUS_SUCCESS;
    StreamClassCompleteRequestAndMarkQueueReady(srb);
}
#else
/* The frame of a header from its MDL, as UvPortNtMap reaches it; *mapped
 * the address to unmap after, when this routine mapped it. */
static PUCHAR frameAddress(PMDL mdl, PVOID *mapped)
{
    PVOID va;
    *mapped = NULL;
    if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) return (PUCHAR)mdl->MappedSystemVa;
    va = MmMapLockedPages(mdl, KernelMode);
    if (!va) return NULL;
    *mapped = va;
    /* Before NT 4.0 SP4 the address returned is the start of its page. */
    return (PUCHAR)((ULONG_PTR)va & ~(ULONG_PTR)(PAGE_SIZE - 1)) + mdl->ByteOffset;
}

/* Each header with a length gets the next frame, through the next MDL of
 * the chain. Called with the device's lock held. */
static NTSTATUS fill(DEVX *x, STRX *s, PHW_STREAM_REQUEST_BLOCK srb)
{
    PMDL mdl = srb->Irp ? srb->Irp->MdlAddress : NULL;
    ULONG i;
    for (i = 0; i < srb->NumberOfBuffers; ++i) {
        PKSSTREAM_HEADER h = &srb->CommandData.DataBufferArray[i];
        ULONG n = h->FrameExtent < FRAME_BYTES ? h->FrameExtent : FRAME_BYTES;
        PUCHAR p;
        PVOID mapped;
        h->DataUsed = 0;
        if (!h->FrameExtent) continue;
        if (!mdl || MmGetMdlByteCount(mdl) < h->FrameExtent) {
            ++x->MapFaults;
            LOG1("FAIL header %lu has no MDL that holds it", i);
            return STATUS_INVALID_PARAMETER;
        }
        p = frameAddress(mdl, &mapped);
        if (!p) { ++x->MapFaults; LOG1("FAIL header %lu not mapped", i); return STATUS_INSUFFICIENT_RESOURCES; }
        if (p != (PUCHAR)h->Data) {
            if (!x->DataFaults++)
                LOG2("FAIL the MDL's address %08lx is not Data %08lx", (ULONG)(ULONG_PTR)p, (ULONG)(ULONG_PTR)h->Data);
        }
        wkspFill(p, n, s->Frame++);
        ++x->Frames;
        h->DataUsed = n;
        h->OptionsFlags = 0;
        if (mapped) MmUnmapLockedPages(mapped, mdl);
        mdl = mdl->Next;
    }
    return STATUS_SUCCESS;
}

#endif

/* ------------------------------------------------------------- the device's timer */

static VOID STREAMAPI tick(PVOID context)
{
    DEVX *x = context;
    PHW_STREAM_REQUEST_BLOCK srb = NULL;
    BOOLEAN again;
    KIRQL old;
    enter(x);
    miniLock(x, old);
    again = x->TimerOn;
    if (again) {
        ULONG ticks = ++x->Ticks;
        PHW_STREAM_OBJECT stream = x->Stream;
        if (stream) {
            STRX *s = stream->HwStreamExtension;
            if (s->State == KSSTATE_RUN && s->Count
#ifdef WK_STRM_DMA
                && !x->Active
#endif
                ) {
                ULONG i;
                srb = s->Held[0];
                for (i = 1; i < s->Count; ++i) s->Held[i - 1] = s->Held[i];
                --s->Count;
#ifdef WK_STRM_DMA
                beginDma(x, srb);
                srb = NULL;
#else
                srb->Status = fill(x, s, srb);
#endif
            }
        }
        if (ticks % 30 == 1) LOG2("tick %lu, %lu frames", ticks, x->Frames);
    }
    miniUnlock(x, old);
    if (srb) StreamClassStreamNotification(StreamRequestComplete, srb->StreamObject, srb);
    /* Set again from its own routine; SRB_UNINITIALIZE_DEVICE ends it. */
    if (again) StreamClassScheduleTimer(NULL, x, TICK_US, tick, x);
    leave(x);
}

/* ------------------------------------------------------------- the start: Low, then LowToHigh */

static VOID STREAMAPI initHigh(PVOID context)
{
    DEVX *x = context;
    PHW_STREAM_REQUEST_BLOCK srb;
    enter(x);
    LOG1("LowToHigh routine at IRQL %u", KeGetCurrentIrql());
    srb = x->Initialize;
    x->Initialize = NULL;
#ifdef WK_STRM_DMA
    x->TimerOn = (BOOLEAN)NT_SUCCESS(srb->Status);
    if (!x->TimerOn) {
        leave(x);
        StreamClassCompleteRequestAndMarkQueueReady(srb);
        return;
    }
#else
    x->TimerOn = TRUE;
    srb->Status = STATUS_SUCCESS;
#endif
    StreamClassScheduleTimer(NULL, x, TICK_US, tick, x);
    LOG("SRB_INITIALIZE_DEVICE completed");
    leave(x);
    StreamClassCompleteRequestAndMarkQueueReady(srb);
}

/* Not synchronized with anything: neither entered nor checked. */
static VOID STREAMAPI initLow(PVOID context)
{
    LOG1("Low routine at IRQL %u", KeGetCurrentIrql());
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) LOG("FAIL the Low routine is not at PASSIVE_LEVEL");
#ifdef WK_STRM_DMA
    {
        DEVX *x = context;
        PHW_STREAM_REQUEST_BLOCK srb = x->Initialize;
        srb->Status = prepareEdu(x, srb->CommandData.ConfigInfo);
        LOG1("edu DMA setup status %08lx", (ULONG)srb->Status);
        if (!NT_SUCCESS(srb->Status)) {
            x->Initialize = NULL;
            StreamClassCompleteRequestAndMarkQueueReady(srb);
            return;
        }
    }
#endif
    StreamClassCallAtNewPriority(NULL, context, LowToHigh, initHigh, context);
}

/* ------------------------------------------------------------- device requests */

static NTSTATUS streamInfo(PHW_STREAM_REQUEST_BLOCK srb)
{
    DESCRIPTOR *d = (DESCRIPTOR *)srb->CommandData.StreamBuffer;
    d->Header.NumberOfStreams = 1;
    d->Header.SizeOfHwStreamInformation = sizeof(HW_STREAM_INFORMATION);
    d->Header.Topology = &topology;
    d->Info.NumberOfPossibleInstances = 1;
    d->Info.DataFlow = KSPIN_DATAFLOW_OUT;
    d->Info.DataAccessible = TRUE;
    d->Info.NumberOfFormatArrayEntries = 1;
    d->Info.StreamFormatsArray = formats;
    d->Info.NumStreamPropArrayEntries = sizeof(streamProps) / sizeof(streamProps[0]);
    d->Info.StreamPropertiesArray = streamProps;
    d->Info.Category = &pinCategory;
    d->Info.Name = &pinCategory;
    return STATUS_SUCCESS;
}

/* One range at a time ("SRB_GET_DATA_INTERSECTION"): STATUS_NO_MATCH; the
 * size alone, with STATUS_SUCCESS, when the buffer is a ULONG, as the 98
 * DDK's testcap sample answers it and the class takes it; else the format. */
static NTSTATUS intersect(PHW_STREAM_REQUEST_BLOCK srb)
{
    PSTREAM_DATA_INTERSECT_INFO ii = srb->CommandData.IntersectInfo;
    PKSDATARANGE want = ii->DataRange;
    srb->ActualBytesTransferred = 0;
    if (ii->StreamNumber != 0) return STATUS_INVALID_PARAMETER;
    if (!want || want->FormatSize < sizeof(KSDATARANGE) || !matches(&want->MajorFormat, &range.MajorFormat) ||
        !matches(&want->SubFormat, &range.SubFormat) || !matches(&want->Specifier, &range.Specifier))
        return STATUS_NO_MATCH;
    if (ii->SizeOfDataFormatBuffer == sizeof(ULONG)) {
        *(PULONG)ii->DataFormatBuffer = sizeof(KSDATAFORMAT);
        srb->ActualBytesTransferred = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    if (ii->SizeOfDataFormatBuffer < sizeof(KSDATAFORMAT)) return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(ii->DataFormatBuffer, &range, sizeof(KSDATAFORMAT));
    srb->ActualBytesTransferred = sizeof(KSDATAFORMAT);
    return STATUS_SUCCESS;
}

static VOID STREAMAPI receiveData(PHW_STREAM_REQUEST_BLOCK srb);
static VOID STREAMAPI receiveControl(PHW_STREAM_REQUEST_BLOCK srb);

static NTSTATUS openStream(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    PHW_STREAM_OBJECT stream = srb->StreamObject;
    STRX *s = stream->HwStreamExtension;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    if (stream->StreamNumber != 0 || !s) return STATUS_INVALID_PARAMETER;
    if (!ourFormat(srb->CommandData.OpenFormat)) return STATUS_NO_MATCH;
    RtlZeroMemory(s, sizeof(*s));
    s->State = KSSTATE_STOP;
    stream->ReceiveDataPacket = receiveData;
    stream->ReceiveControlPacket = receiveControl;
#ifdef WK_STRM_DMA
    stream->Dma = TRUE;
    stream->Pio = FALSE;
#else
    stream->Dma = FALSE;
    stream->Pio = TRUE;
#endif
    stream->StreamHeaderMediaSpecific = 0;
    miniLock(x, old);
    if (x->Stream) status = STATUS_TOO_MANY_NODES;
    else x->Stream = stream;
    miniUnlock(x, old);
    return status;
}

static NTSTATUS closeStream(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    STRX *s = srb->StreamObject->HwStreamExtension;
    KIRQL old;
    miniLock(x, old);
    if (x->Stream == srb->StreamObject) x->Stream = NULL;
    miniUnlock(x, old);
    /* The class sends the close only once every SRB of the stream is back. */
    if (s->Count) LOG1("FAIL SRB_CLOSE_STREAM with %lu reads held", s->Count);
    LOG1("stream closed after %lu frames", s->Frame);
    return STATUS_SUCCESS;
}

/* The bus has gone: a paused stream's reads have no timer completion ahead.
 * Give them back while handles are still open so the host can finish removal. */
static VOID surprise(DEVX *x)
{
    PHW_STREAM_REQUEST_BLOCK reads[HELD];
    ULONG i, count = 0;
    KIRQL old;
    miniLock(x, old);
    if (x->Stream) {
        STRX *s = x->Stream->HwStreamExtension;
        count = s->Count;
        for (i = 0; i < count; ++i) reads[i] = s->Held[i];
        s->Count = 0;
        s->State = KSSTATE_STOP;
    }
    miniUnlock(x, old);
#ifdef WK_STRM_DMA
    if (x->Active) x->ActiveError = STATUS_DEVICE_REMOVED;
#endif
    LOG1("surprise removal with %lu reads held", count);
    for (i = 0; i < count; ++i) {
        noData(reads[i]);
        reads[i]->Status = STATUS_DEVICE_REMOVED;
        StreamClassStreamNotification(StreamRequestComplete, reads[i]->StreamObject, reads[i]);
    }
}

static VOID STREAMAPI receivePacket(PHW_STREAM_REQUEST_BLOCK srb)
{
    DEVX *x = srb->HwDeviceExtension;
    NTSTATUS status;
    KIRQL old;
    if (srb->Command == SRB_INITIALIZE_DEVICE) {
#ifdef WK_STRM_DMA
        x->Dirql = (KIRQL)srb->CommandData.ConfigInfo->BusInterruptLevel;
        x->Tx = x->Rx = x->Frames = x->IrqlFaults = x->Overlaps = x->MapFaults = x->DataFaults = 0;
#else
        KeInitializeSpinLock(&x->Lock);
#endif
    }
    enter(x);
    LOG1("device SRB %lu", (ULONG)srb->Command);
    switch (srb->Command) {
    case SRB_INITIALIZE_DEVICE:
#ifdef WK_STRM_SECTION11
        x->ProbePdo = srb->CommandData.ConfigInfo->RealPhysicalDeviceObject;
        x->Report.Connected = srb->CommandData.ConfigInfo->InterruptObject != NULL;
        x->Report.Dirql = srb->CommandData.ConfigInfo->BusInterruptLevel;
#endif
        srb->CommandData.ConfigInfo->StreamDescriptorSize = sizeof(DESCRIPTOR);
        /* Held, the device queue not ready, until the High routine (uvcwork.c's order). */
        x->Initialize = srb;
        srb->TimeoutCounter = 0;
        StreamClassCallAtNewPriority(NULL, x, Low, initLow, x);
        leave(x);
        return;
    case SRB_GET_STREAM_INFO: status = streamInfo(srb); break;
    case SRB_INITIALIZATION_COMPLETE: status = STATUS_SUCCESS; break;
    case SRB_OPEN_STREAM: status = openStream(x, srb); break;
    case SRB_CLOSE_STREAM: status = closeStream(x, srb); break;
    case SRB_GET_DATA_INTERSECTION: status = intersect(srb); break;
    case SRB_CHANGE_POWER_STATE:
        status = STATUS_SUCCESS;
#ifdef WK_STRM_SECTION11
        if (srb->CommandData.DeviceState == PowerDeviceD3) {
            ++x->DownSeen;
            status = x->PowerReply;
        } else if (srb->CommandData.DeviceState == PowerDeviceD0) ++x->UpSeen;
        break;
    case SRB_UNKNOWN_DEVICE_COMMAND: status = probeUnknown(x, srb, FALSE); break;
#else
        break;
#endif
    case SRB_SURPRISE_REMOVAL: surprise(x); status = STATUS_SUCCESS; break;
    case SRB_UNINITIALIZE_DEVICE:
        miniLock(x, old);
        x->TimerOn = FALSE;
        miniUnlock(x, old);
        StreamClassScheduleTimer(NULL, x, 0, NULL, NULL);
#ifdef WK_STRM_DMA
        x->RemovedRegisters = x->Registers;
        x->Registers = NULL;
        StreamClassCallAtNewPriority(NULL, x, Low, uninitLow, srb);
        leave(x);
        return;
#endif
        DbgPrint(NAME ": uninitialized: %lu ticks, %lu frames, %lu overlaps, %lu IRQL faults, %lu MDL faults, %lu Data faults\n",
                 x->Ticks, x->Frames, x->Overlaps, x->IrqlFaults, x->MapFaults, x->DataFaults);
        status = STATUS_SUCCESS;
        break;
    default: status = STATUS_NOT_IMPLEMENTED; break;
    }
    srb->Status = status;
    leave(x);
    StreamClassCompleteRequestAndMarkQueueReady(srb);
}

/* ------------------------------------------------------------- the stream's requests */

static VOID STREAMAPI receiveData(PHW_STREAM_REQUEST_BLOCK srb)
{
    PHW_STREAM_OBJECT stream = srb->StreamObject;
    DEVX *x = srb->HwDeviceExtension;
    STRX *s = stream->HwStreamExtension;
    BOOLEAN now = FALSE;
    KIRQL old;
    enter(x);
    if (srb->Command != SRB_READ_DATA) {
        srb->Status = STATUS_NOT_IMPLEMENTED;
        leave(x);
        StreamClassCompleteRequestAndMarkQueueReady(srb);
        return;
    }
    /* Held, so not timed out. */
    srb->TimeoutCounter = 0;
    miniLock(x, old);
    if (s->State == KSSTATE_STOP) {
        /* "If the stream is stopped, it should immediately complete and return the SRB." */
        noData(srb);
        srb->Status = STATUS_SUCCESS;
        now = TRUE;
    } else if (s->Count == HELD) {
        noData(srb);
        srb->Status = STATUS_INSUFFICIENT_RESOURCES;
        now = TRUE;
    } else {
        s->Held[s->Count++] = srb;
    }
    miniUnlock(x, old);
    StreamClassStreamNotification(ReadyForNextStreamDataRequest, stream);
    if (now) StreamClassStreamNotification(StreamRequestComplete, stream, srb);
    leave(x);
}

static VOID STREAMAPI receiveControl(PHW_STREAM_REQUEST_BLOCK srb)
{
    PHW_STREAM_OBJECT stream = srb->StreamObject;
    DEVX *x = srb->HwDeviceExtension;
    STRX *s = stream->HwStreamExtension;
    PHW_STREAM_REQUEST_BLOCK back[HELD];
    ULONG count = 0, i;
    KIRQL old;
    enter(x);
    LOG1("stream SRB %lu", (ULONG)srb->Command);
    switch (srb->Command) {
    case SRB_SET_STREAM_STATE:
        miniLock(x, old);
        s->State = srb->CommandData.StreamState;
        if (s->State == KSSTATE_STOP) {
            for (i = 0; i < s->Count; ++i) back[i] = s->Held[i];
            count = s->Count;
            s->Count = 0;
        }
        miniUnlock(x, old);
        LOG2("state %lu, %lu reads given back", (ULONG)srb->CommandData.StreamState, count);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_GET_STREAM_STATE:
        srb->CommandData.StreamState = s->State;
        srb->ActualBytesTransferred = sizeof(KSSTATE);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_GET_STREAM_PROPERTY:
#ifdef WK_STRM_SECTION11
        if (sameGuid(&srb->CommandData.PropertyInfo->Property->Set, &probeSet)) {
            srb->Status = probeReport(x, srb);
            break;
        }
#endif
        miniLock(x, old);
        *(PULONG)srb->CommandData.PropertyInfo->PropertyInfo = s->Count;
        miniUnlock(x, old);
        srb->ActualBytesTransferred = sizeof(ULONG);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_SET_DATA_FORMAT:
    case SRB_PROPOSE_DATA_FORMAT:
        srb->Status = ourFormat(srb->CommandData.OpenFormat) ? STATUS_SUCCESS : STATUS_NO_MATCH;
        break;
#ifdef WK_STRM_SECTION11
    case SRB_UNKNOWN_STREAM_COMMAND: srb->Status = probeUnknown(x, srb, TRUE); break;
    case SRB_GET_DATA_FORMAT: srb->Status = probeFormat(x, srb); break;
#endif
    default:
        srb->Status = STATUS_NOT_IMPLEMENTED;
        break;
    }
    for (i = 0; i < count; ++i) {
        noData(back[i]);
        back[i]->Status = STATUS_SUCCESS;
        StreamClassStreamNotification(StreamRequestComplete, stream, back[i]);
    }
    leave(x);
    StreamClassCompleteRequestAndMarkQueueReady(srb);
}

/* ------------------------------------------------------------- cancels and time-outs */

/* The SRB taken off the stream's held reads, or FALSE where it is not
 * there (the timer or a stop gave it back first). */
static BOOLEAN takeBack(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    STRX *s;
    BOOLEAN found = FALSE;
    ULONG i;
    KIRQL old;
    if (!(srb->Flags & SRB_HW_FLAGS_STREAM_REQUEST) || !srb->StreamObject) return FALSE;
    s = srb->StreamObject->HwStreamExtension;
    miniLock(x, old);
    for (i = 0; i < s->Count; ++i)
        if (s->Held[i] == srb) {
            found = TRUE;
            for (++i; i < s->Count; ++i) s->Held[i - 1] = s->Held[i];
            --s->Count;
            break;
        }
    miniUnlock(x, old);
    return found;
}

static VOID giveBack(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb, NTSTATUS status, const char *why)
{
#ifdef WK_STRM_DMA
    if (x->Active == srb) {
        x->ActiveError = status;
        return;
    }
#endif
    if (!takeBack(x, srb)) { DbgPrint(NAME ": %s of an SRB not held\n", why); return; }
    DbgPrint(NAME ": %s of a read\n", why);
    noData(srb);
    srb->Status = status;
    StreamClassStreamNotification(StreamRequestComplete, srb->StreamObject, srb);
}

static VOID STREAMAPI cancelPacket(PHW_STREAM_REQUEST_BLOCK srb)
{
    DEVX *x = srb->HwDeviceExtension;
    enter(x);
    giveBack(x, srb, STATUS_CANCELLED, "cancel");
    leave(x);
}

static VOID STREAMAPI timeoutPacket(PHW_STREAM_REQUEST_BLOCK srb)
{
    DEVX *x = srb->HwDeviceExtension;
    enter(x);
    giveBack(x, srb, STATUS_IO_TIMEOUT, "time-out");
    leave(x);
}

/* ------------------------------------------------------------- entry */

NTSTATUS DriverEntry(PVOID argument1, PVOID argument2)
{
    HW_INITIALIZATION_DATA init;
    RtlZeroMemory(&init, sizeof(init));
    init.HwInitializationDataSize = sizeof(init);
    init.HwReceivePacket = receivePacket;
    init.HwCancelPacket = cancelPacket;
    init.HwRequestTimeoutHandler = timeoutPacket;
    init.DeviceExtensionSize = sizeof(DEVX);
    init.PerStreamExtensionSize = sizeof(STRX);
    init.TurnOffSynchronization = UNSYNC;
#ifdef WK_STRM_SECTION11
    init.HwInterrupt = probeInterrupt;
#endif
#ifdef WK_STRM_DMA
    init.HwInterrupt = eduInterrupt;
    init.BusMasterDMA = TRUE;
    init.Dma24BitAddresses = TRUE;
    init.DmaBufferSize = PAGE_SIZE;
#endif
    LOG1("DriverEntry, the class's synchronization %s", UNSYNC ? "off" : "on");
    return StreamClassRegisterAdapter(argument1, argument2, &init);
}
