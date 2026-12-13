/* Windows 98 family guest probe: the native WMI provider name
 * IoWMIWriteEvent. The probe registers a device as a WMI provider, writes
 * one small single-instance event item and one item of 64 KB, and
 * deregisters. Logged only: each status (an XP SP3 reading is the
 * comparison) and whether the probe kept the buffer. The caller frees an
 * item only when the status is not STATUS_SUCCESS (WDK contract). The
 * provider answers no registration request, so the event's GUID is neither
 * advertised nor enabled: the readings are the statuses for a GUID no
 * consumer enabled, and the 64 KB item is the oversize case (above the
 * documented default limit); delivery of an enabled event is not read here.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <wmistr.h>
#define PROBE "WWE9WMIW"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__IoWMIRegistrationControl)(PDEVICE_OBJECT, ULONG);
extern NTSTATUS (NTAPI *_imp__IoWMIWriteEvent)(PVOID);

static const GUID guidE = { 0x5a17e9a1, 0x7d2b, 0x4c1e, { 0x9a, 0x51, 0x2e, 0x61, 0x0b, 0x9c, 0x44, 0x03 } };

static NTSTATUS NTAPI SystemControl(PDEVICE_OBJECT device, PIRP irp)
{
    NTSTATUS status = irp->IoStatus.Status;
    (void)device;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

/* One WNODE_SINGLE_INSTANCE event item of the given total size whose data
 * block is a ULONG pattern after the header. */
static PWNODE_SINGLE_INSTANCE MakeEvent(PDEVICE_OBJECT device, ULONG size)
{
    PWNODE_SINGLE_INSTANCE item;
    ULONG offset = (sizeof(WNODE_SINGLE_INSTANCE) + 7) & ~7UL;
    if (size < offset + sizeof(ULONG)) {
        return NULL;
    }
    item = (PWNODE_SINGLE_INSTANCE)ExAllocatePool(NonPagedPool, size);
    if (!item) {
        return NULL;
    }
    RtlZeroMemory(item, size);
    item->WnodeHeader.BufferSize = size;
    item->WnodeHeader.ProviderId = IoWMIDeviceObjectToProviderId(device);
    item->WnodeHeader.Guid = guidE;
    item->WnodeHeader.Flags = WNODE_FLAG_EVENT_ITEM | WNODE_FLAG_SINGLE_INSTANCE |
        WNODE_FLAG_STATIC_INSTANCE_NAMES;
    item->InstanceIndex = 0;
    item->DataBlockOffset = offset;
    item->SizeDataBlock = size - offset;
    *(ULONG *)((PUCHAR)item + offset) = 0x5a17e9a1;
    return item;
}

static void WriteOne(PDEVICE_OBJECT device, ULONG size, const char *what)
{
    PWNODE_SINGLE_INSTANCE item = MakeEvent(device, size);
    NTSTATUS status;
    if (!item) {
        E9Printf(PROBE ": no pool for %lu bytes\r\n", size);
        return;
    }
    E9Printf(PROBE ": write ", 0);
    E9Printf(what, 0);
    E9Printf(" size=%lu\r\n", size);
    status = _imp__IoWMIWriteEvent(item);
    LOG("write status", status);
    if (status != STATUS_SUCCESS) {
        ExFreePool(item);
        LOG("buffer freed by probe", 1);
    } else {
        LOG("buffer freed by probe", 0);
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    NTSTATUS status;
    PDEVICE_OBJECT device;

    (void)registry;
    BEGIN();
    driver->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = SystemControl;
    status = IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    CHECK(NT_SUCCESS(status));
    if (NT_SUCCESS(status)) {
        device->Flags &= ~DO_DEVICE_INITIALIZING;
        status = _imp__IoWMIRegistrationControl(device, WMIREG_ACTION_REGISTER);
        LOG("register status", status);
        WriteOne(device, 128, "small");
        WriteOne(device, 0x10000, "large");
        if (NT_SUCCESS(status)) {
            status = _imp__IoWMIRegistrationControl(device, WMIREG_ACTION_DEREGISTER);
            LOG("deregister status", status);
        }
        IoDeleteDevice(device);
    }
    FINISH();
}
