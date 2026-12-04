/* Open and close the WKWLTEST cancellation or First Edition control device.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *probe = "WKWLTEST cancellation probe";
    const char *path = "\\\\.\\WKWLTEST51";
    HANDLE device;
    if (argc == 2 && strcmp(argv[1], "/fe") == 0) {
        probe = "WKWLTEST First Edition control probe";
        path = "\\\\.\\WKN50TEST";
    } else if (argc != 1) {
        return 2;
    }
    device = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (device == INVALID_HANDLE_VALUE) {
        printf("%s failed (Win32 error %lu).\n", probe, GetLastError());
        return 1;
    }
    if (!CloseHandle(device)) {
        printf("%s close failed (Win32 error %lu).\n", probe, GetLastError());
        return 1;
    }
    printf("%s passed.\n", probe);
    return 0;
}
