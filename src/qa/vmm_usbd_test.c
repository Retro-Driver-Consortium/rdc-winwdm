/* Host test of the Windows 95 stage-2 USBD.SYS fallback (record 0073), and
 * of Windows 7's four in it (kernel/usbd_w7.c, record 0089, section 3b),
 * held to the cases of Windows 7's own file (qa/usbd_w7_vectors.h).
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
#include "usbd_w7_vectors.h"

static unsigned checks, failures, blocks, allocations, failAllocation;
static int poolFill;   /* the shared cases' pool fills its blocks with 0xA5 */

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #condition); } \
} while (0)

PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID block;
    if (++allocations == failAllocation) return NULL;
    block = calloc(1, bytes ? bytes : 1);
    if (block) ++blocks;
    if (block && poolFill) memset(block, 0xA5, bytes);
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

static int ndis6Present;
static unsigned ndis6Lookups;
static PVOID ndisLookup(const char *name)
{
    return strcmp(name, "NdisGetVersion") ? NULL : (PVOID)(ULONG_PTR)0x13570000;
}
static PVOID ndis6Lookup(const char *name)
{
    ++ndis6Lookups;
    if (!ndis6Present) return NULL;
    return (PVOID)(ULONG_PTR)(strcmp(name, "NdisGetVersion") ? 0x24680004 : 0x24680000);
}

#include "../kernel/vxd_loader.c"

static BOOLEAN refuseImageSections;
static ULONG imageSectionHandles;

BOOLEAN WkImageSectionsAdd(PUCHAR base, ULONG bytes, ULONG pages,
    const IMAGE_SECTION_HEADER *sections, ULONG count)
{
    (void)base; (void)bytes; (void)sections; (void)count;
    if (refuseImageSections) return FALSE;
    CHECK(!(imageSectionHandles & (1UL << pages)));
    imageSectionHandles |= 1UL << pages;
    return TRUE;
}

BOOLEAN WkImageSectionsRetire(ULONG pages)
{
    ULONG bit = 1UL << pages;
    if (!(imageSectionHandles & bit)) return FALSE;
    imageSectionHandles &= ~bit;
    WkLoaderReleaseImagePages(pages);
    return TRUE;
}
_Static_assert(WK_MODULE_HEADER == 0x04, "module header");
_Static_assert(sizeof(WK_MODULE_INFORMATION) == 0x11c, "module entry");
_Static_assert(offsetof(WK_MODULE_INFORMATION, Section) == 0x00, "section");
_Static_assert(offsetof(WK_MODULE_INFORMATION, MappedBase) == 0x04, "mapped base");
_Static_assert(offsetof(WK_MODULE_INFORMATION, ImageBase) == 0x08, "image base");
_Static_assert(offsetof(WK_MODULE_INFORMATION, ImageSize) == 0x0c, "image size");
_Static_assert(offsetof(WK_MODULE_INFORMATION, Flags) == 0x10, "flags");
_Static_assert(offsetof(WK_MODULE_INFORMATION, LoadOrderIndex) == 0x14, "load order");
_Static_assert(offsetof(WK_MODULE_INFORMATION, InitOrderIndex) == 0x16, "init order");
_Static_assert(offsetof(WK_MODULE_INFORMATION, LoadCount) == 0x18, "load count");
_Static_assert(offsetof(WK_MODULE_INFORMATION, OffsetToFileName) == 0x1a, "file offset");
_Static_assert(offsetof(WK_MODULE_INFORMATION, FullPathName) == 0x1c, "path");

#define IMAGE_BYTES 4096
#define DIRECTORY 0x200
#define THUNKS 0x300
#define IAT 0x310
#define MODULE_NAME 0x320
#define IMPORT_NAME 0x340
#define EXPORT_CODE 0x800

static int interruptsMasked;
KIRQL WK_CDECL WkMaskInterrupts(void) { CHECK(!interruptsMasked); interruptsMasked = 1; return 0; }
void WK_CDECL WkRestoreInterrupts(KIRQL old) { CHECK(interruptsMasked && old == 0); interruptsMasked = 0; }

static const char versionName[] = "USBD_GetUSBDIVersion";
static const char wdmVersionName[] = "IoIsWdmVersionAvailable";

#define HOST_WDM_VERSION 0x24681000UL
#define LOWER_WDM_VERSION 0x24681004UL

PVOID WkIoWdmVersionRoutine(ULONG level)
{
    CHECK(level == 0x100);
    return (PVOID)(ULONG_PTR)LOWER_WDM_VERSION;
}
static UCHAR libraryFile[IMAGE_BYTES];
static PUCHAR mappings[3];
static ULONG openResults[WK_LIB_FOLDERS];
static unsigned probes, reports;
static ULONG expectedPages = 1;
static unsigned pageRequests;

PVOID WK_CDECL WkGetSystemPages(ULONG pages, PULONG handle)
{
    unsigned i;
    ++pageRequests;
    CHECK(pages == expectedPages);
    for (i = 0; i < sizeof(mappings) / sizeof(mappings[0]); ++i) {
        if (!mappings[i]) {
            mappings[i] = WkPoolAllocate(pages * 4096);
            *handle = mappings[i] ? i + 1 : 0;
            return mappings[i];
        }
    }
    return NULL;
}

