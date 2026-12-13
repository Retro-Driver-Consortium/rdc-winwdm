/* Power IRP ordering. The caller holds the power spin lock throughout.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_POWER_PURE_H
#define WH_POWER_PURE_H

typedef struct _WH_POWER_ENTRY {
    struct _WH_POWER_ENTRY *Next;
    void *Device;
    void *Irp;
    const void *Stack;
    int SystemPower;
    int Inrush;
    int Dispatched;
    int Advanced;
} WH_POWER_ENTRY;

typedef struct {
    WH_POWER_ENTRY *Head;
    WH_POWER_ENTRY *Tail;
    WH_POWER_ENTRY *Inrush;
} WH_POWER_QUEUE;

static __inline void WhPowerAppend(WH_POWER_QUEUE *queue, WH_POWER_ENTRY *entry)
{
    entry->Next = 0;
    if (queue->Tail) queue->Tail->Next = entry;
    else queue->Head = entry;
    queue->Tail = entry;
}

static __inline int WhPowerTryDispatch(WH_POWER_QUEUE *queue, WH_POWER_ENTRY *entry)
{
    WH_POWER_ENTRY *other;
    int earlier = 1;
    int ownsInrush = queue->Inrush && queue->Inrush->Irp == entry->Irp;
    if (entry->Dispatched) return 0;
    if (entry->Inrush && queue->Inrush && !ownsInrush) return 0;
    /* A queued request can be waiting for the token this very IRP holds.
     * Let its next stack hop pass waiters, while respecting active holders. */
    for (other = queue->Head; other; other = other->Next) {
        if (other == entry) earlier = 0;
        else if (!other->Advanced && (other->Dispatched || (earlier && !ownsInrush)) &&
            other->Device == entry->Device && other->SystemPower == entry->SystemPower)
            return 0;
    }
    entry->Dispatched = 1;
    if (entry->Inrush && !queue->Inrush) queue->Inrush = entry;
    return 1;
}

static __inline WH_POWER_ENTRY *WhPowerReady(WH_POWER_QUEUE *queue)
{
    WH_POWER_ENTRY *entry;
    for (entry = queue->Head; entry; entry = entry->Next)
        if (WhPowerTryDispatch(queue, entry)) return entry;
    return 0;
}

/* A new inrush submission must not overtake an already queued one in
 * the interval between releasing the global slot and draining the queue. */
static __inline int WhPowerSubmit(WH_POWER_QUEUE *queue, WH_POWER_ENTRY *entry)
{
    WH_POWER_ENTRY *other;
    WhPowerAppend(queue, entry);
    if (entry->Inrush && !queue->Inrush)
        for (other = queue->Head; other != entry; other = other->Next)
            if (other->Inrush && !other->Dispatched) return 0;
    return WhPowerTryDispatch(queue, entry);
}

static __inline int WhPowerAdvance(WH_POWER_QUEUE *queue, void *irp,
    const void *stack, void *device)
{
    WH_POWER_ENTRY *entry;
    for (entry = queue->Head; entry; entry = entry->Next)
        if (entry->Irp == irp && entry->Stack == stack && entry->Device == device &&
            entry->Dispatched && !entry->Advanced) {
            entry->Advanced = 1;
            return 1;
        }
    return 0;
}

static __inline void WhPowerComplete(WH_POWER_QUEUE *queue, WH_POWER_ENTRY *entry)
{
    WH_POWER_ENTRY *previous = 0, *current = queue->Head;
    while (current != entry) {
        previous = current;
        current = current->Next;
    }
    if (previous) previous->Next = entry->Next;
    else queue->Head = entry->Next;
    if (queue->Tail == entry) queue->Tail = previous;
    if (queue->Inrush == entry) queue->Inrush = 0;
}

#endif
