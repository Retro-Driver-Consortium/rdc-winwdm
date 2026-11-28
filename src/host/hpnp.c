/* A system-wide Plug and Play manager for pre-PnP NT: the host enumerates
 * the PCI bus, creates a physical device object per matching function,
 * calls the hosted driver's AddDevice routine and starts the stack with the
 * function's raw and translated resources. The PDOs implement the PCI bus
 * driver side of the WDM PnP and power IRPs. */
#include "host.h"
#include "husb_bridge.h"
#include "hpure.h"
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

static ULONG mech1(ULONG address, ULONG lane, ULONG width, ULONG write, BOOLEAN store)
{
    ULONG saved, value = 0, flags;
    USHORT port = (USHORT)(0xcfc + lane);
    flags = WkCcSaveDisable();
    saved = WkCcInDword(0xcf8);
    WkCcOutDword(0xcf8, address);
    if (store) {
        if (width == 1) WkCcOutByte(port, (UCHAR)write);
        else if (width == 2) WkCcOutWord(port, (USHORT)write);
        else WkCcOutDword(port, write);
    } else {
        if (width == 1) value = WkCcInByte(port);
        else if (width == 2) value = WkCcInWord(port);
        else value = WkCcInDword(port);
    }
    WkCcOutDword(0xcf8, saved);
    WkCcRestore(flags);
    return value;
}

static ULONG mech1Config(ULONG location, PVOID buffer, ULONG offset, ULONG length, BOOLEAN store)
{
    PUCHAR bytes = buffer;
    ULONG i = 0;
    while (i < length) {
        ULONG reg = offset + i, value = 0;
        ULONG width = WhPciAccessWidth(reg, length - i);
        ULONG address = 0x80000000UL | (location << 8) | (reg & 0xfc);
        if (store) WhCopy(&value, bytes + i, width);
        value = mech1(address, reg & 3, width, value, store);
        if (!store) WhCopy(bytes + i, &value, width);
        i += width;
    }
    return length;
}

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

static ULONG configRead(ULONG bus, ULONG slot, ULONG function, PVOID buffer, ULONG offset, ULONG length);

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

/* The publication lock holds the grant stable through the range check and
 * transfer. These reads go directly to the validated mechanism, so selecting
 * a grant never recurses through the generic HAL route. */
static BOOLEAN tunnelRange(WH_PDO *bridge, ULONG identity, PULONG numbers)
{
    ULONG root = locationOf(bridge->Bus, bridge->Slot, bridge->Function);
    ULONG live, header;
    mech1Config(root, &live, 0, 4, FALSE);
    mech1Config(root, &header, 0x0c, 4, FALSE);
    mech1Config(root, numbers, 0x18, 4, FALSE);
    return (BOOLEAN)WhTunnelRange(root, identity, live, header, *numbers);
}

static BOOLEAN tunnelOverlaps(WH_PDO *bridge, ULONG numbers)
{
    ULONG a = (numbers >> 8) & 0xff, b = (numbers >> 16) & 0xff;
    ULONG i;
    for (i = 0; i < WH_MAX_PDOS; ++i) {
        WH_PDO *other;
        ULONG theirs;
        if (!pdos[i]) continue;
        other = pdos[i]->DeviceExtension;
        if (other == bridge || !other->TunnelGrant ||
            !tunnelRange(other, other->TunnelIdentity, &theirs)) continue;
        if (other->Bus >= a && other->Bus <= b) return TRUE;
        if (WhTunnelContains(locationOf(other->Bus, other->Slot, other->Function), theirs,
                             locationOf(bridge->Bus, bridge->Slot, bridge->Function))) return TRUE;
        if (a <= ((theirs >> 16) & 0xff) && b >= ((theirs >> 8) & 0xff)) return TRUE;
    }
    return FALSE;
}

static NTSTATUS tunnelAccess(WH_PDO *bridge, ULONG grant, ULONG location, PVOID buffer,
                             ULONG offset, ULONG length, BOOLEAN store, PULONG moved)
{
    ULONG numbers, root;
    KIRQL old;
    NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
    *moved = 0;
    if (!mech1Works || !grant) return status;
    KeAcquireSpinLock(&publicationLock, &old);
    root = locationOf(bridge->Bus, bridge->Slot, bridge->Function);
    if (bridge->TunnelGrant == grant && tunnelRange(bridge, bridge->TunnelIdentity, &numbers) &&
        !tunnelOverlaps(bridge, numbers)) {
        if (!WhTunnelContains(root, numbers, location)) status = STATUS_NOT_FOUND;
        else {
            ULONG id;
            mech1Config(location, &id, 0, 4, FALSE);
            status = STATUS_SUCCESS;
            if ((id & 0xffff) != 0xffff && (id & 0xffff) != 0)
                *moved = mech1Config(location, buffer, offset, length, store);
            else if (!store && offset == 0 && length <= 4) {
                id = 0xffffffffUL;
                WhCopy(buffer, &id, length);
                *moved = length;
            }
        }
    }
    KeReleaseSpinLock(&publicationLock, old);
    return status;
}

