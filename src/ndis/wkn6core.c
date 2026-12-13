/* Kernel side of the shared NDIS 6.20 miniport layer, record 0085.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"
#include "wkn6trace.h"
#ifdef WK_W120_THREAD_ROUTE_0150
#include "wkn6sys.h"
#endif
#ifdef WKN6_NATIVE_WIFI
#include "wkn6wglue.h"
/* A route C trace build (WKN6_TRACE): the face's steps on the trace port */
#ifdef WKN6_TRACE
#define WIFI_TRACE(label, v) WK6_TRACE_VALUE("wifi " label, v)
/* the controller's state, connect flags and queue depth in one value */
#define WIFI_TRACE_CTL(w) do { if (w) WIFI_TRACE("ctl state.pending.issued.count=",     ((WKN6_U32)(w)->Ctl.State << 24) | ((WKN6_U32)((w)->Ctl.ConnectPending != 0) << 20) |     ((WKN6_U32)((w)->Ctl.ConnectIssued != 0) << 16) | (WKN6_U32)(w)->Ctl.Count); } while (0)
#else
#define WIFI_TRACE(label, v) ((void)0)
#define WIFI_TRACE_CTL(w) ((void)0)
#endif

#endif

#define WK6_TAG 0x30366b57UL
#define WK6_LOWER_50_SIZE offsetof(WKN_CHARS, CancelSendPacketsHandler)
#define WK6_DESERIALIZED 0x20UL
#define WK6_LOWER_NO_HALT_ON_SUSPEND 0x40UL
#define WK6_LOWER_SURPRISE_OK 0x80UL
#define WK6_LOWER_BUS_MASTER 0x08UL   /* NDIS_ATTRIBUTE_BUS_MASTER, record 0112 */
#define WK6_LOWER_IGNORE_REQUEST_TIMEOUT 0x02UL   /* NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT */
#define WK6_NO_MEDIUM 0xc0010019U
#define WK6_U32_MAX 0xffffffffU

#define WK6_CB(type, entry) ((type)(entry))
/* Route C's trace build supplies the OID, status, reset and pause/restart
 * trace lines; elsewhere the sites compile to nothing. */
#ifndef WK6_TRACE_PAIR
#define WK6_TRACE_PAIR(label, first, label2, second) ((void)0)
#endif
#ifndef WK6_TRACE_COUNTS
#define WK6_TRACE_COUNTS(index) 0
#endif
#ifndef WK6_INIT_ENTER
#define WK6_INIT_ENTER(name) ((void)0)
#define WK6_INIT_RESULT(name, status) ((void)0)
#define WK6_INIT_RETURN(name, value) return (value)
#endif
#ifndef WK6_TRACE_STAGE
#define WK6_TRACE_STAGE(name) ((void)0)
#endif
#ifndef WK6_TRACE_STATUS
#define WK6_TRACE_STATUS(label, value) ((void)0)
#endif
#define WK6_OID_CODE(q) ((q)->RequestType == WKN6_REQUEST_SET ? \
    (q)->Data.Set.Oid : (q)->Data.Query.Oid)
typedef WKN6_STATUS (WK6_API *OPTIONS_CB)(PVOID, PVOID);
typedef WKN6_STATUS (WK6_API *INIT_CB)(PVOID, PVOID, WK6_INIT_PARAMETERS *);
typedef WKN6_STATUS (WK6_API *PAUSE_CB)(PVOID, WK6_PAUSE_PARAMETERS *);
typedef WKN6_STATUS (WK6_API *RESTART_CB)(PVOID, WK6_RESTART_PARAMETERS *);
typedef VOID (WK6_API *ACTION_CB)(PVOID, WKN6_U32);
typedef VOID (WK6_API *UNLOAD_CB)(PDRIVER_OBJECT);
typedef VOID (WK6_API *PNP_CB)(PVOID, WK6_DEVICE_PNP_EVENT *);
typedef VOID (WK6_API *CANCEL_CB)(PVOID, PVOID);
typedef BOOLEAN (WK6_API *HANG_CB)(PVOID);
typedef WKN6_STATUS (WK6_API *RESET_CB)(PVOID, PBOOLEAN);
typedef WKN6_STATUS (WK6_API *OID_CB)(PVOID, WKN6_OID_REQUEST *);

struct WK6_REQUEST {
    WK6_REQUEST *Next;
    WKN6_OID_REQUEST Lower;
    WKN6_OID_TRANSACTION Transaction;
    PVOID Buffer;
    unsigned *Count, *Needed;
    WKN6_STATUS Status;
    PKEVENT ReplayDone;
    BOOLEAN Calling, Early, Completed, Retired, Internal, Cancelling, CancelIssued;
    BOOLEAN Queued, LowerPending, DiagInImage;
#ifdef WKN6_NATIVE_WIFI
    WK6W_REQUEST *Forward;              /* a Native 802.11 adapter's image request */
    BOOLEAN Forwarded, Pump;
#endif
};

typedef struct WK6_OID_WORK {
    WORK_QUEUE_ITEM Item;
    WK6_ADAPTER *Adapter;
    const WK6_BENEATH *Beneath;          /* provider of Lower, kept after detach */
    PVOID Lower;                         /* the provider's device-backed item */
    BOOLEAN Queued, Running;
} WK6_OID_WORK;

static KSPIN_LOCK lock;
static const WK6_BENEATH *beneath;
static unsigned imageLevel = WKN6_LEVEL_620;
static WK6_DRIVER *drivers;
static WK6_ADAPTER *adapters;
static WK6_DIAG_PUBLISH diagPublish;
static ULONG diagRoute;

/* Set before adapter admission. The callback belongs to the endpoint
 * owner, whose lifetime is independent of any one miniport control. */
WK6_LIBRARY void Wk6DiagBind(ULONG route, WK6_DIAG_PUBLISH publish)
{
    diagRoute = route;
    diagPublish = publish;
}

/* The caller owns the adapter and holds the core/face lock. The WDK 7.1
 * ndis.h OID request/completion paths can run at <= DISPATCH_LEVEL. Route
 * publication takes only the dispatch owner's scalar table lock. */
static void diagUpdateLocked(WK6_ADAPTER *a)
{
    if (diagPublish && !a->Removing)
        diagPublish(a, a->DiagTicket.Generation ? WK_DIAG_UPDATE : WK_DIAG_REGISTER);
}

static void diagLifeLocked(WK6_ADAPTER *a, ULONG life)
{
    a->DiagRow.Lifecycle = life;
    diagUpdateLocked(a);
}

static void diagOidSubmitLocked(WK6_ADAPTER *a, WK6_REQUEST *r)
{
    if (!diagPublish) return;
    r->DiagInImage = TRUE;
    ++a->DiagRow.OidSubmitted;
    diagUpdateLocked(a);
}

static void diagOidDoneLocked(WK6_ADAPTER *a, WK6_REQUEST *r, WKN6_STATUS status)
{
    if (!r->DiagInImage) return;
    r->DiagInImage = FALSE;
    if (status != WKN6_STATUS_SUCCESS) {
        ++a->DiagRow.OidFailed;
        diagUpdateLocked(a);
    }
}

#ifdef WKN6_NATIVE_WIFI
static WKNW_U32 wifiNow(void);

static void diagFaceLocked(WK6_ADAPTER *a)
{
    const WK6_WIFI *w = a->Wifi;
    if (!diagPublish || !w) return;
    a->DiagRow.Valid |= WK_DIAG_ASSOCIATION | WK_DIAG_SCAN_CACHE | WK_DIAG_SCAN_LINK;
    if (w->Ctl.State == WKNW_CONNECTED || w->Ctl.State == WKNW_ROAMING)
        a->DiagRow.Association = WK_DIAG_CONNECTED;
    else if (w->Ctl.State == WKNW_CONNECTING)
        a->DiagRow.Association = WK_DIAG_CONNECTING;
    else
        a->DiagRow.Association = WK_DIAG_DISCONNECTED;
    a->DiagRow.ScanCacheFresh = w->DiagScanCache;
    a->DiagRow.ScanLinkActive = w->DiagScanLink;
    diagUpdateLocked(a);
}
#endif

