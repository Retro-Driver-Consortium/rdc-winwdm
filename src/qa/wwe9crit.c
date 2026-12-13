/* Windows 98 family guest probe: KeEnterCriticalRegion and KeLeaveCriticalRegion with a
 * queued normal kernel APC.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9CRIT"
#include "wwxpe9.h"

extern VOID (NTAPI *_imp__KeEnterCriticalRegion)(VOID);
extern VOID (NTAPI *_imp__KeLeaveCriticalRegion)(VOID);
extern PKTHREAD (NTAPI *_imp__KeGetCurrentThread)(VOID);
extern VOID (NTAPI *_imp__KeInitializeApc)(PKAPC, PKTHREAD, ULONG,
    PKKERNEL_ROUTINE, PKRUNDOWN_ROUTINE, PKNORMAL_ROUTINE, KPROCESSOR_MODE, PVOID);
extern BOOLEAN (NTAPI *_imp__KeInsertQueueApc)(PKAPC, PVOID, PVOID, KPRIORITY);
extern BOOLEAN (NTAPI *_imp__KeRemoveQueueApc)(PKAPC);

static KAPC apc;
static volatile ULONG phase, kernelPhase, ranPhase, runs, normalIrql;

static VOID NTAPI KernelRoutine(PKAPC queuedApc, PKNORMAL_ROUTINE *normal,
    PVOID *context, PVOID *arg1, PVOID *arg2)
{
    (void)queuedApc;
    (void)normal;
    (void)context;
    (void)arg1;
    (void)arg2;
    kernelPhase = phase;
}

static VOID NTAPI NormalRoutine(PVOID context, PVOID arg1, PVOID arg2)
{
    (void)context;
    (void)arg1;
    (void)arg2;
    normalIrql = KeGetCurrentIrql();
    ranPhase = phase;
    ++runs;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    LARGE_INTEGER pause;
    KIRQL initial;
    BOOLEAN queued;

    (void)driver;
    (void)registry;
    BEGIN();
    initial = KeGetCurrentIrql();
    LOG("irql start", initial);
    _imp__KeInitializeApc(&apc, _imp__KeGetCurrentThread(), 0,
                          KernelRoutine, NULL, NormalRoutine, KernelMode, NULL);
    _imp__KeEnterCriticalRegion();
    LOG("irql enter 1", KeGetCurrentIrql());
    _imp__KeEnterCriticalRegion();
    LOG("irql enter 2", KeGetCurrentIrql());
    phase = 1;
    queued = _imp__KeInsertQueueApc(&apc, NULL, NULL, 0);
    LOG("irql after queue", KeGetCurrentIrql());
    LOG("runs inside", runs);
    CHECK(queued && runs == 0);
    phase = 2;
    _imp__KeLeaveCriticalRegion();
    LOG("irql exit 1", KeGetCurrentIrql());
    LOG("runs after first exit", runs);
    CHECK(runs == 0);
    phase = 3;
    _imp__KeLeaveCriticalRegion();
    LOG("irql exit 2", KeGetCurrentIrql());
    LOG("runs after second exit", runs);
    CHECK(KeGetCurrentIrql() == initial);
    if (queued && runs == 0 && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        pause.QuadPart = -100000;
        KeDelayExecutionThread(KernelMode, FALSE, &pause);
    }
    if (queued && kernelPhase == 0)
        _imp__KeRemoveQueueApc(&apc);
    LOG("kernel APC phase", kernelPhase);
    LOG("normal APC phase", ranPhase);
    LOG("normal APC irql", normalIrql);
    CHECK(queued && runs == 1 && kernelPhase == 3 && ranPhase == 3);
    FINISH();
}

