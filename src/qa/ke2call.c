/* Program-thread client for the hosted WKKE2 registry probe.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <winioctl.h>
#include <stdio.h>

#define WKKE2_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)

int main(void)
{
    ULONG counts[2];
    DWORD bytes = 0;
    BOOL ok;
    HANDLE probe = CreateFileA("\\\\.\\WKKE2", 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, 0, NULL);
    if (probe == INVALID_HANDLE_VALUE) {
        printf("KE2CALL: open failed (%lu)\n", GetLastError());
        return 1;
    }
    ok = DeviceIoControl(probe, WKKE2_IOCTL, NULL, 0, counts, sizeof(counts), &bytes, NULL);
    if (!ok) printf("KE2CALL: IOCTL failed (%lu)\n", GetLastError());
    CloseHandle(probe);
    if (!ok || bytes != sizeof(counts)) return 1;
    printf("KE2CALL: pass=%lu fail=%lu\n", counts[0], counts[1]);
    printf("KE2CALL: DONE\n");
    return counts[1] == 0 && counts[0] > 0 ? 0 : 1;
}
