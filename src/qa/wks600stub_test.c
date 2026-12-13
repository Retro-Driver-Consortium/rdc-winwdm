/* Host test of the XP-to-Vista adoption stub with a PE32+ fixture.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../w120/wkw600stub.c"
#include "../w120/wkstubreg.c"

_Static_assert(sizeof(WCHAR) == 2, "the registry uses UTF-16");

static unsigned failures, checks;
#define CHECK(c) do { \
    ++checks; \
    if (!(c)) { \
        ++failures; \
        printf("FAIL line %d: %s\n", __LINE__, #c); \
    } \
} while (0)

#define FILE_SIZE 0x400
#define IMAGE_SIZE 0x2000
#define ENTRY_RVA 0x1180
#define IAT_RVA 0x1080
#define RELOC_SITE 0x1140

static UCHAR fixture[FILE_SIZE];
static unsigned optionKey, fallbackKey, fallbackOpens, serviceKey, parametersKey, imageFile;
static unsigned handles, allocations, fileOpens, targetCalls, setLookupCalls;
static unsigned systemCalls;
static ULONG option = 2, optionType = REG_DWORD, optionSize = sizeof(ULONG);
static int optionPresent = 1, optionKeyPresent = 1, fallbackPresent;
static const WCHAR originalFile[] = L"adopted.sys";
static PCWSTR targetFile = originalFile;
static WCHAR writtenImage[WK_STUB_NAME_BYTES / sizeof(WCHAR)];
static int parametersPresent = 1, imagePresent = 1, deleteParameters, failCreate, creates, writes;
static const WCHAR parametersPath[] =
    L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Adopted\\Parameters";
static PUNICODE_STRING expectedPath;
static PVOID expectedImport;
static NTSTATUS targetStatus = STATUS_SUCCESS;
static char logText[256];
static int nativeToken, supplementToken, dataToken, usbToken;
static PVOID (NTAPI *backendLookup)(const char *);

static size_t wideLength(PCWSTR text)
{
    size_t n = 0;
    while (text[n]) ++n;
    return n;
}

static int wideEquals(const UNICODE_STRING *name, PCWSTR text)
{
    size_t bytes = wideLength(text) * sizeof(WCHAR);
    return name->Length == bytes && !memcmp(name->Buffer, text, bytes);
}

static uint64_t read64(const UCHAR *p);

/* ---- the carrier on NT 5.2 (design record 0127, section 4.1): the system's version, the
 * carrier's key and file, the system loader, the driver lookup and the function table ---- */

