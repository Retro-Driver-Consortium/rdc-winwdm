/* The 64-bit helpers of host/hmath.asm against fixed vectors (design record
 * 0028, section 8). The vectors were computed apart from the helpers, by the
 * Linux build host's compiler, and are written below as constants. Built two
 * ways:
 * - by MSVC 6.0 on the Windows build host (installer/build_msvc.py, group
 *   selftest), linked with hmath.asm's object and host/hmathc.c: each helper
 *   under its whAll name and under the name MSVC's compiler calls (the two
 *   being one address), its registers checked by its own contract, and the
 *   compiler's own calls of those names checked against the same vectors;
 * - by the host compiler in make check: the vectors against the host's own
 *   64-bit arithmetic, and host/hmathc.c's routines against the vectors.
 * Division by zero and the signed quotient of the smallest value by -1 have
 * no C value and are not among the vectors. A shift of 64 or more gives what
 * hmath.S gives: zero, or the sign in every bit for the arithmetic shift.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include "../kernel/wkcc.h"

typedef struct { WK_U64 a, b, product; } MUL_V;
typedef struct { WK_U64 a, b, quotient, remainder; } DIV_V;
typedef struct { WK_U64 v; int count; WK_U64 shl, shr, ushr; } SHIFT_V;

static const MUL_V mulV[] = {
    {WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x00000000ffffffff), WK_U64C(0x00000000ffffffff), WK_U64C(0xfffffffe00000001)},
    {WK_U64C(0x0000000100000000), WK_U64C(0x0000000100000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x123456789abcdef0), WK_U64C(0xfedcba9876543210), WK_U64C(0x236d88fe5618cf00)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000002), WK_U64C(0xfffffffffffffffe)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000002), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xfffffffffffffffd), WK_U64C(0x0000000000000007), WK_U64C(0xffffffffffffffeb)},
    {WK_U64C(0xfffffffffffffffd), WK_U64C(0xfffffffffffffff9), WK_U64C(0x0000000000000015)},
    {WK_U64C(0x00000001ffffffff), WK_U64C(0x0000000100000001), WK_U64C(0x00000000ffffffff)},
    {WK_U64C(0x7fffffffffffffff), WK_U64C(0x0000000000000003), WK_U64C(0x7ffffffffffffffd)},
    {WK_U64C(0x0000000000000005), WK_U64C(0x0000000200000000), WK_U64C(0x0000000a00000000)},
    {WK_U64C(0x0000000300000000), WK_U64C(0x0000000000000005), WK_U64C(0x0000000f00000000)},
};
static const DIV_V udivV[] = {
    {WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x00000000ffffffff), WK_U64C(0x0000000100000001), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000100000000), WK_U64C(0x00000000ffffffff), WK_U64C(0x00000000ffffffff)},
    {WK_U64C(0x123456789abcdef0), WK_U64C(0x0000000000012345), WK_U64C(0x0000100005b00205), WK_U64C(0x000000000000a497)},
    {WK_U64C(0x123456789abcdef0), WK_U64C(0x0000000123456789), WK_U64C(0x0000000010000000), WK_U64C(0x000000000abcdef0)},
    {WK_U64C(0xfedcba9876543210), WK_U64C(0x8000000000000001), WK_U64C(0x0000000000000001), WK_U64C(0x7edcba987654320f)},
    {WK_U64C(0x0000000000000005), WK_U64C(0x0000000000000007), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000005)},
    {WK_U64C(0x00000000ffffffff), WK_U64C(0x0000000000000010), WK_U64C(0x000000000fffffff), WK_U64C(0x000000000000000f)},
    {WK_U64C(0x0000000100000000), WK_U64C(0x00000000ffffffff), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x7fffffffffffffff), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000003), WK_U64C(0x2aaaaaaaaaaaaaaa), WK_U64C(0x0000000000000002)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0xfffffffffffffffe), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x00000000fffffffe), WK_U64C(0x00000000ffffffff), WK_U64C(0x0000000000000000), WK_U64C(0x00000000fffffffe)},
};
static const DIV_V sdivV[] = {
    {WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000007), WK_U64C(0x0000000000000002), WK_U64C(0x0000000000000003), WK_U64C(0x0000000000000001)},
    {WK_U64C(0xfffffffffffffff9), WK_U64C(0x0000000000000002), WK_U64C(0xfffffffffffffffd), WK_U64C(0xffffffffffffffff)},
    {WK_U64C(0x0000000000000007), WK_U64C(0xfffffffffffffffe), WK_U64C(0xfffffffffffffffd), WK_U64C(0x0000000000000001)},
    {WK_U64C(0xfffffffffffffff9), WK_U64C(0xfffffffffffffffe), WK_U64C(0x0000000000000003), WK_U64C(0xffffffffffffffff)},
    {WK_U64C(0x7fffffffffffffff), WK_U64C(0x0000000000000001), WK_U64C(0x7fffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000001), WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000002), WK_U64C(0xc000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8000000000000000), WK_U64C(0x7fffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff)},
    {WK_U64C(0x7fffffffffffffff), WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x7fffffffffffffff)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff)},
    {WK_U64C(0x123456789abcdef0), WK_U64C(0xfffffffedcba9877), WK_U64C(0xfffffffff0000000), WK_U64C(0x000000000abcdef0)},
    {WK_U64C(0xedcba98765432110), WK_U64C(0x0000000000012345), WK_U64C(0xffffeffffa4ffdfb), WK_U64C(0xffffffffffff5b69)},
    {WK_U64C(0x8000000000000000), WK_U64C(0xffffffff00000000), WK_U64C(0x0000000080000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x7fffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0x8000000000000001), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffff00000000), WK_U64C(0x0000000100000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
};
static const SHIFT_V shiftV[] = {
    {WK_U64C(0x8123456789abcdef), 0, WK_U64C(0x8123456789abcdef), WK_U64C(0x8123456789abcdef), WK_U64C(0x8123456789abcdef)},
    {WK_U64C(0x8123456789abcdef), 1, WK_U64C(0x02468acf13579bde), WK_U64C(0xc091a2b3c4d5e6f7), WK_U64C(0x4091a2b3c4d5e6f7)},
    {WK_U64C(0x8123456789abcdef), 4, WK_U64C(0x123456789abcdef0), WK_U64C(0xf8123456789abcde), WK_U64C(0x08123456789abcde)},
    {WK_U64C(0x8123456789abcdef), 31, WK_U64C(0xc4d5e6f780000000), WK_U64C(0xffffffff02468acf), WK_U64C(0x0000000102468acf)},
    {WK_U64C(0x8123456789abcdef), 32, WK_U64C(0x89abcdef00000000), WK_U64C(0xffffffff81234567), WK_U64C(0x0000000081234567)},
    {WK_U64C(0x8123456789abcdef), 33, WK_U64C(0x13579bde00000000), WK_U64C(0xffffffffc091a2b3), WK_U64C(0x000000004091a2b3)},
    {WK_U64C(0x8123456789abcdef), 63, WK_U64C(0x8000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x8123456789abcdef), 64, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8123456789abcdef), 65, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8123456789abcdef), 200, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x8123456789abcdef), 255, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0123456789abcdef), 0, WK_U64C(0x0123456789abcdef), WK_U64C(0x0123456789abcdef), WK_U64C(0x0123456789abcdef)},
    {WK_U64C(0x0123456789abcdef), 1, WK_U64C(0x02468acf13579bde), WK_U64C(0x0091a2b3c4d5e6f7), WK_U64C(0x0091a2b3c4d5e6f7)},
    {WK_U64C(0x0123456789abcdef), 4, WK_U64C(0x123456789abcdef0), WK_U64C(0x00123456789abcde), WK_U64C(0x00123456789abcde)},
    {WK_U64C(0x0123456789abcdef), 31, WK_U64C(0xc4d5e6f780000000), WK_U64C(0x0000000002468acf), WK_U64C(0x0000000002468acf)},
    {WK_U64C(0x0123456789abcdef), 32, WK_U64C(0x89abcdef00000000), WK_U64C(0x0000000001234567), WK_U64C(0x0000000001234567)},
    {WK_U64C(0x0123456789abcdef), 33, WK_U64C(0x13579bde00000000), WK_U64C(0x000000000091a2b3), WK_U64C(0x000000000091a2b3)},
    {WK_U64C(0x0123456789abcdef), 63, WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0123456789abcdef), 64, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0123456789abcdef), 65, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0123456789abcdef), 200, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0123456789abcdef), 255, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 0, WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001), WK_U64C(0x0000000000000001)},
    {WK_U64C(0x0000000000000001), 1, WK_U64C(0x0000000000000002), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 4, WK_U64C(0x0000000000000010), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 31, WK_U64C(0x0000000080000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 32, WK_U64C(0x0000000100000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 33, WK_U64C(0x0000000200000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 63, WK_U64C(0x8000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 64, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 65, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 200, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000001), 255, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), 0, WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff), WK_U64C(0xffffffffffffffff)},
    {WK_U64C(0xffffffffffffffff), 1, WK_U64C(0xfffffffffffffffe), WK_U64C(0xffffffffffffffff), WK_U64C(0x7fffffffffffffff)},
    {WK_U64C(0xffffffffffffffff), 4, WK_U64C(0xfffffffffffffff0), WK_U64C(0xffffffffffffffff), WK_U64C(0x0fffffffffffffff)},
    {WK_U64C(0xffffffffffffffff), 31, WK_U64C(0xffffffff80000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x00000001ffffffff)},
    {WK_U64C(0xffffffffffffffff), 32, WK_U64C(0xffffffff00000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x00000000ffffffff)},
    {WK_U64C(0xffffffffffffffff), 33, WK_U64C(0xfffffffe00000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x000000007fffffff)},
    {WK_U64C(0xffffffffffffffff), 63, WK_U64C(0x8000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000001)},
    {WK_U64C(0xffffffffffffffff), 64, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), 65, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), 200, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0xffffffffffffffff), 255, WK_U64C(0x0000000000000000), WK_U64C(0xffffffffffffffff), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 0, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 1, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 4, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 31, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 32, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 33, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 63, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 64, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 65, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 200, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
    {WK_U64C(0x0000000000000000), 255, WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000), WK_U64C(0x0000000000000000)},
};

#define COUNT(x) (sizeof(x) / sizeof((x)[0]))

static int failures, checks;

static void check(int ok, const char *what, unsigned index)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL: %s, vector %u\n", what, index);
    }
}

WK_U64 WK_CDECL WhUnsignedDiv(WK_U64 n, WK_U64 d);
WK_U64 WK_CDECL WhUnsignedRem(WK_U64 n, WK_U64 d);
WK_U64 WK_CDECL WhUnsignedDivRem(WK_U64 n, WK_U64 d, WK_U64 *rem);
WK_S64 WK_CDECL WhSignedDiv(WK_S64 n, WK_S64 d);
WK_S64 WK_CDECL WhSignedRem(WK_S64 n, WK_S64 d);
WK_S64 WK_CDECL WhSignedDivRem(WK_S64 n, WK_S64 d, WK_S64 *rem);

/* hmathc.c's routines against the vectors: the helpers' C half, in both
 * builds. */
