/* Host test of the portable WDM run-time routines (src/kernel/wdmrtl.c;
 * design record 0005, section 3.2), called through the table a hosted
 * driver's imports are linked from.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wdmrtl.h"
#include "wdmsd.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static int pureCalls;
static int allocateFails;
void *WkRtlAllocate(unsigned long bytes) { return allocateFails ? NULL : malloc(bytes); }
void WkRtlPureCall(void) { ++pureCalls; }

static void *find(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkRtlExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}
#define CALL(type, name) ((type)find(name))

typedef uint16_t u16;
typedef struct { uint16_t Length, MaximumLength; void *Buffer; } STRING_;

static u16 *wide(const char *s)
{
    static u16 pool[64][128];
    static int next;
    u16 *p = pool[next = (next + 1) % 64];
    size_t i = 0;
    do p[i] = (unsigned char)s[i]; while (s[i++]);
    return p;
}
static int sameWide(const u16 *a, const char *b)
{
    while (*b && *a == (unsigned char)*b) ++a, ++b;
    return !*a && !*b;
}

static char out[300];
typedef int (*SNPRINTF)(char *, size_t, const char *, ...);
typedef int (*SPRINTF)(char *, const char *, ...);
typedef int (*WSPRINTF)(u16 *, const u16 *, ...);
typedef int (*WSNPRINTF)(u16 *, size_t, const u16 *, ...);
static int vcall(const char *name, size_t size, const char *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = size ? CALL(int (*)(char *, size_t, const char *, va_list), name)(out, size, f, a)
             : CALL(int (*)(char *, const char *, va_list), name)(out, f, a);
    va_end(a);
    return n;
}

static int wcall(u16 *w, size_t size, const u16 *f, ...)
{
    va_list a;
    int n;
    va_start(a, f);
    n = CALL(int (*)(u16 *, size_t, const u16 *, va_list), "_vsnwprintf")(w, size, f, a);
    va_end(a);
    return n;
}

static void formats(void)
{
    SPRINTF p = (SPRINTF)find("sprintf");
    SNPRINTF np = (SNPRINTF)find("_snprintf");
    u16 w[64];
    STRING_ a = { 3, 4, "abcdef" }, u = { 6, 8, NULL };
    u.Buffer = wide("uvwxyz");
#define FMT(want, ...) CHECK(p(out, __VA_ARGS__) == (int)strlen(want) && !strcmp(out, want))
    FMT("plain 100%", "plain %d%%", 100);
    FMT("-5 +5  5", "%d %+d % d", -5, 5, 5);
    FMT("   42|42   |00042", "%5d|%-5d|%05d", 42, 42, 42);
    FMT("-0042|  -42", "%05d|%5d", -42, -42);
    FMT("007|  007", "%.3d|%5.3d", 7, 7);
    FMT("ff FF 0xff 0XFF 377 0377", "%x %X %#x %#X %o %#o", 255, 255, 255, 255, 255, 255);
    FMT("0 0", "%x %#x", 0, 0);
    FMT("", "%.0d", 0);
    FMT("4294967295 -2147483648", "%u %d", 0xffffffffu, (int)0x80000000u);
    FMT("18446744073709551615 -9223372036854775808", "%I64u %I64d", UINT64_MAX, INT64_MIN);
    FMT("123456789abcdef0", "%I64x", 0x123456789abcdef0ULL);
    FMT("1311768467463790320", "%Lu", 0x123456789abcdef0ULL);
    FMT("1311768467463790320", "%llu", 0x123456789abcdef0ULL);
    FMT("9 9", "%ld %I32u", 9, 9u);
    FMT("65535 -1 1", "%hu %hd %hx", 0x1ffff, 0xffff, 0x10001);
    FMT("a b", "%c %C", 'a', 'b');
    FMT("[  x][x  ]", "[%3c][%-3c]", 'x', 'x');
    FMT("[abc][  abc][abc  ][ab]", "[%s][%5s][%-5s][%.2s]", "abc", "abc", "abc", "abc");
    FMT("[  ab]", "[%*.*s]", 4, 2, "abc");
    FMT("[x   ]", "[%*s]", -4, "x");
    FMT("(null)", "%s", (char *)NULL);
    FMT("wide wide narrow", "%S %ws %hs", wide("wide"), wide("wide"), "narrow");
    FMT("abc uvw (null)", "%Z %wZ %Z", &a, &u, (STRING_ *)NULL);
    FMT("f", "%f");                    /* no argument taken */
    FMT("tail", "tail%");
    CHECK(p(out, "%p", (void *)0x1a2b) == (int)sizeof(void *) * 2 && !strcmp(out + sizeof(void *) * 2 - 4, "1A2B"));
    {
        u16 high[] = { 'a', 0x3b1, 'b', 0 };
        FMT("a?b", "%S", high);
    }
    /* _snprintf's ends: room for the terminator, none, and too small. */
    memset(out, '#', sizeof(out));
    CHECK(np(out, 5, "%s", "abcd") == 4 && !strcmp(out, "abcd"));
    memset(out, '#', sizeof(out));
    CHECK(np(out, 4, "%s", "abcd") == 4 && !memcmp(out, "abcd#", 5));
    memset(out, '#', sizeof(out));
    CHECK(np(out, 3, "%s", "abcd") == -1 && !memcmp(out, "abc#", 4));
    CHECK(vcall("vsprintf", 0, "%d-%s", 7, "x") == 3 && !strcmp(out, "7-x"));
    CHECK(vcall("_vsnprintf", 2, "%d-%s", 7, "x") == -1);
    CHECK(((WSPRINTF)find("swprintf"))(w, wide("%s %S %d %c"), wide("w"), "n", 3, 'c') == 7 && sameWide(w, "w n 3 c"));
    CHECK(wcall(w, 16, wide("%d%s"), 4, wide("x")) == 2 && sameWide(w, "4x") && wcall(w, 1, wide("%d"), 44) == -1);
    CHECK(((WSNPRINTF)find("_snwprintf"))(w, 3, wide("%s"), wide("abcd")) == -1);
    CHECK(((WSNPRINTF)find("_snwprintf"))(w, 8, wide("%ls|%hs"), wide("ab"), "cd") == 5 && sameWide(w, "ab|cd"));
}

typedef size_t (*LEN)(const void *);
typedef void *(*COPY)(void *, const void *);
typedef void *(*NCOPY)(void *, const void *, size_t);
typedef int (*CMP)(const void *, const void *);
typedef int (*NCMP)(const void *, const void *, size_t);
typedef void *(*CHR)(const void *, int);
typedef void *(*WCHR)(const void *, u16);
typedef size_t (*SPAN)(const void *, const void *);
typedef void *(*INPLACE)(void *);