static const WCHAR carKeyName[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Adopted_wkc";
static const WCHAR carFileName[] = L"\\SystemRoot\\System32\\Drivers\\Adopted_wkc.sys";
static unsigned carVersion = 0x600;
static int carEnum, carEnumHandle, carKeyExists, carKeyHandle, carFileHandle, carNamed, carLookupFails, carLoadFails;
static int carShortWrite, carFileDeleteFails, carKeyDeleteFails;
static unsigned carFailKeyAfter;
static unsigned carKeyValues, carLoads, carUnloads, carKeyDeletes, carFileDeletes, carLookups, carRefs;
static UCHAR *carFile, *carMapped;
static ULONG carFileSize, carMappedSize, carTableRva, carTableSize;
static DRIVER_OBJECT carDriver;
static char carConsole[4096];
static size_t carConsoleLength;

NTSTATUS RtlGetVersion(PRTL_OSVERSIONINFOW version)
{
    CHECK(version->dwOSVersionInfoSize == sizeof(*version));
    version->dwMajorVersion = carVersion >> 8;
    version->dwMinorVersion = carVersion & 0xff;
    return STATUS_SUCCESS;
}

VOID Wks600TestText(const char *text)
{
    size_t n = strlen(text);
    assert(carConsoleLength + n < sizeof(carConsole));
    memcpy(carConsole + carConsoleLength, text, n + 1);
    carConsoleLength += n;
}

static int carSaid(const char *line) { return strstr(carConsole, line) != NULL; }

/* The image goes with the carrier's last reference once its name is gone. */
static void carSettle(void)
{
    if (!carNamed && !carRefs && carMapped) {
        free(carMapped);
        carMapped = NULL;
        carMappedSize = 0;
    }
}

NTSTATUS Wks600TestReferenceDriver(PUNICODE_STRING name, PDRIVER_OBJECT *object)
{
    CHECK(wideEquals(name, L"\\Driver\\Adopted_wkc"));
    if (!carMapped || !carNamed) return STATUS_OBJECT_NAME_NOT_FOUND;
    carDriver.DriverStart = carMapped;
    carDriver.DriverSize = carMappedSize;
    ++carRefs;
    *object = &carDriver;
    return STATUS_SUCCESS;
}

PVOID Wks600TestLookupFunction(ULONG64 pc, PULONG64 base)
{
    ULONG64 start = (ULONG64)(ULONG_PTR)carMapped;
    ULONG at;
    ++carLookups;
    if (carLookupFails || !carMapped || pc < start || pc >= start + carMappedSize) return NULL;
    for (at = carTableRva; at + 12 <= carTableRva + carTableSize; at += 12) {
        ULONG begin = carMapped[at] | carMapped[at + 1] << 8 | carMapped[at + 2] << 16 | (ULONG)carMapped[at + 3] << 24;
        ULONG end = carMapped[at + 4] | carMapped[at + 5] << 8 | carMapped[at + 6] << 16 | (ULONG)carMapped[at + 7] << 24;
        if (pc - start >= begin && pc - start < end) {
            *base = start;
            return carMapped + at;
        }
    }
    return NULL;
}

static NTSTATUS carCreateFile(PHANDLE handle, ULONG access, ULONG disposition, ULONG create)
{
    CHECK(create == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH));
    if (disposition == FILE_CREATE) {
        CHECK(access == (GENERIC_WRITE | DELETE | SYNCHRONIZE));
        if (carFile) return STATUS_OBJECT_NAME_COLLISION;
        carFile = malloc(1);
        carFileSize = 0;
    } else {
        CHECK(disposition == FILE_OPEN);
        if (!carFile) return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    *handle = &carFileHandle;
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwWriteFile(HANDLE handle, HANDLE event, PVOID apc, PVOID context, PIO_STATUS_BLOCK io,
                     PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    CHECK(handle == &carFileHandle && !event && !apc && !context && offset && !offset->QuadPart && !key);
    if (carShortWrite) bytes = 1;
    free(carFile);
    carFile = malloc(bytes);
    assert(carFile);
    memcpy(carFile, buffer, bytes);
    carFileSize = bytes;
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetInformationFile(HANDLE handle, PIO_STATUS_BLOCK io, PVOID info, ULONG bytes, ULONG cls)
{
    (void)io;
    CHECK(handle == &carFileHandle);
    if (cls == FileEndOfFileInformation) {
        CHECK(bytes == sizeof(FILE_END_OF_FILE_INFORMATION));
        CHECK(((FILE_END_OF_FILE_INFORMATION *)info)->EndOfFile.QuadPart == carFileSize);
        return STATUS_SUCCESS;
    }
    CHECK(cls == FileDispositionInformation && ((FILE_DISPOSITION_INFORMATION *)info)->DeleteFile);
    if (carMapped || carFileDeleteFails) return STATUS_CANNOT_DELETE;
    free(carFile);
    carFile = NULL;
    carFileSize = 0;
    ++carFileDeletes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwDeleteKey(HANDLE key)
{
    if (key == &carEnumHandle) {
        carEnum = 0;
        return STATUS_SUCCESS;
    }
    CHECK(key == &carKeyHandle);
    if (carEnum || carKeyDeleteFails) return STATUS_CANNOT_DELETE;
    carKeyExists = 0;
    carKeyValues = 0;
    ++carKeyDeletes;
    return STATUS_SUCCESS;
}

/* The system loader, as far as the carrier needs it: maps the file written last, records the
 * exception directory for the function table, names the driver. */
NTSTATUS ZwLoadDriver(PUNICODE_STRING key)
{
    const UCHAR *opt;
    ULONG sections, i, headers;
    CHECK(wideEquals(key, carKeyName) && carKeyExists && carKeyValues == 6 && carFile);
    ++carLoads;
    if (carLoadFails) return STATUS_UNSUCCESSFUL;
    if (carMapped) return STATUS_IMAGE_ALREADY_LOADED;
    assert(carFile && carFileSize >= 0x148);
    opt = carFile + 0x58;
    carMappedSize = (ULONG)(read64(opt + 56) & 0xffffffffU);
    headers = (ULONG)(read64(opt + 60) & 0xffffffffU);
    sections = carFile[0x46] | carFile[0x47] << 8;
    assert(carMappedSize && headers <= carMappedSize && headers <= carFileSize);
    assert(sections <= (carFileSize - 0x148) / 40);
    carMapped = calloc(1, carMappedSize);
    assert(carMapped);
    memcpy(carMapped, carFile, headers);
    for (i = 0; i < sections; ++i) {
        const UCHAR *sec = carFile + 0x148 + 40 * i;
        ULONG va = (ULONG)(read64(sec + 12) & 0xffffffffU);
        ULONG raw = (ULONG)(read64(sec + 16) & 0xffffffffU);
        ULONG ptr = (ULONG)(read64(sec + 20) & 0xffffffffU);
        if (raw) {
            assert(va <= carMappedSize && raw <= carMappedSize - va);
            assert(ptr <= carFileSize && raw <= carFileSize - ptr);
            memcpy(carMapped + va, carFile + ptr, raw);
        }
    }
    carTableRva = (ULONG)(read64(opt + 112 + 24) & 0xffffffffU);
    carTableSize = (ULONG)(read64(opt + 112 + 28) & 0xffffffffU);
    assert(carTableRva <= carMappedSize && carTableSize <= carMappedSize - carTableRva);
    carNamed = 1;
    carEnum = 1;                                        /* the system's legacy device instance */
    return STATUS_SUCCESS;
}

NTSTATUS ZwUnloadDriver(PUNICODE_STRING key)
{
    CHECK(wideEquals(key, carKeyName) && carRefs == 1);
    ++carUnloads;
    if (!carNamed) return STATUS_UNSUCCESSFUL;
    carNamed = 0;
    carSettle();
    return STATUS_SUCCESS;
}

static NTSTATUS carQueryValue(PUNICODE_STRING name, PVOID buffer, ULONG bytes, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data), dword = 0;
    ULONG type, length;
    const VOID *data = &dword;
    if (carKeyValues >= 1 && wideEquals(name, L"WkN6Carrier")) dword = 0x31524143UL;
    else if (carKeyValues >= 3 && wideEquals(name, L"Type")) dword = 1;
    else if (carKeyValues >= 2 && wideEquals(name, L"ImagePath")) data = carFileName;
    else if (carKeyValues >= 6 && wideEquals(name, L"WkCarService")) data = L"Adopted";
    else return STATUS_OBJECT_NAME_NOT_FOUND;
    type = data == &dword ? REG_DWORD : data == carFileName ? REG_EXPAND_SZ : REG_SZ;
    length = data == &dword ? 4 : data == carFileName ? (ULONG)sizeof(carFileName) : (ULONG)sizeof(L"Adopted");
    *returned = header + length;
    if (*returned > bytes) return STATUS_BUFFER_OVERFLOW;
    value->Type = type;
    value->DataLength = length;
    memcpy(value->Data, data, length);
    return STATUS_SUCCESS;
}

VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    name->Buffer = (PWSTR)text;
    name->Length = (USHORT)(wideLength(text) * sizeof(WCHAR));
    name->MaximumLength = (USHORT)(name->Length + sizeof(WCHAR));
}

NTSTATUS ZwOpenKey(PHANDLE key, ULONG access, POBJECT_ATTRIBUTES oa)
{
    if (access == DELETE) {
        CHECK(oa->RootDirectory == &carKeyHandle && wideEquals(oa->ObjectName, L"Enum"));
        if (!carEnum) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &carEnumHandle;
        ++handles;
        return STATUS_SUCCESS;
    }
    if (wideEquals(oa->ObjectName, carKeyName)) {
        CHECK(access == (DELETE | KEY_QUERY_VALUE) && !oa->RootDirectory);
        if (!carKeyExists) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &carKeyHandle;
        ++handles;
        return STATUS_SUCCESS;
    }
    CHECK(access == KEY_READ || access == KEY_QUERY_VALUE);
    CHECK(oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    if (wideEquals(oa->ObjectName,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit")) {
        CHECK(!oa->RootDirectory);
        if (!optionKeyPresent) return STATUS_OBJECT_PATH_NOT_FOUND;
        *key = &optionKey;
    } else if (wideEquals(oa->ObjectName,
        L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        CHECK(!oa->RootDirectory);
        ++fallbackOpens;
        if (!fallbackPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &fallbackKey;
    } else if (access == KEY_QUERY_VALUE) {
        CHECK(!oa->RootDirectory && wideEquals(oa->ObjectName, parametersPath));
        if (!parametersPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &parametersKey;
    } else if (oa->ObjectName == expectedPath) {
        CHECK(!oa->RootDirectory);
        *key = &serviceKey;
    } else {
        CHECK(oa->RootDirectory == &serviceKey && wideEquals(oa->ObjectName, L"Parameters"));
        if (!parametersPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &parametersKey;
    }
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, ULONG cls, PVOID buffer,
                         ULONG bytes, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    static const ULONG enabled = 2;
    const VOID *data;

    CHECK(cls == KeyValuePartialInformation);
    if (key == &carKeyHandle) return carQueryValue(name, buffer, bytes, returned);
    if (key == &optionKey) {
        CHECK(wideEquals(name, L"WdmApproximate"));
        if (!optionPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = optionType;
        value->DataLength = optionSize;
        data = &option;
    } else if (key == &fallbackKey) {
        CHECK(wideEquals(name, L"WdmApproximate"));
        value->Type = REG_DWORD;
        value->DataLength = sizeof(enabled);
        data = &enabled;
    } else {
        CHECK(key == &parametersKey && wideEquals(name, L"WkW120Image"));
        if (!imagePresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = REG_SZ;
        value->DataLength = (ULONG)((wideLength(targetFile) + 1) * sizeof(WCHAR));
        data = targetFile;
    }
    *returned = header + value->DataLength;
    if (*returned > bytes) return STATUS_BUFFER_OVERFLOW;
    assert(key != &optionKey || value->DataLength <= sizeof(option));
    memcpy(value->Data, data, value->DataLength);
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateKey(PHANDLE key, ULONG access, POBJECT_ATTRIBUTES oa, ULONG title,
                     PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    if (wideEquals(oa->ObjectName, carKeyName)) {
        CHECK(access == KEY_ALL_ACCESS && options == REG_OPTION_VOLATILE && disposition && !title && !className);
        *disposition = carKeyExists ? 2 : REG_CREATED_NEW_KEY;
        carKeyExists = 1;
        *key = &carKeyHandle;
        ++handles;
        return STATUS_SUCCESS;
    }
    CHECK(access == KEY_SET_VALUE && !title && !className && !disposition);
    CHECK(!oa->RootDirectory && wideEquals(oa->ObjectName, parametersPath));
    CHECK(oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    CHECK(options == REG_OPTION_NON_VOLATILE);
    ++creates;
    if (failCreate) return STATUS_UNSUCCESSFUL;
    parametersPresent = 1;
    *key = &parametersKey;
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title,
                       ULONG type, PVOID data, ULONG bytes)
{
    if (key == &carKeyHandle) {
        /* The service the carrier serves, the stub's own (the last part of expectedPath); the rest DWORDs or the path. */
        if (wideEquals(name, L"WkCarService"))
            CHECK(!title && type == REG_SZ && bytes == sizeof(L"Adopted") && !memcmp(data, L"Adopted", bytes));
        else
            CHECK(!title && bytes && (type == REG_DWORD || type == REG_EXPAND_SZ) && name->Length);
        if (carFailKeyAfter && carKeyValues == carFailKeyAfter) return STATUS_UNSUCCESSFUL;
        ++carKeyValues;
        return STATUS_SUCCESS;
    }
    CHECK(key == &parametersKey && wideEquals(name, L"WkW120Image") && !title && type == REG_SZ);
    CHECK(bytes && bytes <= sizeof(writtenImage) && !(bytes % sizeof(WCHAR)));
    if (!bytes || bytes > sizeof(writtenImage) || bytes % sizeof(WCHAR))
        return STATUS_UNSUCCESSFUL;
    CHECK(((PWSTR)data)[bytes / sizeof(WCHAR) - 1] == 0);
    memcpy(writtenImage, data, bytes);
    targetFile = writtenImage;
    imagePresent = 1;
    ++writes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateFile(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES oa,
    PIO_STATUS_BLOCK io, PLARGE_INTEGER size, ULONG attrs, ULONG share,
    ULONG disposition, ULONG create, PVOID ea, ULONG eaBytes)
{
    (void)io;
    (void)size;
    (void)attrs;
    (void)ea;
    (void)eaBytes;
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    const size_t prefixBytes = sizeof(prefix) - sizeof(WCHAR);
    size_t nameBytes = wideLength(targetFile) * sizeof(WCHAR);
    if (wideEquals(oa->ObjectName, carFileName)) return carCreateFile(handle, access, disposition, create);
    CHECK(oa->ObjectName->Length == prefixBytes + nameBytes);
    CHECK(!memcmp(oa->ObjectName->Buffer, prefix, prefixBytes));
    CHECK(!memcmp(oa->ObjectName->Buffer + prefixBytes / sizeof(WCHAR), targetFile, nameBytes));
    CHECK(access == (GENERIC_READ | SYNCHRONIZE) && share == FILE_SHARE_READ);
    CHECK(disposition == FILE_OPEN);
    CHECK(create == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
    *handle = &imageFile;
    ++fileOpens;
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryInformationFile(HANDLE handle, PIO_STATUS_BLOCK io, PVOID buffer,
                                 ULONG bytes, ULONG cls)
{
    FILE_STANDARD_INFORMATION *info = buffer;
    (void)io;
    if (handle == &carFileHandle) {
        info->EndOfFile.QuadPart = carFileSize;
        return STATUS_SUCCESS;
    }
    CHECK(handle == &imageFile && bytes == sizeof(*info) && cls == FileStandardInformation);
    info->EndOfFile.LowPart = sizeof(fixture);
    info->EndOfFile.HighPart = 0;
    return STATUS_SUCCESS;
}

NTSTATUS ZwReadFile(HANDLE handle, HANDLE event, PVOID apc, PVOID context,
                    PIO_STATUS_BLOCK io, PVOID buffer, ULONG bytes,
                    PLARGE_INTEGER offset, PULONG key)
{
    (void)event;
    (void)apc;
    (void)context;
    (void)offset;
    (void)key;
    if (handle == &carFileHandle) {
        assert(bytes == carFileSize);
        memcpy(buffer, carFile, bytes);
        io->Information = bytes;
        return STATUS_SUCCESS;
    }
    assert(handle == &imageFile && bytes == sizeof(fixture));
    memcpy(buffer, fixture, bytes);
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE handle)
{
    CHECK(handle == &optionKey || handle == &fallbackKey || handle == &serviceKey ||
          handle == &parametersKey || handle == &imageFile || handle == &carKeyHandle || handle == &carFileHandle || handle == &carEnumHandle);
    CHECK(handles != 0);
    --handles;
    return STATUS_SUCCESS;
}

PVOID ExAllocatePoolWithTag(ULONG pool, SIZE_T bytes, ULONG tag)
{
    PVOID address = malloc(bytes);
    CHECK((pool == NonPagedPool || (carVersion == 0x502 && pool == PagedPool)) && tag == WKS600_TAG);
    assert(address);
    ++allocations;
    return address;
}

VOID ExFreePoolWithTag(PVOID address, ULONG tag)
{
    CHECK((tag == WKS600_TAG || tag == 0) && allocations != 0);
    --allocations;
    free(address);
}

NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT driver, PVOID id, ULONG size, PVOID *out)
{
    CHECK(id == &Wk600ExtensionId && size == sizeof(WK600_STATE));
    if (driver->Extension) return STATUS_OBJECT_NAME_COLLISION;
    driver->Extension = malloc(size);
    assert(driver->Extension);
    *out = driver->Extension;
    return STATUS_SUCCESS;
}

PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT driver, PVOID id)
{
    CHECK(id == &Wk600ExtensionId);
    return driver->Extension;
}

ULONG DbgPrint(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(logText, sizeof(logText), format, args);
    va_end(args);
    return 0;
}

static int nativeWorkSize;

PVOID NTAPI MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    ++systemCalls;
    CHECK(!wideEquals(name, L"AUnsafeLookup"));
    CHECK(!wideEquals(name, L"MmUserProbeAddress"));
    if (wideEquals(name, L"IoAllocateWorkItem") || wideEquals(name, L"IoQueueWorkItem") ||
        wideEquals(name, L"IoFreeWorkItem"))
        return &nativeToken;
    if (nativeWorkSize && (wideEquals(name, L"IoSizeofWorkItem") ||
        wideEquals(name, L"IoInitializeWorkItem") ||
        wideEquals(name, L"IoUninitializeWorkItem") ||
        wideEquals(name, L"IoQueueWorkItemEx")))
        return &nativeToken;
    if (wideEquals(name, L"KeAreApcsDisabled") ||
        wideEquals(name, L"KeQueryPerformanceCounter") ||
        wideEquals(name, L"IoIsWdmVersionAvailable") ||
        wideEquals(name, L"RtlIsNtDdiVersionAvailable") ||
        wideEquals(name, L"RtlIsServicePackVersionInstalled") ||
        wideEquals(name, L"RtlGetVersion") ||
        wideEquals(name, L"RtlVerifyVersionInfo") ||
        wideEquals(name, L"PsGetVersion"))
        return &nativeToken;
    return NULL;
}

static unsigned clearLookupCalls;
static int backendReady = 1;
BOOLEAN Wk600NtReady(VOID) { return (BOOLEAN)backendReady; }

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *))
{
    backendLookup = lookup;
    if (!lookup) {
        ++clearLookupCalls;
        return;
    }
    ++setLookupCalls;
    CHECK(lookup("KeAreApcsDisabled") == &nativeToken);
}

/* The NT backend's own forms, taken after the system's lookup and before the
 * portable table (wk600nt.c Wk600NtLookupSupplement). */
static int ntSupplementToken;
PVOID Wk600LookupWorkItemOverride(const char *name)
{
    if (!nativeWorkSize && (!strcmp(name, "IoAllocateWorkItem") ||
        !strcmp(name, "IoQueueWorkItem") || !strcmp(name, "IoFreeWorkItem")))
        return &ntSupplementToken;
    return NULL;
}

PVOID Wk600NtLookupSupplement(const char *name)
{
    return !strcmp(name, "IoConnectInterruptEx") ? (PVOID)&ntSupplementToken : NULL;
}

LONG InterlockedIncrement(volatile LONG *value) { return ++*value; }
LONG InterlockedDecrement(volatile LONG *value) { return --*value; }

LONG InterlockedCompareExchange(volatile LONG *value, LONG exchange, LONG compare)
{
    LONG old = *value;
    if (old == compare) *value = exchange;
    return old;
}

LONG InterlockedExchange(volatile LONG *value, LONG exchange)
{
    LONG old = *value;
    *value = exchange;
    return old;
}

NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, PLARGE_INTEGER delay)
{
    (void)mode;
    (void)alertable;
    (void)delay;
    CHECK(0);           /* nothing else holds the backend's guard here */
    return STATUS_SUCCESS;
}

/* The portable work items' lock and image holds (kernel/wdm600.c). */
static int workLocked, idleLock;     /* idleLock: a queue with no adoption left */
static PVOID (*holdHook)(PVOID);
static PVOID (*releaseHook)(PVOID);
static VOID (NTAPI *entryHook)(PVOID);

ULONG Wk600WorkLock(VOID)
{
    CHECK(!workLocked && (backendLookup || idleLock));
    workLocked = 1;
    return 7;
}

VOID Wk600WorkUnlock(ULONG token)
{
    CHECK(workLocked && token == 7);
    workLocked = 0;
}

/* The worker entry the stub takes from the NT backend (w120/wk600nt.c). */
static VOID NTAPI backendWorkEntry(PVOID parameter) { (void)parameter; }
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID) { return backendWorkEntry; }

VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry)
{
    holdHook = hold;
    releaseHook = release;
    entryHook = entry;
}

/* The driver objects the image holds reference (no other object is referenced). */
static long objectRefs;
static PVOID objectLast;

VOID ObReferenceObject(PVOID object)
{
    ++objectRefs;
    objectLast = object;
}

VOID ObDereferenceObject(PVOID object)
{
    if (object == &carDriver) {
        CHECK(carRefs > 0);
        --carRefs;
        carSettle();
        return;
    }
    CHECK(objectRefs > 0 && object == objectLast);
    --objectRefs;
}

/* A portable item queued with a routine at the given address. */
static PVOID queueAt(PVOID routine)
{
    ULONG token;
    PVOID hold;

    if (!holdHook) return NULL;
    token = Wk600WorkLock();
    hold = holdHook(routine);
    Wk600WorkUnlock(token);
    return hold;
}

/* The routine has run: the worker drops the hold with no lock held. The
 * release keeps the driver reference the hold took and answers the driver
 * object; the backend's entry drops it after the stub's last instruction,
 * as here once the release has returned. */
static void runQueued(PVOID hold, PVOID driver)
{
    long refs = objectRefs;
    PVOID last;

    CHECK(!workLocked && entryHook == backendWorkEntry);
    if (!hold || !releaseHook) return;
    last = releaseHook(hold);
    CHECK(last == driver && objectRefs == refs);
    ObDereferenceObject(last);
}

PVOID Wk600NativeData(const char *name, int (*same)(const char *, const char *))
{
    return same(name, "MmUserProbeAddress") ? &dataToken : NULL;
}

/* Stand-ins for the supplement tables use the shared version facts. The
 * portable service implementations have their own tests in wdm600_test. */
static BOOLEAN NTAPI testNtDdi(ULONG version)
{
    return version <= WkXpNtDdiForWdm(0x600);
}

static BOOLEAN NTAPI testServicePack(ULONG version)
{
    return (version & 0xffff0000U) == WkXpNtDdiForWdm(0x600) &&
        ((version >> 8) & 0xff) <= WkXpFactsForWdm(0x600)->ServicePackMajor;
}

static NTSTATUS NTAPI testGetVersion(WK_XP_VERSION *version)
{
    return WkXpGetVersion(WkXpFactsForWdm(0x600), version);
}

static NTSTATUS NTAPI testVerifyVersion(WK_XP_VERSION_EX *wanted, ULONG types,
                                        WK_XP_CONDITIONS conditions)
{
    WK_XP_VERSION_EX current = { .Basic.Size = sizeof(current) };
    testGetVersion(&current.Basic);
    return WkXpVerifyVersion(&current, wanted, types, conditions);
}

static BOOLEAN NTAPI testPsVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    const WK_XP_VERSION_FACTS *facts = WkXpFactsForWdm(0x600);
    CHECK(!csd);
    *major = facts->Major;
    *minor = facts->Minor;
    *build = facts->Build;
    return 0;
}

static PVOID badPointerValue = (PVOID)(ULONG_PTR)0x7fff0000;
const WK_RTL_EXPORT Wk600Exports[] = {
    { "MmBadPointer", &badPointerValue },
    { "KeAreApcsDisabled", &supplementToken },
    { "RtlIsNtDdiVersionAvailable", (PVOID)testNtDdi },
    { "RtlIsServicePackVersionInstalled", (PVOID)testServicePack },
    { "IoTryQueueWorkItem", &supplementToken },
    { "IoQueueWorkItemEx", &supplementToken },
    { "IoSizeofWorkItem", &supplementToken },
    { "IoInitializeWorkItem", &supplementToken },
    { "IoUninitializeWorkItem", &supplementToken },
    { "KeGetCurrentProcessorNumberEx", &supplementToken },
    { "RtlGetVersion", &supplementToken },
    { NULL, NULL }
};

const WK_RTL_EXPORT Wk600VersionExports[] = {
    { "RtlGetVersion", (PVOID)testGetVersion },
    { "RtlVerifyVersionInfo", (PVOID)testVerifyVersion },
    { "PsGetVersion", (PVOID)testPsVersion },
    { NULL, NULL }
};

const WKPB_ENTRY Wk600SystemUsbd[] = {
    { "USBD_ParseDescriptors", &usbToken }
};
const unsigned long Wk600SystemUsbdCount = sizeof(Wk600SystemUsbd) / sizeof(Wk600SystemUsbd[0]);

static void writeLE(UCHAR *p, uint64_t value, unsigned width)
{
    unsigned i;
    for (i = 0; i < width; ++i) p[i] = (UCHAR)(value >> (8 * i));
}

static uint64_t read64(const UCHAR *p)
{
    uint64_t value = 0;
    unsigned i;
    for (i = 0; i < 8; ++i) value |= (uint64_t)p[i] << (8 * i);
    return value;
}

static void makeImage(const char *module, const char *name)
{
    UCHAR *opt = fixture + 0x58;
    UCHAR *section = opt + 0xf0;
    UCHAR *raw = fixture + 0x200;
    uint64_t base = UINT64_C(0x180000000);

    assert(strlen(module) < 0x20 && strlen(name) < 0x3e);
    memset(fixture, 0, sizeof(fixture));
    memcpy(fixture, "MZ", 2);
    writeLE(fixture + 0x3c, 0x40, 4);
    writeLE(fixture + 0x40, 0x4550, 4);
    writeLE(fixture + 0x44, 0x8664, 2);
    writeLE(fixture + 0x46, 1, 2);
    writeLE(fixture + 0x54, 0xf0, 2);
    writeLE(opt, 0x20b, 2);
    writeLE(opt + 16, ENTRY_RVA, 4);
    writeLE(opt + 24, base, 8);
    writeLE(opt + 32, 0x1000, 4);
    writeLE(opt + 36, 0x200, 4);
    writeLE(opt + 56, IMAGE_SIZE, 4);
    writeLE(opt + 60, 0x200, 4);
    writeLE(opt + 68, 1, 2);
    writeLE(opt + 108, 16, 4);
    writeLE(opt + 120, 0x1000, 4);
    writeLE(opt + 124, 40, 4);
    writeLE(opt + 152, 0x1100, 4);
    writeLE(opt + 156, 12, 4);
    memcpy(section, ".text", 5);
    writeLE(section + 8, 0x200, 4);
    writeLE(section + 12, 0x1000, 4);
    writeLE(section + 16, 0x200, 4);
    writeLE(section + 20, 0x200, 4);

    /* One named import using the IAT as the lookup table, and one DIR64. */
    writeLE(raw + 12, 0x1060, 4);
    writeLE(raw + 16, IAT_RVA, 4);
    strcpy((char *)raw + 0x60, module);
    writeLE(raw + 0x80, 0x10c0, 8);
    strcpy((char *)raw + 0xc2, name);
    writeLE(raw + 0x100, 0x1000, 4);
    writeLE(raw + 0x104, 12, 4);
    writeLE(raw + 0x108, 0xa140, 2);
    writeLE(raw + 0x140, base + ENTRY_RVA, 8);
}

static VOID NTAPI targetUnload(PDRIVER_OBJECT driver)
{
    WK600_STATE *state = driver->Extension;
    CHECK(state->Image && (allocations != 0 || state->InCarrier));
    if (deleteParameters) parametersPresent = imagePresent = 0;
    ++driver->Unloads;
}

static int entryQueues;
static PVOID entryHold;

NTSTATUS NTAPI Wk600TestEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK600_STATE *state = driver->Extension;
    ++targetCalls;
    assert(state && state->Image);
    CHECK(path == expectedPath);
    CHECK(handles == 0);
    CHECK(read64(state->Image + IAT_RVA) == (ULONG_PTR)expectedImport);
    CHECK(read64(state->Image + RELOC_SITE) == (ULONG_PTR)(state->Image + ENTRY_RVA));
    if (entryQueues) entryHold = queueAt(state->Image + ENTRY_RVA);
    if (NT_SUCCESS(targetStatus)) driver->DriverUnload = targetUnload;
    return targetStatus;
}

static PVOID resolve(unsigned level, const char *name)
{
    return kernelAddress(&level, "NTOSKRNL.EXE", name, 0);
}

static PVOID askAtRunTime(PVOID (NTAPI *lookup)(PUNICODE_STRING), const char *name)
{
    WCHAR wide[64];
    UNICODE_STRING query;
    size_t i;

    assert(strlen(name) < 64);
    for (i = 0; name[i]; ++i) wide[i] = (WCHAR)name[i];
    wide[i] = 0;
    RtlInitUnicodeString(&query, wide);
    return lookup(&query);
}

/* The adopted image's MmGetSystemRoutineAddress gives the work-item family the
 * answer of its static imports, on a kernel with IoSizeofWorkItem and without. */
static void workItemLookupCases(PVOID (NTAPI *lookup)(PUNICODE_STRING))
{
    static const char *const family[] = {
        "IoAllocateWorkItem", "IoQueueWorkItem", "IoFreeWorkItem", "IoSizeofWorkItem",
        "IoInitializeWorkItem", "IoUninitializeWorkItem", "IoQueueWorkItemEx",
        "IoTryQueueWorkItem"
    };
    unsigned i;
    PVOID found, bound;

    for (nativeWorkSize = 0; nativeWorkSize <= 1; ++nativeWorkSize) {
        for (i = 0; i < sizeof(family) / sizeof(family[0]); ++i) {
            found = askAtRunTime(lookup, family[i]);
            bound = resolve(0x600, family[i]);
            CHECK(found && found == bound);
            if (!found || found != bound)
                printf("  run-time %s differs from the static import (native size %d)\n",
                       family[i], nativeWorkSize);
        }
    }
    nativeWorkSize = 0;
    CHECK(askAtRunTime(lookup, "IoAllocateWorkItem") == &ntSupplementToken);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItem") == &ntSupplementToken);
    CHECK(askAtRunTime(lookup, "IoFreeWorkItem") == &ntSupplementToken);
    CHECK(askAtRunTime(lookup, "IoSizeofWorkItem") == &supplementToken);
    CHECK(askAtRunTime(lookup, "IoInitializeWorkItem") == &supplementToken);
    CHECK(askAtRunTime(lookup, "IoUninitializeWorkItem") == &supplementToken);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItemEx") == &supplementToken);
    CHECK(askAtRunTime(lookup, "IoTryQueueWorkItem") == &supplementToken);
    nativeWorkSize = 1;
    CHECK(askAtRunTime(lookup, "IoAllocateWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoFreeWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoSizeofWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoInitializeWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoUninitializeWorkItem") == &nativeToken);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItemEx") == &nativeToken);
    nativeWorkSize = 0;
}

static void resolverCases(void)
{
    typedef BOOLEAN (NTAPI *WDM_QUERY)(UCHAR, UCHAR);
    typedef BOOLEAN (NTAPI *DDI_QUERY)(ULONG);
    typedef NTSTATUS (NTAPI *GET_VERSION)(WK_XP_VERSION *);
    typedef NTSTATUS (NTAPI *VERIFY_VERSION)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    typedef BOOLEAN (NTAPI *PS_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
    WK_XP_VERSION_EX reply = { .Basic.Size = sizeof(reply) };
    WK_XP_CONDITIONS equalMajorMinor = WkXpSetCondition(WkXpSetCondition(0, 2, 1), 1, 1);
    ULONG major, minor, build;
    unsigned level = 0x600;
    unsigned calls;
    UNICODE_STRING query;
    PVOID (NTAPI *lookup)(PUNICODE_STRING);
    WDM_QUERY wdm;
    DDI_QUERY ddi, sp;
    GET_VERSION get;
    VERIFY_VERSION verify;
    PS_VERSION ps;

    CHECK(resolve(0x600, "KeAreApcsDisabled") == &nativeToken);
    CHECK(resolve(0x600, "IoAllocateWorkItem") == &ntSupplementToken);
    CHECK(resolve(0x600, "IoQueueWorkItem") == &ntSupplementToken);
    CHECK(resolve(0x600, "IoFreeWorkItem") == &ntSupplementToken);
    CHECK(resolve(0x600, "IoQueueWorkItemEx") == &supplementToken);
    CHECK(resolve(0x120, "IoAllocateWorkItem") == &nativeToken);
    CHECK(resolve(0x120, "IoQueueWorkItem") == &nativeToken);
    CHECK(resolve(0x120, "IoFreeWorkItem") == &nativeToken);
    nativeWorkSize = 1;
    CHECK(resolve(0x600, "IoAllocateWorkItem") == &nativeToken);
    CHECK(resolve(0x600, "IoQueueWorkItem") == &nativeToken);
    CHECK(resolve(0x600, "IoFreeWorkItem") == &nativeToken);
    CHECK(resolve(0x600, "IoSizeofWorkItem") == &nativeToken);
    CHECK(resolve(0x600, "IoQueueWorkItemEx") == &nativeToken);
    nativeWorkSize = 0;
    CHECK(resolve(0x600, "IoTryQueueWorkItem") == &supplementToken);
    CHECK(resolve(0x120, "IoTryQueueWorkItem") == NULL);
    /* a Windows 7 name XP lacks (the Realtek RTL8157 image imports it) is supplied at 6.00 only */
    CHECK(resolve(0x600, "KeGetCurrentProcessorNumberEx") == &supplementToken);
    CHECK(resolve(0x120, "KeGetCurrentProcessorNumberEx") == NULL);
    /* the NT backend's form beats the portable table but not the system's */
    CHECK(resolve(0x600, "IoConnectInterruptEx") == &ntSupplementToken);
    CHECK(resolve(0x120, "IoConnectInterruptEx") == NULL);
    CHECK(kernelAddress(&level, "HAL.DLL", "KeQueryPerformanceCounter", 0) == &nativeToken);
    CHECK(kernelAddress(&level, "other.sys", "KeAreApcsDisabled", 0) == NULL);
    CHECK(kernelAddress(&level, "ntoskrnl.exe", NULL, 7) == NULL);
    calls = systemCalls;
    CHECK(resolve(0x600, "MmUserProbeAddress") == &dataToken);
    CHECK(resolve(0x600, "AUnsafeLookup") == NULL && systemCalls == calls);

    CHECK(resolve(0x120, "IoIsWdmVersionAvailable") == &nativeToken);
    CHECK(resolve(0x120, "RtlGetVersion") == &nativeToken);
    calls = systemCalls;
    wdm = (WDM_QUERY)resolve(0x600, "IoIsWdmVersionAvailable");
    ddi = (DDI_QUERY)resolve(0x600, "RtlIsNtDdiVersionAvailable");
    sp = (DDI_QUERY)resolve(0x600, "RtlIsServicePackVersionInstalled");
    get = (GET_VERSION)resolve(0x600, "RtlGetVersion");
    verify = (VERIFY_VERSION)resolve(0x600, "RtlVerifyVersionInfo");
    ps = (PS_VERSION)resolve(0x600, "PsGetVersion");
    CHECK(systemCalls == calls);
    CHECK(wdm == ioIsWdmVersionAvailable && ddi == testNtDdi && sp == testServicePack);
    CHECK(get == testGetVersion && verify == testVerifyVersion && ps == testPsVersion);
    lookup = (PVOID (NTAPI *)(PUNICODE_STRING))resolve(0x600, "MmGetSystemRoutineAddress");
    CHECK(lookup == Wk600GetRoutine600);
    RtlInitUnicodeString(&query, L"PsGetVersion");
    CHECK(lookup && lookup(&query) == (PVOID)ps);
    RtlInitUnicodeString(&query, L"KeAreApcsDisabled");
    CHECK(lookup && lookup(&query) == &nativeToken);
    if (lookup) workItemLookupCases(lookup);
    if (wdm == ioIsWdmVersionAvailable)
        CHECK(wdm(1, 0x20) && wdm(6, 0) && !wdm(6, 1) && !wdm(7, 0));
    if (ddi == testNtDdi) CHECK(ddi(0x06010000) && !ddi(0x06020000));
    if (sp == testServicePack) CHECK(sp(0x06010100) && !sp(0x06010200));
    if (get == testGetVersion) {
        CHECK(get(&reply.Basic) == STATUS_SUCCESS);
        CHECK(reply.Basic.Major == 6 && reply.Basic.Minor == 1 && reply.Basic.Build == 7601);
        CHECK(reply.ServicePackMajor == 1);
        if (verify == testVerifyVersion) {
            CHECK(verify(&reply, 3, equalMajorMinor) == STATUS_SUCCESS);
            reply.Basic.Minor = 2;
            CHECK(verify(&reply, 3, equalMajorMinor) == (NTSTATUS)0xc0000059U);
        }
    }
    if (ps == testPsVersion) {
        CHECK(!ps(&major, &minor, &build, NULL));
        CHECK(major == 6 && minor == 1 && build == 7601);
    }
}

static void registryCases(void)
{
    CHECK(readLevel() == 0x600 && fallbackOpens == 0);
    option = 0;
    CHECK(readLevel() == 0x120);
    fallbackPresent = 1;
    option = 1;
    CHECK(readLevel() == 0x120);
    option = 3;
    CHECK(readLevel() == 0x120);
    option = 2;
    optionType = REG_SZ;
    CHECK(readLevel() == 0x120);
    optionType = REG_DWORD;
    optionSize = 2;
    CHECK(readLevel() == 0x120);
    optionSize = 8;
    CHECK(readLevel() == 0x120);
    CHECK(fallbackOpens == 0 && strstr(logText, "WdmApproximate not understood"));
    optionSize = sizeof(option);
    optionPresent = 0;
    CHECK(readLevel() == 0x600 && fallbackOpens == 1);
    optionPresent = 1;
    optionKeyPresent = 0;
    CHECK(readLevel() == 0x600 && fallbackOpens == 2);
    fallbackPresent = 0;
    CHECK(readLevel() == 0x120 && fallbackOpens == 3);
    optionKeyPresent = 1;
    CHECK(handles == 0);
}

static void loadCases(void)
{
    DRIVER_OBJECT first = { 0 }, second = { 0 }, refused = { 0 }, failed = { 0 }, usb = { 0 };
    WK600_STATE *firstState, *secondState;
    unsigned opens, entries, setters, clears;

    makeImage("NTOSKRNL.EXE", "IoTryQueueWorkItem");
    expectedImport = &supplementToken;
    CHECK(DriverEntry(&first, expectedPath) == STATUS_SUCCESS);
    CHECK(backendLookup && backendLookup("KeAreApcsDisabled") == &nativeToken);
    CHECK(first.DriverUnload == unloadTarget && targetCalls == 1 && allocations == 1);
    firstState = first.Extension;

    option = 1;
    setters = setLookupCalls;
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(strstr(logText, "IoTryQueueWorkItem") != NULL);
    CHECK(!refused.Extension && targetCalls == 1 && allocations == 1);

    makeImage("ntoskrnl.exe", "RtlGetVersion");
    expectedImport = &nativeToken;
    CHECK(DriverEntry(&second, expectedPath) == STATUS_SUCCESS);
    CHECK(setLookupCalls == setters && targetCalls == 2 && allocations == 2);
    secondState = second.Extension;
    assert(firstState && secondState && first.DriverUnload && second.DriverUnload);
    CHECK(firstState != secondState && firstState->Image != secondState->Image);
    first.DriverUnload(&first);
    CHECK(first.Unloads == 1 && !firstState->Image);
    CHECK(second.Unloads == 0 && secondState->Image && allocations == 1);
    /* the backend's cache serves the 6.00 images alone: the 1.20 one does not keep it */
    CHECK(clearLookupCalls == 1 && !backendLookup);
    second.DriverUnload(&second);
    CHECK(second.Unloads == 1 && !secondState->Image && allocations == 0);
    CHECK(clearLookupCalls == 1 && !backendLookup);

    makeImage("usbd.sys", "USBD_ParseDescriptors");
    expectedImport = &usbToken;
    CHECK(DriverEntry(&usb, expectedPath) == STATUS_SUCCESS);
    if (usb.DriverUnload) usb.DriverUnload(&usb);
    CHECK(usb.Unloads == 1 && allocations == 0);

    option = 2;
    entries = targetCalls;
    makeImage("ntoskrnl.exe", "IoDefinitelyMissing");
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(strstr(logText, "IoDefinitelyMissing") && targetCalls == entries);
    CHECK(!refused.Extension && allocations == 0);

    makeImage("ntoskrnl.exe", "KeAreApcsDisabled");
    expectedImport = &nativeToken;
    targetStatus = STATUS_UNSUCCESSFUL;
    clears = clearLookupCalls;
    CHECK(DriverEntry(&failed, expectedPath) == STATUS_UNSUCCESSFUL);
    CHECK(targetCalls == entries + 1 && allocations == 0 && !failed.DriverUnload);
    CHECK(failed.Extension && !((WK600_STATE *)failed.Extension)->Image);
    /* a failed 6.00 load with no item queued lets the backend go at once */
    CHECK(clearLookupCalls == clears + 1 && !backendLookup);
    targetStatus = STATUS_SUCCESS;

    opens = fileOpens;
    targetFile = L"..\\adopted.sys";
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(fileOpens == opens && !allocations && !handles);

    free(first.Extension);
    free(second.Extension);
    free(failed.Extension);
    free(usb.Extension);
}

/* An image stays mapped, and the backend's cache with it, until the last
 * portable item whose routine lies in it has run (record 0088). */
static void drainCases(void)
{
    DRIVER_OBJECT kept = { 0 }, other = { 0 }, failed = { 0 }, lone = { 0 };
    WK600_STATE *loneState;
    WK600_STATE *keptState, *otherState, *failedState;
    PVOID hold, again;
    unsigned clears;

    option = 2;
    targetFile = L"adopted.sys";
    targetStatus = STATUS_SUCCESS;
    makeImage("ntoskrnl.exe", "KeAreApcsDisabled");
    expectedImport = &nativeToken;
    clears = clearLookupCalls;
    CHECK(DriverEntry(&kept, expectedPath) == STATUS_SUCCESS);
    CHECK(DriverEntry(&other, expectedPath) == STATUS_SUCCESS);
    CHECK(allocations == 2 && backendLookup && holdHook && releaseHook);
    keptState = kept.Extension;
    otherState = other.Extension;
    assert(keptState && otherState && kept.DriverUnload && other.DriverUnload);

    /* a routine outside both images holds only the list's head, the image
     * loaded last */
    hold = queueAt(&nativeToken);
    CHECK(hold == otherState && objectRefs == 1 && objectLast == &other);
    CHECK(otherState->Holds == 1 && !keptState->Holds);
    runQueued(hold, &other);
    CHECK(!objectRefs && !otherState->Holds && otherState->Image && keptState->Image);
    hold = queueAt(keptState->Image + ENTRY_RVA);
    CHECK(hold != NULL && objectRefs == 1 && objectLast == &kept);
    other.DriverUnload(&other);
    CHECK(other.Unloads == 1 && !otherState->Image && allocations == 1);
    CHECK(clearLookupCalls == clears && backendLookup);
    kept.DriverUnload(&kept);
    CHECK(kept.Unloads == 1 && keptState->Image && allocations == 1);
    CHECK(clearLookupCalls == clears && backendLookup);
    /* the routine queues its item again: the image waits for that run too */
    again = keptState->Image ? queueAt(keptState->Image + ENTRY_RVA) : NULL;
    CHECK(again != NULL && again == hold && objectRefs == 2);
    runQueued(hold, &kept);
    CHECK(keptState->Image && allocations == 1 && clearLookupCalls == clears && objectRefs == 1);
    runQueued(again, &kept);
    CHECK(!keptState->Image && allocations == 0 && objectRefs == 0);
    CHECK(clearLookupCalls == clears + 1 && !backendLookup);

    /* a routine outside every adopted image (another driver's, on another
     * driver's device): with no image listed the item is refused; with one,
     * that image holds the stub until it has run, past the last unload */
    idleLock = 1;
    CHECK(!queueAt(&nativeToken) && objectRefs == 0);
    idleLock = 0;
    clears = clearLookupCalls;
    CHECK(DriverEntry(&lone, expectedPath) == STATUS_SUCCESS);
    loneState = lone.Extension;
    assert(loneState && lone.DriverUnload);
    hold = queueAt(&nativeToken);
    CHECK(hold == loneState && objectRefs == 1 && objectLast == &lone);
    lone.DriverUnload(&lone);
    CHECK(lone.Unloads == 1 && loneState->Image && allocations == 1 && backendLookup);
    runQueued(hold, &lone);
    CHECK(!loneState->Image && allocations == 0 && objectRefs == 0);
    CHECK(clearLookupCalls == clears + 1 && !backendLookup);

    /* a DriverEntry that queued an item and failed: the image waits for it */
    targetStatus = STATUS_UNSUCCESSFUL;
    entryQueues = 1;
    entryHold = NULL;
    clears = clearLookupCalls;
    CHECK(DriverEntry(&failed, expectedPath) == STATUS_UNSUCCESSFUL);
    failedState = failed.Extension;
    CHECK(entryHold != NULL && failedState && failedState->Image && allocations == 1);
    CHECK(objectRefs == 1 && objectLast == &failed);
    CHECK(clearLookupCalls == clears && backendLookup);
    runQueued(entryHold, &failed);
    CHECK(failedState && !failedState->Image && allocations == 0 && objectRefs == 0);
    CHECK(clearLookupCalls == clears + 1 && !backendLookup);
    entryQueues = 0;
    targetStatus = STATUS_SUCCESS;

    free(kept.Extension);
    free(other.Extension);
    free(failed.Extension);
    free(lone.Extension);
}

static void restoreImageCases(void)
{
    WCHAR longName[WK_STUB_NAME_BYTES / sizeof(WCHAR) + 1];
    DRIVER_OBJECT bounded = { 0 }, refused = { 0 };
    unsigned i, opens;

    puts("unload_preserves_the_adopted_image_registry_value");
    option = 1;
    makeImage("ntoskrnl.exe", "RtlGetVersion");
    expectedImport = &nativeToken;
    for (i = 0; i < 5; ++i) {
        DRIVER_OBJECT driver = { 0 };
        targetFile = originalFile;
        parametersPresent = imagePresent = 1;
        creates = writes = 0;
        deleteParameters = (i == 1 || i == 4);
        failCreate = (i == 4);
        CHECK(DriverEntry(&driver, expectedPath) == STATUS_SUCCESS);
        if (i == 2) imagePresent = 0;
        if (i == 3) targetFile = L"other.sys";
        logText[0] = 0;
        driver.DriverUnload(&driver);
        CHECK(driver.Unloads == 1 && !allocations && !handles);
        /* i == 3: a value rewritten since the load is kept, not reverted */
        CHECK(creates == (i != 0 && i != 3));
        CHECK(writes == (i == 1 || i == 2));
        if (writes) {
            CHECK(parametersPresent && imagePresent && !memcmp(writtenImage, originalFile, sizeof(originalFile)));
            CHECK(strstr(logText, "restored Parameters") != NULL);
        } else if (failCreate) {
            CHECK(strstr(logText, "could not restore Parameters") != NULL);
        } else {
            CHECK(!logText[0]);
        }
        free(driver.Extension);
    }

    for (i = 0; i < sizeof(longName) / sizeof(longName[0]) - 2; ++i) longName[i] = L'a';
    longName[i] = 0;
    targetFile = longName;
    parametersPresent = imagePresent = 1;
    failCreate = creates = writes = 0;
    deleteParameters = 1;
    CHECK(DriverEntry(&bounded, expectedPath) == STATUS_SUCCESS);
    bounded.DriverUnload(&bounded);
    CHECK(writes == 1 && !memcmp(writtenImage, longName, sizeof(writtenImage)));
    free(bounded.Extension);

    longName[i] = L'a';
    longName[i + 1] = 0;
    targetFile = longName;
    /* the value is present, so only the name's length refuses it */
    parametersPresent = imagePresent = 1;
    deleteParameters = 0;
    opens = fileOpens;
    CHECK(!NT_SUCCESS(DriverEntry(&refused, expectedPath)));
    CHECK(fileOpens == opens && !refused.Extension && !allocations && !handles);
}

/* makeImage()'s fixture as Microsoft's x64 KMDF files are made: .text executable, one function at
 * the entry (push rbx; sub rsp, 20h; nop; nop; add rsp, 20h; pop rbx; ret) with a version 2
 * record whose epilog code describes its epilog at the end (record 0127, section 2). */
#define CAR_FUNCTION_END 0x118e
static void makeCarrierImage(const char *module, const char *name, int version)
{
    static const UCHAR code[] = { 0x40, 0x53, 0x48, 0x83, 0xec, 0x20, 0x90, 0x90, 0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3 };
    UCHAR *opt = fixture + 0x58, *raw = fixture + 0x200;
    makeImage(module, name);
    writeLE(opt + 0xf0 + 36, 0x60000020, 4);            /* .text: code, execute, read */
    memcpy(raw + 0x180, code, sizeof(code));
    /* the record at 0x1190: version, prologue 6, 3 codes; S = 2 at the end, ALLOC_SMALL 20h, PUSH rbx */
    raw[0x190] = (UCHAR)version; raw[0x191] = 6; raw[0x192] = version == 2 ? 3 : 2; raw[0x193] = 0;
    if (version == 2) {
        static const UCHAR codes[] = { 2, 0x16, 6, 0x32, 2, 0x30 };
        memcpy(raw + 0x194, codes, sizeof(codes));
    } else {
        static const UCHAR codes[] = { 6, 0x32, 2, 0x30 };
        memcpy(raw + 0x194, codes, sizeof(codes));
    }
    writeLE(raw + 0x1a0, ENTRY_RVA, 4);
    writeLE(raw + 0x1a4, CAR_FUNCTION_END, 4);
    writeLE(raw + 0x1a8, 0x1190, 4);
    writeLE(opt + 112 + 24, 0x11a0, 4);
    writeLE(opt + 112 + 28, 12, 4);
}

static void carReset(void)
{
    carConsoleLength = 0;
    carConsole[0] = 0;
}

/* On NT 5.2 an adopted image with a version 2 unwind record runs in a carrier, every other in pool;
 * Vista keeps the pool (record 0127, section 4.1). */
static void carrierCases(void)
{
    DRIVER_OBJECT adopted = { 0 }, vista = { 0 }, refused = { 0 }, failed = { 0 }, plain = { 0 }, held = { 0 };
    WK600_STATE *state;
    unsigned loads;
    ULONG unw;

    option = 2;
    targetFile = L"adopted.sys";
    targetStatus = STATUS_SUCCESS;
    expectedImport = &nativeToken;
    parametersPresent = imagePresent = 1;
    deleteParameters = 0;

    /* Vista: the pool, no carrier (and record 0088's binder, which refuses version 2 there). */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 2);
    carVersion = 0x600;
    CHECK(DriverEntry(&vista, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD && !carLoads);
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 1);
    carVersion = 0x600;
    loads = carLoads;
    carReset();
    CHECK(DriverEntry(&vista, expectedPath) == STATUS_SUCCESS);
    state = vista.Extension;
    CHECK(state && !state->InCarrier && carLoads == loads && allocations == 1 && !carConsoleLength);
    if (vista.DriverUnload) vista.DriverUnload(&vista);
    CHECK(allocations == 0);

    /* 5.2: the carrier with the translated table, the image bound at its base. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 2);
    carVersion = 0x502;
    carReset();
    CHECK(DriverEntry(&adopted, expectedPath) == STATUS_SUCCESS);
    state = adopted.Extension;
    assert(state);
    CHECK(state->InCarrier && state->Image == carMapped && carLoads == loads + 1 && carRefs == 1);
    /* One pool block stays: the image's own headers. */
    CHECK(allocations == 1 && state->Headers && state->HeaderSize == 0x200 && !memcmp(state->Headers, fixture, 0x200));
    CHECK(handles == 0 && carKeyExists && carFile && adopted.DriverUnload == unloadTarget);
    CHECK(carSaid("WKS600: unwind table status=00000000 translated=00000001 entries=00000001 size=00000014\n"));
    CHECK(carSaid("WKS600: carrier plan status=00000000 image=00004000\n"));
    CHECK(carSaid("WKS600: carrier load status=00000000\n") && carSaid("WKS600: carrier unwind lookup ok\n"));
    /* The exception directory names the WKUNW section, its record version 1 without the epilog code. */
    unw = state->Carrier.Plan.UnwRva;
    CHECK(unw == 0x3000 && carTableRva == unw && carTableSize == 12 && state->Carrier.Plan.UnwSize == 0x14);
    CHECK(read64(carMapped + unw) == ((uint64_t)CAR_FUNCTION_END << 32 | ENTRY_RVA));
    CHECK((read64(carMapped + unw + 8) & 0xffffffffU) == unw + 12);
    CHECK(carMapped[unw + 12] == 1 && carMapped[unw + 13] == 6 && carMapped[unw + 14] == 2 && carMapped[unw + 16] == 6);
    CHECK(!memcmp(carMapped + ENTRY_RVA, fixture + 0x380, 14));       /* the vendor's bytes, unchanged */
    adopted.DriverUnload(&adopted);
    CHECK(adopted.Unloads == 1 && !state->Image && !state->InCarrier && carUnloads == 1);
    CHECK(!carMapped && !carRefs && !carKeyExists && !carFile && carKeyDeletes == 1 && carFileDeletes == 1);
    CHECK(carSaid("WKS600: carrier unload status=00000000\n"));

    /* A version 1 table on 5.2: the pool, as before the carrier came in; nothing of a carrier is
     * written or said. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 1);
    carReset();
    loads = carLoads;
    CHECK(DriverEntry(&plain, expectedPath) == STATUS_SUCCESS);
    state = plain.Extension;
    CHECK(state && !state->InCarrier && carLoads == loads && allocations == 1 && !carConsoleLength);
    CHECK(!carMapped && !carKeyExists && !carFile);
    if (plain.DriverUnload) plain.DriverUnload(&plain);
    CHECK(allocations == 0);
    /* A version 1 table with a handler on 5.2: record 0088's refusal in the binder, unchanged. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 1);
    fixture[0x200 + 0x190] = 1 | 1 << 3;                    /* UNW_FLAG_EHANDLER */
    writeLE(fixture + 0x200 + 0x198, ENTRY_RVA, 4);         /* its handler RVA after the two slots */
    carReset();
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(carLoads == loads && !carConsoleLength && allocations == 0 && handles == 0);
    CHECK(!refused.Extension);
    loads = carLoads;

    /* An epilog the 5.2 scan does not take: refused before any carrier is written. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 2);
    fixture[0x200 + 0x18c] = 0x5e;                          /* pop rsi where rbx was pushed */
    carReset();
    loads = carLoads;
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(carLoads == loads && !carFile && !carKeyExists && allocations == 0 && handles == 0);
    CHECK(carSaid("WKS600: unwind table status=00000005"));

    /* The code check refuses (.text not executable): the carrier goes again. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 2);
    writeLE(fixture + 0x58 + 0xf0 + 36, 0x40000020, 4);
    carReset();
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(carLoads == loads + 1 && !carMapped && !carFile && !carKeyExists && allocations == 0 && handles == 0);
    CHECK(carSaid("WKS600: carrier code check refused status=00000005\n"));

    /* The system's function table does not answer: refused, the carrier goes. */
    makeCarrierImage("ntoskrnl.exe", "KeAreApcsDisabled", 2);
    carLookupFails = 1;
    carReset();
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!carMapped && !carFile && !carKeyExists && allocations == 0 && carSaid("WKS600: carrier unwind lookup failed\n"));
    carLookupFails = 0;
    /* A short successful write is incomplete. No service key or load follows it. */
    {
        unsigned fileDeletes = carFileDeletes, keyDeletes = carKeyDeletes;
        loads = carLoads;
        carShortWrite = 1;
        CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
        carShortWrite = 0;
        CHECK(carLoads == loads && carFileDeletes == fileDeletes + 1 && carKeyDeletes == keyDeletes);
        CHECK(!carFile && !carKeyExists && !allocations && !handles && !refused.Extension);
    }
    /* A failure after the ownership mark and ImagePath deletes the partial key and file. */
    {
        unsigned fileDeletes = carFileDeletes, keyDeletes = carKeyDeletes;
        carFailKeyAfter = 2;
        CHECK(DriverEntry(&refused, expectedPath) == STATUS_UNSUCCESSFUL);
        carFailKeyAfter = 0;
        CHECK(carLoads == loads && carFileDeletes == fileDeletes + 1 && carKeyDeletes == keyDeletes + 1);
        CHECK(!carFile && !carKeyExists && !carKeyValues && !allocations && !handles && !refused.Extension);
    }
    /* If rollback itself fails, a partial object without ownership proof
     * is left in place and a later start refuses to reuse it. */
    carShortWrite = carFileDeleteFails = 1;
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_DRIVER_UNABLE_TO_LOAD);
    carShortWrite = carFileDeleteFails = 0;
    CHECK(carFile && carFileSize == 1 && !carKeyExists && carLoads == loads && !allocations && !handles);
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(carFile && carFileSize == 1 && carLoads == loads && !allocations && !handles);
    free(carFile);
    carFile = NULL;
    carFileSize = 0;

    carFailKeyAfter = 2;
    carKeyDeleteFails = 1;
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_UNSUCCESSFUL);
    carFailKeyAfter = 0;
    carKeyDeleteFails = 0;
    CHECK(!carFile && carKeyExists && carKeyValues == 2 && carLoads == loads && !allocations && !handles);
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(!carFile && carKeyExists && carKeyValues == 2 && carLoads == loads && !allocations && !handles);
    carKeyExists = 0;   /* restart discards the volatile key */
    carKeyValues = 0;

    /* The load fails: nothing stays. */
    carLoadFails = 1;
    CHECK(DriverEntry(&refused, expectedPath) == STATUS_UNSUCCESSFUL);
    CHECK(!carMapped && !carFile && !carKeyExists && allocations == 0 && handles == 0);
    carLoadFails = 0;
    CHECK(!refused.Extension);

    /* The adopted DriverEntry fails: its carrier goes. */
    targetStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&failed, expectedPath) == STATUS_UNSUCCESSFUL);
    CHECK(!carMapped && !carFile && !carKeyExists && allocations == 0);
    CHECK(failed.Extension && !((WK600_STATE *)failed.Extension)->Image);
    targetStatus = STATUS_SUCCESS;

    /* A work item still queued at the unload keeps the carrier until it has run. */
    CHECK(DriverEntry(&held, expectedPath) == STATUS_SUCCESS);
    state = held.Extension;
    assert(state && held.DriverUnload);
    {
        PVOID hold = queueAt(state->Image + ENTRY_RVA);
        unsigned unloads = carUnloads;
        CHECK(hold == state && objectRefs == 1);
        held.DriverUnload(&held);
        CHECK(held.Unloads == 1 && state->Image && carMapped && carUnloads == unloads);
        runQueued(hold, &held);
        CHECK(!state->Image && !carMapped && carUnloads == unloads + 1 && !carFile && !carKeyExists);
    }

    carVersion = 0x600;
    free(vista.Extension);
    free(adopted.Extension);
    free(plain.Extension);
    free(failed.Extension);
    free(held.Extension);
}

int main(void)
{
    UNICODE_STRING path;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Adopted");
    expectedPath = &path;
    registryCases();
    resolverCases();
    loadCases();
    drainCases();
    restoreImageCases();
    carrierCases();
    CHECK(missingAddress("MmBadPointer") == &badPointerValue);
    printf("wks600stub_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
