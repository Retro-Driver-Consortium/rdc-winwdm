/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NATIVE_ADOPT_H
#define WK_NATIVE_ADOPT_H

#include "nativeparse.h"

#define WK_ADOPT_NAME_MAX 400
#define WK_ADOPT_LIST_CAP 4096
/* The header plus up to 16 prefix bytes and one extra CR per name line.
 * Each nonempty name takes at least two bytes in the packed list. */
#define WK_ADOPT_OUTPUT_CAP (WK_ADOPT_LIST_CAP + 17 * (WK_ADOPT_LIST_CAP / 2) + 64)

typedef struct {
    int readable;
    char names[WK_ADOPT_LIST_CAP]; /* NUL-separated, with an extra NUL at the end. */
} WkAdoptList;

typedef enum { WK_ADOPT_DISABLED, WK_ADOPT_ENABLE, WK_RELEASE_ENABLE } WkAdoptButtons;
typedef enum {
    WK_ADOPT_DONE, WK_ADOPT_FAILED, WK_ADOPT_NOT_APPLICABLE, WK_ADOPT_MISSING_USBD
} WkAdoptResult;

int WkAdoptSystem(WkInfoSystem);
int WkAdoptName(const char *);
void WkAdoptInUse(WkAdoptList *, unsigned long exitCode, const char *output);
WkAdoptButtons WkAdoptButtonState(WkInfoSystem, int administrator, int busy,
                                 const WkAdoptList *, const char *name);
WkAdoptResult WkAdoptClassify(unsigned long exitCode);

#endif