static ULONG WK6_API initialize(PULONG, unsigned *, unsigned *, unsigned, PVOID, PVOID);
static VOID WK6_API halt(PVOID);
static ULONG WK6_API query(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
static ULONG WK6_API set(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
static ULONG WK6_API reset(PBOOLEAN, PVOID);
static BOOLEAN WK6_API checkForHang(PVOID);
static VOID WK6_API shutdown(PVOID);
static VOID WK6_API returnPacket(PVOID, WKN_PACKET *);
static VOID WK6_API sendPackets(PVOID, WKN_PACKET **, unsigned);
static VOID settleReset(WK6_ADAPTER *, WKN6_STATUS, BOOLEAN, int);
static VOID pause(WK6_ADAPTER *);
static VOID drainOids(WK6_ADAPTER *, int workerOnly);
#ifdef WKN6_NATIVE_WIFI
static VOID wifiPumpLocked(WK6_ADAPTER *, KIRQL *);
static VOID wifiPumpFinishLocked(WK6_ADAPTER *, WK6_REQUEST *);
static int wifiFlush(WK6_ADAPTER *);
static VOID wifiKick(WK6_ADAPTER *);
static WKN6_U64 wifiUpTimeMs(void);
static VOID rearmWifiHangLocked(WK6_ADAPTER *);
static VOID wifiTick(WK6_ADAPTER *);
static int wifiKeyQueued(WK6_ADAPTER *);
static int wifiKeyParked(WK6_ADAPTER *);
static int wifiKeyWaits(WK6_ADAPTER *, WK6_REQUEST *);
static VOID drainStatus(WK6_ADAPTER *);
static int wifiWants(const WK6_ADAPTER *);
static int wifiAnswer(WK6_ADAPTER *, WK6_REQUEST *, WKN6_STATUS *);
static int wifiStatus(WK6_ADAPTER *, const WKN6_STATUS_INDICATION *);
static WKN6_STATUS wifiBringUp(WK6_ADAPTER *);
static int wifiHeldDue(const WK6_ADAPTER *);
static int wifiHeldComplete(WK6_ADAPTER *, KIRQL);
#endif

static VOID copyBytes(PVOID to, const VOID *from, size_t size)
{
    UCHAR *d = to;
    const UCHAR *s = from;
    while (size--) *d++ = *s++;
}

static VOID clearBytes(PVOID to, size_t size)
{
    UCHAR *d = to;
    while (size--) *d++ = 0;
}

static PVOID allocate(size_t size)
{
    PVOID p = ExAllocatePoolWithTag(NonPagedPool, size, WK6_TAG);
    if (p) clearBytes(p, size);
    return p;
}

static VOID release(PVOID p)
{
    if (p) ExFreePool(p);
}

static VOID releaseOidWork(WK6_OID_WORK *work)
{
    if (work && work->Lower) work->Beneath->FreeCoreWork(work->Lower);
    release(work);
}

static VOID header(WKN6_OBJECT_HEADER *h, WKN6_U8 type, size_t size)
{
    h->Type = type;
    h->Revision = 1;
    h->Size = (WKN6_U16)size;
}

static int valid(const WKN6_OBJECT_HEADER *h, unsigned revision, size_t size)
{
    return h->Revision == revision && h->Size >= size;
}

WK6_LIBRARY VOID Wk6Lock(KIRQL *irql)
{
    KeAcquireSpinLock(&lock, irql);
}

WK6_LIBRARY VOID Wk6Unlock(KIRQL irql)
{
    KeReleaseSpinLock(&lock, irql);
}

WK6_LIBRARY VOID Wk6ChangedLocked(WK6_ADAPTER *a)
{
    KeSetEvent(&a->Changed, IO_NO_INCREMENT, FALSE);
}

static VOID waitChanged(KEVENT *event, KIRQL *irql)
{
    WK6_TRACE_STAGE("wait for a change");
    KeClearEvent(event);
    Wk6Unlock(*irql);
    KeWaitForSingleObject(event, Executive, KernelMode, FALSE, NULL);
    Wk6Lock(irql);
}

static WK6_DRIVER *findDriver(PVOID key, int byObject)
{
    WK6_DRIVER *d;
    for (d = drivers; d; d = d->Next)
        if ((byObject ? (PVOID)d->Object : (PVOID)d) == key) return d;
    return NULL;
}

static WK6_DRIVER *referenceDriver(PVOID key, int byObject)
{
    WK6_DRIVER *d;
    KIRQL irql;
    Wk6Lock(&irql);
    d = findDriver(key, byObject);
    if (d && d->Signature == WK6_DRIVER_SIGNATURE && !d->Closing && (!byObject || d->Registered)) ++d->Refs;
    else d = NULL;
    Wk6Unlock(irql);
    return d;
}

WK6_LIBRARY WK6_DRIVER *Wk6ReferenceDriver(PVOID handle)
{
    return referenceDriver(handle, 0);
}

WK6_LIBRARY WK6_DRIVER *Wk6ReferenceDriverObject(PDRIVER_OBJECT object)
{
    return referenceDriver(object, 1);
}

WK6_LIBRARY VOID Wk6ReleaseDriver(WK6_DRIVER *d)
{
    KIRQL irql;
    Wk6Lock(&irql);
    --d->Refs;
    KeSetEvent(&d->Changed, IO_NO_INCREMENT, FALSE);
    Wk6Unlock(irql);
}

WK6_LIBRARY WK6_ADAPTER *Wk6ReferenceAdapter(PVOID handle)
{
    WK6_ADAPTER *a;
    KIRQL irql;
    Wk6Lock(&irql);
    for (a = adapters; a; a = a->Next)
        if ((PVOID)a == handle && a->Signature == WK6_ADAPTER_SIGNATURE) {
            ++a->Refs;
            break;
        }
    Wk6Unlock(irql);
    return a;
}

WK6_LIBRARY VOID Wk6ReleaseAdapter(WK6_ADAPTER *a)
{
    KIRQL irql;
    Wk6Lock(&irql);
    --a->Refs;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMConfigMSIXTableEntry(PVOID handle,
    const WK6_MSIX_PARAMETERS *parameters)
{
    WK6_ADAPTER *a;
    WKN6_STATUS status;
    /* No routed adapter is granted an MSI-X table. Recognize the miniport
     * even during InitializeEx, before it has registered an interrupt. */
    if (!handle || !parameters || parameters->Header.Type != WKN6_OBJECT_DEFAULT ||
            parameters->Header.Revision != 1 || parameters->Header.Size < WK6_SIZE_MSIX_1 ||
            parameters->ConfigOperation >= 3)
        return WKN6_STATUS_INVALID_PARAMETER;
    /* The WDK 8.1 ndis.h allows this call through HIGH_LEVEL. The caller
     * can have interrupted a thread holding the adapter table lock. */
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return WKN6_STATUS_NOT_SUPPORTED;
    a = Wk6ReferenceAdapter(handle);
    if (!a) return WKN6_STATUS_INVALID_PARAMETER;
    status = a->Lower ? WKN6_STATUS_NOT_SUPPORTED : WKN6_STATUS_INVALID_PARAMETER;
    Wk6ReleaseAdapter(a);
    return status;
}

static int enterImage(WK6_ADAPTER *a)
{
    KIRQL irql;
    int admitted;
    Wk6Lock(&irql);
    admitted = a->Initialized && !a->Stopping && !a->Halting;
    if (admitted) ++a->Calls;
    Wk6Unlock(irql);
    return admitted;
}

static VOID leaveImage(WK6_ADAPTER *a)
{
    KIRQL irql;
    Wk6Lock(&irql);
    --a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

WK6_LIBRARY int Wk6CanBind(const WK6_BENEATH *ops)
{
    return !drivers && ops && ops->InitializeWrapper && ops->RegisterMiniport &&
        ops->BindDriver && ops->Withdraw && ops->ResolveInitialize &&
        ops->SetAttributes && ops->RegisterShutdown && ops->DeregisterShutdown &&
        ops->IndicateStatus && ops->StatusComplete && ops->QueryComplete &&
        ops->SetComplete && ops->ResetComplete && ops->TxPoolPackets && ops->RxPoolPackets;
}

/* The lock is initialized once, by whichever first bind claims it; a
 * concurrent first bind waits until it is ready. A rebind after a stop
 * never initializes a lock that may be held. */
static volatile LONG lockClaimed, lockReady;

static VOID initLockOnce(VOID)
{
    if (InterlockedExchange((PLONG)&lockClaimed, 1) == 0) {
        KeInitializeSpinLock(&lock);
        InterlockedExchange((PLONG)&lockReady, 1);
    } else {
        while (!lockReady) {
            /* the claiming bind is initializing the lock */
        }
    }
}

WK6_LIBRARY int Wk6Bind(const WK6_BENEATH *ops)
{
    KIRQL irql;
    int bound;
    initLockOnce();
    /* The check and the publication of the route are one step under the lock. */
    Wk6Lock(&irql);
    bound = Wk6CanBind(ops);
    if (bound) beneath = ops;
    Wk6Unlock(irql);
    return bound;
}

#include "wkn6if.h"

WK6_LIBRARY VOID Wk6SetImageLevel(unsigned level)
{
    imageLevel = level;
}

static unsigned reportedLevel(void)
{
    unsigned level = beneath && beneath->ReadVersion ? beneath->ReadVersion() : 0;
    return level ? level : imageLevel;
}

WK6_LIBRARY WKN6_U32 WK6_API NdisGetVersion(void)
{
    return WkN6GetVersion(reportedLevel());
}

static VOID captureEntries(WK6_DRIVER *d)
{
    PDRIVER_OBJECT object = d->Object;
    copyBytes(d->Original.Dispatch, object->MajorFunction, sizeof(d->Original.Dispatch));
    d->Original.Unload = object->DriverUnload;
    if (object->DriverExtension) d->Original.AddDevice = object->DriverExtension->AddDevice;
}

static VOID restoreEntries(WK6_DRIVER *d)
{
    PDRIVER_OBJECT object = d->Object;
    copyBytes(object->MajorFunction, d->Original.Dispatch, sizeof(d->Original.Dispatch));
    object->DriverUnload = d->Original.Unload;
    if (object->DriverExtension) object->DriverExtension->AddDevice = d->Original.AddDevice;
}

static VOID deregister(PVOID key, int byObject)
{
    WK6_DRIVER *d, **link;
    KIRQL irql;
    Wk6Lock(&irql);
    d = findDriver(key, byObject);
    if (!d || d->Registering || d->Closing) {
        Wk6Unlock(irql);
        return;
    }
    d->Closing = TRUE;
    /* Route A PnP dispatch and AddDevice can both change the lower list.
     * Close their admission and wait before withdrawing its devices. */
    while (d->RouteCalls) waitChanged(&d->Changed, &irql);
    Wk6Unlock(irql);

    if (d->Wrapper || d->Beneath->ReleaseDriver) d->Beneath->Withdraw(d);
    if (!d->Registered) restoreEntries(d);
    /* MiniportSetOptions has the driver handle before any wrapper exists,
     * so timers and work items can hold references on every exit. */
    Wk6DrainDriverTimers(d);

    Wk6Lock(&irql);
    while (d->Refs) waitChanged(&d->Changed, &irql);
    for (link = &drivers; *link != d; link = &(*link)->Next) ;
    *link = d->Next;
    d->Signature = 0;
    Wk6Unlock(irql);
    if (d->Beneath->ReleaseDriver) d->Beneath->ReleaseDriver(d);
    release(d);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterMiniportDriver(PDRIVER_OBJECT object,
    PUNICODE_STRING path, PVOID context, const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *chars,
    PVOID *handle)
{
    WK6_DRIVER *d;
    WKN_CHARS lower;
    WKN6_STATUS status;
    KIRQL irql;
    WKN6_U8 effectiveMinor;
    size_t size;
    unsigned revision;
    if (!handle) return WKN6_STATUS_INVALID_DATA;
    *handle = NULL;
    status = WkN6CheckCharacteristics(chars, &effectiveMinor);
    if (status != WKN6_STATUS_SUCCESS) return status;
    if (!object || !beneath) return WKN6_STATUS_FAILURE;
    d = allocate(sizeof(*d));
    if (!d) return WKN6_STATUS_RESOURCES;
    KeInitializeEvent(&d->Changed, NotificationEvent, FALSE);
    d->Signature = WK6_DRIVER_SIGNATURE;
    d->Object = object;
    d->RegistryPath = path;
    d->Context = context;
    d->Beneath = beneath;
    d->Registering = TRUE;
    /* A downgraded miniport only supplies the effective revision's prefix. */
    revision = effectiveMinor < 80 ? 2 : 3;
    if (chars->Header.Revision < revision) revision = chars->Header.Revision;
    size = WkN6CharacteristicsSize(revision);
    if (size > chars->Header.Size) size = chars->Header.Size;
    copyBytes(&d->Chars, chars, size);
    d->Chars.MinorNdisVersion = effectiveMinor;
    captureEntries(d);

    Wk6Lock(&irql);
    if (findDriver(object, 1)) {
        Wk6Unlock(irql);
        release(d);
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    }
    d->Next = drivers;
    drivers = d;
    Wk6Unlock(irql);

    if (d->Chars.SetOptionsHandler) {
        WK6_INIT_ENTER("MiniportSetOptions");
        status = WK6_CB(OPTIONS_CB, d->Chars.SetOptionsHandler)(d, context);
        WK6_INIT_RESULT("MiniportSetOptions", status);
    }
    if (status == WKN6_STATUS_SUCCESS) {
        WK6_INIT_ENTER("NdisMInitializeWrapper");
        d->Beneath->InitializeWrapper(&d->Wrapper, object, path, NULL);
        if (!d->Wrapper) status = WKN6_STATUS_RESOURCES;
        WK6_INIT_RESULT("NdisMInitializeWrapper", status);
    }
    if (status == WKN6_STATUS_SUCCESS) {
        clearBytes(&lower, sizeof(lower));
        lower.MajorNdisVersion = 5;
        lower.InitializeHandler = (PVOID)initialize;
        lower.HaltHandler = (PVOID)halt;
        lower.QueryInformationHandler = (PVOID)query;
        lower.SetInformationHandler = (PVOID)set;
        lower.ResetHandler = (PVOID)reset;
        if (d->Chars.CheckForHangHandlerEx ||
            (d->Chars.MinorNdisVersion >= 30 && d->Chars.ResetHandlerEx && !d->Beneath->RequestReset))
            lower.CheckForHangHandler = (PVOID)checkForHang;
#ifdef WKN6_NATIVE_WIFI
        /* the face's clock ticks on every NDIS 5 hang check (record 0115,
         * section 3.7), whatever the image registers; with no image handler
         * the check reports a hang only for a reset the image asked for */
        lower.CheckForHangHandler = (PVOID)checkForHang;
#endif
        lower.ReturnPacketHandler = (PVOID)returnPacket;
        lower.SendPacketsHandler = (PVOID)sendPackets;
        WK6_INIT_ENTER("NdisMRegisterMiniport");
        status = (WKN6_STATUS)d->Beneath->RegisterMiniport(d->Wrapper, &lower, WK6_LOWER_50_SIZE);
        WK6_INIT_RESULT("NdisMRegisterMiniport", status);
    }
    if (status == WKN6_STATUS_SUCCESS) {
        WK6_INIT_ENTER("BindDriver");
        status = d->Beneath->BindDriver(d, &d->Original);
        WK6_INIT_RESULT("BindDriver", status);
    }

    Wk6Lock(&irql);
    d->RegistryPath = NULL;
    d->Registering = FALSE;
    d->Registered = status == WKN6_STATUS_SUCCESS;
    Wk6Unlock(irql);
    if (status == WKN6_STATUS_SUCCESS) *handle = d;
    else deregister(d, 0);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterMiniportDriver(PVOID handle)
{
    deregister(handle, 0);
}

WK6_LIBRARY VOID Wk6DriverEntryFailed(PDRIVER_OBJECT object)
{
    deregister(object, 1);
}

WK6_LIBRARY VOID Wk6UnloadDriver(PDRIVER_OBJECT object)
{
    WK6_DRIVER *d;
    UNLOAD_CB unload = NULL;
    KIRQL irql;
    Wk6Lock(&irql);
    d = findDriver(object, 1);
    if (d && d->Registered && !d->Closing && !d->UnloadCalled) {
        d->UnloadCalled = TRUE;
        unload = WK6_CB(UNLOAD_CB, d->Chars.UnloadHandler);
    }
    Wk6Unlock(irql);
    /* The vendor's unload may deregister synchronously. The route holds
     * the image live for the duration of this system unload call. */
    if (unload) unload(object);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisSetOptionalHandlers(PVOID handle, const WKN6_OBJECT_HEADER *options)
{
    WK6_DRIVER *d = Wk6ReferenceDriver(handle);
    WKN6_STATUS status = WKN6_STATUS_BAD_CHARACTERISTICS;
    KIRQL irql;
    if (!d) return WKN6_STATUS_INVALID_DATA;
    Wk6Lock(&irql);
    if (d->Registering && !d->Wrapper && options && options->Type == WK6_OBJECT_PNP_OPTIONS &&
        valid(options, 1, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags))) {
        copyBytes(&d->Pnp, options, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags));
        status = WKN6_STATUS_SUCCESS;
    } else if (d->Registering && !d->Wrapper && options && options->Type == WK6_OBJECT_SS &&
        d->Chars.MinorNdisVersion >= 30 && valid(options, 1, WKN6_SIZE_SS_1)) {
        /* Validate the full WDK table, including the reserved Flags slot.
         * Selective suspend is disabled, so neither handler is called. */
        status = WKN6_STATUS_SUCCESS;
    }
    Wk6Unlock(irql);
    Wk6ReleaseDriver(d);
    return status;
}

static WK6_ADAPTER *findDevice(WK6_DRIVER *d, PVOID key)
{
    WK6_ADAPTER *a;
    if (key) for (a = adapters; a; a = a->Next)
        if (a->Driver == d && a->DeviceKey == key && !a->Removing) return a;
    return NULL;
}

/* Transfer the driver's reference to the new adapter. */
static WK6_ADAPTER *newAdapter(WK6_DRIVER *d, PVOID key, PVOID lower, int adding)
{
    WK6_ADAPTER *a = allocate(sizeof(*a));
    KIRQL irql;
    if (!a) return NULL;
    a->Signature = WK6_ADAPTER_SIGNATURE;
    a->Driver = d;
    a->DeviceKey = key;
    a->Lower = lower;
    a->PnpDevice = a->Adding = adding;
    a->Refs = 1;
    WkN6StateInit(&a->State);
    KeInitializeEvent(&a->Changed, NotificationEvent, FALSE);
    Wk6Lock(&irql);
    if (findDevice(d, key) || d->Closing) {
        Wk6Unlock(irql);
        release(a);
        return NULL;
    }
    a->Next = adapters;
    adapters = a;
    a->DiagRow.Route = diagRoute;
    a->DiagRow.Provider = WK_DIAG_WKN6;
    a->DiagRow.Valid = WK_DIAG_OIDS;
    diagLifeLocked(a, adding ? WK_DIAG_STOPPED : WK_DIAG_STARTING);
    Wk6Unlock(irql);
    return a;
}

static VOID freeStatuses(WK6_ADAPTER *);

static VOID freeAdapterResources(WK6_ADAPTER *a)
{
    Wk6FreePackets(a);
    freeStatuses(a);
    releaseOidWork(a->OidWork);
    release((PVOID)a->Oids.Description);
    release((PVOID)a->Oids.ImageOids);
    release(a->Values.Multicast);
#ifdef WKN6_NATIVE_WIFI
    release(a->Wifi);
    release(a->WifiRequest);
#endif
}

static VOID drainAdapter(WK6_ADAPTER *a, int held, KIRQL *irql)
{
    a->Signature = 0;
    if (a->Hardware && a->Driver->Beneath->StopInterruptRegistration)
        a->Driver->Beneath->StopInterruptRegistration(a);
    Wk6RundownAdapterAsync(a, irql);
    while (a->Refs > (unsigned)held) waitChanged(&a->Changed, irql);
}

static VOID releaseStart(WK6_ADAPTER *a)
{
    /* Record 0112, section 3.9: after HaltHandlerEx or a failed initialize. */
    if (a->Hardware && a->Driver->Beneath->ReleaseHardware) a->Driver->Beneath->ReleaseHardware(a);
    if (a->Lower) freeAdapterResources(a);
}

static VOID freeAdapter(WK6_ADAPTER *a, int held)
{
    WK6_ADAPTER **link;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &adapters; *link != a; link = &(*link)->Next) ;
    /* Retire the ticket while still serialized with an endpoint reset.
     * References draining below must not publish into a new instance. */
    a->Removing = TRUE;
    if (diagPublish && a->DiagTicket.Generation) diagPublish(a, WK_DIAG_WITHDRAW);
    *link = a->Next;
    drainAdapter(a, held, &irql);
    Wk6Unlock(irql);

    releaseStart(a);
    if (a->Added && a->Driver->Pnp.RemoveDevice) a->Driver->Pnp.RemoveDevice(a->AddContext);
    if (held) Wk6ReleaseAdapter(a);
    Wk6ReleaseDriver(a->Driver);
    release(a);
}

static VOID endInitialize(WK6_ADAPTER *a, int held)
{
    KIRQL irql;
    WK6_TRACE_STATUS("endInitialize refs", a->Refs);
    WK6_TRACE_STATUS("endInitialize pnp device", a->PnpDevice);
    Wk6Lock(&irql);
    if (a->DiagRow.Lifecycle == WK_DIAG_STARTING) diagLifeLocked(a, WK_DIAG_FAILED);
    Wk6Unlock(irql);
    if (!a->PnpDevice) {
        freeAdapter(a, held);
        return;
    }

    Wk6Lock(&irql);
    /* Lower blocks another start until all per-start cleanup is done. */
    drainAdapter(a, held, &irql);
    Wk6Unlock(irql);

    releaseStart(a);
    Wk6Lock(&irql);
    clearBytes(&a->Lower, sizeof(*a) - offsetof(WK6_ADAPTER, Lower));
    WkN6StateInit(&a->State);
    if (held) --a->Refs;
    Wk6ChangedLocked(a);
    a->DiagRow.Valid &= WK_DIAG_OIDS;
    if (a->DiagRow.Lifecycle != WK_DIAG_FAILED) diagLifeLocked(a, WK_DIAG_STOPPED);
    else diagUpdateLocked(a);
    Wk6Unlock(irql);
}

WK6_LIBRARY WKN6_STATUS Wk6AddDevice(PDRIVER_OBJECT object, PVOID key)
{
    WK6_DRIVER *d = referenceDriver(object, 1);
    WK6_ADAPTER *a;
    KIRQL irql;
    WKN6_STATUS status;
    if (!d) return WKN6_STATUS_FAILURE;
    if (!d->Pnp.AddDevice && !d->Pnp.FilterResourceRequirements && !d->Pnp.StartDevice) {
        Wk6ReleaseDriver(d);
        return WKN6_STATUS_SUCCESS;
    }
    Wk6Lock(&irql);
    a = findDevice(d, key);
    Wk6Unlock(irql);
    if (a || !key) {
        Wk6ReleaseDriver(d);
        return WKN6_STATUS_INVALID_DATA;
    }
    a = newAdapter(d, key, NULL, 1);
    if (!a) {
        Wk6ReleaseDriver(d);
        return WKN6_STATUS_RESOURCES;
    }
    status = d->Pnp.AddDevice ? d->Pnp.AddDevice(a, d->Context) : WKN6_STATUS_SUCCESS;
    Wk6Lock(&irql);
    a->Adding = FALSE;
    a->Added = d->Pnp.AddDevice && status == WKN6_STATUS_SUCCESS;
    if (!a->Removing && status != WKN6_STATUS_SUCCESS) {
        a->Removing = TRUE;
        Wk6Unlock(irql);
        freeAdapter(a, 1);
    } else {
        if (a->Removing) status = WKN6_STATUS_FAILURE;
        Wk6Unlock(irql);
        Wk6ReleaseAdapter(a);
    }
    return status;
}

WK6_LIBRARY VOID Wk6RemoveDevice(PDRIVER_OBJECT object, PVOID key)
{
    WK6_ADAPTER *a;
    WK6_DRIVER *d;
    KIRQL irql;
    Wk6Lock(&irql);
    d = findDriver(object, 1);
    a = findDevice(d, key);
    if (a && !a->Lower) a->Removing = TRUE;
    else a = NULL;
    Wk6Unlock(irql);
    if (a) freeAdapter(a, 0);
}

WK6_LIBRARY WKN6_STATUS Wk6PnpIrp(WK6_DRIVER *d, PVOID key, PIRP irp, int start)
{
    WK6_ADAPTER *a;
    WKN6_PNP_IRP_HANDLER handler = start ? d->Pnp.StartDevice : d->Pnp.FilterResourceRequirements;
    enum WKN6_PNP_IRP_ACTION action;
    WKN6_STATUS status;
    KIRQL irql;

    Wk6Lock(&irql);
    a = findDevice(d, key);
    action = WkN6PnpIrpAction(d->Closing, a && a->PnpDevice && !a->Adding && !a->Lower && !a->PnpIrpRunning,
        handler != NULL, a && start ? &a->StartSeen : NULL);
    if (action != WKN6_PNP_IRP_CALL) {
        Wk6Unlock(irql);
        return action == WKN6_PNP_IRP_SKIP ? WKN6_STATUS_SUCCESS : WKN6_STATUS_FAILURE;
    }
    a->PnpIrpRunning = TRUE;
    ++a->Refs;
    Wk6Unlock(irql);

    status = WkN6PnpIrpStatus(handler(a->AddContext, irp));

    Wk6Lock(&irql);
    a->PnpIrpRunning = FALSE;
    if (start) WkN6PnpStartResult(&a->StartSeen, status == WKN6_STATUS_SUCCESS);
    Wk6Unlock(irql);
    Wk6ReleaseAdapter(a);
    return status;
}

WK6_LIBRARY VOID Wk6PnpStartResult(WK6_DRIVER *d, PVOID key, int succeeded)
{
    WK6_ADAPTER *a;
    KIRQL irql;
    Wk6Lock(&irql);
    a = findDevice(d, key);
    if (a) WkN6PnpStartResult(&a->StartSeen, succeeded);
    Wk6Unlock(irql);
}

static WKN6_STATUS setGeneral(WK6_ADAPTER *a, const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *g)
{
    WKN6_U32 *oids = NULL;
    WKN6_U8 *multicast = NULL;
    size_t size;
    WKN6_LINK link;
    WKN6_U32 frame;
    const WKN6_OBJECT_HEADER *pm;
    KIRQL irql;
#ifdef WKN6_NATIVE_WIFI
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES ethernet;
    BOOLEAN native = FALSE;
#endif
    if (!valid(&g->Header, 1, WKN6_SIZE_GENERAL_1) && !valid(&g->Header, 2, WKN6_SIZE_GENERAL_2))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
#ifdef WKN6_NATIVE_WIFI
    /* A Native 802.11 image is reported upward as 802.3 with a 1500-byte
     * payload and the data bits of its filters (record 0115, section 3.2);
     * its 802.11 attributes must follow before Initialize returns. */
    if (g->MediaType == WK6_MEDIUM_NATIVE_802_11) {
        copyBytes(&ethernet, g, g->Header.Revision == 1 ? WKN6_SIZE_GENERAL_1 : WKN6_SIZE_GENERAL_2);
        ethernet.MediaType = WKN6_MEDIUM_802_3;
        ethernet.MtuSize = WK6_WIFI_MTU;
        ethernet.SupportedPacketFilters &= WK6_WIFI_FILTERS;
        if (ethernet.LookaheadSize > WK6_WIFI_MTU) ethernet.LookaheadSize = WK6_WIFI_MTU;
        g = &ethernet;
        native = TRUE;
    }
#endif
    if (g->MediaType != WKN6_MEDIUM_802_3) return WK6_NO_MEDIUM;
    if (g->Header.Revision == 2 && g->PowerManagementCapabilitiesEx) {
        pm = &g->PowerManagementCapabilitiesEx->Header;
        if (pm->Type != WKN6_OBJECT_DEFAULT ||
            (!valid(pm, 1, WKN6_SIZE_PM_1) && !valid(pm, 2, WKN6_SIZE_PM_2)))
            return WKN6_STATUS_BAD_CHARACTERISTICS;
    }
    if (!g->MtuSize || g->MtuSize > WK6_U32_MAX - WKN6_ETHERNET_HEADER ||
        g->MacAddressLength != WKN6_ETHERNET_ADDRESS ||
        (g->SupportedOidListLength % sizeof(WKN6_U32)) ||
        (g->SupportedOidListLength && !g->SupportedOidList) ||
        g->MaxMulticastListSize > WK6_U32_MAX / WKN6_ETHERNET_ADDRESS ||
        !WkN6LinkInit(&link, g))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    frame = g->MtuSize + WKN6_ETHERNET_HEADER;
    if ((a->Driver->Beneath->FrameLimit && frame > a->Driver->Beneath->FrameLimit) ||
        frame > WK6_U32_MAX / a->Driver->Beneath->TxPoolPackets ||
        frame > WK6_U32_MAX / a->Driver->Beneath->RxPoolPackets)
        return WKN6_STATUS_BAD_CHARACTERISTICS;

    size = g->SupportedOidListLength;
    if (size) {
        oids = allocate(size);
        if (!oids) return WKN6_STATUS_RESOURCES;
        copyBytes(oids, g->SupportedOidList, size);
    }
    size = g->MaxMulticastListSize * WKN6_ETHERNET_ADDRESS;
    if (size) {
        multicast = allocate(size);
        if (!multicast) {
            release(oids);
            return WKN6_STATUS_RESOURCES;
        }
    }
    /* PASSIVE_LEVEL in the serialized Initialize callback. General
     * attributes are published once and become immutable before restart. */
    copyBytes(&a->General, g, g->Header.Revision == 1 ? WKN6_SIZE_GENERAL_1 : WKN6_SIZE_GENERAL_2);
    a->General.Header.Size = g->Header.Revision == 1 ? WKN6_SIZE_GENERAL_1 : WKN6_SIZE_GENERAL_2;
    a->General.SupportedOidList = oids;
    a->General.PowerManagementCapabilities = NULL;
    a->General.PowerManagementCapabilitiesEx = NULL;
    a->General.RecvScaleCapabilities = NULL;
    a->Link = link;
    a->Oids.Medium = g->MediaType;
    a->FrameSize = frame;
    a->Oids.Mtu = g->MtuSize;
    a->Oids.Lookahead = g->LookaheadSize > g->MtuSize ? g->MtuSize : g->LookaheadSize;
    a->Oids.MaxMulticast = g->MaxMulticastListSize;
    a->Oids.MacOptions = g->MacOptions;
    a->Oids.SupportedFilters = g->SupportedPacketFilters;
    a->Oids.TxSpace = frame * a->Driver->Beneath->TxPoolPackets;
    a->Oids.RxSpace = frame * a->Driver->Beneath->RxPoolPackets;
    a->Oids.MaxXmitSpeed = g->MaxXmitLinkSpeed;
    a->Oids.DriverVersion = ((WKN6_U32)a->Driver->Chars.MajorDriverVersion << 16) |
        a->Driver->Chars.MinorDriverVersion;
    copyBytes(a->Oids.Permanent, g->PermanentMacAddress, WKN6_ETHERNET_ADDRESS);
    copyBytes(a->Oids.Current, g->CurrentMacAddress, WKN6_ETHERNET_ADDRESS);
    a->Oids.ImageOids = oids;
    a->Oids.ImageOidCount = g->SupportedOidListLength / sizeof(WKN6_U32);
    WkN6OidValuesInit(&a->Values, &a->Oids, multicast, (WKN6_U32)size);
    Wk6Lock(&irql);
    a->HaveGeneral = TRUE;
#ifdef WKN6_NATIVE_WIFI
    a->NativeMedium = native;
#endif
    Wk6Unlock(irql);
    return WKN6_STATUS_SUCCESS;
}

#ifdef WKN6_NATIVE_WIFI
/* NDIS_MINIPORT_ADAPTER_NATIVE_802_11_ATTRIBUTES: admitted beside general
 * attributes of medium NdisMediumNative802_11 (in either order; Initialize
 * checks the pair), for an image that offers ExtSTA (record 0115, section
 * 3.2). The ExtSTA attributes give the PMKID cache and the infrastructure
 * unicast pairs OID_802_11_CAPABILITY names; the MAC address is taken at
 * the bring-up. */
static WKN6_STATUS setNativeWifi(WK6_ADAPTER *a, const WKN6_OBJECT_HEADER *h)
{
    const WK6_NATIVE_WIFI_ATTRIBUTES *n = (const WK6_NATIVE_WIFI_ATTRIBUTES *)h;
    const WK6_EXTSTA_ATTRIBUTES *x;
    struct WK6_WIFI *w;
    WKN6_U32 pairs;
    if ((a->HaveGeneral && !a->NativeMedium) || a->Wifi) return WK6_NO_MEDIUM;
    if (h->Revision < 1 || h->Size < WKN6_THROUGH(WK6_NATIVE_WIFI_ATTRIBUTES, ExtSTAAttributes))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    WIFI_TRACE("attributes header size=", h->Size);
    WIFI_TRACE("attributes opmode=", n->OpModeCapability);
    if (!(n->OpModeCapability & WK6_OPMODE_EXTSTA) || !n->ExtSTAAttributes) return WK6_NO_MEDIUM;
    x = n->ExtSTAAttributes;
    if (x->Header.Size < WKN6_THROUGH(WK6_EXTSTA_ATTRIBUTES, pInfraSupportedUcastAlgoPairs))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    pairs = x->pInfraSupportedUcastAlgoPairs ? x->uInfraNumSupportedUcastAlgoPairs : 0;
    w = allocate(sizeof(*w));
    if (!w) return WKN6_STATUS_RESOURCES;
    a->WifiRequest = allocate(sizeof(*a->WifiRequest));
    if (!a->WifiRequest) {
        release(w);
        return WKN6_STATUS_RESOURCES;
    }
    Wk6wInit(w, a->Oids.Current, x->uPMKIDCacheSize, x->pInfraSupportedUcastAlgoPairs, pairs);
    w->DiagScanCache = a->DiagRow.ScanCacheFresh;
    w->DiagScanLink = a->DiagRow.ScanLinkActive;
    if (n->SupportedPhyAttributes && n->NumSupportedPhys) {
        /* each PHY's radio state at admission: the radio is off only when
         * every advertised PHY is (record 0115, section 3.4) */
        int on[64];
        WKN6_U32 i, count = n->NumSupportedPhys > 64 ? 64 : n->NumSupportedPhys;
        const WKN6_U8 *phy = n->SupportedPhyAttributes;
        /* each entry's header must name the size the array is strided by;
         * an array of another form is not read */
        for (i = 0; i < count; i++, phy += WK6_PHY_ATTRIBUTES_SIZE) {
            if (phy[0] != WKN6_OBJECT_DEFAULT || (phy[2] | (phy[3] << 8)) != WK6_PHY_ATTRIBUTES_SIZE) break;
            on[i] = phy[8] && phy[9];
        }
        if (i == count) Wk6wPhys(w, count, on);
    }
    a->Wifi = w;
    WIFI_TRACE("attributes opmode=", n->OpModeCapability);
    WIFI_TRACE("attributes pairs=", pairs);
    return WKN6_STATUS_SUCCESS;
}
#endif

WK6_LIBRARY WKN6_STATUS WK6_API NdisMSetMiniportAttributes(PVOID handle, const WKN6_OBJECT_HEADER *h)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_STATUS status = WKN6_STATUS_BAD_CHARACTERISTICS;
    size_t size;
    if (!a) return WKN6_STATUS_INVALID_DATA;
    if (!h || a->State.State != WKN6_INITIALIZING) goto done;
    if (a->Adding && h->Type == WK6_OBJECT_ADD_DEVICE &&
        valid(h, 1, WKN6_THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags))) {
        a->AddContext = ((const WK6_ADD_DEVICE_ATTRIBUTES *)h)->MiniportAddDeviceContext;
        status = WKN6_STATUS_SUCCESS;
    } else if (a->Lower && h->Type == WKN6_OBJECT_ADAPTER_REGISTRATION &&
        !a->HaveRegistration &&
        (valid(h, 1, WKN6_SIZE_REGISTRATION_1) || valid(h, 2, WKN6_SIZE_REGISTRATION_2))) {
        copyBytes(&a->Registration, h, WKN6_SIZE_REGISTRATION_1);
        a->Registration.Header.Size = WKN6_SIZE_REGISTRATION_1;
        a->Context = a->Registration.MiniportAdapterContext;
        a->HaveRegistration = TRUE;
        status = WKN6_STATUS_SUCCESS;
        if ((a->Registration.AttributeFlags & WKN6_BUS_MASTER) && a->Hardware &&
            a->Driver->Beneath->BusMaster)
            a->Driver->Beneath->BusMaster(a);
    } else if (a->Lower && a->HaveRegistration) {
        switch (h->Type) {
        case WKN6_OBJECT_ADAPTER_GENERAL:
            if (!a->HaveGeneral)
                status = setGeneral(a, (const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *)h);
            break;
        case WK6_OBJECT_NATIVE_WIFI:
#ifdef WKN6_NATIVE_WIFI
            status = setNativeWifi(a, h);
#else
            status = WK6_NO_MEDIUM;
#endif
            break;
        case WK6_OBJECT_OFFLOAD:
            size = offsetof(WK6_RESTART_PARAMETERS, RestartAttributes) + 4 * sizeof(PVOID);
            if (valid(h, 1, size)) status = WKN6_STATUS_SUCCESS;
            break;
        case WK6_OBJECT_HW_ASSIST:
            if (valid(h, 1, WKN6_SIZE_HW_ASSIST_1) || valid(h, 2, WKN6_SIZE_HW_ASSIST_2) ||
                valid(h, 3, WKN6_SIZE_HW_ASSIST_3) || valid(h, 4, WKN6_SIZE_HW_ASSIST_4))
                status = WKN6_STATUS_SUCCESS;
            break;
        case WK6_OBJECT_NDK:
            if (valid(h, 1, WKN6_SIZE_NDK_1))
                status = ((const WKN6_NDK_ATTRIBUTES *)h)->Enabled ?
                    WKN6_STATUS_NOT_SUPPORTED : WKN6_STATUS_SUCCESS;
            break;
        case WK6_OBJECT_PACKET_DIRECT:
            /* WDK 10 ndis.h requires this answer when PacketDirect is unavailable. */
            if (valid(h, 1, WKN6_SIZE_PACKET_DIRECT_1)) status = WKN6_STATUS_NOT_SUPPORTED;
            break;
        }
    }
done:
    WK6_TRACE_STATUS("attributes type", h ? h->Type : 0);
    WK6_TRACE_STATUS("attributes", status);
    Wk6ReleaseAdapter(a);
    return status;
}

static VOID unlinkRequest(WK6_ADAPTER *a, WK6_REQUEST *request)
{
    WK6_REQUEST **link;
    for (link = &a->Requests; *link != request; link = &(*link)->Next) ;
    *link = request->Next;
}

static VOID finishOid(WK6_REQUEST *r)
{
    WKN6_OID_REQUEST *q = &r->Lower;
    if (q->RequestType == WKN6_REQUEST_SET) {
        *r->Count = q->Data.Set.BytesRead;
        *r->Needed = q->Data.Set.BytesNeeded;
    } else {
        *r->Count = q->Data.Query.BytesWritten;
        *r->Needed = q->Data.Query.BytesNeeded;
        if (*r->Count) copyBytes(r->Buffer, q->Data.Query.InformationBuffer, *r->Count);
    }
}

/* NDIS 5 takes request completions at DISPATCH_LEVEL, as from a DPC.
 * On the 98 family's one processor, raising before reading the halt mark
 * keeps it from being set between the read and the completion. The gap
 * NDIS.VXD leaves between letting its requester go and calling MiniportHalt
 * is NDIS.VXD's own and the bridge cannot close it. */
static VOID lowerOidComplete(WK6_ADAPTER *a, int setting, WKN6_STATUS status)
{
    KIRQL old, irql;
    BOOLEAN halted;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    Wk6Lock(&irql);
    halted = a->LowerHalted;
    Wk6Unlock(irql);
    if (halted) {
        WK6_TRACE_PAIR("oid to 5.1 dropped after halt set=", setting, "status=", status);
        KeLowerIrql(old);
        return;
    }
    WK6_TRACE_PAIR("oid to 5.1 set=", setting, "status=", status);
#ifdef WK6_TRACE_OIDS
    WK6_TRACE_PAIR("oid to 5.1 thread=", WK6_TRACE_THREAD(), "depth.cpu.irql=",
        (WK6_TRACE_DEPTH() << 16) | (WK6_TRACE_CPU() << 8) | old);
    WK6_TRACE_DEPTH_ENTER();
#endif
    if (setting) a->Driver->Beneath->SetComplete(a->Lower, status);
    else a->Driver->Beneath->QueryComplete(a->Lower, status);
#ifdef WK6_TRACE_OIDS
    WK6_TRACE_DEPTH_LEAVE();
#endif
    KeLowerIrql(old);
}

#ifdef WK6_TRACE_OIDS
static WKN6_U32 traceOidScalar(const void *data)
{
    WKN6_U32 value;
    copyBytes(&value, data, sizeof(value));
    return value;
}

#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
static VOID traceOidResult(WKN6_U32 code, int setting, const void *data,
    unsigned bytes, WKN6_STATUS status)
{
    if (status == WKN6_STATUS_PENDING) return;
    if (setting && code == WKN6_OID_GEN_CURRENT_PACKET_FILTER)
        WK6_TRACE_PAIR("oid filter complete oid=", code, "status=", status);
    if (!setting && code == WKN6_OID_GEN_MEDIA_CONNECT_STATUS) {
        WK6_TRACE_PAIR("oid media complete oid=", code, "status=", status);
        if (status == WKN6_STATUS_SUCCESS && data && bytes >= sizeof(WKN6_U32))
            WK6_TRACE_PAIR("oid media result oid=", code, "state=", traceOidScalar(data));
    }
}

static VOID traceOidRequestResult(const WK6_REQUEST *r, WKN6_STATUS status)
{
    const WKN6_OID_REQUEST *q = &r->Lower;
    if (q->RequestType == WKN6_REQUEST_SET)
        traceOidResult(q->Data.Set.Oid, 1, NULL, 0, status);
    else if (q->RequestType == WKN6_REQUEST_QUERY || q->RequestType == WKN6_REQUEST_QUERY_STATS) {
        /* Lower points into the bridge's nonpaged request allocation. */
        traceOidResult(q->Data.Query.Oid, 0, q->Data.Query.InformationBuffer,
            q->Data.Query.BytesWritten, status);
    }
}

/* Whether a nested request equals the stored value (0 differs, 1 equal,
 * 2 not stored), and its context. Lock held. */
static VOID traceNested(WK6_ADAPTER *a, WKN6_U32 oidCode, const WKN6_U8 *data,
    unsigned length, int setting, KIRQL irql)
{
    ULONG same = 2;
    unsigned i;
    if (setting && oidCode == WKN6_OID_GEN_CURRENT_PACKET_FILTER && length == sizeof(WKN6_U32))
        same = traceOidScalar(data) == a->Values.Filter;
    else if (setting && oidCode == WKN6_OID_GEN_CURRENT_LOOKAHEAD && length == sizeof(WKN6_U32))
        same = traceOidScalar(data) == a->Values.Lookahead;
    else if (setting && oidCode == WKN6_OID_802_3_MULTICAST_LIST) {
        same = length == a->Values.MulticastBytes;
        for (i = 0; same && i < length; ++i) same = data[i] == a->Values.Multicast[i];
    }
    WK6_TRACE_PAIR("oid nested oid=", oidCode, "set.length=", ((ULONG)setting << 24) | length);
    WK6_TRACE_PAIR("oid nested same=", same, "stored.filter.bytes=",
        (a->Values.Filter << 16) | (a->Values.MulticastBytes & 0xffffU));
    WK6_TRACE_PAIR("oid nested thread=", WK6_TRACE_THREAD(), "depth.cpu.irql=",
        (WK6_TRACE_DEPTH() << 16) | (WK6_TRACE_CPU() << 8) | irql);
}
#endif
#endif

/* Lower OID completions carry no request ID. Deliver an already
 * claimed completion before publishing a reset that can replace its OID. */
static VOID notifyOid(WK6_ADAPTER *a, int setting, WKN6_STATUS status)
{
    KIRQL irql;
    BOOLEAN addressing = FALSE;
    int resetReady;
    lowerOidComplete(a, setting, status);
    Wk6Lock(&irql);
    resetReady = !--a->OidNotifying && a->ResetDeferred;
    if (resetReady) {
        a->ResetDeferred = FALSE;
        status = a->ResetStatus;
        addressing = a->ResetAddressing;
    }
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    if (resetReady) settleReset(a, status, addressing, 1);
}

#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
#define WIFI_TRACE_FILTER_STATUS(a, set, oid, status) do { \
    if ((a)->Wifi && (set) && (oid) == WKN6_OID_GEN_CURRENT_PACKET_FILTER && \
            (status) != WKN6_STATUS_PENDING) \
        WIFI_TRACE("packet filter set status=", status); \
} while (0)
#else
#define WIFI_TRACE_FILTER_STATUS(a, set, oid, status) ((void)0)
#endif

static VOID completeOidLocked(WK6_ADAPTER *a, WK6_REQUEST *r, WKN6_STATUS status)
{
    diagOidDoneLocked(a, r, status);
    if (a->Active == r) {
        WkN6OidComplete(&a->State, &r->Lower, status);
        a->Active = NULL;
    }
    r->Completed = TRUE;
    if (r->ReplayDone && !r->Cancelling) KeSetEvent(r->ReplayDone, IO_NO_INCREMENT, FALSE);
    r->Status = status;
#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
    if (r->Forwarded && r->Forward->Upper == WK6W_OID_802_11_ADD_KEY)
        WIFI_TRACE("image add key status=", status);
#endif
    if (!r->Internal && !r->Retired) {
#ifdef WKN6_NATIVE_WIFI
        if (r->Forwarded) {
            /* the face's DOT11 request done: the upper set's answer */
            WKN6_U32 done, needed;
            r->Status = Wk6wForwardDone(a->Wifi, r->Forward, status, &done, &needed);
            diagFaceLocked(a);
            r->Lower.Data.Set.BytesRead = done;
            r->Lower.Data.Set.BytesNeeded = needed;
        } else {
            /* A Native 802.11 image keeps its counters in OID_DOT11_STATISTICS
             * and may refuse OID_GEN_STATISTICS as an unknown OID (the
             * RTL8821CU's on XP): the NDIS 5 counters then read zero, as for
             * an image that does not support it. */
            if (a->Wifi && r->Transaction.CounterOid && status == WK6W_INVALID_OID)
                status = WKN6_STATUS_NOT_SUPPORTED;
            r->Status = WkN6OidFinish(&a->Values, &r->Lower, &r->Transaction, status);
        }
#else
        r->Status = WkN6OidFinish(&a->Values, &r->Lower, &r->Transaction, status);
#endif
        /* after the lower halt the requester's buffer and counts may be
         * gone with it: nothing is written there */
        if (!a->LowerHalted) finishOid(r);
    }
    Wk6ChangedLocked(a);
}

/* Image-owned requests precede the FIFO of requests waiting for the slot. */
static WK6_REQUEST **queuedOids(WK6_ADAPTER *a)
{
    WK6_REQUEST **p = &a->Requests;
    while (*p && !(*p)->Queued) p = &(*p)->Next;
    return p;
}

/* Record 0119: the legacy Request form does not submit a DPC. */
WK6_LIBRARY WKN6_U32 WK6_API NdisMRequestDpc(PVOID interrupt, WKN6_U32 mask)
{
    (void)interrupt;
    (void)mask;
    return 0;
}

/* Record 0119: direct OIDs are never issued by the hosted layer. */
WK6_LIBRARY VOID WK6_API NdisMDirectOidRequestComplete(PVOID adapter,
    WKN6_OID_REQUEST *request, WKN6_STATUS status)
{
    (void)adapter;
    (void)request;
    if (KeGetCurrentIrql() <= DISPATCH_LEVEL && beneath && beneath->Trace)
        beneath->Trace("NdisMDirectOidRequestComplete ignored", status);
}

WK6_LIBRARY VOID WK6_API NdisMOidRequestComplete(PVOID handle, WKN6_OID_REQUEST *request,
    WKN6_STATUS status)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_REQUEST *r;
    int notify = 0, discard = 0, setting = 0;
    KIRQL irql;
    if (!a) return;
    Wk6Lock(&irql);
    for (r = a->Requests; r; r = r->Next)
        if (&r->Transaction.ImageRequest == request) break;
    WK6_TRACE_PAIR("oid done oid=", r ? WK6_OID_CODE(&r->Lower) : 0, "status=", status);
    if (r && !r->Early && !r->Completed && status != WKN6_STATUS_PENDING) {
#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
        if (r->Pump) Wk6wTracePumpComplete(a->Wifi, status);
#endif
        if (r->Calling) {
            r->Early = TRUE;
            r->Status = status;
        } else completeOidLocked(a, r, status);
        status = r->Status;
        if (!r->Calling && !r->Internal) {
            notify = !r->Retired;
            if (notify) ++a->OidNotifying;
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
            if (notify) traceOidRequestResult(r, status);
#endif
            setting = r->Lower.RequestType == WKN6_REQUEST_SET;
            if (notify) WIFI_TRACE_FILTER_STATUS(a, setting, WK6_OID_CODE(&r->Lower), status);
            if (!r->Cancelling) {
                unlinkRequest(a, r);
                discard = 1;
            }
        }
#ifdef WKN6_NATIVE_WIFI
        if (r->Pump && !r->Calling && !r->Cancelling && a->WifiOut) wifiPumpFinishLocked(a, r);
#endif
    }
    Wk6Unlock(irql);
    if (notify) notifyOid(a, setting, status);
    if (discard) release(r);
    /* Called by the image: the next request goes through the worker, never
     * back into the image from inside its own completion call. */
    drainOids(a, 1);
    Wk6ReleaseAdapter(a);
}

