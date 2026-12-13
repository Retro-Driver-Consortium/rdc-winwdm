/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_9X_VERSION_H
#define WK_XP_9X_VERSION_H

#include "wkcc.h"

/* System version facts used by Setup (setup_system.nsh), with the 95
 * OEM release suffixes from Microsoft KB 158238. The small bounds also
 * reject malformed REG_SZ values before interpreting them as a version. */
static __inline unsigned long Wk9xReadBuild(const char *version, unsigned long bytes,
                                            unsigned *minor)
{
    unsigned long build = 0, i;
    if (bytes < 9 || bytes > 11 || version[0] != '4' || version[1] != '.' ||
        version[4] != '.' || version[bytes - 1] != 0 ||
        version[2] < '0' || version[2] > '9' || version[3] < '0' || version[3] > '9')
        return 0;
    for (i = 5; i < bytes - 1; ++i) {
        if (version[i] < '0' || version[i] > '9') return 0;
        build = build * 10 + (unsigned long)(version[i] - '0');
    }
    *minor = (unsigned)(version[2] - '0') * 10 + (unsigned)(version[3] - '0');
    return build;
}

static __inline unsigned long Wk9xWin95Build(const char *suffix, unsigned long bytes)
{
    unsigned long first = 0;
    if (!bytes || suffix[bytes - 1] != 0) return 0;
    --bytes;
    while (first < bytes && suffix[first] == ' ') ++first;
    while (bytes > first && suffix[bytes - 1] == ' ') --bytes;
    if (bytes == first) return 950;
    if (bytes - first != 1) return 0;
    switch (suffix[first]) {
    case 'A': case 'a': return 950;
    case 'B': case 'b': return 1111;
    case 'C': case 'c': return 1214;
    default: return 0;
    }
}

typedef long (WK_CDECL *WK_9X_REG_OPEN)(unsigned long, const char *, unsigned long *);
typedef long (WK_CDECL *WK_9X_REG_READ)(unsigned long, const char *, unsigned long *,
                               unsigned long *, void *, unsigned long *);
typedef long (WK_CDECL *WK_9X_REG_CLOSE)(unsigned long);

#define WK_9X_CSD_CAPACITY 8

static __inline unsigned long Wk9xQueryVersionAndCsd(WK_9X_REG_OPEN openKey, WK_9X_REG_READ readValue,
                                                 WK_9X_REG_CLOSE closeKey, unsigned *minor,
                                                       unsigned short *csd)
{
    char version[11], suffix[WK_9X_CSD_CAPACITY];
    unsigned long key, type, bytes = sizeof(version), build = 0;
    unsigned long suffixBytes = sizeof(suffix), i;
    if (csd) csd[0] = 0;
    *minor = 0;
    if (openKey(0x80000002UL, "Software\\Microsoft\\Windows\\CurrentVersion", &key))
        return 0;
    if (!readValue(key, "VersionNumber", 0, &type, version, &bytes) &&
        type == 1 && bytes <= sizeof(version)) {
        build = Wk9xReadBuild(version, bytes, minor);
        if (build && ((build == 950 && *minor == 0) || csd)) {
            long status = readValue(key, "SubVersionNumber", 0, &type, suffix, &suffixBytes);
            int valid = !status && type == 1 && suffixBytes && suffixBytes <= sizeof(suffix) &&
                        !suffix[suffixBytes - 1];
            if (build == 950 && *minor == 0) {
                if (!status) build = valid ? Wk9xWin95Build(suffix, suffixBytes) : 0;
                else if (status != 2) build = 0; /* ERROR_FILE_NOT_FOUND */
                if (build == 1214) *minor = 3; /* KB 158238: OSR 2.5. */
            }
            if (csd && valid) {
                for (i = 0; i + 1 < suffixBytes; ++i)
                    if (suffix[i] < ' ' || suffix[i] > '~') break;
                if (i + 1 == suffixBytes) {
                    for (i = 0; i < suffixBytes; ++i) csd[i] = (unsigned char)suffix[i];
                }
            }
        }
    }
    closeKey(key);
    return build;
}

static __inline unsigned long Wk9xQueryVersion(WK_9X_REG_OPEN openKey, WK_9X_REG_READ readValue,
                                                WK_9X_REG_CLOSE closeKey, unsigned *minor)
{
    return Wk9xQueryVersionAndCsd(openKey, readValue, closeKey, minor, 0);
}

#endif
