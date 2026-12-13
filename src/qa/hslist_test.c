/* Exercise the hosted SLIST entry points with a controlled second CPU.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <strings.h>
#include "../kernel/wdmcpu.h"

#define __fastcall
#define TRUE 1
#define FALSE 0

typedef void VOID;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef unsigned char BOOLEAN;
typedef ULONG KSPIN_LOCK, *PKSPIN_LOCK;

typedef struct entry {
    struct entry *Next;
} SLIST_ENTRY, *PSLIST_ENTRY;

typedef union {
    ULONGLONG Alignment;
    struct {
        SLIST_ENTRY Next;
        uint16_t Depth, Sequence;
    };
} SLIST_HEADER, *PSLIST_HEADER;

_Static_assert(sizeof(SLIST_HEADER) == 8 && offsetof(SLIST_HEADER, Depth) == 4 &&
               offsetof(SLIST_HEADER, Sequence) == 6, "x86 DDK SLIST layout");

static unsigned irqEnabled = 1;
static int mp = 1, native, cx8;
static unsigned locked, waits, casRetries, cx8Reads;
static void (*atHead)(void), (*waiting)(void);

static void readHead(void);
static ULONG WhProcessorCount(ULONG *mask);
static ULONG lockAll(void)
{
    ULONG flags = irqEnabled;
    irqEnabled = 0;
    return flags;
}

static void unlockAll(ULONG flags)
{
    void (*run)(void) = waiting;
    irqEnabled = flags;
    if (run) {
        assert(!locked);
        waiting = NULL;
        run();
    }
}

static LONG WK_XCHG(volatile LONG *lock, LONG value)
{
    LONG prior = *lock;
    assert(!irqEnabled && mp && !locked && !prior && value == 1);
    *lock = value;
    locked = 1;
    return prior;
}

static void WK_STORE(volatile LONG *lock, LONG value)
{
    assert(!irqEnabled && locked && *lock == 1 && value == 0);
    *lock = value;
    locked = 0;
}

static void WkCcPause(void) { assert(0); }

static void cpuInfo(WK_CPU_INFO *info)
{
    ++cx8Reads;
    info->Features = cx8 ? 1UL << 8 : 0;
}

int WkCpuFeature(unsigned long feature, const WK_CPU_INFO *info)
{
    assert(feature == WK_PF_COMPARE_EXCHANGE_DOUBLE);
    return (info->Features >> 8) & 1U;
}

static SLIST_HEADER head;
static SLIST_ENTRY a, b, c;
static PSLIST_ENTRY other;

static PSLIST_ENTRY nativePop(PSLIST_HEADER list, PKSPIN_LOCK lock)
{
    SLIST_HEADER old = *list, next = old;
    (void)lock;
    if (!old.Next.Next) return NULL;
    next.Next.Next = old.Next.Next->Next;
    --next.Depth;
    assert(__sync_val_compare_and_swap(&list->Alignment, old.Alignment, next.Alignment) == old.Alignment);
    return old.Next.Next;
}

static LONGLONG WkCcCompareExchange64(volatile LONGLONG *p, LONGLONG value, LONGLONG expected)
{
    LONGLONG observed;
    assert(cx8);
    if (expected) readHead();
    observed = __sync_val_compare_and_swap(p, expected, value);
    if (expected && observed != expected) ++casRetries;
    return observed;
}

#include "hslist_under_test.h"

typedef void *PVOID;
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;
static unsigned WhNtVersion = 0x0400;
#define WhStrICmp strcasecmp
static ULONG WhProcessorCount(ULONG *mask)
{
    assert(!mask);
    return mp == -1 ? 0 : (mp ? 2 : 1);
}

static PVOID WhSystemRoutine(const char *name)
{
    return native && !strcasecmp(name, "ExInterlockedPopEntrySList") ? (PVOID)nativePop : NULL;
}

#include "hslist_bind_under_test.h"

static void readHead(void)
{
    void (*run)(void) = atHead;
    ULONG flags = irqEnabled;
    atHead = NULL;
    if (!run) return;
    if (locked && !native) {
        ++waits;
        waiting = run;
    } else {
        irqEnabled = 1;     /* The interrupt mask belongs to the first CPU. */
        run();
        irqEnabled = flags;
    }
}

