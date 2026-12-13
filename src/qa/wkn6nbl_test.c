/* Kernel and NDIS 5 provider readings for the NDIS 6 packet bridge.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../ndis/wkn6core.h"
#ifdef WKN6_NATIVE_WIFI
#include "../ndis/wkn6wglue.h"
#endif

#ifdef WK6_LAYOUT_X86
#define ABI(x86, x64) (x86)
#else
#define ABI(x86, x64) (x64)
#endif
#define LAYOUT(name, condition) typedef char wk6_layout_##name[(condition) ? 1 : -1]
/* WDK 7.1 ndis.h revision-1 sizes omit trailing alignment. */
LAYOUT(pool, WKN6_THROUGH(WK6_NB_POOL_PARAMETERS, DataSize) == 12);
LAYOUT(config_handle, offsetof(WK6_CONFIGURATION_OBJECT, NdisHandle) == ABI(4, 8));
LAYOUT(config, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags) == ABI(12, 20));
LAYOUT(timer, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext) == ABI(16, 24));
LAYOUT(device, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid) == ABI(28, 56));

LAYOUT(list_context, sizeof(WKN6_NET_BUFFER_LIST_CONTEXT) == ABI(8, 16));
LAYOUT(context_offset, offsetof(WKN6_NET_BUFFER_LIST_CONTEXT, Offset) == ABI(6, 10));
LAYOUT(generic_object, sizeof(WK6_GENERIC_OBJECT) == ABI(16, 32));
LAYOUT(generic_driver, offsetof(WK6_GENERIC_OBJECT, DriverObject) == ABI(12, 24));

#ifndef WK6_LAYOUT_X86
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression) do { ++checks; assert(expression); } while (0)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

typedef struct FAKE_MDL {
    MDL Native;
    struct FAKE_MDL *Next;
    const WKN6_U8 *Data;
    WKN6_U32 Count;
    unsigned Kind;
} FAKE_MDL;

#define FAKE_MDL_INIT(next, data, count) { .Next = (next), .Data = (data), .Count = (count) }
#define FAKE_MDL_FLAGS (MDL_ALLOCATED_FIXED_SIZE | MDL_ALLOCATED_MUST_SUCCEED)
#define FAKE_MDL_SIZE ((CSHORT)(sizeof(MDL) + 3 * sizeof(ULONG_PTR)))
#define FAKE_PARTIAL_SIZE ((CSHORT)(sizeof(MDL) + sizeof(ULONG_PTR)))
static PVOID holdFreedMdl;
static FAKE_MDL *reuseMdl;
static CSHORT freedMdlFlags;
static unsigned unknownMdls;

typedef struct FAKE_PACKET {
    WKN_PACKET Packet;
    FAKE_MDL *Mdl;
    WKN6_U32 Length, Status;
} FAKE_PACKET;

typedef struct FAKE_ASYNC {
    VOID (*Function)(PVOID), (*Done)(PVOID);
    PVOID Context;
    unsigned Delay;
    int Pending, Dispatching;
} FAKE_ASYNC;

static WK6_ADAPTER adapter;
static WK6_DRIVER driver;
static WK6_BENEATH beneath;
static DEVICE_OBJECT device;
static int lowerAdapter, lowerWrapper, configuration, cancelId, extensionKey;
static unsigned checks, allocations, mdlCount, built, partials, bufferQueries;
static unsigned failAllocation, failMdl, failPacket, changed, closed, deregistered;
static unsigned sends, calls, cancels, receiveCount, returned, completed, customFreed;
static unsigned timerCalls, workCalls;
static int locked, inlineSend, inlineReturn, scope;
static KIRQL level;
static WKN6_U64 interruptTime, systemTime;
static WKN6_U32 receiveStatus, sendStatus[16], sendFlags, returnFlags;
static WKN6_NET_BUFFER_LIST *receiveDuringIndication;
static WKN6_U8 receivedByte[16];
static WKN_PACKET *sentPackets[16], *pendingPackets[16];
static WKN6_NET_BUFFER_LIST *sendHead, *returnHead;
static PVOID cancelled, timerArgument, workArgument, setDuringCancel;
static FAKE_ASYNC *fakeTimer, *fakeWork;
static VOID fire(FAKE_ASYNC *, KIRQL);
static VOID (*onTimerAllocate)(void), (*onWorkAllocate)(void), (*onTimerSet)(void);
static VOID (*onWorkQueue)(void), (*onWait)(void);
static unsigned asyncFrees, queueCalls;
static PVOID rundownTimerHandle, rundownWorkHandle;

static VOID runHook(VOID (**hook)(void))
{
    VOID (*run)(void) = *hook;
    *hook = NULL;
    if (run) run();
}
static PWORK_QUEUE_ITEM finalizeItem;

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE queue)
{
    CHECK(!locked && queue == DelayedWorkQueue && !finalizeItem);
    finalizeItem = item;
}

static VOID runFinalizer(void)
{
    PWORK_QUEUE_ITEM item = finalizeItem;
    CHECK(item && !locked && level == PASSIVE_LEVEL);
    finalizeItem = NULL;
    item->WorkerRoutine(item->Parameter);
}

VOID Wk6Lock(KIRQL *old)
{
    assert(!locked);
    locked = 1;
    *old = level;
    level = DISPATCH_LEVEL;
}

VOID Wk6Unlock(KIRQL old)
{
    assert(locked);
    locked = 0;
    level = old;
}

VOID Wk6ChangedLocked(WK6_ADAPTER *a)
{
    assert(locked && a == &adapter);
    ++changed;
}

#ifdef WKN6_NATIVE_WIFI
/* The core's (record 0115, section 3.6): the count the face keeps goes
 * down, outside the lock, as the core takes it itself. */
static unsigned eapolSettled;
VOID Wk6WifiEapolSettled(WK6_ADAPTER *a)
{
    assert(!locked && a == &adapter);
    ++eapolSettled;
    Wk6wEapolDone(a->Wifi);
}
#endif

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signaled)
{
    event->Type = type;
    event->Signaled = signaled;
}

LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    LONG old = event->Signaled;
    CHECK(locked && !wait && increment == IO_NO_INCREMENT);
    event->Signaled = 1;
    return old;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT event = object;
    CHECK(!locked && level == PASSIVE_LEVEL && reason == Executive &&
        mode == KernelMode && !alertable && !timeout && !event->Signaled);
    runHook(&onWait);
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(event->Signaled);
    return 0;
}

WK6_ADAPTER *Wk6ReferenceAdapter(PVOID handle)
{
    if (handle != &adapter || !adapter.Signature) return NULL;
    ++adapter.Refs;
    return &adapter;
}

VOID Wk6ReleaseAdapter(WK6_ADAPTER *a)
{
    assert(a == &adapter && a->Refs);
    --a->Refs;
}

WK6_DRIVER *Wk6ReferenceDriver(PVOID handle)
{
    if (handle != &driver) return NULL;
    ++driver.Refs;
    return &driver;
}

VOID Wk6ReleaseDriver(WK6_DRIVER *d)
{
    assert(d == &driver && d->Refs);
    --d->Refs;
}

static WKN6_U32 lastAllocationTag;
static PVOID poolToCloseOnMdl;

static PVOID allocate(size_t size, WKN6_U32 tag)
{
    PVOID result;
    lastAllocationTag = tag;
    assert(!locked);
    if (failAllocation && !--failAllocation) return NULL;
    result = malloc(size);
    assert(result);
    memset(result, 0xab, size);
    ++allocations;
    return result;
}

static VOID release(PVOID p)
{
    assert(!locked && p && allocations);
    --allocations;
    free(p);
}

static PVOID allocateMdl(PVOID data, WKN6_U32 length)
{
    FAKE_MDL *mdl;
    assert(!locked);
    if (poolToCloseOnMdl) {
        NdisFreeNetBufferPool(poolToCloseOnMdl);
        poolToCloseOnMdl = NULL;
    }
    if (failMdl && !--failMdl) return NULL;
    mdl = reuseMdl ? reuseMdl : malloc(sizeof(*mdl));
    reuseMdl = NULL;
    assert(mdl);
    memset(&mdl->Native, 0, sizeof(mdl->Native));
    mdl->Native.Size = FAKE_MDL_SIZE;
    mdl->Native.MdlFlags = FAKE_MDL_FLAGS;
    mdl->Native.ByteCount = length;
    mdl->Next = NULL;
    mdl->Data = data;
    mdl->Count = length;
    mdl->Kind = 0;
    ++mdlCount;
    return mdl;
}

static VOID buildMdl(PVOID handle)
{
    FAKE_MDL *mdl = handle;
    assert(!locked && !mdl->Kind);
    mdl->Kind = 1;
    mdl->Native.MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
    ++built;
}

static VOID freeMdl(PVOID mdl)
{
    FAKE_MDL *fake = mdl;
    PMDL native = &fake->Native;
    CSHORT flags = FAKE_MDL_FLAGS;
    assert(!locked && mdlCount);
    /* The legacy allocator's free path trusts the header. */
    if (fake->Kind == 1) flags |= MDL_SOURCE_IS_NONPAGED_POOL;
    if (fake->Kind == 2) flags |= MDL_PARTIAL;
    assert((native->MdlFlags & ~(MDL_MAPPED_TO_SYSTEM_VA |
        MDL_PARTIAL_HAS_BEEN_MAPPED)) == flags);
    assert(native->Size == (fake->Kind == 2 ? FAKE_PARTIAL_SIZE : FAKE_MDL_SIZE));
    assert(native->ByteCount == fake->Count);
    freedMdlFlags = native->MdlFlags;
    --mdlCount;
    if (mdl != holdFreedMdl) free(mdl);
}

static int describeMdl(PVOID handle, PVOID *next, const WKN6_U8 **data, WKN6_U32 *length)
{
    FAKE_MDL *mdl = handle;
    assert(!locked && mdl->Kind != 9);
    *next = mdl->Next;
    *length = mdl->Count;
    if (!data) return 1;
    *data = mdl->Data;
    /* As route C's provider: an MDL it cannot map fails, its link and length
     * still given. */
    return mdl->Data != NULL;
}

static int describePacketBuffer(PVOID handle, PVOID *next, const WKN6_U8 **data,
    WKN6_U32 *length)
{
    FAKE_MDL *buffer = handle;
    CHECK(!locked && buffer->Kind == 9);
    *next = buffer->Next;
    *length = buffer->Count;
    if (!data) return 1;
    *data = buffer->Data;
    ++bufferQueries;
    return 1;
}

static PVOID partialMdl(PVOID handle, WKN6_U32 offset, WKN6_U32 length)
{
    FAKE_MDL *source = handle, *mdl;
    CSHORT allocationFlags;
    assert(offset <= source->Count && length <= source->Count - offset);
    mdl = allocateMdl((PVOID)(source->Data + offset), length);
    if (!mdl) return NULL;
    allocationFlags = mdl->Native.MdlFlags & FAKE_MDL_FLAGS;
    mdl->Kind = 2;
    mdl->Native.MdlFlags = MDL_PARTIAL;
    mdl->Native.Size = FAKE_PARTIAL_SIZE;
    mdl->Native.MdlFlags |= allocationFlags;
    Wk6RememberMdl(&mdl->Native);
    ++partials;
    return mdl;
}

static VOID linkMdl(PVOID handle, PVOID next)
{
    ((FAKE_MDL *)handle)->Next = next;
}

static KIRQL irql(void)
{
    return level;
}

static WKN6_U64 interruptTicks(void)
{
    return interruptTime;
}

static WKN6_U64 systemTicks(void)
{
    return systemTime;
}

static PVOID createAsync(VOID (*function)(PVOID), PVOID context)
{
    FAKE_ASYNC *async = allocate(sizeof(*async), 0);
    if (!async) return NULL;
    memset(async, 0, sizeof(*async));
    async->Function = function;
    async->Context = context;
    return async;
}

static PVOID allocateTimer(VOID (*function)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    assert(!fakeTimer);
    CHECK(!locked);
    fakeTimer = createAsync(function, context);
    if (fakeTimer) fakeTimer->Done = done;
    runHook(&onTimerAllocate);
    return fakeTimer;
}

static PVOID freeOnSet;

static VOID setTimer(PVOID handle, WKN6_U32 delay)
{
    FAKE_ASYNC *timer = handle;
    assert(!locked && !timer->Pending);
    timer->Pending = 1;
    timer->Delay = delay;
    runHook(&onTimerSet);
    if (freeOnSet) {
        PVOID upper = freeOnSet;
        freeOnSet = NULL;
        NdisFreeTimerObject(upper);
        CHECK(fakeTimer == timer && adapter.Refs == 1);
    }
}

static int cancelTimer(PVOID handle)
{
    FAKE_ASYNC *timer = handle;
    int pending = timer->Pending && !timer->Dispatching;
    assert(!locked);
    if (setDuringCancel) {
        /* Another thread sets the timer again, one-shot, while a periodic
         * cancel is in the lower cancel with the lock dropped. */
        PVOID upper = setDuringCancel;
        LARGE_INTEGER later;
        setDuringCancel = NULL;
        later.QuadPart = -10000;
        CHECK(!NdisSetTimerObject(upper, later, 0, NULL));
    }
    if (pending) timer->Pending = 0;
    return pending;
}

static VOID freeTimer(PVOID handle)
{
    assert(!locked && handle == fakeTimer && !fakeTimer->Pending);
    fakeTimer = NULL;
    ++asyncFrees;
    CHECK(level == PASSIVE_LEVEL);
    release(handle);
}

static PVOID allocateWork(PDEVICE_OBJECT object)
{
    assert(object == &device && !fakeWork);
    fakeWork = createAsync(NULL, NULL);
    runHook(&onWorkAllocate);
    return fakeWork;
}

static VOID queueWork(PVOID handle, VOID (*function)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    FAKE_ASYNC *work = handle;
    assert(!locked && handle == fakeWork && !work->Pending);
    work->Function = function;
    work->Done = done;
    work->Context = context;
    work->Pending = 1;
    ++queueCalls;
    runHook(&onWorkQueue);
}

static VOID freeWork(PVOID handle)
{
    assert(!locked && handle == fakeWork && !fakeWork->Pending);
    fakeWork = NULL;
    ++asyncFrees;
    CHECK(level == PASSIVE_LEVEL);
    release(handle);
}

static VOID reportUnknownMdl(PVOID mdl)
{
    CHECK(!locked && mdl == holdFreedMdl);
    ++unknownMdls;
}

static WK6_MDL_TABLE mdlTable;

static const WK6_KERNEL kernel = {
    allocate, release, allocateMdl, buildMdl, freeMdl, describeMdl, partialMdl,
    linkMdl, irql, interruptTicks, systemTicks, allocateTimer, setTimer, cancelTimer,
    freeTimer, allocateWork, queueWork, freeWork, &mdlTable, reportUnknownMdl
};

static VOID fire(FAKE_ASYNC *async, KIRQL newLevel)
{
    KIRQL saved = level;
    CHECK(async && async->Pending);
    async->Pending = async->Dispatching = 0;
    level = newLevel;
    async->Function(async->Context);
    CHECK(async == fakeTimer || async == fakeWork);
    async->Done(async->Context);
    level = saved;
}

static VOID WK6_API sendComplete(PVOID lower, WKN_PACKET *packet, ULONG status)
{
    CHECK(!locked && lower == &lowerAdapter && completed < ARRAY_SIZE(sentPackets));
    sentPackets[completed] = packet;
    sendStatus[completed++] = status;
}

