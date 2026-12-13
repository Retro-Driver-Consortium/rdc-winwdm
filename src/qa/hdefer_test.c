/* Native cases for the deferred start phases' state (design record 0035,
 * host/hdefer.h): each transition, and every interleaving of the retry's
 * tries with the releases of what they try.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hdefer.h"

static unsigned checks, failures;
#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) { ++failures; printf("line %u: %s\n", (unsigned)__LINE__, #expr); } \
} while (0)

#define NODES 0
#define PCI 1

static void transitions(void)
{
    WH_DEFER d;
    memset(&d, 0, sizeof(d));
    /* Idle: nothing taken, nothing runnable. */
    CHECK(!WhDeferTake(&d, 0) && !WhDeferTake(&d, 1) && !WhDeferRunnable(&d) && !WhDeferPending(&d));
    /* Queued: runnable, taken by the worker. */
    WhDeferQueue(&d, WH_DEFER_ALL);
    CHECK(WhDeferRunnable(&d) && WhDeferPending(&d) == WH_DEFER_ALL);
    CHECK(WhDeferTake(&d, 0) == WH_DEFER_ALL && !WhDeferRunnable(&d));
    /* Queueing a taken phase changes nothing. */
    WhDeferQueue(&d, WH_DEFER_NODES);
    CHECK(d.State[NODES] == WH_PHASE_TAKEN);
    /* Nodes found registration busy, PCI the probe pending: both parked. */
    WhDeferWant(&d, WH_DEFER_NODES, WH_WAIT_REGISTRATION);
    WhDeferWant(&d, WH_DEFER_PCI, WH_WAIT_PROBE);
    WhDeferLeave(&d, WH_DEFER_ALL, 0, 1);
    CHECK(d.State[NODES] == WH_PHASE_PARKED && d.State[PCI] == WH_PHASE_PARKED && !WhDeferRunnable(&d));
    /* The worker takes no parked phase; a request takes them all. */
    CHECK(!WhDeferTake(&d, 0));
    /* A release of something else wakes nothing. */
    CHECK(!WhDeferRelease(&d, WH_WAIT_PNP) && !WhDeferRunnable(&d));
    /* The probe's release wakes PCI only. */
    CHECK(WhDeferRelease(&d, WH_WAIT_PROBE));
    CHECK(d.State[PCI] == WH_PHASE_RUNNABLE && d.State[NODES] == WH_PHASE_PARKED);
    CHECK(WhDeferTake(&d, 0) == WH_DEFER_PCI && d.State[NODES] == WH_PHASE_PARKED);
    WhDeferLeave(&d, WH_DEFER_PCI, WH_DEFER_PCI, 1);
    CHECK(d.State[PCI] == WH_PHASE_IDLE && WhDeferPending(&d) == WH_DEFER_NODES);
    /* A request takes the parked nodes too, and leaves them runnable when
     * its deadline passes. */
    CHECK(WhDeferTake(&d, 1) == WH_DEFER_NODES);
    WhDeferLeave(&d, WH_DEFER_NODES, 0, 0);
    CHECK(d.State[NODES] == WH_PHASE_RUNNABLE && !d.Wait[NODES]);
    /* A parked phase queued again (a new load) is runnable. */
    WhDeferTake(&d, 0);
    WhDeferWant(&d, WH_DEFER_NODES, WH_WAIT_PNP);
    WhDeferLeave(&d, WH_DEFER_NODES, 0, 1);
    CHECK(d.State[NODES] == WH_PHASE_PARKED);
    WhDeferQueue(&d, WH_DEFER_NODES);
    CHECK(d.State[NODES] == WH_PHASE_RUNNABLE && !d.Wait[NODES]);
    /* A retry phase left naming nothing it waits for stays runnable. */
    WhDeferTake(&d, 0);
    WhDeferLeave(&d, WH_DEFER_NODES, 0, 1);
    CHECK(d.State[NODES] == WH_PHASE_RUNNABLE);
    /* A success clears only its own phase's wait. */
    WhDeferQueue(&d, WH_DEFER_ALL);
    WhDeferTake(&d, 0);
    WhDeferWant(&d, WH_DEFER_NODES, WH_WAIT_PNP);
    WhDeferWant(&d, WH_DEFER_PCI, WH_WAIT_PNP);
    WhDeferGot(&d, WH_DEFER_PCI, WH_WAIT_PNP);
    CHECK(d.Wait[NODES] == WH_WAIT_PNP && !d.Wait[PCI]);
    /* A release while taken is kept for the phase still waiting for it. */
    CHECK(!WhDeferRelease(&d, WH_WAIT_PNP));
    CHECK(d.Released[NODES] == WH_WAIT_PNP && !d.Released[PCI]);
    WhDeferLeave(&d, WH_DEFER_ALL, WH_DEFER_PCI, 1);
    CHECK(d.State[NODES] == WH_PHASE_RUNNABLE && d.State[PCI] == WH_PHASE_IDLE && WhDeferRunnable(&d));
    /* A want or a release for an idle phase changes nothing. */
    WhDeferTake(&d, 0);
    WhDeferLeave(&d, WH_DEFER_NODES, WH_DEFER_NODES, 1);
    WhDeferWant(&d, WH_DEFER_ALL, WH_WAIT_PNP);
    CHECK(!WhDeferRelease(&d, WH_WAIT_PNP) && !WhDeferPending(&d) && !d.Wait[NODES] && !d.Wait[PCI]);
}

