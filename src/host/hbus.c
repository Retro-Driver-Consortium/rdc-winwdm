/* The host's device tree (design record 0003): bus relations, child
 * enumeration, filters, removal, restart and shutdown for hosted stacks.
 *
 * NT 3.1 - 4.0 have no Plug and Play manager, so WDMHOST.SYS is one for the
 * stacks it hosts, in the manner of Windows 2000's: a stack that reports
 * children in IRP_MN_QUERY_DEVICE_RELATIONS/BusRelations (after its start,
 * and whenever its driver calls IoInvalidateDeviceRelations) gets a node for
 * each new child PDO, the child's IDs, capabilities and texts asked of it,
 * a hosted driver chosen by those IDs from the INFs HOSTCTL imported, its
 * filters attached from the UpperFilters and LowerFilters values its INF
 * settings write, and a start; a child no longer reported is surprise-
 * removed and removed, its own children first. Removal and restart on
 * request (HOSTCTL eject and restart) walk the tree the same way, children
 * before parents.
 *
 * Every PnP request is sent from a system thread at PASSIVE_LEVEL with the
 * PnP lock held, one at a time, as Windows 2000 serialises them; the tree's
 * links are also guarded by a spin lock so that drivers can look nodes up
 * (IoGetDeviceProperty and the other services) at any time.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include <ntddscsi.h>
#include "hdevqueue.h"
#include "htree.h"
#include "hshutdown.h"
#include "../kernel/wdmsvc.h"
#include "hpure.h"
#include "hrundown.h"
#include "hinventory.h"
#include "hnodekey.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "../include/wkdevcap.h"

NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByPointer(PVOID object, ACCESS_MASK access, POBJECT_TYPE type, KPROCESSOR_MODE mode);

static KSPIN_LOCK treeLock;
static WH_NODE *allNodes, *lastNode;
static ULONG nextNumber;
static volatile long bootStorageArrived;
static KEVENT pnpMutex;                /* a synchronisation event: signalled while free */
static WORK_QUEUE_ITEM pnpWork;
static BOOLEAN workQueued;
static BOOLEAN unloadPending, reloadWake, reloadRetry;  /* protected by treeLock */
static ULONG pnpRunning;              /* WhPnpRun at work (design record 0035, section 4) */
/* Surprise-removed subtrees whose REMOVE waits for their open handles to
 * close: looked at again every second (surpriseTimer) until none is left. */
static ULONG surpriseWaiting;         /* nodes with a held removal (Wait) */
static BOOLEAN surpriseRetry;
static KTIMER surpriseTimer;
static KDPC surpriseDpc;
static void finishWaits(void);
static void retryReloadNodes(void);
/* Custom PnP events have their own worker so a synchronous reporter can
 * wait even while starting a device under the host's tree mutex. */
typedef struct {
    KEVENT Done;
    NTSTATUS Status;
} WH_CUSTOM_WAIT;

typedef struct WH_CUSTOM {
    struct WH_CUSTOM *Next;
    WH_NODE *Node;
    PDEVICE_OBJECT Pdo;
    WH_DRIVER *Owner;
    PVOID Callback, Context;
    WH_CUSTOM_WAIT *Wait;
    ULONGLONG Structure[1];
} WH_CUSTOM;
/* Synchronous reports, told by the notification thread; asynchronous ones,
 * told by the PnP worker under the PnP lock. */
static WH_CUSTOM *customFirst, *customLast, *asyncFirst, *asyncLast;
static KEVENT customReady;
static PKTHREAD customThread;
static BOOLEAN customAvailable;
static BOOLEAN customRunning[2];   /* synchronous and asynchronous, under treeLock */

typedef struct WH_NAME {
    struct WH_NAME *Next;
    PDEVICE_OBJECT Device;
    WCHAR Name[48];
    ULONG PortNumber, StorageNode;
    BOOLEAN Dedicated;
} WH_NAME;

NTKERNELAPI NTSTATUS NTAPI ObQueryNameString(PVOID object, POBJECT_NAME_INFORMATION name,
    ULONG bytes, PULONG needed);

static WH_NAME *names;
static WH_INV_REGISTRATION storageUnits[WH_INV_UNIT_MAX];  /* under treeLock */
static ULONGLONG storageChanges;                      /* under treeLock */
/* A legacy class object can retain the old numeric address after a
 * port is removed. Do not join that number again during this boot. */
static UCHAR retiredPorts[WH_INV_ADDRESS_PORTS];  /* under treeLock */
static BOOLEAN portRecordLost;         /* under treeLock */
static WH_NODE *inventoryStarting;    /* read only by the PnP owner */

static VOID NTAPI pnpWorker(PVOID context);
static VOID NTAPI customWorker(PVOID context);
static void drainCustom(BOOLEAN async);

static VOID NTAPI surpriseTick(PKDPC dpc, PVOID context, PVOID a1, PVOID a2);

NTSTATUS WhBusInit(void)
{
    typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
    CREATE create = (CREATE)WhSystemRoutine("PsCreateSystemThread");
    HANDLE thread;
    NTSTATUS status;
    KeInitializeSpinLock(&treeLock);
    KeInitializeEvent(&pnpMutex, SynchronizationEvent, TRUE);
    ExInitializeWorkItem(&pnpWork, pnpWorker, NULL);
    KeInitializeTimer(&surpriseTimer);
    KeInitializeDpc(&surpriseDpc, surpriseTick, NULL);
    KeInitializeEvent(&customReady, SynchronizationEvent, FALSE);
    /* WhBusInit runs after the last fallible step of host initialization. */
    status = create ? create(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, customWorker, NULL) : STATUS_PROCEDURE_NOT_FOUND;
    if (NT_SUCCESS(status)) {
        ZwClose(thread);
        customAvailable = TRUE;
    } else WhLog("host: custom notification thread unavailable (%x); using PnP worker for async reports\n", status);
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------ the PnP lock */

/* The event is nonrecursive. Track its owner for kernel requests. */
static PKTHREAD pnpOwner;

static NTSTATUS pnpLockWait(PLARGE_INTEGER timeout)
{
    NTSTATUS status = WhWaitForSingleObject(&pnpMutex, Executive, KernelMode, FALSE, timeout);
    if (status == STATUS_SUCCESS) pnpOwner = KeGetCurrentThread();
    return status;
}

void WhPnpLock(void)
{
    pnpLockWait(NULL);
}

BOOLEAN WhPnpTryLock(void)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return (BOOLEAN)(pnpLockWait(&zero) == STATUS_SUCCESS);
}

/* A deadline's wait is recomputed just before it; an expired deadline is
 * refused even when the lock is free, and a deadline that passed while
 * waiting gives the lock back (records 0035 and 0098). */
NTSTATUS WhPnpLockBy(const WH_DEADLINE *deadline)
{
    LARGE_INTEGER wait;
    BOOLEAN expired, tryOnly = (BOOLEAN)(deadline && deadline->TryPnp);
    PLARGE_INTEGER timeout = WhDeadlineWait(deadline, &wait, &expired);
    /* The retry's phase asks for the release before its try, so a release
     * just after it is kept; a success clears only this phase's wait. */
    if (tryOnly) WhDeferredWant(deadline->Phase, WH_WAIT_PNP);
    if (expired || pnpLockWait(timeout) != STATUS_SUCCESS) return STATUS_TIMEOUT;
    if (tryOnly) WhDeferredGot(deadline->Phase, WH_WAIT_PNP);
    WhDeadlineWait(deadline, &wait, &expired);
    if (expired) {
        WhPnpUnlock();
        return STATUS_TIMEOUT;
    }
    return STATUS_SUCCESS;
}

BOOLEAN WhPnpHeldByMe(void)
{
    return (BOOLEAN)(pnpOwner == KeGetCurrentThread());
}

NTSTATUS WhPnpRequestLock(BOOLEAN kernel)
{
    NTSTATUS status;
    if (!kernel) return pnpLockWait(NULL);
    if (WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    status = WhWaitHostLock(&pnpMutex, FALSE, FALSE);
    if (status == STATUS_SUCCESS) {
        BOOLEAN accepted = FALSE;
        pnpOwner = KeGetCurrentThread();
        __try {
            accepted = (BOOLEAN)!WhHostOutside();
        } __finally {
            if (!accepted) WhPnpUnlock();
        }
        if (accepted) return STATUS_SUCCESS;
        status = STATUS_INVALID_DEVICE_STATE;
    }
    WhLog("host: PnP request while a host lock owner is outside, refused\n");
    return status;
}

static BOOLEAN stateQueryReady(struct WH_NODE *n);

static BOOLEAN anyPending(void)
{
    WH_NODE *n;
    if (asyncFirst || unloadPending || reloadWake || reloadRetry || WhPubPending()) return TRUE;
    for (n = allNodes; n; n = n->NextAll) if (n->EnumPending || stateQueryReady(n)) return TRUE;
    return FALSE;
}

/* Checked under treeLock. A blocked query must not keep the worker spinning. */
static BOOLEAN stateQueryReady(struct WH_NODE *n)
{
    return (BOOLEAN)(n->StatePending && n->State == WH_NODE_STARTED && !n->Wait && !n->RemoveComplete);
}

static void queueWorker(void)
{
    KIRQL old;
    BOOLEAN queue = FALSE;
    KeAcquireSpinLock(&treeLock, &old);
    if (!workQueued && (anyPending() || surpriseRetry)) { workQueued = TRUE; queue = TRUE; }
    KeReleaseSpinLock(&treeLock, old);
    if (queue) ExQueueWorkItem(&pnpWork, DelayedWorkQueue);
}

void WhQueueReload(void)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    reloadWake = TRUE;
    KeReleaseSpinLock(&treeLock, old);
    queueWorker();
}

void WhQueueReloadRetry(void)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    reloadRetry = TRUE;
    KeReleaseSpinLock(&treeLock, old);
    queueWorker();
}

void WhRequestUnload(void)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    unloadPending = TRUE;
    KeReleaseSpinLock(&treeLock, old);
    queueWorker();
}

void WhPnpKick(void)
{
    queueWorker();
}

/* Requests that came while the lock was held are run by the next worker:
 * the holder may have checked for them before they came. */
void WhPnpUnlock(void)
{
    pnpOwner = NULL;
    KeSetEvent(&pnpMutex, IO_NO_INCREMENT, FALSE);
    WhDeferredRelease(WH_WAIT_PNP);
    queueWorker();
}

typedef struct {
    WH_DRIVER *Driver;
    KIRQL Irql;
} WH_UNLOAD_CONTEXT;

static void unloadLock(void *context)
{
    WH_UNLOAD_CONTEXT *c = context;
    KeAcquireSpinLock(&WhGlobalLock, &c->Irql);
}

static void unloadUnlock(void *context)
{
    WH_UNLOAD_CONTEXT *c = context;
    KeReleaseSpinLock(&WhGlobalLock, c->Irql);
}

static void callUnload(void *context)
{
    WH_UNLOAD_CONTEXT *c = context;
    WH_DRIVER *d = c->Driver;
    BOOLEAN marked, returned = FALSE;
    WhXpDropReinit(d->Object);
    marked = WhHostOutsideBegin();
    __try {
        d->Object->DriverUnload(d->Object);
        returned = TRUE;
    } __finally {
        WhHostOutsideEnd(marked);
        if (!returned) {
            unloadLock(c);
            d->Unload.Phase = WH_UNLOAD_RESIDENT;
            unloadUnlock(c);
        }
    }
}

static int freeDriverImage(void *context)
{
    WH_UNLOAD_CONTEXT *c = context;
    WH_DRIVER *d = c->Driver;
    WH_MODULE *image;
    WH_UNLOAD_BLOCKERS b = { 0 };
    unloadLock(c);
    WhUnloadSnapshot(&d->Rundown, &b);
    if (!b.RundownKnown || b.Work || b.PendingIrps || b.DeviceObjects || d->Registrations) {
        unloadUnlock(c);
        return 0;
    }
    image = d->Image;
    d->Image = NULL;   /* Keep registration closed until the object is unpublished. */
    unloadUnlock(c);
    WhDestroyDriver(d);
    WhRetireModule(image);
    return 1;
}

static const WH_UNLOAD_OPS unloadOps = { unloadLock, unloadUnlock, callUnload, freeDriverImage };

/* PnP serialization closes AddDevice before the global lock closes image
 * lookup. No caller that merely completes REMOVE may make this claim. */
static WH_DRIVER *claimUnload(WH_DRIVER *only)
{
    WH_DRIVER *d;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return NULL;
    for (d = WhDrivers; d; d = d->Next) {
        WH_UNLOAD_BLOCKERS b = { 0 };
        if (only && d != only) continue;
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (d->Ready && (d->Unload.Removed || only)) {
            WH_UNLOAD candidate = d->Unload;
            WH_MODULE *image = d->Image;
            /* Explicit unload is also valid for a driver that never had a
             * stack. The same admission and rundown blockers still apply. */
            if (only) candidate.Removed = 1;
            WhUnloadSnapshot(&d->Rundown, &b);
            b.DependenciesKnown = image->Hosted && !d->Rundown.ReferencesUnknown;
            b.Dependents = image->Pinned || d->InboundAttachment;
            b.Registrations = d->Registrations != 0;
            b.DeviceObjects = b.DeviceObjects || d->Object->DeviceObject != NULL;
            b.Retained = !image->Hosted;
            if (WhUnloadClaim(&candidate, d->Object->DriverUnload != NULL,
                TRUE, &b)) {
                d->Unload = candidate;
                d->Ready = FALSE;
                image->Retiring = TRUE;
                KeReleaseSpinLock(&WhGlobalLock, old);
                return d;
            }
        }
        KeReleaseSpinLock(&WhGlobalLock, old);
    }
    return NULL;
}

NTSTATUS WhUnloadHostedService(const WCHAR *service)
{
    WH_UNLOAD_CONTEXT unload;
    LARGE_INTEGER zero;
    WH_DRIVER *driver;
    zero.QuadPart = 0;
    if (pnpLockWait(&zero) != STATUS_SUCCESS) return STATUS_DEVICE_BUSY;
    __try {
        driver = WhDriverByService(service);
        unload.Driver = driver ? claimUnload(driver) : NULL;
    } __finally {
        WhPnpUnlock();
    }
    /* DllInitialize libraries do not own a hosted DRIVER_OBJECT. The
     * dependency linker has no unbind/rundown contract for their imports. */
    if (!driver)
        return WhHasHostedLibrary(service) ? STATUS_DEVICE_BUSY : STATUS_INVALID_PARAMETER;
    if (!unload.Driver) return STATUS_DEVICE_BUSY;
    WhUnloadRun(&driver->Unload, &unloadOps, &unload);
    return driver->Unload.Phase == WH_UNLOAD_UNMAPPED ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
}

/* The worker never waits for the lock: a hosted driver's start may wait
 * for a work item of its own on the same queue, and a worker blocked here
 * would hold one of the few threads it needs. Whoever holds the lock runs
 * what is pending before releasing it. */
static VOID NTAPI pnpWorker(PVOID context)
{
    LARGE_INTEGER zero;
    WH_UNLOAD_CONTEXT unload;
    BOOLEAN checkUnload, reload;
    KIRQL old;
    (void)context;
    KeAcquireSpinLock(&treeLock, &old);
    workQueued = FALSE;
    KeReleaseSpinLock(&treeLock, old);
    zero.QuadPart = 0;
    if (pnpLockWait(&zero) != STATUS_SUCCESS) return;
    __try {
        WhPnpRun();
        KeAcquireSpinLock(&treeLock, &old);
        checkUnload = unloadPending;
        reload = reloadWake;
        unloadPending = reloadWake = FALSE;
        KeReleaseSpinLock(&treeLock, old);
        unload.Driver = checkUnload ? claimUnload(NULL) : NULL;
    } __finally {
        WhPnpUnlock();
    }
    if (unload.Driver) {
        WhUnloadRun(&unload.Driver->Unload, &unloadOps, &unload);
        if (unload.Driver->Unload.Phase == WH_UNLOAD_RESIDENT) WhQueueReloadRetry();
        WhRequestUnload();               /* another image may also be eligible */
        reload = TRUE;
    }
    if (reload) WhReloadDrivers();
}

