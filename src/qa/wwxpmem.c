/* Guest probe for contiguous placement and address queries in record 0063.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define PROBE_PAGES 3
#define PROBE_LIMIT 0x00ffffffUL

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PHYSICAL_ADDRESS highest, first, physical;
    PUCHAR base;
    ULONG offset, failures = 0;

    (void)driver;
    (void)registry;
    highest.QuadPart = PROBE_LIMIT;
    base = MmAllocateContiguousMemory(PROBE_PAGES * PAGE_SIZE, highest);
    if (!base) {
        DbgPrint("WWXPMEM: allocation below %08lx failed\r\n", PROBE_LIMIT);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    first = MmGetPhysicalAddress(base);
    if (first.HighPart || (first.LowPart & (PAGE_SIZE - 1)) ||
        first.LowPart > PROBE_LIMIT - (PROBE_PAGES * PAGE_SIZE - 1))
        ++failures;
    for (offset = 0; offset < PROBE_PAGES * PAGE_SIZE; offset += PAGE_SIZE) {
        physical = MmGetPhysicalAddress(base + offset);
        if (physical.HighPart || physical.LowPart != first.LowPart + offset) ++failures;
        base[offset] = (UCHAR)(offset / PAGE_SIZE + 1);
#if defined(WK_PROBE_VALID) || defined(WK_PROBE_OWNED)
        if (!MmIsAddressValid(base + offset)) ++failures;
#endif
#ifdef WK_PROBE_OWNED
        if (!MmIsNonPagedSystemAddressValid(base + offset)) ++failures;
#endif
    }
    for (offset = 0; offset < PROBE_PAGES * PAGE_SIZE; offset += PAGE_SIZE)
        if (base[offset] != (UCHAR)(offset / PAGE_SIZE + 1)) ++failures;
    physical = MmGetPhysicalAddress(base + PROBE_PAGES * PAGE_SIZE - 1);
    if (physical.HighPart || physical.LowPart != first.LowPart + PROBE_PAGES * PAGE_SIZE - 1)
        ++failures;
    MmFreeContiguousMemory(base);
    DbgPrint("WWXPMEM: physical=%08lx..%08lx failures=%lu\r\n",
        first.LowPart, physical.LowPart, failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
