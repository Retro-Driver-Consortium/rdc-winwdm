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
void *WkRtlAllocate(unsigned long bytes) { return allocateFails || !bytes ? NULL : malloc(bytes); }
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
    FMT("2596069104", "%Lu", 0x9abcdef0u);
    FMT("2596069104", "%llu", 0x9abcdef0u);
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
    FMT("/////a/A tail", "%e/%E/%f/%g/%G/%a/%A %s",
        1.25, 2.5, 3.75, 4.0, 5.0, "tail");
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
    CHECK(vcall("_vsnprintf", 16, "a%n%s%hn%d", "bc", 7) == 6 && !strcmp(out, "anbcn7"));
    CHECK(np(out, 3, "abc%n") == -1 && !memcmp(out, "abc", 3));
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
          sameWide(s.Buffer, "{33221100-5544-7766-8899-aabbccddeeff}"));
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
    CHECK(s.Length == 76 && s.MaximumLength == 78 && s.Buffer == NULL);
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

#ifdef WK_SD_GUARD_TEST
static unsigned guardCalls;
void WkSdTestGuard(void) { ++guardCalls; }
#endif

#if defined(WK_SD_GUARD_TEST) && defined(WK_VMM)
static int ownRange, ownFs;
static unsigned long vmmVersion = 0x0400;

int WkSehNarrowed(void) { return ownRange; }
int WkSehActive(void) { return ownFs; }
unsigned long WkPlat31VmmVersion(void) { return vmmVersion; }

static void vmmDescriptorGuards(void)
{
    SD_VALID valid = CALL(SD_VALID, "RtlValidSecurityDescriptor");
    SD_VALID_REL relative = CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor");
    uint8_t (*seValid)(uint32_t, const void *) =
        CALL(uint8_t (*)(uint32_t, const void *), "SeValidSecurityDescriptor");
    T_SD absolute = { 0 };
    uint32_t relativeWords[8] = { 0 };
    uint8_t *rel = (uint8_t *)relativeWords;
    static const unsigned long versions[] = { 0x0400, 0x040A, 0x045A, 0x030A };
    size_t v;

    absolute.Revision = 1;
    rel[0] = 1;
    put16(rel + 2, 0x8000);
    rel[4] = 20;
    rel[20] = 1;
    rel[21] = 1;
    rel[27] = 5;
    /* Windows 95's VMM 4.00 guards with the range and FS live; 98 and
     * 98 SE (4.10, 040Ah), Me (4.90, 045Ah) and 3.x read directly even
     * with both live. */
    for (v = 0; v < sizeof(versions) / sizeof(versions[0]); ++v)
    for (vmmVersion = versions[v], ownRange = 0; ownRange <= 1; ++ownRange) {
        for (ownFs = 0; ownFs <= 1; ++ownFs) {
            guardCalls = 0;
            CHECK(valid(&absolute));
            CHECK(valid(rel));
            CHECK(relative(rel, sizeof(relativeWords), 1));
            CHECK(seValid(sizeof(relativeWords), rel));
            absolute.Revision = rel[0] = 2;
            CHECK(!valid(&absolute));
            CHECK(!valid(rel));
            CHECK(!relative(rel, sizeof(relativeWords), 1));
            CHECK(!seValid(sizeof(relativeWords), rel));
            CHECK(guardCalls == (vmmVersion == 0x0400 && ownRange && ownFs ? 8U : 0U));
            absolute.Revision = rel[0] = 1;
        }
    }
    ownRange = ownFs = 0;
    vmmVersion = 0x0400;
}
#endif

