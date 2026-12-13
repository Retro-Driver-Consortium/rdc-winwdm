/* Host test of the Windows 7 kernel names of design record 0086, amendment 8:
 * the secure run-time routines (kernel/wdmcrts.h) and the performance counter
 * library (kernel/wdmpcw.h). The run-time rows follow the C run time's
 * algorithms for these routines (tcscpy_s.inl, tcscat_s.inl, tcsncpy_s.inl,
 * memcpy_s.c, vsprintf.c) as the Windows C run-time reference documents them;
 * the Pcw rows follow the documented results of PcwRegister and
 * PcwCreateInstance and the Intel 8260's call sequence.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int live, failNext, lockDepth, maxDepth;
static void *testAlloc(unsigned long bytes)
{
    void *block;
    if (failNext) { --failNext; return NULL; }
    block = malloc(bytes);
    if (block) ++live;
    return block;
}
static void testFree(void *block) { if (block) --live; free(block); }
static int testLock(void) { if (++lockDepth > maxDepth) maxDepth = lockDepth; return 7; }
static void testUnlock(int token) { if (token == 7) --lockDepth; else lockDepth = 100; }

#define WK_PCW_ALLOC(bytes) testAlloc(bytes)
#define WK_PCW_FREE(block) testFree(block)
#define WK_PCW_LOCK_T int
#define WK_PCW_LOCK() testLock()
#define WK_PCW_UNLOCK(token) testUnlock(token)
#include "../kernel/wdmcrts.h"
#include "../kernel/wdmpcw.h"

/* WDK 7.1 wdm.h: PCW_COUNTER_DESCRIPTOR is four USHORTs. */
typedef char PcwCounterLayout[(sizeof(WK_PCW_COUNTER) == 8 &&
    offsetof(WK_PCW_COUNTER, Offset) == 4 && offsetof(WK_PCW_COUNTER, Size) == 6) ? 1 : -1];

static unsigned checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define FILL(b) memset((b), 0x5a, sizeof(b))

static void testMemcpyS(void)
{
    unsigned char d[8];
    FILL(d);
    CHECK(wkCrtMemcpyS(NULL, 0, NULL, 0) == 0);
    CHECK(wkCrtMemcpyS(d, sizeof(d), NULL, 0) == 0 && d[0] == 0x5a);
    CHECK(wkCrtMemcpyS(NULL, 8, "abc", 3) == WK_CRT_EINVAL);
    CHECK(wkCrtMemcpyS(d, 8, NULL, 3) == WK_CRT_EINVAL && !d[0] && !d[7]);
    FILL(d);
    CHECK(wkCrtMemcpyS(d, 4, "abcdef", 6) == WK_CRT_ERANGE && !d[0] && !d[3] && d[4] == 0x5a);
    FILL(d);
    CHECK(wkCrtMemcpyS(d, 4, "abcdef", 4) == 0 && !memcmp(d, "abcd", 4) && d[4] == 0x5a);
}

static void testStrcpyS(void)
{
    char d[8];
    FILL(d);
    CHECK(wkCrtStrcpyS(NULL, 8, "a") == WK_CRT_EINVAL);
    CHECK(wkCrtStrcpyS(d, 0, "a") == WK_CRT_EINVAL && d[0] == 0x5a);
    CHECK(wkCrtStrcpyS(d, 8, NULL) == WK_CRT_EINVAL && !d[0]);
    CHECK(wkCrtStrcpyS(d, 4, "abc") == 0 && !strcmp(d, "abc"));
    FILL(d);
    /* The run time copies until the room is used, then clears the first byte. */
    CHECK(wkCrtStrcpyS(d, 4, "abcd") == WK_CRT_ERANGE && !d[0] && !memcmp(d + 1, "bcd", 3) && d[4] == 0x5a);
    CHECK(wkCrtStrcpyS(d, 1, "") == 0 && !d[0]);
}