/* Called with the lock held and returns with it held. A PENDING result
 * leaves the request with the completion path. */
static WKN6_STATUS submitOid(WK6_ADAPTER *a, WK6_REQUEST *r, KIRQL *irql)
{
    WKN6_STATUS status = WkN6OidBegin(&a->State, &r->Lower);
    if (status != WKN6_STATUS_SUCCESS) return status;
#ifdef WKN6_NATIVE_WIFI
    if (a->Wifi ? !wifiAnswer(a, r, &status) :
#else
    if (
#endif
        !WkN6OidAnswer(&a->Oids, &a->Link, &a->Values, a->State.State,
        &r->Lower, &r->Transaction, &status)) {
        if (!a->LowerHalted) finishOid(r);
        WkN6OidComplete(&a->State, &r->Lower, status);
        return status;
    }
#ifdef WKN6_NATIVE_WIFI
    if (a->WifiHeld == r) {
        /* held by the face while its connect runs: never in the image or
         * the slot, so the face's pump keeps the slot; the worker answers
         * it (wifiHeldComplete) */
        WK6_TRACE_PAIR("oid held oid=", WK6_OID_CODE(&r->Lower), "type=", r->Lower.RequestType);
        WkN6OidComplete(&a->State, &r->Lower, WKN6_STATUS_SUCCESS);
        r->LowerPending = TRUE;
        return WKN6_STATUS_PENDING;
    }
    if (r->Forwarded && wifiKeyWaits(a, r)) {
        /* a pairwise key behind EAPOL sends still with the image: back at
         * the head of the queue, where the drain leaves it until the sends
         * complete or its wait runs out (record 0115, section 3.6) */
        WK6_TRACE_PAIR("oid key waits oid=", WK6_OID_CODE(&r->Lower), "eapol=", a->Wifi->EapolPending);
        WkN6OidComplete(&a->State, &r->Lower, WKN6_STATUS_SUCCESS);
        r->Queued = r->LowerPending = TRUE;
        r->Next = *queuedOids(a);
        *queuedOids(a) = r;
        return WKN6_STATUS_PENDING;
    }
#endif
    if (*irql != PASSIVE_LEVEL) {
        WK6_TRACE_PAIR("oid deferred oid=", WK6_OID_CODE(&r->Lower), "type=", r->Lower.RequestType);
        WkN6OidComplete(&a->State, &r->Lower, WKN6_STATUS_SUCCESS);
        r->Queued = r->LowerPending = TRUE;
        *queuedOids(a) = r;
        return WKN6_STATUS_PENDING;
    }
    WkN6SetOidRequestRevision(&r->Transaction.ImageRequest, a->Driver->Chars.MinorNdisVersion);
    r->Calling = TRUE;
    r->Next = a->Requests;
    a->Requests = a->Active = r;
    ++a->Calls;
    diagOidSubmitLocked(a, r);
    Wk6Unlock(*irql);
    WK6_TRACE_PAIR("oid call oid=", WK6_OID_CODE(&r->Lower), "type=", r->Lower.RequestType);
#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
    if (r->Forwarded) Wk6wTraceKeyRequest(r->Forward);
#endif
    status = WK6_CB(OID_CB, a->Driver->Chars.OidRequestHandler)(a->Context, &r->Transaction.ImageRequest);
    WK6_TRACE_PAIR("oid returned oid=", WK6_OID_CODE(&r->Lower), "status=", status);
    Wk6Lock(irql);
    r->Calling = FALSE;
    if (r->Early) status = r->Status;
    if (status != WKN6_STATUS_PENDING) {
        completeOidLocked(a, r, status);
        unlinkRequest(a, r);
        status = r->Retired ? WKN6_STATUS_REQUEST_ABORTED : r->Status;
    }
    --a->Calls;
    Wk6ChangedLocked(a);
    return status;
}

/* The caller owns the lock and entered it at PASSIVE_LEVEL. */
static VOID drainOidsLocked(WK6_ADAPTER *a, KIRQL *irql)
{
    WK6_REQUEST **head, *r;
    WKN6_STATUS status;
    BOOLEAN notify;
#ifdef WKN6_NATIVE_WIFI
again:
#endif
    /* after the lower halt a queued request is not even answered: its
     * requester's storage may be gone (record 0119, amendment "Requests at
     * the lower halt") */
    while (!a->Active && !a->OidNotifying && !a->State.ResetPending && !a->Stopping && !a->Halting &&
            !a->LowerHalted) {
        head = queuedOids(a);
        r = *head;
        if (!r) break;
#ifdef WKN6_NATIVE_WIFI
        if (wifiKeyParked(a)) break;
#endif
        *head = r->Next;
        r->Queued = FALSE;
        status = submitOid(a, r, irql);
        if (status == WKN6_STATUS_PENDING) break;
        notify = !r->Retired;
        if (notify) ++a->OidNotifying;
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
        if (notify) traceOidRequestResult(r, status);
#endif
        Wk6Unlock(*irql);
        if (notify) {
            WIFI_TRACE_FILTER_STATUS(a, r->Lower.RequestType == WKN6_REQUEST_SET, WK6_OID_CODE(&r->Lower), status);
            notifyOid(a, r->Lower.RequestType == WKN6_REQUEST_SET, status);
        }
        release(r);
        Wk6Lock(irql);
    }
#ifdef WKN6_NATIVE_WIFI
    /* the face's own requests take the slot when no upper request waits;
     * an upper request queued while a face request was inside the image
     * (the lock is let go around the call) is drained here, since its
     * caller found the slot busy and left it to this drain */
    if (a->Wifi) {
        wifiPumpLocked(a, irql);
        if (*irql == PASSIVE_LEVEL && *queuedOids(a) && !wifiKeyParked(a) && !a->Active && !a->OidNotifying &&
                !a->State.ResetPending && !a->Stopping && !a->Halting && !a->LowerHalted)
            goto again;
    }
#endif
}

static VOID NTAPI runOidDrain(PVOID context)
{
    WK6_OID_WORK *work = context;
    WK6_ADAPTER *a;
    KIRQL irql;

    Wk6Lock(&irql);
    a = work->Adapter;
    WK6_TRACE_PAIR("oid worker adapter=", (ULONG_PTR)a, "queued=", a ? *queuedOids(a) != NULL : 0);
    if (a) {
        work->Running = TRUE;
        drainOidsLocked(a, &irql);
#ifdef WKN6_NATIVE_WIFI
        /* the face's indications go up outside the lock; the drain runs
         * again after each delivery, in case a request finished or an upper
         * one arrived meanwhile (a kick then found this item queued and left
         * the work here). With no memory for a status entry the face's
         * indications stay queued (record 0115, section 3.7) for the next
         * flush, which every status of the image's, OID drain and upper
         * request runs, and this run only delivers what is allocated. The
         * last check and the end of the run are under one hold of the lock,
         * so nothing made ready before the item is free again is left. */
        {
            int noMemory = FALSE;
            for (;;) {
                /* nothing goes up before the lower Initialize has done its
                 * work: it marks the adapter ready as its last step before
                 * returning to NDIS, and kicks the worker again */
                if (!a->Wifi || !a->WifiReady) break;
                if (!noMemory && (a->Wifi->IndCount ||
                        (a->StatusHead && !a->StatusDraining && !a->Halting && !a->Stopping))) {
                    Wk6Unlock(irql);
                    if (!wifiFlush(a)) noMemory = TRUE;
                } else if (a->StatusHead && !a->StatusDraining && !a->Halting && !a->Stopping) {
                    a->StatusDraining = TRUE;
                    ++a->Calls;
                    Wk6Unlock(irql);
                    drainStatus(a);
                } else if (!wifiHeldComplete(a, irql)) break;
                Wk6Lock(&irql);
                drainOidsLocked(a, &irql);
            }
        }
#endif
        work->Running = work->Queued = FALSE;
        --a->Refs;
        Wk6ChangedLocked(a);
    }
    Wk6Unlock(irql);
    /* Detached by halt: the item frees itself (and the provider's item). */
    if (!a) releaseOidWork(work);
}

static VOID runOidDrainLower(PVOID context)
{
    runOidDrain(context);
}

/* A caller can drain inline at PASSIVE_LEVEL unless it is on the lower
 * Query/Set stack of a deferring route or inside an image completion.
 * NDIS 6 does not call MiniportOidRequest from inside
 * NdisMOidRequestComplete; the image may hold locks across that call. */
static VOID drainOids(WK6_ADAPTER *a, int workerOnly)
{
    WK6_OID_WORK *queue = NULL;
    KIRQL irql;

    Wk6Lock(&irql);
    if (irql == PASSIVE_LEVEL && !workerOnly) drainOidsLocked(a, &irql);
#ifdef WK6_TRACE_OIDS
    else if (*queuedOids(a))
        WK6_TRACE_PAIR("oid drain deferred active=", a->Active ? WK6_OID_CODE(&a->Active->Lower) : 0,
            "notifying.reset.worker=", ((ULONG)a->OidNotifying << 16) |
            ((ULONG)(a->State.ResetPending != 0) << 8) | (a->OidWork ? a->OidWork->Queued != 0 : 2));
#endif
    if (!a->Stopping && !a->Halting && a->OidWork && !a->OidWork->Queued &&
        (((irql != PASSIVE_LEVEL || workerOnly) && !a->Active && !a->OidNotifying && !a->State.ResetPending &&
        (*queuedOids(a)
#ifdef WKN6_NATIVE_WIFI
        || wifiWants(a)
#endif
        ))
#ifdef WKN6_NATIVE_WIFI
        /* the face's indications, and a Native 802.11 adapter's statuses,
         * go up from the worker only: never on a stack where an upper
         * callback's request could enter the image again */
        || (a->Wifi && a->WifiReady && (a->Wifi->IndCount || (a->StatusHead && !a->StatusDraining) ||
            wifiHeldDue(a)))
#endif
        )) {
        queue = a->OidWork;
        queue->Queued = TRUE;
        ++a->Refs;
    }
    Wk6Unlock(irql);
    if (queue && queue->Lower) queue->Beneath->QueueCoreWork(queue->Lower);
    else if (queue) ExQueueWorkItem(&queue->Item, DelayedWorkQueue);
}

static ULONG oid(PVOID handle, WKN6_U32 oidCode, PVOID buffer, unsigned length,
    unsigned *count, unsigned *needed, int setting)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_REQUEST *r = NULL, **tail;
    WKN6_STATUS status = WKN6_STATUS_FAILURE;
    KIRQL irql;
    PVOID data;
    size_t size = sizeof(*r) + (size_t)length;
#ifdef WKN6_NATIVE_WIFI
    size_t forwardSize = 0;
#endif
    *count = *needed = 0;
    if (!a) return status;
#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
    if (a->Wifi && setting && oidCode == WKN6_OID_GEN_CURRENT_PACKET_FILTER && buffer && length >= 4) {
        const WKN6_U8 *filter = buffer;
        WIFI_TRACE("packet filter set value=", (WKN6_U32)filter[0] | ((WKN6_U32)filter[1] << 8) |
            ((WKN6_U32)filter[2] << 16) | ((WKN6_U32)filter[3] << 24));
    }
#endif
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    WK6_TRACE_PAIR("oid legacy oid=", oidCode, "type=", setting ? WKN6_REQUEST_SET : WKN6_REQUEST_QUERY);
    if (oidCode == WKN6_OID_802_3_MULTICAST_LIST)
        WK6_TRACE_PAIR("oid multicast oid=", oidCode, "length=", length);
#endif
#ifdef WKN6_NATIVE_WIFI
    /* A Native 802.11 adapter's request carries room for the DOT11 request
     * the face may turn it into, kept as long as the image owns it. */
    if (a->Wifi) {
        forwardSize = (sizeof(WK6W_REQUEST) + 15) & ~(size_t)15;
        size += forwardSize;
    }
#endif
    if (length && !buffer) {
        status = WKN6_STATUS_INVALID_DATA;
        goto done;
    }
    if (size < length) {
        status = WKN6_STATUS_RESOURCES;
        goto done;
    }
    r = allocate(size);
    if (!r) {
        status = WKN6_STATUS_RESOURCES;
        goto done;
    }
    /* The image can cast the buffer to its OID's data type. Use the
     * naturally aligned storage past the complete request record. */
#ifdef WKN6_NATIVE_WIFI
    data = (UCHAR *)(r + 1) + forwardSize;
    if (forwardSize) r->Forward = (PVOID)(r + 1);
#else
    data = r + 1;
#endif
    if (length) copyBytes(data, buffer, length);
#ifdef WK6_TRACE_OIDS
    if (setting && oidCode == WKN6_OID_GEN_CURRENT_PACKET_FILTER && length == sizeof(WKN6_U32))
        WK6_TRACE_PAIR("oid filter set oid=", oidCode, "value=", traceOidScalar(data));
#endif
    r->Buffer = buffer;
    r->Count = count;
    r->Needed = needed;
    r->Lower.RequestType = setting ? WKN6_REQUEST_SET : WKN6_REQUEST_QUERY;
    if (setting) {
        r->Lower.Data.Set.Oid = oidCode;
        r->Lower.Data.Set.InformationBuffer = data;
        r->Lower.Data.Set.InformationBufferLength = length;
    } else {
        r->Lower.Data.Query.Oid = oidCode;
        r->Lower.Data.Query.InformationBuffer = data;
        r->Lower.Data.Query.InformationBufferLength = length;
    }

    Wk6Lock(&irql);
    if (a->State.ResetPending) {
        status = WKN6_STATUS_RESET_IN_PROGRESS;
        Wk6Unlock(irql);
        goto done;
    }
    if (a->Halting || a->Stopping) {
        Wk6Unlock(irql);
        goto done;
    }
    tail = queuedOids(a);
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    if (a->OidNotifying) traceNested(a, oidCode, data, length, setting, irql);
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
    /* 98 SE's NDIS.VXD waits 1 s for each post-initialize query before
     * halting the miniport. A local answer needs neither the image slot
     * nor a completion callback, so it is safe inside the miniport gate. */
    if (a->Driver->Beneath->DeferRequests && !setting && !*tail &&
        oidCode != WKN6_OID_GEN_SUPPORTED_LIST && a->State.State != WKN6_INITIALIZING &&
        a->State.State != WKN6_HALTING && WkN6Sys9xRoute0150Bound() &&
#ifdef WKN6_NATIVE_WIFI
        !(a->Wifi && Wk6wOwnsOid(oidCode)) &&
#endif
        !WkN6OidAnswer(&a->Oids, &a->Link, &a->Values, a->State.State,
            &r->Lower, &r->Transaction, &status)) {
        WK6_TRACE_PAIR("oid answered at once oid=", oidCode, "status=", status);
        finishOid(r);
        Wk6Unlock(irql);
        goto done;
    }
#ifdef WKN6_NATIVE_WIFI
    /* The face answers its queries from its own state and never forwards
     * one, so on the same terms its answer goes at once too. On the 98
     * family the worker that would give it runs behind the image's own
     * work items, which hold NTKERN's one worker for 0.2 to 12 s each:
     * the supplicant's BSSID query before each EAPOL send waited there, so
     * message 4 left 0.15 to 0.4 s after message 3, the AP sent message 3
     * again, and the second message 4 went out under the new pairwise key
     * (reading t2ub98bsod-98se-99). The BSSID list query stays queued: it
     * may want a scan, which only the worker starts. */
    if (a->Driver->Beneath->DeferRequests && !setting && !*tail && a->Wifi && a->WifiReady &&
        Wk6wOwnsOid(oidCode) && oidCode != WK6W_OID_802_11_BSSID_LIST &&
        a->State.State != WKN6_INITIALIZING && a->State.State != WKN6_HALTING &&
        WkN6Sys9xRoute0150Bound() && !wifiAnswer(a, r, &status)) {
        WK6_TRACE_PAIR("oid answered at once oid=", oidCode, "status=", status);
        finishOid(r);
        Wk6Unlock(irql);
        /* the face's clock moved: a scan or a timeout it made due is the
         * worker's, which only a kick queues */
        drainOids(a, 1);
        goto done;
    }
#endif
#endif
    /* 98-family NDIS can call Query/Set at PASSIVE_LEVEL while it holds
     * its miniport byte. Return PENDING before entering the image or
     * completing the request, either of which could switch threads. */
    if (a->Active || a->OidNotifying || *tail || a->Driver->Beneath->DeferRequests) {
        WK6_TRACE_PAIR("oid queued oid=", oidCode, "active=", a->Active ? WK6_OID_CODE(&a->Active->Lower) : 0);
        while (*tail) tail = &(*tail)->Next;
        r->Queued = r->LowerPending = TRUE;
        *tail = r;
        status = WKN6_STATUS_PENDING;
    } else {
        status = submitOid(a, r, &irql);
        if (status == WKN6_STATUS_PENDING && r->Retired) {
            status = WKN6_STATUS_REQUEST_ABORTED;
            r = NULL;                   /* the image still owns the request */
        }
    }
    if (status == WKN6_STATUS_PENDING) r = NULL;
    Wk6Unlock(irql);
    drainOids(a, a->Driver->Beneath->DeferRequests);
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    if (r) traceOidRequestResult(r, status);
#endif
done:
    WIFI_TRACE_FILTER_STATUS(a, setting, oidCode, status);
#if defined(WKN6_NATIVE_WIFI) && defined(WKN6_TRACE)
    if ((a->Wifi || a->NativeMedium) && status != WKN6_STATUS_SUCCESS && status != WKN6_STATUS_PENDING) {
        WIFI_TRACE("upper failure oid=", oidCode);
        WIFI_TRACE("upper failure status=", status);
    }
#endif
    release(r);
    Wk6ReleaseAdapter(a);
    return status;
}

