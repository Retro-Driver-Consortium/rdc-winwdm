/* Host test of the pure parts of the NDIS 5 miniport host and its
 * translators (src/ndis/ndispure.c, design record 0030): the version check
 * of a miniport's characteristics; the claim of hosted adapters by
 * translator instances, by number and by the first free, an adapter
 * withdrawn and coming back by its address, another address not taken by
 * an orphan; the serialized send queue, one send in the handler at a time,
 * a send refused for resources back at the head, the queue resumed by a
 * completion or by the resources call, the withdrawal handing back the
 * queued sends and idle only once the pending ones complete; a deserialized
 * miniport given every send; requests one at a time in order; the status
 * indications passed per system version; the check-for-hang period; the
 * copy of a frame.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../ndis/ndispure.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static void characteristics(void)
{
    CHECK(WkNdisCheckCharacteristics(5, 0, WKN_CHARS50_SIZE) == WKN_SUCCESS);
    CHECK(WkNdisCheckCharacteristics(5, 0, WKN_CHARS50_SIZE + 12) == WKN_SUCCESS);
    CHECK(WkNdisCheckCharacteristics(5, 0, WKN_CHARS40_SIZE) == WKN_BAD_CHARACTERISTICS);
    CHECK(WkNdisCheckCharacteristics(5, 1, WKN_CHARS51_SIZE) == WKN_SUCCESS);
    CHECK(WkNdisCheckCharacteristics(5, 1, WKN_CHARS51_SIZE + 8) == WKN_SUCCESS);
    CHECK(WkNdisCheckCharacteristics(5, 1, WKN_CHARS51_SIZE - 4) == WKN_BAD_CHARACTERISTICS);
    CHECK(WkNdisCheckCharacteristics(5, 1, WKN_CHARS50_SIZE) == WKN_BAD_CHARACTERISTICS);
    CHECK(WkNdisCheckCharacteristics(5, 2, WKN_CHARS51_SIZE) == WKN_BAD_VERSION);
    CHECK(WkNdisCheckCharacteristics(4, 0, WKN_CHARS40_SIZE) == WKN_BAD_VERSION);
    CHECK(WkNdisCheckCharacteristics(3, 0, WKN_CHARS30_SIZE) == WKN_BAD_VERSION);
    CHECK(WkNdisCheckCharacteristics(6, 0, 0x100) == WKN_BAD_VERSION);
}

/* Design record 0006, section 13: the registration check with the maximum
 * reported level. What the plain check refuses stays refused whatever is
 * reported; what it takes is refused only above the level reported. */
static void capped(void)
{
    unsigned reported;
    /* Nothing capped: the plain answers. */
    for (reported = 0x500; reported <= 0x501; ++reported) {
        CHECK(WkNdisCheckCharacteristicsCapped(5, 0, WKN_CHARS50_SIZE, reported) == WKN_SUCCESS);
        CHECK(WkNdisCheckCharacteristicsCapped(5, 0, WKN_CHARS40_SIZE, reported) == WKN_BAD_CHARACTERISTICS);
        CHECK(WkNdisCheckCharacteristicsCapped(4, 0, WKN_CHARS40_SIZE, reported) == WKN_BAD_VERSION);
        CHECK(WkNdisCheckCharacteristicsCapped(6, 0, 0x100, reported) == WKN_BAD_VERSION);
    }
    /* A miniport that registers above what is reported is refused as a bad version: the check
     * follows the level it is given, so that once 5.1 is taken, a host capped at 5.0 refuses it. */
    CHECK(WkNdisCheckCharacteristicsCapped(5, 0, WKN_CHARS50_SIZE, 0x4FF) == WKN_BAD_VERSION);
    CHECK(WkNdisCheckCharacteristicsCapped(5, 0, WKN_CHARS50_SIZE + 12, 0x4FF) == WKN_BAD_VERSION);
    /* A characteristics that is bad in itself is reported as that, not as a version. */
    CHECK(WkNdisCheckCharacteristicsCapped(5, 0, WKN_CHARS40_SIZE, 0x4FF) == WKN_BAD_CHARACTERISTICS);
    CHECK(WkNdisCheckCharacteristics(5, 0, WKN_CHARS50_SIZE) == WKN_SUCCESS);   /* the plain one is unchanged */
}

static const unsigned char macA[6] = { 0x52, 0x54, 0, 0x12, 0x34, 0x56 };
static const unsigned char macB[6] = { 0x52, 0x54, 0, 0x12, 0x34, 0x57 };
static const unsigned char macC[6] = { 0x02, 0x00, 0, 0x00, 0x00, 0x01 };