static void testStrcatS(void)
{
    char d[8];
    CHECK(wkCrtStrcatS(NULL, 8, "a") == WK_CRT_EINVAL);
    strcpy(d, "ab");
    CHECK(wkCrtStrcatS(d, 0, "a") == WK_CRT_EINVAL && d[0] == 'a');
    CHECK(wkCrtStrcatS(d, 8, NULL) == WK_CRT_EINVAL && !d[0]);
    strcpy(d, "ab");
    CHECK(wkCrtStrcatS(d, 5, "cd") == 0 && !strcmp(d, "abcd"));
    strcpy(d, "ab");
    CHECK(wkCrtStrcatS(d, 4, "cd") == WK_CRT_ERANGE && !d[0]);
    memcpy(d, "abcd", 4);
    CHECK(wkCrtStrcatS(d, 4, "") == WK_CRT_EINVAL && !d[0]);
    strcpy(d, "ab");
    CHECK(wkCrtStrcatS(d, 3, "") == 0 && !strcmp(d, "ab"));
}

static void testStrncpyS(void)
{
    char d[8];
    CHECK(wkCrtStrncpyS(NULL, 0, "x", 0) == 0);
    CHECK(wkCrtStrncpyS(NULL, 0, NULL, 0) == 0);
    CHECK(wkCrtStrncpyS(NULL, 0, "x", WK_CRT_TRUNCATE) == WK_CRT_EINVAL);
    CHECK(wkCrtStrncpyS(NULL, 5, "x", 1) == WK_CRT_EINVAL);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 0, "x", 1) == WK_CRT_EINVAL && d[0] == 0x5a);
    CHECK(wkCrtStrncpyS(d, 5, "abc", 0) == 0 && !d[0] && d[1] == 0x5a);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, NULL, 0) == 0 && !d[0]);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, NULL, 1) == WK_CRT_EINVAL && !d[0]);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, "abc", 2) == 0 && !strcmp(d, "ab") && d[3] == 0x5a);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 4, "abcdef", 3) == 0 && !strcmp(d, "abc"));
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, "abcd", 5) == 0 && !strcmp(d, "abcd"));
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, "abcdefg", 5) == WK_CRT_ERANGE && !d[0]);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 3, "abc", 3) == WK_CRT_ERANGE && !d[0]);
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, "abcde", WK_CRT_TRUNCATE) == WK_CRT_STRUNCATE && !strcmp(d, "abcd"));
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 5, "abcd", WK_CRT_TRUNCATE) == 0 && !strcmp(d, "abcd"));
    FILL(d);
    CHECK(wkCrtStrncpyS(d, 1, "a", WK_CRT_TRUNCATE) == WK_CRT_STRUNCATE && !d[0]);
}

static void testStrnlen(void)
{
    CHECK(wkCrtStrnlen("abc", 10) == 3);
    CHECK(wkCrtStrnlen("abc", 2) == 2);
    CHECK(wkCrtStrnlen("abc", 0) == 0);
    CHECK(wkCrtStrnlen(NULL, 0) == 0);    /* not read when the bound is zero */
    CHECK(wkCrtStrnlen("", 5) == 0);
}

static int print(char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = wkCrtVsprintfS(buffer, size, format, args);
    va_end(args);
    return result;
}