static void strings(void)
{
    char b[32];
    u16 w[32];
    u16 *ws = wide("hello");
    static const char s[] = "hello";
    CHECK(CALL(LEN, "strlen")("abc") == 3 && CALL(LEN, "wcslen")(wide("abcd")) == 4);
    CHECK(CALL(COPY, "strcpy")(b, "ab") == b && !strcmp(b, "ab"));
    CHECK(CALL(COPY, "strcat")(b, "cd") == b && !strcmp(b, "abcd"));
    CHECK(CALL(COPY, "wcscpy")(w, wide("ab")) == w && CALL(COPY, "wcscat")(w, wide("cd")) == w && sameWide(w, "abcd"));
    memset(b, '#', sizeof(b));
    CALL(NCOPY, "strncpy")(b, "ab", 4);
    CHECK(!memcmp(b, "ab\0\0#", 5));
    memset(b, '#', sizeof(b));
    CALL(NCOPY, "strncpy")(b, "abcdef", 3);
    CHECK(!memcmp(b, "abc#", 4));
    strcpy(b, "ab");
    CALL(NCOPY, "strncat")(b, "cdef", 2);
    CHECK(!strcmp(b, "abcd"));
    CALL(NCOPY, "wcsncpy")(w, wide("abc"), 6);
    CALL(NCOPY, "wcsncat")(w, wide("defg"), 1);
    CHECK(sameWide(w, "abcd"));
    CHECK(!CALL(CMP, "strcmp")("a", "a") && CALL(CMP, "strcmp")("a", "b") < 0 && CALL(CMP, "strcmp")("\xff", "a") > 0);
    CHECK(!CALL(CMP, "wcscmp")(wide("ab"), wide("ab")) && CALL(CMP, "wcscmp")(wide("b"), wide("ab")) > 0);
    CHECK(!CALL(NCMP, "strncmp")("abX", "abY", 2) && CALL(NCMP, "strncmp")("abX", "abY", 3) < 0 && !CALL(NCMP, "strncmp")("a", "a", 9));
    CHECK(!CALL(NCMP, "wcsncmp")(wide("abX"), wide("abY"), 2));
    CHECK(!CALL(CMP, "_stricmp")("AbC", "aBc") && CALL(CMP, "_stricmp")("a", "B") < 0 && CALL(CMP, "_stricmp")("_", "A") < 0);
    CHECK(!CALL(NCMP, "_strnicmp")("ABx", "aby", 2) && CALL(NCMP, "_strnicmp")("ABx", "aby", 3) < 0);
    CHECK(!CALL(CMP, "_wcsicmp")(wide("AbC"), wide("aBc")) && !CALL(NCMP, "_wcsnicmp")(wide("ABx"), wide("aby"), 2));
    CHECK(CALL(CHR, "strchr")(s, 'l') == s + 2 && CALL(CHR, "strrchr")(s, 'l') == s + 3 && !CALL(CHR, "strchr")(s, 'z') &&
          CALL(CHR, "strchr")(s, 0) == s + 5 && CALL(CHR, "strrchr")(s, 0) == s + 5 && !CALL(CHR, "strrchr")(s, 'z'));
    CHECK(CALL(WCHR, "wcschr")(ws, 'l') == ws + 2 && CALL(WCHR, "wcsrchr")(ws, 'l') == ws + 3);
    CHECK(CALL(SPAN, "strspn")("aabc", "ab") == 3 && CALL(SPAN, "wcsspn")(wide("xa"), wide("b")) == 0 &&
          CALL(SPAN, "wcscspn")(wide("abc"), wide("xc")) == 2 && CALL(SPAN, "wcscspn")(wide("abc"), wide("")) == 3);
    CHECK(CALL(COPY, "strstr")((void *)s, "ll") == s + 2 && CALL(COPY, "strstr")((void *)s, "") == s && !CALL(COPY, "strstr")((void *)s, "lx"));
    CHECK(CALL(COPY, "wcsstr")(ws, wide("lo")) == ws + 3);
    strcpy(b, "aBc1");
    CHECK(CALL(INPLACE, "_strrev")(b) == b && !strcmp(b, "1cBa"));
    CALL(INPLACE, "_strupr")(b);
    CHECK(!strcmp(b, "1CBA"));
    CALL(INPLACE, "_strlwr")(b);
    CHECK(!strcmp(b, "1cba"));
    *b = 0;
    CHECK(CALL(INPLACE, "_strrev")(b) == b && !*b);
    CALL(COPY, "wcscpy")(w, wide("aBc"));
    CALL(INPLACE, "_wcsrev")(w);
    CHECK(sameWide(w, "cBa"));
    CALL(INPLACE, "_wcsupr")(w);
    CHECK(sameWide(w, "CBA"));
    CALL(INPLACE, "_wcslwr")(w);
    CHECK(sameWide(w, "cba"));
    strcpy(b, "abcd");
    CALL(char *(*)(char *, int, size_t), "_strnset")(b, 'x', 2);
    CHECK(!strcmp(b, "xxcd"));
    CALL(char *(*)(char *, int), "_strset")(b, 'y');
    CHECK(!strcmp(b, "yyyy"));
    CALL(u16 *(*)(u16 *, u16, size_t), "_wcsnset")(w, 'z', 9);
    CHECK(sameWide(w, "zzz"));
    CHECK(CALL(void *(*)(const void *, int, size_t), "memchr")("abc", 'c', 3) && !CALL(void *(*)(const void *, int, size_t), "memchr")("abc", 'c', 2));
    CALL(void (*)(void *, const void *, size_t), "RtlCopyMemory")(b, "qrs", 4);
    CHECK(!strcmp(b, "qrs"));
}

