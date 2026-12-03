/* WDMHOST.SYS entry point: loads the WDM drivers listed under the service's
 * Drivers key, runs their entry points and starts their devices. */
#include "host.h"
#include "hcontrol.h"
#include "hpure.h"
#include "hmsihlpr.h"
#include "hshutdown.h"
#include "../include/wk_boot.h"
#include "../include/wkhostinv.h"
#include "../include/wkhoststor.h"

#define WH_IOCTL_LOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x900, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_STATUS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x901, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SELFTEST CTL_CODE(FILE_DEVICE_UNKNOWN, 0x902, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_USB CTL_CODE(FILE_DEVICE_UNKNOWN, 0x903, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* The device tree (design record 0003): HOSTCTL tree, eject, restart, rescan, log /saved. */
#define WH_IOCTL_TREE CTL_CODE(FILE_DEVICE_UNKNOWN, 0x904, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_SAVEDLOG CTL_CODE(FILE_DEVICE_UNKNOWN, 0x908, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_IOCTL_LEVELS CTL_CODE(FILE_DEVICE_UNKNOWN, 0x909, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WH_SAVED_LOG 16384
typedef char WhNodeCodesHold[(
    WH_IOCTL_REMOVE == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x905, METHOD_BUFFERED, FILE_WRITE_ACCESS) &&
    WH_IOCTL_RESTART == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x906, METHOD_BUFFERED, FILE_WRITE_ACCESS) &&
    WH_IOCTL_RESCAN == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x907, METHOD_BUFFERED, FILE_WRITE_ACCESS)) ? 1 : -1];
typedef char WhInventoryCodeHolds[(WK_IOCTL_HOST_CONTROLLERS ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90C, METHOD_BUFFERED, FILE_READ_ACCESS) &&
    WK_IOCTL_HOST_CONTROLLERS_V2 == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90D, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];
typedef char WhStorageUnitCodeHolds[(WK_IOCTL_HOST_STORAGE_UNIT_V1 ==
    CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90E, METHOD_BUFFERED, FILE_ANY_ACCESS)) ? 1 : -1];
/* wk_boot.h writes its two codes out; held here to CTL_CODE. */
typedef char WhBootCodesHold[(WK_BOOT_IOCTL_IMAGE == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90A, METHOD_NEITHER, FILE_ANY_ACCESS) &&
                              WK_BOOT_IOCTL_HOST == CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90B, METHOD_BUFFERED, FILE_ANY_ACCESS)) ? 1 : -1];
ULONG WhKernel2SelfTest(void);
void WhAffinityInit(void);
ULONG WhWdmSelfTest(void);
NTSTATUS WhWdmInit(VOID);
VOID WhWdmExit(VOID);
VOID WhShutdownEvents(VOID);