void WK_CDECL WkReturnSystemPages(ULONG handle)
{
    CHECK(!(imageSectionHandles & (1UL << handle)));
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
static ULONG vmmVersion = 0x0400;
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
BOOLEAN WkPlat31IsWindows95(VOID)
{
    return vmmVersion >= 0x0400 && vmmVersion < 0x040A;
}
VOID WkPlat95BootNdisLevels(PULONG cap, PULONG ignore) { *cap = *ignore = 0; }
BOOLEAN WkPlat95BootNdis6Disabled(VOID) { return FALSE; }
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

/* The CNG cases (design record 0116): each file's open result by path, by
 * any case, a file not listed absent; the opens counted, and those made
 * without asking for the status. */
static int cngWorld;
static const char *cngPaths[2];
static ULONG cngResults[2];
static unsigned cngOpens, cngUnchecked;

ULONG WkImageFileOpenStatus(PCSTR path, PULONG error)
{
    static const char *const paths[] = {
        "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\USBD.SYS",
        "C:\\WINDOWS\\SYSTEM\\USBD.SYS",
        "C:\\WINDOWS\\WINWDM\\USBD.SYS"
    };
    if (cngWorld) {
        ULONG result = WK_ERROR_FILE_NOT_FOUND;
        unsigned i;
        ++cngOpens;
        if (!error) ++cngUnchecked;
        for (i = 0; i < 2; ++i) if (cngPaths[i] && WkLibSameName(path, cngPaths[i])) result = cngResults[i];
        if (error) *error = result;
        return result == WK_ERROR_SUCCESS ? 1 : 0;
    }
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

volatile KIRQL WkIrql;
static POOL_TYPE heapType;
static ULONG heapTag;
static SIZE_T heapBytes;
static unsigned heapGets, heapReturns, opens, queries, closes, badArgs;
static ULONG queryLength;
static const USBDV_REG *regNow;
static WCHAR valueName[] = { 'R', 'd', 'c', 'u', 'P', 'r', 'o', 'b', 'e', 0 };
static const char pdoToken, keyToken;
static const char *missingExport;
#define TEST_PDO ((PDEVICE_OBJECT)&pdoToken)
#define TEST_KEY ((HANDLE)&keyToken)

static PVOID NTAPI allocateTagged(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    heapType = type;
    heapBytes = bytes;
    heapTag = tag;
    ++heapGets;
    return WkPoolAllocate(bytes);
}

static VOID NTAPI freePool(PVOID block)
{
    ++heapReturns;
    if (block) WkPoolFree(block);
}

/* Windows 7's open: the driver key, STANDARD_RIGHTS_ALL. */
static NTSTATUS NTAPI openKey(PDEVICE_OBJECT device, ULONG type, ACCESS_MASK access, PHANDLE key)
{
    if (device != TEST_PDO || type != 2 || access != 0x001F0000UL) ++badArgs;
    ++opens;
    if (regNow->Pdo == 2) return (NTSTATUS)0xC0000034L;
    *key = TEST_KEY;
    return STATUS_SUCCESS;
}

static VOID NTAPI initString(PUNICODE_STRING string, PCWSTR source)
{
    USHORT n = 0;
    while (source[n]) ++n;
    string->Buffer = (PWSTR)source;
    string->Length = (USHORT)(n * sizeof(WCHAR));
    string->MaximumLength = (USHORT)(string->Length + sizeof(WCHAR));
}

static NTSTATUS NTAPI queryValue(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
                                PVOID buffer, ULONG length, PULONG needed)
{
    unsigned long got = 0;
    NTSTATUS status;
    if (key != TEST_KEY || kind != KeyValueFullInformation || name->Buffer != valueName || name->Length != 18)
        ++badArgs;
    ++queries;
    queryLength = length;
    status = (NTSTATUS)usbdv_query(regNow, buffer, length, &got);
    *needed = (ULONG)got;
    return status;
}

static NTSTATUS NTAPI closeKey(HANDLE key)
{
    if (key != TEST_KEY) ++badArgs;
    ++closes;
    return STATUS_SUCCESS;
}

PVOID WkLoaderLookup(const char *module, const char *name)
{
    static const WK_EXPORT exports[] = {
        { "ExAllocatePoolWithTag", (PVOID)allocateTagged },
        { "ExFreePool", (PVOID)freePool },
        { "IoOpenDeviceRegistryKey", (PVOID)openKey },
        { "ZwQueryValueKey", (PVOID)queryValue },
        { "ZwClose", (PVOID)closeKey },
        { "RtlInitUnicodeString", (PVOID)initString },
        { wdmVersionName, (PVOID)(ULONG_PTR)HOST_WDM_VERSION },
        { NULL, NULL }
    };
    static const WK_EXPORT *const tables[] = { exports, NULL };
    if (!strcmp(module, "ndis.sys") || !strcmp(module, "NDIS.SYS")) return ndisLookup(name);
    if (strcmp(module, "ntoskrnl.exe")) return NULL;
    if (missingExport && !strcmp(name, missingExport)) return NULL;
    return WkLoaderLookupTables(tables, FALSE, name);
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

static void testModuleList(ULONG handle, PUCHAR image, ULONG size, int haveLibrary)
{
    struct { unsigned int count; WK_MODULE_INFORMATION entries[2]; } result;
    WK_MODULE_INFORMATION *driver, *library = &result.entries[0];
    ULONG needed = 0, count = haveLibrary ? 2 : 1;
    NTSTATUS mismatch = (NTSTATUS)0xc0000004UL;
    CHECK(WkLoaderQueryModules(NULL, 0, &needed) == mismatch);
    CHECK(needed == WK_MODULE_HEADER + count * sizeof(*driver));
    memset(&result, 0xa5, sizeof(result));
    CHECK(WkLoaderQueryModules(&result, needed - 1, NULL) == mismatch && result.count == count);
    if (haveLibrary) {
        CHECK(library->ImageBase == (ULONG)(ULONG_PTR)libraries->Base);
        CHECK(!strcmp((const char *)library->FullPathName, "C:\\WINDOWS\\SYSTEM\\USBD.SYS"));
        CHECK(!strcmp((const char *)library->FullPathName + library->OffsetToFileName, "USBD.SYS"));
    }
    CHECK(result.entries[count - 1].ImageBase == 0xa5a5a5a5UL);
    CHECK(WkLoaderQueryModules(&result, sizeof(result), NULL) == STATUS_SUCCESS && result.count == count);
    driver = &result.entries[count - 1];
    CHECK(driver->ImageBase == (ULONG)(ULONG_PTR)image && driver->ImageSize == size);
    CHECK(driver->LoadCount == 1 && driver->LoadOrderIndex == count - 1 && driver->InitOrderIndex == count - 1);
    CHECK(driver->Flags == 0 && driver->Section == 0 && driver->MappedBase == 0);
    CHECK(!strcmp((const char *)driver->FullPathName, "C:\\WINDOWS\\SYSTEM\\driver.sys"));
    CHECK(!strcmp((const char *)driver->FullPathName + driver->OffsetToFileName, "driver.sys"));
    WkLoaderUnmap(handle);
    CHECK(WkLoaderQueryModules(&result, sizeof(result), NULL) == STATUS_SUCCESS && result.count == count - 1);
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
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry, &imports, &missing,
                      noteImport, NULL) == STATUS_SUCCESS);
    CHECK(probes == expectedProbes && reports == expectedMissing);
    CHECK(libraries && libraries->State == expectedState);
    if (libraries && libraries->State == WK_LIB_READY && !expectedAddress)
        expectedAddress = libraries->Base + EXPORT_CODE;
    CHECK(image && imports == 1 && missing == expectedMissing);
    CHECK(image && expectedAddress && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)expectedAddress);
    testModuleList(handle, image, size, expectedState == WK_LIB_READY);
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
    return WkLoaderLookupUsbd(&absent, name);
}

