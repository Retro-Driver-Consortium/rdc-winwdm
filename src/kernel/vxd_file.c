/* Stage 2 of the VMM backend: files for hosted drivers (design record 0008).
 * IoCreateFile, ZwCreateFile, ZwReadFile, ZwWriteFile and
 * ZwQueryInformationFile, for a file of the system's through IFSMgr's
 * ring-0 file services and for a device stage 2 hosts through its own I/O
 * manager; and stage 2's own reads of driver images (section 3.9).
 *
 * Every call into IFSMgr for a hosted driver is made by the file worker, a
 * thread of the VMM's own (record 0008, section 3.2), made at
 * Kernel32_Initialized (record 0021), never by a WINWDM thread or in the
 * dispatch pass: a file system may wait for what the
 * code the pass interrupted holds, or for a hosted driver whose IRPs the pass
 * completes. A WINWDM thread queues its request and waits on the request's
 * event; the worker makes the call and queues the request's DPC, which sets
 * the event. Windows 95 does not preempt ring-0 code but for hardware
 * interrupts, and no interrupt handler touches the queue, so the queue needs
 * only interrupts masked (record 0004, section 3.2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_vmm.h"
#include "vxd_plat31.h"
#include "vxd_tree31.h"
#include "wdmfile.h"

/* IFSMgr's ring-0 functions and the values of their registers (the
 * Windows 98 Second Edition DDK's IFS.H and IFSMGR.INC; record 0008,
 * section 2). */
#define R0_OPENCREATFILE   0xD500
#define R0_READFILE        0xD600
#define R0_WRITEFILE       0xD601
#define R0_CLOSEFILE       0xD700
#define R0_GETFILESIZE     0xD800
#define R0_FILEATTRIBUTES  0x4300
#define GET_ATTRIBUTES     0
#define SET_ATTRIBUTES     1
#define R0_DELETEFILE      0x4100
#define R0_RENAMEFILE      0x5600
#define ACCESS_READONLY    0x0000
#define ACCESS_WRITEONLY   0x0001
#define ACCESS_READWRITE   0x0002
#define SHARE_DENYREADWRITE 0x0010
#define SHARE_DENYWRITE    0x0020
#define SHARE_DENYREAD     0x0030
#define SHARE_DENYNONE     0x0040
#define OPEN_FLAGS_NOCRITERR 0x2000
#define OPEN_FLAGS_COMMIT  0x4000
#define ACTION_OPENEXISTING    0x01
#define ACTION_REPLACEEXISTING 0x02
#define ACTION_CREATENEW       0x10
#define ACTION_OPENALWAYS      0x11
#define ACTION_CREATEALWAYS    0x12
#define ACTION_CREATED     2
/* DH of the open: "R0_NO_CACHE SHR 8" (IFS.H R0_NO_CACHE 0100h; the
 * services page, record 0186, section 3). */
#define R0_NO_CACHE        0x0100
/* INT 21h's drive IOCTLs (record 0186, section 4.4): 4408h answers AX 0 for
 * a removable medium, 1 for a fixed one; 4409h's DX bit 12 is a remote
 * drive, bit 15 a substituted one. */
#define DOS_IOCTL_REMOVABLE 0x4408
#define DOS_IOCTL_REMOTE   0x4409
#define DOS_REMOTE_BIT     0x1000
#define DOS_SUBST_BIT      0x8000
/* INT 21h's free space, DL the 1-based drive: AX FFFFh for a drive it will
 * not serve, else CX the bytes per sector. IFSMgr's own R0_GETDISKFREESPACE
 * answers FFFFh for drive C on Windows 95 (record 0186, section 4.4). */
#define DOS_GET_FREE_SPACE 0x3600
#define DOS_NO_DRIVE       0xFFFF

#define WK_PATH_BYTES 260

typedef struct _WK_FILE_REQUEST {
    struct _WK_FILE_REQUEST *Next;
    UCHAR Kind;
    BOOLEAN Refused;                   /* not called: no worker */
    WK_FILE_CALL Call;
    ULONG Carry;
    LONG (*NativeRoutine)(PVOID);
    PVOID NativeContext;
    LONG NativeResult;
    KEVENT Done;
    KDPC Dpc;
    BOOLEAN Delete;
    BOOLEAN Unaligned;                 /* an end write refused: the size not a whole number of sectors */
    ULONG Sector;                      /* REQUEST_END_WRITE: the sector rule; REQUEST_UNCACHED_OPEN: found */
    char DeletePath[WK_PATH_BYTES];
} WK_FILE_REQUEST;

#define REQUEST_CALL      0            /* one call, waited for */
#define REQUEST_END_WRITE 1            /* the size, then a write there, as one (section 3.4) */
#define REQUEST_CLOSE     2            /* nobody waits: the worker frees it */
#define REQUEST_NATIVE    3            /* another VMM service, waited for */
#define REQUEST_UNCACHED_OPEN 4        /* the drive's class and sector size, then the open (record 0186, 4.4) */
#define REQUEST_DRIVE_CLASS 5          /* Esi's drive: Carry set unless it is a local fixed one (record 0186, 4.9) */

/* A file object of this module's: the FILE_OBJECT is what every user sees.
 * Every handle to a file object is made here. */
typedef struct {
    FILE_OBJECT File;
    BOOLEAN System;                    /* a file of the system's, else of a hosted device */
    BOOLEAN Opened;                    /* the IFS handle is open, or CREATE succeeded */
    BOOLEAN DeleteOnClose;             /* FILE_DELETE_ON_CLOSE: not cancelled by a disposition of FALSE */
    ULONG SectorSize;                  /* a file of the system's opened uncached on a local fixed drive, else 0 */
    ACCESS_MASK Granted;               /* generic rights turned into file rights */
    PWCH Name;                         /* FileName's buffer */
    ULONG Handle;                      /* IFSMgr's */
    WK_FILE_REQUEST *Close;            /* reserved at the open (section 3.8) */
    PIRP Teardown[2];                  /* a hosted device's CLEANUP and CLOSE, reserved at the open */
    VOID (*Closed)(PVOID context);     /* the gateway's, told once CLOSE has been sent (record 0029) */
    PVOID ClosedContext;
    KPROCESSOR_MODE Mode;              /* the CREATE's, given to its CLEANUP and CLOSE too */
    WORK_QUEUE_ITEM Later;             /* their sending, where the last reference cannot wait */
    char Path[WK_PATH_BYTES];
} WK_FILE;

#define WORKER_NONE     0              /* no worker: files of the system's refused */
#define WORKER_STARTING 1              /* asked for, not yet run: requests wait for its first run */
#define WORKER_MADE     2              /* made at Kernel32_Initialized, not yet run */
#define WORKER_RUNNING  3              /* it has run: image reads go through it too */
/* A registry call of the worker that lasts this long waits for a lock,
 * perhaps one that the blocked caller of WINWDM holds. */
#define NATIVE_HELD_MS 1000
/* This long, it waits for that caller for certain, and a caller that is to
 * wait however long it takes goes on as well. */
#define NATIVE_LOCKED_MS 10000
/* The same for one file request, which a drive that has to start can hold
 * up for a while by itself. */
#define FILE_LOCKED_MS 30000
static volatile LONG workerState;
static WK_FILE_REQUEST *queueHead, *queueTail;
static volatile BOOLEAN nativeBusy;    /* the worker is inside a native call */
static ULONG nativeSince;              /* the clock when it began */
static BOOLEAN nativeClosed;           /* Kernel32_Shutdown has come */
static volatile BOOLEAN workerBusy;    /* the worker is serving */
static ULONG requestSince;             /* the clock when it began its request */
static ULONG callerSemaphore;          /* what blocked callers of WINWDM wait on */
static ULONG callersBlocked;
static ULONG callersWaiting;           /* inside runSync's wait, blocked or not */
static ULONG callersAble;              /* those of them whose own state lets them block */
static ULONG closedAt;                 /* the clock at Kernel32_Shutdown */
static volatile BOOLEAN callersLeave;  /* the ticks end */

WK_FILE_WORKER_STATUS WkFileWorkerStatus(VOID)
{
    LONG state = workerState;
    if (state == WORKER_RUNNING) return WK_FILE_WORKER_READY;
    return state == WORKER_NONE ? WK_FILE_WORKER_ABSENT : WK_FILE_WORKER_PENDING;
}

/* IoBuild*Request's AllocationFlags bit (vxd_hio.c): IoFreeIrp frees the
 * IRP's system buffer and MDLs. */
#define WK_IRP_BUILT 0x40

static VOID copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static VOID zero(PVOID d, ULONG n) { PUCHAR a = d; while (n--) *a++ = 0; }

#ifdef WK_VMM_LOGGING
static BOOLEAN logSaving, logRetired, exitLogRequested;

/* System_Exit and Device_Reboot_Notify, once per run: one line and no save.
 * The queued save of earlier builds never ran on Windows 95, retail and
 * OSR2 alike, at shutdown or restart (record 0093, section 4), so the
 * automatic save is off here even with AutoSave 1; KITCHK /LOG is the
 * route. No file work, registry call or wait in these callbacks. */
VOID WK_CDECL WkFileQueueLogSave(VOID)
{
    ULONG token;

    if (WkPlatKind() != WK_PLATFORM_95) return;
    token = WkPlatDisable();
    if (exitLogRequested) {
        WkPlatRestore(token);
        return;
    }
    exitLogRequested = TRUE;
    WkPlatRestore(token);
    WkPlatDebug(WkLogGetAutoSave()
        ? "WINWDM: automatic log save is off on this system, use KITCHK /LOG\r\n"
        : "WINWDM: automatic log save is off (Diagnostics\\AutoSave), use KITCHK /LOG\r\n");
}

static unsigned long WK_CDECL logFileCall(WK_FILE_CALL *call)
{
    return WkPlatFileCall(call);
}

/* WK_LOG_SAVE: the task-time DIOC caller owns this save while IFSMgr may
 * yield. The interrupt gate raises WkIrql. */
int WkLogSaveNow(void)
{
    ULONG token;
    int saved;

    if (WkPlatKind() != WK_PLATFORM_95 || WkIrql != PASSIVE_LEVEL || WkSchedInPass())
        return 0;
    token = WkPlatDisable();
    if (logSaving || logRetired || !(token & WK_PLAT_INTERRUPT_FLAG)) {
        WkPlatRestore(token);
        return 0;
    }
    logSaving = TRUE;
    WkPlatRestore(token);
    saved = WkLogSaveIfs(WkPlatWindowsDirectory(), WkVxdLoaded("IFSMGR") ? logFileCall : 0);
    token = WkPlatDisable();
    logSaving = FALSE;
    WkPlatRestore(token);
    WkHangWrite();                     /* the application's thread (record 0198, 4.1) */
    return saved;
}

