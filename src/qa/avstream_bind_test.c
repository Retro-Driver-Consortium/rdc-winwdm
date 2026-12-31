/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Use the loader's x86 PE layouts with host-sized C pointers. */
typedef uint8_t UCHAR, BOOLEAN, KIRQL, *PUCHAR;
typedef uint16_t USHORT, *PUSHORT;
typedef int16_t SHORT;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, NTSTATUS;
typedef uintptr_t ULONG_PTR;
typedef void *PVOID;
typedef void *HANDLE;
typedef uint16_t WCHAR, *PWCHAR;
typedef const WCHAR *PCWSTR;
typedef struct {
    USHORT Length, MaximumLength;
    char *Buffer;
} ANSI_STRING, *PANSI_STRING;
typedef struct _UNICODE_STRING {
    USHORT Length, MaximumLength;
    const WCHAR *Buffer;
} UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

#define WK_PE_HOST_TEST
#include "../kernel/wkpe.h"
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000d)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xc000007a)
#define STATUS_NO_SUCH_FILE ((NTSTATUS)0xc000000f)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003a)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xc00000a3)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011)
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xC000010E)
#define STATUS_NAME_TOO_LONG ((NTSTATUS)0xc0000106)
#define STATUS_ILLEGAL_DLL_RELOCATION ((NTSTATUS)0xc0000269)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023)
#define STATUS_INVALID_IMAGE_FORMAT ((NTSTATUS)0xc000007b)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009a)
#define PAGE_SIZE 4096
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define NonPagedPool 0
#define WH_MAX_NAME 64
#define FIELD_OFFSET offsetof
#define NTAPI
#define WhStrLen strlen
#define WhCopy memcpy
#define WhFree free
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bb)
#define NT_SUCCESS(status) ((status) >= 0)
#define WhStrICmp strcasecmp

typedef struct WH_MODULE {
    struct WH_MODULE *Next;
    char Name[WH_MAX_NAME];
    PUCHAR Base, Allocation;
    ULONG Size;
    BOOLEAN Hosted, Pinned, Retiring, Loading, WorkUnknown;
    USHORT Level;
    UCHAR Why, Notes;
} WH_MODULE;

static unsigned exportLookups, tableLookups, usbdLookups;
static char diagnosis[4096];
static const ULONG ksAddress = 0x12345678;
static const ULONG initializeAddress = 0x23456789;
static const ULONG streamAddress = 0x3456789a;
#include "../host/hxpdata.h"
static unsigned routineWraps;
static unsigned WhNtVersion = 0x0400, WhSystemLevel = 0x120;
static BOOLEAN WhApproximate600;
static ULONG seExportsBlock[0x130 / 4];
static PVOID seExports = seExportsBlock;
#include "../kernel/wdxpntversion.h"

static BOOLEAN realPsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    static const WCHAR servicePack[] = { 'S', 'P', '6', 0 };
    if (major) *major = 4;
    if (minor) *minor = 0;
    if (build) *build = 1381;
    if (csd) {
        csd->Length = sizeof(servicePack) - sizeof(*servicePack);
        csd->MaximumLength = sizeof(servicePack);
        csd->Buffer = servicePack;
    }
    return TRUE;   /* checked build */
}

static void realRtlGetVersion(void) { abort(); }

/* The 6.00 provider can return an extended answer. Its registry reads are
 * outside the linker fixture. The XP provider below is the real code. */
static NTSTATUS WhRtlGetVersion600(WK_XP_VERSION *version)
{
    WK_XP_VERSION_EX *extended = (WK_XP_VERSION_EX *)version;
    assert(version->Size == sizeof(*extended));
    version->Major = 4;
    version->Minor = 0;
    version->Build = 1381;
    extended->SuiteMask = 0x0002;
    extended->ProductType = 3;
    return STATUS_SUCCESS;
}

static PVOID nativePsGetVersion = (PVOID)realPsGetVersion;

static NTSTATUS ansiToUnicode(PUNICODE_STRING unicode, PANSI_STRING ansi, BOOLEAN allocate)
{
    WCHAR *out = (WCHAR *)unicode->Buffer;
    unsigned i;
    assert(!allocate && (ansi->Length + 1) * sizeof(WCHAR) <= unicode->MaximumLength);
    for (i = 0; i < ansi->Length; ++i) out[i] = (unsigned char)ansi->Buffer[i];
    out[i] = 0;
    unicode->Length = (USHORT)(i * sizeof(WCHAR));
    return STATUS_SUCCESS;
}

static PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "RtlAnsiStringToUnicodeString")) return (PVOID)ansiToUnicode;
    assert(!strcmp(name, "PsGetVersion"));
    return nativePsGetVersion;
}

static PVOID psGetVersionProvider = (PVOID)realPsGetVersion;
static PVOID rtlGetVersion = (PVOID)WhRtlGetVersion600;
static unsigned psVersionLookups, buildNumberLookups;
static ULONG hostBuildNumber = 0xc000041e;

static NTSTATUS initStatus;
static unsigned initializerCalls;
static NTSTATUS (*initializer)(PUNICODE_STRING);

static NTSTATUS dependencyInit(PUNICODE_STRING registry)
{
    ++initializerCalls;
    return initializer ? initializer(registry) : initStatus;
}

static int cngInitializers;

static PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    (void)ordinal;
    assert(!byOrdinal);
    if (!strcmp(name, "DllInitialize"))
        return !strcmp(module->Name, "wdfldr.sys") || !strcmp(module->Name, "helper.sys") ||
            !strcmp(module->Name, "usbd.sys") ||
            (cngInitializers && (!strcmp(module->Name, "cng.sys") || !strcmp(module->Name, "rdccng.sys")))
            ? (PVOID)dependencyInit : NULL;
    assert(!strcmp(name, "TestExport"));
    ++exportLookups;
    return (PVOID)(ULONG_PTR)ksAddress;
}

static PVOID WhLookupUsbdTable(const char *name)
{
    assert(!strcmp(name, "TestExport"));
    ++usbdLookups;
    return (PVOID)(ULONG_PTR)streamAddress;
}

/* A system module the kernel's and the HAL's resolver hand LoopExport to,
 * as real() (hexport.c) does, through the loader's own lookup. */
static WH_MODULE *systemLoop;
static unsigned systemLoopCalls;
/* The HAL's resolver trying one system image, then another, for
 * hal.TestExport, as resolveImport tries the HAL then the kernel. */
static WH_MODULE *systemFallback[2];
static PVOID moduleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal, BOOLEAN follow,
    BOOLEAN usbdTable);

static unsigned wmilibLookups;

static PVOID WhResolveImport(const char *dll, const char *name)
{
    if (systemFallback[0] && !WhStrICmp(dll, "hal.dll") && !strcmp(name, "TestExport")) {
        PVOID first = moduleExport(systemFallback[0], name, 0, FALSE, TRUE, FALSE);
        return first ? first : moduleExport(systemFallback[1], name, 0, FALSE, TRUE, FALSE);
    }
    if (systemLoop && !strcmp(name, "LoopExport")) {
        ++systemLoopCalls;
        assert(systemLoopCalls < 100);
        return moduleExport(systemLoop, name, 0, FALSE, TRUE, FALSE);
    }
    if (!WhStrICmp(dll, "ntoskrnl.exe")) {
        if (!strcmp(name, "SeExports")) return &seExports;
        if (!strcmp(name, "MmHighestUserAddress")) return (PVOID)&hostHighestUserAddress;
        if (!strcmp(name, "MmUserProbeAddress")) return (PVOID)&hostUserProbeAddress;
        if (!strcmp(name, "PsGetVersion")) {
            ++psVersionLookups;
            return psGetVersionProvider;
        }
        if (!strcmp(name, "NtBuildNumber")) {
            ++buildNumberLookups;
            return &hostBuildNumber;
        }
        if (!strcmp(name, "RtlGetVersion")) return rtlGetVersion;
        assert(!strcmp(name, "MmSystemRangeStart"));
        return NULL;
    }
    if (!WhStrICmp(dll, "usbd.sys")) {
        return WhLookupUsbdTable(name);
    }
    if (!WhStrICmp(dll, "wmilib.sys")) {
        /* hexport.c's own answer, asked for only where no file was found. */
        ++wmilibLookups;
        return (PVOID)&wmilibLookups;
    }
    assert(!WhStrICmp(dll, "ks.sys"));
    ++tableLookups;
    if (!strcmp(name, "KsInitializeDriver"))
        return (PVOID)(ULONG_PTR)initializeAddress;
    if (!strcmp(name, "KsCreatePin")) return (PVOID)(ULONG_PTR)ksAddress;
    if (!strcmp(name, "KsStreamPointerClone")) return (PVOID)(ULONG_PTR)streamAddress;
    assert(!strcmp(name, "ksStreamPointerClone"));
    return NULL;
}

static PVOID WhKmdfImportFallback(const char *dll, const char *name, BOOLEAN verified)
{
    (void)dll;
    (void)name;
    assert(!verified);
    return NULL;
}

static PVOID WhResolveImportForLink(const char *dll, const char *name, BOOLEAN usbdTable)
{
    (void)usbdTable;
    return WhResolveImport(dll, name);
}

static PVOID WhModuleExportForLink(WH_MODULE *module, const char *name, USHORT ordinal,
                                 BOOLEAN byOrdinal, BOOLEAN usbdTable)
{
    (void)usbdTable;
    return WhModuleExport(module, name, ordinal, byOrdinal);
}

static PVOID WhPortWrap(const char *name, PVOID address)
{
    (void)name;
    ++routineWraps;
    return address;
}

static NTSTATUS noThreadLog;
static unsigned kmdfMetadataRefusals;

static void WhLog(const char *format, ...)
{
    va_list args;
    int written;
    size_t used = strlen(diagnosis);
    if (!strncmp(format, "host: no thread ", 16)) {
        va_start(args, format);
        (void)va_arg(args, PCUNICODE_STRING);
        noThreadLog = va_arg(args, NTSTATUS);
        va_end(args);
        return;
    }
    if (strstr(format, "System KMDF PE metadata mismatched") ||
        strstr(format, "invalid, incomplete or missing System KMDF image metadata") ||
        strstr(format, "System KMDF image hash mismatched")) ++kmdfMetadataRefusals;
    /* NT counted-string path formatting is outside this fixture. */
    if (strstr(format, "%Z") || strstr(format, "%wZ") || !strncmp(format, "host: mapped ", 13)) return;
    va_start(args, format);
    written = vsnprintf(diagnosis + used, sizeof(diagnosis) - used, format, args);
    va_end(args);
    assert(written > 0 && (size_t)written < sizeof(diagnosis) - used);
}

/* Other modules and NT-specific import substitutions are outside this fixture. */
static PVOID WhLevelRoutine(unsigned level) { (void)level; abort(); }
static PVOID WhDirectKernelRoutine(const char *name) { (void)name; abort(); }
static PVOID WhSehRoutine(const char *name) { (void)name; abort(); }
static void WhStreamProbeAndLock(void) { abort(); }
static unsigned WhGlobalLock;
static UNICODE_STRING WhHostRegistryPath;

static void KeAcquireSpinLock(unsigned *lock, KIRQL *old)
{
    assert(!*lock);
    *old = 0;
    *lock = 1;
}

