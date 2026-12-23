/* PortCls adapter, DMA, service, event and WaveRT regressions.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define PC_EXPORT static
#define FALSE 0
#define TRUE 1
#define KernelMode 0
#define NonPagedPool 0
#define DISPATCH_LEVEL 2
#define IO_NO_INCREMENT 0
#define Executive 0
#define NotificationEvent 0
#define PAGE_SHIFT 12
#define PAGE_SIZE (1U << PAGE_SHIFT)
#define ADDRESS_AND_SIZE_TO_SPAN_PAGES(address, bytes) \
    (((uintptr_t)(address) % PAGE_SIZE + (bytes) + PAGE_SIZE - 1) / PAGE_SIZE)
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER (-1)
#define STATUS_UNSUCCESSFUL (-2)
#define STATUS_NOT_FOUND (-3)
#define STATUS_INSUFFICIENT_RESOURCES (-4)
#define STATUS_INVALID_DEVICE_REQUEST (-5)
#define STATUS_DEVICE_REMOVED (-6)
#define STATUS_NOT_SUPPORTED (-7)
#define STATUS_NOT_IMPLEMENTED (-8)
#define STATUS_NOINTERFACE (-9)
#define NT_SUCCESS(status) ((status) >= 0)
#define PC_TAG_DEVICE 1234
#define KSPROPERTY_TYPE_SET 2
#define IOCTL_KS_PROPERTY 0x2f0003
#define CONTAINING_RECORD(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))

typedef void VOID, *PVOID;
typedef unsigned char BOOLEAN, *PUCHAR;
typedef int BOOL, NTSTATUS, KIRQL, KSPIN_LOCK, KEVENT, CCHAR, IO_ALLOCATION_ACTION;
typedef uint32_t ULONG, *PULONG, *PPFN_NUMBER;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER, PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;
typedef struct { ULONG Data1; uint16_t Data2, Data3; unsigned char Data4[8]; } GUID;
typedef const GUID *REFIID;
typedef struct Entry { struct Entry *Flink, *Blink; } LIST_ENTRY;
typedef struct Dpc KDPC, *PKDPC;
typedef void (*DPC_ROUTINE)(PKDPC, PVOID, PVOID, PVOID);
struct Dpc { DPC_ROUTINE Run; PVOID Context; int Queued; };
typedef struct { PKDPC Dpc; int Armed; } KTIMER;
typedef struct Device { PVOID DeviceExtension; CCHAR StackSize; } *PDEVICE_OBJECT;
typedef struct { PDEVICE_OBJECT DeviceObject; PVOID FsContext; } *PFILE_OBJECT;
typedef struct {
    int MajorFunction;
    PFILE_OBJECT FileObject;
    struct {
        struct { ULONG IoControlCode, InputBufferLength, OutputBufferLength; PVOID Type3InputBuffer; } DeviceIoControl;
    } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
typedef struct Irp {
    IO_STACK_LOCATION Stack;
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
    PVOID UserBuffer;
    int RequestorMode, Completed;
} *PIRP;
typedef struct { GUID Set; ULONG Id, Flags; } KSPROPERTY;
typedef struct { ULONG CopyProtect, Reserved, DigitalOutputDisable; } DRMRIGHTS, *PDRMRIGHTS;
typedef const DRMRIGHTS *PCDRMRIGHTS;
typedef struct { ULONG Flags; PDEVICE_OBJECT DeviceObject; PFILE_OBJECT FileObject; PVOID Context; } *PDRMFORWARD;
typedef struct { PVOID Address; ULONG Bytes; } MDL, *PMDL;

#define MmGetMdlVirtualAddress(mdl) ((mdl)->Address)
#define MmGetMdlByteCount(mdl) ((mdl)->Bytes)
#define WhCopy memmove
#define WhLog(...) ((void)0)

static KIRQL irql;
static int failAllocation, allocations;
static void *WhAlloc(int pool, size_t size)
{
    void *p;
    (void)pool;
    if (failAllocation) return NULL;
    p = calloc(1, size);
    assert(p);
    ++allocations;
    return p;
}
static void WhFree(void *p)
{
    if (p) { --allocations; free(p); }
}
static LONG WhInterlockedAdd(volatile LONG *value, LONG add) { return *value += add; }
static LONG WK_XCHG(volatile LONG *value, LONG next) { LONG old = *value; *value = next; return old; }
static LONG WK_CMPXCHG(volatile LONG *value, LONG next, LONG check)
{
    LONG old = *value;
    if (old == check) *value = next;
    return old;
}
static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    assert(irql <= DISPATCH_LEVEL && !*lock);
    *lock = 1; *old = irql; irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    assert(*lock);
    *lock = 0; irql = old;
}
static KIRQL KeGetCurrentIrql(void) { return irql; }
static void KeRaiseIrql(KIRQL new, KIRQL *old) { *old = irql; irql = new; }
static void KeLowerIrql(KIRQL old) { irql = old; }
static void KeInitializeEvent(KEVENT *event, int type, int set) { (void)type; *event = set; }
static void KeSetEvent(KEVENT *event, int boost, int wait) { (void)boost; (void)wait; *event = 1; }
static void KeWaitForSingleObject(KEVENT *event, int why, int mode, int alert, PVOID time)
{ (void)why; (void)mode; (void)alert; (void)time; assert(*event); }
/* The host's marked wait (record 0098) waits as the kernel's does here. */
#define WhWaitForSingleObject KeWaitForSingleObject
static void KeInitializeTimer(KTIMER *timer) { timer->Armed = 0; }
static void KeInitializeDpc(PKDPC dpc, DPC_ROUTINE fn, PVOID p) { dpc->Run = fn; dpc->Context = p; }
static BOOLEAN KeCancelTimer(KTIMER *timer) { int armed = timer->Armed; timer->Armed = 0; return armed; }
static void KeSetTimer(KTIMER *timer, LARGE_INTEGER due, PKDPC dpc)
{ (void)due; timer->Dpc = dpc; timer->Armed = 1; }
static ULONG KeQueryTimeIncrement(void) { return 100; }
static BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a, PVOID b)
{ (void)a; (void)b; if (dpc->Queued) return FALSE; dpc->Queued = 1; return TRUE; }
/* removeRaces: TRUE for a queued DPC that is not taken off, as NT 5 answers while another processor takes it off
 * to run it; the test then runs it as that processor would. */
