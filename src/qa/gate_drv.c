/* WKGATE.SYS - the test driver of the gateway's guest readings (design record
 * 0029, sections 3.9 and 5). Hosted by WINWDM.386's second stage on a root
 * devnode, it makes a device with the link \DosDevices\WKGATE0 and an
 * interface of class WKGATE_CLASS with the reference string "pin", and
 * answers four buffered or direct controls that GATETEST.EXE sends through
 * \\.\WDMKIT:
 *   WKGATE_ECHO   (buffered) the device's name, the IRP's RequestorMode, the
 *                 FileName of the open and the input, as text;
 *   WKGATE_FILL   (out-direct) the second buffer filled with 'G' for the
 *                 count the input gives (a ULONG), Information that count;
 *   WKGATE_TIMER  (buffered) completed from a timer after the milliseconds
 *                 the input gives (a ULONG);
 *   WKGATE_HOLD   (buffered) held until it is cancelled or its file is
 *                 cleaned up;
 * and IOCTL_KS_READ_STREAM / IOCTL_KS_WRITE_STREAM with the program's own
 * header array and frames (record 0029, section 3.12), taken as XP's KS
 * takes them from a user-mode caller: the array and every frame probed and
 * locked with MmProbeAndLockPages(UserMode) in the dispatch routine, then
 * used through system mappings. A read fills each frame with 'a' + its
 * header's index, sets DataUsed and writes a report into OptionsFlags; a
 * write checks each frame holds 'W'. Header 0's Duration says when:
 * 0 at once, -1 held until cancelled or cleaned up, else that many ms
 * later from a timer. Header 0's TypeSpecificFlags bit 0 asks the driver
 * to probe one more page past the first frame's end, which the gateway did
 * not lock: that probe must fail (WINWDM leaves the MDL unlocked; NT would
 * raise, so this test driver is for the gateway only).
 * Each header is read once at dispatch: a malformed one (Size not 48, no
 * Data, no FrameExtent, a write's DataUsed past it) is refused, a frame
 * reaching 7FFF0000h is refused as KS refuses it; completion uses only
 * those values and the system mappings.
 * Every line it logs goes to the debug port through DbgPrint.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#ifdef _MSC_VER
/* The 2000 DDK's IoSetCancelRoutine calls the kernel's InterlockedExchange,
 * which MinGW's DDK has inline: wkcc.h's exchange, as the GCC image has it
 * (design record 0028, section 4.4). */
#include "../kernel/wkcc.h"
#undef IoSetCancelRoutine
#define IoSetCancelRoutine(irp, routine) ((PDRIVER_CANCEL)WK_XCHG_PTR(&(irp)->CancelRoutine, (routine)))
#endif

#define WKGATE_ECHO  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C0, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKGATE_FILL  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C1, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define WKGATE_TIMER CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C2, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKGATE_HOLD  CTL_CODE(FILE_DEVICE_UNKNOWN, 0x8C3, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* XP DDK inc/crt/ks.h */
#define GATE_KS_READ_STREAM  CTL_CODE(0x2F, 0x005, METHOD_NEITHER, FILE_READ_ACCESS)
#define GATE_KS_WRITE_STREAM CTL_CODE(0x2F, 0x004, METHOD_NEITHER, FILE_WRITE_ACCESS)

/* KSSTREAM_HEADER, x86 layout (XP DDK inc/crt/ks.h), 48 bytes. */
typedef struct {
    ULONG Size;
    ULONG TypeSpecificFlags;
    LONGLONG PresentationTime;
    ULONG Numerator, Denominator;
    LONGLONG Duration;
    ULONG FrameExtent;
    ULONG DataUsed;
    PVOID Data;
    ULONG OptionsFlags;
} GATE_STREAM_HEADER;

/* The report a read writes into each header's OptionsFlags. */
#define REPORT_USER_MODE     0x01UL     /* the IRP's RequestorMode was UserMode */
#define REPORT_ARRAY_LOCKED  0x02UL     /* the array's probe locked it */
#define REPORT_FRAME_LOCKED  0x04UL     /* this header's frame probe locked it */
#define REPORT_OUTSIDE_ASKED 0x08UL     /* header 0: the probe past the frame was asked */
#define REPORT_OUTSIDE_REFUSED 0x10UL   /* header 0: and it was refused */
#define REPORT_PENDED        0x20UL     /* completed after STATUS_PENDING */
#define REPORT_TAG           0x57470000UL

