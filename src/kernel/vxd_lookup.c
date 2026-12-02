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

/* The loader's comparison (vxd_loader.c's same): ASCII case folded, as the
 * stage-2 names have always been matched. */
static char lookupLower(char c) { return (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); }
static int lookupSame(const char *a, const char *b)
{
    while (*a && lookupLower(*a) == lookupLower(*b)) { ++a; ++b; }
    return lookupLower(*a) == lookupLower(*b);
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

PVOID WkVxdXpMemoryLookup(ULONG vmmVersion, BOOLEAN halModule, BOOLEAN optedIn, const char *name)
{
    static const WK_EXPORT *const tables[] = { WkMemoryApproximateExports, NULL };

    /* The later VMMs also report WK_PLATFORM_95. Only VMM 4.00 has
     * the Windows 95 hosted contract for this approximation. */
    if (vmmVersion != 0x0400 || halModule || !optedIn)
        return NULL;
    return WkLoaderLookupTables(tables, FALSE, name);
}