static void KeReleaseSpinLock(unsigned *lock, KIRQL old)
{
    assert(*lock == 1 && old == 0);
    *lock = 0;
}

static PVOID WhAlloc(int pool, size_t bytes)
{
    (void)pool;
    return calloc(1, bytes);
}

static size_t WhWcsLen(const WCHAR *s)
{
    size_t length = 0;
    while (s[length]) ++length;
    return length;
}

static void WhWcsCopy(WCHAR *out, PCWSTR s, size_t capacity)
{
    assert(WhWcsLen(s) < capacity);
    do { *out++ = *s; } while (*s++);
}

static void RtlInitUnicodeString(PUNICODE_STRING u, const WCHAR *s)
{
    u->Buffer = s;
    u->Length = (USHORT)(WhWcsLen(s) * sizeof(*s));
}

#include "../include/wkwdfroute.h"
#include "../include/wkwdfx_ledger.h"

static int WhKmdfBootRoute = WK_WDF_MICROSOFT;
static const void *expectedKmdfFile;
static ULONG expectedKmdfSize;
static unsigned kmdfVerifications;
static BOOLEAN lastKmdfLibrary;

static ULONG loaderEntry, loaderSize, loaderHashBytes, libraryEntry, librarySize, libraryHashBytes;
static BOOLEAN loaderEntryPresent, loaderSizePresent, libraryEntryPresent, librarySizePresent;
static NTSTATUS loaderEntryError;
static unsigned char loaderHash[32], libraryHash[32];
static ULONG loaderHashType = REG_BINARY, pendingBytes;
static NTSTATUS pendingError;
static BOOLEAN protectedKey, protectedLedger;
static WCHAR serviceImage[260];
static unsigned kitOpens, serviceOpens, metadataOpens;
static int serviceKey, metadataKey;

static BOOLEAN RtlEqualUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN ignoreCase);

static BOOLEAN sameName(PCUNICODE_STRING value, PCWSTR name)
{
    UNICODE_STRING expected;
    RtlInitUnicodeString(&expected, name);
    return RtlEqualUnicodeString(value, &expected, TRUE);
}

static NTSTATUS WhOpenServiceKey(HANDLE *key, PUNICODE_STRING path)
{
    if (sameName(path, L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        ++kitOpens;
        return STATUS_OBJECT_NAME_NOT_FOUND;
    } else if (sameName(path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wdf01000")) {
        *key = &serviceKey;
        ++serviceOpens;
    } else {
        assert(sameName(path, WKWDFX_NT_KEY_W));
        ++metadataOpens;
        if (!protectedKey) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &metadataKey;
    }
    return STATUS_SUCCESS;
}

static void ZwClose(HANDLE key)
{
    assert(key == &serviceKey || key == &metadataKey);
}

static NTSTATUS WhQueryValue(HANDLE key, PCWSTR name, PULONG type, PVOID data, PULONG bytes)
{
    UNICODE_STRING value;
    static const unsigned char journal[8] = {4};
    const void *source;
    ULONG size, kind, capacity = *bytes;

    assert(type && data && capacity);
    RtlInitUnicodeString(&value, name);
    if (key == &serviceKey) {
        assert(sameName(&value, L"ImagePath"));
        if (!serviceImage[0]) return STATUS_OBJECT_NAME_NOT_FOUND;
        source = serviceImage;
        size = (WhWcsLen(serviceImage) + 1) * sizeof(WCHAR);
        kind = REG_EXPAND_SZ;
    } else {
        assert(key == &metadataKey);
        if (sameName(&value, L"KmdfPending")) {
            if (pendingError) return pendingError;
            if (!pendingBytes) return STATUS_OBJECT_NAME_NOT_FOUND;
            source = journal;
            size = pendingBytes;
            kind = REG_BINARY;
        } else if (sameName(&value, L"KmdfFiles")) {
            if (!protectedLedger) return STATUS_OBJECT_NAME_NOT_FOUND;
            source = journal;
            size = sizeof(journal);
            kind = REG_BINARY;
        } else if (sameName(&value, L"MicrosoftLdrSha256")) {
            if (!loaderHashBytes) return STATUS_OBJECT_NAME_NOT_FOUND;
            source = loaderHash;
            size = loaderHashBytes;
            kind = loaderHashType;
        } else if (sameName(&value, L"MicrosoftLibSha256")) {
            if (!libraryHashBytes) return STATUS_OBJECT_NAME_NOT_FOUND;
            source = libraryHash;
            size = libraryHashBytes;
            kind = REG_BINARY;
        } else {
            ULONG *number;
            BOOLEAN present;
            if (sameName(&value, L"MicrosoftLdrEntryRva")) {
                if (loaderEntryError) return loaderEntryError;
                number = &loaderEntry;
                present = loaderEntryPresent;
            } else if (sameName(&value, L"MicrosoftLdrImageSize")) {
                number = &loaderSize;
                present = loaderSizePresent;
            } else if (sameName(&value, L"MicrosoftLibEntryRva")) {
                number = &libraryEntry;
                present = libraryEntryPresent;
            } else {
                assert(sameName(&value, L"MicrosoftLibImageSize"));
                number = &librarySize;
                present = librarySizePresent;
            }
            if (!present) return STATUS_OBJECT_NAME_NOT_FOUND;
            source = number;
            size = sizeof(*number);
            kind = REG_DWORD;
        }
    }
    *bytes = size;
    if (size > capacity) return STATUS_BUFFER_OVERFLOW;
    *type = kind;
    memcpy(data, source, size);
    return STATUS_SUCCESS;
}

static size_t RtlCompareMemory(const void *a, const void *b, size_t size)
{
    size_t matched;
    for (matched = 0; matched < size; ++matched)
        if (((const unsigned char *)a)[matched] != ((const unsigned char *)b)[matched]) break;
    return matched;
}

static BOOLEAN RtlEqualUnicodeString(PCUNICODE_STRING a, PCUNICODE_STRING b, BOOLEAN ignoreCase)
{
    unsigned i;
    assert(ignoreCase);
    if (a->Length != b->Length) return FALSE;
    for (i = 0; i < a->Length / sizeof(WCHAR); ++i) {
        WCHAR x = a->Buffer[i], y = b->Buffer[i];
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return FALSE;
    }
    return TRUE;
}

static NTSTATUS WhKmdfOwnPath(BOOLEAN library, WCHAR *path, ULONG capacity)
{
    if (WhKmdfBootRoute != WK_WDF_OWN) return STATUS_DEVICE_NOT_READY;
    WhWcsCopy(path, library ? L"\\test\\KMDF\\x86-1\\wdf01000.sys" :
                              L"\\test\\KMDF\\x86-1\\wdfldr.sys", capacity);
    return STATUS_SUCCESS;
}

static NTSTATUS WhKmdfOwnVerify(BOOLEAN library, const void *file, ULONG size)
{
    lastKmdfLibrary = library;
    ++kmdfVerifications;
    return size == expectedKmdfSize && !memcmp(file, expectedKmdfFile, size) ?
        STATUS_SUCCESS : STATUS_ACCESS_DENIED;
}

unsigned WhLibraryEntryLength(const char *file)
{
    const char *dot = strrchr(file, '.');
    assert(dot);
    return (unsigned)(dot - file);
}

static void WhLevelForImage(PVOID key, const WCHAR *entry)
{
    assert(!key && *entry);
}

static NTSTATUS readDiskFile(PCUNICODE_STRING path, PVOID *file, ULONG *size, BOOLEAN *opened);
static NTSTATUS bootImage(PCUNICODE_STRING path, PVOID *file, ULONG *size, NTSTATUS openStatus);

static BOOLEAN WhReadable(const void *address, ULONG size)
{
    (void)address;
    (void)size;
    return TRUE;
}

static BOOLEAN residentOnTouch(WH_MODULE *module, ULONG rva, ULONG bytes)
{
    (void)module; (void)rva; (void)bytes;
    abort();
}

static PIMAGE_NT_HEADERS headers(PUCHAR base)
{
    return (PIMAGE_NT_HEADERS)(base + ((PIMAGE_DOS_HEADER)base)->e_lfanew);
}

static ULONG stackBytesLeft = 0x3000;
static unsigned newThreads;
static BOOLEAN runReadAction;
static NTSTATUS newThreadStatus;

#define WH_STACK_MARGIN 0x1800
#define WhFlushKey ZwFlushKey
#define WhCreateKey ZwCreateKey
#define WhSetValueKey ZwSetValueKey
static ULONG WhStackLeft(void) { return stackBytesLeft; }

static NTSTATUS WhRunOnNewThread(NTSTATUS (*action)(PVOID), PVOID context)
{
    ++newThreads;
    return runReadAction ? action(context) : newThreadStatus;
}

/* Compile the production version wrappers and loader against this fixture. */
#define WH_LINK_HOST_TEST
#define WhHostOutsideBegin() FALSE
#define WhHostOutsideEnd(marked) ((void)(marked))
#define __try if (1)
#define __finally if (1)
#include "../host/hpure.h"
static PVOID xpVersionFallback;
PVOID WhXpVersionFallback(void) { return xpVersionFallback; }
#include "../host/hkernel2.c"
#include "../kernel/wdxpversion.c"
#include "../host/hload.c"

typedef struct {
    IMAGE_NT_HEADERS nt;
    IMAGE_IMPORT_DESCRIPTOR imports[2];
    ULONG lookup[3], iat[3];
    char dll[sizeof("ntoskrnl.exe")];
    struct {
        USHORT hint;
        char name[sizeof("KsStreamPointerClone")];
    } stream;
    struct {
        USHORT hint;
        char name[sizeof("MmUserProbeAddress")];
    } legacy;
    struct {
        USHORT hint;
        char name[sizeof("KsInitializeDriver")];
    } implemented;
} TEST_IMAGE;

static NTSTATUS loadTestImage(const char *name, WH_MODULE **out);

static void check1394Refusal(void)
{
    static const char *const names[] = {
        "AVCAUDIO.SYS", "1394bus.sys", "1394ohci.sys", "61883.sys",
        "avcstrm.sys", "avc.sys", "msdv.sys", "ohci1394.sys", "sonydcam.sys"
    };
    TEST_IMAGE image = {0};
    WH_MODULE driver = { .Name = "renamed.sys", .Base = (PUCHAR)&image, .Size = sizeof(image) };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    char expected[128];
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        WH_MODULE *loaded = &driver;
        assert(loadTestImage(names[i], &loaded) == STATUS_NOT_SUPPORTED);
        assert(!loaded);
        snprintf(expected, sizeof(expected), "host: %s: refused %s (IEEE 1394/AV/C transport unavailable)\n",
                 names[i], names[i]);
        assert(!strcmp(diagnosis, expected));
        diagnosis[0] = 0;
    }
    assert(!refuse1394("usbvideo.sys", "usbvideo.sys"));
    assert(!refuse1394("myavcaudio.sys", "myavcaudio.sys") && !diagnosis[0]);
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);
    image.imports[0].Name = offsetof(TEST_IMAGE, dll);
    image.imports[0].FirstThunk = offsetof(TEST_IMAGE, iat);
    strcpy(image.dll, "OHCI1394.SYS");
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_NOT_SUPPORTED);
    assert(!strcmp(diagnosis, "host: renamed.sys: refused OHCI1394.SYS (IEEE 1394/AV/C transport unavailable)\n"));
    assert(!exportLookups && !tableLookups);
    diagnosis[0] = 0;
}