static VOID WK6_API sendLists(PVOID context, WKN6_NET_BUFFER_LIST *list,
    WKN6_U32 port, WKN6_U32 flags)
{
    WKN6_NET_BUFFER_LIST *p;
    CHECK(!locked && context == &adapter && !port);
    ++calls;
    sendHead = list;
    sendFlags = flags;
    for (p = list; p; p = p->Next) {
        CHECK(p->Status == WKN6_STATUS_SUCCESS && p->SourceHandle == &adapter);
        CHECK(p->NetBufferListInfo[WKN6_INFO_CANCEL_ID] == &cancelId);
        ++sends;
    }
    if (inlineSend) NdisMSendNetBufferListsComplete(&adapter, list, flags);
}

static PVOID packetCancelId(WKN_PACKET *packet)
{
    CHECK(packet && !locked);
    return &cancelId;
}

static VOID WK6_API cancelSend(PVOID context, PVOID id)
{
    CHECK(context == &adapter && !locked);
    cancelled = id;
    ++cancels;
}

static WKN_PACKET *allocateReceive(PVOID lower, PVOID mdl, WKN6_U32 length,
    WKN6_STATUS status)
{
    FAKE_PACKET *packet;
    CHECK(!locked && lower == &lowerAdapter);
    if (failPacket && !--failPacket) return NULL;
    packet = allocate(sizeof(*packet), 0);
    memset(packet, 0, sizeof(*packet));
    packet->Mdl = mdl;
    packet->Length = length;
    packet->Status = status;
    return &packet->Packet;
}

static VOID freeReceive(WKN_PACKET *packet)
{
    FAKE_PACKET *p = (FAKE_PACKET *)packet;
    CHECK(p->Mdl->Count == p->Length);
    release(packet);
}

static VOID WK6_API indicateReceive(PVOID lower, WKN_PACKET **packets, unsigned count)
{
    FAKE_PACKET *p = (FAKE_PACKET *)packets[0];
    CHECK(!locked && lower == &lowerAdapter && count == 1);
    CHECK(receiveCount < ARRAY_SIZE(pendingPackets));
    pendingPackets[receiveCount] = packets[0];
    receivedByte[receiveCount++] = p->Mdl->Data[0];
    receiveStatus = p->Status;
    if (receiveDuringIndication) {
        WKN6_NET_BUFFER_LIST *list = receiveDuringIndication;
        receiveDuringIndication = NULL;
        NdisMIndicateReceiveNetBufferLists(&adapter, list, 0, 1, 0);
    }
    if (inlineReturn) Wk6ReturnPacket(&adapter, packets[0]);
}

static VOID WK6_API returnLists(PVOID context, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    CHECK(!locked && context == &adapter && !list->Next);
    ++returned;
    returnHead = list;
    returnFlags = flags;
}

static WKN6_STATUS openConfig(WK6_DRIVER *d, WK6_ADAPTER *a, PVOID *result)
{
    CHECK(!locked && d == &driver && (!a || a == &adapter));
    scope = a ? 1 : 2;
    *result = &configuration;
    return WKN6_STATUS_SUCCESS;
}

static VOID WK6_API closeConfig(PVOID handle)
{
    CHECK(!locked && handle == &configuration);
    ++closed;
}

static int closeOnRegister;

static WKN6_STATUS WK6_API registerDevice(PVOID wrapper, PUNICODE_STRING name,
    PUNICODE_STRING link, PDRIVER_DISPATCH *dispatches, PDEVICE_OBJECT *object,
    PVOID *result)
{
    CHECK(!locked && wrapper == &lowerWrapper && name && !link && dispatches);
    *object = &device;
    *result = &extensionKey;
    if (closeOnRegister) {
        KIRQL old;
        Wk6Lock(&old);
        driver.Closing = TRUE;
        Wk6Unlock(old);
    }
    return WKN6_STATUS_SUCCESS;
}

static VOID WK6_API deregisterDevice(PVOID handle)
{
    CHECK(!locked && handle == &extensionKey && driver.Refs == 1);
    ++deregistered;
}

static WKN6_STATUS registerSecureDevice(PVOID wrapper, const WK6_DEVICE_ATTRIBUTES *input,
    PDEVICE_OBJECT *object, PVOID *result)
{
    CHECK(input->DefaultSddl == input->DeviceName);
    return registerDevice(wrapper, input->DeviceName, input->SymbolicName,
        input->MajorFunctions, object, result);
}

static PDEVICE_OBJECT workDevice(WK6_DRIVER *d, WK6_ADAPTER *a)
{
    CHECK(d == &driver && a == &adapter);
    return &device;
}

static VOID init(void)
{
    memset(&adapter, 0, sizeof(adapter));
    memset(&driver, 0, sizeof(driver));
    memset(&beneath, 0, sizeof(beneath));
    adapter.Signature = WK6_ADAPTER_SIGNATURE;
    adapter.Lower = &lowerAdapter;
    adapter.Context = &adapter;
    adapter.Driver = &driver;
    WkN6StateInit(&adapter.State);
    CHECK(WkN6InitDone(&adapter.State) && WkN6RestartBegin(&adapter.State));
    CHECK(WkN6RestartComplete(&adapter.State, WKN6_STATUS_SUCCESS));
    driver.Signature = WK6_DRIVER_SIGNATURE;
    driver.Beneath = &beneath;
    driver.Wrapper = &lowerWrapper;
    driver.Chars.SendNetBufferListsHandler = (PVOID)sendLists;
    driver.Chars.ReturnNetBufferListsHandler = (PVOID)returnLists;
    driver.Chars.CancelSendHandler = (PVOID)cancelSend;
    beneath.SendComplete = sendComplete;
    beneath.PacketCancelId = packetCancelId;
    beneath.DescribePacketBuffer = describePacketBuffer;
    beneath.AllocateReceivePacket = allocateReceive;
    beneath.FreeReceivePacket = freeReceive;
    beneath.IndicateReceivePacket = indicateReceive;
    beneath.TxPoolPackets = 8;
    beneath.RxPoolPackets = 8;
    adapter.FrameSize = 1536;
    beneath.OpenConfiguration = openConfig;
    beneath.CloseConfiguration = closeConfig;
    beneath.RegisterDevice = registerDevice;
    beneath.DeregisterDevice = deregisterDevice;
    beneath.WorkDevice = workDevice;
    sends = calls = completed = cancels = receiveCount = returned = 0;
    inlineSend = inlineReturn = 0;
    customFreed = 0;
}

static VOID clean(void)
{
    Wk6HaltPackets(&adapter);
    Wk6FreePackets(&adapter);
    CHECK(!adapter.State.Sends && !adapter.State.Receives && !adapter.RxPackets);
    CHECK(!adapter.ReceivePackets && !adapter.HeldReceives && !adapter.Sends);
    CHECK(!allocations && !mdlCount && !adapter.Refs && !driver.Refs);
}

static WKN6_OBJECT_HEADER header(unsigned type, size_t size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = type;
    h.Revision = 1;
    h.Size = size;
    return h;
}

static VOID testSend(void)
{
    const WKN6_U8 a[] = {1, 2, 3}, b[] = {4, 5};
    FAKE_MDL second = FAKE_MDL_INIT(NULL, b, sizeof(b));
    FAKE_MDL first = FAKE_MDL_INIT(&second, a, sizeof(a));
    WKN_PACKET one = {0}, two = {0}, bad = {0};
    WKN_PACKET *packets[] = {&one, &two, &bad};
    WKN6_NET_BUFFER_LIST unused = {0}, *firstList, *secondList;
    WKN6_NET_BUFFER *buffer;
    FAKE_MDL *copy;
    init();
    one.Private.Head = &first;
    two.Private.Head = &second;
    level = DISPATCH_LEVEL;
    inlineSend = 1;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(sends == 1 && calls == 1 && sendFlags == WKN6_SEND_DISPATCH_LEVEL);
    CHECK(completed == 1 && sentPackets[0] == &one && sendStatus[0] == WKN6_STATUS_SUCCESS);
    CHECK(!allocations && !mdlCount);
    level = PASSIVE_LEVEL;
    inlineSend = 0;
    Wk6SendPackets(&adapter, packets, 3);
    firstList = sendHead;
    secondList = firstList->Next;
    buffer = firstList->FirstNetBuffer;
    CHECK(calls == 2 && sends == 3 && !sendFlags && completed == 2 && adapter.State.Sends == 2);
    CHECK(sentPackets[1] == &bad && sendStatus[1] == WKN6_STATUS_RESOURCES);
    CHECK(buffer->MdlChain == &first && buffer->CurrentMdl == &first &&
          buffer->DataLength == 5 && !buffer->DataOffset && !buffer->CurrentMdlOffset);
    CHECK(secondList && !secondList->Next && first.Next == &second && !second.Next);
    CHECK(!NdisGetPacketFromNetBufferList(&adapter, firstList));
    CHECK(!NdisGetNetBufferListProtocolId(firstList));
    unused.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0x1234ff;
    NdisCopySendNetBufferListInfo(&unused, firstList);
    CHECK((ULONG_PTR)unused.NetBufferListInfo[7] == 0x1234f0);
    CHECK(NdisAllocateNetBufferListContext(firstList, sizeof(PVOID), 0, 1) ==
        WKN6_STATUS_SUCCESS);
    CHECK(NdisAllocateNetBufferListContext(secondList, sizeof(PVOID), 0, 1) ==
        WKN6_STATUS_SUCCESS);
    Wk6CancelSendPackets(&adapter, NULL);
    CHECK(!cancels);
    Wk6CancelSendPackets(&adapter, &cancelId);
    CHECK(cancels == 1 && cancelled == &cancelId);
    Wk6CancelSendPackets(&adapter, &cancelId);
    CHECK(cancels == 1);
    firstList->Next = NULL;
    secondList->Status = WKN6_STATUS_FAILURE;
    unused.Next = secondList;
    NdisMSendNetBufferListsComplete(&adapter, &unused, 0);
    unused.Next = NULL;
    NdisMSendNetBufferListsComplete(&adapter, &unused, 0);
    CHECK(completed == 3 && sentPackets[2] == &two && sendStatus[2] == WKN6_STATUS_FAILURE);
    Wk6SettleSends(&adapter, WKN6_STATUS_REQUEST_ABORTED);
    CHECK(completed == 3 && adapter.State.Sends == 1 && buffer->MdlChain == &first);
    NdisMSendNetBufferListsComplete(&adapter, firstList, 0);
    CHECK(completed == 4 && sentPackets[3] == &one && sendStatus[3] == WKN6_STATUS_REQUEST_ABORTED);
    adapter.State.State = WKN6_PAUSED;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(completed == 5 && sendStatus[4] == WKN6_STATUS_RESOURCES && calls == 2);
    adapter.State.State = WKN6_RUNNING;
    second.Next = &first;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(completed == 6 && calls == 2);
    second.Next = NULL;
    first.Kind = second.Kind = 9;
    beneath.CopyPackets = 1;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(calls == 3 && bufferQueries && mdlCount == 1);
    buffer = sendHead->FirstNetBuffer;
    copy = buffer->MdlChain;
    CHECK(copy != &first && copy->Kind == 1 && copy->Count == 5 && !copy->Next);
    CHECK(!memcmp(copy->Data, a, 3) && !memcmp(copy->Data + 3, b, 2));
    Wk6SettleSends(&adapter, WKN6_STATUS_REQUEST_ABORTED);
    Wk6SettleSends(&adapter, WKN6_STATUS_REQUEST_ABORTED);
    CHECK(completed == 7 && !adapter.State.Sends && mdlCount == 1);
    CHECK(!NdisGetPacketFromNetBufferList(&adapter, sendHead));
    CHECK(NdisAllocateNetBufferListContext(sendHead, sizeof(PVOID), 0, 1) ==
        WKN6_STATUS_SUCCESS);
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 7 && !mdlCount);
    failMdl = 1;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(completed == 8 && calls == 3);
    first.Kind = second.Kind = 0;
    beneath.CopyPackets = 0;
    beneath.CopySendMdls = 1;
    Wk6SendPackets(&adapter, packets, 1);
    buffer = sendHead->FirstNetBuffer;
    CHECK(buffer->MdlChain != &first && mdlCount == 1);
    Wk6CancelSendPackets(&adapter, &cancelId);
    CHECK(cancels == 2);
    sendHead->Status = WKN6_STATUS_REQUEST_ABORTED;
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 9 && sendStatus[8] == WKN6_STATUS_REQUEST_ABORTED);
    Wk6SendPackets(&adapter, packets, 1);
    Wk6HaltPackets(&adapter);
    CHECK(completed == 10 && !adapter.State.Sends && mdlCount == 1);
    clean();
}

static VOID testSendFrameLimit(void)
{
    const WKN6_U8 data[] = {1, 2, 3};
    FAKE_MDL mdl = FAKE_MDL_INIT(NULL, data, sizeof(data));
    WKN_PACKET packet = {0}, *packets[] = {&packet};

    init();
    adapter.FrameSize = sizeof(data);
    packet.Private.Head = &mdl;
    inlineSend = 1;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(calls == 1 && completed == 1 && sendStatus[0] == WKN6_STATUS_SUCCESS);
    --adapter.FrameSize;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(calls == 1 && completed == 2 && sendStatus[1] == WKN6_STATUS_RESOURCES);
    clean();
}

static PVOID WK6_API customAllocate(WKN6_U32 *);
static VOID WK6_API customFree(PVOID);

static VOID testShortListPool(void)
{
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS p = {0};
    WKN6_NET_BUFFER_LIST *list;
    PVOID pool;

    init();
    p.Header = header(WKN6_OBJECT_DEFAULT,
        WKN6_THROUGH(WKN6_NET_BUFFER_LIST_POOL_PARAMETERS, PoolTag));
    p.AllocateNetBuffer = 1;
    p.PoolTag = 0x78543357;
    p.DataSize = 512;
    pool = NdisAllocateNetBufferListPool(&adapter, &p);
    CHECK(pool);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, NULL, 0, 0);
    CHECK(list && list->FirstNetBuffer);
    if (list && list->FirstNetBuffer)
        CHECK(!((WKN6_NET_BUFFER *)list->FirstNetBuffer)->MdlChain);
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    ++p.Header.Size;
    CHECK(!NdisAllocateNetBufferListPool(&adapter, &p));
    clean();
}

