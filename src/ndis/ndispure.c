/* The pure parts of the NDIS 5 miniport host and its translators (design
 * record 0030); see ndispure.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ndispure.h"
#include "../include/wkvercap.h"

unsigned long WkNdisCheckCharacteristics(unsigned major, unsigned minor, unsigned length)
{
    if (major != 5 || minor > 1) return WKN_BAD_VERSION;
    if (length < (minor ? WKN_CHARS51_SIZE : WKN_CHARS50_SIZE)) return WKN_BAD_CHARACTERISTICS;
    return WKN_SUCCESS;
}

/* ------------------------------------------------------------ the claim */

static int sameAddress(const unsigned char *a, const unsigned char *b)
{
    unsigned i;
    for (i = 0; i < 6; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

static WKN_INSTANCE *instanceOf(WKN_CLAIMS *c, int id, int make)
{
    unsigned i;
    WKN_INSTANCE *free = 0;
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) {
        if (c->Instance[i].Id == id) return &c->Instance[i];
        if (!c->Instance[i].Id && !free) free = &c->Instance[i];
    }
    if (!make || !free) return 0;
    free->Id = id;
    free->Slot = WKN_NONE;
    free->Orphan = 0;
    free->Exact = 0;
    return free;
}

void WkNdisClaimsInit(WKN_CLAIMS *c)
{
    unsigned i;
    for (i = 0; i < WKN_MAX_ADAPTERS; ++i) {
        c->Adapter[i].Ready = 0;
        c->Adapter[i].Holder = 0;
    }
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) {
        c->Instance[i].Id = 0;
        c->Instance[i].Slot = WKN_NONE;
        c->Instance[i].Orphan = 0;
        c->Instance[i].Exact = 0;
    }
    c->NextNumber = 0;
}

int WkNdisAdapterReady(WKN_CLAIMS *c, const unsigned char address[6], int *returnedTo)
{
    unsigned i, k;
    *returnedTo = 0;
    for (i = 0; i < WKN_MAX_ADAPTERS; ++i) if (!c->Adapter[i].Ready) break;
    if (i == WKN_MAX_ADAPTERS) return WKN_NONE;
    c->Adapter[i].Ready = 1;
    c->Adapter[i].Number = c->NextNumber++;
    c->Adapter[i].Holder = 0;
    for (k = 0; k < 6; ++k) c->Adapter[i].Address[k] = address[k];
    for (k = 0; k < WKN_MAX_INSTANCES; ++k) {
        WKN_INSTANCE *n = &c->Instance[k];
        if (n->Id && n->Orphan && sameAddress(n->Address, address)) {
            n->Orphan = 0;
            n->Slot = (int)i;
            c->Adapter[i].Holder = n->Id;
            *returnedTo = n->Id;
            break;
        }
    }
    return (int)i;
}

int WkNdisAdapterWithdrawn(WKN_CLAIMS *c, int slot)
{
    WKN_ADAPTER_SLOT *a;
    WKN_INSTANCE *n;
    int holder;
    unsigned k;
    if (slot < 0 || slot >= WKN_MAX_ADAPTERS || !c->Adapter[slot].Ready) return 0;
    a = &c->Adapter[slot];
    holder = a->Holder;
    a->Ready = 0;
    a->Holder = 0;
    if (holder && (n = instanceOf(c, holder, 0))) {
        n->Slot = WKN_NONE;
        n->Orphan = !n->Exact;
        for (k = 0; k < 6; ++k) n->Address[k] = a->Address[k];
    }
    return holder;
}

int WkNdisAdapterWithdrawnReturn(WKN_CLAIMS *c, int slot, int *returnedSlot)
{
    int holder = WkNdisAdapterWithdrawn(c, slot);
    WKN_INSTANCE *n;
    unsigned i;
    *returnedSlot = WKN_NONE;
    if (!holder || !(n = instanceOf(c, holder, 0)) || !n->Orphan) return holder;
    for (i = 0; i < WKN_MAX_ADAPTERS; ++i) {
        WKN_ADAPTER_SLOT *a = &c->Adapter[i];
        if (!a->Ready || a->Holder || !sameAddress(a->Address, n->Address)) continue;
        n->Orphan = 0;
        n->Slot = (int)i;
        a->Holder = holder;
        *returnedSlot = (int)i;
        break;
    }
    return holder;
}

int WkNdisClaim(WKN_CLAIMS *c, int instance, int hasNumber, unsigned number, int exact)
{
    WKN_INSTANCE *n;
    unsigned i;
    if (!instance || !(n = instanceOf(c, instance, 1))) return WKN_NONE;
    if (exact) n->Exact = 1;
    if (n->Slot != WKN_NONE)
        return hasNumber && c->Adapter[n->Slot].Number != number ? WKN_NONE : n->Slot;
    if (n->Orphan) return WKN_NONE;      /* waits for its own adapter by address */
    for (i = 0; i < WKN_MAX_ADAPTERS; ++i) {
        WKN_ADAPTER_SLOT *a = &c->Adapter[i];
        if (!a->Ready || a->Holder) continue;
        if (hasNumber && a->Number != number) continue;
        a->Holder = instance;
        n->Slot = (int)i;
        return (int)i;
    }
    return WKN_NONE;
}

void WkNdisRelease(WKN_CLAIMS *c, int instance)
{
    WKN_INSTANCE *n = instance ? instanceOf(c, instance, 0) : 0;
    if (!n) return;
    if (n->Slot != WKN_NONE) c->Adapter[n->Slot].Holder = 0;
    n->Id = 0;
    n->Slot = WKN_NONE;
    n->Orphan = 0;
}

