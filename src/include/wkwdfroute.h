/* KMDF boot route schema shared by the native drivers and HOSTCTL.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFROUTE_H
#define WINWDM_WKWDFROUTE_H

#define WK_WDF_ROOT_A "System\\CurrentControlSet\\Control\\WkWdf"
#define WK_WDF_BUILD_CHARS 33
#define WK_WDF_FILE_LIMIT (8UL * 1024 * 1024)
#define WK_WDF_WAIT_POLLS 100
#define WK_WDF_WRITER_MUTEX "WINWDM_WKWDFX"

enum { WK_WDF_INVALID, WK_WDF_OFF, WK_WDF_MICROSOFT, WK_WDF_OWN };

static __inline unsigned WkWdfRouteChar(const void *text, unsigned width, unsigned index)
{
    const unsigned char *p = (const unsigned char *)text + width * index;
    return width == 1 ? p[0] : p[0] | ((unsigned)p[1] << 8);
}

static __inline int WkWdfRouteEqual(const void *text, unsigned chars, unsigned width, const char *token)
{
    unsigned i, c;
    for (i = 0; i < chars; ++i) {
        c = WkWdfRouteChar(text, width, i);
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != (unsigned char)token[i]) return 0;
        if (c == 0) return i + 1 == chars;
    }
    return 0;
}

static __inline int WkWdfRouteParse(const void *text, unsigned chars, unsigned width, int allowOff)
{
    if (WkWdfRouteEqual(text, chars, width, "own")) return WK_WDF_OWN;
    if (WkWdfRouteEqual(text, chars, width, "microsoft")) return WK_WDF_MICROSOFT;
    if (allowOff && WkWdfRouteEqual(text, chars, width, "off")) return WK_WDF_OFF;
    return WK_WDF_INVALID;
}

static __inline int WkWdfBuildValid(const void *text, unsigned chars, unsigned width)
{
    unsigned i, c;
    if (chars < 2 || chars > WK_WDF_BUILD_CHARS ||
        WkWdfRouteChar(text, width, chars - 1) != 0 ||
        WkWdfRouteChar(text, width, chars - 2) == '.') return 0;
    for (i = 0; i + 1 < chars; ++i) {
        c = WkWdfRouteChar(text, width, i);
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || (i && (c == '.' || c == '_' || c == '-'))) continue;
        return 0;
    }
    return 1;
}
/* The package generates <arch>-<sequence>. Verify the identity as well as
 * the image machine before accepting a pair for this owner. */
static __inline unsigned long WkWdfBuildSequence(const void *text, unsigned capacity,
                                                   unsigned width, const char *prefix)
{
    unsigned long result = 0;
    unsigned chars = 0, ch, i;
    while (chars < capacity && WkWdfRouteChar(text, width, chars)) ++chars;
    if (chars == capacity || chars < 5 || !WkWdfBuildValid(text, chars + 1, width)) return 0;
    for (i = 0; prefix[i]; ++i) {
        if (i >= chars) return 0;
        ch = WkWdfRouteChar(text, width, i);
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
        if (ch != (unsigned char)prefix[i]) return 0;
    }
    if (i == chars || WkWdfRouteChar(text, width, i) == '0') return 0;
    for (; (ch = WkWdfRouteChar(text, width, i)) != 0; ++i) {
        if (ch < '0' || ch > '9' || result > (0xffffffffUL - (ch - '0')) / 10) return 0;
        result = result * 10 + ch - '0';
    }
    return result;
}
static __inline unsigned long WkWdfX86BuildSequence(const void *text, unsigned capacity,
                                                      unsigned width)
{
    return WkWdfBuildSequence(text, capacity, width, "x86-");
}
#endif
