/* Import rejection probe for the NT host (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkkex_imports.h"

#define CALL(name, type) ((type)_imp__##name)
#define PRINT CALL(DbgPrint, ULONG (__cdecl *)(PCSTR, ...))
#define INFO "WKKE: INFO "
#include "wkke_timer.h"

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG major, minor, build;
    (void)driver; (void)registry;
    ((BOOLEAN (NTAPI *)(PULONG, PULONG, PULONG, PUNICODE_STRING))_imp__PsGetVersion)(&major, &minor, &build, NULL);
    PRINT(
        "WKKE: INFO refuse_loaded NT %u.%u build %u pulse=%p timer=%p synch_irql=%p break_status=%p\n",
        major, minor, build, _imp__KePulseEvent, _imp__KeInitializeTimerEx,
        _imp__KeRaiseIrqlToSynchLevel, _imp__DbgBreakPointWithStatus);
    testTimer("synchtimer", (INIT_TIMER_EX)_imp__KeInitializeTimerEx);
    return STATUS_SUCCESS;
}
