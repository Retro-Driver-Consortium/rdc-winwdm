/* Host test of the Route C loader with real PE preflight, mapping and binding.
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wkn6load_host.h"

static const unsigned char *wdfBindAddress;
#define WKN6_WDF_BIND_ADDRESS wdfBindAddress
#define WKN6_TEST
/* The running kernel and HAL by the address of a routine imported from each (NULL: by file name only). */
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
static const unsigned char *kernelProbe, *halProbe;
static int altNames;   /* the module list names them as a boot line's /KERNEL= and /HAL= would */
#define WKN6_KERNEL_PROBE kernelProbe
#define WKN6_HAL_PROBE halProbe
#endif
#include "../ndis/wkn6wdf.c"
#include "../ndis/wkn6load.c"

/* WKN6.SYS's own routines for Windows 7's four usbd.sys names (ndis/wkn6usbd.c, held to Windows 7's answers by
 * qa/usbd_w7_test.c): here a token for each name. */
static int ownValidate, ownGetValue, ownPdoParameter, ownBusTime;
PVOID WkN6UsbdOwn(const char *name)
{
    if (!name) return NULL;
    if (!strcmp(name, "USBD_ValidateConfigurationDescriptor")) return &ownValidate;
    if (!strcmp(name, "USBD_GetRegistryKeyValue")) return &ownGetValue;
    if (!strcmp(name, "USBD_GetPdoRegistryParameter")) return &ownPdoParameter;
    if (!strcmp(name, "USBD_QueryBusTime")) return &ownBusTime;
    return NULL;
}

#define CHECK(x) do { ++checks; assert(x); } while (0)
#define FILE_BYTES 0x600
#define IMAGE_BYTES 0x2000
#define BINDER_NDIS_NAME "NdisGetVersion"
#define LAYER_REGISTER_NAME "NdisMRegisterMiniportDriver"

static unsigned checks, allocations, handles, opens, selected, queries;
static unsigned char vendorFile[FILE_BYTES], nativeImage[IMAGE_BYTES];
static unsigned char wdfImage[IMAGE_BYTES], usbdImage[IMAGE_BYTES], usbdOther[IMAGE_BYTES];
static int usbdListed;   /* the system's USBD.SYS is in the module list; 2: another USBD.SYS follows it */
static const unsigned char *expectSecond;   /* the second import's bound address, when not the HAL's */
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
static unsigned char kernelImage[IMAGE_BYTES], halImage[IMAGE_BYTES];
#endif
static DRIVER_OBJECT driver;
static DRIVER_EXTENSION extension;
static DEVICE_OBJECT device;
static UNICODE_STRING registryPath;
static int serviceKey, parametersKey, vendorHandle, layerFunction, kernelFunction;
static const WCHAR *filename;
static NTSTATUS vendorStatus;
static int missing, deferStop, layerImport;
static unsigned driverReferences;

LONG ObfReferenceObject(PVOID object)
{
    (void)object;
    return (LONG)++driverReferences;
}

LONG ObfDereferenceObject(PVOID object)
{
    (void)object;
    CHECK(driverReferences);
    return (LONG)--driverReferences;
}
static char events[32];
static unsigned eventCount;
static char console[512], debugLog[512];
static unsigned consoleLength;
static size_t debugLength;

static void writeDebugPort(PUCHAR port, UCHAR byte)
{
    assert((ULONG_PTR)port == 0xe9 && consoleLength + 1 < sizeof(console));
    console[consoleLength++] = (char)byte;
    console[consoleLength] = 0;
}

static void event(char name)
{
    assert(eventCount + 1 < sizeof(events));
    events[eventCount++] = name;
    events[eventCount] = 0;
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, unsigned long v)
{
    put16(p, (unsigned)v);
    put16(p + 2, (unsigned)(v >> 16));
}

static unsigned long get32(const unsigned char *p)
{
    return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static unsigned char *peHeader(unsigned char *p, int wide)
{
    unsigned char *opt = p + 0x58;
    p[0] = 'M'; p[1] = 'Z';
    put32(p + 0x3c, 0x40);
    put32(p + 0x40, 0x4550);
    put16(p + 0x44, wide ? 0x8664 : 0x14c);
    put16(p + 0x54, wide ? 0xf0 : 0xe0);
    put16(opt, wide ? 0x20b : 0x10b);
    put32(opt + 56, IMAGE_BYTES);
    put32(opt + 60, 0x200);
    put32(opt + (wide ? 108 : 92), 16);
    return opt;
}

static void makeVendor(const char *ndisName, int wide)
{
    unsigned char *opt, *sec, *data = vendorFile + 0x200;
    memset(vendorFile, 0, sizeof(vendorFile));
    opt = peHeader(vendorFile, wide);
    if (wide) return;
    put16(vendorFile + 0x46, 1);
    put32(opt + 16, 0x1300);
    put32(opt + 104, 0x1000); put32(opt + 108, 60);
    put32(opt + 136, 0x1200); put32(opt + 140, 8);
    sec = opt + 0xe0;
    put32(sec + 8, 0x400); put32(sec + 12, 0x1000);
    put32(sec + 16, 0x400); put32(sec + 20, 0x200);
    put32(data, 0x10b0); put32(data + 12, 0x1080); put32(data + 16, 0x1060);
    put32(data + 20, 0x10b8); put32(data + 32, 0x1090); put32(data + 36, 0x1068);
    put32(data + 0xb0, 0x1100);
    put32(data + 0xb8, 0x1150);
    strcpy((char *)data + 0x80, "NDIS.SYS");
    strcpy((char *)data + 0x90, "hal.dll");
    strcpy((char *)data + 0x102, ndisName);
    strcpy((char *)data + 0x152, "KernelTest");
    put32(data + 0x204, 8);
}

static void addWdfImport(const char *name)
{
    unsigned char *data = vendorFile + 0x200;

    put32(vendorFile + 0x58 + 108, 80);
    put32(data + 40, 0x10c0); put32(data + 52, 0x10a0); put32(data + 56, 0x1070);
    put32(data + 0xc0, 0x1180);
    strcpy((char *)data + 0xa0, "WDFLDR.SYS");
    strcpy((char *)data + 0x182, name);
}

/* The third import descriptor as cng.sys (record 0122, section 5.1). */
static void addCngImport(const char *name)
{
    addWdfImport(name);
    strcpy((char *)vendorFile + 0x200 + 0xa0, "cng.sys");
}

#ifdef WKN6_XP_TABLE
/* Record 0116's binder table as the XP and 2000 images link it (kernel/wkcngtab.c), one name here. */
static int cngOpen;
const WKPB_ENTRY WkCngExports[] = { { "BCryptOpenAlgorithmProvider", &cngOpen } };
const unsigned long WkCngExportCount = 1;
#endif

static void makeExports(unsigned char *mapped, const char *name)
{
    unsigned char *opt = peHeader(mapped, 0);
    unsigned char *exports = mapped + 0x1000;
    put32(opt + 96, 0x1000); put32(opt + 100, 0x100);
    put32(exports + 20, 1); put32(exports + 24, 1);
    put32(exports + 28, 0x1030); put32(exports + 32, 0x1034); put32(exports + 36, 0x1038);
    put32(exports + 0x30, 0x1400); put32(exports + 0x34, 0x1040);
    strcpy((char *)exports + 0x40, name);
}

static void makeWdfExports(int wide, int withClass)
{
    unsigned char *opt, *exports = wdfImage + 0x1000;
    unsigned directory = wide ? 112 : 96;

    memset(wdfImage, 0, sizeof(wdfImage));
    opt = peHeader(wdfImage, wide);
    put32(opt + directory, 0x1000); put32(opt + directory + 4, 0x100);
    put32(exports + 20, withClass ? 3 : 1);
    put32(exports + 24, withClass ? 3 : 1);
    put32(exports + 28, 0x1030); put32(exports + 32, 0x1040);
    put32(exports + 36, 0x1050);
    put32(exports + 0x30, 0x1400); put32(exports + 0x34, 0x1500);
    put32(exports + 0x38, 0x1600);
    put32(exports + 0x40, 0x1060); put32(exports + 0x44, 0x1080);
    put32(exports + 0x48, 0x10a0);
    put16(exports + 0x52, 1); put16(exports + 0x54, 2);
    strcpy((char *)exports + 0x60, "WdfVersionBind");
    strcpy((char *)exports + 0x80, "WdfVersionBindClass");
    strcpy((char *)exports + 0xa0, "WdfVersionUnbindClass");
    wdfBindAddress = wdfImage + 0x1400;
}

static void checkText(PUNICODE_STRING name, const WCHAR *expected)
{
    unsigned i;
    for (i = 0; expected[i]; ++i) assert(name->Buffer[i] == expected[i]);
    CHECK(name->Length == i * sizeof(WCHAR) && name->Buffer[i] == 0);
}

VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    unsigned i = 0;
    while (text[i]) ++i;
    name->Buffer = (PWSTR)text;
    name->Length = i * sizeof(WCHAR);
    name->MaximumLength = name->Length + sizeof(WCHAR);
}