/* One retry pass over both phases, as hostNewPnp makes it, with one holder
 * of each resource that frees it and then calls the release. The nodes try
 * registration, then the PnP lock; PCI looks for the probe's answer, then
 * tries the PnP lock. A phase's own success holds the lock, frees it and
 * releases it too. Every position of each holder's free and release among
 * the steps is run; after all of them no phase may be parked (everything
 * is free and every release has come). */
enum { STEP_TAKE, STEP_N_WANT_REG, STEP_N_TRY_REG, STEP_N_WANT_PNP, STEP_N_TRY_PNP,
       STEP_P_WANT_PROBE, STEP_P_TRY_PROBE, STEP_P_WANT_PNP, STEP_P_TRY_PNP, STEP_LEAVE, STEPS };

typedef struct {
    int Free[3], Releases[3];          /* per resource: freed, releases still owed */
} WORLD;

static void holderEvent(WH_DEFER *d, WORLD *w, int event, int *runnable)
{
    int r = event / 2;
    unsigned long resource = r == 0 ? WH_WAIT_REGISTRATION : r == 1 ? WH_WAIT_PNP : WH_WAIT_PROBE;
    if (event % 2 == 0) w->Free[r] = 1;
    else if (WhDeferRelease(d, resource)) *runnable = 1;
}

static unsigned long passes, parkedLost;

/* free[r] / release[r]: before which step the holder of r frees it and
 * calls its release (free <= release; STEPS: after the pass). */
