/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* Bound registry names for hosted images only (record 0040, 4.6).
 * Calls made directly by the system and other drivers are not observed. */
#ifndef WH_TEST_REG_ENVIRONMENT
#include "host.h"
#include "htree.h"
#include "haffinity.h"
#include "hsdpure.h"
#include "../kernel/wkcc.h"
#define WH_UPCASE RtlUpcaseUnicodeChar
#include "hvolatile.h"
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information);
static KSPIN_LOCK regSpin;
static PVOID regAlloc(SIZE_T bytes) { return WhAlloc(NonPagedPool, bytes); }
static VOID regFree(PVOID block) { WhFree(block); }
static ULONG regLock(VOID) { KIRQL old; KeAcquireSpinLock(&regSpin, &old); return old; }
static VOID regUnlock(ULONG token) { KeReleaseSpinLock(&regSpin, (KIRQL)token); }
static VOID regPause(VOID)
{
    KEVENT event;
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    WhWaitForSingleObject(&event, Executive, KernelMode, FALSE, &delay);
}
#include "../kernel/wdmregcb.h"

typedef NTSTATUS (NTAPI *QUERY_NAME)(PVOID, PVOID, ULONG, PULONG);
typedef struct {
    ULONG Kind;
    PVOID Information;
} WH_REG_NOTIFICATION;

static NTSTATUS regNotifyOnCaller(PVOID context)
{
    WH_REG_NOTIFICATION *notice = context;
    return regNotify(notice->Kind, notice->Information);
}

static NTSTATUS regNotifyFromWrapper(ULONG kind, PVOID information)
{
    WH_REG_NOTIFICATION notice;
    notice.Kind = kind;
    notice.Information = information;
    return WhCallOnSystemCaller(regNotifyOnCaller, &notice);
}
#define regNotify regNotifyFromWrapper