static VOID testBuffers(void)
{
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS p = {0};
    WK6_NB_POOL_PARAMETERS b = {0};
    WKN6_NET_BUFFER_LIST *list, *plain;
    WKN6_NET_BUFFER *nb;
    WKN6_NET_BUFFER_LIST_CONTEXT *context;
    WKN6_U8 data[32] = {0};
    PVOID pool, nbPool, mdl;
    unsigned pastBuilt, slot;
    init();
    mdl = NdisAllocateMdl(&adapter, data, sizeof(data));
    CHECK(mdl && built && mdlCount == 1);
    CHECK(!NdisAllocateMdl(&adapter, NULL, 1) && !NdisAllocateMdl(&adapter, data, 0));
    failMdl = 1;
    pastBuilt = built;
    CHECK(!NdisAllocateMdl(&adapter, data, 1) && built == pastBuilt);
    p.Header = header(WKN6_OBJECT_DEFAULT, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    p.PoolTag = 0x1234;
    p.ProtocolId = 2;
    CHECK(!NdisAllocateNetBufferListPool(&adapter, &p));
    p.ProtocolId = 0;
    p.ContextSize = 0xffffU;
    CHECK(!NdisAllocateNetBufferListPool(&adapter, &p));
    p.ContextSize = 1;
    pool = NdisAllocateNetBufferListPool(&adapter, &p);
    CHECK(pool);
    list = NdisAllocateNetBufferList(pool, 0, 0);
    CHECK(list);
    context = list->Context;
    CHECK(context && context->Size == WKN6_ALLOCATION_ALIGNMENT);
    for (slot = 0; slot < 27; ++slot) {
        CHECK(!list->NetBufferListInfo[slot]);
        list->NetBufferListInfo[slot] = data + slot;
    }
    CHECK(list->Context == context && !context->Next && !context->Offset &&
        context->Size == WKN6_ALLOCATION_ALIGNMENT && !list->FirstNetBuffer);
    NdisFreeNetBufferList(list);
    list = NdisAllocateNetBufferList(pool, 0, 0);
    CHECK(list);
    for (slot = 0; slot < 27; ++slot) CHECK(!list->NetBufferListInfo[slot]);
    NdisFreeNetBufferList(list);
    CHECK(pool && !NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, 1));
    CHECK(!NdisAllocateNetBufferList(pool, 1, 0));
    list = NdisAllocateNetBufferList(pool, WKN6_ALLOCATION_ALIGNMENT, WKN6_ALLOCATION_ALIGNMENT);
    CHECK(list && !list->FirstNetBuffer && list->NdisPoolHandle == pool);
    context = list->Context;
    CHECK(context && context->Offset == WKN6_ALLOCATION_ALIGNMENT);
    CHECK(context->Size == 2 * WKN6_ALLOCATION_ALIGNMENT && !context->Next);
    NdisFreeNetBufferPool(pool);
    plain = NdisAllocateNetBufferList(pool, 0, 0);
    CHECK(plain != NULL);
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    CHECK(!NdisAllocateNetBufferList(pool, 0, 0));
    NdisFreeNetBufferList(plain);
    p.AllocateNetBuffer = 1;
    p.ContextSize = 0;
    pool = NdisAllocateNetBufferListPool(&driver, &p);
    CHECK(pool && !NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 30, 3));
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 4, 15);
    CHECK(list && list->NdisPoolHandle == pool);
    nb = list->FirstNetBuffer;
    CHECK(nb->MdlChain == mdl && nb->CurrentMdlOffset == 4 && nb->DataLength == 15);
    CHECK(NdisRetreatNetBufferDataStart(nb, 2, 0, NULL) == WKN6_STATUS_SUCCESS);
    CHECK(nb->MdlChain == mdl && nb->DataOffset == 2 && nb->DataLength == 17);
    failAllocation = 1;
    CHECK(NdisRetreatNetBufferDataStart(nb, 5, 8, NULL) == WKN6_STATUS_RESOURCES);
    CHECK(nb->MdlChain == mdl && nb->DataOffset == 2);
    CHECK(NdisRetreatNetBufferDataStart(nb, 5, 8, NULL) == WKN6_STATUS_SUCCESS);
    CHECK(nb->MdlChain != mdl && mdlCount == 2 && nb->DataOffset == 8 && nb->DataLength == 22);
    NdisAdvanceNetBufferDataStart(nb, 23, TRUE, NULL);
    CHECK(mdlCount == 2 && nb->DataLength == 22);
    NdisAdvanceNetBufferDataStart(nb, 5, TRUE, NULL);
    CHECK(mdlCount == 1 && nb->MdlChain == mdl && nb->DataOffset == 2 && nb->DataLength == 17);
    CHECK(NdisRetreatNetBufferDataStart(nb, 5, 8, customAllocate) == WKN6_STATUS_SUCCESS);
    NdisAdvanceNetBufferDataStart(nb, 5, TRUE, NULL);
    CHECK(nb->MdlChain != mdl && mdlCount == 2 && !customFreed);
    /* A zero-byte advance with the matching deallocator can now trim it. */
    NdisAdvanceNetBufferDataStart(nb, 0, TRUE, customFree);
    CHECK(nb->MdlChain == mdl && mdlCount == 1 && customFreed == 1);
    CHECK(NdisRetreatNetBufferDataStart(nb, 5, 8, customAllocate) == WKN6_STATUS_SUCCESS);
    {
        PVOID external = nb->MdlChain;
        NdisFreeNetBufferListPool(pool);
        NdisFreeNetBufferList(list);
        CHECK(mdlCount == 2 && customFreed == 1);
        customFree(external);
    }
    p.DataSize = 30;
    pool = NdisAllocateNetBufferListPool(NULL, &p);
    list = NdisAllocateNetBufferList(pool, 0, 0);
    CHECK(list && !NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, NULL, 0, 0));
    nb = list->FirstNetBuffer;
    CHECK(nb && nb->DataLength == 30 && nb->MdlChain && mdlCount == 2);
    {
        const WKN6_U8 *storage;
        PVOID next;
        WKN6_U32 bytes;
        list->NetBufferListInfo[26] = data;
        CHECK(list->FirstNetBuffer == nb && nb->DataLength == 30);
        CHECK(describeMdl(nb->MdlChain, &next, &storage, &bytes));
        CHECK(!next && bytes == 30 && !memcmp(storage, data, bytes));
    }
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    CHECK(mdlCount == 1);
    p.AllocateNetBuffer = 0;
    CHECK(!NdisAllocateNetBufferListPool(NULL, &p));
    b.Header = header(WKN6_OBJECT_DEFAULT, sizeof(b));
    b.PoolTag = 0x5678;
    nbPool = NdisAllocateNetBufferPool(&adapter, &b);
    CHECK(nbPool && !NdisAllocateNetBufferList(nbPool, 0, 0));
    nb = NdisAllocateNetBuffer(nbPool, mdl, 0, sizeof(data));
    CHECK(nb && nb->NdisPoolHandle == nbPool && nb->DataLength == sizeof(data));
    NdisFreeNetBuffer(nb);
    NdisFreeNetBufferPool(nbPool);
    b.DataSize = 64;
    nbPool = NdisAllocateNetBufferPool(&adapter, &b);
    CHECK(nbPool && !NdisAllocateNetBuffer(nbPool, mdl, 0, sizeof(data)));
    NdisFreeNetBufferPool(nbPool);
    NdisFreeMdl(mdl);
    clean();
}

static WKN6_U8 customData[128];

static PVOID WK6_API customAllocate(WKN6_U32 *bytes)
{
    CHECK(*bytes <= sizeof(customData));
    return allocateMdl(customData, *bytes);
}

static VOID WK6_API customFree(PVOID mdl)
{
    ++customFreed;
    freeMdl(mdl);
}

static VOID testReceive(void)
{
    const WKN6_U8 a[] = {1, 2, 3, 4}, b[] = {5, 6, 7, 8};
    const WKN6_U8 split[] = {4, 5, 6, 7};
    FAKE_MDL second = FAKE_MDL_INIT(NULL, b, sizeof(b));
    FAKE_MDL first = FAKE_MDL_INIT(&second, a, sizeof(a));
    WKN6_NET_BUFFER_LIST list = {0}, other = {0};
    WKN6_NET_BUFFER nb = {0}, nb2 = {0};
    FAKE_PACKET *p;
    init();
    nb.Next = &nb2;
    nb.MdlChain = nb.CurrentMdl = &first;
    nb.DataOffset = nb.CurrentMdlOffset = 1;
    nb.DataLength = 2;
    nb2.MdlChain = nb2.CurrentMdl = &first;
    nb2.DataOffset = nb2.CurrentMdlOffset = 3;
    nb2.DataLength = 4;
    list.FirstNetBuffer = &nb;
    adapter.FrameSize = 4;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 2 && !returned && adapter.State.Receives == 1 && mdlCount == 2);
    p = (FAKE_PACKET *)pendingPackets[0];
    CHECK(p->Mdl->Kind == 2 && p->Mdl->Data == a + 1 && p->Length == 2);
    p = (FAKE_PACKET *)pendingPackets[1];
    CHECK(p->Mdl->Kind == 1 && p->Length == 4 && !memcmp(p->Mdl->Data, split, sizeof(split)));
    CHECK(first.Next == &second && first.Count == 4 && second.Count == 4);
    Wk6ReturnPacket(&adapter, pendingPackets[1]);
    Wk6ReturnPacket(&adapter, pendingPackets[1]);
    CHECK(!returned && mdlCount == 1);
    level = DISPATCH_LEVEL;
    Wk6ReturnPacket(&adapter, pendingPackets[0]);
    CHECK(returned == 1 && returnHead == &list && returnFlags == WKN6_RETURN_DISPATCH_LEVEL);
    CHECK(!mdlCount && !adapter.State.Receives);
    level = PASSIVE_LEVEL;
    failPacket = 1;
    inlineReturn = 1;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 3 && returned == 2 && !mdlCount && !returnFlags);
    inlineReturn = 0;
    list.Next = &other;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 2, WKN6_RECEIVE_RESOURCES);
    CHECK(receiveCount == 5 && returned == 2 && receiveStatus == WKN6_STATUS_RESOURCES);
    CHECK(!mdlCount && !adapter.State.Receives && list.Next == &other);
    beneath.CopyReceivePackets = 1;
    nb.Next = NULL;
    list.Next = NULL;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    p = (FAKE_PACKET *)pendingPackets[5];
    CHECK(receiveCount == 6 && p->Mdl->Kind == 1 && p->Mdl->Data != a + 1);
    CHECK(!memcmp(p->Mdl->Data, a + 1, 2));
    Wk6ReturnPacket(&adapter, pendingPackets[5]);
    CHECK(returned == 3);
    adapter.FrameSize = 1;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 3, 1, 0);
    CHECK(receiveCount == 6 && returned == 5);
    adapter.FrameSize = 1536;
    adapter.State.State = WKN6_RESTARTING;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, WKN6_RECEIVE_RESOURCES);
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 6 && returned == 5 && adapter.State.Receives == 1);
    Wk6RestartPackets(&adapter, 0);
    CHECK(returned == 6 && !adapter.State.Receives);
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    adapter.State.State = WKN6_RUNNING;
    inlineReturn = 1;
    Wk6RestartPackets(&adapter, 1);
    CHECK(returned == 7 && receiveCount == 7 && !adapter.State.Receives);
    nb.Next = &nb;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 7 && returned == 8);
    nb.Next = NULL;
    CHECK(NdisRetreatNetBufferDataStart(&nb, 2, 8, customAllocate) == WKN6_STATUS_SUCCESS);
    NdisAdvanceNetBufferDataStart(&nb, 2, TRUE, customFree);
    CHECK(customFreed == 1 && nb.MdlChain == &first);
    clean();
}

#ifdef WKN6_NATIVE_WIFI
/* A Native 802.11 adapter's packets (record 0115, section 3.5): an Ethernet
 * send goes to the image as an MSDU with its send context in the
 * media-specific slot, EAPOL exempt before the pairwise key; a received
 * MSDU is indicated as an Ethernet frame, its RSSI kept, and a frame that
 * does not convert is returned without an indication. */
static VOID testWifi(void)
{
    static const WKN6_U8 own[6] = { 4, 0, 0, 0, 0, 0 }, ap[6] = { 2, 0x76, 0x12, 0, 0, 1 };
    static const WKN6_U8 source[6] = { 0x0a, 0, 0, 0, 0, 9 };
    static const WKN6_U8 ssid[] = { 0x41 };
    WKN6_U8 eth[60], msdu[36], context[48];
    WKN6_U8 assoc[195] = { 0x80, 1, 88 }, connection[8] = { 0x80, 1, 8 };
    WK6W_INDICATION ind;
    FAKE_MDL frame = FAKE_MDL_INIT(NULL, eth, sizeof(eth));
    FAKE_MDL air = FAKE_MDL_INIT(NULL, msdu, sizeof(msdu));
    WKN_PACKET one = { 0 };
    WKN_PACKET *packets[] = { &one };
    WKN6_NET_BUFFER_LIST list = { 0 };
    WKN6_NET_BUFFER nb = { 0 };
    const WKN6_U8 *sent, *ctx;
    WKN6_NET_BUFFER *buffer;
    FAKE_PACKET *p;
    WK6_WIFI *w = malloc(sizeof(*w));
    CHECK(w != NULL);
    init();
    Wk6wInit(w, own, 0, NULL, 0);
    Wk6wBringUp(w);
    while (Wk6wPumpNext(w) == WK6W_PUMP_CTL) Wk6wPumpDone(w, WKNW_SUCCESS, 0);
    CHECK(w->Ctl.State == WKNW_IDLE);
    w->Ctl.Latch.BssidSet = 1;
    memcpy(w->Ctl.Latch.Bssid, ap, 6);
    WkNwCtlSetSsid(&w->Ctl, ssid, sizeof(ssid), 1);
    while (Wk6wPumpNext(w) == WK6W_PUMP_CTL) Wk6wPumpDone(w, WKNW_SUCCESS, 0);
    CHECK(w->Ctl.ConnectIssued && w->Ctl.ConnectOpen);
    memcpy(assoc + 4, ap, 6);
    Wk6wStatus(w, WKNW_STATUS_ASSOCIATION_COMPLETION, assoc, sizeof(assoc));
    Wk6wStatus(w, WKNW_STATUS_CONNECTION_COMPLETION, connection, sizeof(connection));
    CHECK(Wk6wIndication(w, &ind) && ind.Code == WK6W_STATUS_MEDIA_CONNECT);
    CHECK(w->Ctl.State == WKNW_CONNECTED && !w->Ctl.ConnectOpen && !w->Ctl.Count);
    adapter.Wifi = w;
    adapter.FrameSize = 1514;

    memset(eth, 0, sizeof(eth));
    memset(eth, 0xff, 6);
    memcpy(eth + 6, own, 6);
    eth[12] = 0x08;
    eth[14] = 0x45;
    one.Private.Head = &frame;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(calls == 1 && sends == 1 && !completed);
    buffer = sendHead->FirstNetBuffer;
    sent = ((FAKE_MDL *)buffer->MdlChain)->Data;
    CHECK(buffer->DataLength == 24 + 8 + 46);
    CHECK(sent[0] == 0x08 && sent[1] == 0x01 && !memcmp(sent + 4, ap, 6) && !memcmp(sent + 10, own, 6));
    CHECK(sent[16] == 0xff && sent[21] == 0xff && sent[24] == 0xAA && sent[26] == 0x03);
    CHECK(sent[30] == 0x08 && sent[31] == 0x00 && sent[32] == 0x45);
    ctx = sendHead->NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC];
    CHECK(ctx && ctx[0] == 0x80 && ctx[1] == 1 && ctx[3] == 0 && ctx[4] == 0 && ctx[8] == 0xff);
#if defined(_WIN64) || defined(WKNW_ABI_X64)
    CHECK(ctx[2] == 32 && ctx[24] == 0 && ctx[31] == 0);
#else
    CHECK(ctx[2] == 24 && ctx[20] == 0 && ctx[23] == 0);
