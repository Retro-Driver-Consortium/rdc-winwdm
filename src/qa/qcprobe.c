/* WKQCP.SYS, a hosted probe for the contiguous SpecifyCache pair.
 * Run on UP, non-PAE x86 NT with enough free memory for the test ranges.
 * The probe reads only live mappings and never creates a second mapping.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef struct {
    PCSTR Name;
    MEMORY_CACHING_TYPE Cache;
    ULONG Bits;
    BOOLEAN Refused;
} QCP_CACHE;

typedef struct {
    ULONG Bytes, Lowest, Highest, Boundary;
} QCP_RANGE;

static const volatile ULONG *const directory = (const volatile ULONG *)0xc0300000UL;
static const volatile ULONG *const tables = (const volatile ULONG *)0xc0000000UL;

static BOOLEAN expectedPaging(void)
{
    ULONG root;
    PHYSICAL_ADDRESS physical;
#if defined(_MSC_VER)
    __asm { mov eax, cr3 }
    __asm { mov root, eax }
#else
    __asm__ volatile ("movl %%cr3, %0" : "=r"(root));
#endif
    if (!MmIsAddressValid((PVOID)directory)) return FALSE;
    physical = MmGetPhysicalAddress((PVOID)directory);
    return !physical.HighPart && physical.LowPart == (root & ~0xfffUL) &&
        (directory[0x300] & 0xfffff081UL) == (physical.LowPart | 1);
}

static BOOLEAN cacheBits(PVOID base, ULONG bytes, ULONG expected, ULONG *bits)
{
    ULONG offset;
    for (offset = 0; offset < bytes; offset += PAGE_SIZE) {
        ULONG address = (ULONG)base + offset;
        ULONG pde = directory[address >> 22], entry, pat;
        if (!(pde & 1)) return FALSE;
        if (pde & 0x80UL) {
            /* A native cached block can be covered by a large mapping. */
            if (expected) return FALSE;
            entry = pde;
            pat = 0x1000UL;
        } else {
            entry = tables[address >> 12];
            pat = 0x80UL;
        }
        *bits = entry & 0x18UL;
        if ((entry & (1 | pat)) != 1 || *bits != expected) return FALSE;
    }
    return TRUE;
}

static BOOLEAN pattern(PVOID base, ULONG bytes)
{
    volatile UCHAR *p = base;
    ULONG i;
    for (i = 0; i < bytes; ++i) p[i] = (UCHAR)(i ^ (i >> 8) ^ 0xa5UL);
    for (i = 0; i < bytes; ++i) {
        if (p[i] != (UCHAR)(i ^ (i >> 8) ^ 0xa5UL)) return FALSE;
    }
    return TRUE;
}

static unsigned runCase(const QCP_CACHE *cache, const QCP_RANGE *range, unsigned number,
    unsigned *checks)
{
    PHYSICAL_ADDRESS low, high, boundary, start, end;
    ULONG bits = 0, physical = 0, bytes = range->Bytes;
    PVOID base;
    unsigned failures = 0;
    BOOLEAN ok = cache->Refused;
    low.QuadPart = range->Lowest;
    high.QuadPart = range->Highest;
    boundary.QuadPart = range->Boundary;
    base = MmAllocateContiguousMemorySpecifyCache(bytes, low, high, boundary, cache->Cache);
    if (base) {
        start = MmGetPhysicalAddress(base);
        end = MmGetPhysicalAddress((UCHAR *)base + bytes - 1);
        physical = start.LowPart;
        ok = !cache->Refused && !start.HighPart && !end.HighPart &&
            physical >= range->Lowest && end.LowPart <= range->Highest &&
            end.LowPart >= physical && end.LowPart - physical == bytes - 1 &&
            (!range->Boundary || (physical & ~(range->Boundary - 1)) ==
                                 (end.LowPart & ~(range->Boundary - 1))) &&
            cacheBits(base, bytes, cache->Bits, &bits) && pattern(base, bytes);
        MmFreeContiguousMemorySpecifyCache(base, bytes, cache->Cache);
    }
    ++*checks;
    failures += !ok;
    DbgPrint("qcp %s-%u pcd=%u pwt=%u phys=%08x ok=%u\n",
        cache->Name, number, (bits >> 4) & 1, (bits >> 3) & 1, physical, (unsigned)ok);

    if (cache->Refused) return failures;
    /* Check a freshly allocated mapping so no freed VA is inspected. */
    base = MmAllocateContiguousMemorySpecifyCache(bytes, low, high, boundary, MmCached);
    bits = 0;
    physical = 0;
    ok = FALSE;
    if (base) {
        physical = MmGetPhysicalAddress(base).LowPart;
        ok = cacheBits(base, bytes, 0, &bits);
        MmFreeContiguousMemorySpecifyCache(base, bytes, MmCached);
    }
    ++*checks;
    failures += !ok;
    DbgPrint("qcp %s-%u-reuse pcd=%u pwt=%u phys=%08x ok=%u\n",
        cache->Name, number, (bits >> 4) & 1, (bits >> 3) & 1, physical, (unsigned)ok);
    return failures;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    static const QCP_CACHE caches[] = {
        { "cached", MmCached, 0, FALSE },
        { "noncached", MmNonCached, 0x18, FALSE },
        { "unordered", MmNonCachedUnordered, 0x18, FALSE },
        { "wc-refused", MmWriteCombined, 0, TRUE }
    };
    static const QCP_RANGE ranges[] = {
        { 32,     0,         0xffffffffUL, 0 },
        { 4096,   0x100000,  0xffffffffUL, 0x10000 },
        { 16385,  0x100000,  0x00ffffffUL, 0x10000 }
    };
    unsigned c, r, checks = 0, failures = 0;
    (void)driver;
    (void)path;
    if (expectedPaging()) {
        for (c = 0; c < sizeof(caches) / sizeof(caches[0]); ++c)
            for (r = 0; r < sizeof(ranges) / sizeof(ranges[0]); ++r)
                failures += runCase(&caches[c], &ranges[r], r + 1, &checks);
    } else {
        DbgPrint("qcp requires the non-PAE NT self-map\n");
        checks = failures = 1;
    }
    DbgPrint("qcp result checks=%u failures=%u\n", checks, failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
