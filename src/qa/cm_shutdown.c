/* Request an orderly Windows 95 shutdown in the pending-IRP reading.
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
    return ExitWindowsEx(EWX_SHUTDOWN | EWX_FORCE, 0) ? 0 : 1;
}
