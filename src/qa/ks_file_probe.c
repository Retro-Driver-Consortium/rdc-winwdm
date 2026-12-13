/* WKKSIO.SYS / WKKSION.SYS - guest probe for KsReadFile, KsWriteFile and
 * KsSynchronousIoControlDevice (XP SP3 ks.sys 0x241c5, 0x24328,
 * 0x19b1d as ks_avstream_file.c follows them).
 *
 *   WKKSIO.SYS   a WDM driver: hosted by WDMHOST.SYS on NT 3.1-4.0 (HOSTCTL
 *                install on QEMU's edu device) and loaded by WINWDM.386 on
 *                Windows 95 (the class driver of a devnode); ks.sys is the
 *                host's table or WINWDM's KS.SYS.
 *   WKKSION.SYS  (-DWK_KSIO_NATIVE) a legacy NT driver for the standalone
 *                KS.SYS on NT 3.1-4.0: no Plug and Play, NT 3.1 import names
 *                only (IoCallDriver, IoCompleteRequest, ObDereferenceObject).
 *
 * The probe creates its own target device (buffered I/O, a Fast I/O table),
 * opens it three ways (synchronous, asynchronous, and synchronous with a
 * PrivateCacheMap so that XP's Fast I/O rule applies) from a system work item
 * and calls the three routines. Every expected value is what XP SP3 gives:
 * the I/O manager's completion (IopCompleteRequest) sets the caller's event,
 * and the file object's Event and FinalStatus only for FO_SYNCHRONOUS_IO
 * files or when no event was given; KS clears the caller's event before the
 * buffer probe; Fast I/O is tried first for a cached file and its result
 * kept only for SUCCESS, BUFFER_OVERFLOW and END_OF_FILE (reads) or SUCCESS
 * (writes); the device-control routine tries FastIoDeviceControl first,
 * marks its IRP IRP_SYNCHRONOUS_API with OriginalFileObject set, and waits.
 *
 * Results: "WKKSIO: <check> PASS|FAIL" lines through DbgPrint (the host log on
 * hosted NT, the debug port on Windows 95), the same text from IOCTL 0x222000
 * on \\.\WKKSIO (HOSTCTL usbtest wkksio) and in A:\KSIO.TXT where the floppy
 * can be written. The last line is "WKKSIO: RESULT PASS (0 failure(s))".
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"
#include "../kernel/wkddk.h"

#ifdef WK_KSIO_NATIVE
/* NT 3.1 exports the stdcall entries; the fastcall forms came with NT 3.5. */
#undef IoCallDriver
#undef IoCompleteRequest
#undef ObDereferenceObject
NTKERNELAPI NTSTATUS NTAPI IoCallDriver(PDEVICE_OBJECT device, PIRP irp);
NTKERNELAPI VOID NTAPI IoCompleteRequest(PIRP irp, CCHAR boost);
NTKERNELAPI VOID NTAPI ObDereferenceObject(PVOID object);
#endif

__declspec(dllimport) NTSTATUS NTAPI KsReadFile(PFILE_OBJECT file, PKEVENT event, PVOID port,
    PIO_STATUS_BLOCK io, PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode);
__declspec(dllimport) NTSTATUS NTAPI KsWriteFile(PFILE_OBJECT file, PKEVENT event, PVOID port,
    PIO_STATUS_BLOCK io, PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode);
__declspec(dllimport) NTSTATUS NTAPI KsSynchronousIoControlDevice(PFILE_OBJECT file, KPROCESSOR_MODE mode,
    ULONG code, PVOID in, ULONG inSize, PVOID out, ULONG outSize, PULONG returned);

#define TARGET_NAME L"\\Device\\WkKsIoT"
#define CACHED_NAME L"\\Device\\WkKsIoT\\cached"
#define RESULT_NAME L"\\Device\\WkKsIoR"
#define RESULT_LINK L"\\DosDevices\\WKKSIO"
#define IOCTL_RESULT 0x222000
#define IOCTL_ECHO 0x222004       /* METHOD_BUFFERED, FILE_ANY_ACCESS */
#define IOCTL_FAST 0x222008       /* answered by FastIoDeviceControl */
#define IOCTL_REFUSE 0x22200C     /* completed STATUS_INVALID_DEVICE_REQUEST */
#define SENTINEL ((NTSTATUS)0x0000F00DL)
#define PORT ((PVOID)(ULONG_PTR)0x00C0FFEEUL)

typedef enum { DoInline, DoPend } TARGET_MODE;
typedef enum { FastSuccess, FastEnd, FastDecline, FastFailure, FastOverflow } FAST_MODE;

typedef struct {
    ULONG Kind;                   /* 'T' target, 'R' result, 'F' function device */
    PDEVICE_OBJECT Lower;
} EXT;