static void validators(void)
{
    SD_VALID valid = CALL(SD_VALID, "RtlValidSecurityDescriptor");
    SD_VALID_REL validRel = CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor");
    static uint8_t sid1[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    static uint8_t sid2[16] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0 };
    uint32_t aclWords[24];
    uint8_t *acl = (uint8_t *)aclWords;
    uint8_t rel[128], badSid[12];
    T_SD sd;
    T_SDR r;
    /* Absolute: owner, group, a DACL with one allowed ACE of 20 bytes. */
    memset(aclWords, 0, sizeof(aclWords));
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
    /* The ACL: its revision 2 to 4, aligned address and room for its header. */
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
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 6, 0);
    CHECK(valid(&sd) == 0);
    aclHeader(acl, 2, 8, 0);
    CHECK(valid(&sd) == 1);
    aclHeader(acl + 1, 2, 8, 0);
    sd.Dacl = acl + 1;
    CHECK(valid(&sd) == 0);
    sd.Dacl = acl;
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
    knownAce(acl + 8, 1, 16);                               /* the SID's one sub-authority outside the ACE */
    CHECK(valid(&sd) == 0);
    knownAce(acl + 8, 1, 12);                               /* not the SID */
    CHECK(valid(&sd) == 0);
    knownAce(acl + 8, 2, 20);
    acl[16] = 0x11;                                         /* an ACE's SID revision is exact */
    CHECK(valid(&sd) == 0);
    acl[16] = 1; acl[17] = 16;
    CHECK(valid(&sd) == 0);
    acl[17] = 2;                                            /* a SID of 16 after the mask: 24, past the ACE's 20 */
    CHECK(valid(&sd) == 0);
    acl[17] = 3;                                            /* 24: past it */
    CHECK(valid(&sd) == 0);
    acl[17] = 1;
    CHECK(valid(&sd) == 1);
    /* An object ACE must reserve a full SID after the GUIDs. */
    aclHeader(acl, 4, 28, 1);
    memset(acl + 8, 0, 20);
    acl[8] = 5; put16(acl + 10, 20);
    acl[20] = 1;                                           /* SID revision 1, no sub-authorities */
    CHECK(valid(&sd) == 0);
    /* Object ACEs require revision 4. The flags locate the SID. */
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
    /* A compound impersonation ACE holds server and client SIDs. */
    aclHeader(acl, 3, 44, 1);
    memset(acl + 8, 0, 36);
    acl[8] = 4;
    put16(acl + 10, 36);
    put16(acl + 16, 1);
    memcpy(acl + 20, sid1, 12);
    memcpy(acl + 32, sid1, 12);
    CHECK(valid(&sd) == 1);
    acl[0] = 2;
    CHECK(valid(&sd) == 0);
    acl[0] = 3;
    put16(acl + 16, 2);                                     /* wrong compound type */
    CHECK(valid(&sd) == 0);
    put16(acl + 16, 1);
    acl[32] = 2;                                            /* invalid client SID revision */
    CHECK(valid(&sd) == 0);
    acl[32] = 1;
    put16(acl + 10, 32);                                    /* truncated client SID */
    CHECK(valid(&sd) == 0);
    /* Object audit and alarm ACEs also validate their SIDs. */
    aclHeader(acl, 4, 32, 1);
    memset(acl + 8, 0, 24);
    acl[8] = 7; put16(acl + 10, 24);                        /* system audit object, no GUID */
    memcpy(acl + 20, sid1, 12);
    CHECK(valid(&sd) == 1);
    acl[16] = 4;                                            /* reserved flag does not add a GUID */
    CHECK(valid(&sd) == 1);
    acl[16] = 0;
    acl[21] = 2;                                            /* a second sub-authority outside the ACE */
    CHECK(valid(&sd) == 0);
    acl[8] = 8;                                             /* system alarm object */
    CHECK(valid(&sd) == 0);
    acl[21] = 1;
    CHECK(valid(&sd) == 1);
    /* XP reads no SID of a callback ACE (types 9 to 16). */
    acl[21] = 2;
    acl[8] = 16;                                            /* callback object alarm */
    CHECK(valid(&sd) == 1);
    acl[21] = 1;
    CHECK(valid(&sd) == 1);
    acl[21] = 2;
    acl[8] = 15;                                            /* callback object audit */
    CHECK(valid(&sd) == 1);
    acl[21] = 1;
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 9, 20);                               /* callback allowed: the SID at 8 */
    CHECK(valid(&sd) == 1);
    acl[17] = 2;                                           /* SID would extend past the ACE */
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 18, 2);
    acl[8] = 0x20; acl[9] = 0; put16(acl + 10, 4);
    acl[12] = 0x21; acl[13] = 0; put16(acl + 14, 4);
    CHECK(valid(&sd) == 1);
    put16(acl + 14, 2);
    CHECK(valid(&sd) == 1);
    put16(acl + 14, 5);                                    /* odd size, aligned address */
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 16, 3);
    acl[8] = 0x20; acl[9] = 0; put16(acl + 10, 0);          /* all three stay at offset 8 */
    CHECK(valid(&sd) == 1);
    aclHeader(acl, 2, 28, 6);                               /* the next ACE would start at the end */
    knownAce(acl + 8, 0, 20);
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
    rel[20] = 0x11;
    CHECK(validRel(rel, 76, 0) == 0);
    CHECK(valid(rel) == 1);
    rel[20] = 1;
    CHECK(validRel(rel, 75, 0) == 0);                       /* the DACL past the buffer */
    CHECK(validRel(rel, 19, 0) == 0);
    rel[0] = 2;
    CHECK(validRel(rel, 76, 0) == 0);
    rel[0] = 1;
    put16(rel + 2, 4);                                      /* not self-relative */
    CHECK(validRel(rel, 76, 0) == 0);
    put16(rel + 2, 0x8004);
    /* The length-taking validator requires an aligned owner past the header.
     * The length-less validator accepts a valid owner SID at either offset. */
    {
        uint32_t oddWords[16] = { 0 };
        uint8_t *odd = (uint8_t *)oddWords;
        r.Control = 0x8000; r.Owner = 16; r.Group = 0; r.Sacl = 0; r.Dacl = 0;
        memcpy(odd, &r, sizeof(r));
        memcpy(odd + 16, sid1, 12);                         /* overlaps the unused DACL offset */
        CHECK(validRel(odd, 40, 0) == 0);
        CHECK(valid(odd) == 1);
        odd[4] = 22;
        memcpy(odd + 22, sid1, 12);
        CHECK(validRel(odd, 40, 0) == 0);
        CHECK(valid(odd) == 1);
        odd[4] = 24;                                       /* the same SID, aligned: good */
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
    put16(rel + 2, 0x8000);                                 /* XP ignores required ACL bits */
    CHECK(validRel(rel, 76, 4) == 1 && validRel(rel, 76, 8) == 1 && validRel(rel, 76, 3) == 1);
    rel[12] = rel[16] = 77;                                 /* unused offsets are ignored */
    CHECK(validRel(rel, 76, 12) == 1);
    rel[12] = rel[16] = 0;
    put16(rel + 2, 0x8010);                                 /* a present NULL SACL satisfies it */
    CHECK(validRel(rel, 76, 8) == 1);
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
}
void WkSdUnlock(void)
{
    if (!sdHeld) { printf("FAIL: the cache lock released unheld\n"); ++failures; }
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
    CHECK(obLog(a, &outA, 1) == 0 && outA && outA != (void *)a && !memcmp(outA, expect, 32) && sdBlocks == 1);
    free(a);                                              /* the caller's input may go at once */
    CHECK(!memcmp(outA, expect, 32));
    sdMake(b, 18);
    sdFailAlloc = 1;
    CHECK(obLog(b, &again, 1) == 0 && again == outA && sdBlocks == 1);
    sdFailAlloc = 0;
    if (again) obDeref(again, 1);
    again = NULL;
    CHECK(obLog(b, &outB, 2) == 0 && outB == outA && sdBlocks == 1);   /* equal content: one copy */
    sdMake(c, 19);
    CHECK(obLog(c, &outC, 1) == 0 && outC != outA && sdBlocks == 2 && ((uint8_t *)outC)[28] == 19);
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

static int dbcs, badDecode, badEncode;

static int WK_XP_NTAPI decodeCase(unsigned short *out, unsigned int capacity, unsigned int *bytes,
    const char *in, unsigned int length)
{
    unsigned char first;
    if (badDecode || !length || capacity < length * 2) return -1;
    first = (unsigned char)in[0];
    if (dbcs && (first == 0x81 || first == 0x7c) && length == 2) {
        out[0] = 0x400;
        *bytes = 2;
        return 0;
    }
    out[0] = first == 0x7b ? 0x3c3 : first == 0x7d ? 0xe9 : first;
    if (length == 2) out[1] = (unsigned char)in[1];
    *bytes = 2 * length;
    return 0;
}

static int WK_XP_NTAPI encodeCase(char *out, unsigned int capacity, unsigned int *bytes,
    const unsigned short *in, unsigned int length)
{
    if (badEncode || length != 2 || capacity < 2) return -1;
    out[0] = *in == 0x3a3 ? 'S' : (char)*in;
    *bytes = dbcs && *in == 0xc9 ? 2 : 1;
    return 0;
}

static void groupOneStrings(void)
{
    typedef u16 (*UP)(u16);
    typedef char (*UP_BYTE)(char);
    typedef int32_t (*COMPARE)(const STRING_ *, const STRING_ *, unsigned char);
    typedef unsigned char (*PREDICATE)(const STRING_ *, const STRING_ *, unsigned char);
    typedef int32_t (*UP_STRING)(STRING_ *, const STRING_ *, unsigned char);
    typedef void (*UP_BYTES)(STRING_ *, const STRING_ *);
    typedef int32_t (*HASH)(const STRING_ *, unsigned char, uint32_t, uint32_t *);
    UP up = (UP)WkRtlXpUnicodeLookup("RtlUpcaseUnicodeChar");
    UP_BYTE upper = (UP_BYTE)WkRtlXpApproximateLookup("RtlUpperChar", 1);
    COMPARE compare = (COMPARE)WkRtlXpUnicodeLookup("RtlCompareUnicodeString");
    COMPARE compareBytes = (COMPARE)WkRtlXpApproximateLookup("RtlCompareString", 1);
    PREDICATE equal = (PREDICATE)WkRtlXpUnicodeLookup("RtlEqualUnicodeString");
    PREDICATE prefix = (PREDICATE)WkRtlXpApproximateLookup("RtlPrefixUnicodeString", 1);
    UP_STRING upString = (UP_STRING)WkRtlXpUnicodeLookup("RtlUpcaseUnicodeString");
    UP_BYTES upperBytes = (UP_BYTES)WkRtlXpApproximateLookup("RtlUpperString", 1);
    u16 text[] = { 0x3c3, 0, 0x44f, 0xd800, 0xdf, 0xfb00 };
    u16 caps[] = { 0x3a3, 0, 0x42f, 0xd800, 0xdf, 0xfb00 };
    unsigned char raw[] = { 'a', 0, 0xff, '{', 'z' }, folded[5] = { 0xff, 0xff, 0xff, 0xff, 0xff };
    STRING_ in = { sizeof(text), sizeof(text), text }, expected = { sizeof(caps), sizeof(caps), caps };
    STRING_ out = { 0, 0, NULL }, bytes = { sizeof(raw), sizeof(raw), raw };
    STRING_ dest = { 0, 3, folded };
    uint32_t sum = 2166136261U, hash, caseSensitive;
    unsigned i;
    unsigned char oem = 5;
    CHECK(up && upString);
    if (!up || !upString) return;
    CHECK(!WkRtlXpUnicodeLookup("RtlPrefixUnicodeString"));
    CHECK(!WkRtlXpUnicodeLookup("RtlDowncaseUnicodeChar"));
    CHECK(!WkRtlXpUnicodeLookup("RtlUpcaseUnicodeStringToCountedOemString"));
    /* FNV-1a of the XP SP3 l_intl.nls mapping, serialized as little-endian WCHARs. */
    for (i = 0; i < 65536; ++i) {
        u16 unit = up((u16)i);
        sum = (sum ^ (unit & 0xff)) * 16777619U;
        sum = (sum ^ (unit >> 8)) * 16777619U;
    }
    CHECK(sum == 3373597930U);
    CHECK(up(0x00b5) == 0x00b5 && up(0x0131) == 0x0131);
    CHECK(compare(&in, &expected, 1) == 0 && compare(&in, &expected, 0) == 0x20);
    CHECK(equal(&in, &expected, 1) && !equal(&in, &expected, 0));
    CHECK(prefix(&in, &expected, 1) && !prefix(&in, &expected, 0));
    in.Length = 5;
    CHECK(prefix(&in, &expected, 1) && compare(&in, &expected, 1) == 5 - (int)sizeof(caps));
    CHECK(!prefix(&expected, &in, 1) && !equal(&expected, &in, 1));
    CHECK(upString(&out, &in, 0) == (int32_t)0x80000005U);
    CHECK(!out.Length && !out.MaximumLength && !out.Buffer);
    {
        u16 room[] = { '?', '?', '?' };
        STRING_ given = { 2, 4, room };
        CHECK(upString(&given, &in, 0) == (int32_t)0x80000005U);
        CHECK(given.Length == 2 && given.MaximumLength == 4 && room[0] == '?');
        given.MaximumLength = sizeof(room);
        CHECK(upString(&given, &in, 0) == 0 && given.Length == 5);
        CHECK(!memcmp(room, caps, 4) && room[2] == '?');
        CHECK(upString(&given, &given, 0) == 0 && given.Length == 5);
        CHECK(!memcmp(room, caps, 4) && room[2] == '?');
    }
    /* XP SP3 ntoskrnl RVA 0x127031 writes MaximumLength before allocation. */
    out.Length = 2;
    out.MaximumLength = 8;
    allocateFails = 1;
    CHECK(upString(&out, &in, 1) == (int32_t)0xc0000017U && !out.Buffer &&
          out.Length == 2 && out.MaximumLength == 5);
    allocateFails = 0;
    CHECK(upString(&out, &in, 1) == 0 && out.Length == 5 && out.MaximumLength == 5);
    CHECK(!memcmp(out.Buffer, caps, 4));
    free(out.Buffer);
    in.Length = 0;
    out.Buffer = NULL;
    out.MaximumLength = 0;
    CHECK(upString(&out, &in, 0) == 0 && !out.Length && !out.Buffer);
    CHECK(upString(&out, &in, 1) == 0 && !out.Length && !out.MaximumLength && out.Buffer);
    free(out.Buffer);
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&in, 1, 1, &hash) == 0 && hash == 0);
    in.Length = sizeof(text);
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&in, 1, 1, &hash) == 0);
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&expected, 0, 0, &caseSensitive) == 0 && hash == caseSensitive);
    CHECK(CALL(HASH, "RtlHashUnicodeString")(&in, 1, 2, &hash) == (int32_t)0xc000000d && !hash);
    for (i = 0; i < 256; ++i)
        CHECK((unsigned char)upper((char)i) == (i >= 'a' && i <= 'z' ? i - 32 : i));
    CHECK(!WkXpOemTag(NULL, &oem) && oem == 5);
    CHECK(WkXpOemTag(decodeCase, &oem) && oem == 0);
    CHECK(WkRtlSetXpByteCase(decodeCase, encodeCase));
    CHECK(upper('{') == 'S' && (unsigned char)upper((char)0xe9) == 0xe9);
    dbcs = 1;
    CHECK(WkXpOemTag(decodeCase, &oem) && oem == 1);
    CHECK(WkRtlSetXpByteCase(decodeCase, encodeCase) && upper('|') == '|' && upper('}') == '}');
    badEncode = 1;
    CHECK(!WkRtlSetXpByteCase(decodeCase, encodeCase) && upper('{') == 'S');
    badDecode = 1;
    CHECK(!WkXpOemTag(decodeCase, &oem) && oem == 1);
    upperBytes(&dest, &bytes);
    CHECK(dest.Length == 3 && folded[0] == 'A' && !folded[1] && folded[2] == 0xff && folded[3] == 0xff);
    CHECK(compareBytes(&bytes, &dest, 1) == 2 && compareBytes(&bytes, &dest, 0) == 32);
    upperBytes(&bytes, &bytes);
    CHECK(raw[0] == 'A' && raw[2] == 0xff && raw[3] == 'S' && raw[4] == 'Z');
}