/* -------------------------------------------------------------- names */

void WhRecordDeviceName(PDEVICE_OBJECT device, PCWSTR name)
{
    WH_NAME *n = WhAlloc(NonPagedPool, sizeof(*n));
    ULONG port = WK_HOST_INV_UNKNOWN;
    KIRQL old;
    if (device->DeviceType == FILE_DEVICE_CONTROLLER)
        port = WhInventoryPortNumber(WhIdSuffix(name, "\\device\\scsiport"));
    if (!n) {
        if (port != WK_HOST_INV_UNKNOWN) {
            KeAcquireSpinLock(&treeLock, &old);
            portRecordLost = TRUE;
            if (port < WH_INV_ADDRESS_PORTS) retiredPorts[port] = TRUE;
            KeReleaseSpinLock(&treeLock, old);
        }
        return;
    }
    n->Device = device;
    n->PortNumber = port;
    n->StorageNode = WK_HOST_INV_UNKNOWN;
    if (port != WK_HOST_INV_UNKNOWN && WhPnpHeldByMe() && inventoryStarting &&
        inventoryStarting->Function && inventoryStarting->Function->Object == device->DriverObject) {
        const WH_MODULE *image = inventoryStarting->Function->Image;
        n->StorageNode = inventoryStarting->Number;
        n->Dedicated = (BOOLEAN)(image && !WhStrICmp(image->Name, "rdcuas.sys"));
    }
    WhWcsCopy(n->Name, name, 48);
    KeAcquireSpinLock(&treeLock, &old);
    n->Next = names;
    names = n;
    KeReleaseSpinLock(&treeLock, old);
}

BOOLEAN WhDeviceName(PDEVICE_OBJECT device, PWCHAR out, ULONG capacity)
{
    WH_NAME *n;
    KIRQL old;
    BOOLEAN found = FALSE;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = names; n; n = n->Next)
        if (n->Device == device) { WhWcsCopy(out, n->Name, capacity); found = TRUE; break; }
    KeReleaseSpinLock(&treeLock, old);
    return found;
}

static WH_NAME *inventoryFindPort(PDEVICE_OBJECT port)
{
    WH_NAME *name;
    for (name = names; name && name->Device != port; name = name->Next) ;
    if (!name || !WhInventoryPortAvailable(name->PortNumber, retiredPorts)) return NULL;
    return name;
}

BOOLEAN WhStorageSharedPort(PDEVICE_OBJECT port)
{
    WH_NAME *name;
    unsigned int changes = 0;
    BOOLEAN found;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    name = inventoryFindPort(port);
    found = (BOOLEAN)WhInventorySharePort(name ? &name->Dedicated : NULL, &changes);
    storageChanges += changes;
    KeReleaseSpinLock(&treeLock, old);
    return found;
}

NTSTATUS NTAPI WhStorageUnitUpdate(PDEVICE_OBJECT function, PDEVICE_OBJECT port,
    UCHAR path, UCHAR target, UCHAR lun, BOOLEAN publish)
{
    WH_NAME *name;
    WH_NODE *node;
    PDEVICE_OBJECT attached;
    unsigned int changes = 0;
    int result = WH_INV_UNIT_INVALID;
    KIRQL old;
    if (!function || !port || KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_PARAMETER;

    /* The provider can call during START_DEVICE on its own executor.
     * The PnP owner may be waiting for that executor. */
    KeAcquireSpinLock(&treeLock, &old);
    for (node = allNodes; node && node->FunctionDevice != function; node = node->NextAll) ;
    name = inventoryFindPort(port);
    if (node && name) {
        for (attached = node->Pdo->AttachedDevice; attached && attached != function;
             attached = attached->AttachedDevice) ;
        result = WhInventoryUpdateUnit(storageUnits, name, &name->Dedicated, node->Number,
            function, attached, attached ? port->DriverObject : NULL,
            attached ? attached->DriverObject : NULL,
            path, target, lun, publish, &changes);
        storageChanges += changes;
    }
    KeReleaseSpinLock(&treeLock, old);
    if (result == WH_INV_UNIT_OK) return STATUS_SUCCESS;
    if (result == WH_INV_UNIT_FULL) return STATUS_INSUFFICIENT_RESOURCES;
    return STATUS_NO_SUCH_DEVICE;
}

static void retirePort(WH_NAME *name)
{
    storageChanges += WhInventoryRetirePort(storageUnits, name, name->PortNumber, retiredPorts);
    name->PortNumber = WK_HOST_INV_UNKNOWN;
}

static void forgetName(PDEVICE_OBJECT device)
{
    WH_NAME **link, *gone = NULL;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    for (link = &names; *link; link = &(*link)->Next)
        if ((*link)->Device == device) { gone = *link; retirePort(gone); *link = gone->Next; break; }
    KeReleaseSpinLock(&treeLock, old);
    WhFree(gone);
    WhForgetStartRecord(device);
}

/* Devices whose deletion waits for the devices attached above them: a
 * fixed table, so that holding a deletion never depends on an allocation;
 * once it is full, the device's own extension holds the request
 * (WhMarkDeletePending): the start record every device WhIoCreateDevice
 * made has, or the WH_PDO of a PDO the host made itself. */
#define WH_DEFERRED_MAX 64
static void *deferred[WH_DEFERRED_MAX];

/* IoDeleteDevice for hosted drivers. A WDM bus driver deletes a missing
 * child's PDO in IRP_MN_REMOVE_DEVICE, which reaches it before the function
 * driver and filters above have detached (they detach after the request
 * returns to them), and Windows 2000's I/O manager lets it; NT 4.0 stops
 * with DEVICE_REFERENCE_COUNT_NOT_ZERO (0x36) when a device is deleted with
 * a device still attached. The host holds such a deletion until the last
 * device above detaches (WhCompleteDeferredDelete, from IoDetachDevice). */
static void deleteHostedObject(PDEVICE_OBJECT device)
{
    WH_DRIVER *d = WhDriverFromObject(device->DriverObject);
    KIRQL old;
    if (d) WhReleaseDetectionClaims(device->DriverObject, device);
    IoDeleteDevice(device);
    if (!d) return;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhUnloadDrop(&d->Rundown.DeviceObjects, &d->Rundown.ReferencesUnknown);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

typedef struct WH_DETACHING {
    struct WH_DETACHING *Next;
    PDEVICE_OBJECT Target;
    BOOLEAN Delete;
} WH_DETACHING;
static WH_DETACHING *detaching;

static WH_DETACHING *findDetach(PDEVICE_OBJECT device)
{
    WH_DETACHING *op;
    for (op = detaching; op && op->Target != device; op = op->Next) ;
    return op;
}

/* The caller owns the stack record until finishDetach unlinks it. */
static void beginDetach(WH_DETACHING *op, PDEVICE_OBJECT target, BOOLEAN delete)
{
    op->Target = target;
    op->Delete = delete;
    op->Next = detaching;
    (void)WK_XCHG_PTR(&detaching, op);
}

static void finishDetach(WH_DETACHING *op)
{
    WH_DETACHING **link;
    for (link = &detaching; *link != op; link = &(*link)->Next) ;
    *link = op->Next;
}

/* A deletion asked for and not yet given to anyone who may carry it out:
 * WhIoDeleteDevice's stack record while it takes the device's idle entry
 * away. */
typedef struct WH_DELETING {
    struct WH_DELETING *Next;
    PDEVICE_OBJECT Device;
} WH_DELETING;
static WH_DELETING *deletions;

/* Whether the device's deletion has been asked for: being asked, on its way
 * with a detach, held for the devices above in the table, or held in the
 * device's own record. The caller holds the tree lock. */
static BOOLEAN deletionBegun(PDEVICE_OBJECT device)
{
    WH_DELETING *asked;
    WH_DETACHING *op;
    unsigned i;
    for (asked = deletions; asked; asked = asked->Next)
        if (asked->Device == device) return TRUE;
    op = findDetach(device);
    if (op && op->Delete) return TRUE;
    for (i = 0; i < WH_DEFERRED_MAX; ++i)
        if (deferred[i] == device) return TRUE;
    return WhDeletePending(device);
}

BOOLEAN WhDeletionBegun(PDEVICE_OBJECT device)
{
    BOOLEAN begun;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    begun = deletionBegun(device);
    KeReleaseSpinLock(&treeLock, old);
    return begun;
}

VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device)
{
    KIRQL old;
    WH_DELETING asked, **link;
    WH_DETACHING *op, direct;
    WH_NAME *name;
    int result;
    /* Idle detection first (design record 0185, section 1.4): the deletion
     * is on record, so that no entry comes after the forget, and nobody
     * else can carry it out yet, a detach on its way included. */
    KeAcquireSpinLock(&treeLock, &old);
    asked.Device = device;
    asked.Next = deletions;
    deletions = &asked;
    KeReleaseSpinLock(&treeLock, old);
    WkPoIdleForget(device);
    KeAcquireSpinLock(&treeLock, &old);
    for (link = &deletions; *link != &asked; link = &(*link)->Next) ;
    *link = asked.Next;
    op = findDetach(device);
    if (op) {
        op->Delete = TRUE;
        result = 1;
    } else {
        result = WhDeferDelete(deferred, WH_DEFERRED_MAX, device, device->AttachedDevice != NULL);
        if (result < 0 && WhMarkDeletePending(device)) result = 1;
    }
    if (result) {
        /* Stop advertising a port as soon as its owner requests deletion. */
        for (name = names; name; name = name->Next)
            if (name->Device == device) { retirePort(name); break; }
    }
    if (!result) {
        if (!NT_SUCCESS(ObReferenceObjectByPointer(device, 0, NULL, KernelMode))) {
            KeReleaseSpinLock(&treeLock, old);
            WhLog("host: could not pin %p for deletion\n", device);
            return;
        }
        (void)WhTakeDeferredDelete(deferred, WH_DEFERRED_MAX, device, FALSE);
        (void)WhTakeDeletePending(device);
        beginDetach(&direct, device, TRUE);
    }
    KeReleaseSpinLock(&treeLock, old);
    if (result < 0) WhLog("host: deletion of %p: no table room and no record to hold it; device kept\n", device);
    if (result) return;
    forgetName(device);
    deleteHostedObject(device);
    KeAcquireSpinLock(&treeLock, &old);
    finishDetach(&direct);
    KeReleaseSpinLock(&treeLock, old);
    ObDereferenceObject(device);
}

/* The NT 4 DDK names IoAttachDeviceByPointer in ntddk.h. The NT 3.1, 3.5
 * and 3.51 exports walk to the top, install the forward attachment and
 * adjust StackSize. Their paired IoDetachDevice clears that forward link
 * and checks the kernel's own delete-pending state. Let the kernel own
 * the connection on those systems too. */
typedef PDEVICE_OBJECT (NTAPI *WH_ATTACH)(PDEVICE_OBJECT, PDEVICE_OBJECT);
typedef NTSTATUS (NTAPI *WH_ATTACH_POINTER)(PDEVICE_OBJECT, PDEVICE_OBJECT);

PDEVICE_OBJECT NTAPI WhIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    WH_ATTACH attach = (WH_ATTACH)WhSystemRoutine("IoAttachDeviceToDeviceStack");
    WH_ATTACH_POINTER byPointer = NULL;
    PDEVICE_OBJECT below = NULL, top = NULL, scan;
    KIRQL old;
    if (!attach) byPointer = (WH_ATTACH_POINTER)WhSystemRoutine("IoAttachDeviceByPointer");
    KeAcquireSpinLock(&treeLock, &old);
    for (scan = target; scan && !findDetach(scan); scan = scan->AttachedDevice) top = scan;
    if (!scan) {
        if (attach) below = attach(source, target);
        else if (byPointer && NT_SUCCESS(byPointer(source, top))) {
            for (below = top; below && below->AttachedDevice != source; below = below->AttachedDevice) ;
            if (below) {
                source->AlignmentRequirement = below->AlignmentRequirement;
                source->Flags |= below->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO);
            }
        }
    }
    if (below && below->DriverObject != source->DriverObject) {
        KIRQL beforePin;
        WH_DRIVER *owner;
        KeAcquireSpinLock(&WhGlobalLock, &beforePin);
        owner = WhDriverFromObject(below->DriverObject);
        /* Detach cannot revoke references the filter kept on its own. */
        if (owner) owner->InboundAttachment = TRUE;
        KeReleaseSpinLock(&WhGlobalLock, beforePin);
    }
    KeReleaseSpinLock(&treeLock, old);
    return below;
}

VOID NTAPI WhIoDetachDevice(PDEVICE_OBJECT target)
{
    WH_DETACHING op;
    PDEVICE_OBJECT above;
    KIRQL old;
    BOOLEAN lost = FALSE;
    KeAcquireSpinLock(&treeLock, &old);
    above = target->AttachedDevice;
    if (!above || findDetach(target)) { KeReleaseSpinLock(&treeLock, old); return; }
    if (!NT_SUCCESS(ObReferenceObjectByPointer(above, 0, NULL, KernelMode))) {
        KeReleaseSpinLock(&treeLock, old);
        WhLog("host: could not pin %p for detach\n", above);
        return;
    }
    if (!NT_SUCCESS(ObReferenceObjectByPointer(target, 0, NULL, KernelMode))) {
        KeReleaseSpinLock(&treeLock, old);
        ObDereferenceObject(above);
        WhLog("host: could not pin %p for detach\n", target);
        return;
    }
    beginDetach(&op, target, FALSE);
    KeReleaseSpinLock(&treeLock, old);

    /* Native detach can run its unload path. Keep the two references until
     * all tree walks that could see the old link have passed the barrier. */
    IoDetachDevice(target);
    KeAcquireSpinLock(&treeLock, &old);
    if (WhTakeDeferredDelete(deferred, WH_DEFERRED_MAX, target, target->AttachedDevice != NULL) ||
        (!target->AttachedDevice && WhTakeDeletePending(target)))
        op.Delete = TRUE;
    if (op.Delete && !target->AttachedDevice) {
        KeReleaseSpinLock(&treeLock, old);
        forgetName(target);
        deleteHostedObject(target);
        KeAcquireSpinLock(&treeLock, &old);
    } else if (op.Delete) {
        if (WhDeferDelete(deferred, WH_DEFERRED_MAX, target, TRUE) < 0 && !WhMarkDeletePending(target))
            lost = TRUE;
    }
    finishDetach(&op);
    KeReleaseSpinLock(&treeLock, old);
    if (lost) WhLog("host: deletion of %p: no table room and no record to hold it; device kept\n", target);
    ObDereferenceObject(above);
    ObDereferenceObject(target);
}

/* IoGetAttachedDevice and IoGetAttachedDeviceReference for kernels that do
 * not export them (hkernel.c's fallback table): no NT 3.1 to 4.0 kernel
 * exports IoGetAttachedDeviceReference, so a driver's call always comes here;
 * NT 3.51 and 4.0 export IoGetAttachedDevice, whose kernel copy is used there
 * and, as on Windows, gives the pointer without a reference. Both walk a
 * stack as the host's other walks do, under the tree lock; the reference is
 * taken before the lock is let go, so the detach barrier above covers it. */
PDEVICE_OBJECT NTAPI WhIoGetAttachedDevice(PDEVICE_OBJECT device)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    while (device->AttachedDevice) device = device->AttachedDevice;
    KeReleaseSpinLock(&treeLock, old);
    return device;
}

