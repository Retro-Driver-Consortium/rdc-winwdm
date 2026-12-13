/* Own KMDF pair owner (design record 0101, sections 7 and 9).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <string.h>
#include "../kernel/wdm600.h"
#include "wkwdfboot.h"
#ifdef _WIN64
#include "../kernel/wkcarload.h"
#include "wkwdfunwind.h"
#endif
#include "../w120/wkwdfmod.h"
#include "../kernel/pebind.h"
#include "../kernel/wdmrtl.h"

#ifndef WK_WDF_SERVES_MIN
#define WK_WDF_SERVES_MIN 1
#define WK_WDF_SERVES_MAX 2
#endif
#if WK_WDF_SERVES_MIN < 1 || WK_WDF_SERVES_MAX < WK_WDF_SERVES_MIN
#error Invalid owner serves range
#endif

#define WK_WDF_TAG 0x48646b57UL
#define WK_WDF_MAX_IMAGE (32UL * 1024 * 1024)
#define WK_WDF_PATH_CHARS 260

#ifdef _WIN64
#define WK_WDF_MACHINE IMAGE_FILE_MACHINE_AMD64
#define WK_WDF_BUILD_PREFIX "amd64-"
C_ASSERT(FIELD_OFFSET(DRIVER_OBJECT, DriverUnload) == WKN6C_UNLOAD_SLOT);
#define WKCAR_PREFIX "WkWdfH: "
#define WKCAR_TEXT(text) DbgPrint("%s", (text))
/* The shared logger uses this only for ULONG statuses and the image size. */
#define WKCAR_HEX(text, value) DbgPrint("%s%08lx", (text), (ULONG)(value))
#define WKCAR_TAG WK_WDF_TAG
#include "../kernel/wkcarload.c"
#else
#define WK_WDF_MACHINE 0x014c
#define WK_WDF_BUILD_PREFIX "x86-"
#endif

/* Little-endian package marker: ASCII WKWFOWN1, IMAGE_FILE_MACHINE_*,
 * inclusive minimum and maximum, as three consecutive 32-bit integers. */
static const volatile struct {
    UCHAR Magic[8];
    ULONG Machine, Min, Max;
} ownerRange = { {'W','K','W','F','O','W','N','1'}, WK_WDF_MACHINE, WK_WDF_SERVES_MIN, WK_WDF_SERVES_MAX };

/* The 2000 DDK headers omit IoCreateDriver. Record 0101 section 9
 * requires a separate object identity for each private framework image. */
NTSYSAPI NTSTATUS NTAPI IoCreateDriver(PUNICODE_STRING, PDRIVER_INITIALIZE);
VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name));
PVOID Wk600NtLookupSupplement(const char *name);

#include "wkwdfverify.h"

typedef struct {
    PCWSTR Object, Service, File, Size, Hash;
    PUCHAR Base;
    ULONG Bytes, Entry;
#ifdef _WIN64
    WK_CARRIER Carrier;
    PUCHAR Headers;
    ULONG HeaderBytes;
    BOOLEAN CopiedIn;
#endif
} WK_WDF_IMAGE;

static WK_WDF_IMAGE loader = {
    L"\\Driver\\WkWdfLdr", WK_WDFLDR_SERVICES L"WkWdfLdr",
    L"\\WDFLDR.SYS", L"WdfLdrSize", L"WdfLdrSha256"
};
static WK_WDF_IMAGE library = {
    L"\\Driver\\WkWdf01000", WK_WDFLDR_SERVICES L"WkWdf01000",
    L"\\WDF01000.SYS", L"Wdf01000Size", L"Wdf01000Sha256"
};
static WCHAR kitRoot[WK_WDF_PATH_CHARS];
static WK_WDF_BOOT boot;
static KMUTEX imageLock;
static BOOLEAN loadingLoader;
#ifndef _WIN64
static BOOLEAN loadingLibrary;
#endif
static BOOLEAN backendReady;
#ifndef _WIN64
static BOOLEAN native2000;
#endif

