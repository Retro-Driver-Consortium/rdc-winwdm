/* rtwpa.c - the runtime services the supplicant adds to src/rt (design record
 * 0036, sections 3.6 and 7, step 4): the ASCII classifications, strtol, qsort,
 * rand, and sscanf, written for this project from the C interfaces.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"
#include <limits.h>

int isblank(int c) { return c == ' ' || c == '\t'; }
int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int isprint(int c) { return c >= 0x20 && c <= 0x7e; }
int iscntrl(int c) { return (c >= 0 && c < 0x20) || c == 0x7f; }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int isalpha(int c) { return islower(c) || isupper(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isgraph(int c) { return c >= 0x21 && c <= 0x7e; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }

static int digit(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

/* strtol, saturating at LONG_MAX and LONG_MIN on overflow, errno not kept. */
long strtol(const char *s, char **end, int base)
{
    const char *p = s, *first;
    unsigned long v = 0, limit;
    int neg = 0, over = 0, d;
    while (isspace((unsigned char)*p)) ++p;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit((unsigned char)p[2]) < 16) {
        p += 2; base = 16;
    } else if (base == 0) base = *p == '0' ? 8 : 10;
    if (base < 2 || base > 36) { if (end) *end = (char *)s; return 0; }
    limit = (unsigned long)LONG_MAX + neg;
    first = p;
    while ((d = digit((unsigned char)*p)) < base) {
        if (v > limit / (unsigned)base || (v == limit / (unsigned)base && (unsigned)d > limit % (unsigned)base)) over = 1;
        if (!over) v = v * base + d;
        ++p;
    }
    if (end) *end = (char *)(p == first ? s : p);
    if (over) return neg ? LONG_MIN : LONG_MAX;
    if (neg) return v == (unsigned long)LONG_MAX + 1UL ? LONG_MIN : -(long)v;
    return (long)v;
}

static void swap(unsigned char *a, unsigned char *b, size_t size)
{
    while (size--) { unsigned char t = *a; *a++ = *b; *b++ = t; }
}

static void sift(unsigned char *a, size_t root, size_t count, size_t size,
                 int (*cmp)(const void *, const void *))
{
    while (root < count / 2) {
        size_t child = root * 2 + 1;
        if (child + 1 < count && cmp(a + child * size, a + (child + 1) * size) < 0) ++child;
        if (cmp(a + root * size, a + child * size) >= 0) break;
        swap(a + root * size, a + child * size, size);
        root = child;
    }
}

/* qsort: a heapsort, so no stack grows with the count. */
void qsort(void *data, size_t count, size_t size, int (*cmp)(const void *, const void *))
{
    unsigned char *a = data;
    size_t i;
    if (!size || count < 2 || count > (size_t)-1 / size) return;
    for (i = count / 2; i; ) sift(a, --i, count, size, cmp);
    for (i = count; i > 1; ) {
        swap(a, a + --i * size, size);
        sift(a, 0, i, size, cmp);
    }
}

/* The ANSI C linear congruential generator. Used only for driver_ndis.c's
 * disassociation SSID, never for key entropy. */
static unsigned long random_state = 1;
void srand(unsigned seed) { random_state = seed; }
int rand(void)
{
    random_state = random_state * 1103515245UL + 12345;
    return (int)((random_state >> 16) & 0x7fff);
}

/* Integer scans, literals, whitespace, widths and assignment suppression.
 * These cover the PSK set's sscanf call sites. Floating point and scansets
 * are not part of this runtime interface. */
int sscanf(const char *s, const char *f, ...)
{
    va_list a;
    int assigned = 0, input_end = 0;
    va_start(a, f);
    while (*f) {
        int suppress = 0, width = INT_MAX, len = 0, base, neg = 0, n = 0, d;
        unsigned long long v = 0;
        char c;
        const char *first;
        if (isspace((unsigned char)*f)) {
            while (isspace((unsigned char)*f)) ++f;
            while (isspace((unsigned char)*s)) ++s;
            continue;
        }
        if (*f != '%') {
            if (!*s) input_end = 1;
            if (*s != *f) break;
            ++s; ++f; continue;
        }
        ++f;
        if (*f == '%') { if (!*s) input_end = 1; if (*s != '%') break; ++f; ++s; continue; }
        if (*f == '*') { suppress = 1; ++f; }
        if (*f >= '0' && *f <= '9') {
            width = 0; while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        }
        if (*f == 'h') { ++f; len = -1; if (*f == 'h') { ++f; len = -2; } }
        else if (*f == 'l') { ++f; len = 1; if (*f == 'l') { ++f; len = 2; } }
        else if (*f == 'z') { ++f; len = 3; }
        c = *f++;
        if (c != 'c') while (isspace((unsigned char)*s)) ++s;
        if (!*s) { input_end = 1; break; }
        if (c == 's' || c == 'c') {
            char *out = suppress ? NULL : va_arg(a, char *);
            if (c == 'c' && width == INT_MAX) width = 1;
            while (*s && n < width && (c == 'c' || !isspace((unsigned char)*s))) {
                if (out) out[n] = *s;
                ++s; ++n;
            }
            if (!n || (c == 'c' && n != width)) break;
            if (out) { if (c == 's') out[n] = 0; ++assigned; }
            continue;
        }
        if (c != 'd' && c != 'i' && c != 'u' && c != 'x' && c != 'X' && c != 'o') break;
        base = (c == 'x' || c == 'X') ? 16 : c == 'o' ? 8 : c == 'i' ? 0 : 10;
        if (width && (*s == '-' || *s == '+')) { neg = *s++ == '-'; --width; }
        if (width >= 3 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && (base == 0 || base == 16) && digit((unsigned char)s[2]) < 16) {
            s += 2; width -= 2; base = 16;
        } else if (!base) base = *s == '0' ? 8 : 10;
        first = s;
        while (width > 0 && (d = digit((unsigned char)*s)) < base) { v = v * base + d; ++s; --width; }
        if (s == first) break;
        if (neg) v = 0ULL - v;
        if (!suppress) {
            int signed_value = c == 'd' || c == 'i';
            if (len == 2) {
                if (signed_value) *va_arg(a, long long *) = (long long)v;
                else *va_arg(a, unsigned long long *) = v;
            } else if (len == 1) {
                if (signed_value) *va_arg(a, long *) = (long)v;
                else *va_arg(a, unsigned long *) = (unsigned long)v;
            } else if (len == 3) {
                if (signed_value) *va_arg(a, ptrdiff_t *) = (ptrdiff_t)v;
                else *va_arg(a, size_t *) = (size_t)v;
            } else if (len == -1) {
                if (signed_value) *va_arg(a, short *) = (short)v;
                else *va_arg(a, unsigned short *) = (unsigned short)v;
            } else if (len == -2) {
                if (signed_value) *va_arg(a, signed char *) = (signed char)v;
                else *va_arg(a, unsigned char *) = (unsigned char)v;
            } else {
                if (signed_value) *va_arg(a, int *) = (int)v;
                else *va_arg(a, unsigned *) = (unsigned)v;
            }
            ++assigned;
        }
    }
    va_end(a);
    return !assigned && input_end ? EOF : assigned;
}
