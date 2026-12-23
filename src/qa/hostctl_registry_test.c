/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "hostctl_registry_paths.h"

#define HKEY FakeKmdfHandle
#define RegCloseKey fakeKmdfCloseKey
#define RegOpenKey fakeWdmOpenKey
#define RegDeleteKey fakeKmdfDeleteKey
#define RegEnumKey fakeKmdfEnumKey
#define RegEnumValue fakeKmdfEnumValue
#define GetLastError fakeKmdfGetLastError

typedef uint32_t DWORD;
typedef unsigned char BYTE;
typedef long LONG;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME;
typedef void *HANDLE;
typedef HANDLE HMODULE;
typedef unsigned UINT;
typedef long HRESULT;
typedef struct {
    DWORD Data1;
    USHORT Data2, Data3;
    BYTE Data4[8];
} GUID;
typedef struct { char cFileName[260], cAlternateFileName[14]; } WIN32_FIND_DATAA;
typedef struct { unsigned key, access; int open; } FakeHandle;
typedef FakeHandle *HKEY;

#define HKEY_LOCAL_MACHINE (&fakeRoot)
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_PATH_NOT_FOUND 3
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_FUNCTION 1
#define ERROR_NOT_SUPPORTED 50
#define ERROR_SEM_TIMEOUT 121
#define ERROR_BUSY 170
#define ERROR_NOT_ENOUGH_MEMORY 8
#define ERROR_INVALID_DATA 13
#define ERROR_ALREADY_EXISTS 183
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define ERROR_CHILD_MUST_BE_VOLATILE 1021
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
#define KEY_READ KEY_QUERY_VALUE
#define KEY_WRITE KEY_SET_VALUE
#define KEY_WOW64_64KEY 0x0100
#define REG_OPTION_NON_VOLATILE 0
#define REG_OPTION_VOLATILE 1
#define REG_CREATED_NEW_KEY 1
#define REG_OPENED_EXISTING_KEY 2
#define MAX_PATH 260
#define FILE_ATTRIBUTE_READONLY 1
#define FILE_ATTRIBUTE_DIRECTORY 16
#define INFINITE (-1)
#define FALSE 0
#define WAIT_OBJECT_0 0
#define WAIT_ABANDONED 128
#define WAIT_TIMEOUT 258
#define WINAPI
#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#include "../host/hcontrol.h"

static FakeHandle fakeHandleStorage[32], fakeRoot;

typedef struct {
    char name[64];
    unsigned parent;
    int live, volatileKey;
    DWORD time;
} FakeKey;

typedef struct {
    char name[64];
    unsigned key;
    DWORD type, bytes;
    BYTE data[2 * HC_VALUE_CAP];
} FakeValue;

typedef struct {
    FakeKey keys[48];
    FakeValue values[64];
    DWORD time;
} FakeRegistry;

static FakeRegistry fakeRegistry;
static unsigned fakeCalls, fakeStop, fakeWrites;
static int fakeReadOnly, fakeLocked, fakeAbandoned, fakeInCommand, fakeWaitTimeout;
static DWORD fakeWaitMilliseconds, fakeExpectedWait = INFINITE;
static unsigned fakeDeniedSet, fakeServiceReadKey;
static unsigned fakeDeniedDelete, fakeDeniedOpen, fakeDeniedWriteOpen, fakeDeniedParametersRead;
static unsigned fakeParametersReadsBeforeError, fakeFrameworkRaceService;
static int fakeFrameworkRaceForeign;
static const char *fakeDeniedDeleteName;
static LONG fakeServiceReadError;
static DWORD fakeVersion;
static int fakeSplitSoftware, fakeVistaOptIn, fakeSetupReadDenied;
static DWORD fakeLedgerView;
static int fakeNativeDefault;
static unsigned fakeWdmAttempts[4], fakeWdmAttemptCount, fakeWdmFailMask;
static DWORD fakeHostOpenError = ERROR_FILE_NOT_FOUND, fakeHostIoctlError, fakeLastError;
static unsigned fakeHostOpenCalls, fakeHostAcquireCalls, fakeHostReleaseCalls, fakeRegistryOpens;
static int fakeHostOpen, fakeHostHeld, fakeRequireHostHold, fakeHostReleaseError;
static jmp_buf fakeInterrupted;
static char fakeOutput[4096];
static size_t fakeOutputBytes;

static int fakePrint(const char *format, ...)
{
    int length;
    va_list args;

    va_start(args, format);
    length = vsnprintf(fakeOutput + fakeOutputBytes,
                       sizeof(fakeOutput) - fakeOutputBytes, format, args);
    va_end(args);
    if (length > 0 && (size_t)length < sizeof(fakeOutput) - fakeOutputBytes)
        fakeOutputBytes += length;
    return length;
}

static LONG fakeCall(LONG result)
{
    if (++fakeCalls == fakeStop) longjmp(fakeInterrupted, 1);
    return result;
}

static int fakeWrite(void)
{
    assert(!fakeInCommand || fakeLocked);
    ++fakeWrites;
    return !fakeReadOnly;
}

static DWORD fakeTick(unsigned key)
{
    return fakeRegistry.keys[key].time = ++fakeRegistry.time;
}

static unsigned fakePath(unsigned key, const char *path, int create)
{
    const char *end;
    char name[64];
    size_t length;
    unsigned i;

    do {
        end = strchr(path, '\\');
        length = end ? (size_t)(end - path) : strlen(path);
        assert(length && length < sizeof(name));
        memcpy(name, path, length);
        name[length] = 0;
        for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i)
            if (fakeRegistry.keys[i].live && fakeRegistry.keys[i].parent == key &&
                hcSame(fakeRegistry.keys[i].name, name)) break;
        if (i == sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0])) {
            if (!create) return 0;
            for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i)
                if (!fakeRegistry.keys[i].live) break;
            assert(i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]));
            fakeRegistry.keys[i].live = 1;
            fakeRegistry.keys[i].volatileKey = 0;
            fakeRegistry.keys[i].parent = key;
            strcpy(fakeRegistry.keys[i].name, name);
            fakeTick(key);
            fakeTick(i);
        }
        key = i;
        if (end) path = end + 1;
    } while (end);
    return key;
}

static FakeValue *fakeValue(unsigned key, const char *name, int create)
{
    FakeValue *value, *freeValue = NULL;
    unsigned i;

    if (!name) name = "";
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i) {
        value = &fakeRegistry.values[i];
        if (value->key == key && hcSame(value->name, name)) return value;
        if (!value->key && !freeValue) freeValue = value;
    }
    if (!create) return NULL;
    assert(freeValue && strlen(name) < sizeof(freeValue->name));
    freeValue->key = key;
    strcpy(freeValue->name, name);
    return freeValue;
}

static HKEY fakeHandle(unsigned key, unsigned access)
{
    HKEY handle;
    unsigned i;

    for (i = 0; i < sizeof(fakeHandleStorage) / sizeof(fakeHandleStorage[0]); ++i) {
        handle = &fakeHandleStorage[i];
        if (!handle->open) {
            handle->key = key;
            handle->access = access;
            handle->open = 1;
            return handle;
        }
    }
    assert(0);
    return NULL;
}

static const char *fakeSoftwarePath(const char *path, DWORD access)
{
    if (fakeSplitSoftware && (access & KEY_WOW64_64KEY) && hcSame(path, HC_DESKTOP_ARP))
        return "Native" HC_DESKTOP_ARP;
    return path;
}

static LONG RegOpenKeyEx(HKEY parent, const char *path, DWORD reserved, DWORD access, HKEY *out)
{
    unsigned key;

    if (fakeLedgerView && hcSame(path, KMDF_OWN_KEY) && !(access & fakeLedgerView))
        return fakeCall(ERROR_FILE_NOT_FOUND);
    if (fakeNativeDefault && !(access & 0x0200) && hcSame(path, HC_DESKTOP_ARP))
        access |= KEY_WOW64_64KEY;
    if (!parent) return fakeCall(ERROR_FILE_NOT_FOUND);
    key = fakePath(parent->key, fakeSoftwarePath(path, access), 0);

    if (fakeInCommand) {
        ++fakeRegistryOpens;
        if (fakeRequireHostHold && fakeRegistryOpens == 1) CHECK(fakeHostHeld);
    }
    assert(parent->open && !reserved);
    if (fakeReadOnly && (access & KEY_WRITE)) return fakeCall(ERROR_ACCESS_DENIED);
    if (!key) return fakeCall(ERROR_FILE_NOT_FOUND);
    if (key == fakeDeniedOpen || (key == fakeDeniedWriteOpen && (access & KEY_WRITE)))
        return fakeCall(ERROR_ACCESS_DENIED);
    *out = fakeHandle(key, access);
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegCreateKeyEx(HKEY parent, const char *path, DWORD reserved, char *className,
                           DWORD options, DWORD access, void *security, HKEY *out, DWORD *disposition)
{
    unsigned key;

    path = fakeSoftwarePath(path, access);
    key = fakePath(parent->key, path, 0);
    assert(parent->open && (parent->access & KEY_WRITE) && !reserved && !className && !security);
    /* Only the mark that a restart must take away is volatile. */
    assert(options == (strcmp(path, "Software\\WdmKit\\Wdm120Busy") ? REG_OPTION_NON_VOLATILE : REG_OPTION_VOLATILE));
    if (!fakeWrite()) return fakeCall(ERROR_ACCESS_DENIED);
    if (!key && fakeRegistry.keys[parent->key].volatileKey)
        return fakeCall(ERROR_CHILD_MUST_BE_VOLATILE);
    if (disposition) *disposition = key ? REG_OPENED_EXISTING_KEY : REG_CREATED_NEW_KEY;
    if (!key) key = fakePath(parent->key, path, 1);
    *out = fakeHandle(key, access);
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegCloseKey(HKEY handle)
{
    assert(handle->open);
    handle->open = 0;
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegFlushKey(HKEY handle)
{
    assert(handle->open);
    return fakeCall(fakeWrite() ?
                    ERROR_SUCCESS : ERROR_ACCESS_DENIED);
}

static LONG RegQueryValueEx(HKEY handle, const char *name, DWORD *reserved, DWORD *type,
                             BYTE *data, DWORD *bytes)
{
    FakeValue *value = fakeValue(handle->key, name, 0);
    DWORD available = *bytes;

    assert(handle->open && (handle->access & KEY_QUERY_VALUE) && !reserved);
    if (handle->key == fakeDeniedParametersRead && name && hcSame(name, "MajorVersion")) {
        if (!fakeParametersReadsBeforeError) return fakeCall(ERROR_NOT_ENOUGH_MEMORY);
        --fakeParametersReadsBeforeError;
    }
    if (fakeServiceReadError && name && hcSame(name, "Service") &&
        handle->key == fakeServiceReadKey) {
        LONG error = fakeServiceReadError;

        fakeServiceReadError = ERROR_SUCCESS;
        return fakeCall(error);
    }
    if (fakeSetupReadDenied && name && hcSame(name, "KmdfVersion"))
        return fakeCall(ERROR_ACCESS_DENIED);
    if (!value) return fakeCall(ERROR_FILE_NOT_FOUND);
    if (type) *type = value->type;
    *bytes = value->bytes;
    if (data && available < *bytes) return fakeCall(ERROR_MORE_DATA);
    if (data) memcpy(data, value->data, *bytes);
    return fakeCall(ERROR_SUCCESS);
}

static int fakeWdmDenied(HKEY handle, const char *name)
{
    unsigned attempt;
    if (!name || !hcSame(name, "WdmApproximate")) return 0;
    attempt = fakeWdmAttemptCount++;
    assert(attempt < sizeof(fakeWdmAttempts) / sizeof(fakeWdmAttempts[0]));
    fakeWdmAttempts[attempt] = handle->key;
    return (fakeWdmFailMask & (1u << attempt)) != 0;
}

static LONG RegSetValueEx(HKEY handle, const char *name, DWORD reserved, DWORD type,
                           const BYTE *data, DWORD bytes)
{
    FakeValue *value;

    assert(handle->open && !reserved);
    if (!fakeWrite() || !(handle->access & KEY_WRITE) ||
        (handle->key == fakeDeniedSet && name && hcSame(name, "DbgPrintOn")) ||
        fakeWdmDenied(handle, name))
        return fakeCall(ERROR_ACCESS_DENIED);
    value = fakeValue(handle->key, name, 1);
    assert(bytes <= sizeof(value->data));
    value->type = type;
    value->bytes = bytes;
    memcpy(value->data, data, bytes);
    fakeTick(handle->key);
    return fakeCall(ERROR_SUCCESS);
}

static void fakeRaceFrameworkLoad(unsigned service);

static LONG RegDeleteValue(HKEY handle, const char *name)
{
    FakeValue *value = fakeValue(handle->key, name, 0);

    assert(handle->open);
    if (!fakeWrite() || !(handle->access & KEY_WRITE) ||
        (handle->key == fakeDeniedDelete && name && hcSame(name, fakeDeniedDeleteName)) ||
        fakeWdmDenied(handle, name))
        return fakeCall(ERROR_ACCESS_DENIED);
    if (!value) return fakeCall(ERROR_FILE_NOT_FOUND);
    if (handle->key == fakeFrameworkRaceService) fakeRaceFrameworkLoad(handle->key);
    value->key = 0;
    fakeTick(handle->key);
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegDeleteKey(HKEY parent, const char *path)
{
    unsigned key = fakePath(parent->key, path, 0);
    unsigned i;

    assert(parent->open && (parent->access & KEY_WRITE));
    if (!fakeWrite()) return fakeCall(ERROR_ACCESS_DENIED);
    if (!key) return fakeCall(ERROR_FILE_NOT_FOUND);
    for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i)
        if (fakeRegistry.keys[i].live && fakeRegistry.keys[i].parent == key)
            return fakeCall(ERROR_ACCESS_DENIED);
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i)
        if (fakeRegistry.values[i].key == key) fakeRegistry.values[i].key = 0;
    fakeTick(fakeRegistry.keys[key].parent);
    fakeRegistry.keys[key].live = 0;
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegQueryInfoKey(HKEY handle, char *className, DWORD *classBytes, DWORD *reserved,
                            DWORD *children, DWORD *subkeyBytes, DWORD *classMax, DWORD *values,
                            DWORD *nameBytes, DWORD *dataBytes, DWORD *securityBytes, FILETIME *written)
{
    unsigned i;

    assert(handle->open && !reserved && className && classBytes && *classBytes &&
           children && subkeyBytes && classMax && values && nameBytes && dataBytes && securityBytes && written);
    *className = '\0';
    *classBytes = *subkeyBytes = *classMax = *nameBytes = *dataBytes = *securityBytes = 0;
    *children = *values = 0;
    for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i)
        if (fakeRegistry.keys[i].live && fakeRegistry.keys[i].parent == handle->key) ++*children;
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i)
        if (fakeRegistry.values[i].key == handle->key) ++*values;
    written->dwLowDateTime = fakeRegistry.keys[handle->key].time;
    written->dwHighDateTime = 0;
    return fakeCall(ERROR_SUCCESS);
}

static LONG RegEnumValue(HKEY handle, DWORD index, char *name, DWORD *length, DWORD *reserved,
                         DWORD *type, BYTE *data, DWORD *bytes)
{
    unsigned i;
    DWORD n = 0;

    const FakeValue *value;

    assert(handle->open && !reserved && (!data || bytes));
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i) {
        value = &fakeRegistry.values[i];
        if (value->key != handle->key || n++ != index) continue;
        if (strlen(value->name) + 1 > *length) return fakeCall(ERROR_MORE_DATA);
        strcpy(name, value->name);
        *length = (DWORD)strlen(name);
        if (type) *type = value->type;
        if (bytes) {
            if (data && value->bytes > *bytes) { *bytes = value->bytes; return fakeCall(ERROR_MORE_DATA); }
            if (data) memcpy(data, value->data, value->bytes);
            *bytes = value->bytes;
        }
        return fakeCall(ERROR_SUCCESS);
    }
    return fakeCall(ERROR_NO_MORE_ITEMS);
}

