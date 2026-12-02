/* Exercise the step 8 portable providers through their bound addresses.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wdm_bitmap.h"
#include "wdmrtl.h"

typedef struct { uint16_t Length, MaximumLength; void *Buffer; } COUNTED;
typedef int32_t (WK_CALL *PARSE)(const char *, uint32_t, uint32_t *);
typedef void (WK_CALL *COPY)(COUNTED *, const COUNTED *);
typedef uint64_t (WK_CALL *NEGATE)(uint64_t);
typedef int32_t (WK_CALL *COMPARE)(const COUNTED *, const COUNTED *, uint8_t);
typedef uint8_t (WK_CALL *MATCH)(const COUNTED *, const COUNTED *, uint8_t);
typedef char (WK_CALL *UPPER)(char);
typedef uint16_t (WK_CALL *UPCASE)(uint16_t);
typedef int32_t (WK_CALL *UPCASE_STRING)(COUNTED *, const COUNTED *, uint8_t);
static unsigned allocationBytes, allocations;
static int allocationFails;

void *WkRtlAllocate(unsigned long bytes)
{
    ++allocations;
    allocationBytes = bytes;
    if (allocationFails) return NULL;
    return malloc(bytes ? bytes : 1);
}

void WkRtlPureCall(void) { abort(); }

static void *exact(const char *name)
{
    const WK_RTL_EXPORT *entry;
    for (entry = WkRtlExports; entry->Name; ++entry)
        if (!strcmp(entry->Name, name)) return entry->Address;
    return NULL;
}

static void *approx(const char *name)
{
    void *address = WkRtlXpApproximateLookup(name, 1);
    assert(address && !exact(name) && !WkRtlXpApproximateLookup(name, 0));
    return address;
}

static void testExact(void)
{
    PARSE parse = (PARSE)exact("RtlCharToInteger");
    COPY copy = (COPY)exact("RtlCopyString");
    NEGATE negate = (NEGATE)exact("RtlLargeIntegerNegate");
    uint32_t value = 99;
    unsigned char input[] = { 'a', 0, 0xff }, output[] = { 1, 1, 1 };
    COUNTED source = { 3, 3, input }, target = { 0, 2, output };
    static unsigned char large[65535];
    static unsigned char duplicate[65535];

    assert(parse && copy && negate);
    assert(parse("2", 3, &value) == (int32_t)0xc000000d && value == 99);
    assert(parse("", 0, &value) == 0 && value == 0);
    assert(parse(" -0x100000001", 0, &value) == 0 && value == UINT32_MAX);
    assert(parse("\t+0o24", 0, &value) == 0 && value == 20);
    assert(parse("0b101x1", 0, &value) == 0 && value == 5);
    assert(parse("0XAB", 0, &value) == 0 && value == 0);
    assert(parse("11", 2, &value) == 0 && value == 3);
    assert(parse("78", 8, &value) == 0 && value == 7);
    assert(parse("19", 10, &value) == 0 && value == 19);
    assert(parse("fF", 16, &value) == 0 && value == 255);
    assert(parse("4294967296", 10, &value) == 0 && value == 0);
    copy(&target, &source);
    assert(target.Length == 2 && target.MaximumLength == 2 && target.Buffer == output);
    assert(output[0] == 'a' && output[1] == 0 && output[2] == 1);
    copy(&target, NULL);
    assert(!target.Length && output[0] == 'a');
    source.Length = source.MaximumLength = target.MaximumLength = sizeof(large);
    source.Buffer = large;
    target.Buffer = duplicate;
    large[sizeof(large) - 1] = 0xfd;
    copy(&target, &source);
    assert(target.Length == sizeof(large) && duplicate[sizeof(large) - 1] == 0xfd);
    assert(negate(0x100000001ULL) == 0xfffffffeffffffffULL);
    assert(negate(0x100000000ULL) == 0xffffffff00000000ULL);
    assert(negate(0x8000000000000000ULL) == 0x8000000000000000ULL && negate(0) == 0);
}

static void testCase(void)
{
    COMPARE compare = (COMPARE)approx("RtlCompareString");
    MATCH equal = (MATCH)approx("RtlEqualString");
    COPY upperString = (COPY)approx("RtlUpperString");
    UPPER upper = (UPPER)approx("RtlUpperChar");
    MATCH prefix = (MATCH)approx("RtlPrefixUnicodeString");
    UPCASE upcase = (UPCASE)approx("RtlUpcaseUnicodeChar");
    UPCASE_STRING upcaseString = (UPCASE_STRING)approx("RtlUpcaseUnicodeString");
    unsigned char a[] = { 'a', 0, 'b', 0xe9 }, b[] = { 'A', 0, 'Z', 0xc9 };
    unsigned char bytes[] = { '?', '?', '?', '?', '?' };
    uint16_t x[] = { 0xe9, 0, 'z' }, y[] = { 0xc9, 0, 'Z' };
    uint16_t dest[] = { 1, 2, 3 };
    COUNTED sa = { 4, 4, a }, sb = { 4, 4, b }, target = { 1, 3, bytes };
    COUNTED ua = { 4, 6, x }, ub = { 6, 6, y }, ut = { 1, 3, dest };
    COUNTED highA = { 1, 1, a + 3 }, highB = { 1, 1, b + 3 };
    COUNTED empty = { 0, 0, NULL };
    static uint16_t wide[32767];
    COUNTED maximum = { sizeof(wide), sizeof(wide), wide };

    assert(compare(&sa, &sb, 1) < 0 && compare(&sa, &sb, 0) > 0);
    assert(!equal(&sa, &sb, 1));
    sa.Length = sb.Length = 2;
    assert(equal(&sa, &sb, 1) && !equal(&sa, &sb, 0));
    sa.Length = 0;
    assert(!equal(&sa, &sb, 1) && compare(&sa, &sb, 1) < 0);
    assert(equal(&empty, &empty, 1) && compare(&empty, &empty, 1) == 0);
    assert(!equal(&highA, &highB, 1) && compare(&highA, &highB, 1) > 0);
    assert(upper('z') == 'Z' && upper('0') == '0' && (unsigned char)upper((char)0xe9) == 0xe9);
    sa.Length = 4;
    upperString(&target, &sa);
    assert(target.Length == 3 && target.MaximumLength == 3 && bytes[0] == 'A' &&
           bytes[1] == 0 && bytes[2] == 'B' && bytes[3] == '?');
    target.MaximumLength = sizeof(bytes);
    upperString(&target, &sa);
    assert(target.Length == 4 && bytes[3] == 0xe9 && bytes[4] == '?');

    assert(prefix(&ua, &ub, 1) && !prefix(&ub, &ua, 1) && !prefix(&ua, &ub, 0));
    ua.Length = 1;
    assert(prefix(&ua, &ub, 0));
    ua.Length = 0;
    assert(prefix(&ua, &ub, 0));
    ua.Length = 5;
    assert(upcase(0xe9) == 0xc9 && upcase(0xff) == 0x178 &&
           upcase(0xf7) == 0xf7 && upcase(0x03b1) == 0x03b1);
    assert(upcaseString(&ut, &ua, 0) == (int32_t)0x80000005 &&
           ut.Length == 1 && ut.Buffer == dest && dest[0] == 1);
    ut.MaximumLength = sizeof(dest);
    assert(upcaseString(&ut, &ua, 0) == 0 && ut.Length == 5 &&
           dest[0] == 0xc9 && dest[1] == 0 && dest[2] == 3 && !allocations);
    ua.Length = 6;
    assert(upcaseString(&ut, &ua, 1) == 0 && ut.Length == 6 &&
           ut.Buffer != dest && ut.Buffer != x && allocationBytes == 6);
    assert(((uint16_t *)ut.Buffer)[2] == 'Z' && x[2] == 'z');
    free(ut.Buffer);
    wide[32766] = 'z';
    assert(upcaseString(&ut, &maximum, 1) == 0 && allocationBytes == sizeof(wide));
    assert(ut.Length == sizeof(wide) && ut.MaximumLength == sizeof(wide) &&
           ((uint16_t *)ut.Buffer)[32766] == 'Z');
    assert(prefix(&maximum, &ut, 1) && !prefix(&maximum, &ut, 0));
    free(ut.Buffer);
    allocationFails = 1;
    assert(upcaseString(&ut, &ua, 1) == (int32_t)0xc0000017 && !ut.Buffer);

    allocations = 0;
    assert(!exact("RtlLargeIntegerDivide"));
    assert(!WkRtlXpApproximateLookup("RtlLargeIntegerDivide", 0));
    assert(!WkRtlXpApproximateLookup("RtlLargeIntegerDivide", 1));
    assert(!allocations && x[2] == 'z' && dest[2] == 3);
}

static void testBitmap(void)
{
    ULONG bits[] = { 0x7fffffff, 0xfffffffe }, start = 0;
    RTL_BITMAP map = { 33, bits };

    assert(RtlFindNextForwardRunClear(&map, 0, &start) == 2 && start == 31);
    assert(RtlFindNextForwardRunClear(&map, 32, &start) == 1 && start == 32);
    assert(RtlFindNextForwardRunClear(&map, 33, &start) == 0);
    assert(bits[0] == 0x7fffffff && bits[1] == 0xfffffffe);
    map.SizeOfBitMap = 0;
    map.Buffer = NULL;
    assert(RtlFindNextForwardRunClear(&map, 0, &start) == 0);
}

int main(void)
{
    testExact();
    testCase();
    testBitmap();
    puts("wdxp_step8: counted strings, unsigned conversion, two-word negate, bitmap, option and refusal passed");
    return 0;
}
