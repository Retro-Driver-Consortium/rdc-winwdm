/* Route A, record 0085. WDK 7.1 ndis.h supplies the NDIS 5 calling forms.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"
#include "wkn6routea.h"

#ifdef WK6_ROUTE_A_TEST
VOID IoBuildPartialMdl(PMDL, PMDL, PVOID, ULONG);
#endif

#define ROUTE_TAG 0x61364b57UL
#define ROUTE_PACKETS 64

typedef PVOID (*ROUTE_LOOKUP)(const char *);

/* The vendor's dispatch entries of a driver object this layer has bound,
 * kept for good (record 0085, section 3.10a): a withdrawal leaves this
 * layer's dispatch on the object, never the vendor's entries, since the host
 * can still own devices on it (an adapter's FDO whose deletion waits for a
 * filter above it, a control with a file open, the door); the vendor's own
 * devices are served from here once the withdrawal is done. One record per
 * driver object, made at its first bind and taken again by a later one, never
 * freed: it is small, and a driver object's later life (a registration
 * again, its unload) needs no lookup of it to be valid. */
typedef struct ROUTE_KEPT {
    struct ROUTE_KEPT *Next;
    PDRIVER_OBJECT Object;
    BOOLEAN Withdrawn;                   /* Dispatch serves the object's devices */
    PVOID Owner;                         /* the registration whose release publishes it */
    PDRIVER_DISPATCH Dispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
} ROUTE_KEPT;

typedef struct ROUTE_DRIVER {
    WK6_DRIVER_ENTRIES Lower;
    ROUTE_KEPT *Kept;
    BOOLEAN EntryDone;                   /* the vendor's DriverEntry has returned */
    UNICODE_STRING Path;
    WCHAR Text[1];
} ROUTE_DRIVER;

typedef struct ROUTE_TIMER {
    WKN_NDIS_TIMER Timer;
    VOID (*Run)(PVOID), (*Done)(PVOID);
    PVOID Context;
    unsigned Refs;
} ROUTE_TIMER;

typedef struct ROUTE_WORK {
    WORK_QUEUE_ITEM Item;
    VOID (*Run)(PVOID), (*Done)(PVOID);
    PVOID Context;
} ROUTE_WORK;

static const WK_ROUTE_A_HOST *host;
static WK_ROUTE_A_REQUEST_RESET hostRequestReset;
/* WKNDIS.SYS's record of its own devices (record 0030, section 3.4f): whether
 * a device is the host's, from its making until its deletion is done, and
 * the host's answer for one no registration owns. Required: a host without
 * them (an older WKNDIS.SYS, or one whose backend does not report
 * deletions) is not bound, since its devices could be given to a vendor. */
typedef BOOLEAN (NTAPI *ROUTE_HOST_DEVICE)(PDEVICE_OBJECT);
typedef BOOLEAN (NTAPI *ROUTE_HOST_DISPATCH)(PDEVICE_OBJECT, PIRP, NTSTATUS *);
static ROUTE_HOST_DEVICE hostDevice;
static ROUTE_HOST_DISPATCH hostDispatch;
/* The host's answer for a device of its own past its record, whose request
 * the kernel admitted before its deletion: asked before a device that is
 * neither the host's nor owned is given to a vendor's entry. */
static ROUTE_HOST_DISPATCH hostRetired;
static ROUTE_KEPT *keptList;             /* under Wk6Lock */
/* The host's door (record 0122, section 3.1, item 5): WKNDIS.SYS's exports,
 * absent from an older host. The door is a control the host makes once, on
 * the driver object of a registered wrapper, and never deletes; a request
 * for it is served by the host before anything of a wrapper is asked, and
 * before the host's record of its devices is read (the door is on that
 * record, which answers a host device no registration owns as being
 * deleted). This layer's dispatch stays on the object after a withdrawal
 * (ROUTE_KEPT), so the door stays reachable through it; the object is not
 * registered again while the door is on it (initWrapper). */
typedef BOOLEAN (NTAPI *ROUTE_DOOR_ON)(PDRIVER_OBJECT);
typedef BOOLEAN (NTAPI *ROUTE_DOOR_DISPATCH)(PDEVICE_OBJECT, PIRP, NTSTATUS *);
static ROUTE_DOOR_ON hostDoorOn;
static ROUTE_DOOR_DISPATCH hostDoorDispatch;

static VOID requestReset(PVOID handle)
{
    hostRequestReset(handle);
}
static WK6_BENEATH lower;

static VOID (WK6_API *initializeWrapper)(PVOID *, PVOID, PVOID, PVOID);
static VOID (WK6_API *openAdapterKey)(WKN_STATUS *, PVOID *, PVOID);
static VOID (WK6_API *deviceProperty)(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *,
    PDEVICE_OBJECT *, PVOID *, PVOID *);
static PVOID (WK6_API *getCancelId)(WKN_PACKET *);
static WKN_STATUS (WK6_API *registerDevice)(PVOID, PUNICODE_STRING, PUNICODE_STRING,
    PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *);
static WKN_STATUS (WK6_API *deregisterDevice)(PVOID);
static VOID (WK6_API *initializeTimer)(WKN_NDIS_TIMER *, PVOID, PVOID);
static VOID (WK6_API *setTimer)(WKN_NDIS_TIMER *, UINT);
static VOID (WK6_API *cancelTimer)(WKN_NDIS_TIMER *, PBOOLEAN);

static PVOID allocate(size_t size, WKN6_U32 tag)
{
    return ExAllocatePoolWithTag(NonPagedPool, size, tag);
}

static VOID release(PVOID memory) { ExFreePool(memory); }

