/* NDIS 6.20 handler and ABI tests over a fake kernel and lower NDIS 5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../ndis/wkn6core.h"
#ifdef WKN6_NATIVE_WIFI
#include "../ndis/wkn6wglue.h"
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
#include "../ndis/wkn6sys.h"
#endif

#ifdef WK6_LAYOUT_X86
#define ABI(x86, x64) (x86)
#else
#define ABI(x86, x64) (x64)
#endif
#define ASSERT_NAME_(line) wk6_assert_##line
#define ASSERT_NAME(line) ASSERT_NAME_(line)
#define ASSERT(expr) typedef char ASSERT_NAME(__LINE__)[(expr) ? 1 : -1]
#define AT(type, field, x86, x64) ASSERT(offsetof(type, field) == ABI(x86, x64))
#define THROUGH(type, field, x86, x64) ASSERT(WKN6_THROUGH(type, field) == ABI(x86, x64))

/* WDK 7.1 ndis.h at default packing; revision Size excludes end padding. */
ASSERT(sizeof(PVOID) == ABI(4, 8));
ASSERT(offsetof(WKN_CHARS, CancelSendPacketsHandler) == ABI(96, 184));
AT(WK6_INIT_PARAMETERS, Flags, 4, 4);
AT(WK6_INIT_PARAMETERS, AllocatedResources, 8, 8);
AT(WK6_INIT_PARAMETERS, IMDeviceInstanceContext, 12, 16);
AT(WK6_INIT_PARAMETERS, MiniportAddDeviceContext, 16, 24);
AT(WK6_INIT_PARAMETERS, IfIndex, 20, 32);
AT(WK6_INIT_PARAMETERS, NetLuid, 24, 40);
AT(WK6_INIT_PARAMETERS, DefaultPortAuthStates, 32, 48);
AT(WK6_INIT_PARAMETERS, PciDeviceCustomProperties, 36, 56);
THROUGH(WK6_INIT_PARAMETERS, PciDeviceCustomProperties, 40, 64);
AT(WK6_PAUSE_PARAMETERS, PauseReason, 8, 8);
THROUGH(WK6_PAUSE_PARAMETERS, PauseReason, 12, 12);
AT(WK6_RESTART_PARAMETERS, RestartAttributes, 4, 8);
THROUGH(WK6_RESTART_PARAMETERS, Flags, 12, 20);
AT(WK6_DEVICE_PNP_EVENT, DevicePnPEvent, 8, 8);
AT(WK6_DEVICE_PNP_EVENT, InformationBuffer, 12, 16);
AT(WK6_DEVICE_PNP_EVENT, InformationBufferLength, 16, 24);
THROUGH(WK6_DEVICE_PNP_EVENT, NdisReserved, 28, 44);
AT(WK6_PNP_OPTIONS, AddDevice, 4, 8);
AT(WK6_PNP_OPTIONS, RemoveDevice, 8, 16);
AT(WK6_PNP_OPTIONS, FilterResourceRequirements, 12, 24);
AT(WK6_PNP_OPTIONS, StartDevice, 16, 32);
THROUGH(WK6_PNP_OPTIONS, Flags, 24, 44);
THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags, 12, 20);
AT(WK6_DRIVER, Signature, 0, 0);
AT(WK6_ADAPTER, Signature, 0, 0);
AT(WKN6_NET_PNP_EVENT_NOTIFICATION, NetPnPEvent, 8, 8);
AT(WKN6_NET_PNP_EVENT_NOTIFICATION, Flags, 84, 160);
AT(WKN6_NET_PNP_EVENT, Buffer, 4, 8);
AT(WKN6_NET_PNP_EVENT, BufferLength, 8, 16);
AT(WKN6_PORT, PortNumber, 20, 36);
#ifdef WKN6_NATIVE_WIFI
/* WDK 8.1 ndis.h and windot11.h, the fields the face reads (record 0115). */
AT(WK6_NATIVE_WIFI_ATTRIBUTES, OpModeCapability, 4, 4);
AT(WK6_NATIVE_WIFI_ATTRIBUTES, NumSupportedPhys, 20, 20);
AT(WK6_NATIVE_WIFI_ATTRIBUTES, ExtSTAAttributes, 28, 32);
AT(WK6_EXTSTA_ATTRIBUTES, uPMKIDCacheSize, 36, 36);
AT(WK6_EXTSTA_ATTRIBUTES, uNumSupportedCountryOrRegionStrings, 48, 48);
AT(WK6_EXTSTA_ATTRIBUTES, uInfraNumSupportedUcastAlgoPairs, 56, 64);
AT(WK6_EXTSTA_ATTRIBUTES, pInfraSupportedUcastAlgoPairs, 60, 72);
#endif

#ifndef WK6_LAYOUT_X86
#include <assert.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#ifdef WKN6_TRACE
#include "../ndis/wkn6sys.h"
#endif
#include "wifi_fixture.h"

static char fixtureSsid1[8];

#define VENDOR_OID 0xff010203U
#define BAD_MEDIA 0xc0010019U
#define CHECK(expr) do { __sync_fetch_and_add(&checks, 1); assert(expr); } while (0)

static unsigned checks, allocations, failAllocation, failAllocations, oidIrqlViolations;
#ifdef WKN6_TRACE
static int captureTrace;
static char traceLog[2048];
static size_t traceLength;
static ULONG traceTick = 1234;

ULONG WkN6SysTraceTickMs(void)
{
    return traceTick;
}

void WkN6SysTrace(const char *message)
{
    size_t length;
    if (!captureTrace) return;
    length = strlen(message);
    CHECK(length < sizeof traceLog - traceLength);
    memcpy(traceLog + traceLength, message, length + 1);
    traceLength += length;
}

void WkN6SysTraceValue(const char *label, ULONG value)
{
    char hex[9];
    if (!captureTrace) return;
    snprintf(hex, sizeof hex, "%08lx", value & 0xFFFFFFFFul);
    WkN6SysTrace(label);
    WkN6SysTrace(hex);
}
#endif

#ifdef WKN6_NATIVE_WIFI
static WK6_ADAPTER *refreshOnFailure;   /* an allocation refused marks the BSS list for a refresh */
static WKN6_U64 upTime;                 /* the face's clock, milliseconds */
/* The face's bring-up under a scripted clock: while boundedGuard is set
 * every wait must be bounded and one of the boundedWaits scripted ones (an
 * unbounded or an extra wait fails its CHECK rather than blocking for ever). */
static int boundedGuard, boundedComplete;   /* Complete: the last scripted wait completes the held request first */
static unsigned boundedWaits, boundedWaitCount;
static WKN6_U64 boundedWaitAsked[4];    /* each wait's limit, milliseconds */
static WKN6_U64 boundedAdvance[4];      /* the time each takes; 0: the whole of its limit */
static VOID boundedWaitComplete(void);
WK6_LIBRARY VOID WK6_API NdisGetSystemUpTimeEx(PLARGE_INTEGER uptime)
{
    uptime->QuadPart = (LONGLONG)upTime;
}
#endif
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t condition = PTHREAD_COND_INITIALIZER;
static __thread unsigned allocationCalls;
static __thread KIRQL level;
static __thread int locked;
typedef struct EVENT_WAITER {
    struct EVENT_WAITER *Next;
    PKEVENT Event;
    int Released;
} EVENT_WAITER;
static EVENT_WAITER *eventWaiters;
static __thread unsigned notifyWait;
static __thread WK6_ADAPTER *haltUnlock;
static VOID publish(unsigned);
static VOID await(unsigned);

static PKSPIN_LOCK initializedSpin;
static volatile int lockInitDone;
static VOID *bindThread(PVOID ops);

#ifdef WKN6_TRACE
LONG InterlockedIncrement(volatile LONG *target)
{
    return __atomic_add_fetch(target, 1, __ATOMIC_SEQ_CST);
}
#endif

LONG InterlockedExchange(volatile LONG *target, LONG value)
{
    return __atomic_exchange_n(target, value, __ATOMIC_SEQ_CST);
}

VOID KeInitializeSpinLock(PKSPIN_LOCK spin)
{
    static const struct timespec pause = { 0, 20000000L };
    assert(!initializedSpin);
    initializedSpin = spin;
    *spin = 0;
    nanosleep(&pause, NULL); /* widen the window a second first bind would use */
    lockInitDone = 1;
}

VOID KeAcquireSpinLock(KSPIN_LOCK *spin, PKIRQL irql)
{
    assert(spin == initializedSpin && !locked);
    assert(!pthread_mutex_lock(&mutex));
    *irql = level;
    level = DISPATCH_LEVEL;
    locked = 1;
}

VOID KeReleaseSpinLock(KSPIN_LOCK *spin, KIRQL irql)
{
    int haltEntered = haltUnlock && haltUnlock->Halting;
    (void)spin;
    assert(locked);
    level = irql;
    locked = 0;
    assert(!pthread_mutex_unlock(&mutex));
    if (haltEntered) {
        haltUnlock = NULL;
        publish(1);
        await(3);
    }
}

static PWORK_QUEUE_ITEM queuedWork;

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    assert(!locked && type == DelayedWorkQueue && !queuedWork);
    queuedWork = item;
}

/* A completion from the image hands the next queued request to the worker. */
static void runImageDrain(void)
{
    PWORK_QUEUE_ITEM work = queuedWork;
    KIRQL old = level;
    if (!work) return;
    queuedWork = NULL;
    level = PASSIVE_LEVEL;
    work->WorkerRoutine(work->Parameter);
    level = old;
}

KIRQL KeGetCurrentIrql(VOID) { return level; }

VOID KeRaiseIrql(KIRQL to, PKIRQL old)
{
    assert(!locked && to >= level);
    *old = level;
    level = to;
}

VOID KeLowerIrql(KIRQL to)
{
    assert(!locked && to <= level);
    level = to;
}

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signaled)
{
    event->Type = type;
    event->Signaled = signaled;
}

LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    int previous;
    EVENT_WAITER *waiter;
    assert(locked && !wait);
    (void)increment;
    previous = event->Signaled;
    event->Signaled = 1;
    for (waiter = eventWaiters; waiter; waiter = waiter->Next)
        if (waiter->Event == event) waiter->Released = 1;
    assert(!pthread_cond_broadcast(&condition));
    return previous;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PKEVENT event = object;
    EVENT_WAITER waiter, **link;
    (void)reason; (void)mode; (void)alertable; (void)timeout;
    assert(!locked && level == PASSIVE_LEVEL);
#ifdef WKN6_NATIVE_WIFI
    if (boundedGuard) {
        WKN6_U64 asked;
        CHECK(timeout && timeout->QuadPart < 0 && boundedWaits && boundedWaitCount < 4);
        asked = (WKN6_U64)-timeout->QuadPart / 10000;
        boundedWaitAsked[boundedWaitCount] = asked;
        upTime += boundedAdvance[boundedWaitCount] ? boundedAdvance[boundedWaitCount] : asked;
        ++boundedWaitCount;
        if (!--boundedWaits && boundedComplete) {
            /* the image completes its request as the limit ends */
            boundedComplete = 0;
            boundedWaitComplete();
        }
        return STATUS_TIMEOUT;
    }
#endif
    assert(!pthread_mutex_lock(&mutex));
    if (!event->Signaled) {
        /* Clearing a notification event does not recall waiters released by Set. */
        waiter.Event = event;
        waiter.Released = 0;
        waiter.Next = eventWaiters;
        eventWaiters = &waiter;
        if (notifyWait) {
            publish(notifyWait);
            notifyWait = 0;
        }
        while (!waiter.Released) assert(!pthread_cond_wait(&condition, &mutex));
        for (link = &eventWaiters; *link != &waiter; link = &(*link)->Next) ;
        *link = waiter.Next;
    }
    assert(!pthread_mutex_unlock(&mutex));
    return 0;
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, SIZE_T size, ULONG tag)
{
    PVOID block;
    assert(!locked && level <= DISPATCH_LEVEL && pool == NonPagedPool && tag == 0x30366b57UL);
    ++allocationCalls;
    if (failAllocation && !--failAllocation) return NULL;
    if (failAllocations) {
#ifdef WKN6_NATIVE_WIFI
        if (refreshOnFailure && refreshOnFailure->Wifi) refreshOnFailure->Wifi->BssRefresh = 1;
#endif
        return NULL;
    }
    block = malloc(size);
    assert(block);
    ++allocations;
    return block;
}

VOID ExFreePool(PVOID block)
{
    assert(!locked && allocations);
    --allocations;
    free(block);
}

typedef ULONG (*INITIALIZE)(PULONG, unsigned *, unsigned *, unsigned, PVOID, PVOID);
typedef ULONG (*LOWER_OID)(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
typedef ULONG (*RESET)(PBOOLEAN, PVOID);
typedef VOID (*SHUTDOWN)(PVOID);
typedef VOID (*HALT)(PVOID);

static DRIVER_OBJECT object, otherObject;
static DRIVER_EXTENSION extension;
static UNICODE_STRING path;
static int lowerHandle, key, context, addContext, pnpInfo, packet;
static WK6_DRIVER *driver;
static WK6_ADAPTER *adapter;
static WKN_CHARS lower;
static SHUTDOWN shutdown;
static WKN6_OID_REQUEST *request;
static unsigned registrationCount, withdrawCount, haltReason, queryCount, setCount;
static unsigned resetCount, statusCount, statusDone, droppedCount, sent, returned;
static unsigned setting, resetAddressing, pendingPause, vendorMtu = 1500;
static unsigned failRegister, failBind, failOptions, badOptions, withOptions, addFails;
static unsigned wifi, noRegistration, noGeneral, invalidGeneral, failInit, restartMode, surpriseOk, controlsDefaultPort;
static unsigned resetMode, oidMode, lowerStatus, loggedStatus, profileCount, resetDuringQuery;
static int queryAgainOnCompletion;
static WKN6_U32 queuedHardware;
static unsigned queuedWritten, queuedNeeded;
static unsigned lastCompletion, replayCount, packetSettles, removeCount, unloadCount;
static unsigned testStage, laterReplay;
#ifdef WKN6_NATIVE_WIFI
/* The Native 802.11 image's side (wifi 2 to 4): the OIDs it was sent. */
#define WIFI_GENERAL WKN6_STATUS_SUCCESS
#define MEDIA_SPECIFIC 0x40010012U
static WKN6_U32 wifiLog[128], wifiLastLength, wifiIndBytes, wifiFailOid, wifiFailStatus;
static WKN6_U32 wifiResetStatus;                    /* the reset confirm's ndisStatus */
static int wifiUpperInside;                         /* an upper set made inside the next ENUM_BSS_LIST */
static WKN6_U32 wifiPhyOffAt;                       /* the image turns its radio off inside this OID */
static int wifiStatusBeforeAttributes, wifiSkipAttributes;
static unsigned mediaConnectCount;
static WKN6_U32 wifiSpeedAt;                        /* the image reports a link speed inside this OID */
static int wifiWorkInside;                          /* and the worker runs inside it */
static VOID runQueuedWork(void);
static int wifiQueryDuringBringUp, wifiHangDuringBringUp;
static int inImageStatus;                           /* inside the image's NdisMIndicateStatusEx */
static int statusSubmits;                           /* the upper status callback makes a request */
static VOID dot11Status(WKN6_U32 code, PVOID buffer, WKN6_U32 size);
static WKN6_STATUS wifiUpperStatus;
static WKN6_U8 wifiLast[512], wifiIndData[128];
static unsigned wifiLogged, wifiPendNext;
static WKN6_U32 wifiHoldOid;                        /* the image never completes this OID */
static const WKN6_U8 wifiBssid[6] = { 0x02, 0x76, 0x12, 0x00, 0x00, 0x01 };
#else
#define WIFI_GENERAL BAD_MEDIA
#endif
static unsigned imageHangSeconds = 7;
static int pendCancel, overlapStatus, blockQueryComplete;
static VOID linkStatus(WKN6_U32, WKN6_U32, WKN6_U64, int);
static int blockAdd, blockInit, pendReplay;
static WK6_ADAPTER *adding;
static WKN6_STATUS lowerQuery(WKN6_U32, PVOID, unsigned, unsigned *, unsigned *);
static WKN6_STATUS lowerSet(WKN6_U32, PVOID, unsigned, unsigned *, unsigned *);
static char events[512];
static unsigned eventsUsed;
static pthread_mutex_t sync = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t signal = PTHREAD_COND_INITIALIZER;
static unsigned phase;

static VOID callback(char event)
{
    assert(!locked);
    assert(!pthread_mutex_lock(&sync));
    assert(eventsUsed + 1 < sizeof(events));
    events[eventsUsed++] = event;
    events[eventsUsed] = 0;
    assert(!pthread_mutex_unlock(&sync));
}

static VOID publish(unsigned stage)
{
    assert(!pthread_mutex_lock(&sync));
    phase = stage;
    assert(!pthread_cond_broadcast(&signal));
    assert(!pthread_mutex_unlock(&sync));
}

static VOID await(unsigned stage)
{
    assert(!pthread_mutex_lock(&sync));
    while (phase < stage) assert(!pthread_cond_wait(&signal, &sync));
    assert(!pthread_mutex_unlock(&sync));
}

static NTSTATUS originalDispatch(PDEVICE_OBJECT dev, PIRP irp)
{
    (void)dev; (void)irp;
    return 11;
}

static NTSTATUS lowerDispatch(PDEVICE_OBJECT dev, PIRP irp)
{
    return originalDispatch(dev, irp) + 1;
}

static NTSTATUS originalAdd(PDRIVER_OBJECT obj, PDEVICE_OBJECT dev)
{
    (void)obj; (void)dev;
    return 21;
}

static NTSTATUS lowerAdd(PDRIVER_OBJECT obj, PDEVICE_OBJECT dev)
{
    return originalAdd(obj, dev) + 1;
}

static VOID wrapper(PVOID *out, PVOID obj, PVOID registry, PVOID unused)
{
    callback('w');
    CHECK(obj == &object || obj == &otherObject);
    CHECK(registry == &path && !unused);
    ((PDRIVER_OBJECT)obj)->MajorFunction[IRP_MJ_PNP] = lowerDispatch;
    if (((PDRIVER_OBJECT)obj)->DriverExtension)
        ((PDRIVER_OBJECT)obj)->DriverExtension->AddDevice = lowerAdd;
    *out = obj;
}

static ULONG registerMiniport(PVOID handle, WKN_CHARS *chars, unsigned length)
{
    callback('5');
    CHECK(handle == &object || handle == &otherObject);
    CHECK(length == offsetof(WKN_CHARS, CancelSendPacketsHandler));
    CHECK(chars->MajorNdisVersion == 5 && chars->MinorNdisVersion == 0);
    CHECK(chars->InitializeHandler && chars->HaltHandler);
    CHECK(chars->QueryInformationHandler && chars->SetInformationHandler && chars->ResetHandler);
    CHECK(chars->SendPacketsHandler && chars->ReturnPacketHandler);
    CHECK(!chars->PnPEventNotifyHandler && !chars->AdapterShutdownHandler && !chars->CancelSendPacketsHandler);
    memcpy(&lower, chars, length);
    ++registrationCount;
    return failRegister ? WKN6_STATUS_FAILURE : WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS bindDriver(WK6_DRIVER *d, const WK6_DRIVER_ENTRIES *entries)
{
    callback('b');
    CHECK(d->Wrapper == d->Object && d->Object->MajorFunction[IRP_MJ_PNP] == lowerDispatch);
    CHECK(entries->Dispatch[IRP_MJ_PNP] == originalDispatch || d->Object == &otherObject);
    if (d->Object == &object) {
        CHECK(entries->AddDevice == originalAdd);
        CHECK(d->Object->MajorFunction[IRP_MJ_PNP](NULL, NULL) == 12);
        CHECK(extension.AddDevice(&object, NULL) == 22);
    }
    return failBind ? WKN6_STATUS_RESOURCES : WKN6_STATUS_SUCCESS;
}

static VOID withdraw(WK6_DRIVER *d)
{
    callback('x');
    CHECK(d->Signature == WK6_DRIVER_SIGNATURE);
    ++withdrawCount;
    if (d->Registered) {
        d->Object->MajorFunction[IRP_MJ_PNP] = d->Original.Dispatch[IRP_MJ_PNP];
        if (d->Object->DriverExtension)
            d->Object->DriverExtension->AddDevice = d->Original.AddDevice;
    }
}

static int resolve(PVOID handle, PVOID config, WK6_INIT_INFO *info)
{
    callback('d');
    CHECK(handle == &lowerHandle);
    if (config != &key) return 0;
    info->DriverObject = &object;
    info->DeviceKey = &key;
    info->Description = "Test Ethernet";
    info->IfIndex = 9;
    info->NetLuid = 0x1122334455667788ULL;
    return 1;
}

static VOID attributes(PVOID handle, PVOID ctx, unsigned timeout, ULONG flags, int type)
{
    callback('a');
    CHECK(handle == &lowerHandle && ctx == adapter && type == 15);
#ifdef WKN6_NATIVE_WIFI
    CHECK(timeout == (adapter->Wifi && imageHangSeconds > 30 ? 30 : imageHangSeconds));
    /* a Native 802.11 adapter ignores NDIS 5's request timeout (record 0115, 3.4) */
    CHECK(flags == ((surpriseOk ? 0xe0UL : 0x60UL) | (adapter->Wifi ? 0x02UL : 0)));
    if (wifiHangDuringBringUp) {
        BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        wifiHangDuringBringUp = 0;
        CHECK(adapter->Initialized && adapter->Wifi && !adapter->WifiReady);
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        CHECK(!adapter->HangWork && !queuedWork);
    }
#else
    CHECK(timeout == imageHangSeconds);
    CHECK(flags == (surpriseOk ? 0xe0 : 0x60));
#endif
    CHECK(adapter->State.State == WKN6_INITIALIZING);
}

static VOID registerShutdown(PVOID handle, PVOID ctx, PVOID routine)
{
    callback('h');
    CHECK(handle == &lowerHandle && ctx == adapter && routine);
    shutdown = (SHUTDOWN)routine;
}

static VOID deregisterShutdown(PVOID handle)
{
    callback('j');
    CHECK(handle == &lowerHandle && shutdown);
    shutdown = NULL;
}

static VOID indicate(PVOID handle, ULONG status, PVOID data, unsigned bytes)
{
    callback('l');
    CHECK(handle == &lowerHandle);
    if (status == WKN6_STATUS_LINK_SPEED_CHANGE)
        CHECK(data && bytes == sizeof(WKN6_U32) && *(WKN6_U32 *)data == 20000);
#ifdef WKN6_NATIVE_WIFI
    else if (status == MEDIA_SPECIFIC) {
        if (statusSubmits) {
            /* an upper status callback that makes a request at once, as a
             * protocol may: it must not reach the image from the image's stack */
            static WKN6_U32 filter = 0x0B;
            static unsigned upperCount, upperNeeded;
            statusSubmits = 0;
            CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, 4, &upperCount, &upperNeeded) == 0);
        }
        CHECK(bytes <= sizeof(wifiIndData) && (bytes ? data != NULL : data == NULL));
        if (bytes) memcpy(wifiIndData, data, bytes);
        wifiIndBytes = bytes;
    }
#endif
    else CHECK(!data && !bytes);
    if (overlapStatus) {
        CHECK(status == WKN6_STATUS_MEDIA_DISCONNECT);
        overlapStatus = 0;
        publish(1);
        await(2);
    }
#ifdef WKN6_NATIVE_WIFI
    if (status == WKN6_STATUS_MEDIA_CONNECT) ++mediaConnectCount;
#endif
    lowerStatus = (unsigned)status;
    ++statusCount;
}

