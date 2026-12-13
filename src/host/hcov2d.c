/* Debug-print callbacks for WDMHOST. See design record 0083, section 13.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_COV2D_TEST
#include "../qa/hcov2d_host.h"
#else
#include "host.h"
#endif
#include "hcov2d.h"

typedef struct WH_DEBUG_REGISTRATION {
    struct WH_DEBUG_REGISTRATION *Next;
    WH_MODULE *Module;
    WH_DEBUG_PRINT_CALLBACK Callback;
    ULONGLONG Sequence;
    ULONG Active, References;
    KEVENT Idle;
} WH_DEBUG_REGISTRATION;

typedef struct WH_DEBUG_CALL {
    struct WH_DEBUG_CALL *Next;
    WH_DEBUG_REGISTRATION *Current, *Pending;
    PKTHREAD Thread;
} WH_DEBUG_CALL;

/* WhGlobalLock serializes callback admission with module retirement. */
static WH_DEBUG_REGISTRATION *registrations;
static WH_DEBUG_CALL *calls;
static ULONGLONG lastSequence;

static BOOLEAN dispatching(PKTHREAD thread)
{
    WH_DEBUG_CALL *call;
    for (call = calls; call; call = call->Next)
        if (call->Thread == thread) return TRUE;
    return FALSE;
}

static VOID detach(WH_DEBUG_REGISTRATION **position)
{
    WH_DEBUG_REGISTRATION *entry = *position;
    WH_DEBUG_CALL *call;
    *position = entry->Next;
    for (call = calls; call; call = call->Next)
        if (call->Pending == entry) call->Pending = entry->Next;
}

/* The list's reference transfers to the remover. Retirement may also take
 * a reference to a detached entry if another thread is already removing it. */
