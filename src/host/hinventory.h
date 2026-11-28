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
    unsigned int headerSize, unsigned int controllers, unsigned int ports,
    unsigned int flags, unsigned int *written)
{
    WK_HOST_INV_HEADER header = {0};
    unsigned int size = headerSize, copySize, i;
    const unsigned char *encoded = (const unsigned char *)&header;
    unsigned char *bytes = buffer;
    *written = 0;
    if (capacity < WK_HOST_INV_PREFIX_SIZE) return WH_INV_REPLY_SMALL;
    if (!buffer || headerSize < sizeof(header) ||
        controllers > (WK_HOST_INV_UNKNOWN - size) / sizeof(WK_HOST_INV_CONTROLLER))
        return WH_INV_REPLY_INVALID;
    size += controllers * sizeof(WK_HOST_INV_CONTROLLER);
    if (ports > (WK_HOST_INV_UNKNOWN - size) / sizeof(WK_HOST_INV_PORT))
        return WH_INV_REPLY_INVALID;
    size += ports * sizeof(WK_HOST_INV_PORT);
    *written = capacity < size ? WK_HOST_INV_PREFIX_SIZE : size;
    for (i = 0; i < *written; ++i) bytes[i] = 0;
    header.Size = size;
    header.Version = WK_HOST_INV_VERSION;
    header.HeaderSize = headerSize;
    header.ControllerCount = controllers;
    header.ControllerSize = sizeof(WK_HOST_INV_CONTROLLER);
    header.PortCount = ports;
    header.PortSize = sizeof(WK_HOST_INV_PORT);
    header.Flags = flags;
    /* Copy only the stable prefix on a short reply, even if the header grows. */
    copySize = capacity < size ? WK_HOST_INV_PREFIX_SIZE : sizeof(header);
    for (i = 0; i < copySize; ++i) bytes[i] = encoded[i];
    return capacity < size ? WH_INV_REPLY_HEADER : WH_INV_REPLY_FULL;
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