static void checkLink(void)
{
    TEST_IMAGE image = {
        .imports = {{
            .OriginalFirstThunk = offsetof(TEST_IMAGE, lookup),
            .Name = offsetof(TEST_IMAGE, dll),
            .FirstThunk = offsetof(TEST_IMAGE, iat),
        }},
        .lookup = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .iat = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .dll = "KS.SYS",
        .stream = { .name = "KsStreamPointerClone" },
        .legacy = { .name = "KsCreatePin" },
        .implemented = { .name = "KsInitializeDriver" },
    };
    WH_MODULE driver = { .Name = "camera.sys", .Base = (PUCHAR)&image, .Size = sizeof(image) };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    WH_MODULE *ks = addModule("ks.sys", NULL, 0, TRUE, FALSE);
    assert(ks);
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);

    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == streamAddress && image.iat[1] == ksAddress && !diagnosis[0]);
    assert(!exportLookups && tableLookups == 2);

    /* An unknown spelling cannot fall through to a loaded KS provider. */
    image.stream.name[0] = 'k';
    image.iat[0] = offsetof(TEST_IMAGE, stream);
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_PROCEDURE_NOT_FOUND);
    assert(!strcmp(diagnosis, "host: camera.sys: unresolved KS.SYS!ksStreamPointerClone\n"));
    assert(image.iat[0] == offsetof(TEST_IMAGE, stream) && image.iat[1] == ksAddress);
    assert(!exportLookups && tableLookups == 4);
    diagnosis[0] = 0;
    image.lookup[0] = image.iat[0] = offsetof(TEST_IMAGE, implemented);
    image.lookup[1] = image.iat[1] = offsetof(TEST_IMAGE, legacy);
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == initializeAddress && image.iat[1] == ksAddress && !diagnosis[0]);
    assert(!ks->Pinned && !exportLookups && tableLookups == 6);
    WhRetireModule(ks);
}

static void checkDataLink(void)
{
    TEST_IMAGE image = {
        .imports = {{
            .OriginalFirstThunk = offsetof(TEST_IMAGE, lookup),
            .Name = offsetof(TEST_IMAGE, dll),
            .FirstThunk = offsetof(TEST_IMAGE, iat),
        }},
        .lookup = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .iat = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .dll = "ntoskrnl.exe",
        .stream = { .name = "MmHighestUserAddress" },
        .legacy = { .name = "MmUserProbeAddress" },
    };
    WH_MODULE driver = { .Name = "xpdata.sys", .Base = (PUCHAR)&image, .Size = sizeof(image) };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    unsigned wrappers = routineWraps;
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);

    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == (ULONG)(ULONG_PTR)&hostHighestUserAddress);
    assert(image.iat[1] == (ULONG)(ULONG_PTR)&hostUserProbeAddress);
    assert((ULONG_PTR)hostHighestUserAddress == 0x7ffeffffUL && hostUserProbeAddress == 0x7fff0000UL);
    assert((ULONG_PTR)hostHighestUserAddress + 1 == hostUserProbeAddress);
    assert(!((image.iat[0] | image.iat[1]) & 3) && image.iat[0] != image.iat[1]);
#if UINTPTR_MAX == UINT32_MAX
    assert(*(PVOID const *)(ULONG_PTR)image.iat[0] == hostHighestUserAddress);
    assert(*(const ULONG *)(ULONG_PTR)image.iat[1] == hostUserProbeAddress);
#endif
    assert(!diagnosis[0] && routineWraps == wrappers);

    strcpy(image.stream.name, "SeExports");
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == (ULONG)(ULONG_PTR)&seExports);
    assert(image.iat[0] != (ULONG)(ULONG_PTR)seExports);
    assert(routineWraps == wrappers);

    strcpy(image.stream.name, "MmSystemRangeStart");
    image.iat[0] = offsetof(TEST_IMAGE, stream);
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_PROCEDURE_NOT_FOUND);
    assert(!strcmp(diagnosis, "host: xpdata.sys: unresolved ntoskrnl.exe!MmSystemRangeStart\n"));
    assert(image.iat[0] == offsetof(TEST_IMAGE, stream) && routineWraps == wrappers);
}

/* The x86 test IAT stores low 32 bits even when the host running the test
 * uses wider function pointers. */
static WK_XP_GET_VERSION wdfRtlVersionAt(ULONG iat)
{
    if (iat == (ULONG)(ULONG_PTR)WhWdfLdrRtlGetVersion) return WhWdfLdrRtlGetVersion;
    if (iat == (ULONG)(ULONG_PTR)WhWdfLdrBasicRtlGetVersion) return WhWdfLdrBasicRtlGetVersion;
    assert(iat == (ULONG)(ULONG_PTR)WhWdfLdrXpRtlGetVersion);
    return WhWdfLdrXpRtlGetVersion;
}

static NTSTATUS NTAPI cachedXpVersion(WK_XP_VERSION *version)
{
    assert(version && version->Size == sizeof(WK_XP_VERSION_EX));
    version->Major = 4;
    version->Minor = 0;
    version->Build = 1381;
    ((WK_XP_VERSION_EX *)version)->SuiteMask = 0x80;
    return STATUS_SUCCESS;
}

static void checkVersionLink(void)
{
    TEST_IMAGE image = {
        .imports = {{
            .OriginalFirstThunk = offsetof(TEST_IMAGE, lookup),
            .Name = offsetof(TEST_IMAGE, dll),
            .FirstThunk = offsetof(TEST_IMAGE, iat),
        }},
        .lookup = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .dll = "ntoskrnl.exe",
        .stream = { .name = "PsGetVersion" },
        .legacy = { .name = "RtlGetVersion" },
    };
    WH_MODULE driver = { .Name = "WdFLdR.SyS", .Base = (PUCHAR)&image, .Size = sizeof(image) };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    WK_XP_VERSION_EX extended = { .Basic.Size = sizeof(extended) }, expected;
    WK_XP_VERSION basic = { .Size = sizeof(basic) }, expectedBasic = basic;
    WK_XP_GET_VERSION get;
    ULONG major, minor, build;
    UNICODE_STRING csd;
    unsigned lookups;
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);
    diagnosis[0] = 0;

    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == (ULONG)(ULONG_PTR)WhWdfLdrPsGetVersion);
    assert(image.iat[1] == (ULONG)(ULONG_PTR)WhWdfLdrRtlGetVersion);
    expected = extended;
    assert(WhRtlGetVersion600(&expected.Basic) == STATUS_SUCCESS);
    expected.Basic.Major = 5;
    expected.Basic.Minor = 0;
    assert(wdfRtlVersionAt(image.iat[1])(&extended.Basic) == STATUS_SUCCESS);
    assert(!memcmp(&extended, &expected, sizeof(extended)));

    lookups = psVersionLookups;
    assert(WhWdfLdrPsGetVersion(&major, &minor, &build, &csd));
    assert(major == 5 && minor == 0 && build == 1381 && csd.Length == 6 && csd.Buffer[2] == '6');
    assert(WhWdfLdrPsGetVersion(NULL, NULL, NULL, NULL));
    assert(psVersionLookups == lookups);

    strcpy(driver.Name, "wdf01000.sys");
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == (ULONG)(ULONG_PTR)realPsGetVersion);
    assert(image.iat[1] == (ULONG)(ULONG_PTR)WhRtlGetVersion600);

    strcpy(driver.Name, "wdfldr.sys");
    rtlGetVersion = (PVOID)realRtlGetVersion;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[1] == (ULONG)(ULONG_PTR)realRtlGetVersion);

    /* Below 6.00 an approximate host binds the v1.3 routine; wdfldr.sys is
     * still told 5.0 through it. */
    xpVersionFallback = (PVOID)cachedXpVersion;
    rtlGetVersion = WhWdfXpVersionFallback();
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    get = wdfRtlVersionAt(image.iat[1]);
    expected = extended;
    assert(whRtlGetVersion(&extended.Basic) == STATUS_NOT_SUPPORTED);
    assert(get(&extended.Basic) == STATUS_NOT_SUPPORTED);
    assert(!memcmp(&extended, &expected, sizeof(extended)));
    assert(get(NULL) == whRtlGetVersion(NULL));
    assert(whRtlGetVersion(&expectedBasic) == STATUS_SUCCESS);
    expectedBasic.Major = 5;
    expectedBasic.Minor = 0;
    assert(get(&basic) == STATUS_SUCCESS);
    assert(!memcmp(&basic, &expectedBasic, sizeof(basic)));
    strcpy(driver.Name, "wdf01000.sys");
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[1] == (ULONG)(ULONG_PTR)whRtlGetVersion);
    strcpy(driver.Name, "wdfldr.sys");

    rtlGetVersion = WhXpVersionFallback();
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(wdfRtlVersionAt(image.iat[1])(&extended.Basic) == STATUS_SUCCESS);
    assert(extended.Basic.Major == 5 && extended.Basic.Minor == 0 &&
           extended.Basic.Build == 1381 && extended.SuiteMask == 0x80);

    rtlGetVersion = xpVersionFallback = nativePsGetVersion = NULL;
    image.iat[1] = 0;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_PROCEDURE_NOT_FOUND);
    assert(!image.iat[1]);
    assert(!strcmp(diagnosis, "host: wdfldr.sys: unresolved ntoskrnl.exe!RtlGetVersion\n"));

    /* Model a fresh host with no native PsGetVersion export. */
    wdfLdrPsVersion = NULL;
    psGetVersionProvider = (PVOID)psGetVersion;
    image.lookup[1] = 0;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(image.iat[0] == (ULONG)(ULONG_PTR)WhWdfLdrPsGetVersion);
    lookups = buildNumberLookups;
    assert(!WhWdfLdrPsGetVersion(&major, &minor, &build, &csd));
    assert(major == 5 && minor == 0 && build == 1054 && csd.Length == 0);
    assert(buildNumberLookups == lookups);
    nativePsGetVersion = psGetVersionProvider = (PVOID)realPsGetVersion;
}

typedef struct {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS nt;
    IMAGE_IMPORT_DESCRIPTOR imports[3];
    ULONG thunks[2][2];
    char dll[2][WH_MAX_NAME];
    USHORT hint;
    char name[sizeof("TestExport")];
} TEST_PE;

typedef struct {
    const char *path;
    const TEST_PE *image;
    NTSTATUS error;
} TEST_FILE;

static const TEST_FILE *files;
static unsigned reads;
static ULONG readLimit;
static char lastRead[280];