static void claims(void)
{
    WKN_CLAIMS c;
    int back, a, b, s;
    WkNdisClaimsInit(&c);
    /* nothing ready: nothing to claim, the instance waits */
    CHECK(WkNdisClaim(&c, 1, 0, 0, 0) == WKN_NONE);
    a = WkNdisAdapterReady(&c, macA, &back);
    CHECK(a != WKN_NONE && back == 0 && c.Adapter[a].Number == 0);
    CHECK(WkNdisClaim(&c, 1, 0, 0, 0) == a);
    CHECK(WkNdisClaim(&c, 1, 0, 0, 0) == a);          /* asked again: the same */
    CHECK(WkNdisClaim(&c, 2, 0, 0, 0) == WKN_NONE);   /* held: not given twice */
    b = WkNdisAdapterReady(&c, macB, &back);
    CHECK(b != WKN_NONE && b != a && c.Adapter[b].Number == 1);
    CHECK(WkNdisClaim(&c, 2, 0, 0, 0) == b);
    /* by number: an instance naming 0 does not take adapter 1 */
    WkNdisRelease(&c, 2);
    CHECK(WkNdisHeld(&c, 2) == WKN_NONE && c.Adapter[b].Holder == 0);
    CHECK(WkNdisClaim(&c, 3, 1, 0, 0) == WKN_NONE);   /* 0 is held by instance 1 */
    CHECK(WkNdisClaim(&c, 3, 1, 1, 0) == b);
    /* withdrawn: the holder keeps the address and waits for it */
    CHECK(WkNdisAdapterWithdrawn(&c, a) == 1);
    CHECK(WkNdisHeld(&c, 1) == WKN_NONE);
    CHECK(WkNdisClaim(&c, 1, 0, 0, 0) == WKN_NONE);
    s = WkNdisAdapterReady(&c, macC, &back);       /* another address */
    CHECK(s != WKN_NONE && back == 0);
    CHECK(WkNdisClaim(&c, 1, 0, 0, 0) == WKN_NONE);   /* not taken by the orphan */
    CHECK(WkNdisClaim(&c, 4, 0, 0, 0) == s);
    s = WkNdisAdapterReady(&c, macA, &back);       /* its own comes back */
    CHECK(s != WKN_NONE && back == 1 && c.Adapter[s].Number == 3);
    CHECK(WkNdisHeld(&c, 1) == s && c.Adapter[s].Holder == 1);
    CHECK(WkNdisClaim(&c, 5, 0, 0, 0) == WKN_NONE);   /* given back before any claim */
    /* withdrawing a free or unknown slot changes nothing */
    CHECK(WkNdisAdapterWithdrawn(&c, -1) == 0);
    CHECK(WkNdisAdapterWithdrawn(&c, WKN_MAX_ADAPTERS) == 0);
    /* instance 0 is never an instance */
    CHECK(WkNdisClaim(&c, 0, 0, 0, 0) == WKN_NONE);
    /* a Windows 95 node's exact claim: its number only, never given back by address */
    {
        WKN_CLAIMS w;
        int x;
        WkNdisClaimsInit(&w);
        x = WkNdisAdapterReady(&w, macA, &back);
        CHECK(WkNdisClaim(&w, 7, 1, 0, 1) == x);
        CHECK(WkNdisClaim(&w, 7, 1, 1, 1) == WKN_NONE);   /* held, but not the number asked */
        CHECK(WkNdisAdapterWithdrawn(&w, x) == 7);
        CHECK(!w.Instance[0].Orphan);
        x = WkNdisAdapterReady(&w, macA, &back);          /* same address, number 1 */
        CHECK(back == 0 && w.Adapter[x].Holder == 0);
        CHECK(WkNdisClaim(&w, 7, 1, 0, 1) == WKN_NONE);   /* number 0 is gone */
        CHECK(WkNdisClaim(&w, 8, 1, 1, 1) == x);          /* the new node's instance */
    }
    /* an adapter of the same address ready before the held one is withdrawn:
     * given back to the holder at the withdrawal */
    {
        WKN_CLAIMS g;
        int x, y, z, r;
        WkNdisClaimsInit(&g);
        x = WkNdisAdapterReady(&g, macA, &back);
        CHECK(WkNdisClaim(&g, 9, 0, 0, 0) == x);
        y = WkNdisAdapterReady(&g, macA, &back);
        CHECK(back == 0 && g.Adapter[y].Holder == 0);
        z = WkNdisAdapterReady(&g, macC, &back);          /* another address, free */
        r = 77;
        CHECK(WkNdisAdapterWithdrawnReturn(&g, x, &r) == 9 && r == y);
        CHECK(g.Adapter[y].Holder == 9 && WkNdisHeld(&g, 9) == y && !g.Adapter[z].Holder);
        /* none free of that address: an orphan, as WkNdisAdapterWithdrawn leaves it */
        CHECK(WkNdisAdapterWithdrawnReturn(&g, y, &r) == 9 && r == WKN_NONE);
        CHECK(WkNdisHeld(&g, 9) == WKN_NONE && WkNdisClaim(&g, 9, 0, 0, 0) == WKN_NONE);
        /* an exact holder is never given back by address */
        CHECK(WkNdisClaim(&g, 11, 1, g.Adapter[z].Number, 1) == z);
        y = WkNdisAdapterReady(&g, macC, &back);
        CHECK(back == 0 && WkNdisAdapterWithdrawnReturn(&g, z, &r) == 11 && r == WKN_NONE);
        CHECK(g.Adapter[y].Holder == 0);
        /* a slot not ready */
        r = 77;
        CHECK(WkNdisAdapterWithdrawnReturn(&g, -1, &r) == 0 && r == WKN_NONE);
    }
    /* a full table */
    {
        WKN_CLAIMS f;
        unsigned i;
        WkNdisClaimsInit(&f);
        for (i = 0; i < WKN_MAX_ADAPTERS; ++i) CHECK(WkNdisAdapterReady(&f, macA, &back) == (int)i);
        CHECK(WkNdisAdapterReady(&f, macB, &back) == WKN_NONE);
        for (i = 0; i < WKN_MAX_INSTANCES; ++i) CHECK(WkNdisClaim(&f, (int)i + 1, 0, 0, 0) == (int)i);
        CHECK(WkNdisClaim(&f, 99, 0, 0, 0) == WKN_NONE);
    }
}