static ULONG publicationConfig(WH_PDO *bridge, ULONG grant, ULONG bus, ULONG device, ULONG function,
                               PVOID buffer, ULONG offset, ULONG length, BOOLEAN store)
{
    ULONG moved;
    UCHAR data[256];
    if (!grant) return store ? configWrite(bus, device, function, buffer, offset, length)
                             : configRead(bus, device, function, buffer, offset, length);
    if (offset >= 256) return 0;
    if (length > 256 - offset) length = 256 - offset;
    /* The caller may supply pageable memory at PASSIVE_LEVEL. */
    if (store) WhCopy(data, buffer, length);
    tunnelAccess(bridge, grant, locationOf(bus, device, function), data, offset, length, store, &moved);
    if (!store && moved) WhCopy(buffer, data, moved);
    return moved;
}

static ULONG pdoConfig(WH_PDO *pdo, PVOID buffer, ULONG offset, ULONG length, BOOLEAN store)
{
    ULONG grant;
    BOOLEAN available;
    WH_PDO *bridge;
    KIRQL old;
    KeAcquireSpinLock(&publicationLock, &old);
    grant = pdo->PublishedGrant;
    bridge = pdo->Bridge;
    available = !grant || pdo->Pub.HaveNode;
    KeReleaseSpinLock(&publicationLock, old);
    return available ? publicationConfig(bridge, grant, pdo->Bus, pdo->Slot,
                                         pdo->Function, buffer, offset, length, store) : 0;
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

typedef struct {
    KEVENT Event;
    BOOLEAN Completed;
} WH_SYNC_IRP;

static NTSTATUS NTAPI syncDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_SYNC_IRP *sync = context;
    (void)device; (void)irp;
    sync->Completed = TRUE;
    KeSetEvent(&sync->Event, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS callSync(PDEVICE_OBJECT device, PIRP irp, BOOLEAN *completed, BOOLEAN *pending)
{
    WH_SYNC_IRP sync;
    WH_DRIVER *owner = WhHoldDriverIrp(device);
    BOOLEAN waited;
    KeInitializeEvent(&sync.Event, NotificationEvent, FALSE);
    sync.Completed = FALSE;
    IoSetCompletionRoutine(irp, syncDone, &sync, TRUE, TRUE, TRUE);
    waited = (BOOLEAN)(IoCallDriver(device, irp) == STATUS_PENDING);
    if (waited) KeWaitForSingleObject(&sync.Event, Executive, KernelMode, FALSE, NULL);
    if (pending) *pending = waited;
    if (completed) *completed = sync.Completed;
    WhDropDriverIrp(owner, (BOOLEAN)(waited || !sync.Completed));
    return irp->IoStatus.Status;
}

NTSTATUS WhCallSync(PDEVICE_OBJECT device, PIRP irp)
{
    return callSync(device, irp, NULL, NULL);
}

static PDEVICE_OBJECT top(PDEVICE_OBJECT d) { while (d->AttachedDevice) d = d->AttachedDevice; return d; }

static NTSTATUS sendPnp(PDEVICE_OBJECT device, UCHAR minor, PVOID arg1, PVOID arg2,
    ULONG_PTR *information, BOOLEAN *completed, BOOLEAN *pending)
{
    PDEVICE_OBJECT t = top(device);
    PIRP irp = IoAllocateIrp((CCHAR)(t->StackSize + 1), FALSE);
    PIO_STACK_LOCATION s;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_PNP;
    s->MinorFunction = minor;
    s->Parameters.Others.Argument1 = arg1;
    s->Parameters.Others.Argument2 = arg2;
    status = callSync(t, irp, completed, pending);
    if (information) *information = irp->IoStatus.Information;
    IoFreeIrp(irp);
    return status;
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
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    s = IoGetNextIrpStackLocation(irp);
    s->MajorFunction = IRP_MJ_POWER;
    s->MinorFunction = minor;
    s->Parameters.Power.Type = type;
    s->Parameters.Power.State = state;
    s->Parameters.Power.ShutdownType = PowerActionNone;
    status = WhCallSync(t, irp);
    IoFreeIrp(irp);
    return status;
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
    if (WK_ADD_FETCH(&t->Parties, -1) == 0) {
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
    if (KeWaitForSingleObject(&timed->Event, Executive, KernelMode, FALSE, &wait) == STATUS_SUCCESS) {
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
        } else status = irp->IoStatus.Status;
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
    case DevicePropertyDriverKeyName: return giveText(buffer, length, result, n->KeyPath);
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
        return giveText(buffer, length, result, L"PCI device on the WINWDM host");
    case DevicePropertyHardwareID: return give(buffer, length, result, pdo->HardwareIds, multiBytes(pdo->HardwareIds));
    case DevicePropertyCompatibleIDs: return give(buffer, length, result, pdo->CompatibleIds, multiBytes(pdo->CompatibleIds));
    case DevicePropertyBootConfiguration: return give(buffer, length, result, pdo->Raw, pdo->ResourceBytes);
    case DevicePropertyBootConfigurationTranslated: return give(buffer, length, result, pdo->Translated, pdo->ResourceBytes);
    case DevicePropertyClassName: return classProperty(n, FALSE, length, buffer, result);
    case DevicePropertyClassGuid: return classProperty(n, TRUE, length, buffer, result);
    case DevicePropertyDriverKeyName: return giveText(buffer, length, result, pdo->InstanceId);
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

/* ------------------------------------------------------- registry keys */

/* Devices\<key> under the host's service key: a PCI function's number, or a
 * child's device ID and instance ID (hbus.c). */
static NTSTATUS deviceKeyOf(WH_NODE *n, BOOLEAN hardware, PHANDLE key);

NTSTATUS WhOpenDeviceKey(PDEVICE_OBJECT device, BOOLEAN hardware, ACCESS_MASK access, PHANDLE key)
{
    WH_NODE *n = WhNodeFromDevice(device);
    NTSTATUS status;
    (void)access;
    *key = NULL;
    if (!n) return STATUS_INVALID_DEVICE_REQUEST;
    status = deviceKeyOf(n, hardware, key);
    WhNodeRelease(n);
    return status;
}

static NTSTATUS deviceKeyOf(WH_NODE *n, BOOLEAN hardware, PHANDLE key)
{
    HANDLE root, devices, instance;
    NTSTATUS status;
    if (!n->KeyPath[0]) return STATUS_INVALID_DEVICE_REQUEST;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&devices, root, L"Devices", TRUE);
    ZwClose(root);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&instance, devices, n->KeyPath, TRUE);
    ZwClose(devices);
    if (!NT_SUCCESS(status)) return status;
    if (!hardware) { *key = instance; return status; }
    status = WhOpenKey(key, instance, L"Device Parameters", TRUE);
    ZwClose(instance);
    return status;
}

NTSTATUS NTAPI WhIoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
    return WhOpenDeviceKey(device, (BOOLEAN)((type & PLUGPLAY_REGKEY_DEVICE) != 0), access, key);
}

/* ------------------------------------------------------ device interfaces */

static void guidText(PWCHAR out, const GUID *g, SIZE_T capacity)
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

static void interfaceAddReg(WH_NODE *n, PCWSTR reference, HANDLE entry);

static int WhStrICmpW(PCWSTR a, PCWSTR b)
{
    for (;; ++a, ++b) {
        WCHAR x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y || !x) return x - y;
    }
}