static NTSTATUS readDiskFile(PCUNICODE_STRING path, PVOID *file, ULONG *size, BOOLEAN *opened)
{
    const TEST_FILE *entry;
    char name[280];
    size_t i, length = path->Length / sizeof(WCHAR);
    assert(length < sizeof(name));
    for (i = 0; i < length; ++i) name[i] = (char)path->Buffer[i];
    name[length] = 0;
    strcpy(lastRead, name);
    ++reads;
    for (entry = files; entry && entry->path; ++entry) {
        if (strcmp(entry->path, name)) continue;
        if (!entry->image) return entry->error;
        *opened = TRUE;
        *size = readLimit ? readLimit : sizeof(*entry->image);
        assert(*size <= sizeof(*entry->image));
        *file = malloc(*size);
        assert(*file);
        memcpy(*file, entry->image, *size);
        return STATUS_SUCCESS;
    }
    return STATUS_NO_SUCH_FILE;
}

static NTSTATUS bootStatus = STATUS_OBJECT_NAME_NOT_FOUND;

static NTSTATUS bootImage(PCUNICODE_STRING path, PVOID *file, ULONG *size, NTSTATUS openStatus)
{
    (void)path; (void)file; (void)size; (void)openStatus;
    return bootStatus;
}

static void makePe(TEST_PE *pe, const char *first, const char *second)
{
    const char *imports[] = { first, second };
    unsigned i;
    memset(pe, 0, sizeof(*pe));
    pe->dos.e_magic = IMAGE_DOS_SIGNATURE;
    pe->dos.e_lfanew = offsetof(TEST_PE, nt);
    pe->nt.Signature = IMAGE_NT_SIGNATURE;
    pe->nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
    pe->nt.FileHeader.SizeOfOptionalHeader = sizeof(pe->nt.OptionalHeader);
    pe->nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
    pe->nt.OptionalHeader.SizeOfImage = PAGE_SIZE;
    pe->nt.OptionalHeader.SizeOfHeaders = sizeof(*pe);
    pe->nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress = offsetof(TEST_PE, imports);
    pe->nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].Size = sizeof(pe->imports);
    strcpy(pe->name, "TestExport");
    for (i = 0; i < 2 && imports[i]; ++i) {
        strcpy(pe->dll[i], imports[i]);
        pe->imports[i].Name = (ULONG)((PUCHAR)pe->dll[i] - (PUCHAR)pe);
        pe->imports[i].FirstThunk = (ULONG)((PUCHAR)pe->thunks[i] - (PUCHAR)pe);
        pe->thunks[i][0] = offsetof(TEST_PE, hint);
    }
}

static NTSTATUS loadTestImage(const char *name, WH_MODULE **out)
{
    WCHAR path[WH_MAX_NAME];
    UNICODE_STRING u;
    unsigned i;
    WhWcsCopy(path, L"\\test\\", WH_MAX_NAME);
    for (i = 0; name[i]; ++i) path[6 + i] = (WCHAR)name[i];
    path[6 + i] = 0;
    RtlInitUnicodeString(&u, path);
    return WhLoadImage(&u, name, out);
}

static void checkOwnKmdfPath(void)
{
    TEST_PE library, other;
    const TEST_FILE images[] = {
        { "\\test\\KMDF\\x86-1\\wdf01000.sys", &library, 0 },
        { NULL, NULL, 0 }
    };
    WCHAR path[WH_MAX_NAME];
    UNICODE_STRING name;
    WH_MODULE *module;

    makePe(&library, NULL, NULL);
    makePe(&other, "ntoskrnl.exe", NULL);
    WhKmdfBootRoute = WK_WDF_OWN;
    files = images;
    assert(WhKmdfOwnPath(TRUE, path, WH_MAX_NAME) == STATUS_SUCCESS);
    RtlInitUnicodeString(&name, path);
    assert(WhLoadImage(&name, "alias.sys", &module) == STATUS_DEVICE_NOT_READY && !module);
    assert(WhLoadFreshImage(&name, "alias.sys", &module, FALSE) == STATUS_DEVICE_NOT_READY && !module);

    WhWcsCopy(path, L"\\test\\WDF01000.SYS", WH_MAX_NAME);
    RtlInitUnicodeString(&name, path);
    assert(WhLoadFreshImage(&name, "wdf01000.sys", &module, TRUE) == STATUS_INVALID_IMAGE_FORMAT);
    assert(!module && !kmdfVerifications);

    assert(WhKmdfOwnPath(TRUE, path, WH_MAX_NAME) == STATUS_SUCCESS);
    RtlInitUnicodeString(&name, path);
    expectedKmdfFile = &other;
    expectedKmdfSize = sizeof(other);
    assert(WhLoadFreshImage(&name, "alias.sys", &module, TRUE) == STATUS_ACCESS_DENIED);
    assert(!module && kmdfVerifications == 1);

    expectedKmdfFile = &library;
    assert(WhLoadFreshImage(&name, "wdf01000.sys", &module, TRUE) == STATUS_SUCCESS);
    assert(module && kmdfVerifications == 2);
    unlinkModule(module);
    WhFree(module->Allocation);
    WhFree(module);
    files = NULL;
    WhKmdfBootRoute = WK_WDF_MICROSOFT;
    puts("avstream_bind_test: private KMDF path and verification passed");
}

static NTSTATUS loadDuringInit(PUNICODE_STRING registry)
{
    WH_MODULE *module;
    assert(registry == &WhHostRegistryPath);
    assert(!WhFindModule("wdfldr.sys"));
    assert(loadTestImage("wdf01000.sys", &module) == STATUS_DEVICE_BUSY && !module);
    return STATUS_SUCCESS;
}

static void checkLoadingDependency(void)
{
    TEST_PE client, loader, framework;
    const TEST_FILE images[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\test\\wdfldr.sys", &loader, 0 },
        { "\\test\\wdf01000.sys", &framework, 0 },
        { NULL, NULL, 0 },
    };
    WH_MODULE *module, *dependency, *library;
    makePe(&client, "wdfldr.sys", NULL);
    makePe(&loader, NULL, NULL);
    makePe(&framework, "wdfldr.sys", NULL);
    files = images;
    diagnosis[0] = 0;
    initializer = loadDuringInit;
    assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS);
    assert(!strcmp(diagnosis,
        "host: wdf01000.sys: dependency wdfldr.sys refused (80000011)\n"
        "host: wdf01000.sys: unresolved wdfldr.sys!TestExport\n"
        "host: wdfldr.sys: DllInitialize returned 0\n"));
    dependency = WhFindModule("wdfldr.sys");
    assert(dependency && dependency->Pinned && !dependency->Loading);
    assert(loadTestImage("wdf01000.sys", &library) == STATUS_SUCCESS);
    assert(((TEST_PE *)library->Base)->thunks[0][0] == ksAddress);
    assert(initializerCalls == 1);
    initializer = NULL;
    WhRetireModule(library);
    WhRetireModule(module);
    WhRetireModule(dependency);
}

