/* Shared WDM run-time and debug-print formatter.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMFMT_H
#define WK_WDMFMT_H

#include <stddef.h>
#include <stdarg.h>
#include "wkcc.h"

#define WK_FMT_MAX 2147483647
#define WK_FMT_DEBUG 1
#define WK_FMT_INTERNAL 2
#define WK_FMT_BUFFER 3
#define WK_FMT_XP 4
#define WK_FMT_LL 8 /* With WK_FMT_XP, 'll' reads a 64-bit argument as the secure CRT does. */
#define WK_DEBUG_BYTES 512

typedef struct { unsigned short Length, MaximumLength; const unsigned char *Buffer; } WK_FMT_ANSI;
typedef struct { unsigned short Length, MaximumLength; const unsigned short *Buffer; } WK_FMT_WIDE;
typedef struct {
    unsigned int Data1;
    unsigned short Data2, Data3;
    unsigned char Data4[8];
} WK_FMT_GUID;

WK_U64 WK_CDECL WhUnsignedDivRem(WK_U64 n, WK_U64 d, WK_U64 *rem);
/* An image with no hmathc may name its own division by the base (wdmcrts.h). */
#ifndef WK_FMT_DIVREM
#define WK_FMT_DIVREM WhUnsignedDivRem
#endif

/* A single UTF-16 code unit maps to at most two bytes in the target ACP. */
typedef unsigned (*WK_FMT_ANSI_CHAR)(unsigned short c, unsigned char bytes[2]);
typedef unsigned short (*WK_FMT_WIDE_CHAR)(unsigned char c);
#if !defined(WK_HOST_TEST) && (defined(WK_HOST) || defined(WK_VMM) || defined(WK_W120))
unsigned WkFormatAnsiChar(unsigned short c, unsigned char bytes[2]);
unsigned short WkFormatWideChar(unsigned char c);
#endif

typedef struct {
    unsigned char *Narrow;
    unsigned short *Wide;
    size_t Size, Used;
    int Mode;
    WK_FMT_ANSI_CHAR AnsiChar;
    WK_FMT_WIDE_CHAR WideChar;
} WK_FMT_OUTPUT;

static void wkFmtPut(WK_FMT_OUTPUT *o, unsigned short c)
{
    if (o->Used < o->Size) {
        if (o->Narrow) o->Narrow[o->Used] = (unsigned char)c;
        else o->Wide[o->Used] = c;
    }
    if (o->Used != (size_t)-1) ++o->Used;
}

static void wkFmtChar(WK_FMT_OUTPUT *o, unsigned c, int wide)
{
    if (wide && o->Narrow && c > 0x7f) {
        unsigned char bytes[2];
        unsigned i, n = o->AnsiChar ? o->AnsiChar((unsigned short)c, bytes) : 0;
        if (n) {
            for (i = 0; i < n; ++i) wkFmtPut(o, bytes[i]);
            return;
        }
        c = '?';
    } else if (!wide && o->Wide && c > 0x7f) {
        if (o->WideChar) c = o->WideChar((unsigned char)c);
        else if (!o->Mode) c = '?';
    }
    wkFmtPut(o, (unsigned short)c);
}

static void wkFmtPad(WK_FMT_OUTPUT *o, int count, unsigned short c)
{
    size_t available, written;
    if (count <= 0) return;
    available = o->Used < o->Size ? o->Size - o->Used : 0;
    written = (size_t)count < available ? (size_t)count : available;
    count -= (int)written;
    while (written--) wkFmtPut(o, c);
    if ((size_t)count > (size_t)-1 - o->Used) o->Used = (size_t)-1;
    else o->Used += count;
}

/* A counted string may contain NUL. For other strings, test the bound
 * before reading the next character, including when the bound is zero. */