VOID RtlInitAnsiString(PANSI_STRING name, PCSZ text)
{
    name->Buffer = (char *)text;
    name->Length = strlen(text);
    name->MaximumLength = name->Length + 1;
}

NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s, BOOLEAN allocate)
{
    unsigned i;
    CHECK(allocate);
    d->Buffer = malloc(s->MaximumLength * sizeof(WCHAR));
    assert(d->Buffer);
    for (i = 0; i < s->MaximumLength; ++i) d->Buffer[i] = (UCHAR)s->Buffer[i];
    RtlInitUnicodeString(d, d->Buffer);
    return STATUS_SUCCESS;
}

#ifdef WKN6_XP_TABLE
/* The table build (wkn6xp2.h): the loader asks the table for every kernel and HAL name, and only the
 * table may ask the system. The stand-ins answer as the table does: the system's names, the 6.00 names. */
static unsigned tableAttached, tableDetached, tableBusy;
static PDRIVER_OBJECT attachedDriver;
static const char *overrideName;

PVOID WkXp2Lookup(const char *name)
{
    if (!strcmp(name, "WdmTest")) return &kernelFunction;
#ifndef WKN6_NDIS50
    if (!strcmp(name, "KernelTest")) return &kernelFunction;   /* the system's own name, as the table passes it */
#endif
    return NULL;
}

PVOID WkN6TableOverride(const char *name)
{
    return overrideName && !strcmp(name, overrideName) ? (PVOID)&layerFunction : NULL;
}

static unsigned tableReady, tableReadyFails, tableTouched;
VOID WkN6TableAttach(PDRIVER_OBJECT object)
{
    ++tableAttached;
    attachedDriver = object;
}
BOOLEAN WkN6TableReady(VOID) { ++tableReady; return !tableReadyFails; }
PVOID NTAPI WkN6TableGetRoutine(PUNICODE_STRING name) { (void)name; return NULL; }
BOOLEAN WkN6TableRetire(BOOLEAN failedEntry) { return !tableBusy && !(failedEntry && tableTouched); }
VOID WkN6TableDetach(VOID) { ++tableDetached; }
#endif

#ifdef WKN6_NDIS50
#ifndef WKN6_XP_TABLE
static PVOID lookupWdmName(const char *module, const char *name)
{
    if (loadModuleIs(module, "ntoskrnl.exe") && !strcmp(name, "WdmTest")) return &kernelFunction;
    return NULL;
}
#endif
#else
VOID RtlFreeUnicodeString(PUNICODE_STRING name) { free(name->Buffer); }

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
#ifdef WKN6_XP_TABLE
    CHECK(0);   /* only the table asks the system, behind its guard */
#endif
    if (name->Length == sizeof(L"KernelTest") - sizeof(WCHAR) && name->Buffer[0] == 'K') {
        checkText(name, L"KernelTest");
        return &kernelFunction;
    }
    return NULL;
}
#endif

static int pagedFails;   /* paged pool refused (the module list's) */

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    PVOID p;
    if (pagedFails && pool == PagedPool) return NULL;
    p = malloc(bytes);
    CHECK(p && tag == LOAD_TAG);
    CHECK(pool == PagedPool || (pool == NonPagedPool && bytes == IMAGE_BYTES));
    ++allocations;
    return p;
}

VOID ExFreePool(PVOID p)
{
    CHECK(allocations && p);
    --allocations;
    if (p == image) event('F');
    free(p);
}

NTSTATUS IoCreateDevice(PDRIVER_OBJECT object, ULONG ext, PUNICODE_STRING name, ULONG type,
    ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *result)
{
    CHECK(object == &driver && !ext && !name && type == FILE_DEVICE_NETWORK && !characteristics && !exclusive);
    device.Flags = DO_DEVICE_INITIALIZING;
    *result = &device;
    event('D');
    return STATUS_SUCCESS;
}