static void noteRequired(PVOID context, const char *module, const char *name)
{
    CHECK(!strcmp(module, "ntoskrnl.exe") && !strcmp(name, (const char *)context));
    ++reports;
}

static void testImportRejection(void)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image = NULL;
    ULONG handle, size, imports, missing;
    PVOID entry;
    PIMAGE_IMPORT_DESCRIPTOR second;

    probes = reports = 0;
    openResults[0] = WK_ERROR_SUCCESS;
    makeLibrary(versionName);
    makeImporter(file);
    refuseImageSections = TRUE;
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry, &imports, &missing,
                      noteRequired, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!probes && !reports && !libraries && !blocks && !handle);
    refuseImageSections = FALSE;

    second = (PIMAGE_IMPORT_DESCRIPTOR)(file + DIRECTORY) + 1;
    second->OriginalFirstThunk = 0x380;
    second->FirstThunk = 0x390;
    second->Name = 0x3a0;
    *(PULONG)(file + 0x380) = 0x3c0;
    strcpy((char *)file + 0x3a0, "ntoskrnl.exe");
    strcpy((char *)file + 0x3c2, "NlsMbOemCodePageTag");
    /* Two descriptors and the terminator: the directory's size bounds the
     * descriptor scan, which needs the terminator inside it. */
    memset(second + 1, 0, sizeof(*second));
    ((IMAGE_NT_HEADERS *)(file + ((PIMAGE_DOS_HEADER)file)->e_lfanew))->OptionalHeader
        .DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = 3 * sizeof(*second);
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry, &imports, &missing,
                      noteRequired, "NlsMbOemCodePageTag") == STATUS_PROCEDURE_NOT_FOUND);
    CHECK(!probes && reports == 1 && imports == 1 && missing == 1);
    CHECK(!libraries && !blocks && !handle && !imageSectionHandles);
}

/* The model has the approximate option off and supplies none of these names. */
static void testMissingFunctionImports(void)
{
    static const char *const names[] = { "RtlWalkFrameChain", "SeAccessCheck", "ZwCreateTimer" };
    UCHAR file[IMAGE_BYTES];
    PUCHAR image;
    ULONG handle, size, imports, missing;
    PVOID entry;
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        reports = 0;
        makeImporter(file);
        strcpy((char *)file + MODULE_NAME, "ntoskrnl.exe");
        strcpy((char *)file + IMPORT_NAME + 2, names[i]);
        CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry,
                          &imports, &missing, noteRequired, (PVOID)names[i]) == STATUS_SUCCESS);
        CHECK(handle && imports == 1 && missing == 1 && reports == 1);
        CHECK(image && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)notImplemented);
        if (handle) WkLoaderUnmap(handle);
        CHECK(!blocks && !imageSectionHandles);
    }
}

static void testModuleAllocationFailure(void)
{
    UCHAR file[IMAGE_BYTES];
    IMAGE_NT_HEADERS *nt;
    PUCHAR image;
    ULONG handle, size, imports, missing;
    PVOID entry;

    makeImporter(file);
    nt = (IMAGE_NT_HEADERS *)(file + 0x80);
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = 0;
    failAllocation = allocations + 2;  /* after the image pages and section registration */
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry,
                      &imports, &missing, noteRequired, "") == STATUS_INSUFFICIENT_RESOURCES);
    failAllocation = 0;
    CHECK(!image && !handle && !blocks && !imageSectionHandles);
}

static void testImports(void)
{
    testImportRejection();
    vmmVersion = 0x0403;
    testLink(WK_ERROR_FILE_NOT_FOUND, versionName, 3, WK_LIB_ABSENT, lookup(versionName));
    /* OSR2.1 (VMM 4.03): the module list returns the mapped driver and
     * its library, and drops the driver on unmap (testModuleList). */
    testLink(WK_ERROR_SUCCESS, versionName, 2, WK_LIB_READY, NULL);
    vmmVersion = 0x0400;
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
        { "USBD_CalculateUsbBandwidth", "_USBD_CalculateUsbBandwidth@12" },
        { "USBD_Debug_GetHeap", "_USBD_Debug_GetHeap@16" },
        { "USBD_Debug_RetHeap", "_USBD_Debug_RetHeap@12" },
        { "USBD_Debug_LogEntry", "_USBD_Debug_LogEntry@16" },
        { "USBD_GetPdoRegistryParameter", "_USBD_GetPdoRegistryParameter@20" },
        { "USBD_QueryBusTime", "_USBD_QueryBusTime@8" },
        { "USBD_GetRegistryKeyValue", "_USBD_GetRegistryKeyValue@20" },
        { "USBD_ValidateConfigurationDescriptor", "_USBD_ValidateConfigurationDescriptor@20" }
    };
    const char *version = "USBD_GetUSBDIVersion";
    WK_LIBRARY search = absent;
    unsigned i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        PVOID plain = lookup(names[i][0]);
        CHECK(plain != NULL);
        CHECK(lookup(names[i][1]) == plain);
    }
    CHECK(lookup("USBD_RegisterHcFilter") == NULL);
    CHECK(lookup("_USBD_RegisterHcFilter@8") == NULL);
    CHECK(lookup("USBD_RegisterHostController") == NULL);
    CHECK(lookup("_USBD_ParseConfigurationDescriptorEx@24") == NULL);
    CHECK(lookup("ExAllocatePool") == NULL);
    vmmVersion = 0x030a;
    CHECK(WkLoaderLookupUsbd(&absent, version) == NULL);
    vmmVersion = 0x040a;
    CHECK(WkLoaderLookupUsbd(&absent, version) == NULL);
    vmmVersion = 0x0400;
    CHECK(WkLoaderLookupUsbd(NULL, version) == NULL);
    search.State = WK_LIB_LOADING;
    CHECK(WkLoaderLookupUsbd(&search, version) == NULL);
    search.State = WK_LIB_REFUSED;
    CHECK(WkLoaderLookupUsbd(&search, version) == NULL);
    search.State = WK_LIB_READY;
    CHECK(WkLoaderLookupUsbd(&search, version) == NULL);
    search.State = WK_LIB_ABSENT;
    strcpy(search.Name, "other.sys");
    CHECK(WkLoaderLookupUsbd(&search, version) == NULL);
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
    USHORT size = 0x1234;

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
    CHECK(urb == NULL && size == 0x1234);
    if (urb) WkPoolFree(urb);
    CHECK(create(NULL, &size) == NULL && size == 0x1234);
    CHECK(create(&descriptors.Config, NULL) == NULL);
    failAllocation = allocations + 1;
    CHECK(createEx(&descriptors.Config, list) == NULL);
    CHECK(blocks == 0);
}

