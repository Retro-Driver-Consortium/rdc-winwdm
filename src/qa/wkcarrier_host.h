/* Shared PE fixture and fake system services for the x64 carrier tests.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKCARRIER_HOST_H
#define WINWDM_WKCARRIER_HOST_H

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "../kernel/wkcarload.h"

#define OBJ_KERNEL_HANDLE 0x200
#define GENERIC_READ 0x80000000UL
#define FILE_NON_DIRECTORY_FILE 0x40
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xc000036b)

/* Carrier declarations from WDK 7.1 wdm.h and ntddk.h (design record 0121). */
/* The names of the carrier path (design record 0121), WDK 7.1 wdm.h and ntddk.h forms. */
typedef uint64_t ULONG64, *PULONG64;
#define DELETE 0x00010000L
#define GENERIC_WRITE 0x40000000UL
#define REG_OPTION_VOLATILE 0x00000001
#define FileDispositionInformation ((FILE_INFORMATION_CLASS)13)
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xc000010e)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003a)
#define FILE_CREATE 0x00000002
#define FILE_WRITE_THROUGH 0x00000002
#define REG_CREATED_NEW_KEY 1
#define REG_OPENED_EXISTING_KEY 2
typedef struct { BOOLEAN DeleteFile; } FILE_DISPOSITION_INFORMATION;
typedef struct { LARGE_INTEGER EndOfFile; } FILE_END_OF_FILE_INFORMATION;
#define FileEndOfFileInformation ((FILE_INFORMATION_CLASS)20)
NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, ULONG index, PUNICODE_STRING cls,
    ULONG options, PULONG disposition);
NTSTATUS ZwDeleteKey(HANDLE key);
NTSTATUS ZwLoadDriver(PUNICODE_STRING key);
NTSTATUS ZwUnloadDriver(PUNICODE_STRING key);
NTSTATUS ZwWriteFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key);
NTSTATUS ZwSetInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind);
#define STATUS_CANNOT_DELETE ((NTSTATUS)0xc0000121)

static unsigned checks, failures;
static ULONG testPoolTag;
#define CHECK(x) do { ++checks; if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

#define VENDOR_BYTES 0xE00
#define VENDOR_IMAGE 0x6000

static void w16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void w32(unsigned char *p, unsigned long v) { w16(p, (unsigned)(v & 0xFFFF)); w16(p + 2, (unsigned)(v >> 16)); }
static void w64(unsigned char *p, uint64_t v) { w32(p, (unsigned long)v); w32(p + 4, (unsigned long)(v >> 32)); }
static unsigned long r32(const unsigned char *p) { return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24; }
static unsigned r16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static uint64_t r64(const unsigned char *p) { return r32(p) | (uint64_t)r32(p + 4) << 32; }

/* ---- the vendor fixture: a PE32+ driver with imports, a relocation, unwind data with a handler ---- */

static unsigned char vendorFile[VENDOR_BYTES];

static void vendorSection(unsigned index, const char *name, unsigned long va, unsigned long raw, unsigned long ptr,
                          unsigned long flags)
{
    unsigned char *sec = vendorFile + 0x58 + 0xF0 + 40 * index;
    memcpy(sec, name, strlen(name));
    w32(sec + 8, 0x200);
    w32(sec + 12, va);
    w32(sec + 16, raw);
    w32(sec + 20, ptr);
    w32(sec + 36, flags);
}