static void runPass(const int *freeAt, const int *releaseAt)
{
    WH_DEFER d;
    WORLD w;
    unsigned long taken = 0, done = 0;
    int step, r, runnable = 0, nodesFailed = 0, pciFailed = 0, probeKnown;
    memset(&d, 0, sizeof(d));
    memset(&w, 0, sizeof(w));
    WhDeferQueue(&d, WH_DEFER_ALL);
    for (step = 0; step <= STEPS; ++step) {
        for (r = 0; r < 3; ++r) {
            if (freeAt[r] == step) holderEvent(&d, &w, r * 2, &runnable);
            if (releaseAt[r] == step) holderEvent(&d, &w, r * 2 + 1, &runnable);
        }
        switch (step) {
        case STEP_TAKE: taken = WhDeferTake(&d, 0); break;
        case STEP_N_WANT_REG: WhDeferWant(&d, WH_DEFER_NODES, WH_WAIT_REGISTRATION); break;
        case STEP_N_TRY_REG:
            if (w.Free[0]) WhDeferGot(&d, WH_DEFER_NODES, WH_WAIT_REGISTRATION);
            else nodesFailed = 1;
            break;
        case STEP_N_WANT_PNP: if (!nodesFailed) WhDeferWant(&d, WH_DEFER_NODES, WH_WAIT_PNP); break;
        case STEP_N_TRY_PNP:
            if (nodesFailed) break;
            if (w.Free[1]) {
                WhDeferGot(&d, WH_DEFER_NODES, WH_WAIT_PNP);
                done |= WH_DEFER_NODES;
                if (WhDeferRelease(&d, WH_WAIT_PNP)) runnable = 1;   /* its own unlock */
            } else nodesFailed = 1;
            break;
        case STEP_P_WANT_PROBE: WhDeferWant(&d, WH_DEFER_PCI, WH_WAIT_PROBE); break;
        case STEP_P_TRY_PROBE:
            probeKnown = w.Free[2];
            if (probeKnown) WhDeferGot(&d, WH_DEFER_PCI, WH_WAIT_PROBE);
            else pciFailed = 1;
            break;
        case STEP_P_WANT_PNP: if (!pciFailed) WhDeferWant(&d, WH_DEFER_PCI, WH_WAIT_PNP); break;
        case STEP_P_TRY_PNP:
            if (pciFailed) break;
            if (w.Free[1]) {
                WhDeferGot(&d, WH_DEFER_PCI, WH_WAIT_PNP);
                done |= WH_DEFER_PCI;
                if (WhDeferRelease(&d, WH_WAIT_PNP)) runnable = 1;
            } else pciFailed = 1;
            break;
        case STEP_LEAVE:
            WhDeferLeave(&d, taken, done, 1);
            /* The admission release: the worker is queued for what is runnable. */
            if (WhDeferRunnable(&d)) runnable = 1;
            break;
        }
    }
    ++passes;
    for (r = 0; r < WH_DEFER_COUNT; ++r)
        if (d.State[r] == WH_PHASE_PARKED) ++parkedLost;
    /* A phase not done is runnable, and the worker was queued for it. */
    if ((d.State[NODES] == WH_PHASE_RUNNABLE || d.State[PCI] == WH_PHASE_RUNNABLE) && !runnable) ++parkedLost;
    /* A done phase is idle. */
    if ((done & WH_DEFER_NODES) && d.State[NODES] != WH_PHASE_IDLE) ++parkedLost;
    if ((done & WH_DEFER_PCI) && d.State[PCI] != WH_PHASE_IDLE) ++parkedLost;
}

static void interleavings(void)
{
    int freeAt[3], releaseAt[3];
    for (freeAt[0] = 0; freeAt[0] <= STEPS; ++freeAt[0])
    for (releaseAt[0] = freeAt[0]; releaseAt[0] <= STEPS; ++releaseAt[0])
    for (freeAt[1] = 0; freeAt[1] <= STEPS; ++freeAt[1])
    for (releaseAt[1] = freeAt[1]; releaseAt[1] <= STEPS; ++releaseAt[1])
    for (freeAt[2] = 0; freeAt[2] <= STEPS; ++freeAt[2])
    for (releaseAt[2] = freeAt[2]; releaseAt[2] <= STEPS; ++releaseAt[2])
        runPass(freeAt, releaseAt);
    CHECK(passes > 100000);
    CHECK(parkedLost == 0);
}

/* Once parked, a phase wakes only on its own resource's release, however
 * many releases of the others come. */
