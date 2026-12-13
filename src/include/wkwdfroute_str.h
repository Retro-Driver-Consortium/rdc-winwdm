/* The two registry-string helpers shared by the installer, HOSTCTL and the
 * KMDF route reports (design records 0086, 0101 and 0145). One definition.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFROUTE_STR_H
#define WINWDM_WKWDFROUTE_STR_H

static int kmdfRouteMissing(LONG error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static LONG kmdfRouteString(HKEY key, const char *name, char *data, DWORD capacity, DWORD alternateType)
{
    DWORD type, bytes = capacity;
    LONG error = RegQueryValueExA(key, name, NULL, &type, (BYTE *)data, &bytes);
    if (error == ERROR_MORE_DATA) return ERROR_INVALID_DATA;
    if (error != ERROR_SUCCESS) return error;
    if ((type != REG_SZ && !(alternateType && type == alternateType)) ||
        !bytes || bytes > capacity || data[bytes - 1] || strlen(data) != bytes - 1)
        return ERROR_INVALID_DATA;
    return ERROR_SUCCESS;
}

#endif