static void xpUnicode(void)
{
    typedef uint16_t (*UPPER)(uint16_t);
    typedef int32_t (*COMPARE)(const STRING_ *, const STRING_ *, uint8_t);
    typedef uint8_t (*MATCH)(const STRING_ *, const STRING_ *, uint8_t);
    typedef int32_t (*UP_STRING)(STRING_ *, const STRING_ *, uint8_t);
    typedef int32_t (*HASH)(const STRING_ *, uint8_t, uint32_t, uint32_t *);
    UPPER upper = (UPPER)WkRtl95UnicodeLookup("RtlUpcaseUnicodeChar", 0);
    COMPARE compare = (COMPARE)WkRtl95UnicodeLookup("RtlCompareUnicodeString", 0);
    MATCH equal = (MATCH)WkRtl95UnicodeLookup("RtlEqualUnicodeString", 0);
    MATCH prefix = (MATCH)WkRtl95UnicodeLookup("RtlPrefixUnicodeString", 1);
    UP_STRING upString = (UP_STRING)WkRtl95UnicodeLookup("RtlUpcaseUnicodeString", 0);
    HASH hash = (HASH)WkRtl95UnicodeLookup("RtlHashUnicodeString", 0);
    u16 small[] = { 0x03b1, 0, 0x0430 };
    u16 caps[] = { 0x0391, 0, 0x0410, 'X' };
    u16 buffer[4] = { 0, 0, 0, '!' };
    STRING_ a = { 6, 6, small }, b = { 8, 8, caps };
    STRING_ empty = { 0, 0, NULL };
    STRING_ target = { 0, 8, buffer };
    uint32_t i, checksum = 2166136261u, h1 = 123, h2 = 321;

    CHECK(upper && compare && equal && prefix && upString && hash);
    CHECK(!WkRtl95UnicodeLookup("RtlPrefixUnicodeString", 0));
    if (!upper || !compare || !equal || !prefix || !upString || !hash) return;
    for (i = 0; i <= 0xffff; ++i) {
        u16 folded = upper((u16)i);
        checksum = (checksum ^ (folded & 0xffu)) * 16777619u;
        checksum = (checksum ^ (folded >> 8)) * 16777619u;
    }
    CHECK(checksum == 0xc91504eau);
    CHECK(compare(&a, &b, 1) == -2 && compare(&b, &a, 1) == 2);
    CHECK(compare(&a, &b, 0) == 0x20 && prefix(&a, &b, 1) && !prefix(&a, &b, 0));
    CHECK(prefix(&empty, &b, 1) && prefix(&empty, &empty, 0));
    b.Length = a.Length;
    CHECK(equal(&a, &b, 1) && !equal(&a, &b, 0));
    CHECK(!hash(&a, 1, 0, &h1) && !hash(&b, 0, 1, &h2) && h1 == h2);
    CHECK(hash(&a, 0, 2, &h1) == (int32_t)0xc000000d && h1 == 0);
    CHECK(!upString(&target, &a, 0) && target.Length == 6 &&
          !memcmp(buffer, caps, 6) && buffer[3] == '!');
    target.MaximumLength = 4;
    CHECK(upString(&target, &a, 0) == (int32_t)0x80000005 && target.Length == 6);
    allocateFails = 0;
    CHECK(!upString(&target, &a, 1) && target.MaximumLength == a.Length &&
          target.Length == a.Length && target.Buffer && !memcmp(target.Buffer, caps, 6));
    free(target.Buffer);
    allocateFails = 1;
    CHECK(upString(&target, &a, 1) == (int32_t)0xc0000017 &&
          target.MaximumLength == a.Length && target.Buffer == NULL);
    allocateFails = 0;
}

