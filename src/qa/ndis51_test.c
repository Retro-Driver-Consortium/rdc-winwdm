/* Host test of the pure parts of the NDIS 5.1 names (src/ndis/ndis51.c,
 * design record 0043, section 3.1): a block pool's size checks, blocks
 * adopted, given back and taken again in order, the link written at an
 * unaligned offset, the pool's count of blocks out, the drain at a destroy
 * leaving nothing; the partial cancel id never 0 and wrapping.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ndis/ndis51.h"

static int failures, checks;
#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

static void validity(void)
{
    CHECK(Wk51PoolValid(sizeof(void *), 0));
    CHECK(!Wk51PoolValid(sizeof(void *) - 1, 0));
    CHECK(!Wk51PoolValid(0, 0));
    CHECK(Wk51PoolValid(64, 64 - sizeof(void *)));
    CHECK(!Wk51PoolValid(64, 64 - sizeof(void *) + 1));
    CHECK(!Wk51PoolValid(64, 0xFFFFu));
}

static void pool(unsigned linkOffset)
{
    WK51_BLOCK_POOL p;
    unsigned char *b[3], *t;
    void *a[3];
    int i, drained = 0;
    Wk51PoolInit(&p, 40, linkOffset, 0x31354B57UL, 0, 77);
    CHECK(Wk51BlockBytes(&p) == WK51_HEAD_SIZE + 40);
    CHECK(WK51_HEAD_SIZE % 8 == 0);
    CHECK(Wk51PoolTake(&p) == 0);
    for (i = 0; i < 3; ++i) {
        a[i] = malloc(Wk51BlockBytes(&p));
        b[i] = Wk51PoolAdopt(&p, a[i]);
        CHECK(b[i] == (unsigned char *)a[i] + WK51_HEAD_SIZE);
        CHECK(Wk51BlockPool(b[i]) == &p);
        CHECK(Wk51BlockSerial(b[i]) == 77);
        CHECK(Wk51BlockAllocation(b[i]) == a[i]);
        memset(b[i], 0xA5, 40);
    }
    CHECK(p.Out == 3);
    Wk51PoolPut(&p, b[0]);
    Wk51PoolPut(&p, b[2]);
    CHECK(p.Out == 1);
    t = Wk51PoolTake(&p);
    CHECK(t == b[2]);                 /* last given back, first taken */
    CHECK(Wk51BlockPool(t) == &p);
    CHECK(p.Out == 2);
    Wk51PoolPut(&p, t);
    Wk51PoolPut(&p, b[1]);
    CHECK(p.Out == 0);
    while ((t = Wk51PoolDrain(&p)) != 0) {
        CHECK(Wk51BlockPool(t) == &p);
        free(Wk51BlockAllocation(t));
        ++drained;
    }
    CHECK(drained == 3);
    CHECK(p.Free == 0);
}

static void cancelIds(void)
{
    unsigned long n;
    int seen[256] = {0};
    for (n = 0; n < 1000; ++n) CHECK(Wk51PartialCancelId(n) != 0);
    for (n = 0; n < 255; ++n) ++seen[Wk51PartialCancelId(n)];
    CHECK(seen[0] == 0);
    for (n = 1; n < 256; ++n) CHECK(seen[n] == 1);
    CHECK(Wk51PartialCancelId(0) == 1);
    CHECK(Wk51PartialCancelId(254) == 255);
    CHECK(Wk51PartialCancelId(255) == 1);
    CHECK(Wk51PartialCancelId(0xFFFFFFFFUL) != 0);
}

int main(void)
{
    validity();
    pool(0);
    pool(3);                          /* a link at an offset not aligned for a pointer */
    pool(40 - sizeof(void *));
    cancelIds();
    printf("ndis51_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