static void testRoutines(void)
{
    unsigned i;
    for (i = 0; i < COUNT(udivV); ++i) {
        const DIV_V *t = &udivV[i];
        WK_U64 r = 0;
        check(WhUnsignedDiv(t->a, t->b) == t->quotient, "WhUnsignedDiv", i);
        check(WhUnsignedRem(t->a, t->b) == t->remainder, "WhUnsignedRem", i);
        check(WhUnsignedDivRem(t->a, t->b, &r) == t->quotient && r == t->remainder, "WhUnsignedDivRem", i);
    }
    for (i = 0; i < COUNT(sdivV); ++i) {
        const DIV_V *t = &sdivV[i];
        WK_S64 r = 0;
        check(WhSignedDiv((WK_S64)t->a, (WK_S64)t->b) == (WK_S64)t->quotient, "WhSignedDiv", i);
        check(WhSignedRem((WK_S64)t->a, (WK_S64)t->b) == (WK_S64)t->remainder, "WhSignedRem", i);
        check(WhSignedDivRem((WK_S64)t->a, (WK_S64)t->b, &r) == (WK_S64)t->quotient && r == (WK_S64)t->remainder,
              "WhSignedDivRem", i);
    }
}

#if defined(_MSC_VER)
#include <windows.h>
#include "hmath_chkstk.h"