static LONG RegEnumKey(HKEY handle, DWORD index, char *name, DWORD size)
{
    unsigned i;
    DWORD n = 0;

    assert(handle->open);
    for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i) {
        if (!fakeRegistry.keys[i].live || fakeRegistry.keys[i].parent != handle->key || n++ != index)
            continue;
        if (strlen(fakeRegistry.keys[i].name) + 1 > size) return fakeCall(ERROR_MORE_DATA);
        strcpy(name, fakeRegistry.keys[i].name);
        return fakeCall(ERROR_SUCCESS);
    }
    return fakeCall(ERROR_NO_MORE_ITEMS);
}

static HANDLE CreateMutex(void *security, int owned, const char *name)
{
    assert(!security && !owned && name);
    return &fakeLocked;
}

static DWORD WaitForSingleObject(HANDLE mutex, DWORD timeout)
{
    int abandoned = fakeAbandoned;

    assert(mutex == &fakeLocked && !fakeLocked);
    assert(timeout == fakeExpectedWait);
    fakeWaitMilliseconds = timeout;
    if (fakeWaitTimeout) return WAIT_TIMEOUT;
    fakeLocked = 1;
    fakeAbandoned = 0;
    return abandoned ? WAIT_ABANDONED : WAIT_OBJECT_0;
}

static void ReleaseMutex(HANDLE mutex)
{
    assert(mutex == &fakeLocked && fakeLocked);
    fakeLocked = 0;
}

/* In-memory SYSTEM files for the Net adoption callbacks. */
typedef struct {
    char path[MAX_PATH];
    BYTE data[8192];
    DWORD size;
    unsigned opens;
} FakeSystemFile;

static FakeSystemFile fakeFiles[8];

static FakeSystemFile *fakeFile(const char *path, int create)
{
    FakeSystemFile *available = NULL;
    unsigned i;

    for (i = 0; i < sizeof(fakeFiles) / sizeof(fakeFiles[0]); ++i) {
        FakeSystemFile *file = &fakeFiles[i];
        if (*file->path && hcSame(file->path, path)) return file;
        if (!*file->path && !available) available = file;
    }
    if (!create) return NULL;
    assert(available && strlen(path) < sizeof(available->path));
    strcpy(available->path, path);
    available->size = 0;
    return available;
}

static HANDLE CreateFile(const char *name, DWORD access, DWORD share, void *security,
                         DWORD disposition, DWORD flags, HANDLE templateFile)
{
    if (strcmp(name, "\\\\.\\WDMHOST")) {
        FakeSystemFile *file = fakeFile(name, 0);
        assert((access == GENERIC_READ || access == GENERIC_WRITE) &&
               (share == 0 || share == FILE_SHARE_READ) &&
               !security && disposition == OPEN_EXISTING && !flags && !templateFile);
        if (!file) {
            fakeLastError = ERROR_FILE_NOT_FOUND;
            return INVALID_HANDLE_VALUE;
        }
        ++file->opens;
        return file;
    }
    ++fakeHostOpenCalls;
    assert(!strcmp(name, "\\\\.\\WDMHOST") && access == GENERIC_WRITE &&
           share == (FILE_SHARE_READ | FILE_SHARE_WRITE) && !security &&
           disposition == OPEN_EXISTING && !flags && !templateFile && fakeLocked);
    CHECK(fakeRegistryOpens == 0);
    if (fakeHostOpenError) {
        fakeLastError = fakeHostOpenError;
        return INVALID_HANDLE_VALUE;
    }
    fakeHostOpen = 1;
    return &fakeHostOpen;
}

static int DeviceIoControl(HANDLE file, DWORD code, const DWORD *operation, DWORD bytes,
                           void *out, DWORD outBytes, DWORD *got, void *overlapped)
{
    assert(file == &fakeHostOpen && fakeHostOpen && code == WH_IOCTL_KMDF_REGISTRY &&
           bytes == sizeof(*operation) && !out && !outBytes && got && !overlapped);
    *got = 0;
    if (*operation == WH_KMDF_REGISTRY_RELEASE) {
        unsigned i;

        ++fakeHostReleaseCalls;
        assert(fakeHostHeld && fakeLocked);
        for (i = 0; i < sizeof(fakeHandleStorage) / sizeof(fakeHandleStorage[0]); ++i)
            assert(!fakeHandleStorage[i].open);
        if (fakeHostReleaseError) return 0;
        fakeHostHeld = 0;
        return 1;
    }
    assert(*operation == WH_KMDF_REGISTRY_ACQUIRE && !fakeHostHeld);
    ++fakeHostAcquireCalls;
    CHECK(fakeRegistryOpens == 0);
    if (fakeHostIoctlError) {
        fakeLastError = fakeHostIoctlError;
        return 0;
    }
    fakeHostHeld = 1;
    return 1;
}

static DWORD GetLastError(void)
{
    return fakeLastError;
}

static void CloseHandle(HANDLE file)
{
    if (file == &fakeHostOpen) fakeHostOpen = fakeHostHeld = 0;
    else if (file != &fakeLocked) {
        FakeSystemFile *disk = file;
        assert(disk->opens);
        --disk->opens;
    }
}

static DWORD GetFileAttributes(const char *path)
{
    if (strstr(path, "\\Drivers\\wdf") || fakeFile(path, 0)) return 0;
    fakeLastError = ERROR_FILE_NOT_FOUND;
    return 0xffffffffUL;
}

static DWORD GetSystemDirectory(char *path, DWORD size)
{
    assert(size > 9);
    strcpy(path, "SYSTEM32");
    return 8;
}

static int WkwdfxWinExtract(const char *source, const char *dest, int force)
{
    (void)source;
    (void)dest;
    (void)force;
    assert(0);
    return 1;
}

static int fail(const char *message)
{
    fakePrint("%s\n", message);
    return 1;
}

static LONG RegOpenKey(HKEY parent, const char *path, HKEY *out)
{
    return RegOpenKeyEx(parent, path, 0, KEY_READ | KEY_WRITE, out);
}

static DWORD GetVersion(void) { return fakeVersion; }

#define WH_IOCTL_LEVELS 1
static unsigned configuredApproximate(void) { return 0; }
static DWORD configuredWdmLevel(void) { return 0x600; }
static const char *approximateStatus(unsigned level) { (void)level; return "off"; }
static int hostText(DWORD code, const char *name)
{
    CHECK(code == WH_IOCTL_LEVELS && hcSame(name, "wdm120"));
    return 0;
}
static int wdm120Stubs(int argc, char **argv) { (void)argc; (void)argv; assert(0); return 1; }
static int wdm120Placed(void) { assert(0); return 1; }
static int wdm120Mark(void) { assert(0); return 1; }
static int wdm600VistaOptInAvailable(void) { return fakeVistaOptIn; }
static int fakeWdmKmdfUse;
static int wdmKmdfInUse(void) { return fakeWdmKmdfUse; }

static LONG wdm120DeleteSoftware(const char *key, DWORD view)
{
    return RegDeleteKey(HKEY_LOCAL_MACHINE, fakeSoftwarePath(key, view));
}

#define HOSTCTL_KMDF_TEST
#define stricmp(a, b) (!hcSame(a, b))
#define printf fakePrint
#define RegOpenKeyExA RegOpenKeyEx
#define RegQueryValueExA RegQueryValueEx
#include "hostctl.c"
#define RegOpenKeyExA RegOpenKeyEx
#define RegQueryValueExA RegQueryValueEx
#include "hostctl_kmdf_win.h"
#undef RegQueryValueExA
#undef RegOpenKeyExA
#undef printf
#undef stricmp
#undef HOSTCTL_KMDF_TEST

static int fakeCommand(const char *command, const char *option, unsigned stop)
{
    char *argv[] = {"HOSTCTL", "kmdf", (char *)command, (char *)option};
    unsigned i;
    int rc;

    fakeCalls = fakeOutputBytes = 0;
    fakeHostOpenCalls = fakeHostAcquireCalls = fakeHostReleaseCalls = fakeRegistryOpens = 0;
    fakeOutput[0] = '\0';
    fakeStop = stop;
    fakeInCommand = 1;
    if (setjmp(fakeInterrupted)) {
        fakeAbandoned = fakeLocked;
        fakeLocked = fakeHostOpen = fakeHostHeld = 0;
        memset(fakeHandleStorage, 0, sizeof(fakeHandleStorage));
        fakeInCommand = fakeStop = 0;
        return -1;
    }
    rc = kmdf(option ? 4 : 3, argv);
    fakeInCommand = fakeStop = 0;
    assert(!fakeLocked && !fakeHostOpen && !fakeHostHeld);
    for (i = 0; i < sizeof(fakeHandleStorage) / sizeof(fakeHandleStorage[0]); ++i)
        assert(!fakeHandleStorage[i].open);
    return rc;
}

static void fakeSeed(void)
{
    DWORD foreign = 41;
    HKEY handle;

    memset(&fakeRegistry, 0, sizeof(fakeRegistry));
    fakeDeniedSet = 0;
    fakeWdmAttemptCount = fakeWdmFailMask = 0;
    fakeSplitSoftware = fakeSetupReadDenied = fakeNativeDefault = 0;
    fakeLedgerView = 0;
    fakeVistaOptIn = 1;
    fakeDeniedDelete = fakeDeniedOpen = fakeDeniedWriteOpen = fakeDeniedParametersRead = 0;
    fakeParametersReadsBeforeError = fakeFrameworkRaceService = 0;
    fakeFrameworkRaceForeign = fakeRequireHostHold = 0;
    fakeHostOpenError = ERROR_FILE_NOT_FOUND;
    fakeHostIoctlError = ERROR_SUCCESS;
    fakeHostReleaseError = 0;
    fakeServiceReadError = ERROR_SUCCESS;
    HKEY_LOCAL_MACHINE->key = 1;
    HKEY_LOCAL_MACHINE->access = KEY_READ | KEY_WRITE;
    HKEY_LOCAL_MACHINE->open = 1;
    fakePath(1, "System\\CurrentControlSet\\Services", 1);
    fakePath(1, "Software\\WINWDM", 1);
    fakePath(1, KMDF_SAFE "\\Minimal\\Existing.sys", 1);
    handle = fakeHandle(fakePath(1, KMDF_CONTROL "Wdf\\ForeignChild", 1), KEY_WRITE);
    RegSetValueEx(handle, "Foreign", 0, REG_DWORD, (const BYTE *)&foreign, sizeof(foreign));
    RegCloseKey(handle);
}

static void fakeKmdfRouteStatus(void)
{
    enum { LEDGER_OPEN_DENIED = 1, LEDGER_QUERY_DENIED };
    static const struct {
        DWORD os, setupType, ledgerView;
        int registered, setupDenied, ledgerDenied;
        const char *setup, *route;
    } cases[] = {
        {6, 0, 0, 1, 0, 0, NULL, "Microsoft KMDF built into Windows"},
        {10, 0, 0, 1, 0, 0, NULL, "Microsoft KMDF built into Windows"},
        {5, 0, 0, 1, 0, 0, NULL, "microsoft"},
        {6, 0, 0, 0, 0, 0, NULL, "off"},
        {4, 0, 0, 1, 0, 0, NULL, "microsoft"},
        {4, REG_SZ, 0, 1, 0, 0, "1.9", "microsoft"},
        {4, REG_SZ, 0, 1, 0, 0, "1.11", "microsoft"},
        {6, REG_SZ, 0, 1, 0, 0, "1.9", "microsoft"},
        {6, REG_SZ, 0, 1, 0, 0, "1.11", "microsoft"},
        {6, REG_EXPAND_SZ, 0, 1, 0, 0, "1.9.0", "microsoft"},
        {6, REG_SZ, 0, 1, 0, 0, "a record longer than 15 characters", "microsoft"},
        {6, REG_SZ, 0, 1, 1, 0, "1.9", "microsoft"},
        {6, 0, HC_KMDF_VIEW_32, 1, 0, 0, NULL, "microsoft"},
        {6, 0, HC_KMDF_VIEW_64, 1, 0, 0, NULL, "microsoft"},
        {6, 0, 0, 1, 0, LEDGER_OPEN_DENIED, NULL, "microsoft"},
        {6, 0, 0, 1, 0, LEDGER_QUERY_DENIED, NULL, "microsoft"}
    };
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        HKEY key;
        unsigned writes;
        char line[80];

        fakeSeed();
        fakeVersion = cases[i].os;
        fakeSplitSoftware = 1;
        fakeNativeDefault = fakeVersion >= 6;
        if (cases[i].ledgerView) {
            CHECK(fakeCommand("register", "1", 0) == 0);
            CHECK(!fakePath(1, WK_WDF_ROOT_A, 0));
            fakeLedgerView = cases[i].ledgerView;
        } else {
            /* An empty ledger alone is not a manual registration. */
            fakePath(1, KMDF_OWN_KEY, 1);
            if (cases[i].registered) {
                key = fakeHandle(fakePath(1, HC_KMDF_MS_MAPPING, 1), KEY_WRITE);
                CHECK(RegSetValueEx(key, "Service", 0, REG_SZ, (const BYTE *)"wdf01000",
                                    sizeof("wdf01000")) == ERROR_SUCCESS);
                RegCloseKey(key);
                fakePath(1, HC_KMDF_SERVICES "Wdf01000", 1);
            }
        }
        if (cases[i].setup) {
            key = fakeHandle(fakePath(1, HC_DESKTOP_ARP, 1), KEY_WRITE);
            CHECK(RegSetValueEx(key, "KmdfVersion", 0, cases[i].setupType, (const BYTE *)cases[i].setup,
                                (DWORD)strlen(cases[i].setup) + 1) == ERROR_SUCCESS);
            RegCloseKey(key);
        }
        fakeSetupReadDenied = cases[i].setupDenied;
        if (cases[i].ledgerDenied == LEDGER_OPEN_DENIED)
            fakeDeniedOpen = fakePath(1, KMDF_OWN_KEY, 0);
        if (cases[i].ledgerDenied == LEDGER_QUERY_DENIED) {
            fakeServiceReadKey = fakePath(1, KMDF_OWN_KEY, 0);
            fakeServiceReadError = ERROR_ACCESS_DENIED;
        }
        sprintf(line, "Configured route: %s\n", cases[i].route);
        fakeOutputBytes = 0;
        writes = fakeWrites;
        fakeReadOnly = 1;
        CHECK(kmdfRouteStatus() == 1);
        CHECK(strstr(fakeOutput, line) == fakeOutput);
        CHECK(fakeServiceReadError == ERROR_SUCCESS);
        CHECK(strstr(fakeOutput, "Active build: none\n"));
        CHECK(fakeWrites == writes);
        fakeReadOnly = 0;
    }
    puts("KMDF route status: Windows built-in and Setup-installed Microsoft 1.9");
}

