/* PortCls COM lifetime and callback teardown.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define FASTCALL
#define WK_U64C(n) n##UL
#define NonPagedPool 0
#define PASSIVE_LEVEL 0
#define DISPATCH_LEVEL 2
#define DelayedWorkQueue 1
#define FALSE 0
#define TRUE 1
#define STATUS_SUCCESS 0
#define STATUS_NOINTERFACE (-1)
#define STATUS_CANCELLED (-2)
#define STATUS_DEVICE_BUSY (-3)
#define STATUS_INSUFFICIENT_RESOURCES (-4)
#define STATUS_INVALID_DEVICE_STATE (-5)
#define NT_SUCCESS(status) ((status) >= 0)
#define KSSTATE_STOP 0
#define KSSTATE_RUN 3
#define KernelMode 0
#define CONTAINING_RECORD(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))

typedef void VOID, *PVOID;
#ifdef PORTCLS_REVIEW
typedef struct IRP IRP, *PIRP;
typedef struct LIST_ENTRY {
    struct LIST_ENTRY *Flink, *Blink;
} LIST_ENTRY;
typedef struct { int MdlFlags; unsigned long ByteOffset; void *Address; } MDL, *PMDL;
typedef unsigned char UCHAR, *PUCHAR;
typedef unsigned long ULONG_PTR;
typedef struct { unsigned long FormatSize; } KSDATAFORMAT, *PKSDATAFORMAT;
typedef struct {
    KSDATAFORMAT Format;
    struct WAVEFORMATEX { unsigned long nSamplesPerSec, nChannels, wBitsPerSample, nAvgBytesPerSec; } WaveFormatEx;
} KSDATAFORMAT_WAVEFORMATEX, *PKSDATAFORMAT_WAVEFORMATEX;
typedef struct WAVEFORMATEX *PWAVEFORMATEX;
typedef struct { unsigned long PinId; } KSPIN_CONNECT, *PKSPIN_CONNECT;
typedef struct { int DataFlow; } KSPIN_DESCRIPTOR;
typedef struct { unsigned long MaxFilterInstanceCount; } PCPIN_DESCRIPTOR;
typedef struct {
    const PCPIN_DESCRIPTOR *Pins;
    unsigned long PinCount, PinSize;
} PCFILTER_DESCRIPTOR, *PPCFILTER_DESCRIPTOR;
#else
typedef void *PIRP;
typedef struct { int unused; } LIST_ENTRY;
#endif
typedef int BOOLEAN, NTSTATUS, KIRQL, KSPIN_LOCK;
typedef unsigned long ULONG, *PULONG;
typedef long LONG, LONGLONG, *PLONGLONG;
typedef unsigned long ULONGLONG;
typedef struct { long QuadPart; } LARGE_INTEGER;
typedef struct {
    unsigned Data1, Data2, Data3;
    unsigned char Data4[8];
} GUID;
typedef const GUID *REFIID;
typedef struct _DPC KDPC, *PKDPC;
typedef void (*DPC_ROUTINE)(PKDPC, PVOID, PVOID, PVOID);
struct _DPC { DPC_ROUTINE Routine; PVOID Context; int Queued; };
typedef struct { PKDPC Dpc; int Armed; } KTIMER;
typedef struct { void (*Worker)(PVOID); PVOID Context; } WORK_QUEUE_ITEM;
typedef struct { PVOID FsContext, FsContext2; } FILE_OBJECT, *PFILE_OBJECT;
typedef void *PDEVICE_OBJECT;
typedef struct { int Removed; LIST_ENTRY Pins; } DEVICE;
enum { PC_OBJ_PIN = 1, PC_OBJ_FILTER, PC_OBJ_CLOCK, PC_OBJ_ALLOCATOR, PC_OBJ_MIXCLIENT };
enum { PC_PORT_WAVEPCI, PC_PORT_MIDI, PC_PORT_WAVERT, PC_PORT_WAVECYCLIC, PC_PORT_TOPOLOGY };

typedef struct IFACE IFACE;
typedef struct {
    NTSTATUS (*QueryInterface)(IFACE *, REFIID, PVOID *);
    ULONG (*AddRef)(IFACE *);
    ULONG (*Release)(IFACE *);
    void (*Service)(IFACE *);
    void (*FreeAudioBuffer)(IFACE *, PVOID, ULONG);
#ifdef PORTCLS_REVIEW
    NTSTATUS (*NewStream)(IFACE *, IFACE **, ...);
    NTSTATUS (*AllocateAudioBuffer)(IFACE *, ULONG, PMDL *, PULONG, PULONG, int *);
    PUCHAR (*SystemAddress)(IFACE *);
    ULONG (*BufferSize)(IFACE *);
    ULONG (*SetNotificationFreq)(IFACE *, ULONG, PULONG);
    NTSTATUS (*RevokeMappings)(IFACE *, PVOID, PVOID, PULONG);
    NTSTATUS (*Init)(IFACE *, ...);
    NTSTATUS (*GetDescription)(IFACE *, PPCFILTER_DESCRIPTOR *);
    NTSTATUS (*SetFormat)(IFACE *, PKSDATAFORMAT);
#endif
} VTABLE;
struct IFACE { const VTABLE *lpVtbl; };
typedef VTABLE IServiceSinkVtbl;
typedef IFACE *PPORT, *PUNKNOWN, *PSERVICESINK, *PPORTWAVEPCISTREAM, *PPORTWAVERTSTREAM;
typedef IFACE *PMINIPORTWAVEPCI, *PMINIPORTWAVEPCISTREAM, *PMINIPORTMIDI, *PMINIPORTWAVERTSTREAM;
typedef struct GROUP GROUP;
typedef struct {
    void (*RemoveMember)(GROUP *, PSERVICESINK);
    ULONG (*Release)(GROUP *);
#ifdef PORTCLS_REVIEW
    NTSTATUS (*AddMember)(GROUP *, PSERVICESINK);
#endif
} GROUP_VTABLE;
struct GROUP { const GROUP_VTABLE *lpVtbl; PSERVICESINK Member; };

typedef struct {
    const VTABLE *Vtbl, *SinkVtbl;
    struct PC_PORT_SINK *Sink;
    WORK_QUEUE_ITEM ReleaseWork;
    LONG References, Instances[1];
    ULONG Kind;
    DEVICE *Device;
    PDEVICE_OBJECT Fdo;
    IFACE *Miniport;
    PVOID NodeTypes;
    GROUP *Group;
    KSPIN_LOCK Lock;
#ifdef PORTCLS_REVIEW
    PPCFILTER_DESCRIPTOR Description;
    int Initialized;
    KSPIN_DESCRIPTOR KsPins[1];
    LIST_ENTRY PinList;
#endif
} PC_PORT;
typedef struct { PC_PORT *Port; } PC_FILTER;

typedef struct {
    ULONG Type;
    const VTABLE *PciStreamVtbl, *SinkVtbl, *RtStreamVtbl;
    LONG References, StreamCalls;
    PC_PORT *Port;
    KSPIN_LOCK Lock;
    IFACE *Stream, *Dma;
    GROUP *Group;
    int Closed, Removed, TimerArmed, TimerPending;
    WORK_QUEUE_ITEM CloseWork;
    PDEVICE_OBJECT CloseDevice;
    PVOID RtMdl, Clock;
#ifdef PORTCLS_REVIEW
    PKSDATAFORMAT Format;
#else
    PVOID Format;
#endif
    ULONG PinId, RtSize, Queued, Underruns, Overruns;
    int State;
    LIST_ENTRY PortLink, DeviceLink;
    KTIMER Timer;
    KDPC TimerDpc;
#ifdef PORTCLS_REVIEW
    int Cleaned, Capture, MidiTimed, Revoking, Stopping, FormatGate;
    ULONG FrameSize, BufferSize, RtOffset, MidiSub, MapCount;
    PUCHAR Buffer;
    LIST_ENTRY Packets;
    struct { PVOID Tag; struct PC_PACKET *Packet; ULONG Length; } Map[4];
    ULONGLONG Released, Mapped;
#endif
} PC_PIN;

#define PC_PIN_FROM_SINK(p) CONTAINING_RECORD(p, PC_PIN, SinkVtbl)
#define PC_PIN_FROM_STREAM(p) CONTAINING_RECORD(p, PC_PIN, PciStreamVtbl)
#define PC_PIN_FROM_RT(p) CONTAINING_RECORD(p, PC_PIN, RtStreamVtbl)
#define PC_PORT_FROM_SINK(p) CONTAINING_RECORD(p, PC_PORT, SinkVtbl)

static const GUID unknown = {0, 0, 0, {0}};
static const GUID IID_IServiceSink = {1, 0, 0, {0}};
static const GUID IID_IPortWavePciStream = {2, 0, 0, {0}};
static const GUID iidRt = {0x1809ce5a, 0x64bc, 0x4e62, {0xbd, 0x7d, 0x95, 0xbc, 0xe4, 0x3d, 0xe3, 0x93}};
static const GUID unsupported = {3, 0, 0, {0}};

static PC_PIN pinStorage;
static PC_PORT portStorage;
static FILE_OBJECT file;
static PVOID sinkStorage, clockStorage;
static unsigned clockFrees, positionReads, positionEvents;
static unsigned pinFrees, sinkFrees, portFrees, streamReleases, serviceCalls, groupReleases;
static KIRQL irql;
static int closeDuringService, servicing;
static WORK_QUEUE_ITEM *queuedWork;
static PSERVICESINK raceSink;
static PPORTWAVEPCISTREAM miniportReference;
#ifdef PORTCLS_REVIEW
static int reviewMode;
static unsigned failAllocation;
#endif

static LONG WhInterlockedAdd(LONG *count, LONG add) { return *count += add; }
static int PcGuidEqual(REFIID a, REFIID b) { return memcmp(a, b, sizeof(*a)) == 0; }
static int PcIsUnknown(REFIID id) { return PcGuidEqual(id, &unknown); }
static void WhFree(PVOID memory)
{
    if (memory == &pinStorage) {
        assert(++pinFrees == 1);
        memset(memory, 0xa5, sizeof(pinStorage));
    } else if (memory == &portStorage) {
        assert(++portFrees == 1);
        memset(memory, 0xa5, sizeof(portStorage));
    } else if (memory && memory == clockStorage) {
        ++clockFrees;
        free(memory);
        clockStorage = NULL;
#ifdef PORTCLS_REVIEW
    } else if (reviewMode && memory != sinkStorage) {
        free(memory);
#endif
    } else if (memory) {
        assert(memory == sinkStorage);
        assert(++sinkFrees == 1);
    }
}
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    assert(!*lock);
    *lock = 1;
    *old = irql;
    irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    assert(*lock);
    *lock = 0;
    irql = old;
}
#define KeGetCurrentIrql() (irql)
#ifdef PORTCLS_CURRENT
static void ExQueueWorkItem(WORK_QUEUE_ITEM *work, int queue)
{
    assert(!queuedWork && irql == DISPATCH_LEVEL && queue == DelayedWorkQueue);
    queuedWork = work;
}
#endif
static int KeCancelTimer(KTIMER *timer)
{
    int armed = timer->Armed;
    timer->Armed = 0;
    return armed;
}
static void KeSetTimer(KTIMER *timer, LARGE_INTEGER due, PKDPC dpc)
{
    assert(due.QuadPart < 0);
    timer->Dpc = dpc;
    timer->Armed = 1;
}
static void KeInitializeDpc(PKDPC dpc, DPC_ROUTINE routine, PVOID context)
{
    dpc->Routine = routine;
    dpc->Context = context;
    dpc->Queued = 0;
}
#define KeRemoveQueueDpc(dpc) ((dpc)->Queued = 0)
#define ObReferenceObjectByPointer(dev, access, type, mode) STATUS_SUCCESS
#define ObDereferenceObject(dev) ((void)(dev))
static void WhLog(const char *format, ...) { (void)format; }
#define RemoveEntryList(entry) ((void)(entry))
#define PcDisableFileEvents(file) ((void)(file))
static PVOID WhAlloc(int pool, size_t bytes)
{
#ifdef PORTCLS_REVIEW
    if (reviewMode) {
        if (failAllocation && !--failAllocation) return NULL;
        return calloc(1, bytes);
    }
#endif
    assert(pool == NonPagedPool && !clockStorage);
    return clockStorage = calloc(1, bytes);
}
static LARGE_INTEGER KeQueryPerformanceCounter(LARGE_INTEGER *frequency)
{
    LARGE_INTEGER counter = { 9 };
    frequency->QuadPart = 10000000;
    return counter;
}
#define PcAllocatorClose(allocator) ((void)(allocator))
/* The mixer's part (pcmix_test.c): no create here is one of its clients. */
#define PcMixClose(client) ((void)(client))
#define PcMixCleanup(client) ((void)(client))
#define PcMixCreate(port, mode, connect, file, status) 0
#define setState(pin, state) ((void)(pin), (void)(state))
#define cancelPackets(pin, status) ((void)(pin), (void)(status))
#define cyclicUpdate(pin) ((void)(pin))
#define midiUpdate(pin) ((void)(pin))
#define midiServicePins(port) ((void)(port))
#ifdef PORTCLS_CLOCK_HOLD
#define PcCheckPositionEvents(pin, position, rate) ((void)(pin), (void)(position), (void)(rate), (void)++positionEvents)
#else
#define PcCheckPositionEvents(pin, clock, position, rate) ((void)(pin), (void)(clock))
#endif
static ULONGLONG pinPosition(PC_PIN *pin)
{
    assert(pin == &pinStorage && !pinFrees && pin->Stream);
    ++positionReads;
    return 40;
}
#ifndef PORTCLS_CURRENT
#define PcPinPosition(pin) pinPosition(pin)
#endif
static ULONG PcPinByteRate(PC_PIN *pin)
{
#ifdef PORTCLS_REVIEW
    if (reviewMode) return 100;
#endif
    assert(pin == &pinStorage && !pinFrees);
    return 100;
}

