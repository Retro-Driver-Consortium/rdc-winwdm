/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WPADET_H
#define WK_WPADET_H
#include <stddef.h>
/* The rolling window keeps matches that cross a file read boundary. */
typedef struct WpaDet {
    unsigned char window[4];
    unsigned count, found;
} WpaDet;
void WpaDetInit(WpaDet *state);
int WpaDetFeed(WpaDet *state, const unsigned char *bytes, size_t size);
int WpaDetContains(const unsigned char *bytes, size_t size);
#endif
