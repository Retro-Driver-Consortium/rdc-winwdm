/* Host test of kernel/vxd_worker.c: the VMM worker's event, the 10 ms pass
 * and stop paths, the spin-lock and cancel-lock wrappers and IoCancelIrp.
 * The services the unit calls are the test's, as each stage-2 host test
 * supplies its own (kernel/vxd_host.h).
 *
 * The interrupt stand-in models the state instead of only recording calls:
 * WkMaskInterrupts returns what the VMM's own routine returns (vxd.asm:
 * PASSIVE_LEVEL 0 when interrupts were enabled, DISPATCH_LEVEL 2 when they
 * were already masked) and keeps each saved state in order;
 * WkRestoreInterrupts enables interrupts only for 0, as the VMM's does, and
 * records a restore whose argument is not the state its mask found. A path
 * that discards the saved state, restores the wrong one, or enters with
 * interrupts already masked is therefore seen.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "ntddk.h"
#include "wkcc.h"
#include "queue.h"

/* The VMM's event entry (vxd.asm), as the unit implements it. */
int WK_CDECL WkRunEvent(void);

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* What WkMaskInterrupts gives (vxd.asm): the state it found. */
#define IRQL_WAS_ON  ((KIRQL)0)      /* PASSIVE_LEVEL: interrupts were enabled */
#define IRQL_WAS_OFF ((KIRQL)2)      /* DISPATCH_LEVEL: they were already masked */

/* ------------------------------------------------- the services faked */

static int masked, maskCalls, restoreCalls, badRestores;
static KIRQL saved[8];
static int savedDepth;
static int scheduleCalls, cancelCalls;
static ULONG scheduleResult, lastCancelled;
static int drainCalls;
static NTSTATUS lastDrain;
static int queryCalls;
static int queryResult;

KIRQL WK_CDECL WkMaskInterrupts(void)
{
    KIRQL previous = masked ? IRQL_WAS_OFF : IRQL_WAS_ON;
    ++maskCalls;
    if (savedDepth < (int)(sizeof(saved) / sizeof(saved[0])))
        saved[savedDepth] = previous;
    ++savedDepth;
    masked = 1;
    return previous;
}

void WK_CDECL WkRestoreInterrupts(KIRQL previous)
{
    ++restoreCalls;
    if (savedDepth <= 0 || savedDepth > (int)(sizeof(saved) / sizeof(saved[0]))
        || previous != saved[savedDepth - 1])
        ++badRestores;
    if (savedDepth > 0)
        --savedDepth;
    /* The routine leaves interrupts as they are for any other state (vxd.asm). */
    if (previous == IRQL_WAS_ON) masked = 0;
}

ULONG WK_CDECL WkScheduleEvent(void)
{
    ++scheduleCalls;
    return scheduleResult;
}

void WK_CDECL WkCancelEvent(ULONG event)
{
    ++cancelCalls;
    lastCancelled = event;
}

int WK_CDECL WkVxdQuery(void)
{
    ++queryCalls;
    return queryResult;
}

VOID WkDrainRequests(NTSTATUS status)
{
    ++drainCalls;
    lastDrain = status;
}

/* ------------------------------------------------------------- the tests */

static PDEVICE_OBJECT lastCancelDevice;
static PIRP lastCancelIrp;
static KIRQL lastCancelIrql;
static int cancelRoutineCalls;
static KSPIN_LOCK nestedLock;
static KIRQL nestedToken;
static int nestedSawMasked, nestedHeldAfterRelease;

/* As a driver's cancel routine does: the system cancel lock is held and the
 * IRQL IoCancelIrp recorded is the one to give it back with (kernel/csq.c's
 * cancel routine has the same first step). */
static VOID NTAPI cancelRoutine(PDEVICE_OBJECT device, PIRP irp)
{
    ++cancelRoutineCalls;
    lastCancelDevice = device;
    lastCancelIrp = irp;
    lastCancelIrql = irp->CancelIrql;
    IoReleaseCancelSpinLock(irp->CancelIrql);
}

/* A routine that takes a lock of its own while the cancel lock is held; the
 * inner lock must find interrupts masked and give that state back. */
static VOID NTAPI nestedCancelRoutine(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    ++cancelRoutineCalls;
    nestedSawMasked = masked;
    nestedToken = KfAcquireSpinLock(&nestedLock);
    KfReleaseSpinLock(&nestedLock, nestedToken);
    nestedHeldAfterRelease = masked;
    IoReleaseCancelSpinLock(irp->CancelIrql);
}

