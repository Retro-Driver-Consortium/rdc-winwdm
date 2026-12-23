/* The answer to WK_IOCTL_HOST_NODE_KEY from a snapshot of a node, shared by
 * WDMHOST and its host tests (design record 0188, section 5.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HNODEKEY_H
#define WINWDM_HNODEKEY_H

#include "../include/wkhostinv.h"
#include "../include/wkhostkey.h"

/* The states WhNodeKeyFill tells apart, as the inventory gives them. */
typedef struct WH_NODE_KEY_SNAPSHOT {
    unsigned int Node;                         /* the number asked for */
    unsigned int NextNode, ParentNode;
    unsigned int Found;
    unsigned int State;                        /* WK_HOST_USB_*, before the function driver is looked at */
    unsigned int Function;                     /* it has a function driver */
    unsigned int HostPdo, UsbFunction, UsbId;  /* what its PDO is, each 0 or not */
    unsigned int Attachment;
    unsigned short KeyPath[160], DeviceId[128], InstanceId[64], Service[64];
} WH_NODE_KEY_SNAPSHOT;

/* A node number is never given twice, and 0xffffffff never at all: it asks
 * for the first node and answers that there is no next one. */
static __inline int WhNodeNumberLeft(unsigned long next)
{
    return next < 0xffffffffUL;
}

/* Checks the input and takes its number, before the output that shares the
 * buffer is written. */
static __inline int WhNodeKeyInput(const void *input, unsigned long length, unsigned int *node)
{
    const WK_HOST_KEY_QUERY *q = (const WK_HOST_KEY_QUERY *)input;
    if (!q || length < sizeof(*q) || q->Size < sizeof(*q) || q->Size > length ||
        q->Version != WK_HOST_KEY_VERSION) return 0;
    *node = q->Node;
    return 1;
}

/* Copies a string of the node's into the reply's array, which is zeroed. */
static __inline void WhNodeKeyText(unsigned short *out, const unsigned short *in, unsigned int chars)
{
    unsigned int i;
    for (i = 0; i + 1 < chars && in[i]; ++i) out[i] = in[i];
}

/* Fills the reply: all of it, or only its header when the buffer is smaller.
 * Returns 0, with nothing written, when not even the header fits. */
static __inline int WhNodeKeyFill(void *reply, unsigned long capacity, const WH_NODE_KEY_SNAPSHOT *s,
                                  unsigned long *written)
{
    WK_HOST_KEY_REPLY *r = (WK_HOST_KEY_REPLY *)reply;
    unsigned char *bytes = (unsigned char *)reply;
    unsigned long i, size = capacity < sizeof(*r) ? WK_HOST_KEY_PREFIX_SIZE : sizeof(*r);
    *written = 0;
    if (capacity < WK_HOST_KEY_PREFIX_SIZE) return 0;
    for (i = 0; i < size; ++i) bytes[i] = 0;
    r->Size = sizeof(*r);
    r->Version = WK_HOST_KEY_VERSION;
    r->HeaderSize = WK_HOST_KEY_PREFIX_SIZE;
    r->Node = s->Node;
    r->NextNode = s->NextNode;
    r->ParentNode = s->ParentNode;
    r->Flags = WK_HOST_KEY_NOCLOBBER;
    if (!s->Found) r->Result = WK_HOST_KEY_ABSENT;
    else {
        r->State = s->State;
        if (s->State == WK_HOST_USB_STARTED && !s->Function) r->State = WK_HOST_USB_NODRIVER;
        if (s->State == WK_HOST_USB_SURPRISE || s->State == WK_HOST_USB_REMOVED) r->Result = WK_HOST_KEY_GONE;
        else r->Result = s->KeyPath[0] ? WK_HOST_KEY_LIVE : WK_HOST_KEY_NOKEY;
        /* A function PDO also counts as a USB one (WhPdoIsUsb). */
        if (!s->HostPdo) r->Kind = WK_HOST_KEY_CHILD;
        else if (s->UsbFunction) r->Kind = WK_HOST_KEY_FUNCTION;
        else if (s->UsbId) r->Kind = WK_HOST_KEY_USB;
        else r->Kind = WK_HOST_KEY_PCI;
        if (s->Attachment) r->Flags |= WK_HOST_KEY_ATTACHMENT;
    }
    if (size == sizeof(*r) && s->Found) {
        if (r->Result == WK_HOST_KEY_LIVE) WhNodeKeyText(r->KeyPath, s->KeyPath, 160);
        WhNodeKeyText(r->DeviceId, s->DeviceId, 128);
        WhNodeKeyText(r->InstanceId, s->InstanceId, 64);
        WhNodeKeyText(r->Service, s->Service, 64);
    }
    *written = size;
    return 1;
}

#endif
