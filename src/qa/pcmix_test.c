/* The NT host's software mixer and its audio requests (design record 0181,
 * sections 6 and 12), the mixer over the stream path of the port: qa/pcmix_test.py takes the port's
 * functions from host/pcport.c, builds this and runs it.
 *
 * The model kernel checks IRQL and that no spin lock is taken twice; the
 * WaveCyclic model plays its ring as the test's clock runs, the WavePci
 * model the mappings it was given, releasing them in any order asked.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WINWDM_PCINT_H                 /* host/pcint.h and host.h stay out */
#define WINWDM_HOST_H

/* ---------------------------------------------------------- the DDK's part */
#define NTAPI
#define VOID void
#define CONST const
#define FALSE 0
#define TRUE 1
#define IN
#define PASSIVE_LEVEL 0
#define DISPATCH_LEVEL 2
#define PAGE_SIZE 4096
#define PAGE_SHIFT 12
#define IO_NO_INCREMENT 0
#define IO_SOUND_INCREMENT 8
#define STATUS_SUCCESS 0
#define STATUS_PENDING 0x103
#define STATUS_SHARING_VIOLATION ERR(0x43)
#define ERR(n) ((NTSTATUS)(0xc0000000u + (n)))
#define STATUS_UNSUCCESSFUL ERR(1)
#define STATUS_INVALID_PARAMETER ERR(0xd)
#define STATUS_INVALID_DEVICE_REQUEST ERR(0x10)
#define STATUS_MORE_PROCESSING_REQUIRED ERR(0x16)
#define STATUS_BUFFER_TOO_SMALL ERR(0x23)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_INSUFFICIENT_RESOURCES ERR(0x9a)
#define STATUS_INVALID_USER_BUFFER ERR(0xe8)
#define STATUS_CANCELLED ERR(0x120)
#define STATUS_INVALID_BUFFER_SIZE ERR(0x206)
#define STATUS_NOT_FOUND ERR(0x225)
#define STATUS_NO_MATCH ERR(0x272)
#define STATUS_DEVICE_REMOVED ERR(0x2b6)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define CONTAINING_RECORD(p, type, field) ((type *)((char *)(p) - offsetof(type, field)))
#define FIELD_OFFSET(type, field) ((ULONG)offsetof(type, field))

typedef void *PVOID, *HANDLE, *PUNKNOWN, *PPORT;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef uint16_t USHORT, WORD;
typedef int32_t LONG, NTSTATUS;
typedef uint32_t ULONG, *PULONG;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef uintptr_t ULONG_PTR;
typedef int KIRQL, *PKIRQL, KPROCESSOR_MODE, POOL_TYPE, LOCK_OPERATION;
enum { KernelMode, UserMode };
enum { NonPagedPool };
enum { Executive };
enum { IoReadAccess };
enum { NotificationEvent, SynchronizationEvent };
typedef struct { int Held; } KSPIN_LOCK;
typedef struct { int Set; } KEVENT;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER;
typedef struct { ULONGLONG QuadPart; } PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;
typedef struct LIST_ENTRY { struct LIST_ENTRY *Flink, *Blink; } LIST_ENTRY;
typedef struct KDPC KDPC, *PKDPC;
struct KDPC { VOID (*Run)(PKDPC, PVOID, PVOID, PVOID); PVOID Context; KDPC *Next; int Queued; };
typedef struct { int Armed; } KTIMER;
typedef struct { VOID (*Run)(PVOID); PVOID Context; } WORK_QUEUE_ITEM;
typedef struct { ULONG Data1; uint16_t Data2, Data3; unsigned char Data4[8]; } GUID;
typedef struct DEVICE_OBJECT { int StackSize; } *PDEVICE_OBJECT;
typedef struct { PVOID FsContext, FsContext2; } FILE_OBJECT, *PFILE_OBJECT;
typedef struct { PUCHAR Address; ULONG ByteOffset, Bytes; int Kind; } MDL, *PMDL;
typedef struct IRP IRP, *PIRP;
typedef NTSTATUS (*COMPLETION)(PDEVICE_OBJECT, PIRP, PVOID);
typedef VOID (*CANCEL)(PDEVICE_OBJECT, PIRP);
typedef struct {
    UCHAR MajorFunction;
    struct { struct { ULONG IoControlCode, InputBufferLength, OutputBufferLength; PVOID Type3InputBuffer; } DeviceIoControl; } Parameters;
    COMPLETION Routine;
    PVOID Context;
    PFILE_OBJECT FileObject;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
struct IRP {
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
    struct { struct { PVOID DriverContext[4]; LIST_ENTRY ListEntry; } Overlay; } Tail;
    KPROCESSOR_MODE RequestorMode;
    PVOID UserBuffer;
    struct { PVOID SystemBuffer; } AssociatedIrp;
    CANCEL CancelRoutine;
    BOOLEAN Cancel, Pending;
    KIRQL CancelIrql;
    int Location, Completed;
    IO_STACK_LOCATION Stack[1];
};
#define IoGetCurrentIrpStackLocation(irp) (&(irp)->Stack[0])
#define IRP_MJ_DEVICE_CONTROL 14
#define IOCTL_KS_WRITE_STREAM 0x2f8013

static KIRQL irql, highestCompletion;
static int allocations, mappings, locks, mdls;
static BOOLEAN failAllocation;
static KSPIN_LOCK cancelLock;
static KDPC *dpcs;
static ULONG dpcRuns;

static KIRQL KeGetCurrentIrql(void) { return irql; }
static void KeInitializeSpinLock(KSPIN_LOCK *l) { l->Held = 0; }
static void KeAcquireSpinLock(KSPIN_LOCK *l, KIRQL *old)
{
    assert(!l->Held && irql <= DISPATCH_LEVEL);
    l->Held = 1; *old = irql; irql = DISPATCH_LEVEL;
}
static BOOLEAN secondProcessor;        /* a DPC runs on another as soon as it is queued */
static BOOLEAN runOneDpc(void);
static void lowered(KIRQL old)
{
    irql = old;
    if (secondProcessor && !cancelLock.Held && old == PASSIVE_LEVEL) {
        secondProcessor = FALSE;
        while (runOneDpc()) ;
        secondProcessor = TRUE;
    }
}
static void KeReleaseSpinLock(KSPIN_LOCK *l, KIRQL old)
{
    assert(l->Held);
    l->Held = 0;
    lowered(old);
}
static void KeAcquireSpinLockAtDpcLevel(KSPIN_LOCK *l) { assert(!l->Held && irql == DISPATCH_LEVEL); l->Held = 1; }
static void KeReleaseSpinLockFromDpcLevel(KSPIN_LOCK *l) { assert(l->Held); l->Held = 0; }
static void KeRaiseIrql(KIRQL to, KIRQL *old) { *old = irql; irql = to; }
static void KeLowerIrql(KIRQL to) { lowered(to); }
static void IoAcquireCancelSpinLock(KIRQL *old) { KeAcquireSpinLock(&cancelLock, old); }
static void IoReleaseCancelSpinLock(KIRQL old) { KeReleaseSpinLock(&cancelLock, old); }
static void KeInitializeEvent(KEVENT *e, int kind, int set) { (void)kind; e->Set = set; }
static void KeSetEvent(KEVENT *e, int boost, int wait) { (void)boost; (void)wait; e->Set = 1; }
static void KeResetEvent(KEVENT *e) { e->Set = 0; }
static void (*blocked)(void);          /* another processor's work while a thread waits */
static void WhWaitForSingleObject(KEVENT *e, int why, KPROCESSOR_MODE mode, BOOLEAN alert, PVOID time)
{
    (void)why; (void)mode; (void)alert; (void)time;
    assert(irql == PASSIVE_LEVEL);
    if (!e->Set) { assert(blocked); blocked(); }
    assert(e->Set);
    e->Set = 0;
}
static void KeInitializeDpc(PKDPC d, VOID (*run)(PKDPC, PVOID, PVOID, PVOID), PVOID context)
{ d->Run = run; d->Context = context; d->Queued = 0; }
static BOOLEAN KeInsertQueueDpc(PKDPC d, PVOID a, PVOID b)
{
    KDPC **link = &dpcs;
    (void)a; (void)b;
    if (d->Queued) return FALSE;
    while (*link) link = &(*link)->Next;
    d->Next = NULL; d->Queued = 1; *link = d;
    return TRUE;
}
static BOOLEAN runOneDpc(void)
{
    KDPC *d = dpcs;
    KIRQL old = irql;
    if (!d) return FALSE;
    dpcs = d->Next;
    d->Queued = 0;
    irql = DISPATCH_LEVEL;
    ++dpcRuns;
    d->Run(d, d->Context, NULL, NULL);
    irql = old;
    return TRUE;
}
static void runDpcs(void) { while (runOneDpc()) ; }
static LONG WhInterlockedAdd(volatile LONG *v, LONG n) { return *v += n; }
static void KeQuerySystemTime(LARGE_INTEGER *t) { t->QuadPart = 0; }
static WORK_QUEUE_ITEM *queuedWork;
static void ExInitializeWorkItem(WORK_QUEUE_ITEM *w, VOID (*run)(PVOID), PVOID context) { w->Run = run; w->Context = context; }
static void ExQueueWorkItem(WORK_QUEUE_ITEM *w, int queue) { (void)queue; assert(!queuedWork && w->Run); queuedWork = w; }
#define DelayedWorkQueue 0

static void InitializeListHead(LIST_ENTRY *e) { e->Flink = e->Blink = e; }
static BOOLEAN IsListEmpty(const LIST_ENTRY *e) { return e->Flink == e; }
static void InsertTailList(LIST_ENTRY *h, LIST_ENTRY *e) { e->Blink = h->Blink; e->Flink = h; h->Blink->Flink = e; h->Blink = e; }
static void RemoveEntryList(LIST_ENTRY *e) { e->Flink->Blink = e->Blink; e->Blink->Flink = e->Flink; e->Flink = e->Blink = NULL; }
static LIST_ENTRY *RemoveHeadList(LIST_ENTRY *h) { LIST_ENTRY *e = h->Flink; RemoveEntryList(e); return e; }

static PVOID WhAlloc(POOL_TYPE pool, size_t bytes)
{
    size_t *p;
    (void)pool;
    if (failAllocation) return NULL;
    ++allocations;
    p = calloc(1, bytes + 16);
    assert(p);
    *p = bytes;
    return (char *)p + 16;
}
/* Freed memory is not given out again: what still uses it finds 0xdd. */
static void WhFree(PVOID p)
{
    if (!p) return;
    --allocations;
    memset(p, 0xdd, *(size_t *)((char *)p - 16));
}
#define ExFreePool WhFree
#define WhCopy memmove
#define RtlCompareMemory(a, b, n) (memcmp(a, b, n) ? 0 : (n))
static void WhZero(PVOID p, size_t n) { memset(p, 0, n); }
#define WhLog(...) ((void)0)

static PMDL IoAllocateMdl(PVOID address, ULONG bytes, BOOLEAN secondary, BOOLEAN quota, PIRP irp)
{
    PMDL m = calloc(1, sizeof(*m) + 80 * sizeof(ULONG));      /* the page frames follow */
    ULONG i;
    (void)secondary; (void)quota; (void)irp;
    m->Address = address;
    m->ByteOffset = (ULONG)((uintptr_t)address & (PAGE_SIZE - 1));
    m->Bytes = bytes;
    assert(bytes <= 78 * PAGE_SIZE);
    for (i = 0; i < 80; ++i) ((PULONG)(m + 1))[i] = 1000 + i;
    ++mdls;
    return m;
}
static void MmBuildMdlForNonPagedPool(PMDL m) { m->Kind = 1; }
static void IoFreeMdl(PMDL m) { assert(m->Kind != 2); --mdls; free(m); }
static void MmUnlockPages(PMDL m) { assert(m->Kind == 2); m->Kind = 0; --locks; }
static void MmUnmapLockedPages(PVOID base, PMDL m) { assert(base && m->Kind == 2); --mappings; }

static CANCEL IoSetCancelRoutine(PIRP irp, CANCEL routine) { CANCEL old = irp->CancelRoutine; irp->CancelRoutine = routine; return old; }
static void IoMarkIrpPending(PIRP irp) { irp->Pending = TRUE; }
#define IoSizeOfIrp(n) ((ULONG)(sizeof(IRP) + 0 * (n)))
static void IoInitializeIrp(PIRP irp, ULONG size, int count)
{
    assert(size == sizeof(*irp) && count == 1);
    memset(irp, 0, size);
    irp->Location = 1;                 /* past the last: the first is taken by IoSetNext */
}
static PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp) { assert(irp->Location == 1); return &irp->Stack[0]; }
static void IoSetNextIrpStackLocation(PIRP irp) { assert(irp->Location == 1); irp->Location = 0; }
static void IoSetCompletionRoutine(PIRP irp, COMPLETION routine, PVOID context, BOOLEAN a, BOOLEAN b, BOOLEAN c)
{
    assert(a && b && c);
    IoGetNextIrpStackLocation(irp)->Routine = routine;
    irp->Stack[0].Context = context;
}
static void IoCompleteRequest(PIRP irp, int boost)
{
    (void)boost;
    assert(!irp->Completed && !irp->CancelRoutine);
    irp->Completed = 1;
    if (irp->Stack[0].Routine) {
        COMPLETION routine = irp->Stack[0].Routine;
        assert(irp->Location == 0);
        irp->Stack[0].Routine = NULL;
        irp->Location = 1;
        assert(routine(NULL, irp, irp->Stack[0].Context) == STATUS_MORE_PROCESSING_REQUIRED);
    } else if (irql > highestCompletion) highestCompletion = irql;
}