/* The helpers, by both names. Their contract is hmath.asm's, not C's: they
 * are reached only through the harness below. */
extern char whAllmul[], whAlldiv[], whAulldiv[], whAllrem[], whAullrem[], whAllshl[], whAllshr[], whAullshr[],
            whAlldvrm[], whAulldvrm[], whChkstk[];
extern char _allmul[], _alldiv[], _aulldiv[], _allrem[], _aullrem[], _allshl[], _allshr[], _aullshr[];

typedef union { WK_U64 v; struct { unsigned long lo, hi; } h; } HALVES;
typedef struct { unsigned long r_eax, r_edx, r_ebx, r_ecx, r_esi, r_edi, r_ebp, r_esp; } REGS;

#define SENT_EBX 0x5a5a1111
#define SENT_ECX 0xa5a50000
#define SENT_ESI 0x5a5a2222
#define SENT_EDI 0x5a5a3333
#define SENT_EBP 0x5a5a4444

/* The harness keeps what it must restore in globals, which it reaches with
 * no register, since it gives every register a sentinel before the call,
 * EBP included (warning C4731), and reads every one after it. */
static unsigned long gArg[4], gEsp0, gEbp, gEbx, gEsi, gEdi;
static unsigned char gCount;
static void *gFn;
static REGS gOut;

