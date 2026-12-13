/* XP IRP forms over native I/O, with an image hold supplied by the caller.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPIRP_H
#define WK_WDXPIRP_H

/* 4.1: a completion routine that sets an event, as the backends' form. */
static NTSTATUS NTAPI WkW120ForwardCompletion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent((PRKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static BOOLEAN NTAPI W120_IoForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT event;
    NTSTATUS status;
    /* The next location is CurrentLocation - 1, which must be at least 1. */
    if (irp->CurrentLocation <= 1)
        return FALSE;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, WkW120ForwardCompletion, &event, TRUE, TRUE, TRUE);
    status = IofCallDriver(device, irp);
    if (status == STATUS_PENDING)
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
    return TRUE;
}

/* The completion holds the image through the callback and device
 * dereference. Owed frees always go to the static work item (record
 * 0083, section 3.3). */
typedef struct {
    PIO_COMPLETION_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT Device;
    PVOID Image;
    BOOLEAN OnSuccess, OnError, OnCancel;
} WK_W120_COMPLETION;

/* Installed for every outcome, so that the context and the device's
 * reference are always given back; the driver's routine runs only for the
 * outcomes it asked for, and for the others the wrapper does what the I/O
 * manager does when it skips a routine: the pending mark carried up. */
static NTSTATUS NTAPI WkW120Completion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WK_W120_COMPLETION *completion = context;
    NTSTATUS status = STATUS_SUCCESS;
    BOOLEAN run;
    PVOID image = completion->Image;
    /* The I/O manager runs a routine when the status-selected flag or the
     * cancellation flag matches, not when one of the two replaces the other. */
    run = (NT_SUCCESS(irp->IoStatus.Status) ? completion->OnSuccess : completion->OnError)
        || (irp->Cancel && completion->OnCancel);
    if (run)
        status = completion->Routine(device, irp, completion->Context);
    else if (irp->PendingReturned && irp->CurrentLocation <= irp->StackCount)
        IoMarkIrpPending(irp);
    ObfDereferenceObject(completion->Device);
    ExFreePool(completion);
    WkXpReleaseCompletionImage(image);
    return status;
}

/* The routine installed: WkW120Completion, or an includer's entry that wraps it (ndis/wkn6xp2.c). */
#ifndef WK_XP_COMPLETION_ENTRY
#define WK_XP_COMPLETION_ENTRY WkW120Completion
#endif

static NTSTATUS NTAPI W120_IoSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp,
    PIO_COMPLETION_ROUTINE routine, PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    WK_W120_COMPLETION *completion;
    if (!routine) {
        IoSetCompletionRoutine(irp, NULL, NULL, success, error, cancel);
        return STATUS_SUCCESS;
    }
    completion = ExAllocatePoolWithTag(NonPagedPool, sizeof(*completion), WK_W120_TAG);
    if (!completion)
        return STATUS_INSUFFICIENT_RESOURCES;
    if (!WkXpHoldCompletionImage(device, &completion->Image)) {
        ExFreePool(completion);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    completion->Routine = routine;
    completion->Context = context;
    completion->Device = device;
    completion->OnSuccess = success;
    completion->OnError = error;
    completion->OnCancel = cancel;
    ObfReferenceObject(device);
    IoSetCompletionRoutine(irp, WK_XP_COMPLETION_ENTRY, completion, TRUE, TRUE, TRUE);
    return STATUS_SUCCESS;
}

#endif
