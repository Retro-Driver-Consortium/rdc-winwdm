/* Boot callback ordering for a boot-start guest fixture.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef VOID (NTAPI *REINIT)(PDRIVER_OBJECT, PVOID, ULONG);
extern VOID (NTAPI *_imp__IoRegisterBootDriverReinitialization)(PDRIVER_OBJECT, REINIT, PVOID);
extern VOID (NTAPI *_imp__IoRegisterDriverReinitialization)(PDRIVER_OBJECT, REINIT, PVOID);

static ULONG phase, bootCount, failures;
static PDRIVER_OBJECT owner;

static VOID NTAPI normal(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    if (driver != owner || context != &phase || phase != 2 || count <= bootCount)
        ++failures;
    phase = 3;
    DbgPrint("WWXPBST: failures=%lu\r\n", failures);
}

static VOID NTAPI boot(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    if (driver != owner || context != &phase || phase != 1 || count != 1)
        ++failures;
    bootCount = count;
    phase = 2;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)registry;
    owner = driver;
    _imp__IoRegisterBootDriverReinitialization(driver, boot, &phase);
    _imp__IoRegisterDriverReinitialization(driver, normal, &phase);
    phase = 1;
    return STATUS_SUCCESS;
}
