/* WKCMPOW.SYS - Windows 95 APM and shutdown test function driver.
 * The QA rig sets the device software key's Mode DWORD: 0 observes, 1
 * vetoes standby (suspend is available to check recovery), 2 delays the
 * query past the host's bound, and 3 leaves both shutdown IRPs pending.
 * The IRP and registry contracts follow the Windows 2000 DDK's wdm.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

enum { Observe, VetoSleep, DelayQuery, HangShutdown };

typedef struct {
    PDEVICE_OBJECT Lower;
    ULONG Mode;
} EXT;

static NTSTATUS finish(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS pending(PIRP irp)
{
    IoMarkIrpPending(irp);
    return STATUS_PENDING;
}

static NTSTATUS readMode(PDEVICE_OBJECT pdo, ULONG *mode)
{
    UNICODE_STRING name;
    HANDLE key;
    ULONG bytes;
    struct {
        KEY_VALUE_PARTIAL_INFORMATION Value;
        ULONG Spare;
    } data;
    NTSTATUS status = IoOpenDeviceRegistryKey(pdo, PLUGPLAY_REGKEY_DRIVER, KEY_QUERY_VALUE, &key);
    if (!NT_SUCCESS(status)) return status;
    RtlInitUnicodeString(&name, L"Mode");
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, &data, sizeof(data), &bytes);
    ZwClose(key);
    if (!NT_SUCCESS(status)) return status;
    if (data.Value.Type != REG_DWORD || data.Value.DataLength != sizeof(*mode))
        return STATUS_INVALID_PARAMETER;
    RtlCopyMemory(mode, data.Value.Data, sizeof(*mode));
    return *mode <= HangShutdown ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    SYSTEM_POWER_STATE state = s->Parameters.Power.State.SystemState;
    if (s->Parameters.Power.Type == SystemPowerState &&
        (s->MinorFunction == IRP_MN_QUERY_POWER || s->MinorFunction == IRP_MN_SET_POWER)) {
        DbgPrint("WKCMPOW: power minor %u state %u action %u irql %u\n",
            s->MinorFunction, state, s->Parameters.Power.ShutdownType, KeGetCurrentIrql());
        if (s->MinorFunction == IRP_MN_QUERY_POWER &&
            state >= PowerSystemSleeping1 && state <= PowerSystemSleeping3) {
            if (e->Mode == VetoSleep && state == PowerSystemSleeping1) {
                DbgPrint("WKCMPOW: vetoing sleep query\n");
                PoStartNextPowerIrp(irp);
                return finish(irp, STATUS_UNSUCCESSFUL);
            }
            if (e->Mode == DelayQuery) {
                LARGE_INTEGER delay;
                if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
                    PoStartNextPowerIrp(irp);
                    return finish(irp, STATUS_INVALID_DEVICE_STATE);
                }
                /* The timed sender runs dispatch on its own thread. Give it
                 * time to withdraw, then let the PDO complete the late query. */
                delay.QuadPart = -120000000;
                DbgPrint("WKCMPOW: holding sleep query for 12 s\n");
                KeDelayExecutionThread(KernelMode, FALSE, &delay);
                DbgPrint("WKCMPOW: releasing sleep query\n");
            }
        }
        if (s->MinorFunction == IRP_MN_SET_POWER && state == PowerSystemShutdown &&
            e->Mode == HangShutdown) {
            DbgPrint("WKCMPOW: pending system power shutdown\n");
            return pending(irp);
        }
    }
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI shutdown(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    if (e->Mode != HangShutdown) return finish(irp, STATUS_SUCCESS);
    DbgPrint("WKCMPOW: pending IRP_MJ_SHUTDOWN\n");
    return pending(irp);
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
    NTSTATUS status;
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(e->Lower, irp);
    if (minor == IRP_MN_REMOVE_DEVICE) {
        if (e->Mode == HangShutdown) IoUnregisterShutdownNotification(device);
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
    }
    return status;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *e;
    ULONG mode;
    NTSTATUS status = readMode(pdo, &mode);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKCMPOW: reading Mode failed %08lx\n", status);
        return status;
    }
    status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    e->Mode = mode;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    if (mode == HangShutdown) {
        status = IoRegisterShutdownNotification(device);
        if (!NT_SUCCESS(status)) {
            IoDetachDevice(e->Lower);
            IoDeleteDevice(device);
            return status;
        }
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKCMPOW: device added, mode %lu\n", mode);
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)path;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->MajorFunction[IRP_MJ_SHUTDOWN] = shutdown;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