/* A power request is admitted here, once: not to a stack a device of which is
 * being deleted or detached from (design record 0185, section 1.4). The
 * kernel's IoDetachDevice clears a link outside the tree lock, so each link
 * is read once. */
static PDEVICE_OBJECT referenceAttachedDevice(PDEVICE_OBJECT device, BOOLEAN power)
{
    PDEVICE_OBJECT above;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    while (!(power && (findDetach(device) || deletionBegun(device))) &&
           (above = *(PDEVICE_OBJECT volatile *)&device->AttachedDevice) != NULL)
        device = above;
    if (power && (findDetach(device) || deletionBegun(device))) device = NULL;
    else if (power && device->DriverObject != WhBusDriver &&
        !WhHoldDriverCallback(device->DriverObject)) device = NULL;
    if (device) ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    KeReleaseSpinLock(&treeLock, old);
    return device;
}

PDEVICE_OBJECT NTAPI WhIoGetAttachedDeviceReference(PDEVICE_OBJECT device)
{
    return referenceAttachedDevice(device, FALSE);
}

PDEVICE_OBJECT WhReferencePowerTarget(PDEVICE_OBJECT device)
{
    return referenceAttachedDevice(device, TRUE);
}

void WhReleasePowerTarget(PDEVICE_OBJECT device)
{
    PDRIVER_OBJECT object = device->DriverObject;
    ObDereferenceObject(device);
    if (object != WhBusDriver) WhReleaseDriverCallback(object);
}

/* -------------------------------------------------------------- nodes */

/* A node found from any device of its stack, with a reference the caller
 * gives back with WhNodeRelease: a driver's call (IoGetDeviceProperty and
 * the rest) may run while the PnP thread takes the node out of the tree,
 * and the node is freed only at its last release. */
WH_NODE *WhNodeFromDevice(PDEVICE_OBJECT device)
{
    WH_NODE *n, *found = NULL;
    KIRQL old;
    if (!device) return NULL;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n && !found; n = n->NextAll) {
        PDEVICE_OBJECT d;
        for (d = n->Pdo; d; d = n->RemoveComplete ? NULL : d->AttachedDevice)
            if (d == device) { found = n; break; }
    }
    if (found) ++found->Refs;
    KeReleaseSpinLock(&treeLock, old);
    return found;
}

/* The recorded power state of a device of the tree, unknown for another. A
 * copy taken under the tree lock and no reference to the node: idle
 * detection's tick asks under WkSvcLock, which a node's last release takes
 * (WkNoticeDrop). */
DEVICE_POWER_STATE WhNodePower(PDEVICE_OBJECT device)
{
    WH_NODE *n;
    DEVICE_POWER_STATE power = PowerDeviceUnspecified;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n; n = n->NextAll) {
        PDEVICE_OBJECT d;
        for (d = n->Pdo; d && d != device; d = n->RemoveComplete ? NULL : d->AttachedDevice) ;
        if (d) { power = n->Power; break; }
    }
    KeReleaseSpinLock(&treeLock, old);
    return power;
}

/* A registration on a node keeps its number, which is never given twice, and
 * no pointer: a node freed while a driver is still registered leaves nothing
 * to reach. 0 is no target. */
static PVOID targetOf(WH_NODE *n) { return (PVOID)(ULONG_PTR)(n->Number + 1); }

/* Up to DISPATCH_LEVEL: nothing found outlives the lock. */
PVOID WhNodeTarget(PDEVICE_OBJECT device)
{
    WH_NODE *n;
    PVOID target = NULL;
    KIRQL old;
    if (!device) return NULL;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n && !target; n = n->NextAll) {
        PDEVICE_OBJECT d;
        for (d = n->Pdo; d; d = n->RemoveComplete ? NULL : d->AttachedDevice)
            if (d == device) { target = targetOf(n); break; }
    }
    KeReleaseSpinLock(&treeLock, old);
    return target;
}

/* Those registered on the node are told it is gone, once between a start and
 * the next removal: before its IRP_MN_REMOVE_DEVICE, or after its
 * IRP_MN_SURPRISE_REMOVAL. The PnP lock is held. */
static void tellGone(WH_NODE *n)
{
    if (!n->TargetLive) return;
    n->TargetLive = FALSE;
    WkNotifyTarget(targetOf(n), WK_TARGET_COMPLETE);
}

void WhNodeRelease(WH_NODE *n)
{
    KIRQL old;
    LONG left;
    if (!n) return;
    KeAcquireSpinLock(&treeLock, &old);
    left = --n->Refs;
    KeReleaseSpinLock(&treeLock, old);
    if (left) return;
    /* A published function's PDO may be taken again only once no reader of
     * its node is left (design record 0037, section 3.1). */
    if (n->HostPdo) WhPubNodeFreed(n->HostPdo, n);
    WkNoticeDrop(n);
    WhFree(n);
}

/* Whether the device an interface's target names (its PDO's name, and a
 * reference string behind it) has started; a device that is gone holds
 * nothing up. owner is for comparing only. */
BOOLEAN WhNodeStarted(PCWSTR target, PVOID *owner)
{
    WH_NODE *n;
    BOOLEAN started = TRUE;
    KIRQL old;
    WCHAR text[160];                   /* the caller's may be paged */
    ULONG length;
    WhWcsCopy(text, target, 160);
    *owner = NULL;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n; n = n->NextAll) {
        for (length = 0; n->Name[length] && n->Name[length] == text[length]; ++length) ;
        if (!length || n->Name[length] || (text[length] && text[length] != L'\\')) continue;
        *owner = n;
        started = n->InterfacesReady;
        break;
    }
    KeReleaseSpinLock(&treeLock, old);
    return started;
}

/* Only from the PnP thread with the PnP lock held: nodes leave the tree
 * only there, so the pointer stays good while the lock is held. */
static WH_NODE *nodeByNumber(ULONG number)
{
    WH_NODE *n;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n && n->Number != number; n = n->NextAll) ;
    KeReleaseSpinLock(&treeLock, old);
    return n;
}

WH_NODE *WhNodeCreate(WH_NODE *parent, PDEVICE_OBJECT pdo, WH_PDO *hostPdo)
{
    WH_NODE *n = WhAlloc(NonPagedPool, sizeof(*n)), **link;
    KIRQL old;
    if (!n) return NULL;
    WhZero(n, sizeof(*n));
    n->Pdo = pdo;
    n->HostPdo = hostPdo;
    n->Parent = parent;
    n->Power = PowerDeviceD0;
    n->State = WH_NODE_ADDED;
    n->Refs = 1;                       /* the tree's */
    if (hostPdo) WhWcsCopy(n->Name, hostPdo->Name, 48);
    else WhDeviceName(pdo, n->Name, 48);
    KeAcquireSpinLock(&treeLock, &old);
    if (!WhNodeNumberLeft(nextNumber)) {
        KeReleaseSpinLock(&treeLock, old);
        WhFree(n);
        return NULL;
    }
    n->Number = nextNumber++;
    if (parent) {
        for (link = &parent->Child; *link; link = &(*link)->Sibling) ;
        *link = n;
    }
    if (lastNode) lastNode->NextAll = n; else allNodes = n;
    lastNode = n;
    KeReleaseSpinLock(&treeLock, old);
    return n;
}

BOOLEAN WhBootStorageArrived(void)
{
    return (BOOLEAN)WK_LOAD(&bootStorageArrived);
}

ULONG WhNodesMade(BOOLEAN *pending)
{
    KIRQL old;
    ULONG n;
    KeAcquireSpinLock(&treeLock, &old);
    n = nextNumber;
    *pending = (BOOLEAN)(workQueued || pnpRunning || customFirst || asyncFirst ||
                         customRunning[FALSE] || customRunning[TRUE] || anyPending());
    KeReleaseSpinLock(&treeLock, old);
    return n;
}

/* Takes a node out of the tree and drops the tree's reference; its children
 * must be gone. A lookup still holding it frees it at its release. */
static void nodeDelete(WH_NODE *n)
{
    WH_NODE **link, *previous = NULL, *p;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    if (n->Parent) {
        for (link = &n->Parent->Child; *link && *link != n; link = &(*link)->Sibling) ;
        if (*link) *link = n->Sibling;
    }
    for (p = allNodes; p && p != n; p = p->NextAll) previous = p;
    if (p) {
        if (previous) previous->NextAll = n->NextAll; else allNodes = n->NextAll;
        if (lastNode == n) lastNode = previous;
    }
    n->Gone = TRUE;
    n->Parent = n->Child = n->Sibling = n->NextAll = NULL;
    KeReleaseSpinLock(&treeLock, old);
    /* XP disables a removed device's interfaces; their identity and
     * parameters stay for its return (IoSetDeviceInterfaceState, WDK). */
    WhDisableDeviceInterfaces(n->Name);
    WhRetireTransientInterfaces(n);
    WhNodeRelease(n);
}

static void *opFirstChild(void *n) { return ((WH_NODE *)n)->Child; }
static void *opNextSibling(void *n) { return ((WH_NODE *)n)->Sibling; }
static void *opParent(void *n) { return ((WH_NODE *)n)->Parent; }
static const WH_TREE_OPS treeOps = { opFirstChild, opNextSibling, opParent };

static BOOLEAN hasStack(WH_NODE *n)
{
    return !n->RemoveComplete && n->Pdo->AttachedDevice != NULL;
}

static void setRemoveComplete(WH_NODE *n, BOOLEAN complete)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    n->RemoveComplete = complete;
    KeReleaseSpinLock(&treeLock, old);
}

/* Each driver counts the started stacks it is in, as function or filter
 * (HostDevices). */
static void countStack(WH_NODE *n, LONG delta)
{
    ULONG i;
    if (n->Function) n->Function->Devices += delta;
    for (i = 0; i < n->LowerCount; ++i) n->Lower[i]->Devices += delta;
    for (i = 0; i < n->UpperCount; ++i) n->Upper[i]->Devices += delta;
}

static const char *stateName(ULONG state)
{
    static const char *const text[] = { "added", "started", "stopped", "surprise", "removed", "failed", "no-driver" };
    return state < sizeof(text) / sizeof(text[0]) ? text[state] : "?";
}

/* ---------------------------------------------------------- driver choice */

static BOOLEAN multiHas(PCWSTR multi, PCWSTR id)
{
    PCWSTR p;
    if (!multi) return FALSE;
    for (p = multi; *p; p += WhWcsLen(p) + 1) if (WhIdEqual((const WH_WCHAR *)p, (const WH_WCHAR *)id)) return TRUE;
    return FALSE;
}

/* Whether HOSTCTL recorded the driver as the function driver for this ID:
 * an INF that installs a service for a device without SPSVCINST_ASSOCSERVICE
 * (rdcucmf.inf's AddService=rdcucm,,...) names a filter, not the function
 * driver. With no record the driver is taken as the function driver, as
 * the host did before records were kept. */
BOOLEAN WhDriverIsFunction(WH_DRIVER *driver, PCWSTR id)
{
    HANDLE key;
    ULONG value = 1, bytes = 4, type;
    if (NT_SUCCESS(WhOpenAddReg(driver, id, NULL, &key))) {
        if (!NT_SUCCESS(WhQueryValue(key, L"Function", &type, &value, &bytes)) || type != REG_DWORD) value = 1;
        ZwClose(key);
    }
    return value != 0;
}

WH_DRIVER *WhDriverByService(PCWSTR service)
{
    WH_DRIVER *d;
    for (d = WhDrivers; d; d = d->Next)
        if (WhIdEqual((const WH_WCHAR *)d->Service, (const WH_WCHAR *)service)) return d;
    return NULL;
}

/* The function driver for a node: its IDs in rank order (hardware IDs, then
 * compatible IDs), and for each the first hosted driver that lists it as its
 * function driver and has an AddDevice routine. */
static WH_DRIVER *functionFor(WH_NODE *n, PWCHAR matched, ULONG capacity)
{
    PCWSTR lists[2], id;
    ULONG l;
    WH_DRIVER *d;
    lists[0] = n->HardwareIds;
    lists[1] = n->CompatibleIds;
    for (l = 0; l < 2; ++l)
        for (id = lists[l]; *id; id += WhWcsLen(id) + 1)
            for (d = WhDrivers; d; d = d->Next)
                if (d->CanAdd && multiHas(d->HardwareIds, id) && WhDriverIsFunction(d, id)) {
                    WhWcsCopy(matched, id, capacity);
                    return d;
                }
    return NULL;
}

/* The first of a node's IDs a driver lists (for a driver installed for the
 * device only as a filter). */
static BOOLEAN firstId(WH_DRIVER *d, WH_NODE *n, PWCHAR out, ULONG capacity)
{
    PCWSTR lists[2], id;
    ULONG l;
    lists[0] = n->HardwareIds;
    lists[1] = n->CompatibleIds;
    for (l = 0; l < 2; ++l)
        for (id = lists[l]; *id; id += WhWcsLen(id) + 1)
            if (multiHas(d->HardwareIds, id)) { WhWcsCopy(out, id, capacity); return TRUE; }
    return FALSE;
}

/* ----------------------------------------------------------- the device key */

static void appendHex8(PWCHAR out, ULONG value, ULONG capacity) { WhWcsAppendHex(out, value, 8, capacity); }

/* Whether a node's device is there: its bus driver reports it, and those
 * above it. A node that has gone can wait for a program to close it. One
 * that HOSTCTL ejects waits too, while the device is still in its socket. */
static BOOLEAN deviceThere(WH_NODE *n)
{
    for (; n; n = n->Parent)
        if (n->Wait == WH_WAIT_SUBTREE || (n->State == WH_NODE_SURPRISE && n->Wait != WH_WAIT_BELOW) ||
            (!n->Reported && !n->HostPdo)) return FALSE;
    return TRUE;
}

/* Another device that is there and has the key KEY. */
static WH_NODE *keyHolder(WH_NODE *n, PCWSTR key)
{
    WH_NODE *other;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    for (other = allNodes; other; other = other->NextAll)
        if (other != n && WhIdEqual((const WH_WCHAR *)other->KeyPath, (const WH_WCHAR *)key) && deviceThere(other)) break;
    KeReleaseSpinLock(&treeLock, old);
    return other;
}

/* KEY's first CHARS characters with where the device is: its parent's key
 * and, where the bus driver tells it, its place there. NUMBER tells more
 * devices of one place apart. A long key loses its end, not this. */
static void placeKey(WH_NODE *n, PWCHAR key, ULONG chars, ULONG number, ULONG capacity)
{
    if (chars > capacity - 32) chars = capacity - 32;
    key[chars] = 0;
    WhWcsAppend(key, L"&", capacity);
    appendHex8(key, WhKeyHash((const WH_WCHAR *)n->Parent->KeyPath), capacity);
    if (n->Caps.Address != (ULONG)-1) {
        WhWcsAppend(key, L"&", capacity);
        appendHex8(key, n->Caps.Address, capacity);
    }
    if (!number) return;
    WhWcsAppend(key, L"&", capacity);
    WhWcsAppendDec(key, number, capacity);
}

/* A bus driver can call the instance IDs of two devices unique that are
 * equal: two adapters of one serial number, or a child named after a number
 * its adapter has not got. The second one's key then says where it is; it
 * keeps that key there, in whatever order the devices come later. The PnP
 * lock's owner calls it, so no other node gets a key or goes meanwhile. */
static void ownKey(WH_NODE *n, PWCHAR key, ULONG capacity)
{
    WCHAR plain[160];
    ULONG chars = (ULONG)WhWcsLen(key), number;
    WH_NODE *holder;
    WhWcsCopy(plain, key, 160);
    placeKey(n, key, chars, 0, capacity);
    if (WhDeviceKeyExists(key) && !keyHolder(n, key)) return;
    WhWcsCopy(key, plain, capacity);
    holder = keyHolder(n, key);
    if (!holder) return;
    WhLog("host: node %u: its ID is node %u's too, a key of its own for its place\n", n->Number, holder->Number);
    placeKey(n, key, chars, 0, capacity);
    for (number = 2; number < 1000 && keyHolder(n, key); ++number) {
        WhWcsCopy(key, plain, capacity);
        placeKey(n, key, chars, number, capacity);
    }
}

