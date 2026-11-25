/* Stage 2 of the VMM backend: the gateway for Win32 programs (design record
 * 0029; record 0004, section 3.12).
 *
 * On Windows 95 a program reaches a hosted driver through \\.\WDMKIT:
 * WK_GATE_OPEN binds the handle it came on to a device found by a name in
 * \?? (a link, an enabled interface), and every later control on that
 * handle not of device type 8337h becomes an IRP_MJ_DEVICE_CONTROL IRP for
 * the device. The control procedure (vxd.asm) gives W32_DEVICEIOCONTROL to
 * WkGateControl first, in the caller's thread: the caller's buffers are
 * checked and copied there, where the program's addresses mean what it
 * meant, and the IRP runs in a WINWDM thread of its own with system buffers
 * only, the caller blocked on a semaphore until it has completed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wk_gate.h"

/* Win32 error codes (winerror.h), the answers VWIN32 passes back. */
#define ERROR_INVALID_FUNCTION_    1UL
#define ERROR_FILE_NOT_FOUND_      2UL
#define ERROR_TOO_MANY_OPEN_FILES_ 4UL
#define ERROR_ACCESS_DENIED_       5UL
#define ERROR_INVALID_HANDLE_      6UL
#define ERROR_NOT_ENOUGH_MEMORY_   8UL
#define ERROR_NOT_READY_           21UL
#define ERROR_GEN_FAILURE_         31UL
#define ERROR_SHARING_VIOLATION_   32UL
#define ERROR_NOT_SUPPORTED_       50UL
#define ERROR_DEV_NOT_EXIST_       55UL
#define ERROR_ALREADY_ASSIGNED_    85UL
#define ERROR_INVALID_PARAMETER_   87UL
#define ERROR_INSUFFICIENT_BUFFER_ 122UL
#define ERROR_INVALID_NAME_        123UL
#define ERROR_BUSY_                170UL
#define ERROR_MORE_DATA_           234UL
#define ERROR_OPERATION_ABORTED_   995UL

/* CreateFile's FILE_OPEN disposition and sharing, as NT's I/O manager puts
 * them in a CREATE's stack location. */
#define WK_FILE_OPEN       1UL
#define WK_FILE_SHARE_RW   3U

/* IO_SECURITY_CONTEXT's layout (ntddk.h): the CREATE's DesiredAccess. */
typedef struct {
    PVOID SecurityQos;
    PVOID AccessState;
    ACCESS_MASK DesiredAccess;
    ULONG FullCreateOptions;
} WK_SECURITY_CONTEXT;
#ifdef WK_VMM
typedef char wkSecurityContextSize[sizeof(WK_SECURITY_CONTEXT) == sizeof(IO_SECURITY_CONTEXT) ? 1 : -1];
typedef char wkDiocSize[sizeof(WK_DIOC) == 48 ? 1 : -1];
#endif

#define ACCESS_READ  1
#define ACCESS_WRITE 2

enum { BIND_FREE, BIND_OPENING, BIND_BOUND };

/* A \\.\WDMKIT handle bound to a device, known by VWIN32's pair. */
typedef struct {
    ULONG Process, Device;             /* tagProcess, hDevice */
    UCHAR State;
    UCHAR Access;
    BOOLEAN Dropped;                   /* closed while its open ran */
    PFILE_OBJECT File;                 /* referenced while BOUND */
} WK_BINDING;

enum { REQUEST_OPEN = 1, REQUEST_CONTROL, REQUEST_RELEASE };

/* One request for a WINWDM thread. Waited for (Semaphore set): the caller
 * frees it once Done; posted (Semaphore 0): the thread frees it. */
typedef struct {
    UCHAR Kind;
    UCHAR Method;
    PFILE_OBJECT File;
    ULONG Code;
    ACCESS_MASK Access;
    PVOID System;                      /* buffered: both ways; direct: the input */
    PVOID Output;                      /* direct: the output, under an MDL */
    ULONG InputBytes, OutputBytes;
    UNICODE_STRING Name, FileName;
    NTSTATUS Status;
    ULONG_PTR Information;
    ULONG Semaphore;
    volatile LONG Done;
} WK_GATE_REQUEST;

static WK_BINDING bindings[WK_GATE_MAX_HANDLES];
static ULONG inFlight;

