/* Native boot capture and owner interface (design record 0101).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFBOOT_H
#define WINWDM_WKWDFBOOT_H
#include "../include/wkwdfroute.h"
#include "../include/wkwdfldr.h"

#define WK_WDF_BOOT_KEY WK_WDFLDR_ROOT L"\\Boot"
#define WK_WDF_DECISION_KEY WK_WDF_BOOT_KEY L"\\Decision"
#define WK_WDF_BOOT_SERVICE WK_WDFLDR_SERVICES L"WkWdfBoot"
#define WK_WDF_OWNER_SERVICE WK_WDFLDR_SERVICES L"WkWdfH"
#define WK_WDF_OWNER_DEVICE L"\\Device\\WkWdfH"
#define IOCTL_WK_WDFH_QUERY_V1 0x80002000UL

typedef struct {
    ULONG Size;
    ULONG Version;
    NTSTATUS (NTAPI *ResolveWdfLdrExport)(PCSTR Name, PVOID *Address);
} WK_WDFH_V1;

typedef struct {
    int Route;
    WCHAR Build[WK_WDF_BUILD_CHARS];
} WK_WDF_BOOT;

NTSTATUS WkWdfOpenKey(HANDLE parent, PCWSTR name, ACCESS_MASK access, PHANDLE key);
NTSTATUS WkWdfCreateKey(HANDLE parent, PCWSTR name, ULONG options, PHANDLE key, PULONG disposition);
NTSTATUS WkWdfReadValue(HANDLE key, PCWSTR name, ULONG type, PVOID buffer, ULONG capacity,
                        PULONG bytes);
NTSTATUS WkWdfReadRoute(HANDLE key, PCWSTR name, BOOLEAN allowOff, int *route);
NTSTATUS WkWdfReadKitRoot(HANDLE key, PWSTR path, ULONG capacity);
NTSTATUS WkWdfSetRoute(HANDLE key, PCWSTR name, int route);
VOID WkWdfRecordStatus(HANDLE key, PCWSTR step, NTSTATUS status);
VOID WkWdfRecordDecisionStatus(HANDLE key, PCWSTR step, NTSTATUS status);
NTSTATUS WkWdfWaitReady(HANDLE key);
NTSTATUS WkWdfReadBoot(WK_WDF_BOOT *boot);
NTSTATUS WkWdfOpenBuild(HANDLE root, PCWSTR build, PHANDLE key);
NTSTATUS WkWdfPublishBoot(PCWSTR *failureStep);
#endif
