/* Hosted PortCls service group dispatch.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef PCSERVICE_H
#define PCSERVICE_H

enum {
    PC_SERVICE_IDLE, PC_SERVICE_QUEUED, PC_SERVICE_RUNNING, PC_SERVICE_PENDING
};

static VOID NTAPI groupRequestService(PSERVICEGROUP iface)
{
    PC_GROUP *g = (PC_GROUP *)iface;
    LONG state, next;
    do {
        state = g->ServiceState;
        if (state == PC_SERVICE_QUEUED || state == PC_SERVICE_PENDING) return;
        next = state == PC_SERVICE_IDLE ? PC_SERVICE_QUEUED : PC_SERVICE_PENDING;
    } while (WK_CMPXCHG(&g->ServiceState, next, state) != state);

    if (next == PC_SERVICE_QUEUED) {
        groupAddRef(iface);
        /* The IDLE transition is the sole producer for Dpc. A FALSE
         * result means it is already queued and will consume this ref. */
        KeInsertQueueDpc(&g->Dpc, NULL, NULL);
    }
}

static VOID NTAPI groupDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_GROUP *g = context;
    (void)dpc; (void)a; (void)b;
    WK_XCHG(&g->ServiceState, PC_SERVICE_RUNNING);
    groupServiceMembers(g);

    /* One reference spans the queued DPC and any timer-paced follow-ups. */
    if (WK_CMPXCHG(&g->ServiceState, PC_SERVICE_IDLE, PC_SERVICE_RUNNING) == PC_SERVICE_RUNNING) {
        /* The last reference can release remaining members at DISPATCH_LEVEL. */
        groupRelease((PSERVICEGROUP)g);
    } else {
        LARGE_INTEGER due;
        /* Leave at least 10 ms even if the relative timer rounds down
         * by one clock tick. Both values are in 100 ns units. */
        due.QuadPart = -((LONGLONG)KeQueryTimeIncrement() + 100000);
        WK_XCHG(&g->ServiceState, PC_SERVICE_QUEUED);
        KeSetTimer(&g->RetryTimer, due, &g->RetryDpc);
    }
}

static VOID NTAPI groupTimerDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    /* RequestDelayedService's caller keeps the group alive through expiry. */
    (void)dpc; (void)a; (void)b;
    groupRequestService((PSERVICEGROUP)context);
}

#endif