static VOID copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* ------------------------------------------------------------------ */
/* The caller's memory                                                 */
/* ------------------------------------------------------------------ */

/* A range of the caller's is touched only inside the Win32 arenas and with
 * its pages locked, so that neither an address in the system arena nor a
 * page not committed is ever read or written (section 3.4). */
static BOOLEAN reachable(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    if (!bytes) return TRUE;
    if (!address || !WkPlatCallerRange(address, bytes)) return FALSE;
    if (!WkPlatLockPages((PVOID)address, bytes, write)) return FALSE;
    WkPlatUnlockPages((PVOID)address, bytes);
    return TRUE;
}

static BOOLEAN fetch(PVOID system, ULONG_PTR address, ULONG bytes)
{
    if (!bytes) return TRUE;
    if (!address || !WkPlatCallerRange(address, bytes) || !WkPlatLockPages((PVOID)address, bytes, FALSE))
        return FALSE;
    copy(system, (const VOID *)address, bytes);
    WkPlatUnlockPages((PVOID)address, bytes);
    return TRUE;
}

static BOOLEAN store(ULONG_PTR address, const VOID *system, ULONG bytes)
{
    if (!bytes) return TRUE;
    if (!address || !WkPlatCallerRange(address, bytes) || !WkPlatLockPages((PVOID)address, bytes, TRUE))
        return FALSE;
    copy((PVOID)address, system, bytes);
    WkPlatUnlockPages((PVOID)address, bytes);
    return TRUE;
}

static VOID storeCount(WK_DIOC *p, ULONG count)
{
    if (p->Returned) store(p->Returned, &count, sizeof(count));
}

/* ------------------------------------------------------------------ */
/* Statuses                                                            */
/* ------------------------------------------------------------------ */

ULONG WkGateError(NTSTATUS status)
{
    if (NT_SUCCESS(status)) return 0;
    switch ((ULONG)status) {
    case (ULONG)STATUS_BUFFER_OVERFLOW: return ERROR_MORE_DATA_;
    case (ULONG)STATUS_INVALID_PARAMETER: return ERROR_INVALID_PARAMETER_;
    case (ULONG)STATUS_INVALID_DEVICE_REQUEST:
    case (ULONG)STATUS_NOT_IMPLEMENTED: return ERROR_INVALID_FUNCTION_;
    case (ULONG)STATUS_BUFFER_TOO_SMALL: return ERROR_INSUFFICIENT_BUFFER_;
    case (ULONG)STATUS_NOT_SUPPORTED: return ERROR_NOT_SUPPORTED_;
    case (ULONG)STATUS_ACCESS_DENIED: return ERROR_ACCESS_DENIED_;
    case (ULONG)STATUS_NO_SUCH_DEVICE:
    case (ULONG)STATUS_DEVICE_DOES_NOT_EXIST: return ERROR_DEV_NOT_EXIST_;
    case (ULONG)STATUS_OBJECT_NAME_NOT_FOUND: return ERROR_FILE_NOT_FOUND_;
    case (ULONG)STATUS_DEVICE_NOT_READY: return ERROR_NOT_READY_;
    case (ULONG)STATUS_INSUFFICIENT_RESOURCES: return ERROR_NOT_ENOUGH_MEMORY_;
    case (ULONG)STATUS_CANCELLED: return ERROR_OPERATION_ABORTED_;
    case (ULONG)STATUS_DEVICE_BUSY: return ERROR_BUSY_;
    case (ULONG)STATUS_SHARING_VIOLATION: return ERROR_SHARING_VIOLATION_;
    default: return ERROR_GEN_FAILURE_;
    }
}

/* ------------------------------------------------------------------ */
/* The WINWDM thread's side                                            */
/* ------------------------------------------------------------------ */