#define STREAM_FRAMES 16

/* {6C2E7A31-4D0B-4F57-9A3E-57474B474154} */
static const GUID WKGATE_CLASS = { 0x6c2e7a31, 0x4d0b, 0x4f57, { 0x9a, 0x3e, 0x57, 0x47, 0x4b, 0x47, 0x41, 0x54 } };

#define HELD 8

typedef struct {
    PDEVICE_OBJECT Lower;
    UNICODE_STRING Interface;
    BOOLEAN Linked;
    PIRP Held[HELD];
    PIRP Timed;
    KTIMER Timer;
    KDPC Dpc;
    PIRP StreamHeld[HELD];
    PIRP StreamTimed;
    BOOLEAN TimerBusy;                  /* armed, its DPC not yet run or cancelled */
    KTIMER StreamTimer;
    KDPC StreamDpc;
} EXT;

/* A stream IRP's locks, kept in DriverContext[0] until it completes. */
typedef struct {
    BOOLEAN Read;
    ULONG Count;
    ULONG Report;
    PMDL Array;
    GATE_STREAM_HEADER *Headers;        /* the array's system mapping */
    PMDL Frames[STREAM_FRAMES];
    PUCHAR Map[STREAM_FRAMES];          /* each frame's system mapping */
    ULONG Bytes[STREAM_FRAMES];         /* FrameExtent, read once at dispatch */
    ULONG Used[STREAM_FRAMES];          /* a write's DataUsed, read once at dispatch */
} STREAM;

/* KS refuses a user range reaching 7FFF0000h before it probes (record 0029
 * section 3.12). */
#define USER_CEILING 0x7FFF0000UL

static NTSTATUS finish(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static ULONG put(char *out, ULONG at, ULONG size, const char *text)
{
    while (*text && at + 1 < size) out[at++] = *text++;
    out[at < size ? at : size - 1] = 0;
    return at;
}

static VOID NTAPI timerDone(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    EXT *e = context;
    PIRP irp = e->Timed;
    (void)dpc; (void)a1; (void)a2;
    e->Timed = NULL;
    if (irp) {
        DbgPrint("WKGATE: timer control completed\n");
        finish(irp, STATUS_SUCCESS, 0);
    }
}

static VOID NTAPI cancelHeld(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    ULONG i;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    for (i = 0; i < HELD; ++i) if (e->Held[i] == irp) e->Held[i] = NULL;
    DbgPrint("WKGATE: held control cancelled\n");
    finish(irp, STATUS_CANCELLED, 0);
}

/* ---------------------------------------------------------------- stream */

static VOID unlockMdl(PMDL mdl)
{
    if (!mdl) return;
    if (mdl->MdlFlags & MDL_PAGES_LOCKED) MmUnlockPages(mdl);
    IoFreeMdl(mdl);
}

/* An MDL for a program's range, probed with UserMode; NULL when the probe
 * did not lock it. */
static PMDL lockUser(PVOID address, ULONG bytes, BOOLEAN write)
{
    PMDL mdl = IoAllocateMdl(address, bytes, FALSE, FALSE, NULL);
    if (!mdl) return NULL;
    MmProbeAndLockPages(mdl, UserMode, write ? IoWriteAccess : IoReadAccess);
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) {
        IoFreeMdl(mdl);
        return NULL;
    }
    return mdl;
}

static VOID freeStream(STREAM *t)
{
    ULONG i;
    for (i = 0; i < STREAM_FRAMES; ++i) unlockMdl(t->Frames[i]);
    unlockMdl(t->Array);
    ExFreePool(t);
}

/* The frames written (read) or checked (write), the headers updated, the
 * locks let go, the IRP completed. */
