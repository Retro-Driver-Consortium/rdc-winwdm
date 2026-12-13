/* Host test of the gateway for Win32 programs (src/kernel/vxd_gate.c; design
 * record 0029, section 5), linked with the real scheduler, objects, hosted
 * I/O manager and files: WINWDM threads on host stacks (ucontext), a
 * stand-in platform whose semaphore drives dispatch passes until it is
 * signalled and whose caller ranges are a table of present, read-only and
 * absent ranges, the Plug and Play manager's calls for the gateway as a
 * model, and a model driver with a link and an interface.
 *
 * make check builds the release model, the WK_KIT_LOAD model with only the
 * load route enabled (record 0029, section 8), and the model with both the
 * load route and video operations enabled, as in the QA image (record 0053).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ucontext.h>
#include "vxd_host.h"

ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED; }

#include "vxd_vmm.h"
#include "protocol.h"
#include "wk_gate.h"
#include "../include/wk_diag_table.h"
#include <ks.h>
#include <ksmedia.h>

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID) { return 0; }
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
VOID WkPlatRestore(ULONG t) { (void)t; }
ULONG WkPlatKind(VOID) { return 1; /* WK_PLATFORM_95 */ }
ULONG WkTree31ImageOpen(PCSTR path) { (void)path; return 0; }
ULONG WkTree31ImageSize(ULONG handle) { (void)handle; return 0; }
ULONG WkTree31ImageRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes) { (void)handle; (void)position; (void)buffer; (void)bytes; return 0; }
VOID WkTree31ImageClose(ULONG handle) { (void)handle; }
static char lastLog[160];
VOID WkPlatDebug(PCSTR text) { strncpy(lastLog, text, sizeof(lastLog) - 1); }
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }
PCSTR WkPlatWindowsDirectory(VOID) { return "C:\\WINDOWS\\"; }
const char *WkWindowsDirectory(void) { return "C:\\WINDOWS\\"; }
static BOOLEAN offerFileWorker;
static VOID (*serveFileRequests)(VOID);
static int systemFileCloses;
BOOLEAN WkPlatFileWorkerOffered(VOID) { return offerFileWorker; }
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID)) { serveFileRequests = serve; return TRUE; }
VOID WkPlatFileWorkerWake(VOID) { }
ULONG WkPlatFileCall(WK_FILE_CALL *c)
{
    if (offerFileWorker && c->Eax == 0xD500 && !strcmp((const char *)c->Esi, "C:\\FILTER.DAT")) {
        c->Eax = 1;
        c->Ecx = 1;
        return 0;
    }
    if (offerFileWorker && c->Eax == 0xD700 && c->Ebx == 1) {
        ++systemFileCloses;
        return 0;
    }
    c->Eax = 2;
    return 1;
}
unsigned long WkFileOpen(const char *path) { (void)path; return 0; }
unsigned long WkFileSize(unsigned long handle) { (void)handle; return 0; }
unsigned long WkFileRead(unsigned long handle, unsigned long position, void *buffer, unsigned long bytes) { (void)handle; (void)position; (void)buffer; (void)bytes; return 0; }
void WkFileClose(unsigned long handle) { (void)handle; }
VOID WkPnpFileWorkerChanged(VOID) { }
VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type) { (void)pdo; (void)type; }

typedef struct { ucontext_t uc; void *stack; } CONTEXT_;
PVOID WkPlatNewContext(ULONG bytes, VOID (*entry)(VOID))
{
    CONTEXT_ *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    if (bytes) {
        c->stack = malloc(bytes + 65536);
        getcontext(&c->uc);
        c->uc.uc_stack.ss_sp = c->stack;
        c->uc.uc_stack.ss_size = bytes + 65536;
        c->uc.uc_link = NULL;
        makecontext(&c->uc, entry, 0);
    }
    return c;
}
ULONG_PTR WkPlatCurrentThread(VOID) { return 1; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

/* poolCountdown n > 0: the n-th allocation from now fails; poolFailAll:
 * every one does. */
static int poolCountdown, poolFailAll;
PVOID WkPoolAllocate(SIZE_T n)
{
    if (poolFailAll) return NULL;
    if (poolCountdown > 0 && !--poolCountdown) return NULL;
    ++blocksOut;
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p) { if (p) { --blocksOut; free(p); } }

BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty) { (void)address; (void)bytes; (void)dirty; return TRUE; }
VOID WkPlatUnlockPages(PVOID address, ULONG bytes) { (void)address; (void)bytes; }

PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL mdl = WkPoolAllocate(sizeof(MDL));
    (void)charge; (void)secondary; (void)irp;
    if (!mdl) return NULL;
    mdl->StartVa = address;
    mdl->ByteCount = length;
    return mdl;
}
static int mdlUnlocks, mdlFrees;
static VOID NTAPI unlockMdl(PMDL mdl)
{
    CHECK(mdl->MdlFlags & MDL_PAGES_LOCKED);
    mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
    ++mdlUnlocks;
}
PVOID WkLoaderLookup(const char *module, const char *name)
{
    if (!strcmp(module, "ntoskrnl.exe") && !strcmp(name, "MmUnlockPages")) return (PVOID)unlockMdl;
    return NULL;
}
VOID NTAPI WvIoFreeMdl(PMDL mdl)
{
    CHECK(!(mdl->MdlFlags & MDL_PAGES_LOCKED));
    ++mdlFrees;
    WkPoolFree(mdl);
}
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { mdl->MappedSystemVa = mdl->StartVa; }
VOID NTAPI wkMmUnlockPages(PMDL mdl) { (void)mdl; }
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write) { (void)mdl; (void)write; return FALSE; }

/* The caller's memory: ranges the test lays out, each present or not,
 * writable or read-only, user or system. A range outside every entry is
 * outside the Win32 arenas. */
#define R_PRESENT 1
#define R_WRITE   2
#define R_SYSTEM  4
typedef struct { ULONG_PTR Start, Bytes; int Flags; } RANGE;
static RANGE ranges[64];
static int locks, rangeChecks;
/* Run once at the next range check: another thread of the program while
 * the caller's page lock blocks. */
static void (*lockHook)(void);
static int lockHookAfter;               /* 0: the next check; n: the n-th from now */
static void layOut(const void *p, size_t n, int flags)
{
    int i;
    for (i = 0; i < 64; ++i)
        if (!ranges[i].Bytes || ranges[i].Start == (ULONG_PTR)p) {
            ranges[i].Start = (ULONG_PTR)p;
            ranges[i].Bytes = n;
            ranges[i].Flags = flags;
            return;
        }
}
BOOLEAN WkPlatCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    int i;
    ++rangeChecks;
    if (lockHook && lockHookAfter && --lockHookAfter) {
    } else if (lockHook) {
        void (*hook)(void) = lockHook;
        lockHook = NULL;
        hook();
    }
    if (!bytes) return TRUE;
    if (address + bytes < address) return FALSE;
    for (i = 0; i < 64; ++i) {
        RANGE *r = &ranges[i];
        if (r->Bytes && address >= r->Start && address + bytes <= r->Start + r->Bytes) {
            if (!(r->Flags & R_PRESENT) || (r->Flags & R_SYSTEM) || (write && !(r->Flags & R_WRITE))) return FALSE;
            ++locks;
            return TRUE;
        }
    }
    return FALSE;
}
VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes) { (void)address; if (bytes) --locks; }

/* Section 3.12's global locks: the same checks, the alias the address
 * itself, each lock and unlock counted; globalFailAt n > 0: the n-th lock
 * from now refused by the memory manager. */
static int globalLocks, globalUnlocks, globalFailAt;
static ULONG_PTR lastUnlocked;
static ULONG_PTR aliasedUser, distinctAlias;
ULONG_PTR WkPlatCallerLockGlobal(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    if (globalFailAt > 0 && !--globalFailAt) return 0;
    if (!bytes || !WkPlatCallerLock(address, bytes, write)) return 0;
    --locks;
    ++globalLocks;
    return address == aliasedUser ? distinctAlias : address;
}
VOID WkPlatCallerUnlockGlobal(ULONG_PTR alias, ULONG bytes)
{
    (void)bytes;
    ++globalUnlocks;
    --globalLocks;
    lastUnlocked = alias;
}
/* The user window (vxd_mem.c in WINWDM): what the driver's thread was
 * given while it was called. */
static WK_USER_RANGE windowSeen[8];
static ULONG windowCount, windowSets, windowClears;
static PVOID windowThread;
static BOOLEAN windowFull;
BOOLEAN WkMemUserWindow(PVOID thread, const WK_USER_RANGE *ranges, ULONG count)
{
    if (!count) {
        ++windowClears;
        windowThread = NULL;
        windowCount = 0;
        return TRUE;
    }
    if (windowFull) return FALSE;
    ++windowSets;
    windowThread = thread;
    windowCount = count;
    memcpy(windowSeen, ranges, (count < 8 ? count : 8) * sizeof(*ranges));
    return TRUE;
}

/* The semaphore: tokens; a wait drives passes, the clock 10 ms a turn,
 * and calls the test's hook each turn, as other Win32 threads would run
 * while the caller blocks. */
static ULONG tokens[64];
static BOOLEAN semaphoreUsed[64];
static int semaphoresOut;
static void (*waitHook)(void);
ULONG WkPlatSemaphoreCreate(VOID)
{
    ULONG i;
    if (poolFailAll) return 0;
    for (i = 1; i < 64 && semaphoreUsed[i]; ++i) ;
    if (i == 64) return 0;
    semaphoreUsed[i] = TRUE;
    tokens[i] = 0;
    ++semaphoresOut;
    return i;
}
VOID WkPlatSemaphoreDestroy(ULONG s) { semaphoreUsed[s] = FALSE; --semaphoresOut; }
/* The process that has begun to end, from the stand-in clock's endingAtMs
 * (record 0029, section 3.7); none when endingProcess is 0. */
static ULONG endingProcess, endingAtMs;
BOOLEAN WkPlatProcessEnding(ULONG process)
{
    return endingProcess && process == endingProcess && clockMs >= endingAtMs;
}
/* One page of the shared arena for WkGateProcessObjectEnding: its words,
 * whether it is present, and the reads made. */
#define MODEL_PAGE 0x81605UL
static ULONG modelWords[1024];
static BOOLEAN modelPresent = TRUE;
static int modelReads, modelStray;
static BOOLEAN modelAnyPage;           /* every page present, for the arena's bounds */
static BOOLEAN modelPagePresent(ULONG page) { return (modelAnyPage || page == MODEL_PAGE) && modelPresent; }
static ULONG modelRead(ULONG address)
{
    ++modelReads;
    if (address >> 12 != MODEL_PAGE || (address & 3)) { ++modelStray; return 0; }
    return modelWords[(address & 0xFFF) / 4];
}
static void modelObject(ULONG offset, ULONG type, ULONG exitCode)
{
    memset(modelWords, 0, sizeof(modelWords));
    if (offset / 4 < 1024) modelWords[offset / 4] = type;
    if ((offset + 0x10) / 4 < 1024) modelWords[(offset + 0x10) / 4] = exitCode;
    modelPresent = TRUE;
    modelReads = modelStray = 0;
}
static BOOLEAN objectEnding(ULONG address) { return WkGateProcessObjectEnding(address, modelPagePresent, modelRead); }
VOID WkPlatSemaphoreSignal(ULONG s) { ++tokens[s]; }
VOID WkPlatSemaphoreWait(ULONG s)
{
    int i;
    for (i = 0; i < 200000; ++i) {
        if (tokens[s]) {
            --tokens[s];
            return;
        }
        if (waitHook) waitHook();
        WkSchedPass();
        clockMs += 10;
        WkSchedTick();
    }
    printf("FAIL: a semaphore never signalled\n");
    exit(1);
}

/* --------------------------------------------- the Plug and Play manager */

static PDEVICE_OBJECT deviceA;
static const char *ifaceName = "WDMIF#{3ABF6F2D-71C4-462A-8A92-1E6861E6AF27}#001\\pinref";
static int ifaceEnabled = 1;
NTSTATUS WkPnpGateResolve(PCSTR name, const VOID *category, PDEVICE_OBJECT *pdo, PCSTR *reference)
{
    (void)category;
    if (!ifaceEnabled || strcasecmp(name, ifaceName)) return STATUS_OBJECT_NAME_NOT_FOUND;
    WkObjectReference(deviceA);
    *pdo = deviceA;
    *reference = "pinref";
    return STATUS_SUCCESS;
}
static const char ifaceList[] = "WDMIF#{3ABF6F2D-71C4-462A-8A92-1E6861E6AF27}#001\\pinref\0";
NTSTATUS WkPnpGateInterfaces(const VOID *guid, ULONG flags, PCHAR list, ULONG bytes, PULONG needed)
{
    (void)guid; (void)flags;
    *needed = sizeof(ifaceList);
    if (bytes >= sizeof(ifaceList)) memcpy(list, ifaceList, sizeof(ifaceList));
    return STATUS_SUCCESS;
}
ULONG WkPnpGateNodes(PVOID list, ULONG count)
{
    WK_GATE_NODE *n = list;
    if (n && count >= 2) {
        n[0].State = WK_GATE_NODE_STARTED;
        strcpy(n[0].DeviceId, "PCI\\VEN_1B36&DEV_000D\\0");
        n[1].State = WK_GATE_NODE_STARTED;
        n[1].Flags = WK_GATE_NODE_REMOVABLE;
        strcpy(n[1].DeviceId, "RDCUSB\\VID_0627&PID_0001\\1");
        strcpy(n[1].ParentId, n[0].DeviceId);
    }
    return 2;
}
static ULONG removeAnswer, removeCalls;
NTSTATUS WkPnpGateRemove(PCSTR deviceId, PULONG configRet)
{
    if (strcmp(deviceId, "RDCUSB\\VID_0627&PID_0001\\1")) return STATUS_OBJECT_NAME_NOT_FOUND;
    ++removeCalls;
    *configRet = removeAnswer;
    return STATUS_SUCCESS;
}