static PVOID loaderExport(PCSTR name)
{
#ifdef _WIN64
    return WkWdfImageExportHeaders(loader.Base, loader.Headers, loader.HeaderBytes, loader.Bytes, name);
#else
    return WkWdfImageExport(loader.Base, loader.Bytes, name);
#endif
}

static WK_WDF_MODULE_IMAGE kernel, hal;
#ifndef _WIN64
static WK_WDF_MODULE_IMAGE supplement;
#endif

static PVOID NTAPI nativeLookup(PCSTR name)
{
    PVOID address = WkWdfOwnerNativeExport(&kernel, &hal, 0, name);
    if (!address) address = WkWdfOwnerNativeExport(&kernel, &hal, 1, name);
    return address;
}

static BOOLEAN same(PCSTR name, PCSTR token)
{
    unsigned i, n;
    for (i = 0; ; ++i) {
        n = (UCHAR)name[i];
        if (n >= 'A' && n <= 'Z') n += 'a' - 'A';
        if (n != (UCHAR)token[i]) return FALSE;
        if (!n) return TRUE;
    }
}

#ifndef _WIN64
static NTSTATUS NTAPI wmiRegistration(PDEVICE_OBJECT device, ULONG action)
{
    /* Windows 2000 does not accept WPP callback blocks (record 0099). */
    return action & 0x80000000UL ? STATUS_SUCCESS : IoWMIRegistrationControl(device, action);
}

static PVOID NTAPI lockResidentSection(PVOID address) { return address; }
static VOID NTAPI keepResidentSection(PVOID handle) { (void)handle; }
#endif

static PVOID resolveSystem(PCSTR name)
{
    PVOID address;
    const WK_RTL_EXPORT *entry;
#ifndef _WIN64
    if (native2000 && same(name, "iowmiregistrationcontrol")) return (PVOID)wmiRegistration;
    /* The x86 pair lives in nonpaged pool. The NT lock routines require a
     * system-loaded module, which the amd64 carrier supplies. */
    if (same(name, "mmlockpagabledatasection")) return (PVOID)lockResidentSection;
    if (same(name, "mmlockpagablesectionbyhandle") || same(name, "mmunlockpagableimagesection"))
        return (PVOID)keepResidentSection;
#endif
    address = WkWdfOwnerNativeExport(&kernel, &hal, 0, name);
    if (!address) address = Wk600NtLookupSupplement(name);
#ifndef _WIN64
    if (!address)
        address = supplement.Base && supplement.Size
            ? WkWdfImageExport(supplement.Base, supplement.Size, name) : NULL;
#endif
    if (!address && same(name, "dbgprintex")) return (PVOID)WkWdfDbgPrintEx;
    if (address) return address;
    for (entry = Wk600Exports; entry->Name; ++entry)
        if (!strcmp(entry->Name, name)) return entry->Address;
#ifndef _WIN64
    for (entry = WkRtlExports; entry->Name; ++entry)
        if (!strcmp(entry->Name, name)) return entry->Address;
#endif
    return NULL;
}

static PVOID NTAPI routineAddress(PUNICODE_STRING name)
{
    char text[128];
    ULONG i, chars;
    PVOID address;
    if (!name || !name->Buffer || name->Length % sizeof(WCHAR)) return NULL;
    chars = name->Length / sizeof(WCHAR);
    if (!chars || chars >= sizeof(text)) return NULL;
    for (i = 0; i < chars; ++i) {
        WCHAR c = name->Buffer[i];
        if (!c || c > 127) return NULL;
        text[i] = (char)c;
    }
    text[chars] = 0;
    address = resolveSystem(text);
    return address ? address : WkWdfOwnerNativeExport(&kernel, &hal, 1, text);
}

