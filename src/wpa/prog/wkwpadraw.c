/* wkwpadraw.c - the network's picture in the Wi-Fi client windows below XP
 * (design record 0126, section 6.1): five bars rising left to right and, for
 * a secured network, a padlock, drawn at run time with GDI calls NT 3.1 and
 * Windows 95 have, this repository's own artwork. Colours follow the
 * system's: the filled bars green unless high contrast is on, the rest in
 * the system colours, all in the highlight text colour in a selected row.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkwpadraw.h"

#ifndef SPI_GETHIGHCONTRAST
#define SPI_GETHIGHCONTRAST 66
#endif
#ifndef HCF_HIGHCONTRASTON
#define HCF_HIGHCONTRASTON 1
#endif

typedef struct WkHighContrast {
    UINT cbSize;
    DWORD dwFlags;
    LPSTR lpszDefaultScheme;
} WkHighContrast;

int WkDrawHighContrast(void)
{
    WkHighContrast hc;
    hc.cbSize = sizeof(hc);
    hc.dwFlags = 0;
    hc.lpszDefaultScheme = NULL;
    /* Fails where the system has no such query: contrast is then off. */
    if (!SystemParametersInfoA(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) return 0;
    return (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

static void box(HDC dc, int left, int top, int right, int bottom, COLORREF colour, int filled)
{
    RECT r;
    HBRUSH brush = CreateSolidBrush(colour);
    if (!brush) return;
    if (filled) {
        r.left = left; r.top = top; r.right = right; r.bottom = bottom;
        FillRect(dc, &r, brush);
    } else {
        r.left = left; r.top = top; r.right = right; r.bottom = top + 1; FillRect(dc, &r, brush);
        r.top = bottom - 1; r.bottom = bottom; FillRect(dc, &r, brush);
        r.top = top; r.right = left + 1; FillRect(dc, &r, brush);
        r.left = right - 1; r.right = right; FillRect(dc, &r, brush);
    }
    DeleteObject(brush);
}

void WkDrawNetwork(HDC dc, int x, int y, int bars, int locked, int selected, int highContrast)
{
    static const int heights[5] = { 3, 5, 7, 9, 11 };
    COLORREF on, off, lock;
    int i, left, bottom;
    if (selected) {
        on = off = lock = GetSysColor(COLOR_HIGHLIGHTTEXT);
    } else if (highContrast) {
        on = off = lock = GetSysColor(COLOR_WINDOWTEXT);
    } else {
        on = RGB(0, 128, 0);
        off = GetSysColor(COLOR_GRAYTEXT);
        /* NT 3.x may answer no grey text colour. */
        if (off == 0) off = GetSysColor(COLOR_BTNSHADOW);
        lock = GetSysColor(COLOR_WINDOWTEXT);
    }
    bottom = y + 13;
    for (i = 0; i < 5; i++) {
        left = x + 1 + i * 3;
        box(dc, left, bottom - heights[i], left + 2, bottom, i < bars ? on : off, i < bars);
    }
    if (locked) {
        /* the shackle, then the body, at the cell's lower right */
        box(dc, x + 11, y + 9, x + 14, y + 12, lock, 0);
        box(dc, x + 10, y + 11, x + 15, y + 15, lock, 1);
    }
}

HBITMAP WkDrawStrip(HDC reference, COLORREF mask, int highContrast)
{
    HDC dc;
    HBITMAP bitmap, old;
    RECT all;
    HBRUSH brush;
    int i;
    dc = CreateCompatibleDC(reference);
    if (!dc) return NULL;
    bitmap = CreateCompatibleBitmap(reference, WKDRAW_CELL * WKDRAW_IMAGES, WKDRAW_CELL);
    if (!bitmap) { DeleteDC(dc); return NULL; }
    old = (HBITMAP)SelectObject(dc, bitmap);
    all.left = 0; all.top = 0; all.right = WKDRAW_CELL * WKDRAW_IMAGES; all.bottom = WKDRAW_CELL;
    brush = CreateSolidBrush(mask);
    if (brush) { FillRect(dc, &all, brush); DeleteObject(brush); }
    for (i = 0; i < WKDRAW_IMAGES; i++)
        WkDrawNetwork(dc, i * WKDRAW_CELL, 0, i % 6, i >= 6, 0, highContrast);
    SelectObject(dc, old);
    DeleteDC(dc);
    return bitmap;
}