static void checkKmdfLoaderSearch(void)
{
    TEST_PE client, loader, other;
    UNICODE_STRING libraryPath;
    TEST_FILE images[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\test\\wdfldr.sys", &loader, 0 },
        { "\\SystemRoot\\System32\\Drivers\\wdfldr.sys", &loader, 0 },
        { "\\DosDevices\\C:\\Kit\\KMDF\\wdfldr.sys", &other, 0 },
        { "\\SystemRoot\\Other\\wdfldr.sys", &loader, 0 },
        { "\\??\\D:\\Other\\wdfldr.sys", &loader, 0 },
        { "\\test\\KMDF\\x86-1\\wdfldr.sys", &loader, 0 },
        { "\\DosDevices\\C:\\Other\\wdfldr.sys", &loader, 0 },
        { "\\Device\\Harddisk0\\Other\\wdfldr.sys", &loader, 0 },
        { "\\SystemRoot\\System32\\Drivers\\Subdir\\wdfldr.sys", &loader, 0 },
        { "\\DosDevices\\C:\\Other\\wdf01000.sys", &other, 0 },
        { "\\test\\KMDF\\x86-1\\wdf01000.sys", &other, 0 },
        { NULL, NULL, 0 }
    };
    const struct { PCWSTR service; unsigned image; } paths[] = {
        { L"\\SystemRoot\\Other\\wdf01000.sys", 4 },
        { L"%SystemRoot%\\Other\\wdf01000.sys", 4 },
        { L"\\??\\D:\\Other\\wdf01000.sys", 5 },
        { L"\\Device\\Harddisk0\\Other\\wdf01000.sys", 8 },
        { L"System32\\Drivers\\Subdir\\wdf01000.sys", 9 },
        { L"C:\\Other\\wdf01000.sys", 7 }
    };
    WH_MODULE *module;
    WCHAR exactPath[sizeof(L"\\SystemRoot\\Other\\wdfldr.sys") / sizeof(WCHAR)];
    BOOLEAN *const dwords[] = { &loaderEntryPresent, &loaderSizePresent,
        &libraryEntryPresent, &librarySizePresent };
    unsigned i, count;

    assert(!WhKmdfLiteralPath(L"%SystemRoot%\\%Other%\\wdf01000.sys"));
    assert(WhKmdfLiteralPath(L"C:\\100%\\wdf01000.sys"));
    assert(WhKmdfLiteralPath(L"%"));
    assert(WhKmdfLiteralPath(L"%SystemRoot%\\a%%b\\wdf01000.sys"));
    assert(kmdfLoaderPath(L"%SystemRoot%\\C:\\Other\\wdf01000.sys", exactPath,
        sizeof(exactPath) / sizeof(WCHAR)) == STATUS_NOT_SUPPORTED);
    assert(kmdfLoaderPath(L"%SystemRoot%\\\\Other\\wdf01000.sys", exactPath,
        sizeof(exactPath) / sizeof(WCHAR)) == STATUS_NOT_SUPPORTED);
    assert(kmdfLoaderPath(L"%sYsTeMrOoT%\\Other\\wdf01000.sys", exactPath,
        sizeof(exactPath) / sizeof(WCHAR)) == STATUS_SUCCESS);
    RtlInitUnicodeString(&libraryPath, exactPath);
    assert(sameName(&libraryPath, L"\\SystemRoot\\Other\\wdfldr.sys"));
    assert(kmdfLoaderPath(L"%SystemRoot%\\Other\\wdf01000.sys", exactPath,
        sizeof(exactPath) / sizeof(WCHAR) - 1) == STATUS_INVALID_IMAGE_FORMAT);
    makePe(&client, "wdfldr.sys", NULL);
    makePe(&loader, NULL, NULL);
    loader.nt.OptionalHeader.AddressOfEntryPoint = 0x400;
    loaderEntry = loader.nt.OptionalHeader.AddressOfEntryPoint;
    loaderSize = loader.nt.OptionalHeader.SizeOfImage;
    other = loader;
    other.name[0] = 'x';
    WkSha256(&loader, sizeof(loader), loaderHash);
    loaderHashBytes = sizeof(loaderHash);
    files = images;
    initStatus = STATUS_SUCCESS;
    kitOpens = serviceOpens = metadataOpens = kmdfMetadataRefusals = 0;

    for (i = 1; i <= 2; ++i) {
        assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS);
        assert(!strcmp(lastRead, images[i].path));
        assert(!kitOpens && !serviceOpens);
        WhRetireModule(module);
        WhRetireModule(WhFindModule("wdfldr.sys"));
        images[i].image = NULL;
        images[i].error = STATUS_NO_SUCH_FILE;
    }

    /* A reserved loader name must prevent a search through the service key. */
    assert(!NT_SUCCESS(STATUS_DEVICE_BUSY));
    module = addModule("wdfldr.sys", NULL, 0, FALSE, TRUE);
    assert(module);
    {
        WH_MODULE *clientModule;
        assert(loadTestImage("client.sys", &clientModule) == STATUS_DEVICE_BUSY && !clientModule);
    }
    assert(!serviceOpens);
    WhRetireModule(module);

    protectedKey = protectedLedger = loaderEntryPresent = loaderSizePresent = TRUE;
    for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        WhWcsCopy(serviceImage, paths[i].service, 260);
        assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS);
        assert(!strcmp(lastRead, images[paths[i].image].path));
        assert(!kitOpens && serviceOpens == i + 1);
        WhRetireModule(module);
        WhRetireModule(WhFindModule("wdfldr.sys"));
    }

    diagnosis[0] = 0;
    WhWcsCopy(serviceImage, L"%windir%\\Other\\wdf01000.sys", 260);
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    WhWcsCopy(serviceImage, L"C:\\%Other%\\wdf01000.sys", 260);
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    assert(strstr(diagnosis, "unsupported variable or invalid SystemRoot suffix in System Wdf01000 ImagePath"));
    WhWcsCopy(serviceImage, paths[5].service, 260);

    diagnosis[0] = 0;
    loaderEntryError = STATUS_ACCESS_DENIED;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    assert(strstr(diagnosis, "metadata (status c0000022)"));
    loaderEntryError = STATUS_SUCCESS;
    loaderSize = WH_MAX_IMAGE_SIZE;
    {
        WH_KMDF_IMAGE checked;
        BOOLEAN verify;
        assert(readMicrosoftKmdfImage("wdfldr.sys", FALSE, TRUE, &checked, &verify) ==
            STATUS_SUCCESS && verify && checked.Size == WH_MAX_IMAGE_SIZE);
    }
    loaderSize = WH_MAX_IMAGE_SIZE + 1;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    assert(strstr(diagnosis, "exceeds loader limit 33554432 (status c000007b)"));
    loaderSize = loader.nt.OptionalHeader.SizeOfImage;

    /* A complete loader triplet is checked independently of the library. */
    {
        WH_KMDF_IMAGE checked;
        BOOLEAN verify;
        libraryEntryPresent = TRUE;
        assert(readMicrosoftKmdfImage("wdfldr.sys", FALSE, TRUE, &checked, &verify) ==
            STATUS_SUCCESS && verify);
        assert(readMicrosoftKmdfImage("wdf01000.sys", TRUE, FALSE, &checked, &verify) ==
            STATUS_INVALID_IMAGE_FORMAT && !verify);
        libraryEntryPresent = FALSE;
    }

    count = kmdfMetadataRefusals;
    loaderEntry = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderEntry = loader.nt.OptionalHeader.AddressOfEntryPoint;
    loaderSize = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderSize = loader.nt.OptionalHeader.SizeOfImage;
    loaderHashBytes = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderHashBytes = sizeof(loaderHash) - 1;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderHashBytes = sizeof(loaderHash);
    loaderHashType = REG_SZ;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderHashType = REG_BINARY;
    pendingBytes = 8;
    assert(loadTestImage("client.sys", &module) == STATUS_DEVICE_NOT_READY);
    pendingBytes = 1;
    assert(loadTestImage("client.sys", &module) == STATUS_DEVICE_NOT_READY);
    pendingBytes = 0;
    pendingError = STATUS_ACCESS_DENIED;
    assert(loadTestImage("client.sys", &module) == STATUS_DEVICE_NOT_READY);
    pendingError = STATUS_SUCCESS;
    assert(strstr(diagnosis, "System KMDF transaction present or unreadable"));
    assert(!module && !WhFindModule("wdfldr.sys"));
    assert(!kitOpens && kmdfMetadataRefusals == count + 5);

    loaderEntry++;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderEntry--;
    loaderSize--;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT);
    loaderSize++;
    loaderHash[0] ^= 1;
    assert(loadTestImage("client.sys", &module) == (NTSTATUS)0xc0000428L);
    loaderHash[0] ^= 1;
    images[7].image = &other;
    assert(loadTestImage("client.sys", &module) == (NTSTATUS)0xc0000428L);
    assert(!module && !WhFindModule("wdfldr.sys"));
    assert(!strcmp(lastRead, images[7].path) && !kitOpens && kmdfMetadataRefusals == count + 9);

    /* Use the fresh load entry point used by the hosted library service. */
    RtlInitUnicodeString(&libraryPath, L"\\DosDevices\\C:\\Other\\wdf01000.sys");
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
           STATUS_INVALID_IMAGE_FORMAT && !module);
    libraryEntry = other.nt.OptionalHeader.AddressOfEntryPoint;
    librarySize = other.nt.OptionalHeader.SizeOfImage;
    libraryEntryPresent = librarySizePresent = TRUE;
    libraryHashBytes = sizeof(libraryHash);
    WkSha256(&other, sizeof(other), libraryHash);
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) == STATUS_SUCCESS);
    WhRetireModule(module);
    count = kmdfMetadataRefusals;
    libraryHash[0] ^= 1;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
           (NTSTATUS)0xc0000428L && !module && kmdfMetadataRefusals == count + 1);
    pendingBytes = 8;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
           STATUS_DEVICE_NOT_READY && !module);
    pendingBytes = 0;
    protectedKey = FALSE;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) == STATUS_SUCCESS);
    WhRetireModule(module);
    protectedKey = TRUE;

    WhKmdfBootRoute = WK_WDF_OWN;
    images[1].image = &loader;
    images[2].image = &loader;
    expectedKmdfFile = &loader;
    expectedKmdfSize = sizeof(loader);
    i = serviceOpens;
    assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS);
    assert(!strcmp(lastRead, images[6].path) && !kitOpens && serviceOpens == i);
    WhRetireModule(module);
    WhRetireModule(WhFindModule("wdfldr.sys"));
    i = metadataOpens;
    expectedKmdfFile = &other;
    count = kmdfVerifications;
    RtlInitUnicodeString(&libraryPath, L"\\test\\KMDF\\x86-1\\wdf01000.sys");
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) == STATUS_SUCCESS);
    assert(kmdfVerifications == count + 1 && lastKmdfLibrary && metadataOpens == i && !kitOpens);
    WhRetireModule(module);
    WhKmdfBootRoute = WK_WDF_MICROSOFT;
    expectedKmdfFile = NULL;

    /* Removing the registration leaves the key itself in place. */
    protectedLedger = FALSE;
    loaderHashBytes = libraryHashBytes = 0;
    for (i = 0; i < sizeof(dwords) / sizeof(dwords[0]); ++i)
        *dwords[i] = FALSE;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) == STATUS_SUCCESS);
    WhRetireModule(module);
    for (i = 0; i < sizeof(dwords) / sizeof(dwords[0]); ++i) {
        *dwords[i] = TRUE;
        assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
            STATUS_INVALID_IMAGE_FORMAT && !module);
        *dwords[i] = FALSE;
    }
    loaderHashBytes = sizeof(loaderHash);
    diagnosis[0] = 0;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
        STATUS_INVALID_IMAGE_FORMAT && !module);
    assert(strstr(diagnosis, "incomplete or missing System KMDF image metadata (status c000007b)"));
    loaderHashBytes = 0;
    libraryHashBytes = sizeof(libraryHash);
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
        STATUS_INVALID_IMAGE_FORMAT && !module);
    libraryHashBytes = 0;
    protectedLedger = TRUE;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
        STATUS_INVALID_IMAGE_FORMAT && !module);
    protectedLedger = FALSE;
    loaderEntry = 0;
    loaderEntryPresent = TRUE;
    assert(WhLoadFreshImage(&libraryPath, "wdf01000.sys", &module, TRUE) ==
        STATUS_INVALID_IMAGE_FORMAT && !module);
    loaderEntryPresent = FALSE;

    /* The Wdf01000 folder fallback always requires a protected record. */
    images[1].image = images[2].image = NULL;
    WhWcsCopy(serviceImage, paths[0].service, 260);
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    protectedKey = FALSE;
    assert(loadTestImage("client.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    serviceImage[0] = 0;
    files = NULL;
    puts("avstream_bind_test: Microsoft KMDF pair uses protected System metadata and verifies file hashes");
}

static void checkPrimaryCycle(void)
{
    TEST_PE primary, helper;
    const TEST_FILE images[] = {
        { "\\test\\primary.sys", &primary, 0 },
        { "\\test\\helper.sys", &helper, 0 },
        { NULL, NULL, 0 },
    };
    WH_MODULE *module;
    unsigned exports = exportLookups;
    makePe(&primary, "helper.sys", "missing.sys");
    makePe(&helper, "primary.sys", NULL);
    files = images;
    diagnosis[0] = 0;
    assert(loadTestImage("primary.sys", &module) == STATUS_DEVICE_BUSY && !module);
    assert(!strcmp(diagnosis,
        "host: helper.sys: dependency primary.sys refused (80000011)\n"
        "host: helper.sys: unresolved primary.sys!TestExport\n"
        "host: primary.sys: dependency helper.sys refused (80000011)\n"
        "host: primary.sys: unresolved helper.sys!TestExport\n"
        "host: primary.sys: dependency missing.sys not found\n"
        "host: primary.sys: unresolved missing.sys!TestExport\n"));
    assert(!WhModules && exportLookups == exports && initializerCalls == 1);
    makePe(&primary, NULL, NULL);
    assert(loadTestImage("primary.sys", &module) == STATUS_SUCCESS);
    assert(!module->Loading && !module->Pinned);
    WhRetireModule(module);
}

static void checkUsbdSearch(void)
{
    TEST_PE client, usbd, helper;
    const TEST_FILE missing[] = {
        { "\\test\\client.sys", &client, 0 },
        { NULL, NULL, 0 },
    };
    const TEST_FILE nested[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\SystemRoot\\System32\\Drivers\\usbd.sys", &usbd, 0 },
        { "\\SystemRoot\\System32\\Drivers\\helper.sys", &helper, 0 },
        { NULL, NULL, 0 },
    };
    const TEST_FILE refused[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\test\\usbd.sys", NULL, STATUS_ACCESS_DENIED },
        { NULL, NULL, 0 },
    };
    WH_MODULE *module;
    makePe(&client, "usbd.sys", NULL);
    makePe(&usbd, "helper.sys", NULL);
    makePe(&helper, NULL, NULL);
    files = missing;
    reads = 0;
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS);
    assert(reads == 3 && usbdLookups == 1);
    assert(strstr(diagnosis, "no usbd.sys file; the host's own routines answer"));
    WhRetireModule(module);

    files = refused;
    reads = 0;
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_ACCESS_DENIED && !module);
    assert(reads == 3 && usbdLookups == 1);
    assert(strstr(diagnosis, "dependency usbd.sys refused (c0000022)"));

    files = nested;
    reads = 0;
    diagnosis[0] = 0;
    initStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    assert(loadTestImage("client.sys", &module) == STATUS_OBJECT_NAME_NOT_FOUND && !module);
    assert(reads == 3 && usbdLookups == 1);
    assert(!strcmp(diagnosis,
        "host: helper.sys: DllInitialize returned c0000034\n"
        "host: usbd.sys: dependency helper.sys refused (c0000034)\n"
        "host: usbd.sys: unresolved helper.sys!TestExport\n"
        "host: client.sys: dependency usbd.sys refused (c0000034)\n"
        "host: client.sys: unresolved usbd.sys!TestExport\n"));
    assert(WhModules && !strcmp(WhModules->Name, "helper.sys") && !WhModules->Next);
    assert(!WhFindModule("helper.sys"));
    makePe(&client, "helper.sys", NULL);
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_DEVICE_BUSY && !module);
    assert(initializerCalls == 2 && strstr(diagnosis, "dependency helper.sys refused (80000011)"));
    WhRetireModule(WhModules);

    makePe(&client, "usbd.sys", NULL);
    makePe(&usbd, NULL, NULL);
    reads = 0;
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_OBJECT_NAME_NOT_FOUND && !module);
    assert(reads == 2 && usbdLookups == 1);
    assert(!strcmp(diagnosis,
        "host: usbd.sys: DllInitialize returned c0000034\n"
        "host: client.sys: dependency usbd.sys refused (c0000034)\n"
        "host: client.sys: unresolved usbd.sys!TestExport\n"));
    assert(WhModules && !strcmp(WhModules->Name, "usbd.sys") && !WhModules->Next);
    WhRetireModule(WhModules);
}