/* Interfaces get \DosDevices\WDMIF<n> links to "<PDO name>\<reference>"; the
 * host lists them under its Interfaces key for user-mode clients. */
static NTSTATUS registerInterfaceOf(WH_NODE *n, CONST GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link);

NTSTATUS NTAPI WhIoRegisterDeviceInterface(PDEVICE_OBJECT device, CONST GUID *category,
                                           PUNICODE_STRING reference, PUNICODE_STRING link)
{
    WH_NODE *n = WhNodeFromDevice(device);
    NTSTATUS status;
    if (!n || !link || !category) { WhNodeRelease(n); return STATUS_INVALID_DEVICE_REQUEST; }
    status = registerInterfaceOf(n, category, reference, link);
    WhNodeRelease(n);
    return status;
}

static NTSTATUS registerInterfaceOf(WH_NODE *n, CONST GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link)
{
    WCHAR name[40], target[160], guid[40], path[40];
    HANDLE root, list, entry;
    ULONG index;
    NTSTATUS status;
    /* A link needs a name to point at: a PDO with none cannot have one. */
    if (!n->Name[0]) { WhLog("host: node %u has no name for an interface\n", n->Number); return STATUS_INVALID_DEVICE_REQUEST; }
    index = interfaceCount++;
    WhWcsCopy(name, L"\\DosDevices\\WDMIF", 40);
    WhWcsAppendDec(name, index, 40);
    WhWcsCopy(target, n->Name, 160);
    if (reference && reference->Length) {
        UNICODE_STRING t;
        WhWcsAppend(target, L"\\", 160);
        t.Buffer = target; t.Length = (USHORT)(WhWcsLen(target) * 2); t.MaximumLength = sizeof(target) - 2;
        RtlAppendUnicodeStringToString(&t, reference);
        target[t.Length / 2] = 0;
    }
    link->Length = (USHORT)(WhWcsLen(name) * 2);
    link->MaximumLength = link->Length + 2;
    link->Buffer = ExAllocatePool(PagedPool, link->MaximumLength);
    if (!link->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(link->Buffer, name, link->MaximumLength);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, TRUE);
    if (NT_SUCCESS(status)) {
        if (NT_SUCCESS(WhOpenKey(&list, root, L"Interfaces", TRUE))) {
            WCHAR key[12] = L"";
            WhWcsAppendDec(key, index, 12);
            if (NT_SUCCESS(WhOpenKey(&entry, list, key, TRUE))) {
                guidText(guid, category, 40);
                WhWcsCopy(path, L"\\\\.\\WDMIF", 40);
                WhWcsAppendDec(path, index, 40);
                WhSetValue(entry, L"Category", REG_SZ, guid, (ULONG)(WhWcsLen(guid) + 1) * 2);
                WhSetValue(entry, L"CategoryGuid", REG_BINARY, category, sizeof(GUID));
                WhSetValue(entry, L"Path", REG_SZ, path, (ULONG)(WhWcsLen(path) + 1) * 2);
                WhSetValue(entry, L"Target", REG_SZ, target, (ULONG)(WhWcsLen(target) + 1) * 2);
                if (n->Function)
                    WhSetValue(entry, L"Driver", REG_SZ, n->Function->Service, (ULONG)(WhWcsLen(n->Function->Service) + 1) * 2);
                {
                    ULONG zero = 0;
                    WhSetValue(entry, L"Enabled", REG_DWORD, &zero, 4);
                    if (reference && reference->Length) {
                        WCHAR ref[64];
                        ULONG chars = reference->Length / 2u < 63 ? reference->Length / 2u : 63;
                        WhCopy(ref, reference->Buffer, chars * 2);
                        ref[chars] = 0;
                        WhSetValue(entry, L"Reference", REG_SZ, ref, (chars + 1) * 2);
                        interfaceAddReg(n, ref, entry);
                    }
                }
                ZwClose(entry);
            }
            ZwClose(list);
        }
        ZwClose(root);
    }
    {
        UNICODE_STRING l, t;
        RtlInitUnicodeString(&l, name);
        RtlInitUnicodeString(&t, target);
        WhLog("host: interface %G %Z -> %Z\n", category, &l, &t);
    }
    n->Interfaces++;
    if (n->HostPdo) n->HostPdo->Interfaces++;
    return STATUS_SUCCESS;
}

