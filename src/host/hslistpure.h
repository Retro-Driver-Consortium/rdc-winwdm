/* Header updates shared by the locked and compare-exchange SLIST forms,
 * and the binding decision of the hosted family (record 0090, section 3.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_SLIST_PURE_H
#define WH_SLIST_PURE_H

/* XP SP3 x86 UP (record 0090, section 3.4's image) treats Depth and
 * Sequence as one high doubleword: push adds 0x10001 (RVA 0xb0ee), so a
 * depth that wraps carries into the sequence; pop subtracts one (RVA
 * 0xb0d2); the flush clears the link and the depth and keeps the
 * sequence (RVA 0xb0b2). */
static __inline void WhSListPushHeader(PSLIST_HEADER h, PSLIST_ENTRY first)
{
    unsigned long high = (unsigned long)h->Depth | (unsigned long)h->Sequence << 16;
    high += 0x10001UL;
    h->Next.Next = first;
    h->Depth = (unsigned short)high;
    h->Sequence = (unsigned short)(high >> 16);
}

static __inline void WhSListPopHeader(PSLIST_HEADER h, PSLIST_ENTRY next)
{
    unsigned long high = (unsigned long)h->Depth | (unsigned long)h->Sequence << 16;
    high -= 1UL;
    h->Next.Next = next;
    h->Depth = (unsigned short)high;
    h->Sequence = (unsigned short)(high >> 16);
}

static __inline void WhClearNonemptySList(PSLIST_HEADER h)
{
    h->Next.Next = NULL;
    h->Depth = 0;
}

/* A private lock cannot serialize the native caller-locked push and pop
 * on another processor: without CMPXCHG8B the family is withheld there
 * (class C). A processor count of zero means the topology is unknown and
 * is treated as a multiprocessor. */
static __inline int WhSListFamilyAvailable(int cx8, unsigned long processors, int nativeFamily)
{
    return cx8 || processors == 1 || !nativeFamily;
}

/* beforeNative: whether the hosted family replaces a legacy kernel's
 * own, which only a detected uniprocessor without CMPXCHG8B needs (the
 * hosted family then masks interrupts as a whole). */
static __inline int WhSListBindPair(int beforeNative, int legacy, int cx8,
                                    unsigned long processors, int nativeFamily)
{
    if (beforeNative) return legacy && !cx8 && processors == 1;
    return WhSListFamilyAvailable(cx8, processors, nativeFamily);
}

#endif