#endif
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 1 && sendStatus[0] == WKN6_STATUS_SUCCESS && !mdlCount && !allocations);
    CHECK(!w->EapolPending && !eapolSettled);       /* not EAPOL: not counted */
    eth[12] = 0x88;
    eth[13] = 0x8e;
    Wk6SendPackets(&adapter, packets, 1);
    ctx = sendHead->NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC];
    CHECK(calls == 2 && ctx[4] == 2);               /* DOT11_EXEMPT_ON_KEY_MAPPING_KEY_UNAVAILABLE */
    /* an EAPOL send is out with the image until its completion (record
     * 0115, section 3.6) */
    CHECK(w->EapolPending == 1 && !eapolSettled);
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 2 && !mdlCount);
    CHECK(!w->EapolPending && eapolSettled == 1);
    /* with the pairwise key set EAPOL still goes "exempt on key-mapping key
     * unavailable": the image judges by the key it holds as it transmits */
    w->PairwiseKey = 1;
    Wk6SendPackets(&adapter, packets, 1);
    ctx = sendHead->NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC];
    CHECK(calls == 3 && ctx[4] == 2 && w->EapolPending == 1);
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 3 && !w->EapolPending && eapolSettled == 2);
    w->PairwiseKey = 0;
    /* refused at the gate (a reset settling): counted and settled at once */
    adapter.ResetSettling = TRUE;
    Wk6SendPackets(&adapter, packets, 1);
    adapter.ResetSettling = FALSE;
    CHECK(calls == 3 && completed == 4 && sendStatus[3] != WKN6_STATUS_SUCCESS);
    CHECK(!w->EapolPending && eapolSettled == 3 && !mdlCount);
    /* counted, then failed in preparation (no MDL for the MSDU): settled
     * there, never reaching the image */
    failMdl = 1;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(!failMdl && calls == 3 && completed == 5 && sendStatus[4] == WKN6_STATUS_RESOURCES);
    CHECK(!w->EapolPending && eapolSettled == 4 && !mdlCount && !allocations);

    /* From DS: to us from source, through the AP; LLC/SNAP, IPv4, 4 bytes */
    memset(msdu, 0, sizeof(msdu));
    msdu[0] = 0x08;
    msdu[1] = 0x02;
    memcpy(msdu + 4, own, 6);
    memcpy(msdu + 10, ap, 6);
    memcpy(msdu + 16, source, 6);
    msdu[24] = msdu[25] = 0xAA;
    msdu[26] = 0x03;
    msdu[30] = 0x08;
    msdu[32] = 0x45;
    memset(context, 0, sizeof(context));
    context[0] = 0x80;
    context[1] = 1;
    context[2] = sizeof(context);
    context[20] = 0xce;                             /* lRSSI -50 */
    context[21] = context[22] = context[23] = 0xff;
    nb.MdlChain = nb.CurrentMdl = &air;
    nb.DataLength = sizeof(msdu);
    list.FirstNetBuffer = &nb;
    list.NetBufferListInfo[WK6_INFO_MEDIA_SPECIFIC] = context;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 1 && !returned);
    p = (FAKE_PACKET *)pendingPackets[0];
    CHECK(p->Length == 14 + 4 && p->Mdl->Count == 18 && p->Mdl->Data != msdu);
    CHECK(!memcmp(p->Mdl->Data, own, 6) && !memcmp(p->Mdl->Data + 6, source, 6));
    CHECK(p->Mdl->Data[12] == 0x08 && p->Mdl->Data[13] == 0x00 && p->Mdl->Data[14] == 0x45);
    CHECK(w->RssiValid && (int)w->Rssi == -50);
    Wk6ReturnPacket(&adapter, pendingPackets[0]);
    CHECK(returned == 1 && !mdlCount);
    /* an Ethernet frame longer than the frame size is returned, not indicated */
    adapter.FrameSize = 17;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 1 && returned == 2 && !mdlCount && !adapter.State.Receives);
    adapter.FrameSize = 1514;
    /* a null-function frame carries no MSDU: returned, not indicated */
    msdu[0] = 0x48;
    NdisMIndicateReceiveNetBufferLists(&adapter, &list, 0, 1, 0);
    CHECK(receiveCount == 1 && returned == 3 && !mdlCount && !adapter.State.Receives);
    adapter.Wifi = NULL;
    free(w);
    clean();
}
#endif

static VOID testRestartReceiveOrder(void)
{
    const WKN6_U8 frame[] = {1, 2, 3, 4, 5};
    FAKE_MDL mdls[ARRAY_SIZE(frame)] = {0};
    WKN6_NET_BUFFER buffers[ARRAY_SIZE(frame)] = {{0}};
    WKN6_NET_BUFFER_LIST lists[ARRAY_SIZE(frame)] = {{0}};
    unsigned i;

    init();
    inlineReturn = 1;
    for (i = 0; i < ARRAY_SIZE(frame); ++i) {
        mdls[i].Data = &frame[i];
        mdls[i].Count = 1;
        buffers[i].MdlChain = buffers[i].CurrentMdl = &mdls[i];
        buffers[i].DataLength = 1;
        lists[i].FirstNetBuffer = &buffers[i];
    }
    CHECK(WkN6PauseBegin(&adapter.State) && WkN6PauseComplete(&adapter.State));
    CHECK(WkN6RestartBegin(&adapter.State));
    NdisMIndicateReceiveNetBufferLists(&adapter, &lists[0], 0, 1, 0);
    NdisMIndicateReceiveNetBufferLists(&adapter, &lists[1], 0, 1, 0);
    CHECK(WkN6RestartComplete(&adapter.State, WKN6_STATUS_SUCCESS));
    NdisMIndicateReceiveNetBufferLists(&adapter, &lists[2], 0, 1, 0);
    NdisMIndicateReceiveNetBufferLists(&adapter, &lists[4], 0, 1, WKN6_RECEIVE_RESOURCES);
    CHECK(!receiveCount && !returned && adapter.State.Receives == 3);
    receiveDuringIndication = &lists[3];
    Wk6RestartPackets(&adapter, 1);
    CHECK(receiveCount == 4 && returned == 4 && !adapter.State.Receives);
    CHECK(!memcmp(receivedByte, frame, 4));
    NdisMIndicateReceiveNetBufferLists(&adapter, &lists[4], 0, 1, WKN6_RECEIVE_RESOURCES);
    CHECK(receiveCount == 5 && returned == 4 && receivedByte[4] == frame[4]);
    clean();
}

static VOID testProviders(void)
{
    WK6_CONFIGURATION_OBJECT c = {0};
    WK6_CONFIGURATION *reference;
    WK6_DEVICE_ATTRIBUTES attributes = {0};
    UNICODE_STRING name = {0};
    PDRIVER_DISPATCH dispatch = NULL;
    PDEVICE_OBJECT object;
    PVOID result;
    LARGE_INTEGER uptime;
    WKN6_U8 *extension;
    unsigned i;
    init();
    c.Header = header(0xa9, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
    c.NdisHandle = &adapter;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_SUCCESS && scope == 1);
    reference = Wk6ReferenceConfiguration(result);
    CHECK(reference && reference->Signature == WK6_CONFIGURATION_SIGNATURE);
    CHECK(reference->Lower == &configuration && reference->Provider == &beneath);
    Wk6CloseConfiguration(result);
    CHECK(!closed && !Wk6ReferenceConfiguration(result));
    Wk6ReleaseConfiguration(reference);
    CHECK(closed == 1);
    c.NdisHandle = &driver;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_SUCCESS && scope == 2);
    Wk6CloseConfiguration(result);
    CHECK(closed == 2);
    failAllocation = 1;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_RESOURCES && !result);
    CHECK(closed == 3);
    /* The filter-instance flag means nothing for a miniport handle: opened
     * (Windows 7's E1G60I32.SYS sets it); a flag WDK 7.1 lacks is refused. */
    c.Flags = 1;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_SUCCESS && result && scope == 2);
    Wk6CloseConfiguration(result);
    CHECK(closed == 4);
    c.Flags = 2;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_NOT_SUPPORTED && !result);
    c.Flags = 0;
    c.Header.Size--;
    CHECK(NdisOpenConfigurationEx(&c, &result) == WKN6_STATUS_INVALID_DATA);
    result = NdisAllocateMemoryWithTagPriority(&adapter, 5, 42, 16);
    CHECK(result && ((WKN6_U8 *)result)[4] == 0xab);
    release(result);
    failAllocation = 1;
    CHECK(!NdisAllocateMemoryWithTagPriority(&adapter, 5, 42, 16));
    interruptTime = 0x100000005ULL * 10000ULL + 9999;
    NdisGetSystemUpTimeEx(&uptime);
    CHECK(uptime.QuadPart == 0x100000005LL);
    attributes.Header = header(0x85, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    attributes.DeviceName = &name;
    attributes.MajorFunctions = &dispatch;
    attributes.ExtensionSize = 17;
    CHECK(NdisRegisterDeviceEx(&driver, &attributes, &object, &result) == WKN6_STATUS_SUCCESS);
    CHECK(object == &device && result && *(WKN6_U32 *)result == WK6_DEVICE_SIGNATURE);
    extension = NdisGetDeviceReservedExtension(object);
    CHECK(extension && !((size_t)extension % WKN6_ALLOCATION_ALIGNMENT));
    for (i = 0; i < 17; ++i) CHECK(extension[i] == 0);
    extension[16] = 9;
    CHECK(((WKN6_U8 *)NdisGetDeviceReservedExtension(object))[16] == 9);
    NdisDeregisterDeviceEx(result);
    NdisDeregisterDeviceEx(result);
    CHECK(deregistered == 1 && !NdisGetDeviceReservedExtension(object));
    attributes.DefaultSddl = &name;
    CHECK(NdisRegisterDeviceEx(&driver, &attributes, &object, &result) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!object && !result);
    beneath.RegisterSecureDevice = registerSecureDevice;
    CHECK(NdisRegisterDeviceEx(&driver, &attributes, &object, &result) == WKN6_STATUS_SUCCESS);
    CHECK(object == &device && NdisGetDeviceReservedExtension(object));
    NdisDeregisterDeviceEx(result);
    CHECK(deregistered == 2);
    closeOnRegister = 1;
    CHECK(NdisRegisterDeviceEx(&driver, &attributes, &object, &result) == WKN6_STATUS_FAILURE);
    CHECK(deregistered == 3 && !object && !result && !NdisGetDeviceReservedExtension(&device));
    closeOnRegister = 0;
    clean();
}

static PVOID resetInCallback;
static unsigned vendorPending;
static BOOLEAN resetCancelled;

static VOID WK6_API timerCallback(PVOID one, PVOID context, PVOID two, PVOID three)
{
    CHECK(!locked && level == DISPATCH_LEVEL && !one && !two && !three);
    CHECK(adapter.Calls == 1);
    ++timerCalls;
    timerArgument = context;
    if (vendorPending) --vendorPending;
    if (resetInCallback) {
        /* A set from inside the callback waits for it to retire before the
         * lower timer is armed; a cancel then still withdraws it. */
        PVOID handle = resetInCallback;
        LARGE_INTEGER later;
        resetInCallback = NULL;
        later.QuadPart = -10000;
        CHECK(!NdisSetTimerObject(handle, later, 0, NULL) && !fakeTimer->Pending);
        resetCancelled = NdisCancelTimerObject(handle);
    }
}

/* The vendor's emCancelAllTimersSync pattern: a FALSE cancel of a pending
 * timer counts on its callback, and polls until it has run. */
static int vendorCancel(PVOID timer)
{
    if (NdisCancelTimerObject(timer)) return 1;
    ++vendorPending;
    return 0;
}

static VOID testCancelRace(void)
{
    WK6_TIMER_CHARACTERISTICS t = {0};
    LARGE_INTEGER due;
    PVOID timer;
    unsigned before, polls;
    init();
    t.Header = header(0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    t.AllocationTag = 11;
    t.TimerFunction = timerCallback;
    t.FunctionContext = &configuration;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    interruptTime = 1000;
    due.QuadPart = -10000;
    level = DISPATCH_LEVEL;
    /* Removed before expiry: TRUE and no callback. */
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    CHECK(vendorCancel(timer) && !fakeTimer->Pending);
    /* The expiry won the cancel: FALSE, the firing is delivered exactly once
     * and nothing is rearmed. Without it the vendor's poll never ends. */
    before = timerCalls;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    fakeTimer->Dispatching = 1;
    CHECK(!vendorCancel(timer) && vendorPending == 1);
    CHECK(!NdisCancelTimerObject(timer) && vendorPending == 1);
    for (polls = 0; vendorPending && polls < 3; ++polls)
        if (fakeTimer->Pending) fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(!vendorPending && polls == 1 && timerCalls == before + 1);
    CHECK(!fakeTimer->Pending && !adapter.Calls && changed);
    CHECK(!NdisCancelTimerObject(timer));
    /* An expiry owed to a FALSE cancel survives a new set: it runs once with
     * the new set's context, then the new set fires at its own time. */
    before = timerCalls;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    fakeTimer->Dispatching = 1;
    CHECK(!vendorCancel(timer));
    CHECK(!NdisSetTimerObject(timer, due, 0, &cancelId));
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == before + 1 && timerArgument == &cancelId && !vendorPending);
    CHECK(fakeTimer->Pending);
    interruptTime += 10000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == before + 2 && !fakeTimer->Pending);
    /* A set made inside the callback has no lower arm yet: a cancel
     * withdraws it and says so. */
    before = timerCalls;
    resetInCallback = timer;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    interruptTime += 10000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == before + 1 && resetCancelled && !fakeTimer->Pending);
    CHECK(!NdisCancelTimerObject(timer));
    /* Once the image's callbacks have closed an owed firing is dropped. */
    before = timerCalls;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    fakeTimer->Dispatching = 1;
    CHECK(!vendorCancel(timer));
    adapter.HaltImageClosed = TRUE;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == before && !adapter.Calls && !fakeTimer->Pending);
    adapter.HaltImageClosed = FALSE;
    vendorPending = 0;
    level = PASSIVE_LEVEL;
    /* A periodic cancel that waits keeps its waiter count balanced when a
     * one-shot set arrives meanwhile: the new set is then armed. */
    before = timerCalls;
    CHECK(!NdisSetTimerObject(timer, due, 5, NULL));
    fakeTimer->Dispatching = 1;
    setDuringCancel = timer;
    CHECK(!NdisCancelTimerObject(timer) && !setDuringCancel);
    CHECK(timerCalls == before + 1 && fakeTimer->Pending);
    interruptTime += 10000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == before + 2 && !fakeTimer->Pending);
    NdisFreeTimerObject(timer);
    CHECK(!fakeTimer && !adapter.Refs);
    clean();
}

static VOID WK6_API workCallback(PVOID context, PVOID handle)
{
    CHECK(!locked && level == PASSIVE_LEVEL && handle);
    ++workCalls;
    workArgument = context;
    NdisFreeIoWorkItem(handle);
}

