/* The secure C run-time routines Windows 7's kernel exports and the older
 * kernels lack, for hosted kernel images: memcpy_s, strcpy_s, strcat_s,
 * strncpy_s, strnlen and sprintf_s (design record 0086, amendment 8).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMCRTS_H
#define WK_WDMCRTS_H

#include <stddef.h>
#include <stdarg.h>
#include "wkcc.h"

/* The forms follow the C run time's own algorithms for these routines, as the
 * WDK 7.1 headers declare them (inc/crt/string.h, stdio.h: cdecl, errno_t
 * results) and the Windows C run-time reference documents them: the checks
 * in the run time's order, its results (0, EINVAL, ERANGE, STRUNCATE) and its
 * resets (the first byte of the destination cleared, memcpy_s's destination
 * zeroed). Kernel mode has no invalid-parameter handler to call: the result
 * is returned and nothing else happens. No locale, no allocation, no call out
 * of this file but the formatter of wdmfmt.h: callable at any IRQL at which
 * the caller's buffers are resident. */

#define WK_CRT_EINVAL 22
#define WK_CRT_ERANGE 34
#define WK_CRT_STRUNCATE 80
#define WK_CRT_TRUNCATE ((size_t)-1)

/* memcpy_s.c: a zero count succeeds whatever the pointers; a null
 * destination is EINVAL; a null source or a short destination zeroes the
 * whole destination, then EINVAL or ERANGE. The copy is a byte loop, so that
 * no import of memcpy or memmove is added to the image. */
static int wkCrtMemcpyS(void *destination, size_t destinationSize, const void *source, size_t count)
{
    unsigned char *d = destination;
    const unsigned char *s = source;
    size_t i;
    if (!count) return 0;
    if (!destination) return WK_CRT_EINVAL;
    if (!source || destinationSize < count) {
        for (i = 0; i < destinationSize; ++i) d[i] = 0;
        return !source ? WK_CRT_EINVAL : WK_CRT_ERANGE;
    }
    /* memcpy's contract: overlapping blocks are the caller's error; the
     * order below copies forward, as the run time's memcpy does. */
    for (i = 0; i < count; ++i) d[i] = s[i];
    return 0;
}

/* tcscpy_s.inl: the copy runs until the terminator or until the room is
 * used; with no room left the first byte is cleared and the result is
 * ERANGE (the bytes already copied stay, as the run time leaves them). */
static int wkCrtStrcpyS(char *destination, size_t size, const char *source)
{
    char *p = destination;
    size_t available = size;
    if (!destination || !size) return WK_CRT_EINVAL;
    if (!source) { *destination = 0; return WK_CRT_EINVAL; }
    while ((*p++ = *source++) != 0 && --available > 0) { }
    if (!available) { *destination = 0; return WK_CRT_ERANGE; }
    return 0;
}

/* tcscat_s.inl: a destination with no terminator inside its size is EINVAL
 * (and cleared); a result that does not fit is ERANGE (and cleared). */
static int wkCrtStrcatS(char *destination, size_t size, const char *source)
{
    char *p = destination;
    size_t available = size;
    if (!destination || !size) return WK_CRT_EINVAL;
    if (!source) { *destination = 0; return WK_CRT_EINVAL; }
    while (available > 0 && *p != 0) { ++p; --available; }
    if (!available) { *destination = 0; return WK_CRT_EINVAL; }
    while ((*p++ = *source++) != 0 && --available > 0) { }
    if (!available) { *destination = 0; return WK_CRT_ERANGE; }
    return 0;
}

/* tcsncpy_s.inl: (NULL, 0, any, 0) succeeds; a zero count clears the
 * destination and succeeds; _TRUNCATE copies what fits and gives STRUNCATE
 * when the source was cut; otherwise a count that does not fit with its
 * terminator is ERANGE (and cleared). */
static int wkCrtStrncpyS(char *destination, size_t size, const char *source, size_t count)
{
    char *p = destination;
    size_t available = size;
    if (!count && !destination && !size) return 0;
    if (!destination || !size) return WK_CRT_EINVAL;
    if (!count) { *destination = 0; return 0; }
    if (!source) { *destination = 0; return WK_CRT_EINVAL; }
    if (count == WK_CRT_TRUNCATE) {
        while ((*p++ = *source++) != 0 && --available > 0) { }
    } else {
        while ((*p++ = *source++) != 0 && --available > 0 && --count > 0) { }
        if (!count) *p = 0;
    }
    if (!available) {
        if (count == WK_CRT_TRUNCATE) {
            destination[size - 1] = 0;
            return WK_CRT_STRUNCATE;
        }
        *destination = 0;
        return WK_CRT_ERANGE;
    }
    return 0;
}

