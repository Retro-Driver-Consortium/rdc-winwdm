/* Start the WKWLTEST cancellation probe and wait for its result.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <stdio.h>

int main(void)
{
    HANDLE device = CreateFileA("\\\\.\\WKWLTEST51", GENERIC_READ, 0, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        printf("WKWLTEST cancellation probe failed (Win32 error %lu).\n", GetLastError());
        return 1;
    }
    CloseHandle(device);
    printf("WKWLTEST cancellation probe passed.\n");
    return 0;
}