int WkNdisHeld(const WKN_CLAIMS *c, int instance)
{
    unsigned i;
    if (!instance) return WKN_NONE;
    for (i = 0; i < WKN_MAX_INSTANCES; ++i) if (c->Instance[i].Id == instance) return c->Instance[i].Slot;
    return WKN_NONE;
}

int WkNdisFindAddress(const WKN_CLAIMS *c, const unsigned char address[6], unsigned *number)
{
    unsigned i;
    int held = WKN_NONE;
    for (i = 0; i < WKN_MAX_ADAPTERS; ++i) {
        const WKN_ADAPTER_SLOT *a = &c->Adapter[i];
        if (!a->Ready || !sameAddress(a->Address, address)) continue;
        if (!a->Holder) {
            *number = a->Number;
            return (int)i;
        }
        if (held == WKN_NONE) held = (int)i;
    }
    if (held != WKN_NONE) *number = c->Adapter[held].Number;
    return held;
}

/* ------------------------------------------------------------ the queues */

static void pushTail(WKN_NODE **head, WKN_NODE **tail, WKN_NODE *n)
{
    n->Next = 0;
    if (*tail) (*tail)->Next = n; else *head = n;
    *tail = n;
}

static WKN_NODE *popHead(WKN_NODE **head, WKN_NODE **tail)
{
    WKN_NODE *n = *head;
    if (!n) return 0;
    *head = n->Next;
    if (!*head) *tail = 0;
    n->Next = 0;
    return n;
}

void WkNdisSendInit(WKN_SENDQ *q, int deserialized)
{
    q->Head = q->Tail = 0;
    q->Queued = q->Outstanding = 0;
    q->Busy = q->Stopped = q->Withdrawn = 0;
    q->Deserialized = deserialized;
}

int WkNdisSendPut(WKN_SENDQ *q, WKN_NODE *n)
{
    if (q->Withdrawn) return 0;
    pushTail(&q->Head, &q->Tail, n);
    ++q->Queued;
    return 1;
}

WKN_NODE *WkNdisSendTake(WKN_SENDQ *q)
{
    WKN_NODE *n;
    if (q->Withdrawn || !q->Head) return 0;
    if (!q->Deserialized && (q->Busy || q->Stopped)) return 0;
    n = popHead(&q->Head, &q->Tail);
    --q->Queued;
    ++q->Busy;
    return n;
}

unsigned long WkNdisSendResult(WKN_SENDQ *q, WKN_NODE *n, unsigned long status)
{
    --q->Busy;
    if (status == WKN_PENDING) {
        ++q->Outstanding;
    } else if (status == WKN_RESOURCES && !q->Deserialized) {
        /* back to the head, so that the order of sends is kept */
        n->Next = q->Head;
        q->Head = n;
        if (!q->Tail) q->Tail = n;
        ++q->Queued;
        q->Stopped = 1;
    }
    return status;
}

void WkNdisSendCompleted(WKN_SENDQ *q)
{
    if (q->Outstanding) --q->Outstanding;
    q->Stopped = 0;
}

void WkNdisSendResources(WKN_SENDQ *q)
{
    q->Stopped = 0;
}

WKN_NODE *WkNdisSendWithdraw(WKN_SENDQ *q)
{
    WKN_NODE *list = q->Head;
    q->Withdrawn = 1;
    q->Head = q->Tail = 0;
    q->Queued = 0;
    return list;
}

int WkNdisSendIdle(const WKN_SENDQ *q)
{
    return !q->Head && !q->Busy && !q->Outstanding;
}

void WkNdisRequestInit(WKN_REQQ *q)
{
    q->Head = q->Tail = q->Active = 0;
    q->Withdrawn = 0;
}

WKN_NODE *WkNdisRequestPut(WKN_REQQ *q, WKN_NODE *n, int *refused)
{
    *refused = q->Withdrawn;
    if (q->Withdrawn) return 0;
    if (!q->Active) {
        n->Next = 0;
        q->Active = n;
        return n;
    }
    pushTail(&q->Head, &q->Tail, n);
    return 0;
}

WKN_NODE *WkNdisRequestDone(WKN_REQQ *q)
{
    q->Active = q->Withdrawn ? 0 : popHead(&q->Head, &q->Tail);
    return q->Active;
}

WKN_NODE *WkNdisRequestWithdraw(WKN_REQQ *q)
{
    WKN_NODE *list = q->Head;
    q->Withdrawn = 1;
    q->Head = q->Tail = 0;
    return list;
}

/* ------------------------------------------------------------ the rest */

int WkNdisPassStatus(unsigned long status, unsigned systemMajor, unsigned systemMinor)
{
    (void)systemMinor;
    if (status == WKN_RESET_START || status == WKN_RESET_END) return 1;
    if (status == WKN_MEDIA_CONNECT || status == WKN_MEDIA_DISCONNECT) return systemMajor >= 4;
    return 0;
}

unsigned WkNdisHangSeconds(unsigned fromAttributes)
{
    return fromAttributes ? fromAttributes : 2;
}

unsigned WkNdisCopyFrame(unsigned char *out, unsigned capacity, const WKN_PIECE *pieces, unsigned count)
{
    unsigned i, total = 0, at = 0;
    for (i = 0; i < count; ++i) {
        if (pieces[i].Length > capacity - total) return 0;
        total += pieces[i].Length;
    }
    for (i = 0; i < count; ++i) {
        unsigned k;
        for (k = 0; k < pieces[i].Length; ++k) out[at++] = pieces[i].Data[k];
    }
    return total;
}

unsigned long WkNdisCheckCharacteristicsCapped(unsigned major, unsigned minor, unsigned length, unsigned reported)
{
    unsigned long s = WkNdisCheckCharacteristics(major, minor, length);
    if (s == WKN_SUCCESS && !WkVerCapAllows(major, minor, reported)) return WKN_BAD_VERSION;
    return s;
}
