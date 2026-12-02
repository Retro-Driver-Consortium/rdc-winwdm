/* Import and exercise both zone names on an x86 guest.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__ExInitializeZone)(PZONE_HEADER, ULONG, PVOID, ULONG);
extern NTSTATUS (NTAPI *_imp__ExExtendZone)(PZONE_HEADER, PVOID, ULONG);

static ULONGLONG buffers[14];

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ZONE_HEADER zone;
    PUCHAR first = (PUCHAR)buffers;
    PUCHAR second = first + 48;
    ULONG failures = 0;
    PVOID got;
    (void)driver;
    (void)registry;

    second[40] = 0x55;
    if (_imp__ExInitializeZone(&zone, 16, first, 32) != STATUS_SUCCESS)
        ++failures;
    else {
        got = ExAllocateFromZone(&zone);   /* statement macro in the XP DDK */
        if (zone.TotalSegmentSize != 24 || got != first + 8 || !ExIsFullZone(&zone)) ++failures;
        if (_imp__ExInitializeZone(&zone, 12, second, 40) != STATUS_INVALID_PARAMETER ||
            zone.SegmentList.Next != (PSINGLE_LIST_ENTRY)first) ++failures;
        if (NT_SUCCESS(_imp__ExExtendZone(&zone, second + 4, 40)) ||
            zone.TotalSegmentSize != 24 || !ExIsFullZone(&zone)) ++failures;
        if (_imp__ExExtendZone(&zone, second, 40) != STATUS_SUCCESS)
            ++failures;
        else {
            PVOID one, two;
            one = ExAllocateFromZone(&zone);
            two = ExAllocateFromZone(&zone);
            if (zone.TotalSegmentSize != 64 || one != second + 24 || two != second + 8 ||
                !ExIsFullZone(&zone) || second[40] != 0x55) ++failures;
        }
    }
    DbgPrint("WWXPZON: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