static VOID testAsync(void)
{
    WK6_TIMER_CHARACTERISTICS t = {0};
    LARGE_INTEGER due;
    PVOID timer, work;
    init();
    t.Header = header(0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    t.AllocationTag = 11;
    t.TimerFunction = timerCallback;
    t.FunctionContext = &configuration;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    CHECK(timer && adapter.Refs == 1);
    interruptTime = 300;
    due.QuadPart = -10001;
    CHECK(!NdisSetTimerObject(timer, due, 3, NULL) && fakeTimer->Delay == 2);
    CHECK(NdisSetTimerObject(timer, due, 3, NULL));
    interruptTime += 20000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == 1 && timerArgument == &configuration && fakeTimer->Delay == 3);
    interruptTime += 30000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == 2 && fakeTimer->Pending && fakeTimer->Delay == 3);
    level = DISPATCH_LEVEL;
    CHECK(!NdisCancelTimerObject(timer) && fakeTimer->Pending);
    level = PASSIVE_LEVEL;
    CHECK(NdisCancelTimerObject(timer) && !NdisCancelTimerObject(timer));
    CHECK(!NdisSetTimerObject(timer, due, 3, NULL));
    /* The expiry won: FALSE, and the passive drain delivers that firing once. */
    fakeTimer->Dispatching = 1;
    CHECK(!NdisCancelTimerObject(timer) && timerCalls == 3 && !fakeTimer->Pending);
    systemTime = 100000;
    due.QuadPart = 160000;
    CHECK(!NdisSetTimerObject(timer, due, 0, &cancelId) && fakeTimer->Delay == 6);
    fakeTimer->Dispatching = 1;
    CHECK(!NdisSetTimerObject(timer, due, 0, &cancelId));
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == 3 && fakeTimer->Pending && fakeTimer->Delay == 6);
    interruptTime += 60000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(timerCalls == 4 && timerArgument == &cancelId && !fakeTimer->Pending);
    due.QuadPart = -20000;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    level = DISPATCH_LEVEL;
    CHECK(NdisCancelTimerObject(timer) && !NdisCancelTimerObject(timer));
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    fakeTimer->Dispatching = 1;
    CHECK(!NdisCancelTimerObject(timer) && fakeTimer && adapter.Refs == 1);
    level = PASSIVE_LEVEL;
    NdisFreeTimerObject(timer);
    CHECK(adapter.Refs == 1 && fakeTimer && !NdisCancelTimerObject(timer));
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(fakeTimer && finalizeItem);
    runFinalizer();
    CHECK(!fakeTimer && !adapter.Refs && timerCalls == 4);
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    freeOnSet = timer;
    NdisSetTimerObject(timer, due, 0, NULL);
    runFinalizer();
    CHECK(!freeOnSet && !fakeTimer && !adapter.Refs);
    failAllocation = 2;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_RESOURCES && !timer);
    CHECK(!NdisAllocateIoWorkItem(NULL));
    work = NdisAllocateIoWorkItem(&adapter);
    CHECK(work && adapter.Refs == 1 && !fakeWork->Pending);
    NdisQueueIoWorkItem(work, workCallback, &cancelId);
    NdisQueueIoWorkItem(work, workCallback, &configuration);
    CHECK(fakeWork->Pending);
    fire(fakeWork, PASSIVE_LEVEL);
    runFinalizer();
    CHECK(workCalls == 1 && workArgument == &cancelId && !fakeWork && !adapter.Refs);
    work = NdisAllocateIoWorkItem(&adapter);
    NdisQueueIoWorkItem(work, workCallback, &configuration);
    NdisFreeIoWorkItem(work);
    CHECK(fakeWork && adapter.Refs == 1);
    fire(fakeWork, PASSIVE_LEVEL);
    runFinalizer();
    CHECK(workCalls == 1 && !fakeWork && !adapter.Refs);

    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    CHECK(!NdisSetTimerObject(timer, due, 3, NULL));
    work = NdisAllocateIoWorkItem(&adapter);
    CHECK(work);
    NdisQueueIoWorkItem(work, workCallback, &configuration);
    /* While HaltHandlerEx runs (indications closed) the image's own timer
     * and work item are still delivered: an image waits in its halt for the
     * callback of a timer it could not cancel. The periodic timer stays
     * armed for its next period. */
    adapter.HaltCallbacksClosed = TRUE;
    interruptTime += 30000;
    {
        unsigned before = changed;
        fire(fakeTimer, DISPATCH_LEVEL);
        CHECK(!adapter.Calls && changed == before + 1);
    }
    fire(fakeWork, PASSIVE_LEVEL);
    runFinalizer();
    CHECK(timerCalls == 5 && fakeTimer->Pending && workCalls == 2 && !adapter.Calls);
    /* Once the halt has returned neither enters the image (the callback
     * freed the first work item). */
    work = NdisAllocateIoWorkItem(&adapter);
    CHECK(work && !fakeWork->Pending);
    NdisQueueIoWorkItem(work, workCallback, &configuration);
    adapter.HaltImageClosed = TRUE;
    interruptTime += 30000;
    fire(fakeTimer, DISPATCH_LEVEL);
    fire(fakeWork, PASSIVE_LEVEL);
    CHECK(timerCalls == 5 && !fakeTimer->Pending && workCalls == 2 && !adapter.Calls);
    NdisFreeTimerObject(timer);
    NdisFreeIoWorkItem(work);
    clean();
}

static VOID closeAsyncStart(void)
{
    KIRQL saved = level, old;
    /* Run the initialize thread at this provider or image boundary. */
    CHECK(!locked);
    level = PASSIVE_LEVEL;
    Wk6Lock(&old);
    adapter.Signature = 0;
    Wk6RundownAdapterAsync(&adapter, &old);
    CHECK(old == PASSIVE_LEVEL);
    Wk6Unlock(old);
    level = saved;
}

static VOID closeWhileAllocated(void)
{
    CHECK(adapter.Refs == 1 && driver.Refs == 0);
    closeAsyncStart();
    CHECK(adapter.Refs == 1 && driver.Refs == 0);
}

static VOID closeWhileReserved(void)
{
    CHECK(adapter.Refs == 1 && driver.Refs == 0);
    closeAsyncStart();
    CHECK(adapter.Refs == 1 && driver.Refs == 0 && !finalizeItem);
}

static VOID closeWhileWaiting(void)
{
    /* Public free already unlinked the timer while the periodic cancel
     * waiter was still using it. Rundown must find that retired record. */
    NdisFreeTimerObject(rundownTimerHandle);
    CHECK(adapter.Refs == 1 && fakeTimer->Pending);
    driver.Closing = TRUE;
    closeAsyncStart();
    CHECK(!adapter.Refs && driver.Refs == 1 && !finalizeItem);
}

static VOID WK6_API closingCallback(PVOID first, PVOID context, PVOID second, PVOID third)
{
    PVOID rejected = context;
    LARGE_INTEGER due;
    unsigned queued = queueCalls;
    (void)first; (void)second; (void)third;
    CHECK(level == DISPATCH_LEVEL && !locked && adapter.Calls == 1);
    closeAsyncStart();
    CHECK(adapter.Refs == 1 && !driver.Refs && !fakeWork);
    CHECK(NdisAllocateTimerObject(&adapter, context, &rejected) != WKN6_STATUS_SUCCESS && !rejected);
    CHECK(!NdisAllocateIoWorkItem(&adapter));
    due.QuadPart = -1;
    CHECK(!NdisSetTimerObject(rundownTimerHandle, due, 1, NULL));
    NdisQueueIoWorkItem(rundownWorkHandle, workCallback, NULL);
    CHECK(queueCalls == queued && adapter.Calls == 1);
}

static VOID testAsyncRundown(void)
{
    WK6_TIMER_CHARACTERISTICS t = {0};
    LARGE_INTEGER due;
    unsigned freed, called;
    PVOID timer, work;

    t.Header = header(0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    t.TimerFunction = timerCallback;
    t.FunctionContext = &configuration;
    due.QuadPart = -1;

    init();
    freed = asyncFrees;
    onTimerAllocate = closeWhileAllocated;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_FAILURE && !timer);
    CHECK(!fakeTimer && !adapter.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    onWorkAllocate = closeWhileAllocated;
    CHECK(!NdisAllocateIoWorkItem(&adapter));
    CHECK(!fakeWork && !adapter.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    onTimerSet = closeWhileReserved;
    NdisSetTimerObject(timer, due, 0, NULL);
    CHECK(fakeTimer && !fakeTimer->Pending && finalizeItem && !adapter.Refs && driver.Refs == 1);
    NdisFreeTimerObject(timer);
    runFinalizer();
    CHECK(!fakeTimer && !driver.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    called = workCalls;
    work = NdisAllocateIoWorkItem(&adapter);
    CHECK(work);
    onWorkQueue = closeWhileReserved;
    NdisQueueIoWorkItem(work, workCallback, &configuration);
    CHECK(fakeWork->Pending && !adapter.Refs && driver.Refs == 1 && !finalizeItem);
    NdisFreeIoWorkItem(work);
    fire(fakeWork, PASSIVE_LEVEL);
    CHECK(workCalls == called && finalizeItem && asyncFrees == freed);
    runFinalizer();
    CHECK(!fakeWork && !driver.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    NdisSetTimerObject(timer, due, 0, NULL);
    closeAsyncStart();
    CHECK(!fakeTimer && !adapter.Refs && !driver.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    called = timerCalls;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &rundownTimerHandle) == WKN6_STATUS_SUCCESS);
    NdisSetTimerObject(rundownTimerHandle, due, 3, NULL);
    fakeTimer->Dispatching = 1;
    onWait = closeWhileWaiting;
    CHECK(!NdisCancelTimerObject(rundownTimerHandle));
    CHECK(finalizeItem && fakeTimer && timerCalls == called && !adapter.Refs && driver.Refs == 1);
    runFinalizer();
    CHECK(!fakeTimer && !driver.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    /* A finalizer queued by a dispatch-level public free is still visible. */
    level = DISPATCH_LEVEL;
    NdisFreeTimerObject(timer);
    level = PASSIVE_LEVEL;
    CHECK(finalizeItem && adapter.Refs == 1 && !driver.Refs);
    closeAsyncStart();
    CHECK(finalizeItem && !adapter.Refs && driver.Refs == 1);
    runFinalizer();
    CHECK(!fakeTimer && !driver.Refs && asyncFrees == freed + 1);
    clean();

    init();
    freed = asyncFrees;
    t.TimerFunction = closingCallback;
    t.FunctionContext = &t;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &rundownTimerHandle) == WKN6_STATUS_SUCCESS);
    rundownWorkHandle = NdisAllocateIoWorkItem(&adapter);
    CHECK(rundownWorkHandle);
    NdisSetTimerObject(rundownTimerHandle, due, 1, NULL);
    interruptTime += 10000;
    fire(fakeTimer, DISPATCH_LEVEL);
    CHECK(!adapter.Calls && !adapter.Refs && driver.Refs == 1 && finalizeItem && fakeTimer);
    /* The idle work item was retired on the initialize thread. The DPC
     * scheduled the timer after the callback and lower delivery finished. */
    CHECK(asyncFrees == freed + 1);
    runFinalizer();
    CHECK(!fakeTimer && !driver.Refs && asyncFrees == freed + 2);
    clean();
}


static VOID testRefusals(void)
{
    WKN6_NET_BUFFER nb = {0};
    WKN6_U8 byte = 0xab;
    PVOID result = &byte;
    init();
    CHECK(!NdisMGetBusData(&adapter, 2, 0, &byte, 1) && byte == 0xab);
    CHECK(!NdisMSetBusData(&adapter, 2, 0, &byte, 1) && byte == 0xab);
    CHECK(NdisMRegisterScatterGatherDma(&adapter, NULL, &result) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!result);
    NdisMDeregisterScatterGatherDma(NULL);
    CHECK(NdisMAllocateNetBufferSGList(NULL, &nb, NULL, 0, &byte, 1) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(byte == 0xab);
    NdisMFreeNetBufferSGList(NULL, NULL, &nb);
    result = &byte;
    CHECK(NdisMRegisterInterruptEx(&adapter, NULL, NULL, &result) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!result);
    NdisMDeregisterInterruptEx(NULL);
    CHECK(!NdisMSynchronizeWithInterruptEx(NULL, 0, NULL, NULL));
    NdisMIdleNotificationConfirm(&adapter, 3);
    NdisMIdleNotificationComplete(&adapter);
    NdisMIdleNotificationCompleteEx(&adapter, WKN6_STATUS_SUCCESS);
    NdisMIdleNotificationCompleteEx(&adapter, WKN6_STATUS_FAILURE);
    NdisMIdleNotificationCompleteEx(NULL, WKN6_STATUS_PENDING);
    NdisMIdleNotificationConfirm(NULL, 0xffffffffU);
    CHECK(adapter.State.State == WKN6_RUNNING && !adapter.State.ResetPending);
    clean();
}

/* Record 0118: NdisCopyFromNetBufferToNetBuffer across MDL chains, at
 * offsets, bounded by both data spaces, and refused over an unmapped MDL. */
static void testCopyBetweenBuffers(void)
{
    WKN6_U8 a[10], b[7], c[16], d[16];
    FAKE_MDL *sa, *sb, *dc, *dd;
    WKN6_NET_BUFFER src, dst;
    WKN6_U32 copied, i;
    for (i = 0; i < sizeof(a); ++i) a[i] = (WKN6_U8)(i + 1);
    for (i = 0; i < sizeof(b); ++i) b[i] = (WKN6_U8)(i + 11);
    memset(c, 0, sizeof(c));
    memset(d, 0, sizeof(d));
    sa = allocateMdl(a, sizeof(a));
    sb = allocateMdl(b, sizeof(b));
    dc = allocateMdl(c, 5);
    dd = allocateMdl(d, sizeof(d));
    linkMdl(sa, sb);
    linkMdl(dc, dd);
    memset(&src, 0, sizeof(src));
    memset(&dst, 0, sizeof(dst));
    src.CurrentMdl = sa;
    src.CurrentMdlOffset = 2;            /* data: a[2..9], b[0..6]: 15 bytes */
    src.DataLength = 15;
    dst.CurrentMdl = dc;
    dst.CurrentMdlOffset = 1;            /* data: c[1..4], d[0..]: 12 bytes */
    dst.DataLength = 12;
    /* Source offset 6 (a[8]), destination offset 2 (c[3]), 7 bytes asked. */
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 2, 7, &src, 6, &copied) == WKN6_STATUS_SUCCESS && copied == 7);
    CHECK(c[3] == 9 && c[4] == 10 && d[0] == 11 && d[1] == 12 && d[4] == 15 && d[5] == 0 && c[2] == 0);
    /* More asked than the source holds after its offset. */
    memset(d, 0, sizeof(d));
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 4, 100, &src, 12, &copied) == WKN6_STATUS_SUCCESS && copied == 3);
    CHECK(d[0] == 15 && d[1] == 16 && d[2] == 17 && d[3] == 0);
    /* The destination's data space ends first. */
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 10, 100, &src, 0, &copied) == WKN6_STATUS_SUCCESS && copied == 2);
    /* An offset past the data: nothing. */
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 0, 4, &src, 15, &copied) == WKN6_STATUS_SUCCESS && copied == 0);
    /* A copy that ends exactly at an unmapped MDL, and a zero-byte copy. */
    sb->Data = NULL;
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 0, 8, &src, 0, &copied) == WKN6_STATUS_SUCCESS && copied == 8);
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 0, 0, &src, 8, &copied) == WKN6_STATUS_SUCCESS && copied == 0);
    /* An exhausted window on one side: the other side's unmapped MDL is not looked at. */
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 12, 4, &src, 8, &copied) == WKN6_STATUS_SUCCESS && copied == 0);
    dc->Data = NULL;
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 0, 4, &src, 15, &copied) == WKN6_STATUS_SUCCESS && copied == 0);
    /* A destination MDL wholly skipped by the offset is not needed mapped. */
    sb->Data = b;
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 4, 2, &src, 0, &copied) == WKN6_STATUS_SUCCESS && copied == 2);
    dc->Data = c;
    sb->Data = NULL;
    /* An unmapped source MDL inside the copy. */
    CHECK(NdisCopyFromNetBufferToNetBuffer(&dst, 0, 12, &src, 0, &copied) == WKN6_STATUS_RESOURCES && copied == 8);
    freeMdl(sa);
    freeMdl(sb);
    freeMdl(dc);
    freeMdl(dd);
}

/* Record 0119, section 4.3: NdisGetDataBuffer, contiguous in the current
 * MDL (aligned or not), across MDLs into the caller's storage, and refused. */