/* Sections: .text 0x1000, .rdata 0x2000 (imports), .pdata 0x3000, INIT 0x4000, .reloc 0x5000. */
static void makeVendor(const char *moduleName, const char *importName)
{
    unsigned char *opt = vendorFile + 0x58, *rdata = vendorFile + 0x600, *pdata = vendorFile + 0x800;
    unsigned char *reloc = vendorFile + 0xC00, *text = vendorFile + 0x400;

    memset(vendorFile, 0, sizeof(vendorFile));
    vendorFile[0] = 'M'; vendorFile[1] = 'Z';
    w32(vendorFile + 0x3C, 0x40);
    w32(vendorFile + 0x40, 0x4550);
    w16(vendorFile + 0x44, 0x8664);
    w16(vendorFile + 0x46, 5);
    w32(vendorFile + 0x48, 0x5EED5EED);                 /* time stamp */
    w16(vendorFile + 0x54, 0xF0);
    w16(vendorFile + 0x56, 0x22);
    w16(opt, 0x20B);
    w32(opt + 16, 0x1000);                              /* entry */
    w64(opt + 24, 0x10000);                             /* preferred base */
    w32(opt + 32, 0x1000);
    w32(opt + 36, 0x200);
    w32(opt + 56, VENDOR_IMAGE);
    w32(opt + 60, 0x400);
    w32(opt + 64, 0xC0FFEE);                            /* checksum */
    w32(opt + 108, 16);
    w32(opt + 112 + 8, 0x2000); w32(opt + 112 + 12, 60);        /* imports */
    w32(opt + 112 + 24, 0x3000); w32(opt + 112 + 28, 12);       /* exceptions */
    w32(opt + 112 + 40, 0x5000); w32(opt + 112 + 44, 12);       /* relocations */
    vendorSection(0, ".text", 0x1000, 0x200, 0x400, 0x60000020);
    vendorSection(1, ".rdata", 0x2000, 0x200, 0x600, 0x40000040);
    vendorSection(2, ".pdata", 0x3000, 0x200, 0x800, 0x40000040);
    vendorSection(3, "INIT", 0x4000, 0x200, 0xA00, 0xE2000020);
    vendorSection(4, ".reloc", 0x5000, 0x200, 0xC00, 0x42000040);
    w64(text + 0x100, 0x10000 + 0x1080);                /* a pointer the relocation moves */
    /* imports: the test module (lookup 0x2080, IAT 0x2060), ntoskrnl.exe (lookup 0x2090, IAT 0x2070) */
    w32(rdata, 0x2080); w32(rdata + 12, 0x20C0); w32(rdata + 16, 0x2060);
    w32(rdata + 20, 0x2090); w32(rdata + 32, 0x20D0); w32(rdata + 36, 0x2070);
    w64(rdata + 0x80, 0x2100);
    w64(rdata + 0x90, 0x2150);
    strcpy((char *)rdata + 0xC0, moduleName);
    strcpy((char *)rdata + 0xD0, "ntoskrnl.exe");
    strcpy((char *)rdata + 0x102, importName);
    strcpy((char *)rdata + 0x152, "KernelTest");
    /* one RUNTIME_FUNCTION, its UNWIND_INFO with an exception handler (UNW_FLAG_EHANDLER) */
    w32(pdata, 0x1000); w32(pdata + 4, 0x1040); w32(pdata + 8, 0x3010);
    pdata[0x10] = 0x01 | 1 << 3;
    w32(pdata + 0x14, 0x1050);                          /* handler RVA, no unwind codes */
    w32(reloc, 0x1000); w32(reloc + 4, 12); w16(reloc + 8, 0xA100);
    vendorFile[0xA00] = 0xCC;                           /* INIT bytes */
}


static DRIVER_OBJECT carrierDriver;
static UNICODE_STRING registryPath;
static int serviceKey, parametersKey, vendorHandle, carrierHandle, createdKey, openedKey;
static unsigned allocations, handles, loads, unloads, keyDeletes, fileDeletes, lookups;
static int loadFails, unloadFails, sizeSkew, lookupFails, keyValues, loadNoMap, queryFails;
/* The fake registry's carrier key and the fake file system's carrier file. keyForeign: another
 * driver's key (its own ImagePath, no mark); keyPathOnly: a key with the carrier's ImagePath and
 * no mark. */