static NTSTATUS streamEnd(PIRP irp, NTSTATUS status)
{
    STREAM *t = irp->Tail.Overlay.DriverContext[0];
    ULONG i, j, bad = 0, info = 0;
    irp->Tail.Overlay.DriverContext[0] = NULL;
    if (NT_SUCCESS(status)) {
        /* Only the lengths and mappings taken at dispatch are used: the
         * program's headers stay writable by it meanwhile. */
        for (i = 0; i < t->Count; ++i) {
            PUCHAR d = t->Map[i];
            if (t->Read) {
                for (j = 0; j < t->Bytes[i]; ++j) d[j] = (UCHAR)('a' + i);
                t->Headers[i].DataUsed = t->Bytes[i];
                t->Headers[i].OptionsFlags = REPORT_TAG | t->Report | REPORT_FRAME_LOCKED;
            } else {
                for (j = 0; j < t->Used[i]; ++j) if (d[j] != 'W') ++bad;
            }
        }
        if (bad) status = STATUS_DATA_ERROR;
        info = t->Count * sizeof(GATE_STREAM_HEADER);
    }
    DbgPrint("WKGATE: stream %s of %lu header(s) ended %08lx, report %02lx, %lu bad byte(s)\n",
        t->Read ? "read" : "write", t->Count, status, t->Report, bad);
    freeStream(t);
    return finish(irp, status, NT_SUCCESS(status) ? info : 0);
}

/* A pending stream IRP is ended once: whoever clears its cancel routine
 * under the cancel lock owns it (the timer's DPC, the cleanup; the I/O
 * manager clears it before it calls cancelStream). */

static VOID NTAPI streamTimerDone(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    EXT *e = context;
    PIRP irp;
    KIRQL old;
    (void)dpc; (void)a1; (void)a2;
    /* Slot test, cancel routine and slot cleared in one hold of the cancel
     * lock, as cleanupStreams does: the IRP is never touched after a cancel
     * or cleanup could have ended it. */
    IoAcquireCancelSpinLock(&old);
    irp = e->StreamTimed;
    if (irp && IoSetCancelRoutine(irp, NULL)) e->StreamTimed = NULL;
    else irp = NULL;
    IoReleaseCancelSpinLock(old);
    if (irp) streamEnd(irp, STATUS_SUCCESS);
    /* Last touch of the extension: the remove waits for this. */
    e->TimerBusy = FALSE;
}

static VOID NTAPI cancelStream(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    ULONG i;
    for (i = 0; i < HELD; ++i) if (e->StreamHeld[i] == irp) e->StreamHeld[i] = NULL;
    if (e->StreamTimed == irp) {
        if (KeCancelTimer(&e->StreamTimer)) e->TimerBusy = FALSE;
        e->StreamTimed = NULL;
    }
    IoReleaseCancelSpinLock(irp->CancelIrql);
    DbgPrint("WKGATE: pending stream cancelled\n");
    streamEnd(irp, STATUS_CANCELLED);
}

/* Publish a pending stream IRP with its cancel routine; FALSE when it was
 * cancelled already (the caller ends it). */
static BOOLEAN pend(EXT *e, PIRP irp, BOOLEAN timed, LONGLONG when)
{
    KIRQL old;
    ULONG i = 0;
    IoAcquireCancelSpinLock(&old);
    if (irp->Cancel) {
        IoReleaseCancelSpinLock(old);
        return FALSE;
    }
    if (timed) {
        /* One timed request at a time, and not before the last one's DPC
         * has run or its timer was cancelled: a late DPC must not end a
         * newer IRP. */
        if (e->StreamTimed || e->TimerBusy) i = HELD;
        else {
            LARGE_INTEGER due;
            e->StreamTimed = irp;
            e->TimerBusy = TRUE;
            due.QuadPart = -when * 10000;
            KeSetTimer(&e->StreamTimer, due, &e->StreamDpc);
        }
    } else {
        for (i = 0; i < HELD && e->StreamHeld[i]; ++i) ;
        if (i < HELD) e->StreamHeld[i] = irp;
    }
    if (i == HELD) {
        IoReleaseCancelSpinLock(old);
        return FALSE;
    }
    IoSetCancelRoutine(irp, cancelStream);
    IoReleaseCancelSpinLock(old);
    return TRUE;
}

/* IRP_MJ_CLEANUP: the file's pending stream IRPs ended. */
static VOID cleanupStreams(EXT *e, PFILE_OBJECT file)
{
    ULONG i;
    for (i = 0; i <= HELD; ++i) {
        PIRP irp;
        KIRQL old;
        IoAcquireCancelSpinLock(&old);
        irp = i < HELD ? e->StreamHeld[i] : e->StreamTimed;
        if (!irp || IoGetCurrentIrpStackLocation(irp)->FileObject != file || !IoSetCancelRoutine(irp, NULL)) {
            IoReleaseCancelSpinLock(old);
            continue;
        }
        if (i < HELD) e->StreamHeld[i] = NULL;
        else {
            if (KeCancelTimer(&e->StreamTimer)) e->TimerBusy = FALSE;
            e->StreamTimed = NULL;
        }
        IoReleaseCancelSpinLock(old);
        DbgPrint("WKGATE: %s stream ended at cleanup\n", i < HELD ? "held" : "timed");
        streamEnd(irp, STATUS_CANCELLED);
    }
}

