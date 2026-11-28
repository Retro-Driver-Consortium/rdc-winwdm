/* Record 0053. Included by vxd_gate.c to share caller checks and admission.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define VIDEO_INVALID_DATA 13UL
#define VIDEO_NOT_FOUND 1168UL
#define VIDEO_TIMEOUT 1460UL
#define VIDEO_REVISION 1306UL

static const GUID videoInterface = { STATIC_KSINTERFACESETID_Standard };
static const GUID videoMedium = { STATIC_KSMEDIUMSETID_Standard };
static const GUID videoNone = { STATIC_KSDATAFORMAT_SPECIFIER_NONE };
static const GUID videoInfo = { STATIC_KSDATAFORMAT_SPECIFIER_VIDEOINFO };
static const GUID videoMajor = { STATIC_KSDATAFORMAT_TYPE_VIDEO };
static const GUID videoPinSet = { STATIC_KSPROPSETID_Pin };
static const GUID videoConnection = { STATIC_KSPROPSETID_Connection };
static const char videoPinPrefix[] = "{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";
#define VIDEO_PREFIX_BYTES ((sizeof(videoPinPrefix) - 1) * sizeof(WCHAR))

typedef struct {
    KSSTREAM_HEADER Header;
    KS_FRAME_INFO Info;
} WK_VIDEO_EXTENDED;

typedef union {
    KSSTREAM_HEADER Basic[WK_GATE_VIDEO_MAX_HEADERS];
    WK_VIDEO_EXTENDED Extended[WK_GATE_VIDEO_MAX_HEADERS];
} WK_VIDEO_HEADERS;

/* Preparing belongs to SUBMIT, Worker to dispatch, CancelActive to
 * IoCancelIrp. The driver holds its share until DriverDone. Waiter and
 * Copier protect the frame lifetime separately. Changes to ownership
 * and results are serialized with WkPlatDisable. */
typedef struct {
    WK_SLOT *Pin;
    WK_GATE_TOKEN Owner;
    ULONG Process, Charge, Count, Kind, Fixed, HeaderBytes;
    ULONG Extents[WK_GATE_VIDEO_MAX_HEADERS];
    PVOID Frames[WK_GATE_VIDEO_MAX_HEADERS];
    WK_VIDEO_HEADERS Headers;
    WK_GATE_WAIT_OUT Result;
    ULONG Index, Offset, Error;
    PIRP Irp;
    PDEVICE_OBJECT Top;
    BOOLEAN Preparing, Worker, Published, Sent, DriverDone;
    BOOLEAN Cancelled, CancelPosted, CancelActive, Closed, Released;
    BOOLEAN Waiter, Copier, Woken, WaitExpired;
    ULONG Semaphore;
    KEVENT Ready;
    KTIMER Timeout;
    KDPC WakeDpc;
} WK_VIDEO_READ;

static WK_VIDEO_READ videoReads[WK_GATE_VIDEO_MAX_READS];
static WK_GATE_TOKEN videoBindings[WK_GATE_MAX_HANDLES], videoTokens[WK_GATE_VIDEO_MAX_READS];
static ULONG videoCharge, videoServiceState;

#ifdef WK_HOST_TEST
VOID WkGateVideoForceReadGeneration(ULONG slot, ULONG low, ULONG high)
{
    videoTokens[slot - 1].GenerationLow = low;
    videoTokens[slot - 1].GenerationHigh = high;
}
#endif
static KEVENT videoEvent;

typedef char wkVideoWire[
    sizeof(WK_GATE_VIDEO_INFO) == 36 && sizeof(WK_GATE_TOKEN) == 12 &&
    sizeof(WK_GATE_PIN_IN) == 28 && sizeof(WK_GATE_PROPERTY_IN) == 28 &&
    sizeof(WK_GATE_SAMPLE) == 56 && sizeof(WK_GATE_WAIT_OUT) == 228 ? 1 : -1];
typedef char wkVideoConnectWire[
    sizeof(KSPIN_CONNECT) == 64 && sizeof(KSDATAFORMAT) == 64 &&
    sizeof(KS_DATAFORMAT_VIDEOINFOHEADER) == 152 && sizeof(KS_DATARANGE_VIDEO) == 296 ? 1 : -1];
#ifdef WK_VMM
typedef char wkVideoKernelHeaders[
    sizeof(KSSTREAM_HEADER) == 48 && sizeof(KS_FRAME_INFO) == 64 && sizeof(WK_VIDEO_EXTENDED) == 112 ? 1 : -1];
#endif

static BOOLEAN videoEqual(const VOID *left, const VOID *right, ULONG bytes)
{
    const UCHAR *a = left, *b = right;
    while (bytes--) if (*a++ != *b++) return FALSE;
    return TRUE;
}

static BOOLEAN videoRetired(const WK_GATE_TOKEN *t)
{
    return t->GenerationLow == 0xffffffffU && t->GenerationHigh == 0xffffffffU;
}

static VOID videoNext(WK_GATE_TOKEN *t, ULONG index)
{
    t->Slot = index + 1;
    if (++t->GenerationLow == 0) ++t->GenerationHigh;
}

static WK_SLOT *videoSlot(const WK_GATE_TOKEN *t, ULONG process, ULONG kind)
{
    WK_SLOT *s;
    if (!t->Slot || t->Slot > WK_GATE_MAX_HANDLES) return NULL;
    s = &slots[t->Slot - 1];
    if (s->State != SLOT_BOUND || s->Process != process || !s->VideoKind ||
        (kind && s->VideoKind != kind) || !videoEqual(t, &videoBindings[t->Slot - 1], sizeof(*t))) return NULL;
    return s;
}

static BOOLEAN videoCalling(WK_SLOT *s, const WK_DIOC *p)
{
    return s && s->Device == p->Device;
}

static VOID videoPutSlot(WK_SLOT *s)
{
    ULONG lock = WkPlatDisable();
    if (!--s->VideoRefs && s->State == SLOT_CLOSING) WvKeSetEvent(&closerEvent, 0, FALSE);
    WkPlatRestore(lock);
}