static void testSprintfS(void)
{
    char d[40];
    int n = 42;
    FILL(d);
    CHECK(print(d, sizeof(d), NULL) == -1 && d[0] == 0x5a);
    CHECK(print(NULL, 8, "x") == -1);
    CHECK(print(d, 0, "x") == -1 && d[0] == 0x5a);
    CHECK(print(d, 4, "abc") == 3 && !strcmp(d, "abc"));
    FILL(d);
    CHECK(print(d, 3, "abc") == -1 && !d[0]);
    FILL(d);
    CHECK(print(d, 4, "%d", 12345) == -1 && !d[0]);
    CHECK(print(d, sizeof(d), "%d|%5s|%-3x|%04X", -12, "ab", 10, 255) == 18 &&
          !strcmp(d, "-12|   ab|a  |00FF"));
    CHECK(print(d, sizeof(d), "%c%%n", 'q', &n) == 3 && !strcmp(d, "q%n") && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "ab%n", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%-08.3ln", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%I64n", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%I32n", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%hhn", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%hn", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%wn", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%*n", 5, &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%.*n", 3, &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%5.3n", &n) == -1 && !d[0] && n == 42);
    FILL(d);
    CHECK(print(d, sizeof(d), "%c%%%n", 'q', &n) == -1 && !d[0] && n == 42);
    CHECK(print(d, sizeof(d), "%I64u", (WK_U64)-1) == 20 && !strcmp(d, "18446744073709551615"));
    CHECK(print(d, sizeof(d), "%I64x", WK_U64C(0x123456789abcdef0)) == 16 && !strcmp(d, "123456789abcdef0"));
    CHECK(print(d, sizeof(d), "%I64o", WK_U64C(01777777777777777777777)) == 22 &&
          !strcmp(d, "1777777777777777777777"));
    CHECK(print(d, sizeof(d), "%I64d", (WK_S64)WK_U64C(0x8000000000000000)) == 20 &&
          !strcmp(d, "-9223372036854775808"));
    CHECK(print(d, sizeof(d), "%lld|%s", (WK_S64)-5, "x") == 4 && !strcmp(d, "-5|x"));
    CHECK(print(d, sizeof(d), "%llx", WK_U64C(0x123456789abcdef0)) == 16 && !strcmp(d, "123456789abcdef0"));
    CHECK(print(d, sizeof(d), "%llu", (WK_U64)-1) == 20 && !strcmp(d, "18446744073709551615"));
    CHECK(print(d, sizeof(d), "%lld|%d", WK_S64C(4294967298), -7) == 13 && !strcmp(d, "4294967298|-7"));
    CHECK(print(d, sizeof(d), "%llo", (WK_U64)-1) == 22 && !strcmp(d, "1777777777777777777777"));
    CHECK(print(d, sizeof(d), "%llX", WK_U64C(0x123456789abcdef0)) == 16 && !strcmp(d, "123456789ABCDEF0"));
    CHECK(print(d, sizeof(d), "%s", (char *)NULL) == 6 && !strcmp(d, "(null)"));
    CHECK(print(d, sizeof(d), "%u", 4000000000u) == 10 && !strcmp(d, "4000000000"));
}

static void testDivision(void)
{
    WK_U64 values[] = { 0, 1, 7, 9, 10, 15, 16, 0xffffu, 0x10000u, 0xffffffffu, WK_U64C(0x100000000),
                        WK_U64C(0xffffffffffff), WK_U64C(0x1000000000000), WK_U64C(0xffffffffffff0000),
                        WK_U64C(0xfffffffffffffff0), WK_U64C(0xffffffffffffffff), WK_U64C(1234567890123456789) };
    unsigned bases[] = { 8, 10, 16 };
    unsigned i, j;
    for (i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
        for (j = 0; j < 3; ++j) {
            WK_U64 r = 99, q = wkCrtDivRem(values[i], bases[j], &r);
            CHECK(q == values[i] / bases[j] && r == values[i] % bases[j]);
        }
}

static const unsigned short setName[] = { 'S', 'e', 't', 0 };
static const unsigned short wifiName[] = { 'W', 'i', 'F', 'i', 0 };

static void testPcwRegister(void)
{
    WK_PCW_STRING name = { 6, 8, (void *)setName }, empty = { 0, 2, (void *)setName }, odd = { 5, 8, (void *)setName };
    WK_PCW_COUNTER counters[2] = { { 0, 0, 0x100, 4 }, { 1, 0, 0x104, 4 } };
    WK_PCW_INFO info = { WK_PCW_VERSION_1, &name, 2, counters, NULL, NULL };
    void *r = (void *)1, *instance = NULL;

    CHECK(wkPcwRegister(NULL, &info) == WK_PCW_INVALID_PARAMETER_1);
    CHECK(wkPcwRegister(&r, NULL) == WK_PCW_INVALID_PARAMETER_2 && r == (void *)1);
    info.Version = 0x200;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2);
    info.Version = WK_PCW_VERSION_1;
    info.Name = NULL;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2);
    info.Name = &empty;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2);
    info.Name = &odd;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2);
    info.Name = &name;
    name.Buffer = NULL;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2 && r == (void *)1 && !live);
    name.Buffer = (void *)setName;
    info.Counters = NULL;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_INVALID_PARAMETER_2);
    info.Counters = counters;
    failNext = 1;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_NO_MEMORY && r == (void *)1 && !live);
    CHECK(r == (void *)1 && !live);
    /* No counters: a registration with no data block. */
    info.CounterCount = 0;
    info.Counters = NULL;
    CHECK(wkPcwRegister(&r, &info) == WK_PCW_SUCCESS && r && live == 1);
    CHECK(wkPcwCreateInstance(&instance, r, NULL, 1, NULL) == WK_PCW_INVALID_PARAMETER_3 && instance == NULL && live == 1);
    CHECK(wkPcwCreateInstance(&instance, r, &name, 1, NULL) == WK_PCW_INVALID_PARAMETER_5 && instance == NULL && live == 1);
    CHECK(wkPcwCreateInstance(&instance, r, &name, 0, NULL) == WK_PCW_SUCCESS && instance && live == 2);
    wkPcwUnregister(r);
    CHECK(!live && !wkPcwRegistrations);
}