static void conversions(void)
{
    u16 w[8];
    char b[40];
    typedef size_t (*CONVERT)(void *, const void *, size_t);
    static const char *const classes[] = { "isdigit", "islower", "isupper", "isprint", "isspace", "isxdigit" };
    static const char samples[] = "5aZ \tg~";
    static const int expected[6][7] = {
        { 1, 0, 0, 0, 0, 0, 0 }, { 0, 1, 0, 0, 0, 1, 0 }, { 0, 0, 1, 0, 0, 0, 0 },
        { 1, 1, 1, 1, 0, 1, 1 }, { 0, 0, 0, 1, 1, 0, 0 }, { 1, 1, 0, 0, 0, 0, 0 } };
    int i, k;
    for (i = 0; i < 6; ++i)
        for (k = 0; k < 7; ++k) CHECK(!!CALL(int (*)(int), classes[i])(samples[k]) == expected[i][k]);
    CHECK(CALL(int (*)(int), "toupper")('a') == 'A' && CALL(int (*)(int), "tolower")('A') == 'a' && CALL(int (*)(int), "toupper")('1') == '1');
    CHECK(CALL(u16 (*)(u16), "towupper")(0xe9) == 0xc9 && CALL(u16 (*)(u16), "towupper")(0xf7) == 0xf7 && CALL(u16 (*)(u16), "towupper")(0xff) == 0x178 &&
          CALL(u16 (*)(u16), "towlower")(0xc9) == 0xe9 && CALL(u16 (*)(u16), "towlower")(0x178) == 0xff && CALL(u16 (*)(u16), "towupper")('q') == 'Q');
    CHECK(CALL(CONVERT, "mbstowcs")(w, "ab", 8) == 2 && sameWide(w, "ab"));
    CHECK(CALL(CONVERT, "mbstowcs")(w, "abc", 2) == 2 && CALL(CONVERT, "mbstowcs")(NULL, "abc", 0) == 3);
    CHECK(CALL(CONVERT, "mbstowcs")(w, "a\xe9", 8) == (size_t)-1);
    CHECK(CALL(CONVERT, "wcstombs")(b, wide("ab"), 8) == 2 && !strcmp(b, "ab") && CALL(CONVERT, "wcstombs")(NULL, wide("abcd"), 0) == 4);
    w[0] = 0x3b1;
    w[1] = 0;
    CHECK(CALL(CONVERT, "wcstombs")(b, w, 8) == (size_t)-1);
    CHECK(CALL(int (*)(u16 *, const char *, size_t), "mbtowc")(w, "x", 1) == 1 && w[0] == 'x' && CALL(int (*)(u16 *, const char *, size_t), "mbtowc")(w, "", 1) == 0 &&
          CALL(int (*)(u16 *, const char *, size_t), "mbtowc")(w, "x", 0) == -1 && CALL(int (*)(u16 *, const char *, size_t), "mbtowc")(w, NULL, 1) == 0);
    CHECK(CALL(int (*)(char *, u16), "wctomb")(b, 'y') == 1 && b[0] == 'y' && CALL(int (*)(char *, u16), "wctomb")(b, 0x3b1) == -1 &&
          CALL(int (*)(char *, u16), "wctomb")(NULL, 'y') == 0);
    CHECK(CALL(int (*)(const char *), "atoi")(" -123x") == -123 && CALL(int (*)(const char *), "atol")("+7") == 7 && CALL(int (*)(const char *), "atoi")("x") == 0);
    CHECK(!strcmp(CALL(char *(*)(int, char *, int), "_itoa")(-255, b, 10), "-255") && !strcmp(CALL(char *(*)(int, char *, int), "_itoa")(255, b, 16), "ff") &&
          !strcmp(CALL(char *(*)(int, char *, int), "_itoa")(-1, b, 2), "11111111111111111111111111111111") &&
          !strcmp(CALL(char *(*)(int, char *, int), "_itoa")(0, b, 10), "0") && !*CALL(char *(*)(int, char *, int), "_itoa")(1, b, 1));
    /* The run time's documented sequence from its default seed, 1. */
    CHECK(CALL(int (*)(void), "rand")() == 41 && CALL(int (*)(void), "rand")() == 18467 && CALL(int (*)(void), "rand")() == 6334);
    CALL(void (*)(unsigned), "srand")(1);
    CHECK(CALL(int (*)(void), "rand")() == 41);
}

static int compareInts(const void *a, const void *b)
{
    int x = *(const int *)a, y = *(const int *)b;
    return x < y ? -1 : x > y;
}

static void sorting(void)
{
    typedef void (*QSORT)(void *, size_t, size_t, int (*)(const void *, const void *));
    int values[257], i, n, ok = 1;
    for (n = 0; n <= 257; n += 1 + n / 3) {
        long sum = 0, after = 0;
        for (i = 0; i < n; ++i) sum += values[i] = (i * 7919) % 101;
        CALL(QSORT, "qsort")(values, (size_t)n, sizeof(int), compareInts);
        for (i = 0; i < n; ++i) after += values[i];
        for (i = 1; i < n; ++i) if (values[i - 1] > values[i]) ok = 0;
        if (sum != after) ok = 0;
    }
    CHECK(ok);
}

typedef struct entry { struct entry *Next; } ENTRY;
typedef struct dbl { struct dbl *Flink, *Blink; } DBL;
typedef struct { ENTRY *Next; uint16_t Depth, Sequence; } SLIST;

static void interlocked(void)
{
    uintptr_t lock = 0;
    uint32_t v = 5;
    int64_t big = 0xffffffffLL, exchange = 9, comparand = 0x100000000LL;
    ENTRY head = { NULL }, a, b;
    SLIST list = { NULL, 0, 0 };
    DBL d = { &d, &d }, x, y;
    CHECK(CALL(uint32_t (*)(uint32_t *, uint32_t, uintptr_t *), "ExfInterlockedAddUlong")(&v, 3, &lock) == 5 && v == 8);
    CHECK(CALL(uint32_t (*)(uint32_t *, uint32_t, uintptr_t *), "Exfi386InterlockedExchangeUlong")(&v, 1, &lock) == 8 && v == 1);
    CHECK(CALL(int64_t (*)(int64_t *, int64_t, uintptr_t *), "ExInterlockedAddLargeInteger")(&big, 1, &lock) == 0xffffffffLL && big == 0x100000000LL);
    CHECK(CALL(int64_t (*)(int64_t *, int64_t *, int64_t *, uintptr_t *), "ExInterlockedCompareExchange64")(&big, &exchange, &comparand, &lock) == comparand && big == 9);
    CHECK(CALL(int64_t (*)(int64_t *, int64_t *, int64_t *, uintptr_t *), "ExInterlockedCompareExchange64")(&big, &comparand, &comparand, &lock) == 9 && big == 9);
    big = 0xffffffffLL;
    CALL(void (*)(int64_t *, uint32_t), "ExInterlockedAddLargeStatistic")(&big, 2);
    CHECK(big == 0x100000001LL);
    CHECK(!CALL(ENTRY *(*)(ENTRY *, ENTRY *, uintptr_t *), "ExfInterlockedPushEntryList")(&head, &a, &lock) &&
          CALL(ENTRY *(*)(ENTRY *, ENTRY *, uintptr_t *), "ExfInterlockedPushEntryList")(&head, &b, &lock) == &a);
    CHECK(CALL(ENTRY *(*)(ENTRY *, uintptr_t *), "ExfInterlockedPopEntryList")(&head, &lock) == &b &&
          CALL(ENTRY *(*)(ENTRY *, uintptr_t *), "ExfInterlockedPopEntryList")(&head, &lock) == &a &&
          !CALL(ENTRY *(*)(ENTRY *, uintptr_t *), "ExfInterlockedPopEntryList")(&head, &lock));
    CHECK(!CALL(ENTRY *(*)(SLIST *, ENTRY *, uintptr_t *), "ExInterlockedPushEntrySList")(&list, &a, &lock) &&
          CALL(ENTRY *(*)(SLIST *, ENTRY *, uintptr_t *), "ExInterlockedPushEntrySList")(&list, &b, &lock) == &a && list.Depth == 2);
    CHECK(CALL(ENTRY *(*)(SLIST *, uintptr_t *), "ExInterlockedPopEntrySList")(&list, &lock) == &b &&
          CALL(ENTRY *(*)(SLIST *, uintptr_t *), "ExInterlockedPopEntrySList")(&list, &lock) == &a &&
          !CALL(ENTRY *(*)(SLIST *, uintptr_t *), "ExInterlockedPopEntrySList")(&list, &lock) && !list.Depth);
    CHECK(!CALL(DBL *(*)(DBL *, DBL *, uintptr_t *), "ExfInterlockedInsertTailList")(&d, &x, &lock) &&
          CALL(DBL *(*)(DBL *, DBL *, uintptr_t *), "ExfInterlockedInsertHeadList")(&d, &y, &lock) == &x && d.Flink == &y && d.Blink == &x);
    CHECK(CALL(DBL *(*)(DBL *, uintptr_t *), "ExfInterlockedRemoveHeadList")(&d, &lock) == &y &&
          CALL(DBL *(*)(DBL *, uintptr_t *), "ExfInterlockedRemoveHeadList")(&d, &lock) == &x &&
          !CALL(DBL *(*)(DBL *, uintptr_t *), "ExfInterlockedRemoveHeadList")(&d, &lock) && d.Flink == &d);
    CHECK(!CALL(DBL *(*)(DBL *, DBL *, uintptr_t *), "ExfInterlockedInsertHeadList")(&d, &y, &lock) &&
          CALL(DBL *(*)(DBL *, DBL *, uintptr_t *), "ExfInterlockedInsertTailList")(&d, &x, &lock) == &y);
}