VOID IoDeleteDevice(PDEVICE_OBJECT d)
{
    CHECK(d == &device && !device.Deleted);
    device.Deleted = 1;
    event('X');
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs)
{
    CHECK(access == KEY_READ && attrs->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    if (!attrs->RootDirectory) {
        CHECK(attrs->ObjectName == &registryPath);
        *key = &serviceKey;
    } else {
        CHECK(attrs->RootDirectory == &serviceKey);
        checkText(attrs->ObjectName, L"Parameters");
        *key = &parametersKey;
    }
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    unsigned n = 0;
    CHECK(key == &parametersKey && kind == KeyValuePartialInformation);
    checkText(name, L"WkNdis6Image");
    if (missing) return STATUS_OBJECT_NAME_NOT_FOUND;
    while (filename[n]) ++n;
    value->Type = REG_SZ;
    value->DataLength = (n + 1) * sizeof(WCHAR);
    *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + value->DataLength;
    CHECK(*returned <= length);
    memcpy(value->Data, filename, value->DataLength);
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateFile(PHANDLE file, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, PIO_STATUS_BLOCK io,
    PLARGE_INTEGER allocation, ULONG attributes, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaLength)
{
    (void)io;
    CHECK(access == (GENERIC_READ | SYNCHRONIZE) && !attrs->RootDirectory && !allocation && !ea && !eaLength);
    CHECK(attributes == FILE_ATTRIBUTE_NORMAL && share == FILE_SHARE_READ && disposition == FILE_OPEN &&
        options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
    checkText(attrs->ObjectName, L"\\SystemRoot\\System32\\Drivers\\vendor.sys");
    *file = &vendorHandle;
    ++handles;
    ++opens;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind)
{
    (void)io;
    CHECK(file == &vendorHandle && length == sizeof(FILE_STANDARD_INFORMATION) && kind == FileStandardInformation);
    ((FILE_STANDARD_INFORMATION *)info)->EndOfFile.QuadPart = sizeof(vendorFile);
    return STATUS_SUCCESS;
}

NTSTATUS ZwReadFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    CHECK(file == &vendorHandle && !eventHandle && !apc && !context && !offset && !key && bytes == sizeof(vendorFile));
    memcpy(buffer, vendorFile, bytes);
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(handles && (key == &serviceKey || key == &parametersKey || key == &vendorHandle));
    --handles;
    return STATUS_SUCCESS;
}

/* The module list as Windows 2000 answers it: a query whose buffer cannot hold the count gets
 * STATUS_INFO_LENGTH_MISMATCH and no size; a buffer that holds the count is told the size. XP and later
 * (querySizesEmpty) tell the size to a query with no buffer too; querySilent tells no size to a buffer too small (2: but to the one-ULONG probe).
 * queryFillers more modules are listed, and each query lists queryGrowth more than the last (modules loaded between
 * calls). queryBadLength answers a success with no length (1), one shorter than the header (2) or one longer than
 * the buffer (3). */
static int querySizesEmpty, querySilent, queryBadLength;
static unsigned queryFillers, queryGrowth, queryGrowthCalls;
static NTSTATUS queryRefusal;
static ULONG queryLengths[8];

NTSTATUS ZwQuerySystemInformation(ULONG kind, PVOID buffer, ULONG length, PULONG returned)
{
    LOAD_MODULES *list = buffer;
    ULONG count = 2, need, i;
    CHECK(kind == LoadModuleInformation && returned);
    if (queries < sizeof(queryLengths) / sizeof(queryLengths[0])) queryLengths[queries] = buffer ? length : 0;
    ++queries;
    if (queryRefusal) return queryRefusal;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    count += 2;
#endif
    count += (ULONG)usbdListed;
    count += queryFillers;
    if (queryGrowthCalls) {
        queryFillers += queryGrowth;
        --queryGrowthCalls;
    }
    need = FIELD_OFFSET(LOAD_MODULES, Modules) + count * sizeof(LOAD_MODULE);
    if (!buffer || length < sizeof(ULONG)) {
        if (querySizesEmpty) *returned = need;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (length < need) {
        if (!querySilent || (querySilent == 2 && length == sizeof(ULONG))) *returned = need;
        list->Count = count;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    *returned = queryBadLength == 1 ? 0 : queryBadLength == 2 ? 2 : queryBadLength == 3 ? length + 1 : need;
    memset(list, 0, need);
    list->Count = 1;
    list->Modules[0].ImageBase = nativeImage;
    list->Modules[0].ImageSize = sizeof(nativeImage);
    strcpy(list->Modules[0].FullPathName, "\\SystemRoot\\NDIS.SYS");
    list->Modules[0].OffsetToFileName = sizeof("\\SystemRoot\\") - 1;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    list->Count = 3;
    list->Modules[1].ImageBase = kernelImage;
    list->Modules[1].ImageSize = sizeof(kernelImage);
    if (altNames) strcpy(list->Modules[1].FullPathName, "\\SystemRoot\\NTCHK.EXE");
    else
#ifdef WKN6_NDIS50
    strcpy(list->Modules[1].FullPathName, "\\SystemRoot\\NTOSKRNL.EXE");
#else
    strcpy(list->Modules[1].FullPathName, "\\SystemRoot\\NTKRNLPA.EXE");   /* XP's PAE kernel keeps its name */
#endif
    list->Modules[1].OffsetToFileName = sizeof("\\SystemRoot\\") - 1;
    list->Modules[2].ImageBase = halImage;
    list->Modules[2].ImageSize = sizeof(halImage);
    strcpy(list->Modules[2].FullPathName, altNames ? "\\SystemRoot\\HALCHK.DLL" : "\\SystemRoot\\HAL.DLL");
    list->Modules[2].OffsetToFileName = sizeof("\\SystemRoot\\") - 1;
#endif
    list->Modules[list->Count].ImageBase = wdfImage;
    list->Modules[list->Count].ImageSize = sizeof(wdfImage);
    strcpy(list->Modules[list->Count].FullPathName, "\\SystemRoot\\WDFLDR.SYS");
    list->Modules[list->Count].OffsetToFileName = sizeof("\\SystemRoot\\") - 1;
    ++list->Count;
    if (usbdListed) {
        list->Modules[list->Count].ImageBase = usbdImage;
        list->Modules[list->Count].ImageSize = sizeof(usbdImage);
        strcpy(list->Modules[list->Count].FullPathName, "\\SystemRoot\\System32\\DRIVERS\\USBD.SYS");
        list->Modules[list->Count].OffsetToFileName = sizeof("\\SystemRoot\\System32\\DRIVERS\\") - 1;
        ++list->Count;
    }
    if (usbdListed == 2) {
        list->Modules[list->Count].ImageBase = usbdOther;
        list->Modules[list->Count].ImageSize = sizeof(usbdOther);
        strcpy(list->Modules[list->Count].FullPathName, "\\??\\C:\\VENDOR\\USBD.SYS");
        list->Modules[list->Count].OffsetToFileName = sizeof("\\??\\C:\\VENDOR\\") - 1;
        ++list->Count;
    }
    for (i = list->Count; i < count; ++i) {
        snprintf(list->Modules[i].FullPathName, sizeof(list->Modules[i].FullPathName), "\\SystemRoot\\FILL%04u.SYS",
            (unsigned)i);
        list->Modules[i].OffsetToFileName = sizeof("\\SystemRoot\\") - 1;
    }
    list->Count = count;
    return STATUS_SUCCESS;
}

ULONG DbgPrint(const char *format, ...)
{
    va_list args;
    int length;

    va_start(args, format);
    length = vsnprintf(debugLog + debugLength, sizeof(debugLog) - debugLength, format, args);
    va_end(args);
    assert(length >= 0 && (size_t)length < sizeof(debugLog) - debugLength);
    debugLength += (size_t)length;
    return 0;
}

NTSTATUS NTAPI WdfVersionBind(PDRIVER_OBJECT object, PUNICODE_STRING path, PVOID info, PVOID *globals)
{
    (void)object; (void)path; (void)info; (void)globals;
    return STATUS_UNSUCCESSFUL;
}

NTSTATUS NTAPI WdfVersionUnbind(PUNICODE_STRING path, PVOID info, PVOID globals)
{
    (void)path; (void)info; (void)globals;
    return STATUS_UNSUCCESSFUL;
}

static int failSysStart;
WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT d)
{
    CHECK(d == &device && !d->Deleted);
    event('S');
    return failSysStart ? WKN6_STATUS_RESOURCES : WKN6_STATUS_SUCCESS;
}

VOID WkN6SysReadSetup(void) { event('R'); }
static PDRIVER_ADD_DEVICE retiredAdd;
VOID WkN6SysSetRetiredEntries(PDRIVER_DISPATCH const *dispatch, PDRIVER_ADD_DEVICE addDevice)
{
    CHECK((dispatch != NULL) == (addDevice != NULL));
    retiredAdd = addDevice;
}

static int vendorBackOnStop;
static NTSTATUS vendorDispatch(PDEVICE_OBJECT d, PIRP irp);
static NTSTATUS vendorAdd(PDRIVER_OBJECT object, PDEVICE_OBJECT d);

int WkN6SysStop(void)
{
    CHECK(workDevice == &device && !device.Deleted);
    event('T');
    if (!deferStop && vendorBackOnStop) {   /* as sysCompleteWithdraw does when the withdrawal completes */
        driver.MajorFunction[IRP_MJ_PNP] = vendorDispatch;
        extension.AddDevice = vendorAdd;
    }
    return !deferStop;
}

int WkN6SysSelectResolver(const char *const *names, unsigned count, const WKPB_RESOLVER *native,
    WKPB_RESOLVER *resolver)
{
    static const WKPB_ENTRY layerTable[] = {{ LAYER_REGISTER_NAME, &layerFunction }};
    CHECK(count == 1 && names[0] && native->Callback);
    event('P');
    if (strcmp(names[0], LAYER_REGISTER_NAME)) return 0;
    resolver->Module = "ndis.sys";
    resolver->Table = layerTable;
    resolver->Count = 1;
    resolver->Callback = NULL;
    resolver->Context = NULL;
    ++selected;
    return 1;
}

static VOID vendorUnload(PDRIVER_OBJECT object)
{
    CHECK(object == &driver && image && !device.Deleted);
    event('V');
}

static VOID glueUnload(PDRIVER_OBJECT object)
{
    CHECK(object == &driver && image);
    event('G');
    vendorUnload(object);
}

static NTSTATUS vendorDispatch(PDEVICE_OBJECT d, PIRP irp)
{
    (void)d; (void)irp;
    return STATUS_SUCCESS;
}

static NTSTATUS vendorAdd(PDRIVER_OBJECT object, PDEVICE_OBJECT d)
{
    (void)object; (void)d;
    return STATUS_SUCCESS;
}

VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT object, NTSTATUS status)
{
    CHECK(object == &driver && status == vendorStatus && image && allocations == 1);
    CHECK(object->DriverUnload == vendorUnload);
    event('C');
    if (NT_SUCCESS(status) && layerImport) object->DriverUnload = glueUnload;
}

static NTSTATUS callVendor(PUCHAR entry, PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    PVOID ndisAddress = layerImport ? (PVOID)&layerFunction : (PVOID)(nativeImage + 0x1400);
    CHECK(entry == image + 0x1300 && object == &driver && path == &registryPath);
    CHECK(!handles && allocations == 1 && !device.Flags);
    CHECK(get32(image + 0x1060) == (uint32_t)(ULONG_PTR)ndisAddress);
    if (expectSecond)
        CHECK(get32(image + 0x1068) == (uint32_t)(ULONG_PTR)expectSecond);
    else
#ifdef WKN6_NDIS50
    CHECK(get32(image + 0x1068) == (uint32_t)(ULONG_PTR)(halImage + 0x1400));
#else
    CHECK(get32(image + 0x1068) == (uint32_t)(ULONG_PTR)&kernelFunction);
#endif
    event('E');
    object->MajorFunction[IRP_MJ_PNP] = vendorDispatch;
    object->DriverExtension->AddDevice = vendorAdd;
    object->DriverUnload = vendorUnload;
    return vendorStatus;
}

static void reset(const char *import, int wide)
{
    CHECK(!allocations && !handles && !workDevice && !image);
    memset(&driver, 0, sizeof(driver));
    memset(&extension, 0, sizeof(extension));
    memset(&device, 0, sizeof(device));
    driver.DriverExtension = &extension;
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\Services\\Vendor");
    filename = L"vendor.sys";
    makeExports(nativeImage, BINDER_NDIS_NAME);
    makeExports(usbdImage, "USBD_GetUSBDIVersion");
    makeExports(usbdOther, "USBD_GetUSBDIVersion");
    usbdListed = 1;
    expectSecond = NULL;
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    makeExports(kernelImage, "NtTest");
    makeExports(halImage, "KernelTest");
#endif
    makeVendor(import, wide);
    missing = deferStop = 0;
    driverReferences = 0;
    vendorStatus = STATUS_SUCCESS;
    layerImport = !strcmp(import, LAYER_REGISTER_NAME);
    opens = selected = queries = eventCount = 0;
    events[0] = 0;
    consoleLength = 0;
    console[0] = 0;
    debugLength = 0;
    debugLog[0] = 0;
}

/* A route that cannot start (its packet pool, before its lock exists): only the work device is undone, no stop
 * is asked of the route, and the entry fails with the driver object as it was. */
static void startFails(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    failSysStart = 1;
    CHECK(DriverEntry(&driver, &registryPath) == (NTSTATUS)WKN6_STATUS_RESOURCES);
    failSysStart = 0;
    CHECK(!strcmp(events, "DSX") && device.Deleted && !workDevice && !allocations && !driver.DriverUnload);
}

static void good(const char *import)
{
    reset(import, 0);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    /* The kernel names bind through the module list's kernel and HAL (read once). */
    CHECK(opens == 1 && selected == (unsigned)layerImport && queries == 2);
#else
    CHECK(opens == 1 && selected == (unsigned)layerImport && queries == (layerImport ? 0u : 2u));
#endif
    CHECK(!strcmp(events, "DSRPREC") && driver.DriverUnload == unload);
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=00000000\n"
        "WKN6: image DriverEntry status=00000000\n") && !debugLength);
    driver.DriverUnload(&driver);
    CHECK(!strcmp(events, layerImport ? "DSRPRECGVTFX" : "DSRPRECVTFX"));
    CHECK(!allocations && !handles && device.Deleted && !driver.DriverUnload);
}

