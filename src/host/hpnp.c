/* A system-wide Plug and Play manager for pre-PnP NT: the host enumerates
 * the PCI bus, creates a physical device object per matching function,
 * calls the hosted driver's AddDevice routine and starts the stack with the
 * function's raw and translated resources. The PDOs implement the PCI bus
 * driver side of the WDM PnP and power IRPs. */
#include "host.h"
#include "hreslist.h"
#include "husb_bridge.h"
#include "hpure.h"
#include "h600pure.h"
#include "../kernel/wdxpbus.h"
#include "../kernel/wdxpeisabus.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "htree.h"
#include "../include/wkpcipub.h"
typedef NTSTATUS (NTAPI *WH_ASSIGN_SLOT)(PUNICODE_STRING, PUNICODE_STRING, PDRIVER_OBJECT, PDEVICE_OBJECT,
                                         INTERFACE_TYPE, ULONG, ULONG, PCM_RESOURCE_LIST *);
typedef ULONG (NTAPI *WH_BUS_DATA_OFFSET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
/* The import slot of KeNumberProcessors, a CCHAR on NT 3.1 to 4.0. The DDK's
 * KeNumberProcessors, a PCCHAR, is that slot: the NT 4.0 DDK's ntoskrnl.lib
 * defines _KeNumberProcessors at the slot, beside __imp__KeNumberProcessors. */
#if defined(_MSC_VER)
#define processorCount KeNumberProcessors
#else
extern const CCHAR * const processorCount __asm__("__imp__KeNumberProcessors");
#endif

/* The host's PDOs: the walk's, WINUSB's devices' and the published
 * functions' (design record 0037, section 3.4). An entry with no device is
 * free, or, with reserved set, held for a publication being prepared at
 * the location in reservedAt. The table is guarded by the publication
 * lock, as is each published PDO's Pub, Bridge and Node (section 3.1). */
static PDEVICE_OBJECT pdos[WH_MAX_PDOS];
static BOOLEAN reserved[WH_MAX_PDOS];
static ULONG reservedAt[WH_MAX_PDOS];
static ULONG pdoCount, interfaceCount;
static BOOLEAN interfacesInitialized;
static KSPIN_LOCK publicationLock;
static ULONG nextTunnelGrant;
static WH_U32 pubQueued;              /* entries queued to publish or withdraw; read without the lock by WhPubPending */
static BOOLEAN legacyConfig, configProbed, mech1Works;
/* Per walked bus: 0 not yet asked, 1 the HAL has a handler, 2 it has none. */
static UCHAR busAccess[256];
/* The buses the PCI walk reaches; bus 0 from the start. */
static WH_PCI_WALK pciWalk;
static BOOLEAN walked(ULONG bus) { return bus < 256 && (pciWalk.Queued[bus >> 3] & (1u << (bus & 7))) != 0; }
/* The bridges the walk found, bus << 8 | device << 3 | function, whose
 * ranges reach the buses it did not (W2, design record 0037, section 3.6). */
#define WH_MAX_BRIDGES 64
static WH_U32 bridges[WH_MAX_BRIDGES];
static ULONG bridgeCount;
/* WINUSB's settings as the walk read them, for a publication's check. */
static WH_WINUSB walkWinUsb;
static ULONG locationOf(ULONG bus, ULONG slot, ULONG function) { return (bus << 8) | (slot << 3) | function; }
/* Started is read by a publication's check on another thread (design record
 * 0037, section 3.1): every write of it under the publication lock. */
void WhPnpSetStarted(WH_PDO *pdo, BOOLEAN started)
{
    KIRQL old;
    KeAcquireSpinLock(&publicationLock, &old);
    pdo->Started = started;
    KeReleaseSpinLock(&publicationLock, old);
}
/* Functions the HAL reads as empty that mechanism 1 finds: NT 3.5 and
 * 3.51's HALs show no PCI-to-PCI bridge (read on QEMU), so a filter for one
 * (rdcucmf.inf's) would never see it. Bus, device and function packed. */
static ULONG hidden[32];
static ULONG hiddenCount;
static BOOLEAN isHidden(ULONG bus, ULONG slot, ULONG function)
{
    ULONG i, key = (bus << 8) | (slot << 3) | function;
    for (i = 0; i < hiddenCount; ++i) if (hidden[i] == key) return TRUE;
    return FALSE;
}
static const GUID busInterfaceStandard = {0x496b8280, 0x6f25, 0x11d0, {0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f}};
static const GUID busTypePci = {0xc8ebdfb0, 0xb510, 0x11d0, {0x80, 0xe5, 0x00, 0xa0, 0xc9, 0x25, 0x42, 0xe3}};
static const GUID busTypeUsb = {0x9d7debbc, 0xc85d, 0x11d1, {0x9e, 0xb4, 0x00, 0x60, 0x08, 0xc3, 0xa1, 0x9a}};

/* ------------------------------------------------------- configuration */

static ULONG configRead(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length);
static ULONG configWrite(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length);

#include "hpcitun.h"

static ULONG slotNumber(ULONG slot, ULONG function)
{
    PCI_SLOT_NUMBER s;
    s.u.AsULONG = 0;
    s.u.bits.DeviceNumber = slot;
    s.u.bits.FunctionNumber = function;
    return s.u.AsULONG;
}

static void probeConfig(void)
{
    ULONG id = 0, raw;
    if (configProbed) return;
    configProbed = TRUE;
    /* NT 3.1's PC HAL has HalGetBusData but no PCI bus handler. */
    legacyConfig = HalGetBusData(PCIConfiguration, 0, 0, &id, sizeof(id)) == 0;
    if (legacyConfig) WhLog("host: HAL has no PCI handler, using configuration mechanism 1\n");
    /* Masking interrupts keeps the CF8/CFC pair whole on one processor only;
     * beside a HAL that handles PCI on a multiprocessor system, another
     * processor may be inside the HAL's own access, so the host leaves PCI
     * to the HAL there, without touching the ports even to probe them
     * (buses and functions it does not show stay unseen). */
    if (*processorCount != 1) {
        /* With no PCI handler either, PCI is not scanned at all (below). */
        WhLog("host: %u processors: configuration mechanism 1 not used\n", (ULONG)*processorCount);
        mech1Works = FALSE;
    } else {
        /* Mechanism 1 is used past the HAL only where it reads bus 0 device 0
         * as the HAL does (or, with no PCI handler at all, reads a device). */
        raw = mech1(0x80000000UL, 0, 4, 0, FALSE);
        mech1Works = legacyConfig ? (raw & 0xffff) != 0xffff && (raw & 0xffff) != 0 : raw == id;
    }
    WhPciWalkInit(&pciWalk);
    WhPciWalkAddBus(&pciWalk, 0);
    KeInitializeSpinLock(&publicationLock);
}

/* A bridge's bus numbers, read through the walked route its own bus takes,
 * so that this read never asks whether a bus is forwarded. */
static WH_U32 bridgeRead(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset)
{
    ULONG value = 0xffffffffUL;
    (void)context;
    if (configRead(bus, slot, function, &value, offset, 4) < 4) value = 0xffffffffUL;
    return value;
}

/* How the host reaches a bus (design record 0037, section 3.6): the HAL,
 * configuration mechanism 1, or nothing (the HAL is asked and answers
 * nothing). The HAL returns nothing for a bus it has no handler for: on
 * NT 3.1's PC HAL every bus, elsewhere a bus behind a bridge it did not
 * count at boot, which the walk reached, or one a walked bridge forwards
 * now, numbered after the walk. */
static ULONG route(ULONG bus, ULONG slot, ULONG function)
{
    BOOLEAN isWalked, forwarded = FALSE, hal = FALSE;
    probeConfig();
    if (bus > 255) return WH_ROUTE_NONE;
    isWalked = walked(bus);
    if (!isWalked) forwarded = (BOOLEAN)WhPubBusForwarded(bridges, bridgeCount, bridgeRead, NULL, bus);
    else if (!legacyConfig) {
        if (!busAccess[bus]) {
            ULONG id = 0;
            busAccess[bus] = HalGetBusData(PCIConfiguration, bus, 0, &id, sizeof(id)) ? 1 : 2;
            if (bus && busAccess[bus] == 2 && mech1Works)
                WhLog("host: PCI bus %u has no HAL handler, using configuration mechanism 1\n", bus);
        }
        hal = busAccess[bus] == 1;
    }
    return WhPciRoute(bus, isWalked, forwarded, hal, isHidden(bus, slot, function), legacyConfig, mech1Works);
}

static ULONG configRead(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    if (offset >= 256) return 0;
    if (length > 256 - offset) length = 256 - offset;
    if (route(bus, slot, function) != WH_ROUTE_MECH1) {
        WH_BUS_DATA_OFFSET read = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalGetBusDataByOffset");
        if (read) return read(PCIConfiguration, bus, slotNumber(slot, function), buffer, offset, length);
        {
            UCHAR all[256];
            ULONG got = HalGetBusData(PCIConfiguration, bus, slotNumber(slot, function), all, offset + length);
            if (got <= offset) return 0;
            WhCopy(buffer, all + offset, got - offset);
            return got - offset;
        }
    }
    return mech1Config(locationOf(bus, slot, function), buffer, offset, length, FALSE);
}

static ULONG configWrite(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    if (offset >= 256) return 0;
    if (length > 256 - offset) length = 256 - offset;
    if (route(bus, slot, function) != WH_ROUTE_MECH1) {
        WH_BUS_DATA_OFFSET write = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalSetBusDataByOffset");
        return write ? write(PCIConfiguration, bus, slotNumber(slot, function), buffer, offset, length) : 0;
    }
    return mech1Config(locationOf(bus, slot, function), buffer, offset, length, TRUE);
}

ULONG WhPciRead(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length)
{
    return pdoConfig(pdo, buffer, offset, length, FALSE);
}

ULONG WhPciWrite(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length)
{
    ULONG n = pdoConfig(pdo, buffer, offset, length, TRUE);
    WhPciRead(pdo, pdo->Config, 0, 256);
    return n;
}

/* ------------------------------------------------------------- helpers */

WH_PDO *WhPdoFromDevice(PDEVICE_OBJECT device)
{
    WH_PDO *pdo;
    if (!device || device->DriverObject != WhBusDriver || !device->DeviceExtension) return NULL;
    pdo = device->DeviceExtension;
    return pdo->Tag == WH_TAG_PDO ? pdo : NULL;
}

/* The PDO at the bottom of the stack that contains device. */
PDEVICE_OBJECT WhBottomDevice(PDEVICE_OBJECT device)
{
    WH_NODE *n = WhNodeFromDevice(device);
    PDEVICE_OBJECT pdo = n ? n->Pdo : device;
    WhNodeRelease(n);
    return pdo;
}

/* A request the host waits for. The nonpaged wait block holds the target
 * reference and request storage until the sender and the completion
 * routine have both released it. The last release frees a host-allocated
 * IRP, and what a completed PnP request returned in pool that the sender
 * did not take (a dispatch that completed the request and then raised). A
 * forwarded caller-owned IRP remains the caller's responsibility. If
 * wait-block allocation fails, the host returns
 * STATUS_INSUFFICIENT_RESOURCES before calling the lower driver. */
typedef struct {
    KEVENT Event;
    WORK_QUEUE_ITEM Work;              /* a last release above APC_LEVEL with pool to free */
    volatile long Refs;                /* the sender and the completion */
    volatile BOOLEAN Completed;
    volatile BOOLEAN Claimed;          /* the sender took what the request returned */
    BOOLEAN OwnIrp;                    /* host-made: the last release frees it */
    UCHAR Minor;                       /* a host-made PnP request's minor, else WH_SYNC_NOT_PNP */
    PDEVICE_OBJECT Target;             /* referenced until the last release */
    PIRP Irp;
    volatile NTSTATUS Status;          /* published by the completion before it signals */
    volatile ULONG_PTR Information;
} WH_SYNC_IRP;

#define WH_SYNC_NOT_PNP 0xff
#define WH_SYNC_ALIGN(bytes) (((bytes) + 15) & ~(ULONG)15)
/* Request storage after the block, aligned for any argument. */
#define WH_SYNC_STORAGE(sync) ((PUCHAR)(sync) + WH_SYNC_ALIGN(sizeof(WH_SYNC_IRP)))

static ULONG listBytes(PCM_RESOURCE_LIST list);

/* A completed PnP request's result in pool that the sender did not take. */
static BOOLEAN syncUnclaimedPool(WH_SYNC_IRP *sync)
{
    if (!sync->Completed || sync->Claimed || !NT_SUCCESS(sync->Status) || !sync->Information) return FALSE;
    switch (sync->Minor) {
    case IRP_MN_QUERY_ID:
    case IRP_MN_QUERY_DEVICE_TEXT:
    case IRP_MN_QUERY_BUS_INFORMATION:
    case IRP_MN_QUERY_DEVICE_RELATIONS:
    case IRP_MN_QUERY_RESOURCES:
    case IRP_MN_QUERY_RESOURCE_REQUIREMENTS:
        return TRUE;
    }
    return FALSE;
}

static void syncFree(WH_SYNC_IRP *sync)
{
    if (syncUnclaimedPool(sync)) {
        if (sync->Minor == IRP_MN_QUERY_DEVICE_RELATIONS) {
            PDEVICE_RELATIONS relations = (PDEVICE_RELATIONS)sync->Information;
            ULONG i;
            for (i = 0; i < relations->Count; ++i) ObDereferenceObject(relations->Objects[i]);
        }
        ExFreePool((PVOID)sync->Information);
    }
    if (sync->OwnIrp) IoFreeIrp(sync->Irp);
    ObDereferenceObject(sync->Target);
    WhFree(sync);
}

static VOID NTAPI syncFreeWork(PVOID context)
{
    syncFree(context);
}

/* Up to DISPATCH_LEVEL. A returned buffer may be paged pool: above
 * APC_LEVEL a work item frees it and the block. */
static void syncRelease(WH_SYNC_IRP *sync)
{
    if (WhInterlockedAdd(&sync->Refs, -1)) return;
    if (syncUnclaimedPool(sync) && KeGetCurrentIrql() > APC_LEVEL) {
        ExInitializeWorkItem(&sync->Work, syncFreeWork, sync);
        ExQueueWorkItem(&sync->Work, DelayedWorkQueue);
        return;
    }
    syncFree(sync);
}

static NTSTATUS NTAPI syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_SYNC_IRP *sync = context;
    (void)device;
    sync->Status = irp->IoStatus.Status;
    sync->Information = irp->IoStatus.Information;
    sync->Completed = TRUE;
    KeSetEvent(&sync->Event, IO_NO_INCREMENT, FALSE);
    syncRelease(sync);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The block for irp to target, with extra bytes of request storage: the
 * IRP is the block's from here on if ownIrp. NULL without memory. */
static WH_SYNC_IRP *syncBlock(PDEVICE_OBJECT target, PIRP irp, BOOLEAN ownIrp, UCHAR minor, ULONG extra)
{
    ULONG bytes = WH_SYNC_ALIGN(sizeof(WH_SYNC_IRP)) + extra;
    WH_SYNC_IRP *sync = WhAlloc(NonPagedPool, bytes);
    if (!sync) return NULL;
    WhZero(sync, bytes);
    if (!NT_SUCCESS(ObReferenceObjectByPointer(target, 0, NULL, KernelMode))) {
        WhFree(sync);
        return NULL;
    }
    KeInitializeEvent(&sync->Event, NotificationEvent, FALSE);
    sync->Target = target;
    sync->Irp = irp;
    sync->OwnIrp = ownIrp;
    sync->Minor = minor;
    sync->Refs = 2;
    return sync;
}

/* The sender's side; it consumes its reference to the block. The results
 * (claim's copy back, the status and the information) are taken only if
 * the request completed before the sender left. Otherwise they stay with
 * the block for the last release. */
static NTSTATUS callSync(WH_SYNC_IRP *sync, WH_SYNC_CLAIM claim, PVOID context,
    ULONG_PTR *information, BOOLEAN *completed, BOOLEAN *pending)
{
    PDEVICE_OBJECT device = sync->Target;
    PIRP irp = sync->Irp;
    WH_DRIVER *owner = WhHoldDriverIrp(device);
    BOOLEAN waited = FALSE, returned = FALSE, done = FALSE;
    NTSTATUS status = STATUS_UNSUCCESSFUL;
    IoSetCompletionRoutine(irp, syncDone, sync, TRUE, TRUE, TRUE);
    {
        BOOLEAN marked = WhHostOutsideBegin();
        __try {
            if (IoGetNextIrpStackLocation(irp)->MajorFunction == IRP_MJ_POWER)
                status = WhPoCallDriver(device, irp);
            else
                status = IoCallDriver(device, irp);
            waited = (BOOLEAN)(status == STATUS_PENDING);
            if (waited) KeWaitForSingleObject(&sync->Event, Executive, KernelMode, FALSE, NULL);
            returned = TRUE;
        } __finally {
            WhHostOutsideEnd(marked);
            done = sync->Completed;
            WhDropDriverIrp(owner, (BOOLEAN)(!returned || waited || !done));
            if (returned && done) {
                status = sync->Status;
                if (claim) claim(WH_SYNC_STORAGE(sync), context);
                if (information) {
                    *information = sync->Information;
                    sync->Claimed = TRUE;
                }
            }
            syncRelease(sync);
        }
    }
    if (pending) *pending = waited;
    if (completed) *completed = done;
    return status;
}

NTSTATUS WhCallSyncSent(PDEVICE_OBJECT device, PIRP irp, BOOLEAN *sent)
{
    WH_SYNC_IRP *sync = syncBlock(device, irp, FALSE, WH_SYNC_NOT_PNP, 0);
    *sent = (BOOLEAN)(sync != NULL);
    if (!sync) return STATUS_INSUFFICIENT_RESOURCES;
    return callSync(sync, NULL, NULL, NULL, NULL, NULL);
}

NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp)
{
    BOOLEAN sent;
    return WhCallSyncSent(device, irp, &sent);
}

NTSTATUS WhCallOwned(PDEVICE_OBJECT device, PIRP irp, ULONG extra, WH_SYNC_FILL fill,
    WH_SYNC_CLAIM claim, PVOID context)
{
    WH_SYNC_IRP *sync = syncBlock(device, irp, TRUE, WH_SYNC_NOT_PNP, extra);
    if (!sync) {
        IoFreeIrp(irp);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (fill) fill(WH_SYNC_STORAGE(sync), IoGetNextIrpStackLocation(irp), context);
    return callSync(sync, claim, context, NULL, NULL, NULL);
}

static PDEVICE_OBJECT top(PDEVICE_OBJECT d) { while (d->AttachedDevice) d = d->AttachedDevice; return d; }

static void capabilitiesBack(PVOID storage, PVOID caller)
{
    WhCopy(caller, storage, sizeof(DEVICE_CAPABILITIES));
}

/* The lower stack gets the block's copy of what it may read or write
 * after the sender left: a capabilities query's structure, which may be
 * on the caller's stack, and START_DEVICE's two resource lists, which PCI
 * publication can replace and free. */
static NTSTATUS sendPnp(PDEVICE_OBJECT device, UCHAR minor, PVOID arg1, PVOID arg2,
    ULONG_PTR *information, BOOLEAN *completed, BOOLEAN *pending)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp;
    PIO_STACK_LOCATION s;
    WH_SYNC_IRP *sync;
    PUCHAR storage;
    ULONG first = 0, second = 0;
    if (minor == IRP_MN_QUERY_CAPABILITIES && arg1) first = sizeof(DEVICE_CAPABILITIES);
    if (minor == IRP_MN_START_DEVICE) {
        if (arg1) first = listBytes(arg1);
        if (arg2) second = listBytes(arg2);
    }
    irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    sync = syncBlock(t, irp, TRUE, minor, WH_SYNC_ALIGN(first) + second);
    if (!sync) {
        IoFreeIrp(irp);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    storage = WH_SYNC_STORAGE(sync);
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_PNP;
    s->MinorFunction = minor;
    s->Parameters.Others.Argument1 = arg1;
    s->Parameters.Others.Argument2 = arg2;
    if (first) {
        WhCopy(storage, arg1, first);
        s->Parameters.Others.Argument1 = storage;
    }
    if (second) {
        WhCopy(storage + WH_SYNC_ALIGN(first), arg2, second);
        s->Parameters.Others.Argument2 = storage + WH_SYNC_ALIGN(first);
    }
    return callSync(sync, minor == IRP_MN_QUERY_CAPABILITIES && first ? capabilitiesBack : NULL, arg1,
                    information, completed, pending);
}

NTSTATUS WhSendPnp(PDEVICE_OBJECT device, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information)
{
    return sendPnp(device, minor, arg1, arg2, information, NULL, NULL);
}

NTSTATUS WhSendRemove(PDEVICE_OBJECT device, BOOLEAN *completed, BOOLEAN *pending)
{
    *completed = *pending = FALSE;
    return sendPnp(device, IRP_MN_REMOVE_DEVICE, NULL, NULL, NULL, completed, pending);
}

NTSTATUS WhSendPower(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE_TYPE type, POWER_STATE state)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    WH_SYNC_IRP *sync;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_POWER;
    s->MinorFunction = minor;
    s->Parameters.Power.Type = type;
    s->Parameters.Power.State = state;
    s->Parameters.Power.ShutdownType = PowerActionNone;
    sync = syncBlock(t, irp, TRUE, WH_SYNC_NOT_PNP, 0);
    if (!sync) {
        IoFreeIrp(irp);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return callSync(sync, NULL, NULL, NULL, NULL, NULL);
}

/* For PnP and shutdown power requests with a bounded wait, the request is
 * sent from a work item, so that a driver that blocks in its dispatch
 * routine holds up that work item and not the waiter, and the waiter waits
 * for its completion at most the given time, from before the request is
 * sent. A request given up on is left to finish on its own: the IRP and the
 * context are freed by the last of the three parties (the waiter, the work
 * item, the completion) to be done with them. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    KEVENT Event;
    PDEVICE_OBJECT Target;
    WH_DRIVER *Owner;
    PIRP Irp;
    volatile LONG Parties;
} WH_TIMED;

static void timedRelease(WH_TIMED *t)
{
    if (WhInterlockedAdd(&t->Parties, -1) == 0) {
        IoFreeIrp(t->Irp);
        ObDereferenceObject(t->Target);
        /* A completion on another processor can still return into the driver. */
        WhDropDriverIrp(t->Owner, TRUE);
        WhFree(t);
    }
}

static NTSTATUS NTAPI timedDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_TIMED *t = context;
    (void)device; (void)irp;
    KeSetEvent(&t->Event, IO_NO_INCREMENT, FALSE);
    timedRelease(t);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID NTAPI timedSend(PVOID context)
{
    WH_TIMED *t = context;
    if (IoGetNextIrpStackLocation(t->Irp)->MajorFunction == IRP_MJ_POWER)
        WhPoCallDriver(t->Target, t->Irp);
    else
        IoCallDriver(t->Target, t->Irp);
    timedRelease(t);
}

