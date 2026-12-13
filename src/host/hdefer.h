/* The deferred start phases' state (design record 0035), touching nothing
 * of the system, for the build host's test (qa/hdefer_test.c). The caller
 * holds WhGlobalLock around every call.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HDEFER_H
#define WINWDM_HDEFER_H

/* The phases, as bits: the nodes with no driver, then the PCI functions. */
#define WH_DEFER_NODES 1UL
#define WH_DEFER_PCI 2UL
#define WH_DEFER_ALL 3UL
#define WH_DEFER_COUNT 2

/* What a phase can wait for, as bits. */
#define WH_WAIT_REGISTRATION 1UL
#define WH_WAIT_PNP 2UL
#define WH_WAIT_PROBE 4UL

/* Idle: nothing to do. Runnable: the worker or a request runs it next.
 * Taken: one of them is running it. Parked: the retry left it on what
 * Wait names, and only a release of that makes it runnable again. */
enum { WH_PHASE_IDLE, WH_PHASE_RUNNABLE, WH_PHASE_TAKEN, WH_PHASE_PARKED };

/* Wait: for a taken phase, what it is trying or found busy, asked for
 * before the try; for a parked one, what it waits for. Released: releases
 * of what a taken phase waits for that came while it was taken, so none
 * is lost when it is left. */
typedef struct {
    unsigned char State[WH_DEFER_COUNT];
    unsigned long Wait[WH_DEFER_COUNT];
    unsigned long Released[WH_DEFER_COUNT];
} WH_DEFER;

static __inline unsigned long WhDeferBit(int i) { return 1UL << i; }

/* Phases made runnable; a parked one too (a new load needs it again). */
static __inline void WhDeferQueue(WH_DEFER *d, unsigned long phases)
{
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if ((phases & WhDeferBit(i)) && d->State[i] != WH_PHASE_TAKEN) {
            d->State[i] = WH_PHASE_RUNNABLE;
            d->Wait[i] = 0;
        }
}

/* Takes the runnable phases, and the parked ones as well for a request
 * (all), which waits on its own deadline; returns those taken. */
static __inline unsigned long WhDeferTake(WH_DEFER *d, int all)
{
    unsigned long taken = 0;
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if (d->State[i] == WH_PHASE_RUNNABLE || (all && d->State[i] == WH_PHASE_PARKED)) {
            d->State[i] = WH_PHASE_TAKEN;
            d->Wait[i] = d->Released[i] = 0;
            taken |= WhDeferBit(i);
        }
    return taken;
}

/* Before a try: the phase will wait for this if the try finds it busy. */
static __inline void WhDeferWant(WH_DEFER *d, unsigned long phase, unsigned long resource)
{
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if ((phase & WhDeferBit(i)) && d->State[i] == WH_PHASE_TAKEN) d->Wait[i] |= resource;
}

/* The try succeeded: only this phase stops waiting for it. */
static __inline void WhDeferGot(WH_DEFER *d, unsigned long phase, unsigned long resource)
{
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if (phase & WhDeferBit(i)) {
            d->Wait[i] &= ~resource;
            d->Released[i] &= ~resource;
        }
}

/* A release of resource: a phase parked on it becomes runnable, a taken
 * one waiting for it keeps the release. Returns nonzero if a phase became
 * runnable (the worker is queued). */
static __inline int WhDeferRelease(WH_DEFER *d, unsigned long resource)
{
    int i, runnable = 0;
    for (i = 0; i < WH_DEFER_COUNT; ++i) {
        if (!(d->Wait[i] & resource)) continue;
        if (d->State[i] == WH_PHASE_PARKED) {
            d->State[i] = WH_PHASE_RUNNABLE;
            d->Wait[i] = 0;
            runnable = 1;
        } else if (d->State[i] == WH_PHASE_TAKEN) d->Released[i] |= resource;
    }
    return runnable;
}

/* Taken phases given back: done ones idle; the others parked on what they
 * still wait for (park, the retry's) unless it was released meanwhile or
 * nothing is named, else runnable (a request's, its deadline passed). */
static __inline void WhDeferLeave(WH_DEFER *d, unsigned long taken, unsigned long done, int park)
{
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i) {
        if (!(taken & WhDeferBit(i)) || d->State[i] != WH_PHASE_TAKEN) continue;
        if (done & WhDeferBit(i)) {
            d->State[i] = WH_PHASE_IDLE;
            d->Wait[i] = 0;
        } else if (park && d->Wait[i] && !(d->Wait[i] & d->Released[i])) {
            d->State[i] = WH_PHASE_PARKED;
        } else {
            d->State[i] = WH_PHASE_RUNNABLE;
            d->Wait[i] = 0;
        }
        d->Released[i] = 0;
    }
}

static __inline int WhDeferRunnable(const WH_DEFER *d)
{
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if (d->State[i] == WH_PHASE_RUNNABLE) return 1;
    return 0;
}

/* Phases with work, in any state but idle. */
static __inline unsigned long WhDeferPending(const WH_DEFER *d)
{
    unsigned long phases = 0;
    int i;
    for (i = 0; i < WH_DEFER_COUNT; ++i)
        if (d->State[i] != WH_PHASE_IDLE) phases |= WhDeferBit(i);
    return phases;
}

/* The pending PCI pass's WINUSB answer. Pass: the pass it belongs to,
 * moved on when a pass finishes. Seq: when its sample was taken; every
 * sample takes the next from Next before it reads. Probe: the pending
 * pass's retry probe in flight (0: none), numbered from NextProbe; a probe
 * of a pass that has finished is no longer it, and holds up no later one. */
typedef struct {
    unsigned long Pass, Seq, Next, Probe, NextProbe;
    int Known;
} WH_DEFER_ANSWER;

static __inline unsigned long WhAnswerSample(WH_DEFER_ANSWER *a) { return ++a->Next; }

/* An answer sampled at seq for pass is taken only for the same pass and
 * only if no later sample's answer is held. */
static __inline int WhAnswerOffer(WH_DEFER_ANSWER *a, unsigned long pass, unsigned long seq)
{
    if (pass != a->Pass || (a->Known && seq <= a->Seq)) return 0;
    a->Known = 1;
    a->Seq = seq;
    return 1;
}

static __inline void WhAnswerPassEnd(WH_DEFER_ANSWER *a)
{
    a->Known = 0;
    a->Probe = 0;
    ++a->Pass;
}

/* A retry probe for the pending pass: its number, or 0 when the pass has
 * an answer or a probe of its own in flight. */
static __inline unsigned long WhAnswerProbeStart(WH_DEFER_ANSWER *a)
{
    if (a->Known || a->Probe) return 0;
    if (!++a->NextProbe) ++a->NextProbe;
    a->Probe = a->NextProbe;
    return a->Probe;
}

/* A retry probe done (or never started): nonzero only for the pending
 * pass's own, which releases the phase waiting for it. */
static __inline int WhAnswerProbeDone(WH_DEFER_ANSWER *a, unsigned long probe)
{
    if (!probe || probe != a->Probe) return 0;
    a->Probe = 0;
    return 1;
}

#endif
