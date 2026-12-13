/* WWXPFMX: ExTryToAcquireFastMutex through its HAL import against the XP
 * contract (record 0090, section 3.2): a free mutex taken at APC_LEVEL with
 * the count 0, a held one refused with nothing changed, and the system's
 * own ExReleaseFastMutex pairing with the try, the IRQL back as before.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern BOOLEAN (FASTCALL *_imp__ExTryToAcquireFastMutex)(PFAST_MUTEX);
extern VOID (FASTCALL *_imp__ExReleaseFastMutex)(PFAST_MUTEX);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    FAST_MUTEX mutex;
    ULONG failures = 0;
    KIRQL before;
    (void)driver;
    (void)registry;
    ExInitializeFastMutex(&mutex);
    before = KeGetCurrentIrql();
    if (!_imp__ExTryToAcquireFastMutex(&mutex)) ++failures;
    if (KeGetCurrentIrql() != APC_LEVEL) ++failures;
    if (mutex.Count != 0) ++failures;
    if (_imp__ExTryToAcquireFastMutex(&mutex)) {
        ++failures;
        _imp__ExReleaseFastMutex(&mutex);
    }
    if (KeGetCurrentIrql() != APC_LEVEL || mutex.Count != 0) ++failures;
    _imp__ExReleaseFastMutex(&mutex);
    if (KeGetCurrentIrql() != before || mutex.Count != 1) ++failures;
    if (!_imp__ExTryToAcquireFastMutex(&mutex)) ++failures;
    else _imp__ExReleaseFastMutex(&mutex);
    if (KeGetCurrentIrql() != before || mutex.Count != 1) ++failures;
    DbgPrint("WWXPFMX: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