static void testGetDataBuffer(void)
{
    WKN6_U8 a[10], b[7], storage[16];
    FAKE_MDL *ma, *mb;
    WKN6_NET_BUFFER nb;
    WKN6_U8 *p;
    WKN6_U32 i, misalign;
    for (i = 0; i < sizeof(a); ++i) a[i] = (WKN6_U8)(i + 1);
    for (i = 0; i < sizeof(b); ++i) b[i] = (WKN6_U8)(i + 11);
    ma = allocateMdl(a, sizeof(a));
    mb = allocateMdl(b, sizeof(b));
    linkMdl(ma, mb);
    memset(&nb, 0, sizeof(nb));
    nb.CurrentMdl = ma;
    nb.CurrentMdlOffset = 2;             /* data: a[2..9], b[0..6]: 15 bytes */
    nb.DataLength = 15;
    /* In the current MDL, no alignment asked: a pointer into it. */
    CHECK(NdisGetDataBuffer(&nb, 8, NULL, 1, 0) == &a[2]);
    CHECK(NdisGetDataBuffer(&nb, 4, storage, 0, 0) == &a[2]);
    /* The same bytes where the address misses the alignment: copied. */
    misalign = ((WKN6_U32)(ULONG_PTR)&a[2] & 7) == 1 ? 2 : 1;
    memset(storage, 0, sizeof(storage));
    CHECK(NdisGetDataBuffer(&nb, 4, storage, 8, misalign) == storage);
    CHECK(storage[0] == 3 && storage[3] == 6 && storage[4] == 0);
    CHECK(NdisGetDataBuffer(&nb, 4, NULL, 8, misalign) == NULL);
    CHECK(NdisGetDataBuffer(&nb, 4, NULL, 8, (WKN6_U32)(ULONG_PTR)&a[2] & 7) == &a[2]);
    /* Across the two MDLs: copied, or NULL with no storage. */
    memset(storage, 0, sizeof(storage));
    p = NdisGetDataBuffer(&nb, 12, storage, 1, 0);
    CHECK(p == storage && storage[0] == 3 && storage[7] == 10 && storage[8] == 11 && storage[11] == 14);
    CHECK(storage[12] == 0);
    CHECK(NdisGetDataBuffer(&nb, 12, NULL, 1, 0) == NULL);
    CHECK(NdisGetDataBuffer(&nb, 15, storage, 1, 0) == storage && storage[14] == 17);
    /* More than the data, none, or no buffer: NULL. */
    CHECK(NdisGetDataBuffer(&nb, 16, storage, 1, 0) == NULL);
    CHECK(NdisGetDataBuffer(&nb, 0, storage, 1, 0) == NULL);
    CHECK(NdisGetDataBuffer(NULL, 1, storage, 1, 0) == NULL);
    /* An unmapped MDL that must be read. */
    mb->Data = NULL;
    CHECK(NdisGetDataBuffer(&nb, 8, NULL, 1, 0) == &a[2]);
    CHECK(NdisGetDataBuffer(&nb, 12, storage, 1, 0) == NULL);
    ma->Data = NULL;
    CHECK(NdisGetDataBuffer(&nb, 2, storage, 1, 0) == NULL);
    ma->Data = a;
    mb->Data = b;
    freeMdl(ma);
    freeMdl(mb);
}

static VOID rewriteMdl(PMDL mdl)
{
    mdl->MdlFlags = 0;
    mdl->Size = (CSHORT)sizeof(*mdl);
    mdl->ByteCount = 608;
}

static VOID testMdlOwnership(void)
{
    WKN6_U8 data[8192];
    unsigned refused = unknownMdls;
    PMDL mdl = NdisAllocateMdl(NULL, data, sizeof(data));
    CHECK(mdl && mdlCount == 1);
    rewriteMdl(mdl);
    /* Keep the fake backing storage available for a second free attempt. */
    holdFreedMdl = mdl;
    NdisFreeMdl(mdl);
    CHECK(!mdlCount && freedMdlFlags == (FAKE_MDL_FLAGS | MDL_SOURCE_IS_NONPAGED_POOL));
    CHECK(mdl->ByteCount == sizeof(data) && mdl->Size == FAKE_MDL_SIZE);
    NdisFreeMdl(mdl);
    CHECK(!mdlCount && unknownMdls == refused + 1);
    holdFreedMdl = NULL;
    free(mdl);
}

static VOID testMdlAddressReuse(void)
{
    WKN6_U8 data[64];
    PMDL source = NdisAllocateMdl(NULL, data, sizeof(data));
    PMDL old = NdisAllocateMdl(NULL, data, 32);
    PMDL target;
    unsigned refused = unknownMdls;

    CHECK(source && old);
    holdFreedMdl = old;
    freeMdl(old);
    reuseMdl = (FAKE_MDL *)old;
    target = partialMdl(source, 1, 16);
    CHECK(target == old);
    rewriteMdl(target);
    NdisFreeMdl(target);
    CHECK(mdlCount == 1 && freedMdlFlags == (FAKE_MDL_FLAGS | MDL_PARTIAL));
    NdisFreeMdl(target);
    CHECK(mdlCount == 1 && unknownMdls == refused + 1);
    holdFreedMdl = NULL;
    free(target);

    target = partialMdl(source, 1, 16);
    CHECK(target);
    target->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED;
    NdisFreeMdl(target);
    CHECK(freedMdlFlags == (FAKE_MDL_FLAGS | MDL_PARTIAL |
        MDL_MAPPED_TO_SYSTEM_VA | MDL_PARTIAL_HAS_BEEN_MAPPED));
    NdisFreeMdl(source);
    CHECK(!mdlCount);
}

static VOID testMdlTableOverflow(void)
{
    PMDL mdls[WK6_MDL_RECORDS + 1];
    PMDL replacement, reused;
    WKN6_U8 data;
    unsigned i, refused = unknownMdls;

    for (i = 0; i < ARRAY_SIZE(mdls); ++i) {
        mdls[i] = NdisAllocateMdl(NULL, &data, sizeof(data));
        CHECK(mdls[i]);
    }
    CHECK(mdlTable.Overflowed);
    holdFreedMdl = mdls[0];
    rewriteMdl(mdls[0]);
    NdisFreeMdl(mdls[0]);
    NdisFreeMdl(mdls[0]);
    CHECK(mdlCount == WK6_MDL_RECORDS && unknownMdls == refused + 1);

    replacement = NdisAllocateMdl(NULL, &data, sizeof(data));
    CHECK(replacement);
    reuseMdl = (FAKE_MDL *)mdls[0];
    reused = NdisAllocateMdl(NULL, &data, sizeof(data));
    CHECK(reused == mdls[0]);
    holdFreedMdl = NULL;
    NdisFreeMdl(reused);
    NdisFreeMdl(replacement);
    for (i = 1; i < ARRAY_SIZE(mdls); ++i) NdisFreeMdl(mdls[i]);
    CHECK(!mdlCount && unknownMdls == refused + 1);
}

/* Record 0119, easy-names amendment: the miniport-callable names over the layer's
 * own state, here without the hardware code (one processor). */
