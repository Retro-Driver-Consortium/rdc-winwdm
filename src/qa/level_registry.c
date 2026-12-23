/* WKLVREG.EXE - read and write the host's level DWORDs on NT 3.x.
 * A query prints the value in hex or reports that the value is absent.
 * Writes flush the key so the next guest start can read the setting.
 * WKLVREG seen prints the WkBusSeen numbers WKBUS.SYS left in the devices'
 * keys: for each key below Devices "S", its name, the number of the key and
 * that of its Device Parameters ("-" for none), tab-separated, for
 * nodekey_judge.py (design record 0188, section 6.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

/* Prints a tab and the number, 1 when the value cannot be read. below is
 * NULL for the device's own key: an open of no name gives the same handle
 * back, and its close would close the device's. */
static int seenIn(HKEY device, const char *below)
{
    HKEY key = device;
    DWORD value, type, bytes = sizeof(value);
    LONG result = below ? RegOpenKeyA(device, below, &key) : ERROR_SUCCESS;
    if (result == ERROR_SUCCESS) {
        result = RegQueryValueExA(key, "WkBusSeen", NULL, &type, (BYTE *)&value, &bytes);
        if (below) RegCloseKey(key);
        if (result == ERROR_SUCCESS && (type != REG_DWORD || bytes != sizeof(value))) result = ERROR_INVALID_DATA;
    }
    if (result == ERROR_SUCCESS) printf("\t%lu", value);
    else printf(result == ERROR_FILE_NOT_FOUND ? "\t-" : "\t?");
    return result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND;
}

static int seen(void)
{
    static char name[256];
    HKEY devices;
    DWORD i;
    int failed = 0;
    LONG result = RegOpenKeyA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services\\WdmHost\\Devices", &devices);
    if (result != ERROR_SUCCESS) {
        printf("Devices registry status %ld\n", result);
        return 1;
    }
    for (i = 0; (result = RegEnumKeyA(devices, i, name, sizeof(name))) == ERROR_SUCCESS; ++i) {
        HKEY device;
        result = RegOpenKeyA(devices, name, &device);
        if (result != ERROR_SUCCESS) break;
        printf("S\t%s", name);
        failed |= seenIn(device, NULL);
        failed |= seenIn(device, "Device Parameters");
        printf("\n");
        RegCloseKey(device);
    }
    RegCloseKey(devices);
    if (result == ERROR_NO_MORE_ITEMS) printf("S-END\t%lu\n", i);
    else { printf("Devices registry status %ld\n", result); failed = 1; }
    return failed;
}

int main(int argc, char **argv)
{
    static const char key[] = "SYSTEM\\CurrentControlSet\\Services\\WdmHost";
    HKEY host;
    DWORD value, type, bytes = sizeof(value);
    LONG result;
    char *end;

    if (argc == 2 && !strcmp(argv[1], "seen")) return seen();
    if ((argc != 2 && argc != 3) ||
        (strcmp(argv[1], "WdmMaxLevel") && strcmp(argv[1], "LevelsPending") &&
         strcmp(argv[1], "IgnoreLevels"))) {
        printf("usage: WKLVREG WdmMaxLevel|LevelsPending|IgnoreLevels [hex DWORD] | WKLVREG seen\n");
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
