/* Host test of the Windows 95 stage-2 USBD.SYS fallback (record 0073).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"
#include "vxd_modlib.h"
#include <usb.h>
#include <usbdlib.h>

static unsigned checks, failures, blocks, allocations, failAllocation;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } \
} while (0)

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID block;
    if (++allocations == failAllocation) return NULL;
    block = calloc(1, bytes);
    if (block) ++blocks;
    return block;
}

VOID WkPoolFree(PVOID block)
{
    CHECK(block != NULL && blocks > 0);
    --blocks;
    free(block);
}

/* The kernel's opt-in names are outside the USBD.SYS namespace. */
const WK_EXPORT WkMemoryApproximateExports[] = { { NULL, NULL } };
PVOID WkApproximateLookup(BOOLEAN optedIn, const char *name)
{
    if (optedIn) {
        CHECK(!optedIn);
        printf("unexpected opt-in lookup for %s\n", name);
    }
    return NULL;
}

/* Keep the real image mapper and library search, with the platform calls
 * stood in for. Including the mapper lets each case start a new session. */
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBUL)
#define STATUS_INVALID_IMAGE_FORMAT ((NTSTATUS)0xC000007BUL)
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xC000007AUL)
#define _NTDDK_
#define WK_PE_HOST_TEST
#define WK_LOADER_HOST_TEST

static VOID RtlInitUnicodeString(PUNICODE_STRING string, const wchar_t *text)
{
    (void)string;
    (void)text;
    CHECK(0);                         /* the test library has no DllInitialize */
}

#include "../kernel/vxd_loader.c"

#define IMAGE_BYTES 4096
#define DIRECTORY 0x200
#define THUNKS 0x300
#define IAT 0x310
#define MODULE_NAME 0x320
#define IMPORT_NAME 0x340
#define EXPORT_CODE 0x800

static const char versionName[] = "USBD_GetUSBDIVersion";
static UCHAR libraryFile[IMAGE_BYTES];
static PUCHAR mappings[2];
static ULONG openResults[WK_LIB_FOLDERS];
static unsigned probes, reports;

PVOID WK_CDECL WkGetSystemPages(ULONG pages, PULONG handle)
{
    unsigned i;
    CHECK(pages == 1);
    for (i = 0; i < sizeof(mappings) / sizeof(mappings[0]); ++i) {
        if (!mappings[i]) {
            mappings[i] = WkPoolAllocate(pages * 4096);
            *handle = i + 1;
            return mappings[i];
        }
    }
    return NULL;
}

void WK_CDECL WkReturnSystemPages(ULONG handle)
{
    WkPoolFree(mappings[handle - 1]);
    mappings[handle - 1] = NULL;
}

BOOLEAN WkSehCover(ULONG start, ULONG bytes, ULONG handle, const char *name)
{
    (void)start; (void)bytes; (void)handle; (void)name;
    return TRUE;
}

BOOLEAN WkSehUncover(ULONG handle) { (void)handle; return TRUE; }
int WkSehScan(const unsigned char *file, unsigned long size, unsigned long *where)
{
    (void)file; (void)size; (void)where;
    return WK_SEH_NONE;
}
int WkSehNarrowed(void) { return 0; }
int WkSehIsCovered(unsigned long pages) { (void)pages; return 0; }

ULONG WkPlatKind(VOID) { return WK_PLATFORM_95; }
ULONG WkPlat31VmmVersion(VOID) { return 0x0400; }
VOID WkPlat95BootNdisLevels(PULONG cap, PULONG ignore) { *cap = *ignore = 0; }
BOOLEAN WkSchedInThread(VOID) { return TRUE; }
PCSTR WkPlatWindowsDirectory(VOID) { return "C:\\WINDOWS"; }
VOID WkPlatDebug(PCSTR message) { (void)message; }
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *key)
{
    (void)parent; (void)subkey; (void)key;
    return WK_ERROR_FILE_NOT_FOUND;
}
LONG WkPlatRegCloseKey(WK_HKEY key) { (void)key; return WK_ERROR_SUCCESS; }
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    (void)key; (void)name; (void)type; (void)data; (void)bytes;
    return WK_ERROR_FILE_NOT_FOUND;
}

