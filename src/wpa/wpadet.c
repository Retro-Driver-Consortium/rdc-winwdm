/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wpadet.h"

void WpaDetInit(WpaDet *state)
{
    state->count = 0;
    state->found = 0;
}

int WpaDetFeed(WpaDet *state, const unsigned char *bytes, size_t size)
{
    size_t i;
    for (i = 0; i < size; ++i) {
        if (state->count < 4) {
            state->window[state->count++] = bytes[i];
        } else {
            state->window[0] = state->window[1];
            state->window[1] = state->window[2];
            state->window[2] = state->window[3];
            state->window[3] = bytes[i];
        }
        /* Byte comparisons allow unaligned input on either host word size.
         * Record 0036 section 3.13 names the two NDIS OID values. */
        if (state->count == 4 && state->window[1] == 0x01 &&
            state->window[2] == 0x01 && state->window[3] == 0x0d) {
            if (state->window[0] == 0x1d) state->found |= 1;
            if (state->window[0] == 0x18) state->found |= 2;
        }
    }
    return state->found == 3;
}

int WpaDetContains(const unsigned char *bytes, size_t size)
{
    WpaDet state;
    WpaDetInit(&state);
    return WpaDetFeed(&state, bytes, size);
}