static void testAnswers(void)
{
    typedef VOID (NTAPI *VERSION)(PUSBD_VERSION_INFORMATION);
    typedef ULONG (NTAPI *BANDWIDTH)(ULONG, UCHAR, BOOLEAN);
    VERSION version = (VERSION)lookup("USBD_GetUSBDIVersion");
    BANDWIDTH bandwidth = (BANDWIDTH)lookup("USBD_CalculateUsbBandwidth");
    typedef VOID (NTAPI *LOG_ENTRY)(CHAR *, ULONG, ULONG, ULONG);
    LOG_ENTRY logEntry = (LOG_ENTRY)lookup("USBD_Debug_LogEntry");
    USBD_VERSION_INFORMATION info = { 0, 0 };

    if (logEntry) logEntry(NULL, 1, 2, 3);
    if (version) version(&info);
    CHECK(info.USBDI_Version == 0x101);
    CHECK(info.Supported_USB_Version == 0x100);
    if (bandwidth) {
        CHECK(bandwidth(1023, UsbdPipeTypeIsochronous, FALSE) == 9632);
        CHECK(bandwidth(8, UsbdPipeTypeInterrupt, TRUE) == 1568);
        CHECK(bandwidth(64, UsbdPipeTypeBulk, FALSE) == 0);
    }
}

static void testDebugHeap(void)
{
    typedef PVOID (NTAPI *GET_HEAP)(ULONG, POOL_TYPE, ULONG, ULONG);
    typedef VOID (NTAPI *RET_HEAP)(PVOID, ULONG, ULONG);
    GET_HEAP getHeap = (GET_HEAP)lookup("USBD_Debug_GetHeap");
    RET_HEAP retHeap = (RET_HEAP)lookup("_USBD_Debug_RetHeap@12");
    static const POOL_TYPE types[] = {
        NonPagedPool, PagedPool, NonPagedPoolMustSucceed, NonPagedPoolCacheAligned,
        PagedPoolCacheAligned, NonPagedPoolCacheAlignedMustS
    };
    unsigned i;

    PVOID block;

    if (!getHeap || !retHeap) return;
    missingExport = "ExAllocatePoolWithTag";
    CHECK(getHeap(1, PagedPool, 27, 0x12345678) == NULL);
    CHECK(!heapGets && !blocks);
    missingExport = "ExFreePool";
    block = WkPoolAllocate(27);
    CHECK(block && blocks == 1);
    if (block) {
        retHeap(block, 2, 3);
        CHECK(!heapReturns && blocks == 1);
        if (blocks) WkPoolFree(block);
    }
    missingExport = NULL;

    for (i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        PVOID block = getHeap(1, types[i], 27, 0x12345678);
        CHECK(block && blocks == 1);
        CHECK(heapType == types[i] && heapBytes == 27 && heapTag == 0x12345678);
        if (block) retHeap(block, 2, 3);
        CHECK(blocks == 0 && heapReturns == i + 1);
        failAllocation = allocations + 1;
        CHECK(getHeap(1, types[i], 27, 0x12345678) == NULL);
        CHECK(heapGets == (i + 1) * 2 && blocks == 0);
    }
}

typedef NTSTATUS (NTAPI *GET_PARAMETER)(PDEVICE_OBJECT, PVOID, ULONG, PWSTR, ULONG);
typedef NTSTATUS (NTAPI *GET_VALUE)(HANDLE, PWSTR, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *VALIDATE)(PVOID, ULONG, USHORT, PUCHAR *, ULONG);
typedef NTSTATUS (NTAPI *BUS_TIME)(PDEVICE_OBJECT, PULONG);

/* Windows 7's four from the VMM backend's table, each held to the shared
 * cases of Windows 7's own file; a kernel routine the VMM lacks answers
 * STATUS_NOT_SUPPORTED: without the open or the close nothing is opened,
 * without the query or the name the key is opened and closed again. */
