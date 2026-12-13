/* Native WKN6 diagnostic dispatch over the route C host fakes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WK6SYS_NATIVE_DIAG_TEST
#define main wkn6sys_fixture
#include "wkn6sys_test.c"
#undef main

static int failDiagCreate, diagLink;
static unsigned diagCreates;

NTSTATUS NTAPI WdmlibIoCreateDeviceSecure(PDRIVER_OBJECT driver, ULONG bytes,
    PUNICODE_STRING name, ULONG type, ULONG characteristics, BOOLEAN exclusive,
    PCUNICODE_STRING sddl, LPCGUID classGuid, PDEVICE_OBJECT *device)
{
    static const WCHAR first[] = L"\\Device\\WKN6DIAG0";
    static const WCHAR second[] = L"\\Device\\WKN6DIAG1";
    static const WCHAR security[] = WK_DEVICESEC_DIAG_SDDL;
    CHECK(currentIrql == PASSIVE_LEVEL && !diagLink);
    CHECK(type == FILE_DEVICE_NETWORK && characteristics == FILE_DEVICE_SECURE_OPEN);
    CHECK(sddl->Length == sizeof(security) - sizeof(WCHAR) &&
        !memcmp(sddl->Buffer, security, sizeof(security)));
    CHECK(classGuid == &sysDiagClass && name->Length == sizeof(first) - sizeof(WCHAR));
    if (failDiagCreate) return STATUS_INSUFFICIENT_RESOURCES;
    if (!memcmp(name->Buffer, first, sizeof(first))) return STATUS_OBJECT_NAME_COLLISION;
    CHECK(!memcmp(name->Buffer, second, sizeof(second)));
    ++diagCreates;
    return IoCreateDevice(driver, bytes, NULL, type, characteristics, exclusive, device);
}

NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING device)
{
    static const WCHAR expected[] = L"\\DosDevices\\WKN6DIAG1";
    CHECK(currentIrql == PASSIVE_LEVEL && !diagLink);
    CHECK(link->Length == sizeof(expected) - sizeof(WCHAR) &&
        !memcmp(link->Buffer, expected, sizeof(expected)));
    CHECK(device->Buffer[device->Length / sizeof(WCHAR) - 1] == L'1');
    diagLink = 1;
    return STATUS_SUCCESS;
}

NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link)
{
    CHECK(currentIrql == PASSIVE_LEVEL && diagLink);
    CHECK(link->Buffer[link->Length / sizeof(WCHAR) - 1] == L'1');
    diagLink = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS dispatchDiag(PDEVICE_OBJECT device, PFILE_OBJECT file, UCHAR major,
    PIO_SECURITY_CONTEXT security, PVOID buffer, ULONG code, ULONG output, ULONG info)
{
    IRP irp = {0};
    KIRQL before = currentIrql;
    NTSTATUS status;
    irp.StackCount = irp.CurrentLocation = 1;
    irp.Current = &irp.Stack[0];
    irp.RequestorMode = UserMode;
    irp.Current->FileObject = file;
    irp.Current->MajorFunction = major;
    if (major == IRP_MJ_CREATE)
        irp.Current->Parameters.Create.SecurityContext = security;
    if (major == IRP_MJ_DEVICE_CONTROL) {
        irp.AssociatedIrp.SystemBuffer = buffer;
        irp.Current->Parameters.DeviceIoControl.IoControlCode = code;
        irp.Current->Parameters.DeviceIoControl.InputBufferLength = sizeof(WK_DIAG_REQUEST);
        irp.Current->Parameters.DeviceIoControl.OutputBufferLength = output;
    }
    status = sysDispatch(device, &irp);
    CHECK(irp.IoStatus.Status == status && irp.IoStatus.Information == info);
    CHECK(irp.CurrentLocation == 2 && currentIrql == before);
    return status;
}

int main(void)
{
    SYS_DRIVER route = {0};
    WK6_DRIVER image = {0};
    WK6_ADAPTER *first, *second;
    PDEVICE_OBJECT old, fresh;
    FILE_OBJECT reader = {0}, denied = {0};
    IO_SECURITY_CONTEXT read = {GENERIC_READ}, maximum = {0x02000000};
    WK_DIAG_REQUEST request = {sizeof(request), WK_DIAG_VERSION};
    WK_DIAG_REPLY reply;

    initLockOnce();
    KeInitializeSpinLock(&sysDiagLock);
    KeInitializeMutex(&route.DiagMutex, 0);
    route.Object = image.Object = &object;
    sysDrivers = &route;
    image.Refs = 2;
    Wk6DiagBind(WK_DIAG_ROUTE_C, sysDiagPublish);

    failDiagCreate = 1;
    sysDiagTake(&route);
    first = newAdapter(&image, NULL, NULL, 0);
    CHECK(first && !route.Diag && !first->DiagTicket.Generation);
    failDiagCreate = 0;
    sysDiagTake(&route);
    second = newAdapter(&image, NULL, NULL, 0);
    CHECK(second && route.Diag && route.DiagUsers == 2 && diagCreates == 1);
    CHECK(first->DiagTicket.Generation && second->DiagTicket.Generation);
    old = route.Diag->Device;

    CHECK(dispatchDiag(old, &denied, IRP_MJ_CREATE, NULL, NULL, 0, 0, 0) == STATUS_ACCESS_DENIED);
    CHECK(dispatchDiag(old, &denied, IRP_MJ_CREATE, &maximum, NULL, 0, 0, 0) == STATUS_ACCESS_DENIED);
    denied.RelatedFileObject = &reader;
    CHECK(dispatchDiag(old, &denied, IRP_MJ_CREATE, &read, NULL, 0, 0, 0) == STATUS_ACCESS_DENIED);
    CHECK(dispatchDiag(old, &reader, IRP_MJ_CREATE, &read, NULL, 0, 0, FILE_OPENED) == STATUS_SUCCESS);
    ObReferenceObject(old);                  /* The opened file pins the object. */

    memset(&reply, 0x55, sizeof(reply));
    memcpy(&reply, &request, sizeof(request));
    CHECK(dispatchDiag(old, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WKN_NDIS_SNAPSHOT, sizeof(reply) - 1, 0) == STATUS_BUFFER_TOO_SMALL);
    CHECK(!memcmp(&reply, &request, sizeof(request)) && reply.Count == 0x55555555);
    CHECK(dispatchDiag(old, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WK51_NDIS_SNAPSHOT, sizeof(reply), 0) == STATUS_INVALID_DEVICE_REQUEST);
    currentIrql = DISPATCH_LEVEL;
    CHECK(dispatchDiag(old, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WKN_NDIS_SNAPSHOT, sizeof(reply), 0) == STATUS_INVALID_DEVICE_STATE);
    currentIrql = PASSIVE_LEVEL;
    CHECK(dispatchDiag(old, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WKN_NDIS_SNAPSHOT, sizeof(reply), sizeof(reply)) == STATUS_SUCCESS);
    CHECK(reply.Count == 2 && reply.Rows[0].Route == WK_DIAG_ROUTE_C);
    CHECK(reply.Rows[0].Valid == WK_DIAG_OIDS && !reply.Rows[2].Provider);

    freeAdapter(first, 1);
    sysDiagDrop(&route);
    CHECK(route.Diag && route.DiagUsers == 1);
    sysDiagDrop(&route);
    CHECK(!route.Diag && !diagLink && old->Deleted && sysDiagDevicesRemain(&object));
    CHECK(!second->DiagTicket.Generation);
    CHECK(dispatchDiag(old, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WKN_NDIS_SNAPSHOT, sizeof(reply), 0) == STATUS_DELETE_PENDING);

    sysDiagTake(&route);
    CHECK(route.Diag && diagCreates == 2);
    fresh = route.Diag->Device;
    CHECK(fresh != old && second->DiagTicket.Generation);
    CHECK(dispatchDiag(fresh, &reader, IRP_MJ_DEVICE_CONTROL, NULL, &reply,
        IOCTL_WKN_NDIS_SNAPSHOT, sizeof(reply), 0) == STATUS_ACCESS_DENIED);
    CHECK(dispatchDiag(old, &reader, IRP_MJ_CLEANUP, NULL, NULL, 0, 0, 0) == STATUS_SUCCESS);
    CHECK(dispatchDiag(old, &reader, IRP_MJ_CLOSE, NULL, NULL, 0, 0, 0) == STATUS_SUCCESS);
    ObDereferenceObject(old);
    freeAdapter(second, 1);
    sysDiagDrop(&route);
    CHECK(!allocations && !sysDiagDevicesRemain(&object) && !diagLink && !image.Refs);
    puts("wkn6sys_diag_test: native dispatch, retry and idle-open restart passed");
    return 0;
}