static NTSTATUS setInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    WCHAR key[12], target[160], own[40];
    HANDLE root, list, entry;
    ULONG index, bytes = sizeof(target) - 2, type, flag = enable, before = 0, beforeBytes = 4, n;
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
    status = WhQueryValue(entry, L"Target", &type, target, &bytes);
    if (NT_SUCCESS(status)) {
        target[bytes / 2] = 0;
        RtlInitUnicodeString(&t, target);
        status = WhQueryValue(entry, L"Enabled", &type, &before, &beforeBytes);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) status = STATUS_SUCCESS;    /* never enabled */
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
        if (NT_SUCCESS(status)) status = WhSetValue(entry, L"Enabled", REG_DWORD, &flag, 4);
        if (!NT_SUCCESS(status)) {
            /* As it was before. */
            IoDeleteSymbolicLink(&name);
            if (before) IoCreateSymbolicLink(&name, &t);
        }
        WhLog("host: interface %Z %s (%x)\n", &name, enable ? "enabled" : "disabled", status);
    }
    if (NT_SUCCESS(status) && !before != !enable) {
        if (enable) {
            PVOID owner;
            BOOLEAN started = WhNodeStarted(target, &owner);
            /* Told later: the caller's device may be in the middle of its
             * start. */
            told = WkNoticeArrival(notice, owner, started);
            notice = NULL;
        } else told = WkNoticeRemoval(&name);
    }
    WkNoticeDiscard(notice);
    if (told) WhNoticesPending();
    ZwClose(entry);
    return status;
}

NTSTATUS NTAPI WhIoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable)
{
    NTSTATUS status;
    KeWaitForSingleObject(&WhInterfaceLock, Executive, KernelMode, FALSE, NULL);
    status = setInterfaceState(link, enable);
    KeSetEvent(&WhInterfaceLock, IO_NO_INCREMENT, FALSE);
    return status;
}

