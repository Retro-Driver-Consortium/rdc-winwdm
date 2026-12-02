/* Guest probe for the XP processor mask and targeted DPC ABI.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

/* The reading uses one active processor. Holding dispatch IRQL keeps the
 * target queue from running until we cancel the two stack-owned DPCs. */
static VOID NTAPI unexpectedDpc(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    (void)dpc;
    (void)context;
    (void)arg1;
    (void)arg2;
    DbgPrint("WWXPDPC: callback ran before cancellation\r\n");
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    KAFFINITY mask = KeQueryActiveProcessors();
    KDPC medium, high;
    KIRQL old;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    if (mask == 1) {
        KeInitializeDpc(&medium, unexpectedDpc, NULL);
        KeInitializeDpc(&high, unexpectedDpc, NULL);
        KeSetTargetProcessorDpc(&medium, 0);
        KeSetTargetProcessorDpc(&high, 0);
        KeSetImportanceDpc(&medium, MediumImportance);
        KeSetImportanceDpc(&high, HighImportance);
        old = KeRaiseIrqlToDpcLevel();
        if (!KeInsertQueueDpc(&medium, NULL, NULL)) ++failures;
        if (!KeInsertQueueDpc(&high, NULL, NULL)) ++failures;
        if (KeInsertQueueDpc(&high, NULL, NULL)) ++failures;
        if (!KeRemoveQueueDpc(&high)) ++failures;
        if (!KeRemoveQueueDpc(&medium)) ++failures;
        if (KeRemoveQueueDpc(&medium)) ++failures;
        KeLowerIrql(old);
    } else {
        ++failures;
    }
    DbgPrint("WWXPDPC: mask=%08lx failures=%lu\r\n", (ULONG)mask, failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
