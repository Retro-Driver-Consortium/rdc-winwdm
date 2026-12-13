/* Native dispatcher tag and periodic cancellation decisions (record 0107).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HSYNCTIMER_H
#define WH_HSYNCTIMER_H

#include "../kernel/wkcc.h"

/* The deadline lives on the interrupt clock. A delayed dispatch publishes
 * at most one signal and skips elapsed boundaries in constant time. */
static __inline int WhAdvanceSyncTimer(WK_U64 *deadline, WK_U64 now, WK_U64 period,
                                       int firstSignalDelivered)
{
    WK_S64 elapsed = (WK_S64)(now - *deadline);
    int signal = !firstSignalDelivered || (elapsed >= 0 && (WK_U64)elapsed >= period);
    if (elapsed >= 0)
        *deadline = now + period - (WK_U64)elapsed % period;
    else
        *deadline += period;
    return signal;
}

/* NT 3.x interprets a synchronization event's tag in all native wait
 * satisfaction paths. Preserve every other byte of the timer header. */
static __inline unsigned WhSyncTimerTag(unsigned nativeTag, unsigned eventTag, int synchronize)
{
    return synchronize ? eventTag : nativeTag;
}

typedef struct WH_SYNC_TIMER_ENTRY {
    struct WH_SYNC_TIMER_ENTRY *Next;
    void *Timer;
} WH_SYNC_TIMER_ENTRY;

/* The caller holds the same lock as the cadence DPC. Clearing Timer
 * prevents an already dequeued DPC from reaching the driver's object. */
static __inline WH_SYNC_TIMER_ENTRY *WhDetachSyncTimer(WH_SYNC_TIMER_ENTRY **link, const void *timer)
{
    WH_SYNC_TIMER_ENTRY *entry;
    while (*link && (*link)->Timer != timer) link = &(*link)->Next;
    entry = *link;
    if (entry) {
        *link = entry->Next;
        entry->Timer = 0;
    }
    return entry;
}

#endif