static BOOLEAN videoAccess(ULONG access)
{
    return (access & FILE_READ_DATA) && !(access & ~(FILE_READ_DATA | FILE_WRITE_DATA));
}

/* Windows 2000 DDK, ks.h and ksmedia.h. */
static BOOLEAN videoConnect(const UCHAR *bytes, ULONG count, PULONG fixed)
{
    KSPIN_CONNECT connect;
    KS_DATAFORMAT_VIDEOINFOHEADER format;
    if (count < sizeof(connect) + sizeof(KSDATAFORMAT) || count > sizeof(connect) + sizeof(format)) return FALSE;
    count -= sizeof(connect);
    copy(&connect, bytes, sizeof(connect));
    zero(&format, sizeof(format));
    copy(&format, bytes + sizeof(connect), count);
    if (!videoEqual(&connect.Interface.Set, &videoInterface, sizeof(GUID)) ||
        !videoEqual(&connect.Medium.Set, &videoMedium, sizeof(GUID)) ||
        connect.Interface.Id != KSINTERFACE_STANDARD_STREAMING ||
        connect.Medium.Id != KSMEDIUM_TYPE_ANYINSTANCE ||
        connect.Interface.Flags || connect.Medium.Flags || connect.PinToHandle ||
        connect.Priority.PriorityClass != KSPRIORITY_NORMAL || connect.Priority.PrioritySubClass != 1 ||
        format.DataFormat.FormatSize != count || format.DataFormat.Reserved ||
        (format.DataFormat.Flags & ~KSDATAFORMAT_TEMPORAL_COMPRESSION) || !format.DataFormat.SampleSize ||
        format.DataFormat.SampleSize > WK_GATE_VIDEO_MAX_FRAME) return FALSE;
    *fixed = format.DataFormat.SampleSize;
    /* Base formats can use a class-defined major GUID, as WKSTRM does. */
    if (videoEqual(&format.DataFormat.Specifier, &videoNone, sizeof(GUID)))
        return count == sizeof(KSDATAFORMAT);
    return videoEqual(&format.DataFormat.Specifier, &videoInfo, sizeof(GUID)) &&
        videoEqual(&format.DataFormat.MajorFormat, &videoMajor, sizeof(GUID)) &&
        count == sizeof(format) && format.VideoInfoHeader.bmiHeader.biSize == sizeof(KS_BITMAPINFOHEADER);
}

static BOOLEAN videoPropertyValid(const WK_GATE_PROPERTY_IN *q, ULONG kind, BOOLEAN set)
{
    const KSPROPERTY *prop = (const KSPROPERTY *)(q + 1);
    const KSP_PIN *pin = (const KSP_PIN *)prop;
    const KSMULTIPLE_ITEM *list;
    const KSDATARANGE *range;
    ULONG bytes = q->PropertyBytes;
    if (kind == VIDEO_PIN) {
        if (bytes != sizeof(*prop) || !videoEqual(&prop->Set, &videoConnection, sizeof(GUID))) return FALSE;
        if (set) {
            ULONG state;
            if (prop->Id != KSPROPERTY_CONNECTION_STATE || q->DataBytes != sizeof(KSSTATE)) return FALSE;
            copy(&state, prop + 1, sizeof(state));
            return state <= KSSTATE_RUN;
        }
        return prop->Id == KSPROPERTY_CONNECTION_STATE || prop->Id == KSPROPERTY_CONNECTION_DATAFORMAT ||
            prop->Id == KSPROPERTY_CONNECTION_ALLOCATORFRAMING;
    }
    if (set || !videoEqual(&prop->Set, &videoPinSet, sizeof(GUID))) return FALSE;
    if (prop->Id == KSPROPERTY_PIN_CTYPES) return bytes == sizeof(*prop);
    if (bytes < sizeof(*pin) || pin->Reserved) return FALSE;
    switch (prop->Id) {
    case KSPROPERTY_PIN_DATAFLOW:
    case KSPROPERTY_PIN_COMMUNICATION:
    case KSPROPERTY_PIN_CATEGORY:
    case KSPROPERTY_PIN_CINSTANCES:
    case KSPROPERTY_PIN_DATARANGES:
        return bytes == sizeof(*pin);
    case KSPROPERTY_PIN_DATAINTERSECTION:
        break;
    default:
        return FALSE;
    }
    bytes -= sizeof(*pin);
    if (bytes < sizeof(*list) + sizeof(*range)) return FALSE;
    list = (const KSMULTIPLE_ITEM *)(pin + 1);
    range = (const KSDATARANGE *)(list + 1);
    if (list->Count != 1 || list->Size != bytes || range->FormatSize != bytes - sizeof(*list) ||
        range->Reserved || (range->Flags & ~KSDATAFORMAT_TEMPORAL_COMPRESSION)) return FALSE;
    if (range->FormatSize == sizeof(*range)) return TRUE;
    return range->FormatSize == sizeof(KS_DATARANGE_VIDEO) &&
        videoEqual(&range->Specifier, &videoInfo, sizeof(GUID)) &&
        ((const KS_DATARANGE_VIDEO *)range)->VideoInfoHeader.bmiHeader.biSize == sizeof(KS_BITMAPINFOHEADER);
}

static ULONG videoErrorOf(NTSTATUS status)
{
    switch ((ULONG)status) {
    case 0x00000102UL:                    /* STATUS_TIMEOUT */
    case 0xC00000B5UL: return VIDEO_TIMEOUT;  /* STATUS_IO_TIMEOUT */
    case 0xC00002B6UL:                    /* STATUS_DEVICE_REMOVED */
    case 0xC000009DUL: return 1167;        /* STATUS_DEVICE_NOT_CONNECTED */
    default: return errorOf(status);
    }
}

