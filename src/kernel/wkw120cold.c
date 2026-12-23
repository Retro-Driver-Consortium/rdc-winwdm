/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wkw120cold.h"

#if defined(_M_IX86) || defined(__i386__)
typedef char WK_COLD_METADATA_X86_LAYOUT[
    (sizeof(WK_COLD_METADATA) == 44 && offsetof(WK_COLD_METADATA, Hash) == 4 &&
     offsetof(WK_COLD_METADATA, Image) == 36 && offsetof(WK_COLD_BUILD, Images) == 4 &&
     offsetof(WKW120_KMDF_IMAGE, EntryRva) == 0 && offsetof(WKW120_KMDF_IMAGE, Size) == 4) ? 1 : -1];
#endif

static unsigned upper(unsigned c)
{
    return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
}

static int equal(const char *a, const char *b, int fold)
{
    while (*a && (fold ? upper((unsigned char)*a) == upper((unsigned char)*b) : *a == *b)) {
        ++a;
        ++b;
    }
    return *a == *b;
}

/* The systems the own pair's boot gate serves: 98 First Edition (4.10.1998),
 * Second Edition (4.10.2222) and Me (4.90.3000), each under its own VMM.
 * Any other build, a 4.10 beta among them, keeps the ordinary path. */
int WkColdEdition(unsigned long vmm, unsigned minor, unsigned long build)
{
    vmm &= 0xffffUL;
    return (vmm == 0x040a && minor == 10 && (build == 1998 || build == 2222)) ||
           (vmm == 0x045a && minor == 90 && build == 3000);
}

const char *WkColdComponent(const char *name)
{
    static const char punctuation[] = "!#$%&'()-@^_`{}~";
    char base[9];
    unsigned length = 0, extension = 0;
    const char *p;
    int dot = 0;

    for (p = name; *p && *p != '\\'; ++p) {
        unsigned c = upper((unsigned char)*p);
        const char *allowed = punctuation;
        if (c == '.' && length && !dot) {
            dot = 1;
            continue;
        }
        while (*allowed && (unsigned char)*allowed != c) ++allowed;
        if (!*allowed && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return 0;
        if (dot) {
            if (++extension > 3) return 0;
        } else {
            if (length == 8) return 0;
            base[length++] = (char)c;
        }
    }
    if (!length || (dot && !extension)) return 0;
    base[length] = 0;
    if (equal(base, "CON", 0) || equal(base, "PRN", 0) || equal(base, "AUX", 0) ||
        equal(base, "NUL", 0) || equal(base, "CLOCK$", 0)) return 0;
    if (length == 4 && base[3] >= '1' && base[3] <= '9' &&
        ((base[0] == 'C' && base[1] == 'O' && base[2] == 'M') ||
         (base[0] == 'L' && base[1] == 'P' && base[2] == 'T'))) return 0;
    return p;
}

const WK_COLD_BUILD *WkColdSelect(const WK_COLD_BUILD *builds, const char *active)
{
    const char *end = WkColdComponent(active);
    if (!end || *end) return 0;
    for (; builds->Build; ++builds)
        if (equal(builds->Build, active, 1)) return builds;
    return 0;
}