static int removeRaces;
static BOOLEAN KeRemoveQueueDpc(PKDPC dpc)
{
    int queued = dpc->Queued;
    if (!removeRaces) dpc->Queued = 0;
    return queued;
}
static void invokeDpc(PKDPC dpc)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    dpc->Run(dpc, dpc->Context, NULL, NULL);
    KeLowerIrql(old);
}
static void runDpc(PKDPC dpc)
{
    assert(KeRemoveQueueDpc(dpc));
    invokeDpc(dpc);
}
static PKDPC expire(KTIMER *timer)
{
    assert(timer->Armed);
    timer->Armed = 0;
    assert(KeInsertQueueDpc(timer->Dpc, NULL, NULL));
    return timer->Dpc;
}

static void InitializeListHead(LIST_ENTRY *e) { e->Flink = e->Blink = e; }
static int IsListEmpty(LIST_ENTRY *e) { return e->Flink == e; }
static void InsertTailList(LIST_ENTRY *h, LIST_ENTRY *e)
{
    e->Blink = h->Blink; e->Flink = h; h->Blink->Flink = e; h->Blink = e;
}
static void RemoveEntryList(LIST_ENTRY *e) { e->Flink->Blink = e->Blink; e->Blink->Flink = e->Flink; }
static LIST_ENTRY *RemoveHeadList(LIST_ENTRY *h) { LIST_ENTRY *e = h->Flink; RemoveEntryList(e); return e; }

typedef void (*PC_IO_TIMER)(PDEVICE_OBJECT, PVOID);
typedef struct {
    ULONG Tag;
    PDEVICE_OBJECT Fdo, Next;
    KEVENT FilesLock;
    BOOLEAN Started, Removed;
    KTIMER IoTimer;
    KDPC IoTimerDpc;
#ifdef PORTCLS_CONTRACTS
    KSPIN_LOCK TimerLock;
    LIST_ENTRY Timers;
#else
    struct { PC_IO_TIMER Routine; PVOID Context; } Timers[4];
    ULONG TimerCount;
#endif
} PC_DEVICE;

enum { IRP_MJ_PNP, IRP_MJ_POWER, IRP_MJ_SYSTEM_CONTROL, IRP_MJ_CREATE, IRP_MJ_CLOSE,
       IRP_MJ_CLEANUP, IRP_MJ_FLUSH_BUFFERS, IRP_MJ_DEVICE_CONTROL };
#define dispatchPnp(dev, irp, stack) STATUS_SUCCESS
#define dispatchPower(dev, irp, stack) STATUS_SUCCESS
static void (*onForward)(PC_DEVICE *);
static int removeForwards;
static NTSTATUS forward(PC_DEVICE *dev, PIRP irp)
{
    (void)irp;
    if (onForward) {
        ++removeForwards;
        onForward(dev);
    }
    return STATUS_SUCCESS;
}
#define passDown forward
static int lowerClosed;
static void closeLower(PC_DEVICE *dev) { (void)dev; assert(!removeForwards); ++lowerClosed; }
static void IoDetachDevice(PDEVICE_OBJECT next) { assert(next && lowerClosed == 1); }
#define dispatchCreate(dev, irp, stack) STATUS_SUCCESS
#define PcObjectClose(irp, file) STATUS_SUCCESS
#define PcObjectCleanup(file) ((void)0)
#define PcObjectIoctl(irp, file) STATUS_SUCCESS
#define IoGetCurrentIrpStackLocation(irp) (&(irp)->Stack)
#define IoGetNextIrpStackLocation(irp) (&(irp)->Stack)
static void IoCompleteRequest(PIRP irp, int boost) { (void)boost; assert(!irp->Completed++); }