#pragma warning(disable: 4731)

/* A stack helper: a and b pushed as the compiler pushes them, the high half
 * of b first; the helper is to pop them. */
static void callStack(void *fn, WK_U64 a, WK_U64 b)
{
    HALVES x, y;
    x.v = a;
    y.v = b;
    gArg[0] = x.h.lo;
    gArg[1] = x.h.hi;
    gArg[2] = y.h.lo;
    gArg[3] = y.h.hi;
    gFn = fn;
    __asm {
        mov gEbp, ebp
        mov gEbx, ebx
        mov gEsi, esi
        mov gEdi, edi
        push dword ptr [gArg + 12]
        push dword ptr [gArg + 8]
        push dword ptr [gArg + 4]
        push dword ptr [gArg]
        mov gEsp0, esp
        mov ebx, SENT_EBX
        mov ecx, SENT_ECX
        mov esi, SENT_ESI
        mov edi, SENT_EDI
        mov ebp, SENT_EBP
        call dword ptr [gFn]
        mov gOut.r_eax, eax
        mov gOut.r_edx, edx
        mov gOut.r_ebx, ebx
        mov gOut.r_ecx, ecx
        mov gOut.r_esi, esi
        mov gOut.r_edi, edi
        mov gOut.r_ebp, ebp
        mov gOut.r_esp, esp
        mov esp, gEsp0
        add esp, 16
        mov ebp, gEbp
        mov ebx, gEbx
        mov esi, gEsi
        mov edi, gEdi
    }
}

/* A shift helper: the value in EDX:EAX, the count in CL with the rest of
 * ECX not zero, nothing on the stack. */
static void callShift(void *fn, WK_U64 v, int count)
{
    HALVES x;
    x.v = v;
    gArg[0] = x.h.lo;
    gArg[1] = x.h.hi;
    gCount = (unsigned char)count;
    gFn = fn;
    __asm {
        mov gEbp, ebp
        mov gEbx, ebx
        mov gEsi, esi
        mov gEdi, edi
        mov gEsp0, esp
        mov ebx, SENT_EBX
        mov ecx, SENT_ECX
        mov cl, gCount
        mov esi, SENT_ESI
        mov edi, SENT_EDI
        mov ebp, SENT_EBP
        mov eax, dword ptr [gArg]
        mov edx, dword ptr [gArg + 4]
        call dword ptr [gFn]
        mov gOut.r_eax, eax
        mov gOut.r_edx, edx
        mov gOut.r_ebx, ebx
        mov gOut.r_ecx, ecx
        mov gOut.r_esi, esi
        mov gOut.r_edi, edi
        mov gOut.r_ebp, ebp
        mov gOut.r_esp, esp
        mov esp, gEsp0
        mov ebp, gEbp
        mov ebx, gEbx
        mov esi, gEsi
        mov edi, gEdi
    }
}

#pragma warning(default: 4731)

static WK_U64 result(void)
{
    HALVES x;
    x.h.lo = gOut.r_eax;
    x.h.hi = gOut.r_edx;
    return x.v;
}

static WK_U64 remainderOut(void)
{
    HALVES x;
    x.h.lo = gOut.r_ecx;
    x.h.hi = gOut.r_ebx;
    return x.v;
}

/* ESI, EDI and EBP kept by every helper, EBX by every one but the two that
 * give the remainder in EBX:ECX, and the stack pointer where the contract
 * leaves it: 16 bytes popped by a stack helper, none by a shift helper. */