static void testRegistryParameter(void)
{
    GET_PARAMETER get = (GET_PARAMETER)lookup("USBD_GetPdoRegistryParameter");
    GET_VALUE value = (GET_VALUE)lookup("USBD_GetRegistryKeyValue");
    VALIDATE validate = (VALIDATE)lookup("USBD_ValidateConfigurationDescriptor");
    BUS_TIME busTime = (BUS_TIME)lookup("USBD_QueryBusTime");
    static const char *const services[] = { "IoOpenDeviceRegistryKey", "ZwQueryValueKey", "ZwClose",
                                            "RtlInitUnicodeString" };
    static const USBDV_REG plain = { 18, 4, 2, 4, { 1, 2, 3, 4 }, 0, 0, 1, 0, 0, 0, { 0 } };
    UCHAR output[24];
    ULONG frame = 0x5A5A5A5AUL;
    int i, bad = 0;

    CHECK(get && value && validate && busTime);
    if (!get || !value || !validate || !busTime) return;
    CHECK((ULONG)busTime(TEST_PDO, &frame) == 0xC00000BBUL && frame == 0x5A5A5A5AUL);
    CHECK((ULONG)busTime(NULL, NULL) == 0xC00000BBUL);

    regNow = &plain;
    failAllocation = 0;
    for (i = 0; i < (int)(sizeof(services) / sizeof(services[0])); ++i) {
        missingExport = services[i];
        opens = queries = closes = badArgs = 0;
        memset(output, 0xCC, sizeof(output));
        CHECK((ULONG)get(TEST_PDO, output, 4, valueName, 18) == 0xC00000BBUL);
        /* Without the query the key is opened and closed again. */
        CHECK(opens == (i % 2 ? 1U : 0U) && !queries && closes == opens && output[0] == 0xCC && blocks == 0 &&
              !badArgs);
    }
    missingExport = NULL;

    poolFill = 1;
    for (i = 0; i < USBDV_REG_COUNT; ++i) {
        const USBDV_REG *r = &usbdv_reg[i];
        NTSTATUS status;
        regNow = r;
        opens = queries = closes = badArgs = 0;
        queryLength = 0;
        failAllocation = r->FailAlloc ? allocations + r->FailAlloc : 0;
        memset(output, 0xCC, sizeof(output));
        status = r->Pdo ? get(TEST_PDO, output, (ULONG)r->DataLength, valueName, (ULONG)r->KeyNameLength)
                        : value(TEST_KEY, valueName, (ULONG)r->KeyNameLength, output, (ULONG)r->DataLength);
        if ((ULONG)status != r->Status || queryLength != r->QueryLength || queries != r->QueryCalls ||
            memcmp(output, r->Data, sizeof(output)) || badArgs || blocks || opens != (r->Pdo != 0) ||
            closes != (r->Pdo == 1)) {
            printf("  registry case %d: 0x%08lX, Windows 7 0x%08lX\n", i, (unsigned long)(ULONG)status, r->Status);
            ++bad;
        }
    }
    for (i = 0; i < USBDV_VALIDATE_COUNT; ++i) {
        const USBDV_VALIDATE *v = &usbdv_validate[i];
        PUCHAR b = malloc(v->Count ? v->Count : 1);
        UCHAR sentinel;
        PUCHAR at = &sentinel;
        NTSTATUS status;
        long offset;
        if (!b) {
            ++bad;
            continue;
        }
        memcpy(b, usbdv_bytes + v->First, v->Count);
        failAllocation = v->FailAlloc ? allocations + v->FailAlloc : 0;
        status = validate((v->Flags & 1) ? NULL : b, v->BufferLength, v->Level, (v->Flags & 2) ? NULL : &at, 0x31337);
        offset = at == &sentinel ? -2 : at == NULL ? -1 : (long)(at - b);
        if ((ULONG)status != v->Status || offset != v->Offset || blocks) {
            printf("  Validate case %d: 0x%08lX at %ld, Windows 7 0x%08lX at %ld\n", i,
                   (unsigned long)(ULONG)status, offset, v->Status, v->Offset);
            ++bad;
        }
        free(b);
    }
    failAllocation = 0;
    poolFill = 0;
    CHECK(bad == 0);
}

static void noteNdisImport(PVOID context, const char *module, const char *name)
{
    (void)context;
    CHECK(!strcmp(module, "NDIS.SYS") && !strcmp(name, "NdisMRegisterMiniportDriver"));
}

static void testNdisLink(int isNdis6, int present)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image;
    PVOID entry;
    ULONG pages, bytes, imports, missing;
    unsigned before = ndis6Lookups;
    makeImporter(file);
    strcpy((char *)file + MODULE_NAME, "NDIS.SYS");
    strcpy((char *)file + IMPORT_NAME + 2, "NdisGetVersion");
    if (isNdis6) {
        ((PULONG)(file + THUNKS))[1] = IMPORT_NAME + 64;
        strcpy((char *)file + IMPORT_NAME + 66, "NdisMRegisterMiniportDriver");
    }
    ndis6Present = present;
    if (isNdis6 && !present) {
        CHECK(mapImage("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), 0, &image, &pages, &bytes, &entry, &imports,
            &missing, noteNdisImport, NULL) == STATUS_PROCEDURE_NOT_FOUND);
        CHECK(!pages && !imports && missing == 1 && !blocks);
        CHECK(ndis6Lookups - before == 1);
        return;
    }
    CHECK(mapImage("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), 0, &image, &pages, &bytes, &entry, &imports,
        &missing, noteNdisImport, NULL) == STATUS_SUCCESS);
    CHECK(imports == (isNdis6 ? 2 : 1) && !missing);
    CHECK(*(PULONG)(image + IAT) == (isNdis6 ? 0x24680000UL : 0x13570000UL));
    CHECK(ndis6Lookups - before == (isNdis6 ? 3u : 0u));
    if (isNdis6) CHECK(((PULONG)(image + IAT))[1] == 0x24680004UL);
    returnImage(pages);
}

static void noteCng(PVOID context, const char *module, const char *name)
{
    (void)context; (void)module; (void)name;
    ++reports;
}

/* The CNG library with a DllInitialize (at EXPORT_CODE + 0x10) beside its
 * export, the two names sorted, the arrays past the export directory. */
#define CNG_INIT_CODE (EXPORT_CODE + 0x10)
static void makeCngLibrary(void)
{
    IMAGE_EXPORT_DIRECTORY *exports = (IMAGE_EXPORT_DIRECTORY *)(libraryFile + DIRECTORY);
    makeLibrary(versionName);
    exports->NumberOfFunctions = exports->NumberOfNames = 2;
    exports->AddressOfFunctions = 0x400;
    exports->AddressOfNames = 0x410;
    exports->AddressOfNameOrdinals = 0x420;
    ((PULONG)(libraryFile + 0x400))[0] = CNG_INIT_CODE;
    ((PULONG)(libraryFile + 0x400))[1] = EXPORT_CODE;
    ((PULONG)(libraryFile + 0x410))[0] = 0x430;
    ((PULONG)(libraryFile + 0x410))[1] = IMPORT_NAME;
    ((PUSHORT)(libraryFile + 0x420))[0] = 0;
    ((PUSHORT)(libraryFile + 0x420))[1] = 1;
    strcpy((char *)libraryFile + 0x430, "DllInitialize");
}

