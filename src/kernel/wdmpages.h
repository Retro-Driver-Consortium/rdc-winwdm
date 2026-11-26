/* The physical ranges MmAllocatePagesForMdl takes its pages from (design
 * record 0040, sections 3.6 and 4.4), for both backends: no system header,
 * so that the VMM backend, the driver host and their host tests share it.
 *
 * The first range is [LowAddress, HighAddress]; while pages are still
 * wanted and SkipBytes is not 0, the next is the last moved up by
 * SkipBytes, as Microsoft's published description of the routine has it
 * (inference on the exact stepping). The arithmetic is 64-bit. A SkipBytes
 * that is not a multiple of the page size is refused; a range is cut at
 * 4 GB (no physical address above 4 GB is used), and the walk ends at the
 * first range that starts at or above 4 GB or whose step would overflow. A
 * range is the pages wholly inside it; one that holds no page is passed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMPAGES_H
#define WINWDM_WDMPAGES_H
#include "wkcc.h"

typedef struct {
    WK_U64 Low, High, Skip;
    int Started;
    unsigned long First, Last;     /* the range's first and last page frame */
} WK_PAGE_RANGES;

#define WK_PAGES_TOP WK_U64C(0x100000000)

/* 0 for a SkipBytes not page-aligned: no range at all. */
static __inline int WkPageRangesStart(WK_PAGE_RANGES *r, WK_U64 low, WK_U64 high, WK_U64 skip)
{
    if (skip & 4095) return 0;
    r->Low = low;
    r->High = high;
    r->Skip = skip;
    r->Started = 0;
    r->First = r->Last = 0;
    return 1;
}

/* The next range with a page in it, in First and Last; 0 at the end. */
static __inline int WkPageRangesNext(WK_PAGE_RANGES *r)
{
    for (;;) {
        WK_U64 high, first, last;
        if (r->Started) {
            if (!r->Skip) return 0;
            if (r->Low + r->Skip < r->Low || r->High + r->Skip < r->High) return 0;
            r->Low += r->Skip;
            r->High += r->Skip;
        }
        r->Started = 1;
        if (r->Low >= WK_PAGES_TOP) return 0;
        high = r->High >= WK_PAGES_TOP ? WK_PAGES_TOP - 1 : r->High;
        if (high < r->Low || high < 4095) {
            if (!r->Skip) return 0;
            continue;
        }
        first = (r->Low + 4095) >> 12;
        last = ((high + 1) >> 12) - 1;
        if (first > last) {
            if (!r->Skip) return 0;
            continue;
        }
        r->First = (unsigned long)first;
        r->Last = (unsigned long)last;
        return 1;
    }
}
#endif