static PVOID regSystemName(PCSTR name)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    return kernel ? WhModuleExport(kernel, name, 0, FALSE) : NULL;
}
static BOOLEAN regKeyQueryValid(NTSTATUS status)
{
    return status == STATUS_SUCCESS || status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW ||
        status == (NTSTATUS)0xc000017cL; /* STATUS_KEY_DELETED */
}
static PVOID regObject(HANDLE handle)
{
    PVOID object;
    ULONG needed = 0;
    NTSTATUS status;
    /* Older kernels do not export CmKeyObjectType. Pin the object and
     * let the registry's own query validate this handle instead of
     * reading an object header. Callers must serialize handle closes. */
    status = ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, &object, NULL);
    if (!NT_SUCCESS(status)) return NULL;
    status = ZwQueryKey(handle, KeyBasicInformation, NULL, 0, &needed);
    if (!regKeyQueryValid(status)) {
        ObDereferenceObject(object);
        return NULL;
    }
    return object;
}
static VOID regRelease(PVOID object) { ObDereferenceObject(object); }
static NTSTATUS regName(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name)
{
    QUERY_NAME query = (QUERY_NAME)regSystemName("ObQueryNameString");
    PVOID parent = NULL, information = NULL;
    PUNICODE_STRING prefix = NULL;
    ULONG bytes = 0, chars = 0, tail;
    NTSTATUS status = STATUS_SUCCESS;
    if (!attributes->ObjectName || !attributes->ObjectName->Buffer) return STATUS_OBJECT_NAME_INVALID;
    tail = attributes->ObjectName->Length / sizeof(WCHAR);
    if (attributes->RootDirectory) {
        parent = regObject(attributes->RootDirectory);
        if (!parent) return STATUS_INVALID_HANDLE;
        /* The parent's name where the kernel gives it; else the relative
         * name alone, the operation itself not refused for want of it. */
        if (query) {
            status = query(parent, NULL, 0, &bytes);
            if (bytes) information = regAlloc(bytes);
            if (information) status = query(parent, information, bytes, &bytes);
        }
        regRelease(parent);
        if (information && NT_SUCCESS(status)) {
            prefix = information;
            chars = prefix->Length / sizeof(WCHAR);
        }
    }
    if (chars + tail + 2 > 0x7fff) { regFree(information); return STATUS_NAME_TOO_LONG; }
    name->Buffer = regAlloc((chars + tail + 2) * sizeof(WCHAR));
    if (!name->Buffer) { regFree(information); return STATUS_INSUFFICIENT_RESOURCES; }
    status = WkRegNameJoin(prefix, attributes->ObjectName, name->Buffer,
        (chars + tail + 2) * sizeof(WCHAR), name);
    if (!NT_SUCCESS(status)) { regFree(name->Buffer); name->Buffer = NULL; }
    regFree(information);
    return status;
}
NTSYSAPI NTSTATUS NTAPI ZwDeleteKey(HANDLE handle);
#define rawZwDeleteKey ZwDeleteKey
NTSYSAPI NTSTATUS NTAPI ZwSetValueKey(HANDLE handle, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes);
#define rawZwSetValueKey WhSetValueKey    /* host.h: with stack for the hive's growth */
NTSYSAPI NTSTATUS NTAPI ZwDeleteValueKey(HANDLE handle, PUNICODE_STRING name);
#define rawZwDeleteValueKey ZwDeleteValueKey
NTSYSAPI NTSTATUS NTAPI ZwEnumerateKey(HANDLE handle, ULONG index, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwEnumerateKey ZwEnumerateKey
NTSYSAPI NTSTATUS NTAPI ZwEnumerateValueKey(HANDLE handle, ULONG index, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwEnumerateValueKey ZwEnumerateValueKey
NTSYSAPI NTSTATUS NTAPI ZwQueryKey(HANDLE handle, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwQueryKey ZwQueryKey
NTSYSAPI NTSTATUS NTAPI ZwQueryValueKey(HANDLE handle, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwQueryValueKey ZwQueryValueKey

#ifndef STATUS_SHUTDOWN_IN_PROGRESS
/* XP DDK ntstatus.h, absent from the 2000 DDK. */
#define STATUS_SHUTDOWN_IN_PROGRESS ((NTSTATUS)0xC00002FEL)
#endif

typedef VOID (NTAPI *CONVERTED_REGION)(VOID);
static CONVERTED_REGION convertedEnterRegion, convertedLeaveRegion;
static KEVENT convertedGate;
static volatile LONG convertedClosed;
static ULONG convertedSequence;
static const WCHAR convertedValue[] = L"ConvertedKeys";
static const WCHAR convertedMarker[] = L"RdcHostConverted";
static const WCHAR convertedParentPath[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services";
typedef ULONG WH_CONVERTED_TOKEN[3];

static NTSTATUS convertedInSystem(void (*routine)(void *), void *argument,
                                  WH_CONVERT_EXCEPTION *exception);

static void convertedSaveException(WH_CONVERT_EXCEPTION *exception, NTSTATUS code)
{
    if (!exception->Raised) {
        exception->Code = code;
        exception->Raised = TRUE;
    }
}

static NTSTATUS convertedRaise(NTSTATUS status, const WH_CONVERT_EXCEPTION *exception)
{
    typedef VOID (NTAPI *RAISE_STATUS)(NTSTATUS);
    RAISE_STATUS raise;

    if (!exception->Raised) return status;
    raise = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(exception->Code);
    return exception->Code;
}

static NTSTATUS convertedRun(void (*routine)(void *), void *argument, WH_CONVERT_EXCEPTION *exception)
{
    __try {
        routine(argument);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        convertedSaveException(exception, (NTSTATUS)GetExceptionCode());
        return STATUS_UNSUCCESSFUL;
    }
    return STATUS_SUCCESS;
}

/* Keep the conversion transaction serialized even across a by-pointer open
 * on the caller. Exclude normal kernel APCs so it cannot be suspended while
 * holding the gate. The System work never acquires it. */
static NTSTATUS convertedAcquire(void)
{
    if (!convertedEnterRegion || !convertedLeaveRegion) {
        WhLog("host: converted Services key critical region routines are unavailable\n");
        return STATUS_PROCEDURE_NOT_FOUND;
    }
    convertedEnterRegion();
    WhWaitForSingleObject(&convertedGate, Executive, KernelMode, FALSE, NULL);
    return STATUS_SUCCESS;
}

static void convertedRelease(void)
{
    KeSetEvent(&convertedGate, IO_NO_INCREMENT, FALSE);
    convertedLeaveRegion();
}

/* A system worker queue can deadlock when all its workers are waiting for
 * the conversion gate. The persistent thread waits only on its work event.
 * It drops the list spin lock before calling work, which can take the
 * module-table spin lock for name lookup. */
static KEVENT convertedWork;
static KSPIN_LOCK convertedRequestLock;
static LIST_ENTRY convertedRequests;
typedef struct {
    LIST_ENTRY Link;
    void (*Routine)(void *);
    void *Argument;
    KEVENT Done;
    WH_CONVERT_EXCEPTION Exception;
    NTSTATUS Status;
} CONVERTED_REQUEST;
static BOOLEAN convertedThreadReady;

typedef NTSTATUS (NTAPI *CONVERTED_CREATE_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID,
    PKSTART_ROUTINE, PVOID);

static void convertedComplete(void *argument)
{
    CONVERTED_REQUEST *request = (CONVERTED_REQUEST *)argument;
    /* The poster can reclaim the request as soon as this signals. */
    KeSetEvent(&request->Done, IO_NO_INCREMENT, FALSE);
}

static VOID NTAPI convertedThread(PVOID context)
{
    (void)context;
    for (;;) {
        KeWaitForSingleObject(&convertedWork, Executive, KernelMode, FALSE, NULL);
        for (;;) {
            CONVERTED_REQUEST *request;
            LIST_ENTRY *entry;
            KIRQL old;

            KeAcquireSpinLock(&convertedRequestLock, &old);
            if (IsListEmpty(&convertedRequests)) {
                KeReleaseSpinLock(&convertedRequestLock, old);
                break;
            }
            entry = RemoveHeadList(&convertedRequests);
            KeReleaseSpinLock(&convertedRequestLock, old);
            request = CONTAINING_RECORD(entry, CONVERTED_REQUEST, Link);
            WhCompleteRequest(convertedRun, request->Routine, request->Argument,
                &request->Exception, &request->Status, convertedComplete, request);
        }
    }
}

void WhConvertedKeysInit(void)
{
    CONVERTED_CREATE_THREAD create;
    HANDLE handle;
    NTSTATUS status;

    if (!WhConvertedSystem(WhNtVersion)) return;
    KeInitializeEvent(&convertedGate, SynchronizationEvent, TRUE);
    convertedEnterRegion = (CONVERTED_REGION)WhSystemRoutine("KeEnterCriticalRegion");
    convertedLeaveRegion = (CONVERTED_REGION)WhSystemRoutine("KeLeaveCriticalRegion");
    convertedClosed = FALSE;
    if (IoGetCurrentProcess() != PsInitialSystemProcess) {
        WhLog("host: converted Services key thread requires the System process\n");
        return;
    }
    KeInitializeEvent(&convertedWork, SynchronizationEvent, FALSE);
    KeInitializeSpinLock(&convertedRequestLock);
    InitializeListHead(&convertedRequests);
    create = (CONVERTED_CREATE_THREAD)WhSystemRoutine("PsCreateSystemThread");
    status = create ? create(&handle, SYNCHRONIZE, NULL, NULL, NULL, convertedThread, NULL) :
        STATUS_PROCEDURE_NOT_FOUND;
    if (!NT_SUCCESS(status)) {
        WhLog("host: could not start converted Services key thread -> %x\n", status);
        return;
    }
    ZwClose(handle);
    convertedThreadReady = TRUE;
}

void WhConvertedKeysClose(void)
{
    if (!WhConvertedSystem(WhNtVersion)) return;
    (void)WK_XCHG(&convertedClosed, TRUE);
}

static NTSTATUS convertedOpen(PHANDLE key)
{
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes, &WhHostRegistryPath, OBJ_CASE_INSENSITIVE, NULL, NULL);
    return ZwOpenKey(key, KEY_QUERY_VALUE | KEY_SET_VALUE, &attributes);
}

static NTSTATUS convertedRead(HANDLE key, PUNICODE_STRING value, ULONG extra,
                              PKEY_VALUE_PARTIAL_INFORMATION *list, PULONG used, PBOOLEAN malformed)
{
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    ULONG size, got;
    NTSTATUS status;
    PKEY_VALUE_PARTIAL_INFORMATION info;

    *malformed = FALSE;
    status = ZwQueryValueKey(key, value, KeyValuePartialInformation, NULL, 0, &size);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND && extra) {
        info = WhAlloc(PagedPool, header + (2 + extra) * sizeof(WCHAR));
        if (!info) return STATUS_INSUFFICIENT_RESOURCES;
        ((PWSTR)info->Data)[0] = ((PWSTR)info->Data)[1] = 0;
        *used = 2;
    } else {
        if (status != STATUS_BUFFER_TOO_SMALL && status != STATUS_BUFFER_OVERFLOW && !NT_SUCCESS(status))
            return status;
        if (NT_SUCCESS(status) || size < header + 2 * sizeof(WCHAR) || size > MAXULONG - extra * sizeof(WCHAR)) {
            *malformed = TRUE;
            return STATUS_INVALID_PARAMETER;
        }
        info = WhAlloc(PagedPool, size + extra * sizeof(WCHAR));
        if (!info) return STATUS_INSUFFICIENT_RESOURCES;
        __try {
            status = ZwQueryValueKey(key, value, KeyValuePartialInformation, info, size, &got);
        } __finally {
            if (AbnormalTermination()) WhFree(info);
        }
        if (NT_SUCCESS(status)) {
            if (got < header || got > size || info->Type != REG_MULTI_SZ || info->DataLength > got - header ||
                info->DataLength % sizeof(WCHAR) ||
                !whConvertedList((PCWSTR)info->Data, info->DataLength / sizeof(WCHAR))) {
                *malformed = TRUE;
                status = STATUS_INVALID_PARAMETER;
            }
        }
        if (!NT_SUCCESS(status)) { WhFree(info); return status; }
        *used = info->DataLength / sizeof(WCHAR);
    }
    *list = info;
    return STATUS_SUCCESS;
}

static NTSTATUS convertedReadList(HANDLE key, PUNICODE_STRING value, ULONG extra,
                                  PKEY_VALUE_PARTIAL_INFORMATION *list, PULONG used)
{
    BOOLEAN malformed;
    NTSTATUS status = convertedRead(key, value, extra, list, used, &malformed);
    if (!malformed) return status;
    WhLog("host: ConvertedKeys value malformed, reset\n");
    status = ZwDeleteValueKey(key, value);
    if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND) return status;
    if (!extra) return STATUS_OBJECT_NAME_NOT_FOUND;
    return convertedRead(key, value, extra, list, used, &malformed);
}

static void convertedTokenName(PUNICODE_STRING value, PWSTR name, PCWSTR leaf, ULONG chars)
{
    static const WCHAR prefix[] = L"Token.";
    const ULONG prefixChars = sizeof(prefix) / sizeof(WCHAR) - 1;
    WhCopy(name, prefix, prefixChars * sizeof(WCHAR));
    WhCopy(name + prefixChars, leaf, chars * sizeof(WCHAR));
    name[prefixChars + chars] = 0;
    RtlInitUnicodeString(value, name);
}

static NTSTATUS convertedWriteList(HANDLE key, PUNICODE_STRING value, PWSTR list, ULONG used)
{
    if (list[0]) return WhSetValueKey(key, value, 0, REG_MULTI_SZ, list, used * sizeof(WCHAR));
    return ZwDeleteValueKey(key, value);
}

typedef struct {
    PCWSTR Leaf;
    ULONG LeafChars;
    BOOLEAN Added;
    PULONG Token;
    NTSTATUS Status;
} CONVERTED_RECORD;

static void convertedRecordWork(void *argument)
{
    const ULONG extra = WH_CONVERTED_LEAF_MAX + 2;
    PKEY_VALUE_PARTIAL_INFORMATION info = NULL;
    UNICODE_STRING value, tokenValue;
    WCHAR tokenName[210];
    LARGE_INTEGER now;
    HANDLE key;
    PWSTR list;
    ULONG used, previous;
    CONVERTED_RECORD *record = (CONVERTED_RECORD *)argument;
    PCWSTR leaf = record->Leaf;
    ULONG chars = record->LeafChars;
    PULONG token = record->Token;
    NTSTATUS rollback, status = convertedOpen(&key);
    record->Status = status;
    if (!NT_SUCCESS(status)) return;
    __try {
        RtlInitUnicodeString(&value, convertedValue);
        status = convertedReadList(key, &value, extra, &info, &used);
        if (NT_SUCCESS(status)) {
            list = (PWSTR)info->Data;
            previous = used;
            if (!WhConvertedAppend(list, used + extra, &used, leaf, chars)) {
                status = STATUS_BUFFER_OVERFLOW;
            } else if (used != previous) {
                status = convertedWriteList(key, &value, list, used);
                record->Added = NT_SUCCESS(status);
            }
            if (NT_SUCCESS(status)) {
                KeQuerySystemTime(&now);
                WhCopy(token, &now, sizeof(now));
                token[2] = ++convertedSequence;
                convertedTokenName(&tokenValue, tokenName, leaf, chars);
                status = WhSetValueKey(key, &tokenValue, 0, REG_BINARY, token, sizeof(WH_CONVERTED_TOKEN));
                if (!NT_SUCCESS(status) && record->Added && WhConvertedRemove(list, &used, leaf, chars)) {
                    rollback = convertedWriteList(key, &value, list, used);
                    if (!NT_SUCCESS(rollback) && rollback != STATUS_OBJECT_NAME_NOT_FOUND)
                        WhLog("host: could not remove converted Services key record -> %x\n", rollback);
                }
            }
        }
    } __finally {
        regFree(info);
        ZwClose(key);
    }
    record->Status = status;
}

static void convertedForgetWork(void *argument)
{
    PKEY_VALUE_PARTIAL_INFORMATION info = NULL;
    UNICODE_STRING value;
    WCHAR tokenName[210];
    HANDLE key;
    PWSTR list;
    ULONG used;
    CONVERTED_RECORD *record = (CONVERTED_RECORD *)argument;
    PCWSTR leaf = record->Leaf;
    ULONG chars = record->LeafChars;
    NTSTATUS tokenStatus, status = convertedOpen(&key);
    record->Status = status;
    if (!NT_SUCCESS(status)) return;
    __try {
        convertedTokenName(&value, tokenName, leaf, chars);
        tokenStatus = ZwDeleteValueKey(key, &value);
        if (record->Added) {
            RtlInitUnicodeString(&value, convertedValue);
            status = convertedReadList(key, &value, 0, &info, &used);
            if (NT_SUCCESS(status)) {
                list = (PWSTR)info->Data;
                if (WhConvertedRemove(list, &used, leaf, chars))
                    status = convertedWriteList(key, &value, list, used);
                }
        }
    } __finally {
        regFree(info);
        ZwClose(key);
    }
    if (NT_SUCCESS(status) || status == STATUS_OBJECT_NAME_NOT_FOUND) status = tokenStatus;
    record->Status = status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS : status;
}

/* Missing or malformed values are reported separately from the native query status.
 * Other query failures keep the record for retry. */
static NTSTATUS convertedReadToken(HANDLE key, PUNICODE_STRING value, WH_CONVERTED_TOKEN token,
                                   PBOOLEAN missing)
{
    const ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    ULONG buffer[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(WH_CONVERTED_TOKEN)) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    ULONG got = 0;
    NTSTATUS status = ZwQueryValueKey(key, value, KeyValuePartialInformation, info, sizeof(buffer), &got);
    *missing = status == STATUS_OBJECT_NAME_NOT_FOUND ||
        ((status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) && got > sizeof(buffer));
    if (!NT_SUCCESS(status)) return status;
    *missing = got != header + sizeof(WH_CONVERTED_TOKEN) ||
        info->Type != REG_BINARY || info->DataLength != sizeof(WH_CONVERTED_TOKEN);
    if (!*missing) WhCopy(token, info->Data, sizeof(WH_CONVERTED_TOKEN));
    return status;
}

/* On success the returned name and its buffer share one allocation. */
static NTSTATUS convertedQueryObjectName(PVOID object, PUNICODE_STRING *result)
{
    QUERY_NAME query = (QUERY_NAME)regSystemName("ObQueryNameString");
    PUNICODE_STRING name = NULL;
    ULONG bytes = 0;
    NTSTATUS status;

    if (!query) return STATUS_PROCEDURE_NOT_FOUND;
    status = query(object, NULL, 0, &bytes);
    if (status == STATUS_INFO_LENGTH_MISMATCH || status == STATUS_BUFFER_TOO_SMALL ||
        status == STATUS_BUFFER_OVERFLOW || NT_SUCCESS(status)) {
        if (bytes < sizeof(*name)) status = STATUS_OBJECT_NAME_INVALID;
        else if (!(name = regAlloc(bytes))) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            __try {
                status = query(object, name, bytes, &bytes);
            } __finally {
                if (AbnormalTermination()) regFree(name);
            }
        }
    }
    if (NT_SUCCESS(status) && (!name->Buffer || !name->Length || name->Length % sizeof(WCHAR)))
        status = STATUS_OBJECT_NAME_INVALID;
    if (NT_SUCCESS(status)) *result = name;
    else regFree(name);
    return status;
}

static NTSTATUS convertedQueryName(HANDLE key, PUNICODE_STRING *result)
{
    PVOID object;
    NTSTATUS status = ObReferenceObjectByHandle(key, 0, NULL, KernelMode, &object, NULL);
    if (!NT_SUCCESS(status)) return status;
    __try {
        status = convertedQueryObjectName(object, result);
    } __finally {
        ObDereferenceObject(object);
    }
    return status;
}

static NTSTATUS convertedResolveParent(PUNICODE_STRING *result)
{
    UNICODE_STRING path;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    NTSTATUS status;

    RtlInitUnicodeString(&path, convertedParentPath);
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return status;
    __try {
        status = convertedQueryName(key, result);
    } __finally {
        ZwClose(key);
    }
    return status;
}

static NTSTATUS convertedDelete(HANDLE host, PUNICODE_STRING tokenValue, PUNICODE_STRING parent,
                                 PCWSTR leaf, ULONG chars, PBOOLEAN deleted)
{
    WCHAR path[sizeof(convertedParentPath) / sizeof(WCHAR) + 1 + WH_CONVERTED_LEAF_MAX];
    UNICODE_STRING name, marker;
    PUNICODE_STRING real;
    OBJECT_ATTRIBUTES attributes;
    WH_CONVERTED_TOKEN expected, actual;
    HANDLE key;
    NTSTATUS status;
    BOOLEAN match, missing;

    *deleted = FALSE;
    WhWcsCopy(path, convertedParentPath, sizeof(path) / sizeof(WCHAR));
    WhWcsAppend(path, L"\\", sizeof(path) / sizeof(WCHAR));
    WhWcsAppend(path, leaf, sizeof(path) / sizeof(WCHAR));
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, DELETE | KEY_QUERY_VALUE, &attributes);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) return STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) return status;

    __try {
        /* These kernels refuse the open-link attribute, so check the target of this handle. */
        status = convertedQueryName(key, &real);
        if (!NT_SUCCESS(status)) __leave;
        match = WhConvertedNameMatches(parent->Buffer, parent->Length / sizeof(WCHAR),
            real->Buffer, real->Length / sizeof(WCHAR), leaf, chars);
        regFree(real);
        if (!match) {
            WhLog("host: dropped a converted Services key record whose name is a registry link\n");
            status = STATUS_SUCCESS;
            __leave;
        }

        RtlInitUnicodeString(&marker, convertedMarker);
        status = convertedReadToken(host, tokenValue, expected, &missing);
        if (NT_SUCCESS(status) && !missing) status = convertedReadToken(key, &marker, actual, &missing);
        if (!NT_SUCCESS(status) && !missing) __leave;
        if (!missing && RtlCompareMemory(expected, actual, sizeof(expected)) == sizeof(expected)) {
            status = ZwDeleteKey(key);
            *deleted = NT_SUCCESS(status);
        } else {
            WhLog("host: dropped a converted Services key record without a matching ownership marker\n");
            status = STATUS_SUCCESS;
        }
    } __finally {
        ZwClose(key);
    }
    return status;
}