/* Record 0085 amendment. The NT 4.0 DDK's MDL has a signed CSHORT Size;
 * 24 MiB takes 6144 x86 PFNs and leaves room for the MDL header. The
 * aggregate cap includes allocations still being built or torn down. */
#define ROUTE_MAP_MIN (1UL << 20)
#define ROUTE_MAP_MAX (24UL << 20)
#define ROUTE_MAP_BUDGET (32UL << 20)

typedef NTSTATUS (NTAPI *ROUTE_ALLOCATE_VIEW)(HANDLE, PVOID *, ULONG_PTR, SIZE_T *, ULONG, ULONG);
typedef NTSTATUS (NTAPI *ROUTE_FREE_VIEW)(HANDLE, PVOID *, SIZE_T *, ULONG);
typedef PVOID (NTAPI *ROUTE_MAP_PAGES)(PMDL, KPROCESSOR_MODE);
typedef VOID (NTAPI *ROUTE_UNLOCK_PAGES)(PMDL);
typedef BOOLEAN (NTAPI *ROUTE_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
typedef PVOID (NTAPI *ROUTE_PROCESS)(VOID);

/* ZwAllocateVirtualMemory creates the view in this process. Only the
 * System process may own it, so a user process cannot race its release
 * or keep an alias to memory later filled by the miniport. */
#define ROUTE_CURRENT_PROCESS ((HANDLE)(ULONG_PTR)-1)
#define ROUTE_MEM_COMMIT_RESERVE 0x3000UL
#define ROUTE_PAGE_READWRITE 4UL
#define ROUTE_MEM_RELEASE 0x8000UL

typedef struct ROUTE_MAPPING {
    struct ROUTE_MAPPING *Next;
    PVOID Address;
    PMDL Mdl;
    ROUTE_UNLOCK_PAGES Unlock;
    ULONG Charge;
} ROUTE_MAPPING;

static ROUTE_MAPPING *mappedMemory, *pendingViews; /* under Wk6Lock */
static ULONG mappedBytes;

static PVOID routeSystemRoutine(PCWSTR name)
{
    UNICODE_STRING key;
    RtlInitUnicodeString(&key, name);
    return MmGetSystemRoutineAddress(&key);
}

static BOOLEAN routeMapContext(void)
{
    ROUTE_VERSION version;
    PVOID *system;
    ROUTE_PROCESS current;
    ULONG major = 0, minor = 0;
    if (!host || KeGetCurrentIrql() != PASSIVE_LEVEL) return FALSE;
    version = (ROUTE_VERSION)routeSystemRoutine(L"PsGetVersion");
    if (!version) return FALSE;
    version(&major, &minor, NULL, NULL);
    if (major != 4 || minor != 0) return FALSE;
    system = (PVOID *)routeSystemRoutine(L"PsInitialSystemProcess");
    current = (ROUTE_PROCESS)routeSystemRoutine(L"IoGetCurrentProcess");
    return system && *system && current && current() == *system;
}

#if defined(WK6_ROUTE_A_TEST)
extern BOOLEAN Wk6TestProbeLockedPages(PVOID, PMDL);
#define routeLockPages Wk6TestProbeLockedPages
#else
static BOOLEAN routeLockPages(PVOID probe, PMDL mdl)
{
    typedef VOID (NTAPI *PROBE)(PMDL, KPROCESSOR_MODE, LOCK_OPERATION);
    __try {
        ((PROBE)probe)(mdl, UserMode, IoModifyAccess);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
    return TRUE;
}
#endif

static VOID routeReleaseBudget(ULONG bytes)
{
    KIRQL oldIrql;
    Wk6Lock(&oldIrql);
    mappedBytes -= bytes;
    Wk6Unlock(oldIrql);
}

static BOOLEAN routeDropView(ROUTE_FREE_VIEW drop, PVOID address)
{
    SIZE_T size = 0;
    return NT_SUCCESS(drop(ROUTE_CURRENT_PROCESS, &address, &size, ROUTE_MEM_RELEASE));
}

static VOID routeKeepView(ROUTE_MAPPING *record, PVOID view)
{
    KIRQL oldIrql;
    record->Address = view;
    Wk6Lock(&oldIrql);
    record->Next = pendingViews;
    pendingViews = record;
    Wk6Unlock(oldIrql);
}

static BOOLEAN routeRecoverView(ROUTE_FREE_VIEW drop)
{
    ROUTE_MAPPING *record;
    KIRQL oldIrql;
    Wk6Lock(&oldIrql);
    record = pendingViews;
    if (record) pendingViews = record->Next;
    Wk6Unlock(oldIrql);
    if (!record) return TRUE;
    if (!routeDropView(drop, record->Address)) {
        routeKeepView(record, record->Address);
        return FALSE;
    }
    routeReleaseBudget(record->Charge);
    release(record);
    return TRUE;
}

static PVOID routeAllocateMapping(ULONG length)
{
    ROUTE_ALLOCATE_VIEW reserve;
    ROUTE_FREE_VIEW drop;
    ROUTE_MAP_PAGES map;
    ROUTE_UNLOCK_PAGES unlock;
    ROUTE_MAPPING *record;
    PMDL mdl;
    PVOID probe, view = NULL, address = NULL;
    SIZE_T size = length;
    ULONG charge;
    KIRQL oldIrql;
    BOOLEAN locked = FALSE, reserved;

    if (length < ROUTE_MAP_MIN || length > ROUTE_MAP_MAX) return NULL;
    /* The view starts on a page boundary. The request bound above keeps
     * the rounded charge within the budget and the addition in range. */
    charge = (length + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
    if (!routeMapContext()) {
        DbgPrint("wkndis6: allocation fallback unavailable in this context (%u bytes)\n", length);
        return NULL;
    }
    reserve = (ROUTE_ALLOCATE_VIEW)routeSystemRoutine(L"ZwAllocateVirtualMemory");
    drop = (ROUTE_FREE_VIEW)routeSystemRoutine(L"ZwFreeVirtualMemory");
    probe = routeSystemRoutine(L"MmProbeAndLockPages");
    map = (ROUTE_MAP_PAGES)routeSystemRoutine(L"MmMapLockedPages");
    unlock = (ROUTE_UNLOCK_PAGES)routeSystemRoutine(L"MmUnlockPages");
    if (!reserve || !drop || !probe || !map || !unlock) {
        DbgPrint("wkndis6: allocation fallback kernel routines unavailable\n");
        return NULL;
    }
    if (!routeRecoverView(drop)) return NULL;

    Wk6Lock(&oldIrql);
    reserved = mappedBytes <= ROUTE_MAP_BUDGET - charge;
    if (reserved) mappedBytes += charge;
    Wk6Unlock(oldIrql);
    if (!reserved) return NULL;

    record = allocate(sizeof(*record), ROUTE_TAG);
    if (!record) {
        routeReleaseBudget(charge);
        return NULL;
    }
    record->Charge = charge;
    if (NT_SUCCESS(reserve(ROUTE_CURRENT_PROCESS, &view, 0, &size,
        ROUTE_MEM_COMMIT_RESERVE, ROUTE_PAGE_READWRITE))) {
        mdl = IoAllocateMdl(view, length, FALSE, FALSE, NULL);
        if (mdl) {
            locked = routeLockPages(probe, mdl);
            if (locked) {
                /* Private MDL, so no second mapper can change the bit. */
                mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
                address = map(mdl, KernelMode);
                mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
            }
        }
        if (routeDropView(drop, view)) {
            if (address) {
                record->Address = address;
                record->Mdl = mdl;
                record->Unlock = unlock;
                Wk6Lock(&oldIrql);
                record->Next = mappedMemory;
                mappedMemory = record;
                Wk6Unlock(oldIrql);
                DbgPrint("wkndis6: allocation fallback mapped %u bytes\n", length);
                return address;
            }
            view = NULL;
        }

        if (locked) unlock(mdl); /* Also releases this MDL's system mapping. */
        if (mdl) IoFreeMdl(mdl);
        if (view && !routeDropView(drop, view)) {
            routeKeepView(record, view);
            DbgPrint("wkndis6: allocation view release deferred after retry\n");
            return NULL;
        }
    }
    routeReleaseBudget(record->Charge);
    release(record);
    return NULL;
}

PVOID WK6_API Wk6RouteAllocateMemory(PVOID handle, WKN6_U32 length, WKN6_U32 tag, int priority)
{
    PVOID address = NdisAllocateMemoryWithTagPriority(handle, length, tag, priority);
    return address ? address : routeAllocateMapping(length);
}

VOID WK6_API Wk6RouteFreeMemory(PVOID address, UINT bytes, UINT flags)
{
    ROUTE_MAPPING **link, *record;
    KIRQL oldIrql;
    Wk6Lock(&oldIrql);
    for (link = &mappedMemory; *link && (*link)->Address != address; link = &(*link)->Next) ;
    record = *link;
    if (record) *link = record->Next;
    Wk6Unlock(oldIrql);
    if (!record) {
        NdisFreeMemory(address, bytes, flags);
        return;
    }
    record->Unlock(record->Mdl);
    IoFreeMdl(record->Mdl);
    routeReleaseBudget(record->Charge);
    release(record);
}

/* Record 0119, easy-names amendment: the pair of Wk6RouteAllocateMemory, a mapping
 * of the fallback included. */
VOID WK6_API Wk6RouteFreeMemoryWithTagPriority(PVOID handle, PVOID address, WKN6_U32 tag)
{
    (void)handle;
    (void)tag;
    if (address) Wk6RouteFreeMemory(address, 0, 0);
}

/* Question 1047: the same free for NdisAllocateMemoryWithTag's block. Each of
 * the three frees takes a mapping of the fallback back as its own; any other
 * block is the kernel pool's, which both the core and WKNDIS.SYS allocate
 * from, and goes to the lower NdisFreeMemory, which ignores the length. */
VOID WK6_API Wk6RouteFreeMemoryWithTag(PVOID address, WKN6_U32 tag)
{
    (void)tag;
    if (address) Wk6RouteFreeMemory(address, 0, 0);
}

static PVOID allocateMdl(PVOID address, WKN6_U32 length)
{
    return IoAllocateMdl(address, length, FALSE, FALSE, NULL);
}

static VOID buildMdl(PVOID mdl) { MmBuildMdlForNonPagedPool((PMDL)mdl); }
static VOID freeMdl(PVOID mdl) { IoFreeMdl(mdl); }

static VOID reportUnknownMdl(PVOID mdl)
{
    DbgPrint("wkndis6: NdisFreeMdl of an MDL not live here %p\n", mdl);
}

static WK6_MDL_TABLE mdlTable;

static int describeMdl(PVOID handle, PVOID *next, const WKN6_U8 **address, WKN6_U32 *length)
{
    PMDL mdl = handle;
    *next = mdl->Next;
    *length = MmGetMdlByteCount(mdl);
    if (!address) return 1;
#if defined(WK6_ROUTE_A_TEST)
    *address = mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL) ?
        mdl->MappedSystemVa : MmMapLockedPages(mdl, KernelMode);
#else
    *address = MmGetSystemAddressForMdlSafe(mdl, NormalPagePriority);
#endif
    return 1;
}

static PVOID partialMdl(PVOID handle, WKN6_U32 offset, WKN6_U32 length)
{
    PMDL source = handle, target;
    PVOID address;
    CSHORT allocationFlags;
    if (!length || offset > MmGetMdlByteCount(source) ||
        length > MmGetMdlByteCount(source) - offset) return NULL;
    address = (PUCHAR)MmGetMdlVirtualAddress(source) + offset;
    target = allocateMdl(address, length);
    if (target) {
        allocationFlags = target->MdlFlags &
            (MDL_ALLOCATED_FIXED_SIZE | MDL_ALLOCATED_MUST_SUCCEED);
        IoBuildPartialMdl(source, target, address, length);
        /* The partial builder can overwrite the allocator's free-path bits. */
        target->MdlFlags |= allocationFlags;
        Wk6RememberMdl(target);
    }
    return target;
}

static VOID linkMdl(PVOID mdl, PVOID next) { ((PMDL)mdl)->Next = next; }
static KIRQL currentIrql(void) { return KeGetCurrentIrql(); }

static WKN6_U64 interruptTime(void)
{
    LARGE_INTEGER ticks;
    /* The same legacy clock as WKNDIS's NdisGetSystemUpTime. */
    KeQueryTickCount(&ticks);
    return (WKN6_U64)ticks.QuadPart * KeQueryTimeIncrement();
}

static WKN6_U64 systemTime(void)
{
    LARGE_INTEGER time;
    KeQuerySystemTime(&time);
    return (WKN6_U64)time.QuadPart;
}

static VOID freeTimer(PVOID object)
{
    ROUTE_TIMER *timer = object;
    KIRQL irql;
    int dispose;
    Wk6Lock(&irql);
    dispose = --timer->Refs == 0;
    Wk6Unlock(irql);
    if (dispose) release(timer);
}

static VOID WK6_API timerFired(PVOID dpc, PVOID context, PVOID a, PVOID b)
{
    ROUTE_TIMER *timer = context;
    VOID (*done)(PVOID) = timer->Done;
    PVOID argument = timer->Context;
    (void)dpc; (void)a; (void)b;
    timer->Run(argument);
    /* This is the native NDIS timer callback. Return the arm before
     * completion can rearm the timer or queue its finalizer. */
    freeTimer(timer);
    done(argument);
}

static PVOID allocateTimer(VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    ROUTE_TIMER *timer = allocate(sizeof(*timer), ROUTE_TAG);
    if (timer) {
        timer->Run = run;
        timer->Done = done;
        timer->Context = context;
        timer->Refs = 1;
        initializeTimer(&timer->Timer, (PVOID)timerFired, timer);
    }
    return timer;
}

static VOID armTimer(PVOID object, WKN6_U32 milliseconds)
{
    ROUTE_TIMER *timer = object;
    KIRQL irql;
    Wk6Lock(&irql);
    ++timer->Refs;
    Wk6Unlock(irql);
    setTimer(&timer->Timer, milliseconds);
}

static int disarmTimer(PVOID object)
{
    ROUTE_TIMER *timer = object;
    BOOLEAN cancelled = FALSE;
    cancelTimer(&timer->Timer, &cancelled);
    if (cancelled) freeTimer(timer);
    return cancelled != FALSE;
}

static VOID NTAPI runWork(PVOID object)
{
    ROUTE_WORK *work = object;
    VOID (*done)(PVOID) = work->Done;
    PVOID argument = work->Context;
    work->Run(argument);
    done(argument);
}

static PVOID allocateWork(PDEVICE_OBJECT device)
{
    /* The NDIS 6 work record pins its driver or adapter across the call. */
    (void)device;
    return allocate(sizeof(ROUTE_WORK), ROUTE_TAG);
}

static VOID queueWork(PVOID object, VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    ROUTE_WORK *work = object;
    work->Run = run;
    work->Done = done;
    work->Context = context;
    ExInitializeWorkItem(&work->Item, runWork, work);
    ExQueueWorkItem(&work->Item, DelayedWorkQueue);
}

static const WK6_KERNEL kernel = {
    allocate, release, allocateMdl, buildMdl, freeMdl, describeMdl, partialMdl,
    linkMdl, currentIrql, interruptTime, systemTime,
    allocateTimer, armTimer, disarmTimer, freeTimer,
    allocateWork, queueWork, release, &mdlTable, reportUnknownMdl
};

static WKN_STATUS addUpper(PDRIVER_OBJECT object, PDEVICE_OBJECT pdo)
{
    return (WKN_STATUS)Wk6AddDevice(object, pdo);
}

static VOID removeUpper(PDRIVER_OBJECT object, PDEVICE_OBJECT pdo)
{
    Wk6RemoveDevice(object, pdo);
}

static const WK_ROUTE_A_CALLBACKS callbacks = {
    Wk6BeforeDrain, Wk6Stop, addUpper, removeUpper
};

static VOID WK6_API initWrapper(PVOID *wrapper, PVOID object, PVOID path, PVOID reserved)
{
    *wrapper = NULL;
    if (!((PDRIVER_OBJECT)object)->DriverExtension) return;
    /* A driver object that holds the supplicant's door is not registered
     * again: the host's registration would write its own entries over this
     * layer's dispatch while the vendor's other devices and the door are
     * live (record 0122, section 3.1, item 5). The vendor's devices stay
     * served by the kept entries (ROUTE_KEPT), the door by the host. */
    if (hostDoorOn && hostDoorOn((PDRIVER_OBJECT)object)) {
        DbgPrint("wkndis6: a driver object that keeps the supplicant's door is not registered again\n");
        return;
    }
    initializeWrapper(wrapper, object, path, reserved);
    if (*wrapper) host->Prepare(*wrapper, &callbacks);
}

static int resolveInitialize(PVOID handle, PVOID config, WK6_INIT_INFO *info)
{
    PDEVICE_OBJECT fdo = NULL, pdo = NULL;
    (void)config;
    deviceProperty(handle, &pdo, &fdo, NULL, NULL, NULL);
    if (!fdo || !pdo) return FALSE;
    info->DriverObject = fdo->DriverObject;
    info->DeviceKey = pdo;
    return TRUE;
}

static WKN6_STATUS openConfiguration(WK6_DRIVER *d, WK6_ADAPTER *a, PVOID *handle)
{
    WKN_STATUS status;
    ROUTE_DRIVER *route = d->RouteContext;
    if (a) {
        openAdapterKey(&status, handle, a->Lower);
        return (WKN6_STATUS)status;
    }
    return (WKN6_STATUS)host->OpenDriverKey(route ? &route->Path : d->RegistryPath, handle);
}

static VOID logStatus(WKN6_STATUS status)
{
    DbgPrint("wkndis6: dropped status %08lx\n", (ULONG)status);
}

static VOID trace(const char *what, WKN6_STATUS status)
{
    DbgPrint("wkndis6: %s (%08lx)\n", what, (ULONG)status);
}

static WKN_PACKET *allocateReceive(PVOID adapter, PVOID mdl, WKN6_U32 length, WKN6_STATUS status)
{
    (void)adapter;
    return host->ReceivePacket(mdl, length, status);
}

static WKN6_STATUS WK6_API openDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *entries, PDEVICE_OBJECT *device, PVOID *handle)
{
    return (WKN6_STATUS)registerDevice(wrapper, name, link, entries, device, handle);
}

static VOID WK6_API closeDevice(PVOID handle) { (void)deregisterDevice(handle); }

static WK6_DRIVER *enterRoute(PDRIVER_OBJECT object)
{
    WK6_DRIVER *d = Wk6ReferenceDriverObject(object);
    KIRQL irql;
    if (!d) return NULL;
    Wk6Lock(&irql);
    if (d->Closing) {
        Wk6Unlock(irql);
        Wk6ReleaseDriver(d);
        return NULL;
    }
    ++d->RouteCalls;
    Wk6Unlock(irql);
    return d;
}

static VOID leaveRoute(WK6_DRIVER *d)
{
    KIRQL irql;
    Wk6Lock(&irql);
    --d->RouteCalls;
    KeSetEvent(&d->Changed, IO_NO_INCREMENT, FALSE);
    Wk6Unlock(irql);
    Wk6ReleaseDriver(d);
}

static NTSTATUS NTAPI filterCompleted(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS filterResources(WK6_DRIVER *d, PDEVICE_OBJECT pdo, PDEVICE_OBJECT next, PIRP irp)
{
    IO_STATUS_BLOCK result;
    KEVENT done;

    /* WKNDIS only forwards this minor request. Keep the IRP on the
     * adapter's stack frame while the image sees the lower result. */
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, filterCompleted, &done, TRUE, TRUE, TRUE);
    if (IoCallDriver(next, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    result = irp->IoStatus;
    /* The parent PDO can leave the initial STATUS_NOT_SUPPORTED in
     * place. The PnP manager supplies the input list even in that case. */
    if ((NT_SUCCESS(result.Status) || result.Status == STATUS_NOT_SUPPORTED) &&
            Wk6PnpIrp(d, pdo, irp, FALSE) == WKN6_STATUS_SUCCESS) {
        result.Status = STATUS_SUCCESS;
        result.Information = irp->IoStatus.Information;
    }
    irp->IoStatus = result;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return result.Status;
}

static NTSTATUS dispatchAdapterPnp(WK6_DRIVER *d, PDEVICE_OBJECT device, PIRP irp,
    PDRIVER_DISPATCH entry, unsigned minor)
{
    PDEVICE_OBJECT fdo = NULL, pdo = NULL, next = NULL;
    NTSTATUS status;

    if ((minor == IRP_MN_START_DEVICE || minor == IRP_MN_STOP_DEVICE) && !d->Pnp.StartDevice)
        return entry(device, irp);
    if (minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS && !d->Pnp.FilterResourceRequirements)
        return entry(device, irp);

    /* The host validates the candidate handle in its live adapter table:
     * an anchor or control device does not resolve to an adapter FDO. */
    deviceProperty(device->DeviceExtension, &pdo, &fdo, &next, NULL, NULL);
    if (fdo != device || !pdo) return entry(device, irp);

    if (minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS && next)
        return filterResources(d, pdo, next, irp);
    if (minor == IRP_MN_START_DEVICE) {
        status = (NTSTATUS)Wk6PnpIrp(d, pdo, irp, TRUE);
        if (!NT_SUCCESS(status)) {
            irp->IoStatus.Status = status;
            irp->IoStatus.Information = 0;
            IoCompleteRequest(irp, IO_NO_INCREMENT);
            return status;
        }
    }
    /* WKNDIS waits for the PDO and completes START before returning. */
    status = entry(device, irp);
    if (minor == IRP_MN_START_DEVICE || minor == IRP_MN_STOP_DEVICE)
        Wk6PnpStartResult(d, pdo, minor == IRP_MN_START_DEVICE && NT_SUCCESS(status));
    return status;
}

/* The vendor's entry for a major function of a withdrawn driver object,
 * NULL while none is withdrawn (registering, registered or withdrawing). */
static PDRIVER_DISPATCH keptEntry(PDRIVER_OBJECT object, unsigned major)
{
    PDRIVER_DISPATCH entry = NULL;
    ROUTE_KEPT *k;
    KIRQL irql;
    if (major > IRP_MJ_MAXIMUM_FUNCTION) return NULL;
    Wk6Lock(&irql);
    for (k = keptList; k && k->Object != object; k = k->Next) ;
    if (k && k->Withdrawn) entry = k->Dispatch[major];
    Wk6Unlock(irql);
    return entry;
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    WK6_DRIVER *d;
    PDRIVER_DISPATCH entry = NULL;
    NTSTATUS status;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    unsigned major = stack->MajorFunction, minor = stack->MinorFunction;
    BOOLEAN owned;
    BOOLEAN ours;
    /* The supplicant's door first: the host's own control, answered by the
     * host whatever registration the object has now or had. */
    if (hostDoorDispatch && hostDoorDispatch(device, irp, &status)) return status;
    /* Read once, before admission: a device of the host's stays the host's
     * from its making until its deletion is done, whatever registration the
     * object has now or had, so a request for it never reaches a vendor's
     * entry, whatever a withdrawal does meanwhile. */
    ours = hostDevice(device);
    d = enterRoute(device->DriverObject);
    if (!d && !ours) {
        /* A vendor device no registration admits: refused while one
         * registers or is withdrawn, the vendor's kept entry after a
         * withdrawal. The live table is not read: this layer's dispatch is
         * on it. A device of the host's past its record is the host's. */
        if (hostRetired(device, irp, &status)) return status;
        entry = keptEntry(device->DriverObject, major);
        if (entry) return entry(device, irp);
    }
    if (d) {
        ROUTE_DRIVER *route = d->RouteContext;
        if (host->DispatchNode(device, irp, &status)) {
            leaveRoute(d);
            return status;
        }
        owned = host->OwnsDevice(d->Wrapper, device);
        if (!owned && !ours && hostRetired(device, irp, &status)) {
            leaveRoute(d);
            return status;
        }
        entry = owned ? route->Lower.Dispatch[major] : ours ? NULL : d->Original.Dispatch[major];
        if (entry) {
            if (owned && major == IRP_MJ_PNP && (minor == IRP_MN_START_DEVICE ||
                    minor == IRP_MN_STOP_DEVICE || minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS))
                status = dispatchAdapterPnp(d, device, irp, entry, minor);
            else
                status = entry(device, irp);
            leaveRoute(d);
            return status;
        }
        leaveRoute(d);
    }
    /* The host's device that no registration owns: the host answers it, by
     * its record or, the record ended since it was read, by its stamp. */
    if (ours && (hostDispatch(device, irp, &status) || hostRetired(device, irp, &status))) return status;
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT pdo)
{
    WK6_DRIVER *d = enterRoute(object);
    ROUTE_DRIVER *route;
    NTSTATUS status;
    if (!d) return STATUS_NO_SUCH_DEVICE;
    route = d->RouteContext;
    status = (NTSTATUS)Wk6AddDevice(object, pdo);
    if (NT_SUCCESS(status) && d->Original.AddDevice)
        status = d->Original.AddDevice(object, pdo);
    if (NT_SUCCESS(status))
        status = route->Lower.AddDevice(object, pdo);
    if (!NT_SUCCESS(status)) Wk6RemoveDevice(object, pdo);
    leaveRoute(d);
    return status;
}

static VOID NTAPI vendorUnload(PDRIVER_OBJECT object)
{
    WK6_DRIVER *d = Wk6ReferenceDriverObject(object);
    PDRIVER_UNLOAD next;
    if (!d) return;
    next = d->Original.Unload;
    if ((PVOID)next == d->Chars.UnloadHandler) next = NULL;
    Wk6ReleaseDriver(d);
    Wk6UnloadDriver(object);
    Wk6DriverEntryFailed(object);        /* also covers a vendor unload without deregistration */
    if (next) next(object);
}

static VOID chainDriver(WK6_DRIVER *d, int afterEntry)
{
    PDRIVER_OBJECT object = d->Object;
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
        if (afterEntry && object->MajorFunction[i] != dispatch)
            d->Original.Dispatch[i] = object->MajorFunction[i];
        object->MajorFunction[i] = dispatch;
    }
    if (afterEntry && object->DriverExtension->AddDevice != addDevice)
        d->Original.AddDevice = object->DriverExtension->AddDevice;
    object->DriverExtension->AddDevice = addDevice;
    if (afterEntry && object->DriverUnload != vendorUnload)
        d->Original.Unload = object->DriverUnload;
    object->DriverUnload = vendorUnload;
}

static WKN6_STATUS bindDriver(WK6_DRIVER *d, const WK6_DRIVER_ENTRIES *original)
{
    PDRIVER_OBJECT object = d->Object;
    PUNICODE_STRING path = d->RegistryPath;
    unsigned i, bytes = path && path->Buffer ? path->Length : 0;
    ROUTE_DRIVER *route = allocate(FIELD_OFFSET(ROUTE_DRIVER, Text) + bytes + sizeof(WCHAR), ROUTE_TAG);
    ROUTE_KEPT *kept, *fresh = NULL;
    KIRQL irql;
    (void)original;
    if (!route) return WKN6_STATUS_RESOURCES;
    Wk6Lock(&irql);
    for (kept = keptList; kept && kept->Object != object; kept = kept->Next) ;
    if (!kept) {
        /* The object's first bind: its record allocated outside the lock,
         * then looked for again. */
        Wk6Unlock(irql);
        fresh = allocate(sizeof(*fresh), ROUTE_TAG);
        if (!fresh) {
            release(route);
            return WKN6_STATUS_RESOURCES;
        }
        Wk6Lock(&irql);
        for (kept = keptList; kept && kept->Object != object; kept = kept->Next) ;
    }
    if (!kept) {
        kept = fresh;
        fresh = NULL;
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) kept->Dispatch[i] = NULL;
        kept->Object = object;
        kept->Next = keptList;
        keptList = kept;
    }
    /* A registration again after a withdrawal captured this layer's dispatch
     * as the vendor's entries; the vendor's are the kept ones. A request for
     * a vendor device is refused from here until the registration is done. */
    kept->Withdrawn = FALSE;
    kept->Owner = d;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        if (d->Original.Dispatch[i] == dispatch) d->Original.Dispatch[i] = kept->Dispatch[i];
    Wk6Unlock(irql);
    if (fresh) release(fresh);
    route->Kept = kept;
    route->EntryDone = FALSE;
    route->Path.Buffer = bytes ? route->Text : NULL;
    route->Path.Length = (USHORT)bytes;
    route->Path.MaximumLength = (USHORT)bytes;
    for (i = 0; i < bytes / sizeof(WCHAR); ++i) route->Text[i] = path->Buffer[i];
    route->Text[i] = 0;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        route->Lower.Dispatch[i] = object->MajorFunction[i];
    route->Lower.AddDevice = object->DriverExtension->AddDevice;
    d->RouteContext = route;
    chainDriver(d, 0);
    return WKN6_STATUS_SUCCESS;
}

static VOID drainDriverObjects(PVOID driver)
{
    Wk6DrainDriverObjects(driver);
}

/* The dispatch entries stay this layer's (ROUTE_KEPT); the add-device and
 * unload entries go back to the vendor's, as no host device depends on them.
 * A withdrawal inside the vendor's DriverEntry (its own deregistration in
 * an entry that then fails, before the entry's result recaptures its slots)
 * takes a slot the vendor wrote after its registration as its entry and
 * puts the layer's dispatch back over it. After the entry has returned the
 * live table is not read: a later registration of the object may have the
 * host's entries on it until that one binds. */
static VOID withdraw(WK6_DRIVER *d)
{
    ROUTE_DRIVER *route = d->RouteContext;
    PDRIVER_DISPATCH *live = d->Object->MajorFunction;
    unsigned i;
    KIRQL irql;
    if (d->Wrapper) host->Withdraw(d->Wrapper, drainDriverObjects, d);
    else Wk6DrainDriverObjects(d);
    if (!route) return;
    Wk6Lock(&irql);
    if (route->Kept->Owner == d)
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) {
            if (!route->EntryDone && live[i] != dispatch) {
                d->Original.Dispatch[i] = live[i];
                live[i] = dispatch;
            }
            if (d->Original.Dispatch[i] != dispatch) route->Kept->Dispatch[i] = d->Original.Dispatch[i];
        }
    Wk6Unlock(irql);
    if (d->Object->DriverExtension->AddDevice == addDevice)
        d->Object->DriverExtension->AddDevice = d->Original.AddDevice;
    if (d->Object->DriverUnload == vendorUnload) d->Object->DriverUnload = d->Original.Unload;
}