/* ----------------------------------------------------- the model driver */

#define CODE(f, m, a) CTL_CODE(0x22, (f), (m), (a))
#define C_ECHO   CODE(0x801, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define C_OVER   CODE(0x802, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define C_FAIL   CODE(0x803, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define C_OUTD   CODE(0x804, METHOD_OUT_DIRECT, FILE_ANY_ACCESS)
#define C_IND    CODE(0x805, METHOD_IN_DIRECT, FILE_ANY_ACCESS)
#define C_NEITH  CODE(0x806, METHOD_NEITHER, FILE_ANY_ACCESS)
#define C_READ   CODE(0x807, METHOD_BUFFERED, FILE_READ_ACCESS)
#define C_WRITE  CODE(0x808, METHOD_BUFFERED, FILE_WRITE_ACCESS)
#define C_HOLD   CODE(0x809, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define C_HOLDNC CODE(0x80A, METHOD_BUFFERED, FILE_ANY_ACCESS)

static int creates, cleanups, closes, controls, neitherSeen, kitSeen, cancels;
static int streamSeen, streamHold, streamWindowOk;
static BOOLEAN ksHold, ksBuffered, ksLeaveMdls, ksDeferCancel;
static ULONG ksFlags;
static PVOID ksReadInput, ksWriteInput, ksReadOutput, ksWriteOutput;
static NTSTATUS ksStatus = STATUS_SUCCESS;
static ULONG_PTR ksInfo;
static int ksCancelsAtCleanup, ksLocksAtCleanup;
static PFILE_OBJECT ksExitFile;
static KPROCESSOR_MODE seenMode, seenCreateMode, seenCleanupMode = 9, seenCloseMode = 9;
static ACCESS_MASK seenAccess;
static BOOLEAN seenSecurity, seenAccessState, seenSecurityQos;
static ULONG seenFullCreateOptions;
static ULONG seenOptions, seenShare, seenIn, seenOut, seenCode;
static ULONG_PTR lastCleanupFile, previousCloseFile, lastCloseFile;
static char seenName[80];
static UCHAR seenRelativeName[WK_GATE_MAX_RELATIVE_NAME];
static ULONG seenRelativeBytes;
static PDEVICE_OBJECT seenCreateDevice;
static PFILE_OBJECT seenCreateFile, seenParent, seenControlFile;
static PVOID seenUserBuffer, seenType3, seenSystem;
static PMDL seenMdl;
static UCHAR seenInByte;
static NTSTATUS createAnswer = STATUS_SUCCESS, outdStatus = STATUS_SUCCESS;
static ULONG_PTR outdInfo = 2;
static int retainNext;
static PFILE_OBJECT retained;
static PIRP held[16];
static int heldCount;
static int cleanupKeeps;               /* CLEANUP leaves what the file holds */
static VOID (NTAPI *releaseCancel)(KIRQL);

static void unhold(PIRP irp)
{
    int i;
    for (i = 0; i < heldCount; ++i)
        if (held[i] == irp) { held[i] = held[--heldCount]; return; }
}
#ifdef WK_GATE_VIDEO_TEST
static ULONG videoMode, videoSampleSize = 614400;
static ULONG videoProperties, videoDispatches;
static BOOLEAN videoCleanupHolds;
static VOID videoModelComplete(PIRP irp, NTSTATUS status, ULONG invalid);
static void videoDispatchClose(void);
#endif

static void finish(PIRP irp, NTSTATUS status, ULONG_PTR information)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = information;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
}
static VOID NTAPI cancelHeld(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    releaseCancel(irp->CancelIrql);
    unhold(irp);
    ++cancels;
    finish(irp, STATUS_CANCELLED, 0);
}
/* A cancel routine can leave completion to a later DPC. */
static VOID NTAPI cancelKs(PDEVICE_OBJECT device, PIRP irp)
{
    if (ksDeferCancel) {
        releaseCancel(irp->CancelIrql);
        ++cancels;
    } else {
        cancelHeld(device, irp);
    }
}
/* Completes a held control as the driver would from its DPC. */
static void completeHeld(int i, NTSTATUS status, ULONG_PTR information)
{
    PIRP irp = held[i];
    IoSetCancelRoutine(irp, NULL);
    unhold(irp);
    finish(irp, status, information);
}

/* Model the window-backed probe and its kernel mapping. The memory suite
 * separately exercises the real implementation in vxd_mem.c. */
static PVOID probeUser(PVOID address, ULONG bytes, BOOLEAN write)
{
    ULONG i;
    if (windowThread != WkSchedCurrentThread()) return NULL;
    for (i = 0; bytes && i < windowCount; ++i) {
        WK_USER_RANGE *r = &windowSeen[i];
        ULONG_PTR user = (ULONG_PTR)address;
        if (user >= r->User && user - r->User <= r->Bytes &&
            bytes <= r->Bytes - (user - r->User) && (!write || r->Write))
            return (PVOID)(r->Alias + user - r->User);
    }
    return NULL;
}

static const ULONG ksCodes[] = {
    IOCTL_KS_PROPERTY, IOCTL_KS_METHOD, IOCTL_KS_ENABLE_EVENT, IOCTL_KS_DISABLE_EVENT
};

static NTSTATUS ksDispatch(PIRP irp)
{
    ksFlags = irp->Flags;
    CHECK(windowCount == (ULONG)((seenIn != 0) + (seenOut != 0)));
    ksReadInput = probeUser(seenType3, seenIn, FALSE);
    ksWriteInput = probeUser(seenType3, seenIn, TRUE);
    ksReadOutput = probeUser(seenUserBuffer, seenOut, FALSE);
    ksWriteOutput = probeUser(seenUserBuffer, seenOut, TRUE);
    if (ksHold) {
        IoMarkIrpPending(irp);
        held[heldCount++] = irp;
        IoSetCancelRoutine(irp, cancelKs);
        return STATUS_PENDING;
    }
    if (ksBuffered) {
        irp->AssociatedIrp.SystemBuffer = WkPoolAllocate(8);
        memset(irp->AssociatedIrp.SystemBuffer, 'b', 8);
        irp->Flags = IRP_BUFFERED_IO | IRP_INPUT_OPERATION | IRP_DEALLOCATE_BUFFER;
    } else if (ksWriteOutput) {
        memset(ksWriteOutput, 'g', seenOut);
    }
    if (ksLeaveMdls) {
        PMDL mdl = WvIoAllocateMdl(seenType3, seenIn, FALSE, FALSE, NULL);
        mdl->MdlFlags = MDL_PAGES_LOCKED;
        mdl->Next = WvIoAllocateMdl(seenUserBuffer, seenOut, FALSE, FALSE, NULL);
        irp->MdlAddress = mdl;
    }
    finish(irp, ksStatus, ksInfo);
    return ksStatus;
}

static BOOLEAN holdCreate;
static PIRP pendingCreate;

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    PUCHAR buffer = irp->AssociatedIrp.SystemBuffer;
    ULONG in, out, i;
    (void)device;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE: {
        PIO_SECURITY_CONTEXT security = s->Parameters.Create.SecurityContext;
        ULONG n = s->FileObject->FileName.Length / 2;
        ++creates;
        seenCreateMode = irp->RequestorMode;
        seenCreateDevice = device;
        seenCreateFile = s->FileObject;
        seenParent = s->FileObject->RelatedFileObject;
        if (seenParent) {
            seenRelativeBytes = s->FileObject->FileName.Length;
            if (seenRelativeBytes <= sizeof(seenRelativeName))
                memcpy(seenRelativeName, s->FileObject->FileName.Buffer, seenRelativeBytes);
        }
        seenSecurity = security != NULL;
        seenAccess = security ? security->DesiredAccess : 0;
        seenAccessState = security && security->AccessState;
        seenSecurityQos = security && security->SecurityQos;
        seenFullCreateOptions = security ? security->FullCreateOptions : 0;
        seenOptions = s->Parameters.Create.Options;
        seenShare = s->Parameters.Create.ShareAccess;
        memset(seenName, 0, sizeof(seenName));
        for (i = 0; i < n && i + 1 < sizeof(seenName); ++i) seenName[i] = (char)s->FileObject->FileName.Buffer[i];
        if (retainNext && NT_SUCCESS(createAnswer)) {
            retainNext = 0;
            WkObjectReference(s->FileObject);
            retained = s->FileObject;
        }
        if (holdCreate) {
            pendingCreate = irp;
            IoMarkIrpPending(irp);
            return STATUS_PENDING;
        }
        finish(irp, createAnswer, 0);
        return createAnswer;
    }
    case IRP_MJ_CLEANUP:
        ++cleanups;
        if (s->FileObject == ksExitFile) {
            ksCancelsAtCleanup = cancels;
            ksLocksAtCleanup = globalLocks;
        }
        lastCleanupFile = (ULONG_PTR)s->FileObject;
        seenCleanupMode = irp->RequestorMode;
        /* What the file still holds is cancelled, as NT drivers do. */
#ifdef WK_GATE_VIDEO_TEST
        if (!videoCleanupHolds)
#endif
        if (!cleanupKeeps)
        for (i = heldCount; i-- > 0;)
            if (IoGetCurrentIrpStackLocation(held[i])->FileObject == s->FileObject) completeHeld((int)i, STATUS_CANCELLED, 0);
        finish(irp, STATUS_SUCCESS, 0);
        return STATUS_SUCCESS;
    case IRP_MJ_CLOSE:
        ++closes;
        previousCloseFile = lastCloseFile;
        lastCloseFile = (ULONG_PTR)s->FileObject;
        seenCloseMode = irp->RequestorMode;
        finish(irp, STATUS_SUCCESS, 0);
        return STATUS_SUCCESS;
    case IRP_MJ_DEVICE_CONTROL:
        break;
    default:
        finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
        return STATUS_INVALID_DEVICE_REQUEST;
    }
    ++controls;
    seenControlFile = s->FileObject;
    in = s->Parameters.DeviceIoControl.InputBufferLength;
    out = s->Parameters.DeviceIoControl.OutputBufferLength;
    seenCode = s->Parameters.DeviceIoControl.IoControlCode;
    seenIn = in;
    seenOut = out;
    seenMode = irp->RequestorMode;
    seenUserBuffer = irp->UserBuffer;
    seenType3 = s->Parameters.DeviceIoControl.Type3InputBuffer;
    seenSystem = buffer;
    seenMdl = irp->MdlAddress;
    if (seenMode == UserMode)
        for (i = 0; i < sizeof(ksCodes) / sizeof(ksCodes[0]); ++i)
            if (seenCode == ksCodes[i]) return ksDispatch(irp);
    /* Section 3.12: the program's own header array, in UserMode, inside the
     * thread's user window; the frames filled through it. */
    if ((seenCode == IOCTL_KS_READ_STREAM || seenCode == IOCTL_KS_WRITE_STREAM) && seenMode == UserMode) {
        KSSTREAM_HEADER *h = seenUserBuffer;
        ++streamSeen;
        streamWindowOk = !seenSystem && !seenMdl && windowThread == WkSchedCurrentThread() && windowCount &&
            windowSeen[0].User == (ULONG_PTR)h && windowSeen[0].Bytes == out &&
            windowSeen[0].Write == (seenCode == IOCTL_KS_READ_STREAM);
        for (i = 0; out && i < out / sizeof(*h); ++i) {
            if (seenCode == IOCTL_KS_READ_STREAM && h[i].FrameExtent <= 4096) {
                memset(h[i].Data, 'a' + (int)i, h[i].FrameExtent);
                h[i].DataUsed = h[i].FrameExtent;
            }
        }
        if (streamHold) {
            IoMarkIrpPending(irp);
            held[heldCount++] = irp;
            IoSetCancelRoutine(irp, cancelHeld);
            return STATUS_PENDING;
        }
        finish(irp, STATUS_SUCCESS, out);
        return STATUS_SUCCESS;
    }
    if ((seenCode >> 16) == 0x8337) {
        ++kitSeen;
        finish(irp, STATUS_SUCCESS, 0);
        return STATUS_SUCCESS;
    }
    switch (seenCode) {
#ifdef WK_GATE_VIDEO_TEST
    case IOCTL_KS_PROPERTY: {
        KSPROPERTY *property = seenType3;
        ++videoProperties;
        CHECK(seenMode == KernelMode && !seenSystem && !seenMdl && property && !((ULONG_PTR)property & 7));
        if (property->Flags == KSPROPERTY_TYPE_SET) {
            CHECK(in == sizeof(*property) && out == sizeof(ULONG) && *(ULONG *)seenUserBuffer == KSSTATE_RUN);
            *(ULONG *)seenUserBuffer = 0x55555555; /* nothing copied back even if the driver writes */
        } else if (out >= sizeof(ULONG)) {
            CHECK(*(ULONG *)seenUserBuffer == 0);
            *(ULONG *)seenUserBuffer = 0x13572468;
        } else {
            if (!out) CHECK(!seenUserBuffer);
            finish(irp, STATUS_BUFFER_OVERFLOW, sizeof(ULONG));
            return STATUS_BUFFER_OVERFLOW;
        }
        finish(irp, STATUS_SUCCESS, sizeof(ULONG));
        return STATUS_SUCCESS;
    }
    case IOCTL_KS_READ_STREAM: {
        KSSTREAM_HEADER *h = seenUserBuffer;
        ++videoDispatches;
        CHECK(seenMode == KernelMode && !seenSystem && !seenType3 && !seenMdl && !in &&
              h && h->Data && h->PresentationTime.Numerator == 1 && h->PresentationTime.Denominator == 1);
        if (videoMode == 0) {
            videoModelComplete(irp, STATUS_SUCCESS, 0);
            return STATUS_SUCCESS;
        }
        held[heldCount++] = irp;
        IoMarkIrpPending(irp);
        if (videoMode == 1 || videoMode == 3) IoSetCancelRoutine(irp, cancelHeld);
        if (videoMode == 3) videoDispatchClose();
        return STATUS_PENDING;
    }
#endif
    case C_ECHO:
    case C_READ:
    case C_WRITE: {
        UCHAR copyIn[64];
        ULONG n = in < 63 ? in : 63;
        memcpy(copyIn, buffer, n);
        if (out) buffer[0] = (UCHAR)('0' + irp->RequestorMode);
        for (i = 0; i < n && i + 1 < out; ++i) buffer[i + 1] = copyIn[i];
        finish(irp, STATUS_SUCCESS, out ? (n + 1 < out ? n + 1 : out) : 0);
        return STATUS_SUCCESS;
    }
    case C_OVER:
        memset(buffer, 'O', out);
        finish(irp, STATUS_BUFFER_OVERFLOW, out);
        return STATUS_BUFFER_OVERFLOW;
    case C_FAIL:
        if (out) memset(buffer, 'F', out);
        finish(irp, STATUS_INVALID_PARAMETER, out);
        return STATUS_INVALID_PARAMETER;
    case C_OUTD: {
        PUCHAR d = irp->MdlAddress->MappedSystemVa;
        d[0] = 'a';
        d[1] = 'b';
        finish(irp, outdStatus, outdInfo);
        return outdStatus;
    }
    case C_IND: {
        PUCHAR d = irp->MdlAddress->MappedSystemVa;
        seenInByte = d[0];
        d[0] = 'Z';
        finish(irp, STATUS_SUCCESS, 3);
        return STATUS_SUCCESS;
    }
    case C_NEITH:
        ++neitherSeen;
        finish(irp, STATUS_SUCCESS, 0);
        return STATUS_SUCCESS;
    case C_HOLD:
    case C_HOLDNC:
        IoMarkIrpPending(irp);
        held[heldCount++] = irp;
        if (seenCode == C_HOLD) IoSetCancelRoutine(irp, cancelHeld);
        return STATUS_PENDING;
    }
    finish(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    return STATUS_INVALID_DEVICE_REQUEST;
}

