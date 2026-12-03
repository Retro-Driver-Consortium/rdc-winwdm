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
PVOID WkLoaderLookup(const char *module, const char *name) { (void)module; (void)name; return NULL; }
#include "vxd_vmm.h"
#include "protocol.h"
#include "wk_gate.h"
#ifdef WK_GATE_VIDEO_TEST
#include <ks.h>
#include <ksmedia.h>
#endif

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
BOOLEAN WkPlatFileWorkerOffered(VOID) { return FALSE; }
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID)) { (void)serve; return FALSE; }
VOID WkPlatFileWorkerWake(VOID) { }
ULONG WkPlatFileCall(WK_FILE_CALL *c) { c->Eax = 2; return 1; }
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
VOID NTAPI WvIoFreeMdl(PMDL mdl) { WkPoolFree(mdl); }
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { mdl->MappedSystemVa = mdl->StartVa; }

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
static KPROCESSOR_MODE seenMode, seenCreateMode, seenCleanupMode = 9, seenCloseMode = 9;
static ACCESS_MASK seenAccess;
static ULONG seenOptions, seenShare, seenIn, seenOut, seenCode;
static char seenName[80];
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
/* Completes a held control as the driver would from its DPC. */
static void completeHeld(int i, NTSTATUS status, ULONG_PTR information)
{
    PIRP irp = held[i];
    IoSetCancelRoutine(irp, NULL);
    unhold(irp);
    finish(irp, status, information);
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
        seenAccess = security->DesiredAccess;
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
static ULONG ninth = 0xFFFFFFFF, nestedResults[8];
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
        ninth = gate(C_ECHO, 0x500, NULL, 0, nestedOut[0], 4);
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
        CHECK(openAs(++d, longName, 0) == 2);             /* 320 characters: looked up */
    }
    memset(&openRequest, 'A', sizeof(openRequest));
    CHECK(gate(WK_GATE_OPEN, ++d, &openRequest, 12, NULL, 0) == 87);   /* no NUL */
    CHECK(creates == 0);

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
    CHECK(hookStep == 8 && ninth == 170);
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
        static const ULONG codes[] = {
            WK_GATE_VIDEO_VERSION, WK_GATE_VIDEO_OPEN_FILTER, WK_GATE_VIDEO_OPEN_PIN,
            WK_GATE_VIDEO_PROPERTY, WK_GATE_VIDEO_SUBMIT, WK_GATE_VIDEO_WAIT,
            WK_GATE_VIDEO_DRAIN, WK_GATE_VIDEO_CANCEL, WK_GATE_VIDEO_RELEASE
        };
        WK_GATE_VIDEO_INFO reply;
        ULONG i;
        memset(&reply, 0xa5, sizeof(reply));
        layOut(&reply, sizeof(reply), R_PRESENT | R_WRITE);
        for (i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
            CHECK(gate(codes[i], 1, NULL, 0, &reply, sizeof(reply)) == 50 && !lastReturned);
        }
        CHECK(reply.Version == 0xa5a5a5a5U);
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

    /* 64 doubtful pairs: every open refused for the session. */
    for (i = 0; i < 64; ++i) {
        if (openAs(0x6000 + i, "GATE0", 0) == 0) dioc(WK_DIOC_OPEN, PROCESS, 0x6000 + i);
        passes(4);
    }
    CHECK(openAs(0x7000, "GATE0", 0) == 50);

    printf("vmm_gate_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