static void fakeSetText(unsigned key, const char *name, const char *text)
{
    HKEY handle = fakeHandle(key, KEY_WRITE);

    CHECK(RegSetValueEx(handle, name, 0, REG_SZ, (const BYTE *)text, (DWORD)strlen(text) + 1) ==
          ERROR_SUCCESS);
    RegCloseKey(handle);
}

/* Record 0101, amendment for NT 3.1 to 3.51: on NT 3.1 to 4.0 status adds
 * WDMHOST's State, read whether or not Boot\Ready exists; every earlier
 * line stays. */
static void fakeKmdfHostState(void)
{
    static const DWORD systems[] = { 0x0A03, 0x3203, 0x3303, 0x0004, 0x0005, 0x0006 };
    static const char *const states[] = { NULL, "own", "microsoft", "off", "refused processors",
                                          "refused region", "refused 0xc0000034",
                                          "failed 0xc0000428" };
    static const char *const lines[] = {
        "Configured route: own\n", "Active build: x86-1\n", "Pending route: none\n",
        "Running route: ", "Running build: ", "Adopted-driver pair: "
    };
    unsigned i, j, ready, k;

    for (i = 0; i < sizeof(systems) / sizeof(systems[0]); ++i)
        for (j = 0; j < sizeof(states) / sizeof(states[0]); ++j)
            for (ready = 0; ready < 2; ++ready) {
                unsigned root, writes;
                char expected[160];
                int legacy = (systems[i] & 0xff) < 5;

                fakeSeed();
                fakeVersion = systems[i];
                root = fakePath(1, WK_WDF_ROOT_A, 1);
                fakeSetText(root, "Route", "own");
                fakeSetText(root, "ActiveBuild", "x86-1");
                if (ready) {
                    unsigned boot = fakePath(root, "Boot", 1);
                    fakeSetText(boot, "Route", "own");
                    fakeSetText(boot, "ActiveBuild", "x86-1");
                    fakePath(boot, "Ready", 1);
                }
                if (states[j])
                    fakeSetText(fakePath(1, WK_WDF_HOST_KEY_A, 1), WK_WDF_HOST_STATE_A, states[j]);
                fakeOutputBytes = 0;
                fakeOutput[0] = '\0';
                writes = fakeWrites;
                fakeReadOnly = 1;
                (void)kmdfRouteStatus();
                fakeReadOnly = 0;
                CHECK(fakeWrites == writes);
                CHECK(strstr(fakeOutput, lines[0]) == fakeOutput);
                for (k = 1; k < sizeof(lines) / sizeof(lines[0]); ++k)
                    CHECK(strstr(fakeOutput, lines[k]) != NULL);
                CHECK(strstr(fakeOutput, ready ? "Running route: own\n" : "Running route: unavailable\n"));
                if (!legacy) {
                    CHECK(!strstr(fakeOutput, "Host state:"));
                    continue;
                }
                if (states[j])
                    sprintf(expected, "Adopted-driver pair: %s\nHost state: %s\n",
                            ready ? "n/a" : "unavailable", states[j]);
                else
                    sprintf(expected, "Adopted-driver pair: %s\nHost state: unknown (the host did not publish its state this boot)\n",
                            ready ? "n/a" : "unavailable");
                CHECK(strstr(fakeOutput, expected) != NULL);
            }
    /* A State the host did not write whole is not printed as a decision. */
    fakeSeed();
    fakeVersion = 0x3303;
    {
        HKEY handle = fakeHandle(fakePath(1, WK_WDF_HOST_KEY_A, 1), KEY_WRITE);
        DWORD number = 1;
        CHECK(RegSetValueEx(handle, WK_WDF_HOST_STATE_A, 0, REG_DWORD, (const BYTE *)&number,
                            sizeof(number)) == ERROR_SUCCESS);
        RegCloseKey(handle);
    }
    fakeOutputBytes = 0;
    CHECK(kmdfRouteStatus() == 1);
    CHECK(strstr(fakeOutput, "Host state: unavailable\n") != NULL);
    puts("KMDF route status: the host's State on NT 3.1 to 4.0, with and without Boot\\Ready");
}

static void fakeStatus(void)
{
    unsigned writes = fakeWrites;
    fakeReadOnly = 1;
    CHECK(fakeCommand("status", NULL, 0) == 0);
    CHECK(fakeWrites == writes);
    fakeReadOnly = 0;
}

static void fakeClean(const FakeRegistry *initial)
{
    const FakeKey *key, *seed;
    const FakeValue *value;
    unsigned i, j, ledger = fakePath(1, KMDF_OWN_KEY, 0);
    int found;

    for (i = 2; i < sizeof(fakeRegistry.keys) / sizeof(fakeRegistry.keys[0]); ++i) {
        key = &fakeRegistry.keys[i];
        seed = &initial->keys[i];
        if (i == ledger) continue;
        CHECK(key->live == seed->live);
        if (key->live && seed->live)
            CHECK(key->parent == seed->parent && !strcmp(key->name, seed->name));
    }
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i) {
        value = &fakeRegistry.values[i];
        if (value->key) {
            found = 0;
            for (j = 0; j < sizeof(initial->values) / sizeof(initial->values[0]); ++j)
                if (initial->values[j].key == value->key && !strcmp(initial->values[j].name, value->name))
                    found = 1;
            CHECK(found);
        }
        value = &initial->values[i];
        if (value->key) {
            const FakeValue *actual = fakeValue(value->key, value->name, 0);
            CHECK(actual && actual->type == value->type && actual->bytes == value->bytes &&
                  !memcmp(actual->data, value->data, value->bytes));
        }
    }
}

static void fakeInterruptedCommands(void)
{
    static const struct { const char *command, *option; int registered, tracing; } cases[] = {
        {"register", "1", 0, 0}, {"trace", "on", 1, 0}, {"trace", "off", 1, 0},
        {"trace", "off", 1, 1}, {"unregister", NULL, 1, 1}
    };
    FakeRegistry initial, before;
    unsigned i, stop, calls;
    int rc;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        fakeSeed();
        initial = fakeRegistry;
        if (cases[i].registered) CHECK(fakeCommand("register", "1", 0) == 0);
        if (cases[i].tracing) CHECK(fakeCommand("trace", "on", 0) == 0);
        before = fakeRegistry;
        CHECK(fakeCommand(cases[i].command, cases[i].option, 0) == 0);
        calls = fakeCalls;
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        fakeClean(&initial);
        for (stop = 1; stop <= calls; ++stop) {
            fakeRegistry = before;
            CHECK(fakeCommand(cases[i].command, cases[i].option, stop) == -1);
            fakeStatus();
            rc = fakeCommand(cases[i].command, cases[i].option, 0);
            if (rc) printf("Registry interruption after %s %s call %u\n%s",
                           cases[i].command, cases[i].option ? cases[i].option : "", stop, fakeOutput);
            CHECK(!rc);
            CHECK(fakeCommand("unregister", NULL, 0) == 0);
            fakeClean(&initial);
            if (i == 0) {
                fakeRegistry = before;
                CHECK(fakeCommand("register", "1", stop) == -1);
                CHECK(fakeCommand("unregister", NULL, 0) == 0);
                fakeClean(&initial);
            }
        }
        printf("KMDF fake registry %s%s%s%s: %u interruptions\n", cases[i].command,
               cases[i].option ? " " : "", cases[i].option ? cases[i].option : "",
               i == 3 ? " after trace on" : "", calls);
    }
}

static int fakeStopAtService(const char *command, const char *option, unsigned operation)
{
    FakeRegistry before = fakeRegistry;
    const FakeValue *intent;
    KMDF_RECORD record;
    unsigned stop, calls, service, ledger;

    CHECK(fakeCommand(command, option, 0) == 0);
    calls = fakeCalls;
    for (stop = 1; stop <= calls; ++stop) {
        fakeRegistry = before;
        if (fakeCommand(command, option, stop) != -1) break;
        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        if (!service || !ledger) continue;
        intent = fakeValue(ledger, "Service", 0);
        if (!intent || intent->bytes < offsetof(KMDF_RECORD, Type)) continue;
        memset(&record, 0, sizeof(record));
        memcpy(&record, intent->data, intent->bytes < sizeof(record) ? intent->bytes : sizeof(record));
        if (record.Operation == operation &&
            (operation != HC_KMDF_SET || fakeValue(service, "Type", 0)) &&
            (operation != HC_KMDF_DELETE || fakeValue(service, "Type", 0)))
            return 1;
    }
    CHECK(0);
    return 0;
}

static void fakeSetNumber(unsigned key, const char *name, DWORD number)
{
    HKEY handle = fakeHandle(key, KEY_WRITE);

    RegSetValueEx(handle, name, 0, REG_DWORD, (const BYTE *)&number, sizeof(number));
    RegCloseKey(handle);
}

static void fakeWriteVersions(unsigned key)
{
    fakeSetNumber(key, "MajorVersion", 1);
    fakeSetNumber(key, "MinorVersion", 9);
    fakeSetNumber(key, "BuildNumber", 7600);
}

static void fakeRaceFrameworkLoad(unsigned service)
{
    static const char *const names[] = { "MajorVersion", "MinorVersion", "BuildNumber", "Foreign" };
    static const DWORD numbers[] = { 1, 9, 7600, 41 };
    unsigned i, parameters = fakePath(service, "Parameters", 1);

    fakeFrameworkRaceService = 0;
    fakeRegistry.keys[parameters].volatileKey = 1;
    for (i = 0; i < (fakeFrameworkRaceForeign ? 4U : 3U); ++i) {
        FakeValue *value = fakeValue(parameters, names[i], 1);
        value->type = REG_DWORD;
        value->bytes = sizeof(numbers[i]);
        memcpy(value->data, &numbers[i], value->bytes);
        fakeTick(parameters);
    }
}

static int fakeSameValue(const FakeValue *before, const FakeValue *after)
{
    return before && after && before->type == after->type &&
           before->bytes == after->bytes && !memcmp(before->data, after->data, before->bytes);
}

static void fakeFrameworkDeleteConflicts(const FakeRegistry *registered, const FakeRegistry *pending,
                                         unsigned service, unsigned ledger, unsigned parameters,
                                         const FakeValue *intent)
{
    static const char *const cases[] = { "owned trace child", "wrong version type", "wrong version size" };
    FakeValue *version, before;
    HKEY handle;
    unsigned i, key, wdf;
    int rc;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        fakeRegistry = *pending;
        key = parameters;
        wdf = 0;
        memset(&before, 0, sizeof(before));
        if (i == 0) {
            /* Record a real HOSTCTL trace child under framework-made Parameters.
             * Like fakeFrameworkDelete, use a nonvolatile parent so trace on can
             * create its child. Then put back the interrupted service deletion. */
            fakeRegistry = *registered;
            fakeRaceFrameworkLoad(service);
            key = fakePath(service, "Parameters", 0);
            assert(key);
            fakeRegistry.keys[key].volatileKey = 0;
            rc = fakeCommand("trace", "on", 0);
            if (rc) printf("%s", fakeOutput);
            CHECK(!rc);
            wdf = fakePath(key, "Wdf", 0);
            CHECK(wdf && fakeValue(ledger, "TraceWdf", 0) && !fakeValue(ledger, "TraceParameters", 0));
            handle = fakeHandle(service, KEY_WRITE);
            CHECK(RegDeleteValue(handle, "Type") == ERROR_SUCCESS);
            RegCloseKey(handle);
            *fakeValue(ledger, "Service", 1) = *intent;
        } else {
            version = fakeValue(key, "MajorVersion", 0);
            assert(version);
            if (i == 1) version->type = REG_BINARY;
            else --version->bytes;
            before = *version;
        }
        printf("KMDF fake registry load during service DELETE, %s\n", cases[i]);
        CHECK(fakeCommand("unregister", NULL, 0) == 1);
        CHECK(fakeSameValue(intent, fakeValue(ledger, "Service", 0)));
        CHECK(fakePath(service, "Parameters", 0) == key);
        CHECK(fakeValue(key, "MajorVersion", 0) != NULL);
        if (i) CHECK(fakeSameValue(&before, fakeValue(key, "MajorVersion", 0)));
        if (wdf) CHECK(fakePath(key, "Wdf", 0) == wdf && fakeValue(ledger, "TraceWdf", 0));
    }
}

static void fakeFrameworkLoadRace(void)
{
    FakeRegistry initial, registered, pending, converted;
    FakeValue intent;
    const FakeValue *value;
    KMDF_RECORD record;
    unsigned service, ledger, stop, calls, mode, parameters, repairCalls;
    int foundConverted;
    int rc;

    for (mode = 0; mode < 2; ++mode) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        registered = fakeRegistry;
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        fakeFrameworkRaceService = service;
        fakeFrameworkRaceForeign = mode != 0;
        CHECK(fakeCommand("unregister", NULL, 0) == 1);
        parameters = fakePath(service, "Parameters", 0);
        CHECK(parameters && fakeRegistry.keys[parameters].volatileKey);
        CHECK(!fakeValue(service, "Type", 0));
        fakeStatus();
        CHECK(strstr(fakeOutput, "Pending KMDF change at HKLM\\" KMDF_SERVICE_PATH
                    ", Type (target changed)") != NULL);
        pending = fakeRegistry;
        value = fakeValue(ledger, "Service", 0);
        CHECK(value != NULL);
        if (!value) continue;
        intent = *value;
        CHECK(fakeCommand("repair", NULL, 0) == 1);
        CHECK(strstr(fakeOutput, mode ? "If Parameters contains foreign values" :
                     "Run HOSTCTL kmdf unregister to finish cleanup.") != NULL);
        CHECK(fakeSameValue(&intent, fakeValue(ledger, "Service", 0)));
        if (!mode)
            fakeFrameworkDeleteConflicts(&registered, &pending, service, ledger, parameters, &intent);
        fakeRegistry = pending;
        rc = fakeCommand("unregister", NULL, 0);
        calls = fakeCalls;
        printf("KMDF fake registry load during service DELETE, %s, retry exit %d\n",
               mode ? "foreign value" : "framework values only", rc);
        if (rc) printf("%s", fakeOutput);
        CHECK(rc == (mode ? 1 : 0));
        if (mode) {
            CHECK(fakeValue(parameters, "Foreign", 0) && fakeValue(parameters, "MajorVersion", 0));
            CHECK(fakeSameValue(&intent, fakeValue(ledger, "Service", 0)) &&
                  fakePath(1, KMDF_SERVICE_PATH, 0) == service);
        } else if (!rc) {
            fakeClean(&initial);
        }
        if (rc && !mode) continue;
        foundConverted = 0;
        for (stop = 1; stop <= calls; ++stop) {
            unsigned action;
            for (action = 0; action < 2; ++action) {
                fakeRegistry = pending;
                CHECK(fakeCommand("unregister", NULL, stop) == -1);
                if (!mode && !foundConverted && fakeValue(parameters, "MajorVersion", 0)) {
                    value = fakeValue(ledger, "Service", 0);
                    if (value && value->bytes == sizeof(record)) {
                        memcpy(&record, value->data, sizeof(record));
                        if (record.Operation == KMDF_FRAMEWORK_DELETE) {
                            converted = fakeRegistry;
                            foundConverted = 1;
                        }
                    }
                }
                if (action) {
                    rc = fakeCommand("repair", NULL, 0);
                    if (rc) CHECK(strstr(fakeOutput, mode ? "If Parameters contains foreign values" :
                                         "Run HOSTCTL kmdf unregister to finish cleanup."));
                }
                CHECK(fakeCommand("unregister", NULL, 0) == (mode ? 1 : 0));
                if (mode) {
                    CHECK(fakeValue(parameters, "Foreign", 0) && fakeValue(ledger, "Service", 0));
                } else {
                    fakeClean(&initial);
                }
            }
        }
        printf("KMDF fake registry service DELETE recovery, %s: %u interruption points each for retry and repair then unregister\n",
               mode ? "foreign value" : "framework values only", calls);
        if (!mode) {
            CHECK(foundConverted);
            if (!foundConverted) continue;
            fakeRegistry = converted;
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            repairCalls = fakeCalls;
            for (stop = 1; stop <= repairCalls; ++stop) {
                fakeRegistry = converted;
                CHECK(fakeCommand("repair", NULL, stop) == -1);
                CHECK(fakeCommand("repair", NULL, 0) == 0);
                CHECK(fakeCommand("unregister", NULL, 0) == 0);
                fakeClean(&initial);
            }
            printf("KMDF fake registry service DELETE recovery: %u repair interruption points\n", repairCalls);
        }
    }
}

