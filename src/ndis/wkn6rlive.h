/* Route B's record of the blocks it hands out on the 98 family.
 *
 * Windows 98 and Me free a block with VMM's HeapFreeEx, which looks the
 * address up in its own chains with no check for a missing entry: a second
 * free of a block faults in VMM (0E at 0028:C001545A on 98 SE) or leaves
 * its free lists corrupt. Windows itself stops such a free with a bug check.
 * A vendor image that frees a block twice on its error path therefore takes
 * the system down here.
 *
 * The route keeps the address of every block its allocation entries give
 * out, and of the last frees it passed on. A free of a recorded block is
 * passed on and its address kept among the recent frees; a free of an
 * address among the recent frees, a second free, is refused and traced, and
 * nothing is freed. Any other address is passed on as before this record
 * existed, and kept among the recent frees as well: blocks other allocators
 * give the image (a URB from USBD_CreateConfigurationRequestEx, a string
 * buffer of RtlAnsiStringToUnicodeString, ExAllocatePoolWithQuota's) are
 * the image's to free. The first few of those are traced too.
 *
 * A large block (a page or more asked for) or a page-aligned one keeps its
 * record after its free, among the freed large blocks, until the route
 * gives that address out again or the adapter stops: a second free of it
 * is refused however many frees came between (the Archer T2UB's large
 * block was freed twice with more frees between than the recent frees
 * hold, 98 SE then hung in VMM's HeapFreeEx). A free of a page-aligned
 * address the route knows nothing of is refused as well, and counted
 * apart: the image is not expected to free a page-aligned address the
 * route did not give it; a foreign one so refused is leaked, which is
 * better than a hang. A freed large block is kept only while the spares
 * stay at a quarter of their low mark or more, so that remembering freed
 * blocks never leaves live ones unrecorded; otherwise, and past
 * SYS9X_LIVE_GONE_MAX, it is kept among the recent frees only.
 *
 * Records come in slabs taken at PASSIVE_LEVEL only, kept well ahead of
 * need (filled at each lower initialize too), so the record takes nothing
 * from the pool at DISPATCH_LEVEL, where VMM's heap is short. A block given
 * out with no record left is not recorded; its free is then passed on as an
 * unknown address (refused if page-aligned).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6RLIVE_H
#define WKN6RLIVE_H

#define SYS9X_LIVE_BUCKETS 1024U
#define SYS9X_LIVE_SLAB_BYTES 0x1000UL
#define SYS9X_LIVE_LOW 4096UL            /* spare records kept for DISPATCH_LEVEL allocations */
#define SYS9X_LIVE_GONE_MAX 4096UL       /* freed large blocks kept to find a second free */
#define SYS9X_LIVE_ZERO 1                /* LiveAdd kind: asked for 0 bytes */
#define SYS9X_LIVE_LARGE 2               /* LiveAdd kind: asked for a page or more */
#define SYS9X_LIVE_PAGE_MASK 0xfffUL
#define SYS9X_LIVE_FREED 512U            /* recent frees kept to find a second free */
#define SYS9X_LIVE_TRACED 8UL            /* refused and passed frees traced with their address */
#define SYS9X_LIVE_TAG 0x4c396b57UL      /* 'Wk9L' */

typedef struct SYS9X_LIVE {
    struct SYS9X_LIVE *Next;
    ULONG_PTR Address;
    ULONG Kind;                          /* SYS9X_LIVE_ZERO (served as 1 byte), SYS9X_LIVE_LARGE */
} SYS9X_LIVE;

typedef struct SYS9X_LIVE_SLAB {
    struct SYS9X_LIVE_SLAB *Next;
    ULONG Pad;
} SYS9X_LIVE_SLAB;

#define SYS9X_LIVE_PER_SLAB \
    ((SYS9X_LIVE_SLAB_BYTES - sizeof(SYS9X_LIVE_SLAB)) / sizeof(SYS9X_LIVE))

static SYS9X_LIVE *sys9xLive[SYS9X_LIVE_BUCKETS];
static SYS9X_LIVE *sys9xLiveGone[SYS9X_LIVE_BUCKETS];   /* freed large blocks */
static ULONG sys9xLiveGoneCount;
static SYS9X_LIVE *sys9xLiveSpare;
static SYS9X_LIVE_SLAB *sys9xLiveSlabs;
static ULONG sys9xLiveSpareCount, sys9xLiveCount;
static ULONG_PTR sys9xLiveFreed[SYS9X_LIVE_FREED];
static ULONG sys9xLiveFreedAt;
/* Frees refused (second frees) and frees of unknown addresses passed on. */
static ULONG sys9xRefusedFrees, sys9xPassedFrees;
/* Frees of unknown page-aligned addresses refused; what was last traced. */
static ULONG sys9xRefusedPageFrees, sys9xTracedPageFrees;
/* Requests of 0 bytes served, and those of them still live; what was last
 * traced, so that the lines are written only when they would say something new. */