/* WK_LOG_RETIRE: under the same mask as the save's ownership, so a save
 * either finished before removal began or never starts (record 0093, 6). */
int WkLogRetire(void)
{
    ULONG token = WkPlatDisable();

    if (logSaving || !WkHangRetire()) {
        WkPlatRestore(token);
        return 0;
    }
    logRetired = TRUE;
    WkPlatRestore(token);
    return 1;
}
#endif

/* IFSMgr handles contain addresses. Keep those values on the port. */
static VOID logError(PCSTR text, ULONG value, BOOLEAN handle)
{
    char line[96];
    static const char hex[] = "0123456789ABCDEF";
    ULONG n = 0, i;
    for (i = 0; text[i] && n < sizeof(line) - 16; ++i) line[n++] = text[i];
    for (i = value > 0xFFFF ? 8 : 4; i-- > 0; ) line[n++] = hex[(value >> (i * 4)) & 15];
    line[n++] = 'h'; line[n++] = '\r'; line[n++] = '\n'; line[n] = 0;
    if (handle)
        WkPlatDebugPair(line, "WINWDM: no file worker: a file of the system's left open\r\n");
    else
        WkPlatDebug(line);
}

/* ------------------------------------------------------------------ */
/* The worker                                                          */
/* ------------------------------------------------------------------ */

static VOID NTAPI requestDone(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)a1; (void)a2;
    WvKeSetEvent(&((WK_FILE_REQUEST *)context)->Done, 0, FALSE);
}

static WK_FILE_REQUEST *takeRequest(VOID)
{
    ULONG token = WkPlatDisable();
    WK_FILE_REQUEST *request = queueHead;
    if (request) {
        queueHead = request->Next;
        if (!queueHead) queueTail = NULL;
    }
    WkPlatRestore(token);
    return request;
}

/* INT 21h's 1-based number of the drive a path of systemPath's begins with. */
static ULONG driveOf(const char *path) { return (ULONG)((path[0] | 0x20) - 'a' + 1); }

/* Whether a drive is a local fixed one that is not substituted, by the two
 * IOCTLs, which read no medium (record 0186, section 4.4). A drive that
 * refuses either is not known to be one. Called in the worker only. */
static BOOLEAN localFixedDrive(ULONG drive)
{
    WK_DOS_CALL dos;
    zero(&dos, sizeof(dos));
    dos.Eax = DOS_IOCTL_REMOVABLE;
    dos.Ebx = drive;
    if (!WkPlatDosCall(&dos) && (dos.Eax & 0xFFFF) == 1) {
        zero(&dos, sizeof(dos));
        dos.Eax = DOS_IOCTL_REMOTE;
        dos.Ebx = drive;
        if (!WkPlatDosCall(&dos) && !(dos.Edx & (DOS_REMOTE_BIT | DOS_SUBST_BIT))) return TRUE;
    }
    return FALSE;
}

/* An uncached open (record 0186, section 4.4), in the worker, its calls one
 * after another with no other request between: the drive's class; on a local
 * fixed drive, the sector size by INT 21h function 36h, whose failure refuses
 * the open; elsewhere no sector rule (Sector 0). Then the open. */
static VOID serveUncachedOpen(WK_FILE_REQUEST *request)
{
    ULONG drive = driveOf((const char *)(ULONG_PTR)request->Call.Esi);
    request->Sector = 0;
    if (localFixedDrive(drive)) {
        WK_DOS_CALL space;
        zero(&space, sizeof(space));
        space.Eax = DOS_GET_FREE_SPACE;
        space.Edx = drive;
        /* The function's one error is its AX; it sets no carry. A sector of
         * no bytes would leave the file without the rule. */
        (VOID)WkPlatDosCall(&space);
        if ((space.Eax & 0xFFFF) == DOS_NO_DRIVE || !(space.Ecx & 0xFFFF)) {
            request->Carry = 1;
            request->Call.Eax = DOS_NO_DRIVE;
            return;
        }
        request->Sector = space.Ecx & 0xFFFF;
    }
    request->Carry = WkPlatFileCall(&request->Call);
}

static VOID nativeCall(BOOLEAN begin)
{
    if (begin) nativeSince = WkPlatMilliseconds();
    nativeBusy = begin;
}

VOID WkFileOwnNative(VOID (*routine)(VOID))
{
    nativeCall(TRUE);
    routine();
    nativeCall(FALSE);
}

/* The first native call that waits, taken out of its place in the queue. */
static WK_FILE_REQUEST *takeNative(VOID)
{
    ULONG token = WkPlatDisable();
    WK_FILE_REQUEST *request, *before = NULL;
    for (request = queueHead; request && request->Kind != REQUEST_NATIVE; request = request->Next) before = request;
    if (request) {
        if (before) before->Next = request->Next;
        else queueHead = request->Next;
        if (queueTail == request) queueTail = before;
    }
    WkPlatRestore(token);
    return request;
}

/* A caller that can block leaves every such call to the worker: its own
 * thread may hold a lock that the owner of the registry's mutex needs. */
static BOOLEAN callerYields(VOID)
{
    return callersWaiting && callersAble == callersWaiting && callerSemaphore && !nativeClosed && !callersLeave && workerState == WORKER_RUNNING;
}

/* A caller that pumps passes spins in ring 0, where the VMM switches no
 * thread: the worker would not run until the caller gives up. The caller is
 * in its own call of WINWDM, so it makes the calls that wait itself, as its
 * pass made them directly before (record 0021, section 3.5). */
static VOID serveNative(VOID)
{
    WK_FILE_REQUEST *request;
    while (!callerYields() && (request = takeNative()) != NULL) {
        request->NativeResult = request->NativeRoutine(request->NativeContext);
        WvKeInsertQueueDpc(&request->Dpc, NULL, NULL);
    }
}

VOID WkFileKernel32Shutdown(VOID)
{
    /* The flag first: nothing is queued behind the drain. A call the worker
     * has begun is still answered by it. */
    if (!nativeClosed) closedAt = WkPlatMilliseconds();
    nativeClosed = TRUE;
    if (WkIrql == PASSIVE_LEVEL && !WK_FPU_OPEN() && !WkSchedInPass()) serveNative();
}

/* The worker's own: every request queued, in order, one at a time, so that
 * the two calls of a write at the end have none between them. */
static VOID serve(VOID)
{
    WK_FILE_REQUEST *request;
    if (workerState != WORKER_RUNNING) {
        workerState = WORKER_RUNNING;
        WkSchedCallerServe = serveNative;
        WkPnpFileWorkerChanged();
    }
    requestSince = WkPlatMilliseconds();
    workerBusy = TRUE;
    while ((request = takeRequest()) != NULL) {
        requestSince = WkPlatMilliseconds();
        if (request->Kind == REQUEST_END_WRITE) {
            WK_FILE_CALL size;
            zero(&size, sizeof(size));
            size.Eax = R0_GETFILESIZE;
            size.Ebx = request->Call.Ebx;
            request->Carry = WkPlatFileCall(&size);
            if (request->Carry) request->Call.Eax = size.Eax;
            else if (request->Sector && size.Eax % request->Sector) {
                /* An uncached write at an end that is not a whole number of
                 * sectors: refused, nothing written (record 0186, 4.4). */
                request->Unaligned = TRUE;
            } else {
                request->Call.Edx = size.Eax;
                request->Carry = WkPlatFileCall(&request->Call);
            }
        } else if (request->Kind == REQUEST_NATIVE) {
            nativeCall(TRUE);
            request->NativeResult = request->NativeRoutine(request->NativeContext);
            nativeCall(FALSE);
        } else if (request->Kind == REQUEST_UNCACHED_OPEN) {
            serveUncachedOpen(request);
        } else if (request->Kind == REQUEST_DRIVE_CLASS) {
            request->Carry = !localFixedDrive(driveOf((const char *)(ULONG_PTR)request->Call.Esi));
        } else
            request->Carry = WkPlatFileCall(&request->Call);
        if (request->Kind == REQUEST_CLOSE) {
            if (request->Carry) logError("WINWDM: the close of a file of the system's failed, error ", request->Call.Eax & 0xFFFF, FALSE);
            if (!request->Carry && request->Delete) {
                /* By its path, after the close: IFSMgr deletes by path only
                 * (record 0186, section 4.3, the maintainers' answer). */
                WK_FILE_CALL remove;
                zero(&remove, sizeof(remove));
                remove.Eax = R0_DELETEFILE;
                remove.Ecx = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
                remove.Esi = (ULONG_PTR)request->DeletePath;
                WkPlatDebug("WINWDM: a file of the system's deleted by its name at its last close; a file given that name after the close would be deleted in its place\r\n");
                if (WkPlatFileCall(&remove)) logError("WINWDM: delete at last close failed, error ", remove.Eax & 0xFFFF, FALSE);
            }
            WkPoolFree(request);
        } else
            WvKeInsertQueueDpc(&request->Dpc, NULL, NULL);
    }
    workerBusy = FALSE;
}

/* Init_Complete: only whether the platform can make the worker is asked;
 * the thread is made at Kernel32_Initialized (record 0021, section 3.1). */
VOID WkFileStart(VOID)
{
    if (workerState != WORKER_NONE) return;
    if (!WkPlatFileWorkerOffered()) {
        WkPlatDebug("WINWDM: no file worker; hosted drivers' files of the system's are refused\r\n");
        return;
    }
    workerState = WORKER_STARTING;
    WkPlatDebug("WINWDM: the file worker asked for, to be made at Kernel32_Initialized\r\n");
}

/* Kernel32_Initialized: the worker made; a refusal answers what waits. */
VOID WkFileKernel32(VOID)
{
    if (workerState != WORKER_STARTING) return;
    workerState = WORKER_MADE;         /* before the create, whose thread may run at once */
    if (!WkPlatFileWorkerStart(serve)) {
        WkFileWorkerFailed();
        return;
    }
    if (!callerSemaphore) callerSemaphore = WkPlatSemaphoreCreate();   /* 0: callers do not block */
}

static BOOLEAN workerOwes(VOID) { return workerState == WORKER_RUNNING && (nativeBusy || workerBusy || queueHead); }

/* The 10 ms tick lets every blocked caller look again. One token for each
 * caller that blocks or is about to: one that takes another's token leaves
 * its own count for the next tick. */
VOID WkFileTick(VOID)
{
    ULONG token = WkPlatDisable(), count = callersBlocked;
    callersBlocked = 0;
    WkPlatRestore(token);
    while (count--) WkPlatSemaphoreSignal(callerSemaphore);
}

