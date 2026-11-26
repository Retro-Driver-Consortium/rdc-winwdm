/* The kernel names' lookup of WINWDM.386's loader over its tables (design
 * record 0004; record 0042, section 3.4): the second stage's tables first,
 * then, with the WDM 1.20 option alone, the opt-in's approximations. Kept
 * apart from vxd_loader.c so that the host test runs the lookup a hosted
 * image's imports are bound by; the loader adds only its own first-stage
 * names after it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"

static int lookupSame(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

PVOID WkLoaderLookupTables(const WK_EXPORT *const *tables, BOOLEAN optedIn, const char *name)
{
    ULONG t;
    for (t = 0; tables[t]; ++t) {
        const WK_EXPORT *x;
        for (x = tables[t]; x->Name; ++x) if (lookupSame(x->Name, name)) return x->Address;
    }
    /* The opt-in's approximations, after the stage-2 tables and with the
     * option alone (record 0042, section 3.4). */
    return WkApproximateLookup(optedIn, name);
}
