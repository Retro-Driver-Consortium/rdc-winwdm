/* Exercise the VMM audio client with a fake KS filter and IRP transport.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WK_AUDIO_HOST_TEST
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#include "../kernel/vxd_audio.c"

#define ENTRY_SOURCE "kernel/vxd.asm"  /* read from src, where the tests run */

typedef struct {
    IRP Irp;
    IO_STACK_LOCATION Stack[1];
    BOOLEAN Submitted, Completed, Cancelled;
} TEST_IRP;

typedef struct {
    WK_AUDIO_REQUEST Request;
    UCHAR Data[32];
} TRANSFER;

static DEVICE_OBJECT device;
static FILE_OBJECT file;
static unsigned allocations, irps, freed, cancellations, waits, waitForCalls, signalled;
static unsigned intersections, states;
static BOOLEAN dropsPin, dropsAtRanges, pinListed;
static BOOLEAN badRanges, badReply, noIntersection, defer, inventory, removedIntersection, echoIntersection;
static ULONG inventoryPins;
static ATTEMPT tries;                 /* the outcome of the candidates of one request */
static BOOLEAN countsAnswer;
static BOOLEAN dropsAtOpen;             /* the MEDIA child drops the pin as its filter opens */
static unsigned dropsAfter;            /* or at this intersection from now, when not 0 */
static unsigned countsAsked;
static KSPIN_CINSTANCES counts;
static ULONG lowestRate, highestRate; /* the pin's range, 44,100 Hz alone when 0 */
static NTSTATUS intersectionStatus;
static ULONG descriptorHigh;
static unsigned locks, unlocks;
static BOOLEAN lockSucceeds, expectWrite;
static ULONG descriptorChange;

static BOOLEAN noEntry;                /* no memory for an entry of levelList */
PVOID WkPoolAllocate(SIZE_T bytes)
{
    if (noEntry && bytes == sizeof(LEVELS) + sizeof("PCI\\VEN_8086&DEV_2668\\00|Wave|0")) return NULL;
    ++allocations;
    return calloc(1, bytes);
}

VOID WkPoolFree(PVOID p) { --allocations; free(p); }
PDEVICE_OBJECT NTAPI WvIoGetAttachedDevice(PDEVICE_OBJECT p) { return p; }

PIRP NTAPI WvIoAllocateIrp(CCHAR count, BOOLEAN charge)
{
    TEST_IRP *p = calloc(1, sizeof(*p));
    assert(count == 1 && !charge && p);
    ++irps;
    p->Irp.Tail.Overlay.CurrentStackLocation = p->Stack + 1;
    return &p->Irp;
}

VOID NTAPI WvIoFreeIrp(PIRP irp)
{
    TEST_IRP *p = (TEST_IRP *)irp;
    assert(!p->Submitted || p->Completed);
    --irps;
    if (p->Submitted) ++freed;
    free(p);
}

