/* The forms in which GCC and MSVC differ, written once (design record 0028,
 * section 4.4). The kernel images are built with MSVC 6.0; the host tests
 * compile some of the same sources with the build host's GCC, so both
 * branches stay. Nothing here calls a kernel export: NT 3.1 exports fewer
 * interlocked routines than later kernels.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_CC_H
#define WK_CC_H

#define WK_CC_CAT2(a, b) a##b
#define WK_CC_CAT(a, b) WK_CC_CAT2(a, b)
/* A false condition gives an array of size -1, which neither compiler takes. */
#define WK_STATIC_ASSERT(e) typedef char WK_CC_CAT(wkStaticAssert, __LINE__)[(e) ? 1 : -1]

#if defined(_MSC_VER)

typedef unsigned __int64 WK_U64;
typedef __int64 WK_S64;
#define WK_U64C(n) n##ui64
#define WK_S64C(n) n##i64
/* MSVC turns no loop into a memset call and assumes no strict aliasing. */
#define WK_NO_PATTERNS
#define WK_MAY_ALIAS
/* The convention the compiler calls its memory routines with; the image's
 * default under -Gz is stdcall (design record 0028, section 4.3). */
#define WK_CDECL __cdecl

#if defined(_M_AMD64)
/* WDK 7.1 wdm.h declares the AMD64 port and interlocked intrinsics.
 * Keep the compiler barriers that its READ_PORT and WRITE_PORT use. */
#include <wdm.h>

static __inline unsigned char WkCcInByte(unsigned short port)
{
    unsigned char v;
    _ReadWriteBarrier();
    v = __inbyte(port);
    _ReadWriteBarrier();
    return v;
}
static __inline unsigned short WkCcInWord(unsigned short port)
{
    unsigned short v;
    _ReadWriteBarrier();
    v = __inword(port);
    _ReadWriteBarrier();
    return v;
}
static __inline unsigned long WkCcInDword(unsigned short port)
{
    unsigned long v;
    _ReadWriteBarrier();
    v = __indword(port);
    _ReadWriteBarrier();
    return v;
}
static __inline void WkCcOutByte(unsigned short port, unsigned char v)
{
    _ReadWriteBarrier();
    __outbyte(port, v);
    _ReadWriteBarrier();
}
static __inline void WkCcOutWord(unsigned short port, unsigned short v)
{
    _ReadWriteBarrier();
    __outword(port, v);
    _ReadWriteBarrier();
}
static __inline void WkCcOutDword(unsigned short port, unsigned long v)
{
    _ReadWriteBarrier();
    __outdword(port, v);
    _ReadWriteBarrier();
}

/* The portable supplement uses the same 32-bit compare/exchange on AMD64. */
#define WK_CMPXCHG(p, v, c) _InterlockedCompareExchange((volatile long *)(p), (long)(v), (long)(c))

#else
/* A routine holding an __asm block is opaque to MSVC's optimizer: no memory
 * access is moved across it, which gives the acquire and release order the
 * GCC branch asks for. The interlocked forms take 32-bit values; x86's lock
 * prefix (and xchg's own lock) orders every access. */
static __inline unsigned char WkCcInByte(unsigned short port)
{ unsigned char v; __asm { mov dx, port } __asm { in al, dx } __asm { mov v, al } return v; }
static __inline unsigned short WkCcInWord(unsigned short port)
{ unsigned short v; __asm { mov dx, port } __asm { in ax, dx } __asm { mov v, ax } return v; }
static __inline unsigned long WkCcInDword(unsigned short port)
{ unsigned long v; __asm { mov dx, port } __asm { in eax, dx } __asm { mov v, eax } return v; }
static __inline void WkCcOutByte(unsigned short port, unsigned char v)
{ __asm { mov dx, port } __asm { mov al, v } __asm { out dx, al } }
static __inline void WkCcOutWord(unsigned short port, unsigned short v)
{ __asm { mov dx, port } __asm { mov ax, v } __asm { out dx, ax } }
static __inline void WkCcOutDword(unsigned short port, unsigned long v)
{ __asm { mov dx, port } __asm { mov eax, v } __asm { out dx, eax } }
/* The flags as they were, interrupts then masked. */
static __inline unsigned long WkCcSaveDisable(void)
{ unsigned long f; __asm { pushfd } __asm { pop eax } __asm { cli } __asm { mov f, eax } return f; }
static __inline void WkCcRestore(unsigned long f)
{ __asm { push f } __asm { popfd } }
static __inline void WkCcEnable(void) { __asm { sti } }
/* pause, as its two bytes (rep nop). */
static __inline void WkCcPause(void) { __asm { _emit 0xf3 } __asm { _emit 0x90 } }
static __inline long WkCcExchange(volatile long *p, long v)
{ __asm { mov ecx, p } __asm { mov eax, v } __asm { xchg [ecx], eax } __asm { mov v, eax } return v; }
/* lock xadd and lock cmpxchg require an i486 or later. The driver host
 * and the Windows 95 PortCls library use both. */
static __inline long WkCcFetchAdd(volatile long *p, long v)
{ __asm { mov ecx, p } __asm { mov eax, v } __asm { lock xadd [ecx], eax } __asm { mov v, eax } return v; }
static __inline long WkCcCompareExchange(volatile long *p, long v, long c)
{ __asm { mov ecx, p } __asm { mov edx, v } __asm { mov eax, c } __asm { lock cmpxchg [ecx], edx } __asm { mov c, eax } return c; }
static __inline long WkCcLoad(volatile long *p)
{ long v; __asm { mov ecx, p } __asm { mov eax, [ecx] } __asm { mov v, eax } return v; }
static __inline void WkCcStore(volatile long *p, long v)
{ __asm { mov ecx, p } __asm { mov eax, v } __asm { mov [ecx], eax } }

