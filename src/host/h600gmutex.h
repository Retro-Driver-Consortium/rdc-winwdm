/* Guarded mutex over the NT host's fast-mutex providers.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_H600GMUTEX_H
#define WINWDM_H600GMUTEX_H

typedef VOID (FASTCALL *WH600_FAST_MUTEX_ACTION)(PFAST_MUTEX);
typedef BOOLEAN (FASTCALL *WH600_FAST_MUTEX_TRY)(PFAST_MUTEX);

typedef struct WH600_GUARDED_OPS {
    WH600_FAST_MUTEX_ACTION Acquire;
    WH600_FAST_MUTEX_ACTION Release;
    WH600_FAST_MUTEX_TRY Try;
    VOID (*InitializeEvent)(PKEVENT, EVENT_TYPE, BOOLEAN);
} WH600_GUARDED_OPS;

static __inline BOOLEAN Wh600IsGuardedName(const char *name)
{
    return !WhStrICmp(name, "KeInitializeGuardedMutex") ||
        !WhStrICmp(name, "KeAcquireGuardedMutex") ||
        !WhStrICmp(name, "KeReleaseGuardedMutex") ||
        !WhStrICmp(name, "KeTryToAcquireGuardedMutex");
}

static __inline BOOLEAN Wh600GuardedReady(const WH600_GUARDED_OPS *ops, BOOLEAN cpuCapable)
{
    return cpuCapable && ops->Acquire && ops->Release && ops->Try;
}

static __inline VOID Wh600GuardedInit(const WH600_GUARDED_OPS *ops, PFAST_MUTEX mutex)
{
    mutex->Count = 1;
    mutex->Owner = NULL;
    mutex->Contention = 0;
    mutex->OldIrql = 0;
    ops->InitializeEvent(&mutex->Event, SynchronizationEvent, FALSE);
}

static __inline VOID Wh600GuardedAcquire(const WH600_GUARDED_OPS *ops, PFAST_MUTEX mutex)
{
    ops->Acquire(mutex);
}

static __inline VOID Wh600GuardedRelease(const WH600_GUARDED_OPS *ops, PFAST_MUTEX mutex)
{
    ops->Release(mutex);
}

static __inline BOOLEAN Wh600GuardedTry(const WH600_GUARDED_OPS *ops, PFAST_MUTEX mutex)
{
    return ops->Try(mutex);
}

#endif