#ifdef PORTCLS_CURRENT
static void NTAPI finishPinClose(PVOID context);
#endif
#include "portcls_lifetime_source.h"

#ifdef PORTCLS_REVIEW
#define REVIEW_VTABLE_FIELDS , NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
#else
#define REVIEW_VTABLE_FIELDS
#endif
static const VTABLE sinkVtbl = { pinSinkQuery, pinSinkAddRef, pinSinkRelease, pinSinkService, NULL REVIEW_VTABLE_FIELDS };
static const VTABLE testPortSinkVtbl = { portSinkQuery, portSinkAddRef, portSinkRelease, portSinkService, NULL REVIEW_VTABLE_FIELDS };
static const VTABLE pciVtbl = { pciStreamQuery, pciStreamAddRef, pciStreamRelease, NULL, NULL REVIEW_VTABLE_FIELDS };
static const VTABLE rtVtbl = { rtQuery, rtAddRef, rtRelease, NULL, NULL REVIEW_VTABLE_FIELDS };

static ULONG releaseStream(IFACE *iface)
{
    (void)iface;
    assert(!servicing && !pinFrees && streamReleases == 0);
    ++streamReleases;
    if (miniportReference) miniportReference->lpVtbl->Release(miniportReference);
    return 0;
}

static void groupRemove(GROUP *group, PSERVICESINK sink)
{
    assert(group->Member == sink);
    sink->lpVtbl->Release(sink);
    group->Member = NULL;
}