/* Devices\<key> of a hosted driver's child: its device ID and instance ID,
 * with the parent's key folded in when the child's instance ID is unique
 * only among its siblings (capabilities UniqueID FALSE), as Windows 2000
 * qualifies such instance IDs with its parent. */
static void childKey(WH_NODE *n)
{
    WCHAR key[160], part[128];
    ULONG capacity = sizeof(key) / sizeof(WCHAR);
    WhIdKeyName((const WH_WCHAR *)n->DeviceId, (WH_WCHAR *)key, capacity);
    WhWcsAppend(key, L"#", capacity);
    if (!(n->HaveCaps && n->Caps.UniqueID) && n->Parent) {
        appendHex8(key, WhKeyHash((const WH_WCHAR *)n->Parent->KeyPath), capacity);
        WhWcsAppend(key, L"&", capacity);
    }
    WhIdKeyName((const WH_WCHAR *)n->InstanceId, (WH_WCHAR *)part, 128);
    WhWcsAppend(key, part, capacity);
    if (n->HaveCaps && n->Caps.UniqueID && n->Parent) ownKey(n, key, capacity);
    WhNodePublishKey(n, key);
}

/* ------------------------------------------------------- asking a child */

static void takeText(PWCHAR out, ULONG capacity, ULONG_PTR information, BOOLEAN multi)
{
    PWCHAR text = (PWCHAR)information;
    out[0] = 0;
    if (capacity > 1) out[1] = 0;
    if (!text) return;
    if (multi) {
        ULONG n = WhMultiLength((const WH_WCHAR *)text);
        if (n > capacity) {
            /* Keep whole strings only and end the list properly. */
            ULONG used = 0;
            PCWSTR p;
            for (p = text; *p; p += WhWcsLen(p) + 1) {
                ULONG len = (ULONG)WhWcsLen(p) + 1;
                if (used + len + 1 > capacity) break;
                WhCopy(out + used, p, len * sizeof(WCHAR));
                used += len;
            }
            out[used] = 0;
        } else WhCopy(out, text, n * sizeof(WCHAR));
    } else WhWcsCopy(out, text, capacity);
    ExFreePool(text);
}

static void askChild(WH_NODE *n)
{
    ULONG_PTR info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_ID, (PVOID)BusQueryDeviceID, NULL, &info))) takeText(n->DeviceId, 128, info, FALSE);
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_ID, (PVOID)BusQueryHardwareIDs, NULL, &info))) takeText(n->HardwareIds, 512, info, TRUE);
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_ID, (PVOID)BusQueryCompatibleIDs, NULL, &info))) takeText(n->CompatibleIds, 256, info, TRUE);
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_ID, (PVOID)BusQueryInstanceID, NULL, &info))) takeText(n->InstanceId, 64, info, FALSE);
    /* A device ID with no hardware IDs is matched by its device ID, as
     * setup does. */
    if (!n->HardwareIds[0] && n->DeviceId[0]) {
        WhWcsCopy(n->HardwareIds, n->DeviceId, 511);
        n->HardwareIds[WhWcsLen(n->HardwareIds) + 1] = 0;
    }
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_DEVICE_TEXT, (PVOID)DeviceTextDescription, (PVOID)0x409, &info)))
        takeText(n->Description, 64, info, FALSE);
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_DEVICE_TEXT, (PVOID)DeviceTextLocationInformation, (PVOID)0x409, &info)))
        takeText(n->Location, 64, info, FALSE);
    WhZero(&n->Caps, sizeof(n->Caps));
    n->Caps.Size = sizeof(n->Caps);
    n->Caps.Version = 1;
    n->Caps.Address = n->Caps.UINumber = (ULONG)-1;
    n->HaveCaps = NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_CAPABILITIES, &n->Caps, NULL, NULL));
    info = 0;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_BUS_INFORMATION, NULL, NULL, &info)) && info) {
        PPNP_BUS_INFORMATION b = (PPNP_BUS_INFORMATION)info;
        n->BusType = b->BusTypeGuid;
        n->LegacyBus = b->LegacyBusType;
        n->BusNumber = b->BusNumber;
        n->HaveBusInfo = TRUE;
        ExFreePool(b);
    }
}

/* ------------------------------------------------------------ the stack */

static ULONG readFilters(WH_NODE *n, PCWSTR value, WH_DRIVER **out, ULONG max)
{
    WCHAR list[128];
    HANDLE key;
    ULONG count = 0, pass;
    for (pass = 0; pass < 2; ++pass) {
        ULONG bytes = sizeof(list) - 4, type;
        PCWSTR p;
        if (!NT_SUCCESS(WhOpenDeviceKey(n->Pdo, (BOOLEAN)(pass == 0), KEY_READ, &key))) continue;
        WhZero(list, sizeof(list));
        if (NT_SUCCESS(WhQueryValue(key, value, &type, list, &bytes)) && (type == REG_MULTI_SZ || type == REG_SZ)) {
            for (p = list; *p && p < list + 126; p += WhWcsLen(p) + 1) {
                WH_DRIVER *d = WhDriverByService(p);
                ULONG i;
                if (!d || (!d->Ready && !d->CanAdd)) { WhLog("host: node %u %S names %S, which is not hosted\n", n->Number, value, p); continue; }
                if (d == n->Function) continue;
                for (i = 0; i < count && out[i] != d; ++i) ;
                if (i < count || count >= max) continue;
                if (!d->CanAdd) { WhLog("host: filter %S has no AddDevice\n", p); continue; }
                out[count++] = d;
            }
        }
        ZwClose(key);
    }
    return count;
}

typedef NTSTATUS (NTAPI *WH_ADD_DEVICE)(PDRIVER_OBJECT, PDEVICE_OBJECT);

/* Membership follows actual additions, including partial construction, and
 * does not depend on the started-stack statistics. */
static NTSTATUS addOne(WH_NODE *n, WH_DRIVER *d, ULONG slot, const char *role)
{
    WH_UNLOAD_DEVICE *member = &n->Membership[slot];
    PDEVICE_OBJECT before, after;
    NTSTATUS status = STATUS_UNSUCCESSFUL;
    KIRQL old, treeIrql;
    BOOLEAN marked, returned = FALSE;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (!d->Ready || !WhUnloadAddBegin(&d->Unload, member)) {
        KeReleaseSpinLock(&WhGlobalLock, old);
        return STATUS_INVALID_DEVICE_STATE;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    before = n->Pdo;
    while (before->AttachedDevice) before = before->AttachedDevice;
    marked = WhHostOutsideBegin();
    __try {
        status = ((WH_ADD_DEVICE)d->Object->DriverExtension->AddDevice)(d->Object, n->Pdo);
        returned = TRUE;
    } __finally {
        WhHostOutsideEnd(marked);
        KeAcquireSpinLock(&treeLock, &treeIrql);
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (!returned) d->Rundown.IrpsUnknown = 1;
        if (NT_SUCCESS(status)) {
            for (after = n->Pdo; after->AttachedDevice; after = after->AttachedDevice) ;
            if (after == before || after->DriverObject != d->Object)
                d->Rundown.IrpsUnknown = 1;
            else if (slot == WH_MAX_FILTERS) n->FunctionDevice = after;
        }
        WhUnloadAddEnd(&d->Unload, member, NT_SUCCESS(status));
        KeReleaseSpinLock(&WhGlobalLock, old);
        KeReleaseSpinLock(&treeLock, treeIrql);
    }
    WhLog("host: node %u %s %S AddDevice -> %x\n", n->Number, role, d->Service, status);
    return status;
}

/* A failed allocation leaves membership live. A pending dispatch can have
 * driver code still returning from completion on another thread. */
static NTSTATUS finalRemove(WH_NODE *n)
{
    WH_DRIVER *owners[2 * WH_MAX_FILTERS + 1];
    WH_DRIVER *bus;
    ULONG i;
    KIRQL old;
    NTSTATUS status;
    BOOLEAN completed = FALSE, pending = FALSE, returned = FALSE;
    KIRQL treeIrql;
    WH_NAME *name;
    if (n->RemoveComplete) return STATUS_SUCCESS;
    tellGone(n);
    /* A retained port must not acquire a new origin when this node restarts
     * with a new stack and the same node number. */
    KeAcquireSpinLock(&treeLock, &treeIrql);
    for (name = names; name; name = name->Next)
        if (name->StorageNode == n->Number) name->StorageNode = WK_HOST_INV_UNKNOWN;
    KeReleaseSpinLock(&treeLock, treeIrql);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    bus = WhDriverFromObject(n->Pdo->DriverObject);
    if (bus) WhUnloadHold(&bus->Rundown.PendingIrps, &bus->Rundown.IrpsUnknown);
    for (i = 0; i < sizeof(owners) / sizeof(owners[0]); ++i) {
        WH_UNLOAD_DEVICE *m = &n->Membership[i];
        WH_DRIVER *d = m->Owner ? CONTAINING_RECORD(m->Owner, WH_DRIVER, Unload) : NULL;
        owners[i] = d && WhUnloadRemoveBegin(&d->Unload, m) ? d : NULL;
        if (owners[i]) WhUnloadHold(&d->Rundown.PendingIrps, &d->Rundown.IrpsUnknown);
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    __try {
        status = WhSendRemove(n->Pdo, &completed, &pending);
        returned = TRUE;
    } __finally {
        KeAcquireSpinLock(&treeLock, &treeIrql);
        n->FunctionDevice = NULL;
        storageChanges += WhInventoryRemoveNodeUnits(storageUnits, n->Number);
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (bus) {
            if (pending || !returned) bus->Rundown.IrpsUnknown = 1;
            WhUnloadDrop(&bus->Rundown.PendingIrps, &bus->Rundown.IrpsUnknown);
        }
        for (i = 0; i < sizeof(owners) / sizeof(owners[0]); ++i) {
            WH_DRIVER *d = owners[i];
            PDEVICE_OBJECT stillAttached;
            if (!d) continue;
            if (pending || !returned) d->Rundown.IrpsUnknown = 1;
            WhUnloadDrop(&d->Rundown.PendingIrps, &d->Rundown.IrpsUnknown);
            for (stillAttached = n->Pdo->AttachedDevice; stillAttached; stillAttached = stillAttached->AttachedDevice)
                if (stillAttached->DriverObject == d->Object) break;
            WhUnloadRemoveFinish(&d->Unload, &n->Membership[i], completed && NT_SUCCESS(status) && !stillAttached);
        }
        /* Keep retries for incomplete requests and live unload memberships.
         * WH_NODE_FAILED alone also describes a bus still waiting for its children. */
        n->RemoveComplete = (BOOLEAN)(completed &&
            !WhUnloadNeedsRemove(n->Membership, sizeof(n->Membership) / sizeof(n->Membership[0])));
        if (n->RemoveComplete) n->StatePending = FALSE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        KeReleaseSpinLock(&treeLock, treeIrql);
    }
    /* Disabled at every removal, the node kept or not (a failed restart, an
     * explicit removal of the root): XP leaves no interface of a removed
     * device enabled (IoSetDeviceInterfaceState, WDK). */
    WhDisableDeviceInterfaces(n->Name);
    if (completed) WhRequestUnload();
    WhLog("host: node %u remove -> %x\n", n->Number, status);
    return status;
}

/* Lower filters, the function driver, upper filters: each AddDevice
 * attaches above what is there, so the stack is built bottom up as Windows
 * 2000 builds it. */
static NTSTATUS buildStack(WH_NODE *n)
{
    NTSTATUS status = STATUS_SUCCESS;
    PDEVICE_OBJECT d;
    ULONG i;
    BOOLEAN removed, wait = FALSE;
    KIRQL old;
    if (n->RemoveComplete && n->Pdo->AttachedDevice) return STATUS_DEVICE_BUSY;
    for (i = 0; i < sizeof(n->Membership) / sizeof(n->Membership[0]); ++i) {
        WH_UNLOAD_DEVICE *m = &n->Membership[i];
        WH_DRIVER *driver;
        if (m->Phase == WH_UNLOAD_ACTIVE || m->Phase == WH_UNLOAD_REMOVING)
            return STATUS_DEVICE_BUSY;
        if (i < WH_MAX_FILTERS) driver = i < n->LowerCount ? n->Lower[i] : NULL;
        else if (i == WH_MAX_FILTERS) driver = n->Function;
        else driver = i - WH_MAX_FILTERS - 1 < n->UpperCount ? n->Upper[i - WH_MAX_FILTERS - 1] : NULL;
        if (!driver) continue;
        KeAcquireSpinLock(&WhGlobalLock, &old);
        if (!driver->Ready) {
            unsigned phase = driver->Unload.Phase;
            if (phase == WH_UNLOAD_LOADED || phase == WH_UNLOAD_RESIDENT) {
                KeReleaseSpinLock(&WhGlobalLock, old);
                return STATUS_INVALID_DEVICE_STATE;
            }
            if (phase != WH_UNLOAD_RELOADING) driver->ReloadRequested = TRUE;
            wait = TRUE;
        }
        KeReleaseSpinLock(&WhGlobalLock, old);
    }
    if (wait) {
        n->ReloadWait = TRUE;
        WhQueueReload();
        return STATUS_DEVICE_NOT_READY;
    }
    removed = n->RemoveComplete;
    /* AddDevice can look up its new attachments as it builds the stack. */
    setRemoveComplete(n, FALSE);
    WhZero(n->Membership, sizeof(n->Membership));
    for (i = 0; i < n->LowerCount && NT_SUCCESS(status); ++i) status = addOne(n, n->Lower[i], i, "lower filter");
    if (NT_SUCCESS(status) && n->Function) status = addOne(n, n->Function, WH_MAX_FILTERS, "function");
    for (i = 0; i < n->UpperCount && NT_SUCCESS(status); ++i) status = addOne(n, n->Upper[i], WH_MAX_FILTERS + 1 + i, "upper filter");
    for (d = n->Pdo->AttachedDevice; d; d = d->AttachedDevice) d->Flags &= ~DO_DEVICE_INITIALIZING;
    if (!NT_SUCCESS(status)) {
        if (hasStack(n)) finalRemove(n);
        else if (removed && !WhUnloadNeedsRemove(n->Membership, sizeof(n->Membership) / sizeof(n->Membership[0])))
            setRemoveComplete(n, TRUE);
    }
    return status;
}

/* Its function driver is loaded later (record 0190). */
static BOOLEAN reservedNode(WH_NODE *n) { return (BOOLEAN)(WhHeldFor(n->HardwareIds) || WhHeldFor(n->CompatibleIds)); }

/* The INF settings of the drivers of LIST that are installed for the device
 * only as a filter, copied into its keys. HELD: the drivers that wait while
 * the host starts with Windows (record 0190); such an INF can name another
 * driver as the filter, which is loaded. */
static void applyFilterInfs(WH_NODE *n, WH_DRIVER *list, BOOLEAN held)
{
    WH_DRIVER *d;
    for (d = list; d; d = d->Next) {
        WCHAR filterId[96];
        if ((!held && !d->Ready) || d == n->Function || !firstId(d, n, filterId, 96) || WhDriverIsFunction(d, filterId)) continue;
        WhApplyAddReg(d, n, filterId);
    }
}

/* Chooses the drivers of a node and copies their INF settings into its keys:
 * the function driver's, and those of any driver installed for the device
 * only as a filter (whose .HW settings name it in UpperFilters). */
void WhNodeChooseDrivers(WH_NODE *n)
{
    WCHAR id[96];
    n->Function = functionFor(n, id, 96);
    /* WhNodeStart's condition for a device that waits itself: it is matched
     * again with all drivers, and nothing is written yet. */
    if (!n->Function && !n->UsbComposite && !hasStack(n) && reservedNode(n)) {
        n->LowerCount = n->UpperCount = 0;
        return;
    }
    applyFilterInfs(n, WhHeldDrivers(), TRUE);
    applyFilterInfs(n, WhDrivers, FALSE);
    if (n->Function) {
        WhApplyAddReg(n->Function, n, id);
        WhSetUsbDeviceName(n);
    }
    n->LowerCount = readFilters(n, L"LowerFilters", n->Lower, WH_MAX_FILTERS);
    n->UpperCount = readFilters(n, L"UpperFilters", n->Upper, WH_MAX_FILTERS);
}

static void removeBelow(WH_NODE *n);

/* Only this start's dispatch may claim a port for the node, even if it unwinds. */
static NTSTATUS nodeStartDispatch(WH_NODE *n, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    NTSTATUS status;
    inventoryStarting = n;
    __try {
        status = WhSendPnp(n->Pdo, IRP_MN_START_DEVICE, raw, translated, NULL);
    } __finally {
        inventoryStarting = NULL;
    }
    return status;
}

NTSTATUS WhNodeStart(WH_NODE *n, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    NTSTATUS status;
    DEVICE_CAPABILITIES caps;
    if (!n->Function && !n->UsbComposite && !hasStack(n) && reservedNode(n)) {
        n->State = WH_NODE_NODRIVER;
        return STATUS_NO_SUCH_DEVICE;
    }
    if (!n->Function && !n->UpperCount && !n->LowerCount && !(n->HaveCaps && n->Caps.RawDeviceOK) && !n->UsbComposite) {
        n->State = WH_NODE_NODRIVER;
        WhLog("host: node %u %S: no hosted driver\n", n->Number, n->DeviceId);
        return STATUS_NO_SUCH_DEVICE;
    }
    /* The walk that tells the stacks of the shutdown may be over. */
    if (WhShutdownBegun && !hasStack(n)) return STATUS_DEVICE_NOT_READY;
    n->ReloadWait = FALSE;
    if (n->HostPdo && n->HostPdo->UsbFunction) WhUsbCompositeOnline(n->HostPdo, TRUE);
    if (!hasStack(n)) {
        status = buildStack(n);
        if (!NT_SUCCESS(status)) {
            if (n->HostPdo && n->HostPdo->UsbFunction) WhUsbCompositeOnline(n->HostPdo, FALSE);
            n->State = n->ReloadWait ? WH_NODE_NODRIVER : WH_NODE_FAILED;
            return status;
        }
    }
    WhZero(&caps, sizeof(caps));
    caps.Size = sizeof(caps);
    caps.Version = 1;
    caps.Address = caps.UINumber = (ULONG)-1;
    if (NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_CAPABILITIES, &caps, NULL, NULL))) { n->Caps = caps; n->HaveCaps = TRUE; }
    status = nodeStartDispatch(n, raw, translated);
    WhLog("host: node %u %S start device -> %x\n", n->Number, n->Function ? n->Function->Service : L"(raw)", status);
    if (WhBootStorageStarted(n->DeviceId,
                             n->Function && WK_LOAD(&n->Function->BootScsiPort),
                             NT_SUCCESS(status)))
        WK_XCHG(&bootStorageArrived, 1);
    if (!NT_SUCCESS(status)) {
        /* A restarted bus driver keeps its children while stopped: when its
         * start fails they go first, surprise-removed and removed, before
         * the failed stack is removed. */
        if (n->Child) {
            WhLog("host: node %u failed with children: they go first\n", n->Number);
            removeBelow(n);
            return status;
        }
        n->State = WH_NODE_FAILED;
        finalRemove(n);
        return status;
    }
    n->State = WH_NODE_STARTED;
    n->PnpState = 0;
    n->TargetLive = TRUE;
    if (n->HostPdo) {
        POWER_STATE power;
        power.SystemState = PowerSystemWorking;
        WhSendPower(n->Pdo, IRP_MN_SET_POWER, SystemPowerState, power);
    }
    WhIoInvalidateDeviceState(n->Pdo);
    countStack(n, 1);
    n->EnumPending = TRUE;
    /* Tell of the interfaces now that the device can be opened. Serialize
     * the readiness flag and its notices against concurrent changes. */
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) return status;
    n->InterfacesReady = TRUE;
    if (WkNoticeStarted(n)) WhNoticesPending();
    WhInterfaceLockRelease();
    return STATUS_SUCCESS;
}