static void convertedSweepTokens(HANDLE key, PCWSTR list)
{
    const ULONG header = FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name);
    ULONG buffer[(FIELD_OFFSET(KEY_VALUE_BASIC_INFORMATION, Name) + 210 * sizeof(WCHAR)) / sizeof(ULONG)];
    PKEY_VALUE_BASIC_INFORMATION info = (PKEY_VALUE_BASIC_INFORMATION)buffer;
    UNICODE_STRING value;
    PCWSTR leaf;
    ULONG index = 0, count = 0, got, chars;
    NTSTATUS status;

    for (;;) {
        status = ZwEnumerateValueKey(key, index, KeyValueBasicInformation, info, sizeof(buffer), &got);
        if (status == STATUS_NO_MORE_ENTRIES) break;
        if (status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW) {
            ++index;
            continue;
        }
        if (!NT_SUCCESS(status)) {
            WhLog("host: could not enumerate converted Services key tokens -> %x\n", status);
            break;
        }
        if (got < header || got > sizeof(buffer) || info->NameLength > got - header ||
            info->NameLength % sizeof(WCHAR)) {
            WhLog("host: malformed value name during converted Services key token cleanup\n");
            ++index;
            continue;
        }
        leaf = info->Name;
        chars = info->NameLength / sizeof(WCHAR);
        if (whVolatilePrefix(&leaf, &chars, "TOKEN.") && !list[whConvertedFind(list, leaf, chars)]) {
            value.Buffer = info->Name;
            value.Length = value.MaximumLength = (USHORT)info->NameLength;
            status = ZwDeleteValueKey(key, &value);
            if (NT_SUCCESS(status)) {
                ++count;
                continue;
            }
            WhLog("host: could not remove stray converted Services key token -> %x\n", status);
        }
        ++index;
    }
    if (count) WhLog("host: removed %u stray converted Services key tokens\n", count);
}

static void convertedSweepWork(void *argument)
{
    static const WCHAR empty[] = {0, 0};
    PKEY_VALUE_PARTIAL_INFORMATION info = NULL;
    PUNICODE_STRING parent = NULL;
    UNICODE_STRING value, tokenValue;
    WCHAR tokenName[210];
    HANDLE key = NULL;
    PWSTR list;
    ULONG used, start, chars, count = 0;
    NTSTATUS status;
    BOOLEAN deleted, malformed;

    __try {
        status = convertedResolveParent(&parent);
        if (!NT_SUCCESS(status)) WhLog("host: could not resolve the Services key name -> %x\n", status);
        status = convertedOpen(&key);
        if (NT_SUCCESS(status)) {
            RtlInitUnicodeString(&value, convertedValue);
            /* Without a resolved parent, preserve the list even if it is malformed. */
            if (parent) status = convertedReadList(key, &value, 0, &info, &used);
            else status = convertedRead(key, &value, 0, &info, &used, &malformed);
            if (NT_SUCCESS(status)) {
                list = (PWSTR)info->Data;
                for (start = 0; parent && list[start]; ) {
                    chars = (ULONG)WhWcsLen(list + start);
                    convertedTokenName(&tokenValue, tokenName, list + start, chars);
                    status = convertedDelete(key, &tokenValue, parent, list + start, chars, &deleted);
                    if (deleted) ++count;
                    if (NT_SUCCESS(status)) {
                        status = ZwDeleteValueKey(key, &tokenValue);
                        if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND) {
                            /* Keep the record: the next sweep drops it and retries the token. */
                            WhLog("host: could not remove converted Services key token -> %x\n", status);
                            start += chars + 1;
                        } else if (!WhConvertedRemoveAt(list, &used, start, chars)) start += chars + 1;
                    } else {
                        WhLog("host: could not delete a converted Services key -> %x\n", status);
                        start += chars + 1;
                    }
                }
                if (parent) {
                    /* Leave failed deletions recorded so the next startup can retry them. */
                    status = convertedWriteList(key, &value, list, used);
                    WhLog("host: removed %u converted Services keys\n", count);
                }
                convertedSweepTokens(key, list);
            } else if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
                convertedSweepTokens(key, empty);
            }
        }
    } __finally {
        regFree(info);
        regFree(parent);
        if (key) ZwClose(key);
    }
    *(NTSTATUS *)argument = status;
}

void WhConvertedKeysRemove(void)
{
    NTSTATUS status, dispatch;
    WH_CONVERT_EXCEPTION exception = { FALSE, STATUS_SUCCESS };

    if (!WhConvertedSystem(WhNtVersion)) return;
    status = convertedAcquire();
    if (!NT_SUCCESS(status)) return;
    __try {
        dispatch = convertedInSystem(convertedSweepWork, &status, &exception);
        if (!NT_SUCCESS(dispatch)) status = exception.Raised ? exception.Code : dispatch;
    } __finally {
        convertedRelease();
    }
    if (!NT_SUCCESS(status) && status != STATUS_OBJECT_NAME_NOT_FOUND)
        WhLog("host: converted Services key cleanup -> %x\n", status);
}

/* The kernel's ZwCreateKey and ZwOpenKey take the caller's
 * OBJECT_ATTRIBUTES. OBJ_KERNEL_HANDLE (0x200) has no meaning before
 * Windows 2000: the host clears it on a copy before the kernel sees it, as
 * for PsCreateSystemThread (design record 0045, section 3.6). */
/* The forwarding's context: the arguments besides the attributes. */
typedef struct {
    PHANDLE Result;
    ACCESS_MASK Access;
} WH_OPEN_KEY_CTX;
static long openKeyCall(void *context, void *attributes)
{
    WH_OPEN_KEY_CTX *ctx = (WH_OPEN_KEY_CTX *)context;
    return ZwOpenKey(ctx->Result, ctx->Access, (POBJECT_ATTRIBUTES)attributes);
}
static NTSTATUS NTAPI hostZwOpenKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    WH_OPEN_KEY_CTX ctx;
    ctx.Result = result;
    ctx.Access = access;
    return (NTSTATUS)WhAttributesForward(openKeyCall, &ctx,
        (const WH_OBJECT_ATTRIBUTES *)attributes, WhNtVersion);
}
typedef struct {
    PHANDLE Result;
    ACCESS_MASK Access;
    ULONG Title;
    PUNICODE_STRING ClassName;
    ULONG Options;
    PULONG Disposition;
} WH_CREATE_KEY_CTX;
typedef NTSTATUS (NTAPI *OPEN_BY_POINTER)(PVOID, ULONG, PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);
typedef VOID (NTAPI *CONVERTED_SUBJECT_FN)(PSECURITY_SUBJECT_CONTEXT);

/* A new key takes its owner and default protection from the thread that
 * makes it: another System thread may make it only for one that does not
 * impersonate. Where that cannot be asked the thread keeps the call. */
static BOOLEAN createKeyImpersonates(void)
{
    CONVERTED_SUBJECT_FN capture = (CONVERTED_SUBJECT_FN)regSystemName("SeCaptureSubjectContext");
    CONVERTED_SUBJECT_FN release = (CONVERTED_SUBJECT_FN)regSystemName("SeReleaseSubjectContext");
    SECURITY_SUBJECT_CONTEXT subject;
    BOOLEAN impersonates;
    if (!capture || !release) return TRUE;
    capture(&subject);
    impersonates = (BOOLEAN)(subject.ClientToken != NULL);
    release(&subject);
    return impersonates;
}
static long createKeyCall(void *context, void *attributes)
{
    WH_CREATE_KEY_CTX *ctx = (WH_CREATE_KEY_CTX *)context;
    if (WhKeyWriteNeedsThread() && !createKeyImpersonates())
        return WhCreateKey(ctx->Result, ctx->Access, (POBJECT_ATTRIBUTES)attributes,
            ctx->Title, ctx->ClassName, ctx->Options, ctx->Disposition);
    return ZwCreateKey(ctx->Result, ctx->Access, (POBJECT_ATTRIBUTES)attributes,
        ctx->Title, ctx->ClassName, ctx->Options, ctx->Disposition);
}
typedef NTSTATUS (NTAPI *CONVERTED_SET_THREAD)(HANDLE, THREADINFOCLASS, PVOID, ULONG);

/* NT DDK SECURITY_CLIENT_CONTEXT prefix. Both 3.5x SeImpersonateClient
 * exports use only these fields; no remote token control is needed. */
typedef struct {
    SECURITY_QUALITY_OF_SERVICE Qos;
    PACCESS_TOKEN ClientToken;
    BOOLEAN DirectlyAccessClientToken;
    BOOLEAN DirectAccessEffectiveOnly;
} CONVERTED_CLIENT;
typedef VOID (NTAPI *CONVERTED_IMPERSONATE)(CONVERTED_CLIENT *, PETHREAD);
typedef struct {
    CONVERTED_SUBJECT_FN Capture, Release;
    CONVERTED_IMPERSONATE Impersonate;
    CONVERTED_SET_THREAD SetThread;
    SECURITY_SUBJECT_CONTEXT Context;
} CONVERTED_SUBJECT;

typedef struct {
    WH_CREATE_KEY_CTX Image;
    OBJECT_ATTRIBUTES Attributes;
    CONVERTED_RECORD Record;
    WH_CONVERTED_TOKEN Token;
    CONVERTED_SUBJECT Subject;
    BOOLEAN SystemHandle;
    WH_CONVERT_EXCEPTION *Exception;
} CONVERTED_CREATE;

static int convertedIsSystem(void) { return IoGetCurrentProcess() == PsInitialSystemProcess; }

