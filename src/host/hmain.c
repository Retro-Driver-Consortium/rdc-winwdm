/* WDMHOST.SYS entry point: loads the WDM drivers listed under the service's
 * Drivers key, runs their entry points and starts their devices. */
#include "host.h"

#define WH_IOCTL_LOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SELFTEST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_USB CTL_CODE(FILE_DEVICE_UNKNOWN, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
ULONG WhKernel2SelfTest(void);

typedef NTSTATUS (NTAPI *WH_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
ULONG WhLogCopy(PCHAR buffer, ULONG capacity);

PDRIVER_OBJECT WhHostDriver;
UNICODE_STRING WhHostRegistryPath;
WH_DRIVER *WhDrivers;
ULONG WhNtVersion;
KSPIN_LOCK WhGlobalLock;
static PDEVICE_OBJECT control;

static NTSTATUS controlDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    (void)device;
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG out = s->Parameters.DeviceIoControl.OutputBufferLength;
        switch (s->Parameters.DeviceIoControl.IoControlCode) {
        case WH_IOCTL_LOG:
            irp->IoStatus.Information = WhLogCopy(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_STATUS: {
            PULONG o = irp->AssociatedIrp.SystemBuffer;
            WH_DRIVER *d;
            ULONG n = 0;
            if (out < 8) { status = STATUS_BUFFER_TOO_SMALL; break; }
            for (d = WhDrivers; d; d = d->Next) n += d->Devices;
            o[0] = WhNtVersion;
            o[1] = n;
            irp->IoStatus.Information = 8;
            break;
        }
        case WH_IOCTL_SELFTEST:
            if (out < 4) { status = STATUS_BUFFER_TOO_SMALL; break; }
            *(PULONG)irp->AssociatedIrp.SystemBuffer = WhKernel2SelfTest();
            irp->IoStatus.Information = 4;
            break;
        case WH_IOCTL_USB:
            irp->IoStatus.Information = WhUsbList(irp->AssociatedIrp.SystemBuffer, out);
            break;
        default:
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
    } else if (s->MajorFunction != IRP_MJ_CREATE && s->MajorFunction != IRP_MJ_CLOSE &&
               s->MajorFunction != IRP_MJ_CLEANUP) status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI hostDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    if (device == control) return controlDispatch(device, irp);
    if (WhPdoFromDevice(device)) return WhPdoDispatch(device, irp);
    return WhInvalidRequest(device, irp);
}

static void deleteTree(HANDLE root, PCWSTR name)
{
    HANDLE key;
    UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 128];
    ULONG got;
    if (!NT_SUCCESS(WhOpenKey(&key, root, name, FALSE))) return;
    for (;;) {
        KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
        WCHAR child[64];
        ULONG n;
        if (!NT_SUCCESS(ZwEnumerateKey(key, 0, KeyBasicInformation, info, sizeof(buffer) - 2, &got))) break;
        n = info->NameLength / 2u < 63 ? info->NameLength / 2u : 63;
        WhCopy(child, info->Name, n * 2);
        child[n] = 0;
        deleteTree(key, child);
    }
    ZwDeleteKey(key);
    ZwClose(key);
}

static void imagePath(PWCHAR out, ULONG capacity, PCWSTR value)
{
    if (value[0] && value[1] == L':') {
        WhWcsCopy(out, L"\\DosDevices\\", capacity);
        WhWcsAppend(out, value, capacity);
    } else WhWcsCopy(out, value, capacity);
}

static void baseName(char *out, PCWSTR path)
{
    PCWSTR p, start = path;
    ULONG n = 0;
    for (p = path; *p; ++p) if (*p == L'\\' || *p == L'/' || *p == L':') start = p + 1;
    for (p = start; *p && n + 1 < WH_MAX_NAME; ++p) out[n++] = (char)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
    out[n] = 0;
}

static void report(HANDLE key, NTSTATUS status, ULONG devices)
{
    WhSetValue(key, L"HostStatus", REG_DWORD, &status, 4);
    WhSetValue(key, L"HostDevices", REG_DWORD, &devices, 4);
}