static ULONG groupRelease(GROUP *group)
{
    assert(!group->Member && !groupReleases);
    ++groupReleases;
    return 0;
}

static const GROUP_VTABLE groupVtbl = { groupRemove, groupRelease
#ifdef PORTCLS_REVIEW
    , NULL
#endif
};
static GROUP serviceGroup = { &groupVtbl, NULL };

static void serviceStream(IFACE *iface)
{
    (void)iface;
    assert(!servicing && !streamReleases && !pinFrees);
    ++serviceCalls;
    if (closeDuringService) {
        servicing = 1;
        irql = PASSIVE_LEVEL;
        assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
        irql = DISPATCH_LEVEL;
        assert(!streamReleases && !groupReleases && !pinFrees);
        raceSink->lpVtbl->Service(raceSink);
        assert(serviceCalls == 1);
        servicing = 0;
    }
}

static const VTABLE miniVtbl = { NULL, NULL, releaseStream, serviceStream, NULL REVIEW_VTABLE_FIELDS };
static IFACE miniStream = { &miniVtbl };
#if PIN_RUNDOWN
static PC_PORT_SINK portSink;
#endif

static PC_PIN *openPin(ULONG kind)
{
    PC_PIN *pin = &pinStorage;
    portStorage.References = 2;
    portStorage.Instances[0] = 1;
    portStorage.Kind = kind;
    portStorage.SinkVtbl = &testPortSinkVtbl;
#if PIN_RUNDOWN
    portStorage.Sink = &portSink;
    portSink.Vtbl = &testPortSinkVtbl;
    portSink.Port = &portStorage;
    portSink.References = 1;
    sinkStorage = &portSink;
    pin->CloseWork.Worker = finishPinClose;
    pin->CloseWork.Context = pin;
#endif
    pin->Type = PC_OBJ_PIN;
    pin->References = 1;
    pin->StreamCalls = 1;
    pin->Port = &portStorage;
    pin->Stream = &miniStream;
    pin->SinkVtbl = &sinkVtbl;
    pin->PciStreamVtbl = &pciVtbl;
    pin->RtStreamVtbl = &rtVtbl;
    KeInitializeDpc(&pin->TimerDpc, pinTimer, pin);
    file.FsContext = pin;
    return pin;
}

static void queryReference(IFACE *iface, REFIID id)
{
    PVOID result = iface;
    assert(iface->lpVtbl->QueryInterface(iface, &unsupported, &result) == STATUS_NOINTERFACE);
    assert(!result);
    assert(iface->lpVtbl->QueryInterface(iface, id, &result) == STATUS_SUCCESS);
    assert(result == iface);
    assert(iface->lpVtbl->AddRef(iface) == 3);
    assert(iface->lpVtbl->Release(iface) == 2);
    assert(iface->lpVtbl->Release(iface) == 1);
    assert(iface->lpVtbl->QueryInterface(iface, &unknown, &result) == STATUS_SUCCESS);
    assert(result == iface);
}

static void runTimer(PC_PIN *pin)
{
    PKDPC dpc = pin->Timer.Dpc;
    if (dpc && (pin->Timer.Armed || dpc->Queued)) {
        pin->Timer.Armed = dpc->Queued = 0;
        irql = DISPATCH_LEVEL;
        dpc->Routine(dpc, dpc->Context, NULL, NULL);
        irql = PASSIVE_LEVEL;
    }
}

static void interfaceClose(const char *kind, int queryOnly)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
    IFACE *iface;
    REFIID id;
    if (!strcmp(kind, "sink")) {
        iface = (IFACE *)&pin->SinkVtbl;
        id = &IID_IServiceSink;
    } else if (!strcmp(kind, "pci")) {
        iface = (IFACE *)&pin->PciStreamVtbl;
        id = &IID_IPortWavePciStream;
    } else {
        iface = (IFACE *)&pin->RtStreamVtbl;
        id = &iidRt;
    }
    if (queryOnly) {
        queryReference(iface, id);
        assert(iface->lpVtbl->Release(iface) == 1);
        return;
    }
    assert(iface->lpVtbl->AddRef(iface) == 2);
    assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
    runTimer(pin);
    assert(!pinFrees && streamReleases == 1);
    queryReference(iface, id);
    assert(iface->lpVtbl->Release(iface) == 1);
    assert(iface->lpVtbl->Release(iface) == 0);
    assert(pinFrees == 1);
}

static void standaloneSink(void)
{
    IFACE *sink;
    openPin(PC_PORT_WAVEPCI);
#if PIN_RUNDOWN
    sink = (IFACE *)portStorage.Sink;
#else
    portStorage.References = 1;
    sink = (IFACE *)&portStorage.SinkVtbl;
#endif
    queryReference(sink, &IID_IServiceSink);
    assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
    serviceGroup.Member = sink;
    portStorage.Group = &serviceGroup;
    assert(sink->lpVtbl->AddRef(sink) == 3);
    assert(portRelease((PPORT)&portStorage) == 0);
    assert(portFrees == 1 && groupReleases == 1 && !sinkFrees);
    sink->lpVtbl->Service(sink);
    assert(!serviceCalls);
    assert(sink->lpVtbl->Release(sink) == 0);
    assert(sinkFrees == 1);
}

static void serviceClose(void)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
    WORK_QUEUE_ITEM *work;
    raceSink = (IFACE *)&pin->SinkVtbl;
    assert(raceSink->lpVtbl->AddRef(raceSink) == 2);
    serviceGroup.Member = raceSink;
    pin->Group = &serviceGroup;
    pin->State = KSSTATE_RUN;
    assert(raceSink->lpVtbl->AddRef(raceSink) == 3);
    miniportReference = (IFACE *)&pin->PciStreamVtbl;
    assert(miniportReference->lpVtbl->AddRef(miniportReference) == 4);
    closeDuringService = 1;
    irql = DISPATCH_LEVEL;
    raceSink->lpVtbl->Service(raceSink);
    irql = PASSIVE_LEVEL;
    assert(serviceCalls == 1 && !streamReleases && !pinFrees);
    work = queuedWork;
    assert(work);
    queuedWork = NULL;
    work->Worker(work->Context);
    assert(streamReleases == 1 && groupReleases == 1 && !pinFrees);
    assert(raceSink->lpVtbl->Release(raceSink) == 0);
    assert(pinFrees == 1);
}