static NTSTATUS convertedPost(void (*routine)(void *), void *argument, WH_CONVERT_EXCEPTION *exception)
{
    CONVERTED_REQUEST request;
    KIRQL old;

    if (!convertedThreadReady) {
        WhLog("host: converted Services key thread is unavailable\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    request.Exception.Raised = FALSE;
    request.Routine = routine;
    request.Argument = argument;
    KeInitializeEvent(&request.Done, SynchronizationEvent, FALSE);
    KeAcquireSpinLock(&convertedRequestLock, &old);
    InsertTailList(&convertedRequests, &request.Link);
    KeReleaseSpinLock(&convertedRequestLock, old);
    KeSetEvent(&convertedWork, IO_NO_INCREMENT, FALSE);
    /* A non-alertable kernel wait keeps both stack frames resident. */
    WhWaitForSingleObject(&request.Done, Executive, KernelMode, FALSE, NULL);
    if (request.Exception.Raised) convertedSaveException(exception, request.Exception.Code);
    return request.Status;
}

static NTSTATUS convertedProbe(void *context, HANDLE *handle)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    OBJECT_ATTRIBUTES probe;
    NTSTATUS status;

    InitializeObjectAttributes(&probe, create->Attributes.ObjectName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(handle, KEY_QUERY_VALUE, &probe);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND) {
        *handle = NULL;
        return STATUS_SUCCESS;
    }
    return status;
}

static NTSTATUS convertedRecordKey(void *context)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    NTSTATUS status = convertedInSystem(convertedRecordWork, &create->Record, create->Exception);

    if (NT_SUCCESS(status)) status = create->Record.Status;
    else if (create->Record.Added)
        convertedInSystem(convertedForgetWork, &create->Record, create->Exception);

    if (!NT_SUCCESS(status)) WhLog("host: could not record converted Services key -> %x\n", status);
    return status;
}

static NTSTATUS convertedCaptureSubject(CONVERTED_SUBJECT *subject)
{
    subject->Capture = (CONVERTED_SUBJECT_FN)regSystemName("SeCaptureSubjectContext");
    subject->Release = (CONVERTED_SUBJECT_FN)regSystemName("SeReleaseSubjectContext");
    subject->Impersonate = (CONVERTED_IMPERSONATE)regSystemName("SeImpersonateClient");
    subject->SetThread = (CONVERTED_SET_THREAD)regSystemName("ZwSetInformationThread");
    if (!subject->Capture || !subject->Release || !subject->Impersonate || !subject->SetThread) {
        WhLog("host: missing converted key subject routine\n");
        return STATUS_PROCEDURE_NOT_FOUND;
    }
    subject->Capture(&subject->Context);
    return STATUS_SUCCESS;
}

static void convertedLeaveSubject(void *argument)
{
    CONVERTED_SUBJECT *subject = (CONVERTED_SUBJECT *)argument;
    HANDLE token = NULL;
    NTSTATUS status;

    if (!subject->Capture) return;
    __try {
        status = subject->SetThread(NtCurrentThread(), ThreadImpersonationToken, &token, sizeof(token));
    } __finally {
        if (AbnormalTermination() || !NT_SUCCESS(status)) {
            CONVERTED_CLIENT client;
            /* Both 3.5x kernels also clear with a null client token, without
             * allocating. Never leave the persistent worker impersonating. */
            WhZero(&client, sizeof(client));
            subject->Impersonate(&client, NULL);
        }
    }
    if (!NT_SUCCESS(status))
        WhLog("host: converted key subject reset through SeImpersonateClient -> %x\n", status);
}

static NTSTATUS convertedEnterSubject(void *argument)
{
    CONVERTED_SUBJECT *subject = (CONVERTED_SUBJECT *)argument;
    SECURITY_SUBJECT_CONTEXT active;
    CONVERTED_CLIENT client;
    BOOLEAN installed = FALSE;

    if (!subject->Capture) return STATUS_SUCCESS;
    /* SeCreateClientSecurity refuses Anonymous and Identification. Both
     * NT 3.5x kernels let SeImpersonateClient install the captured token at
     * its original level. SeAssignSecurity selects that same effective token
     * for default owner/group/DACL, inheritance and explicit-owner validation. */
    WhZero(&client, sizeof(client));
    client.Qos.Length = sizeof(client.Qos);
    client.Qos.ImpersonationLevel = subject->Context.ClientToken ?
        subject->Context.ImpersonationLevel : SecurityImpersonation;
    client.ClientToken = subject->Context.ClientToken ?
        subject->Context.ClientToken : subject->Context.PrimaryToken;
    __try {
        subject->Impersonate(&client, NULL);
        /* The old void API can fail to allocate the thread's impersonation state. */
        subject->Capture(&active);
        installed = active.ClientToken == client.ClientToken &&
            active.ImpersonationLevel == client.Qos.ImpersonationLevel;
        subject->Release(&active);
    } __finally {
        if (!installed || AbnormalTermination()) convertedLeaveSubject(subject);
    }
    if (!installed) {
        WhLog("host: could not install converted key subject\n");
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    return STATUS_SUCCESS;
}

typedef struct {
    WH_CREATE_KEY_CTX *Create;
    OBJECT_ATTRIBUTES *Attributes;
    NTSTATUS Status;
    CONVERTED_SUBJECT *Subject;
    WH_CONVERT_EXCEPTION *Exception;
} CONVERTED_NATIVE;

static NTSTATUS convertedNativeCreate(void *argument)
{
    CONVERTED_NATIVE *native = (CONVERTED_NATIVE *)argument;
    return (NTSTATUS)WhAttributesForward(createKeyCall, native->Create,
        (const WH_OBJECT_ATTRIBUTES *)native->Attributes, WhNtVersion);
}

/* Report the raise as a failure until the subject and transaction are released. */
static NTSTATUS convertedNativeGuard(void *argument)
{
    CONVERTED_NATIVE *native = (CONVERTED_NATIVE *)argument;

    __try {
        return convertedNativeCreate(argument);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        convertedSaveException(native->Exception, (NTSTATUS)GetExceptionCode());
        return STATUS_UNSUCCESSFUL;
    }
}

static void convertedNativeWork(void *argument)
{
    CONVERTED_NATIVE *native = (CONVERTED_NATIVE *)argument;
    native->Status = WhCreateWithSubject(convertedEnterSubject, convertedLeaveSubject,
        native->Subject, convertedNativeGuard, native);
}

static void convertedFallbackWork(void *argument)
{
    CONVERTED_NATIVE *native = (CONVERTED_NATIVE *)argument;
    WH_CREATE_KEY_CTX *image = native->Create;
    WH_CREATE_KEY_CTX local = *image;
    CONVERTED_NATIVE work = *native;
    HANDLE handle = NULL;
    ULONG disposition = 0;

    local.Result = &handle;
    local.Disposition = &disposition;
    work.Create = &local;
    __try {
        if (work.Subject) convertedNativeWork(&work);
        else work.Status = convertedNativeGuard(&work);
        native->Status = work.Status;
        if (NT_SUCCESS(work.Status)) {
            if (image->Disposition) *image->Disposition = disposition;
            *image->Result = handle;
            handle = NULL;
        }
    } __finally {
        if (handle) ZwClose(handle);
    }
}

static NTSTATUS convertedCreateKey(void *context, HANDLE *handle, ULONG *disposition)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    WH_CREATE_KEY_CTX system = create->Image;
    OBJECT_ATTRIBUTES attributes = create->Attributes;
    CONVERTED_NATIVE native;
    NTSTATUS status;

    /* Inheritance belongs to the image's handle. Keep the System handle private. */
    attributes.Attributes &= ~OBJ_INHERIT;
    system.Result = handle;
    system.Access = KEY_SET_VALUE | DELETE;
    system.Disposition = disposition;
    native.Create = &system;
    native.Attributes = &attributes;
    native.Subject = &create->Subject;
    native.Exception = create->Exception;

    status = convertedRun(convertedNativeWork, &native, create->Exception);
    if (!NT_SUCCESS(status)) native.Status = status;
    if (!NT_SUCCESS(native.Status))
        WhLog("host: could not create a converted Services key -> %x\n", native.Status);
    else if (*disposition == REG_OPENED_EXISTING_KEY)
        WhLog("host: converted Services key already created before the System create\n");
    return native.Status;
}

static NTSTATUS convertedSetMarker(void *context, HANDLE handle)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    UNICODE_STRING marker;
    NTSTATUS status;

    RtlInitUnicodeString(&marker, convertedMarker);
    __try {
        status = WhSetValueKey(handle, &marker, 0, REG_BINARY, create->Token, sizeof(create->Token));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        convertedSaveException(create->Exception, (NTSTATUS)GetExceptionCode());
        status = STATUS_UNSUCCESSFUL;
    }
    if (!NT_SUCCESS(status)) WhLog("host: could not mark a converted Services key -> %x\n", status);
    return status;
}

static NTSTATUS convertedReference(void *context, HANDLE handle, void **object)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    NTSTATUS status;

    __try {
        status = ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, object, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        convertedSaveException(create->Exception, (NTSTATUS)GetExceptionCode());
        status = STATUS_UNSUCCESSFUL;
    }

    if (!NT_SUCCESS(status)) WhLog("host: could not reference a converted Services key -> %x\n", status);
    return status;
}

static NTSTATUS convertedOpenByPointer(void *context, void *object)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    WH_CREATE_KEY_CTX *image = &create->Image;
    OPEN_BY_POINTER open;
    HANDLE handle = NULL;
    NTSTATUS status;

    if (!WhConvertedSystem(WhNtVersion)) return STATUS_NOT_SUPPORTED;
    open = (OPEN_BY_POINTER)regSystemName("ObOpenObjectByPointer");
    __try {
        status = open ? open(object, create->SystemHandle ? 0 : create->Attributes.Attributes & OBJ_INHERIT,
            NULL, image->Access, NULL, KernelMode, &handle) : STATUS_PROCEDURE_NOT_FOUND;
        if (NT_SUCCESS(status)) {
            if (image->Disposition) *image->Disposition = REG_CREATED_NEW_KEY;
            *image->Result = handle;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        convertedSaveException(create->Exception, (NTSTATUS)GetExceptionCode());
        status = STATUS_UNSUCCESSFUL;
    }
    if (!NT_SUCCESS(status)) {
        if (handle) ZwClose(handle);
        WhLog("host: could not open the image's converted Services key handle -> %x\n", status);
    }
    return status;
}

static void convertedRollback(HANDLE handle)
{
    NTSTATUS status = ZwDeleteKey(handle);

    if (!NT_SUCCESS(status))
        WhLog("host: could not roll back a converted Services key -> %x (stable key may remain)\n", status);
}

static void convertedCloseHandle(HANDLE handle) { ZwClose(handle); }

static void convertedForgetKey(void *context)
{
    CONVERTED_CREATE *create = (CONVERTED_CREATE *)context;
    NTSTATUS status = convertedInSystem(convertedForgetWork, &create->Record, create->Exception);

    if (NT_SUCCESS(status)) status = create->Record.Status;

    if (!NT_SUCCESS(status)) WhLog("host: could not remove converted Services key record -> %x\n", status);
}

static void convertedDereference(void *object) { ObDereferenceObject(object); }

static const WH_CONVERT_OPS convertedOps = {
    convertedIsSystem, convertedRun, convertedPost, convertedProbe, convertedRecordKey, convertedCreateKey,
    convertedSetMarker, convertedReference, convertedOpenByPointer, convertedRollback,
    convertedCloseHandle, convertedForgetKey, convertedDereference
};

static NTSTATUS convertedInSystem(void (*routine)(void *), void *argument,
                                  WH_CONVERT_EXCEPTION *exception)
{
    if (!WhConvertedSystem(WhNtVersion)) return STATUS_NOT_SUPPORTED;
    return WhInSystem(&convertedOps, routine, argument, exception);
}