/* ------------------------------------------------------- the caller */

#define PROCESS 0xC1000000UL
#define PROCESS2 0xC2000000UL
static ULONG lastReturned, gateProcess = PROCESS;
static ULONG gate(ULONG code, ULONG device, const void *in, ULONG inBytes, void *out, ULONG outBytes)
{
    WK_DIOC p;
    memset(&p, 0, sizeof(p));
    p.Code = code;
    p.Process = gateProcess;
    p.Device = device;
    p.In = (ULONG_PTR)in;
    p.InBytes = inBytes;
    p.Out = (ULONG_PTR)out;
    p.OutBytes = outBytes;
    lastReturned = 0xEEEEEEEE;
    p.Returned = (ULONG_PTR)&lastReturned;
    return WkGateControl(&p);
}
VOID NTAPI WkGateNdisPublish(ULONG, WK_DIAG_TICKET *, const WK_DIAG_ROW *, ULONG);

static void snapshotCases(void)
{
    WK_DIAG_REQUEST request = {sizeof(request), WK_DIAG_VERSION};
    WK_DIAG_REPLY reply;
    WK_DIAG_TICKET ticket = {0};
    WK_DIAG_ROW row = {0};

    layOut(&request, sizeof(request), R_PRESENT);
    layOut(&reply, sizeof(reply), R_PRESENT | R_WRITE);
    row.Route = WK_DIAG_ROUTE_A;
    row.Provider = WK_DIAG_HOSTED;
    row.Lifecycle = WK_DIAG_RUNNING;
    row.Valid = WK_DIAG_OIDS;
    row.OidSubmitted = 21;
    WkGateNdisPublish(WK_DIAG_REGISTER, &ticket, &row, 0);
    CHECK(gate(WK_GATE_NDIS_SNAPSHOT, 0x39, &request, sizeof(request),
        &reply, sizeof(reply) - 1) == 122);
    ++request.Version;
    CHECK(gate(WK_GATE_NDIS_SNAPSHOT, 0x39, &request, sizeof(request),
        &reply, sizeof(reply)) == 87 && lastReturned == 0);
    --request.Version;
    CHECK(gate(WK_GATE_NDIS_SNAPSHOT, 0x39, &request, sizeof(request),
        &reply, sizeof(reply)) == 0 && lastReturned == sizeof(reply));
    CHECK(reply.Count == 1 && reply.Rows[0].OidSubmitted == 21 && reply.Rows[1].Valid == 0);
    WkGateNdisPublish(WK_DIAG_WITHDRAW, &ticket, NULL, 0);
    CHECK(gate(WK_GATE_NDIS_SNAPSHOT, 0x39, &request, sizeof(request),
        &reply, sizeof(reply)) == 0 && reply.Count == 0);
    CHECK(locks == 0);
    layOut(&request, 0, 0);
    layOut(&reply, 0, 0);
}

static ULONG dioc(ULONG code, ULONG process, ULONG device)
{
    WK_DIOC p;
    memset(&p, 0, sizeof(p));
    p.Code = code;
    p.Process = process;
    p.Device = device;
    return WkGateControl(&p);
}

typedef struct { ULONG Access; char Name[WK_GATE_NAME_CHARS + 8]; } OPEN;
static OPEN openRequest;
static ULONG openAs(ULONG device, const char *name, ULONG access)
{
    ULONG n = (ULONG)strlen(name);
    memset(&openRequest, 0, sizeof(openRequest));
    openRequest.Access = access;
    memcpy(openRequest.Name, name, n);
    return gate(WK_GATE_OPEN, device, &openRequest, sizeof(ULONG) + n + 1, NULL, 0);
}
static void passes(int n) { while (n--) WkSchedPass(); }

/* Hooks: what other threads of the program do while the caller blocks. */
static ULONG hookDevice;
static int hookTurn, hookStep;
static void hookCloseHandle(void)
{
    if (hookTurn++ == 0) dioc(WK_DIOC_CLOSE, PROCESS, hookDevice);
}
static void hookCloseAfterHold(void)
{
    if (heldCount && !hookStep) {
        hookStep = 1;
        dioc(WK_DIOC_CLOSE, PROCESS, hookDevice);
    }
}
static int closesAtHook = -1, cleanupsAtHook = -1;
static void passes(int n);
/* The close posted and the close thread run while the control's page lock
 * blocks. */
static void hookCloseNow(void)
{
    dioc(WK_DIOC_CLOSE, PROCESS, hookDevice);
    passes(10);
    closesAtHook = closes;
    cleanupsAtHook = cleanups;
}
static int completeAtMs;
static NTSTATUS completeWith;
static void hookComplete(void)
{
    if (heldCount && clockMs >= (ULONG)completeAtMs) completeHeld(0, completeWith, 0);
}
static void hookEndDuringCreate(void)
{
    if (!hookStep && heldCount) {
        hookStep = 1;
        holdCreate = TRUE;
        CHECK(openAs(0x64, "GATE0", 0) == 6);  /* ERROR_INVALID_HANDLE */
        holdCreate = FALSE;
    }
    if (pendingCreate && hookStep == 1) {
        endingProcess = gateProcess;
        endingAtMs = clockMs;
        hookStep = 2;
    }
    if (pendingCreate && hookStep == 2 && !heldCount) {
        PIRP irp = pendingCreate;
        pendingCreate = NULL;
        finish(irp, STATUS_SUCCESS, 0);
    }
}
static void *goneRange;
static void hookDropRange(void)
{
    if (heldCount) {
        layOut(goneRange, 16, 0);
        completeHeld(0, STATUS_SUCCESS, 4);
    }
}
/* The count's range gone while the control waits. */
static void hookDropCount(void)
{
    if (heldCount) {
        layOut(&lastReturned, sizeof(lastReturned), 0);
        completeHeld(0, STATUS_SUCCESS, 4);
    }
}
/* The copy-back's page lock blocking: the control still holds its place,
 * so another request finds the eight places as they were. */
static ULONG duringCopyBack = 0xFFFFFFFF;
ULONG WkGateRequestsInFlight(VOID);
static ULONG inFlightProbe(void) { return WkGateRequestsInFlight(); }
static void hookCopyBack(void) { duringCopyBack = inFlightProbe(); }
/* Eight held controls from eight callers, then a ninth refused. */
static ULONG ninth = 0xFFFFFFFF, ninthKs = 0xFFFFFFFF, nestedResults[8];
static ULONG (*ninthOpen)(ULONG);
static UCHAR nestedOut[8][8];
static void hookNest(void)
{
    if (hookStep < 7 && heldCount == hookStep + 1) {
        int me = ++hookStep;
        nestedResults[me] = gate(C_HOLD, 0x500, NULL, 0, nestedOut[me], 4);
        return;
    }
    if (hookStep == 7 && heldCount == 8) {
        hookStep = 8;
        ninth = ninthOpen ? ninthOpen(0xa01) : gate(C_ECHO, 0x500, NULL, 0, nestedOut[0], 4);
        if (!ninthOpen) ninthKs = gate(IOCTL_KS_PROPERTY, 0x500, NULL, 0, NULL, 0);
        while (heldCount) completeHeld(heldCount - 1, STATUS_SUCCESS, 0);
    }
}

static PVOID findIn(const WK_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) if (!strcmp(table->Name, name)) return table->Address;
    return NULL;
}

static void counted(UNICODE_STRING *s, const char *text, WCHAR *buffer)
{
    ULONG i, n = (ULONG)strlen(text);
    for (i = 0; i < n; ++i) buffer[i] = (WCHAR)text[i];
    buffer[n] = 0;
    s->Buffer = buffer;
    s->Length = (USHORT)(n * 2);
    s->MaximumLength = (USHORT)(n * 2 + 2);
}

typedef NTSTATUS (NTAPI *CREATE_LINK)(PUNICODE_STRING, PUNICODE_STRING);

#ifdef WK_GATE_VIDEO_TEST
#include "vmm_gate_video_test.inc"
#endif

static KSPROPERTY ksProperty;
static UCHAR ksOutput[8], ksAlias[8];

static void ksGet(ULONG device, PFILE_OBJECT file, ULONG code)
{
    int before = controls;
    ksProperty.Flags = KSPROPERTY_TYPE_GET;
    layOut(&ksProperty, sizeof(ksProperty), R_PRESENT | R_WRITE);
    layOut(ksOutput, sizeof(ksOutput), R_PRESENT | R_WRITE);
    memset(ksOutput, 0, sizeof(ksOutput));
    ksInfo = 4;
    CHECK(gate(code, device, &ksProperty, sizeof(ksProperty), ksOutput, 4) == 0);
    CHECK(controls == before + 1 && seenCode == code && seenControlFile == file && seenMode == UserMode);
    CHECK(seenType3 == &ksProperty && seenIn == sizeof(ksProperty) && seenUserBuffer == ksOutput && seenOut == 4);
    CHECK(!seenSystem && !seenMdl && !ksFlags && !windowCount && !globalLocks);
    CHECK(ksReadInput == &ksProperty && !ksWriteInput && ksReadOutput == ksOutput && ksWriteOutput == ksOutput);
    CHECK(lastReturned == 4 && !memcmp(ksOutput, "gggg\0", 5));
}

