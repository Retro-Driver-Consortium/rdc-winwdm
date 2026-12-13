/* NT 3.5x hosted registry conversion probe.
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include <ntddk.h>
#include "../kernel/wkcc.h"
#include "../kernel/wkddk.h"
#include <portcls.h>
#include "wkhvprobe_imports.h"

#define CALL(name, signature) ((signature)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define SERVICES L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\"

extern DECLSPEC_IMPORT PEPROCESS PsInitialSystemProcess;

typedef struct {
    PKTHREAD Thread;
    PEPROCESS Process;
    ULONG Calls;
    ULONG Checks;
    ULONG Failed;
} PROBE;

typedef union {
    KEY_VALUE_PARTIAL_INFORMATION Info;
    UCHAR Buffer[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)];
} PROBE_VALUE;

static LONG ran;

static VOID check(PROBE *probe, PCSTR name, int ok)
{
    ++probe->Checks;
    if (!ok) ++probe->Failed;
    PRINT("WKHVPROBE: %s %s\n", ok ? "PASS" : "FAIL", name);
}

static VOID checkStatus(PROBE *probe, PCSTR name, NTSTATUS status)
{
    if (!NT_SUCCESS(status)) PRINT("WKHVPROBE: %s status %08x\n", name, status);
    check(probe, name, NT_SUCCESS(status));
}

static VOID attributes(POBJECT_ATTRIBUTES attrs, PUNICODE_STRING name, PCWSTR path)
{
    RtlInitUnicodeString(name, path);
    InitializeObjectAttributes(attrs, name, OBJ_CASE_INSENSITIVE, NULL, NULL);
}

static VOID checkCreate(PROBE *probe, PCSTR label, PCSTR created, NTSTATUS status, ULONG disposition)
{
    PRINT("WKHVPROBE: %s status %08x disposition %u\n", label, status, disposition);
    check(probe, label, NT_SUCCESS(status));
    check(probe, created, NT_SUCCESS(status) && disposition == REG_CREATED_NEW_KEY);
}

static BOOLEAN isDword(ULONG type, ULONG length, PVOID data, ULONG expected)
{
    ULONG actual;
    if (type != REG_DWORD || length != sizeof(actual) || !data) return FALSE;
    RtlCopyMemory(&actual, data, sizeof(actual));
    return actual == expected;
}

static VOID probeZw(PROBE *probe, PUNICODE_STRING valueName)
{
    OBJECT_ATTRIBUTES attrs;
    UNICODE_STRING name;
    HANDLE key;
    ULONG disposition = 0, value = 1, bytes;
    PROBE_VALUE result;
    NTSTATUS status;

    attributes(&attrs, &name, SERVICES L"WkHvProbeA");
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &attrs, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    checkCreate(probe, "A ZwCreateKey", "A REG_CREATED_NEW_KEY", status, disposition);
    if (!NT_SUCCESS(status)) return;

    checkStatus(probe, "A ZwSetValueKey", ZwSetValueKey(key, valueName, 0, REG_DWORD, &value, sizeof(value)));
    status = ZwQueryValueKey(key, valueName, KeyValuePartialInformation, &result, sizeof(result), &bytes);
    checkStatus(probe, "A ZwQueryValueKey", status);
    check(probe, "A read back Probe=1", NT_SUCCESS(status) && bytes >= sizeof(result.Buffer) &&
          isDword(result.Info.Type, result.Info.DataLength, result.Info.Data, value));
    checkStatus(probe, "A ZwClose", ZwClose(key));
}

static NTSTATUS NTAPI queryRoutine(PWSTR valueName, ULONG type, PVOID data, ULONG length,
                                  PVOID context, PVOID entryContext)
{
    PROBE *probe = context;
    OBJECT_ATTRIBUTES attrs;
    UNICODE_STRING name;
    HANDLE key;
    ULONG disposition = 0;
    NTSTATUS status;
    BOOLEAN sameThread = KeGetCurrentThread() == probe->Thread;
    PEPROCESS process = IoGetCurrentProcess();
    (void)valueName;
    (void)entryContext;

    ++probe->Calls;
    check(probe, "callback on dispatch thread", sameThread);
    check(probe, "callback in dispatch process", process == probe->Process);
    check(probe, "callback outside System", process != PsInitialSystemProcess);
    check(probe, "callback read Probe=2", isDword(type, length, data, 2));

    attributes(&attrs, &name, SERVICES L"WkHvProbeC");
    PRINT("WKHVPROBE: callback entering C ZwCreateKey\n");
    status = ZwCreateKey(&key, KEY_ALL_ACCESS, &attrs, 0, NULL, REG_OPTION_VOLATILE, &disposition);
    checkCreate(probe, "C callback ZwCreateKey", "C REG_CREATED_NEW_KEY", status, disposition);
    if (NT_SUCCESS(status)) checkStatus(probe, "C ZwClose", ZwClose(key));
    return STATUS_SUCCESS;
}

typedef struct {
    ULONG Calls;
    BOOLEAN Match;
} QUERY_RESULT;

typedef struct {
    BOOLEAN Missing;
    ULONG Calls;
} EXPANSION_RESULT;

static WCHAR expValue[] = L"%SystemRoot%\\x";
static WCHAR expNoneValue[] = L"%WkHvNoSuchVar%y";

static NTSTATUS NTAPI expandRoutine(PWSTR valueName, ULONG type, PVOID data, ULONG length,
                                   PVOID context, PVOID entryContext)
{
    PROBE *probe = context;
    EXPANSION_RESULT *result = entryContext;
    PCWSTR text = data;
    ULONG chars = length / sizeof(WCHAR), i = 0;
    char ascii[260];
    BOOLEAN literal = length == sizeof(expNoneValue);
    BOOLEAN percent = FALSE, terminated;

    (void)valueName;
    ++result->Calls;
    if (text) {
        while (i < chars && text[i]) {
            WCHAR ch = text[i];
            if (ch == L'%') percent = TRUE;
            if (literal && ch != expNoneValue[i]) literal = FALSE;
            if (i < sizeof(ascii) - 1) ascii[i] = ch >= ' ' && ch <= '~' ? (char)ch : '?';
            ++i;
        }
    }
    ascii[i < sizeof(ascii) - 1 ? i : sizeof(ascii) - 1] = 0;
    PRINT("WKHVPROBE: B %s delivered \"%s\"%s\n", result->Missing ? "ExpNone" : "Exp", ascii,
          i >= sizeof(ascii) ? " (truncated)" : "");
    terminated = text && i < chars && length == (i + 1) * sizeof(WCHAR);
    if (result->Missing) {
        check(probe, "B ExpNone type REG_SZ", type == REG_SZ);
        check(probe, "B ExpNone kept literal", terminated && literal && i == sizeof(expNoneValue) / sizeof(WCHAR) - 1);
    } else {
        check(probe, "B Exp type REG_SZ", type == REG_SZ);
        check(probe, "B Exp expanded with suffix", terminated && !percent && i > 3 &&
              text[i - 2] == L'\\' && text[i - 1] == L'x');
    }
    return STATUS_SUCCESS;
}

static VOID probeExpansion(PROBE *probe, PREGISTRYKEY key)
{
    UNICODE_STRING name, noneName;
    RTL_QUERY_REGISTRY_TABLE table[3];
    EXPANSION_RESULT exp = { FALSE, 0 }, none = { TRUE, 0 };

    RtlInitUnicodeString(&name, L"Exp");
    RtlInitUnicodeString(&noneName, L"ExpNone");
    checkStatus(probe, "B SetValueKey Exp", key->lpVtbl->SetValueKey(key, &name, REG_EXPAND_SZ, expValue, sizeof(expValue)));
    checkStatus(probe, "B SetValueKey ExpNone",
                key->lpVtbl->SetValueKey(key, &noneName, REG_EXPAND_SZ, expNoneValue, sizeof(expNoneValue)));

    RtlZeroMemory(table, sizeof(table));
    table[0].QueryRoutine = table[1].QueryRoutine = expandRoutine;
    table[0].Flags = table[1].Flags = RTL_QUERY_REGISTRY_REQUIRED;
    table[0].Name = name.Buffer;
    table[0].EntryContext = &exp;
    table[1].Name = noneName.Buffer;
    table[1].EntryContext = &none;
    checkStatus(probe, "B query expand strings", key->lpVtbl->QueryRegistryValues(key, table, probe));
    check(probe, "B Exp called back once", exp.Calls == 1);
    check(probe, "B ExpNone called back once", none.Calls == 1);
}

static NTSTATUS NTAPI noValueRoutine(PWSTR valueName, ULONG type, PVOID data, ULONG length,
                                    PVOID context, PVOID entryContext)
{
    QUERY_RESULT *result = context;
    (void)type;
    (void)data;
    (void)length;
    (void)entryContext;
    ++result->Calls;
    result->Match = valueName == NULL;
    return STATUS_SUCCESS;
}

static VOID probeNoValue(PROBE *probe, PREGISTRYKEY key, PCSTR query, PCSTR called, PCSTR unnamed)
{
    RTL_QUERY_REGISTRY_TABLE table[2];
    QUERY_RESULT result = {0};

    RtlZeroMemory(table, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_NOVALUE;
    table[0].QueryRoutine = noValueRoutine;
    checkStatus(probe, query, key->lpVtbl->QueryRegistryValues(key, table, &result));
    check(probe, called, result.Calls == 1);
    check(probe, unnamed, result.Match);
}

static VOID probeDeletedNoValue(PROBE *probe, PREGISTRYKEY key)
{
    UNICODE_STRING name;
    PREGISTRYKEY del;
    ULONG disposition = 0;
    NTSTATUS status;

    RtlInitUnicodeString(&name, L"Del");
    status = key->lpVtbl->NewSubKey(key, &del, NULL, KEY_ALL_ACCESS, &name, REG_OPTION_VOLATILE, &disposition);
    checkCreate(probe, "B NewSubKey Del", "B Del REG_CREATED_NEW_KEY", status, disposition);
    if (!NT_SUCCESS(status)) return;

    if (disposition == REG_CREATED_NEW_KEY) {
        status = del->lpVtbl->DeleteKey(del);
        checkStatus(probe, "B Del DeleteKey", status);
        if (NT_SUCCESS(status))
            probeNoValue(probe, del, "B deleted Del query NOVALUE", "B deleted Del NOVALUE called back once",
                         "B deleted Del NOVALUE has NULL name");
    }
    del->lpVtbl->Release(del);
}

static NTSTATUS NTAPI subkeyRoutine(PWSTR valueName, ULONG type, PVOID data, ULONG length,
                                   PVOID context, PVOID entryContext)
{
    QUERY_RESULT *result = context;
    (void)valueName;
    (void)entryContext;
    ++result->Calls;
    result->Match = isDword(type, length, data, 2);
    return STATUS_SUCCESS;
}

static VOID probeSubkey(PROBE *probe, PREGISTRYKEY key, PUNICODE_STRING subName, PUNICODE_STRING valueName)
{
    RTL_QUERY_REGISTRY_TABLE table[3];
    QUERY_RESULT result = {0};
    ULONG parentValue = 3, originalValue = 2;

    /* Both keys started with Probe=2. Make a missed switch visible. */
    checkStatus(probe, "B set parent Probe=3",
                key->lpVtbl->SetValueKey(key, valueName, REG_DWORD, &parentValue, sizeof(parentValue)));
    RtlZeroMemory(table, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_SUBKEY;
    table[0].Name = subName->Buffer;
    table[1].QueryRoutine = subkeyRoutine;
    table[1].Flags = RTL_QUERY_REGISTRY_REQUIRED;
    table[1].Name = valueName->Buffer;
    checkStatus(probe, "B query SUBKEY Sub", key->lpVtbl->QueryRegistryValues(key, table, &result));
    check(probe, "B Sub called back once", result.Calls == 1);
    check(probe, "B Sub read Probe=2", result.Match);
    checkStatus(probe, "B restore parent Probe=2",
                key->lpVtbl->SetValueKey(key, valueName, REG_DWORD, &originalValue, sizeof(originalValue)));
}