/* ------------------------------------------------------- the KS types used */
#define WAVE_FORMAT_PCM 1
typedef struct { GUID Set; ULONG Id, Flags; } KSPROPERTY, KSIDENTIFIER;
typedef struct { ULONG PriorityClass, PrioritySubClass; } KSPRIORITY;
typedef struct { KSIDENTIFIER Interface, Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT, *PKSDATAFORMAT, KSDATARANGE;
typedef struct { KSDATARANGE DataRange; ULONG MaximumChannels, MinimumBitsPerSample, MaximumBitsPerSample,
                 MinimumSampleFrequency, MaximumSampleFrequency; } KSDATARANGE_AUDIO;
#pragma pack(push, 1)
typedef struct { WORD wFormatTag, nChannels; ULONG nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFORMATEX, *PWAVEFORMATEX;
#pragma pack(pop)
typedef struct { KSDATAFORMAT DataFormat; WAVEFORMATEX WaveFormatEx; } KSDATAFORMAT_WAVEFORMATEX, *PKSDATAFORMAT_WAVEFORMATEX;
typedef struct { ULONG Size, TypeSpecificFlags; LONGLONG Time[2]; LONGLONG Duration; ULONG FrameExtent, DataUsed; PVOID Data;
                 ULONG OptionsFlags, Pad; } KSSTREAM_HEADER, *PKSSTREAM_HEADER;
typedef struct { ULONGLONG PlayOffset, WriteOffset; } KSAUDIO_POSITION;
typedef enum { KSSTATE_STOP, KSSTATE_ACQUIRE, KSSTATE_PAUSE, KSSTATE_RUN } KSSTATE;
#define KSPROPERTY_TYPE_GET 1
#define KSPROPERTY_TYPE_SET 2
#define KSPROPERTY_TYPE_TOPOLOGY 0x10000000
enum { KSPROPERTY_CONNECTION_STATE, KSPROPERTY_CONNECTION_DATAFORMAT = 2 };
enum { KSPROPERTY_AUDIO_POSITION = 4 };
enum { KSPIN_DATAFLOW_IN = 1, KSPIN_DATAFLOW_OUT };
enum { KSPIN_COMMUNICATION_NONE, KSPIN_COMMUNICATION_SINK, KSPIN_COMMUNICATION_SOURCE, KSPIN_COMMUNICATION_BOTH };
#define KSEVENT_CONNECTION_ENDOFSTREAM 0
typedef struct { ULONG DataRangesCount; const KSDATARANGE *const *DataRanges; int DataFlow, Communication; } KSPIN_DESCRIPTOR;
typedef struct { ULONG MaxFilterInstanceCount; } PCPIN_DESCRIPTOR;
typedef struct { ULONG PinSize, PinCount; const PCPIN_DESCRIPTOR *Pins; } PCFILTER_DESCRIPTOR, *PPCFILTER_DESCRIPTOR;

const GUID KSPROPSETID_Connection = { 0x1d58c920, 0, 0, { 0 } }, KSPROPSETID_Audio = { 0x45ffaaa0, 0, 0, { 0 } };
static const GUID KSDATAFORMAT_TYPE_AUDIO = { 1, 0, 0, { 0 } }, KSDATAFORMAT_SUBTYPE_PCM = { 2, 0, 0, { 0 } }, KSDATAFORMAT_SPECIFIER_WAVEFORMATEX = { 3, 0, 0, { 0 } },
    eventConnection = { 4, 0, 0, { 0 } }, wildcard = { 0, 0, 0, { 0 } };
static BOOLEAN PcGuidEqual(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(*a)); }

enum { PC_PORT_WAVEPCI = 1, PC_PORT_WAVECYCLIC, PC_PORT_TOPOLOGY, PC_PORT_WAVERT, PC_PORT_MIDI };
#define PC_MAX_PINS 16
#define PC_MAX_MAPPINGS 256
#define PC_OBJ_PIN 0x204e4950
#define PC_OBJ_MIXCLIENT 0x4358494d

typedef struct IPortWavePciStreamVtbl IPortWavePciStreamVtbl;
typedef struct IServiceSinkVtbl IServiceSinkVtbl;
typedef struct { int Unused; } *PSERVICEGROUP;
typedef struct DMA { const struct DMAVTBL { ULONG (*BufferSize)(struct DMA *); } *lpVtbl; } *PDMACHANNEL;
typedef struct PORTSTREAM { int Unused; } *PPORTWAVEPCISTREAM;
typedef struct PC_DEVICE { KEVENT FilesLock; } PC_DEVICE;
struct PC_MIXER;
typedef struct PC_PORT {
    ULONG Kind;
    PC_DEVICE *Device;
    PPCFILTER_DESCRIPTOR Description;
    KSPIN_DESCRIPTOR KsPins[PC_MAX_PINS];
    LONG Instances[PC_MAX_PINS];
    struct PC_MIXER *Mixer[PC_MAX_PINS];
} PC_PORT;

/* The miniport's stream, of every kind the port calls. */
typedef struct MODEL MODEL, *PMINIPORTWAVEPCISTREAM, *PMINIPORTWAVECYCLICSTREAM, *PMINIPORTWAVERTSTREAM, *PMINIPORTMIDISTREAM;
typedef struct {
    NTSTATUS (*SetState)(MODEL *, KSSTATE);
    NTSTATUS (*GetPosition)(MODEL *, PVOID);
    VOID (*Silence)(MODEL *, PVOID, ULONG);
    NTSTATUS (*MappingAvailable)(MODEL *);
    NTSTATUS (*RevokeMappings)(MODEL *, PVOID, PVOID, PULONG);
} MODELVTBL;

#include "pcmix_types.h"

#define RING 7056                      /* 40 ms of 44,100 Hz stereo: no whole number of 480-frame packets */
#define LONGRING (4 * RING)            /* over eight frames of 10 ms */
#define HEARD (4u << 20)
typedef struct { PVOID Tag; PUCHAR Data; ULONG Bytes; BOOLEAN Kept; } GIVEN;
struct MODEL {
    const MODELVTBL *lpVtbl;
    struct DMA Dma;
    PC_PIN *Pin;
    KSSTATE State;
    UCHAR Ring[LONGRING];
    ULONG Position, Carry;             /* WaveCyclic: in the ring; WavePci: bytes played since the STOP */
    ULONG Rate, Align;
    GIVEN Given[64];
    ULONG GivenCount, GivenPlayed;     /* played bytes of Given[0] */
    ULONG Tags;
};
#define PC_PIN_FROM_STREAM(p) CONTAINING_RECORD((p), PC_PIN, PciStreamVtbl)

static NTSTATUS PcPinCreateInternal(PC_PORT *port, ULONG pinId, ULONG rate, USHORT channels, USHORT bits, PC_PIN **out);
static void PcPinCloseInternal(PC_PIN *pin);
static BOOLEAN PcUserRange(PIRP irp, const VOID *p, ULONG bytes) { (void)irp; (void)bytes; return p != NULL; }
static ULONG userBytes;
static NTSTATUS PcMapStreamBuffer(PVOID buffer, ULONG bytes, KPROCESSOR_MODE mode, LOCK_OPERATION operation,
                                  PMDL *mdl, PVOID *mapping, PVOID *address)
{
    (void)operation;
    assert(mode == UserMode && irql == PASSIVE_LEVEL);
    *mdl = IoAllocateMdl(buffer, bytes, FALSE, FALSE, NULL);
    (*mdl)->Kind = 2;
    ++mappings; ++locks;
    userBytes += bytes;
    *mapping = *address = buffer;
    return STATUS_SUCCESS;
}
static void portRelease(PPORT port) { (void)port; }
static void finishPinClose(PC_PIN *pin);
static void midiUpdate(PC_PIN *pin) { (void)pin; }
static void pinStartTimer(PC_PIN *pin) { pin->TimerArmed = TRUE; }
static void pinStopTimer(PC_PIN *pin) { pin->TimerArmed = FALSE; }
static void PcSignalEvents(PVOID owner, const GUID *set, ULONG id) { (void)owner; (void)set; (void)id; }
static const char *stateName(KSSTATE s) { (void)s; return ""; }

#include "pcpacket.h"
#include "pcmix_port.h"

/* ----------------------------------------- what haudio.c takes of the host */
#define STATUS_OBJECT_NAME_NOT_FOUND ERR(0x34)
#define KEY_QUERY_VALUE 1
#define OBJ_CASE_INSENSITIVE 0x40
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_SZ 1
#define PagedPool 1
#define CTL_CODE(type, function, method, access) (((type) << 16) | ((access) << 14) | ((function) << 2) | (method))
typedef wchar_t WCHAR, *PWCHAR;      /* 16 bits: -fshort-wchar */
typedef const WCHAR *PCWSTR;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { PUNICODE_STRING Name; } OBJECT_ATTRIBUTES;
#define InitializeObjectAttributes(a, name, flags, root, security) ((a)->Name = (name))
#include "wkaudpol.h"
static UNICODE_STRING WhHostRegistryPath;
static ULONG cpuSignature;
static ULONG WhProcessorSignature(void) { return cpuSignature; }

/* A registry of the host's three settings and one Levels key. */
static struct {
    struct { ULONG Type, Bytes, Data[2]; BOOLEAN There; } Setting[3];
    WCHAR Name[256];
    ULONG Level[3], LevelType, LevelBytes, Saves;
    BOOLEAN There, Refuse, RefuseRead, Service;
} reg;
static ULONG keysOpen;
enum { KEY_SERVICE = 1, KEY_LEVELS, KEY_OUTPUT };
#define KEYH(n) ((HANDLE)(uintptr_t)(n))
static BOOLEAN sameWide(const WCHAR *a, const char *b) { while (*b && *a == (WCHAR)*b) { ++a; ++b; } return *a == (WCHAR)*b; }
static BOOLEAN equalWide(const WCHAR *a, const WCHAR *b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static NTSTATUS ZwOpenKey(HANDLE *key, ULONG access, OBJECT_ATTRIBUTES *a)
{
    (void)access; (void)a;
    if (!reg.Service) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = KEYH(KEY_SERVICE); ++keysOpen;
    return STATUS_SUCCESS;
}
static void ZwClose(HANDLE key) { assert(key && keysOpen); --keysOpen; }
static NTSTATUS WhOpenKey(HANDLE *key, HANDLE root, PCWSTR path, BOOLEAN create)
{
    assert(irql == PASSIVE_LEVEL);
    if (!root) *key = KEYH(KEY_SERVICE);
    else if (root == KEYH(KEY_SERVICE)) { assert(sameWide(path, "Levels")); if (!create && !reg.There) return STATUS_OBJECT_NAME_NOT_FOUND; *key = KEYH(KEY_LEVELS); }
    else {
        ULONG n = 0;
        assert(root == KEYH(KEY_LEVELS));
        if (create && reg.Refuse) return STATUS_UNSUCCESSFUL;
        if (!create && (!reg.There || !equalWide(path, reg.Name))) return STATUS_OBJECT_NAME_NOT_FOUND;
        do reg.Name[n] = path[n]; while (path[n++]);
        reg.There = TRUE;
        *key = KEYH(KEY_OUTPUT);
    }
    ++keysOpen;
    return STATUS_SUCCESS;
}
static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    ULONG i, have = *bytes;
    if (key == KEYH(KEY_SERVICE)) {
        for (i = 0; i < 3 && !sameWide(name, WkAudioSettingName(i)); ++i) ;
        assert(i < 3);
        if (!reg.Setting[i].There) return STATUS_OBJECT_NAME_NOT_FOUND;
        *type = reg.Setting[i].Type;
        *bytes = reg.Setting[i].Bytes;
        if (*bytes > have) return STATUS_BUFFER_OVERFLOW;
        memcpy(data, reg.Setting[i].Data, *bytes);
        return STATUS_SUCCESS;
    }
    assert(key == KEYH(KEY_OUTPUT) && sameWide(name, "Level"));
    if (reg.RefuseRead) return STATUS_UNSUCCESSFUL;
    *type = reg.LevelType;
    *bytes = reg.LevelBytes;
    if (*bytes > have) return STATUS_BUFFER_OVERFLOW;
    memcpy(data, reg.Level, *bytes);
    return STATUS_SUCCESS;
}
static NTSTATUS WhSetValue(HANDLE key, PCWSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    assert(key == KEYH(KEY_OUTPUT) && sameWide(name, "Level") && bytes == 12);
    memcpy(reg.Level, data, bytes);
    reg.LevelType = type;
    reg.LevelBytes = bytes;
    ++reg.Saves;
    return STATUS_SUCCESS;
}
static void WhWcsAppend(PWCHAR to, PCWSTR from, size_t capacity)
{
    size_t n = 0;
    while (to[n]) ++n;
    while (*from && n + 1 < capacity) to[n++] = *from++;
    to[n] = 0;
}
static void WhWcsAppendDec(PWCHAR to, ULONG value, size_t capacity)
{
    WCHAR text[12];
    ULONG n = 12;
    text[--n] = 0;
    do text[--n] = (WCHAR)('0' + value % 10); while ((value /= 10) != 0);
    WhWcsAppend(to, text + n, capacity);
}
/* The interfaces: 3 and 4 are lasting wave filters, a test adds others. */
#define FACES 48
static const char *faces[FACES];       /* each one's name */
static BOOLEAN interfaceLock;
static NTSTATUS WhInterfaceLockAcquire(void) { assert(!interfaceLock && irql == PASSIVE_LEVEL); interfaceLock = TRUE; return STATUS_SUCCESS; }
static void WhInterfaceLockRelease(void) { assert(interfaceLock); interfaceLock = FALSE; }
static void widen(PWCHAR to, const char *from, size_t capacity)
{
    size_t n = 0;
    do { assert(n < capacity); to[n] = (WCHAR)(unsigned char)from[n]; } while (from[n++]);
}
static NTSTATUS WhInterfaceLevelName(ULONG number, PWCHAR name, size_t capacity)
{
    if (number >= FACES || !faces[number]) return STATUS_OBJECT_NAME_NOT_FOUND;
    widen(name, faces[number], capacity);
    return STATUS_SUCCESS;
}

/* Their filters: pin 0 plays, 1 records, 2 is a bridge, 3 plays what is no
 * audio; there is no other. */
typedef struct { ULONG Size, Count; } KSMULTIPLE_ITEM;
typedef struct { KSPROPERTY Property; ULONG PinId, Reserved; } KSP_PIN;
typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK;
typedef int OBJECT_TYPE;
static OBJECT_TYPE fileType, *fileTypeAddress = &fileType, **IoFileObjectType = &fileTypeAddress;
static const GUID KSPROPSETID_Pin = { 0x8c134960, 0, 0, { 0 } };
enum { KSPROPERTY_PIN_DATAFLOW = 2, KSPROPERTY_PIN_DATARANGES, KSPROPERTY_PIN_COMMUNICATION = 7 };
#define IOCTL_KS_PROPERTY 0x2f0003
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_OPEN 1
static FILE_OBJECT filterFile;
static struct DEVICE_OBJECT filterDevice = { 1 };
static ULONG filterOpens;
static void (*whileAsked)(void);       /* another thread, as the filter is asked */
static void RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text) 
{
    s->Buffer = (PWCHAR)text;
    for (s->Length = 0; text[s->Length / 2]; s->Length = (USHORT)(s->Length + 2)) ;
    s->MaximumLength = (USHORT)(s->Length + 2);
}
static WCHAR upper(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }
static BOOLEAN RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, BOOLEAN insensitive)
{
    USHORT i = 0;
    assert(irql == PASSIVE_LEVEL && insensitive);
    if (a->Length != b->Length) return FALSE;
    while (i < a->Length / 2 && upper(a->Buffer[i]) == upper(b->Buffer[i])) ++i;
    return i == a->Length / 2;
}
static NTSTATUS ZwCreateFile(HANDLE *h, ULONG access, OBJECT_ATTRIBUTES *a, IO_STATUS_BLOCK *io, PVOID size, ULONG attributes,
                             ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaBytes)
{
    static const char prefix[] = "\\DosDevices\\WDMIF";
    const WCHAR *w = a->Name->Buffer;
    ULONG i, number = 0;
    (void)access; (void)io; (void)size; (void)attributes; (void)share; (void)ea; (void)eaBytes;
    /* Not under the lock that a driver's own registration needs. */
    assert(!interfaceLock && irql == PASSIVE_LEVEL && disposition == FILE_OPEN && !options);
    for (i = 0; prefix[i]; ++i) assert(w[i] == (WCHAR)prefix[i]);
    for (; w[i]; ++i) number = number * 10 + (w[i] - '0');
    if (number >= FACES || !faces[number]) return STATUS_OBJECT_NAME_NOT_FOUND;
    *h = KEYH(KEY_OUTPUT + 1);
    ++keysOpen;
    ++filterOpens;
    if (whileAsked) { void (*hook)(void) = whileAsked; whileAsked = NULL; hook(); }
    return STATUS_SUCCESS;
}
static NTSTATUS ObReferenceObjectByHandle(HANDLE h, ULONG access, OBJECT_TYPE *type, KPROCESSOR_MODE mode, PVOID *object, PVOID info)
{
    (void)access; (void)info;
    assert(h == KEYH(KEY_OUTPUT + 1) && type == &fileType && mode == KernelMode);
    *object = &filterFile;
    ++allocations;
    return STATUS_SUCCESS;
}
static void ObDereferenceObject(PVOID object) { assert(object == &filterFile); --allocations; }
static PDEVICE_OBJECT IoGetRelatedDeviceObject(PFILE_OBJECT file) { assert(file == &filterFile); return &filterDevice; }
static PIRP IoAllocateIrp(int stack, BOOLEAN quota)
{
    PIRP irp = WhAlloc(NonPagedPool, sizeof(*irp));
    (void)quota;
    assert(stack == 1 && irp);
    IoInitializeIrp(irp, sizeof(*irp), 1);
    return irp;
}
static void IoFreeIrp(PIRP irp) { WhFree(irp); }
static NTSTATUS WhCallSync(PDEVICE_OBJECT at, PIRP irp)
{
    static const ULONG flow[] = { KSPIN_DATAFLOW_IN, KSPIN_DATAFLOW_OUT, KSPIN_DATAFLOW_IN, KSPIN_DATAFLOW_IN },
        communication[] = { KSPIN_COMMUNICATION_SINK, KSPIN_COMMUNICATION_SINK, KSPIN_COMMUNICATION_NONE, KSPIN_COMMUNICATION_SINK };
    const IO_STACK_LOCATION *stack = &irp->Stack[0];
    const KSP_PIN *p = stack->Parameters.DeviceIoControl.Type3InputBuffer;
    assert(at == &filterDevice && irp->RequestorMode == KernelMode && stack->FileObject == &filterFile &&
           stack->MajorFunction == IRP_MJ_DEVICE_CONTROL && stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY &&
           stack->Parameters.DeviceIoControl.InputBufferLength == sizeof(*p) &&
           PcGuidEqual(&p->Property.Set, &KSPROPSETID_Pin) && p->Property.Flags == KSPROPERTY_TYPE_GET);
    if (p->PinId > 3) return STATUS_INVALID_PARAMETER;
    if (p->Property.Id == KSPROPERTY_PIN_DATARANGES) {
        KSMULTIPLE_ITEM *list = irp->UserBuffer;
        KSDATARANGE_AUDIO *first = (KSDATARANGE_AUDIO *)(list + 1);
        assert(stack->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(*list) + sizeof(*first));
        list->Count = 1;
        list->Size = sizeof(*list) + sizeof(*first);
        first->DataRange.FormatSize = sizeof(*first);
        if (p->PinId != 3) first->DataRange.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
        return STATUS_SUCCESS;
    }
    assert(stack->Parameters.DeviceIoControl.OutputBufferLength == 4);
    *(ULONG *)irp->UserBuffer = p->Property.Id == KSPROPERTY_PIN_DATAFLOW ? flow[p->PinId] : communication[p->PinId];
    return STATUS_SUCCESS;
}
static ULONG systemRuns;
static NTSTATUS WhRunInSystem(NTSTATUS (*action)(PVOID), PVOID context) { assert(irql == PASSIVE_LEVEL); ++systemRuns; return action(context); }
#include HAUDIO_SOURCE

