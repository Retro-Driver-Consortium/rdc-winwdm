/* Windows 98 guest probe: the HAL acquire and NTKERN delay as a driver
 * loaded the native way binds them. On SE and Me the HAL export raises to
 * 28; 98 FE has none and WKW120.VXD publishes the exact form there, which
 * raises to DISPATCH_LEVEL (record 0109, section 3.2). The logged level
 * says which form the load bound: the guest judge checks 2 on FE and 28 on
 * SE and Me, since one image cannot know its system.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9A1NT"
#include "wwxpe9.h"

#define WWE9_NATIVE_SYNCH_LEVEL 28
#define WWE9_PUBLISHED_SYNCH_LEVEL DISPATCH_LEVEL

extern KIRQL (FASTCALL *_imp__KeAcquireSpinLockRaiseToSynch)(PKSPIN_LOCK);
extern NTSTATUS (NTAPI *_imp__KeDelayExecutionThread)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    KSPIN_LOCK lock;
    LARGE_INTEGER interval;
    KIRQL initial, old, raised;
    NTSTATUS status;

    (void)driver;
    (void)registry;
    BEGIN();
    KeInitializeSpinLock(&lock);
    initial = KeGetCurrentIrql();
    old = _imp__KeAcquireSpinLockRaiseToSynch(&lock);
    raised = KeGetCurrentIrql();
    KeReleaseSpinLock(&lock, old);
    LOG("bound SYNCH_LEVEL", raised);
    CHECK(old == initial && (raised == WWE9_NATIVE_SYNCH_LEVEL ||
                             raised == WWE9_PUBLISHED_SYNCH_LEVEL) && KeGetCurrentIrql() == initial);
    interval.QuadPart = -2500000;
    status = _imp__KeDelayExecutionThread(KernelMode, FALSE, &interval);
    LOG("native elapsed-delay status", status);
    CHECK(status == STATUS_TIMEOUT);
    FINISH();
}
