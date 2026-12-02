/* The portable WDM run-time routines: see wdmrtl.h and design record 0005,
 * section 3.2. Freestanding, with types of its own, so that the same text
 * builds for both backends and for the host test (src/qa/wdmrtl_test.c).
 *
 * Characters: the routines that take or give both kinds of string know
 * ASCII only, the rule of the VMM backend's registry boundary (vxd_reg.c);
 * a character above 7Fh is refused, never guessed. The case routines of the
 * C run time fold A to Z only, as the "C" locale does; towupper and towlower
 * also fold Latin-1, as RtlUpcaseUnicodeChar does on the VMM backend.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include "wdmrtl.h"
#include "wkcc.h"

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
 * NT kernel. Nothing here needs more than an i386. */
static uptr lockEnter(volatile uptr *lock)
{
    uptr flags = 0;
#if defined(__i386__)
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
#if defined(__i386__)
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

static u16 CDECL rToWLower(u16 c)
{
    if (c >= 0xc0 && c <= 0xde && c != 0xd7) return (u16)(c + 32);
    if (c == 0x178) return 0xff;
    return c >= 'A' && c <= 'Z' ? (u16)(c + 32) : c;
}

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

static char STD rUpperChar(char c)
{
    return (char)rToUpper((u8)c);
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
        if (ignoreCase) {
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
    return rToWUpper(c);
}

static u8 STD rPrefixUnicode(const RTL_WIDE *prefix, const RTL_WIDE *string, u8 ignoreCase)
{
    u16 i;
    if (prefix->Length > string->Length) return 0;
    for (i = 0; i < prefix->Length / sizeof(u16); ++i) {
        u16 x = prefix->Buffer[i], y = string->Buffer[i];
        if (ignoreCase) {
            x = rXpUpcaseChar(x);
            y = rXpUpcaseChar(y);
        }
        if (x != y) return 0;
    }
    return 1;
}

/* XP allocates exactly the counted bytes and processes only whole WCHARs. */
static s32 STD rXpUpcaseString(RTL_WIDE *target, const RTL_WIDE *source, u8 allocate)
{
    u16 i, length = source->Length;
    if (allocate) {
        target->MaximumLength = length;
        target->Buffer = WkRtlAllocate(length);
        if (!target->Buffer) return NO_MEMORY;
    } else if (length > target->MaximumLength) {
        return (s32)0x80000005;
    }
    for (i = 0; i < length / sizeof(u16); ++i)
        target->Buffer[i] = rXpUpcaseChar(source->Buffer[i]);
    target->Length = length;
    return OK_STATUS;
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
    u32 value = 0, digit;
    int negative;
    if (base && base != 2 && base != 8 && base != 10 && base != 16)
        return BAD_PARAMETER;
    while (*text && (signed char)*text <= ' ') ++text;
    negative = *text == '-';
    if (negative || *text == '+') ++text;
    if (!base) {
        base = 10;
        if (*text == '0') {
            switch (text[1]) {
            case 'b': base = 2; break;
            case 'o': base = 8; break;
            case 'x': base = 16; break;
            }
            if (base != 10) text += 2;
        }
    }
    for (; *text; ++text) {
        int c = rToUpper((u8)*text);
        if (rIsDigit(c)) digit = (u32)(c - '0');
        else if (c >= 'A' && c <= 'F') digit = (u32)(c - 'A' + 10);
        else break;
        if (digit >= base) break;
        value = value * base + digit;
    }
    *result = negative ? 0u - value : value;
    return OK_STATUS;
}

/* The x86 export returns the two halves in EDX:EAX. */
static u64 STD rLargeIntegerNegate(u64 value)
{
    return (u64)0 - value;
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

typedef struct { u8 *Narrow; u16 *Wide; uptr Size, Used; } OUTPUT;

static void put(OUTPUT *o, u16 c)
{
    if (o->Used < o->Size) {
        if (o->Narrow) o->Narrow[o->Used] = (u8)c;
        else o->Wide[o->Used] = c;
    }
    ++o->Used;
}

static void pad(OUTPUT *o, int count, u16 c) { while (count-- > 0) put(o, c); }

/* One text, narrow or wide: up to its NUL, and at most chars characters
 * when chars is not negative. A character above 7Fh that would change width
 * is written '?'. */
static void text(OUTPUT *o, const u8 *narrow, const u16 *wide, int chars, int width, int left)
{
    int n = 0, i;
    while ((chars < 0 || n < chars) && (wide ? wide[n] != 0 : narrow[n] != 0)) ++n;
    if (!left) pad(o, width - n, ' ');
    for (i = 0; i < n; ++i) {
        u16 c = wide ? wide[i] : narrow[i];
        if ((wide != 0) != (o->Wide != 0) && c > 0x7f) c = '?';
        put(o, c);
    }
    if (left) pad(o, width - n, ' ');
}

/* The format's characters: narrow or wide, one kind given. */
typedef struct { const u8 *Narrow; const u16 *Wide; } FORMAT;
static u16 at(const FORMAT *f, uptr i) { return f->Narrow ? f->Narrow[i] : f->Wide[i]; }

static void format(OUTPUT *o, FORMAT f, va_list args)
{
    static const u8 noText[] = "(null)";
    uptr i = 0;
    u16 c;
    while ((c = at(&f, i++)) != 0) {
        int left = 0, plus = 0, space = 0, alternate = 0, zeros = 0, width = 0, precision = -1;
        int sixtyFour = 0, shortArg = 0, longArg = 0;
        if (c != '%') { put(o, c); continue; }
        for (;; ++i) {
            c = at(&f, i);
            if (c == '-') left = 1;
            else if (c == '+') plus = 1;
            else if (c == ' ') space = 1;
            else if (c == '#') alternate = 1;
            else if (c == '0') zeros = 1;
            else break;
        }
        if (c == '*') {
            width = va_arg(args, int);
            if (width < 0) { left = 1; width = -width; }
            c = at(&f, ++i);
        } else while (c >= '0' && c <= '9') { width = width * 10 + (c - '0'); c = at(&f, ++i); }
        if (c == '.') {
            c = at(&f, ++i);
            precision = 0;
            if (c == '*') { precision = va_arg(args, int); c = at(&f, ++i); }
            else while (c >= '0' && c <= '9') { precision = precision * 10 + (c - '0'); c = at(&f, ++i); }
        }
        for (;;) {
            if (c == 'h') shortArg = 1;
            else if (c == 'l' && longArg) sixtyFour = 1;
            else if (c == 'l' || c == 'w') longArg = 1;
            else if (c == 'L') sixtyFour = 1;
            else if (c == 'I' && at(&f, i + 1) == '6' && at(&f, i + 2) == '4') { sixtyFour = 1; i += 2; }
            else if (c == 'I' && at(&f, i + 1) == '3' && at(&f, i + 2) == '2') i += 2;
            else break;
            c = at(&f, ++i);
        }
        if (!c) return;
        ++i;
        switch (c) {
        case '%': put(o, '%'); break;
        case 'c': case 'C': {
            /* The result's own width unless h, l or the capital says. */
            int wide = shortArg ? 0 : longArg ? 1 : (c == 'C') != (o->Wide != 0);
            u16 v = (u16)va_arg(args, int);
            if (!wide) v &= 0xff;
            if (wide != (o->Wide != 0) && v > 0x7f) v = '?';
            if (!left) pad(o, width - 1, ' ');
            put(o, v);
            if (left) pad(o, width - 1, ' ');
            break;
        }
        case 's': case 'S': {
            int wide = shortArg ? 0 : longArg ? 1 : (c == 'S') != (o->Wide != 0);
            const void *s = va_arg(args, const void *);
            if (!s) text(o, noText, 0, precision, width, left);
            else if (wide) text(o, 0, s, precision, width, left);
            else text(o, s, 0, precision, width, left);
            break;
        }
        case 'Z': {
            /* A counted string; its Length is in bytes. */
            const RTL_ANSI *a = va_arg(args, const RTL_ANSI *);
            int n = !a || !a->Buffer ? 0 : longArg ? a->Length / 2 : a->Length;
            if (precision >= 0 && precision < n) n = precision;
            if (!a || !a->Buffer) text(o, noText, 0, -1, width, left);
            else if (longArg) text(o, 0, ((const RTL_WIDE *)a)->Buffer, n, width, left);
            else text(o, a->Buffer, 0, n, width, left);
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'p': {
            u8 digits[24];
            u16 prefix[2];
            int n = 0, prefixes = 0, fill, k;
            unsigned base = c == 'o' ? 8 : c == 'd' || c == 'i' || c == 'u' ? 10 : 16;
            const char *set = c == 'x' ? "0123456789abcdef" : "0123456789ABCDEF";
            u64 v;
            if (c == 'p') {
                v = (uptr)va_arg(args, void *);
                precision = (int)sizeof(void *) * 2;
            } else if (c == 'd' || c == 'i') {
                s64 value = sixtyFour ? va_arg(args, s64) : shortArg ? (short)va_arg(args, int) : va_arg(args, int);
                v = value < 0 ? 0 - (u64)value : (u64)value;
                if (value < 0) prefix[prefixes++] = '-';
                else if (plus) prefix[prefixes++] = '+';
                else if (space) prefix[prefixes++] = ' ';
            } else v = sixtyFour ? va_arg(args, u64) : shortArg ? (u16)va_arg(args, unsigned) : va_arg(args, unsigned);
            if (alternate && v && (c == 'x' || c == 'X')) { prefix[prefixes++] = '0'; prefix[prefixes++] = c; }
            while (v) {
                u64 r;
                v = WhUnsignedDivRem(v, base, &r);
                digits[n++] = (u8)set[(unsigned)r];
            }
            if (c == 'o' && alternate && precision <= n) precision = n + 1;
            fill = (precision < 0 ? 1 : precision) - n;
            if (fill < 0) fill = 0;
            if (zeros && !left && precision < 0 && width > prefixes + n + fill) fill = width - prefixes - n;
            width -= prefixes + fill + n;
            if (!left) pad(o, width, ' ');
            for (k = 0; k < prefixes; ++k) put(o, prefix[k]);
            pad(o, fill, '0');
            while (n) put(o, digits[--n]);
            if (left) pad(o, width, ' ');
            break;
        }
        default:
            /* Nothing a kernel driver may print (floating point) or unknown:
             * the character itself, and no argument taken. */
            put(o, c);
        }
    }
}

/* _snprintf's rule: no terminator when the text fills the buffer exactly,
 * -1 when it does not fit. */
static int finish(OUTPUT *o)
{
    if (o->Used > o->Size) return -1;
    if (o->Used < o->Size) {
        if (o->Narrow) o->Narrow[o->Used] = 0;
        else o->Wide[o->Used] = 0;
    }
    return (int)o->Used;
}

static int narrowFormat(u8 *out, uptr size, const u8 *f, va_list args)
{
    OUTPUT o = { out, 0, size, 0 };
    FORMAT g = { f, 0 };
    if (!out) return -1;
    format(&o, g, args);
    return finish(&o);
}

static int wideFormat(u16 *out, uptr size, const u16 *f, va_list args)
{
    OUTPUT o = { 0, out, size, 0 };
    FORMAT g = { 0, f };
    if (!out) return -1;
    format(&o, g, args);
    return finish(&o);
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
    static const char hex[] = "0123456789ABCDEF";
    u16 *p = WkRtlAllocate(39 * 2);
    u32 i, n = 0;
    if (!p) return NO_MEMORY;
    p[n++] = '{';
    for (i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) p[n++] = '-';
        p[n++] = (u16)hex[guid[guidOrder[i]] >> 4];
        p[n++] = (u16)hex[guid[guidOrder[i]] & 15];
    }
    p[n++] = '}';
    p[n] = 0;
    out->Buffer = p;
    out->Length = 38 * 2;
    out->MaximumLength = 39 * 2;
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
static s32 STD rHashUnicode(const RTL_WIDE *s, u8 insensitive, u32 algorithm, u32 *hash)
{
    u32 h = 0, i;
    if (!s || !hash || algorithm > 1) return BAD_PARAMETER;
    for (i = 0; i < s->Length / 2u; ++i) {
        u16 c = s->Buffer[i];
        h = h * 65599u + (insensitive ? rToWUpper(c) : c);
    }
    *hash = h;
    return OK_STATUS;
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
 * (question 434): the checks ReactOS 0.4.16's sdk/lib/rtl/sd.c, acl.c and
 * sid.c make, taken as facts and each written out below, over the layouts
 * of the Windows 2000 DDK's winnt.h (ACE_HEADER, 3240; the ACE types, 3252
 * to 3270; the object ACE's flags, 3410 and 3411; facts only). Where the
 * implementation read reads a part before it checks the bounds that would
 * refuse it anyway, the bound is checked first, which answers the same.
 * Not checked, as docs/testing/wdm-120-moderate-names.md found the
 * implementation read: the compound ACE and the object ACE types other than
 * the allowed and denied ones are taken as valid unread; a
 * descriptor that cannot be read faults, where NT's routine catches the
 * fault and answers FALSE. */
#define V_SID_REVISION 1
#define V_SID_MAX_SUB_AUTHORITIES 15
#define V_MIN_ACL_REVISION 2
#define V_MAX_ACL_REVISION 4
#define V_ACL_REVISION4 4
#define V_ACE_MAX_MS_V2 3
#define V_ACE_COMPOUND 4
#define V_ACE_MIN_MS_OBJECT 5
#define V_ACE_ALLOWED_OBJECT 5
#define V_ACE_DENIED_OBJECT 6
#define V_ACE_MAX_MS_OBJECT 8
#define V_ACE_OBJECT_TYPE_PRESENT 1
#define V_ACE_INHERITED_OBJECT_TYPE_PRESENT 2
#define V_OWNER_INFORMATION 1
#define V_GROUP_INFORMATION 2
#define V_ACL_HEADER 8          /* ACL: AclRevision, Sbz1, AclSize, AceCount, Sbz2 */
#define V_ACE_HEADER 4          /* ACE_HEADER: AceType, AceFlags, AceSize */
#define V_SID_MINIMUM 12        /* sizeof(SID): one sub-authority */
#define V_KNOWN_OBJECT_ACE 16   /* header, Mask, Flags, SidStart */

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 sidLength(const u8 *sid) { return 8 + 4u * sid[1]; }

static int validSid(const u8 *sid)
{
    return (sid[0] & 0xF) == V_SID_REVISION && sid[1] <= V_SID_MAX_SUB_AUTHORITIES;
}

/* An ACE's SID at offset at of the ACE: its revision exact, its count in
 * bounds, the ACE holding need bytes and the SID. An ACE too short for need
 * and the shortest SID (8 bytes) is refused before the SID is read: the
 * last test would refuse it, and at + 2 <= need + 8 for both callers. */
static int aceSid(const u8 *ace, u32 size, u32 at, u32 need)
{
    const u8 *sid = ace + at;
    if (size < need + 8) return 0;
    if (sid[0] != V_SID_REVISION || sid[1] > V_SID_MAX_SUB_AUTHORITIES) return 0;
    return size >= need + sidLength(sid);
}

static int validAcl(const u8 *acl, int strict)
{
    u8 revision = acl[0];
    u32 size = rd16(acl + 2), count = rd16(acl + 4), i, at = V_ACL_HEADER;
    if (revision < V_MIN_ACL_REVISION || revision > V_MAX_ACL_REVISION) return 0;
    if (size & 1) return 0;
    if (size < V_ACL_HEADER) return 0;
    for (i = 0; i < count; ++i) {
        const u8 *ace = acl + at;
        u32 aceSize;
        if (at + V_ACE_HEADER >= size) return 0;
        aceSize = rd16(ace + 2);
        if (aceSize & 1) return 0;
        if (at + aceSize > size) return 0;
        if (strict && (aceSize < V_ACE_HEADER || (aceSize & 3))) return 0;
        if (ace[0] <= V_ACE_MAX_MS_V2) {
            if (aceSize & 3) return 0;
            if (aceSize < V_ACE_HEADER) return 0;
            /* The implementation read wants the header and the SID, the SID
             * read at the ACE's SidStart (after the header and the mask). */
            if (!aceSid(ace, aceSize, 8, strict ? 8 : V_ACE_HEADER)) return 0;
        } else if (ace[0] == V_ACE_ALLOWED_OBJECT || ace[0] == V_ACE_DENIED_OBJECT ||
                   (strict && ace[0] >= V_ACE_MIN_MS_OBJECT && ace[0] <= V_ACE_MAX_MS_OBJECT)) {
            u32 flags, guids = 0;
            if (revision < V_ACL_REVISION4) return 0;
            if (aceSize & 3) return 0;
            if (aceSize < V_KNOWN_OBJECT_ACE) return 0;
            flags = rd32(ace + 8);
            if (flags & V_ACE_OBJECT_TYPE_PRESENT) guids += 16;
            if (flags & V_ACE_INHERITED_OBJECT_TYPE_PRESENT) guids += 16;
            if (!aceSid(ace, aceSize, 12 + guids, V_KNOWN_OBJECT_ACE - 4 + guids)) return 0;
        } else if (strict && ace[0] == V_ACE_COMPOUND) {
            if (revision < 3 || !aceSid(ace, aceSize, 12, 12)) return 0;
        } else if (ace[0] == V_ACE_COMPOUND || (ace[0] >= V_ACE_MIN_MS_OBJECT && ace[0] <= V_ACE_MAX_MS_OBJECT)) {
            /* taken as valid, unread (above) */
        } else if (aceSize < V_ACE_HEADER) {
            return 0;
        }
        at += aceSize;
        /* An ACE size of 0 would stay in place: the next is read at the
         * same offset, as the implementation read reads it. */
    }
    return 1;
}

/* What a descriptor's Owner, Group, Sacl or Dacl names, by sdPart, the ACLs
 * only where their PRESENT bit is set. */
static u8 STD rValidSecurityDescriptor(const void *sd)
{
    const SD_ABSOLUTE *a = sd;
    const u8 *p;
    if (a->Revision != SD_REVISION) return 0;
    if ((p = sdPart(sd, 0)) != 0 && !validSid(p)) return 0;
    if ((p = sdPart(sd, 1)) != 0 && !validSid(p)) return 0;
    if ((a->Control & SE_DACL_PRESENT) && (p = sdPart(sd, 3)) != 0 && !validAcl(p, 0)) return 0;
    if ((a->Control & SE_SACL_PRESENT) && (p = sdPart(sd, 2)) != 0 && !validAcl(p, 0)) return 0;
    return 1;
}

/* A part's offset in a self-relative descriptor of length bytes: past the
 * header, inside the buffer with minimum bytes after it, 4-byte aligned;
 * the bytes from it to the end. 0 when refused. */
static u32 relativeRoom(u32 offset, u32 length, u32 minimum)
{
    if (offset < sizeof(SD_RELATIVE) || offset >= length) return 0;
    if (length - offset < minimum) return 0;
    if (offset & 3) return 0;
    return length - offset;
}

static u8 validRelative(const void *input, u32 length, u32 required, int strict)
{
    const SD_RELATIVE *r = input;
    const u8 *base = input;
    u32 room;
    if (length < sizeof(SD_RELATIVE) || r->Revision != SD_REVISION || !(r->Control & SE_SELF_RELATIVE)) return 0;
    if (r->Owner) {
        if ((room = relativeRoom(r->Owner, length, strict ? 8 : V_SID_MINIMUM)) == 0) return 0;
        if ((strict && base[r->Owner] != V_SID_REVISION) ||
            !validSid(base + r->Owner) || room < sidLength(base + r->Owner)) return 0;
    } else if (required & V_OWNER_INFORMATION) {
        return 0;
    }
    if (r->Group) {
        if ((room = relativeRoom(r->Group, length, strict ? 8 : V_SID_MINIMUM)) == 0) return 0;
        if ((strict && base[r->Group] != V_SID_REVISION) ||
            !validSid(base + r->Group) || room < sidLength(base + r->Group)) return 0;
    } else if (required & V_GROUP_INFORMATION) {
        return 0;
    }
    /* A DACL or SACL the caller requires and the descriptor lacks is not
     * refused, as the implementation read notes of Windows; a present one
     * at offset 0 is a null ACL, which Microsoft's documentation of
     * RtlSetDaclSecurityDescriptor allows, taken unread (the implementation
     * read refuses it). */
    if ((r->Control & SE_DACL_PRESENT) && r->Dacl) {
        if ((room = relativeRoom(r->Dacl, length, V_ACL_HEADER)) == 0) return 0;
        if (room < rd16(base + r->Dacl + 2) || !validAcl(base + r->Dacl, strict)) return 0;
    }
    if ((r->Control & SE_SACL_PRESENT) && r->Sacl) {
        if ((room = relativeRoom(r->Sacl, length, V_ACL_HEADER)) == 0) return 0;
        if (room < rd16(base + r->Sacl + 2) || !validAcl(base + r->Sacl, strict)) return 0;
    }
    return 1;
}

static u8 STD rValidRelativeSecurityDescriptor(const void *input, u32 length, u32 required)
{
    return validRelative(input, length, required, 0);
}

/* SeValidSecurityDescriptor's input is a bounded, system-buffered
 * self-relative descriptor with an owner (XP DDK ntddk.h:14783 and the
 * documented SeValidSecurityDescriptor contract). No access decision is
 * made here. */
static u8 STD seValidSecurityDescriptor(u32 length, const void *input)
{
    if (!input || ((uptr)input & 3)) return 0;
    return validRelative(input, length, V_OWNER_INFORMATION, 1);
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

void *WkRtlXpApproximateLookup(const char *name, int optedIn)
{
    const WK_RTL_EXPORT *entry;
    if (!optedIn) return 0;
    for (entry = WkRtlXpApproximateExports; entry->Name; ++entry)
        if (!nICmp((const u8 *)name, (const u8 *)entry->Name)) return entry->Address;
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