static PC_DEVICE *PcDeviceFromFdo(PDEVICE_OBJECT device)
{
    return device ? device->DeviceExtension : NULL;
}
#include "adapter_source.h"

static void checkDispatch(void)
{
    struct Irp irp = {0};
    irp.IoStatus.Information = 17;
    assert(PcDispatchIrp(NULL, NULL) == STATUS_INVALID_PARAMETER);
    assert(PcDispatchIrp(NULL, &irp) == STATUS_INVALID_PARAMETER);
    assert(irp.Completed == 1 && irp.IoStatus.Information == 17);
}

static unsigned notifications, sequence[8];
static PC_DEVICE *timeoutOwner;
static void timeout(PDEVICE_OBJECT device, PVOID context)
{
    assert(device == timeoutOwner->Fdo && irql == DISPATCH_LEVEL && notifications < 8);
#ifdef PORTCLS_CONTRACTS
    assert(timeoutOwner->TimerLock);
#endif
    sequence[notifications++] = (unsigned)(uintptr_t)context;
}
static void checkTimeout(int unregister)
{
    PC_DEVICE dev = {0};
    struct Device device = {&dev, 1};
    ULONG i;
    dev.Tag = PC_TAG_DEVICE;
    dev.Fdo = &device;
    timeoutOwner = &dev;
    KeInitializeDpc(&dev.IoTimerDpc, ioTimerDpc, &dev);
#ifdef PORTCLS_CONTRACTS
    InitializeListHead(&dev.Timers);
#endif
    if (unregister) {
        assert(x_PcUnregisterIoTimeout(&device, NULL, NULL) == STATUS_INVALID_PARAMETER);
        assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)1) == STATUS_SUCCESS);
        assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)2) == STATUS_SUCCESS);
        assert(x_PcUnregisterIoTimeout(&device, timeout, (PVOID)1) == STATUS_SUCCESS);
        assert(x_PcUnregisterIoTimeout(&device, timeout, (PVOID)1) == STATUS_NOT_FOUND);
#ifdef PORTCLS_CONTRACTS
        setTimeoutActive(&dev, TRUE, FALSE);
        runDpc(expire(&dev.IoTimer));
        assert(notifications == 1 && sequence[0] == 2);
        setTimeoutActive(&dev, FALSE, TRUE);
        assert(!allocations && !dev.IoTimer.Armed);
#endif
    } else {
        assert(x_PcRegisterIoTimeout(&device, timeout, NULL) == STATUS_SUCCESS);
        assert(x_PcRegisterIoTimeout(&device, timeout, NULL) == STATUS_UNSUCCESSFUL);
        for (i = 1; i < 5; ++i)
            assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)(uintptr_t)i) == STATUS_SUCCESS);
        assert(!dev.IoTimer.Armed);
        failAllocation = 1;
        assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)7) == STATUS_INSUFFICIENT_RESOURCES);
        failAllocation = 0;
#ifdef PORTCLS_CONTRACTS
        setTimeoutActive(&dev, TRUE, FALSE);
        runDpc(expire(&dev.IoTimer));
        assert(notifications == 5);
        for (i = 0; i < notifications; ++i) assert(sequence[i] == i);
        setTimeoutActive(&dev, FALSE, FALSE);
        assert(!dev.IoTimer.Armed);
        setTimeoutActive(&dev, TRUE, FALSE);
        assert(dev.IoTimer.Armed);
        setTimeoutActive(&dev, FALSE, TRUE);
        assert(!allocations && !dev.IoTimer.Armed);
#endif
    }
}

#ifdef PORTCLS_CONTRACTS
static void registerDuringRemove(PC_DEVICE *dev)
{
    assert(dev->Removed && !dev->Started && !dev->IoTimer.Armed);
    assert(x_PcRegisterIoTimeout(dev->Fdo, timeout, (PVOID)2) == STATUS_SUCCESS);
}

