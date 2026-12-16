/* The stream lock reading's one overlap witness (design record 0033,
 * section 8, step 5). A slot holds a live thread only while it is still
 * in the failure return path. A different thread consumes that witness.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_STRTRACE_H
#define WH_STRTRACE_H

#include "../kernel/wkcc.h"

typedef struct WH_STREAM_LOCK_TRACE {
    volatile long Active;
    volatile long Thread;
} WH_STREAM_LOCK_TRACE;

static long WhStreamLockOverlap(WH_STREAM_LOCK_TRACE *trace, long thread, void (*pause)(void), long *count)
{
    long witness = 0;
    long owner;

    *count = WhInterlockedAdd(&trace->Active, 1);
    owner = WhInterlockedCompareExchange(&trace->Thread, thread, 0);
    if (!owner) {
        pause();
        WhInterlockedCompareExchange(&trace->Thread, 0, thread);
    } else if (*count >= 2 && owner != thread && owner != -1 &&
               WhInterlockedCompareExchange(&trace->Thread, -1, owner) == owner) {
        witness = owner;
    }
    WhInterlockedFetchAdd(&trace->Active, -1);
    return witness;
}

#endif