/* Reads one Interfaces entry: category, target, enabled. */
static BOOLEAN interfaceEntry(HANDLE list, ULONG index, GUID *category, PWCHAR target, ULONG *enabled)
{
    WCHAR key[12] = L"";
    HANDLE entry;
    ULONG type, n = sizeof(GUID), t = 158 * 2;
    BOOLEAN ok;
    WhWcsAppendDec(key, index, 12);
    if (!NT_SUCCESS(WhOpenKey(&entry, list, key, FALSE))) return FALSE;
    ok = NT_SUCCESS(WhQueryValue(entry, L"CategoryGuid", &type, category, &n)) && n == sizeof(GUID) &&
         NT_SUCCESS(WhQueryValue(entry, L"Target", &type, target, &t));
    if (ok) target[t / 2] = 0;
    n = 4;
    *enabled = 0;
    WhQueryValue(entry, L"Enabled", &type, enabled, &n);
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

/* A PortCls adapter's links name its PDO, with a filter reference suffix. */
void WhDisableDeviceInterfaces(PCWSTR nodeName)
{
    ULONG i, chars = (ULONG)WhWcsLen(nodeName);
    HANDLE list;
    if (!chars) return;
    KeWaitForSingleObject(&WhInterfaceLock, Executive, KernelMode, FALSE, NULL);
    list = openInterfaceList();
    if (list) {
        for (i = 0; i < interfaceCount; ++i) {
            GUID category;
            ULONG enabled;
            WCHAR target[160], path[40];
            UNICODE_STRING link;
            if (!interfaceEntry(list, i, &category, target, &enabled) || !enabled ||
                RtlCompareMemory(target, nodeName, chars * sizeof(WCHAR)) != chars * sizeof(WCHAR) ||
                (target[chars] && target[chars] != L'\\')) continue;
            WhWcsCopy(path, L"\\DosDevices\\WDMIF", 40);
            WhWcsAppendDec(path, i, 40);
            RtlInitUnicodeString(&link, path);
            setInterfaceState(&link, FALSE);
        }
        ZwClose(list);
    }
    KeSetEvent(&WhInterfaceLock, IO_NO_INCREMENT, FALSE);
}

static BOOLEAN guidSame(const GUID *a, const GUID *b) { return RtlCompareMemory(a, b, sizeof(GUID)) == sizeof(GUID); }

/* IoGetDeviceInterfaces: the \DosDevices\WDMIF<n> links of a category; with
 * started, without those whose arrival waits for their device's start. */
NTSTATUS WhListInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, BOOLEAN started, PWSTR *out)
{
    HANDLE list = openInterfaceList();
    WH_NODE *node = device ? WhNodeFromDevice(device) : NULL;
    WCHAR nodeName[48];
    PWSTR result;
    ULONG used = 0, index, all = interfaceCount, capacity;
    WCHAR target[160];
    *out = NULL;
    nodeName[0] = 0;
    if (device && !node) { if (list) ZwClose(list); return STATUS_INVALID_DEVICE_REQUEST; }
    if (node) { WhWcsCopy(nodeName, node->Name, 48); WhNodeRelease(node); }
    /* A link is its prefix, 17 characters, a number of at most 10 and its end;
     * interfaces registered from here on are not looked at. */
    capacity = all * 28 + 1;
    result = ExAllocatePool(PagedPool, capacity * 2);
    if (!result) { if (list) ZwClose(list); return STATUS_INSUFFICIENT_RESOURCES; }
    for (index = 0; list && index < all; ++index) {
        GUID g;
        ULONG enabled, n;
        WCHAR link[40];
        if (!interfaceEntry(list, index, &g, target, &enabled) || !guidSame(&g, category)) continue;
        if (!enabled && !(flags & 1 /* DEVICE_INTERFACE_INCLUDE_NONACTIVE */)) continue;
        if (device) {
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
    if (list) ZwClose(list);
    *out = result;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WhIoGetDeviceInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, PWSTR *out)
{
    return WhListInterfaces(category, device, flags, FALSE, out);
}

/* IoGetDeviceInterfaceAlias: the interface of another category on the same
 * device and reference string. */
NTSTATUS NTAPI WhIoGetDeviceInterfaceAlias(PUNICODE_STRING link, const GUID *category, PUNICODE_STRING alias)
{
    HANDLE list = openInterfaceList();
    WCHAR mine[160], target[160];
    ULONG index, i, enabled;
    GUID g;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    if (!list) return status;
    if (!link || !WhInterfaceNumber(link->Buffer, link->Length / 2, &index)) { ZwClose(list); return STATUS_INVALID_PARAMETER; }
    if (interfaceEntry(list, index, &g, mine, &enabled))
        for (i = 0; i < interfaceCount; ++i)
            if (interfaceEntry(list, i, &g, target, &enabled) && guidSame(&g, category) && !WhStrICmpW(mine, target)) {
                WCHAR name[40];
                WhWcsCopy(name, L"\\DosDevices\\WDMIF", 40);
                WhWcsAppendDec(name, i, 40);
                alias->Length = (USHORT)(WhWcsLen(name) * 2);
                alias->MaximumLength = alias->Length + 2;
                alias->Buffer = ExAllocatePool(PagedPool, alias->MaximumLength);
                if (!alias->Buffer) { status = STATUS_INSUFFICIENT_RESOURCES; break; }
                WhCopy(alias->Buffer, name, alias->MaximumLength);
                status = STATUS_SUCCESS;
                break;
            }
    ZwClose(list);
    return status;
}

/* IoOpenDeviceInterfaceRegistryKey: the "Device Parameters" key of the
 * interface's entry, made when it is not there. */
NTSTATUS NTAPI WhIoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    HANDLE list, entry;
    WCHAR number[12];
    ULONG index;
    NTSTATUS status;
    (void)access;                      /* the host's keys are opened for everything */
    if (!key || !link || !WhInterfaceNumber(link->Buffer, link->Length / 2, &index)) return STATUS_INVALID_PARAMETER;
    list = openInterfaceList();
    if (!list) return STATUS_OBJECT_NAME_NOT_FOUND;
    number[0] = 0;
    WhWcsAppendDec(number, index, 12);
    status = WhOpenKey(&entry, list, number, FALSE);
    ZwClose(list);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(key, entry, L"Device Parameters", TRUE);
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
    ULONG i, bytes = FIELD_OFFSET(CM_RESOURCE_LIST, List);
    PCM_FULL_RESOURCE_DESCRIPTOR full = list->List;
    for (i = 0; i < list->Count; ++i) {
        ULONG n = full->PartialResourceList.Count;
        ULONG b = FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors) +
                  n * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
        bytes += b;
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)full + b);
    }
    return bytes;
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
        full = (PCM_FULL_RESOURCE_DESCRIPTOR)d;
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

