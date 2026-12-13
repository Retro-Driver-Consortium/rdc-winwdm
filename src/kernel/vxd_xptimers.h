/* Timer objects for the hosted VMM namespace.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_XP_TIMERS_H
#define WK_VXD_XP_TIMERS_H

/* XP SP3 ZwCreateTimer, ZwSetTimer and ZwCancelTimer (x86 RVAs
 * 0x5af4, 0x69cc and 0x5888). The XP DDK's KTIMER and TIMER_TYPE
 * are the scheduler's dispatcher objects. The XP timer access bits
 * are QUERY_STATE 1 and MODIFY_STATE 2, plus standard rights. */
#define WK_TIMER_QUERY 1U
#define WK_TIMER_MODIFY 2U
#define WK_TIMER_SYNCHRONIZE 0x00100000UL
#define WK_TIMER_ALL 0x001f0003UL
#define WK_TIMER_READ_CONTROL 0x00020000UL
#define WK_TIMER_MAXIMUM_ALLOWED 0x02000000UL
#define WK_TIMER_GENERIC_MASK 0xf0000000UL
#define WK_TIMER_KERNEL 0x00000200UL
#define WK_TIMER_DENIED ((NTSTATUS)0xc0000022L)
#define WK_TIMER_UNSUPPORTED ((NTSTATUS)0xc00000bbL)
#define WK_TIMER_WRONG_IRQL ((NTSTATUS)0xc0000184L)
#define WK_TIMER_BAD_TYPE ((NTSTATUS)0xc00000f2L)
#define WK_TIMER_BAD_PERIOD ((NTSTATUS)0xc00000f4L)
#define WK_TIMER_WAKE_IGNORED ((NTSTATUS)0x40000025L)

#define WK_TIMER_SLOTS 64U
#define WK_TIMER_TAG 0x80000003UL
#define WK_TIMER_GENERATION_MAX 0x007fffffUL

typedef VOID (NTAPI *WK_TIMER_APC)(PVOID, ULONG, LONG);
typedef struct {
    LARGE_INTEGER Remaining;
    BOOLEAN Signalled;
} WK_TIMER_INFORMATION;

typedef struct {
    KTIMER Timer;
    UNICODE_STRING Name;
    ULONG HandleCount;
    KDPC Dpc;
    WK_THREAD *Issuer;
    WK_TIMER_APC Apc;
    PVOID ApcContext;
    ULONGLONG ApcTime;
    LIST_ENTRY ApcEntry;
} WK_PRIVATE_TIMER;

static struct {
    WK_PRIVATE_TIMER *Object;
    ULONG Generation;
    ACCESS_MASK Granted;
    ULONG Attributes;
} xpTimerHandles[WK_TIMER_SLOTS];

BOOLEAN WkVxdIsPrivateTimerHandle(HANDLE handle)
{
    return (ULONG_PTR)handle <= 0xffffffffUL &&
           ((ULONG_PTR)handle & WK_TIMER_TAG) == WK_TIMER_TAG;
}

/* Call with interrupts masked. A slot that exhausts its generation
 * stays retired, so stale handles cannot recover access on wrap. */
static WK_PRIVATE_TIMER *findXpTimer(HANDLE handle, ULONG *slot)
{
    ULONG_PTR bits = (ULONG_PTR)handle;
    ULONG generation = (ULONG)((bits & 0x7fffffffUL) >> 8);
    *slot = (ULONG)((bits >> 2) & (WK_TIMER_SLOTS - 1));
    if (!WkVxdIsPrivateTimerHandle(handle) || xpTimerHandles[*slot].Generation != generation)
        return NULL;
    return xpTimerHandles[*slot].Object;
}

#include "vxd_timerapc.h"

static VOID unlinkXpTimer(WK_PRIVATE_TIMER *timer)
{
    if (!timer->Name.Buffer) return;
    WkNameRemove(&timer->Name, WK_NAME_TIMER);
    WkPoolFree(timer->Name.Buffer);
    timer->Name.Buffer = NULL;
}

static VOID deleteXpTimer(PVOID object)
{
    WK_PRIVATE_TIMER *timer = object;
    ULONG token = WkPlatDisable();
    cancelTimer(&timer->Timer);
    clearTimerApc(timer);
    WkPlatRestore(token);
    unlinkXpTimer(timer);
}

