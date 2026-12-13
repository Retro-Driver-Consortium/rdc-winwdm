/* Windows 98 family guest probe: IoAllocateWorkItem, IoQueueWorkItem and IoFreeWorkItem.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9WORKITEM"
#include "wwxpe9.h"

extern PIO_WORKITEM (NTAPI *_imp__IoAllocateWorkItem)(PDEVICE_OBJECT);
extern VOID (NTAPI *_imp__IoQueueWorkItem)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE,
    WORK_QUEUE_TYPE, PVOID);
extern VOID (NTAPI *_imp__IoFreeWorkItem)(PIO_WORKITEM);

static KEVENT done;
static PDEVICE_OBJECT expectedDevice;
static volatile ULONG ran, callbackIrql;
static volatile BOOLEAN sameDevice;

static VOID NTAPI Callback(PDEVICE_OBJECT device, PVOID context)
{
    sameDevice = device == expectedDevice;
    callbackIrql = KeGetCurrentIrql();
    _imp__IoFreeWorkItem(context);
    ++ran;
    KeSetEvent(&done, 0, FALSE);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PIO_WORKITEM item;
    NTSTATUS status;

    (void)registry;
    BEGIN();
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &expectedDevice);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        expectedDevice->Flags &= ~DO_DEVICE_INITIALIZING;
        item = _imp__IoAllocateWorkItem(expectedDevice);
        CHECK(item != NULL);
        if (item) {
            KeInitializeEvent(&done, NotificationEvent, FALSE);
            _imp__IoQueueWorkItem(item, Callback, DelayedWorkQueue, item);
            /* A timeout cannot cancel a queued work item. The rig's watchdog
             * can end a stalled guest without unmapping this live callback. */
            status = KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
            CHECK(status == STATUS_SUCCESS && ran == 1);
            CHECK(sameDevice && callbackIrql == PASSIVE_LEVEL);
        }
        IoDeleteDevice(expectedDevice);
    }
    FINISH();
}

