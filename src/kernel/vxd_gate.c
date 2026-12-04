/* Stage 2 of the VMM backend: the gateway for Win32 programs (design record
 * 0029; record 0004, section 3.12).
 *
 * On Windows 95 a program reaches a hosted driver through \\.\WDMKIT:
 * WK_GATE_OPEN binds the handle it came on to a device found by a name a
 * driver published (a link, an enabled interface), and every later control
 * on that handle not of device type 8337h becomes an IRP_MJ_DEVICE_CONTROL
 * IRP for the device. The control procedure (vxd.asm) gives every
 * W32_DEVICEIOCONTROL call to WkGateControl first, in the caller's thread:
 * the caller's buffers are checked and copied there, where the program's
 * addresses mean what it meant, and the IRP runs in a WINWDM thread of its
 * own with system buffers only, the caller blocked on a semaphore until it
 * has completed.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "protocol.h"
#include "wk_gate.h"
#include <ks.h>
#ifndef WK_HOST_TEST
#include <windef.h>
#include <tchar.h>
#define NOBITMAP
#include <mmreg.h>
#endif
#include <ksmedia.h>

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

#define CR_REMOVE_VETOED_ 0x17UL       /* CONFIGMG.H */

#ifdef WK_VMM
typedef char wkDiocSize[sizeof(WK_DIOC) == 48 ? 1 : -1];
#endif

/* A handle's slot (section 3.7): opening, bound, then closing until both its
 * CLEANUP has been sent and its file object's CLOSE has. */
enum { SLOT_FREE, SLOT_OPENING, SLOT_BOUND, SLOT_CLOSING };
enum { VIDEO_NONE, VIDEO_FILTER, VIDEO_PIN };

typedef struct {
    ULONG Process, Device;             /* tagProcess, hDevice; 0, 0 once unbound */
    UCHAR State, VideoKind;
    ULONG FixedFrame, VideoRefs;
    BOOLEAN Dropped;                   /* closed while its open ran */
    BOOLEAN CleanedUp;                 /* the close thread is done with it */
    BOOLEAN Closed;                    /* IRP_MJ_CLOSE sent: the file object is gone */
    ACCESS_MASK Granted;               /* the CREATE's mask */
    PFILE_OBJECT File;                 /* the binding's reference, until the close thread lets it go */
} WK_SLOT;

/* A pair seen again at DIOC_OPEN while bound (section 3.2). */
typedef struct {
    ULONG Process, Device;
} WK_PAIR;

enum { REQUEST_OPEN = 1, REQUEST_CONTROL, REQUEST_VIDEO_FILTER, REQUEST_VIDEO_PIN };

/* One open or control for a WINWDM thread; on the caller's stack, which
 * waits until Done. */
typedef struct {
    UCHAR Kind;
    UCHAR Method;
    WK_SLOT *Slot;
    PFILE_OBJECT File;
    ULONG Process;                     /* the caller's tagProcess */
    ULONG Code;
    ACCESS_MASK Access, Granted;
    PFILE_OBJECT Parent;
    PCUNICODE_STRING RelativeName;
    BOOLEAN PrivateProperty;
    PCHAR Name;                        /* an open's name, NUL-ended */
    PVOID System;                      /* buffered: both ways; direct: the input */
    PVOID Output;                      /* direct: the second buffer, under an MDL */
    ULONG InputBytes, OutputBytes;
    NTSTATUS Status;
    ULONG_PTR Information;
    ULONG Semaphore;
    volatile LONG Done;
} WK_GATE_REQUEST;

static WK_SLOT slots[WK_GATE_MAX_HANDLES];
static WK_PAIR doubtful[WK_GATE_MAX_HANDLES];
static ULONG doubtfulCount;
static ULONG inFlight;
static volatile ULONG closerState;
static KEVENT closerEvent;

static VOID videoClosing(WK_SLOT *s);

static VOID copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static VOID zero(PVOID d, ULONG n) { PUCHAR a = d; while (n--) *a++ = 0; }

/* ------------------------------------------------------------------ */
/* The caller's memory                                                 */
/* ------------------------------------------------------------------ */

/* Each touch of a caller's range checks it again (section 3.4): before the
 * request and when copying back after the wait. */
static BOOLEAN fetch(PVOID system, ULONG_PTR address, ULONG bytes)
{
    if (!bytes) return TRUE;
    if (bytes > WK_GATE_MAX_BUFFER || !WkPlatCallerLock(address, bytes, FALSE)) return FALSE;
    copy(system, (const VOID *)address, bytes);
    WkPlatCallerUnlock(address, bytes);
    return TRUE;
}

static BOOLEAN store(ULONG_PTR address, const VOID *system, ULONG bytes)
{
    if (!bytes) return TRUE;
    if (bytes > WK_GATE_MAX_BUFFER || !WkPlatCallerLock(address, bytes, TRUE)) return FALSE;
    copy((PVOID)address, system, bytes);
    WkPlatCallerUnlock(address, bytes);
    return TRUE;
}

