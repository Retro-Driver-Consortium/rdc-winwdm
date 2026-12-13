/* NT host serialization for the UUID state and registry update (record 0090).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HUUID_H
#define WINWDM_HUUID_H

typedef VOID (NTAPI *WH_UUID_REGION)(VOID);
static KEVENT uuidGate;
static WH_UUID_REGION uuidEnter, uuidLeave;

VOID WhUuidInitialize(VOID)
{
    /* NT 3.1 requires a new KMUTEX level to exceed the thread's current
     * level, initially zero. A synchronization event serializes the
     * update without entering that hierarchy or affecting registry locks. */
    KeInitializeEvent(&uuidGate, SynchronizationEvent, TRUE);
    /* A mutex owner runs with normal kernel APCs disabled. Keep that
     * protection so a suspend or exit APC cannot stop the gate owner. */
    uuidEnter = (WH_UUID_REGION)WhSystemRoutine("KeEnterCriticalRegion");
    uuidLeave = (WH_UUID_REGION)WhSystemRoutine("KeLeaveCriticalRegion");
    if (WhNtVersion == 0x0310 && !uuidEnter && uuidLeave && !WhNt3RegionIsApproximate())
        uuidEnter = (WH_UUID_REGION)WhNt3RegionOverride(TRUE);
    if (!uuidEnter || !uuidLeave) uuidEnter = uuidLeave = NULL;
}

static NTSTATUS NTAPI exUuidCreate(GUID *uuid)
{
    static WK_UUID_STATE state;
    NTSTATUS status;
    /* XP DDK ntddk.h: PASSIVE_LEVEL, the registry write included. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return (NTSTATUS)0xc000022dL; /* STATUS_RETRY */
    if (uuidEnter) uuidEnter();
    status = KeWaitForSingleObject(&uuidGate, Executive, KernelMode, FALSE, NULL);
    if (status == STATUS_SUCCESS) {
        status = (NTSTATUS)WkUuidCreate(&state, uuid, uuidClock, uuidRead, uuidWrite, uuidSample);
        KeSetEvent(&uuidGate, 0, FALSE);
    }
    if (uuidLeave) uuidLeave();
    return status;
}

#endif