static void wkFmtText(WK_FMT_OUTPUT *o, const unsigned char *narrow, const unsigned short *wide,
                      int count, int precision, int width, int left, int zeros)
{
    int n, i, padding;
    int limit = precision < 0 ? WK_FMT_MAX : precision;
    int xp = (o->Mode & WK_FMT_XP) != 0;
    if (count >= 0) n = count < limit ? count : limit;
    else {
        if (o->Mode) {
            size_t needed = o->Size - o->Used;
            if (needed < (size_t)limit) {
                int bound = (int)needed + 1;
                if (!left && width > bound) bound = width;
                if (bound < limit) limit = bound;
            }
        }
        for (n = 0; n < limit && (wide ? wide[n] : narrow[n]); ++n) ;
    }
    padding = width - n;
    if (!left) wkFmtPad(o, padding, (unsigned short)(zeros ? '0' : ' '));
    for (i = 0; i < n && o->Used <= o->Size; ++i) {
        if (xp && count >= 0 && o->Wide && !wide && !narrow[i]) break;
        wkFmtChar(o, wide ? (unsigned)wide[i] : (unsigned)narrow[i], wide != 0);
    }
    if (left) wkFmtPad(o, padding, ' ');
}

static int wkFmtDecimalDigit(int value, int digit)
{
    return value > (WK_FMT_MAX - digit) / 10 ? WK_FMT_MAX : value * 10 + digit;
}

static void wkFmtGuidField(WK_FMT_OUTPUT *o, unsigned int value, int digits)
{
    while (digits--)
        wkFmtPut(o, "0123456789abcdef"[(value >> (4 * digits)) & 15]);
}

static void wkFmtPutGuid(WK_FMT_OUTPUT *o, const WK_FMT_GUID *g)
{
    int i;
    wkFmtGuidField(o, g->Data1, 8);
    wkFmtPut(o, '-');
    wkFmtGuidField(o, g->Data2, 4);
    wkFmtPut(o, '-');
    wkFmtGuidField(o, g->Data3, 4);
    wkFmtPut(o, '-');
    for (i = 0; i < 8; ++i) {
        wkFmtGuidField(o, g->Data4[i], 2);
        if (i == 1) wkFmtPut(o, '-');
    }
}

/* The format's characters: narrow or wide, one kind given. */
typedef struct { const unsigned char *Narrow; const unsigned short *Wide; } WK_FMT_FORMAT;
static unsigned short wkFmtAt(const WK_FMT_FORMAT *f, size_t i) { return f->Narrow ? f->Narrow[i] : f->Wide[i]; }