typedef struct { int16_t Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday; } FIELDS;
typedef void (*TO_FIELDS)(const int64_t *, FIELDS *);
typedef unsigned char (*FROM_FIELDS)(const FIELDS *, int64_t *);

static void timesAre(int64_t t, int y, int mo, int d, int h, int mi, int s, int ms, int wd)
{
    FIELDS f;
    int64_t back = 0;
    CALL(TO_FIELDS, "RtlTimeToTimeFields")(&t, &f);
    CHECK(f.Year == y && f.Month == mo && f.Day == d && f.Hour == h && f.Minute == mi && f.Second == s &&
          f.Milliseconds == ms && f.Weekday == wd);
    CHECK(CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &back) && back == t / 10000 * 10000);
}

static void rtl(void)
{
    uint32_t remainder;
    int64_t t;
    FIELDS f = { 2000, 2, 29, 0, 0, 0, 0, 0 };
    unsigned char guid[16], back[16];
    STRING_ s = { 0, 0, NULL }, x = { 10, 12, NULL };
    typedef int32_t (*TO_TEXT)(const void *, STRING_ *);
    typedef int32_t (*FROM_TEXT)(const STRING_ *, void *);
    typedef int64_t (*MAGIC)(int64_t, int64_t, char);
    int i;
    int64_t day = 864000000000LL;
    CHECK(CALL(u16 (*)(u16), "RtlUshortByteSwap")(0x1234) == 0x3412 && CALL(uint32_t (*)(uint32_t), "RtlUlongByteSwap")(0x12345678) == 0x78563412 &&
          CALL(uint64_t (*)(uint64_t), "RtlUlonglongByteSwap")(0x0102030405060708ULL) == 0x0807060504030201ULL);
    CHECK(CALL(int64_t (*)(int32_t), "RtlConvertLongToLargeInteger")(-2) == -2 && CALL(int64_t (*)(uint32_t), "RtlConvertUlongToLargeInteger")(0xfffffffeu) == 0xfffffffeLL);
    CHECK(CALL(int64_t (*)(int64_t, int32_t), "RtlExtendedIntegerMultiply")(0x100000001LL, -3) == -0x300000003LL);
    CHECK(CALL(int64_t (*)(int64_t, uint32_t, uint32_t *), "RtlExtendedLargeIntegerDivide")(1000000000007LL, 10, &remainder) == 100000000000LL && remainder == 7);
    CHECK(CALL(int64_t (*)(int64_t, uint32_t, uint32_t *), "RtlExtendedLargeIntegerDivide")(21, 2, NULL) == 10);
    /* Division by 10000 with the magic number 0xd1b71758e219652c, shift 13. */
    for (i = 0; i < 40; ++i) {
        int64_t n = (int64_t)i * 123456789012LL * (i & 1 ? -1 : 1);
        CHECK(CALL(MAGIC, "RtlExtendedMagicDivide")(n, (int64_t)0xd1b71758e219652cULL, 13) == n / 10000);
    }
    timesAre(0, 1601, 1, 1, 0, 0, 0, 0, 1);
    timesAre(116444736000000000LL, 1970, 1, 1, 0, 0, 0, 0, 4);
    timesAre(125963423990000000LL, 2000, 2, 29, 23, 59, 59, 0, 2);
    timesAre(129223295999995000LL, 2010, 6, 29, 23, 59, 59, 999, 2);
    for (i = 0; i < 400; ++i) {        /* each day of these round trips, and the weekday steps */
        FIELDS g, h;
        int64_t d0 = 116444736000000000LL + (int64_t)i * 366 * day + day / 2, d1 = d0 + day, r;
        CALL(TO_FIELDS, "RtlTimeToTimeFields")(&d0, &g);
        CALL(TO_FIELDS, "RtlTimeToTimeFields")(&d1, &h);
        if (!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&g, &r) || r != d0 || h.Weekday != (g.Weekday + 1) % 7) { CHECK(0); break; }
    }
    CHECK(CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    f.Year = 1900;
    CHECK(!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    f.Year = 1600;
    CHECK(!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    f.Year = 2001; f.Month = 13;
    CHECK(!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    f.Month = 4; f.Day = 31;
    CHECK(!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    f.Day = 30; f.Hour = 24;
    CHECK(!CALL(FROM_FIELDS, "RtlTimeFieldsToTime")(&f, &t));
    CHECK(CALL(uint32_t (*)(STRING_ *), "RtlxAnsiStringToUnicodeSize")(&x) == 22 && CALL(uint32_t (*)(STRING_ *), "RtlxUnicodeStringToAnsiSize")(&x) == 6);
    for (i = 0; i < 16; ++i) guid[i] = (unsigned char)(i * 17);
    CHECK(!CALL(TO_TEXT, "RtlStringFromGUID")(guid, &s) && s.Length == 76 && s.MaximumLength == 78 &&
          sameWide(s.Buffer, "{33221100-5544-7766-8899-AABBCCDDEEFF}"));
    CHECK(!CALL(FROM_TEXT, "RtlGUIDFromString")(&s, back) && !memcmp(guid, back, 16));
    ((u16 *)s.Buffer)[36] = 'f';
    CHECK(!CALL(FROM_TEXT, "RtlGUIDFromString")(&s, back) && !memcmp(guid, back, 16));
    ((u16 *)s.Buffer)[36] = 'g';
    CHECK(CALL(FROM_TEXT, "RtlGUIDFromString")(&s, back) == (int32_t)0xc000000d);
    ((u16 *)s.Buffer)[36] = 'f';
    ((u16 *)s.Buffer)[9] = '0';
    CHECK(CALL(FROM_TEXT, "RtlGUIDFromString")(&s, back) == (int32_t)0xc000000d);
    s.Length = 74;
    CHECK(CALL(FROM_TEXT, "RtlGUIDFromString")(&s, back) == (int32_t)0xc000000d);
    free(s.Buffer);
    allocateFails = 1;
    CHECK(CALL(TO_TEXT, "RtlStringFromGUID")(guid, &s) == (int32_t)0xc0000017);
    CALL(int (*)(void), "_purecall")();
    CHECK(pureCalls == 1);
}

/* The WDM 1.20 names of this file (docs/testing/wdm-120-trivial-names.md). */
static void wdm120(void)
{
    typedef struct entry { struct entry *Next; } ENTRY_;
    typedef struct { ENTRY_ *Next; u16 Depth, Sequence; } SLIST_;
    typedef int32_t (*TO_STRING)(uint64_t, uint32_t, STRING_ *);
    typedef int32_t (*HASH)(const STRING_ *, unsigned char, uint32_t, uint32_t *);
    SLIST_ list = { NULL, 0, 0 };
    ENTRY_ a, b;
    STRING_ s;
    u16 buffer[32];
    uint32_t hash = 0;
    CHECK(!CALL(ENTRY_ *(*)(SLIST_ *, ENTRY_ *), "InterlockedPushEntrySList")(&list, &a) &&
          CALL(ENTRY_ *(*)(SLIST_ *, ENTRY_ *), "InterlockedPushEntrySList")(&list, &b) == &a && list.Depth == 2);
    CHECK(CALL(ENTRY_ *(*)(SLIST_ *), "InterlockedPopEntrySList")(&list) == &b &&
          CALL(ENTRY_ *(*)(SLIST_ *), "InterlockedPopEntrySList")(&list) == &a &&
          !CALL(ENTRY_ *(*)(SLIST_ *), "InterlockedPopEntrySList")(&list) && !list.Depth && list.Sequence == 4);
    s.Length = 0;
    s.MaximumLength = sizeof(buffer);
    s.Buffer = buffer;
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(UINT64_C(0x123456789ab), 16, &s) == 0 && s.Length == 22 &&
          buffer[0] == '1' && buffer[10] == 'B' && buffer[11] == 0);
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(0, 0, &s) == 0 && s.Length == 2 && buffer[0] == '0' && buffer[1] == 0);
    s.MaximumLength = 16;
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(UINT64_C(18446744073709551615), 10, &s) == (int32_t)0x80000005);
    s.MaximumLength = 6;
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(123, 10, &s) == (int32_t)0x80000005);
    s.MaximumLength = 8;
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(123, 10, &s) == 0 && s.Length == 6 && buffer[2] == '3' && buffer[3] == 0);
    s.MaximumLength = 6;
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(1234, 10, &s) == (int32_t)0x80000005);
    CHECK(CALL(TO_STRING, "RtlInt64ToUnicodeString")(5, 7, &s) == (int32_t)0xc000000d);
    s.Buffer = wide("Ab");
    s.Length = 4;
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&s, 0, 1, &hash) == 0 && hash == 'A' * 65599u + 'b');
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&s, 1, 0, &hash) == 0 && hash == 'A' * 65599u + 'B');
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&s, 1, 2, &hash) == (int32_t)0xc000000d);
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&s, 1, 0, NULL) == (int32_t)0xc000000d);
}