static ULONG WK6_API query(PVOID a, ULONG code, PVOID buffer, unsigned length,
    unsigned *written, unsigned *needed)
{
    return oid(a, (WKN6_U32)code, buffer, length, written, needed, 0);
}

static ULONG WK6_API set(PVOID a, ULONG code, PVOID buffer, unsigned length,
    unsigned *read, unsigned *needed)
{
    return oid(a, (WKN6_U32)code, buffer, length, read, needed, 1);
}

static VOID replaySettings(WK6_ADAPTER *a, int first)
{
    WKN6_REPLAY cursor;
    WK6_REQUEST r;
    KEVENT done;
    KIRQL irql;
    WKN6_STATUS status;
    clearBytes(&cursor, sizeof(cursor));
    Wk6Lock(&irql);
    for (;;) {
        drainOidsLocked(a, &irql);
        while (!a->Halting && !a->Stopping && !a->LowerHalted &&
            (a->Active || a->State.ResetPending || a->OidNotifying || *queuedOids(a))) {
            waitChanged(&a->Changed, &irql);
            drainOidsLocked(a, &irql);
        }
        if (a->Halting || a->Stopping || a->LowerHalted) break;
        clearBytes(&r, sizeof(r));
        if (!WkN6ReplayNext(&cursor, &a->Oids, &a->Values, &a->Link, first, &r.Transaction.ImageRequest))
            break;
#ifdef WKN6_NATIVE_WIFI
        /* a Native 802.11 image takes its multicast list as the DOT11 OID */
        if (a->Wifi && r.Transaction.ImageRequest.Data.Set.Oid == WKN6_OID_802_3_MULTICAST_LIST)
            r.Transaction.ImageRequest.Data.Set.Oid = WKNW_OID_DOT11_MULTICAST_LIST;
#endif
        WkN6SetOidRequestRevision(&r.Transaction.ImageRequest, a->Driver->Chars.MinorNdisVersion);
        r.Lower.RequestType = WKN6_REQUEST_SET;
        if (WkN6OidBegin(&a->State, &r.Lower) != WKN6_STATUS_SUCCESS) break;
        r.Internal = r.Calling = TRUE;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        r.ReplayDone = &done;
        r.Next = a->Requests;
        a->Requests = a->Active = &r;
        ++a->Calls;
        diagOidSubmitLocked(a, &r);
        Wk6Unlock(irql);
        WK6_TRACE_PAIR("oid replay oid=", WK6_OID_CODE(&r.Transaction.ImageRequest), "type=",
            r.Transaction.ImageRequest.RequestType);
        status = WK6_CB(OID_CB, a->Driver->Chars.OidRequestHandler)(a->Context, &r.Transaction.ImageRequest);
        Wk6Lock(&irql);
        r.Calling = FALSE;
        if (r.Early) status = r.Status;
        if (status != WKN6_STATUS_PENDING) completeOidLocked(a, &r, status);
        --a->Calls;
        Wk6ChangedLocked(a);
        if (!r.Completed || r.Cancelling) {
            /* Halt may clear Changed before replay gets to wait. The final
             * notification for this request stays set. */
            Wk6Unlock(irql);
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            Wk6Lock(&irql);
        }
        unlinkRequest(a, &r);
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
        drainOids(a, 0);
        Wk6Lock(&irql);
    }
    Wk6Unlock(irql);
}