static ULONG videoMetadata(WK_VIDEO_READ *r, PIRP irp)
{
    ULONG i, error = videoErrorOf(irp->IoStatus.Status);
    if (error) return error;
    if (irp->IoStatus.Status == STATUS_PENDING || irp->IoStatus.Information != r->HeaderBytes)
        return VIDEO_INVALID_DATA;
    for (i = 0; i < r->Count; ++i) {
        KSSTREAM_HEADER *h = r->Kind ? &r->Headers.Extended[i].Header : &r->Headers.Basic[i];
        WK_GATE_SAMPLE *m = &r->Result.Samples[i];
        if (h->Size != r->HeaderBytes / r->Count || h->Data != r->Frames[i] ||
            h->FrameExtent != r->Extents[i] || !h->DataUsed || h->DataUsed > r->Extents[i] ||
            h->DataUsed != r->Fixed) return VIDEO_INVALID_DATA;
        m->DataUsed = h->DataUsed;
        m->TypeSpecificFlags = h->TypeSpecificFlags;
        m->OptionsFlags = h->OptionsFlags;
        copy(m->PresentationTime, &h->PresentationTime.Time, sizeof(m->PresentationTime));
        m->Numerator = h->PresentationTime.Numerator;
        m->Denominator = h->PresentationTime.Denominator;
        copy(m->Duration, &h->Duration, sizeof(m->Duration));
        if (r->Kind) {
            KS_FRAME_INFO *f = &r->Headers.Extended[i].Info;
            if (f->ExtendedHeaderSize != sizeof(*f)) return VIDEO_INVALID_DATA;
            m->FrameFlags = f->dwFrameFlags;
            copy(m->PictureNumber, &f->PictureNumber, sizeof(m->PictureNumber));
            copy(m->DropCount, &f->DropCount, sizeof(m->DropCount));
        }
    }
    r->Result.Count = r->Count;
    return 0;
}

static VOID videoWake(WK_VIDEO_READ *r)
{
    if (r->Waiter && !r->Woken) {
        r->Woken = TRUE;
        WkPlatSemaphoreSignal(r->Semaphore);
    }
}

static VOID NTAPI videoTimer(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    ULONG lock = WkPlatDisable();
    WK_VIDEO_READ *r = context;
    (void)dpc; (void)a; (void)b;
    if (r->Waiter && !r->Woken) {
        r->WaitExpired = TRUE;
        videoWake(r);
    }
    WkPlatRestore(lock);
}

static VOID videoFinished(WK_VIDEO_READ *r, ULONG error)
{
    r->DriverDone = TRUE;
    if (!r->Cancelled) r->Error = error;
    videoWake(r);
    WvKeSetEvent(&videoEvent, 0, FALSE);
}

static NTSTATUS NTAPI videoDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_VIDEO_READ *r = context;
    ULONG lock = WkPlatDisable();
    (void)device;
    videoFinished(r, r->Cancelled ? ERROR_OPERATION_ABORTED_ : videoMetadata(r, irp));
    WkPlatRestore(lock);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID NTAPI videoDispatch(PVOID context)
{
    WK_VIDEO_READ *r = context;
    ULONG lock;
    WvKeWaitForSingleObject(&r->Ready, Executive, KernelMode, FALSE, NULL);
    lock = WkPlatDisable();
    if (!r->Published || r->Cancelled || !alive(r->Pin->File->DeviceObject) || !alive(r->Top)) {
        videoFinished(r, 1167);
    } else {
        r->Sent = TRUE;
        WkPlatRestore(lock);
        /* Once handed off, only the completion routine ends the driver's
         * ownership. A dispatch return alone does not permit reclamation. */
        WvIofCallDriver(r->Top, r->Irp);
        lock = WkPlatDisable();
    }
    r->Worker = FALSE;
    WvKeSetEvent(&videoEvent, 0, FALSE);
    WkPlatRestore(lock);
}

static VOID videoClaimCancel(WK_VIDEO_READ *r)
{
    if (!r->DriverDone && !r->Cancelled) {
        r->Cancelled = TRUE;
        r->Error = ERROR_OPERATION_ABORTED_;
        videoWake(r);
        WvKeSetEvent(&videoEvent, 0, FALSE);
    }
}

static VOID videoClosing(WK_SLOT *s)
{
    ULONG i;
    for (i = 0; i < WK_GATE_VIDEO_MAX_READS; ++i) {
        WK_VIDEO_READ *r = &videoReads[i];
        if (r->Pin != s) continue;
        r->Closed = r->Released = TRUE;
        videoClaimCancel(r);
        videoWake(r);
    }
    WvKeSetEvent(&videoEvent, 0, FALSE);
}

/* This worker is independent of CLEANUP, which may itself need a read's
 * cancellation to finish. No memory is allocated by cancel or close. */
static VOID NTAPI videoService(PVOID context)
{
    (void)context;
    for (;;) {
        ULONG i;
        WvKeWaitForSingleObject(&videoEvent, Executive, KernelMode, FALSE, NULL);
        for (i = 0; i < WK_GATE_VIDEO_MAX_READS; ++i) {
            WK_VIDEO_READ *r = &videoReads[i];
            WK_SLOT *pin;
            ULONG j, lock = WkPlatDisable();
            PIRP irp;
            if (!r->Pin || r->Preparing || r->Worker || r->CancelActive) {
                WkPlatRestore(lock);
                continue;
            }
            if (r->Sent && !r->DriverDone && r->Cancelled && !r->CancelPosted) {
                r->CancelPosted = r->CancelActive = TRUE;
                irp = r->Irp;
                WkPlatRestore(lock);
                WvIoCancelIrp(irp);
                lock = WkPlatDisable();
                r->CancelActive = FALSE;
            }
            if ((!r->Sent || r->DriverDone) && r->Irp) {
                irp = r->Irp;
                r->Irp = NULL;
                WkPlatRestore(lock);
                WvIoFreeIrp(irp);
                zero(&r->Headers, sizeof(r->Headers));
                lock = WkPlatDisable();
            }
            if (!r->Released || r->Irp || r->Waiter || r->Copier) {
                WkPlatRestore(lock);
                continue;
            }
            pin = r->Pin;
            WkPlatRestore(lock);
            if (r->Top) WkObjectDereference(r->Top);
            if (r->Semaphore) WkPlatSemaphoreDestroy(r->Semaphore);
            for (j = 0; j < r->Count; ++j) WkPoolFree(r->Frames[j]);
            lock = WkPlatDisable();
            videoCharge -= r->Charge;
            --inFlight;
            zero(r, sizeof(*r));
            videoPutSlot(pin);
            WkPlatRestore(lock);
        }
    }
}