/* The validators' page check (WkRtlSetDescriptorPageCheck): the hook is
 * asked for page numbers, every page a read touches, before the read; a
 * descriptor, SID, ACL or ACE whose bytes reach a page the hook refuses is
 * refused without a byte of that page read. Each field is read once. */
static unsigned long deniedPage;
static int denyPage;
static unsigned deniedReads, pagesAsked;
static unsigned long askedPages[64];
static const volatile void *watchedField;
static unsigned fieldReads;
static volatile uint8_t *changedByte;

static int descriptorPageCheck(unsigned long page)
{
    if (pagesAsked < sizeof(askedPages) / sizeof(askedPages[0])) askedPages[pagesAsked] = page;
    ++pagesAsked;
    return !denyPage || page != deniedPage;
}

void WkSdTestRead(const volatile void *field)
{
    if (denyPage && ((uintptr_t)field >> 12) == deniedPage) ++deniedReads;
    /* A second read of the watched field finds it changed, as another
     * processor could change it between two reads. */
    if (field == watchedField && ++fieldReads == 2 && changedByte) *changedByte = 0xff;
}

static void descriptorPageChecks(void)
{
    SD_VALID valid = CALL(SD_VALID, "RtlValidSecurityDescriptor");
    SD_VALID_REL validRel = CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor");
    static uint8_t bytes[4 * 4096];
    uintptr_t boundary = ((uintptr_t)bytes + 4095) & ~(uintptr_t)4095;
    uint8_t *page = (uint8_t *)(boundary + 4096);
    static const uint8_t sid1[12] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
    T_SD absolute;
    T_SDR relative;
    uint8_t *acl = page - 16;             /* the ACE's header on the first page, its SID on the next */
    unsigned i;

    memset(&absolute, 0, sizeof(absolute));
    memset(&relative, 0, sizeof(relative));
    absolute.Revision = relative.Revision = 1;
    absolute.Control = 4;
    absolute.Dacl = acl;
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 0, 20);
    relative.Control = 0x8004;
    relative.Dacl = 4096 - 16;
    memcpy((void *)boundary, &relative, sizeof(relative));

    /* The hook takes page numbers: the absolute header's page, then the
     * ACL's and the ACE's, each the address shifted right by 12. */
    denyPage = 0;
    pagesAsked = 0;
    WkRtlSetDescriptorPageCheck(descriptorPageCheck);
    CHECK(valid(&absolute) == 1);
    CHECK(pagesAsked > 0 && askedPages[0] == (unsigned long)((uintptr_t)&absolute >> 12));
    for (i = 0; i < pagesAsked && i < 64; ++i)
        CHECK(askedPages[i] == (unsigned long)((uintptr_t)&absolute >> 12) ||
              askedPages[i] == (unsigned long)(((uintptr_t)&absolute + sizeof(absolute) - 1) >> 12) ||
              askedPages[i] == (unsigned long)((uintptr_t)acl >> 12) ||
              askedPages[i] == (unsigned long)((uintptr_t)page >> 12));

    deniedPage = (uintptr_t)page >> 12;
    denyPage = 1;
    deniedReads = 0;
    CHECK(valid(&absolute) == 0);
    CHECK(valid((void *)boundary) == 0);
    CHECK(validRel((void *)boundary, 4096 + 12, 4) == 0);
    memset(page, 0, sizeof(T_SD));
    page[0] = 1;
    CHECK(valid(page) == 0);
    absolute.Control = 0;
    absolute.Owner = page;
    CHECK(valid(&absolute) == 0);
    /* A SID whose first bytes are readable and whose identifier authority
     * and sub-authority are not: its header straddles the refused page. */
    memcpy(page - 2, sid1, 2);
    absolute.Owner = page - 2;
    CHECK(valid(&absolute) == 0);
    /* A SID whose header is readable and whose sub-authority is not. */
    memcpy(page - 8, sid1, 8);
    absolute.Owner = page - 8;
    CHECK(valid(&absolute) == 0);
    absolute.Owner = NULL;
    absolute.Dacl = page;
    absolute.Control = 4;
    CHECK(valid(&absolute) == 0);
    memcpy(page - 4, &relative, sizeof(relative));
    CHECK(validRel(page - 4, sizeof(relative), 0) == 0);
    CHECK(deniedReads == 0);

    /* The same descriptors with every page readable. */
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 0, 20);
    absolute.Dacl = acl;
    denyPage = 0;
    CHECK(valid(&absolute) == 1);
    memcpy(page + 64, sid1, 12);
    absolute.Owner = page + 64;
    CHECK(valid(&absolute) == 1);
    absolute.Owner = NULL;
    CHECK(valid((void *)boundary) == 1);
    CHECK(validRel((void *)boundary, 4096 + 12, 4) == 1);
    WkRtlSetDescriptorPageCheck(NULL);
    CHECK(valid(&absolute) == 1);         /* no hook: read as the backend guards it */