static int kept(int keepsEbx, unsigned long pops)
{
    return gOut.r_esi == SENT_ESI && gOut.r_edi == SENT_EDI && gOut.r_ebp == SENT_EBP &&
           (!keepsEbx || gOut.r_ebx == SENT_EBX) && gOut.r_esp == gEsp0 + pops;
}

static void testStackHelper(const char *name, void *fn, const DIV_V *v, unsigned n, int remainder)
{
    unsigned i;
    for (i = 0; i < n; ++i) {
        callStack(fn, v[i].a, v[i].b);
        check(result() == (remainder ? v[i].remainder : v[i].quotient), name, i);
        check(kept(1, 16), name, i);
    }
}

static void testDvrm(const char *name, void *fn, const DIV_V *v, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; ++i) {
        callStack(fn, v[i].a, v[i].b);
        check(result() == v[i].quotient && remainderOut() == v[i].remainder, name, i);
        check(kept(0, 16), name, i);
    }
}

/* A skipped guard page can fault the write of the return address on the
 * lowered stack. Both probes must also preserve the two fastcall arguments. */
static unsigned long chkSize, chkBefore, chkAfter, chkEcx, chkEdx;
static int localChkOk, referenceChkOk;
static __declspec(naked) void __fastcall chkstkProbe(unsigned long a, unsigned long b)
{
    __asm {
        mov chkBefore, esp
        mov eax, chkSize
        call offset whChkstk
        mov chkAfter, esp
        mov chkEcx, ecx
        mov chkEdx, edx
        mov esp, chkBefore
        ret
    }
}

static __declspec(naked) void __fastcall localChkstkProbe(unsigned long a, unsigned long b)
{
    __asm {
        mov chkBefore, esp
        mov eax, chkSize
        call localChkstk
        mov chkAfter, esp
        mov chkEcx, ecx
        mov chkEdx, edx
        mov esp, chkBefore
        ret
    }
}

static DWORD WINAPI testChkstkSize(LPVOID context)
{
    const unsigned long ecx = 0x1234abcd, edx = 0x5678ef90;
    (void)context;

    /* Each size starts on a new thread stack. The reference probe runs
     * second and can find the pages already touched by the local probe. */
    localChkstkProbe(ecx, edx);
    localChkOk = chkBefore - chkAfter == chkSize && chkEcx == ecx && chkEdx == edx;
    chkstkProbe(ecx, edx);
    referenceChkOk = chkBefore - chkAfter == chkSize && chkEcx == ecx && chkEdx == edx;
    return 0;
}

static void testChkstk(void)
{
    static const unsigned long sizes[] = { 0, 4, 0xffc, 0x1000, 0x1004, 0x3000, 0x5010 };
    unsigned i;
    HANDLE thread;
    for (i = 0; i < COUNT(sizes); ++i) {
        chkSize = sizes[i];
        thread = CreateThread(NULL, 0, testChkstkSize, NULL, 0, NULL);
        if (!thread) {
            check(0, "create probe thread", i);
            return;
        }
        if (WaitForSingleObject(thread, INFINITE) != WAIT_OBJECT_0) {
            CloseHandle(thread);
            check(0, "join probe thread", i);
            return;
        }
        CloseHandle(thread);
        check(localChkOk, "localChkstk", i);
        check(referenceChkOk, "whChkstk", i);
    }
}

