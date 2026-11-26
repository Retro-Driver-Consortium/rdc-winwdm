/* Host test of kernel/vxd_worker.c: the VMM worker's event, the 10 ms pass
 * and stop paths, the spin-lock and cancel-lock wrappers and IoCancelIrp.
 * The services the unit calls are the test's, as each stage-2 host test
 * supplies its own (kernel/vxd_host.h).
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

/* ------------------------------------------------- the services faked */

static int masked, maskCalls, restoreCalls;
static KIRQL nextMask;
static int scheduleCalls, cancelCalls;
static ULONG scheduleResult, lastCancelled;
static int drainCalls;
static NTSTATUS lastDrain;
static int queryCalls;
static int queryResult;

KIRQL WK_CDECL WkMaskInterrupts(void)
{
    ++maskCalls;
    masked = 1;
    return nextMask++;
}

void WK_CDECL WkRestoreInterrupts(KIRQL previous)
{
    (void)previous;
    ++restoreCalls;
    masked = 0;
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

static void reset(void)
{
    masked = 0;
    maskCalls = restoreCalls = 0;
    nextMask = (KIRQL)0xA5;      /* a value a KIRQL byte holds */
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
}

int main(void)
{
    KSPIN_LOCK lock;
    KIRQL previous;
    IRP irp;
    IO_STACK_LOCATION stack;
    PDEVICE_OBJECT device = (PDEVICE_OBJECT)(ULONG_PTR)0x1234;

    /* The worker's event: a refused schedule is tried again, a scheduled one
     * is not, the pass clears it and drains with success, and stop cancels a
     * pending event and refuses new ones. */
    reset();
    CHECK(WkStartWorker() == STATUS_SUCCESS);
    CHECK(scheduleCalls == 0 && drainCalls == 0);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 1);
    CHECK(WkWakeWorker() == FALSE);
    CHECK(scheduleCalls == 2);
    scheduleResult = 7;
    CHECK(WkWakeWorker() == TRUE);
    CHECK(scheduleCalls == 3);
    CHECK(WkWakeWorker() == TRUE);
    CHECK(scheduleCalls == 3);
    queryResult = 1;
    CHECK(WkRunEvent() == 1);
    CHECK(queryCalls == 1);
    CHECK(drainCalls == 1);
    CHECK(lastDrain == STATUS_SUCCESS);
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

    /* The spin-lock wrappers: the lock taken, the state found returned, the
     * lock given back and the state restored. */
    reset();
    KeInitializeSpinLock(&lock);
    CHECK(lock == 0);
    previous = KfAcquireSpinLock(&lock);
    CHECK(lock == 1);
    CHECK(previous == (KIRQL)0xA5);
    CHECK(masked == 1);
    KfReleaseSpinLock(&lock, previous);
    CHECK(lock == 0);
    CHECK(masked == 0);
    IoAcquireCancelSpinLock(&previous);
    CHECK(previous == (KIRQL)0xA6);
    CHECK(masked == 1);
    IoReleaseCancelSpinLock(previous);
    CHECK(masked == 0);
    CHECK(maskCalls == restoreCalls);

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
    CHECK(IoCancelIrp(&irp) == TRUE);
    CHECK(irp.Cancel == TRUE);
    CHECK(cancelRoutineCalls == 1);
    CHECK(lastCancelDevice == device);
    CHECK(lastCancelIrp == &irp);
    CHECK(irp.CancelRoutine == NULL);
    CHECK(irp.CancelIrql == (KIRQL)0xA5);
    CHECK(lastCancelIrql == (KIRQL)0xA5);
    CHECK(maskCalls == restoreCalls);
    CHECK(masked == 0);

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

    if (failures) {
        printf("FAIL: %d of %d worker checks\n", failures, checks);
        return 1;
    }
    printf("PASS: %d worker checks: the event is scheduled once and cleared by the pass, stop cancels "
           "and refuses it, the lock wrappers restore the state they found, and IoCancelIrp runs the "
           "routine with the current stack's device.\n", checks);
    return 0;
}