/* The Intel 8260's sequence (NETwsn04.sys 19.10.19.2): register two counters
 * in one block, create an instance over the adapter, close it, unregister. */
static void testPcwInstances(void)
{
    WK_PCW_STRING name = { 6, 8, (void *)setName }, instanceName = { 8, 10, (void *)wifiName };
    WK_PCW_COUNTER counters[3] = { { 0, 0, 0x100, 4 }, { 1, 0, 0x104, 4 }, { 2, 2, 8, 8 } };
    WK_PCW_INFO info = { WK_PCW_VERSION_1, &name, 2, counters, NULL, NULL };
    unsigned char adapter[0x2238], other[16];
    WK_PCW_DATA data[3] = { { adapter, sizeof(adapter) }, { other, 0 }, { other, 16 } };
    void *r = NULL, *r2 = NULL, *a = NULL, *b = NULL, *c = NULL;

    CHECK(wkPcwRegister(&r, &info) == WK_PCW_SUCCESS && r);
    /* The input is captured: a later change of the caller's array is not seen. */
    counters[0].Offset = 0x3000;
    CHECK(wkPcwCreateInstance(&a, r, &instanceName, 1, data) == WK_PCW_SUCCESS && a && live == 2);
    counters[0].Offset = 0x100;
    CHECK(wkPcwCreateInstance(NULL, r, &instanceName, 1, data) == WK_PCW_INVALID_PARAMETER_1);
    CHECK(wkPcwCreateInstance(&c, (void *)adapter, &instanceName, 1, data) == WK_PCW_INVALID_PARAMETER_2 && c == NULL && live == 2);
    CHECK(wkPcwCreateInstance(&c, NULL, &instanceName, 1, data) == WK_PCW_INVALID_PARAMETER_2 && c == NULL && live == 2);
    CHECK(wkPcwCreateInstance(&c, r, NULL, 1, data) == WK_PCW_INVALID_PARAMETER_3 && c == NULL && live == 2);
    CHECK(wkPcwCreateInstance(&c, r, &instanceName, 0, data) == WK_PCW_INVALID_PARAMETER_4);
    CHECK(wkPcwCreateInstance(&c, r, &instanceName, 1, NULL) == WK_PCW_INVALID_PARAMETER_5 && c == NULL && live == 2);
    data[0].Size = 0x107;
    CHECK(wkPcwCreateInstance(&c, r, &instanceName, 1, data) == WK_PCW_INVALID_BUFFER_SIZE);
    data[0].Size = 0x108;    /* exactly the last counter's end */
    c = (void *)1;
    failNext = 1;
    CHECK(wkPcwCreateInstance(&c, r, &instanceName, 1, data) == WK_PCW_NO_MEMORY && c == (void *)1);
    CHECK(wkPcwCreateInstance(&b, r, &instanceName, 2, data) == WK_PCW_SUCCESS && b && live == 3);
    CHECK(c == (void *)1);
    wkPcwCloseInstance(a);
    CHECK(live == 2);
    wkPcwCloseInstance(a);          /* no longer held: ignored */
    wkPcwCloseInstance(NULL);
    wkPcwCloseInstance(adapter);
    CHECK(live == 2);
    /* Three counters over blocks 0 and 2: Count must reach the third block. */
    info.CounterCount = 3;
    CHECK(wkPcwRegister(&r2, &info) == WK_PCW_SUCCESS && live == 3);
    CHECK(wkPcwCreateInstance(&c, r2, &instanceName, 2, data) == WK_PCW_INVALID_PARAMETER_4);
    data[2].Size = 15;
    CHECK(wkPcwCreateInstance(&c, r2, &instanceName, 3, data) == WK_PCW_INVALID_BUFFER_SIZE);
    data[2].Size = 16;
    CHECK(wkPcwCreateInstance(&c, r2, &instanceName, 3, data) == WK_PCW_SUCCESS && live == 4);
    /* Unregistering closes the remaining instances. */
    wkPcwUnregister(r);
    CHECK(live == 2);
    b = NULL;
    CHECK(wkPcwCreateInstance(&b, r, &instanceName, 1, data) == WK_PCW_INVALID_PARAMETER_2 && b == NULL && live == 2);
    wkPcwUnregister(r);             /* no longer held: ignored */
    wkPcwUnregister(NULL);
    CHECK(live == 2);
    wkPcwCloseInstance(c);
    wkPcwUnregister(r2);
    CHECK(!live && !wkPcwRegistrations);
    CHECK(!lockDepth && maxDepth == 1);
}

