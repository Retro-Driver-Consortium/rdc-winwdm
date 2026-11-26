/* Tests of the runtime additions used by the PSK supplicant.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define __FUNCTION_DATA_ACCESS 1
#include <ctype.h>
#include <limits.h>
#ifndef WK_RT_HOST
#include <windows.h>
#include <fcntl.h>
#endif
#include "wkrt.h"
/* The library's 64-bit division, of wpa/port/wkwpahelp.c, held against the
 * host's own arithmetic. */
extern unsigned long long WkWpaUdivmod(unsigned long long n, unsigned long long d,
                                       unsigned long long *rem);
extern long long WkWpaDivmod(long long a, long long b, long long *rem);
static int checks, failed;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static int fmt(const char *want, const char *f, ...)
{
    char b[256];
    va_list a;
    int n;
    va_start(a, f); n = vsnprintf(b, sizeof(b), f, a); va_end(a);
    return n == (int)strlen(want) && !strcmp(b, want);
}
static int cmp(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}
static void formatting(void)
{
    char b[8];
    CHECK(snprintf(b, sizeof(b), "%s", "abcdefghij") == 10 && !strcmp(b, "abcdefg"));
    CHECK(snprintf(b, 1, "abc") == 3 && b[0] == 0);
    b[0] = 'x'; CHECK(snprintf(b, 0, "abc") == 3 && b[0] == 'x');
    CHECK(snprintf(NULL, 0, "%d", -123) == 4);
    CHECK(snprintf(b, 4, "%04d", 12) == 4 && !strcmp(b, "001"));
    CHECK(fmt("-12 +12  12", "%d %+i % d", -12, 12, 12));
    CHECK(fmt("+12", "%+ d", 12));
    CHECK(fmt("+12", "% +d", 12));
    CHECK(fmt(" 12", "%  d", 12));
    CHECK(fmt("+12", "%++d", 12));
    CHECK(fmt("+12  ", "%-+5d", 12));
    CHECK(fmt("12   ", "%0-5d", 12));
    CHECK(fmt("12    00012", "%-5d %05d", 12, 12));
    CHECK(fmt("  0012", "%6.4d", 12));
    CHECK(fmt("-0012", "%05d", -12));
    CHECK(fmt("0x002a 0X2A 052", "%#06x %#X %#o", 42u, 42u, 42u));
    CHECK(fmt("0 0 ", "%#x %#.0o %.0u", 0u, 0u, 0u));
    CHECK(fmt("4294967295", "%u", 0xffffffffu));
    CHECK(fmt("-128 -32768 255 65535", "%hhd %hd %hhu %hu", 128, 32768, 255u, 65535u));
    CHECK(fmt("-2147483648 4294967295", "%ld %lu", -2147483647L - 1, 4294967295UL));
    CHECK(fmt("-9223372036854775808 18446744073709551615", "%lld %llu", -9223372036854775807LL - 1, 18446744073709551615ULL));
    CHECK(fmt("123456789abcdef0 ABCDEF 177", "%llx %lX %o", 0x123456789abcdef0ULL, 0xabcdefUL, 127u));
    CHECK(fmt("42 -42", "%zu %zd", (size_t)42, (ptrdiff_t)-42));
    CHECK(fmt("     abc", "%*.*s", 8, 3, "abcdef"));
    CHECK(fmt("abc     ", "%*.*s", -8, 3, "abcdef"));
    CHECK(fmt("abcdef", "%.*s", -1, "abcdef"));
    CHECK(fmt("Q   %", "%-3c %%", 'Q'));
    CHECK(fmt("00001234", "%p", (void *)(size_t)0x1234));
    CHECK(fmt("    002a", "%0*.*x", 8, 4, 42u));
    CHECK(fmt("", "%.0d", 0));
    CHECK(fmt("0000", "%#.4o", 0u));
}
static void classifications(void)
{
    int c;
    for (c = 0; c < 256; ++c) {
        int lower = c >= 'a' && c <= 'z', upper = c >= 'A' && c <= 'Z';
        int number = c >= '0' && c <= '9', graph = c >= 33 && c <= 126;
        CHECK(!!isblank(c) == (c == 32 || c == 9));
        CHECK(!!isspace(c) == (c == 32 || (c >= 9 && c <= 13)));
        CHECK(!!isprint(c) == (c >= 32 && c <= 126));
        CHECK(!!iscntrl(c) == (c < 32 || c == 127));
        CHECK(!!isdigit(c) == number);
        CHECK(!!islower(c) == lower);
        CHECK(!!isupper(c) == upper);
        CHECK(!!isalpha(c) == (lower || upper));
        CHECK(!!isalnum(c) == (lower || upper || number));
        CHECK(!!isxdigit(c) == (number || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')));
        CHECK(!!isgraph(c) == graph);
        CHECK(!!ispunct(c) == (graph && !lower && !upper && !number));
    }
    CHECK(!isspace(EOF) && !isprint(EOF) && !isalpha(EOF));
}
static void numbers(void)
{
    char *end;
    const char *s;
    int a[] = {INT_MAX, 0, -7, INT_MIN, 0, 5, 5, -1}, i;
    qsort(a, sizeof(a)/sizeof(a[0]), sizeof(a[0]), cmp);
    for (i = 1; i < 8; ++i) CHECK(a[i-1] <= a[i]);
    qsort(a, 0, sizeof(int), cmp); CHECK(a[0] == INT_MIN);
    qsort(a, 1, sizeof(int), cmp); CHECK(a[0] == INT_MIN);
    CHECK(strtol(" -0x2a!", &end, 0) == -42 && *end == '!');
    CHECK(strtol("077", &end, 0) == 63 && !*end);
    CHECK(strtol("101", &end, 2) == 5 && !*end);
    CHECK(strtol("z", &end, 36) == 35 && !*end);
    CHECK(strtol("0x", &end, 16) == 0 && *end == 'x');
    s = "  -x"; CHECK(strtol(s, &end, 10) == 0 && end == s);
    s = "1"; CHECK(strtol(s, &end, 1) == 0 && end == s);
    CHECK(strtol("99999999999999999999999999", &end, 10) == LONG_MAX && !*end);
    CHECK(strtol("-99999999999999999999999999", &end, 10) == LONG_MIN && !*end);
    {
        char b[80];
        sprintf(b, "%ld", LONG_MAX); CHECK(strtol(b, &end, 10) == LONG_MAX && !*end);
        sprintf(b, "%ld", LONG_MIN); CHECK(strtol(b, &end, 10) == LONG_MIN && !*end);
    }
    srand(7); i = rand(); srand(7); CHECK(rand() == i);
    for (i = 0; i < 32; ++i) { int r = rand(); CHECK(r >= 0 && r <= 32767); }
}
static void scanning(void)
{
    int a, b, c, d, e;
    unsigned u, v;
    unsigned long long big;
    long l;
    short h;
    signed char hh;
    size_t z;
    char s[10];
    CHECK(sscanf("-1 2 3 4 5", "%d %d %d %d %d", &a,&b,&c,&d,&e) == 5 && a == -1 && e == 5);
    CHECK(sscanf("40:7", "%u:%u", &u, &v) == 2 && u == 40 && v == 7);
    CHECK(sscanf("tsid=0x2a", "tsid=%i", &a) == 1 && a == 42);
    CHECK(sscanf("up=077", "up=%i", &a) == 1 && a == 63);
    CHECK(sscanf("ffffffffffffffff", "%llx", &big) == 1 && big == 0xffffffffffffffffULL);
    CHECK(sscanf("18446744073709551615", "%llu", &big) == 1 && big == 0xffffffffffffffffULL);
    CHECK(sscanf("ab", "%x", &u) == 1 && u == 171);
    CHECK(sscanf("-123", "%ld", &l) == 1 && l == -123);
    CHECK(sscanf("-12 -7", "%hd %hhd", &h, &hh) == 2 && h == -12 && hh == -7);
    CHECK(sscanf("42", "%zu", &z) == 1 && z == 42);
    CHECK(sscanf("12345", "%3u%u", &u,&v) == 2 && u == 123 && v == 45);
    CHECK(sscanf("word 23", "%*s %d", &a) == 1 && a == 23);
    CHECK(sscanf("abc def", "%3s", s) == 1 && !strcmp(s, "abc"));
    CHECK(sscanf(" %Q", " %%%c", s) == 1 && s[0] == 'Q');
    CHECK(sscanf("x", "%d", &a) == 0);
    CHECK(sscanf("", "%d", &a) == EOF);
    CHECK(sscanf("1:x", "%u:%u", &u,&v) == 1 && u == 1);
}
static void division(void)
{
    static const unsigned long long edges[] = {
        0ULL, 1ULL, 2ULL, 3ULL, 0x7fffffffULL, 0x80000000ULL, 0xffffffffULL,
        0x100000000ULL, 0x7fffffffffffffffULL, 0x8000000000000000ULL,
        0xffffffffffffffffULL
    };
    unsigned long long state = 0x9e3779b97f4a7c15ULL;
    int i, j, t;
    for (i = 0; i < 11; ++i) {
        for (j = 0; j < 11; ++j) {
            unsigned long long n = edges[i], d = edges[j], q, r;
            if (!d) continue;
            q = WkWpaUdivmod(n, d, &r);
            CHECK(q == n / d && r == n % d);
        }
    }
    for (t = 0; t < 2000; ++t) {
        unsigned long long n, d, q, r;
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        n = state;
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        d = state;
        if (!d) d = 1;
        q = WkWpaUdivmod(n, d, &r);
        CHECK(q == n / d && r == n % d);
    }
    for (i = 0; i < 11; ++i) {
        for (j = 0; j < 11; ++j) {
            long long a = (long long)edges[i], b = (long long)edges[j], q, r;
            if (!b || (a == LLONG_MIN && b == -1)) continue;
            q = WkWpaDivmod(a, b, &r);
            CHECK(q == a / b && r == a % b);
        }
    }
    for (t = 0; t < 2000; ++t) {
        long long a, b, q, r;
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        a = (long long)state;
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        b = (long long)state;
        if (!b || (a == LLONG_MIN && b == -1)) b = 1;
        q = WkWpaDivmod(a, b, &r);
        CHECK(q == a / b && r == a % b);
    }
}
#ifndef WK_RT_HOST
extern int open(const char *path, int flags, ...);
extern int close(int fd);
extern FILE *fdopen(int fd, const char *mode);
static void descriptors(void)
{
    FILE *f;
    int fd;
    char b[8];
    const char *name = "rtwpafd.tmp";
    fd = open(name, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    CHECK(fd >= 0);
    f = fdopen(fd, "wb"); CHECK(f != NULL);
    if (f) { CHECK(fwrite("ab", 1, 2, f) == 2); CHECK(fclose(f) == 0); }
    fd = open(name, O_APPEND | O_WRONLY); CHECK(fd >= 0);
    f = fdopen(fd, "ab"); CHECK(f != NULL);
    if (f) { CHECK(fwrite("cd", 1, 2, f) == 2); CHECK(fclose(f) == 0); }
    fd = open(name, O_RDONLY); CHECK(fd >= 0);
    f = fdopen(fd, "rb"); CHECK(f != NULL);
    if (f) { CHECK(fread(b, 1, 8, f) == 4 && !memcmp(b, "abcd", 4)); CHECK(fclose(f) == 0); }
    fd = open(name, O_RDONLY); CHECK(fd >= 0); CHECK(close(fd) == 0);
    CHECK(close(-1) == -1 && fdopen(-1, "r") == NULL);
    CHECK(remove(name) == 0);
    CHECK(open(name, O_RDONLY) == -1);
}
#endif
int main(int argc, char **argv)
{
#ifndef WK_RT_HOST
    if (argc > 1 && !strcmp(argv[1], "abort")) abort();
#else
    (void)argc; (void)argv;
#endif
    formatting(); classifications(); numbers(); scanning(); division();
#ifndef WK_RT_HOST
    descriptors();
#endif
    printf("rt_wpa: %d checks, %d failures\n", checks, failed);
    return failed ? 1 : 0;
}
