/* Native cases for the host's shutdown order (design record 0048).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "../host/hshutdown.h"

static unsigned checks, failures;
#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) { ++failures; printf("line %u: %s\n", (unsigned)__LINE__, #expr); } \
} while (0)

#define MAX_NODES 8

typedef struct NODE {
    int Number;
    struct NODE *Parent, *Child, *Sibling, *Next;
} NODE;

typedef struct {
    int Unanswered;
    unsigned Count;
    int Order[MAX_NODES];
} TRACE;

static void *child(void *node) { return ((NODE *)node)->Child; }
static void *sibling(void *node) { return ((NODE *)node)->Sibling; }
static void *parent(void *node) { return ((NODE *)node)->Parent; }
static void *next(void *node) { return ((NODE *)node)->Next; }

static int power(void *context, void *node)
{
    TRACE *trace = context;
    int number = ((NODE *)node)->Number;
    if (trace->Count < MAX_NODES) trace->Order[trace->Count] = number;
    ++trace->Count;
    return number != trace->Unanswered;
}

static void run(const int *parents, unsigned count, int postFlush, int unanswered,
                const int *expected, unsigned length, int rootsReady)
{
    const WH_TREE_OPS ops = { child, sibling, parent };
    NODE nodes[MAX_NODES] = {{0}};
    TRACE trace = { unanswered, 0, {0} };
    unsigned i;
    int ready = 0;
    for (i = 0; i < count; ++i) {
        nodes[i].Number = (int)i;
        nodes[i].Next = i + 1 < count ? &nodes[i + 1] : NULL;
        if (parents[i] >= 0) {
            NODE **link;
            nodes[i].Parent = &nodes[parents[i]];
            for (link = &nodes[i].Parent->Child; *link; link = &(*link)->Sibling) {}
            *link = &nodes[i];
        }
    }
    if (WhShutdownPowerAllowed(postFlush))
        ready = WhShutdownOrder(&ops, count ? nodes : NULL, next, power, &trace);
    CHECK(ready == rootsReady);
    CHECK(trace.Count == length);
    for (i = 0; i < length; ++i) CHECK(trace.Order[i] == expected[i]);
}

int main(void)
{
    const int disk[] = {-1, 0};
    const int diskOrder[] = {1, 0};
    const int hubs[] = {-1, 0, 1, 2, 1, 0};
    const int hubsOrder[] = {3, 2, 4, 1, 5, 0};
    const int forest[] = {-1, 0, 1, -1, 3, 3, -1};
    const int forestOrder[] = {2, 1, 4, 5, 0, 3, 6};
    const int timedOutOrder[] = {2, 4, 5};

    run(NULL, 0, 1, -1, NULL, 0, 1);
    run(disk, 2, 0, -1, NULL, 0, 0);
    run(disk, 2, 1, -1, diskOrder, 2, 1);
    run(hubs, 6, 1, -1, hubsOrder, 6, 1);
    run(forest, 7, 1, -1, forestOrder, 7, 1);
    run(forest, 7, 1, 2, timedOutOrder, 3, 0);
    run(forest, 7, 1, 0, forestOrder, 7, 1);
    printf("hshutdown: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
