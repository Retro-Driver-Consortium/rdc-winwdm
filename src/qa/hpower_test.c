/* Host tests of the legacy NT power queue.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "../host/hpowerpure.h"

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    int devices[3], irps[6], slots[6];
    WH_POWER_QUEUE queue = { 0 };
    WH_POWER_ENTRY first = { 0, &devices[0], &irps[0], &slots[0], 0, 1, 0, 0 };
    WH_POWER_ENTRY next = { 0, &devices[0], &irps[1], &slots[1], 0, 0, 0, 0 };
    WH_POWER_ENTRY third = { 0, &devices[0], &irps[2], &slots[2], 0, 0, 0, 0 };
    WH_POWER_ENTRY lower = { 0, &devices[1], &irps[0], &slots[0], 0, 1, 0, 0 };
    WH_POWER_ENTRY inrush = { 0, &devices[2], &irps[3], &slots[3], 0, 1, 0, 0 };
    WH_POWER_ENTRY system = { 0, &devices[0], &irps[4], &slots[4], 1, 0, 0, 0 };
    WH_POWER_ENTRY last = { 0, &devices[1], &irps[5], &slots[5], 0, 1, 0, 0 };

    CHECK(WhPowerSubmit(&queue, &first));
    CHECK(queue.Inrush == &first);
    WhPowerAppend(&queue, &next);
    CHECK(!WhPowerTryDispatch(&queue, &next));
    WhPowerAppend(&queue, &third);
    CHECK(!WhPowerTryDispatch(&queue, &third));
    WhPowerAppend(&queue, &inrush);
    CHECK(!WhPowerTryDispatch(&queue, &inrush));
    WhPowerAppend(&queue, &system);
    CHECK(WhPowerTryDispatch(&queue, &system));
    CHECK(!WhPowerAdvance(&queue, &irps[0], &slots[1], &devices[0]));
    CHECK(!WhPowerAdvance(&queue, &irps[0], &slots[0], &devices[1]));
    CHECK(WhPowerAdvance(&queue, &irps[0], &slots[0], &devices[0]));
    CHECK(!WhPowerAdvance(&queue, &irps[0], &slots[0], &devices[0]));
    CHECK(!WhPowerTryDispatch(&queue, &third));
    CHECK(WhPowerReady(&queue) == &next);
    CHECK(WhPowerReady(&queue) == NULL);
    WhPowerAppend(&queue, &lower);
    CHECK(WhPowerTryDispatch(&queue, &lower));
    CHECK(WhPowerAdvance(&queue, &irps[0], &slots[0], &devices[1]));
    WhPowerComplete(&queue, &lower);
    CHECK(queue.Inrush == &first);
    CHECK(WhPowerReady(&queue) == NULL);
    WhPowerComplete(&queue, &first);
    CHECK(!WhPowerSubmit(&queue, &last));
    CHECK(WhPowerReady(&queue) == &inrush);
    WhPowerComplete(&queue, &next);
    CHECK(WhPowerReady(&queue) == &third);
    WhPowerComplete(&queue, &system);
    WhPowerComplete(&queue, &third);
    WhPowerComplete(&queue, &inrush);
    CHECK(WhPowerReady(&queue) == &last);
    WhPowerComplete(&queue, &last);
    CHECK(!queue.Head && !queue.Tail && !queue.Inrush);

    /* A waiter for the inrush token cannot block its owner from reaching
     * the same device further down the stack. */
    first.Dispatched = first.Advanced = 0;
    lower.Dispatched = lower.Advanced = 0;
    last.Dispatched = last.Advanced = 0;
    CHECK(WhPowerSubmit(&queue, &first));
    CHECK(!WhPowerSubmit(&queue, &last));
    CHECK(WhPowerSubmit(&queue, &lower));
    CHECK(WhPowerReady(&queue) == NULL);
    WhPowerComplete(&queue, &lower);
    WhPowerComplete(&queue, &first);
    CHECK(WhPowerReady(&queue) == &last);
    WhPowerComplete(&queue, &last);

    if (failures) return 1;
    printf("PASS: %d legacy NT power queue checks\n", checks);
    return 0;
}