static NTSTATUS sendTimed(PDEVICE_OBJECT target, PIRP irp, ULONG seconds, ULONG_PTR *information)
{
    WH_TIMED *timed = WhAlloc(NonPagedPool, sizeof(*timed));
    LARGE_INTEGER wait;
    NTSTATUS status = STATUS_TIMEOUT;
    if (!timed) { IoFreeIrp(irp); return STATUS_INSUFFICIENT_RESOURCES; }
    KeInitializeEvent(&timed->Event, NotificationEvent, FALSE);
    /* The target is referenced until the last party is done: a removal
     * after the waiter gives up must not delete it before the work item
     * calls it. */
    ObReferenceObjectByPointer(target, 0, NULL, KernelMode);
    timed->Target = target;
    timed->Owner = WhHoldDriverIrp(target);
    timed->Irp = irp;
    timed->Parties = 3;
    IoSetCompletionRoutine(irp, timedDone, timed, TRUE, TRUE, TRUE);
    ExInitializeWorkItem(&timed->Item, timedSend, timed);
    ExQueueWorkItem(&timed->Item, CriticalWorkQueue);
    wait.QuadPart = -WK_S64C(10) * 1000 * 1000 * (LONGLONG)seconds;
    if (WhWaitForSingleObject(&timed->Event, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) {
        status = irp->IoStatus.Status;
        if (information) *information = irp->IoStatus.Information;
    }
    timedRelease(timed);
    return status;
}

NTSTATUS WhSendPnpTimed(PDEVICE_OBJECT device, UCHAR minor, PVOID arg1, PVOID arg2, ULONG_PTR *information, ULONG seconds)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_PNP;
    s->MinorFunction = minor;
    s->Parameters.Others.Argument1 = arg1;
    s->Parameters.Others.Argument2 = arg2;
    return sendTimed(t, irp, seconds, information);
}

NTSTATUS WhSendPowerTimed(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state, POWER_ACTION action, ULONG seconds)
{
    PDEVICE_OBJECT t = WhIoGetAttachedDeviceReference(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    if (!irp) { ObDereferenceObject(t); return status; }
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    s = IoGetNextIrpStackLocation(irp);
    irp->IoStatus.Information = 0;
    s->MajorFunction = IRP_MJ_POWER;
    s->MinorFunction = IRP_MN_SET_POWER;
    s->Parameters.Power.Type = type;
    s->Parameters.Power.State = state;
    s->Parameters.Power.ShutdownType = action;
    status = sendTimed(t, irp, seconds, NULL);
    ObDereferenceObject(t);
    return status;
}

static PWCHAR dupMulti(PCWSTR multi)
{
    SIZE_T n = 0;
    PWCHAR copy;
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    copy = ExAllocatePool(PagedPool, (n + 1) * sizeof(WCHAR));
    if (copy) { WhCopy(copy, multi, n * sizeof(WCHAR)); copy[n] = 0; }
    return copy;
}

static PCM_RESOURCE_LIST copyList(PCM_RESOURCE_LIST list, ULONG bytes)
{
    PCM_RESOURCE_LIST c;
    if (!list) return NULL;
    c = ExAllocatePool(PagedPool, bytes);
    if (c) WhCopy(c, list, bytes);
    return c;
}

/* --------------------------------------------------------- PDO dispatch */

static VOID NTAPI interfaceReference(PVOID context) { (void)context; }
static VOID NTAPI interfaceDereference(PVOID context) { (void)context; }

static ULONG NTAPI busGetData(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    return space == PCI_WHICHSPACE_CONFIG ? WhPciRead(context, buffer, offset, length) : 0;
}

static ULONG NTAPI busSetData(PVOID context, ULONG space, PVOID buffer, ULONG offset, ULONG length)
{
    return space == PCI_WHICHSPACE_CONFIG ? WhPciWrite(context, buffer, offset, length) : 0;
}

static BOOLEAN NTAPI busTranslate(PVOID context, PHYSICAL_ADDRESS address, ULONG length, PULONG space, PPHYSICAL_ADDRESS out)
{
    WH_PDO *pdo = context;
    (void)length;
    return HalTranslateBusAddress(pdo->Interface, pdo->Bus, address, space, out);
}

static PDMA_ADAPTER NTAPI busGetDma(PVOID context, PDEVICE_DESCRIPTION description, PULONG count)
{
    return WhGetDmaAdapter(((WH_PDO *)context)->Self, description, count);
}

static NTSTATUS pdoQueryId(WH_PDO *pdo, BUS_QUERY_ID_TYPE type, ULONG_PTR *out)
{
    PWCHAR text = NULL;
    switch (type) {
    case BusQueryDeviceID: {
        PCWSTR id = pdo->HardwareIds;
        SIZE_T n = WhWcsLen(id) + 1;
        if (pdo->UsbFunction) { id += n; n = WhWcsLen(id) + 1; }
        text = ExAllocatePool(PagedPool, n * sizeof(WCHAR));
        if (text) WhWcsCopy(text, id, n);
        break;
    }
    case BusQueryHardwareIDs: text = dupMulti(pdo->HardwareIds); break;
    case BusQueryCompatibleIDs: text = dupMulti(pdo->CompatibleIds); break;
    case BusQueryInstanceID: {
        SIZE_T n = WhWcsLen(pdo->InstanceId) + 1;
        text = ExAllocatePool(PagedPool, n * sizeof(WCHAR));
        if (text) WhWcsCopy(text, pdo->InstanceId, n);
        break;
    }
    default: return STATUS_NOT_SUPPORTED;
    }
    if (!text) return STATUS_INSUFFICIENT_RESOURCES;
    *out = (ULONG_PTR)text;
    return STATUS_SUCCESS;
}

static NTSTATUS pdoPnp(WH_PDO *pdo, PIRP irp, PIO_STACK_LOCATION s)
{
    NTSTATUS status = irp->IoStatus.Status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        USHORT command;
        if (WhPdoIsUsb(pdo)) {
            WhPnpSetStarted(pdo, TRUE);
            status = STATUS_SUCCESS;
            break;
        }
        WhPciRead(pdo, &command, 4, 2);
        /* I/O, memory and bus master; a published function, whose I/O BARs
         * nothing placed, memory and bus master alone (record 0037). */
        command |= pdo->Pub.Published ? 6 : 7;
        WhPciWrite(pdo, &command, 4, 2);
        WhPnpSetStarted(pdo, TRUE);
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_STOP_DEVICE: case IRP_MN_CANCEL_STOP_DEVICE: case IRP_MN_QUERY_REMOVE_DEVICE:
    case IRP_MN_CANCEL_REMOVE_DEVICE:
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_SURPRISE_REMOVAL:
        if (pdo->UsbFunction) WhUsbCompositeOnline(pdo, FALSE);
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_STOP_DEVICE: case IRP_MN_REMOVE_DEVICE:
        if (pdo->UsbFunction) WhUsbCompositeOnline(pdo, FALSE);
        WhPnpSetStarted(pdo, FALSE);
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_CAPABILITIES: {
        PDEVICE_CAPABILITIES c = s->Parameters.DeviceCapabilities.Capabilities;
        ULONG i;
        if (!c || c->Version < 1 || c->Size < sizeof(*c)) { status = STATUS_UNSUCCESSFUL; break; }
        c->DeviceD1 = c->DeviceD2 = FALSE;
        c->LockSupported = c->EjectSupported = c->Removable = c->DockDevice = FALSE;
        c->UniqueID = FALSE;
        c->SilentInstall = TRUE;
        c->RawDeviceOK = FALSE;
        c->SurpriseRemovalOK = FALSE;
        c->Address = (pdo->Slot << 16) | pdo->Function;
        c->UINumber = pdo->Slot;
        if (pdo->UsbId) {                              /* a USB device: removable, its WINUSB id */
            c->Removable = c->SurpriseRemovalOK = TRUE;
            c->Address = c->UINumber = pdo->UsbId;
        } else if (pdo->UsbFunction) {
            c->Removable = c->SurpriseRemovalOK = TRUE;
            c->Address = c->UINumber = pdo->Function;
        }
        for (i = 0; i < POWER_SYSTEM_MAXIMUM; ++i) c->DeviceState[i] = PowerDeviceD3;
        c->DeviceState[PowerSystemWorking] = PowerDeviceD0;
        c->SystemWake = PowerSystemUnspecified;
        c->DeviceWake = PowerDeviceUnspecified;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_ID:
        status = pdoQueryId(pdo, s->Parameters.QueryId.IdType, &irp->IoStatus.Information);
        if (status == STATUS_NOT_SUPPORTED) status = irp->IoStatus.Status;
        break;
    case IRP_MN_QUERY_DEVICE_TEXT: {
        static const WCHAR text[] = L"PCI device", usbText[] = L"USB device";
        PWCHAR copy = ExAllocatePool(PagedPool, sizeof(text));
        if (!copy) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
        WhCopy(copy, WhPdoIsUsb(pdo) ? usbText : text, sizeof(text));
        irp->IoStatus.Information = (ULONG_PTR)copy;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_QUERY_INTERFACE:
        if (pdo->UsbId) return WhUsbQueryInterface(pdo, s, status);
        if (IsEqualGUID(s->Parameters.QueryInterface.InterfaceType, &busInterfaceStandard) &&
            s->Parameters.QueryInterface.Size >= sizeof(BUS_INTERFACE_STANDARD)) {
            PBUS_INTERFACE_STANDARD b = (PBUS_INTERFACE_STANDARD)s->Parameters.QueryInterface.Interface;
            b->Size = sizeof(*b);
            b->Version = 1;
            b->Context = pdo;
            b->InterfaceReference = interfaceReference;
            b->InterfaceDereference = interfaceDereference;
            b->TranslateBusAddress = busTranslate;
            b->GetDmaAdapter = busGetDma;
            b->SetBusData = busSetData;
            b->GetBusData = busGetData;
            status = STATUS_SUCCESS;
        }
        break;
    case IRP_MN_QUERY_RESOURCES:
        irp->IoStatus.Information = pdo->Raw ? (ULONG_PTR)copyList(pdo->Raw, pdo->ResourceBytes) : 0;
        status = STATUS_SUCCESS;
        break;
    case IRP_MN_QUERY_DEVICE_RELATIONS:
        if (s->Parameters.QueryDeviceRelations.Type == TargetDeviceRelation) {
            PDEVICE_RELATIONS r = ExAllocatePool(PagedPool, sizeof(*r));
            if (!r) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
            r->Count = 1;
            r->Objects[0] = pdo->Self;
            ObReferenceObjectByPointer(pdo->Self, 0, NULL, KernelMode);
            irp->IoStatus.Information = (ULONG_PTR)r;
            status = STATUS_SUCCESS;
        }
        break;
    case IRP_MN_QUERY_BUS_INFORMATION: {
        PPNP_BUS_INFORMATION b = ExAllocatePool(PagedPool, sizeof(*b));
        if (!b) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
        b->BusTypeGuid = WhPdoIsUsb(pdo) ? busTypeUsb : busTypePci;
        b->LegacyBusType = WhPdoIsUsb(pdo) ? PNPBus : PCIBus;
        b->BusNumber = pdo->Bus;
        irp->IoStatus.Information = (ULONG_PTR)b;
        status = STATUS_SUCCESS;
        break;
    }
    case IRP_MN_READ_CONFIG: case IRP_MN_WRITE_CONFIG: {
        ULONG n = 0;
        if (!WhPdoIsUsb(pdo) && s->Parameters.ReadWriteConfig.WhichSpace == PCI_WHICHSPACE_CONFIG)
            n = s->MinorFunction == IRP_MN_READ_CONFIG ?
                WhPciRead(pdo, s->Parameters.ReadWriteConfig.Buffer, s->Parameters.ReadWriteConfig.Offset, s->Parameters.ReadWriteConfig.Length) :
                WhPciWrite(pdo, s->Parameters.ReadWriteConfig.Buffer, s->Parameters.ReadWriteConfig.Offset, s->Parameters.ReadWriteConfig.Length);
        irp->IoStatus.Information = n;
        status = n ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
        break;
    }
    case IRP_MN_QUERY_PNP_DEVICE_STATE:
        irp->IoStatus.Information = 0;
        status = STATUS_SUCCESS;
        break;
    default:
        break;
    }
    return status;
}

NTSTATUS NTAPI WhPdoDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    WH_PDO *pdo = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status;
    if (device->DeviceType == FILE_DEVICE_CONTROLLER) return WhUsbHcDispatch(irp);
    switch (s->MajorFunction) {
    case IRP_MJ_PNP:
        if (pdo->UsbFunction && s->MinorFunction == IRP_MN_QUERY_INTERFACE)
            return WhUsbCompositeDispatch(pdo, irp);
        status = pdoPnp(pdo, irp, s);
        break;
    case IRP_MJ_POWER:
        if (s->MinorFunction == IRP_MN_SET_POWER || s->MinorFunction == IRP_MN_QUERY_POWER) {
            if (s->MinorFunction == IRP_MN_SET_POWER && s->Parameters.Power.Type == DevicePowerState) {
                pdo->Power = s->Parameters.Power.State.DeviceState;
                if (pdo->Node) pdo->Node->Power = pdo->Power;
            }
            status = STATUS_SUCCESS;
        } else if (s->MinorFunction == IRP_MN_WAIT_WAKE) status = STATUS_NOT_SUPPORTED;
        else status = irp->IoStatus.Status;
        break;
    case IRP_MJ_SYSTEM_CONTROL:
        status = irp->IoStatus.Status;
        break;
    case IRP_MJ_CREATE: case IRP_MJ_CLOSE: case IRP_MJ_CLEANUP:
        status = STATUS_SUCCESS;
        break;
    case IRP_MJ_INTERNAL_DEVICE_CONTROL:
        if (pdo->UsbFunction) return WhUsbCompositeDispatch(pdo, irp);
        if (pdo->UsbId) return WhUsbInternalControl(pdo, irp);     /* URBs: completes the IRP */
        /* A bridge's publication requests (design record 0037); any other
         * request, or any other PDO, as before. */
        status = WhPubRequest(pdo, s);
        break;
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* ------------------------------------------------------------- properties */

static NTSTATUS give(PVOID buffer, ULONG length, PULONG result, const VOID *data, ULONG bytes)
{
    *result = bytes;
    if (length < bytes) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(buffer, data, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS giveText(PVOID buffer, ULONG length, PULONG result, PCWSTR text)
{
    return give(buffer, length, result, text, (ULONG)((WhWcsLen(text) + 1) * sizeof(WCHAR)));
}

/* The class name (Class) and class GUID (ClassGuid) of the INF whose
 * settings the device got, as HOSTCTL install /inf recorded them from its
 * [Version] section with the ID's settings; else, for a multimedia PCI
 * function of the host's, the MEDIA class the host gave before (hpure.h,
 * WhClassSource). One read for both, so that IoGetDeviceProperty and the
 * tree's line (WhTreeText; design record 0034, section 3.2) give the same:
 * name and guid each get WH_CLASS_CHARS characters, empty where there is
 * none. Returns WH_CLASS_HAVE_NAME and WH_CLASS_HAVE_GUID for each that
 * there is, an INF's value of no characters included, as classProperty
 * answered it before. */
static BOOLEAN classValue(HANDLE key, PCWSTR value, PWCHAR text)
{
    ULONG type = 0, bytes = (WH_CLASS_CHARS - 1) * sizeof(WCHAR);
    text[0] = 0;
    if (!key || !NT_SUCCESS(WhQueryValue(key, value, &type, text, &bytes)) || type != REG_SZ || bytes < 2 * sizeof(WCHAR)) {
        text[0] = 0;
        return FALSE;
    }
    text[bytes / sizeof(WCHAR)] = 0;
    return TRUE;
}

ULONG WhNodeClass(WH_NODE *n, PWCHAR name, PWCHAR guid)
{
    ULONG have = 0;
    HANDLE key = NULL;
    BOOLEAN haveName, haveGuid, hostPci = n->HostPdo && !WhPdoIsUsb(n->HostPdo);
    unsigned baseClass = n->HostPdo ? n->HostPdo->Config[0x0b] : 0;
    if (!n->AddRegDriver || !n->AddRegId[0] || !NT_SUCCESS(WhOpenAddReg(n->AddRegDriver, n->AddRegId, NULL, &key))) key = NULL;
    haveName = classValue(key, L"Class", name);
    haveGuid = classValue(key, L"ClassGuid", guid);
    if (key) ZwClose(key);
    switch (WhClassSource(haveName, hostPci, baseClass)) {
    case WH_CLASS_INF: have |= WH_CLASS_HAVE_NAME; break;
    case WH_CLASS_MEDIA: WhWcsCopy(name, L"MEDIA", WH_CLASS_CHARS); have |= WH_CLASS_HAVE_NAME; break;
    default: name[0] = 0; break;
    }
    switch (WhClassSource(haveGuid, hostPci, baseClass)) {
    case WH_CLASS_INF: have |= WH_CLASS_HAVE_GUID; break;
    case WH_CLASS_MEDIA:
        WhWcsCopy(guid, L"{4D36E96C-E325-11CE-BFC1-08002BE10318}", WH_CLASS_CHARS);
        have |= WH_CLASS_HAVE_GUID;
        break;
    default: guid[0] = 0; break;
    }
    return have;
}

static NTSTATUS classProperty(WH_NODE *n, BOOLEAN guid, ULONG length, PVOID buffer, PULONG result)
{
    WCHAR name[WH_CLASS_CHARS], id[WH_CLASS_CHARS];
    ULONG have = WhNodeClass(n, name, id);
    if (!(have & (guid ? WH_CLASS_HAVE_GUID : WH_CLASS_HAVE_NAME))) return STATUS_OBJECT_NAME_NOT_FOUND;
    return giveText(buffer, length, result, guid ? id : name);
}

/* The node's key, NULL while it has none: the first character is read first,
 * since it is written last (WhNodePublishKey). The rest is read after it, by
 * routines of other files, which the compiler cannot start before this read.
 * A bus driver can ask before there is a key, from the queries its child gets
 * or from a thread of its own. */
static PCWSTR publishedKey(WH_NODE *n)
{
    return *(volatile WCHAR *)n->KeyPath ? n->KeyPath : NULL;
}

/* The driver key name is the key deviceKeyOf opens (record 0189). Both answer
 * STATUS_INVALID_DEVICE_REQUEST while the node has no key. */
static NTSTATUS driverKeyName(WH_NODE *n, ULONG length, PVOID buffer, PULONG result)
{
    PCWSTR name = publishedKey(n);
    if (!name) return STATUS_INVALID_DEVICE_REQUEST;
    return giveText(buffer, length, result, name);
}

/* The properties of a hosted driver's child PDO, from what the host asked
 * of it when it reported it (QUERY_ID, QUERY_DEVICE_TEXT,
 * QUERY_CAPABILITIES, QUERY_BUS_INFORMATION) and from its node. What the
 * child did not answer, and what only an installed INF gives on Windows
 * (class, manufacturer), is not found. */
static NTSTATUS childProperty(WH_NODE *n, DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID buffer, PULONG result)
{
    ULONG value;
    switch (property) {
    case DevicePropertyDeviceDescription: case DevicePropertyFriendlyName:
        return n->Description[0] ? giveText(buffer, length, result, n->Description) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyHardwareID:
        return n->HardwareIds[0] ? give(buffer, length, result, n->HardwareIds, multiBytes(n->HardwareIds)) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyCompatibleIDs:
        return n->CompatibleIds[0] ? give(buffer, length, result, n->CompatibleIds, multiBytes(n->CompatibleIds)) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyDriverKeyName: return driverKeyName(n, length, buffer, result);
    case DevicePropertyClassName: return classProperty(n, FALSE, length, buffer, result);
    case DevicePropertyClassGuid: return classProperty(n, TRUE, length, buffer, result);
    case DevicePropertyLocationInformation:
        return n->Location[0] ? giveText(buffer, length, result, n->Location) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyPhysicalDeviceObjectName:
        return n->Name[0] ? giveText(buffer, length, result, n->Name) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyBusTypeGuid:
        return n->HaveBusInfo ? give(buffer, length, result, &n->BusType, sizeof(GUID)) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyLegacyBusType:
        return n->HaveBusInfo ? give(buffer, length, result, &n->LegacyBus, 4) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyBusNumber:
        return n->HaveBusInfo ? give(buffer, length, result, &n->BusNumber, 4) : STATUS_OBJECT_NAME_NOT_FOUND;
    case DevicePropertyEnumeratorName: {
        WCHAR e[32];
        ULONG i;
        for (i = 0; i < 31 && n->DeviceId[i] && n->DeviceId[i] != L'\\'; ++i) e[i] = n->DeviceId[i];
        e[i] = 0;
        return i ? giveText(buffer, length, result, e) : STATUS_OBJECT_NAME_NOT_FOUND;
    }
    case DevicePropertyAddress:
        if (!n->HaveCaps || n->Caps.Address == (ULONG)-1) return STATUS_OBJECT_NAME_NOT_FOUND;
        return give(buffer, length, result, &n->Caps.Address, 4);
    case DevicePropertyUINumber:
        if (!n->HaveCaps || n->Caps.UINumber == (ULONG)-1) return STATUS_OBJECT_NAME_NOT_FOUND;
        return give(buffer, length, result, &n->Caps.UINumber, 4);
    case DevicePropertyInstallState: value = n->Function ? 0 : 2; return give(buffer, length, result, &value, 4);
    case DevicePropertyRemovalPolicy:
        value = n->HaveCaps && (n->Caps.Removable || n->Caps.SurpriseRemovalOK) ? 3 : 1;
        return give(buffer, length, result, &value, 4);
    default: return STATUS_OBJECT_NAME_NOT_FOUND;
    }
}

static NTSTATUS propertyOf(WH_NODE *n, DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID buffer, PULONG result);

NTSTATUS NTAPI WhIoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
                                     ULONG length, PVOID buffer, PULONG result)
{
    WH_NODE *n = WhNodeFromDevice(device);
    NTSTATUS status;
    *result = 0;
    if (!n) return STATUS_INVALID_DEVICE_REQUEST;
    status = propertyOf(n, property, length, buffer, result);
    WhNodeRelease(n);
    return status;
}

static NTSTATUS propertyOf(WH_NODE *n, DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID buffer, PULONG result)
{
    WH_PDO *pdo = n->HostPdo;
    ULONG value;
    if (!pdo || pdo->UsbFunction) return childProperty(n, property, length, buffer, result);
    switch (property) {
    case DevicePropertyDeviceDescription: case DevicePropertyFriendlyName:
        return giveText(buffer, length, result, L"PCI device on the RDC WinWDM host");
    case DevicePropertyHardwareID: return give(buffer, length, result, pdo->HardwareIds, multiBytes(pdo->HardwareIds));
    case DevicePropertyCompatibleIDs: return give(buffer, length, result, pdo->CompatibleIds, multiBytes(pdo->CompatibleIds));
    case DevicePropertyBootConfiguration: return give(buffer, length, result, pdo->Raw, pdo->ResourceBytes);
    case DevicePropertyBootConfigurationTranslated: return give(buffer, length, result, pdo->Translated, pdo->ResourceBytes);
    case DevicePropertyClassName: return classProperty(n, FALSE, length, buffer, result);
    case DevicePropertyClassGuid: return classProperty(n, TRUE, length, buffer, result);
    case DevicePropertyDriverKeyName: return driverKeyName(n, length, buffer, result);
    case DevicePropertyManufacturer: return giveText(buffer, length, result, L"PCI");
    case DevicePropertyLocationInformation: return giveText(buffer, length, result, pdo->Location);
    case DevicePropertyPhysicalDeviceObjectName: return giveText(buffer, length, result, pdo->Name);
    case DevicePropertyBusTypeGuid: return give(buffer, length, result, &busTypePci, sizeof(GUID));
    case DevicePropertyLegacyBusType: value = PCIBus; return give(buffer, length, result, &value, 4);
    case DevicePropertyBusNumber: return give(buffer, length, result, &pdo->Bus, 4);
    case DevicePropertyEnumeratorName: return giveText(buffer, length, result, L"PCI");
    case DevicePropertyAddress: value = (pdo->Slot << 16) | pdo->Function; return give(buffer, length, result, &value, 4);
    case DevicePropertyUINumber: return give(buffer, length, result, &pdo->Slot, 4);
    case DevicePropertyInstallState: value = 0; return give(buffer, length, result, &value, 4);
    case DevicePropertyRemovalPolicy: value = 1; return give(buffer, length, result, &value, 4);
    default: return STATUS_INVALID_PARAMETER_2;
    }
}

/* BusQueryDeviceID plus BusQueryInstanceID is the device instance ID. */
NTSTATUS WhDeviceInstanceProperty(PDEVICE_OBJECT device, ULONG size, PVOID data, PULONG bytes)
{
    WH_NODE *n = WhNodeFromDevice(device);
    WCHAR text[128 + 1 + 64];
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (n && n->DeviceId[0] && n->InstanceId[0]) {
        WhWcsCopy(text, n->DeviceId, sizeof(text) / sizeof(text[0]));
        WhWcsAppend(text, L"\\", sizeof(text) / sizeof(text[0]));
        WhWcsAppend(text, n->InstanceId, sizeof(text) / sizeof(text[0]));
        status = giveText(data, size, bytes, text);
    }
    WhNodeRelease(n);
    return status;
}

/* ------------------------------------------------------- registry keys */

/* Devices\<key> under the host's service key (hpnp_pdo.c and hbus.c). */
static NTSTATUS deviceKeyOf(WH_NODE *n, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key);

NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    WH_NODE *n = WhNodeFromDevice(device);
    NTSTATUS status;
    *key = NULL;
    if (!n) return STATUS_INVALID_DEVICE_REQUEST;
    status = deviceKeyOf(n, hardware, access, key);
    WhNodeRelease(n);
    return status;
}

static NTSTATUS deviceKeyOf(WH_NODE *n, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    HANDLE root, devices, instance;
    NTSTATUS status;
    if (!publishedKey(n)) return STATUS_INVALID_DEVICE_REQUEST;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&devices, root, L"Devices", TRUE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKeyAccess(&instance, devices, n->KeyPath, TRUE, hardware ? KEY_ALL_ACCESS : access);
    ZwClose(devices);
    if (!NT_SUCCESS(status)) return status;
    if (!hardware) { *key = instance; return status; }
    status = WhOpenKeyAccess(key, instance, L"Device Parameters", TRUE, access);
    ZwClose(instance);
    return status;
}

/* Record 0119: query the saved hosted instance root without creating it. */
NTSTATUS NTAPI WhQueryDeviceInstanceNameProperty(PDEVICE_OBJECT pdo,
    DEVICE_REGISTRY_PROPERTY property, ULONG length, PVOID data, PULONG result)
{
    WH_NODE *node;
    HANDLE root, devices, instance;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    ULONG type;
    if (property != DevicePropertyFriendlyName && property != DevicePropertyDeviceDescription)
        return STATUS_INVALID_PARAMETER;
    *result = 0;
    node = WhNodeFromDevice(pdo);
    if (!node) return status;
    if (!publishedKey(node)) goto done;
    status = WhOpenKeyAccess(&root, NULL, WhHostRegistryPath.Buffer, FALSE, KEY_QUERY_VALUE);
    if (!NT_SUCCESS(status)) goto done;
    status = WhOpenKeyAccess(&devices, root, L"Devices", FALSE, KEY_QUERY_VALUE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) goto done;
    status = WhOpenKeyAccess(&instance, devices, node->KeyPath, FALSE, KEY_QUERY_VALUE);
    ZwClose(devices);
    if (!NT_SUCCESS(status)) goto done;

    *result = length;
    status = WhQueryValue(instance, property == DevicePropertyFriendlyName ? L"FriendlyName" : L"DeviceDesc",
        &type, data, result);
    if (NT_SUCCESS(status) && type != REG_SZ) status = STATUS_OBJECT_NAME_NOT_FOUND;
    ZwClose(instance);
done:
    WhNodeRelease(node);
    return status;
}

NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
    return WhOpenDeviceKey(device, (BOOLEAN)((type & PLUGPLAY_REGKEY_DEVICE) != 0), access, key);
}

/* ------------------------------------------------------ device interfaces */

void WhGuidText(PWCHAR out, const GUID *g, SIZE_T capacity)
{
    int i;
    out[0] = 0;
    WhWcsAppend(out, L"{", capacity);
    WhWcsAppendHex(out, g->Data1, 8, capacity); WhWcsAppend(out, L"-", capacity);
    WhWcsAppendHex(out, g->Data2, 4, capacity); WhWcsAppend(out, L"-", capacity);
    WhWcsAppendHex(out, g->Data3, 4, capacity); WhWcsAppend(out, L"-", capacity);
    for (i = 0; i < 8; ++i) {
        WhWcsAppendHex(out, g->Data4[i], 2, capacity);
        if (i == 1) WhWcsAppend(out, L"-", capacity);
    }
    WhWcsAppend(out, L"}", capacity);
}

static NTSTATUS interfaceAddReg(WH_NODE *n, PCWSTR reference, HANDLE entry, BOOLEAN level600);

#define WH_INTERFACE_KEY_INFO (sizeof(KEY_BASIC_INFORMATION) + 256 * sizeof(WCHAR))
#define WH_ADDREG_CHILD_DEPTH 5
#define WH_COPY_BUFFER_MAX 65536UL

static NTSTATUS growCopyBuffer(PUCHAR *buffer, PULONG size, ULONG required,
    ULONG extra, NTSTATUS tooLong)
{
    PUCHAR grown;
    if (required > WH_COPY_BUFFER_MAX - extra) return tooLong;
    if (required + extra <= *size) return STATUS_BUFFER_OVERFLOW;
    grown = WhAlloc(PagedPool, required + extra);
    if (!grown) return STATUS_INSUFFICIENT_RESOURCES;
    WhFree(*buffer);
    *buffer = grown;
    *size = required + extra;
    return STATUS_SUCCESS;
}

/* Reserve a WCHAR for the terminator used by WhOpenKey. */
static NTSTATUS enumerateCopyKey(HANDLE key, ULONG index, PUCHAR *buffer, PULONG size)
{
    ULONG got;
    NTSTATUS status;
    do {
        status = ZwEnumerateKey(key, index, KeyBasicInformation, *buffer,
            *size - sizeof(WCHAR), &got);
        if (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) return status;
        status = growCopyBuffer(buffer, size, got, sizeof(WCHAR), STATUS_NAME_TOO_LONG);
    } while (NT_SUCCESS(status));
    return status;
}

/* Share the buffer across the walk, including any growth for long names.
 * A deleted child shifts the next child into its index. */
static void deleteInterfaceChildren(HANDLE entry, PUCHAR *buffer, PULONG size, ULONG depth, ULONG limit)
{
    ULONG index = 0;
    HANDLE child;
    NTSTATUS status;
    if (depth == limit) return;
    while (NT_SUCCESS(enumerateCopyKey(entry, index, buffer, size))) {
        KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)*buffer;
        info->Name[info->NameLength / sizeof(WCHAR)] = 0;
        status = WhOpenKey(&child, entry, info->Name, FALSE);
        if (NT_SUCCESS(status)) {
            deleteInterfaceChildren(child, buffer, size, depth + 1, limit);
            status = ZwDeleteKey(child);
            ZwClose(child);
        }
        if (!NT_SUCCESS(status)) ++index;
    }
}

static void deleteInterfaceTreeChildren(HANDLE entry, ULONG limit)
{
    ULONG size = WH_INTERFACE_KEY_INFO;
    PUCHAR buffer = WhAlloc(PagedPool, size);
    if (!buffer) return;
    deleteInterfaceChildren(entry, &buffer, &size, 0, limit);
    WhFree(buffer);
}

/* A previous boot may have copied names longer than the legacy AddReg
 * copy could hold, even if this boot starts with 6.00 disabled. */
void WhDeleteInterfaceChildren(HANDLE entry)
{
    deleteInterfaceTreeChildren(entry, ~0UL);
}

static void rollbackInterface(HANDLE entry, ULONG index)
{
    static const PCWSTR values[] = { L"CategoryGuid", L"Target", L"Category", L"Path" };
    UNICODE_STRING name;
    NTSTATUS status, cleanup = STATUS_SUCCESS;
    ULONG i;

    deleteInterfaceTreeChildren(entry, WH_ADDREG_CHILD_DEPTH);
    status = ZwDeleteKey(entry);
    if (NT_SUCCESS(status)) return;
    /* Include-nonactive enumeration requires CategoryGuid, and Target or
     * Identity: without CategoryGuid and Target the entry is not listed. */
    for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        NTSTATUS removed;
        RtlInitUnicodeString(&name, values[i]);
        removed = ZwDeleteValueKey(entry, &name);
        if (!NT_SUCCESS(removed) && removed != STATUS_OBJECT_NAME_NOT_FOUND)
            cleanup = removed;
    }
    {
        static volatile LONG logged;
        if (!logged && WhInterlockedAdd(&logged, 1) == 1)
            WhLog("host: interface %u rollback left a registry key (delete %x, value cleanup %x)\n",
                index, status, cleanup);
    }
}