BOOLEAN WkFileBlockCaller(volatile LONG *done)
{
    ULONG token = WkPlatDisable();
    BOOLEAN block = (BOOLEAN)(callerSemaphore && !callersLeave && !*done && WkIrql == PASSIVE_LEVEL && !WK_FPU_OPEN() &&
        (WkSchedInPass() || workerOwes()));
    if (block) ++callersBlocked;
    WkPlatRestore(token);
    if (block) WkPlatSemaphoreWait(callerSemaphore);
    return block;
}

BOOLEAN WkFileCallerBegins(VOID)
{
    BOOLEAN able = (BOOLEAN)(WkIrql == PASSIVE_LEVEL && !WK_FPU_OPEN());
    ULONG token = WkPlatDisable();
    ++callersWaiting;
    if (able) ++callersAble;
    WkPlatRestore(token);
    return able;
}

VOID WkFileCallerEnds(BOOLEAN able)
{
    ULONG token = WkPlatDisable();
    --callersWaiting;
    if (able) --callersAble;
    WkPlatRestore(token);
}

BOOLEAN WkFileCallerWaiting(VOID) { return callersWaiting != 0; }
BOOLEAN WkFileCallerYields(VOID) { return callerYields(); }
BOOLEAN WkFileCallerBlocks(VOID) { return !callersLeave && callersWaiting && callerSemaphore && workerOwes(); }

WK_FILE_LEAVE WkFileLeaveCaller(VOID)
{
    ULONG now = WkPlatMilliseconds();
    if (callersLeave || (nativeClosed && now - closedAt >= WK_SHUTDOWN_WAIT_MS)) return WK_FILE_LEAVE_CLOSED;
    return (nativeBusy && now - nativeSince >= NATIVE_LOCKED_MS) || (workerBusy && now - requestSince >= FILE_LOCKED_MS) ?
        WK_FILE_LEAVE_LOCKED : WK_FILE_STAY;
}

/* The last wake: nothing blocks after it. */
VOID WkFileExit(VOID)
{
    callersLeave = TRUE;
    WkFileTick();
}

/* What waits for the worker is answered as refused; a close is not made. */
VOID WkFileWorkerFailed(VOID)
{
    WK_FILE_REQUEST *request;
    workerState = WORKER_NONE;
    WkPnpFileWorkerChanged();
    WkPlatDebug("WINWDM: the file worker was not made; hosted drivers' files of the system's are refused\r\n");
    while ((request = takeRequest()) != NULL) {
        if (request->Kind == REQUEST_CLOSE) {
            logError("WINWDM: no file worker: a file of the system's left open, handle ", request->Call.Ebx, TRUE);
            WkPoolFree(request);
            continue;
        }
        request->Refused = TRUE;
        request->Carry = 1;
        WvKeInsertQueueDpc(&request->Dpc, NULL, NULL);
    }
}

static VOID queueRequest(WK_FILE_REQUEST *request)
{
    ULONG token = WkPlatDisable();
    request->Next = NULL;
    if (queueTail) queueTail->Next = request;
    else queueHead = request;
    queueTail = request;
    WkPlatRestore(token);
    WkPlatFileWorkerWake();
}

static BOOLEAN waitRequest(WK_FILE_REQUEST *request)
{
    if (workerState == WORKER_NONE) return FALSE;
    WvKeInitializeEvent(&request->Done, NotificationEvent, FALSE);
    WvKeInitializeDpc(&request->Dpc, requestDone, request);
    queueRequest(request);
    while (!request->Done.Header.SignalState)
        WvKeWaitForSingleObject(&request->Done, Executive, KernelMode, FALSE, NULL);
    return !request->Refused;
}

BOOLEAN WkFileNativeBusy(VOID) { return nativeBusy; }
BOOLEAN WkFileNativeHeld(VOID) { return nativeBusy && WkPlatMilliseconds() - nativeSince >= NATIVE_HELD_MS; }

BOOLEAN WkFileCallNative(LONG (*routine)(PVOID), PVOID context, PLONG result)
{
    WK_FILE_REQUEST request;
    /* Another VMM thread could not wait for the worker: its wait pumps
     * passes, and none can run while this pass is open. */
    if (workerState != WORKER_RUNNING || nativeClosed || WkIrql != PASSIVE_LEVEL || !WkSchedCallerHosted()) return FALSE;
    zero(&request, sizeof(request));
    request.Kind = REQUEST_NATIVE;
    request.NativeRoutine = routine;
    request.NativeContext = context;
    if (!waitRequest(&request)) return FALSE;
    *result = request.NativeResult;
    return TRUE;
}

BOOLEAN WkFileCallFromEvent(LONG (*routine)(PVOID), PVOID context, PLONG result)
{
    return (WkSchedInEventPass() || callerYields()) && !WkPnpShutdownBegun() && WkFileCallNative(routine, context, result);
}

/* One IFSMgr request for a WINWDM thread, waited for. *sector, when given,
 * goes in as an end write's sector rule and comes back as an uncached
 * open's sector size; *unaligned says an end write was refused by it. */
static BOOLEAN callSector(UCHAR kind, WK_FILE_CALL *registers, ULONG *carry, ULONG *sector, BOOLEAN *unaligned)
{
    WK_FILE_REQUEST request;
    zero(&request, sizeof(request));
    request.Kind = kind;
    request.Call = *registers;
    if (sector) request.Sector = *sector;
    if (!waitRequest(&request)) return FALSE;
    *registers = request.Call;
    *carry = request.Carry;
    if (sector) *sector = request.Sector;
    if (unaligned) *unaligned = request.Unaligned;
    return TRUE;
}

static BOOLEAN callAs(UCHAR kind, WK_FILE_CALL *registers, ULONG *carry)
{
    return callSector(kind, registers, carry, NULL, NULL);
}

static BOOLEAN call(WK_FILE_CALL *registers, ULONG *carry) { return callAs(REQUEST_CALL, registers, carry); }

/* ------------------------------------------------------------------ */
/* Stage 2's image reads (section 3.9)                                 */
/* ------------------------------------------------------------------ */

/* Through the worker only once it has run: before Kernel32_Initialized the
 * images of the system's start are read directly, as where there is none
 * (record 0021, section 3.3). */
static BOOLEAN imageCall(WK_FILE_CALL *registers, ULONG *carry)
{
    return workerState == WORKER_RUNNING && WkSchedInThread() && call(registers, carry);
}

/* On VMM 3.x the images read at Init_Complete, never IFSMgr (record 0009,
 * section 3.5). */
static BOOLEAN win3x(VOID) { return WkPlatKind() == WK_PLATFORM_3X; }

ULONG WkImageFileOpenStatus(PCSTR path, PULONG error)
{
    WK_FILE_CALL r;
    ULONG carry;
    if (win3x()) {
        ULONG handle = WkTree31ImageOpen(path);
        if (error) *error = handle ? WK_ERROR_SUCCESS : WK_ERROR_GEN_FAILURE;
        return handle;
    }
    zero(&r, sizeof(r));
    r.Eax = R0_OPENCREATFILE;
    r.Ebx = ACCESS_READONLY | SHARE_DENYWRITE;
    r.Edx = ACTION_OPENEXISTING;
    r.Esi = (ULONG_PTR)path;
    if (!imageCall(&r, &carry)) {
        if (!error) return WkFileOpen(path);
        carry = WkPlatFileCall(&r);
    }
    /* IFSMgr returns errors in AX and handles in the whole of EAX
     * (record 0008, section 3.3). */
    if (error) *error = carry ? r.Eax & 0xFFFF : WK_ERROR_SUCCESS;
    return carry ? 0 : r.Eax;
}

ULONG WkImageFileOpen(PCSTR path)
{
    return WkImageFileOpenStatus(path, NULL);
}

ULONG WkImageFileSize(ULONG handle)
{
    WK_FILE_CALL r;
    ULONG carry;
    if (win3x()) return WkTree31ImageSize(handle);
    zero(&r, sizeof(r));
    r.Eax = R0_GETFILESIZE;
    r.Ebx = handle;
    if (imageCall(&r, &carry)) return carry ? 0 : r.Eax;
    return WkFileSize(handle);
}

ULONG WkImageFileRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes)
{
    WK_FILE_CALL r;
    ULONG carry;
    if (win3x()) return WkTree31ImageRead(handle, position, buffer, bytes);
    zero(&r, sizeof(r));
    r.Eax = R0_READFILE;
    r.Ebx = handle;
    r.Ecx = bytes;
    r.Edx = position;
    r.Esi = (ULONG_PTR)buffer;
    if (imageCall(&r, &carry)) return carry ? 0 : r.Eax > bytes ? bytes : r.Eax;   /* EAX (record 0008, section 3.4) */
    return WkFileRead(handle, position, buffer, bytes);
}

VOID WkImageFileClose(ULONG handle)
{
    WK_FILE_CALL r;
    ULONG carry;
    if (win3x()) { WkTree31ImageClose(handle); return; }
    zero(&r, sizeof(r));
    r.Eax = R0_CLOSEFILE;
    r.Ebx = handle;
    if (!imageCall(&r, &carry)) WkFileClose(handle);
}

/* ------------------------------------------------------------------ */
/* Statuses, names, parameters                                         */
/* ------------------------------------------------------------------ */

/* INT 21h's errors, which IFSMgr gives in AX (record 0008, section 3.3). */
static NTSTATUS fromError(ULONG error)
{
    switch (error & 0xFFFF) {
    case 2: return STATUS_OBJECT_NAME_NOT_FOUND;
    case 3: return STATUS_OBJECT_PATH_NOT_FOUND;
    case 4: return STATUS_TOO_MANY_OPENED_FILES;
    case 5: return STATUS_ACCESS_DENIED;
    case 0x13: return STATUS_MEDIA_WRITE_PROTECTED;
    case 0x15: return STATUS_DEVICE_NOT_READY;
    case 0x20: return STATUS_SHARING_VIOLATION;
    case 0x21: return STATUS_FILE_LOCK_CONFLICT;
    case 0x27: case 0x70: return STATUS_DISK_FULL;
    case 0x50: return STATUS_OBJECT_NAME_COLLISION;
    default:
        logError("WINWDM: a file call failed with error ", error, FALSE);
        return STATUS_UNSUCCESSFUL;
    }
}

