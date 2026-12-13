/* Route B publication through WkN51NativeProbe.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WK6SYS_DIAG_9X_TEST
#define main routeTests
#include "wkn6sys9x_test.c"
#undef main

static WK_DIAG_TABLE table;
static unsigned lifecycles[WK_DIAG_FAILED + 1], registrations, withdrawals;
static ULONG submitted;

PVOID NTAPI WkN51NativeProbe(unsigned operation, PVOID arg, const char *name)
{
    const WK_DIAG_PUBLICATION *p = arg;
    CHECK(!name && p && p->Ticket && p->Row);
    CHECK(operation >= WK51_DIAG_REGISTER && operation <= WK51_DIAG_WITHDRAW);
    CHECK(p->Row->Provider == WK_DIAG_WKN6 && p->Row->Route == WK_DIAG_ROUTE_B);
    CHECK(p->Row->Valid == WK_DIAG_OIDS);
    CHECK(p->Row->Lifecycle >= WK_DIAG_STARTING && p->Row->Lifecycle <= WK_DIAG_FAILED);
    if (operation == WK51_DIAG_REGISTER) {
        CHECK(!p->Ticket->Generation);
        ++registrations;
    } else {
        CHECK(p->Ticket->Generation);
        if (operation == WK51_DIAG_WITHDRAW) ++withdrawals;
    }
    ++lifecycles[p->Row->Lifecycle];
    if (p->Row->OidSubmitted > submitted) submitted = p->Row->OidSubmitted;
    WkDiagPublish(&table, operation - WK51_DIAG_REGISTER, p->Ticket, p->Row, p->RefreshTick);
    return NULL;
}

int main(void)
{
    WK_DIAG_REQUEST request = { sizeof(request), WK_DIAG_VERSION };
    WK_DIAG_REPLY reply;
    int status = routeTests();

    CHECK(!status && registrations && withdrawals == registrations);
    CHECK(lifecycles[WK_DIAG_STARTING] && lifecycles[WK_DIAG_RUNNING] &&
          lifecycles[WK_DIAG_STOPPING] && lifecycles[WK_DIAG_STOPPED] && lifecycles[WK_DIAG_FAILED]);
    CHECK(submitted);
    CHECK(WkDiagFill(&table, 0, 0, &request, sizeof(request), &reply, sizeof(reply)) == WK_DIAG_OK);
    CHECK(!reply.Count && !reply.Omitted);
    printf("wkn6sys9x_diag_test: %u checks passed\n", checks);
    return 0;
}