#define WH_INTERFACE_TARGET_LEGACY 160
#define WH_INTERFACE_TARGET_CHARS (sizeof(((WH_NODE *)0)->Name) / sizeof(WCHAR) + 1 + WH600_REFERENCE_MAX)

static ULONG interfaceReadBytes(ULONG legacyBytes)
{
    return Wh600InterfaceReadBytes(WhApproximate600 && WhSystemLevel == WH_LEVEL_600,
        WH_INTERFACE_TARGET_CHARS, legacyBytes);
}

static int WhStrICmpW(PCWSTR a, PCWSTR b)
{
    for (;; ++a, ++b) {
        WCHAR x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y || !x) return x - y;
    }
}

/* The numeric link is opaque to drivers (WDK IoRegisterDeviceInterface).
 * Persist its identity separately from the PDO object name, which can
 * change between enumerations. A USB node without a stable instance ID
 * has an attachment-local key and must not inherit another boot's link. */
typedef struct {
    GUID Category;
    ULONG Transient;
    WCHAR Device[160], DeviceId[128], Reference[WH600_REFERENCE_MAX + 1];
} WH_INTERFACE_ID;

static NTSTATUS readInterfaceId(HANDLE entry, WH_INTERFACE_ID *id)
{
    ULONG bytes = sizeof(*id), type;
    NTSTATUS status = WhQueryValue(entry, L"Identity", &type, id, &bytes);
    if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL ||
        (NT_SUCCESS(status) && (type != REG_BINARY || bytes != sizeof(*id) ||
         id->Transient > 1 || !id->Device[0] || id->Device[159] || id->DeviceId[127] || id->Reference[WH600_REFERENCE_MAX])))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    return status;
}

static NTSTATUS clearInterfaceValue(HANDLE entry, PCWSTR name)
{
    UNICODE_STRING value;
    NTSTATUS status;
    RtlInitUnicodeString(&value, name);
    status = ZwDeleteValueKey(entry, &value);
    return status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS : status;
}

/* <driver>#<device>#<reference> of an enabled wave filter: what names its
 * outputs from one start of the host to the next, whatever its number. A
 * device with no instance ID that lasts has its device ID there, which any
 * other of its kind shares. */
NTSTATUS WhInterfaceLevelName(ULONG number, PWCHAR name, SIZE_T capacity)
{
    WH_INTERFACE_ID *id = WhAlloc(PagedPool, sizeof(*id));
    HANDLE root = NULL, entry = NULL;
    WCHAR key[32], driver[WH_MAX_NAME + 1];
    ULONG enabled = 0, bytes = sizeof(enabled), type = 0;
    NTSTATUS status;
    SIZE_T i;
    if (!id) return STATUS_INSUFFICIENT_RESOURCES;
    WhWcsCopy(key, L"Interfaces\\", 32);
    WhWcsAppendDec(key, number, 32);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (NT_SUCCESS(status)) {
        status = WhOpenKey(&entry, root, key, FALSE);
        ZwClose(root);
    }
    if (NT_SUCCESS(status)) {
        WhZero(driver, sizeof(driver));
        status = WhQueryValue(entry, L"Enabled", &type, &enabled, &bytes);
        if (NT_SUCCESS(status) && (type != REG_DWORD || !enabled)) status = STATUS_OBJECT_NAME_NOT_FOUND;
        if (NT_SUCCESS(status)) status = readInterfaceId(entry, id);
        bytes = sizeof(driver) - sizeof(WCHAR);
        if (NT_SUCCESS(status)) status = WhQueryValue(entry, L"Driver", &type, driver, &bytes);
        ZwClose(entry);
    }
    if (NT_SUCCESS(status) && WhStrICmpW(id->Reference, L"Wave")) status = STATUS_INVALID_PARAMETER;
    if (NT_SUCCESS(status)) {
        PCWSTR device = id->Transient ? id->DeviceId : id->Device;
        if (WhWcsLen(driver) + WhWcsLen(device) + WhWcsLen(id->Reference) + 3 > capacity) status = STATUS_NAME_TOO_LONG;
        else {
            WhWcsCopy(name, driver, capacity);
            WhWcsAppend(name, L"#", capacity);
            WhWcsAppend(name, device, capacity);
            WhWcsAppend(name, L"#", capacity);
            WhWcsAppend(name, id->Reference, capacity);
            for (i = 0; name[i]; ++i) if (name[i] == '\\') name[i] = '#';
        }
    }
    WhFree(id);
    return status;
}

/* A transient instance may have a driver's Device Parameters below it. */
static NTSTATUS deleteInterfaceKey(HANDLE key)
{
    WhDeleteInterfaceChildren(key);
    return ZwDeleteKey(key);
}

static NTSTATUS resetInterfaces(HANDLE list)
{
    ULONG slot, limit = 0;
    NTSTATUS status;
    for (slot = 0;; ++slot) {
        ULONG raw[(sizeof(KEY_BASIC_INFORMATION) + 80) / sizeof(ULONG)];
        KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)raw;
        WCHAR name[40] = L"\\DosDevices\\WDMIF";
        ULONG bytes, index, prefix = (ULONG)WhWcsLen(name);
        HANDLE entry;
        UNICODE_STRING link;
        WH_INTERFACE_ID id;
        status = ZwEnumerateKey(list, slot, KeyBasicInformation, info, sizeof(raw), &bytes);
        if (status == STATUS_NO_MORE_ENTRIES) break;
        if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) continue;
        if (!NT_SUCCESS(status)) return status;
        if (info->NameLength > 10 * sizeof(WCHAR)) continue;
        WhCopy(name + prefix, info->Name, info->NameLength);
        name[prefix + info->NameLength / sizeof(WCHAR)] = 0;
        if (!WhInterfaceNumber(name, WhWcsLen(name), &index)) continue;
        /* A key no registration can have made is left alone, so that it
         * does not keep every later registration of the boot from working. */
        if (index >= ((ULONG)-1 / 2 - 1) / 28) {
            WhLog("host: interface key %u out of range, skipped\n", index);
            continue;
        }
        status = WhOpenKey(&entry, list, name + prefix, FALSE);
        if (!NT_SUCCESS(status)) return status;
        RtlInitUnicodeString(&link, name);
        IoDeleteSymbolicLink(&link);
        status = clearInterfaceValue(entry, L"Target");
        if (NT_SUCCESS(status)) status = clearInterfaceValue(entry, L"Enabled");
        if (NT_SUCCESS(status)) {
            status = readInterfaceId(entry, &id);
            if (status == STATUS_OBJECT_NAME_NOT_FOUND) status = STATUS_SUCCESS;
            else if (NT_SUCCESS(status) && id.Transient) {
                status = deleteInterfaceKey(entry);
                if (NT_SUCCESS(status)) {
                    /* Enumeration positions shifted when the key was removed. */
                    ZwClose(entry);
                    --slot;
                    continue;
                }
                WhLog("host: stale transient interface %u cleanup -> %x\n", index, status);
                status = STATUS_SUCCESS;
            }
        }
        ZwClose(entry);
        if (!NT_SUCCESS(status)) return status;
        if (index >= limit) limit = index + 1;
    }
    interfaceCount = limit;
    return STATUS_SUCCESS;
}

void WhInitInterfaces(HANDLE root)
{
    HANDLE list;
    NTSTATUS status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) {
        WhLog("host: interface reset -> %x\n", status);
        return;
    }
    if (!interfacesInitialized) {
        status = WhOpenKey(&list, root, L"Interfaces", FALSE);
        if (NT_SUCCESS(status)) {
            status = resetInterfaces(list);
            ZwClose(list);
        }
        interfacesInitialized = NT_SUCCESS(status) || status == STATUS_OBJECT_NAME_NOT_FOUND;
    }
    WhInterfaceLockRelease();
    if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND)
        WhLog("host: interface reset -> %x\n", status);
}

static BOOLEAN sameInterfaceText(PCWSTR a, PCWSTR b)
{
    UNICODE_STRING left, right;
    RtlInitUnicodeString(&left, a);
    RtlInitUnicodeString(&right, b);
    return RtlEqualUnicodeString(&left, &right, TRUE);
}

static NTSTATUS findInterface(HANDLE list, const WH_INTERFACE_ID *id, WH_INTERFACE_ID *old, PULONG index, PHANDLE entry)
{
    for (*index = 0; *index < interfaceCount; ++*index) {
        WCHAR key[12] = L"";
        NTSTATUS status;
        WhWcsAppendDec(key, *index, 12);
        status = WhOpenKey(entry, list, key, FALSE);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) continue;
        if (!NT_SUCCESS(status)) return status;
        status = readInterfaceId(*entry, old);
        if (NT_SUCCESS(status) && old->Transient == id->Transient &&
            RtlCompareMemory(&old->Category, &id->Category, sizeof(GUID)) == sizeof(GUID) &&
            sameInterfaceText(old->Device, id->Device) && sameInterfaceText(old->DeviceId, id->DeviceId) &&
            sameInterfaceText(old->Reference, id->Reference)) return STATUS_OBJECT_NAME_EXISTS;
        ZwClose(*entry);
        if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND) return status;
    }
    *entry = NULL;
    return STATUS_SUCCESS;
}

static NTSTATUS readInterfaceTarget(HANDLE entry, PWCHAR target, ULONG capacity)
{
    ULONG bytes = capacity, type;
    NTSTATUS status = WhQueryValue(entry, L"Target", &type, target, &bytes);
    if (NT_SUCCESS(status) &&
        (type != REG_SZ || !bytes || (bytes & 1) || target[bytes / 2 - 1]))
        return STATUS_DATA_ERROR;
    return status;
}

/* What registration compares and writes, in pool: over 3 KB, which the
 * 8 KB kernel stack of NT 3.x has not got beside the registry's own use. */
typedef struct {
    WH_INTERFACE_ID Id, Old;
    WCHAR Target[WH_INTERFACE_TARGET_CHARS], Previous[WH_INTERFACE_TARGET_CHARS];
} WH_REGISTER_WORK;