static VOID statusComplete(PVOID handle)
{
    callback('L');
    CHECK(handle == &lowerHandle && statusCount == statusDone + 1);
    ++statusDone;
}

static VOID queryComplete(PVOID handle, ULONG status)
{
    callback('q');
    CHECK(handle == &lowerHandle);
    ++queryCount;
    lastCompletion = (unsigned)status;
    if (blockQueryComplete) {
        publish(2);
        await(5);
    }
    if (queryAgainOnCompletion) {
        queryAgainOnCompletion = 0;
        CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &queuedHardware, sizeof(queuedHardware),
            &queuedWritten, &queuedNeeded) == WKN6_STATUS_PENDING);
        CHECK(!queuedWork && !queuedWritten && !queuedNeeded);
    }
    if (resetDuringQuery) {
        BOOLEAN addressing;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        CHECK(addressing && adapter->State.ResetPending && resetCount == 1);
        callback('Q');
    }
}

static unsigned lastSetStatus;              /* the last set completion's own status */

static VOID setComplete(PVOID handle, ULONG status)
{
    callback('s');
    CHECK(handle == &lowerHandle);
    ++setCount;
    lastCompletion = lastSetStatus = (unsigned)status;
}

static VOID resetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    callback('t');
    CHECK(handle == &lowerHandle && level == DISPATCH_LEVEL);
    ++resetCount;
    lastCompletion = (unsigned)status;
    resetAddressing = addressing;
}

static unsigned readVersion(void)
{
    unsigned notes;
    assert(!locked);
    return WkN6ReportedLevel(setting != 0, 4, 4, setting, &notes);
}

static VOID logStatus(WKN6_STATUS status)
{
    callback('!');
    ++droppedCount;
    loggedStatus = status;
}

static const WK6_BENEATH ops = {
    .InitializeWrapper = wrapper,
    .RegisterMiniport = registerMiniport,
    .BindDriver = bindDriver,
    .Withdraw = withdraw,
    .ResolveInitialize = resolve,
    .FrameLimit = 1536,
    .SetAttributes = attributes,
    .RegisterShutdown = registerShutdown,
    .DeregisterShutdown = deregisterShutdown,
    .IndicateStatus = indicate,
    .StatusComplete = statusComplete,
    .QueryComplete = queryComplete,
    .SetComplete = setComplete,
    .ResetComplete = resetComplete,
    .ReadVersion = readVersion,
    .LogStatus = logStatus,
    .TxPoolPackets = 8,
    .RxPoolPackets = 12
};

VOID Wk6SendPackets(WK6_ADAPTER *a, WKN_PACKET **packets, unsigned count)
{
    callback('>');
    CHECK(a == adapter && count == 1 && packets[0] == (WKN_PACKET *)&packet);
    ++sent;
}

VOID Wk6ReturnPacket(WK6_ADAPTER *a, WKN_PACKET *p)
{
    callback('<');
    CHECK(a == adapter && p == (WKN_PACKET *)&packet);
    ++returned;
}

VOID Wk6RestartPackets(WK6_ADAPTER *a, int started)
{
    callback('r');
    CHECK(a == adapter && (started ? a->State.State == WKN6_RUNNING :
        (a->State.State == WKN6_PAUSED || a->State.State == WKN6_HALTING)));
}

VOID Wk6SettleSends(WK6_ADAPTER *a, WKN6_STATUS status)
{
    callback('T');
    CHECK(a == adapter && status == WKN6_STATUS_REQUEST_ABORTED);
    ++packetSettles;
}

VOID Wk6HaltPackets(WK6_ADAPTER *a)
{
    callback('f');
    CHECK(a == adapter && a->State.State == WKN6_HALTING);
}

static unsigned timerDrains;
VOID Wk6RundownAdapterAsync(WK6_ADAPTER *a, KIRQL *old)
{
    assert(locked && *old == PASSIVE_LEVEL);
    a->HaltImageClosed = TRUE;
    a->AsyncRundown = TRUE;
}

VOID Wk6DrainDriverTimers(WK6_DRIVER *d)
{
    CHECK(d && d->Closing);
    ++timerDrains;
}

VOID Wk6FreePackets(WK6_ADAPTER *a)
{
    callback('F');
    CHECK(a == adapter || !a->Lower);
    if (a == adapter) adapter = NULL;
}

static WKN6_OBJECT_HEADER makeHeader(unsigned type, unsigned revision, size_t size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = type;
    h.Revision = revision;
    h.Size = size;
    return h;
}

static WKN6_STATUS imageAdd(PVOID handle, PVOID ctx)
{
    WK6_ADD_DEVICE_ATTRIBUTES attrs;
    callback('+');
    CHECK(ctx == &context && handle);
    attrs.Header = makeHeader(WK6_OBJECT_ADD_DEVICE, 1, WKN6_THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags));
    attrs.MiniportAddDeviceContext = &addContext;
    attrs.Flags = 0;
    CHECK(NdisMSetMiniportAttributes(handle, &attrs.Header) == WKN6_STATUS_SUCCESS);
    if (blockAdd) {
        adding = handle;
        publish(1);
        await(2);
    }
    return addFails ? WKN6_STATUS_FAILURE : WKN6_STATUS_SUCCESS;
}

static VOID imageRemove(PVOID ctx)
{
    callback('-');
    CHECK(ctx == &addContext);
    ++removeCount;
}

static WKN6_STATUS imageOptions(PVOID handle, PVOID ctx)
{
    WK6_PNP_OPTIONS options;
    WK6_DRIVER *d;
    callback('o');
    CHECK(handle && ctx == &context);
    d = Wk6ReferenceDriver(handle);
    CHECK(d && d->RegistryPath == &path && !d->Wrapper && d->Signature == WK6_DRIVER_SIGNATURE);
    Wk6ReleaseDriver(d);
    if (withOptions) {
        memset(&options, 0, sizeof(options));
        options.Header = makeHeader(WK6_OBJECT_PNP_OPTIONS, 1, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags));
        options.AddDevice = imageAdd;
        options.RemoveDevice = imageRemove;
        if (badOptions) --options.Header.Size;
        CHECK(NdisSetOptionalHandlers(handle, &options.Header) ==
            (badOptions ? WKN6_STATUS_BAD_CHARACTERISTICS : WKN6_STATUS_SUCCESS));
        memset(&options, 0, sizeof(options));
    }
    return failOptions ? WKN6_STATUS_NOT_SUPPORTED : WKN6_STATUS_SUCCESS;
}

#ifdef WKN6_NATIVE_WIFI
static WKN6_U32 wifiPairs[2][2] = { { 1, 0 }, { 7, 4 } };   /* open/none, RSNA-PSK/CCMP */
static WK6_EXTSTA_ATTRIBUTES wifiExt;
static WK6_NATIVE_WIFI_ATTRIBUTES wifiNative;
static WKN6_U8 wifiPhyAttributes[2 * WK6_PHY_ATTRIBUTES_SIZE];
static unsigned wifiPhyCount, wifiPhysOn;           /* PHYs advertised; bit set: that one's radio on */
static int wifiPhyBadSize;                          /* the second entry's header names another size */

static VOID wifiAttributes(PVOID handle)
{
    memset(&wifiExt, 0, sizeof(wifiExt));
    wifiExt.Header = makeHeader(WKN6_OBJECT_DEFAULT, 2, WKN6_THROUGH(WK6_EXTSTA_ATTRIBUTES, pInfraSupportedUcastAlgoPairs));
    wifiExt.uPMKIDCacheSize = 8;
    wifiExt.uInfraNumSupportedUcastAlgoPairs = 2;
    wifiExt.pInfraSupportedUcastAlgoPairs = (const WKN6_U32 (*)[2])wifiPairs;
    memset(&wifiNative, 0, sizeof(wifiNative));
    wifiNative.Header = makeHeader(WK6_OBJECT_NATIVE_WIFI, 2, WKN6_THROUGH(WK6_NATIVE_WIFI_ATTRIBUTES, ExtSTAAttributes) - 1);
    wifiNative.OpModeCapability = 1;                /* DOT11_OPERATION_MODE_STATION only */
    wifiNative.ExtSTAAttributes = &wifiExt;
    if (wifiPhyCount) {
        unsigned i;
        memset(wifiPhyAttributes, 0, sizeof(wifiPhyAttributes));
        for (i = 0; i < wifiPhyCount; i++) {
            WKN6_U8 *phy = wifiPhyAttributes + i * WK6_PHY_ATTRIBUTES_SIZE;
            phy[0] = WKN6_OBJECT_DEFAULT;
            phy[1] = 1;
            phy[2] = (WKN6_U8)WK6_PHY_ATTRIBUTES_SIZE;
            phy[3] = (WKN6_U8)(WK6_PHY_ATTRIBUTES_SIZE >> 8);
            if (wifiPhyBadSize && i == 1) phy[2]--;
            wifiPhyAttributes[i * WK6_PHY_ATTRIBUTES_SIZE + 8] = 1;     /* bHardwarePhyState */
            wifiPhyAttributes[i * WK6_PHY_ATTRIBUTES_SIZE + 9] = (WKN6_U8)((wifiPhysOn >> i) & 1);
        }
        wifiNative.NumSupportedPhys = wifiPhyCount;
        wifiNative.SupportedPhyAttributes = wifiPhyAttributes;
    }
    CHECK(NdisMSetMiniportAttributes(handle, &wifiNative.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++wifiNative.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &wifiNative.Header) == BAD_MEDIA);
    wifiNative.OpModeCapability |= WK6_OPMODE_EXTSTA;
    --wifiExt.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &wifiNative.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++wifiExt.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &wifiNative.Header) == WKN6_STATUS_SUCCESS);
    CHECK(NdisMSetMiniportAttributes(handle, &wifiNative.Header) == BAD_MEDIA);
    CHECK(adapter->Wifi && adapter->Wifi->PmkidCache == 8 && adapter->Wifi->PairCount == 2 &&
        adapter->Wifi->Pairs[1][0] == 7 && adapter->Wifi->Pairs[1][1] == 4);
}
#endif

static WKN6_STATUS imageInitialize(PVOID handle, PVOID ctx, WK6_INIT_PARAMETERS *p)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES r;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES g;
    WKN6_PM_CAPABILITIES pm = {0};
    WKN6_HARDWARE_ASSIST_ATTRIBUTES assist = {0};
    WKN6_NDK_ATTRIBUTES ndk = {0};
    WKN6_PACKET_DIRECT_ATTRIBUTES pd = {0};
    struct { WKN6_OBJECT_HEADER Header; PVOID Slots[5]; } hidden;
    WKN6_U32 oids[] = { VENDOR_OID, WKN6_OID_GEN_STATISTICS, WKN6_OID_PNP_CAPABILITIES,
        WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_INTERRUPT_MODERATION };
    callback('i');
    CHECK(level == PASSIVE_LEVEL && ctx == &context);
    CHECK(p->Header.Type == WK6_OBJECT_INIT && p->Header.Revision == 1);
    CHECK(p->Header.Size == WKN6_THROUGH(WK6_INIT_PARAMETERS, PciDeviceCustomProperties));
    CHECK(!p->Flags && !p->AllocatedResources && !p->IMDeviceInstanceContext &&
        !p->DefaultPortAuthStates && !p->PciDeviceCustomProperties);
    CHECK(p->MiniportAddDeviceContext == (withOptions && !badOptions ? &addContext : NULL));
    CHECK(p->NetLuid == 0x1122334455667788ULL && p->IfIndex == 9);
    adapter = handle;
    if (blockInit) {
        publish(1);
        await(2);
    }
    CHECK(adapter->Signature == WK6_ADAPTER_SIGNATURE && adapter->State.State == WKN6_INITIALIZING);
    if (failInit) return WKN6_STATUS_FAILURE;

    memset(&g, 0, sizeof(g));
    g.Header = makeHeader(WKN6_OBJECT_ADAPTER_GENERAL, 2, WKN6_SIZE_GENERAL_2);
    g.MediaType = wifi && wifi != 4 ? 16 : WKN6_MEDIUM_802_3;
    g.MtuSize = vendorMtu;
    g.MacAddressLength = WKN6_ETHERNET_ADDRESS;
    g.PermanentMacAddress[0] = 2;
    g.CurrentMacAddress[0] = 4;
    g.MaxXmitLinkSpeed = 100000000;
    g.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    g.LookaheadSize = 128;
    g.MaxMulticastListSize = 8;
    g.MacOptions = 9;
    g.SupportedPacketFilters = 15;
    g.SupportedStatistics = 37;
    g.SupportedOidList = oids;
    g.SupportedOidListLength = sizeof(oids);
#ifdef WKN6_NATIVE_WIFI
    if (wifi == 2 || wifi == 3) {
        g.MtuSize = 2304;                           /* an MPDU size, not reported upward */
        g.SupportedPacketFilters |= 0x00010000U;    /* a management bit, masked */
    }