#if defined(WKN6_NDIS50) && defined(WKN6_XP_TABLE)
/* The PE binder must write the table override into the vendor IAT even when
 * the mapped kernel exports the same name. The shim test checks the wrapper. */
static void wmiImport(void)
{
    static const char name[] = "IoWMIRegistrationControl";
    unsigned char *data = vendorFile + 0x200;

    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "ntoskrnl.exe");
    strcpy((char *)data + 0x152, name);
    makeExports(kernelImage, name);
    overrideName = name;
    expectSecond = (const unsigned char *)&layerFunction;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(WkN6NativeKernelName(name) == kernelImage + 0x1400);
    driver.DriverUnload(&driver);
    CHECK(!allocations && !handles && device.Deleted);
    expectSecond = NULL;
    overrideName = NULL;
}
#endif

static void refused(void)
{
    reset(LAYER_REGISTER_NAME, 1);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(opens == 1 && !selected && !strcmp(events, "DSRTX"));

    reset(LAYER_REGISTER_NAME, 0);
    missing = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(!opens && !strcmp(events, "DSRTX"));
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=c0000034\n"));

    reset(LAYER_REGISTER_NAME, 0);
    filename = L"..\\vendor.sys";
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!opens && !strcmp(events, "DSRTX"));

    reset(LAYER_REGISTER_NAME, 0);
    filename = L"dir/vendor.sys";
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!opens && !strcmp(events, "DSRTX"));

    reset("MissingNdisExport", 0);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(opens == 1 && !selected && queries == 2 && !strcmp(events, "DSRPTFX"));

    reset(LAYER_REGISTER_NAME, 0);
    put32(vendorFile + 0x404, 7); /* Invalid relocation block size. */
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=00000000\n"
        "WKN6: bind refused module= name= ordinal=00000000 status=00000004\n"));
    CHECK(!strcmp(debugLog, "WKN6: bind refused module= name= ordinal=0 status=4\n"));
}

static void missingImports(void)
{
    static const char details[] =
        "WKN6: unresolved module=ntoskrnl.exe name=MissingOne ordinal=00000000\n"
        "WKN6: unresolved module=ntoskrnl.exe name=MissingTwo ordinal=00000000\n"
        "WKN6: unresolved module=ntoskrnl.exe name=MissingThree ordinal=00000000\n";
    static const char prefix[] = "WKN6: entry\nWKN6: image read status=00000000\n";
    unsigned char *data = vendorFile + 0x200;

    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "ntoskrnl.exe");
    put32(data + 20, 0x10c0);
    put32(data + 36, 0x10d0);
    put32(data + 0xc0, 0x1150);
    put32(data + 0xc4, 0x1170);
    put32(data + 0xc8, 0x1190);
    strcpy((char *)data + 0x152, "MissingOne");
    strcpy((char *)data + 0x172, "MissingTwo");
    strcpy((char *)data + 0x192, "MissingThree");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(!strncmp(console, prefix, sizeof(prefix) - 1));
    CHECK(!strncmp(console + sizeof(prefix) - 1, details, sizeof(details) - 1));
    CHECK(!strcmp(console + sizeof(prefix) + sizeof(details) - 2,
        "WKN6: bind refused module=ntoskrnl.exe name=MissingOne ordinal=00000000 status=00000006\n"
        "WKN6: unresolved total=00000003\n"));
    CHECK(!strncmp(debugLog, details, sizeof(details) - 1));
    CHECK(!strcmp(debugLog + sizeof(details) - 1,
        "WKN6: bind refused module=ntoskrnl.exe name=MissingOne ordinal=0 status=6\n"
        "WKN6: unresolved total=00000003\n"));

    reset(LAYER_REGISTER_NAME, 0);
    put32(data + 0xb8, 0x8000002aUL);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(strstr(console, "WKN6: unresolved module=hal.dll name=(none) ordinal=0000002a\n") != NULL);
    CHECK(strstr(debugLog, "WKN6: unresolved module=hal.dll name=(none) ordinal=0000002a\n") != NULL);
}