static ULONG videoEnsureService(VOID)
{
    ULONG lock = WkPlatDisable(), state = videoServiceState;
    if (!state) videoServiceState = CLOSER_MAKING;
    WkPlatRestore(lock);
    if (state == CLOSER_MADE) return 0;
    if (state == CLOSER_MAKING) return ERROR_BUSY_;
    WvKeInitializeEvent(&videoEvent, SynchronizationEvent, FALSE);
    if (!NT_SUCCESS(WkSchedCreateThread(videoService, NULL, NULL))) {
        videoServiceState = CLOSER_NONE;
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    videoServiceState = CLOSER_MADE;
    return 0;
}

/* Lock the count after copying. The count and cursor commit together with
 * the binding live. Bytes in the destination on error are temporary. */
static BOOLEAN videoCountLock(const WK_DIOC *p)
{
    return !p->Returned || WkPlatCallerLock(p->Returned, sizeof(ULONG), TRUE);
}

static VOID videoCountUnlock(const WK_DIOC *p)
{
    if (p->Returned) WkPlatCallerUnlock(p->Returned, sizeof(ULONG));
}

static VOID videoCount(const WK_DIOC *p, ULONG count)
{
    if (p->Returned) copy((PVOID)p->Returned, &count, sizeof(count));
}

static ULONG videoCloseBinding(WK_DIOC *p, WK_SLOT *s)
{
    ULONG lock = WkPlatDisable(), error = 0;
    WK_GATE_TOKEN expected = videoBindings[s - slots];
    WkPlatRestore(lock);
    if (p->InBytes || p->OutBytes || p->Overlapped || !videoCountLock(p))
        return ERROR_INVALID_PARAMETER_;
    lock = WkPlatDisable();
    if (!videoCalling(videoSlot(&expected, p->Process, VIDEO_NONE), p)) error = ERROR_INVALID_HANDLE_;
    else postClose(s);
    videoCount(p, 0);
    WkPlatRestore(lock);
    videoCountUnlock(p);
    return error;
}

/* The reservation precedes caller page locks, which may let a close
 * notification run before the gateway has copied the name or connection. */
static ULONG videoReserveOpen(WK_DIOC *p, ULONG kind, WK_SLOT **result)
{
    ULONG i, error = 0, lock;
    if (!p->Process || !p->Device) return ERROR_INVALID_HANDLE_;
    lock = WkPlatDisable();
    if (slotOf(p)) error = ERROR_ALREADY_ASSIGNED_;
    else if (doubtfulCount >= WK_GATE_MAX_HANDLES || isDoubtful(p)) error = ERROR_NOT_SUPPORTED_;
    else if (inFlight >= WK_GATE_MAX_REQUESTS) error = ERROR_BUSY_;
    else {
        for (i = 0; i < WK_GATE_MAX_HANDLES; ++i)
            if (slots[i].State == SLOT_FREE && !videoRetired(&videoBindings[i])) break;
        if (i == WK_GATE_MAX_HANDLES) error = ERROR_TOO_MANY_OPEN_FILES_;
        else {
            WK_SLOT *s = &slots[i];
            videoNext(&videoBindings[i], i);
            ++inFlight;
            s->State = SLOT_OPENING;
            s->VideoKind = (UCHAR)kind;
            s->Process = p->Process;
            s->Device = p->Device;
            *result = s;
        }
    }
    WkPlatRestore(lock);
    return error;
}

static ULONG videoOpen(WK_DIOC *p, const VOID *input, WK_SLOT **reservation)
{
    WK_SLOT *s = *reservation;
    const WK_GATE_FILTER_IN *q = input;
    const WK_GATE_PIN_IN *relative = input;
    WK_GATE_REQUEST r;
    WK_SLOT *parent = NULL;
    BOOLEAN pin = s->VideoKind == VIDEO_PIN;
    WK_GATE_TOKEN *binding = &videoBindings[s - slots];
    UNICODE_STRING name;
    WCHAR path[(VIDEO_PREFIX_BYTES + sizeof(KSPIN_CONNECT) + sizeof(KS_DATAFORMAT_VIDEOINFOHEADER)) / sizeof(WCHAR)];
    ULONG access, i, error, lock, fixed = 0;
    BOOLEAN countLocked = FALSE;
    zero(&r, sizeof(r));
    if (p->OutBytes < sizeof(WK_GATE_TOKEN)) return ERROR_INSUFFICIENT_BUFFER_;
    if (pin) {
        if (p->InBytes < sizeof(*relative) || relative->ConnectBytes != p->InBytes - sizeof(*relative) ||
            !videoConnect((const UCHAR *)(relative + 1), relative->ConnectBytes, &fixed)) return ERROR_INVALID_PARAMETER_;
        access = relative->Access;
        for (i = 0; i < sizeof(videoPinPrefix) - 1; ++i) path[i] = (WCHAR)videoPinPrefix[i];
        copy((PUCHAR)path + VIDEO_PREFIX_BYTES, relative + 1, relative->ConnectBytes);
        name.Buffer = path;
        name.Length = name.MaximumLength = (USHORT)(VIDEO_PREFIX_BYTES + relative->ConnectBytes);
        r.RelativeName = &name;
        r.Kind = REQUEST_VIDEO_PIN;
    } else {
        if (p->InBytes < sizeof(*q) || q->NameBytes != p->InBytes - sizeof(*q) || q->NameBytes < 2 ||
            q->NameBytes > WK_GATE_NAME_CHARS) return ERROR_INVALID_PARAMETER_;
        r.Name = (PCHAR)(q + 1);
        if (r.Name[q->NameBytes - 1] || !nameValid(r.Name, q->NameBytes - 1)) return ERROR_INVALID_PARAMETER_;
        access = q->Access;
        r.Kind = REQUEST_VIDEO_FILTER;
    }
    if (!videoAccess(access)) return ERROR_INVALID_PARAMETER_;
    if ((error = ensureCloser()) != 0 || (error = videoEnsureService()) != 0) return error;

    lock = WkPlatDisable();
    if (pin) parent = videoSlot(&relative->Filter, p->Process, VIDEO_FILTER);
    if (s->Dropped || (pin && !parent)) error = ERROR_INVALID_HANDLE_;
    else if (parent && (access & ~parent->Granted)) error = ERROR_ACCESS_DENIED_;
    else if (parent) {
        r.Parent = parent->File;
        ++parent->VideoRefs;
        WkObjectReference(r.Parent);
    }
    WkPlatRestore(lock);
    if (error) return error;

    r.Access = access;
    r.Slot = s;
    error = run(&r);
    if (!error) error = videoErrorOf(r.Status);
    if (parent) {
        WkObjectDereference(r.Parent);
        videoPutSlot(parent);
    }
    if (!error) {
        if (!s->Dropped && store(p->Out, binding, sizeof(*binding)))
            countLocked = videoCountLock(p);
        if (!countLocked) error = ERROR_INVALID_PARAMETER_;
    }
    lock = WkPlatDisable();
    if (s->Dropped) error = ERROR_INVALID_HANDLE_;
    if (r.File) {
        *reservation = NULL;   /* the binding or closer now owns the slot */
        --inFlight;
        s->File = r.File;
        s->Granted = access;
        s->FixedFrame = fixed;
        if (error) postClose(s);
        else {
            s->State = SLOT_BOUND;
            videoCount(p, sizeof(WK_GATE_TOKEN));
        }
    }
    WkPlatRestore(lock);
    if (countLocked) videoCountUnlock(p);
    return error;
}

static ULONG videoProperty(WK_DIOC *p, const WK_GATE_PROPERTY_IN *q)
{
    WK_GATE_REQUEST r;
    const KSPROPERTY *prop = (const KSPROPERTY *)(q + 1);
    ULONG error, lock, count = 0, moved = 0, tail;
    BOOLEAN set, countLocked = FALSE;
    WK_SLOT *s;
    if (p->InBytes < sizeof(*q) || q->PropertyBytes < sizeof(*prop) ||
        q->PropertyBytes > p->InBytes - sizeof(*q) || q->DataBytes > WK_GATE_MAX_BUFFER)
        return ERROR_INVALID_PARAMETER_;
    tail = p->InBytes - sizeof(*q) - q->PropertyBytes;
    set = prop->Flags == KSPROPERTY_TYPE_SET;
    if (set ? (tail != q->DataBytes || p->OutBytes) :
             (prop->Flags != KSPROPERTY_TYPE_GET || tail || p->OutBytes != q->DataBytes))
        return ERROR_INVALID_PARAMETER_;

    lock = WkPlatDisable();
    s = videoSlot(&q->Binding, p->Process, VIDEO_NONE);
    if (!videoCalling(s, p)) error = ERROR_INVALID_HANDLE_;
    else if (!videoPropertyValid(q, s->VideoKind, set)) error = ERROR_INVALID_PARAMETER_;
    else if (set && !(s->Granted & FILE_WRITE_DATA)) error = ERROR_ACCESS_DENIED_;
    else if (!reserveRequest()) error = ERROR_BUSY_;
    else {
        ++s->VideoRefs;
        error = 0;
    }
    WkPlatRestore(lock);
    if (error) return error;

    zero(&r, sizeof(r));
    r.Kind = REQUEST_CONTROL;
    r.PrivateProperty = TRUE;
    r.File = s->File;
    r.Code = IOCTL_KS_PROPERTY;
    r.System = (PVOID)prop;
    r.InputBytes = q->PropertyBytes;
    r.OutputBytes = q->DataBytes;
    if (q->DataBytes) {
        r.Output = WkPoolAllocate(q->DataBytes);
        if (!r.Output) error = ERROR_NOT_ENOUGH_MEMORY_;
        else if (set) copy(r.Output, (const UCHAR *)prop + q->PropertyBytes, q->DataBytes);
        else zero(r.Output, q->DataBytes);
    }
    if (!error) {
        WkObjectReference(r.File);
        error = run(&r);
        if (error) WkObjectDereference(r.File);
        else {
            error = videoErrorOf(r.Status);
            if (!set && r.Information <= 0xffffffffUL) {
                if (r.Information > q->DataBytes && (!error || error == ERROR_MORE_DATA_ ||
                    error == ERROR_INSUFFICIENT_BUFFER_)) {
                    count = (ULONG)r.Information;
                    error = ERROR_MORE_DATA_;
                } else if (!error) count = moved = (ULONG)r.Information;
                else if (error == ERROR_MORE_DATA_) error = VIDEO_INVALID_DATA;
            } else if (!set && !error) error = VIDEO_INVALID_DATA;
        }
    }
    if (!error || error == ERROR_MORE_DATA_) {
        if (s->State == SLOT_BOUND && store(p->Out, r.Output, moved)) countLocked = videoCountLock(p);
        if (!countLocked) error = ERROR_INVALID_PARAMETER_;
        lock = WkPlatDisable();
        if (s->State != SLOT_BOUND) error = ERROR_OPERATION_ABORTED_;
        else if (countLocked) videoCount(p, count);
        WkPlatRestore(lock);
        if (countLocked) videoCountUnlock(p);
    }
    WkPoolFree(r.Output);
    videoPutSlot(s);
    releaseRequest();
    return error;
}

static ULONG videoPrepareRead(WK_VIDEO_READ *r)
{
    ULONG i, stride = r->Kind ? sizeof(WK_VIDEO_EXTENDED) : sizeof(KSSTREAM_HEADER);
    PIO_STACK_LOCATION next;
    PDEVICE_OBJECT device = r->Pin->File->DeviceObject;
    if (!alive(device)) return 1167;
    r->Top = WvIoGetAttachedDevice(device);
    WkObjectReference(r->Top);
    if (!r->Top->DriverObject || !r->Top->StackSize) return ERROR_INVALID_FUNCTION_;
    r->Irp = WvIoAllocateIrp(r->Top->StackSize, FALSE);
    r->Semaphore = WkPlatSemaphoreCreate();
    if (!r->Irp || !r->Semaphore) return ERROR_NOT_ENOUGH_MEMORY_;
    for (i = 0; i < r->Count; ++i) {
        KSSTREAM_HEADER *h = r->Kind ? &r->Headers.Extended[i].Header : &r->Headers.Basic[i];
        r->Frames[i] = WkPoolAllocate(r->Extents[i]);
        if (!r->Frames[i]) return ERROR_NOT_ENOUGH_MEMORY_;
        zero(r->Frames[i], r->Extents[i]);
        h->Size = stride;
        h->Data = r->Frames[i];
        h->FrameExtent = r->Extents[i];
        h->PresentationTime.Numerator = h->PresentationTime.Denominator = 1;
        if (r->Kind) r->Headers.Extended[i].Info.ExtendedHeaderSize = sizeof(KS_FRAME_INFO);
    }
    r->HeaderBytes = stride * r->Count;
    r->Irp->RequestorMode = KernelMode;
    r->Irp->Tail.Overlay.OriginalFileObject = r->Pin->File;
    r->Irp->UserBuffer = &r->Headers;
    next = IoGetNextIrpStackLocation(r->Irp);
    next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    next->FileObject = r->Pin->File;
    next->Parameters.DeviceIoControl.IoControlCode = IOCTL_KS_READ_STREAM;
    next->Parameters.DeviceIoControl.OutputBufferLength = r->HeaderBytes;
    next->CompletionRoutine = videoDone;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    next->Context = r;
    WvKeInitializeEvent(&r->Ready, NotificationEvent, FALSE);
    WvKeInitializeTimer(&r->Timeout);
    WvKeInitializeDpc(&r->WakeDpc, videoTimer, r);
    return 0;
}

static ULONG videoSubmit(WK_DIOC *p, const WK_GATE_SUBMIT_IN *q)
{
    const WK_GATE_U32 *sizes = (const WK_GATE_U32 *)(q + 1);
    WK_VIDEO_READ *r;
    WK_SLOT *s;
    ULONG i, j, error, lock, charge = 0;
    BOOLEAN countLocked = FALSE;
    if (p->InBytes < sizeof(*q) || q->HeaderKind > 1 || !q->Count || q->Count > WK_GATE_VIDEO_MAX_HEADERS ||
        p->InBytes - sizeof(*q) != q->Count * sizeof(*sizes)) return ERROR_INVALID_PARAMETER_;
    if (p->OutBytes < sizeof(WK_GATE_TOKEN)) return ERROR_INSUFFICIENT_BUFFER_;
    for (j = 0; j < q->Count; ++j) {
        if (!sizes[j] || sizes[j] > WK_GATE_VIDEO_MAX_FRAME ||
            sizes[j] > WK_GATE_VIDEO_MAX_REQUEST - charge) return ERROR_INVALID_PARAMETER_;
        charge += sizes[j];
    }
    lock = WkPlatDisable();
    s = videoSlot(&q->Pin, p->Process, VIDEO_PIN);
    if (!videoCalling(s, p)) error = ERROR_INVALID_HANDLE_;
    else if (charge > WK_GATE_VIDEO_MAX_LIVE - videoCharge || inFlight >= WK_GATE_MAX_REQUESTS) error = ERROR_BUSY_;
    else {
        for (i = 0; i < WK_GATE_VIDEO_MAX_READS; ++i)
            if (!videoReads[i].Pin && !videoRetired(&videoTokens[i])) break;
        error = i == WK_GATE_VIDEO_MAX_READS ? ERROR_BUSY_ : 0;
    }
    if (error) {
        WkPlatRestore(lock);
        return error;
    }
    r = &videoReads[i];
    r->Pin = s;
    r->Owner = q->Pin;
    r->Process = p->Process;
    r->Fixed = s->FixedFrame;
    r->Count = q->Count;
    r->Kind = q->HeaderKind;
    r->Charge = charge;
    r->Preparing = TRUE;
    copy(r->Extents, sizes, q->Count * sizeof(*sizes));
    videoNext(&videoTokens[i], i);
    ++s->VideoRefs;
    ++inFlight;
    videoCharge += charge;
    WkPlatRestore(lock);

    error = videoPrepareRead(r);
    if (!error) {
        r->Worker = TRUE;
        if (!NT_SUCCESS(WkSchedCreateThread(videoDispatch, r, NULL))) {
            r->Worker = FALSE;
            error = ERROR_NOT_ENOUGH_MEMORY_;
        }
    }
    if (!error) {
        if (!r->Closed && store(p->Out, &videoTokens[i], sizeof(WK_GATE_TOKEN)))
            countLocked = videoCountLock(p);
        if (!countLocked) error = ERROR_INVALID_PARAMETER_;
    }
    lock = WkPlatDisable();
    if (r->Closed) error = ERROR_INVALID_HANDLE_;
    if (error) r->Released = TRUE;
    else {
        videoCount(p, sizeof(WK_GATE_TOKEN));
        r->Published = TRUE;
    }
    r->Preparing = FALSE;
    if (r->Worker) WvKeSetEvent(&r->Ready, 0, FALSE);
    WvKeSetEvent(&videoEvent, 0, FALSE);
    WkPlatRestore(lock);
    if (countLocked) videoCountUnlock(p);
    return error;
}

static WK_VIDEO_READ *videoRead(WK_DIOC *p, const WK_GATE_READ_IN *q)
{
    WK_SLOT *s = videoSlot(&q->Pin, p->Process, VIDEO_PIN);
    WK_VIDEO_READ *r;
    if (!videoCalling(s, p) || !q->Read.Slot || q->Read.Slot > WK_GATE_VIDEO_MAX_READS) return NULL;
    r = &videoReads[q->Read.Slot - 1];
    if (r->Pin != s || !r->Published || r->Released || r->Process != p->Process ||
        !videoEqual(&r->Owner, &q->Pin, sizeof(q->Pin)) ||
        !videoEqual(&videoTokens[q->Read.Slot - 1], &q->Read, sizeof(q->Read))) return NULL;
    return r;
}

static ULONG videoWait(WK_DIOC *p, const WK_GATE_WAIT_IN *q)
{
    ULONG error, bytes, lock = WkPlatDisable();
    BOOLEAN sleep = FALSE, countLocked = FALSE;
    WK_VIDEO_READ *r = videoRead(p, &q->Request);
    if (!r) error = ERROR_INVALID_HANDLE_;
    else if (r->Waiter) error = ERROR_BUSY_;
    else if (q->WaitMs > WK_GATE_VIDEO_MAX_WAIT) error = ERROR_INVALID_PARAMETER_;
    else {
        bytes = sizeof(WK_GATE_U32) + r->Count * sizeof(WK_GATE_SAMPLE);
        error = p->OutBytes < bytes ? ERROR_INSUFFICIENT_BUFFER_ : 0;
    }
    if (error) {
        WkPlatRestore(lock);
        return error;
    }
    r->Waiter = TRUE;
    r->Woken = TRUE;
    r->WaitExpired = FALSE;
    if (!r->DriverDone && !r->Cancelled && q->WaitMs) {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)q->WaitMs * 10000;
        r->Woken = FALSE;
        WvKeSetTimer(&r->Timeout, due, &r->WakeDpc);
        sleep = TRUE;
    }
    WkPlatRestore(lock);
#if defined(WK_KIT_LOAD) && defined(WK_GATE_VIDEO_TEST)
    if (sleep && q->WaitMs == WK_GATE_VIDEO_MAX_WAIT)
        WkPlatDebug("WINWDM video gateway: long WAIT blocked\r\n");
#endif
    if (sleep) WkPlatSemaphoreWait(r->Semaphore);
    lock = WkPlatDisable();
    if (sleep) {
        WvKeCancelTimer(&r->Timeout);
        WvKeRemoveQueueDpc(&r->WakeDpc);
    }
    if (r->Released) error = ERROR_OPERATION_ABORTED_;
    else if (r->WaitExpired) error = VIDEO_TIMEOUT;
    else if (r->Cancelled || r->DriverDone) error = r->Error;
    else error = VIDEO_TIMEOUT;
    WkPlatRestore(lock);

    if (!error) {
        if (store(p->Out, &r->Result, bytes)) countLocked = videoCountLock(p);
        if (!countLocked) error = ERROR_INVALID_PARAMETER_;
    }
    lock = WkPlatDisable();
    if (r->Released) error = ERROR_OPERATION_ABORTED_;
    if (!error) videoCount(p, bytes);
    WkPlatRestore(lock);
    if (countLocked) videoCountUnlock(p);
    lock = WkPlatDisable();
    r->Waiter = FALSE;
    if (r->Released) WvKeSetEvent(&videoEvent, 0, FALSE);
    WkPlatRestore(lock);
#if defined(WK_KIT_LOAD) && defined(WK_GATE_VIDEO_TEST)
    if (sleep && q->WaitMs == WK_GATE_VIDEO_MAX_WAIT) {
        if (error == ERROR_OPERATION_ABORTED_)
            WkPlatDebug("WINWDM video gateway: long WAIT returned 995 and released its reference\r\n");
        else if (error == VIDEO_TIMEOUT)
            WkPlatDebug("WINWDM video gateway: long WAIT returned 1460 and released its reference\r\n");
        else if (error == 1167)
            WkPlatDebug("WINWDM video gateway: long WAIT returned 1167 and released its reference\r\n");
        else WkPlatDebug("WINWDM video gateway: long WAIT returned another result and released its reference\r\n");
    }
#endif
    return error;
}

