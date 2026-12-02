/* Guest probe for the XP processor mask and targeted DPC ABI.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef struct {
    KDPC Medium, High;
} PROBE_DPCS;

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
    PDEVICE_OBJECT keeper = NULL;
    PROBE_DPCS *dpcs;
    BOOLEAN cancelled;
    KIRQL old;
    ULONG failures = 0;
    (void)registry;

    /* A device extension keeps the objects and image resident if a
     * cancellation fails. The VMM probe loader frees a device-less image. */
    if (mask == 1 && NT_SUCCESS(IoCreateDevice(driver, sizeof(*dpcs), NULL,
        FILE_DEVICE_UNKNOWN, 0, FALSE, &keeper))) {
        dpcs = keeper->DeviceExtension;
        KeInitializeDpc(&dpcs->Medium, unexpectedDpc, NULL);
        KeInitializeDpc(&dpcs->High, unexpectedDpc, NULL);
        KeSetTargetProcessorDpc(&dpcs->Medium, 0);
        KeSetTargetProcessorDpc(&dpcs->High, 0);
        KeSetImportanceDpc(&dpcs->Medium, MediumImportance);
        KeSetImportanceDpc(&dpcs->High, HighImportance);
        /* On one processor, holding dispatch IRQL prevents execution
         * until we have checked cancellation. */
        old = KeRaiseIrqlToDpcLevel();
        if (!KeInsertQueueDpc(&dpcs->Medium, NULL, NULL)) ++failures;
        if (!KeInsertQueueDpc(&dpcs->High, NULL, NULL)) ++failures;
        if (KeInsertQueueDpc(&dpcs->High, NULL, NULL)) ++failures;
        cancelled = KeRemoveQueueDpc(&dpcs->High);
        if (!cancelled) ++failures;
        if (!KeRemoveQueueDpc(&dpcs->Medium)) { ++failures; cancelled = FALSE; }
        if (KeRemoveQueueDpc(&dpcs->Medium)) ++failures;
        KeLowerIrql(old);
        if (cancelled) {
            IoDeleteDevice(keeper);
            keeper = NULL;
        }
    } else {
        ++failures;
    }
    DbgPrint("WWXPDPC: mask=%08lx failures=%lu\r\n", (unsigned long)mask, (unsigned long)failures);
    /* The failure count is the test result. A failed entry would let the
     * loader free the image while a missed cancellation may still run. */
    return failures && !keeper ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
