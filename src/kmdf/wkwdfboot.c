/* Native KMDF boot capture, design record 0101, section 11 step 9.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkwdfboot.h"

#ifndef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0x200
#endif
#ifdef WK_WDF_LEGACY_NT
#undef OBJ_KERNEL_HANDLE
#define OBJ_KERNEL_HANDLE 0 /* WDMHOST publishes and reads these keys at startup in System. */
#endif

NTSTATUS WkWdfOpenKey(HANDLE parent, PCWSTR name, ACCESS_MASK access, PHANDLE key)
{
    UNICODE_STRING text;
    OBJECT_ATTRIBUTES attributes;
    RtlInitUnicodeString(&text, name);
    InitializeObjectAttributes(&attributes, &text, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               parent, NULL);
    return ZwOpenKey(key, access, &attributes);
}

NTSTATUS WkWdfCreateKey(HANDLE parent, PCWSTR name, ULONG options, PHANDLE key, PULONG disposition)
{
    UNICODE_STRING text;
    OBJECT_ATTRIBUTES attributes;
    RtlInitUnicodeString(&text, name);
    InitializeObjectAttributes(&attributes, &text, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE,
                               parent, NULL);
    return ZwCreateKey(key, KEY_READ | KEY_WRITE, &attributes, 0, NULL, options, disposition);
}

NTSTATUS WkWdfReadValue(HANDLE key, PCWSTR name, ULONG type, PVOID buffer, ULONG capacity,
                        PULONG bytes)
{
    /* Align the DDK's partial-information header without allocating from pool. */
    ULONG storage[140];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PVOID)storage;
    ULONG needed, header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    UNICODE_STRING text;
    NTSTATUS status;
    RtlInitUnicodeString(&text, name);
    if (capacity > sizeof(storage) - header) return STATUS_INVALID_PARAMETER;
    status = ZwQueryValueKey(key, &text, KeyValuePartialInformation, value,
                             header + capacity, &needed);
    if (status == STATUS_BUFFER_TOO_SMALL || status == STATUS_BUFFER_OVERFLOW)
        return STATUS_INVALID_PARAMETER;
    if (!NT_SUCCESS(status)) return status;
    if (needed < header || value->Type != type || value->DataLength > capacity ||
        value->DataLength > needed - header) return STATUS_INVALID_PARAMETER;
    RtlCopyMemory(buffer, value->Data, value->DataLength);
    if (bytes) *bytes = value->DataLength;
    return STATUS_SUCCESS;
}