NTSTATUS WkVxdReferencePrivateTimer(HANDLE handle, ACCESS_MASK access, PVOID type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID information)
{
    WK_PRIVATE_TIMER *timer;
    ULONG slot, token;
    ACCESS_MASK granted;

    if (!object) return STATUS_INVALID_PARAMETER;
    token = WkPlatDisable();
    timer = findXpTimer(handle, &slot);
    granted = xpTimerHandles[slot].Granted;
    if (!timer || (mode != KernelMode && (xpTimerHandles[slot].Attributes & WK_TIMER_KERNEL))) {
        WkPlatRestore(token);
        return STATUS_INVALID_HANDLE;
    }
    if (type || (mode != KernelMode && (access & ~granted))) {
        WkPlatRestore(token);
        return type ? STATUS_OBJECT_TYPE_MISMATCH : WK_TIMER_DENIED;
    }
    WkObjectReference(timer);
    WkPlatRestore(token);
    if (information) {
        PULONG info = information; /* OBJECT_HANDLE_INFORMATION (DDK) */
        info[0] = 0;
        info[1] = granted;
    }
    *object = timer;
    return STATUS_SUCCESS;
}

/* The caller holds the scheduler lock and transfers an object reference. */
static HANDLE publishXpTimer(WK_PRIVATE_TIMER *timer, ACCESS_MASK access, ULONG attributes)
{
    ULONG slot;
    for (slot = 0; slot < WK_TIMER_SLOTS; ++slot) {
        if (!xpTimerHandles[slot].Object && xpTimerHandles[slot].Generation < WK_TIMER_GENERATION_MAX) {
            ULONG generation = ++xpTimerHandles[slot].Generation;
            xpTimerHandles[slot].Granted = access;
            xpTimerHandles[slot].Attributes = attributes;
            xpTimerHandles[slot].Object = timer;
            ++timer->HandleCount;
            return (HANDLE)(ULONG_PTR)(WK_TIMER_TAG | (generation << 8) | (slot << 2));
        }
    }
    return NULL;
}

static BOOLEAN timerAccess(ACCESS_MASK *access)
{
    ACCESS_MASK requested = *access;
    *access &= ~WK_TIMER_GENERIC_MASK;
    if (requested & 0x80000000UL) *access |= WK_TIMER_READ_CONTROL | WK_TIMER_QUERY;
    if (requested & 0x40000000UL) *access |= WK_TIMER_READ_CONTROL | WK_TIMER_MODIFY;
    if (requested & 0x20000000UL) *access |= WK_TIMER_READ_CONTROL | WK_TIMER_SYNCHRONIZE;
    if (requested & 0x10000000UL) *access |= WK_TIMER_ALL;
    if (*access & ~(WK_TIMER_ALL | WK_TIMER_MAXIMUM_ALLOWED)) return FALSE;
    if (*access & WK_TIMER_MAXIMUM_ALLOWED) *access = WK_TIMER_ALL;
    return TRUE;
}

/* Opening, creating and naming occur in the existing cooperative
 * object manager at PASSIVE_LEVEL. Foreign paths never see these handles. */
static NTSTATUS timerName(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name,
    UCHAR *kind, PVOID *object)
{
    name->Buffer = NULL;
    *kind = 0;
    *object = NULL;
    if (!attributes) return STATUS_SUCCESS;
    if (attributes->Length != sizeof(*attributes) || attributes->SecurityQualityOfService ||
        (attributes->Attributes & ~(WK_TIMER_KERNEL | OBJ_OPENIF | 0x40UL)))
        return WK_TIMER_UNSUPPORTED; /* 0x40 is OBJ_CASE_INSENSITIVE */
    if (!attributes->ObjectName) return attributes->RootDirectory ? WK_TIMER_UNSUPPORTED : STATUS_SUCCESS;
    return WkNameForObject(attributes, name, kind, object);
}