static void checkTimeoutAfterRemoval(void)
{
    PC_DEVICE dev = {0};
    struct Device lower = {NULL, 1}, device = {&dev, 2};
    struct Irp irp = {0};
    PKDPC dequeued;
    dev.Fdo = &device;
    dev.Next = &lower;
    timeoutOwner = &dev;
    KeInitializeDpc(&dev.IoTimerDpc, ioTimerDpc, &dev);
    InitializeListHead(&dev.Timers);

    assert(x_PcRegisterIoTimeout(&device, timeout, NULL) == STATUS_SUCCESS);
    setTimeoutActive(&dev, TRUE, FALSE);
    dequeued = expire(&dev.IoTimer);
    assert(KeRemoveQueueDpc(dequeued));
    setTimeoutActive(&dev, FALSE, TRUE);
    assert(!allocations && dev.Removed && !dev.Started);
    assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)1) == STATUS_SUCCESS);
    assert(x_PcRegisterIoTimeout(&device, timeout, (PVOID)1) == STATUS_UNSUCCESSFUL);
    invokeDpc(dequeued);
    assert(!notifications && !dev.IoTimer.Armed && allocations == 1);

    onForward = registerDuringRemove;
#ifdef PORTCLS_REMOVE_ADAPTER
    assert(removeAdapter(&dev, &irp) == STATUS_SUCCESS && removeForwards == 1);
#else
    (void)irp;
    setTimeoutActive(&dev, FALSE, TRUE);
#endif
    assert(!allocations && IsListEmpty(&dev.Timers));
    assert(!notifications && !dev.IoTimer.Armed && !dev.IoTimerDpc.Queued);
}
#else
static void checkTimeoutAfterRemoval(void) { checkTimeout(0); }
#endif

typedef struct Sink { const struct SinkVtbl *lpVtbl; } *PSERVICESINK;
struct SinkVtbl { ULONG (*Release)(PSERVICESINK); };
typedef struct { int unused; } IServiceGroupVtbl;
typedef void *PSERVICEGROUP;
static void groupServiceMembers(void *group);
#define WhInterlockedCompareExchange WK_CMPXCHG
#include "group_source.h"
static unsigned groupServices, sinkReleases;
static void groupServiceMembers(void *group) { assert(((PC_GROUP *)group)->References); ++groupServices; }
static ULONG sinkRelease(PSERVICESINK sink) { (void)sink; return ++sinkReleases; }
static void checkGroup(int replace, int racing)
{
    const struct SinkVtbl vtbl = {sinkRelease};
    struct Sink sink = {&vtbl};
    PC_GROUP *g = WhAlloc(NonPagedPool, sizeof(*g));
    PKDPC expired;
    g->References = 1; g->Count = 1; g->Members[0] = &sink;
    KeInitializeDpc(&g->Dpc, groupDpc, g);
#ifndef PORTCLS_CONTRACTS
    KeInitializeDpc(&g->TimerDpc, groupTimerDpc, g);
#endif
    groupSupportDelayed(g);
    groupRequestDelayed(g, 50);
    assert(g->References == 2);
#ifdef PORTCLS_CONTRACTS
    expired = expire(&g->Delay->Timer);
    if (racing) {
        /* The timer fired and its DPC is queued; a KeRemoveQueueDpc would answer TRUE while another processor takes
         * the DPC off to run it. The replacement leaves the arm to that DPC. */
        removeRaces = 1;
        groupRequestDelayed(g, 60);
        removeRaces = 0;
        assert(g->References == 3 && allocations == 3);
        runDpc(expired);
        assert(!groupServices && g->References == 2 && allocations == 2);
        groupCancelDelayed(g);
        assert(g->References == 1 && allocations == 1);
        assert(groupRelease(g) == 0 && !allocations && sinkReleases == 1);
    } else if (replace) {
        /* The kernel dequeued the DPC, but it has yet to enter the callback. */
        KeRemoveQueueDpc(expired);
        groupRequestDelayed(g, 60);
        assert(g->References == 3);
        invokeDpc(expired);
        assert(!groupServices && g->References == 2);
        groupCancelDelayed(g);
        assert(!g->Dpc.Queued);
        assert(groupRelease(g) == 0 && !allocations && sinkReleases == 1);
    } else {
        assert(groupRelease(g) == 1 && !sinkReleases);
        runDpc(expired);
        assert(!groupServices && !sinkReleases);
        runDpc(&g->Dpc);
        assert(groupServices == 1 && sinkReleases == 1 && !allocations);
    }
#else
    (void)replace; (void)racing; (void)expired;
#endif
}