/* WMILIB.SYS (record 0213): the host's own routines only where there is no
 * file; one that is there answers for itself, and one that cannot be opened
 * or loaded refuses the driver. */
static void checkWmilibSearch(void)
{
    TEST_PE client, wmilib;
    const TEST_FILE missing[] = {
        { "\\test\\client.sys", &client, 0 },
        { NULL, NULL, 0 },
    };
    const TEST_FILE present[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\SystemRoot\\System32\\Drivers\\wmilib.sys", &wmilib, 0 },
        { "\\SystemRoot\\System32\\Drivers\\helper.sys", NULL, STATUS_ACCESS_DENIED },
        { NULL, NULL, 0 },
    };
    const TEST_FILE refused[] = {
        { "\\test\\client.sys", &client, 0 },
        { "\\test\\wmilib.sys", NULL, STATUS_ACCESS_DENIED },
        { NULL, NULL, 0 },
    };
    WH_MODULE *module;
    NTSTATUS initialized = initStatus;
    makePe(&client, "wmilib.sys", NULL);
    makePe(&wmilib, NULL, NULL);
    wmilibLookups = 0;
    files = missing;
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS && wmilibLookups == 1);
    assert(strstr(diagnosis, "no wmilib.sys file; the host's own routines answer"));
    WhRetireModule(module);

    files = refused;
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_ACCESS_DENIED && !module && wmilibLookups == 1);
    assert(strstr(diagnosis, "dependency wmilib.sys refused (c0000022)") && !strstr(diagnosis, "own routines"));

    files = present;
    diagnosis[0] = 0;
    initStatus = STATUS_SUCCESS;
    assert(loadTestImage("client.sys", &module) == STATUS_SUCCESS && wmilibLookups == 1);
    assert(!strstr(diagnosis, "own routines"));
    WhRetireModule(module);
    while (WhModules) WhRetireModule(WhModules);

    /* One that cannot be loaded for what it needs itself is not passed over. */
    makePe(&wmilib, "helper.sys", NULL);
    diagnosis[0] = 0;
    assert(loadTestImage("client.sys", &module) == STATUS_ACCESS_DENIED && !module && wmilibLookups == 1);
    assert(strstr(diagnosis, "dependency wmilib.sys refused (c0000022)") && !strstr(diagnosis, "own routines"));
    while (WhModules) WhRetireModule(WhModules);
    initStatus = initialized;
}

static void checkBootProviderFailure(void)
{
    static const TEST_FILE noFiles[] = {{NULL, NULL, 0}};
    static const WCHAR name[] = {'u', 's', 'b', 'd', '.', 's', 'y', 's', 0};
    UNICODE_STRING path;
    PVOID data;
    ULONG size;
    BOOLEAN absent;

    files = noFiles;
    RtlInitUnicodeString(&path, name);
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_NO_SUCH_FILE && absent && !data);
    bootStatus = (NTSTATUS)0xC000000EUL; /* no provider device */
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_NO_SUCH_FILE && absent && !data);
    bootStatus = STATUS_INVALID_IMAGE_FORMAT;
    assert(WhReadFile(&path, &data, &size, &absent) == bootStatus && !absent && !data);
    bootStatus = STATUS_INSUFFICIENT_RESOURCES;
    assert(WhReadFile(&path, &data, &size, &absent) == bootStatus && !absent && !data);
    bootStatus = STATUS_OBJECT_NAME_NOT_FOUND;
}

static void checkTruncatedImage(void)
{
    TEST_PE pe;
    const TEST_FILE image[] = {
        { "\\test\\short.sys", &pe, 0 },
        { NULL, NULL, 0 }
    };
    WH_MODULE *module;

    files = image;
    makePe(&pe, NULL, NULL);
    readLimit = sizeof(pe.dos);
    assert(loadTestImage("short.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    readLimit = offsetof(TEST_PE, imports) - 1;
    assert(loadTestImage("short.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    readLimit = offsetof(TEST_PE, imports) + sizeof(IMAGE_SECTION_HEADER) - 1;
    pe.nt.OptionalHeader.SizeOfHeaders = readLimit;
    pe.nt.FileHeader.NumberOfSections = 1;
    assert(loadTestImage("short.sys", &module) == STATUS_INVALID_IMAGE_FORMAT && !module);
    readLimit = 0;
}

static void checkImportBounds(void)
{
    TEST_IMAGE image;
    WH_MODULE driver = { .Name = "bounds.sys", .Base = (PUCHAR)&image, .Size = sizeof(image) };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    ULONG rva = offsetof(TEST_IMAGE, imports);
    ULONG bytes = sizeof(image.imports);
    ULONG lookup = offsetof(TEST_IMAGE, lookup), iat = offsetof(TEST_IMAGE, iat);
    ULONG dll = offsetof(TEST_IMAGE, dll), symbol = offsetof(TEST_IMAGE, legacy);
    unsigned char *base = (PUCHAR)&image;
    unsigned probes = tableLookups;

    memset(&image, 0, sizeof(image));
    dir->VirtualAddress = rva;
    dir->Size = bytes;
    image.imports[0].Name = dll;
    image.imports[0].OriginalFirstThunk = lookup;
    image.imports[0].FirstThunk = iat;
    strcpy(image.dll, "ks.sys");
    strcpy(image.legacy.name, "KsCreatePin");
    image.lookup[0] = symbol;

    dir->Size = UINT32_MAX;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    dir->Size = bytes;
    dir->VirtualAddress = UINT32_MAX;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    dir->VirtualAddress = 0;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    dir->VirtualAddress = rva;
    dir->Size = bytes - 1;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    dir->Size = bytes;
    image.imports[1].FirstThunk = iat;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.imports[1].FirstThunk = 0;

    image.imports[0].Name = driver.Size - 1;
    base[driver.Size - 1] = 'x';
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.imports[0].Name = dll;
    image.imports[0].OriginalFirstThunk = driver.Size - sizeof(ULONG);
    *(PULONG)(base + driver.Size - sizeof(ULONG)) = symbol;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.imports[0].OriginalFirstThunk = lookup;
    image.imports[0].FirstThunk = driver.Size - sizeof(ULONG);
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.imports[0].FirstThunk = 0;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.imports[0].FirstThunk = iat;
    image.lookup[0] = driver.Size - 1;
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.lookup[0] = driver.Size - 3;
    base[driver.Size - 1] = 'x';
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_INVALID_IMAGE_FORMAT);
    image.lookup[0] = symbol;
    assert(tableLookups == probes && image.iat[0] == 0);
    assert(link(&driver, &image.nt, NULL, FALSE, FALSE) == STATUS_SUCCESS);
    assert(tableLookups == probes + 1 && image.iat[0] == ksAddress);
}

static void checkRelocationBounds(void)
{
    struct {
        ULONG target;
        IMAGE_BASE_RELOCATION block;
        USHORT entry[2];
    } fixture = { 1, { 0, sizeof(IMAGE_BASE_RELOCATION) + 2 * sizeof(USHORT) },
                  { IMAGE_REL_BASED_HIGHLOW << 12, 0 } };
    IMAGE_NT_HEADERS nt = {0};
    PIMAGE_DATA_DIRECTORY dir = &nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    PUCHAR base = (PUCHAR)&fixture;
    ULONG size = sizeof(fixture), bytes = fixture.block.SizeOfBlock;

    nt.OptionalHeader.ImageBase = (ULONG)(ULONG_PTR)base;
    dir->VirtualAddress = sizeof(fixture.target);
    dir->Size = UINT32_MAX;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    --nt.OptionalHeader.ImageBase;
    dir->VirtualAddress = UINT32_MAX;
    dir->Size = bytes;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    dir->VirtualAddress = sizeof(fixture.target);
    dir->Size = sizeof(fixture.block) - 1;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    dir->Size = bytes;
    fixture.block.SizeOfBlock = sizeof(fixture.block) - 1;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.block.SizeOfBlock = UINT32_MAX;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.block.SizeOfBlock = bytes - 1;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.block.SizeOfBlock = bytes;
    fixture.block.VirtualAddress = UINT32_MAX;
    fixture.entry[0] = (IMAGE_REL_BASED_HIGHLOW << 12) | 1;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.block.VirtualAddress = size - 3;
    fixture.entry[0] = IMAGE_REL_BASED_HIGHLOW << 12;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.block.VirtualAddress = 0;
    fixture.entry[1] = IMAGE_REL_BASED_HIGHADJ << 12;
    assert(relocate(base, &nt, size) == STATUS_INVALID_IMAGE_FORMAT);
    fixture.entry[1] = 0;
    fixture.target = 1;
    assert(relocate(base, &nt, size) == STATUS_SUCCESS && fixture.target == 2);
}

static void checkUsbdForwarder(void)
{
    struct {
        TEST_PE pe;
        IMAGE_EXPORT_DIRECTORY exports;
        ULONG function, name;
        USHORT ordinal;
        char symbol[12], forward[16];
    } source;
    unsigned char ready[sizeof(source)];
    ULONG exportRva = (PUCHAR)&source.exports - (PUCHAR)&source;
    WH_MODULE driver, *provider;
    unsigned probes = usbdLookups;

    memset(&source, 0, sizeof(source));
    makePe(&source.pe, NULL, NULL);
    strcpy(source.symbol, "TestExport");
    strcpy(source.forward, "USBD.TestExport");
    source.pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = exportRva;
    source.pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = sizeof(source) - exportRva;
    source.exports.NumberOfFunctions = source.exports.NumberOfNames = 1;
    source.exports.AddressOfFunctions = (PUCHAR)&source.function - (PUCHAR)&source;
    source.exports.AddressOfNames = (PUCHAR)&source.name - (PUCHAR)&source;
    source.exports.AddressOfNameOrdinals = (PUCHAR)&source.ordinal - (PUCHAR)&source;
    source.name = (PUCHAR)source.symbol - (PUCHAR)&source;
    source.function = (PUCHAR)source.forward - (PUCHAR)&source;
    memset(&driver, 0, sizeof(driver));
    driver.Base = (PUCHAR)&source;
    provider = addModule("usbd.sys", NULL, 0, TRUE, TRUE);
    assert(provider && !WhFindModule("usbd.sys"));
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, TRUE));
    WhRetireModule(provider);
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    assert(usbdLookups == probes);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, TRUE) == (PVOID)(ULONG_PTR)streamAddress);
    assert(usbdLookups == probes + 1);

    memcpy(ready, &source, sizeof(ready));
    *(ULONG *)(ready + source.exports.AddressOfFunctions) = 1;
    provider = addModule("usbd.sys", ready, sizeof(ready), FALSE, FALSE);
    assert(provider);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == ready + 1);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, TRUE) == ready + 1);
    WhRetireModule(provider);
}

