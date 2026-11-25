/* rtconv.c - the number conversions of WINWDM's Win32 programs (design
 * record 0023). Written for this project; the prototypes are the
 * compiler's <stdlib.h>.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"

static int space(int c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

static int digit(int c, int base)
{
    int v = c >= '0' && c <= '9' ? c - '0'
          : c >= 'a' && c <= 'z' ? c - 'a' + 10
          : c >= 'A' && c <= 'Z' ? c - 'A' + 10 : 99;
    return v < base ? v : -1;
}

/* Saturates at ULONG_MAX on overflow, as the C standard has it; errno is
 * not kept (no program reads it). */
unsigned long strtoul(const char *s, char **end, int base)
{
    const char *p = s, *first;
    unsigned long v = 0, limit;
    int negative = 0, d, over = 0;
    while (space((unsigned char)*p)) ++p;
    if (*p == '+' || *p == '-') negative = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit((unsigned char)p[2], 16) >= 0) {
        p += 2; base = 16;
    } else if (base == 0) base = *p == '0' ? 8 : 10;
    if (base < 2 || base > 36) { if (end) *end = (char *)s; return 0; }
    limit = 0xFFFFFFFFUL / (unsigned long)base;
    for (first = p; (d = digit((unsigned char)*p, base)) >= 0; ++p) {
        if (v > limit || v * base > 0xFFFFFFFFUL - (unsigned long)d) over = 1;
        v = v * base + d;
    }
    if (end) *end = (char *)(p == first ? s : p);
    if (over) return 0xFFFFFFFFUL;
    return negative ? 0UL - v : v;
}

long atol(const char *s)
{
    const char *p = s;
    long v = 0;
    int negative = 0;
    while (space((unsigned char)*p)) ++p;
    if (*p == '+' || *p == '-') negative = *p++ == '-';
    for (; *p >= '0' && *p <= '9'; ++p) v = v * 10 + (*p - '0');
    return negative ? -v : v;
}

int atoi(const char *s)
{
    return (int)atol(s);
}

int abs(int v)
{
    return v < 0 ? -v : v;
}
