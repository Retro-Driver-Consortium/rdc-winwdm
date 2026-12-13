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
static BOOLEAN badRanges, badReply, noIntersection, defer, inventory;
static ULONG inventoryPins;
static ULONG descriptorHigh;
static unsigned locks, unlocks;
static BOOLEAN lockSucceeds, expectWrite;
static ULONG descriptorChange;

PVOID WkPoolAllocate(SIZE_T bytes)
{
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
        range->DataRange.FormatSize = badRanges ? 1 : sizeof(*range);
        range->DataRange.MajorFormat = major;
        range->DataRange.SubFormat = sub;
        range->DataRange.Specifier = spec;
        range->MaximumChannels = 1;
        range->MinimumBitsPerSample = range->MaximumBitsPerSample = 16;
        range->MinimumSampleFrequency = range->MaximumSampleFrequency = 44100;
        break;
    }
    case KSPROPERTY_PIN_DATAINTERSECTION: {
        const KSMULTIPLE_ITEM *list = (const KSMULTIPLE_ITEM *)(pin + 1);
        const KSDATARANGE_AUDIO *range = (const KSDATARANGE_AUDIO *)(list + 1);
        PCM_FORMAT *format = output;
        ULONG rate = range->MinimumSampleFrequency;
        assert(list->Count == 1 && range->DataRange.FormatSize == sizeof(*range));
        assert(rate == range->MaximumSampleFrequency);
        assert(range->MinimumBitsPerSample == 16 && range->MaximumBitsPerSample == 16);
        ++intersections;
        if (noIntersection || rate != 44100 || (inventory && range->MaximumChannels != 1)) return STATUS_NOT_SUPPORTED;
        assert(range->MaximumChannels == 1);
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

NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    assert(reason == Executive && mode == KernelMode && !alertable && !timeout);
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
PDEVICE_OBJECT WkPnpAudioFilter(PDEVICE_OBJECT owner, ULONG after, WK_AUDIO_PIN *pin, UNICODE_STRING *name)
{
    assert(inventory);
    if (owner != &device || after) return NULL;
    pin->Instance = 1;
    pin->Generation = 2;
    memset(name, 0, sizeof(*name));
    return &device;
}
PDEVICE_OBJECT WkPnpMediaPin(const WK_AUDIO_REQUEST *r) { (void)r; return NULL; }
ULONG WkPnpMediaCall(ULONG op, WK_AUDIO_REQUEST *r) { (void)op; (void)r; return WK_AUDIO_STALE; }
VOID WkPnpAudioChanged(VOID) { }
NTSTATUS WkFileOpenDevice(PDEVICE_OBJECT dev, PCUNICODE_STRING name, ULONG access,
    VOID (*closed)(PVOID), PVOID context, PVOID *out, PULONG granted)
{
    (void)name; (void)access; (void)closed; (void)context; (void)granted;
    assert(inventory && dev == &device);
    *out = &file;
    return STATUS_SUCCESS;
}
NTSTATUS WkFileOpenPin(PFILE_OBJECT filter, PCUNICODE_STRING name, PFILE_OBJECT *out)
{ (void)filter; (void)name; (void)out; assert(0); return STATUS_NOT_SUPPORTED; }
VOID WkFileCleanupDevice(PVOID p) { assert(inventory && p == &file); }
VOID WkObjectDereference(PVOID p) { assert(inventory && (p == &device || p == &file)); }

static void formats(void)
{
    WK_AUDIO_PCM wanted = { 44100, 1, 16 }, agreed;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed) == WK_AUDIO_OK);
    assert(intersections == 1 && agreed.Rate == 44100 && agreed.Channels == 1 && agreed.Bits == 16);
    wanted.Rate = 48000;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed) == WK_AUDIO_OK);
    assert(intersections == 3 && agreed.Rate == 44100);
    badReply = TRUE;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed) == WK_AUDIO_BAD_FORMAT);
    badReply = FALSE;
    noIntersection = TRUE;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed) == WK_AUDIO_BAD_FORMAT);
    noIntersection = FALSE;
    badRanges = TRUE;
    intersections = 0;
    assert(signature(&file, 3, WK_AUDIO_WAVE_OUT, &wanted, &agreed) == WK_AUDIO_STALE);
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
    candidates();
    packets();
    admission();
    callerLock();
    presentationStreams();
    puts("winmm95_ks_test: intersection, packet ownership, PM admission and lock probes passed");
    return 0;
}