/* A forwarder to cng.TestExport reaches the stand-in resident as
 * rdccng.sys (kernel/wkalias.h, design record 0116), or a module resident
 * as cng.sys when no stand-in is; a provider still loading answers nothing. */
static void checkCngForwarder(void)
{
    struct {
        TEST_PE pe;
        IMAGE_EXPORT_DIRECTORY exports;
        ULONG function, name;
        USHORT ordinal;
        char symbol[12], forward[16];
    } source;
    unsigned char ready[sizeof(source)], other[sizeof(source)];
    ULONG exportRva = (PUCHAR)&source.exports - (PUCHAR)&source;
    WH_MODULE driver, *provider, *fallback;

    memset(&source, 0, sizeof(source));
    makePe(&source.pe, NULL, NULL);
    strcpy(source.symbol, "TestExport");
    strcpy(source.forward, "cng.TestExport");
    source.pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = exportRva;
    source.pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = sizeof(source) - exportRva;
    source.exports.NumberOfFunctions = source.exports.NumberOfNames = 1;
    source.exports.AddressOfFunctions = (PUCHAR)&source.function - (PUCHAR)&source;
    source.exports.AddressOfNames = (PUCHAR)&source.name - (PUCHAR)&source;
    source.exports.AddressOfNameOrdinals = (PUCHAR)&source.ordinal - (PUCHAR)&source;
    source.name = (PUCHAR)source.symbol - (PUCHAR)&source;
    source.function = (PUCHAR)source.forward - (PUCHAR)&source;
    memset(&driver, 0, sizeof(driver));
    driver.Base = (PUCHAR)&source;

    /* No provider resident: the forwarder has no answer. */
    assert(!WhFindDependency("cng.sys"));
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));

    /* The stand-in still loading is not ready. */
    provider = addModule("rdccng.sys", NULL, 0, TRUE, TRUE);
    assert(provider && !WhFindDependency("cng.sys"));
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    WhRetireModule(provider);

    /* The ready stand-in answers the forwarder and either import name. */
    memcpy(ready, &source, sizeof(ready));
    *(ULONG *)(ready + source.exports.AddressOfFunctions) = 1;
    provider = addModule("rdccng.sys", ready, sizeof(ready), FALSE, FALSE);
    assert(provider && WhFindDependency("cng.sys") == provider && WhFindDependency("CNG.SYS") == provider);
    assert(WhFindDependency("rdccng.sys") == provider);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == ready + 1);

    /* With both resident the stand-in is preferred; without it, cng.sys. */
    memcpy(other, &source, sizeof(other));
    *(ULONG *)(other + source.exports.AddressOfFunctions) = 2;
    fallback = addModule("cng.sys", other, sizeof(other), FALSE, FALSE);
    assert(fallback && WhFindDependency("cng.sys") == provider);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == ready + 1);
    WhRetireModule(provider);
    assert(WhFindDependency("cng.sys") == fallback);
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == other + 2);
    WhRetireModule(fallback);
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));

    /* A stand-in whose export forwards to cng.TestExport, itself, gives
     * no answer rather than following the forwarder again. */
    provider = addModule("rdccng.sys", (PUCHAR)&source, sizeof(source), FALSE, FALSE);
    assert(provider && WhFindDependency("cng.sys") == provider);
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    assert(!moduleExport(provider, "TestExport", 0, FALSE, TRUE, FALSE));
    WhRetireModule(provider);
    puts("avstream_bind_test: a forwarder to cng.sys reaches RDCCNG.SYS, then cng.sys, never a loading module");
}

/* An image of one export, TestExport: a forwarder to forward, or with no
 * forwarder the code at RVA 1. */
typedef struct {
    TEST_PE pe;
    IMAGE_EXPORT_DIRECTORY exports;
    ULONG function, name;
    USHORT ordinal;
    char symbol[12], forward[24];
} FORWARD_PE;

static void makeForwardPe(FORWARD_PE *f, const char *forward)
{
    ULONG exportRva = offsetof(FORWARD_PE, exports);
    memset(f, 0, sizeof(*f));
    makePe(&f->pe, NULL, NULL);
    strcpy(f->symbol, "TestExport");
    f->pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = exportRva;
    f->pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = sizeof(*f) - exportRva;
    f->exports.NumberOfFunctions = f->exports.NumberOfNames = 1;
    f->exports.AddressOfFunctions = offsetof(FORWARD_PE, function);
    f->exports.AddressOfNames = offsetof(FORWARD_PE, name);
    f->exports.AddressOfNameOrdinals = offsetof(FORWARD_PE, ordinal);
    f->name = offsetof(FORWARD_PE, symbol);
    if (forward) {
        strcpy(f->forward, forward);
        f->function = offsetof(FORWARD_PE, forward);
    } else {
        f->function = 1;
    }
}

/* Forwarders on one lookup's chain: either spelling of the CNG pair reaches
 * its one provider; a chain of two hops is followed; a module forwarding to
 * itself, under either spelling, and two forwarding to each other answer
 * nothing (no recursion without end); a chain longer than WH_FORWARD_HOPS
 * answers nothing. */
