/* XP timer handle calls over the NT 3.51 x86 timer ABI.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HXPTIMER_H
#define WINWDM_HXPTIMER_H

typedef VOID (NTAPI *WH_XP_TIMER_APC)(PVOID, ULONG, LONG);
typedef NTSTATUS (NTAPI *WH_NT351_CREATE_TIMER)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef NTSTATUS (NTAPI *WH_NT351_SET_TIMER)(HANDLE, PLARGE_INTEGER, WH_XP_TIMER_APC, PVOID, BOOLEAN, PBOOLEAN);

/* NT 3.51 creates notification timers and has no period argument.
 * The adapter owns no handle or callback. The native object manager
 * still enforces access and owns the timer until its last reference. */
static NTSTATUS NTAPI xpCreateTimer351(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes, TIMER_TYPE type)
{
    WH_NT351_CREATE_TIMER create;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (type != NotificationTimer && type != SynchronizationTimer) return STATUS_INVALID_PARAMETER_4;
    if (type == SynchronizationTimer || (attributes && (attributes->Attributes & OBJ_KERNEL_HANDLE)))
        return STATUS_NOT_SUPPORTED;
    create = (WH_NT351_CREATE_TIMER)WhSystemRoutine("ZwCreateTimer");
    return create ? create(handle, access, attributes) : STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI xpSetTimer351(HANDLE handle, PLARGE_INTEGER due,
    WH_XP_TIMER_APC apc, PVOID context, BOOLEAN wake, LONG period, PBOOLEAN previous)
{
    WH_NT351_SET_TIMER set;
    NTSTATUS status;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (period < 0) return STATUS_INVALID_PARAMETER_6;
    if (period) return STATUS_NOT_SUPPORTED;
    set = (WH_NT351_SET_TIMER)WhSystemRoutine("ZwSetTimer");
    if (!set) return STATUS_NOT_SUPPORTED;
    /* The NT 3.51 service queues the APC on the issuing thread using its
     * previous mode (KernelMode via Zw). It rejects a wake request before
     * arming. XP arms the timer and reports that wake could not be honored. */
    status = set(handle, due, apc, apc ? context : NULL, FALSE, previous);
    return wake && status == STATUS_SUCCESS ? STATUS_TIMER_RESUME_IGNORED : status;
}
#endif
