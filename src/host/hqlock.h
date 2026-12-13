/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINWDM_HQLOCK_H
#define WINWDM_HQLOCK_H

#include "../kernel/wdxpqlock.h"

/* All uses of a given KSPIN_LOCK must use the same protocol. */
static VOID FASTCALL keAcquireInStackQueuedSpinLockAtDpcLevel(PKSPIN_LOCK lock,
                                                             PKLOCK_QUEUE_HANDLE handle)
{
    WkXpAcquireQueuedLock(lock, handle);
}

static VOID FASTCALL keReleaseInStackQueuedSpinLockFromDpcLevel(PKLOCK_QUEUE_HANDLE handle)
{
    WkXpReleaseQueuedLock(handle, NULL);
}

static VOID FASTCALL keAcquireInStackQueuedSpinLock(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle)
{
    KeRaiseIrql(DISPATCH_LEVEL, &handle->OldIrql);
    keAcquireInStackQueuedSpinLockAtDpcLevel(lock, handle);
}

static VOID FASTCALL keReleaseInStackQueuedSpinLock(PKLOCK_QUEUE_HANDLE handle)
{
    keReleaseInStackQueuedSpinLockFromDpcLevel(handle);
    KeLowerIrql(handle->OldIrql);
}

#endif
