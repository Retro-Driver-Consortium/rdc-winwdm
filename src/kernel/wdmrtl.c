/* The portable WDM run-time routines: see wdmrtl.h and design record 0005,
 * section 3.2. Freestanding, with types of its own, so that the same text
 * builds for both backends and for the host test (src/qa/wdmrtl_test.c).
 *
 * Characters: the routines that take or give both kinds of string know
 * ASCII only, the rule of the VMM backend's registry boundary (vxd_reg.c);
 * a character above 7Fh is refused, never guessed. The case routines of the
 * C run time fold A to Z only, as the "C" locale does; towupper and towlower
 * also fold Latin-1.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include "wdmrtl.h"
#include "wkcharint.h"
#include "wdxpupcase.h"
#include "wkcc.h"
#if defined(WK_VMM) && defined(_MSC_VER)
#include "wkseh.h"
#include "wkseh_disp.h"
#include "vxd_seh.h"
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef WK_U64 u64;
typedef WK_S64 s64;
#if defined(_MSC_VER)
typedef unsigned int uptr;
#else
typedef __SIZE_TYPE__ uptr;
#endif

/* wkddk.h, which the driver host's build brings in, defines CDECL empty. */
#undef STD
#undef FAST
#undef CDECL
#if defined(_MSC_VER)
#define STD __stdcall
#define FAST __fastcall
#define CDECL __cdecl
#elif defined(__i386__)
#define STD __attribute__((stdcall))
#define FAST __attribute__((fastcall))
#define CDECL __attribute__((cdecl))
#else
#define STD
#define FAST
#define CDECL
#endif

#define OK_STATUS 0
#define BAD_PARAMETER ((s32)0xc000000d)
#define NO_MEMORY ((s32)0xc0000017)

typedef struct { u16 Length, MaximumLength; u8 *Buffer; } RTL_ANSI;
typedef struct { u16 Length, MaximumLength; u16 *Buffer; } RTL_WIDE;

/* host/hmathc.c */
u64 WK_CDECL WhUnsignedDivRem(u64 n, u64 d, u64 *rem);

/* ------------------------------------------------------------------ */
/* Interlocked operations                                              */
/* ------------------------------------------------------------------ */

/* Interrupts masked, then bit 0 of the lock: what the multiprocessor
 * kernels of NT use a KSPIN_LOCK for, so that these share a lock with the
 * kernel's own routines. The VMM has one processor and its spin locks are
 * the IRQL alone, so there masking is the whole lock: an interrupt handler
 * may then take a lock whose holder it interrupted, as on a uniprocessor
 * NT kernel. The driver host selects the compare/exchange by CPU. */
#if defined(WK_HOST) && defined(_MSC_VER)
long WhInterlockedCompareExchange(volatile long *value, long exchange, long compare);
#endif
static uptr lockEnter(volatile uptr *lock)
{
    uptr flags = 0;
#if defined(WK_HOST) && defined(_MSC_VER)
    flags = WkCcSaveDisable();
    if (lock)
        for (;;) {
            uptr was = *lock;
            if (!(was & 1) && (uptr)WhInterlockedCompareExchange(
                    (volatile long *)lock, (long)(was | 1), (long)was) == was) break;
        }
#elif defined(__i386__)
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
#ifndef WK_VMM
    if (lock)
        for (;;) {
            u8 was;
            __asm__ volatile ("lock; btsl $0, %0; setc %1" : "+m"(*lock), "=q"(was) : : "memory", "cc");
            if (!was) break;
            while (*lock & 1) ;
        }
#endif
#elif defined(_MSC_VER)
    flags = WkCcSaveDisable();
#ifndef WK_VMM
    if (lock) {
        volatile uptr *held = lock;
        for (;;) {
            u8 was;
            __asm { mov ecx, held }
            __asm { lock bts dword ptr [ecx], 0 }
            __asm { setc was }
            if (!was) break;
            while (*lock & 1) ;
        }
    }
#endif
#endif
    (void)lock;
    return flags;
}

static void lockLeave(volatile uptr *lock, uptr flags)
{
#if defined(WK_HOST) && defined(_MSC_VER)
    if (lock) {
        uptr was;
        do {
            was = *lock;
        } while ((uptr)WhInterlockedCompareExchange(
                    (volatile long *)lock, (long)(was & ~1u), (long)was) != was);
    }
    WkCcRestore(flags);
#elif defined(__i386__)
#ifndef WK_VMM
    if (lock) __asm__ volatile ("lock; btrl $0, %0" : "+m"(*lock) : : "memory", "cc");
#endif
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
#elif defined(_MSC_VER)
#ifndef WK_VMM
    if (lock) {
        volatile uptr *held = lock;
        __asm { mov ecx, held }
        __asm { lock btr dword ptr [ecx], 0 }
    }
#endif
    WkCcRestore(flags);
#endif
    (void)lock;
    (void)flags;
}

/* ExInterlockedAddLargeStatistic takes no lock of the caller's. */
static volatile uptr statisticLock;

typedef struct rtl_single { struct rtl_single *Next; } RTL_SINGLE;
typedef struct rtl_list { struct rtl_list *Flink, *Blink; } RTL_LIST;
typedef struct { RTL_SINGLE *Next; u16 Depth, Sequence; } RTL_SLIST;

static u32 FAST rAddUlong(volatile u32 *addend, u32 increment, uptr *lock)
{
    uptr f = lockEnter(lock);
    u32 old = *addend;
    *addend = old + increment;
    lockLeave(lock, f);
    return old;
}

static u32 FAST rExchangeUlong(volatile u32 *target, u32 value, uptr *lock)
{
    uptr f = lockEnter(lock);
    u32 old = *target;
    *target = value;
    lockLeave(lock, f);
    return old;
}

static s64 STD rAddLargeInteger(s64 *addend, s64 increment, uptr *lock)
{
    uptr f = lockEnter(lock);
    s64 old = *addend;
    *addend = (s64)((u64)old + (u64)increment);
    lockLeave(lock, f);
    return old;
}

static void FAST rAddLargeStatistic(s64 *addend, u32 increment)
{
    uptr f = lockEnter(&statisticLock);
    *addend = (s64)((u64)*addend + increment);
    lockLeave(&statisticLock, f);
}

static s64 FAST rCompareExchange64(s64 *target, s64 *exchange, s64 *comparand, uptr *lock)
{
    uptr f = lockEnter(lock);
    s64 old = *target;
    if (old == *comparand) *target = *exchange;
    lockLeave(lock, f);
    return old;
}

static RTL_SINGLE *FAST rPopEntryList(RTL_SINGLE *head, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_SINGLE *first = head->Next;
    if (first) head->Next = first->Next;
    lockLeave(lock, f);
    return first;
}

static RTL_SINGLE *FAST rPushEntryList(RTL_SINGLE *head, RTL_SINGLE *entry, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_SINGLE *first = head->Next;
    entry->Next = first;
    head->Next = entry;
    lockLeave(lock, f);
    return first;
}

static RTL_SINGLE *FAST rPopSList(RTL_SLIST *head, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_SINGLE *first = head->Next;
    if (first) { head->Next = first->Next; --head->Depth; ++head->Sequence; }
    lockLeave(lock, f);
    return first;
}

static RTL_SINGLE *FAST rPushSList(RTL_SLIST *head, RTL_SINGLE *entry, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_SINGLE *first = head->Next;
    entry->Next = first;
    head->Next = entry;
    ++head->Depth;
    ++head->Sequence;
    lockLeave(lock, f);
    return first;
}

static RTL_LIST *FAST rInsertHeadList(RTL_LIST *head, RTL_LIST *entry, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_LIST *first = head->Flink;
    entry->Flink = first;
    entry->Blink = head;
    first->Blink = entry;
    head->Flink = entry;
    lockLeave(lock, f);
    return first == head ? 0 : first;
}

static RTL_LIST *FAST rInsertTailList(RTL_LIST *head, RTL_LIST *entry, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_LIST *last = head->Blink;
    entry->Flink = head;
    entry->Blink = last;
    last->Flink = entry;
    head->Blink = entry;
    lockLeave(lock, f);
    return last == head ? 0 : last;
}

static RTL_LIST *FAST rRemoveHeadList(RTL_LIST *head, uptr *lock)
{
    uptr f = lockEnter(lock);
    RTL_LIST *first = head->Flink;
    if (first != head) {
        head->Flink = first->Flink;
        first->Flink->Blink = head;
    }
    lockLeave(lock, f);
    return first == head ? 0 : first;
}

/* ------------------------------------------------------------------ */
/* Characters                                                          */
/* ------------------------------------------------------------------ */

