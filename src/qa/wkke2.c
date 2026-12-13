/* NT registry and native binding guest probe (design record 0098).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkke2_imports.h"
#include "../host/hsacl.h"
#include "../kernel/wdxpqlock.h"
#include "../kernel/wdxpversion.h"
#include "../kernel/wdmregabi.h"

#define CALL(name, type) ((type)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define UNICODE CALL(RtlInitUnicodeString, VOID (NTAPI *)(PUNICODE_STRING, PCWSTR))
#define WRITE CALL(RtlWriteRegistryValue, NTSTATUS (NTAPI *)(ULONG, PCWSTR, PCWSTR, ULONG, PVOID, ULONG))
#define DELETE_VALUE CALL(RtlDeleteRegistryValue, NTSTATUS (NTAPI *)(ULONG, PCWSTR, PCWSTR))
#define QUERY CALL(RtlQueryRegistryValues, NTSTATUS (NTAPI *)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID))

static VOID check(PCSTR name, int passed)
{
    PRINT("WKKE2: %s %s\n", passed ? "PASS" : "FAIL", name);
}

static NTSTATUS NTAPI registryCallback(PWSTR name, ULONG type, PVOID data, ULONG bytes,
                                      PVOID context, PVOID entry)
{
    (void)name; (void)type; (void)data; (void)bytes;
    ++*(ULONG *)context;
    return *(NTSTATUS *)entry;
}

static NTSTATUS valueStatus(HANDLE key)
{
    UCHAR buffer[32];
    UNICODE_STRING name;
    ULONG bytes;
    UNICODE(&name, L"AuditValue");
    return CALL(ZwQueryValueKey, NTSTATUS (NTAPI *)(HANDLE, PUNICODE_STRING,
        KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG))(key, &name,
            KeyValuePartialInformation, buffer, sizeof(buffer), &bytes);
}

typedef struct { ULONG Pass, Fail; } PROBE_COUNTS;

#define WKKE2_IOCTL CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define PROBE_CLOSE CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))
#define PROBE_DELETE_KEY CALL(ZwDeleteKey, NTSTATUS (NTAPI *)(HANDLE))

static void registryCheck(PROBE_COUNTS *counts, PCSTR name, int passed)
{
    if (!counts) { check(name, passed); return; }
    if (passed) ++counts->Pass;
    else ++counts->Fail;
    PRINT("WKKE2: %s caller_%s\n", passed ? "PASS" : "FAIL", name);
}

static NTSTATUS createProbeKey(HANDLE parent, PCWSTR path, PHANDLE key, PULONG disposition)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    UNICODE(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, parent, NULL);
    return CALL(ZwCreateKey, NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
        ULONG, PUNICODE_STRING, ULONG, PULONG))(key,
        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | DELETE,
        &attributes, 0, NULL, REG_OPTION_VOLATILE, disposition);
}

static void testRegistrySubkey(HANDLE parent, PCWSTR path, PROBE_COUNTS *counts)
{
    HANDLE key;
    ULONG disposition, value = 123, visits = 0;
    NTSTATUS written, queried, status = STATUS_SUCCESS;
    RTL_QUERY_REGISTRY_TABLE table[3];

    written = createProbeKey(parent, L"Child", &key, &disposition);
    if (!NT_SUCCESS(written) || disposition != REG_CREATED_NEW_KEY) {
        if (NT_SUCCESS(written)) PROBE_CLOSE(key);
        registryCheck(counts, "registry_subkey_fixture", FALSE);
        return;
    }
    written = WRITE(RTL_REGISTRY_HANDLE, (PCWSTR)key, L"AuditValue", REG_DWORD, &value, sizeof(value));
    RtlZeroMemory(table, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY;
    table[0].Name = L"Child";
    table[1].Flags = RTL_QUERY_REGISTRY_DELETE | RTL_QUERY_REGISTRY_REQUIRED;
    table[1].QueryRoutine = registryCallback;
    table[1].EntryContext = &status;
    queried = QUERY(RTL_REGISTRY_CONTROL, path, table, &visits, NULL);
    registryCheck(counts, "registry_subkey_delete", NT_SUCCESS(written) && NT_SUCCESS(queried) &&
        visits == 1 && valueStatus(key) == STATUS_OBJECT_NAME_NOT_FOUND);
    status = PROBE_DELETE_KEY(key);
    PROBE_CLOSE(key);
    registryCheck(counts, "registry_subkey_cleanup", NT_SUCCESS(status));
}

static void testCallerRegistry(PROBE_COUNTS *counts, PCWSTR path);

static VOID testRegistry(PROBE_COUNTS *counts)
{
    PCWSTR path = counts ? L"WkKeAuditProbeCaller" : L"WkKeAuditProbe";
    PCWSTR fullPath = counts ?
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkKeAuditProbeCaller" :
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WkKeAuditProbe";
    HANDLE key;
    ULONG disposition, value = 123, visits = 0;
    NTSTATUS status, named, borrowed, queried, small = STATUS_BUFFER_TOO_SMALL, ok = STATUS_SUCCESS;
    RTL_QUERY_REGISTRY_TABLE table[3];
    status = createProbeKey(NULL, fullPath, &key, &disposition);
    if (!NT_SUCCESS(status) || disposition != REG_CREATED_NEW_KEY) {
        if (NT_SUCCESS(status)) CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(key);
        PRINT("WKKE2: INFO create=%08x disposition=%u\n", status, NT_SUCCESS(status) ? disposition : 0);
        registryCheck(counts, "registry_fixture", FALSE);
        return;
    }
    status = WRITE(RTL_REGISTRY_CONTROL, path, L"AuditValue", REG_DWORD, &value, sizeof(value));
    registryCheck(counts, "RtlWriteRegistryValue", NT_SUCCESS(status) && NT_SUCCESS(valueStatus(key)));
    named = DELETE_VALUE(RTL_REGISTRY_CONTROL, path, L"AuditValue");
    registryCheck(counts, "RtlDeleteRegistryValue_named", NT_SUCCESS(named) && valueStatus(key) == STATUS_OBJECT_NAME_NOT_FOUND);
    status = WRITE(RTL_REGISTRY_HANDLE, (PCWSTR)key, L"AuditValue", REG_DWORD, &value, sizeof(value));
    borrowed = DELETE_VALUE(RTL_REGISTRY_HANDLE, (PCWSTR)key, L"AuditValue");
    registryCheck(counts, "RtlDeleteRegistryValue_borrowed", NT_SUCCESS(status) && NT_SUCCESS(borrowed) &&
        valueStatus(key) == STATUS_OBJECT_NAME_NOT_FOUND);
    status = WRITE(RTL_REGISTRY_HANDLE, (PCWSTR)key, L"AuditValue", REG_DWORD, &value, sizeof(value));
    RtlZeroMemory(table, sizeof(table));
    table[0].QueryRoutine = registryCallback;
    table[0].Flags = RTL_QUERY_REGISTRY_DELETE | RTL_QUERY_REGISTRY_REQUIRED | RTL_QUERY_REGISTRY_NOEXPAND;
    table[0].Name = L"AuditValue";
    table[0].EntryContext = &small;
    table[1].QueryRoutine = registryCallback;
    table[1].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    table[1].EntryContext = &ok;
    queried = QUERY(RTL_REGISTRY_CONTROL, path, table, &visits, NULL);
    registryCheck(counts, "RtlQueryRegistryValues", NT_SUCCESS(status) && NT_SUCCESS(queried) && visits == 2 &&
        valueStatus(key) == STATUS_OBJECT_NAME_NOT_FOUND);
    if (counts) {
        testRegistrySubkey(key, path, counts);
        testCallerRegistry(counts, path);
    }
    status = PROBE_DELETE_KEY(key);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(key);
    registryCheck(counts, "registry_cleanup", NT_SUCCESS(status));
}

static VOID testStrings(VOID)
{
    GUID zero;
    UNICODE_STRING guidText, wide;
    ANSI_STRING ansi, narrow;
    CHAR input[] = { (CHAR)0x82, (CHAR)0xa0, 0 };
    WCHAR unicodeBuffer[8];
    CHAR ansiBuffer[8];
    NTSTATUS status;
    RtlZeroMemory(&zero, sizeof(zero));
    status = CALL(RtlStringFromGUID, NTSTATUS (NTAPI *)(const GUID *, PUNICODE_STRING))(&zero, &guidText);
    check("RtlStringFromGUID", NT_SUCCESS(status) && guidText.Buffer &&
        guidText.Length == 76 && guidText.MaximumLength == 78 &&
        guidText.Buffer[0] == '{' && guidText.Buffer[37] == '}' && !guidText.Buffer[38]);
    if (NT_SUCCESS(status))
        CALL(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&guidText);

    ansi.Length = 2;
    ansi.MaximumLength = sizeof(input);
    ansi.Buffer = input;
    wide.Length = 0;
    wide.MaximumLength = sizeof(unicodeBuffer);
    wide.Buffer = unicodeBuffer;
    status = CALL(RtlAnsiStringToUnicodeString, NTSTATUS (NTAPI *)(PUNICODE_STRING, PANSI_STRING, BOOLEAN))
        (&wide, &ansi, FALSE);
    check("RtlxAnsiStringToUnicodeSize", NT_SUCCESS(status) &&
        CALL(RtlxAnsiStringToUnicodeSize, ULONG (NTAPI *)(PANSI_STRING))(&ansi) == wide.Length + sizeof(WCHAR));
    if (!NT_SUCCESS(status)) return;
    narrow.Length = 0;
    narrow.MaximumLength = sizeof(ansiBuffer);
    narrow.Buffer = ansiBuffer;
    status = CALL(RtlUnicodeStringToAnsiString, NTSTATUS (NTAPI *)(PANSI_STRING, PUNICODE_STRING, BOOLEAN))
        (&narrow, &wide, FALSE);
    check("RtlxUnicodeStringToAnsiSize", NT_SUCCESS(status) &&
        CALL(RtlxUnicodeStringToAnsiSize, ULONG (NTAPI *)(PUNICODE_STRING))(&wide) == narrow.Length + 1u);
    PRINT("WKKE2: INFO NLS bytes_in=%u wide_bytes=%u ansi_bytes=%u\n", ansi.Length, wide.Length, narrow.Length);
}

static VOID testSacl(VOID)
{
    typedef NTSTATUS (NTAPI *GET_SACL)(PSECURITY_DESCRIPTOR, PBOOLEAN, PACL *, PBOOLEAN);
    GET_SACL get = CALL(RtlGetSaclSecurityDescriptor, GET_SACL);
    WH_SD_ABSOLUTE absolute;
    struct {
        WH_SD_RELATIVE Descriptor;
        ACL Acl;
    } relative;
    ACL acl = { ACL_REVISION, 0, sizeof(ACL), 0, 0 };
    BOOLEAN present = FALSE, defaulted = FALSE;
    PACL sacl = NULL;
    NTSTATUS status;

    RtlZeroMemory(&absolute, sizeof(absolute));
    absolute.Header.Revision = SECURITY_DESCRIPTOR_REVISION;
    absolute.Header.Control = WH_SD_SACL_PRESENT | WH_SD_SACL_DEFAULTED;
    absolute.Sacl = &acl;
    status = get(&absolute, &present, &sacl, &defaulted);
    check("RtlGetSaclSecurityDescriptor_absolute", status == STATUS_SUCCESS &&
        present && sacl == &acl && defaulted);

    RtlZeroMemory(&relative.Descriptor, sizeof(relative.Descriptor));
    relative.Descriptor.Header.Revision = SECURITY_DESCRIPTOR_REVISION;
    relative.Descriptor.Header.Control = WH_SD_SELF_RELATIVE | WH_SD_SACL_PRESENT;
    relative.Descriptor.Sacl = (ULONG)((PUCHAR)&relative.Acl - (PUCHAR)&relative.Descriptor);
    relative.Acl = acl;
    present = FALSE;
    defaulted = TRUE;
    status = get(&relative.Descriptor, &present, &sacl, &defaulted);
    check("RtlGetSaclSecurityDescriptor_relative", status == STATUS_SUCCESS &&
        present && sacl == &relative.Acl && !defaulted);

    relative.Descriptor.Sacl = 0;
    present = FALSE;
    status = get(&relative.Descriptor, &present, &sacl, &defaulted);
    check("RtlGetSaclSecurityDescriptor_null", status == STATUS_SUCCESS && present && !sacl);

    absolute.Header.Control = WH_SD_SACL_DEFAULTED;
    present = TRUE;
    status = get(&absolute, &present, &sacl, &defaulted);
    check("RtlGetSaclSecurityDescriptor_absent", status == STATUS_SUCCESS && !present);

    absolute.Header.Revision = SECURITY_DESCRIPTOR_REVISION + 1;
    status = get(&absolute, &present, &sacl, &defaulted);
    check("RtlGetSaclSecurityDescriptor_revision", status == STATUS_UNKNOWN_REVISION);
}

static PVOID lookup(PCWSTR name)
{
    UNICODE_STRING text;
    UNICODE(&text, name);
    return CALL(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&text);
}

#define CURRENT_PROCESS CALL(IoGetCurrentProcess, PVOID (NTAPI *)(VOID))
#define PROBE_WAIT CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
#define PROBE_RELEASE CALL(KeReleaseMutex, LONG (NTAPI *)(PKMUTEX, BOOLEAN))

typedef NTSTATUS (NTAPI *PROBE_THREAD)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE,
                                       PCLIENT_ID, PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (NTAPI *PROBE_REFERENCE)(HANDLE, ACCESS_MASK, POBJECT_TYPE,
                                        KPROCESSOR_MODE, PVOID *, POBJECT_HANDLE_INFORMATION);

typedef struct {
    KEVENT Done;
    BOOLEAN System, AtApc;
    NTSTATUS Write, Delete;
} SYSTEM_APC_PROBE;

static VOID NTAPI systemApcUserWorker(PVOID context)
{
    SYSTEM_APC_PROBE *probe = context;
    static const WCHAR name[] = L"WkKeAuditSystemApcValue";
    FAST_MUTEX fast;
    ULONG value = 123;

    probe->System = CURRENT_PROCESS() == *(PVOID *)_imp__PsInitialSystemProcess;
    fast.Count = 1;
    fast.Owner = NULL;
    fast.Contention = 0;
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&fast.Event, SynchronizationEvent, FALSE);
    CALL(ExAcquireFastMutex, VOID (FASTCALL *)(PFAST_MUTEX))(&fast);
    probe->AtApc = CALL(KeGetCurrentIrql, KIRQL (NTAPI *)(VOID))() == APC_LEVEL;
    probe->Write = WRITE(RTL_REGISTRY_USER, L"", name, REG_DWORD, &value, sizeof(value));
    probe->Delete = DELETE_VALUE(RTL_REGISTRY_USER, L"", name);
    CALL(ExReleaseFastMutex, VOID (FASTCALL *)(PFAST_MUTEX))(&fast);
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&probe->Done, IO_NO_INCREMENT, FALSE);
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID testSystemApcUser(PROBE_COUNTS *counts)
{
    SYSTEM_APC_PROBE probe;
    HANDLE handle;
    PVOID thread;
    NTSTATUS status;
    BOOLEAN passed;

    probe.System = probe.AtApc = FALSE;
    probe.Write = probe.Delete = STATUS_UNSUCCESSFUL;
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&probe.Done, NotificationEvent, FALSE);
    status = CALL(PsCreateSystemThread, PROBE_THREAD)(&handle, SYNCHRONIZE,
        NULL, NULL, NULL, systemApcUserWorker, &probe);
    if (NT_SUCCESS(status)) {
        status = CALL(ObReferenceObjectByHandle, PROBE_REFERENCE)(handle, SYNCHRONIZE,
            NULL, KernelMode, &thread, NULL);
        PROBE_CLOSE(handle);
        if (NT_SUCCESS(status)) {
            status = PROBE_WAIT(thread, Executive, KernelMode, FALSE, NULL);
            CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(thread);
        } else {
            PROBE_WAIT(&probe.Done, Executive, KernelMode, FALSE, NULL);
        }
    }
    passed = status == STATUS_SUCCESS && probe.System && probe.AtApc &&
        NT_SUCCESS(probe.Write) && NT_SUCCESS(probe.Delete);
    if (!passed)
        PRINT("WKKE2: INFO caller_system_apc_user join=%08x system=%u apc=%u write=%08x delete=%08x\n",
            status, (ULONG)probe.System, (ULONG)probe.AtApc, probe.Write, probe.Delete);
    registryCheck(counts, "system_apc_user", passed);
}

static VOID testCallerNotificationEvent(PROBE_COUNTS *counts)
{
    UNICODE_STRING name;
    HANDLE handle = NULL;
    PKEVENT event;
    PVOID object;
    LONG state;
    BOOLEAN same = FALSE;

    UNICODE(&name, L"\\BaseNamedObjects\\WkKe2CallerEvent");
    event = CALL(IoCreateNotificationEvent, PKEVENT (NTAPI *)(PUNICODE_STRING, PHANDLE))(&name, &handle);
    state = event ? CALL(KeReadStateEvent, LONG (NTAPI *)(PRKEVENT))(event) : 0;
    PRINT("WKKE2: INFO caller_notification_event event=%p handle=%p state=%d\n", event, handle, state);
    if (handle) {
        if (NT_SUCCESS(CALL(ObReferenceObjectByHandle, PROBE_REFERENCE)
            (handle, 0, NULL, KernelMode, &object, NULL))) {
            same = object == event;
            CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(object);
        }
        PROBE_CLOSE(handle);
    }
    registryCheck(counts, "notification_event", CURRENT_PROCESS() != *(PVOID *)_imp__PsInitialSystemProcess &&
        event && state && same);
}

typedef struct {
    KMUTEX Mutex;
    PVOID Process;
    ULONG Visits;
    BOOLEAN Succeeded;
} CALLER_FILTER;

static NTSTATUS NTAPI probeRegistryFilter(PVOID context, PVOID kind, PVOID information)
{
    static const WCHAR expected[] = L"FilterAuditValue";
    CALLER_FILTER *filter = context;
    WK_REG_SET *set = information;
    LARGE_INTEGER timeout;
    NTSTATUS status;
    ULONG i;
    if ((ULONG_PTR)kind != 1 || !set->ValueName ||
        set->ValueName->Length != sizeof(expected) - sizeof(WCHAR)) return STATUS_SUCCESS;
    for (i = 0; i < sizeof(expected) / sizeof(WCHAR) - 1; ++i)
        if (set->ValueName->Buffer[i] != expected[i]) return STATUS_SUCCESS;
    ++filter->Visits;
    timeout.QuadPart = -50000000;
    status = PROBE_WAIT(&filter->Mutex, Executive, KernelMode, FALSE, &timeout);
    filter->Succeeded = status == STATUS_SUCCESS && CURRENT_PROCESS() == filter->Process;
    if (status == STATUS_SUCCESS || status == STATUS_ABANDONED_WAIT_0)
        PROBE_RELEASE(&filter->Mutex, FALSE);
    return STATUS_SUCCESS;
}

static NTSTATUS callerWriteDelete(ULONG root, PCWSTR path, PCWSTR name)
{
    ULONG value = 123;
    NTSTATUS status = WRITE(root, path, name, REG_DWORD, &value, sizeof(value));
    return NT_SUCCESS(status) ? DELETE_VALUE(root, path, name) : status;
}

static void testCallerRegistry(PROBE_COUNTS *counts, PCWSTR path)
{
    typedef NTSTATUS (NTAPI *REGISTER)(WK_REG_CALLBACK, PVOID, PLARGE_INTEGER);
    typedef NTSTATUS (NTAPI *UNREGISTER)(LARGE_INTEGER);
    REGISTER reg = (REGISTER)lookup(L"CmRegisterCallback");
    UNREGISTER unreg = (UNREGISTER)lookup(L"CmUnRegisterCallback");
    CALLER_FILTER filter;
    LARGE_INTEGER cookie;
    FAST_MUTEX fast;
    NTSTATUS status, released;
    BOOLEAN atApc;
    BOOLEAN program = CURRENT_PROCESS() != *(PVOID *)_imp__PsInitialSystemProcess;

    if (!reg || !unreg) {
        PRINT("WKKE2: SKIP caller_filter_reacquire hosted Cm callback binding unavailable\n");
    } else {
        /* NT 3.1 stops (bug check 0Dh) when a thread acquires a mutex whose level
         * is not above its own, which starts at 0; level 1 is valid on every system. */
        CALL(KeInitializeMutex, VOID (NTAPI *)(PKMUTEX, ULONG))(&filter.Mutex, 1);
        filter.Process = CURRENT_PROCESS();
        filter.Visits = 0;
        filter.Succeeded = FALSE;
        status = reg(probeRegistryFilter, &filter, &cookie);
        if (NT_SUCCESS(status)) {
            status = PROBE_WAIT(&filter.Mutex, Executive, KernelMode, FALSE, NULL);
            if (status == STATUS_SUCCESS) {
                status = callerWriteDelete(RTL_REGISTRY_CONTROL, path, L"FilterAuditValue");
                PROBE_RELEASE(&filter.Mutex, FALSE);
            }
            released = unreg(cookie);
            if (!NT_SUCCESS(released)) status = released;
        }
        registryCheck(counts, "filter_reacquire", program && NT_SUCCESS(status) &&
            filter.Visits == 1 && filter.Succeeded);
    }

    fast.Count = 1;
    fast.Owner = NULL;
    fast.Contention = 0;
    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&fast.Event, SynchronizationEvent, FALSE);
    CALL(ExAcquireFastMutex, VOID (FASTCALL *)(PFAST_MUTEX))(&fast);
    atApc = CALL(KeGetCurrentIrql, KIRQL (NTAPI *)(VOID))() == APC_LEVEL;
    status = callerWriteDelete(RTL_REGISTRY_CONTROL, path, L"ApcAuditValue");
    CALL(ExReleaseFastMutex, VOID (FASTCALL *)(PFAST_MUTEX))(&fast);
    registryCheck(counts, "apc_write", program && atApc && NT_SUCCESS(status));

    status = callerWriteDelete(RTL_REGISTRY_USER, L"", L"WkKeAuditUserRootValue");
    if (!NT_SUCCESS(status)) PRINT("WKKE2: INFO caller_user_root status=%08x\n", status);
    registryCheck(counts, "user_root", program && NT_SUCCESS(status));
}

