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

#ifdef WK_STRM_UNSYNC
#define NAME "WKSTRMU"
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
    ULONG DataFaults;                   /* the MDL's address not the header's Data */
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
static KSPROPERTY_SET streamProps[] = {
    {&heldSet, 1, heldItem, 0, NULL}
};
static const GUID wildcard = { STATIC_GUID_NULL };
static KSTOPOLOGY topology = { 1, categories, 0, NULL, 0, NULL, NULL, 0 };

typedef struct {
    HW_STREAM_HEADER Header;
    HW_STREAM_INFORMATION Info;         /* HW_STREAM_DESCRIPTOR's first entry */
} DESCRIPTOR;

static BOOLEAN sameGuid(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

/* A caller's GUID matches ours, or is the wildcard. */
static BOOLEAN matches(const GUID *theirs, const GUID *ours) { return sameGuid(theirs, ours) || sameGuid(theirs, &wildcard); }

static BOOLEAN ourFormat(const KSDATAFORMAT *f)
{
    return f && f->FormatSize >= sizeof(KSDATAFORMAT) && sameGuid(&f->MajorFormat, &range.MajorFormat) &&
           sameGuid(&f->SubFormat, &range.SubFormat) && sameGuid(&f->Specifier, &range.Specifier);
}

/* The check of a routine the class calls under its synchronization: alone,
 * at DISPATCH_LEVEL. Without it nothing is checked. */
static VOID enter(DEVX *x)
{
    if (UNSYNC) return;
    if (InterlockedIncrement(&x->InRoutine) != 1) { ++x->Overlaps; LOG("FAIL two routines at once"); }
    if (KeGetCurrentIrql() != DISPATCH_LEVEL) { ++x->IrqlFaults; LOG1("FAIL a routine at IRQL %u", KeGetCurrentIrql()); }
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

/* ------------------------------------------------------------- the device's timer */

static VOID STREAMAPI tick(PVOID context)
{
    DEVX *x = context;
    PHW_STREAM_REQUEST_BLOCK srb = NULL;
    BOOLEAN again;
    KIRQL old;
    enter(x);
    KeAcquireSpinLock(&x->Lock, &old);
    again = x->TimerOn;
    if (again) {
        ULONG ticks = ++x->Ticks;
        PHW_STREAM_OBJECT stream = x->Stream;
        if (stream) {
            STRX *s = stream->HwStreamExtension;
            if (s->State == KSSTATE_RUN && s->Count) {
                ULONG i;
                srb = s->Held[0];
                for (i = 1; i < s->Count; ++i) s->Held[i - 1] = s->Held[i];
                --s->Count;
                srb->Status = fill(x, s, srb);
            }
        }
        if (ticks % 30 == 1) LOG2("tick %lu, %lu frames", ticks, x->Frames);
    }
    KeReleaseSpinLock(&x->Lock, old);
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
    x->TimerOn = TRUE;
    StreamClassScheduleTimer(NULL, x, TICK_US, tick, x);
    srb->Status = STATUS_SUCCESS;
    LOG("SRB_INITIALIZE_DEVICE completed");
    leave(x);
    StreamClassCompleteRequestAndMarkQueueReady(srb);
}

/* Not synchronized with anything: neither entered nor checked. */
static VOID STREAMAPI initLow(PVOID context)
{
    LOG1("Low routine at IRQL %u", KeGetCurrentIrql());
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) LOG("FAIL the Low routine is not at PASSIVE_LEVEL");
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
    d->Info.NumStreamPropArrayEntries = 1;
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
    stream->Dma = FALSE;
    stream->Pio = TRUE;
    stream->StreamHeaderMediaSpecific = 0;
    KeAcquireSpinLock(&x->Lock, &old);
    if (x->Stream) status = STATUS_TOO_MANY_NODES;
    else x->Stream = stream;
    KeReleaseSpinLock(&x->Lock, old);
    return status;
}

static NTSTATUS closeStream(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb)
{
    STRX *s = srb->StreamObject->HwStreamExtension;
    KIRQL old;
    KeAcquireSpinLock(&x->Lock, &old);
    if (x->Stream == srb->StreamObject) x->Stream = NULL;
    KeReleaseSpinLock(&x->Lock, old);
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
    KeAcquireSpinLock(&x->Lock, &old);
    if (x->Stream) {
        STRX *s = x->Stream->HwStreamExtension;
        count = s->Count;
        for (i = 0; i < count; ++i) reads[i] = s->Held[i];
        s->Count = 0;
        s->State = KSSTATE_STOP;
    }
    KeReleaseSpinLock(&x->Lock, old);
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
    if (srb->Command == SRB_INITIALIZE_DEVICE) KeInitializeSpinLock(&x->Lock);
    enter(x);
    LOG1("device SRB %lu", (ULONG)srb->Command);
    switch (srb->Command) {
    case SRB_INITIALIZE_DEVICE:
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
    case SRB_CHANGE_POWER_STATE: status = STATUS_SUCCESS; break;
    case SRB_SURPRISE_REMOVAL: surprise(x); status = STATUS_SUCCESS; break;
    case SRB_UNINITIALIZE_DEVICE:
        KeAcquireSpinLock(&x->Lock, &old);
        x->TimerOn = FALSE;
        KeReleaseSpinLock(&x->Lock, old);
        StreamClassScheduleTimer(NULL, x, 0, NULL, NULL);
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
    KeAcquireSpinLock(&x->Lock, &old);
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
    KeReleaseSpinLock(&x->Lock, old);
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
        KeAcquireSpinLock(&x->Lock, &old);
        s->State = srb->CommandData.StreamState;
        if (s->State == KSSTATE_STOP) {
            for (i = 0; i < s->Count; ++i) back[i] = s->Held[i];
            count = s->Count;
            s->Count = 0;
        }
        KeReleaseSpinLock(&x->Lock, old);
        LOG2("state %lu, %lu reads given back", (ULONG)srb->CommandData.StreamState, count);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_GET_STREAM_STATE:
        srb->CommandData.StreamState = s->State;
        srb->ActualBytesTransferred = sizeof(KSSTATE);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_GET_STREAM_PROPERTY:
        KeAcquireSpinLock(&x->Lock, &old);
        *(PULONG)srb->CommandData.PropertyInfo->PropertyInfo = s->Count;
        KeReleaseSpinLock(&x->Lock, old);
        srb->ActualBytesTransferred = sizeof(ULONG);
        srb->Status = STATUS_SUCCESS;
        break;
    case SRB_SET_DATA_FORMAT:
    case SRB_PROPOSE_DATA_FORMAT:
        srb->Status = ourFormat(srb->CommandData.OpenFormat) ? STATUS_SUCCESS : STATUS_NO_MATCH;
        break;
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
    KeAcquireSpinLock(&x->Lock, &old);
    for (i = 0; i < s->Count; ++i)
        if (s->Held[i] == srb) {
            found = TRUE;
            for (++i; i < s->Count; ++i) s->Held[i - 1] = s->Held[i];
            --s->Count;
            break;
        }
    KeReleaseSpinLock(&x->Lock, old);
    return found;
}

static VOID giveBack(DEVX *x, PHW_STREAM_REQUEST_BLOCK srb, NTSTATUS status, const char *why)
{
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
    LOG1("DriverEntry, the class's synchronization %s", UNSYNC ? "off" : "on");
    return StreamClassRegisterAdapter(argument1, argument2, &init);
}
