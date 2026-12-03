/* Read separate typed address-limit imports on a standard x86 split.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern PVOID const *_imp__MmHighestUserAddress;
extern const ULONG *_imp__MmUserProbeAddress;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID const *highest = _imp__MmHighestUserAddress;
    const ULONG *probe = _imp__MmUserProbeAddress;
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!highest || !probe || (((ULONG_PTR)highest | (ULONG_PTR)probe) & 3) ||
        (const void *)highest == (const void *)probe) ++failures;
    else if ((ULONG_PTR)*highest != 0x7ffeffffUL || *probe != 0x7fff0000UL ||
             (ULONG_PTR)*highest + 1 != *probe) ++failures;
    DbgPrint("WWXPADR: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