static void fakeHostAdmission(void)
{
    static const char *const commands[] = { "register", "trace", "trace", "repair", "unregister" };
    static const char *const options[] = { "1", "on", "off", NULL, NULL };
    static const char older[] = "HOSTCTL and WDMHOST must come from the same build for KMDF registry changes.\n";
    static const char busy[] = "WDMHOST is busy loading a driver or holding KMDF registry access. Try again.\n";
    static const struct {
        DWORD openError, ioctlError;
        const char *message;
    } cases[] = {
        { ERROR_FILE_NOT_FOUND, ERROR_SUCCESS, NULL },
        { ERROR_PATH_NOT_FOUND, ERROR_SUCCESS, NULL },
        { ERROR_SUCCESS, ERROR_INVALID_FUNCTION, older },
        { ERROR_SUCCESS, ERROR_NOT_SUPPORTED, older },
        { ERROR_SUCCESS, ERROR_BUSY, busy },
        { ERROR_SUCCESS, ERROR_SEM_TIMEOUT, busy },
        { ERROR_SUCCESS, ERROR_ACCESS_DENIED, "Could not acquire WDMHOST KMDF registry access (5).\n" },
        { ERROR_ACCESS_DENIED, ERROR_SUCCESS, "Cannot open WDMHOST for KMDF registry changes (5).\n" }
    };
    unsigned i, j;
    FakeRegistry initial, before, after;

    /* Keep the stubs referenced when this fixture is built against the old tool. */
    (void)CreateFile;
    (void)DeviceIoControl;
    (void)GetLastError;
    fakeSeed();
    initial = fakeRegistry;
    fakeHostOpenError = ERROR_SUCCESS;
    fakeStatus();
    CHECK(!fakeHostOpenCalls && !fakeHostAcquireCalls && !fakeHostReleaseCalls);
    fakeRequireHostHold = 1;
    for (i = 0; i < sizeof(commands) / sizeof(commands[0]); ++i) {
        before = fakeRegistry;
        CHECK(fakeCommand(commands[i], options[i], 0) == 0);
        CHECK(fakeHostOpenCalls == 1 && fakeHostAcquireCalls == 1 && fakeHostReleaseCalls == 1);
        CHECK(fakeRegistryOpens != 0);
        after = fakeRegistry;
        fakeRequireHostHold = 0;
        for (j = 0; j < sizeof(cases) / sizeof(cases[0]); ++j) {
            int rc;

            fakeRegistry = before;
            fakeHostOpenError = cases[j].openError;
            fakeHostIoctlError = cases[j].ioctlError;
            rc = fakeCommand(commands[i], options[i], 0);
            if (rc != !!cases[j].message || fakeHostOpenCalls != 1 ||
                fakeHostAcquireCalls != (unsigned)!cases[j].openError || fakeHostReleaseCalls)
                printf("Host admission for %s%s%s, open error %lu, acquire error %lu, exit %d\n",
                       commands[i], options[i] ? " " : "", options[i] ? options[i] : "",
                       (unsigned long)cases[j].openError, (unsigned long)cases[j].ioctlError, rc);
            CHECK(rc == !!cases[j].message);
            CHECK(fakeHostOpenCalls == 1 && fakeHostAcquireCalls == (unsigned)!cases[j].openError &&
                  !fakeHostReleaseCalls);
            if (cases[j].message) {
                CHECK(!fakeRegistryOpens && !memcmp(&fakeRegistry, &before, sizeof(before)));
                CHECK(!strcmp(fakeOutput, cases[j].message));
            } else {
                CHECK(fakeRegistryOpens && !memcmp(&fakeRegistry, &after, sizeof(after)));
            }
        }
        fakeRegistry = after;
        fakeHostOpenError = fakeHostIoctlError = ERROR_SUCCESS;
        fakeRequireHostHold = 1;
    }
    fakeClean(&initial);
    CHECK(fakeCommand("trace", "on", 0) == 1);
    CHECK(fakeHostReleaseCalls == 1);
    fakeRegistry = initial;
    CHECK(fakeCommand("register", "1", 0) == 0);
    fakeDeniedOpen = fakePath(1, KMDF_OWN_KEY, 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(fakeHostReleaseCalls == 1);
    fakeDeniedOpen = 0;
    fakeHostReleaseError = 1;
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    CHECK(fakeHostReleaseCalls == 1 && !fakeHostHeld);
    fakeHostReleaseError = fakeRequireHostHold = 0;
    puts("KMDF fake registry host admission: all mutating commands, status, absent host, old host, busy and error");
}
static int fakeWdmCommand(DWORD version, const char *choice, unsigned failMask)
{
    char *argv[] = {"HOSTCTL", "wdm120", (char *)choice};
    unsigned i;
    int result;

    fakeVersion = version;
    fakeOutputBytes = fakeWdmAttemptCount = 0;
    fakeWdmFailMask = failMask;
    fakeOutput[0] = '\0';
    result = wdm120(choice ? 3 : 2, argv);
    fakeWdmFailMask = 0;
    for (i = 0; i < sizeof(fakeHandleStorage) / sizeof(fakeHandleStorage[0]); ++i)
        CHECK(!fakeHandleStorage[i].open);
    return result;
}

static void fakeWdmValue(unsigned key, DWORD expected)
{
    const FakeValue *value = fakeValue(key, "WdmApproximate", 0);
    DWORD actual = 0;
    CHECK(value && value->type == REG_DWORD && value->bytes == sizeof(actual));
    if (value && value->bytes == sizeof(actual)) memcpy(&actual, value->data, sizeof(actual));
    CHECK(actual == expected);
}

static void fakeWdm120KmdfFloor(void)
{
    const DWORD versions[] = {4, 0x3303};
    char *cap[] = {"HOSTCTL", "maxlevel", "wdm", "1.20"};
    char *invalidDotted[] = {"HOSTCTL", "maxlevel", "wdm", "6.00"};
    char *invalidShort[] = {"HOSTCTL", "maxlevel", "wdm", "600"};
    char *automatic[] = {"HOSTCTL", "maxlevel", "wdm", "auto"};
    unsigned i, host, root, mapping, journal, abandoned;
    DWORD ceiling, bytes, type;
    const char *key;
    HKEY h;

    fakeExpectedWait = 60000;
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        fakeSeed();
        CHECK(HcWdm120Key(versions[i], &key));
        host = fakePath(1, key, 1);
        fakeSetNumber(host, "WdmApproximate", 2);
        mapping = fakePath(1, HC_KMDF_MS_MAPPING, 1);
        h = fakeHandle(mapping, KEY_WRITE);
        CHECK(RegSetValueEx(h, "Service", 0, REG_SZ, (const BYTE *)"Wdf01000", 9) == ERROR_SUCCESS);
        RegCloseKey(h);
        fakePath(1, KMDF_SERVICE_PATH, 1);
        CHECK(fakeWdmCommand(versions[i], "off", 0) == 1);
        CHECK(strstr(fakeOutput, "Remove Microsoft's KMDF before choosing a WDM level below 6.00."));
        CHECK(!fakeWdmAttemptCount && !fakeLocked);
        fakeWdmValue(host, 2);

        root = fakePath(1, WK_WDF_ROOT_A, 1);
        h = fakeHandle(root, KEY_WRITE);
        CHECK(RegSetValueEx(h, "Route", 0, REG_SZ, (const BYTE *)"microsoft", 10) == ERROR_SUCCESS);
        RegCloseKey(h);
        CHECK(fakeWdmCommand(versions[i], "on", 0) == 1 && !fakeWdmAttemptCount);
        fakeSetNumber(host, "WdmMaxLevel", 0x110);
        fakeOutputBytes = 0;
        fakeOutput[0] = '\0';
        CHECK(maxLevel(4, cap) == 1 && !fakeLocked);
        CHECK(strstr(fakeOutput, "Remove Microsoft's KMDF before choosing a WDM level below 6.00."));
        CHECK(maxLevel(4, invalidDotted) == 2);
        CHECK(maxLevel(4, invalidShort) == 2);
        h = fakeHandle(host, KEY_READ);
        bytes = sizeof(ceiling);
        CHECK(RegQueryValueEx(h, "WdmMaxLevel", NULL, &type, (BYTE *)&ceiling, &bytes) == ERROR_SUCCESS &&
              type == REG_DWORD && bytes == sizeof(ceiling) && ceiling == 0x110);
        RegCloseKey(h);
        h = fakeHandle(root, KEY_WRITE);
        CHECK(RegSetValueEx(h, "PendingRoute", 0, REG_SZ, (const BYTE *)"own", 4) == ERROR_SUCCESS);
        RegCloseKey(h);
        CHECK(fakeWdmCommand(versions[i], "off", 0) == 1 && !fakeWdmAttemptCount);
        CHECK(maxLevel(4, automatic) == 0 && !fakeValue(host, "WdmMaxLevel", 0));
        fakeWdmValue(host, 2);
        CHECK(fakeWdmCommand(versions[i], "600", 0) == 0);
        fakeWdmValue(host, 2);

        h = fakeHandle(root, KEY_WRITE);
        CHECK(RegSetValueEx(h, "Route", 0, REG_SZ, (const BYTE *)"own", 4) == ERROR_SUCCESS);
        CHECK(RegSetValueEx(h, "PendingRoute", 0, REG_SZ, (const BYTE *)"microsoft", 10) == ERROR_SUCCESS);
        RegCloseKey(h);
        CHECK(fakeWdmCommand(versions[i], "off", 0) == 1 && !fakeWdmAttemptCount);
        h = fakeHandle(root, KEY_WRITE);
        CHECK(RegDeleteValue(h, "PendingRoute") == ERROR_SUCCESS);
        RegCloseKey(h);
        CHECK(RegCreateKeyEx(HKEY_LOCAL_MACHINE, WKWDFX_NT_KEY, 0, NULL,
              REG_OPTION_NON_VOLATILE, KEY_WRITE, NULL, &h, NULL) == ERROR_SUCCESS);
        journal = h->key;
        CHECK(RegSetValueEx(h, WKWDFX_PENDING_NAME, 0, REG_BINARY,
                           (const BYTE *)"pending", 7) == ERROR_SUCCESS);
        RegCloseKey(h);
        for (abandoned = 0; abandoned <= 1; ++abandoned) {
            fakeAbandoned = abandoned;
            CHECK(fakeWdmCommand(versions[i], "on", 0) == 1 && !fakeWdmAttemptCount);
            CHECK(!fakeAbandoned && !fakeLocked);
            CHECK(strstr(fakeOutput, "A WKWDFX transaction is pending."));
            fakeWdmValue(host, 2);
        }
        fakeDeniedOpen = journal;
        fakeWaitMilliseconds = 0;
        CHECK(fakeWdmCommand(versions[i], "on", 0) == 1 && !fakeWdmAttemptCount && !fakeLocked);
        CHECK(fakeWaitMilliseconds == 60000);
        CHECK(strstr(fakeOutput, "Could not check the WKWDFX pending journal (error 5)."));
        CHECK(!strstr(fakeOutput, "Could not check the KMDF route"));
        fakeDeniedOpen = 0;

        h = fakeHandle(journal, KEY_WRITE);
        CHECK(RegDeleteValue(h, WKWDFX_PENDING_NAME) == ERROR_SUCCESS);
        RegCloseKey(h);
        CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, WKWDFX_NT_KEY) == ERROR_SUCCESS);
        fakeWaitTimeout = 1;
        CHECK(fakeWdmCommand(versions[i], "on", 0) == 1);
        CHECK(fakeWaitMilliseconds == 60000 && !fakeLocked && !fakeWdmAttemptCount);
        CHECK(strstr(fakeOutput, "Timed out waiting for the KMDF route mutex."));
        fakeWaitTimeout = 0;
        fakeWdmValue(host, 2);
        fakeAbandoned = 1;
        CHECK(fakeWdmCommand(versions[i], "on", 0) == 0);
        CHECK(!fakeAbandoned && !fakeLocked);
        fakeWdmValue(host, 1);
        CHECK(maxLevel(4, cap) == 0 && fakeValue(host, "WdmMaxLevel", 0));

        CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, WK_WDF_ROOT_A) == ERROR_SUCCESS);
        CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, HC_KMDF_MS_MAPPING) == ERROR_SUCCESS);
        CHECK(fakeWdmCommand(versions[i], "off", 0) == 0);
        CHECK(!fakeValue(host, "WdmApproximate", 0) && !fakeLocked);
    }
    fakeExpectedWait = INFINITE;
    puts("WDM selector: Microsoft KMDF floor, pending switch, own route and no KMDF");
}

