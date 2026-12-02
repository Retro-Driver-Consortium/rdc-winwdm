/* Check normal reinitialization after a hosted or native DriverEntry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef VOID (NTAPI *REINIT)(PDRIVER_OBJECT, PVOID, ULONG);
extern VOID (NTAPI *_imp__IoRegisterDriverReinitialization)(PDRIVER_OBJECT, REINIT, PVOID);

static ULONG phase, failures;
static PDRIVER_OBJECT owner;

static VOID NTAPI reinitialize(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    if (driver != owner || context != &phase || count != phase)
        ++failures;
    if (phase == 1) {
        phase = 2;
        _imp__IoRegisterDriverReinitialization(driver, reinitialize, context);
    } else {
        DbgPrint("WWXPREN: failures=%lu\r\n", failures);
        phase = 3;
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)registry;
    owner = driver;
    _imp__IoRegisterDriverReinitialization(driver, reinitialize, &phase);
    phase = 1;
    return STATUS_SUCCESS;
}