static NTSTATUS stream(EXT *e, PIRP irp, PIO_STACK_LOCATION s, BOOLEAN read)
{
    ULONG out = s->Parameters.DeviceIoControl.OutputBufferLength;
    ULONG bytes = out ? out : s->Parameters.DeviceIoControl.InputBufferLength;
    PVOID array = out ? irp->UserBuffer : s->Parameters.DeviceIoControl.Type3InputBuffer;
    STREAM *t;
    LONGLONG when = 0;
    ULONG i, flags = 0;
    PVOID first = NULL;
    DbgPrint("WKGATE: stream %s, mode %s, array %08lx, %lu bytes, system buffer %08lx, MDL %08lx\n",
        read ? "read" : "write", irp->RequestorMode == UserMode ? "user" : "kernel", (ULONG)(ULONG_PTR)array,
        bytes, (ULONG)(ULONG_PTR)irp->AssociatedIrp.SystemBuffer, (ULONG)(ULONG_PTR)irp->MdlAddress);
    if (!array || bytes < sizeof(GATE_STREAM_HEADER) || bytes % sizeof(GATE_STREAM_HEADER) ||
        bytes / sizeof(GATE_STREAM_HEADER) > STREAM_FRAMES)
        return finish(irp, STATUS_INVALID_PARAMETER, 0);
    t = ExAllocatePoolWithTag(NonPagedPool, sizeof(*t), 'tGkW');
    if (!t) return finish(irp, STATUS_INSUFFICIENT_RESOURCES, 0);
    RtlZeroMemory(t, sizeof(*t));
    t->Read = read;
    t->Count = bytes / sizeof(GATE_STREAM_HEADER);
    if (irp->RequestorMode == UserMode) t->Report |= REPORT_USER_MODE;
    irp->Tail.Overlay.DriverContext[0] = t;
    /* The array: written back for a read, as KS writes the headers. */
    t->Array = lockUser(array, bytes, read);
    if (t->Array) t->Headers = MmGetSystemAddressForMdl(t->Array);
    if (!t->Headers) {
        DbgPrint("WKGATE: stream array probe refused\n");
        return streamEnd(irp, STATUS_ACCESS_VIOLATION);
    }
    t->Report |= REPORT_ARRAY_LOCKED;
    /* Every header read once, as KS takes it: a full header with a frame
     * below the user ceiling. */
    for (i = 0; i < t->Count; ++i) {
        GATE_STREAM_HEADER copy = t->Headers[i];
        ULONG_PTR at = (ULONG_PTR)copy.Data;
        if (copy.Size != sizeof(GATE_STREAM_HEADER) || !copy.Data || !copy.FrameExtent ||
            (!read && copy.DataUsed > copy.FrameExtent)) {
            DbgPrint("WKGATE: stream header %lu malformed\n", i);
            return streamEnd(irp, STATUS_INVALID_PARAMETER);
        }
        if (at >= USER_CEILING || copy.FrameExtent > USER_CEILING - at) {
            DbgPrint("WKGATE: stream frame %lu above the user ceiling\n", i);
            return streamEnd(irp, STATUS_ACCESS_VIOLATION);
        }
        t->Bytes[i] = copy.FrameExtent;
        t->Used[i] = copy.DataUsed;
        t->Frames[i] = lockUser(copy.Data, copy.FrameExtent, read);
        if (t->Frames[i]) t->Map[i] = MmGetSystemAddressForMdl(t->Frames[i]);
        if (!t->Map[i]) {
            DbgPrint("WKGATE: stream frame %lu probe refused\n", i);
            return streamEnd(irp, STATUS_ACCESS_VIOLATION);
        }
        if (!i) {
            first = copy.Data;
            when = copy.Duration;
            flags = copy.TypeSpecificFlags;
        }
    }
    if (flags & 1) {
        /* One page past the first frame: not among the gateway's ranges. */
        PMDL past;
        t->Report |= REPORT_OUTSIDE_ASKED;
        past = lockUser((PUCHAR)first + t->Bytes[0], PAGE_SIZE, read);
        if (past) unlockMdl(past);
        else t->Report |= REPORT_OUTSIDE_REFUSED;
        DbgPrint("WKGATE: stream probe past the frame %s\n", past ? "LOCKED" : "refused");
    }
    if (!when) return streamEnd(irp, STATUS_SUCCESS);
    t->Report |= REPORT_PENDED;
    IoMarkIrpPending(irp);
    if (when == -1) {
        if (!pend(e, irp, FALSE, 0)) {
            streamEnd(irp, irp->Cancel ? STATUS_CANCELLED : STATUS_DEVICE_BUSY);
            return STATUS_PENDING;
        }
        DbgPrint("WKGATE: stream held\n");
        return STATUS_PENDING;
    }
    if (when < 0 || when > 600000) {
        streamEnd(irp, STATUS_INVALID_PARAMETER);
        return STATUS_PENDING;
    }
    if (!pend(e, irp, TRUE, when)) {
        streamEnd(irp, irp->Cancel ? STATUS_CANCELLED : STATUS_DEVICE_BUSY);
        return STATUS_PENDING;
    }
    DbgPrint("WKGATE: stream pending %lu ms\n", (ULONG)when);
    return STATUS_PENDING;
}