static VOID finishRemoval(WH_DEBUG_REGISTRATION *entry, BOOLEAN wait)
{
    KIRQL old;
    BOOLEAN dispose;
    if (wait) KeWaitForSingleObject(&entry->Idle, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    dispose = (BOOLEAN)(--entry->References == 0);
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (dispose) WhFree(entry);
}

NTSTATUS NTAPI WhCov2DbgSetDebugPrintCallback(WH_DEBUG_PRINT_CALLBACK callback, BOOLEAN enable)
{
    WH_DEBUG_REGISTRATION *entry, **position;
    KIRQL old;
    BOOLEAN wait;
    if (!callback) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return STATUS_INVALID_DEVICE_STATE;

    if (enable == TRUE) {
        entry = WhAlloc(NonPagedPool, sizeof(*entry));
        if (!entry) return STATUS_INSUFFICIENT_RESOURCES;
        entry->Next = NULL;
        entry->Callback = callback;
        entry->Active = 0;
        entry->References = 1;
        KeInitializeEvent(&entry->Idle, NotificationEvent, TRUE);

        KeAcquireSpinLock(&WhGlobalLock, &old);
        entry->Module = WhHostedModuleLocked((PVOID)callback);
        if (!entry->Module || entry->Module->Retiring) {
            NTSTATUS status = entry->Module ? STATUS_DELETE_PENDING : STATUS_INVALID_PARAMETER;
            KeReleaseSpinLock(&WhGlobalLock, old);
            WhFree(entry);
            return status;
        }
        entry->Sequence = ++lastSequence;
        for (position = &registrations; *position; position = &(*position)->Next) { }
        *position = entry;
        KeReleaseSpinLock(&WhGlobalLock, old);
        return STATUS_SUCCESS;
    }

    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (position = &registrations; (entry = *position) != NULL; position = &entry->Next)
        if (entry->Callback == callback) break;
    if (!entry) {
        KeReleaseSpinLock(&WhGlobalLock, old);
        return STATUS_NOT_FOUND;
    }
    wait = entry->Active != 0;
    if (wait && (old > APC_LEVEL || dispatching(KeGetCurrentThread()))) {
        KeReleaseSpinLock(&WhGlobalLock, old);
        return STATUS_INVALID_DEVICE_STATE;
    }
    detach(position);
    KeReleaseSpinLock(&WhGlobalLock, old);
    finishRemoval(entry, wait);
    return STATUS_SUCCESS;
}

static VOID endCallback(WH_DEBUG_CALL *call)
{
    WH_DEBUG_REGISTRATION *entry = call->Current;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    call->Current = NULL;
    if (!--entry->Active) KeSetEvent(&entry->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&WhGlobalLock, old);
}

static VOID endPrint(WH_DEBUG_CALL *call)
{
    WH_DEBUG_CALL **position;
    KIRQL old;
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (position = &calls; *position != call; position = &(*position)->Next) { }
    *position = call->Next;
    KeReleaseSpinLock(&WhGlobalLock, old);
}

VOID WhCov2DebugPrint(PCHAR buffer, USHORT length, ULONG component, ULONG level)
{
    WH_DEBUG_CALL call;
    WH_DEBUG_REGISTRATION *entry;
    ULONGLONG sequence;
    STRING output;
    KIRQL old;
    if (KeGetCurrentIrql() > DISPATCH_LEVEL) return;
    call.Thread = KeGetCurrentThread();
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (!registrations || dispatching(call.Thread)) {
        KeReleaseSpinLock(&WhGlobalLock, old);
        return;
    }
    sequence = lastSequence;
    call.Current = NULL;
    call.Pending = registrations;
    call.Next = calls;
    calls = &call;
    KeReleaseSpinLock(&WhGlobalLock, old);

#ifndef WH_COV2D_TEST
    __try {
#endif
        for (;;) {
            WH_DRIVER *owner;
            KeAcquireSpinLock(&WhGlobalLock, &old);
            entry = call.Pending;
            if (!entry || entry->Sequence > sequence) {
                KeReleaseSpinLock(&WhGlobalLock, old);
                break;
            }
            call.Pending = entry->Next;
            /* Take the work hold before the driver can detach its image.
             * Unload and deregistration both drain their admitted calls. */
            if (entry->Module->Retiring ||
                !WhTryHoldDriverWorkLocked((PVOID)entry->Callback, &owner)) {
                KeReleaseSpinLock(&WhGlobalLock, old);
                continue;
            }
            if (!entry->Active++) KeResetEvent(&entry->Idle);
            call.Current = entry;
            KeReleaseSpinLock(&WhGlobalLock, old);

            output.Buffer = buffer;
            output.Length = output.MaximumLength = length;
#ifndef WH_COV2D_TEST
            __try {
#endif
                entry->Callback(&output, component, level);
#ifndef WH_COV2D_TEST
            } __finally {
                WhDropDriverWork(owner);
            }
#else
            WhDropDriverWork(owner);
#endif
            endCallback(&call);
        }
#ifndef WH_COV2D_TEST
    } __finally {
        if (call.Current) endCallback(&call);
        endPrint(&call);
    }
#else
    endPrint(&call);
#endif
}

/* Called after closing module admission. Drain both listed callbacks and
 * calls whose deregistration is already waiting on another thread. */
VOID WhCov2ForgetDebugPrint(WH_MODULE *module)
{
    WH_DEBUG_REGISTRATION *entry, **position;
    WH_DEBUG_CALL *call;
    KIRQL old;
    BOOLEAN wait;
    for (;;) {
        KeAcquireSpinLock(&WhGlobalLock, &old);
        for (position = &registrations; (entry = *position) != NULL; position = &entry->Next)
            if (entry->Module == module) break;
        if (entry) {
            wait = entry->Active != 0;
            detach(position);
        } else {
            for (call = calls; call; call = call->Next) {
                if (call->Current && call->Current->Module == module) {
                    entry = call->Current;
                    ++entry->References;
                    break;
                }
            }
            wait = entry != NULL;
        }
        KeReleaseSpinLock(&WhGlobalLock, old);
        if (!entry) return;
        finishRemoval(entry, wait);
    }
}
