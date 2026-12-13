/* Windows 98 family guest probe: KeEnterCriticalRegion and KeLeaveCriticalRegion nesting and IRQL only.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9CRITFE"
#include "wwxpe9.h"

extern VOID (NTAPI *_imp__KeEnterCriticalRegion)(VOID);
extern VOID (NTAPI *_imp__KeLeaveCriticalRegion)(VOID);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    KIRQL initial;

    (void)driver;
    (void)registry;
    BEGIN();
    initial = KeGetCurrentIrql();
    LOG("irql start", initial);
    _imp__KeEnterCriticalRegion();
    _imp__KeEnterCriticalRegion();
    LOG("irql nested", KeGetCurrentIrql());
    CHECK(KeGetCurrentIrql() == APC_LEVEL);
    _imp__KeLeaveCriticalRegion();
    LOG("irql after first leave", KeGetCurrentIrql());
    CHECK(KeGetCurrentIrql() == APC_LEVEL);
    _imp__KeLeaveCriticalRegion();
    LOG("irql after", KeGetCurrentIrql());
    CHECK(KeGetCurrentIrql() == initial);
    FINISH();
}