/* The kept entries serve the vendor's devices only from here, once the
 * host's release has deregistered the controls left on the wrapper. */
static VOID releaseDriver(WK6_DRIVER *d)
{
    ROUTE_DRIVER *route = d->RouteContext;
    KIRQL irql;
    if (d->Wrapper) host->Release(d->Wrapper);
    if (!route) return;
    Wk6Lock(&irql);
    /* A later registration of the object may have bound meanwhile (the core
     * takes this one off its list before the release): the record is then
     * that one's, published by its own release. */
    if (route->Kept->Owner == d) route->Kept->Withdrawn = TRUE;
    Wk6Unlock(irql);
    release(route);
}

VOID NTAPI Wk6HostedEntryResult(PDRIVER_OBJECT object, NTSTATUS status)
{
    WK6_DRIVER *d = enterRoute(object);
    /* At either result, the entries the vendor wrote after its registration
     * are taken as its own and the layer's put back: a failed DriverEntry
     * after a successful registration withdraws it, leaving the layer's
     * dispatch on the object (record 0085, section 3.10a), and a slot the
     * vendor wrote late must not bypass it for a device that outlives the
     * withdrawal. */
    if (d) {
        ROUTE_DRIVER *route = d->RouteContext;
        if (route) {
            chainDriver(d, 1);
            route->EntryDone = TRUE;
        }
        leaveRoute(d);
    }
    if (!NT_SUCCESS(status)) Wk6DriverEntryFailed(object);
}