static WCHAR upper(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

/* Whether name begins with prefix (ASCII, upper case), without case. */
static BOOLEAN begins(PCUNICODE_STRING name, const char *prefix)
{
    USHORT i, chars = name->Length / sizeof(WCHAR);
    for (i = 0; prefix[i]; ++i)
        if (i >= chars || upper(name->Buffer[i]) != (WCHAR)prefix[i]) return FALSE;
    return TRUE;
}

/* NT's name of a file of the system's turned into the system's path
 * (section 3.3): \??\X:\..., \DosDevices\X:\... and \SystemRoot\..., word
 * for word, ASCII only, at most 259 bytes. */
static NTSTATUS systemPath(PCUNICODE_STRING name, char *path, ULONG bytes)
{
    USHORT chars = name->Length / sizeof(WCHAR), at, i;
    ULONG n = 0;
    if (begins(name, "\\??\\") || begins(name, "\\DOSDEVICES\\")) {
        at = begins(name, "\\??\\") ? 4 : 12;
        if (chars < at + 3 || upper(name->Buffer[at]) < 'A' || upper(name->Buffer[at]) > 'Z' ||
            name->Buffer[at + 1] != ':' || name->Buffer[at + 2] != '\\')
            return STATUS_OBJECT_PATH_NOT_FOUND;
    } else if (begins(name, "\\SYSTEMROOT\\")) {
        PCSTR folder = WkPlatWindowsDirectory();
        for (i = 0; folder[i]; ++i) {
            if (n + 1 >= bytes) return STATUS_OBJECT_NAME_INVALID;
            path[n++] = folder[i];
        }
        at = 12;                       /* the folder ends in a backslash */
    } else
        return STATUS_OBJECT_PATH_NOT_FOUND;
    for (i = at; i < chars; ++i) {
        WCHAR c = name->Buffer[i];
        if (c == 0 || c > 0x7F || n + 1 >= bytes) return STATUS_OBJECT_NAME_INVALID;
        path[n++] = (char)c;
    }
    path[n] = 0;
    return STATUS_SUCCESS;
}

/* The access granted: generic rights turned into the file rights. */
static ACCESS_MASK granted(ACCESS_MASK access)
{
    ACCESS_MASK g = access & ~(GENERIC_READ | GENERIC_WRITE | GENERIC_EXECUTE | GENERIC_ALL);
    if (access & GENERIC_READ) g |= FILE_GENERIC_READ;
    if (access & GENERIC_WRITE) g |= FILE_GENERIC_WRITE;
    if (access & GENERIC_EXECUTE) g |= FILE_GENERIC_EXECUTE;
    if (access & GENERIC_ALL) g |= FILE_ALL_ACCESS;
    return g;
}

/* Written only at the end: FILE_APPEND_DATA without FILE_WRITE_DATA. */
static BOOLEAN appendOnly(ACCESS_MASK g) { return (g & FILE_APPEND_DATA) && !(g & FILE_WRITE_DATA); }

/* BX, CX and DL of the open (section 3.3); DH is 0. */
static VOID openRegisters(ACCESS_MASK g, ULONG attributes, ULONG share, ULONG disposition, ULONG options,
    WK_FILE_CALL *registers)
{
    BOOLEAN reads = (g & (FILE_READ_DATA | FILE_EXECUTE)) != 0;
    BOOLEAN writes = (g & (FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
    ULONG mode = writes ? (reads ? ACCESS_READWRITE : ACCESS_WRITEONLY) : ACCESS_READONLY, action;
    if ((share & FILE_SHARE_READ) && (share & FILE_SHARE_WRITE)) mode |= SHARE_DENYNONE;
    else if (share & FILE_SHARE_READ) mode |= SHARE_DENYWRITE;
    else if (share & FILE_SHARE_WRITE) mode |= SHARE_DENYREAD;
    else mode |= SHARE_DENYREADWRITE;
    mode |= OPEN_FLAGS_NOCRITERR;
    if (options & FILE_WRITE_THROUGH) mode |= OPEN_FLAGS_COMMIT;
    switch (disposition) {
    case FILE_OPEN: action = ACTION_OPENEXISTING; break;
    case FILE_CREATE: action = ACTION_CREATENEW; break;
    case FILE_OPEN_IF: action = ACTION_OPENALWAYS; break;
    case FILE_OVERWRITE: action = ACTION_REPLACEEXISTING; break;
    default: action = ACTION_CREATEALWAYS; break;   /* FILE_OVERWRITE_IF, FILE_SUPERSEDE (record 0186, 4.2) */
    }
    registers->Eax = R0_OPENCREATFILE;
    registers->Ebx = mode;
    registers->Ecx = attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                                   FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    registers->Edx = action;
    if (options & FILE_NO_INTERMEDIATE_BUFFERING) registers->Edx |= R0_NO_CACHE;
}

/* The Information of a successful open, from the disposition and the action
 * IFSMgr says it took (CX). */
static ULONG openInformation(ULONG disposition, ULONG taken)
{
    switch (disposition) {
    case FILE_OPEN: return FILE_OPENED;
    case FILE_CREATE: return FILE_CREATED;
    case FILE_OPEN_IF: return (taken & 0xFFFF) == ACTION_CREATED ? FILE_CREATED : FILE_OPENED;
    case FILE_OVERWRITE: return FILE_OVERWRITTEN;
    case FILE_SUPERSEDE: return (taken & 0xFFFF) == ACTION_CREATED ? FILE_CREATED : FILE_SUPERSEDED;
    default: return (taken & 0xFFFF) == ACTION_CREATED ? FILE_CREATED : FILE_OVERWRITTEN;
    }
}

/* A call a WINWDM thread can wait in, at PASSIVE_LEVEL (section 3.7). */
static BOOLEAN mayWait(VOID)
{
    if (WkIrql == PASSIVE_LEVEL && WkSchedInThread()) return TRUE;
    WkPlatDebug("WINWDM: a file call refused above PASSIVE_LEVEL or outside a WINWDM thread\r\n");
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* File objects                                                        */
/* ------------------------------------------------------------------ */

/* A hosted device's IRP_MJ_CLEANUP and IRP_MJ_CLOSE, the IRPs reserved at
 * the open, sent and waited for; Opened cleared. A CLEANUP already sent
 * (WkFileCleanupDevice) is not sent again. */
static VOID teardown(WK_FILE *file)
{
    static const UCHAR majors[2] = { IRP_MJ_CLEANUP, IRP_MJ_CLOSE };
    ULONG i;
    for (i = 0; i < 2; ++i) {
        PIRP irp = file->Teardown[i];
        PIO_STACK_LOCATION next;
        if (!irp) continue;
        next = IoGetNextIrpStackLocation(irp);
        file->Teardown[i] = NULL;
        next->MajorFunction = majors[i];
        next->FileObject = &file->File;
        irp->Tail.Overlay.OriginalFileObject = &file->File;
        irp->RequestorMode = file->Mode;
        irp->IoStatus.Status = STATUS_SUCCESS;
        WkIoSendAndWait(file->File.DeviceObject, irp);
        WvIoFreeIrp(irp);
    }
    file->Opened = FALSE;
}

/* The teardown of a file whose last reference went where no wait is
 * possible, in the system work queue's thread; the object is kept until
 * it is done. */
static VOID NTAPI teardownLater(PVOID context)
{
    WK_FILE *file = context;
    teardown(file);
    WkObjectDereference(file);
}

static VOID removeFile(PVOID body)
{
    WK_FILE *file = body;
    if (file->System) {
        WK_FILE_REQUEST *close = file->Close;
        file->Close = NULL;
        if (close && file->Opened) {
            /* The removal may run where no wait is possible: the close is
             * queued, not waited for, and the request is the worker's. */
            if (workerState == WORKER_NONE) {
                logError("WINWDM: no file worker: a file of the system's left open, handle ", file->Handle, TRUE);
                WkPoolFree(close);
            } else {
                zero(close, sizeof(*close));
                close->Kind = REQUEST_CLOSE;
                close->Call.Eax = R0_CLOSEFILE;
                close->Call.Ebx = file->Handle;
                close->Delete = file->File.DeletePending || file->DeleteOnClose;
                copy(close->DeletePath, file->Path, sizeof(file->Path));
                queueRequest(close);
            }
        } else if (close)
            WkPoolFree(close);
    } else {
        PDEVICE_OBJECT device = file->File.DeviceObject;
        ULONG i;
        if (file->Opened) {
            if (WkIrql > APC_LEVEL || (WkSchedInPass() && !WkSchedInThread())) {
                /* Kept: the object, its name, related file and device stay
                 * until the driver has had both requests (section 3.6). */
                WkObjectReference(file);
                file->Later.WorkerRoutine = teardownLater;
                file->Later.Parameter = file;
                file->Later.List.Flink = NULL;
                WvExQueueWorkItem(&file->Later, DelayedWorkQueue);
                return;
            }
            teardown(file);
        }
        for (i = 0; i < 2; ++i)
            if (file->Teardown[i]) WvIoFreeIrp(file->Teardown[i]);
        if (device) WkObjectDereference(device);
        if (file->File.RelatedFileObject) WkObjectDereference(file->File.RelatedFileObject);
        if (file->Closed) file->Closed(file->ClosedContext);
    }
    WkPoolFree(file->Name);
}

static WK_FILE *newFile(BOOLEAN system, ACCESS_MASK g, ULONG options)
{
    WK_FILE *file = WkObjectCreate(sizeof(WK_FILE), WK_OBJECT_FILE, removeFile);
    if (!file) return NULL;
    file->File.Type = IO_TYPE_FILE;
    file->File.Size = sizeof(FILE_OBJECT);
    file->System = system;
    file->Granted = g;
    if (options & (FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT)) file->File.Flags |= FO_SYNCHRONOUS_IO;
    /* As NT's I/O manager sets it at the open (record 0186, section 4.4). */
    if (options & FILE_NO_INTERMEDIATE_BUFFERING) file->File.Flags |= FO_NO_INTERMEDIATE_BUFFERING;
    /* Lock: one transfer at a time on a synchronous handle; Event: what a
     * wait on the handle waits for (section 3.4). */
    WvKeInitializeEvent(&file->File.Lock, SynchronizationEvent, TRUE);
    WvKeInitializeEvent(&file->File.Event, NotificationEvent, FALSE);
    return file;
}

static BOOLEAN synchronous(WK_FILE *file) { return (file->File.Flags & FO_SYNCHRONOUS_IO) != 0; }

/* The file object a handle names, referenced, or NULL. */
static WK_FILE *fileOf(HANDLE handle)
{
    ULONG_PTR value;
    if (!WkHandleLookup(handle, WK_HANDLE_OBJECT, &value) || !WkObjectIs((PVOID)value, WK_OBJECT_FILE))
        return NULL;
    WkObjectReference((PVOID)value);
    return (WK_FILE *)value;
}

/* ZwWaitForSingleObject holds the file reference while waiting on its Event. */
static PVOID waitObject(PVOID object)
{
    WK_FILE *file = object;
    if (!WkObjectIs(object, WK_OBJECT_FILE)) return NULL;
    return &file->File.Event;
}

/* ------------------------------------------------------------------ */
/* Files of the system's                                               */
/* ------------------------------------------------------------------ */

static NTSTATUS openSystemFile(PCUNICODE_STRING name, ACCESS_MASK g, ULONG attributes, ULONG share,
    ULONG disposition, ULONG options, PLARGE_INTEGER allocation, ULONG_PTR *information, WK_FILE **result)
{
    WK_FILE *file;
    WK_FILE_CALL registers;
    ULONG carry = 0;
    NTSTATUS status;
    /* No directory is known or made, and nothing is opened by its id
     * (record 0186, sections 4.5 and 8). */
    if (options & (FILE_DIRECTORY_FILE | FILE_OPEN_BY_FILE_ID)) return STATUS_NOT_SUPPORTED;
    /* A supersede truncates through the handle IFSMgr opens, which asks only
     * the caller's access (record 0186, section 4.2). */
    if ((disposition == FILE_OVERWRITE || disposition == FILE_OVERWRITE_IF || disposition == FILE_SUPERSEDE) &&
        !(g & FILE_WRITE_DATA))
        return STATUS_ACCESS_DENIED;
    if (allocation && allocation->QuadPart && disposition != FILE_OPEN) return STATUS_NOT_SUPPORTED;
    if (workerState == WORKER_NONE) {
        WkPlatDebug("WINWDM: no file worker: a file of the system's refused\r\n");
        return STATUS_NOT_SUPPORTED;
    }
    file = newFile(TRUE, g, options);
    if (!file) return STATUS_INSUFFICIENT_RESOURCES;
    status = systemPath(name, file->Path, sizeof(file->Path));
    if (!NT_SUCCESS(status)) goto fail;
    file->Close = WkPoolAllocate(sizeof(WK_FILE_REQUEST));
    if (!file->Close) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
    zero(&registers, sizeof(registers));
    openRegisters(g, attributes, share, disposition, options, &registers);
    registers.Esi = (ULONG_PTR)file->Path;
    if (options & FILE_NO_INTERMEDIATE_BUFFERING) {
        ULONG sector = 0;
        if (!callSector(REQUEST_UNCACHED_OPEN, &registers, &carry, &sector, NULL)) { status = STATUS_NOT_SUPPORTED; goto fail; }
        file->SectorSize = sector;
    } else if (!call(&registers, &carry)) { status = STATUS_NOT_SUPPORTED; goto fail; }
    if (carry) { status = fromError(registers.Eax); goto fail; }
    file->Handle = registers.Eax;          /* the whole of EAX: an address of IFSMgr's (record 0021, section 8) */
    file->Opened = TRUE;
    /* Deleted by its path at the last close, as a disposition's delete is
     * (record 0186, section 4.3); a later disposition of FALSE keeps it. */
    if (options & FILE_DELETE_ON_CLOSE) file->DeleteOnClose = TRUE;
    *information = openInformation(disposition, registers.Ecx);
    *result = file;
    return STATUS_SUCCESS;
fail:
    WkObjectDereference(file);
    return status;
}

/* A transfer on a file of the system's; *at is its position, given or
 * chosen, and written back for a write at the end. */
static NTSTATUS transferSystemFile(WK_FILE *file, BOOLEAN write, BOOLEAN atEnd, PVOID buffer, ULONG length,
    ULONG *at, ULONG_PTR *moved)
{
    WK_FILE_CALL registers;
    ULONG carry, sector = file->SectorSize;
    BOOLEAN locked = FALSE, unaligned = FALSE;
    if (write && !length) {
        /* A write of no bytes changes no file, as on NT; IFSMgr would take a
         * count of 0 as INT 21h function 40h does, setting the size to the
         * position (record 0186, section 4.6). At the end, the position is
         * the size, held to the sector rule as an explicit or a current
         * offset is (uncachedRule). */
        if (atEnd) {
            zero(&registers, sizeof(registers));
            registers.Eax = R0_GETFILESIZE;
            registers.Ebx = file->Handle;
            if (!callAs(REQUEST_CALL, &registers, &carry)) return STATUS_NOT_SUPPORTED;
            if (carry) return fromError(registers.Eax);
            if (sector && registers.Eax % sector) return STATUS_INVALID_PARAMETER;
            *at = registers.Eax;
        }
        *moved = 0;
        return STATUS_SUCCESS;
    }
    if (!write && length) {
        /* Bound the request by the file's size before locking its buffer,
         * and answer a read at or past the end without a read call
         * (design record 0072). */
        zero(&registers, sizeof(registers));
        registers.Eax = R0_GETFILESIZE;
        registers.Ebx = file->Handle;
        if (!callAs(REQUEST_CALL, &registers, &carry)) return STATUS_NOT_SUPPORTED;
        if (!carry) {
            if (*at >= registers.Eax) {
                *moved = 0;
                return STATUS_END_OF_FILE;
            }
            if (length > registers.Eax - *at) length = registers.Eax - *at;
        }
    }
    if (length) {
        /* Locked for the call, so that the worker never meets a page that
         * is not present (section 3.4); dirty for a read. */
        if (!WkPlatLockPages(buffer, length, (BOOLEAN)!write)) return STATUS_INSUFFICIENT_RESOURCES;
        locked = TRUE;
    }
    zero(&registers, sizeof(registers));
    registers.Eax = write ? R0_WRITEFILE : R0_READFILE;
    registers.Ebx = file->Handle;
    registers.Ecx = length;
    registers.Edx = *at;
    registers.Esi = (ULONG_PTR)buffer;
    if (!callSector((UCHAR)(atEnd ? REQUEST_END_WRITE : REQUEST_CALL), &registers, &carry, &sector, &unaligned)) {
        if (locked) WkPlatUnlockPages(buffer, length);
        return STATUS_NOT_SUPPORTED;
    }
    if (locked) WkPlatUnlockPages(buffer, length);
    if (unaligned) return STATUS_INVALID_PARAMETER;
    if (carry) return fromError(registers.Eax);
    if (atEnd) *at = registers.Edx;
    /* The bytes moved are in EAX on success, for a read and a write alike;
     * ECX keeps the requested count (record 0008, section 3.4). */
    *moved = registers.Eax > length ? length : registers.Eax;
    if (!write && length && !*moved) return STATUS_END_OF_FILE;
    return STATUS_SUCCESS;
}

static NTSTATUS querySystemFile(WK_FILE *file, PVOID information, ULONG length, FILE_INFORMATION_CLASS kind,
    ULONG_PTR *written)
{
    WK_FILE_CALL registers;
    ULONG carry;
    switch (kind) {
    case FileStandardInformation: {
        FILE_STANDARD_INFORMATION *standard = information;
        if (length < sizeof(*standard)) return STATUS_INFO_LENGTH_MISMATCH;
        zero(&registers, sizeof(registers));
        registers.Eax = R0_GETFILESIZE;
        registers.Ebx = file->Handle;
        if (!call(&registers, &carry)) return STATUS_NOT_SUPPORTED;
        if (carry) return fromError(registers.Eax);
        zero(standard, sizeof(*standard));
        standard->EndOfFile.LowPart = registers.Eax;
        /* AllocationSize stays 0: the ring-0 services do not give it, and
         * the page returns a member not supported as zero. */
        standard->NumberOfLinks = 1;
        *written = sizeof(*standard);
        return STATUS_SUCCESS;
    }
    case FilePositionInformation: {
        FILE_POSITION_INFORMATION *where = information;
        if (length < sizeof(*where)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!(file->Granted & (FILE_READ_DATA | FILE_WRITE_DATA))) return STATUS_ACCESS_DENIED;
        if (!synchronous(file)) return STATUS_INVALID_PARAMETER;
        where->CurrentByteOffset = file->File.CurrentByteOffset;
        *written = sizeof(*where);
        return STATUS_SUCCESS;
    }
    case FileBasicInformation: {
        FILE_BASIC_INFORMATION *basic = information;
        if (length < sizeof(*basic)) return STATUS_INFO_LENGTH_MISMATCH;
        if (!(file->Granted & FILE_READ_ATTRIBUTES)) return STATUS_ACCESS_DENIED;
        zero(&registers, sizeof(registers));
        registers.Eax = R0_FILEATTRIBUTES | GET_ATTRIBUTES;
        registers.Esi = (ULONG_PTR)file->Path;
        if (!call(&registers, &carry)) return STATUS_NOT_SUPPORTED;
        if (carry) return fromError(registers.Eax);
        zero(basic, sizeof(*basic));       /* the four times 0 (question 63) */
        basic->FileAttributes = registers.Ecx & 0xFFFF;
        if (!basic->FileAttributes) basic->FileAttributes = FILE_ATTRIBUTE_NORMAL;
        *written = sizeof(*basic);
        return STATUS_SUCCESS;
    }
    default:
        return STATUS_INVALID_INFO_CLASS;
    }
}

/* ------------------------------------------------------------------ */
/* Files of hosted devices (section 3.6)                               */
/* ------------------------------------------------------------------ */

/* The longest leading part of name, ended at a backslash or at its end,
 * that resolves to a hosted device; *rest is what follows it. */
static PDEVICE_OBJECT resolveDevice(PCUNICODE_STRING name, UNICODE_STRING *rest)
{
    USHORT chars = name->Length / sizeof(WCHAR), end;
    for (end = chars; end > 1; --end) {
        UNICODE_STRING part;
        PDEVICE_OBJECT device;
        if (end < chars && name->Buffer[end] != '\\') continue;
        part.Buffer = name->Buffer;
        part.Length = part.MaximumLength = (USHORT)(end * sizeof(WCHAR));
        device = WkNameResolve(&part);
        if (device) {
            rest->Buffer = name->Buffer + end;
            rest->Length = rest->MaximumLength = (USHORT)((chars - end) * sizeof(WCHAR));
            return device;
        }
    }
    return NULL;
}

static NTSTATUS NTAPI relativeCreateDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    WvKeSetEvent(context, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* A relative open goes to the related file's own device, not to the top
 * of its stack, as NT's I/O manager parses it (ReactOS ntoskrnl/io/iomgr/
 * file.c, IopParseDevice: a related file object that is not a direct
 * device open gives DeviceObject = the parse object). The wait and
 * completion rules are WkIoSendAndWait's; every caller passed mayWait(). */
static NTSTATUS sendRelativeCreate(PDEVICE_OBJECT device, PIRP irp)
{
    KEVENT done;
    NTSTATUS status;
    WvKeInitializeEvent(&done, NotificationEvent, FALSE);
    IoSetCompletionRoutine(irp, relativeCreateDone, &done, TRUE, TRUE, TRUE);
    status = WvIofCallDriver(device, irp);
    if (status == STATUS_PENDING)
        while (!done.Header.SignalState)
            WvKeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    return done.Header.SignalState ? irp->IoStatus.Status : status;
}

static NTSTATUS openHostedFile(PDEVICE_OBJECT device, WK_FILE *related, PCUNICODE_STRING rest, ACCESS_MASK g,
    ULONG attributes, ULONG share, ULONG disposition, ULONG options, PLARGE_INTEGER allocation,
    KPROCESSOR_MODE mode, ULONG_PTR *information, WK_FILE **result)
{
    /* A related file names the device itself (sendRelativeCreate). */
    PDEVICE_OBJECT top = related ? related->File.DeviceObject : WvIoGetAttachedDevice(device);
    IO_SECURITY_CONTEXT security;
    WK_FILE *file;
    PIRP irp;
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    /* Only a hosted device's file can be a related file here. */
    if (related && (related->System || !top)) return STATUS_INVALID_PARAMETER;
    file = newFile(FALSE, g, options);
    if (!file) return STATUS_INSUFFICIENT_RESOURCES;
    WkObjectReference(top);
    file->File.DeviceObject = top;
    if (related) {
        WkObjectReference(related);
        file->File.RelatedFileObject = &related->File;
    }
    if (rest->Length) {
        file->Name = WkPoolAllocate(rest->Length + sizeof(WCHAR));
        if (!file->Name) { WkObjectDereference(file); return STATUS_INSUFFICIENT_RESOURCES; }
        copy(file->Name, rest->Buffer, rest->Length);
        file->File.FileName.Buffer = file->Name;
        file->File.FileName.Length = rest->Length;
        file->File.FileName.MaximumLength = (USHORT)(rest->Length + sizeof(WCHAR));
    }
    /* The teardown's IRPs are taken now, so that a file the driver opened is
     * always given its cleanup and close. */
    file->Teardown[0] = WvIoAllocateIrp(top->StackSize, FALSE);
    file->Teardown[1] = WvIoAllocateIrp(top->StackSize, FALSE);
    irp = WvIoAllocateIrp(top->StackSize, FALSE);
    if (!irp || !file->Teardown[0] || !file->Teardown[1]) {
        if (irp) WvIoFreeIrp(irp);
        WkObjectDereference(file);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    /* IO_SECURITY_CONTEXT as wdm.h lays it out; no access state: Windows 95
     * has no security model of NT's. */
    zero(&security, sizeof(security));
    security.DesiredAccess = g;
    security.FullCreateOptions = options;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_CREATE;
    next->FileObject = &file->File;
    irp->RequestorMode = mode;
    next->Parameters.Create.SecurityContext = &security;
    next->Parameters.Create.Options = (disposition << 24) | (options & 0x00FFFFFF);
    next->Parameters.Create.FileAttributes = (USHORT)attributes;
    next->Parameters.Create.ShareAccess = (USHORT)share;
    irp->Overlay.AllocationSize.QuadPart = allocation ? allocation->QuadPart : 0;
    irp->Tail.Overlay.OriginalFileObject = &file->File;
    irp->IoStatus.Status = STATUS_SUCCESS;
    status = related ? sendRelativeCreate(top, irp) : WkIoSendAndWait(top, irp);
    *information = irp->IoStatus.Information;
    WvIoFreeIrp(irp);
    if (!NT_SUCCESS(status)) { WkObjectDereference(file); return status; }
    file->Opened = TRUE;
    *result = file;
    return status;
}

/* A read, write or query IRP on a hosted device's file object, waited for;
 * the bytes moved in *moved. */
static NTSTATUS hostedRequest(WK_FILE *file, UCHAR major, PVOID buffer, ULONG length, PLARGE_INTEGER offset,
    FILE_INFORMATION_CLASS kind, ULONG_PTR *moved)
{
    PDEVICE_OBJECT top = file->File.DeviceObject;
    PIRP irp = WvIoAllocateIrp(top->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    WK_POOL_OWNED owned;
    PMDL mdl = NULL;
    BOOLEAN copyBack = FALSE;
    NTSTATUS status;
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->AllocationFlags |= WK_IRP_BUILT;
    irp->RequestorMode = KernelMode;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = major;
    next->FileObject = &file->File;
    irp->Tail.Overlay.OriginalFileObject = &file->File;
    irp->IoStatus.Status = STATUS_SUCCESS;
    if (major == IRP_MJ_QUERY_INFORMATION || major == IRP_MJ_SET_INFORMATION) {
        if (major == IRP_MJ_SET_INFORMATION) {
            next->Parameters.SetFile.Length = length;
            next->Parameters.SetFile.FileInformationClass = kind;
        } else {
            next->Parameters.QueryFile.Length = length;
            next->Parameters.QueryFile.FileInformationClass = kind;
        }
        if (length) {
            irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(length);
            if (!irp->AssociatedIrp.SystemBuffer) { WvIoFreeIrp(irp); return STATUS_INSUFFICIENT_RESOURCES; }
            irp->Flags = IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
            if (major == IRP_MJ_SET_INFORMATION) copy(irp->AssociatedIrp.SystemBuffer, buffer, length);
            else { irp->Flags |= IRP_INPUT_OPERATION; copyBack = TRUE; }
        }
    } else {
        next->Parameters.Read.Length = length;
        next->Parameters.Read.ByteOffset = *offset;
        if (top->Flags & DO_BUFFERED_IO) {
            if (length) {
                irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(length);
                if (!irp->AssociatedIrp.SystemBuffer) { WvIoFreeIrp(irp); return STATUS_INSUFFICIENT_RESOURCES; }
                irp->Flags = IRP_BUFFERED_IO | IRP_DEALLOCATE_BUFFER;
                if (major == IRP_MJ_WRITE) copy(irp->AssociatedIrp.SystemBuffer, buffer, length);
                else { irp->Flags |= IRP_INPUT_OPERATION; copyBack = TRUE; }
            }
        } else if (top->Flags & DO_DIRECT_IO) {
            if (length) {
                mdl = WvIoAllocateMdl(buffer, length, FALSE, FALSE, irp);
                if (!mdl) { WvIoFreeIrp(irp); return STATUS_INSUFFICIENT_RESOURCES; }
                irp->MdlAddress = mdl;
                WvMmBuildMdlForNonPagedPool(mdl);
                WkPoolOwn(&owned, mdl);
            }
        } else
            irp->UserBuffer = buffer;
        /* As NT's I/O manager marks a transfer on an uncached file
         * (record 0186, section 4.8). */
        if (file->File.Flags & FO_NO_INTERMEDIATE_BUFFERING) irp->Flags |= IRP_NOCACHE;
    }
    status = WkIoSendAndWait(top, irp);
    *moved = irp->IoStatus.Information;
    if (*moved > length) *moved = length;
    if (copyBack && !NT_ERROR(status)) copy(buffer, irp->AssociatedIrp.SystemBuffer, (ULONG)*moved);
    /* The request's own MDL, which IoFreeIrp leaves: out of the chain and
     * freed, unless the driver freed it or took it out.  The rest of the
     * chain is the driver's and is not read. */
    if (mdl && WkPoolDisown(&owned) && irp->MdlAddress == mdl) {
        irp->MdlAddress = mdl->Next;
        WvIoFreeMdl(mdl);
    }
    WvIoFreeIrp(irp);
    return status;
}

/* ------------------------------------------------------------------ */
/* The names                                                           */
/* ------------------------------------------------------------------ */

/* The I/O manager's checks of the create options (ReactOS 0.4.16
 * ntoskrnl/io/iomgr/file.c 2628-2675, interface evidence; record 0186,
 * section 4.7), on DesiredAccess as the caller gave it. */
#ifndef FILE_OPEN_FOR_FREE_SPACE_QUERY
#define FILE_OPEN_FOR_FREE_SPACE_QUERY 0x00800000
#endif
#ifndef FILE_OPEN_REPARSE_POINT
#define FILE_OPEN_REPARSE_POINT 0x00200000
#endif
#ifndef FILE_NO_COMPRESSION
#define FILE_NO_COMPRESSION 0x00008000
#endif
static BOOLEAN createOptionsValid(ACCESS_MASK access, ULONG disposition, ULONG options)
{
    const ULONG withDirectory = FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT |
        FILE_WRITE_THROUGH | FILE_COMPLETE_IF_OPLOCKED | FILE_OPEN_FOR_BACKUP_INTENT | FILE_DELETE_ON_CLOSE |
        FILE_OPEN_FOR_FREE_SPACE_QUERY | FILE_OPEN_BY_FILE_ID | FILE_NO_COMPRESSION | FILE_OPEN_REPARSE_POINT;
    if ((options & FILE_DELETE_ON_CLOSE) && !(access & DELETE)) return FALSE;
    if ((options & (FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT)) ==
        (FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT)) return FALSE;
    if ((options & (FILE_DIRECTORY_FILE | FILE_NON_DIRECTORY_FILE)) == (FILE_DIRECTORY_FILE | FILE_NON_DIRECTORY_FILE))
        return FALSE;
    if (options & FILE_DIRECTORY_FILE) {
        if (options & ~withDirectory) return FALSE;
        if (disposition != FILE_CREATE && disposition != FILE_OPEN && disposition != FILE_OPEN_IF) return FALSE;
    }
    if ((options & FILE_NO_INTERMEDIATE_BUFFERING) && (access & FILE_APPEND_DATA)) return FALSE;
    return TRUE;
}

static NTSTATUS create(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition,
    ULONG options, PVOID ea)
{
    WK_FILE *file = NULL;
    ULONG_PTR information = 0;
    ACCESS_MASK g = granted(access);
    HANDLE reserved;
    NTSTATUS status;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    if (!handle || !attributes || !attributes->ObjectName || !iosb) return STATUS_INVALID_PARAMETER;
    if (ea) return STATUS_EAS_NOT_SUPPORTED;
    if (disposition > FILE_MAXIMUM_DISPOSITION) return STATUS_INVALID_PARAMETER;
    /* ZwCreateFile requires SYNCHRONIZE for either synchronous option; the
     * I/O manager's other checks of the options follow, on DesiredAccess as
     * given, before generic rights are mapped, for both halves (record 0186,
     * section 4.7). */
    if (((options & (FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT)) && !(g & SYNCHRONIZE)) ||
        !createOptionsValid(access, disposition, options)) {
        iosb->Status = STATUS_INVALID_PARAMETER;
        iosb->Information = 0;
        return STATUS_INVALID_PARAMETER;
    }
    /* The handle's slot is taken before anything is opened, so that a file
     * opened, created or truncated is never closed again for want of one
     * (record 0186, section 4.1). */
    reserved = WkHandleReserve();
    if (!reserved) {
        iosb->Status = STATUS_INSUFFICIENT_RESOURCES;
        iosb->Information = 0;
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (WkSchedWaitObject != waitObject) WkSchedWaitObject = waitObject;
    if (attributes->RootDirectory) {
        WK_FILE *related = fileOf(attributes->RootDirectory);
        if (!related) status = STATUS_INVALID_HANDLE;
        else if (related->System) status = STATUS_INVALID_PARAMETER;
        else status = openHostedFile(related->File.DeviceObject, related, attributes->ObjectName, g, fileAttributes,
                                     share, disposition, options, allocation, KernelMode, &information, &file);
        if (related) WkObjectDereference(related);
    } else {
        UNICODE_STRING rest;
        PDEVICE_OBJECT device = resolveDevice(attributes->ObjectName, &rest);
        if (device)
            status = openHostedFile(device, NULL, &rest, g, fileAttributes, share, disposition, options, allocation,
                                    KernelMode, &information, &file);
        else
            status = openSystemFile(attributes->ObjectName, g, fileAttributes, share, disposition, options,
                                    allocation, &information, &file);
    }
    if (NT_SUCCESS(status)) {
        WkHandlePublish(reserved, WK_HANDLE_OBJECT, (ULONG_PTR)file, file->Granted);
        *handle = reserved;
    } else
        WkHandleCancel(reserved);
    iosb->Status = status;
    iosb->Information = information;
    return status;
}

static NTSTATUS NTAPI zwCreateFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition,
    ULONG options, PVOID ea, ULONG eaLength)
{
    (void)eaLength;
    return create(handle, access, attributes, iosb, allocation, fileAttributes, share, disposition, options, ea);
}

/* XP DDK ZwOpenFile: preserve the caller's access, sharing and options
 * and force FILE_OPEN. The VMM worker's existing object domains apply. */
static NTSTATUS NTAPI zwOpenFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, ULONG share, ULONG options)
{
    const ULONG supported = FILE_NON_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH |
        FILE_DIRECTORY_FILE | FILE_DELETE_ON_CLOSE | FILE_NO_INTERMEDIATE_BUFFERING;   /* record 0186, 4.8 */
    if (WkIrql != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if ((options & ~supported) || (share & ~(FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)) ||
        (attributes && (attributes->SecurityDescriptor || attributes->SecurityQualityOfService ||
                        (attributes->Attributes & ~(OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE)))))
        return STATUS_NOT_SUPPORTED;
    return create(handle, access, attributes, iosb, NULL, 0, share, FILE_OPEN, options, NULL);
}

PVOID WkVxdXpOpenFile(VOID)
{
    return (PVOID)zwOpenFile;
}

/* ZwCreateFile with three more parameters; Options changes nothing, the
 * parameters being checked always (section 3.7). */
static NTSTATUS NTAPI ioCreateFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition,
    ULONG options, PVOID ea, ULONG eaLength, CREATE_FILE_TYPE type, PVOID extra, ULONG ioOptions)
{
    (void)eaLength; (void)ioOptions;
    if (type != CreateFileTypeNone || extra) return STATUS_NOT_SUPPORTED;
    return create(handle, access, attributes, iosb, allocation, fileAttributes, share, disposition, options, ea);
}

/* The event a handle names, referenced, resolved before the call can wait,
 * so that a close of the handle meanwhile, or its slot given to another
 * object, changes nothing: an object of stage 2's whose header is an
 * event's (vxd_sched.c's types 0 and 1). NULL when there is none. */
static PRKEVENT eventOf(HANDLE handle)
{
    ULONG_PTR value;
    PRKEVENT event;
    if (!WkHandleLookup(handle, WK_HANDLE_OBJECT, &value) || !WkObjectIs((PVOID)value, WK_OBJECT_OTHER)) return NULL;
    event = (PRKEVENT)value;
    if (event->Header.Type > 1 || event->Header.Size != sizeof(KEVENT) / sizeof(LONG)) return NULL;
    WkObjectReference(event);
    return event;
}

static NTSTATUS finish(PRKEVENT event, PIO_STATUS_BLOCK iosb, NTSTATUS status, ULONG_PTR moved)
{
    iosb->Status = status;
    iosb->Information = moved;
    if (event) {
        WvKeSetEvent(event, 0, FALSE);
        WkObjectDereference(event);
    }
    return status;
}

/* The sector size a transfer on an uncached file is held to: a file of the
 * system's on a local fixed drive, the drive's (record 0186, section 4.4); a
 * hosted device's file, its device object's (section 4.8); else 0, no rule. */
static ULONG sectorOf(WK_FILE *file)
{
    if (!(file->File.Flags & FO_NO_INTERMEDIATE_BUFFERING)) return 0;
    return file->System ? file->SectorSize : file->File.DeviceObject->SectorSize;
}

/* NT's rules for an uncached transfer (ReactOS iofunc.c 2773-2805, interface
 * evidence): the length, an explicit offset and, here, the current offset a
 * transfer resolves to a whole number of sectors; a hosted device's buffer
 * aligned as the device asks. Called with the file lock held. */
static NTSTATUS uncachedRule(WK_FILE *file, PVOID buffer, ULONG length, PLARGE_INTEGER offset, BOOLEAN current,
    BOOLEAN atEnd)
{
    ULONG sector = sectorOf(file);
    if (!(file->File.Flags & FO_NO_INTERMEDIATE_BUFFERING)) return STATUS_SUCCESS;
    if (!file->System && ((ULONG_PTR)buffer & file->File.DeviceObject->AlignmentRequirement)) return STATUS_INVALID_PARAMETER;
    if (!sector) return STATUS_SUCCESS;
    if (length % sector) return STATUS_INVALID_PARAMETER;
    if (atEnd) return STATUS_SUCCESS;      /* an end write: transferSystemFile's rule, from the size */
    if (current) return file->File.CurrentByteOffset.QuadPart % sector ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
    return offset->QuadPart % sector ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}

static NTSTATUS transfer(BOOLEAN write, HANDLE handle, HANDLE eventHandle, PIO_APC_ROUTINE apc,
    PIO_STATUS_BLOCK iosb, PVOID buffer, ULONG length, PLARGE_INTEGER offset)
{
    WK_FILE *file;
    PRKEVENT event = NULL;
    NTSTATUS status;
    ULONG_PTR moved = 0;
    BOOLEAN sync, current, atEnd;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    if (!iosb) return STATUS_INVALID_PARAMETER;
    if (apc) return STATUS_NOT_SUPPORTED;     /* no APC reaches a hosted thread */
    if (eventHandle && !(event = eventOf(eventHandle))) return STATUS_OBJECT_TYPE_MISMATCH;
    file = fileOf(handle);
    if (!file) {
        if (event) WkObjectDereference(event);
        return STATUS_INVALID_HANDLE;
    }
    if (write ? !(file->Granted & (FILE_WRITE_DATA | FILE_APPEND_DATA)) : !(file->Granted & FILE_READ_DATA)) {
        WkObjectDereference(file);
        return finish(event, iosb, STATUS_ACCESS_DENIED, 0);
    }
    sync = synchronous(file);
    current = !offset || (offset->HighPart == -1 && offset->LowPart == FILE_USE_FILE_POINTER_POSITION);
    atEnd = write && ((offset && offset->HighPart == -1 && offset->LowPart == FILE_WRITE_TO_END_OF_FILE) ||
                      appendOnly(file->Granted));
    if ((current && !atEnd && !sync) || (!current && !atEnd && offset->HighPart != 0 && file->System)) {
        WkObjectDereference(file);
        return finish(event, iosb, STATUS_INVALID_PARAMETER, 0);
    }
    if (atEnd && sync && !file->System) {
        /* Where the driver puts it is its own; the position could not be
         * moved past it (section 3.6). */
        WkObjectDereference(file);
        return finish(event, iosb, STATUS_NOT_SUPPORTED, 0);
    }
    /* Position, transfer and move are one step on a synchronous handle. */
    if (sync) WvKeWaitForSingleObject(&file->File.Lock, Executive, KernelMode, FALSE, NULL);
    WvKeClearEvent(&file->File.Event);
    if (event) WvKeClearEvent(event);      /* set again when the call is done */
    status = uncachedRule(file, buffer, length, offset, current, atEnd);
    if (!NT_SUCCESS(status)) {
        /* Refused before any call; the position is unchanged. */
    } else if (file->System) {
        ULONG at = atEnd ? 0 : current ? file->File.CurrentByteOffset.LowPart : offset->LowPart;
        status = transferSystemFile(file, write, atEnd, buffer, length, &at, &moved);
        if (sync && (NT_SUCCESS(status) || status == STATUS_END_OF_FILE)) {
            file->File.CurrentByteOffset.LowPart = at + (ULONG)moved;
            file->File.CurrentByteOffset.HighPart = 0;
        }
    } else {
        LARGE_INTEGER where;
        if (atEnd) { where.HighPart = -1; where.LowPart = FILE_WRITE_TO_END_OF_FILE; }
        else where = current ? file->File.CurrentByteOffset : *offset;
        status = hostedRequest(file, (UCHAR)(write ? IRP_MJ_WRITE : IRP_MJ_READ), buffer, length, &where, 0, &moved);
        if (sync && NT_SUCCESS(status)) file->File.CurrentByteOffset.QuadPart = where.QuadPart + moved;
    }
    WvKeSetEvent(&file->File.Event, 0, FALSE);
    if (sync) WvKeSetEvent(&file->File.Lock, 0, FALSE);
    WkObjectDereference(file);
    return finish(event, iosb, status, moved);
}

static NTSTATUS NTAPI zwReadFile(HANDLE handle, HANDLE event, PIO_APC_ROUTINE apc, PVOID apcContext,
    PIO_STATUS_BLOCK iosb, PVOID buffer, ULONG length, PLARGE_INTEGER offset, PULONG key)
{
    (void)apcContext; (void)key;              /* no byte-range locks */
    return transfer(FALSE, handle, event, apc, iosb, buffer, length, offset);
}

static NTSTATUS NTAPI zwWriteFile(HANDLE handle, HANDLE event, PIO_APC_ROUTINE apc, PVOID apcContext,
    PIO_STATUS_BLOCK iosb, PVOID buffer, ULONG length, PLARGE_INTEGER offset, PULONG key)
{
    (void)apcContext; (void)key;
    return transfer(TRUE, handle, event, apc, iosb, buffer, length, offset);
}

static NTSTATUS NTAPI zwQueryInformationFile(HANDLE handle, PIO_STATUS_BLOCK iosb, PVOID information,
    ULONG length, FILE_INFORMATION_CLASS kind)
{
    WK_FILE *file;
    NTSTATUS status;
    ULONG_PTR written = 0;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    if (!iosb) return STATUS_INVALID_PARAMETER;
    file = fileOf(handle);
    if (!file) return STATUS_INVALID_HANDLE;
    if (file->System) status = querySystemFile(file, information, length, kind, &written);
    else status = hostedRequest(file, IRP_MJ_QUERY_INFORMATION, information, length, NULL, kind, &written);
    WkObjectDereference(file);
    iosb->Status = status;
    iosb->Information = written;
    return status;
}

/* The documented FileAttributes call has the functionality of INT 21h
 * 7143h (OTHER.CHM storage_60kx.htm). IFS.H 675-679 names its odd time
 * subfunctions. CX is packed time, DX packed date, ESI the saved path:
 * the document gives only SET_ATTRIBUTES's registers, and INT 21h 7143h
 * puts the date in DI; DX is this code's reading, a guest reading owed.
 * UTC conversion uses the same exported local-time routine as drivers do,
 * so the bias owner of record 0040, 3.1 remains the only one. */
static NTSTATUS setSystemFile(WK_FILE *file, PVOID information, FILE_INFORMATION_CLASS kind)
{
    static BOOLEAN refusalLogged;
    WK_FILE_CALL registers;
    ULONG carry;
    if (kind == FileDispositionInformation) {
        file->File.DeletePending = ((FILE_DISPOSITION_INFORMATION *)information)->DeleteFile;
        return STATUS_SUCCESS;
    }
    if (kind == FileBasicInformation) {
        typedef VOID (NTAPI *LOCAL_TIME)(PLARGE_INTEGER, PLARGE_INTEGER);
        FILE_BASIC_INFORMATION *basic = information;
        LARGE_INTEGER times[3], local;
        ULONG date[3], clock[3], i;
        BOOLEAN asked = basic->FileAttributes != 0;
        LOCAL_TIME convert = (LOCAL_TIME)WkLoaderLookup("ntoskrnl.exe", "ExSystemTimeToLocalTime");
        times[0] = basic->LastWriteTime;
        times[1] = basic->LastAccessTime;
        times[2] = basic->CreationTime;
        /* Validate every supplied time before changing any attributes. The
         * sentinel -1 preserves a time; ChangeTime has no DOS equivalent. */
        for (i = 0; i < 3; ++i) if (times[i].QuadPart && times[i].QuadPart != -1) {
            if (!convert) return STATUS_NOT_IMPLEMENTED;
            convert(&times[i], &local);
            if (!WkFileDosTime(local.QuadPart, &date[i], &clock[i])) return STATUS_INVALID_PARAMETER;
            asked = TRUE;
        }
        if (!asked) return STATUS_SUCCESS;
        /* Set by the saved path, so only where the reading that decides
         * whether an open file keeps its path is taken: a local fixed drive.
         * Elsewhere refused before anything is set (record 0186, 4.9). */
        zero(&registers, sizeof(registers));
        registers.Esi = (ULONG_PTR)file->Path;
        if (!callAs(REQUEST_DRIVE_CLASS, &registers, &carry)) return STATUS_NOT_SUPPORTED;
        if (carry) {
            if (!refusalLogged) {
                refusalLogged = TRUE;
                WkPlatDebug("WINWDM: the attributes and times of an open file are set only on a local hard disk; refused on this drive\r\n");
            }
            return STATUS_NOT_SUPPORTED;
        }
        if (basic->FileAttributes) {
            zero(&registers, sizeof(registers));
            registers.Eax = R0_FILEATTRIBUTES | SET_ATTRIBUTES;
            registers.Ecx = basic->FileAttributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
            registers.Esi = (ULONG_PTR)file->Path;
            if (!call(&registers, &carry)) return STATUS_NOT_SUPPORTED;
            if (carry) return fromError(registers.Eax);
        }
        for (i = 0; i < 3; ++i) if (times[i].QuadPart && times[i].QuadPart != -1) {
            zero(&registers, sizeof(registers));
            registers.Eax = R0_FILEATTRIBUTES | (3 + i * 2);
            registers.Ecx = clock[i];
            registers.Edx = date[i];
            registers.Esi = (ULONG_PTR)file->Path;
            if (!call(&registers, &carry)) return STATUS_NOT_SUPPORTED;
            if (carry) return fromError(registers.Eax);
        }
        return STATUS_SUCCESS;
    }
    return STATUS_INVALID_PARAMETER;
}

static NTSTATUS NTAPI zwSetInformationFile(HANDLE handle, PIO_STATUS_BLOCK iosb, PVOID information,
    ULONG length, FILE_INFORMATION_CLASS kind)
{
    WK_FILE *file;
    NTSTATUS status;
    ULONG_PTR written = 0;
    BOOLEAN sync;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    if (!iosb || !information) return STATUS_INVALID_PARAMETER;
    file = fileOf(handle);
    if (!file) return STATUS_INVALID_HANDLE;
    sync = synchronous(file);
    status = WkFileSetClass(kind, length, file->Granted, sync, file->System);
    if (NT_SUCCESS(status)) {
        if (sync) WvKeWaitForSingleObject(&file->File.Lock, Executive, KernelMode, FALSE, NULL);
        WvKeClearEvent(&file->File.Event);
        if (kind == FilePositionInformation) {
            /* The I/O manager's own on a synchronous handle, for a hosted
             * device's file too: no request reaches its driver. A file of
             * the system's is read at 32-bit offsets (transferSystemFile). */
            LARGE_INTEGER position = ((FILE_POSITION_INFORMATION *)information)->CurrentByteOffset;
            if (!WkFilePositionValid(position.QuadPart, file->File.Flags, sectorOf(file)) ||
                (file->System && position.HighPart)) status = STATUS_INVALID_PARAMETER;
            else file->File.CurrentByteOffset = position;
        } else if (file->System) status = setSystemFile(file, information, kind);
        else status = hostedRequest(file, IRP_MJ_SET_INFORMATION, information, length, NULL, kind, &written);
        WvKeSetEvent(&file->File.Event, 0, FALSE);
        if (sync) WvKeSetEvent(&file->File.Lock, 0, FALSE);
    }
    WkObjectDereference(file);
    iosb->Status = status;
    iosb->Information = written;
    return status;
}

/* ------------------------------------------------------------------ */
/* For the gateway (design record 0029)                                */
/* ------------------------------------------------------------------ */

/* A program's open of a hosted device through \\.\WDMKIT, as NT's I/O
 * manager makes a CreateFile of a device: the access's generic rights
 * turned into the file rights and SYNCHRONIZE added, FILE_OPEN, a
 * synchronous non-directory open, sharing read and write, RequestorMode
 * UserMode (section 3.2). Its CLEANUP and CLOSE are reserved here, as for
 * every hosted file; closed is told once CLOSE has been sent. */
static NTSTATUS openUserDevice(PDEVICE_OBJECT device, PFILE_OBJECT parent, PCUNICODE_STRING fileName,
    ULONG access, VOID (*closed)(PVOID context), PVOID context, PVOID *result, PULONG grantedAccess)
{
    static const UNICODE_STRING none = { 0, 0, NULL };
    ACCESS_MASK g = granted(access) | SYNCHRONIZE;
    ULONG_PTR information = 0;
    WK_FILE *file = NULL;
    NTSTATUS status;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    if (WkSchedWaitObject != waitObject) WkSchedWaitObject = waitObject;
    status = openHostedFile(device, (WK_FILE *)parent, fileName ? fileName : &none, g, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE,
        NULL, UserMode, &information, &file);
    if (!NT_SUCCESS(status)) return status;
    file->Closed = closed;
    file->Mode = UserMode;
    file->ClosedContext = context;
    *result = &file->File;
    *grantedAccess = g;
    return status;
}

NTSTATUS WkFileOpenDevice(PDEVICE_OBJECT device, PCUNICODE_STRING fileName, ULONG access,
    VOID (*closed)(PVOID context), PVOID context, PVOID *result, PULONG grantedAccess)
{
    return openUserDevice(device, NULL, fileName, access, closed, context, result, grantedAccess);
}

/* The related file already selects the device for a section 3.13 CREATE. */
NTSTATUS WkFileOpenRelativeUser(PFILE_OBJECT parent, PCUNICODE_STRING name, ULONG access,
    VOID (*closed)(PVOID), PVOID context, PVOID *result, PULONG grantedAccess)
{
    if (!parent || ((WK_FILE *)parent)->System) return STATUS_INVALID_PARAMETER;
    return openUserDevice(parent->DeviceObject, parent, name, access, closed, context, result, grantedAccess);
}

/* A record 0053 file uses UserMode, including teardown, and has no
 * synchronous option. The relative file holds the parent until CLOSE. */
NTSTATUS WkFileOpenVideo(PDEVICE_OBJECT device, PFILE_OBJECT parent, PCUNICODE_STRING name,
    ULONG access, VOID (*closed)(PVOID), PVOID context, PFILE_OBJECT *result)
{
    static const UNICODE_STRING none = { 0, 0, NULL };
    WK_FILE *file;
    ULONG_PTR information;
    NTSTATUS status;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    status = openHostedFile(device, (WK_FILE *)parent, name ? name : &none, access | SYNCHRONIZE, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, NULL, UserMode, &information, &file);
    if (!NT_SUCCESS(status)) return status;
    file->Closed = closed;
    file->ClosedContext = context;
    file->Mode = UserMode;
    *result = &file->File;
    return status;
}

NTSTATUS WkFileOpenPin(PFILE_OBJECT filter, PCUNICODE_STRING name, PFILE_OBJECT *pin)
{
    WK_FILE *related = (WK_FILE *)filter, *opened = NULL;
    ULONG_PTR information;
    NTSTATUS status;
    if (!mayWait()) return STATUS_INVALID_DEVICE_STATE;
    status = openHostedFile(filter->DeviceObject, related, name, related->Granted, 0,
        FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, FILE_NON_DIRECTORY_FILE, NULL,
        KernelMode, &information, &opened);
    if (NT_SUCCESS(status)) *pin = &opened->File;
    return status;
}

/* IRP_MJ_CLEANUP when the program's handle closes, once, with the IRP
 * reserved at the open; CLOSE follows at the last reference. */
VOID WkFileCleanupDevice(PVOID object)
{
    WK_FILE *file = (WK_FILE *)object;
    PIRP irp = file->Teardown[0];
    PIO_STACK_LOCATION next;
    if (!irp || !file->Opened || file->System) return;
    file->Teardown[0] = NULL;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_CLEANUP;
    next->FileObject = &file->File;
    irp->Tail.Overlay.OriginalFileObject = &file->File;
    irp->RequestorMode = file->Mode;
    irp->IoStatus.Status = STATUS_SUCCESS;
    WkIoSendAndWait(file->File.DeviceObject, irp);
    WvIoFreeIrp(irp);
}

const WK_EXPORT WkFileExports[] = {
    { "IoCreateFile", (PVOID)ioCreateFile },
    { "ZwCreateFile", (PVOID)zwCreateFile },
    { "ZwReadFile", (PVOID)zwReadFile },
    { "ZwWriteFile", (PVOID)zwWriteFile },
    { "ZwSetInformationFile", (PVOID)zwSetInformationFile },
    { "ZwQueryInformationFile", (PVOID)zwQueryInformationFile },
    { NULL, NULL }
};
