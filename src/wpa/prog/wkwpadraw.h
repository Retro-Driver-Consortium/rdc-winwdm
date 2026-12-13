/* wkwpadraw.h - the network's picture (design record 0126, section 6.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPADRAW_H
#define WINWDM_WKWPADRAW_H

#define WKDRAW_CELL    16
#define WKDRAW_IMAGES  12   /* 0 to 5 bars open, then 0 to 5 bars locked */

/* The image of a row in WkDrawStrip's order. */
#define WKDRAW_IMAGE(bars, locked) ((locked) ? 6 + (bars) : (bars))

/* Whether high contrast is on; 0 where the system cannot say. */
int WkDrawHighContrast(void);

/* Draws one picture in the 16 by 16 cell at x, y. */
void WkDrawNetwork(HDC dc, int x, int y, int bars, int locked, int selected, int highContrast);

/* The 12 pictures side by side on mask, for an image list's AddMasked; NULL
 * on failure. The caller deletes it. */
HBITMAP WkDrawStrip(HDC reference, COLORREF mask, int highContrast);

#endif