static NTSTATUS control(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG in = s->Parameters.DeviceIoControl.InputBufferLength;
    ULONG out = s->Parameters.DeviceIoControl.OutputBufferLength;
    PCHAR buffer = irp->AssociatedIrp.SystemBuffer;
    ULONG value = 0, i, at;
    char text[160];
    if (s->Parameters.DeviceIoControl.IoControlCode == GATE_KS_READ_STREAM ||
        s->Parameters.DeviceIoControl.IoControlCode == GATE_KS_WRITE_STREAM)
        return stream(e, irp, s, (BOOLEAN)(s->Parameters.DeviceIoControl.IoControlCode == GATE_KS_READ_STREAM));
    if (in >= sizeof(ULONG) && buffer) value = *(PULONG)buffer;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case WKGATE_ECHO: {
        UNICODE_STRING *name = &s->FileObject->FileName;
        at = put(text, 0, sizeof(text), "WKGATE0 mode=");
        at = put(text, at, sizeof(text), irp->RequestorMode == UserMode ? "user" : "kernel");
        at = put(text, at, sizeof(text), " file=");
        for (i = 0; i < (ULONG)name->Length / 2 && at + 1 < sizeof(text); ++i) text[at++] = (char)name->Buffer[i];
        at = put(text, at, sizeof(text), " in=");
        for (i = 0; i < in && at + 1 < sizeof(text); ++i) text[at++] = buffer[i] >= 0x20 && buffer[i] < 0x7f ? buffer[i] : '.';
        text[at++] = 0;
        if (at > out) at = out;
        RtlCopyMemory(buffer, text, at);
        DbgPrint("WKGATE: echo %s\n", text);
        return finish(irp, STATUS_SUCCESS, at);
    }
    case WKGATE_FILL: {
        PUCHAR d;
        if (!irp->MdlAddress) return finish(irp, STATUS_INVALID_PARAMETER, 0);
        d = MmGetSystemAddressForMdl(irp->MdlAddress);
        if (value > out) value = out;
        for (i = 0; i < value; ++i) d[i] = 'G';
        DbgPrint("WKGATE: fill %lu of %lu\n", value, out);
        return finish(irp, STATUS_SUCCESS, value);
    }
    case WKGATE_TIMER: {
        LARGE_INTEGER due;
        if (e->Timed) return finish(irp, STATUS_DEVICE_BUSY, 0);
        IoMarkIrpPending(irp);
        e->Timed = irp;
        due.QuadPart = -(LONGLONG)value * 10000;
        KeSetTimer(&e->Timer, due, &e->Dpc);
        DbgPrint("WKGATE: timer control pending %lu ms\n", value);
        return STATUS_PENDING;
    }
    case WKGATE_HOLD: {
        KIRQL old;
        for (i = 0; i < HELD && e->Held[i]; ++i) ;
        if (i == HELD) return finish(irp, STATUS_DEVICE_BUSY, 0);
        IoMarkIrpPending(irp);
        IoAcquireCancelSpinLock(&old);
        e->Held[i] = irp;
        IoSetCancelRoutine(irp, cancelHeld);
        IoReleaseCancelSpinLock(old);
        DbgPrint("WKGATE: control held\n");
        return STATUS_PENDING;
    }
    }
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG i;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE:
        DbgPrint("WKGATE: create, mode %s, file name length %u\n", irp->RequestorMode == UserMode ? "user" : "kernel",
            s->FileObject->FileName.Length / 2);
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLEANUP:
        /* What the file still holds is ended, as NT drivers do. */
        for (i = 0; i < HELD; ++i) {
            PIRP held = e->Held[i];
            KIRQL old;
            if (!held || IoGetCurrentIrpStackLocation(held)->FileObject != s->FileObject) continue;
            IoAcquireCancelSpinLock(&old);
            if (!IoSetCancelRoutine(held, NULL)) {
                IoReleaseCancelSpinLock(old);
                continue;                       /* its cancel routine owns it */
            }
            e->Held[i] = NULL;
            IoReleaseCancelSpinLock(old);
            DbgPrint("WKGATE: held control ended at cleanup\n");
            finish(held, STATUS_CANCELLED, 0);
        }
        cleanupStreams(e, s->FileObject);
        DbgPrint("WKGATE: cleanup\n");
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_CLOSE:
        DbgPrint("WKGATE: close\n");
        return finish(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_DEVICE_CONTROL:
        return control(device, irp);
    }
    return finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
}

