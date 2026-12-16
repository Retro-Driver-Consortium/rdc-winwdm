/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include "wdxpqlock.h"
#include "wkcc.h"

/* XP DDK 5.1.2600.1106, inc/ddk/wxp/ntddk.h:1790-1839.
 * Lock contains the aligned lock address together with state bits. */
#define WK_QUEUE_WAIT  1
#define WK_QUEUE_OWNER 2

WK_STATIC_ASSERT(offsetof(KLOCK_QUEUE_HANDLE, LockQueue) == 0);
WK_STATIC_ASSERT(offsetof(KSPIN_LOCK_QUEUE, Next) == 0);
#if defined(_MSC_VER) || defined(__i386__)
WK_STATIC_ASSERT(offsetof(KSPIN_LOCK_QUEUE, Lock) == 4);
WK_STATIC_ASSERT(offsetof(KLOCK_QUEUE_HANDLE, OldIrql) == 8);
WK_STATIC_ASSERT(sizeof(KLOCK_QUEUE_HANDLE) == 12);
#endif

static void spin(void)
{
#if defined(_MSC_VER) || defined(__i386__)
    WkCcPause();
#endif
}

void WkXpAcquireQueuedLock(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    PKSPIN_LOCK_QUEUE node = &handle->LockQueue;
    PKSPIN_LOCK_QUEUE previous;

    WK_STORE(&node->Next, (PKSPIN_LOCK_QUEUE)0);
    WK_STORE(&node->Lock, (PKSPIN_LOCK)((ULONG_PTR)lock | WK_QUEUE_WAIT));
    previous = (PKSPIN_LOCK_QUEUE)(ULONG_PTR)WK_XCHG(lock, (KSPIN_LOCK)(ULONG_PTR)node);
    if (!previous) {
        WK_STORE(&node->Lock, (PKSPIN_LOCK)((ULONG_PTR)lock | WK_QUEUE_OWNER));
        return;
    }

    /* Publish the link only after taking a place at the tail. The owner
     * gives us the lock by replacing WAIT with OWNER. */
    WK_STORE(&previous->Next, node);
    while ((ULONG_PTR)WK_LOAD_PTR(&node->Lock) & WK_QUEUE_WAIT)
        spin();
}

void WkXpReleaseQueuedLock(PKLOCK_QUEUE_HANDLE handle, WK_XP_COMPARE_TAIL compareTail)
{
    PKSPIN_LOCK_QUEUE node = &handle->LockQueue;
    PKSPIN_LOCK_QUEUE next = WK_LOAD_PTR(&node->Next);
    PKSPIN_LOCK lock = (PKSPIN_LOCK)((ULONG_PTR)WK_LOAD_PTR(&node->Lock) & ~(ULONG_PTR)WK_QUEUE_OWNER);

    if (!next) {
        KSPIN_LOCK expected = (KSPIN_LOCK)(ULONG_PTR)node;
#ifdef WK_HOST
        KSPIN_LOCK previous = compareTail(lock, 0, expected);
#else
        KSPIN_LOCK previous = compareTail ? compareTail(lock, 0, expected) :
                                               (KSPIN_LOCK)WK_CMPXCHG(lock, 0, expected);
#endif
        if (previous == expected) {
            WK_STORE(&node->Lock, lock);
            return;
        }
        /* An enqueuer owns the tail but still needs this stack node to
         * publish its link. The releasing caller cannot reclaim it yet. */
        do {
            spin();
            next = WK_LOAD_PTR(&node->Next);
        } while (!next);
    }

    WK_STORE(&next->Lock, (PKSPIN_LOCK)((ULONG_PTR)lock | WK_QUEUE_OWNER));
    WK_STORE(&node->Next, (PKSPIN_LOCK_QUEUE)0);
    WK_STORE(&node->Lock, lock);
}
