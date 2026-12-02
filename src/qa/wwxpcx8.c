/* Guest probe for record 0063's CPU-qualified compare-exchange.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

/* XP DDK ntddk.h:6864-6871. Use the actual fastcall type with a
 * named COFF import slot, as in wwxplock.c. */
typedef LONGLONG (FASTCALL *COMPARE64)(
    volatile LONGLONG *destination, PLONGLONG exchange, PLONGLONG comparand);
extern COMPARE64 _imp__ExfInterlockedCompareExchange64;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    LONGLONG compare = 0x1234567811223344i64;
    LONGLONG exchange = 0x4433221187654321i64;
    UCHAR storage[sizeof(LONGLONG) + 7];
    volatile LONGLONG *destination =
        (volatile LONGLONG *)(((ULONG_PTR)storage + 7) & ~(ULONG_PTR)7);
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    *destination = compare;
    if (_imp__ExfInterlockedCompareExchange64(destination, &exchange, &compare) != compare ||
        *destination != exchange)
        ++failures;
    if (_imp__ExfInterlockedCompareExchange64(destination, &compare, &compare) != exchange ||
        *destination != exchange)
        ++failures;
    DbgPrint("WWXPCX8: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
