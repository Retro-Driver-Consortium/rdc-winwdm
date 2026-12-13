/* Host test of the NT 3.1 and 3.50 KePulseEvent (src/host/hdispatcher.h;
 * record 0090, section 3.4): a model of the kernels' KeSetEvent with Wait
 * TRUE, which returns holding the dispatcher lock, and of the wait that
 * consumes that hold.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "ntddk.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

static KIRQL irql, waitIrql;
static BOOLEAN locked;
static int waiters, satisfied, seenIncrement, sets, waits;
static PRKEVENT pulsed;
/* A kernel APC delivered inside the releasing wait, which then tests the
 * wait's object again: here it signals the pulsed event in between. */
static BOOLEAN apcSetsPulsed;

static VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    memset(event, 0, sizeof(*event));
    event->Header.Type = (UCHAR)type;
    event->Header.SignalState = state;
}

/* NT 3.1 and 3.50: lock, set, satisfy the waiters if it was clear, and
 * with Wait TRUE keep the lock and raised IRQL for the next wait. */
static LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    LONG old = event->Header.SignalState;
    CHECK(!locked);
    ++sets;
    waitIrql = irql;
    irql = DISPATCH_LEVEL;
    locked = TRUE;
    event->Header.SignalState = 1;
    if (!old && waiters) {
        satisfied += event->Header.Type == SynchronizationEvent ? 1 : waiters;
        waiters = event->Header.Type == SynchronizationEvent ? waiters - 1 : 0;
        if (event->Header.Type == SynchronizationEvent) event->Header.SignalState = 0;
        seenIncrement = increment;
    }
    if (!wait) {
        locked = FALSE;
        irql = waitIrql;
    }
    return old;
}

static NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PRKEVENT event = object;
    NTSTATUS status = STATUS_TIMEOUT;
    CHECK(reason == Executive && mode == KernelMode && !alertable);
    CHECK(locked && irql == DISPATCH_LEVEL);
    CHECK(timeout && timeout->QuadPart == 0);
    ++waits;
    /* The pulse is complete before the hold ends. */
    CHECK(pulsed && pulsed->Header.SignalState == 0);
    if (apcSetsPulsed) {
        locked = FALSE;
        irql = waitIrql;
        pulsed->Header.SignalState = 1;
        locked = TRUE;
        irql = DISPATCH_LEVEL;
    }
    CHECK(event != pulsed);
    if (event->Header.SignalState) {
        status = STATUS_SUCCESS;
        if (event->Header.Type == SynchronizationEvent) event->Header.SignalState = 0;
    }
    locked = FALSE;
    irql = waitIrql;
    return status;
}

#include "../host/hdispatcher.h"

static LONG pulse(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    pulsed = event;
    return kePulseEventEarly(event, increment, wait);
}

int main(void)
{
    KEVENT event;

    /* Binding: only where the kernel lacks it, NT 3.1 and 3.50. */
    CHECK(WhPulseEventHosted(0x0310, 0));
    CHECK(WhPulseEventHosted(0x0350, 0));
    CHECK(!WhPulseEventHosted(0, 0));
    CHECK(!WhPulseEventHosted(0x0351, 0));
    CHECK(!WhPulseEventHosted(0x0400, 0));
    CHECK(!WhPulseEventHosted(0x0310, 1));

    /* A notification event with waiters: all satisfied, left clear, the
     * hold ended by a wait that is not on the pulsed event. */
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    waiters = 3;
    irql = PASSIVE_LEVEL;
    CHECK(pulse(&event, 2, FALSE) == 0);
    CHECK(satisfied == 3 && seenIncrement == 2 && !waiters);
    CHECK(!locked && irql == PASSIVE_LEVEL && event.Header.SignalState == 0);
    CHECK(sets == 1 && waits == 1);

    /* A synchronization event: one waiter satisfied. */
    KeInitializeEvent(&event, SynchronizationEvent, FALSE);
    waiters = 2;
    satisfied = 0;
    CHECK(pulse(&event, 1, FALSE) == 0);
    CHECK(satisfied == 1 && waiters == 1 && event.Header.SignalState == 0);

    /* Already signalled: the previous state, no waiter test, left clear. */
    event.Header.SignalState = 1;
    satisfied = 0;
    CHECK(pulse(&event, 0, FALSE) == 1);
    CHECK(satisfied == 0 && event.Header.SignalState == 0 && !locked);

    /* Wait TRUE: the hold passes to the caller's next wait at the caller's
     * level, the event already clear. */
    irql = APC_LEVEL;
    waits = 0;
    CHECK(pulse(&event, 0, TRUE) == 0);
    CHECK(locked && irql == DISPATCH_LEVEL && waitIrql == APC_LEVEL);
    CHECK(event.Header.SignalState == 0 && waits == 0);
    {
        KEVENT other;
        LARGE_INTEGER zero;
        KeInitializeEvent(&other, NotificationEvent, FALSE);
        zero.QuadPart = 0;
        CHECK(KeWaitForSingleObject(&other, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
    }
    CHECK(!locked && irql == APC_LEVEL);

    /* A kernel APC in the releasing wait that sets the event: the release
     * waits on its own event, so the new signal stays for its waiter. */
    irql = PASSIVE_LEVEL;
    KeInitializeEvent(&event, SynchronizationEvent, FALSE);
    apcSetsPulsed = TRUE;
    CHECK(pulse(&event, 0, FALSE) == 0);
    apcSetsPulsed = FALSE;
    CHECK(event.Header.SignalState == 1 && !locked && irql == PASSIVE_LEVEL);

    printf("hdispatcher: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