static ULONG sys9xZeroRequests, sys9xZeroLive, sys9xZeroTracedRequests, sys9xZeroTracedLive;
static ULONG sys9xTracedRefused, sys9xTracedPassed;
static int sys9xZeroTraced, sys9xFreesTraced;

static ULONG sys9xLiveBucket(ULONG_PTR address)
{
    return (ULONG)((address >> 3) ^ (address >> 13)) & (SYS9X_LIVE_BUCKETS - 1);
}

/* PASSIVE_LEVEL only: slabs of records from the native pool, taken outside
 * the raised section, until the spares reach the low mark. */
static void sys9xLiveRefill(void)
{
    SYS9X_LIVE_SLAB *slab;
    SYS9X_LIVE *record;
    ULONG i;
    KIRQL old;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    while (sys9xLiveSpareCount < SYS9X_LIVE_LOW) {
        slab = ExAllocatePoolWithTag(NonPagedPool, SYS9X_LIVE_SLAB_BYTES, SYS9X_LIVE_TAG);
        if (!slab) return;
        record = (SYS9X_LIVE *)(slab + 1);
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        slab->Next = sys9xLiveSlabs;
        sys9xLiveSlabs = slab;
        for (i = 0; i < SYS9X_LIVE_PER_SLAB; ++i) {
            record[i].Next = sys9xLiveSpare;
            sys9xLiveSpare = &record[i];
        }
        sys9xLiveSpareCount += SYS9X_LIVE_PER_SLAB;
        KeLowerIrql(old);
    }
}

/* At the start of a lower initialize (PASSIVE_LEVEL): the spares filled
 * before the miniport's first allocation, which may come at DISPATCH_LEVEL. */
void WkN6Sys9xLivePrepare(void)
{
    sys9xLiveRefill();
}

/* Unlinks the record of address from a bucket chain; NULL if none. */
static SYS9X_LIVE *sys9xLiveUnlink(SYS9X_LIVE **link, ULONG_PTR address)
{
    SYS9X_LIVE *record;
    for (; (record = *link) != NULL; link = &record->Next)
        if (record->Address == address) {
            *link = record->Next;
            return record;
        }
    return NULL;
}

/* Records a block given out (with no spare record left, the block goes
 * unrecorded). kind: SYS9X_LIVE_ZERO, the caller asked for 0 bytes
 * (WkN6Sys9xZeroReport); SYS9X_LIVE_LARGE, a page or more. The address
 * leaves the freed large blocks: it is a new block now. */
void WkN6Sys9xLiveAdd(PVOID address, int kind)
{
    SYS9X_LIVE *record, *gone;
    ULONG bucket;
    KIRQL old;
    if (!address) return;
    sys9xLiveRefill();
    bucket = sys9xLiveBucket((ULONG_PTR)address);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (kind & SYS9X_LIVE_ZERO) ++sys9xZeroRequests;
    gone = sys9xLiveGoneCount ? sys9xLiveUnlink(&sys9xLiveGone[bucket], (ULONG_PTR)address) : NULL;
    if (gone) {
        --sys9xLiveGoneCount;
        gone->Next = sys9xLiveSpare;
        sys9xLiveSpare = gone;
        ++sys9xLiveSpareCount;
    }
    record = sys9xLiveSpare;
    if (record) {
        sys9xLiveSpare = record->Next;
        --sys9xLiveSpareCount;
        record->Address = (ULONG_PTR)address;
        record->Kind = (ULONG)kind & (SYS9X_LIVE_ZERO | SYS9X_LIVE_LARGE);
        if (kind & SYS9X_LIVE_ZERO) ++sys9xZeroLive;
        record->Next = sys9xLive[bucket];
        sys9xLive[bucket] = record;
        ++sys9xLiveCount;
    }
    KeLowerIrql(old);
}

/* 1: the free is passed on (a recorded block, or an address the route does
 * not know that is not page-aligned); 0: a second free (among the recent
 * frees or the freed large blocks) or an unknown page-aligned address,
 * refused and traced, or NULL. */