static NTSTATUS registerInterfaceOf(WH_REGISTER_WORK *work, WH_NODE *n, CONST GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link)
{
    WCHAR name[40], guid[40], path[40], key[12] = L"";
    WH_INTERFACE_ID *id = &work->Id;
    PWCHAR target = work->Target;
    HANDLE root, list, entry = NULL;
    UNICODE_STRING t, out;
    ULONG index, zero = 0, previousEnabled = 0, referenceChars = 0, targetChars = WH_INTERFACE_TARGET_LEGACY;
    BOOLEAN level600 = (BOOLEAN)(WhApproximate600 && WhSystemLevel == WH_LEVEL_600);
    NTSTATUS status;
    BOOLEAN exists, bind = TRUE;
    WhZero(id, sizeof(*id));
    WhZero(&out, sizeof(out));
    /* A link needs a name to point at: a PDO with none cannot have one. */
    if (!n->Name[0] || !publishedKey(n)) {
        WhLog("host: node %u has no name for an interface\n", n->Number);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    if (level600) targetChars = WH_INTERFACE_TARGET_CHARS;
    if (reference && reference->Length) {
        referenceChars = reference->Length / sizeof(WCHAR);
        if (level600) {
            if (reference->Length % sizeof(WCHAR) || reference->Length > reference->MaximumLength)
                return STATUS_INVALID_PARAMETER;
            if (referenceChars > WH600_REFERENCE_MAX) return STATUS_NAME_TOO_LONG;
            if (!Wh600ReferenceValid(reference->Buffer, referenceChars)) return STATUS_INVALID_PARAMETER;
        } else if ((reference->Length & 1) || reference->Length > reference->MaximumLength ||
                   !Wh600ReferenceValid(reference->Buffer, referenceChars))
            return STATUS_INVALID_DEVICE_REQUEST;
        WhCopy(id->Reference, reference->Buffer, reference->Length);
    }
    id->Category = *category;
    id->Transient = n->AttachmentKey;
    WhWcsCopy(id->Device, id->Transient ? n->Name : n->KeyPath, 160);
    WhWcsCopy(id->DeviceId, n->DeviceId, 128);
    WhWcsCopy(target, n->Name, targetChars);
    if (referenceChars) {
        WhWcsAppend(target, L"\\", targetChars);
        t.Buffer = target;
        t.Length = (USHORT)(WhWcsLen(target) * sizeof(WCHAR));
        t.MaximumLength = (USHORT)((targetChars - 1) * sizeof(WCHAR));
        status = RtlAppendUnicodeStringToString(&t, reference);
        if (!NT_SUCCESS(status)) return status;
        target[t.Length / sizeof(WCHAR)] = 0;
    }
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&list, root, L"Interfaces", TRUE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    if (!interfacesInitialized) {
        status = resetInterfaces(list);
        if (!NT_SUCCESS(status)) goto done;
        interfacesInitialized = TRUE;
    }
    status = findInterface(list, id, &work->Old, &index, &entry);
    if (!NT_SUCCESS(status)) { entry = NULL; goto done; }
    exists = status == STATUS_OBJECT_NAME_EXISTS;
    if (!exists && index >= ((ULONG)-1 / 2 - 1) / 28) {
        status = STATUS_INTEGER_OVERFLOW;
        goto done;
    }
    WhWcsCopy(name, L"\\DosDevices\\WDMIF", 40);
    WhWcsAppendDec(name, index, 40);
    RtlInitUnicodeString(&out, name);
    out.Buffer = ExAllocatePool(PagedPool, out.MaximumLength);
    if (!out.Buffer) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    WhCopy(out.Buffer, name, out.MaximumLength);
    if (exists) {
        status = readInterfaceTarget(entry, work->Previous, sizeof(work->Previous));
        if (NT_SUCCESS(status)) {
            ULONG bytes = sizeof(previousEnabled);
            bind = !sameInterfaceText(work->Previous, target);
            if (bind) {
                status = WhQueryValue(entry, L"Enabled", NULL, &previousEnabled, &bytes);
                if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND) goto done;
            }
        } else if (status != STATUS_OBJECT_NAME_NOT_FOUND) goto done;
        if (level600) {
            /* The entry may come from a boot with the 6.00 answer off,
             * whose registration with no reference wrote no Reference: the
             * property reader needs it, the empty string too. */
            status = WhSetValue(entry, L"Reference", REG_SZ, id->Reference,
                (ULONG)(WhWcsLen(id->Reference) + 1) * sizeof(WCHAR));
            if (NT_SUCCESS(status))
                status = WhSetValue(entry, L"PropertyInstance", REG_SZ, n->KeyPath,
                    (ULONG)(WhWcsLen(n->KeyPath) + 1) * sizeof(WCHAR));
            if (!NT_SUCCESS(status)) goto done;
        }
    } else {
        WhWcsAppendDec(key, index, 12);
        status = WhOpenKey(&entry, list, key, TRUE);
        if (!NT_SUCCESS(status)) { entry = NULL; goto done; }
        WhGuidText(guid, category, 40);
        WhWcsCopy(path, L"\\\\.\\WDMIF", 40);
        WhWcsAppendDec(path, index, 40);
        status = WhSetValue(entry, L"Category", REG_SZ, guid, (ULONG)(WhWcsLen(guid) + 1) * 2);
        /* Under 6.00 CategoryGuid and Target are published last, below. */
        if (NT_SUCCESS(status) && !level600)
            status = WhSetValue(entry, L"CategoryGuid", REG_BINARY, category, sizeof(GUID));
        if (NT_SUCCESS(status)) status = WhSetValue(entry, L"Path", REG_SZ, path, (ULONG)(WhWcsLen(path) + 1) * 2);
        if (NT_SUCCESS(status) && n->Function)
            status = WhSetValue(entry, L"Driver", REG_SZ, n->Function->Service, (ULONG)(WhWcsLen(n->Function->Service) + 1) * 2);
        if (NT_SUCCESS(status) && (id->Reference[0] || level600))
            status = WhSetValue(entry, L"Reference", REG_SZ, id->Reference, (ULONG)(WhWcsLen(id->Reference) + 1) * 2);
        if (NT_SUCCESS(status) && level600)
            status = WhSetValue(entry, L"PropertyInstance", REG_SZ, n->KeyPath,
                (ULONG)(WhWcsLen(n->KeyPath) + 1) * sizeof(WCHAR));
        if (NT_SUCCESS(status)) {
            if (level600) status = interfaceAddReg(n, id->Reference, entry, TRUE);
            else if (id->Reference[0]) interfaceAddReg(n, id->Reference, entry, FALSE);
        }
        if (NT_SUCCESS(status) && level600)
            status = WhSetValue(entry, L"CategoryGuid", REG_BINARY, category, sizeof(GUID));
        if (!NT_SUCCESS(status)) goto rollback;
    }
    if (bind) {
        status = WhSetValue(entry, L"Enabled", REG_DWORD, &zero, sizeof(zero));
        if (!NT_SUCCESS(status)) goto rollback;
        status = WhSetValue(entry, L"Target", REG_SZ, target, (ULONG)(WhWcsLen(target) + 1) * 2);
        if (!NT_SUCCESS(status)) {
            if (exists && previousEnabled)
                WhSetValue(entry, L"Enabled", REG_DWORD, &previousEnabled, sizeof(previousEnabled));
            goto rollback;
        }
        if (exists) {
            /* Notification lookup takes a spin lock, so use the stack name. */
            RtlInitUnicodeString(&t, name);
            IoDeleteSymbolicLink(&t);
            /* With the link gone: a pin asked for since is the new device's. */
            WhAudioRetire(index);
            if (previousEnabled && WkNoticeRemoval(&t)) WhNoticesPending();
        }
    }
    if (!exists) {
        /* An index becomes visible only after the whole entry is valid. */
        status = WhSetValue(entry, L"Identity", REG_BINARY, id, sizeof(*id));
        if (!NT_SUCCESS(status)) goto rollback;
        interfaceCount = index + 1;
    }
    {
        UNICODE_STRING l;
        RtlInitUnicodeString(&l, name);
        RtlInitUnicodeString(&t, target);
        WhLog("host: interface %G %wZ -> %wZ\n", category, &l, &t);
    }
    *link = out;
    out.Buffer = NULL;
    status = exists ? STATUS_OBJECT_NAME_EXISTS : STATUS_SUCCESS;
    goto done;

rollback:
    if (!exists) {
        WhLog("host: interface %u registration failed (%x)\n", index, status);
        rollbackInterface(entry, index);
    }
done:
    WhFree(out.Buffer);
    if (entry) ZwClose(entry);
    ZwClose(list);
    return status;
}

typedef struct {
    WH_NODE *Node;
    CONST GUID *Category;
    PUNICODE_STRING Reference, Link;
} WH_REGISTER_REQUEST;

static NTSTATUS registerAction(PVOID context)
{
    WH_REGISTER_REQUEST *r = context;
    WH_REGISTER_WORK *work = WhAlloc(PagedPool, sizeof(*work));
    NTSTATUS status;
    if (!work) return STATUS_INSUFFICIENT_RESOURCES;
    __try {
        status = registerInterfaceOf(work, r->Node, r->Category, r->Reference, r->Link);
    } __finally {
        WhFree(work);
    }
    return status;
}

NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT device, CONST GUID *category,
                                           PUNICODE_STRING reference, PUNICODE_STRING link)
{
    WH_NODE *n;
    WH_REGISTER_REQUEST request;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    if (!link) return status;
    WhZero(link, sizeof(*link));
    if (!device || !category) return status;
    n = WhNodeFromDevice(device);
    if (!n || n->Pdo != device) {
        WhNodeRelease(n);
        return status;
    }
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) {
        WhNodeRelease(n);
        return status;
    }
    request.Node = n;
    request.Category = category;
    request.Reference = reference;
    request.Link = link;
    /* The lock stays this thread's; the action takes none of the host's. */
    __try {     /* a raise on the driver's own pointers leaves no lock held */
        status = !n->Gone && !n->RemoveComplete ? WhRunWithStack(registerAction, &request, WH_INTERFACE_STACK) :
            STATUS_INVALID_DEVICE_REQUEST;
    } __finally {
        WhInterfaceLockRelease();
        WhNodeRelease(n);
    }
    return status;
}

static NTSTATUS setInterfaceState(PWCHAR target, PUNICODE_STRING link, BOOLEAN enable)
{
    WCHAR key[12], own[40];
    HANDLE root, list, entry;
    ULONG index, type, flag = enable, before = 0, beforeBytes = 4, n;
    /* The whole target registration can write, its terminator included. */
    ULONG bytes = interfaceReadBytes(WH_INTERFACE_TARGET_LEGACY * sizeof(WCHAR));
    UNICODE_STRING t, name;
    GUID category;
    BOOLEAN told = FALSE;
    struct _WK_NOTICE *notice = NULL;
    NTSTATUS status;
    if (!link || !WhInterfaceNumber(link->Buffer, link->Length / 2, &index)) return STATUS_INVALID_PARAMETER;
    /* The link as registered, and on the stack: the caller's may be paged. */
    WhWcsCopy(own, L"\\DosDevices\\WDMIF", 40);
    WhWcsAppendDec(own, index, 40);
    RtlInitUnicodeString(&name, own);
    key[0] = 0;
    WhWcsAppendDec(key, index, 12);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&list, root, L"Interfaces", FALSE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&entry, list, key, FALSE);
    ZwClose(list);
    if (!NT_SUCCESS(status)) return status;
    status = readInterfaceTarget(entry, target, bytes);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&t, target);
        status = WhQueryValue(entry, L"Enabled", &type, &before, &beforeBytes);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) status = STATUS_SUCCESS;    /* never enabled */
        else if (NT_SUCCESS(status) && (type != REG_DWORD || beforeBytes != 4))   /* a REG_DWORD */
            status = STATUS_DATA_ERROR;
        /* WDK IoSetDeviceInterfaceState: redundant requests leave the link
         * and notification state alone. NAME_EXISTS is an NT success code. */
        if (NT_SUCCESS(status) && !before == !enable) {
            ZwClose(entry);
            return enable ? STATUS_OBJECT_NAME_EXISTS : STATUS_OBJECT_NAME_NOT_FOUND;
        }
        n = sizeof(category);
        if (NT_SUCCESS(status)) status = WhQueryValue(entry, L"CategoryGuid", &type, &category, &n);
        if (NT_SUCCESS(status) && n != sizeof(category)) status = STATUS_OBJECT_NAME_NOT_FOUND;
    }
    /* What can fail goes before what is told. */
    if (NT_SUCCESS(status) && enable && !before && (notice = WkNoticePrepare(&category, &name)) == NULL)
        status = STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status)) {
        IoDeleteSymbolicLink(&name);
        status = enable ? IoCreateSymbolicLink(&name, &t) : STATUS_SUCCESS;
        if (NT_SUCCESS(status) && enable) status = WhSetValue(entry, L"Enabled", REG_DWORD, &flag, 4);
        else if (NT_SUCCESS(status)) {
            /* A REG_DWORD that is there (before) is written over in place: no
             * hive grows, so no thread is asked for that could be missing. */
            UNICODE_STRING value;
            RtlInitUnicodeString(&value, L"Enabled");
            status = ZwSetValueKey(entry, &value, 0, REG_DWORD, &flag, 4);
        }
        if (!NT_SUCCESS(status)) {
            /* As it was before. */
            IoDeleteSymbolicLink(&name);
            if (before) IoCreateSymbolicLink(&name, &t);
        }
        WhLog("host: interface %wZ %s (%x)\n", &name, enable ? "enabled" : "disabled", status);
    }
    if (NT_SUCCESS(status) && !before != !enable) {
        if (enable) {
            PVOID owner;
            BOOLEAN started = WhNodeStarted(target, &owner);
            /* Told later: the caller's device may be in the middle of its
             * start. */
            told = WkNoticeArrival(notice, owner, started);
            notice = NULL;
        } else {
            WhAudioRetire(index);
            told = WkNoticeRemoval(&name);
        }
    }
    WkNoticeDiscard(notice);
    if (told) WhNoticesPending();
    ZwClose(entry);
    return status;
}

static NTSTATUS enableAction(PVOID context)
{
    PWCHAR target = WhAlloc(PagedPool, (WH_INTERFACE_TARGET_CHARS + 1) * sizeof(WCHAR));
    NTSTATUS status;
    if (!target) return STATUS_INSUFFICIENT_RESOURCES;
    __try {
        status = setInterfaceState(target, context, TRUE);
    } __finally {
        WhFree(target);
    }
    return status;
}

/* A disable needs no more stack than this, and no thread or buffer that
 * could be missing. The registry reads under it allocate as they did. */
static NTSTATUS disableInterface(PUNICODE_STRING link)
{
    WCHAR target[WH_INTERFACE_TARGET_CHARS + 1];
    return setInterfaceState(target, link, FALSE);
}

NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    NTSTATUS status;
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) return status;
    __try {
        status = enable ? WhRunWithStack(enableAction, link, WH_INTERFACE_STACK) : disableInterface(link);
    } __finally {
        WhInterfaceLockRelease();
    }
    return status;
}

/* Reads one Interfaces entry: category, target, enabled. A persistent
 * registration the boot reset unbound (its Target cleared, since device
 * names change between boots) is still read, inactive, with no target:
 * IoGetDeviceInterfaces lists it under DEVICE_INTERFACE_INCLUDE_NONACTIVE
 * (WDK) until its driver registers it again. *bound tells the two apart;
 * where WANTKEY is given, *MINE tells whether an unbound entry's identity
 * names that device: its key path and its device ID, both of which the
 * registration kept (a PCI location's key path alone may since name
 * another device), to match a PDO filter. */
static BOOLEAN interfaceEntry(HANDLE list, ULONG index, GUID *category, PWCHAR target, ULONG *enabled,
                              BOOLEAN *bound, WH_INTERFACE_ID *id, PCWSTR wantKey, PCWSTR wantId, BOOLEAN *mine)
{
    WCHAR key[12] = L"";
    HANDLE entry;
    ULONG type, n = sizeof(GUID), t = interfaceReadBytes(WH_INTERFACE_TARGET_LEGACY * sizeof(WCHAR));
    NTSTATUS status;
    BOOLEAN ok;
    WhWcsAppendDec(key, index, 12);
    *bound = FALSE;
    *enabled = 0;
    if (mine) *mine = FALSE;
    if (!NT_SUCCESS(WhOpenKey(&entry, list, key, FALSE))) return FALSE;
    ok = NT_SUCCESS(WhQueryValue(entry, L"CategoryGuid", &type, category, &n)) && n == sizeof(GUID);
    if (ok) {
        status = readInterfaceTarget(entry, target, t);
        *bound = NT_SUCCESS(status);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
            /* Identity is written last: a half-made entry has none. */
            ok = id && NT_SUCCESS(readInterfaceId(entry, id)) && !id->Transient;
            if (ok && wantKey && mine)
                *mine = (BOOLEAN)(wantKey[0] && sameInterfaceText(id->Device, wantKey) &&
                                  sameInterfaceText(id->DeviceId, wantId));
            target[0] = 0;
        } else ok = *bound;
    }
    if (ok && *bound) {
        n = 4;
        WhQueryValue(entry, L"Enabled", &type, enabled, &n);
    }
    ZwClose(entry);
    return ok;
}

static HANDLE openInterfaceList(void)
{
    HANDLE root, list = NULL;
    if (!NT_SUCCESS(WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE))) return NULL;
    if (!NT_SUCCESS(WhOpenKey(&list, root, L"Interfaces", FALSE))) list = NULL;
    ZwClose(root);
    return list;
}

/* Once the PDO leaves the tree its attachment-local keys have no owner.
 * Keep the boot's high-water index so a stale link cannot open a new PDO. */
void WhRetireTransientInterfaces(WH_NODE *node)
{
    HANDLE list;
    ULONG i;
    if (!node->AttachmentKey) return;
    if (!NT_SUCCESS(WhInterfaceLockAcquire())) {
        WhLog("host: transient interfaces of node %u not retired\n", node->Number);
        return;
    }
    list = openInterfaceList();
    if (list) {
        for (i = 0; i < interfaceCount; ++i) {
            WCHAR key[12] = L"", name[40] = L"\\DosDevices\\WDMIF";
            WH_INTERFACE_ID id;
            HANDLE entry;
            NTSTATUS status;
            WhWcsAppendDec(key, i, 12);
            if (!NT_SUCCESS(WhOpenKey(&entry, list, key, FALSE))) continue;
            if (NT_SUCCESS(readInterfaceId(entry, &id)) && id.Transient &&
                sameInterfaceText(id.Device, node->Name)) {
                UNICODE_STRING link;
                WhWcsAppendDec(name, i, 40);
                RtlInitUnicodeString(&link, name);
                IoDeleteSymbolicLink(&link);
                WhAudioRetire(i);
                if (WkNoticeRemoval(&link)) WhNoticesPending();
                status = clearInterfaceValue(entry, L"Target");
                if (NT_SUCCESS(status)) status = deleteInterfaceKey(entry);
                if (!NT_SUCCESS(status)) WhLog("host: transient interface %u cleanup -> %x\n", i, status);
            }
            ZwClose(entry);
        }
        ZwClose(list);
    }
    WhInterfaceLockRelease();
}

/* A PortCls adapter's links name its PDO, with a filter reference suffix. */
void WhDisableDeviceInterfaces(PCWSTR nodeName)
{
    ULONG i, chars = (ULONG)WhWcsLen(nodeName);
    HANDLE list;
    if (!chars || !NT_SUCCESS(WhInterfaceLockAcquire())) return;
    list = openInterfaceList();
    if (list) {
        for (i = 0; i < interfaceCount; ++i) {
            GUID category;
            ULONG enabled;
            BOOLEAN bound;
            WCHAR target[WH_INTERFACE_TARGET_CHARS + 1], path[40];
            UNICODE_STRING link;
            if (!interfaceEntry(list, i, &category, target, &enabled, &bound, NULL, NULL, NULL, NULL) || !bound || !enabled ||
                RtlCompareMemory(target, nodeName, chars * sizeof(WCHAR)) != chars * sizeof(WCHAR) ||
                (target[chars] && target[chars] != L'\\')) continue;
            WhWcsCopy(path, L"\\DosDevices\\WDMIF", 40);
            WhWcsAppendDec(path, i, 40);
            RtlInitUnicodeString(&link, path);
            /* In place: a disable asks for no thread. */
            setInterfaceState(target, &link, FALSE);
        }
        ZwClose(list);
    }
    WhInterfaceLockRelease();
}

static BOOLEAN guidSame(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

/* IoGetDeviceInterfaces: the \DosDevices\WDMIF<n> links of a category; with
 * started, without those whose arrival waits for their device's start. */
NTSTATUS WhListInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, BOOLEAN started, PWSTR *out)
{
    HANDLE list = openInterfaceList();
    WH_NODE *node = device ? WhNodeFromDevice(device) : NULL;
    WCHAR nodeName[48], nodeKey[160], nodeId[128];
    PWSTR result;
    WH_INTERFACE_ID *id = NULL;
    ULONG used = 0, index, all = interfaceCount, capacity;
    WCHAR target[WH_INTERFACE_TARGET_CHARS + 1];
    *out = NULL;
    nodeName[0] = nodeKey[0] = nodeId[0] = 0;
    if (device && !node) { if (list) ZwClose(list); return STATUS_INVALID_DEVICE_REQUEST; }
    if (node) {
        WhWcsCopy(nodeName, node->Name, 48);
        if (publishedKey(node)) WhWcsCopy(nodeKey, node->KeyPath, 160);
        WhWcsCopy(nodeId, node->DeviceId, 128);
        WhNodeRelease(node);
    }
    /* A link is its prefix, 17 characters, a number of at most 10 and its end;
     * interfaces registered from here on are not looked at. */
    capacity = all * 28 + 1;
    result = ExAllocatePool(PagedPool, capacity * 2);
    if (!result) { if (list) ZwClose(list); return STATUS_INSUFFICIENT_RESOURCES; }
    if (list && all && (flags & 1 /* DEVICE_INTERFACE_INCLUDE_NONACTIVE */)) {
        id = WhAlloc(PagedPool, sizeof(*id));
        if (!id) {
            WhFree(result);
            ZwClose(list);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    for (index = 0; list && index < all; ++index) {
        GUID g;
        ULONG enabled, n;
        BOOLEAN bound, mine;
        WCHAR link[40];
        if (!interfaceEntry(list, index, &g, target, &enabled, &bound, id, device ? nodeKey : NULL, nodeId, &mine) ||
            !guidSame(&g, category)) continue;
        if (!enabled && !(flags & 1 /* DEVICE_INTERFACE_INCLUDE_NONACTIVE */)) continue;
        if (device && !bound) {
            /* Unbound since the boot reset: the device's by the identity
             * its registration kept, the key path and device ID a PDO keeps
             * across boots (registerInterfaceOf), not by a name that may
             * have changed. */
            if (!mine) continue;
        } else if (device) {
            n = (ULONG)WhWcsLen(nodeName);
            if (!n || RtlCompareMemory(target, nodeName, n * 2) != n * 2 || (target[n] && target[n] != L'\\')) continue;
        }
        WhWcsCopy(link, L"\\DosDevices\\WDMIF", 40);
        WhWcsAppendDec(link, index, 40);
        if (started) {
            UNICODE_STRING name;
            RtlInitUnicodeString(&name, link);
            if (WkNoticeHeld(&name)) continue;
        }
        n = (ULONG)WhWcsLen(link) + 1;
        WhCopy(result + used, link, n * 2);
        used += n;
    }
    result[used] = 0;
    WhFree(id);
    if (list) ZwClose(list);
    *out = result;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WhIoGetDeviceInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, PWSTR *out)
{
    NTSTATUS status;
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) return status;
    status = WhListInterfaces(category, device, flags, FALSE, out);
    WhInterfaceLockRelease();
    return status;
}

static NTSTATUS interfaceIdentityAt(HANDLE list, ULONG index, WH_INTERFACE_ID *id)
{
    WCHAR key[12] = L"";
    HANDLE entry;
    NTSTATUS status;
    WhWcsAppendDec(key, index, 12);
    status = WhOpenKey(&entry, list, key, FALSE);
    if (NT_SUCCESS(status)) {
        status = readInterfaceId(entry, id);
        ZwClose(entry);
    }
    return status;
}

/* WDK IoGetDeviceInterfaceAlias identifies an instance by the originating
 * device and reference, independent of link target and enabled state. */
NTSTATUS NTAPI WhIoGetDeviceInterfaceAlias(PUNICODE_STRING link, const GUID *category, PUNICODE_STRING alias)
{
    HANDLE list;
    WH_INTERFACE_ID wanted, candidate;
    ULONG index, i;
    NTSTATUS status;

    if (!alias || !category || !link || !link->Buffer || (link->Length & 1) ||
        !WhInterfaceNumber(link->Buffer, link->Length / sizeof(WCHAR), &index))
        return STATUS_INVALID_HANDLE;
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) return status;
    status = STATUS_OBJECT_NAME_NOT_FOUND;
    list = openInterfaceList();
    if (list) {
        status = interfaceIdentityAt(list, index, &wanted);
        if (NT_SUCCESS(status)) {
            status = STATUS_OBJECT_NAME_NOT_FOUND;
            if (!guidSame(&wanted.Category, category)) {
                for (i = 0; i < interfaceCount; ++i) {
                    WCHAR name[40] = L"\\DosDevices\\WDMIF";
                    UNICODE_STRING result;
                    if (!NT_SUCCESS(interfaceIdentityAt(list, i, &candidate)) ||
                        !guidSame(&candidate.Category, category) ||
                        candidate.Transient != wanted.Transient ||
                        !sameInterfaceText(candidate.Device, wanted.Device) ||
                        !sameInterfaceText(candidate.DeviceId, wanted.DeviceId) ||
                        !sameInterfaceText(candidate.Reference, wanted.Reference)) continue;
                    WhWcsAppendDec(name, i, 40);
                    RtlInitUnicodeString(&result, name);
                    result.Buffer = ExAllocatePool(PagedPool, result.MaximumLength);
                    if (!result.Buffer) status = STATUS_INSUFFICIENT_RESOURCES;
                    else {
                        WhCopy(result.Buffer, name, result.MaximumLength);
                        *alias = result;
                        status = STATUS_SUCCESS;
                    }
                    break;
                }
            }
        }
        ZwClose(list);
    }
    WhInterfaceLockRelease();
    return status;
}