static VOID testVersion(ULONG major, ULONG minor)
{
    typedef NTSTATUS (NTAPI *GET_VERSION)(WK_XP_VERSION *);
    typedef NTSTATUS (NTAPI *VERIFY_VERSION)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    typedef WK_XP_CONDITIONS (NTAPI *SET_CONDITION)(WK_XP_CONDITIONS, ULONG, UCHAR);
    GET_VERSION get = CALL(RtlGetVersion, GET_VERSION);
    VERIFY_VERSION verify = CALL(RtlVerifyVersionInfo, VERIFY_VERSION);
    SET_CONDITION condition = CALL(VerSetConditionMask, SET_CONDITION);
    WK_XP_VERSION basic = { 0 };
    WK_XP_VERSION_EX version = { 0 };
    WK_XP_CONDITIONS mask = 0;
    NTSTATUS status;
    ULONG type;

    basic.Size = sizeof(basic);
    status = get(&basic);
    check("RtlGetVersion_basic", status == STATUS_SUCCESS && basic.Build &&
        basic.Major == major && basic.Minor == minor && basic.Platform == 2);
    version.Basic.Size = sizeof(version);
    version.Basic.Build = basic.Build;
    check("RtlVerifyVersionInfo_build", basic.Build &&
        verify(&version, 4, condition(0, 4, 1)) == STATUS_SUCCESS);
    status = get(&version.Basic);
    check("RtlGetVersion_extended", status == STATUS_SUCCESS && version.Basic.Major == major &&
        version.Basic.Minor == minor && version.Basic.Build && version.Basic.Platform == 2 &&
        version.ProductType >= 1 && version.ProductType <= 3 && version.Reserved == 0);
    if (!NT_SUCCESS(status)) return;
    PRINT("WKKE2: INFO version=%u.%u.%u SP=%u.%u suite=%04x product=%u CSD=%ws\n",
        version.Basic.Major, version.Basic.Minor, version.Basic.Build, version.ServicePackMajor,
        version.ServicePackMinor, version.SuiteMask, version.ProductType, version.Basic.Csd);
    check("RtlGetVersion_build_consistent", basic.Build == version.Basic.Build);

    for (type = 1; type <= 0x80; type <<= 1) mask = condition(mask, type, (UCHAR)(type == 0x40 ? 6 : 1));
    check("RtlVerifyVersionInfo_full", verify(&version, 0xff, mask) == STATUS_SUCCESS);
    ++version.ServicePackMinor;
    check("RtlVerifyVersionInfo_mismatch", verify(&version, 0xff, mask) == STATUS_REVISION_MISMATCH);
    check("RtlVerifyVersionInfo_bad_mask",
        verify(&version, 0x80, condition(0, 0x80, 2)) == STATUS_REVISION_MISMATCH);

    version.Basic.Major = basic.Major - 1;
    version.Basic.Build = basic.Build + 1;
    check("RtlVerifyVersionInfo_major_then_build",
        verify(&version, 2 | 4, condition(condition(0, 2, 2), 4, 1)) == STATUS_REVISION_MISMATCH);
    version.Basic.Major = basic.Major;
    check("RtlVerifyVersionInfo_equal_greater", verify(&version, 2, condition(0, 2, 2)) == STATUS_SUCCESS);

    /* 10, 50 and 51 sort before 9 as text. For NT 4.0's zero, use 1:
     * signed decimal text and numeric order agree for all comparisons to zero. */
    version.Basic.Minor = basic.Minor ? 9 : 1;
    check("RtlVerifyVersionInfo_minor_text",
        verify(&version, 1, condition(0, 1, 2)) == STATUS_REVISION_MISMATCH);
    check("RtlVerifyVersionInfo_condition_mask",
        (mask >> 63) == 1 && condition(mask, 0, 1) == 0);
    check("RtlVerifyVersionInfo_basic_size",
        verify((WK_XP_VERSION_EX *)&basic, 2, condition(0, 2, 1)) == STATUS_SUCCESS);
}