typedef NTSTATUS (NTAPI *WH_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
ULONG WhLogCopy(PCHAR buffer, ULONG capacity);

PDRIVER_OBJECT WhHostDriver;
UNICODE_STRING WhHostRegistryPath;
WH_DRIVER *WhDrivers;
ULONG WhNtVersion;
KSPIN_LOCK WhGlobalLock;
static PDEVICE_OBJECT control;
static volatile long shutdownClaimed;

/* The log as it stood at the early shutdown notice, kept in the registry
 * for HOSTCTL log /saved. */
static void saveLog(void)
{
    PCHAR text = WhAlloc(PagedPool, WH_SAVED_LOG);
    HANDLE key;
    ULONG n;
    if (!text) return;
    n = WhLogCopy(text, WH_SAVED_LOG);
    if (NT_SUCCESS(WhOpenKey(&key, NULL, WhHostRegistryPath.Buffer, FALSE))) {
        WhSetValue(key, L"SavedLog", REG_BINARY, text, n);
        ZwClose(key);
    }
    WhFree(text);
}

static ULONG savedLog(PVOID buffer, ULONG capacity)
{
    HANDLE key;
    ULONG bytes = capacity, type;
    if (!NT_SUCCESS(WhOpenKey(&key, NULL, WhHostRegistryPath.Buffer, FALSE))) return 0;
    if (!NT_SUCCESS(WhQueryValue(key, L"SavedLog", &type, buffer, &bytes))) bytes = 0;
    ZwClose(key);
    return bytes;
}

/* PnP requests reach drivers from system threads on Windows 2000, and the
 * handles a driver opens in its start (its threads') belong to the process
 * it runs in: requests made through the control device, and the shutdown,
 * which come in a program's thread, are carried out in a system worker. */
typedef struct {
    WORK_QUEUE_ITEM Item;
    KEVENT Done;
    NTSTATUS (*Action)(ULONG);
    ULONG Argument;
    NTSTATUS Status;
    volatile LONG Parties;             /* the caller and the work item */
} WH_SYSTEM_CALL;

static void systemRelease(WH_SYSTEM_CALL *c)
{
    if (WK_ADD_FETCH(&c->Parties, -1) == 0) WhFree(c);
}

static VOID NTAPI systemCall(PVOID context)
{
    WH_SYSTEM_CALL *c = context;
    c->Status = c->Action(c->Argument);
    KeSetEvent(&c->Done, IO_NO_INCREMENT, FALSE);
    systemRelease(c);
}

/* seconds 0: wait until it is done. Otherwise the caller goes on after that
 * long and the work item finishes on its own. */
static NTSTATUS inSystem(NTSTATUS (*action)(ULONG), ULONG argument, ULONG seconds)
{
    WH_SYSTEM_CALL *c = WhAlloc(NonPagedPool, sizeof(*c));
    LARGE_INTEGER wait;
    NTSTATUS status = STATUS_TIMEOUT;
    if (!c) return STATUS_INSUFFICIENT_RESOURCES;
    KeInitializeEvent(&c->Done, NotificationEvent, FALSE);
    c->Action = action;
    c->Argument = argument;
    c->Parties = 2;
    ExInitializeWorkItem(&c->Item, systemCall, c);
    ExQueueWorkItem(&c->Item, DelayedWorkQueue);
    wait.QuadPart = -WK_S64C(10) * 1000 * 1000 * (LONGLONG)seconds;
    if (KeWaitForSingleObject(&c->Done, Executive, KernelMode, FALSE, seconds ? &wait : NULL) == STATUS_SUCCESS)
        status = c->Status;
    systemRelease(c);
    return status;
}

static NTSTATUS shutdownEarly(ULONG unused)
{
    (void)unused;
    WhShutdownEvents();
    WhShutdownNonStorage();
    WhUsbBridgeStop(TRUE);
    saveLog();
    return STATUS_SUCCESS;
}

static NTSTATUS nodeRequest(PIRP irp, PIO_STACK_LOCATION s, NTSTATUS (*action)(ULONG))
{
    ULONG number;
    if (s->Parameters.DeviceIoControl.InputBufferLength < 4 || s->Parameters.DeviceIoControl.OutputBufferLength < 4)
        return STATUS_BUFFER_TOO_SMALL;
    number = *(PULONG)irp->AssociatedIrp.SystemBuffer;
    *(PNTSTATUS)irp->AssociatedIrp.SystemBuffer = inSystem(action, number, 0);
    irp->IoStatus.Information = 4;
    return STATUS_SUCCESS;
}

static NTSTATUS hostNewRequest(PIRP irp);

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
            *(PULONG)irp->AssociatedIrp.SystemBuffer = WhKernel2SelfTest() + WhWdmSelfTest();
            irp->IoStatus.Information = 4;
            break;
        case WH_IOCTL_USB:
            irp->IoStatus.Information = WhUsbList(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_TREE:
            irp->IoStatus.Information = WhTreeText(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_REMOVE: status = nodeRequest(irp, s, WhNodeRemove); break;
        case WH_IOCTL_RESTART: status = nodeRequest(irp, s, WhNodeRestart); break;
        case WH_IOCTL_RESCAN: status = nodeRequest(irp, s, WhNodeRescan); break;
        case WH_IOCTL_SAVEDLOG:
            irp->IoStatus.Information = savedLog(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WH_IOCTL_LEVELS:
            irp->IoStatus.Information = WhLevelText(irp->AssociatedIrp.SystemBuffer, out);
            break;
        case WK_IOCTL_HOST_CONTROLLERS:
        case WK_IOCTL_HOST_CONTROLLERS_V2:
            if (s->Parameters.DeviceIoControl.InputBufferLength)
                status = STATUS_INVALID_PARAMETER;
            else
                status = WhControllerInventory(irp->AssociatedIrp.SystemBuffer, out, &irp->IoStatus.Information,
                    (BOOLEAN)(s->Parameters.DeviceIoControl.IoControlCode == WK_IOCTL_HOST_CONTROLLERS_V2));
            break;
        default:
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
    } else if (s->MajorFunction == IRP_MJ_SHUTDOWN) {
        /* A worker can outlive its caller when the wait expires. */
        if (WhClaimShutdownNotice(&shutdownClaimed) &&
            inSystem(shutdownEarly, 0, 120) == STATUS_TIMEOUT)
            WhLog("host: shutdown: not done in 120 s, going on\n");
    } else if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
               s->Parameters.DeviceIoControl.IoControlCode == WK_BOOT_IOCTL_HOST) {
        /* A boot provider's request (design record 0035, section 3), from a
         * kernel driver: internal controls do not come from programs. Its
         * Information is set there. */
        status = hostNewRequest(irp);
    } else if (s->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
               s->Parameters.DeviceIoControl.IoControlCode == WK_IOCTL_HOST_STORAGE_UNIT_V1) {
        if (irp->RequestorMode != KernelMode) status = STATUS_ACCESS_DENIED;
        else if (s->Parameters.DeviceIoControl.InputBufferLength != sizeof(PDEVICE_OBJECT) ||
                 s->Parameters.DeviceIoControl.OutputBufferLength != sizeof(WK_HOST_STORAGE_UPDATE_V1) ||
                 !irp->AssociatedIrp.SystemBuffer) status = STATUS_INVALID_PARAMETER;
        else if (!WhStorageSharedPort(*(PDEVICE_OBJECT *)irp->AssociatedIrp.SystemBuffer))
            status = STATUS_NO_SUCH_DEVICE;
        else {
            *(WK_HOST_STORAGE_UPDATE_V1 *)irp->AssociatedIrp.SystemBuffer = WhStorageUnitUpdate;
            irp->IoStatus.Information = sizeof(WK_HOST_STORAGE_UPDATE_V1);
        }
    } else if (s->MajorFunction != IRP_MJ_CREATE && s->MajorFunction != IRP_MJ_CLOSE &&
               s->MajorFunction != IRP_MJ_CLEANUP) status = STATUS_INVALID_DEVICE_REQUEST;
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI hostDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    if (WhMsiDevice(device)) return WhMsiDispatch(irp);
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

/* After every driver's entry point and the PCI walk: each driver's result.
 * A driver with hardware IDs that is in no started stack reports
 * STATUS_NO_SUCH_DEVICE, as before. */
static void reportAll(HANDLE drivers)
{
    WH_DRIVER *d;
    for (d = WhDrivers; d; d = d->Next) {
        HANDLE key;
        NTSTATUS status = d->Status;
        if (NT_SUCCESS(status) && d->HardwareIds && !d->Devices) status = STATUS_NO_SUCH_DEVICE;
        WhLog("host: %S in %u stack(s) (%x)\n", d->Service, d->Devices, status);
        if (NT_SUCCESS(WhOpenKey(&key, drivers, d->Service, FALSE))) { report(key, status, d->Devices); ZwClose(key); }
    }
}

static NTSTATUS loadGeneration(WH_DRIVER *driver, HANDLE key, PCWSTR value, BOOLEAN first)
{
    WCHAR path[300];
    char name[WH_MAX_NAME];
    UNICODE_STRING image;
    PIMAGE_NT_HEADERS nt;
    WH_ENTRY entry;
    ULONG bytes = 4, type;
    KIRQL old;
    NTSTATUS status;
    BOOLEAN entered;
    WH_MODULE *retired = NULL;
    imagePath(path, 300, value);
    RtlInitUnicodeString(&image, path);
    baseName(name, value);
    WhLog("host: loading %S from %Z\n", driver->Service, &image);
    WhPortQuirks = 0;
    if (NT_SUCCESS(WhQueryValue(key, L"PortQuirks", &type, &WhPortQuirks, &bytes)) && WhPortQuirks)
        WhLog("host: %S port quirks %x\n", driver->Service, WhPortQuirks);
    WhLevelForImage(key, driver->Service);
    status = first ? WhLoadImage(&image, name, &driver->Image) :
        WhLoadFreshImage(&image, name, &driver->Image);
    WhPortQuirks = 0;
    if (!NT_SUCCESS(status)) {
        WhLog("host: %S image failed %x\n", driver->Service, status);
        return status;
    }
    status = WhCreateDriver(driver);
    if (!NT_SUCCESS(status)) {
        if (!first) WhRetireModule(driver->Image);
        driver->Image = NULL;
        return status;
    }
    KeAcquireSpinLock(&WhGlobalLock, &old);
    WhZero(&driver->Rundown, sizeof(driver->Rundown));
    driver->ReloadRequested = FALSE;
    driver->InboundAttachment = FALSE;
    driver->Rundown.WorkUnknown = driver->Image->WorkUnknown;
    if (first) {
        driver->Next = WhDrivers;
        WhDrivers = driver;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    /* Entry can call back into the host. Publish the object before entry,
     * but keep AddDevice closed until entry has returned successfully. */
    nt = (PIMAGE_NT_HEADERS)(driver->Image->Base + ((PIMAGE_DOS_HEADER)driver->Image->Base)->e_lfanew);
    entry = (WH_ENTRY)(driver->Image->Base + nt->OptionalHeader.AddressOfEntryPoint);
    driver->Object->DriverInit = (PDRIVER_INITIALIZE)entry;
    status = WhXpRunDriverEntry(entry, driver->Object, &driver->RegistryPath);
    WhLog("host: %S DriverEntry -> %x\n", driver->Service, status);
    entered = (BOOLEAN)NT_SUCCESS(status);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    driver->Status = status;
    if (!first) {
        if (entered) {
            driver->Image->Loading = FALSE;
            WhUnloadReloadEnd(&driver->Unload, TRUE);
        } else {
            WH_UNLOAD_BLOCKERS b = { 0 };
            WhUnloadSnapshot(&driver->Rundown, &b);
            b.DeviceObjects = b.DeviceObjects || driver->Object->DeviceObject != NULL;
            b.Retained = driver->Extensions != NULL || driver->InboundAttachment ||
                driver->Image->Pinned;
            if (WhUnloadReloadFailed(&driver->Unload, &b)) {
                retired = driver->Image;
                driver->Image = NULL;
            }
        }
    }
    driver->PendingReady = entered;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (!entered) WhXpDropReinit(driver->Object);
    if (retired) {
        WhDestroyDriver(driver);
        WhRetireModule(retired);
    }
    return status;
}

/* Publish the successful entries together, after the last driver's reinit. */
static VOID finishDriverLoads(VOID)
{
    WH_DRIVER *driver;
    KIRQL old;
    WhXpFlushReinit();
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (driver = WhDrivers; driver; driver = driver->Next) {
        if (!driver->PendingReady) continue;
        driver->CanAdd = driver->Object->DriverExtension->AddDevice != NULL;
        driver->Ready = TRUE;
        driver->PendingReady = FALSE;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    WhPnpEndDriverLoads();
}

static NTSTATUS hostDriver(HANDLE drivers, PCWSTR service)
{
    WCHAR value[260];
    ULONG bytes = sizeof(value) - 2, type, start = 3, startBytes = 4;
    HANDLE key;
    WH_DRIVER *driver;
    NTSTATUS status;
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
        if (!rp || !dn) {
            /* Nothing of it is published: what was taken goes (design record
             * 0035, section 3, a load tried again). */
            WhFree(rp);
            WhFree(dn);
            WhFree(driver);
            ZwClose(key);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        WhWcsCopy(rp, WhHostRegistryPath.Buffer, total / 2);
        WhWcsAppend(rp, L"\\Drivers\\", total / 2);
        WhWcsAppend(rp, service, total / 2);
        RtlInitUnicodeString(&driver->RegistryPath, rp);
        WhWcsCopy(dn, L"\\Driver\\", WhWcsLen(service) + 16);
        WhWcsAppend(dn, service, WhWcsLen(service) + 16);
        RtlInitUnicodeString(&driver->DriverName, dn);
    }
    /* An INF of many models (rdcuxhci.inf lists 157 IDs) needs more than a
     * first guess: the value's size is asked when it does not fit. */
    bytes = 2048;
    driver->HardwareIds = WhAlloc(NonPagedPool, bytes + 4);
    if (driver->HardwareIds && WhQueryValue(key, L"HardwareIds", &type, driver->HardwareIds, &bytes) == STATUS_BUFFER_OVERFLOW) {
        WhFree(driver->HardwareIds);
        driver->HardwareIds = bytes < 0x10000 ? WhAlloc(NonPagedPool, bytes + 4) : NULL;
    }
    if (driver->HardwareIds && NT_SUCCESS(WhQueryValue(key, L"HardwareIds", &type, driver->HardwareIds, &bytes))) {
        PWCHAR p;
        driver->HardwareIds[bytes / 2] = 0;
        driver->HardwareIds[bytes / 2 + 1] = 0;
        for (p = driver->HardwareIds; *p || p[1]; ++p) if (*p >= 'a' && *p <= 'z') *p -= 32;
    } else { WhFree(driver->HardwareIds); driver->HardwareIds = NULL; }
    status = loadGeneration(driver, key, value, TRUE);
    if (!driver->Object) {
        WhFree(driver->HardwareIds);
        WhFree(driver->RegistryPath.Buffer);
        WhFree(driver->DriverName.Buffer);
        WhFree(driver);
    }
    report(key, status, 0);
    ZwClose(key);
    return status;
}

/* ------------------------------------------- the system's start (record 0035) */

static KEVENT hostNewLock;             /* the start's loading, or one hostNew */
static PKTHREAD hostNewOwner;          /* the thread holding it, against re-entry */

static void wakeReloads(void)
{
    WH_DRIVER *d;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (d = WhDrivers; d; d = d->Next)
        if (d->ReloadRequested && d->Unload.Phase == WH_UNLOAD_UNMAPPED) break;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (d) WhQueueReload();
}

/* Called by the PnP worker with no PnP lock. An existing boot load
 * will wake the worker after it releases hostNewLock. */
void WhReloadDrivers(void)
{
    LARGE_INTEGER zero;
    WH_DRIVER *d;
    HANDLE root = NULL;
    BOOLEAN retry = FALSE;
    zero.QuadPart = 0;
    if (KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, &zero) != STATUS_SUCCESS) return;
    if (!WhPnpBeginDriverLoads(FALSE)) {
        KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
        WhQueueReload();
        return;
    }
    hostNewOwner = KeGetCurrentThread();
    for (d = WhDrivers; d; d = d->Next) {
        KIRQL old;
        BOOLEAN load;
        KeAcquireSpinLock(&WhGlobalLock, &old);
        load = (BOOLEAN)(d->ReloadRequested && WhUnloadReloadBegin(&d->Unload));
        if (load) d->ReloadRequested = FALSE;
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (load) {
            HANDLE key;
            WCHAR value[260];
            ULONG bytes = sizeof(value) - sizeof(WCHAR), type;
            NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
            if (!root) {
                status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
                if (NT_SUCCESS(status)) WhLevelBegin(root);
                else root = NULL;
            }
            if (root && NT_SUCCESS(WhOpenKey(&key, NULL, d->RegistryPath.Buffer, FALSE))) {
                status = WhQueryValue(key, L"ImagePath", &type, value, &bytes);
                if (NT_SUCCESS(status)) {
                    value[bytes / sizeof(WCHAR)] = 0;
                    status = loadGeneration(d, key, value, FALSE);
                    if (NT_SUCCESS(status)) retry = TRUE;
                }
                report(key, status, 0);
                ZwClose(key);
            }
            KeAcquireSpinLock(&WhGlobalLock, &old);
            d->Status = status;
            WhUnloadReloadEnd(&d->Unload, FALSE);
            KeReleaseSpinLock(&WhGlobalLock, old);
        }
    }
    finishDriverLoads();
    if (root) {
        WhLevelEnd();
        ZwClose(root);
    }
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    if (retry) WhQueueReloadRetry();
    wakeReloads();
}

static ULONG bootValue(HANDLE root, PCWSTR name)
{
    ULONG value = 0, bytes = 4, type;
    if (!NT_SUCCESS(WhQueryValue(root, name, &type, &value, &bytes)) || type != REG_DWORD || bytes != 4) return 0;
    return value;
}

/* Use the performance counter so adjustments to the system clock
 * cannot shorten or extend either boot wait. */
static ULONG elapsedMs(LARGE_INTEGER began, LARGE_INTEGER frequency)
{
    LARGE_INTEGER now = KeQueryPerformanceCounter(NULL);
    LONGLONG delta, ms;
    if (frequency.QuadPart <= 0 || now.QuadPart <= began.QuadPart) return 0;
    /* Whole milliseconds, floor(delta * 1000 / frequency), without the
     * product overflowing: the quotient and the remainder apart. */
    delta = now.QuadPart - began.QuadPart;
    ms = delta / frequency.QuadPart;
    if (ms >= (LONGLONG)0xFFFFFFFFUL / 1000) return 0xFFFFFFFFUL;
    ms = ms * 1000 + delta % frequency.QuadPart * 1000 / frequency.QuadPart;
    return ms >= (LONGLONG)0xFFFFFFFFUL ? 0xFFFFFFFFUL : (ULONG)ms;
}

/* Both entry paths hold hostNewLock. A provider request can use the
 * remainder of the initial budget if it loaded more drivers. */
static void bootDiskWait(ULONG preset)
{
    static LARGE_INTEGER began, frequency;
    static ULONG total;
    ULONG now, step;
    int result;
    KEVENT never;
    LARGE_INTEGER wait;
    if (!total) {
        began = KeQueryPerformanceCounter(&frequency);
        total = preset;
        WhLog("host: USB boot disk wait (%u ms)\n", total);
    }
    KeInitializeEvent(&never, NotificationEvent, FALSE);
    for (;;) {
        now = frequency.QuadPart > 0 ? elapsedMs(began, frequency) : total;
        result = WhBootDiskResult(total, now, WhBootStorageArrived());
        if (result != WH_BOOT_DISK_WAIT) break;
        step = total - now < 50 ? total - now : 50;
        wait.QuadPart = -WK_S64C(10) * 1000 * (LONGLONG)step;
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
    }
    WhLog("host: USB boot %s (%u ms)\n",
          result == WH_BOOT_DISK_STARTED ? "storage started" : "disk timeout", now);
}

/* The ordinary tree policy only sees work the host knows about. */
static void bootWait(HANDLE root)
{
    ULONG disk = WhBootDiskBudget(bootValue(root, L"BootDiskWaitMs"));
    ULONG quiet, total;
    ULONG now = 0, last = 0, made, seen, step;
    BOOLEAN pending;
    KEVENT never;
    LARGE_INTEGER began, frequency, wait;
    if (disk) { bootDiskWait(disk); return; }
    quiet = bootValue(root, L"BootQuietMs");
    total = bootValue(root, L"BootWaitMs");
    if (!quiet || !total) return;
    KeInitializeEvent(&never, NotificationEvent, FALSE);
    began = KeQueryPerformanceCounter(&frequency);
    seen = WhNodesMade(&pending);
    while (!WhBootWaitDone(quiet, total, 0, last, now, pending)) {
        step = total - now < 50 ? total - now : 50;
        wait.QuadPart = -WK_S64C(10) * 1000 * (LONGLONG)step;
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &wait);
        now = elapsedMs(began, frequency);
        made = WhNodesMade(&pending);
        if (made != seen || pending) { seen = made; last = now; }
    }
    WhLog("host: waited %u ms for the tree (%s)\n", now, now >= total ? "the total" : "quiet");
}

/* Every driver under Drivers that is not loaded: loaded, with no lock of
 * the host's held across its entry point (a driver is matched to a device
 * only after successful entry and the load round's reinitialization), then,
 * under the PnP lock, the nodes with no driver matched again, the new drivers'
 * PCI functions started, and the wait (design record 0035, section 3). In
 * the requesting driver's own thread, at PASSIVE_LEVEL, never a system
 * worker: a hosted driver's start may need those. hostNewLock held by the
 * caller. */
static NTSTATUS hostNew(ULONG *loaded)
{
    HANDLE root, drivers;
    ULONG index;
    NTSTATUS status, one;
    *loaded = 0;
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    status = WhOpenKey(&drivers, root, L"Drivers", FALSE);
    if (!NT_SUCCESS(status)) { ZwClose(root); return status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS : status; }
    WhLevelBegin(root);
    WhPnpBeginDriverLoads(TRUE);
    for (index = 0;; ++index) {
        UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
        KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
        WCHAR service[WH_MAX_NAME];
        ULONG got, n;
        one = ZwEnumerateKey(drivers, index, KeyBasicInformation, info, sizeof(buffer), &got);
        if (one == STATUS_NO_MORE_ENTRIES) break;
        if (!NT_SUCCESS(one) || info->NameLength / 2u >= WH_MAX_NAME) {
            /* A name too long for a service is not one the host loads. */
            if (NT_SUCCESS(status)) status = NT_SUCCESS(one) ? STATUS_NAME_TOO_LONG : one;
            if (!NT_SUCCESS(one) && one != STATUS_BUFFER_OVERFLOW) break;
            continue;
        }
        n = info->NameLength / 2u;
        WhCopy(service, info->Name, n * 2);
        service[n] = 0;
        if (WhDriverByService(service)) continue;
        one = hostDriver(drivers, service);
        if (!NT_SUCCESS(one) && NT_SUCCESS(status)) status = one;
        if (NT_SUCCESS(one) && WhDriverByService(service) && WhDriverByService(service)->PendingReady) ++*loaded;
    }
    finishDriverLoads();
    if (*loaded) {
        WhUsbRefreshMatches();
        WhPnpLock();
        WhNodeRetryNoDriver();
        WhPnpUnlock();
        WhPnpStartAll();
        reportAll(drivers);
    }
    /* The mark goes once the new drivers' devices are started. */
    WhLevelEnd();
    if (*loaded) bootWait(root);
    ZwClose(drivers);
    ZwClose(root);
    WhLog("host: boot provider's request: %u driver(s) loaded (%x)\n", *loaded, status);
    return status;
}

/* WK_BOOT_IOCTL_HOST (design record 0035, section 3): from a kernel driver,
 * in its thread; one at a time and never beside the start's own loading;
 * refused to a hosted driver that sends it from inside one. */
static NTSTATUS hostNewRequest(PIRP irp)
{
    ULONG loaded = 0;
    NTSTATUS status;
    if (irp->RequestorMode != KernelMode || KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_ACCESS_DENIED;
    if (hostNewOwner == KeGetCurrentThread() || WhPnpHeldByMe()) return STATUS_INVALID_DEVICE_STATE;
    KeWaitForSingleObject(&hostNewLock, Executive, KernelMode, FALSE, NULL);
    hostNewOwner = KeGetCurrentThread();
    status = hostNew(&loaded);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    wakeReloads();
    irp->IoStatus.Information = loaded;
    return status;
}

static NTSTATUS hostStart(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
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
    if (!NT_SUCCESS(status)) { WhLog("host: the kernel and the HAL not found -> %x\n", status); return status; }
    /* The affinity routines and the host's word, computed once after the
     * kernel's version and the processor count are known and before any
     * hosted image's entry runs (design record 0045, sections 3.1 and 3.3). */
    WhAffinityInit();
    status = WhPortClsInit();
    if (!NT_SUCCESS(status)) return status;
    /* Without its thread no interface would be told of: the host does not
     * load. Nothing that runs on its own is left behind by a failure here. */
    status = WhWdmInit();
    if (!NT_SUCCESS(status)) { WhLog("host: no thread for interfaces' notices -> %x\n", status); return status; }
    RtlInitUnicodeString(&name, L"\\Device\\WdmHost");
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &control);
    if (!NT_SUCCESS(status)) { WhWdmExit(); return status; }
    status = WhMsiCreate(driver);
    if (!NT_SUCCESS(status)) { IoDeleteDevice(control); control = NULL; WhWdmExit(); return status; }
    status = WhCreateBusDriver(hostDispatch);
    if (!NT_SUCCESS(status)) { WhMsiDelete(); IoDeleteDevice(control); control = NULL; WhWdmExit(); return status; }
    /* Nothing below fails the host's load. */
    WhTickInit();
    WhBusInit();
    RtlInitUnicodeString(&link, L"\\DosDevices\\WDMHOST");
    IoCreateSymbolicLink(&link, &name);
    control->Flags &= ~DO_DEVICE_INITIALIZING;
    WhUsbBridgeInit();
    /* Early notice for thread signaling and the log (design record 0048). */
    status = IoRegisterShutdownNotification(control);
    if (!NT_SUCCESS(status)) WhLog("host: IoRegisterShutdownNotification -> %x\n", status);
    status = WhOpenKey(&root, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) {
        /* No settings can be read; the initialized default tables apply. */
        WhMsiReady();
        return STATUS_SUCCESS;
    }
    deleteTree(root, L"Interfaces");
    WhLevelBegin(root);
    WhMsiReady();
    if (NT_SUCCESS(WhOpenKey(&drivers, root, L"Drivers", FALSE))) {
        WhPnpBeginDriverLoads(TRUE);
        for (index = 0;; ++index) {
            UCHAR buffer[sizeof(KEY_BASIC_INFORMATION) + 2 * WH_MAX_NAME];
            KEY_BASIC_INFORMATION *info = (KEY_BASIC_INFORMATION *)buffer;
            WCHAR service[WH_MAX_NAME];
            ULONG got, n;
            if (!NT_SUCCESS(ZwEnumerateKey(drivers, index, KeyBasicInformation, info, sizeof(buffer), &got))) break;
            n = info->NameLength / 2u < WH_MAX_NAME - 1 ? info->NameLength / 2u : WH_MAX_NAME - 1;
            WhCopy(service, info->Name, n * 2);
            service[n] = 0;
            if (!WhDriverByService(service)) hostDriver(drivers, service);
        }
        finishDriverLoads();
        /* Every driver is loaded before any device is started, so that a
         * child a bus driver reports finds its driver whatever the order the
         * drivers were installed in. */
        WhPnpStartAll();
        reportAll(drivers);
        ZwClose(drivers);
    }
    /* The drivers are loaded and their devices started: the mark goes. */
    WhLevelEnd();
    /* Before the class drivers of a boot start look for the ports. */
    if (WhDrivers) bootWait(root);
    ZwClose(root);
    WhUsbBridgeStart();
    return STATUS_SUCCESS;
}

/* The start runs with hostNewLock held from before the control device is
 * there, so that no boot provider's request (WK_BOOT_IOCTL_HOST) runs
 * beside or before its own loading (design record 0035, section 3). */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    NTSTATUS status;
    KeInitializeEvent(&hostNewLock, SynchronizationEvent, FALSE);
    hostNewOwner = KeGetCurrentThread();
    status = hostStart(driver, registryPath);
    hostNewOwner = NULL;
    KeSetEvent(&hostNewLock, IO_NO_INCREMENT, FALSE);
    if (NT_SUCCESS(status)) wakeReloads();
    return status;
}