static void wkFmtFormat(WK_FMT_OUTPUT *o, WK_FMT_FORMAT f, va_list args)
{
    static const unsigned char noText[] = "(null)";
    size_t i = 0;
    int xp = (o->Mode & WK_FMT_XP) != 0;
    unsigned short c;
    while (o->Used <= o->Size && (c = wkFmtAt(&f, i++)) != 0) {
        int left = 0, plus = 0, space = 0, alternate = 0, zeros = 0, width = 0, precision = -1, widthArg;
        int sixtyFour = 0, shortArg = 0, longArg = 0, cLong = 0, wideCount = 0, textZeros;
        if (c != '%') {
            if (o->Mode == WK_FMT_INTERNAL && c == '\n') wkFmtPut(o, '\r');
            wkFmtPut(o, c);
            continue;
        }
        for (;; ++i) {
            c = wkFmtAt(&f, i);
            if (c == '-') left = 1;
            else if (c == '+') plus = 1;
            else if (c == ' ') space = 1;
            else if (c == '#') alternate = 1;
            else if (c == '0') zeros = 1;
            else break;
        }
        widthArg = c == '*';
        if (widthArg) {
            width = va_arg(args, int);
            if (width < 0) { left = 1; width = width == -WK_FMT_MAX - 1 ? WK_FMT_MAX : -width; }
            c = wkFmtAt(&f, ++i);
        }
        if (xp || !widthArg) while (c >= '0' && c <= '9') { width = wkFmtDecimalDigit(width, c - '0'); c = wkFmtAt(&f, ++i); }
        if (c == '.') {
            c = wkFmtAt(&f, ++i);
            precision = 0;
            if (c == '*') { precision = va_arg(args, int); c = wkFmtAt(&f, ++i); }
            else while (c >= '0' && c <= '9') { precision = wkFmtDecimalDigit(precision, c - '0'); c = wkFmtAt(&f, ++i); }
        }
        for (;;) {
            if (c == 'h') shortArg = 1;
            else if (c == 'l' && longArg && (!xp || (o->Mode & WK_FMT_LL))) sixtyFour = 1;
            else if (c == 'l' || c == 'w') {
                longArg = 1;
                cLong = c == 'l';
                if (c == 'w') wideCount = 1;
            }
            else if (c == 'L') { if (!xp) sixtyFour = 1; }
            else if (c == 'I' && wkFmtAt(&f, i + 1) == '6' && wkFmtAt(&f, i + 2) == '4') { sixtyFour = 1; i += 2; }
            else if (c == 'I' && wkFmtAt(&f, i + 1) == '3' && wkFmtAt(&f, i + 2) == '2') i += 2;
            else if (c != 'I') break;
            else if (xp) {
                unsigned short next = wkFmtAt(&f, i + 1);
                /* Bare I extends only the integer conversions on XP x86. */
                if (next != 'd' && next != 'i' && next != 'u' &&
                    next != 'o' && next != 'x' && next != 'X')
                    break;
            }
            c = wkFmtAt(&f, ++i);
        }
        if (!c) { if (o->Mode == WK_FMT_INTERNAL) wkFmtPut(o, '?'); return; }
        ++i;
        /* The legacy Microsoft formatter applies zero padding to text. */
        textZeros = o->Mode && zeros;
        switch (c) {
        case '%': wkFmtPut(o, '%'); break;
        case 'c': case 'C': {
            /* The result's own width unless h, l or the capital says. */
            int wide = (xp && !o->Wide && longArg) ? 1 : shortArg ? 0 : longArg ? 1 : (c == 'C') != (o->Wide != 0);
            unsigned short v = (unsigned short)va_arg(args, int);
            if (!wide) v &= 0xff;
            if (!left) wkFmtPad(o, width - 1, (unsigned short)(textZeros ? '0' : ' '));
            wkFmtChar(o, v, wide);
            if (left) wkFmtPad(o, width - 1, ' ');
            break;
        }
        case 's': case 'S': {
            int wide = (xp && !o->Wide && longArg) ? 1 : shortArg ? 0 : longArg ? 1 : (c == 'S') != (o->Wide != 0);
            const void *s = va_arg(args, const void *);
            if (!s) wkFmtText(o, noText, 0, -1, precision, width, left, textZeros);
            else if (wide) wkFmtText(o, 0, s, -1, precision, width, left, textZeros);
            else wkFmtText(o, s, 0, -1, precision, width, left, textZeros);
            break;
        }
        case 'Z': {
            /* A counted string; its Length is in bytes. */
            const WK_FMT_ANSI *a = va_arg(args, const WK_FMT_ANSI *);
            if (xp) precision = -1;
            if (!a || !a->Buffer) wkFmtText(o, noText, 0, -1, precision, width, left, textZeros);
            else if (xp ? wideCount : longArg) {
                const WK_FMT_WIDE *w = (const WK_FMT_WIDE *)a;
                wkFmtText(o, 0, w->Buffer, w->Length / 2, precision, width, left, textZeros);
            } else wkFmtText(o, a->Buffer, 0, a->Length, precision, width, left, textZeros);
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            unsigned char digits[24];
            unsigned short prefix[2];
            int n = 0, prefixes = 0, fill, k;
            unsigned base = c == 'o' ? 8 : c == 'd' || c == 'i' || c == 'u' ? 10 : 16;
            const char *set = c == 'x' || (c == 'p' && o->Mode == WK_FMT_INTERNAL) ? "0123456789abcdef" : "0123456789ABCDEF";
            WK_U64 v;
            if (c == 'p') {
                if (xp && sixtyFour) v = va_arg(args, WK_U64);
                else {
                    v = (size_t)va_arg(args, void *);
                    if (xp && shortArg) v = (unsigned short)v;
                }
                precision = (int)sizeof(void *) * 2;
            } else if (c == 'd' || c == 'i') {
                WK_S64 value = sixtyFour ? va_arg(args, WK_S64) : shortArg ? (short)va_arg(args, int) : cLong ? va_arg(args, long) : va_arg(args, int);
                v = value < 0 ? 0 - (WK_U64)value : (WK_U64)value;
                if (value < 0) prefix[prefixes++] = '-';
                else if (plus) prefix[prefixes++] = '+';
                else if (space) prefix[prefixes++] = ' ';
            } else v = sixtyFour ? va_arg(args, WK_U64) : shortArg ? (unsigned short)va_arg(args, int) : cLong ? va_arg(args, unsigned long) : va_arg(args, unsigned);
            if (alternate && v && (c == 'x' || c == 'X' || (c == 'p' && o->Mode))) {
                prefix[prefixes++] = '0';
                prefix[prefixes++] = c == 'x' ? 'x' : 'X';
            }
            zeros = zeros && !left && precision < 0;
            while (v) {
                WK_U64 r;
                v = WK_FMT_DIVREM(v, base, &r);
                digits[n++] = (unsigned char)set[(unsigned)r];
            }
            if (xp && precision > WK_DEBUG_BYTES) precision = WK_DEBUG_BYTES;
            if (c == 'o' && alternate && precision <= n) precision = n + 1;
            fill = (precision < 0 ? 1 : precision) - n;
            if (fill < 0) fill = 0;
            if (zeros && width - prefixes - n > fill) fill = width - prefixes - n;
            width = width - prefixes - n;
            width = width > fill ? width - fill : 0;
            if (!left) wkFmtPad(o, width, ' ');
            for (k = 0; k < prefixes; ++k) wkFmtPut(o, prefix[k]);
            wkFmtPad(o, fill, '0');
            while (n) wkFmtPut(o, digits[--n]);
            if (left) wkFmtPad(o, width, ' ');
            break;
        }
        case 'n':
            /* XP x86 ntoskrnl treats %n and its length variants as literal n. */
            if (o->Mode != WK_FMT_INTERNAL) { wkFmtPut(o, c); break; }
            if (shortArg) (void)va_arg(args, short *);
            else if (sixtyFour) (void)va_arg(args, WK_S64 *);
            else if (cLong) (void)va_arg(args, long *);
            else (void)va_arg(args, int *);
            break;
        case 'G':
            if (o->Mode == WK_FMT_INTERNAL) {
                const WK_FMT_GUID *guid = va_arg(args, const WK_FMT_GUID *);
                if (guid) wkFmtPutGuid(o, guid);
                else wkFmtText(o, noText, 0, -1, precision, width, left, textZeros);
                break;
            }
            /* fall through */
        case 'e': case 'E': case 'f': case 'g':
            /* XP consumes these arguments without printing a value. */
            (void)va_arg(args, double);
            if (!xp) wkFmtPut(o, '?');
            break;
        case 'B': case 'N':
            if (!xp) wkFmtPut(o, (unsigned short)(o->Mode ? '?' : c));
            break;
        case 'F':
            if (xp) break;
            /* fall through */
        case 'a': case 'A':
            if (xp) wkFmtPut(o, c);
            else {
                (void)va_arg(args, double);
                wkFmtPut(o, '?');
            }
            break;
        default:
            wkFmtPut(o, (unsigned short)(o->Mode && !xp ? '?' : c));
        }
    }
}