#ifdef WK_SD_READ_TEST
    /* The ACL's size is read once: a second read would see it grown past
     * the ACE that ends it, and the ACE count then pass. */
    aclHeader(acl, 2, 28, 1);
    knownAce(acl + 8, 0, 20);
    put16(acl + 4, 2);                    /* two ACEs counted in 28 bytes: refused */
    /* rd16 calls the hook for each byte, starting at the field's offset. */
    watchedField = acl + 2;
    changedByte = acl + 3;
    fieldReads = 0;
    CHECK(valid(&absolute) == 0);
    CHECK(fieldReads == 1);
    watchedField = NULL;
    changedByte = NULL;
#endif
}

static unsigned long clockLow = 0x540be400UL, clockHigh = 2;   /* 10 000 000 000 */
static unsigned long storedSequence;
static int failWrite, writes, samples, haveSequence;
static unsigned long fakeCounter = 0x78901234UL;
static void uuidSample(WK_UUID_ENTROPY *entropy)
{
    ++samples;
    entropy->Low[0] = fakeCounter;
    entropy->High[0] = 6;
    entropy->Low[1] = 37;
    entropy->High[1] = 0;
    entropy->Low[2] = 0x34567890UL;
    entropy->High[2] = 2;
}
static void uuidClock(unsigned long *low, unsigned long *high) { *low = clockLow; *high = clockHigh; }
static int uuidRead(unsigned long *sequence)
{
    if (!haveSequence) return 0;
    *sequence = storedSequence;
    return 1;
}
static int uuidWrite(unsigned long sequence)
{
    if (failWrite) return 0;
    storedSequence = sequence;
    haveSequence = 1;
    ++writes;
    return 1;
}

