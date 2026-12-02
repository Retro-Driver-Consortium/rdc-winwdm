/* The MSVC branch of src/kernel/wkcc.h, run on the Windows build host by
 * installer/build_msvc.py (design record 0028, section 8): each interlocked
 * form on 32-bit and pointer values, the value before and after, and a
 * compare-exchange that fails and one that succeeds. The port and
 * interrupt-flag routines are privileged and are not run here. The GCC
 * branch is what make check's tests compile.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include "../kernel/wkcc.h"

static int failures, checks;

static void check(int ok, const char *what)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

WK_STATIC_ASSERT(sizeof(WK_U64) == 8);
WK_STATIC_ASSERT(sizeof(WK_S64) == 8);

static int hasCx8(void)
{
    unsigned long features;
    __asm {
        pushfd
        pop ecx
        mov eax, ecx
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop edx
        push ecx
        popfd
        xor edx, ecx
        and edx, 200000h
        jz done
        xor eax, eax
        cpuid
        xor edx, edx
        test eax, eax
        jz done
        mov eax, 1
        cpuid
    done:
        mov features, edx
    }
    return (features & 0x100UL) != 0;
}

int __cdecl main(void)
{
    volatile long value = 5;
    void *volatile pointer = &failures;
    long before;
    void *was;
    WK_U64 big = WK_U64C(0x123456789abcdef0);
    WK_S64 negative = WK_S64C(-2);
    volatile WK_S64 destination = WK_S64C(0x123456789abcdef0);
    WK_S64 replacement = WK_S64C(0x234567890fedcba9), observed;

    before = WK_XCHG(&value, 9);
    check(before == 5 && value == 9, "exchange gives the value before and stores the new one");
    before = WK_XCHG(&value, -1);
    check(before == 9 && value == -1, "exchange of a negative value");
    was = WK_XCHG_PTR(&pointer, &checks);
    check(was == (void *)&failures && pointer == (void *)&checks, "pointer exchange");
    was = WK_XCHG_PTR(&pointer, 0);
    check(was == (void *)&checks && pointer == 0, "pointer exchange with null");

    WK_STORE(&value, 41);
    check(value == 41, "store");
    check(WK_LOAD(&value) == 41, "load");
    pointer = (void *)&value;
    check(WK_LOAD_PTR(&pointer) == (void *)&value, "pointer load");

    before = WK_FETCH_ADD(&value, 1);
    check(before == 41 && value == 42, "fetch-add gives the value before");
    check(WK_ADD_FETCH(&value, -2) == 40 && value == 40, "add-fetch gives the value after");
    check(WK_ADD_FETCH(&value, -40) == 0 && value == 0, "add-fetch to zero");
    value = 0x7fffffff;
    check(WK_ADD_FETCH(&value, 1) == (long)0x80000000UL, "add-fetch wraps as two's complement");

    value = 7;
    before = WK_CMPXCHG(&value, 8, 6);
    check(before == 7 && value == 7, "a compare-exchange that fails stores nothing and gives the value");
    before = WK_CMPXCHG(&value, 8, 7);
    check(before == 7 && value == 8, "a compare-exchange that succeeds stores and gives the old value");

    value = 2;
    before = WkCcDecrementResult(&value);
    check(before == 0 && value == 1, "positive decrement result");
    before = WkCcDecrementResult(&value);
    check(before == 0x4000 && value == 0, "zero decrement result");
    before = WkCcDecrementResult(&value);
    check(before == 0x8000 && value == -1, "negative decrement result");
    if (hasCx8()) {
        observed = WkCcCompareExchange64(&destination, replacement, negative);
        check(observed == (WK_S64)big && destination == (WK_S64)big, "failed 64-bit compare-exchange");
        observed = WkCcCompareExchange64(&destination, replacement, (WK_S64)big);
        check(observed == (WK_S64)big && destination == replacement, "successful 64-bit compare-exchange");
    }

    WkCcPause();
    check((unsigned long)(big >> 32) == 0x12345678UL && (unsigned long)big == 0x9abcdef0UL, "64-bit constant");
    check(negative < 0 && (long)negative == -2, "signed 64-bit constant");

    printf("wkcc_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