/* IoOpenDeviceInterfaceRegistryKey: the "Device Parameters" key of the
 * interface's entry, made when it is not there. */
NTSTATUS WhOpenInterfaceKey(PUNICODE_STRING link, PHANDLE key)
{
    HANDLE list;
    WCHAR number[12];
    ULONG index;
    NTSTATUS status;
    if (!key || !link || !WhInterfaceNumber(link->Buffer, link->Length / 2, &index)) return STATUS_INVALID_PARAMETER;
    list = openInterfaceList();
    if (!list) return STATUS_OBJECT_NAME_NOT_FOUND;
    number[0] = 0;
    WhWcsAppendDec(number, index, 12);
    status = WhOpenKey(key, list, number, FALSE);
    ZwClose(list);
    return status;
}

NTSTATUS NTAPI WhIoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    HANDLE entry;
    NTSTATUS status;
    (void)access;
    if (!key) return STATUS_INVALID_PARAMETER;
    status = WhOpenInterfaceKey(link, &entry);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKeyAccess(key, entry, L"Device Parameters", TRUE, access);
    ZwClose(entry);
    return status;
}

/* ------------------------------------------------------------ resources */

static ULONG barCount(UCHAR header) { return (header & 0x7f) == 0 ? 6 : (header & 0x7f) == 1 ? 2 : 0; }

/* Sizes one BAR (two for a 64-bit BAR) with interrupts masked and puts it
 * back as it was. */
static ULONG sizeBar(WH_PDO *pdo, ULONG index, WH_BAR *bar)
{
    ULONG offset = 0x10 + 4 * index, value, sized, high = 0, sizedHigh = 0, ones = 0xffffffffUL, flags, used;
    WhCopy(&value, pdo->Config + offset, 4);
    flags = WkCcSaveDisable();
    configWrite(pdo->Bus, pdo->Slot, pdo->Function, &ones, offset, 4);
    configRead(pdo->Bus, pdo->Slot, pdo->Function, &sized, offset, 4);
    configWrite(pdo->Bus, pdo->Slot, pdo->Function, &value, offset, 4);
    if (!(value & 1) && ((value >> 1) & 3) == 2 && index < 5) {
        WhCopy(&high, pdo->Config + offset + 4, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &ones, offset + 4, 4);
        configRead(pdo->Bus, pdo->Slot, pdo->Function, &sizedHigh, offset + 4, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &high, offset + 4, 4);
    }
    WkCcRestore(flags);
    used = WhBarDecode(value, sized, high, sizedHigh, bar);
    if (sized == value && high == sizedHigh && value != 0xffffffffUL) {
        /* The all-ones write did not reach the register (some HALs refuse
         * writes to a bridge's header): the size is unknown. */
        WhLog("host:   BAR %u of %u:%u.%u did not take the sizing write: left out\n", index, pdo->Bus, pdo->Slot, pdo->Function);
        bar->Kind = WH_BAR_NONE;
    }
    return used ? used : 1;
}

/* Without a HAL that assigns PCI resources (NT 3.1's PC HAL, or a bus the
 * HAL has no handler for): the firmware-assigned BARs. A 64-bit BAR is read
 * whole; one the firmware placed above 4 GB, or longer than a descriptor
 * can carry, cannot be mapped by NT 3.1 - 4.0 and is left out, so that the
 * driver sees a missing resource rather than a wrong one. */
static NTSTATUS legacyResources(WH_PDO *pdo, PCM_RESOURCE_LIST *rawOut)
{
    ULONG bytes = sizeof(CM_RESOURCE_LIST) + 8 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR), i, n = 0;
    PCM_RESOURCE_LIST raw = ExAllocatePool(PagedPool, bytes);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    UCHAR line = pdo->Config[0x3c];
    if (!raw) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(raw, bytes);
    raw->Count = 1;
    raw->List[0].InterfaceType = PCIBus;
    raw->List[0].BusNumber = pdo->Bus;
    raw->List[0].PartialResourceList.Version = 1;
    raw->List[0].PartialResourceList.Revision = 1;
    d = raw->List[0].PartialResourceList.PartialDescriptors;
    for (i = 0; i < barCount(pdo->Config[0x0e]);) {
        WH_BAR bar;
        ULONG value, index = i;
        WhCopy(&value, pdo->Config + 0x10 + 4 * i, 4);
        if (!value) { ++i; continue; }
        i += sizeBar(pdo, index, &bar);
        if (bar.Kind == WH_BAR_NONE) continue;
        if (!WhBarUsable(&bar)) {
            WhLog("host:   BAR %u at %x%08x length %x%08x is beyond what NT can map: left out\n", index,
                  (ULONG)(bar.Base >> 32), (ULONG)bar.Base, (ULONG)(bar.Length >> 32), (ULONG)bar.Length);
            continue;
        }
        if (bar.Kind == WH_BAR_IO) {
            d[n].Type = CmResourceTypePort;
            d[n].Flags = CM_RESOURCE_PORT_IO;
            d[n].u.Port.Start.QuadPart = (LONGLONG)bar.Base;
            d[n].u.Port.Length = (ULONG)bar.Length;
        } else {
            d[n].Type = CmResourceTypeMemory;
            d[n].Flags = CM_RESOURCE_MEMORY_READ_WRITE;
            d[n].u.Memory.Start.QuadPart = (LONGLONG)bar.Base;
            d[n].u.Memory.Length = (ULONG)bar.Length;
        }
        d[n].ShareDisposition = CmResourceShareDeviceExclusive;
        ++n;
    }
    if (line && line < 16 && pdo->Config[0x3d]) {
        d[n].Type = CmResourceTypeInterrupt;
        d[n].ShareDisposition = CmResourceShareShared;
        d[n].Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
        d[n].u.Interrupt.Level = line;
        d[n].u.Interrupt.Vector = line;
        d[n].u.Interrupt.Affinity = 0xffffffff;
        ++n;
    }
    raw->List[0].PartialResourceList.Count = n;
    *rawOut = raw;
    return STATUS_SUCCESS;
}

/* The HALs of NT 3.5 - 4.0 size BARs one register at a time and know no
 * 64-bit BARs: the upper half of one is taken for a BAR of its own (all its
 * bits stick, so it reads as an I/O BAR), given a range and written with
 * it, which moves the real BAR above 4 GB where nothing answers at the
 * address the HAL reported for it. For each 64-bit memory BAR the upper
 * half is set back to zero, where the reported address is, and the range
 * the HAL gave the upper half is taken out of the list. */
/* The descriptor of a raw list whose start is the given 32-bit address. */
static ULONG findRange(PCM_PARTIAL_RESOURCE_LIST list, UCHAR type, ULONG start)
{
    ULONG j;
    for (j = 0; j < list->Count; ++j) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &list->PartialDescriptors[j];
        if (d->Type == type && d->u.Generic.Start.HighPart == 0 && d->u.Generic.Start.LowPart == start) return j;
    }
    return (ULONG)-1;
}

static void dropRange(PCM_PARTIAL_RESOURCE_LIST list, ULONG j)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &list->PartialDescriptors[j];
    WhCopy(d, d + 1, (list->Count - j - 1) * sizeof(*d));
    --list->Count;
}

static void fixHal64(WH_PDO *pdo, PCM_RESOURCE_LIST raw)
{
    ULONG i, count = barCount(pdo->Config[0x0e]);
    UCHAR config[64];
    PCM_PARTIAL_RESOURCE_LIST list = &raw->List[0].PartialResourceList;
    if (!raw->Count) return;
    configRead(pdo->Bus, pdo->Slot, pdo->Function, config, 0, 64);
    for (i = 0; i + 1 < count; ++i) {
        ULONG low, high, zero = 0, sizedLow, sizedHigh, ones = 0xffffffffUL, flags, mine, other = (ULONG)-1;
        WH_BAR bar;
        WhCopy(&low, config + 0x10 + 4 * i, 4);
        WhCopy(&high, config + 0x14 + 4 * i, 4);
        if ((low & 1) || ((low >> 1) & 3) != 2) continue;
        WhLog("host:   64-bit BAR %u: %08x %08x as the HAL left it\n", i, high, low);
        /* The BAR sized whole (both registers), then put back as it was,
         * whatever its upper half holds. */
        flags = WkCcSaveDisable();
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &ones, 0x10 + 4 * i, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &ones, 0x14 + 4 * i, 4);
        configRead(pdo->Bus, pdo->Slot, pdo->Function, &sizedLow, 0x10 + 4 * i, 4);
        configRead(pdo->Bus, pdo->Slot, pdo->Function, &sizedHigh, 0x14 + 4 * i, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &low, 0x10 + 4 * i, 4);
        configWrite(pdo->Bus, pdo->Slot, pdo->Function, &high, 0x14 + 4 * i, 4);
        WkCcRestore(flags);
        WhBarDecode(low, sizedLow, 0, sizedHigh, &bar);
        mine = findRange(list, CmResourceTypeMemory, low & ~15UL);
        if (high != 0xffffffffUL)
            other = findRange(list, (UCHAR)(high & 1 ? CmResourceTypePort : CmResourceTypeMemory), high & ~(high & 1 ? 3UL : 15UL));
        /* The HAL's artefact, and only that, is put right: the range it
         * reported for the lower half is there with the BAR's own length
         * (which fits below 4 GB), and the upper half holds the all ones of
         * its sizing write or the start of a range it gave the upper half as
         * a BAR of its own. Anything else is a BAR the firmware placed above
         * 4 GB: it is left out, as the host does without the HAL. */
        if (bar.Kind == WH_BAR_MEM64 && WhBarUsable(&bar) && mine != (ULONG)-1 &&
            list->PartialDescriptors[mine].u.Memory.Length == (ULONG)bar.Length &&
            (!high || high == 0xffffffffUL || other != (ULONG)-1)) {
            if (other != (ULONG)-1) {
                WhLog("host:   range %x the HAL gave the upper half removed\n", high & ~(high & 1 ? 3UL : 15UL));
                dropRange(list, other);
            }
            if (high) configWrite(pdo->Bus, pdo->Slot, pdo->Function, &zero, 0x14 + 4 * i, 4);
        } else {
            /* Both of the HAL's ranges for it go: the lower half's and any it
             * gave the upper half (taken out last first, so the index of
             * the other stays good). */
            ULONG a = mine, b = other;
            WhLog("host:   64-bit BAR %u is above 4 GB or not what the HAL reported: left out\n", i);
            if (a != (ULONG)-1 && b != (ULONG)-1 && b > a) { ULONG t = a; a = b; b = t; }
            if (a != (ULONG)-1) dropRange(list, a);
            if (b != (ULONG)-1) dropRange(list, b);
        }
        ++i;                                   /* the upper half is not a BAR */
    }
    configRead(pdo->Bus, pdo->Slot, pdo->Function, pdo->Config, 0, 256);
}

static ULONG listBytes(PCM_RESOURCE_LIST list)
{
    ULONG i;
    PCM_FULL_RESOURCE_DESCRIPTOR full = list->List;
    for (i = 0; i < list->Count; ++i) full = WhAfterFull(full);
    return (ULONG)((PUCHAR)full - (PUCHAR)list);
}

/* The raw list copied and translated into two new lists of nonpaged pool,
 * for the route the PDO has (Legacy); both freed on a failure. */