static PVOID resolveImport(PVOID context, PCSTR module, PCSTR name, unsigned ordinal)
{
    if (!name || ordinal) return NULL;
    if (same(module, "ntoskrnl.exe")) {
        if (same(name, "mmgetsystemroutineaddress")) return (PVOID)routineAddress;
        return resolveSystem(name);
    }
    if (same(module, "hal.dll")) return WkWdfOwnerNativeExport(&kernel, &hal, 1, name);
    if (context == &library && same(module, "wdfldr.sys"))
        return loaderExport(name);
    return NULL;
}

static NTSTATUS readDword(HANDLE key, PCWSTR name, PULONG value)
{
    ULONG bytes;
    NTSTATUS status = WkWdfReadValue(key, name, REG_DWORD, value, sizeof(*value), &bytes);
    if (NT_SUCCESS(status) && bytes != sizeof(*value)) return STATUS_INVALID_PARAMETER;
    return status;
}

static NTSTATUS captureBuild(VOID)
{
    HANDLE root, build;
    ULONG sequence, capturedSequence;
    NTSTATUS status = WkWdfReadBoot(&boot);
    if (!NT_SUCCESS(status)) return status;
    if (boot.Route != WK_WDF_OWN) return STATUS_INVALID_DEVICE_STATE;
    capturedSequence = WkWdfBuildSequence(boot.Build, WK_WDF_BUILD_CHARS, sizeof(WCHAR),
                                             WK_WDF_BUILD_PREFIX);
    if (!capturedSequence) return STATUS_INVALID_PARAMETER;
    if (ownerRange.Magic[0] != 'W' || ownerRange.Magic[1] != 'K' ||
        ownerRange.Magic[2] != 'W' || ownerRange.Magic[3] != 'F' ||
        ownerRange.Magic[4] != 'O' || ownerRange.Magic[5] != 'W' ||
        ownerRange.Magic[6] != 'N' || ownerRange.Magic[7] != '1')
        return STATUS_REVISION_MISMATCH;
    status = WkWdfOpenKey(NULL, WK_WDFLDR_ROOT, KEY_READ, &root);
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfOpenBuild(root, boot.Build, &build);
    if (NT_SUCCESS(status)) {
        status = readDword(build, L"BuildSequence", &sequence);
        ZwClose(build);
    }
    if (NT_SUCCESS(status) &&
        (sequence != capturedSequence ||
         sequence < ownerRange.Min || sequence > ownerRange.Max))
        status = STATUS_REVISION_MISMATCH;
    if (NT_SUCCESS(status)) status = WkWdfReadKitRoot(root, kitRoot, WK_WDF_PATH_CHARS);
    ZwClose(root);
    return status;
}

static NTSTATUS readImage(const WK_WDF_IMAGE *image, PUCHAR *file, PULONG size)
{
    WCHAR path[WK_WDF_PATH_CHARS];
    UCHAR expected[32];
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    FILE_STANDARD_INFORMATION standard;
    IO_STATUS_BLOCK io;
    HANDLE handle;
    ULONG n;
    NTSTATUS status;

    *file = NULL;
    status = WkWdfOpenBuild(NULL, boot.Build, &handle);
    if (!NT_SUCCESS(status)) return status;
    status = readDword(handle, image->Size, size);
    if (NT_SUCCESS(status))
        status = WkWdfReadValue(handle, image->Hash, REG_BINARY, expected, sizeof(expected), &n);
    ZwClose(handle);
    if (!NT_SUCCESS(status)) return status;
    if (n != sizeof(expected) || !*size || *size > WK_WDF_FILE_LIMIT)
        return STATUS_INVALID_PARAMETER;
    n = (ULONG)wcslen(kitRoot); /* KitRoot was bounded by captureBuild. */
    if (!n) return STATUS_INVALID_PARAMETER;
    if (kitRoot[n - 1] == L'\\') --n;
    if (n + 6 + wcslen(boot.Build) + wcslen(image->File) >= WK_WDF_PATH_CHARS)
        return STATUS_NAME_TOO_LONG;
    RtlCopyMemory(path, kitRoot, n * sizeof(WCHAR));
    path[n] = 0;
    wcscat(path, L"\\KMDF\\");
    wcscat(path, boot.Build);
    wcscat(path, image->File);
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               NULL, NULL);
    status = ZwOpenFile(&handle, FILE_READ_DATA | SYNCHRONIZE, &attributes, &io, FILE_SHARE_READ,
                        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE);
    if (!NT_SUCCESS(status)) return status;
    status = ZwQueryInformationFile(handle, &io, &standard, sizeof(standard), FileStandardInformation);
    if (NT_SUCCESS(status) && standard.EndOfFile.QuadPart != *size) status = WK_WDF_BAD_HASH;
    if (NT_SUCCESS(status)) {
        *file = ExAllocatePoolWithTag(PagedPool, *size, WK_WDF_TAG);
        if (!*file) status = STATUS_INSUFFICIENT_RESOURCES;
    }
    if (NT_SUCCESS(status)) {
        status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
        if (NT_SUCCESS(status) && io.Information != *size) status = WK_WDF_BAD_HASH;
    }
    ZwClose(handle);
    if (NT_SUCCESS(status)) status = verifyImageHash(*file, *size, expected);
    if (!NT_SUCCESS(status) && *file) {
        ExFreePool(*file);
        *file = NULL;
    }
    return status;
}