typedef struct {
    WH_KEY_OPERATION Operation;
    HANDLE Key;
    ULONG Index;
    PUNICODE_STRING Name;
    ULONG Information;
    PVOID Buffer;
    ULONG Length;
    PULONG Result;
    NTSTATUS Status;
} CONVERTED_KEY_CALL;

static void convertedKeyWork(void *argument)
{
    CONVERTED_KEY_CALL *call = (CONVERTED_KEY_CALL *)argument;

    switch (call->Operation) {
    case WhKeyClose:
        call->Status = ZwClose(call->Key);
        break;
    case WhKeyQuery:
        call->Status = ZwQueryKey(call->Key, (KEY_INFORMATION_CLASS)call->Information,
            call->Buffer, call->Length, call->Result);
        break;
    case WhKeyEnumerate:
        call->Status = ZwEnumerateKey(call->Key, call->Index, (KEY_INFORMATION_CLASS)call->Information,
            call->Buffer, call->Length, call->Result);
        break;
    case WhKeyQueryValue:
        call->Status = ZwQueryValueKey(call->Key, call->Name, (KEY_VALUE_INFORMATION_CLASS)call->Information,
            call->Buffer, call->Length, call->Result);
        break;
    case WhKeyEnumerateValue:
        call->Status = ZwEnumerateValueKey(call->Key, call->Index, (KEY_VALUE_INFORMATION_CLASS)call->Information,
            call->Buffer, call->Length, call->Result);
        break;
    case WhKeySetValue:
        call->Status = WhSetValueKey(call->Key, call->Name, 0, call->Information, call->Buffer, call->Length);
        break;
    case WhKeyDelete:
        call->Status = ZwDeleteKey(call->Key);
        break;
    case WhKeyOpen:
        call->Status = ZwOpenKey((PHANDLE)call->Key, call->Information, (POBJECT_ATTRIBUTES)call->Buffer);
        break;
    case WhKeyDeleteValue:
        call->Status = ZwDeleteValueKey(call->Key, call->Name);
        break;
    default:
        call->Status = STATUS_INVALID_PARAMETER;
        break;
    }
}

static NTSTATUS convertedKeyCall(WH_KEY_OPERATION operation, HANDLE key, ULONG index, PUNICODE_STRING name,
    ULONG information, PVOID buffer, ULONG length, PULONG result, WH_CONVERT_EXCEPTION *exception)
{
    CONVERTED_KEY_CALL call;
    NTSTATUS status;

    call.Operation = operation;
    call.Key = key;
    call.Index = index;
    call.Name = name;
    call.Information = information;
    call.Buffer = buffer;
    call.Length = length;
    call.Result = result;
    status = convertedAcquire();
    if (!NT_SUCCESS(status)) return status;
    __try {
        status = convertedInSystem(convertedKeyWork, &call, exception);
    } __finally {
        convertedRelease();
    }
    return NT_SUCCESS(status) ? call.Status : status;
}

NTSTATUS WhRegistryKeyCall(WH_KEY_OPERATION operation, HANDLE key, ULONG index, PUNICODE_STRING name,
    ULONG information, PVOID buffer, ULONG length, PULONG result)
{
    WH_CONVERT_EXCEPTION exception = { FALSE, STATUS_SUCCESS };
    NTSTATUS status = convertedKeyCall(operation, key, index, name, information, buffer, length, result, &exception);
    return convertedRaise(status, &exception);
}

static NTSTATUS convertedCopyString(PUNICODE_STRING copy, PCUNICODE_STRING source)
{
    PWSTR buffer, allocated = NULL;
    NTSTATUS status = STATUS_SUCCESS;

    __try {
        *copy = *source;
        buffer = copy->Buffer;
        if (copy->MaximumLength > copy->Length) copy->MaximumLength = copy->Length;
        if (!copy->Length || !buffer) return STATUS_SUCCESS;
        allocated = regAlloc(copy->Length);
        if (!allocated) return STATUS_INSUFFICIENT_RESOURCES;
        WhCopy(allocated, buffer, copy->Length);
        copy->Buffer = allocated;
    } __except (status = (NTSTATUS)GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        regFree(allocated);
    }
    return status;
}

typedef BOOLEAN (NTAPI *CONVERTED_VALID_SD)(PSECURITY_DESCRIPTOR);
typedef ULONG (NTAPI *CONVERTED_LENGTH_SD)(PSECURITY_DESCRIPTOR);
typedef NTSTATUS (NTAPI *CONVERTED_RELATIVE_SD)(PSECURITY_DESCRIPTOR, PSECURITY_DESCRIPTOR, PULONG);