typedef struct DmaAdapter *PDMA_ADAPTER;
typedef void *PDMACHANNELSLAVE;
typedef void IDmaChannelSlaveVtbl;
typedef IO_ALLOCATION_ACTION (*GRANT)(PDEVICE_OBJECT, PIRP, PVOID, PVOID);
#define KeepObject 1
struct Operations {
    PVOID (*AllocateCommonBuffer)(PDMA_ADAPTER, ULONG, PPHYSICAL_ADDRESS, BOOLEAN);
    void (*FreeCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
    void (*PutDmaAdapter)(PDMA_ADAPTER);
    NTSTATUS (*AllocateAdapterChannel)(PDMA_ADAPTER, PDEVICE_OBJECT, ULONG, GRANT, PVOID);
    PHYSICAL_ADDRESS (*MapTransfer)(PDMA_ADAPTER, PMDL, PVOID, PVOID, PULONG, BOOLEAN);
    BOOLEAN (*FlushAdapterBuffers)(PDMA_ADAPTER, PMDL, PVOID, PVOID, ULONG, BOOLEAN);
    void (*FreeAdapterChannel)(PDMA_ADAPTER);
};
struct DmaAdapter { const struct Operations *DmaOperations; };

#define IoAllocateMdl(buffer, length, secondary, charge, irp) allocateMdl(buffer, length)
#define IoFreeMdl WhFree
#define MmBuildMdlForNonPagedPool(mdl) ((void)(mdl))
static PMDL allocateMdl(PVOID buffer, ULONG length)
{
    PMDL mdl = WhAlloc(NonPagedPool, sizeof(*mdl));
    if (mdl) { mdl->Address = buffer; mdl->Bytes = length; }
    return mdl;
}
#include "dma_source.h"

static LONGLONG addresses[3];
static unsigned requested, successful, freed, adapterReturned, channelReturned, flushed, shortened;
static ULONG flushBytes;
static BOOLEAN flushDirection;
static PVOID allocateBuffer(PDMA_ADAPTER a, ULONG size, PPHYSICAL_ADDRESS phys, BOOLEAN cache)
{
    unsigned i = successful;
    (void)a; (void)cache;
    ++requested;
    if (i == 3 || !addresses[i]) return NULL;
    ++successful;
    phys->QuadPart = addresses[i];
    return WhAlloc(NonPagedPool, size);
}
static void freeBuffer(PDMA_ADAPTER a, ULONG size, PHYSICAL_ADDRESS phys, PVOID p, BOOLEAN cache)
{ (void)a; (void)size; (void)phys; (void)cache; ++freed; WhFree(p); }
static void putAdapter(PDMA_ADAPTER a) { (void)a; assert(freed && irql == DISPATCH_LEVEL); ++adapterReturned; }
static NTSTATUS allocateChannel(PDMA_ADAPTER a, PDEVICE_OBJECT d, ULONG n, GRANT fn, PVOID p)
{ (void)a; (void)n; assert(irql == DISPATCH_LEVEL && fn(d, NULL, a, p) == KeepObject); return STATUS_SUCCESS; }
static PHYSICAL_ADDRESS mapTransfer(PDMA_ADAPTER a, PMDL m, PVOID b, PVOID v, PULONG n, BOOLEAN write)
{
    PHYSICAL_ADDRESS result = {0};
    (void)a; (void)m; (void)b; (void)v; (void)write;
    if (shortened) --*n;
    return result;
}
static BOOLEAN flushTransfer(PDMA_ADAPTER a, PMDL m, PVOID b, PVOID v, ULONG n, BOOLEAN write)
{ (void)a; (void)m; (void)b; (void)v; ++flushed; flushBytes = n; flushDirection = write; return FALSE; }
static void freeChannel(PDMA_ADAPTER a) { (void)a; assert(irql == DISPATCH_LEVEL); ++channelReturned; }
static const struct Operations operations =
    {allocateBuffer, freeBuffer, putAdapter, allocateChannel, mapTransfer, flushTransfer, freeChannel};

static void checkDma(const char *name)
{
    struct DmaAdapter adapter = {&operations};
    PC_DMA *d = WhAlloc(NonPagedPool, sizeof(*d));
    PHYSICAL_ADDRESS mask = {0xffff};
    d->Adapter = &adapter; d->Maximum = 8192; d->Slave = TRUE; d->References = 1;
    addresses[0] = 0xfe00; addresses[1] = 0x10000;
    if (!strcmp(name, "dma-allocate-contract")) {
        assert(dmaAllocateBuffer(d, 0, &mask) == STATUS_INVALID_PARAMETER && !requested);
        assert(dmaAllocateBuffer(d, 511, &mask) == STATUS_SUCCESS && d->Allocated == 511 && !d->Mdl);
        dmaFreeBuffer(d);
        successful = 0;
        assert(dmaAllocateBuffer(d, 512, &mask) == STATUS_SUCCESS && d->Physical.QuadPart == 0xfe00);
        dmaFreeBuffer(d);
        successful = 0;
        assert(dmaAllocateBuffer(d, 513, &mask) == STATUS_SUCCESS && d->Physical.QuadPart == 0x10000);
        failAllocation = 1;
        assert(dmaStart(d, 512, FALSE) == STATUS_INSUFFICIENT_RESOURCES && d->Buffer && !d->Mdl);
        assert(!d->Started && !channelReturned);
        failAllocation = 0;
    } else {
        assert(dmaAllocateBuffer(d, 4096, NULL) == STATUS_SUCCESS);
        if (!strcmp(name, "dma-stop-mapped-transfer")) {
            assert(dmaStart(d, 1000, FALSE) == STATUS_SUCCESS);
            d->Size = 2048;
            assert(dmaStop(d) == STATUS_SUCCESS);
            assert(flushed == 1 && !flushDirection && flushBytes == 4096 && channelReturned == 1);
            assert(dmaStop(d) == STATUS_SUCCESS && channelReturned == 1);
            shortened = 1;
            assert(!NT_SUCCESS(dmaStart(d, 1000, TRUE)));
            assert(channelReturned == 2 && !d->Started);
        }
    }
    assert(dmaRelease(d) == 0 && !allocations && adapterReturned == 1);
}
typedef struct Unknown *PUNKNOWN, IPortEvents, *PPORTEVENTS;
struct Unknown {
    const struct UnknownVtbl *lpVtbl;
};
struct UnknownVtbl {
    NTSTATUS (*QueryInterface)(PUNKNOWN, REFIID, PVOID *);
    ULONG (*AddRef)(PUNKNOWN);
    ULONG (*Release)(PUNKNOWN);
    NTSTATUS (*SetContentId)(PUNKNOWN, ULONG, PCDRMRIGHTS);
};
typedef struct {
    const struct UnknownVtbl *Vtbl, *EventsVtbl;
    KDPC EventDpc;
    volatile LONG EventPending, Refs;
    GUID EventSet;
    ULONG EventId, EventPin, EventNode;
    BOOLEAN EventHasSet, EventHasPin, EventHasNode;
} PC_PORT;
#define PC_PORT_FROM_EVENTS(p) CONTAINING_RECORD(p, PC_PORT, EventsVtbl)
static unsigned eventCalls;
static void PcPortGenerateEvents(PC_PORT *p, GUID *set, ULONG id, BOOLEAN pinEvent, ULONG pin,
                                 BOOLEAN nodeEvent, ULONG node)
{
    assert(irql <= DISPATCH_LEVEL);
    assert(p->Refs == 2 && set && set->Data1 == 4 && id == 5 && pinEvent && pin == 6 && nodeEvent && node == 7);
    ++eventCalls;
}
static ULONG eventAddRef(PUNKNOWN u) { return ++((PC_PORT *)u)->Refs; }
static ULONG eventRelease(PUNKNOWN u) { return --((PC_PORT *)u)->Refs; }
#include "events_source.h"
static void checkEvents(void)
{
    const struct UnknownVtbl vtbl = {NULL, eventAddRef, eventRelease, NULL};
    PC_PORT p = {0};
    GUID set = {4, 0, 0, {0}};
    p.Vtbl = &vtbl; p.Refs = 1;
#ifdef PORTCLS_CONTRACTS
    KeInitializeDpc(&p.EventDpc, PcPortEventDpc, &p);
#endif
    irql = 4;
    eventsGenerate((PPORTEVENTS)&p.EventsVtbl, &set, 5, TRUE, 6, TRUE, 7);
    eventsGenerate((PPORTEVENTS)&p.EventsVtbl, NULL, 0, FALSE, 0, FALSE, 0);
    set.Data1 = 0;
    assert(p.Refs == 2 && !eventCalls);
    runDpc(&p.EventDpc);
    assert(eventCalls == 1 && p.Refs == 1);
}

static unsigned drmCalls, streamQueries, streamReleases, streamSets;
static ULONG forwardedId;
static PFILE_OBJECT forwardedFile;
static PVOID forwardedContext;
static NTSTATUS targetStatus;
#define IoAllocateIrp(stack, charge) ((void)(stack), WhAlloc(NonPagedPool, sizeof(struct Irp)))
#define IoFreeIrp WhFree
#define IoGetRelatedDeviceObject(file) ((file)->DeviceObject)
static NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp)
{
    struct { ULONG Id; DRMRIGHTS Rights; } *content = irp->UserBuffer;
    KSPROPERTY *property = irp->Stack.Parameters.DeviceIoControl.Type3InputBuffer;
    PVOID context;
    assert(device && irp->RequestorMode == KernelMode && irp->Stack.FileObject == forwardedFile);
    assert(irp->Stack.MajorFunction == IRP_MJ_DEVICE_CONTROL);
    assert(irp->Stack.Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY);
    assert(property->Set.Data1 == 0x2f2c8ddd && property->Id == 0 && property->Flags == KSPROPERTY_TYPE_SET);
    memcpy(&context, (unsigned char *)property +
           ((sizeof(*property) + sizeof(context) - 1) & ~(sizeof(context) - 1)), sizeof(context));
    assert(context == forwardedContext);
    assert(content->Id == forwardedId && !content->Rights.CopyProtect && !content->Rights.DigitalOutputDisable);
    ++drmCalls;
    return targetStatus;
}
#include "drm_source.h"
static NTSTATUS drmQuery(PUNKNOWN u, REFIID id, PVOID *out)
{
    assert(id->Data1 == 0x1915c967);
    ++streamQueries;
    *out = u;
    return targetStatus == STATUS_NOINTERFACE ? targetStatus : STATUS_SUCCESS;
}
static ULONG drmRelease(PUNKNOWN u) { (void)u; return ++streamReleases; }
static NTSTATUS drmSet(PUNKNOWN u, ULONG id, PCDRMRIGHTS rights)
{
    (void)u;
    assert(id == forwardedId && !rights->CopyProtect && !rights->DigitalOutputDisable);
    ++streamSets;
    return targetStatus;
}
static void checkDrm(const char *name)
{
    ULONG ids[2] = {0, 0}, mixed = 4;
    DRMRIGHTS rights;
    struct Device device = {NULL, 1};
    struct { PDEVICE_OBJECT DeviceObject; PVOID FsContext; } file = {&device, NULL};
    struct { ULONG Flags; PDEVICE_OBJECT DeviceObject; PFILE_OBJECT FileObject; PVOID Context; } info =
        {0, &device, (PFILE_OBJECT)&file, &info};
    const struct UnknownVtbl vtbl = {drmQuery, NULL, drmRelease, drmSet};
    struct Unknown stream = {&vtbl};
    NTSTATUS status;
    targetStatus = STATUS_NOT_IMPLEMENTED;
    if (!strcmp(name, "drm-rights")) {
        assert(x_PcGetContentRights(0, &rights) == STATUS_SUCCESS && !rights.CopyProtect && !rights.DigitalOutputDisable);
        assert(x_PcGetContentRights(27, &rights) == STATUS_SUCCESS && !rights.CopyProtect && !rights.DigitalOutputDisable);
        assert(x_PcGetContentRights(0x8fffffff, &rights) == (NTSTATUS)0x800000cdU);
        assert(rights.CopyProtect && rights.DigitalOutputDisable && !rights.Reserved);
    } else if (!strcmp(name, "drm-mixed")) {
        ULONG inner, outer;
        PVOID handlers[2] = {NULL, &rights};
        assert(x_PcCreateContentMixed(NULL, 0, &mixed) == STATUS_INVALID_PARAMETER);
        assert(x_PcCreateContentMixed(ids, 2, NULL) == STATUS_INVALID_PARAMETER);
        /* DRMK's first mixed ID is 0x80000001 (RVA 48e1). */
        assert(x_PcCreateContentMixed(ids, 2, &mixed) == STATUS_SUCCESS && mixed == 0x80000001U);
        assert(x_PcGetContentRights(mixed, &rights) == STATUS_SUCCESS && !rights.CopyProtect);
        assert(x_PcAddContentHandlers(mixed, handlers, 2) == STATUS_SUCCESS);
        assert(x_PcDestroyContent(mixed) == STATUS_SUCCESS);
        assert(x_PcDestroyContent(mixed) == (NTSTATUS)0x800000cdU);
        assert(x_PcAddContentHandlers(mixed, handlers, 2) == (NTSTATUS)0x80000073U);
        assert(x_PcAddContentHandlers(mixed, handlers, 1) == STATUS_SUCCESS);
        assert(x_PcAddContentHandlers(27, handlers, 2) == (NTSTATUS)0x80000073U);
        assert(x_PcAddContentHandlers(0, handlers, 2) == STATUS_SUCCESS);
        assert(x_PcDestroyContent(27) == (NTSTATUS)0x800000cdU && x_PcDestroyContent(0) == STATUS_SUCCESS);
        /* Unknown IDs below 0x80000000 are unrestricted parts. */
        ids[0] = 27;
        assert(x_PcCreateContentMixed(ids, 2, &inner) == STATUS_SUCCESS && inner == 0x80000002U);
        assert(x_PcGetContentRights(inner, &rights) == STATUS_SUCCESS && !rights.DigitalOutputDisable);
        /* Parts resolve when asked: destroying a part restricts the mix. */
        ids[1] = inner;
        assert(x_PcCreateContentMixed(ids, 2, &outer) == STATUS_SUCCESS);
        assert(x_PcGetContentRights(outer, &rights) == STATUS_SUCCESS && !rights.CopyProtect);
        assert(x_PcDestroyContent(inner) == STATUS_SUCCESS);
        assert(x_PcGetContentRights(outer, &rights) == (NTSTATUS)0x800000cdU);
        assert(rights.CopyProtect && rights.DigitalOutputDisable && !rights.Reserved);
        assert(x_PcDestroyContent(outer) == STATUS_SUCCESS);
        ids[1] = 0x8fffffff;
        assert(x_PcCreateContentMixed(ids, 2, &mixed) == STATUS_SUCCESS);
        assert(x_PcGetContentRights(mixed, &rights) == (NTSTATUS)0x800000cdU && rights.CopyProtect);
        assert(x_PcDestroyContent(mixed) == STATUS_SUCCESS && !allocations);
    } else if (!strcmp(name, "drm-forward-device")) {
        forwardedFile = (PFILE_OBJECT)&file; forwardedContext = &info;
        status = x_PcForwardContentToDeviceObject(0, NULL, (PDRMFORWARD)&info);
        assert(status == STATUS_NOT_IMPLEMENTED && drmCalls == 1);
        status = x_PcForwardContentToDeviceObject(0x8fffffff, NULL, (PDRMFORWARD)&info);
        assert(status == (NTSTATUS)0x800000cdU && drmCalls == 1);
    } else if (!strcmp(name, "drm-forward-file")) {
        forwardedFile = (PFILE_OBJECT)&file; forwardedContext = &file;
        status = x_PcForwardContentToFileObject(0, (PFILE_OBJECT)&file);
        assert(status == STATUS_NOT_IMPLEMENTED && drmCalls == 1);
        status = x_PcForwardContentToFileObject(0x8fffffff, (PFILE_OBJECT)&file);
        assert(status == (NTSTATUS)0x800000cdU && drmCalls == 1);
        forwardedId = 27;
        assert(x_PcForwardContentToFileObject(27, (PFILE_OBJECT)&file) == STATUS_NOT_IMPLEMENTED && drmCalls == 2);
    } else {
        assert(x_PcForwardContentToInterface(0, &stream, 0) == STATUS_NOT_IMPLEMENTED);
        assert(streamQueries == 1 && streamSets == 1 && streamReleases == 1);
        status = x_PcForwardContentToInterface(0x8fffffff, &stream, 0);
        assert(status == (NTSTATUS)0x800000cdU && streamQueries == 2 && streamSets == 1);
        status = x_PcForwardContentToInterface(27, &stream, 1);
        assert(status == (NTSTATUS)0x80000073U && streamQueries == 3 && streamReleases == 3);
        ids[0] = 0;
        assert(x_PcCreateContentMixed(ids, 1, &mixed) == STATUS_SUCCESS);
        forwardedId = mixed;
        assert(x_PcForwardContentToInterface(mixed, &stream, 1) == STATUS_NOT_IMPLEMENTED && streamSets == 2);
        /* The second vtable entry is NULL: DRMK stops with STATUS_INVALID_PARAMETER. */
        assert(x_PcForwardContentToInterface(mixed, &stream, 2) == STATUS_INVALID_PARAMETER && streamSets == 2);
        assert(streamReleases == streamQueries);
        targetStatus = STATUS_NOINTERFACE;
        assert(x_PcForwardContentToInterface(0, &stream, 0) == STATUS_NOINTERFACE);
    }
}