/* strnlen.c: the run time does not test the string for null. */
static size_t wkCrtStrnlen(const char *text, size_t maximum)
{
    size_t n;
    for (n = 0; n < maximum && *text; ++n, ++text) { }
    return n;
}

/* The formatter's 64-bit division by its base (8, 10 or 16), made of 16-bit
 * steps on 32-bit halves, so that no compiler helper or hmathc routine is
 * linked into an image that has none (the WKS600 stubs). */
typedef union { WK_U64 Value; struct { unsigned int Lo, Hi; } Half; } WK_CRT_U64;

static WK_U64 wkCrtDivRem(WK_U64 n, WK_U64 base, WK_U64 *remainder)
{
    WK_CRT_U64 in, out, rest;
    unsigned int d = (unsigned int)base, r = 0, part, chunk[4], q[4];
    int i;
    in.Value = n;
    chunk[0] = in.Half.Hi >> 16; chunk[1] = in.Half.Hi & 0xffff;
    chunk[2] = in.Half.Lo >> 16; chunk[3] = in.Half.Lo & 0xffff;
    for (i = 0; i < 4; ++i) {
        part = (r << 16) | chunk[i];
        q[i] = part / d;
        r = part % d;
    }
    out.Half.Hi = (q[0] << 16) | q[1];
    out.Half.Lo = (q[2] << 16) | q[3];
    rest.Half.Hi = 0;
    rest.Half.Lo = r;
    *remainder = rest.Value;
    return out.Value;
}

#ifndef WK_FMT_DIVREM
#define WK_FMT_DIVREM wkCrtDivRem
#endif
#include "wdmfmt.h"

/* Whether the format holds a %n conversion, parsed as wkFmtFormat parses a
 * conversion: the _s formatters refuse %n. */
static int wkCrtHasCount(const char *format)
{
    const unsigned char *f = (const unsigned char *)format;
    while (*f) {
        if (*f++ != '%') continue;
        while (*f == '-' || *f == '+' || *f == ' ' || *f == '#' || *f == '0') ++f;
        if (*f == '*') ++f;
        else while (*f >= '0' && *f <= '9') ++f;
        if (*f == '.') {
            ++f;
            if (*f == '*') ++f;
            else while (*f >= '0' && *f <= '9') ++f;
        }
        for (;;) {
            if (*f == 'h' || *f == 'l' || *f == 'w' || *f == 'L') ++f;
            else if (*f == 'I' && ((f[1] == '6' && f[2] == '4') || (f[1] == '3' && f[2] == '2'))) f += 3;
            else if (*f == 'I') ++f;
            else break;
        }
        if (*f == 'n') return 1;
        if (*f) ++f;
    }
    return 0;
}

/* vsprintf_s: a null format, then a null buffer or a zero size, give -1
 * with the buffer untouched; %n or an output that does not fit with its
 * terminator clears the first byte and gives -1. The conversions are the
 * layer's kernel formatter in its XP form (wdmfmt.h, read against XP's
 * ntoskrnl.exe), with 64-bit 'll' arguments as in the secure CRT. Wide text
 * above 0x7f goes through the includer's WK_CRT_ANSI_CHAR, the system's code
 * page; without one it prints '?'. */
#ifndef WK_CRT_ANSI_CHAR
#define WK_CRT_ANSI_CHAR 0
#endif
static int wkCrtVsprintfS(char *buffer, size_t size, const char *format, va_list args)
{
    WK_FMT_OUTPUT o;
    WK_FMT_FORMAT f;
    int count;
    if (!format) return -1;
    if (!buffer || !size) return -1;
    if (wkCrtHasCount(format)) { *buffer = 0; return -1; }
    o.Narrow = (unsigned char *)buffer;
    o.Wide = 0;
    o.Size = size;
    o.Used = 0;
    o.Mode = WK_FMT_XP | WK_FMT_LL;
    o.AnsiChar = WK_CRT_ANSI_CHAR;
    o.WideChar = 0;
    f.Narrow = (const unsigned char *)format;
    f.Wide = 0;
    wkFmtFormat(&o, f, args);
    count = wkFmtFinish(&o);
    if (count < 0 || (size_t)count >= size) { *buffer = 0; return -1; }
    return count;
}

#endif
