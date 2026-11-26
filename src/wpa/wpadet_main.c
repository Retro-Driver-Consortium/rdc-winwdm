/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wpadet.h"

int main(int argc, char **argv)
{
    unsigned char bytes[4096];
    DWORD got;
    HANDLE file;
    WpaDet state;
    int i, found;
    if (argc < 2) return 2;
    for (i = 1; i < argc; ++i) {
        file = CreateFileA(argv[i], GENERIC_READ,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) continue;
        WpaDetInit(&state);
        found = 0;
        while (ReadFile(file, bytes, sizeof(bytes), &got, NULL) && got) {
            if (WpaDetFeed(&state, bytes, got)) {
                found = 1;
                break;
            }
        }
        CloseHandle(file);
        if (found) return 0;
    }
    return 1;
}