static NTSTATUS timerHandle(WK_PRIVATE_TIMER *timer, ACCESS_MASK access, ULONG attributes, PHANDLE handle)
{
    ULONG token = WkPlatDisable();
    HANDLE published = publishXpTimer(timer, access, attributes);
    WkPlatRestore(token);
    if (!published) {
        WkObjectDereference(timer);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    *handle = published;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI xpCreatePrivateTimer(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes, TIMER_TYPE type)
{
    WK_PRIVATE_TIMER *timer;
    UNICODE_STRING name;
    UCHAR kind;
    PVOID object;
    NTSTATUS status;
    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (!handle) return STATUS_INVALID_PARAMETER;
    if (type != NotificationTimer && type != SynchronizationTimer) return WK_TIMER_BAD_TYPE;
    if (!timerAccess(&access)) return WK_TIMER_DENIED;
    status = timerName(attributes, &name, &kind, &object);
    if (!NT_SUCCESS(status)) return status;
    if (kind) {
        WkPoolFree(name.Buffer);
        if (!(attributes->Attributes & OBJ_OPENIF)) return STATUS_OBJECT_NAME_COLLISION;
        if (kind != WK_NAME_TIMER) return STATUS_OBJECT_TYPE_MISMATCH;
        WkObjectReference(object);
        status = timerHandle(object, access, attributes->Attributes & WK_TIMER_KERNEL, handle);
        return NT_SUCCESS(status) ? STATUS_OBJECT_NAME_EXISTS : status;
    }

    timer = WkObjectCreate(sizeof(*timer), WK_OBJECT_TIMER, deleteXpTimer);
    if (!timer) {
        WkPoolFree(name.Buffer);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    keInitializeTimerEx(&timer->Timer, type);
    timer->Name.Buffer = NULL;
    timer->HandleCount = 0;
    timer->Issuer = NULL;
    timer->Apc = NULL;
    timer->ApcEntry.Flink = timer->ApcEntry.Blink = NULL;
    WvKeInitializeDpc(&timer->Dpc, timerApcDpc, timer);
    if (attributes && attributes->SecurityDescriptor)
        (void)WkObjectSetSecurity(timer, attributes->SecurityDescriptor);
    if (name.Buffer) {
        status = WkNameInsert(&name, WK_NAME_TIMER, timer);
        if (!NT_SUCCESS(status)) {
            WkPoolFree(name.Buffer);
            WkObjectDereference(timer);
            return status;
        }
        timer->Name = name;
    }
    return timerHandle(timer, access, attributes ? attributes->Attributes & WK_TIMER_KERNEL : 0, handle);
}

static NTSTATUS NTAPI xpOpenPrivateTimer(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes)
{
    UNICODE_STRING name;
    UCHAR kind;
    PVOID object;
    NTSTATUS status;

    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (!handle || !attributes) return STATUS_INVALID_PARAMETER;
    if (!timerAccess(&access)) return WK_TIMER_DENIED;
    status = timerName(attributes, &name, &kind, &object);
    if (!NT_SUCCESS(status)) return status;
    if (!name.Buffer) return STATUS_OBJECT_NAME_INVALID;
    WkPoolFree(name.Buffer);
    if (!kind) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (kind != WK_NAME_TIMER) return STATUS_OBJECT_TYPE_MISMATCH;
    WkObjectReference(object);
    return timerHandle(object, access, attributes->Attributes & WK_TIMER_KERNEL, handle);
}

static NTSTATUS NTAPI xpSetPrivateTimer(HANDLE handle, PLARGE_INTEGER due, WK_TIMER_APC apc,
    PVOID context, BOOLEAN wake, LONG period, PBOOLEAN previous)
{
    WK_PRIVATE_TIMER *timer;
    ULONG slot, token;
    BOOLEAN wasSignalled;
    LARGE_INTEGER when;
    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (!due) return STATUS_INVALID_PARAMETER;
    if (period < 0) return WK_TIMER_BAD_PERIOD;
    when = *due;
    token = WkPlatDisable();
    timer = findXpTimer(handle, &slot);
    if (!timer) {
        WkPlatRestore(token);
        return STATUS_INVALID_HANDLE;
    }
    if (apc && (!current || passThread != WkPlatCurrentThread())) {
        WkPlatRestore(token);
        return WK_TIMER_UNSUPPORTED;
    }
    wasSignalled = keReadStateTimer(&timer->Timer);
    clearTimerApc(timer);
    timer->Issuer = apc ? current : NULL;
    timer->Apc = apc;
    timer->ApcContext = context;
    keSetTimerEx(&timer->Timer, when, period, apc ? &timer->Dpc : NULL);
    {
        ULONGLONG now = WkSchedInterruptTime();
        if (timer->Timer.DueTime.QuadPart <= now) {
            cancelTimer(&timer->Timer);
            if (period) armTimer(&timer->Timer, now + (ULONGLONG)period * 10000);
            if (apc) queueTimerApc(timer);
            timer->Timer.Header.SignalState = 1;
            signalObject(&timer->Timer.Header, 0);
        }
    }
    WkPlatRestore(token);
    if (previous) *previous = wasSignalled;
    return wake ? WK_TIMER_WAKE_IGNORED : STATUS_SUCCESS;
}

static NTSTATUS NTAPI xpCancelPrivateTimer(HANDLE handle, PBOOLEAN previous)
{
    WK_PRIVATE_TIMER *timer;
    ULONG slot, token;
    BOOLEAN wasSignalled;
    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    token = WkPlatDisable();
    timer = findXpTimer(handle, &slot);
    if (!timer) {
        WkPlatRestore(token);
        return STATUS_INVALID_HANDLE;
    }
    wasSignalled = keReadStateTimer(&timer->Timer);
    cancelTimer(&timer->Timer);
    clearTimerApc(timer);
    WkPlatRestore(token);
    if (previous) *previous = wasSignalled;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI xpQueryPrivateTimer(HANDLE handle, ULONG infoClass, PVOID output,
    ULONG bytes, PULONG returned)
{
    WK_PRIVATE_TIMER *timer;
    WK_TIMER_INFORMATION *result = output;
    ULONG i, slot, token;
    ULONGLONG due, now;
    BOOLEAN signalled;
    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (infoClass) return (NTSTATUS)0xc0000003L;     /* STATUS_INVALID_INFO_CLASS */
    if (bytes != sizeof(*result)) return (NTSTATUS)0xc0000004L; /* STATUS_INFO_LENGTH_MISMATCH */
    if (!output) return STATUS_INVALID_PARAMETER;

    token = WkPlatDisable();
    timer = findXpTimer(handle, &slot);
    if (!timer) {
        WkPlatRestore(token);
        return STATUS_INVALID_HANDLE;
    }
    now = WkSchedInterruptTime();
    due = timer->Timer.DueTime.QuadPart;
    signalled = keReadStateTimer(&timer->Timer);
    WkPlatRestore(token);
    /* Initialize the ABI's padding as well as both fields. */
    for (i = 0; i < sizeof(*result); ++i) ((volatile UCHAR *)result)[i] = 0;
    result->Remaining.QuadPart = (LONGLONG)(due - now);
    result->Signalled = signalled;
    if (returned) *returned = sizeof(*result);
    return STATUS_SUCCESS;
}

NTSTATUS WkVxdClosePrivateTimer(HANDLE handle)
{
    WK_PRIVATE_TIMER *timer;
    ULONG slot, token;
    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    token = WkPlatDisable();
    timer = findXpTimer(handle, &slot);
    if (timer) {
        if (!--timer->HandleCount) clearTimerApc(timer);
        xpTimerHandles[slot].Object = NULL;
    }
    WkPlatRestore(token);
    if (!timer) return STATUS_INVALID_HANDLE;
    if (!timer->HandleCount) unlinkXpTimer(timer);
    WkObjectDereference(timer);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI xpDuplicateTimer(HANDLE sourceProcess, HANDLE source,
    HANDLE targetProcess, PHANDLE target, ACCESS_MASK access, ULONG attributes, ULONG options)
{
    WK_PRIVATE_TIMER *timer;
    HANDLE duplicate;
    ULONG slot, token;
    NTSTATUS status;

    if (WkIrql != PASSIVE_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (sourceProcess != (HANDLE)(ULONG_PTR)-1 || attributes || (options & ~7UL))
        return WK_TIMER_UNSUPPORTED;
    if (!targetProcess && !target && (options & 1)) return WkVxdClosePrivateTimer(source);
    if (targetProcess != sourceProcess) return WK_TIMER_UNSUPPORTED;
    if (!target) return STATUS_INVALID_PARAMETER;
    token = WkPlatDisable();
    timer = findXpTimer(source, &slot);
    if (!timer) {
        WkPlatRestore(token);
        return STATUS_INVALID_HANDLE;
    }
    if (options & 2) access = xpTimerHandles[slot].Granted; /* DUPLICATE_SAME_ACCESS */
    if (options & 4) attributes = xpTimerHandles[slot].Attributes; /* DUPLICATE_SAME_ATTRIBUTES */
    if (!timerAccess(&access)) {
        duplicate = NULL;
        status = WK_TIMER_DENIED;
    } else {
        duplicate = publishXpTimer(timer, access, attributes);
        status = duplicate ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
        if (duplicate) WkObjectReference(timer);
    }
    WkPlatRestore(token);
    if (options & 1) WkVxdClosePrivateTimer(source); /* DUPLICATE_CLOSE_SOURCE */
    if (duplicate) *target = duplicate;
    return status;
}

static NTSTATUS NTAPI xpWaitPrivateTimers(ULONG count, HANDLE handles[], WAIT_TYPE type,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    PVOID objects[WK_MAX_WAIT];
    DISPATCHER_HEADER *targets[WK_MAX_WAIT];
    ULONG held = 0, token;
    NTSTATUS status = STATUS_SUCCESS;
    if (WkIrql > APC_LEVEL) return WK_TIMER_WRONG_IRQL;
    if (!count || count > WK_MAX_WAIT || !handles || (type != WaitAll && type != WaitAny))
        return STATUS_INVALID_PARAMETER;
    (void)alertable;
    token = WkPlatDisable();
    while (held < count) {
        PVOID object;
        DISPATCHER_HEADER *dispatcher;
        ULONG i;
        if (WkVxdIsPrivateTimerHandle(handles[held])) {
            status = WkVxdReferencePrivateTimer(handles[held], WK_TIMER_SYNCHRONIZE, NULL, KernelMode, &object, NULL);
            if (!NT_SUCCESS(status)) break;
            dispatcher = object;
        } else {
            status = WkHandleReferenceObject(handles[held], WK_HANDLE_OBJECT, 0, &object, NULL);
            if (!NT_SUCCESS(status)) break;
            dispatcher = WkSchedWaitObject ? WkSchedWaitObject(object) : NULL;
            if (!dispatcher) {
                if (!WkObjectIs(object, WK_OBJECT_EVENT) && !WkObjectIs(object, WK_OBJECT_THREAD) &&
                    !WkObjectIs(object, WK_OBJECT_PROCESS)) {
                    WkObjectDereference(object);
                    status = STATUS_OBJECT_TYPE_MISMATCH;
                    break;
                }
                dispatcher = object;
            }
        }
        if (type == WaitAll) {
            for (i = 0; i < held; ++i)
                if (targets[i] == dispatcher) break;
            if (i < held) {
                WkObjectDereference(object);
                status = (NTSTATUS)0xc0000030L; /* STATUS_INVALID_PARAMETER_MIX */
                break;
            }
        }
        objects[held] = object;
        targets[held++] = dispatcher;
    }
    WkPlatRestore(token);
    if (NT_SUCCESS(status))
        status = waitWithTimerApcs(count, targets, (BOOLEAN)(type == WaitAll), timeout, NULL);
    /* The wait holds the object across close and ordinary slot reuse. */
    while (held) WkObjectDereference(objects[--held]);
    return status;
}

const WK_EXPORT WkPrivateTimerExports[] = {
    { "ZwCreateTimer", (PVOID)xpCreatePrivateTimer },
    { "ZwOpenTimer", (PVOID)xpOpenPrivateTimer },
    { "ZwSetTimer", (PVOID)xpSetPrivateTimer },
    { "ZwCancelTimer", (PVOID)xpCancelPrivateTimer },
    { "ZwQueryTimer", (PVOID)xpQueryPrivateTimer },
    { "ZwDuplicateObject", (PVOID)xpDuplicateTimer },
    { "NtWaitForSingleObject", (PVOID)zwWaitForSingleObject },
    { "ZwWaitForMultipleObjects", (PVOID)xpWaitPrivateTimers },
    { NULL, NULL }
};
#endif
