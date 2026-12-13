/* Intel386 dispatch and interrupt-masked interlocked arithmetic.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>

typedef int LONG;
typedef unsigned int ULONG;

static unsigned long interruptFlags = 0x202;
static unsigned saves, restores, nativeCalls;
static volatile LONG *watched;
static LONG expectedOnRestore;

static unsigned long WkCcSaveDisable(void)
{
    unsigned long old = interruptFlags;
    interruptFlags &= ~0x200UL;
    ++saves;
    return old;
}

static void WkCcRestore(unsigned long flags)
{
    assert(!(interruptFlags & 0x200) && *watched == expectedOnRestore);
    ++restores;
    interruptFlags = flags;
}

static LONG nativeAdd(volatile LONG *value, LONG delta)
{
    LONG old = *value;
    *value = old + delta;
    ++nativeCalls;
    return old;
}

static LONG nativeCompare(volatile LONG *value, LONG exchange, LONG compare)
{
    LONG old = *value;
    if (old == compare) *value = exchange;
    ++nativeCalls;
    return old;
}

#define WK_FETCH_ADD nativeAdd
#define WK_CMPXCHG nativeCompare
#include "../kernel/wkx86interlock.h"

int main(void)
{
    volatile LONG value = 42;
    WK_X86_INTERLOCK up = WkX86InterlockMode(0, 1);
    WK_X86_INTERLOCK native = WkX86InterlockMode(1, 2);

    assert(up == WK_X86_INTERLOCK_UP && native == WK_X86_INTERLOCK_NATIVE);
    assert(WkX86InterlockMode(0, 2) == WK_X86_INTERLOCK_REFUSE);
    assert(WkX86InterlockMode(0, 0) == WK_X86_INTERLOCK_REFUSE);
    assert(WkX86InterlockMode(1, 1) == WK_X86_INTERLOCK_NATIVE);

    watched = &value;
    expectedOnRestore = 43;
    assert(WkX86Add(up, &value, 1) == 43 && interruptFlags == 0x202);
    expectedOnRestore = 42;
    interruptFlags = 0x2;
    assert(WkX86Add(up, &value, -1) == 42 && interruptFlags == 0x2);
    expectedOnRestore = 51;
    assert(WkX86FetchAdd(up, &value, 9) == 42 && value == 51);
    assert(WkX86CompareExchange(up, &value, 9, 50) == 51 && value == 51);
    expectedOnRestore = 9;
    assert(WkX86CompareExchange(up, &value, 9, 51) == 51 && value == 9);
    value = 0x7fffffff;
    expectedOnRestore = -0x7fffffff - 1;
    assert(WkX86Add(up, &value, 1) == expectedOnRestore);
    assert(saves == 6 && restores == 6 && nativeCalls == 0);

    value = 9;
    assert(WkX86FetchAdd(native, &value, 4) == 9 && value == 13);
    assert(WkX86CompareExchange(native, &value, 5, 13) == 13 && value == 5);
    assert(saves == 6 && restores == 6 && nativeCalls == 2);
    puts("x86interlock_test: passed");
    return 0;
}
