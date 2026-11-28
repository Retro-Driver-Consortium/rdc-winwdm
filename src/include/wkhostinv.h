/*
 * Read-only inventory on \\.\WDMHOST (GENERIC_READ, no input).
 * Design record 0056 specifies negotiation, layout and evidence limits.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKHOSTINV_H
#define WINWDM_WKHOSTINV_H

#define WK_IOCTL_HOST_CONTROLLERS 0x00226430UL
#define WK_IOCTL_HOST_CONTROLLERS_V2 0x00226434UL
#define WK_HOST_INV_VERSION 1u
#define WK_HOST_INV_VERSION_2 2u
#define WK_HOST_INV_PREFIX_SIZE 32u
#define WK_HOST_INV_UNKNOWN 0xffffffffu

#define WK_HOST_INV_PCI_OVERFLOW 1u
#define WK_HOST_INV_PORT_RECORD_LOST 2u
#define WK_HOST_INV_DISK_LIMIT 4u

#define WK_HOST_USB_UNKNOWN 0u
#define WK_HOST_USB_UHCI 1u
#define WK_HOST_USB_OHCI 2u
#define WK_HOST_USB_EHCI 3u
#define WK_HOST_USB_XHCI 4u

#define WK_HOST_USB_UNCLAIMED 0u
#define WK_HOST_USB_ADDED 1u
#define WK_HOST_USB_STARTED 2u
#define WK_HOST_USB_STOPPED 3u
#define WK_HOST_USB_SURPRISE 4u
#define WK_HOST_USB_REMOVED 5u
#define WK_HOST_USB_FAILED 6u
#define WK_HOST_USB_NODRIVER 7u

/* All fields are little-endian 32-bit words. Array strides and the header
 * size include any appended fields. Size includes all complete arrays.
 * A successful short reply returns exactly the stable 32-byte prefix.
 * Probe with the largest header you know, then retry with Size bytes. */
typedef struct WK_HOST_INV_HEADER {
    unsigned int Size, Version, HeaderSize;
    unsigned int ControllerCount, ControllerSize, PortCount, PortSize;
    unsigned int Flags;
} WK_HOST_INV_HEADER;

typedef struct WK_HOST_INV_HEADER_V2 {
    WK_HOST_INV_HEADER Prefix;
    unsigned int DiskCount, DiskSize;
} WK_HOST_INV_HEADER_V2;

typedef struct WK_HOST_INV_CONTROLLER {
    unsigned int Node, Bus, Device, Function, VendorId, DeviceId;
    unsigned int BaseClass, SubClass, ProgIf, Kind, State;
} WK_HOST_INV_CONTROLLER;

typedef struct WK_HOST_INV_PORT {
    unsigned int ControllerNode, StorageNode, PortNumber;
    unsigned int PathId, TargetId, Lun, DiskNumber;
} WK_HOST_INV_PORT;

typedef struct WK_HOST_INV_DISK {
    unsigned int ControllerNode, StorageNode, PortNumber;
    unsigned int PathId, TargetId, Lun, DiskNumber;
} WK_HOST_INV_DISK;

typedef char WkHostInvV2Sizes[(sizeof(WK_HOST_INV_HEADER_V2) == 40 &&
                               sizeof(WK_HOST_INV_DISK) == 28) ? 1 : -1];

typedef char WkHostInvV1Sizes[(sizeof(WK_HOST_INV_HEADER) == WK_HOST_INV_PREFIX_SIZE &&
                               sizeof(WK_HOST_INV_CONTROLLER) == 44 &&
                               sizeof(WK_HOST_INV_PORT) == 28) ? 1 : -1];

#endif
