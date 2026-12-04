/* Restart the OSR2 stream test guest after installer placement.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR args, int show)
{
    (void)app;
    (void)previous;
    (void)args;
    (void)show;
    /* The Run key's DOS box can otherwise prompt before ending the session. */
    return ExitWindowsEx(EWX_REBOOT | EWX_FORCE, 0) ? 0 : 1;
}