/* A range checked without being copied (an output not yet written). */
static BOOLEAN writable(ULONG_PTR address, ULONG bytes)
{
    if (!bytes) return TRUE;
    if (bytes > WK_GATE_MAX_BUFFER || !WkPlatCallerLock(address, bytes, TRUE)) return FALSE;
    WkPlatCallerUnlock(address, bytes);
    return TRUE;
}

static BOOLEAN countWritable(WK_DIOC *p) { return !p->Returned || writable(p->Returned, sizeof(ULONG)); }
/* FALSE when lpcbBytesReturned could not be written (section 3.4). */
static BOOLEAN storeCount(WK_DIOC *p, ULONG count) { return !p->Returned || store(p->Returned, &count, sizeof(count)); }

/* ------------------------------------------------------------------ */
/* Statuses                                                            */
/* ------------------------------------------------------------------ */

static ULONG errorOf(NTSTATUS status)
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

/* A device stage 2 made and has not deleted, nor the bottom of its stack. */
static BOOLEAN alive(PDEVICE_OBJECT device)
{
    WK_DEVICE_EXTRA *extra = device ? WkIoExtra(device) : NULL, *bottom;
    if (!extra || extra->Deleted) return FALSE;
    bottom = WkIoExtra(WkIoBottom(device));
    return bottom && !bottom->Deleted;
}

/* ------------------------------------------------------------------ */
/* Slots and the close thread                                          */
/* ------------------------------------------------------------------ */

static VOID freeIfDone(WK_SLOT *s)
{
    ULONG token = WkPlatDisable();
    if (s->State == SLOT_CLOSING && s->CleanedUp && s->Closed) zero(s, sizeof(*s));
    WkPlatRestore(token);
}

/* The file object's CLOSE has been sent (vxd_file.c), in whatever thread
 * let its last reference go. */
static VOID fileClosed(PVOID context)
{
    WK_SLOT *s = context;
    if (s->VideoKind) WkPlatDebug("WINWDM video gateway: CLOSE sent\r\n");
    s->Closed = TRUE;
    freeIfDone(s);
}

/* The gateway's close thread (section 3.7): CLEANUP for each slot posted to
 * it, then the binding's reference let go. Posting needs no memory. */
static VOID NTAPI closer(PVOID context)
{
    (void)context;
    for (;;) {
        ULONG i;
        WvKeWaitForSingleObject(&closerEvent, Executive, KernelMode, FALSE, NULL);
        for (i = 0; i < WK_GATE_MAX_HANDLES; ++i) {
            WK_SLOT *s = &slots[i];
            PFILE_OBJECT file;
            ULONG token;
            if (s->State != SLOT_CLOSING) continue;
            if (!s->CleanedUp) {
                if (s->File) WkFileCleanupDevice(s->File);
                if (s->VideoKind) WkPlatDebug("WINWDM video gateway: CLEANUP sent\r\n");
                s->CleanedUp = TRUE;
            }
            token = WkPlatDisable();
            if (s->VideoRefs) {
                WkPlatRestore(token);
                continue;
            }
            file = s->File;
            s->File = NULL;
            WkPlatRestore(token);
            if (file) WkObjectDereference(file);
            else if (!s->Closed) continue;     /* a driver or related file still holds it */
            freeIfDone(s);
        }
    }
}

static VOID postClose(WK_SLOT *s)
{
    s->State = SLOT_CLOSING;
    s->Process = s->Device = 0;
    if (s->VideoKind) videoClosing(s);
    WvKeSetEvent(&closerEvent, 0, FALSE);
}

static WK_SLOT *slotOf(const WK_DIOC *p)
{
    ULONG i;
    if (!p->Process && !p->Device) return NULL;
    for (i = 0; i < WK_GATE_MAX_HANDLES; ++i)
        if ((slots[i].State == SLOT_OPENING || slots[i].State == SLOT_BOUND) &&
            slots[i].Process == p->Process && slots[i].Device == p->Device) return &slots[i];
    return NULL;
}

/* Unbound at once; an opening slot is closed by its open when it ends. */
static VOID unbind(WK_SLOT *s)
{
    ULONG token = WkPlatDisable();
    if (s->State == SLOT_OPENING) {
        s->Dropped = TRUE;
        s->Process = s->Device = 0;
    } else if (s->State == SLOT_BOUND)
        postClose(s);
    WkPlatRestore(token);
}

/* Every handle of a process that has begun to end, closed as its
 * DIOC_CLOSEHANDLE would close it (section 3.7): CLEANUP lets a driver end
 * what the process left pending, as NT's handle close at a process's end
 * does. */