static NTSTATUS hostDriver(HANDLE drivers, PCWSTR service)
{
    WCHAR value[260], path[300];
    ULONG bytes = sizeof(value) - 2, type, start = 3, startBytes = 4;
    HANDLE key;
    WH_DRIVER *driver;
    UNICODE_STRING image;
    char name[WH_MAX_NAME];
    NTSTATUS status;
    WH_ENTRY entry;
    PIMAGE_NT_HEADERS nt;
    status = WhOpenKey(&key, drivers, service, FALSE);
    if (!NT_SUCCESS(status)) return status;
    if (NT_SUCCESS(WhQueryValue(key, L"Start", &type, &start, &startBytes)) && start == 4) { ZwClose(key); return STATUS_SUCCESS; }
    status = WhQueryValue(key, L"ImagePath", &type, value, &bytes);
    if (!NT_SUCCESS(status)) { WhLog("host: %S has no ImagePath\n", service); report(key, status, 0); ZwClose(key); return status; }
    value[bytes / 2] = 0;
    driver = WhAlloc(NonPagedPool, sizeof(*driver));
    if (!driver) { ZwClose(key); return STATUS_INSUFFICIENT_RESOURCES; }
    WhWcsCopy(driver->Service, service, WH_MAX_NAME);
    {
        ULONG total = (ULONG)(WhWcsLen(WhHostRegistryPath.Buffer) + WhWcsLen(service) + 16) * 2;
        PWCHAR rp = WhAlloc(NonPagedPool, total), dn = WhAlloc(NonPagedPool, (WhWcsLen(service) + 16) * 2);
        if (!rp || !dn) { ZwClose(key); return STATUS_INSUFFICIENT_RESOURCES; }
        WhWcsCopy(rp, WhHostRegistryPath.Buffer, total / 2);
        WhWcsAppend(rp, L"\\Drivers\\", total / 2);
        WhWcsAppend(rp, service, total / 2);
        RtlInitUnicodeString(&driver->RegistryPath, rp);
        WhWcsCopy(dn, L"\\Driver\\", WhWcsLen(service) + 16);
        WhWcsAppend(dn, service, WhWcsLen(service) + 16);
        RtlInitUnicodeString(&driver->DriverName, dn);
    }
    bytes = 2048;
    driver->HardwareIds = WhAlloc(NonPagedPool, bytes + 4);
    if (driver->HardwareIds && NT_SUCCESS(WhQueryValue(key, L"HardwareIds", &type, driver->HardwareIds, &bytes))) {
        PWCHAR p;
        driver->HardwareIds[bytes / 2] = 0;
        driver->HardwareIds[bytes / 2 + 1] = 0;
        for (p = driver->HardwareIds; *p || p[1]; ++p) if (*p >= 'a' && *p <= 'z') *p -= 32;
    } else { WhFree(driver->HardwareIds); driver->HardwareIds = NULL; }
    imagePath(path, 300, value);
    RtlInitUnicodeString(&image, path);
    baseName(name, value);
    WhLog("host: loading %S from %Z\n", service, &image);
    bytes = 4;
    WhPortQuirks = 0;
    if (NT_SUCCESS(WhQueryValue(key, L"PortQuirks", &type, &WhPortQuirks, &bytes)) && WhPortQuirks)
        WhLog("host: %S port quirks %x\n", service, WhPortQuirks);
    status = WhLoadImage(&image, name, &driver->Image);
    WhPortQuirks = 0;
    if (!NT_SUCCESS(status)) { WhLog("host: %S image failed %x\n", service, status); report(key, status, 0); ZwClose(key); return status; }
    status = WhCreateDriver(driver);
    if (!NT_SUCCESS(status)) { report(key, status, 0); ZwClose(key); return status; }
    driver->Next = WhDrivers;
    WhDrivers = driver;
    nt = (PIMAGE_NT_HEADERS)(driver->Image->Base + ((PIMAGE_DOS_HEADER)driver->Image->Base)->e_lfanew);
    entry = (WH_ENTRY)(driver->Image->Base + nt->OptionalHeader.AddressOfEntryPoint);
    driver->Object->DriverInit = (PDRIVER_INITIALIZE)entry;
    status = entry(driver->Object, &driver->RegistryPath);
    WhLog("host: %S DriverEntry -> %x\n", service, status);
    if (NT_SUCCESS(status)) {
        status = WhPnpStartDriver(driver);
        WhLog("host: %S started %u device(s) (%x)\n", service, driver->Devices, status);
        if (status == STATUS_NO_SUCH_DEVICE && !driver->HardwareIds) status = STATUS_SUCCESS;
    }
    report(key, status, driver->Devices);
    ZwClose(key);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    UNICODE_STRING name, link;
    HANDLE root, drivers;
    ULONG i, index;
    NTSTATUS status;
    WhHostDriver = driver;
    KeInitializeSpinLock(&WhGlobalLock);
    WhHostRegistryPath.Length = registryPath->Length;
    WhHostRegistryPath.MaximumLength = registryPath->Length + 2;
    WhHostRegistryPath.Buffer = WhAlloc(NonPagedPool, WhHostRegistryPath.MaximumLength);
    if (!WhHostRegistryPath.Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    WhCopy(WhHostRegistryPath.Buffer, registryPath->Buffer, registryPath->Length);
    for (i = 0; i < WhMajorFunctions(driver); ++i) driver->MajorFunction[i] = hostDispatch;
    WhLog("\nWINWDM host: %Z at %p\n", registryPath, driver->DriverStart);
    WhKernelInit();
    status = WhFindSystemModules(driver);
    if (!NT_SUCCESS(status)) return status;
    status = WhPortClsInit();
    if (!NT_SUCCESS(status)) return status;
    status = WhCreateBusDriver(hostDispatch);
    if (!NT_SUCCESS(status)) return status;
    RtlInitUnicodeString(&name, L"\\Device\\WdmHost");
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &control);
    if (!NT_SUCCESS(status)) return status;
    RtlInitUnicodeString(&link, L"\\DosDevices\\WDMHOST");
    IoCreateSymbolicLink(&link, &name);
    control->Flags &= ~DO_DEVICE_INITIALIZING;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return STATUS_SUCCESS;
    deleteTree(root, L"Interfaces");
    if (NT_SUCCESS(WhOpenKey(&drivers, root, L"Drivers", FALSE))) {
        for (index = 0;; ++index) {
            UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
            KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
            WCHAR service[WH_MAX_NAME];
            ULONG got, n;
            if (!NT_SUCCESS(ZwEnumerateKey(drivers, index, KeyBasicInformation, info, sizeof(buffer), &got))) break;
            n = info->NameLength / 2u < WH_MAX_NAME - 1 ? info->NameLength / 2u : WH_MAX_NAME - 1;
            WhCopy(service, info->Name, n * 2);
            service[n] = 0;
            hostDriver(drivers, service);
        }
        ZwClose(drivers);
    }
    ZwClose(root);
    WhUsbBridgeStart();
    return STATUS_SUCCESS;
}