static void testPcwTwoBlocks(void)
{
    WK_PCW_STRING name = { 6, 8, (void *)setName };
    WK_PCW_COUNTER counters[2] = { { 0, 0, 4, 4 }, { 1, 1, 8, 8 } };
    WK_PCW_INFO info = { WK_PCW_VERSION_1, &name, 2, counters, NULL, NULL };
    unsigned char first[8], second[16];
    WK_PCW_DATA data[2] = { { first, 7 }, { second, 16 } };
    void *r = NULL, *instance = NULL;

    CHECK(wkPcwRegister(&r, &info) == WK_PCW_SUCCESS && r && live == 1);
    CHECK(wkPcwCreateInstance(&instance, r, &name, 2, data) == WK_PCW_INVALID_BUFFER_SIZE &&
        instance == NULL && live == 1);
    data[0].Size = 8;
    data[1].Size = 15;
    CHECK(wkPcwCreateInstance(&instance, r, &name, 2, data) == WK_PCW_INVALID_BUFFER_SIZE &&
        instance == NULL && live == 1);
    data[1].Size = 16;
    CHECK(wkPcwCreateInstance(&instance, r, &name, 2, data) == WK_PCW_SUCCESS && instance && live == 2);
    wkPcwCloseInstance(instance);
    CHECK(live == 1);
    wkPcwUnregister(r);
    CHECK(!live && !wkPcwRegistrations);
}

int main(void)
{
    testMemcpyS();
    testStrcpyS();
    testStrcatS();
    testStrncpyS();
    testStrnlen();
    testSprintfS();
    testDivision();
    testPcwRegister();
    testPcwInstances();
    testPcwTwoBlocks();
    printf("wdmcrts_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
