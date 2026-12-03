/* Snapshot encoding shared by WDMHOST and its host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HINVENTORY_H
#define WINWDM_HINVENTORY_H

#include "../include/wkhostinv.h"

enum { WH_INV_REPLY_SMALL, WH_INV_REPLY_INVALID, WH_INV_REPLY_HEADER, WH_INV_REPLY_FULL };

static __inline int WhInventoryReply(void *buffer, unsigned int capacity,
    unsigned int headerSize, int v2, unsigned int controllers, unsigned int ports,
    unsigned int flags, unsigned int disks, unsigned int *written)
{
    WK_HOST_INV_HEADER_V2 header = {0};
    unsigned int size = headerSize, copySize, i;
    const unsigned char *encoded = (const unsigned char *)&header;
    unsigned char *bytes = buffer;
    *written = 0;
    if (capacity < WK_HOST_INV_PREFIX_SIZE) return WH_INV_REPLY_SMALL;
    if (!buffer || headerSize < (v2 ? sizeof(header) : sizeof(header.Prefix)) || (!v2 && disks) ||
        controllers > (WK_HOST_INV_UNKNOWN - size) / sizeof(WK_HOST_INV_CONTROLLER))
        return WH_INV_REPLY_INVALID;
    size += controllers * sizeof(WK_HOST_INV_CONTROLLER);
    if (ports > (WK_HOST_INV_UNKNOWN - size) / sizeof(WK_HOST_INV_PORT))
        return WH_INV_REPLY_INVALID;
    size += ports * sizeof(WK_HOST_INV_PORT);
    if (disks > (WK_HOST_INV_UNKNOWN - size) / sizeof(WK_HOST_INV_DISK))
        return WH_INV_REPLY_INVALID;
    size += disks * sizeof(WK_HOST_INV_DISK);
    *written = capacity < size ? WK_HOST_INV_PREFIX_SIZE : size;
    for (i = 0; i < *written; ++i) bytes[i] = 0;
    header.Prefix.Size = size;
    header.Prefix.Version = v2 ? WK_HOST_INV_VERSION_2 : WK_HOST_INV_VERSION;
    header.Prefix.HeaderSize = headerSize;
    header.Prefix.ControllerCount = controllers;
    header.Prefix.ControllerSize = sizeof(WK_HOST_INV_CONTROLLER);
    header.Prefix.PortCount = ports;
    header.Prefix.PortSize = sizeof(WK_HOST_INV_PORT);
    header.Prefix.Flags = flags;
    header.DiskCount = disks;
    header.DiskSize = sizeof(WK_HOST_INV_DISK);
    /* Copy only the stable prefix on a short reply, even if the header grows. */
    copySize = capacity < size ? WK_HOST_INV_PREFIX_SIZE : (v2 ? sizeof(header) : sizeof(header.Prefix));
    for (i = 0; i < copySize; ++i) bytes[i] = encoded[i];
    return capacity < size ? WH_INV_REPLY_HEADER : WH_INV_REPLY_FULL;
}

#define WH_INV_ADDRESS_PORTS 256u
#define WH_INV_DISK_MAX 256u
#define WH_INV_UNIT_MAX 256u

typedef struct WH_INV_SUMMARY {
    unsigned int Last[3];
    int Seen;
} WH_INV_SUMMARY;

static __inline int WhInventorySummaryChanged(WH_INV_SUMMARY *summary,
    unsigned int first, unsigned int second, unsigned int third)
{
    if (summary->Seen && summary->Last[0] == first &&
        summary->Last[1] == second && summary->Last[2] == third) return 0;
    summary->Last[0] = first;
    summary->Last[1] = second;
    summary->Last[2] = third;
    summary->Seen = 1;
    return 1;
}

static __inline int WhInventoryDiskClassAlias(const unsigned short *name, unsigned int chars)
{
    static const char prefix[] = "\\driver\\rdcusbdiskclassalias";
    unsigned int i, number = 0, digits;
    const unsigned int prefixChars = sizeof(prefix) - 1;

    if (!name || chars < prefixChars || chars > prefixChars + 10) return 0;
    for (i = 0; i < prefixChars; ++i) {
        unsigned int ch = name[i];
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != (unsigned char)prefix[i]) return 0;
    }
    digits = chars - prefixChars;
    if (!digits) return 1;
    if (name[i] == '0') return 0;
    for (; i < chars; ++i) {
        unsigned int digit = (unsigned int)name[i] - '0';
        if (digit > 9 || number > (0xffffffffu - digit) / 10) return 0;
        number = number * 10 + digit;
    }
    return 1;
}

typedef struct WH_INV_REGISTRATION {
    const void *Port;
    unsigned int Node;
    unsigned char Path, Target, Lun;
} WH_INV_REGISTRATION;

enum { WH_INV_UNIT_OK, WH_INV_UNIT_INVALID, WH_INV_UNIT_FULL };

static __inline int WhInventoryPortAvailable(unsigned int port, const unsigned char *retired)
{
    return port < WH_INV_ADDRESS_PORTS && !retired[port];
}

