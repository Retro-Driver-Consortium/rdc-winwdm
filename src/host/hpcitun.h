/* The host's private PCI tunnel route. Included by hpnp.c and the
 * hosted integration test, which supplies the same kernel and PCI surface.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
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

/* The masked mechanism-1 paths run only on UP. They serialize with
 * all grant and PDO table changes without raising or lowering IRQL.
 * All configuration entry points are called at or below DISPATCH_LEVEL. */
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
    ULONG numbers, root, flags;
    NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
    *moved = 0;
    if (!mech1Works || !grant) return status;
    flags = WkCcSaveDisable();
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
    WkCcRestore(flags);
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

/* ACQUIRE runs only on UP, with interrupts masked for the same reason
 * as tunnelAccess. The output grant is copied out by tunnelRequest. */
static NTSTATUS tunnelAcquire(WH_PDO *bridge, ULONG *grant)
{
    ULONG flags, identity, numbers;
    NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
    if (!mech1Works) return STATUS_NOT_SUPPORTED;
    flags = WkCcSaveDisable();
    if (bridge->Pub.Published) status = STATUS_NOT_SUPPORTED;
    else if ((bridge->Config[0x0e] & 0x7f) != 1) status = STATUS_INVALID_DEVICE_REQUEST;
    else if (bridge->TunnelGrant) status = STATUS_DEVICE_BUSY;
    else {
        WhCopy(&identity, bridge->Config, 4);
        if (tunnelRange(bridge, identity, &numbers)) {
            if (tunnelOverlaps(bridge, numbers) || tunnelBusy(bridge, numbers))
                status = STATUS_DEVICE_BUSY;
            else {
                if (++nextTunnelGrant == 0) ++nextTunnelGrant;
                bridge->TunnelIdentity = identity;
                *grant = bridge->TunnelGrant = nextTunnelGrant;
                status = STATUS_SUCCESS;
            }
        }
    }
    WkCcRestore(flags);
    return status;
}

static NTSTATUS tunnelRelease(WH_PDO *bridge, ULONG grant)
{
    ULONG i;
    NTSTATUS status = STATUS_INVALID_DEVICE_STATE;
    KIRQL old;
    KeAcquireSpinLock(&publicationLock, &old);
    if (grant && grant == bridge->TunnelGrant) {
        status = STATUS_SUCCESS;
        for (i = 0; i < WH_MAX_PDOS; ++i) {
            WH_PDO *child;
            if (!pdos[i]) continue;
            child = pdos[i]->DeviceExtension;
            if (child->Bridge == bridge && child->PublishedGrant == grant &&
                WhPubState(&child->Pub) != WK_PCIPUB_GONE) {
                status = STATUS_DEVICE_BUSY;
                break;
            }
        }
        if (NT_SUCCESS(status)) bridge->TunnelGrant = 0;
    }
    KeReleaseSpinLock(&publicationLock, old);
    return status;
}

static NTSTATUS tunnelRequest(WH_PDO *bridge, WK_PCI_TUNNEL *caller, ULONG length)
{
    WK_PCI_TUNNEL r;
    ULONG grant, moved;
    BOOLEAN store;
    NTSTATUS status;
    if (!caller || length != sizeof(r)) return STATUS_INVALID_PARAMETER;
    WhCopy(&r, caller, sizeof(r));
    if (r.Size != length || r.Version != WK_PCI_TUNNEL_VERSION)
        return STATUS_INVALID_PARAMETER;
    caller->Moved = 0;
    if (r.Operation == WK_PCI_TUNNEL_RELEASE) return tunnelRelease(bridge, r.Grant);
    if (r.Operation == WK_PCI_TUNNEL_ACQUIRE) {
        grant = 0;
        status = tunnelAcquire(bridge, &grant);
        caller->Grant = grant;
        return status;
    }
    if (r.Operation != WK_PCI_TUNNEL_READ && r.Operation != WK_PCI_TUNNEL_WRITE)
        return STATUS_INVALID_PARAMETER;
    store = r.Operation == WK_PCI_TUNNEL_WRITE;
    if (r.Bus > 255 || r.Device > 31 || r.Function > 7 ||
        r.Offset >= 256 || !r.Length || r.Length > 256 - r.Offset ||
        (store && r.Length != WhPciAccessWidth(r.Offset, r.Length)))
        return STATUS_INVALID_PARAMETER;
    status = tunnelAccess(bridge, r.Grant, locationOf(r.Bus, r.Device, r.Function),
                          r.Data, r.Offset, r.Length, store, &moved);
    if (!store && moved) WhCopy(caller->Data, r.Data, moved);
    caller->Moved = moved;
    if (store)
        WhLog("host: PCI %u:%u.%u off=%x width=%u route=mech1 moved=%u status=%x\n",
              r.Bus, r.Device, r.Function, r.Offset, r.Length, moved, status);
    return status;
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

static ULONG pubBars(WH_PUB_LOCATION *at, WH_PUB_BAR *bars, WH_U32 *count)
{
    WH_PUB_CONFIG config;
    ULONG flags, why;
    config.Read = pubRead;
    config.Write = pubWrite;
    config.Context = at;
    flags = WkCcSaveDisable();
    why = WhPubBars(&config, bars, count);
    WkCcRestore(flags);
    return why;
}

/* Called with the publication lock held, before an entry can be made
 * visible. Release shares that lock and can win during preparation. */
static ULONG commitPublication(WH_PUB_LOCATION *at, WH_PDO *pdo, BOOLEAN fresh,
                               PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST cooked, ULONG bytes)
{
    if (at->Bridge->TunnelGrant != at->Grant) return WK_PCIPUB_WHY_BRIDGE;
    if (fresh) {
        pdos[pdo->Index] = pdo->Self;
        reserved[pdo->Index] = FALSE;
        pdo->Pub.Queue = WH_PUB_QUEUE_PREPARING;
    }
    pdo->Raw = raw;
    pdo->Translated = cooked;
    pdo->ResourceBytes = bytes;
    pdo->Bridge = at->Bridge;
    pdo->PublishedGrant = at->Grant;
    WhPubStep(&pdo->Pub, WH_PUB_COMMIT, &pubQueued);
    return 0;
}
