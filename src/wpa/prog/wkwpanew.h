/* wkwpanew.h - the new-shell window of WKWPA.EXE (design record 0126,
 * section 3.1), for Windows 95, 98, ME, NT 4.0 and 2000, and what wkwpa.c
 * and wkwpanew.c give each other. wkwpa.c keeps the start, the transport,
 * the notification area, the state, failure, notice and renew lines, the
 * adapter choice and the Wireless Zero Configuration button, as for today's
 * window; wkwpanew.c the list and its commands.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWPANEW_H
#define WINWDM_WKWPANEW_H

#include "wkwpadlg.h"
#include "../../include/rdckver.h"

/* wkwpanew.c gives wkwpa.c: */

/* Makes the window from the template WKID_DLG_MAIN, of the class wkwpa.c
 * registered; NULL when it could not. */
HWND WkNewCreate(HINSTANCE instance, const WkDlgIo *io);

/* The adapter as wkwpa.c's ReadAdapters found it. */
void WkNewAdapter(int ok, int unsupported);

/* A STATUS just read; hidden: the window is hidden or minimized, when a
 * change of state is told by a balloon (record 0126, section 4.6). */
void WkNewStatus(WkUiStatus *status, int hidden);

/* Another adapter was selected: the network last joined no longer marks the
 * row being connected. */
void WkNewLastStale(void);

/* A failure line of an event; told by a balloon when hidden. */
void WkNewNotice(const char *text, int hidden);

/* Reads the lists and redraws the rows. */
int WkNewRead(void);

/* The Connect button and the reason line for the selected row. */
void WkNewSelection(void);

/* A WM_COMMAND of the window's own controls: 1 when it was the list's or
 * Connect, Add a hidden network, Advanced or Escape; 0 for the rest, which
 * wkwpa.c handles as today. */
int WkNewCommand(int id, int notice);

/* At the end, after the window is gone: the image list and COMCTL32.DLL. */
void WkNewEnd(void);

/* wkwpa.c gives wkwpanew.c: */

/* Reads STATUS and then the lists, as a refresh after a command. */
void WkAppRefresh(void);

/* Shows text in a balloon from the notification icon where the shell has
 * balloons (SHELL32.DLL 5.0 and later); else nothing. */
void WkAppBalloon(const char *text);

#endif