static void fakeWdm120Selector(void)
{
    const DWORD versions[] = {5, 0x0105, 0x0205, 6};
    const DWORD denied[] = {0x80000a04UL, 0x80005a04UL, 0x0305, 0x0106};
    const char *software, *system;
    unsigned i, sw, sys, native;
    FakeValue *value;

    CHECK(!HcWdm120Key(5, &software));
    CHECK(HcWdm120BootKey(5, &system));
    CHECK(wdm120SoftwareView(4) == 0 && wdm120SoftwareView(5) == 0);
    CHECK(wdm120SoftwareView(0x0105) == KEY_WOW64_64KEY);
    CHECK(wdm120SoftwareView(0x0205) == KEY_WOW64_64KEY);
    CHECK(wdm120SoftwareView(6) == KEY_WOW64_64KEY);
    CHECK(wdm120SoftwareView(0x0106) == 0);
    for (i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        fakeSeed();
        sw = fakePath(1, software, 1);
        CHECK(fakeWdmCommand(versions[i], "on", 0) == 0);
        sys = fakePath(1, system, 0);
        fakeWdmValue(sys, 1);
        fakeWdmValue(sw, 1);
        CHECK(!fakePath(1, WDM120_MARK_KEY, 0));
        CHECK(fakeWdmCommand(versions[i], "600", 0) == 0);
        CHECK(strstr(fakeOutput, "WdmApproximate is 6.00.") != NULL);
        CHECK(strstr(fakeOutput, i ? "next load of each adopted driver" : "at the latest at the next start") != NULL);
        sys = fakePath(1, system, 0);
        fakeWdmValue(sys, 2);
        fakeWdmValue(sw, 2);
        CHECK(fakeWdmAttemptCount == 2 && fakeWdmAttempts[0] == sys && fakeWdmAttempts[1] == sw);
        CHECK(!fakePath(1, WDM120_MARK_KEY, 0));
        CHECK(fakeWdmCommand(versions[i], NULL, 0) == 0 && strstr(fakeOutput, "is 6.00."));
        CHECK(fakeWdmCommand(versions[i], "off", 0) == 0);
        CHECK(!fakeValue(sw, "WdmApproximate", 0) && !fakeValue(sys, "WdmApproximate", 0));
    }
    for (i = 0; i < sizeof(denied) / sizeof(denied[0]); ++i) {
        CHECK(fakeWdmCommand(denied[i], "600", 0) == 2);
        CHECK(strstr(fakeOutput, "[on|off]") && !fakeWdmAttemptCount);
    }

    fakeSeed();
    sw = fakePath(1, software, 1);
    fakeSetNumber(sw, "WdmApproximate", 1);
    fakeVistaOptIn = 0;
    CHECK(fakeWdmCommand(6, "600", 0) == 2 &&
          strstr(fakeOutput, "requires 32-bit Windows Vista") && !strstr(fakeOutput, "NDIS"));
    CHECK(!fakeWdmAttemptCount && !fakePath(1, WDM120_MARK_KEY, 0) && !fakePath(1, system, 0));
    fakeWdmValue(sw, 1);

    fakeSeed();
    CHECK(fakeWdmCommand(5, "600", 0) == 1 && !fakeWdmAttemptCount);
    CHECK(!fakePath(1, "Software\\WdmKit", 0) && !fakePath(1, system, 0));
    sys = fakePath(1, system, 1);
    fakeSetNumber(sys, "WdmApproximate", 2);
    fakeWdmKmdfUse = HC_INUSE_FOUND;
    CHECK(fakeWdmCommand(5, "off", 0) == 1 && fakeValue(sys, "WdmApproximate", 0));
    fakeWdmKmdfUse = HC_INUSE_UNREADABLE;
    CHECK(fakeWdmCommand(5, "off", 0) == 1 && fakeValue(sys, "WdmApproximate", 0));
    fakeWdmKmdfUse = HC_INUSE_NONE;
    CHECK(fakeWdmCommand(5, "off", 0) == 0 && !fakeValue(sys, "WdmApproximate", 0));
    CHECK(!fakePath(1, "Software\\WdmKit", 0));
    fakePath(1, WDM120_MARK_KEY, 1);
    CHECK(fakeWdmCommand(5, "600", 0) == 1 && strstr(fakeOutput, "nothing changed"));
    CHECK(fakeWdmCommand(5, "off", 0) == 1 && !fakeWdmAttemptCount);
    sw = fakePath(1, software, 1);
    CHECK(fakeWdmCommand(5, "600", 0) == 1 && !fakeWdmAttemptCount);
    CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, WDM120_MARK_KEY) == ERROR_SUCCESS);

    fakeSetNumber(sw, "WdmApproximate", 2);
    CHECK(fakeWdmCommand(5, NULL, 0) == 0 && strstr(fakeOutput, "is 6.00."));
    fakeSetNumber(sys, "WdmApproximate", 1);
    CHECK(fakeWdmCommand(5, NULL, 0) == 0 && strstr(fakeOutput, "is on."));
    value = fakeValue(sys, "WdmApproximate", 0);
    value->type = REG_BINARY;
    value->bytes = 7;
    value->data[6] = 0xa5;
    CHECK(fakeWdmCommand(5, NULL, 0) == 0 && strstr(fakeOutput, "is off."));
    CHECK(fakeWdmCommand(5, "600", 2) == 1 && strstr(fakeOutput, "nothing changed"));
    CHECK(fakeWdmAttemptCount == 3 && fakeWdmAttempts[0] == sys &&
          fakeWdmAttempts[1] == sw && fakeWdmAttempts[2] == sys);
    CHECK(value->type == REG_BINARY && value->bytes == 7 && value->data[6] == 0xa5);
    fakeWdmValue(sw, 2);
    CHECK(fakeWdmCommand(5, "600", 6) == 1 && strstr(fakeOutput, "could not be put back"));
    fakeWdmValue(sys, 2);
    CHECK(fakeWdmCommand(5, "off", 0) == 0);
    CHECK(fakeWdmCommand(5, "600", 2) == 1 && strstr(fakeOutput, "nothing changed"));
    CHECK(!fakeValue(sys, "WdmApproximate", 0));
    CHECK(fakeWdmCommand(5, NULL, 0) == 0 && strstr(fakeOutput, "is off."));

    fakeSeed();
    fakeSplitSoftware = 1;
    sw = fakePath(1, software, 1);
    fakeSetNumber(sw, "WdmApproximate", 1);
    CHECK(fakeWdmCommand(0x0205, NULL, 0) == 0 && strstr(fakeOutput, "is off."));
    CHECK(fakeWdmCommand(0x0205, "off", 0) == 0);
    CHECK(fakeWdmCommand(0x0205, "600", 1) == 1 && fakeWdmAttemptCount == 1);
    CHECK(!fakePath(1, fakeSoftwarePath(software, KEY_WOW64_64KEY), 0));
    CHECK(!fakePath(1, system, 0));
    CHECK(fakeWdmCommand(0x0205, "600", 2) == 1 && strstr(fakeOutput, "nothing changed"));
    CHECK(!fakePath(1, system, 0));
    CHECK(!fakePath(1, fakeSoftwarePath(software, KEY_WOW64_64KEY), 0));
    fakeWdmValue(sw, 1);
    CHECK(fakeWdmCommand(0x0205, "600", 0) == 0);
    native = fakePath(1, fakeSoftwarePath(software, KEY_WOW64_64KEY), 0);
    CHECK(native && native != sw);
    fakeWdmValue(native, 2);
    fakeWdmValue(sw, 1);
    CHECK(fakeWdmCommand(0x0205, "off", 0) == 0);
    CHECK(!fakeValue(native, "WdmApproximate", 0));
    fakeWdmValue(sw, 1);
    puts("WDM selector: supported versions, SYSTEM priority, rollback, kit mark and SOFTWARE view");
}


static void fakeRecoveryCases(void)
{
    static const char *commands[] = { "register", "unregister", "trace" };
    static const char *options[] = { "1", NULL, "on" };
    FakeRegistry initial, changed;
    const FakeValue *value;
    unsigned service, i, j;
    DWORD number;

    fakeSeed();
    initial = fakeRegistry;
    if (fakeStopAtService("register", "1", HC_KMDF_CREATE)) {
        fakeStatus();
        CHECK(strstr(fakeOutput, "Pending KMDF change at HKLM\\" KMDF_SERVICE_PATH) != NULL);
        CHECK(fakeCommand("register", "1", 0) == 0);
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        fakeClean(&initial);
    }
    fakeSeed();
    if (fakeStopAtService("register", "1", HC_KMDF_SET)) {
        changed = fakeRegistry;
        for (i = 0; i < 3; ++i) {
            fakeRegistry = changed;
            service = fakePath(1, KMDF_SERVICE_PATH, 0);
            if (i == 0) fakeSetNumber(service, "Foreign", 41);
            if (i == 1) fakePath(service, "ForeignChild", 1);
            if (i == 2) fakeSetNumber(service, "Type", 41);
            fakeStatus();
            CHECK(strstr(fakeOutput, "Unproven KMDF ownership") != NULL);
            CHECK(fakeCommand("register", "1", 0) == 1);
            CHECK(strstr(fakeOutput, "Contents differ from the intent") != NULL);
            CHECK(strstr(fakeOutput, "The record is kept. Run HOSTCTL kmdf repair") != NULL);
            fakeStatus();
            CHECK(strstr(fakeOutput, "Unproven KMDF ownership") != NULL);
            /* unregister goes on past the key, keeps its record and fails */
            CHECK(fakeCommand("unregister", NULL, 0) == 1);
            CHECK(strstr(fakeOutput, "HKLM\\" KMDF_SERVICE_PATH ": unregister failed (13)") != NULL);
            CHECK(fakeValue(fakePath(1, KMDF_OWN_KEY, 0), "Service", 0) != NULL);
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            CHECK(strstr(fakeOutput, "could not be proven") != NULL);
            CHECK(strstr(fakeOutput, "HOSTCTL may have created this key") != NULL);
            CHECK(strstr(fakeOutput, "HKLM\\" KMDF_SERVICE_PATH ": record dropped (ownership cleared)") != NULL);
            CHECK(fakeValue(fakePath(1, KMDF_OWN_KEY, 0), "Service", 0) == NULL);
            CHECK(fakeCommand("unregister", NULL, 0) == 0);
            CHECK(fakePath(1, KMDF_SERVICE_PATH, 0) == service);
            if (i == 0) CHECK(fakeValue(service, "Foreign", 0) != NULL);
            if (i == 1) CHECK(fakePath(service, "ForeignChild", 0) != 0);
            if (i == 2) {
                value = fakeValue(service, "Type", 0);
                CHECK(value && value->bytes == sizeof(number));
                if (value && value->bytes == sizeof(number)) {
                    memcpy(&number, value->data, sizeof(number));
                    CHECK(number == 41);
                }
            }
        }
    }
    for (i = 0; i < 2; ++i) {
        fakeSeed();
        CHECK(fakeCommand("register", "1", 0) == 0);
        if (!fakeStopAtService("unregister", NULL, i ? HC_KMDF_DROP : HC_KMDF_DELETE)) continue;
        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        fakeSetNumber(service, i ? "Foreign" : "Type", 41);
        fakeStatus();
        CHECK(strstr(fakeOutput, i ? "(key) (target changed)" : "Type (target changed)") != NULL);
        for (j = 0; j < sizeof(commands) / sizeof(commands[0]); ++j) {
            CHECK(fakeCommand(commands[j], options[j], 0) == 1);
            CHECK(strstr(fakeOutput, i ? "(key)" : "Type") != NULL);
            CHECK(strstr(fakeOutput, "The record is kept. Run HOSTCTL kmdf repair") != NULL);
        }
        CHECK(fakeCommand("repair", NULL, 0) == 0);
        CHECK(strstr(fakeOutput, "record dropped (ownership cleared)") != NULL);
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        CHECK(fakePath(1, KMDF_SERVICE_PATH, 0) == service);
        value = fakeValue(service, i ? "Foreign" : "Type", 0);
        CHECK(value && value->bytes == sizeof(number));
        if (value && value->bytes == sizeof(number)) {
            memcpy(&number, value->data, sizeof(number));
            CHECK(number == 41);
        }
    }
    puts("KMDF fake registry recovery: exact adoption, foreign contents and deletion conflicts");
}