ULONG WkImageFileOpenStatus(PCSTR path, PULONG error)
{
    static const char *const paths[] = {
        "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\USBD.SYS",
        "C:\\WINDOWS\\SYSTEM\\USBD.SYS",
        "C:\\WINDOWS\\WINWDM\\USBD.SYS"
    };
    CHECK(error != NULL && probes < WK_LIB_FOLDERS);
    if (!error || probes >= WK_LIB_FOLDERS) return 0;
    CHECK(!strcmp(path, paths[probes]));
    *error = openResults[probes++];
    return *error == WK_ERROR_SUCCESS ? 1 : 0;
}

ULONG WkImageFileSize(ULONG handle) { CHECK(handle == 1); return sizeof(libraryFile); }
ULONG WkImageFileRead(ULONG handle, ULONG offset, PVOID buffer, ULONG bytes)
{
    CHECK(handle == 1 && offset == 0 && bytes == sizeof(libraryFile));
    memcpy(buffer, libraryFile + offset, bytes);
    return bytes;
}
VOID WkImageFileClose(ULONG handle) { CHECK(handle == 1); }

PVOID WkLoaderLookup(const char *module, const char *name)
{
    (void)module; (void)name;
    return NULL;
}

static IMAGE_NT_HEADERS *imageHeader(PUCHAR image)
{
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)image;
    IMAGE_NT_HEADERS *nt;
    memset(image, 0, IMAGE_BYTES);
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = 0x80;
    nt = (IMAGE_NT_HEADERS *)(image + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    nt->OptionalHeader.SizeOfImage = IMAGE_BYTES;
    nt->OptionalHeader.SizeOfHeaders = IMAGE_BYTES;
    nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
    return nt;
}

static void makeImporter(PUCHAR image)
{
    IMAGE_NT_HEADERS *nt = imageHeader(image);
    PIMAGE_IMPORT_DESCRIPTOR import = (PIMAGE_IMPORT_DESCRIPTOR)(image + DIRECTORY);
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = DIRECTORY;
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = 2 * sizeof(*import);
    import->OriginalFirstThunk = THUNKS;
    import->FirstThunk = IAT;
    import->Name = MODULE_NAME;
    *(PULONG)(image + THUNKS) = IMPORT_NAME;
    strcpy((char *)image + MODULE_NAME, "USBD.SYS");
    strcpy((char *)image + IMPORT_NAME + 2, versionName);
}

static void makeLibrary(const char *exportName)
{
    IMAGE_NT_HEADERS *nt = imageHeader(libraryFile);
    IMAGE_EXPORT_DIRECTORY *exports = (IMAGE_EXPORT_DIRECTORY *)(libraryFile + DIRECTORY);
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = DIRECTORY;
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = 0x200;
    exports->Base = 1;
    exports->NumberOfFunctions = exports->NumberOfNames = 1;
    exports->AddressOfFunctions = 0x300;
    exports->AddressOfNames = 0x304;
    exports->AddressOfNameOrdinals = 0x308;
    *(PULONG)(libraryFile + exports->AddressOfFunctions) = EXPORT_CODE;
    *(PULONG)(libraryFile + exports->AddressOfNames) = IMPORT_NAME;
    strcpy((char *)libraryFile + IMPORT_NAME, exportName);
}

static void noteImport(PVOID context, const char *module, const char *name)
{
    (void)context;
    CHECK(!strcmp(module, "USBD.SYS") && !strcmp(name, versionName));
    ++reports;
}

static void testLink(ULONG second, const char *exportName, unsigned expectedProbes,
    int expectedState, PVOID expectedAddress)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image = NULL;
    ULONG handle = 0, size, imports, missing;
    ULONG expectedMissing = expectedAddress == (PVOID)notImplemented;
    PVOID entry;

    probes = reports = 0;
    openResults[0] = WK_ERROR_PATH_NOT_FOUND;
    openResults[1] = second;
    openResults[2] = second == WK_ERROR_FILE_NOT_FOUND ? WK_ERROR_FILE_NOT_FOUND : WK_ERROR_SUCCESS;
    makeImporter(file);
    makeLibrary(exportName);
    CHECK(WkLoaderMap(file, sizeof(file), &image, &handle, &size, &entry, &imports, &missing,
                      noteImport, NULL) == STATUS_SUCCESS);
    CHECK(probes == expectedProbes && reports == expectedMissing);
    CHECK(libraries && libraries->State == expectedState);
    if (libraries && libraries->State == WK_LIB_READY && !expectedAddress)
        expectedAddress = libraries->Base + EXPORT_CODE;
    CHECK(image && imports == 1 && missing == expectedMissing);
    CHECK(image && expectedAddress && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)expectedAddress);
    WkLoaderUnmap(handle);
    if (libraries) {
        WkLoaderUnmap(libraries->Pages);
        WkPoolFree(libraries);
        libraries = NULL;
    }
    CHECK(blocks == 0);
}

