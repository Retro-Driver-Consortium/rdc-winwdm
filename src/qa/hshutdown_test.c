/* Native cases for the host's shutdown notice (design record 0048).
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

int main(void)
{
    volatile long claimed = 0;

    CHECK(WhClaimShutdownNotice(&claimed));
    CHECK(claimed == 1);
    /* The first dispatch is still waiting for its worker. */
    CHECK(!WhClaimShutdownNotice(&claimed));
    /* The first wait expired with its worker still outstanding. */
    CHECK(!WhClaimShutdownNotice(&claimed));
    /* Completing the worker does not release the claim. */
    CHECK(!WhClaimShutdownNotice(&claimed));
    CHECK(claimed == 1);

    printf("hshutdown: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