static void fakeLegacyLedger(void)
{
    FakeRegistry initial;
    FakeValue *value;
    DWORD version = 1;
    unsigned ledger, i;

    fakeSeed();
    initial = fakeRegistry;
    CHECK(fakeCommand("register", "1", 0) == 0);
    ledger = fakePath(1, KMDF_OWN_KEY, 0);
    for (i = 0; i < sizeof(fakeRegistry.values) / sizeof(fakeRegistry.values[0]); ++i) {
        value = &fakeRegistry.values[i];
        if (value->key != ledger) continue;
        memcpy(value->data + offsetof(KMDF_RECORD, Version), &version, sizeof(version));
        value->bytes = !strcmp(value->name, "Service") ? sizeof(KMDF_OWNERSHIP)
            : offsetof(KMDF_RECORD, Data) + HC_KMDF_DATA_SIZE;
    }
    fakeStatus();
    CHECK(fakeCommand("trace", "on", 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeClean(&initial);
    puts("KMDF fake registry legacy ledger: ownership-only and version 1 records");
}

static void fakeFrameworkDelete(void)
{
    static const char remedy[] =
        "After checking the service with HOSTCTL kmdf status, you can give up ownership "
        "of the service by manually deleting the Service value under HKLM\\" KMDF_OWN_KEY ".\n";
    static const char *const names[] = { "MajorVersion", "MinorVersion", "BuildNumber" };
    static const char *const orders[] = { "trace before load", "load without trace", "load before trace" };
    FakeRegistry initial, loaded, interrupted, pending;
    unsigned order, key, service, wdf, ledger, stop, calls, i, j, repairs, conflicts, seen;
    const FakeValue *value;
    int rc;
    HKEY handle;
    DWORD number = 1;

    for (order = 0; order < 3; ++order) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        if (order == 0) CHECK(fakeCommand("trace", "on", 0) == 0);
        key = fakePath(1, KMDF_PARAMETERS, 1);
        for (i = 0; i < 3; ++i) fakeSetNumber(key, names[i], i + 1);
        if (order == 2) {
            /* Exercise a non-volatile framework-made Parameters separately
             * from the real volatile-parent refusal. */
            CHECK(!fakeRegistry.keys[key].volatileKey);
            CHECK(fakeCommand("trace", "on", 0) == 0);
        }
        loaded = fakeRegistry;

        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        fakeSetNumber(service, "Foreign", 41);
        CHECK(fakeCommand("unregister", NULL, 0) == 1);
        for (i = 0; i < 3; ++i) {
            if (!fakeValue(key, names[i], 0))
                printf("Framework %s changed with a stale service (%s)\n", names[i], orders[order]);
            CHECK(fakeValue(key, names[i], 0) != NULL);
        }
        if (order != 1) {
            /* A recorded trace means Parameters predates this service write. */
            fakeRegistry = loaded;
            fakeSetNumber(service, "Type", 1);
            CHECK(fakeCommand("unregister", NULL, 0) == 1);
            for (i = 0; i < 3; ++i) CHECK(fakeValue(key, names[i], 0) != NULL);
        }

        fakeRegistry = loaded;
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        calls = fakeCalls;
        if (fakePath(1, KMDF_SERVICE_PATH, 0))
            printf("Framework cleanup left the service (%s)\n", orders[order]);
        CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0));
        fakeClean(&initial);
        CHECK(fakeCommand("register", "1", 0) == 0);

        repairs = conflicts = seen = 0;
        for (stop = 1; stop <= calls; ++stop) {
            fakeRegistry = loaded;
            CHECK(fakeCommand("unregister", NULL, stop) == -1);
            fakeStatus();
            if (strstr(fakeOutput, "(framework version)")) {
                unsigned remaining = 0;
                CHECK(strstr(fakeOutput, "Unproven KMDF ownership") == NULL);
                interrupted = fakeRegistry;
                if (!repairs) pending = interrupted;
                for (i = 0; i < 3; ++i)
                    if (fakeValue(key, names[i], 0)) ++remaining;
                seen |= 1U << (fakePath(1, KMDF_PARAMETERS, 0) ? remaining : 4);
                CHECK(fakeCommand("repair", NULL, 0) == 0);
                CHECK(fakeCommand("register", "1", 0) == 0);
                for (i = 0; i < 3; ++i) CHECK(!fakeValue(key, names[i], 0));
                ++repairs;
                fakeRegistry = interrupted;
                if (fakePath(1, KMDF_PARAMETERS, 0)) {
                    /* The bytes still match but the original service proof is gone. */
                    fakeSetNumber(service, "Type", 1);
                    CHECK(fakeCommand("repair", NULL, 0) == 1);
                    if (!conflicts && !order) CHECK(strstr(fakeOutput, remedy) != NULL);
                    CHECK(fakeCommand("unregister", NULL, 0) == 1);
                    CHECK(strstr(fakeOutput, "unregister failed (13)") != NULL);
                    ledger = fakePath(1, KMDF_OWN_KEY, 0);
                    CHECK(fakeValue(ledger, "Service", 0));
                    CHECK(fakePath(1, KMDF_PARAMETERS, 0) == key);
                    for (i = 0, j = 0; i < 3; ++i)
                        if (fakeValue(key, names[i], 0)) ++j;
                    CHECK(j == remaining);
                    if (!conflicts && !order) {
                        printf("%s", fakeOutput);
                        handle = fakeHandle(ledger, KEY_WRITE);
                        CHECK(RegDeleteValue(handle, "Service") == ERROR_SUCCESS);
                        RegCloseKey(handle);
                        CHECK(fakeCommand("repair", NULL, 0) == 0);
                        CHECK(!fakeValue(ledger, "Service", 0) && fakeValue(service, "Type", 0));
                    }
                    ++conflicts;
                    fakeRegistry = interrupted;
                }
            }
            rc = fakeCommand("unregister", NULL, 0);
            if (rc || fakePath(1, KMDF_SERVICE_PATH, 0)) {
                printf("Framework %s could not resume after call %u (%d)\n%s", orders[order], stop, rc, fakeOutput);
                CHECK(!rc && !fakePath(1, KMDF_SERVICE_PATH, 0));
                break;
            }
            fakeClean(&initial);
        }
        CHECK(seen == (order == 0 ? 0x0f : 0x1f));
        printf("KMDF fake registry framework %s: %u interruption points, %u pending repairs, %u write-time conflicts\n",
               orders[order], calls, repairs, conflicts);
        if (!repairs) continue;

        for (i = 0; i < 8; ++i) {
            fakeRegistry = pending;
            handle = fakeHandle(key, KEY_WRITE);
            for (j = 0; j < 3; ++j)
                if (i & (1U << j)) CHECK(RegDeleteValue(handle, names[j]) == ERROR_SUCCESS);
            RegCloseKey(handle);
            CHECK(fakeCommand("unregister", NULL, 0) == 0);
            fakeClean(&initial);
        }
        for (i = 0; i < 5; ++i) {
            fakeRegistry = pending;
            if (i == 0) fakeSetNumber(key, "Foreign", 41);
            if (i == 1) fakePath(key, "ForeignChild", 1);
            if (i == 2) {
                handle = fakeHandle(key, KEY_WRITE);
                CHECK(RegSetValueEx(handle, names[0], 0, REG_BINARY, (const BYTE *)&number,
                                    sizeof(number)) == ERROR_SUCCESS);
                RegCloseKey(handle);
            }
            if (i == 3) fakeSetNumber(service, "Type", 1);
            if (i == 4) fakeSetNumber(fakePath(key, "Wdf", 1), "Foreign", 41);
            fakeStatus();
            CHECK(strstr(fakeOutput, "(framework version) (target changed)") != NULL);
            interrupted = fakeRegistry;
            CHECK(fakeCommand("unregister", NULL, 0) == 1);
            CHECK(strstr(fakeOutput, "unregister failed (13)") != NULL);
            CHECK(fakeCommand("repair", NULL, 0) == 1);
            CHECK(strstr(fakeOutput, "repair failed (13)") != NULL);
            if (order == 0 && i == 0) {
                CHECK(strstr(fakeOutput, "Pending KMDF framework deletion conflicts at HKLM\\" KMDF_SERVICE_PATH ".") != NULL);
                CHECK(strstr(fakeOutput, "Check HOSTCTL kmdf status.") != NULL);
                CHECK(strstr(fakeOutput, "MajorVersion, MinorVersion and BuildNumber") != NULL);
                CHECK(strstr(fakeOutput, "Parameters\\Wdf") != NULL);
                CHECK(strstr(fakeOutput, "Run HOSTCTL kmdf repair") == NULL);
                puts("KMDF fake registry framework conflict: repair keeps the intent and explains how to correct the contents");
            }
            ledger = fakePath(1, KMDF_OWN_KEY, 0);
            wdf = fakePath(key, "Wdf", 0);
            CHECK(!memcmp(&fakeRegistry.keys[service], &interrupted.keys[service], sizeof(FakeKey)));
            CHECK(!memcmp(&fakeRegistry.keys[key], &interrupted.keys[key], sizeof(FakeKey)));
            CHECK(!memcmp(&fakeRegistry.keys[wdf], &interrupted.keys[wdf], sizeof(FakeKey)));
            for (j = 0; j < sizeof(interrupted.values) / sizeof(interrupted.values[0]); ++j) {
                value = &interrupted.values[j];
                if (value->key == service || value->key == key || (wdf && value->key == wdf) ||
                    (value->key == ledger && (!strcmp(value->name, "Service") ||
                     !strcmp(value->name, "TraceParameters") || !strcmp(value->name, "TraceWdf"))))
                    CHECK(!memcmp(&fakeRegistry.values[j], value, sizeof(*value)));
            }
            if (order == 0 && i == 0) {
                fakeStatus();
                CHECK(strstr(fakeOutput, "  value Foreign\n") != NULL);
                handle = fakeHandle(key, KEY_WRITE);
                CHECK(RegDeleteValue(handle, "Foreign") == ERROR_SUCCESS);
                RegCloseKey(handle);
                CHECK(fakeCommand("repair", NULL, 0) == 0);
            }
        }
    }
    puts("KMDF fake registry framework replay: all eight value subsets and five foreign edits per load order");
}

static void fakeFrameworkReadErrors(void)
{
    static const LONG errors[] = { ERROR_ACCESS_DENIED, ERROR_NOT_ENOUGH_MEMORY };
    unsigned i, writes;
    char expected[160];
    FakeValue *record;

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    writes = fakeWrites;
    fakeServiceReadKey = fakePath(1, KMDF_OWN_KEY, 0);
    for (i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i) {
        fakeServiceReadError = errors[i];
        CHECK(fakeCommand("status", NULL, 0) == 1);
        sprintf(expected, "KMDF registry operation failed (%ld)\n", errors[i]);
        CHECK(strstr(fakeOutput, expected) != NULL);
        CHECK(fakeServiceReadError == ERROR_SUCCESS && fakeWrites == writes);
        fakeServiceReadError = errors[i];
        CHECK(fakeCommand("repair", NULL, 0) == 1);
        sprintf(expected, KMDF_SERVICE_PATH ": repair failed (%ld)\n", errors[i]);
        CHECK(strstr(fakeOutput, expected) != NULL);
        sprintf(expected, "KMDF registry operation failed (%ld)\n", errors[i]);
        CHECK(strstr(fakeOutput, expected) != NULL);
        CHECK(fakeServiceReadError == ERROR_SUCCESS && fakeWrites == writes);
    }
    record = fakeValue(fakeServiceReadKey, "Service", 0);
    CHECK(record != NULL);
    if (record) record->type = REG_DWORD;
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(strstr(fakeOutput, "record dropped (unreadable)") != NULL);
    CHECK(fakeValue(fakePath(1, KMDF_SERVICE_PATH, 0), "Type", 0) != NULL);
    puts("KMDF fake registry framework inspection: status and repair report access and memory errors");
    puts("KMDF fake registry framework inspection: repair still clears an unreadable ordinary record");
}

static void fakeCleanStatus(void)
{
    fakeSeed();
    CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0));
    CHECK(!fakePath(1, KMDF_OWN_KEY, 0));
    fakeStatus();
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH " is absent\n") != NULL);
    puts("KMDF fake registry status: no Wdf01000 service or ledger, success without writes");
}

static unsigned fakeLoadVolatileParameters(void)
{
    unsigned key = fakePath(1, KMDF_PARAMETERS, 1);

    fakeRegistry.keys[key].volatileKey = 1;
    fakeSetNumber(key, "MajorVersion", 1);
    fakeSetNumber(key, "MinorVersion", 9);
    fakeSetNumber(key, "BuildNumber", 7600);
    return key;
}

static void fakeVolatileTrace(void)
{
    static const char expected[] = "Cannot create HKLM\\" KMDF_PARAMETERS "\\Wdf (1021). "
        "The framework made Parameters a volatile key when it loaded. "
        "After a restart, turn tracing on before the framework loads and before any KMDF driver starts.\n";
    static const char diagnosticsPath[] = KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics";
    static const char *const prior[] = {"absent", "foreign", "HOSTCTL-owned off"};
    static const char *const recovery[] = {"trace", "repair", "unregister"};
    FakeRegistry initial, before;
    FakeValue original;
    const FakeValue *value;
    unsigned key, ledger, diagnostics, state, step, stop, calls;
    int cleanChecks, rc;

    for (state = 0; state < 3; ++state) {
        fakeSeed();
        if (state == 1) fakeSetNumber(fakePath(1, diagnosticsPath, 1), "DbgPrintOn", 41);
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        key = fakeLoadVolatileParameters();
        if (state == 2) CHECK(fakeCommand("trace", "off", 0) == 0);
        diagnostics = fakePath(1, diagnosticsPath, 0);
        value = diagnostics ? fakeValue(diagnostics, "DbgPrintOn", 0) : NULL;
        memset(&original, 0, sizeof(original));
        if (value) original = *value;
        CHECK(!!original.key == (state != 0));
        before = fakeRegistry;
        CHECK(fakeCommand("trace", "on", 0) == ERROR_CHILD_MUST_BE_VOLATILE);
        calls = fakeCalls;
        CHECK(!strcmp(fakeOutput, expected));
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        CHECK(!fakePath(key, "Wdf", 0));
        CHECK(!fakeValue(ledger, "TraceParameters", 0));
        CHECK(!fakeValue(ledger, "TraceWdf", 0));
        CHECK(!!fakeValue(ledger, "TraceDiagnostics", 0) == (state == 2));
        for (step = 0; step < 3; ++step) {
            cleanChecks = failures;
            for (stop = 1; stop <= calls; ++stop) {
                fakeRegistry = before;
                CHECK(fakeCommand("trace", "on", stop) == -1);
                fakeStatus();
                rc = fakeCommand(recovery[step], step == 0 ? "on" : NULL, 0);
                CHECK(rc == (step == 0 ? ERROR_CHILD_MUST_BE_VOLATILE : 0));
                if (!step) CHECK(!strcmp(fakeOutput, expected));
                diagnostics = fakePath(1, diagnosticsPath, 0);
                value = diagnostics ? fakeValue(diagnostics, "DbgPrintOn", 0) : NULL;
                if (original.key && (step != 2 || state == 1))
                    CHECK(value && value->type == original.type && value->bytes == original.bytes &&
                          !memcmp(value->data, original.data, original.bytes));
                else
                    CHECK(!value);
                if (failures != cleanChecks) {
                    printf("Volatile trace on, %s before command, %s after interruption %u\n",
                           prior[state], recovery[step], stop);
                    break;
                }
                fakeStatus();
                CHECK(strstr(fakeOutput, "Pending KMDF change") == NULL);
                CHECK(fakeCommand("unregister", NULL, 0) == 0);
                fakeClean(&initial);
            }
        }
        printf("KMDF fake registry volatile trace on, %s: %u interruption points each for retry, repair and unregister\n",
               prior[state], calls);
    }
}

static void fakeVolatileTraceCheckpointError(void)
{
    unsigned key, diagnostics, ledger, i;
    static const char *const operation[] = {"on", "off"};
    const FakeValue *value;
    DWORD prior = 41;

    for (i = 0; i < sizeof(operation) / sizeof(operation[0]); ++i) {
        fakeSeed();
        diagnostics = fakePath(1, KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics", 1);
        fakeSetNumber(diagnostics, "DbgPrintOn", prior);
        CHECK(fakeCommand("register", "1", 0) == 0);
        key = fakeLoadVolatileParameters();
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        fakeDeniedDelete = ledger;
        fakeDeniedDeleteName = "TraceWdf";
        CHECK(fakeCommand("trace", operation[i], 0) == 1);
        printf("KMDF fake registry volatile trace %s, TraceWdf checkpoint denied\n%s",
               operation[i], fakeOutput);
        CHECK(!strcmp(fakeOutput, "KMDF registry operation failed (5)\n"));
        CHECK(!fakePath(key, "Wdf", 0));
        value = fakeValue(diagnostics, "DbgPrintOn", 0);
        CHECK(value && value->bytes == sizeof(prior) && !memcmp(value->data, &prior, sizeof(prior)));
        CHECK(fakeValue(ledger, "TraceWdf", 0) != NULL);
        fakeDeniedDelete = 0;
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        CHECK(!fakeValue(ledger, "TraceWdf", 0));
    }
}

static void fakeVolatileTraceOff(void)
{
    unsigned key, ledger, diagnostics;
    const FakeValue *value;
    DWORD number = 1;
    int rc;

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    key = fakeLoadVolatileParameters();
    diagnostics = fakePath(1, KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics", 1);
    fakeSetNumber(diagnostics, "DbgPrintOn", 1);
    rc = fakeCommand("trace", "off", 0);
    printf("KMDF fake registry volatile Parameters: trace off with no Parameters\\Wdf key, exit %d\n%s",
           rc, fakeOutput);
    CHECK(rc == 0);
    CHECK(!fakeOutput[0]);
    CHECK(!fakePath(key, "Wdf", 0));
    ledger = fakePath(1, KMDF_OWN_KEY, 0);
    CHECK(!fakeValue(ledger, "TraceWdf", 0));
    value = fakeValue(diagnostics, "DbgPrintOn", 0);
    CHECK(value && value->type == REG_DWORD && value->bytes == sizeof(number));
    if (value && value->bytes == sizeof(number))
        memcpy(&number, value->data, sizeof(number));
    CHECK(number == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
}

static void fakeFrameworkRepair(void)
{
    static const char *const cases[] = { "HOSTCTL Parameters", "framework Parameters, same service write time",
        "framework Parameters, changed service write time", "foreign extra value" };
    FakeRegistry initial, loaded;
    unsigned mode, ledger, key, service, calls, stop;
    int cleanChecks;

    for (mode = 0; mode < 4; ++mode) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        if (mode == 0 || mode == 3) CHECK(fakeCommand("trace", "on", 0) == 0);
        key = fakePath(1, KMDF_PARAMETERS, 0);
        if (key) {
            fakeSetNumber(key, "MajorVersion", 1);
            fakeSetNumber(key, "MinorVersion", 9);
            fakeSetNumber(key, "BuildNumber", 7600);
        } else {
            DWORD before = fakeRegistry.keys[service].time;
            key = fakeLoadVolatileParameters();
            if (mode == 1) fakeRegistry.keys[service].time = before;
            else CHECK(fakeRegistry.keys[service].time != before);
        }
        if (mode == 3) fakeSetNumber(key, "Foreign", 41);
        loaded = fakeRegistry;
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        CHECK(fakeCommand("repair", NULL, 0) == 0);
        calls = fakeCalls;
        cleanChecks = failures;
        for (stop = 0; stop <= calls; ++stop) {
            if (stop) {
                fakeRegistry = loaded;
                CHECK(fakeCommand("repair", NULL, stop) == -1);
                fakeStatus();
                CHECK(fakeCommand("repair", NULL, 0) == 0);
            }
            CHECK(fakeValue(ledger, "Service", 0));
            CHECK(!!fakeValue(ledger, "TraceParameters", 0) == (mode == 0));
            if (mode == 3) {
                if (!stop) CHECK(strstr(fakeOutput, KMDF_PARAMETERS ": record dropped (ownership cleared)") != NULL);
                CHECK(fakeValue(key, "Foreign", 0));
            } else {
                CHECK(fakeValue(key, "MajorVersion", 0) && fakeValue(key, "MinorVersion", 0) &&
                      fakeValue(key, "BuildNumber", 0));
                CHECK(fakeCommand("unregister", NULL, 0) == 0);
                if (fakePath(1, KMDF_SERVICE_PATH, 0))
                    printf("Framework repair (%s) left the service after stop %u\n", cases[mode], stop);
                CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0));
                if (!fakePath(1, KMDF_SERVICE_PATH, 0)) fakeClean(&initial);
            }
            if (failures != cleanChecks) break;
        }
        printf("KMDF fake registry framework repair, %s: %u interruption points\n", cases[mode], calls);
    }
}