static __inline int WhInventorySharePort(unsigned char *dedicated, unsigned int *changes)
{
    if (!dedicated) return 0;
    if (*dedicated) {
        *dedicated = 0;
        ++*changes;
    }
    return 1;
}

static __inline int WhInventoryUpdateUnit(WH_INV_REGISTRATION *units,
    const void *port, unsigned char *dedicated, unsigned int node,
    const void *function, const void *attached, const void *portDriver, const void *functionDriver,
    unsigned char path, unsigned char target, unsigned char lun, int publish, unsigned int *changes)
{
    WH_INV_REGISTRATION *freeEntry = 0;
    unsigned int i;

    if (!port || !function || function != attached || portDriver != functionDriver ||
        !WhInventorySharePort(dedicated, changes)) return WH_INV_UNIT_INVALID;

    for (i = 0; i < WH_INV_UNIT_MAX; ++i) {
        WH_INV_REGISTRATION *unit = &units[i];
        if (!unit->Port && !freeEntry) freeEntry = unit;
        if (unit->Port == port && unit->Node == node && unit->Path == path &&
            unit->Target == target && unit->Lun == lun) {
            if (!publish) {
                unit->Port = 0;
                ++*changes;
            }
            return WH_INV_UNIT_OK;
        }
    }
    if (!publish) return WH_INV_UNIT_OK;
    if (!freeEntry) return WH_INV_UNIT_FULL;
    freeEntry->Port = port;
    freeEntry->Node = node;
    freeEntry->Path = path;
    freeEntry->Target = target;
    freeEntry->Lun = lun;
    ++*changes;
    return WH_INV_UNIT_OK;
}

static __inline unsigned int WhInventoryRetirePort(WH_INV_REGISTRATION *units,
    const void *port, unsigned int number, unsigned char *retired)
{
    unsigned int i, changes = 0;
    if (number >= WH_INV_ADDRESS_PORTS) return 0;
    retired[number] = 1;
    for (i = 0; i < WH_INV_UNIT_MAX; ++i)
        if (units[i].Port == port) {
            units[i].Port = 0;
            ++changes;
        }
    return changes;
}

static __inline unsigned int WhInventoryRemoveNodeUnits(WH_INV_REGISTRATION *units, unsigned int node)
{
    unsigned int i, changes = 0;
    for (i = 0; i < WH_INV_UNIT_MAX; ++i)
        if (units[i].Port && units[i].Node == node) {
            units[i].Port = 0;
            ++changes;
        }
    return changes;
}

typedef struct WH_INV_ORIGIN {
    unsigned int ControllerNode, StorageNode, Count;
} WH_INV_ORIGIN;

static __inline void WhInventoryOrigin(WH_INV_ORIGIN *origin, unsigned int controller,
    unsigned int storage)
{
    if (!origin->Count) {
        origin->ControllerNode = controller;
        origin->StorageNode = storage;
    }
    origin->Count = 1 + (origin->Count != 0);
}

static __inline int WhInventoryKnownOrigin(const WH_INV_ORIGIN *origin)
{
    return origin->Count == 1 && origin->ControllerNode != WK_HOST_INV_UNKNOWN &&
        origin->StorageNode != WK_HOST_INV_UNKNOWN;
}

static __inline void WhInventoryPortOrigin(WH_INV_ORIGIN *origin, unsigned int controller,
    unsigned int storage, int dedicated)
{
    if (!dedicated) controller = storage = WK_HOST_INV_UNKNOWN;
    WhInventoryOrigin(origin, controller, storage);
}

/* Reserve the entire address when two native disk objects claim it. */
static __inline unsigned int WhInventoryUniqueDisks(WK_HOST_INV_DISK *disks, unsigned int count)
{
    unsigned char duplicate[WH_INV_DISK_MAX] = {0};
    unsigned int i, j, kept = 0;
    if (count > WH_INV_DISK_MAX) return 0;
    for (i = 0; i < count; ++i)
        for (j = i + 1; j < count; ++j)
            if (disks[i].PortNumber == disks[j].PortNumber && disks[i].PathId == disks[j].PathId &&
                disks[i].TargetId == disks[j].TargetId && disks[i].Lun == disks[j].Lun)
                duplicate[i] = duplicate[j] = 1;
    for (i = 0; i < count; ++i)
        if (!duplicate[i]) disks[kept++] = disks[i];
    return kept;
}

typedef struct WH_INV_UNIT {
    unsigned int Port, Path, Target, Lun, Controller, Storage;
} WH_INV_UNIT;

typedef struct WH_INV_STORAGE {
    WH_INV_ORIGIN Ports[WH_INV_ADDRESS_PORTS];
    WH_INV_UNIT Units[WH_INV_UNIT_MAX];
    unsigned int Count;
} WH_INV_STORAGE;