static void timerClose(int expired)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
#if PIN_RUNDOWN
    pinStartTimer(pin);
#else
    LARGE_INTEGER due;
    due.QuadPart = -100000;
    KeSetTimer(&pin->Timer, due, &pin->TimerDpc);
#endif
    if (expired) {
        pin->Timer.Armed = 0;
        pin->TimerDpc.Queued = 1;
    }
    assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
    assert(streamReleases == 1);
    if (expired) {
        assert(!pinFrees && pin->TimerDpc.Queued && pin->TimerDpc.Routine == pinTimer);
        runTimer(pin);
    }
    assert(pinFrees == 1);
}

static void clockClose(const char *order)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
    FILE_OBJECT clockFile = { NULL, NULL };
    LONGLONG system;
    assert(PcClockCreate(pin, &clockFile) == STATUS_SUCCESS);
    if (!strcmp(order, "clock-before-pin")) {
        assert(pin->References == 2);
        assert(PcObjectClose(NULL, &clockFile) == STATUS_SUCCESS);
        assert(clockFrees == 1 && pin->References == 1 && !pin->Clock && !pinFrees);
        assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
    } else {
        if (!strcmp(order, "clock-time-after-close")) {
            assert(fnTime(&clockFile) == 4000000 && positionReads == 1);
            assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
            assert(fnTime(&clockFile) == 0);
            assert(fnCorrelated(&clockFile, &system) == 0 && system == 9);
            assert(positionReads == 1);
        } else assert(PcObjectClose(NULL, &file) == STATUS_SUCCESS);
        assert(!pinFrees && streamReleases == 1 && pin->References == 1);
        assert(((PC_CLOCK *)clockFile.FsContext)->Pin == pin);
        assert(PcObjectClose(NULL, &clockFile) == STATUS_SUCCESS);
    }
    assert(pinFrees == 1 && clockFrees == 1 && streamReleases == 1 && !queuedWork);
}