/* Copies the values and subkeys of one registry key into another. */
#define WH_COPY_BUFFER (sizeof(KEY_VALUE_FULL_INFORMATION) + 1024)
static void copyTree(HANDLE from, HANDLE to, ULONG depth)
{
    /* Pool, not stack: NT 3.1's 12 KB kernel stacks overflowed (double fault). */
    PUCHAR buffer = WhAlloc(PagedPool, WH_COPY_BUFFER);
    ULONG index, got;
    if (!buffer) return;
    for (index = 0;; ++index) {
        KEY_VALUE_FULL_INFORMATION *v = (KEY_VALUE_FULL_INFORMATION *)buffer;
        UNICODE_STRING name;
        if (!NT_SUCCESS(ZwEnumerateValueKey(from, index, KeyValueFullInformation, v, WH_COPY_BUFFER, &got))) break;
        name.Buffer = v->Name;
        name.Length = name.MaximumLength = (USHORT)v->NameLength;
        ZwSetValueKey(to, &name, 0, v->Type, (PUCHAR)v + v->DataOffset, v->DataLength);
    }
    for (index = 0; depth <= 4; ++index) {
        KEY_BASIC_INFORMATION *k = (KEY_BASIC_INFORMATION *)buffer;
        PWCHAR child = (PWCHAR)(buffer + WH_COPY_BUFFER - 160);
        HANDLE a, b;
        ULONG n;
        if (!NT_SUCCESS(ZwEnumerateKey(from, index, KeyBasicInformation, k, WH_COPY_BUFFER - 162, &got))) break;
        n = k->NameLength / 2u < 63 ? k->NameLength / 2u : 63;
        WhCopy(child, k->Name, n * 2);
        child[n] = 0;
        if (NT_SUCCESS(WhOpenKey(&a, from, child, FALSE))) {
            if (NT_SUCCESS(WhOpenKey(&b, to, child, TRUE))) { copyTree(a, b, depth + 1); ZwClose(b); }
            ZwClose(a);
        }
    }
    WhFree(buffer);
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

/* Copies a driver's INF settings for one of the device's IDs into its
 * driver key (PLUGPLAY_REGKEY_DRIVER) and hardware key. */
void WhApplyAddReg(WH_DRIVER *driver, WH_NODE *n, PCWSTR id)
{
    HANDLE source, target;
    if (!NT_SUCCESS(WhOpenAddReg(driver, id, NULL, &source))) return;
    ZwClose(source);
    if (!n->AddRegId[0] || n->AddRegDriver != n->Function) {
        WhWcsCopy(n->AddRegId, id, 96);
        n->AddRegDriver = driver;
    }
    if (NT_SUCCESS(WhOpenAddReg(driver, id, L"Driver", &source))) {
        if (NT_SUCCESS(WhOpenDeviceKey(n->Pdo, FALSE, KEY_ALL_ACCESS, &target))) { copyTree(source, target, 0); ZwClose(target); }
        ZwClose(source);
    }
    if (NT_SUCCESS(WhOpenAddReg(driver, id, L"Hardware", &source))) {
        if (NT_SUCCESS(WhOpenDeviceKey(n->Pdo, TRUE, KEY_ALL_ACCESS, &target))) { copyTree(source, target, 0); ZwClose(target); }
        ZwClose(source);
    }
    WhLog("host: INF settings of %S (%S) applied to node %u\n", id, driver->Service, n->Number);
}

/* Copies an interface's INF settings (FriendlyName, CLSID) into its entry. */
static void interfaceAddReg(WH_NODE *n, PCWSTR reference, HANDLE entry)
{
    WCHAR part[80];
    HANDLE source;
    if (!n->AddRegId[0] || !n->AddRegDriver || !reference || !*reference) return;
    WhWcsCopy(part, L"Interfaces\\", 80);
    WhWcsAppend(part, reference, 80);
    if (NT_SUCCESS(WhOpenAddReg(n->AddRegDriver, n->AddRegId, part, &source))) {
        copyTree(source, entry, 0);
        ZwClose(source);
    }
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
    return filter;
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
        WhNodeFromPdo(pdo);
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
    WH_PCI_WALK *walk = &pciWalk;
    WH_SCAN scan;
    WH_DRIVER *d;
    ULONG bus, functions, i;
    BOOLEAN any = FALSE;
    probeConfig();
    /* A driver whose entry point failed keeps its status (record 0035). */
    for (d = WhDrivers; d; d = d->Next) { if (d->Ready) d->Status = STATUS_SUCCESS; if (d->Ready && d->HardwareIds) any = TRUE; }
    if (!any) return STATUS_SUCCESS;
    if (legacyConfig && *processorCount != 1) {
        WhLog("host: no PCI handler on a multiprocessor HAL: PCI not scanned\n");
        return STATUS_NOT_SUPPORTED;
    }
    WhWinUsbRead(&scan.WinUsb);
    walkWinUsb = scan.WinUsb;
    scan.Found = 0;
    if (!walkDone)
        for (bus = 1; bus < 256 && !legacyConfig; ++bus) {
            ULONG id = 0;
            if (HalGetBusData(PCIConfiguration, bus, 0, &id, sizeof(id))) WhPciWalkAddBus(walk, bus);
        }
    WhPnpLock();
    walkMadeCount = 0;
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
    WhPnpUnlock();
    WhLog("host: PCI walk: %u bus(es), %u function(s), %u bridge(s), %u stack(s) started\n", walk->Count, functions,
          bridgeCount, scan.Found);
    return scan.Found ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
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
    return type == PCIConfiguration && route(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber) == WH_ROUTE_MECH1;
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
    if (!pciLegacyCall(type, bus, slot)) {
        WH_BUS_DATA_OFFSET read = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalGetBusDataByOffset");
        UCHAR all[256];
        ULONG got;
        if (read) return read(type, bus, slot, buffer, offset, length);
        if (offset >= sizeof(all)) return 0;
        if (offset + length > sizeof(all)) length = sizeof(all) - offset;
        got = HalGetBusData(type, bus, slot, all, offset + length);
        if (got <= offset) return got ? 2 : 0;
        WhCopy(buffer, all + offset, got - offset);
        return got - offset;
    }
    s.u.AsULONG = slot;
    configRead(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, &vendor, 0, 2);
    if (vendor == 0xffff) {
        if (offset == 0 && length >= 2) { *(PUSHORT)buffer = 0xffff; return 2; }
        return 0;
    }
    return configRead(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, buffer, offset, length);
}

ULONG NTAPI WhHalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    if (!pciLegacyCall(type, bus, slot)) return HalGetBusData(type, bus, slot, buffer, length);
    return WhHalGetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

ULONG NTAPI WhHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG length)
{
    PCI_SLOT_NUMBER s;
    if (!pciLegacyCall(type, bus, slot)) {
        WH_BUS_DATA_OFFSET write = (WH_BUS_DATA_OFFSET)WhSystemRoutine("HalSetBusDataByOffset");
        typedef ULONG (NTAPI *WH_SET_BUS_DATA)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG);
        WH_SET_BUS_DATA set;
        if (write) return write(type, bus, slot, buffer, offset, length);
        set = (WH_SET_BUS_DATA)WhSystemRoutine("HalSetBusData");
        /* A HAL with neither cannot be written through; offset 0 only. */
        return set && !offset ? set(type, bus, slot, buffer, length) : 0;
    }
    s.u.AsULONG = slot;
    return configWrite(bus, s.u.bits.DeviceNumber, s.u.bits.FunctionNumber, buffer, offset, length);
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