static int keyExists, keyForeign, keyHasPath, keyMarked, keyPathOnly, fileForeign, writeFails, setValueFails;
/* The fake object manager: the carrier's driver object is named while loaded; references and
 * another holder keep its image mapped after an unload. loadLeaves: a load that fails with the
 * image loaded. */
static int carrierNamed, otherHolds, loadLeaves, loadAlters, keyObjectName, lookupFailsAfterLoad, foreignAfterLoad;
static int keyTypeFs, objectSwapped, keyOtherService, keyNoService;
static DRIVER_OBJECT otherObject;                       /* another object under the name (objectSwapped) */
static unsigned otherReferences, writeThroughOpens;
static unsigned char foreignImage[0x7000];
static unsigned carrierReferences;
static unsigned char *carrierFileBytes, *mappedCarrier;
static unsigned long carrierFileSize, mappedSize, tableRva, tableSize;
static char console[2048], debugLog[1024];
static unsigned consoleLength;
static size_t debugLength;
static const WCHAR *keyName = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Vendor_wkc";
static const WCHAR *carrierName = L"\\SystemRoot\\System32\\Drivers\\Vendor_wkc.sys";
static const WCHAR *objectName = L"\\Driver\\Vendor_wkc";

static void writeDebugPort(PUCHAR port, UCHAR byte)
{
    assert((ULONG_PTR)port == 0xe9 && consoleLength + 1 < sizeof(console));
    console[consoleLength++] = (char)byte;
    console[consoleLength] = 0;
}

static unsigned long wideBytes(const WCHAR *text)
{
    unsigned long n = 0;
    while (text[n]) ++n;
    return n * sizeof(WCHAR);
}

static int sameText(PUNICODE_STRING name, const WCHAR *expected)
{
    unsigned i;
    for (i = 0; expected[i]; ++i)
        if (i >= name->Length / sizeof(WCHAR) || name->Buffer[i] != expected[i]) return 0;
    return name->Length == i * sizeof(WCHAR);
}

static void dropCarrier(void);

/* The image goes with its driver object: once unnamed and no reference or holder remains. */
static void settle(void)
{
    if (mappedCarrier && !carrierNamed && !carrierReferences && !otherHolds) dropCarrier();
}

static LONG dereferenceCarrier(PVOID object)
{
    if (object == &otherObject) {
        assert(otherReferences);
        return (LONG)--otherReferences;
    }
    assert(object == &carrierDriver && carrierReferences);
    --carrierReferences;
    settle();
    return (LONG)carrierReferences;
}

static NTSTATUS referenceDriver(PUNICODE_STRING name, PDRIVER_OBJECT *object)
{
    CHECK(sameText(name, objectName));
    if (queryFails || (lookupFailsAfterLoad && loads)) return STATUS_UNSUCCESSFUL;
    if (!mappedCarrier || !carrierNamed) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (objectSwapped) {
        otherObject.DriverStart = mappedCarrier;
        otherObject.DriverSize = mappedSize;
        ++otherReferences;
        *object = &otherObject;
        return STATUS_SUCCESS;
    }
    carrierDriver.DriverStart = foreignAfterLoad && loads ? foreignImage : mappedCarrier;
    carrierDriver.DriverSize = mappedSize + (sizeSkew ? 0x1000 : 0);
    ++carrierReferences;
    *object = &carrierDriver;
    return STATUS_SUCCESS;
}

VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    unsigned i = 0;
    while (text[i]) ++i;
    name->Buffer = (PWSTR)text;
    name->Length = i * sizeof(WCHAR);
    name->MaximumLength = name->Length + sizeof(WCHAR);
}

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, SIZE_T bytes, ULONG tag)
{
    PVOID p = malloc(bytes);
    assert(p && tag == testPoolTag);
    CHECK(pool == PagedPool);           /* the carrier path keeps no vendor image in pool */
    ++allocations;
    return p;
}

VOID ExFreePool(PVOID p)
{
    assert(allocations && p);
    --allocations;
    free(p);
}

