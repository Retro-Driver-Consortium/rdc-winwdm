/* rtfmt.c - the formatted output of WINWDM's programs, Win16 and Win32
 * alike (design record 0023). Written for this project.
 *
 * What the programs ask of it: the flags '-', '0', ' ' and '+', a width
 * (a number or '*'), a precision on %s, the length 'l' (and 'h', read and
 * ignored), and the conversions d, i, u, x, X, s, c, p and %. %p prints
 * eight upper-case hexadecimal digits. Nothing here divides a long, so the
 * 16-bit build needs none of the compiler's long arithmetic helpers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"

#if defined(_WIN32) || defined(WK_RT_HOST)
#include "rtfmt32.h"
#else

typedef struct {
    char *out;          /* sprintf: the caller's buffer */
    FILE *file;         /* fprintf: the stream, written in chunks */
    char chunk[128];
    unsigned used;
    int total, failed;
} SINK;

static void flush(SINK *k)
{
    if (k->file && k->used && fwrite(k->chunk, 1, k->used, k->file) != k->used) k->failed = 1;
    k->used = 0;
}

static void put(SINK *k, char c)
{
    ++k->total;
    if (k->out) { *k->out++ = c; return; }
    k->chunk[k->used++] = c;
    if (k->used == sizeof(k->chunk)) flush(k);
}

static void pad(SINK *k, char c, int n)
{
    while (n-- > 0) put(k, c);
}

static const unsigned long tens[] = {
    1000000000UL, 100000000UL, 10000000UL, 1000000UL, 100000UL,
    10000UL, 1000UL, 100UL, 10UL, 1UL
};

/* Digits of v into text (no terminator); returns the count. */
static int decimal(unsigned long v, char *text)
{
    int i, n = 0;
    char d;
    for (i = 0; i < 10; ++i) {
        for (d = '0'; v >= tens[i]; v -= tens[i]) ++d;
        if (n || d != '0' || i == 9) text[n++] = d;
    }
    return n;
}

static int hex(unsigned long v, char *text, int upper)
{
    const char *set = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    unsigned half[2];
    int i, n = 0, d;
    half[0] = (unsigned)(v >> 16) & 0xFFFFu;
    half[1] = (unsigned)v & 0xFFFFu;
    for (i = 0; i < 8; ++i) {
        d = (half[i / 4] >> (12 - 4 * (i % 4))) & 15;
        if (n || d || i == 7) text[n++] = set[d];
    }
    return n;
}

static void format(SINK *k, const char *f, va_list a)
{
    char text[12];
    const char *s;
    int left, zero, sign, width, precision, isLong, n, negative;
    unsigned long v;
    for (; *f; ++f) {
        if (*f != '%') { put(k, *f); continue; }
        left = zero = sign = width = isLong = negative = 0; precision = -1;
        for (;; ++f) {
            if (f[1] == '-') left = 1;
            else if (f[1] == '0') zero = 1;
            else if (f[1] == ' ' && !sign) sign = ' ';
            else if (f[1] == '+') sign = '+';
            else break;
        }
        ++f;
        if (*f == '*') { width = va_arg(a, int); if (width < 0) { left = 1; width = -width; } ++f; }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            precision = 0; ++f;
            if (*f == '*') { precision = va_arg(a, int); ++f; }
            else while (*f >= '0' && *f <= '9') precision = precision * 10 + (*f++ - '0');
        }
        if (*f == 'l') { isLong = 1; ++f; } else if (*f == 'h') ++f;
        switch (*f) {
        case 'd': case 'i': {
            long x = isLong ? va_arg(a, long) : (long)va_arg(a, int);
            negative = x < 0;
            v = negative ? 0UL - (unsigned long)x : (unsigned long)x;
            n = decimal(v, text);
            goto number;
        }
        case 'u':
            v = isLong ? va_arg(a, unsigned long) : (unsigned long)va_arg(a, unsigned);
            n = decimal(v, text); sign = 0;
            goto number;
        case 'x': case 'X':
            v = isLong ? va_arg(a, unsigned long) : (unsigned long)va_arg(a, unsigned);
            n = hex(v, text, *f == 'X'); sign = 0;
            goto number;
        case 'p':
            v = (unsigned long)va_arg(a, void *);
            n = hex(v, text, 1); sign = 0; zero = 1; if (width < 8) width = 8;
        number: {
            char lead = negative ? '-' : (char)sign;
            int body = n + (lead != 0);
            if (!left && !zero) pad(k, ' ', width - body);
            if (lead) put(k, lead);
            if (!left && zero) pad(k, '0', width - body);
            for (negative = 0; negative < n; ++negative) put(k, text[negative]);
            if (left) pad(k, ' ', width - body);
            break;
        }
        case 's':
            s = va_arg(a, const char *);
            if (!s) s = "(null)";
            for (n = 0; s[n] && (precision < 0 || n < precision); ++n) ;
            if (!left) pad(k, ' ', width - n);
            for (negative = 0; negative < n; ++negative) put(k, s[negative]);
            if (left) pad(k, ' ', width - n);
            break;
        case 'c':
            if (!left) pad(k, ' ', width - 1);
            put(k, (char)va_arg(a, int));
            if (left) pad(k, ' ', width - 1);
            break;
        case '%':
            put(k, '%');
            break;
        default:
            /* An unknown conversion is copied as written. */
            put(k, '%');
            if (!*f) return;
            put(k, *f);
        }
    }
}

int vsprintf(char *out, const char *f, va_list a)
{
    SINK k;
    k.out = out; k.file = NULL; k.used = 0; k.total = 0; k.failed = 0;
    format(&k, f, a);
    *k.out = 0;
    return k.total;
}

int sprintf(char *out, const char *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = vsprintf(out, f, a);
    va_end(a);
    return n;
}

static int vfprintf(FILE *file, const char *f, va_list a)
{
    SINK k;
    k.out = NULL; k.file = file; k.used = 0; k.total = 0; k.failed = 0;
    format(&k, f, a);
    flush(&k);
    return k.failed ? -1 : k.total;
}

int fprintf(FILE *file, const char *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = vfprintf(file, f, a);
    va_end(a);
    return n;
}

#if defined(_WIN32) || defined(WK_RT_HOST)
int printf(const char *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = vfprintf(stdout, f, a);
    va_end(a);
    return n;
}
#endif

#endif
