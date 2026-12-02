/* Guest probe for the native noncached allocation and its paired free.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    const SIZE_T bytes = PAGE_SIZE + 1;
    volatile UCHAR *base;
    ULONG failures = 0;

    (void)driver;
    (void)registry;
    base = MmAllocateNonCachedMemory(bytes);
    if (!base) {
        DbgPrint("WWXPNC: noncached allocation failed\r\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if ((ULONG_PTR)base & (PAGE_SIZE - 1)) ++failures;
    base[0] = 0xa5;
    base[PAGE_SIZE] = 0x5a;
    if (base[0] != 0xa5 || base[PAGE_SIZE] != 0x5a) ++failures;
    DbgPrint("WWXPNC: base=%p failures=%lu\r\n", (PVOID)base, failures);
    MmFreeNonCachedMemory((PVOID)base, bytes);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