/* A Windows 95 node names its adapter by address (question 266): the ready
 * adapter of that address, a free one before a held one, its number for an
 * exact claim; none for an address no ready adapter has. */
static void byAddress(void)
{
    WKN_CLAIMS c;
    int back, a, b, a2;
    unsigned n = 77;
    WkNdisClaimsInit(&c);
    CHECK(WkNdisFindAddress(&c, macA, &n) == WKN_NONE && n == 77);
    a = WkNdisAdapterReady(&c, macA, &back);
    b = WkNdisAdapterReady(&c, macB, &back);
    CHECK(WkNdisFindAddress(&c, macB, &n) == b && n == 1);
    CHECK(WkNdisFindAddress(&c, macA, &n) == a && n == 0);
    CHECK(WkNdisClaim(&c, 5, 1, n, 1) == a);
    /* a second adapter of the same address: the free one first */
    a2 = WkNdisAdapterReady(&c, macA, &back);
    CHECK(back == 0 && WkNdisFindAddress(&c, macA, &n) == a2 && n == 2);
    CHECK(WkNdisClaim(&c, 6, 1, n, 1) == a2);
    CHECK(WkNdisFindAddress(&c, macA, &n) == a && n == 0);
    WkNdisAdapterWithdrawn(&c, a);
    WkNdisAdapterWithdrawn(&c, a2);
    n = 77;
    CHECK(WkNdisFindAddress(&c, macA, &n) == WKN_NONE && n == 77);
    CHECK(WkNdisFindAddress(&c, macC, &n) == WKN_NONE);
}

static WKN_NODE node[6];

static void sendSerialized(void)
{
    WKN_SENDQ q;
    WKN_NODE *n, *list;
    unsigned i;
    WkNdisSendInit(&q, 0);
    for (i = 0; i < 4; ++i) CHECK(WkNdisSendPut(&q, &node[i]));
    n = WkNdisSendTake(&q);
    CHECK(n == &node[0]);
    CHECK(WkNdisSendTake(&q) == 0);                /* one in the handler at a time */
    CHECK(WkNdisSendResult(&q, n, WKN_PENDING) == WKN_PENDING);
    n = WkNdisSendTake(&q);
    CHECK(n == &node[1]);
    WkNdisSendResult(&q, n, WKN_RESOURCES);        /* back to the head, stopped */
    CHECK(q.Stopped && q.Head == &node[1]);
    CHECK(WkNdisSendTake(&q) == 0);
    WkNdisSendCompleted(&q);                       /* node 0 completes: resumed */
    n = WkNdisSendTake(&q);
    CHECK(n == &node[1]);                          /* order kept */
    if (!n) return;
    WkNdisSendResult(&q, n, WKN_SUCCESS);          /* completed at once */
    n = WkNdisSendTake(&q);
    CHECK(n == &node[2]);
    WkNdisSendResult(&q, n, WKN_RESOURCES);
    WkNdisSendResources(&q);                       /* the miniport's call resumes */
    n = WkNdisSendTake(&q);
    CHECK(n == &node[2]);
    if (!n) return;
    WkNdisSendResult(&q, n, WKN_PENDING);
    CHECK(!WkNdisSendIdle(&q));
    list = WkNdisSendWithdraw(&q);                 /* node 3 still queued */
    CHECK(list == &node[3] && list->Next == 0);
    CHECK(!WkNdisSendPut(&q, &node[4]));           /* nothing after the withdrawal */
    CHECK(WkNdisSendTake(&q) == 0);
    CHECK(!WkNdisSendIdle(&q));                    /* node 2 pending: no halt yet */
    WkNdisSendCompleted(&q);
    CHECK(WkNdisSendIdle(&q));
}