static void wdfImports(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    addWdfImport("WdfVersionBind");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
#ifdef WKN6_TRACE
    CHECK(get32(image + 0x1070) == (uint32_t)(ULONG_PTR)&traceWdfVersionBind);
#else
    CHECK(get32(image + 0x1070) == (uint32_t)(ULONG_PTR)&WdfVersionBind);
#endif
    driver.DriverUnload(&driver);

    reset(LAYER_REGISTER_NAME, 0);
    makeWdfExports(0, 0);
    addWdfImport("WdfVersionBindClass");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(get32(image + 0x1070) == (uint32_t)(ULONG_PTR)&bindWdfClass);
    CHECK(systemWdfBase == wdfImage && systemWdfSize == sizeof(wdfImage) && queries == 2);
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=00000000\n"
        "WKN6: image DriverEntry status=00000000\n"));
    {
        typedef NTSTATUS (NTAPI *WDF_BIND)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID, PVOID *);
        typedef NTSTATUS (NTAPI *WDF_UNBIND)(PUNICODE_STRING, PVOID, PVOID);
        consoleLength = 0;
        CHECK(((WDF_BIND)WkN6SystemWdf[0].Address)(&driver, &registryPath, NULL, NULL) ==
            STATUS_UNSUCCESSFUL);
        CHECK(((WDF_UNBIND)WkN6SystemWdf[1].Address)(&registryPath, NULL, NULL) ==
            STATUS_UNSUCCESSFUL);
        CHECK(((WDF_CLASS)WkN6SystemWdf[2].Address)(NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
        ((WDF_UNBIND_CLASS)WkN6SystemWdf[3].Address)(NULL, NULL, NULL);
#ifdef WK6_INIT_TRACE
        CHECK(!strcmp(console,
            "WKN6T: call WdfVersionBind status=00000000\n"
            "WKN6T: non-success WdfVersionBind status=c0000001\n"
            "WKN6T: call WdfVersionUnbind status=00000000\n"
            "WKN6T: non-success WdfVersionUnbind status=c0000001\n"
            "WKN6T: call WdfVersionBindClass status=00000000\nWKN6T: wdf class export absent\n"
            "WKN6T: non-success WdfVersionBindClass status=c00000bb\n"
            "WKN6T: call WdfVersionUnbindClass\nWKN6T: wdf class export absent\n"));
#elif defined(WKN6_TRACE)
        CHECK(!strcmp(console,
            "WKN6T: call WdfVersionBind\nWKN6T: ret WdfVersionBind status=c0000001\n"
            "WKN6T: call WdfVersionUnbind\nWKN6T: ret WdfVersionUnbind status=c0000001\n"
            "WKN6T: call WdfVersionBindClass\nWKN6T: wdf class export absent\n"
            "WKN6T: ret WdfVersionBindClass status=c00000bb\n"
            "WKN6T: call WdfVersionUnbindClass\nWKN6T: wdf class export absent\n"));
#endif
    }
    driver.DriverUnload(&driver);

    reset(LAYER_REGISTER_NAME, 0);
    /* KernelTest exists in HAL's resolver, but WDFLDR does not export it. */
    addWdfImport("KernelTest");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=00000000\n"
        "WKN6: unresolved module=WDFLDR.SYS name=KernelTest ordinal=00000000\n"
        "WKN6: bind refused module=WDFLDR.SYS name=KernelTest ordinal=00000000 status=00000006\n"
        "WKN6: unresolved total=00000001\n"));
}

/* usbd.sys binds to the system's own USBD.SYS from the module list, and to nothing else (record 0089, section 3b). */
static void usbdImports(void)
{
    static const char prefix[] = "WKN6: entry\nWKN6: image read status=00000000\n";
    unsigned char *data = vendorFile + 0x200;

    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "USBD.SYS");
    strcpy((char *)data + 0x152, "USBD_GetUSBDIVersion");
    expectSecond = usbdImage + 0x1400;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    expectSecond = NULL;
    CHECK(!strcmp(events, "DSRPREC") && queries == 2);
    CHECK(!strcmp(console, "WKN6: entry\nWKN6: image read status=00000000\n"
        "WKN6: image DriverEntry status=00000000\n"));
    driver.DriverUnload(&driver);
    CHECK(!allocations && !handles && device.Deleted);

    /* A second USBD.SYS, loaded later from another path, is not taken: the first of the name binds, as the
     * system's own loader binds an import. */
    reset(LAYER_REGISTER_NAME, 0);
    usbdListed = 2;
    strcpy((char *)data + 0x90, "USBD.SYS");
    strcpy((char *)data + 0x152, "USBD_GetUSBDIVersion");
    expectSecond = usbdImage + 0x1400;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(!strcmp(events, "DSRPREC"));
    driver.DriverUnload(&driver);
    CHECK(!allocations && !handles && device.Deleted);

    /* No USBD.SYS loaded: said once, the import left unresolved and the image refused. */
    reset(LAYER_REGISTER_NAME, 0);
    usbdListed = 0;
    strcpy((char *)data + 0x90, "USBD.SYS");
    strcpy((char *)data + 0x152, "USBD_GetUSBDIVersion");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(!strncmp(console, prefix, sizeof(prefix) - 1));
    CHECK(!strcmp(console + sizeof(prefix) - 1, "WKN6: usbd.sys is not loaded\n"
        "WKN6: unresolved module=USBD.SYS name=USBD_GetUSBDIVersion ordinal=00000000\n"
        "WKN6: bind refused module=USBD.SYS name=USBD_GetUSBDIVersion ordinal=00000000 status=00000006\n"
        "WKN6: unresolved total=00000001\n"));

    /* A name USBD.SYS lacks is not taken from the kernel or the HAL, which export it here. */
    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "usbd.sys");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
    CHECK(!strcmp(console + sizeof(prefix) - 1,
        "WKN6: unresolved module=usbd.sys name=KernelTest ordinal=00000000\n"
        "WKN6: bind refused module=usbd.sys name=KernelTest ordinal=00000000 status=00000006\n"
        "WKN6: unresolved total=00000001\n"));

    /* An ordinal import of usbd.sys answers nothing, though USBD.SYS exports that ordinal (base 7, its one function). */
    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "USBD.SYS");
    put32(data + 0xb8, 0x80000007UL);
    put32(usbdImage + 0x1000 + 16, 7);
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(strstr(console, "WKN6: unresolved module=USBD.SYS name=(none) ordinal=00000007\n") != NULL);
    CHECK(!allocations && !handles && device.Deleted);
    put32(usbdImage + 0x1000 + 16, 0);
    CHECK(resolveUsbd(&(NATIVE_NDIS){ 0 }, "ntoskrnl.exe", "USBD_GetUSBDIVersion", 0) == NULL);

    /* Windows 7's four: a name USBD.SYS lacks is WKN6.SYS's own, bound into the image. */
    reset(LAYER_REGISTER_NAME, 0);
    strcpy((char *)data + 0x90, "USBD.SYS");
    strcpy((char *)data + 0x152, "USBD_ValidateConfigurationDescriptor");
    expectSecond = (const unsigned char *)&ownValidate;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    expectSecond = NULL;
    CHECK(!strcmp(events, "DSRPREC"));
    driver.DriverUnload(&driver);
    CHECK(!allocations && !handles && device.Deleted);
    {
        NATIVE_NDIS n = { 0 };
        n.Queried = 1;
        n.UsbdBase = usbdImage;
        n.UsbdSize = sizeof(usbdImage);
        CHECK(resolveUsbd(&n, "USBD.SYS", "USBD_GetRegistryKeyValue", 0) == &ownGetValue);
        CHECK(resolveUsbd(&n, "usbd.sys", "USBD_GetPdoRegistryParameter", 0) == &ownPdoParameter);
        CHECK(resolveUsbd(&n, "USBD.SYS", "USBD_GetUSBDIVersion", 0) == usbdImage + 0x1400);
        CHECK(resolveUsbd(&n, "USBD.SYS", NULL, 3) == NULL);
        CHECK(resolveUsbd(&n, "USBD.SYS", "USBD_Unknown", 0) == NULL);
        /* A name the system's USBD.SYS exports is the system's, though WKN6.SYS has its own. */
        static const char *const four[] = { "USBD_ValidateConfigurationDescriptor", "USBD_GetRegistryKeyValue",
                                            "USBD_GetPdoRegistryParameter", "USBD_QueryBusTime" };
        void *const own[] = { &ownValidate, &ownGetValue, &ownPdoParameter, &ownBusTime };
        for (unsigned k = 0; k < 4; ++k) {
            makeExports(usbdImage, four[k]);
            CHECK(resolveUsbd(&n, "USBD.SYS", four[k], 0) == usbdImage + 0x1400);
            makeExports(usbdImage, "USBD_GetUSBDIVersion");
            CHECK(resolveUsbd(&n, "USBD.SYS", four[k], 0) == own[k]);
        }
        /* No USBD.SYS loaded: not even the four. */
        n.UsbdBase = NULL;
        n.UsbdSize = 0;
        n.UsbdTold = 1;
        CHECK(resolveUsbd(&n, "USBD.SYS", "USBD_ValidateConfigurationDescriptor", 0) == NULL);
        CHECK(resolveUsbd(&n, "ntoskrnl.exe", "USBD_ValidateConfigurationDescriptor", 0) == NULL);
    }
}

