/* Shared WDM 6.00 lookaside and power request policy.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDM600_COMPAT_H
#define WK_WDM600_COMPAT_H

/* WDK 7.1 wdm.h: the allocation flags become pool type bits and the
 * custom allocator receives that type. Pool type 3 is the enumeration hole. */
static NTSTATUS NTAPI exInitializeLookasideListEx(PVOID list, PVOID allocate, PVOID release,
                                               ULONG type, ULONG flags, SIZE_T size, ULONG tag, USHORT depth)
{
    if (!list) return STATUS_INVALID_PARAMETER;
    if (flags > 2) return (NTSTATUS)0xc00000f3L;
    if ((type & ~WK_600_POOL_TYPE_MASK) || (type & 3) == 3) return (NTSTATUS)0xc00000f2L;
    if (depth && (depth < 256 || depth > 1024)) return (NTSTATUS)0xc00000f6L;
    if (flags == 1) {
        if (!allocate && !WK600_CAN_RAISE()) return STATUS_NOT_SUPPORTED;
        type |= WK_600_POOL_RAISE;
    } else if (flags == 2) type |= WK_600_POOL_FAIL_NO_RAISE;
#ifdef WK600_LOOKASIDE_AVAILABLE
    if (!WK600_LOOKASIDE_AVAILABLE()) return STATUS_NOT_SUPPORTED;
#endif
    Wk600InitLookaside(list, type, allocate, release, size, tag, depth);
    return STATUS_SUCCESS;
}

/* Both operations drain the cache; there is no system list to deregister. */
static VOID NTAPI exFlushLookasideListEx(PVOID list) { Wk600EmptyLookaside(list); }
static VOID NTAPI exDeleteLookasideListEx(PVOID list) { Wk600EmptyLookaside(list); }

#ifndef WK_600_OWN_REQUESTS         /* the driver host has its own (host/h600more.c) */
/* Accept and retain request counts, with no power policy on this backend. */
typedef struct {
    ULONG Counts[3];
} WK_POWER_REQUEST;

static NTSTATUS NTAPI poCreatePowerRequest(PVOID *result, PDEVICE_OBJECT device, PVOID reason)
{
    WK_POWER_REQUEST *request;
    if (!result) return STATUS_INVALID_PARAMETER;
    *result = NULL;
    if (!device || !reason) return STATUS_INVALID_PARAMETER;
    request = WkSvcAllocate(sizeof(*request));
    if (!request) return STATUS_INSUFFICIENT_RESOURCES;
    request->Counts[0] = request->Counts[1] = request->Counts[2] = 0;
    *result = request;
    return STATUS_SUCCESS;
}

static NTSTATUS changePowerRequest(WK_POWER_REQUEST *request, ULONG type, BOOLEAN set)
{
    KIRQL irql;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    ULONG *count;
    if (!request || type >= 3) return status;
    irql = WkSvcLock();
    count = &request->Counts[type];
    if (set ? *count != (ULONG)-1 : *count != 0) {
        if (set) ++*count;
        else --*count;
        status = STATUS_SUCCESS;
    }
    WkSvcUnlock(irql);
    return status;
}

static NTSTATUS NTAPI poSetPowerRequest(WK_POWER_REQUEST *request, ULONG type)
{
    return changePowerRequest(request, type, TRUE);
}

static NTSTATUS NTAPI poClearPowerRequest(WK_POWER_REQUEST *request, ULONG type)
{
    return changePowerRequest(request, type, FALSE);
}

static VOID NTAPI poDeletePowerRequest(WK_POWER_REQUEST *request)
{
    if (request) WkSvcFree(request);
}
#endif

#endif