static VOID NTAPI bugCheckCallback(PVOID buffer, ULONG length)
{
    (void)buffer; (void)length;
}

static VOID testLegacyFacilities(int nt31)
{
    typedef BOOLEAN (NTAPI *REGISTER_BUG)(PKBUGCHECK_CALLBACK_RECORD, PKBUGCHECK_CALLBACK_ROUTINE,
                                           PVOID, ULONG, PUCHAR);
    typedef BOOLEAN (NTAPI *DEREGISTER_BUG)(PKBUGCHECK_CALLBACK_RECORD);
    typedef NTSTATUS (NTAPI *CONTROL_DEBUGGER)(VOID);
    static KBUGCHECK_CALLBACK_RECORD record;
    static UCHAR component[] = "WKKE2";
    static ULONG buffer;
    BOOLEAN registered, removed;
    KeInitializeCallbackRecord(&record);
    registered = CALL(KeRegisterBugCheckCallback, REGISTER_BUG)(&record, bugCheckCallback,
        &buffer, sizeof(buffer), component);
    removed = CALL(KeDeregisterBugCheckCallback, DEREGISTER_BUG)(&record);
    check("KeBugCheckCallback_registration", nt31 ? !registered && !removed && record.State == BufferEmpty :
        registered && removed && record.State == BufferEmpty);
    check("KdEnableDisableDebugger_unavailable",
        CALL(KdDisableDebugger, CONTROL_DEBUGGER)() == STATUS_NOT_SUPPORTED &&
        CALL(KdEnableDebugger, CONTROL_DEBUGGER)() == STATUS_NOT_SUPPORTED);
}