/* What the target saw of the last IRP and the last Fast I/O call. */
typedef struct {
    ULONG Irps, FastCalls, FastControls;
    UCHAR Major;
    KPROCESSOR_MODE Mode;
    PFILE_OBJECT File, Original;
    PKEVENT UserEvent;
    PVOID Apc;
    ULONG Key, Length, Flags;
    LARGE_INTEGER Offset;
    UCHAR Data[16];
    PLARGE_INTEGER FastOffset;
    BOOLEAN FastWait;
    ULONG FastKey, FastLength;
    PVOID FastBuffer;
    ULONG FastAtIrp;              /* FastControls when the IRP arrived */
    BOOLEAN Pended;
} SEEN;

static struct {
    PDEVICE_OBJECT Target, Result;
    TARGET_MODE Mode;
    FAST_MODE Fast;
    NTSTATUS CompleteStatus;
    ULONG CompleteInfo;
    UCHAR Fill;
    PIRP Pending;
    KTIMER Timer;
    KDPC Dpc;
    SEEN Seen;
    WORK_QUEUE_ITEM Work;
    char Log[6144];
    ULONG Used, Failures;
    BOOLEAN Done;
} g;

static FAST_IO_DISPATCH fastIo;
static UCHAR cachedMark;

/* ---------------------------------------------------------------- report */

static VOID append(const char *text)
{
    while (*text && g.Used + 1 < sizeof(g.Log)) g.Log[g.Used++] = *text++;
    g.Log[g.Used] = 0;
}

static VOID hex(char *out, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int i;
    for (i = 7; i >= 0; --i) { out[i] = digits[value & 15]; value >>= 4; }
    out[8] = 0;
}

/* The legacy driver's lines also go to the QEMU debug port (0xE9): NT 3.1
 * to 4.0 send DbgPrint to a kernel debugger only, and a leg that stops
 * part way leaves no floppy file behind. */
static VOID port(const char *text)
{
#ifdef WK_KSIO_NATIVE
    const char *p;
    for (p = text; *p; ++p) WRITE_PORT_UCHAR((PUCHAR)(ULONG_PTR)0xE9, (UCHAR)*p);
#else
    (void)text;
#endif
}

static VOID mark(const char *step)
{
    DbgPrint("WKKSIO: %s\n", step);
    port("WKKSIO: ");
    port(step);
    port("\r\n");
}

static VOID check(const char *name, int pass, ULONG got)
{
    char line[160], number[9];
    ULONG n = 0;
    const char *p;
    if (!pass) ++g.Failures;
    for (p = "WKKSIO: "; *p; ++p) line[n++] = *p;
    for (p = name; *p && n < 120; ++p) line[n++] = *p;
    for (p = pass ? " PASS" : " FAIL got 0x"; *p; ++p) line[n++] = *p;
    if (!pass) { hex(number, got); for (p = number; *p; ++p) line[n++] = *p; }
    line[n++] = '\r';
    line[n++] = '\n';
    line[n] = 0;
    DbgPrint("%s", line);
    port(line);
    append(line);
}

