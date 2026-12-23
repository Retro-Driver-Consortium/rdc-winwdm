/* WKPAGE95.SYS: the image paging names a hosted driver imports (design
 * record 0187). From DriverEntry it asks MmPageEntireDriver about an address
 * of its own code, the first byte of its image, its last byte and an
 * address in no image, calls MmResetDriverPaging, and prints one line
 * through DbgPrint, which the host copies to its log:
 *
 *   wkpage95: base <hex> code <hex> first <hex> last <hex> outside <hex>: <n> checks, <m> failed
 *
 * It loads on NT too, where the system's own routines answer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    PUCHAR start = (PUCHAR)driver->DriverStart;
    ULONG size = driver->DriverSize, failed = 0;
    PVOID code, first, last, outside;
    (void)path;
    driver->DriverUnload = unload;
    code = MmPageEntireDriver((PVOID)DriverEntry);
    first = MmPageEntireDriver(start);
    last = size ? MmPageEntireDriver(start + size - 1) : NULL;
    /* A user address with no page behind it in the system's context, which
     * no hosted image occupies (record 0007's fault tests use it too). */
    outside = MmPageEntireDriver((PVOID)0x7FF00000);
    MmResetDriverPaging((PVOID)DriverEntry);
    if (code != start) ++failed;
    if (last != start) ++failed;
    if (outside != NULL) ++failed;
    if (first != start) ++failed;
    DbgPrint("wkpage95: base %p code %p first %p last %p outside %p: 4 checks, %u failed\n",
             start, code, first, last, outside, failed);
    return STATUS_SUCCESS;
}
