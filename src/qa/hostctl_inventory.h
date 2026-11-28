/* Read and format the public controller inventory for HOSTCTL.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_INVENTORY_H
#define HOSTCTL_INVENTORY_H

/* The caller supplies the stream declarations from its runtime. */
#include "../include/wkhostinv.h"

enum { HC_INV_BAD, HC_INV_RETRY, HC_INV_FULL };

/* DeviceIoControl maps the v1 driver's STATUS_INVALID_DEVICE_REQUEST
 * to ERROR_INVALID_FUNCTION. ERROR_NOT_SUPPORTED is also a refusal. */
enum { HC_INV_INVALID_FUNCTION = 1, HC_INV_NOT_SUPPORTED = 50 };

typedef unsigned long (*HC_INV_QUERY)(void *context, unsigned long code,
    void *buffer, unsigned long capacity, unsigned long *received);

static unsigned long hcInventoryQuery(HC_INV_QUERY query, void *context, unsigned long *code,
    void *buffer, unsigned long capacity, unsigned long *received)
{
    unsigned long error = query(context, *code, buffer, capacity, received);
    if (*code == WK_IOCTL_HOST_CONTROLLERS_V2 && (error == HC_INV_INVALID_FUNCTION || error == HC_INV_NOT_SUPPORTED)) {
        *code = WK_IOCTL_HOST_CONTROLLERS;
        error = query(context, *code, buffer, capacity, received);
    }
    return error;
}

static int hcInventoryCheck(const WK_HOST_INV_HEADER *h, unsigned int received, unsigned int capacity)
{
    unsigned int rest, minimum;
    if (received < WK_HOST_INV_PREFIX_SIZE || received > capacity) return HC_INV_BAD;
    if (h->Version == WK_HOST_INV_VERSION_2) minimum = sizeof(WK_HOST_INV_HEADER_V2);
    else if (h->Version == WK_HOST_INV_VERSION) minimum = WK_HOST_INV_PREFIX_SIZE;
    else return HC_INV_BAD;
    if (h->HeaderSize < minimum || h->ControllerSize < sizeof(WK_HOST_INV_CONTROLLER) ||
        h->PortSize < sizeof(WK_HOST_INV_PORT) || ((h->HeaderSize | h->ControllerSize | h->PortSize) & 3) ||
        h->Size < h->HeaderSize) return HC_INV_BAD;
    rest = h->Size - h->HeaderSize;
    if (h->ControllerCount > rest / h->ControllerSize) return HC_INV_BAD;
    rest -= h->ControllerCount * h->ControllerSize;
    if (h->PortCount > rest / h->PortSize) return HC_INV_BAD;
    rest -= h->PortCount * h->PortSize;
    if (h->Version == WK_HOST_INV_VERSION && rest) return HC_INV_BAD;
    if (received != h->Size) {
        if (h->Size > capacity && received == WK_HOST_INV_PREFIX_SIZE) return HC_INV_RETRY;
        return HC_INV_BAD;
    }
    if (h->Version == WK_HOST_INV_VERSION_2) {
        const WK_HOST_INV_HEADER_V2 *v2 = (const WK_HOST_INV_HEADER_V2 *)h;
        if (v2->DiskSize < sizeof(WK_HOST_INV_DISK) || (v2->DiskSize & 3) ||
            rest % v2->DiskSize || rest / v2->DiskSize != v2->DiskCount) return HC_INV_BAD;
    }
    return HC_INV_FULL;
}

#define HC_INV_LINE 256

static int hcInventoryHeaderLine(char *line, const WK_HOST_INV_HEADER *h, int machine)
{
    if (h->Version == WK_HOST_INV_VERSION_2) {
        const WK_HOST_INV_HEADER_V2 *v2 = (const WK_HOST_INV_HEADER_V2 *)h;
        if (machine)
            return sprintf(line, "H\t%u\t%u\t%u\t%u\t%u\n",
                           h->Version, h->Flags, h->ControllerCount, h->PortCount, v2->DiskCount);
        return sprintf(line, "USB controllers: %u, SCSI ports: %u, disks: %u, inventory flags: 0x%x\n",
                       h->ControllerCount, h->PortCount, v2->DiskCount, h->Flags);
    }
    if (machine)
        return sprintf(line, "H\t%u\t%u\t%u\t%u\n", h->Version, h->Flags, h->ControllerCount, h->PortCount);
    return sprintf(line, "USB controllers: %u, SCSI ports: %u, inventory flags: 0x%x\n",
                   h->ControllerCount, h->PortCount, h->Flags);
}