/* The location's configuration space one dword at a time, for WhPubBars. */
typedef struct WH_PUB_LOCATION {
    WH_PDO *Bridge;
    ULONG Grant, Bus, Device, Function;
} WH_PUB_LOCATION;

static ULONG pubConfig(WH_PUB_LOCATION *at, PVOID buffer, ULONG offset, ULONG length, BOOLEAN store)
{
    return publicationConfig(at->Bridge, at->Grant, at->Bus, at->Device, at->Function,
                             buffer, offset, length, store);
}

static int pubRead(void *context, WH_U32 offset, WH_U32 *value)
{
    ULONG v = 0;
    if (pubConfig(context, &v, offset, 4, FALSE) < 4) return 0;
    *value = v;
    return 1;
}

static int pubWrite(void *context, WH_U32 offset, WH_U32 value)
{
    ULONG v = value;
    return pubConfig(context, &v, offset, 4, TRUE) == 4;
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
    ULONG key = locationOf(r->Bus, r->Device, r->Function), why, count = 0, bytes = 0, numbers, flags, got;
    WH_PUB_FACTS f;
    WH_PUB_CONFIG config;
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
        config.Read = pubRead;
        config.Write = pubWrite;
        config.Context = &at;
        flags = WkCcSaveDisable();
        why = WhPubBars(&config, bars, &count);
        WkCcRestore(flags);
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
            pdo->Interfaces = 0;
            pdo->AddRegId[0] = 0;
            WhPnpSetStarted(pdo, FALSE);
        }
        WhPubKeyName(r->Bus, r->Device, r->Function, (WH_WCHAR *)pdo->InstanceId, 16);
        if (!NT_SUCCESS(translateInto(pdo, raw, &newRaw, &newCooked, &bytes))) why = WK_PCIPUB_WHY_NO_PDO;
    }
    if (why && device) {
        /* A new object whose publication failed goes, so that failures leave
         * no entry behind; its reservation is held until it has. */
        UNICODE_STRING link;
        RtlInitUnicodeString(&link, pdo->Link);
        IoDeleteSymbolicLink(&link);
        IoDeleteDevice(device);
        device = NULL;
        pdo = NULL;
    }
    /* Step (iii): the commit, or the reservation taken back. */
    KeAcquireSpinLock(&publicationLock, &old);
    if (fresh) {
        reserved[index] = FALSE;
        if (device) {
            pdos[index] = device;
            pdo->Pub.Queue = WH_PUB_QUEUE_PREPARING;
        }
    }
    if (!why) {
        oldRaw = pdo->Raw;
        oldCooked = pdo->Translated;
        pdo->Raw = newRaw;
        pdo->Translated = newCooked;
        pdo->ResourceBytes = bytes;
        pdo->Bridge = bridge;
        pdo->PublishedGrant = at.Grant;
        WhPubStep(&pdo->Pub, WH_PUB_COMMIT, &pubQueued);
        committed = TRUE;
    } else if (pdo && !fresh) WhPubStep(&pdo->Pub, WH_PUB_CANCEL, &pubQueued);
    {
        BOOLEAN res;
        LONG now = entryAt(key, &res);
        r->State = stateAt(now, res);
    }
    KeReleaseSpinLock(&publicationLock, old);
    if (!committed) {
        if (newRaw) ExFreePool(newRaw);
        if (newCooked) ExFreePool(newCooked);
    }
    if (oldRaw) ExFreePool(oldRaw);
    if (oldCooked) ExFreePool(oldCooked);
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