#ifdef PORTCLS_REVIEW
#define STATUS_UNSUCCESSFUL (-6)
#define STATUS_DEVICE_REMOVED (-7)
#define STATUS_NOT_SUPPORTED (-8)
#define STATUS_INVALID_DEVICE_REQUEST (-9)
#define STATUS_INVALID_BUFFER_SIZE (-10)
#define STATUS_INVALID_PARAMETER (-11)
#define STATUS_SHARING_VIOLATION (-12)
#define STATUS_INVALID_USER_BUFFER (-13)
#define STATUS_NOT_FOUND (-15)
#define MDL_PAGES_LOCKED 2
#define MmCached 1
#define NormalPagePriority 0
typedef int LOCK_OPERATION, KPROCESSOR_MODE;
#define STATUS_PENDING 1
#define KSSTATE_PAUSE 2
#define KSPIN_DATAFLOW_OUT 2
#define PAGE_SIZE 4096
#define IO_SOUND_INCREMENT 1
#define KSEVENT_CONNECTION_ENDOFSTREAM 1
#define KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM 1
#define MmNonCached 0
#define IoReadAccess 0
#define IoWriteAccess 1
#define WhCopy memmove
#define ExFreePool free
#define KsValidateConnectRequest validateConnect
#define PcRtStreamVtbl rtVtbl
#define pinSinkVtbl sinkVtbl
#define pciStreamVtbl pciVtbl
typedef int MEMORY_CACHING_TYPE;
typedef VTABLE IPortWavePciStreamVtbl;
typedef IFACE *PMINIPORTWAVERT, *PMINIPORTMIDISTREAM, *PMINIPORTWAVECYCLIC, *PMINIPORTWAVECYCLICSTREAM;
typedef IFACE *PPORTWAVEPCI, *PPORTWAVECYCLIC, *PPORTWAVERT, *PPORTMIDI, *PPORTTOPOLOGY;
typedef IFACE *PMINIPORT, *PMINIPORTTOPOLOGY;
typedef GROUP *PSERVICEGROUP;
typedef PVOID PRESOURCELIST;
typedef int KSSTATE;
typedef struct { PVOID Output; ULONG OutputLength; } PC_REQUEST;
typedef struct { ULONGLONG QuadPart; } PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;
#define PAGE_SHIFT 12
#define PC_MAX_MAPPINGS 4
#define PC_MAX_PINS 1
#define KSPROPERTY_CONNECTION_STATE 0
#define KSPROPERTY_CONNECTION_DATAFORMAT 1
#define STATUS_BUFFER_TOO_SMALL (-14)
#define IO_NO_INCREMENT 0
#define Executive 0
static const GUID IID_IMiniportWavePci = {10, 0, 0, {0}};
static const GUID IID_IMiniportWaveCyclic = {11, 0, 0, {0}};
static const GUID iidMiniportMidi = {12, 0, 0, {0}};
static const GUID iidMiniportWaveRT = {13, 0, 0, {0}};
static const GUID IID_IMiniportTopology = {14, 0, 0, {0}};
typedef struct {
    ULONG Size, DataUsed, FrameExtent, OptionsFlags;
    PVOID Data;
} KSSTREAM_HEADER, *PKSSTREAM_HEADER;
typedef struct {
    struct {
        struct {
            ULONG OutputBufferLength, InputBufferLength;
            PVOID Type3InputBuffer;
        } DeviceIoControl;
    } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
typedef void (*CANCEL_ROUTINE)(PDEVICE_OBJECT, PIRP);
struct IRP {
    struct { struct { LIST_ENTRY ListEntry; PVOID DriverContext[4]; } Overlay; } Tail;
    struct { NTSTATUS Status; ULONG Information; } IoStatus;
    CANCEL_ROUTINE CancelRoutine;
    BOOLEAN Cancel;
    KIRQL CancelIrql;
    int RequestorMode, Completed;
    PVOID UserBuffer;
};
typedef struct PC_PACKET {
    LIST_ENTRY Link;
    PIRP Irp;
    PKSSTREAM_HEADER Header;
    PMDL Mdl;
    PVOID Mapping;
    PUCHAR System;
    ULONG Length, Offset, Done;
    LONG Mappings;
    ULONGLONG StartPosition;
    BOOLEAN Kept;
} PC_PACKET;
typedef struct {
    LONG Packets;
    ULONG HeaderBytes;
    PVOID UserHeaders, MappedHeaders, HeaderMapping;
    PKSSTREAM_HEADER Headers;
    PMDL HeaderMdl;
    PC_PIN *Pin;
    NTSTATUS Status;
    BOOLEAN Capture, EndOfStream, CancelRegistered, CancelFinished, CompletionDeferred, Kept;
} PC_IRP;
typedef struct { PC_IRP Info; PC_PACKET Packet; BOOLEAN Played; } PC_KEPT;

static void InitializeListHead(LIST_ENTRY *head) { head->Flink = head->Blink = head; }
static int IsListEmpty(LIST_ENTRY *head) { return head->Flink == head; }
static void InsertTailList(LIST_ENTRY *head, LIST_ENTRY *entry)
{
    entry->Flink = head;
    entry->Blink = head->Blink;
    head->Blink->Flink = entry;
    head->Blink = entry;
}
#undef RemoveEntryList
static void RemoveEntryList(LIST_ENTRY *entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
}
static LIST_ENTRY *RemoveHeadList(LIST_ENTRY *head)
{
    LIST_ENTRY *entry = head->Flink;
    RemoveEntryList(entry);
    return entry;
}
#define KeInitializeEvent(event, type, signaled) (*(event) = (signaled))
#define KeInitializeSpinLock(lock) (*(lock) = 0)
#define KeInitializeTimer(timer) ((timer)->Armed = 0)
#define ExInitializeWorkItem(work, fn, value) ((work)->Worker = (fn), (work)->Context = (value))
#define KeRaiseIrql(level, old) (*(old) = irql, irql = (level))
#define KeLowerIrql(level) (irql = (level))
#define PcSignalEvents(pin, set, id) ((void)(pin))
#define mappingAvailable(pin) ((void)(pin))

static MDL audioMdl;
static unsigned char buffer[4096];
static LONG dmaRefs;
static unsigned bufferFrees;
static unsigned mdlLive, mdlLocked, mdlMapped, probeCalls, mapCalls, failProbe, failMap;
static int rtFailure, reenterCreate, cleanupDuringWrite;
static PC_FILTER creatingFilter;
static PIRP cancelDuringRelease;
static KSPIN_LOCK cancelLock;
static const PCPIN_DESCRIPTOR pinDescriptor = { 1 };
static PCFILTER_DESCRIPTOR filterDescriptor = { &pinDescriptor, 1, sizeof(pinDescriptor) };
static DEVICE device;

static NTSTATUS validateConnect(PIRP irp, ULONG count, KSPIN_DESCRIPTOR *pins, PKSPIN_CONNECT *connect)
{
    PKSDATAFORMAT format;
    (void)irp; (void)count; (void)pins;
    *connect = calloc(1, sizeof(**connect) + sizeof(*format));
    assert(*connect);
    format = (PKSDATAFORMAT)(*connect + 1);
    format->FormatSize = sizeof(*format);
    return STATUS_SUCCESS;
}
static PVOID PcRtBufferAddress(PMDL mdl) { assert(mdl == &audioMdl); return buffer; }
static PMDL allocateMdl(PVOID address)
{
    PMDL mdl = calloc(1, sizeof(*mdl));
    assert(mdl);
    mdl->Address = address;
    mdl->ByteOffset = (ULONG_PTR)address & (PAGE_SIZE - 1);
    ++mdlLive;
    return mdl;
}
static void probePages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    (void)mode; (void)operation;
    if (++probeCalls != failProbe) { mdl->MdlFlags = MDL_PAGES_LOCKED; ++mdlLocked; }
}
static PVOID mapPages(PMDL mdl)
{
    assert(mdl->MdlFlags & MDL_PAGES_LOCKED);
    if (++mapCalls == failMap) return NULL;
    ++mdlMapped;
    return mdl->Address;
}
static void MmUnmapLockedPages(PVOID mapping, PMDL mdl)
{
    assert(mapping == mdl->Address && mdlMapped);
    --mdlMapped;
}
static void MmUnlockPages(PMDL mdl)
{
    assert((mdl->MdlFlags & MDL_PAGES_LOCKED) && mdlLocked);
    --mdlLocked;
    mdl->MdlFlags = 0;
}
static void IoFreeMdl(PMDL mdl)
{
    assert(mdlLive && !mdl->MdlFlags);
    --mdlLive;
    free(mdl);
}
#define IoAllocateMdl(addr, size, secondary, charge, irp) ((void)(size), allocateMdl(addr))
#define KeReleaseSpinLockFromDpcLevel(lock) KeReleaseSpinLock(lock, DISPATCH_LEVEL)
#define KeAcquireSpinLockAtDpcLevel(lock) do { KIRQL old; KeAcquireSpinLock(lock, &old); } while (0)
#if defined(WK_PCLIB) || !defined(PORTCLS_CONTRACTS)
#define MmProbeAndLockPages(mdl, mode, access) probePages(mdl, mode, access)
#define MmMapLockedPages(mdl, mode) mapPages(mdl)
#else
#define WhStreamProbeAndLock(mdl, mode, access) probePages(mdl, mode, access)
static PVOID safeMapMock(PMDL mdl, int mode, int cache, PVOID base, ULONG bugcheck, ULONG priority)
{
    (void)mode; (void)cache; (void)base; (void)priority;
    assert(!bugcheck);
    return mapPages(mdl);
}
#define WhResolveImport(module, name) safeMapMock
#endif
static void IoCompleteRequest(PIRP irp, int boost)
{
    assert(!pinStorage.Lock && !cancelLock && boost == IO_SOUND_INCREMENT && !irp->Completed);
    irp->Completed = TRUE;
}
static CANCEL_ROUTINE IoSetCancelRoutine(PIRP irp, CANCEL_ROUTINE routine)
{
    CANCEL_ROUTINE old = irp->CancelRoutine;
    irp->CancelRoutine = routine;
    return old;
}
static void IoAcquireCancelSpinLock(KIRQL *old) { KeAcquireSpinLock(&cancelLock, old); }
#undef cancelPackets
static void cancelPackets(PC_PIN *pin, NTSTATUS status);
static void IoReleaseCancelSpinLock(KIRQL old)
{
    KeReleaseSpinLock(&cancelLock, old);
    if (cancelDuringRelease) {
        PIRP irp = cancelDuringRelease;
        cancelDuringRelease = NULL;
        cancelPackets(&pinStorage, STATUS_SUCCESS);
        assert(!irp->Completed);
    }
}
static void PcObjectCleanup(PFILE_OBJECT fileObject);
static void IoMarkIrpPending(PIRP irp)
{
    (void)irp;
    if (cleanupDuringWrite) PcObjectCleanup(&file);
}

#include "../host/pcpacket.h"
static unsigned formatCalls, stateCalls, descriptions;
#undef setState
static NTSTATUS setState(PC_PIN *pin, KSSTATE state)
{
    ++stateCalls;
    pin->State = state;
    return STATUS_SUCCESS;
}
static DEVICE *PcDeviceFromFdo(PDEVICE_OBJECT fdo) { return fdo; }
static void describe(PC_PORT *port) { assert(port->Description); ++descriptions; }
#ifdef PORTCLS_CONTRACTS
static void KeSetEvent(int *event, int boost, int wait) { (void)boost; (void)wait; *event = 1; }
static void WhWaitForSingleObject(int *event, int reason, int mode, int alert, PVOID timeout)
{ (void)reason; (void)mode; (void)alert; (void)timeout; assert(*event); *event = 0; }
#endif
static NTSTATUS value(PC_REQUEST *r, PVOID data, ULONG size)
{
    if (size > r->OutputLength) return STATUS_BUFFER_TOO_SMALL;
    memcpy(r->Output, data, size);
    return STATUS_SUCCESS;
}
#include "portcls_review_source.h"

