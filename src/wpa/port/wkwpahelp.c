/* wkwpahelp.c - the GCC compiler helpers the supplicant's library supplies
 * itself (design record 0036, section 7, step 4; roadmap question 496): the
 * 64-bit division and the stack probe, which -ffreestanding takes out of
 * libgcc, written for this repository from the calling conventions.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* The shift-and-subtract 64-bit division, one bit at a time, so that it uses
 * only 32-bit operations and shifts and never calls itself. The result for
 * a zero divisor is not specified by C; this loop yields quotient all ones
 * and the dividend as remainder. */
unsigned long long WkWpaUdivmod(unsigned long long n, unsigned long long d,
                                unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;
    int i;
    for (i = 63; i >= 0; --i) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= (unsigned long long)1 << i; }
    }
    if (rem) *rem = r;
    return q;
}

/* The signed form, truncating toward zero with the remainder taking the
 * dividend's sign, as C division has it. */
long long WkWpaDivmod(long long a, long long b, long long *rem)
{
    unsigned long long ua = a < 0 ? 0u - (unsigned long long)a : (unsigned long long)a;
    unsigned long long ub = b < 0 ? 0u - (unsigned long long)b : (unsigned long long)b;
    unsigned long long q, r;
    int qneg = (a < 0) != (b < 0);
    q = WkWpaUdivmod(ua, ub, &r);
    if (rem) *rem = (a < 0) ? (long long)(0u - r) : (long long)r;
    return qneg ? (long long)(0u - q) : (long long)q;
}

/* The libgcc entry points GCC emits for 64-bit division; the host build does
 * not take them (its own libgcc has them, and it tests the two above). */
#ifndef WK_RT_HOST
unsigned long long __udivdi3(unsigned long long a, unsigned long long b)
{
    return WkWpaUdivmod(a, b, 0);
}
unsigned long long __umoddi3(unsigned long long a, unsigned long long b)
{
    unsigned long long r;
    WkWpaUdivmod(a, b, &r);
    return r;
}
long long __divdi3(long long a, long long b)
{
    return WkWpaDivmod(a, b, 0);
}
long long __moddi3(long long a, long long b)
{
    long long r;
    WkWpaDivmod(a, b, &r);
    return r;
}
unsigned long long __udivmoddi4(unsigned long long a, unsigned long long b,
                                unsigned long long *rem)
{
    return WkWpaUdivmod(a, b, rem);
}
long long __divmoddi4(long long a, long long b, long long *rem)
{
    return WkWpaDivmod(a, b, rem);
}

/* The stack probe. GCC calls it before a function that needs more than one
 * page of stack, with eax the frame's size; it touches each 4 KB page below
 * the stack pointer down to that size and preserves ecx (the "ms" contract).
 * esp is unchanged on return: the caller does the subtraction. */
__asm__(
    ".text\n"
    ".globl ___chkstk_ms\n"
    "___chkstk_ms:\n"
    "    push %ecx\n"
    "    push %eax\n"
    "    cmp  $0x1000, %eax\n"
    "    lea  0xc(%esp), %ecx\n"
    "    jb   1f\n"
    "0:\n"
    "    sub  $0x1000, %ecx\n"
    "    orl  $0, (%ecx)\n"
    "    sub  $0x1000, %eax\n"
    "    cmp  $0x1000, %eax\n"
    "    ja   0b\n"
    "1:\n"
    "    sub  %eax, %ecx\n"
    "    orl  $0, (%ecx)\n"
    "    pop  %eax\n"
    "    pop  %ecx\n"
    "    ret\n"
);
#endif
