/* Hosted PortCls service group dispatch.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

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
        KeInsertQueueDpc(&g->Dpc, NULL, NULL);
    }
}

static VOID NTAPI groupDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_GROUP *g = context;
    (void)a; (void)b;
    WK_XCHG(&g->ServiceState, PC_SERVICE_RUNNING);
    groupServiceMembers(g);

    /* One reference spans all passes. A request made by a callback can
     * only mark this pass pending, even when it arrives from an ISR. */
    if (WK_CMPXCHG(&g->ServiceState, PC_SERVICE_IDLE, PC_SERVICE_RUNNING) == PC_SERVICE_RUNNING)
        groupRelease((PSERVICEGROUP)g);
    else {
        WK_XCHG(&g->ServiceState, PC_SERVICE_QUEUED);
        KeInsertQueueDpc(dpc, NULL, NULL);
    }
}