static void parkedWakesOnlyOnItsOwn(void)
{
    static const unsigned long resources[3] = { WH_WAIT_REGISTRATION, WH_WAIT_PNP, WH_WAIT_PROBE };
    int i, j;
    for (i = 0; i < 3; ++i) {
        WH_DEFER d;
        memset(&d, 0, sizeof(d));
        WhDeferQueue(&d, WH_DEFER_PCI);
        WhDeferTake(&d, 0);
        WhDeferWant(&d, WH_DEFER_PCI, resources[i]);
        WhDeferLeave(&d, WH_DEFER_PCI, 0, 1);
        for (j = 0; j < 3; ++j) {
            if (j == i) continue;
            CHECK(!WhDeferRelease(&d, resources[j]) && d.State[PCI] == WH_PHASE_PARKED);
        }
        CHECK(WhDeferRelease(&d, resources[i]) && d.State[PCI] == WH_PHASE_RUNNABLE);
        /* A second release finds nothing parked. */
        CHECK(!WhDeferRelease(&d, resources[i]));
    }
}

static void answers(void)
{
    WH_DEFER_ANSWER a;
    unsigned long older, newer, pass;
    memset(&a, 0, sizeof(a));
    pass = a.Pass;
    older = WhAnswerSample(&a);
    newer = WhAnswerSample(&a);
    CHECK(newer > older);
    /* The newer sample answers first; the older one cannot replace it. */
    CHECK(WhAnswerOffer(&a, pass, newer) && a.Known && a.Seq == newer);
    CHECK(!WhAnswerOffer(&a, pass, older) && a.Seq == newer);
    CHECK(!WhAnswerOffer(&a, pass, newer));
    /* In order, the later one replaces the earlier. */
    older = WhAnswerSample(&a);
    CHECK(WhAnswerOffer(&a, pass, older) && a.Seq == older);
    /* The pass ends: the answer goes, and one sampled for it is refused. */
    newer = WhAnswerSample(&a);
    WhAnswerPassEnd(&a);
    CHECK(!a.Known && a.Pass == pass + 1);
    CHECK(!WhAnswerOffer(&a, pass, newer) && !a.Known);
    /* The new pass takes one of its own, even sampled before an older
     * pass's latest (sequence numbers only order samples). */
    CHECK(WhAnswerOffer(&a, pass + 1, older) && a.Known);
}

/* The pending pass's retry probe: one at a time, none once answered, and
 * one left from a finished pass neither holds up the next nor releases. */
static void probes(void)
{
    WH_DEFER_ANSWER a;
    unsigned long first, second;
    memset(&a, 0, sizeof(a));
    first = WhAnswerProbeStart(&a);
    CHECK(first && !WhAnswerProbeStart(&a));
    /* The pass ends with its probe still out: the next pass starts its own. */
    WhAnswerPassEnd(&a);
    second = WhAnswerProbeStart(&a);
    CHECK(second && second != first);
    /* The old probe answers: refused, and it is not the pass's probe. */
    CHECK(!WhAnswerOffer(&a, a.Pass - 1, WhAnswerSample(&a)) && !WhAnswerProbeDone(&a, first));
    CHECK(a.Probe == second);
    /* The pass's own answers and is done; no further probe once known. */
    CHECK(WhAnswerOffer(&a, a.Pass, WhAnswerSample(&a)) && WhAnswerProbeDone(&a, second));
    CHECK(!a.Probe && !WhAnswerProbeStart(&a) && !WhAnswerProbeDone(&a, second) && !WhAnswerProbeDone(&a, 0));
    /* A probe never started (no memory) gives the slot back. */
    WhAnswerPassEnd(&a);
    first = WhAnswerProbeStart(&a);
    CHECK(WhAnswerProbeDone(&a, first) && WhAnswerProbeStart(&a));
    /* Numbers never repeat 0 when they wrap. */
    memset(&a, 0, sizeof(a));
    a.NextProbe = ~0UL;
    CHECK(WhAnswerProbeStart(&a) == 1);
}

int main(void)
{
    transitions();
    interleavings();
    parkedWakesOnlyOnItsOwn();
    answers();
    probes();
    printf("hdefer_test: %u checks, %u failures (%lu interleavings)\n", checks, failures, passes);
    return failures != 0;
}
