/* WKLVREG.EXE - read and write the host's level DWORDs on NT 3.x.
 * A query prints the value in hex or reports that the value is absent.
 * Writes flush the key so the next guest start can read the setting.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

int main(int argc, char **argv)
{
    static const char key[] = "SYSTEM\\CurrentControlSet\\Services\\WdmHost";
    HKEY host;
    DWORD value, type, bytes = sizeof(value);
    LONG result;
    char *end;

    if ((argc != 2 && argc != 3) ||
        (strcmp(argv[1], "WdmMaxLevel") && strcmp(argv[1], "LevelsPending") &&
         strcmp(argv[1], "IgnoreLevels"))) {
        printf("usage: WKLVREG WdmMaxLevel|LevelsPending|IgnoreLevels [hex DWORD]\n");
        return 2;
    }
    if (argc == 3) {
        value = strtoul(argv[2], &end, 16);
        if (end == argv[2] || *end || strlen(argv[2]) > 8) return 2;
    }
    result = RegOpenKeyA(HKEY_LOCAL_MACHINE, key, &host);
    if (result == ERROR_SUCCESS) {
        if (argc == 3) {
            result = RegSetValueExA(host, argv[1], 0, REG_DWORD, (BYTE *)&value, sizeof(value));
            if (result == ERROR_SUCCESS) result = RegFlushKey(host);
            printf("%s DWORD %08lx write status %ld\n", argv[1], value, result);
        } else {
            result = RegQueryValueExA(host, argv[1], NULL, &type, (BYTE *)&value, &bytes);
            if (result == ERROR_FILE_NOT_FOUND) {
                printf("%s absent\n", argv[1]);
                result = ERROR_SUCCESS;
            } else if (result == ERROR_SUCCESS) {
                if (type == REG_DWORD && bytes == sizeof(value))
                    printf("%s DWORD %08lx\n", argv[1], value);
                else
                    result = ERROR_INVALID_DATA;
            }
        }
        RegCloseKey(host);
    }
    if (result != ERROR_SUCCESS) printf("%s registry status %ld\n", argv[1], result);
    return result != ERROR_SUCCESS;
}
