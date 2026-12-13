/* sscanf_s for hosted kernel images: the kernel subset of the conversions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDMSCANF_H
#define WK_WDMSCANF_H

#include <stddef.h>
#include <stdarg.h>

/* Windows 7's ntoskrnl.exe exports sscanf_s; XP and the older kernels do not
 * (design record 0086, amendment 6: the Archer T2UB Nano's rtwlanu.sys calls
 * it to read comma-separated hex bytes). The rules follow the reading of
 * ntdll.dll's and msvcrt.dll's sscanf_s recorded with that amendment, the
 * Windows C run time's state machine: a field that fails at the end of the
 * input before any field matched gives -1, any other failure gives the number
 * of fields assigned so far; numbers wrap modulo the width of the target
 * instead of saturating; "0x" counts as a prefix of %x and %i and not as a
 * digit, and %p takes no prefix; %c, %s and %[ each take a buffer and its size
 * in characters, and a field that does not fit stores an empty string and
 * stops the scan.
 *
 * Supported: white space, literal characters and %%, the conversions d i o u
 * x X p n c s [, the assignment suppressor *, a field width, and the size
 * prefixes h, l, ll, I, I32 and I64. Anything else (floating point, the wide
 * forms C S lc ls, hh, j, z, t, L, w, positional arguments, a scan set left
 * open, a size prefix on %c, %s, %[ or %p, a null target) stops the scan
 * as a failed field would. No locale (characters are bytes, white space is
 * the C locale's), no allocation, no call out of this file and a fixed
 * 32-byte scan set: callable at any IRQL at which the caller's buffers are
 * resident. */

#define WK_SCAN_EOF (-1)

typedef struct {
    const unsigned char *Next;
    unsigned int Consumed;          /* the %n count, as the run time keeps it */
} WK_SCAN_INPUT;

/* The run time counts a read of the end and its push-back too, so that the
 * two cancel for %n. */
static int wkScanGet(WK_SCAN_INPUT *in)
{
    ++in->Consumed;
    return *in->Next ? *in->Next++ : WK_SCAN_EOF;
}

static void wkScanUnget(WK_SCAN_INPUT *in, int ch)
{
    --in->Consumed;
    if (ch != WK_SCAN_EOF) --in->Next;
}

static int wkScanSpace(int c)
{
    return c == ' ' || (c >= '\t' && c <= '\r');
}

