/*
 * kmdf_dpc_cancel_test.c - FxDpc::Cancel's own body (Microsoft's
 * kmdf/src/core/fxdpc.cpp, cut out by the make rule into
 * build/kmdf_dpc_cancel.h) over a fake kernel, with the port's
 * rdckmdfdpc.h and rdckmdfdpc.c as build_kmdf.py compiles fxdpc.cpp.
 *
 * The fake KeRemoveQueueDpc can answer TRUE for a DPC another processor has
 * taken off the queue and not yet run, as the NT 5 kernels do; that processor
 * runs it at the next flush. WdfDpcCancel(Wait=TRUE) must not return before
 * the callback has run; Wait=FALSE must answer at once, with no flush.
 * Built with -DBASELINE the macro is left out, Microsoft's file as it
 * arrived, and the race case must fail (the make rule looks for its line).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char BOOLEAN;
typedef unsigned char KIRQL;
#define TRUE 1
#define FALSE 0
#define NTAPI
#define PASSIVE_LEVEL 0
#define __in
#define ASSERT(x) assert(x)

typedef struct { int Queued, Held, Runs; } KDPC, *PRKDPC;

static KDPC dpc;
static int races, flushes;
static KIRQL irql;

/* Queued: in this processor's queue. Held: another processor took it off and
 * has yet to run it. */
static BOOLEAN KeRemoveQueueDpc(PRKDPC d)
{
    if (!d->Queued) return FALSE;
    d->Queued = 0;
    if (races) d->Held = 1;             /* TRUE from the first look; it still runs */
    return TRUE;
}
static void KeFlushQueuedDpcs(void)
{
    ++flushes;
    if (dpc.Held) { dpc.Held = 0; ++dpc.Runs; }
    if (dpc.Queued) { dpc.Queued = 0; ++dpc.Runs; }
}
#define DISPATCH_LEVEL 2
static KIRQL KeGetCurrentIrql(void) { return irql; }

#include "../kmdf/port/rdckmdfdpc.c"

#ifndef BASELINE
#define RDC_KMDF_DPC_CANCEL
#endif
#include "../kmdf/port/rdckmdfdpc.h"

#define GetDpcPtr() (&dpc)
#include "kmdf_dpc_cancel.h"

static BOOLEAN cancel(int queued, int race, BOOLEAN wait)
{
    memset(&dpc, 0, sizeof(dpc));
    dpc.Queued = queued;
    races = race;
    flushes = 0;
    return UpstreamCancel(wait);
}

#ifndef BASELINE
/* Outside the contract: a waiting cancel above PASSIVE_LEVEL. */
static BOOLEAN cancelRaised(int queued, int race)
{
    BOOLEAN result;
    memset(&dpc, 0, sizeof(dpc));
    dpc.Queued = queued;
    races = race;
    flushes = 0;
    irql = DISPATCH_LEVEL;
    result = UpstreamCancel(TRUE);
    irql = PASSIVE_LEVEL;
    return result;
}
#endif

int main(void)
{
    /* Taken back: TRUE, the callback never runs. */
    assert(cancel(1, 0, TRUE) && !dpc.Runs && !dpc.Held);
    assert(cancel(1, 0, FALSE) && !dpc.Runs && !flushes);
    /* Already running elsewhere: FALSE; a waiting cancel flushes. */
    assert(!cancel(0, 0, TRUE) && flushes == 1);
    assert(!cancel(0, 0, FALSE) && !flushes);
    /* NT 5's TRUE for a DPC another processor is about to run: a waiting
     * cancel returns only after it has run; a non-waiting one at once. */
    assert(cancel(1, 1, TRUE));
    assert(dpc.Runs == 1 && !dpc.Held && flushes == 1);
    assert(cancel(1, 1, FALSE));
    assert(!dpc.Runs && dpc.Held && !flushes);
#ifndef BASELINE
    /* Above PASSIVE_LEVEL the port does not flush after a TRUE. */
    assert(cancelRaised(1, 1) && dpc.Held && !flushes);
#endif
    puts("kmdf_dpc_cancel_test: FxDpc::Cancel waits for a DPC KeRemoveQueueDpc answered TRUE for while it ran elsewhere");
    return 0;
}
