/* Windows 98 family guest probe: queue a custom target notification for a
 * root-enumerated PDO and check the callback lifetime refusal.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9R01"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__IoReportTargetDeviceChangeAsynchronous)(
    PDEVICE_OBJECT, PVOID, PDEVICE_CHANGE_COMPLETE_CALLBACK, PVOID);

static const GUID customEvent = { 0xcb3a4010, 0x46f0, 0x11d0, { 0xb0, 0x8f, 0, 0x60, 0x97, 0x13, 5, 0x3f } };
static volatile ULONG completeCalls;
static KTIMER addDeviceTimer;
static KDPC addDeviceWatchdog;
static BOOLEAN probeStarted;

static VOID NTAPI NoDevice(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc; (void)context; (void)first; (void)second;
    if (!probeStarted) {
        probeStarted = TRUE;
        CHECK(FALSE);
        LOG("failures", failures);
    }
}

static VOID Complete(PVOID context)
{
    (void)context;
    ++completeCalls;
}

static NTSTATUS NTAPI PassDown(PDEVICE_OBJECT device, PIRP irp)
{
    PDEVICE_OBJECT lower = *(PDEVICE_OBJECT *)device->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    BOOLEAN remove = stack->MajorFunction == IRP_MJ_PNP && stack->MinorFunction == IRP_MN_REMOVE_DEVICE;
    NTSTATUS status;

    if (stack->MajorFunction == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        IoSkipCurrentIrpStackLocation(irp);
        return PoCallDriver(lower, irp);
    }
    if (remove) IoDetachDevice(lower);
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(lower, irp);
    if (remove) IoDeleteDevice(device);
    return status;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT fdo, lower;
    TARGET_DEVICE_CUSTOM_NOTIFICATION notification;
    USHORT fixed = (USHORT)FIELD_OFFSET(TARGET_DEVICE_CUSTOM_NOTIFICATION, CustomDataBuffer);
    NTSTATUS status;
    KIRQL oldIrql;

    /* Serialize the single result with the DriverEntry watchdog on 9x. */
    KeRaiseIrql(DISPATCH_LEVEL, &oldIrql);
    if (probeStarted) {
        KeLowerIrql(oldIrql);
        return STATUS_UNSUCCESSFUL;
    }
    probeStarted = TRUE;
    KeCancelTimer(&addDeviceTimer);
    KeLowerIrql(oldIrql);

    status = IoCreateDevice(driver, sizeof(lower), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &fdo);
    CHECK(NT_SUCCESS(status));
    if (!NT_SUCCESS(status)) {
        LOG("failures", failures);
        return status;
    }
    lower = IoAttachDeviceToDeviceStack(fdo, pdo);
    CHECK(lower != NULL);
    if (!lower) {
        IoDeleteDevice(fdo);
        LOG("failures", failures);
        return STATUS_NO_SUCH_DEVICE;
    }
    *(PDEVICE_OBJECT *)fdo->DeviceExtension = lower;
    fdo->Flags |= DO_POWER_PAGABLE;
    fdo->Flags &= ~DO_DEVICE_INITIALIZING;

    notification.Version = 1;
    notification.Size = fixed;
    notification.Event = customEvent;
    notification.FileObject = NULL;
    notification.NameBufferOffset = -1;
    for (notification.Event.Data1 = 0xcb3a4006; notification.Event.Data1 <= 0xcb3a4008;
         ++notification.Event.Data1)
        CHECK(_imp__IoReportTargetDeviceChangeAsynchronous(pdo, &notification, NULL, NULL) ==
            STATUS_INVALID_DEVICE_REQUEST);
    notification.Event = customEvent;
    notification.Size = (USHORT)(fixed - 1);
    CHECK(_imp__IoReportTargetDeviceChangeAsynchronous(pdo, &notification, NULL, NULL) ==
        STATUS_INVALID_DEVICE_REQUEST);
    notification.Size = fixed;
    notification.NameBufferOffset = 1;
    CHECK(_imp__IoReportTargetDeviceChangeAsynchronous(pdo, &notification, NULL, NULL) ==
        STATUS_INVALID_DEVICE_REQUEST);
    notification.NameBufferOffset = -1;

    /* The single-CPU guest cannot run a passive worker until IRQL drops. */
    KeRaiseIrql(DISPATCH_LEVEL, &oldIrql);
    status = _imp__IoReportTargetDeviceChangeAsynchronous(pdo, &notification, Complete, NULL);
    CHECK(status == STATUS_NOT_SUPPORTED);
    status = _imp__IoReportTargetDeviceChangeAsynchronous(pdo, &notification, NULL, NULL);
    CHECK(status == STATUS_PENDING);
    CHECK(!completeCalls);
    KeLowerIrql(oldIrql);
    LOG("failures", failures);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG i;
    LARGE_INTEGER wait;
    (void)registry;
    checks = failures = 0;
    completeCalls = 0;
    probeStarted = FALSE;
    BEGIN();
    KeInitializeTimer(&addDeviceTimer);
    KeInitializeDpc(&addDeviceWatchdog, NoDevice, NULL);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        driver->MajorFunction[i] = PassDown;
    driver->DriverExtension->AddDevice = AddDevice;
    wait.QuadPart = -300000000;
    KeSetTimer(&addDeviceTimer, wait, &addDeviceWatchdog);
    return STATUS_SUCCESS;
}
