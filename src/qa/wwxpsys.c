/* Read the native data cells used by Windows 2000 adopted images.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern const ULONG *_imp__HalDispatchTable;
extern const volatile BOOLEAN *_imp__KdDebuggerEnabled;
extern PVOID const *_imp__MmSystemRangeStart;
extern const volatile BOOLEAN *_imp__NlsMbOemCodePageTag;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    const ULONG *table = _imp__HalDispatchTable;
    PVOID const *range = _imp__MmSystemRangeStart;
    const volatile BOOLEAN *debugger = _imp__KdDebuggerEnabled;
    const volatile BOOLEAN *oem = _imp__NlsMbOemCodePageTag;
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    if (!table || ((ULONG_PTR)table & 3) || *table != 2) ++failures;
    if (!range || ((ULONG_PTR)range & 3) || (ULONG_PTR)*range != 0x80000000UL) ++failures;
    if (!debugger || !oem || debugger == oem || *debugger > TRUE || *oem > TRUE) ++failures;
    DbgPrint("WWXPSYS: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
