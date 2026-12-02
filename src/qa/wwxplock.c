/* Windows 95 queued-lock guest probe for the WK_IOCTL_LOAD test rig.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "../kernel/wdxpqlock.h"

/* The same named COFF import slots as wdm110_test.c. Call through the
 * actual XP x86 fastcall types regardless of the build DDK's declarations. */
extern WK_XP_QUEUE_ACQUIRE _imp__KeAcquireInStackQueuedSpinLock;
extern WK_XP_QUEUE_RELEASE _imp__KeReleaseInStackQueuedSpinLock;
extern WK_XP_QUEUE_ACQUIRE _imp__KeAcquireInStackQueuedSpinLockAtDpcLevel;
extern WK_XP_QUEUE_RELEASE _imp__KeReleaseInStackQueuedSpinLockFromDpcLevel;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    KSPIN_LOCK outerLock = 0, innerLock = 0;
    KLOCK_QUEUE_HANDLE outer, inner;
    BOOLEAN passed;

    (void)driver;
    (void)registry;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return STATUS_INVALID_DEVICE_STATE;

    _imp__KeAcquireInStackQueuedSpinLock(&outerLock, &outer);
    passed = (BOOLEAN)(KeGetCurrentIrql() == DISPATCH_LEVEL &&
                       outer.OldIrql == PASSIVE_LEVEL &&
                       outerLock == (KSPIN_LOCK)(ULONG_PTR)&outer.LockQueue);

    _imp__KeAcquireInStackQueuedSpinLockAtDpcLevel(&innerLock, &inner);
    passed = (BOOLEAN)(passed && KeGetCurrentIrql() == DISPATCH_LEVEL &&
                       innerLock == (KSPIN_LOCK)(ULONG_PTR)&inner.LockQueue);
    _imp__KeReleaseInStackQueuedSpinLockFromDpcLevel(&inner);
    passed = (BOOLEAN)(passed && KeGetCurrentIrql() == DISPATCH_LEVEL && innerLock == 0);

    _imp__KeReleaseInStackQueuedSpinLock(&outer);
    passed = (BOOLEAN)(passed && KeGetCurrentIrql() == PASSIVE_LEVEL && outerLock == 0);
    DbgPrint("WWXPLOCK: queued lock and IRQL checks %s\r\n", passed ? "PASS" : "FAIL");
    return passed ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}
