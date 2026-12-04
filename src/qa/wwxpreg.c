/* Named registry key creation, probe-owned cleanup and missing-key status.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__RtlCheckRegistryKey)(ULONG, PCWSTR);
extern NTSTATUS (NTAPI *_imp__RtlCreateRegistryKey)(ULONG, PCWSTR);
NTSYSAPI NTSTATUS NTAPI ZwDeleteKey(HANDLE);

static WCHAR path[] = L"\\Registry\\Machine\\Software\\WkXpStep9Probe";

static BOOLEAN missing(NTSTATUS status)
{
    return status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNICODE_STRING name = { sizeof(path) - sizeof(WCHAR), sizeof(path), path };
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!missing(_imp__RtlCheckRegistryKey(RTL_REGISTRY_ABSOLUTE, path))) ++failures;
    else if (_imp__RtlCreateRegistryKey(RTL_REGISTRY_ABSOLUTE, path) != STATUS_SUCCESS) ++failures;
    else {
        if (_imp__RtlCheckRegistryKey(RTL_REGISTRY_ABSOLUTE, path) != STATUS_SUCCESS) ++failures;
        if (!NT_SUCCESS(ZwOpenKey(&key, DELETE, &attributes))) ++failures;
        else {
            if (!NT_SUCCESS(ZwDeleteKey(key))) ++failures;
            if (!NT_SUCCESS(ZwClose(key))) ++failures;
        }
        if (!missing(_imp__RtlCheckRegistryKey(RTL_REGISTRY_ABSOLUTE, path))) ++failures;
    }
    DbgPrint("WWXPREG: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