static VOID probePortCls(PROBE *probe, PUNICODE_STRING valueName)
{
    OBJECT_ATTRIBUTES attrs;
    UNICODE_STRING name, subName;
    PREGISTRYKEY key, sub;
    ULONG disposition = 0, value = 2, bytes;
    ULONG basic[32];
    PROBE_VALUE result;
    RTL_QUERY_REGISTRY_TABLE table[2];
    NTSTATUS status;

    attributes(&attrs, &name, SERVICES L"WkHvProbeB");
    status = PcNewRegistryKey(&key, NULL, GeneralRegistryKey, KEY_ALL_ACCESS, NULL, NULL,
                             &attrs, REG_OPTION_VOLATILE, &disposition);
    checkCreate(probe, "B PcNewRegistryKey", "B REG_CREATED_NEW_KEY", status, disposition);
    if (!NT_SUCCESS(status)) return;

    checkStatus(probe, "B SetValueKey", key->lpVtbl->SetValueKey(key, valueName, REG_DWORD, &value, sizeof(value)));
    status = key->lpVtbl->QueryValueKey(key, valueName, KeyValuePartialInformation, &result, sizeof(result), &bytes);
    checkStatus(probe, "B QueryValueKey", status);
    check(probe, "B read back Probe=2", NT_SUCCESS(status) && bytes >= sizeof(result.Buffer) &&
          isDword(result.Info.Type, result.Info.DataLength, result.Info.Data, value));
    checkStatus(probe, "B QueryKey KeyBasicInformation",
                key->lpVtbl->QueryKey(key, KeyBasicInformation, basic, sizeof(basic), &bytes));

    RtlInitUnicodeString(&subName, L"Sub");
    disposition = 0;
    status = key->lpVtbl->NewSubKey(key, &sub, NULL, KEY_ALL_ACCESS, &subName, REG_OPTION_NON_VOLATILE, &disposition);
    checkCreate(probe, "B NewSubKey Sub", "B Sub REG_CREATED_NEW_KEY", status, disposition);
    if (NT_SUCCESS(status)) {
        checkStatus(probe, "B Sub SetValueKey", sub->lpVtbl->SetValueKey(sub, valueName, REG_DWORD, &value, sizeof(value)));
        sub->lpVtbl->Release(sub);
    }

    RtlZeroMemory(table, sizeof(table));
    table[0].QueryRoutine = queryRoutine;
    table[0].Flags = RTL_QUERY_REGISTRY_REQUIRED;
    table[0].Name = valueName->Buffer;
    checkStatus(probe, "B QueryRegistryValues", key->lpVtbl->QueryRegistryValues(key, table, probe));
    check(probe, "B query called back once", probe->Calls == 1);
    probeExpansion(probe, key);
    probeNoValue(probe, key, "B query NOVALUE", "B NOVALUE called back once", "B NOVALUE has NULL name");
    probeDeletedNoValue(probe, key);
    probeSubkey(probe, key, &subName, valueName);
    key->lpVtbl->Release(key);
}