NTSTATUS WkWdfReadRoute(HANDLE key, PCWSTR name, BOOLEAN allowOff, int *route)
{
    WCHAR text[10];
    ULONG bytes;
    NTSTATUS status = WkWdfReadValue(key, name, REG_SZ, text, sizeof(text), &bytes);
    if (!NT_SUCCESS(status)) return status;
    *route = bytes % sizeof(WCHAR) ? WK_WDF_INVALID :
        WkWdfRouteParse(text, bytes / sizeof(WCHAR), sizeof(WCHAR), allowOff);
    return *route ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

NTSTATUS WkWdfReadKitRoot(HANDLE key, PWSTR path, ULONG capacity)
{
    static const WCHAR dos[] = L"\\??\\";
    static const WCHAR system[] = L"\\SystemRoot\\";
    static const WCHAR volume[] = L"\\Device\\HarddiskVolume";
    ULONG bytes, chars, i;
    NTSTATUS status = WkWdfReadValue(key, L"KitRoot", REG_SZ, path, capacity * sizeof(WCHAR), &bytes);
    if (!NT_SUCCESS(status)) return status;
    if (!bytes || bytes % sizeof(WCHAR)) return STATUS_INVALID_PARAMETER;
    chars = bytes / sizeof(WCHAR) - 1;
    if (!chars || path[chars]) return STATUS_INVALID_PARAMETER;
    for (i = 0; i < chars; ++i)
        if (path[i] < 32 || path[i] == L'/') return STATUS_INVALID_PARAMETER;
    if (chars >= 7 && RtlCompareMemory(path, dos, sizeof(dos) - sizeof(WCHAR)) ==
        sizeof(dos) - sizeof(WCHAR) &&
        ((path[4] >= L'A' && path[4] <= L'Z') || (path[4] >= L'a' && path[4] <= L'z')) &&
        path[5] == L':' && path[6] == L'\\') return STATUS_SUCCESS;
    if (chars >= 12 && RtlCompareMemory(path, system, sizeof(system) - sizeof(WCHAR)) ==
        sizeof(system) - sizeof(WCHAR)) return STATUS_SUCCESS;
    i = sizeof(volume) / sizeof(WCHAR) - 1;
    if (chars > i + 1 && RtlCompareMemory(path, volume, sizeof(volume) - sizeof(WCHAR)) ==
        sizeof(volume) - sizeof(WCHAR) && path[i] >= L'0' && path[i] <= L'9') {
        while (path[i] >= L'0' && path[i] <= L'9') ++i;
        if (path[i] == L'\\') return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

static NTSTATUS setString(HANDLE key, PCWSTR name, PCWSTR value)
{
    UNICODE_STRING text, data;
    RtlInitUnicodeString(&text, name);
    RtlInitUnicodeString(&data, value);
    return ZwSetValueKey(key, &text, 0, REG_SZ, data.Buffer, data.Length + sizeof(WCHAR));
}

static VOID recordStatus(HANDLE key, PCWSTR stepName, PCWSTR statusName,
                         PCWSTR step, NTSTATUS status)
{
    UNICODE_STRING name;
    ULONG value = (ULONG)status;

    (void)setString(key, stepName, step);
    RtlInitUnicodeString(&name, statusName);
    (void)ZwSetValueKey(key, &name, 0, REG_DWORD, &value, sizeof(value));
}

VOID WkWdfRecordStatus(HANDLE key, PCWSTR step, NTSTATUS status)
{
    recordStatus(key, L"LastStep", L"LastStatus", step, status);
}

VOID WkWdfRecordDecisionStatus(HANDLE key, PCWSTR step, NTSTATUS status)
{
    recordStatus(key, L"LastDecisionStep", L"LastDecisionStatus", step, status);
}

NTSTATUS WkWdfSetRoute(HANDLE key, PCWSTR name, int route)
{
    return setString(key, name, route == WK_WDF_OWN ? L"own" :
                     route == WK_WDF_MICROSOFT ? L"microsoft" : L"off");
}

static NTSTATUS waitForKey(HANDLE key, PCWSTR name)
{
    HANDLE ready;
    NTSTATUS status;
    unsigned i;
    LARGE_INTEGER delay;
    delay.QuadPart = -1000000;  /* 100 ms */
    for (i = 0; ; ++i) {
        status = WkWdfOpenKey(key, name, KEY_READ, &ready);
        if (NT_SUCCESS(status)) {
            ZwClose(ready);
            return STATUS_SUCCESS;
        }
        if (status != STATUS_OBJECT_NAME_NOT_FOUND && status != STATUS_OBJECT_PATH_NOT_FOUND)
            return status;
        if (i == WK_WDF_WAIT_POLLS) return STATUS_IO_TIMEOUT;
        status = KeDelayExecutionThread(KernelMode, FALSE, &delay);
        if (!NT_SUCCESS(status)) return status;
    }
}

NTSTATUS WkWdfWaitReady(HANDLE key)
{
    return waitForKey(key, L"Ready");
}

static NTSTATUS readBuild(HANDLE key, WCHAR *build)
{
    ULONG bytes;
    NTSTATUS status = WkWdfReadValue(key, L"ActiveBuild", REG_SZ, build,
                                     WK_WDF_BUILD_CHARS * sizeof(WCHAR), &bytes);
    if (!NT_SUCCESS(status)) return status;
    if (bytes % sizeof(WCHAR) || !WkWdfBuildValid(build, bytes / sizeof(WCHAR), sizeof(WCHAR)))
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

NTSTATUS WkWdfReadBoot(WK_WDF_BOOT *boot)
{
    HANDLE key;
    NTSTATUS status = waitForKey(NULL, WK_WDF_BOOT_KEY L"\\Ready");
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfOpenKey(NULL, WK_WDF_BOOT_KEY, KEY_READ, &key);
    if (!NT_SUCCESS(status)) return status;
    boot->Build[0] = 0;
    status = WkWdfReadRoute(key, L"Route", TRUE, &boot->Route);
    if (NT_SUCCESS(status) && boot->Route == WK_WDF_OWN)
        status = readBuild(key, boot->Build);
    ZwClose(key);
    return status;
}

NTSTATUS WkWdfOpenBuild(HANDLE root, PCWSTR build, PHANDLE key)
{
    HANDLE builds;
    NTSTATUS status = WkWdfOpenKey(root, root ? L"Builds" : WK_WDFLDR_ROOT L"\\Builds",
                                  KEY_READ, &builds);
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfOpenKey(builds, build, KEY_READ, key);
    ZwClose(builds);
    return status;
}

#ifdef WK_WDF_PUBLISH_BOOT
NTSYSAPI NTSTATUS NTAPI ZwDeleteValueKey(HANDLE, PUNICODE_STRING);

#ifdef WK_WDF_HOST_ROUTE
#include "../include/wkwdflegacy.h"

/* WDMHOST's publisher, NT 3.1 to 4.0. WKWDFB.SYS (Windows 2000 and later)
 * keeps the code after #else, and with it the released image: no RouteSetBy
 * is ever written there. */
/* The legacy question is the shared predicate of wkwdflegacy.h, which
 * WKWDFX's route write asks too (record 0101, amendment for NT 3.1 to 3.51,
 * "The route WKWDFX writes"). */
static int legacyService(void *context, void *text, unsigned *chars)
{
    NTSTATUS *result = context;
    HANDLE key;
    ULONG bytes;
    NTSTATUS status = WkWdfOpenKey(NULL,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
        KEY_READ, &key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
        return WK_WDF_LEGACY_NONE;
    if (!NT_SUCCESS(status)) {
        *result = status;
        return WK_WDF_LEGACY_FAILED;
    }
    status = WkWdfReadValue(key, L"Service", REG_SZ, text,
                            WK_WDF_LEGACY_SERVICE_CHARS * sizeof(WCHAR), &bytes);
    ZwClose(key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_INVALID_PARAMETER)
        return WK_WDF_LEGACY_NONE;
    if (!NT_SUCCESS(status)) {
        *result = status;
        return WK_WDF_LEGACY_FAILED;
    }
    if (bytes % sizeof(WCHAR)) return WK_WDF_LEGACY_NONE;
    *chars = bytes / sizeof(WCHAR);
    return WK_WDF_LEGACY_FOUND;
}

static int legacyServiceKey(void *context)
{
    NTSTATUS *result = context;
    HANDLE key;
    NTSTATUS status = WkWdfOpenKey(NULL, WK_WDFLDR_SERVICES L"Wdf01000", KEY_READ, &key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
        return WK_WDF_LEGACY_NONE;
    if (!NT_SUCCESS(status)) {
        *result = status;
        return WK_WDF_LEGACY_FAILED;
    }
    ZwClose(key);
    return WK_WDF_LEGACY_FOUND;
}

static NTSTATUS legacyRoute(int *route)
{
    NTSTATUS status = STATUS_SUCCESS;
    WK_WDF_LEGACY_READER reader;
    reader.Context = &status;
    reader.Width = sizeof(WCHAR);
    reader.ReadService = legacyService;
    reader.ServiceKey = legacyServiceKey;
    return WkWdfLegacyRoute(&reader, route) ? STATUS_SUCCESS : status;
}

#else
static NTSTATUS legacyRoute(int *route)
{
    HANDLE key;
    WCHAR service[9];
    ULONG bytes;
    NTSTATUS status = WkWdfOpenKey(NULL,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1",
        KEY_READ, &key);
    *route = WK_WDF_OFF;
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfReadValue(key, L"Service", REG_SZ, service, sizeof(service), &bytes);
    ZwClose(key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_INVALID_PARAMETER)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) return status;
    if (bytes % sizeof(WCHAR) ||
        !WkWdfRouteEqual(service, bytes / sizeof(WCHAR), sizeof(WCHAR), "wdf01000"))
        return STATUS_SUCCESS;
    status = WkWdfOpenKey(NULL, WK_WDFLDR_SERVICES L"Wdf01000", KEY_READ, &key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND)
        return STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) return status;
    ZwClose(key);
    *route = WK_WDF_MICROSOFT;
    return STATUS_SUCCESS;
}
#endif

static NTSTATUS publish(HANDLE root, HANDLE boot, PCWSTR *step)
{
    WK_WDF_BOOT capture;
    HANDLE key;
    ULONG disposition;
    UNICODE_STRING pendingName;
    NTSTATUS status;
    BOOLEAN promote;

    /* HOSTCTL waits for Ready before it takes pending writes. This makes
     * publication the barrier between promotion and command writers. */
    *step = L"ReadPendingRoute";
    status = WkWdfReadRoute(root, L"PendingRoute", FALSE, &capture.Route);
    promote = NT_SUCCESS(status);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        *step = L"ReadRoute";
        status = WkWdfReadRoute(root, L"Route", FALSE, &capture.Route);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
            *step = L"ReadLegacyRoute";
            status = legacyRoute(&capture.Route);
        }
    }
    if (!NT_SUCCESS(status)) return status;
    /* Only the build of the route captured is read: a PendingRoute of
     * microsoft is promoted whatever the build of the own route it
     * replaces, so a missing own registration does not stop it (record
     * 0101, amendment for NT 3.1 to 3.51, "HOSTCTL"). */
    if (capture.Route == WK_WDF_OWN) {
        *step = L"ReadActiveBuild";
        status = readBuild(root, capture.Build);
        if (NT_SUCCESS(status)) {
            *step = L"OpenActiveBuild";
            status = WkWdfOpenBuild(root, capture.Build, &key);
        }
        if (!NT_SUCCESS(status)) return status;
        ZwClose(key);
    }
    if (promote) {
#ifdef WK_WDF_HOST_ROUTE
        /* A promoted selection is the user's: WKWDFX's ownership mark goes
         * first and reaches the disk before the route changes, so an
         * interruption leaves the route unowned, which keeps it ("The
         * route WKWDFX writes"). */
        RtlInitUnicodeString(&pendingName, L"RouteSetBy");
        *step = L"DeleteRouteSetBy";
        status = ZwDeleteValueKey(root, &pendingName);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND) status = STATUS_SUCCESS;
        if (NT_SUCCESS(status)) {
            *step = L"FlushRouteSetBy";
            status = ZwFlushKey(root);
        }
        if (!NT_SUCCESS(status)) return status;
#endif
        *step = L"PromoteRoute";
        status = WkWdfSetRoute(root, L"Route", capture.Route);
        if (NT_SUCCESS(status)) {
            *step = L"FlushPromotedRoute";
            status = ZwFlushKey(root);
        }
        if (!NT_SUCCESS(status)) return status;
        RtlInitUnicodeString(&pendingName, L"PendingRoute");
        *step = L"DeletePendingRoute";
        status = ZwDeleteValueKey(root, &pendingName);
        if (!NT_SUCCESS(status)) return status;
    }
    *step = L"WriteBootRoute";
    status = WkWdfSetRoute(boot, L"Route", capture.Route);
    if (NT_SUCCESS(status) && capture.Route == WK_WDF_OWN) {
        *step = L"WriteBootBuild";
        status = setString(boot, L"ActiveBuild", capture.Build);
    }
    if (!NT_SUCCESS(status)) return status;
    *step = L"CreateReady";
    status = WkWdfCreateKey(boot, L"Ready", REG_OPTION_VOLATILE, &key, &disposition);
    if (NT_SUCCESS(status)) ZwClose(key);
    return status;
}

NTSTATUS WkWdfPublishBoot(PCWSTR *failureStep)
{
    HANDLE root, boot;
    ULONG disposition;
    PCWSTR step = L"OpenControl";
    NTSTATUS status = WkWdfCreateKey(NULL, WK_WDFLDR_ROOT, REG_OPTION_NON_VOLATILE,
                                     &root, &disposition);
    if (NT_SUCCESS(status)) {
        step = L"CreateBoot";
        status = WkWdfCreateKey(root, L"Boot", REG_OPTION_VOLATILE, &boot, &disposition);
        if (NT_SUCCESS(status)) {
            if (disposition == REG_CREATED_NEW_KEY) {
#ifndef WK_WDF_LEGACY_NT
                /* Record progress before consulting the route or build. */
                (void)setString(boot, L"Entered", L"1");
#endif
                status = publish(root, boot, &step);
            } else {
                step = L"WaitBootReady";
                status = WkWdfWaitReady(boot);
            }
            if (!NT_SUCCESS(status)) WkWdfRecordStatus(boot, step, status);
            ZwClose(boot);
        }
        ZwClose(root);
    }
    if (failureStep) *failureStep = NT_SUCCESS(status) ? NULL : step;
    if (!NT_SUCCESS(status))
        DbgPrint("WkWdfBoot: %ws: 0x%08lx\n", step, (ULONG)status);
    return status;
}
#endif
