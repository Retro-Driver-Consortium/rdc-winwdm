/* Pure parts of the host's callback objects and IoDetachDevice; see
 * hrundown.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hrundown.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

static void unlink(WH_RD_LIST *list, WH_RD_REG *reg)
{
    WH_RD_REG **link;
    for (link = &list->Head; *link && *link != reg; link = &(*link)->Next) ;
    if (*link) *link = reg->Next;
}

/* The event an unregistration may wait on is made with the registration,
 * so that unregistering never needs an allocation that could fail. */
WH_RD_REG *WhRdRegister(const WH_RD_OPS *ops, WH_RD_LIST *list, int multiple, void *function, void *context)
{
    WH_RD_REG **link;
    WH_RD_REG *reg = ops->Alloc(sizeof(*reg));
    if (!reg) return NULL;
    reg->Next = NULL;
    reg->Function = function;
    reg->Context = context;
    reg->Active = 0;
    reg->Gone = 0;
    reg->Waiting = 0;
    reg->Runners = NULL;
    reg->Waiter = ops->NewWaiter();
    if (!reg->Waiter) { ops->Free(reg); return NULL; }
    ops->Lock();
    if (!multiple && list->Head) { ops->Unlock(); ops->FreeWaiter(reg->Waiter); ops->Free(reg); return NULL; }
    for (link = &list->Head; *link; link = &(*link)->Next) ;
    *link = reg;
    ops->Unlock();
    return reg;
}

static void freeReg(const WH_RD_OPS *ops, WH_RD_REG *reg)
{
    ops->FreeWaiter(reg->Waiter);
    ops->Free(reg);
}

void WhRdNotify(const WH_RD_OPS *ops, WH_RD_LIST *list, void *argument1, void *argument2)
{
    WH_RD_REG *reg, *next, *done = NULL;
    WH_RD_RUNNER run;
    /* Keep the registration pinned while its callback runs outside the
     * lock. A stack record makes rundown independent of pool availability. */
    run.Thread = ops->Thread();
    ops->Lock();
    for (reg = list->Head; reg; reg = next) {
        WH_RD_RUNNER **link;
        next = reg->Next;
        if (reg->Gone) continue;
        run.Next = reg->Runners;
        reg->Runners = &run;
        ++reg->Active;
        ops->Unlock();
        ops->Invoke(reg->Function, reg->Context, argument1, argument2);
        ops->Lock();
        for (link = &reg->Runners; *link && *link != &run; link = &(*link)->Next) ;
        if (*link) *link = run.Next;
        next = reg->Next;              /* reg is still linked: read again, the list may have changed */
        if (!--reg->Active && reg->Gone) {
            unlink(list, reg);
            reg->Next = done;
            done = reg;
        }
    }
    ops->Unlock();
    while (done) {
        reg = done;
        done = done->Next;
        if (reg->Waiting) ops->Signal(reg->Waiter);   /* the unregistration frees it */
        else freeReg(ops, reg);
    }
}

int WhRdHolds(const WH_RD_LIST *list, const WH_RD_REG *reg)
{
    const WH_RD_REG *r;
    for (r = list->Head; r; r = r->Next) if (r == reg) return 1;
    return 0;
}

int WhRdUnregister(const WH_RD_OPS *ops, WH_RD_FIND find, void *cookie, WH_RD_REG *reg)
{
    WH_RD_RUNNER *run;
    WH_RD_LIST *list;
    void *me = ops->Thread();
    int self = 0;
    if (!reg) return -1;
    ops->Lock();
    /* Membership and ownership in one hold of the lock: a registration in a
     * list is not freed while the lock is held, and once it is marked gone
     * here no other unregistration takes it, so nothing below reads freed
     * memory. A registration gone already stays in its list while
     * notifications run in it; a second unregistration is refused. */
    list = find(cookie, reg);
    if (!list || reg->Gone) {
        ops->Unlock();
        return -1;
    }
    reg->Gone = 1;
    if (!reg->Active) {
        unlink(list, reg);
        ops->Unlock();
        freeReg(ops, reg);
        return 0;
    }
    for (run = reg->Runners; run; run = run->Next) if (run->Thread == me) self = 1;
    if (self) {
        /* Inside its own routine it cannot wait for itself; the last
         * notification to return frees it, and the routine is not called
         * again. */
        ops->Unlock();
        return 1;
    }
    reg->Waiting = 1;
    ops->Unlock();
    ops->Wait(reg->Waiter);            /* signalled by the last notification, which leaves reg to us */
    freeReg(ops, reg);
    return 0;
}

int WhDeferDelete(void **table, unsigned count, void *device, int attached)
{
    unsigned i, freeSlot = count;
    if (!attached) return 0;
    for (i = 0; i < count; ++i) {
        if (table[i] == device) return 1;
        if (!table[i] && freeSlot == count) freeSlot = i;
    }
    if (freeSlot == count) return -1;
    table[freeSlot] = device;
    return 1;
}

int WhTakeDeferredDelete(void **table, unsigned count, void *device, int attached)
{
    unsigned i;
    if (attached) return 0;
    for (i = 0; i < count; ++i)
        if (table[i] == device) { table[i] = NULL; return 1; }
    return 0;
}
