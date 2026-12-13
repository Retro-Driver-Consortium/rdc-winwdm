/* The active KMDF build shared by the Windows 95 and 98-family VxDs.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_KMDF_H
#define WINWDM_VXD_KMDF_H

#include "vxd_modlib.h"
#include "../rt/rtsha256.h"

#define WK_KMDF_LDR_SIZE "WdfLdrSize"
#define WK_KMDF_LIB_SIZE "Wdf01000Size"
#define WK_KMDF_LDR_SHA256 "WdfLdrSha256"
#define WK_KMDF_LIB_SHA256 "Wdf01000Sha256"
#define WK_KMDF_BAD_HASH 0xC0000428UL

#define WK_KMDF_KIT_KEY "System\\CurrentControlSet\\Control\\WkWdf"
#define WK_KMDF_BUILD_CHARS 33           /* a build's name, its terminator included */
enum { WK_KMDF_ROUTE_OFF, WK_KMDF_ROUTE_MICROSOFT, WK_KMDF_ROUTE_OWN };
enum { WK_KMDF_OWN_LOADER, WK_KMDF_OWN_LIBRARY, WK_KMDF_OWN_IMAGES };

typedef struct {
    char Build[WK_KMDF_BUILD_CHARS];
    unsigned long Size[WK_KMDF_OWN_IMAGES];
    unsigned char Sha256[WK_KMDF_OWN_IMAGES][32];
} WK_KMDF_OWN;

/* 1 to 32 of the characters a file and a key name share on every system:
 * ASCII letters, digits, period, underscore, hyphen; a letter or digit first,
 * so that neither "." nor ".." nor a hidden name is a build, and no period
 * last, which the file system drops from a folder's name but the registry
 * keeps in a key's, so that the folder and the metadata key name one build. */
static __inline int WkLibKmdfBuildName(const char *name)
{
    unsigned long i;
    for (i = 0; name[i]; ++i) {
        int c = (unsigned char)name[i];
        int alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (i >= WK_KMDF_BUILD_CHARS - 1) return 0;
        if (!alnum && (!i || (c != '.' && c != '_' && c != '-'))) return 0;
        if (c == '.' && !name[i + 1]) return 0;
    }
    return i != 0;
}

/* <kit>\KMDF\<build>\, with room for either image's name. */
static __inline int WkLibKmdfOwnFolder(char *out, const char *kit, const char *build)
{
    char sub[sizeof("KMDF\\\\") + WK_KMDF_BUILD_CHARS];
    unsigned long n = 0, used;
    int drive;
    if (!kit || !kit[0] || !WkLibKmdfBuildName(build)) return 0;
    drive = WkLibLower((unsigned char)kit[0]);
    if (drive < 'a' || drive > 'z' || kit[1] != ':' || kit[2] != '\\') return 0;
    WkLibCopy(sub, sizeof(sub), &n, "KMDF\\");
    WkLibCopy(sub, sizeof(sub), &n, build);
    WkLibCopy(sub, sizeof(sub), &n, "\\");
    used = WkLibSystemFolder(out, WK_LIB_PATH_CHARS, kit, sub);
    return used && used + sizeof(WK_KMDF_LIBRARY) <= WK_LIB_PATH_CHARS;
}

/* The exact bytes about to be mapped against the active build's record. */
static __inline long WkLibKmdfVerify(const WK_KMDF_OWN *own, const char *name, const unsigned char *bytes,
    unsigned long size)
{
    unsigned char digest[32];
    unsigned i, index;
    if (WkLibSameName(name, WK_KMDF_LOADER)) index = WK_KMDF_OWN_LOADER;
    else if (WkLibSameName(name, WK_KMDF_LIBRARY)) index = WK_KMDF_OWN_LIBRARY;
    else return (long)0xC00000BBUL; /* STATUS_NOT_SUPPORTED */
    if (!own->Build[0] || size != own->Size[index]) return (long)WK_KMDF_BAD_HASH; /* STATUS_INVALID_IMAGE_HASH */
    WkSha256(bytes, size, digest);
    for (i = 0; i < sizeof(digest); ++i)
        if (digest[i] != own->Sha256[index][i]) return (long)WK_KMDF_BAD_HASH;
    return 0;
}

#endif