#ifdef _WIN64
/* Record 0127 section 4.1, with the own pair's original version 1 table.
 * Bind in scratch space to preserve the registered carrier headers. */
static NTSTATUS bindCarrier(WK_WDF_IMAGE *image, const UCHAR *file, ULONG bytes, WKPB_RESOLVER *resolver)
{
    WK_CARRIER *carrier = &image->Carrier;
    WKPB_RESULT result = { 0 };
    UNICODE_STRING service;
    PUCHAR scratch;
    ULONG start, carrierBytes;
    NTSTATUS status;

    RtlInitUnicodeString(&service, image->Service);
    status = WkCarLoad(carrier, &service, file, bytes, 0, 0, 0);
    if (!NT_SUCCESS(status)) return status;
    carrierBytes = carrier->Object->DriverSize;
    if (carrierBytes != carrier->Plan.ImageSize ||
        carrier->Plan.VendorImageSize != image->Bytes || !carrier->Plan.ExceptionSize)
        return STATUS_INVALID_IMAGE_FORMAT;
    scratch = ExAllocatePoolWithTag(PagedPool, image->Bytes, WK_WDF_TAG);
    if (!scratch) return STATUS_INSUFFICIENT_RESOURCES;
    status = STATUS_INVALID_IMAGE_FORMAT;
    if (WkPbBindEx(file, bytes, scratch, image->Bytes, (ULONG_PTR)carrier->Base,
                   resolver, 1, WKPB_SYSTEM_UNWIND, &result) != WKPB_OK) {
        DbgPrint("WkWdfH: bind refused %ws: %s!%s (%d)\n",
                 image->File, result.Module, result.Name, result.Status);
        goto done;
    }
    start = carrier->Plan.CopyStart;
    if (!WkWdfCarrierBounds(start, image->Bytes, carrierBytes, result.EntryRva))
        goto done;
    /* The checker reads the carrier headers and bounds scratch reads by
     * VendorImageSize, which equals the scratch allocation above. */
    if (WkN6CarrierCheckCode(carrier->Base, carrierBytes, scratch,
                            &carrier->Plan, result.EntryRva) != WKN6C_OK) {
        DbgPrint("WkWdfH: carrier code check refused %ws\n", image->File);
        goto done;
    }
    if (image == &loader) {
        /* Its exports describe the private image, whose header the system
         * never maps. The carrier retains its own header at its base. */
        image->Headers = ExAllocatePoolWithTag(NonPagedPool, start, WK_WDF_TAG);
        if (!image->Headers) {
            status = STATUS_INSUFFICIENT_RESOURCES;
            goto done;
        }
        RtlCopyMemory(image->Headers, scratch, start);
        image->HeaderBytes = start;
    }
    RtlCopyMemory(carrier->Base + start, scratch + start, image->Bytes - start);
    image->CopiedIn = TRUE;
    if (!WkWdfUnwindVisible(carrier->Base, carrierBytes, RtlLookupFunctionEntry)) {
        DbgPrint("WkWdfH: no kernel unwind table for %ws\n", image->File);
        status = STATUS_NOT_SUPPORTED;
        goto done;
    }
    image->Base = carrier->Base;
    image->Entry = result.EntryRva;
    status = STATUS_SUCCESS;
done:
    ExFreePoolWithTag(scratch, WK_WDF_TAG);
    return status;
}