static VOID testEasyNames(void)
{
    static WKN6_U8 data[6000];
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS p = {0};
    WK6_TIMER_CHARACTERISTICS t = {0};
    WKN6_NET_BUFFER_LIST *list;
    WKN6_NET_BUFFER *nb, *second;
    PVOID pool, mdl, tail, timer, memory;
    KAFFINITY mask = 0;
    LARGE_INTEGER due;
    ULONG number = 0x12345678;
    SIZE_T size = 0;
    UCHAR rss[64], info60[sizeof(PVOID) == 8 ? 1640 : 856];
    WKN6_U32 buffer[64];

    init();
    CHECK(NdisActiveGroupCount() == 1 && NdisMaxGroupCount() == 1);
    CHECK(NdisGroupMaxProcessorCount(0) == 1 && !NdisGroupMaxProcessorCount(1));
    CHECK(NdisGroupActiveProcessorCount(0) == 1 && !NdisGroupActiveProcessorCount(1));
    CHECK(NdisGroupActiveProcessorMask(0) == 1 && !NdisGroupActiveProcessorMask(1));
    CHECK(NdisSystemActiveProcessorCount(&mask) == 1 && mask == 1 && NdisSystemActiveProcessorCount(NULL) == 1);
    CHECK(NdisCurrentGroupAndProcessor() == 0 && NdisCurrentProcessorIndex() == 0);
    CHECK(NdisProcessorNumberToIndex(0) == 0);
    CHECK(NdisProcessorNumberToIndex(WK6_PROCESSOR_NUMBER(0, 1)) == 0xffffffffUL);
    CHECK(NdisProcessorNumberToIndex(WK6_PROCESSOR_NUMBER(1, 0)) == 0xffffffffUL);
    CHECK(NdisProcessorIndexToNumber(0, &number) == 0 && number == 0);
    CHECK(NdisProcessorIndexToNumber(1, &number) == (NTSTATUS)WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisProcessorIndexToNumber(0, NULL) == (NTSTATUS)WKN6_STATUS_INVALID_PARAMETER);
    /* NDIS_SYSTEM_PROCESSOR_INFO: 40 bytes to RssProcessors on x86 (48 on
     * x64), then 32 (64) entries of 16 bytes. */
    CHECK(sizeof(info60) == (sizeof(PVOID) == 8 ? 48 + 64 * 16 + 568 : 40 + 32 * 16 + 304));
    memset(info60, 0xcc, sizeof(info60));
    memset(rss, 0xcc, sizeof(rss));
    *(UCHAR **)(info60 + (sizeof(PVOID) == 8 ? 40 : 36)) = rss;
    CHECK(NdisGetProcessorInformation(NULL) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisGetProcessorInformation(info60) == WKN6_STATUS_SUCCESS);
    {
        const WKN6_U32 *f = (const WKN6_U32 *)(void *)info60;
        size_t entries = sizeof(PVOID) == 8 ? 48 : 40;
        const WKN6_U32 *e = (const WKN6_U32 *)(void *)(info60 + entries);
        CHECK(info60[0] == 0x80 && info60[1] == 1);
        CHECK(*(USHORT *)(void *)(info60 + 2) == entries + (sizeof(PVOID) * 8) * 16);
        CHECK(!f[1] && !f[2] && f[3] == 1 && f[4] == 1 && f[5] == 1 && f[6] == 1);
        CHECK(!f[7] && f[8] == 1);
        CHECK(*(UCHAR **)(void *)(info60 + entries - sizeof(PVOID)) == rss && rss[0] == 0 && rss[1] == 0xcc);
        CHECK(!e[0] && !e[1] && !e[2] && !e[3] && !e[4]);
        CHECK(info60[entries + (sizeof(PVOID) * 8) * 16] == 0xcc);
    }
    CHECK(NdisGetRssProcessorInformation(NULL, NULL, NULL) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisGetRssProcessorInformation(NULL, NULL, &size) == WKN6_STATUS_BUFFER_TOO_SHORT && size == 40);
    size = 39;
    CHECK(NdisGetRssProcessorInformation(NULL, buffer, &size) == WKN6_STATUS_BUFFER_TOO_SHORT && size == 40);
    memset(buffer, 0xcc, sizeof(buffer));
    CHECK(NdisGetRssProcessorInformation(&adapter, buffer, &size) == WKN6_STATUS_SUCCESS && size == 40);
    CHECK(buffer[0] == 0x00200180 && !buffer[1] && !buffer[2] && buffer[3] == 1 && !buffer[4]);
    CHECK(buffer[5] == 32 && buffer[6] == 1 && buffer[7] == 8 && !buffer[8] && !buffer[9]);
    CHECK(buffer[10] == 0xccccccccUL);
    CHECK(NdisGetHypervisorInfo(NULL) == WKN6_STATUS_INVALID_PARAMETER);
    memset(buffer, 0xcc, sizeof(buffer));
    CHECK(NdisGetHypervisorInfo(buffer) == WKN6_STATUS_SUCCESS);
    CHECK(buffer[0] == 0x000c0180 && !buffer[1] && !buffer[2] && buffer[3] == 0xccccccccUL);
    CHECK(!Wk6SetPeriodicKernelTimer(&number, 10));

    /* The tagged free of the priority allocation goes back to the provider. */
    memory = NdisAllocateMemoryWithTagPriority(&adapter, 40, 0x1234, 32);
    CHECK(memory && allocations == 1);
    NdisFreeMemoryWithTagPriority(&adapter, memory, 0x1234);
    NdisFreeMemoryWithTagPriority(&adapter, NULL, 0x1234);
    CHECK(!allocations);

    /* The coalescable form is the timer object's own set. */
    t.Header = header(0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    t.TimerFunction = timerCallback;
    t.FunctionContext = &configuration;
    CHECK(NdisAllocateTimerObject(&adapter, &t, &timer) == WKN6_STATUS_SUCCESS);
    interruptTime = 300;
    due.QuadPart = -10001;
    CHECK(!NdisSetCoalescableTimerObject(timer, due, 0, NULL, 50) && fakeTimer->Delay == 2);
    CHECK(NdisSetCoalescableTimerObject(timer, due, 0, NULL, 50) && fakeTimer->Pending);
    CHECK(NdisCancelTimerObject(timer));
    NdisFreeTimerObject(timer);
    if (finalizeItem) runFinalizer();
    CHECK(!fakeTimer && !adapter.Refs);

    /* The getters and the list forms of the data-start moves. */
    mdl = NdisAllocateMdl(NULL, data, 5000);
    tail = NdisAllocateMdl(NULL, data + 5000, 1000);
    CHECK(mdl && tail);
    linkMdl(mdl, tail);
    p.Header = header(WKN6_OBJECT_DEFAULT, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    p.AllocateNetBuffer = 1;
    p.PoolTag = 0x4e45;
    pool = NdisAllocateNetBufferListPool(&adapter, &p);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 4090, 1500);
    CHECK(list && NdisGetPoolFromNetBufferList(list) == pool && !NdisGetPoolFromNetBufferList(NULL));
    nb = list->FirstNetBuffer;
    CHECK(NdisGetPoolFromNetBuffer(nb) == pool && !NdisGetPoolFromNetBuffer(NULL));
    CHECK(NdisGetNetBufferListProtocolId(list) == 0);
    /* 4090 to 5590: page 0 (6 bytes) and page 1 of the first MDL, page 0 of the tail. */
    CHECK(NdisQueryNetBufferPhysicalCount(nb) == 3 && !NdisQueryNetBufferPhysicalCount(NULL));
    nb->DataLength = 6;
    CHECK(NdisQueryNetBufferPhysicalCount(nb) == 1);
    nb->DataLength = 7;
    CHECK(NdisQueryNetBufferPhysicalCount(nb) == 2);
    nb->DataLength = 1500;
    /* The current MDL found again from the chain and the data offset. */
    nb->CurrentMdl = tail;
    nb->CurrentMdlOffset = 0;
    NdisAdjustNetBufferCurrentMdl(nb);
    CHECK(nb->CurrentMdl == mdl && nb->CurrentMdlOffset == 4090);
    NdisAdvanceNetBufferListDataStart(list, 910, FALSE, NULL);
    CHECK(nb->DataOffset == 5000 && nb->DataLength == 590);
    NdisAdjustNetBufferCurrentMdl(nb);
    CHECK(nb->CurrentMdl == tail && nb->CurrentMdlOffset == 0);
    CHECK(NdisQueryNetBufferPhysicalCount(nb) == 1);
    nb->DataOffset = 6000;
    nb->DataLength = 0;
    NdisAdjustNetBufferCurrentMdl(nb);
    CHECK(nb->CurrentMdl == tail && nb->CurrentMdlOffset == 1000);
    nb->DataOffset = 5000;
    nb->DataLength = 590;
    NdisAdjustNetBufferCurrentMdl(nb);
    CHECK(NdisRetreatNetBufferListDataStart(list, 10, 0, NULL, NULL) == WKN6_STATUS_SUCCESS);
    CHECK(nb->DataOffset == 4990 && nb->DataLength == 600 && nb->CurrentMdl == mdl);
    /* Two NET_BUFFERs: the second refuses, the first is moved back. */
    second = NdisAllocateNetBuffer(NULL, NULL, 0, 0);
    CHECK(!second);
    {
        WK6_NB_POOL_PARAMETERS b = {0};
        PVOID nbPool;
        b.Header = header(WKN6_OBJECT_DEFAULT, sizeof(b));
        nbPool = NdisAllocateNetBufferPool(&adapter, &b);
        second = NdisAllocateNetBuffer(nbPool, mdl, 0, 100);
        CHECK(second && !second->DataOffset);
        nb->Next = second;
        CHECK(NdisRetreatNetBufferListDataStart(list, 4, 0, NULL, NULL) == WKN6_STATUS_SUCCESS);
        CHECK(nb->DataOffset == 4986 && second->MdlChain != mdl && second->DataLength == 104);
        NdisAdvanceNetBufferListDataStart(list, 4, TRUE, NULL);
        CHECK(nb->DataOffset == 4990 && second->MdlChain == mdl && second->DataLength == 100);
        failAllocation = 1;
        CHECK(NdisRetreatNetBufferListDataStart(list, 4, 0, NULL, NULL) == WKN6_STATUS_RESOURCES);
        CHECK(nb->DataOffset == 4990 && nb->DataLength == 600);
        CHECK(second->MdlChain == mdl && !second->DataOffset && second->DataLength == 100);
        CHECK(NdisRetreatNetBufferListDataStart(NULL, 4, 0, NULL, NULL) == WKN6_STATUS_INVALID_DATA);
        NdisAdvanceNetBufferListDataStart(NULL, 4, TRUE, NULL);
        nb->Next = NULL;
        NdisFreeNetBuffer(second);
        NdisFreeNetBufferPool(nbPool);
    }
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    NdisFreeMdl(tail);
    NdisFreeMdl(mdl);
    clean();
}

static VOID testListContexts(void)
{
    const WKN6_U16 unit = sizeof(PVOID);
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS p = {0};
    WKN6_NET_BUFFER_LIST *list, *recycled;
    WKN6_NET_BUFFER_LIST_CONTEXT *inlineCtx, *head, *top;
    unsigned live;
    PVOID pool;

    init();
    level = DISPATCH_LEVEL;
    p.Header = header(WKN6_OBJECT_DEFAULT, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    p.ContextSize = WKN6_ALLOCATION_ALIGNMENT * 2;
    p.AllocateNetBuffer = 1;
    pool = NdisAllocateNetBufferListPool(NULL, &p);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, WKN6_ALLOCATION_ALIGNMENT, NULL, 0, 0);
    CHECK(list && list->FirstNetBuffer && list->Context);
    CHECK(sizeof(*inlineCtx) == WKN6_ALLOCATION_ALIGNMENT);
    inlineCtx = list->Context;
    live = allocations;
    CHECK(NdisAllocateNetBufferListContext(list, 0, 1, 0) == WKN6_STATUS_SUCCESS);
    CHECK(NdisAllocateNetBufferListContext(list, unit, 1, 0) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisAllocateNetBufferListContext(list, 1, unit, 0) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisAllocateNetBufferListContext(list, unit, (WKN6_U16)(0x10000U - unit), 0) ==
        WKN6_STATUS_INVALID_PARAMETER);
    CHECK(list->Context == inlineCtx && inlineCtx->Offset == WKN6_ALLOCATION_ALIGNMENT &&
        allocations == live);
    CHECK(NdisAllocateNetBufferListContext(list, unit, 0, 0) == WKN6_STATUS_SUCCESS);
    CHECK(list->Context == inlineCtx && inlineCtx->Offset == unit);
    failAllocation = 1;
    CHECK(NdisAllocateNetBufferListContext(list, 2 * unit, unit, 7) == WKN6_STATUS_RESOURCES);
    CHECK(list->Context == inlineCtx && inlineCtx->Offset == unit && allocations == live);
    CHECK(NdisAllocateNetBufferListContext(list, 2 * unit, unit, 7) == WKN6_STATUS_SUCCESS);
    head = list->Context;
    CHECK(lastAllocationTag == 7 && head->Next == inlineCtx && head->Size == 3 * unit &&
        head->Offset == unit && ((ULONG_PTR)(head + 1) % WKN6_ALLOCATION_ALIGNMENT) == 0);
    ((UCHAR *)(head + 1))[head->Offset] = 0x43;
    CHECK(NdisAllocateNetBufferListContext(list, 3 * unit, unit, 8) == WKN6_STATUS_SUCCESS);
    top = list->Context;
    CHECK(top->Next == head && top->Size == 4 * unit && top->Offset == unit);
    NdisFreeNetBufferListContext(list, p.ContextSize + 5 * unit);
    CHECK(list->Context == top && top->Next == head && head->Next == inlineCtx &&
        top->Offset == unit && head->Offset == unit && inlineCtx->Offset == unit);
    NdisFreeNetBufferListContext(list, 4 * unit);
    CHECK(list->Context == head && head->Offset == 2 * unit && allocations == live + 1);
    NdisFreeNetBufferListContext(list, p.ContextSize);
    CHECK(list->Context == inlineCtx && inlineCtx->Offset == inlineCtx->Size && allocations == live);
    CHECK(NdisAllocateNetBufferListContext(list, p.ContextSize + unit, 0, 0) == WKN6_STATUS_SUCCESS);
    NdisFreeNetBufferList(list);
    recycled = NdisAllocateNetBufferAndNetBufferList(pool, 0, WKN6_ALLOCATION_ALIGNMENT, NULL, 0, 0);
    CHECK(recycled == list && recycled->Context == inlineCtx && !inlineCtx->Next &&
        inlineCtx->Size == p.ContextSize && inlineCtx->Offset == WKN6_ALLOCATION_ALIGNMENT &&
        allocations == live);
    NdisFreeNetBufferList(recycled);
    NdisFreeNetBufferListPool(pool);
    clean();
}

static VOID testPrivateBuffer(void)
{
    WK6_NB_POOL_PARAMETERS p = {0};
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS lp = {0};
    WKN6_NET_BUFFER *nb, *recycled;
    FAKE_MDL *mdl;
    PVOID pool, wrong;
    UCHAR *data;
    unsigned freedBefore;

    init();
    level = DISPATCH_LEVEL;
    p.Header = header(WKN6_OBJECT_DEFAULT, sizeof(p));
    wrong = NdisAllocateNetBufferPool(NULL, &p);
    CHECK(wrong && !NdisAllocateNetBufferMdlAndData(wrong));
    NdisFreeNetBufferPool(wrong);
    lp.Header = header(WKN6_OBJECT_DEFAULT, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    lp.AllocateNetBuffer = 1;
    lp.DataSize = 64;
    wrong = NdisAllocateNetBufferListPool(NULL, &lp);
    CHECK(wrong && !NdisAllocateNetBufferMdlAndData(wrong));
    NdisFreeNetBufferListPool(wrong);

    p.DataSize = 64;
    pool = NdisAllocateNetBufferPool(NULL, &p);
    CHECK(pool && !NdisAllocateNetBuffer(pool, NULL, 0, 0));
    failAllocation = 1;
    CHECK(!NdisAllocateNetBufferMdlAndData(pool) && allocations == 1);
    nb = NdisAllocateNetBufferMdlAndData(pool);
    CHECK(nb && nb->MdlChain && nb->MdlChain == nb->CurrentMdl && !nb->DataLength &&
        nb->DataOffset == 64 && nb->CurrentMdlOffset == 64);
    mdl = nb->MdlChain;
    data = (UCHAR *)mdl->Data;
    CHECK(mdl->Count == 64 && mdl->Kind == 1);
    CHECK(NdisRetreatNetBufferDataStart(nb, 64, 0, NULL) == WKN6_STATUS_SUCCESS &&
        nb->DataLength == 64 && !nb->DataOffset && !nb->CurrentMdlOffset &&
        nb->CurrentMdl == mdl);
    memset(data, 0x54, 64);
    freedBefore = mdlCount;
    NdisFreeNetBuffer(nb);
    CHECK(freedBefore == 1 && !mdlCount && allocations == 2);
    recycled = NdisAllocateNetBufferMdlAndData(pool);
    CHECK(recycled == nb && mdlCount == 1 && recycled->CurrentMdl == recycled->MdlChain &&
        ((FAKE_MDL *)recycled->MdlChain)->Data == data && data[63] == 0x54 &&
        recycled->CurrentMdlOffset == 64 && !recycled->DataLength);
    NdisFreeNetBuffer(recycled);
    poolToCloseOnMdl = pool;
    failMdl = 1;
    CHECK(!NdisAllocateNetBufferMdlAndData(pool) && !poolToCloseOnMdl &&
        !allocations && !mdlCount);
    CHECK(!NdisAllocateNetBufferMdlAndData(pool));
    clean();
}

static VOID testListInfo(void)
{
    WKN6_NET_BUFFER_LIST source = {0}, dest = {0};
    const unsigned sendMask = 0x187fU;
    const unsigned receiveMask = 0x21bdfU;
    unsigned i;

    init();
    level = DISPATCH_LEVEL;
    for (i = 0; i < WKN6_INFO_COUNT; ++i)
        source.NetBufferListInfo[i] = (PVOID)(ULONG_PTR)(0x1000 + i);
    source.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0xABCD;
    CHECK(NdisGetNetBufferListProtocolId(&source) == 13 && !NdisGetNetBufferListProtocolId(NULL));
    for (i = 0; i < WKN6_INFO_COUNT; ++i)
        dest.NetBufferListInfo[i] = (PVOID)(ULONG_PTR)0x55AA;
    ((UCHAR *)&dest.NetBufferListInfo[7])[sizeof(PVOID) - 1] = 0x99;
    NdisCopySendNetBufferListInfo(&dest, &source);
    for (i = 0; i < WKN6_INFO_COUNT; ++i) {
        if (i == 7) {
            CHECK(((ULONG_PTR)dest.NetBufferListInfo[i] & 0xffffU) == 0x55ad);
            CHECK(((UCHAR *)&dest.NetBufferListInfo[i])[sizeof(PVOID) - 1] == 0x99);
        } else if (sendMask & (1UL << i))
            CHECK(dest.NetBufferListInfo[i] == source.NetBufferListInfo[i]);
        else
            CHECK(dest.NetBufferListInfo[i] == (PVOID)(ULONG_PTR)0x55AA);
    }
    for (i = 0; i < WKN6_INFO_COUNT; ++i)
        dest.NetBufferListInfo[i] = (PVOID)(ULONG_PTR)0x55AA;
    NdisCopyReceiveNetBufferListInfo(&dest, &source);
    for (i = 0; i < WKN6_INFO_COUNT; ++i)
        CHECK(dest.NetBufferListInfo[i] == ((receiveMask & (1UL << i)) ?
            source.NetBufferListInfo[i] : (PVOID)(ULONG_PTR)0x55AA));
    CHECK(!NdisGetPacketFromNetBufferList(NULL, &dest));
    clean();
}

static VOID testObjects(void)
{
    const WKN6_U32 types[] = { WKN6_REQUEST_QUERY, WKN6_REQUEST_QUERY_STATS,
        WKN6_REQUEST_SET, WKN6_REQUEST_METHOD };
    UCHAR bytes[17] = {0};
    WKN6_OID_REQUEST source, *clone;
    WKN6_OBJECT_HEADER shortHeader = { WKN6_OBJECT_OID_REQUEST, 2, WKN6_SIZE_OID_REQUEST_2 - 1 };
    WK6_GENERIC_OBJECT *object;
    DRIVER_OBJECT driverObject = {0};
    unsigned i, j;

    init();
    level = DISPATCH_LEVEL;
    memset(&source, 0xa5, sizeof(source));
    source.Header = header(WKN6_OBJECT_OID_REQUEST, WKN6_SIZE_OID_REQUEST_1);
    source.RequestType = 0xffffU;
    clone = &source;
    CHECK(NdisAllocateCloneOidRequest(&driver, (PVOID)1, 9, &clone) ==
        WKN6_STATUS_INVALID_PARAMETER && !clone);
    CHECK(NdisAllocateCloneOidRequest(&adapter, (PVOID)&shortHeader, 9, &clone) ==
        WKN6_STATUS_INVALID_PARAMETER && !clone);
    CHECK(NdisAllocateCloneOidRequest(&adapter, (PVOID)1, 9, NULL) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisAllocateCloneOidRequest(&adapter, &source, 9, &clone) ==
        WKN6_STATUS_INVALID_PARAMETER && !clone);
    source.Header.Type = 0;
    CHECK(NdisAllocateCloneOidRequest(&adapter, &source, 9, &clone) ==
        WKN6_STATUS_INVALID_PARAMETER && !clone);
    NdisFreeCloneOidRequest(&adapter, &source);
    CHECK(!allocations && !adapter.Refs);
    source.Header.Type = WKN6_OBJECT_OID_REQUEST;
    source.Header.Revision = 2;
    source.Header.Size = WKN6_SIZE_OID_REQUEST_2;
    source.RequestId = &driver;
    source.RequestHandle = &adapter;
    source.RequestType = WKN6_REQUEST_QUERY;
    failAllocation = 1;
    CHECK(NdisAllocateCloneOidRequest(&adapter, &source, 9, &clone) == WKN6_STATUS_RESOURCES &&
        !clone && !adapter.Refs);
    for (i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        size_t memberSize;
        source.RequestType = types[i];
        switch (types[i]) {
        case WKN6_REQUEST_SET:
            source.Data.Set.InformationBuffer = bytes;
            memberSize = WKN6_THROUGH(WKN6_OID_SET, BytesNeeded);
            break;
        case WKN6_REQUEST_METHOD:
            source.Data.Method.InformationBuffer = bytes;
            memberSize = WKN6_THROUGH(WKN6_OID_METHOD, BytesNeeded);
            break;
        default:
            source.Data.Query.InformationBuffer = bytes;
            memberSize = WKN6_THROUGH(WKN6_OID_QUERY, BytesNeeded);
            break;
        }
        CHECK(NdisAllocateCloneOidRequest(&adapter, &source, 9, &clone) == WKN6_STATUS_SUCCESS &&
            clone && clone != &source && lastAllocationTag == 9 && !adapter.Refs);
        CHECK(clone->Header.Type == WKN6_OBJECT_OID_REQUEST && clone->Header.Revision == 1 &&
            clone->Header.Size == WKN6_SIZE_OID_REQUEST_1 && clone->RequestType == source.RequestType &&
            clone->PortNumber == source.PortNumber && clone->Timeout == source.Timeout &&
            clone->RequestId == source.RequestId && clone->RequestHandle == source.RequestHandle &&
            clone->SupportedRevision == source.SupportedRevision);
        /* Compare active data fields, allowing the ABI's padding between Oid and InformationBuffer. */
        CHECK(clone->Data.Query.Oid == source.Data.Query.Oid &&
            !memcmp((UCHAR *)&clone->Data + offsetof(WKN6_OID_QUERY, InformationBuffer),
                (UCHAR *)&source.Data + offsetof(WKN6_OID_QUERY, InformationBuffer),
                memberSize - offsetof(WKN6_OID_QUERY, InformationBuffer)));
        for (j = clone->Header.Size; j > offsetof(WKN6_OID_REQUEST, NdisReserved);) {
            --j;
            if (j != offsetof(WKN6_OID_REQUEST, SupportedRevision)) CHECK(!((UCHAR *)clone)[j]);
        }
        CHECK(!clone->Flags && !clone->VPortId && !clone->SwitchId);
        NdisFreeCloneOidRequest(&driver, clone);
        CHECK(allocations == 1);
        adapter.Signature = 0;
        NdisFreeCloneOidRequest(&adapter, clone);
        CHECK(!allocations && !adapter.Refs);
        adapter.Signature = WK6_ADAPTER_SIGNATURE;
    }
    CHECK(sizeof(*object) == (sizeof(PVOID) == 8 ? 32 : 16));
    CHECK(!NdisAllocateGenericObject(&driverObject, 10, 0xffffU));
    failAllocation = 1;
    CHECK(!NdisAllocateGenericObject(&driverObject, 10, sizeof(bytes)));
    object = NdisAllocateGenericObject(&driverObject, 10, sizeof(bytes));
    CHECK(object && lastAllocationTag == 10 && object->Header.Type == 1 &&
        object->Header.Revision == 1 && object->Header.Size == sizeof(*object) + sizeof(bytes) &&
        !object->Caller && !object->CallersCaller && object->DriverObject == &driverObject);
    memset(object + 1, 0x45, sizeof(bytes));
    NdisFreeGenericObject(object);
    CHECK(!allocations);
}

static void checkDerivedFields(const WKN6_NET_BUFFER_LIST *list, PVOID handle, PVOID interface)
{
    unsigned i;
    CHECK(list->SourceHandle == handle && !list->ParentNetBufferList && !list->ChildRefCount);
    CHECK(!list->Next && !list->NblFlags && !list->Flags);
    for (i = 0; i < WKN6_INFO_COUNT; ++i)
        CHECK(list->NetBufferListInfo[i] == (i == WKN6_INFO_ORIGINAL_INTERFACE ? interface : NULL));
}

static void checkDerivedBytes(WKN6_NET_BUFFER *nb, const char *expected, unsigned length)
{
    FAKE_MDL *mdl;
    unsigned offset, span;
    CHECK(nb && nb->DataLength == length);
    mdl = nb->CurrentMdl;
    offset = nb->CurrentMdlOffset;
    while (length) {
        CHECK(mdl && mdl->Count >= offset);
        span = mdl->Count - offset;
        if (span > length) span = length;
        CHECK(!memcmp(mdl->Data + offset, expected, span));
        length -= span;
        expected += span;
        mdl = mdl->Next;
        offset = 0;
    }
}

static VOID testDerivedLists(void)
{
    WKN6_U8 a[] = "abcd", b[] = "efghi";
    FAKE_MDL second = FAKE_MDL_INIT(NULL, b, sizeof(b) - 1);
    FAKE_MDL first = FAKE_MDL_INIT(&second, a, sizeof(a) - 1);
    WKN6_NET_BUFFER_LIST source = {0}, parent = {0}, *result;
    WKN6_NET_BUFFER one = {0}, two = {0}, *nb, *next;
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS listParameters = {0};
    WK6_NB_POOL_PARAMETERS bufferParameters = {0};
    PVOID listPool, bufferPool, interface = (PVOID)(ULONG_PTR)7;
    unsigned mode, attempt;

    init();
    one.Next = &two;
    one.MdlChain = one.CurrentMdl = &first;
    one.DataOffset = one.CurrentMdlOffset = 2;
    one.DataLength = 6;
    two.MdlChain = two.CurrentMdl = &second;
    two.DataOffset = two.CurrentMdlOffset = 1;
    two.DataLength = 3;
    source.FirstNetBuffer = &one;
    source.ParentNetBufferList = &parent;
    source.ChildRefCount = 3;
    source.SourceHandle = &adapter;
    source.NetBufferListInfo[WKN6_INFO_ORIGINAL_INTERFACE] = interface;
    source.NetBufferListInfo[WKN6_INFO_CANCEL_ID] = &two;
    source.NetBufferListInfo[WKN6_INFO_CHECKSUM] = &one;
    source.NetBufferListInfo[WKN6_INFO_LARGE_SEND] = &parent;
    source.NetBufferListInfo[6] = &first;

    for (mode = 0; mode < 2; ++mode) {
        WKN6_U32 flags = mode ? WK6_CLONE_USE_ORIGINAL_MDLS : 0;
        result = NdisAllocateCloneNetBufferList(&source, NULL, NULL, flags);
        CHECK(result && !NdisGetPoolFromNetBufferList(result));
        checkDerivedFields(result, &adapter, interface);
        nb = result->FirstNetBuffer;
        next = nb->Next;
        CHECK(next && !next->Next && !NdisGetPoolFromNetBuffer(nb));
        CHECK(nb->DataOffset == (mode ? 2U : 0) && nb->CurrentMdlOffset == nb->DataOffset);
        CHECK((nb->MdlChain == &first) == (mode != 0));
        CHECK((next->MdlChain == &second) == (mode != 0));
        CHECK(mdlCount == (mode ? 0U : 3U));
        checkDerivedBytes(nb, "cdefgh", 6);
        checkDerivedBytes(next, "fgh", 3);
        b[1] = 'F';
        checkDerivedBytes(next, "Fgh", 3);
        b[1] = 'f';
        result->ParentNetBufferList = &source;
        result->NetBufferListInfo[6] = &second;
        CHECK(!NdisRetreatNetBufferDataStart(nb, 5, 1, NULL));
        NdisAdvanceNetBufferDataStart(nb, 2, TRUE, NULL);
        CHECK(!NdisRetreatNetBufferDataStart(next, 3, 0, NULL));
        NdisAdvanceNetBufferDataStart(next, 3, TRUE, NULL);
        NdisFreeCloneNetBufferList(result, flags);
        CHECK(!allocations && !mdlCount && source.ChildRefCount == 3 &&
              source.ParentNetBufferList == &parent && source.NetBufferListInfo[6] == &first);
        CHECK(first.Next == &second && !second.Next && one.Next == &two);
    }

    result = NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 1, 3, 2, 4, 0);
    CHECK(result);
    checkDerivedFields(result, NULL, interface);
    nb = result->FirstNetBuffer;
    CHECK(nb && nb->DataOffset == 4);
    checkDerivedBytes(nb, "\0\0def", 5);
    checkDerivedBytes(nb->Next, "\0\0gh", 4);
    next = ((WKN6_NET_BUFFER *)nb->Next)->Next;
    checkDerivedBytes(next, "\0\0gh", 4);
    CHECK(!next->Next);
    result->ParentNetBufferList = &source;
    NdisAdvanceNetBufferListDataStart(result, 2, TRUE, NULL);
    checkDerivedBytes(nb, "def", 3);
    NdisFreeFragmentNetBufferList(result, 2, 0);
    CHECK(!allocations && !mdlCount && source.ChildRefCount == 3);

    listParameters.Header = header(WKN6_OBJECT_DEFAULT, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    listParameters.AllocateNetBuffer = 1;
    listParameters.ContextSize = 1;
    listPool = NdisAllocateNetBufferListPool(&adapter, &listParameters);
    CHECK(listPool);
    result = NdisAllocateReassembledNetBufferList(&source, listPool, 2, 1, 3, 0);
    CHECK(result && result->Context && NdisGetPoolFromNetBufferList(result) == listPool);
    checkDerivedFields(result, NULL, interface);
    nb = result->FirstNetBuffer;
    CHECK(nb && !nb->Next && NdisGetPoolFromNetBuffer(nb) == listPool && nb->DataOffset == 3);
    checkDerivedBytes(nb, "\0efghh", 6);
    CHECK(!NdisRetreatNetBufferDataStart(nb, 7, 1, NULL));
    result->ParentNetBufferList = &source;
    NdisFreeNetBufferListPool(listPool);
    CHECK(!NdisAllocateReassembledNetBufferList(&source, listPool, 0, 0, 0, 0));
    NdisFreeReassembledNetBufferList(result, 1, 0);
    CHECK(!allocations && !mdlCount && source.ChildRefCount == 3);

    bufferParameters.Header = header(WKN6_OBJECT_DEFAULT, sizeof(bufferParameters));
    bufferParameters.DataSize = 8;
    bufferPool = NdisAllocateNetBufferPool(&adapter, &bufferParameters);
    listPool = NdisAllocateNetBufferListPool(&adapter, &listParameters);
    result = NdisAllocateCloneNetBufferList(&source, listPool, bufferPool, 0);
    CHECK(result && bufferPool && listPool && NdisGetPoolFromNetBufferList(result) == listPool);
    nb = result->FirstNetBuffer;
    CHECK(NdisGetPoolFromNetBuffer(nb) == bufferPool && NdisGetPoolFromNetBuffer(nb->Next) == bufferPool);
    NdisFreeNetBufferListPool(listPool);
    NdisFreeNetBufferPool(bufferPool);
    CHECK(!NdisAllocateFragmentNetBufferList(&source, NULL, bufferPool, 0, 2, 0, 0, 0));
    NdisFreeCloneNetBufferList(result, 0);
    CHECK(!allocations && !mdlCount);

    CHECK(!NdisAllocateCloneNetBufferList(&source, NULL, NULL, 1));
    CHECK(!NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 0, 0, 0, 0, 0));
    CHECK(!NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 0, 1, 0xffffffffU, 1, 0));
    CHECK(!NdisAllocateReassembledNetBufferList(&source, NULL, 0, 1, 0xffffffffU, 0));
    CHECK(!NdisAllocateReassembledNetBufferList(&source, NULL, 0, 0, 0, 1));
    /* All inputs are exhausted even at the exact longest-buffer length. */
    CHECK(!NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 6, 2, 1, 3, 0));
    CHECK(!NdisAllocateReassembledNetBufferList(&source, NULL, 6, 1, 3, 0));
    CHECK(!NdisAllocateReassembledNetBufferList(&source, NULL, 10, 0, 3, 0));
    CHECK(!allocations && !mdlCount);

    source.NetBufferListInfo[WKN6_INFO_WFP] = &source;
    result = NdisAllocateReassembledNetBufferList(&source, NULL, 2, 1, 3, 0);
    CHECK(result);
    checkDerivedFields(result, NULL, NULL);
    nb = result->FirstNetBuffer;
    CHECK(nb && !nb->Next && nb->DataOffset == 3);
    checkDerivedBytes(nb, "\0efghh", 6);
    NdisFreeReassembledNetBufferList(result, 1, 0);

    for (attempt = 1; attempt <= 32; ++attempt) {
        failAllocation = attempt;
        result = NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 1, 3, 2, 4, 0);
        if (result) {
            failAllocation = 0;
            NdisFreeFragmentNetBufferList(result, 2, 0);
            break;
        }
        CHECK(!failAllocation && !allocations && !mdlCount && source.ChildRefCount == 3);
    }
    CHECK(attempt > 1 && attempt <= 32 && !allocations && !mdlCount);
    for (attempt = 1; attempt <= 3; ++attempt) {
        failMdl = attempt;
        CHECK(!NdisAllocateCloneNetBufferList(&source, NULL, NULL, 0));
        CHECK(!failMdl && !allocations && !mdlCount && source.ChildRefCount == 3);
        failMdl = attempt;
        CHECK(!NdisAllocateReassembledNetBufferList(&source, NULL, 0, 2, 4, 0));
        CHECK(!failMdl && !allocations && !mdlCount && source.ChildRefCount == 3);
    }
    two.Next = &one;
    CHECK(!NdisAllocateCloneNetBufferList(&source, NULL, NULL, 0));
    two.Next = NULL;
    second.Next = &first;
    CHECK(!NdisAllocateCloneNetBufferList(&source, NULL, NULL, WK6_CLONE_USE_ORIGINAL_MDLS));
    second.Next = NULL;
    checkDerivedBytes(&one, "cdefgh", 6);
    checkDerivedBytes(&two, "fgh", 3);
    clean();
}