static ULONG dmaAddRef(IFACE *iface) { (void)iface; return ++dmaRefs; }
static ULONG dmaRelease(IFACE *iface) { (void)iface; assert(dmaRefs > 0); return --dmaRefs; }
static PUCHAR dmaAddress(IFACE *iface) { (void)iface; return buffer; }
static ULONG dmaSize(IFACE *iface) { (void)iface; return sizeof(buffer); }
static ULONG notificationFreq(IFACE *iface, ULONG ms, PULONG frame)
{
    (void)iface; (void)ms;
    *frame = 0;
    return 0;
}
static NTSTATUS allocateAudioBuffer(IFACE *iface, ULONG want, PMDL *mdl, PULONG actual,
                                   PULONG offset, int *cache)
{
    (void)iface; (void)want; (void)offset; (void)cache;
    *mdl = &audioMdl;
    *actual = rtFailure == 2 ? 0 : sizeof(buffer);
    return rtFailure == 1 ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
static void freeAudioBuffer(IFACE *iface, PVOID mdl, ULONG actual)
{
    (void)iface;
    assert(mdl == &audioMdl && actual == (rtFailure == 2 ? 0 : sizeof(buffer)) && !streamReleases);
    ++bufferFrees;
}
static const VTABLE dmaVtbl = {
    NULL, dmaAddRef, dmaRelease, NULL, NULL, NULL, NULL, dmaAddress, dmaSize, NULL, NULL, NULL, NULL, NULL
};
static IFACE dma = { &dmaVtbl };
static const VTABLE createStreamVtbl = {
    NULL, NULL, releaseStream, NULL, freeAudioBuffer, NULL, allocateAudioBuffer, NULL, NULL, notificationFreq, NULL, NULL, NULL, NULL
};
static IFACE createStream = { &createStreamVtbl };

static NTSTATUS newStream(IFACE *iface, IFACE **stream, ...)
{
    va_list args;
    (void)iface;
    if (reenterCreate == 1) {
        FILE_OBJECT second = { NULL, NULL };
        reenterCreate = 2;
        assert(PcPinCreate(&creatingFilter, NULL, &second) == STATUS_UNSUCCESSFUL);
        assert(!second.FsContext && portStorage.Instances[0] == 1);
        return STATUS_UNSUCCESSFUL;
    }
    if (reenterCreate == 2) return STATUS_INVALID_PARAMETER;
    *stream = &createStream;
    if (portStorage.Kind == PC_PORT_WAVECYCLIC) {
        va_start(args, stream);
        (void)va_arg(args, PVOID);
        (void)va_arg(args, int);
        (void)va_arg(args, ULONG);
        (void)va_arg(args, int);
        (void)va_arg(args, PKSDATAFORMAT);
        *va_arg(args, IFACE **) = &dma;
        va_end(args);
        dmaAddRef(&dma);
    }
    return STATUS_SUCCESS;
}
static const VTABLE createMiniportVtbl = { NULL, NULL, NULL, NULL, NULL, newStream, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL };
static IFACE createMiniport = { &createMiniportVtbl };

static void checkCreate(const char *name)
{
    int isRt = !strcmp(name, "rt-buffer-failure") || !strcmp(name, "rt-buffer-empty");
    openPin(isRt ? PC_PORT_WAVERT : PC_PORT_WAVECYCLIC);
    portStorage.Instances[0] = 0;
    portStorage.Device = &device;
    InitializeListHead(&device.Pins);
    portStorage.Description = &filterDescriptor;
    portStorage.Miniport = &createMiniport;
    creatingFilter.Port = &portStorage;
    file.FsContext = NULL;
    if (!strcmp(name, "instance-reservation")) {
        reenterCreate = 1;
        assert(PcPinCreate(&creatingFilter, NULL, &file) == STATUS_UNSUCCESSFUL);
        assert(!file.FsContext && portStorage.Instances[0] == 0);
    } else if (!strcmp(name, "pin-allocation-failure") || !strcmp(name, "format-allocation-failure")) {
        failAllocation = !strcmp(name, "pin-allocation-failure") ? 1 : 2;
        assert(PcPinCreate(&creatingFilter, NULL, &file) == STATUS_INSUFFICIENT_RESOURCES);
        assert(!file.FsContext && portStorage.Instances[0] == 0);
    } else if (isRt) {
        /* A failed allocation is not freed; an empty one is freed once. */
        rtFailure = !strcmp(name, "rt-buffer-failure") ? 1 : 2;
        assert(PcPinCreate(&creatingFilter, NULL, &file) ==
               (rtFailure == 1 ? STATUS_UNSUCCESSFUL : STATUS_INSUFFICIENT_RESOURCES));
        assert(!file.FsContext && bufferFrees == (rtFailure == 1 ? 0u : 1u) && streamReleases == 1);
        assert(portStorage.Instances[0] == 0);
    } else {
        dmaRefs = 1;                  /* miniport's reference */
        assert(PcPinCreate(&creatingFilter, NULL, &file) == STATUS_SUCCESS);
        assert(dmaRefs == 2);
        PcObjectClose(NULL, &file);
        assert(dmaRefs == 1 && streamReleases == 1 && portStorage.Instances[0] == 0);
    }
}

static void checkStreamIo(const char *name)
{
    PC_PIN *pin = openPin(PC_PORT_WAVECYCLIC);
    KSSTREAM_HEADER header = { sizeof(header), 4, 4, 0, buffer };
    IRP irp;
    IO_STACK_LOCATION stack;
    int normal = !strcmp(name, "completion-only");
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    InitializeListHead(&pin->Packets);
    irp.UserBuffer = &header;
    stack.Parameters.DeviceIoControl.OutputBufferLength = sizeof(header);
    cleanupDuringWrite = !strcmp(name, "cleanup-write");
    assert(pinBeginCall(pin));
    assert(streamIo(pin, &irp, &stack, TRUE) == STATUS_PENDING);
    pinEndCall(pin);
    if (normal) {
        assert(!irp.Completed && irp.CancelRoutine);
        cancelPackets(pin, STATUS_SUCCESS);
        assert(!irp.CancelRoutine);
    } else if (!cleanupDuringWrite) {
        CANCEL_ROUTINE cancel;
        assert(!irp.Completed && pin->References == 2);
        IoAcquireCancelSpinLock(&irp.CancelIrql);
        irp.Cancel = TRUE;
        cancel = IoSetCancelRoutine(&irp, NULL);
        assert(cancel);
        if (!strcmp(name, "cancel-handoff")) cancelDuringRelease = &irp;
        cancel(NULL, &irp);
    }
    assert(irp.Completed && irp.IoStatus.Status == (normal ? STATUS_SUCCESS : STATUS_CANCELLED));
    assert(pin->References == 1 && IsListEmpty(&pin->Packets));
}

static void checkProbe(int mapFailure)
{
    static KSSTREAM_HEADER headers[2];
    PC_PIN *pin = openPin(PC_PORT_WAVECYCLIC);
    IRP irp;
    IO_STACK_LOCATION stack;
    unsigned i;
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    InitializeListHead(&pin->Packets);
    for (i = 0; i < 2; ++i) {
        headers[i].Size = sizeof(headers[i]);
        headers[i].DataUsed = headers[i].FrameExtent = 4;
        headers[i].Data = buffer;
    }
    irp.UserBuffer = headers;
    irp.RequestorMode = 1;
    stack.Parameters.DeviceIoControl.OutputBufferLength = sizeof(headers);
    if (mapFailure) failMap = 3;
    else failProbe = 1;
    assert(streamIo(pin, &irp, &stack, TRUE) ==
           (mapFailure ? STATUS_INSUFFICIENT_RESOURCES : STATUS_INVALID_USER_BUFFER));
    assert(!mdlLive && !mdlLocked && !mdlMapped && IsListEmpty(&pin->Packets));
    assert(!irp.Completed && !irp.CancelRoutine && pin->References == 1);
    failProbe = failMap = 0;
    assert(streamIo(pin, &irp, &stack, TRUE) == STATUS_PENDING);
    cancelPackets(pin, STATUS_SUCCESS);
    assert(irp.Completed && !mdlLive && !mdlLocked && !mdlMapped);
}

static NTSTATUS initStatus, descriptionStatus;
static ULONG initMiniportRefs = 1;
static ULONG addRefInit(IFACE *iface) { (void)iface; return ++initMiniportRefs; }
static ULONG releaseInit(IFACE *iface)
{
    assert(initMiniportRefs == 2);
    releaseStream(iface);
    return --initMiniportRefs;
}
static NTSTATUS queryInit(IFACE *iface, REFIID id, PVOID *out)
{
    assert(PcGuidEqual(id, &IID_IMiniportWavePci));
    iface->lpVtbl->AddRef(iface);
    *out = iface;
    return STATUS_SUCCESS;
}
static NTSTATUS initMiniport(IFACE *iface, ...)
{
    va_list args;
    PSERVICEGROUP *group;
    va_start(args, iface);
    (void)va_arg(args, PUNKNOWN);
    (void)va_arg(args, PRESOURCELIST);
    (void)va_arg(args, PPORTWAVEPCI);
    group = va_arg(args, PSERVICEGROUP *);
    va_end(args);
    *group = &serviceGroup;
    return initStatus;
}
static NTSTATUS describeMiniport(IFACE *iface, PPCFILTER_DESCRIPTOR *desc)
{
    (void)iface;
    *desc = &filterDescriptor;
    return descriptionStatus;
}
static NTSTATUS setTestFormat(IFACE *iface, PKSDATAFORMAT format)
{
    (void)iface;
    assert(format && readPinRate(&pinStorage) == 12000);
    ++formatCalls;
    return STATUS_SUCCESS;
}
static const VTABLE contractMiniportVtbl = {
    queryInit, addRefInit, releaseInit, serviceStream, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    initMiniport, describeMiniport, setTestFormat
};
static IFACE contractMiniport = { &contractMiniportVtbl };

static void checkInit(void)
{
    /* Init may write its group before returning failure. It stays owned
     * by the port across the XP Init call and must be released on unwind. */
    openPin(PC_PORT_WAVEPCI);
    initStatus = STATUS_INSUFFICIENT_RESOURCES;
    assert(portInit((PPORT)&portStorage, &device, NULL, &contractMiniport, NULL, NULL) == initStatus);
    assert(groupReleases == 1 && streamReleases == 1 && !portStorage.Group && !portStorage.Miniport);
    assert(initMiniportRefs == 1);
    groupReleases = streamReleases = 0;
    initStatus = STATUS_SUCCESS;
    descriptionStatus = STATUS_UNSUCCESSFUL;
    assert(portInit((PPORT)&portStorage, &device, NULL, &contractMiniport, NULL, NULL) == descriptionStatus);
    assert(groupReleases == 1 && streamReleases == 1 && !portStorage.Group && !portStorage.Description);
    assert(initMiniportRefs == 1);
}

static void checkProperty(int format)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
    PC_REQUEST request;
    if (format) {
        KSDATAFORMAT_WAVEFORMATEX sample = {{sizeof(sample)}, {0, 0, 0, 24000}};
        KSDATAFORMAT_WAVEFORMATEX *original = calloc(1, sizeof(*original));
        original->Format.FormatSize = sizeof(*original);
        original->WaveFormatEx.nAvgBytesPerSec = 12000;
        pin->Format = &original->Format;
        pin->FormatGate = 1;
        pin->Stream = &contractMiniport;
        request.Output = &sample;
        request.OutputLength = sizeof(sample);
        failAllocation = 1;
        assert(testPinProperty(pin, &request, KSPROPERTY_CONNECTION_DATAFORMAT, FALSE) == STATUS_INSUFFICIENT_RESOURCES);
        assert(!formatCalls && readPinRate(pin) == 12000);
        assert(testPinProperty(pin, &request, KSPROPERTY_CONNECTION_DATAFORMAT, FALSE) == STATUS_SUCCESS);
        assert(formatCalls == 1 && readPinRate(pin) == 24000);
        free(pin->Format);
    } else {
        KSSTATE target = -1;
        request.Output = &target;
        request.OutputLength = sizeof(target);
        assert(testPinProperty(pin, &request, KSPROPERTY_CONNECTION_STATE, FALSE) == STATUS_INVALID_PARAMETER);
        target = KSSTATE_RUN + 1;
        assert(testPinProperty(pin, &request, KSPROPERTY_CONNECTION_STATE, FALSE) == STATUS_INVALID_PARAMETER);
        assert(!stateCalls && pin->State == KSSTATE_STOP);
        target = KSSTATE_RUN;
        assert(testPinProperty(pin, &request, KSPROPERTY_CONNECTION_STATE, FALSE) == STATUS_SUCCESS);
        assert(stateCalls == 1 && pin->State == KSSTATE_RUN);
    }
}