#define CURRENT_IRQL CALL(KeGetCurrentIrql, KIRQL (NTAPI *)(VOID))
#define QWAIT CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
#define QUEUE_ITERATIONS 10000
static KSPIN_LOCK queueLock;
static KEVENT queueStart;
static ULONG queueCounter;

typedef struct {
    BOOLEAN AtDpc;
    BOOLEAN Passed;
} QUEUE_WORK;

static VOID NTAPI queueWorker(PVOID context)
{
    QUEUE_WORK *work = context;
    WK_XP_QUEUE_ACQUIRE acquire = CALL(KeAcquireInStackQueuedSpinLock, WK_XP_QUEUE_ACQUIRE);
    WK_XP_QUEUE_RELEASE release = CALL(KeReleaseInStackQueuedSpinLock, WK_XP_QUEUE_RELEASE);
    WK_XP_QUEUE_ACQUIRE atDpc = CALL(KeAcquireInStackQueuedSpinLockAtDpcLevel, WK_XP_QUEUE_ACQUIRE);
    WK_XP_QUEUE_RELEASE fromDpc = CALL(KeReleaseInStackQueuedSpinLockFromDpcLevel, WK_XP_QUEUE_RELEASE);
    KSPIN_LOCK privateLock = 0;
    KLOCK_QUEUE_HANDLE handle, raising;
    ULONG i;
    BOOLEAN passed = TRUE;
    QWAIT(&queueStart, Executive, KernelMode, FALSE, NULL);
    for (i = 0; i < QUEUE_ITERATIONS; ++i) {
        KSPIN_LOCK tail;
        handle.OldIrql = 0x5a;
        if (work->AtDpc) {
            acquire(&privateLock, &raising);
            atDpc(&queueLock, &handle);
        } else acquire(&queueLock, &handle);
        tail = *(volatile KSPIN_LOCK *)&queueLock;
        if (CURRENT_IRQL() != DISPATCH_LEVEL ||
            handle.OldIrql != (work->AtDpc ? 0x5a : PASSIVE_LEVEL) || !tail || (tail & 3))
            passed = FALSE;
        ++queueCounter;
        if (work->AtDpc) {
            fromDpc(&handle);
            if (CURRENT_IRQL() != DISPATCH_LEVEL) passed = FALSE;
            release(&raising);
        } else release(&handle);
        if (CURRENT_IRQL() != PASSIVE_LEVEL) passed = FALSE;
    }
    work->Passed = passed;
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID testQueuedLock(VOID)
{
    typedef NTSTATUS (NTAPI *CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, HANDLE,
                                    PCLIENT_ID, PKSTART_ROUTINE, PVOID);
    typedef NTSTATUS (NTAPI *REFERENCE)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE,
                                       PVOID *, POBJECT_HANDLE_INFORMATION);
    static QUEUE_WORK work[2] = { { FALSE, FALSE }, { TRUE, FALSE } };
    HANDLE threads[2];
    ULONG started, i;
    BOOLEAN joined = TRUE;
    PVOID thread;
    LARGE_INTEGER timeout;

    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))(&queueStart, NotificationEvent, FALSE);
    for (started = 0; started < 2; ++started)
        if (!NT_SUCCESS(CALL(PsCreateSystemThread, CREATE)(&threads[started], SYNCHRONIZE,
            NULL, NULL, NULL, queueWorker, &work[started]))) break;
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&queueStart, IO_NO_INCREMENT, FALSE);
    for (i = 0; i < started; ++i) {
        NTSTATUS status = CALL(ObReferenceObjectByHandle, REFERENCE)
            (threads[i], SYNCHRONIZE, NULL, KernelMode, &thread, NULL);
        if (NT_SUCCESS(status)) {
            timeout.QuadPart = -50000000;
            status = QWAIT(thread, Executive, KernelMode, FALSE, &timeout);
            CALL(ObfDereferenceObject, LONG_PTR (FASTCALL *)(PVOID))(thread);
        }
        CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(threads[i]);
        if (status != STATUS_SUCCESS) joined = FALSE;
    }
    check("KeInStackQueuedSpinLock_workers", joined && started == 2 && work[0].Passed &&
        work[1].Passed && queueCounter == 2 * QUEUE_ITERATIONS && !queueLock);
}