static VOID testDerivedPacketPaths(void)
{
    const WKN6_U8 a[] = "abcd", b[] = "efghi";
    FAKE_MDL second = FAKE_MDL_INIT(NULL, b, sizeof(b) - 1);
    FAKE_MDL first = FAKE_MDL_INIT(&second, a, sizeof(a) - 1);
    WKN6_NET_BUFFER_LIST source = {0}, *list, *clone;
    WKN6_NET_BUFFER nb = {0}, *assembled;
    FAKE_MDL *prefix;
    WKN_PACKET tx = {0}, *packets[] = {&tx};
    FAKE_PACKET *packet;

    init();
    source.FirstNetBuffer = &nb;
    nb.MdlChain = nb.CurrentMdl = &first;
    nb.DataOffset = nb.CurrentMdlOffset = 2;
    nb.DataLength = 6;
    list = NdisAllocateFragmentNetBufferList(&source, NULL, NULL, 1, 3, 0, 4, 0);
    CHECK(list);
    list->SourceHandle = &adapter;
    NdisMIndicateReceiveNetBufferLists(&adapter, list, 0, 1, 0);
    CHECK(receiveCount == 2 && !returned && adapter.State.Receives == 1);
    packet = (FAKE_PACKET *)pendingPackets[0];
    CHECK(packet->Mdl->Kind == 1 && packet->Length == 3 && !memcmp(packet->Mdl->Data, "def", 3));
    packet = (FAKE_PACKET *)pendingPackets[1];
    CHECK(packet->Mdl->Kind == 2 && packet->Length == 2 && !memcmp(packet->Mdl->Data, "gh", 2));
    Wk6ReturnPacket(&adapter, pendingPackets[1]);
    CHECK(!returned);
    Wk6ReturnPacket(&adapter, pendingPackets[0]);
    CHECK(returned == 1 && returnHead == list && !adapter.State.Receives);
    level = DISPATCH_LEVEL;
    NdisMIndicateReceiveNetBufferLists(&adapter, list, 0, 1,
        WKN6_RECEIVE_RESOURCES | WKN6_RECEIVE_DISPATCH_LEVEL);
    CHECK(receiveCount == 4 && returned == 1 && !adapter.State.Receives &&
          receiveStatus == WKN6_STATUS_RESOURCES);
    CHECK(receivedByte[2] == 'd' && receivedByte[3] == 'g');
    NdisFreeFragmentNetBufferList(list, 0, 0);

    list = NdisAllocateReassembledNetBufferList(&source, NULL, 1, 1, 3, 0);
    CHECK(list);
    list->SourceHandle = &adapter;
    assembled = list->FirstNetBuffer;
    prefix = assembled->MdlChain;
    CHECK(assembled->DataOffset == 3 && prefix->Count == 4);
    ((WKN6_U8 *)prefix->Data)[3] = 'x';
    checkDerivedBytes(assembled, "xdefgh", 6);
    NdisMIndicateReceiveNetBufferLists(&adapter, list, 0, 1,
        WKN6_RECEIVE_RESOURCES | WKN6_RECEIVE_DISPATCH_LEVEL);
    CHECK(receiveCount == 5 && receivedByte[4] == 'x' && returned == 1 &&
          !adapter.State.Receives && receiveStatus == WKN6_STATUS_RESOURCES);
    NdisFreeReassembledNetBufferList(list, 1, 0);

    level = PASSIVE_LEVEL;
    tx.Private.Head = &first;
    Wk6SendPackets(&adapter, packets, 1);
    CHECK(sendHead && adapter.State.Sends == 1);
    clone = NdisAllocateCloneNetBufferList(sendHead, NULL, NULL, WK6_CLONE_USE_ORIGINAL_MDLS);
    CHECK(clone);
    clone->ParentNetBufferList = sendHead;
    NdisMSendNetBufferListsComplete(&adapter, clone, 0);
    CHECK(!completed && adapter.State.Sends == 1);
    NdisFreeCloneNetBufferList(clone, WK6_CLONE_USE_ORIGINAL_MDLS);
    NdisMSendNetBufferListsComplete(&adapter, sendHead, 0);
    CHECK(completed == 1 && !adapter.State.Sends);
    clean();
}

int main(void)
{
    WK6_KERNEL invalid = kernel;
    invalid.PartialMdl = NULL;
    CHECK(!Wk6BindNbl(&invalid) && Wk6BindNbl(&kernel));
    testSend();
    testSendFrameLimit();
    testShortListPool();
    testBuffers();
    testReceive();
    testRestartReceiveOrder();
#ifdef WKN6_NATIVE_WIFI
    testWifi();
#endif
    testProviders();
    testAsync();
    testCancelRace();
    testAsyncRundown();
    testRefusals();
    testCopyBetweenBuffers();
    testGetDataBuffer();
    testMdlOwnership();
    testMdlAddressReuse();
    testMdlTableOverflow();
    testEasyNames();
    testListContexts();
    testPrivateBuffer();
    testListInfo();
    testObjects();
    testDerivedLists();
    testDerivedPacketPaths();
    printf("wkn6nbl: %u checks passed\n", checks);
    return 0;
}
#endif