static void fakeForeignParametersRemedies(const FakeRegistry *initial, unsigned ledger, unsigned parameters)
{
    FakeRegistry repaired;
    HKEY handle;
    unsigned service = fakePath(1, KMDF_SERVICE_PATH, 0);

    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH " still has subkeys; its values and record are kept.\n"));
    CHECK(strstr(fakeOutput, "If Parameters contains foreign values, remove them and run HOSTCTL kmdf unregister again; "
                 "this can leave an empty Parameters that HOSTCTL does not own, which still blocks the deletion of the service. "
                 "To leave the service as it is (this always works), delete the Service value under HKLM\\" KMDF_OWN_KEY ".\n"));
    printf("KMDF fake registry foreign Parameters refusal:\n%s", fakeOutput);
    CHECK(fakeValue(ledger, "Service", 0) && fakeValue(service, "Type", 0));
    repaired = fakeRegistry;

    handle = fakeHandle(parameters, KEY_WRITE);
    CHECK(RegDeleteValue(handle, "Foreign") == ERROR_SUCCESS);
    RegCloseKey(handle);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeStatus();
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH " is absent\n"));
    CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0) && !fakeValue(ledger, "Service", 0));
    fakeClean(initial);

    fakeRegistry = repaired;
    handle = fakeHandle(ledger, KEY_WRITE);
    CHECK(RegDeleteValue(handle, "Service") == ERROR_SUCCESS);
    RegCloseKey(handle);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeStatus();
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH "\n") && strstr(fakeOutput, "  value Foreign\n"));
    CHECK(!strstr(fakeOutput, KMDF_SERVICE_PATH " is absent\n"));
    CHECK(fakePath(1, KMDF_SERVICE_PATH, 0) == service && fakeValue(service, "Type", 0));
    CHECK(fakeValue(parameters, "Foreign", 0) && !fakeValue(ledger, "Service", 0));
    puts("KMDF fake registry foreign Parameters: removing the foreign value cleans up, dropping Service leaves the service");
    fakeRegistry = repaired;
}

static void fakeRepairInterruptedTrace(void)
{
    static const char *const cases[] = {
        "HOSTCTL Parameters", "framework Parameters", "foreign extra value"
    };
    FakeRegistry initial, registered, loaded;
    const FakeValue *value;
    unsigned mode, ledger, parameters, stop, calls, first, repairStop, repairCalls, repairInterruptions;
    DWORD operation;
    int priorFailures;

    for (mode = 0; mode < sizeof(cases) / sizeof(cases[0]); ++mode) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        if (mode == 1) fakeWriteVersions(fakePath(1, KMDF_PARAMETERS, 1));
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        registered = fakeRegistry;
        CHECK(fakeCommand("trace", "on", 0) == 0);
        calls = fakeCalls;
        first = repairInterruptions = 0;
        priorFailures = failures;
        for (stop = 1; stop <= calls; ++stop) {
            fakeRegistry = registered;
            CHECK(fakeCommand("trace", "on", stop) == -1);
            if (!first) {
                value = fakeValue(ledger, "TraceWdf", 0);
                if (!value || value->bytes < offsetof(KMDF_RECORD, Index)) continue;
                memcpy(&operation, value->data + offsetof(KMDF_RECORD, Operation), sizeof(operation));
                if (operation != HC_KMDF_SET) continue;
                first = stop;
            }
            parameters = fakePath(1, KMDF_PARAMETERS, 0);
            CHECK(parameters != 0);
            fakeWriteVersions(parameters);
            if (mode == 2) fakeSetNumber(parameters, "Foreign", 41);
            loaded = fakeRegistry;
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            if (failures == priorFailures &&
                (!!fakeValue(ledger, "TraceParameters", 0) != (mode == 0)))
                printf("Repair after trace SET, %s (trace call %u):\n%s", cases[mode], stop, fakeOutput);
            CHECK(strstr(fakeOutput, mode == 2 ? KMDF_PARAMETERS ": record dropped (ownership cleared)" :
                         (mode == 0 ? KMDF_PARAMETERS ": record matches its key, kept" :
                          KMDF_SERVICE_PATH ": record matches its key, kept")) != NULL);
            CHECK(!!fakeValue(ledger, "TraceParameters", 0) == (mode == 0));
            CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceWdf", 0));
            if (failures != priorFailures) break;
            repairCalls = fakeCalls;
            repairInterruptions += repairCalls;
            if (mode == 2 && stop == first) {
                FakeRegistry beforeUnregister = fakeRegistry;
                fakeForeignParametersRemedies(&initial, ledger, parameters);
                fakeRegistry = beforeUnregister;
            }
            for (repairStop = 0; repairStop <= repairCalls; ++repairStop) {
                if (repairStop) {
                    fakeRegistry = loaded;
                    CHECK(fakeCommand("repair", NULL, repairStop) == -1);
                    CHECK(fakeCommand("repair", NULL, 0) == 0);
                    CHECK(!!fakeValue(ledger, "TraceParameters", 0) == (mode == 0));
                }
                if (mode == 2) {
                    CHECK(fakeValue(parameters, "Foreign", 0));
                } else {
                    CHECK(fakeCommand("unregister", NULL, 0) == 0);
                    fakeClean(&initial);
                }
            }
        }
        CHECK(first != 0);
        if (failures == priorFailures)
            printf("KMDF fake registry repair after trace SET, %s: %u trace and %u repair interruption points\n",
                   cases[mode], calls - first + 1, repairInterruptions);
    }
}

static void fakeRepairRecheckError(void)
{
    FakeRegistry registered;
    KMDF_RECORD record;
    HKEY handle;
    const FakeValue *value;
    unsigned ledger, parameters, trace, stop, calls;

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    registered = fakeRegistry;
    ledger = fakePath(1, KMDF_OWN_KEY, 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    calls = fakeCalls;
    for (stop = 1; stop <= calls; ++stop) {
        fakeRegistry = registered;
        CHECK(fakeCommand("trace", "on", stop) == -1);
        value = fakeValue(ledger, "TraceWdf", 0);
        if (!value || value->bytes != sizeof(record)) continue;
        memcpy(&record, value->data, sizeof(record));
        parameters = fakePath(1, KMDF_PARAMETERS, 0);
        trace = fakePath(parameters, "Wdf", 0);
        if (record.Operation == HC_KMDF_SET && fakeValue(trace, "DbgPrintOn", 0)) break;
    }
    CHECK(stop <= calls);
    if (stop > calls) return;
    fakeWriteVersions(parameters);
    fakeDeniedParametersRead = parameters;
    fakeParametersReadsBeforeError = 1;
    CHECK(fakeCommand("repair", NULL, 0) == 1);
    printf("KMDF fake registry repair recheck after a successful Wdf reconcile:\n%s", fakeOutput);
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH ": repair failed (8)\n"));
    CHECK(strstr(fakeOutput, KMDF_PARAMETERS ": repair failed (8)\n"));
    CHECK(!strstr(fakeOutput, KMDF_PARAMETERS "\\Wdf: repair failed"));
    CHECK(strstr(fakeOutput, "KMDF registry operation failed (8)\n"));
    handle = fakeHandle(ledger, KEY_READ);
    CHECK(kmdfOwnership(handle, &kmdfKeys[KMDF_TRACE_SERVICE], &record) == ERROR_SUCCESS);
    RegCloseKey(handle);
    CHECK(!record.Operation && record.Prior.Flags);
    fakeDeniedParametersRead = 0;
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
}

static void fakeCleanupWalkErrors(void)
{
    static const char *const cases[] = { "Parameters\\Wdf", "Parameters\\Wdf after framework load", "Diagnostics" };
    FakeRegistry initial, tracing;
    unsigned mode, service, parameters, child, ledger, stop, calls, repair;
    int priorFailures;

    for (mode = 0; mode < sizeof(cases) / sizeof(cases[0]); ++mode) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        CHECK(fakeCommand("trace", "on", 0) == 0);
        service = fakePath(1, KMDF_SERVICE_PATH, 0);
        parameters = fakePath(service, "Parameters", 0);
        child = fakePath(1, mode == 2 ? kmdfKeys[KMDF_TRACE_CONTROL].Path :
                         kmdfKeys[KMDF_TRACE_SERVICE].Path, 0);
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        if (mode == 1) fakeWriteVersions(parameters);
        tracing = fakeRegistry;
        fakeDeniedWriteOpen = child;
        priorFailures = failures;
        CHECK(fakeCommand("unregister", NULL, 0) == 1);
        calls = fakeCalls;
        if (mode == 2) {
            CHECK(strstr(fakeOutput, KMDF_CONTROL "Wdf\\Kmdf: unregister deferred because a subkey failed\n"));
            CHECK(strstr(fakeOutput, KMDF_CONTROL "Wdf: unregister deferred because a subkey failed\n"));
            CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0));
            CHECK(fakeValue(ledger, "Kmdf", 0));
        } else {
            CHECK(strstr(fakeOutput, KMDF_PARAMETERS "\\Wdf: unregister failed (5)\n"));
            CHECK(strstr(fakeOutput, KMDF_PARAMETERS ": unregister deferred because a subkey failed\n"));
            CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH ": unregister deferred because a subkey failed\n"));
            CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceParameters", 0));
            CHECK(fakeValue(service, "Type", 0) && fakeValue(child, "DbgPrintOn", 0));
            CHECK(!fakeValue(parameters, "MajorVersion", 0));
            CHECK(!fakePath(1, kmdfKeys[KMDF_TRACE_CONTROL].Path, 0));
        }
        CHECK(!fakePath(1, KMDF_WDF "\\1", 0));
        CHECK(!fakePath(1, KMDF_SAFE "\\Minimal\\Wdf01000.sys", 0));
        CHECK(!fakePath(1, KMDF_SAFE "\\Network\\Wdf01000.sys", 0));
        CHECK(strstr(fakeOutput, "KMDF registry operation failed (5)\n"));
        if (failures != priorFailures)
            printf("Unregister with write denied on %s:\n%s", cases[mode], fakeOutput);
        fakeDeniedWriteOpen = 0;
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        if (failures != priorFailures) continue;
        fakeClean(&initial);
        for (repair = 0; repair < 2; ++repair) {
            for (stop = 1; stop <= calls; ++stop) {
                fakeRegistry = tracing;
                fakeDeniedWriteOpen = child;
                CHECK(fakeCommand("unregister", NULL, stop) == -1);
                fakeDeniedWriteOpen = 0;
                fakeStatus();
                if (repair) CHECK(fakeCommand("repair", NULL, 0) == 0);
                CHECK(fakeCommand("unregister", NULL, 0) == 0);
                fakeClean(&initial);
            }
        }
        printf("KMDF fake registry cleanup walk, %s: %u unregister interruptions each for retry and repair\n",
               cases[mode], calls);
    }
}

static void fakeRepairWalkErrors(void)
{
    static const char *const cases[] = { "framework Parameters read", "framework trace child open" };
    static const char *const paths[] = { KMDF_SERVICE_PATH, KMDF_PARAMETERS, KMDF_PARAMETERS "\\Wdf" };
    FakeRegistry before;
    unsigned mode, ledger, parameters, trace, mapping, stop, calls, i;
    char expected[160];
    LONG error;
    int priorFailures;

    for (mode = 0; mode < sizeof(cases) / sizeof(cases[0]); ++mode) {
        fakeSeed();
        CHECK(fakeCommand("register", "1", 0) == 0);
        CHECK(fakeCommand("trace", "on", 0) == 0);
        parameters = fakePath(1, KMDF_PARAMETERS, 0);
        trace = fakePath(parameters, "Wdf", 0);
        ledger = fakePath(1, KMDF_OWN_KEY, 0);
        mapping = fakePath(1, KMDF_WDF "\\1", 0);
        /* The stale mapping must actually be repaired despite the failure. */
        fakeTick(mapping);
        if (!mode) fakeDeniedParametersRead = parameters;
        else {
            fakeDeniedOpen = trace;
            fakeWriteVersions(parameters);
        }
        before = fakeRegistry;
        priorFailures = failures;
        CHECK(fakeCommand("repair", NULL, 0) == 1);
        calls = fakeCalls;
        CHECK(!fakeValue(ledger, "Version1", 0) && fakeValue(mapping, "Service", 0));
        CHECK(strstr(fakeOutput, KMDF_WDF "\\1: record dropped (ownership cleared)\n"));
        CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceParameters", 0) &&
              fakeValue(ledger, "TraceWdf", 0));
        error = mode ? ERROR_ACCESS_DENIED : ERROR_NOT_ENOUGH_MEMORY;
        for (i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
            sprintf(expected, "HKLM\\%s: repair failed (%ld)\n", paths[i], error);
            CHECK(strstr(fakeOutput, expected));
        }
        sprintf(expected, "KMDF registry operation failed (%ld)\n", error);
        CHECK(strstr(fakeOutput, expected));
        if (failures != priorFailures) {
            printf("Repair with %s error:\n%s", cases[mode], fakeOutput);
            continue;
        }
        for (stop = 0; stop <= calls; ++stop) {
            if (stop) {
                fakeRegistry = before;
                fakeDeniedParametersRead = mode ? 0 : parameters;
                fakeDeniedOpen = mode ? trace : 0;
                CHECK(fakeCommand("repair", NULL, stop) == -1);
            }
            fakeDeniedParametersRead = fakeDeniedOpen = 0;
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            CHECK(!fakeValue(ledger, "Version1", 0) && fakeValue(mapping, "Service", 0));
            CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceParameters", 0) &&
                  fakeValue(ledger, "TraceWdf", 0));
        }
        printf("KMDF fake registry repair with %s error: %u repair interruption points\n", cases[mode], calls);
    }
}