/* The three exact security descriptor routines: made empty, a DACL set and
 * taken away, the length of an absolute and of a self-relative descriptor
 * with its parts rounded to 4 bytes. */
typedef struct { uint8_t Revision, Sbz1; uint16_t Control; void *Owner, *Group, *Sacl, *Dacl; } T_SD;
typedef struct { uint8_t Revision, Sbz1; uint16_t Control; uint32_t Owner, Group, Sacl, Dacl; } T_SDR;
typedef int32_t (*SD_CREATE)(T_SD *, uint32_t);
typedef uint32_t (*SD_LENGTH)(const void *);
typedef int32_t (*SD_SET_DACL)(T_SD *, uint8_t, void *, uint8_t);
static void securityDescriptors(void)
{
    static uint8_t sid1[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };              /* S-1-5-18: 12 bytes */
    static uint8_t sid2[16] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0 };  /* 16 bytes */
    static uint16_t acl[5] = { 2, 10, 0, 0, 0 };                                      /* AclSize 10: rounded to 12 */
    uint8_t rel[64];
    T_SD sd;
    T_SDR r;
    memset(&sd, 0x55, sizeof(sd));
    CHECK(CALL(SD_CREATE, "RtlCreateSecurityDescriptor")(&sd, 2) == (int32_t)0xc0000058);
    CHECK(CALL(SD_CREATE, "RtlCreateSecurityDescriptor")(&sd, 1) == 0 && sd.Revision == 1 && !sd.Control &&
          !sd.Owner && !sd.Group && !sd.Sacl && !sd.Dacl && !sd.Sbz1);
    CHECK(CALL(SD_LENGTH, "RtlLengthSecurityDescriptor")(&sd) == sizeof(T_SD));
    CHECK(CALL(SD_SET_DACL, "RtlSetDaclSecurityDescriptor")(&sd, 1, acl, 1) == 0 && sd.Dacl == acl && sd.Control == (4 | 8));
    CHECK(CALL(SD_SET_DACL, "RtlSetDaclSecurityDescriptor")(&sd, 1, acl, 0) == 0 && sd.Control == 4);
    sd.Owner = sid1;
    sd.Group = sid2;
    sd.Sacl = acl;                                     /* not present: not counted */
    CHECK(CALL(SD_LENGTH, "RtlLengthSecurityDescriptor")(&sd) == sizeof(T_SD) + 12 + 16 + 12);
    sd.Control |= 0x10;
    CHECK(CALL(SD_LENGTH, "RtlLengthSecurityDescriptor")(&sd) == sizeof(T_SD) + 12 + 16 + 12 + 12);
    CHECK(CALL(SD_SET_DACL, "RtlSetDaclSecurityDescriptor")(&sd, 0, NULL, 0) == 0 && sd.Control == 0x10 && sd.Dacl == acl);
    CHECK(CALL(SD_LENGTH, "RtlLengthSecurityDescriptor")(&sd) == sizeof(T_SD) + 12 + 16 + 12);
    sd.Revision = 2;
    CHECK(CALL(SD_SET_DACL, "RtlSetDaclSecurityDescriptor")(&sd, 1, acl, 0) == (int32_t)0xc0000058);
    /* Self-relative: offsets from the start, 0 for none; refused for a DACL set. */
    memset(rel, 0, sizeof(rel));
    r.Revision = 1; r.Sbz1 = 0; r.Control = 0x8000 | 4; r.Owner = 20; r.Group = 0; r.Sacl = 0; r.Dacl = 32;
    memcpy(rel, &r, sizeof(r));
    memcpy(rel + 20, sid1, sizeof(sid1));
    memcpy(rel + 32, acl, sizeof(acl));
    CHECK(CALL(SD_LENGTH, "RtlLengthSecurityDescriptor")(rel) == 20 + 12 + 12);
    CHECK(CALL(SD_SET_DACL, "RtlSetDaclSecurityDescriptor")((T_SD *)rel, 1, acl, 0) == (int32_t)0xc0000079);
}

/* RtlValidSecurityDescriptor and RtlValidRelativeSecurityDescriptor
 * (question 434): each check of the implementation read, passed and failed
 * once, over hand-built descriptors. */
