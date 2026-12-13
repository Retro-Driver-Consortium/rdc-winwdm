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
#include "vxd_plat31.h"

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

static PVOID lookup95Kernel(const WK_RTL_EXPORT *table, BOOLEAN halModule,
    BOOLEAN enabled, const char *name)
{
    if (WkPlat31IsWindows95() && !halModule && enabled) {
        for (; table->Name; ++table)
            if (lookupSame(table->Name, name)) return table->Address;
    }
    return NULL;
}

PVOID WkLoaderLookupVersions(const WK_RTL_EXPORT *table, BOOLEAN halModule,
    BOOLEAN optedIn, const char *name)
{
    return lookup95Kernel(table, halModule, optedIn, name);
}

/* A lower reporting ceiling also removes the 6.00 bindings (record 0083). */
PVOID WkLoaderLookup600(const WK_RTL_EXPORT *table, BOOLEAN halModule,
    ULONG level, const char *name)
{
    return lookup95Kernel(table, halModule, (BOOLEAN)(level == WK_WDM_IMPLEMENTED_600), name);
}

PVOID WkLoaderLookupWdm(const WK_EXPORT *const *base, const WK_RTL_EXPORT *tier600,
    BOOLEAN halModule, BOOLEAN optedIn, ULONG level, const char *name)
{
    PVOID address;
    /* This query must bind to the same tier as guarded-region entry and exit. */
    if (lookupSame(name, "KeAreApcsDisabled")) {
        address = WkLoaderLookup600(tier600, halModule, level, name);
        if (address) return address;
    }
    address = WkLoaderLookupTables(base, optedIn, name);
    return address ? address : WkLoaderLookup600(tier600, halModule, level, name);
}

PVOID WkVxdXpMemoryLookup(BOOLEAN halModule, BOOLEAN optedIn, const char *name)
{
    static const WK_EXPORT *const tables[] = { WkMemoryApproximateExports, NULL };

    if (!WkPlat31IsWindows95() || halModule || !optedIn)
        return NULL;
    return WkLoaderLookupTables(tables, FALSE, name);
}