static VOID testApcAndAffinity(VOID)
{
    typedef BOOLEAN (NTAPI *APCS_DISABLED)(VOID);
    typedef VOID (NTAPI *REGION)(VOID);
    typedef KAFFINITY (NTAPI *ACTIVE_MASK)(VOID);
    APCS_DISABLED disabled = (APCS_DISABLED)lookup(L"KeAreApcsDisabled");
    REGION enter = (REGION)lookup(L"KeEnterCriticalRegion");
    REGION leave = (REGION)lookup(L"KeLeaveCriticalRegion");
    ACTIVE_MASK active = (ACTIVE_MASK)lookup(L"KeQueryActiveProcessors");
    const volatile CCHAR *processors = (const volatile CCHAR *)lookup(L"KeNumberProcessors");
    if (disabled && enter && leave) {
        BOOLEAN before = disabled(), inside, after;
        enter();
        inside = disabled();
        leave();
        after = disabled();
        PRINT("WKKE2: INFO APC before=%u inside=%u after=%u\n", before, inside, after);
        check("KeAreApcsDisabled", inside && before == after);
    } else {
        PRINT("WKKE2: INFO KeAreApcsDisabled withheld\n");
    }
    if (active && processors) {
        KAFFINITY mask = active(), scan;
        ULONG count = 0;
        for (scan = mask; scan; scan &= scan - 1) ++count;
        PRINT("WKKE2: INFO active mask=%08x population=%u native_count=%u\n", mask, count, *processors);
        check("KeQueryActiveProcessors", count && count == (ULONG)*processors);
    } else {
        check("KeQueryActiveProcessors", FALSE);
    }
}

static ULONG readTick(const volatile KSYSTEM_TIME *shadow)
{
    LONG high;
    ULONG low;
    do {
        high = shadow->High1Time;
        low = shadow->LowPart;
    } while (high != shadow->High2Time);
    return low;
}