/* A reset can retire a request whose image callback is still executing.
 * Keep its private buffer and token. The lower request gets aborted with
 * zero byte counts and a late image completion never touches lower storage.
 * Active remains occupied until the image returns ownership. Requests
 * still queued belong only to the bridge and can be completed and freed. */
static VOID retireOid(WK6_ADAPTER *a)
{
    WK6_REQUEST *r, **head, *queued;
    KIRQL irql;
    int notify = 0, setting = 0;
#ifdef WKN6_NATIVE_WIFI
    WK6_REQUEST *held;
#endif
    Wk6Lock(&irql);
    r = a->Active;
    if (r && !r->Internal && !r->Retired) {
        r->Retired = TRUE;
        diagOidDoneLocked(a, r, WKN6_STATUS_REQUEST_ABORTED);
        WkN6OidComplete(&a->State, &r->Lower, WKN6_STATUS_REQUEST_ABORTED);
        notify = !r->Calling || r->LowerPending;
        setting = r->Lower.RequestType == WKN6_REQUEST_SET;
        if (notify) WIFI_TRACE_FILTER_STATUS(a, setting, WK6_OID_CODE(&r->Lower), WKN6_STATUS_REQUEST_ABORTED);
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
        if (notify) traceOidRequestResult(r, WKN6_STATUS_REQUEST_ABORTED);
#endif
    }
#ifdef WKN6_NATIVE_WIFI
    /* a held SSID set is the bridge's alone (the slot already free):
     * aborted with zero byte counts, as a queued request is */
    held = a->WifiHeld;
    if (held) {
        a->WifiHeld = NULL;
        Wk6wHeldDrop(a->Wifi);
    }
#endif
    head = queuedOids(a);
    queued = *head;
    *head = NULL;
    Wk6Unlock(irql);
    if (notify) lowerOidComplete(a, setting, WKN6_STATUS_REQUEST_ABORTED);
#ifdef WKN6_NATIVE_WIFI
    if (held) {
        WIFI_TRACE("held set aborted", 0);
        lowerOidComplete(a, 1, WKN6_STATUS_REQUEST_ABORTED);
        release(held);
    }
#endif
    while (queued) {
        r = queued;
        queued = r->Next;
        WIFI_TRACE_FILTER_STATUS(a, r->Lower.RequestType == WKN6_REQUEST_SET, WK6_OID_CODE(&r->Lower),
            WKN6_STATUS_REQUEST_ABORTED);
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
        traceOidRequestResult(r, WKN6_STATUS_REQUEST_ABORTED);
#endif
        lowerOidComplete(a, r->Lower.RequestType == WKN6_REQUEST_SET, WKN6_STATUS_REQUEST_ABORTED);
        release(r);
    }
}

static VOID cancelOids(WK6_ADAPTER *a)
{
    WK6_REQUEST *r;
    KIRQL irql;
    CANCEL_CB cancel = WK6_CB(CANCEL_CB, a->Driver->Chars.CancelOidRequestHandler);
    Wk6Lock(&irql);
    for (;;) {
        for (r = a->Requests; r && (r->CancelIssued || r->Completed); r = r->Next) ;
        if (!r || !cancel) break;
        r->CancelIssued = r->Cancelling = TRUE;
        Wk6Unlock(irql);
        cancel(a->Context, r->Transaction.ImageRequest.RequestId);
        Wk6Lock(&irql);
        r->Cancelling = FALSE;
        if (r->Completed && r->ReplayDone) KeSetEvent(r->ReplayDone, IO_NO_INCREMENT, FALSE);
#ifdef WKN6_NATIVE_WIFI
        if (r->Completed && r->Pump && a->WifiOut) wifiPumpFinishLocked(a, r);
#endif
        Wk6ChangedLocked(a);
        if (r->Completed && !r->Internal) {
            unlinkRequest(a, r);
            Wk6Unlock(irql);
            release(r);
            Wk6Lock(&irql);
        }
    }
    Wk6Unlock(irql);
}

static VOID deviceEvent(WK6_ADAPTER *a, int event, PVOID data, ULONG size)
{
    WK6_DEVICE_PNP_EVENT pnp;
    clearBytes(&pnp, sizeof(pnp));
    header(&pnp.Header, WKN6_OBJECT_DEFAULT, WKN6_THROUGH(WK6_DEVICE_PNP_EVENT, NdisReserved));
    pnp.DevicePnPEvent = event;
    pnp.InformationBuffer = data;
    pnp.InformationBufferLength = (WKN6_U32)size;
    WK6_CB(PNP_CB, a->Driver->Chars.DevicePnPEventNotifyHandler)(a->Context, &pnp);
}

static VOID surprise(WK6_ADAPTER *a, PVOID data, ULONG size)
{
    KIRQL irql;
    Wk6Lock(&irql);
    if (a->Surprise || !a->Initialized) {
        Wk6Unlock(irql);
        return;
    }
    a->Surprise = TRUE;
    a->Stopping = TRUE;
    a->SurpriseNotifying = TRUE;
    diagLifeLocked(a, WK_DIAG_STOPPING);
    ++a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
#ifdef WKN6_ROUTE_9X
    Wk6CancelDeferredReceives(a);
#endif
    deviceEvent(a, WK6_PNP_SURPRISE, data, size);
    Wk6Lock(&irql);
    a->SurpriseNotifying = FALSE;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    /* The lower withdrawal can wait for its requests before it calls Halt.
     * Upper request and packet storage remain live until the image retires it. */
    retireOid(a);
    Wk6SettleSends(a, WKN6_STATUS_REQUEST_ABORTED);
    leaveImage(a);
}

WK6_LIBRARY VOID WK6_API Wk6PnPEvent(PVOID handle, int event, PVOID data, ULONG size)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (!a) return;
    if (event == WK6_PNP_SURPRISE) surprise(a, data, size);
    else if (event != WK6_PNP_POWER_PROFILE && enterImage(a)) {
        deviceEvent(a, event, data, size);
        leaveImage(a);
    }
    Wk6ReleaseAdapter(a);
}

WK6_LIBRARY VOID WK6_API NdisMPauseComplete(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    KIRQL irql;
    if (!a) return;
    Wk6Lock(&irql);
    WK6_TRACE_PAIR("pause done state=", a->State.State, "sends=", a->State.Sends);
    if (WkN6PauseComplete(&a->State)) Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    Wk6ReleaseAdapter(a);
}

WK6_LIBRARY VOID WK6_API NdisMRestartComplete(PVOID handle, WKN6_STATUS status)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    KIRQL irql;
    if (!a) return;
    Wk6Lock(&irql);
    WK6_TRACE_PAIR("restart done state=", a->State.State, "status=", status);
    if (WkN6RestartComplete(&a->State, status)) {
        a->RestartStatus = status;
#ifdef WKN6_NATIVE_WIFI
        if (a->State.State == WKN6_RUNNING) rearmWifiHangLocked(a);
#endif
        Wk6ChangedLocked(a);
    }
    Wk6Unlock(irql);
    Wk6ReleaseAdapter(a);
}

static WKN6_STATUS restart(WK6_ADAPTER *a)
{
    WK6_RESTART_PARAMETERS parameters;
    WKN6_STATUS status;
    KIRQL irql;
    clearBytes(&parameters, sizeof(parameters));
    header(&parameters.Header, WKN6_OBJECT_DEFAULT, WKN6_THROUGH(WK6_RESTART_PARAMETERS, Flags));
    Wk6Lock(&irql);
    if (a->Stopping || a->RestartActive || !WkN6RestartBegin(&a->State)) {
        Wk6Unlock(irql);
        return WKN6_STATUS_FAILURE;
    }
    a->RestartActive = TRUE;
    Wk6Unlock(irql);
    WK6_TRACE_PAIR("restart call state=", a->State.State, "sends=", a->State.Sends);
    status = WK6_CB(RESTART_CB, a->Driver->Chars.RestartHandler)(a->Context, &parameters);
    WK6_TRACE_PAIR("Restart return status=", status, "irql=", KeGetCurrentIrql());
    if (status != WKN6_STATUS_PENDING) NdisMRestartComplete(a, status);
    Wk6Lock(&irql);
    while (a->State.State == WKN6_RESTARTING || a->State.HaltRestartPending)
        waitChanged(&a->Changed, &irql);
    status = a->Stopping ? WKN6_STATUS_FAILURE : a->RestartStatus;
    Wk6Unlock(irql);
    Wk6RestartPackets(a, status == WKN6_STATUS_SUCCESS);
    Wk6Lock(&irql);
    if (a->Stopping) status = WKN6_STATUS_FAILURE;
    WK6_TRACE_PAIR("restart result state=", a->State.State, "status=", status);
    a->RestartActive = FALSE;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    return status;
}

/* With the lock held, start a pause without waiting for ownership to
 * retire. Removal has to retire lower requests before it can wait. */
static VOID beginPause(WK6_ADAPTER *a, KIRQL *irql)
{
    WK6_PAUSE_PARAMETERS parameters;
    WKN6_STATUS status;
    if (!WkN6PauseBegin(&a->State)) return;
    a->ResetRequested = FALSE;
    ++a->Calls;
    Wk6Unlock(*irql);
#ifdef WKN6_ROUTE_9X
    Wk6CancelDeferredReceives(a);
#endif
    clearBytes(&parameters, sizeof(parameters));
    header(&parameters.Header, WKN6_OBJECT_DEFAULT, WKN6_THROUGH(WK6_PAUSE_PARAMETERS, PauseReason));
    parameters.PauseReason = WKN6_PAUSE_NDIS_INTERNAL;
    WK6_TRACE_PAIR("pause call sends=", a->State.Sends, "lists=", a->TxLists);
    status = WK6_CB(PAUSE_CB, a->Driver->Chars.PauseHandler)(a->Context, &parameters);
    if (status != WKN6_STATUS_PENDING) NdisMPauseComplete(a);
    Wk6Lock(irql);
    --a->Calls;
    Wk6ChangedLocked(a);
}

static VOID pause(WK6_ADAPTER *a)
{
    KIRQL irql;
    Wk6Lock(&irql);
    if (!a->Surprise) beginPause(a, &irql);
    while (a->State.State == WKN6_PAUSING && !a->Surprise)
        waitChanged(&a->Changed, &irql);
    Wk6Unlock(irql);
}

WK6_LIBRARY VOID Wk6Pause(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) {
        pause(a);
        Wk6ReleaseAdapter(a);
    }
}

WK6_LIBRARY WKN6_STATUS Wk6Restart(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_STATUS status = WKN6_STATUS_FAILURE;
    if (a) {
        status = restart(a);
        if (status == WKN6_STATUS_SUCCESS) replaySettings(a, 0);
        Wk6ReleaseAdapter(a);
    }
    return status;
}

/* NDIS 5 NdisMResetComplete requires DISPATCH_LEVEL. */
static VOID lowerResetComplete(WK6_ADAPTER *a, WKN6_STATUS status, BOOLEAN addressing)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    a->Driver->Beneath->ResetComplete(a->Lower, status, addressing);
    KeLowerIrql(old);
}

/* A reset is independent of the pause/restart state. Keep ResetPending
 * through retirement so a reentrant lower callback cannot start a reset
 * before all the old lower requests have been settled. */
static VOID settleReset(WK6_ADAPTER *a, WKN6_STATUS status, BOOLEAN addressing, int notify)
{
    KIRQL irql;
    int addressingReset = 0;
    WK6_TRACE_PAIR("reset done status=", status, "notify=", notify);
    retireOid(a);
    Wk6SettleSends(a, WKN6_STATUS_REQUEST_ABORTED);
    Wk6Lock(&irql);
#ifdef WKN6_NATIVE_WIFI
    /* the link lost across the reset: the face drops the association before
     * requests are admitted again or the lower layer hears of the reset */
    if (a->Wifi && a->WifiLinkLost) {
        a->WifiLinkLost = FALSE;
        Wk6wLinkLost(a->Wifi);
        diagFaceLocked(a);
    }
#endif
    WkN6ResetComplete(&a->State, status, addressing, &addressingReset);
#ifdef WKN6_NATIVE_WIFI
    rearmWifiHangLocked(a);
#endif
    a->ResetSettling = FALSE;
    /* withdrawn by route A's host, or the lower NDIS has halted the adapter
     * and waits for no reset completion either */
    if (a->ResetWithdrawn || a->LowerHalted) notify = 0;
    a->ResetWithdrawn = FALSE;
    if (notify) ++a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    if (notify) {
        lowerResetComplete(a, status, (BOOLEAN)addressingReset);
        leaveImage(a);
    }
#ifdef WKN6_NATIVE_WIFI
    wifiKick(a);                        /* the face's requests waited for the reset */
#endif
}

/* Called with the bridge lock held. A reset completed during an
 * outstanding lower OID notification is published by that notifier. */
static int claimReset(WK6_ADAPTER *a, WKN6_STATUS status, BOOLEAN addressing)
{
    a->ResetSettling = TRUE;
    if (!a->OidNotifying) return 1;
    a->ResetDeferred = TRUE;
    a->ResetStatus = status;
    a->ResetAddressing = addressing;
    return 0;
}

WK6_LIBRARY VOID WK6_API NdisMResetComplete(PVOID handle, WKN6_STATUS status, BOOLEAN addressing)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    int settle = 0;
    KIRQL irql;
    if (!a) return;
    Wk6Lock(&irql);
    if (status != WKN6_STATUS_PENDING && a->State.ResetPending && !a->ResetSettling && !a->ResetEarly) {
        if (a->ResetCalling) {
            a->ResetEarly = TRUE;
            a->ResetAddressing = addressing;
            a->ResetStatus = status;
        } else settle = claimReset(a, status, addressing);
    }
    Wk6Unlock(irql);
    if (settle) settleReset(a, status, addressing, 1);
    Wk6ReleaseAdapter(a);
}

/* Once WKNDIS has fenced its miniport loop, only completion calls can
 * reach the reset. Retire its lower half so Halt can cancel the upper half. */
WK6_LIBRARY VOID Wk6BeforeDrain(PVOID handle, BOOLEAN removed)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    BOOLEAN resetPending = FALSE;
    KIRQL irql;
    if (!a) return;
    if (removed) surprise(a, NULL, 0);
    else {
        /* The lower host waits for pending requests before it calls Halt. */
        Wk6Lock(&irql);
        a->Stopping = TRUE;
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
        pause(a);
        retireOid(a);
    }
    Wk6Lock(&irql);
    if (a->State.ResetPending && !a->ResetSettling && !a->ResetWithdrawn) {
        a->ResetWithdrawn = TRUE;
        resetPending = TRUE;
    }
    Wk6Unlock(irql);
    if (resetPending)
        lowerResetComplete(a, WKN6_STATUS_REQUEST_ABORTED, FALSE);
    Wk6ReleaseAdapter(a);
}

static ULONG WK6_API reset(PBOOLEAN addressing, PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_STATUS status = WKN6_STATUS_FAILURE;
    KIRQL irql;
    *addressing = FALSE;
    if (!a) return status;
    if (!a->Driver->Chars.ResetHandlerEx) {
        Wk6ReleaseAdapter(a);
        return WKN6_STATUS_NOT_SUPPORTED;
    }
    Wk6Lock(&irql);
    if (!a->Stopping && !a->Halting) {
        status = WkN6ResetBegin(&a->State);
        if (status == WKN6_STATUS_SUCCESS) {
            a->HangDetected = a->ResetRequested = FALSE;
            a->ResetCalling = TRUE;
            ++a->Calls;
        }
    }
    Wk6Unlock(irql);
    WK6_TRACE_PAIR("reset begin status=", status, "lists=", a->TxLists);
    if (status == WKN6_STATUS_SUCCESS) {
        status = WK6_CB(RESET_CB, a->Driver->Chars.ResetHandlerEx)(a->Context, addressing);
        Wk6Lock(&irql);
        if (a->ResetEarly) {
            status = a->ResetStatus;
            *addressing = a->ResetAddressing;
            a->ResetEarly = FALSE;
        }
        if (status != WKN6_STATUS_PENDING && !claimReset(a, status, *addressing))
            status = WKN6_STATUS_PENDING;
        a->ResetCalling = FALSE;
        Wk6Unlock(irql);
        if (status != WKN6_STATUS_PENDING) settleReset(a, status, *addressing, 0);
        leaveImage(a);
    }
    Wk6ReleaseAdapter(a);
    return status;
}

/* A request must enter through the lower reset dispatcher so the lower
 * generation, notifications and addressing replay belong to the same reset. */
