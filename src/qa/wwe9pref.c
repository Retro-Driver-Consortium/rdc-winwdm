/* Windows 98 family guest probe: RtlPrefetchMemoryNonTemporal.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9PREF"
#include "wwxpe9.h"

extern VOID (__fastcall *_imp__RtlPrefetchMemoryNonTemporal)(PVOID, SIZE_T);
static volatile UCHAR span[513];

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG i;
    KIRQL before;

    (void)driver;
    (void)registry;
    BEGIN();
    for (i = 0; i < sizeof(span); ++i)
        span[i] = (UCHAR)i;
    before = KeGetCurrentIrql();
    LOG("zero-length address", (ULONG)span);
    _imp__RtlPrefetchMemoryNonTemporal((PVOID)span, 0);
    CHECK(KeGetCurrentIrql() == before);
    LOG("multiline address", (ULONG)(span + 1));
    LOG("multiline length", sizeof(span) - 1);
    _imp__RtlPrefetchMemoryNonTemporal((PVOID)(span + 1), sizeof(span) - 1);
    CHECK(KeGetCurrentIrql() == before);
    for (i = 0; i < sizeof(span) && span[i] == (UCHAR)i; ++i) {
    }
    CHECK(i == sizeof(span));
    FINISH();
}

