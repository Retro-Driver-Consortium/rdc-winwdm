/*
 * The registry key of a node of the host's device tree, asked on
 * \\.\WDMHOST (GENERIC_READ, buffered). Design record 0188, section 5.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKHOSTKEY_H
#define WINWDM_WKHOSTKEY_H

#define WK_IOCTL_HOST_NODE_KEY 0x00226448UL
#define WK_HOST_KEY_VERSION 1u
#define WK_HOST_KEY_PREFIX_SIZE 40u
#define WK_HOST_KEY_FIRST 0xffffffffu     /* Node: give no node, only NextNode */
#define WK_HOST_KEY_NONE 0xffffffffu      /* NextNode, ParentNode: none */

/* Result */
#define WK_HOST_KEY_LIVE 0u               /* in the tree, KeyPath given */
#define WK_HOST_KEY_NOKEY 1u              /* in the tree, no key yet: KeyPath empty */
#define WK_HOST_KEY_GONE 2u               /* kept as surprise-removed or removed: KeyPath empty */
#define WK_HOST_KEY_ABSENT 3u             /* no node of the number in the tree */

/* Kind */
#define WK_HOST_KEY_PCI 1u                /* a PCI function the host made */
#define WK_HOST_KEY_USB 2u                /* a USB device the host made (WINUSB) */
#define WK_HOST_KEY_FUNCTION 3u           /* a hosted controller's function PDO */
#define WK_HOST_KEY_CHILD 4u              /* a hosted bus driver's child */

/* Flags */
#define WK_HOST_KEY_NOCLOBBER 1u          /* this host keeps no-clobber values (record 0188, section 3) */
#define WK_HOST_KEY_ATTACHMENT 2u         /* the key lasts for this attachment only */

/* Size is the size of the input given, at least these 12 bytes. */
typedef struct WK_HOST_KEY_QUERY {
    unsigned int Size, Version, Node;
} WK_HOST_KEY_QUERY;

/* The strings are NUL-terminated UTF-16LE. KeyPath is relative to
 * HKLM\SYSTEM\CurrentControlSet\Services\WDMHOST\Devices. An output buffer
 * smaller than Size gets exactly the 40 bytes before KeyPath. Later fields
 * are added after Service and counted in Size. */
typedef struct WK_HOST_KEY_REPLY {
    unsigned int Size, Version, HeaderSize;
    unsigned int Node, NextNode, ParentNode;
    unsigned int Result, State, Kind, Flags;   /* State: WK_HOST_USB_* of wkhostinv.h, 0 for an absent node */
    unsigned short KeyPath[160];
    unsigned short DeviceId[128];
    unsigned short InstanceId[64];
    unsigned short Service[64];                /* the function driver's service, empty when it has none */
} WK_HOST_KEY_REPLY;

typedef char WkHostKeySizes[(sizeof(WK_HOST_KEY_QUERY) == 12 && sizeof(WK_HOST_KEY_REPLY) == 872) ? 1 : -1];

#endif