WK6_LIBRARY VOID WK6_API NdisMResetMiniport(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    VOID (*requestReset)(PVOID) = NULL;
    PVOID lower = NULL;
    KIRQL irql;
    if (!a) return;
    Wk6Lock(&irql);
    if (a->Initialized && a->State.State == WKN6_RUNNING && !a->Stopping &&
        !a->Halting && !a->State.ResetPending && a->Driver->Chars.ResetHandlerEx &&
        a->Driver->Chars.MinorNdisVersion >= 30) {
        requestReset = a->Driver->Beneath->RequestReset;
        if (requestReset) lower = a->Lower;
        else a->ResetRequested = TRUE;
    }
    Wk6Unlock(irql);
    if (requestReset) requestReset(lower);
    Wk6ReleaseAdapter(a);
}

typedef struct WK6_HANG_WORK {
    WORK_QUEUE_ITEM Item;
    WK6_ADAPTER *Adapter;
    const WK6_BENEATH *Beneath;          /* provider of Lower, kept after detach */
    PVOID Lower;                         /* the provider's device-backed item */
#ifdef WKN6_NATIVE_WIFI
    BOOLEAN Superseded;                  /* the schedule was re-armed while this item was live */
#endif
} WK6_HANG_WORK;

#ifdef WKN6_NATIVE_WIFI
static VOID rearmWifiHangLocked(WK6_ADAPTER *a)
{
    if (a->Wifi && a->HangImageMs > WK6W_CLOCK_MAX_SECONDS * 1000) {
        a->HangImageAt = wifiUpTimeMs();
        if (a->HangWork) a->HangWork->Superseded = TRUE;
    }
}
#endif

static VOID releaseHangWork(WK6_HANG_WORK *work)
{
    if (work && work->Lower) work->Beneath->FreeCoreWork(work->Lower);
    release(work);
}

static VOID NTAPI runHangCheck(PVOID context)
{
    WK6_HANG_WORK *work = context;
    WK6_ADAPTER *a;
    BOOLEAN hung;
    KIRQL irql;
    Wk6Lock(&irql);
    a = work->Adapter;
    if (a) {
        if (a->Initialized && !a->Stopping && !a->Halting && !a->State.ResetPending
#ifdef WKN6_NATIVE_WIFI
            && !work->Superseded
#endif
            ) {
            ++a->Calls;
            Wk6Unlock(irql);
            hung = WK6_CB(HANG_CB, a->Driver->Chars.CheckForHangHandlerEx)(a->Context);
            Wk6Lock(&irql);
            --a->Calls;
            if (hung) WK6_TRACE_PAIR("hang reported lists=", a->TxLists, "sends=", a->State.Sends);
            if (!a->Stopping && !a->Halting && !a->State.ResetPending
#ifdef WKN6_NATIVE_WIFI
                /* A re-arm during the call makes its result stale, just as a
                 * pending reset does. */
                && !work->Superseded
#endif
                )
                a->HangDetected = hung;
        }
        a->HangWork = NULL;
        Wk6ChangedLocked(a);
    }
    Wk6Unlock(irql);
    /* Detached by halt or not: the item frees itself (and the provider's item). */
    releaseHangWork(work);
}

static VOID runHangCheckLower(PVOID context)
{
    runHangCheck(context);
}

static BOOLEAN WK6_API checkForHang(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_HANG_WORK *work = NULL;
    BOOLEAN hung = FALSE, queue = FALSE, due = TRUE;
    KIRQL irql;
    if (!a) return FALSE;
    /* The unlocked read of HangWork is a hint to avoid an allocation. */
    if (a->Driver->Chars.CheckForHangHandlerEx && !a->HangWork) work = allocate(sizeof(*work));
    /* A route that can unload (route C) queues the check on its loader's
     * device, which the I/O manager holds while the item is queued; a
     * resident route keeps the executive item. No item, no check this time. */
    if (work) {
        const WK6_BENEATH *ops = a->Driver->Beneath;
        work->Beneath = ops;
        work->Lower = NULL;
        if (ops->AllocateCoreWork && ops->QueueCoreWork && ops->FreeCoreWork) {
            work->Lower = ops->AllocateCoreWork(runHangCheckLower, work);
            if (!work->Lower) {
                release(work);
                work = NULL;
            }
        }
    }
    Wk6Lock(&irql);
    if (a->Initialized && !a->Stopping && !a->Halting && !a->State.ResetPending) {
        hung = a->HangDetected || (a->ResetRequested && a->State.State == WKN6_RUNNING);
        a->HangDetected = FALSE;
        if (work && !hung && !a->HangWork
#ifdef WKN6_NATIVE_WIFI
            && (!a->Wifi || a->WifiReady)
#endif
            ) {
#ifdef WKN6_NATIVE_WIFI
            if (a->Wifi && a->HangImageMs > WK6W_CLOCK_MAX_SECONDS * 1000) {
                WKN6_U64 now = wifiUpTimeMs();
                WKN6_U64 elapsed = now - a->HangImageAt;
                WKN6_U64 period = a->HangImageMs;
                if (period == 0xFFFFFFFFUL)
                    period = (WKN6_U64)a->Registration.CheckForHangTimeInSeconds * 1000;
                due = elapsed >= period;
                /* Keep the registered average rate across late ticks. Calls
                 * can be closer together than the interval without adding
                 * calls overall. A missed whole period starts a new schedule. */
                if (due)
                    a->HangImageAt = elapsed - period >= period ? now : a->HangImageAt + period;
            }
#endif
            if (due) {
                work->Adapter = a;
                a->HangWork = work;
                ExInitializeWorkItem(&work->Item, runHangCheck, work);
                queue = TRUE;
            }
        }
    }
    Wk6Unlock(irql);
    if (hung || !queue)
        WK6_TRACE_PAIR("hang to 5.1 hung=", hung, "pending.queued=",
            ((ULONG)(a->HangWork != NULL) << 8) | queue);
    /* Every NDIS 5.1 hang check: running counts of timer and work item
     * callbacks, send calls and send list completions (16 bits each). */
    WK6_TRACE_PAIR("tick timers.work=", (WK6_TRACE_COUNTS(0) << 16) | WK6_TRACE_COUNTS(1),
        "sends.done=", (WK6_TRACE_COUNTS(2) << 16) | WK6_TRACE_COUNTS(3));
    if (queue && work->Lower) work->Beneath->QueueCoreWork(work->Lower);
    else if (queue) ExQueueWorkItem(&work->Item, DelayedWorkQueue);
    else releaseHangWork(work);
#ifdef WKN6_NATIVE_WIFI
    wifiTick(a);
#endif
    Wk6ReleaseAdapter(a);
    return hung;
}

static VOID WK6_API shutdown(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) {
        if (enterImage(a)) {
            WK6_CB(ACTION_CB, a->Driver->Chars.ShutdownHandlerEx)(a->Context, 0);
            leaveImage(a);
        }
        Wk6ReleaseAdapter(a);
    }
}

static VOID WK6_API returnPacket(PVOID handle, WKN_PACKET *packet)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) {
        Wk6ReturnPacket(a, packet);
        Wk6ReleaseAdapter(a);
    }
}

static VOID WK6_API sendPackets(PVOID handle, WKN_PACKET **packets, unsigned count)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) {
        Wk6SendPackets(a, packets, count);
        Wk6ReleaseAdapter(a);
    }
}

static VOID haltAdapter(WK6_ADAPTER *a, enum WKN6_BENEATH_HALT reason, int stopped, int held)
{
    WKN6_U32 action;
    KIRQL irql;
    /* Every halt comes from the lower NDIS's MiniportHalt (or from a failed
     * initialize, before NDIS has any request outstanding): no request
     * completion goes down after this point. */
    Wk6Lock(&irql);
    a->LowerHalted = TRUE;
    Wk6ChangedLocked(a);              /* a replay waiting for the queue stops */
    Wk6Unlock(irql);
    if (reason == WKN6_STOP_SURPRISE) surprise(a, NULL, 0);
    else if (reason != WKN6_STOP_INIT_FAILED) pause(a);

    Wk6Lock(&irql);
    if (a->Surprise) {
        reason = WKN6_STOP_SURPRISE;
        while (a->SurpriseNotifying) waitChanged(&a->Changed, &irql);
        beginPause(a, &irql);
    }
    if (a->Halting || !WkN6Halt(&a->State, reason, &action)) {
        Wk6Unlock(irql);
        if (held) Wk6ReleaseAdapter(a);
        return;
    }
    a->Halting = TRUE;
    if (a->Hardware && a->Driver->Beneath->StopInterruptRegistration)
        a->Driver->Beneath->StopInterruptRegistration(a);
    diagLifeLocked(a, reason == WKN6_STOP_INIT_FAILED ? WK_DIAG_FAILED : WK_DIAG_STOPPING);
    while (a->RestartActive || a->OidNotifying || a->Calls)
        waitChanged(&a->Changed, &irql);
    /* The queued item can sit behind this halt on a worker. It retires
     * without the adapter: on a resident bridge as an executive item, on an
     * unloadable route on the loader's device, which keeps the image loaded. */
    if (a->HangWork) {
        a->HangWork->Adapter = NULL;
        a->HangWork = NULL;
    }
    if (a->OidWork && a->OidWork->Queued && !a->OidWork->Running) {
        a->OidWork->Adapter = NULL;
        a->OidWork = NULL;
        --a->Refs;
        Wk6ChangedLocked(a);
    }
    Wk6Unlock(irql);

    retireOid(a);
    cancelOids(a);
    Wk6HaltPackets(a);
    /* Record 0149: queued shared-memory requests complete now, while the
     * image may still be called, rather than wait for a worker this halt
     * may be running ahead of. */
    if (a->Hardware && a->Driver->Beneath->HaltSharedAsync) a->Driver->Beneath->HaltSharedAsync(a);

    Wk6Lock(&irql);
    while (a->Requests || a->OidNotifying || a->TxLists || a->Calls ||
        !WkN6HaltDrained(&a->State))
        waitChanged(&a->Changed, &irql);
    a->HaltCallbacksClosed = TRUE;
    Wk6Unlock(irql);

    if (stopped && reason != WKN6_STOP_SURPRISE) action = WK6_HALT_STOPPED;
    WK6_TRACE_STATUS("HaltHandlerEx call, action", action);
    WK6_CB(ACTION_CB, a->Driver->Chars.HaltHandlerEx)(a->Context, action);
    WK6_TRACE_STAGE("HaltHandlerEx returned");
#ifdef WK6_TRACE_USB_HALT
    WK6_TRACE_USB_HALT(a->DeviceKey);
#endif

    /* The image cancels its timers and work items in its halt and waits
     * there for one that is running, so they are delivered until the halt
     * returns (record 0085, section 3.4). From here none enters the image;
     * one inside it is waited for before its resources go. */
    Wk6Lock(&irql);
    a->HaltImageClosed = TRUE;
    while (a->Calls) waitChanged(&a->Changed, &irql);
    Wk6Unlock(irql);

    if (a->ShutdownRegistered) a->Driver->Beneath->DeregisterShutdown(a->Lower);
    endInitialize(a, held);
}

WK6_LIBRARY VOID Wk6Halt(PVOID handle, enum WKN6_BENEATH_HALT reason)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) haltAdapter(a, reason, 0, 1);
}

WK6_LIBRARY VOID Wk6Stop(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    if (a) haltAdapter(a, WKN6_STOP_DEINITIALIZED, 1, 1);
}

static VOID WK6_API halt(PVOID handle)
{
    Wk6Halt(handle, WKN6_STOP_DEINITIALIZED);
}

static ULONG WK6_API initialize(PULONG error, unsigned *selected, unsigned *media,
    unsigned count, PVOID lower, PVOID configuration)
{
    WK6_INIT_INFO info;
    WK6_INIT_PARAMETERS parameters;
    WK6_DRIVER *d;
    WK6_ADAPTER *a;
    const char *description;
    char *ownedDescription;
    unsigned i, hangSeconds;
    ULONG flags;
    size_t bytes;
    WKN6_STATUS status;
    WKN6_U32 profile = WK6_POWER_AC;
    KIRQL irql;

    WK6_INIT_ENTER("initialize");
    *error = WKN6_STATUS_SUCCESS;
    for (i = 0; i < count && media[i] != WKN6_MEDIUM_802_3; ++i) ;
    if (i == count) WK6_INIT_RETURN("initialize select medium", WK6_NO_MEDIUM);
    *selected = i;
    clearBytes(&info, sizeof(info));
    WK6_INIT_ENTER("ResolveInitialize");
    if (!beneath->ResolveInitialize(lower, configuration, &info))
        WK6_INIT_RETURN("ResolveInitialize", WKN6_STATUS_FAILURE);
    WK6_INIT_RESULT("ResolveInitialize", WKN6_STATUS_SUCCESS);
    WK6_TRACE_STAGE("initialize resolved");
    d = referenceDriver(info.DriverObject, 1);
    if (!d) WK6_INIT_RETURN("initialize reference driver", WKN6_STATUS_FAILURE);
    Wk6Lock(&irql);
    a = findDevice(d, info.DeviceKey);
    if (d->Closing || (a && (a->Lower || a->Adding || a->PnpIrpRunning))) {
        Wk6Unlock(irql);
        Wk6ReleaseDriver(d);
        WK6_INIT_RETURN("initialize adapter state", WKN6_STATUS_FAILURE);
    }
    if (a) {
        a->Signature = WK6_ADAPTER_SIGNATURE;
        a->Lower = lower;
        diagLifeLocked(a, WK_DIAG_STARTING);
        ++a->Refs;
    }
    Wk6Unlock(irql);
    if (a) Wk6ReleaseDriver(d);
    else {
        if (d->Pnp.AddDevice) {
            Wk6ReleaseDriver(d);
            WK6_INIT_RETURN("initialize adapter state", WKN6_STATUS_FAILURE);
        }
        a = newAdapter(d, info.DeviceKey, lower, 0);
        if (!a) {
            Wk6ReleaseDriver(d);
            WK6_INIT_RETURN("initialize adapter allocation", WKN6_STATUS_RESOURCES);
        }
    }
    WK6_INIT_ENTER("initialize OID work");
    a->OidWork = allocate(sizeof(*a->OidWork));
    if (!a->OidWork) {
        endInitialize(a, 1);
        WK6_INIT_RETURN("initialize OID work", WKN6_STATUS_RESOURCES);
    }
    WK6_TRACE_STAGE("initialize adapter held");
    a->OidWork->Adapter = a;
    a->OidWork->Beneath = d->Beneath;
    ExInitializeWorkItem(&a->OidWork->Item, runOidDrain, a->OidWork);
    if (d->Beneath->AllocateCoreWork && d->Beneath->QueueCoreWork && d->Beneath->FreeCoreWork) {
        a->OidWork->Lower = d->Beneath->AllocateCoreWork(runOidDrainLower, a->OidWork);
        if (!a->OidWork->Lower) {
            endInitialize(a, 1);
            WK6_INIT_RETURN("initialize OID work", WKN6_STATUS_RESOURCES);
        }
    }
    WK6_INIT_RESULT("initialize OID work", WKN6_STATUS_SUCCESS);
    description = info.Description;
    if (description) {
        for (bytes = 0; description[bytes]; ++bytes) ;
        ownedDescription = allocate(bytes + 1);
        if (!ownedDescription) {
            endInitialize(a, 1);
            WK6_INIT_RETURN("initialize description allocation", WKN6_STATUS_RESOURCES);
        }
        copyBytes(ownedDescription, description, bytes + 1);
        a->Oids.Description = ownedDescription;
    }
    clearBytes(&parameters, sizeof(parameters));
    header(&parameters.Header, WK6_OBJECT_INIT, WKN6_THROUGH(WK6_INIT_PARAMETERS, PciDeviceCustomProperties));
    parameters.MiniportAddDeviceContext = a->AddContext;
    if (d->Beneath->PrepareHardware) {
        WK6_INIT_ENTER("PrepareHardware");
        status = d->Beneath->PrepareHardware(a, &parameters.AllocatedResources);
        WK6_INIT_RESULT("PrepareHardware", status);
        if (status != WKN6_STATUS_SUCCESS) {
            if (d->Beneath->Trace) d->Beneath->Trace("the adapter's hardware state not prepared", status);
            endInitialize(a, 1);
            return status;
        }
    }
    parameters.IfIndex = info.IfIndex;
    parameters.NetLuid = info.NetLuid;
#ifdef WK6_INIT_TRACE
    WK6_INIT_ENTER("MiniportInitializeEx");
#else
    WK6_TRACE_STAGE("MiniportInitializeEx call");
#endif
    status = WK6_CB(INIT_CB, d->Chars.InitializeHandlerEx)(a, d->Context, &parameters);
    if (d->Beneath->InitializeReturned) d->Beneath->InitializeReturned(a);
    WK6_TRACE_PAIR("InitializeEx return status=", status, "irql=", KeGetCurrentIrql());
#ifdef WK6_INIT_TRACE
    WK6_INIT_RESULT("MiniportInitializeEx", status);
#else
    WK6_TRACE_STATUS("MiniportInitializeEx", status);
#endif
    if (status != WKN6_STATUS_SUCCESS) {
        if (d->Beneath->Trace) d->Beneath->Trace("MiniportInitializeEx failed", status);
        endInitialize(a, 1);
        WK6_INIT_RETURN("initialize", status == WKN6_STATUS_PENDING ? WKN6_STATUS_FAILURE : status);
    }

    WK6_TRACE_STATUS("initialize registration attributes", a->HaveRegistration);
    if (!a->HaveRegistration) {
        /* A success with no registration attributes names no adapter
         * context: the initialize failed, and MiniportHaltEx, which takes
         * that context, is not called (seen with the Windows 7 RTL8157 driver
         * where a keyword its INF writes was absent). */
        if (d->Beneath->Trace) d->Beneath->Trace("no registration attributes from MiniportInitializeEx",
            WKN6_STATUS_BAD_CHARACTERISTICS);
        endInitialize(a, 1);
        WK6_INIT_RETURN("initialize registration attributes", WKN6_STATUS_BAD_CHARACTERISTICS);
    }
    Wk6Lock(&irql);
    a->Initialized = TRUE;
    Wk6Unlock(irql);
    WK6_TRACE_STATUS("initialize general attributes", a->HaveGeneral);
    if (!a->HaveGeneral) {
        if (d->Beneath->Trace) d->Beneath->Trace("no general attributes from MiniportInitializeEx",
            WKN6_STATUS_BAD_CHARACTERISTICS);
        haltAdapter(a, WKN6_STOP_INIT_FAILED, 0, 1);
        WK6_INIT_RETURN("initialize general attributes", WKN6_STATUS_BAD_CHARACTERISTICS);
    }
    hangSeconds = a->Registration.CheckForHangTimeInSeconds;
#ifdef WKN6_NATIVE_WIFI
    /* medium 16 needs its 802.11 attributes, and they need medium 16 */
    if (a->NativeMedium != (a->Wifi != NULL)) {
        haltAdapter(a, WKN6_STOP_INIT_FAILED, 0, 1);
        WK6_INIT_RETURN("initialize Native Wi-Fi attributes", WKN6_STATUS_BAD_CHARACTERISTICS);
    }
#endif
    flags = WK6_DESERIALIZED;
    if (a->Registration.AttributeFlags & WKN6_SURPRISE_REMOVE_OK) flags |= WK6_LOWER_SURPRISE_OK;
    if (a->Registration.AttributeFlags & WKN6_NO_HALT_ON_SUSPEND) flags |= WK6_LOWER_NO_HALT_ON_SUSPEND;
    if ((a->Registration.AttributeFlags & WKN6_BUS_MASTER) && a->Hardware) flags |= WK6_LOWER_BUS_MASTER;
#ifdef WKN6_NATIVE_WIFI
    /* The face holds an upper request while its own DOT11 request is in the
     * image, which may take seconds (the RTL8821CU's image: 2 to 8 seconds
     * for DESIRED_BSS_TYPE after a desired SSID list, 4 to 6 for a reset);
     * NDIS 5's request timeout would then reset the image under it, which
     * Windows 7 never does. Hangs are still the image's CheckForHangEx's to
     * report (record 0115, section 3.4). */
    if (a->Wifi) {
        flags |= WK6_LOWER_IGNORE_REQUEST_TIMEOUT;
        /* The face uses the lower hang check to age its scan and traffic times. */
        Wk6Lock(&irql);
        a->HangImageMs = hangSeconds > 0xFFFFFFFFUL / 1000 ? 0xFFFFFFFFUL : hangSeconds * 1000;
        Wk6Unlock(irql);
        if (hangSeconds > WK6W_CLOCK_MAX_SECONDS) hangSeconds = WK6W_CLOCK_MAX_SECONDS;
    }
#endif
    d->Beneath->SetAttributes(lower, a, hangSeconds, flags, (int)a->Registration.InterfaceType);
    d->Beneath->RegisterShutdown(lower, a, (PVOID)shutdown);
    WK6_TRACE_STAGE("initialize attributes set");
    a->ShutdownRegistered = TRUE;
    Wk6Lock(&irql);
    WkN6InitDone(&a->State);
    Wk6Unlock(irql);
    deviceEvent(a, WK6_PNP_POWER_PROFILE, &profile, sizeof(profile));
    replaySettings(a, 1);
    WK6_TRACE_STAGE("initialize restart call");
    WK6_INIT_ENTER("MiniportRestart");
    status = restart(a);
    WK6_INIT_RESULT("MiniportRestart", status);
#ifdef WKN6_NATIVE_WIFI
    if (status == WKN6_STATUS_SUCCESS && a->Wifi) {
        WK6_INIT_ENTER("wifiBringUp");
        status = wifiBringUp(a);
        WK6_INIT_RESULT("wifiBringUp", status);
        if (status != WKN6_STATUS_SUCCESS) pause(a);   /* halted from Paused, as a failed restart is */
    }
#endif
#ifdef WKN6_NATIVE_WIFI
    if (status == WKN6_STATUS_SUCCESS && a->Wifi) {
        /* statuses queued during Initialize (the bring-up's among them) go
         * up from the worker from now on: as near the return to NDIS as the
         * layer can tell (record 0115, section 3.7) */
        Wk6Lock(&irql);
        rearmWifiHangLocked(a);
        a->WifiReady = TRUE;
        Wk6Unlock(irql);
        wifiKick(a);
    }
#endif
    if (status != WKN6_STATUS_SUCCESS) haltAdapter(a, WKN6_STOP_INIT_FAILED, 0, 1);
    else {
        Wk6Lock(&irql);
#ifdef WKN6_NATIVE_WIFI
        diagFaceLocked(a);
#endif
        diagLifeLocked(a, WK_DIAG_RUNNING);
        Wk6Unlock(irql);
        Wk6ReleaseAdapter(a);
    }
    WK6_INIT_RETURN("initialize", status);
}