#endif
    pm.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_PM_1);
    g.PowerManagementCapabilities = g.RecvScaleCapabilities = &packet;
    g.PowerManagementCapabilitiesEx = &pm;
    CHECK(NdisMSetMiniportAttributes(handle, &g.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    if (noRegistration) return WKN6_STATUS_SUCCESS;
    memset(&r, 0, sizeof(r));
    r.Header = makeHeader(WKN6_OBJECT_ADAPTER_REGISTRATION, 1, WKN6_SIZE_REGISTRATION_1);
    r.AttributeFlags = WKN6_NO_HALT_ON_SUSPEND | (surpriseOk ? WKN6_SURPRISE_REMOVE_OK : 0) |
        (controlsDefaultPort ? WKN6_CONTROLS_DEFAULT_PORT : 0);
    r.CheckForHangTimeInSeconds = imageHangSeconds;
    r.InterfaceType = 15;
    r.MiniportAdapterContext = &context;
    CHECK(NdisMSetMiniportAttributes(handle, &r.Header) == WKN6_STATUS_SUCCESS);
    CHECK(NdisMSetMiniportAttributes(handle, &r.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    if (noGeneral) return WKN6_STATUS_SUCCESS;
    if (!wifi) {
        pm.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
        CHECK(NdisMSetMiniportAttributes(handle, &g.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
        pm.Header.Type = WKN6_OBJECT_DEFAULT;
    }
    if (invalidGeneral) --g.SupportedOidListLength;
#ifdef WKN6_NATIVE_WIFI
    if (wifi >= 3) wifiAttributes(handle);         /* before the general attributes */
#endif
    CHECK(NdisMSetMiniportAttributes(handle, &g.Header) ==
        (wifi ? WIFI_GENERAL : invalidGeneral || vendorMtu > 1522 ?
            WKN6_STATUS_BAD_CHARACTERISTICS : WKN6_STATUS_SUCCESS));
#ifdef WKN6_NATIVE_WIFI
    if (wifi == 2) {
        if (wifiStatusBeforeAttributes) {
            linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);
            linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 2000000, 0);
        }
        if (!wifiSkipAttributes) wifiAttributes(handle);
    }
    if (wifi >= 2) {
        CHECK(adapter->Oids.Medium == WKN6_MEDIUM_802_3 && adapter->NativeMedium == (wifi != 4));
        CHECK(wifi == 4 || (adapter->Oids.Mtu == 1500 && adapter->FrameSize == 1514 &&
            adapter->Oids.SupportedFilters == 15));
        return WKN6_STATUS_SUCCESS;
    }
#endif
    if (wifi || invalidGeneral || vendorMtu > 1522) return WKN6_STATUS_SUCCESS;
    CHECK(adapter->General.SupportedOidList != oids && adapter->General.SupportedStatistics == 37);
    memset(oids, 0, sizeof(oids));
    CHECK(adapter->Oids.ImageOids[0] == VENDOR_OID);
    CHECK(!adapter->General.PowerManagementCapabilities && !adapter->General.PowerManagementCapabilitiesEx &&
        !adapter->General.RecvScaleCapabilities);
    hidden.Header = makeHeader(WK6_OBJECT_OFFLOAD, 1, offsetof(WK6_RESTART_PARAMETERS, RestartAttributes)
        + 4 * sizeof(PVOID));
    hidden.Slots[0] = hidden.Slots[1] = hidden.Slots[2] = hidden.Slots[3] = &packet;
    CHECK(NdisMSetMiniportAttributes(handle, &hidden.Header) == WKN6_STATUS_SUCCESS);
    --hidden.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &hidden.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    hidden.Header = makeHeader(WK6_OBJECT_HW_ASSIST, 2, sizeof(hidden));
    hidden.Slots[4] = &packet;
    CHECK(NdisMSetMiniportAttributes(handle, &hidden.Header) == WKN6_STATUS_SUCCESS);
    assist.Header = makeHeader(WK6_OBJECT_HW_ASSIST, 3, WKN6_SIZE_HW_ASSIST_3 + 8);
    CHECK(NdisMSetMiniportAttributes(handle, &assist.Header) == WKN6_STATUS_SUCCESS);
    assist.Header.Revision = 4;
    CHECK(NdisMSetMiniportAttributes(handle, &assist.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    assist.Header.Size = WKN6_SIZE_HW_ASSIST_4;
    CHECK(NdisMSetMiniportAttributes(handle, &assist.Header) == WKN6_STATUS_SUCCESS);
    ++assist.Header.Revision;
    CHECK(NdisMSetMiniportAttributes(handle, &assist.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ndk.Header = makeHeader(WK6_OBJECT_NDK, 1, WKN6_SIZE_NDK_1 - 1);
    CHECK(NdisMSetMiniportAttributes(handle, &ndk.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++ndk.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &ndk.Header) == WKN6_STATUS_SUCCESS);
    ndk.Enabled = TRUE;
    CHECK(NdisMSetMiniportAttributes(handle, &ndk.Header) == WKN6_STATUS_NOT_SUPPORTED);
    --ndk.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &ndk.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    pd.Header = makeHeader(WK6_OBJECT_PACKET_DIRECT, 1, WKN6_SIZE_PACKET_DIRECT_1 - 1);
    CHECK(NdisMSetMiniportAttributes(handle, &pd.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++pd.Header.Size;
    CHECK(NdisMSetMiniportAttributes(handle, &pd.Header) == WKN6_STATUS_NOT_SUPPORTED);
    hidden.Header.Type = WK6_OBJECT_NATIVE_WIFI;
    CHECK(NdisMSetMiniportAttributes(handle, &hidden.Header) == BAD_MEDIA);
    return WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS imagePause(PVOID ctx, WK6_PAUSE_PARAMETERS *p)
{
    callback('p');
    CHECK(ctx == &context && level == PASSIVE_LEVEL && adapter->State.State == WKN6_PAUSING);
    CHECK(p->Header.Type == WKN6_OBJECT_DEFAULT && p->Header.Revision == 1);
    CHECK(p->Header.Size == sizeof(*p) && !p->Flags && p->PauseReason == WKN6_PAUSE_NDIS_INTERNAL);
    if (pendingPause) {
        publish(1);
        return WKN6_STATUS_PENDING;
    }
    return WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS imageRestart(PVOID ctx, WK6_RESTART_PARAMETERS *r)
{
    callback('R');
    CHECK(ctx == &context && level == PASSIVE_LEVEL && adapter->State.State == WKN6_RESTARTING);
    CHECK(r->Header.Type == WKN6_OBJECT_DEFAULT && r->Header.Revision == 1);
    CHECK(r->Header.Size == WKN6_THROUGH(WK6_RESTART_PARAMETERS, Flags) && !r->Flags);
    if (restartMode == 1) return WKN6_STATUS_FAILURE;
    if (restartMode == 4) {
        publish(1);
        await(3);
        return WKN6_STATUS_PENDING;
    }
    if (restartMode == 2 || restartMode == 3) {
        publish(1);
        return WKN6_STATUS_PENDING;
    }
    return WKN6_STATUS_SUCCESS;
}

static VOID imageHalt(PVOID ctx, WKN6_U32 reason)
{
    callback('H');
    CHECK(ctx == &context && level == PASSIVE_LEVEL && adapter->State.State == WKN6_HALTING);
    CHECK(!adapter->TxLists);
    if (restartMode == 4) {
        CHECK(!pthread_mutex_lock(&sync));
        CHECK(phase == 5);
        CHECK(!pthread_mutex_unlock(&sync));
    }
    haltReason = reason;
}

#ifdef WKN6_NATIVE_WIFI
static VOID put32(WKN6_U8 *p, WKN6_U32 v)
{
    p[0] = (WKN6_U8)v;
    p[1] = (WKN6_U8)(v >> 8);
    p[2] = (WKN6_U8)(v >> 16);
    p[3] = (WKN6_U8)(v >> 24);
}

static WKN6_U32 get32(const WKN6_U8 *p)
{
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((WKN6_U32)p[3] << 24);
}

/* One DOT11_BYTE_ARRAY of one DOT11_BSS_ENTRY (x86: the BSSID at 16, the
 * BSS type at 24, uBufferLength at 60, the IEs at 64): the generated network beacon. */
static WKN6_U32 wifiBssList(WKN6_U8 *b)
{
    WKN6_U8 ies[] = { 0, 7, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0x82 };
    memcpy(ies + 2, fixtureSsid1, 7);
    WKN6_U8 *e = b + 12;
    memset(b, 0, 12 + 64 + sizeof(ies));
    b[0] = 0x80;
    b[1] = 1;
    b[2] = 16;
    put32(b + 4, 64 + sizeof(ies));
    put32(b + 8, 64 + sizeof(ies));
    put32(e + 4, 2437000);
    memcpy(e + 16, wifiBssid, 6);
    put32(e + 24, 1);
    put32(e + 28, (WKN6_U32)-40);
    put32(e + 60, sizeof(ies));
    memcpy(e + 64, ies, sizeof(ies));
    return 12 + 64 + sizeof(ies);
}

static WKN6_STATUS wifiOid(WKN6_OID_REQUEST *r)
{
    WKN6_U32 oid = r->RequestType == WKN6_REQUEST_METHOD ? r->Data.Method.Oid : r->Data.Set.Oid;
    WKN6_U8 *buffer;
    CHECK(wifiLogged < 128 && r->RequestType != WKN6_REQUEST_QUERY);
    if (r->RequestType == WKN6_REQUEST_QUERY_STATS) {
        /* the RTL8821CU's answer to OID_GEN_STATISTICS on XP */
        CHECK(r->Data.Query.Oid == WKN6_OID_GEN_STATISTICS);
        return 0xC0010017U;
    }
    wifiLog[wifiLogged++] = oid;
    CHECK(!inImageStatus);                          /* never entered from its own status call */
    if (r->RequestType == WKN6_REQUEST_METHOD) {
        buffer = r->Data.Method.InformationBuffer;
        wifiLastLength = r->Data.Method.InputBufferLength;
        CHECK(wifiLastLength <= sizeof(wifiLast) && r->Data.Method.OutputBufferLength >= wifiLastLength);
        memcpy(wifiLast, buffer, wifiLastLength);
        if (oid == 0x0E010179U) {                   /* ENUM_BSS_LIST, as Windows 7 sends it */
            CHECK(wifiLastLength == 3 && !buffer[0] && !buffer[1] && !buffer[2]);
            CHECK(r->Data.Method.OutputBufferLength == 16384);
            r->Data.Method.BytesWritten = wifiBssList(buffer);
            if (wifiUpperInside) {
                /* an upper request arriving while the face's is inside the
                 * image: the slot is busy, so it waits for the drain */
                static WKN6_U32 filter = 0x0B;
                static unsigned upperCount, upperNeeded;
                wifiUpperInside = 0;
                wifiUpperStatus = lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, 4, &upperCount, &upperNeeded);
            }
        } else {
            CHECK(oid == 0x0D010310U && wifiLastLength == 12 && r->Data.Method.OutputBufferLength >= 12);
            CHECK(get32(buffer) == 3 && buffer[4] == 4 && buffer[10] == 1);    /* the adapter's MAC */
            /* its DOT11_STATUS_INDICATION: DOT11_STATUS_RESET_CONFIRM and the reset's status */
            put32(buffer, 4);
            put32(buffer + 4, wifiResetStatus);
            r->Data.Method.BytesWritten = 8;
        }
    } else {
        CHECK(r->RequestType == WKN6_REQUEST_SET);
        wifiLastLength = r->Data.Set.InformationBufferLength;
        CHECK(wifiLastLength <= sizeof(wifiLast));
        if (wifiLastLength) memcpy(wifiLast, r->Data.Set.InformationBuffer, wifiLastLength);
        r->Data.Set.BytesRead = wifiLastLength;
    }
    if (wifiQueryDuringBringUp && oid == 0x0D010308U) {
        wifiQueryDuringBringUp = 0;
        CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &queuedHardware, sizeof(queuedHardware),
            &queuedWritten, &queuedNeeded) == WKN6_STATUS_PENDING);
        CHECK(!queuedWork && !queuedWritten && !queuedNeeded);
    }
    if (wifiPhyOffAt && oid == wifiPhyOffAt) {
        /* PHY_STATE_CHANGED, PHY 0, hardware on, software off */
        static WKN6_U8 phy[12];
        wifiPhyOffAt = 0;
        memset(phy, 0, sizeof(phy));
        phy[8] = 1;
        dot11Status(0x4003000BU, phy, sizeof(phy));
    }
    if (wifiSpeedAt && oid == wifiSpeedAt) {
        /* memory back by then: the general status is queued whole */
        wifiSpeedAt = 0;
        failAllocations = 0;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 2000000, 0);
        /* Initialize still under way: the statuses wait, and a worker that
         * runs now (on another thread) delivers nothing yet */
        if (wifiWorkInside) {
            CHECK(adapter && !adapter->WifiReady && adapter->StatusHead);
            wifiWorkInside = 2;
            if (queuedWork) runQueuedWork();
            CHECK(adapter->StatusHead);
        }
    }
    if (oid == wifiFailOid) return wifiFailStatus;
    if (oid == 0x0E01019DU) return WKN6_STATUS_NOT_SUPPORTED;   /* SAFE_MODE: best effort */
    if (wifiHoldOid && oid == wifiHoldOid) {
        /* held, once: not completed until the test or the halt's cancel does it */
        wifiHoldOid = 0;
        request = r;
        return WKN6_STATUS_PENDING;
    }
    if (wifiPendNext) {
        wifiPendNext = 0;
        request = r;
        return WKN6_STATUS_PENDING;
    }
    if (oid == 0x0D010310U) {                       /* completed before the call returns */
        NdisMOidRequestComplete(adapter, r, WKN6_STATUS_SUCCESS);
        return WKN6_STATUS_PENDING;
    }
    return WKN6_STATUS_SUCCESS;
}
#endif

static WKN6_STATUS imageOid(PVOID ctx, WKN6_OID_REQUEST *r)
{
    WKN6_U32 *value;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) ++oidIrqlViolations;
    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    callback('O');
    CHECK(ctx == &context && r->Header.Type == WKN6_OBJECT_OID_REQUEST && r->Header.Revision == 1);
    CHECK(r->Header.Size == WKN6_SIZE_OID_REQUEST_1 && r->RequestId == r && !r->PortNumber);
#ifdef WKN6_NATIVE_WIFI
    if (wifi >= 2) return wifiOid(r);
#endif
    if (testStage == 0) {
        const WKN6_U32 expected[] = { WKN6_OID_GEN_CURRENT_PACKET_FILTER,
            WKN6_OID_802_3_MULTICAST_LIST, WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_INTERRUPT_MODERATION };
        CHECK(adapter->State.State == WKN6_PAUSED && r->RequestType == WKN6_REQUEST_SET);
        CHECK(replayCount < 4 && r->Data.Set.Oid == expected[replayCount++]);
        if (replayCount == 1) CHECK(*(WKN6_U32 *)r->Data.Set.InformationBuffer == 0);
        if (replayCount == 2) CHECK(!r->Data.Set.InformationBufferLength);
        if (replayCount == 3) {
            NdisMOidRequestComplete(adapter, r, WKN6_STATUS_SUCCESS);
            return WKN6_STATUS_PENDING;
        }
        return replayCount == 4 ? WKN6_STATUS_NOT_SUPPORTED : WKN6_STATUS_SUCCESS;
    }
    if (pendReplay) {
        CHECK(r->RequestType == WKN6_REQUEST_SET && r->Data.Set.Oid == WKN6_OID_GEN_CURRENT_PACKET_FILTER);
        request = r;
        publish(1);
        return WKN6_STATUS_PENDING;
    }
    if (testStage == 2) {
        static const WKN6_U32 expected[] = { WKN6_OID_GEN_CURRENT_PACKET_FILTER,
            WKN6_OID_802_3_MULTICAST_LIST, WKN6_OID_GEN_CURRENT_LOOKAHEAD };
        CHECK(r->RequestType == WKN6_REQUEST_SET && adapter->State.State == WKN6_RUNNING);
        CHECK(laterReplay < 3 && r->Data.Set.Oid == expected[laterReplay++]);
        if (laterReplay == 1) CHECK(*(WKN6_U32 *)r->Data.Set.InformationBuffer == 3);
        if (laterReplay == 2) CHECK(!r->Data.Set.InformationBufferLength);
        if (laterReplay == 3) CHECK(*(WKN6_U32 *)r->Data.Set.InformationBuffer == 128);
        return WKN6_STATUS_SUCCESS;
    }
    if (r->RequestType == WKN6_REQUEST_SET) {
        CHECK(r->Data.Set.InformationBufferLength == sizeof(WKN6_U32));
        CHECK(r->Data.Set.Oid == WKN6_OID_GEN_CURRENT_PACKET_FILTER);
        r->Data.Set.BytesRead = sizeof(WKN6_U32);
    } else {
        CHECK(r->Data.Query.Oid == VENDOR_OID);
        CHECK(r->Data.Query.InformationBufferLength == sizeof(WKN6_U32));
        value = r->Data.Query.InformationBuffer;
        CHECK((ULONG_PTR)value % sizeof(*value) == 0);
        *value = 0x12345678U;
        r->Data.Query.BytesWritten = sizeof(*value);
    }
    if (oidMode == 2) {
        NdisMOidRequestComplete(adapter, r, WKN6_STATUS_SUCCESS);
        CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &queuedHardware, sizeof(queuedHardware),
            &queuedWritten, &queuedNeeded) == WKN6_STATUS_PENDING);
        CHECK(!queuedWritten && !queuedNeeded);
        return WKN6_STATUS_PENDING;
    }
    if (oidMode == 1) {
        request = r;
        return WKN6_STATUS_PENDING;
    }
    return WKN6_STATUS_SUCCESS;
}

static VOID cancelOid(PVOID ctx, PVOID id)
{
    callback('c');
    CHECK(ctx == &context && id == request);
    if (pendCancel) return;
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_REQUEST_ABORTED);
    request = NULL;
}

static BOOLEAN imageNotHung;               /* the image's own check says all is well */
static unsigned imageHangCalls;
#ifdef WKN6_NATIVE_WIFI
static int resetDuringImageHang;
#endif

static BOOLEAN imageHang(PVOID ctx)
{
    BOOLEAN hung = !imageNotHung;
    callback('?');
    CHECK(ctx == &context && level == PASSIVE_LEVEL);
    ++imageHangCalls;
#ifdef WKN6_NATIVE_WIFI
    if (resetDuringImageHang) {
        BOOLEAN addressing;

        resetDuringImageHang = 0;
        upTime += 40000;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_SUCCESS);
        level = PASSIVE_LEVEL;
        CHECK(!adapter->State.ResetPending);
    }
#endif
    return hung;
}

static WKN6_STATUS imageReset(PVOID ctx, PBOOLEAN addressing)
{
    callback('z');
    CHECK(ctx == &context && level == DISPATCH_LEVEL && adapter->State.State == WKN6_RUNNING);
    if (resetMode == 2) {
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, TRUE);
        return WKN6_STATUS_PENDING;
    }
    *addressing = TRUE;
    return resetMode ? WKN6_STATUS_PENDING : WKN6_STATUS_SUCCESS;
}

static VOID imageEvent(PVOID ctx, WK6_DEVICE_PNP_EVENT *e)
{
    callback(e->DevicePnPEvent == WK6_PNP_POWER_PROFILE ? 'P' : '!');
    CHECK(ctx == &context && e->Header.Type == WKN6_OBJECT_DEFAULT && !e->PortNumber);
    CHECK(e->Header.Size == WKN6_THROUGH(WK6_DEVICE_PNP_EVENT, NdisReserved));
    if (e->DevicePnPEvent == WK6_PNP_POWER_PROFILE) {
        CHECK(e->InformationBufferLength == sizeof(WKN6_U32) && *(WKN6_U32 *)e->InformationBuffer == WK6_POWER_AC);
        ++profileCount;
    } else {
        CHECK(e->DevicePnPEvent == WK6_PNP_SURPRISE && adapter->Surprise);
        if (e->InformationBuffer) CHECK(e->InformationBuffer == &pnpInfo && e->InformationBufferLength == sizeof(pnpInfo));
    }
}

static VOID imageShutdown(PVOID ctx, WKN6_U32 action)
{
    callback('S');
    CHECK(ctx == &context && !action);
}

static VOID imageUnload(PDRIVER_OBJECT obj)
{
    callback('U');
    CHECK(obj == &object);
    ++unloadCount;
    NdisMDeregisterMiniportDriver(driver);
}

static VOID unusedCallback(void)
{
    assert(0);
}

static WKN6_MINIPORT_DRIVER_CHARACTERISTICS characteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    memset(&c, 0, sizeof(c));
    c.Header = makeHeader(WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, 2, WKN6_SIZE_CHARACTERISTICS_2);
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = 20;
    c.MajorDriverVersion = 3;
    c.MinorDriverVersion = 7;
    c.Flags = WKN6_WDM_DRIVER;
    c.SetOptionsHandler = (PVOID)imageOptions;
    c.InitializeHandlerEx = (PVOID)imageInitialize;
    c.HaltHandlerEx = (PVOID)imageHalt;
    c.UnloadHandler = (PVOID)imageUnload;
    c.PauseHandler = (PVOID)imagePause;
    c.RestartHandler = (PVOID)imageRestart;
    c.OidRequestHandler = (PVOID)imageOid;
    c.SendNetBufferListsHandler = (PVOID)unusedCallback;
    c.ReturnNetBufferListsHandler = (PVOID)unusedCallback;
    c.CancelSendHandler = (PVOID)unusedCallback;
    c.CheckForHangHandlerEx = (PVOID)imageHang;
    c.ResetHandlerEx = (PVOID)imageReset;
    c.DevicePnPEventNotifyHandler = (PVOID)imageEvent;
    c.ShutdownHandlerEx = (PVOID)imageShutdown;
    c.CancelOidRequestHandler = (PVOID)cancelOid;
    c.DirectOidRequestHandler = (PVOID)unusedCallback;
    c.CancelDirectOidRequestHandler = (PVOID)unusedCallback;
    return c;
}

static WKN6_STATUS subscribe(PDRIVER_OBJECT obj, WKN6_MINIPORT_DRIVER_CHARACTERISTICS *c)
{
    PVOID result = &pnpInfo;
    WKN6_STATUS status = NdisMRegisterMiniportDriver(obj, &path, &context, c, &result);
    CHECK((status == WKN6_STATUS_SUCCESS) == (result != NULL));
    if (obj == &object && result) driver = result;
    if (obj == &otherObject && result) NdisMDeregisterMiniportDriver(result);
    return status;
}

static VOID *bindThread(PVOID ops)
{
    CHECK(Wk6Bind((const WK6_BENEATH *)ops));
    CHECK(lockInitDone); /* never returns before the lock is ready */
    return NULL;
}

static VOID registrationTests(void)
{
    static const size_t required[] = {
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, InitializeHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, HaltHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, UnloadHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, PauseHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, RestartHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, OidRequestHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, SendNetBufferListsHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, ReturnNetBufferListsHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelSendHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, ResetHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, DevicePnPEventNotifyHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, ShutdownHandlerEx),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelOidRequestHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, DirectOidRequestHandler),
        offsetof(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelDirectOidRequestHandler)
    };
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    WKN6_OBJECT_HEADER options = makeHeader(WK6_OBJECT_PNP_OPTIONS, 1, 4);
    WK6_BENEATH bad = ops;
    size_t i;
    unsigned baseline, withdrawals;

    bad.QueryComplete = NULL;
    {
        pthread_t first, second;
        /* Two concurrent first binds: the lock is initialized once and both wait for it. */
        CHECK(!pthread_create(&first, NULL, bindThread, (PVOID)&ops));
        CHECK(!pthread_create(&second, NULL, bindThread, (PVOID)&ops));
        CHECK(!pthread_join(first, NULL) && !pthread_join(second, NULL));
    }
    CHECK(!Wk6Bind(NULL) && !Wk6Bind(&bad) && Wk6Bind(&ops));
    CHECK(NdisGetVersion() == 0x00060014U);
    setting = WKN6_LEVEL_60;
    CHECK(NdisGetVersion() == 0x00060000U);
    c = characteristics();
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    NdisMDeregisterMiniportDriver(driver);
    setting = WKN6_LEVEL_61;
    CHECK(NdisGetVersion() == 0x00060001U);
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(registrationCount == 2 && withdrawCount == 2 && !allocations);
    registrationCount = withdrawCount = 0;
    setting = WKN6_LEVEL_620;
    CHECK(NdisGetVersion() == 0x00060014U);
    setting = 0x0621;
    CHECK(NdisGetVersion() == 0x00060014U);
    setting = 0;

    CHECK(subscribe(&object, NULL) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(NdisMRegisterMiniportDriver(&object, &path, &context, &c, NULL) == WKN6_STATUS_INVALID_DATA);
    CHECK(subscribe(NULL, &c) == WKN6_STATUS_FAILURE);
    c.Header.Type = WKN6_OBJECT_DEFAULT;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c = characteristics();
    --c.Header.Size;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c = characteristics();
    ++c.Header.Revision;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c = characteristics();
    c.MajorNdisVersion = 5;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_VERSION);
    c = characteristics();
    c.MinorNdisVersion = 21;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_VERSION);
    c.MinorNdisVersion = 2;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_VERSION);
    c = characteristics();
    c.Flags |= WKN6_INTERMEDIATE_DRIVER;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        c = characteristics();
        memset((char *)&c + required[i], 0, sizeof(PVOID));
        CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    }
    c = characteristics();
    c.Header.Revision = 1;
    c.Header.Size = WKN6_SIZE_CHARACTERISTICS_1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 0;
    --c.Header.Size;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(!registrationCount && !withdrawCount && !allocations);
    ++c.Header.Size;
    c.Flags = 0;
    c.SetOptionsHandler = c.CheckForHangHandlerEx = NULL;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
#ifdef WKN6_NATIVE_WIFI
    CHECK(lower.ResetHandler && lower.CheckForHangHandler);     /* the face's clock ticks on it */
#else
    CHECK(lower.ResetHandler && !lower.CheckForHangHandler);
#endif
    CHECK(driver->Chars.MajorDriverVersion == c.MajorDriverVersion && !driver->Chars.DirectOidRequestHandler);
    CHECK(!Wk6Bind(&ops));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(registrationCount == 1);
    c.MinorNdisVersion = 1;
    c.Header.Size += 16;
    CHECK(subscribe(&otherObject, &c) == WKN6_STATUS_SUCCESS);
    CHECK(registrationCount == 2 && withdrawCount == 1);
    CHECK(!Wk6ReferenceDriver(&context) && !Wk6ReferenceAdapter(driver));
    CHECK(NdisSetOptionalHandlers(driver, &options) == WKN6_STATUS_BAD_CHARACTERISTICS);
    Wk6DriverEntryFailed(&object);
    CHECK(withdrawCount == 2 && !Wk6ReferenceDriver(driver) && !allocations);
    CHECK(extension.AddDevice == originalAdd && object.MajorFunction[IRP_MJ_PNP] == originalDispatch);

    c = characteristics();
    baseline = registrationCount;
    withdrawals = withdrawCount;
    failAllocation = 1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_RESOURCES);
    failOptions = 1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_NOT_SUPPORTED);
    failOptions = 0;
    CHECK(registrationCount == baseline && withdrawCount == withdrawals);
    CHECK(!allocations && extension.AddDevice == originalAdd);
    failRegister = 1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_FAILURE);
    failRegister = 0;
    CHECK(registrationCount == baseline + 1 && withdrawCount == withdrawals + 1);
    CHECK(extension.AddDevice == originalAdd && object.MajorFunction[IRP_MJ_PNP] == originalDispatch);
    failBind = 1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_RESOURCES);
    failBind = 0;
    CHECK(registrationCount == baseline + 2 && withdrawCount == withdrawals + 2);
    CHECK(extension.AddDevice == originalAdd && object.MajorFunction[IRP_MJ_PNP] == originalDispatch);
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    c.InitializeHandlerEx = NULL;
    CHECK(driver->Chars.InitializeHandlerEx == (PVOID)imageInitialize);
    Wk6UnloadDriver(&object);
    Wk6UnloadDriver(&object);
    CHECK(unloadCount == 1 && !allocations);
    NdisMDeregisterMiniportDriver(&context);
}