static ULONG videoDrain(WK_DIOC *p, const WK_GATE_DRAIN_IN *q)
{
    ULONG error, lock = WkPlatDisable();
    BOOLEAN countLocked = FALSE;
    WK_VIDEO_READ *r = videoRead(p, &q->Request);
    if (!r) error = ERROR_INVALID_HANDLE_;
    else if (r->Copier || (!r->DriverDone && !r->Cancelled)) error = ERROR_BUSY_;
    else if (r->Error) error = r->Error;
    else if (r->Index >= r->Count || q->HeaderIndex != r->Index || q->Offset != r->Offset ||
        !q->Length || q->Length > WK_GATE_MAX_BUFFER || p->OutBytes != q->Length ||
        q->Length > r->Result.Samples[r->Index].DataUsed - r->Offset) error = ERROR_INVALID_PARAMETER_;
    else {
        r->Copier = TRUE;
        error = 0;
    }
    WkPlatRestore(lock);
    if (error) return error;

    if (store(p->Out, (PUCHAR)r->Frames[q->HeaderIndex] + q->Offset, q->Length)) countLocked = videoCountLock(p);
    if (!countLocked) error = ERROR_INVALID_PARAMETER_;
    lock = WkPlatDisable();
    if (r->Released) error = ERROR_OPERATION_ABORTED_;
    if (!error) {
        videoCount(p, q->Length);
        r->Offset += q->Length;
        if (r->Offset == r->Result.Samples[r->Index].DataUsed) {
            ++r->Index;
            r->Offset = 0;
        }
    }
    WkPlatRestore(lock);
    if (countLocked) videoCountUnlock(p);
    lock = WkPlatDisable();
    r->Copier = FALSE;
    if (r->Released) WvKeSetEvent(&videoEvent, 0, FALSE);
    WkPlatRestore(lock);
    return error;
}

