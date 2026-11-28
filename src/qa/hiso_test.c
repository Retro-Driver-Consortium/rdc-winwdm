/* Regression checks for WINUSB v4 isochronous frame positions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../host/hiso.h"

int main(void)
{
    uint32_t next[32] = {0};
    unsigned int in = WhIsoEndpoint(0x81), out = WhIsoEndpoint(1);
    assert(in != out);
    assert(WhIsoFrameSpan(0, 1, 16) == 16);
    assert(WhIsoFrameSpan(2, 1, 8) == 1);
    assert(WhIsoFrameSpan(2, 2, 16) == 4);
    assert(WhIsoFrameSpan(3, 4, 1) == 1);
    assert(WhIsoFrameSpan(2, 1, 7) == 0);
    assert(WhIsoFrameSpan(1, 1, 16) == 0);
    assert(WhIsoFrameSpan(2, 17, 16) == 0);

    next[in] += WhIsoFrameSpan(2, 1, 8);
    assert(next[in] == 1 && next[out] == 0);
    next[in] += WhIsoFrameSpan(2, 1, 32);
    assert(next[in] == 5 && next[out] == 0);
    next[in] = UINT32_MAX;
    next[in] += WhIsoFrameSpan(2, 1, 8);
    assert(next[in] == 0);
    puts("WINUSB isochronous frame positions passed");
    return 0;
}