static WKN6_STATUS startWith(PVOID config, int ethernet)
{
    ULONG error;
    unsigned media[] = { 5, WKN6_MEDIUM_802_3 };
    unsigned selected = 45;
    WKN6_STATUS status;
    testStage = replayCount = 0;
    status = (WKN6_STATUS)((INITIALIZE)lower.InitializeHandler)(&error, &selected, media,
        ethernet ? 2 : 1, &lowerHandle, config);
    CHECK(error == WKN6_STATUS_SUCCESS);
    if (status == WKN6_STATUS_SUCCESS) CHECK(selected == 1 && replayCount == 4);
    testStage = 1;
    return status;
}

static VOID start(void)
{
    eventsUsed = 0;
    CHECK(startWith(&key, 1) == WKN6_STATUS_SUCCESS);
    CHECK(strcmp(events, "diahPOOOORr") == 0);
    CHECK(adapter && adapter->State.State == WKN6_RUNNING && adapter->Lower == &lowerHandle);
}

static WKN6_STATUS lowerQuery(WKN6_U32 code, PVOID buffer, unsigned length, unsigned *count, unsigned *needed)
{
    return (WKN6_STATUS)((LOWER_OID)lower.QueryInformationHandler)(adapter, code, buffer, length, count, needed);
}

static WKN6_STATUS lowerSet(WKN6_U32 code, PVOID buffer, unsigned length, unsigned *count, unsigned *needed)
{
    return (WKN6_STATUS)((LOWER_OID)lower.SetInformationHandler)(adapter, code, buffer, length, count, needed);
}

static VOID linkStatus(WKN6_U32 code, WKN6_U32 state, WKN6_U64 speed, int invalid)
{
    WKN6_LINK_STATE link;
    WKN6_STATUS_INDICATION ind;
    memset(&ind, 0, sizeof(ind));
    memset(&link, 0, sizeof(link));
    ind.Header = makeHeader(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
    ind.SourceHandle = adapter;
    ind.StatusCode = code;
    if (code == WKN6_STATUS_LINK_STATE) {
        link.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_LINK_STATE_1);
        link.MediaConnectState = state;
        link.XmitLinkSpeed = speed;
        ind.StatusBuffer = &link;
        ind.StatusBufferSize = WKN6_SIZE_LINK_STATE_1 - (invalid == 1);
    }
    if (invalid == 2) ind.PortNumber = 1;
    if (invalid == 3) ind.DestinationHandle = &packet;
    NdisMIndicateStatusEx(adapter, &ind);
}

static VOID *linkDownThread(PVOID unused)
{
    (void)unused;
    level = DISPATCH_LEVEL;
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
    return NULL;
}

static VOID trafficTests(void)
{
    WKN6_U32 value, list[96], filter = 3;
    WKN6_U16 version;
    unsigned count, bytes, setBytes, setNeeded, before, maxShows = 0;
    BOOLEAN addressing;
    size_t i;
    WKN_PACKET *packets[] = { (WKN_PACKET *)&packet };
    WKN6_OID_REQUEST *late;
    pthread_t linkDown;

    level = DISPATCH_LEVEL;
    ((VOID (*)(PVOID, WKN_PACKET **, unsigned))lower.SendPacketsHandler)(adapter, packets, 1);
    ((VOID (*)(PVOID, WKN_PACKET *))lower.ReturnPacketHandler)(adapter, packets[0]);
    CHECK(sent == 1 && returned == 1);
    {
        BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        PWORK_QUEUE_ITEM work;
        unsigned calls;
        CHECK(!hang(adapter) && queuedWork);
        work = queuedWork;
        calls = allocationCalls;
        CHECK(!hang(adapter) && queuedWork == work);
        CHECK(allocationCalls == calls);
        queuedWork = NULL;
        level = PASSIVE_LEVEL;
        work->WorkerRoutine(work->Parameter);
        level = DISPATCH_LEVEL;
        CHECK(hang(adapter) && !queuedWork);
    }
    shutdown(adapter);
    CHECK(lowerQuery(WKN6_OID_GEN_DRIVER_VERSION, &version, sizeof(version), &count, &bytes) == 0);
    CHECK(version == 0x500 && count == 2 && !bytes);
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value), &count, &bytes) == 0);
    CHECK(value == 1500);
    CHECK(lowerQuery(WKN6_OID_GEN_TRANSMIT_BUFFER_SPACE, &value, sizeof(value), &count, &bytes) == 0);
    CHECK(value == 1514 * 8);
    CHECK(lowerQuery(WKN6_OID_GEN_RECEIVE_BUFFER_SPACE, &value, sizeof(value), &count, &bytes) == 0);
    CHECK(value == 1514 * 12);
    CHECK(lowerQuery(WKN6_OID_GEN_VENDOR_DRIVER_VERSION, &value, sizeof(value), &count, &bytes) == 0);
    CHECK(value == 0x00030007U);
    CHECK(lowerQuery(WKN6_OID_GEN_SUPPORTED_LIST, list, sizeof(list), &count, &bytes) == 0);
    for (i = 0; i < count / sizeof(list[0]); ++i) {
        CHECK(list[i] != WKN6_OID_PNP_CAPABILITIES && list[i] != WKN6_OID_GEN_STATISTICS);
        maxShows += list[i] == VENDOR_OID;
    }
    CHECK(maxShows == 1);
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, 1, &count, &bytes) ==
        WKN6_STATUS_BUFFER_TOO_SHORT && !count && bytes == 4);
    CHECK(lowerQuery(WKN6_OID_PNP_CAPABILITIES, &value, sizeof(value), &count, &bytes) ==
        WKN6_STATUS_NOT_SUPPORTED);
    CHECK(lowerSet(WKN6_OID_PNP_SET_POWER, &value, sizeof(value), &count, &bytes) ==
        WKN6_STATUS_NOT_SUPPORTED);
    CHECK(lowerSet(WKN6_OID_802_3_CURRENT_ADDRESS, &value, sizeof(value), &count, &bytes) ==
        WKN6_STATUS_NOT_SUPPORTED);

    /* An idle adapter's first request at DISPATCH_LEVEL does not enter the
     * image there: it pends, and the passive worker hands it on. */
    {
        unsigned mark = eventsUsed;
        CHECK(level == DISPATCH_LEVEL && !adapter->Active && !adapter->Requests && !queuedWork);
        oidMode = 0;
        value = 5;
        CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
        CHECK(!strchr(events + mark, 'O') && queuedWork && value == 5 && queryCount == 0);
        runImageDrain();
        CHECK(strchr(events + mark, 'O') && queryCount == 1 && value == 0x12345678U && count == 4);
        CHECK(!oidIrqlViolations && !adapter->Active && !queuedWork);
        --queryCount;
    }
    /* A deferring route (98/Me: NDIS.VXD calls Query/Set inside its
     * miniport gate and reports PASSIVE_LEVEL there) returns pending for
     * both vendor and core OIDs. Drive the worker after each lower call. */
    {
        unsigned mark = eventsUsed;
        WK6_BENEATH deferring = ops;
        const WK6_BENEATH *saved = adapter->Driver->Beneath;
        deferring.DeferRequests = 1;
        adapter->Driver->Beneath = &deferring;
        level = PASSIVE_LEVEL;
        CHECK(!adapter->Active && !adapter->Requests && !queuedWork);
        oidMode = 0;
        value = 5;
        CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
        CHECK(!strchr(events + mark, 'O') && queuedWork && value == 5 && queryCount == 0);
        runImageDrain();
        CHECK(strchr(events + mark, 'O') && queryCount == 1 && value == 0x12345678U && count == 4);
        CHECK(!oidIrqlViolations && !adapter->Active && !queuedWork);
        --queryCount;
        value = 0;
        CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value), &count, &bytes) ==
            WKN6_STATUS_PENDING);
        CHECK(queuedWork && value == 0 && queryCount == 0);
        runImageDrain();
        CHECK(queryCount == 1 && value != 0 && count == 4);
        CHECK(!adapter->Active && !queuedWork);
        --queryCount;
        adapter->Driver->Beneath = saved;
    }
    level = PASSIVE_LEVEL;
    value = 3;
    oidMode = 1;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
    CHECK(request && request->Data.Query.InformationBuffer != &value && value == 3);
    late = request;
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &setBytes, &setNeeded) ==
        WKN6_STATUS_PENDING);
    CHECK(request == late && !setBytes && !setNeeded);
    NdisMOidRequestComplete(adapter, (WKN6_OID_REQUEST *)&packet, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 0);
    late->Header.Revision = 0xff;
    late->Header.Size = 0;
    NdisMOidRequestComplete(adapter, late, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 1 && lastCompletion == WKN6_STATUS_SUCCESS && count == 4 && !bytes);
    CHECK(value == 0x12345678U);
    NdisMOidRequestComplete(adapter, late, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 1);
    CHECK(request == late && queuedWork);
    runImageDrain();
    CHECK(request != late && adapter->Values.Filter == 0);
    late = request;
    late->Header.Revision = 0xff;
    late->Header.Size = 0;
    NdisMOidRequestComplete(adapter, late, WKN6_STATUS_SUCCESS);
    CHECK(setCount == 1 && setBytes == 4 && !setNeeded && adapter->Values.Filter == 3);
    NdisMOidRequestComplete(adapter, late, WKN6_STATUS_SUCCESS);
    CHECK(setCount == 1);
    oidMode = 2;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 2 && count == 4 && value == 0x12345678U);
    CHECK(queuedWritten == sizeof(queuedHardware) && !queuedNeeded && queuedHardware == 0);
    --queryCount;
    oidMode = 1;
    value = 7;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
    request->Data.Query.BytesWritten = sizeof(value) + 1;
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 2 && lastCompletion == WKN6_STATUS_INVALID_DATA && !count && value == 7);
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &count, &bytes) ==
        WKN6_STATUS_PENDING);
    request->Data.Set.BytesRead = sizeof(filter) + 1;
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    CHECK(setCount == 2 && lastCompletion == WKN6_STATUS_INVALID_DATA && !count);
    /* Keep the later reset checks relative to their original baseline. */
    --queryCount;
    --setCount;

    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 1);
    CHECK(!statusCount && droppedCount == 1);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 2);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 3);
    CHECK(!statusCount && droppedCount == 3);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 0);
    CHECK(statusCount == 1 && statusDone == 1 && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, sizeof(value), &count, &bytes) == 0 && value == 0);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 2000000, 0);
    CHECK(statusCount == 2 && statusDone == 2 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE);
    CHECK(lowerQuery(WKN6_OID_GEN_LINK_SPEED, &value, sizeof(value), &count, &bytes) == 0 && value == 20000);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_UNKNOWN, 2000000, 0);
    CHECK(statusCount == 2);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
    CHECK(statusCount == 3 && statusDone == 3 && lowerStatus == WKN6_STATUS_MEDIA_DISCONNECT);
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, sizeof(value), &count, &bytes) == 0 && value == 1);
    linkStatus(WKN6_STATUS_RESET_START, 0, 0, 0);
    CHECK(statusCount == 3 && statusDone == 3);
    linkStatus(WKN6_STATUS_RESET_END, 0, 0, 0);
    CHECK(statusCount == 3 && statusDone == 3);
    linkStatus(0xdead0000U, 0, 0, 0);
    CHECK(droppedCount == 4 && loggedStatus == 0xdead0000U && statusCount == 3);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 0);
    CHECK(statusCount == 4 && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
    before = eventsUsed;
    overlapStatus = 1;
    publish(0);
    CHECK(!pthread_create(&linkDown, NULL, linkDownThread, NULL));
    await(1);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 1000000, 0);
    CHECK(statusCount == 4 && statusDone == 4);
    publish(2);
    CHECK(!pthread_join(linkDown, NULL));
    CHECK(strcmp(events + before, "lLlL") == 0);
    CHECK(statusCount == 6 && statusDone == 6 && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
    failAllocation = 1;
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
    CHECK(statusCount == 6);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
    CHECK(statusCount == 7 && lowerStatus == WKN6_STATUS_MEDIA_DISCONNECT);

    oidMode = 1;
    value = 19;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
    late = request;
    resetMode = 1;
    level = DISPATCH_LEVEL;
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
    CHECK(addressing && adapter->State.ResetPending && adapter->State.State == WKN6_RUNNING);
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_RESET_IN_PROGRESS && !addressing);
    before = eventsUsed;
    level = PASSIVE_LEVEL;
    NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, TRUE);
    CHECK(level == PASSIVE_LEVEL);
    level = DISPATCH_LEVEL;
    CHECK(strcmp(events + before, "qTt") == 0);
    CHECK(resetCount == 1 && queryCount == 2 && resetAddressing && packetSettles == 1);
    CHECK(!count && !bytes && value == 19 && !adapter->State.ResetPending);
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &setBytes, &setNeeded) ==
        WKN6_STATUS_PENDING);
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) ==
        WKN6_STATUS_PENDING && request == late);
    filter = 1;
    level = PASSIVE_LEVEL;
    NdisMOidRequestComplete(adapter, late, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 2 && value == 19 && !count && setCount == 1);
    runImageDrain();
    CHECK(request->RequestType == WKN6_REQUEST_SET);
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    runImageDrain();
    CHECK(setCount == 2 && setBytes == 4 && !setNeeded && adapter->Values.Filter == 3);
    CHECK(queryCount == 2 && value == 19 && !count && request->RequestType == WKN6_REQUEST_QUERY);
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    CHECK(queryCount == 3 && value == 0x12345678U && count == 4);
    NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
    CHECK(resetCount == 1 && packetSettles == 1);
    resetMode = 2;
    level = DISPATCH_LEVEL;
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_SUCCESS && addressing);
    CHECK(resetCount == 1 && packetSettles == 2 && adapter->State.State == WKN6_RUNNING);
    resetMode = 0;
    oidMode = 1;
    level = PASSIVE_LEVEL;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &bytes) == WKN6_STATUS_PENDING);
    level = DISPATCH_LEVEL;
    resetDuringQuery = 1;
    before = eventsUsed;
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    resetDuringQuery = 0;
    CHECK(strcmp(events + before, "qzQTt") == 0);
    CHECK(resetCount == 2 && packetSettles == 3 && resetAddressing && !adapter->State.ResetPending);
    level = PASSIVE_LEVEL;
}

static VOID *startThread(PVOID result)
{
    *(WKN6_STATUS *)result = startWith(&key, 1);
    return NULL;
}

static VOID *haltThread(PVOID handle)
{
    ((HALT)lower.HaltHandler)(handle);
    return NULL;
}

static VOID *restartThread(PVOID handle)
{
    CHECK(Wk6Restart(handle) == WKN6_STATUS_SUCCESS);
    return NULL;
}

static VOID *addThread(PVOID result)
{
    *(WKN6_STATUS *)result = Wk6AddDevice(&object, &key);
    return NULL;
}

static VOID *removeThread(PVOID unused)
{
    (void)unused;
    Wk6RemoveDevice(&object, &key);
    return NULL;
}

static VOID *surpriseHaltThread(PVOID);

static VOID lifecycleTests(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WKN6_STATUS result;
    pthread_t thread;
    PVOID saved;
    WKN6_U32 value;
    unsigned count, needed, before;
    KIRQL irql;

    withOptions = 1;
    badOptions = 1;
    CHECK(subscribe(&object, &c) == 0);
    CHECK(!driver->Pnp.AddDevice);
    NdisMDeregisterMiniportDriver(driver);
    badOptions = 0;
    CHECK(subscribe(&object, &c) == 0);
    CHECK(driver->Pnp.AddDevice == imageAdd && driver->Pnp.RemoveDevice == imageRemove);
    CHECK(Wk6AddDevice(&otherObject, &key) == WKN6_STATUS_FAILURE);
    CHECK(startWith(&key, 1) == WKN6_STATUS_FAILURE);
    addFails = 1;
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_FAILURE);
    CHECK(!removeCount);
    addFails = 0;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_INVALID_DATA);
    Wk6RemoveDevice(&object, &key);
    Wk6RemoveDevice(&object, &key);
    CHECK(removeCount == 1);
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(NULL, 1) == WKN6_STATUS_FAILURE);
    CHECK(startWith(&key, 0) == BAD_MEDIA);
    surpriseOk = 1;
    start();
    CHECK(profileCount == 1);
    trafficTests();
    CHECK(Wk6Restart(adapter) == WKN6_STATUS_FAILURE);
    Wk6Pause(adapter);
    CHECK(adapter->State.State == WKN6_PAUSED);
    CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &value, sizeof(value), &count, &needed) == 0);
    CHECK(value == 4);
    testStage = 2;
    CHECK(Wk6Restart(adapter) == WKN6_STATUS_SUCCESS && laterReplay == 3 && profileCount == 1);
    testStage = 1;

    saved = adapter;
    pendingPause = 1;
    Wk6Lock(&irql);
    CHECK(WkN6ReceiveAcquire(&adapter->State) == WKN6_RX_INDICATE);
    Wk6Unlock(irql);
    publish(0);
    CHECK(!pthread_create(&thread, NULL, haltThread, saved));
    await(1);
    level = DISPATCH_LEVEL;
    CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &value, sizeof(value), &count, &needed) == 0);
    CHECK(value == 4);
    NdisMPauseComplete(saved);
    Wk6Lock(&irql);
    CHECK(adapter->State.State == WKN6_PAUSING && adapter->State.PauseDone);
    CHECK(WkN6ReceiveRelease(&adapter->State));
    Wk6ChangedLocked(adapter);
    Wk6Unlock(irql);
    level = PASSIVE_LEVEL;
    CHECK(!pthread_join(thread, NULL));
    Wk6RemoveDevice(&object, &key);
    CHECK(haltReason == WKN6_HALT_DEINITIALIZED && removeCount == 2 && !adapter && !shutdown);
    CHECK(!Wk6ReferenceAdapter(saved));
    NdisMPauseComplete(saved);

    pendingPause = 0;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    Wk6Halt(adapter, WKN6_STOP_DISABLED);
    Wk6RemoveDevice(&object, &key);
    CHECK(haltReason == WKN6_HALT_DISABLED && removeCount == 3);
    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    Wk6Stop(adapter);
    CHECK(haltReason == WK6_HALT_STOPPED && removeCount == 3);
    start();
    Wk6Stop(adapter);
    CHECK(haltReason == WK6_HALT_STOPPED && removeCount == 3);
    Wk6RemoveDevice(&object, &key);
    CHECK(removeCount == 4);

    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    saved = adapter;
    oidMode = 1;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &needed) == WKN6_STATUS_PENDING);
    before = eventsUsed;
    Wk6PnPEvent(saved, WK6_PNP_SURPRISE, &pnpInfo, sizeof(pnpInfo));
    CHECK(strcmp(events + before, "!qT") == 0 && lastCompletion == WKN6_STATUS_REQUEST_ABORTED);
    Wk6PnPEvent(saved, WK6_PNP_SURPRISE, &pnpInfo, sizeof(pnpInfo));
    pendCancel = 1;
    haltReason = 99;
    publish(0);
    CHECK(!pthread_create(&thread, NULL, surpriseHaltThread, saved));
    await(2);
    CHECK(haltReason == 99 && request);
    NdisMOidRequestComplete(saved, request, WKN6_STATUS_REQUEST_ABORTED);
    request = NULL;
    CHECK(!pthread_join(thread, NULL));
    pendCancel = 0;
    Wk6RemoveDevice(&object, &key);
    CHECK(strcmp(events + before, "!qTpcfHjF-") == 0);
    CHECK(haltReason == WKN6_HALT_SURPRISE_REMOVED && removeCount == 5 && !adapter && !request);

    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    saved = adapter;
    pendingPause = 1;
    Wk6Lock(&irql);
    CHECK(WkN6ReceiveAcquire(&adapter->State) == WKN6_RX_INDICATE);
    Wk6Unlock(irql);
    before = eventsUsed;
    haltReason = 99;
    publish(0);
    CHECK(!pthread_create(&thread, NULL, haltThread, saved));
    await(1);
    Wk6PnPEvent(saved, WK6_PNP_SURPRISE, NULL, 0);
    CHECK(haltReason == 99);
    NdisMPauseComplete(saved);
    Wk6Lock(&irql);
    CHECK(haltReason == 99 && adapter->State.Receives == 1);
    CHECK(WkN6ReceiveRelease(&adapter->State));
    Wk6ChangedLocked(saved);
    Wk6Unlock(irql);
    CHECK(!pthread_join(thread, NULL));
    Wk6RemoveDevice(&object, &key);
    CHECK(strcmp(events + before, "p!TfHjF-") == 0);
    CHECK(haltReason == WKN6_HALT_SURPRISE_REMOVED && removeCount == 6 && !adapter);
    pendingPause = 0;

    surpriseOk = 0;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    before = eventsUsed;
    Wk6PnPEvent(adapter, WK6_PNP_SURPRISE, NULL, 0);
    Wk6Halt(adapter, WKN6_STOP_SURPRISE);
    Wk6RemoveDevice(&object, &key);
    CHECK(strcmp(events + before, "!TpfHjF-") == 0 && haltReason == WKN6_HALT_SURPRISE_REMOVED);

    /* A success with no registration attributes: failed, and no halt
     * (the image named no adapter context to halt). */
    noRegistration = 1;
    haltReason = 0x7777;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(haltReason == 0x7777 && !adapter && !shutdown);
    Wk6RemoveDevice(&object, &key);
    noRegistration = 0;
    noGeneral = 1;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(haltReason == WKN6_HALT_INIT_FAILED && !adapter && !shutdown);
    Wk6RemoveDevice(&object, &key);
    noGeneral = 0;
    wifi = 1;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS && !adapter);
    Wk6RemoveDevice(&object, &key);
    controlsDefaultPort = 1;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS && !adapter);
    Wk6RemoveDevice(&object, &key);
    controlsDefaultPort = 0;
    wifi = 0;
    invalidGeneral = 1;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS && !adapter);
    Wk6RemoveDevice(&object, &key);
    invalidGeneral = 0;
    failInit = 1;
    haltReason = 99;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_FAILURE && !adapter && haltReason == 99);
    Wk6RemoveDevice(&object, &key);
    failInit = 0;
    restartMode = 1;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    CHECK(startWith(&key, 1) == WKN6_STATUS_FAILURE);
    CHECK(!adapter && haltReason == WKN6_HALT_INIT_FAILED);
    Wk6RemoveDevice(&object, &key);
    for (restartMode = 2; restartMode <= 3; ++restartMode) {
        CHECK(Wk6AddDevice(&object, &key) == 0);
        publish(0);
        CHECK(!pthread_create(&thread, NULL, startThread, &result));
        await(1);
        level = DISPATCH_LEVEL;
        NdisMRestartComplete(adapter, restartMode == 2 ? WKN6_STATUS_SUCCESS : WKN6_STATUS_FAILURE);
        level = PASSIVE_LEVEL;
        CHECK(!pthread_join(thread, NULL));
        if (restartMode == 2) {
            CHECK(result == WKN6_STATUS_SUCCESS && adapter->State.State == WKN6_RUNNING);
            ((HALT)lower.HaltHandler)(adapter);
        } else {
            CHECK(result == WKN6_STATUS_FAILURE && !adapter && haltReason == WKN6_HALT_INIT_FAILED);
        }
        Wk6RemoveDevice(&object, &key);
    }
    CHECK(removeCount == 16);
    restartMode = 0;
    CHECK(Wk6AddDevice(&object, &key) == 0);
    start();
    Wk6Pause(adapter);
    pendReplay = 1;
    publish(0);
    CHECK(!pthread_create(&thread, NULL, restartThread, adapter));
    await(1);
    Wk6Halt(adapter, WKN6_STOP_SURPRISE);
    CHECK(!pthread_join(thread, NULL));
    Wk6RemoveDevice(&object, &key);
    CHECK(!adapter && !request && removeCount == 17);
    pendReplay = 0;

    {
        pthread_t remover;
        int removing;
        blockAdd = 1;
        publish(0);
        CHECK(!pthread_create(&thread, NULL, addThread, &result));
        await(1);
        CHECK(!pthread_create(&remover, NULL, removeThread, NULL));
        do {
            Wk6Lock(&irql);
            removing = adding->Removing;
            Wk6Unlock(irql);
            if (!removing) sched_yield();
        } while (!removing);
        publish(2);
        CHECK(!pthread_join(thread, NULL));
        CHECK(!pthread_join(remover, NULL));
        CHECK(result == WKN6_STATUS_FAILURE && removeCount == 18);
        blockAdd = 0;
    }
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    blockInit = 1;
    publish(0);
    CHECK(!pthread_create(&thread, NULL, startThread, &result));
    await(1);
    Wk6RemoveDevice(&object, &key);
    Wk6Lock(&irql);
    CHECK(adapter->Lower == &lowerHandle && adapter->Refs == 1 &&
        adapter->State.State == WKN6_INITIALIZING && !adapter->Removing);
    Wk6Unlock(irql);
    publish(2);
    CHECK(!pthread_join(thread, NULL));
    CHECK(result == WKN6_STATUS_SUCCESS && adapter && !adapter->Refs && removeCount == 18);
    blockInit = 0;
    Wk6Halt(adapter, WKN6_STOP_DISABLED);
    Wk6RemoveDevice(&object, &key);
    CHECK(!adapter && removeCount == 19);
    before = unloadCount;
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations && unloadCount == before);
}

