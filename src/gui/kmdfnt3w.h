/* The KMDF component of the Program Manager wizard and its Uninstall on
 * Windows NT 3.1 to 3.51 (kmdfnt3w.c; design record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_KMDFNT3W_H
#define WK_KMDFNT3W_H
#include "kmdfnt3.h"

/* The receipt (WK_KMDF_RECEIPT_*; OTHER when it cannot be read). */
int WkKmdfReceipt(void);
/* WK_KMDF_OFFERED, or why the component is not offered or not available. */
int WkKmdfAvailable(void);
/* Setup, before the kit's new version is committed (WkKmdfMarkUpgrade). */
int WkKmdfMark(void);
int WkKmdfMarkRemoving(void);   /* WkKmdfMarkRemoval */
/* Setup: keep the framework (the box ticked) or remove it; upgrade after a
 * committed kit refresh. Uninstall: removal. Messages unless silent;
 * *restart when Windows must restart first. Returns WK_KMDF_DONE or why
 * not (WK_KMDF_FAILED, WK_KMDF_RESTART, WK_KMDF_UNAVAILABLE). */
int WkKmdfApply(HWND owner, int keep, int upgrade, int silent, BOOL *restart);
#endif