/* A full buffer has no terminator. */
static __inline int wkFmtFinish(WK_FMT_OUTPUT *o)
{
    int count;
    if (o->Used > o->Size || o->Used > WK_FMT_MAX) return -1;
    count = (int)o->Used;
    if (o->Used < o->Size) wkFmtPut(o, 0);
    return count;
}

/* Debugger output is counted, including the final LF on overflow.
 * Callers that need a C string give the formatter one byte less. */
static __inline size_t WkDebugFormat(char *buffer, size_t capacity, int mode,
                                    const char *prefix, const char *message, va_list args,
                                    WK_FMT_ANSI_CHAR ansiChar)
{
    WK_FMT_OUTPUT o = { (unsigned char *)buffer, 0, capacity, 0, mode, ansiChar, 0 };
    WK_FMT_FORMAT f = { (const unsigned char *)message, 0 };
    if (prefix) {
        while (o.Used <= capacity && *prefix) wkFmtPut(&o, (unsigned char)*prefix++);
    }
    if (message) wkFmtFormat(&o, f, args);
    if (o.Used > capacity && capacity && (mode & ~WK_FMT_XP) == WK_FMT_DEBUG) buffer[capacity - 1] = '\n';
    return o.Used < capacity ? o.Used : capacity;
}

#endif