#include PCMIX_SOURCE

/* -------------------------------------------------------------- the model */
static struct {
    ULONG Creates, Made, Closes, Rates[16], Possible;
    ULONG RefusedRate, OnlyRate, MinRate, MaxRate, MaxChannels, MaxBits;
    KSSTATE RefuseFrom, RefuseTo;      /* a state change refused, both 0 none */
    BOOLEAN KeepMappings, Backwards, FirstRunQueued;
    BOOLEAN Instant;                   /* WavePci: a mapping is played and returned as it is given */
    ULONG QueuedAtRun, Silences;
    KSSTATE States[64];
    ULONG StateCount;
    void (*OnMapping)(void);
    UCHAR Heard[HEARD];
    ULONG HeardBytes;
} model;
static MODEL *live[4];

static ULONG ring = RING;            /* a model cyclic buffer's size, LONGRING at most */
static ULONG dmaSize(struct DMA *d) { (void)d; return ring; }
static const struct DMAVTBL dmaVtbl = { dmaSize };

static NTSTATUS modelState(MODEL *s, KSSTATE to)
{
    if (model.RefuseFrom != model.RefuseTo && s->State == model.RefuseFrom && to == model.RefuseTo) return STATUS_UNSUCCESSFUL;
    if (to == KSSTATE_RUN && !model.FirstRunQueued) {
        LIST_ENTRY *e;
        model.FirstRunQueued = TRUE;
        for (e = s->Pin->Packets.Flink; e != &s->Pin->Packets; e = e->Flink) ++model.QueuedAtRun;
    }
    s->State = to;
    if (to == KSSTATE_STOP) s->Position = s->Carry = 0;
    if (model.StateCount < 64) model.States[model.StateCount++] = to;
    return STATUS_SUCCESS;
}
static NTSTATUS modelPosition(MODEL *s, PVOID out)
{
    if (s->Pin->Port->Kind == PC_PORT_WAVEPCI) { assert(irql == PASSIVE_LEVEL); *(ULONGLONG *)out = s->Position; }
    else *(ULONG *)out = s->Position;
    return STATUS_SUCCESS;
}
static VOID modelSilence(MODEL *s, PVOID p, ULONG n) { (void)s; ++model.Silences; memset(p, 0, n); }
static NTSTATUS modelMapping(MODEL *s)
{
    assert(irql == DISPATCH_LEVEL);
    if (model.OnMapping) { void (*hook)(void) = model.OnMapping; model.OnMapping = NULL; hook(); }
    while (s->GivenCount < 64) {
        PHYSICAL_ADDRESS physical;
        PVOID data;
        ULONG bytes, flags;
        PVOID tag = (PVOID)(uintptr_t)(s->Tags + 1);
        if (!NT_SUCCESS(pciGetMapping((PPORTWAVEPCISTREAM)&s->Pin->PciStreamVtbl, tag, &physical, &data, &bytes, &flags))) break;
        assert(physical.QuadPart >= 1000u * PAGE_SIZE);
        ++s->Tags;
        if (model.Instant) {
            assert(NT_SUCCESS(pciReleaseMapping((PPORTWAVEPCISTREAM)&s->Pin->PciStreamVtbl, tag)));
            continue;
        }
        s->Given[s->GivenCount].Tag = tag;
        s->Given[s->GivenCount].Data = data;
        s->Given[s->GivenCount].Kept = FALSE;
        s->Given[s->GivenCount++].Bytes = bytes;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS modelRevoke(MODEL *s, PVOID first, PVOID last, PULONG revoked)
{
    ULONG i;
    assert(first == last);
    *revoked = 0;
    if (model.KeepMappings) return STATUS_SUCCESS;
    for (i = 0; i < s->GivenCount; ++i)
        if (s->Given[i].Tag == first) {
            if (!i) s->GivenPlayed = 0;
            memmove(&s->Given[i], &s->Given[i + 1], (s->GivenCount - i - 1) * sizeof(s->Given[0]));
            --s->GivenCount;
            *revoked = 1;
            break;
        }
    return STATUS_SUCCESS;
}
static const MODELVTBL modelVtbl = { modelState, modelPosition, modelSilence, modelMapping, modelRevoke };

static void hear(const void *p, ULONG bytes)
{
    assert(model.HeardBytes + bytes <= HEARD);
    memcpy(model.Heard + model.HeardBytes, p, bytes);
    model.HeardBytes += bytes;
}

static PC_DEVICE device;
static PC_PORT port;
static PCPIN_DESCRIPTOR pins[1];
static PCFILTER_DESCRIPTOR filter = { sizeof(PCPIN_DESCRIPTOR), 1, pins };
static KSDATARANGE_AUDIO range;
static const KSDATARANGE *const ranges[1] = { &range.DataRange };

static NTSTATUS PcPinCreateInternal(PC_PORT *p, ULONG pinId, ULONG rate, USHORT channels, USHORT bits, PC_PIN **out)
{
    PC_PIN *pin;
    MODEL *s;
    ULONG i;
    assert(irql == PASSIVE_LEVEL && !device.FilesLock.Set);
    if (channels > range.MaximumChannels || bits < range.MinimumBitsPerSample || bits > range.MaximumBitsPerSample ||
        rate < range.MinimumSampleFrequency || rate > range.MaximumSampleFrequency) return STATUS_NO_MATCH;
    if (model.Creates < 16) model.Rates[model.Creates] = rate;
    ++model.Creates;
    if (rate == model.RefusedRate || (model.OnlyRate && rate != model.OnlyRate)) return STATUS_UNSUCCESSFUL;
    if ((ULONG)p->Instances[pinId] >= pins[pinId].MaxFilterInstanceCount) return STATUS_UNSUCCESSFUL;
    ++p->Instances[pinId];
    ++model.Made;
    pin = WhAlloc(NonPagedPool, sizeof(*pin));
    s = WhAlloc(NonPagedPool, sizeof(*s));
    s->lpVtbl = &modelVtbl;
    s->Dma.lpVtbl = &dmaVtbl;
    s->Pin = pin;
    s->Rate = rate;
    s->Align = channels * bits / 8;
    pin->Type = PC_OBJ_PIN;
    pin->References = pin->StreamCalls = 1;
    pin->Port = p;
    pin->PinId = pinId;
    pin->Stream = s;
    pin->State = KSSTATE_STOP;
    InitializeListHead(&pin->Packets);
    pin->Format = WhAlloc(NonPagedPool, sizeof(KSDATAFORMAT_WAVEFORMATEX));
    pin->Format->FormatSize = sizeof(KSDATAFORMAT_WAVEFORMATEX);
    ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.wBitsPerSample = bits;
    ((PKSDATAFORMAT_WAVEFORMATEX)pin->Format)->WaveFormatEx.nBlockAlign = (WORD)s->Align;
    if (p->Kind != PC_PORT_WAVEPCI) {
        pin->Dma = &s->Dma;
        pin->Buffer = s->Ring;
        pin->BufferSize = ring;
        pin->FrameSize = rate / 100 * s->Align;   /* as SetNotificationFreq(10) answers */
    }
    for (i = 0; i < 4 && live[i]; ++i) ;
    assert(i < 4);
    live[i] = s;
    *out = pin;
    return STATUS_SUCCESS;
}

static void finishPinClose(PC_PIN *pin)
{
    MODEL *s = pin->Stream;
    ULONG i;
    setState(pin, KSSTATE_STOP);
    cancelPackets(pin, STATUS_CANCELLED);
    /* The stream's release returns what the miniport kept. */
    model.KeepMappings = FALSE;
    while (s->GivenCount) {
        PVOID tag = s->Given[0].Tag;
        memmove(&s->Given[0], &s->Given[1], --s->GivenCount * sizeof(s->Given[0]));
        pciReleaseMapping((PPORTWAVEPCISTREAM)&pin->PciStreamVtbl, tag);
    }
    for (i = 0; i < 4; ++i) if (live[i] == s) live[i] = NULL;
    WhFree(s);
    ++model.Closes;
    --pin->Port->Instances[pin->PinId];
    PcPinRelease(pin);
}
static void PcPinCloseInternal(PC_PIN *pin)
{
    pin->Closed = TRUE;
    pinStopTimer(pin);
    pinEndCall(pin);
}

static MODEL *stream(void)
{
    ULONG i, n = 0;
    MODEL *s = NULL;
    for (i = 0; i < 4; ++i) if (live[i]) { s = live[i]; ++n; }
    assert(n == 1);
    return s;
}

/* The device plays on between two of the port's looks. */
static void playUnseen(ULONG bytes)
{
    MODEL *s = stream();
    ULONG n = bytes < ring - s->Position ? bytes : ring - s->Position;
    hear(s->Ring + s->Position, n);
    hear(s->Ring, bytes - n);
    s->Position = (s->Position + bytes) % ring;
}

/* The device plays bytes of the pin's format, if it runs. */
static void playBytes(ULONG bytes)
{
    MODEL *s = stream();
    PC_PIN *pin = s->Pin;
    KIRQL old = irql;
    if (s->State != KSSTATE_RUN) return;
    irql = DISPATCH_LEVEL;
    if (port.Kind != PC_PORT_WAVEPCI) {
        ULONG n = bytes < ring - s->Position ? bytes : ring - s->Position;
        assert(bytes < ring - 2 * 1764);
        hear(s->Ring + s->Position, n);
        hear(s->Ring, bytes - n);
        s->Position = (s->Position + bytes) % ring;
        if (pinBeginCall(pin)) { cyclicUpdate(pin); pinEndCall(pin); }
    } else {
        GIVEN back[64];
        ULONG n = 0;
        while (bytes && s->GivenCount) {
            GIVEN *g = &s->Given[0];
            ULONG now = bytes < g->Bytes - s->GivenPlayed ? bytes : g->Bytes - s->GivenPlayed;
            hear(g->Data + s->GivenPlayed, now);
            s->GivenPlayed += now;
            s->Position += now;
            bytes -= now;
            if (s->GivenPlayed < g->Bytes) break;
            back[n++] = *g;
            memmove(&s->Given[0], &s->Given[1], --s->GivenCount * sizeof(s->Given[0]));
            s->GivenPlayed = 0;
        }
        while (n) {
            GIVEN g = model.Backwards ? back[--n] : back[0];
            if (!model.Backwards) memmove(&back[0], &back[1], --n * sizeof(back[0]));
            pciReleaseMapping((PPORTWAVEPCISTREAM)&pin->PciStreamVtbl, g.Tag);
        }
        modelMapping(s);
    }
    irql = old;
    runDpcs();
}
static void playMs(ULONG ms)
{
    while (ms--) {
        MODEL *s = stream();
        ULONG n;
        s->Carry += s->Rate;
        n = s->Carry / 1000;
        s->Carry %= 1000;
        playBytes(n * s->Align);
    }
}

/* ------------------------------------------------------------- the client */
typedef struct { IRP Irp; KSSTREAM_HEADER Header; } WRITE;

static void lockFiles(void) { assert(device.FilesLock.Set); device.FilesLock.Set = 0; }
static void unlockFiles(void) { device.FilesLock.Set = 1; }

static struct { KSPIN_CONNECT Connect; KSDATAFORMAT_WAVEFORMATEX Format; } request;
static void makeRequest(ULONG rate, ULONG channels, ULONG bits)
{
    memset(&request, 0, sizeof(request));
    request.Connect.Priority.PrioritySubClass = WK_MIX_MARK;
    request.Format.DataFormat.FormatSize = sizeof(request.Format);
    request.Format.DataFormat.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    request.Format.DataFormat.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    request.Format.DataFormat.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    request.Format.WaveFormatEx.wFormatTag = 1;
    request.Format.WaveFormatEx.nChannels = (WORD)channels;
    request.Format.WaveFormatEx.wBitsPerSample = (WORD)bits;
    request.Format.WaveFormatEx.nBlockAlign = (WORD)(channels * bits / 8);
    request.Format.WaveFormatEx.nSamplesPerSec = rate;
    request.Format.WaveFormatEx.nAvgBytesPerSec = rate * channels * bits / 8;
}
static BOOLEAN tryRequest(FILE_OBJECT *file, NTSTATUS *status)
{
    BOOLEAN ours;
    memset(file, 0, sizeof(*file));
    *status = 1;
    lockFiles();
    ours = PcMixCreate(&port, UserMode, &request.Connect, file, status);
    unlockFiles();
    return ours;
}
static void openClient(FILE_OBJECT *file, ULONG rate, ULONG channels, ULONG bits)
{
    NTSTATUS status;
    makeRequest(rate, channels, bits);
    assert(tryRequest(file, &status) && status == STATUS_SUCCESS && *(ULONG *)file->FsContext == PC_OBJ_MIXCLIENT);
}
static NTSTATUS get(FILE_OBJECT *file, const GUID *set, ULONG id, PVOID out, ULONG bytes)
{
    KSPROPERTY p;
    ULONG_PTR got = 0;
    p.Set = *set; p.Id = id; p.Flags = KSPROPERTY_TYPE_GET;
    return PcMixProperty(file->FsContext, &p, out, bytes, &got);
}
static NTSTATUS setTo(FILE_OBJECT *file, KSSTATE state)
{
    KSPROPERTY p;
    ULONG_PTR got = 0;
    p.Set = KSPROPSETID_Connection; p.Id = KSPROPERTY_CONNECTION_STATE; p.Flags = KSPROPERTY_TYPE_SET;
    return PcMixProperty(file->FsContext, &p, &state, sizeof(state), &got);
}
static ULONGLONG at(FILE_OBJECT *file)
{
    KSAUDIO_POSITION p;
    assert(get(file, &KSPROPSETID_Audio, KSPROPERTY_AUDIO_POSITION, &p, sizeof(p)) == STATUS_SUCCESS);
    return p.PlayOffset;
}
static NTSTATUS writeTo(FILE_OBJECT *file, WRITE *w, const void *data, ULONG bytes)
{
    IO_STACK_LOCATION s;
    NTSTATUS status;
    memset(w, 0, sizeof(*w));
    memset(&s, 0, sizeof(s));
    w->Header.Size = sizeof(w->Header);
    w->Header.Data = (PVOID)data;
    w->Header.DataUsed = w->Header.FrameExtent = bytes;
    w->Irp.RequestorMode = UserMode;
    w->Irp.UserBuffer = &w->Header;
    s.Parameters.DeviceIoControl.OutputBufferLength = sizeof(w->Header);
    status = PcMixWrite(file->FsContext, &w->Irp, &s);
    if (status == STATUS_PENDING) assert(w->Irp.Pending);
    return status;
}
static void play(FILE_OBJECT *file, WRITE *w, const void *data, ULONG bytes)
{
    assert(writeTo(file, w, data, bytes) == STATUS_PENDING);
    runDpcs();
}
static BOOLEAN returned(const WRITE *w, NTSTATUS status) { return w->Irp.Completed && w->Irp.IoStatus.Status == status; }
static void cancelIrp(IRP *irp)
{
    KIRQL old;
    CANCEL routine;
    IoAcquireCancelSpinLock(&old);
    irp->Cancel = TRUE;
    routine = IoSetCancelRoutine(irp, NULL);
    irp->CancelIrql = old;
    if (routine) routine(NULL, irp);
    else IoReleaseCancelSpinLock(old);
}
static void start(FILE_OBJECT *file)
{
    assert(setTo(file, KSSTATE_ACQUIRE) == 0 && setTo(file, KSSTATE_PAUSE) == 0 && setTo(file, KSSTATE_RUN) == 0);
    runDpcs();
}
static void stop(FILE_OBJECT *file)
{
    assert(setTo(file, KSSTATE_PAUSE) == 0 && setTo(file, KSSTATE_ACQUIRE) == 0 && setTo(file, KSSTATE_STOP) == 0);
    runDpcs();
}
static void closeFile(FILE_OBJECT *file)
{
    lockFiles();
    PcMixCleanup(file->FsContext);
    unlockFiles();
    lockFiles();
    PcMixClose(file->FsContext);
    unlockFiles();
}

static void begin(ULONG kind, ULONG possible)
{
    memset(&model, 0, sizeof(model));
    memset(&port, 0, sizeof(port));
    memset(&range, 0, sizeof(range));
    highestCompletion = 0;
    ring = RING;
    model.Possible = possible;
    device.FilesLock.Set = 1;
    pins[0].MaxFilterInstanceCount = possible;
    range.DataRange.FormatSize = sizeof(range);
    range.DataRange.MajorFormat = KSDATAFORMAT_TYPE_AUDIO;
    range.DataRange.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    range.DataRange.Specifier = KSDATAFORMAT_SPECIFIER_WAVEFORMATEX;
    range.MaximumChannels = 2;
    range.MinimumBitsPerSample = 8;
    range.MaximumBitsPerSample = 16;
    range.MinimumSampleFrequency = 5000;
    range.MaximumSampleFrequency = 192000;
    port.Kind = kind;
    port.Device = &device;
    port.Description = &filter;
    port.KsPins[0].DataFlow = KSPIN_DATAFLOW_IN;
    port.KsPins[0].Communication = KSPIN_COMMUNICATION_SINK;
    port.KsPins[0].DataRangesCount = 1;
    port.KsPins[0].DataRanges = ranges;
    WhAudioPolicy.SoftwareMixer = 1;
    WhAudioPolicy.Quality = 0;
}
static void end(void)
{
    ULONG i;
    runDpcs();
    for (i = 0; i < 4; ++i) assert(!live[i]);
    assert(!port.Mixer[0] && !port.Instances[0]);
    assert(!allocations && !mappings && !locks && !mdls && !dpcs && irql == PASSIVE_LEVEL);
}

static short waveA[2 * 96000], waveB[2 * 96000];
static const short *heard(void) { return (const short *)model.Heard; }
/* Where the sound starts in what was heard: the ring's prefill and the
 * silence of a pin that runs dry come before it. */
static ULONG firstSound(void)
{
    ULONG i;
    for (i = 0; i < model.HeardBytes / 4; ++i) if (heard()[2 * i] || heard()[2 * i + 1]) return i;
    return i;
}

/* --------------------------------------------------------------- the tests */

/* A lone client at the transport's rate is played bit for bit, its request
 * returned once it has played, on both kinds of port. */
static void lone(void)
{
    ULONG kind;
    for (kind = PC_PORT_WAVEPCI; kind <= PC_PORT_WAVECYCLIC; ++kind) {
        FILE_OBJECT a;
        WRITE w[4];
        ULONG i, skip;
        begin(kind, 1);
        openClient(&a, 44100, 2, 16);
        assert(model.Creates == 1 && model.Rates[0] == 44100 && stream()->State == KSSTATE_PAUSE);
        start(&a);
        for (i = 0; i < 4; ++i) play(&a, &w[i], waveA + 2 * 882 * i, 3528);
        for (i = 0; i < 120; ++i) {
            ULONG k;
            playMs(1);
            for (k = 0; k < 4; ++k) if (w[k].Irp.Completed) assert(at(&a) >= 3528 * (k + 1));
        }
        for (i = 0; i < 4; ++i) assert(returned(&w[i], STATUS_SUCCESS) && w[i].Irp.IoStatus.Information == sizeof(KSSTREAM_HEADER));
        assert(at(&a) == 4 * 3528);
        skip = firstSound();
        assert(!memcmp(heard() + 2 * skip, waveA, 4 * 3528));
        closeFile(&a);
        end();
    }
}

/* Two clients: the sum, each with its own positions and returns. */
static void summed(void)
{
    FILE_OBJECT a, b;
    WRITE wa, wb;
    ULONG i, skip;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 44100, 2, 16);
    assert(model.Creates == 1);
    play(&a, &wa, waveA, 2 * 7056);
    play(&b, &wb, waveB, 3528);
    assert(!stream()->Pin->Queued);                   /* neither runs */
    assert(setTo(&a, KSSTATE_RUN) == 0);
    stream();
    assert(setTo(&b, KSSTATE_RUN) == 0);
    runDpcs();
    playMs(100);
    assert(returned(&wa, STATUS_SUCCESS) && returned(&wb, STATUS_SUCCESS) && at(&a) == 2 * 7056 && at(&b) == 3528);
    skip = firstSound();
    /* B joins at a packet's edge of A's. */
    for (i = 0; i <= 4; ++i)
        if (heard()[2 * (skip + 441 * i)] == waveA[2 * 441 * i] + waveB[0]) break;
    assert(i <= 4);
    {
        const short *x = heard() + 2 * skip;
        ULONG k;
        for (k = 0; k < 2 * 882; ++k) {
            ULONG j = k + 2 * 441 * i;
            assert(x[j] == (j < 2 * 3528 ? waveA[j] : 0) + waveB[k]);
        }
    }
    closeFile(&a);
    assert(stream());
    closeFile(&b);
    end();
}

/* Which creates become clients. */
static void interception(void)
{
    FILE_OBJECT a, b;
    NTSTATUS status;
    begin(PC_PORT_WAVECYCLIC, 1);
    makeRequest(44100, 2, 16);
    request.Connect.Priority.PrioritySubClass = 1;
    assert(!tryRequest(&a, &status));
    makeRequest(44100, 2, 16);
    lockFiles();
    assert(!PcMixCreate(&port, KernelMode, &request.Connect, &a, &status));
    unlockFiles();
    request.Format.WaveFormatEx.nAvgBytesPerSec += 4;
    assert(!tryRequest(&a, &status));
    makeRequest(44100, 2, 16);
    request.Format.WaveFormatEx.nBlockAlign = 2;
    assert(!tryRequest(&a, &status));
    makeRequest(44100, 2, 16);
    request.Format.DataFormat.FormatSize = sizeof(KSDATAFORMAT) + 14;
    assert(!tryRequest(&a, &status));
    makeRequest(44100, 2, 16);
    request.Format.DataFormat.SubFormat.Data1 = 77;
    assert(!tryRequest(&a, &status));
    makeRequest(900, 2, 16);
    assert(!tryRequest(&a, &status));
    makeRequest(44100, 2, 16);
    WhAudioPolicy.SoftwareMixer = 0;
    assert(!tryRequest(&a, &status) && !PcPinMixed(&port, 0));
    WhAudioPolicy.SoftwareMixer = 1;
    pins[0].MaxFilterInstanceCount = 2;
    assert(!PcPinMixed(&port, 0) && !tryRequest(&a, &status));
    WhAudioPolicy.SoftwareMixer = 2;
    assert(PcPinMixed(&port, 0) && !PcPinMixed(&port, 1));
    pins[0].MaxFilterInstanceCount = 1;
    port.KsPins[0].DataFlow = KSPIN_DATAFLOW_OUT;
    assert(!PcPinMixed(&port, 0));
    port.KsPins[0].DataFlow = KSPIN_DATAFLOW_IN;
    port.KsPins[0].Communication = KSPIN_COMMUNICATION_SOURCE;
    assert(!PcPinMixed(&port, 0));
    port.KsPins[0].Communication = KSPIN_COMMUNICATION_BOTH;
    assert(PcPinMixed(&port, 0) && !model.Creates);
    /* A pin another holds: the create goes on as an ordinary one, which
     * its limit refuses; and the mixer comes with a later create. */
    port.Instances[0] = 1;
    assert(!tryRequest(&a, &status) && !port.Mixer[0]);
    port.Instances[0] = 0;
    openClient(&a, 44100, 2, 16);
    openClient(&b, 8000, 1, 8);
    {
        ULONG version = 0;
        KSSTATE state = KSSTATE_RUN;
        KSDATAFORMAT_WAVEFORMATEX f;
        assert(get(&b, &clientSet, 0, &version, sizeof(version)) == 0 && version == 1);
        assert(get(&b, &clientSet, 1, &version, sizeof(version)) == STATUS_NOT_FOUND);
        assert(get(&b, &KSPROPSETID_Connection, KSPROPERTY_CONNECTION_STATE, &state, sizeof(state)) == 0 && state == KSSTATE_STOP);
        assert(get(&b, &KSPROPSETID_Connection, KSPROPERTY_CONNECTION_DATAFORMAT, &f, sizeof(f)) == 0 &&
               f.WaveFormatEx.nSamplesPerSec == 8000 && f.WaveFormatEx.wBitsPerSample == 8);
        assert(get(&b, &KSPROPSETID_Connection, KSPROPERTY_CONNECTION_DATAFORMAT, &f, 10) == STATUS_BUFFER_TOO_SMALL);
    }
    closeFile(&a);
    closeFile(&b);
    end();
}

/* Section 6.2: the formats tried, in order, none above 48,000 Hz. */
static void formats(void)
{
    FILE_OBJECT a;
    NTSTATUS status;
    begin(PC_PORT_WAVECYCLIC, 1);
    range.MinimumSampleFrequency = 96000;
    range.MaximumSampleFrequency = 192000;
    makeRequest(96000, 2, 16);
    assert(!tryRequest(&a, &status) && !model.Creates && !port.Mixer[0]);
    range.MinimumSampleFrequency = range.MaximumSampleFrequency = 32000;
    openClient(&a, 32000, 2, 16);
    assert(model.Rates[0] == 32000 && stream()->Rate == 32000);
    closeFile(&a);
    range.MaximumSampleFrequency = 48000;
    model.Creates = 0;
    model.RefusedRate = 48000;
    openClient(&a, 48000, 2, 16);
    assert(model.Rates[0] == 48000 && stream()->Rate == 44100);
    closeFile(&a);
    /* A mono pin of 8 bits. */
    model.RefusedRate = 0;
    range.MaximumChannels = 1;
    range.MaximumBitsPerSample = 8;
    openClient(&a, 44100, 2, 16);
    assert(stream()->Align == 1);
    {
        WRITE w;
        ULONG i, skip;
        play(&a, &w, waveA, 3528);
        start(&a);
        playMs(200);
        assert(returned(&w, STATUS_SUCCESS));
        /* The WaveCyclic model's silence is 0; every sound byte is not. */
        for (skip = 0; skip < model.HeardBytes && !model.Heard[skip]; ++skip) ;
        for (i = 0; i < 882; ++i) {
            int v = (waveA[2 * i] + waveA[2 * i + 1]) / 2;
            assert(model.Heard[skip + i] == (UCHAR)((v >> 8) + 128));
        }
    }
    closeFile(&a);
    /* A state the pin refuses at its create: no mixer. */
    model.RefuseFrom = KSSTATE_ACQUIRE;
    model.RefuseTo = KSSTATE_PAUSE;
    makeRequest(44100, 2, 16);
    assert(!tryRequest(&a, &status) && !port.Mixer[0]);
    end();
}

/* Requests of every size return in order, each once its audio has played. */
static void completion(void)
{
    static const ULONG rate[] = { 22050, 48000, 11025, 96000 };
    ULONG r, i, quality;
    for (quality = 0; quality <= 2; ++quality)
        for (r = 0; r < 4; ++r) {
            FILE_OBJECT a;
            WRITE w[12];
            ULONG total = 0, transport = rate[r] == 48000 || rate[r] == 96000 ? 48000 : 44100, sizes[12], sound, last;
            begin(PC_PORT_WAVECYCLIC, 1);
            WhAudioPolicy.Quality = quality;
            openClient(&a, rate[r], 2, 16);
            assert(stream()->Rate == transport);
            for (i = 0; i < 12; ++i) {
                sizes[i] = i % 3 == 2 ? 4 : i % 3 ? 400 * 4 : 1000 * 4;
                play(&a, &w[i], waveA + total / 2, sizes[i]);
                total += sizes[i];
            }
            start(&a);
            for (i = 0; i < 1200 && !w[11].Irp.Completed; ++i) {
                ULONG k, end_ = 0;
                playMs(1);
                for (k = 0; k < 12; ++k) {
                    end_ += sizes[k];
                    if (w[k].Irp.Completed) assert(at(&a) >= end_);
                    if (k && w[k].Irp.Completed) assert(w[k - 1].Irp.Completed);
                }
            }
            assert(returned(&w[11], STATUS_SUCCESS) && at(&a) == total);
            /* As many frames as the audio lasts, the last ones included. */
            playMs(60);
            sound = firstSound();
            for (last = model.HeardBytes / 4; last && !heard()[2 * last - 1]; --last) ;
            i = (total / 4 * transport + rate[r] - 1) / rate[r];
            assert(last - sound >= i - 2 && last - sound <= i);
            closeFile(&a);
            end();
        }
}

/* A packet that goes over the ring's end keeps its bytes in one range, and
 * the position in it is exact. */
static void ringWrap(void)
{
    FILE_OBJECT a;
    WRITE w[8];
    ULONG i, base;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 48000, 2, 16);                     /* packets of 1,920 bytes in a ring of 7,056 */
    for (i = 0; i < 8; ++i) play(&a, &w[i], waveA + 2 * 960 * i, 3840);
    start(&a);
    base = 0;
    for (i = 0; i < 190; ++i) {
        ULONG sound, now;
        LIST_ENTRY *e;
        PC_PIN *pin = stream()->Pin;
        playMs(1);
        for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
            PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
            if (p->Offset == p->Length) assert(p->EndPosition - p->StartPosition == p->Length);
            /* Copied whole, over the ring's end too, unless the ring is full. */
            assert(!p->Offset || p->Offset == p->Length || pin->Ahead + pin->FrameSize >= pin->BufferSize);
        }
        sound = firstSound();
        now = model.HeardBytes / 4 > sound ? model.HeardBytes - 4 * sound : 0;
        if (now > 8 * 3840) now = 8 * 3840;
        assert(at(&a) == now && now >= base);
        base = now;
    }
    assert(!memcmp(heard() + 2 * firstSound(), waveA, 8 * 3840));
    for (i = 0; i < 8; ++i) assert(returned(&w[i], STATUS_SUCCESS));
    /* Fed one packet at a time, the port has less than two frames ahead and
     * writes silence, but never inside a packet. */
    base = model.Silences;
    for (i = 0; i < 60; ++i) {
        PC_PIN *pin = stream()->Pin;
        LIST_ENTRY *e;
        ULONG ms;
        playUnseen(4 * (300 + i * 7 % 150));
        play(&a, &w[i % 8], waveB, 1920);
        for (ms = i % 3 ? 8 : 12; ms; --ms) {
            for (e = pin->Packets.Flink; e != &pin->Packets; e = e->Flink) {
                PC_PACKET *p = CONTAINING_RECORD(e, PC_PACKET, Link);
                if (p->Offset == p->Length) assert(p->EndPosition - p->StartPosition == p->Length);
                /* Copied whole, over the ring's end too, unless the ring is full. */
                assert(!p->Offset || p->Offset == p->Length || pin->Ahead + pin->FrameSize >= pin->BufferSize);
            }
            playMs(1);
        }
        assert(i < 7 || w[(i + 1) % 8].Irp.Completed);
    }
    assert(model.Silences > base);
    closeFile(&a);
    end();
}