static VOID releaseCarrier(WK_WDF_IMAGE *image)
{
    WK_CARRIER *carrier = &image->Carrier;
    if (image->Headers) ExFreePoolWithTag(image->Headers, WK_WDF_TAG);
    image->Headers = NULL;
    image->HeaderBytes = 0;
    if (image->CopiedIn) {
        /* No private code can run after a failed initialization. Restore
         * the empty table the system registered when it loaded the carrier. */
        RtlZeroMemory(carrier->Base + carrier->Plan.ExceptionRva, carrier->Plan.ExceptionSize);
        image->CopiedIn = FALSE;
    }
    if (carrier->Base) (void)WkCarUnload(carrier);
    image->Base = NULL;
    image->Bytes = image->Entry = 0;
}
#endif

static NTSTATUS mapImage(WK_WDF_IMAGE *image, PDRIVER_INITIALIZE init,
                         const UCHAR *file, ULONG bytes)
{
#ifndef _WIN64
    WKPB_RESULT result = { 0 };
#endif
    WKPB_RESOLVER resolver = { NULL, NULL, 0, resolveImport, NULL };
    UNICODE_STRING name;
    NTSTATUS status;
    resolver.Context = image;
    image->Bytes = WkPbImageSizeForMachine(file, bytes, ownerRange.Machine);
    status = STATUS_INVALID_IMAGE_FORMAT;
    if (image->Bytes && image->Bytes <= WK_WDF_MAX_IMAGE) {
#ifdef _WIN64
        status = bindCarrier(image, file, bytes, &resolver);
#else
        image->Base = ExAllocatePoolWithTag(NonPagedPool, image->Bytes, WK_WDF_TAG);
        if (!image->Base) {
            status = STATUS_INSUFFICIENT_RESOURCES;
        } else if (WkPbBindEx(file, bytes, image->Base, image->Bytes, (ULONG_PTR)image->Base,
                              &resolver, 1, 0, &result) != WKPB_OK) {
            DbgPrint("WkWdfH: bind refused %ws: %s!%s (%d)\n",
                     image->File, result.Module, result.Name, result.Status);
        } else if (result.EntryRva && result.EntryRva < image->Bytes) {
            image->Entry = result.EntryRva;
            status = STATUS_SUCCESS;
        }
#endif
    }
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&name, image->Object);
        status = IoCreateDriver(&name, init);
        if (!NT_SUCCESS(status))
            DbgPrint("WkWdfH: IoCreateDriver %ws: 0x%08lx\n", image->File, (ULONG)status);
    }
#ifndef _WIN64
    if (!NT_SUCCESS(status)) {
        if (image->Base) ExFreePool(image->Base);
        image->Base = NULL;
        image->Bytes = image->Entry = 0;
    }
#endif
    return status;
}

#ifndef _WIN64
static NTSTATUS mapLegacyImage(WK_WDF_IMAGE *image, PDRIVER_INITIALIZE init)
{
    PUCHAR file;
    ULONG bytes;
    NTSTATUS status = readImage(image, &file, &bytes);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WkWdfH: verify %ws: 0x%08lx\n", image->File, (ULONG)status);
        return status;
    }
    status = mapImage(image, init, file, bytes);
    ExFreePool(file);
    return status;
}
#endif

