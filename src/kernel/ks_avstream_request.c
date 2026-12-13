/* AVStream callback completion and METHOD_NEITHER capture (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "ks_avstream_trace.h"

#if defined(WK_AVS_NATIVE) && !defined(WK_AVS_TEST)
PVOID WkW120AvsSafeMapRoutine(VOID);
BOOLEAN WkW120AvsUses9xMapper(VOID);
PVOID WkAvsMap9xPages(PMDL mdl);
VOID WkAvsUnmap9xPages(PMDL mdl);
#endif

NTSTATUS WkAvsComplete(PIRP irp, NTSTATUS status)
{
#ifdef WK_AVS_QEMU_TRACE
    ULONG irpAddress = (ULONG)(ULONG_PTR)irp;
#endif
    irp->IoStatus.Status = status;
    AVS_TRACE(("host: AVStream complete IRP %p status %08lx\n", irp, (ULONG)status));
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    WkAvsTraceValue("AVStream: IoCompleteRequest returned IRP=0x", irpAddress);
    AVS_TRACE(("host: AVStream IoCompleteRequest returned\n"));
    return status;
}

#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
/* The 98 family's user mapper (WKW120.VXD through the AVStream bridge,
 * record 0050, section 4): a user range locked in the requesting thread
 * under a global alias, and its unlock, valid in any context. */
BOOLEAN WkAvsHasUserMapper(VOID);
PVOID WkAvsUserLock(PVOID address, ULONG bytes, BOOLEAN write);
VOID WkAvsUserUnlock(PVOID alias, ULONG bytes);
#endif

VOID WkAvsUnmap(PMDL mdl, PVOID mapped)
{
    if (!mdl) return;
    WkAvsTraceValue("AVStream: releasing MDL 0x", (ULONG_PTR)mdl);
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
    /* Only the user mapper's MDL is mapped without MDL_PAGES_LOCKED: it
     * holds the span; the alias holds the pages. */
    if (mapped && !(mdl->MdlFlags & MDL_PAGES_LOCKED)) {
        AVS_TRACE(("host: AVStream user alias unlock %p MDL %p\n", mapped, mdl));
        WkAvsUserUnlock(mapped, mdl->ByteCount);
        IoFreeMdl(mdl);
        return;
    }
#endif
#if defined(WK_AVS_NATIVE) && !defined(WK_AVS_TEST)
    /* Without the system's mapper, a probed MDL holds the reserved 98-family
     * alias, if any. */
    if (!WkW120AvsSafeMapRoutine()) {
        WkAvsUnmap9xPages(mdl);
        return;
    }
#endif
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

#if (defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)) && !defined(WK_AVS_EARLY_NT)
/* The user mapper serves where the system gives no
 * MmMapLockedPagesSpecifyCache: the whole 98 family (record 0050,
 * section 4). */
static BOOLEAN aliasMapper(VOID)
{
#ifdef WK_AVS_NATIVE_TEST
    return WkAvsHasUserMapper();
#else
    return !WkW120AvsSafeMapRoutine() && WkAvsHasUserMapper();
#endif
}
#endif

#if defined(WK_AVS_NATIVE) && !defined(WK_AVS_TEST)
typedef PVOID (NTAPI *AVS_MAP_SAFE)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE,
                                     PVOID, ULONG, MM_PAGE_PRIORITY);

