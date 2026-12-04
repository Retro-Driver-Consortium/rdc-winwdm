/* AVStream callback completion and METHOD_NEITHER capture (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

NTSTATUS WkAvsComplete(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    AVS_TRACE(("host: AVStream complete IRP %p status %08lx\n", irp, (ULONG)status));
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    AVS_TRACE(("host: AVStream IoCompleteRequest returned\n"));
    return status;
}

VOID WkAvsUnmap(PMDL mdl, PVOID mapped)
{
    if (!mdl) return;
    if (mapped) {
        AVS_TRACE(("host: AVStream MmUnmapLockedPages map %p MDL %p\n", mapped, mdl));
        MmUnmapLockedPages(mapped, mdl);
        AVS_TRACE(("host: AVStream MmUnmapLockedPages returned MDL %p\n", mdl));
    }
    if (mdl->MdlFlags & MDL_PAGES_LOCKED) {
        AVS_TRACE(("host: AVStream MmUnlockPages MDL %p\n", mdl));
        MmUnlockPages(mdl);
        AVS_TRACE(("host: AVStream MmUnlockPages returned MDL %p\n", mdl));
    }
    AVS_TRACE(("host: AVStream IoFreeMdl MDL %p\n", mdl));
    IoFreeMdl(mdl);
    AVS_TRACE(("host: AVStream IoFreeMdl returned\n"));
}

#if defined(WK_AVS_NATIVE) && !defined(WK_AVS_TEST)
typedef PVOID (NTAPI *AVS_MAP_SAFE)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE,
                                     PVOID, ULONG, MM_PAGE_PRIORITY);
PVOID WkW120AvsSafeMapRoutine(VOID);

static NTSTATUS nativeMap(PMDL pages, KPROCESSOR_MODE mode, LOCK_OPERATION operation, PVOID *va)
{
    AVS_MAP_SAFE map = (AVS_MAP_SAFE)WkW120AvsSafeMapRoutine();
    /* Windows 2000 DDK ntddk.h: KernelMode MmMapLockedPages may bugcheck
     * on exhaustion. Use the non-bugchecking form when the kernel has it. */
    if (!map) return STATUS_NOT_SUPPORTED;
    __try {
        MmProbeAndLockPages(pages, mode, operation);
        if (pages->MdlFlags & MDL_PAGES_LOCKED)
            *va = map(pages, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
        else
            return STATUS_INVALID_USER_BUFFER;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return *va ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}
#endif

NTSTATUS WkAvsMap(PVOID address, ULONG length, KPROCESSOR_MODE mode, LOCK_OPERATION operation,
                  PMDL *mdl, PVOID *mapped, PVOID *result)
{
#ifndef WK_AVS_EARLY_NT
    PMDL pages;
    PVOID va = NULL;
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
    NTSTATUS status;
#endif
#endif
    *mdl = NULL;
    *mapped = NULL;
    *result = NULL;
    if (!address || (ULONG_PTR)address > ~(ULONG_PTR)0 - length) return STATUS_INVALID_USER_BUFFER;
    if (mode == KernelMode) {
        *result = address;
        return STATUS_SUCCESS;
    }
#ifdef WK_AVS_EARLY_NT
    return STATUS_INVALID_USER_BUFFER;
#else
    if (KeGetCurrentIrql() > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
#if !defined(WK_AVS_TEST) && !defined(WK_AVS_NATIVE)
    if ((ULONG_PTR)address >= 0x7fff0000UL || length > 0x7fff0000UL - (ULONG_PTR)address)
        return STATUS_INVALID_USER_BUFFER;
#endif
    pages = IoAllocateMdl(address, length, FALSE, FALSE, NULL);
    if (!pages) return STATUS_INSUFFICIENT_RESOURCES;
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
#ifdef WK_AVS_NATIVE_TEST
    status = WkAvsTestNativeMap(pages, mode, operation, &va);
#else
    status = nativeMap(pages, mode, operation, &va);
#endif
    if (!NT_SUCCESS(status)) {
        WkAvsUnmap(pages, va);
        return status;
    }
#else
    AvsProbePages(pages, mode, operation);
    if (!(pages->MdlFlags & MDL_PAGES_LOCKED)) {
        IoFreeMdl(pages);
        return STATUS_INVALID_USER_BUFFER;
    }
    va = MmMapLockedPages(pages, KernelMode);
    if (!va) {
        WkAvsUnmap(pages, NULL);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
#endif
    *mdl = pages;
    *mapped = va;
    /* Early NT maps the page base. Later kernels can include ByteOffset. */
    *result = (PUCHAR)((ULONG_PTR)va & ~(ULONG_PTR)(PAGE_SIZE - 1)) + pages->ByteOffset;
    return STATUS_SUCCESS;
#endif
}

NTSTATUS WkAvsCapture(AVS_REQUEST *request)
{
    PIRP irp = request->Outer;
    PIO_STACK_LOCATION outer = IoGetCurrentIrpStackLocation(irp);
    PIO_STACK_LOCATION inner = IoGetCurrentIrpStackLocation(request->Inner);
    ULONG input, output;
    NTSTATUS status;
    if (outer->MajorFunction != IRP_MJ_DEVICE_CONTROL) return STATUS_INVALID_DEVICE_REQUEST;
    input = outer->Parameters.DeviceIoControl.InputBufferLength;
    output = outer->Parameters.DeviceIoControl.OutputBufferLength;
    if (input > AVS_MAX_BUFFER || output > AVS_MAX_BUFFER) return STATUS_INVALID_BUFFER_SIZE;
    if (input) {
        PMDL mdl = NULL;
        PVOID mapped = NULL, address;
        request->Input = WkAvsAlloc(input);
        if (!request->Input) return STATUS_INSUFFICIENT_RESOURCES;
        status = WkAvsMap(outer->Parameters.DeviceIoControl.Type3InputBuffer, input, irp->RequestorMode,
                     IoReadAccess, &mdl, &mapped, &address);
        if (!NT_SUCCESS(status)) return status;
        RtlCopyMemory(request->Input, address, input);
        WkAvsUnmap(mdl, mapped);
    }
    if (output) {
        ULONG code = outer->Parameters.DeviceIoControl.IoControlCode;
        BOOLEAN readOnly = code == IOCTL_KS_ENABLE_EVENT || code == IOCTL_KS_DISABLE_EVENT;
        if (code == IOCTL_KS_PROPERTY && input >= sizeof(KSPROPERTY)) {
            PKSPROPERTY property = request->Input;
            readOnly = (property->Flags & KSPROPERTY_TYPE_SET) != 0;
        } else if (code == IOCTL_KS_ENABLE_EVENT && input >= sizeof(KSIDENTIFIER)) {
            PKSIDENTIFIER event = request->Input;
            ULONG op = event->Flags & ~KSEVENT_TYPE_TOPOLOGY;
            readOnly = op != KSEVENT_TYPE_SETSUPPORT && op != KSEVENT_TYPE_BASICSUPPORT;
        }
        request->Output = WkAvsAlloc(output);
        if (!request->Output) return STATUS_INSUFFICIENT_RESOURCES;
        status = WkAvsMap(irp->UserBuffer, output, irp->RequestorMode, readOnly ? IoReadAccess : IoModifyAccess,
                     &request->OutMdl, &request->OutMap, &request->OutAddress);
        if (!NT_SUCCESS(status)) return status;
        RtlCopyMemory(request->Output, request->OutAddress, output);
        request->OutLength = output;
        if (readOnly) request->OutAddress = NULL;
    }
    inner->Parameters.DeviceIoControl.Type3InputBuffer = request->Input;
    request->Inner->UserBuffer = request->Output;
    request->Inner->AssociatedIrp.SystemBuffer = request->Output;
    return STATUS_SUCCESS;
}

AVS_REQUEST *WkAvsAllocateRequest(VOID)
{
    AVS_REQUEST *request = WkAvsAlloc(sizeof(*request));
    if (!request) return NULL;
    request->Inner = IoAllocateIrp(1, FALSE);
    if (!request->Inner) { WkAvsFree(request); return NULL; }
    KeInitializeSpinLock(&request->Lock);
    return request;
}

VOID WkAvsFreeRequest(AVS_REQUEST *request)
{
    if (!request) return;
    AVS_TRACE(("host: AVStream free request %p object %p inner IRP %p\n",
               request, request->Object, request->Inner));
    WkAvsFreeStream(request);
    WkAvsUnmap(request->OutMdl, request->OutMap);
    WkAvsFree(request->Output);
    WkAvsFree(request->Input);
    AVS_TRACE(("host: AVStream IoFreeIrp inner IRP %p request %p\n", request->Inner, request));
    IoFreeIrp(request->Inner);
    AVS_TRACE(("host: AVStream IoFreeIrp returned request %p\n", request));
    WkAvsFree(request);
}

static VOID disarmCancel(AVS_REQUEST *request)
{
    KIRQL old;
    if (!request->CancelArmed) return;
    AVS_TRACE(("host: AVStream disarm cancel request %p outer IRP %p\n", request, request->Outer));
    IoAcquireCancelSpinLock(&old);
    IoSetCancelRoutine(request->Outer, NULL);
    request->Outer->Tail.Overlay.DriverContext[0] = NULL;
    IoReleaseCancelSpinLock(old);
    AVS_TRACE(("host: AVStream cancel disarmed request %p\n", request));
}

/* Request teardown can take the filter mutex and unmap buffers. It runs
 * at PASSIVE_LEVEL on the dispatching thread or in finishWork. The IRP
 * completion routine only records completion and schedules the worker. */
static NTSTATUS finish(AVS_REQUEST *request, NTSTATUS status)
{
    PIRP outer = request->Outer;
    AVS_OBJECT *object = request->Object;
    BOOLEAN streaming = request->StreamCompleting, creating, controlling;
    disarmCancel(request);
    if (request->Finish) status = request->Finish(request, status);
    if (outer && status != STATUS_PENDING) outer->IoStatus.Information = request->Inner->IoStatus.Information;
    creating = request->CreateRundown;
    controlling = request->ControlRundown;
    WkAvsFreeRequest(request);
    if (creating) WkAvsCreateDone(object->Device);
    if (controlling) WkAvsControlDone(object->Device);
    if (streaming) {
        if (outer && status != STATUS_PENDING) WkAvsComplete(outer, status);
        WkAvsStreamReturned(object);
    }
    AVS_TRACE(("host: AVStream finish request release object %p\n", object));
    WkAvsDereference(object);
    return streaming || !outer || status == STATUS_PENDING ? status : WkAvsComplete(outer, status);
}

static VOID NTAPI finishWork(PVOID context)
{
    AVS_REQUEST *request = context;
    AVS_TRACE(("host: AVStream finish worker request %p inner IRP %p\n", request, request->Inner));
    finish(request, request->Inner->IoStatus.Status);
}

/* Completion and dispatch can cross at DISPATCH_LEVEL, including completion
 * before the handler has returned STATUS_PENDING. The worker takes over only
 * after the handler has returned and cancellation has left the child IRP. */
static BOOLEAN ready(AVS_REQUEST *request)
{
    if (!request->Returned || !request->Completed || request->CancelRunning ||
        request->WorkQueued) return FALSE;
    request->WorkQueued = TRUE;
    return TRUE;
}

static NTSTATUS NTAPI innerDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    AVS_REQUEST *request = context;
    BOOLEAN queue;
    KIRQL old;
    (void)device;
    (void)irp;
    KeAcquireSpinLock(&request->Lock, &old);
    request->Completed = TRUE;
    queue = ready(request);
    KeReleaseSpinLock(&request->Lock, old);
    if (queue) ExQueueWorkItem(&request->Work, DelayedWorkQueue);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static VOID bindRequest(AVS_REQUEST *request, AVS_OBJECT *object, AVS_FINISH done)
{
    PIRP inner = request->Inner;
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(inner);
    next->Control = 0;
    IoSetCompletionRoutine(inner, innerDone, request, TRUE, TRUE, TRUE);
    IoSetNextIrpStackLocation(inner);
    inner->Tail.Overlay.OriginalFileObject = next->FileObject;
    inner->IoStatus.Status = STATUS_SUCCESS;
    request->Object = object;
    request->File = next->FileObject;
    request->Finish = done;
    ExInitializeWorkItem(&request->Work, finishWork, request);
    WkAvsReference(object);
}

VOID WkAvsBindRequest(AVS_REQUEST *request, AVS_OBJECT *object, PIRP irp, AVS_FINISH done)
{
    PIRP inner = request->Inner;
    *IoGetNextIrpStackLocation(inner) = *IoGetCurrentIrpStackLocation(irp);
    inner->RequestorMode = irp->RequestorMode;
    inner->Tail.Overlay.Thread = irp->Tail.Overlay.Thread;
    request->Outer = irp;
    bindRequest(request, object, done);
}

VOID WkAvsBindInternalClose(AVS_REQUEST *request, AVS_OBJECT *object, AVS_FINISH done)
{
    PIRP inner = request->Inner;
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(inner);
    next->MajorFunction = IRP_MJ_CLOSE;
    next->FileObject = object->File;
    next->DeviceObject = object->Device->Public.Device.FunctionalDeviceObject;
    inner->RequestorMode = KernelMode;
    bindRequest(request, object, done);
}

AVS_REQUEST *WkAvsNewRequest(AVS_OBJECT *object, PIRP irp, AVS_FINISH done)
{
    AVS_REQUEST *request = WkAvsAllocateRequest();
    if (request) WkAvsBindRequest(request, object, irp, done);
    return request;
}

AVS_REQUEST *WkAvsRequestFromIrp(PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    return irp->CurrentLocation <= irp->StackCount && stack->CompletionRoutine == innerDone ?
           stack->Context : NULL;
}

VOID NTAPI KsCompletePendingRequest(PIRP irp)
{
    if (irp && WkAvsRequestFromIrp(irp)) {
        AVS_TRACE(("host: AVStream complete inner IRP %p\n", irp));
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        AVS_TRACE(("host: AVStream inner IoCompleteRequest returned\n"));
    }
}

NTSTATUS WkAvsReturnRequest(AVS_REQUEST *request, NTSTATUS status)
{
    KIRQL old;
    BOOLEAN queue = FALSE, asynchronous;
    KeAcquireSpinLock(&request->Lock, &old);
    /* Even a synchronous handler result can own mappings and callbacks
     * whose teardown must run on a passive thread. */
    asynchronous = status == STATUS_PENDING || request->CancelRunning || old != PASSIVE_LEVEL;
    if (asynchronous) {
        if (request->Outer) IoMarkIrpPending(request->Outer);
        if (status != STATUS_PENDING && !request->Completed) {
            request->Inner->IoStatus.Status = status;
            request->Completed = TRUE;
        }
        request->Returned = TRUE;
        queue = ready(request);
    } else {
        if (request->Completed) status = request->Inner->IoStatus.Status;
        request->Completed = TRUE;
        request->WorkQueued = TRUE;
    }
    KeReleaseSpinLock(&request->Lock, old);
    if (!asynchronous) return finish(request, status);
    if (queue) ExQueueWorkItem(&request->Work, DelayedWorkQueue);
    return STATUS_PENDING;
}

BOOLEAN WkAvsAdmit(AVS_REQUEST *request)
{
    AVS_OBJECT *object = request->Object;
    BOOLEAN admit;
    WkAvsLock(&object->Device->Control);
    WkAvsLock(&object->Filter->Control);
    admit = !object->Cleaning && WkAvsDeviceReady(object->Device);
    if (admit) {
        if (!request->Stream) {
            AVS_OBJECT *device = object->Device;
            request->ControlRundown = TRUE;
            if (!device->Controls++) KeResetEvent(&device->ControlIdle);
        }
        if (!object->Active++) KeResetEvent(&object->Idle);
        InsertTailList(&object->Requests, &request->Link);
    }
    WkAvsUnlock(&object->Filter->Control);
    WkAvsUnlock(&object->Device->Control);
    return admit;
}

NTSTATUS WkAvsFinishControl(AVS_REQUEST *request, NTSTATUS status)
{
    static const GUID pinSet = { STATIC_KSPROPSETID_Pin };
    AVS_OBJECT *object = request->Object;
    PIRP irp = request->Inner;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(request->Outer);
    ULONG_PTR bytes = irp->IoStatus.Information;
    if (request->Registration) status = WkAvsFinishEvent(request, status);
    if (status == STATUS_BUFFER_TOO_SMALL && bytes > request->OutLength &&
        object->Type == AvsFilter && stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_KS_PROPERTY &&
        request->Input && stack->Parameters.DeviceIoControl.InputBufferLength >= sizeof(KSP_PIN)) {
        const KSPROPERTY *p = request->Input;
        /* Carry a minidriver's range list size through the NT I/O manager
         * as a warning. No list bytes are available to copy. */
        if (p->Flags == KSPROPERTY_TYPE_GET && WkAvsGuid(&p->Set, &pinSet) &&
            (p->Id == KSPROPERTY_PIN_DATARANGES || p->Id == KSPROPERTY_PIN_CONSTRAINEDDATARANGES))
            status = STATUS_BUFFER_OVERFLOW;
    }
    if (request->OutAddress && NT_SUCCESS(status)) {
        if (bytes > request->OutLength) {
            status = STATUS_INVALID_BUFFER_SIZE;
            irp->IoStatus.Information = 0;
        } else if (bytes) RtlCopyMemory(request->OutAddress, request->Output, bytes);
    }
    WkAvsLock(&object->Filter->Control);
    RemoveEntryList(&request->Link);
    if (!--object->Active) {
        KeSetEvent(&object->Idle, IO_NO_INCREMENT, FALSE);
        WkAvsScheduleClose(object);
    }
    WkAvsUnlock(&object->Filter->Control);
    return status;
}

static VOID cancelInner(AVS_REQUEST *request)
{
    BOOLEAN queue;
    KIRQL old;
    AVS_TRACE(("host: AVStream cancel request %p inner IRP %p routine %p\n",
               request, request->Inner, (PVOID)request->Cancel));
    if (request->Cancel) request->Cancel(request);
    else IoCancelIrp(request->Inner);
    AVS_TRACE(("host: AVStream cancellation returned request %p\n", request));
    KeAcquireSpinLock(&request->Lock, &old);
    request->CancelRunning = FALSE;
    queue = ready(request);
    KeReleaseSpinLock(&request->Lock, old);
    if (queue) ExQueueWorkItem(&request->Work, DelayedWorkQueue);
}

static BOOLEAN claimCancel(AVS_REQUEST *request)
{
    KIRQL old;
    BOOLEAN taken = FALSE;
    KeAcquireSpinLock(&request->Lock, &old);
    if (!request->CancelSent && !request->Completed)
        taken = request->CancelSent = request->CancelRunning = TRUE;
    KeReleaseSpinLock(&request->Lock, old);
    return taken;
}

static VOID NTAPI cancelOuter(PDEVICE_OBJECT device, PIRP irp)
{
    AVS_REQUEST *request = irp->Tail.Overlay.DriverContext[0];
    BOOLEAN taken = claimCancel(request);
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    if (taken) cancelInner(request);
}

BOOLEAN WkAvsArmCancel(AVS_REQUEST *request)
{
    PIRP irp = request->Outer;
    KIRQL old;
    BOOLEAN cancelled;
    IoAcquireCancelSpinLock(&old);
    cancelled = irp->Cancel;
    if (!cancelled) {
        irp->Tail.Overlay.DriverContext[0] = request;
        IoSetCancelRoutine(irp, cancelOuter);
        request->CancelArmed = TRUE;
    }
    IoReleaseCancelSpinLock(old);
    return !cancelled;
}

VOID WkAvsCancelRequestsOfType(AVS_OBJECT *object, BOOLEAN streamOnly)
{
    for (;;) {
        AVS_REQUEST *request = NULL;
        PLIST_ENTRY link;
        WkAvsLock(&object->Filter->Control);
        for (link = object->Requests.Flink; link != &object->Requests; link = link->Flink) {
            AVS_REQUEST *candidate = CONTAINING_RECORD(link, AVS_REQUEST, Link);
            if ((!streamOnly || candidate->Stream) && claimCancel(candidate)) { request = candidate; break; }
        }
        WkAvsUnlock(&object->Filter->Control);
        if (!request) return;
        cancelInner(request);
    }
}

VOID WkAvsCancelRequests(AVS_OBJECT *object)
{
    WkAvsCancelRequestsOfType(object, FALSE);
}