int WkN6Sys9xLiveTake(PVOID address)
{
    SYS9X_LIVE *record;
    ULONG i, bucket, count = 0;
    int pass = 1, page = 0;
    KIRQL old;
    if (!address) return 0;
    bucket = sys9xLiveBucket((ULONG_PTR)address);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    record = sys9xLiveUnlink(&sys9xLive[bucket], (ULONG_PTR)address);
    if (record) {
        if (record->Kind & SYS9X_LIVE_ZERO) --sys9xZeroLive;
        --sys9xLiveCount;
        if (((record->Kind & SYS9X_LIVE_LARGE) || !((ULONG_PTR)address & SYS9X_LIVE_PAGE_MASK)) &&
                sys9xLiveGoneCount < SYS9X_LIVE_GONE_MAX &&
                sys9xLiveSpareCount >= SYS9X_LIVE_LOW / 4) {
            record->Kind = 0;
            record->Next = sys9xLiveGone[bucket];
            sys9xLiveGone[bucket] = record;
            ++sys9xLiveGoneCount;
        } else {
            record->Next = sys9xLiveSpare;
            sys9xLiveSpare = record;
            ++sys9xLiveSpareCount;
        }
    } else {
        SYS9X_LIVE *gone;
        /* Only the rare unknown address pays for the scans. */
        for (gone = sys9xLiveGone[bucket]; gone; gone = gone->Next)
            if (gone->Address == (ULONG_PTR)address) break;
        for (i = 0; !gone && i < SYS9X_LIVE_FREED; ++i)
            if (sys9xLiveFreed[i] == (ULONG_PTR)address) break;
        if (gone || i < SYS9X_LIVE_FREED) {
            pass = 0;
            count = ++sys9xRefusedFrees;
        } else if (!((ULONG_PTR)address & SYS9X_LIVE_PAGE_MASK)) {
            pass = 0;
            page = 1;
            count = ++sys9xRefusedPageFrees;
        } else {
            count = ++sys9xPassedFrees;
        }
    }
    if (pass) sys9xLiveFreed[sys9xLiveFreedAt++ % SYS9X_LIVE_FREED] = (ULONG_PTR)address;
    KeLowerIrql(old);
    if (!record && count <= SYS9X_LIVE_TRACED)
        WkN6Sys9xTrace(pass ? "WKN6R: free passed, not a block of the route=" :
            page ? "WKN6R: free refused, an unknown page=" :
            "WKN6R: free refused, a second free=", (ULONG)(ULONG_PTR)address);
    return pass;
}

/* The 0-byte requests served and those still live, the frees refused and
 * passed on unknown, and (when any) the unknown page-aligned frees
 * refused, as debug-port lines on every image, at a halt, a
 * failed start and a stop; each written only when its counts changed since
 * its last line. The route frees none of the 0-byte blocks itself: the
 * vendor may still hold them. */
void WkN6Sys9xZeroReport(void)
{
    ULONG requests, live, refused, passed, pages;
    int zeroLine, freeLine, pageLine;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    requests = sys9xZeroRequests;
    live = sys9xZeroLive;
    refused = sys9xRefusedFrees;
    passed = sys9xPassedFrees;
    pages = sys9xRefusedPageFrees;
    pageLine = pages != sys9xTracedPageFrees;
    sys9xTracedPageFrees = pages;
    zeroLine = !sys9xZeroTraced || requests != sys9xZeroTracedRequests || live != sys9xZeroTracedLive;
    freeLine = !sys9xFreesTraced || refused != sys9xTracedRefused || passed != sys9xTracedPassed;
    sys9xZeroTraced = sys9xFreesTraced = 1;
    sys9xZeroTracedRequests = requests;
    sys9xZeroTracedLive = live;
    sys9xTracedRefused = refused;
    sys9xTracedPassed = passed;
    KeLowerIrql(old);
    if (zeroLine) WkN6Sys9xTracePair("WKN6R: zero-size requests=", requests, " live-at-halt=", live);
    if (freeLine) WkN6Sys9xTracePair("WKN6R: refused frees=", refused, " passed unknown frees=", passed);
    if (pageLine) WkN6Sys9xTrace("WKN6R: refused unknown page frees=", pages);
}

/* At a completed stop: nothing of the route's is used any more. Blocks the
 * vendor never freed stay allocated; their records go with the slabs, and the
 * recent frees and the free counts start again (their trace lines too). */
static void sys9xLiveStop(void)
{
    SYS9X_LIVE_SLAB *slab;
    ULONG i;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    slab = sys9xLiveSlabs;
    sys9xLiveSlabs = NULL;
    sys9xLiveSpare = NULL;
    sys9xLiveSpareCount = sys9xLiveCount = 0;
    sys9xZeroLive = 0;                   /* the blocks themselves stay the vendor's */
    sys9xRefusedFrees = sys9xPassedFrees = 0;
    sys9xRefusedPageFrees = sys9xTracedPageFrees = 0;
    sys9xLiveGoneCount = 0;
    sys9xFreesTraced = 0;                /* the next report writes the counts again */
    for (i = 0; i < SYS9X_LIVE_BUCKETS; ++i) sys9xLive[i] = sys9xLiveGone[i] = NULL;
    for (i = 0; i < SYS9X_LIVE_FREED; ++i) sys9xLiveFreed[i] = 0;
    sys9xLiveFreedAt = 0;
    KeLowerIrql(old);
    while (slab) {
        SYS9X_LIVE_SLAB *next = slab->Next;
        ExFreePool(slab);
        slab = next;
    }
}

#endif