/* While a library of the pair initializes, an importer of the other name
 * (cngDuring) is mapped: its import is refused, no file is opened (the
 * other file is there: cngDuringResults), and the library initializing is
 * the one expected (cngInitializing). */
static const char *cngDuring, *cngInitializing;
static ULONG cngDuringResults[2];
static unsigned cngInits;

long WkLoaderTestInitialize(const WK_LIBRARY *library, void *routine)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image = NULL;
    ULONG handle = 0, size, imports = 0, missing = 0;
    PVOID entry;
    unsigned opens = cngOpens, noted = reports;
    ++cngInits;
    CHECK(cngWorld && cngDuring && routine == library->Base + CNG_INIT_CODE);
    CHECK(cngInitializing && WkLibSameName(library->Name, cngInitializing) && library->State == WK_LIB_LOADING);
    cngResults[0] = cngDuringResults[0];
    cngResults[1] = cngDuringResults[1];
    makeImporter(file);
    strcpy((char *)file + MODULE_NAME, cngDuring);
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\during.sys", file, sizeof(file), &image, &handle, &size, &entry, &imports,
        &missing, noteCng, NULL) == STATUS_SUCCESS);
    CHECK(cngOpens == opens && imports == 1 && missing == 1);
    CHECK(image && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)notImplemented);
    if (handle) WkLoaderUnmap(handle);
    reports = noted;
    return STATUS_SUCCESS;
}

static void freeLibraries(void)
{
    while (libraries) {
        WK_LIBRARY *l = libraries;
        libraries = l->Next;
        if (l->State == WK_LIB_READY) WkLoaderUnmap(l->Pages);
        WkPoolFree(l);
    }
}

/* The second descriptor of the function image and the sole descriptor
 * of its USBD library both import the version routine. Keep these thunk
 * and name RVAs outside the library's export directory. */
static void addVersionImport(PUCHAR file, ULONG descriptorRva, unsigned index)
{
    IMAGE_NT_HEADERS *nt = (PIMAGE_NT_HEADERS)(file + ((PIMAGE_DOS_HEADER)file)->e_lfanew);
    PIMAGE_IMPORT_DESCRIPTOR imports = (PIMAGE_IMPORT_DESCRIPTOR)(file + descriptorRva);
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = descriptorRva;
    nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = (index + 2) * sizeof(*imports);
    imports[index].OriginalFirstThunk = 0x580;
    imports[index].FirstThunk = 0x590;
    imports[index].Name = 0x5a0;
    *(PULONG)(file + 0x580) = 0x5c0;
    strcpy((char *)file + 0x5a0, "ntoskrnl.exe");
    strcpy((char *)file + 0x5c2, wdmVersionName);
}

static void testImageLevel(ULONG level)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image = NULL;
    ULONG handle = 0, size, imports, missing;
    PVOID entry;

    probes = reports = 0;
    openResults[0] = WK_ERROR_FILE_NOT_FOUND;
    openResults[1] = WK_ERROR_SUCCESS;
    makeImporter(file);
    addVersionImport(file, DIRECTORY, 1);
    makeLibrary(versionName);
    addVersionImport(libraryFile, 0x500, 0);
    WkLoaderSetImageLevel(level);
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file),
                      &image, &handle, &size, &entry, &imports, &missing,
                      noteImport, NULL) == STATUS_SUCCESS);
    WkLoaderSetImageLevel(0);
    CHECK(image && imports == 2 && !missing && !reports && probes == 2);
    CHECK(image && *(PULONG)(image + 0x590) == (level ? LOWER_WDM_VERSION : HOST_WDM_VERSION));
    CHECK(libraries && libraries->State == WK_LIB_READY &&
          *(PULONG)(libraries->Base + 0x590) == HOST_WDM_VERSION);
    CHECK((ULONG)(ULONG_PTR)WkLoaderLookup("ntoskrnl.exe", wdmVersionName) == HOST_WDM_VERSION);
    WkLoaderUnmap(handle);
    freeLibraries();
    CHECK(blocks == 0);
}

/* Maps an importer of one name of module, checks the files opened for it
 * and the library it was bound to (by name, or none), and unmaps it. */
static void cngLink(const char *module, unsigned opens, const char *boundTo)
{
    UCHAR file[IMAGE_BYTES];
    PUCHAR image = NULL;
    ULONG handle = 0, size, imports = 0, missing = 0;
    PVOID entry;
    const WK_LIBRARY *library = boundTo ? WkLibFind(libraries, boundTo) : NULL;
    cngOpens = reports = 0;
    makeImporter(file);
    strcpy((char *)file + MODULE_NAME, module);
    CHECK(WkLoaderMap("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), &image, &handle, &size, &entry, &imports,
        &missing, noteCng, NULL) == STATUS_SUCCESS);
    CHECK(cngOpens == opens && !cngUnchecked);
    CHECK(image && imports == 1 && missing == (boundTo ? 0u : 1u) && reports == missing);
    if (boundTo) {
        library = WkLibFind(libraries, boundTo);
        CHECK(library && library->State == WK_LIB_READY);
        CHECK(image && library && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)(library->Base + EXPORT_CODE));
    } else {
        CHECK(image && *(PULONG)(image + IAT) == (ULONG)(ULONG_PTR)notImplemented);
    }
    if (handle) WkLoaderUnmap(handle);
}

/* An import of cng.sys or of rdccng.sys (design record 0116): RDCCNG.SYS
 * first; CNG.SYS only when RDCCNG.SYS is in no folder, never when it is
 * there and cannot be opened; and one provider for both names, whichever
 * was chosen first, for every later import of either. */