static VOID closeProcess(ULONG process)
{
    ULONG i;
    if (!process) return;
    for (i = 0; i < WK_GATE_MAX_HANDLES; ++i) {
        ULONG token = WkPlatDisable();
        if ((slots[i].State == SLOT_OPENING || slots[i].State == SLOT_BOUND) && slots[i].Process == process)
            unbind(&slots[i]);
        WkPlatRestore(token);
    }
}

/* KERNEL32's process object as VWIN32's tagProcess names it on VMM 4.00
 * (section 3.7, read on Windows 95 retail and OSR2): its first doubleword
 * the object type, 5 for a process; the doubleword at byte 10h its exit
 * code, STILL_ACTIVE (103h) until ExitProcess sets the code. Read only in
 * the shared arena, aligned, both doublewords in one present page; any
 * other value answers FALSE, which leaves the 30-second cancel. */
#define K32_PROCESS_TYPE  5UL
#define K32_EXIT_CODE     0x10UL
#define STILL_ACTIVE_CODE 0x103UL
#define SHARED_LOW        0x80000000UL
#define SHARED_HIGH       0xC0000000UL
BOOLEAN WkGateProcessObjectEnding(ULONG process, BOOLEAN (*present)(ULONG page), ULONG (*read)(ULONG address))
{
    if (process < SHARED_LOW || process >= SHARED_HIGH || (process & 3) ||
        (process & 0xFFF) > 0x1000 - K32_EXIT_CODE - sizeof(ULONG)) return FALSE;
    if (!present(process >> 12)) return FALSE;
    return read(process) == K32_PROCESS_TYPE && read(process + K32_EXIT_CODE) != STILL_ACTIVE_CODE;
}