/* The Enum subkey the system gives a driver it loads (keyEnum), and its handle. */
static int keyEnum, enumKey, enumDeletes;

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs)
{
    if (access == DELETE) {
        CHECK(attrs->RootDirectory == &openedKey && sameText(attrs->ObjectName, L"Enum"));
        if (!keyEnum) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &enumKey;
    } else if (access == (DELETE | KEY_QUERY_VALUE)) {
        CHECK(sameText(attrs->ObjectName, keyName));
        if (!keyExists) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &openedKey;
    } else if (!attrs->RootDirectory) {
        CHECK(attrs->ObjectName == &registryPath);
        *key = &serviceKey;
    } else {
        *key = &parametersKey;
    }
    ++handles;
    return STATUS_SUCCESS;
}

static void copyWide(PKEY_VALUE_PARTIAL_INFORMATION value, const WCHAR *text, ULONG length, PULONG returned)
{
    value->Type = REG_SZ;
    value->DataLength = wideBytes(text) + sizeof(WCHAR);
    *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + value->DataLength;
    assert(*returned <= length);
    memcpy(value->Data, text, value->DataLength);
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID buffer, ULONG length, PULONG returned)
{
    PKEY_VALUE_PARTIAL_INFORMATION value = buffer;
    (void)kind;
    if (key == &parametersKey) {
        copyWide(value, L"vendor.sys", length, returned);
        return STATUS_SUCCESS;
    }
    CHECK(key == &createdKey || key == &openedKey);
    if (sameText(name, L"Type")) {
        if (!keyMarked && !keyHasPath) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = REG_DWORD;
        value->DataLength = 4;
        *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4;
        assert(*returned <= length);
        w32(value->Data, keyTypeFs ? 2 : 1);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"ObjectName")) {
        if (!keyObjectName) return STATUS_OBJECT_NAME_NOT_FOUND;
        copyWide(value, L"\\Driver\\Other", length, returned);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"WkN6Carrier")) {
        if (!keyMarked || keyForeign || keyPathOnly) return STATUS_OBJECT_NAME_NOT_FOUND;
        value->Type = REG_DWORD;
        value->DataLength = 4;
        *returned = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + 4;
        assert(*returned <= length);
        memcpy(value->Data, "CAR1", 4);
        return STATUS_SUCCESS;
    }
    if (sameText(name, L"WkCarService")) {
        /* The service a marked key serves: the route's own, the last part of its registry path. */
        const WCHAR *own = registryPath.Buffer + registryPath.Length / sizeof(WCHAR);
        static WCHAR text[300];
        unsigned n = 0;
        if (!keyMarked || keyForeign || keyPathOnly || keyNoService) return STATUS_OBJECT_NAME_NOT_FOUND;
        while (own > registryPath.Buffer && own[-1] != '\\') --own;
        while (own + n < registryPath.Buffer + registryPath.Length / sizeof(WCHAR) && n + 1 < 300) {
            text[n] = own[n];
            ++n;
        }
        text[n] = 0;
        copyWide(value, keyOtherService ? L"Other Service" : text, length, returned);
        value->Type = REG_SZ;
        return STATUS_SUCCESS;
    }
    CHECK(sameText(name, L"ImagePath"));
    if (!keyHasPath && !keyForeign && !keyPathOnly) return STATUS_OBJECT_NAME_NOT_FOUND;
    copyWide(value, keyForeign ? L"\\SystemRoot\\System32\\Drivers\\other.sys" : carrierName, length, returned);
    value->Type = REG_EXPAND_SZ;
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, ULONG index, PUNICODE_STRING cls,
    ULONG options, PULONG disposition)
{
    CHECK(access == KEY_ALL_ACCESS && !index && !cls && options == REG_OPTION_VOLATILE);
    CHECK(attrs->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE) && sameText(attrs->ObjectName, keyName));
    *key = &createdKey;
    *disposition = keyExists ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
    keyExists = 1;
    keyValues = 0;
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID data, ULONG size)
{
    CHECK(key == &createdKey && !index && !keyForeign && !keyPathOnly);
    CHECK(keyMarked || sameText(name, L"WkN6Carrier"));    /* the mark of the carrier's key is written first */
    if (setValueFails && keyValues == setValueFails) return STATUS_UNSUCCESSFUL;
    if (sameText(name, L"WkN6Carrier")) {
        CHECK(type == REG_DWORD && size == 4 && !memcmp(data, "CAR1", 4));
        keyMarked = 1;
    } else if (sameText(name, L"ImagePath")) {
        UNICODE_STRING path;
        CHECK(type == REG_EXPAND_SZ && size == wideBytes(carrierName) + sizeof(WCHAR));
        path.Buffer = data; path.Length = (USHORT)(size - sizeof(WCHAR));
        CHECK(sameText(&path, carrierName) && ((WCHAR *)data)[size / sizeof(WCHAR) - 1] == 0);
        keyHasPath = 1;
    } else if (sameText(name, L"WkCarService")) {
        const WCHAR *last = registryPath.Buffer + registryPath.Length / sizeof(WCHAR), *own = last;
        UNICODE_STRING service;
        CHECK(!keyOtherService && !keyNoService);       /* never written over a key not this service's */
        while (own > registryPath.Buffer && own[-1] != '\\') --own;
        CHECK(type == REG_SZ && size == (unsigned long)(last - own) * sizeof(WCHAR) + sizeof(WCHAR));
        service.Buffer = data; service.Length = (USHORT)(size - sizeof(WCHAR));
        CHECK(service.Length == (USHORT)((last - own) * sizeof(WCHAR)) && !memcmp(data, own, service.Length));
    } else {
        unsigned long expected = sameText(name, L"Type") ? 1 : sameText(name, L"Start") ? 3 :
            sameText(name, L"ErrorControl") ? 1 : 0xDEAD;
        CHECK(type == REG_DWORD && size == 4 && r32(data) == expected);
    }
    ++keyValues;
    return STATUS_SUCCESS;
}