static void testCngImports(void)
{
    const char *rdccng = "C:\\WINDOWS\\WINWDM\\rdccng.sys", *cng = "C:\\WINDOWS\\WINWDM\\CNG.SYS";
    vmmVersion = 0x0400;
    cngWorld = 1;
    cngUnchecked = 0;
    makeLibrary(versionName);
    cngPaths[0] = rdccng;
    cngPaths[1] = cng;

    /* RDCCNG.SYS there but not opened (a sharing violation): refused, and
     * CNG.SYS beside it is not opened; a later import of either name
     * finds the refusal and opens nothing. */
    cngResults[0] = 0x20;
    cngResults[1] = WK_ERROR_SUCCESS;
    cngLink("CNG.SYS", 1, NULL);
    CHECK(libraries && libraries->State == WK_LIB_REFUSED && WkLibSameName(libraries->Name, "rdccng.sys") && !libraries->Next);
    cngLink("CNG.SYS", 0, NULL);
    cngLink("RDCCNG.SYS", 0, NULL);
    CHECK(libraries && !libraries->Next);
    freeLibraries();
    /* The same for a direct import of the stand-in, which has no fallback. */
    cngLink("rdccng.sys", 1, NULL);
    CHECK(libraries && libraries->State == WK_LIB_REFUSED && !libraries->Next);
    cngLink("cng.sys", 0, NULL);
    freeLibraries();

    /* RDCCNG.SYS in no folder (path not found): CNG.SYS is the fallback,
     * and it answers a later import of either name, even once an
     * RDCCNG.SYS has appeared. */
    cngResults[0] = WK_ERROR_PATH_NOT_FOUND;
    cngLink("CNG.SYS", 2, "cng.sys");
    cngResults[0] = WK_ERROR_SUCCESS;
    cngLink("rdccng.sys", 0, "cng.sys");
    cngLink("cng.sys", 0, "cng.sys");
    CHECK(libraries && libraries->Next && !libraries->Next->Next);   /* CNG.SYS and RDCCNG.SYS's absence */
    freeLibraries();

    /* The other order: RDCCNG.SYS loaded for a direct import answers an
     * import of cng.sys, and CNG.SYS is never opened. */
    cngLink("RDCCNG.SYS", 1, "rdccng.sys");
    cngLink("cng.sys", 0, "rdccng.sys");
    cngLink("CNG.SYS", 0, "rdccng.sys");
    CHECK(libraries && !libraries->Next);
    freeLibraries();
    cngLink("cng.sys", 1, "rdccng.sys");
    cngLink("rdccng.sys", 0, "rdccng.sys");
    CHECK(libraries && !libraries->Next);
    freeLibraries();

    /* An import of the other name while each initializes: refused, and
     * the other file, there, is not opened. RDCCNG.SYS initializing for an
     * import of CNG.SYS, then CNG.SYS (the fallback) for an import of
     * rdccng.sys, which has appeared meanwhile. */
    makeCngLibrary();
    cngInits = 0;
    cngResults[0] = cngResults[1] = WK_ERROR_SUCCESS;
    cngDuringResults[0] = cngDuringResults[1] = WK_ERROR_SUCCESS;
    cngDuring = "cng.sys";
    cngInitializing = "rdccng.sys";
    cngLink("CNG.SYS", 1, "rdccng.sys");
    CHECK(cngInits == 1 && libraries && !libraries->Next);
    freeLibraries();
    cngResults[0] = WK_ERROR_FILE_NOT_FOUND;
    cngDuring = "RDCCNG.SYS";
    cngInitializing = "cng.sys";
    cngLink("cng.sys", 2, "cng.sys");
    CHECK(cngInits == 2 && libraries && libraries->Next && !libraries->Next->Next);
    CHECK(WkLibFind(libraries, "rdccng.sys") && WkLibFind(libraries, "rdccng.sys")->State == WK_LIB_ABSENT);
    freeLibraries();
    cngDuring = cngInitializing = NULL;
    makeLibrary(versionName);

    cngWorld = 0;
    cngPaths[0] = cngPaths[1] = NULL;
    CHECK(blocks == 0);
}

static void testMalformedImports(void)
{
    UCHAR file[IMAGE_BYTES];
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(file + 0x80);
    IMAGE_DATA_DIRECTORY *dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    PIMAGE_IMPORT_DESCRIPTOR import = (PIMAGE_IMPORT_DESCRIPTOR)(file + DIRECTORY);
    PUCHAR image;
    PVOID entry;
    ULONG pages, bytes, imports, missing;
    unsigned i;
    for (i = 0; i < 5; ++i) {
        unsigned before = probes;
        makeImporter(file);
        switch (i) {
        case 0: dir->Size = sizeof(*import); break;
        case 1: dir->VirtualAddress = 0xfffffff8UL; break;
        case 2: import->Name = IMAGE_BYTES - 1; file[IMAGE_BYTES - 1] = 'N'; break;
        case 3: import->OriginalFirstThunk = IMAGE_BYTES - 2; break;
        case 4: *(PULONG)(file + THUNKS) = IMAGE_BYTES - 2; break;
        }
        CHECK(mapImage("C:\\WINDOWS\\SYSTEM\\driver.sys", file, sizeof(file), 0, &image, &pages, &bytes, &entry, &imports,
            &missing, noteNdisImport, NULL) == STATUS_INVALID_IMAGE_FORMAT);
        CHECK(probes == before && !libraries && !blocks);
    }
}