static ULONG revokeAnswer[3];   /* per tag: 1 revoked, 0 kept by the miniport */
static NTSTATUS revokeStatus;
static int releaseDuringRevoke, revokeCalls;
static NTSTATUS revokeMapping(IFACE *stream, PVOID first, PVOID last, PULONG count)
{
    PHYSICAL_ADDRESS address;
    PVOID virt;
    ULONG bytes, flags;
    PPORTWAVEPCISTREAM iface = (PPORTWAVEPCISTREAM)&pinStorage.PciStreamVtbl;
    ULONG tag;
    (void)stream;
    assert(first >= (PVOID)1 && last <= (PVOID)2 && first <= last && irql == DISPATCH_LEVEL && !pinStorage.Lock);
    assert(pinStorage.Revoking && !pinStorage.Stopping && !pinStorage.Cleaned && !pinStorage.Removed);
    assert(pciGetMapping(iface, (PVOID)3, &address, &virt, &bytes, &flags) == STATUS_NOT_FOUND);
    /* The miniport releases the first mapping while the revocation runs. */
    if (releaseDuringRevoke && !revokeCalls++) assert(pciReleaseMapping(iface, (PVOID)1) == STATUS_SUCCESS);
    *count = 0;
    for (tag = (ULONG)(size_t)first; tag <= (ULONG)(size_t)last; ++tag) *count += revokeAnswer[tag];
    return revokeStatus;
}
static const VTABLE revokeVtbl = {
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, revokeMapping, NULL, NULL, NULL
};
static IFACE revokeStream = { &revokeVtbl };
static void checkRevoke(int concurrent)
{
    PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
    IRP irp, otherIrp;
    PC_IRP *info = calloc(1, sizeof(*info)), otherInfo;
    PC_PACKET *packet = calloc(1, sizeof(*packet)), otherPacket;
    KSSTREAM_HEADER header;
    struct { MDL Mdl; ULONG Frame; } otherMdl;
    PPORTWAVEPCISTREAM iface = (PPORTWAVEPCISTREAM)&pin->PciStreamVtbl;
    memset(&irp, 0, sizeof(irp));
    memset(&otherIrp, 0, sizeof(otherIrp));
    memset(&otherInfo, 0, sizeof(otherInfo));
    memset(&otherPacket, 0, sizeof(otherPacket));
    memset(&otherMdl, 0, sizeof(otherMdl));
    InitializeListHead(&pin->Packets);
    pin->Stream = &revokeStream;
    irp.Tail.Overlay.DriverContext[0] = info;
    info->Packets = 1; info->Pin = pin;
    packet->Irp = &irp; packet->Header = &header; packet->Length = packet->Offset = 1024;
    packet->Mappings = 2;
    pin->Map[0].Tag = (PVOID)1; pin->Map[1].Tag = (PVOID)2;
    pin->Map[0].Packet = pin->Map[1].Packet = packet;
    pin->Map[0].Length = pin->Map[1].Length = 512;
    pin->MapCount = 2;
    PcPinAddRef(pin);
    InsertTailList(&pin->Packets, &packet->Link);
    otherIrp.Tail.Overlay.DriverContext[0] = &otherInfo;
    otherPacket.Irp = &otherIrp; otherPacket.System = buffer;
    otherPacket.Length = 256; otherPacket.Mdl = &otherMdl.Mdl;
    InsertTailList(&pin->Packets, &otherPacket.Link);
    revokeCalls = 0;
    if (concurrent == 1) {
        /* Released by the miniport during the revocation, the other revoked. */
        revokeAnswer[1] = 0; revokeAnswer[2] = 1;
        revokeStatus = STATUS_SUCCESS;
        releaseDuringRevoke = 1;
        cancelIrpPackets(pin, &irp);
        releaseDuringRevoke = 0;
        assert(pin->MapCount == 0 && !packet->Mappings && irp.Completed == 1);
        assert(irp.IoStatus.Status == STATUS_CANCELLED);
        return;
    }
    if (concurrent == 2) {
        /* The miniport has committed to releasing the first mapping and
         * revokes the second; the release arrives after the revocation. */
        revokeAnswer[1] = 0; revokeAnswer[2] = 1;
        revokeStatus = STATUS_SUCCESS;
        cancelIrpPackets(pin, &irp);
        assert(pin->MapCount == 1 && pin->Map[0].Tag == (PVOID)1 && packet->Mappings == 1 && !irp.Completed);
        assert(pciReleaseMapping(iface, (PVOID)1) == STATUS_SUCCESS && irp.Completed == 1);
        assert(irp.IoStatus.Status == STATUS_CANCELLED && pin->MapCount == 0);
        return;
    }
    revokeAnswer[1] = revokeAnswer[2] = 1;
    revokeStatus = STATUS_UNSUCCESSFUL;
    cancelIrpPackets(pin, &irp);
    assert(pin->MapCount == 2 && !irp.Completed && !pin->Revoking && !pin->Stopping);
    revokeAnswer[1] = revokeAnswer[2] = 0;
    revokeStatus = STATUS_SUCCESS;
    cancelIrpPackets(pin, &irp);
    assert(pin->MapCount == 2 && !irp.Completed && !pin->Revoking && !pin->Stopping);
    assert(pciReleaseMapping(iface, (PVOID)1) == STATUS_SUCCESS && !irp.Completed);
    assert(pciReleaseMapping(iface, (PVOID)2) == STATUS_SUCCESS && irp.Completed);
    assert(irp.IoStatus.Status == STATUS_CANCELLED && pin->MapCount == 0);
}