static VOID runProbe(VOID)
{
    PROBE probe = {0};
    UNICODE_STRING valueName;
    BOOLEAN system;

    probe.Thread = KeGetCurrentThread();
    probe.Process = IoGetCurrentProcess();
    system = probe.Process == PsInitialSystemProcess;
    PRINT("WKHVPROBE: dispatch process is %s\n", system ? "System" : "NOT System");
    check(&probe, "dispatch outside System", !system);
    RtlInitUnicodeString(&valueName, L"Probe");
    probeZw(&probe, &valueName);
    probePortCls(&probe, &valueName);
    PRINT("WKHVPROBE: %u checks, %u failed\n", probe.Checks, probe.Failed);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG bytes = 0;
    (void)device;

    /* Only the command's write starts the probe. An incidental open is harmless. */
    if (stack->MajorFunction == IRP_MJ_WRITE) {
        bytes = stack->Parameters.Write.Length;
        if (bytes && WK_XCHG(&ran, 1) == 0) runProbe();
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = bytes;
    CALL(IofCompleteRequest, VOID (FASTCALL *)(PIRP, CCHAR))(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    NTSTATUS status;
    (void)registry;

    RtlInitUnicodeString(&name, L"\\Device\\WKHVPROBE");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKHVPROBE");
    driver->MajorFunction[IRP_MJ_CREATE] = dispatch;
    driver->MajorFunction[IRP_MJ_WRITE] = dispatch;
    driver->MajorFunction[IRP_MJ_CLEANUP] = dispatch;
    driver->MajorFunction[IRP_MJ_CLOSE] = dispatch;
    status = CALL(IoCreateDevice, NTSTATUS (NTAPI *)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING,
        DEVICE_TYPE, ULONG, BOOLEAN, PDEVICE_OBJECT *))(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    device->Flags |= DO_BUFFERED_IO;
    status = IoCreateSymbolicLink(&link, &name);
    if (!NT_SUCCESS(status)) {
        CALL(IoDeleteDevice, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
        return status;
    }
    /* WDMHOST calls DriverEntry itself, so the I/O manager will not clear this. */
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    PRINT("WKHVPROBE: ready for a write\n");
    return STATUS_SUCCESS;
}
