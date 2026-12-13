/* Shared native adopted-driver route election (record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkwdfclient.h"

NTSYSAPI NTSTATUS NTAPI ZwLoadDriver(PUNICODE_STRING);

#if defined(_WIN64) && defined(_MSC_VER)
C_ASSERT(sizeof(WK_WDFH_V1) == 16 && FIELD_OFFSET(WK_WDFH_V1, ResolveWdfLdrExport) == 8);
#endif

static NTSTATUS queryOwner(WK_WDFH_V1 *table, PCWSTR *step)
{
    UNICODE_STRING name;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    IO_STATUS_BLOCK result;
    KEVENT event;
    PIRP irp;
    NTSTATUS status;

    RtlZeroMemory(table, sizeof(*table));
    RtlInitUnicodeString(&name, WK_WDF_OWNER_SERVICE);
    *step = L"LoadOwner";
    status = ZwLoadDriver(&name);
    if (!NT_SUCCESS(status) && status != STATUS_IMAGE_ALREADY_LOADED) return status;
    RtlInitUnicodeString(&name, WK_WDF_OWNER_DEVICE);
    *step = L"OpenOwnerDevice";
    status = IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &device);
    if (!NT_SUCCESS(status)) return status;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    *step = L"AllocateOwnerRequest";
    irp = IoBuildDeviceIoControlRequest(IOCTL_WK_WDFH_QUERY_V1, device, NULL, 0,
                                         table, sizeof(*table), TRUE, &event, &result);
    if (!irp) {
        status = STATUS_INSUFFICIENT_RESOURCES;
    } else {
        *step = L"QueryOwnerTable";
        status = IoCallDriver(device, irp);
        if (status == STATUS_PENDING) {
            KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
            status = result.Status;
        }
        if (NT_SUCCESS(status) && (result.Information != sizeof(*table) ||
            table->Size != sizeof(*table) || table->Version != 1 || !table->ResolveWdfLdrExport))
            status = STATUS_INVALID_PARAMETER;
    }
    ObDereferenceObject(file);
    return status;
}

#ifdef _WIN64
static BOOLEAN keyAbsent(NTSTATUS status)
{
    return status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND;
}

static NTSTATUS readAdoptedBoot(WK_WDF_BOOT *boot)
{
    HANDLE key;
    NTSTATUS status = WkWdfOpenKey(NULL, WK_WDF_BOOT_KEY, KEY_READ, &key);
    if (keyAbsent(status)) {
        /* Legacy amd64 installations did not have a boot publisher. Once
         * it is installed, a missing or incomplete capture is an error. */
        status = WkWdfOpenKey(NULL, WK_WDF_BOOT_SERVICE, KEY_READ, &key);
        if (keyAbsent(status)) {
            boot->Route = WK_WDF_MICROSOFT;
            return STATUS_SUCCESS;
        }
    }
    if (!NT_SUCCESS(status)) return status;
    ZwClose(key);
    return WkWdfReadBoot(boot);
}
#endif

VOID WkWdfLogDecision(PCWSTR step, NTSTATUS status)
{
    HANDLE key;

    DbgPrint("WkWdf: %ws: 0x%08lx\n", step, (ULONG)status);
    /* Creating Decision here would take the first binder's election slot. */
    if (NT_SUCCESS(WkWdfOpenKey(NULL, WK_WDF_DECISION_KEY, KEY_SET_VALUE, &key))) {
        WkWdfRecordStatus(key, step, status);
        ZwClose(key);
    } else if (NT_SUCCESS(WkWdfOpenKey(NULL, WK_WDF_BOOT_KEY, KEY_SET_VALUE, &key))) {
        WkWdfRecordDecisionStatus(key, step, status);
        ZwClose(key);
    }
}

NTSTATUS WkWdfChoosePair(int *pair, WK_WDFH_V1 *table)
{
    WK_WDF_BOOT boot;
    HANDLE parent, key, ready;
    ULONG disposition;
    PCWSTR step = L"ReadBoot";
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
#ifdef _WIN64
    status = readAdoptedBoot(&boot);
#else
    status = WkWdfReadBoot(&boot);
#endif
    if (!NT_SUCCESS(status)) goto failed;
    *pair = boot.Route;
    if (*pair == WK_WDF_OFF) {
        step = L"RouteOff";
        status = STATUS_DEVICE_NOT_READY;
        goto failed;
    }
    if (*pair == WK_WDF_MICROSOFT) return STATUS_SUCCESS;
    step = L"OpenDecisionParent";
    status = WkWdfOpenKey(NULL, WK_WDF_BOOT_KEY, KEY_CREATE_SUB_KEY, &parent);
    if (!NT_SUCCESS(status)) goto failed;
    step = L"CreateDecision";
    status = WkWdfCreateKey(parent, L"Decision", REG_OPTION_VOLATILE, &key, &disposition);
    ZwClose(parent);
    if (!NT_SUCCESS(status)) goto failed;
    if (disposition == REG_CREATED_NEW_KEY) {
        status = queryOwner(table, &step);
        *pair = NT_SUCCESS(status) ? WK_WDF_OWN : WK_WDF_MICROSOFT;
        if (!NT_SUCCESS(status)) WkWdfLogDecision(step, status);
        step = L"WritePair";
        status = WkWdfSetRoute(key, L"Pair", *pair);
        if (NT_SUCCESS(status)) {
            step = L"CreateDecisionReady";
            status = WkWdfCreateKey(key, L"Ready", REG_OPTION_VOLATILE, &ready, &disposition);
            if (NT_SUCCESS(status)) ZwClose(ready);
        }
    } else {
        step = L"WaitDecisionReady";
        status = WkWdfWaitReady(key);
        if (NT_SUCCESS(status)) {
            step = L"ReadPair";
            status = WkWdfReadRoute(key, L"Pair", FALSE, pair);
        }
        if (NT_SUCCESS(status) && *pair == WK_WDF_OWN) status = queryOwner(table, &step);
    }
    ZwClose(key);
failed:
    if (!NT_SUCCESS(status)) WkWdfLogDecision(step, status);
    return status;
}

BOOLEAN WkWdfMicrosoftLibrary(PUNICODE_STRING path)
{
    UNICODE_STRING expected, leaf;
    USHORT first, chars = path->Length / sizeof(WCHAR);
    first = chars;
    while (first && path->Buffer[first - 1] != L'\\') --first;
    leaf.Buffer = path->Buffer + first;
    leaf.MaximumLength = leaf.Length = (chars - first) * sizeof(WCHAR);
    RtlInitUnicodeString(&expected, L"Wdf01000");
    return RtlEqualUnicodeString(&leaf, &expected, TRUE);
}