static void ksControlCases(PDEVICE_OBJECT device)
{
    static const struct { NTSTATUS Status; ULONG Error; } errors[] = {
        {STATUS_INVALID_BUFFER_SIZE, 1784}, {STATUS_INVALID_USER_BUFFER, 1784},
        {STATUS_NOT_FOUND, 1168}, {STATUS_NO_MATCH, 1169}, {STATUS_ACCESS_VIOLATION, 998},
        {STATUS_INVALID_DEVICE_STATE, 22}, {STATUS_INVALID_HANDLE, 6}
    };
    static const int invalidRanges[] = {0, R_PRESENT | R_SYSTEM, R_PRESENT | R_SYSTEM | R_WRITE};
    const ULONG handle = 0x905;
    WK_DIOC overlapped = {0};
    ULONG i, start;
    int before, freed, unlocked, beforeCancels;
    long allocated;
    gateProcess = PROCESS + 7;
    CHECK(openAs(handle, "GATE0", 0) == 0);
    for (i = 0; i < sizeof(ksCodes) / sizeof(ksCodes[0]); ++i)
        ksGet(handle, seenCreateFile, ksCodes[i]);

    ksStatus = STATUS_BUFFER_OVERFLOW;
    ksInfo = 8;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), ksOutput, 0) == 234);
    CHECK(lastReturned == 8 && seenUserBuffer == ksOutput && !seenOut && !ksReadOutput && !globalLocks);
    ksStatus = STATUS_SUCCESS;
    CHECK(gate(IOCTL_KS_METHOD, handle, &ksProperty, 0, ksOutput, 0) == 0);
    CHECK(lastReturned == 8 && seenType3 == &ksProperty && !seenIn && seenUserBuffer == ksOutput &&
        !seenOut && !globalLocks);

    layOut(ksOutput, sizeof(ksOutput), R_PRESENT);
    ksProperty.Flags = KSPROPERTY_TYPE_SET;
    ksInfo = 0;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), ksOutput, 4) == 0);
    CHECK(ksReadOutput == ksOutput && !ksWriteOutput && lastReturned == 0 && !globalLocks);

    /* Completion copy is bounded, uses the output alias, and leaves the
     * driver's Information intact. One MDL owns a lock and one does not. */
    ksBuffered = ksLeaveMdls = TRUE;
    ksStatus = STATUS_BUFFER_OVERFLOW;
    ksInfo = 8;
    before = controls;
    allocated = blocksOut;
    freed = mdlFrees;
    unlocked = mdlUnlocks;
    aliasedUser = (ULONG_PTR)ksOutput;
    distinctAlias = (ULONG_PTR)ksAlias;
    memset(ksOutput, 'u', sizeof(ksOutput));
    memset(ksAlias, 'a', sizeof(ksAlias));
    layOut(ksOutput, sizeof(ksOutput), R_PRESENT | R_WRITE);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), ksOutput, 4) == 234);
    CHECK(controls == before + 1 && lastReturned == 8 && !memcmp(ksAlias, "bbbbaaaa", 8));
    CHECK(!memcmp(ksOutput, "uuuuuuuu", 8) && lastUnlocked == (ULONG_PTR)&ksProperty);
    CHECK(mdlFrees == freed + 2 && mdlUnlocks == unlocked + 1 && blocksOut == allocated && !globalLocks);
    ksLeaveMdls = FALSE;
    layOut(ksOutput, sizeof(ksOutput), R_PRESENT);
    memset(ksAlias, 'a', sizeof(ksAlias));
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), ksOutput, 4) == 234);
    CHECK(!memcmp(ksAlias, "aaaaaaaa", 8) && blocksOut == allocated && !globalLocks);
    layOut(ksOutput, sizeof(ksOutput), R_PRESENT | R_WRITE);
    ksStatus = STATUS_ACCESS_VIOLATION;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), ksOutput, 4) == 998);
    CHECK(lastReturned == 0 && !memcmp(ksAlias, "aaaaaaaa", 8) && blocksOut == allocated && !globalLocks);
    ksBuffered = FALSE;
    aliasedUser = distinctAlias = 0;
    for (i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i) {
        ksStatus = errors[i].Status;
        CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, sizeof(ksProperty), NULL, 0) == errors[i].Error);
        CHECK(lastReturned == 0 && !globalLocks);
    }
    ksStatus = STATUS_SUCCESS;

    before = controls;
    allocated = blocksOut;
    CHECK(gate(IOCTL_KS_RESET_STATE, handle, NULL, 0, NULL, 0) == 50);
    CHECK(gate(C_NEITH, handle, NULL, 0, NULL, 0) == 50);
    overlapped.Code = IOCTL_KS_PROPERTY;
    overlapped.Process = gateProcess;
    overlapped.Device = handle;
    overlapped.Overlapped = (ULONG_PTR)&overlapped;
    CHECK(WkGateControl(&overlapped) == 50);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, WK_GATE_MAX_BUFFER + 1, NULL, 0) == 87);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, NULL, 0, ksOutput, WK_GATE_MAX_BUFFER + 1) == 87);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, NULL, 1, NULL, 0) == 998 && !globalLocks);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, NULL, 1) == 998 && !globalLocks);
    for (i = 0; i < sizeof(invalidRanges) / sizeof(invalidRanges[0]); ++i) {
        layOut(&ksProperty, sizeof(ksProperty), invalidRanges[i]);
        CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, NULL, 0) == 998 && !globalLocks);
        layOut(&ksProperty, sizeof(ksProperty), R_PRESENT);
        layOut(ksOutput, sizeof(ksOutput), invalidRanges[i]);
        unlocked = globalUnlocks;
        CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 998);
        CHECK(!globalLocks && globalUnlocks == unlocked + 1 && lastUnlocked == (ULONG_PTR)&ksProperty);
    }
    layOut(ksOutput, sizeof(ksOutput), R_PRESENT | R_WRITE);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT);
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 87 && !globalLocks);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);
    WkIoExtra(device)->Deleted = TRUE;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 55 && !globalLocks);
    WkIoExtra(device)->Deleted = FALSE;
    WkIrql = DISPATCH_LEVEL;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 170 && !globalLocks);
    WkIrql = PASSIVE_LEVEL;
    windowFull = TRUE;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 8 && !globalLocks);
    windowFull = FALSE;
    poolFailAll = 1;
    CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 8 && !globalLocks);
    poolFailAll = 0;
    for (i = 1; i <= 2; ++i) {
        poolCountdown = (int)i;         /* worker object, then IRP */
        CHECK(gate(IOCTL_KS_PROPERTY, handle, &ksProperty, 1, ksOutput, 1) == 8 && !globalLocks);
        poolCountdown = 0;
    }
    CHECK(controls == before && blocksOut == allocated && !locks && !inFlightProbe());

    ksHold = TRUE;
    beforeCancels = cancels;
    start = clockMs;
    completeAtMs = (int)start + 40000;
    completeWith = STATUS_SUCCESS;
    waitHook = hookComplete;
    CHECK(gate(IOCTL_KS_METHOD, handle, &ksProperty, 1, ksOutput, 1) == 0);
    CHECK(clockMs - start >= 40000 && cancels == beforeCancels && !heldCount && !globalLocks);

    waitHook = hookDropCount;
    CHECK(gate(IOCTL_KS_METHOD, handle, &ksProperty, 1, ksOutput, 1) == 87 && !globalLocks);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);

    start = clockMs;
    endingProcess = gateProcess;
    endingAtMs = start + 2100;
    completeAtMs = (int)start + 40000;
    completeWith = STATUS_CANCELLED;
    ksExitFile = seenControlFile;
    ksCancelsAtCleanup = ksLocksAtCleanup = -1;
    ksDeferCancel = TRUE;
    cleanupKeeps = 1;
    waitHook = hookComplete;
    CHECK(gate(IOCTL_KS_ENABLE_EVENT, handle, &ksProperty, 1, ksOutput, 1) == 995);
    waitHook = NULL;
    cleanupKeeps = 0;
    ksDeferCancel = FALSE;
    CHECK(cancels == beforeCancels + 1 && ksCancelsAtCleanup == cancels && ksLocksAtCleanup == 2);
    CHECK(clockMs - start >= 40000);
    CHECK(!heldCount && !globalLocks && !locks && !lastReturned && !inFlightProbe());
    CHECK(gate(IOCTL_KS_PROPERTY, handle, NULL, 0, NULL, 0) == WK_GATE_PASS);
    ksHold = FALSE;
    ksExitFile = NULL;
    endingProcess = 0;
    gateProcess = PROCESS;
    puts("vmm_gate_test: KS property, method and event delivery and completion");
}

/* Section 3.12: KS stream controls with the program's own buffers. */
static void hookEndStream(void)
{
    if (heldCount && !hookStep) {
        hookStep = 1;
        endingProcess = PROCESS;
        endingAtMs = clockMs;
    }
}

static void streamCases(void)
{
    static UCHAR frames[2][100], other[16];
    static KSSTREAM_HEADER headers[2], one[1];
    ULONG start, i;
    memset(headers, 0, sizeof(headers));
    headers[0].Size = headers[1].Size = sizeof(KSSTREAM_HEADER);
    headers[0].Data = frames[0];
    headers[0].FrameExtent = sizeof(frames[0]);
    headers[1].Data = frames[1];
    headers[1].FrameExtent = 40;
    layOut(headers, sizeof(headers), R_PRESENT | R_WRITE);
    layOut(frames[0], sizeof(frames[0]), R_PRESENT | R_WRITE);
    layOut(frames[1], sizeof(frames[1]), R_PRESENT | R_WRITE);
    layOut(other, sizeof(other), R_PRESENT);
    CHECK(openAs(0x900, "GATE0", FILE_READ_DATA) == 0);
    CHECK(openAs(0x901, "GATE0", FILE_WRITE_DATA) == 0);

    /* A read: the array and both frames locked under global aliases in the
     * caller's thread, the IRP in UserMode with the program's addresses and
     * the window set only while the driver is called; the count is the
     * driver's; everything unlocked after the completion. */
    streamSeen = 0;
    windowSets = windowClears = 0;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, other, 4, headers, sizeof(headers)) == 0);
    CHECK(streamSeen == 1 && streamWindowOk && seenType3 == other && seenIn == 4 && lastReturned == sizeof(headers));
    CHECK(windowSets == 1 && windowClears == 1 && windowCount == 0);
    CHECK(windowSeen[1].User == (ULONG_PTR)frames[0] && windowSeen[1].Bytes == 100 && windowSeen[1].Write);
    CHECK(windowSeen[2].User == (ULONG_PTR)frames[1] && windowSeen[2].Bytes == 40 && windowSeen[2].Write);
    CHECK(windowSeen[0].Alias == (ULONG_PTR)headers && windowSeen[1].Alias == (ULONG_PTR)frames[0] &&
          windowSeen[2].Alias == (ULONG_PTR)frames[1]);
    CHECK(lastUnlocked == (ULONG_PTR)headers);              /* the last unlocked is the first locked */
    CHECK(frames[0][99] == 'a' && frames[1][39] == 'b' && headers[1].DataUsed == 40);
    CHECK(!globalLocks && globalUnlocks == 3 && !locks);

    /* A write: the frames only read; read access is not enough. */
    globalUnlocks = 0;
    layOut(frames[1], sizeof(frames[1]), R_PRESENT);
    CHECK(gate(IOCTL_KS_WRITE_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 5 && streamSeen == 1);
    CHECK(gate(IOCTL_KS_WRITE_STREAM, 0x901, NULL, 0, headers, sizeof(headers)) == 0 && streamSeen == 2);
    CHECK(!windowSeen[0].Write && !windowSeen[1].Write && !windowSeen[2].Write && !globalLocks && globalUnlocks == 3);
    /* The array as the input, the output empty: the form KS also takes. */
    CHECK(gate(IOCTL_KS_WRITE_STREAM, 0x901, headers, sizeof(headers), NULL, 0) == 0 && streamSeen == 3);
    CHECK(windowSeen[0].User == (ULONG_PTR)headers && windowSeen[0].Bytes == sizeof(headers) && windowCount == 0);
    CHECK(seenType3 == headers && !seenUserBuffer && lastReturned == 0 && !globalLocks && globalUnlocks == 6);
    /* A read into a read-only frame, a frame outside the arenas, a lock the
     * memory manager refuses: refused before the driver, nothing held. */
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 87 && streamSeen == 3);
    CHECK(!globalLocks);
    layOut(frames[1], sizeof(frames[1]), R_PRESENT | R_WRITE);
    headers[1].Data = (PVOID)(ULONG_PTR)0x10;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 87 && !globalLocks);
    headers[1].Data = frames[1];
    globalFailAt = 2;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 87 && !globalLocks);
    globalFailAt = 0;
    /* A header too small ends the walk: KS refuses it, not the gateway. */
    headers[0].Size = 8;
    globalUnlocks = 0;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 0 && streamSeen == 4);
    CHECK(globalUnlocks == 1 && !globalLocks);
    headers[0].Size = sizeof(KSSTREAM_HEADER);
    /* More than 4 MiB of frames or a header array past 256 KiB: refused. */
    one[0].Size = sizeof(KSSTREAM_HEADER);
    one[0].Data = frames[0];
    one[0].FrameExtent = 0x400001;
    layOut(one, sizeof(one), R_PRESENT | R_WRITE);
    layOut(frames[0], 0x500000, R_PRESENT | R_WRITE);        /* lockable: only the limit refuses it */
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, one, sizeof(one)) == 87 && !globalLocks && streamSeen == 4);
    one[0].FrameExtent = 0x400000;                            /* at the limit: sent */
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, one, sizeof(one)) == 0 && !globalLocks && streamSeen == 5);
    layOut(frames[0], sizeof(frames[0]), R_PRESENT | R_WRITE);
    layOut(headers, WK_GATE_MAX_BUFFER + 1, R_PRESENT | R_WRITE);
    i = rangeChecks;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, WK_GATE_MAX_BUFFER + 1) == 87 && streamSeen == 5);
    CHECK(gate(IOCTL_KS_WRITE_STREAM, 0x901, headers, WK_GATE_MAX_BUFFER + 1, NULL, 0) == 87 && rangeChecks == (int)i);  /* refused before any range is touched */
    layOut(headers, sizeof(headers), R_PRESENT | R_WRITE);
    /* No window free: the driver is not called. */
    windowFull = TRUE;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 8 && streamSeen == 5);
    windowFull = FALSE;
    CHECK(!globalLocks);

    /* Held past 30 s: no cancel; completed later, the count returned. */
    streamHold = 1;
    hookStep = 0;
    cancels = 0;
    start = clockMs;
    completeAtMs = (int)clockMs + 40000;
    completeWith = STATUS_SUCCESS;
    waitHook = hookComplete;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 0);
    waitHook = NULL;
    CHECK(!cancels && lastReturned == 0 && !globalLocks && clockMs - start >= 40000);
    /* A process that begins to end: its handles closed, CLEANUP cancels the
     * read, the aliases unlocked only after that completion. */
    cleanups = 0;
    hookStep = 0;
    waitHook = hookEndStream;
    CHECK(gate(IOCTL_KS_READ_STREAM, 0x900, NULL, 0, headers, sizeof(headers)) == 995);
    waitHook = NULL;
    endingProcess = 0;
    CHECK(!globalLocks && !heldCount && cleanups);
    streamHold = 0;
    passes(10);
    dioc(WK_DIOC_CLOSE, PROCESS, 0x901);
    passes(10);
    puts("vmm_gate_test: KS stream controls with the program's own buffers (section 3.12)");
}