static NTSTATUS nativeMap(PMDL pages, KPROCESSOR_MODE mode, LOCK_OPERATION operation, PVOID *va)
{
    AVS_MAP_SAFE map = (AVS_MAP_SAFE)WkW120AvsSafeMapRoutine();
    /* Windows 2000 DDK ntddk.h: KernelMode MmMapLockedPages may bugcheck
     * on exhaustion. Use the non-bugchecking form when the kernel has it. */
    if (!map && !WkW120AvsUses9xMapper()) return STATUS_NOT_SUPPORTED;
    if (!map && KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    __try {
        MmProbeAndLockPages(pages, mode, operation);
        if (pages->MdlFlags & MDL_PAGES_LOCKED)
            *va = map ? map(pages, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) : WkAvsMap9xPages(pages);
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
    pages->MappedSystemVa = NULL;
    WkAvsTraceValue("AVStream: allocated MDL 0x", (ULONG_PTR)pages);
#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
    if (aliasMapper()) {
        /* A range the mapper refuses (outside the Win32 arenas, a page not
         * present, not user or not writable, or not lockable) is the
         * probe's failure, as MmProbeAndLockPages raises it. */
        va = WkAvsUserLock(address, length, (BOOLEAN)(operation != IoReadAccess));
        if (!va) {
            IoFreeMdl(pages);
            return STATUS_ACCESS_VIOLATION;
        }
        *mdl = pages;
        *mapped = va;
        *result = va;           /* the alias keeps the byte offset */
        return STATUS_SUCCESS;
    }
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
    WkAvsTraceValue("AVStream: finish disarm request=0x", (ULONG)(ULONG_PTR)request);
    disarmCancel(request);
    WkAvsTraceValue("AVStream: finish callback request=0x", (ULONG)(ULONG_PTR)request);
    if (request->Finish) status = request->Finish(request, status);
    if (outer && status != STATUS_PENDING) outer->IoStatus.Information = request->Inner->IoStatus.Information;
    creating = request->CreateRundown;
    controlling = request->ControlRundown;
    WkAvsTraceValue("AVStream: finish free request=0x", (ULONG)(ULONG_PTR)request);
    WkAvsFreeRequest(request);
    if (creating) WkAvsCreateDone(object->Device);
    if (controlling) WkAvsControlDone(object->Device);
    if (streaming) {
        WkAvsTraceValue("AVStream: finish stream outer IRP=0x", (ULONG)(ULONG_PTR)outer);
        WkAvsTraceValue("AVStream: finish stream status=0x", status);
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
    WkAvsTraceValue("AVStream: finishWork request=0x", (ULONG)(ULONG_PTR)request);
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

/* Read the flags while the request lock still holds the worker off. */
#ifdef WK_AVS_QEMU_TRACE
static VOID traceWork(const char *where, AVS_REQUEST *request, BOOLEAN queue)
{
    WkAvsTraceValue(where, (ULONG)(ULONG_PTR)request);
    WkAvsTraceValue("AVStream: work outer IRP=0x", (ULONG)(ULONG_PTR)request->Outer);
    WkAvsTraceValue("AVStream: work flags (Returned/Completed/CancelRunning/WorkQueued/queue = bits 0..4)=0x",
        (request->Returned ? 1 : 0) | (request->Completed ? 2 : 0) |
        (request->CancelRunning ? 4 : 0) | (request->WorkQueued ? 8 : 0) | (queue ? 16 : 0));
}
#else
#define traceWork(where, request, queue) ((void)0)
#endif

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
    traceWork("AVStream: innerDone request=0x", request, queue);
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

/* XP SP3 ks.sys 0x12efb: a create that succeeded and every major other
 * than create and close is completed with IO_NO_INCREMENT; a failed create
 * or a close goes to the object's close. Here creates and closes reach a
 * minidriver only as the library's own requests, whose completion does that
 * close work; the IRPs of the device's PnP callbacks (Start, QueryStop,
 * QueryRemove left pending) are completed as XP does. XP faults on NULL. */
VOID NTAPI KsCompletePendingRequest(PIRP irp)
{
#ifdef WK_AVS_QEMU_TRACE
    ULONG irpAddress = (ULONG)(ULONG_PTR)irp;
#endif
    if (!irp) return;
    if (WkAvsRequestFromIrp(irp)) {
        AVS_TRACE(("host: AVStream complete inner IRP %p\n", irp));
        WkAvsTraceValue("AVStream: complete tagged inner IRP=0x", (ULONG)(ULONG_PTR)irp);
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        WkAvsTraceValue("AVStream: inner IoCompleteRequest returned IRP=0x", irpAddress);
        AVS_TRACE(("host: AVStream inner IoCompleteRequest returned\n"));
        return;
    }
    AVS_TRACE(("host: AVStream complete pending IRP %p\n", irp));
    WkAvsTraceValue("AVStream: complete untagged inner IRP=0x", (ULONG)(ULONG_PTR)irp);
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    WkAvsTraceValue("AVStream: pending IoCompleteRequest returned IRP=0x", irpAddress);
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
        traceWork("AVStream: WkAvsReturnRequest request=0x", request, queue);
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
    WkAvsLockControl(&object->Device->Control);
    WkAvsLockControl(&object->Filter->Control);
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
    WkAvsUnlockControl(&object->Filter->Control);
    WkAvsUnlockControl(&object->Device->Control);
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
    WkAvsLockControl(&object->Filter->Control);
    RemoveEntryList(&request->Link);
    if (!--object->Active) {
        KeSetEvent(&object->Idle, IO_NO_INCREMENT, FALSE);
        WkAvsScheduleClose(object);
    }
    WkAvsUnlockControl(&object->Filter->Control);
    return status;
}

static VOID cancelInner(AVS_REQUEST *request)
{
    BOOLEAN queue;
    KIRQL old;
#ifdef WK_AVS_QEMU_TRACE
    ULONG requestAddress = (ULONG)(ULONG_PTR)request;
#endif
    AVS_TRACE(("host: AVStream cancel request %p inner IRP %p routine %p\n",
               request, request->Inner, (PVOID)request->Cancel));
    if (request->Cancel) request->Cancel(request);
    else IoCancelIrp(request->Inner);
    WkAvsTraceValue("AVStream: cancelInner callback returned request=0x", (ULONG)(ULONG_PTR)request);
    AVS_TRACE(("host: AVStream cancellation returned request %p\n", request));
    KeAcquireSpinLock(&request->Lock, &old);
    request->CancelRunning = FALSE;
    queue = ready(request);
    traceWork("AVStream: cancelInner request=0x", request, queue);
    KeReleaseSpinLock(&request->Lock, old);
    if (queue) {
        ExQueueWorkItem(&request->Work, DelayedWorkQueue);
        WkAvsTraceValue("AVStream: cancelInner ExQueueWorkItem returned request=0x", requestAddress);
    }
}

static BOOLEAN claimCancel(AVS_REQUEST *request)
{
    KIRQL old;
    BOOLEAN taken = FALSE;
    KeAcquireSpinLock(&request->Lock, &old);
    WkAvsTraceValue("AVStream: claimCancel request=0x", (ULONG)(ULONG_PTR)request);
    WkAvsTraceValue("AVStream: claimCancel flags (CancelSent=bit 0, Completed=bit 1)=0x",
        (request->CancelSent ? 1 : 0) | (request->Completed ? 2 : 0));
    if (!request->CancelSent && !request->Completed)
        taken = request->CancelSent = request->CancelRunning = TRUE;
    KeReleaseSpinLock(&request->Lock, old);
    return taken;
}

static VOID NTAPI cancelOuter(PDEVICE_OBJECT device, PIRP irp)
{
    AVS_REQUEST *request = irp->Tail.Overlay.DriverContext[0];
    BOOLEAN taken = claimCancel(request);
#ifdef WK_AVS_QEMU_TRACE
    ULONG requestAddress = (ULONG)(ULONG_PTR)request;
#endif
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    WkAvsTraceValue("AVStream: outer cancel IRP=0x", (ULONG)(ULONG_PTR)irp);
    WkAvsTraceValue(taken ? "AVStream: outer cancel taken request=0x" :
                            "AVStream: outer cancel refused request=0x", requestAddress);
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
        BOOLEAN acquired = WkAvsEnterControl(&object->Filter->Control);
        for (link = object->Requests.Flink; link != &object->Requests; link = link->Flink) {
            AVS_REQUEST *candidate = CONTAINING_RECORD(link, AVS_REQUEST, Link);
            if ((!streamOnly || candidate->Stream) && claimCancel(candidate)) { request = candidate; break; }
        }
        if (acquired) WkAvsUnlockControl(&object->Filter->Control);
        if (!request) return;
        cancelInner(request);
    }
}

VOID WkAvsCancelRequests(AVS_OBJECT *object)
{
    WkAvsCancelRequestsOfType(object, FALSE);
}