static ULONG videoEnd(WK_DIOC *p, const WK_GATE_READ_IN *q, ULONG disposition)
{
    ULONG lock = WkPlatDisable(), error = 0;
    WK_VIDEO_READ *r = videoRead(p, q);
    if (!r) error = ERROR_INVALID_HANDLE_;
    else if (disposition == 2) {
        if (r->Cancelled) error = 0;
        else if (r->DriverDone) error = VIDEO_NOT_FOUND;
        else videoClaimCancel(r);
    } else if (disposition && (!r->DriverDone || r->Error || r->Index != r->Count))
        error = ERROR_INVALID_PARAMETER_;
    else {
        videoClaimCancel(r);
        r->Released = TRUE;
        videoWake(r);
        WvKeSetEvent(&videoEvent, 0, FALSE);
    }
    WkPlatRestore(lock);
    return error;
}

/* Record 0053 requires live aliasing and blocked-exit readings before
 * the release image can advertise video. The test image obtains them. */
static BOOLEAN videoEnabled(VOID)
{
#ifdef WK_GATE_VIDEO_TEST
    return TRUE;
#else
    return FALSE;
#endif
}

static ULONG videoInput(WK_DIOC *p, WK_SLOT **opening)
{
    union {
        WK_GATE_DRAIN_IN Drain;
        WK_GATE_WAIT_IN Wait;
        WK_GATE_RELEASE_IN Release;
        WK_GATE_SUBMIT_IN Submit;
        WK_GATE_VIDEO_HEADER Header;
    } fixed;
    WK_GATE_VIDEO_HEADER *q = &fixed.Header;
    union {
        ULONGLONG Align;
        UCHAR Bytes[4 + sizeof(WK_GATE_PROPERTY_IN) + sizeof(KSP_PIN) +
            sizeof(KSMULTIPLE_ITEM) + sizeof(KS_DATARANGE_VIDEO)];
    } large;
    ULONG error = ERROR_INVALID_PARAMETER_;
    if (!storeCount(p, 0) || p->OutBytes > WK_GATE_MAX_BUFFER || !writable(p->Out, p->OutBytes))
        return ERROR_INVALID_PARAMETER_;
    if (p->Code == WK_GATE_VIDEO_VERSION) {
        static const WK_GATE_VIDEO_INFO info = {WK_GATE_VIDEO_LEVEL, WK_GATE_VIDEO_CAPTURE, WK_GATE_MAX_BUFFER,
            WK_GATE_VIDEO_MAX_HEADERS, WK_GATE_VIDEO_MAX_FRAME, WK_GATE_VIDEO_MAX_REQUEST, WK_GATE_VIDEO_MAX_LIVE,
            WK_GATE_VIDEO_MAX_READS, WK_GATE_VIDEO_MAX_WAIT};
        if (p->InBytes) return ERROR_INVALID_PARAMETER_;
        if (p->OutBytes < sizeof(info)) return ERROR_INSUFFICIENT_BUFFER_;
        return store(p->Out, &info, sizeof(info)) && storeCount(p, sizeof(info)) ? 0 : ERROR_INVALID_PARAMETER_;
    }
    if (!p->Process || !p->Device) return ERROR_INVALID_HANDLE_;
    if (p->InBytes < sizeof(*q)) return ERROR_INVALID_PARAMETER_;
    switch (p->Code) {
    case WK_GATE_VIDEO_OPEN_FILTER:
        if (p->InBytes > sizeof(WK_GATE_FILTER_IN) + WK_GATE_NAME_CHARS) return ERROR_INVALID_PARAMETER_;
        break;
    case WK_GATE_VIDEO_OPEN_PIN:
        if (p->InBytes > sizeof(WK_GATE_PIN_IN) + sizeof(KSPIN_CONNECT) + sizeof(KS_DATAFORMAT_VIDEOINFOHEADER))
            return ERROR_INVALID_PARAMETER_;
        break;
    case WK_GATE_VIDEO_PROPERTY:
        if (p->InBytes > sizeof(large.Bytes) - 4) return ERROR_INVALID_PARAMETER_;
        break;
    default:
        if (p->InBytes > sizeof(fixed)) return ERROR_INVALID_PARAMETER_;
        break;
    }
    if (p->Code <= WK_GATE_VIDEO_PROPERTY)
        q = (WK_GATE_VIDEO_HEADER *)(large.Bytes + 4); /* align the property tail */
    if (fetch(q, p->In, p->InBytes)) {
        if (q->Version != WK_GATE_VIDEO_LEVEL) error = VIDEO_REVISION;
        else if (q->Bytes == p->InBytes) {
            switch (p->Code) {
            case WK_GATE_VIDEO_OPEN_FILTER:
            case WK_GATE_VIDEO_OPEN_PIN: error = videoOpen(p, q, opening); break;
            case WK_GATE_VIDEO_PROPERTY: error = videoProperty(p, (const WK_GATE_PROPERTY_IN *)q); break;
            case WK_GATE_VIDEO_SUBMIT: error = videoSubmit(p, &fixed.Submit); break;
            case WK_GATE_VIDEO_WAIT:
                if (p->InBytes == sizeof(fixed.Wait)) error = videoWait(p, &fixed.Wait);
                break;
            case WK_GATE_VIDEO_DRAIN:
                if (p->InBytes == sizeof(fixed.Drain)) error = videoDrain(p, &fixed.Drain);
                break;
            case WK_GATE_VIDEO_CANCEL:
                if (p->InBytes == sizeof(WK_GATE_READ_IN) && !p->OutBytes)
                    error = videoEnd(p, (const WK_GATE_READ_IN *)q, 2);
                break;
            case WK_GATE_VIDEO_RELEASE:
                if (p->InBytes == sizeof(fixed.Release) && !p->OutBytes && fixed.Release.Disposition <= 1)
                    error = videoEnd(p, &fixed.Release.Request, fixed.Release.Disposition);
                break;
            }
        }
    }
    return error;
}

static ULONG videoControl(WK_DIOC *p)
{
    WK_SLOT *opening = NULL;
    ULONG error, lock;
    if (!videoEnabled() || p->Overlapped) {
        storeCount(p, 0);
        return ERROR_NOT_SUPPORTED_;
    }
    if (!mayBlock()) return ERROR_BUSY_;
    if (p->Code == WK_GATE_VIDEO_OPEN_FILTER || p->Code == WK_GATE_VIDEO_OPEN_PIN) {
        error = videoReserveOpen(p, p->Code == WK_GATE_VIDEO_OPEN_PIN ? VIDEO_PIN : VIDEO_FILTER, &opening);
        if (error) {
            storeCount(p, 0);
            return error;
        }
    }
    error = videoInput(p, &opening);
    if (opening) {
        lock = WkPlatDisable();
        if (opening->State == SLOT_OPENING) {
            if (opening->Dropped) error = ERROR_INVALID_HANDLE_;
            zero(opening, sizeof(*opening));
        }
        --inFlight;
        WkPlatRestore(lock);
    }
    return error;
}
