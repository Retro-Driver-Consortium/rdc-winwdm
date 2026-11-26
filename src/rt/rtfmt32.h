/* rtfmt32.h - the formatted output and the bounded vsnprintf of the Win32 and
 * host builds of src/rt, in place of rtfmt.c's Win16 formatter (design record
 * 0036, section 7, step 4). Included by rtfmt.c alone; it needs wkrt.h's
 * FILE, streams and va_list before it.
 *
 * What the supplicant asks of it: the flags '-', '0', ' ', '+' and '#', a
 * width and a precision, each a number or '*', the lengths 'h', 'hh', 'l',
 * 'll' and 'z', and the conversions d, i, u, x, X, o, c, s, p and %.
 * vsnprintf returns the length the whole output would have, as C99 has it,
 * even where the buffer cuts it. %p prints eight upper-case hexadecimal
 * digits, as rtfmt.c does.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef struct {
    char *out;
    size_t cap, total;
    FILE *file;
    char chunk[128];
    unsigned used;
    int failed;
} WKSINK;

static void wkflush(WKSINK *k)
{
    if (k->used && fwrite(k->chunk, 1, k->used, k->file) != k->used) k->failed = 1;
    k->used = 0;
}

static void wkput(WKSINK *k, char c)
{
    if (k->file) {
        k->chunk[k->used++] = c;
        if (k->used == sizeof(k->chunk)) wkflush(k);
    } else if (k->out && k->total < k->cap && k->cap - k->total > 1) k->out[k->total] = c;
    ++k->total;
}

static void wkpad(WKSINK *k, char c, int n)
{
    while (n-- > 0) wkput(k, c);
}

static void wkformat(WKSINK *k, const char *f, va_list a)
{
    while (*f) {
        int left = 0, zero = 0, sign = 0, alt = 0, width = 0, prec = -1, len = 0;
        int n, i, zeros, body, base, negative = 0;
        unsigned long long v;
        char digits[65], prefix[3], c;
        const char *s, *set;
        int lead = 0;
        if (*f != '%') { wkput(k, *f++); continue; }
        ++f;
        for (;;) {
            if (*f == '-') left = 1;
            else if (*f == '0') zero = 1;
            else if (*f == '+') sign = '+';
            else if (*f == ' ') { if (sign != '+') sign = ' '; }
            else if (*f == '#') alt = 1;
            else break;
            ++f;
        }
        if (*f == '*') { width = va_arg(a, int); ++f; if (width < 0) { left = 1; width = -width; } }
        else while (*f >= '0' && *f <= '9') width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            ++f; prec = 0;
            if (*f == '*') { prec = va_arg(a, int); ++f; }
            else while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0');
        }
        if (*f == 'h') { ++f; len = -1; if (*f == 'h') { ++f; len = -2; } }
        else if (*f == 'l') { ++f; len = 1; if (*f == 'l') { ++f; len = 2; } }
        else if (*f == 'z') { ++f; len = 3; }
        c = *f;
        if (!c) break;
        ++f;
        if (c == 's' || c == 'c') {
            char ch;
            if (c == 'c') { ch = (char)va_arg(a, int); s = &ch; n = 1; }
            else {
                s = va_arg(a, const char *); if (!s) s = "(null)";
                for (n = 0; (prec < 0 || n < prec) && s[n]; ++n) ;
            }
            if (!left) wkpad(k, ' ', width - n);
            for (i = 0; i < n; ++i) wkput(k, s[i]);
            if (left) wkpad(k, ' ', width - n);
            continue;
        }
        if (c == '%') { wkput(k, '%'); continue; }
        if (c != 'd' && c != 'i' && c != 'u' && c != 'x' && c != 'X' && c != 'o' && c != 'p') {
            wkput(k, '%'); wkput(k, c); continue;
        }
        base = (c == 'x' || c == 'X' || c == 'p') ? 16 : c == 'o' ? 8 : 10;
        set = (c == 'X' || c == 'p') ? "0123456789ABCDEF" : "0123456789abcdef";
        if (c == 'p') {
            v = (size_t)va_arg(a, void *); sign = 0;
            if (prec < 8) prec = 8;
        } else if (c == 'd' || c == 'i') {
            long long x;
            if (len == 2) x = va_arg(a, long long);
            else if (len == 1) x = va_arg(a, long);
            else if (len == 3) x = va_arg(a, ptrdiff_t);
            else { x = va_arg(a, int); if (len == -1) x = (short)x; else if (len == -2) x = (signed char)x; }
            negative = x < 0;
            v = negative ? 0ULL - (unsigned long long)x : (unsigned long long)x;
        } else {
            sign = 0;
            if (len == 2) v = va_arg(a, unsigned long long);
            else if (len == 1) v = va_arg(a, unsigned long);
            else if (len == 3) v = va_arg(a, size_t);
            else { v = va_arg(a, unsigned); if (len == -1) v = (unsigned short)v; else if (len == -2) v = (unsigned char)v; }
        }
        if (negative) prefix[lead++] = '-'; else if (sign) prefix[lead++] = (char)sign;
        if (alt && base == 16 && v) { prefix[lead++] = '0'; prefix[lead++] = c; }
        n = 0;
        if (v || prec != 0) do { digits[n++] = set[(unsigned)(v % base)]; v /= base; } while (v);
        if (alt && base == 8 && (n == 0 || digits[n - 1] != '0') && prec <= n) prec = n + 1;
        zeros = prec > n ? prec - n : 0;
        body = lead + zeros + n;
        if (!left && (!zero || prec >= 0)) wkpad(k, ' ', width - body);
        for (i = 0; i < lead; ++i) wkput(k, prefix[i]);
        if (!left && zero && prec < 0) wkpad(k, '0', width - body);
        wkpad(k, '0', zeros);
        while (n) wkput(k, digits[--n]);
        if (left) wkpad(k, ' ', width - body);
    }
}

int vsnprintf(char *out, size_t cap, const char *f, va_list a)
{
    WKSINK k;
    memset(&k, 0, sizeof(k)); k.out = out; k.cap = cap;
    wkformat(&k, f, a);
    if (cap && out) out[k.total < cap ? k.total : cap - 1] = 0;
    return (int)k.total;
}

int snprintf(char *out, size_t cap, const char *f, ...)
{
    va_list a; int n;
    va_start(a, f); n = vsnprintf(out, cap, f, a); va_end(a); return n;
}

int vsprintf(char *out, const char *f, va_list a) { return vsnprintf(out, (size_t)-1, f, a); }
int sprintf(char *out, const char *f, ...)
{
    va_list a; int n;
    va_start(a, f); n = vsprintf(out, f, a); va_end(a); return n;
}

int vfprintf(FILE *file, const char *f, va_list a)
{
    WKSINK k;
    memset(&k, 0, sizeof(k)); k.file = file;
    wkformat(&k, f, a); wkflush(&k); return k.failed ? -1 : (int)k.total;
}

int fprintf(FILE *file, const char *f, ...)
{
    va_list a; int n;
    va_start(a, f); n = vfprintf(file, f, a); va_end(a); return n;
}

int vprintf(const char *f, va_list a) { return vfprintf(stdout, f, a); }
int printf(const char *f, ...)
{
    va_list a; int n;
    va_start(a, f); n = vprintf(f, a); va_end(a); return n;
}
