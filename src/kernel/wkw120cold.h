/* The verified private KMDF pair on the 98 family (record 0101, step 7).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_COLD_H
#define WK_W120_COLD_H

#include "wkw120vxd.h"

#define WK_COLD_USE_PELDR 1L
#define WK_COLD_UNABLE ((long)(int)0xc000026cUL)
#define WK_COLD_RESOURCES ((long)(int)0xc000009aUL)
typedef struct {
    unsigned long Length;
    unsigned char Hash[32];
    WKW120_KMDF_IMAGE Image;
} WK_COLD_METADATA;

typedef struct WK_COLD_BUILD {
    const char *Build;
    WK_COLD_METADATA Images[2];
} WK_COLD_BUILD;

int WkColdEdition(unsigned long vmm, unsigned minor, unsigned long build);
const char *WkColdComponent(const char *path);
const WK_COLD_BUILD *WkColdSelect(const WK_COLD_BUILD *builds, const char *active);
#endif