static int hcInventoryControllerLine(char *line, const WK_HOST_INV_CONTROLLER *c, int machine)
{
    static const char *const kinds[] = { "unknown", "UHCI", "OHCI", "EHCI", "xHCI" };
    static const char *const states[] = { "unclaimed", "added", "started", "stopped",
                                        "surprise-removed", "removed", "failed", "no driver" };
    char number[16];
    const char *node = "unknown";
    if (machine)
        return sprintf(line, "C\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n",
                       c->Node, c->Bus, c->Device, c->Function, c->VendorId, c->DeviceId,
                       c->BaseClass, c->SubClass, c->ProgIf, c->Kind, c->State);
    if (c->Node != WK_HOST_INV_UNKNOWN) {
        sprintf(number, "%u", c->Node);
        node = number;
    }
    return sprintf(line, "PCI %u:%u.%u %04x:%04x class %02x%02x%02x %s, %s, node %s\n",
                   c->Bus, c->Device, c->Function, c->VendorId, c->DeviceId,
                   c->BaseClass, c->SubClass, c->ProgIf,
                   c->Kind < sizeof(kinds) / sizeof(kinds[0]) ? kinds[c->Kind] : "unknown",
                   c->State < sizeof(states) / sizeof(states[0]) ? states[c->State] : "unknown",
                   node);
}

static int hcInventoryPortLine(char *line, const WK_HOST_INV_PORT *p, int machine)
{
    if (machine)
        return sprintf(line, "P\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", p->ControllerNode, p->StorageNode,
                       p->PortNumber, p->PathId, p->TargetId, p->Lun, p->DiskNumber);
    if (p->ControllerNode == WK_HOST_INV_UNKNOWN)
        return sprintf(line, "\\Device\\ScsiPort%u: controller association unavailable\n", p->PortNumber);
    return sprintf(line, "\\Device\\ScsiPort%u: created by storage node %u under controller node %u\n",
                   p->PortNumber, p->StorageNode, p->ControllerNode);
}

static int hcInventoryDiskLine(char *line, const WK_HOST_INV_DISK *d, int machine)
{
    if (machine)
        return sprintf(line, "D\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n", d->ControllerNode, d->StorageNode,
                       d->PortNumber, d->PathId, d->TargetId, d->Lun, d->DiskNumber);
    return sprintf(line, "\\Device\\Harddisk%u: SCSI port %u, path %u, target %u, LUN %u, storage node %u, controller node %u\n",
                   d->DiskNumber, d->PortNumber, d->PathId, d->TargetId, d->Lun,
                   d->StorageNode, d->ControllerNode);
}

static int hcInventoryPrint(FILE *out, const WK_HOST_INV_HEADER *h, int machine)
{
    const unsigned char *row = (const unsigned char *)h + h->HeaderSize;
    unsigned int i, length;
    char line[HC_INV_LINE];
    length = hcInventoryHeaderLine(line, h, machine);
    if (fwrite(line, 1, length, out) != length) return 0;
    for (i = 0; i < h->ControllerCount; ++i, row += h->ControllerSize) {
        length = hcInventoryControllerLine(line, (const WK_HOST_INV_CONTROLLER *)row, machine);
        if (fwrite(line, 1, length, out) != length) return 0;
    }
    for (i = 0; i < h->PortCount; ++i, row += h->PortSize) {
        length = hcInventoryPortLine(line, (const WK_HOST_INV_PORT *)row, machine);
        if (fwrite(line, 1, length, out) != length) return 0;
    }
    if (h->Version == WK_HOST_INV_VERSION_2) {
        const WK_HOST_INV_HEADER_V2 *v2 = (const WK_HOST_INV_HEADER_V2 *)h;
        for (i = 0; i < v2->DiskCount; ++i, row += v2->DiskSize) {
            length = hcInventoryDiskLine(line, (const WK_HOST_INV_DISK *)row, machine);
            if (fwrite(line, 1, length, out) != length) return 0;
        }
    }
    return fflush(out) == 0;
}

#endif