static BOOLEAN hostedComposite(WH_NODE *n)
{
    WH_DRIVER *bus;
    if (WhShutdownBegun || n->HostPdo || n->Child || n->Function || n->LowerCount || n->UpperCount ||
        !multiHas(n->CompatibleIds, L"USB\\COMPOSITE")) return FALSE;
    if (reservedNode(n)) return FALSE;
    bus = WhDriverFromObject(n->Pdo->DriverObject);
    if (!bus) return FALSE;
    return WhIdEqual((const WH_WCHAR *)bus->Service, (const WH_WCHAR *)L"rdcuehci") ||
           WhIdEqual((const WH_WCHAR *)bus->Service, (const WH_WCHAR *)L"rdcuuhci") ||
           WhIdEqual((const WH_WCHAR *)bus->Service, (const WH_WCHAR *)L"rdcuohci");
}

/* A new child of a hosted bus driver: what it is, its key, its drivers and
 * its start. */
static void setupChild(WH_NODE *n)
{
    askChild(n);
    childKey(n);
    WhNodeChooseDrivers(n);
    WhLog("host: node %u child of %u: %S (%S) instance %S -> %S\n", n->Number, n->Parent ? n->Parent->Number : 0,
          n->DeviceId, n->Description, n->InstanceId, n->Function ? n->Function->Service : L"no function driver");
    if (hostedComposite(n)) n->UsbComposite = WhUsbCompositeStart(n);
    WhNodeStart(n, NULL, NULL);
}

/* --------------------------------------------------------------- removal */

static NTSTATUS removeOne(WH_NODE *n)
{
    NTSTATUS status = finalRemove(n);
    if (n->State == WH_NODE_STARTED) countStack(n, -1);
    return status;
}

/* Forgets a node whose PDO its bus driver reported missing or deletes
 * with its parent: the PnP manager's reference to the PDO goes last. */
static void forget(WH_NODE *n)
{
    PDEVICE_OBJECT pdo = n->Pdo;
    BOOLEAN host = n->HostPdo != NULL;
    nodeDelete(n);
    if (!host) ObDereferenceObject(pdo);
}

/* Whether a program still has a device of the stack open: the I/O manager
 * counts each open in the device it was opened on (ReferenceCount). */
static ULONG openHandles(WH_NODE *n)
{
    PDEVICE_OBJECT d;
    ULONG count = 0;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    if (!n->RemoveComplete)
        for (d = n->Pdo; d; d = d->AttachedDevice) count += d->ReferenceCount;
    KeReleaseSpinLock(&treeLock, old);
    return count;
}

/* The handles still open on the surprise-removed devices of a subtree:
 * what every removal path waits for before a final IRP_MN_REMOVE_DEVICE
 * reaches one of them or a parent above. */
static ULONG subtreeOpen(WH_NODE *root)
{
    WH_NODE *n;
    ULONG count = 0;
    for (n = WhPostOrderFirst(&treeOps, root); n; n = WhPostOrderNext(&treeOps, root, n))
        if (n->State == WH_NODE_SURPRISE) count += openHandles(n);
    return count;
}

static void surpriseAll(WH_NODE *root, BOOLEAN withRoot)
{
    WH_NODE *n;
    for (n = WhPostOrderFirst(&treeOps, root); n; n = WhPostOrderNext(&treeOps, root, n))
        if ((withRoot || n != root) && !n->RemoveComplete &&
            (n->State == WH_NODE_STARTED || n->State == WH_NODE_STOPPED)) {
            NTSTATUS status = WhSendPnp(n->Pdo, IRP_MN_SURPRISE_REMOVAL, NULL, NULL, NULL);
            PDEVICE_OBJECT device;
            for (device = n->Pdo; device; device = device->AttachedDevice) {
                PVOID adapter = WhFindPortCls(device);
                if (adapter) WhPortClsSurprise(adapter, n->Name);
            }
            WhLog("host: node %u surprise removal -> %x\n", n->Number, status);
            if (n->State == WH_NODE_STARTED) countStack(n, -1);
            n->State = WH_NODE_SURPRISE;
            /* No query before (record 0005, section 3.8): a driver that
             * closes its handle now no longer holds the removal below. */
            tellGone(n);
            /* Its interfaces go now, not when the last handle closes. */
            WhDisableDeviceInterfaces(n->Name);
        }
}

/* REMOVE for every node of the subtree, children first, and the nodes and
 * their references dropped; the root too unless withRoot is FALSE. */
static void removeAll(WH_NODE *root, BOOLEAN withRoot)
{
    WH_NODE *n, *next;
    for (n = WhPostOrderFirst(&treeOps, root); n; n = next) {
        next = WhPostOrderNext(&treeOps, root, n);
        if (!withRoot && n == root) break;
        if (n->Wait) { n->Wait = 0; --surpriseWaiting; }
        if (n->State != WH_NODE_REMOVED ||
            WhUnloadNeedsRemove(n->Membership, sizeof(n->Membership) / sizeof(n->Membership[0])))
            finalRemove(n);
        forget(n);
    }
}

static void armSurprise(void);

/* A node's own final removal after its children's, the node kept in the
 * tree in the state it was given (failed, removed). */
static void finishBelow(WH_NODE *n)
{
    removeAll(n, FALSE);
    if (n->Wait) { n->Wait = 0; --surpriseWaiting; }
    removeOne(n);
    n->State = n->AfterState;
}

/* Idempotent: a node already held stays held once, counted once. */
static void holdBelow(WH_NODE *n, ULONG open, UCHAR after)
{
    WhLog("host: node %u: %u open handle(s) below, its removal waits for them\n", n->Number, open);
    n->AfterState = after;
    if (n->Wait == WH_WAIT_BELOW) return;
    if (!n->Wait) ++surpriseWaiting;
    n->Wait = WH_WAIT_BELOW;
    armSurprise();
}

/* What is below a node whose own stack is going (a failed restart):
 * surprise removal, then, once their handles are closed, their removal and
 * the node's. */
static void removeBelow(WH_NODE *n)
{
    ULONG open;
    surpriseAll(n, FALSE);
    open = subtreeOpen(n);
    n->State = WH_NODE_FAILED;
    if (open) { holdBelow(n, open, WH_NODE_FAILED); return; }
    n->AfterState = WH_NODE_FAILED;
    finishBelow(n);
}

static VOID NTAPI surpriseTick(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    KeAcquireSpinLockAtDpcLevel(&treeLock);
    surpriseRetry = TRUE;
    KeReleaseSpinLockFromDpcLevel(&treeLock);
    queueWorker();
}

static void armSurprise(void)
{
    LARGE_INTEGER due;
    due.QuadPart = -WK_S64C(10) * 1000 * 1000;    /* 1 s */
    KeSetTimer(&surpriseTimer, due, &surpriseDpc);
}

/* A subtree whose root its bus driver no longer reports: surprise removal
 * for what was started, children first; then, once no program has a device
 * of the subtree open, removal, children first, as Windows 2000 holds the
 * final IRP_MN_REMOVE_DEVICE of a surprise-removed device until its last
 * handle closes. Open handles are looked at again every second. */
static void depart(WH_NODE *root)
{
    ULONG open;
    WhLog("host: node %u %S is gone\n", root->Number, root->DeviceId);
    surpriseAll(root, TRUE);
    open = subtreeOpen(root);
    if (open) {
        WH_U32 waiting = (WH_U32)surpriseWaiting;
        WhLog("host: node %u: %u open handle(s), removal waits for them\n", root->Number, open);
        /* Counted once: a removal HOSTCTL eject already held (WH_WAIT_BELOW)
         * is taken over, not counted again (design record 0037, section 3.5). */
        root->Wait = (UCHAR)WhWaitHold(root->Wait, WH_WAIT_SUBTREE, &waiting);
        surpriseWaiting = waiting;
        armSurprise();
        return;
    }
    removeAll(root, TRUE);
}

/* A published function withdrawn (design record 0037, section 3.5): departed
 * as a child its bus driver no longer reports; one already departing is
 * left as it is. */
void WhNodeDepart(WH_NODE *n)
{
    if (n->Wait == WH_WAIT_SUBTREE) return;
    depart(n);
}

static void finishWaits(void)
{
    WH_NODE *n, *next;
    for (n = allNodes; n; n = next) {
        next = n->NextAll;
        if (!n->Wait || subtreeOpen(n)) continue;
        WhLog("host: node %u: the handles are closed\n", n->Number);
        /* next may be in n's subtree, which goes: start again from the top. */
        if (n->Wait == WH_WAIT_SUBTREE) removeAll(n, TRUE);
        else finishBelow(n);
        next = allNodes;
    }
    if (surpriseWaiting) armSurprise();
}

/* ---------------------------------------------------------- bus relations */

static void enumerate(WH_NODE *n)
{
    ULONG_PTR info = 0;
    PDEVICE_RELATIONS relations;
    NTSTATUS status;
    WH_NODE *c, *next;
    ULONG i, added = 0;
    if (n->State != WH_NODE_STARTED || n->Wait) return;
    if (n->UsbComposite) {
        for (c = n->Child; c; c = c->Sibling)
            if (c->State == WH_NODE_ADDED) setupChild(c);
        return;
    }
    status = WhSendPnp(n->Pdo, IRP_MN_QUERY_DEVICE_RELATIONS, (PVOID)BusRelations, NULL, &info);
    relations = (PDEVICE_RELATIONS)info;
    if (!NT_SUCCESS(status)) {
        /* No bus driver in the stack: nothing changes. */
        if (status != STATUS_NOT_SUPPORTED) WhLog("host: node %u bus relations -> %x\n", n->Number, status);
        return;
    }
    for (c = n->Child; c; c = c->Sibling) c->Reported = FALSE;
    for (i = 0; relations && i < relations->Count; ++i) {
        PDEVICE_OBJECT pdo = relations->Objects[i];
        for (c = n->Child; c && c->Pdo != pdo; c = c->Sibling) ;
        if (c) {
            c->Reported = TRUE;
            ObDereferenceObject(pdo);          /* known: the bus driver's new reference goes */
            continue;
        }
        /* New: the bus driver's reference is the PnP manager's, kept until removal. */
        c = WhNodeCreate(n, pdo, NULL);
        if (!c) { ObDereferenceObject(pdo); continue; }
        c->Reported = TRUE;
        c->State = WH_NODE_ADDED;
        c->EnumPending = FALSE;
        ++added;
    }
    WhLog("host: node %u bus relations: %u reported, %u new\n", n->Number, relations ? relations->Count : 0, added);
    if (relations) ExFreePool(relations);
    for (c = n->Child; c; c = next) {
        next = c->Sibling;
        /* A host PDO's node (a published function, record 0037) is not one
         * of the stack's bus relations: only its withdrawal departs it. */
        if (!c->Reported && !c->Wait && !c->HostPdo) depart(c);
    }
    for (c = n->Child; c; c = c->Sibling)
        if (c->State == WH_NODE_ADDED && !hasStack(c)) setupChild(c);
}

/* Only the PnP owner queries or acts on a node. It may remove this node
 * and its descendants, so the worker starts its next search at the head. */
