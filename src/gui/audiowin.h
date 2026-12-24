/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_AUDIO_WIN_H
#define WK_AUDIO_WIN_H

#include <windows.h>

#define WK_AUDIO_FIRST 140              /* the page's control IDs */
#define WK_AUDIO_VOLUME 140
#define WK_AUDIO_MIXER 141
#define WK_AUDIO_GROUP 142
#define WK_AUDIO_QUALITY 143            /* and the two after it */
#define WK_AUDIO_APPLY 146
#define WK_AUDIO_SUMMARY 147            /* the tab buttons */
#define WK_AUDIO_TAB 148

/* Draws or measures one text; returns the y below it. */
typedef int (*WK_AUDIO_TEXT)(HDC dc, int left, int top, int right, const char *text, COLORREF color, BOOL draw);

BOOL WkAudioCreate(HWND w, HINSTANCE instance);
/* The tab chosen: 0 the summary, 1 the audio page. */
int WkAudioPageShown(void);
/* The page of another file is shown: no tab here is chosen. */
void WkAudioSelect(int page, BOOL chosen);
/* The tab row; returns the y below it. */
int WkAudioTabs(int left, int top, int height, int width, BOOL draw);
/* bottom is where the footer starts: the page is set closer when it would not fit. */
void WkAudioLayout(HDC dc, int left, int top, int right, int bottom, int row, BOOL draw, WK_AUDIO_TEXT text);
/* Apply, in the footer, on the audio page alone. */
void WkAudioApplyButton(int x, int y, int width, int height);
void WkAudioRefresh(void);
/* TRUE when the command is the page's; the caller lays the window out. */
BOOL WkAudioCommandMessage(HWND w, int id);
BOOL WkAudioTimer(HWND w, WPARAM id);
BOOL WkAudioRunning(void);
#ifdef WK_DRIVER_SETUP
/* The Drivers page's, once it is there: all three tabs, off while either page
 * runs a program. */
extern void (*WkAudioTabsEnable)(void);
#endif
void WkAudioDestroy(HWND w);

#endif