static __inline WH_INV_ORIGIN WhInventoryDiskOrigin(const WK_HOST_INV_DISK *disk,
    const WH_INV_STORAGE *storage, int unitsStable)
{
    WH_INV_ORIGIN origin = {0};
    unsigned int i;
    if (disk->PortNumber >= WH_INV_ADDRESS_PORTS || storage->Ports[disk->PortNumber].Count != 1)
        return origin;
    if (WhInventoryKnownOrigin(&storage->Ports[disk->PortNumber]))
        return storage->Ports[disk->PortNumber];
    if (!unitsStable) return origin;
    for (i = 0; i < storage->Count; ++i) {
        const WH_INV_UNIT *unit = &storage->Units[i];
        if (unit->Port == disk->PortNumber && unit->Path == disk->PathId &&
            unit->Target == disk->TargetId && unit->Lun == disk->Lun)
            WhInventoryOrigin(&origin, unit->Controller, unit->Storage);
    }
    return origin;
}

static __inline unsigned int WhInventoryBindDisks(WK_HOST_INV_DISK *disks, unsigned int count,
    const WH_INV_STORAGE *before, const WH_INV_STORAGE *after, int unitsStable)
{
    unsigned int i, kept = 0;
    if (count > WH_INV_DISK_MAX) return 0;
    for (i = 0; i < count; ++i) {
        WH_INV_ORIGIN a = WhInventoryDiskOrigin(&disks[i], before, unitsStable);
        WH_INV_ORIGIN b = WhInventoryDiskOrigin(&disks[i], after, unitsStable);
        if (!WhInventoryKnownOrigin(&a) || !WhInventoryKnownOrigin(&b) ||
            a.ControllerNode != b.ControllerNode || a.StorageNode != b.StorageNode) continue;
        disks[i].ControllerNode = b.ControllerNode;
        disks[i].StorageNode = b.StorageNode;
        disks[kept++] = disks[i];
    }
    return kept;
}

static __inline unsigned int WhInventoryPortNumber(const unsigned short *suffix)
{
    unsigned int number = 0, digit;
    if (!suffix || !*suffix || (*suffix == '0' && suffix[1])) return WK_HOST_INV_UNKNOWN;
    for (; *suffix; ++suffix) {
        digit = (unsigned int)*suffix - '0';
        if (digit > 9 || number > (WK_HOST_INV_UNKNOWN - digit) / 10)
            return WK_HOST_INV_UNKNOWN;
        number = number * 10 + digit;
    }
    return number;
}

static __inline int WhInventoryIsUsb(const unsigned char *config)
{
    return config[0x0b] == 0x0c && config[0x0a] == 0x03;
}

static __inline void WhInventoryController(WK_HOST_INV_CONTROLLER *row, unsigned int location,
    const unsigned char *config, unsigned int node, unsigned int state)
{
    row->Node = node;
    row->Bus = location >> 8;
    row->Device = (location >> 3) & 31;
    row->Function = location & 7;
    row->VendorId = config[0] | (unsigned int)config[1] << 8;
    row->DeviceId = config[2] | (unsigned int)config[3] << 8;
    row->BaseClass = config[0x0b];
    row->SubClass = config[0x0a];
    row->ProgIf = config[0x09];
    switch (row->ProgIf) {
    case 0x00: row->Kind = WK_HOST_USB_UHCI; break;
    case 0x10: row->Kind = WK_HOST_USB_OHCI; break;
    case 0x20: row->Kind = WK_HOST_USB_EHCI; break;
    case 0x30: row->Kind = WK_HOST_USB_XHCI; break;
    default: row->Kind = WK_HOST_USB_UNKNOWN; break;
    }
    row->State = state;
}

/* The PDO cache can change even while the topology is locked. Sample its
 * class once and stage the encoded row before sizing the reply. */
static __inline int WhInventoryCapture(WK_HOST_INV_CONTROLLER *snapshot, unsigned int limit,
    unsigned int *count, unsigned int location, const volatile unsigned char *config,
    unsigned int node, unsigned int state)
{
    unsigned char identity[12];
    unsigned int i;
    identity[0x0b] = config[0x0b];
    identity[0x0a] = config[0x0a];
    if (!WhInventoryIsUsb(identity)) return 1;
    if (*count >= limit) return 0;
    for (i = 0; i < 4; ++i) identity[i] = config[i];
    identity[0x09] = config[0x09];
    WhInventoryController(&snapshot[*count], location, identity, node, state);
    ++*count;
    return 1;
}

static __inline int WhInventoryFill(WK_HOST_INV_CONTROLLER *rows, unsigned int limit,
    const WK_HOST_INV_CONTROLLER *snapshot, unsigned int count)
{
    unsigned int i;
    if (count > limit) return 0;
    for (i = 0; i < count; ++i) rows[i] = snapshot[i];
    return 1;
}

static __inline int WhInventoryHasNode(const WK_HOST_INV_CONTROLLER *snapshot,
    unsigned int count, unsigned int node)
{
    unsigned int i;
    for (i = 0; i < count; ++i)
        if (snapshot[i].Node == node) return 1;
    return 0;
}

#endif
