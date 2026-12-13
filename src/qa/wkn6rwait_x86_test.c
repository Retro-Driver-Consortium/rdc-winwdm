/* The route single-wait entry of record 0150, section 4.5, linked as built:
 * NASM's wkn6rvmm.asm with the route define, called as the vendor calls
 * KeWaitForSingleObject (stdcall, five arguments, ret 0x14; Windows 2000
 * DDK wdm.h). The selector sees the caller's return PC and the target
 * gets the caller's arguments, return address and stack.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define STDCALL __attribute__((stdcall))

typedef long (STDCALL *WAIT_FN)(void *, int, int, int, void *);

void entry(void) __asm__("_WkN6RKeWaitEntry");
void *STDCALL select4(uintptr_t) __asm__("\"_WkN6RKeWaitSelect@4\"");

static uintptr_t selectedPc, targetReturn;
static void *seen[5];
static unsigned selections, calls;

static long STDCALL target(void *object, int reason, int mode, int alertable, void *timeout)
{
    seen[0] = object;
    seen[1] = (void *)(intptr_t)reason;
    seen[2] = (void *)(intptr_t)mode;
    seen[3] = (void *)(intptr_t)alertable;
    seen[4] = timeout;
    targetReturn = (uintptr_t)__builtin_return_address(0);
    ++calls;
    return 0x102;
}

void *STDCALL select4(uintptr_t returnPc)
{
    selectedPc = returnPc;
    ++selections;
    return (void *)target;
}

int main(void)
{
    WAIT_FN wait = (WAIT_FN)entry;
    volatile uintptr_t canary = 0x0150c0deU;
    int marker, i;

    for (i = 0; i < 1000; ++i) {
        long status = wait(&marker, 5, 1, 0, (void *)&canary);
        assert(status == 0x102);
        assert(seen[0] == &marker && seen[1] == (void *)5 && seen[2] == (void *)1 &&
               seen[3] == (void *)0 && seen[4] == (void *)&canary);
        /* The tail jump leaves the vendor's return PC for the target. */
        assert(selectedPc && selectedPc == targetReturn);
        assert(canary == 0x0150c0deU);
    }
    assert(selections == 1000 && calls == 1000);
    puts("wkn6rwait_x86_test: route single-wait entry keeps stdcall, arguments and return PC");
    return 0;
}
