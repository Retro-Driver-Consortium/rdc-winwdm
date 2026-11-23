/* Pure parts of the driver host's callback objects and of its IoDetachDevice
 * (design record 0003): who may free what, and when, written once over a
 * table of primitives, so that the host tests run the same code with threads
 * of the build host (src/qa/hrundown_test.c) as WDMHOST.SYS runs with spin
 * locks, pool and events.
 *
 *   - A registration's routine runs with the lock released; each running
 *     notification is a record from pool linked into the registration, freed
 *     by the notification that made it, so any number of them are known.
 *   - An unregistration marks the registration gone. It is taken out by
 *     whoever comes last of the unregistration and the running
 *     notifications. An unregistration from another thread waits for that,
 *     on an event made with the registration (so unregistering allocates
 *     nothing), and then frees it; one from inside its own routine returns
 *     at once, and the last notification frees it.
 *   - An unregistration finds the registration's list and marks the
 *     registration gone in one hold of the lock, before it touches the
 *     registration at all, so that a handle already freed, or one being
 *     unregistered already, is refused without being read. Two
 *     unregistrations of one registration are the caller's error, as on
 *     Windows; the second is refused, never waits and frees nothing.
 *   - A notification whose record cannot be allocated skips that routine
 *     (and says so) rather than run it unknown to a self-unregistration.
 *   - The detach: the device above is referenced under the lock, the detach
 *     itself runs without it, and the reference is dropped only after the
 *     lock has been taken once more.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HRUNDOWN_H
#define WINWDM_HRUNDOWN_H

typedef struct {
    void (*Lock)(void);
    void (*Unlock)(void);
    void *(*Alloc)(unsigned bytes);    /* NULL when there is none */
    void (*Free)(void *block);
    void *(*Thread)(void);             /* the running thread */
    void *(*NewWaiter)(void);          /* an unsignalled event, or NULL */
    void (*Wait)(void *waiter);
    void (*Signal)(void *waiter);
    void (*FreeWaiter)(void *waiter);
    void (*Invoke)(void *function, void *context, void *argument1, void *argument2);
} WH_RD_OPS;

typedef struct WH_RD_RUNNER {
    struct WH_RD_RUNNER *Next;
    void *Thread;
} WH_RD_RUNNER;

typedef struct WH_RD_REG {
    struct WH_RD_REG *Next;
    void *Function;
    void *Context;
    long Active;                       /* notifications running in it */
    int Gone;                          /* unregistered: no new notification */
    WH_RD_RUNNER *Runners;
    int Waiting;                       /* an unregistration waits on Waiter for Active to reach 0 */
    void *Waiter;                      /* its event, made with the registration */
} WH_RD_REG;

typedef struct {
    WH_RD_REG *Head;
} WH_RD_LIST;

/* NULL when allocation fails (the registration or its event) or when a
 * single-registration object has one. */
WH_RD_REG *WhRdRegister(const WH_RD_OPS *ops, WH_RD_LIST *list, int multiple, void *function, void *context);
/* Returns how many routines were skipped for want of a record. */
unsigned WhRdNotify(const WH_RD_OPS *ops, WH_RD_LIST *list, void *argument1, void *argument2);
/* Whether list holds reg, comparing pointers only; under the lock. */
int WhRdHolds(const WH_RD_LIST *list, const WH_RD_REG *reg);
/* Find is called under the lock and returns the list that holds reg (by
 * WhRdHolds) or NULL. Returns 0 when the registration is unregistered and
 * freed (after waiting for running notifications when called from another
 * thread), 1 when it returned without waiting because it runs inside the
 * registration's own routine (the last notification frees it), -1 when it
 * is refused: no list holds reg, or reg is being unregistered already. */
typedef WH_RD_LIST *(*WH_RD_FIND)(void *cookie, const WH_RD_REG *reg);
int WhRdUnregister(const WH_RD_OPS *ops, WH_RD_FIND find, void *cookie, WH_RD_REG *reg);

typedef struct {
    void (*Lock)(void);
    void (*Unlock)(void);
    void *(*Above)(void *target);      /* the device attached to target, read under the lock */
    void (*Reference)(void *device);   /* under the lock */
    void (*Dereference)(void *device);
    void (*Detach)(void *target);      /* without the lock */
} WH_DETACH_OPS;

void WhDetachWithBarrier(const WH_DETACH_OPS *ops, void *target);

#endif