/* ExUuidCreate's core: version 1 and variant bits, the multicast node bit,
 * RPC_NT_UUID_LOCAL_ONLY; a failed sequence write leaves the output
 * untouched with STATUS_RETRY; a clock that goes back moves the sequence on
 * and keeps the node; a new start increments the saved DWORD with wrap;
 * a busy core answers STATUS_RETRY. */
static void uuidCreate(void)
{
    WK_UUID_STATE boot, nextBoot, otherBoot, wrappedBoot = { 0 };
    uint8_t first[16], second[16], later[16], untouched[16] = { 0 };
    static const uint8_t zero[16];
    unsigned long firstSequence;
    uint64_t stamp;
    memset(&boot, 0, sizeof(boot));
    memset(&nextBoot, 0, sizeof(nextBoot));
    memset(&otherBoot, 0, sizeof(otherBoot));
    failWrite = 1;
    CHECK(WkUuidCreate(&boot, untouched, uuidClock, uuidRead, uuidWrite, uuidSample) == (long)0xc000022dL);
    CHECK(!memcmp(untouched, zero, sizeof(zero)) && writes == 0);
    failWrite = 0;
    CHECK(WkUuidCreate(&boot, first, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(writes == 1 && samples == 2);
    firstSequence = storedSequence;
    CHECK((first[7] >> 4) == 1 && (first[8] >> 6) == 2 && (first[10] & 1));
    CHECK(first[9] == (firstSequence & 0xff) && (first[8] & 0x3f) == ((firstSequence >> 8) & 0x3f));
    /* The timestamp: 10 000 000 000 plus the 1582 to 1601 offset. */
    stamp = (uint64_t)first[0] | (uint64_t)first[1] << 8 | (uint64_t)first[2] << 16 | (uint64_t)first[3] << 24 |
            (uint64_t)first[4] << 32 | (uint64_t)first[5] << 40 | (uint64_t)first[6] << 48 |
            (uint64_t)(first[7] & 0x0f) << 56;
    CHECK(stamp == 10000000000ULL + 5748192000000000ULL);
    CHECK(WkUuidCreate(&boot, second, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(writes == 1 && memcmp(first, second, 16) != 0 && second[0] == (uint8_t)(first[0] + 1));
    --clockLow;
    CHECK(WkUuidCreate(&boot, later, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(writes == 2 && storedSequence == firstSequence + 1);
    CHECK(later[9] == (storedSequence & 0xff));
    CHECK(memcmp(first, later, 16) != 0 && !memcmp(first + 10, later + 10, 6));
    boot.Busy = 1;
    CHECK(WkUuidCreate(&boot, untouched, uuidClock, uuidRead, uuidWrite, uuidSample) == (long)0xc000022dL);
    CHECK(!memcmp(untouched, zero, sizeof(zero)));
    boot.Busy = 0;

    ++clockLow;
    storedSequence = 0x95a83ffeUL;
    CHECK(WkUuidCreate(&nextBoot, second, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(storedSequence == 0x95a83fffUL);
    CHECK(second[8] == 0xbf && second[9] == 0xff);
    ++fakeCounter;
    haveSequence = 0;
    CHECK(WkUuidCreate(&otherBoot, later, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(storedSequence != firstSequence);
    CHECK(memcmp(first + 10, later + 10, 6) != 0 && samples == 4);
    clockLow = clockHigh = 0;
    CHECK(WkUuidCreate(&otherBoot, untouched, uuidClock, uuidRead, uuidWrite, uuidSample) == (long)0xc000022dL);
    CHECK(!memcmp(untouched, zero, sizeof(zero)));
    clockLow = 0x540be400UL; clockHigh = 2;
    storedSequence = 0xffffffffUL;
    CHECK(WkUuidCreate(&wrappedBoot, second, uuidClock, uuidRead, uuidWrite, uuidSample) == 0x40020056L);
    CHECK(storedSequence == 0 && second[8] == 0x80 && second[9] == 0);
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
    groupOneStrings();
    xpUnicode();
    securityDescriptors();
#if defined(WK_SD_GUARD_TEST) && defined(WK_HOST)
    {
        uint32_t descriptor[5] = { 0x80000001, 0, 0, 0, 0 };
        guardCalls = 0;
        CHECK(CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor")(descriptor, sizeof(descriptor), 0) == 1);
        CHECK(guardCalls == 1);
    }
#endif
    validators();
#if defined(WK_SD_GUARD_TEST) && defined(WK_VMM)
    vmmDescriptorGuards();
#endif
    seValidator();
    descriptorCache();
    descriptorPageChecks();
    uuidCreate();
    CHECK(CALL(SD_VALID, "RtlValidSecurityDescriptor")(NULL) == 0);
    CHECK(CALL(SD_VALID_REL, "RtlValidRelativeSecurityDescriptor")(NULL, 20, 0) == 0);
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d portable run-time checks: formats, strings of both widths, conversions, sorting, interlocked lists and sums, "
           "64-bit arithmetic, times and GUIDs, the security descriptor routines, their validators and the descriptor cache.\n", checks);
    return 0;
}
