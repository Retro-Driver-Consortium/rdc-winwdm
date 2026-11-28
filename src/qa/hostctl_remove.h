/* HOSTCTL removal of a hosted driver's imported INF settings.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* NT deletes a key only after its subkeys are gone. Enumerate index zero
 * again after each deletion because the remaining entries can move. */
static LONG removeInfKey(HKEY parent, const char *name)
{
    HKEY key;
    char child[256];
    LONG result = RegOpenKey(parent, name, &key);
    if (result == ERROR_FILE_NOT_FOUND) return ERROR_SUCCESS;
    if (result != ERROR_SUCCESS) return result;
    for (;;) {
        result = RegEnumKey(key, 0, child, sizeof(child));
        if (result != ERROR_SUCCESS) break;
        result = removeInfKey(key, child);
        if (result != ERROR_SUCCESS) break;
    }
    RegCloseKey(key);
    if (result != ERROR_NO_MORE_ITEMS) return result;
    return RegDeleteKey(parent, name);
}
