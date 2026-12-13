/* Windows 98 family guest probe: KeGetRecommendedSharedDataAlignment.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9ALIGN"
#include "wwxpe9.h"

extern ULONG (NTAPI *_imp__KeGetRecommendedSharedDataAlignment)(VOID);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG size, raised;
    KIRQL old;

    (void)driver;
    (void)registry;
    BEGIN();
    size = _imp__KeGetRecommendedSharedDataAlignment();
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    raised = _imp__KeGetRecommendedSharedDataAlignment();
    KeLowerIrql(old);
    LOG("alignment", size);
    CHECK(size >= 64 && (size & (size - 1)) == 0);
    CHECK(raised == size && KeGetCurrentIrql() == old);
    FINISH();
}