static void secondPush(void) { expInterlockedPushEntrySList(&head, &c); }
static void secondPushB(void) { expInterlockedPushEntrySList(&head, &b); }
static void secondPop(void) { other = exInterlockedPopEntrySList(&head, NULL); }
static void secondNativePop(void) { other = nativePop(&head, NULL); }

static void reset(void)
{
    assert(!locked && !waiting && !atHead && irqEnabled);
    head.Alignment = 0;
    a.Next = b.Next = c.Next = NULL;
    other = NULL;
    waits = casRetries = 0;
}

static int failures;

static void check(int pass, const char *what)
{
    printf("hslist: %s %s\n", pass ? "PASS" : "FAIL", what);
    if (!pass) ++failures;
}

int main(void)
{
    PSLIST_ENTRY first;
    unsigned sequence;

    PVOID route = NULL;
    native = 1;
    check(!WhXpSListLookup("exinterlockedpopentryslist", TRUE, &route) &&
          WhXpSListLookup("InterlockedPushEntrySList", FALSE, &route) && !route,
          "MP without CMPXCHG8B preserves native aliases and withholds the hosted family");
    mp = -1;
    check(WhXpSListLookup("ExpInterlockedPopEntrySList", FALSE, &route) && !route,
          "unknown processor count cannot qualify a mixed family without CMPXCHG8B");
    check(WhXpSListLookup("ExInterlockedFlushSList", FALSE, &route) && !route,
          "unknown processor count withholds flush with the rest of the mixed family");
    mp = 0;
    check(WhXpSListLookup("exinterlockedpopentryslist", TRUE, &route) &&
          route == (PVOID)exInterlockedPopEntrySList,
          "known legacy UP replaces the native aliases when CMPXCHG8B is absent");
    check(WhXpSListLookup("ExInterlockedFlushSList", TRUE, &route) &&
          route == (PVOID)exInterlockedFlushSList,
          "known legacy UP replaces flush in the same resolver pass as push and pop");
    mp = cx8 = 1;
    WhSListInitialize();
    check(!WhXpSListLookup("ExInterlockedPopEntrySList", TRUE, &route) &&
          WhXpSListLookup("ExpInterlockedPopEntrySList", FALSE, &route) &&
          route == (PVOID)expInterlockedPopEntrySList,
          "CMPXCHG8B keeps native precedence and supplies matching fallback aliases");
    cx8 = native = 0;
    WhSListInitialize();
    mp = -1;
    reset();
    expInterlockedPushEntrySList(&head, &a);
    atHead = secondPush;
    expInterlockedPushEntrySList(&head, &b);
    check(waits == 1 && head.Depth == 3,
          "an entirely hosted family with unknown topology still locks across CPUs");
    reset();
    mp = 1;

    /* The binding decision: whole family or nothing (record 0090, 3.2). */
    check(WhSListFamilyAvailable(1, 4, 1) && WhSListFamilyAvailable(0, 1, 1) &&
          WhSListFamilyAvailable(0, 4, 0) && !WhSListFamilyAvailable(0, 4, 1) &&
          !WhSListFamilyAvailable(0, 0, 1),
          "without CMPXCHG8B a native family withholds the hosted one unless one processor is known");
    check(!WhSListBindPair(0, 1, 0, 4, 1) && !WhSListBindPair(0, 1, 0, 0, 1) &&
          WhSListBindPair(0, 1, 0, 4, 0) && WhSListBindPair(0, 1, 0, 1, 1) &&
          WhSListBindPair(0, 1, 1, 4, 1) && WhSListBindPair(1, 1, 0, 1, 1) &&
          !WhSListBindPair(1, 1, 1, 1, 1) && !WhSListBindPair(1, 1, 0, 4, 1) &&
          !WhSListBindPair(1, 0, 0, 1, 1) && !WhSListBindPair(1, 1, 0, 0, 1),
          "hosted push and pop replace the kernel's only on a known legacy uniprocessor without CMPXCHG8B");

    reset();
    mp = 0;
    check(exInterlockedPushEntrySList(&head, &a, NULL) == NULL &&
          expInterlockedPushEntrySList(&head, &b) == &a && head.Depth == 2 &&
          exInterlockedPopEntrySList(&head, NULL) == &b &&
          expInterlockedPopEntrySList(&head) == &a &&
          !expInterlockedPopEntrySList(&head) && head.Depth == 0 && head.Sequence == 2,
          "UP push and pop retain LIFO order; push alone advances the sequence, as XP's");

    sequence = head.Sequence;
    check(!exInterlockedFlushSList(&head) && head.Sequence == sequence,
          "empty UP flush leaves the sequence unchanged");
    reset();
    head.Depth = 0xffff;
    head.Sequence = 7;
    push(&head, &a);
    check(head.Depth == 0 && head.Sequence == 9 && head.Next.Next == &a,
          "a push that wraps the depth carries into the sequence");
    a.Next = &b;
    check(pop(&head) == &a && head.Depth == 0xffff && head.Sequence == 8 && head.Next.Next == &b,
          "a pop at depth zero borrows from the sequence");

    reset();
    mp = 1;
    push(&head, &a);
    atHead = secondPush;
    first = push(&head, &b);
    check(first == &a && head.Depth == 3 && head.Next.Next == &c &&
          c.Next == &b && b.Next == &a && a.Next == NULL && waits == 1,
          "MP push vs push keeps all three entries");

    reset();
    push(&head, &a);
    push(&head, &b);
    atHead = secondPop;
    first = pop(&head);
    check(first == &b && other == &a && head.Depth == 0 &&
          head.Next.Next == NULL && waits == 1,
          "MP pop vs pop returns each entry once");

    reset();
    push(&head, &a);
    push(&head, &b);
    atHead = secondPop;
    first = exInterlockedFlushSList(&head);
    check(first == &b && b.Next == &a && a.Next == NULL && !other &&
          !head.Depth && !head.Next.Next && waits == 1,
          "MP flush vs hosted pop returns the chain once");

    reset();
    push(&head, &a);
    push(&head, &b);
    native = cx8 = 1;
    WhSListInitialize();
    cx8Reads = 0;
    sequence = head.Sequence;
    atHead = secondNativePop;
    first = exInterlockedFlushSList(&head);
    check(other == &b && first == &a && a.Next == NULL && !head.Depth &&
          !head.Next.Next && head.Sequence == sequence && casRetries == 1,
          "native pop wins the first compare-exchange and flush detaches the remaining chain, the sequence kept");

    reset();
    native = 0;
    push(&head, &a);
    sequence = head.Sequence;
    atHead = secondPushB;
    first = push(&head, &c);
    check(first == &b && c.Next == &b && b.Next == &a && head.Next.Next == &c &&
          head.Depth == 3 && head.Sequence == (uint16_t)(sequence + 2) && casRetries == 1 && !waits,
          "with CMPXCHG8B a hosted push retries over another processor's push");

    reset();
    push(&head, &a);
    push(&head, &b);
    sequence = head.Sequence;
    atHead = secondNativePop;
    native = 1;
    first = pop(&head);
    check(other == &b && first == &a && !head.Next.Next && !head.Depth &&
          head.Sequence == sequence && casRetries == 1,
          "with CMPXCHG8B a hosted pop retries over a native pop");

    reset();
    native = 0;
    check(!pop(&head) && !exInterlockedFlushSList(&head) && head.Alignment == 0 && !casRetries,
          "with CMPXCHG8B an empty pop and flush leave the header alone");

    reset();
    head.Next.Next = &a;
    head.Depth = 1;
    head.Sequence = 0xffff;
    atHead = secondNativePop;
    first = exInterlockedFlushSList(&head);
    check(other == &a && !first && !head.Depth && !head.Next.Next &&
          head.Sequence == 0xffff && casRetries == 1,
          "native pop drains the list and flush leaves the sequence unchanged");

    reset();
    check(!cx8Reads, "hosted operations use the CX8 selection made at initialization");
    cx8 = 0;
    WhSListInitialize();
    head.Next.Next = &a;
    head.Depth = 1;
    first = exInterlockedFlushSList(&head);
    check(first == &a && !head.Depth && !head.Next.Next && !casRetries,
          "flush works with no CMPXCHG8B");

    return failures != 0;
}