/* A client whose next request comes only as one returns: the port then has
 * less than two frames ahead for most of the time, and nothing may be put
 * between the requests. */
static void inTime(void)
{
    FILE_OBJECT a;
    WRITE w[2];
    ULONG i, sent = 2, back = 0;
    begin(PC_PORT_WAVECYCLIC, 1);
    ring = LONGRING;
    openClient(&a, 48000, 2, 16);
    for (i = 0; i < 2; ++i) play(&a, &w[i], waveA + 2 * 480 * i, 1920);
    start(&a);
    for (i = 0; i < 2000 && back < 40; ++i) {
        playMs(1);
        if (!w[back % 2].Irp.Completed) continue;
        if (sent < 40) {
            play(&a, &w[back % 2], waveA + 2 * 480 * sent, 1920);
            ++sent;
        }
        ++back;
    }
    assert(back == 40);
    playMs(60);
    assert(!memcmp(heard() + 2 * firstSound(), waveA, 40 * 1920));
    closeFile(&a);
    end();
}

/* Data that comes after the device has run into the silence is written a
 * frame past its position, never at it, and is heard whole. */
static void lateData(void)
{
    FILE_OBJECT a;
    WRITE w[2];
    ULONG i;
    PC_PIN *pin;
    begin(PC_PORT_WAVECYCLIC, 1);
    ring = LONGRING;
    openClient(&a, 48000, 2, 16);
    play(&a, &w[0], waveA, 1920);
    start(&a);
    for (i = 0; i < 100 && !w[0].Irp.Completed; ++i) playMs(1);
    assert(w[0].Irp.Completed);
    playMs(7);
    play(&a, &w[1], waveA + 2 * 480, 1920);
    pin = stream()->Pin;
    assert(!IsListEmpty(&pin->Packets));
    assert(CONTAINING_RECORD(pin->Packets.Blink, PC_PACKET, Link)->StartPosition + 4 > pin->Played + pin->FrameSize);
    assert(!(CONTAINING_RECORD(pin->Packets.Blink, PC_PACKET, Link)->StartPosition % 4));
    playMs(60);
    assert(w[1].Irp.Completed);
    for (i = firstSound() + 480; i < model.HeardBytes / 4 && !heard()[2 * i]; ++i) ;
    assert(i + 480 <= model.HeardBytes / 4 && !memcmp(heard() + 2 * i, waveA + 2 * 480, 1920));
    closeFile(&a);
    end();
}