/* An image importing cng.sys binds to WkCngExports on the XP and 2000 builds; elsewhere, and for a name
 * the table lacks, the import is unresolved and the image is refused before its entry runs. */
static void cngImports(void)
{
#ifdef WKN6_XP_TABLE
    reset(LAYER_REGISTER_NAME, 0);
    addCngImport("BCryptOpenAlgorithmProvider");
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(get32(image + 0x1070) == (uint32_t)(ULONG_PTR)&cngOpen);
    driver.DriverUnload(&driver);
#endif
    reset(LAYER_REGISTER_NAME, 0);
    addCngImport(
#ifdef WKN6_XP_TABLE
        "BCryptMissing"
#else
        "BCryptOpenAlgorithmProvider"
#endif
        );
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!strcmp(events, "DSRPTFX") && !allocations && !handles && device.Deleted);
#ifdef WKN6_XP_TABLE
    CHECK(strstr(console, "WKN6: unresolved module=cng.sys name=BCryptMissing ordinal=00000000\n") != NULL);
#else
    CHECK(strstr(console, "WKN6: unresolved module=cng.sys name=BCryptOpenAlgorithmProvider ordinal=00000000\n") != NULL);
#endif
}

static void wdfLookup(void)
{
    unsigned char noHeader[64] = { 0 };
    int wide;

    WkN6SetSystemWdfImage(wdfImage, sizeof(wdfImage));
    /* The binder reads the build's PE format only (WK_PE64, record 0088):
     * a system WDF image of the other format answers nothing. */
#ifdef WK_PE64
    makeWdfExports(0, 1);
    CHECK(findWdfClass("WdfVersionBindClass") == NULL);
    for (wide = 1; wide <= 1; ++wide) {
#else
    makeWdfExports(1, 1);
    CHECK(findWdfClass("WdfVersionBindClass") == NULL);
    for (wide = 0; wide <= 0; ++wide) {
#endif
        makeWdfExports(wide, 1);
        CHECK(findWdfClass("WdfVersionBindClass") == (PVOID)(wdfImage + 0x1500));
        CHECK(findWdfClass("WdfVersionUnbindClass") == (PVOID)(wdfImage + 0x1600));
        ++wdfBindAddress;
        CHECK(findWdfClass("WdfVersionBindClass") == NULL);
        --wdfBindAddress;
        put32(wdfImage + 0x1044, sizeof(wdfImage) - 1);
        wdfImage[sizeof(wdfImage) - 1] = 'W'; /* Unterminated name at the image boundary. */
        CHECK(bindWdfClass(NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
    }
    WkN6SetSystemWdfImage(noHeader, sizeof(noHeader));
    wdfBindAddress = noHeader + sizeof(noHeader) - 1;
    CHECK(bindWdfClass(NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
    noHeader[0] = 'M'; noHeader[1] = 'Z';
    put32(noHeader + 0x3c, sizeof(noHeader));
    CHECK(bindWdfClass(NULL, NULL, NULL) == STATUS_NOT_SUPPORTED);
    WkN6SetSystemWdfImage(NULL, 0);
    wdfBindAddress = NULL;
}

static void failedEntry(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == vendorStatus);
    CHECK(!strcmp(events, "DSRPRECTFX"));
    CHECK(!driver.DriverUnload && !extension.AddDevice && !driver.MajorFunction[IRP_MJ_PNP]);
    CHECK(!allocations && !handles && device.Deleted);
}

static void retained(int failEntry)
{
    reset(LAYER_REGISTER_NAME, 0);
    deferStop = 1;
    if (failEntry) {
        vendorStatus = STATUS_UNSUCCESSFUL;
        vendorBackOnStop = 1;
        /* The native NDIS still holds the image: the failure is not reported, so Windows keeps the
         * driver mapped, and the unload routine retries the withdrawal without the vendor's unload. */
        CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
        CHECK(!strcmp(events, "DSRPRECT") && driver.DriverUnload == unload);
        CHECK(extension.AddDevice && extension.AddDevice != vendorAdd && extension.AddDevice(&driver, &device) == STATUS_UNSUCCESSFUL);
        CHECK(strstr(console, "WKN6: failed entry kept loaded until the native withdrawal completes\n") != NULL);
    } else {
        CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
        driver.DriverUnload(&driver);
        CHECK(!strcmp(events, "DSRPRECGVT") && driver.DriverUnload == unload);
    }
    CHECK(allocations == 1 && workDevice == &device && !device.Deleted && image && image[0] == 'M');
    CHECK(strstr(console, "WKN6: native withdrawal pending\n") != NULL);
    /* The unload that could not withdraw keeps one reference on the driver object, once. */
    CHECK(driverReferences == (failEntry ? 0u : 1u));
    if (failEntry) {
        driver.DriverUnload(&driver);
        CHECK(driverReferences == 1u && workDevice == &device && !device.Deleted);
        deferStop = 0;
        events[0] = 0; eventCount = 0;
        driver.DriverUnload(&driver);
        CHECK(!allocations && device.Deleted && !driverReferences);
        /* The vendor's entries the native withdrawal gave back are replaced by the system's before the image goes. */
        CHECK(!driver.MajorFunction[IRP_MJ_PNP] && extension.AddDevice != vendorAdd);
        vendorBackOnStop = 0;
        return;
    }
    deferStop = 0;
    driver.DriverUnload(&driver);
    CHECK(!strcmp(events, failEntry ? "DSRPRECTTFX" : "DSRPRECGVTTFX"));
    CHECK(!allocations && device.Deleted && !driverReferences);
}

#ifdef WKN6_XP_TABLE
/* A work item queued through the table keeps the image: the unload that finds one pending keeps the
 * driver (one reference) and the image, and the next unload with none pending withdraws and detaches. */
static void tablePending(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    tableAttached = tableDetached = 0;
    tableBusy = 1;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(tableAttached == 1 && attachedDriver == &driver && !tableDetached);
    vendorBackOnStop = 1;
    driver.DriverUnload(&driver);
    CHECK(strstr(console, "WKN6: work item pending\n") != NULL);
    /* A successful entry too: the vendor's entries the withdrawal gave back are replaced by the system's before
     * the image is kept for the pending item, so nothing points into it when a later unload frees it. */
    CHECK(!driver.MajorFunction[IRP_MJ_PNP] && extension.AddDevice == keptAddDevice);
    vendorBackOnStop = 0;
    CHECK(allocations == 1 && image && image[0] == 'M' && workDevice == &device && !device.Deleted);
    CHECK(!tableDetached && driverReferences == 1u && driver.DriverUnload == unload);
    /* With the item still pending a second unload keeps the images again, and the driver reference stays once. */
    driver.DriverUnload(&driver);
    CHECK(allocations == 1 && !device.Deleted && !tableDetached && driverReferences == 1u);
    /* The item finishing leaves the state as it is: nothing is cleaned up from a worker, the images and the one
     * reference stay until the next unload or the restart. */
    tableBusy = 0;
    CHECK(allocations == 1 && !device.Deleted && !tableDetached && driverReferences == 1u);
    /* The next unload withdraws, detaches and drops the one reference. */
    driver.DriverUnload(&driver);
    CHECK(!allocations && device.Deleted && !driverReferences && tableDetached == 1);
    CHECK(!driver.MajorFunction[IRP_MJ_PNP] && extension.AddDevice != vendorAdd);
}
#endif

#ifdef WKN6_XP_TABLE
/* A failed entry that queued an item: WKN6 stays (the system would unmap it with the worker still leaving), the
 * vendor's dispatch entries go back to the system's at once, and a later unload frees everything. */
static void tableFailedEntry(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    tableAttached = tableDetached = 0;
    tableBusy = 0;
    tableTouched = 1;
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(strstr(console, "WKN6: work item pending\n") != NULL);
    CHECK(strstr(console, "WKN6: failed entry kept loaded until the native withdrawal completes\n") != NULL);
    CHECK(allocations == 1 && image && !device.Deleted && !tableDetached && driver.DriverUnload == unload);
    CHECK(!driver.MajorFunction[IRP_MJ_PNP]);   /* the vendor's entry is gone with the failure */
    tableTouched = 0;
    driver.DriverUnload(&driver);
    CHECK(!allocations && device.Deleted && tableDetached == 1);
}
#endif

#ifdef WKN6_XP_TABLE
/* A failed entry retained for a deferred native withdrawal, an item still pending when that withdrawal completes: the
 * vendor's entries the withdrawal gave back are replaced at once, the images stay, and a later unload frees them. */
static void tableFailedEntryDeferred(void)
{
    reset(LAYER_REGISTER_NAME, 0);
    tableAttached = tableDetached = 0;
    tableBusy = 1;
    tableTouched = 0;
    deferStop = 1;
    vendorBackOnStop = 1;
    vendorStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, &registryPath) == STATUS_SUCCESS);
    CHECK(allocations == 1 && driver.DriverUnload == unload);
    deferStop = 0;   /* the native withdrawal completes: the fake gives the vendor's entries back */
    driver.DriverUnload(&driver);
    CHECK(strstr(console, "WKN6: work item pending\n") != NULL);
    CHECK(allocations == 1 && !device.Deleted && !tableDetached);
    CHECK(!driver.MajorFunction[IRP_MJ_PNP] && extension.AddDevice != vendorAdd && extension.AddDevice != NULL);
    CHECK(extension.AddDevice(&driver, &device) == STATUS_UNSUCCESSFUL);
    tableBusy = 0;
    driver.DriverUnload(&driver);
    CHECK(!allocations && device.Deleted && tableDetached == 1);
    vendorBackOnStop = 0;
}
#endif

/* findNdis reads the list as each system answers it (issue 0009). */
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
#define QUERY_BASE 5u   /* NDIS, the kernel, the HAL, WDFLDR, USBD */
#else
#define QUERY_BASE 3u   /* NDIS, WDFLDR, USBD */
#endif
static void queryCase(int sizesEmpty, int silent, unsigned fillers, unsigned growth, unsigned growthCalls)
{
    querySizesEmpty = sizesEmpty;
    querySilent = silent;
    queryFillers = fillers;
    queryGrowth = growth;
    queryGrowthCalls = growthCalls;
    queryRefusal = 0;
    queryBadLength = 0;
    pagedFails = 0;
    usbdListed = 1;   /* USBD.SYS is found in the same read (record 0089, section 3b) */
    queries = 0;
    memset(queryLengths, 0, sizeof(queryLengths));
}

static int queryFinds(void)
{
    NATIVE_NDIS modules;
    memset(&modules, 0, sizeof(modules));
    findNdis(&modules);
    CHECK(modules.Queried && !allocations);
    if (!modules.Base) {
        CHECK(!modules.WdfBase && !modules.UsbdBase);
        return 0;
    }
    CHECK(modules.Base == nativeImage && modules.Size == sizeof(nativeImage));
    CHECK(modules.WdfBase == wdfImage && modules.WdfSize == sizeof(wdfImage));
    CHECK(modules.UsbdBase == usbdImage && modules.UsbdSize == sizeof(usbdImage));
    return 1;
}

static void moduleQueries(void)
{
    const ULONG entry = sizeof(LOAD_MODULE);
    /* Windows 2000: no size for a query with no buffer; the size probe holds the count. */
    queryCase(0, 0, 0, 0, 0);
    CHECK(queryFinds() && queries == 2 && queryLengths[0] == sizeof(ULONG) && queryLengths[1] > WK_MODQUERY_SLACK);
    /* XP and later answer the same probe the same way (no query goes without a buffer). */
    queryCase(1, 0, 0, 0, 0);
    CHECK(queryFinds() && queries == 2 && queryLengths[0] == sizeof(ULONG));
    /* Modules loaded between the size and the list fit in the slack. */
    queryCase(0, 0, 0, 10, 1);
    CHECK(10 * entry < WK_MODQUERY_SLACK && queryFinds() && queries == 2);
    /* More than the slack: read again at the size the system gives. */
    queryCase(0, 0, 0, 20, 2);
    CHECK(20 * entry > WK_MODQUERY_SLACK && queryFinds() && queries == 4);
    /* A list that keeps outgrowing the buffer is given up after a bounded number of reads. */
    queryCase(0, 0, 0, 100, 1000);
    CHECK(!queryFinds() && queries == 1 + WK_MODQUERY_TRIES);
    /* A system that gives no size at all: a first guess, then twice the last buffer. */
    queryCase(0, 1, 0, 0, 0);
    CHECK(queryFinds() && queries == 2 && queryLengths[1] == WK_MODQUERY_FIRST + WK_MODQUERY_SLACK);
    queryCase(0, 1, 100, 0, 0);
    CHECK(100 * entry > WK_MODQUERY_FIRST + WK_MODQUERY_SLACK && queryFinds() && queries == 3 &&
        queryLengths[2] == 2 * (WK_MODQUERY_FIRST + WK_MODQUERY_SLACK) + WK_MODQUERY_SLACK);
    /* No list is read into more than the bound: 4000 modules (over 1 MB) are not read. */
    queryCase(1, 0, 4000, 0, 0);
    CHECK(4000 * entry > WK_MODQUERY_LIMIT && !queryFinds() && queries == 1);
    /* A list just under the bound is read, the slack cut to what the bound leaves. */
    queryCase(0, 0, (WK_MODQUERY_LIMIT - FIELD_OFFSET(LOAD_MODULES, Modules)) / entry - QUERY_BASE, 0, 0);
    CHECK(queryFinds() && queries == 2 && queryLengths[1] == WK_MODQUERY_LIMIT);
    /* Doubling is cut to the bound: one read at 1 MB, which a list that still does not fit ends. */
    queryCase(0, 2, 2000, 600, 1);
    CHECK(queryFinds() && queries == 3 && queryLengths[2] == WK_MODQUERY_LIMIT);
    queryCase(0, 2, 2000, 2000, 1);
    CHECK((4000 + QUERY_BASE) * entry > WK_MODQUERY_LIMIT && !queryFinds() && queries == 3 &&
        queryLengths[2] == WK_MODQUERY_LIMIT);
    /* A success whose length the list cannot have is not read: none, shorter than the header, past the buffer. */
    queryCase(0, 0, 0, 0, 0);
    queryBadLength = 1;
    CHECK(!queryFinds() && queries == 2);
    queryCase(0, 0, 0, 0, 0);
    queryBadLength = 2;
    CHECK(!queryFinds() && queries == 2);
    queryCase(0, 0, 0, 0, 0);
    queryBadLength = 3;
    CHECK(!queryFinds() && queries == 2);
    /* A refused class, and no pool: nothing is found and nothing is left allocated. */
    queryCase(0, 0, 0, 0, 0);
    queryRefusal = (NTSTATUS)0xC0000002;   /* STATUS_NOT_IMPLEMENTED */
    CHECK(!queryFinds() && queries == 1);
    queryCase(0, 0, 0, 0, 0);
    pagedFails = 1;
    CHECK(!queryFinds() && queries == 1);
    queryCase(0, 0, 0, 0, 0);
}

int main(void)
{
    moduleQueries();
    good(LAYER_REGISTER_NAME);
    good(BINDER_NDIS_NAME);
#if defined(WKN6_NDIS50) && defined(WKN6_XP_TABLE)
    wmiImport();
#endif
    startFails();
    refused();
    missingImports();
    wdfImports();
    usbdImports();
    cngImports();
    consoleLength = 0;
    wdfLookup();
    failedEntry();
    retained(0);
    retained(1);
#ifdef WKN6_XP_TABLE
    tablePending();
    tableFailedEntry();
    tableFailedEntryDeferred();
#ifndef WKN6_NDIS50
    /* A module that is neither the kernel nor the HAL is never asked of the table (no system call). */
    CHECK(resolveKernel(NULL, "usbd.sys", "WdmTest", 0) == NULL);
    CHECK(resolveKernel(NULL, "ntoskrnl.exe", "WdmTest", 0) == &kernelFunction);
    CHECK(resolveKernel(NULL, "HAL.DLL", "KernelTest", 0) == &kernelFunction);
    CHECK(resolveKernel(NULL, "ntoskrnl.exe", "Missing", 0) == NULL);
    CHECK(resolveKernel(NULL, "wdfldr.sys", "WdmTest", 0) == NULL);
    /* The image's run-time lookup is the table's: it never reaches the system's. */
    tableReady = 0;
    CHECK(resolveKernel(NULL, "ntoskrnl.exe", "MmGetSystemRoutineAddress", 0) == (PVOID)WkN6TableGetRoutine && tableReady == 1);
    tableReadyFails = 1;   /* a backend that cannot be set up hands out no lookup routine: the import stays unresolved */
    CHECK(resolveKernel(NULL, "ntoskrnl.exe", "MmGetSystemRoutineAddress", 0) == NULL);
    tableReadyFails = 0;
    {
        /* The bind hands the table the running kernel (the PAE one by its own name) and HAL, whose export tables
         * it reads for a name the guard does not let it ask the system. */
        NATIVE_NDIS modules = { 0 };
        reset(LAYER_REGISTER_NAME, 0);
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "WdmTest", 0) == &kernelFunction && queries == 2);
        CHECK(WkN6NativeKernelName("NtTest") == kernelImage + 0x1400);
        CHECK(WkN6NativeKernelName("KernelTest") == halImage + 0x1400);
        CHECK(WkN6NativeKernelName("Nope") == NULL && WkN6NativeKernelName(NULL) == NULL);
    }
#endif
#endif
#if defined(WKN6_NDIS50) || defined(WKN6_XP_TABLE)
    {
        /* A kernel and HAL loaded under other file names are still found, by the routines imported from them. */
        NATIVE_NDIS modules = { 0 };
        reset(LAYER_REGISTER_NAME, 0);
        altNames = 1;
        findNdis(&modules);
        CHECK(!modules.KernelBase && !modules.HalBase);       /* by name alone they are not */
        memset(&modules, 0, sizeof(modules));
        makeExports(kernelImage, "IoCreateDevice");
        makeExports(halImage, "KfRaiseIrql");
        kernelProbe = kernelImage + 0x1400;
        halProbe = halImage + 0x1400;
        findNdis(&modules);
        CHECK(modules.KernelBase == kernelImage && modules.HalBase == halImage);
        /* A probe in another module, even one exporting the name at a different address, is not a match. */
        makeExports(nativeImage, "IoCreateDevice");
        makeExports(wdfImage, "KfRaiseIrql");
        kernelProbe = nativeImage + 0x1410;
        halProbe = wdfImage + 0x1410;
        memset(&modules, 0, sizeof(modules));
        altNames = 0;
        findNdis(&modules);
        CHECK(modules.KernelBase == kernelImage && modules.HalBase == halImage);
        kernelProbe = halProbe = NULL;
        altNames = 0;
    }
#endif
#if defined(WKN6_NDIS50) && defined(WKN6_XP_TABLE)
    {
        NATIVE_NDIS modules = { 0 };
        reset(LAYER_REGISTER_NAME, 0);
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "MmGetSystemRoutineAddress", 0) == (PVOID)WkN6TableGetRoutine);
    }
