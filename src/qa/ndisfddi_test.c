/* Host test of the FDDI filter library for Windows Me (src/ndis/ndisfddi.c,
 * design record 0044, section 3.3.4): creation and its allocation failure;
 * opens noted and deleted; the combined packet filter and the filter
 * change action (ALL_LOCAL alone calls nothing; a refusal restores);
 * multicast lists sorted, duplicates dropped, the union, the maximum, the
 * address change action's arguments and a refusal; the queries' byte
 * sizes; loopback; receive indications by class and the deferred close of
 * a binding closed during its own indication; every block given back.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ndis/ndisfddi.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static long live;
static unsigned long liveBytes;
static int failAt = -1, allocations;

static void *hostAllocate(unsigned long n)
{
    void *p;
    if (allocations++ == failAt) return NULL;
    p = malloc(n);
    if (p) { memset(p, 0xA5, n); ++live; liveBytes += n; }
    return p;
}

static void hostRelease(void *p, unsigned long n)
{
    --live;
    liveBytes -= n;
    free(p);
}

static const WKFD_OPS ops = { hostAllocate, hostRelease };

/* Action recorders. */
static int filterCalls, addressCalls, closeCalls;
static unsigned lastOld, lastNew;
static unsigned long filterAnswer, addressAnswer;
static void *lastMac, *closedMac;
static unsigned aOldLong, aNewLong, aOldShort, aNewShort;
static unsigned char aNewLongList[16][6], aNewShortList[16][2];

static unsigned long filterChange(unsigned oldClasses, unsigned newClasses, void *mac, void *request,
    unsigned char set)
{
    (void)request; (void)set;
    ++filterCalls; lastOld = oldClasses; lastNew = newClasses; lastMac = mac;
    return filterAnswer;
}

static unsigned long addressChange(unsigned oldLongCount, unsigned char *oldLong, unsigned newLongCount,
    unsigned char *newLong, unsigned oldShortCount, unsigned char *oldShort, unsigned newShortCount,
    unsigned char *newShort, void *mac, void *request, unsigned char set)
{
    (void)oldLong; (void)oldShort; (void)request; (void)set;
    ++addressCalls; lastMac = mac;
    aOldLong = oldLongCount; aNewLong = newLongCount; aOldShort = oldShortCount; aNewShort = newShortCount;
    if (newLongCount <= 16 && newLongCount) memcpy(aNewLongList, newLong, newLongCount * 6u);
    if (newShortCount <= 16 && newShortCount) memcpy(aNewShortList, newShort, newShortCount * 2u);
    return addressAnswer;
}

static void deferredClose(void *mac)
{
    ++closeCalls; closedMac = mac;
}

/* A fake open block: the protocol context, receive and complete handlers
 * in the slots the library reads. */
typedef struct { void *slot[WKFD_OPEN_COMPLETE + 1]; int received, completed; } OPEN;
static WKFD_FILTER *gFilter;
static WKFD_BINDING *closeDuring;
static unsigned long closeStatus;
static unsigned long receive(void *context, void *mrc, void *header, unsigned hs, void *la, unsigned ls, unsigned ps)
{
    OPEN *o = context;
    (void)mrc; (void)header; (void)hs; (void)la; (void)ls; (void)ps;
    ++o->received;
    if (closeDuring) { WKFD_BINDING *b = closeDuring; closeDuring = NULL; closeStatus = WkFdDeleteOpen(&ops, gFilter, b, NULL); }
    return 0;
}
static void complete(void *context) { ++((OPEN *)context)->completed; }
static void openInit(OPEN *o)
{
    memset(o, 0, sizeof(*o));
    o->slot[WKFD_OPEN_CONTEXT] = o;
    o->slot[WKFD_OPEN_RECEIVE] = (void *)receive;
    o->slot[WKFD_OPEN_COMPLETE] = (void *)complete;
}