static VOID *removedRestartThread(PVOID handle)
{
    notifyWait = 4;
    CHECK(Wk6Restart(handle) == WKN6_STATUS_FAILURE);
    return NULL;
}

static VOID *surpriseHaltThread(PVOID handle)
{
    notifyWait = 2;
    Wk6Halt(handle, WKN6_STOP_SURPRISE);
    return NULL;
}

static VOID restartHaltTests(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    pthread_t restart, halt;
    PVOID saved;
    KIRQL irql;
    int early;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    for (early = 0; early <= 1; ++early) {
        CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
        start();
        saved = adapter;
        Wk6Pause(saved);
        restartMode = 4;
        publish(0);
        CHECK(!pthread_create(&restart, NULL, removedRestartThread, saved));
        await(1);
        if (early) NdisMRestartComplete(saved, WKN6_STATUS_SUCCESS);
        /* The restart callback is still held at stage 3, so even an early
         * completion leaves RestartActive set until halt has blocked. */
        CHECK(!pthread_create(&halt, NULL, surpriseHaltThread, saved));
        await(2);
        if (!early) {
            publish(3);
            await(4);
        }
        Wk6Lock(&irql);
        CHECK(adapter == saved && adapter->State.State == WKN6_HALTING);
        CHECK(adapter->State.HaltRestartPending == (unsigned)!early);
        Wk6Unlock(irql);
        publish(5);
        if (!early) NdisMRestartComplete(saved, WKN6_STATUS_SUCCESS);
        CHECK(!pthread_join(restart, NULL));
        CHECK(!pthread_join(halt, NULL));
        CHECK(!adapter && haltReason == WKN6_HALT_SURPRISE_REMOVED);
        Wk6RemoveDevice(&object, &key);
        restartMode = 0;
    }
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID copiedSendDrainTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    pthread_t halt;
    KIRQL irql;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    /* A reset already settled the lower packet, but the image owns its NBL. */
    adapter->TxLists = 1;
    CHECK(!adapter->State.Sends);
    haltReason = 99;
    publish(0);
    CHECK(!pthread_create(&halt, NULL, surpriseHaltThread, adapter));
    await(2);
    CHECK(haltReason == 99);
    Wk6Lock(&irql);
    --adapter->TxLists;
    Wk6ChangedLocked(adapter);
    Wk6Unlock(irql);
    CHECK(!pthread_join(halt, NULL));
    CHECK(haltReason == WKN6_HALT_SURPRISE_REMOVED && !adapter);
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID hangRundownTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    BOOLEAN (*hang)(PVOID);
    PWORK_QUEUE_ITEM work;
    BOOLEAN addressing;
    unsigned before;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    surpriseOk = 1;
    imageHangSeconds = 45;
    start();
    imageHangSeconds = 7;
    hang = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;

    level = DISPATCH_LEVEL;
    CHECK(!hang(adapter) && queuedWork);
    resetMode = 1;
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
    level = PASSIVE_LEVEL;
    work = queuedWork;
    queuedWork = NULL;
    before = eventsUsed;
    work->WorkerRoutine(work->Parameter);
    CHECK(eventsUsed == before && !adapter->HangWork);
    NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, addressing);
    resetMode = 0;

    level = DISPATCH_LEVEL;
    CHECK(!hang(adapter) && queuedWork);
    level = PASSIVE_LEVEL;
    work = queuedWork;
    queuedWork = NULL;
    before = eventsUsed;
    /* This thread represents the only executor: halt must finish
     * before the queued hang item can get a turn. */
    Wk6Halt(adapter, WKN6_STOP_SURPRISE);
    CHECK(strcmp(events + before, "!TpfHjF") == 0);
    CHECK(haltReason == WKN6_HALT_SURPRISE_REMOVED && !adapter);
    work->WorkerRoutine(work->Parameter);
    CHECK(strcmp(events + before, "!TpfHjF") == 0);

    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID *haltBeforeOidRetirement(PVOID handle)
{
    haltUnlock = handle;
    notifyWait = 4;
    return haltThread(handle);
}

static VOID *completePendingOid(PVOID handle)
{
    NdisMOidRequestComplete(handle, request, WKN6_STATUS_SUCCESS);
    return NULL;
}

static VOID haltOidNotificationTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WKN6_U32 value = 0, filter = 3;
    unsigned count, needed, read, setNeeded, before;
    pthread_t halt, completion;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    oidMode = 1;
    CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count, &needed) == WKN6_STATUS_PENDING);
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &read, &setNeeded) ==
        WKN6_STATUS_PENDING);

    /* The image completes after the halt has begun, before the lower OID is
     * retired. The lower NDIS called the halt and waits for neither
     * request: no completion goes down and nothing is written to the
     * requester's storage (record 0119, amendment "Requests at the lower
     * halt"). */
    before = eventsUsed;
    publish(0);
    CHECK(!pthread_create(&halt, NULL, haltBeforeOidRetirement, adapter));
    await(1);
    CHECK(!pthread_create(&completion, NULL, completePendingOid, adapter));
    CHECK(!pthread_join(completion, NULL));
    CHECK(strcmp(events + before, "p") == 0);
    publish(3);
    CHECK(!pthread_join(halt, NULL));
    CHECK(strcmp(events + before, "pfHjF") == 0);
    CHECK(!value && !count && !needed && !read && !setNeeded);
    request = NULL;
    oidMode = 0;

    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID resetRundownTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_ADAPTER *saved;
    BOOLEAN addressing;
    pthread_t halt;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    saved = adapter;
    resetMode = 1;
    level = DISPATCH_LEVEL;
    CHECK(((RESET)lower.ResetHandler)(&addressing, saved) == WKN6_STATUS_PENDING);
    level = PASSIVE_LEVEL;
    Wk6BeforeDrain(saved, TRUE);
    CHECK(saved->ResetWithdrawn && saved->State.ResetPending);
    haltReason = 99;
    publish(0);
    CHECK(!pthread_create(&halt, NULL, surpriseHaltThread, saved));
    await(2);
    CHECK(haltReason == 99 && saved->State.ResetPending);
    NdisMResetComplete(saved, WKN6_STATUS_REQUEST_ABORTED, FALSE);
    CHECK(!pthread_join(halt, NULL));
    CHECK(haltReason == WKN6_HALT_SURPRISE_REMOVED && !adapter);
    resetMode = 0;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID frameAndOptionalResetTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WKN6_U32 value;
    unsigned count, needed;
    BOOLEAN addressing = TRUE;

    c.CheckForHangHandlerEx = c.ResetHandlerEx = NULL;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    vendorMtu = 1523;
    CHECK(startWith(&key, 1) == WKN6_STATUS_BAD_CHARACTERISTICS);
    CHECK(haltReason == WKN6_HALT_INIT_FAILED && !adapter);
    vendorMtu = 1522;
    start();
    CHECK(adapter->FrameSize == 1536);
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value),
        &count, &needed) == WKN6_STATUS_SUCCESS && value == 1522);
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE, &value, sizeof(value),
        &count, &needed) == WKN6_STATUS_SUCCESS && value == 1536);
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!addressing && !adapter->State.ResetPending);
    Wk6Stop(adapter);
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static unsigned resetRequests;

static VOID requestReset(PVOID handle)
{
    CHECK(!locked && handle == &lowerHandle);
    ++resetRequests;
}

static VOID characteristicsAndResetRequestTests(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH immediate = ops;
    BOOLEAN (*hang)(PVOID);
    BOOLEAN addressing;
    WKN6_U32 filter = 3;
    unsigned i, count, needed;

    c.CheckForHangHandlerEx = NULL;
    c.SynchronousOidRequestHandler = (PVOID)unusedCallback;
    c.MinorNdisVersion = 51;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_VERSION);
    c.MinorNdisVersion = 88;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 89;
    c.Header.Size = WKN6_SIZE_CHARACTERISTICS_2 - 1;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++c.Header.Size;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(driver->Chars.MinorNdisVersion == 70 && !driver->Chars.SynchronousOidRequestHandler);
    NdisMDeregisterMiniportDriver(driver);
    c.Header.Revision = 3;
    c.Header.Size = WKN6_SIZE_CHARACTERISTICS_3 - 1;
    memset((unsigned char *)&c + WKN6_SIZE_CHARACTERISTICS_2, 0xa5,
        c.Header.Size - WKN6_SIZE_CHARACTERISTICS_2);
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(driver->Chars.MinorNdisVersion == 70);
    for (i = WKN6_SIZE_CHARACTERISTICS_2; i < sizeof(driver->Chars); ++i)
        CHECK(((const unsigned char *)&driver->Chars)[i] == 0);
    NdisMDeregisterMiniportDriver(driver);
    c.SynchronousOidRequestHandler = (PVOID)unusedCallback;
    c.Header.Revision = 4;
    c.Header.Size = WKN6_SIZE_CHARACTERISTICS_3;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(driver->Chars.MinorNdisVersion == 89 &&
        driver->Chars.SynchronousOidRequestHandler == c.SynchronousOidRequestHandler);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);

    immediate.RequestReset = requestReset;
    c = characteristics();
    c.MinorNdisVersion = 30;
    c.CheckForHangHandlerEx = NULL;
    for (i = 0; i < 2; ++i) {
        CHECK(Wk6Bind(i ? &immediate : &ops));
        CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
#ifdef WKN6_NATIVE_WIFI
        CHECK(lower.CheckForHangHandler);              /* the face's clock ticks on it */
#else
        CHECK(!!lower.CheckForHangHandler == !i);
#endif
        CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
        start();
        CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter),
            &count, &needed) == WKN6_STATUS_SUCCESS);
        hang = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        if (hang && !i) {          /* with the route's own reset request, none is kept for the check */
            failAllocation = 1;
            CHECK(!hang(adapter) && !queuedWork && failAllocation == 1);
            NdisMResetMiniport(adapter);
            CHECK(adapter->ResetRequested && hang(adapter) && !queuedWork && failAllocation == 1);
            failAllocation = 0;
        }
        Wk6Pause(adapter);
        CHECK(!adapter->ResetRequested);
        NdisMResetMiniport(adapter);
        CHECK(!adapter->ResetRequested && !resetRequests);
        laterReplay = 0;
        testStage = 2;
        CHECK(Wk6Restart(adapter) == WKN6_STATUS_SUCCESS && laterReplay == 3);
        testStage = 1;
        if (hang) CHECK(!hang(adapter));

        NdisMResetMiniport(driver);
        CHECK(!resetRequests && !adapter->ResetRequested);
        NdisMResetMiniport(adapter);
        CHECK(resetRequests == i && adapter->ResetRequested == !i);
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        NdisMResetMiniport(adapter);
        CHECK(resetRequests == i && !adapter->ResetRequested);
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        Wk6Stop(adapter);
        Wk6RemoveDevice(&object, &key);
        NdisMDeregisterMiniportDriver(driver);
        CHECK(!allocations);
    }
    CHECK(Wk6Bind(&ops));
}

static VOID pnpEventCycle(unsigned controls)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WKN6_NET_PNP_EVENT_NOTIFICATION event = {0};
    WKN6_PORT port = {0}, other = {0};
    WKN6_U32 ports[] = {1, 2};
    const size_t portLength = WKN6_THROUGH(WKN6_PORT, PortNumber);
    long pageSize = sysconf(_SC_PAGESIZE);
    char *pages, *pageEnd;
    int fd;
    PVOID stale;

    CHECK(pageSize > 0 && (size_t)pageSize >= portLength);
    fd = open("/dev/zero", O_RDWR);
    CHECK(fd >= 0);
    pages = mmap(NULL, 2 * (size_t)pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    CHECK(!close(fd) && pages != MAP_FAILED);
    pageEnd = pages + pageSize;
    CHECK(!mprotect(pageEnd, (size_t)pageSize, PROT_NONE));

    controlsDefaultPort = controls;
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    CHECK(NdisMNetPnPEvent(adapter, NULL) == WKN6_STATUS_INVALID_PARAMETER);
    /* No header check: a record with a foreign header is still taken. */
    event.Header = makeHeader(WKN6_OBJECT_STATUS_INDICATION, 0, 0);
    event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_QUERY_POWER;
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
    event.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_NET_PNP_EVENT_NOTIFICATION_1);
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
    CHECK(NdisMNetPnPEvent(driver, &event) == WKN6_STATUS_INVALID_DATA);
    event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_ACTIVATION;
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PARAMETER);
    port.PortNumber = 1;
    event.NetPnPEvent.Buffer = &port;
    event.NetPnPEvent.BufferLength = sizeof(port);
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
    port.PortNumber = 0;
    event.NetPnPEvent.Buffer = pageEnd;
    event.NetPnPEvent.BufferLength = 0;
    CHECK(NdisMNetPnPEvent(adapter, &event) ==
        (controls ? WKN6_STATUS_INVALID_PARAMETER : WKN6_STATUS_INVALID_PORT));
    if (controls) {
        CHECK(!adapter->DefaultPortActive);
        event.NetPnPEvent.Buffer = pageEnd - (portLength - 1);
        event.NetPnPEvent.BufferLength = portLength - 1;
        memcpy(event.NetPnPEvent.Buffer, &port, portLength - 1);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PARAMETER);
        CHECK(!adapter->DefaultPortActive);
    }
    CHECK(!munmap(pages, 2 * (size_t)pageSize));
    event.NetPnPEvent.Buffer = &port;
    event.NetPnPEvent.BufferLength = sizeof(port);
    port.Next = &other;
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
    port.Next = NULL;
    event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_DEACTIVATION;
    event.NetPnPEvent.Buffer = ports;
    event.NetPnPEvent.BufferLength = sizeof(ports[0]) - 1;
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PARAMETER);
    event.NetPnPEvent.Buffer = NULL;
    event.NetPnPEvent.BufferLength = sizeof(ports[0]);
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PARAMETER);
    event.NetPnPEvent.Buffer = ports;
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
    ports[0] = 0;
    event.NetPnPEvent.BufferLength = sizeof(ports);
    CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
    event.NetPnPEvent.BufferLength = sizeof(ports[0]);
    if (!controls) {
        /* Port 0 is not the miniport's to switch. */
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
        event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_ACTIVATION;
        event.NetPnPEvent.Buffer = &port;
        event.NetPnPEvent.BufferLength = sizeof(port);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT);
    } else {
        /* The default port starts inactive for a miniport that controls it. */
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT_STATE);
        event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_ACTIVATION;
        event.NetPnPEvent.Buffer = &port;
        event.NetPnPEvent.BufferLength = portLength;
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT_STATE);
        event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_DEACTIVATION;
        event.NetPnPEvent.Buffer = ports;
        event.NetPnPEvent.BufferLength = sizeof(ports[0]);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT_STATE);
    }
    {
        /* Ports beyond the default: allocated 1 to 31 and booked, activated and freed in turn. */
        WKN6_PORT_CHARACTERISTICS pc;
        WKN6_U32 i, first;
        memset(&pc, 0, sizeof(pc));
        CHECK(NdisMAllocatePort(adapter, NULL) == WKN6_STATUS_INVALID_PARAMETER);
        pc.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, WKN6_THROUGH(WKN6_PORT_CHARACTERISTICS, RcvAuthorizationState) - 1);
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_INVALID_PARAMETER);
        pc.Header = makeHeader(WKN6_OBJECT_DEFAULT, 0, sizeof(pc));
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_INVALID_PARAMETER);
        pc.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, sizeof(pc));
        CHECK(NdisMAllocatePort(driver, &pc) == WKN6_STATUS_INVALID_DATA);
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_SUCCESS && pc.PortNumber == 1);
        first = pc.PortNumber;
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_SUCCESS && pc.PortNumber == 2);
        CHECK(NdisMFreePort(adapter, 0) == WKN6_STATUS_INVALID_PORT);
        CHECK(NdisMFreePort(adapter, 3) == WKN6_STATUS_INVALID_PORT);
        CHECK(NdisMFreePort(adapter, 99) == WKN6_STATUS_INVALID_PORT);
        /* an allocated port activates once, cannot be freed while active, and deactivates once */
        port.PortNumber = first;
        port.Next = NULL;
        event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_ACTIVATION;
        event.NetPnPEvent.Buffer = &port;
        event.NetPnPEvent.BufferLength = portLength;
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT_STATE);
        CHECK(NdisMFreePort(adapter, first) == WKN6_STATUS_INVALID_PORT_STATE);
        ports[0] = first;
        event.NetPnPEvent.NetEvent = WKN6_NET_EVENT_PORT_DEACTIVATION;
        event.NetPnPEvent.Buffer = ports;
        event.NetPnPEvent.BufferLength = sizeof(ports[0]);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_SUCCESS);
        CHECK(NdisMNetPnPEvent(adapter, &event) == WKN6_STATUS_INVALID_PORT_STATE);
        CHECK(NdisMFreePort(adapter, first) == WKN6_STATUS_SUCCESS);
        CHECK(NdisMFreePort(adapter, first) == WKN6_STATUS_INVALID_PORT);
        /* the freed number is taken again first; then the rest up to 31, and no more */
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_SUCCESS && pc.PortNumber == first);
        for (i = 3; i < 32; ++i) CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_SUCCESS && pc.PortNumber == i);
        CHECK(NdisMAllocatePort(adapter, &pc) == WKN6_STATUS_RESOURCES);
        CHECK(adapter->PortsAllocated == 0xfffffffeU && !adapter->PortsActive);
    }
    stale = adapter;
    Wk6Stop(adapter);
    CHECK(NdisMNetPnPEvent(stale, &event) == WKN6_STATUS_INVALID_DATA);
    CHECK(NdisMAllocatePort(stale, NULL) == WKN6_STATUS_INVALID_DATA);
    CHECK(NdisMFreePort(stale, 1) == WKN6_STATUS_INVALID_DATA);
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
    controlsDefaultPort = 0;
}

