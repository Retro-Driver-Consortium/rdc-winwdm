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
    reg->Next = list->Head;
    list->Head = reg;
    ops->Unlock();
    return reg;
}

static void freeReg(const WH_RD_OPS *ops, WH_RD_REG *reg)
{
    ops->FreeWaiter(reg->Waiter);
    ops->Free(reg);
}

unsigned WhRdNotify(const WH_RD_OPS *ops, WH_RD_LIST *list, void *argument1, void *argument2)
{
    WH_RD_REG *reg, *next, *done = NULL;
    unsigned skipped = 0;
    /* One record from pool, taken before the lock and reused for each
     * routine in turn: pool is never asked for under the lock, and the lock
     * is let go only around a routine, while its registration is held by
     * the notification (Active). Registrations this notification is the last
     * to leave are taken out of the list at once; after the walk each is
     * freed, or, when an unregistration waits for it, handed to that
     * unregistration by its event, which then frees it. */
    WH_RD_RUNNER *run = ops->Alloc(sizeof(*run));
    ops->Lock();
    for (reg = list->Head; reg; reg = next) {
        WH_RD_RUNNER **link;
        next = reg->Next;
        if (reg->Gone) continue;
        if (!run) { ++skipped; continue; }
        run->Thread = ops->Thread();
        run->Next = reg->Runners;
        reg->Runners = run;
        ++reg->Active;
        ops->Unlock();
        ops->Invoke(reg->Function, reg->Context, argument1, argument2);
        ops->Lock();
        for (link = &reg->Runners; *link && *link != run; link = &(*link)->Next) ;
        if (*link) *link = run->Next;
        next = reg->Next;              /* reg is still linked: read again, the list may have changed */
        if (!--reg->Active && reg->Gone) {
            unlink(list, reg);
            reg->Next = done;
            done = reg;
        }
    }
    ops->Unlock();
    if (run) ops->Free(run);
    while (done) {
        reg = done;
        done = done->Next;
        if (reg->Waiting) ops->Signal(reg->Waiter);   /* the unregistration frees it */
        else freeReg(ops, reg);
    }
    return skipped;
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

void WhDetachWithBarrier(const WH_DETACH_OPS *ops, void *target)
{
    void *above;
    ops->Lock();
    above = ops->Above(target);
    if (above) ops->Reference(above);
    ops->Unlock();
    ops->Detach(target);
    ops->Lock();                       /* every walk begun before the detach has ended */
    ops->Unlock();
    if (above) ops->Dereference(above);
}
