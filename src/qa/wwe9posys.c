/* Windows 98 family guest probe: PoRegisterSystemState and PoUnregisterSystemState.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9POSYS"
#include "wwxpe9.h"

extern PVOID (NTAPI *_imp__PoRegisterSystemState)(PVOID, EXECUTION_STATE);
extern VOID (NTAPI *_imp__PoUnregisterSystemState)(PVOID);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    PVOID first, second;
    (void)driver;
    (void)registry;
    BEGIN();
    LOG("first system registration, before", 1);
    first = _imp__PoRegisterSystemState(NULL, ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    second = _imp__PoRegisterSystemState(NULL, ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
    CHECK(first != NULL && second != NULL && first != second);
    if (first)
        CHECK(_imp__PoRegisterSystemState(first, ES_CONTINUOUS | ES_DISPLAY_REQUIRED) == first);
    if (second)
        CHECK(_imp__PoRegisterSystemState(second, ES_SYSTEM_REQUIRED) == second);
    if (second && second != first)
        _imp__PoUnregisterSystemState(second);
    if (first)
        _imp__PoUnregisterSystemState(first);
    LOG("all driver registrations released", 1);
    FINISH();
}

