/* Windows 98 family guest probe: mutex wait and state lookup.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9MTXLK"
#include "wwxpe9.h"

extern PVOID (NTAPI *_imp__MmGetSystemRoutineAddress)(PUNICODE_STRING);

typedef NTSTATUS (NTAPI *WAIT)(PVOID, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);

static NTSTATUS Poll(WAIT wait)
{
    KMUTEX mutex;
    LARGE_INTEGER zero;
    NTSTATUS status;

    zero.QuadPart = 0;
    KeInitializeMutex(&mutex, 0);
    status = wait(&mutex, Executive, KernelMode, FALSE, &zero);
    if (status == STATUS_SUCCESS)
        KeReleaseMutex(&mutex, FALSE);
    return status;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNICODE_STRING name;
    WAIT alias, nativeWait;
    NTSTATUS aliasStatus, nativeStatus;

    (void)driver;
    (void)registry;
    BEGIN();
    RtlInitUnicodeString(&name, L"KeReadStateMutex");
    CHECK(_imp__MmGetSystemRoutineAddress(&name) == NULL);
    RtlInitUnicodeString(&name, L"KeWaitForMutexObject");
    alias = (WAIT)_imp__MmGetSystemRoutineAddress(&name);
    CHECK(alias != NULL);
    RtlInitUnicodeString(&name, L"KeWaitForSingleObject");
    nativeWait = (WAIT)_imp__MmGetSystemRoutineAddress(&name);
    CHECK(nativeWait == KeWaitForSingleObject);
    if (alias && nativeWait) {
        aliasStatus = Poll(alias);
        nativeStatus = Poll(nativeWait);
        LOG("alias status", aliasStatus);
        LOG("native status", nativeStatus);
        CHECK(aliasStatus == nativeStatus && nativeStatus == STATUS_SUCCESS);
    }
    FINISH();
}