/* The caller must check CPUID.01h:EDX.CX8 before publishing this entry. */
static __inline WK_S64 WkCcCompareExchange64(volatile WK_S64 *p, WK_S64 v, WK_S64 c)
{
    __asm {
        mov esi, p
        mov ebx, dword ptr v
        mov ecx, dword ptr v[4]
        mov eax, dword ptr c
        mov edx, dword ptr c[4]
        lock cmpxchg8b qword ptr [esi]
        mov dword ptr c, eax
        mov dword ptr c[4], edx
    }
    return c;
}

/* XP DDK ntddk.h:6782-6802 encodes the result in the x86 SF/ZF
 * positions of the saved flags byte. LOCK DEC also runs on a 386. */
static __inline long WkCcDecrementResult(volatile long *p)
{
    long result;
    __asm {
        mov ecx, p
        lock dec dword ptr [ecx]
        lahf
        and eax, 0c000h
        mov result, eax
    }
    return result;
}

#define WK_XCHG(p, v) WkCcExchange((volatile long *)(p), (long)(v))
#define WK_XCHG_PTR(p, v) ((void *)WkCcExchange((volatile long *)(p), (long)(v)))
#define WK_LOAD(p) WkCcLoad((volatile long *)(p))
#define WK_LOAD_PTR(p) ((void *)WkCcLoad((volatile long *)(p)))
#define WK_STORE(p, v) WkCcStore((volatile long *)(p), (long)(v))
#define WK_FETCH_ADD(p, v) WkCcFetchAdd((volatile long *)(p), (long)(v))
#define WK_ADD_FETCH(p, v) (WK_FETCH_ADD(p, v) + (long)(v))
/* Stores v when *p holds c; gives what *p held. */
#define WK_CMPXCHG(p, v, c) WkCcCompareExchange((volatile long *)(p), (long)(v), (long)(c))
#endif

#elif defined(__GNUC__)

typedef unsigned long long WK_U64;
typedef long long WK_S64;
#define WK_U64C(n) n##ULL
#define WK_S64C(n) n##LL
#define WK_NO_PATTERNS __attribute__((optimize("no-tree-loop-distribute-patterns")))
#define WK_MAY_ALIAS __attribute__((may_alias))
#if defined(__i386__)
#define WK_CDECL __attribute__((cdecl))
#else
#define WK_CDECL
#endif

#if defined(__i386__)
static __inline__ unsigned char WkCcInByte(unsigned short port)
{ unsigned char v; __asm__ volatile ("inb %w1,%0" : "=a"(v) : "Nd"(port)); return v; }
static __inline__ unsigned short WkCcInWord(unsigned short port)
{ unsigned short v; __asm__ volatile ("inw %w1,%0" : "=a"(v) : "Nd"(port)); return v; }
static __inline__ unsigned long WkCcInDword(unsigned short port)
{ unsigned long v; __asm__ volatile ("inl %w1,%0" : "=a"(v) : "Nd"(port)); return v; }
static __inline__ void WkCcOutByte(unsigned short port, unsigned char v)
{ __asm__ volatile ("outb %b0,%w1" : : "a"(v), "Nd"(port)); }
static __inline__ void WkCcOutWord(unsigned short port, unsigned short v)
{ __asm__ volatile ("outw %w0,%w1" : : "a"(v), "Nd"(port)); }
static __inline__ void WkCcOutDword(unsigned short port, unsigned long v)
{ __asm__ volatile ("outl %0,%w1" : : "a"(v), "Nd"(port)); }
static __inline__ unsigned long WkCcSaveDisable(void)
{ unsigned long f; __asm__ volatile ("pushfl; popl %0; cli" : "=r"(f) : : "memory", "cc"); return f; }
static __inline__ void WkCcRestore(unsigned long f)
{ __asm__ volatile ("pushl %0; popfl" : : "r"(f) : "memory", "cc"); }
static __inline__ void WkCcEnable(void) { __asm__ volatile ("sti" : : : "memory"); }
static __inline__ void WkCcPause(void) { __asm__ volatile ("pause"); }
#endif

#define WkCcCompareExchange64(p, v, c) __sync_val_compare_and_swap((p), (c), (v))

static __inline long WkCcDecrementResult(volatile int *p)
{
    int value = __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST);
    return value < 0 ? 0x8000 : value == 0 ? 0x4000 : 0;
}

#define WK_XCHG(p, v) __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)
#define WK_XCHG_PTR(p, v) __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)
#define WK_LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define WK_LOAD_PTR(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define WK_STORE(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define WK_FETCH_ADD(p, v) __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST)
#define WK_ADD_FETCH(p, v) __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#define WK_CMPXCHG(p, v, c) __sync_val_compare_and_swap((p), (c), (v))

#else
#error "wkcc.h: no form for this compiler"
#endif

#if (defined(_MSC_VER) && defined(_M_IX86)) || defined(__i386__)
/* The Intel486 added writable EFLAGS.AC, XADD and CMPXCHG. x86 only: the
 * x64 stubs built with WDK 7.1 have no inline assembler and no caller. */
static __inline int WkCcHasXadd(void)
{
    unsigned long changed;
#if defined(_MSC_VER)
    __asm {
        pushfd
        pop ecx
        mov eax, ecx
        xor eax, 40000h
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        mov changed, eax
    }
#else
    unsigned long before;
    __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x40000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                      : "=&r"(before), "=&r"(changed) : : "cc", "memory");
    changed ^= before;
#endif
    return (changed & 0x40000UL) != 0;
}
#endif

#endif