static void checkForwardChains(void)
{
    FORWARD_PE driverImage, standIn, gamma, alpha, beta, hops[WH_FORWARD_HOPS + 2];
    WH_MODULE driver, *provider, *g, *a, *b, *h[WH_FORWARD_HOPS + 2];
    char forward[24];
    unsigned i;
    assert(!WhModules);
    memset(&driver, 0, sizeof(driver));
    driver.Base = (PUCHAR)&driverImage;

    /* Both spellings reach the stand-in. */
    makeForwardPe(&standIn, NULL);
    provider = addModule("rdccng.sys", (PUCHAR)&standIn, sizeof(standIn), FALSE, FALSE);
    makeForwardPe(&driverImage, "rdccng.TestExport");
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&standIn + 1);
    makeForwardPe(&driverImage, "cng.TestExport");
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&standIn + 1);

    /* Two hops: cng to the stand-in, the stand-in on to gamma. */
    makeForwardPe(&gamma, NULL);
    g = addModule("gamma.sys", (PUCHAR)&gamma, sizeof(gamma), FALSE, FALSE);
    makeForwardPe(&standIn, "gamma.TestExport");
    assert(moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&gamma + 1);

    /* The stand-in forwarding to itself, by each spelling. */
    makeForwardPe(&standIn, "rdccng.TestExport");
    assert(!moduleExport(provider, "TestExport", 0, FALSE, TRUE, FALSE));
    makeForwardPe(&driverImage, "rdccng.TestExport");
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    makeForwardPe(&standIn, "cng.TestExport");
    assert(!moduleExport(provider, "TestExport", 0, FALSE, TRUE, FALSE));
    makeForwardPe(&driverImage, "cng.TestExport");
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));

    /* Two modules forwarding to each other. */
    makeForwardPe(&alpha, "beta.TestExport");
    makeForwardPe(&beta, "alpha.TestExport");
    a = addModule("alpha.sys", (PUCHAR)&alpha, sizeof(alpha), FALSE, FALSE);
    b = addModule("beta.sys", (PUCHAR)&beta, sizeof(beta), FALSE, FALSE);
    makeForwardPe(&driverImage, "alpha.TestExport");
    assert(!moduleExport(&driver, "TestExport", 0, FALSE, TRUE, FALSE));
    assert(!moduleExport(a, "TestExport", 0, FALSE, TRUE, FALSE));

    /* A chain of WH_FORWARD_HOPS forwarders is followed; one more is not. */
    for (i = 0; i <= WH_FORWARD_HOPS + 1; ++i) {
        char name[16];
        sprintf(name, "hop%u.sys", i);
        sprintf(forward, "hop%u.TestExport", i + 1);
        makeForwardPe(&hops[i], i == WH_FORWARD_HOPS + 1 ? NULL : forward);
        h[i] = addModule(name, (PUCHAR)&hops[i], sizeof(hops[i]), FALSE, FALSE);
        assert(h[i]);
    }
    assert(moduleExport(h[1], "TestExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&hops[WH_FORWARD_HOPS + 1] + 1);
    assert(!moduleExport(h[0], "TestExport", 0, FALSE, TRUE, FALSE));
    /* A loop through the kernel's resolver: the library forwards to
     * hal.LoopExport, the HAL's resolver answers from the kernel's image,
     * whose LoopExport forwards to hal.LoopExport again. The chain is held
     * across the resolver, so the loop is caught on its second pass. */
    {
        typedef struct {
            TEST_PE pe;
            IMAGE_EXPORT_DIRECTORY exports;
            ULONG function, name;
            USHORT ordinal;
            char symbol[12], forward[24];
        } LOOP_PE;
        LOOP_PE kernel, library;
        WH_MODULE kernelModule, libraryModule;
        LOOP_PE *images[2] = { &kernel, &library };
        unsigned j;
        for (j = 0; j < 2; ++j) {
            LOOP_PE *f = images[j];
            ULONG exportRva = offsetof(LOOP_PE, exports);
            memset(f, 0, sizeof(*f));
            makePe(&f->pe, NULL, NULL);
            strcpy(f->symbol, "LoopExport");
            strcpy(f->forward, "hal.LoopExport");
            f->pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress = exportRva;
            f->pe.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].Size = sizeof(*f) - exportRva;
            f->exports.NumberOfFunctions = f->exports.NumberOfNames = 1;
            f->exports.AddressOfFunctions = offsetof(LOOP_PE, function);
            f->exports.AddressOfNames = offsetof(LOOP_PE, name);
            f->exports.AddressOfNameOrdinals = offsetof(LOOP_PE, ordinal);
            f->name = offsetof(LOOP_PE, symbol);
            f->function = offsetof(LOOP_PE, forward);
        }
        memset(&kernelModule, 0, sizeof(kernelModule));
        memset(&libraryModule, 0, sizeof(libraryModule));
        kernelModule.Base = (PUCHAR)&kernel;
        libraryModule.Base = (PUCHAR)&library;
        systemLoop = &kernelModule;
        systemLoopCalls = 0;
        assert(!moduleExport(&libraryModule, "LoopExport", 0, FALSE, TRUE, FALSE));
        assert(systemLoopCalls == 2 && !activeChain());
        /* The kernel's image answering for itself: a fresh lookup there. */
        kernel.function = 1;
        systemLoopCalls = 0;
        assert(moduleExport(&libraryModule, "LoopExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&kernel + 1);
        assert(systemLoopCalls == 1 && !activeChain());
        systemLoop = NULL;
    }
    /* A first resolver candidate that fails leaves the second its hops: the
     * library forwards to hal.TestExport; the HAL's image forwards to a
     * library not loaded; the kernel's forwards on through six more to a
     * seventh that answers, eight forwarders in all, the limit. */
    {
        FORWARD_PE lib, failing, kern, fb[7];
        WH_MODULE libModule, failModule, kernModule;
        memset(&libModule, 0, sizeof(libModule));
        memset(&failModule, 0, sizeof(failModule));
        memset(&kernModule, 0, sizeof(kernModule));
        makeForwardPe(&lib, "hal.TestExport");
        makeForwardPe(&failing, "nolib.TestExport");
        makeForwardPe(&kern, "fb1.TestExport");
        libModule.Base = (PUCHAR)&lib;
        failModule.Base = (PUCHAR)&failing;
        kernModule.Base = (PUCHAR)&kern;
        for (i = 0; i < 7; ++i) {
            char name[16];
            sprintf(name, "fb%u.sys", i + 1);
            sprintf(forward, "fb%u.TestExport", i + 2);
            makeForwardPe(&fb[i], i == 6 ? NULL : forward);
            assert(addModule(name, (PUCHAR)&fb[i], sizeof(fb[i]), FALSE, FALSE));
        }
        systemFallback[0] = &failModule;
        systemFallback[1] = &kernModule;
        assert(moduleExport(&libModule, "TestExport", 0, FALSE, TRUE, FALSE) == (PUCHAR)&fb[6] + 1);
        assert(!activeChain());
        /* One forwarder more on the kernel's path is past the limit. */
        makeForwardPe(&kern, "fb0.TestExport");
        {
            FORWARD_PE extra;
            makeForwardPe(&extra, "fb1.TestExport");
            assert(addModule("fb0.sys", (PUCHAR)&extra, sizeof(extra), FALSE, FALSE));
            assert(!moduleExport(&libModule, "TestExport", 0, FALSE, TRUE, FALSE));
            WhRetireModule(WhFindModule("fb0.sys"));
        }
        systemFallback[0] = systemFallback[1] = NULL;
    }
    (void)g; (void)b;
    while (WhModules) WhRetireModule(WhModules);
    puts("avstream_bind_test: forwarders reach either CNG spelling, follow two hops, refuse self and mutual loops, a loop through the kernel's resolver and over-long chains");
}

/* One provider for cng.sys and rdccng.sys (design record 0116): whichever
 * file was loaded first answers every later import of either name, and an
 * import of either while the other's initialization runs is refused, not
 * given a second image. */
static TEST_PE cngClient1, cngClient2, cngClient3, cngStandIn, cngSystem;
static const TEST_FILE cngBoth[] = {
    { "\\test\\client1.sys", &cngClient1, 0 },
    { "\\test\\client2.sys", &cngClient2, 0 },
    { "\\test\\client3.sys", &cngClient3, 0 },
    { "\\test\\rdccng.sys", &cngStandIn, 0 },
    { "\\test\\cng.sys", &cngSystem, 0 },
    { NULL, NULL, 0 },
};
static const TEST_FILE cngFallback[] = {
    { "\\test\\client1.sys", &cngClient1, 0 },
    { "\\test\\client2.sys", &cngClient2, 0 },
    { "\\test\\client3.sys", &cngClient3, 0 },
    { "\\test\\cng.sys", &cngSystem, 0 },
    { NULL, NULL, 0 },
};
static const char *cngDuring;

static NTSTATUS cngDuringInit(PUNICODE_STRING registry)
{
    WH_MODULE *second;
    unsigned before;
    (void)registry;
    files = cngBoth;                    /* both files there for the second importer */
    before = reads;
    assert(loadTestImage(cngDuring, &second) == STATUS_DEVICE_BUSY && !second);
    assert(reads == before + 1);        /* its own file alone: no provider read */
    return STATUS_SUCCESS;
}

static void retireAll(void)
{
    while (WhModules) WhRetireModule(WhModules);
}

static void checkCngIdentity(void)
{
    WH_MODULE *a, *b, *c, *provider;
    assert(!WhModules);
    makePe(&cngClient1, "cng.sys", NULL);
    makePe(&cngClient2, "rdccng.sys", NULL);
    makePe(&cngClient3, "CNG.SYS", NULL);
    makePe(&cngStandIn, NULL, NULL);
    makePe(&cngSystem, NULL, NULL);

    /* cng.sys by the fallback first: it answers rdccng.sys and cng.sys
     * later, even once an RDCCNG.SYS lies beside the importers. */
    files = cngFallback;
    reads = 0;
    diagnosis[0] = 0;
    assert(loadTestImage("client1.sys", &a) == STATUS_SUCCESS);
    assert(reads == 4);                 /* client1; rdccng.sys beside and in Drivers; cng.sys */
    provider = WhFindModule("cng.sys");
    assert(provider && !WhFindModule("rdccng.sys"));
    files = cngBoth;
    reads = 0;
    assert(loadTestImage("client2.sys", &b) == STATUS_SUCCESS && reads == 1);
    reads = 0;
    assert(loadTestImage("client3.sys", &c) == STATUS_SUCCESS && reads == 1);
    assert(!findModule("rdccng.sys") && WhFindDependency("rdccng.sys") == provider && WhFindDependency("cng.sys") == provider);
    retireAll();

    /* RDCCNG.SYS by a direct import first: it answers cng.sys, and
     * cng.sys is never read. */
    files = cngBoth;
    reads = 0;
    assert(loadTestImage("client2.sys", &b) == STATUS_SUCCESS && reads == 2);
    provider = WhFindModule("rdccng.sys");
    reads = 0;
    assert(provider && loadTestImage("client1.sys", &a) == STATUS_SUCCESS && reads == 1);
    reads = 0;
    assert(loadTestImage("client3.sys", &c) == STATUS_SUCCESS && reads == 1);
    assert(!findModule("cng.sys") && WhFindDependency("CNG.SYS") == provider);
    retireAll();

    /* While RDCCNG.SYS initializes, an import of cng.sys is refused and
     * CNG.SYS is not read; while CNG.SYS (the fallback) initializes, an
     * import of rdccng.sys is refused and RDCCNG.SYS is not read. */
    cngInitializers = 1;
    initializer = cngDuringInit;
    files = cngBoth;
    cngDuring = "client1.sys";
    diagnosis[0] = 0;
    assert(loadTestImage("client2.sys", &b) == STATUS_SUCCESS);
    assert(strstr(diagnosis, "client1.sys: dependency cng.sys refused (80000011)"));
    assert(WhFindModule("rdccng.sys") && !findModule("cng.sys"));
    retireAll();
    files = cngFallback;
    cngDuring = "client2.sys";
    diagnosis[0] = 0;
    assert(loadTestImage("client1.sys", &a) == STATUS_SUCCESS);
    assert(strstr(diagnosis, "client2.sys: dependency rdccng.sys refused (80000011)"));
    assert(WhFindModule("cng.sys") && !findModule("rdccng.sys"));
    retireAll();
    initializer = NULL;
    cngInitializers = 0;

    /* Neither name is loaded as a configured driver, fresh or not: the
     * pair's export driver is linked to imports alone. */
    files = cngBoth;
    reads = 0;
    assert(loadTestImage("rdccng.sys", &a) == STATUS_NOT_SUPPORTED && !a);
    assert(loadTestImage("cng.sys", &a) == STATUS_NOT_SUPPORTED && !a);
    {
        WCHAR path[WH_MAX_NAME];
        UNICODE_STRING u;
        WhWcsCopy(path, L"\\test\\rdccng.sys", WH_MAX_NAME);
        RtlInitUnicodeString(&u, path);
        assert(WhLoadFreshImage(&u, "RDCCNG.SYS", &a, FALSE) == STATUS_NOT_SUPPORTED && !a);
    }
    assert(reads == 0 && !WhModules);
    puts("avstream_bind_test: cng.sys and rdccng.sys have one provider in either load order and during initialization");
}

static void checkReadStack(void)
{
    static const TEST_PE image = {0};
    static const TEST_FILE readFiles[] = { { "x", &image, 0 }, { NULL, NULL, 0 } };
    WCHAR name[] = { 'x', 0 };
    UNICODE_STRING path;
    PVOID data;
    ULONG size;
    BOOLEAN absent;
    unsigned before = reads;

    RtlInitUnicodeString(&path, name);
    files = readFiles;
    stackBytesLeft = WH_STACK_MARGIN;
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_SUCCESS);
    assert(reads == before + 1 && !newThreads && !absent && size == sizeof(image) && data);
    free(data);

    --stackBytesLeft;
    runReadAction = TRUE;
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_SUCCESS);
    assert(reads == before + 2 && newThreads == 1 && !absent && size == sizeof(image) && data);
    free(data);

    files = NULL;
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_NO_SUCH_FILE);
    assert(reads == before + 3 && newThreads == 2 && absent && !data);

    runReadAction = FALSE;
    newThreadStatus = STATUS_SUCCESS;
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_INSUFFICIENT_RESOURCES);
    assert(reads == before + 3 && newThreads == 3 && !absent && !data);
    assert(noThreadLog == STATUS_INSUFFICIENT_RESOURCES);

    newThreadStatus = STATUS_ACCESS_DENIED;
    assert(WhReadFile(&path, &data, &size, &absent) == STATUS_ACCESS_DENIED);
    assert(reads == before + 3 && newThreads == 4 && !absent && !data);
    assert(noThreadLog == STATUS_ACCESS_DENIED);
    stackBytesLeft = 0x3000;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--kmdf-loader")) {
        checkOwnKmdfPath();
        checkKmdfLoaderSearch();
        return 0;
    }
    if (argc == 1) {
        check1394Refusal();
        checkLink();
    }
    checkDataLink();
    checkVersionLink();
    checkLoadingDependency();
    checkOwnKmdfPath();
    checkPrimaryCycle();
    checkUsbdSearch();
    checkWmilibSearch();
    checkBootProviderFailure();
    checkTruncatedImage();
    checkImportBounds();
    checkReadStack();
    checkRelocationBounds();
    puts("avstream_bind_test: import and relocation bounds passed");
    checkUsbdForwarder();
    checkCngForwarder();
    checkCngIdentity();
    checkForwardChains();
    puts("avstream_bind_test: boot-provider refusal, truncated PE headers and USBD forwarding passed");
    puts("avstream_bind_test: circular imports refused, completed dependency reused");
    puts("avstream_bind_test: dependency refusal status and USBD file search passed");
    puts("avstream_bind_test: SeExports binds as a pointer variable");
    puts("avstream_bind_test: WDFLDR scoped RtlGetVersion preserves XP refusal and 6.00 extended fields");
    puts("avstream_bind_test: WDFLDR scoped PsGetVersion uses the cached native or host provider");
    puts("avstream_bind_test: typed XP IAT addresses, probe boundary and data refusal passed");
    puts("avstream_bind_test: streaming and legacy names bind through the hosted KS table");
    checkKmdfLoaderSearch();
    return 0;
}