/* WavePci: the position follows the miniport's cursor inside a mapping, also
 * after a STOP and a restart; the returns follow the mappings. */
static void pciPosition(void)
{
    FILE_OBJECT a;
    WRITE w[2];
    ULONG round;
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    for (round = 0; round < 3; ++round) {
        play(&a, &w[0], waveA, 3528);
        play(&a, &w[1], waveB, 3528);
        start(&a);
        playMs(3);
        assert(at(&a) == 132 * 4 && !w[0].Irp.Completed);
        /* A pause inside a mapping holds where the cursor is. */
        assert(setTo(&a, KSSTATE_PAUSE) == 0 && at(&a) == 132 * 4);
        playMs(5);
        assert(at(&a) == 132 * 4 && setTo(&a, KSSTATE_RUN) == 0);
        playMs(20);
        assert(returned(&w[0], STATUS_SUCCESS) && !w[1].Irp.Completed && at(&a) > 3528 && at(&a) < 7056);
        stop(&a);
        assert(returned(&w[1], STATUS_CANCELLED) && at(&a) == 0);
    }
    closeFile(&a);
    end();
}

/* A WavePci miniport may return packets in any order; the clients' bytes
 * are counted in the order they were mixed. */
static void outOfOrder(void)
{
    FILE_OBJECT a, b;
    WRITE wa[4], wb;
    ULONG i;
    MODEL *s;
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 44100, 2, 16);
    for (i = 0; i < 4; ++i) play(&a, &wa[i], waveA + 2 * 441 * i, 1764);
    play(&b, &wb, waveB, 1764);
    start(&b);
    start(&a);
    s = stream();
    /* The third packet's mappings come back first. */
    {
        PC_PIN *pin = s->Pin;
        PC_PACKET *third = CONTAINING_RECORD(pin->Packets.Flink->Flink->Flink, PC_PACKET, Link);
        for (i = 0; i < s->GivenCount;) {
            ULONG k;
            PC_PACKET *owner = NULL;
            PVOID tag = s->Given[i].Tag;
            for (k = 0; k < pin->MapCount; ++k) if (pin->Map[k].Tag == tag) owner = pin->Map[k].Packet;
            if (owner != third) { ++i; continue; }
            memmove(&s->Given[i], &s->Given[i + 1], (--s->GivenCount - i) * sizeof(s->Given[0]));
            irql = DISPATCH_LEVEL;
            pciReleaseMapping((PPORTWAVEPCISTREAM)&pin->PciStreamVtbl, tag);
            irql = PASSIVE_LEVEL;
        }
    }
    for (i = 0; i < 4; ++i) assert(!wa[i].Irp.Completed);
    assert(!wb.Irp.Completed);
    model.Backwards = TRUE;
    playMs(200);
    for (i = 0; i < 4; ++i) assert(returned(&wa[i], STATUS_SUCCESS));
    assert(returned(&wb, STATUS_SUCCESS) && at(&a) == 4 * 1764 && at(&b) == 1764 && highestCompletion == DISPATCH_LEVEL);
    closeFile(&a);
    closeFile(&b);
    end();
}