static const WK_LIBRARY absent = { .Name = "USBD.SYS", .State = WK_LIB_ABSENT };

static PVOID lookup(const char *name)
{
    return WkLoaderLookupUsbd(0x0400, &absent, name);
}

static void testImports(void)
{
    testLink(WK_ERROR_FILE_NOT_FOUND, versionName, 3, WK_LIB_ABSENT, lookup(versionName));
    testLink(WK_ERROR_SUCCESS, versionName, 2, WK_LIB_READY, NULL);
    testLink(WK_ERROR_SUCCESS, "OtherExport", 2, WK_LIB_READY, (PVOID)notImplemented);
    testLink(0x20, versionName, 2, WK_LIB_REFUSED, (PVOID)notImplemented);   /* sharing violation */
}

static void testNames(void)
{
    static const char *const names[][2] = {
        { "USBD_CreateConfigurationRequestEx", "_USBD_CreateConfigurationRequestEx@8" },
        { "USBD_CreateConfigurationRequest", "_USBD_CreateConfigurationRequest@8" },
        { "USBD_ParseConfigurationDescriptorEx", "_USBD_ParseConfigurationDescriptorEx@28" },
        { "USBD_ParseConfigurationDescriptor", "_USBD_ParseConfigurationDescriptor@12" },
        { "USBD_ParseDescriptors", "_USBD_ParseDescriptors@16" },
        { "USBD_GetUSBDIVersion", "_USBD_GetUSBDIVersion@4" },
        { "USBD_GetInterfaceLength", "_USBD_GetInterfaceLength@8" },
        { "USBD_CalculateUsbBandwidth", "_USBD_CalculateUsbBandwidth@12" }
    };
    const char *version = "USBD_GetUSBDIVersion";
    WK_LIBRARY search = absent;
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        PVOID plain = lookup(names[i][0]);
        CHECK(plain != NULL);
        CHECK(lookup(names[i][1]) == plain);
    }
    CHECK(lookup("USBD_GetPdoRegistryParameter") == NULL);
    CHECK(lookup("USBD_Debug_LogEntry") == NULL);
    CHECK(lookup("USBD_RegisterHostController") == NULL);
    CHECK(lookup("_USBD_ParseConfigurationDescriptorEx@24") == NULL);
    CHECK(lookup("ExAllocatePool") == NULL);
    CHECK(WkLoaderLookupUsbd(0x030a, &absent, version) == NULL);
    CHECK(WkLoaderLookupUsbd(0x040a, &absent, version) == NULL);
    CHECK(WkLoaderLookupUsbd(0x0400, NULL, version) == NULL);
    search.State = WK_LIB_LOADING;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_REFUSED;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_READY;
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
    search.State = WK_LIB_ABSENT;
    strcpy(search.Name, "other.sys");
    CHECK(WkLoaderLookupUsbd(0x0400, &search, version) == NULL);
}

