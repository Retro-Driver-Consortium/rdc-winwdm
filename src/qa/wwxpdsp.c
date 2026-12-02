/* Guest probe for the XP dispatcher and interlocked call forms.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#undef KeAcquireSpinLock
#undef KeReleaseSpinLock
#undef KeReadStateMutex
NTHALAPI VOID NTAPI KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old);
NTHALAPI VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old);
NTKERNELAPI LONG NTAPI KeReadStateMutex(PRKMUTEX mutex);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    KMUTEX mutex;
    KSPIN_LOCK lock = 0;
    KIRQL old, before;
    LONG value = 1;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    KeInitializeMutex(&mutex, 0);
    if (KeReadStateMutex(&mutex) != 1) ++failures;
    before = KeRaiseIrqlToDpcLevel();
    if (before != PASSIVE_LEVEL || KeGetCurrentIrql() != DISPATCH_LEVEL) ++failures;
    KeLowerIrql(before);
    KeAcquireSpinLock(&lock, &old);
    if (old != before || KeGetCurrentIrql() != DISPATCH_LEVEL) ++failures;
    KeReleaseSpinLock(&lock, old);
    if (KeGetCurrentIrql() != before) ++failures;
    if (Exfi386InterlockedDecrementLong(&value) != ResultZero || value != 0) ++failures;
    if (Exfi386InterlockedDecrementLong(&value) != ResultNegative || value != -1) ++failures;
    if (InterlockedExchangeAdd(&value, 3) != -1 || value != 2) ++failures;
    DbgPrint("WWXPDSP: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