static int CDECL rIsDigit(int c) { return c >= '0' && c <= '9'; }
static int CDECL rIsLower(int c) { return c >= 'a' && c <= 'z'; }
static int CDECL rIsUpper(int c) { return c >= 'A' && c <= 'Z'; }
static int CDECL rIsPrint(int c) { return c >= 0x20 && c <= 0x7e; }
static int CDECL rIsSpace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int CDECL rIsXDigit(int c) { return rIsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int CDECL rToLower(int c) { return rIsUpper(c) ? c + 32 : c; }
static int CDECL rToUpper(int c) { return rIsLower(c) ? c - 32 : c; }

u16 WkRtlDowncaseLatin1(u16 c)
{
    if (c >= 0xc0 && c <= 0xde && c != 0xd7) return (u16)(c + 32);
    if (c == 0x178) return 0xff;
    return c >= 'A' && c <= 'Z' ? (u16)(c + 32) : c;
}

static u16 CDECL rToWLower(u16 c) { return WkRtlDowncaseLatin1(c); }

static u16 CDECL rToWUpper(u16 c)
{
    if (c >= 0xe0 && c <= 0xfe && c != 0xf7) return (u16)(c - 32);
    if (c == 0xff) return 0x178;
    return c >= 'a' && c <= 'z' ? (u16)(c - 32) : c;
}

static u16 asciiLower(u16 c) { return c >= 'A' && c <= 'Z' ? (u16)(c + 32) : c; }

/* ------------------------------------------------------------------ */
/* Strings, written once for both character widths                     */
/* ------------------------------------------------------------------ */

#define STRINGS(P, T)                                                                                   \
static uptr CDECL P##Len(const T *s) { uptr n = 0; while (s[n]) ++n; return n; }                        \
static T *CDECL P##Cpy(T *d, const T *s) { uptr i = 0; do d[i] = s[i]; while (s[i++]); return d; }      \
static T *CDECL P##Cat(T *d, const T *s) { P##Cpy(d + P##Len(d), s); return d; }                        \
static T *CDECL P##NCpy(T *d, const T *s, uptr n)                                                       \
{ uptr i = 0; for (; i < n && s[i]; ++i) d[i] = s[i]; for (; i < n; ++i) d[i] = 0; return d; }          \
static T *CDECL P##NCat(T *d, const T *s, uptr n)                                                       \
{ uptr e = P##Len(d), i = 0; for (; i < n && s[i]; ++i) d[e + i] = s[i]; d[e + i] = 0; return d; }      \
static int CDECL P##Cmp(const T *a, const T *b)                                                         \
{ while (*a && *a == *b) ++a, ++b; return *a < *b ? -1 : *a > *b; }                                     \
static int CDECL P##NCmp(const T *a, const T *b, uptr n)                                                \
{ for (; n; --n, ++a, ++b) { if (*a != *b) return *a < *b ? -1 : 1; if (!*a) break; } return 0; }       \
static int CDECL P##ICmp(const T *a, const T *b)                                                        \
{ for (;; ++a, ++b) { u16 x = asciiLower(*a), y = asciiLower(*b); if (x != y || !x) return (int)x - (int)y; } } \
static int CDECL P##NICmp(const T *a, const T *b, uptr n)                                               \
{ for (; n; --n, ++a, ++b) { u16 x = asciiLower(*a), y = asciiLower(*b); if (x != y || !x) return (int)x - (int)y; } return 0; } \
static T *P##Find(const T *s, T c) { for (;; ++s) { if (*s == c) return (T *)(uptr)s; if (!*s) return 0; } } \
static T *P##RFind(const T *s, T c)                                                                     \
{ const T *found = 0; for (;; ++s) { if (*s == c) found = s; if (!*s) return (T *)(uptr)found; } }      \
static uptr CDECL P##Spn(const T *s, const T *set)                                                      \
{ uptr n = 0; while (s[n] && P##Find(set, s[n])) ++n; return n; }                                       \
static T *CDECL P##Str(const T *s, const T *what)                                                       \
{ uptr n = P##Len(what); for (;; ++s) { if (!P##NCmp(s, what, n)) return (T *)(uptr)s; if (!*s) return 0; } } \
static T *CDECL P##Rev(T *s)                                                                            \
{ uptr i = 0, j = P##Len(s); while (i + 1 < j) { T t = s[i]; s[i++] = s[--j]; s[j] = t; } return s; }   \
static T *CDECL P##Lwr(T *s) { uptr i; for (i = 0; s[i]; ++i) s[i] = (T)asciiLower(s[i]); return s; }   \
static T *CDECL P##Upr(T *s)                                                                            \
{ uptr i; for (i = 0; s[i]; ++i) if (s[i] >= 'a' && s[i] <= 'z') s[i] = (T)(s[i] - 32); return s; }

STRINGS(n, u8)
STRINGS(w, u16)

static u8 *CDECL rStrChr(const u8 *s, int c) { return nFind(s, (u8)c); }
static u8 *CDECL rStrRChr(const u8 *s, int c) { return nRFind(s, (u8)c); }
static u16 *CDECL rWcsChr(const u16 *s, u16 c) { return wFind(s, c); }
static u16 *CDECL rWcsRChr(const u16 *s, u16 c) { return wRFind(s, c); }
static u8 *CDECL rStrSet(u8 *s, int c) { uptr i; for (i = 0; s[i]; ++i) s[i] = (u8)c; return s; }
static u8 *CDECL rStrNSet(u8 *s, int c, uptr n) { uptr i; for (i = 0; i < n && s[i]; ++i) s[i] = (u8)c; return s; }
static u16 *CDECL rWcsNSet(u16 *s, u16 c, uptr n) { uptr i; for (i = 0; i < n && s[i]; ++i) s[i] = c; return s; }
static uptr CDECL rWcsCSpn(const u16 *s, const u16 *set) { uptr n = 0; while (s[n] && !wFind(set, s[n])) ++n; return n; }

static void *CDECL rMemChr(const void *s, int c, uptr n)
{
    const u8 *p = s;
    for (; n; --n, ++p) if (*p == (u8)c) return (void *)(uptr)p;
    return 0;
}

static void copyBytes(void *d, const void *s, uptr n)
{
    u8 *to = d;
    const u8 *from = s;
    while (n--) *to++ = *from++;
}

/* Counted strings include embedded zeroes and have no implicit terminator. */
static u16 copyStringLength(const RTL_ANSI *target, const RTL_ANSI *source)
{
    return source->Length < target->MaximumLength ? source->Length : target->MaximumLength;
}

static void STD rCopyString(RTL_ANSI *target, const RTL_ANSI *source)
{
    target->Length = source ? copyStringLength(target, source) : 0;
    if (target->Length) copyBytes(target->Buffer, source->Buffer, target->Length);
}

static u8 xpByteCase[] = { 0x7b, 0x7c, 0x7d, 0x7e, 0x7f };

int WkRtlSetXpByteCase(WK_XP_DECODE decode, WK_XP_ENCODE encode)
{
    u8 candidate[sizeof(xpByteCase)];
    if (!WkXpByteCase(decode, encode, WkXpUpcase, candidate)) return 0;
    copyBytes(xpByteCase, candidate, sizeof(candidate));
    return 1;
}

/* XP SP3 RtlUpperChar RVA 0xcb685 and 0x127364. Signed CHAR comparisons
 * leave high bytes alone. Only 0x7b-0x7f reach the active ANSI conversion. */
static char STD rUpperChar(char c)
{
    u8 byte = (u8)c;
    if (byte >= 0x7b && byte <= 0x7f) return (char)xpByteCase[byte - 0x7b];
    return (char)rToUpper(byte);
}

static void STD rUpperString(RTL_ANSI *target, const RTL_ANSI *source)
{
    u16 i, length = copyStringLength(target, source);
    for (i = 0; i < length; ++i) target->Buffer[i] = (u8)rUpperChar((char)source->Buffer[i]);
    target->Length = length;
}

static s32 STD rCompareString(const RTL_ANSI *a, const RTL_ANSI *b, u8 ignoreCase)
{
    u16 i, length = a->Length < b->Length ? a->Length : b->Length;
    for (i = 0; i < length; ++i) {
        u8 x = a->Buffer[i], y = b->Buffer[i];
        if (ignoreCase && x != y) {
            x = (u8)rUpperChar((char)x);
            y = (u8)rUpperChar((char)y);
        }
        if (x != y) return (s32)x - y;
    }
    return (s32)a->Length - b->Length;
}

static u8 STD rEqualString(const RTL_ANSI *a, const RTL_ANSI *b, u8 ignoreCase)
{
    return (u8)(a->Length == b->Length && rCompareString(a, b, ignoreCase) == 0);
}

static u16 STD rXpUpcaseChar(u16 c)
{
    return WkXpUpcase(c);
}

static s32 STD rXpCompareUnicode(const RTL_WIDE *a, const RTL_WIDE *b, u8 ignoreCase)
{
    u16 i, length = a->Length < b->Length ? a->Length : b->Length;
    for (i = 0; i < length / sizeof(u16); ++i) {
        u16 x = a->Buffer[i], y = b->Buffer[i];
        if (x == y) continue;
        if (ignoreCase) {
            x = WkXpUpcase(x);
            y = WkXpUpcase(y);
        }
        if (x != y) return (s32)x - y;
    }
    return (s32)a->Length - b->Length;
}

static u8 STD rXpEqualUnicode(const RTL_WIDE *a, const RTL_WIDE *b, u8 ignoreCase)
{
    return (u8)(a->Length == b->Length && rXpCompareUnicode(a, b, ignoreCase) == 0);
}

typedef u16 (STD *UPPERCASE_WCHAR)(u16);

#include "xpuppercase.h"

static u16 STD r95UpcaseChar(u16 c)
{
    unsigned lo = 0, hi = sizeof(xpUppercase) / sizeof(xpUppercase[0]);
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (c < xpUppercase[mid].First) hi = mid;
        else if (c > xpUppercase[mid].Last) lo = mid + 1;
        else {
            if ((c - xpUppercase[mid].First) % xpUppercase[mid].Step == 0)
                return (u16)(c + xpUppercase[mid].Delta);
            break;
        }
    }
    return c;
}

static u8 prefixUnicode(const RTL_WIDE *prefix, const RTL_WIDE *string, UPPERCASE_WCHAR fold)
{
    u16 i;
    if (prefix->Length > string->Length) return 0;
    for (i = 0; i < prefix->Length / sizeof(u16); ++i) {
        u16 x = prefix->Buffer[i], y = string->Buffer[i];
        if (fold) {
            x = fold(x);
            y = fold(y);
        }
        if (x != y) return 0;
    }
    return 1;
}

static u8 STD rPrefixUnicode(const RTL_WIDE *prefix, const RTL_WIDE *string, u8 ignoreCase)
{
    return prefixUnicode(prefix, string, ignoreCase ? rXpUpcaseChar : 0);
}

static u8 STD r95PrefixUnicode(const RTL_WIDE *prefix, const RTL_WIDE *string, u8 ignoreCase)
{
    return prefixUnicode(prefix, string, ignoreCase ? r95UpcaseChar : 0);
}

static s32 STD r95CompareUnicode(const RTL_WIDE *a, const RTL_WIDE *b, u8 ignoreCase)
{
    u16 i, length = a->Length < b->Length ? a->Length : b->Length;
    for (i = 0; i < length / sizeof(u16); ++i) {
        u16 x = a->Buffer[i], y = b->Buffer[i];
        if (x == y) continue;
        if (ignoreCase) {
            x = r95UpcaseChar(x);
            y = r95UpcaseChar(y);
        }
        if (x != y) return (s32)x - (s32)y;
    }
    return (s32)a->Length - (s32)b->Length;
}

static u8 STD r95EqualUnicode(const RTL_WIDE *a, const RTL_WIDE *b, u8 ignoreCase)
{
    return (u8)(a->Length == b->Length && !r95CompareUnicode(a, b, ignoreCase));
}

/* XP allocates exactly the counted bytes and processes only whole WCHARs. */
static s32 upcaseString(RTL_WIDE *target, const RTL_WIDE *source, u8 allocate, UPPERCASE_WCHAR fold)
{
    u16 i, length = source->Length;
    if (allocate) {
        target->MaximumLength = length;
        /* XP's string pool allocates a minimum block for zero bytes. */
        target->Buffer = WkRtlAllocate(length ? length : 1);
        if (!target->Buffer) return NO_MEMORY;
    } else if (length > target->MaximumLength) {
        return (s32)0x80000005;
    }
    for (i = 0; i < length / sizeof(u16); ++i)
        target->Buffer[i] = fold(source->Buffer[i]);
    target->Length = length;
    return OK_STATUS;
}

static s32 STD rXpUpcaseString(RTL_WIDE *target, const RTL_WIDE *source, u8 allocate)
{
    return upcaseString(target, source, allocate, rXpUpcaseChar);
}

static s32 STD r95UpcaseString(RTL_WIDE *target, const RTL_WIDE *source, u8 allocate)
{
    return upcaseString(target, source, allocate, r95UpcaseChar);
}

static void STD rRtlCopyMemory(void *d, const void *s, uptr n) { copyBytes(d, s, n); }

/* -1 for a character that is not ASCII, as the run time answers for one
 * its code page cannot hold. */
static uptr CDECL rMbsToWcs(u16 *d, const u8 *s, uptr n)
{
    uptr i;
    for (i = 0; !d || i < n; ++i) {
        if (s[i] > 0x7f) return (uptr)-1;
        if (d) d[i] = s[i];
        if (!s[i]) return i;
    }
    return n;
}

static uptr CDECL rWcsToMbs(u8 *d, const u16 *s, uptr n)
{
    uptr i;
    for (i = 0; !d || i < n; ++i) {
        if (s[i] > 0x7f) return (uptr)-1;
        if (d) d[i] = (u8)s[i];
        if (!s[i]) return i;
    }
    return n;
}

static int CDECL rMbToWc(u16 *d, const u8 *s, uptr n)
{
    if (!s) return 0;
    if (!n || *s > 0x7f) return -1;
    if (d) *d = *s;
    return *s != 0;
}

static int CDECL rWcToMb(u8 *d, u16 c)
{
    if (!d) return 0;
    if (c > 0x7f) return -1;
    *d = (u8)c;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Numbers                                                             */
/* ------------------------------------------------------------------ */

static s32 STD rCharToInteger(const char *text, u32 base, u32 *result)
{
    return WkParseCharInteger(text, base, result) ? OK_STATUS : BAD_PARAMETER;
}

/* The x86 export returns the two halves in EDX:EAX. */
static u64 STD rLargeIntegerNegate(u64 value)
{
    return (u64)0 - value;
}

/* ExUuidCreate (XP DDK ntddk.h): a version 1 UUID of RFC 9562, sections 5.1
 * and 6.10. XP's kernel keeps the clock sequence across starts and, with no
 * network adapter address of its own to use, a random node with the
 * multicast bit set, and then returns RPC_NT_UUID_LOCAL_ONLY (MS-ERREF
 * 0x40020056), the status of every UUID made here. As in XP SP3 x86
 * (RVA 0x103266), a start increments the saved DWORD; only a start with
 * no saved sequence seeds one from the backend's entropy. A clock
 * rollback increments the sequence again. Each timestamp is later than
 * the last even when the clock is not. The backend holds a waitable lock
 * across this call, including the registry write. Busy is a defensive
 * check for calls that bypass the backend lock. */
static u32 uuidMix(u32 hash, u32 value)
{
    hash = (hash ^ value) * 0x9e3779b1u;
    hash = (hash ^ (hash >> 16)) * 0x85ebca6bu;
    return hash ^ (hash >> 13);
}

long WkUuidCreate(WK_UUID_STATE *state, void *output, WK_UUID_CLOCK clock,
                  WK_UUID_READ read, WK_UUID_WRITE write, WK_UUID_SAMPLE sample)
{
    u8 *uuid = output;
    u64 now, timestamp, last;
    unsigned long low = 0, high = 0, next, previous;
    u32 seed = 0;
    unsigned i;
    long status = (long)0xc000022dL; /* STATUS_RETRY */

    if (WK_XCHG(&state->Busy, 1)) return status;
    clock(&low, &high);
    now = (u64)high << 32 | low;
    if (!now) goto unlock;
    now += (u64)5748192u * 1000000000u; /* 15 October 1582 to 1 January 1601 */
    last = (u64)state->LastClock[1] << 32 | state->LastClock[0];
    if (!state->Initialized || now < last) {
        if (state->Initialized) next = (u32)state->Sequence + 1u;
        else {
            WK_UUID_ENTROPY entropy;
            sample(&entropy);
            seed = uuidMix((u32)now, (u32)(now >> 32));
            for (i = 0; i < 3; ++i) {
                seed = uuidMix(seed, (u32)entropy.Low[i]);
                seed = uuidMix(seed, (u32)entropy.High[i]);
            }
            seed = uuidMix(seed, (u32)(uptr)&entropy);
            next = read(&previous) ? (u32)previous + 1u : seed;
        }
        if (!write(next)) goto unlock;
        state->Sequence = next;
        if (!state->Initialized) {
            for (i = 0; i < sizeof(state->Node); ++i) {
                seed = uuidMix(seed, i);
                state->Node[i] = (u8)(seed >> 24);
            }
            state->Node[0] |= 1;
            state->Initialized = 1;
        }
    }
    last = (u64)state->LastTime[1] << 32 | state->LastTime[0];
    timestamp = now > last ? now : last + 1;
    state->LastTime[0] = (unsigned long)timestamp;
    state->LastTime[1] = (unsigned long)(timestamp >> 32);
    state->LastClock[0] = (unsigned long)now;
    state->LastClock[1] = (unsigned long)(now >> 32);
    /* GUID's Data1, Data2 and Data3 hold the timestamp's low, middle and
     * high fields little-endian; Data4 the sequence and the node. */
    for (i = 0; i < 7; ++i) {
        uuid[i] = (u8)timestamp;
        timestamp >>= 8;
    }
    uuid[7] = (u8)((timestamp & 0x0f) | 0x10);
    uuid[8] = (u8)(((state->Sequence >> 8) & 0x3f) | 0x80);
    uuid[9] = (u8)state->Sequence;
    for (i = 0; i < sizeof(state->Node); ++i) uuid[10 + i] = state->Node[i];
    status = 0x40020056L;

unlock:
    (void)WK_XCHG(&state->Busy, 0);
    return status;
}

static s32 CDECL rAtoi(const u8 *s)
{
    u32 v = 0;
    int negative = 0;
    while (rIsSpace(*s)) ++s;
    if (*s == '-' || *s == '+') negative = *s++ == '-';
    while (rIsDigit(*s)) v = v * 10 + (u32)(*s++ - '0');
    return (s32)(negative ? 0 - v : v);
}

static u8 *CDECL rItoa(int value, u8 *out, int radix)
{
    u8 digits[33];
    u32 v = (u32)value, n = 0, i = 0;
    if (radix < 2 || radix > 36) { *out = 0; return out; }
    if (radix == 10 && value < 0) { out[i++] = '-'; v = 0 - v; }
    do {
        u32 d = v % (u32)radix;
        digits[n++] = (u8)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (u32)radix;
    } while (v);
    while (n) out[i++] = digits[--n];
    out[i] = 0;
    return out;
}

/* The generator of Microsoft's C run time (its constants are the interface:
 * a seed gives the sequence a driver's author saw). */
static u32 randState = 1;
static void CDECL rSrand(unsigned seed) { randState = seed; }
static int CDECL rRand(void)
{
    randState = randState * 214013u + 2531011u;
    return (int)((randState >> 16) & 0x7fff);
}

/* Heap sort: no recursion and no memory, on a kernel stack. */
typedef int (CDECL *COMPARE)(const void *, const void *);
static void swapBytes(u8 *a, u8 *b, uptr n) { while (n--) { u8 t = *a; *a++ = *b; *b++ = t; } }
static void sift(u8 *base, uptr root, uptr count, uptr size, COMPARE compare)
{
    for (;;) {
        uptr child = root * 2 + 1;
        if (child >= count) return;
        if (child + 1 < count && compare(base + child * size, base + (child + 1) * size) < 0) ++child;
        if (compare(base + root * size, base + child * size) >= 0) return;
        swapBytes(base + root * size, base + child * size, size);
        root = child;
    }
}
static void CDECL rQsort(void *memory, uptr count, uptr size, COMPARE compare)
{
    u8 *base = memory;
    uptr i;
    if (count < 2 || !size) return;
    for (i = count / 2; i; --i) sift(base, i - 1, count, size, compare);
    for (i = count - 1; i; --i) {
        swapBytes(base, base + i * size, size);
        sift(base, 0, i, size, compare);
    }
}

/* ------------------------------------------------------------------ */
/* Formatting                                                          */
/* ------------------------------------------------------------------ */

#include "wdmfmt.h"

/* The stand-alone library has no platform converter. */
#if defined(WK_HOST_TEST) || (!defined(WK_HOST) && !defined(WK_VMM) && !defined(WK_W120))
#define WkFormatAnsiChar 0
#define WkFormatWideChar 0
#endif

static int narrowFormat(u8 *out, uptr size, const u8 *f, va_list args)
{
    WK_FMT_OUTPUT o = { out, 0, size, 0, WK_FMT_XP, WkFormatAnsiChar, 0 };
    WK_FMT_FORMAT g = { f, 0 };
    if (!out) return -1;
    wkFmtFormat(&o, g, args);
    return wkFmtFinish(&o);
}

static int wideFormat(u16 *out, uptr size, const u16 *f, va_list args)
{
    WK_FMT_OUTPUT o = { 0, out, size, 0, WK_FMT_XP, 0, WkFormatWideChar };
    WK_FMT_FORMAT g = { 0, f };
    if (!out) return -1;
    wkFmtFormat(&o, g, args);
    return wkFmtFinish(&o);
}

#define UNBOUNDED 0x3fffffffu
static int CDECL rVsnprintf(u8 *out, uptr size, const u8 *f, va_list args) { return narrowFormat(out, size, f, args); }
static int CDECL rVsprintf(u8 *out, const u8 *f, va_list args) { return narrowFormat(out, UNBOUNDED, f, args); }
static int CDECL rSnprintf(u8 *out, uptr size, const u8 *f, ...)
{ va_list a; int n; va_start(a, f); n = narrowFormat(out, size, f, a); va_end(a); return n; }
static int CDECL rVsnwprintf(u16 *out, uptr size, const u16 *f, va_list args) { return wideFormat(out, size, f, args); }
static int CDECL rSprintf(u8 *out, const u8 *f, ...)
{ va_list a; int n; va_start(a, f); n = narrowFormat(out, UNBOUNDED, f, a); va_end(a); return n; }
static int CDECL rSnwprintf(u16 *out, uptr size, const u16 *f, ...)
{ va_list a; int n; va_start(a, f); n = wideFormat(out, size, f, a); va_end(a); return n; }
static int CDECL rSwprintf(u16 *out, const u16 *f, ...)
{ va_list a; int n; va_start(a, f); n = wideFormat(out, UNBOUNDED, f, a); va_end(a); return n; }

/* ------------------------------------------------------------------ */
/* Rtl: integers                                                       */
/* ------------------------------------------------------------------ */

static u16 FAST rUshortSwap(u16 v) { return (u16)((v >> 8) | (v << 8)); }
static u32 swap32(u32 v) { return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24); }
static u32 FAST rUlongSwap(u32 v) { return swap32(v); }
static u64 FAST rUlonglongSwap(u64 v) { return ((u64)swap32((u32)v) << 32) | swap32((u32)(v >> 32)); }

static s64 STD rLongToLarge(s32 v) { return v; }
static s64 STD rUlongToLarge(u32 v) { return (s64)(u64)v; }
static s64 STD rExtendedMultiply(s64 a, s32 b) { return (s64)((u64)a * (u64)(s64)b); }

static s64 STD rExtendedDivide(s64 dividend, u32 divisor, u32 *remainder)
{
    u64 r, q = WhUnsignedDivRem((u64)dividend, divisor, &r);
    if (remainder) *remainder = (u32)r;
    return (s64)q;
}

/* The high 64 bits of |dividend| * magic, shifted right, the dividend's
 * sign put back (the DDK's RtlExtendedMagicDivide). */
static s64 STD rMagicDivide(s64 dividend, s64 magic, int shift)
{
    u64 n = dividend < 0 ? 0 - (u64)dividend : (u64)dividend, m = (u64)magic;
    u64 ll = (u64)(u32)n * (u32)m, lh = (u64)(u32)n * (u32)(m >> 32), hl = (u64)(u32)(n >> 32) * (u32)m;
    u64 hh = (u64)(u32)(n >> 32) * (u32)(m >> 32);
    u64 middle = (ll >> 32) + (u32)lh + (u32)hl;
    u64 q = hh + (lh >> 32) + (hl >> 32) + (middle >> 32);
    q >>= (u32)(u8)shift & 63;
    return (s64)(dividend < 0 ? 0 - q : q);
}

/* ------------------------------------------------------------------ */
/* Rtl: time, 100 ns units since 1 January 1601                        */
/* ------------------------------------------------------------------ */

typedef struct { short Year, Month, Day, Hour, Minute, Second, Milliseconds, Weekday; } RTL_TIME_FIELDS;
static const u16 daysBefore[13] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 };
static int leap(u32 y) { return !(y % 4) && (y % 100 || !(y % 400)); }
static u32 daysTo(u32 month, u32 year) { return (u32)daysBefore[month] + (u32)(month >= 2 && leap(year)); }
static u32 daysInYears(u32 y) { return y * 365 + y / 4 - y / 100 + y / 400; }   /* y whole years from 1601 */

static void STD rTimeToFields(const s64 *time, RTL_TIME_FIELDS *f)
{
    u64 r, days = WhUnsignedDivRem((u64)*time, WK_U64C(864000000000), &r);
    u32 ms = (u32)WhUnsignedDivRem(r, 10000, &r), d = (u32)days, y = d / 365, month;
    while (daysInYears(y) > d) --y;
    d -= daysInYears(y);
    y += 1601;
    for (month = 1; month < 12 && daysTo(month, y) <= d; ++month) ;
    f->Year = (short)y;
    f->Month = (short)month;
    f->Day = (short)(d - daysTo(month - 1, y) + 1);
    f->Hour = (short)(ms / 3600000);
    f->Minute = (short)(ms / 60000 % 60);
    f->Second = (short)(ms / 1000 % 60);
    f->Milliseconds = (short)(ms % 1000);
    f->Weekday = (short)(((u32)days + 1) % 7);     /* 1 January 1601 was a Monday */
}

static u8 STD rFieldsToTime(const RTL_TIME_FIELDS *f, s64 *time)
{
    u32 year = (u32)f->Year, month = (u32)f->Month, days, ms;
    if (f->Year < 1601 || f->Month < 1 || f->Month > 12 || f->Day < 1 ||
        (u32)f->Day > daysTo(month, year) - daysTo(month - 1, year) ||
        f->Hour < 0 || f->Hour > 23 || f->Minute < 0 || f->Minute > 59 ||
        f->Second < 0 || f->Second > 59 || f->Milliseconds < 0 || f->Milliseconds > 999) return 0;
    days = daysInYears(year - 1601) + daysTo(month - 1, year) + (u32)f->Day - 1;
    ms = (((u32)f->Hour * 60 + (u32)f->Minute) * 60 + (u32)f->Second) * 1000 + (u32)f->Milliseconds;
    *time = (s64)(((u64)days * 86400000u + ms) * 10000u);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Rtl: strings and GUIDs                                              */
/* ------------------------------------------------------------------ */

static u32 STD rAnsiToUnicodeSize(const RTL_ANSI *s) { return (s->Length + 1u) * 2; }
static u32 STD rUnicodeToAnsiSize(const RTL_WIDE *s) { return s->Length / 2u + 1; }

static const u8 guidOrder[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };

static s32 STD rStringFromGuid(const u8 *guid, RTL_WIDE *out)
{
    static const char hex[] = "0123456789abcdef";
    u16 *p;
    u32 i, n = 0;
    out->Length = 38 * 2;
    out->MaximumLength = 39 * 2;
    out->Buffer = p = WkRtlAllocate(out->MaximumLength);
    if (!p) return NO_MEMORY;
    p[n++] = '{';
    for (i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) p[n++] = '-';
        p[n++] = (u16)hex[guid[guidOrder[i]] >> 4];
        p[n++] = (u16)hex[guid[guidOrder[i]] & 15];
    }
    p[n++] = '}';
    p[n] = 0;
    return OK_STATUS;
}

static s32 STD rGuidFromString(const RTL_WIDE *s, u8 *guid)
{
    u8 bytes[16];
    u32 i, k, n = 1;
    if (s->Length != 38 * 2 || s->Buffer[0] != '{' || s->Buffer[37] != '}') return BAD_PARAMETER;
    for (i = 0; i < 16; ++i) {
        u32 v = 0;
        if ((i == 4 || i == 6 || i == 8 || i == 10) && s->Buffer[n++] != '-') return BAD_PARAMETER;
        for (k = 0; k < 2; ++k) {
            u16 c = s->Buffer[n++];
            if (!rIsXDigit(c)) return BAD_PARAMETER;
            v = v * 16 + (u32)(rIsDigit(c) ? c - '0' : asciiLower(c) - 'a' + 10);
        }
        bytes[guidOrder[i]] = (u8)v;
    }
    copyBytes(guid, bytes, 16);
    return OK_STATUS;
}

/* RtlInt64ToUnicodeString: the digits of the number in base 2, 8, 10 or 16
 * (0 is 10), upper case, always terminated: the buffer must hold the digits
 * and the terminating WCHAR, else STATUS_BUFFER_OVERFLOW, as the NT host's
 * version of this name (host/hkernel2.c) answers. */
static s32 STD rInt64ToUnicode(u64 value, u32 base, RTL_WIDE *out)
{
    u16 digits[64];
    u32 n = 0, i;
    if (!base) base = 10;
    if (base != 2 && base != 8 && base != 10 && base != 16) return BAD_PARAMETER;
    do {
        u64 r;
        value = WhUnsignedDivRem(value, base, &r);
        digits[n++] = (u16)(r < 10 ? '0' + (u32)r : 'A' + (u32)r - 10);
    } while (value);
    if ((n + 1) * 2 > out->MaximumLength) return (s32)0x80000005L;
    for (i = 0; i < n; ++i) out->Buffer[i] = digits[n - 1 - i];
    out->Length = (u16)(n * 2);
    out->Buffer[n] = 0;
    return OK_STATUS;
}

/* RtlHashUnicodeString: algorithm 0 (the default) and 1 are the one
 * multiplier, 65599, of the DDK; the case-insensitive form hashes the upper
 * case of each character. */
static s32 hashUnicode(const RTL_WIDE *s, u32 algorithm, u32 *hash, UPPERCASE_WCHAR fold)
{
    u32 h = 0, i;
    if (!s || !hash) return BAD_PARAMETER;
    *hash = 0;
    if (algorithm > 1) return BAD_PARAMETER;
    for (i = 0; i < s->Length / 2u; ++i) {
        u16 c = s->Buffer[i];
        h = h * 65599u + (fold ? fold(c) : c);
    }
    *hash = h;
    return OK_STATUS;
}

static s32 STD rHashUnicode(const RTL_WIDE *s, u8 insensitive, u32 algorithm, u32 *hash)
{
    return hashUnicode(s, algorithm, hash, insensitive ? rXpUpcaseChar : 0);
}

static s32 STD r95HashUnicode(const RTL_WIDE *s, u8 insensitive, u32 algorithm, u32 *hash)
{
    if (s && hash) *hash = 0;
    return hashUnicode(s, algorithm, hash, insensitive ? r95UpcaseChar : 0);
}

/* The S-list of the DDK's fast names: the lock is one of this file's own,
 * since the caller has none. */
static volatile uptr sListLock;
static RTL_SINGLE *FAST rInterlockedPopSList(RTL_SLIST *head) { return rPopSList(head, (uptr *)&sListLock); }
static RTL_SINGLE *FAST rInterlockedPushSList(RTL_SLIST *head, RTL_SINGLE *entry)
{
    return rPushSList(head, entry, (uptr *)&sListLock);
}

/* The three security descriptor routines that are exact and need no
 * validation of what they are given: SECURITY_DESCRIPTOR,
 * SECURITY_DESCRIPTOR_RELATIVE, SID and ACL as the Windows 2000 DDK's
 * ntddk.h lays them out (facts only), the sizes rounded as ReactOS 0.4.16's
 * rtl/sd.c reads NT's (facts only). An absolute descriptor holds pointers, a
 * self-relative one (SE_SELF_RELATIVE) offsets from its start, 0 for none;
 * a DACL or SACL counts only where its PRESENT bit is set. */
#define SD_REVISION 1
#define SE_DACL_PRESENT 0x0004
#define SE_DACL_DEFAULTED 0x0008
#define SE_SACL_PRESENT 0x0010
#define SE_SELF_RELATIVE 0x8000
#define UNKNOWN_REVISION ((s32)0xc0000058)
#define BAD_DESCRIPTOR ((s32)0xc0000079)
typedef struct { u8 Revision, Sbz1; u16 Control; void *Owner, *Group, *Sacl, *Dacl; } SD_ABSOLUTE;
typedef struct { u8 Revision, Sbz1; u16 Control; u32 Owner, Group, Sacl, Dacl; } SD_RELATIVE;
typedef struct { u8 AclRevision, Sbz1; u16 AclSize, AceCount, Sbz2; } SD_ACL;

static s32 STD rCreateSecurityDescriptor(SD_ABSOLUTE *sd, u32 revision)
{
    if (revision != SD_REVISION) return UNKNOWN_REVISION;
    {
        u8 *b = (u8 *)sd;
        uptr i;
        for (i = 0; i < sizeof(*sd); ++i) b[i] = 0;
    }
    sd->Revision = SD_REVISION;
    return OK_STATUS;
}

/* The part a descriptor names, or NULL: what sits at the offset or pointer. */
static const u8 *sdPart(const void *sd, unsigned which)
{
    const SD_ABSOLUTE *a = sd;
    if (a->Control & SE_SELF_RELATIVE) {
        const SD_RELATIVE *r = sd;
        u32 offset = which == 0 ? r->Owner : which == 1 ? r->Group : which == 2 ? r->Sacl : r->Dacl;
        return offset ? (const u8 *)sd + offset : (const u8 *)0;
    }
    return (const u8 *)(which == 0 ? a->Owner : which == 1 ? a->Group : which == 2 ? a->Sacl : a->Dacl);
}

static u32 roundLong(u32 n) { return (n + 3) & ~3u; }

static u32 STD rLengthSecurityDescriptor(const void *sd)
{
    const SD_ABSOLUTE *a = sd;
    const u8 *p;
    u32 length = (a->Control & SE_SELF_RELATIVE) ? (u32)sizeof(SD_RELATIVE) : (u32)sizeof(SD_ABSOLUTE);
    if ((p = sdPart(sd, 0)) != 0) length += roundLong(8 + 4u * p[1]);    /* a SID: 8 bytes and its sub-authorities */
    if ((p = sdPart(sd, 1)) != 0) length += roundLong(8 + 4u * p[1]);
    if ((a->Control & SE_DACL_PRESENT) && (p = sdPart(sd, 3)) != 0) length += roundLong(((const SD_ACL *)p)->AclSize);
    if ((a->Control & SE_SACL_PRESENT) && (p = sdPart(sd, 2)) != 0) length += roundLong(((const SD_ACL *)p)->AclSize);
    return length;
}

static s32 STD rSetDaclSecurityDescriptor(SD_ABSOLUTE *sd, u8 present, void *dacl, u8 defaulted)
{
    if (sd->Revision != SD_REVISION) return UNKNOWN_REVISION;
    if (sd->Control & SE_SELF_RELATIVE) return BAD_DESCRIPTOR;
    if (!present) {
        sd->Control = (u16)(sd->Control & ~SE_DACL_PRESENT);
        return OK_STATUS;
    }
    sd->Dacl = dacl;
    sd->Control = (u16)((sd->Control | SE_DACL_PRESENT) & ~SE_DACL_DEFAULTED);
    if (defaulted) sd->Control = (u16)(sd->Control | SE_DACL_DEFAULTED);
    return OK_STATUS;
}

/* RtlValidSecurityDescriptor and RtlValidRelativeSecurityDescriptor
 * (question 434), over the layouts of the Windows 2000 DDK's winnt.h (SID,
 * 2965 and 2966; the ACL revisions, 3205 to 3209; ACE_HEADER, 3240; the ACE
 * types, 3252 to 3270; the object ACE's flags, 3410 and 3411), facts only.
 * As XP SP3 x86's RtlValidAcl (RVA 0xa1164) does, the SIDs of ACE types 0
 * to 8 are checked and any other type, XP's callback ACEs included, is
 * taken unread once it fits the ACL: the known ACEs have a SID at 8,
 * the compound ACE has SIDs starting at 12 in a revision 3 ACL or later,
 * and the object ACEs have a SID after the GUIDs their flags name, with
 * the reserved object flags ignored, as XP's do. A DACL or SACL
 * the caller requires must be present (a present null one satisfies it).
 * Each field is read once into a local, so that a descriptor another
 * processor changes during the call cannot pass one test and fail the next
 * unseen; parts are bounded by the address space, and by the descriptor's
 * length when the caller supplies one. Before a field is read its bytes are
 * checked readable where the backend gives a page check (see
 * WkRtlSetDescriptorPageCheck); elsewhere the read is guarded (95 with
 * WINWDM's range, the NT host) or, where neither is available, direct, as
 * before. */
#define V_SID_REVISION 1
#define V_SID_MAX_SUB_AUTHORITIES 15
#define V_MIN_ACL_REVISION 2
#define V_MAX_ACL_REVISION 4
#define V_ACL_REVISION3 3
#define V_ACL_REVISION4 4
#define V_ACE_MAX_MS_V2 3
#define V_ACE_COMPOUND 4
#define V_ACE_MIN_MS_OBJECT 5
#define V_ACE_MAX_MS_OBJECT 8
#define V_ACE_OBJECT_TYPE_PRESENT 1
#define V_ACE_INHERITED_OBJECT_TYPE_PRESENT 2
#define V_OWNER_INFORMATION 1
#define V_GROUP_INFORMATION 2
#define V_SID_HEADER 8          /* SID: Revision, SubAuthorityCount, IdentifierAuthority */
#define V_ACL_HEADER 8          /* ACL: AclRevision, Sbz1, AclSize, AceCount, Sbz2 */
#define V_ACE_HEADER 4          /* ACE_HEADER: AceType, AceFlags, AceSize */
#define V_SID_MINIMUM 12        /* sizeof(SID): one sub-authority */
#define V_KNOWN_OBJECT_ACE 16   /* header, Mask, Flags, SidStart */

#if defined(WK_SD_READ_TEST)
/* The host test counts each field read to show each is read once. */
extern void WkSdTestRead(const volatile void *field);
#define VREAD(field) (WkSdTestRead(&(field)), (field))
#else
#define VREAD(field) (field)
#endif

static WK_RTL_DESCRIPTOR_PAGE descriptorPage;

void WkRtlSetDescriptorPageCheck(WK_RTL_DESCRIPTOR_PAGE check) { descriptorPage = check; }

/* Whether length bytes at address may be read: inside the address space,
 * and every 4 KB page they touch, first to last (no page skipped), passing
 * the backend's check where it has one. A page number, not an address, is
 * what the check takes (the VMM's _CopyPageTable and _PageCheckLinRange
 * take linear page numbers, Windows 98 DDK VMM.H). */
static int descriptorReadable(const volatile void *address, u32 length)
{
    uptr first = (uptr)address, last;
    if (!first || !length || length - 1 > ~(uptr)0 - first) return 0;
    if (!descriptorPage) return 1;
    last = (first + length - 1) >> 12;
    for (first >>= 12; first <= last; ++first)
        if (!descriptorPage((unsigned long)first)) return 0;
    return 1;
}

static u16 rd16(const volatile u8 *p)
{
    u8 lo = VREAD(p[0]), hi = VREAD(p[1]);
    return (u16)(lo | hi << 8);
}

static u32 rd32(const volatile u8 *p)
{
    u32 lo = rd16(p), hi = rd16(p + 2);
    return lo | (hi << 16);
}

/* A SID in room bytes: its revision (the low nibble for an owner or group
 * in RtlValidSecurityDescriptor, exact elsewhere), its count of at most 15, its whole
 * length inside room. The header is checked readable first and then the
 * whole SID, so that a SID whose header or sub-authorities lie on a page
 * that cannot be read is refused rather than read. */
static u32 validSidLength(const volatile u8 *sid, u32 room, int exactRevision)
{
    u8 revision, count;
    u32 length;
    if (room < V_SID_HEADER || !descriptorReadable(sid, V_SID_HEADER)) return 0;
    revision = VREAD(sid[0]);
    count = VREAD(sid[1]);
    if (!exactRevision) revision &= 0xf;
    if (revision != V_SID_REVISION || count > V_SID_MAX_SUB_AUTHORITIES) return 0;
    length = V_SID_HEADER + 4u * count;
    return length <= room && descriptorReadable(sid, length) ? length : 0;
}

static int aceSid(const volatile u8 *ace, u32 size, u32 offset)
{
    return offset <= size && validSidLength(ace + offset, size - offset, 1) != 0;
}

static int validAcl(const volatile u8 *acl, u32 room, int strict)
{
    u8 revision;
    u32 size, count, i, at = V_ACL_HEADER;
    if (room < V_ACL_HEADER || !descriptorReadable(acl, V_ACL_HEADER)) return 0;
    revision = VREAD(acl[0]);
    size = rd16(acl + 2);
    count = rd16(acl + 4);
    if (revision < V_MIN_ACL_REVISION || revision > V_MAX_ACL_REVISION) return 0;
    if ((strict ? (size & 1) : ((uptr)acl & 1)) || size < V_ACL_HEADER || size > room) return 0;
    if (strict && count > (size - V_ACL_HEADER) / V_ACE_HEADER) return 0;
    for (i = 0; i < count; ++i) {
        const volatile u8 *ace;
        u8 type;
        u32 aceSize, sidOffset;
        if (size - at <= V_ACE_HEADER) return 0;
        ace = acl + at;
        if (!descriptorReadable(ace, V_ACE_HEADER)) return 0;
        type = VREAD(ace[0]);
        aceSize = rd16(ace + 2);
        if ((strict ? (aceSize < V_ACE_HEADER || (aceSize & 1)) : ((uptr)ace & 1)) ||
            aceSize > size - at) return 0;
        if (strict && (aceSize & 3)) return 0;
        if (type <= V_ACE_MAX_MS_V2) {
            if ((aceSize & 3) || !aceSid(ace, aceSize, 8)) return 0;
        } else if (type == V_ACE_COMPOUND) {
            u32 server;
            /* XP SP3 x86 ACL validator, RVA 0x1258d4: impersonation
             * type 1, server SID at 12 followed by the client SID.
             * XP reserves sizeof(SID) for the client before reading it. */
            if (revision < V_ACL_REVISION3 || (aceSize & 3) || aceSize < 32 ||
                !descriptorReadable(ace + 8, 2) || rd16(ace + 8) != 1) return 0;
            server = validSidLength(ace + 12, aceSize - 12, 1);
            if (!server || aceSize - 12 - server < V_SID_MINIMUM ||
                !aceSid(ace, aceSize, 12 + server)) return 0;
        } else if (type >= V_ACE_MIN_MS_OBJECT && type <= V_ACE_MAX_MS_OBJECT) {
            u32 flags;
            if (revision < V_ACL_REVISION4 || (aceSize & 3) || aceSize < V_KNOWN_OBJECT_ACE) return 0;
            if (!descriptorReadable(ace + 8, 4)) return 0;
            flags = rd32(ace + 8);
            /* XP SP3 x86 ACL validator, RVA 0x1259a0: only bits 0 and 1 affect the SID offset. */
            sidOffset = 12;
            if (flags & V_ACE_OBJECT_TYPE_PRESENT) sidOffset += 16;
            if (flags & V_ACE_INHERITED_OBJECT_TYPE_PRESENT) sidOffset += 16;
            if (aceSize < sidOffset + V_SID_MINIMUM) return 0;
            if (!aceSid(ace, aceSize, sidOffset)) return 0;
        }
        at += aceSize;
    }
    return 1;
}

/* The bytes from input to the end of the address space, at most 4 GB - 1. */
static u32 addressRoom(const volatile void *input)
{
    uptr remaining = ~(uptr)0 - (uptr)input;
    return remaining >= ~(u32)0 ? ~(u32)0 : (u32)remaining + 1;
}

/* A part's offset in a self-relative descriptor of length bytes: past the
 * header, inside the buffer with minimum bytes after it, 4-byte aligned;
 * the bytes from it to the end. 0 when refused. */
static u32 relativeRoom(u32 offset, u32 length, u32 minimum)
{
    if (offset < sizeof(SD_RELATIVE) || offset >= length) return 0;
    if ((offset & 3) || length - offset < minimum) return 0;
    return length - offset;
}

static int validRelativeSid(const volatile u8 *base, u32 offset, u32 length, u32 minimum, int exactSid)
{
    u32 room = relativeRoom(offset, length, minimum);
    return room && validSidLength(base + offset, room, exactSid);
}

static int validRelativeAcl(const volatile u8 *base, u32 offset, u32 length, int strict)
{
    u32 room = relativeRoom(offset, length, V_ACL_HEADER);
    return room && validAcl(base + offset, room, strict);
}

static u8 validRelativeParts(const volatile u8 *base, u32 length, u32 required,
                             u16 control, u32 minimum, int strict, int exactSid)
{
    const volatile SD_RELATIVE *r = (const volatile SD_RELATIVE *)base;
    u32 owner, group, dacl, sacl;
    if (!descriptorReadable(&r->Owner, 2 * sizeof(r->Owner))) return 0;
    if ((control & SE_DACL_PRESENT) && !descriptorReadable(&r->Dacl, sizeof(r->Dacl))) return 0;
    if ((control & SE_SACL_PRESENT) && !descriptorReadable(&r->Sacl, sizeof(r->Sacl))) return 0;
    owner = VREAD(r->Owner);
    group = VREAD(r->Group);
    dacl = (control & SE_DACL_PRESENT) ? VREAD(r->Dacl) : 0;
    sacl = (control & SE_SACL_PRESENT) ? VREAD(r->Sacl) : 0;
    if (owner ? !validRelativeSid(base, owner, length, minimum, exactSid) :
                (required & V_OWNER_INFORMATION) != 0) return 0;
    if (group ? (group != owner && !validRelativeSid(base, group, length, minimum, exactSid)) :
                (required & V_GROUP_INFORMATION) != 0) return 0;
    /* XP SP3 x86 RtlValidRelativeSecurityDescriptor (RVA 0xffa3b)
     * tests RequiredInformation only for owner and group. */
    if (dacl && !validRelativeAcl(base, dacl, length, strict)) return 0;
    if (sacl && sacl != dacl && !validRelativeAcl(base, sacl, length, strict)) return 0;
    return 1;
}

/* What a descriptor's Owner, Group, Sacl or Dacl names, the ACLs only where
 * their PRESENT bit is set; a self-relative descriptor bounded by the
 * address space, as it carries no length here. */
static u8 validSecurityDescriptor(const void *sd)
{
    const volatile SD_ABSOLUTE *a = sd;
    const volatile u8 *owner, *group, *dacl, *sacl;
    u32 room = addressRoom(sd);
    u16 control;
    if (room < sizeof(SD_RELATIVE) || !descriptorReadable(sd, 4) || VREAD(a->Revision) != SD_REVISION) return 0;
    control = VREAD(a->Control);
    if (control & SE_SELF_RELATIVE) {
        const volatile SD_RELATIVE *r = sd;
        const volatile u8 *base = sd;
        uptr lastOffset = ~(uptr)0 - (uptr)sd;
        u32 ownerOffset, groupOffset, daclOffset, saclOffset;
        if (!descriptorReadable(&r->Owner, 2 * sizeof(r->Owner))) return 0;
        if ((control & SE_DACL_PRESENT) && !descriptorReadable(&r->Dacl, sizeof(r->Dacl))) return 0;
        if ((control & SE_SACL_PRESENT) && !descriptorReadable(&r->Sacl, sizeof(r->Sacl))) return 0;
        ownerOffset = VREAD(r->Owner);
        groupOffset = VREAD(r->Group);
        daclOffset = (control & SE_DACL_PRESENT) ? VREAD(r->Dacl) : 0;
        saclOffset = (control & SE_SACL_PRESENT) ? VREAD(r->Sacl) : 0;
        /* XP adds each offset to the base with no carry check; an offset that would wrap past the end of the address space is refused here rather than read. */
        if (ownerOffset > lastOffset || groupOffset > lastOffset ||
            daclOffset > lastOffset || saclOffset > lastOffset) return 0;
        owner = ownerOffset ? base + ownerOffset : 0;
        group = groupOffset ? base + groupOffset : 0;
        dacl = daclOffset ? base + daclOffset : 0;
        sacl = saclOffset ? base + saclOffset : 0;
    } else {
        if (room < sizeof(*a) || !descriptorReadable(&a->Owner, 2 * sizeof(a->Owner))) return 0;
        if ((control & SE_DACL_PRESENT) && !descriptorReadable(&a->Dacl, sizeof(a->Dacl))) return 0;
        if ((control & SE_SACL_PRESENT) && !descriptorReadable(&a->Sacl, sizeof(a->Sacl))) return 0;
        owner = VREAD(a->Owner);
        group = VREAD(a->Group);
        dacl = (control & SE_DACL_PRESENT) ? VREAD(a->Dacl) : 0;
        sacl = (control & SE_SACL_PRESENT) ? VREAD(a->Sacl) : 0;
    }
    if (owner && !validSidLength(owner, addressRoom(owner), 0)) return 0;
    if (group && group != owner && !validSidLength(group, addressRoom(group), 0)) return 0;
    if (dacl && !validAcl(dacl, addressRoom(dacl), 0)) return 0;
    if (sacl && sacl != dacl && !validAcl(sacl, addressRoom(sacl), 0)) return 0;
    return 1;
}

#ifdef WK_SD_GUARD_TEST
void WkSdTestGuard(void);
#endif

#if defined(WK_VMM) && (defined(_MSC_VER) || defined(WK_SD_GUARD_TEST))
#ifdef WK_SD_GUARD_TEST
int WkSehNarrowed(void);
int WkSehActive(void);
#endif
unsigned long WkPlat31VmmVersion(void);
/* Entry thunks normally set FS, but the fault dispatcher can only use
 * the chain if the live selector is still WINWDM's, and only VMM 4.00
 * delivers faults to it (vxd_fault.c, WkFaultHooksSupported): on the
 * 98 family's VMM the range and selector can be live without the hooks,
 * and the validators then read directly. */
#define V_HAS_SEH (WkPlat31VmmVersion() == 0x0400 && WkSehNarrowed() && WkSehActive())
#elif defined(WK_HOST) && (defined(_MSC_VER) || defined(WK_SD_GUARD_TEST))
/* NT 3.1 to 4.0 deliver a fault to the host image's own frame, as its
 * other __try blocks (hbus.c, hkernel.c) take it. */
#define V_HAS_SEH 1
#endif

#if defined(V_HAS_SEH) && (defined(_MSC_VER) || defined(WK_SD_GUARD_TEST))
#define V_GUARDED
/* MSVC installs the frame at function entry. Only enter these functions
 * on systems that can deliver the fault to it. */
static u8 guardedSecurityDescriptor(const void *sd)
{
#ifdef WK_SD_GUARD_TEST
    WkSdTestGuard();
    return validSecurityDescriptor(sd);
#else
    __try {
        return validSecurityDescriptor(sd);
    } __except (1) {
        return 0;
    }
#endif
}

#endif

static u8 STD rValidSecurityDescriptor(const void *sd)
{
#ifdef V_GUARDED
    if (V_HAS_SEH) return guardedSecurityDescriptor(sd);
#endif
    return validSecurityDescriptor(sd);
}

static u8 validRelative(const void *input, u32 length, u32 required, int strict)
{
    const volatile SD_RELATIVE *r = input;
    u16 control;
    if (!input || length < sizeof(*r) || length > addressRoom(input) || !descriptorReadable(input, 4)) return 0;
    if (VREAD(r->Revision) != SD_REVISION) return 0;
    control = VREAD(r->Control);
    if (!(control & SE_SELF_RELATIVE)) return 0;
    return validRelativeParts(input, length, required, control, strict ? V_SID_HEADER : V_SID_MINIMUM, strict, 1);
}

#ifdef V_GUARDED
static u8 guardedRelative(const void *input, u32 length, u32 required, int strict)
{
#ifdef WK_SD_GUARD_TEST
    WkSdTestGuard();
    return validRelative(input, length, required, strict);
#else
    __try {
        return validRelative(input, length, required, strict);
    } __except (1) {
        return 0;
    }
#endif
}
#endif

static u8 checkedRelative(const void *input, u32 length, u32 required, int strict)
{
#ifdef V_GUARDED
    if (V_HAS_SEH) return guardedRelative(input, length, required, strict);
#endif
    return validRelative(input, length, required, strict);
}

static u8 STD rValidRelativeSecurityDescriptor(const void *input, u32 length, u32 required)
{
    return checkedRelative(input, length, required, 0);
}

int WkRtlValidCapturedSecurity(const void *descriptor, u32 length)
{
    return validRelative(descriptor, length, 0, 1);
}

/* SeValidSecurityDescriptor's input is a bounded, system-buffered
 * self-relative descriptor with an owner (XP DDK ntddk.h:14783 and the
 * documented SeValidSecurityDescriptor contract). No access decision is
 * made here. */
static u8 STD seValidSecurityDescriptor(u32 length, const void *input)
{
    if (!input || ((uptr)input & 3)) return 0;
    return checkedRelative(input, length, V_OWNER_INFORMATION, 1);
}

static int CDECL rPureCall(void) { WkRtlPureCall(); return 0; }

/* ------------------------------------------------------------------ */

static const WK_RTL_EXPORT WkRtlXpApproximateExports[] = {
    { "RtlCompareString", (void *)rCompareString },
    { "RtlEqualString", (void *)rEqualString },
    { "RtlPrefixUnicodeString", (void *)rPrefixUnicode },
    { "RtlUpcaseUnicodeChar", (void *)rXpUpcaseChar },
    { "RtlUpcaseUnicodeString", (void *)rXpUpcaseString },
    { "RtlUpperChar", (void *)rUpperChar },
    { "RtlUpperString", (void *)rUpperString },
    { 0, 0 }
};

void *WkRtlXpUnicodeLookup(const char *name)
{
    if (!nICmp((const u8 *)name, (const u8 *)"RtlCompareUnicodeString")) return (void *)rXpCompareUnicode;
    if (!nICmp((const u8 *)name, (const u8 *)"RtlEqualUnicodeString")) return (void *)rXpEqualUnicode;
    if (!nICmp((const u8 *)name, (const u8 *)"RtlUpcaseUnicodeChar")) return (void *)rXpUpcaseChar;
    if (!nICmp((const u8 *)name, (const u8 *)"RtlUpcaseUnicodeString")) return (void *)rXpUpcaseString;
    return 0;
}

void *WkRtlXpApproximateLookup(const char *name, int optedIn)
{
    const WK_RTL_EXPORT *entry;
    if (!optedIn) return 0;
    for (entry = WkRtlXpApproximateExports; entry->Name; ++entry)
        if (!nICmp((const u8 *)name, (const u8 *)entry->Name)) return entry->Address;
    return 0;
}

void *WkRtl95UnicodeLookup(const char *name, int optedIn)
{
    const u8 *api = (const u8 *)name;
    if (!nICmp(api, (const u8 *)"RtlCompareUnicodeString")) return (void *)r95CompareUnicode;
    if (!nICmp(api, (const u8 *)"RtlEqualUnicodeString")) return (void *)r95EqualUnicode;
    if (!nICmp(api, (const u8 *)"RtlHashUnicodeString")) return (void *)r95HashUnicode;
    if (!nICmp(api, (const u8 *)"RtlUpcaseUnicodeChar")) return (void *)r95UpcaseChar;
    if (!nICmp(api, (const u8 *)"RtlUpcaseUnicodeString")) return (void *)r95UpcaseString;
    if (optedIn && !nICmp(api, (const u8 *)"RtlPrefixUnicodeString"))
        return (void *)r95PrefixUnicode;
    return 0;
}

const WK_RTL_EXPORT WkRtlExports[] = {
    { "RtlCharToInteger", (void *)rCharToInteger },
    { "RtlCopyString", (void *)rCopyString },
    { "RtlLargeIntegerNegate", (void *)rLargeIntegerNegate },
    { "ExfInterlockedAddUlong", (void *)rAddUlong },
    { "Exfi386InterlockedExchangeUlong", (void *)rExchangeUlong },
    { "ExInterlockedAddLargeInteger", (void *)rAddLargeInteger },
    { "ExInterlockedAddLargeStatistic", (void *)rAddLargeStatistic },
    { "ExInterlockedCompareExchange64", (void *)rCompareExchange64 },
    { "ExfInterlockedPopEntryList", (void *)rPopEntryList },
    { "ExfInterlockedPushEntryList", (void *)rPushEntryList },
    { "ExInterlockedPopEntrySList", (void *)rPopSList },
    { "ExInterlockedPushEntrySList", (void *)rPushSList },
    { "InterlockedPopEntrySList", (void *)rInterlockedPopSList },
    { "InterlockedPushEntrySList", (void *)rInterlockedPushSList },
    { "RtlInt64ToUnicodeString", (void *)rInt64ToUnicode },
    { "RtlHashUnicodeString", (void *)rHashUnicode },
    { "RtlCreateSecurityDescriptor", (void *)rCreateSecurityDescriptor },
    { "RtlLengthSecurityDescriptor", (void *)rLengthSecurityDescriptor },
    { "RtlSetDaclSecurityDescriptor", (void *)rSetDaclSecurityDescriptor },
    { "RtlValidSecurityDescriptor", (void *)rValidSecurityDescriptor },
    { "SeValidSecurityDescriptor", (void *)seValidSecurityDescriptor },
    { "RtlValidRelativeSecurityDescriptor", (void *)rValidRelativeSecurityDescriptor },
    { "ExfInterlockedInsertHeadList", (void *)rInsertHeadList },
    { "ExfInterlockedInsertTailList", (void *)rInsertTailList },
    { "ExfInterlockedRemoveHeadList", (void *)rRemoveHeadList },
    { "isdigit", (void *)rIsDigit },
    { "islower", (void *)rIsLower },
    { "isupper", (void *)rIsUpper },
    { "isprint", (void *)rIsPrint },
    { "isspace", (void *)rIsSpace },
    { "isxdigit", (void *)rIsXDigit },
    { "tolower", (void *)rToLower },
    { "toupper", (void *)rToUpper },
    { "towlower", (void *)rToWLower },
    { "towupper", (void *)rToWUpper },
    { "strlen", (void *)nLen },
    { "strcpy", (void *)nCpy },
    { "strcat", (void *)nCat },
    { "strncpy", (void *)nNCpy },
    { "strncat", (void *)nNCat },
    { "strcmp", (void *)nCmp },
    { "strncmp", (void *)nNCmp },
    { "_stricmp", (void *)nICmp },
    { "_strnicmp", (void *)nNICmp },
    { "strchr", (void *)rStrChr },
    { "strrchr", (void *)rStrRChr },
    { "strspn", (void *)nSpn },
    { "strstr", (void *)nStr },
    { "_strrev", (void *)nRev },
    { "_strlwr", (void *)nLwr },
    { "_strupr", (void *)nUpr },
    { "_strset", (void *)rStrSet },
    { "_strnset", (void *)rStrNSet },
    { "wcslen", (void *)wLen },
    { "wcscpy", (void *)wCpy },
    { "wcscat", (void *)wCat },
    { "wcsncpy", (void *)wNCpy },
    { "wcsncat", (void *)wNCat },
    { "wcscmp", (void *)wCmp },
    { "wcsncmp", (void *)wNCmp },
    { "_wcsicmp", (void *)wICmp },
    { "_wcsnicmp", (void *)wNICmp },
    { "wcschr", (void *)rWcsChr },
    { "wcsrchr", (void *)rWcsRChr },
    { "wcsspn", (void *)wSpn },
    { "wcscspn", (void *)rWcsCSpn },
    { "wcsstr", (void *)wStr },
    { "_wcsrev", (void *)wRev },
    { "_wcslwr", (void *)wLwr },
    { "_wcsupr", (void *)wUpr },
    { "_wcsnset", (void *)rWcsNSet },
    { "memchr", (void *)rMemChr },
    { "mbstowcs", (void *)rMbsToWcs },
    { "wcstombs", (void *)rWcsToMbs },
    { "mbtowc", (void *)rMbToWc },
    { "wctomb", (void *)rWcToMb },
    { "atoi", (void *)rAtoi },
    { "atol", (void *)rAtoi },
    { "_itoa", (void *)rItoa },
    { "rand", (void *)rRand },
    { "srand", (void *)rSrand },
    { "qsort", (void *)rQsort },
    { "sprintf", (void *)rSprintf },
    { "_snprintf", (void *)rSnprintf },
    { "vsprintf", (void *)rVsprintf },
    { "_vsnprintf", (void *)rVsnprintf },
    { "swprintf", (void *)rSwprintf },
    { "_vsnwprintf", (void *)rVsnwprintf },
    { "_snwprintf", (void *)rSnwprintf },
    { "RtlCopyMemory", (void *)rRtlCopyMemory },
    { "RtlUshortByteSwap", (void *)rUshortSwap },
    { "RtlUlongByteSwap", (void *)rUlongSwap },
    { "RtlUlonglongByteSwap", (void *)rUlonglongSwap },
    { "RtlConvertLongToLargeInteger", (void *)rLongToLarge },
    { "RtlConvertUlongToLargeInteger", (void *)rUlongToLarge },
    { "RtlExtendedIntegerMultiply", (void *)rExtendedMultiply },
    { "RtlExtendedLargeIntegerDivide", (void *)rExtendedDivide },
    { "RtlExtendedMagicDivide", (void *)rMagicDivide },
    { "RtlTimeToTimeFields", (void *)rTimeToFields },
    { "RtlTimeFieldsToTime", (void *)rFieldsToTime },
    { "RtlxAnsiStringToUnicodeSize", (void *)rAnsiToUnicodeSize },
    { "RtlxUnicodeStringToAnsiSize", (void *)rUnicodeToAnsiSize },
    { "RtlStringFromGUID", (void *)rStringFromGuid },
    { "RtlGUIDFromString", (void *)rGuidFromString },
    { "_purecall", (void *)rPureCall },
    { 0, 0 }
};