NTSTATUS WkIoSendAndWait(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    const KSP_PIN *pin = next->Parameters.DeviceIoControl.Type3InputBuffer;
    PVOID output = irp->UserBuffer;
    ULONG used = sizeof(ULONG);
    assert(dev == &device && next->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY);
    assert(next->FileObject == &file && irp->Tail.Overlay.OriginalFileObject == &file);
    if (eq(&pin->Property.Set, &connectionSet)) {
        assert(pin->Property.Id == KSPROPERTY_CONNECTION_STATE && pin->Property.Flags == KSPROPERTY_TYPE_SET);
        assert(*(KSSTATE *)output == (KSSTATE)(KSSTATE_PAUSE - states));
        ++states;
        return STATUS_SUCCESS;
    }
    assert(eq(&pin->Property.Set, &pinSet) && pin->Property.Flags == KSPROPERTY_TYPE_GET);
    assert(!pin->Reserved);
    if (inventory && pin->Property.Id == KSPROPERTY_PIN_CTYPES) {
        *(ULONG *)output = inventoryPins;
        irp->IoStatus.Information = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    assert(pin->PinId == (inventory ? 0 : 3));
    switch (pin->Property.Id) {
    case KSPROPERTY_PIN_DATAFLOW:
        *(ULONG *)output = KSPIN_DATAFLOW_IN;
        break;
    case KSPROPERTY_PIN_COMMUNICATION:
        *(ULONG *)output = KSPIN_COMMUNICATION_SINK;
        break;
    case KSPROPERTY_PIN_CINSTANCES:
        ++countsAsked;
        if (!countsAnswer) return STATUS_NOT_SUPPORTED;
        *(KSPIN_CINSTANCES *)output = counts;
        used = sizeof(counts);
        break;
    case KSPROPERTY_PIN_INTERFACES:
    case KSPROPERTY_PIN_MEDIUMS: {
        KSMULTIPLE_ITEM *list = output;
        list->Count = 0;
        used = list->Size = sizeof(*list);
        break;
    }
    case KSPROPERTY_PIN_DATARANGES: {
        KSMULTIPLE_ITEM *list = output;
        KSDATARANGE_AUDIO *range = (KSDATARANGE_AUDIO *)(list + 1);
        const GUID major = { STATIC_KSDATAFORMAT_TYPE_AUDIO };
        const GUID sub = { STATIC_KSDATAFORMAT_SUBTYPE_PCM };
        const GUID spec = { STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX };
        memset(range, 0, sizeof(*range));
        list->Count = 1;
        used = list->Size = sizeof(*list) + ((sizeof(*range) + 7) & ~7U);
        if (dropsAtRanges) pinListed = FALSE;
        range->DataRange.FormatSize = badRanges ? 1 : sizeof(*range);
        range->DataRange.MajorFormat = major;
        range->DataRange.SubFormat = sub;
        range->DataRange.Specifier = spec;
        range->MaximumChannels = 1;
        range->MinimumBitsPerSample = range->MaximumBitsPerSample = 16;
        range->MinimumSampleFrequency = lowestRate ? lowestRate : 44100;
        range->MaximumSampleFrequency = highestRate ? highestRate : 44100;
        break;
    }
    case KSPROPERTY_PIN_DATAINTERSECTION: {
        const KSMULTIPLE_ITEM *list = (const KSMULTIPLE_ITEM *)(pin + 1);
        const KSDATARANGE_AUDIO *range = (const KSDATARANGE_AUDIO *)(list + 1);
        PCM_FORMAT *format = output;
        ULONG rate = range->MinimumSampleFrequency;
        assert(list->Count == 1 && range->DataRange.FormatSize == sizeof(*range));
        assert(rate == range->MaximumSampleFrequency);
        assert(echoIntersection || (range->MinimumBitsPerSample == 16 && range->MaximumBitsPerSample == 16));
        ++intersections;
        if (dropsPin) pinListed = FALSE;
        if (dropsAfter && !--dropsAfter) pinListed = FALSE;
        if (intersectionStatus) return intersectionStatus;
        if (removedIntersection) return (NTSTATUS)0xc00002b6L;   /* STATUS_DEVICE_REMOVED */
        if (echoIntersection) {
            /* Record 0178: an intersection that agrees to what is asked. */
            memset(format, 0, sizeof(*format));
            used = format->Format.FormatSize = FIELD_OFFSET(PCM_FORMAT, Padding);
            format->Format.MajorFormat = range->DataRange.MajorFormat;
            format->Format.SubFormat = range->DataRange.SubFormat;
            format->Format.Specifier = range->DataRange.Specifier;
            format->Wave.wFormatTag = 1;
            format->Wave.nSamplesPerSec = rate;
            format->Wave.nChannels = (USHORT)range->MaximumChannels;
            format->Wave.wBitsPerSample = (USHORT)range->MaximumBitsPerSample;
            format->Wave.nBlockAlign = (USHORT)(range->MaximumChannels * range->MaximumBitsPerSample / 8);
            format->Wave.nAvgBytesPerSec = rate * format->Wave.nBlockAlign;
            break;
        }
        /* Otherwise the pin takes 44.1 kHz 16-bit mono alone. */
        if (noIntersection || rate != 44100 || range->MaximumChannels != 1) return STATUS_NOT_SUPPORTED;
        memset(format, 0, sizeof(*format));
        used = format->Format.FormatSize = FIELD_OFFSET(PCM_FORMAT, Padding);
        format->Format.MajorFormat = range->DataRange.MajorFormat;
        format->Format.SubFormat = range->DataRange.SubFormat;
        format->Format.Specifier = range->DataRange.Specifier;
        format->Wave.wFormatTag = 1;
        format->Wave.nSamplesPerSec = rate;
        format->Wave.nChannels = 1;
        format->Wave.wBitsPerSample = 16;
        format->Wave.nBlockAlign = badReply ? 1 : 2;
        format->Wave.nAvgBytesPerSec = rate * 2;
        break;
    }
    default: assert(0);
    }
    assert(used <= next->Parameters.DeviceIoControl.OutputBufferLength);
    irp->IoStatus.Information = used;
    return STATUS_SUCCESS;
}

static VOID complete(PIRP irp, NTSTATUS status)
{
    TEST_IRP *p = (TEST_IRP *)irp;
    PIO_STACK_LOCATION next = p->Stack;
    assert(p->Submitted && !p->Completed && next->Context);
    assert(next->Control == (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL));
    p->Completed = TRUE;
    irp->IoStatus.Status = status;
    assert(next->CompletionRoutine(&device, irp, next->Context) == STATUS_MORE_PROCESSING_REQUIRED);
}

NTSTATUS FASTCALL WvIofCallDriver(PDEVICE_OBJECT dev, PIRP irp)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    KSSTREAM_HEADER *header = irp->UserBuffer;
    assert(dev == &device && next->FileObject == &file);
    assert(header->Size == sizeof(*header) && header->Data);
    assert(next->Parameters.DeviceIoControl.OutputBufferLength == sizeof(*header));
    ((TEST_IRP *)irp)->Submitted = TRUE;
    if (next->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_WRITE_STREAM) {
        assert(header->FrameExtent == 4 && header->DataUsed == 4 && header->Duration > 0);
        assert(header->OptionsFlags == KSSTREAM_HEADER_OPTIONSF_DURATIONVALID);
        assert(!memcmp(header->Data, "wave", 4));
    } else {
        assert(next->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_READ_STREAM && !header->DataUsed);
    }
    if (defer) return STATUS_PENDING;
    complete(irp, STATUS_SUCCESS);
    return STATUS_SUCCESS;
}

BOOLEAN NTAPI WvIoCancelIrp(PIRP irp)
{
    TEST_IRP *p = (TEST_IRP *)irp;
    assert(p->Submitted && !p->Completed && !p->Cancelled);
    p->Cancelled = TRUE;
    ++cancellations;
    return TRUE;
}

VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    assert(type == NotificationEvent);
    event->Header.SignalState = state;
}

LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG previous = event->Header.SignalState;
    assert(!increment && !wait);
    event->Header.SignalState = 1;
    return previous;
}

static ULONGLONG testClock;
ULONGLONG WkSchedInterruptTime(VOID) { return testClock; }
static LONGLONG shutdownWaited;
NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    assert(reason == Executive && mode == KernelMode && !alertable);
    if (timeout) {                      /* the shutdown's bounded admission */
        assert(object == &released && working && timeout->QuadPart < 0);
        shutdownWaited -= timeout->QuadPart;
        testClock += (ULONGLONG)-timeout->QuadPart;
        return STATUS_TIMEOUT;
    }
    if (object == &released) {
        assert(working);
        ++waitForCalls;
        endCall();
    } else {
        PACKET *packet = (PACKET *)((UCHAR *)object - offsetof(PACKET, Done));
        assert(cancellations == 2 && ((TEST_IRP *)packet->Irp)->Cancelled);
        ++waits;
        complete(packet->Irp, STATUS_CANCELLED);
    }
    return STATUS_SUCCESS;
}