static BOOLEAN isDoubtful(const WK_DIOC *p)
{
    ULONG i;
    for (i = 0; i < doubtfulCount; ++i)
        if (doubtful[i].Process == p->Process && doubtful[i].Device == p->Device) return TRUE;
    return FALSE;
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

/* How often a pending control's thread looks whether its caller's process
 * has begun to end (section 3.7). */
#define WK_GATE_EXIT_POLL_MS 250UL

/* The IRP stays this thread's (section 3.3): its completion routine stops it
 * before IofCompleteRequest would copy or free anything; a control not done
 * in 30 seconds is cancelled once and waited for until it completes. While
 * it waits, a process that begins to end has its handles closed. */
static VOID sendControl(WK_GATE_REQUEST *r)
{
    PDEVICE_OBJECT top = WvIoGetAttachedDevice(r->File->DeviceObject);
    PIRP irp = WvIoAllocateIrp(top->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    KEVENT done;
    NTSTATUS status;
    PMDL mdl = NULL;
    /* Checked again here: the device may have gone while the request waited
     * for its thread (section 3.3). */
    if (!alive(r->File->DeviceObject)) {
        if (irp) WvIoFreeIrp(irp);
        r->Status = STATUS_DEVICE_DOES_NOT_EXIST;
        r->Information = 0;
        return;
    }
    if (!irp) {
        r->Status = STATUS_INSUFFICIENT_RESOURCES;
        return;
    }
    if (!r->PrivateProperty && r->Method != METHOD_BUFFERED && r->OutputBytes) {
        mdl = WvIoAllocateMdl(r->Output, r->OutputBytes, FALSE, FALSE, NULL);
        if (!mdl) {
            WvIoFreeIrp(irp);
            r->Status = STATUS_INSUFFICIENT_RESOURCES;
            return;
        }
        WvMmBuildMdlForNonPagedPool(mdl);
        irp->MdlAddress = mdl;
    }
    irp->RequestorMode = r->PrivateProperty ? KernelMode : UserMode;
    irp->AssociatedIrp.SystemBuffer = r->PrivateProperty ? NULL : r->System;
    /* No IRP_INPUT_OPERATION and no UserBuffer: nothing is copied to a
     * program's address at completion; the caller copies in its own thread. */
    if (irp->AssociatedIrp.SystemBuffer) irp->Flags |= IRP_BUFFERED_IO;
    irp->UserBuffer = r->PrivateProperty ? r->Output : NULL;
    irp->Tail.Overlay.OriginalFileObject = r->File;
    irp->IoStatus.Status = STATUS_SUCCESS;
    next = irp->Tail.Overlay.CurrentStackLocation - 1;
    next->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    next->FileObject = r->File;
    next->Parameters.DeviceIoControl.OutputBufferLength = r->OutputBytes;
    next->Parameters.DeviceIoControl.InputBufferLength = r->InputBytes;
    next->Parameters.DeviceIoControl.IoControlCode = r->Code;
    next->Parameters.DeviceIoControl.Type3InputBuffer = r->PrivateProperty ? r->System : NULL;
    WvKeInitializeEvent(&done, NotificationEvent, FALSE);
    next->CompletionRoutine = controlDone;
    next->Context = &done;
    next->Control = SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL;
    status = WvIofCallDriver(top, irp);
    if (status == STATUS_PENDING || done.Header.SignalState) {
        if (!done.Header.SignalState) {
            LARGE_INTEGER step;
            ULONG start = WkPlatMilliseconds();
            BOOLEAN ending = FALSE;
            step.QuadPart = -(LONGLONG)WK_GATE_EXIT_POLL_MS * 10000;
            while (!done.Header.SignalState && WkPlatMilliseconds() - start < WK_GATE_TIMEOUT_MS) {
                WvKeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &step);
                /* Windows 95 sends DIOC_CLOSEHANDLE for the process's handles
                 * only once this control has returned (section 3.7). */
                if (!ending && !done.Header.SignalState && WkPlatProcessEnding(r->Process)) {
                    ending = TRUE;
                    WkPlatDebug("WINWDM gateway: the caller's process is ending, its handles closed\r\n");
                    closeProcess(r->Process);
                }
            }
            if (!done.Header.SignalState) {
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
    irp->MdlAddress = NULL;
    if (mdl) WvIoFreeMdl(mdl);
    WvIoFreeIrp(irp);
}

/* W2K DDK ksmedia.h. A video open resolves only this interface class. */
static const GUID videoCapture = { STATIC_KSCATEGORY_CAPTURE };

static NTSTATUS openByName(WK_GATE_REQUEST *r)
{
    PDEVICE_OBJECT device = NULL;
    PCSTR reference = "";
    UNICODE_STRING name, fileName;
    WCHAR wide[4 + WK_GATE_NAME_CHARS + 1], referenceName[1 + WK_GATE_NAME_CHARS + 1];
    PVOID opened = NULL;
    ULONG n, i;
    BOOLEAN slash = FALSE;
    NTSTATUS status;
    for (n = 0; r->Name[n]; ++n) if (r->Name[n] == '\\') slash = TRUE;
    /* An enabled interface by its own entry first (section 3.2). */
    status = WkPnpGateResolve(r->Name, r->Kind == REQUEST_VIDEO_FILTER ? &videoCapture : NULL,
        &device, &reference);
    if (!NT_SUCCESS(status)) {
        if (r->Kind == REQUEST_VIDEO_FILTER || slash) return STATUS_OBJECT_NAME_NOT_FOUND;
        wide[0] = '\\'; wide[1] = '?'; wide[2] = '?'; wide[3] = '\\';
        for (i = 0; i < n; ++i) wide[4 + i] = (WCHAR)(UCHAR)r->Name[i];
        name.Buffer = wide;
        name.Length = (USHORT)((4 + n) * sizeof(WCHAR));
        name.MaximumLength = name.Length;
        device = WkNameResolve(&name);
        if (!device) return STATUS_OBJECT_NAME_NOT_FOUND;
        WkObjectReference(device);
    }
    if (!alive(device)) status = STATUS_DEVICE_DOES_NOT_EXIST;
    else {
        fileName.Length = fileName.MaximumLength = 0;
        fileName.Buffer = NULL;
        if (reference[0]) {
            /* As NT gives an interface's open: \<reference> (question 189). */
            referenceName[0] = '\\';
            for (i = 0; reference[i] && i < WK_GATE_NAME_CHARS; ++i)
                referenceName[1 + i] = (WCHAR)(UCHAR)reference[i];
            fileName.Buffer = referenceName;
            fileName.Length = fileName.MaximumLength = (USHORT)((1 + i) * sizeof(WCHAR));
        }
        if (r->Kind == REQUEST_VIDEO_FILTER)
            status = WkFileOpenVideo(device, NULL, fileName.Buffer ? &fileName : NULL, r->Access,
                fileClosed, r->Slot, &r->File);
        else {
            status = WkFileOpenDevice(device, fileName.Buffer ? &fileName : NULL, r->Access, fileClosed, r->Slot,
                &opened, &r->Granted);
            r->File = opened;
        }
    }
    WkObjectDereference(device);
    return status;
}

static VOID NTAPI gateThread(PVOID context)
{
    WK_GATE_REQUEST *r = context;
    if (r->Kind == REQUEST_OPEN || r->Kind == REQUEST_VIDEO_FILTER) r->Status = openByName(r);
    else if (r->Kind == REQUEST_VIDEO_PIN) {
        PDEVICE_OBJECT device = r->Parent->DeviceObject;
        r->Status = alive(device) ? WkFileOpenVideo(device, r->Parent, r->RelativeName, r->Access,
            fileClosed, r->Slot, &r->File) : STATUS_DEVICE_DOES_NOT_EXIST;
    } else {
        sendControl(r);
        WkObjectDereference(r->File);  /* the request's own reference */
    }
    r->Done = 1;
    WkPlatSemaphoreSignal(r->Semaphore);
}

/* ------------------------------------------------------------------ */
/* The caller's side                                                   */
/* ------------------------------------------------------------------ */

/* A place among the 8 requests at once, taken before anything that may
 * block (a page lock, a heap allocation, the wait), given back by the
 * caller on every way out (section 3.3). */
static BOOLEAN reserveRequest(VOID)
{
    BOOLEAN taken = FALSE;
    ULONG token = WkPlatDisable();
    if (inFlight < WK_GATE_MAX_REQUESTS) {
        ++inFlight;
        taken = TRUE;
    }
    WkPlatRestore(token);
    return taken;
}

static VOID releaseRequest(VOID)
{
    ULONG token = WkPlatDisable();
    --inFlight;
    WkPlatRestore(token);
}

/* Runs r in a WINWDM thread of its own and waits for it (section 3.1); a
 * Win32 error when it could not be started. */
static ULONG run(WK_GATE_REQUEST *r)
{
    r->Semaphore = WkPlatSemaphoreCreate();
    if (!r->Semaphore) return ERROR_NOT_ENOUGH_MEMORY_;
    if (!NT_SUCCESS(WkSchedCreateThread(gateThread, r, NULL))) {
        WkPlatSemaphoreDestroy(r->Semaphore);
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    while (!r->Done) WkPlatSemaphoreWait(r->Semaphore);
    WkPlatSemaphoreDestroy(r->Semaphore);
    return 0;
}

/* The close thread, made once: a caller that finds it being made by
 * another is refused, so that two are never made. */
enum { CLOSER_NONE, CLOSER_MAKING, CLOSER_MADE };

static ULONG ensureCloser(VOID)
{
    ULONG token = WkPlatDisable(), state = closerState;
    if (state == CLOSER_NONE) closerState = CLOSER_MAKING;
    WkPlatRestore(token);
    if (state == CLOSER_MADE) return 0;
    if (state == CLOSER_MAKING) return ERROR_BUSY_;
    WvKeInitializeEvent(&closerEvent, SynchronizationEvent, FALSE);
    if (!NT_SUCCESS(WkSchedCreateThread(closer, NULL, NULL))) {
        closerState = CLOSER_NONE;
        return ERROR_NOT_ENOUGH_MEMORY_;
    }
    closerState = CLOSER_MADE;
    return 0;
}

/* A name as CreateFile takes it after \\.\ : printable ASCII, at most
 * WK_GATE_NAME_CHARS (section 3.2). */
static BOOLEAN nameValid(const char *name, ULONG n)
{
    ULONG i;
    if (!n || n > WK_GATE_NAME_CHARS) return FALSE;
    for (i = 0; i < n; ++i) if (name[i] < 0x20 || name[i] > 0x7e) return FALSE;
    return TRUE;
}

static ULONG openDevice(WK_DIOC *p)
{
    char in[sizeof(ULONG) + WK_GATE_NAME_CHARS + 1];
    ULONG n, i, error, asked;
    WK_SLOT *s = NULL;
    WK_GATE_REQUEST r;
    if (!p->Process && !p->Device) return ERROR_NOT_SUPPORTED_;
    if (p->Overlapped) return ERROR_NOT_SUPPORTED_;
    if (doubtfulCount >= WK_GATE_MAX_HANDLES || isDoubtful(p)) {
        WkPlatDebug("WINWDM gateway: an open on a doubtful handle refused\r\n");
        return ERROR_NOT_SUPPORTED_;
    }
    if (p->InBytes < sizeof(ULONG) + 2 || p->InBytes > sizeof(in)) return ERROR_INVALID_PARAMETER_;
    /* No handle is bound without the thread that will close it. */
    if ((error = ensureCloser()) != 0) return error;
    /* The pair, a slot and a place among the requests are taken at once,
     * before anything that may block, so that another thread of the program
     * cannot bind the pair or take the places meanwhile. */
    {
        ULONG token = WkPlatDisable();
        if (slotOf(p)) error = ERROR_ALREADY_ASSIGNED_;
        else if (inFlight >= WK_GATE_MAX_REQUESTS) error = ERROR_BUSY_;
        else {
            for (i = 0; i < WK_GATE_MAX_HANDLES && !s; ++i) if (slots[i].State == SLOT_FREE) s = &slots[i];
            if (!s) error = ERROR_TOO_MANY_OPEN_FILES_;
            else {
                ++inFlight;
                zero(s, sizeof(*s));
                s->State = SLOT_OPENING;
                s->Process = p->Process;
                s->Device = p->Device;
            }
        }
        WkPlatRestore(token);
        if (error) return error;
    }
    /* The whole input is copied before any of it is read (section 3.4). */
    if (!fetch(in, p->In, p->InBytes)) error = ERROR_INVALID_PARAMETER_;
    else {
        for (n = 0; sizeof(ULONG) + n < p->InBytes && in[sizeof(ULONG) + n]; ++n) ;
        if (sizeof(ULONG) + n >= p->InBytes) error = ERROR_INVALID_PARAMETER_;  /* no NUL */
        else if (!nameValid(in + sizeof(ULONG), n)) error = ERROR_INVALID_NAME_;
        else if (!countWritable(p)) error = ERROR_INVALID_PARAMETER_;
        else if (s->Dropped) error = ERROR_INVALID_HANDLE_;  /* closed meanwhile */
    }
    if (!error) {
        copy(&asked, in, sizeof(asked));
        zero(&r, sizeof(r));
        r.Kind = REQUEST_OPEN;
        r.Access = asked;
        r.Name = in + sizeof(ULONG);
        r.Slot = s;
        error = run(&r);
        if (!error) error = errorOf(r.Status);
    }
    releaseRequest();
    if (error) {
        zero(s, sizeof(*s));
        return error;
    }
    s->File = r.File;
    s->Granted = r.Granted;
    /* The count first, since its page lock may block; then, with nothing
     * between, a close by another thread meanwhile seen and the slot bound
     * or closed (section 3.7). */
    error = storeCount(p, 0) ? 0 : ERROR_INVALID_PARAMETER_;
    {
        ULONG token = WkPlatDisable();
        if (s->Dropped && !error) error = ERROR_INVALID_HANDLE_;
        if (error) postClose(s);
        else s->State = SLOT_BOUND;
        WkPlatRestore(token);
    }
    return error;
}

static ULONG deviceControl(WK_DIOC *p, WK_SLOT *s)
{
    ULONG method = p->Code & 3, need = (p->Code >> 14) & 3, error = 0, count = 0, systemBytes;
    ACCESS_MASK granted;
    WK_GATE_REQUEST r;
    zero(&r, sizeof(r));
    /* The binding's file and access taken at once, before anything that may
     * block: a close by another thread meanwhile then lets the binding's
     * reference go, not this request's (section 3.7). */
    {
        ULONG token = WkPlatDisable();
        r.File = s->State == SLOT_BOUND ? s->File : NULL;
        granted = s->Granted;
        if (r.File) WkObjectReference(r.File);
        WkPlatRestore(token);
        if (!r.File) return ERROR_INVALID_HANDLE_;
    }
    if (p->Overlapped || method == METHOD_NEITHER) error = ERROR_NOT_SUPPORTED_;
    /* As NT's I/O manager refuses a code a handle lacks the access for
     * (question 187). */
    else if (((need & FILE_READ_ACCESS) && !(granted & FILE_READ_DATA)) ||
             ((need & FILE_WRITE_ACCESS) && !(granted & FILE_WRITE_DATA))) error = ERROR_ACCESS_DENIED_;
    else if (p->InBytes > WK_GATE_MAX_BUFFER || p->OutBytes > WK_GATE_MAX_BUFFER) error = ERROR_INVALID_PARAMETER_;
    else if (!alive(r.File->DeviceObject)) error = ERROR_DEV_NOT_EXIST_;
    else if (!reserveRequest()) error = ERROR_BUSY_;
    if (error) {
        WkObjectDereference(r.File);
        return error;
    }
    r.Kind = REQUEST_CONTROL;
    r.Process = p->Process;
    r.Method = (UCHAR)method;
    r.Code = p->Code;
    r.InputBytes = p->InBytes;
    r.OutputBytes = p->OutBytes;
    systemBytes = method == METHOD_BUFFERED && p->OutBytes > p->InBytes ? p->OutBytes : p->InBytes;
    if (!countWritable(p) || (method != METHOD_IN_DIRECT && !writable(p->Out, p->OutBytes)))
        error = ERROR_INVALID_PARAMETER_;
    else if ((systemBytes && !(r.System = WkPoolAllocate(systemBytes))) ||
             (method != METHOD_BUFFERED && p->OutBytes && !(r.Output = WkPoolAllocate(p->OutBytes))))
        error = ERROR_NOT_ENOUGH_MEMORY_;
    /* In-direct's second buffer is read by the device; out-direct's present
     * contents go first, so that what the device leaves stays as it was. */
    else if (!fetch(r.System, p->In, p->InBytes) || (method != METHOD_BUFFERED && !fetch(r.Output, p->Out, p->OutBytes)))
        error = ERROR_INVALID_PARAMETER_;
    else error = run(&r);              /* the thread lets the request's reference go */
    if (error) {
        WkObjectDereference(r.File);
    } else {
        /* The count is the transfer's, held to the output length; a
         * warning's data is copied too, as NT copies STATUS_BUFFER_OVERFLOW's. */
        if (!NT_ERROR(r.Status)) count = r.Information < p->OutBytes ? (ULONG)r.Information : p->OutBytes;
        if (method == METHOD_BUFFERED) {
            if (!store(p->Out, r.System, count)) error = ERROR_INVALID_PARAMETER_;
        } else if (method == METHOD_OUT_DIRECT) {
            if (!store(p->Out, r.Output, p->OutBytes)) error = ERROR_INVALID_PARAMETER_;
        }
        if (error) count = 0;
        if (!storeCount(p, count) && !error) error = ERROR_INVALID_PARAMETER_;
        if (!error) error = errorOf(r.Status);
    }
    WkPoolFree(r.System);
    WkPoolFree(r.Output);
    releaseRequest();                  /* after the buffers: 8 requests bound the memory held */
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
    if (!countWritable(p) || !store(p->Out, &info, sizeof(info)) || !storeCount(p, sizeof(info)))
        return ERROR_INVALID_PARAMETER_;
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
    if (!countWritable(p) || !writable(p->Out, p->OutBytes)) return ERROR_INVALID_PARAMETER_;
    copy(&guid, &q, sizeof(guid));
    if (p->OutBytes && !(list = WkPoolAllocate(p->OutBytes))) return ERROR_NOT_ENOUGH_MEMORY_;
    status = WkPnpGateInterfaces(&guid, q.Flags, list, p->OutBytes, &needed);
    if (!NT_SUCCESS(status)) error = errorOf(status);
    else if (needed > p->OutBytes) {
        /* the length needed, nothing else written */
        error = storeCount(p, needed) ? ERROR_MORE_DATA_ : ERROR_INVALID_PARAMETER_;
    } else if (!store(p->Out, list, needed) || !storeCount(p, needed)) error = ERROR_INVALID_PARAMETER_;
    else error = 0;
    WkPoolFree(list);
    return error;
}

static ULONG listNodes(WK_DIOC *p)
{
    WK_GATE_NODES_REPLY reply;
    WK_GATE_NODE *list = NULL;
    ULONG total, error = 0, attempt;
    if (p->OutBytes < sizeof(reply)) return ERROR_INSUFFICIENT_BUFFER_;
    if (p->OutBytes > WK_GATE_MAX_BUFFER || !countWritable(p) || !writable(p->Out, p->OutBytes))
        return ERROR_INVALID_PARAMETER_;
    total = WkPnpGateNodes(NULL, 0);
    reply.Count = total;
    reply.Needed = sizeof(reply) + total * sizeof(WK_GATE_NODE);
    if (reply.Needed > p->OutBytes) {
        if (!store(p->Out, &reply, sizeof(reply)) || !storeCount(p, sizeof(reply))) return ERROR_INVALID_PARAMETER_;
        return ERROR_MORE_DATA_;
    }
    /* The heap allocation may block, and the list change meanwhile: a list
     * grown past what was allocated is counted again, and no more records
     * are copied than were allocated and filled. */
    for (attempt = 0; total; ++attempt) {
        ULONG now;
        if (!(list = WkPoolAllocate(total * sizeof(WK_GATE_NODE)))) return ERROR_NOT_ENOUGH_MEMORY_;
        now = WkPnpGateNodes(list, total);
        if (now <= total) {
            total = now;
            break;
        }
        WkPoolFree(list);
        list = NULL;
        if (attempt == 3) return ERROR_BUSY_;
        total = now;
        if (sizeof(reply) + total * sizeof(WK_GATE_NODE) > p->OutBytes) {
            reply.Count = total;
            reply.Needed = sizeof(reply) + total * sizeof(WK_GATE_NODE);
            if (!store(p->Out, &reply, sizeof(reply)) || !storeCount(p, sizeof(reply))) return ERROR_INVALID_PARAMETER_;
            return ERROR_MORE_DATA_;
        }
    }
    reply.Count = total;
    reply.Needed = sizeof(reply) + reply.Count * sizeof(WK_GATE_NODE);
    if (!store(p->Out, &reply, sizeof(reply)) ||
        !store(p->Out + sizeof(reply), list, reply.Count * sizeof(WK_GATE_NODE))) error = ERROR_INVALID_PARAMETER_;
    else if (!storeCount(p, reply.Needed)) error = ERROR_INVALID_PARAMETER_;
    WkPoolFree(list);
    return error;
}

static BOOLEAN removing;

static ULONG removeNode(WK_DIOC *p)
{
    char id[WK_GATE_ID_CHARS];
    ULONG n, configRet = 0;
    NTSTATUS status;
    ULONG token;
    if (p->InBytes < 2 || p->InBytes > sizeof(id)) return ERROR_INVALID_PARAMETER_;
    /* One removal at a time (section 3.6), taken before anything blocks. */
    token = WkPlatDisable();
    n = removing;
    removing = TRUE;
    WkPlatRestore(token);
    if (n) return ERROR_BUSY_;
    if (!fetch(id, p->In, p->InBytes)) status = STATUS_INVALID_PARAMETER;
    else {
        for (n = 0; n < p->InBytes && id[n]; ++n) ;
        if (n == p->InBytes || !n || !countWritable(p) ||
            (p->OutBytes >= sizeof(ULONG) && !writable(p->Out, sizeof(ULONG)))) status = STATUS_INVALID_PARAMETER;
        else status = WkPnpGateRemove(id, &configRet);
    }
    removing = FALSE;
    if (!NT_SUCCESS(status)) return errorOf(status);
    if (p->OutBytes >= sizeof(ULONG)) {
        if (!store(p->Out, &configRet, sizeof(configRet)) || !storeCount(p, sizeof(configRet)))
            return ERROR_INVALID_PARAMETER_;
    } else if (!storeCount(p, 0)) return ERROR_INVALID_PARAMETER_;
    if (configRet == 0) return 0;
    return configRet == CR_REMOVE_VETOED_ ? ERROR_ACCESS_DENIED_ : ERROR_GEN_FAILURE_;
}

#ifdef WK_HOST_TEST
/* The host test reads the requests counted (section 5). */
ULONG WkGateRequestsInFlight(VOID) { return inFlight; }
#endif

/* ------------------------------------------------------------------ */
/* The entry point from the control procedure                          */
/* ------------------------------------------------------------------ */

/* The one place that says whether the kit answers WK_IOCTL_LOAD: only a
 * test build, made with WK_KIT_LOAD (make kitload); every other build
 * answers it as an unknown control (record 0029, section 8). */
static ULONG kitControl(ULONG code)
{
#ifdef WK_KIT_LOAD
    (void)code;
    return WK_GATE_PASS;
#else
    return code == WK_IOCTL_LOAD ? ERROR_NOT_SUPPORTED_ : WK_GATE_PASS;
#endif
}

/* A call that blocks or calls CONFIGMG must come as VWIN32 makes it:
 * outside a pass, at PASSIVE_LEVEL (section 3.1). */
static BOOLEAN mayBlock(VOID) { return !WkSchedInPass() && WkIrql == PASSIVE_LEVEL; }

#include "vxd_gate_video.inc"

ULONG WkGateControl(WK_DIOC *p)
{
    WK_SLOT *s = slotOf(p);
    if (p->Code == WK_DIOC_OPEN) {
        /* A pair bound already: a number used again without a close, or two
         * handles sharing it. The binding goes, and the pair is never bound
         * again this session (section 3.2). */
        if (s) {
            WkPlatDebug("WINWDM gateway: DIOC_OPEN of a bound handle: binding closed, handle doubtful\r\n");
            unbind(s);
            if (doubtfulCount < WK_GATE_MAX_HANDLES) {
                doubtful[doubtfulCount].Process = p->Process;
                doubtful[doubtfulCount].Device = p->Device;
            }
            ++doubtfulCount;
            if (doubtfulCount > WK_GATE_MAX_HANDLES) doubtfulCount = WK_GATE_MAX_HANDLES;
        }
        return WK_GATE_PASS;
    }
    if (p->Code == WK_DIOC_CLOSE) {
        if (s) {
            if (s->VideoKind) WkPlatDebug("WINWDM video gateway: DIOC_CLOSEHANDLE\r\n");
            unbind(s);
        }
        return WK_GATE_PASS;
    }
    if ((p->Code >> 16) == WK_GATE_DEVICE_TYPE) {
        switch (p->Code) {
        case WK_GATE_VERSION: return version(p);
        case WK_GATE_OPEN:
            if (s) return ERROR_ALREADY_ASSIGNED_;
            return mayBlock() ? openDevice(p) : ERROR_BUSY_;
        case WK_GATE_CLOSE:
            if (!s || s->State != SLOT_BOUND) return ERROR_INVALID_HANDLE_;
            if (s->VideoKind) return videoCloseBinding(p, s);
            unbind(s);
            return storeCount(p, 0) ? 0 : ERROR_INVALID_PARAMETER_;
        case WK_GATE_INTERFACES: return interfaces(p);
        case WK_GATE_NODES: return listNodes(p);
        case WK_GATE_REMOVE: return mayBlock() ? removeNode(p) : ERROR_BUSY_;
        case WK_GATE_VIDEO_VERSION:
        case WK_GATE_VIDEO_OPEN_FILTER:
        case WK_GATE_VIDEO_OPEN_PIN:
        case WK_GATE_VIDEO_PROPERTY:
        case WK_GATE_VIDEO_SUBMIT:
        case WK_GATE_VIDEO_WAIT:
        case WK_GATE_VIDEO_DRAIN:
        case WK_GATE_VIDEO_CANCEL:
        case WK_GATE_VIDEO_RELEASE:
            return videoControl(p);
        default:
            /* The kit's controls, on a handle that is not bound. */
            return s ? ERROR_NOT_SUPPORTED_ : kitControl(p->Code);
        }
    }
    if (!s) return WK_GATE_PASS;
    if (s->VideoKind) return ERROR_NOT_SUPPORTED_;
    if (s->State != SLOT_BOUND) return ERROR_BUSY_;
    return mayBlock() ? deviceControl(p, s) : ERROR_BUSY_;
}