static NTSTATUS convertedCopyRelative(const WH_SD_RELATIVE *source, WH_SD_RELATIVE *copy, ULONG bytes)
{
    ULONG offsets[4], *targets[4], used = sizeof(*copy), i;
    const UCHAR *base = (const UCHAR *)source;

    /* The legacy length routine sums component sizes. Repack the components
     * so arbitrary padding between offsets is outside the copy. */
    *copy = *source;
    offsets[0] = copy->Owner;
    offsets[1] = copy->Group;
    offsets[2] = (copy->Control & WH_SE_SACL_PRESENT) ? copy->Sacl : 0;
    offsets[3] = (copy->Control & WH_SE_DACL_PRESENT) ? copy->Dacl : 0;
    targets[0] = &copy->Owner;
    targets[1] = &copy->Group;
    targets[2] = &copy->Sacl;
    targets[3] = &copy->Dacl;
    for (i = 0; i < 4; ++i) {
        ULONG offset = offsets[i], length, aligned;
        PUCHAR target;

        *targets[i] = 0;
        if (!offset) continue;
        if (offset < sizeof(*source) || offset > ~(ULONG_PTR)0 - (ULONG_PTR)base ||
            ~(ULONG_PTR)0 - (ULONG_PTR)(base + offset) < sizeof(ACL))
            return STATUS_INVALID_SECURITY_DESCR;
        length = i < 2 ? 8UL + 4UL * base[offset + 1] : ((const ACL *)(base + offset))->AclSize;
        aligned = (length + 3) & ~3UL;
        if (length < sizeof(ACL) || aligned > bytes - used || length > ~(ULONG_PTR)0 - (ULONG_PTR)(base + offset))
            return STATUS_INVALID_SECURITY_DESCR;
        target = (PUCHAR)copy + used;
        WhCopy(target, base + offset, length);
        /* Bound the validator to the data we copied if the source changed. */
        if (i < 2) {
            if (length != 8UL + 4UL * target[1]) return STATUS_INVALID_SECURITY_DESCR;
        } else if (((PACL)target)->AclSize != length || !WhSdAclFits(target, length))
            return STATUS_INVALID_SECURITY_DESCR;
        *targets[i] = used;
        used += aligned;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS convertedCopySecurity(PSECURITY_DESCRIPTOR source, PSECURITY_DESCRIPTOR *copy)
{
    CONVERTED_VALID_SD valid;
    CONVERTED_LENGTH_SD length;
    CONVERTED_RELATIVE_SD relative;
    ULONG bytes;
    WH_SD_ABSOLUTE absolute;
    BOOLEAN alreadyRelative;
    NTSTATUS status = STATUS_INVALID_SECURITY_DESCR;

    valid = (CONVERTED_VALID_SD)regSystemName("RtlValidSecurityDescriptor");
    length = (CONVERTED_LENGTH_SD)regSystemName("RtlLengthSecurityDescriptor");
    relative = (CONVERTED_RELATIVE_SD)regSystemName("RtlAbsoluteToSelfRelativeSD");
    if (!valid || !length || !relative) {
        WhLog("host: missing converted key security descriptor routine\n");
        return STATUS_PROCEDURE_NOT_FOUND;
    }
    __try {
        if (valid(source)) {
            WhCopy(&absolute, source, sizeof(absolute));
            alreadyRelative = (absolute.Control & WH_SE_SELF_RELATIVE) != 0;
            bytes = length(alreadyRelative ? source : &absolute);
            if (bytes >= sizeof(WH_SD_RELATIVE)) {
                *copy = regAlloc(bytes);
                if (!*copy) status = STATUS_INSUFFICIENT_RESOURCES;
                else {
                    WhZero(*copy, bytes);
                    status = alreadyRelative ? convertedCopyRelative(source, *copy, bytes) :
                        relative(&absolute, *copy, &bytes);
                    if (!NT_SUCCESS(status) || !valid(*copy)) status = STATUS_INVALID_SECURITY_DESCR;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        status = STATUS_INVALID_SECURITY_DESCR;
    }
    return status;
}

static NTSTATUS convertedCopyQos(PSECURITY_QUALITY_OF_SERVICE source, PVOID *copy)
{
    PSECURITY_QUALITY_OF_SERVICE qos;
    NTSTATUS status = STATUS_SUCCESS;

    /* Like both NT 3.5x kernels' capture of a kernel-mode caller's object
     * attributes: the whole structure is copied and Length is not checked. */
    __try {
        qos = regAlloc(sizeof(*qos));
        if (!qos) return STATUS_INSUFFICIENT_RESOURCES;
        *copy = qos;
        WhCopy(qos, source, sizeof(*qos));
    } __except (status = (NTSTATUS)GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        /* The caller owns any allocation made before the fault. */
    }
    return status;
}

static NTSTATUS registryCreate(WH_CREATE_KEY_CTX *image, POBJECT_ATTRIBUTES attributes, PBOOLEAN systemHandle)
{
    CONVERTED_CREATE create;
    CONVERTED_NATIVE native;
    UNICODE_STRING name, classCopy;
    PCWSTR leaf = NULL;
    ULONG leafChars;
    NTSTATUS status;
    WH_CONVERT_EXCEPTION exception = { FALSE, STATUS_SUCCESS };
    BOOLEAN captured = FALSE, forward, owned = systemHandle && *systemHandle;
    BOOLEAN candidate = WhConvertedSystem(WhNtVersion) && attributes &&
        (image->Options & REG_OPTION_VOLATILE) && !(image->Options & (2 | 4));
    PVOID nameCopy = NULL, classBuffer = NULL, sd = NULL, qos = NULL;

    if (candidate || owned) {
        create.Attributes = *attributes;
        candidate = candidate && !create.Attributes.RootDirectory && create.Attributes.ObjectName;
    }
    if (!candidate && !owned) {
        if (systemHandle) return createKeyCall(image, attributes);
        return (NTSTATUS)WhAttributesForward(createKeyCall, image,
            (const WH_OBJECT_ATTRIBUTES *)attributes, WhNtVersion);
    }

    create.Image = *image;
    create.Exception = &exception;
    create.Subject.Capture = NULL;
    if (create.Attributes.ObjectName) {
        status = convertedCopyString(&name, create.Attributes.ObjectName);
        if (!NT_SUCCESS(status)) return status;
        if (name.Length) nameCopy = name.Buffer;
        create.Attributes.ObjectName = &name;
    }
    if (candidate && !(name.Length % sizeof(WCHAR)))
        WhVolatileServicesLeaf(WhNtVersion, name.Buffer, name.Length / sizeof(WCHAR),
            image->Options, &leaf, &leafChars);
    if (!leaf && !owned) {
        __try {
            if (systemHandle) status = createKeyCall(&create.Image, &create.Attributes);
            else status = (NTSTATUS)WhAttributesForward(createKeyCall, &create.Image,
                (const WH_OBJECT_ATTRIBUTES *)&create.Attributes, WhNtVersion);
        } __finally {
            regFree(nameCopy);
        }
        return status;
    }

    __try {
        create.SystemHandle = systemHandle != NULL;
        if (leaf) {
            /* The leaf rule strips one trailing backslash from the copied name. */
            name.Length = (USHORT)((leaf - name.Buffer + leafChars) * sizeof(WCHAR));
            create.Image.Options &= ~REG_OPTION_VOLATILE;
        }
        if (image->ClassName) {
            status = convertedCopyString(&classCopy, image->ClassName);
            if (!NT_SUCCESS(status)) __leave;
            if (classCopy.Length && !classCopy.Buffer) {
                status = STATUS_INVALID_PARAMETER;
                __leave;
            }
            if (classCopy.Length) classBuffer = classCopy.Buffer;
            create.Image.ClassName = &classCopy;
        }
        if (create.Attributes.SecurityDescriptor) {
            status = convertedCopySecurity(create.Attributes.SecurityDescriptor, &sd);
            if (!NT_SUCCESS(status)) __leave;
            create.Attributes.SecurityDescriptor = sd;
        }
        if (create.Attributes.SecurityQualityOfService) {
            status = convertedCopyQos(create.Attributes.SecurityQualityOfService, &qos);
            if (!NT_SUCCESS(status)) __leave;
            create.Attributes.SecurityQualityOfService = qos;
        }
        /* A key returned in System can be released later outside System. */
        if (create.SystemHandle && !convertedThreadReady) {
            WhLog("host: converted Services key thread is unavailable for PortCls\n");
            status = STATUS_INSUFFICIENT_RESOURCES;
            __leave;
        }
        if (!convertedIsSystem()) {
            status = convertedCaptureSubject(&create.Subject);
            if (!NT_SUCCESS(status)) __leave;
            captured = TRUE;
        }

        status = convertedAcquire();
        if (!NT_SUCCESS(status)) __leave;
        __try {
            if (leaf && WK_LOAD(&convertedClosed)) {
                status = STATUS_SHUTDOWN_IN_PROGRESS;
            } else {
                forward = TRUE;
                if (leaf) {
                    create.Record.Leaf = leaf;
                    create.Record.LeafChars = leafChars;
                    create.Record.Added = FALSE;
                    create.Record.Token = create.Token;
                    status = WhConvertedCreate(&convertedOps, WhNtVersion, &create, create.SystemHandle, &forward, &exception);
                }
                if (forward) {
                    /* Keep the fallback stable if the probed key has disappeared. */
                    native.Create = &create.Image;
                    native.Attributes = &create.Attributes;
                    native.Subject = &create.Subject;
                    native.Exception = &exception;
                    if (create.SystemHandle) {
                        create.Attributes.Attributes &= ~OBJ_INHERIT;
                        status = convertedInSystem(convertedFallbackWork, &native, &exception);
                        if (NT_SUCCESS(status)) status = native.Status;
                    } else {
                        native.Subject = NULL;
                        status = convertedRun(convertedFallbackWork, &native, &exception);
                        if (NT_SUCCESS(status)) status = native.Status;
                    }
                } else if (NT_SUCCESS(status)) {
                    WhLogWide("host: volatile key under Services made stable on NT 3.5x: ", leaf, leafChars);
                }
                if (systemHandle && NT_SUCCESS(status)) *systemHandle = TRUE;
            }
        } __finally {
            convertedRelease();
        }
    } __finally {
        if (captured) create.Subject.Release(&create.Subject.Context);
        regFree(qos);
        regFree(sd);
        regFree(classBuffer);
        regFree(nameCopy);
    }
    return convertedRaise(status, &exception);
}

static NTSTATUS NTAPI hostZwCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
                                      ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    WH_CREATE_KEY_CTX image;

    image.Result = result;
    image.Access = access;
    image.Title = title;
    image.ClassName = className;
    image.Options = options;
    image.Disposition = disposition;
    return registryCreate(&image, attributes, NULL);
}
#define rawZwOpenKey hostZwOpenKey
#define rawZwCreateKey hostZwCreateKey
#include "../kernel/wdmregwrap.h"

NTSTATUS NTAPI WhRegistryCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition, PBOOLEAN systemHandle)
{
    WH_CREATE_KEY_CTX image;

    /* PortCls creates are outside the hosted registry callback wrappers. */
    image.Result = result;
    image.Access = access;
    image.Title = title;
    image.ClassName = className;
    image.Options = options;
    image.Disposition = disposition;
    return registryCreate(&image, attributes, systemHandle);
}

static NTSTATUS NTAPI regZwClose(HANDLE handle)
{
    PVOID object = regWatched() ? regObject(handle) : NULL;
    if (object) {
        WK_REG_OBJECT information = { object };
        regNotify(14, &information);
        regRelease(object);
    }
    return ZwClose(handle);
}
static VOID regClose(HANDLE handle) { regZwClose(handle); }
#include "../kernel/wdmregroot.h"

/* The 2000 DDK ntifs.h declares the token and by-pointer services.
 * Access masks are from WDK 7.1 ntifs.h and winnt.h. */
typedef struct { PVOID Sid; ULONG Attributes; } WH_TOKEN_USER;
typedef NTSTATUS (NTAPI *QUERY_TOKEN)(PACCESS_TOKEN, ULONG, PVOID *);
typedef NTSTATUS (NTAPI *SID_TEXT)(PUNICODE_STRING, PVOID, BOOLEAN);
typedef VOID (NTAPI *FREE_TEXT)(PUNICODE_STRING);
typedef NTSTATUS (NTAPI *REG_OPEN_PROCESS_TOKEN)(HANDLE, ACCESS_MASK, PHANDLE);
typedef NTSTATUS (NTAPI *REG_OPEN_THREAD_TOKEN)(HANDLE, ACCESS_MASK, BOOLEAN, PHANDLE);
typedef NTSTATUS (NTAPI *REG_QUERY_TOKEN)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS (NTAPI *OPEN_BY_POINTER)(PVOID, ULONG, PVOID, ACCESS_MASK,
    POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);

typedef struct {
    PVOID Thread;
    PEPROCESS Process;
    PSTR Buffer;
    ULONG Chars;
} WH_REG_USER_ROOT;

static NTSTATUS ntRegQueryTokenUser(HANDLE handle, PVOID *user)
{
    QUERY_TOKEN query = (QUERY_TOKEN)WhSystemRoutine("SeQueryInformationToken");
    REG_QUERY_TOKEN queryHandle;
    PVOID token;
    ULONG bytes = 0;
    NTSTATUS status;

    if (query) {
        status = ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, &token, NULL);
        if (!NT_SUCCESS(status)) return status;
        status = query(token, 1, user);           /* TokenUser */
        ObDereferenceObject(token);
        return status;
    }
    queryHandle = (REG_QUERY_TOKEN)WhSystemRoutine("ZwQueryInformationToken");
    if (!queryHandle) return STATUS_PROCEDURE_NOT_FOUND;
    status = queryHandle(handle, 1, NULL, 0, &bytes);
    if ((status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW) &&
        bytes >= sizeof(WH_TOKEN_USER)) {
        *user = regAlloc(bytes);
        status = *user ? queryHandle(handle, 1, *user, bytes, &bytes) : STATUS_INSUFFICIENT_RESOURCES;
    }
    return status;
}

static NTSTATUS ntRegUserRootInSystem(PVOID context)
{
    WH_REG_USER_ROOT *root = context;
    OPEN_BY_POINTER open = (OPEN_BY_POINTER)WhSystemRoutine("ObOpenObjectByPointer");
    REG_OPEN_PROCESS_TOKEN openProcess = (REG_OPEN_PROCESS_TOKEN)WhSystemRoutine("ZwOpenProcessToken");
    REG_OPEN_THREAD_TOKEN openThread = (REG_OPEN_THREAD_TOKEN)WhSystemRoutine("ZwOpenThreadToken");
    SID_TEXT convert = (SID_TEXT)WhSystemRoutine("RtlConvertSidToUnicodeString");
    FREE_TEXT freeText = (FREE_TEXT)WhSystemRoutine("RtlFreeUnicodeString");
    UNICODE_STRING sid = { 0, 0, NULL };
    PVOID user = NULL;
    HANDLE object, token;
    NTSTATUS status;
    const ACCESS_MASK tokenQuery = 0x0008; /* TOKEN_QUERY */
    const ACCESS_MASK threadQuery = 0x0040; /* THREAD_QUERY_INFORMATION */
    const ACCESS_MASK processQuery = 0x0400; /* PROCESS_QUERY_INFORMATION */

    if (!open || !openProcess || !openThread) return STATUS_PROCEDURE_NOT_FOUND;
    status = open(root->Thread, 0, NULL, threadQuery, NULL, KernelMode, &object);
    if (!NT_SUCCESS(status)) return status;
    status = openThread(object, tokenQuery, TRUE, &token);
    ZwClose(object);
    if (status == STATUS_NO_TOKEN) {
        if (root->Process == PsInitialSystemProcess)
            return regUserRootText(TRUE, NULL, root->Buffer, root->Chars);
        status = open(root->Process, 0, NULL, processQuery, NULL, KernelMode, &object);
        if (!NT_SUCCESS(status)) return status;
        status = openProcess(object, tokenQuery, &token);
        ZwClose(object);
    }
    if (!NT_SUCCESS(status)) return status;
    status = ntRegQueryTokenUser(token, &user);
    ZwClose(token);
    if (NT_SUCCESS(status)) {
        if (!user || !((WH_TOKEN_USER *)user)->Sid) status = STATUS_INVALID_SID;
        else if (!convert || !freeText) status = STATUS_PROCEDURE_NOT_FOUND;
        else status = convert(&sid, ((WH_TOKEN_USER *)user)->Sid, TRUE);
    }
    if (NT_SUCCESS(status))
        status = sid.Buffer && sid.Length ? regUserRootText(FALSE, sid.Buffer, root->Buffer, root->Chars) :
            STATUS_INVALID_SID;
    if (sid.Buffer) freeText(&sid);
    if (user) ExFreePool(user);
    return status;
}

static NTSTATUS ntRegUserRoot(PSTR buffer, ULONG chars)
{
    WH_REG_USER_ROOT root;
    NTSTATUS status;
    root.Thread = KeGetCurrentThread();
    root.Process = IoGetCurrentProcess();
    root.Buffer = buffer;
    root.Chars = chars;
    status = ObReferenceObjectByPointer(root.Thread, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) return status;
    status = ObReferenceObjectByPointer(root.Process, 0, NULL, KernelMode);
    if (NT_SUCCESS(status)) {
        status = WhRunInSystem(ntRegUserRootInSystem, &root);
        ObDereferenceObject(root.Process);
    }
    ObDereferenceObject(root.Thread);
    return status;
}

#define regUserRoot ntRegUserRoot
#include "../kernel/wdmregrtl.h"

static POBJECT_TYPE ntRegKeyType(void)
{
    POBJECT_TYPE *type = (POBJECT_TYPE *)WhSystemRoutine("CmKeyObjectType");
    return type ? *type : NULL;
}

static NTSTATUS ntRegReference(HANDLE key, PVOID *object)
{
    return ObReferenceObjectByHandle(key, 0, ntRegKeyType(), KernelMode, object, NULL);
}

static VOID ntRegLogIdentityMismatch(void)
{
    static volatile LONG logged;
    if (!WK_XCHG(&logged, 1)) WhLog("host: registry walk refused deletion after the key handle changed\n");
}

static POOL_TYPE regPassivePool(void)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL ? PagedPool : NonPagedPool;
}

static PVOID regAllocPool(POOL_TYPE pool, SIZE_T bytes) { return WhAlloc(pool, bytes); }

static NTSTATUS ntRegQueryObjectName(PVOID object, PUNICODE_STRING name, ULONG bytes, PULONG needed)
{
    typedef NTSTATUS (NTAPI *QUERY_NAME)(PVOID, PVOID, ULONG, PULONG);
    QUERY_NAME query = (QUERY_NAME)regSystemName("ObQueryNameString");
    return query ? query(object, name, bytes, needed) : STATUS_PROCEDURE_NOT_FOUND;
}

static NTSTATUS ntRegOpenObject(PVOID object, PHANDLE key)
{
    OPEN_BY_POINTER open = (OPEN_BY_POINTER)WhSystemRoutine("ObOpenObjectByPointer");
    return open ? open(object, 0, NULL, KEY_SET_VALUE, ntRegKeyType(), KernelMode, key) : STATUS_PROCEDURE_NOT_FOUND;
}

#include "hregaccess.h"
typedef struct {
    HANDLE Key;
    PVOID Object;
    PUNICODE_STRING Path;
    BOOLEAN CaptureName;
} NT_REG_BORROWED_ROOT;

static NTSTATUS ntRegCaptureBorrowedRoot(PVOID context)
{
    NT_REG_BORROWED_ROOT *root = context;
    NTSTATUS status = ntRegReference(root->Key, &root->Object);
    if (NT_SUCCESS(status) && root->CaptureName)
        status = ntRegCaptureKeyName(root->Object, &root->Path);
    return status;
}

static NTSTATUS ntRegOpenChild(POBJECT_ATTRIBUTES attributes, BOOLEAN remote, PHANDLE child)
{
    NT_REG_BORROWED_ROOT root = { NULL, NULL, NULL, FALSE };
    HANDLE parent;
    NTSTATUS status;
    if (!remote) return regZwOpenKey(child, KEY_READ, attributes);
    root.Key = attributes->RootDirectory;
    root.CaptureName = WhNtVersion == 0x0310;
    status = WhCallOnSystemCaller(ntRegCaptureBorrowedRoot, &root);
    if (NT_SUCCESS(status) && root.CaptureName) {
        UNICODE_STRING full;
        ULONG bytes = root.Path->Length + attributes->ObjectName->Length + 2 * sizeof(WCHAR);
        full.Buffer = regAlloc(bytes);
        if (!full.Buffer) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            status = WkRegNameJoin(root.Path, attributes->ObjectName, full.Buffer, bytes, &full);
            if (NT_SUCCESS(status)) {
                attributes->RootDirectory = NULL;
                attributes->ObjectName = &full;
                status = regZwOpenKey(child, KEY_READ, attributes);
            }
            regFree(full.Buffer);
        }
    } else if (NT_SUCCESS(status)) {
        OPEN_BY_POINTER open = (OPEN_BY_POINTER)WhSystemRoutine("ObOpenObjectByPointer");
        status = open ? open(root.Object, 0, NULL, KEY_READ, ntRegKeyType(), KernelMode, &parent) :
            STATUS_PROCEDURE_NOT_FOUND;
        if (NT_SUCCESS(status)) {
            attributes->RootDirectory = parent;
            status = regZwOpenKey(child, KEY_READ, attributes);
            ZwClose(parent);
        }
    }
    if (root.Object) regRelease(root.Object);
    regFree(root.Path);
    return status;
}