static void reset(void)
{
    masked = 0;
    maskCalls = restoreCalls = badRestores = 0;
    savedDepth = 0;
    scheduleCalls = cancelCalls = 0;
    scheduleResult = 0;
    lastCancelled = 0;
    drainCalls = 0;
    lastDrain = (NTSTATUS)0x7FFFFFFF;
    queryCalls = 0;
    queryResult = 0;
    cancelRoutineCalls = 0;
    lastCancelDevice = NULL;
    lastCancelIrp = NULL;
    lastCancelIrql = 0;
    nestedToken = 0;
    nestedSawMasked = nestedHeldAfterRelease = 0;
}

int main(void)
{
    KSPIN_LOCK lock, nested;
    KIRQL previous, inner, outer;
    IRP irp;
    IO_STACK_LOCATION stack;
    PDEVICE_OBJECT device = (PDEVICE_OBJECT)(ULONG_PTR)0x1234;

    /* The worker's event: a refused schedule is tried again, a scheduled one
     * is not, the pass clears it and drains with success, and stop cancels a
     * pending event and refuses new ones. A caller with interrupts enabled is
     * given them back by every entry. */
    reset();
    CHECK(WkStartWorker() == STATUS_SUCCESS);
    CHECK(scheduleCalls == 0 && drainCalls == 0);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 1);
    CHECK(masked == 0);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 2);
    CHECK(masked == 0);
    scheduleResult = 7;
    CHECK(WkWakeWorker() == TRUE);
    CHECK(scheduleCalls == 3);
    CHECK(masked == 0);
    CHECK(WkWakeWorker() == TRUE);
    CHECK(scheduleCalls == 3);
    queryResult = 1;
    CHECK(WkRunEvent() == 1);
    CHECK(queryCalls == 1);
    CHECK(drainCalls == 1);
    CHECK(lastDrain == STATUS_SUCCESS);
    CHECK(masked == 0);
    CHECK(badRestores == 0);
    CHECK(WkWakeWorker() == TRUE);
    CHECK(scheduleCalls == 4);
    WkStopWorker();
    CHECK(cancelCalls == 1 && lastCancelled == 7);
    CHECK(masked == 0);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 4);       /* stopping: no new event */
    CHECK(WkStartWorker() == STATUS_SUCCESS);
    CHECK(WkWakeWorker() == TRUE);   /* started again: a new event is asked for */
    CHECK(scheduleCalls == 5);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    /* A caller that enters with interrupts already masked gets them back
     * masked from every worker entry. */
    reset();
    CHECK(WkStartWorker() == STATUS_SUCCESS);
    outer = WkMaskInterrupts();
    CHECK(outer == IRQL_WAS_ON);
    CHECK(masked == 1);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 1);
    CHECK(masked == 1);
    CHECK(WkRunEvent() == 0);
    CHECK(masked == 1);
    WkStopWorker();
    CHECK(masked == 1);
    CHECK(badRestores == 0);
    WkRestoreInterrupts(outer);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    /* The spin-lock wrappers: the lock taken, the state found returned, the
     * lock given back and the state restored. */
    reset();
    KeInitializeSpinLock(&lock);
    CHECK(lock == 0);
    previous = KfAcquireSpinLock(&lock);
    CHECK(lock == 1);
    CHECK(previous == IRQL_WAS_ON);
    CHECK(masked == 1);
    KfReleaseSpinLock(&lock, previous);
    CHECK(lock == 0);
    CHECK(masked == 0);
    CHECK(badRestores == 0);

    /* Nested: the inner lock finds the state the outer one left and gives it
     * back; only the outer release enables interrupts. */
    KeInitializeSpinLock(&nested);
    previous = KfAcquireSpinLock(&lock);
    inner = KfAcquireSpinLock(&nested);
    CHECK(previous == IRQL_WAS_ON);
    CHECK(inner == IRQL_WAS_OFF);
    CHECK(masked == 1);
    KfReleaseSpinLock(&nested, inner);
    CHECK(nested == 0);
    CHECK(masked == 1);
    CHECK(badRestores == 0);
    KfReleaseSpinLock(&lock, previous);
    CHECK(lock == 0);
    CHECK(masked == 0);
    CHECK(badRestores == 0);

    /* A caller already masked takes and gives back a lock without enabling
     * interrupts. */
    outer = WkMaskInterrupts();
    CHECK(outer == IRQL_WAS_ON && masked == 1);
    previous = KfAcquireSpinLock(&lock);
    CHECK(previous == IRQL_WAS_OFF);
    KfReleaseSpinLock(&lock, previous);
    CHECK(masked == 1);
    WkRestoreInterrupts(outer);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    IoAcquireCancelSpinLock(&previous);
    CHECK(previous == IRQL_WAS_ON);
    CHECK(masked == 1);
    IoReleaseCancelSpinLock(previous);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    /* IoCancelIrp with a routine set: the routine runs with the current
     * stack's device and the cancel IRQL, and TRUE is given. */
    reset();
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    irp.StackCount = 2;
    irp.CurrentLocation = 2;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
    stack.DeviceObject = device;
    irp.CancelRoutine = cancelRoutine;
    irp.CancelIrql = (KIRQL)0x5A;    /* not a value the mask gives */
    CHECK(IoCancelIrp(&irp) == TRUE);
    CHECK(irp.Cancel == TRUE);
    CHECK(cancelRoutineCalls == 1);
    CHECK(lastCancelDevice == device);
    CHECK(lastCancelIrp == &irp);
    CHECK(irp.CancelRoutine == NULL);
    CHECK(irp.CancelIrql == IRQL_WAS_ON);
    CHECK(lastCancelIrql == IRQL_WAS_ON);
    CHECK(maskCalls == restoreCalls);
    CHECK(masked == 0);
    CHECK(badRestores == 0);

    /* Called by a caller already masked (as from a routine at raised IRQL),
     * the cancel lock's state is given back masked. */
    reset();
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    irp.StackCount = 2;
    irp.CurrentLocation = 2;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
    stack.DeviceObject = device;
    irp.CancelRoutine = cancelRoutine;
    irp.CancelIrql = (KIRQL)0x5A;
    outer = WkMaskInterrupts();
    CHECK(masked == 1);
    CHECK(IoCancelIrp(&irp) == TRUE);
    CHECK(irp.CancelIrql == IRQL_WAS_OFF);
    CHECK(lastCancelIrql == IRQL_WAS_OFF);
    CHECK(masked == 1);
    CHECK(badRestores == 0);
    WkRestoreInterrupts(outer);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    /* A routine that takes another lock while the cancel lock is held: the
     * inner lock finds interrupts masked and gives them back masked. */
    reset();
    KeInitializeSpinLock(&nestedLock);
    memset(&irp, 0, sizeof(irp));
    memset(&stack, 0, sizeof(stack));
    irp.StackCount = 2;
    irp.CurrentLocation = 2;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
    stack.DeviceObject = device;
    irp.CancelRoutine = nestedCancelRoutine;
    irp.CancelIrql = (KIRQL)0x5A;
    CHECK(IoCancelIrp(&irp) == TRUE);
    CHECK(cancelRoutineCalls == 1);
    CHECK(nestedSawMasked == 1);
    CHECK(nestedToken == IRQL_WAS_OFF);
    CHECK(nestedLock == 0);
    CHECK(nestedHeldAfterRelease == 1);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(badRestores == 0);

    /* No routine: FALSE, nothing called, and the cancel lock given back. */
    reset();
    memset(&irp, 0, sizeof(irp));
    irp.StackCount = 2;
    irp.CurrentLocation = 2;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
    CHECK(IoCancelIrp(&irp) == FALSE);
    CHECK(irp.Cancel == TRUE);
    CHECK(cancelRoutineCalls == 0);
    CHECK(maskCalls == restoreCalls);
    CHECK(masked == 0);
    CHECK(badRestores == 0);

    /* A stack location outside the packet: the routine sees no device. */
    reset();
    memset(&irp, 0, sizeof(irp));
    irp.StackCount = 2;
    irp.CurrentLocation = 3;
    irp.Tail.Overlay.CurrentStackLocation = &stack;
    stack.DeviceObject = device;
    irp.CancelRoutine = cancelRoutine;
    CHECK(IoCancelIrp(&irp) == TRUE);
    CHECK(cancelRoutineCalls == 1);
    CHECK(lastCancelDevice == NULL);
    CHECK(maskCalls == restoreCalls);
    CHECK(masked == 0);
    CHECK(badRestores == 0);

    if (failures) {
        printf("FAIL: %d of %d worker checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d worker checks: the event is scheduled once and cleared by the pass, stop cancels "
           "and refuses it, the lock wrappers give back the interrupt state they found (nested, and "
           "entered masked), and IoCancelIrp runs the routine with the current stack's device.\n", checks);
    return 0;
}
