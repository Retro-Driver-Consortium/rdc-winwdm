/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_SYSTEM_THREAD_H
#define WH_SYSTEM_THREAD_H

typedef void (*WH_SYSTEM_STEP)(PVOID);
typedef NTSTATUS (*WH_SYSTEM_ACTION)(PVOID);

typedef struct {
    int (*IsSystem)(void);
    NTSTATUS (*Post)(PVOID);
    void (*Create)(PVOID);
    NTSTATUS (*Wait)(PVOID);
} WH_SYSTEM_OPS;

/* The factory posts only the worker creation. Waiting for the action
 * stays on the caller so the factory can serve nested requests. */
static NTSTATUS WhSystemSpawn(const WH_SYSTEM_OPS *ops, PVOID call, int createHere)
{
    NTSTATUS status;
    if (createHere && ops->IsSystem()) {
        ops->Create(call);
    } else {
        status = ops->Post(call);
        if (status != STATUS_SUCCESS) return status;
    }
    return ops->Wait(call);
}

static __inline LONGLONG WhSystemRemaining(ULONG start, ULONG now,
    ULONG increment, LONGLONG interval)
{
    LONGLONG elapsed = (LONGLONG)(ULONG)(now - start) * increment;
    return elapsed < interval ? elapsed - interval : 0;
}

static __inline NTSTATUS WhSystemIrqlStatus(ULONG irql)
{
    return irql > APC_LEVEL ? STATUS_INVALID_DEVICE_STATE : STATUS_SUCCESS;
}

#endif