/* The grant keeps its original bridge identity even if the filter goes
 * away. Release needs only the grant id, so a removed bridge cannot strand
 * the route. CM serializes acquisition, publication and release. */
static BOOLEAN tunnelBusy(WH_PDO *bridge, ULONG numbers)
{
    ULONG i;
    for (i = 0; i < WH_MAX_PDOS; ++i) {
        WH_PDO *pdo;
        if (!pdos[i]) continue;
        pdo = pdos[i]->DeviceExtension;
        if (pdo != bridge && !pdo->UsbId && !pdo->UsbFunction &&
            WhTunnelContains(locationOf(bridge->Bus, bridge->Slot, bridge->Function), numbers,
                             locationOf(pdo->Bus, pdo->Slot, pdo->Function)) &&
            (pdo->Node || pdo->Pub.Queue || pdo->Self->AttachedDevice)) return TRUE;
    }
    return FALSE;
}

static NTSTATUS tunnelRequest(WH_PDO *bridge, WK_PCI_TUNNEL *r, ULONG length)
{
    ULONG numbers, identity, i, moved;
    NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
    KIRQL old;
    if (!r || length != sizeof(*r) || r->Size != length || r->Version != WK_PCI_TUNNEL_VERSION)
        return STATUS_INVALID_PARAMETER;
    r->Moved = 0;
    if (!mech1Works || bridge->Pub.Published) return STATUS_NOT_SUPPORTED;
    if (r->Operation == WK_PCI_TUNNEL_READ || r->Operation == WK_PCI_TUNNEL_WRITE) {
        BOOLEAN store = r->Operation == WK_PCI_TUNNEL_WRITE;
        if (r->Bus > 255 || r->Device > 31 || r->Function > 7 ||
            r->Offset >= 256 || !r->Length || r->Length > 256 - r->Offset ||
            (store && (r->Length != WhPciAccessWidth(r->Offset, r->Length))))
            return STATUS_INVALID_PARAMETER;
        status = tunnelAccess(bridge, r->Grant, locationOf(r->Bus, r->Device, r->Function),
                              r->Data, r->Offset, r->Length, store, &moved);
        r->Moved = moved;
        if (store && status != STATUS_NOT_FOUND)
            WhLog("host: PCI %u:%u.%u off=%x width=%u route=mech1 moved=%u status=%x\n",
                  r->Bus, r->Device, r->Function, r->Offset, r->Length, moved, status);
        return status;
    }
    KeAcquireSpinLock(&publicationLock, &old);
    if (r->Operation == WK_PCI_TUNNEL_ACQUIRE) {
        if ((bridge->Config[0x0e] & 0x7f) != 1) {
            KeReleaseSpinLock(&publicationLock, old);
            return STATUS_INVALID_DEVICE_REQUEST;
        }
        WhCopy(&identity, bridge->Config, 4);
        if (bridge->TunnelGrant) status = STATUS_DEVICE_BUSY;
        else if (tunnelRange(bridge, identity, &numbers)) {
            if (tunnelOverlaps(bridge, numbers) || tunnelBusy(bridge, numbers)) {
                KeReleaseSpinLock(&publicationLock, old);
                return STATUS_DEVICE_BUSY;
            }
            if (++nextTunnelGrant == 0) ++nextTunnelGrant;
            bridge->TunnelIdentity = identity;
            r->Grant = bridge->TunnelGrant = nextTunnelGrant;
            status = STATUS_SUCCESS;
        }
    } else if (r->Operation == WK_PCI_TUNNEL_RELEASE) {
        if (r->Grant && r->Grant == bridge->TunnelGrant) {
            status = STATUS_SUCCESS;
            for (i = 0; i < WH_MAX_PDOS; ++i) {
                WH_PDO *child;
                if (!pdos[i]) continue;
                child = pdos[i]->DeviceExtension;
                if (child->Bridge == bridge && child->PublishedGrant == r->Grant &&
                    WhPubState(&child->Pub) != WK_PCIPUB_GONE) {
                    status = STATUS_DEVICE_BUSY;
                    break;
                }
            }
            if (NT_SUCCESS(status)) bridge->TunnelGrant = 0;
        }
    } else status = STATUS_INVALID_PARAMETER;
    KeReleaseSpinLock(&publicationLock, old);
    return status;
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
    WhNodeFromPdo(pdo);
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