static NTSTATUS enterImage(const WK_WDF_IMAGE *image, PDRIVER_OBJECT driver, PUNICODE_STRING service)
{
    PDRIVER_INITIALIZE entry = (PDRIVER_INITIALIZE)(image->Base + image->Entry);
    NTSTATUS status;
    RtlInitUnicodeString(service, image->Service);
    driver->DriverStart = image->Base;
    driver->DriverSize = image->Bytes;
    status = entry(driver, service);
    if (NT_SUCCESS(status)) driver->DriverUnload = NULL;
    else DbgPrint("WkWdfH: entry %ws: 0x%08lx\n", image->File, (ULONG)status);
    return status;
}

static NTSTATUS NTAPI enterLibrary(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UNICODE_STRING service;
    (void)path;
    return enterImage(&library, driver, &service);
}

static NTSTATUS NTAPI loadLibrary(PUNICODE_STRING service, PVOID *token)
{
    UNICODE_STRING expected;
    NTSTATUS status;
    *token = NULL;
    RtlInitUnicodeString(&expected, library.Service);
    if (!RtlEqualUnicodeString(service, &expected, TRUE)) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    status = KeWaitForSingleObject(&imageLock, Executive, KernelMode, FALSE, NULL);
    if (!NT_SUCCESS(status)) return status;
#ifdef _WIN64
    /* The private library registers before the loader's exports are published. */
    status = STATUS_INVALID_DEVICE_STATE;
    if (!loadingLoader && library.Base) {
        *token = library.Base;
        status = STATUS_SUCCESS;
    }
#else
    /* Do not create a driver object or cache imports against a loader
     * that can still fail entry or host-table installation. */
    if (!loader.Base || loadingLoader || loadingLibrary) {
        status = STATUS_INVALID_DEVICE_STATE;
    } else {
        if (!library.Base) {
            loadingLibrary = TRUE;
            status = mapLegacyImage(&library, enterLibrary);
            loadingLibrary = FALSE;
        }
        if (NT_SUCCESS(status)) *token = library.Base;
    }
#endif
    KeReleaseMutex(&imageLock, FALSE);
    if (!NT_SUCCESS(status)) DbgPrint("WkWdfH: library refused: 0x%08lx\n", (ULONG)status);
    return status;
}

static NTSTATUS NTAPI enterLoader(PDRIVER_OBJECT driver, PUNICODE_STRING path);

#ifdef _WIN64
#include "wkwdfpair.h"
#endif

static NTSTATUS NTAPI enterLoader(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    typedef NTSTATUS (NTAPI *QUERY)(PWK_WDFLDR_HOST_INTERFACE);
    static const GUID type = WK_WDFLDR_HOST_GUID_INIT;
    WK_WDFLDR_HOST_INTERFACE table = { &type, sizeof(table), { loadLibrary, NULL } };
    QUERY query = (QUERY)loaderExport("WdfLdrQueryInterface");
    UNICODE_STRING service;
    NTSTATUS status;
    (void)path;
    if (!query) return STATUS_PROCEDURE_NOT_FOUND;
    status = enterImage(&loader, driver, &service);
    if (NT_SUCCESS(status)) status = query(&table);
#ifdef _WIN64
    /* Library registration can call loader exports through its imports, but
     * clients cannot reach them yet. A library failure also fails the loader
     * entry, so IoCreateDriver withdraws both private driver objects. */
    if (NT_SUCCESS(status))
        status = mapImage(&library, enterLibrary, verifiedLibrary, verifiedLibraryBytes);
#endif
    return status;
}

