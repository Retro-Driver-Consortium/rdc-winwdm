/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "nativeadopt.h"
#include <string.h>

int WkAdoptSystem(WkInfoSystem system)
{
    return system == WK_INFO_2000 || system == WK_INFO_NT5;
}

int WkAdoptName(const char *name)
{
    size_t i;
    for (i = 0; name[i]; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (i == WK_ADOPT_NAME_MAX || c < ' ' || c > '~' ||
            strchr("\\/\"'&|<>^%!();`$*?", c)) return 0;
    }
    return i != 0;
}

static int listName(const char *name, size_t length)
{
    size_t i;
    if (!length || length > WK_ADOPT_NAME_MAX) return 0;
    for (i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c < ' ' || c > '~' || c == '"' || c == '\\' || c == '/') return 0;
    }
    return 1;
}

void WkAdoptInUse(WkAdoptList *list, unsigned long exitCode, const char *output)
{
    static const char header[] = "wdm120 inuse: adopted driver(s):";
    static const char prefix[] = "wdm120 inuse:   ";
    static const char empty[] = "wdm120 inuse: no adopted driver remains";
    const char *line, *next;
    char *dst = list->names;
    size_t length, used = 0;
    list->readable = 0;
    *dst = 0;
    if (exitCode > 1) return;
    next = strchr(output, '\n');
    if (!next) return;
    length = (size_t)(next - output);
    if (length && next[-1] == '\r') --length;
    if (exitCode == 0) {
        list->readable = !next[1] && length == sizeof(empty) - 1 &&
                         !memcmp(output, empty, sizeof(empty) - 1);
        return;
    }
    if (!next[1] || length != sizeof(header) - 1 || memcmp(output, header, length)) return;
    for (line = next + 1; *line; line = next + 1) {
        const char *name;
        if (strncmp(line, prefix, sizeof(prefix) - 1)) goto unreadable;
        name = line + sizeof(prefix) - 1;
        next = strchr(name, '\n');
        if (!next) goto unreadable;
        length = (size_t)(next - name);
        if (length && next[-1] == '\r') --length;
        /* Count every entry against the list cap, including names Info skips. */
        used += length + 1;
        if (used >= WK_ADOPT_LIST_CAP) goto unreadable;
        if (listName(name, length)) {
            memcpy(dst, name, length);
            dst[length] = 0;
            dst += length + 1;
        }
    }
    *dst = 0;
    list->readable = 1;
    return;

unreadable:
    list->names[0] = 0;
}

static unsigned char lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static int sameName(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        ++a;
        ++b;
    }
    return lower(*a) == lower(*b);
}

WkAdoptButtons WkAdoptButtonState(WkInfoSystem system, int administrator, int busy,
                                 const WkAdoptList *list, const char *name)
{
    const char *entry;
    if (!WkAdoptSystem(system) || !administrator || busy || !list->readable ||
        !WkAdoptName(name)) return WK_ADOPT_DISABLED;
    for (entry = list->names; *entry; entry += strlen(entry) + 1)
        if (sameName(entry, name)) return WK_RELEASE_ENABLE;
    return WK_ADOPT_ENABLE;
}

WkAdoptResult WkAdoptClassify(unsigned long exitCode)
{
    switch (exitCode) {
    case 0: return WK_ADOPT_DONE;
    case 2: return WK_ADOPT_NOT_APPLICABLE;
    case 3: return WK_ADOPT_MISSING_USBD;
    default: return WK_ADOPT_FAILED;
    }
}
