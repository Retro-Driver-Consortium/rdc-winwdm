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

static int hcInventoryCheck(const WK_HOST_INV_HEADER *h, unsigned int received, unsigned int capacity)
{
    unsigned int rest;
    if (received < WK_HOST_INV_PREFIX_SIZE || received > capacity || h->Version != WK_HOST_INV_VERSION ||
        h->HeaderSize < WK_HOST_INV_PREFIX_SIZE || h->ControllerSize < sizeof(WK_HOST_INV_CONTROLLER) ||
        h->PortSize < sizeof(WK_HOST_INV_PORT) || ((h->HeaderSize | h->ControllerSize | h->PortSize) & 3) ||
        h->Size < h->HeaderSize) return HC_INV_BAD;
    rest = h->Size - h->HeaderSize;
    if (h->ControllerCount > rest / h->ControllerSize) return HC_INV_BAD;
    rest -= h->ControllerCount * h->ControllerSize;
    if (rest % h->PortSize || rest / h->PortSize != h->PortCount) return HC_INV_BAD;
    if (received == h->Size) return HC_INV_FULL;
    if (h->Size > capacity && received == WK_HOST_INV_PREFIX_SIZE)
        return HC_INV_RETRY;
    return HC_INV_BAD;
}

#define HC_INV_LINE 256

static int hcInventoryHeaderLine(char *line, const WK_HOST_INV_HEADER *h, int machine)
{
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
    return fflush(out) == 0;
}

#endif