static NTSTATUS NTAPI controlDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    WvKeSetEvent(context, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* The IRP stays the gateway's: its completion routine stops it before
 * IofCompleteRequest would copy or free anything, and its buffers are
 * system memory the gateway frees after the caller has copied the answer. */
static VOID sendControl(WK_GATE_REQUEST *r)
{
    PDEVICE_OBJECT top = WvIoGetAttachedDevice(r->File->DeviceObject);
    PIRP irp = WvIoAllocateIrp(top->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    KEVENT done;
    NTSTATUS status;
    PMDL mdl = NULL;
    if (!irp) {
        r->Status = STATUS_INSUFFICIENT_RESOURCES;
        return;
    }
    if (r->Method != METHOD_BUFFERED && r->OutputBytes) {
        mdl = WvIoAllocateMdl(r->Output, r->OutputBytes, FALSE, FALSE, irp);
        if (!mdl) {
            WvIoFreeIrp(irp);
            r->Status = STATUS_INSUFFICIENT_RESOURCES;
            return;
        }
        WvMmBuildMdlForNonPagedPool(mdl);
    }
    irp->RequestorMode = UserMode;
    irp->AssociatedIrp.SystemBuffer = r->System;
    /* No IRP_INPUT_OPERATION and no UserBuffer: nothing is copied to a
     * program's address at completion; the caller copies in its own thread. */
    if (r->System) irp->Flags |= IRP_BUFFERED_IO;
    irp->UserBuffer = NULL;
    irp->Tail.Overlay.OriginalFileObject = r->File;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    next->FileObject = r->File;
    next->Parameters.DeviceIoControl.OutputBufferLength = r->OutputBytes;
    next->Parameters.DeviceIoControl.InputBufferLength = r->InputBytes;
    next->Parameters.DeviceIoControl.IoControlCode = r->Code;
    next->Parameters.DeviceIoControl.Type3InputBuffer = NULL;
    WvKeInitializeEvent(&done, NotificationEvent, FALSE);
    next->CompletionRoutine = controlDone;
    next->Context = &done;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    status = WvIofCallDriver(top, irp);
    if (status == STATUS_PENDING || done.Header.SignalState) {
        if (!done.Header.SignalState) {
            LARGE_INTEGER timeout;
            timeout.QuadPart = -(LONGLONG)WK_GATE_TIMEOUT_MS * 10000;
            if (WvKeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &timeout) == STATUS_TIMEOUT &&
                !done.Header.SignalState) {
                /* Windows 95 cannot end a thread blocked in ring 0, so NT's
                 * cancel at the thread's end never comes (question 186). */
                WkPlatDebug("WINWDM gateway: a control not completed in 30 s, cancelled\r\n");
                WvIoCancelIrp(irp);
            }
            while (!done.Header.SignalState)
                WvKeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        }
        r->Status = irp->IoStatus.Status;
        r->Information = irp->IoStatus.Information;
    } else {
        r->Status = status;            /* refused without completing */
        r->Information = 0;
    }
    if (mdl) {
        irp->MdlAddress = NULL;
        WvIoFreeMdl(mdl);
    }
    WvIoFreeIrp(irp);
}

static VOID NTAPI gateThread(PVOID context)
{
    WK_GATE_REQUEST *r = context;
    switch (r->Kind) {
    case REQUEST_OPEN: {
        WK_SECURITY_CONTEXT security;
        security.SecurityQos = NULL;
        security.AccessState = NULL;
        security.DesiredAccess = r->Access;
        security.FullCreateOptions = 0;
        r->Status = WkIoOpenFile(&r->Name, r->FileName.Buffer ? &r->FileName : NULL, UserMode,
            &security, WK_FILE_OPEN << 24, WK_FILE_SHARE_RW, &r->File);
        break;
    }
    case REQUEST_CONTROL:
        sendControl(r);
        /* The request's own reference; the last one sends CLEANUP and CLOSE. */
        WkObjectDereference(r->File);
        break;
    default:
        WkObjectDereference(r->File);
        WkPoolFree(r);
        return;
    }
    r->Done = 1;
    WkPlatSemaphoreSignal(r->Semaphore);
}

/* ------------------------------------------------------------------ */
/* The caller's side                                                   */
/* ------------------------------------------------------------------ */

/* Runs r in a WINWDM thread of its own and waits for it; a Win32 error
 * when it could not be started. */
static ULONG run(WK_GATE_REQUEST *r)
{
    if (inFlight >= WK_GATE_MAX_REQUESTS) return ERROR_BUSY_;
    r->Semaphore = WkPlatSemaphoreCreate();
    if (!r->Semaphore) return ERROR_NOT_ENOUGH_MEMORY_;
    ++inFlight;
    if (!NT_SUCCESS(WkSchedCreateThread(gateThread, r, NULL))) {
        --inFlight;
        WkPlatSemaphoreDestroy(r->Semaphore);
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    while (!r->Done) WkPlatSemaphoreWait(r->Semaphore);
    --inFlight;
    WkPlatSemaphoreDestroy(r->Semaphore);
    return 0;
}

/* The file's reference goes in a WINWDM thread, since the last one sends
 * CLEANUP and CLOSE, which may wait (question 190). */
static VOID release(PFILE_OBJECT file)
{
    WK_GATE_REQUEST *r = WkPoolAllocate(sizeof(*r));
    if (r) {
        r->Kind = REQUEST_RELEASE;
        r->File = file;
        if (NT_SUCCESS(WkSchedCreateThread(gateThread, r, NULL))) return;
        WkPoolFree(r);
    }
    WkPlatDebug("WINWDM gateway: no thread to close a device; its file object is kept\r\n");
}

static WK_BINDING *bindingOf(WK_DIOC *p)
{
    ULONG i;
    if (!p->Process && !p->Device) return NULL;
    for (i = 0; i < WK_GATE_MAX_HANDLES; ++i)
        if (bindings[i].State != BIND_FREE && bindings[i].Process == p->Process && bindings[i].Device == p->Device)
            return &bindings[i];
    return NULL;
}

static VOID unbind(WK_BINDING *b)
{
    if (b->State == BIND_OPENING) {
        b->Dropped = TRUE;             /* the open lets its file go when it ends */
        return;
    }
    if (b->State == BIND_BOUND) release(b->File);
    b->State = BIND_FREE;
    b->File = NULL;
    b->Process = b->Device = 0;
}

static PWSTR widen(const char *a, const char *b, ULONG n, USHORT *bytes)
{
    ULONG la = 0, i;
    PWSTR w;
    while (a[la]) ++la;
    w = WkPoolAllocate((la + n + 1) * sizeof(WCHAR));
    if (!w) return NULL;
    for (i = 0; i < la; ++i) w[i] = (WCHAR)(UCHAR)a[i];
    for (i = 0; i < n; ++i) w[la + i] = (WCHAR)(UCHAR)b[i];
    *bytes = (USHORT)((la + n) * sizeof(WCHAR));
    return w;
}

static ULONG accessOf(ULONG asked)
{
    ULONG access = 0;
    if (asked & (WK_GATE_GENERIC_READ | WK_GATE_GENERIC_ALL | WK_GATE_READ_DATA)) access |= ACCESS_READ;
    if (asked & (WK_GATE_GENERIC_WRITE | WK_GATE_GENERIC_ALL | WK_GATE_WRITE_DATA)) access |= ACCESS_WRITE;
    return access;
}

/* A name as CreateFile takes it after \\.\ (section 3.2): printable ASCII,
 * no backslash but the one before an interface's reference string. *ref
 * is the reference's start, or 0. */
static BOOLEAN nameValid(const char *name, ULONG n, ULONG *ref)
{
    static const char prefix[] = "wdmif#";
    ULONG i;
    BOOLEAN iface = TRUE;
    *ref = 0;
    if (!n || n > WK_GATE_NAME_CHARS) return FALSE;
    for (i = 0; i < 6; ++i) if (i >= n || lower(name[i]) != prefix[i]) iface = FALSE;
    for (i = 0; i < n; ++i) {
        if (name[i] < 0x20 || name[i] > 0x7e) return FALSE;
        if (name[i] == '\\') {
            if (!iface || *ref || i == 0 || i + 1 == n) return FALSE;
            *ref = i;
        }
    }
    return TRUE;
}

static ULONG openDevice(WK_DIOC *p)
{
    char in[4 + WK_GATE_NAME_CHARS + 1];
    const char *name = in + 4;
    ULONG n, ref, i, error, asked;
    WK_BINDING *b = NULL;
    WK_GATE_REQUEST r;
    USHORT bytes;
    if (!p->Process && !p->Device) return ERROR_NOT_SUPPORTED_;
    if (p->Overlapped) return ERROR_NOT_SUPPORTED_;
    if (p->InBytes < 6 || p->InBytes > sizeof(in)) return ERROR_INVALID_PARAMETER_;
    if (!fetch(in, p->In, p->InBytes)) return ERROR_INVALID_PARAMETER_;
    for (n = 0; 4 + n < p->InBytes && name[n]; ++n) ;
    if (4 + n >= p->InBytes) return ERROR_INVALID_PARAMETER_;  /* no NUL */
    if (!nameValid(name, n, &ref)) return ERROR_INVALID_NAME_;
    if (p->Returned && !reachable(p->Returned, sizeof(ULONG), TRUE)) return ERROR_INVALID_PARAMETER_;
    if (inFlight >= WK_GATE_MAX_REQUESTS) return ERROR_BUSY_;
    for (i = 0; i < WK_GATE_MAX_HANDLES && !b; ++i) if (bindings[i].State == BIND_FREE) b = &bindings[i];
    if (!b) return ERROR_TOO_MANY_OPEN_FILES_;
    copy(&asked, in, sizeof(asked));
    for (i = 0; i < sizeof(r); ++i) ((PUCHAR)&r)[i] = 0;
    r.Kind = REQUEST_OPEN;
    r.Access = asked;
    r.Name.Buffer = widen("\\??\\", name, n, &bytes);
    r.Name.Length = bytes;
    r.Name.MaximumLength = (USHORT)(bytes + sizeof(WCHAR));
    if (ref) {
        /* An interface's reference string reaches the driver as NT gives
         * it, \<reference> (question 189). */
        r.FileName.Buffer = widen("", name + ref, n - ref, &bytes);
        r.FileName.Length = bytes;
        r.FileName.MaximumLength = (USHORT)(bytes + sizeof(WCHAR));
    }
    if (!r.Name.Buffer || (ref && !r.FileName.Buffer)) {
        WkPoolFree(r.Name.Buffer);
        WkPoolFree(r.FileName.Buffer);
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    b->State = BIND_OPENING;
    b->Process = p->Process;
    b->Device = p->Device;
    b->Access = (UCHAR)accessOf(asked);
    b->Dropped = FALSE;
    error = run(&r);
    WkPoolFree(r.Name.Buffer);
    WkPoolFree(r.FileName.Buffer);
    if (!error) error = WkGateError(r.Status);
    if (!error && b->Dropped) {
        release(r.File);               /* the handle was closed meanwhile */
        error = ERROR_INVALID_HANDLE_;
    }
    if (error) {
        b->State = BIND_FREE;
        b->Process = b->Device = 0;
        return error;
    }
    b->State = BIND_BOUND;
    b->File = r.File;
    storeCount(p, 0);
    return 0;
}

static ULONG deviceControl(WK_DIOC *p, WK_BINDING *b)
{
    ULONG method = p->Code & 3, need = (p->Code >> 14) & 3, error, count;
    WK_GATE_REQUEST r;
    ULONG i, systemBytes;
    if (p->Overlapped) return ERROR_NOT_SUPPORTED_;
    if (method == METHOD_NEITHER) return ERROR_NOT_SUPPORTED_;
    if (((need & FILE_READ_ACCESS) && !(b->Access & ACCESS_READ)) ||
        ((need & FILE_WRITE_ACCESS) && !(b->Access & ACCESS_WRITE))) return ERROR_ACCESS_DENIED_;
    if (p->InBytes > WK_GATE_MAX_BUFFER || p->OutBytes > WK_GATE_MAX_BUFFER) return ERROR_INVALID_PARAMETER_;
    if (!reachable(p->In, p->InBytes, FALSE) || !reachable(p->Out, p->OutBytes, TRUE) ||
        (p->Returned && !reachable(p->Returned, sizeof(ULONG), TRUE))) return ERROR_INVALID_PARAMETER_;
    if (inFlight >= WK_GATE_MAX_REQUESTS) return ERROR_BUSY_;
    for (i = 0; i < sizeof(r); ++i) ((PUCHAR)&r)[i] = 0;
    r.Kind = REQUEST_CONTROL;
    r.Method = (UCHAR)method;
    r.Code = p->Code;
    r.InputBytes = p->InBytes;
    r.OutputBytes = p->OutBytes;
    systemBytes = method == METHOD_BUFFERED && p->OutBytes > p->InBytes ? p->OutBytes : p->InBytes;
    if (systemBytes && !(r.System = WkPoolAllocate(systemBytes))) return ERROR_NOT_ENOUGH_MEMORY_;
    if (method != METHOD_BUFFERED && p->OutBytes && !(r.Output = WkPoolAllocate(p->OutBytes))) {
        WkPoolFree(r.System);
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    /* METHOD_IN_DIRECT's second buffer is one the device reads. */
    if (!fetch(r.System, p->In, p->InBytes) ||
        (method == METHOD_IN_DIRECT && !fetch(r.Output, p->Out, p->OutBytes))) {
        WkPoolFree(r.System);
        WkPoolFree(r.Output);
        return ERROR_INVALID_PARAMETER_;
    }
    r.File = b->File;
    WkObjectReference(r.File);         /* released by the thread */
    error = run(&r);
    if (error) {
        WkObjectDereference(r.File);   /* not the last: the binding holds one */
    } else {
        /* A warning's data is copied too, as NT copies STATUS_BUFFER_OVERFLOW's. */
        count = 0;
        if (!NT_ERROR(r.Status)) {
            count = r.Information < p->OutBytes ? (ULONG)r.Information : p->OutBytes;
            if (!store(p->Out, method == METHOD_BUFFERED ? r.System : r.Output, count)) {
                count = 0;
                error = ERROR_INVALID_PARAMETER_;
            }
        }
        storeCount(p, count);
        if (!error) error = WkGateError(r.Status);
    }
    WkPoolFree(r.System);
    WkPoolFree(r.Output);
    return error;
}

/* ------------------------------------------------------------------ */
/* The gateway's own controls                                          */
/* ------------------------------------------------------------------ */

static ULONG version(WK_DIOC *p)
{
    WK_GATE_INFO info;
    if (p->OutBytes < sizeof(info)) return ERROR_INSUFFICIENT_BUFFER_;
    info.Version = WK_GATE_LEVEL;
    info.MaxBuffer = WK_GATE_MAX_BUFFER;
    info.MaxRequests = WK_GATE_MAX_REQUESTS;
    info.MaxHandles = WK_GATE_MAX_HANDLES;
    if (!store(p->Out, &info, sizeof(info))) return ERROR_INVALID_PARAMETER_;
    storeCount(p, sizeof(info));
    return 0;
}

static ULONG interfaces(WK_DIOC *p)
{
    WK_GATE_INTERFACES_REQUEST q;
    GUID guid;
    PCHAR list = NULL;
    ULONG needed = 0, error;
    NTSTATUS status;
    if (p->InBytes != sizeof(q) || p->OutBytes > WK_GATE_MAX_BUFFER) return ERROR_INVALID_PARAMETER_;
    if (!fetch(&q, p->In, sizeof(q))) return ERROR_INVALID_PARAMETER_;
    if (!reachable(p->Out, p->OutBytes, TRUE) || (p->Returned && !reachable(p->Returned, sizeof(ULONG), TRUE)))
        return ERROR_INVALID_PARAMETER_;
    copy(&guid, &q, sizeof(guid));
    if (p->OutBytes && !(list = WkPoolAllocate(p->OutBytes))) return ERROR_NOT_ENOUGH_MEMORY_;
    status = WkPnpGateInterfaces(&guid, q.Flags, list, p->OutBytes, &needed);
    if (!NT_SUCCESS(status)) error = WkGateError(status);
    else if (needed > p->OutBytes) {
        storeCount(p, needed);         /* the length needed, nothing else written */
        error = ERROR_MORE_DATA_;
    } else if (!store(p->Out, list, needed)) error = ERROR_INVALID_PARAMETER_;
    else {
        storeCount(p, needed);
        error = 0;
    }
    WkPoolFree(list);
    return error;
}

static ULONG listNodes(WK_DIOC *p)
{
    WK_GATE_NODES_REPLY reply;
    WK_GATE_NODE *list = NULL;
    ULONG total, error = 0;
    if (p->OutBytes < sizeof(reply)) return ERROR_INSUFFICIENT_BUFFER_;
    if (!reachable(p->Out, p->OutBytes, TRUE) || (p->Returned && !reachable(p->Returned, sizeof(ULONG), TRUE)))
        return ERROR_INVALID_PARAMETER_;
    total = WkPnpGateNodes(NULL, 0);
    reply.Count = total;
    reply.Needed = sizeof(reply) + total * sizeof(WK_GATE_NODE);
    if (reply.Needed > p->OutBytes) {
        if (!store(p->Out, &reply, sizeof(reply))) return ERROR_INVALID_PARAMETER_;
        storeCount(p, sizeof(reply));
        return ERROR_MORE_DATA_;
    }
    if (total && !(list = WkPoolAllocate(total * sizeof(WK_GATE_NODE)))) return ERROR_NOT_ENOUGH_MEMORY_;
    /* The list cannot change between the two calls: nothing here blocks. */
    reply.Count = total ? WkPnpGateNodes(list, total) : 0;
    reply.Needed = sizeof(reply) + reply.Count * sizeof(WK_GATE_NODE);
    if (!store(p->Out, &reply, sizeof(reply)) ||
        !store(p->Out + sizeof(reply), list, reply.Count * sizeof(WK_GATE_NODE))) error = ERROR_INVALID_PARAMETER_;
    else storeCount(p, reply.Needed);
    WkPoolFree(list);
    return error;
}

static ULONG removeNode(WK_DIOC *p)
{
    char id[WK_GATE_ID_CHARS];
    ULONG n, configRet = 0;
    NTSTATUS status;
    if (p->InBytes < 2 || p->InBytes > sizeof(id)) return ERROR_INVALID_PARAMETER_;
    if (!fetch(id, p->In, p->InBytes)) return ERROR_INVALID_PARAMETER_;
    for (n = 0; n < p->InBytes && id[n]; ++n) ;
    if (n == p->InBytes || !n) return ERROR_INVALID_PARAMETER_;
    if ((p->OutBytes >= sizeof(ULONG) && !reachable(p->Out, sizeof(ULONG), TRUE)) ||
        (p->Returned && !reachable(p->Returned, sizeof(ULONG), TRUE))) return ERROR_INVALID_PARAMETER_;
    status = WkPnpGateRemove(id, &configRet);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return ERROR_FILE_NOT_FOUND_;
    if (p->OutBytes >= sizeof(ULONG)) {
        store(p->Out, &configRet, sizeof(configRet));
        storeCount(p, sizeof(configRet));
    } else storeCount(p, 0);
    if (configRet == 0) return 0;
    return configRet == 0x17 /* CR_REMOVE_VETOED */ ? ERROR_ACCESS_DENIED_ : ERROR_GEN_FAILURE_;
}

/* ------------------------------------------------------------------ */
/* Entry points from the control procedure                             */
/* ------------------------------------------------------------------ */

ULONG WkGateControl(WK_DIOC *p)
{
    WK_BINDING *b = bindingOf(p);
    if ((p->Code >> 16) == WK_GATE_DEVICE_TYPE) {
        switch (p->Code) {
        case WK_GATE_VERSION: return version(p);
        case WK_GATE_OPEN: return b ? ERROR_ALREADY_ASSIGNED_ : openDevice(p);
        case WK_GATE_CLOSE:
            if (!b || b->State != BIND_BOUND) return ERROR_INVALID_HANDLE_;
            unbind(b);
            storeCount(p, 0);
            return 0;
        case WK_GATE_INTERFACES: return interfaces(p);
        case WK_GATE_NODES: return listNodes(p);
        case WK_GATE_REMOVE: return removeNode(p);
        default:
            /* The kit's controls, on a handle that is not bound. */
            return b ? ERROR_NOT_SUPPORTED_ : WK_GATE_PASS;
        }
    }
    if (!b) return WK_GATE_PASS;
    if (b->State != BIND_BOUND) return ERROR_BUSY_;
    return deviceControl(p, b);
}

/* DIOC_OPEN: a handle number seen again never reaches an earlier handle's
 * device (section 3.7). */
VOID WkGateHandleOpened(WK_DIOC *p)
{
    WK_BINDING *b = bindingOf(p);
    if (b) unbind(b);
}

VOID WkGateHandleClosed(WK_DIOC *p)
{
    WK_BINDING *b = bindingOf(p);
    if (b) unbind(b);
}