static VOID testTick(VOID)
{
    typedef VOID (NTAPI *QUERY_TICK)(PLARGE_INTEGER);
    typedef NTSTATUS (NTAPI *DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
    const volatile KSYSTEM_TIME *shadow = (const volatile KSYSTEM_TIME *)lookup(L"KeTickCount");
    QUERY_TICK ticks = CALL(KeQueryTickCount, QUERY_TICK);
    DELAY delay = CALL(KeDelayExecutionThread, DELAY);
    ULONG i, first, last, maximumLag = 0;
    LARGE_INTEGER native, due;
    if (!shadow) {
        check("KeTickCount", FALSE);
        return;
    }
    first = last = readTick(shadow);
    due.QuadPart = -200000;
    for (i = 0; i < 12; ++i) {
        ULONG lag;
        delay(KernelMode, FALSE, &due);
        last = readTick(shadow);
        ticks(&native);
        lag = native.LowPart - last;
        if (lag > maximumLag) maximumLag = lag;
    }
    PRINT("WKKE2: INFO tick first=%u last=%u max_lag_ticks=%u\n", first, last, maximumLag);
    check("KeTickCount", last != first && maximumLag < 0x80000000UL);
}

static VOID testThread(VOID)
{
    typedef KPRIORITY (NTAPI *QUERY_PRIORITY)(PKTHREAD);
    typedef KPRIORITY (NTAPI *SET_PRIORITY)(PKTHREAD, KPRIORITY);
    typedef ULONG (NTAPI *QUERY_RUNTIME)(PKTHREAD, PULONG);
    typedef VOID (NTAPI *QUERY_TICK)(PLARGE_INTEGER);
    QUERY_PRIORITY query = (QUERY_PRIORITY)lookup(L"KeQueryPriorityThread");
    SET_PRIORITY set = CALL(KeSetPriorityThread, SET_PRIORITY);
    QUERY_RUNTIME runtime = (QUERY_RUNTIME)lookup(L"KeQueryRuntimeThread");
    QUERY_TICK ticks = CALL(KeQueryTickCount, QUERY_TICK);
    PKTHREAD thread = CALL(KeGetCurrentThread, PKTHREAD (NTAPI *)(VOID))();
    if (query) {
        KPRIORITY old = set(thread, 17);
        KPRIORITY first = query(thread), second;
        set(thread, 18);
        second = query(thread);
        set(thread, old);
        check("KeQueryPriorityThread", first == 17 && second == 18);
    } else {
        PRINT("WKKE2: INFO KeQueryPriorityThread withheld\n");
    }
    if (runtime) {
        ULONG kernelBefore, kernelAfter, userBefore, userAfter, i;
        LARGE_INTEGER first, last;
        ticks(&first);
        kernelBefore = runtime(thread, &userBefore);
        for (i = 0; i < 2000000; ++i) {
            ticks(&last);
            if (last.LowPart - first.LowPart >= 5) break;
        }
        kernelAfter = runtime(thread, &userAfter);
        PRINT("WKKE2: INFO runtime kernel_delta=%u user_delta=%u ticks=%u\n",
            kernelAfter - kernelBefore, userAfter - userBefore, last.LowPart - first.LowPart);
        check("KeQueryRuntimeThread", kernelAfter != kernelBefore && userAfter == userBefore &&
            kernelAfter - kernelBefore <= last.LowPart - first.LowPart + 1);
    } else {
        PRINT("WKKE2: INFO KeQueryRuntimeThread withheld\n");
    }
}

static VOID testSecurity(VOID)
{
    typedef NTSTATUS (NTAPI *CAPTURE)(PSECURITY_DESCRIPTOR, KPROCESSOR_MODE, POOL_TYPE,
                                     BOOLEAN, PSECURITY_DESCRIPTOR *);
    typedef NTSTATUS (NTAPI *QUERY_SD)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR,
                                      ULONG, PULONG);
    typedef NTSTATUS (NTAPI *CREATE_FILE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
        PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
    CAPTURE capture = CALL(SeCaptureSecurityDescriptor, CAPTURE);
    QUERY_SD query = (QUERY_SD)lookup(L"ZwQuerySecurityObject");
    WH_SD_ABSOLUTE absolute;
    struct {
        WH_SD_RELATIVE Sd;
        ACL Acl;
    } relative;
    union { ULONG Align; UCHAR Bytes[128]; } queried;
    WH_SD_RELATIVE *result;
    PSECURITY_DESCRIPTOR output;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE file;
    ULONG bytes = 0;
    NTSTATUS status, readback;

    RtlZeroMemory(&relative, sizeof(relative));
    relative.Sd.Header.Revision = SECURITY_DESCRIPTOR_REVISION;
    relative.Sd.Header.Control = WH_SD_SELF_RELATIVE | 0x0004;
    relative.Sd.Dacl = sizeof(relative.Sd);
    relative.Acl.AclRevision = 2;
    relative.Acl.AclSize = sizeof(ACL);
    RtlZeroMemory(&absolute, sizeof(absolute));
    absolute.Header.Revision = SECURITY_DESCRIPTOR_REVISION;
    absolute.Header.Control = 0x0004;
    absolute.Dacl = &relative.Acl;

    output = &absolute;
    status = capture(NULL, KernelMode, NonPagedPool, TRUE, &output);
    check("SeCaptureSecurityDescriptor_null", status == STATUS_SUCCESS && !output);
    status = capture(&absolute, KernelMode, NonPagedPool, FALSE, &output);
    check("SeCaptureSecurityDescriptor_borrow", status == STATUS_SUCCESS && output == &absolute);
    status = capture(&absolute, KernelMode, NonPagedPool, TRUE, &output);
    result = output;
    check("SeCaptureSecurityDescriptor_absolute", status == STATUS_SUCCESS && result &&
          result != (PVOID)&absolute && (result->Header.Control & WH_SD_SELF_RELATIVE) &&
          result->Dacl >= sizeof(*result));
    if (NT_SUCCESS(status) && output && output != &absolute)
        CALL(ExFreePool, VOID (NTAPI *)(PVOID))(output);
    status = capture(&relative.Sd, KernelMode, NonPagedPool, TRUE, &output);
    result = output;
    check("SeCaptureSecurityDescriptor_relative", status == STATUS_SUCCESS && result &&
          result != &relative.Sd && result->Dacl == sizeof(relative.Sd) &&
          ((PACL)((PUCHAR)result + result->Dacl))->AclSize == sizeof(ACL));
    if (NT_SUCCESS(status) && output && output != &relative.Sd)
        CALL(ExFreePool, VOID (NTAPI *)(PVOID))(output);
    relative.Acl.AclSize = sizeof(ACL) - 1;
    output = NULL;
    status = capture(&absolute, KernelMode, NonPagedPool, TRUE, &output);
    PRINT("WKKE2: INFO bad_acl status=%08x\n", status);
    result = output;
    check("SeCaptureSecurityDescriptor_bad_acl", status == STATUS_SUCCESS && result &&
          result != (PVOID)&absolute && (result->Header.Control & WH_SD_SELF_RELATIVE) &&
          result->Dacl == sizeof(*result) &&
          ((PACL)((PUCHAR)result + result->Dacl))->AclSize == sizeof(ACL) - 1);
    if (NT_SUCCESS(status) && output && output != &absolute)
        CALL(ExFreePool, VOID (NTAPI *)(PVOID))(output);
    /* Native 3.51 and 4.0: no-capture returns the input unread, and a
     * header field whose component is not copied reads 0. */
    relative.Sd.Header.Revision = 2;
    output = NULL;
    status = capture(&relative.Sd, KernelMode, NonPagedPool, FALSE, &output);
    check("SeCaptureSecurityDescriptor_borrow_revision", status == STATUS_SUCCESS &&
          output == &relative.Sd);
    relative.Sd.Header.Revision = SECURITY_DESCRIPTOR_REVISION;
    relative.Sd.Sacl = 0x1234;
    output = NULL;
    status = capture(&relative.Sd, KernelMode, NonPagedPool, TRUE, &output);
    result = output;
    PRINT("WKKE2: INFO cleared_field status=%08x sacl=%08x\n", status, result ? result->Sacl : 0);
    check("SeCaptureSecurityDescriptor_cleared_field", status == STATUS_SUCCESS && result &&
          result != &relative.Sd && !result->Sacl && result->Dacl == sizeof(*result));
    if (NT_SUCCESS(status) && output && output != &relative.Sd)
        CALL(ExFreePool, VOID (NTAPI *)(PVOID))(output);
    relative.Sd.Sacl = 0;
    relative.Acl.AclSize = sizeof(ACL);

    /* The native Nt query follows the file object's I/O security procedure
     * on kernels without a Zw export. This probe runs in the host's kernel
     * system thread, whose previous mode is KernelMode. */
    if (!query) query = (QUERY_SD)lookup(L"NtQuerySecurityObject");
    UNICODE(&name, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Wkke2Dacl");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = CALL(ZwCreateKey, NTSTATUS (NTAPI *)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG,
        PUNICODE_STRING, ULONG, PULONG))(&file, WRITE_DAC | READ_CONTROL | DELETE,
        &attributes, 0, NULL, REG_OPTION_VOLATILE, &bytes);
    if (!NT_SUCCESS(status)) {
        PRINT("WKKE2: INFO security fixture create=%08x\n", status);
        check("ZwSetSecurityObject", FALSE);
        return;
    }
    status = CALL(ZwSetSecurityObject, NTSTATUS (NTAPI *)(HANDLE, SECURITY_INFORMATION,
        PSECURITY_DESCRIPTOR))(file, DACL_SECURITY_INFORMATION, &absolute);
    readback = query ? query(file, DACL_SECURITY_INFORMATION, queried.Bytes,
                             sizeof(queried.Bytes), &bytes) : STATUS_PROCEDURE_NOT_FOUND;
    result = (WH_SD_RELATIVE *)queried.Bytes;
    check("ZwSetSecurityObject", status == STATUS_SUCCESS && readback == STATUS_SUCCESS &&
          bytes >= sizeof(*result) + sizeof(ACL) && (result->Header.Control & 0x8004) == 0x8004 &&
          result->Dacl >= sizeof(*result) && result->Dacl <= bytes - sizeof(ACL) &&
          ((PACL)(queried.Bytes + result->Dacl))->AceCount == 0);
    PRINT("WKKE2: INFO security set=%08x query=%08x bytes=%u control=%04x dacl=%u\n", status, readback, bytes, result->Header.Control, result->Dacl);
    CALL(ZwDeleteKey, NTSTATUS (NTAPI *)(HANDLE))(file);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(file);
}