/* Entry and file services outside the KS packet and property fixture. */
ULONG WkPlatDisable(VOID) { return 0; }
VOID WkPlatRestore(ULONG token) { (void)token; }
BOOLEAN WkAudioAvailable(VOID) { return TRUE; }
ULONG WkPlatSemaphoreCreate(VOID) { assert(0); return 0; }
VOID WkPlatSemaphoreDestroy(ULONG sem) { (void)sem; assert(0); }
VOID WkPlatSemaphoreWait(ULONG sem) { (void)sem; assert(0); }
VOID WkPlatSemaphoreSignal(ULONG sem) { assert(sem == 1); ++signalled; }
NTSTATUS WkSchedCreateThread(PKSTART_ROUTINE fn, PVOID ctx, PVOID *thread)
{ (void)fn; (void)ctx; (void)thread; assert(0); return STATUS_NOT_SUPPORTED; }
ULONG WkSchedEntry(ULONG (*action)(PVOID), PVOID argument)
{ (void)action; (void)argument; assert(0); return 0; }
ULONGLONG WK_CDECL WkVmmGetDescriptor(ULONG sel, ULONG vm, ULONG flags)
{
    assert(sel == 7 && vm == 2 && !flags);
    return (ULONGLONG)descriptorHigh << 32 | 0xffff;
}

ULONG WK_CDECL WkVmmSelectorMapFlat(ULONG vm, ULONG sel, ULONG flags)
{
    assert(sel == 7 && vm == 2 && !flags);
    return 0x00800000;
}

BOOLEAN WkPlatAudioCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    assert(address == 0x0080fffc && bytes == 4 && write == expectWrite);
    ++locks;
    descriptorHigh ^= descriptorChange;
    return lockSucceeds;
}

VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes)
{
    assert(address == 0x0080fffc && bytes == 4);
    ++unlocks;
}
static WCHAR *filterReference;
PDEVICE_OBJECT WkPnpAudioFilter(PDEVICE_OBJECT owner, ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *name)
{
    assert(inventory);
    if (owner != &device || after) return NULL;
    memset(pin, 0, sizeof(*pin));
    pin->Instance = 1;
    pin->Generation = 2;
    memset(name, 0, sizeof(*name));
    if (filterReference) {
        ULONG n = 0;
        while (filterReference[n]) ++n;
        name->Buffer = filterReference;
        name->Length = name->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
    }
    return &device;
}
static BOOLEAN mediaPins = TRUE, levelPins;
PDEVICE_OBJECT WkPnpMediaPin(const WK_AUDIO_REQUEST *r) { (void)r; return mediaPins && pinListed ? &device : NULL; }
PDEVICE_OBJECT WkPnpMediaLevelPin(const WK_AUDIO_REQUEST *r)
{
    return levelPins && pinListed && r->Direction == WK_AUDIO_WAVE_OUT ? &device : NULL;
}
static const char *deviceId = "PCI\\VEN_8086&DEV_2668\\00";
BOOLEAN WkPnpAudioDeviceId(PDEVICE_OBJECT pdo, char *id, ULONG bytes)
{
    assert(pdo == &device && bytes == 200);
    if (!deviceId) return FALSE;
    strcpy(id, deviceId);
    return TRUE;
}
static WK_AUDIO_POLICY *policyInForce;
const WK_AUDIO_POLICY *WkPnpAudioPolicy(VOID) { return policyInForce; }

