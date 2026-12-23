/* The values WKFPUSE.EXE and WKFPDOS.COM compare with, computed again by
 * this processor's x87 (design record 0184, section 7.4), and WKFPDOS.COM's
 * copy of them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "wkfpuse.h"

int main(void)
{
    static const unsigned char expected[10] = WKFPUSE_X87;
    unsigned char got[sizeof(long double)] = { 0 };
    long double sum = 0;
    unsigned r = 0, i;
    char line[160];
    int failures = 0, x87 = 0, mmx = 0;
    FILE *f = fopen("qa/wkfpdos.asm", "r");
    for (i = 1; i <= WKFPUSE_TERMS; ++i) {
        long double a = i, d = i + 1;
        __asm__ volatile("fsqrt" : "+t"(a));
        sum += a / d;
    }
    memcpy(got, &sum, 10);
    if (memcmp(got, expected, 10)) { printf("FAIL: the x87 value\n"); ++failures; }
    for (i = WKFPUSE_TERMS; i; --i) {
        r += i;
        r <<= 1;
        r ^= 0x12345678u;
    }
    if (r != WKFPUSE_MMX) { printf("FAIL: the MMX value\n"); ++failures; }
    while (f && fgets(line, sizeof(line), f)) {
        if (!strncmp(line, "expected dw 0fbd0h, 7e51h, 40a9h, 0ac5bh, 4005h", 47)) ++x87;
        if (!strncmp(line, "MMX_SUM equ 3b5099eah", 21)) ++mmx;
    }
    if (x87 != 1 || mmx != 1) { printf("FAIL: wkfpdos.asm's values\n"); ++failures; }
    if (f) fclose(f);
    printf("wkfpuse_test: %d failures\n", failures);
    return failures != 0;
}