static void fakeRepairChildError(void)
{
    unsigned ledger, parameters, trace;

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    parameters = fakePath(1, KMDF_PARAMETERS, 0);
    trace = fakePath(parameters, "Wdf", 0);
    ledger = fakePath(1, KMDF_OWN_KEY, 0);
    /* No version values explain the write time. Even so, repair must
     * defer the decision on Parameters until it can inspect its child. */
    fakeTick(parameters);
    fakeDeniedOpen = trace;
    CHECK(fakeCommand("repair", NULL, 0) == 1);
    if (!fakeValue(ledger, "TraceParameters", 0))
        printf("Repair with trace child open error:\n%s", fakeOutput);
    CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceParameters", 0) &&
          fakeValue(ledger, "TraceWdf", 0));
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH ": repair deferred because a subkey failed\n"));
    CHECK(strstr(fakeOutput, KMDF_PARAMETERS ": repair deferred because a subkey failed\n"));
    CHECK(strstr(fakeOutput, KMDF_PARAMETERS "\\Wdf: repair failed (5)\n"));
    CHECK(strstr(fakeOutput, "KMDF registry operation failed (5)\n"));
    fakeDeniedOpen = 0;
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(!fakeValue(ledger, "TraceParameters", 0));
    puts("KMDF fake registry repair walk: blocked child defers parent proof until retry");
}

static void fakeUnregisterErrors(void)
{
    static const char *const cases[] = { "pending Diagnostics open",
        "framework Parameters read", "pending Diagnostics open and framework Parameters read" };
    FakeRegistry initial, tracing, pending, loaded;
    const FakeValue *value;
    unsigned diagnostics, key, ledger, mode, stop, calls;
    DWORD operation;
    int cleanChecks, foundPending = 0;

    fakeSeed();
    initial = fakeRegistry;
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    diagnostics = fakePath(1, KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics", 0);
    key = fakePath(1, KMDF_PARAMETERS, 0);
    ledger = fakePath(1, KMDF_OWN_KEY, 0);
    tracing = fakeRegistry;
    CHECK(fakeCommand("trace", "off", 0) == 0);
    calls = fakeCalls;
    for (stop = 1; stop <= calls; ++stop) {
        fakeRegistry = tracing;
        CHECK(fakeCommand("trace", "off", stop) == -1);
        value = fakeValue(ledger, "TraceDiagnostics", 0);
        if (!value || value->bytes < offsetof(KMDF_RECORD, Index)) continue;
        memcpy(&operation, value->data + offsetof(KMDF_RECORD, Operation), sizeof(operation));
        if (operation == HC_KMDF_SET) {
            foundPending = 1;
            break;
        }
    }
    CHECK(foundPending);
    if (!foundPending) return;
    pending = fakeRegistry;

    for (mode = 0; mode < 3; ++mode) {
        fakeRegistry = mode == 1 ? tracing : pending;
        fakeSetNumber(key, "MajorVersion", 1);
        fakeSetNumber(key, "MinorVersion", 9);
        fakeSetNumber(key, "BuildNumber", 7600);
        loaded = fakeRegistry;
        fakeDeniedOpen = mode == 1 ? 0 : diagnostics;
        fakeDeniedParametersRead = mode == 0 ? 0 : key;
        cleanChecks = failures;
        CHECK(fakeCommand("unregister", NULL, 0) == 1);
        calls = fakeCalls;
        printf("KMDF fake registry unregister errors, %s:\n%s", cases[mode], fakeOutput);
        CHECK(!fakePath(1, KMDF_WDF "\\1", 0));
        CHECK(!fakePath(1, KMDF_SAFE "\\Minimal\\Wdf01000.sys", 0));
        CHECK(!fakePath(1, KMDF_SAFE "\\Network\\Wdf01000.sys", 0));
        if (mode != 1) {
            CHECK(strstr(fakeOutput, "Diagnostics: unregister failed (5)\n") != NULL);
            CHECK(fakeValue(ledger, "TraceDiagnostics", 0));
        } else {
            CHECK(!fakeValue(ledger, "TraceDiagnostics", 0));
        }
        if (mode != 0) {
            CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH ": unregister failed (8)\n") != NULL);
            CHECK(strstr(fakeOutput, KMDF_PARAMETERS ": unregister failed (8)\n") != NULL);
            CHECK(strstr(fakeOutput, KMDF_PARAMETERS "\\Wdf: unregister failed (8)\n") != NULL);
            CHECK(fakeValue(ledger, "Service", 0) && fakeValue(ledger, "TraceParameters", 0) &&
                  fakeValue(ledger, "TraceWdf", 0));
            CHECK(fakeValue(key, "MajorVersion", 0));
        } else {
            CHECK(!fakePath(1, KMDF_SERVICE_PATH, 0));
        }
        CHECK(strstr(fakeOutput, mode == 1 ? "KMDF registry operation failed (8)\n" :
                                           "KMDF registry operation failed (5)\n") != NULL);
        fakeDeniedOpen = fakeDeniedParametersRead = 0;
        if (failures != cleanChecks) continue;
        CHECK(fakeCommand("unregister", NULL, 0) == 0);
        fakeClean(&initial);
        for (stop = 1; stop <= calls; ++stop) {
            fakeRegistry = loaded;
            fakeDeniedOpen = mode == 1 ? 0 : diagnostics;
            fakeDeniedParametersRead = mode == 0 ? 0 : key;
            CHECK(fakeCommand("unregister", NULL, stop) == -1);
            fakeDeniedOpen = fakeDeniedParametersRead = 0;
            fakeStatus();
            CHECK(fakeCommand("unregister", NULL, 0) == 0);
            fakeClean(&initial);
        }
        printf("KMDF fake registry unregister errors, %s: %u interruption points\n", cases[mode], calls);
    }
}

static void fakeTraceProof(void)
{
    static const char diagnostics[] = KMDF_CONTROL "Wdf\\Kmdf\\Diagnostics";
    static const char parameters[] = KMDF_SERVICE_PATH "\\Parameters";
    FakeRegistry initial;
    unsigned service, key, i;
    int rc;
    DWORD before, number;
    const FakeValue *value;

    fakeSeed();
    initial = fakeRegistry;
    CHECK(fakeCommand("register", "1", 0) == 0);
    service = fakePath(1, KMDF_SERVICE_PATH, 0);
    before = fakeRegistry.keys[service].time;
    CHECK(fakeCommand("trace", "on", 0) == 0);
    CHECK(fakeRegistry.keys[service].time > before);
    fakeStatus();
    CHECK(strstr(fakeOutput, "  subkey Parameters\n") != NULL);
    /* A value someone puts under Parameters is named by status; the key is
     * then stale for unregister until repair. */
    fakeSetNumber(fakePath(1, parameters, 0), "Foreign", 41);
    fakeStatus();
    CHECK(strstr(fakeOutput, "  value Foreign\n") != NULL);
    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH " still has subkeys; its values and record are kept.\n"));
    CHECK(fakeValue(service, "Type", 0));
    fakeStatus();
    CHECK(strstr(fakeOutput, "Pending KMDF change") == NULL);
    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    fakeStatus();
    CHECK(strstr(fakeOutput, "(record matches the key)") != NULL);
    CHECK(strstr(fakeOutput, "does not match") == NULL);
    CHECK(strstr(fakeOutput, "Unproven KMDF ownership") == NULL);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeClean(&initial);

    fakeSeed();
    key = fakePath(1, diagnostics, 1);
    fakeSetNumber(key, "DbgPrintOn", 41);
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    value = fakeValue(key, "DbgPrintOn", 0);
    CHECK(value && value->bytes == sizeof(number));
    if (value && value->bytes == sizeof(number)) {
        memcpy(&number, value->data, sizeof(number));
        CHECK(number == 1);
    }

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    fakeDeniedSet = fakePath(fakePath(1, parameters, 0), "Wdf", 0);
    CHECK(fakeDeniedSet != 0);
    CHECK(fakeCommand("trace", "off", 0) == 1);
    value = fakeValue(fakePath(1, diagnostics, 0), "DbgPrintOn", 0);
    CHECK(value && value->bytes == sizeof(number));
    if (value && value->bytes == sizeof(number)) {
        memcpy(&number, value->data, sizeof(number));
        CHECK(number == 1);
    }
    fakeDeniedSet = 0;
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeClean(&initial);

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "off", 0) == 0);
    fakeDeniedSet = fakePath(1, diagnostics, 0);
    CHECK(fakeCommand("trace", "on", 0) == 1);
    CHECK(strstr(fakeOutput, "KMDF registry operation failed (5)\n") != NULL);
    value = fakeValue(fakePath(1, KMDF_PARAMETERS "\\Wdf", 0), "DbgPrintOn", 0);
    number = 0;
    if (value && value->bytes == sizeof(number)) memcpy(&number, value->data, sizeof(number));
    CHECK(number == 1);
    value = fakeValue(fakeDeniedSet, "DbgPrintOn", 0);
    number = 1;
    if (value && value->bytes == sizeof(number)) memcpy(&number, value->data, sizeof(number));
    CHECK(number == 0);
    fakeDeniedSet = 0;
    CHECK(fakeCommand("trace", "on", 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeClean(&initial);
    puts("KMDF fake registry trace: Diagnostics write denial after service checkpoint, then retry");

    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    CHECK(fakeCommand("trace", "on", 0) == 0);
    CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, KMDF_SERVICE_PATH "\\Parameters\\Wdf") == ERROR_SUCCESS);
    CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, parameters) == ERROR_SUCCESS);
    fakePath(1, parameters, 1);
    /* The replaced Parameters key and the service key it changed keep their
     * records: unregister goes on past them and fails; repair drops the two
     * records and leaves both keys; then unregister ends clean. */
    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(strstr(fakeOutput, "HKLM\\" KMDF_SERVICE_PATH "\\Parameters changed after HOSTCTL wrote it") != NULL);
    CHECK(strstr(fakeOutput, "HKLM\\" KMDF_SERVICE_PATH ": unregister deferred because a subkey failed\n") != NULL);
    CHECK(fakePath(1, KMDF_WDF "\\1", 0) == 0);
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(strstr(fakeOutput, "Type may have been written by HOSTCTL") != NULL);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    CHECK(fakePath(1, parameters, 0) != 0);
    CHECK(fakeValue(fakePath(1, KMDF_SERVICE_PATH, 0), "Type", 0) != NULL);
    fakeStatus();

    /* A value someone adds to the service key after register: the key is
     * stale, its record and values stay until repair. */
    fakeSeed();
    CHECK(fakeCommand("register", "1", 0) == 0);
    service = fakePath(1, KMDF_SERVICE_PATH, 0);
    fakeSetNumber(service, "Foreign", 41);
    fakeStatus();
    CHECK(strstr(fakeOutput, "HOSTCTL owns: the key Type Start ErrorControl ImagePath DisplayName (record does not match the key)") != NULL);
    CHECK(fakeCommand("unregister", NULL, 0) == 1);
    CHECK(fakeValue(service, "Type", 0) != NULL);
    CHECK(fakeCommand("register", "1", 0) == 1);
    CHECK(fakeCommand("repair", NULL, 0) == 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    CHECK(fakeValue(service, "Type", 0) != NULL && fakeValue(service, "Foreign", 0) != NULL);

    /* A foreign child under a scaffolding key HOSTCTL made: the key and its
     * record stay; once the child goes, unregister removes the key. */
    fakeSeed();
    initial = fakeRegistry;
    CHECK(fakeCommand("register", "1", 0) == 0);
    key = fakePath(1, KMDF_WDF "\\Foreign", 1);
    CHECK(key != 0);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    CHECK(strstr(fakeOutput, "its record is kept") != NULL);
    CHECK(fakePath(1, KMDF_WDF, 0) != 0);
    fakeStatus();
    CHECK(fakeValue(fakePath(1, KMDF_OWN_KEY, 0), "Versions", 0) != NULL);
    CHECK(RegDeleteKey(HKEY_LOCAL_MACHINE, KMDF_WDF "\\Foreign") == ERROR_SUCCESS);
    CHECK(fakeCommand("unregister", NULL, 0) == 0);
    fakeClean(&initial);
    /* The framework writes its version under Parameters at every load: with
     * trace on (HOSTCTL's Parameters) and without (the framework makes it).
     * Neither makes a record stale; unregister removes them and ends clean.
     * One foreign value beside them still keeps the record. */
    /* case 3: only one of the three values (no trace): not the framework's
     * write, so the service key is changed and stays HOSTCTL's until repair */
    /* case 4: the three values and a foreign subkey: nothing is deleted */
    for (i = 0; i < 5; ++i) {
        fakeSeed();
        initial = fakeRegistry;
        CHECK(fakeCommand("register", "1", 0) == 0);
        if (i != 1 && i != 3 && i != 4) CHECK(fakeCommand("trace", "on", 0) == 0);
        key = fakePath(1, parameters, 1);
        fakeSetNumber(key, "MajorVersion", 1);
        if (i != 3) fakeSetNumber(key, "MinorVersion", 9);
        if (i != 3) fakeSetNumber(key, "BuildNumber", 7600);
        if (i == 2) fakeSetNumber(key, "Foreign", 41);
        if (i == 4) fakePath(key, "ForeignSub", 1);
        fakeStatus();
        CHECK(strstr(fakeOutput, "  value MajorVersion") != NULL);
        /* register again: the framework's values change none of its keys' proofs
         * (a foreign value under Parameters is not a key register checks) */
        rc = fakeCommand("register", "1", 0);
        if (i >= 3) {
            CHECK(rc == 1);
            CHECK(fakeCommand("unregister", NULL, 0) == 1);
            CHECK(fakeValue(key, "MajorVersion", 0) != NULL);
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            CHECK(fakeCommand("unregister", NULL, 0) == 0);
            continue;
        }
        if (rc) printf("framework values case %u, register again:\n%s", i, fakeOutput);
        CHECK(rc == 0);
        CHECK(fakeCommand("unregister", NULL, 0) == (i == 2 ? 1 : 0));
        if (i == 2) {
            CHECK(fakeValue(key, "Foreign", 0) != NULL);
            CHECK(fakeValue(key, "MajorVersion", 0) != NULL);
            CHECK(fakeCommand("repair", NULL, 0) == 0);
            CHECK(fakeCommand("unregister", NULL, 0) == 1);
            CHECK(strstr(fakeOutput, KMDF_SERVICE_PATH " still has subkeys; its values and record are kept.\n"));
            continue;
        }
        if (fakeOutputBytes) printf("framework values case %u:\n%s", i, fakeOutput);
        fakeClean(&initial);
    }
    puts("KMDF fake registry trace: service timestamp, foreign value, foreign child, framework version values and service write denial");
    fakeFrameworkReadErrors();
    fakeCleanStatus();
    fakeVolatileTrace();
    fakeVolatileTraceCheckpointError();
    fakeVolatileTraceOff();
    fakeFrameworkDelete();
    fakeFrameworkRepair();
    fakeUnregisterErrors();
    fakeCleanupWalkErrors();
    fakeRepairInterruptedTrace();
    fakeRepairWalkErrors();
    fakeRepairChildError();
    fakeRepairRecheckError();
    fakeFrameworkLoadRace();
    fakeHostAdmission();
    fakeWdm120Selector();
    fakeKmdfRouteStatus();
    fakeKmdfHostState();
    fakeWdm120KmdfFloor();
}

#undef RegEnumKey
#undef RegEnumValue
#undef RegDeleteKey
#undef RegCloseKey
#undef RegOpenKey
#undef HKEY
#undef GetLastError