typedef uint8_t (*SD_VALID)(const void *);
typedef uint8_t (*SD_VALID_REL)(const void *, uint32_t, uint32_t);
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
/* An ACL of revision rev at p: its header, count ACEs, size bytes. */
static void aclHeader(uint8_t *p, uint8_t rev, unsigned size, unsigned count)
{
    memset(p, 0, 8);
    p[0] = rev; put16(p + 2, size); put16(p + 4, count);
}
/* A known ACE (type, size) with a one-sub-authority SID after its mask, as
 * much of it as the size holds. */
static void knownAce(uint8_t *p, uint8_t type, unsigned size)
{
    static const uint8_t sid[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    memset(p, 0, size);
    p[0] = type; put16(p + 2, size);
    if (size > 8) memcpy(p + 8, sid, size - 8 < sizeof(sid) ? size - 8 : sizeof(sid));
}
static void validators(void)
{
    SD_VALID valid = CALL(SD_VALID, "RtlValidSecurityDescriptor");
    SD_VALID_REL validRel = CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor");
    static uint8_t sid1[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    static uint8_t sid2[16] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0 };
    uint8_t acl[96], rel[128], badSid[12];
    T_SD sd;
    T_SDR r;
    /* Absolute: owner, group, a DACL with one allowed ACE of 20 bytes. */
    memset(acl, 0, sizeof(acl));
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 0, 20);
    memset(&sd, 0, sizeof(sd));
    sd.Revision = 1; sd.Control = 4; sd.Owner = sid1; sd.Group = sid2; sd.Dacl = acl;
    CHECK(valid(&sd) == 1);
    sd.Revision = 2;
    CHECK(valid(&sd) == 0);
    sd.Revision = 1;
    memcpy(badSid, sid1, 12);
    badSid[0] = 0x11;                                       /* the revision's low nibble only, for an owner */
    sd.Owner = badSid;
    CHECK(valid(&sd) == 1);
    badSid[0] = 2;
    CHECK(valid(&sd) == 0);
    badSid[0] = 1; badSid[1] = 16;                          /* more than 15 sub-authorities */
    CHECK(valid(&sd) == 0);
    sd.Owner = sid1;
    sd.Group = badSid;
    CHECK(valid(&sd) == 0);
    sd.Group = sid2;
    /* The ACL: its revision 2 to 4, an even size of at least its header. */
    acl[0] = 1;
    CHECK(valid(&sd) == 0);
    sd.Control = 0;                                         /* not present: not read */
    CHECK(valid(&sd) == 1);
    sd.Control = 4;
    acl[0] = 5;
    CHECK(valid(&sd) == 0);
    acl[0] = 4;
    CHECK(valid(&sd) == 1);
    acl[0] = 2;
    put16(acl + 2, 29);
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 6, 0);
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 8, 0);
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 8, 1);                                /* an ACE counted with no room for its header */
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 12, 1);                               /* the header must end before the ACL does */
    knownAce(acl + 8, 0x20, 4);
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 0, 20);
    put16(acl + 10, 19);                                    /* an odd ACE size */
    CHECK(valid(&sd) == 0);
    put16(acl + 10, 24);                                    /* past the ACL */
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 1, 18);                               /* a known ACE not a multiple of 4 */
    CHECK(valid(&sd) == 0);
    knownAce(acl + 8, 1, 16);                               /* the header and the SID: enough */
    CHECK(valid(&sd) == 1);
    knownAce(acl + 8, 1, 12);                               /* not the SID */
    CHECK(valid(&sd) == 0);
    knownAce(acl + 8, 2, 20);
    acl[16] = 0x11;                                         /* an ACE's SID revision is exact */
    CHECK(valid(&sd) == 0);
    acl[16] = 1; acl[17] = 16;
    CHECK(valid(&sd) == 0);
    acl[17] = 2;                                            /* the header and a SID of 16: 20, the size */
    CHECK(valid(&sd) == 1);
    acl[17] = 3;                                            /* 24: past it */
    CHECK(valid(&sd) == 0);
    acl[17] = 1;
    CHECK(valid(&sd) == 1);
    /* Object ACEs: revision 4 only; 16 bytes at least; the SID after the
     * GUIDs the flags name. */
    aclHeader(acl, 2, 48, 1);
    memset(acl + 8, 0, 40);
    acl[8] = 5; put16(acl + 10, 40);
    acl[16] = 1;                                            /* ACE_OBJECT_TYPE_PRESENT: one GUID */
    memcpy(acl + 8 + 28, sid1, 12);
    CHECK(valid(&sd) == 0);
    acl[0] = 4;
    CHECK(valid(&sd) == 1);
    acl[8] = 6;
    CHECK(valid(&sd) == 1);
    acl[16] = 3;                                            /* two GUIDs: the SID would start at 44 */
    CHECK(valid(&sd) == 0);
    acl[16] = 1;
    put16(acl + 10, 36);
    CHECK(valid(&sd) == 0);
    put16(acl + 10, 38);
    CHECK(valid(&sd) == 0);
    put16(acl + 10, 12);
    CHECK(valid(&sd) == 0);
    put16(acl + 10, 40);
    acl[36] = 2;
    CHECK(valid(&sd) == 0);
    acl[36] = 1;
    CHECK(valid(&sd) == 1);
    /* The compound ACE and the other object types are taken unread; an
     * unknown type wants its header only. */
    aclHeader(acl, 2, 18, 2);
    acl[8] = 4; acl[9] = 0; put16(acl + 10, 4);
    acl[12] = 7; acl[13] = 0; put16(acl + 14, 4);
    CHECK(valid(&sd) == 1);
    acl[12] = 0x20;
    CHECK(valid(&sd) == 1);
    put16(acl + 14, 2);
    CHECK(valid(&sd) == 0);
    /* Self-relative: header 20, owner at 20, group at 32, DACL at 48. */
    memset(rel, 0, sizeof(rel));
    r.Revision = 1; r.Sbz1 = 0; r.Control = 0x8000 | 4; r.Owner = 20; r.Group = 32; r.Sacl = 0; r.Dacl = 48;
    memcpy(rel, &r, sizeof(r));
    memcpy(rel + 20, sid1, 12);
    memcpy(rel + 32, sid2, 16);
    aclHeader(rel + 48, 2, 28, 1);
    knownAce(rel + 56, 0, 20);
    CHECK(valid(rel) == 1);
    CHECK(validRel(rel, 76, 3) == 1);
    CHECK(validRel(rel, 75, 0) == 0);                       /* the DACL past the buffer */
    CHECK(validRel(rel, 19, 0) == 0);
    rel[0] = 2;
    CHECK(validRel(rel, 76, 0) == 0);
    rel[0] = 1;
    put16(rel + 2, 4);                                      /* not self-relative */
    CHECK(validRel(rel, 76, 0) == 0);
    put16(rel + 2, 0x8004);
    /* An owner inside the header, and one not 4-byte aligned, each over
     * bytes that read as a good SID: refused by the offset alone. */
    {
        uint8_t odd[64];
        memset(odd, 0, sizeof(odd));
        r.Control = 0x8000; r.Owner = 12; r.Group = 0; r.Sacl = 0x0101; r.Dacl = 0;
        memcpy(odd, &r, sizeof(r));                         /* the unused Sacl field: 1, 1, 0, 0 */
        CHECK(validRel(odd, 40, 0) == 0);
        ((T_SDR *)odd)->Owner = 22;
        memcpy(odd + 22, sid1, 12);
        CHECK(validRel(odd, 40, 0) == 0);
        ((T_SDR *)odd)->Owner = 24;                         /* the same SID, aligned: good */
        memcpy(odd + 24, sid1, 12);
        CHECK(validRel(odd, 40, 0) == 1);
        r.Control = 0x8000 | 4; r.Owner = 20; r.Group = 32; r.Sacl = 0; r.Dacl = 48;
    }
    rel[4] = 68;                                            /* fewer than a SID's 12 bytes left */
    CHECK(validRel(rel, 76, 0) == 0);
    rel[4] = 76;                                            /* at the end */
    CHECK(validRel(rel, 76, 0) == 0);
    rel[4] = 20;
    rel[33] = 3;                                            /* the group's SID longer than the bytes left */
    put16(rel + 2, 0x8000);
    CHECK(validRel(rel, 48, 0) == 0);
    rel[33] = 2;
    CHECK(validRel(rel, 48, 0) == 1);
    put16(rel + 2, 0x8004);
    rel[20] = 2;
    CHECK(validRel(rel, 76, 0) == 0);
    rel[20] = 1;
    rel[4] = 0;                                             /* no owner: refused only where required */
    CHECK(validRel(rel, 76, 2) == 1 && validRel(rel, 76, 1) == 0);
    rel[4] = 20;
    rel[8] = 0;
    CHECK(validRel(rel, 76, 1) == 1 && validRel(rel, 76, 2) == 0);
    rel[8] = 32;
    rel[16] = 0;                                            /* a present NULL DACL, also when required */
    CHECK(validRel(rel, 76, 0) == 1 && validRel(rel, 76, 4) == 1);
    put16(rel + 2, 0x8000);                                 /* none: not required, whatever is asked */
    CHECK(validRel(rel, 76, 4) == 1);
    put16(rel + 2, 0x8004);
    rel[16] = 48;
    rel[48] = 1;                                            /* a bad ACL */
    CHECK(validRel(rel, 76, 0) == 0);
    rel[48] = 2;
    put16(rel + 2, 0x8014);                                 /* a present NULL SACL, also when required */
    CHECK(validRel(rel, 76, 0) == 1 && validRel(rel, 76, 8) == 1);
    rel[12] = 48;                                           /* the DACL's bytes again, as the SACL */
    CHECK(validRel(rel, 76, 0) == 1);
}

