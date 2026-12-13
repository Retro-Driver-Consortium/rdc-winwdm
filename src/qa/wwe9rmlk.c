/* Windows 98 family guest probe: IoInitializeRemoveLockEx, IoAcquireRemoveLockEx and IoReleaseRemoveLockEx.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9RMLK"
#include "wwxpe9.h"

extern VOID (NTAPI *_imp__IoInitializeRemoveLockEx)(PIO_REMOVE_LOCK, ULONG, ULONG, ULONG, ULONG);
extern NTSTATUS (NTAPI *_imp__IoAcquireRemoveLockEx)(PIO_REMOVE_LOCK, PVOID, PCSTR, ULONG, ULONG);
extern VOID (NTAPI *_imp__IoReleaseRemoveLockEx)(PIO_REMOVE_LOCK, PVOID, ULONG);

static void Exercise(ULONG size)
{
    struct {
        ULONGLONG before;
        IO_REMOVE_LOCK_COMMON_BLOCK common;
        IO_REMOVE_LOCK_DBG_BLOCK debug;
        ULONG after;
    } storage;
    PIO_REMOVE_LOCK lock = (PIO_REMOVE_LOCK)&storage.common;
    ULONG first, second;
    NTSTATUS a, b;
    PUCHAR guard = (PUCHAR)lock + size;

    RtlFillMemory(&storage, sizeof(storage), 0x5a);
    _imp__IoInitializeRemoveLockEx(lock, 'me9W', 2, 5, size);
    CHECK(!storage.common.Removed && storage.common.IoCount == 1 &&
          storage.common.RemoveEvent.Header.SignalState == 0);
    if (size == 88) {
        LOG("debug signature", storage.debug.Signature);
        LOG("debug tag", storage.debug.AllocateTag);
        LOG("debug high water", storage.debug.HighWatermark);
        LOG("debug timeout low word", storage.debug.MaxLockedTicks);
    }
    a = _imp__IoAcquireRemoveLockEx(lock, &first, "wwe9rmlk", 1, size);
    b = _imp__IoAcquireRemoveLockEx(lock, &second, "wwe9rmlk", 2, size);
    CHECK(a == STATUS_SUCCESS && b == STATUS_SUCCESS && storage.common.IoCount == 3);
    if (NT_SUCCESS(b)) {
        _imp__IoReleaseRemoveLockEx(lock, &second, size);
        CHECK(storage.common.IoCount == (NT_SUCCESS(a) ? 2 : 1));
    }
    if (NT_SUCCESS(a))
        _imp__IoReleaseRemoveLockEx(lock, &first, size);
    CHECK(storage.common.IoCount == 1 && storage.common.RemoveEvent.Header.SignalState == 0);
    storage.common.Removed = TRUE;
    a = _imp__IoAcquireRemoveLockEx(lock, &first, "wwe9rmlk", 3, size);
    CHECK(a == STATUS_DELETE_PENDING && storage.common.IoCount == 1);
    if (NT_SUCCESS(a))
        _imp__IoReleaseRemoveLockEx(lock, &first, size);
    CHECK(storage.before == 0x5a5a5a5a5a5a5a5aui64 && guard[0] == 0x5a && guard[3] == 0x5a);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    Exercise(24);
    Exercise(88);
    FINISH();
}

