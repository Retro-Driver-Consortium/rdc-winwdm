/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wdmrange.h"
#include "wdmsd.h"

typedef struct {
    unsigned int Calls;
    unsigned char Accept;
} CONFLICT_CONTEXT;

static CONFLICT_CONTEXT conflict;
static int owner;
static int failAllocate;

/* Model the x86 DDK /Gz caller independently of WK_RANGE_CALLBACK. */
static unsigned char __attribute__((stdcall)) onConflict(void *context, WK_RANGE *range)
{
    assert(context == &conflict);
    assert(range->Start == 8 && range->End == 11 && range->Owner == &owner);
    ++conflict.Calls;
    return conflict.Accept;
}

_Static_assert(__builtin_types_compatible_p(WK_RANGE_CHECK, __typeof__(&onConflict)),
    "x86 range conflict callback must be stdcall");

void *WkSdAllocate(unsigned long bytes)
{
    return failAllocate ? NULL : malloc(bytes);
}

void WkSdFree(void *block)
{
    free(block);
}

static void *rangeExport(const char *name)
{
    const WK_RTL_EXPORT *entry;

    for (entry = WkRangeExports; entry->Name; ++entry)
        if (!strcmp(entry->Name, name))
            return entry->Address;
    fprintf(stderr, "Missing range export %s\n", name);
    abort();
}

int main(void)
{
    void (WK_RANGE_CALL *init)(WK_RANGE_LIST *) = rangeExport("RtlInitializeRangeList");
    void (WK_RANGE_CALL *clear)(WK_RANGE_LIST *) = rangeExport("RtlFreeRangeList");
    int (WK_RANGE_CALL *add)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned char, unsigned int, void *, void *) = rangeExport("RtlAddRange");
    int (WK_RANGE_CALL *available)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned int, unsigned char, void *, WK_RANGE_CHECK, unsigned char *) =
        rangeExport("RtlIsRangeAvailable");
    int (WK_RANGE_CALL *find)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned int, unsigned int, unsigned int, unsigned char, void *, WK_RANGE_CHECK,
        WK_RANGE_BOUND *) = rangeExport("RtlFindRange");
    const int miss = (int)0xc0000001;
    const int invalid = (int)0xc000000d;
    const int noMemory = (int)0xc000009a;
    const int conflictStatus = (int)0xc0000282;
    const WK_RANGE_BOUND top = ~(WK_RANGE_BOUND)0;
    WK_RANGE_LIST list;
    WK_RANGE_BOUND start = 0;
    unsigned char isFree = 1;

    init(&list);
    assert(find(&list, top, top, 1, 1, 0, 0, NULL, NULL, &start) == 0 && start == top);
    assert(find(&list, top - 1, top, 2, 2, 0, 0, NULL, NULL, &start) == 0 && start == top - 1);
    assert(add(&list, 8, 11, 0, 0, NULL, &owner) == 0);

    assert(available(&list, 8, 11, 0, 0, &conflict, onConflict, &isFree) == 0);
    assert(conflict.Calls == 1 && !isFree);
    assert(find(&list, 8, 11, 4, 4, 0, 0, &conflict, onConflict, &start) == miss);
    assert(conflict.Calls == 2);

    conflict.Accept = 1;
    assert(available(&list, 8, 11, 0, 0, &conflict, onConflict, &isFree) == 0);
    assert(conflict.Calls == 3 && isFree);
    assert(find(&list, 8, 11, 4, 4, 0, 0, &conflict, onConflict, &start) == 0);
    assert(conflict.Calls == 4 && start == 8);

    start = 0x1234;
    assert(find(&list, 9, 11, 3, 4, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, top - 2, top, 1, 4, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, 10, 9, 1, 1, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, 8, 11, 5, 1, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, 8, 11, 0, 1, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, 8, 11, 4, 0, 0, 0, NULL, NULL, &start) == invalid);
    assert(find(&list, 1, 11, 4, 8, 0, 0, NULL, NULL, &start) == miss);
    assert(start == 0x1234);
    assert(find(&list, top - 4, top, 1, 4, 0, 0, NULL, NULL, &start) == 0);
    assert(start == top - 3);

    assert(add(&list, 12, 12, 0, 0x80000004U, NULL, &owner) == 0);
    assert(add(&list, 12, 12, 0, 0x80000004U, NULL, NULL) == conflictStatus);
    assert(add(&list, 13, 12, 0, 0x80000004U, NULL, &owner) == invalid);
    failAllocate = 1;
    assert(add(&list, 13, 13, 0, 0x80000004U, NULL, &owner) == noMemory);
    assert(list.Count == 2);
    failAllocate = 0;
    assert(add(&list, top, top, 0, 0, NULL, &owner) == 0);
    assert(find(&list, top, top, 1, 1, 0, 0, NULL, NULL, &start) == miss);
    clear(&list);
    puts("PASS: x86 range conflict callback ABI and XP range statuses");
    return 0;
}
