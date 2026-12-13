/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define LAST_BYTE (~(ULONGLONG)0)

/* A failed endpoint or iterator check must never dereference the result. */
static BOOLEAN atRange(PRTL_RANGE range, ULONGLONG start, ULONGLONG end, PVOID owner)
{
    return range && range->Start == start && range->End == end && range->Owner == owner;
}

static BOOLEAN acceptOwner(PVOID context, PRTL_RANGE range)
{
    return context == range->Owner;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    RTL_RANGE_LIST list, copy, inverted;
    RTL_RANGE_LIST_ITERATOR iter;
    PRTL_RANGE range = NULL;
    ULONGLONG found = 0;
    BOOLEAN available = FALSE;
    ULONG failures = 0;
    PVOID owner = &list;
    (void)driver;
    (void)registry;

    RtlInitializeRangeList(&list);
    if (list.Count || list.ListHead.Flink != &list.ListHead || list.ListHead.Blink != &list.ListHead)
        ++failures;
    if (!NT_SUCCESS(RtlAddRange(&list, 0, 1, 1, 0, NULL, owner))) ++failures;
    if (!NT_SUCCESS(RtlAddRange(&list, LAST_BYTE, LAST_BYTE, 2, 0, NULL, owner))) ++failures;
    if (NT_SUCCESS(RtlAddRange(&list, 1, 2, 0, 0, NULL, &copy)) || list.Count != 2) ++failures;
    if (!NT_SUCCESS(RtlGetFirstRange(&list, &iter, &range)) || !atRange(range, 0, 1, owner))
        ++failures;
    else if (!NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)) ||
             !atRange(range, LAST_BYTE, LAST_BYTE, owner))
        ++failures;
    else {
        if (!NT_SUCCESS(RtlGetNextRange(&iter, &range, FALSE)) || !atRange(range, 0, 1, owner))
            ++failures;
        else if (!NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)) ||
                 !atRange(range, LAST_BYTE, LAST_BYTE, owner))
            ++failures;
        else {
            RtlGetNextRange(&iter, &range, TRUE);
            if (range) ++failures;
        }
    }

    if (!NT_SUCCESS(RtlIsRangeAvailable(&list, 1, 1, 0, 0, NULL, NULL, &available)) || available)
        ++failures;
    if (!NT_SUCCESS(RtlIsRangeAvailable(&list, 1, 1, 0, 0, owner, acceptOwner, &available)) || !available)
        ++failures;
    if (!NT_SUCCESS(RtlFindRange(&list, 8, 11, 4, 8, 0, 0, NULL, NULL, &found)) || found != 8)
        ++failures;
    if (NT_SUCCESS(RtlFindRange(&list, LAST_BYTE - 1, LAST_BYTE, 2, 1, 0, 0, NULL, NULL, &found)))
        ++failures;

    RtlInitializeRangeList(&copy);
    if (!NT_SUCCESS(RtlCopyRangeList(&copy, &list)) || copy.Count != 2) ++failures;
    RtlInitializeRangeList(&inverted);
    if (!NT_SUCCESS(RtlInvertRangeList(&inverted, &list)) || inverted.Count != 1 ||
        !NT_SUCCESS(RtlGetFirstRange(&inverted, &iter, &range)) || !range ||
        range->Start != 2 || range->End != LAST_BYTE - 1)
        ++failures;
    RtlFreeRangeList(&inverted);

    if (NT_SUCCESS(RtlDeleteRange(&list, 0, 1, &copy)) || list.Count != 2) ++failures;
    if (!NT_SUCCESS(RtlGetFirstRange(&list, &iter, &range)) || !range)
        ++failures;
    else if (!NT_SUCCESS(RtlDeleteRange(&list, 0, 1, owner)) || list.Count != 1)
        ++failures;
    else if (NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)))
        ++failures;
    if (!NT_SUCCESS(RtlDeleteOwnersRanges(&list, owner)) || list.Count || copy.Count != 2)
        ++failures;
    RtlFreeRangeList(&copy);
    RtlFreeRangeList(&list);
    if (copy.Count || list.Count) ++failures;

    RtlInitializeRangeList(&list);
    RtlInitializeRangeList(&inverted);
    if (RtlInvertRangeList(&inverted, &list) != STATUS_SUCCESS || inverted.Count ||
        inverted.ListHead.Flink != &inverted.ListHead || inverted.ListHead.Blink != &inverted.ListHead)
        ++failures;
    RtlFreeRangeList(&inverted);

    DbgPrint("WWXPRNG: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
