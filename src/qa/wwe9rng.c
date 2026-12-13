/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9RNG"
#include "wwxpe9.h"

static int CheckedFailure(int failed)
{
    CHECK(!failed);
    return failed;
}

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
    PVOID owner = &list;
    (void)driver;
    (void)registry;
    BEGIN();

    RtlInitializeRangeList(&list);
    LOG("step", 1);
    if (CheckedFailure(!!(list.Count || list.ListHead.Flink != &list.ListHead || list.ListHead.Blink != &list.ListHead))) {}
    LOG("step", 2);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlAddRange(&list, 0, 1, 1, 0, NULL, owner))))) {}
    LOG("step", 3);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlAddRange(&list, LAST_BYTE, LAST_BYTE, 2, 0, NULL, owner))))) {}
    LOG("step", 4);
    if (CheckedFailure(!!(NT_SUCCESS(RtlAddRange(&list, 1, 2, 0, 0, NULL, &copy)) || list.Count != 2))) {}
    LOG("step", 5);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlGetFirstRange(&list, &iter, &range)) || !atRange(range, 0, 1, owner)))) {}
    else if (CheckedFailure(!!(!NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)) ||
             !atRange(range, LAST_BYTE, LAST_BYTE, owner)))) {}
    else {
        if (CheckedFailure(!!(!NT_SUCCESS(RtlGetNextRange(&iter, &range, FALSE)) || !atRange(range, 0, 1, owner)))) {}
        else if (CheckedFailure(!!(!NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)) ||
                 !atRange(range, LAST_BYTE, LAST_BYTE, owner)))) {}
        else {
            RtlGetNextRange(&iter, &range, TRUE);
            if (CheckedFailure(!!(range))) {}
        }
    }

    LOG("step", 6);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlIsRangeAvailable(&list, 1, 1, 0, 0, NULL, NULL, &available)) || available))) {}
    LOG("step", 7);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlIsRangeAvailable(&list, 1, 1, 0, 0, owner, acceptOwner, &available)) || !available))) {}
    LOG("step", 8);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlFindRange(&list, 8, 11, 4, 8, 0, 0, NULL, NULL, &found)) || found != 8))) {}
    LOG("step", 9);
    if (CheckedFailure(!!(NT_SUCCESS(RtlFindRange(&list, LAST_BYTE - 1, LAST_BYTE, 2, 1, 0, 0, NULL, NULL, &found))))) {}

    RtlInitializeRangeList(&copy);
    LOG("step", 10);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlCopyRangeList(&copy, &list)) || copy.Count != 2))) {}
    RtlInitializeRangeList(&inverted);
    LOG("step", 11);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlInvertRangeList(&inverted, &list)) || inverted.Count != 1 ||
        !NT_SUCCESS(RtlGetFirstRange(&inverted, &iter, &range)) || !range ||
        range->Start != 2 || range->End != LAST_BYTE - 1))) {}
    RtlFreeRangeList(&inverted);

    LOG("step", 12);
    if (CheckedFailure(!!(NT_SUCCESS(RtlDeleteRange(&list, 0, 1, &copy)) || list.Count != 2))) {}
    LOG("step", 13);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlGetFirstRange(&list, &iter, &range)) || !range))) {}
    else if (CheckedFailure(!!(!NT_SUCCESS(RtlDeleteRange(&list, 0, 1, owner)) || list.Count != 1))) {}
    else if (CheckedFailure(!!(NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE))))) {}
    LOG("step", 14);
    if (CheckedFailure(!!(!NT_SUCCESS(RtlDeleteOwnersRanges(&list, owner)) || list.Count || copy.Count != 2))) {}
    RtlFreeRangeList(&copy);
    RtlFreeRangeList(&list);
    LOG("step", 15);
    if (CheckedFailure(!!(copy.Count || list.Count))) {}

    RtlInitializeRangeList(&list);
    RtlInitializeRangeList(&inverted);
    LOG("step", 16);
    if (CheckedFailure(!!(RtlInvertRangeList(&inverted, &list) != STATUS_SUCCESS || inverted.Count ||
        inverted.ListHead.Flink != &inverted.ListHead || inverted.ListHead.Blink != &inverted.ListHead))) {}
    RtlFreeRangeList(&inverted);

    FINISH();
}