NTSTATUS ZwDeleteKey(HANDLE key)
{
    if (key == &enumKey) {
        keyEnum = 0;
        ++enumDeletes;
        return STATUS_SUCCESS;
    }
    if (keyEnum) return STATUS_CANNOT_DELETE;           /* a key with a subkey */
    CHECK((key == &openedKey || key == &createdKey) && keyExists && keyMarked && !keyForeign && !keyPathOnly);
    keyExists = keyHasPath = keyMarked = 0;
    ++keyDeletes;
    return STATUS_SUCCESS;
}

static void putFile(const unsigned char *bytes, unsigned long size)
{
    free(carrierFileBytes);
    carrierFileBytes = malloc(size ? size : 1);
    assert(carrierFileBytes);
    if (size) memcpy(carrierFileBytes, bytes, size);
    carrierFileSize = size;
}

NTSTATUS ZwCreateFile(PHANDLE file, ACCESS_MASK access, POBJECT_ATTRIBUTES attrs, PIO_STATUS_BLOCK io,
    PLARGE_INTEGER allocation, ULONG attributes, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaLength)
{
    (void)io; (void)allocation; (void)attributes; (void)ea; (void)eaLength; (void)share;
    if (access == (GENERIC_READ | SYNCHRONIZE)) {
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
        CHECK(sameText(attrs->ObjectName, L"\\SystemRoot\\System32\\Drivers\\vendor.sys"));
        *file = &vendorHandle;
    } else if (access == (GENERIC_WRITE | DELETE | SYNCHRONIZE)) {
        /* made new: the only open that may make the file */
        CHECK(sameText(attrs->ObjectName, carrierName) && disposition == FILE_CREATE);
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH));
        ++writeThroughOpens;
        if (carrierFileBytes) return STATUS_OBJECT_NAME_COLLISION;
        putFile(NULL, 0);
        fileForeign = 0;
        *file = &carrierHandle;
    } else {
        /* an existing file opened to be checked, then written over or deleted through the same handle */
        CHECK(sameText(attrs->ObjectName, carrierName) && disposition == FILE_OPEN);
        CHECK(options == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE | FILE_WRITE_THROUGH));
        ++writeThroughOpens;
        CHECK(access == (GENERIC_READ | GENERIC_WRITE | DELETE | SYNCHRONIZE) || access == (GENERIC_READ | DELETE | SYNCHRONIZE));
        if (!carrierFileBytes) return STATUS_OBJECT_NAME_NOT_FOUND;
        *file = &carrierHandle;
    }
    ++handles;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind)
{
    (void)io; (void)length; (void)kind;
    assert(file == &vendorHandle || file == &carrierHandle);
    ((FILE_STANDARD_INFORMATION *)info)->EndOfFile.QuadPart = file == &vendorHandle ? sizeof(vendorFile) : carrierFileSize;
    return STATUS_SUCCESS;
}