/* A registry of one Levels key, by the platform's calls. */
static struct { char Path[128], Id[1024]; ULONG IdBytes, IdType, LevelType, LevelBytes; UCHAR Level[16]; BOOLEAN Made; } saved;
static BOOLEAN regRefuses, levelRefuses;
static unsigned idReads;
static LONG regError;                  /* a failure of every query */
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR path, WK_HKEY *key)
{
    assert(parent == WK_HKEY_LOCAL_MACHINE);
    if (!saved.Made || strcmp(path, saved.Path)) return WK_ERROR_FILE_NOT_FOUND;
    *key = 9;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR path, WK_HKEY *key)
{
    assert(parent == WK_HKEY_LOCAL_MACHINE);
    if (regRefuses) return WK_ERROR_GEN_FAILURE;
    strcpy(saved.Path, path);
    saved.Made = TRUE;
    *key = 9;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegCloseKey(WK_HKEY key) { assert(key == 9); return WK_ERROR_SUCCESS; }
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    BOOLEAN id = !strcmp(name, "Id");
    ULONG n = id ? saved.IdBytes : saved.LevelBytes;
    assert(key == 9 && (id || !strcmp(name, "Level")));
    if (regError) return regError;
    if (!n) return WK_ERROR_FILE_NOT_FOUND;
    *type = id ? saved.IdType : saved.LevelType;
    if (id) ++idReads;
    if (*bytes < n) { *bytes = n; return WK_ERROR_MORE_DATA; }
    memcpy(data, id ? (PVOID)saved.Id : (PVOID)saved.Level, n);
    *bytes = n;
    return WK_ERROR_SUCCESS;
}
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    assert(key == 9);
    if (!strcmp(name, "Id")) {
        assert(bytes <= sizeof(saved.Id));
        memcpy(saved.Id, data, bytes);
        saved.IdBytes = bytes;
        saved.IdType = type;
    } else {
        assert(!strcmp(name, "Level") && bytes <= sizeof(saved.Level));
        if (levelRefuses) return WK_ERROR_GEN_FAILURE;
        memcpy(saved.Level, data, bytes);
        saved.LevelBytes = bytes;
        saved.LevelType = type;
    }
    return WK_ERROR_SUCCESS;
}
ULONG WkPnpMediaCall(ULONG op, WK_AUDIO_REQUEST *r) { (void)op; (void)r; return WK_AUDIO_STALE; }
VOID WkPnpAudioChanged(VOID) { }
NTSTATUS WkFileOpenDevice(PDEVICE_OBJECT dev, PCUNICODE_STRING name, ULONG access,
    VOID (*closed)(PVOID), PVOID context, PVOID *out, PULONG granted)
{
    (void)name; (void)access; (void)closed; (void)context; (void)granted;
    assert(inventory && dev == &device);
    if (dropsAtOpen) pinListed = FALSE;
    *out = &file;
    return STATUS_SUCCESS;
}
/* Record 0178: pin creation that refuses chosen rates. */
static BOOLEAN pinOpens, refuseAllPins, removedPins, pendingPins, stereo16Only, mono16Only;
static ULONG refusedRate, pinRates[8];
static NTSTATUS pinRefusal = STATUS_UNSUCCESSFUL;
static unsigned pinCreates;
static FILE_OBJECT pinFile;
NTSTATUS WkFileOpenPin(PFILE_OBJECT filter, PCUNICODE_STRING name, PFILE_OBJECT *out)
{
    struct { KSPIN_CONNECT Connect; PCM_FORMAT Format; } request;
    assert(pinOpens && filter == &file);
    memcpy(&request, (const UCHAR *)name->Buffer + sizeof(pinPrefix) - sizeof(WCHAR), sizeof(request));
    if (pinCreates < 8) pinRates[pinCreates] = request.Format.Wave.nSamplesPerSec;
    ++pinCreates;
    if (removedPins) return (NTSTATUS)0xc00002b6L;   /* STATUS_DEVICE_REMOVED */
    if (pendingPins) return (NTSTATUS)0xc0000056L;   /* STATUS_DELETE_PENDING */
    if (refuseAllPins || request.Format.Wave.nSamplesPerSec == refusedRate) return pinRefusal;
    if (stereo16Only && (request.Format.Wave.nChannels != 2 || request.Format.Wave.wBitsPerSample != 16))
        return STATUS_UNSUCCESSFUL;
    if (mono16Only && (request.Format.Wave.nChannels != 1 || request.Format.Wave.wBitsPerSample != 16))
        return STATUS_UNSUCCESSFUL;
    *out = &pinFile;
    return STATUS_SUCCESS;
}
VOID WkFileCleanupDevice(PVOID p) { assert(inventory && p == &file); }
VOID WkObjectDereference(PVOID p) { assert(inventory && (p == &device || p == &file)); }

static void rateFallback(void)
{
    WK_AUDIO_REQUEST r;
    memset(&r, 0, sizeof(r));
    pinOpens = pinListed = TRUE;
    memset(&tries, 0, sizeof(tries));
    tries.Request = &r;
    r.Direction = WK_AUDIO_WAVE_OUT;
    r.Pin.Pin = 3;
    r.Device.Rate = 11025;
    r.Device.Channels = 1;
    r.Device.Bits = 16;
    refusedRate = 11025;
    pinCreates = intersections = 0;
    assert(createPinFallback(&file, &r, &tries) == &pinFile);
    /* 16-bit stereo and 48 kHz fail the fixture's intersection, the agreed
     * format is refused, 44.1 kHz mono is created. */
    assert(pinCreates == 2 && pinRates[0] == 11025 && pinRates[1] == 44100 && intersections == 5);
    assert(r.Device.Rate == 44100 && r.Device.Channels == 1 && r.Device.Bits == 16);

    r.Device.Rate = 44100;
    pinCreates = intersections = 0;
    assert(createPinFallback(&file, &r, &tries) == &pinFile && pinCreates == 1 && intersections == 1);

    /* A driver that creates 16-bit stereo pins only, at the agreed rate:
     * 16-bit stereo is asked first. */
    echoIntersection = stereo16Only = TRUE;
    refusedRate = 0;
    r.Device.Rate = 22050;
    r.Device.Channels = 1;
    r.Device.Bits = 8;
    pinCreates = intersections = 0;
    assert(createPinFallback(&file, &r, &tries) == &pinFile && pinCreates == 1 && intersections == 1);
    assert(pinRates[0] == 22050 && r.Device.Rate == 22050 && r.Device.Channels == 2 && r.Device.Bits == 16);
    /* And one that also refuses the rate: 48 kHz stereo next. */
    refusedRate = 22050;
    r.Device.Channels = 1;
    r.Device.Bits = 8;
    pinCreates = intersections = 0;
    assert(createPinFallback(&file, &r, &tries) == &pinFile && pinCreates == 4 && intersections == 3);
    assert(r.Device.Rate == 48000 && r.Device.Channels == 2 && r.Device.Bits == 16);
    /* A driver that creates 16-bit mono pins only. */
    stereo16Only = FALSE;
    mono16Only = TRUE;
    refusedRate = 0;
    r.Device.Rate = 22050;
    r.Device.Channels = 1;
    r.Device.Bits = 8;
    pinCreates = intersections = 0;
    assert(createPinFallback(&file, &r, &tries) == &pinFile && pinCreates == 3 && intersections == 2);
    assert(r.Device.Rate == 22050 && r.Device.Channels == 1 && r.Device.Bits == 16);
    mono16Only = FALSE;
    echoIntersection = stereo16Only = FALSE;
    refusedRate = 11025;
    r.Device.Channels = 1;
    r.Device.Bits = 16;

    r.Device.Rate = 11025;
    refuseAllPins = TRUE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && pinCreates == 2 && r.Device.Rate == 11025);

    /* A removed device is not asked again at other rates. */
    refuseAllPins = FALSE;
    removedPins = TRUE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && pinCreates == 1 && intersections == 1 && r.Device.Rate == 11025);
    removedPins = FALSE;
    pendingPins = TRUE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && pinCreates == 1 && intersections == 1 && r.Device.Channels == 1);
    pendingPins = FALSE;
    /* Nor a pin its MEDIA child has dropped, whatever the driver answers. */
    refuseAllPins = TRUE;
    pinListed = FALSE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && !pinCreates && !intersections && r.Device.Bits == 16);
    r.Device.Channels = 2;
    assert(!createPinFallback(&file, &r, &tries) && !pinCreates && !intersections && r.Device.Channels == 2);
    r.Device.Channels = 1;
    /* Nor one dropped while the intersection agreed. */
    dropsPin = echoIntersection = pinListed = TRUE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && !pinCreates && intersections == 1 && r.Device.Rate == 11025);
    dropsPin = echoIntersection = FALSE;
    pinListed = TRUE;
    /* Nor one dropped while the ranges were read. */
    dropsAtRanges = TRUE;
    intersections = 0;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &r.Client, &r.Device, &tries) == WK_AUDIO_STALE && !intersections);
    dropsAtRanges = FALSE;
    pinListed = TRUE;
    refuseAllPins = FALSE;
    /* Nor after an intersection that reports the removal. */
    removedIntersection = TRUE;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && !pinCreates && intersections == 1 && r.Device.Rate == 11025);
    /* And when it reports it at a fallback rate. */
    r.Device.Channels = 2;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && pinCreates == 1 && intersections == 1 && r.Device.Channels == 2);
    r.Device.Channels = 1;
    removedIntersection = FALSE;
    refuseAllPins = TRUE;

    r.Direction = WK_AUDIO_MIDI_OUT;
    pinCreates = intersections = 0;
    assert(!createPinFallback(&file, &r, &tries) && pinCreates == 1 && !intersections);
    pinListed = FALSE;
    pinCreates = 0;
    assert(!createPinFallback(&file, &r, &tries) && !pinCreates && !intersections);
    pinListed = TRUE;
    refuseAllPins = FALSE;
    pinOpens = FALSE;
    tries.Request = NULL;
    assert(!allocations && !irps);
}

