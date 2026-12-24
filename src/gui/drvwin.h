/* Info's Drivers page on NT 3.1 to 4.0 (design record 0197). Built only with
 * the switch of wkdrvset.h; without it Info is as before.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_DRV_WIN_H
#define WK_DRV_WIN_H

#include <windows.h>
#include "audiowin.h"

#define WK_DRV_MAIN 111                 /* gui.c's own main button, BTN_MAIN */
#define WK_DRV_FIRST 150                /* the page's control IDs */
#define WK_DRV_TAB 150
#define WK_DRV_LIST 151
#define WK_DRV_DETAILS 152
#define WK_DRV_INSTALL 153
#define WK_DRV_UNINSTALL 154
#define WK_DRV_CHOICE 155
#define WK_DRV_GIVEN 156                /* no control: open the package Info was started with */
#define WK_DRV_LAST 156

/* PACKAGE: a folder of RDC INF Converter to install from, or "". */
BOOL WkDriversCreate(HWND w, HINSTANCE instance, const char *package);
/* FALSE where Info has no such page. */
BOOL WkDriversThere(void);
/* 0 another page, 1 the list, 2 the page before an install. */
int WkDriversPage(void);
void WkDriversTab(int x, int y, int width, int height);
void WkDriversLayout(HDC dc, int left, int top, int right, int bottom, int row, int buttonWidth, BOOL draw, WK_AUDIO_TEXT text);
/* The list in hostedwin.c has been read. */
void WkDriversList(void);
/* TRUE when the command was the page's; the caller lays the window out. */
BOOL WkDriversCommand(HWND w, WPARAM wp);
/* The two buttons of the bottom row while page 2 is shown: 1 Install, 0 Cancel. */
BOOL WkDriversAnswer(HWND w, int install);
const char *WkDriversMainLabel(void);
const char *WkDriversCancelLabel(void);
BOOL WkDriversTimer(HWND w, WPARAM id);
BOOL WkDriversRunning(void);
void WkDriversDestroy(HWND w);

#endif