typedef NTSTATUS (NTAPI *PROBE_JOIN)(HANDLE, BOOLEAN, PLARGE_INTEGER);

static VOID NTAPI securityWorker(PVOID context)
{
    (void)context;
    testSecurity();
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID testSecurityOnSystemThread(VOID)
{
    PROBE_JOIN join = (PROBE_JOIN)lookup(L"NtWaitForSingleObject");
    HANDLE thread;
    NTSTATUS status;
    if (!join || !NT_SUCCESS(CALL(PsCreateSystemThread, PROBE_THREAD)(&thread, SYNCHRONIZE,
            NULL, NULL, NULL, securityWorker, NULL))) {
        check("security_probe_system_thread", FALSE);
        return;
    }
    status = join(thread, FALSE, NULL);
    CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(thread);
    check("security_probe_system_thread", status == STATUS_SUCCESS);
}

typedef struct {
    PKTIMER Timer;
    KEVENT Ready;
    NTSTATUS Status;
} TIMER_WORK;

static VOID NTAPI timerWorker(PVOID context)
{
    TIMER_WORK *work = context;
    LARGE_INTEGER timeout;
    timeout.QuadPart = -15000000;
    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&work->Ready, 0, FALSE);
    work->Status = QWAIT(work->Timer, Executive, KernelMode, FALSE, &timeout);
    CALL(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID testTimer(VOID)
{
    typedef NTSTATUS (NTAPI *WAIT_MANY)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
                                       KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
    typedef BOOLEAN (NTAPI *SET_TIMER)(PKTIMER, LARGE_INTEGER, PKDPC);
    typedef BOOLEAN (NTAPI *SET_PERIOD)(PKTIMER, LARGE_INTEGER, LONG, PKDPC);
    typedef BOOLEAN (NTAPI *TIMER_BOOL)(PKTIMER);
    typedef VOID (NTAPI *INIT_TIMER)(PKTIMER, TIMER_TYPE);
    typedef VOID (NTAPI *QUERY_TIME)(PLARGE_INTEGER);
    typedef ULONG (NTAPI *TIME_INCREMENT)(VOID);
    PROBE_JOIN join = (PROBE_JOIN)lookup(L"NtWaitForSingleObject");
    WAIT_MANY many = CALL(KeWaitForMultipleObjects, WAIT_MANY);
    SET_TIMER set = CALL(KeSetTimer, SET_TIMER);
    SET_PERIOD periodic = CALL(KeSetTimerEx, SET_PERIOD);
    TIMER_BOOL cancel = CALL(KeCancelTimer, TIMER_BOOL);
    TIMER_BOOL read = CALL(KeReadStateTimer, TIMER_BOOL);
    INIT_TIMER init = CALL(KeInitializeTimerEx, INIT_TIMER);
    QUERY_TIME queryTime = CALL(KeQuerySystemTime, QUERY_TIME);
    TIME_INCREMENT timeIncrement = (TIME_INCREMENT)lookup(L"KeQueryTimeIncrement");
    KTIMER timer;
    KEVENT event;
    TIMER_WORK work[2];
    HANDLE threads[2];
    PVOID objects[2];
    LARGE_INTEGER due, zero, timeout, delay, start, end;
    NTSTATUS first, second, third;
    ULONG i, started, wins = 0, losses = 0;
    LONGLONG elapsed, expected, tolerance;
    BOOLEAN signalled, kept, onSchedule = TRUE;

    init(&timer, SynchronizationTimer);
    zero.QuadPart = 0;
    timeout.QuadPart = -15000000;
    due.QuadPart = -1000000;
    for (started = 0; join && started < 2; ++started) {
        work[started].Timer = &timer;
        work[started].Status = STATUS_UNSUCCESSFUL;
        CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))
            (&work[started].Ready, NotificationEvent, FALSE);
        if (!NT_SUCCESS(CALL(PsCreateSystemThread, PROBE_THREAD)(&threads[started], SYNCHRONIZE,
            NULL, NULL, NULL, timerWorker, &work[started]))) break;
    }
    for (i = 0; i < started; ++i) QWAIT(&work[i].Ready, Executive, KernelMode, FALSE, NULL);
    set(&timer, due, NULL);
    for (i = 0; i < started; ++i) {
        join(threads[i], FALSE, NULL);
        CALL(ZwClose, NTSTATUS (NTAPI *)(HANDLE))(threads[i]);
        wins += work[i].Status == STATUS_SUCCESS;
        losses += work[i].Status == STATUS_TIMEOUT;
    }
    cancel(&timer);
    check("synchronization_timer_one_waiter", started == 2 && wins == 1 && losses == 1 && !read(&timer));

    due.QuadPart = -1000000;
    periodic(&timer, due, 500, NULL);
    delay.QuadPart = -2500000;
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (KernelMode, FALSE, &delay);
    signalled = read(&timer) && read(&timer);
    first = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    second = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    third = QWAIT(&timer, Executive, KernelMode, FALSE, &timeout);
    cancel(&timer);
    check("synchronization_timer_period", signalled && first == STATUS_SUCCESS &&
          second == STATUS_TIMEOUT && third == STATUS_SUCCESS);

    /* Let two periods publish with no consumer. The signal is one bit. */
    periodic(&timer, zero, 500, NULL);
    delay.QuadPart = -7000000;
    CALL(KeDelayExecutionThread, NTSTATUS (NTAPI *)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (KernelMode, FALSE, &delay);
    first = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    second = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    kept = cancel(&timer);
    check("synchronization_timer_coalesces_periods", kept && first == STATUS_SUCCESS &&
          second == STATUS_TIMEOUT && !read(&timer));

    /* Check each wake against the original phase, allowing timer tick
     * rounding and guest dispatch latency within half a period. */
    due.QuadPart = -2000000;
    tolerance = timeIncrement ? 3 * timeIncrement() + 250000 : 750000;
    if (tolerance > 1000000) tolerance = 1000000;
    queryTime(&start);
    periodic(&timer, due, 200, NULL);
    for (i = 0; i < 5; ++i) {
        if (QWAIT(&timer, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS) break;
        queryTime(&end);
        elapsed = end.QuadPart - start.QuadPart;
        expected = 2000000 * (i + 1);
        if (elapsed < expected - tolerance || elapsed > expected + tolerance) onSchedule = FALSE;
    }
    kept = cancel(&timer);
    check("synchronization_timer_five_periods", i == 5 && onSchedule);
    delay.QuadPart = -3000000;
    first = QWAIT(&timer, Executive, KernelMode, FALSE, &delay);
    check("synchronization_timer_period_cancel", kept && first == STATUS_TIMEOUT);

    CALL(KeInitializeEvent, VOID (NTAPI *)(PKEVENT, EVENT_TYPE, BOOLEAN))
        (&event, SynchronizationEvent, FALSE);
    objects[0] = &event;
    objects[1] = &timer;
    set(&timer, zero, NULL);
    first = many(2, objects, WaitAny, Executive, KernelMode, FALSE, &zero, NULL);
    second = many(2, objects, WaitAny, Executive, KernelMode, FALSE, &zero, NULL);
    check("synchronization_timer_wait_any", first == STATUS_WAIT_1 && second == STATUS_TIMEOUT);

    CALL(KeSetEvent, LONG (NTAPI *)(PKEVENT, KPRIORITY, BOOLEAN))(&event, 0, FALSE);
    first = many(2, objects, WaitAll, Executive, KernelMode, FALSE, &zero, NULL);
    set(&timer, zero, NULL);
    second = many(2, objects, WaitAll, Executive, KernelMode, FALSE, &zero, NULL);
    third = many(2, objects, WaitAny, Executive, KernelMode, FALSE, &zero, NULL);
    check("synchronization_timer_wait_all", first == STATUS_TIMEOUT &&
          second == STATUS_SUCCESS && third == STATUS_TIMEOUT);

    init(&timer, NotificationTimer);
    set(&timer, zero, NULL);
    first = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    second = QWAIT(&timer, Executive, KernelMode, FALSE, &zero);
    kept = read(&timer);
    cancel(&timer);
    check("notification_timer_stays_signalled", kept && first == STATUS_SUCCESS && second == STATUS_SUCCESS);
}


static NTSTATUS NTAPI probeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    ULONG bytes = 0;
    (void)device;
    if (stack->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        if (stack->Parameters.DeviceIoControl.IoControlCode != WKKE2_IOCTL)
            status = STATUS_INVALID_DEVICE_REQUEST;
        else if (stack->Parameters.DeviceIoControl.OutputBufferLength < sizeof(PROBE_COUNTS))
            status = STATUS_BUFFER_TOO_SMALL;
        else {
            PROBE_COUNTS *counts = irp->AssociatedIrp.SystemBuffer;
            PVOID process = CALL(IoGetCurrentProcess, PVOID (NTAPI *)(VOID))();
            PRINT("WKKE2: INFO caller system=%u\n", (ULONG)(process == *(PVOID *)_imp__PsInitialSystemProcess));
            counts->Pass = counts->Fail = 0;
            testRegistry(counts);
            testSystemApcUser(counts);
            testCallerNotificationEvent(counts);
            PRINT("WKKE2: INFO caller complete\n");
            bytes = sizeof(*counts);
        }
    }
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS probeDevice(PDRIVER_OBJECT driver)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    UNICODE(&name, L"\\Device\\WKKE2");
    UNICODE(&link, L"\\DosDevices\\WKKE2");
    driver->MajorFunction[IRP_MJ_CREATE] = probeDispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = probeDispatch;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = probeDispatch;
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
        DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    status = CALL(IoCreateSymbolicLink, NTSTATUS (NTAPI *)(PUNICODE_STRING, PUNICODE_STRING))(&link, &name);
    if (!NT_SUCCESS(status)) CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
    else device->Flags &= ~DO_DEVICE_INITIALIZING;
    return status;
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    (void)driver; (void)device;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG major, minor, build;
    NTSTATUS status;
    (void)registry;
    if (driver->DriverExtension) driver->DriverExtension->AddDevice = addDevice;
    CALL(PsGetVersion, BOOLEAN (NTAPI *)(PULONG, PULONG, PULONG, PUNICODE_STRING))(&major, &minor, &build, NULL);
    PRINT("WKKE2: INFO kernel NT %u.%u build %u\n", major, minor, build);
    testRegistry(NULL);
    testStrings();
    testSacl();
    testSecurityOnSystemThread();
    testTimer();
    testVersion(major, minor);
    testLegacyFacilities(major == 3 && minor == 10);
    testQueuedLock();
    testThread();
    testApcAndAffinity();
    if (major == 3 && minor == 10) testTick();
    status = probeDevice(driver);
    PRINT("WKKE2: INFO caller device=%08x\n", status);
    PRINT("WKKE2: INFO complete\n");
    return status;
}