#endif
#ifdef WKN6_NDIS50
    {
        NATIVE_NDIS modules = { 0 };
        reset(LAYER_REGISTER_NAME, 0);
        CHECK(resolveKernel(&modules, "NDIS.SYS", "NtTest", 0) == NULL && !queries);
        CHECK(resolveKernel(&modules, "NTOSKRNL.EXE", "NtTest", 0) == kernelImage + 0x1400);
        CHECK(resolveKernel(&modules, "hal.dll", "NtTest", 0) == NULL);
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "KernelTest", 0) == NULL);
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "WdmTest", 0) == &kernelFunction);
#ifdef WKN6_XP_TABLE
        /* The table's hook takes no module (wkn6xp2.h): a name the table holds is answered for the HAL too. */
        CHECK(resolveKernel(&modules, "hal.dll", "WdmTest", 0) == &kernelFunction);
        /* The table's work-item family comes ahead of the kernel's own export of the name. */
        overrideName = "NtTest";
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "NtTest", 0) == &layerFunction);
        overrideName = NULL;
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", "NtTest", 0) == kernelImage + 0x1400);
        CHECK(WkN6NativeKernelName("NtTest") == kernelImage + 0x1400);
        CHECK(WkN6NativeKernelName("KernelTest") == halImage + 0x1400);
        CHECK(WkN6NativeKernelName("Nope") == NULL && WkN6NativeKernelName(NULL) == NULL);
#else
        CHECK(resolveKernel(&modules, "hal.dll", "WdmTest", 0) == NULL);
#endif
        CHECK(resolveKernel(&modules, "ntoskrnl.exe", NULL, 1) == NULL);
        CHECK(resolveNdis(&modules, "ndis.sys", BINDER_NDIS_NAME, 0) == nativeImage + 0x1400);
        CHECK(queries == 2 && !allocations);
    }
#ifdef WKN6_XP_TABLE
    printf("wkn6load50_table_test: %u checks, 0 failures\n", checks);
#else
    printf("wkn6load50_test: %u checks, 0 failures\n", checks);
#endif
#elif defined(WKN6_XP_TABLE)
    printf("wkn6load_table_test: %u checks, 0 failures\n", checks);
#else
    printf("wkn6load_test: %u checks, 0 failures\n", checks);
#endif
    return 0;
}
