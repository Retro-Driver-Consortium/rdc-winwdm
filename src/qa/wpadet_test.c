/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wpadet.h"

#define CHECK(x) do { if (!(x)) { \
    printf("wpadet_test: failed line %d\n", __LINE__); return 1; } } while (0)
int main(void)
{
    unsigned char bytes[8200];
    const unsigned char both[] = {0x1d,1,1,0x0d,0x18,1,1,0x0d};
    const unsigned char reversed[] = {0x0d,1,1,0x1d,0x0d,1,1,0x18};
    WpaDet state;
    size_t i, split;
    CHECK(!WpaDetContains(NULL, 0));
    CHECK(!WpaDetContains(both, 3));
    CHECK(!WpaDetContains(both, 4));
    CHECK(!WpaDetContains(both + 4, 4));
    CHECK(!WpaDetContains(reversed, sizeof(reversed)));
    CHECK(WpaDetContains(both, sizeof(both)));
    memset(bytes, 0, sizeof(bytes));
    CHECK(!WpaDetContains(bytes, sizeof(bytes)));
    /* Every alignment, including the very first and last possible windows. */
    for (i = 0; i <= sizeof(bytes) - sizeof(both); ++i) {
        memcpy(bytes + i, both, sizeof(both));
        CHECK(WpaDetContains(bytes, sizeof(bytes)));
        memset(bytes + i, 0, sizeof(both));
    }
    memcpy(bytes + 4094, both, sizeof(both));
    for (split = 4094; split <= 4102; ++split) {
        WpaDetInit(&state);
        WpaDetFeed(&state, bytes, split);
        CHECK(WpaDetFeed(&state, bytes + split, sizeof(bytes) - split));
    }
    WpaDetInit(&state);
    WpaDetFeed(&state, both, 4);
    WpaDetInit(&state);
    CHECK(!WpaDetFeed(&state, both + 4, 4));
    puts("wpadet_test: passed");
    return 0;
}