static NTSTATUS NTAPI startDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS NTAPI pnp(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    UNICODE_STRING link;
    NTSTATUS status;
    switch (s->MinorFunction) {
    case IRP_MN_START_DEVICE: {
        KEVENT done;
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, startDone, &done, TRUE, TRUE, TRUE);
        if (IoCallDriver(e->Lower, irp) == STATUS_PENDING)
            KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
        if (NT_SUCCESS(status) && e->Interface.Buffer) IoSetDeviceInterfaceState(&e->Interface, TRUE);
        DbgPrint("WKGATE: started %08lx\n", status);
        return finish(irp, status, 0);
    }
    case IRP_MN_REMOVE_DEVICE:
        if (e->Interface.Buffer) {
            IoSetDeviceInterfaceState(&e->Interface, FALSE);
            RtlFreeUnicodeString(&e->Interface);
        }
        if (e->Linked) {
            RtlInitUnicodeString(&link, L"\\DosDevices\\WKGATE0");
            IoDeleteSymbolicLink(&link);
        }
        /* Cleanup ended every stream; no timed one may fire after the device goes. */
        if (!KeCancelTimer(&e->StreamTimer)) {
            /* A DPC already queued clears TimerBusy; wait for it before the
             * extension goes. */
            LARGE_INTEGER tick;
            tick.QuadPart = -100000;
            while (e->TimerBusy) KeDelayExecutionThread(KernelMode, FALSE, &tick);
        }
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(e->Lower, irp);
        IoDetachDevice(e->Lower);
        IoDeleteDevice(device);
        DbgPrint("WKGATE: removed\n");
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI power(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    UNICODE_STRING name, link, reference;
    PDEVICE_OBJECT device;
    EXT *e;
    NTSTATUS status;
    RtlInitUnicodeString(&name, L"\\Device\\WkGate0");
    status = IoCreateDevice(driver, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    e = device->DeviceExtension;
    RtlZeroMemory(e, sizeof(*e));
    KeInitializeTimer(&e->Timer);
    KeInitializeDpc(&e->Dpc, timerDone, e);
    KeInitializeTimer(&e->StreamTimer);
    KeInitializeDpc(&e->StreamDpc, streamTimerDone, e);
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKGATE0");
    e->Linked = NT_SUCCESS(IoCreateSymbolicLink(&link, &name));
    RtlInitUnicodeString(&reference, L"pin");
    if (!NT_SUCCESS(IoRegisterDeviceInterface(pdo, &WKGATE_CLASS, &reference, &e->Interface)))
        e->Interface.Buffer = NULL;
    device->Flags |= DO_BUFFERED_IO;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WKGATE: device added, link %s, interface %s\n", e->Linked ? "made" : "refused",
        e->Interface.Buffer ? "registered" : "refused");
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG i;
    (void)path;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    driver->MajorFunction[IRP_MJ_PNP] = pnp;
    driver->MajorFunction[IRP_MJ_POWER] = power;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