static void testHelpers(void)
{
    static const struct { const char *name; void *named, *compiler; } same[] = {
        {"_allmul is whAllmul", whAllmul, _allmul}, {"_alldiv is whAlldiv", whAlldiv, _alldiv},
        {"_aulldiv is whAulldiv", whAulldiv, _aulldiv}, {"_allrem is whAllrem", whAllrem, _allrem},
        {"_aullrem is whAullrem", whAullrem, _aullrem}, {"_allshl is whAllshl", whAllshl, _allshl},
        {"_allshr is whAllshr", whAllshr, _allshr}, {"_aullshr is whAullshr", whAullshr, _aullshr},
    };
    unsigned i;
    for (i = 0; i < COUNT(same); ++i)
        check(same[i].named == same[i].compiler, same[i].name, i);

    for (i = 0; i < COUNT(mulV); ++i) {
        callStack(whAllmul, mulV[i].a, mulV[i].b);
        check(result() == mulV[i].product, "whAllmul", i);
        check(kept(1, 16), "whAllmul", i);
    }
    testStackHelper("whAulldiv", whAulldiv, udivV, COUNT(udivV), 0);
    testStackHelper("whAullrem", whAullrem, udivV, COUNT(udivV), 1);
    testStackHelper("whAlldiv", whAlldiv, sdivV, COUNT(sdivV), 0);
    testStackHelper("whAllrem", whAllrem, sdivV, COUNT(sdivV), 1);
    testDvrm("whAulldvrm", whAulldvrm, udivV, COUNT(udivV));
    testDvrm("whAlldvrm", whAlldvrm, sdivV, COUNT(sdivV));
    testChkstk();
    for (i = 0; i < COUNT(shiftV); ++i) {
        const SHIFT_V *t = &shiftV[i];
        callShift(whAllshl, t->v, t->count);
        check(result() == t->shl && kept(1, 0), "whAllshl", i);
        callShift(whAllshr, t->v, t->count);
        check(result() == t->shr && kept(1, 0), "whAllshr", i);
        callShift(whAullshr, t->v, t->count);
        check(result() == t->ushr && kept(1, 0), "whAullshr", i);
    }
}

/* The compiler's own calls: MSVC calls _allmul and the others for these
 * operations, and the link resolves them to hmath.asm's (checked above to be
 * the whAll routines). Shifts of 64 and more have no C value. */
static void testCompilerCalls(void)
{
    volatile WK_U64 a, b;
    volatile int n;
    unsigned i;
    for (i = 0; i < COUNT(mulV); ++i) {
        a = mulV[i].a;
        b = mulV[i].b;
        check(a * b == mulV[i].product, "a * b", i);
    }
    for (i = 0; i < COUNT(udivV); ++i) {
        a = udivV[i].a;
        b = udivV[i].b;
        check(a / b == udivV[i].quotient && a % b == udivV[i].remainder, "unsigned a / b and a % b", i);
    }
    for (i = 0; i < COUNT(sdivV); ++i) {
        a = sdivV[i].a;
        b = sdivV[i].b;
        check((WK_S64)a / (WK_S64)b == (WK_S64)sdivV[i].quotient &&
              (WK_S64)a % (WK_S64)b == (WK_S64)sdivV[i].remainder, "signed a / b and a % b", i);
    }
    for (i = 0; i < COUNT(shiftV); ++i) {
        if (shiftV[i].count >= 64) continue;
        a = shiftV[i].v;
        n = shiftV[i].count;
        check(a << n == shiftV[i].shl && (WK_U64)((WK_S64)a >> n) == shiftV[i].shr && a >> n == shiftV[i].ushr,
              "a << n and a >> n", i);
    }
}

#else

/* The vectors against the host compiler's own arithmetic. */
static void testVectors(void)
{
    unsigned i;
    for (i = 0; i < COUNT(mulV); ++i)
        check(mulV[i].a * mulV[i].b == mulV[i].product, "product", i);
    for (i = 0; i < COUNT(udivV); ++i)
        check(udivV[i].a / udivV[i].b == udivV[i].quotient && udivV[i].a % udivV[i].b == udivV[i].remainder,
              "unsigned quotient and remainder", i);
    for (i = 0; i < COUNT(sdivV); ++i)
        check((WK_S64)sdivV[i].a / (WK_S64)sdivV[i].b == (WK_S64)sdivV[i].quotient &&
              (WK_S64)sdivV[i].a % (WK_S64)sdivV[i].b == (WK_S64)sdivV[i].remainder,
              "signed quotient and remainder", i);
    for (i = 0; i < COUNT(shiftV); ++i) {
        const SHIFT_V *t = &shiftV[i];
        int n = t->count;
        WK_U64 shl = n >= 64 ? 0 : t->v << n, ushr = n >= 64 ? 0 : t->v >> n;
        WK_U64 shr = n >= 64 ? ((WK_S64)t->v < 0 ? ~(WK_U64)0 : 0) : (WK_U64)((WK_S64)t->v >> n);
        check(shl == t->shl && shr == t->shr && ushr == t->ushr, "shifts", i);
    }
}

#endif

int WK_CDECL main(void)
{
    testRoutines();
#if defined(_MSC_VER)
    testHelpers();
    testCompilerCalls();
#else
    testVectors();
#endif
    printf("hmath_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