#endif
int main(int argc, char **argv)
{
#ifdef PORTCLS_REVIEW
    if (argc == 2) {
        const char *name = argv[1];
        if (!strcmp(name, "wavepci-service-events")) {
            PC_PIN *pin = openPin(PC_PORT_WAVEPCI);
            pin->State = KSSTATE_RUN;
            pinSinkService((PSERVICESINK)&pin->SinkVtbl);
            assert(serviceCalls == 1 && positionEvents == 1);
            pin->State = KSSTATE_PAUSE;
            pinSinkService((PSERVICESINK)&pin->SinkVtbl);
            assert(serviceCalls == 1 && positionEvents == 1);
            return 0;
        }
        if (!strcmp(name, "wavepci-init-group-unwind")) { reviewMode = 1; checkInit(); return 0; }
        if (!strcmp(name, "wavepci-revoke-admission")) { reviewMode = 1; checkRevoke(0); return 0; }
        if (!strcmp(name, "wavepci-revoke-concurrent-release")) { reviewMode = 1; checkRevoke(1); return 0; }
        if (!strcmp(name, "wavepci-revoke-late-release")) { reviewMode = 1; checkRevoke(2); return 0; }
        if (!strcmp(name, "stream-probe-failure") || !strcmp(name, "stream-map-failure")) {
            reviewMode = 1;
            checkProbe(!strcmp(name, "stream-map-failure"));
            return 0;
        }
        if (!strcmp(name, "pin-state-range") || !strcmp(name, "pin-format-timer")) {
            reviewMode = 1;
            checkProperty(!strcmp(name, "pin-format-timer"));
            return 0;
        }
        if (!strcmp(argv[1], "cleanup-write") || !strcmp(argv[1], "cancel-handoff") ||
            !strcmp(argv[1], "cancel-only") || !strcmp(argv[1], "completion-only")) {
            reviewMode = 1;
            checkStreamIo(argv[1]);
            return 0;
        }
        if (!strcmp(argv[1], "instance-reservation") || !strcmp(argv[1], "rt-buffer-failure") ||
            !strcmp(argv[1], "rt-buffer-empty") ||
            !strcmp(argv[1], "cyclic-channel") || !strcmp(argv[1], "pin-allocation-failure") ||
            !strcmp(argv[1], "format-allocation-failure")) {
            reviewMode = 1;
            checkCreate(argv[1]);
            return 0;
        }
    }
#endif
    assert(argc == 2);
    if (!strcmp(argv[1], "port-sink")) standaloneSink();
    else if (!strcmp(argv[1], "service-close")) serviceClose();
    else if (!strcmp(argv[1], "timer-close")) timerClose(1);
    else if (!strcmp(argv[1], "timer-cancel")) timerClose(0);
    else if (strstr(argv[1], "clock")) clockClose(argv[1]);
    else if (!strcmp(argv[1], "sink-query")) interfaceClose("sink", 1);
    else interfaceClose(argv[1], 0);
    return 0;
}