typedef void *PPORTWAVERTSTREAM;
#include "wavert_source.h"
static void checkWaveRT(void)
{
    struct { MDL Mdl; ULONG Pfn[2]; } input = {{NULL, 2 * PAGE_SIZE}, {3, 17}};
    PHYSICAL_ADDRESS result;
#ifdef HIDDEN_RESULT
    assert(rtPageAddress(NULL, &result, &input.Mdl, 0) == &result && result.QuadPart == 3 * PAGE_SIZE);
    assert(rtPageAddress(NULL, &result, &input.Mdl, 1) == &result && result.QuadPart == 17 * PAGE_SIZE);
    assert(rtPageAddress(NULL, &result, &input.Mdl, 2) == &result && result.QuadPart == 0);
#else
    result.QuadPart = -1;
    (void)rtPageAddress(NULL, &input.Mdl, 0);
    assert(result.QuadPart == 3 * PAGE_SIZE);
#endif
}

int main(int argc, char **argv)
{
    const char *name;
    assert(argc == 2);
    name = argv[1];
    if (!strcmp(name, "dispatch-null-arguments")) checkDispatch();
    else if (!strcmp(name, "timeout-after-removal")) checkTimeoutAfterRemoval();
    else if (!strncmp(name, "timeout-", 8)) checkTimeout(!strcmp(name, "timeout-unregister"));
    else if (!strncmp(name, "group-", 6))
        checkGroup(!strcmp(name, "group-replace-delayed"), !strcmp(name, "group-replace-racing"));
    else if (!strncmp(name, "dma-", 4)) checkDma(name);
    else if (!strcmp(name, "events-generate-deferred")) checkEvents();
    else if (!strncmp(name, "drm-", 4)) checkDrm(name);
    else if (!strcmp(name, "wavert-page-address-abi")) checkWaveRT();
    else abort();
    return 0;
}
