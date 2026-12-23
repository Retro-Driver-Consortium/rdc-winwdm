/* WKFPUSE.EXE [seconds] - the Win32 program of design record 0184's guest
 * reading (section 7.4), run while WKFP95.SYS holds floating-point pairs: an
 * x87 sum and an MMX sum over and over, each compared bit for bit with the
 * value computed beforehand (qa/wkfpuse_test.c computes both again). For 660
 * seconds unless told otherwise; ends with "WKFPUSE: ok" or "FAILED".
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkfpuse.h"

/* The sum of sqrt(i) / (i + 1), i from 1 to WKFPUSE_TERMS, in extended precision. */
static void x87Sum(unsigned char *result)
{
    unsigned long i = WKFPUSE_TERMS;
    static unsigned long value;
    _asm {
        fninit
        fldz
        mov eax, 1
    next:
        mov value, eax
        fild dword ptr value
        fsqrt
        inc eax
        mov value, eax
        fild dword ptr value
        fdivp st(1), st
        faddp st(1), st
        dec i
        jnz next
        mov eax, result
        fstp tbyte ptr [eax]
    }
}

static unsigned long mmxSum(void)
{
    unsigned long result = 0;
    _asm {
        .586
        .mmx
        mov ecx, WKFPUSE_TERMS
        mov eax, WKFPUSE_SEED
        movd mm1, eax
        pxor mm0, mm0
    next:
        movd mm2, ecx
        paddd mm0, mm2
        pslld mm0, 1
        pxor mm0, mm1
        dec ecx
        jnz next
        movd eax, mm0
        emms
        mov result, eax
    }
    return result;
}

int main(int argc, char **argv)
{
    static const unsigned char expected[10] = WKFPUSE_X87;
    unsigned char got[10];
    unsigned long seconds = 0, loops = 0, wrong = 0, start, shown = 0;
    const char *p;
    int i;
    if (argc > 1)
        for (p = argv[1]; *p >= '0' && *p <= '9'; ++p) seconds = seconds * 10 + (*p - '0');
    if (!seconds) seconds = 660;
    start = GetTickCount();
    while (GetTickCount() - start < seconds * 1000) {
        x87Sum(got);
        for (i = 0; i < 10 && got[i] == expected[i]; ++i) ;
        if (i < 10) ++wrong;
        if (mmxSum() != WKFPUSE_MMX) ++wrong;
        ++loops;
        if ((GetTickCount() - start) / 30000 != shown) {
            shown = (GetTickCount() - start) / 30000;
            printf("WKFPUSE: loops %lu wrong %lu\n", loops, wrong);
        }
    }
    printf("WKFPUSE: loops %lu wrong %lu\n", loops, wrong);
    printf(wrong || !loops ? "WKFPUSE: FAILED\n" : "WKFPUSE: ok\n");
    return wrong || !loops;
}
