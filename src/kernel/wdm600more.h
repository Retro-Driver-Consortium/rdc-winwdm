/* WDM 6.00 services supplied on Windows 95 and the 98 family only
 * (record 0083 section 11). The portable phase 2 forms are in
 * wdm600p2.h; these need a single processor, no sessions or no Driver
 * Verifier, which holds only on the 9x systems.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDM600_MORE_H
#define WK_WDM600_MORE_H

#if defined(WK_VMM) || defined(WK_W600_98) || defined(WK_HOST_TEST)
/* Windows 9x has no Driver Verifier, so no address is being verified.
 * The NT systems withhold the name: there 0 would be wrong with the
 * verifier on. */
static ULONG NTAPI mmIsDriverVerifyingByAddress(PVOID address)
{
    (void)address;
    return 0;
}

/* These systems run on one processor: the worker runs once, here. */
typedef ULONG_PTR (NTAPI *WK600_IPI_WORKER)(ULONG_PTR);

static ULONG_PTR NTAPI keIpiGenericCall(WK600_IPI_WORKER worker, ULONG_PTR context)
{
    typedef KIRQL (FASTCALL *RAISE)(KIRQL);
    typedef VOID (FASTCALL *LOWER)(KIRQL);
    RAISE raise = (RAISE)Wk600LookupBase("KfRaiseIrql");
    LOWER lower = (LOWER)Wk600LookupBase("KfLowerIrql");
    KIRQL previous;
    ULONG token;
    ULONG_PTR result;
    const KIRQL ipiLevel = 29; /* WDK 7.1 wdm.h, x86 IPI_LEVEL. */

    if (!raise || !lower || !worker || wk600CurrentIrql() >= ipiLevel) return 0;
    previous = raise(ipiLevel);
    /* NTKERN's virtual IRQL alone does not exclude every VxD interrupt. */
    token = Wk600WorkLock();
    result = worker(context);
    Wk600WorkUnlock(token);
    lower(previous);
    return result;
}

typedef struct {
    ULONG Size, Flags;
    PVOID Object;
    ULONG EventMask;
    PVOID Context;
} WK600_SESSION_NOTIFICATION;

typedef struct {
    ULONG SessionId, SessionState;
    BOOLEAN LocalSession;
} WK600_SESSION_INFORMATION;

typedef struct WK600_CONTAINER_REGISTRATION {
    struct WK600_CONTAINER_REGISTRATION *Next;
    PVOID Object;
} WK600_CONTAINER_REGISTRATION;

static WK600_CONTAINER_REGISTRATION *wk600ContainerRegistrations;

static NTSTATUS NTAPI ioRegisterContainerNotification(ULONG kind, PVOID callback,
    const WK600_SESSION_NOTIFICATION *info, ULONG bytes, PVOID *handle)
{
    WK600_CONTAINER_REGISTRATION *entry, *existing;
    CSHORT type;
    KIRQL old;

    if (kind != 0) return (NTSTATUS)0xc00000efL; /* STATUS_INVALID_PARAMETER_1 */
    if (!info || bytes != sizeof(*info) || info->Size != sizeof(*info))
        return (NTSTATUS)0xc00000f2L; /* STATUS_INVALID_PARAMETER_4 */
    if (!info->Object) return (NTSTATUS)0xc00000f1L; /* STATUS_INVALID_PARAMETER_3 */
    /* The level and the callback first: the object is read only at PASSIVE_LEVEL. */
    if (!callback || !handle || wk600CurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_PARAMETER;
    type = ((const DEVICE_OBJECT *)info->Object)->Type;
    if (type != IO_TYPE_DEVICE && type != IO_TYPE_DRIVER && type != IO_TYPE_FILE)
        return (NTSTATUS)0xc00000f1L;

    entry = WkSvcAllocate(sizeof(*entry));
    if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
    entry->Object = info->Object;
    Wk600ReferenceObject(entry->Object);
    old = WkSvcLock();
    for (existing = wk600ContainerRegistrations; existing; existing = existing->Next)
        if (existing->Object == entry->Object) break;
    if (!existing) {
        entry->Next = wk600ContainerRegistrations;
        wk600ContainerRegistrations = entry;
    }
    WkSvcUnlock(old);
    if (existing) {
        Wk600DereferenceObject(entry->Object);
        WkSvcFree(entry);
        return (NTSTATUS)0xc0000021L; /* STATUS_ALREADY_COMMITTED */
    }
    *handle = entry;
    return STATUS_SUCCESS;
}

static VOID NTAPI ioUnregisterContainerNotification(PVOID handle)
{
    WK600_CONTAINER_REGISTRATION **link, *entry;
    KIRQL old;

    if (!handle || wk600CurrentIrql() > DISPATCH_LEVEL) return;
    old = WkSvcLock();
    for (link = &wk600ContainerRegistrations; *link && *link != handle; link = &(*link)->Next)
        ;
    entry = *link;
    if (entry) *link = entry->Next;
    WkSvcUnlock(old);
    if (entry) {
        Wk600DereferenceObject(entry->Object);
        WkSvcFree(entry);
    }
}

static NTSTATUS NTAPI ioGetContainerInformation(ULONG kind, PVOID container, PVOID buffer, ULONG bytes)
{
    (void)container; (void)buffer;
    if (kind != 0) return (NTSTATUS)0xc00000efL; /* STATUS_INVALID_PARAMETER_1 */
    if (bytes < sizeof(WK600_SESSION_INFORMATION))
        return (NTSTATUS)0xc00000f2L; /* STATUS_INVALID_PARAMETER_4 */
    return (NTSTATUS)0xc00000f0L; /* STATUS_INVALID_PARAMETER_2: no session. */
}
#endif
#endif