static void testImageSize(void)
{
    static const struct { ULONG bytes, rounded; } cases[] = {
        { 0x969000, 0x969000 },
        { 0xbfffff, 0xc00000 },
        { 0xc00000, 0xc00000 },
        { 0xc00001, 0 },
        { 0, 0 },
        { 0xffffffffUL, 0 }
    };
    const ULONG fileSize = 9730040;
    PUCHAR file = calloc(1, fileSize);
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *section;
    unsigned i;
    CHECK(file != NULL);
    if (!file) return;
    nt = imageHeader(file);
    nt->FileHeader.SizeOfOptionalHeader = sizeof(nt->OptionalHeader);
    nt->FileHeader.NumberOfSections = 1;
    section = IMAGE_FIRST_SECTION(nt);
    section->Misc.VirtualSize = section->SizeOfRawData = 1;
    section->PointerToRawData = fileSize - 1;
    file[fileSize - 1] = 0x5a;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const unsigned requests = pageRequests, live = blocks;
        PUCHAR image = NULL;
        ULONG handle, size, imports, missing;
        PVOID entry;
        NTSTATUS status;
        nt->OptionalHeader.SizeOfImage = cases[i].bytes;
        expectedPages = cases[i].rounded / 4096;
        section->VirtualAddress = cases[i].rounded ? cases[i].bytes - 1 : 0;
        status = WkLoaderMap("large.sys", file, fileSize, &image, &handle, &size, &entry, &imports, &missing, NULL, NULL);
        CHECK(pageRequests == requests + (expectedPages != 0));
        if (expectedPages) {
            CHECK(status == STATUS_SUCCESS && image && size == cases[i].rounded);
            if (status == STATUS_SUCCESS) {
                CHECK(image[section->VirtualAddress] == 0x5a && !imports && !missing);
                WkLoaderUnmap(handle);
            }
        } else CHECK(status == STATUS_INVALID_IMAGE_FORMAT);
        CHECK(blocks == live);
    }
    {
        const unsigned requests = pageRequests, live = blocks;
        PUCHAR image = NULL;
        ULONG handle, size, imports, missing;
        PVOID entry;
        nt->OptionalHeader.SizeOfImage = 0x969000;
        expectedPages = 0x969;
        failAllocation = allocations + 1;
        CHECK(WkLoaderMap("large.sys", file, fileSize, &image, &handle, &size, &entry,
            &imports, &missing, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(pageRequests == requests + 1 && blocks == live && !image);
        failAllocation = 0;
    }
    expectedPages = 1;
    free(file);
}

/* Header ranges whose sum would wrap or pass the image: headers longer than the image, a section and the
   relocation directory at 0xfffffff0 with 0x20 bytes and at 0xfffffffe with 2, a relocation block at
   0xfffff000 whose entry reaches 0xfffffffc, a block size that would wrap the block pointer, a file shorter
   than the NT headers, and headers that end before the NT headers do. The loader reads a copy exactly as long
   as the file it is told about, so a memory checker sees any read past it. */
static void testRangeWrap(void)
{
    static UCHAR file[2 * IMAGE_BYTES];
    IMAGE_NT_HEADERS *nt;
    IMAGE_SECTION_HEADER *section;
    IMAGE_DATA_DIRECTORY *dir;
    PIMAGE_BASE_RELOCATION block;
    unsigned i;
    for (i = 0; i < 8; ++i) {
        const unsigned requests = pageRequests, live = blocks;
        PUCHAR image = NULL, copyOfFile;
        ULONG handle = 0, size, imports, missing, fileSize = sizeof(file);
        PVOID entry;
        NTSTATUS status;
        memset(file, 0, sizeof(file));
        nt = imageHeader(file);
        nt->OptionalHeader.ImageBase = 0x10000;
        dir = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        block = (PIMAGE_BASE_RELOCATION)(file + DIRECTORY * 4);
        switch (i) {
        case 0:
            nt->OptionalHeader.SizeOfHeaders = sizeof(file);
            break;
        case 1:
            nt->FileHeader.SizeOfOptionalHeader = sizeof(nt->OptionalHeader);
            nt->FileHeader.NumberOfSections = 1;
            section = IMAGE_FIRST_SECTION(nt);
            section->VirtualAddress = 0xfffffff0UL;
            section->Misc.VirtualSize = 0x20;
            section->SizeOfRawData = 0;
            break;
        case 2:
        case 3:   /* 3: too short for a block, so only the range check can refuse it */
            dir->VirtualAddress = i == 2 ? 0xfffffff0UL : 0xfffffffeUL;
            dir->Size = i == 2 ? 0x20 : 2;
            break;
        case 4:   /* one HIGHLOW entry at 0xfffff000 + 0xffc: offset + 4 wraps to 0 */
        case 5:   /* a block size that only pointer arithmetic could wrap back inside the directory */
            dir->VirtualAddress = DIRECTORY * 4;
            dir->Size = i == 4 ? 10 : 16;
            block->VirtualAddress = i == 4 ? 0xfffff000UL : 0;
            block->SizeOfBlock = i == 4 ? 10 : 0xfffffff8UL;
            *(PUSHORT)(block + 1) = i == 4 ? 0x3ffc : 0;   /* 5: absolute entries run on to the image end */
            break;
        case 6:   /* shorter than the NT headers: size - sizeof(*nt) would wrap */
            fileSize = (ULONG)((PUCHAR)nt - file) + 4;
            break;
        case 7:   /* the headers end before the NT headers do */
            nt->OptionalHeader.SizeOfHeaders = (ULONG)((PUCHAR)nt - file) + 0x80;
            break;
        }
        copyOfFile = malloc(fileSize);
        CHECK(copyOfFile != NULL);
        if (!copyOfFile) return;
        memcpy(copyOfFile, file, fileSize);
        status = WkLoaderMap("wrap.sys", copyOfFile, fileSize, &image, &handle, &size, &entry, &imports, &missing,
            NULL, NULL);
        free(copyOfFile);
        if (status != STATUS_INVALID_IMAGE_FORMAT)
            printf("FAIL range case %u: status 0x%08lx\n", i, (unsigned long)status);
        CHECK(status == STATUS_INVALID_IMAGE_FORMAT);
        if (status == STATUS_SUCCESS) WkLoaderUnmap(handle);
        /* bad headers fail before the pages */
        CHECK(pageRequests == requests + (i != 0 && i != 6 && i != 7) && blocks == live);
    }
}

int main(void)
{
    testImageSize();
    testRangeWrap();
    testMissingFunctionImports();
    testModuleAllocationFailure();
    testImports();
    testImageLevel(0x100);
    testImageLevel(0);
    testNdisLink(0, 1);
    testNdisLink(1, 1);
    testNdisLink(1, 0);
    testMalformedImports();
    testCngImports();
    testNames();
    testConfiguration();
    testAnswers();
    testDebugHeap();
    testRegistryParameter();
    printf("%s: %u Windows 95 USBD fallback checks, %u failures\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