static VOID pnpEventTests(void)
{
    pnpEventCycle(0);
    pnpEventCycle(1);
}

static VOID runQueuedWork(void)
{
    PWORK_QUEUE_ITEM work = queuedWork;
    CHECK(work && level == PASSIVE_LEVEL);
    queuedWork = NULL;
    work->WorkerRoutine(work->Parameter);
}

static VOID oidDrainTests(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    unsigned i, before, count[2], needed[2];
    WKN6_U32 value = 0, filter = 3;
    WKN6_OID_REQUEST *first;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    for (i = 0; i < 4; ++i) {
        start();
        oidMode = 1;
        before = queryCount;
        if (i == 3) level = DISPATCH_LEVEL;
        CHECK(lowerQuery(VENDOR_OID, &value, sizeof(value), &count[0], &needed[0]) == WKN6_STATUS_PENDING);
        if (i == 3) {
            CHECK(!request && queuedWork && queryCount == before);
            level = PASSIVE_LEVEL;
            runQueuedWork();
            CHECK(request && queryCount == before);
        }
        first = request;
        CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &count[1], &needed[1]) ==
            WKN6_STATUS_PENDING);
        CHECK(request == first);
        if (i == 1 || i == 2) level = DISPATCH_LEVEL;
        before = eventsUsed;
        failAllocation = 1;
        NdisMOidRequestComplete(adapter, first, WKN6_STATUS_SUCCESS);
        CHECK(!oidIrqlViolations && failAllocation == 1);
        failAllocation = 0;
        CHECK(count[0] == sizeof(value) && !needed[0] && value == 0x12345678U);
        /* At any level the image's completion leaves the next request to the
         * worker: the image is not re-entered from inside its completion. */
        CHECK(request == first && queuedWork && strcmp(events + before, "q") == 0);
        if (i == 1 || i == 2) NdisMOidRequestComplete(adapter, NULL, WKN6_STATUS_SUCCESS);
        level = PASSIVE_LEVEL;
        {
            if (i == 2) {
                /* the queued set is retired at the halt without a lower
                 * completion (record 0119, amendment "Requests at the
                 * lower halt") */
                unsigned sets = setCount;
                Wk6Halt(adapter, WKN6_STOP_SURPRISE);
                CHECK(!adapter && setCount == sets);
                before = eventsUsed;
                runQueuedWork();
                CHECK(eventsUsed == before && !count[1] && !needed[1]);
                request = NULL;
                continue;
            }
            runQueuedWork();
        }
        CHECK(!queuedWork && request != first && strcmp(events + before, "qO") == 0);
        NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
        CHECK(strcmp(events + before, "qOs") == 0 && count[1] == sizeof(filter) && !needed[1]);
        request = NULL;
        Wk6Stop(adapter);
    }
    oidMode = 0;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

static VOID deferredResetTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH deferring = ops;
    WK6_REQUEST *waiting;
    WKN6_U32 value = 0, filter = 3;
    unsigned before, count, needed, written, required;
    BOOLEAN addressing;

    deferring.DeferRequests = 1;
    CHECK(Wk6Bind(&deferring));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();

    before = queryCount;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    waiting = adapter->Requests;
    CHECK(queuedWork && waiting && queryCount == before);
    resetMode = 1;
    level = DISPATCH_LEVEL;
    CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
    level = PASSIVE_LEVEL;
    runQueuedWork();
    CHECK(adapter->State.ResetPending && adapter->Requests && !queuedWork && queryCount == before);

    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &filter, sizeof(filter), &written, &required) ==
        WKN6_STATUS_RESET_IN_PROGRESS);
    CHECK(!written && !required && !queuedWork && adapter->Requests == waiting);
    NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, addressing);
    CHECK(!adapter->State.ResetPending && !adapter->Requests && !queuedWork);
    CHECK(queryCount == before + 1 && !value && !count && !needed);

    /* The first Query after the reset kicks the worker. A second Query
     * issued by its lower completion is drained by that same run. */
    queuedHardware = 5;
    queryAgainOnCompletion = 1;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && queryCount == before + 1 && !value);
    runQueuedWork();
    CHECK(!queryAgainOnCompletion && !queuedWork && !adapter->Requests && !adapter->Active);
    CHECK(queryCount == before + 3 && value && count == sizeof(value) && !needed);
    CHECK(!queuedHardware && queuedWritten == sizeof(queuedHardware) && !queuedNeeded);

    resetMode = 0;
    Wk6Stop(adapter);
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations && Wk6Bind(&ops));
}

static VOID deferredReplayTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH deferring = ops;
    WKN6_U32 value = 3;
    unsigned before, count, needed, sets;

    deferring.DeferRequests = 1;
    CHECK(Wk6Bind(&deferring));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();

    sets = setCount;
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && setCount == sets);
    runQueuedWork();
    CHECK(setCount == sets + 1 && count == sizeof(value) && !needed);
    Wk6Pause(adapter);
    before = queryCount;
    value = 0;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && queryCount == before && !value);

    /* Replay can drain the eligible Query even if the worker cannot run
     * until this call returns. */
    testStage = 2;
    laterReplay = 0;
    CHECK(Wk6Restart(adapter) == WKN6_STATUS_SUCCESS);
    CHECK(queryCount == before + 1 && value && count == sizeof(value) && laterReplay == 3);
    testStage = 1;
    runQueuedWork();
    CHECK(queryCount == before + 1 && !queuedWork);

    Wk6Stop(adapter);
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations && Wk6Bind(&ops));
}

/* Record 0119, amendment "Requests at the lower halt": a request NDIS.VXD
 * gave the bridge and still had queued when it called MiniportHalt (a
 * removal right after the lower initialize) is retired without a
 * completion: NDIS has stopped waiting for it, and its requester's
 * semaphore is gone. Before the halt it completes. */
static VOID deferredHaltTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH deferring = ops;
    WKN6_U32 value = 5;
    unsigned before, sets, count = 9, needed = 9;

    deferring.DeferRequests = 1;
    CHECK(Wk6Bind(&deferring));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);

    /* queued at the halt: no completion goes down */
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    before = queryCount;
    sets = setCount;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && queryCount == before && adapter->Requests);
    Wk6Stop(adapter);
    CHECK(queryCount == before && setCount == sets && value == 5);
    runQueuedWork();                    /* the detached item frees itself */
    CHECK(queryCount == before && !queuedWork);
    Wk6RemoveDevice(&object, &key);

    /* the native halt of a surprise-removed adapter enters first: the
     * surprise notification it runs before the halt completes nothing */
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    before = queryCount;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && queryCount == before);
    {
        KIRQL irql;                     /* as the loader's sysHalt marks it */
        Wk6Lock(&irql);
        adapter->LowerHalted = TRUE;
        Wk6Unlock(irql);
    }
    /* a worker that runs in that window answers nothing (the bridge could
     * answer this OID itself) and writes nothing to the requester */
    runQueuedWork();
    CHECK(queryCount == before && value == 5 && !count && !needed && adapter->Requests);
    Wk6PnPEvent(adapter, WK6_PNP_SURPRISE, NULL, 0);
    CHECK(queryCount == before && !adapter->Requests);
    Wk6Halt(adapter, WKN6_STOP_SURPRISE);
    CHECK(queryCount == before && value == 5);
    if (queuedWork) runQueuedWork();
    CHECK(!queuedWork);
    Wk6RemoveDevice(&object, &key);

    /* a surprise removal ahead of any halt still completes the request,
     * aborted, while NDIS waits for it */
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    start();
    before = queryCount;
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    Wk6PnPEvent(adapter, WK6_PNP_SURPRISE, NULL, 0);
    CHECK(queryCount == before + 1 && lastCompletion == WKN6_STATUS_REQUEST_ABORTED);
    CHECK(!count && !needed && value == 5);
    Wk6Halt(adapter, WKN6_STOP_SURPRISE);
    CHECK(queryCount == before + 1);
    if (queuedWork) runQueuedWork();
    Wk6RemoveDevice(&object, &key);

    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations && Wk6Bind(&ops));
}

#ifdef WKN6_NATIVE_WIFI
static VOID boundedWaitComplete(void)
{
    WKN6_OID_REQUEST *held = request;
    CHECK(held != NULL);
    request = NULL;
    NdisMOidRequestComplete(adapter, held, WKN6_STATUS_SUCCESS);
}

static WKN6_STATUS wifiStart(void)
{
    ULONG error;
    unsigned media[] = { 5, WKN6_MEDIUM_802_3 };
    unsigned selected = 45;
    WKN6_STATUS status;
    testStage = 0;
    wifiLogged = 0;
    status = (WKN6_STATUS)((INITIALIZE)lower.InitializeHandler)(&error, &selected, media, 2,
        &lowerHandle, &key);
    testStage = 1;
    return status;
}

static VOID dot11Status(WKN6_U32 code, PVOID buffer, WKN6_U32 size)
{
    WKN6_STATUS_INDICATION ind;
    memset(&ind, 0, sizeof(ind));
    ind.Header = makeHeader(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
    ind.SourceHandle = adapter;
    ind.StatusCode = code;
    ind.StatusBuffer = buffer;
    ind.StatusBufferSize = size;
    ++inImageStatus;
    NdisMIndicateStatusEx(adapter, &ind);
    --inImageStatus;
}

static int listed(const WKN6_U8 *b, unsigned bytes, WKN6_U32 oid)
{
    unsigned i, n = 0;
    for (i = 0; i + 4 <= bytes; i += 4) n += get32(b + i) == oid;
    return (int)n;
}

static VOID wifiDeferredBringUpTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH deferring = ops;
    unsigned before = queryCount, count, needed;
    WKN6_U32 value = 5;

    eventsUsed = 0;
    deferring.DeferRequests = 1;
    CHECK(Wk6Bind(&deferring));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    wifi = 2;
    wifiQueryDuringBringUp = 1;
    queuedHardware = 5;
    /* A synchronous pump request frees the slot. Bring-up can drain the
     * lower Query and continue without waiting for a worker. */
    boundedWaitCount = boundedWaits = 0;
    boundedGuard = 1;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_IDLE);
    boundedGuard = 0;
    CHECK(!wifiQueryDuringBringUp && !boundedWaitCount);
    CHECK(queryCount == before + 1 && !queuedHardware && queuedWritten == sizeof(queuedHardware));
    if (queuedWork) runQueuedWork();

    CHECK(lowerQuery(WKN6_OID_GEN_HARDWARE_STATUS, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(queuedWork && queryCount == before + 1 && value == 5);
    runQueuedWork();
    CHECK(!queuedWork && queryCount == before + 2 && !value && count == sizeof(value) && !needed);
    Wk6Stop(adapter);
    wifi = 0;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations && Wk6Bind(&ops));
}

#ifdef WK_W120_THREAD_ROUTE_0150
static int route0150Bound;

int WkN6Sys9xRoute0150Bound(void)
{
    CHECK(locked);
    return route0150Bound;
}

static VOID wifiDeferredQueryTest(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WK6_BENEATH deferring = ops;
    WK6_REQUEST *scan;
    unsigned before = queryCount, count, needed;
    WKN6_U32 value = 0, counter = 7, list;
    unsigned faceCount, faceNeeded;

    eventsUsed = 0;
    deferring.DeferRequests = 1;
    route0150Bound = 1;
    CHECK(Wk6Bind(&deferring));
    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    wifi = 2;
    wifiHoldOid = WKNW_OID_DOT11_SCAN_REQUEST;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && request);
    scan = adapter->Active;
    CHECK(scan && adapter->WifiOut);
    CHECK(request->Data.Set.Oid == WKNW_OID_DOT11_SCAN_REQUEST);

    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_SUCCESS);
    CHECK(value == adapter->Oids.Lookahead && count == sizeof(value) && !needed);
    CHECK(adapter->Active == scan && adapter->Requests == scan && queryCount == before);

    /* the face's own queries are answered at once too, with the slot busy
     * and no work queued for them: a BSSID query before each EAPOL send
     * must not wait behind the image's work items */
    value = 0;
    CHECK(lowerQuery(WK6W_OID_GEN_PHYSICAL_MEDIUM, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_SUCCESS);
    CHECK(value == WK6W_PHYSICAL_WIRELESS_LAN && count == sizeof(value) && !needed);
    CHECK(adapter->Active == scan && adapter->Requests == scan && queryCount == before);
    {
        WKN6_U8 bssid[6];
        CHECK(lowerQuery(WK6W_OID_802_11_BSSID, bssid, sizeof(bssid), &count, &needed) ==
            (WKN6_STATUS)WKNW_ADAPTER_NOT_READY);
        CHECK(!count && adapter->Active == scan && adapter->Requests == scan);
    }
    CHECK(lowerQuery(WKN6_OID_GEN_XMIT_OK, &counter, sizeof(counter), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(adapter->Active == scan && adapter->WifiOut);
    CHECK(queryCount == before && counter == 7 && !count && !needed);
    /* a face query behind a queued request does not overtake it */
    value = 0;
    CHECK(lowerQuery(WK6W_OID_GEN_PHYSICAL_MEDIUM, &value, sizeof(value), &faceCount, &faceNeeded) ==
        WKN6_STATUS_PENDING);
    CHECK(!value && !faceCount && !faceNeeded && adapter->Active == scan);
    boundedWaitComplete();
    CHECK(queryCount == before && queuedWork);
    while (queuedWork) runQueuedWork();
    /* both completed through the worker */
    CHECK(queryCount == before + 2 && lastCompletion == WKN6_STATUS_SUCCESS);
    CHECK(!counter && count == sizeof(counter) && !needed && !adapter->Requests);
    CHECK(value == WK6W_PHYSICAL_WIRELESS_LAN && faceCount == sizeof(value) && !faceNeeded);

    /* without the route's binding the face's query goes through the worker */
    route0150Bound = 0;
    value = 0;
    CHECK(lowerQuery(WK6W_OID_GEN_PHYSICAL_MEDIUM, &value, sizeof(value), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(!value && !count && queuedWork);
    runQueuedWork();
    CHECK(value == WK6W_PHYSICAL_WIRELESS_LAN && count == sizeof(value) && lastCompletion == WKN6_STATUS_SUCCESS);
    route0150Bound = 1;

    /* the BSSID list query, which may want a scan, still goes through the worker */
    list = 0xFFFFFFFFu;
    CHECK(lowerQuery(WK6W_OID_802_11_BSSID_LIST, &list, sizeof(list), &count, &needed) ==
        WKN6_STATUS_PENDING);
    CHECK(list == 0xFFFFFFFFu && !count && queuedWork);
    while (queuedWork) runQueuedWork();
    CHECK(count == sizeof(list) || needed);

    Wk6Stop(adapter);
    wifi = 0;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    route0150Bound = 0;
    CHECK(!allocations && Wk6Bind(&ops));
}
#endif

static VOID hangTick(unsigned elapsed)
{
    BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
    upTime += elapsed;
    level = DISPATCH_LEVEL;
    CHECK(!hang(adapter));
    level = PASSIVE_LEVEL;
    if (adapter->Wifi) CHECK(adapter->Wifi->Now == (WKNW_U32)upTime);
}

static VOID expectHangTick(unsigned elapsed, unsigned calls)
{
    unsigned before = imageHangCalls;
    hangTick(elapsed);
    if (queuedWork) runQueuedWork();
    CHECK(imageHangCalls == before + calls);
}

static VOID wifiHangIntervalTest(void)
{
    static const struct {
        unsigned Wifi, Seconds, TickMs, Calls[3];
    } cases[] = {
        { 2, 45, 30000, { 0, 1, 1 } },
        { 2, 60, 30000, { 0, 1, 0 } },
        { 2, 0,   2000, { 1, 1, 1 } },
        { 2, 30, 30000, { 1, 1, 1 } },
        { 0, 60, 60000, { 1, 1, 1 } },
        { 2, 0xFFFFFFFFU / 1000 + 1, 30000, { 0, 0, 0 } },
    };
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    WKN6_U64 savedTime = upTime;
    unsigned i, tick;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);
    imageNotHung = TRUE;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        eventsUsed = 0;
        wifi = cases[i].Wifi;
        imageHangSeconds = cases[i].Seconds;
        upTime = 0xFFFFFFFFU - 14999;
        if (wifi) {
            WKN6_U32 status = WKNW_SUCCESS;
            wifiHangDuringBringUp = imageHangSeconds == 60;
            CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi);
            CHECK(!wifiHangDuringBringUp);
            if (queuedWork) runQueuedWork();
            /* Complete the first scan before advancing the clock past its timeout. */
            dot11Status(WKNW_STATUS_SCAN_CONFIRM, &status, sizeof(status));
        } else {
            start();
            CHECK(!adapter->Wifi);
        }
        if (queuedWork) runQueuedWork();
        for (tick = 0; tick < sizeof(cases[i].Calls) / sizeof(cases[i].Calls[0]); ++tick)
            expectHangTick(cases[i].TickMs, cases[i].Calls[tick]);

        if (imageHangSeconds > 0xFFFFFFFFU / 1000) {
            CHECK(adapter->HangImageMs == 0xFFFFFFFFU);
            expectHangTick(0xFFFFFFFFU - tick * cases[i].TickMs, 0);
            /* The registered period is 705 ms beyond the marker. */
            expectHangTick(704, 0);
            expectHangTick(1, 1);
        }

        if (wifi && imageHangSeconds == 60) {
            BOOLEAN addressing;
            PWORK_QUEUE_ITEM oldWork;
            unsigned before;

            /* A long gap services one check and starts a new full period. */
            expectHangTick(180000, 1);
            expectHangTick(30000, 0);
            expectHangTick(30000, 1);

            /* A check queued before reset must retire without calling the
             * image. The first post-reset tick is due on the old schedule. */
            before = imageHangCalls;
            hangTick(60000);
            CHECK(adapter->HangWork && queuedWork);
            oldWork = queuedWork;
            queuedWork = NULL;
            resetMode = 1;
            level = DISPATCH_LEVEL;
            CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
            level = PASSIVE_LEVEL;
            resetMode = 0;
            upTime += 40000;
            NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, addressing);
            oldWork->WorkerRoutine(oldWork->Parameter);
            if (queuedWork) runQueuedWork();
            CHECK(!adapter->HangWork && imageHangCalls == before);
            expectHangTick(30000, 0);
            expectHangTick(30000, 1);

            upTime += 40000;
            Wk6Pause(adapter);
            CHECK(Wk6Restart(adapter) == WKN6_STATUS_SUCCESS);
            expectHangTick(30000, 0);
            expectHangTick(30000, 1);

            /* Complete a reset inside the image call returning the old hang. */
            resetDuringImageHang = 1;
            imageNotHung = FALSE;
            expectHangTick(60000, 1);
            CHECK(!resetDuringImageHang && !adapter->HangDetected && !adapter->HangWork);
            imageNotHung = TRUE;
            expectHangTick(30000, 0);
            expectHangTick(30000, 1);
        }
        Wk6Stop(adapter);
        CHECK(!adapter && !queuedWork);
    }
    imageHangSeconds = 7;
    imageNotHung = FALSE;
    upTime = savedTime;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}

/* An NDIS_802_11_KEY for the associated AP: pairwise, transmit, CCMP. */
static WKN6_U8 *wifiPairwiseKey(void)
{
    static WKN6_U8 key[48];
    WKN6_U32 length = 48, index = 0xC0000000U, size = 16;
    memset(key, 0, sizeof(key));
    memcpy(key, &length, 4);
    memcpy(key + 4, &index, 4);
    memcpy(key + 8, &size, 4);
    memcpy(key + 12, wifiBssid, 6);
    memset(key + 32, 0x5A, 16);
    return key;
}

/* The face's hooks in the layer (record 0115): admission, the replay and
 * the bring-up through the pump, the upper answers, a scan and its BSS
 * list, a connect and its media status, a forwarded set, a media-specific
 * indication with its data, a pump request pended and finished at
 * DISPATCH_LEVEL, and a halt with one still out. */