static void formats(void)
{
    WK_AUDIO_PCM wanted = { 44100, 1, 16 }, agreed;
    memset(&tries, 0, sizeof(tries));
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_OK);
    assert(intersections == 1 && agreed.Rate == 44100 && agreed.Channels == 1 && agreed.Bits == 16);
    wanted.Rate = 48000;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_OK);
    assert(intersections == 3 && agreed.Rate == 44100);
    badReply = TRUE;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_BAD_FORMAT);
    badReply = FALSE;
    noIntersection = TRUE;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_BAD_FORMAT);
    noIntersection = FALSE;
    /* A removal the first request reports ends the negotiation. */
    removedIntersection = TRUE;
    intersections = 0;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_STALE && intersections == 1);
    removedIntersection = FALSE;
    /* So does a pin its MEDIA child drops meanwhile. */
    {
        WK_AUDIO_REQUEST r;
        memset(&r, 0, sizeof(r));
        noIntersection = dropsPin = pinListed = TRUE;
        intersections = 0;
        tries.Request = &r;
        assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_STALE && intersections == 1);
        tries.Request = NULL;
        noIntersection = dropsPin = pinListed = FALSE;
    }
    badRanges = TRUE;
    intersections = 0;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed, &tries) == WK_AUDIO_STALE);
    assert(!intersections && !allocations && !irps);
}

static void candidates(void)
{
    WK_AUDIO_PIN pin = {0};
    ULONG count;
    inventory = TRUE;
    file.DeviceObject = &device;
    assert(WkAudioInventory(&device, WK_AUDIO_WAVE_OUT, &pin, 1, &count) == WK_AUDIO_OK && !count);
    inventoryPins = 1;
    badRanges = TRUE;
    assert(WkAudioInventory(&device, WK_AUDIO_WAVE_OUT, &pin, 1, &count) == WK_AUDIO_OK && !count);
    badRanges = FALSE;
    assert(WkAudioInventory(&device, WK_AUDIO_WAVE_IN, &pin, 1, &count) == WK_AUDIO_OK && !count);
    pin.Pin = ~(ULONG)0;
    assert(WkAudioInventory(&device, WK_AUDIO_WAVE_OUT, &pin, 1, &count) == WK_AUDIO_OK && count == 1);
    assert(pin.Instance == 1 && pin.Generation == 2 && pin.Pin == 0);
    inventory = FALSE;
    assert(!allocations && !irps);
}

static void packets(void)
{
    static const UCHAR midiData[] = { 7,0,0,0, 2,0,0,0, 0x90,60,0,0, 5,0,0,0, 1,0,0,0, 127,0,0,0 };
    STREAM s = { 0 };
    TRANSFER io = { 0 };
    WK_AUDIO_REQUEST *r = &io.Request;
    PACKET *p;
    unsigned before = freed;
    s.Pin = &file;
    s.State = KSSTATE_RUN;
    s.FrameBytes = 2;
    s.Rate = 44100;
    r->Offset = offsetof(TRANSFER, Data);
    r->Length = 4;
    r->Packet = 41;
    memcpy(io.Data, "wave", 4);
    assert(queuePacket(&s, r) == WK_AUDIO_OK && s.Count == 1 && irps == 1);
    assert(pollPacket(&s, r) == WK_AUDIO_OK && r->Packet == 41 && !r->Length);
    assert(!s.Count && pollPacket(&s, r) == WK_AUDIO_EMPTY && freed == before + 1);

    s.Direction = WK_AUDIO_MIDI_IN;
    defer = TRUE;
    r->Length = sizeof(io.Data);
    r->Packet = 42;
    assert(queuePacket(&s, r) == WK_AUDIO_OK && pollPacket(&s, r) == WK_AUDIO_EMPTY);
    p = s.Packets[s.First];
    memcpy(p->Data, midiData, sizeof(midiData));
    p->Header.DataUsed = sizeof(midiData);
    complete(p->Irp, STATUS_SUCCESS);
    assert(pollPacket(&s, r) == WK_AUDIO_OK && !r->Packet && r->TimeMs == 7);
    assert(r->Length == 2 && io.Data[0] == 0x90 && io.Data[1] == 60 && s.Count == 1 && irps == 1);
    r->Length = sizeof(io.Data);
    assert(pollPacket(&s, r) == WK_AUDIO_OK && r->Packet == 42 && r->TimeMs == 12);
    assert(r->Length == 1 && io.Data[0] == 127 && !s.Count && freed == before + 2);
    assert(pollPacket(&s, r) == WK_AUDIO_EMPTY);

    r->Length = sizeof(io.Data);
    for (r->Packet = 43; r->Packet <= 45; ++r->Packet)
        assert(queuePacket(&s, r) == WK_AUDIO_OK);
    complete(s.Packets[(s.First + 1) % AUDIO_PACKETS]->Irp, STATUS_SUCCESS);
    assert(pollPacket(&s, r) == WK_AUDIO_EMPTY);
    assert(drain(&s) && !s.Count && !s.TimeMs && s.State == KSSTATE_STOP);
    assert(cancellations == 2 && waits == 2 && states == 3 && freed == before + 5);
    assert(!irps && !allocations && pollPacket(&s, r) == WK_AUDIO_EMPTY);
}