/* The packets are queued before the pin first runs, and a restart with
 * nothing queued still leaves it running. */
static void priming(void)
{
    FILE_OBJECT a;
    WRITE w;
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &w, waveA, 4 * 1764);
    assert(setTo(&a, KSSTATE_RUN) == 0 && model.QueuedAtRun == 4);
    playMs(60);
    assert(returned(&w, STATUS_SUCCESS));
    stop(&a);
    start(&a);
    assert(stream()->State == KSSTATE_RUN);
    play(&a, &w, waveB, 1764);
    playMs(20);
    assert(returned(&w, STATUS_SUCCESS) && at(&a) == 1764);
    closeFile(&a);
    end();
}

/* A pause of one client while another plays on, and of both. */
static void pausing(void)
{
    ULONG kind;
    for (kind = PC_PORT_WAVEPCI; kind <= PC_PORT_WAVECYCLIC; ++kind) {
        FILE_OBJECT a, b;
        WRITE wa[2], wb[2];
        ULONGLONG hold;
        ULONG i;
        begin(kind, 1);
        openClient(&a, 44100, 2, 16);
        openClient(&b, 44100, 2, 16);
        for (i = 0; i < 2; ++i) {
            play(&a, &wa[i], waveA + 2 * 4410 * i, 4 * 4410);
            play(&b, &wb[i], waveB + 2 * 4410 * i, 4 * 4410);
        }
        start(&a);
        start(&b);
        playMs(57);
        assert(setTo(&a, KSSTATE_PAUSE) == 0);
        hold = at(&a);
        assert(hold > 0 && hold < 4 * 4410 && stream()->State == KSSTATE_RUN);
        for (i = 0; i < 95; ++i) { playMs(1); assert(at(&a) == hold); }
        assert(!wa[0].Irp.Completed && returned(&wb[0], STATUS_SUCCESS));
        assert(setTo(&a, KSSTATE_RUN) == 0);
        playMs(1);
        assert(at(&a) <= hold + 4 * 441 * 4);
        playMs(5);
        assert(at(&a) >= hold);
        assert(setTo(&a, KSSTATE_PAUSE) == 0 && setTo(&b, KSSTATE_PAUSE) == 0 && stream()->State == KSSTATE_PAUSE);
        hold = at(&b);
        playMs(50);
        assert(at(&b) == hold);
        assert(setTo(&a, KSSTATE_RUN) == 0 && setTo(&b, KSSTATE_RUN) == 0);
        playMs(400);
        /* What was in the queue at a pause has played and is not counted
         * again: the position ends short of the bytes by it. */
        assert(returned(&wa[1], STATUS_SUCCESS) && returned(&wb[1], STATUS_SUCCESS) && at(&b) <= 8 * 4410);
        assert(at(&a) < 8 * 4410 && at(&a) > 8 * 4410 - 2 * 4 * 4 * 441);
        closeFile(&a);
        closeFile(&b);
        end();
    }
}

/* STOP: a lone client's tail is cut; under another client's audio nothing
 * is; neither leaves a byte in the stopped client's next run. */
/* A packet the port has taken off its queue, before its completion gets to
 * the mixer, is played: a client restarted between the two moves on from
 * where it paused. And the mixer's writes need no memory of their own. */
static void handOff(void)
{
    FILE_OBJECT a, b;
    WRITE wa, wb;
    ULONGLONG held, now;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 44100, 2, 16);
    play(&a, &wa, waveA, 4 * 4410);
    play(&b, &wb, waveB, 4 * 4410);
    start(&a);
    start(&b);
    playMs(15);
    assert(setTo(&a, KSSTATE_PAUSE) == 0);
    held = at(&a);
    {
        PC_MIXER *m = port.Mixer[0];
        PC_PIN *pin = m->Transport->Pin;
        PC_PACKET *p;
        LIST_ENTRY taken;
        KIRQL old;
        InitializeListHead(&taken);
        KeAcquireSpinLock(&pin->Lock, &old);
        p = CONTAINING_RECORD(pin->Packets.Flink, PC_PACKET, Link);
        assert(&p->Link != &pin->Packets);
        p->Offset = p->Length;
        retirePacket(pin, p, &taken, STATUS_SUCCESS);
        KeReleaseSpinLock(&pin->Lock, old);
        assert(setTo(&a, KSSTATE_RUN) == 0);
        now = at(&a);
        assert(now == held);
        PcFinishStreamIrps(&taken);
        assert(at(&a) == held);
    }
    failAllocation = TRUE;
    playMs(150);
    failAllocation = FALSE;
    assert(at(&b) == 4 * 4410 && returned(&wa, STATUS_SUCCESS) && returned(&wb, STATUS_SUCCESS));
    closeFile(&a);
    closeFile(&b);
    end();
}

static void stopping(void)
{
    ULONG kind;
    for (kind = PC_PORT_WAVEPCI; kind <= PC_PORT_WAVECYCLIC; ++kind) {
        FILE_OBJECT a, b;
        WRITE wa, wb;
        begin(kind, 1);
        openClient(&a, 44100, 2, 16);
        play(&a, &wa, waveA, 4 * 4410);
        start(&a);
        playMs(15);
        model.StateCount = 0;
        stop(&a);
        assert(returned(&wa, STATUS_CANCELLED) && at(&a) == 0 && IsListEmpty(&stream()->Pin->Packets));
        assert(stream()->State == KSSTATE_PAUSE);
        model.HeardBytes = 0;
        play(&a, &wa, waveB, 1764);
        start(&a);
        playMs(20);
        assert(returned(&wa, STATUS_SUCCESS) && at(&a) == 1764);
        assert(!memcmp(heard() + 2 * firstSound(), waveB, 1764));
        /* B paused with audio queued: it survives A's stop. */
        openClient(&b, 44100, 2, 16);
        play(&a, &wa, waveA, 4 * 4410);
        play(&b, &wb, waveB, 4 * 1323);
        start(&b);
        playMs(35);
        assert(setTo(&b, KSSTATE_PAUSE) == 0);
        model.StateCount = 0;
        stop(&a);
        assert(!IsListEmpty(&stream()->Pin->Packets) && at(&a) == 0 && !wb.Irp.Completed);
        play(&a, &wa, waveA, 1764);
        assert(setTo(&b, KSSTATE_RUN) == 0);
        playMs(100);
        assert(returned(&wb, STATUS_SUCCESS) && at(&b) == 4 * 1323 && at(&a) == 0 && !wa.Irp.Completed);
        start(&a);
        playMs(60);
        assert(returned(&wa, STATUS_SUCCESS) && at(&a) == 1764);
        closeFile(&a);
        closeFile(&b);
        end();
    }
}

/* Section 4.6: the rate changes only at rest. */
static void rates(void)
{
    FILE_OBJECT a, b;
    WRITE wa, wb;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 48000, 2, 16);
    play(&a, &wa, waveA, 4 * 4410);
    play(&b, &wb, waveB, 4 * 4800);
    start(&a);
    start(&b);
    assert(stream()->Rate == 44100 && model.Creates == 1);
    playMs(300);
    assert(returned(&wa, STATUS_SUCCESS) && returned(&wb, STATUS_SUCCESS));
    stop(&a);
    stop(&b);
    /* B alone, from rest: 48,000 Hz and bit for bit. */
    model.HeardBytes = 0;
    play(&b, &wb, waveB, 4 * 4800);
    start(&b);
    assert(stream()->Rate == 48000 && model.Creates == 2 && model.Closes == 1);
    playMs(200);
    assert(returned(&wb, STATUS_SUCCESS) && !memcmp(heard() + 2 * firstSound(), waveB, 4 * 4800));
    /* A paused client that holds begun audio keeps the rate. */
    play(&b, &wb, waveB, 4 * 4800);
    playMs(20);
    stop(&a);
    assert(setTo(&b, KSSTATE_PAUSE) == 0);
    play(&a, &wa, waveA, 4 * 441);
    start(&a);
    assert(stream()->Rate == 48000 && model.Creates == 2);
    playMs(100);
    stop(&a);
    stop(&b);
    /* The new rate refused: the order's next, and the mixer goes on. */
    model.RefusedRate = 44100;
    play(&a, &wa, waveA, 4 * 441);
    start(&a);
    assert(stream()->Rate == 48000);
    playMs(60);
    assert(returned(&wa, STATUS_SUCCESS) && model.Made == 3);
    /* And not asked for again at each start. */
    stop(&a);
    start(&a);
    assert(model.Made == 3);
    /* No format at all: the clients end as a removed device's. */
    closeFile(&a);
    closeFile(&b);
    end();
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 48000, 2, 16);
    model.OnlyRate = 1;
    play(&b, &wb, waveB, 4 * 480);
    assert(!NT_SUCCESS(setTo(&b, KSSTATE_RUN)) && returned(&wb, STATUS_DEVICE_REMOVED));
    assert(writeTo(&a, &wa, waveA, 4) == STATUS_DEVICE_REMOVED);
    {
        FILE_OBJECT c;
        NTSTATUS status;
        makeRequest(44100, 2, 16);
        assert(!tryRequest(&c, &status));
    }
    closeFile(&a);
    closeFile(&b);
    end();
}

/* A cancelled request returns at once; a later one when its own bytes have
 * played; both orders of a cancel and a return that meet. */
static void cancelling(void)
{
    FILE_OBJECT a;
    WRITE w[3];
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &w[0], waveA, 4 * 4410);
    play(&a, &w[1], waveB, 4 * 4410);
    play(&a, &w[2], waveB, 4 * 441);
    start(&a);
    playMs(5);
    cancelIrp(&w[0].Irp);                             /* partly mixed */
    cancelIrp(&w[1].Irp);                             /* not begun */
    assert(returned(&w[0], STATUS_CANCELLED) && returned(&w[1], STATUS_CANCELLED) && !w[2].Irp.Completed);
    playMs(60);
    assert(returned(&w[2], STATUS_SUCCESS) && at(&a) == 5 * 4 * 441);
    /* The return first: the cancel finds nothing to do. */
    cancelIrp(&w[2].Irp);
    /* Called, but not yet at the lock, when the request's audio has played:
     * the routine completes it. */
    play(&a, &w[0], waveA, 1764);
    {
        CANCEL routine = w[0].Irp.CancelRoutine;
        w[0].Irp.CancelRoutine = NULL;
        w[0].Irp.Cancel = TRUE;
        playMs(20);
        assert(!w[0].Irp.Completed && at(&a) == 6 * 4 * 441);
        cancelLock.Held = 1;
        irql = DISPATCH_LEVEL;
        w[0].Irp.CancelIrql = PASSIVE_LEVEL;
        routine(NULL, &w[0].Irp);
        assert(w[0].Irp.Completed);
    }
    /* Cancelled before the write reached the queue. */
    {
        IO_STACK_LOCATION s;
        memset(&s, 0, sizeof(s));
        memset(&w[1], 0, sizeof(w[1]));
        w[1].Header.Size = sizeof(w[1].Header);
        w[1].Header.Data = waveA;
        w[1].Header.DataUsed = w[1].Header.FrameExtent = 1764;
        w[1].Irp.RequestorMode = UserMode;
        w[1].Irp.UserBuffer = &w[1].Header;
        w[1].Irp.Cancel = TRUE;
        s.Parameters.DeviceIoControl.OutputBufferLength = sizeof(w[1].Header);
        assert(PcMixWrite(a.FsContext, &w[1].Irp, &s) == STATUS_PENDING && returned(&w[1], STATUS_CANCELLED));
    }
    closeFile(&a);
    end();
}