static VOID wifiTests(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = characteristics();
    static const WKN6_U32 replay[] = { WKN6_OID_GEN_CURRENT_PACKET_FILTER, 0x0D010704U,
        WKN6_OID_GEN_LINK_PARAMETERS, WKN6_OID_GEN_INTERRUPT_MODERATION };
    static const WKN6_U32 bringUp[] = { 0x0D010308U, 0x0D010310U, 0x0E010178U, 0x0E01017FU,
        0x0E01017DU, 0x0E010191U, 0x0E01019DU, 0x0E01019EU, 0x0E010193U, 0x0E010194U };
    WKN6_U8 b[512], mcast[6] = { 1, 0, 0x5e, 0, 0, 1 };
    WKN6_U32 value;
    unsigned count, needed, i, before, connects, allocated;

    CHECK(subscribe(&object, &c) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&object, &key) == WKN6_STATUS_SUCCESS);

    /* a mandatory bring-up request refused fails Initialize with its status */
    wifi = 2;
    wifiFailOid = 0x0D010308U;
    wifiFailStatus = 0xC0010017U;
    CHECK(wifiStart() == 0xC0010017U && !adapter && wifiLogged == 5);
    wifiFailOid = 0;
    /* an image that never completes a bring-up request: Initialize fails
     * once the bring-up's 30 seconds are spent in all, by the clock (here
     * wrapping its 32 bits on the way): a wait that returns after 20 seconds
     * does not restart them, a wait ending a millisecond early waits that
     * millisecond more, and the request is cancelled at the halt */
    {
        WKN6_U64 saved = upTime;
        upTime = 0xFFFFFFFFU - 9999;
        wifiHoldOid = 0x0D010310U;
        boundedAdvance[0] = 20000;
        boundedAdvance[1] = 9999;
        boundedAdvance[2] = 0;
        boundedWaits = 3;
        boundedWaitCount = 0;
        boundedGuard = 1;
        CHECK(wifiStart() == WKN6_STATUS_FAILURE && !adapter && wifiLogged == 6);
        boundedGuard = 0;
        CHECK(!boundedWaits && boundedWaitCount == 3 && !request && !wifiHoldOid);
        CHECK(boundedWaitAsked[0] == 30000 && boundedWaitAsked[1] == 10000 && boundedWaitAsked[2] == 1);
        /* the held request completed as the 30 seconds end: the bring-up
         * is looked at before the clock, so Initialize succeeds */
        wifiHoldOid = 0x0D010310U;
        boundedAdvance[0] = 0;
        boundedWaits = 1;
        boundedWaitCount = 0;
        boundedComplete = 1;
        boundedGuard = 1;
        CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_IDLE);
        boundedGuard = 0;
        CHECK(!boundedWaits && !boundedComplete && boundedWaitCount == 1 && boundedWaitAsked[0] == 30000);
        CHECK(wifiLogged >= 4 + 10 && wifiLog[4 + 9] == bringUp[9] && !request && !wifiHoldOid);
        Wk6Stop(adapter);
        if (queuedWork) runQueuedWork();
        CHECK(!adapter);
        upTime = saved;
    }
    /* a reset whose request succeeds but whose confirm reports a failure
     * fails Initialize with the confirm's status */
    wifiResetStatus = 0xC000009AU;
#ifdef WKN6_TRACE
    captureTrace = 1;
#endif
    CHECK(wifiStart() == 0xC000009AU && !adapter && wifiLogged == 6);
#ifdef WKN6_TRACE
    captureTrace = 0;
    CHECK(strstr(traceLog, "WKN6T: wifi pump oid=0d010310\n"
        "WKN6T: wifi face tick ms=000004d2\n") != NULL);
    {
        const char *done = strstr(traceLog, "WKN6T: wifi pump done oid=0d010310\n");
        CHECK(done && strstr(done, "WKN6T: wifi pump done oid=0d010310\n"
            "WKN6T: wifi pump done status=00000000\n"
            "WKN6T: wifi face tick ms=000004d2\n"
            "WKN6T: wifi pump elapsed ms=00000000\n") == done);
        CHECK(strstr(done + 1, "WKN6T: wifi pump done oid=0d010310\n") == NULL);
    }
#endif
    wifiResetStatus = 0;
    /* the radio turned off inside the bring-up's operation mode: the reset
     * still decides the initialize; refused, it fails with its status */
    wifiPhyOffAt = 0x0D010308U;
    wifiFailOid = 0x0D010310U;
    wifiFailStatus = 0xC0010017U;
    CHECK(wifiStart() == 0xC0010017U && !adapter && wifiLogged == 6);
    wifiFailOid = 0;
    /* taken, the adapter starts with its radio off, the bring-up whole */
    wifiPhyOffAt = 0x0D010308U;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_DOWN);
    CHECK(wifiLogged == 4 + 10 && !adapter->Wifi->Ctl.InitFailed);
    Wk6Stop(adapter);
    CHECK(!adapter);
    /* the PHYs advertised, every radio off at admission: the bring-up whole,
     * then DOWN, with no indication from the image */
    wifiPhyCount = 2;
    wifiPhysOn = 0;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_DOWN);
    CHECK(wifiLogged == 4 + 10);
    Wk6Stop(adapter);
    CHECK(!adapter);
    /* an array whose entries name another size is not read: up as before */
    wifiPhyBadSize = 1;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_IDLE &&
        !adapter->Wifi->Ctl.PhySeen[0]);
    wifiPhyBadSize = 0;
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter);
    /* both on: one PHY going off leaves the radio on; both off, down */
    wifiPhysOn = 3;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi->Ctl.State == WKNW_IDLE);
    {
        static WKN6_U8 phy[12];
        memset(phy, 0, sizeof(phy));
        phy[8] = 1;                                 /* PHY 0: hardware on, software off */
        dot11Status(0x4003000BU, phy, sizeof(phy));
        CHECK(adapter->Wifi->Ctl.State == WKNW_IDLE);
        phy[4] = 1;                                 /* PHY 1 too */
        dot11Status(0x4003000BU, phy, sizeof(phy));
        CHECK(adapter->Wifi->Ctl.State == WKNW_DOWN);
    }
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter && !queuedWork);
    wifiPhyCount = 0;
    /* the 802.11 attributes before the general ones: the same adapter */
    wifi = 3;
    imageHangSeconds = 0;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && adapter->Wifi);
    imageHangSeconds = 7;
    Wk6Stop(adapter);
    CHECK(!adapter);
    /* the 802.11 attributes with an 802.3 medium: refused */
    wifi = 4;
    CHECK(wifiStart() == WKN6_STATUS_BAD_CHARACTERISTICS && !adapter);

    /* The medium is known before the 802.11 attributes. The face owns the
     * connect status already, and the speed waits for the worker. */
    wifi = 2;
    wifiStatusBeforeAttributes = 1;
    i = statusCount;
    connects = mediaConnectCount;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter);
    CHECK(statusCount == i && adapter->Link.Connect == WKN6_MEDIA_CONNECTED);
    CHECK(adapter->StatusHead && adapter->WifiReady && queuedWork);
    runQueuedWork();
    CHECK(statusCount == i + 1 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE && !adapter->StatusHead);
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter && mediaConnectCount == connects);

    /* Without the 802.11 attributes, the queued speed dies with Initialize. */
    allocated = allocations;
    i = statusCount;
    wifiSkipAttributes = 1;
    CHECK(wifiStart() == WKN6_STATUS_BAD_CHARACTERISTICS && !adapter);
    wifiSkipAttributes = wifiStatusBeforeAttributes = 0;
    CHECK(statusCount == i);
    while (queuedWork) runQueuedWork();
    CHECK(statusCount == i && allocations == allocated);

    /* a status the image indicates inside a bring-up request goes up from
     * the worker once Initialize has marked the adapter ready, its last step, not on its stack */
    wifi = 2;
    wifiSpeedAt = 0x0D010310U;
    i = statusCount;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && !wifiSpeedAt);
    CHECK(statusCount == i && adapter->StatusHead && queuedWork);
    runQueuedWork();
    CHECK(statusCount == i + 1 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE && !adapter->StatusHead);
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter);
    /* the same with the worker run inside the bring-up request, as another
     * thread may run it before Initialize returns: still nothing before the
     * return, then the status from the worker the return queues */
    wifi = 2;
    wifiSpeedAt = 0x0D010310U;
    wifiWorkInside = 1;
    i = statusCount;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter && !wifiSpeedAt && wifiWorkInside == 2);
    wifiWorkInside = 0;
    CHECK(statusCount == i && adapter->StatusHead && adapter->WifiReady && queuedWork);
    runQueuedWork();
    CHECK(statusCount == i + 1 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE && !adapter->StatusHead);
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter);

    wifi = 2;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter);
    /* the replay, the bring-up, and the face's first scan */
    CHECK(wifiLogged == 4 + 10 + 1 && wifiLog[14] == 0x0D01030BU);
    for (i = 0; i < 4; ++i) CHECK(wifiLog[i] == replay[i]);
    for (i = 0; i < 10; ++i) CHECK(wifiLog[4 + i] == bringUp[i]);
    CHECK(adapter->Wifi->Ctl.State == WKNW_IDLE && !adapter->WifiOut && !adapter->Active && !adapter->Requests);
    CHECK(!queuedWork);

    /* the upper answers: 802.3, 1500 bytes, wireless, disconnected */
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_IN_USE, &value, 4, &count, &needed) == 0 && value == WKN6_MEDIUM_802_3);
    CHECK(lowerQuery(WKN6_OID_GEN_MAXIMUM_FRAME_SIZE, &value, 4, &count, &needed) == 0 && value == 1500);
    CHECK(lowerQuery(0x00010202U, &value, 4, &count, &needed) == 0 && value == 1);
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0 && value == 1);
    CHECK(lowerQuery(0x0D010101U, b, 6, &count, &needed) == 0xC0010011U);
    CHECK(lowerQuery(WKN6_OID_GEN_SUPPORTED_LIST, b, 4, &count, &needed) == WKN6_STATUS_BUFFER_TOO_SHORT);
    CHECK(needed > 100 && needed <= sizeof(b));
    CHECK(lowerQuery(WKN6_OID_GEN_SUPPORTED_LIST, b, needed, &count, &value) == 0 && count <= needed);
    CHECK(listed(b, count, 0x0D010102U) == 1 && listed(b, count, 0x00010202U) == 1 &&
        listed(b, count, WKN6_OID_GEN_MEDIA_CONNECT_STATUS) == 1 && listed(b, count, 0x0D010123U) == 1);
    CHECK(lowerQuery(WKN6_OID_GEN_SUPPORTED_LIST, b, count - 4, &i, &needed) == WKN6_STATUS_BUFFER_TOO_SHORT &&
        needed == count);
    CHECK(lowerQuery(0x0D0101FFU, &value, 4, &count, &needed) == 0xC0010017U);
    /* OID_GEN_STATISTICS refused as unknown: the NDIS 5 counters read zero */
    value = 7;
    CHECK(lowerQuery(0x00020101U, &value, 4, &count, &needed) == 0 && value == 0 && count == 4);
    /* the filter: the data bits only; the multicast list as the DOT11 OID */
    value = 0x00010000U;
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &value, 4, &count, &needed) == WKN6_STATUS_NOT_SUPPORTED);
    value = 0x0B;
    wifiLogged = 0;
    CHECK(lowerSet(WKN6_OID_GEN_CURRENT_PACKET_FILTER, &value, 4, &count, &needed) == 0 && count == 4);
    CHECK(lowerSet(WKN6_OID_802_3_MULTICAST_LIST, mcast, 6, &count, &needed) == 0 && count == 6);
    CHECK(wifiLogged == 2 && wifiLog[0] == WKN6_OID_GEN_CURRENT_PACKET_FILTER && wifiLog[1] == 0x0D010704U);
    CHECK(wifiLastLength == 6 && !memcmp(wifiLast, mcast, 6));

    /* a scan: the request now, the BSS list after the image's confirm (the
     * bring-up's own scan ended first: an upper scan is coalesced while one
     * of the face's is out) */
    value = 1;
    dot11Status(0x40030000U, &value, 4);
    if (queuedWork) runQueuedWork();
    value = 0x0B;
    wifiLogged = 0;
    CHECK(lowerSet(0x0D01011AU, &value, 4, &count, &needed) == 0);
    CHECK(wifiLogged == 1 && wifiLog[0] == 0x0D01030BU && wifiLastLength == 92 && get32(wifiLast + 48) == 36);
    before = statusCount;
    value = 0;
    dot11Status(0x40030000U, &value, 4);
    CHECK(queuedWork && wifiLogged == 1 && statusCount == before);
    runQueuedWork();
    CHECK(wifiLogged == 2 && wifiLog[1] == 0x0E010179U && !queuedWork);
    CHECK(statusCount == before + 1 && statusDone == statusCount && lowerStatus == MEDIA_SPECIFIC && !wifiIndBytes);
    /* an upper request made while the worker's face request is inside the
     * image goes to the image before the worker ends, with no other kick */
    wifiLogged = 0;
    wifiUpperInside = 1;
    i = setCount;
    value = 0;
    dot11Status(0x40030000U, &value, 4);
    CHECK(queuedWork);
    runQueuedWork();
    CHECK(wifiUpperStatus == WKN6_STATUS_PENDING && wifiLogged == 2 && wifiLog[0] == 0x0E010179U);
    CHECK(wifiLog[1] == WKN6_OID_GEN_CURRENT_PACKET_FILTER && setCount == i + 1 && !queuedWork);
    CHECK(!adapter->Active && !adapter->Requests);
    CHECK(lowerQuery(0x0D010217U, b, sizeof(b), &count, &needed) == 0);
    CHECK(get32(b) == 1 && !memcmp(b + 8, wifiBssid, 6) && get32(b + 16) == 7 && !memcmp(b + 20, fixtureSsid1, 7));

    /* a connect: the policy and the request, then the image's statuses. The
     * SSID set is held, outside the slot, until the connect has ended
     * (section 3.4): Wireless Zero Configuration's 2 seconds start at its
     * completion */
    wifiLogged = 0;
    memset(b, 0, 36);
    b[0] = 7;
    memcpy(b + 4, fixtureSsid1, 7);
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING);
    CHECK(setCount == i && adapter->WifiHeld && !adapter->Active && !adapter->Requests && !count);
    /* from INIT no reset leads: the policy and the connect request go,
     * whatever scan of the face's is out (section 3.4) */
    if (queuedWork) runQueuedWork();
    CHECK(wifiLogged >= 10 && wifiLog[0] == 0x0E01017CU);
    {
        unsigned k, seen = 0;
        for (k = 0; k < wifiLogged; k++) if (wifiLog[k] == 0x0E010181U) seen = 1;
        CHECK(seen);
    }
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING && setCount == i && adapter->WifiHeld);
    before = statusCount;
#ifdef WKN6_TRACE
    traceLength = 0;
    captureTrace = 1;
#endif
    dot11Status(0x40030004U, b, 8);
#ifdef WKN6_TRACE
    captureTrace = 0;
    CHECK(strstr(traceLog, "WKN6T: wifi status code=40030004\n"
        "WKN6T: wifi face tick ms=000004d2\n") != NULL);
#endif
    CHECK(!queuedWork && setCount == i);            /* still connecting: held */
    memset(b, 0, sizeof(b));
    b[0] = 0x80;
    b[1] = 1;
    memcpy(b + 4, wifiBssid, 6);
    dot11Status(0x40030002U, b, 48);
    b[52] = 1;                                      /* AuthAlgo open, UnicastCipher none: the policy asked */
    dot11Status(0x40030003U, b, 96);
    /* the media connect at the successful association, from the worker,
     * not on the image's NdisMIndicateStatusEx stack; then the held set
     * completes, after it */
    CHECK(statusCount == before && queuedWork && setCount == i && adapter->WifiHeld);
    eventsUsed = 0;
    runQueuedWork();
    CHECK(statusCount == before + 1 && lowerStatus == WKN6_STATUS_MEDIA_CONNECT && statusDone == statusCount);
    CHECK(setCount == i + 1 && lastCompletion == 0 && count == 36 && !needed && !adapter->WifiHeld);
    CHECK(!adapter->Wifi->Held && strchr(events, 'l') && strchr(events, 's') &&
        strchr(events, 'l') < strchr(events, 's'));
    memset(b + 4, 0, 8);
    /* the connection's completion: the worker reads the associated BSS's entry */
    dot11Status(0x40030005U, b, 8);
    CHECK(statusCount == before + 1 && queuedWork);
    runQueuedWork();
    CHECK(statusCount == before + 1 && wifiLog[wifiLogged - 1] == 0x0E010179U && !queuedWork);
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0 && value == 0);
    CHECK(lowerQuery(0x0D010101U, b, 6, &count, &needed) == 0 && !memcmp(b, wifiBssid, 6));
    CHECK(lowerQuery(0x0D010102U, b, 36, &count, &needed) == 0 && get32(b) == 7);
    /* the image's own link state is not the connect status */
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
    CHECK(statusCount == before + 1);

    /* a media-specific indication goes up with its data */
    memset(b, 0, 24);
    b[4] = 1;                                       /* bDefaultKeyFailure */
    failAllocation = 1;                             /* no entry: kept for the next flush */
    dot11Status(0x40030009U, b, 24);
    CHECK(statusCount == before + 1 && queuedWork);
    runQueuedWork();
    CHECK(statusCount == before + 1 && !failAllocation && adapter->Wifi->IndCount == 1);
    /* an upper request does not deliver it inline: it queues the worker */
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0);
    CHECK(statusCount == before + 1 && queuedWork);
    runQueuedWork();
    CHECK(statusCount == before + 2 && lowerStatus == MEDIA_SPECIFIC && wifiIndBytes == 20);
    CHECK(get32(wifiIndData) == 0 && get32(wifiIndData + 4) == 16 && !memcmp(wifiIndData + 8, wifiBssid, 6) &&
        get32(wifiIndData + 16) == 0x0E);
    /* an upper status callback's request reaches the image from the
     * worker, not on the image's NdisMIndicateStatusEx stack */
    before = statusCount;
    i = wifiLogged;
    statusSubmits = 1;
    dot11Status(0x40030009U, b, 24);
    CHECK(statusCount == before && queuedWork && wifiLogged == i);
    runQueuedWork();
    CHECK(statusCount == before + 1 && !statusSubmits && wifiLogged == i + 1);
    CHECK(wifiLog[i] == WKN6_OID_GEN_CURRENT_PACKET_FILTER && !queuedWork);
    /* no memory for a while: the worker ends with the indication kept
     * rather than retrying at once, and it goes up once memory is back */
    before = statusCount;
    failAllocations = 1;
    dot11Status(0x40030009U, b, 24);
    CHECK(statusCount == before && adapter->Wifi->IndCount == 1);
    value = 0;
    dot11Status(0x40030000U, &value, 4);
    CHECK(queuedWork);
    runQueuedWork();
    CHECK(!queuedWork && statusCount == before && adapter->Wifi->IndCount == 1);
    /* face work that becomes ready while the worker's flush is outside the
     * lock (here a BSS refresh marked from inside the refused allocation) is
     * issued before the worker ends, not left with no item queued */
    refreshOnFailure = adapter;
    dot11Status(0x4003000CU, b, 16);                /* the kept indication queues the worker */
    CHECK(queuedWork && !adapter->Wifi->BssRefresh);
    i = wifiLogged;
    runQueuedWork();                                /* its flush marks one, its drain issues it */
    refreshOnFailure = NULL;
    CHECK(!queuedWork && !adapter->Wifi->BssRefresh && adapter->Wifi->IndCount == 1);
    CHECK(wifiLogged == i + 1 && wifiLog[i] == 0x0E010179U);
    /* a general status queued by a request of that last drain (memory back
     * by then) goes up before the worker ends, with no other kick */
    refreshOnFailure = adapter;
    failAllocations = 1;
    wifiSpeedAt = 0x0E010179U;
    dot11Status(0x4003000CU, b, 16);
    CHECK(queuedWork);
    i = statusCount;
    runQueuedWork();
    refreshOnFailure = NULL;
    CHECK(!wifiSpeedAt && statusCount == i + 1 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE && !adapter->StatusHead);
    if (queuedWork) runQueuedWork();
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);     /* the image's link as it was */
    CHECK(statusCount == i + 1 && !queuedWork);
    before = statusCount;
    failAllocations = 1;
    dot11Status(0x4003000CU, b, 16);                /* a later status: the worker still finds none */
    CHECK(queuedWork);
    runQueuedWork();
    CHECK(!queuedWork && statusCount == before && adapter->Wifi->IndCount == 1);
    failAllocations = 0;
    dot11Status(0x4003000CU, b, 16);
    CHECK(statusCount == before && queuedWork);     /* not on the image's status stack */
    runQueuedWork();
    CHECK(statusCount == before + 1 && lowerStatus == MEDIA_SPECIFIC && !adapter->Wifi->IndCount);
    if (queuedWork) runQueuedWork();
    /* a status on another port is dropped */
    before = statusCount;
    {
        WKN6_STATUS_INDICATION ind;
        memset(&ind, 0, sizeof(ind));
        ind.Header = makeHeader(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
        ind.StatusCode = 0x40030009U;
        ind.PortNumber = 1;
        ind.StatusBuffer = b;
        ind.StatusBufferSize = 24;
        NdisMIndicateStatusEx(adapter, &ind);
    }
    CHECK(statusCount == before && !queuedWork);

    /* a forwarded set: OID_802_11_POWER_MODE Fast_PSP as the ULONG level 8 */
    value = 2;
    wifiPendNext = 1;
    i = setCount;
    CHECK(lowerSet(0x0D010216U, &value, 4, &count, &needed) == WKN6_STATUS_PENDING);
    CHECK(request && wifiLog[wifiLogged - 1] == 0x0E01017BU && wifiLastLength == 4 && get32(wifiLast) == 8);
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    request = NULL;
    CHECK(setCount == i + 1 && lastCompletion == 0 && count == 4 && !needed);
    CHECK(lowerQuery(0x0D010216U, &value, 4, &count, &needed) == 0 && value == 2);

    /* a pairwise key behind an EAPOL send still with the image (the 4-way
     * handshake's message 4) waits at the head of the queue, the drain
     * leaving it, until the send completes; then it goes from the worker.
     * With none out it goes at once; a group key never waits; a send never
     * completed lets it go at the next hang check after WK6W_KEY_WAIT_MS
     * (record 0115, section 3.6). */
    {
        WKN6_U8 key[48];
        WKN6_U32 index = 0xC0000000U, length = 16;
        BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        unsigned logged;
        memset(key, 0, sizeof(key));
        value = 48;
        memcpy(key, &value, 4);
        memcpy(key + 4, &index, 4);
        memcpy(key + 8, &length, 4);
        memcpy(key + 12, wifiBssid, 6);
        memset(key + 32, 0x5A, 16);
        /* none out: straight to the image, as on XP today */
        logged = wifiLogged;
        i = setCount;
        CHECK(lowerSet(0x0D01011DU, key, 48, &count, &needed) == 0 && count == 48);
        CHECK(wifiLogged == logged + 1 && wifiLog[logged] == 0x0E01018CU && setCount == i);
        /* one out: held */
        adapter->Wifi->EapolPending = 1;
        logged = wifiLogged;
        CHECK(lowerSet(0x0D01011DU, key, 48, &count, &needed) == WKN6_STATUS_PENDING);
        CHECK(wifiLogged == logged && setCount == i && !adapter->Active && adapter->Requests);
        if (queuedWork) runQueuedWork();
        CHECK(wifiLogged == logged && setCount == i);
        Wk6WifiEapolSettled(adapter);
        CHECK(queuedWork && !adapter->Wifi->EapolPending);
        runQueuedWork();
        CHECK(wifiLogged == logged + 1 && wifiLog[logged] == 0x0E01018CU);
        CHECK(setCount == i + 1 && lastCompletion == 0 && count == 48 && !adapter->Requests);
        /* a group key with a send out: at once */
        adapter->Wifi->EapolPending = 1;
        index = 0x80000001U;
        memcpy(key + 4, &index, 4);
        memset(key + 12, 0xFF, 6);
        logged = wifiLogged;
        CHECK(lowerSet(0x0D01011DU, key, 48, &count, &needed) == 0 && count == 48);
        CHECK(wifiLogged == logged + 1 && wifiLog[logged] == 0x0E01018BU);
        /* the pairwise key again, the send never completed */
        index = 0xC0000000U;
        memcpy(key + 4, &index, 4);
        memcpy(key + 12, wifiBssid, 6);
        logged = wifiLogged;
        i = setCount;
        CHECK(lowerSet(0x0D01011DU, key, 48, &count, &needed) == WKN6_STATUS_PENDING);
        CHECK(wifiLogged == logged && setCount == i);
        upTime += WK6W_KEY_WAIT_MS - 1;
        failAllocation = 1;                         /* no image hang check: the face's tick only */
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        CHECK(!queuedWork && wifiLogged == logged);
        upTime += 1;
        failAllocation = 1;
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        failAllocation = 0;
        CHECK(queuedWork);
        runQueuedWork();
        CHECK(wifiLogged == logged + 1 && wifiLog[logged] == 0x0E01018CU);
        CHECK(setCount == i + 1 && lastCompletion == 0 && count == 48);
        adapter->Wifi->EapolPending = 0;
        if (queuedWork) runQueuedWork();
    }

    /* the face's requests wait for a reset and go after it */
    {
        BOOLEAN addressing;
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        i = wifiLogged;
        value = 0;
        dot11Status(0x40030000U, &value, 4);
        CHECK(!queuedWork && wifiLogged == i);
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        CHECK(queuedWork);
        runQueuedWork();
        CHECK(wifiLogged == i + 1 && wifiLog[i] == 0x0E010179U);
    }

    /* a pump request pended and finished at DISPATCH_LEVEL: after the
     * associated-only cache ages, an upper scan is due once its quiet
     * seconds have passed (on the next call that reads the clock) */
    upTime += 600001;
    CHECK(lowerSet(0x0D01011AU, &value, 4, &count, &needed) == 0 && !request);
    upTime += 6000;
    wifiPendNext = 1;
#ifdef WKN6_TRACE
    traceLength = 0;
    traceTick = 0xFFFFFFF8U;
    captureTrace = 1;
#endif
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0);
    CHECK(request && adapter->WifiOut && adapter->Active);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog, "WKN6T: wifi pump oid=0d01030b\n"
        "WKN6T: wifi face tick ms=fffffff8\n") != NULL);
    CHECK(strstr(traceLog, "WKN6T: wifi pump done oid=") == NULL);
    traceTick = 4;