/* Record 0181, section 5.1: the pin's counts, the settings in force and the
 * saved levels, which belong to one wave output by its whole name. */
static void pinInformation(void)
{
    static WCHAR longReference[600] = L"\\Wave";
    WK_AUDIO_POLICY policy = { 1, 1, 2, 2, 1, 0 };
    struct { WK_AUDIO_REQUEST R; WK_AUDIO_PIN_INFO Info; } io;
    struct { WK_AUDIO_REQUEST R; WK_AUDIO_LEVEL Level; } save;
    char key[9];
    unsigned i;
    memset(&io, 0, sizeof(io));
    io.R.Pin.Instance = 1;
    io.R.Pin.Generation = 2;
    io.R.Offset = sizeof(io.R);
    io.R.Length = sizeof(io.Info);
    inventory = TRUE;
    filterReference = longReference;
    /* No setting read yet, and a pin whose presentation is not admitted. */
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_INVALID);
    policyInForce = &policy;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_STALE);
    levelPins = pinListed = TRUE;
    memset(&io.Info, 0xcc, sizeof(io.Info));
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK);
    assert(io.Info.PossibleCount == WK_AUDIO_COUNT_UNKNOWN && io.Info.CurrentCount == WK_AUDIO_COUNT_UNKNOWN);
    assert(io.Info.VolumeControl == 1 && io.Info.SoftwareMixer == 2 && io.Info.Quality == 1 && !io.Info.BestAllowed);
    assert(strlen(io.Info.Key) == 8 && !io.Info.LevelsValid && !io.Info.Levels.Master);
    strcpy(key, io.Info.Key);
    countsAnswer = TRUE;
    counts.PossibleCount = 1;
    counts.CurrentCount = 0;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.PossibleCount == 1 && !io.Info.CurrentCount);
    /* A size, direction or pin that does not fit is refused. */
    --io.R.Length;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_INVALID);
    ++io.R.Length;
    io.R.Direction = WK_AUDIO_WAVE_IN;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_STALE);
    io.R.Direction = WK_AUDIO_WAVE_OUT;
    ++io.R.Pin.Generation;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_STALE);
    --io.R.Pin.Generation;

    save.R = io.R;
    save.R.Length = sizeof(save.Level);
    save.Level.Master = 0x40008000UL;
    save.Level.Wave = 0x12345678UL;
    save.Level.Mute = WK_AUDIO_MUTE_WAVE;
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_OK);
    assert(!strncmp(saved.Path, "Software\\WdmKit\\Winmm95\\Levels\\", 31) && !strcmp(saved.Path + 31, key));
    assert(!strcmp(saved.Id, "PCI\\VEN_8086&DEV_2668\\00|Wave|0") && saved.IdBytes == strlen(saved.Id) + 1);
    /* CRC-32 of that text, by another implementation. */
    assert(!strcmp(key, "ED354CDA"));
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid);
    assert(io.Info.Levels.Master == 0x40008000UL && io.Info.Levels.Wave == 0x12345678UL &&
           io.Info.Levels.Mute == WK_AUDIO_MUTE_WAVE);
    /* With the mixer class alone too. */
    mediaPins = FALSE;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK);
    mediaPins = TRUE;
    /* The levels in force answer without the record. */
    memset(saved.Level, 0, sizeof(saved.Level));
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.Levels.Master == 0x40008000UL);
    memcpy(saved.Level, &save.Level, sizeof(save.Level));
    /* Another output's whole text, whose key is the same: none are saved. */
    forgetLevels();
    {
        char id[sizeof(saved.Id)];
        ULONG idBytes = saved.IdBytes;
        memcpy(id, saved.Id, sizeof(id));
        strcpy(saved.Id, "OTHER136|Wave|nota");
        saved.IdBytes = strlen(saved.Id) + 1;
        assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && !io.Info.LevelsValid);
        memcpy(saved.Id, id, sizeof(id));
        saved.IdBytes = idBytes;
    }
    /* This output's record without its Level, or with one of another size or
     * type or an unknown mute bit, or without its Id, or with one of another
     * type, cut, not ended, changed or longer: silence, never full. */
    for (i = 0; i < 11; ++i) {
        ULONG levelBytes = saved.LevelBytes, idBytes = saved.IdBytes;
        char last = saved.Id[idBytes - 1], first = saved.Id[0];
        if (i == 0) saved.LevelBytes = 0;
        if (i == 1) --saved.LevelBytes;
        if (i == 2) ++saved.LevelBytes;
        if (i == 3) saved.LevelType = 4;
        if (i == 4) saved.Level[8] = 4;
        if (i == 5) saved.IdBytes = 0;
        if (i == 6) saved.IdType = 3;
        if (i == 7) --saved.IdBytes;
        if (i == 8) saved.Id[idBytes - 1] = 'x';
        if (i == 9) saved.Id[0] ^= 1;
        if (i == 10) { saved.IdBytes = sizeof(saved.Id); idReads = 0; }
        forgetLevels();
        assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid);
        assert(!io.Info.Levels.Master && io.Info.Levels.Wave == 0xffffffffUL && !io.Info.Levels.Mute);
        if (i == 10) assert(idReads == 2);
        saved.LevelBytes = levelBytes;
        saved.IdBytes = idBytes;
        saved.LevelType = 3;
        saved.IdType = 1;
        saved.Level[8] = 2;
        saved.Id[idBytes - 1] = last;
        saved.Id[0] = first;
    }
    forgetLevels();
    /* A record that cannot be read is an error. */
    regError = WK_ERROR_GEN_FAILURE;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_IO_ERROR);
    regError = 0;
    /* A save that finds no memory for its entry is not taken: told apart, and
     * the levels in force stay. One of an output seen before needs none. */
    forgetLevels();
    noEntry = TRUE;
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_NO_MEMORY);
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_NO_MEMORY);
    noEntry = FALSE;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid);
    noEntry = regRefuses = TRUE;
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_IO_ERROR);
    noEntry = regRefuses = FALSE;
    /* Nor is an unknown mute bit saved over good levels. */
    save.Level.Mute = 4;
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_INVALID);
    save.Level.Mute = WK_AUDIO_MUTE_WAVE;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid && io.Info.Levels.Master);
    /* Levels that cannot be written are told and in force, for a front end
     * loaded again too, and written at the next look, or the next save. */
    for (i = 0; i < 2; ++i) {
        if (i) memset(&saved, 0, sizeof(saved));
        save.Level.Master = 0x01000100UL + i;
        regRefuses = !i;
        levelRefuses = i != 0;
        assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_IO_ERROR);
        assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid);
        assert(io.Info.Levels.Master == save.Level.Master && io.Info.LevelsValid == WK_AUDIO_LEVELS_UNWRITTEN);
        regRefuses = levelRefuses = FALSE;
        assert(execute(i ? WK_VXD_AUDIO_SAVE_LEVELS : WK_VXD_AUDIO_PIN_INFO, i ? &save.R : &io.R) == WK_AUDIO_OK);
        assert(!memcmp(saved.Level, &save.Level, sizeof(save.Level)));
        assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid == TRUE);
    }
    /* A pin dropped while its filter opens is not asked for its counts. */
    dropsAtOpen = TRUE;
    countsAsked = 0;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_STALE && !countsAsked);
    dropsAtOpen = FALSE;
    pinListed = TRUE;
    /* A long reference is kept whole. */
    for (i = 1; i < 500; ++i) longReference[i] = (WCHAR)('a' + i % 26);
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_OK);
    assert(saved.IdBytes == strlen(deviceId) + 1 + 499 + 1 + 1 + 1 && strcmp(saved.Path + 31, key));
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_OK && io.Info.LevelsValid);
    /* A device that has gone has no ID: never full levels. */
    deviceId = NULL;
    assert(execute(WK_VXD_AUDIO_PIN_INFO, &io.R) == WK_AUDIO_STALE);
    assert(execute(WK_VXD_AUDIO_SAVE_LEVELS, &save.R) == WK_AUDIO_STALE);
    forgetLevels();
    countsAnswer = levelPins = inventory = FALSE;
    policyInForce = NULL;
    filterReference = NULL;
    assert(!allocations && !irps);
}

