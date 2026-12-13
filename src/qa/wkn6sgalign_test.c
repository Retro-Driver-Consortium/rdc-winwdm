/* The raw scatter-gather storage rule of record 0119, hard-names amendment,
 * built for both pointer widths (mk/ndis.mk): a list at a 4-byte offset
 * is accepted on x86 and refused on x64.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>

typedef uintptr_t ULONG_PTR;
typedef void *PVOID;
#include "../ndis/wkn6sgalign.h"

static int failures;
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

int main(void)
{
    static unsigned long long storage[4];
    const char *base = (const char *)storage;

    CHECK(WK6_SG_LIST_ALIGNED(base));
    CHECK(!WK6_SG_LIST_ALIGNED(base + 1));
    CHECK(!WK6_SG_LIST_ALIGNED(base + 2));
    CHECK(WK6_SG_LIST_ALIGNED(base + 4) == (sizeof(PVOID) == 4));
    CHECK(WK6_SG_LIST_ALIGNED(base + 8));
    CHECK(!WK6_SG_LIST_ALIGNED(base + 12) == (sizeof(PVOID) == 8));
    printf("wkn6sgalign_test (%u-bit): %s\n", (unsigned)(sizeof(PVOID) * 8),
        failures ? "FAILED" : "6 checks passed");
    return failures != 0;
}