static void queryDeviceState(WH_NODE *n)
{
    ULONG_PTR state = 0;
    ULONG open;
    if (!NT_SUCCESS(WhSendPnp(n->Pdo, IRP_MN_QUERY_PNP_DEVICE_STATE, NULL, NULL, &state))) return;
    n->PnpState = (ULONG)state;
    if ((state & PNP_DEVICE_REMOVED) &&
        (!n->HostPdo || WhPdoIsUsb(n->HostPdo) || n->HostPdo->Pub.Published)) {
        depart(n);
        return;
    }
    if (state & PNP_DEVICE_RESOURCE_REQUIREMENTS_CHANGED)
        WhLog("host: node %u requested resource rebalance; no runtime allocator\n", n->Number);
    if (state & (PNP_DEVICE_REMOVED | PNP_DEVICE_DISABLED | PNP_DEVICE_FAILED)) {
        UCHAR after = (state & (PNP_DEVICE_REMOVED | PNP_DEVICE_DISABLED)) ? WH_NODE_REMOVED : WH_NODE_FAILED;
        surpriseAll(n, TRUE);
        open = subtreeOpen(n);
        if (open) holdBelow(n, open, after);
        else {
            n->AfterState = after;
            finishBelow(n);
        }
    }
}

static void runDeviceStateQueries(void)
{
    KIRQL old;
    ULONG number = 0;
    for (;;) {
        WH_NODE *n;
        KeAcquireSpinLock(&treeLock, &old);
        for (n = allNodes; n && !(n->Number >= number && stateQueryReady(n)); n = n->NextAll) ;
        if (n) {
            n->StatePending = FALSE;
            number = n->Number + 1;
        }
        KeReleaseSpinLock(&treeLock, old);
        if (!n) break;
        queryDeviceState(n);
    }
}

void WhPnpRun(void)
{
    KIRQL old;
    BOOLEAN retry, retryAdd;
    KeAcquireSpinLock(&treeLock, &old);
    ++pnpRunning;
    retry = surpriseRetry;
    surpriseRetry = FALSE;
    retryAdd = reloadRetry;
    reloadRetry = FALSE;
    KeReleaseSpinLock(&treeLock, old);
    __try {
        if (retry) finishWaits();
        if (retryAdd) retryReloadNodes();
        WhPubRun();
        runDeviceStateQueries();
        for (;;) {
            WH_NODE *n;
            KIRQL old;
            KeAcquireSpinLock(&treeLock, &old);
            for (n = allNodes; n && !n->EnumPending; n = n->NextAll) ;
            if (n) n->EnumPending = FALSE;
            KeReleaseSpinLock(&treeLock, old);
            if (!n) break;
            enumerate(n);
        }
        /* An asynchronous report made while a PnP request is in dispatch
         * is told after that request has unwound (WDK,
         * IoReportTargetDeviceChangeAsynchronous): WhPnpRun's callers hold
         * the PnP lock, which the host holds over each request it sends, and
         * this point follows the pass's requests. The notification thread
         * never takes that lock, so a synchronous report from a lock holder
         * is still told. */
        if (asyncFirst) drainCustom(TRUE);
    } __finally {
        KeAcquireSpinLock(&treeLock, &old);
        --pnpRunning;
        KeReleaseSpinLock(&treeLock, old);
    }
}

/* After drivers were added (design record 0035, section 3): every node
 * left with no hosted driver is matched again and, where one now serves
 * it, started. The caller holds the PnP lock, so no node leaves the tree
 * meanwhile; nodes are taken by number, so one added by a start is seen. */
ULONG WhNodeRetryNoDriver(void)
{
    ULONG started = 0, number = 0;
    for (;;) {
        WH_NODE *n;
        KIRQL old;
        KeAcquireSpinLock(&treeLock, &old);
        for (n = allNodes; n && !(n->State == WH_NODE_NODRIVER && n->Number >= number); n = n->NextAll) ;
        KeReleaseSpinLock(&treeLock, old);
        if (!n) break;
        number = n->Number + 1;
        WhNodeChooseDrivers(n);
        if (hostedComposite(n)) n->UsbComposite = WhUsbCompositeStart(n);
        if (NT_SUCCESS(WhNodeStart(n, NULL, NULL))) ++started;
    }
    return started;
}

/* Reload ran without the PnP lock. Match again on the current tree. */
static void retryReloadNodes(void)
{
    ULONG number = 0;
    for (;;) {
        WH_NODE *n;
        KIRQL old;
        KeAcquireSpinLock(&treeLock, &old);
        for (n = allNodes; n && !(n->Number >= number && n->ReloadWait); n = n->NextAll) ;
        KeReleaseSpinLock(&treeLock, old);
        if (!n) break;
        number = n->Number + 1;
        n->ReloadWait = FALSE;
        if (n->State != WH_NODE_NODRIVER || n->Wait) continue;
        WhNodeChooseDrivers(n);
        WhNodeStart(n, n->HostPdo ? n->HostPdo->Raw : NULL, n->HostPdo ? n->HostPdo->Translated : NULL);
    }
}

static void drainCustom(BOOLEAN async)
{
    KIRQL old;
    for (;;) {
        WH_CUSTOM *c;
        WH_CUSTOM_WAIT *wait;
        NTSTATUS status;

        KeAcquireSpinLock(&treeLock, &old);
        if (async) {
            c = asyncFirst;
            if (c && !(asyncFirst = c->Next)) asyncLast = NULL;
        } else {
            c = customFirst;
            if (c && !(customFirst = c->Next)) customLast = NULL;
        }
        customRunning[async] = (BOOLEAN)(c != NULL);
        KeReleaseSpinLock(&treeLock, old);
        if (!c) return;
        status = STATUS_UNSUCCESSFUL;
        __try {
            BOOLEAN marked = WhHostOutsideBegin();
            __try {
                status = WkNotifyCustom(targetOf(c->Node), c->Structure);
                /* The DDK declares the routine with no convention and builds with
                 * /Gz, so it is __stdcall, as mingw-w64's wdm.h declares it. */
                if (c->Callback) ((VOID (NTAPI *)(PVOID))c->Callback)(c->Context);
            } __finally {
                WhHostOutsideEnd(marked);
            }
        } __finally {
            WhDropDriverWork(c->Owner);
            ObDereferenceObject(c->Pdo);
            WhNodeRelease(c->Node);
            wait = c->Wait;
            WhFree(c);
            if (wait) {
                wait->Status = status;
                KeSetEvent(&wait->Done, IO_NO_INCREMENT, FALSE);
            }
        }
    }
}

static VOID NTAPI customWorker(PVOID context)
{
    (void)context;
    customThread = KeGetCurrentThread();
    for (;;) {
        KeWaitForSingleObject(&customReady, Executive, KernelMode, FALSE, NULL);
        drainCustom(FALSE);
    }
}

BOOLEAN WhCustomAvailable(void) { return customAvailable; }

NTSTATUS WhQueueCustom(PDEVICE_OBJECT device, PVOID structure, PVOID callback, PVOID context, BOOLEAN wait)
{
    WH_CUSTOM_WAIT completion;
    WH_CUSTOM *c;
    WH_NODE *node;
    ULONG size;
    KIRQL old;
    NTSTATUS status;

    if (wait) {
        /* The PnP worker may be waiting for the caller to finish a start. */
        if (!customAvailable) return STATUS_NOT_SUPPORTED;
        if (KeGetCurrentThread() == customThread) return STATUS_INVALID_DEVICE_REQUEST;
    }
    status = WkNotifyCustomCheck(structure);
    if (!NT_SUCCESS(status)) return status;
    if (*(PUSHORT)structure != 1) return STATUS_INVALID_DEVICE_REQUEST;
    node = WhNodeFromDevice(device);
    if (!node) return STATUS_INVALID_DEVICE_REQUEST;
    if (node->Pdo != device) {
        WhNodeRelease(node);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    size = ((PUSHORT)structure)[1];
    c = WhAlloc(NonPagedPool, FIELD_OFFSET(WH_CUSTOM, Structure) + size);
    if (!c) {
        WhNodeRelease(node);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    status = ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) {
        WhFree(c);
        WhNodeRelease(node);
        return status;
    }
    if (wait) KeInitializeEvent(&completion.Done, NotificationEvent, FALSE);
    RtlCopyMemory(c->Structure, structure, size);
    c->Next = NULL;
    c->Node = node;
    c->Pdo = device;
    c->Callback = callback;
    c->Context = context;
    c->Owner = callback ? WhHoldDriverWork(callback) : NULL;
    c->Wait = wait ? &completion : NULL;
    KeAcquireSpinLock(&treeLock, &old);
    if (wait) {
        if (customLast) customLast->Next = c; else customFirst = c;
        customLast = c;
    } else {
        if (asyncLast) asyncLast->Next = c; else asyncFirst = c;
        asyncLast = c;
    }
    KeReleaseSpinLock(&treeLock, old);
    if (wait) KeSetEvent(&customReady, IO_NO_INCREMENT, FALSE);
    else queueWorker();
    /* The Windows 2000 DDK's Driver Development Reference, "Custom
     * Device Events", specifies STATUS_SUCCESS for a successful enqueue. */
    if (!wait) return STATUS_SUCCESS;
    KeWaitForSingleObject(&completion.Done, Executive, KernelMode, FALSE, NULL);
    return completion.Status;
}

void WhQueueEnumeration(WH_NODE *n)
{
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    n->EnumPending = TRUE;
    KeReleaseSpinLock(&treeLock, old);
    queueWorker();
}

/* WDK IoInvalidateDeviceState: PDO input, callable at DISPATCH_LEVEL.
 * The queued bit lives on the tree's node and dies with that node. */
VOID NTAPI WhIoInvalidateDeviceState(PDEVICE_OBJECT device)
{
    WH_NODE *n;
    KIRQL old;
    BOOLEAN found = FALSE;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n; n = n->NextAll)
        if (n->Pdo == device && !n->RemoveComplete) {
            n->StatePending = found = TRUE;
            break;
        }
    KeReleaseSpinLock(&treeLock, old);
    if (found) queueWorker();
}

/* IoInvalidateDeviceRelations: callable up to DISPATCH_LEVEL, so it only
 * marks the node; the bus relations are asked from a system thread. */
VOID NTAPI WhIoInvalidateDeviceRelations(PDEVICE_OBJECT device, DEVICE_RELATION_TYPE type)
{
    WH_NODE *n;
    KIRQL old;
    BOOLEAN found = FALSE;
    if (type != BusRelations || !device) return;
    /* The node is found and marked under one hold of the lock, so no pointer
     * to it outlives the lock. */
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n && !found; n = n->NextAll) {
        PDEVICE_OBJECT d;
        for (d = n->Pdo; d; d = n->RemoveComplete ? NULL : d->AttachedDevice)
            if (d == device) { n->EnumPending = found = TRUE; break; }
    }
    KeReleaseSpinLock(&treeLock, old);
    if (!found) { WhLog("host: IoInvalidateDeviceRelations on an unknown device %p\n", device); return; }
    queueWorker();
}

/* ------------------------------------------------ removal and restart on request */

/* The control handlers acquire PnP before entering these actions. */

NTSTATUS WhNodeRemove(ULONG number)
{
    WH_NODE *root, *n, *next;
    NTSTATUS status = STATUS_SUCCESS;
    root = nodeByNumber(number);
    if (!root || root->State == WH_NODE_REMOVED) return STATUS_NO_SUCH_DEVICE;
    if (root->Wait == WH_WAIT_BELOW) {
        /* Its removal is already under way, held for open handles. */
        WhLog("host: node %u: removal already held\n", root->Number);
        return STATUS_SUCCESS;
    }
    /* PNP_DEVICE_NOT_DISABLEABLE describes disabling. For an orderly
     * removal the stack can veto IRP_MN_QUERY_REMOVE_DEVICE (WDK). */
    /* Every started node of the subtree is asked first, those registered on
     * it before its stack (record 0005, section 3.8); one refusal cancels,
     * each cancellation told after its IRP. A refusal by a registration
     * leaves its stack unasked, and the shared code has told those asked. */
    for (n = WhPostOrderFirst(&treeOps, root); n && NT_SUCCESS(status); n = WhPostOrderNext(&treeOps, root, n))
        if (n->State == WH_NODE_STARTED) {
            BOOLEAN asked;
            status = WkNotifyTarget(targetOf(n), WK_TARGET_QUERY_REMOVE);
            asked = NT_SUCCESS(status);
            if (!asked) WhLog("host: node %u query remove refused by a notification -> %x\n", n->Number, status);
            else {
                status = WhSendPnp(n->Pdo, IRP_MN_QUERY_REMOVE_DEVICE, NULL, NULL, NULL);
                WhLog("host: node %u query remove -> %x\n", n->Number, status);
            }
            if (!NT_SUCCESS(status)) {
                WH_NODE *m;
                for (m = WhPostOrderFirst(&treeOps, root); m != n; m = WhPostOrderNext(&treeOps, root, m))
                    if (m->State == WH_NODE_STARTED) {
                        WhSendPnp(m->Pdo, IRP_MN_CANCEL_REMOVE_DEVICE, NULL, NULL, NULL);
                        WkNotifyTarget(targetOf(m), WK_TARGET_CANCELLED);
                    }
                if (asked) {
                    WhSendPnp(n->Pdo, IRP_MN_CANCEL_REMOVE_DEVICE, NULL, NULL, NULL);
                    WkNotifyTarget(targetOf(n), WK_TARGET_CANCELLED);
                }
            }
        }
    if (NT_SUCCESS(status)) {
        /* Children first; a node with open handles on a surprise-removed
         * device at or below it keeps its removal, and so does every node
         * above it: the root then waits (WH_WAIT_BELOW), and the rest goes
         * when the handles close. */
        for (n = WhPostOrderFirst(&treeOps, root); n; n = next) {
            next = WhPostOrderNext(&treeOps, root, n);
            if (n == root) break;
            if (subtreeOpen(n)) continue;
            if (n->Wait) { n->Wait = 0; --surpriseWaiting; }
            if (n->State != WH_NODE_REMOVED ||
                WhUnloadNeedsRemove(n->Membership, sizeof(n->Membership) / sizeof(n->Membership[0])))
                removeOne(n);
            forget(n);                         /* its parent's driver deletes it with the parent */
        }
        if (subtreeOpen(root)) holdBelow(root, subtreeOpen(root), WH_NODE_REMOVED);
        else {
            if (root->Wait) { root->Wait = 0; --surpriseWaiting; }
            if (root->State != WH_NODE_REMOVED) removeOne(root);
            root->State = WH_NODE_REMOVED;
        }
    }
    return status;
}