#endif
    level = DISPATCH_LEVEL;
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    level = PASSIVE_LEVEL;
#ifdef WKN6_TRACE
    captureTrace = 0;
    CHECK(strstr(traceLog, "WKN6T: wifi pump done oid=0d01030b\n"
        "WKN6T: wifi pump done status=00000000\n"
        "WKN6T: wifi face tick ms=00000004\n"
        "WKN6T: wifi pump elapsed ms=0000000c\n") != NULL);
    traceTick = 1234;
#endif
    request = NULL;
    CHECK(!adapter->WifiOut && !adapter->Active && !adapter->Requests && !queuedWork);

    /* a disassociate: media disconnected, the disconnect request sent */
    wifiLogged = 0;
    CHECK(lowerSet(0x0D010115U, &value, 4, &count, &needed) == 0);
    CHECK(wifiLogged == 1 && wifiLog[0] == 0x0E01018EU && queuedWork);
    runQueuedWork();                                /* the media disconnect, from the worker */
    CHECK(statusCount == before + 1 && lowerStatus == WKN6_STATUS_MEDIA_DISCONNECT);

    /* the image's link lost across its reset: the association goes with it,
     * a disconnect is sent and the SSID set is connected again */
    {
        BOOLEAN addressing;
        unsigned mark;
        memset(b, 0, 36);
        b[0] = 7;
        memcpy(b + 4, fixtureSsid1, 7);
        mark = setCount;
        CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count);
        value = 0;
        dot11Status(0x40030000U, &value, 4);           /* the scan still out confirms */
        if (queuedWork) runQueuedWork();
        CHECK(setCount == mark && adapter->WifiHeld);
        memset(b, 0, sizeof(b));
        b[0] = 0x80;
        b[1] = 1;
        memcpy(b + 4, wifiBssid, 6);
        b[52] = 1;
        dot11Status(0x40030003U, b, 96);
        memset(b + 4, 0, 8);
        dot11Status(0x40030005U, b, 8);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
        CHECK(setCount == mark + 1 && lastCompletion == 0 && !adapter->WifiHeld);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);     /* the image's own link up */
        /* a general status of a Native 802.11 adapter (here its speed) goes
         * up from the worker too, never on the image's status call */
        mark = statusCount;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 2000000, 0);
        CHECK(statusCount == mark && queuedWork);
        runQueuedWork();
        CHECK(statusCount == mark + 1 && lowerStatus == WKN6_STATUS_LINK_SPEED_CHANGE && statusDone == statusCount);
        /* a reset that keeps the link: still connected */
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_SUCCESS ||
            adapter->State.ResetPending);
        level = PASSIVE_LEVEL;
        if (adapter->State.ResetPending) NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED);
        /* a link down reported on a booked port, a short one and one with a
         * destination handle across a reset: not the default port's valid
         * report, so the association stays */
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 2);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 1);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 3);
        CHECK(!adapter->WifiLinkLost);
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && adapter->Wifi->Ctl.Associated);
        /* one whose link goes down and comes back before it settles: the
         * latest state counts, still connected */
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && adapter->Wifi->Ctl.Associated && !adapter->WifiLinkLost);
        /* one that reports the link down: disconnected, then connected again */
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
        mark = wifiLogged;
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        if (queuedWork) runQueuedWork();
        CHECK(lowerStatus == WKN6_STATUS_MEDIA_DISCONNECT && !adapter->Wifi->Ctl.Associated);
        CHECK(wifiLogged > mark && wifiLog[mark] == 0x0E01018EU && wifiLog[wifiLogged - 1] == 0x0E010181U);
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING);
        memset(b, 0, sizeof(b));
        b[0] = 0x80;
        b[1] = 1;
        memcpy(b + 4, wifiBssid, 6);
        b[52] = 1;
        dot11Status(0x40030003U, b, 96);
        memset(b + 4, 0, 8);
        dot11Status(0x40030005U, b, 8);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
        /* the image's link already down when a reset starts, and reported
         * down again across it (no transition): the association is lost,
         * and the face knows before the reset is reported complete */
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_DISCONNECTED, 0, 0);
        mark = wifiLogged;
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        CHECK(!adapter->Wifi->Ctl.Associated && !adapter->WifiLinkLost);
        if (queuedWork) runQueuedWork();
        CHECK(wifiLogged > mark && wifiLog[mark] == 0x0E01018EU && adapter->Wifi->Ctl.State == WKNW_CONNECTING);
        memset(b, 0, sizeof(b));
        b[0] = 0x80;
        b[1] = 1;
        memcpy(b + 4, wifiBssid, 6);
        b[52] = 1;
        dot11Status(0x40030003U, b, 96);
        memset(b + 4, 0, 8);
        dot11Status(0x40030005U, b, 8);
        if (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
        before = statusCount;
    }

    /* a halt with a pump request still out cancels it: age the
     * associated-only cache, then let the scan's quiet seconds pass */
    upTime += 600001;
    CHECK(lowerSet(0x0D01011AU, &value, 4, &count, &needed) == 0 && !request);
    upTime += 6000;
    wifiPendNext = 1;
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0);
    CHECK(request && adapter->WifiOut);
    /* and with a general status allocated, its worker still queued: the
     * halt frees it (the allocation balance below) */
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 0, 0);     /* the link up kept, then a speed */
    before = statusCount;
    linkStatus(WKN6_STATUS_LINK_STATE, WKN6_MEDIA_CONNECTED, 3000000, 0);
    CHECK(adapter->StatusHead && queuedWork && statusCount == before);
    /* and with an indication kept while memory is still refused */
    memset(b, 0, 24);
    failAllocations = 1;
    dot11Status(0x40030009U, b, 24);
    CHECK(adapter->Wifi->IndCount == 1);
    Wk6Stop(adapter);
    failAllocations = 0;
    /* the worker queued for the indication runs after the halt and frees itself */
    if (queuedWork) runQueuedWork();
    CHECK(!adapter && !request && !queuedWork);

    /* a held SSID set (section 3.4): aborted by a reset, never before the
     * reset settles; completed at its 15 seconds with the connect still
     * under way and the medium still disconnected; aborted by a stop */
    wifi = 2;
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter);
    if (queuedWork) runQueuedWork();
    value = 0;
    dot11Status(0x40030000U, &value, 4);           /* the first scan confirms: its list is read */
    if (queuedWork) runQueuedWork();
    memset(b, 0, 36);
    b[0] = 7;
    memcpy(b + 4, fixtureSsid1, 7);
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count);
    if (queuedWork) runQueuedWork();
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING && adapter->Wifi->Ctl.ConnectIssued && setCount == i);
    {
        BOOLEAN addressing;
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        upTime += WK6W_HOLD_MS;                     /* due by its time, but the reset aborts it */
        dot11Status(0x4003000CU, b, 16);
        /* the status was taken (the clock read), the set still held */
        CHECK(adapter->Wifi->Now == (WKNW_U32)upTime && Wk6wHeldReady(adapter->Wifi));
        CHECK(!queuedWork && setCount == i && adapter->WifiHeld);
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        CHECK(setCount == i + 1 && lastSetStatus == WKN6_STATUS_REQUEST_ABORTED);
        CHECK(!adapter->WifiHeld && !adapter->Wifi->Held);
        if (queuedWork) runQueuedWork();
    }
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count && !needed);
    if (queuedWork) runQueuedWork();
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING && setCount == i);
    /* a face request pended in the image meanwhile (a scan's list read):
     * the held set completes beside it, the slot left to it */
    value = 0;
    wifiPendNext = 1;
    dot11Status(0x40030000U, &value, 4);
    CHECK(queuedWork);
    runQueuedWork();
    CHECK(request && adapter->WifiOut && adapter->Active && setCount == i);
    /* NDIS 5's hang checks through the hold: the layer reports no hang of
     * its own for a held set (its request timeout is off for the adapter,
     * the attributes above), so nothing resets the miniport under it */
    {
        BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        unsigned k, mark;
        imageNotHung = TRUE;
        for (k = 0; k < 7; ++k) {
            upTime += 2000;                         /* 14 seconds in all, the cap not reached */
            level = DISPATCH_LEVEL;
            CHECK(!hang(adapter));
            level = PASSIVE_LEVEL;
            CHECK(queuedWork);
            mark = imageHangCalls;
            runQueuedWork();                        /* the image's own check */
            CHECK(imageHangCalls == mark + 1);
            CHECK(setCount == i && adapter->WifiHeld && !adapter->State.ResetPending && !queuedWork);
        }
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        runQueuedWork();
        imageNotHung = FALSE;
        upTime += WK6W_HOLD_MS - 1 - 7 * 2000;
    }
    dot11Status(0x4003000CU, b, 16);                /* a link quality: the clock read, not yet due */
    CHECK(!queuedWork && setCount == i);
    upTime += 1;
    dot11Status(0x4003000CU, b, 16);
    CHECK(queuedWork && setCount == i);
    runQueuedWork();
    CHECK(setCount == i + 1 && lastSetStatus == 0 && count == 36 && !adapter->WifiHeld && !adapter->Wifi->Held);
    CHECK(request && adapter->WifiOut && adapter->Active);
    NdisMOidRequestComplete(adapter, request, WKN6_STATUS_SUCCESS);
    request = NULL;
    if (queuedWork) runQueuedWork();
    CHECK(!adapter->WifiOut && !adapter->Active && setCount == i + 1);
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING);
    CHECK(lowerQuery(WKN6_OID_GEN_MEDIA_CONNECT_STATUS, &value, 4, &count, &needed) == 0 && value == 1);
    /* a hold reaching its cap with no status of the image's at all: the
     * hang check's clock alone kicks the worker */
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count);
    if (queuedWork) runQueuedWork();
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING && setCount == i);
    {
        BOOLEAN (*hang)(PVOID) = (BOOLEAN (*)(PVOID))lower.CheckForHangHandler;
        PWORK_QUEUE_ITEM hangWork;
        imageNotHung = TRUE;
        upTime += WK6W_HOLD_MS - 1;
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        /* the image's check queued, not yet run: parked, as a real queue
         * holds both items (the fake holds one) */
        CHECK(queuedWork && adapter->HangWork && setCount == i);
        hangWork = queuedWork;
        queuedWork = NULL;
        upTime += 1;
        level = DISPATCH_LEVEL;
        CHECK(!hang(adapter));
        level = PASSIVE_LEVEL;
        CHECK(queuedWork && queuedWork != hangWork && setCount == i);
        runQueuedWork();                            /* the OID worker */
        CHECK(setCount == i + 1 && lastSetStatus == 0 && count == 36 && !adapter->WifiHeld && !adapter->Wifi->Held);
        CHECK(!queuedWork);
        queuedWork = hangWork;
        runQueuedWork();                            /* the image's check */
        CHECK(!queuedWork);
        imageNotHung = FALSE;
    }
    /* no memory for the media connect's status entry while the held set is
     * due: the set stays held until the media connect has gone up */
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count);
    if (queuedWork) runQueuedWork();
    CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTING && setCount == i);
    {
        WKN6_U8 assoc[96];
        memset(assoc, 0, sizeof(assoc));
        assoc[0] = 0x80;
        assoc[1] = 1;
        memcpy(assoc + 4, wifiBssid, 6);
        assoc[52] = 1;
        failAllocations = 1;
        dot11Status(0x40030003U, assoc, 96);        /* connected: the media connect queued */
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && adapter->Wifi->IndCount && queuedWork);
        runQueuedWork();
        CHECK(adapter->WifiHeld && setCount == i && adapter->Wifi->IndCount && !queuedWork);
        failAllocations = 0;
        eventsUsed = 0;
        dot11Status(0x4003000CU, assoc, 16);        /* a later status: memory back */
        CHECK(queuedWork);
        runQueuedWork();
        CHECK(setCount == i + 1 && lastSetStatus == 0 && !adapter->WifiHeld && lowerStatus == WKN6_STATUS_MEDIA_CONNECT);
        CHECK(strchr(events, 'l') && strchr(events, 's') && strchr(events, 'l') < strchr(events, 's'));
    }
    /* a pairwise key parked behind an EAPOL send (record 0115, section 3.6)
     * is aborted by a reset, as any queued request is, and never reaches
     * the image, then or after the reset */
    {
        BOOLEAN addressing;
        unsigned logged = wifiLogged, k;
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED);
        adapter->Wifi->EapolPending = 1;
        i = setCount;
        CHECK(lowerSet(0x0D01011DU, wifiPairwiseKey(), 48, &count, &needed) == WKN6_STATUS_PENDING);
        if (queuedWork) runQueuedWork();
        CHECK(wifiLogged == logged && setCount == i && adapter->Requests);
        resetMode = 1;
        level = DISPATCH_LEVEL;
        CHECK(((RESET)lower.ResetHandler)(&addressing, adapter) == WKN6_STATUS_PENDING);
        level = PASSIVE_LEVEL;
        resetMode = 0;
        CHECK(setCount == i && wifiLogged == logged);   /* answered when the reset settles */
        adapter->Wifi->EapolPending = 0;
        NdisMResetComplete(adapter, WKN6_STATUS_SUCCESS, FALSE);
        CHECK(setCount == i + 1 && lastSetStatus == WKN6_STATUS_REQUEST_ABORTED);
        while (queuedWork) runQueuedWork();
        for (k = logged; k < wifiLogged; k++) CHECK(wifiLog[k] != 0x0E01018CU);
    }
    i = setCount;
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld && !count);
    if (queuedWork) runQueuedWork();
    /* the held set is dropped at the halt with no lower completion (record
     * 0119, amendment "Requests at the lower halt") */
    Wk6Stop(adapter);
    if (queuedWork) runQueuedWork();
    CHECK(!adapter && setCount == i && !queuedWork);
    /* a pairwise key parked behind an EAPOL send at a halt: dropped with no
     * lower completion, as a queued request is, never sent to the image */
    CHECK(wifiStart() == WKN6_STATUS_SUCCESS && adapter);
    if (queuedWork) runQueuedWork();
    value = 0;
    dot11Status(0x40030000U, &value, 4);           /* the first scan confirms: its list is read */
    if (queuedWork) runQueuedWork();
    memset(b, 0, 36);
    b[0] = 7;
    memcpy(b + 4, fixtureSsid1, 7);
    CHECK(lowerSet(0x0D010102U, b, 36, &count, &needed) == WKN6_STATUS_PENDING && adapter->WifiHeld);
    if (queuedWork) runQueuedWork();
    {
        WKN6_U8 assoc[96];
        unsigned logged, k;
        memset(assoc, 0, sizeof(assoc));
        assoc[0] = 0x80;
        assoc[1] = 1;
        memcpy(assoc + 4, wifiBssid, 6);
        assoc[52] = 1;
        dot11Status(0x40030003U, assoc, 96);
        while (queuedWork) runQueuedWork();
        CHECK(adapter->Wifi->Ctl.State == WKNW_CONNECTED && !adapter->WifiHeld);
        adapter->Wifi->EapolPending = 1;
        logged = wifiLogged;
        i = setCount;
        CHECK(lowerSet(0x0D01011DU, wifiPairwiseKey(), 48, &count, &needed) == WKN6_STATUS_PENDING);
        if (queuedWork) runQueuedWork();
        CHECK(wifiLogged == logged && setCount == i && adapter->Requests);
        Wk6Stop(adapter);
        while (queuedWork) runQueuedWork();
        CHECK(!adapter && setCount == i && !queuedWork);
        for (k = logged; k < wifiLogged; k++) CHECK(wifiLog[k] != 0x0E01018CU);
    }
    wifi = 0;
    Wk6RemoveDevice(&object, &key);
    NdisMDeregisterMiniportDriver(driver);
    CHECK(!allocations);
}
#endif

int main(void)
{
    WifiFixture(fixtureSsid1, 7, 1);
    object.DriverExtension = &extension;
    object.MajorFunction[IRP_MJ_PNP] = originalDispatch;
    extension.AddDevice = originalAdd;
    registrationTests();
    lifecycleTests();
    restartHaltTests();
    copiedSendDrainTest();
    hangRundownTest();
    haltOidNotificationTest();
    frameAndOptionalResetTest();
    resetRundownTest();
    characteristicsAndResetRequestTests();
    pnpEventTests();
    oidDrainTests();
    deferredReplayTest();
    deferredResetTest();
    deferredHaltTest();
#ifdef WKN6_NATIVE_WIFI
    wifiDeferredBringUpTest();
#ifdef WK_W120_THREAD_ROUTE_0150
    wifiDeferredQueryTest();
#endif
    wifiHangIntervalTest();
    eventsUsed = 0;
    wifiTests();
#endif
    CHECK(!oidIrqlViolations && timerDrains); /* every deregistration drains driver timers */
    printf("wkn6core_test: %u checks passed\n", checks);
    return 0;
}
#endif