static NTSTATUS translateInto(WH_PDO *pdo, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST *rawOut,
                              PCM_RESOURCE_LIST *cookedOut, PULONG bytesOut)
{
    ULONG bytes = listBytes(raw), i, j;
    PCM_RESOURCE_LIST cooked, rawCopy;
    PCM_FULL_RESOURCE_DESCRIPTOR full;
    INTERFACE_TYPE bus = pdo->Legacy ? Isa : PCIBus;
    ULONG busNumber = pdo->Legacy ? 0 : pdo->Bus;
    rawCopy = ExAllocatePool(NonPagedPool, bytes);
    cooked = ExAllocatePool(NonPagedPool, bytes);
    if (!rawCopy || !cooked) {
        if (rawCopy) ExFreePool(rawCopy);
        if (cooked) ExFreePool(cooked);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    WhCopy(rawCopy, raw, bytes);
    WhCopy(cooked, raw, bytes);
    *rawOut = rawCopy;
    *cookedOut = cooked;
    *bytesOut = bytes;
    full = cooked->List;
    for (i = 0; i < cooked->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = full->PartialResourceList.PartialDescriptors;
        for (j = 0; j < full->PartialResourceList.Count; ++j, ++d) {
            switch (d->Type) {
            case CmResourceTypePort: {
                ULONG space = 1;
                PHYSICAL_ADDRESS out;
                if (HalTranslateBusAddress(bus, busNumber, d->u.Port.Start, &space, &out)) {
                    d->u.Port.Start = out;
                    if (!space) { d->Type = CmResourceTypeMemory; d->Flags = CM_RESOURCE_MEMORY_READ_WRITE; }
                }
                WhLog("host:   port %x length %x\n", d->u.Port.Start.LowPart, d->u.Port.Length);
                break;
            }
            case CmResourceTypeMemory: {
                ULONG space = 0;
                PHYSICAL_ADDRESS out;
                if (HalTranslateBusAddress(bus, busNumber, d->u.Memory.Start, &space, &out)) d->u.Memory.Start = out;
                WhLog("host:   memory %x length %x\n", d->u.Memory.Start.LowPart, d->u.Memory.Length);
                break;
            }
            case CmResourceTypeInterrupt: {
                KIRQL irql;
                KAFFINITY affinity;
                ULONG level = d->u.Interrupt.Level, vector = d->u.Interrupt.Vector;
                d->u.Interrupt.Vector = HalGetInterruptVector(bus, busNumber, level, vector, &irql, &affinity);
                if (!d->u.Interrupt.Vector && bus == PCIBus) {
                    /* NT 4.0's HAL gives no vector for a function behind a
                     * bridge; the line the firmware routed it to (its
                     * interrupt line register) is an ISA IRQ, which the
                     * HAL translates as NT 3.1's path does. */
                    d->u.Interrupt.Vector = HalGetInterruptVector(Isa, 0, level, vector, &irql, &affinity);
                    if (d->u.Interrupt.Vector) WhLog("host:   line %u translated as ISA IRQ %u\n", level, level);
                }
                d->u.Interrupt.Level = irql;
                d->u.Interrupt.Affinity = affinity;
                d->Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
                d->ShareDisposition = CmResourceShareShared;
                WhLog("host:   interrupt line %u -> vector %x irql %u\n", level, d->u.Interrupt.Vector, irql);
                if (!d->u.Interrupt.Vector) {
                    /* The HAL has no vector for the line on that bus: the
                     * driver is given no interrupt rather than vector 0. */
                    PCM_PARTIAL_RESOURCE_DESCRIPTOR r =
                        (PCM_PARTIAL_RESOURCE_DESCRIPTOR)((PUCHAR)rawCopy + ((PUCHAR)d - (PUCHAR)cooked));
                    d->Type = CmResourceTypeNull;
                    r->Type = CmResourceTypeNull;
                    WhLog("host:   no vector for line %u: interrupt left out\n", level);
                }
                break;
            }
            default:
                break;
            }
        }
        full = WhAfterFull(full);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS translate(WH_PDO *pdo, PCM_RESOURCE_LIST raw)
{
    return translateInto(pdo, raw, &pdo->Raw, &pdo->Translated, &pdo->ResourceBytes);
}

static NTSTATUS assignResources(WH_PDO *pdo)
{
    PCM_RESOURCE_LIST raw = NULL;
    NTSTATUS status;
    /* Behind a bridge the firmware's assignment stands: NT 4.0's HAL refuses
     * to assign there, and NT 3.51's assigns an address outside the bridge's
     * window, where nothing answers (both read on QEMU). */
    WH_ASSIGN_SLOT assign = pdo->Legacy || pdo->Bus ? NULL : (WH_ASSIGN_SLOT)WhSystemRoutine("HalAssignSlotResources");
    if (pdo->Bus && !pdo->Legacy) WhLog("host: PCI %u:%u.%u is behind a bridge: firmware BARs\n", pdo->Bus, pdo->Slot, pdo->Function);
    if (assign) {
        status = assign(&WhHostRegistryPath, NULL, WhHostDriver, pdo->Self, PCIBus, pdo->Bus,
                        slotNumber(pdo->Slot, pdo->Function), &raw);
        /* NT 4.0's HAL refuses functions behind a bridge (it assigns no
         * address inside a bridge's window and reports a conflict); the
         * firmware's assignment stands for them. */
        if (!NT_SUCCESS(status)) {
            WhLog("host: HalAssignSlotResources failed %x, using firmware BARs\n", status);
            raw = NULL;
        } else fixHal64(pdo, raw);
    }
    if (!raw) {
        status = legacyResources(pdo, &raw);
        if (!NT_SUCCESS(status)) return status;
    }
    status = translate(pdo, raw);
    ExFreePool(raw);
    return status;
}

/* ------------------------------------------------------------ enumeration */


static void addId(PWCHAR multi, SIZE_T capacity, PCWSTR id)
{
    SIZE_T n = 0, len = WhWcsLen(id);
    while (multi[n]) n += WhWcsLen(multi + n) + 1;
    if (n + len + 2 > capacity) return;
    WhWcsCopy(multi + n, id, len + 1);
    multi[n + len + 1] = 0;
}

static void buildIds(WH_PDO *pdo)
{
    WCHAR id[80];
    USHORT vendor = *(PUSHORT)pdo->Config, device = *(PUSHORT)(pdo->Config + 2);
    ULONG subsys = *(PULONG)(pdo->Config + 0x2c);
    UCHAR rev = pdo->Config[8], prog = pdo->Config[9], sub = pdo->Config[10], base = pdo->Config[11];
    pdo->HardwareIds[0] = pdo->HardwareIds[1] = 0;
    pdo->CompatibleIds[0] = pdo->CompatibleIds[1] = 0;
#define START() (WhWcsCopy(id, L"PCI\\VEN_", 80), WhWcsAppendHex(id, vendor, 4, 80), WhWcsAppend(id, L"&DEV_", 80), WhWcsAppendHex(id, device, 4, 80))
    START(); WhWcsAppend(id, L"&SUBSYS_", 80); WhWcsAppendHex(id, subsys, 8, 80);
    WhWcsAppend(id, L"&REV_", 80); WhWcsAppendHex(id, rev, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&SUBSYS_", 80); WhWcsAppendHex(id, subsys, 8, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80);
    WhWcsAppendHex(id, prog, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); WhWcsAppend(id, L"&REV_", 80); WhWcsAppendHex(id, rev, 2, 80); addId(pdo->HardwareIds, 256, id);
    START(); addId(pdo->HardwareIds, 256, id);
#undef START
    WhWcsCopy(id, L"PCI\\VEN_", 80); WhWcsAppendHex(id, vendor, 4, 80); WhWcsAppend(id, L"&CC_", 80);
    WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"PCI\\CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80);
    WhWcsAppendHex(id, prog, 2, 80); addId(pdo->CompatibleIds, 128, id);
    WhWcsCopy(id, L"PCI\\CC_", 80); WhWcsAppendHex(id, base, 2, 80); WhWcsAppendHex(id, sub, 2, 80); addId(pdo->CompatibleIds, 128, id);
}

/* The table's entry at a location: the index of its PDO (not a WINUSB
 * device's, which all sit at 0:0.0) or of a reservation, -1 for none. The
 * publication lock is held. */
static LONG entryAt(ULONG key, BOOLEAN *isReservation)
{
    ULONG i;
    for (i = 0; i < pdoCount; ++i) {
        if (pdos[i]) {
            WH_PDO *p = pdos[i]->DeviceExtension;
            if (!p->UsbId && locationOf(p->Bus, p->Slot, p->Function) == key) { *isReservation = FALSE; return (LONG)i; }
        } else if (reserved[i] && reservedAt[i] == key) { *isReservation = TRUE; return (LONG)i; }
    }
    return -1;
}

/* A free entry reserved for a PDO to be made at the location; -1 when the
 * table is full. The publication lock is held. */
static LONG reserveEntry(ULONG key)
{
    ULONG i;
    for (i = 0; i < pdoCount && (pdos[i] || reserved[i]); ++i) ;
    if (i == pdoCount) {
        if (pdoCount >= WH_MAX_PDOS) return -1;
        ++pdoCount;
    }
    reserved[i] = TRUE;
    reservedAt[i] = key;
    return (LONG)i;
}

static BOOLEAN claimed(ULONG bus, ULONG slot, ULONG function)
{
    BOOLEAN isReservation;
    KIRQL old;
    LONG index;
    KeAcquireSpinLock(&publicationLock, &old);
    index = entryAt(locationOf(bus, slot, function), &isReservation);
    KeReleaseSpinLock(&publicationLock, old);
    return index >= 0;
}

/* ------------------------------------------------- INF AddReg settings */

static unsigned short foldInterfaceValueChar(unsigned short c)
{
    return RtlUpcaseUnicodeChar(c);
}

/* What became of the values that a template marks no-clobber. */
typedef struct {
    ULONG Kept;                            /* left as the target has them */
    ULONG Unread;                          /* readings that failed: taken as marked, or as there */
    NTSTATUS Skipped;                      /* why a value or a key was not copied */
} WH_KEPT_VALUES;

/* A marker key that could not be opened: every value counts as marked. */
static CHAR keepEveryValue;
#define WH_KEEP_EVERY ((HANDLE)&keepEveryValue)

/* Whether a key holds a value, by its status: the buffer fits no name, so a
 * value that is there answers with an overflow. ZwSetValueKey has no form
 * that only creates (design record 0188, section 1). */
static NTSTATUS addRegProbe(HANDLE key, PUNICODE_STRING name, WH_KEPT_VALUES *kept)
{
    ULONG buffer[4], got;
    NTSTATUS status = ZwQueryValueKey(key, name, KeyValueBasicInformation, buffer, sizeof(buffer), &got);
    if (!NT_SUCCESS(status) && !WhAddRegMissing(status) &&
        status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) ++kept->Unread;
    return status;
}

/* Whether the target's value is left: the template marks it (keep) and the
 * target has one, or either cannot be told. */
static BOOLEAN addRegKeeps(HANDLE keep, HANDLE to, PUNICODE_STRING name, WH_KEPT_VALUES *kept)
{
    NTSTATUS marker = keep == WH_KEEP_EVERY ? STATUS_SUCCESS : addRegProbe(keep, name, kept);
    if (WhAddRegMissing(marker) || !WhAddRegKeep(marker, addRegProbe(to, name, kept))) return FALSE;
    ++kept->Kept;
    return TRUE;
}

/* Whether the target's value is what a HOSTCTL that cut data left of the
 * template's: no setting of the user's, and never whole otherwise. A marker
 * that cannot be read leaves the value as it is. */
static BOOLEAN addRegCut(HANDLE keep, HANDLE to, PUNICODE_STRING name, KEY_VALUE_FULL_INFORMATION *v)
{
    ULONG probe[4];
    PUCHAR data = (PUCHAR)v + v->DataOffset;
    ULONG cut = WhAddRegCutBytes(v->Type, data, v->DataLength), got, bytes;
    KEY_VALUE_PARTIAL_INFORMATION *old;
    BOOLEAN result;
    NTSTATUS marker;
    if (!cut || keep == WH_KEEP_EVERY) return FALSE;
    marker = ZwQueryValueKey(keep, name, KeyValueBasicInformation, probe, sizeof(probe), &got);
    if (!NT_SUCCESS(marker) && marker != STATUS_BUFFER_OVERFLOW && marker != STATUS_BUFFER_TOO_SMALL) return FALSE;
    bytes = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + cut;
    old = WhAlloc(PagedPool, bytes);
    if (!old) return FALSE;
    result = (BOOLEAN)(NT_SUCCESS(ZwQueryValueKey(to, name, KeyValuePartialInformation, old, bytes, &got)) &&
        old->Type == v->Type && old->DataLength == cut && WhAddRegCutCopy(v->Type, data, old->Data, cut));
    WhFree(old);
    return result;
}

/* The status of opening a marker key as copyTree takes it: NULL only when
 * the key is known to be missing. */
static HANDLE addRegMarkers(NTSTATUS status, HANDLE key, WH_KEPT_VALUES *kept)
{
    if (NT_SUCCESS(status)) return key;
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return NULL;
    ++kept->Unread;
    return WH_KEEP_EVERY;
}

static void addRegMarkersClose(HANDLE keep)
{
    if (keep && keep != WH_KEEP_EVERY) ZwClose(keep);
}

/* Copies the values and subkeys of one registry key into another. keep is
 * the marker key that mirrors "from", NULL when nothing is marked. */
#define WH_COPY_BUFFER (sizeof(KEY_VALUE_FULL_INFORMATION) + 1024)
static NTSTATUS copyTree(HANDLE from, HANDLE to, ULONG depth, BOOLEAN level600, HANDLE keep, WH_KEPT_VALUES *kept)
{
    /* Pool, not stack: NT 3.1's 12 KB kernel stacks overflowed (double fault). */
    PUCHAR buffer = WhAlloc(PagedPool, WH_COPY_BUFFER);
    ULONG index, got, bytes = WH_COPY_BUFFER;
    NTSTATUS status = STATUS_SUCCESS;
    if (!buffer) {
        if (kept) kept->Skipped = STATUS_INSUFFICIENT_RESOURCES;
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (index = 0;; ++index) {
        KEY_VALUE_FULL_INFORMATION *v;
        UNICODE_STRING name;
        BOOLEAN skipped = FALSE;
        for (;;) {
            status = ZwEnumerateValueKey(from, index, KeyValueFullInformation, buffer, bytes, &got);
            if (status != STATUS_BUFFER_OVERFLOW && status != STATUS_BUFFER_TOO_SMALL) break;
            status = growCopyBuffer(&buffer, &bytes, got, 0, STATUS_BUFFER_OVERFLOW);
            if (NT_SUCCESS(status)) continue;
            if (level600) goto done;
            if (kept) kept->Skipped = status;
            skipped = TRUE;
            break;
        }
        if (skipped) continue;              /* the values after it are copied */
        if (!NT_SUCCESS(status)) break;
        v = (KEY_VALUE_FULL_INFORMATION *)buffer;
        name.Buffer = v->Name;
        name.Length = name.MaximumLength = (USHORT)v->NameLength;
        if (level600 && WhInterfaceReservedValue(name.Buffer, name.Length / sizeof(WCHAR),
                depth, foldInterfaceValueChar)) continue;
        if (keep && addRegKeeps(keep, to, &name, kept)) {
            if (!addRegCut(keep, to, &name, v)) continue;
            --kept->Kept;
        }
        status = WhSetValueKey(to, &name, 0, v->Type, (PUCHAR)v + v->DataOffset, v->DataLength);
        if (level600 && !NT_SUCCESS(status)) goto done;
    }
    if (level600 && status != STATUS_NO_MORE_ENTRIES) goto done;
    for (index = 0; level600 || depth < WH_ADDREG_CHILD_DEPTH; ++index) {
        KEY_BASIC_INFORMATION *k;
        PWCHAR child;
        HANDLE a, b;
        ULONG n;
        status = level600 ? enumerateCopyKey(from, index, &buffer, &bytes) :
            ZwEnumerateKey(from, index, KeyBasicInformation, buffer, WH_COPY_BUFFER - 162, &got);
        if (!NT_SUCCESS(status)) break;
        k = (KEY_BASIC_INFORMATION *)buffer;
        child = level600 ? k->Name : (PWCHAR)(buffer + WH_COPY_BUFFER - 160);
        if (level600 && depth == WH_ADDREG_CHILD_DEPTH) {
            status = STATUS_NOT_SUPPORTED;
            goto done;
        }
        n = k->NameLength / sizeof(WCHAR);
        if (!level600) {
            if (n > 63) n = 63;
            WhCopy(child, k->Name, n * sizeof(WCHAR));
        }
        child[n] = 0;
        status = WhOpenKey(&a, from, child, FALSE);
        if (NT_SUCCESS(status)) {
            status = WhOpenKey(&b, to, child, TRUE);
            if (NT_SUCCESS(status)) {
                HANDLE marked = keep;
                if (keep && keep != WH_KEEP_EVERY) {
                    status = WhOpenKey(&marked, keep, child, FALSE);
                    marked = addRegMarkers(status, marked, kept);
                }
                status = copyTree(a, b, depth + 1, level600, marked, kept);
                if (marked != keep) addRegMarkersClose(marked);
                ZwClose(b);
            }
            ZwClose(a);
        }
        if (level600 && !NT_SUCCESS(status)) goto done;
    }
    if (!level600 || status == STATUS_NO_MORE_ENTRIES) status = STATUS_SUCCESS;
done:
    WhFree(buffer);
    return status;
}

/* Opens a relative path one component at a time: NT 3.1 took a double
 * fault opening a multi-component relative path whose middle key did not
 * exist. */
static NTSTATUS openPath(HANDLE root, PCWSTR path, PHANDLE key)
{
    WCHAR part[100];
    HANDLE current = root, next;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    while (*path) {
        ULONG n = 0;
        while (*path && *path != L'\\' && n < 99) part[n++] = *path++;
        part[n] = 0;
        if (*path && *path != L'\\') {     /* never a shorter name's key */
            if (current != root) ZwClose(current);
            return STATUS_NAME_TOO_LONG;
        }
        if (*path == L'\\') ++path;
        status = WhOpenKey(&next, current, part, FALSE);
        if (current != root) ZwClose(current);
        if (!NT_SUCCESS(status)) return status;
        current = next;
    }
    if (current == root) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = current;
    return status;
}

/* Opens Drivers\<service>\AddReg\<id>\<part>; HOSTCTL stores there the
 * HKR entries of the INF install section for each hardware ID ('\' in the
 * ID becomes '#') and whether the driver is the ID's function driver. */
NTSTATUS WhOpenAddReg(WH_DRIVER *driver, PCWSTR id, PCWSTR part, PHANDLE key)
{
    WCHAR path[260];
    HANDLE root;
    NTSTATUS status;
    SIZE_T i;
    if (8 + WhWcsLen(driver->Service) + 8 + WhWcsLen(id) + (part ? 1 + WhWcsLen(part) : 0) >= 260)
        return STATUS_NAME_TOO_LONG;
    WhWcsCopy(path, L"Drivers\\", 260);
    WhWcsAppend(path, driver->Service, 260);
    WhWcsAppend(path, L"\\AddReg\\", 260);
    i = WhWcsLen(path);
    WhWcsAppend(path, id, 260);
    for (; path[i]; ++i) if (path[i] == L'\\') path[i] = L'#';
    if (part) { WhWcsAppend(path, L"\\", 260); WhWcsAppend(path, part, 260); }
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = openPath(root, path, key);
    ZwClose(root);
    return status;
}

/* What the INF converter writes for a serial port's name (record 0216): a
 * name is chosen here, where the ports of this computer are known. */
static const WCHAR anyPort[] = L"COM*";
#define WH_PORT_FIRST 3             /* COM1 and COM2 are the board's */
#define WH_PORT_LAST 255

/* The number in the text of a REG_SZ value, 0 for any other than COM1 to
 * COM255. */
static ULONG portNumber(ULONG type, PCWSTR text, ULONG bytes)
{
    ULONG i, number = 0, chars = bytes / sizeof(WCHAR);
    if (type != REG_SZ) return 0;
    if (chars && !text[chars - 1]) --chars;
    if (chars < 4 || chars > 6 || (text[0] | 0x20) != L'c' || (text[1] | 0x20) != L'o' ||
        (text[2] | 0x20) != L'm' || text[3] == L'0') return 0;
    for (i = 3; i < chars; ++i) {
        if (text[i] < L'0' || text[i] > L'9') return 0;
        number = number * 10 + (text[i] - L'0');
    }
    return number <= WH_PORT_LAST ? number : 0;
}

static void portTaken(PUCHAR taken, ULONG number)
{
    if (number) taken[number >> 3] |= (UCHAR)(1 << (number & 7));
}

/* The names that are the values of a key: the ports of this start, and the
 * numbers rdc-usb-windows' serial driver keeps for its adapters. */
static void portsOfTable(HANDLE parent, PCWSTR name, PUCHAR taken, PUCHAR buffer)
{
    KEY_VALUE_FULL_INFORMATION *v = (KEY_VALUE_FULL_INFORMATION *)buffer;
    ULONG index, got;
    HANDLE table;
    NTSTATUS status;
    if (!NT_SUCCESS(WhOpenKey(&table, parent, name, FALSE))) return;
    for (index = 0;; ++index) {
        status = ZwEnumerateValueKey(table, index, KeyValueFullInformation, buffer, WH_COPY_BUFFER, &got);
        if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) continue;    /* no port's name */
        if (!NT_SUCCESS(status)) break;
        portTaken(taken, portNumber(v->Type, (PCWSTR)(buffer + v->DataOffset), v->DataLength));
    }
    ZwClose(table);
}

/* The names the host's other devices have, also while they are away. */
static void portsOfDevices(HANDLE host, PUCHAR taken, PUCHAR buffer)
{
    KEY_BASIC_INFORMATION *k = (KEY_BASIC_INFORMATION *)buffer;
    HANDLE devices, device, hardware;
    ULONG index, got, type, bytes;
    WCHAR text[8];
    if (!NT_SUCCESS(WhOpenKey(&devices, host, L"Devices", FALSE))) return;
    for (index = 0; NT_SUCCESS(ZwEnumerateKey(devices, index, KeyBasicInformation, buffer,
                                              WH_COPY_BUFFER - sizeof(WCHAR), &got)); ++index) {
        k->Name[k->NameLength / sizeof(WCHAR)] = 0;
        if (!NT_SUCCESS(WhOpenKey(&device, devices, k->Name, FALSE))) continue;
        if (NT_SUCCESS(WhOpenKey(&hardware, device, L"Device Parameters", FALSE))) {
            type = 0;
            bytes = sizeof(text);
            if (NT_SUCCESS(WhQueryValue(hardware, L"PortName", &type, text, &bytes)))
                portTaken(taken, portNumber(type, text, bytes));
            ZwClose(hardware);
        }
        ZwClose(device);
    }
    ZwClose(devices);
}

/* Whether \DosDevices\COM<NUMBER> is free: nothing but the making of a name
 * tells it on every release. */
static BOOLEAN portLinkFree(PCWSTR name)
{
    static const WCHAR nowhere[] = L"\\Device\\WdmHostNoPort";
    WCHAR path[24];
    UNICODE_STRING link, target;
    WhWcsCopy(path, L"\\DosDevices\\", sizeof(path) / sizeof(path[0]));
    WhWcsAppend(path, name, sizeof(path) / sizeof(path[0]));
    RtlInitUnicodeString(&link, path);
    RtlInitUnicodeString(&target, nowhere);
    if (!NT_SUCCESS(IoCreateSymbolicLink(&link, &target))) return FALSE;
    IoDeleteSymbolicLink(&link);
    return TRUE;
}

/* Gives a port whose name the host is to choose the first free one. It stays
 * in the device's key and is never chosen again (the INF's value is marked
 * no-clobber). The PnP lock's owner calls it, so two ports are named one
 * after the other. */
static void namePort(HANDLE hardware, ULONG node)
{
    UCHAR taken[(WH_PORT_LAST >> 3) + 1];
    WCHAR name[8];
    UNICODE_STRING value;
    ULONG type = 0, bytes = sizeof(name), number, i, digits;
    HANDLE host;
    PUCHAR buffer;
    if (!NT_SUCCESS(WhQueryValue(hardware, L"PortName", &type, name, &bytes)) || type != REG_SZ ||
        bytes < sizeof(anyPort) - sizeof(WCHAR)) return;
    for (i = 0; i < 4; ++i) if (name[i] != anyPort[i]) return;
    WhZero(taken, sizeof(taken));
    buffer = WhAlloc(PagedPool, WH_COPY_BUFFER);
    if (buffer) {
        portsOfTable(NULL, L"\\REGISTRY\\Machine\\HARDWARE\\DEVICEMAP\\SERIALCOMM", taken, buffer);
        if (NT_SUCCESS(WhOpenKey(&host, NULL, WhHostRegistryPath.Buffer, FALSE))) {
            portsOfTable(host, L"RdcUsbSerialPorts", taken, buffer);
            portsOfDevices(host, taken, buffer);
            ZwClose(host);
        }
        WhFree(buffer);
        for (number = WH_PORT_FIRST; number <= WH_PORT_LAST; ++number) {
            if (taken[number >> 3] & (1 << (number & 7))) continue;
            digits = number > 99 ? 3 : number > 9 ? 2 : 1;
            name[3 + digits] = 0;
            for (i = digits, type = number; i; type /= 10) name[2 + i--] = (WCHAR)(L'0' + type % 10);
            if (!portLinkFree(name)) continue;
            if (!NT_SUCCESS(WhSetValue(hardware, L"PortName", REG_SZ, name, (4 + digits) * sizeof(WCHAR)))) break;
            WhLog("host: node %u: its port is named %S\n", node, name);
            return;
        }
    }
    /* No name rather than one that names no port: tried again when the device
     * comes back or the host starts. */
    RtlInitUnicodeString(&value, L"PortName");
    ZwDeleteValueKey(hardware, &value);
    WhLog("host: node %u: no name could be given to its port\n", node);
}

/* SymbolicName in a USB device's own key, which a driver may take the serial
 * number from (record 0216). Written at each choice of its drivers, before
 * they see the device. */
void WhSetUsbDeviceName(WH_NODE *n)
{
    WCHAR text[WH_SYMBOLIC_NAME_CHARS];
    ULONG chars = WhUsbSymbolicName((const WH_WCHAR *)n->DeviceId, (const WH_WCHAR *)n->KeyPath, (WH_WCHAR *)text, WH_SYMBOLIC_NAME_CHARS);
    HANDLE key;
    NTSTATUS status;
    if (!chars) return;
    status = WhOpenDeviceKey(n->Pdo, TRUE, KEY_ALL_ACCESS, &key);
    if (NT_SUCCESS(status)) {
        status = WhSetValue(key, L"SymbolicName", REG_SZ, text, (chars + 1) * sizeof(WCHAR));
        ZwClose(key);
    }
    if (!NT_SUCCESS(status)) WhLog("host: node %u: SymbolicName not written (%x)\n", n->Number, status);
}

/* Whether the registry has Devices\<name> under the host's key. */
BOOLEAN WhDeviceKeyExists(PCWSTR name)
{
    HANDLE host, devices, key;
    NTSTATUS status;
    if (!NT_SUCCESS(WhOpenKey(&host, NULL, WhHostRegistryPath.Buffer, FALSE))) return FALSE;
    status = WhOpenKey(&devices, host, L"Devices", FALSE);
    ZwClose(host);
    if (!NT_SUCCESS(status)) return FALSE;
    status = WhOpenKey(&key, devices, name, FALSE);
    ZwClose(devices);
    if (!NT_SUCCESS(status)) return FALSE;
    ZwClose(key);
    return TRUE;
}

/* One part of a template into one of the node's keys. The values the marker
 * key <part>.NoClobber names are only given to a key that has none (design
 * record 0188, section 3.3). */
static void applyAddRegPart(WH_DRIVER *driver, WH_NODE *n, PCWSTR id, BOOLEAN hardware, WH_KEPT_VALUES *kept)
{
    HANDLE source, target, keep = NULL;
    NTSTATUS status;
    if (!NT_SUCCESS(WhOpenAddReg(driver, id, hardware ? L"Hardware" : L"Driver", &source))) return;
    if (NT_SUCCESS(WhOpenDeviceKey(n->Pdo, hardware, KEY_ALL_ACCESS, &target))) {
        status = WhOpenAddReg(driver, id, hardware ? L"Hardware.NoClobber" : L"Driver.NoClobber", &keep);
        keep = addRegMarkers(status, keep, kept);
        copyTree(source, target, 0, FALSE, keep, kept);
        addRegMarkersClose(keep);
        if (hardware) namePort(target, n->Number);
        ZwClose(target);
    }
    ZwClose(source);
}

/* Copies a driver's INF settings for one of the device's IDs into its
 * driver key (PLUGPLAY_REGKEY_DRIVER) and hardware key. */
void WhApplyAddReg(WH_DRIVER *driver, WH_NODE *n, PCWSTR id)
{
    HANDLE inf;
    WH_KEPT_VALUES kept;
    kept.Kept = kept.Unread = 0;
    kept.Skipped = STATUS_SUCCESS;
    if (!NT_SUCCESS(WhOpenAddReg(driver, id, NULL, &inf))) return;
    if (!n->AddRegId[0] || n->AddRegDriver != n->Function) {
        WhWcsCopy(n->AddRegId, id, 96);
        n->AddRegDriver = driver;
    }
    applyAddRegPart(driver, n, id, FALSE, &kept);
    applyAddRegPart(driver, n, id, TRUE, &kept);
    ZwClose(inf);
    if (kept.Unread)
        WhLog("host: node %u: %u no-clobber reading(s) failed, the values already there are left\n", n->Number, kept.Unread);
    if (!NT_SUCCESS(kept.Skipped))
        WhLog("host: node %u: some INF settings were not copied (status %08x)\n", n->Number, kept.Skipped);
    WhLog("host: INF settings of %S (%S) applied to node %u, %u value(s) kept\n", id, driver->Service, n->Number, kept.Kept);
}

/* Copies an interface's INF settings (FriendlyName, CLSID) into its entry. */
static NTSTATUS interfaceAddReg(WH_NODE *n, PCWSTR reference, HANDLE entry, BOOLEAN level600)
{
    WCHAR part[80];
    HANDLE source, interfaces;
    NTSTATUS status;
    if (!n->AddRegId[0] || !n->AddRegDriver || !reference || !*reference) return STATUS_SUCCESS;
    if (level600) {
        /* Open the full literal reference as one component. The generic
         * AddReg path walker uses a shorter component buffer. */
        status = WhOpenAddReg(n->AddRegDriver, n->AddRegId, L"Interfaces", &interfaces);
        if (!NT_SUCCESS(status))
            return status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND ?
                STATUS_SUCCESS : status;
        status = WhOpenKey(&source, interfaces, reference, FALSE);
        ZwClose(interfaces);
    } else {
        WhWcsCopy(part, L"Interfaces\\", 80);
        WhWcsAppend(part, reference, 80);
        status = WhOpenAddReg(n->AddRegDriver, n->AddRegId, part, &source);
    }
    if (NT_SUCCESS(status)) {
        status = copyTree(source, entry, 0, level600, NULL, NULL);
        ZwClose(source);
        return status;
    }
    return !level600 || status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND ?
        STATUS_SUCCESS : status;
}

/* PCI routing and identifiers belong to the PCI half of PDO creation. */
void WhPnpInitPciPdo(WH_PDO *pdo, PUCHAR config)
{
    pdo->Legacy = route(pdo->Bus, pdo->Slot, pdo->Function) == WH_ROUTE_MECH1;
    pdo->Interface = pdo->Legacy ? Isa : PCIBus;
    WhCopy(pdo->Config, config, sizeof(pdo->Config));
    WhWcsCopy(pdo->Location, L"PCI bus ", 64); WhWcsAppendDec(pdo->Location, pdo->Bus, 64);
    WhWcsAppend(pdo->Location, L", device ", 64); WhWcsAppendDec(pdo->Location, pdo->Slot, 64);
    WhWcsAppend(pdo->Location, L", function ", 64); WhWcsAppendDec(pdo->Location, pdo->Function, 64);
    buildIds(pdo);
}

/* A PDO of the walk's or of a WINUSB device's: its object and its node, at
 * the root of the tree, made at once. */
static NTSTATUS createPdo(WH_DRIVER *driver, ULONG bus, ULONG slot, ULONG function, PUCHAR config, PDEVICE_OBJECT *out)
{
    PDEVICE_OBJECT device;
    WH_PDO *pdo;
    WH_NODE *node;
    NTSTATUS status;
    KIRQL old;
    LONG index;
    KeAcquireSpinLock(&publicationLock, &old);
    index = reserveEntry(locationOf(bus, slot, function));
    KeReleaseSpinLock(&publicationLock, old);
    if (index < 0) return STATUS_INSUFFICIENT_RESOURCES;
    status = WhPnpCreatePdoObject(driver, bus, slot, function, config, (ULONG)index, 0, &device);
    if (NT_SUCCESS(status)) {
        pdo = device->DeviceExtension;
        node = WhNodeCreate(NULL, device, pdo);
        if (!node) { IoDeleteDevice(device); status = STATUS_INSUFFICIENT_RESOURCES; }
        else {
            pdo->Node = node;
            pdo->Pub.HaveNode = 1;             /* a node for the host's life: never taken by a publication */
        }
    }
    KeAcquireSpinLock(&publicationLock, &old);
    reserved[index] = FALSE;
    if (NT_SUCCESS(status)) pdos[index] = device;
    KeReleaseSpinLock(&publicationLock, old);
    if (NT_SUCCESS(status)) *out = device;
    return status;
}

/* ------------------------------------------------------------ the PCI scan */

typedef struct {
    WH_WINUSB WinUsb;                  /* design record 0026 */
    ULONG Found;
} WH_SCAN;

static WH_U32 walkRead(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset)
{
    ULONG value = 0xffffffffUL;
    (void)context;
    if (configRead(bus, slot, function, &value, offset, 4) < 4) value = 0xffffffffUL;
    if (!offset && ((value & 0xffff) == 0xffff || !(value & 0xffff)) && !legacyConfig && mech1Works &&
        route(bus, slot, function) == WH_ROUTE_HAL && hiddenCount < sizeof(hidden) / sizeof(hidden[0])) {
        ULONG raw = mech1(0x80000000UL | (bus << 16) | (slot << 11) | (function << 8), 0, 4, 0, FALSE);
        if ((raw & 0xffff) != 0xffff && (raw & 0xffff)) {
            hidden[hiddenCount++] = (bus << 8) | (slot << 3) | function;
            WhLog("host: PCI %u:%u.%u (%04x:%04x) is not shown by the HAL: read with mechanism 1\n",
                  bus, slot, function, raw & 0xffff, raw >> 16);
            value = raw;
        }
    }
    return value;
}

/* The hosted driver a PCI function's IDs select: as its function driver,
 * or, failing one, a driver installed for it only as a filter (a bridge
 * under rdcucmf.inf, whose function driver on Windows is pci.sys). */
static WH_DRIVER *pciDriver(WH_PDO *probe)
{
    WH_DRIVER *d, *filter = NULL;
    PCWSTR lists[2], id;
    ULONG l;
    lists[0] = probe->HardwareIds;
    lists[1] = probe->CompatibleIds;
    for (l = 0; l < 2; ++l)
        for (id = lists[l]; *id; id += WhWcsLen(id) + 1)
            for (d = WhDrivers; d; d = d->Next) {
                PCWSTR p;
                if ((!d->Ready && !d->CanAdd) || !d->HardwareIds) continue;
                for (p = d->HardwareIds; *p; p += WhWcsLen(p) + 1)
                    if (WhIdEqual((const WH_WCHAR *)p, (const WH_WCHAR *)id)) break;
                if (!*p) continue;
                if (WhDriverIsFunction(d, id) && d->CanAdd) return d;
                if (!filter) filter = d;
            }
    /* Its own driver is loaded later (record 0190): not taken for a filter now. */
    return filter && (WhHeldFor(probe->HardwareIds) || WhHeldFor(probe->CompatibleIds)) ? NULL : filter;
}

/* The walk's PDOs, started once the walk is done (design record 0037,
 * section 3.7). */
static WH_PDO *walkMade[WH_MAX_PDOS];
static ULONG walkMadeCount;
/* The first walk's inventory, each entry's first 64 bytes of configuration
 * as the walk read them (its IDs); later starts match new drivers against it
 * and walk nothing (record 0037, section 3.7). */
static WH_INV inventory;
static UCHAR inventoryConfig[WH_INV_MAX][64];
static BOOLEAN walkDone;

/* The caller holds the PnP lock, as the first walk and later matches do. */
BOOLEAN WhPciInventoryAt(ULONG index, ULONG *location, const UCHAR **config)
{
    if (index >= inventory.Count) return FALSE;
    *location = inventory.Entry[index].Location;
    *config = inventoryConfig[index];
    return TRUE;
}

BOOLEAN WhPciInventoryOverflow(void)
{
    return (BOOLEAN)inventory.Overflow;
}

static void takeFunction(WH_SCAN *scan, WH_U32 bus, WH_U32 slot, WH_U32 function, PUCHAR config);

static void walkVisit(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function)
{
    UCHAR config[256];
    WH_U32 entry;
    if (configRead(bus, slot, function, config, 0, 256) < 64) return;
    entry = WhInvAdd(&inventory, locationOf(bus, slot, function), config[0x0e], config[0x19]);
    if (entry == WH_INV_ROOT) WhLog("host: PCI %u:%u.%u: the inventory is full, not matched again later\n", bus, slot, function);
    else WhCopy(inventoryConfig[entry], config, 64);
    if ((config[0x0e] & 0x7f) == 1 || (config[0x0e] & 0x7f) == 2) {
        /* Every bridge, whether or not a driver names it: its range reaches
         * the buses numbered after the walk (W2, record 0037, section 3.6).
         * The walk runs again at each request of the boot provider (record
         * 0035), so a bridge already in the table is not added twice. */
        WH_U32 location = locationOf(bus, slot, function);
        ULONG i;
        for (i = 0; i < bridgeCount && bridges[i] != location; ++i)
            ;
        if (i < bridgeCount)
            ;
        else if (bridgeCount < WH_MAX_BRIDGES) bridges[bridgeCount++] = location;
        else WhLog("host: PCI %u:%u.%u: more than %u bridges, its range not followed\n", bus, slot, function, WH_MAX_BRIDGES);
    }
    takeFunction(context, bus, slot, function, config);
}

/* A function the walk found, or the inventory holds: its driver chosen,
 * its PDO, node and resources made, its start left to the caller. */
static void takeFunction(WH_SCAN *scan, WH_U32 bus, WH_U32 slot, WH_U32 function, PUCHAR config)
{
    WH_PDO probe;
    WH_DRIVER *driver;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    WhCopy(probe.Config, config, 256);
    buildIds(&probe);
    driver = pciDriver(&probe);
    if (!driver) return;
    if (claimed(bus, slot, function)) return;
    if (WhWinUsbTakes(&scan->WinUsb, config[0] | (ULONG)config[1] << 8, config[2] | (ULONG)config[3] << 8,
                      (ULONG)config[0x0b] << 16 | (ULONG)config[0x0a] << 8 | config[0x09])) {
        /* WINUSB's NT driver drives this controller by its own settings and
         * claims no resources the host could see: one controller, one stack
         * (maintainers: "Either, never both on one controller"; record 0026). */
        WhLog("host: PCI %u:%u.%u (class %02x%02x%02x) is WINUSB's by its settings: %S not started on it\n",
              bus, slot, function, config[0x0b], config[0x0a], config[0x09], driver->Service);
        driver->Status = STATUS_DEVICE_BUSY;
        return;
    }
    WhLog("host: %S matches PCI %u:%u.%u %S\n", driver->Service, bus, slot, function, probe.HardwareIds);
    status = createPdo(driver, bus, slot, function, config, &device);
    if (NT_SUCCESS(status)) {
        WH_PDO *pdo = WhPdoFromDevice(device);
        WhNodeFromPdo(pdo, NULL);
        /* Its resources now, the HAL's assignment and the sizing among them;
         * its start after the walk, so that no driver starts while the walk
         * still reads below a port (record 0037, section 3.7). */
        status = assignResources(pdo);
        if (!NT_SUCCESS(status)) pdo->Node->State = WH_NODE_FAILED;
        else if (walkMadeCount < WH_MAX_PDOS) walkMade[walkMadeCount++] = pdo;
    }
    if (!NT_SUCCESS(status) && NT_SUCCESS(driver->Status)) driver->Status = status;
}

/* Whether a bridge of the inventory has a hosted driver running on it: its
 * host PDO with a stack attached. */
static int bridgeDriven(void *context, WH_U32 location)
{
    BOOLEAN isReservation;
    LONG index;
    KIRQL old;
    int driven = 0;
    (void)context;
    KeAcquireSpinLock(&publicationLock, &old);
    index = entryAt(location, &isReservation);
    if (index >= 0 && !isReservation) driven = pdos[index]->AttachedDevice != NULL;
    KeReleaseSpinLock(&publicationLock, old);
    return driven;
}

/* A later start (the boot provider's request, record 0035): the new
 * drivers matched against the first walk's inventory by the IDs read then;
 * no bus is walked again, and nothing below a bridge with a hosted driver
 * running on it is read, sized or assigned (record 0037, section 3.7). */
static void matchInventory(WH_SCAN *scan)
{
    WH_U32 i;
    for (i = 0; i < inventory.Count; ++i) {
        WH_U32 location = inventory.Entry[i].Location, bus = location >> 8, slot = (location >> 3) & 31, function = location & 7;
        UCHAR config[256];
        WH_PDO *probe;
        WH_DRIVER *driver;
        if (claimed(bus, slot, function)) continue;
        probe = WhAlloc(NonPagedPool, sizeof(*probe));
        if (!probe) { WhLog("host: PCI %u:%u.%u: no memory to match it\n", bus, slot, function); continue; }
        WhZero(probe, sizeof(*probe));
        WhCopy(probe->Config, inventoryConfig[i], 64);
        buildIds(probe);
        driver = pciDriver(probe);
        WhFree(probe);
        if (!driver) continue;
        if (!WhInvMayConfigure(&inventory, i, bridgeDriven, NULL)) {
            WhLog("host: PCI %u:%u.%u: %S names it, but it lies behind a bridge with a driver running: left to that driver\n",
                  bus, slot, function, driver->Service);
            continue;
        }
        if (configRead(bus, slot, function, config, 0, 256) < 64 || RtlCompareMemory(config, inventoryConfig[i], 4) != 4) {
            WhLog("host: PCI %u:%u.%u: not the function the walk found there\n", bus, slot, function);
            continue;
        }
        takeFunction(scan, bus, slot, function, config);
    }
}

/* Every bus the HAL has a handler for is a root of the walk, and every bus
 * a bridge on a walked bus names behind it is walked too, however deep; the
 * old scan stopped at bus 3 and lost controllers behind deeper bridges (all
 * Thunderbolt and USB4 host interfaces among them). */
NTSTATUS WhPnpStartAll(void)
{
    return WhPnpStartAllBy(NULL);
}

/* The pending PCI pass's WINUSB answer, for the retry on the PnP worker,
 * which waits on no device: kept across that pass's lock retries and
 * dropped when the pass finishes, so a later pass never takes an answer
 * from before WINUSB started or stopped. Every probe takes a sequence
 * number just before its sample, and an answer replaces only one sampled
 * earlier (hdefer.h), so a slow probe never overwrites a newer answer,
 * and the walk takes the newest the pass has. Without one the retry
 * starts a probe of the pass's own on a work item of its own, whose answer
 * releases the PCI phase waiting for it; one left from a finished pass
 * answers nothing and releases nothing. Under WhGlobalLock. */
static WH_WINUSB lastWinUsb;
static WH_DEFER_ANSWER lastWinUsbAnswer;

static ULONG winUsbSample(void)
{
    KIRQL old;
    ULONG seq;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    seq = WhAnswerSample(&lastWinUsbAnswer);
    KeReleaseSpinLock(&WhGlobalLock, old);
    return seq;
}

static void winUsbOffer(const struct WH_WINUSB *winUsb, ULONG pass, ULONG seq)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (WhAnswerOffer(&lastWinUsbAnswer, pass, seq)) lastWinUsb = *winUsb;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

/* The walk's answer: the newest the pass holds, its own sample's if that
 * was refused for a later one. */
static void winUsbNewest(struct WH_WINUSB *winUsb, ULONG pass)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (lastWinUsbAnswer.Known && lastWinUsbAnswer.Pass == pass) *winUsb = lastWinUsb;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static ULONG winUsbPass(void)
{
    KIRQL old;
    ULONG pass;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    pass = lastWinUsbAnswer.Pass;
    KeReleaseSpinLock(&WhGlobalLock, old);
    return pass;
}

static void winUsbForget(void)
{
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhAnswerPassEnd(&lastWinUsbAnswer);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

/* The WINUSB presence probe opens a device, whose create can pend. Under a
 * deadline a work item makes it, and the caller waits for it at most until
 * the deadline; a probe given up on finishes on its own, and the last of
 * the two frees the block. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    KEVENT Done;
    struct WH_WINUSB WinUsb;
    ULONG Seq;                         /* taken just before the sample */
    volatile long Parties;             /* the waiter and the work item */
} WH_WINUSB_PROBE;

static void winUsbProbeRelease(WH_WINUSB_PROBE *probe)
{
    if (!WhInterlockedAdd(&probe->Parties, -1)) WhFree(probe);
}

static VOID NTAPI winUsbProbe(PVOID context)
{
    WH_WINUSB_PROBE *probe = context;
    probe->Seq = winUsbSample();
    WhWinUsbRead(&probe->WinUsb);
    KeSetEvent(&probe->Done, IO_NO_INCREMENT, FALSE);
    winUsbProbeRelease(probe);
}

/* A retry probe: its own work item, the pass it was started for and its
 * number. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    ULONG Pass, Probe;
} WH_WINUSB_RETRY;

static VOID NTAPI winUsbProbeForRetry(PVOID context)
{
    WH_WINUSB_RETRY *retry = context;
    WH_WINUSB winUsb;
    KIRQL old;
    BOOLEAN wake = FALSE;
    ULONG seq = winUsbSample();
    WhWinUsbRead(&winUsb);
    /* The slot cleared and the probe wait released in one hold of the
     * lock: a later pass cannot park on the probe in between and take
     * this release for its own. */
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (WhAnswerOffer(&lastWinUsbAnswer, retry->Pass, seq)) lastWinUsb = winUsb;
    if (WhAnswerProbeDone(&lastWinUsbAnswer, retry->Probe)) wake = WhDeferredReleaseHeld(WH_WAIT_PROBE);
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (wake) WhQueueReload();
    WhFree(retry);
}

/* The retry's: the phase asks for the probe's release before it looks,
 * so an answer that comes between is kept. */
static NTSTATUS winUsbLast(struct WH_WINUSB *winUsb, ULONG phase)
{
    KIRQL old;
    BOOLEAN known, mine;
    ULONG pass, probe = 0;
    WH_WINUSB_RETRY *retry;
    WhDeferredWant(phase, WH_WAIT_PROBE);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    known = (BOOLEAN)lastWinUsbAnswer.Known;
    pass = lastWinUsbAnswer.Pass;
    if (known) *winUsb = lastWinUsb;
    else probe = WhAnswerProbeStart(&lastWinUsbAnswer);
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (known) {
        WhDeferredGot(phase, WH_WAIT_PROBE);
        return STATUS_SUCCESS;
    }
    if (!probe) return STATUS_TIMEOUT;   /* the pass's own probe is in flight */
    retry = WhAlloc(NonPagedPool, sizeof(*retry));
    if (!retry) {
        /* No probe: nothing will release the phase, so it is left to run
         * again rather than parked. */
        KeAcquireSpinLock(&WhGlobalLock, &old);
        mine = (BOOLEAN)WhAnswerProbeDone(&lastWinUsbAnswer, probe);
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (mine) WhDeferredGot(phase, WH_WAIT_PROBE);
        return STATUS_TIMEOUT;
    }
    retry->Pass = pass;
    retry->Probe = probe;
    ExInitializeWorkItem(&retry->Item, winUsbProbeForRetry, retry);
    ExQueueWorkItem(&retry->Item, DelayedWorkQueue);
    return STATUS_TIMEOUT;
}

static NTSTATUS winUsbReadBy(struct WH_WINUSB *winUsb, const WH_DEADLINE *deadline)
{
    WH_WINUSB_PROBE *probe;
    LARGE_INTEGER wait;
    PLARGE_INTEGER timeout;
    BOOLEAN expired;
    NTSTATUS status;
    ULONG pass, seq;
    if (deadline && deadline->TryPnp) return winUsbLast(winUsb, deadline->Phase);
    pass = winUsbPass();
    if (!deadline) {
        seq = winUsbSample();
        WhWinUsbRead(winUsb);
        winUsbOffer(winUsb, pass, seq);
        return STATUS_SUCCESS;
    }
    probe = WhAlloc(NonPagedPool, sizeof(*probe));
    if (!probe) return STATUS_INSUFFICIENT_RESOURCES;
    WhZero(probe, sizeof(*probe));
    KeInitializeEvent(&probe->Done, NotificationEvent, FALSE);
    probe->Parties = 2;
    WhDeadlineWait(deadline, &wait, &expired);
    if (expired) {
        WhFree(probe);
        return STATUS_TIMEOUT;
    }
    ExInitializeWorkItem(&probe->Item, winUsbProbe, probe);
    ExQueueWorkItem(&probe->Item, DelayedWorkQueue);
    timeout = WhDeadlineWait(deadline, &wait, &expired);
    status = expired ? STATUS_TIMEOUT : WhWaitForSingleObject(&probe->Done, Executive, KernelMode, FALSE, timeout);
    if (status == STATUS_SUCCESS) {
        WhCopy(winUsb, &probe->WinUsb, sizeof(*winUsb));
        /* The answer for this pass's later retries, if it is deferred. */
        winUsbOffer(winUsb, pass, probe->Seq);
    }
    winUsbProbeRelease(probe);
    return status == STATUS_SUCCESS ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

/* Whether a function of this driver has a PDO and its start failed: no later
 * pass takes it again. The PnP lock is held. */
static BOOLEAN functionFailed(WH_DRIVER *driver)
{
    ULONG i;
    KIRQL old;
    BOOLEAN failed = FALSE;
    KeAcquireSpinLock(&publicationLock, &old);
    for (i = 0; i < pdoCount && !failed; ++i) {
        WH_PDO *pdo = pdos[i] ? pdos[i]->DeviceExtension : NULL;
        failed = (BOOLEAN)(pdo && pdo->Driver == driver && pdo->Node && pdo->Node->State == WH_NODE_FAILED);
    }
    KeReleaseSpinLock(&publicationLock, old);
    return failed;
}

/* With a deadline, a WINUSB probe or a PnP lock not done in time skips the
 * starts and returns STATUS_TIMEOUT; the caller queues them again. */
static NTSTATUS pciPassBy(const WH_DEADLINE *deadline)
{
    WH_PCI_WALK *walk = &pciWalk;
    WH_SCAN scan;
    WH_DRIVER *d;
    ULONG bus, functions, i, pass;
    BOOLEAN any = FALSE;
    pass = winUsbPass();
    probeConfig();
    for (d = WhDrivers; d; d = d->Next) if (d->Ready && d->HardwareIds) any = TRUE;
    if (!any) return STATUS_SUCCESS;
    if (legacyConfig && *processorCount != 1) {
        WhLog("host: no PCI handler on a multiprocessor HAL: PCI not scanned\n");
        return STATUS_NOT_SUPPORTED;
    }
    if (winUsbReadBy(&scan.WinUsb, deadline) != STATUS_SUCCESS) {
        WhLog("host: PCI walk: WINUSB presence probe not done by the deadline, starts left for the retry\n");
        return STATUS_TIMEOUT;
    }
    scan.Found = 0;
    if (!walkDone)
        for (bus = 1; bus < 256 && !legacyConfig; ++bus) {
            ULONG id = 0;
            if (HalGetBusData(PCIConfiguration, bus, 0, &id, sizeof(id))) WhPciWalkAddBus(walk, bus);
        }
    if (WhPnpLockBy(deadline) != STATUS_SUCCESS) {
        WhLog("host: PCI walk: PnP lock not taken by the deadline, starts left for the retry\n");
        return STATUS_TIMEOUT;
    }
    if (WhShutdownBegun) { WhPnpUnlock(); return STATUS_SUCCESS; }
    /* The newest answer the pass holds: a later sample may have come while
     * this one was taken. */
    winUsbNewest(&scan.WinUsb, pass);
    walkWinUsb = scan.WinUsb;
    __try {
        walkMadeCount = 0;
        /* A driver whose entry point failed keeps its status (record 0035),
         * and so does one with a function this pass leaves as it is. */
        for (d = WhDrivers; d; d = d->Next) if (d->Ready && !functionFailed(d)) d->Status = STATUS_SUCCESS;
        if (!walkDone) {
            for (i = 0; i < walk->Count; ++i) WhInvRoot(&inventory, walk->Order[i]);   /* the buses it begins from */
            functions = WhPciWalk(walk, walkRead, NULL, walkVisit, &scan);
            walkDone = TRUE;
        } else {
            /* After the first walk the host walks no more (record 0037). */
            functions = inventory.Count;
            matchInventory(&scan);
        }
        /* The starts, in the walk's order, once nothing more is walked. */
        for (i = 0; i < walkMadeCount; ++i) {
            WH_PDO *pdo = walkMade[i];
            WH_NODE *n = pdo->Node;
            NTSTATUS status;
            WhNodeChooseDrivers(n);
            if (n->Function && n->Function != pdo->Driver)
                WhLog("host: node %u: %S ranks before %S for %S\n", n->Number, n->Function->Service, pdo->Driver->Service, n->DeviceId);
            status = WhNodeStart(n, pdo->Raw, pdo->Translated);
            if (NT_SUCCESS(status)) { WhPnpSetStarted(pdo, TRUE); ++scan.Found; }
            else if (NT_SUCCESS(pdo->Driver->Status)) pdo->Driver->Status = status;
        }
        WhPnpRun();
    } __finally {
        WhPnpUnlock();
    }
    WhLog("host: PCI walk: %u bus(es), %u function(s), %u bridge(s), %u stack(s) started\n", walk->Count, functions,
          bridgeCount, scan.Found);
    return scan.Found ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

/* A pass not left for a retry is finished: its WINUSB answer goes with it. */
NTSTATUS WhPnpStartAllBy(const WH_DEADLINE *deadline)
{
    NTSTATUS status = pciPassBy(deadline);
    if (status != STATUS_TIMEOUT) winUsbForget();
    return status;
}

/* --------------------------------------------- HAL bus data for hosted drivers */

/* Only buses the host's walk reached are read past the HAL: a driver that
 * probes bus numbers until one is missing still finds the end. */
static BOOLEAN pciLegacyCall(BUS_DATA_TYPE type, ULONG bus, ULONG slot)
{
    PCI_SLOT_NUMBER s;
    s.u.AsULONG = slot;
    /* The one route rule (design record 0037, section 3.6): a walked bus the
     * HAL does not handle, or one a walked bridge forwards now. */
    return type == PCIConfiguration && slot <= 255 &&
        route(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber) == WH_ROUTE_MECH1;
}

static PVOID allocateEisaPrefix(ULONG size)
{
    return WhAlloc(PagedPool, size);
}

static VOID freeEisaPrefix(PVOID buffer)
{
    WhFree(buffer);
}

/* HalGetBusData(ByOffset) and HalSetBusData(ByOffset) for hosted drivers:
 * the HAL's own answer wherever it has a handler for the bus; where it has
 * none (NT 3.1's PC HAL, a bus behind a bridge the HAL did not count) the
 * host's configuration mechanism 1, with the HAL's convention for an empty
 * slot (two bytes of PCI_INVALID_VENDORID). */
ULONG NTAPI WhHalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    PCI_SLOT_NUMBER s;
    USHORT vendor = 0xffff;
    if (!buffer || !length || (type == PCIConfiguration && slot > 255)) return 0;
    if (!pciLegacyCall(type, bus, slot)) {
        WH_BUS_DATA_OFFSET read = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalGetBusDataByOffset");
        UCHAR all[256];
        ULONG got, want, tail;
        if (read) return read(type, bus, slot, buffer, offset, length);
        /* EISA data runs past 256 bytes: its offset read takes a prefix of
         * the whole size (kernel/wdxpeisabus.h). */
        if (type == EisaConfiguration && offset) {
            if (KeGetCurrentIrql() != PASSIVE_LEVEL) return 0;
            return WkXpReadEisaOffset(HalGetBusData, allocateEisaPrefix, freeEisaPrefix,
                bus, slot, buffer, offset, length);
        }
        if (!WhPubPrefixWant(offset, length, sizeof(all), &want)) return 0;
        got = HalGetBusData(type, bus, slot, all, want);
        tail = WhPubPrefixTail(got, offset, want);
        if (tail) WhCopy(buffer, all + offset, tail);
        return tail;
    }
    if (offset >= 256) return 0;
    s.u.AsULONG = slot;
    if (configRead(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, &vendor, 0, 2) != 2)
        return 0;
    if (vendor == 0xffff) {
        ULONG count = offset < sizeof(vendor) ? sizeof(vendor) - offset : 0;
        if (count > length) count = length;
        if (count) WhCopy(buffer, (PUCHAR)&vendor + offset, count);
        return count;
    }
    return configRead(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, buffer, offset, length);
}

ULONG NTAPI WhHalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    if (!buffer || !length || (type == PCIConfiguration && slot > 255)) return 0;
    if (!pciLegacyCall(type, bus, slot)) return HalGetBusData(type, bus, slot, buffer, length);
    return WhHalGetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

/* XP's PCI handler only checks the header type for a write starting in
 * the common header (record 0105). */
static BOOLEAN pciWriteAllowed(const UCHAR *common, ULONG offset)
{
    if (common[0] == 0xff && common[1] == 0xff) return FALSE;
    return offset >= PCI_COMMON_HDR_LENGTH || (common[0x0e] & 0x7f) == 0;
}

static ULONG legacyPciWrite(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length)
{
    UCHAR data[256], common[PCI_COMMON_HDR_LENGTH];
    ULONG flags, location = locationOf(bus, slot, function);
    ULONG readLength = offset < PCI_COMMON_HDR_LENGTH ? PCI_COMMON_HDR_LENGTH : sizeof(ULONG);
    ULONG moved = 0;

    /* Stage pageable input before entering the UP port exclusion. */
    WhCopy(data, buffer, length);
    flags = WkCcSaveDisable();
    if (function) {
        ULONG primary = locationOf(bus, slot, 0);
        mech1Config(primary, common, 0, sizeof(common), FALSE);
        if ((common[0] == 0xff && common[1] == 0xff) || !(common[0x0e] & 0x80)) goto done;
    }
    mech1Config(location, common, 0, readLength, FALSE);
    /* A bus with no HAL handler has no interrupt-line translation callback. */
    if (pciWriteAllowed(common, offset))
        moved = mech1Config(location, data, offset, length, TRUE);
done:
    WkCcRestore(flags);
    return moved;
}

ULONG NTAPI WhHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    WH_BUS_DATA_OFFSET write;
    typedef ULONG (NTAPI *WH_SET_BUS_DATA)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG);
    WH_SET_BUS_DATA set;
    if (!buffer || !length) return 0;
    if (type == PCIConfiguration) {
        PCI_SLOT_NUMBER s;
        if (bus > 255 || (slot & ~0xffu) || !length || offset >= 256) return 0;
        if (length > 256 - offset) length = 256 - offset;
        s.u.AsULONG = slot;
        if (pciLegacyCall(type, bus, slot))
            return legacyPciWrite(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, buffer, offset, length);
        {
            UCHAR common[PCI_COMMON_HDR_LENGTH];
            ULONG readLength = offset < PCI_COMMON_HDR_LENGTH ? PCI_COMMON_HDR_LENGTH : sizeof(ULONG);
            if (HalGetBusData(type, bus, slot, common, readLength) < readLength ||
                !pciWriteAllowed(common, offset)) return 0;
        }
    }
    write = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalSetBusDataByOffset");
    if (write) return write(type, bus, slot, buffer, offset, length);
    set = (WH_SET_BUS_DATA)WhSystemRoutine("HalSetBusData");
    return set && !offset ? set(type, bus, slot, buffer, length) : 0;
}

ULONG NTAPI WhHalSetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    return WhHalSetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

/* ------------------------------------------------ published PCI functions */

/* A function a bridge's filter places behind it and hands the host (design
 * record 0037; the requests in ../include/wkpcipub.h). The rules that decide
 * are htree.c's, host-tested; here they are applied under the publication
 * lock, and the device tree's part is left to the PnP work. */

BOOLEAN WhPubPending(void)
{
    return *(volatile WH_U32 *)&pubQueued != 0;
}

/* The raw list of a published function: one memory descriptor per memory
 * BAR, and no interrupt (record 0037, section 3.3, question 402). */
static PCM_RESOURCE_LIST barList(ULONG bus, const WH_PUB_BAR *bars, ULONG count)
{
    ULONG bytes = sizeof(CM_RESOURCE_LIST) + 6 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR), i;
    PCM_RESOURCE_LIST raw = ExAllocatePool(PagedPool, bytes);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    if (!raw) return NULL;
    WhZero(raw, bytes);
    raw->Count = 1;
    raw->List[0].InterfaceType = PCIBus;
    raw->List[0].BusNumber = bus;
    raw->List[0].PartialResourceList.Version = 1;
    raw->List[0].PartialResourceList.Revision = 1;
    d = raw->List[0].PartialResourceList.PartialDescriptors;
    for (i = 0; i < count; ++i) {
        d[i].Type = CmResourceTypeMemory;
        d[i].ShareDisposition = CmResourceShareDeviceExclusive;
        d[i].Flags = CM_RESOURCE_MEMORY_READ_WRITE;
        d[i].u.Memory.Start.QuadPart = bars[i].Base;
        d[i].u.Memory.Length = bars[i].Length;
    }
    raw->List[0].PartialResourceList.Count = count;
    return raw;
}

/* The state a query answers for the entry at index (-1: none); the
 * publication lock is held. */
static ULONG stateAt(LONG index, BOOLEAN isReservation)
{
    WH_PUB_ENTRY preparing;
    if (index < 0) return WhPubState(NULL);
    if (isReservation) {
        WhZero(&preparing, sizeof(preparing));
        preparing.Queue = WH_PUB_QUEUE_PREPARING;
        return WhPubState(&preparing);
    }
    return WhPubState(&((WH_PDO *)pdos[index]->DeviceExtension)->Pub);
}

static ULONG publish(WH_PDO *bridge, WK_PCI_PUBLICATION *r)
{
    WH_PUB_LOCATION at;
    ULONG key = locationOf(r->Bus, r->Device, r->Function), why, bytes = 0, numbers, got, state;
    WH_U32 count = 0;
    WH_PUB_FACTS f;
    WH_PUB_BAR bars[6];
    WH_PDO *probe, *pdo = NULL;
    WH_DRIVER *driver = NULL;
    PCM_RESOURCE_LIST raw = NULL, newRaw = NULL, newCooked = NULL, oldRaw = NULL, oldCooked = NULL;
    PDEVICE_OBJECT device = NULL;
    BOOLEAN isReservation = FALSE, fresh = FALSE, committed = FALSE;
    LONG index = -1;
    KIRQL old;
    at.Bridge = bridge;
    at.Bus = r->Bus;
    at.Device = r->Device;
    at.Function = r->Function;
    probe = WhAlloc(NonPagedPool, sizeof(*probe));
    if (!probe) {
        /* Refused before anything is reserved: the state as it is. */
        KeAcquireSpinLock(&publicationLock, &old);
        index = entryAt(key, &isReservation);
        r->State = stateAt(index, isReservation);
        KeReleaseSpinLock(&publicationLock, old);
        return WK_PCIPUB_WHY_NO_PDO;
    }
    WhZero(probe, sizeof(*probe));
    WhZero(&f, sizeof(f));
    /* Check 1: the bridge (its Started under the lock) and the range. */
    KeAcquireSpinLock(&publicationLock, &old);
    f.BridgeStarted = bridge->Started;
    at.Grant = bridge->TunnelGrant;
    KeReleaseSpinLock(&publicationLock, old);
    numbers = 0xffffffffUL;
    publicationConfig(bridge, at.Grant, bridge->Bus, bridge->Slot, bridge->Function,
                      &numbers, 0x18, 4, FALSE);
    f.BridgeBus = bridge->Bus;
    f.Secondary = numbers == 0xffffffffUL ? 0 : (numbers >> 8) & 0xff;
    f.Subordinate = numbers == 0xffffffffUL ? 0 : (numbers >> 16) & 0xff;
    why = WhPubCheckBridge(&f, r->Bus);
    /* Check 2, and step (i): the location reserved, so that no second
     * request takes it while this one reads and sizes. */
    if (!why) {
        KeAcquireSpinLock(&publicationLock, &old);
        index = entryAt(key, &isReservation);
        if (index >= 0 && isReservation) why = WK_PCIPUB_WHY_BUSY;
        else if (index >= 0) {
            pdo = pdos[index]->DeviceExtension;
            why = pdo->Self->AttachedDevice ? WK_PCIPUB_WHY_BUSY : WhPubStep(&pdo->Pub, WH_PUB_RESERVE, &pubQueued);
        } else {
            index = reserveEntry(key);
            if (index < 0) why = WK_PCIPUB_WHY_NO_PDO;
            else fresh = TRUE;
        }
        KeReleaseSpinLock(&publicationLock, old);
        if (why) { pdo = NULL; index = -1; fresh = FALSE; }
    }
    /* Checks 3 to 7, on what the function reads now. */
    if (!why) {
        got = pubConfig(&at, probe->Config, 0, 256, FALSE);
        if (got < 64) f.Dword0 = 0xffffffffUL;
        else {
            WhCopy(&f.Dword0, probe->Config, 4);
            f.Header = probe->Config[0x0e];
            f.Command = probe->Config[4] | (ULONG)probe->Config[5] << 8;
            buildIds(probe);
            driver = pciDriver(probe);
            f.HaveDriver = driver != NULL;
            f.WinUsbTakes = WhWinUsbTakes(&walkWinUsb, probe->Config[0] | (ULONG)probe->Config[1] << 8,
                                          probe->Config[2] | (ULONG)probe->Config[3] << 8,
                                          (ULONG)probe->Config[0x0b] << 16 | (ULONG)probe->Config[0x0a] << 8 | probe->Config[0x09]);
        }
        why = WhPubCheck(&f, r->Bus, r->Identity);
        /* A function that answers but not with its whole configuration
         * space is not cached half read (record 0037, section 3.4). */
        if (!why && got < 256) why = WK_PCIPUB_WHY_CONFIG;
    }
    /* Check 8, the BARs, with interrupts masked as the walk sizes. */
    if (!why) {
        why = pubBars(&at, bars, &count);
        if (why) WhLog("host: PCI %u:%u.%u: BAR %u refused (%u)\n", r->Bus, r->Device, r->Function,
                       WK_PCIPUB_BAR_OF(why), WK_PCIPUB_WHY_OF(why));
    }
    /* Step (ii): the lists and the object, outside the lock. */
    if (!why) {
        raw = barList(r->Bus, bars, count);
        if (!raw) why = WK_PCIPUB_WHY_NO_PDO;
    }
    if (!why && fresh) {
        if (!NT_SUCCESS(WhPnpCreatePdoObject(driver, r->Bus, r->Device, r->Function, probe->Config, (ULONG)index, 0, &device)))
            why = WK_PCIPUB_WHY_NO_PDO;
        else pdo = device->DeviceExtension;
    }
    if (!why) {
        /* A PDO taken again is refreshed: what it keeps is its object, name,
         * link, index, location and key (record 0037, section 3.4). No reader
         * of it is left: its node's last reference is gone. */
        if (!fresh) {
            WhCopy(pdo->Config, probe->Config, 256);
            buildIds(pdo);
            pdo->Driver = driver;
            pdo->Legacy = route(r->Bus, r->Device, r->Function) == WH_ROUTE_MECH1;
            pdo->Interface = pdo->Legacy ? Isa : PCIBus;
            pdo->Power = PowerDeviceD0;
            pdo->AddRegId[0] = 0;
            WhPnpSetStarted(pdo, FALSE);
        }
        WhPubKeyName(r->Bus, r->Device, r->Function, (WH_WCHAR *)pdo->InstanceId, 16);
        if (!NT_SUCCESS(translateInto(pdo, raw, &newRaw, &newCooked, &bytes))) why = WK_PCIPUB_WHY_NO_PDO;
    }
    /* Step (iii): the commit, or the reservation taken back. */
    KeAcquireSpinLock(&publicationLock, &old);
    if (!why) {
        oldRaw = pdo->Raw;
        oldCooked = pdo->Translated;
        why = commitPublication(&at, pdo, fresh, newRaw, newCooked, bytes);
        committed = !why;
    }
    if (why) {
        if (pdo && !fresh) WhPubStep(&pdo->Pub, WH_PUB_CANCEL, &pubQueued);
        if (fresh && !device) reserved[index] = FALSE;
    }
    if (committed || !device) {
        index = entryAt(key, &isReservation);
        state = stateAt(index, isReservation);
    }
    KeReleaseSpinLock(&publicationLock, old);
    if (!committed && device) {
        /* Keep the reservation until the object's name is available again. */
        UNICODE_STRING link;
        RtlInitUnicodeString(&link, pdo->Link);
        IoDeleteSymbolicLink(&link);
        IoDeleteDevice(device);
        KeAcquireSpinLock(&publicationLock, &old);
        reserved[index] = FALSE;
        index = entryAt(key, &isReservation);
        state = stateAt(index, isReservation);
        KeReleaseSpinLock(&publicationLock, old);
    }
    r->State = state;
    if (!committed) {
        if (newRaw) ExFreePool(newRaw);
        if (newCooked) ExFreePool(newCooked);
    } else {
        if (oldRaw) ExFreePool(oldRaw);
        if (oldCooked) ExFreePool(oldCooked);
    }
    if (raw) ExFreePool(raw);
    WhFree(probe);
    if (committed) {
        WhLog("host: PCI %u:%u.%u published behind %u:%u.%u: %u memory BAR(s), %S\n", r->Bus, r->Device, r->Function,
              bridge->Bus, bridge->Slot, bridge->Function, count, driver->Service);
        WhPnpKick();
    }
    return why;
}

static ULONG withdraw(WH_PDO *bridge, WK_PCI_PUBLICATION *r)
{
    ULONG key = locationOf(r->Bus, r->Device, r->Function), why;
    WH_U32 before;
    BOOLEAN isReservation = FALSE;
    LONG index;
    KIRQL old;
    KeAcquireSpinLock(&publicationLock, &old);
    before = pubQueued;
    index = entryAt(key, &isReservation);
    if (index < 0) why = WK_PCIPUB_WHY_NOT_PUBLISHED;
    else if (isReservation) why = WK_PCIPUB_WHY_BUSY;
    else {
        WH_PDO *pdo = pdos[index]->DeviceExtension;
        /* Only what this bridge published is its to take back. */
        why = pdo->Pub.Published && pdo->Bridge != bridge ? WK_PCIPUB_WHY_NOT_PUBLISHED
                                                          : WhPubStep(&pdo->Pub, WH_PUB_WITHDRAW, &pubQueued);
    }
    r->State = stateAt(index, isReservation);
    KeReleaseSpinLock(&publicationLock, old);
    if (!why) WhLog("host: PCI %u:%u.%u withdrawn (state %u)\n", r->Bus, r->Device, r->Function, r->State);
    if (pubQueued != before) WhPnpKick();
    return why;
}

static ULONG query(WK_PCI_PUBLICATION *r)
{
    BOOLEAN isReservation = FALSE;
    LONG index;
    KIRQL old;
    KeAcquireSpinLock(&publicationLock, &old);
    index = entryAt(locationOf(r->Bus, r->Device, r->Function), &isReservation);
    r->State = stateAt(index, isReservation);
    KeReleaseSpinLock(&publicationLock, old);
    return 0;
}

/* From WhPdoDispatch for IRP_MJ_INTERNAL_DEVICE_CONTROL at PASSIVE_LEVEL. */
NTSTATUS WhPubRequest(WH_PDO *bridge, PIO_STACK_LOCATION s)
{
    ULONG code = s->Parameters.DeviceIoControl.IoControlCode, length = s->Parameters.DeviceIoControl.InputBufferLength, why;
    WK_PCI_PUBLICATION *r = s->Parameters.DeviceIoControl.Type3InputBuffer;
    if (bridge->UsbId) return STATUS_INVALID_DEVICE_REQUEST;
    if (code == WK_IOCTL_PCI_TUNNEL) return tunnelRequest(bridge, (WK_PCI_TUNNEL *)r, length);
    if ((bridge->Config[0x0e] & 0x7f) != 1) return STATUS_INVALID_DEVICE_REQUEST;
    if (code != WK_IOCTL_PCI_PUBLISH && code != WK_IOCTL_PCI_WITHDRAW && code != WK_IOCTL_PCI_QUERY)
        return STATUS_INVALID_DEVICE_REQUEST;
    why = WhPubLayout(r, length);
    if (why) {
        WhLog("host: PCI bridge %u:%u.%u: a publication request of the wrong layout\n", bridge->Bus, bridge->Slot, bridge->Function);
        if (r && length == sizeof(*r)) { r->State = WhPubState(NULL); r->Reason = why; }
        return (NTSTATUS)WhPubStatus(why);
    }
    r->Reason = 0;
    if (code == WK_IOCTL_PCI_PUBLISH) why = publish(bridge, r);
    else if (code == WK_IOCTL_PCI_WITHDRAW) why = withdraw(bridge, r);
    else why = query(r);
    if (why && WK_PCIPUB_WHY_OF(why) < WK_PCIPUB_WHY_BAR_READBACK)
        WhLog("host: PCI %u:%u.%u: request %x refused (%u)\n", r->Bus, r->Device, r->Function, code, why);
    r->Reason = why;
    return why ? (NTSTATUS)WhPubStatus(why) : STATUS_SUCCESS;
}

/* A taken publication: its node made under its bridge's and started, the
 * start's commit under the lock (record 0037, section 3.1). The PnP lock is
 * held, so the bridge's node's state is exact. */
static void runPublication(WH_PDO *pdo)
{
    WH_NODE *bridgeNode = pdo->Bridge->Node, *n = NULL;
    BOOLEAN start;
    KIRQL old;
    if (bridgeNode && bridgeNode->State == WH_NODE_STARTED) n = WhNodeCreate(bridgeNode, pdo->Self, pdo);
    if (!n) {
        KeAcquireSpinLock(&publicationLock, &old);
        WhPubStep(&pdo->Pub, WH_PUB_DROP, &pubQueued);
        KeReleaseSpinLock(&publicationLock, old);
        WhLog("host: PCI %u:%u.%u: its bridge's node is not started, or no node: publication dropped\n",
              pdo->Bus, pdo->Slot, pdo->Function);
        return;
    }
    KeAcquireSpinLock(&publicationLock, &old);
    pdo->Node = n;
    WhPubStep(&pdo->Pub, WH_PUB_INSTALL, &pubQueued);
    start = pdo->Pub.Queue != WH_PUB_QUEUE_WITHDRAW;
    KeReleaseSpinLock(&publicationLock, old);
    WhNodeFromPdo(pdo, NULL);
    WhLog("host: node %u: PCI %u:%u.%u under node %u%s\n", n->Number, pdo->Bus, pdo->Slot, pdo->Function,
          bridgeNode->Number, start ? "" : ", withdrawn before its start");
    if (!start) return;
    WhNodeChooseDrivers(n);
    WhNodeStart(n, pdo->Raw, pdo->Translated);
}

/* From WhPnpRun, the PnP lock held: every queued publication and
 * withdrawal, one at a time, the queue looked at again after each, so that a
 * withdrawal queued during a start is run in this pass. */
void WhPubRun(void)
{
    for (;;) {
        WH_PDO *pdo = NULL;
        WH_NODE *departing = NULL;
        BOOLEAN publishing = FALSE;
        ULONG i;
        KIRQL old;
        KeAcquireSpinLock(&publicationLock, &old);
        for (i = 0; i < pdoCount && !pdo; ++i) {
            WH_PDO *p;
            if (!pdos[i]) continue;
            p = pdos[i]->DeviceExtension;
            if (p->Pub.Queue == WH_PUB_QUEUE_PUBLISH) {
                WhPubStep(&p->Pub, WH_PUB_TAKE, &pubQueued);
                pdo = p;
                publishing = TRUE;
            } else if (p->Pub.Queue == WH_PUB_QUEUE_WITHDRAW) {
                WhPubStep(&p->Pub, WH_PUB_TAKE_WITHDRAW, &pubQueued);
                pdo = p;
                /* A node out of the tree already (its bridge removed) waits
                 * only for its last reader: nothing to depart. Its free
                 * takes this lock, so it cannot go while it is held. */
                departing = p->Node && !p->Node->Gone ? p->Node : NULL;
            }
        }
        KeReleaseSpinLock(&publicationLock, old);
        if (!pdo) return;
        if (publishing) runPublication(pdo);
        else if (departing) {
            WhLog("host: node %u: PCI %u:%u.%u withdrawn: departing\n", departing->Number, pdo->Bus, pdo->Slot, pdo->Function);
            WhNodeDepart(departing);
        }
    }
}

/* From WhNodeRelease, at the node's last reference, up to DISPATCH_LEVEL:
 * release its association with a published function or a WINUSB PDO. */
void WhPubNodeFreed(WH_PDO *pdo, struct WH_NODE *node)
{
    KIRQL old;
    if (pdo->UsbFunction) {
        WhUsbCompositeRetire(pdo);
        return;
    }
    if (pdo->UsbId) {
        WhUsbRetire(pdo);
        return;
    }
    KeAcquireSpinLock(&publicationLock, &old);
    if (pdo->Node == node && pdo->Pub.Published) {
        pdo->Node = NULL;
        WhPubStep(&pdo->Pub, WH_PUB_RELEASED, &pubQueued);
    }
    KeReleaseSpinLock(&publicationLock, old);
}