/* Record 0181, section 5.2: a transport's candidates stay at 48,000 Hz or
 * below, and its refusal says why. */
static void transport(void)
{
    WK_AUDIO_REQUEST r;
    memset(&r, 0, sizeof(r));
    r.Pin.Instance = 1;
    r.Pin.Generation = 2;
    r.Client.Rate = 48000;
    r.Client.Channels = 2;
    r.Client.Bits = 16;
    /* The mixer class alone may ask for a format, not open a stream. */
    inventory = levelPins = pinListed = TRUE;
    mediaPins = FALSE;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_OK && execute(WK_VXD_AUDIO_OPEN, &r) == WK_AUDIO_STALE);
    mediaPins = TRUE;
    r.State = 2;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_INVALID);
    r.State = WK_AUDIO_TRANSPORT;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_OK && r.Device.Rate == 44100);
    /* A range that starts above 48,000 Hz: only the request itself is asked. */
    lowestRate = highestRate = 96000;
    echoIntersection = TRUE;
    countsAnswer = TRUE;
    counts.PossibleCount = 1;
    counts.CurrentCount = 0;
    intersections = 0;
    intersectionStatus = STATUS_NOT_SUPPORTED;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_BAD_FORMAT && intersections == 1);
    intersectionStatus = 0;
    /* A direct stream may still take that range. */
    r.State = 0;
    r.Client.Rate = 96000;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_OK && r.Device.Rate == 96000);
    /* The refusals: for the format with a free instance, in use, and any
     * other failure, also with a free instance; a pin that does not answer
     * its counts is never told definitively. */
    r.State = WK_AUDIO_TRANSPORT;
    r.Client.Rate = 48000;
    lowestRate = highestRate = 0;
    intersectionStatus = STATUS_NOT_SUPPORTED;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_BAD_FORMAT);
    intersectionStatus = STATUS_INSUFFICIENT_RESOURCES;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_IO_ERROR);
    counts.CurrentCount = 1;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_BUSY);
    counts.CurrentCount = 0;
    countsAnswer = FALSE;
    intersectionStatus = STATUS_NOT_SUPPORTED;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_IO_ERROR);
    intersectionStatus = 0;
    countsAnswer = TRUE;
    /* A pin dropped at the last refusal is not asked for its counts. */
    r.State = WK_AUDIO_TRANSPORT;
    intersectionStatus = STATUS_NOT_SUPPORTED;
    intersections = 0;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_BAD_FORMAT);
    dropsAfter = intersections;
    countsAsked = 0;
    assert(execute(WK_VXD_AUDIO_FORMAT, &r) == WK_AUDIO_STALE && !countsAsked);
    assert(!dropsAfter);
    pinListed = TRUE;
    intersectionStatus = 0;
    /* The creation refused: STATUS_UNSUCCESSFUL is not a refusal of the
     * format; STATUS_NO_MATCH is. */
    pinOpens = refuseAllPins = TRUE;
    assert(execute(WK_VXD_AUDIO_OPEN, &r) == WK_AUDIO_IO_ERROR);
    pinRefusal = (NTSTATUS)0xc0000272L;
    pinCreates = 0;
    assert(execute(WK_VXD_AUDIO_OPEN, &r) == WK_AUDIO_BAD_FORMAT && pinCreates);
    counts.CurrentCount = 1;
    assert(execute(WK_VXD_AUDIO_OPEN, &r) == WK_AUDIO_BUSY);
    /* Unflagged, as before. */
    r.State = 0;
    assert(execute(WK_VXD_AUDIO_OPEN, &r) == WK_AUDIO_IO_ERROR);
    pinRefusal = STATUS_UNSUCCESSFUL;
    pinOpens = refuseAllPins = echoIntersection = countsAnswer = FALSE;
    counts.CurrentCount = 0;
    inventory = levelPins = FALSE;
    assert(!allocations && !irps);
}