#define NTQ_ON_CALLER WhCallOnSystemCaller
#define NTQ_OPEN_CHILD ntRegOpenChild
#include "hregnt.h"

typedef struct {
    HANDLE Handle;
    WH_CONVERT_EXCEPTION *Exception;
} CONVERTED_WALK_KEY;

typedef struct {
    CONVERTED_WALK_KEY Base, Subkey;
    WH_CONVERT_EXCEPTION Exception;
} CONVERTED_WALK;

static NTSTATUS convertedGetEnvironment(PVOID state, const WCHAR *text, ULONG bytes, PVOID *environment);
static NTSTATUS convertedRegistryQueryValues(HANDLE key, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment);

static NTSTATUS convertedOpenBase(ULONG relative, PCWSTR path, BOOLEAN create, PHANDLE result)
{
    if (relative != RTL_REGISTRY_HANDLE || create) return STATUS_INVALID_PARAMETER;
    *result = (HANDLE)path;
    return STATUS_SUCCESS;
}

static NTSTATUS convertedQueryValue(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS info,
    PVOID buffer, ULONG length, PULONG result)
{
    CONVERTED_WALK_KEY *entry = (CONVERTED_WALK_KEY *)key;
    if (entry->Exception->Raised) return STATUS_UNSUCCESSFUL;
    return convertedKeyCall(WhKeyQueryValue, entry->Handle, 0, name, info, buffer, length, result, entry->Exception);
}

static NTSTATUS convertedEnumerateValue(HANDLE key, ULONG index, KEY_VALUE_INFORMATION_CLASS info,
    PVOID buffer, ULONG length, PULONG result)
{
    CONVERTED_WALK_KEY *entry = (CONVERTED_WALK_KEY *)key;
    if (entry->Exception->Raised) return STATUS_UNSUCCESSFUL;
    return convertedKeyCall(WhKeyEnumerateValue, entry->Handle, index, NULL, info, buffer, length, result, entry->Exception);
}

static NTSTATUS convertedDeleteValue(HANDLE key, PUNICODE_STRING name)
{
    CONVERTED_WALK_KEY *entry = (CONVERTED_WALK_KEY *)key;
    if (entry->Exception->Raised) return STATUS_UNSUCCESSFUL;
    return convertedKeyCall(WhKeyDeleteValue, entry->Handle, 0, name, 0, NULL, 0, NULL, entry->Exception);
}

static void convertedCloseWalkKey(CONVERTED_WALK_KEY *entry)
{
    convertedKeyCall(WhKeyClose, entry->Handle, 0, NULL, 0, NULL, 0, NULL, entry->Exception);
    entry->Handle = NULL;
}

static void convertedQueryClose(HANDLE key)
{
    CONVERTED_WALK_KEY *entry = (CONVERTED_WALK_KEY *)key;
    BOOLEAN alreadyRaised = entry->Exception->Raised;

    convertedCloseWalkKey(entry);
    /* A close on TOPKEY can precede a NOVALUE callback without another
     * registry operation to stop the walk. All its buffers are free here. */
    if (!alreadyRaised) convertedRaise(STATUS_SUCCESS, entry->Exception);
}

static NTSTATUS convertedOpenSubkey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    CONVERTED_WALK *walk = CONTAINING_RECORD(attributes->RootDirectory, CONVERTED_WALK, Base);
    OBJECT_ATTRIBUTES native = *attributes;
    NTSTATUS status;

    if (walk->Exception.Raised) return STATUS_UNSUCCESSFUL;
    native.RootDirectory = walk->Base.Handle;
    status = convertedKeyCall(WhKeyOpen, &walk->Subkey.Handle, 0, NULL, access, &native, 0, NULL, &walk->Exception);
    if (NT_SUCCESS(status)) *key = &walk->Subkey;
    return status;
}

/* A base is borrowed without a probe. Keep native handles in the System
 * table and carry an exception to the caller after the walk cleans up. */
#undef WK_HREGNT_H
#undef NTQ_ON_CALLER
#undef NTQ_OPEN_CHILD
#undef NTQ_REFERENCE
#undef NTQ_DELETE_VALUE
#undef NTQ_SUBKEY_ACCESS
#define NTQ_SUBKEY_ACCESS MAXIMUM_ALLOWED
#define NTQ_GET_ENVIRONMENT convertedGetEnvironment
#define NTQ_EXPANSION_CHARS 0x7fffUL
#define regOpenRelative convertedOpenBase
#define regZwQueryValueKey convertedQueryValue
#define regZwEnumerateValueKey convertedEnumerateValue
#define regZwOpenKey convertedOpenSubkey
#define regClose convertedQueryClose
#define NTQ_VALUE CONVERTED_QUERY_VALUE
#define ntqMoreStrings pcqMoreStrings
#define ntqUpper pcqUpper
#define ntqExpand pcqExpand
#define ntqFree pcqFree
#define ntqDeliver pcqDeliver
#define ntqRead pcqRead
#define ntqDefaultBytes pcqDefaultBytes
#define ntqQueryValue pcqQueryValue
#define ntqEnumerate pcqEnumerate
#define ntqCallbackStatus convertedNtqCallbackStatus
#define ntqCall convertedNtqCall
#define ntqInvoke convertedNtqInvoke
#define ntqReadValue convertedNtqReadValue
#define ntqDeleteBorrowed convertedNtqDeleteBorrowed
#define ntqDelete convertedNtqDelete
#define ntqEntry convertedNtqEntry
#define ntqDeleteEntry convertedNtqDeleteEntry
#define ntqDeletes convertedNtqDeletes
#define ntqClose convertedNtqClose
#define NTQ_CALLBACK convertedNTQ_CALLBACK
#define NTQ_READ convertedNTQ_READ
#define NTQ_BORROWED_DELETE convertedNTQ_BORROWED_DELETE
/* The converted walk owns its private System subkey handle. Callbacks
 * receive only value copies and cannot close or replace that handle. */
#define NTQ_REFERENCE(key, object) STATUS_SUCCESS
#define NTQ_DELETE_VALUE(key, name, borrowed, object) convertedDeleteValue(key, name)
#define ntqWalk convertedQueryWalk
#include "hregnt.h"
#undef ntqWalk
#undef NTQ_DELETE_VALUE
#undef NTQ_REFERENCE
#undef NTQ_BORROWED_DELETE
#undef NTQ_READ
#undef NTQ_CALLBACK
#undef ntqClose
#undef ntqDeletes
#undef ntqDeleteEntry
#undef ntqEntry
#undef ntqDelete
#undef ntqDeleteBorrowed
#undef ntqReadValue
#undef ntqInvoke
#undef ntqCall
#undef ntqCallbackStatus
#undef ntqEnumerate
#undef ntqQueryValue
#undef ntqDefaultBytes
#undef ntqRead
#undef ntqDeliver
#undef ntqFree
#undef ntqExpand
#undef ntqUpper
#undef ntqMoreStrings
#undef NTQ_VALUE
#undef regClose
#undef regZwOpenKey
#undef regZwEnumerateValueKey
#undef regZwQueryValueKey
#undef regOpenRelative
#undef NTQ_EXPANSION_CHARS
#undef NTQ_GET_ENVIRONMENT
#undef NTQ_SUBKEY_ACCESS
#undef NTQ_ON_CALLER
#undef NTQ_OPEN_CHILD

NTSTATUS WhRegistryQueryValues(HANDLE key, PRTL_QUERY_REGISTRY_TABLE table, PVOID context)
{
    return convertedRegistryQueryValues(key, table, context, NULL);
}

typedef struct {
    ULONG Relative;
    PCWSTR Path;
    PRTL_QUERY_REGISTRY_TABLE Table;
    PVOID Context, Environment;
    BOOLEAN RemoteRoot;
} NT_REG_WALK;

static NTSTATUS ntRegWalkInSystem(PVOID context)
{
    NT_REG_WALK *walk = context;
    return ntqWalk(walk->Relative, walk->Path, walk->Table,
        walk->Context, walk->Environment, walk->RemoteRoot);
}