/* Section 3.13 uses the same gateway handles as section 3.12. */
static struct {
    WK_GATE_OPEN_RELATIVE_REQUEST Header;
    UCHAR Name[WK_GATE_MAX_RELATIVE_NAME + sizeof(WCHAR)];
} relativeInput;

static ULONG openRelative(ULONG device)
{
    return gate(WK_GATE_OPEN_RELATIVE, device, &relativeInput,
        sizeof(relativeInput.Header) + relativeInput.Header.NameBytes, NULL, 0);
}

static void hookCompleteRelative(void)
{
    if (pendingCreate) {
        PIRP irp = pendingCreate;
        pendingCreate = NULL;
        if (hookDevice) dioc(WK_DIOC_CLOSE, PROCESS, hookDevice);
        else layOut(&lastReturned, sizeof(lastReturned), R_PRESENT);
        finish(irp, STATUS_SUCCESS, 0);
    }
}

static void changeRelativeInput(void)
{
    relativeInput.Header.Parent.Slot = 0;
    relativeInput.Header.NameBytes = 2;
    relativeInput.Header.Access = GENERIC_WRITE;
    relativeInput.Name[0] = '!';
}

static WK_DIOC *relativeDioc;
static void changeRelativeSize(void) { relativeDioc->InBytes = sizeof(relativeInput.Header) + 2; }

static void closeParentDuringRelative(void)
{
    PIRP irp = pendingCreate;
    if (!irp) return;
    pendingCreate = NULL;
    CHECK(dioc(WK_GATE_CLOSE, PROCESS, hookDevice) == 0);
    passes(10);
    cleanupsAtHook = cleanups;
    closesAtHook = closes;
    CHECK(lastCleanupFile == (ULONG_PTR)seenParent);
    finish(irp, createAnswer, 0);
}

static void unboundRelativeCases(void)
{
    int before = creates;
    layOut(&relativeInput, sizeof(relativeInput), R_PRESENT);
    relativeInput.Header.NameBytes = 2;
    memset(&relativeInput.Header.Parent, 0, sizeof(relativeInput.Header.Parent));
    CHECK(openRelative(0xa01) == 6);
    /* Before any binding, slot 2 has never even been reserved. */
    relativeInput.Header.Parent.Slot = 2;
    CHECK(openRelative(0xa01) == 6 && creates == before);
}

NTSTATUS WkFileOpenRelativeUser(PFILE_OBJECT parent, PCUNICODE_STRING name, ULONG access,
    VOID (*closed)(PVOID), PVOID context, PVOID *result, PULONG grantedAccess);

static VOID NTAPI refuseSystemParent(PVOID context)
{
    typedef NTSTATUS (NTAPI *CREATE_FILE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
        PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
    CREATE_FILE createFile = (CREATE_FILE)findIn(WkFileExports, "ZwCreateFile");
    WCHAR path[32], part[8];
    UNICODE_STRING name, relative;
    OBJECT_ATTRIBUTES attributes = {0};
    IO_STATUS_BLOCK iosb;
    HANDLE handle = NULL;
    ULONG_PTR file = 0;
    PVOID opened = NULL;
    ULONG granted = 0;
    UCHAR kind;
    int before = creates;

    counted(&name, "\\??\\C:\\FILTER.DAT", path);
    counted(&relative, "PIN", part);
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &name;
    CHECK(createFile(&handle, FILE_READ_DATA, &attributes, &iosb, NULL, 0, FILE_SHARE_READ,
        FILE_OPEN, 0, NULL, 0) == STATUS_SUCCESS);
    CHECK(WkHandleLookup(handle, WK_HANDLE_OBJECT, &file));
    if (file) {
        CHECK(!((PFILE_OBJECT)file)->DeviceObject);
        /* The system parent must be rejected before allocating any hosted file. */
        poolCountdown = 1;
        CHECK(WkFileOpenRelativeUser((PFILE_OBJECT)file, &relative, GENERIC_READ, NULL, NULL,
            &opened, &granted) == STATUS_INVALID_PARAMETER);
        CHECK(poolCountdown == 1 && !opened && !granted && creates == before);
        poolCountdown = 0;
        CHECK(WkHandleRemove(handle, &kind, &file) && kind == WK_HANDLE_OBJECT);
        WkObjectDereference((PVOID)file);
    }
    *(BOOLEAN *)context = TRUE;
}

/* A kernel client's relative open (WkFileOpenPin, as KsCreatePin's
 * ZwCreateFile with a root) goes to the filter file's own device too. */
static PFILE_OBJECT kernelPinParent;
static VOID NTAPI openKernelPin(PVOID context)
{
    WCHAR part[8];
    UNICODE_STRING name;
    PFILE_OBJECT pin = NULL;
    counted(&name, "PIN", part);
    CHECK(WkFileOpenPin(kernelPinParent, &name, &pin) == STATUS_SUCCESS && pin);
    CHECK(seenCreateDevice == kernelPinParent->DeviceObject && seenParent == kernelPinParent);
    if (pin) WkObjectDereference(pin);
    *(BOOLEAN *)context = TRUE;
}

static void kernelPinCase(PFILE_OBJECT parent)
{
    BOOLEAN done = FALSE;
    ULONG i;
    kernelPinParent = parent;
    CHECK(WkSchedCreateThread(openKernelPin, &done, NULL) == STATUS_SUCCESS);
    for (i = 0; i < 20 && !done; ++i) passes(1);
    CHECK(done);
}

static void systemParentCase(void)
{
    BOOLEAN done = FALSE;
    ULONG i;
    offerFileWorker = TRUE;
    WkFileStart();
    WkFileKernel32();
    CHECK(serveFileRequests != NULL);
    CHECK(WkSchedCreateThread(refuseSystemParent, &done, NULL) == STATUS_SUCCESS);
    for (i = 0; i < 10 && !done; ++i) {
        serveFileRequests();
        passes(1);
    }
    serveFileRequests();
    CHECK(done && systemFileCloses == 1);
    offerFileWorker = FALSE;
}

static void relativeCases(PDRIVER_OBJECT driver)
{
    static const char prefix[] = "{146F1A80-4791-11D0-A5D6-28DB04C10000}\\";
    static const KSPIN_CONNECT connect = {
        { {STATIC_KSINTERFACESETID_Standard}, KSINTERFACE_STANDARD_STREAMING, 0 },
        { {STATIC_KSMEDIUMSETID_Standard}, KSMEDIUM_TYPE_ANYINSTANCE, 0 },
        1, 0, { 0, 0 }
    };
    static const KSDATAFORMAT format = {
        sizeof(KSDATAFORMAT), 0, 0, 0,
        { STATIC_KSDATAFORMAT_TYPE_VIDEO }, { 0, 0, 0, {0} }, { STATIC_KSDATAFORMAT_SPECIFIER_NONE }
    };
    static KSSTREAM_HEADER header;
    static UCHAR data[16];
    const ULONG filterHandle = 0xa00, pinHandle = 0xa01;
    WK_GATE_TOKEN filter = {0}, current = {0};
    WK_GATE_OPEN_RELATIVE_REQUEST *q = &relativeInput.Header;
    ULONG i, prefixBytes = (sizeof(prefix) - 1) * 2;
    ULONG bytes = prefixBytes + sizeof(connect) + sizeof(format);
    int before, closed, cleaned, allocated, streamed;
    PFILE_OBJECT parent, pin;
    PDEVICE_OBJECT upper = NULL;
    VOID (NTAPI *detach)(PDEVICE_OBJECT) = (VOID (NTAPI *)(PDEVICE_OBJECT))findIn(WkIoExports, "IoDetachDevice");

    CHECK(WK_GATE_BINDING == 0x8337283cUL && WK_GATE_OPEN_RELATIVE == 0x83372840UL);
    CHECK(sizeof(filter) == 12 && sizeof(*q) == 20);
    layOut(&filter, sizeof(filter), R_PRESENT | R_WRITE);
    layOut(&current, sizeof(current), R_PRESENT | R_WRITE);
    layOut(&relativeInput, sizeof(relativeInput), R_PRESENT);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &filter, sizeof(filter)) == 6);
    CHECK(openAs(filterHandle, "GATE0", 0) == 0);
    parent = seenCreateFile;
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &filter, sizeof(filter)) == 0 &&
          lastReturned == sizeof(filter) && filter.Slot && (filter.GenerationLow || filter.GenerationHigh));
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 0 &&
          !memcmp(&filter, &current, sizeof(filter)));
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current) - 1) == 122);
    CHECK(gate(WK_GATE_BINDING, filterHandle, &current, 1, &current, sizeof(current)) == 87);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, NULL, sizeof(current)) == 87);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 87);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);

    q->Access = GENERIC_READ;
    q->Parent = filter;
    q->NameBytes = bytes;
    memset(relativeInput.Name, 0, sizeof(relativeInput.Name));
    for (i = 0; i < sizeof(prefix) - 1; ++i) relativeInput.Name[2 * i] = (UCHAR)prefix[i];
    memcpy(relativeInput.Name + prefixBytes, &connect, sizeof(connect));
    memcpy(relativeInput.Name + prefixBytes + sizeof(connect), &format, sizeof(format));

    before = creates;
    allocated = blocksOut;
    gateProcess = PROCESS2;
    CHECK(openRelative(pinHandle) == 6);
    gateProcess = PROCESS;
    q->Parent.Slot = 0;
    CHECK(openRelative(pinHandle) == 6);
    q->Parent.Slot = WK_GATE_MAX_HANDLES + 1;
    CHECK(openRelative(pinHandle) == 6);
    q->Parent = filter;
    ++q->Parent.GenerationHigh;
    CHECK(openRelative(pinHandle) == 6);
    q->Parent = filter;
    CHECK(openRelative(filterHandle) == 85);
    CHECK(openRelative(0) == 6);
    gateProcess = 0;
    CHECK(openRelative(pinHandle) == 6);
    CHECK(openRelative(0) == 50);
    gateProcess = PROCESS;
    q->NameBytes = 0;
    CHECK(openRelative(pinHandle) == 87);
    q->NameBytes = bytes - 1;
    CHECK(openRelative(pinHandle) == 87);
    q->NameBytes = WK_GATE_MAX_RELATIVE_NAME + 2;
    CHECK(openRelative(pinHandle) == 87);
    q->NameBytes = 0xffffffffU;
    CHECK(gate(WK_GATE_OPEN_RELATIVE, pinHandle, &relativeInput, sizeof(*q) + 2, NULL, 0) == 87);
    q->NameBytes = (ULONG)(2U - (ULONG)sizeof(*q));
    CHECK(gate(WK_GATE_OPEN_RELATIVE, pinHandle, &relativeInput, sizeof(*q) + 2, NULL, 0) == 87);
    q->NameBytes = bytes;
    CHECK(gate(WK_GATE_OPEN_RELATIVE, pinHandle, &relativeInput, sizeof(*q) + bytes - 2, NULL, 0) == 87);
    CHECK(gate(WK_GATE_OPEN_RELATIVE, pinHandle, &relativeInput, sizeof(*q) + bytes, &current, 1) == 87);
    layOut(&relativeInput, sizeof(relativeInput), 0);
    CHECK(openRelative(pinHandle) == 87);
    layOut(&relativeInput, sizeof(relativeInput), R_PRESENT);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT);
    CHECK(openRelative(pinHandle) == 87);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);
    {
        WK_DIOC p = {0};
        p.Process = PROCESS;
        p.Device = pinHandle;
        p.Code = WK_GATE_OPEN_RELATIVE;
        p.Overlapped = (ULONG_PTR)&header;
        CHECK(WkGateControl(&p) == 50);
        p.Device = filterHandle;
        p.Code = WK_GATE_BINDING;
        CHECK(WkGateControl(&p) == 50);
        p.Overlapped = 0;
        WkIrql = DISPATCH_LEVEL;
        CHECK(WkGateControl(&p) == 170);
        p.Device = pinHandle;
        p.Code = WK_GATE_OPEN_RELATIVE;
        CHECK(WkGateControl(&p) == 170);
        WkIrql = PASSIVE_LEVEL;
    }
    WkIoExtra(deviceA)->Deleted = TRUE;
    CHECK(openRelative(pinHandle) == 55);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 55);
    WkIoExtra(deviceA)->Deleted = FALSE;
    poolCountdown = 1;
    CHECK(openRelative(pinHandle) == 8);
    poolCountdown = 2;
    CHECK(openRelative(pinHandle) == 8);

    hookDevice = pinHandle;
    lockHook = hookCloseNow;
    CHECK(openRelative(pinHandle) == 6);
    CHECK(creates == before && !locks && !WkGateRequestsInFlight() && blocksOut == allocated);

    createAnswer = STATUS_SHARING_VIOLATION;
    CHECK(openRelative(pinHandle) == 32 && creates == before + 1 && blocksOut == allocated);
    createAnswer = STATUS_SUCCESS;

    for (i = 0; i < WK_GATE_MAX_HANDLES; ++i)
        if (openAs(0xa100 + i, "GATE0", 0) != 0) break;
    CHECK(i < WK_GATE_MAX_HANDLES && openRelative(pinHandle) == 4);
    while (i) dioc(WK_DIOC_CLOSE, PROCESS, 0xa100 + --i);
    passes(10);

    CHECK(openAs(0x500, "GATE0", 0) == 0);
    hookStep = 0;
    ninthOpen = openRelative;
    waitHook = hookNest;
    CHECK(gate(C_HOLD, 0x500, NULL, 0, nestedOut[0], 4) == 0);
    waitHook = NULL;
    ninthOpen = NULL;
    CHECK(hookStep == 8 && ninth == 170 && !WkGateRequestsInFlight());
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x500) == WK_GATE_PASS);
    passes(10);

    /* A later attachment must not redirect the related file's CREATE. */
    CHECK(WvIoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &upper) == STATUS_SUCCESS);
    if (upper) CHECK(WvIoAttachDeviceToDeviceStack(upper, deviceA) == deviceA);
    lockHookAfter = 2;      /* The returned-count check follows input capture. */
    lockHook = changeRelativeInput;
    CHECK(openRelative(pinHandle) == 0 && lastReturned == 0);
    CHECK(!q->Parent.Slot && q->NameBytes == 2 && q->Access == GENERIC_WRITE && relativeInput.Name[0] == '!');
    q->Parent = filter;
    q->NameBytes = bytes;
    q->Access = GENERIC_READ;
    relativeInput.Name[0] = '{';
    pin = seenCreateFile;
    CHECK(seenParent == parent && pin != parent && seenCreateDevice == deviceA);
    CHECK(seenRelativeBytes == bytes && !memcmp(seenRelativeName, relativeInput.Name, bytes));
    CHECK(seenCreateMode == UserMode && seenAccess == (FILE_GENERIC_READ | SYNCHRONIZE));
    CHECK(seenSecurity && !seenAccessState && !seenSecurityQos &&
          seenFullCreateOptions == (FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
    CHECK(seenOptions == ((FILE_OPEN << 24) | FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
    CHECK(seenShare == (FILE_SHARE_READ | FILE_SHARE_WRITE));
    if (upper) {
        kernelPinCase(parent);
        detach(deviceA);
        WvIoDeleteDevice(upper);
    }

    cleaned = cleanups;
    closed = closes;
    CHECK(dioc(WK_GATE_CLOSE, PROCESS, filterHandle) == 0);
    passes(10);
    CHECK(cleanups == cleaned + 1 && lastCleanupFile == (ULONG_PTR)parent && closes == closed);
    CHECK(openRelative(0xa02) == 6);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 6);

    memset(&header, 0, sizeof(header));
    header.Size = sizeof(header);
    header.Data = data;
    header.FrameExtent = sizeof(data);
    layOut(&header, sizeof(header), R_PRESENT | R_WRITE);
    layOut(data, sizeof(data), R_PRESENT | R_WRITE);
    streamed = streamSeen;
    CHECK(gate(IOCTL_KS_READ_STREAM, pinHandle, NULL, 0, &header, sizeof(header)) == 0 &&
          lastReturned == sizeof(header));
    CHECK(streamSeen == streamed + 1 && streamWindowOk && seenControlFile == pin &&
          header.DataUsed == sizeof(data) && data[sizeof(data) - 1] == 'a' && !globalLocks);
    CHECK(gate(IOCTL_KS_WRITE_STREAM, pinHandle, NULL, 0, &header, sizeof(header)) == 5);
    ksGet(pinHandle, pin, IOCTL_KS_PROPERTY);
    CHECK(gate(WK_GATE_CLOSE, pinHandle, NULL, 0, NULL, 0) == 0);
    passes(10);
    CHECK(cleanups == cleaned + 2 && closes == closed + 2 && seenCloseMode == UserMode);
    CHECK(previousCloseFile == (ULONG_PTR)pin && lastCloseFile == (ULONG_PTR)parent);

    CHECK(openAs(filterHandle, "GATE0", 0) == 0);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 0 &&
          current.Slot == filter.Slot && memcmp(&filter, &current, sizeof(filter)));
    CHECK(openRelative(pinHandle) == 6);
    q->Parent = current;
    q->NameBytes = WK_GATE_MAX_RELATIVE_NAME;
    {
        WK_DIOC p = {0};
        p.Code = WK_GATE_OPEN_RELATIVE;
        p.Process = PROCESS;
        p.Device = pinHandle;
        p.In = (ULONG_PTR)&relativeInput;
        p.InBytes = sizeof(*q) + q->NameBytes;
        relativeDioc = &p;
        lockHook = changeRelativeSize;
        CHECK(WkGateControl(&p) == 0 && seenRelativeBytes == WK_GATE_MAX_RELATIVE_NAME);
        CHECK(p.InBytes == sizeof(*q) + 2);
        relativeDioc = NULL;
    }
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, pinHandle) == WK_GATE_PASS);
    passes(10);
    q->NameBytes = bytes;

    /* A successful pending CREATE on a handle closed in the meantime
     * is cleaned up and never becomes a binding. */
    cleaned = cleanups;
    closed = closes;
    holdCreate = TRUE;
    waitHook = hookCompleteRelative;
    CHECK(openRelative(pinHandle) == 6);
    holdCreate = FALSE;
    waitHook = NULL;
    passes(10);
    CHECK(cleanups == cleaned + 1 && closes == closed + 1);

    /* Losing the returned-count range after CREATE also rolls back the binding. */
    hookDevice = 0;
    holdCreate = TRUE;
    waitHook = hookCompleteRelative;
    CHECK(openRelative(pinHandle) == 87);
    holdCreate = FALSE;
    waitHook = NULL;
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);
    passes(10);
    CHECK(cleanups == cleaned + 2 && closes == closed + 2);

    /* The filter is closed by the close thread before the pending pin
     * CREATE completes. CLEANUP runs, but the filter cannot receive CLOSE. */
    cleaned = cleanups;
    closed = closes;
    hookDevice = filterHandle;
    holdCreate = TRUE;
    waitHook = closeParentDuringRelative;
    CHECK(openRelative(pinHandle) == 0);
    waitHook = NULL;
    holdCreate = FALSE;
    pin = seenCreateFile;
    parent = seenParent;
    CHECK(cleanupsAtHook == cleaned + 1 && closesAtHook == closed && closes == closed);
    CHECK(gate(WK_GATE_CLOSE, pinHandle, NULL, 0, NULL, 0) == 0);
    passes(10);
    CHECK(cleanups == cleaned + 2 && closes == closed + 2);
    CHECK(previousCloseFile == (ULONG_PTR)pin && lastCloseFile == (ULONG_PTR)parent);

    CHECK(openAs(filterHandle, "GATE0", 0) == 0);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 0);
    q->Parent = current;
    cleaned = cleanups;
    closed = closes;
    holdCreate = TRUE;
    createAnswer = STATUS_SHARING_VIOLATION;
    waitHook = closeParentDuringRelative;
    CHECK(openRelative(pinHandle) == 32);
    waitHook = NULL;
    createAnswer = STATUS_SUCCESS;
    holdCreate = FALSE;
    passes(10);
    CHECK(cleanupsAtHook == cleaned + 1 && closesAtHook == closed);
    CHECK(cleanups == cleaned + 1 && closes == closed + 1 && lastCloseFile == (ULONG_PTR)seenParent);
    CHECK(gate(WK_GATE_BINDING, pinHandle, NULL, 0, &current, sizeof(current)) == 6);

    /* Section 3.12's exit poll closes both generic bindings. */
    CHECK(openAs(filterHandle, "GATE0", 0) == 0);
    CHECK(gate(WK_GATE_BINDING, filterHandle, NULL, 0, &current, sizeof(current)) == 0);
    q->Parent = current;
    cleaned = cleanups;
    closed = closes;
    CHECK(openRelative(pinHandle) == 0);
    streamHold = 1;
    hookStep = 0;
    waitHook = hookEndStream;
    CHECK(gate(IOCTL_KS_READ_STREAM, pinHandle, NULL, 0, &header, sizeof(header)) == 995);
    endingProcess = 0;
    waitHook = NULL;
    streamHold = 0;
    passes(10);
    CHECK(cleanups == cleaned + 2 && closes == closed + 2);
    CHECK(openRelative(pinHandle) == 6);

    cleaned = cleanups;
    closed = closes;
    CHECK(openAs(0xa04, "GATE0", 0) == 0);
    CHECK(dioc(WK_DIOC_OPEN, PROCESS, 0xa04) == WK_GATE_PASS);
    CHECK(openRelative(0xa04) == 50);
    passes(10);
    CHECK(cleanups == cleaned + 1 && closes == closed + 1);