NTSTATUS ZwReadFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    (void)eventHandle; (void)apc; (void)context; (void)key;
    if (file == &carrierHandle) {
        assert(bytes == carrierFileSize && offset && !offset->QuadPart);
        memcpy(buffer, carrierFileBytes, bytes);
    } else {
        assert(file == &vendorHandle && bytes == sizeof(vendorFile));
        memcpy(buffer, vendorFile, bytes);
    }
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwWriteFile(HANDLE file, HANDLE eventHandle, PIO_APC_ROUTINE apc, PVOID context, PIO_STATUS_BLOCK io,
    PVOID buffer, ULONG bytes, PLARGE_INTEGER offset, PULONG key)
{
    CHECK(file == &carrierHandle && !eventHandle && !apc && !context && offset && !offset->QuadPart && !key && !fileForeign);
    if (writeFails) {
        /* half written */
        putFile(buffer, bytes / 2);
        io->Information = bytes / 2;
        return STATUS_SUCCESS;
    }
    if (bytes >= carrierFileSize) putFile(buffer, bytes);
    else memcpy(carrierFileBytes, buffer, bytes);       /* a write over a longer file keeps its tail */
    io->Information = bytes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetInformationFile(HANDLE file, PIO_STATUS_BLOCK io, PVOID info, ULONG length, FILE_INFORMATION_CLASS kind)
{
    (void)io;
    CHECK(file == &carrierHandle && !fileForeign);
    if (kind == FileEndOfFileInformation) {
        CHECK(length == sizeof(FILE_END_OF_FILE_INFORMATION));
        carrierFileSize = (unsigned long)((FILE_END_OF_FILE_INFORMATION *)info)->EndOfFile.QuadPart;
        return STATUS_SUCCESS;
    }
    CHECK(length == sizeof(FILE_DISPOSITION_INFORMATION) && kind == FileDispositionInformation);
    CHECK(((FILE_DISPOSITION_INFORMATION *)info)->DeleteFile);
    if (mappedCarrier) return STATUS_CANNOT_DELETE;     /* the image is still mapped */
    free(carrierFileBytes);
    carrierFileBytes = NULL;
    carrierFileSize = 0;
    ++fileDeletes;
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE h)
{
    assert(handles);
    (void)h;
    --handles;
    return STATUS_SUCCESS;
}

static void dropCarrier(void)
{
    free(mappedCarrier);
    mappedCarrier = NULL;
    mappedSize = tableRva = tableSize = 0;
    carrierNamed = 0;
}

/* The system loader, as far as the carrier needs it: maps the file written
 * last, runs the entry's effect (it reads only its own bytes here), records
 * the exception directory for the function table, lists the module. */
NTSTATUS ZwLoadDriver(PUNICODE_STRING key)
{
    static const unsigned char entry[15] = { 0x48, 0x8D, 0x05, 0x07, 0, 0, 0, 0x48, 0x89, 0x41, 0x68, 0x33, 0xC0, 0xC3, 0xC3 };
    const unsigned char *opt;
    unsigned long sections, i, rva;
    CHECK(sameText(key, keyName) && keyValues == 6 && carrierFileBytes && keyHasPath && keyMarked);
    ++loads;
    if (loadFails) return STATUS_UNSUCCESSFUL;
    if (loadNoMap) return STATUS_SUCCESS;           /* as Microsoft documents for a safe-mode start */
    if (mappedCarrier) return STATUS_IMAGE_ALREADY_LOADED;
    opt = carrierFileBytes + 0x58;
    mappedSize = r32(opt + 56);
    mappedCarrier = calloc(1, mappedSize);
    assert(mappedCarrier);
    memcpy(mappedCarrier, carrierFileBytes, r32(opt + 60));
    sections = r16(carrierFileBytes + 0x46);
    for (i = 0; i < sections; ++i) {
        const unsigned char *sec = carrierFileBytes + 0x148 + 40 * i;
        CHECK(memcmp(sec, "INIT", 4) && !(r32(sec + 36) & 0x02000000UL));
        if (r32(sec + 16)) memcpy(mappedCarrier + r32(sec + 12), carrierFileBytes + r32(sec + 20), r32(sec + 16));
    }
    rva = r32(opt + 16);
    CHECK(!memcmp(mappedCarrier + rva, entry, sizeof(entry)));
    carrierDriver.DriverUnload = (PDRIVER_UNLOAD)(void *)(mappedCarrier + rva + 14);
    tableRva = r32(opt + 112 + 24);
    tableSize = r32(opt + 112 + 28);
    carrierNamed = 1;
    keyEnum = 1;
    if (loadAlters) mappedCarrier[rva + 0x20 + 24] ^= 1;   /* a carrier, of another plan than the one written */
    return loadLeaves ? STATUS_IMAGE_ALREADY_LOADED : STATUS_SUCCESS;
}

NTSTATUS ZwUnloadDriver(PUNICODE_STRING key)
{
    CHECK(sameText(key, keyName));
    ++unloads;
    CHECK(carrierReferences == 1);                      /* the verified carrier is held through its unload */
    if (unloadFails || !mappedCarrier || !carrierNamed) return STATUS_UNSUCCESSFUL;
    CHECK(carrierDriver.DriverUnload != NULL);
    carrierNamed = 0;                                   /* the object loses its name; the image goes with the last reference */
    settle();
    return STATUS_SUCCESS;
}

static PVOID lookupFunction(ULONG64 pc, PULONG64 base)
{
    ULONG64 start = (ULONG64)(ULONG_PTR)mappedCarrier;
    unsigned long at;
    ++lookups;
    if (lookupFails || !mappedCarrier || pc < start || pc >= start + mappedSize) return NULL;
    for (at = tableRva; at + 12 <= tableRva + tableSize; at += 12)
        if (pc - start >= r32(mappedCarrier + at) && pc - start < r32(mappedCarrier + at + 4)) {
            *base = start;
            return mappedCarrier + at;
        }
    return NULL;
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

static void resetCarrier(void)
{
    CHECK(!allocations && !handles && !carrierReferences && !otherReferences);
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Vendor");
    loadFails = unloadFails = sizeSkew = lookupFails = loadNoMap = queryFails = 0;
    keyForeign = keyPathOnly = fileForeign = writeFails = setValueFails = otherHolds = loadLeaves = 0;
    loadAlters = keyObjectName = lookupFailsAfterLoad = foreignAfterLoad = keyTypeFs = objectSwapped = 0;
    keyOtherService = keyNoService = 0;
    loads = unloads = keyDeletes = fileDeletes = lookups = writeThroughOpens = 0;
    enumDeletes = 0;
    consoleLength = 0; console[0] = 0;
    debugLength = 0; debugLog[0] = 0;
}

static int said(const char *line) { return strstr(console, line) != NULL; }

#endif
