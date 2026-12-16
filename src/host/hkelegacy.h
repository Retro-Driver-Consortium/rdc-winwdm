/* NT 3.1 executive and dispatcher adapters.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HKELEGACY_H
#define WINWDM_HKELEGACY_H

static VOID NTAPI keClearEvent(PRKEVENT event)
{
    event->Header.SignalState = 0;
}

static BOOLEAN __fastcall exTryToAcquireFastMutex(PFAST_MUTEX mutex)
{
    KIRQL old;
    KeRaiseIrql(APC_LEVEL, &old);
    if (WhInterlockedCompareExchange(&mutex->Count, 0, 1) == 1) {
        mutex->Owner = KeGetCurrentThread();
        mutex->OldIrql = old;
        return TRUE;
    }
    KeLowerIrql(old);
    return FALSE;
}

typedef NTSTATUS (NTAPI *WH_EXTEND_ZONE)(PZONE_HEADER, PVOID, ULONG);
static WH_EXTEND_ZONE whExtendZone;

static NTSTATUS NTAPI exInterlockedExtendZone(PZONE_HEADER zone, PVOID segment,
                                             ULONG bytes, PKSPIN_LOCK lock)
{
    NTSTATUS status;
    KIRQL old;
    KeAcquireSpinLock(lock, &old);
    status = whExtendZone(zone, segment, bytes);
    KeReleaseSpinLock(lock, old);
    return status;
}

#endif