struct WK6_STATUS_ENTRY {
    WK6_STATUS_ENTRY *Next;
    WKN6_STATUS_RESULT Status;
#ifdef WKN6_NATIVE_WIFI
    WKN6_U32 Length;                    /* a face indication's data */
    WKN6_U8 Data[WK6W_IND_DATA];
#endif
};

/* Statuses still queued when the adapter is freed (a halt detached the
 * worker that was to deliver them): nobody is left to hear them. */
static VOID freeStatuses(WK6_ADAPTER *a)
{
    WK6_STATUS_ENTRY *entry;
    while ((entry = a->StatusHead) != NULL) {
        a->StatusHead = entry->Next;
        release(entry);
    }
    a->StatusTail = NULL;
}

static VOID drainStatus(WK6_ADAPTER *a)
{
    WK6_STATUS_ENTRY *entry;
    KIRQL irql;
    Wk6Lock(&irql);
    while ((entry = a->StatusHead) != NULL) {
        a->StatusHead = entry->Next;
        if (!a->StatusHead) a->StatusTail = NULL;
        Wk6Unlock(irql);
#ifdef WKN6_NATIVE_WIFI
        if (entry->Length)
            a->Driver->Beneath->IndicateStatus(a->Lower, entry->Status.Code, entry->Data, entry->Length);
        else
#endif
        if (entry->Status.Code == WKN6_STATUS_LINK_SPEED_CHANGE)
            a->Driver->Beneath->IndicateStatus(a->Lower, entry->Status.Code,
                &entry->Status.Speed100, sizeof(entry->Status.Speed100));
        else a->Driver->Beneath->IndicateStatus(a->Lower, entry->Status.Code, NULL, 0);
        WK6_TRACE_PAIR("status to 5.1 code=", entry->Status.Code, "complete=", entry->Status.Complete);
        if (entry->Status.Complete) a->Driver->Beneath->StatusComplete(a->Lower);
        release(entry);
        Wk6Lock(&irql);
    }
    a->StatusDraining = FALSE;
    --a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

WK6_LIBRARY VOID WK6_API NdisMIndicateStatusEx(PVOID handle, const WKN6_STATUS_INDICATION *indication)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WK6_STATUS_ENTRY *entry;
    WKN6_STATUS_RESULT mapped;
    WKN6_LINK link;
    KIRQL irql;
    int drain = 0, log = 0;
#ifdef WKN6_NATIVE_WIFI
    int kick = 0;
#endif
    if (!a) return;
#ifdef WKN6_NATIVE_WIFI
    if (indication && a->Wifi && wifiStatus(a, indication)) {
        Wk6ReleaseAdapter(a);
        return;
    }
#endif
    if (indication) {
        entry = allocate(sizeof(*entry));
        Wk6Lock(&irql);
        if (a->HaveGeneral && !a->Halting && !a->Stopping) {
            copyBytes(&link, &a->Link, sizeof(link));
            mapped = WkN6MapStatus(&link, indication);
#ifdef WKN6_NATIVE_WIFI
            /* every valid link state the image reports across its reset,
             * whether or not it is a transition: the last one says whether
             * the association survived the reset. Valid is what the mapper
             * took: port 0, its header and size, a known media state (a
             * booked port's or a malformed report changes nothing) */
            if (a->Wifi && (a->State.ResetPending || a->ResetSettling) &&
                    indication->StatusCode == WKN6_STATUS_LINK_STATE && mapped.Action != WKN6_STATUS_DROP) {
                WKN6_U32 media = ((const WKN6_LINK_STATE *)indication->StatusBuffer)->MediaConnectState;
                if (media == WKN6_MEDIA_CONNECTED || media == WKN6_MEDIA_DISCONNECTED)
                    a->WifiLinkLost = media == WKN6_MEDIA_DISCONNECTED;
            }
            /* the connect controller is a Native 802.11 adapter's connect
             * status (record 0115, section 3.7): its link state is kept only */
            if (a->NativeMedium && mapped.Action == WKN6_STATUS_PASS &&
                (mapped.Code == WKN6_STATUS_MEDIA_CONNECT || mapped.Code == WKN6_STATUS_MEDIA_DISCONNECT)) {
                mapped.Action = WKN6_STATUS_RECORD;
            }
#endif
#ifdef WK6_TRACE_OIDS
            if (indication->Header.Size >= WKN6_THROUGH(WKN6_STATUS_INDICATION, StatusCode))
                WK6_TRACE_PAIR("status in code=", indication->StatusCode, "action=",
                    !entry && mapped.Action == WKN6_STATUS_PASS ? WKN6_STATUS_DROP : mapped.Action);
#endif
            /* Publish a link transition only if its indication is queued. */
            if (entry || mapped.Action != WKN6_STATUS_PASS)
                copyBytes(&a->Link, &link, sizeof(link));
            if (entry && mapped.Action == WKN6_STATUS_PASS) {
                entry->Status = mapped;
                if (a->StatusTail) a->StatusTail->Next = entry;
                else a->StatusHead = entry;
                a->StatusTail = entry;
                entry = NULL;
#ifdef WKN6_NATIVE_WIFI
                if (a->NativeMedium) kick = 1;  /* the worker delivers it once WifiReady */
                else
#endif
                if (!a->StatusDraining) {
                    a->StatusDraining = TRUE;
                    drain = 1;
                    ++a->Calls;
                }
            } else if (mapped.Action == WKN6_STATUS_DROP && indication->Header.Size >=
                WKN6_THROUGH(WKN6_STATUS_INDICATION, StatusCode) && a->Driver->Beneath->LogStatus) {
                log = 1;
                ++a->Calls;
            }
        }
#ifdef WK6_TRACE_OIDS
        else if (indication->Header.Size >= WKN6_THROUGH(WKN6_STATUS_INDICATION, StatusCode) &&
                indication->StatusCode == WKN6_STATUS_LINK_STATE)
            WK6_TRACE_PAIR("status in code=", indication->StatusCode, "action=", WKN6_STATUS_DROP);
#endif
        Wk6Unlock(irql);
        release(entry);
        if (drain) drainStatus(a);
#ifdef WKN6_NATIVE_WIFI
        if (kick) wifiKick(a);
#endif
        if (log) {
            a->Driver->Beneath->LogStatus(indication->StatusCode);
            leaveImage(a);
        }
    }
    Wk6ReleaseAdapter(a);
}

/* Ports beyond the default (NdisMAllocatePort, NdisMFreePort): numbered 1
 * to 31 per adapter and only booked, with their activation state. Nothing
 * is sent, received or requested on them here, since no NDIS 5 binding
 * sees them; a Native 802.11 image such as Windows 7's netw5v32.sys
 * allocates one in its initialize and fails without it. */
#define WK6_PORTS 32u

WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocatePort(PVOID handle, PVOID characteristics)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_PORT_CHARACTERISTICS *c = characteristics;
    WKN6_STATUS status = WKN6_STATUS_INVALID_PARAMETER;
    WKN6_U32 port;
    KIRQL irql;
    if (!a) return WKN6_STATUS_INVALID_DATA;
    if (!c || c->Header.Type != WKN6_OBJECT_DEFAULT || c->Header.Revision < WKN6_PORT_CHARACTERISTICS_REVISION_1 ||
        c->Header.Size < WKN6_THROUGH(WKN6_PORT_CHARACTERISTICS, RcvAuthorizationState))
        goto done;
    status = WKN6_STATUS_RESOURCES;
    Wk6Lock(&irql);
    for (port = 1; port < WK6_PORTS && (a->PortsAllocated & (1u << port)); ++port) ;
    if (port < WK6_PORTS) {
        a->PortsAllocated |= 1u << port;
        c->PortNumber = port;
        status = WKN6_STATUS_SUCCESS;
    }
    Wk6Unlock(irql);
done:
    Wk6ReleaseAdapter(a);
    return status;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMFreePort(PVOID handle, WKN6_U32 port)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_STATUS status = WKN6_STATUS_INVALID_PORT;
    KIRQL irql;
    if (!a) return WKN6_STATUS_INVALID_DATA;
    /* port zero is the default and was never allocated */
    Wk6Lock(&irql);
    if (port && port < WK6_PORTS && (a->PortsAllocated & (1u << port))) {
        if (a->PortsActive & (1u << port)) status = WKN6_STATUS_INVALID_PORT_STATE;
        else {
            a->PortsAllocated &= ~(1u << port);
            status = WKN6_STATUS_SUCCESS;
        }
    }
    Wk6Unlock(irql);
    Wk6ReleaseAdapter(a);
    return status;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMNetPnPEvent(PVOID handle,
    const WKN6_NET_PNP_EVENT_NOTIFICATION *event)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    WKN6_STATUS status = WKN6_STATUS_SUCCESS;
    const WKN6_NET_PNP_EVENT *pnp;
    const WKN6_PORT *port;
    WKN6_U32 number;
    KIRQL irql;
    int activate;

    if (!a) return WKN6_STATUS_INVALID_DATA;
    /* The header is not read (no delivery here). A missing record is refused. */
    if (!event) {
        status = WKN6_STATUS_INVALID_PARAMETER;
        goto done;
    }
    pnp = &event->NetPnPEvent;
    activate = pnp->NetEvent == WKN6_NET_EVENT_PORT_ACTIVATION;
    /* Windows answers or delivers the rest; with no bindings, all succeed (0085 3.7). */
    if (!activate && pnp->NetEvent != WKN6_NET_EVENT_PORT_DEACTIVATION) goto done;
    if (!pnp->Buffer || (!activate && pnp->BufferLength < sizeof(WKN6_U32))) {
        status = WKN6_STATUS_INVALID_PARAMETER;
        goto done;
    }
    /* One port per event: port 0 only for a miniport that controls the
     * default port, any other only once allocated; a list naming more than
     * one port is an invalid port. */
    status = WKN6_STATUS_INVALID_PORT;
    /* with no port of its own to switch, the payload is not read */
    if (!(a->Registration.AttributeFlags & WKN6_CONTROLS_DEFAULT_PORT) && !a->PortsAllocated) goto done;
    /* Windows trusts the activation buffer. Refuse a payload too short for the port number. */
    if (activate && pnp->BufferLength < WKN6_THROUGH(WKN6_PORT, PortNumber)) {
        status = WKN6_STATUS_INVALID_PARAMETER;
        goto done;
    }
    port = pnp->Buffer;
    number = activate ? port->PortNumber : *(const WKN6_U32 *)pnp->Buffer;
    if (activate ? port->Next != NULL : pnp->BufferLength / sizeof(WKN6_U32) != 1) goto done;
    Wk6Lock(&irql);
    if (!number) {
        if (a->Registration.AttributeFlags & WKN6_CONTROLS_DEFAULT_PORT) {
            if (a->DefaultPortActive == activate) status = WKN6_STATUS_INVALID_PORT_STATE;
            else {
                a->DefaultPortActive = (BOOLEAN)activate;
                status = WKN6_STATUS_SUCCESS;
            }
        }
    } else if (number < WK6_PORTS && (a->PortsAllocated & (1u << number))) {
        if (((a->PortsActive & (1u << number)) != 0) == (activate != 0)) status = WKN6_STATUS_INVALID_PORT_STATE;
        else {
            if (activate) a->PortsActive |= 1u << number;
            else a->PortsActive &= ~(1u << number);
            status = WKN6_STATUS_SUCCESS;
        }
    }
    Wk6Unlock(irql);
done:
    Wk6ReleaseAdapter(a);
    return status;
}

#ifdef WKN6_NATIVE_WIFI
/* ---- The NDIS 5.1 802.11 face's hooks (design record 0115) ----
 *
 * The face's pure part (wkn6wglue.c) holds the adapter's 802.11 state; the
 * bridge lock is held around every call into it. Its DOT11 requests use the
 * same single OID slot as the upper requests, upper requests first: an
 * upper set it forwards is the request's own image request, and its own
 * requests (the connect controller's, the BSS list, key ids) are issued by
 * the pump below, one at a time, at PASSIVE_LEVEL from the OID drain. */

static WKN6_U64 wifiUpTimeMs(void)
{
    LARGE_INTEGER t;
    NdisGetSystemUpTimeEx(&t);
    return (WKN6_U64)t.QuadPart;
}

/* The face's clock uses the low 32 bits of system up time in milliseconds. */
static WKNW_U32 wifiNow(void)
{
    return (WKNW_U32)wifiUpTimeMs();
}

/* Every NDIS 5 hang check: the face's paced scans fall due on time, and a
 * held SSID set's time runs out. */
static VOID wifiTick(WK6_ADAPTER *a)
{
    KIRQL irql;
    int kick = 0, key = 0;
    if (!a->Wifi) return;
    Wk6Lock(&irql);
    if (!a->Halting && !a->Stopping && a->HaveGeneral) {
        kick = Wk6wClock(a->Wifi, wifiNow());
        diagFaceLocked(a);
        if (wifiHeldDue(a)) kick = 1;
        /* a pairwise key whose wait has run out goes now */
        key = wifiKeyQueued(a) && !wifiKeyParked(a);
    }
    Wk6Unlock(irql);
    if (kick) wifiKick(a);
    if (key) drainOids(a, 1);
}

/* The queue's head is a pairwise key that has waited for EAPOL sends
 * (submitOid). Lock held. */
static int wifiKeyQueued(WK6_ADAPTER *a)
{
    WK6_REQUEST *r = *queuedOids(a);
    return a->Wifi && r && r->Forwarded && r->Forward && r->Forward->KeyWait;
}

/* ... and must wait still: the drain leaves it at the head. Lock held. */
static int wifiKeyParked(WK6_ADAPTER *a)
{
    if (!wifiKeyQueued(a)) return 0;
    a->Wifi->Now = wifiNow();
    return Wk6wKeyHeld(a->Wifi, (*queuedOids(a))->Forward);
}

/* submitOid's question for a forward about to go to the image. Lock held. */
static int wifiKeyWaits(WK6_ADAPTER *a, WK6_REQUEST *r)
{
    if (!a->Wifi || !r->Forward) return 0;
    a->Wifi->Now = wifiNow();
    return Wk6wKeyHold(a->Wifi, r->Forward);
}

/* An EAPOL send counted by the packet path (Wk6wEapolIssued) has completed
 * or failed: when it was the last one out, a pairwise key waiting for it
 * goes (record 0115, section 3.6). Any IRQL up to DISPATCH_LEVEL. */
VOID Wk6WifiEapolSettled(WK6_ADAPTER *a)
{
    KIRQL irql;
    int drain;
    Wk6Lock(&irql);
    drain = a->Wifi && Wk6wEapolDone(a->Wifi) && wifiKeyQueued(a);
    Wk6Unlock(irql);
    if (drain) drainOids(a, 1);
}

static int wifiWants(const WK6_ADAPTER *a)
{
    return a->Wifi && !a->WifiOut && Wk6wPumpReady(a->Wifi);
}

/* A held SSID set the worker may complete now: its connect has ended or
 * its time is up, and no reset, stop or halt is under way (those abort it
 * through retireOid). Lock held. */
static int wifiHeldDue(const WK6_ADAPTER *a)
{
    return a->WifiHeld && !a->State.ResetPending && !a->ResetSettling && !a->Stopping && !a->Halting &&
        !a->LowerHalted && Wk6wHeldReady(a->Wifi);
}

/* From the worker only, with the lock held, after its flush: a held SSID
 * set that is due completes once the face's indications, the connect's
 * media connect among them, have gone up, so that Wireless Zero
 * Configuration sees the medium connected before its 2 seconds start
 * (record 0115, section 3.4). Returns 1 with the lock released when it
 * completed one, else 0 with the lock still held. */
static int wifiHeldComplete(WK6_ADAPTER *a, KIRQL irql)
{
    WK6_REQUEST *r = a->WifiHeld;
    if (!wifiHeldDue(a) || a->Wifi->IndCount || a->StatusHead || a->StatusDraining) return 0;
    WIFI_TRACE("held set done ms=", a->Wifi->Now - a->Wifi->HoldAt);
    WIFI_TRACE_CTL(a->Wifi);
    a->WifiHeld = NULL;
    Wk6wHeldDrop(a->Wifi);
    finishOid(r);
    ++a->OidNotifying;
    Wk6Unlock(irql);
    notifyOid(a, 1, WKN6_STATUS_SUCCESS);
    release(r);
    return 1;
}

