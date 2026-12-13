/* NT boot-start publisher for Windows 2000 through Vista (record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkwdfboot.h"

#ifndef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0x200
#endif

NTSYSAPI NTSTATUS NTAPI ZwDeleteValueKey(HANDLE, PUNICODE_STRING);

#ifdef _WIN64
/* Keep a base relocation in the otherwise position-independent publisher. */
static NTSTATUS (*volatile publishBoot)(PCWSTR *) = WkWdfPublishBoot;
#endif

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    /* The capture belongs to this boot and has no references into this image. */
    (void)driver;
}

static VOID recordResult(HANDLE key, PCWSTR step, NTSTATUS status)
{
    UNICODE_STRING stepName, statusName, data;
    ULONG value = (ULONG)status;

    RtlInitUnicodeString(&stepName, L"BootFailStep");
    RtlInitUnicodeString(&statusName, L"BootFailStatus");
    if (NT_SUCCESS(status)) {
        (void)ZwDeleteValueKey(key, &stepName);
        (void)ZwDeleteValueKey(key, &statusName);
    } else {
        if (!step) step = L"Unknown";
        RtlInitUnicodeString(&data, step);
        (void)ZwSetValueKey(key, &stepName, 0, REG_SZ, data.Buffer, data.Length + sizeof(WCHAR));
        (void)ZwSetValueKey(key, &statusName, 0, REG_DWORD, &value, sizeof(value));
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WK_WDF_BOOT boot;
    OBJECT_ATTRIBUTES attributes;
    UNICODE_STRING name;
    HANDLE key;
    ULONG entered = 1;
    PCWSTR step = L"Unknown";
    NTSTATUS openStatus = STATUS_INVALID_PARAMETER;
    NTSTATUS status;

    if (path && path->Length) {
        InitializeObjectAttributes(&attributes, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                                   NULL, NULL);
        openStatus = ZwOpenKey(&key, KEY_SET_VALUE, &attributes);
        if (NT_SUCCESS(openStatus)) {
            RtlInitUnicodeString(&name, L"BootEntry");
            (void)ZwSetValueKey(key, &name, 0, REG_DWORD, &entered, sizeof(entered));
        }
    }
    DbgPrint("WkWdfBoot: DriverEntry\n");
#ifdef _WIN64
    status = publishBoot(&step);
#else
    status = WkWdfPublishBoot(&step);
#endif
    if (NT_SUCCESS(openStatus)) {
        recordResult(key, step, status);
        ZwClose(key);
    }
    if (NT_SUCCESS(status) && NT_SUCCESS(WkWdfReadBoot(&boot)) && boot.Route != WK_WDF_OWN)
        driver->DriverUnload = unload;
    return status;
}