static NTSTATUS initializeBackend(VOID)
{
#ifndef _WIN64
    ULONG major, minor;
#endif
    kernel.Base = WkWdfSystemModule(NULL, &kernel.Size);
    hal.Base = WkWdfSystemModule("hal.dll", &hal.Size);
    if (!kernel.Base || !hal.Base) return STATUS_PROCEDURE_NOT_FOUND;
#ifndef _WIN64
    PsGetVersion(&major, &minor, NULL, NULL);
    native2000 = major == 5 && minor == 0;
    if (native2000) {
        supplement.Base = WkWdfSystemModule("wkw120.sys", &supplement.Size);
        if (!supplement.Base) return STATUS_PROCEDURE_NOT_FOUND;
    }
#endif
    Wk600NtSetLookup(nativeLookup);
    backendReady = TRUE;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI resolveWdfLdr(PCSTR name, PVOID *address)
{
    NTSTATUS status;
    if (!address) return STATUS_INVALID_PARAMETER;
    *address = NULL;
    if (!name || !*name) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    status = KeWaitForSingleObject(&imageLock, Executive, KernelMode, FALSE, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (loadingLoader) {
        status = STATUS_INVALID_DEVICE_STATE;
    } else if (!loader.Base) {
        loadingLoader = TRUE;
        status = captureBuild();
        if (!NT_SUCCESS(status)) {
            DbgPrint("WkWdfH: capture build: 0x%08lx\n", (ULONG)status);
        } else if (!backendReady) {
            status = initializeBackend();
            if (!NT_SUCCESS(status))
                DbgPrint("WkWdfH: initialize backend: 0x%08lx\n", (ULONG)status);
        }
#ifdef _WIN64
        if (NT_SUCCESS(status)) status = mapPair();
#else
        if (NT_SUCCESS(status)) status = mapLegacyImage(&loader, enterLoader);
#endif
        loadingLoader = FALSE;
    }
    if (NT_SUCCESS(status)) {
        *address = loaderExport(name);
        if (!*address) status = STATUS_PROCEDURE_NOT_FOUND;
    }
    KeReleaseMutex(&imageLock, FALSE);
    if (!NT_SUCCESS(status)) DbgPrint("WkWdfH: loader refused: 0x%08lx\n", (ULONG)status);
    return status;
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG bytes = 0;
    NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
    (void)device;
    if (irp->RequestorMode != KernelMode) {
        status = STATUS_ACCESS_DENIED;
    } else if (stack->MajorFunction == IRP_MJ_CREATE || stack->MajorFunction == IRP_MJ_CLOSE ||
               stack->MajorFunction == IRP_MJ_CLEANUP) {
        status = STATUS_SUCCESS;
    } else if (stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
               stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_WK_WDFH_QUERY_V1 &&
               !stack->Parameters.DeviceIoControl.InputBufferLength) {
        WK_WDFH_V1 *table = irp->AssociatedIrp.SystemBuffer;
        status = STATUS_BUFFER_TOO_SMALL;
        if (table && stack->Parameters.DeviceIoControl.OutputBufferLength >= sizeof(*table)) {
            table->Size = bytes = sizeof(*table);
            table->Version = 1;
            table->ResolveWdfLdrExport = resolveWdfLdr;
            status = STATUS_SUCCESS;
        }
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    unsigned i;
    (void)path;
#ifdef _WIN64
    /* The runtime-generated carrier cannot pass Vista x64 code integrity.
     * Fail before publishing the owner interface so election can fall back. */
    {
        RTL_OSVERSIONINFOW version = { sizeof(version) };
        status = RtlGetVersion(&version);
        if (!NT_SUCCESS(status)) return status;
        if (version.dwMajorVersion != 5 || version.dwMinorVersion != 2)
            return STATUS_NOT_SUPPORTED;
    }
#endif
    KeInitializeMutex(&imageLock, 0);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    RtlInitUnicodeString(&name, WK_WDF_OWNER_DEVICE);
    status = IoCreateDevice(driver, 0, &name, 0x8000, FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (NT_SUCCESS(status)) device->Flags &= ~DO_DEVICE_INITIALIZING;
    else DbgPrint("WkWdfH: IoCreateDevice: 0x%08lx\n", (ULONG)status);
    return status;
}
