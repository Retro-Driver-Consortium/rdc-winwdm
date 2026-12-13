/*
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <winioctl.h>

/* Shared with the non-PnP WKKMDFT driver. */
#define IOCTL_WKK_SECURITY CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_WRITE_ACCESS)

static void printResult(const char *operation, DWORD error)
{
    static const char hex[] = "0123456789abcdef";
    char line[48];
    DWORD length = 0, written;
    unsigned i;

    while (*operation) line[length++] = *operation++;
    line[length++] = ' ';
    for (i = 0; i < 8; ++i) {
        line[length++] = hex[error >> 28];
        error <<= 4;
    }
    line[length++] = '\r';
    line[length++] = '\n';
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, length, &written, NULL);
}

void __cdecl start(void)
{
    HANDLE device;
    DWORD bytes, error;

    device = CreateFileA("\\\\.\\WKKMDFT", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        printResult("WKKMDFT open error", GetLastError());
        ExitProcess(1);
    }
    if (DeviceIoControl(device, IOCTL_WKK_SECURITY, NULL, 0, NULL, 0, &bytes, NULL))
        error = 0;
    else
        error = GetLastError();
    CloseHandle(device);
    printResult("WKKMDFT IOCTL", error);
    ExitProcess(error ? 1 : 0);
}