static void testConfiguration(void)
{
    typedef PURB (NTAPI *CREATE_EX)(PUSB_CONFIGURATION_DESCRIPTOR, PUSBD_INTERFACE_LIST_ENTRY);
    typedef PURB (NTAPI *CREATE)(PUSB_CONFIGURATION_DESCRIPTOR, PUSHORT);
    typedef PUSB_INTERFACE_DESCRIPTOR (NTAPI *PARSE_EX)(PUSB_CONFIGURATION_DESCRIPTOR, PVOID,
                                                       LONG, LONG, LONG, LONG, LONG);
    typedef ULONG (NTAPI *INTERFACE_LENGTH)(PUSB_INTERFACE_DESCRIPTOR, PUCHAR);
    CREATE_EX createEx = (CREATE_EX)lookup("_USBD_CreateConfigurationRequestEx@8");
    CREATE create = (CREATE)lookup("USBD_CreateConfigurationRequest");
    PARSE_EX parseEx = (PARSE_EX)lookup("_USBD_ParseConfigurationDescriptorEx@28");
    INTERFACE_LENGTH interfaceLength = (INTERFACE_LENGTH)lookup("USBD_GetInterfaceLength");
    struct {
        USB_CONFIGURATION_DESCRIPTOR Config;
        USB_INTERFACE_DESCRIPTOR Default;
        USB_INTERFACE_DESCRIPTOR Alternate;
    } descriptors = {
        { sizeof(USB_CONFIGURATION_DESCRIPTOR), USB_CONFIGURATION_DESCRIPTOR_TYPE,
          sizeof(descriptors), 1, 1, 0, 0x80, 50 },
        { sizeof(USB_INTERFACE_DESCRIPTOR), USB_INTERFACE_DESCRIPTOR_TYPE, 0, 0, 1, 8, 6, 0x50, 0 },
        { sizeof(USB_INTERFACE_DESCRIPTOR), USB_INTERFACE_DESCRIPTOR_TYPE, 0, 1, 2, 8, 6, 0x50, 0 }
    };
    USBD_INTERFACE_LIST_ENTRY list[] = { { &descriptors.Alternate, NULL }, { NULL, NULL } };
    PURB urb;
    USHORT size;

    if (!createEx || !create || !parseEx || !interfaceLength) return;
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, 8, 6, 0x50) == &descriptors.Alternate);
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, 9, -1, -1) == NULL);
    CHECK(interfaceLength(&descriptors.Default, (PUCHAR)&descriptors + sizeof(descriptors)) ==
          sizeof(descriptors.Default));
    descriptors.Default.bLength = 0;
    CHECK(parseEx(&descriptors.Config, &descriptors.Config, 0, 1, -1, -1, -1) == NULL);
    descriptors.Default.bLength = sizeof(descriptors.Default);

    urb = createEx(&descriptors.Config, list);
    CHECK(urb != NULL);
    if (urb) {
        CHECK(urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION);
        CHECK(urb->UrbSelectConfiguration.ConfigurationDescriptor == &descriptors.Config);
        CHECK(list[0].Interface == &urb->UrbSelectConfiguration.Interface);
        CHECK(list[0].Interface->AlternateSetting == 1);
        CHECK(list[0].Interface->NumberOfPipes == 2);
        CHECK(list[0].Interface->Pipes[1].MaximumTransferSize == 4096);
        CHECK(list[0].Interface->Pipes[1].PipeFlags == 0);
        CHECK(blocks == 1);
        WkPoolFree(urb);
    }
    urb = create(&descriptors.Config, &size);
    CHECK(urb != NULL);
    if (urb) {
        CHECK(size == urb->UrbHeader.Length);
        CHECK(urb->UrbSelectConfiguration.Interface.AlternateSetting == 0);
        CHECK(blocks == 1);
        WkPoolFree(urb);
    }
    failAllocation = allocations + 2;
    CHECK(create(&descriptors.Config, &size) == NULL && size == 0);
    CHECK(blocks == 0);
}

static void testAnswers(void)
{
    typedef VOID (NTAPI *VERSION)(PUSBD_VERSION_INFORMATION);
    typedef ULONG (NTAPI *BANDWIDTH)(ULONG, UCHAR, BOOLEAN);
    VERSION version = (VERSION)lookup("USBD_GetUSBDIVersion");
    BANDWIDTH bandwidth = (BANDWIDTH)lookup("USBD_CalculateUsbBandwidth");
    USBD_VERSION_INFORMATION info = { 0, 0 };

    if (version) version(&info);
    CHECK(info.USBDI_Version == 0x101);
    CHECK(info.Supported_USB_Version == 0x100);
    if (bandwidth) {
        CHECK(bandwidth(1023, UsbdPipeTypeIsochronous, FALSE) == 9632);
        CHECK(bandwidth(8, UsbdPipeTypeInterrupt, TRUE) == 1568);
        CHECK(bandwidth(64, UsbdPipeTypeBulk, FALSE) == 0);
    }
}

int main(void)
{
    testImports();
    testNames();
    testConfiguration();
    testAnswers();
    printf("%s: %u Windows 95 USBD fallback checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
