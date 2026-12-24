/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_HOSTED_WIN_H
#define WK_HOSTED_WIN_H

#include <windows.h>
#include "hosted.h"
#include "../include/wkdrvset.h"

BOOL WkHostedCreate(HWND w, HINSTANCE instance, int id);
void WkHostedRefresh(HWND w);
BOOL WkHostedTimer(HWND w, WPARAM id);
void WkHostedPlace(int left, int top, int width, int height);
void WkHostedShow(BOOL visible);
void WkHostedCommand(WPARAM wp);
void WkHostedDestroy(HWND w);
#ifdef WK_DRIVER_SETUP
BOOL WkHostedReading(void);
/* What was read last. */
const WkHosted *WkHostedList(void);
#endif

#endif