/* What a write may be, and how much a client may queue. */
static void limits(void)
{
    static UCHAR big[0x40004];
    FILE_OBJECT a;
    WRITE w[17];
    NTSTATUS status;
    ULONG i;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    assert(writeTo(&a, &w[0], waveA, 6) == STATUS_INVALID_PARAMETER);
    assert(writeTo(&a, &w[0], big, 0x40004) == STATUS_INSUFFICIENT_RESOURCES);
    assert(writeTo(&a, &w[0], big, 0x40000) == STATUS_PENDING);
    assert(writeTo(&a, &w[1], waveA, 4) == STATUS_INSUFFICIENT_RESOURCES);
    stop(&a);
    start(&a);
    assert(setTo(&a, KSSTATE_PAUSE) == 0);
    for (i = 0; i < 16; ++i) assert(writeTo(&a, &w[i], waveA, 4) == STATUS_PENDING);
    assert(writeTo(&a, &w[16], waveA, 4) == STATUS_INSUFFICIENT_RESOURCES);
    /* A request of no bytes returns in its turn. */
    stop(&a);
    play(&a, &w[0], waveA, 1764);
    play(&a, &w[1], waveA, 0);
    assert(!w[1].Irp.Completed);
    start(&a);
    playMs(30);
    assert(returned(&w[0], STATUS_SUCCESS) && returned(&w[1], STATUS_SUCCESS));
    play(&a, &w[1], waveA, 0);
    assert(returned(&w[1], STATUS_SUCCESS));
    failAllocation = TRUE;
    assert(writeTo(&a, &w[2], waveA, 4) == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = FALSE;
    /* A header that says more than its frame, and a bad size. */
    {
        IO_STACK_LOCATION s;
        memset(&s, 0, sizeof(s));
        memset(&w[3], 0, sizeof(w[3]));
        w[3].Header.Size = 40;
        w[3].Irp.UserBuffer = &w[3].Header;
        w[3].Irp.RequestorMode = UserMode;
        s.Parameters.DeviceIoControl.OutputBufferLength = sizeof(w[3].Header);
        assert(PcMixWrite(a.FsContext, &w[3].Irp, &s) == STATUS_INVALID_BUFFER_SIZE);
        w[3].Header.Size = 0;
        w[3].Header.DataUsed = 4;
        assert(PcMixWrite(a.FsContext, &w[3].Irp, &s) == STATUS_INVALID_BUFFER_SIZE);
    }
    /* Sixteen clients, not seventeen. */
    {
        FILE_OBJECT more[15], one;
        for (i = 0; i < 15; ++i) openClient(&more[i], 44100, 2, 16);
        makeRequest(44100, 2, 16);
        assert(tryRequest(&one, &status) && status == STATUS_UNSUCCESSFUL && !one.FsContext);
        for (i = 0; i < 15; ++i) closeFile(&more[i]);
    }
    closeFile(&a);
    end();
}

/* More work than one pass takes goes on in the DPC's next one: converted
 * down, a DPC pass that fills every free packet and still has audio. */
static void raceWrite(void)
{
    /* Another processor's DPC while this thread submits. */
    runOneDpc();
}
static void budget(void)
{
    FILE_OBJECT a;
    WRITE w[6];
    ULONG i;
    PC_MIXER *m;
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    m = port.Mixer[0];
    for (i = 0; i < 6; ++i) assert(writeTo(&a, &w[i], waveA + 2 * 441 * i, 1764) == STATUS_PENDING);
    /* Every packet plays at once: each build frees its packet, and only the
     * budget ends the pass; the DPC takes up what is left. */
    model.Instant = TRUE;
    irql = PASSIVE_LEVEL;
    dpcRuns = 0;
    assert(setTo(&a, KSSTATE_RUN) == 0);
    assert(dpcs && at(&a) == 4 * 1764 && w[3].Irp.Completed && !w[4].Irp.Completed);
    runOneDpc();
    assert(at(&a) == 6 * 1764);
    runDpcs();
    model.Instant = FALSE;
    for (i = 0; i < 6; ++i) assert(returned(&w[i], STATUS_SUCCESS));
    /* The same with each DPC run at once by another processor: it finds
     * the thread building, and what the thread leaves is still taken up. */
    stop(&a);
    for (i = 0; i < 6; ++i) assert(writeTo(&a, &w[i], waveA + 2 * 441 * i, 1764) == STATUS_PENDING);
    assert(setTo(&a, KSSTATE_ACQUIRE) == 0 && setTo(&a, KSSTATE_PAUSE) == 0);
    model.Instant = secondProcessor = TRUE;
    assert(setTo(&a, KSSTATE_RUN) == 0);
    secondProcessor = model.Instant = FALSE;
    for (i = 0; i < 6; ++i) assert(returned(&w[i], STATUS_SUCCESS));
    /* A DPC that comes while a thread builds leaves the work to it, and the
     * packets keep their order. */
    stop(&a);
    model.HeardBytes = 0;
    for (i = 0; i < 6; ++i) assert(writeTo(&a, &w[i], waveB + 2 * 441 * i, 1764) == STATUS_PENDING);
    {
        KIRQL old;
        KeAcquireSpinLock(&m->Lock, &old);
        wakeDpc(m);
        KeReleaseSpinLock(&m->Lock, old);
    }
    model.OnMapping = raceWrite;
    start(&a);
    playMs(100);
    assert(!memcmp(heard() + 2 * firstSound(), waveB, 6 * 1764));
    for (i = 0; i < 6; ++i) assert(returned(&w[i], STATUS_SUCCESS));
    closeFile(&a);
    end();
}

static void cleanup(void)
{
    FILE_OBJECT a, b;
    WRITE wa, wb, late;
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    openClient(&b, 22050, 1, 16);
    play(&a, &wa, waveA, 4 * 4410);
    play(&b, &wb, waveB, 2 * 4410);
    start(&a);
    start(&b);
    playMs(15);
    lockFiles();
    PcMixCleanup(a.FsContext);
    unlockFiles();
    assert(returned(&wa, STATUS_CANCELLED) && stream()->State == KSSTATE_RUN);
    assert(writeTo(&a, &late, waveA, 4) == STATUS_CANCELLED);
    assert(setTo(&a, KSSTATE_RUN) == STATUS_CANCELLED);
    lockFiles();
    PcMixClose(a.FsContext);
    unlockFiles();
    playMs(250);
    assert(returned(&wb, STATUS_SUCCESS) && at(&b) == 2 * 4410);
    /* The last close with a packet queued and a DPC waiting to run. */
    assert(writeTo(&b, &wb, waveB, 2 * 4410) == STATUS_PENDING && dpcs);
    runDpcs();
    assert(writeTo(&b, &late, waveB, 2 * 441) == STATUS_PENDING && dpcs);
    closeFile(&b);
    assert(returned(&wb, STATUS_CANCELLED) && returned(&late, STATUS_CANCELLED) && !port.Mixer[0]);
    end();
    /* A miniport that refuses a step of the last stop. */
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &wa, waveA, 4 * 4410);
    start(&a);
    model.RefuseFrom = KSSTATE_RUN;
    model.RefuseTo = KSSTATE_PAUSE;
    closeFile(&a);
    assert(returned(&wa, STATUS_CANCELLED) || returned(&wa, STATUS_DEVICE_REMOVED));
    model.RefuseTo = model.RefuseFrom;
    end();
}

/* A miniport that keeps its mappings through a stop: the client goes on over
 * a new pin, and the old packets live until the mappings come back. */
static void lateMapping(void)
{
    FILE_OBJECT a;
    WRITE w;
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &w, waveA, 4 * 4410);
    start(&a);
    playMs(5);
    model.KeepMappings = TRUE;
    stop(&a);
    assert(returned(&w, STATUS_CANCELLED) && model.Creates == 2 && model.Closes == 1);
    model.HeardBytes = 0;
    play(&a, &w, waveB, 1764);
    start(&a);
    playMs(20);
    assert(returned(&w, STATUS_SUCCESS) && at(&a) == 1764 && !memcmp(heard() + 2 * firstSound(), waveB, 1764));
    /* The same at a close. */
    play(&a, &w, waveA, 4 * 4410);
    model.KeepMappings = TRUE;
    closeFile(&a);
    end();
    /* And with no pin to be had again: the clients end. */
    begin(PC_PORT_WAVEPCI, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &w, waveA, 4 * 4410);
    start(&a);
    model.KeepMappings = TRUE;
    model.OnlyRate = 1;
    assert(setTo(&a, KSSTATE_PAUSE) == 0 && !NT_SUCCESS(setTo(&a, KSSTATE_STOP)));
    assert(writeTo(&a, &w, waveA, 4) == STATUS_DEVICE_REMOVED);
    closeFile(&a);
    end();
}

/* The device goes, with packets queued and with none; a pin that refuses
 * to run is the same to the clients. */
static void removal(void)
{
    ULONG with;
    FILE_OBJECT a, b;
    WRITE wa, wb;
    for (with = 0; with < 2; ++with) {
        LIST_ENTRY done;
        PC_PIN *pin;
        KIRQL old;
        begin(PC_PORT_WAVECYCLIC, 1);
        openClient(&a, 44100, 2, 16);
        openClient(&b, 44100, 2, 16);
        play(&a, &wa, waveA, 4 * 4410);
        play(&b, &wb, waveB, 4 * 4410);
        if (with) { start(&a); playMs(12); }
        pin = stream()->Pin;
        InitializeListHead(&done);
        lockFiles();
        KeAcquireSpinLock(&pin->Lock, &old);
        pin->Removed = TRUE;
        retireAllPackets(pin, &done, STATUS_DEVICE_REMOVED);
        KeReleaseSpinLock(&pin->Lock, old);
        PcMixRemoved(&port);
        unlockFiles();
        PcFinishStreamIrps(&done);
        runDpcs();
        assert(returned(&wa, STATUS_DEVICE_REMOVED) && returned(&wb, STATUS_DEVICE_REMOVED));
        assert(writeTo(&a, &wa, waveA, 4) == STATUS_DEVICE_REMOVED);
        at(&a);
        closeFile(&a);
        closeFile(&b);
        end();
    }
    begin(PC_PORT_WAVECYCLIC, 1);
    openClient(&a, 44100, 2, 16);
    play(&a, &wa, waveA, 4 * 4410);
    model.RefuseFrom = KSSTATE_PAUSE;
    model.RefuseTo = KSSTATE_RUN;
    assert(!NT_SUCCESS(setTo(&a, KSSTATE_RUN)));
    runDpcs();
    assert(returned(&wa, STATUS_DEVICE_REMOVED));
    closeFile(&a);
    model.RefuseTo = model.RefuseFrom;
    end();
}

/* ------------------------------------------------- the audio requests */
static UNICODE_STRING servicePath;
static void setting(ULONG i, ULONG type, ULONG bytes, ULONG value)
{
    reg.Setting[i].There = TRUE;
    reg.Setting[i].Type = type;
    reg.Setting[i].Bytes = bytes;
    reg.Setting[i].Data[0] = value;
}
static void settings(void)
{
    static const ULONG processors[6] = { 0, 0x480, 0x543, 0x619, 0xf29, 0x100f43 };
    ULONG i;
    memset(&reg, 0, sizeof(reg));
    cpuSignature = 0;
    WhAudioInit(&servicePath);
    assert(WhAudioPolicy.VolumeControl == 1 && WhAudioPolicy.SoftwareMixer == 1 && !WhAudioPolicy.Quality && WhAudioPolicy.BestAllowed);
    reg.Service = TRUE;
    setting(0, REG_DWORD, 4, 0);
    setting(1, REG_DWORD, 4, 2);
    setting(2, REG_DWORD, 4, 2);
    for (i = 0; i < 6; ++i) {                   /* no CPUID, a 486, a Pentium and later ones: the setting is used */
        cpuSignature = processors[i];
        WhAudioInit(&servicePath);
        assert(!WhAudioPolicy.VolumeControl && WhAudioPolicy.SoftwareMixer == 2 && WhAudioPolicy.QualitySetting == 2 &&
               WhAudioPolicy.Quality == 2 && WhAudioPolicy.BestAllowed);
    }
    setting(0, REG_DWORD, 4, 2);
    setting(1, REG_SZ, 4, 0);
    setting(2, REG_DWORD, 8, 1);
    WhAudioInit(&servicePath);
    assert(WhAudioPolicy.VolumeControl == 1 && WhAudioPolicy.SoftwareMixer == 1 && !WhAudioPolicy.Quality && !keysOpen);
}

typedef struct { IRP Irp; union { WH_MIXER_STATE State; WH_MIXER_ENDPOINT Endpoint; WH_MIXER_SET Set; WH_MIXER_WAIT Wait; WK_AUDIO_POLICY Policy; } B; } CONTROL;
static NTSTATUS ask(CONTROL *c, FILE_OBJECT *file, ULONG code, ULONG in, ULONG out)
{
    NTSTATUS status = 77;
    IO_STACK_LOCATION *s = &c->Irp.Stack[0];
    memset(&c->Irp, 0, sizeof(c->Irp));
    c->Irp.AssociatedIrp.SystemBuffer = &c->B;
    s->FileObject = file;
    s->Parameters.DeviceIoControl.IoControlCode = code;
    s->Parameters.DeviceIoControl.InputBufferLength = in;
    s->Parameters.DeviceIoControl.OutputBufferLength = out;
    assert(WhAudioControl(&c->Irp, s, &status) && status != 77);
    return status;
}
static FILE_OBJECT reader;
static NTSTATUS state(CONTROL *c, ULONG number, ULONG pin)
{
    c->B.Endpoint.Interface = number;
    c->B.Endpoint.Pin = pin;
    return ask(c, &reader, WH_IOCTL_MIXER_GET, sizeof(c->B.Endpoint), sizeof(c->B.State));
}
static NTSTATUS change(CONTROL *c, FILE_OBJECT *file, ULONG number, ULONG line, ULONG mask, ULONG volume, ULONG mute)
{
    c->B.Set.Interface = number;
    c->B.Set.Pin = 0;
    c->B.Set.Line = line;
    c->B.Set.Mask = mask;
    c->B.Set.Volume = volume;
    c->B.Set.Mute = mute;
    return ask(c, file, WH_IOCTL_MIXER_SET, sizeof(c->B.Set), sizeof(c->B.State));
}
static void runWork(void)
{
    WORK_QUEUE_ITEM *w = queuedWork;
    queuedWork = NULL;
    assert(w);
    w->Run(w->Context);
}
/* As a new start of the host finds them. */
static void restart(void)
{
    while (outputs) {
        AUDIO_OUTPUT *o = outputs;
        outputs = o->Next;
        WhFree(o);
    }
    while (levels) {
        AUDIO_LEVELS *l = levels;
        levels = l->Next;
        WhFree(l);
    }
}
static void face(ULONG number, const char *name) { faces[number] = name; }
static void unplug(ULONG number)
{
    faces[number] = NULL;
    WhAudioRetire(number);
}
static void freshAudio(void)
{
    memset(&reg, 0, sizeof(reg));
    restart();
    memset(faces, 0, sizeof(faces));
    face(3, "drv#dev#Wave");
    face(4, "drv#dev#2#Wave");
    filterOpens = 0;
    memset(streams, 0, sizeof(streams));
    waitCount = systemRuns = 0;
    saveQueued = FALSE;
    queuedWork = NULL;
    WhAudioInit(&servicePath);
}

