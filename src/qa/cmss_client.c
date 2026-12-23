/* Request one phase of the Windows 95 CONFIGMG QA reading.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "cmss.h"

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR args, int show)
{
    DWORD code, got;
    HANDLE device;
    BOOL ok;

    (void)app;
    (void)previous;
    (void)show;
    if (lstrcmpiA(args, "stop") == 0) code = CMSS_STOP;
    else if (lstrcmpiA(args, "start") == 0) code = CMSS_START;
    else if (lstrcmpiA(args, "status") == 0) code = CMSS_STATUS;
    else if (lstrcmpiA(args, "hdastop") == 0) code = CMSS_HDA_STOP;
    else if (lstrcmpiA(args, "hdastart") == 0) code = CMSS_HDA_START;
    else if (lstrcmpiA(args, "hdastatus") == 0) code = CMSS_HDA_STATUS;
    else return 2;

    device = CreateFileA("\\\\.\\WKCMSS", 0, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) return 3;
    ok = DeviceIoControl(device, code, NULL, 0, NULL, 0, &got, NULL);
    CloseHandle(device);
    /* The debug console records the result of the appy callback. */
    return ok ? 0 : 4;
}