static const unsigned char ADAPTER_LONG[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const unsigned char ADAPTER_SHORT[2] = { 0x00, 0x11 };

static WKFD_FILTER *newFilter(unsigned maxLong, unsigned maxShort)
{
    WKFD_FILTER *f = NULL;
    CHECK(WkFdCreate(&ops, maxLong, maxShort, addressChange, filterChange, deferredClose,
                     ADAPTER_LONG, ADAPTER_SHORT, (void *)&live, &f));
    return f;
}

static void create(void)
{
    WKFD_FILTER *f = (WKFD_FILTER *)&live;
    failAt = allocations;
    CHECK(!WkFdCreate(&ops, 4, 4, addressChange, filterChange, deferredClose, ADAPTER_LONG, ADAPTER_SHORT, NULL, &f));
    CHECK(f == NULL);
    failAt = -1;
    f = newFilter(4, 2);
    CHECK(f->Lock == (void *)&live && f->MaxLong == 4 && f->MaxShort == 2);
    CHECK(!memcmp(f->AdapterLong, ADAPTER_LONG, 6) && !memcmp(f->AdapterShort, ADAPTER_SHORT, 2));
    CHECK(f->CombinedPacketFilter == 0 && f->OpenList == NULL && f->NumLong == 0 && f->LongList == NULL);
    WkFdDelete(&ops, f);
    CHECK(live == 0 && liveBytes == 0);
}

static void opens(void)
{
    WKFD_FILTER *f = newFilter(4, 4);
    WKFD_BINDING *a, *b, *c = (WKFD_BINDING *)&live;
    CHECK(WkFdNoteOpen(&ops, f, (void *)1, (void *)11, &a));
    CHECK(WkFdNoteOpen(&ops, f, (void *)2, (void *)12, &b));
    CHECK(f->OpenList == b && b->NextOpen == a && a->NextOpen == NULL);
    CHECK(a->References == 1 && a->MacBindingHandle == (void *)1 && a->NdisBindingContext == (void *)11);
    CHECK(a->PacketFilters == 0 && !a->ReceivedAPacket);
    failAt = allocations;
    CHECK(!WkFdNoteOpen(&ops, f, (void *)3, (void *)13, &c));
    CHECK(c == NULL);
    failAt = -1;

    /* Classes: the OR over the opens; ALL_LOCAL alone is no change. */
    filterCalls = 0; filterAnswer = WKFD_SUCCESS;
    CHECK(WkFdAdjust(f, a, NULL, WKFD_DIRECTED | WKFD_BROADCAST, 1) == WKFD_SUCCESS);
    CHECK(filterCalls == 1 && lastOld == 0 && lastNew == (WKFD_DIRECTED | WKFD_BROADCAST) && lastMac == (void *)1);
    CHECK(f->CombinedPacketFilter == (WKFD_DIRECTED | WKFD_BROADCAST));
    CHECK(WkFdAdjust(f, b, NULL, WKFD_DIRECTED, 1) == WKFD_SUCCESS && filterCalls == 1);
    CHECK(WkFdAdjust(f, b, NULL, WKFD_DIRECTED | WKFD_ALL_LOCAL, 1) == WKFD_SUCCESS && filterCalls == 1);
    CHECK(f->CombinedPacketFilter == (WKFD_DIRECTED | WKFD_BROADCAST | WKFD_ALL_LOCAL));
    CHECK(b->PacketFilters == (WKFD_DIRECTED | WKFD_ALL_LOCAL));
    /* A refusal restores the binding's classes and the combined value. */
    filterAnswer = 0xC0000001UL;
    CHECK(WkFdAdjust(f, b, NULL, WKFD_PROMISCUOUS, 1) == 0xC0000001UL);
    CHECK(filterCalls == 2 && lastNew == (WKFD_DIRECTED | WKFD_BROADCAST | WKFD_PROMISCUOUS));
    CHECK(b->PacketFilters == (WKFD_DIRECTED | WKFD_ALL_LOCAL));
    CHECK(f->CombinedPacketFilter == (WKFD_DIRECTED | WKFD_BROADCAST | WKFD_ALL_LOCAL));
    /* Pending is accepted. */
    filterAnswer = WKFD_PENDING;
    CHECK(WkFdAdjust(f, b, NULL, WKFD_SMT, 0) == WKFD_PENDING && b->PacketFilters == WKFD_SMT);

    /* A refused delete keeps the binding. */
    filterAnswer = 0xC0000001UL;
    CHECK(WkFdDeleteOpen(&ops, f, b, NULL) == 0xC0000001UL);
    CHECK(f->OpenList == b && b->PacketFilters == WKFD_SMT);
    filterAnswer = WKFD_SUCCESS;
    CHECK(WkFdDeleteOpen(&ops, f, b, NULL) == WKFD_SUCCESS);
    CHECK(f->OpenList == a && f->CombinedPacketFilter == (WKFD_DIRECTED | WKFD_BROADCAST));
    CHECK(WkFdDeleteOpen(&ops, f, a, NULL) == WKFD_SUCCESS);
    CHECK(f->OpenList == NULL && f->CombinedPacketFilter == 0 && closeCalls == 0);
    WkFdDelete(&ops, f);
    CHECK(live == 0 && liveBytes == 0);
}

static void addresses(void)
{
    static const unsigned char set1[3][6] = {
        { 0x03, 0, 0, 0, 0, 2 }, { 0x01, 0, 0, 0, 0, 9 }, { 0x03, 0, 0, 0, 0, 2 } };
    static const unsigned char set2[2][6] = { { 0x01, 0, 0, 0, 0, 9 }, { 0x05, 0, 0, 0, 0, 1 } };
    static const unsigned char shorts[2][2] = { { 0x81, 0x02 }, { 0x01, 0x03 } };
    unsigned char out[8][6], outShort[4][2];
    unsigned long status;
    unsigned n;
    WKFD_FILTER *f = newFilter(3, 2);
    WKFD_BINDING *a, *b;
    WkFdNoteOpen(&ops, f, (void *)1, NULL, &a);
    WkFdNoteOpen(&ops, f, (void *)2, NULL, &b);
    addressCalls = 0; addressAnswer = WKFD_SUCCESS;

    /* Sorted by FDDI_COMPARE_NETWORK_ADDRESSES, the duplicate dropped. */
    CHECK(WkFdChange(&ops, f, a, NULL, 3, &set1[0][0], 1, WKFD_LONG) == WKFD_SUCCESS);
    CHECK(addressCalls == 1 && aOldLong == 0 && aNewLong == 2 && aOldShort == 0 && aNewShort == 0);
    CHECK(aNewLongList[0][0] == 0x01 && aNewLongList[1][0] == 0x03);
    CHECK(WkFdOpenCount(a, WKFD_LONG) == 2 && f->NumLong == 2);
    /* The second binding adds one new address: the union has three. */
    CHECK(WkFdChange(&ops, f, b, NULL, 2, &set2[0][0], 1, WKFD_LONG) == WKFD_SUCCESS);
    CHECK(addressCalls == 2 && aOldLong == 2 && aNewLong == 3 && lastMac == (void *)2);
    CHECK(aNewLongList[0][0] == 0x01 && aNewLongList[1][0] == 0x03 && aNewLongList[2][0] == 0x05);
    /* A union over the maximum changes nothing. */
    {
        static const unsigned char more[1][6] = { { 0x07, 0, 0, 0, 0, 0 } };
        static const unsigned char three[3][6] = {
            { 0x01, 0, 0, 0, 0, 9 }, { 0x03, 0, 0, 0, 0, 2 }, { 0x05, 0, 0, 0, 0, 1 } };
        CHECK(WkFdChange(&ops, f, a, NULL, 1, &more[0][0], 1, WKFD_LONG) == WKFD_SUCCESS);
        CHECK(f->NumLong == 3 && a->NumLong == 1);
        CHECK(WkFdChange(&ops, f, b, NULL, 3, &three[0][0], 1, WKFD_LONG) == WKFD_MULTICAST_FULL);
        CHECK(f->NumLong == 3 && b->NumLong == 2);
    }
    /* A list whose union does not change calls nothing. */
    n = (unsigned)addressCalls;
    CHECK(WkFdChange(&ops, f, b, NULL, 2, &set2[0][0], 1, WKFD_LONG) == WKFD_SUCCESS);
    CHECK((unsigned)addressCalls == n && b->NumLong == 2 && f->NumLong == 3);
    /* A refusal restores both lists. */
    addressAnswer = 0xC0010009UL;
    CHECK(WkFdChange(&ops, f, b, NULL, 0, NULL, 1, WKFD_LONG) == 0xC0010009UL);
    CHECK(b->NumLong == 2 && f->NumLong == 3);
    addressAnswer = WKFD_PENDING;
    CHECK(WkFdChange(&ops, f, b, NULL, 0, NULL, 1, WKFD_LONG) == WKFD_PENDING);
    CHECK(b->NumLong == 0 && f->NumLong == 1);
    addressAnswer = WKFD_SUCCESS;
    /* An allocation failure changes nothing. */
    failAt = allocations;
    CHECK(WkFdChange(&ops, f, b, NULL, 1, &set1[0][0], 1, WKFD_LONG) == WKFD_RESOURCES);
    failAt = -1;

    /* Short addresses: the long list passed unchanged as old and new. */
    CHECK(WkFdChange(&ops, f, b, NULL, 2, &shorts[0][0], 1, WKFD_SHORT) == WKFD_SUCCESS);
    CHECK(aOldLong == 1 && aNewLong == 1 && aOldShort == 0 && aNewShort == 2);
    CHECK(aNewShortList[0][0] == 0x81 && aNewShortList[1][0] == 0x01);
    CHECK(WkFdOpenCount(b, WKFD_SHORT) == 2 && f->NumShort == 2);

    /* Queries: sizes in bytes; too small fails with a count of 0. */
    WkFdQueryGlobal(&status, f, 5, &n, &out[0][0], WKFD_LONG);
    CHECK(status == WKFD_FAILURE && n == 0);
    WkFdQueryGlobal(&status, f, 6, &n, &out[0][0], WKFD_LONG);
    CHECK(status == WKFD_SUCCESS && n == 1 && out[0][0] == 0x07);
    WkFdQueryOpen(&status, a, sizeof(out), &n, &out[0][0], WKFD_LONG);
    CHECK(status == WKFD_SUCCESS && n == 1 && out[0][0] == 0x07);
    WkFdQueryOpen(&status, b, 3, &n, &outShort[0][0], WKFD_SHORT);
    CHECK(status == WKFD_FAILURE && n == 0);
    WkFdQueryOpen(&status, b, 4, &n, &outShort[0][0], WKFD_SHORT);
    CHECK(status == WKFD_SUCCESS && n == 2 && outShort[0][0] == 0x81 && outShort[1][0] == 0x01);
    WkFdQueryGlobal(&status, f, 4, &n, &outShort[0][0], WKFD_SHORT);
    CHECK(status == WKFD_SUCCESS && n == 2);
    WkFdQueryOpen(&status, a, 0, &n, &outShort[0][0], WKFD_SHORT);
    CHECK(status == WKFD_SUCCESS && n == 0);

    /* Deleting the opens clears every list. */
    CHECK(WkFdDeleteOpen(&ops, f, a, NULL) == WKFD_SUCCESS);
    CHECK(WkFdDeleteOpen(&ops, f, b, NULL) == WKFD_SUCCESS);
    CHECK(f->NumLong == 0 && f->NumShort == 0 && f->OpenList == NULL);
    WkFdDelete(&ops, f);
    CHECK(live == 0 && liveBytes == 0);
}

static void loopback(void)
{
    static const unsigned char group[6] = { 0x01, 0, 0, 0, 0, 1 }, other[6] = { 0x01, 0, 0, 0, 0, 2 };
    static const unsigned char bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    static const unsigned char peer[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x66 };
    WKFD_FILTER *f = newFilter(4, 4);
    WKFD_BINDING *a;
    WkFdNoteOpen(&ops, f, (void *)1, NULL, &a);
    filterAnswer = WKFD_SUCCESS; addressAnswer = WKFD_SUCCESS;
    CHECK(WkFdLoopBack(f, ADAPTER_LONG, 6));
    CHECK(WkFdLoopBack(f, ADAPTER_SHORT, 2));
    CHECK(!WkFdLoopBack(f, peer, 6));
    CHECK(!WkFdLoopBack(f, bcast, 6));
    WkFdAdjust(f, a, NULL, WKFD_BROADCAST | WKFD_MULTICAST, 1);
    CHECK(WkFdLoopBack(f, bcast, 6));
    CHECK(!WkFdLoopBack(f, group, 6));
    WkFdChange(&ops, f, a, NULL, 1, group, 1, WKFD_LONG);
    CHECK(WkFdLoopBack(f, group, 6) && !WkFdLoopBack(f, other, 6));
    WkFdAdjust(f, a, NULL, WKFD_ALL_MULTICAST, 1);
    CHECK(WkFdLoopBack(f, other, 6) && !WkFdLoopBack(f, bcast, 6));
    WkFdAdjust(f, a, NULL, WKFD_ALL_LOCAL, 1);
    CHECK(WkFdLoopBack(f, peer, 6) && WkFdLoopBack(f, bcast, 6));
    WkFdDeleteOpen(&ops, f, a, NULL);
    WkFdDelete(&ops, f);
    CHECK(live == 0);
}

static void indicate(void)
{
    static const unsigned char group[6] = { 0x01, 0, 0, 0, 0, 1 }, other[6] = { 0x01, 0, 0, 0, 0, 2 };
    static const unsigned char bcast[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
    static const unsigned char peer[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x66 };
    unsigned char header[13] = { 0x50 }, smt[13] = { 0x41 };
    OPEN d, m, p;
    WKFD_FILTER *f = newFilter(4, 4);
    WKFD_BINDING *bd, *bm, *bp;
    gFilter = f;
    openInit(&d); openInit(&m); openInit(&p);
    WkFdNoteOpen(&ops, f, (void *)1, &d, &bd);
    WkFdNoteOpen(&ops, f, (void *)2, &m, &bm);
    WkFdNoteOpen(&ops, f, (void *)3, &p, &bp);
    filterAnswer = WKFD_SUCCESS; addressAnswer = WKFD_SUCCESS;
    WkFdAdjust(f, bd, NULL, WKFD_DIRECTED, 1);
    WkFdAdjust(f, bm, NULL, WKFD_MULTICAST | WKFD_BROADCAST, 1);
    WkFdAdjust(f, bp, NULL, WKFD_PROMISCUOUS, 1);
    WkFdChange(&ops, f, bm, NULL, 1, group, 1, WKFD_LONG);

    /* Directed to us: the directed and promiscuous bindings. */
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, header, 13, NULL, 0, 60);
    CHECK(d.received == 1 && m.received == 0 && p.received == 1);
    /* Not ours with promiscuous on: only the promiscuous binding. */
    WkFdIndicate(&ops, f, NULL, peer, 6, header, 13, NULL, 0, 60);
    CHECK(d.received == 1 && p.received == 2);
    /* Broadcast, a listed group, an unlisted group. */
    WkFdIndicate(&ops, f, NULL, bcast, 6, header, 13, NULL, 0, 60);
    CHECK(d.received == 1 && m.received == 1 && p.received == 3);
    WkFdIndicate(&ops, f, NULL, group, 6, header, 13, NULL, 0, 60);
    CHECK(m.received == 2 && p.received == 4);
    WkFdIndicate(&ops, f, NULL, other, 6, header, 13, NULL, 0, 60);
    CHECK(m.received == 2 && p.received == 5);
    /* SMT goes to SMT bindings (none here) and promiscuous ones. */
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, smt, 13, NULL, 0, 60);
    CHECK(d.received == 1 && m.received == 2 && p.received == 6);
    /* A runt header or an empty packet: promiscuous and ALL_LOCAL only. */
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, header, 12, NULL, 0, 60);
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, header, 13, NULL, 0, 0);
    CHECK(d.received == 1 && m.received == 2 && p.received == 8);
    WkFdAdjust(f, bm, NULL, WKFD_MULTICAST | WKFD_BROADCAST | WKFD_ALL_LOCAL, 1);
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, header, 12, NULL, 0, 60);
    CHECK(d.received == 1 && m.received == 3 && p.received == 9);
    WkFdAdjust(f, bm, NULL, WKFD_MULTICAST | WKFD_BROADCAST, 1);

    /* Complete: once for each binding that received. */
    WkFdIndicateComplete(&ops, f);
    CHECK(d.completed == 1 && m.completed == 1 && p.completed == 1);
    WkFdIndicateComplete(&ops, f);
    CHECK(d.completed == 1 && m.completed == 1 && p.completed == 1);

    /* Without promiscuous, a directed frame is trusted to the hardware. */
    WkFdDeleteOpen(&ops, f, bp, NULL);
    WkFdIndicate(&ops, f, NULL, peer, 6, header, 13, NULL, 0, 60);
    CHECK(d.received == 2);

    /* A close during the binding's own indication: deferred to its end,
     * then the close action runs and the binding goes. */
    closeCalls = 0;
    closeDuring = bd;
    closeStatus = 0;
    WkFdIndicate(&ops, f, NULL, ADAPTER_LONG, 6, header, 13, NULL, 0, 60);
    CHECK(closeStatus == WKFD_CLOSING_INDICATING);
    CHECK(d.received == 3 && closeCalls == 1 && closedMac == (void *)1);
    CHECK(f->OpenList == bm && bm->NextOpen == NULL);
    WkFdDeleteOpen(&ops, f, bm, NULL);
    CHECK(closeCalls == 1);
    WkFdDelete(&ops, f);
    CHECK(live == 0 && liveBytes == 0);
}

