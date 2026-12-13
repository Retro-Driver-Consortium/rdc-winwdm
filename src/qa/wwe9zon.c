/* Import and exercise both zone names on an x86 guest.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9ZON"
#include "wwxpe9.h"

static int CheckedFailure(int failed)
{
    CHECK(!failed);
    return failed;
}

extern NTSTATUS (NTAPI *_imp__ExInitializeZone)(PZONE_HEADER, ULONG, PVOID, ULONG);
extern NTSTATUS (NTAPI *_imp__ExExtendZone)(PZONE_HEADER, PVOID, ULONG);

static ULONGLONG buffers[14];

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ZONE_HEADER zone;
    PUCHAR first = (PUCHAR)buffers;
    PUCHAR second = first + 48;
    PVOID got;
    NTSTATUS odd;
    (void)driver;
    (void)registry;
    BEGIN();

    /* Retail Me may accept an odd segment size. Record that difference
       before checking the valid layout on every edition. */
    RtlFillMemory(&zone, sizeof(zone), 0x5a);
    first[0] = 0x5a;
    odd = _imp__ExInitializeZone(&zone, 16, first, 25);
    LOG("odd zone status", odd);
    if (CheckedFailure(!!(!NT_SUCCESS(odd) && (zone.TotalSegmentSize != 0x5a5a5a5a || first[0] != 0x5a)))) {}
    second[40] = 0x55;
    if (CheckedFailure(!!(_imp__ExInitializeZone(&zone, 16, first, 24) != STATUS_SUCCESS))) {}
    else {
        got = ExAllocateFromZone(&zone);   /* statement macro in the XP DDK */
        if (CheckedFailure(!!(zone.TotalSegmentSize != 24 || got != first + 8 || !ExIsFullZone(&zone)))) {}
        if (CheckedFailure(!!(_imp__ExExtendZone(&zone, second, 40) != STATUS_SUCCESS))) {}
        else {
            PVOID one, two;
            one = ExAllocateFromZone(&zone);
            two = ExAllocateFromZone(&zone);
            if (CheckedFailure(!!(zone.TotalSegmentSize != 64 || one != second + 24 || two != second + 8 ||
                !ExIsFullZone(&zone) || second[40] != 0x55))) {}
        }
    }
    FINISH();
}