/* The protected-mode entry (vxd.asm) passes on every audio operation. */
static void entryRange(void)
{
    static char text[200000];
    FILE *file = fopen(ENTRY_SOURCE, "rb");
    size_t n;
    unsigned first = 0, last = 0;
    const char *at;
    assert(file);
    n = fread(text, 1, sizeof(text) - 1, file);
    assert(n && n < sizeof(text) - 1 && !fclose(file));
    at = strstr(text, ".test_audio:");
    assert(at && (at = strstr(at, "cmp eax, ")) && sscanf(at + 9, "%xh", &first) == 1);
    assert((at = strstr(at + 9, "cmp eax, ")) && sscanf(at + 9, "%xh", &last) == 1);
    assert(first == WK_VXD_AUDIO_VERSION && last == WK_VXD_AUDIO_SAVE_LEVELS);
}

static void admission(void)
{
    WK_AUDIO_REQUEST r = { 0 };
    CALL call = { WK_VXD_AUDIO_CANCEL, WK_AUDIO_NO_MEMORY, 1, &r, FALSE };
    assert(takeCall(TRUE));
    callThread(&call);
    assert(call.Done && call.Result == WK_AUDIO_STALE && waitForCalls == 1 && signalled == 1 && !working);
    closing = TRUE;
    call.Done = FALSE;
    callThread(&call);
    assert(call.Done && call.Result == WK_AUDIO_UNAVAILABLE && waitForCalls == 1 && signalled == 2);
}

/* A call still out at the shutdown: its admission ends, and nothing the call
 * uses is freed. */
static void boundedShutdown(void)
{
    CALL call = { 0 };
    unsigned before = signalled;
    call.Semaphore = 1;
    call.Result = WK_AUDIO_UNAVAILABLE;
    working = TRUE;
    streams[0].Pdo = &device;
    shutdownThread(&call);
    assert(call.Done && call.Result == WK_AUDIO_UNAVAILABLE && signalled == before + 1);
    assert(working && streams[0].Pdo == &device);
    assert(shutdownWaited == (LONGLONG)SHUTDOWN_ADMISSION_MS * 10000);
    memset(&streams[0], 0, sizeof(streams[0]));
    working = FALSE;
    call.Done = FALSE;
    shutdownThread(&call);
    assert(call.Done && call.Result == WK_AUDIO_OK && signalled == before + 2 && !working);
    signalled = before;
}

static void callerLock(void)
{
    descriptorHigh = 0xf080;
    assert(!clientCopy(2, 7, 0xfffc, NULL, 4, TRUE, FALSE) && !locks);
    assert(!clientCopy(2, 7, 0xfffc, NULL, 5, FALSE, FALSE) && !locks);
    assert(!clientCopy(2, 7, 0xfffc, NULL, 4, FALSE, FALSE) && locks == 1 && !unlocks);
    expectWrite = lockSucceeds = TRUE;
    descriptorHigh = 0xf280;
    descriptorChange = 0x100; /* Accessed bit can change while the pages are locked. */
    assert(clientCopy(2, 7, 0xfffc, NULL, 4, TRUE, FALSE) && locks == 2 && unlocks == 1);
    descriptorChange = 0x200;
    assert(!clientCopy(2, 7, 0xfffc, NULL, 4, TRUE, FALSE) && locks == 3 && unlocks == 2);
}

static void presentationStreams(void)
{
    ULONG token = WkPlatDisable();
    assert(!WkAudioHasStreams(0) && !WkAudioHasStreams(17));
    streams[0].Pdo = &device;
    streams[0].Devnode = 17;
    streams[1].Pdo = &device;
    streams[1].Devnode = 19;
    assert(WkAudioHasStreams(17) && WkAudioHasStreams(19));
    assert(!WkAudioHasStreams(18));
    memset(&streams[0], 0, sizeof(streams[0]));
    assert(!WkAudioHasStreams(17) && WkAudioHasStreams(19));
    memset(&streams[1], 0, sizeof(streams[1]));
    WkPlatRestore(token);
}

int main(void)
{
    device.StackSize = 1;
    file.DeviceObject = &device;
    formats();
    rateFallback();
    candidates();
    packets();
    pinInformation();
    transport();
    entryRange();
    admission();
    boundedShutdown();
    callerLock();
    presentationStreams();
    puts("winmm95_ks_test: intersection, packet ownership, pin information, transport refusals, PM admission and lock probes passed");
    return 0;
}