/* As 32-bit x86 (build/ndisfddi32_test): the offsets ffilter.h's macros
 * and the 98 SE library read, and the open block slots' byte offsets. */
static void layout(void)
{
#if defined(__i386__)
    CHECK(offsetof(WKFD_FILTER, Lock) == 0x00 && offsetof(WKFD_FILTER, LongList) == 0x04);
    CHECK(offsetof(WKFD_FILTER, ShortList) == 0x08 && offsetof(WKFD_FILTER, CombinedPacketFilter) == 0x0C);
    CHECK(offsetof(WKFD_FILTER, OpenList) == 0x10 && offsetof(WKFD_FILTER, AddressChangeAction) == 0x14);
    CHECK(offsetof(WKFD_FILTER, FilterChangeAction) == 0x18 && offsetof(WKFD_FILTER, CloseAction) == 0x1C);
    CHECK(offsetof(WKFD_FILTER, MaxLong) == 0x20 && offsetof(WKFD_FILTER, MaxShort) == 0x24);
    CHECK(offsetof(WKFD_FILTER, NumLong) == 0x28 && offsetof(WKFD_FILTER, NumShort) == 0x2C);
    CHECK(offsetof(WKFD_FILTER, AdapterLong) == 0x30 && offsetof(WKFD_FILTER, AdapterShort) == 0x36);
    CHECK(offsetof(WKFD_BINDING, MacBindingHandle) == 0x00 && offsetof(WKFD_BINDING, NdisBindingContext) == 0x04);
    CHECK(offsetof(WKFD_BINDING, PacketFilters) == 0x08 && offsetof(WKFD_BINDING, References) == 0x0C);
    CHECK(offsetof(WKFD_BINDING, ReceivedAPacket) == 0x10 && offsetof(WKFD_BINDING, NextOpen) == 0x14);
    CHECK(offsetof(WKFD_BINDING, LongList) == 0x18 && offsetof(WKFD_BINDING, NumLong) == 0x1C);
    CHECK(offsetof(WKFD_BINDING, ShortList) == 0x20 && offsetof(WKFD_BINDING, NumShort) == 0x24);
    CHECK(WKFD_OPEN_CONTEXT * sizeof(void *) == 0x24 && WKFD_OPEN_RECEIVE * sizeof(void *) == 0x4C);
    CHECK(WKFD_OPEN_COMPLETE * sizeof(void *) == 0x50);
#endif
}

int main(void)
{
    layout();
    create();
    opens();
    addresses();
    loopback();
    indicate();
    printf("ndisfddi_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