/* WKNDIS and WKNDIS6 stay resident in both backend loaders
 * (hload.c WhNdisLookup/ndis6Lookup and vxd_loader.c ndisLookup/
 * ndis6Lookup). The WDMHOST/WDMKIT table outlives vendor controls
 * released in closeDevice and the per-driver context in releaseDriver.
 * The core lock is held at DISPATCH_LEVEL. Call only the resident
 * table publisher, which must not call back into this layer. */
static WK_DIAG_PUBLISH routeDiagPublish;

static void routeDiag(WK6_ADAPTER *a, ULONG operation)
{
    routeDiagPublish(operation, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
}

BOOLEAN WK6_API Wk6BindRouteA(ROUTE_LOOKUP lookup)
{
    WK_ROUTE_A_QUERY query = (WK_ROUTE_A_QUERY)lookup("WkNdisRouteA2");
    if (!query) return TRUE;              /* other routes bind their own beneath table */
    if (host) return TRUE;
#define REQUIRED(field, name, result, args) \
    if (!(field = (result (WK6_API *) args)lookup(name))) return FALSE
    REQUIRED(initializeWrapper, "NdisInitializeWrapper", VOID, (PVOID *, PVOID, PVOID, PVOID));
    REQUIRED(lower.RegisterMiniport, "NdisMRegisterMiniport", ULONG, (PVOID, WKN_CHARS *, UINT));
    REQUIRED(lower.SetAttributes, "NdisMSetAttributesEx", VOID, (PVOID, PVOID, UINT, ULONG, int));
    REQUIRED(lower.RegisterShutdown, "NdisMRegisterAdapterShutdownHandler", VOID, (PVOID, PVOID, PVOID));
    REQUIRED(lower.DeregisterShutdown, "NdisMDeregisterAdapterShutdownHandler", VOID, (PVOID));
    REQUIRED(lower.IndicateStatus, "NdisMIndicateStatus", VOID, (PVOID, ULONG, PVOID, UINT));
    REQUIRED(lower.StatusComplete, "NdisMIndicateStatusComplete", VOID, (PVOID));
    REQUIRED(lower.QueryComplete, "NdisMQueryInformationComplete", VOID, (PVOID, ULONG));
    REQUIRED(lower.SetComplete, "NdisMSetInformationComplete", VOID, (PVOID, ULONG));
    REQUIRED(lower.ResetComplete, "NdisMResetComplete", VOID, (PVOID, ULONG, BOOLEAN));
    REQUIRED(lower.SendComplete, "NdisMSendComplete", VOID, (PVOID, WKN_PACKET *, ULONG));
    REQUIRED(registerDevice, "NdisMRegisterDevice", WKN_STATUS, (PVOID, PUNICODE_STRING,
        PUNICODE_STRING, PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *));
    REQUIRED(deregisterDevice, "NdisMDeregisterDevice", WKN_STATUS, (PVOID));
    REQUIRED(lower.CloseConfiguration, "NdisCloseConfiguration", VOID, (PVOID));
    REQUIRED(openAdapterKey, "NdisOpenConfiguration", VOID, (WKN_STATUS *, PVOID *, PVOID));
    REQUIRED(deviceProperty, "NdisMGetDeviceProperty", VOID, (PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *,
        PDEVICE_OBJECT *, PVOID *, PVOID *));
    REQUIRED(getCancelId, "NdisGetPacketCancelId", PVOID, (WKN_PACKET *));
    REQUIRED(initializeTimer, "NdisInitializeTimer", VOID, (WKN_NDIS_TIMER *, PVOID, PVOID));
    REQUIRED(setTimer, "NdisSetTimer", VOID, (WKN_NDIS_TIMER *, UINT));
    REQUIRED(cancelTimer, "NdisCancelTimer", VOID, (WKN_NDIS_TIMER *, PBOOLEAN));
#undef REQUIRED

    host = query();
    lower.InitializeWrapper = initWrapper;
    lower.BindDriver = bindDriver;
    lower.Withdraw = withdraw;
    lower.ReleaseDriver = releaseDriver;
    lower.ResolveInitialize = resolveInitialize;
    lower.ReadVersion = host->Version;
    hostRequestReset = (WK_ROUTE_A_REQUEST_RESET)lookup("WkNdisRouteARequestReset");
    hostDevice = (ROUTE_HOST_DEVICE)lookup("WkNdisHostOwns");
    hostDispatch = (ROUTE_HOST_DISPATCH)lookup("WkNdisHostDispatch");
    hostRetired = (ROUTE_HOST_DISPATCH)lookup("WkNdisHostRetired");
    if (!hostDevice || !hostDispatch || !hostRetired || !hostDevice(NULL)) {
        DbgPrint("wkndis6: the host does not keep its devices (an older WKNDIS.SYS or backend); route A not bound\n");
        hostDevice = NULL;
        hostDispatch = NULL;
        hostRetired = NULL;
        host = NULL;
        return FALSE;
    }
    hostDoorOn = (ROUTE_DOOR_ON)lookup("WkNdisDoorOn");
    hostDoorDispatch = hostDoorOn ? (ROUTE_DOOR_DISPATCH)lookup("WkNdisDoorDispatch") : NULL;
    if (!hostDoorDispatch) {
        /* A WKNDIS.SYS older than this layer: the kit lays both from one
         * build, so this is a mixed installation; a request for a door is
         * then answered as the host's other devices are. */
        hostDoorOn = NULL;
        DbgPrint("wkndis6: the host serves no door dispatch (an older WKNDIS.SYS)\n");
    }
    lower.RequestReset = hostRequestReset ? requestReset : NULL;
    lower.LogStatus = logStatus;
    lower.Trace = trace;
    lower.TxPoolPackets = lower.RxPoolPackets = ROUTE_PACKETS;
    /* Even on Windows 95 the wrapper presents MDLs here. Its translator
     * copies at the host boundary, and reset and withdrawal can retire
     * lower sends while an image still owns the NBL on any Route A host. */
    lower.CopySendMdls = TRUE;
    lower.FrameLimit = WKN_FRAME_MAX;
    lower.PacketCancelId = getCancelId;
    lower.AllocateReceivePacket = allocateReceive;
    lower.FreeReceivePacket = host->FreePacket;
    lower.IndicateReceivePacket = host->IndicateReceivePacket;
    lower.OpenConfiguration = openConfiguration;
    lower.RegisterDevice = openDevice;
    lower.DeregisterDevice = closeDevice;
    lower.WorkWithoutDevice = TRUE;
#ifdef WK6_PCI_HW
    /* Record 0112: PCI adapters on route A. */
    Wk6HwBind(lookup);
    Wk6HwRoute(&lower);
#endif
    /* Record 0119, processor-counts amendment */
    Wk6BindProcessorCounts((WK6_PROCESSOR_COUNTS)
        routeSystemRoutine(L"ExGetCurrentProcessorCounts"), KeQueryTimeIncrement());
    if (Wk6BindRoute(&lower, &kernel, 0)) {
        routeDiagPublish = (WK_DIAG_PUBLISH)lookup("WkNdisPublishRouteDiag");
        if (routeDiagPublish) Wk6DiagBind(WK_DIAG_ROUTE_A, routeDiag);
        return TRUE;
    }
    host = NULL;
    return FALSE;
}
