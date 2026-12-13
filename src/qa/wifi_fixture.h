/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WIFI_FIXTURE_H
#define WIFI_FIXTURE_H

#include <time.h>

/* Test-only text with a stable sort order by index and a varying suffix. */
static void WifiFixture(char *out, unsigned length, unsigned index)
{
    static unsigned long seed;
    static const char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    unsigned long state;
    unsigned i;

    if (!seed) seed = (unsigned long)time(NULL) | 1u;
    state = seed ^ index;
    if (length) out[0] = alphabet[index % (sizeof(alphabet) - 1)];
    for (i = 1; i < length; ++i) {
        state = state * 1664525u + 1013904223u;
        out[i] = alphabet[(state >> 16) % (sizeof(alphabet) - 1)];
    }
    out[length] = 0;
}

#endif
