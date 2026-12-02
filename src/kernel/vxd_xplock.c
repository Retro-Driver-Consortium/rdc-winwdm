/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vxd_host.h"
#include "wdxpqlock.h"

static KSPIN_LOCK compareTailUp(PKSPIN_LOCK lock, KSPIN_LOCK value, KSPIN_LOCK expected)
{
    volatile KSPIN_LOCK *tail = lock;
    ULONG token = WkPlatDisable();
    KSPIN_LOCK previous = *tail;
    if (previous == expected)
        *tail = value;
    WkPlatRestore(token);
    return previous;
}

static VOID FASTCALL acquire(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    handle->OldIrql = WvKfRaiseIrql(DISPATCH_LEVEL);
    WkXpAcquireQueuedLock(lock, handle);
}

static VOID FASTCALL release(PKLOCK_QUEUE_HANDLE handle)
{
    WkXpReleaseQueuedLock(handle, compareTailUp);
    WvKfLowerIrql(handle->OldIrql);
}

static VOID FASTCALL acquireAtDpc(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    WkXpAcquireQueuedLock(lock, handle);
}

static VOID FASTCALL releaseFromDpc(PKLOCK_QUEUE_HANDLE handle)
{
    WkXpReleaseQueuedLock(handle, compareTailUp);
}

/* Keep each pair's ABI typed until the loader needs an address. XP DDK
 * 5.1.2600.1106, ntddk.h:11595-11630 and the x86 hal.lib/ntoskrnl.lib. */
static const struct {
    WK_XP_QUEUE_ACQUIRE Acquire;
    WK_XP_QUEUE_RELEASE Release;
} hal = { acquire, release }, kernel = { acquireAtDpc, releaseFromDpc };

PVOID WkVxdXpLockLookup(ULONG vmmVersion, BOOLEAN halModule, const char *name,
                       int (*same)(const char *, const char *))
{
    if (vmmVersion != 0x0400)
        return NULL;

    /* Both Windows 95 editions have a UP VMM. Its hosted WDM lock objects
     * use this protocol across all four entry points. */
    if (halModule) {
        if (same(name, "KeAcquireInStackQueuedSpinLock"))
            return (PVOID)hal.Acquire;
        if (same(name, "KeReleaseInStackQueuedSpinLock"))
            return (PVOID)hal.Release;
    } else {
        if (same(name, "KeAcquireInStackQueuedSpinLockAtDpcLevel"))
            return (PVOID)kernel.Acquire;
        if (same(name, "KeReleaseInStackQueuedSpinLockFromDpcLevel"))
            return (PVOID)kernel.Release;
    }
    return NULL;
}
