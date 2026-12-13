/*
 * rdckmdfrt.c - the run time WDF01000.SYS's compiled code calls, since no run
 * time of the compiler is linked (design record 0101, section 4): _purecall
 * and the memory routines the compiler emits. The x86 64-bit arithmetic
 * helpers (_alldiv, _allmul, _allshl and their kin) are not here: they are
 * bound to the kernel's exports of the same names by the import library.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

/* The framework's own bug check code (wdfbugcodes.h). */
#define RDCKMDF_WDF_VIOLATION 0x10D
/* Parameter 1 of the bug check: this project's mark for a pure call. */
#define RDCKMDF_PURE_CALL 0x52444301

#pragma function(memcpy, memset, memcmp)

/* A virtual function called before its class's constructor or after its
   destructor: the framework's own bug check, never a return. */
int __cdecl _purecall(void)
{
    KeBugCheckEx(RDCKMDF_WDF_VIOLATION, RDCKMDF_PURE_CALL, 0, 0, 0);
    return 0;
}

void * __cdecl memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void * __cdecl memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d <= s || d >= s + n) {
        while (n--)
            *d++ = *s++;
    } else {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

void * __cdecl memset(void *dst, int c, size_t n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
}

int __cdecl memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    for (; n; n--, x++, y++) {
        if (*x != *y)
            return *x < *y ? -1 : 1;
    }
    return 0;
}
