/*
 * The requests by which a filter on a PCI-to-PCI bridge's host PDO hands the
 * driver host (WDMHOST.SYS, NT 3.1 to 4.0) a function it has placed behind
 * the bridge, and takes it back (design record 0037, section 3.2; asked by
 * rdc-usb-windows' design record 0066, section 5.6, as W1, and agreed with
 * it). Sent down to the bridge's host PDO as IRP_MJ_INTERNAL_DEVICE_CONTROL
 * at PASSIVE_LEVEL; the buffer is Parameters.DeviceIoControl.Type3InputBuffer,
 * InputBufferLength its size, read and written in place. No request waits for
 * the host's PnP lock: what changes the device tree is done later by the
 * host's PnP work, and the query says how far it has got.
 *
 * Any other host PDO, and a host from before these requests, answers them
 * STATUS_INVALID_DEVICE_REQUEST.
 *
 * Plain C with no kernel type, so that the host and its host tests share it
 * (qa/htree_test.c); every field is 32 bits on each compiler.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKPCIPUB_H
#define WINWDM_WKPCIPUB_H

/* CTL_CODE(FILE_DEVICE_BUS_EXTENDER (2Ah), function, METHOD_NEITHER,
 * FILE_ANY_ACCESS). */
#define WK_IOCTL_PCI_PUBLISH  0x002A2283UL   /* function 8A0h */
#define WK_IOCTL_PCI_WITHDRAW 0x002A2287UL   /* function 8A1h */
#define WK_IOCTL_PCI_QUERY    0x002A228BUL   /* function 8A2h */

/* Private tunnel route on the walked bridge PDO, at PASSIVE_LEVEL.
 * Acquire returns a grant id. Access and Release require that id. */
#define WK_IOCTL_PCI_TUNNEL   0x002A228FUL   /* function 8A3h */
#define WK_PCI_TUNNEL_VERSION 1u
#define WK_PCI_TUNNEL_ACQUIRE 1u
#define WK_PCI_TUNNEL_RELEASE 2u
#define WK_PCI_TUNNEL_READ    3u
#define WK_PCI_TUNNEL_WRITE   4u

typedef struct WK_PCI_TUNNEL {
    unsigned int Size, Version, Operation, Grant;
    unsigned int Bus, Device, Function, Offset, Length, Moved;
    unsigned char Data[256];
} WK_PCI_TUNNEL;

#define WK_PCIPUB_VERSION 1u

typedef struct WK_PCI_PUBLICATION {
    unsigned int Size;                 /* in: sizeof (32) */
    unsigned int Version;              /* in: WK_PCIPUB_VERSION */
    unsigned int Bus, Device, Function;   /* in: the function's location */
    unsigned int Identity;             /* in, publish: configuration dword 0 (vendor | device << 16) */
    unsigned int State;                /* out: WK_PCIPUB_ after the request */
    unsigned int Reason;               /* out: WK_PCIPUB_WHY_ where refused (BAR index in bits 16 to 23), else 0 */
} WK_PCI_PUBLICATION;

/* State: what the host has at the location. */
#define WK_PCIPUB_NONE        0u       /* no PDO there */
#define WK_PCIPUB_QUEUED      1u       /* a publication accepted, its node not made yet */
#define WK_PCIPUB_PRESENT     2u       /* a node there, whatever its state (the walk's own too) */
#define WK_PCIPUB_WITHDRAWING 3u       /* a withdrawal accepted, its node not removed yet */
#define WK_PCIPUB_GONE        4u       /* published there before, no node now */

/* Reason: why a request was refused. */
#define WK_PCIPUB_WHY_LAYOUT        1u   /* buffer, length, Size, Version or location: STATUS_INVALID_PARAMETER */
#define WK_PCIPUB_WHY_BRIDGE        2u   /* the bridge's node is not started: STATUS_INVALID_DEVICE_STATE */
#define WK_PCIPUB_WHY_RANGE         3u   /* the bus is outside the bridge's secondary to subordinate: STATUS_INVALID_DEVICE_STATE */
#define WK_PCIPUB_WHY_BUSY          4u   /* a node or a queued request at the location: STATUS_DEVICE_BUSY */
#define WK_PCIPUB_WHY_IDENTITY      5u   /* dword 0 is not Identity, or nothing answers: STATUS_NO_SUCH_DEVICE */
#define WK_PCIPUB_WHY_HEADER        6u   /* header type not 0: STATUS_DEVICE_CONFIGURATION_ERROR */
#define WK_PCIPUB_WHY_DECODING      7u   /* Memory Space, I/O Space or Bus Master set: STATUS_INVALID_DEVICE_STATE */
#define WK_PCIPUB_WHY_NODRIVER      8u   /* no hosted driver's INF names its IDs: STATUS_NO_SUCH_DEVICE */
#define WK_PCIPUB_WHY_WINUSB        9u   /* WINUSB's NT driver takes it by its settings: STATUS_DEVICE_BUSY */
#define WK_PCIPUB_WHY_BAR_READBACK 10u   /* a memory BAR did not read back as it was: STATUS_DEVICE_CONFIGURATION_ERROR */
#define WK_PCIPUB_WHY_BAR_SIZE     11u   /* a memory BAR did not take the sizing write: the same */
#define WK_PCIPUB_WHY_BAR_UNPLACED 12u   /* an implemented memory BAR at 0: the same */
#define WK_PCIPUB_WHY_BAR_ABOVE_4G 13u   /* a memory BAR NT cannot map: the same */
#define WK_PCIPUB_WHY_NO_PDO       14u   /* no PDO could be made: STATUS_INSUFFICIENT_RESOURCES */
#define WK_PCIPUB_WHY_NOT_PUBLISHED 15u  /* withdraw: nothing published here with a node or a queued publication: STATUS_NO_SUCH_DEVICE */
#define WK_PCIPUB_WHY_CONFIG       16u   /* a configuration read or write that did not complete: STATUS_DEVICE_CONFIGURATION_ERROR */
#define WK_PCIPUB_WHY_OF(reason) ((reason) & 0xffffu)
#define WK_PCIPUB_BAR_OF(reason) (((reason) >> 16) & 0xffu)

#endif