#ifdef WK_GATE_VIDEO_TEST
    CHECK(videoFilter(0xa03, 1, &current) == 0);
    before = controls;
    for (i = 0; i < sizeof(ksCodes) / sizeof(ksCodes[0]); ++i)
        CHECK(gate(ksCodes[i], 0xa03, NULL, 0, NULL, 0) == 50);
    CHECK(controls == before);
    q->Parent = current;
    before = creates;
    CHECK(gate(WK_GATE_BINDING, 0xa03, NULL, 0, &current, sizeof(current)) == 50);
    CHECK(openRelative(pinHandle) == 6 && creates == before);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0xa03) == WK_GATE_PASS);
    passes(10);
#endif
    CHECK(!locks && !WkGateRequestsInFlight());
    puts("vmm_gate_test: KS relative opens and pin stream dispatch (section 3.13)");
}

int main(void)
{
    WCHAR b1[64], b2[64], b3[64], b4[64], b5[64], b6[64];
    UNICODE_STRING name, link;
    PDRIVER_OBJECT driver;
    PDEVICE_OBJECT deviceB;
    CREATE_LINK createLink = (CREATE_LINK)findIn(WkIoExports, "IoCreateSymbolicLink");
    static UCHAR in[64], out[64], ro[64], big[WK_GATE_MAX_BUFFER + 16];
    WK_GATE_INFO info;
    ULONG i, d = 0x10;
    KEVENT kevent;

    releaseCancel = (VOID (NTAPI *)(KIRQL))findIn(WkIoExports, "IoReleaseCancelSpinLock");
    WkSchedInitialize();
    WkSchedPass();
    driver = WkIoCreateDriver((PCWSTR)u"\\Driver\\WkGateTest");
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    counted(&name, "\\Device\\WkGateA", b1);
    CHECK(WvIoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &deviceA) == STATUS_SUCCESS);
    counted(&link, "\\DosDevices\\GATE0", b2);
    CHECK(createLink(&link, &name) == STATUS_SUCCESS);
    counted(&link, "\\??\\WDMIF#lookalike", b3);
    CHECK(createLink(&link, &name) == STATUS_SUCCESS);
    counted(&name, "\\Device\\WkGateB", b4);
    CHECK(WvIoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &deviceB) == STATUS_SUCCESS);
    counted(&link, "\\DosDevices\\GATE1", b5);
    CHECK(createLink(&link, &name) == STATUS_SUCCESS);
    /* A name of another kind: an event's. */
    WvKeInitializeEvent(&kevent, NotificationEvent, FALSE);
    counted(&link, "\\??\\EVENT0", b6);
    CHECK(WkNameInsert(&link, WK_NAME_EVENT, &kevent) == STATUS_SUCCESS);

    layOut(in, sizeof(in), R_PRESENT | R_WRITE);
    layOut(out, sizeof(out), R_PRESENT | R_WRITE);
    layOut(ro, sizeof(ro), R_PRESENT);
    layOut(big, sizeof(big), R_PRESENT | R_WRITE);
    layOut(&openRequest, sizeof(openRequest), R_PRESENT | R_WRITE);
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);
    layOut(&info, sizeof(info), R_PRESENT | R_WRITE);
    layOut(nestedOut, sizeof(nestedOut), R_PRESENT | R_WRITE);

    /* The version, on any handle. */
    CHECK(gate(WK_GATE_VERSION, 1, NULL, 0, &info, sizeof(info)) == 0 && lastReturned == sizeof(info));
    CHECK(info.Version == 1 && info.MaxBuffer == 0x40000 && info.MaxRequests == 8 && info.MaxHandles == 64);
    CHECK(gate(WK_GATE_VERSION, 1, NULL, 0, &info, 4) == 122);

    /* Opens refused: a pair of zeros, \Device names, an unknown name, a
     * backslash that is no interface's, an event's name, bad characters, too
     * long, no NUL; nothing reached the driver. */
    {
        WK_DIOC p;
        memset(&p, 0, sizeof(p));
        p.Code = WK_GATE_OPEN;
        strcpy(openRequest.Name, "GATE0");
        p.In = (ULONG_PTR)&openRequest;
        p.InBytes = 10;
        CHECK(WkGateControl(&p) == 50);                     /* pair of zeros */
    }
    CHECK(openAs(++d, "\\Device\\WkGateA", 0) == 2);
    CHECK(openAs(++d, "NOSUCH", 0) == 2);
    CHECK(openAs(++d, "GATE0\\x", 0) == 2);
    CHECK(openAs(++d, "EVENT0", 0) == 2);
    CHECK(openAs(++d, "GA\x01TE0", 0) == 123);
    {
        char longName[WK_GATE_NAME_CHARS + 2];
        memset(longName, 'A', sizeof(longName));
        longName[WK_GATE_NAME_CHARS + 1] = 0;
        CHECK(openAs(++d, longName, 0) == 87);                /* 321 characters: the input too long */
        longName[WK_GATE_NAME_CHARS] = 0;
        CHECK(openAs(++d, longName, 0) == 2);             /* maximum length: looked up */
    }
    memset(&openRequest, 'A', sizeof(openRequest));
    CHECK(gate(WK_GATE_OPEN, ++d, &openRequest, 12, NULL, 0) == 87);   /* no NUL */
    CHECK(creates == 0);
    unboundRelativeCases();

    /* An open by link: the CREATE as a program's CreateFile makes it. */
    CHECK(openAs(0x20, "GATE0", 0) == 0 && creates == 1 && lastReturned == 0);
    CHECK(seenCreateMode == UserMode && seenAccess == SYNCHRONIZE && seenName[0] == 0);
    CHECK(seenOptions == ((FILE_OPEN << 24) | FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE));
    CHECK(seenShare == (FILE_SHARE_READ | FILE_SHARE_WRITE));
    CHECK(openAs(0x20, "GATE0", 0) == 85);                  /* bound once */
    /* The access mapped: generic rights into file rights, SYNCHRONIZE added. */
    CHECK(openAs(0x21, "gate0", GENERIC_READ | GENERIC_WRITE) == 0);
    CHECK(seenAccess == (FILE_GENERIC_READ | FILE_GENERIC_WRITE | SYNCHRONIZE));
    CHECK(openAs(0x22, "GATE0", FILE_READ_DATA) == 0 && seenAccess == (FILE_READ_DATA | SYNCHRONIZE));
    CHECK(openAs(0x23, "GATE0", GENERIC_ALL) == 0 && seenAccess == (FILE_ALL_ACCESS | SYNCHRONIZE));
    /* By interface, found by its entry: FileName \pinref; by a link that
     * looks like an interface's string: FileName empty. */
    CHECK(openAs(0x24, "wdmif#{3abf6f2d-71c4-462a-8a92-1e6861e6af27}#001\\PINREF", 0) == 0);
    CHECK(!strcmp(seenName, "\\pinref"));
    CHECK(openAs(0x25, "WDMIF#lookalike", 0) == 0 && seenName[0] == 0);
    ifaceEnabled = 0;
    CHECK(openAs(0x26, ifaceName, 0) == 2);                 /* disabled: no backslash link */
    ifaceEnabled = 1;
    /* A CREATE refused is the open's answer. */
    createAnswer = STATUS_SHARING_VIOLATION;
    CHECK(openAs(0x27, "GATE0", 0) == 32);
    createAnswer = STATUS_SUCCESS;
    /* A deleted device. */
    WkIoExtra(deviceB)->Deleted = TRUE;
    CHECK(openAs(0x28, "GATE1", 0) == 55);
    WkIoExtra(deviceB)->Deleted = FALSE;

    /* A buffered round trip on 0x20: the driver's own code, UserMode, system
     * buffers only, the output copied back to Information. */
    memcpy(in, "hello", 5);
    memset(out, '.', sizeof(out));
    controls = 0;
    CHECK(gate(C_ECHO, 0x20, in, 5, out, 16) == 0 && controls == 1 && lastReturned == 6);
    CHECK(seenCode == C_ECHO && seenIn == 5 && seenOut == 16 && seenMode == UserMode);
    CHECK(seenSystem && seenSystem != (PVOID)in && seenSystem != (PVOID)out && !seenUserBuffer && !seenType3 && !seenMdl);
    CHECK(!memcmp(out, "1hello", 6) && out[6] == '.');
    /* Not beyond the output length. */
    memset(out, '.', sizeof(out));
    CHECK(gate(C_ECHO, 0x20, in, 5, out, 3) == 0 && lastReturned == 3 && !memcmp(out, "1he", 3) && out[3] == '.');
    /* STATUS_BUFFER_OVERFLOW: data and ERROR_MORE_DATA. */
    memset(out, '.', sizeof(out));
    CHECK(gate(C_OVER, 0x20, NULL, 0, out, 8) == 234 && lastReturned == 8 && out[7] == 'O' && out[8] == '.');
    /* An error: nothing copied, the count 0. */
    memset(out, '.', sizeof(out));
    CHECK(gate(C_FAIL, 0x20, NULL, 0, out, 8) == 87 && lastReturned == 0 && out[0] == '.');
    /* Out-direct: an MDL, untouched bytes kept, the count from Information. */
    memset(out, '.', sizeof(out));
    CHECK(gate(C_OUTD, 0x20, in, 2, out, 16) == 0 && seenMdl && seenMdl->ByteCount == 16 && lastReturned == 2);
    CHECK(out[0] == 'a' && out[1] == 'b' && out[2] == '.' && out[15] == '.' && out[16] == '.');
    outdInfo = 4;
    memset(out, '.', sizeof(out));
    CHECK(gate(C_OUTD, 0x20, NULL, 0, out, 32) == 0 && lastReturned == 4);
    outdInfo = 1000;                                        /* above the length: held to it */
    CHECK(gate(C_OUTD, 0x20, NULL, 0, out, 32) == 0 && lastReturned == 32);
    outdInfo = 2;
    outdStatus = STATUS_INVALID_PARAMETER;                  /* copied back on error too */
    memset(out, '.', sizeof(out));
    CHECK(gate(C_OUTD, 0x20, NULL, 0, out, 8) == 87 && lastReturned == 0 && out[0] == 'a');
    outdStatus = STATUS_SUCCESS;
    /* In-direct: a read-only buffer is enough, never copied back. */
    memcpy(ro, "Q123", 4);
    CHECK(gate(C_IND, 0x20, in, 1, ro, 4) == 0 && seenInByte == 'Q' && ro[0] == 'Q' && lastReturned == 3);
    CHECK(seenMdl && seenMdl->ByteCount == 4);
    /* Neither refused, nothing sent. */
    controls = 0;
    CHECK(gate(C_NEITH, 0x20, in, 4, out, 4) == 50 && neitherSeen == 0 && controls == 0);
    /* Over 256 KB refused before anything is sent. */
    CHECK(gate(C_ECHO, 0x20, big, WK_GATE_MAX_BUFFER + 1, out, 4) == 87 && controls == 0);
    CHECK(gate(C_ECHO, 0x20, big, WK_GATE_MAX_BUFFER, out, 4) == 0 && controls == 1);
    /* Ranges: outside the arenas, absent, read-only for output, wrapping,
     * system; nothing sent. */
    controls = 0;
    {
        UCHAR stray[8];
        CHECK(gate(C_ECHO, 0x20, stray, 4, out, 4) == 87);
        layOut(stray, sizeof(stray), 0);
        CHECK(gate(C_ECHO, 0x20, stray, 4, out, 4) == 87);
        layOut(stray, sizeof(stray), R_PRESENT | R_WRITE | R_SYSTEM);
        CHECK(gate(C_ECHO, 0x20, in, 4, stray, 4) == 87);
        layOut(stray, sizeof(stray), 0);
    }
    CHECK(gate(C_ECHO, 0x20, in, 4, ro, 4) == 87);
    CHECK(gate(C_OUTD, 0x20, in, 4, ro, 4) == 87);
    CHECK(gate(C_ECHO, 0x20, (void *)(ULONG_PTR)-16, 32, out, 4) == 87);
    CHECK(controls == 0);
    /* An output range gone when the answer is copied back. */
    goneRange = out;
    waitHook = hookDropRange;
    lastReturned = 0;
    CHECK(gate(C_HOLD, 0x20, in, 1, out, 8) == 87 && lastReturned == 0);
    waitHook = NULL;
    layOut(out, sizeof(out), R_PRESENT | R_WRITE);
    /* The count's range gone by then: refused, though the data was copied. */
    waitHook = hookDropCount;
    CHECK(gate(C_HOLD, 0x20, in, 1, out, 8) == 87);
    waitHook = NULL;
    layOut(&lastReturned, sizeof(lastReturned), R_PRESENT | R_WRITE);
    /* A request's place is held until its buffers are freed: at the
     * copy-back's page lock it is still counted. */
    waitHook = NULL;
    lockHookAfter = 4;
    lockHook = hookCopyBack;
    CHECK(gate(C_ECHO, 0x20, in, 1, out, 4) == 0 && duringCopyBack == 1 && inFlightProbe() == 0);
    /* Access bits: 0x20 opened with access 0; 0x22 with read data only. */
    CHECK(gate(C_READ, 0x20, in, 1, out, 4) == 5 && gate(C_WRITE, 0x20, in, 1, out, 4) == 5);
    CHECK(gate(C_READ, 0x22, in, 1, out, 4) == 0 && gate(C_WRITE, 0x22, in, 1, out, 4) == 5);
    CHECK(gate(C_READ, 0x21, in, 1, out, 4) == 0 && gate(C_WRITE, 0x21, in, 1, out, 4) == 0);
    CHECK(gate(C_WRITE, 0x23, in, 1, out, 4) == 0);
    /* Overlapped refused. */
    {
        WK_DIOC p;
        memset(&p, 0, sizeof(p));
        p.Code = C_ECHO;
        p.Process = PROCESS;
        p.Device = 0x20;
        p.Overlapped = (ULONG_PTR)out;
        CHECK(WkGateControl(&p) == 50);
    }
    /* Device type 8337h never reaches a driver: the gateway's on a bound
     * handle, the kit's refused there; on an unbound one handed to the kit. */
    kitSeen = 0;
    CHECK(gate(WK_IOCTL, 0x20, NULL, 0, NULL, 0) == 50 && kitSeen == 0);
    CHECK(gate(WK_IOCTL, 0x99, NULL, 0, NULL, 0) == WK_GATE_PASS);
    CHECK(gate(WK_IOCTL_TARGET_BASE, 0x99, NULL, 0, NULL, 0) == WK_GATE_PASS);
    /* Other controls on an unbound handle are the kit's. */
    CHECK(gate(C_ECHO, 0x99, in, 1, out, 4) == WK_GATE_PASS);
    /* WK_IOCTL_LOAD: only a WK_KIT_LOAD build hands it to the kit. */