/* The security descriptor cache (kernel/wdmsd.c; question 435), over hooks
 * that count the blocks, watch the lock, and spoil the caller's input while
 * the lock is held, so that a read of the input under the lock shows. */
typedef int32_t (*OB_LOG)(const void *, void **, uint32_t);
typedef void (*OB_COUNT)(void *, uint32_t);
static long sdBlocks, sdLocks, sdHeld, sdBadAlloc;
static int sdFailAlloc;
static uint8_t *sdInput;
static size_t sdInputBytes;
static uint8_t sdSaved[128];
static const void *sdInject;           /* logged by the next lock, before it is taken */
static void *sdInjected;
void *WkSdAllocate(unsigned long bytes)
{
    if (sdHeld) ++sdBadAlloc;
    if (sdFailAlloc) return NULL;
    ++sdBlocks;
    return malloc(bytes);
}
void WkSdFree(void *block)
{
    if (sdHeld) ++sdBadAlloc;
    --sdBlocks;
    free(block);
}
static void sdLogIt(const void *in, void **out, uint32_t bias);
void WkSdLock(void)
{
    if (sdHeld) { printf("FAIL: the cache lock taken twice\n"); ++failures; }
    if (sdInject) {
        const void *in = sdInject;
        sdInject = NULL;
        sdLogIt(in, &sdInjected, 1);
    }
    ++sdLocks;
    sdHeld = 1;
    if (sdInput) { memcpy(sdSaved, sdInput, sdInputBytes); memset(sdInput, 0xEE, sdInputBytes); }
}
void WkSdUnlock(void)
{
    if (!sdHeld) { printf("FAIL: the cache lock released unheld\n"); ++failures; }
    if (sdInput) memcpy(sdInput, sdSaved, sdInputBytes);
    sdHeld = 0;
}
static void *sdFind(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkSdExports; e->Name; ++e) if (!strcmp(e->Name, name)) return e->Address;
    printf("FAIL: export %s missing\n", name);
    exit(1);
}
static void sdLogIt(const void *in, void **out, uint32_t bias)
{
    CHECK(((OB_LOG)sdFind("ObLogSecurityDescriptor"))(in, out, bias) == 0);
}
/* A self-relative descriptor: an owner whose last sub-authority is tag. */
static size_t sdMake(uint8_t *p, uint8_t tag)
{
    static const uint8_t sid[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    T_SDR r;
    memset(p, 0, 32);
    r.Revision = 1; r.Sbz1 = 0; r.Control = 0x8000; r.Owner = 20; r.Group = 0; r.Sacl = 0; r.Dacl = 0;
    memcpy(p, &r, sizeof(r));
    memcpy(p + 20, sid, 12);
    p[28] = tag;
    return 32;
}
static void descriptorCache(void)
{
    OB_LOG obLog = (OB_LOG)sdFind("ObLogSecurityDescriptor");
    OB_COUNT obRef = (OB_COUNT)sdFind("ObReferenceSecurityDescriptor");
    OB_COUNT obDeref = (OB_COUNT)sdFind("ObDereferenceSecurityDescriptor");
    uint8_t *a = malloc(64), b[64], c[64], expect[32];
    void *outA = NULL, *outB = NULL, *outC = NULL, *again = NULL;
    long locks;
    T_SD absolute;
    sdMake(a, 18);
    memcpy(expect, a, 32);
    sdInput = a; sdInputBytes = 32;
    CHECK(obLog(a, &outA, 1) == 0 && outA && outA != (void *)a && !memcmp(outA, expect, 32) && sdBlocks == 1);
    sdInput = NULL;
    free(a);                                              /* the caller's input may go at once */
    CHECK(!memcmp(outA, expect, 32));
    sdInput = b; sdInputBytes = sdMake(b, 18);
    CHECK(obLog(b, &outB, 2) == 0 && outB == outA && sdBlocks == 1);   /* equal content: one copy */
    sdInput = c; sdInputBytes = sdMake(c, 19);
    CHECK(obLog(c, &outC, 1) == 0 && outC != outA && sdBlocks == 2 && ((uint8_t *)outC)[28] == 19);
    sdInput = NULL;
    CHECK(sdBadAlloc == 0 && !sdHeld);
    /* Three references on A, two more by count: four dropped leaves one,
     * without the lock while more than the count remain. */
    obRef(outA, 2);
    locks = sdLocks;
    obDeref(outA, 4);
    CHECK(sdBlocks == 2 && sdLocks == locks);
    obDeref(outA, 1);                                     /* the last: under the lock, the copy freed */
    CHECK(sdBlocks == 1 && sdLocks == locks + 1 && !sdHeld && sdBadAlloc == 0);
    CHECK(obLog(b, &again, 1) == 0 && again && sdBlocks == 2);   /* logged anew */
    obDeref(again, 1);
    obDeref(outC, 1);
    CHECK(sdBlocks == 0);
    /* A last dereference racing a log of the same content: the logger takes
     * its reference between the dereferencer's reading of the count and its
     * taking of the lock; the entry stays linked and the logger's reference
     * good. */
    CHECK(obLog(b, &outA, 1) == 0 && sdBlocks == 1);
    sdMake(c, 18);
    sdInject = c;
    obDeref(outA, 1);
    CHECK(sdInjected == outA && sdBlocks == 1 && !memcmp(outA, b, 32));
    CHECK(obLog(b, &again, 1) == 0 && again == outA && sdBlocks == 1);
    obDeref(again, 1);
    obDeref(sdInjected, 1);
    CHECK(sdBlocks == 0 && sdBadAlloc == 0 && !sdHeld);
    /* Forty contents, more than the cache's lists: each its own copy, and
     * each logged again found by its content. */
    {
        void *outs[40], *found;
        uint8_t d[64];
        int i, j, distinct = 1;
        for (i = 0; i < 40; ++i) { sdMake(d, (uint8_t)(100 + i)); CHECK(obLog(d, &outs[i], 1) == 0); }
        CHECK(sdBlocks == 40);
        for (i = 0; i < 40; ++i) {
            CHECK(((uint8_t *)outs[i])[28] == 100 + i);
            for (j = 0; j < i; ++j) if (outs[i] == outs[j]) distinct = 0;
            sdMake(d, (uint8_t)(100 + i));
            CHECK(obLog(d, &found, 1) == 0 && found == outs[i]);
        }
        CHECK(distinct && sdBlocks == 40);
        for (i = 0; i < 40; ++i) obDeref(outs[i], 2);
        CHECK(sdBlocks == 0);
    }
    /* Offsets survive the copy: gaps, reordered ACLs/SIDs and shared SIDs.
     * Free the source before inspecting every returned component. */
    {
        unsigned layout;
        for (layout = 0; layout < 3; ++layout) {
            uint8_t *input = calloc(1, 100), expected[100];
            T_SDR *r = (T_SDR *)input;
            uint32_t extent;
            void *copy = NULL;
            r->Revision = 1; r->Control = 0x8014;
            r->Owner = 64; r->Group = layout == 2 ? 64 : 32;
            r->Dacl = layout == 1 ? 20 : 80;
            r->Sacl = layout == 1 ? 80 : 20;
            sdMake(b, 18);
            memcpy(input + r->Owner, b + 20, 12);
            memcpy(input + r->Group, b + 20, 12);
            aclHeader(input + r->Dacl, 2, 8, 0);
            aclHeader(input + r->Sacl, 2, 8, 0);
            extent = 88;
            memcpy(expected, input, extent);
            CHECK(obLog(input, &copy, 1) == 0 && copy);
            free(input);
            CHECK(!memcmp(copy, expected, extent));
            CHECK(((uint8_t (*)(const void *, uint32_t, uint32_t))find("RtlValidRelativeSecurityDescriptor"))(copy, extent, 3) == 1);
            obDeref(copy, 1);
            CHECK(sdBlocks == 0);
        }
        /* Reject an overflowing component header without dereferencing it. */
        sdMake(b, 18);
        ((T_SDR *)b)->Owner = 0xfffffffcU;
        CHECK(obLog(b, &outA, 1) == (int32_t)0xc000000d && sdBlocks == 0);
        sdMake(b, 18);
    }
    /* Refused: an absolute descriptor; no memory, nothing linked. */
    memset(&absolute, 0, sizeof(absolute));
    absolute.Revision = 1;
    CHECK(obLog(&absolute, &outA, 1) == (int32_t)0xc000000d && sdBlocks == 0);
    sdFailAlloc = 1;
    CHECK(obLog(b, &outA, 1) == (int32_t)0xc000009a && sdBlocks == 0);
    sdFailAlloc = 0;
    CHECK(obLog(b, &outA, 1) == 0 && sdBlocks == 1);
    obDeref(outA, 1);
    CHECK(sdBlocks == 0);
}

static void seValidator(void)
{
    typedef uint8_t (*SE_VALID)(uint32_t, const void *);
    SE_VALID valid = CALL(SE_VALID, "SeValidSecurityDescriptor");
    uint32_t words[13] = {0x80040001, 20, 0, 0, 32, 0x00000101, 0x05000000, 18};
    uint8_t *bytes = (uint8_t *)words;

    CHECK(valid(32, NULL) == 0 && valid(32, bytes + 1) == 0);
    CHECK(valid(19, bytes) == 0 && valid(31, bytes) == 0);
    CHECK(valid(32, bytes) == 0);
    words[4] = 0;
    CHECK(valid(32, bytes) == 1);  /* null DACL */
    words[0] = 0x00040001;
    CHECK(valid(32, bytes) == 0);  /* absolute layout */
    words[0] = 0x80040001;
    words[1] = 0;
    CHECK(valid(32, bytes) == 0);
    words[1] = 0xfffffffc;
    CHECK(valid(sizeof(words), bytes) == 0);
    words[1] = 20;
    words[2] = 21;
    CHECK(valid(sizeof(words), bytes) == 0);
    words[2] = 0;
    words[4] = 32;
    words[8] = 0x00080002;
    CHECK(valid(40, bytes) == 1);  /* empty DACL */
    words[8] = 0x00140002;
    words[9] = 1;
    words[10] = 0x000c0001;     /* denied ACE, SID exceeds ACE size */
    words[11] = 1;
    words[12] = 1;
    CHECK(valid(sizeof(words), bytes) == 0);
    words[8] = 0x000c0003;
    words[9] = 1;
    words[10] = 4;              /* truncated compound ACE, size zero */
    CHECK(valid(sizeof(words), bytes) == 0);
}

int main(void)
{
    const WK_RTL_EXPORT *a, *b;
    for (a = WkRtlExports; a->Name; ++a)
        for (b = a + 1; b->Name; ++b) if (!strcmp(a->Name, b->Name)) { printf("FAIL: %s twice\n", a->Name); ++failures; }
    formats();
    strings();
    conversions();
    sorting();
    interlocked();
    rtl();
    wdm120();
    securityDescriptors();
    validators();
    seValidator();
    descriptorCache();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d portable run-time checks: formats, strings of both widths, conversions, sorting, interlocked lists and sums, "
           "64-bit arithmetic, times and GUIDs, the security descriptor routines, their validators and the descriptor cache.\n", checks);
    return 0;
}