static int wkScanDigit(int c, int base)
{
    if (c >= '0' && c <= '9') return c - '0' < base ? c - '0' : -1;
    if (base == 16 && c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (base == 16 && c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int wkScanWhite(WK_SCAN_INPUT *in)
{
    int ch;
    do ch = wkScanGet(in); while (wkScanSpace(ch));
    return ch;
}

/* 64-bit arithmetic in two 32-bit halves, so that no compiler helper
 * (_allmul, _allshl) is called from a kernel image that has none. */
typedef struct { unsigned int Lo, Hi; } WK_SCAN_NUMBER;

static void wkScanShift(WK_SCAN_NUMBER *n, unsigned shift)
{
    n->Hi = n->Hi << shift | n->Lo >> (32 - shift);
    n->Lo <<= shift;
}

static void wkScanAdd(WK_SCAN_NUMBER *n, unsigned int lo, unsigned int hi)
{
    unsigned int sum = n->Lo + lo;
    n->Hi += hi + (sum < lo);
    n->Lo = sum;
}

static void wkScanAccumulate(WK_SCAN_NUMBER *n, int base, int digit)
{
    if (base == 10) {
        WK_SCAN_NUMBER twice;
        wkScanShift(n, 1);
        twice = *n;
        wkScanShift(n, 2);
        wkScanAdd(n, twice.Lo, twice.Hi);
    } else {
        wkScanShift(n, base == 16 ? 4 : 3);
    }
    wkScanAdd(n, (unsigned int)digit, 0);
}

static void wkScanStore(void *target, unsigned size, WK_SCAN_NUMBER n)
{
    if (size == 2) *(unsigned short *)target = (unsigned short)n.Lo;
    else if (size == 4) *(unsigned int *)target = n.Lo;
    else if (size == 8) {
        ((unsigned int *)target)[0] = n.Lo;
        ((unsigned int *)target)[1] = n.Hi;
    }
}

static int wkScanEnd(int ch, int count, int matched)
{
    return ch == WK_SCAN_EOF && !count && !matched ? WK_SCAN_EOF : count;
}

/* The number conversions; base 0 is %i. %x and %i take a 0x prefix, %p does
 * not (the run time reads "0x10" by %p as 0, one character). Gives 0 when no
 * digit was read. */
static int wkScanNumber(WK_SCAN_INPUT *in, int *chp, int base, int prefix, int widthSet, int width,
    WK_SCAN_NUMBER *out)
{
    WK_SCAN_NUMBER n = { 0, 0 };
    int ch = *chp, negative = 0, started = 0, done = 0, digit;

    if (ch == '-' || ch == '+') {
        negative = ch == '-';
        if (widthSet && --width == 0) done = 1;
        else ch = wkScanGet(in);
    }
    if (!done && prefix && ch == '0' && (base == 0 || base == 16)) {
        ch = wkScanGet(in);
        if (ch == 'x' || ch == 'X') {
            ch = wkScanGet(in);
            if (widthSet) {
                width -= 2;
                if (width < 1) done = 1;
            }
            base = 16;
        } else if (base == 0) {
            /* A leading 0 makes %i octal and is itself a digit read. */
            started = 1;
            if (widthSet && --width == 0) done = 1;
            base = 8;
        } else {
            wkScanUnget(in, ch);
            ch = '0';
        }
    }
    if (base == 0) base = 10;
    while (!done) {
        digit = wkScanDigit(ch, base);
        if (digit < 0) {
            wkScanUnget(in, ch);
            break;
        }
        started = 1;
        wkScanAccumulate(&n, base, digit);
        if (widthSet && --width == 0) done = 1;
        else ch = wkScanGet(in);
    }
    if (negative) {
        n.Hi = 0u - n.Hi - (n.Lo != 0);
        n.Lo = 0u - n.Lo;
    }
    *chp = ch;
    *out = n;
    return started;
}

/* Reads the scan set after '['; gives the format's closing ']' or NULL. */
static const unsigned char *wkScanSet(const unsigned char *f, unsigned char set[32], int *reject)
{
    int previous = 0, c, last, i;

    for (i = 0; i < 32; ++i) set[i] = 0;
    *reject = 0;
    if (*f == '^') {
        *reject = 1;
        ++f;
    }
    if (*f == ']') {
        previous = ']';
        set[']' >> 3] |= (unsigned char)(1 << (']' & 7));
        ++f;
    }
    while (*f != ']') {
        if (!*f) return NULL;
        c = *f++;
        if (c != '-' || !previous || *f == ']') {
            set[c >> 3] |= (unsigned char)(1 << (c & 7));
            previous = c;
            continue;
        }
        if (!*f) return NULL;
        last = *f++;
        if (last < previous) {
            c = last;
            last = previous;
        } else {
            c = previous;
        }
        for (; c <= last; ++c) set[c >> 3] |= (unsigned char)(1 << (c & 7));
        previous = 0;
    }
    return f;
}

static int wkScanS(const char *input, const char *format, va_list args)
{
    WK_SCAN_INPUT in;
    const unsigned char *f = (const unsigned char *)format;
    int ch = 0, count = 0, matched = 0;

    if (!input || !format) return WK_SCAN_EOF;
    in.Next = (const unsigned char *)input;
    in.Consumed = 0;

    while (*f) {
        int suppress = 0, widthSet = 0, width = 0, modifier = 0, type, base;
        unsigned size = 4;
        void *target = NULL;

        if (wkScanSpace(*f)) {
            /* The run time puts back the first other character and keeps
             * the state of the field before for the end test. */
            wkScanUnget(&in, wkScanWhite(&in));
            while (wkScanSpace(*f)) ++f;
            continue;
        }
        if (*f != '%' || f[1] == '%') {
            if (*f == '%') ++f;
            ch = wkScanGet(&in);
            if (*f++ != ch) {
                wkScanUnget(&in, ch);
                return wkScanEnd(ch, count, matched);
            }
            continue;
        }

        ++f;
        for (;; ++f) {
            if (*f >= '0' && *f <= '9') {
                widthSet = 1;
                if (width < 100000000) width = width * 10 + (*f - '0');
            } else if (*f == '*') {
                suppress = 1;
            } else if (modifier) {
                break;
            } else if (*f == 'h' && f[1] != 'h') {
                modifier = 1;
                size = 2;
            } else if (*f == 'l') {
                modifier = 1;
                if (f[1] == 'l') {
                    ++f;
                    size = 8;
                }
            } else if (*f == 'I' && f[1] == '6' && f[2] == '4') {
                modifier = 1;
                size = 8;
                f += 2;
            } else if (*f == 'I' && f[1] == '3' && f[2] == '2') {
                modifier = 1;
                f += 2;
            } else if (*f == 'I' && (f[1] == 'd' || f[1] == 'i' || f[1] == 'o' ||
                                     f[1] == 'u' || f[1] == 'x' || f[1] == 'X')) {
                modifier = 1;
                size = (unsigned)sizeof(void *);
            } else {
                break;
            }
        }
        type = *f;

        if (type == 'c' || type == 's' || type == '[') {
            unsigned char set[32];
            int reject = 1, i;
            size_t read = 0;
            unsigned char *buffer = NULL;
            unsigned int room = 0;

            if (modifier) return wkScanEnd(type == 's' ? wkScanWhite(&in) : wkScanGet(&in), count, matched);
            if (type == '[') {
                f = wkScanSet(f + 1, set, &reject);
                if (!f) return wkScanEnd(wkScanGet(&in), count, matched);
            } else {
                /* Rejecting nothing for %c, white space for %s. */
                for (i = 0; i < 32; ++i) set[i] = 0;
                if (type == 's') {
                    set['\t' >> 3] = 0x3e;          /* TAB, LF, VT, FF, CR */
                    set[' ' >> 3] = 0x01;
                }
            }
            if (!suppress) {
                buffer = va_arg(args, unsigned char *);
                room = va_arg(args, unsigned int);
                if (!buffer) return wkScanEnd(ch, count, matched);
            }
            ch = type == 's' ? wkScanWhite(&in) : wkScanGet(&in);
            if (widthSet && !width) {
                wkScanUnget(&in, ch);
                return wkScanEnd(ch, count, matched);
            }
            if (type == 'c' && !widthSet) {
                widthSet = 1;
                width = 1;
            }
            wkScanUnget(&in, ch);
            while (!widthSet || width--) {
                int inSet;
                ch = wkScanGet(&in);
                inSet = ch != WK_SCAN_EOF && (set[ch >> 3] >> (ch & 7) & 1) != reject;
                if (!inSet) {
                    wkScanUnget(&in, ch);
                    break;
                }
                if (!suppress) {
                    /* %s and %[ keep a place for the terminator. */
                    if (room < (type == 'c' ? 1u : 2u)) {
                        if (read || room) buffer[0] = 0;
                        return wkScanEnd(ch, count, matched);
                    }
                    buffer[read] = (unsigned char)ch;
                    --room;
                }
                ++read;
            }
            if (!read) return wkScanEnd(ch, count, matched);
            if (!suppress) {
                ++count;
                if (type != 'c') buffer[read] = 0;
            }
        } else if (type == 'n') {
            WK_SCAN_NUMBER n;
            if (!suppress) {
                target = va_arg(args, void *);
                if (!target) return wkScanEnd(ch, count, matched);
            }
            if (widthSet && !width) return wkScanEnd(ch, count, matched);
            n.Lo = in.Consumed;
            n.Hi = 0;
            if (!suppress) wkScanStore(target, size, n);
        } else if (type == 'd' || type == 'u' || type == 'i' || type == 'o' ||
                   type == 'x' || type == 'X' || type == 'p') {
            WK_SCAN_NUMBER n;
            if (type == 'p') {
                if (modifier) return wkScanEnd(wkScanWhite(&in), count, matched);
                size = (unsigned)sizeof(void *);
            }
            if (!suppress) {
                target = va_arg(args, void *);
                if (!target) return wkScanEnd(ch, count, matched);
            }
            ch = wkScanWhite(&in);
            if (widthSet && !width) {
                wkScanUnget(&in, ch);
                return wkScanEnd(ch, count, matched);
            }
            base = type == 'i' ? 0 : type == 'o' ? 8 : type == 'd' || type == 'u' ? 10 : 16;
            if (!wkScanNumber(&in, &ch, base, type != 'p', widthSet, width, &n))
                return wkScanEnd(ch, count, matched);
            if (!suppress) {
                ++count;
                wkScanStore(target, size, n);
            }
        } else {
            /* Not in the subset: stop as a failed field does. */
            return wkScanEnd(wkScanWhite(&in), count, matched);
        }
        ++matched;
        ++f;
        if (ch == WK_SCAN_EOF && (f[0] != '%' || f[1] != 'n')) break;
    }
    return wkScanEnd(ch, count, matched);
}

#endif