NTSTATUS WhNodeRestart(ULONG number)
{
    WH_NODE *n;
    NTSTATUS status;
    PCM_RESOURCE_LIST raw, translated;
    n = nodeByNumber(number);
    if (!n) return STATUS_NO_SUCH_DEVICE;
    if (n->Wait) return STATUS_DEVICE_BUSY;   /* its removal is still held */
    raw = n->HostPdo ? n->HostPdo->Raw : NULL;
    translated = n->HostPdo ? n->HostPdo->Translated : NULL;
    if (n->HostPdo && !WhPdoIsUsb(n->HostPdo) && !raw) {
        /* A PCI function whose resources were never assigned cannot start. */
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (n->State == WH_NODE_STARTED) {
        /* A stop and start of this device alone, with the resources it
         * had, as Windows 2000 rebalances: its children stay. */
        status = WhSendPnp(n->Pdo, IRP_MN_QUERY_STOP_DEVICE, NULL, NULL, NULL);
        WhLog("host: node %u query stop -> %x\n", n->Number, status);
        if (!NT_SUCCESS(status)) {
            WhSendPnp(n->Pdo, IRP_MN_CANCEL_STOP_DEVICE, NULL, NULL, NULL);
            return status;
        }
        status = WhSendPnp(n->Pdo, IRP_MN_STOP_DEVICE, NULL, NULL, NULL);
        WhLog("host: node %u stop -> %x\n", n->Number, status);
        n->InterfacesReady = FALSE;
        n->State = WH_NODE_STOPPED;
        countStack(n, -1);
    } else if (n->State != WH_NODE_REMOVED && n->State != WH_NODE_STOPPED && n->State != WH_NODE_FAILED) {
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (n->State != WH_NODE_STOPPED && !hasStack(n)) {
        WhNodeChooseDrivers(n);
        if (n->UsbComposite && !n->Child)
            n->UsbComposite = hostedComposite(n) && WhUsbCompositeStart(n);
    }
    status = WhNodeStart(n, raw, translated);
    WhPnpRun();
    return status;
}

NTSTATUS WhNodeRescan(ULONG number)
{
    WH_NODE *n;
    NTSTATUS status = STATUS_NO_SUCH_DEVICE;
    KIRQL old;
    KeAcquireSpinLock(&treeLock, &old);
    for (n = allNodes; n; n = n->NextAll)
        if ((number == 0xffffffffUL || n->Number == number) && n->State == WH_NODE_STARTED) {
            n->EnumPending = TRUE;
            status = STATUS_SUCCESS;
        }
    KeReleaseSpinLock(&treeLock, old);
    WhPnpRun();
    return status;
}

/* --------------------------------------------------------------- shutdown */

static void *shutdownNext(void *node) { return ((WH_NODE *)node)->NextAll; }
static unsigned char *shutdownProtected(void *node) { return &((WH_NODE *)node)->ShutdownProtected; }

static int shutdownStorage(void *node)
{
    WH_NODE *n = node;
    PDEVICE_OBJECT d;
    WH_DRIVER *driver;
    KIRQL old;
    ULONG i;
    int storageType = 0, storageRole = n->Function && n->Function->ShutdownStorageRole;

    for (i = 0; i < n->LowerCount && !storageRole; ++i)
        storageRole = n->Lower[i]->ShutdownStorageRole != 0;
    for (i = 0; i < n->UpperCount && !storageRole; ++i)
        storageRole = n->Upper[i]->ShutdownStorageRole != 0;
    KeAcquireSpinLock(&treeLock, &old);
    for (d = n->Pdo; d; d = n->RemoveComplete ? NULL : d->AttachedDevice) {
        if (d->DeviceType == FILE_DEVICE_MASS_STORAGE || d->DeviceType == FILE_DEVICE_DISK ||
            d->DeviceType == FILE_DEVICE_CD_ROM || d->DeviceType == FILE_DEVICE_TAPE) {
            storageType = 1;
            break;
        }
        /* The PDO's owner serves the parent bus, not this function. */
        if (d != n->Pdo && (driver = WhDriverFromObject(d->DriverObject)) && driver->ShutdownStorageRole) {
            storageRole = 1;
            break;
        }
    }
    KeReleaseSpinLock(&treeLock, old);
    return WhShutdownIsStorage((const WH_WCHAR *)n->HardwareIds, (const WH_WCHAR *)n->CompatibleIds,
                               storageType, storageRole);
}

static int shutdownPower(void *context, void *node)
{
    WH_NODE *n = node;
    ULONG *count = context;
    POWER_STATE s;
    NTSTATUS status;
    if (n->State != WH_NODE_STARTED) return 1;
    s.SystemState = PowerSystemShutdown;
    status = WhSendPowerTimed(n->Pdo, SystemPowerState, s, PowerActionShutdown, 10);
    WhLog("host: node %u shutdown power -> %x\n", n->Number, status);
    ++*count;
    /* A stack without a power handler is finished. A timed-out stack
     * can still need its ancestors, even though STATUS_TIMEOUT is positive. */
    return (NT_SUCCESS(status) && status != STATUS_TIMEOUT && status != STATUS_PENDING) ||
           status == STATUS_NOT_SUPPORTED || status == STATUS_INVALID_DEVICE_REQUEST;
}

static const WH_SHUTDOWN_OPS shutdownOps = {
    shutdownNext, shutdownStorage, shutdownProtected, shutdownPower
};

void WhShutdownNonStorage(void)
{
    LARGE_INTEGER wait;
    ULONG count = 0;
    wait.QuadPart = -WK_S64C(10) * 1000 * 1000 * 10;  /* 10 s */
    if (WhPnpHeldByMe()) return;
    if (pnpLockWait(&wait) != STATUS_SUCCESS) {
        WhLog("host: shutdown: PnP lock busy for 10 s, stacks not told\n");
        return;
    }
    __try {
        WhShutdownOrder(&treeOps, &shutdownOps, allNodes, &count);
        WhLog("host: shutdown: %u stack(s) given shutdown power\n", count);
    } __finally {
        WhPnpUnlock();
    }
}

/* ------------------------------------------------------------ the tree as text */

typedef struct { PCHAR Out; ULONG Used, Capacity; } TEXT;

static void put(TEXT *t, const char *s) { while (*s && t->Used < t->Capacity) t->Out[t->Used++] = *s++; }
static void putWide(TEXT *t, PCWSTR s) { while (s && *s && t->Used < t->Capacity) t->Out[t->Used++] = (char)(*s < 0x80 && *s >= 0x20 ? *s : '?'), ++s; }
static void putNumber(TEXT *t, ULONG v)
{
    char d[12];
    int n = 0;
    do { d[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n && t->Used < t->Capacity) t->Out[t->Used++] = d[--n];
}

static ULONG depth(WH_NODE *n) { ULONG k = 0; while ((n = n->Parent) != NULL) ++k; return k; }

typedef char WhInventoryStatesHold[(WH_NODE_ADDED + 1 == WK_HOST_USB_ADDED &&
    WH_NODE_STARTED + 1 == WK_HOST_USB_STARTED && WH_NODE_STOPPED + 1 == WK_HOST_USB_STOPPED &&
    WH_NODE_SURPRISE + 1 == WK_HOST_USB_SURPRISE && WH_NODE_REMOVED + 1 == WK_HOST_USB_REMOVED &&
    WH_NODE_FAILED + 1 == WK_HOST_USB_FAILED && WH_NODE_NODRIVER + 1 == WK_HOST_USB_NODRIVER) ? 1 : -1];

static ULONG inventoryLocation(WH_PDO *pdo)
{
    return (pdo->Bus << 8) | (pdo->Slot << 3) | pdo->Function;
}

/* The PnP lock keeps the candidates stable. Size the staging array from
 * that set without inspecting the mutable class bytes. */
static NTSTATUS inventorySnapshot(WK_HOST_INV_CONTROLLER **snapshot, unsigned int *count)
{
    WH_NODE *n;
    unsigned int limit;
    ULONG i, cached, location;
    const UCHAR *config;

    *count = 0;
    for (cached = 0; WhPciInventoryAt(cached, &location, &config); ++cached) ;
    limit = cached;
    for (n = allNodes; n; n = n->NextAll) {
        if (!n->HostPdo || n->HostPdo->UsbId) continue;
        if (++limit > WK_HOST_INV_UNKNOWN / sizeof(**snapshot)) return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (!limit) return STATUS_SUCCESS;
    *snapshot = WhAlloc(NonPagedPool, limit * sizeof(**snapshot));
    if (!*snapshot) return STATUS_INSUFFICIENT_RESOURCES;

    for (n = allNodes; n; n = n->NextAll) {
        WH_PDO *pdo = n->HostPdo;
        unsigned int state = n->State + 1;
        if (!pdo || pdo->UsbId) continue;
        if (state == WK_HOST_USB_STARTED && !n->Function) state = WK_HOST_USB_NODRIVER;
        if (!WhInventoryCapture(*snapshot, limit, count, inventoryLocation(pdo), pdo->Config, n->Number, state))
            return STATUS_INVALID_DEVICE_STATE;
    }
    for (i = 0; i < cached; ++i) {
        if (!WhPciInventoryAt(i, &location, &config)) return STATUS_INVALID_DEVICE_STATE;
        /* A live PDO at a reused location supersedes the first-walk entry. */
        for (n = allNodes; n; n = n->NextAll)
            if (n->HostPdo && !n->HostPdo->UsbId && inventoryLocation(n->HostPdo) == location) break;
        if (!n && !WhInventoryCapture(*snapshot, limit, count, location, config,
                                      WK_HOST_INV_UNKNOWN, WK_HOST_USB_UNCLAIMED))
            return STATUS_INVALID_DEVICE_STATE;
    }
    return STATUS_SUCCESS;
}

static ULONG inventoryPortController(ULONG storageNode, const WK_HOST_INV_CONTROLLER *snapshot,
    unsigned int controllers)
{
    WH_NODE *n;
    if (storageNode == WK_HOST_INV_UNKNOWN) return WK_HOST_INV_UNKNOWN;
    for (n = allNodes; n && n->Number != storageNode; n = n->NextAll) ;
    for (; n; n = n->Parent) {
        if (n->State != WH_NODE_STARTED || n->Wait) break;
        if (n->HostPdo && !n->HostPdo->UsbId && WhInventoryHasNode(snapshot, controllers, n->Number))
            return n->Function ? n->Number : WK_HOST_INV_UNKNOWN;
    }
    return WK_HOST_INV_UNKNOWN;
}

typedef struct WH_DISK_SCAN {
    WORK_QUEUE_ITEM Work;
    KEVENT Done;
    volatile LONG References, Abandoned;
    unsigned int Count, Flags, LogLeft;
    ULONGLONG StorageChanges;
    WH_INV_STORAGE Before, After;
    WK_HOST_INV_DISK Disks[WH_INV_DISK_MAX];
} WH_DISK_SCAN;

static volatile LONG diskScanBusy;
static volatile LONG diskRequestBusy[WH_INV_DISK_MAX];

static void inventoryDiskLog(WH_DISK_SCAN *scan, const char *format, ...)
{
    va_list args;
    if (!scan->LogLeft) return;
    --scan->LogLeft;
    va_start(args, format);
    WhLogInternalV(format, args);
    va_end(args);
}

typedef struct WH_DISK_REQUEST {
    PIRP Irp;
    PFILE_OBJECT File;
    KEVENT Done;
    SCSI_ADDRESS Address;
    ULONG Disk;
    volatile LONG References;
} WH_DISK_REQUEST;

static void inventoryRequestRelease(WH_DISK_REQUEST *request)
{
    if (WhInterlockedAdd(&request->References, -1) != 0) return;
    IoFreeIrp(request->Irp);
    ObDereferenceObject(request->File);
    WK_XCHG(&diskRequestBusy[request->Disk], 0);
    WhFree(request);
}

static NTSTATUS NTAPI inventoryAddressDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_DISK_REQUEST *request = context;
    (void)device; (void)irp;
    KeSetEvent(&request->Done, IO_NO_INCREMENT, FALSE);
    inventoryRequestRelease(request);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Both parties keep the IRP alive: completion can race cancellation,
 * and a class stack may ignore cancellation and complete later. */
static BOOLEAN inventoryQueryAddress(WH_DISK_SCAN *scan, ULONG disk, PFILE_OBJECT file,
    PDEVICE_OBJECT device, SCSI_ADDRESS *address)
{
    WH_DISK_REQUEST *request = WhAlloc(NonPagedPool, sizeof(*request));
    PIO_STACK_LOCATION stack;
    LARGE_INTEGER timeout;
    PIRP irp;
    NTSTATUS status;
    BOOLEAN valid = FALSE;

    if (!request) {
        inventoryDiskLog(scan, "inv: disk %u: address request allocation failed\n", disk);
        return FALSE;
    }
    irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) {
        inventoryDiskLog(scan, "inv: disk %u: address IRP allocation failed\n", disk);
        WhFree(request);
        return FALSE;
    }
    status = ObReferenceObjectByPointer(file, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) {
        inventoryDiskLog(scan, "inv: disk %u: file reference %08x\n", disk, status);
        IoFreeIrp(irp);
        WhFree(request);
        return FALSE;
    }
    request->File = file;
    request->Irp = irp;
    request->Disk = disk;
    request->References = 2;
    KeInitializeEvent(&request->Done, NotificationEvent, FALSE);
    irp->RequestorMode = KernelMode;
    irp->AssociatedIrp.SystemBuffer = &request->Address;
    irp->Flags = IRP_BUFFERED_IO;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->FileObject = file;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_SCSI_GET_ADDRESS;
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(*address);
    IoSetCompletionRoutine(irp, inventoryAddressDone, request, TRUE, TRUE, TRUE);
    WK_XCHG(&diskRequestBusy[disk], 1);
    IoCallDriver(device, irp);
    timeout.QuadPart = -1000000;      /* 100 ms in relative 100 ns units */
    status = KeWaitForSingleObject(&request->Done, Executive, KernelMode, FALSE, &timeout);
    if (status != STATUS_SUCCESS) {
        if (status == STATUS_TIMEOUT)
            inventoryDiskLog(scan, "inv: disk %u: address ioctl timeout\n", disk);
        else inventoryDiskLog(scan, "inv: disk %u: address ioctl wait %08x\n", disk, status);
        IoCancelIrp(irp);
    } else if (irp->IoStatus.Status != STATUS_SUCCESS) {
        inventoryDiskLog(scan, "inv: disk %u: address ioctl completion %08x\n",
            disk, irp->IoStatus.Status);
    } else if (irp->IoStatus.Information != sizeof(*address)) {
        inventoryDiskLog(scan, "inv: disk %u: address ioctl info %u\n",
            disk, (ULONG)irp->IoStatus.Information);
    } else if (request->Address.Length != sizeof(*address)) {
        inventoryDiskLog(scan, "inv: disk %u: address ioctl length %u\n",
            disk, request->Address.Length);
    } else {
        *address = request->Address;
        valid = TRUE;
    }
    inventoryRequestRelease(request);
    return valid;
}

static void inventoryDiskRelease(WH_DISK_SCAN *scan)
{
    if (WhInterlockedAdd(&scan->References, -1) == 0) WhFree(scan);
}

static BOOLEAN inventoryDiskAddress(WH_DISK_SCAN *scan, ULONG disk, SCSI_ADDRESS *address)
{
    WCHAR path[40];
    UNICODE_STRING name, diskDriver, scsiDriver, owner;
    struct {
        OBJECT_NAME_INFORMATION Info;
        WCHAR Buffer[40];
    } actual;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device, top;
    ULONG needed;
    NTSTATUS status;
    BOOLEAN valid = FALSE;

    WhWcsCopy(path, L"\\Device\\Harddisk", 40);
    WhWcsAppendDec(path, disk, 40);
    WhWcsAppend(path, L"\\Partition0", 40);
    RtlInitUnicodeString(&name, path);
    if (WK_LOAD(&diskRequestBusy[disk])) {
        inventoryDiskLog(scan, "inv: disk %u: address request still pending\n", disk);
        return FALSE;
    }
    /* A read-attributes open requests no filesystem data. The guest
     * reading checks for mounts and media reads on the target kernels. */
    status = IoGetDeviceObjectPointer(&name, FILE_READ_ATTRIBUTES, &file, &top);
    if (!NT_SUCCESS(status)) {
        inventoryDiskLog(scan, "inv: disk %u: open %08x\n", disk, status);
        return FALSE;
    }
    device = file->DeviceObject;
    if (!device || device != top) {
        inventoryDiskLog(scan, "inv: disk %u: not base device\n", disk);
        goto done;
    }
    if (device->DeviceType != FILE_DEVICE_DISK) {
        inventoryDiskLog(scan, "inv: disk %u: device type %u\n", disk, (ULONG)device->DeviceType);
        goto done;
    }
    if (device->Flags & (DO_DEVICE_INITIALIZING | DO_VERIFY_VOLUME)) {
        inventoryDiskLog(scan, "inv: disk %u: initializing or verify flag %08x\n", disk, device->Flags);
        goto done;
    }
    RtlInitUnicodeString(&diskDriver, L"\\Driver\\Disk");
    RtlInitUnicodeString(&scsiDriver, L"\\Driver\\ScsiDisk");
    owner = device->DriverObject->DriverName;
    if (!RtlEqualUnicodeString(&owner, &diskDriver, TRUE) &&
        !RtlEqualUnicodeString(&owner, &scsiDriver, TRUE)) {
        /* Late ScsiDisk is loaded through the provider's volatile service.
         * The alias still dispatches to the native class (record 0056). */
        if (owner.Length % sizeof(WCHAR) ||
            !WhInventoryDiskClassAlias(owner.Buffer, owner.Length / sizeof(WCHAR))) {
            if (owner.Length > 80) owner.Length = 80;
            inventoryDiskLog(scan, "inv: disk %u: driver name mismatch %wZ\n", disk, &owner);
            goto done;
        }
        inventoryDiskLog(scan, "inv: disk %u: class alias %wZ\n", disk, &owner);
    }
    status = ObQueryNameString(device, &actual.Info, sizeof(actual), &needed);
    if (!NT_SUCCESS(status) || !RtlEqualUnicodeString(&name, &actual.Info.Name, TRUE)) {
        inventoryDiskLog(scan, "inv: disk %u: canonical name check %08x\n", disk, status);
        goto done;
    }

    valid = inventoryQueryAddress(scan, disk, file, device, address);

done:
    ObDereferenceObject(file);
    return valid;
}

static VOID NTAPI inventoryDiskWorker(PVOID context)
{
    static WH_INV_SUMMARY summary;       /* serialized by diskScanBusy */
    WH_DISK_SCAN *scan = context;
    PCONFIGURATION_INFORMATION config = IoGetConfigurationInformation();
    ULONG disk, diskCount = config->DiskCount, limit = diskCount;
    ULONG portCount = config->ScsiPortCount;
    if (portCount > WH_INV_ADDRESS_PORTS) {
        /* An eight-bit port number cannot disambiguate this namespace. */
        limit = 0;
        scan->Flags |= WK_HOST_INV_DISK_LIMIT;
    }
    if (limit > WH_INV_DISK_MAX) {
        limit = WH_INV_DISK_MAX;
        scan->Flags |= WK_HOST_INV_DISK_LIMIT;
    }
    scan->LogLeft = 16;
    if (WhInventorySummaryChanged(&summary, diskCount, limit, portCount))
        WhLog("inv: scan disk count %u limit %u SCSI ports %u\n", diskCount, limit, portCount);
    for (disk = 0; disk < limit && !WK_LOAD(&scan->Abandoned); ++disk) {
        SCSI_ADDRESS address;
        WK_HOST_INV_DISK *row;
        if (!inventoryDiskAddress(scan, disk, &address)) continue;
        if (scan->Before.Ports[address.PortNumber].Count != 1) {
            inventoryDiskLog(scan, "inv: disk %u: SCSI port %u is absent or ambiguous\n",
                disk, (ULONG)address.PortNumber);
            continue;
        }
        row = &scan->Disks[scan->Count++];
        row->PortNumber = address.PortNumber;
        row->PathId = address.PathId;
        row->TargetId = address.TargetId;
        row->Lun = address.Lun;
        row->DiskNumber = disk;
    }
    scan->Count = WhInventoryUniqueDisks(scan->Disks, scan->Count);
    KeSetEvent(&scan->Done, IO_NO_INCREMENT, FALSE);
    inventoryDiskRelease(scan);
    WK_XCHG(&diskScanBusy, 0);
}

/* Both locks are held. A port made during START_DEVICE may still be
 * shared. Only a known dedicated provider can use its creation origin. */
static BOOLEAN inventoryStorage(WH_INV_STORAGE *storage, const WK_HOST_INV_CONTROLLER *snapshot,
    unsigned int controllers)
{
    WH_NAME *name;
    ULONG i;
    BOOLEAN eligible = FALSE;
    for (name = names; name; name = name->Next) {
        ULONG port = name->PortNumber;
        ULONG node = name->Dedicated ? name->StorageNode : WK_HOST_INV_UNKNOWN;
        if (port < WH_INV_ADDRESS_PORTS && !retiredPorts[port])
            WhInventoryPortOrigin(&storage->Ports[port], inventoryPortController(node, snapshot, controllers),
                name->StorageNode, name->Dedicated);
    }
    for (i = 0; i < WH_INV_UNIT_MAX; ++i) {
        const WH_INV_REGISTRATION *unit = &storageUnits[i];
        const WH_NAME *registeredPort = unit->Port;
        WH_INV_UNIT *row;
        ULONG port;
        if (!registeredPort) continue;
        port = registeredPort->PortNumber;
        if (storage->Ports[port].Count != 1) continue;
        row = &storage->Units[storage->Count++];
        row->Port = port;
        row->Path = unit->Path;
        row->Target = unit->Target;
        row->Lun = unit->Lun;
        row->Storage = unit->Node;
        row->Controller = inventoryPortController(unit->Node, snapshot, controllers);
        if (row->Controller != WK_HOST_INV_UNKNOWN) eligible = TRUE;
    }
    for (i = 0; i < WH_INV_ADDRESS_PORTS && !eligible; ++i)
        if (WhInventoryKnownOrigin(&storage->Ports[i])) eligible = TRUE;
    return eligible;
}

static NTSTATUS inventoryWait(void)
{
    LARGE_INTEGER timeout;
    NTSTATUS status;
    timeout.QuadPart = -10000000;       /* one second in relative 100 ns units */
    if (WhPnpHeldByMe() || WhHostOutside()) return STATUS_INVALID_DEVICE_STATE;
    status = pnpLockWait(&timeout);
    return status == STATUS_TIMEOUT ? STATUS_DEVICE_BUSY : status;
}

NTSTATUS WhControllerInventory(PVOID buffer, ULONG capacity, ULONG_PTR *written, BOOLEAN disks)
{
    WK_HOST_INV_CONTROLLER *snapshot = NULL;
    WH_DISK_SCAN *scan = NULL;
    static WH_INV_SUMMARY joinSummary;   /* protected by the PnP lock */
    unsigned int controllers = 0, ports = 0, count = 0, bytes, flags;
    BOOLEAN logJoin = FALSE;
    unsigned int header = disks ? sizeof(WK_HOST_INV_HEADER_V2) : sizeof(WK_HOST_INV_HEADER);
    NTSTATUS status;
    WH_NAME *name;
    KIRQL old;
    int reply;

    *written = 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    if (capacity < WK_HOST_INV_PREFIX_SIZE) return STATUS_BUFFER_TOO_SMALL;

    __try {
        for (;;) {
            BOOLEAN scanDisks = FALSE;
            status = inventoryWait();
            if (status != STATUS_SUCCESS) break;
            __try {
                status = inventorySnapshot(&snapshot, &controllers);
                if (!NT_SUCCESS(status)) __leave;
                if (disks && !scan) {
                    scan = WhAlloc(NonPagedPool, sizeof(*scan));
                    if (!scan) { status = STATUS_INSUFFICIENT_RESOURCES; __leave; }
                    scan->References = 1;
                    KeAcquireSpinLock(&treeLock, &old);
                    scan->StorageChanges = storageChanges;
                    scanDisks = inventoryStorage(&scan->Before, snapshot, controllers);
                    KeReleaseSpinLock(&treeLock, old);
                    if (scanDisks) {
                        if (WK_XCHG(&diskScanBusy, 1)) { status = STATUS_DEVICE_BUSY; __leave; }
                        scan->References = 2;
                        KeInitializeEvent(&scan->Done, NotificationEvent, FALSE);
                        ExInitializeWorkItem(&scan->Work, inventoryDiskWorker, scan);
                        __leave;
                    }
                }
                flags = WhPciInventoryOverflow() ? WK_HOST_INV_PCI_OVERFLOW : 0;
                KeAcquireSpinLock(&treeLock, &old);
                if (portRecordLost) flags |= WK_HOST_INV_PORT_RECORD_LOST;
                for (name = names; name; name = name->Next) {
                    if (name->PortNumber == WK_HOST_INV_UNKNOWN) continue;
                    ++ports;
                }
                if (scan) {
                    flags |= scan->Flags;
                    if (scan->Count) {
                        inventoryStorage(&scan->After, snapshot, controllers);
                        count = WhInventoryBindDisks(scan->Disks, scan->Count, &scan->Before, &scan->After,
                            scan->StorageChanges == storageChanges);
                    }
                }
                reply = WhInventoryReply(buffer, capacity, header, disks, controllers, ports, flags, count, &bytes);
                if (reply == WH_INV_REPLY_FULL) {
                    WK_HOST_INV_PORT *row = (WK_HOST_INV_PORT *)((PUCHAR)buffer + header +
                        controllers * sizeof(WK_HOST_INV_CONTROLLER));
                    for (name = names; name; name = name->Next) {
                        if (name->PortNumber == WK_HOST_INV_UNKNOWN) continue;
                        row->ControllerNode = inventoryPortController(name->StorageNode, snapshot, controllers);
                        row->StorageNode = row->ControllerNode == WK_HOST_INV_UNKNOWN ? WK_HOST_INV_UNKNOWN : name->StorageNode;
                        row->PortNumber = name->PortNumber;
                        row->PathId = row->TargetId = row->Lun = row->DiskNumber = WK_HOST_INV_UNKNOWN;
                        ++row;
                    }
                    if (count) WhCopy(row, scan->Disks, count * sizeof(WK_HOST_INV_DISK));
                }
                KeReleaseSpinLock(&treeLock, old);
                if (reply == WH_INV_REPLY_INVALID) status = STATUS_INVALID_PARAMETER;
                else if (reply == WH_INV_REPLY_FULL &&
                         !WhInventoryFill((WK_HOST_INV_CONTROLLER *)((PUCHAR)buffer + header),
                                          controllers, snapshot, controllers))
                    status = STATUS_INVALID_DEVICE_STATE;
                else {
                    *written = bytes;
                    if (scan)
                        logJoin = WhInventorySummaryChanged(&joinSummary, scan->Before.Count, scan->Count, count);
                }
            } __finally {
                WhPnpUnlock();
            }
            if (!NT_SUCCESS(status) || !scanDisks) break;
            {
                LARGE_INTEGER timeout;
                /* The disk worker can call back into a hosted port. */
                WhFree(snapshot);
                snapshot = NULL;
                ExQueueWorkItem(&scan->Work, CriticalWorkQueue);
                timeout.QuadPart = -10000000;
                if (WhWaitForSingleObject(&scan->Done, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS) {
                    WK_XCHG(&scan->Abandoned, 1);
                    status = STATUS_DEVICE_BUSY;
                    break;
                }
            }
        }
        if (logJoin)
            WhLog("inv: scan registered units %u candidates %u joined %u\n",
                scan->Before.Count, scan->Count, count);
    } __finally {
        if (snapshot) WhFree(snapshot);
        if (scan) inventoryDiskRelease(scan);
    }
    return status;
}

/* The key of a node and the next node's number (design record 0188, section
 * 5.2). The input and the output share the buffer. The PnP lock keeps the
 * node and its fields as they are, treeLock the list. */
NTSTATUS WhNodeKeyQuery(PVOID buffer, ULONG inputLength, ULONG capacity, ULONG_PTR *written)
{
    WH_NODE_KEY_SNAPSHOT *s;
    unsigned int node;
    unsigned long bytes;
    NTSTATUS status;
    KIRQL old;

    *written = 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    if (!WhNodeKeyInput(buffer, inputLength, &node)) return STATUS_INVALID_PARAMETER;
    if (capacity < WK_HOST_KEY_PREFIX_SIZE) return STATUS_BUFFER_TOO_SMALL;
    s = WhAlloc(NonPagedPool, sizeof(*s));      /* pool: NT 3.1's kernel stacks are 12 KB */
    if (!s) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(s, sizeof(*s));
    s->Node = node;
    s->NextNode = s->ParentNode = WK_HOST_KEY_NONE;
    status = inventoryWait();
    if (status != STATUS_SUCCESS) {
        WhFree(s);
        return status;
    }
    __try {
        WH_NODE *n;
        KeAcquireSpinLock(&treeLock, &old);
        for (n = allNodes; n; n = n->NextAll) {
            if ((n->Number > node || node == WK_HOST_KEY_FIRST) && n->Number < s->NextNode) s->NextNode = n->Number;
            if (n->Number != node) continue;
            s->Found = TRUE;
            s->State = n->State + 1;
            s->Attachment = n->AttachmentKey;
            if (n->Parent) s->ParentNode = n->Parent->Number;
            if (n->HostPdo) {
                s->HostPdo = TRUE;
                s->UsbFunction = n->HostPdo->UsbFunction != NULL;
                s->UsbId = n->HostPdo->UsbId != 0;
            }
            /* The first character is read first: it is empty until the key
             * is whole. */
            if (*(volatile WCHAR *)n->KeyPath) WhWcsCopy((PWSTR)s->KeyPath, n->KeyPath, 160);
            WhWcsCopy((PWSTR)s->DeviceId, n->DeviceId, 128);
            WhWcsCopy((PWSTR)s->InstanceId, n->InstanceId, 64);
            if (n->Function) {
                s->Function = TRUE;
                WhWcsCopy((PWSTR)s->Service, n->Function->Service, 64);
            }
        }
        KeReleaseSpinLock(&treeLock, old);
    } __finally {
        WhPnpUnlock();
    }
    WhNodeKeyFill(buffer, capacity, s, &bytes);
    *written = bytes;
    WhFree(s);
    return STATUS_SUCCESS;
}

ULONG WhTreeText(PCHAR buffer, ULONG capacity)
{
    TEXT t;
    WH_NODE *n;
    ULONG i;
    WCHAR name[WH_CLASS_CHARS], guid[WH_CLASS_CHARS];
    t.Out = buffer; t.Used = 0; t.Capacity = capacity;
    for (n = allNodes; n; n = n->NextAll) {
        /* Parents come before their children in the list; the order of a
         * pre-order walk is rebuilt here from it. */
        if (n->Parent) continue;            /* roots: their subtrees follow */
        {
            WH_NODE *m = n;
            while (m) {
                for (i = depth(m); i; --i) put(&t, "  ");
                putNumber(&t, m->Number); put(&t, " "); put(&t, stateName(m->State)); put(&t, " ");
                putWide(&t, m->Function ? m->Function->Service : L"-");
                for (i = 0; i < m->LowerCount; ++i) { put(&t, " lower:"); putWide(&t, m->Lower[i]->Service); }
                for (i = 0; i < m->UpperCount; ++i) { put(&t, " upper:"); putWide(&t, m->Upper[i]->Service); }
                if (m->Wait) put(&t, " (removal held)");
                put(&t, " "); putWide(&t, m->DeviceId);
                if (m->InstanceId[0]) { put(&t, " ["); putWide(&t, m->InstanceId); put(&t, "]"); }
                /* The PDO name as one word, then the class and the
                 * capability word (design record 0034, section 3.2), after
                 * everything a reader of the older lines takes. */
                if (m->Name[0]) { put(&t, " "); t.Used += WhTreeWord(t.Out + t.Used, t.Capacity - t.Used, m->Name); }
                WhNodeClass(m, name, guid);
                t.Used += WhTreeFields(t.Out + t.Used, t.Capacity - t.Used, name, guid, m->HaveCaps,
                                       WK_DEVCAP_WORD(&m->Caps));
                put(&t, "\r\n");
                if (m->Child) m = m->Child;
                else {
                    while (m && m != n && !m->Sibling) m = m->Parent;
                    m = m && m != n ? m->Sibling : NULL;
                }
            }
        }
    }
    return t.Used;
}