static void sendDeserialized(void)
{
    WKN_SENDQ q;
    WKN_NODE *a, *b;
    WkNdisSendInit(&q, 1);
    WkNdisSendPut(&q, &node[0]);
    WkNdisSendPut(&q, &node[1]);
    a = WkNdisSendTake(&q);
    b = WkNdisSendTake(&q);                        /* both given at once */
    CHECK(a == &node[0] && b == &node[1]);
    WkNdisSendResult(&q, a, WKN_PENDING);
    WkNdisSendResult(&q, b, WKN_RESOURCES);        /* a final status for a deserialized one */
    CHECK(!q.Stopped && q.Head == 0 && q.Outstanding == 1);
    WkNdisSendCompleted(&q);
    CHECK(WkNdisSendIdle(&q));
}

static void requests(void)
{
    WKN_REQQ q;
    int refused;
    WKN_NODE *list;
    WkNdisRequestInit(&q);
    CHECK(WkNdisRequestPut(&q, &node[0], &refused) == &node[0] && !refused);
    CHECK(WkNdisRequestPut(&q, &node[1], &refused) == 0 && !refused);
    CHECK(WkNdisRequestPut(&q, &node[2], &refused) == 0);
    CHECK(WkNdisRequestDone(&q) == &node[1]);
    CHECK(WkNdisRequestDone(&q) == &node[2]);
    CHECK(WkNdisRequestDone(&q) == 0);
    CHECK(WkNdisRequestPut(&q, &node[3], &refused) == &node[3]);
    CHECK(WkNdisRequestPut(&q, &node[4], &refused) == 0);
    list = WkNdisRequestWithdraw(&q);
    CHECK(list == &node[4] && list->Next == 0);
    CHECK(WkNdisRequestPut(&q, &node[5], &refused) == 0 && refused);
    CHECK(WkNdisRequestDone(&q) == 0);             /* nothing started after it */
}

static void statuses(void)
{
    CHECK(WkNdisPassStatus(WKN_RESET_START, 3, 0));
    CHECK(WkNdisPassStatus(WKN_RESET_END, 3, 1));
    CHECK(!WkNdisPassStatus(WKN_MEDIA_CONNECT, 3, 0));
    CHECK(!WkNdisPassStatus(WKN_MEDIA_DISCONNECT, 3, 1));
    CHECK(WkNdisPassStatus(WKN_MEDIA_CONNECT, 4, 0));
    CHECK(WkNdisPassStatus(WKN_MEDIA_DISCONNECT, 4, 0));
    CHECK(!WkNdisPassStatus(0x40010012UL, 4, 0));  /* another code: not passed */
    CHECK(WkNdisHangSeconds(0) == 2);
    CHECK(WkNdisHangSeconds(6) == 6);
}

static void copies(void)
{
    unsigned char out[16], a[4] = { 1, 2, 3, 4 }, b[3] = { 5, 6, 7 };
    WKN_PIECE p[2];
    p[0].Data = a; p[0].Length = 4;
    p[1].Data = b; p[1].Length = 3;
    memset(out, 0xEE, sizeof out);
    CHECK(WkNdisCopyFrame(out, sizeof out, p, 2) == 7);
    CHECK(out[0] == 1 && out[3] == 4 && out[4] == 5 && out[6] == 7 && out[7] == 0xEE);
    memset(out, 0xEE, sizeof out);
    CHECK(WkNdisCopyFrame(out, 6, p, 2) == 0);     /* longer than room: nothing */
    CHECK(out[0] == 0xEE);
    CHECK(WkNdisCopyFrame(out, 7, p, 2) == 7);
}

int main(void)
{
    characteristics();
    capped();
    claims();
    byAddress();
    sendSerialized();
    sendDeserialized();
    requests();
    statuses();
    copies();
    printf("ndis_pure_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