#ifdef WK_KIT_LOAD
    CHECK(gate(WK_IOCTL_LOAD, 0x99, NULL, 0, NULL, 0) == WK_GATE_PASS);
    printf("vmm_gate_test (WK_KIT_LOAD): WK_IOCTL_LOAD handed to the kit\n");
#else
    CHECK(gate(WK_IOCTL_LOAD, 0x99, NULL, 0, NULL, 0) == 50);
    printf("vmm_gate_test (release): WK_IOCTL_LOAD refused as unknown\n");
#endif

    /* The status table. */
    {
        static const struct { NTSTATUS s; ULONG e; } table[] = {
            { STATUS_INVALID_PARAMETER, 87 }, { STATUS_INVALID_DEVICE_REQUEST, 1 }, { STATUS_NOT_IMPLEMENTED, 1 },
            { STATUS_BUFFER_TOO_SMALL, 122 }, { STATUS_NOT_SUPPORTED, 50 }, { STATUS_ACCESS_DENIED, 5 },
            { STATUS_NO_SUCH_DEVICE, 55 }, { STATUS_DEVICE_DOES_NOT_EXIST, 55 }, { STATUS_OBJECT_NAME_NOT_FOUND, 2 },
            { STATUS_DEVICE_NOT_READY, 21 }, { STATUS_INSUFFICIENT_RESOURCES, 8 }, { STATUS_CANCELLED, 995 },
            { STATUS_DEVICE_BUSY, 170 }, { STATUS_SHARING_VIOLATION, 32 }, { (NTSTATUS)0xC0000999L, 31 },
        };
        for (i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
            outdStatus = table[i].s;
            CHECK(gate(C_OUTD, 0x20, NULL, 0, out, 4) == table[i].e);
        }
        outdStatus = STATUS_SUCCESS;
    }

    /* A control that is not completed: cancelled once at 30 seconds. */
    cancels = 0;
    {
        ULONG start = clockMs;
        CHECK(gate(C_HOLD, 0x20, in, 1, out, 4) == 995 && cancels == 1 && lastReturned == 0);
        CHECK(clockMs - start >= 30000 && clockMs - start < 31000);
    }
    /* A completion before the timeout: its own status. */
    completeAtMs = (int)clockMs + 10000;
    completeWith = STATUS_SUCCESS;
    waitHook = hookComplete;
    CHECK(gate(C_HOLD, 0x20, in, 1, out, 4) == 0 && cancels == 1);
    /* A cancel that does not take (no cancel routine), the completion after
     * it: the driver's own status, not ERROR_OPERATION_ABORTED. */
    completeAtMs = (int)clockMs + 35000;
    CHECK(gate(C_HOLDNC, 0x20, in, 1, out, 4) == 0);
    waitHook = NULL;

    /* Eight at once; the ninth refused before anything is sent. */
    CHECK(openAs(0x500, "GATE0", 0) == 0);
    hookStep = 0;
    waitHook = hookNest;
    CHECK(gate(C_HOLD, 0x500, NULL, 0, out, 4) == 0);
    waitHook = NULL;
    CHECK(hookStep == 8 && ninth == 170 && ninthKs == 170);
    for (i = 1; i < 8; ++i) CHECK(nestedResults[i] == 0);

    /* Closes. DIOC_CLOSEHANDLE sends CLEANUP at once, cancelling the pending
     * control, and CLOSE once that control has ended. */
    CHECK(openAs(0x30, "GATE0", 0) == 0);
    cleanups = closes = 0;
    hookDevice = 0x30;
    hookStep = 0;
    waitHook = hookCloseAfterHold;
    CHECK(gate(C_HOLD, 0x30, in, 1, out, 4) == 995);
    waitHook = NULL;
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    CHECK(gate(C_ECHO, 0x30, in, 1, out, 4) == WK_GATE_PASS);  /* unbound */

    /* The process object's test (section 3.7): type 5 and an exit code that
     * is not STILL_ACTIVE, in a present page of the shared arena, both
     * doublewords in that page; nothing read where the address fails. */
    modelObject(0x364, 5, 0x103);
    CHECK(!objectEnding(0x81605364) && modelReads == 2);
    modelObject(0x364, 5, 0);
    CHECK(objectEnding(0x81605364) && !modelStray);
    modelObject(0x364, 5, 1);
    CHECK(objectEnding(0x81605364));
    modelObject(0x364, 6, 0);
    CHECK(!objectEnding(0x81605364));
    modelObject(0x364, 5, 0);
    modelPresent = FALSE;
    CHECK(!objectEnding(0x81605364) && modelReads == 0);
    modelObject(0x366, 5, 0);
    CHECK(!objectEnding(0x81605366) && modelReads == 0);   /* unaligned */
    modelObject(0xFEC, 5, 0);
    CHECK(objectEnding(0x81605FEC) && !modelStray);        /* the exit code the page's last doubleword */
    modelObject(0xFF0, 5, 0);
    CHECK(!objectEnding(0x81605FF0) && modelReads == 0);   /* the exit code in the next page */
    modelObject(0x364, 5, 0);
    modelAnyPage = TRUE;
    CHECK(!objectEnding(0x7FFFF364) && !objectEnding(0xC0000364) && !objectEnding(0) && modelReads == 0);
    modelAnyPage = FALSE;
    modelObject(0, 5, 0);
    CHECK(objectEnding(0x81605000));

    /* A process that ends while its control is held (section 3.7): Windows
     * 95 sends no DIOC_CLOSEHANDLE until the control returns, so its
     * handles are closed when the platform says it has begun to end. The
     * driver ends the hold at CLEANUP, long before the 30 s cancel; the
     * other process's handle on the same link, its own hDevice, stays bound. */
    CHECK(openAs(0x61, "GATE0", 0) == 0);
    gateProcess = PROCESS2;
    CHECK(openAs(0x60, "GATE0", 0) == 0 && openAs(0x62, "GATE0", 0) == 0);
    cleanups = closes = cancels = 0;
    endingProcess = PROCESS2;
    endingAtMs = clockMs + 2100;
    {
        ULONG start = clockMs;
        CHECK(gate(C_HOLD, 0x60, in, 1, out, 4) == 995 && lastReturned == 0);
        /* Ended by the first poll after the notice: within 250 ms. */
        CHECK(clockMs - start >= 2100 && clockMs - start <= 2100 + 250 + 50);
    }
    CHECK(cancels == 0 && cleanups == 2);
    passes(10);
    CHECK(closes == 2);
    CHECK(gate(C_ECHO, 0x62, in, 1, out, 4) == WK_GATE_PASS);  /* unbound */
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS2, 0x60) == WK_GATE_PASS && dioc(WK_DIOC_CLOSE, PROCESS2, 0x62) == WK_GATE_PASS);
    passes(10);
    CHECK(cleanups == 2 && closes == 2);                      /* the late notices close nothing again */
    gateProcess = PROCESS;
    CHECK(gate(C_ECHO, 0x61, in, 1, out, 4) == 0);
    /* Another process's end leaves this process's control alone. */
    completeAtMs = (int)clockMs + 5000;
    completeWith = STATUS_SUCCESS;
    endingAtMs = clockMs;
    waitHook = hookComplete;
    CHECK(gate(C_HOLD, 0x61, in, 1, out, 4) == 0 && cleanups == 2 && cancels == 0);
    waitHook = NULL;
    /* A driver that keeps the hold at CLEANUP: the cancel at 30 s stays. */
    gateProcess = PROCESS2;
    CHECK(openAs(0x63, "GATE0", 0) == 0);
    cleanupKeeps = 1;
    endingAtMs = clockMs + 2000;
    {
        ULONG start = clockMs;
        CHECK(gate(C_HOLD, 0x63, in, 1, out, 4) == 995);
        CHECK(clockMs - start >= 30000 && clockMs - start < 31000);
    }
    CHECK(cleanups == 3 && cancels == 1);
    cleanupKeeps = 0;
    endingProcess = 0;
    passes(10);
    CHECK(closes == 3);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS2, 0x63) == WK_GATE_PASS);
    gateProcess = PROCESS;
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x61) == WK_GATE_PASS);
    passes(10);
    CHECK(cleanups == 4 && closes == 4);
    /* The control's exit poll sees the same process with a CREATE pending.
     * Completion of the successful CREATE must dispose of the opening slot. */
    gateProcess = PROCESS2;
    CHECK(openAs(0x65, "GATE0", 0) == 0);
    cleanups = closes = 0;
    hookStep = 0;
    waitHook = hookEndDuringCreate;
    CHECK(gate(C_HOLD, 0x65, in, 1, out, 4) == 995);
    waitHook = NULL;
    endingProcess = 0;
    passes(10);
    CHECK(hookStep == 2 && !pendingCreate);
    CHECK(cleanups == 2);
    CHECK(closes == 2);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS2, 0x64) == WK_GATE_PASS);
    gateProcess = PROCESS;
    /* WK_GATE_CLOSE then DIOC_CLOSEHANDLE: closed once. */
    CHECK(openAs(0x31, "GATE0", 0) == 0);
    cleanups = closes = 0;
    CHECK(gate(WK_GATE_CLOSE, 0x31, NULL, 0, NULL, 0) == 0);
    CHECK(gate(WK_GATE_CLOSE, 0x31, NULL, 0, NULL, 0) == 6);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x31) == WK_GATE_PASS);
    passes(10);
    CHECK(cleanups == 1 && closes == 1 && seenCleanupMode == UserMode && seenCloseMode == UserMode);
    /* A close during an open: the open closes what it opened. */
    cleanups = closes = 0;
    hookDevice = 0x32;
    hookTurn = 0;
    waitHook = hookCloseHandle;
    CHECK(openAs(0x32, "GATE0", 0) == 6);
    waitHook = NULL;
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    /* A close while the open's last count write blocks: the open answers
     * ERROR_INVALID_HANDLE and what it opened is closed, its slot freed. */
    cleanups = closes = 0;
    hookDevice = 0x36;
    lockHookAfter = 3;
    lockHook = hookCloseNow;
    CHECK(openAs(0x36, "GATE0", 0) == 6);
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    CHECK(openAs(0x36, "GATE0", 0) == 0);
    dioc(WK_DIOC_CLOSE, PROCESS, 0x36);
    passes(10);
    /* A close while a control's page lock blocks: the control keeps its own
     * reference and ends, CLEANUP and CLOSE follow. */
    CHECK(openAs(0x35, "GATE0", 0) == 0);
    cleanups = closes = 0;
    hookDevice = 0x35;
    lockHook = hookCloseNow;
    CHECK(gate(C_ECHO, 0x35, in, 1, out, 4) == 0 && lastReturned == 2);
    CHECK(cleanupsAtHook == 1 && closesAtHook == 0);   /* the control's reference held the file */
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    CHECK(gate(C_ECHO, 0x35, in, 1, out, 4) == WK_GATE_PASS);
    /* A close with no memory left: the close thread, made with the first
     * open, sends both from the IRPs reserved at the open, with no further
     * call into the gateway. */
    CHECK(openAs(0x33, "GATE0", 0) == 0);
    cleanups = closes = 0;
    poolFailAll = 1;
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x33) == WK_GATE_PASS);
    passes(10);
    poolFailAll = 0;
    CHECK(cleanups == 1 && closes == 1);

    /* DIOC_OPEN of a bound pair: the binding closed, the pair refused for the
     * session, a later DIOC_CLOSEHANDLE not clearing that. */
    CHECK(openAs(0x40, "GATE0", 0) == 0);
    cleanups = closes = 0;
    CHECK(dioc(WK_DIOC_OPEN, PROCESS, 0x40) == WK_GATE_PASS);
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    CHECK(gate(C_ECHO, 0x40, in, 1, out, 4) == WK_GATE_PASS);
    CHECK(openAs(0x40, "GATE0", 0) == 50);
    CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x40) == WK_GATE_PASS);
    CHECK(openAs(0x40, "GATE0", 0) == 50);
    CHECK(dioc(WK_DIOC_OPEN, PROCESS, 0x41) == WK_GATE_PASS);  /* not bound: nothing */
    CHECK(openAs(0x41, "GATE0", 0) == 0);

    /* Deleted device: later controls refused, the close still sent. */
    CHECK(openAs(0x42, "GATE1", 0) == 0);
    WkIoExtra(deviceB)->Deleted = TRUE;
    controls = 0;
    CHECK(gate(C_ECHO, 0x42, in, 1, out, 4) == 55 && controls == 0);
    cleanups = closes = 0;
    CHECK(gate(WK_GATE_CLOSE, 0x42, NULL, 0, NULL, 0) == 0);
    passes(10);
    CHECK(cleanups == 1 && closes == 1);
    WkIoExtra(deviceB)->Deleted = FALSE;

    /* The gateway's lists and the removal. */
    {
        static UCHAR list[1024];
        WK_GATE_INTERFACES_REQUEST q;
        WK_GATE_NODES_REPLY *reply = (WK_GATE_NODES_REPLY *)list;
        ULONG configRet = 7;
        memset(&q, 0, sizeof(q));
        layOut(&q, sizeof(q), R_PRESENT);
        layOut(list, sizeof(list), R_PRESENT | R_WRITE);
        layOut(&configRet, sizeof(configRet), R_PRESENT | R_WRITE);
        memset(list, '.', sizeof(list));
        CHECK(gate(WK_GATE_INTERFACES, 0x99, &q, sizeof(q), list, 10) == 234 && lastReturned == sizeof(ifaceList) &&
              list[0] == '.');
        CHECK(gate(WK_GATE_INTERFACES, 0x99, &q, sizeof(q), list, sizeof(list)) == 0 &&
              !memcmp(list, ifaceList, sizeof(ifaceList)));
        CHECK(gate(WK_GATE_NODES, 0x99, NULL, 0, list, sizeof(WK_GATE_NODES_REPLY)) == 234 && reply->Count == 2 &&
              reply->Needed == sizeof(WK_GATE_NODES_REPLY) + 2 * sizeof(WK_GATE_NODE));
        CHECK(gate(WK_GATE_NODES, 0x99, NULL, 0, list, sizeof(list)) == 0 && reply->Count == 2 &&
              ((WK_GATE_NODE *)(reply + 1))[1].Flags == WK_GATE_NODE_REMOVABLE);
        strcpy((char *)list, "RDCUSB\\VID_0627&PID_0001\\1");
        layOut(list, sizeof(list), R_PRESENT | R_WRITE);
        removeAnswer = 0;
        CHECK(gate(WK_GATE_REMOVE, 0x99, list, (ULONG)strlen((char *)list) + 1, &configRet, 4) == 0 && configRet == 0);
        removeAnswer = 0x17;
        CHECK(gate(WK_GATE_REMOVE, 0x99, list, (ULONG)strlen((char *)list) + 1, &configRet, 4) == 5 && configRet == 0x17);
        removeAnswer = 0x13;
        CHECK(gate(WK_GATE_REMOVE, 0x99, list, (ULONG)strlen((char *)list) + 1, NULL, 0) == 31);
        strcpy((char *)list, "ROOT\\SYSTEM\\0000");
        CHECK(gate(WK_GATE_REMOVE, 0x99, list, (ULONG)strlen((char *)list) + 1, &configRet, 4) == 2 && removeCalls == 3);
    }