static void levelsSaved(void)
{
    CONTROL c, d;
    ULONG first;
    freshAudio();
    assert(ask(&c, &reader, WH_IOCTL_AUDIO_POLICY, 0, sizeof(c.B.Policy)) == STATUS_SUCCESS && c.B.Policy.VolumeControl == 1 &&
           c.Irp.IoStatus.Information == sizeof(c.B.Policy));
    assert(ask(&c, &reader, WH_IOCTL_AUDIO_POLICY, 0, 8) == STATUS_INVALID_PARAMETER);
    assert(state(&c, 9, 0) == STATUS_INVALID_PARAMETER && state(&c, 3, 256) == STATUS_INVALID_PARAMETER);
    assert(ask(&c, &reader, WH_IOCTL_MIXER_GET, 4, sizeof(c.B.State)) == STATUS_INVALID_PARAMETER);
    assert(state(&c, 3, 0) == STATUS_SUCCESS && c.B.State.Version == 1 && c.B.State.Master == 0xffffffffu &&
           c.B.State.Wave == 0xffffffffu && !c.B.State.Mute && !c.B.State.Active && systemRuns == 2);
    first = c.B.State.Generation;
    /* Volume and mute of one line, by two programs, keep each other. */
    assert(change(&c, &reader, 3, 2, WH_MIXER_MASK_VOLUME, 0x12345678, 1) == 0 && c.B.State.Wave == 0x12345678 && !c.B.State.Mute);
    assert(change(&c, &reader, 3, 2, WH_MIXER_MASK_MUTE, 0, 1) == 0 && c.B.State.Wave == 0x12345678 && c.B.State.Mute == 2);
    assert(change(&c, &reader, 3, 1, 3, 0x40004000, 5) == 0 && c.B.State.Master == 0x40004000 && c.B.State.Mute == 3);
    assert(c.B.State.Generation == first + 3);
    /* The same again changes nothing and saves nothing. */
    assert(!reg.Saves);
    runWork();
    assert(reg.Saves == 1 && reg.Level[0] == 0x40004000 && reg.Level[1] == 0x12345678 && reg.Level[2] == 3 && sameWide(reg.Name, "drv#dev#Wave#0"));
    assert(change(&c, &reader, 3, 1, 3, 0x40004000, 1) == 0 && c.B.State.Generation == first + 3 && !queuedWork);
    /* A change while a save runs is saved too. */
    assert(change(&c, &reader, 3, 1, 1, 7, 0) == 0);
    assert(change(&c, &reader, 4, 1, 1, 9, 0) == 0 && queuedWork);
    runWork();
    assert(reg.Saves == 3 && !queuedWork);
    assert(change(&c, &reader, 3, 4, 1, 7, 0) == STATUS_INVALID_PARAMETER && change(&c, &reader, 3, 0, 1, 7, 0) == STATUS_INVALID_PARAMETER);
    assert(change(&c, &reader, 3, 1, 4, 7, 0) == STATUS_INVALID_PARAMETER && change(&c, &reader, 8, 1, 1, 7, 0) == STATUS_INVALID_PARAMETER);
    assert(change(&c, &reader, 4, 1, 1, 0x00110011, 0) == 0);      /* the model keeps the last key saved */
    runWork();
    /* At the next start the levels come back; for a value that is not whole,
     * or has an unknown mute bit, silence does, never the full level. */
    first = reg.Level[0];
    {
        ULONG round;
        for (round = 0; round < 5; ++round) {
            restart();
            reg.LevelType = round == 1 ? REG_SZ : REG_BINARY;
            reg.LevelBytes = round == 2 ? 8 : round == 4 ? 16 : 12;
            reg.Level[2] = round == 3 ? 8 : 1;
            assert(state(&d, 4, 0) == 0 && d.B.State.Master == (round ? 0 : first) && !d.B.State.Wave == (round != 0) &&
                   d.B.State.Mute == (round ? 0 : 1u));
        }
    }
    /* The user's next change replaces it. One that cannot be read is an error. */
    assert(change(&c, &reader, 4, 1, 1, 0x30003000, 0) == 0);
    runWork();
    assert(reg.LevelBytes == 12 && reg.Level[0] == 0x30003000 && !reg.Level[1] && !reg.Level[2]);
    restart();
    reg.RefuseRead = TRUE;
    assert(state(&d, 4, 0) == STATUS_INVALID_PARAMETER);
    reg.RefuseRead = FALSE;
    assert(state(&d, 4, 0) == 0 && d.B.State.Master == 0x30003000);
    restart();
    assert(!keysOpen && !allocations && irql == PASSIVE_LEVEL);
}

static ULONG masterOf(ULONG number)
{
    CONTROL c;
    assert(state(&c, number, 0) == 0);
    return c.B.State.Master;
}
static void setMaster(ULONG number, ULONG level)
{
    CONTROL c;
    assert(change(&c, &reader, number, 1, 1, level, 0) == 0);
}

/* Whatever has one key has one level, from the first request to the host's
 * end: only a user's change moves it. */
static void shared(void)
{
    static const char kind[] = "drv#usb#Wave";
    FILE_OBJECT player = {0};
    CONTROL c;
    freshAudio();
    /* A device with no instance ID that lasts, gone and there again under
     * another interface: before its change is saved, and after. */
    face(10, kind);
    setMaster(10, 0x20002000);
    unplug(10);
    assert(state(&c, 10, 0) == STATUS_INVALID_PARAMETER);
    face(11, kind);
    assert(masterOf(11) == 0x20002000);
    runWork();
    assert(reg.Saves == 1 && reg.Level[0] == 0x20002000);
    unplug(11);
    face(12, kind);
    assert(masterOf(12) == 0x20002000);
    /* A second of the kind: one level, whichever is set, comes or goes. */
    face(13, kind);
    assert(masterOf(13) == 0x20002000);
    setMaster(13, 0x30003000);
    assert(masterOf(12) == 0x30003000);
    setMaster(12, 0x10001000);
    unplug(12);
    assert(masterOf(13) == 0x10001000);
    unplug(13);
    face(14, kind);
    assert(masterOf(14) == 0x10001000);
    runWork();
    assert(reg.Level[0] == 0x10001000 && !reg.Level[2]);
    /* One filter under two spellings of its reference. */
    face(15, "drv#usb#WAVE");
    setMaster(14, 0x08000800);
    assert(masterOf(15) == 0x08000800);
    runWork();
    /* A save that fails changes nothing that is in force, and the next one
     * is made. */
    reg.Refuse = TRUE;
    setMaster(14, 0x04000400);
    runWork();
    unplug(14);
    unplug(15);
    face(16, kind);
    assert(reg.Level[0] == 0x08000800 && masterOf(16) == 0x04000400);
    reg.Refuse = FALSE;
    setMaster(16, 0x05000500);
    runWork();
    assert(reg.Level[0] == 0x05000500);
    /* What was not valid stays so until the user sets a level. */
    restart();
    reg.LevelBytes = 8;
    assert(!masterOf(16) && !queuedWork && reg.LevelBytes == 8);
    setMaster(16, 0x60006000);
    runWork();
    restart();
    assert(masterOf(16) == 0x60006000);
    /* A stream on a device that went ends as any other. */
    assert(change(&c, &player, 16, 3, 0, 0, 0) == 0 && c.B.State.Active == 1);
    unplug(16);
    face(17, kind);
    assert(state(&c, 17, 0) == 0 && c.B.State.Active == 1);
    WhAudioCleanup(&player);
    assert(state(&c, 17, 0) == 0 && !c.B.State.Active);
    restart();
    assert(!keysOpen && !allocations && !queuedWork && !interfaceLock);
}

static void givenAway(void) { unplug(3); face(3, "drv#dev#2#Wave"); }
static void disabled(void) { unplug(3); }

/* Only a pin that plays audio is taken, and there is no end of room. */
static void endpoints(void)
{
    static char names[40][20];
    CONTROL c;
    ULONG i, used = 0;
    const AUDIO_LEVELS *l;
    freshAudio();
    for (i = 1; i < 256; ++i) assert(state(&c, 3, i) == STATUS_INVALID_PARAMETER);
    assert(!outputs && !levels && filterOpens == 255);
    /* Disabled, or another device's, while the filter is asked. */
    whileAsked = disabled;
    assert(state(&c, 3, 0) == STATUS_INVALID_PARAMETER && !outputs);
    face(3, "drv#dev#Wave");
    whileAsked = givenAway;
    filterOpens = 0;
    assert(state(&c, 3, 0) == 0 && filterOpens == 2);
    unplug(3);
    face(3, "drv#dev#Wave");
    setMaster(3, 0x10001000);
    for (i = 0; i < 200; ++i) {                 /* attachments that came and went */
        face(5 + i % 40, i % 2 ? "drv#usb#Wave" : "drv#other#Wave");
        assert(state(&c, 5 + i % 40, 0) == 0);
        unplug(5 + i % 40);
    }
    assert(outputs && !outputs->Next);
    for (l = levels; l; l = l->Next) ++used;
    assert(used == 4);
    for (i = 0; i < 40; ++i) {                  /* and many at once */
        sprintf(names[i], "drv#n%u#Wave", (unsigned)i);
        face(5 + i, names[i]);
        assert(state(&c, 5 + i, 0) == 0 && c.B.State.Master == 0xffffffff);
    }
    assert(masterOf(3) == 0x10001000);
    runWork();
    restart();
    assert(!keysOpen && !allocations && !queuedWork);
}

static NTSTATUS await(CONTROL *c, FILE_OBJECT *file, ULONG known)
{
    c->B.Wait.Generation = known;
    return ask(c, file, WH_IOCTL_MIXER_WAIT, sizeof(c->B.Wait), sizeof(c->B.Wait));
}
static void waiting(void)
{
    static CONTROL many[257];
    CONTROL c, w, x;
    FILE_OBJECT one = {0}, two = {0}, player = {0}, other = {0};
    ULONG now, i;
    freshAudio();
    assert(state(&c, 3, 0) == 0);
    now = c.B.State.Generation;
    assert(await(&w, &one, now - 1) == 0 && w.B.Wait.Generation == now);
    assert(await(&w, &one, now) == STATUS_PENDING && w.Irp.Pending && !w.Irp.Completed);
    assert(change(&c, &reader, 3, 2, 1, 5, 0) == 0);
    assert(w.Irp.Completed && w.Irp.IoStatus.Status == 0 && w.B.Wait.Generation == now + 1 && w.Irp.IoStatus.Information == 4);
    now = c.B.State.Generation;
    /* A change made between a GET and the WAIT is not lost. */
    assert(change(&c, &reader, 3, 2, 1, 6, 0) == 0);
    assert(await(&w, &one, now) == 0 && w.B.Wait.Generation == now + 1);
    now = w.B.Wait.Generation;
    /* A cancel, a cleanup of one file only, and one cancelled before. */
    assert(await(&w, &one, now) == STATUS_PENDING && await(&x, &two, now) == STATUS_PENDING);
    cancelIrp(&w.Irp);
    assert(w.Irp.Completed && w.Irp.IoStatus.Status == STATUS_CANCELLED && !x.Irp.Completed && waitCount == 1);
    assert(await(&w, &one, now) == STATUS_PENDING);
    WhAudioCleanup(&two);
    assert(x.Irp.Completed && x.Irp.IoStatus.Status == STATUS_CANCELLED && !w.Irp.Completed);
    /* A cancel that has begun when the change comes: its routine ends it. */
    {
        CANCEL routine = w.Irp.CancelRoutine;
        w.Irp.CancelRoutine = NULL;
        w.Irp.Cancel = TRUE;
        assert(change(&c, &reader, 3, 2, 1, 7, 0) == 0 && !w.Irp.Completed);
        cancelLock.Held = 1;
        irql = DISPATCH_LEVEL;
        w.Irp.CancelIrql = PASSIVE_LEVEL;
        routine(NULL, &w.Irp);
        assert(w.Irp.Completed && !waitCount);
    }
    now = c.B.State.Generation;
    for (i = 0; i < 256; ++i) assert(await(&many[i], &one, now) == STATUS_PENDING);
    two.FsContext2 = NULL;                          /* another file */
    assert(await(&many[256], &two, now) == STATUS_INSUFFICIENT_RESOURCES);
    WhAudioCleanup(&one);
    assert(!waitCount);
    one.FsContext2 = NULL;
    /* Streams: the line is active from the first open to the last close,
     * and an open and a close between two looks still show. */
    assert(await(&w, &one, now) == STATUS_PENDING);
    assert(change(&c, &player, 3, 3, 0, 0, 0) == 0 && c.B.State.Active == 1 && c.B.State.Changes == 1 && w.Irp.Completed);
    assert(change(&c, &player, 3, 3, 0, 0, 0) == STATUS_INVALID_DEVICE_REQUEST);
    now = c.B.State.Generation;
    assert(change(&x, &other, 3, 3, 0, 0, 0) == 0 && x.B.State.Active == 2);
    WhAudioCleanup(&player);
    assert(state(&c, 3, 0) == 0 && c.B.State.Active == 1);
    WhAudioCleanup(&other);
    assert(state(&c, 3, 0) == 0 && !c.B.State.Active && c.B.State.Changes == 2 && c.B.State.Generation > now);
    /* Requests that were in dispatch when their file was cleaned up. */
    assert(await(&w, &player, c.B.State.Generation) == STATUS_CANCELLED && !waitCount && !w.Irp.Pending);
    assert(change(&c, &player, 3, 3, 0, 0, 0) == STATUS_CANCELLED);
    assert(state(&c, 3, 0) == 0 && !c.B.State.Active && c.B.State.Changes == 2);
    if (queuedWork) runWork();
    restart();
    assert(!dpcs && irql == PASSIVE_LEVEL && !allocations && !keysOpen);
}

#define TEST(name) { #name, name }
static const struct { const char *Name; void (*Run)(void); } tests[] = {
    TEST(lone), TEST(summed), TEST(interception), TEST(formats), TEST(completion), TEST(ringWrap), TEST(inTime), TEST(lateData), TEST(pciPosition), TEST(outOfOrder), TEST(priming),
    TEST(pausing), TEST(handOff), TEST(stopping), TEST(rates), TEST(cancelling), TEST(limits), TEST(budget), TEST(cleanup), TEST(lateMapping), TEST(removal),
    TEST(settings), { "levels", levelsSaved }, TEST(shared), TEST(endpoints), TEST(waiting)
};

int main(int count, char **names)
{
    ULONG i, ran = 0;
    for (i = 0; i < 96000; ++i) {
        waveA[2 * i] = (short)(1 + (i * 37) % 15000);     /* never 0, so silence is told from sound */
        waveA[2 * i + 1] = (short)(-1 - (int)((i * 41) % 15000));
        waveB[2 * i] = (short)(1 + (i * 53) % 14000);
        waveB[2 * i + 1] = (short)(-1 - (int)((i * 59) % 14000));
    }
    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i)
        if (count < 2 || !strcmp(names[1], tests[i].Name)) { tests[i].Run(); ++ran; }
    assert(ran);
    puts("pcmix_test: interception, mixing, positions, stops, rates, cancels, removal and rundown, and the audio requests passed");
    return 0;
}