static NTSTATUS ntRtlQueryRegistryValues(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    NT_REG_WALK walk;
    NTSTATUS status;
    PWSTR absolute = NULL;
    ULONG bytes;
    BOOLEAN borrowed = (relative & RTL_REGISTRY_HANDLE) != 0;
    if (!table) return STATUS_INVALID_PARAMETER;
    if (IoGetCurrentProcess() == PsInitialSystemProcess && KeGetCurrentIrql() == PASSIVE_LEVEL)
        return ntqWalk(relative, path, table, context, environment, FALSE);
    walk.Relative = relative;
    walk.Path = path;
    walk.Table = table;
    walk.Context = context;
    walk.Environment = environment;
    walk.RemoteRoot = borrowed;
    if (borrowed) {
        PRTL_QUERY_REGISTRY_TABLE entry;
        PVOID object;
        for (entry = table; ntqEntry(entry) && !(entry->Flags & RTL_QUERY_REGISTRY_SUBKEY); ++entry) ;
        if (!ntqEntry(entry)) return ntqWalk(relative, path, table, context, environment, FALSE);
        object = regObject((HANDLE)path);
        if (!object) return STATUS_INVALID_HANDLE;
        regRelease(object);
    } else if ((relative & ~RTL_REGISTRY_OPTIONAL) == RTL_REGISTRY_USER) {
        /* Resolve impersonation in the original thread before the walk. */
        status = ntRegPath(relative, path, 0, NonPagedPool, &absolute, &bytes);
        if (!NT_SUCCESS(status)) return status;
        walk.Relative = RTL_REGISTRY_ABSOLUTE;
        walk.Path = absolute;
    }
    status = WhRunInSystemWithCaller(ntRegWalkInSystem, &walk);
    regFree(absolute);
    return status;
}

typedef struct {
    PWSTR Path;
    BOOLEAN Create;
} NT_REG_KEY_CHECK;

static NTSTATUS ntRegCheckInSystem(PVOID context)
{
    NT_REG_KEY_CHECK *check = context;
    return regCheckOrCreate(RTL_REGISTRY_ABSOLUTE, check->Path, check->Create);
}

static NTSTATUS ntRegCheck(ULONG relative, PWSTR path, BOOLEAN create)
{
    NT_REG_KEY_CHECK check;
    ULONG bytes;
    NTSTATUS status;
    if (relative & RTL_REGISTRY_HANDLE) return regCheckOrCreate(relative, path, create);
    status = ntRegPath(relative, path, 0, NonPagedPool, &check.Path, &bytes);
    if (!NT_SUCCESS(status)) return status;
    check.Create = create;
    status = WhRunInSystemWithCaller(ntRegCheckInSystem, &check);
    regFree(check.Path);
    return status;
}

/* With no routine registered the system's own Rtl names serve, with every
 * table rule; hregnt.h's walk serves only while one is registered, so that
 * its Zw calls are seen (design record 0066), or when deletion is requested. */
typedef NTSTATUS (NTAPI *RTL_QUERY)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
typedef NTSTATUS (NTAPI *RTL_WRITE)(ULONG, PCWSTR, PCWSTR, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *RTL_DELETE)(ULONG, PCWSTR, PCWSTR);
typedef NTSTATUS (NTAPI *RTL_KEY)(ULONG, PWSTR);
static PVOID regSystemRtl(PCSTR name) { return regWatched() ? NULL : regSystemName(name); }
static NTSTATUS NTAPI hostRtlQueryRegistryValues(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    RTL_QUERY system = (RTL_QUERY)regSystemRtl("RtlQueryRegistryValues");
    return system && (!table || !ntqDeletes(table)) ? system(relative, path, table, context, environment)
                  : ntRtlQueryRegistryValues(relative, path, table, context, environment);
}
static NTSTATUS NTAPI hostRtlWriteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value,
    ULONG type, PVOID data, ULONG bytes)
{
    RTL_WRITE system = (RTL_WRITE)regSystemRtl("RtlWriteRegistryValue");
    return system && WhNtVersion >= 0x0500 ? system(relative, path, value, type, data, bytes)
        : ntRegChange(relative, path, value, TRUE, type, data, bytes);
}
static NTSTATUS NTAPI hostRtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value)
{
    RTL_DELETE system = (RTL_DELETE)regSystemRtl("RtlDeleteRegistryValue");
    return system && WhNtVersion >= 0x0500 ? system(relative, path, value)
        : ntRegChange(relative, path, value, FALSE, 0, NULL, 0);
}
static NTSTATUS NTAPI hostRtlCheckRegistryKey(ULONG relative, PWSTR path)
{
    RTL_KEY system = (RTL_KEY)regSystemRtl("RtlCheckRegistryKey");
    return system ? system(relative, path) : ntRegCheck(relative, path, FALSE);
}
static NTSTATUS NTAPI hostRtlCreateRegistryKey(ULONG relative, PWSTR path)
{
    RTL_KEY system = (RTL_KEY)regSystemRtl("RtlCreateRegistryKey");
    return system ? system(relative, path) : ntRegCheck(relative, path, TRUE);
}

const WH_EXPORT WhRegistryOverride[] = {
    { "CmRegisterCallback", (PVOID)regRegister },
    { "CmUnRegisterCallback", (PVOID)regUnregister },
    { "ZwClose", (PVOID)regZwClose },
    { "ZwDeleteKey", (PVOID)regZwDeleteKey },
    { "ZwSetValueKey", (PVOID)regZwSetValueKey },
    { "ZwDeleteValueKey", (PVOID)regZwDeleteValueKey },
    { "ZwEnumerateKey", (PVOID)regZwEnumerateKey },
    { "ZwEnumerateValueKey", (PVOID)regZwEnumerateValueKey },
    { "ZwQueryKey", (PVOID)regZwQueryKey },
    { "ZwQueryValueKey", (PVOID)regZwQueryValueKey },
    { "ZwOpenKey", (PVOID)regZwOpenKey },
    { "ZwCreateKey", (PVOID)regZwCreateKey },
    { "RtlWriteRegistryValue", (PVOID)hostRtlWriteRegistryValue },
    { "RtlDeleteRegistryValue", (PVOID)hostRtlDeleteRegistryValue },
    { "RtlCheckRegistryKey", (PVOID)hostRtlCheckRegistryKey },
    { "RtlCreateRegistryKey", (PVOID)hostRtlCreateRegistryKey },
    { "RtlQueryRegistryValues", (PVOID)hostRtlQueryRegistryValues },
    { NULL, NULL }
};

static PUCHAR convertedReadTeb(void)
{
    PUCHAR teb;

    __asm {
        mov eax, fs:[18h]
        mov teb, eax
    }
    return teb;
}

static BOOLEAN convertedUserRange(const VOID *pointer, ULONG bytes)
{
    ULONG_PTR address = (ULONG_PTR)pointer;

    /* NT 3.50/3.51 ProbeForWrite (RVAs 49bce and 4b62a) use this ceiling.
     * These kernels do not export ProbeForRead. Read only user addresses. */
    return address >= 0x10000 && address <= 0x7fff0000UL - bytes;
}
#endif

#define CONVERTED_ENVIRONMENT_CHARS 0x8000UL
#ifndef NTQ_CAPTURE_TRY
#define NTQ_CAPTURE_TRY __try
#define NTQ_CAPTURE_EXCEPT __except (EXCEPTION_EXECUTE_HANDLER)
#endif

static NTSTATUS convertedSnapshotEnvironment(PWSTR *copy)
{
    PUCHAR teb = convertedReadTeb(), peb, parameters;
    const volatile WCHAR *environment;
    WCHAR ch, previous = 0;
    ULONG i;

    /* The native lookup (NT 3.50 RVA b5550, 3.51 RVA b2f56) gets these
     * pointers on the calling thread. It calls the PEB's user-mode lock
     * routines, which this kernel walk cannot safely call. */
    if (!convertedUserRange(teb, 0x30 + sizeof(PVOID))) return STATUS_ACCESS_VIOLATION;
    peb = *(PUCHAR volatile *)(teb + 0x30);
    if (!convertedUserRange(peb, 0x10 + sizeof(PVOID))) return STATUS_ACCESS_VIOLATION;
    parameters = *(PUCHAR volatile *)(peb + 0x10);
    if (!convertedUserRange(parameters, 0x48 + sizeof(PVOID))) return STATUS_ACCESS_VIOLATION;
    environment = *(PWSTR volatile *)(parameters + 0x48);
    if (!environment) return STATUS_SUCCESS;

    *copy = regAlloc(CONVERTED_ENVIRONMENT_CHARS * sizeof(WCHAR));
    if (!*copy) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < CONVERTED_ENVIRONMENT_CHARS; ++i) {
        if (!convertedUserRange((const VOID *)(environment + i), sizeof(WCHAR))) return STATUS_ACCESS_VIOLATION;
        ch = environment[i];
        (*copy)[i] = ch;
        if (!ch && !previous) return STATUS_SUCCESS;
        previous = ch;
    }
    return STATUS_BUFFER_TOO_SMALL;
}

static NTSTATUS convertedCaptureEnvironment(PWSTR *copy, WH_CONVERT_EXCEPTION *exception)
{
    NTSTATUS status;

    NTQ_CAPTURE_TRY {
        status = convertedSnapshotEnvironment(copy);
    } NTQ_CAPTURE_EXCEPT {
        status = (NTSTATUS)GetExceptionCode();
        convertedSaveException(exception, status);
        return status;
    }
    if (status == STATUS_ACCESS_VIOLATION) convertedSaveException(exception, status);
    return status;
}

typedef struct {
    PCWSTR Environment;
    PWSTR Snapshot;
    WH_CONVERT_EXCEPTION *Exception;
    BOOLEAN Captured;
} CONVERTED_ENVIRONMENT;

static NTSTATUS convertedGetEnvironment(PVOID state, const WCHAR *text, ULONG bytes, PVOID *environment)
{
    CONVERTED_ENVIRONMENT *source = state;
    ULONG i, end, chars = bytes / sizeof(WCHAR);
    NTSTATUS status;

    *environment = NULL;
    if (source->Environment || source->Captured) {
        *environment = (PVOID)(source->Environment ? source->Environment : source->Snapshot);
        return STATUS_SUCCESS;
    }
    /* RtlExpandEnvironmentStrings_U looks up only a nonempty %NAME%. */
    for (i = 0; i < chars && text[i]; ++i) {
        if (text[i] != '%') continue;
        for (end = i + 1; end < chars && text[end] && text[end] != '%'; ++end) {}
        if (end >= chars || !text[end]) break;
        if (end == i + 1) continue;
        status = convertedCaptureEnvironment(&source->Snapshot, source->Exception);
        if (!NT_SUCCESS(status)) return status;
        source->Captured = TRUE;
        *environment = source->Snapshot;
        break;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS convertedRegistryQueryValues(HANDLE key, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment)
{
    CONVERTED_WALK walk;
    CONVERTED_ENVIRONMENT source;
    NTSTATUS status;

    if (convertedIsSystem())
        return RtlQueryRegistryValues(RTL_REGISTRY_HANDLE, (PWSTR)key, table, context, environment);
    source.Environment = environment;
    source.Snapshot = NULL;
    source.Exception = &walk.Exception;
    source.Captured = FALSE;
    walk.Base.Handle = key;
    walk.Subkey.Handle = NULL;
    walk.Base.Exception = walk.Subkey.Exception = &walk.Exception;
    walk.Exception.Raised = FALSE;
    __try {
        status = convertedQueryWalk(RTL_REGISTRY_HANDLE, (PCWSTR)&walk.Base, table, context, &source, FALSE);
    } __finally {
        regFree(source.Snapshot);
        if (walk.Subkey.Handle) convertedCloseWalkKey(&walk.Subkey);
    }
    return convertedRaise(status, &walk.Exception);
}