#ifdef WK_GATE_VIDEO_TEST
    testVideo();
#else
    {
        WK_GATE_VIDEO_INFO reply;
        layOut(&reply, sizeof(reply), R_PRESENT | R_WRITE);
        CHECK(gate(WK_GATE_VIDEO_VERSION, 1, NULL, 0, &reply, sizeof(reply)) == 50);
        CHECK(!lastReturned);
    }
#endif

    /* 64 slots: the 65th refused; a slot whose file the driver still holds
     * stays counted after its close until its CLOSE. */
    {
        ULONG n;
        retainNext = 1;
        CHECK(openAs(0x2000, "GATE0", 0) == 0 && retained);
        for (n = 0; n < 64 && openAs(0x3000 + n, "GATE0", 0) == 0; ++n) ;
        CHECK(n < 64 && openAs(0x3100, "GATE0", 0) == 4);
        cleanups = closes = 0;
        CHECK(dioc(WK_DIOC_CLOSE, PROCESS, 0x2000) == WK_GATE_PASS);
        passes(20);
        CHECK(cleanups == 1 && closes == 0);            /* CLEANUP at the close, CLOSE not yet */
        CHECK(openAs(0x3100, "GATE0", 0) == 4);         /* still counted */
        WkObjectDereference(retained);                  /* the driver lets go: CLOSE, the slot free */
        retained = NULL;
        passes(10);
        CHECK(closes == 1);
        CHECK(openAs(0x3100, "GATE0", 0) == 0);
        CHECK(openAs(0x3101, "GATE0", 0) == 4);
        for (i = 0; i < n; ++i) dioc(WK_DIOC_CLOSE, PROCESS, 0x3000 + i);
        dioc(WK_DIOC_CLOSE, PROCESS, 0x3100);
        passes(20);
        CHECK(openAs(0x3102, "GATE0", 0) == 0);
        dioc(WK_DIOC_CLOSE, PROCESS, 0x3102);
        passes(20);
    }

    snapshotCases();
    streamCases();
    relativeCases(driver);
    ksControlCases(deviceA);
    systemParentCase();

    /* 64 doubtful pairs: every open refused for the session. */
    for (i = 0; i < 64; ++i) {
        if (openAs(0x6000 + i, "GATE0", 0) == 0) dioc(WK_DIOC_OPEN, PROCESS, 0x6000 + i);
        passes(4);
    }
    CHECK(openAs(0x7000, "GATE0", 0) == 50);

    printf("vmm_gate_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