/* The image's request for a face request: a set, or a method whose output
 * shares the buffer (NDIS_OID_REQUEST of WDK 7.1 ndis.h). */
static VOID wifiImageRequest(WKN6_OID_REQUEST *q, const WK6W_REQUEST *f, PVOID buffer)
{
    clearBytes(q, sizeof(*q));
    q->Header.Type = WKN6_OBJECT_OID_REQUEST;
    WkN6SetOidRequestRevision(q, 0);
    q->RequestId = q;
    if (f->Type == WKNW_REQ_METHOD) {
        q->RequestType = WKN6_REQUEST_METHOD;
        q->Data.Method.Oid = f->Oid;
        q->Data.Method.InformationBuffer = buffer;
        q->Data.Method.InputBufferLength = f->Length;
        q->Data.Method.OutputBufferLength = f->OutLength;
    } else {
        q->RequestType = WKN6_REQUEST_SET;
        q->Data.Set.Oid = f->Oid;
        q->Data.Set.InformationBuffer = buffer;
        q->Data.Set.InformationBufferLength = f->Length;
    }
}

/* OID_GEN_SUPPORTED_LIST with the face's OIDs after the layer's own,
 * each named once. */
static WKN6_STATUS wifiSupportedList(WKN6_OID_QUERY *q, WKN6_STATUS status)
{
    WKN6_U32 face[32], have, value;
    WKN6_U8 *list = q->InformationBuffer;
    unsigned n = Wk6wSupportedOids(face, 32), i, j, count, extra = 0;
    if (status == WKN6_STATUS_BUFFER_TOO_SHORT) {
        q->BytesNeeded += n * sizeof(WKN6_U32);
        return status;
    }
    if (status != WKN6_STATUS_SUCCESS) return status;
    count = q->BytesWritten / sizeof(WKN6_U32);
    for (i = 0; i < n; ++i) {
        for (j = 0; j < count; ++j) {
            copyBytes(&have, list + j * sizeof(WKN6_U32), sizeof(have));
            if (have == face[i]) break;
        }
        if (j == count) face[extra++] = face[i];
    }
    if (q->InformationBufferLength < (count + extra) * sizeof(WKN6_U32)) {
        q->BytesWritten = 0;
        q->BytesNeeded = (count + extra) * sizeof(WKN6_U32);
        return WKN6_STATUS_BUFFER_TOO_SHORT;
    }
    for (i = 0; i < extra; ++i) {
        value = face[i];
        copyBytes(list + (count + i) * sizeof(WKN6_U32), &value, sizeof(value));
    }
    q->BytesWritten = (count + extra) * sizeof(WKN6_U32);
    WIFI_TRACE("supported list returned oid count=", count + extra);
    return WKN6_STATUS_SUCCESS;
}

/* submitOid's answer for a Native 802.11 adapter, with the lock held: the
 * face answers its OIDs or forwards one as its DOT11 request; the rest are
 * the layer's (record 0085), the multicast list going to the image as
 * OID_DOT11_MULTICAST_LIST. A forward is built once, so a request queued
 * at DISPATCH_LEVEL and submitted again is not seen by the face twice. */
static int wifiAnswer(WK6_ADAPTER *a, WK6_REQUEST *r, WKN6_STATUS *status)
{
    WKN6_OID_REQUEST *q = &r->Lower;
    int set = q->RequestType == WKN6_REQUEST_SET, result, kick, forward;
    WKN6_U32 oid = set ? q->Data.Set.Oid : q->Data.Query.Oid, done, needed, answer;
    PVOID buffer = set ? q->Data.Set.InformationBuffer : q->Data.Query.InformationBuffer;
    WKN6_U32 length = set ? q->Data.Set.InformationBufferLength : q->Data.Query.InformationBufferLength;

    if (r->Forwarded) {
        *status = WKN6_STATUS_PENDING;
        return 1;
    }
    result = WK6W_NOT_OURS;
    if (q->RequestType == WKN6_REQUEST_SET || q->RequestType == WKN6_REQUEST_QUERY) {
        if (!r->Forward) {
            /* only an internal request has no room, and none comes here */
            *status = WKN6_STATUS_RESOURCES;
            return 0;
        }
        /* the clock read before the request, acted on after it: an SSID set
         * takes the place of a scan falling due now */
        a->Wifi->Now = wifiNow();
        result = Wk6wUpper(a->Wifi, oid, set, buffer, length, &done, &needed, &answer, r->Forward, &kick);
        Wk6wClock(a->Wifi, a->Wifi->Now);
        diagFaceLocked(a);
        WIFI_TRACE("upper oid=", oid);
        WIFI_TRACE("upper set.result=", ((WKN6_U32)set << 8) | (WKN6_U32)result);
        if (result == WK6W_ANSWERED) WIFI_TRACE("upper answer=", answer);
#ifdef WKN6_TRACE
        /* an SSID set by its length only: the SSID itself is not logged */
        if (set && oid == 0x0D010102u && buffer && length >= 4) WIFI_TRACE("upper ssid length=", *(const WKN6_U32 *)buffer);
#endif
        WIFI_TRACE_CTL(a->Wifi);
        if (result == WK6W_FORWARD) WIFI_TRACE("upper forward oid=", r->Forward->Oid);
    }
    if (result == WK6W_HOLD && set && !a->WifiHeld) {
        /* the face holds the set while its connect runs: submitOid keeps it
         * outside the slot, and the worker completes it */
        WIFI_TRACE("upper held at=", a->Wifi->HoldAt);
        q->Data.Set.BytesRead = done;
        q->Data.Set.BytesNeeded = needed;
        a->WifiHeld = r;
        *status = WKN6_STATUS_PENDING;
        return 1;
    }
    /* one held already (NDIS 5 sends one request at a time, so never):
     * answered at once */
    if (result == WK6W_HOLD) result = WK6W_ANSWERED;
    if (result == WK6W_ANSWERED) {
        if (set) {
            q->Data.Set.BytesRead = done;
            q->Data.Set.BytesNeeded = needed;
        } else {
            q->Data.Query.BytesWritten = done;
            q->Data.Query.BytesNeeded = needed;
        }
        *status = answer;
        return 0;
    }
    if (result == WK6W_FORWARD) {
        wifiImageRequest(&r->Transaction.ImageRequest, r->Forward, r->Forward->Data);
        r->Transaction.CounterOid = 0;
        r->Forwarded = TRUE;
        *status = WKN6_STATUS_PENDING;
        return 1;
    }
    forward = WkN6OidAnswer(&a->Oids, &a->Link, &a->Values, a->State.State, q, &r->Transaction, status);
    if (forward && set && oid == WKN6_OID_802_3_MULTICAST_LIST)
        r->Transaction.ImageRequest.Data.Set.Oid = WKNW_OID_DOT11_MULTICAST_LIST;
    if (!forward && !set && oid == WKN6_OID_GEN_SUPPORTED_LIST)
        *status = wifiSupportedList(&q->Data.Query, *status);
    return forward;
}

/* With the lock held: a pump request the image has finished leaves the
 * slot's list and goes back to the face. */
static VOID wifiPumpFinishLocked(WK6_ADAPTER *a, WK6_REQUEST *r)
{
    const WKN6_OID_REQUEST *q = &r->Transaction.ImageRequest;
    int failed = Wk6wFailed(a->Wifi);
    WKNW_U32 sample = a->Wifi->DiagBssSample;
    WKN6_STATUS status;
    unlinkRequest(a, r);
    a->WifiOut = FALSE;
    /* the face's status: a reset's own, from its confirm */
    a->Wifi->Now = wifiNow();
    status = Wk6wPumpDone(a->Wifi, r->Status, q->RequestType == WKN6_REQUEST_METHOD ? q->Data.Method.BytesWritten : 0);
    if (sample != a->Wifi->DiagBssSample) {
        a->DiagRow.Valid |= WK_DIAG_BSS_COUNT | WK_DIAG_BSS_AGE;
        a->DiagRow.BssCount = a->Wifi->DiagBssCount;
        a->DiagRefresh = wifiNow();
    }
    diagFaceLocked(a);
    if (!failed && Wk6wFailed(a->Wifi)) a->WifiFailure = status;
    WIFI_TRACE_CTL(a->Wifi);
    Wk6ChangedLocked(a);
}

/* Called with the lock held at PASSIVE_LEVEL, as replaySettings issues its
 * requests: each request the face gives takes the free slot as an internal
 * request in the adapter's one pump record; one the image pends is
 * finished by NdisMOidRequestComplete (or by cancelOids at halt), whose
 * drain runs the pump again. */
static VOID wifiPumpLocked(WK6_ADAPTER *a, KIRQL *irql)
{
    WK6_REQUEST *r = a->WifiRequest;
    struct WK6_WIFI *w = a->Wifi;
    WKN6_STATUS status;
    int kind;
    while (*irql == PASSIVE_LEVEL && wifiWants(a) && !a->Active && !a->OidNotifying &&
        !a->State.ResetPending && !a->Stopping && !a->Halting && !*queuedOids(a)) {
        clearBytes(r, sizeof(*r));
        r->Lower.RequestType = WKN6_REQUEST_SET;        /* the slot's admission only */
        if (WkN6OidBegin(&a->State, &r->Lower) != WKN6_STATUS_SUCCESS) break;
        w->Now = wifiNow();
        kind = Wk6wPumpNext(w);
        diagFaceLocked(a);
        if (kind == WK6W_PUMP_NONE) {
            WkN6OidComplete(&a->State, &r->Lower, WKN6_STATUS_SUCCESS);
            break;
        }
        wifiImageRequest(&r->Transaction.ImageRequest, &w->Pump,
            kind == WK6W_PUMP_BSS ? (PVOID)w->BssWork : (PVOID)w->Pump.Data);
        WkN6SetOidRequestRevision(&r->Transaction.ImageRequest, a->Driver->Chars.MinorNdisVersion);
        r->Internal = r->Pump = r->Calling = TRUE;
        r->Next = a->Requests;
        a->Requests = a->Active = r;
        a->WifiOut = TRUE;
        ++a->Calls;
        diagOidSubmitLocked(a, r);
#ifdef WKN6_TRACE
        Wk6wTracePumpIssue(w);
#endif
        Wk6Unlock(*irql);
        status = WK6_CB(OID_CB, a->Driver->Chars.OidRequestHandler)(a->Context, &r->Transaction.ImageRequest);
        Wk6Lock(irql);
        r->Calling = FALSE;
        if (r->Early) status = r->Status;
        --a->Calls;
        if (status != WKN6_STATUS_PENDING) {
#ifdef WKN6_TRACE
            /* An inline NdisMOidRequestComplete already traced its status. */
            if (!r->Early) Wk6wTracePumpComplete(w, status);
#endif
            completeOidLocked(a, r, status);
            wifiPumpFinishLocked(a, r);
        }
        Wk6ChangedLocked(a);
        if (status == WKN6_STATUS_PENDING) break;
    }
}

/* Schedule the pump, and the face's indications, on the OID drain's work
 * item. A status indication does this rather than calling the image or the
 * upper statuses inline: an upper status callback's request would re-enter
 * the image from inside its own NdisMIndicateStatusEx. */
static VOID wifiKick(WK6_ADAPTER *a)
{
    WK6_OID_WORK *queue = NULL;
    KIRQL irql;
    Wk6Lock(&irql);
    if (((wifiWants(a) && !a->Active && !a->OidNotifying && !a->State.ResetPending) ||
            (a->Wifi && a->WifiReady && (a->Wifi->IndCount || (a->StatusHead && !a->StatusDraining) ||
                wifiHeldDue(a)))) &&
        !a->Stopping && !a->Halting && a->OidWork && !a->OidWork->Queued) {
        queue = a->OidWork;
        queue->Queued = TRUE;
        ++a->Refs;
    }
    Wk6Unlock(irql);
    if (queue && queue->Lower) queue->Beneath->QueueCoreWork(queue->Lower);
    else if (queue) ExQueueWorkItem(&queue->Item, DelayedWorkQueue);
}

/* The face's upward indications, in order, through the status queue with
 * their data. The entry is allocated before the lock so that an indication
 * is taken and queued in one step. FALSE when an indication is left for
 * want of an entry. */
static int wifiFlush(WK6_ADAPTER *a)
{
    WK6_STATUS_ENTRY *entry;
    WK6W_INDICATION ind;
    KIRQL irql;
    int drain, left;
    if (!a->Wifi) return TRUE;
    for (;;) {
        entry = allocate(sizeof(*entry));
        drain = 0;
        Wk6Lock(&irql);
        /* with no entry the indication stays for the next flush */
        if (!entry || !Wk6wIndication(a->Wifi, &ind)) {
            left = !entry && a->Wifi->IndCount;
            /* statuses of the image's own waiting for this worker */
            if (a->StatusHead && !a->StatusDraining && !a->Halting && !a->Stopping) {
                a->StatusDraining = TRUE;
                drain = 1;
                ++a->Calls;
            }
            Wk6Unlock(irql);
            release(entry);
            if (drain) drainStatus(a);
            return !left;
        }
        if (a->HaveGeneral && !a->Halting && !a->Stopping) {
            entry->Status.Action = WKN6_STATUS_PASS;
            entry->Status.Code = ind.Code;
            entry->Status.Complete = 1;
            entry->Length = ind.Length;
            copyBytes(entry->Data, ind.Data, ind.Length);
            if (a->StatusTail) a->StatusTail->Next = entry;
            else a->StatusHead = entry;
            a->StatusTail = entry;
            entry = NULL;
            if (!a->StatusDraining) {
                a->StatusDraining = TRUE;
                drain = 1;
                ++a->Calls;
            }
        }
        Wk6Unlock(irql);
        release(entry);
        if (drain) drainStatus(a);
    }
}

/* A Native 802.11 status (the 40030000h range) goes to the face and never
 * upward as it is (record 0115, section 3.7). */
static int wifiStatus(WK6_ADAPTER *a, const WKN6_STATUS_INDICATION *ind)
{
    KIRQL irql;
    if (ind->Header.Type != WKN6_OBJECT_STATUS_INDICATION || ind->Header.Revision != 1 ||
        ind->Header.Size < WKN6_SIZE_STATUS_INDICATION_1 || !Wk6wIsDot11Status(ind->StatusCode))
        return 0;
    if (ind->PortNumber || ind->DestinationHandle) return 1;
    WIFI_TRACE("status code=", ind->StatusCode);
    WK6_WIFI_TRACE_TICK();
    WIFI_TRACE("status length=", ind->StatusBufferSize);
#ifdef WKN6_TRACE
    /* uStatus is at 4 for connection and roam completions, at 12 for
     * association completion. Other indications can carry addresses here. */
    if (ind->StatusBuffer && ind->StatusBufferSize >= 8 &&
        (ind->StatusCode == WKNW_STATUS_CONNECTION_COMPLETION ||
         ind->StatusCode == WKNW_STATUS_ROAMING_COMPLETION))
        WIFI_TRACE("status word4=", ((const WKN6_U32 *)ind->StatusBuffer)[1]);
    if (ind->StatusBuffer && ind->StatusBufferSize >= 16 &&
        ind->StatusCode == WKNW_STATUS_ASSOCIATION_COMPLETION)
        WIFI_TRACE("status word12=", ((const WKN6_U32 *)ind->StatusBuffer)[3]);
#endif
    Wk6Lock(&irql);
    a->Wifi->Now = wifiNow();
    if (a->HaveGeneral && !a->Halting && !a->Stopping) {
        Wk6wStatus(a->Wifi, ind->StatusCode, ind->StatusBuffer,
            ind->StatusBuffer ? ind->StatusBufferSize : 0);
        /* after the status: a late scan confirm is taken before a lost
         * scan is settled */
        Wk6wClock(a->Wifi, a->Wifi->Now);
        diagFaceLocked(a);
    }
    WIFI_TRACE_CTL(a->Wifi);
    Wk6Unlock(irql);
    wifiKick(a);
    return 1;
}

/* The bring-up's whole time limit, in milliseconds of the face's clock: an
 * image that never completes a bring-up request fails Initialize rather
 * than holding it, as NDIS 5's request timeout is off for the adapter
 * (section 3.4). The limit is the layer's choice, not a measured need:
 * thirty seconds is well beyond the 4 to 6 seconds the RTL8821CU's image
 * took for a reset, the longest bring-up request read. */
#define WIFI_BRINGUP_MS 30000UL

/* waitChanged with a bound: back after a wake-up or once ms milliseconds
 * pass, whichever is first. ms is at least 1. The caller reads the clock
 * to tell them apart. */
static VOID waitChangedFor(KEVENT *event, KIRQL *irql, WKNW_U32 ms)
{
    LARGE_INTEGER timeout;
    timeout.QuadPart = -(LONGLONG)ms * 10000;    /* relative, 100 ns units */
    KeClearEvent(event);
    Wk6Unlock(*irql);
    KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &timeout);
    Wk6Lock(irql);
}

/* After the first restart: the bring-up of record 0115, section 3.4, run
 * through the pump until the controller leaves BRINGUP. A mandatory request
 * that fails fails Initialize with the image's status; a bring-up not done
 * within WIFI_BRINGUP_MS in all fails it with WKN6_STATUS_FAILURE. */
static WKN6_STATUS wifiBringUp(WK6_ADAPTER *a)
{
    WKN6_STATUS status;
    KIRQL irql;
    WKNW_U32 start, spent;
    int timedOut = 0;
    Wk6Lock(&irql);
    copyBytes(a->Wifi->Ctl.Mac, a->Oids.Current, WKN6_ETHERNET_ADDRESS);
    a->Wifi->Now = start = wifiNow();
    Wk6wBringUp(a->Wifi);
    for (;;) {
        /* every pass looks first, so a bring-up done as the limit ends counts */
        drainOidsLocked(a, &irql);
        if (a->Halting || a->Stopping || Wk6wFailed(a->Wifi) || a->Wifi->Ctl.State != WKNW_BRINGUP)
            break;
        /* the limit is the bring-up's whole, told by the clock alone: a
         * wake-up does not restart it, and a wait that ends early waits on.
         * The look and the clock read are under one hold of the lock,
         * so nothing completes between them. */
        spent = wifiNow() - start;
        if (spent >= WIFI_BRINGUP_MS) {
            timedOut = 1;
            break;
        }
        waitChangedFor(&a->Changed, &irql, WIFI_BRINGUP_MS - spent);
    }
    if (a->Halting || a->Stopping || timedOut) status = WKN6_STATUS_FAILURE;
    else if (!Wk6wFailed(a->Wifi)) status = WKN6_STATUS_SUCCESS;
    else status = a->WifiFailure && a->WifiFailure != WKN6_STATUS_PENDING ? a->WifiFailure : WKN6_STATUS_FAILURE;
    spent = wifiNow() - start;
    Wk6Unlock(irql);
    if (timedOut) {
        WIFI_TRACE("bring-up timed out, a request still in the image; ms=", spent);
    }
    WIFI_TRACE("bring-up status=", status);
    wifiKick(a);                        /* its indications go up from the worker */
    return status;
}
#endif