static VOID writeFloppy(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    HANDLE h;
    NTSTATUS s;
    RtlInitUnicodeString(&name, L"\\DosDevices\\A:\\KSIO.TXT");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    s = ZwCreateFile(&h, FILE_WRITE_DATA | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
                     FILE_SHARE_READ, FILE_OVERWRITE_IF, FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    if (!NT_SUCCESS(s)) { DbgPrint("WKKSIO: A:\\KSIO.TXT not opened (%08lx)\n", (ULONG)s); return; }
    ZwWriteFile(h, NULL, NULL, NULL, &io, g.Log, g.Used, NULL, NULL);
    ZwClose(h);
}

/* ---------------------------------------------------------------- target */

static VOID NTAPI completeLater(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PIRP irp = g.Pending;
    (void)dpc; (void)context; (void)a; (void)b;
    g.Pending = NULL;
    if (!irp) return;
    irp->IoStatus.Status = g.CompleteStatus;
    irp->IoStatus.Information = g.CompleteInfo;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS finishTarget(PIRP irp)
{
    if (g.Mode == DoPend) {
        LARGE_INTEGER due;
        IoMarkIrpPending(irp);
        g.Pending = irp;
        g.Seen.Pended = TRUE;
        due.QuadPart = -2000000;  /* 200 ms: the checks right after the call run first */
        KeSetTimer(&g.Timer, due, &g.Dpc);
        return STATUS_PENDING;
    }
    irp->IoStatus.Status = g.CompleteStatus;
    irp->IoStatus.Information = g.CompleteInfo;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return g.CompleteStatus;
}

static VOID fill(PVOID buffer, ULONG length, UCHAR value)
{
    PUCHAR p = buffer;
    while (length--) *p++ = value;
}

static NTSTATUS target(PIRP irp, PIO_STACK_LOCATION s)
{
    SEEN *v = &g.Seen;
    ULONG n;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE:
        /* "\cached" files take XP's Fast I/O path: the field is the signal. */
        if (s->FileObject && s->FileObject->FileName.Length)
            s->FileObject->PrivateCacheMap = &cachedMark;
        break;
    case IRP_MJ_CLEANUP:
        if (s->FileObject) s->FileObject->PrivateCacheMap = NULL;
        break;
    case IRP_MJ_CLOSE:
        break;
    case IRP_MJ_READ:
    case IRP_MJ_WRITE:
    case IRP_MJ_DEVICE_CONTROL:
        ++v->Irps;
        v->Major = s->MajorFunction;
        v->Mode = irp->RequestorMode;
        v->File = s->FileObject;
        v->Original = irp->Tail.Overlay.OriginalFileObject;
        v->UserEvent = irp->UserEvent;
        v->Apc = irp->Overlay.AsynchronousParameters.UserApcContext;
        v->Flags = irp->Flags;
        v->FastAtIrp = v->FastControls;
        if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
            ULONG code = s->Parameters.DeviceIoControl.IoControlCode, i;
            PUCHAR b = irp->AssociatedIrp.SystemBuffer;
            v->Key = code;
            v->Length = s->Parameters.DeviceIoControl.InputBufferLength;
            if (code == IOCTL_REFUSE) {
                g.CompleteStatus = STATUS_INVALID_DEVICE_REQUEST;
                g.CompleteInfo = 0;
            } else if (b && v->Length == 8 && s->Parameters.DeviceIoControl.OutputBufferLength >= 8) {
                UCHAR t[8];
                for (i = 0; i < 8; ++i) t[i] = b[7 - i];
                for (i = 0; i < 8; ++i) b[i] = t[i];
            }
        } else {
            v->Key = s->MajorFunction == IRP_MJ_READ ? s->Parameters.Read.Key : s->Parameters.Write.Key;
            v->Length = s->Parameters.Read.Length;
            v->Offset = s->Parameters.Read.ByteOffset;
            n = v->Length < sizeof(v->Data) ? v->Length : sizeof(v->Data);
            if (irp->AssociatedIrp.SystemBuffer) {
                if (s->MajorFunction == IRP_MJ_WRITE) RtlCopyMemory(v->Data, irp->AssociatedIrp.SystemBuffer, n);
                else fill(irp->AssociatedIrp.SystemBuffer, v->Length, g.Fill);
            }
        }
        return finishTarget(irp);
    default:
        irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
        irp->IoStatus.Information = 0;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static BOOLEAN NTAPI fastTransfer(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length, BOOLEAN wait,
                                  ULONG key, PVOID buffer, PIO_STATUS_BLOCK io, PDEVICE_OBJECT device)
{
    SEEN *v = &g.Seen;
    (void)file;
    if (device != g.Target) return FALSE;
    ++v->FastCalls;
    v->FastOffset = offset;
    v->FastWait = wait;
    v->FastKey = key;
    v->FastLength = length;
    v->FastBuffer = buffer;
    switch (g.Fast) {
    case FastSuccess: io->Status = STATUS_SUCCESS; io->Information = 7; return TRUE;
    case FastEnd: io->Status = STATUS_END_OF_FILE; io->Information = 0; return TRUE;
    case FastFailure: io->Status = STATUS_UNSUCCESSFUL; io->Information = 0; return TRUE;
    case FastOverflow: io->Status = STATUS_BUFFER_OVERFLOW; io->Information = 3; return TRUE;
    default: return FALSE;
    }
}

static BOOLEAN NTAPI fastRead(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length, BOOLEAN wait,
                              ULONG key, PVOID buffer, PIO_STATUS_BLOCK io, PDEVICE_OBJECT device)
{
    return fastTransfer(file, offset, length, wait, key, buffer, io, device);
}

static BOOLEAN NTAPI fastWrite(PFILE_OBJECT file, PLARGE_INTEGER offset, ULONG length, BOOLEAN wait,
                               ULONG key, PVOID buffer, PIO_STATUS_BLOCK io, PDEVICE_OBJECT device)
{
    return fastTransfer(file, offset, length, wait, key, buffer, io, device);
}

static BOOLEAN NTAPI fastControl(PFILE_OBJECT file, BOOLEAN wait, PVOID in, ULONG inSize, PVOID out,
                                 ULONG outSize, ULONG code, PIO_STATUS_BLOCK io, PDEVICE_OBJECT device)
{
    (void)file; (void)in; (void)inSize; (void)out; (void)outSize;
    /* The result device and every other request go the IRP way. */
    if (device != g.Target) return FALSE;
    ++g.Seen.FastControls;
    g.Seen.FastWait = wait;
    if (code != IOCTL_FAST) return FALSE;
    io->Status = STATUS_SUCCESS;
    io->Information = 4;
    return TRUE;
}

/* ---------------------------------------------------------------- checks */

static PFILE_OBJECT openTarget(const WCHAR *path, BOOLEAN synchronous, HANDLE *handle)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK io;
    PFILE_OBJECT file = NULL;
    NTSTATUS s;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    s = ZwCreateFile(handle, GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, &oa, &io, NULL, 0,
                     FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                     synchronous ? FILE_SYNCHRONOUS_IO_NONALERT : 0, NULL, 0);
    if (NT_SUCCESS(s)) {
        s = ObReferenceObjectByHandle(*handle, 0, NULL, KernelMode, (PVOID *)&file, NULL);
        if (!NT_SUCCESS(s)) ZwClose(*handle);
    }
    check(synchronous ? "open synchronous target" : "open asynchronous target", NT_SUCCESS(s), (ULONG)s);
    return NT_SUCCESS(s) ? file : NULL;
}

static VOID closeTarget(PFILE_OBJECT file, HANDLE handle)
{
    if (!file) return;
    ObDereferenceObject(file);
    ZwClose(handle);
}

static BOOLEAN signalled(PKEVENT event)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return (BOOLEAN)(KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
}

static BOOLEAN waitFor(PKEVENT event)
{
    LARGE_INTEGER limit;
    limit.QuadPart = -50000000;   /* 5 s */
    return (BOOLEAN)(KeWaitForSingleObject(event, Executive, KernelMode, FALSE, &limit) == STATUS_SUCCESS);
}

static BOOLEAN all(const UCHAR *p, ULONG n, UCHAR value)
{
    while (n--) if (*p++ != value) return FALSE;
    return TRUE;
}

static VOID arm(TARGET_MODE mode, NTSTATUS status, ULONG info, UCHAR value)
{
    RtlZeroMemory(&g.Seen, sizeof(g.Seen));
    g.Mode = mode;
    g.CompleteStatus = status;
    g.CompleteInfo = info;
    g.Fill = value;
}

static VOID readChecks(PFILE_OBJECT sync, PFILE_OBJECT async, PKEVENT event)
{
    static UCHAR buffer[16];
    IO_STATUS_BLOCK io;
    NTSTATUS s;

    /* C1: synchronous file, no event, completed in the dispatch routine. */
    arm(DoInline, STATUS_SUCCESS, 16, 0x5A);
    fill(buffer, 16, 0);
    sync->CurrentByteOffset.QuadPart = 0x200;
    sync->FinalStatus = SENTINEL;
    s = KsReadFile(sync, NULL, PORT, &io, buffer, 16, 0x4B4B, KernelMode);
    check("C1 read returns SUCCESS", s == STATUS_SUCCESS, (ULONG)s);
    check("C1 status block SUCCESS, 16 bytes", io.Status == STATUS_SUCCESS && io.Information == 16, (ULONG)io.Information);
    check("C1 data copied back", all(buffer, 16, 0x5A), buffer[0]);
    check("C1 one IRP_MJ_READ, kernel mode", g.Seen.Irps == 1 && g.Seen.Major == IRP_MJ_READ && g.Seen.Mode == KernelMode, g.Seen.Irps);
    check("C1 stack and original file object", g.Seen.File == sync && g.Seen.Original == sync, (ULONG)(ULONG_PTR)g.Seen.Original);
    check("C1 key, length, current byte offset", g.Seen.Key == 0x4B4B && g.Seen.Length == 16 && g.Seen.Offset.QuadPart == 0x200, g.Seen.Key);
    check("C1 no user event, port context kept", g.Seen.UserEvent == NULL && g.Seen.Apc == PORT, (ULONG)(ULONG_PTR)g.Seen.Apc);
    check("C1 file FinalStatus SUCCESS and Event set", sync->FinalStatus == STATUS_SUCCESS && signalled(&sync->Event), (ULONG)sync->FinalStatus);

    mark("C3 call");
    /* C3: synchronous file, caller's event, pended and completed later with a
     * warning: KS waits on the file's event and returns FinalStatus. */
    arm(DoPend, STATUS_BUFFER_OVERFLOW, 16, 0x6B);
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    fill(buffer, 16, 0);
    s = KsReadFile(sync, event, NULL, &io, buffer, 16, 0, KernelMode);
    check("C3 pended read returns FinalStatus (BUFFER_OVERFLOW)", s == STATUS_BUFFER_OVERFLOW, (ULONG)s);
    check("C3 status block and data after the wait", io.Status == STATUS_BUFFER_OVERFLOW && io.Information == 16 && all(buffer, 16, 0x6B), (ULONG)io.Status);
    check("C3 caller's event set, user event on the IRP", signalled(event) && g.Seen.UserEvent == event && g.Seen.Pended, (ULONG)(ULONG_PTR)g.Seen.UserEvent);

    mark("C4 call");
    /* C4: asynchronous file, caller's event, pended: STATUS_PENDING; the
     * event is cleared at the call and set at completion; the file's own
     * Event and FinalStatus stay as they were. */
    arm(DoPend, STATUS_SUCCESS, 16, 0x7C);
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    KeSetEvent(&async->Event, IO_NO_INCREMENT, FALSE);
    async->FinalStatus = SENTINEL;
    s = KsReadFile(async, event, NULL, &io, buffer, 16, 0, KernelMode);
    check("C4 asynchronous read returns PENDING", s == STATUS_PENDING, (ULONG)s);
    check("C4 caller's event cleared at the call", !signalled(event), 0);
    check("C4 caller's event set at completion", waitFor(event), 0);
    check("C4 status block SUCCESS, 16 bytes", io.Status == STATUS_SUCCESS && io.Information == 16, (ULONG)io.Status);
    check("C4 file Event cleared, FinalStatus untouched", !signalled(&async->Event) && async->FinalStatus == SENTINEL, (ULONG)async->FinalStatus);

    mark("C5 call");
    /* C5: asynchronous file, no event: the file's Event and FinalStatus. */
    arm(DoPend, STATUS_SUCCESS, 16, 0x7D);
    async->FinalStatus = SENTINEL;
    s = KsReadFile(async, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C5 asynchronous read without event returns PENDING", s == STATUS_PENDING, (ULONG)s);
    check("C5 file Event set at completion", waitFor(&async->Event), 0);
    check("C5 file FinalStatus SUCCESS", async->FinalStatus == STATUS_SUCCESS && io.Information == 16, (ULONG)async->FinalStatus);
}

static VOID writeChecks(PFILE_OBJECT sync, PKEVENT event)
{
    static UCHAR buffer[12];
    IO_STATUS_BLOCK io;
    NTSTATUS s;
    /* C2: synchronous file, caller's event, completed in the dispatch routine. */
    arm(DoInline, STATUS_SUCCESS, 12, 0);
    fill(buffer, 12, 0x33);
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    sync->FinalStatus = SENTINEL;
    s = KsWriteFile(sync, event, NULL, &io, buffer, 12, 7, KernelMode);
    check("C2 write returns SUCCESS", s == STATUS_SUCCESS && io.Status == STATUS_SUCCESS && io.Information == 12, (ULONG)s);
    check("C2 one IRP_MJ_WRITE with the data and key", g.Seen.Irps == 1 && g.Seen.Major == IRP_MJ_WRITE &&
          g.Seen.Key == 7 && all(g.Seen.Data, 12, 0x33), g.Seen.Key);
    check("C2 caller's event set, file Event and FinalStatus set", signalled(event) && signalled(&sync->Event) &&
          sync->FinalStatus == STATUS_SUCCESS, (ULONG)sync->FinalStatus);
}

static VOID fastChecks(PFILE_OBJECT cached)
{
    static UCHAR buffer[16];
    IO_STATUS_BLOCK io;
    NTSTATUS s;
    if (!cached) return;
    check("C6 cached open has PrivateCacheMap", cached->PrivateCacheMap != NULL, 0);
    arm(DoInline, STATUS_SUCCESS, 16, 0x11);
    g.Fast = FastSuccess;
    s = KsReadFile(cached, NULL, NULL, &io, buffer, 16, 0x99, KernelMode);
    check("C6 Fast I/O read answers SUCCESS without an IRP", s == STATUS_SUCCESS && io.Information == 7 &&
          g.Seen.FastCalls == 1 && g.Seen.Irps == 0, g.Seen.Irps);
    check("C6 Fast I/O arguments (file offset, wait, key, buffer, length)",
          g.Seen.FastOffset == &cached->CurrentByteOffset && g.Seen.FastWait && g.Seen.FastKey == 0x99 &&
          g.Seen.FastBuffer == buffer && g.Seen.FastLength == 16, g.Seen.FastKey);
    arm(DoInline, STATUS_SUCCESS, 16, 0x12);
    g.Fast = FastEnd;
    s = KsReadFile(cached, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C7 Fast I/O END_OF_FILE kept", s == STATUS_END_OF_FILE && g.Seen.Irps == 0, (ULONG)s);
    arm(DoInline, STATUS_SUCCESS, 16, 0x13);
    g.Fast = FastDecline;
    s = KsReadFile(cached, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C8 declined Fast I/O read goes by IRP", s == STATUS_SUCCESS && g.Seen.FastCalls == 1 && g.Seen.Irps == 1 &&
          all(buffer, 16, 0x13), g.Seen.Irps);
    arm(DoInline, STATUS_SUCCESS, 16, 0x14);
    g.Fast = FastFailure;
    s = KsReadFile(cached, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C9 Fast I/O UNSUCCESSFUL read retried by IRP", s == STATUS_SUCCESS && g.Seen.FastCalls == 1 && g.Seen.Irps == 1, g.Seen.Irps);
    arm(DoInline, STATUS_SUCCESS, 16, 0);
    g.Fast = FastSuccess;
    s = KsWriteFile(cached, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C10 Fast I/O write SUCCESS without an IRP", s == STATUS_SUCCESS && g.Seen.Irps == 0 && g.Seen.FastCalls == 1, g.Seen.Irps);
    arm(DoInline, STATUS_SUCCESS, 16, 0);
    g.Fast = FastOverflow;
    s = KsWriteFile(cached, NULL, NULL, &io, buffer, 16, 0, KernelMode);
    check("C10 Fast I/O write BUFFER_OVERFLOW retried by IRP", s == STATUS_SUCCESS && g.Seen.FastCalls == 1 && g.Seen.Irps == 1, g.Seen.Irps);
    g.Fast = FastDecline;
}

static VOID userModeChecks(PFILE_OBJECT sync, PKEVENT event)
{
    static UCHAR buffer[16];
    IO_STATUS_BLOCK io;
    NTSTATUS s;
    /* C11: a user-mode request with a kernel buffer fails the probe; the
     * caller's event was already cleared; nothing reaches the driver. */
    arm(DoInline, STATUS_SUCCESS, 16, 0x21);
    KeSetEvent(event, IO_NO_INCREMENT, FALSE);
    s = KsReadFile(sync, event, NULL, &io, buffer, 16, 0, UserMode);
    check("C11 user-mode read of a kernel buffer: ACCESS_VIOLATION", s == STATUS_ACCESS_VIOLATION, (ULONG)s);
    check("C11 event cleared, no IRP", !signalled(event) && g.Seen.Irps == 0 && g.Seen.FastCalls == 0, g.Seen.Irps);
    arm(DoInline, STATUS_SUCCESS, 16, 0);
    s = KsWriteFile(sync, NULL, NULL, &io, buffer, 16, 0, UserMode);
    check("C11 user-mode write of a kernel buffer: ACCESS_VIOLATION", s == STATUS_ACCESS_VIOLATION && g.Seen.Irps == 0, (ULONG)s);
}

static VOID controlChecks(PFILE_OBJECT sync)
{
    static UCHAR in[8] = { 'K', 'S', 'I', 'O', 'C', 'T', 'L', '1' }, out[8];
    ULONG returned, i;
    NTSTATUS s;
    BOOLEAN reversed;

    arm(DoInline, STATUS_SUCCESS, 8, 0);
    sync->FinalStatus = SENTINEL;
    returned = 0xFFFF;
    s = KsSynchronousIoControlDevice(sync, KernelMode, IOCTL_ECHO, in, 8, out, 8, &returned);
    for (reversed = TRUE, i = 0; i < 8; ++i) if (out[i] != in[7 - i]) reversed = FALSE;
    check("C12 device control returns SUCCESS, 8 bytes", s == STATUS_SUCCESS && returned == 8 && reversed, (ULONG)s);
    check("C12 FastIoDeviceControl asked first, then one IRP", g.Seen.FastControls == 1 && g.Seen.FastAtIrp == 1 && g.Seen.Irps == 1 &&
          g.Seen.Major == IRP_MJ_DEVICE_CONTROL, g.Seen.FastControls);
    check("C12 kernel mode, file and original file object", g.Seen.Mode == KernelMode && g.Seen.File == sync &&
          g.Seen.Original == sync, (ULONG)(ULONG_PTR)g.Seen.Original);
    check("C12 IRP_SYNCHRONOUS_API set", (g.Seen.Flags & IRP_SYNCHRONOUS_API) != 0, g.Seen.Flags);
    check("C12 file FinalStatus SUCCESS", sync->FinalStatus == STATUS_SUCCESS, (ULONG)sync->FinalStatus);

    mark("C13 call");
    arm(DoPend, STATUS_SUCCESS, 8, 0);
    returned = 0;
    s = KsSynchronousIoControlDevice(sync, KernelMode, IOCTL_ECHO, in, 8, out, 8, &returned);
    check("C13 pended device control waited for", s == STATUS_SUCCESS && returned == 8 && g.Seen.Pended, (ULONG)s);

    arm(DoInline, STATUS_SUCCESS, 8, 0);
    s = KsSynchronousIoControlDevice(sync, UserMode, IOCTL_ECHO, in, 8, out, 8, &returned);
    check("C14 user-mode device control: RequestorMode UserMode", s == STATUS_SUCCESS && g.Seen.Mode == UserMode &&
          g.Seen.FastControls == 1, (ULONG)g.Seen.Mode);

    arm(DoInline, STATUS_SUCCESS, 8, 0);
    returned = 0;
    s = KsSynchronousIoControlDevice(sync, KernelMode, IOCTL_FAST, in, 8, out, 8, &returned);
    check("C15 Fast I/O device control answers without an IRP", s == STATUS_SUCCESS && returned == 4 &&
          g.Seen.Irps == 0 && g.Seen.FastWait, returned);

    arm(DoInline, STATUS_SUCCESS, 0, 0);
    returned = 0xFFFF;
    s = KsSynchronousIoControlDevice(sync, KernelMode, IOCTL_REFUSE, in, 8, out, 8, &returned);
    /* XP SP3 0x19b1d stores the status block's Information, which the I/O
     * manager does not write for an error completed without pending: the
     * count is not part of the reading (the guest legs showed it unwritten
     * on NT 3.1 to 4.0 with both KS images). */
    check("C16 refused device control returns the driver's status",
          s == STATUS_INVALID_DEVICE_REQUEST, (ULONG)s);
}

/* The caller's event is an event object, as XP's KsReadFile, KsWriteFile
 * and the I/O manager's completion reference and dereference it: a KEVENT
 * of the probe's own storage is not one (an object header is read before
 * it). NT 3.1 exports no ZwCreateEvent; NtCreateEvent is the same service,
 * called here from a system worker thread (previous mode kernel). */
#ifdef WK_KSIO_NATIVE
NTSYSAPI NTSTATUS NTAPI NtCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
                                      EVENT_TYPE type, BOOLEAN state);
#endif

static PKEVENT openEvent(HANDLE *handle)
{
    PKEVENT event = NULL;
    NTSTATUS s;
#ifdef WK_KSIO_NATIVE
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, NULL, 0, NULL, NULL);
    s = NtCreateEvent(handle, EVENT_ALL_ACCESS, &oa, NotificationEvent, FALSE);
    if (NT_SUCCESS(s)) {
        s = ObReferenceObjectByHandle(*handle, 0, NULL, KernelMode, (PVOID *)&event, NULL);
        if (!NT_SUCCESS(s)) { ZwClose(*handle); event = NULL; }
    }
#else
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\WkKsIoEvent");
    event = IoCreateNotificationEvent(&name, handle);
    s = event ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
    /* Valid while the handle is open; the probe holds its own reference. */
    if (event) ObReferenceObject(event);
#endif
    check("caller's event is an event object", NT_SUCCESS(s), (ULONG)s);
#ifdef WK_KSIO_NATIVE
    if (event) KeResetEvent(event);   /* NT 3.1 exports no KeClearEvent */
#else
    if (event) KeClearEvent(event);
#endif
    return event;
}

static VOID NTAPI runChecks(PVOID context)
{
    HANDLE hs = NULL, ha = NULL, hc = NULL, he = NULL;
    PFILE_OBJECT sync, async, cached;
    PKEVENT event;
    char count[40];
    ULONG n;
    (void)context;
    mark("checks start");
    event = openEvent(&he);
    mark("event ready");
    sync = openTarget(TARGET_NAME, TRUE, &hs);
    async = openTarget(TARGET_NAME, FALSE, &ha);
    cached = openTarget(CACHED_NAME, TRUE, &hc);
    if (sync && async && event) {
        check("synchronous open has FO_SYNCHRONOUS_IO, asynchronous has not",
              (sync->Flags & FO_SYNCHRONOUS_IO) && !(async->Flags & FO_SYNCHRONOUS_IO), async->Flags);
        readChecks(sync, async, event);
        mark("write checks");
        writeChecks(sync, event);
        mark("user-mode checks");
        userModeChecks(sync, event);
        mark("control checks");
        controlChecks(sync);
    }
    mark("Fast I/O checks");
    fastChecks(cached);
    closeTarget(cached, hc);
    closeTarget(async, ha);
    closeTarget(sync, hs);
    if (event) closeTarget((PFILE_OBJECT)event, he);
    n = g.Failures;
    {
        const char *p = g.Failures ? "RESULT FAIL (" : "RESULT PASS (";
        ULONG i = 0, d = 1;
        while (*p) count[i++] = *p++;
        while (d * 10 <= n) d *= 10;
        for (; d; d /= 10) count[i++] = (char)('0' + (n / d) % 10);
        for (p = " failure(s))"; *p; ++p) count[i++] = *p;
        count[i] = 0;
    }
    {
        char line[64];
        ULONG i = 0;
        const char *p;
        for (p = "WKKSIO: "; *p; ++p) line[i++] = *p;
        for (p = count; *p; ++p) line[i++] = *p;
        line[i++] = '\r';
        line[i++] = '\n';
        line[i] = 0;
        DbgPrint("%s", line);
        append(line);
    }
    mark("floppy");
    writeFloppy();
    g.Done = TRUE;
    mark("done");
}

/* ---------------------------------------------------------------- dispatch */

static NTSTATUS result(PIRP irp, PIO_STACK_LOCATION s)
{
    NTSTATUS status = STATUS_SUCCESS;
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        ULONG n = g.Used + 1;
        if (s->Parameters.DeviceIoControl.IoControlCode != IOCTL_RESULT) status = STATUS_INVALID_DEVICE_REQUEST;
        else if (!g.Done) status = STATUS_DEVICE_NOT_READY;
        else {
            if (n > s->Parameters.DeviceIoControl.OutputBufferLength) n = s->Parameters.DeviceIoControl.OutputBufferLength;
            RtlCopyMemory(irp->AssociatedIrp.SystemBuffer, g.Log, n);
            irp->IoStatus.Information = n;
        }
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    EXT *x = device->DeviceExtension;
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    if (x->Kind == 'T') return target(irp, s);
    if (x->Kind == 'R') return result(irp, s);
#ifndef WK_KSIO_NATIVE
    if (s->MajorFunction == IRP_MJ_POWER) {
        PoStartNextPowerIrp(irp);
        IoSkipCurrentIrpStackLocation(irp);
        return PoCallDriver(x->Lower, irp);
    }
    if (s->MajorFunction == IRP_MJ_PNP && s->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        NTSTATUS status;
        PDEVICE_OBJECT lower = x->Lower;
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(lower, irp);
        IoDetachDevice(lower);
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(x->Lower, irp);
#else
    irp->IoStatus.Status = STATUS_INVALID_DEVICE_REQUEST;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_INVALID_DEVICE_REQUEST;
#endif
}

#ifndef WK_KSIO_NATIVE
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    EXT *x;
    NTSTATUS status = IoCreateDevice(driver, sizeof(EXT), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) return status;
    x = device->DeviceExtension;
    x->Kind = 'F';
    x->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!x->Lower) { IoDeleteDevice(device); return STATUS_NO_SUCH_DEVICE; }
    device->Flags |= DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
#endif

static NTSTATUS makeDevice(PDRIVER_OBJECT driver, const WCHAR *path, ULONG kind, PDEVICE_OBJECT *out)
{
    UNICODE_STRING name;
    NTSTATUS status;
    RtlInitUnicodeString(&name, path);
    status = IoCreateDevice(driver, sizeof(EXT), &name, FILE_DEVICE_UNKNOWN, 0, FALSE, out);
    if (!NT_SUCCESS(status)) return status;
    ((EXT *)(*out)->DeviceExtension)->Kind = kind;
    ((EXT *)(*out)->DeviceExtension)->Lower = NULL;
    (*out)->Flags |= DO_BUFFERED_IO;
    (*out)->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    UNICODE_STRING link, name;
    NTSTATUS status;
    ULONG i;
    (void)path;
    mark("DriverEntry");
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
#ifndef WK_KSIO_NATIVE
    driver->DriverExtension->AddDevice = addDevice;
#endif
    RtlZeroMemory(&fastIo, sizeof(fastIo));
    fastIo.SizeOfFastIoDispatch = sizeof(fastIo);
    fastIo.FastIoRead = fastRead;
    fastIo.FastIoWrite = fastWrite;
    fastIo.FastIoDeviceControl = fastControl;
    driver->FastIoDispatch = &fastIo;
    KeInitializeTimer(&g.Timer);
    KeInitializeDpc(&g.Dpc, completeLater, NULL);
    g.Fast = FastDecline;
    status = makeDevice(driver, TARGET_NAME, 'T', &g.Target);
    if (NT_SUCCESS(status)) status = makeDevice(driver, RESULT_NAME, 'R', &g.Result);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKKSIO: devices not created (%08lx)\n", (ULONG)status);
        if (g.Target) IoDeleteDevice(g.Target);
        return status;
    }
    RtlInitUnicodeString(&link, RESULT_LINK);
    RtlInitUnicodeString(&name, RESULT_NAME);
    IoCreateSymbolicLink(&link, &name);
    /* No unload: the devices and the checks' state stay for the reading. */
    ExInitializeWorkItem(&g.Work, runChecks, NULL);
    ExQueueWorkItem(&g.Work, DelayedWorkQueue);
    mark("DriverEntry queued the checks");
    return STATUS_SUCCESS;
}
