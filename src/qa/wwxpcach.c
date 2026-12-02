/* SpecifyCache guest probe for hosted and native WDM bindings.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

static ULONG failures;

static PHYSICAL_ADDRESS physical(ULONG address)
{
    PHYSICAL_ADDRESS p;
    p.QuadPart = 0;
    p.LowPart = address;
    return p;
}

static VOID probe(MEMORY_CACHING_TYPE cache, BOOLEAN required)
{
    const ULONG bytes = 0x2000, lowest = 0x100000, highest = 0xffffff, boundary = 0x10000;
    PVOID address;
    PHYSICAL_ADDRESS start, last;
    BOOLEAN placed;

    address = MmAllocateContiguousMemorySpecifyCache(bytes, physical(lowest), physical(highest),
        physical(boundary), cache);
    if (!address) {
        DbgPrint("WWXPCACH: cache %lu refused%s\r\n", (ULONG)cache, required ? " FAIL" : "");
        if (required) ++failures;
        return;
    }
    start = MmGetPhysicalAddress(address);
    last = MmGetPhysicalAddress((PUCHAR)address + bytes - 1);
    placed = (BOOLEAN)(!start.HighPart && !last.HighPart && start.LowPart >= lowest &&
        start.LowPart <= highest - bytes + 1 && last.LowPart == start.LowPart + bytes - 1 &&
        (start.LowPart & ~(boundary - 1)) == (last.LowPart & ~(boundary - 1)) &&
        !(start.LowPart & (PAGE_SIZE - 1)));
    DbgPrint("WWXPCACH: cache %lu start=%08lx end=%08lx placement %s\r\n",
        (ULONG)cache, start.LowPart, last.LowPart, placed ? "PASS" : "FAIL");
    if (!placed) ++failures;
    MmFreeContiguousMemorySpecifyCache(address, bytes, cache);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID impossible;
    PHYSICAL_ADDRESS low = physical(0x200000), high = physical(0x1fffff), zero = physical(0);

    (void)driver;
    (void)registry;
    probe(MmCached, TRUE);
    probe(MmNonCached, FALSE);
    probe(MmWriteCombined, FALSE);
    impossible = MmAllocateContiguousMemorySpecifyCache(PAGE_SIZE, low, high, zero, MmCached);
    if (impossible) {
        ++failures;
        MmFreeContiguousMemorySpecifyCache(impossible, PAGE_SIZE, MmCached);
    }
    probe(MmCached, TRUE);
    DbgPrint("WWXPCACH: %lu failures\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
