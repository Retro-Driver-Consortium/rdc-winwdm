/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_UPCASE_H
#define WK_XP_UPCASE_H

/* XP SP3 RtlUpcaseUnicodeChar, RVA 0x8fc30, maps one WCHAR at a time.
 * The ranges encode the simple uppercase mapping from XP SP3 l_intl.nls. */
static unsigned short WK_CDECL WkXpUpcase(unsigned short unit)
{
    static const struct {
        unsigned short First, Last;
        unsigned char Step;
        short Delta;
    } ranges[] = {
#include "wdxpupcase.inc"
    };
    unsigned lo = 0, hi = sizeof(ranges) / sizeof(ranges[0]);
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (unit < ranges[mid].First) hi = mid;
        else if (unit > ranges[mid].Last) lo = mid + 1;
        else {
            if (ranges[mid].Step == 2 && ((unit - ranges[mid].First) & 1))
                break;
            return (unsigned short)(unit + ranges[mid].Delta);
        }
    }
    return unit;
}
#endif
