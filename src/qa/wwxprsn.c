/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

/* XP-only imports are referenced but never called. Binding either as part
 * of this image still requires the loader to resolve them both. */
extern PVOID volatile _imp__KeRegisterBugCheckReasonCallback;
extern PVOID volatile _imp__KeDeregisterBugCheckReasonCallback;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID registration = _imp__KeRegisterBugCheckReasonCallback;
    PVOID removal = _imp__KeDeregisterBugCheckReasonCallback;
    (void)driver;
    (void)registry;
    DbgPrint("WWXPRSN: failures=%lu\r\n", (ULONG)(registration != NULL || removal != NULL));
    return STATUS_UNSUCCESSFUL;
}
