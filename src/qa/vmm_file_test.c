/* Host test of the stage-2 files (src/kernel/vxd_file.c; design record 0008,
 * section 5), linked with the real scheduler, objects and I/O manager: WINWDM
 * threads on host stacks (ucontext), a stand-in platform whose file worker the
 * test runs between dispatch passes and whose IFSMgr is a table of files in
 * memory, and a model driver for the hosted-device half.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "vxd_host.h"
#include "vxd_vmm.h"

#ifdef WK_VMM_LOG_HOST_TEST
#include "vxd_plat31.h"
#include "vxd_tree31.h"
#include <sys/wait.h>
#include <unistd.h>

static int testLog, logWouldBlock, logWriteFails, logShortCount;
static int retireAtClose, retireRefused;
int WkLogRetire(void);
static ULONG irqFlags = WK_PLAT_INTERRUPT_FLAG;
static int dmaExitStep;
static char detachedDma;
#endif

ULONG WkPlat31WdmLevel(VOID) { return WK_WDM_IMPLEMENTED; }

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static LONG localBiasMinutes = 480;
static int conversionOff;
static VOID NTAPI toLocal(PLARGE_INTEGER utc, PLARGE_INTEGER local)
{
    local->QuadPart = utc->QuadPart - (LONGLONG)localBiasMinutes * 600000000;
}
PVOID WkLoaderLookup(const char *module, const char *name)
{
    CHECK(!strcmp(module, "ntoskrnl.exe") && !strcmp(name, "ExSystemTimeToLocalTime"));
    return conversionOff ? NULL : (PVOID)toLocal;
}

/* ---------------------------------------------------------- the platform */

static ULONG clockMs = 1000;
static long blocksOut;

ULONG WkPlatMilliseconds(VOID) { return clockMs; }
ULONGLONG WkPlatBootSystemTime(VOID) { return 125000000000000000ULL; }
VOID WkPlatRequestPass(VOID) { }
VOID WkPlatArmTimer(ULONG ms) { (void)ms; }
ULONG WkPlatDisable(VOID)
{
#ifdef WK_VMM_LOG_HOST_TEST
    if (testLog) {
        ULONG token = irqFlags;
        irqFlags = 0;
        return token;
    }
#endif
    return 0;
}
ULONG WkPlatTickCount(BOOLEAN *armed) { *armed = FALSE; return 0; }
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
    (void)token;
    (void)clockAdvanced;
    return FALSE;
}
/* The Windows 95 platform: vxd_file.c's image reads never reach the Windows
 * 3.x tree's (record 0009, section 3.5), whose stand-ins count any call. */
static int tree31Calls;
ULONG WkPlatKind(VOID) { return 1; /* WK_PLATFORM_95 */ }
ULONG WkTree31ImageOpen(PCSTR path) { (void)path; ++tree31Calls; return 0; }
ULONG WkTree31ImageSize(ULONG handle) { (void)handle; ++tree31Calls; return 0; }
ULONG WkTree31ImageRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes) { (void)handle; (void)position; (void)buffer; (void)bytes; ++tree31Calls; return 0; }
VOID WkTree31ImageClose(ULONG handle) { (void)handle; ++tree31Calls; }
VOID WkPlatRestore(ULONG token)
{
#ifdef WK_VMM_LOG_HOST_TEST
    if (testLog) irqFlags = token;
#endif
    (void)token;
}
static char lastLog[160];
VOID WkPlatDebug(PCSTR text)
{
#ifdef WK_VMM_LOG_HOST_TEST
    if (testLog) WkLogWrite(text);
#endif
    strncpy(lastLog, text, sizeof(lastLog) - 1);
}
#ifdef WK_QA_LOG_PORT
static char lastPort[160];
VOID WkPlatDebugPort(PCSTR text)
{
    if (text) strncpy(lastPort, text, sizeof(lastPort) - 1);
}
VOID WkPlatDebugPair(PCSTR portText, PCSTR ringText)
{
    if (ringText) WkPlatDebug(ringText);
    WkPlatDebugPort(portText);
}
#endif
VOID WkRegCloseKey(ULONG_PTR value) { (void)value; }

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
static ULONG_PTR vmmThread = 1;
ULONG_PTR WkPlatCurrentThread(VOID) { return vmmThread; }
VOID WkPlatContextLimits(PVOID p, ULONG_PTR *low, ULONG_PTR *high)
{
    CONTEXT_ *c = p;
    *low = c ? (ULONG_PTR)c->stack : 0;
    *high = c && c->stack ? *low + c->uc.uc_stack.ss_size : 0;
}
VOID WkPlatFreeContext(PVOID p) { CONTEXT_ *c = p; if (!c) return; free(c->stack); free(c); }
VOID WkPlatSwitch(PVOID from, PVOID to) { swapcontext(&((CONTEXT_ *)from)->uc, &((CONTEXT_ *)to)->uc); }

/* poolCountdown n > 0: the n-th allocation from now fails. */
static int poolCountdown;
/* What a driver does with a direct request's MDL (jobHostedDirect). */
enum { MDL_LEFT, MDL_FREED, MDL_REPLACED, MDL_CHAINED, MDL_KEPT };
static int mdlUse;
static PMDL driverMdl;
/* How it ends the read then. */
enum { READ_AT_ONCE, READ_FAILED, READ_PENDED, READ_PENDED_FAILED, READ_CANCELLED, READ_ENDINGS };
static int readEnding;
static void *poolReuse;                 /* a block freed, to be given out again */
static int poolKeep;                    /* the next free keeps its block for that */
static WK_POOL_OWNED *poolWatched;
VOID WkPoolOwn(WK_POOL_OWNED *owned, PVOID block)
{
    owned->Block = block;
    owned->Next = poolWatched;
    poolWatched = owned;
}
BOOLEAN WkPoolDisown(WK_POOL_OWNED *owned)
{
    CHECK(poolWatched == owned);
    poolWatched = owned->Next;
    return owned->Block != NULL;
}
PVOID WkPoolAllocate(SIZE_T n)
{
    if (poolCountdown > 0 && !--poolCountdown) return NULL;
    ++blocksOut;
    if (poolReuse) { void *p = poolReuse; poolReuse = NULL; memset(p, 0, n); return p; }
    return calloc(1, n);
}
VOID WkPoolFree(PVOID p)
{
    WK_POOL_OWNED *o;
    if (!p) return;
    for (o = poolWatched; o; o = o->Next) if (o->Block == p) o->Block = NULL;
    --blocksOut;
    if (poolKeep) { poolKeep = 0; poolReuse = p; } else free(p);
}
/* The model driver's use of the MDL of the request it completes. */
static void useMdl(PIRP irp)
{
    PMDL mine = irp->MdlAddress;
    if (!mine || !mdlUse) return;
    if (mdlUse == MDL_FREED) {          /* and taken out */
        WvIoFreeMdl(mine);
        irp->MdlAddress = NULL;
    } else if (mdlUse == MDL_KEPT) {    /* taken out, to be freed after the read */
        driverMdl = mine;
        irp->MdlAddress = NULL;
    } else if (mdlUse == MDL_REPLACED) {   /* freed, and its own at the same address */
        poolKeep = 1;
        WvIoFreeMdl(mine);
        driverMdl = WvIoAllocateMdl(mine, 1, FALSE, FALSE, NULL);
        CHECK(driverMdl == mine);
        irp->MdlAddress = driverMdl;
    } else {                            /* one of its own behind the request's */
        driverMdl = WvIoAllocateMdl(irp, 1, FALSE, FALSE, NULL);
        mine->Next = driverMdl;
    }
}

static int locked, lockFail;
static ULONG lockBytes, unlockBytes;
BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty)
{
    (void)address; (void)dirty;
    if (lockFail) return FALSE;
    lockBytes = bytes;
    ++locked;
    return TRUE;
}
VOID WkPlatUnlockPages(PVOID address, ULONG bytes) { (void)address; unlockBytes = bytes; --locked; }

PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL mdl = WkPoolAllocate(sizeof(MDL));
    (void)charge; (void)secondary; (void)irp;
    mdl->StartVa = address;
    mdl->ByteCount = length;
    return mdl;
}
VOID NTAPI WvIoFreeMdl(PMDL mdl) { WkPoolFree(mdl); }
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl) { mdl->MappedSystemVa = mdl->StartVa; }
VOID NTAPI wkMmUnlockPages(PMDL mdl) { (void)mdl; }
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write) { (void)mdl; (void)write; return FALSE; }
VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type) { (void)pdo; (void)type; }

PCSTR WkPlatWindowsDirectory(VOID) { return "C:\\WINDOWS\\"; }
const char *WkWindowsDirectory(void) { return "C:\\WINDOWS\\"; }

/* The worker: offered at Init_Complete, made at Kernel32_Initialized; the
 * test runs serve between passes, unless it is held. */
static int workerOffer = 1, workerCreate = 1, workerStarts, wakes, workerHeld, serveInCreate;
static VOID (*serveFn)(VOID);
static int workerChanges;
VOID WkPnpFileWorkerChanged(VOID) { ++workerChanges; }
static BOOLEAN shutdownModel;
BOOLEAN WkPnpShutdownBegun(VOID) { return shutdownModel; }
BOOLEAN WkPlatFileWorkerOffered(VOID) { return workerOffer ? TRUE : FALSE; }
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID))
{
    ++workerStarts;
    if (!workerCreate) return FALSE;
    serveFn = serve;
    if (serveInCreate) serve();            /* the thread's first run before the create returns */
    return TRUE;
}
VOID WkPlatFileWorkerWake(VOID) {
    if (vmmThread != 1) {
        CHECK(!"a foreign thread waits for the worker");
        exit(1);
    }
    ++wakes; }
static void runWorker(void)
{
    if (serveFn && !workerHeld) {
        WK_FILE_WORKER_STATUS before = WkFileWorkerStatus();
        int changes = workerChanges;
        serveFn();
        CHECK(WkFileWorkerStatus() == WK_FILE_WORKER_READY);
        CHECK(workerChanges == changes + (before != WK_FILE_WORKER_READY));
    }
}

/* The semaphore of a blocked caller. While it blocks, the VMM runs the
 * other threads: one step of them at a time, until one leaves a token. */
static int callerTokens, callerWaits;
static void (*othersRun)(void);
ULONG WkPlatSemaphoreCreate(VOID) { return 7; }
VOID WkPlatSemaphoreDestroy(ULONG s) { (void)s; }
VOID WkPlatSemaphoreSignal(ULONG s) { CHECK(s == 7); ++callerTokens; }
VOID WkPlatSemaphoreWait(ULONG s)
{
    int step;
    CHECK(s == 7);
    ++callerWaits;
    for (step = 0; !callerTokens && step < 50; ++step) if (othersRun) othersRun();
    CHECK(callerTokens == 1);                          /* a wait no one ends, or one woken twice */
    if (callerTokens) --callerTokens;
}

static void (*duringNative)(void);
static LONG nativeProbe(PVOID context)
{
    CHECK(!WkSchedInThread());
    ++*(int *)context;
    {
        /* Such a call is taken for one that waits for a lock after a second. */
        ULONG began = clockMs;
        CHECK(!WkFileNativeHeld());
        clockMs += 999;
        CHECK(WkFileNativeHeld() == FALSE);
        clockMs += 1;
        CHECK(WkFileNativeHeld() == WkFileNativeBusy());
        clockMs = began;
    }
    if (duringNative) {
        void (*run)(void) = duringNative;
        duringNative = NULL;
        run();
    }
    return 167;
}

static void jobNativeTooEarly(void)
{
    int count = 0, previousWakes = wakes;
    LONG result = 123;
    CHECK(!WkFileCallNative(nativeProbe, &count, &result));
    CHECK(count == 0 && result == 123 && wakes == previousWakes);
}

static void jobNative(void)
{
    int count = 0;
    LONG result = 0;
    CHECK(WkFileCallNative(nativeProbe, &count, &result));
    CHECK(count == 1 && result == 167);
}

/* A service that can wait on the registry's mutex (record 0021, section 3.5). */
static int eventProbes, eventRefused;
static void jobFromEvent(void)
{
    LONG result = 0;
    if (WkFileCallFromEvent(nativeProbe, &eventProbes, &result)) CHECK(result == 167);
    else ++eventRefused;
}

/* Another VMM thread, while the hosted one is blocked in a VMM service: it
 * finds the pass and the thread set and calls the service directly. */
static int foreignRuns;
static void jobForeign(void)
{
    LONG result = 0;
    int count = 0, before = wakes;
    ++foreignRuns;
    CHECK(WkSchedInEventPass() == (foreignRuns == 2));
    vmmThread = 2;
    CHECK(WkSchedInPass() && WkSchedInThread() && !WkSchedCallerHosted());
    CHECK(!WkSchedInEventPass());
    CHECK(!WkFileCallFromEvent(nativeProbe, &count, &result));
    CHECK(!WkFileCallNative(nativeProbe, &count, &result));
    vmmThread = 1;
    WkFpuDepth = 1;                                    /* a thread with a pair open may not wait */
    CHECK(!WkFileCallFromEvent(nativeProbe, &count, &result) && !WkFileCallNative(nativeProbe, &count, &result));
    WkFpuDepth = 0;
    CHECK(count == 0 && wakes == before);
}

/* IFSMgr: files in memory, INT 21h's errors. */
#define MAXFILES 32
#define MAXOPEN 16
typedef struct { char Name[260]; unsigned char Data[8192]; ULONG Size, Attributes; int Used; } MEMFILE;
typedef struct { int File; ULONG Mode; int Used; } MEMOPEN;
static MEMFILE files[MAXFILES];
static MEMOPEN opens[MAXOPEN];
static ULONG lastMode, lastAction, lastOpened, calls, closes;
static char lastPath[260];

/* IFSMgr's ring-0 handle is the address of its own handle structure, a
 * value with a high word (design record 0021, section 8): the stand-in's
 * handles have one too, so that a handle cut to its low word names no open
 * file. */
#define HANDLE_HIGH 0xC1F30000UL
static ULONG handleOf(int h) { return HANDLE_HIGH | (ULONG)(h + 5); }
static int openOf(ULONG handle)
{
    int h = (int)(handle & 0xFFFF) - 5;
    if ((handle & 0xFFFF0000UL) != HANDLE_HIGH || h < 0 || h >= MAXOPEN || !opens[h].Used) return -1;
    return h;
}

static int findFile(const char *name)
{
    int i;
    for (i = 0; i < MAXFILES; ++i) if (files[i].Used && !strcasecmp(files[i].Name, name)) return i;
    return -1;
}
static int addFile(const char *name, const char *data)
{
    int i;
    for (i = 0; i < MAXFILES && files[i].Used; ++i) ;
    memset(&files[i], 0, sizeof(files[i]));
    files[i].Used = 1;
    strcpy(files[i].Name, name);
    files[i].Size = (ULONG)strlen(data);
    memcpy(files[i].Data, data, files[i].Size);
    return i;
}
static WK_FILE_CALL attributeCalls[16];
static ULONG attributeCount, deletedFiles, attributeError;
static ULONG sizeError, readLength, moveLimit;
static BOOLEAN writeNone;
static ULONG overReport;                   /* added to the EAX of a read or write */
/* Record 0186: the drive's sector size (INT 21h function 36h), a failure of
 * it, the zero-count writes IFSMgr was given (it sets the size to the
 * position, as INT 21h 40h does), and the drive IOCTLs. */
static ULONG sectorBytes = 512, spaceError, spaceCalls, zeroCountWrites;
static ULONG dosCalls, dosRemovable = 1, dosAttributes, dosError, lastDosDrive;
static char dosFunctions[16];
static ULONG dosRemoteError;               /* a failure of 4409h alone */
/* The order of the drive and IFSMgr calls, one letter each: m the medium
 * IOCTL, r the remote one, s the free space, o an open, z a size query,
 * a an attribute or time set. */
static char trace[64];
static void traced(char what)
{
    size_t n = strlen(trace);
    if (n + 1 < sizeof(trace)) { trace[n] = what; trace[n + 1] = 0; }
}
/* INT 21h's sharing modes: whether an open's deny bits refuse an access. */
static int denies(ULONG mode, ULONG other)
{
    int reads = (other & 3) != 1, writes = (other & 3) != 0;
    switch (mode & 0x70) {
    case 0x10: return 1;
    case 0x20: return writes;
    case 0x30: return reads;
    default: return 0;
    }
}
static ULONG fail(WK_FILE_CALL *c, ULONG error) { c->Eax = error; return 1; }
ULONG WkPlatDosCall(WK_DOS_CALL *c)
{
    CHECK(!WkSchedInThread() && WkIrql == PASSIVE_LEVEL);   /* the worker's only */
    if (c->Eax == 0x3600) {
        ++spaceCalls;
        traced('s');
        CHECK(c->Edx == 3);
        c->Eax = spaceError ? 0xFFFF : 1;    /* no carry with either answer */
        c->Ecx = sectorBytes;
        return 0;
    }
    if (dosCalls < sizeof(dosFunctions)) dosFunctions[dosCalls] = (char)(c->Eax & 0xFF);
    ++dosCalls;
    lastDosDrive = c->Ebx & 0xFF;
    CHECK(c->Eax == 0x4408 || c->Eax == 0x4409);
    traced(c->Eax == 0x4408 ? 'm' : 'r');
    if (dosError) { c->Eax = dosError; return 1; }
    if (c->Eax == 0x4409 && dosRemoteError) { c->Eax = dosRemoteError; return 1; }
    if (c->Eax == 0x4408) c->Eax = dosRemovable;
    else c->Edx = dosAttributes;
    return 0;
}

static void (*duringFile)(void);
ULONG WkPlatFileCall(WK_FILE_CALL *c)
{
    ++calls;
    if (duringFile) {
        void (*run)(void) = duringFile;
        duringFile = NULL;
        run();
    }
#ifdef WK_VMM_LOG_HOST_TEST
    if (testLog) {
        CHECK(irqFlags == WK_PLAT_INTERRUPT_FLAG);
        if (logWouldBlock) {
            CHECK(!logWouldBlock); /* A real IFSMgr call would stall here. */
            return fail(c, 5);
        }
        if (logWriteFails && c->Eax == 0xD601) return fail(c, 5);
    }
#endif
    switch (c->Eax & 0xFFFF) {
    case 0xD500: {
        const char *path = (const char *)(ULONG_PTR)c->Esi;
        int f = findFile(path), h, i;
        ULONG action = c->Edx & 0xFF, given = c->Ecx;
        strcpy(lastPath, path);
        lastMode = c->Ebx;
        lastAction = c->Edx;
        traced('o');
        if (f < 0 && !(action & 0x10)) return fail(c, 2);
        if (f >= 0 && action == 0x10) return fail(c, 0x50);
        if (f >= 0 && (action & 0x02) && (files[f].Attributes & 1)) return fail(c, 5);   /* read-only: no truncation */
        for (i = 0; f >= 0 && i < MAXOPEN; ++i)
            if (opens[i].Used && opens[i].File == f && (denies(opens[i].Mode, c->Ebx) || denies(c->Ebx, opens[i].Mode)))
                return fail(c, 0x20);
        c->Ecx = 1;
        if (f < 0) { f = addFile(path, ""); files[f].Attributes = given & 0x27; c->Ecx = 2; }
        else if (action == 0x02 || action == 0x12) { files[f].Size = 0; c->Ecx = 3; }
        for (h = 0; h < MAXOPEN && opens[h].Used; ++h) ;
        opens[h].Used = 1;
        opens[h].File = f;
        opens[h].Mode = c->Ebx;
        c->Eax = lastOpened = handleOf(h);
        return 0;
    }
    case 0xD600: case 0xD601: {
        int h = openOf(c->Ebx);
        MEMFILE *f;
        ULONG n = c->Ecx;
        if (h < 0) return fail(c, 6);
        f = &files[opens[h].File];
        if ((c->Eax & 0xFFFF) == 0xD600) {
            if ((opens[h].Mode & 3) == 1) return fail(c, 5);
            readLength = n;
            if (c->Edx >= f->Size) n = 0;
            else if (n > f->Size - c->Edx) n = f->Size - c->Edx;
            if (moveLimit && n > moveLimit) n = moveLimit;      /* a short read */
            if (n) memcpy((void *)(ULONG_PTR)c->Esi, f->Data + c->Edx, n);
        } else {
            if ((opens[h].Mode & 3) == 0) return fail(c, 5);
            if (!n) {                                    /* INT 21h 40h: the size becomes the position */
                ++zeroCountWrites;
                f->Size = c->Edx;
                c->Eax = 0;
                return 0;
            }
            if (moveLimit && n > moveLimit) n = moveLimit;   /* a short write, as on a full disk */
            if (writeNone) n = 0;
            if (c->Edx + n > sizeof(f->Data)) return fail(c, 0x27);
            memcpy(f->Data + c->Edx, (void *)(ULONG_PTR)c->Esi, n);
            if (c->Edx + n > f->Size) f->Size = c->Edx + n;
        }
        /* The bytes moved are in EAX; ECX keeps the requested count, as
         * Windows 95 leaves it on a short read (design record 0072). */
        c->Eax = n + overReport;
#ifdef WK_VMM_LOG_HOST_TEST
        /* The log's writes: a short count when the case asks for one. */
        if (testLog) c->Eax = logShortCount && n ? n - 1 : n;
#endif
        return 0;
    }
    case 0xD700: {
        int h = openOf(c->Ebx);
        if (h < 0) return fail(c, 6);
        opens[h].Used = 0;
        ++closes;
#ifdef WK_VMM_LOG_HOST_TEST
        /* The uninstaller asks to retire the log while the save runs. */
        if (testLog && retireAtClose) {
            retireAtClose = 0;
            retireRefused = !WkLogRetire();
        }
#endif
        return 0;
    }
    case 0x3600:
        /* Windows 95's answer for drive C (record 0186, section 4.4). */
        return fail(c, 0xFFFF);
    case 0xD800: {
        int h = openOf(c->Ebx);
        if (h < 0) return fail(c, 6);
        traced('z');
        if (sizeError) return fail(c, sizeError);
        c->Eax = files[opens[h].File].Size;
        return 0;
    }
    case 0x4100: {
        int f = findFile((const char *)(ULONG_PTR)c->Esi), h;
        CHECK(c->Ecx == (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
        if (f < 0) return fail(c, 2);
        for (h = 0; h < MAXOPEN; ++h) CHECK(!opens[h].Used || opens[h].File != f);
        files[f].Used = 0;
        ++deletedFiles;
        return 0;
    }
#ifdef WK_VMM_LOG_HOST_TEST
    case 0x5600: {
        int f = findFile((const char *)(ULONG_PTR)c->Esi);
        const char *destination = (const char *)(ULONG_PTR)c->Edx;
        if (f < 0) return fail(c, 2);
        if (findFile(destination) >= 0) return fail(c, 5);
        strcpy(files[f].Name, destination);
        return 0;
    }
#endif
    case 0x4301: case 0x4303: case 0x4305: case 0x4307:
        traced('a');
        if (attributeCount < 16) attributeCalls[attributeCount++] = *c;
        if (attributeError) return fail(c, attributeError);
        if ((c->Eax & 0xff) == 1) {
            int f = findFile((const char *)(ULONG_PTR)c->Esi);
            if (f < 0) return fail(c, 2);
            files[f].Attributes = c->Ecx;
        }
        return 0;
    case 0x4300: {
        int f = findFile((const char *)(ULONG_PTR)c->Esi);
        if (f < 0) return fail(c, 2);
        c->Ecx = files[f].Attributes;
        return 0;
    }
    }
    return fail(c, 1);
}

/* The direct path the loader takes where there is no worker. */
static int direct;
unsigned long WkFileOpen(const char *path) { WK_FILE_CALL c = { 0xD500, 0x20, 0, 1, (ULONG_PTR)path }; ++direct; return WkPlatFileCall(&c) ? 0 : c.Eax; }
unsigned long WkFileSize(unsigned long handle) { WK_FILE_CALL c = { 0xD800, (ULONG)handle, 0, 0, 0 }; ++direct; return WkPlatFileCall(&c) ? 0 : c.Eax; }
unsigned long WkFileRead(unsigned long handle, unsigned long position, void *buffer, unsigned long bytes)
{
    WK_FILE_CALL c = { 0xD600, (ULONG)handle, (ULONG)bytes, (ULONG)position, (ULONG_PTR)buffer };
    ++direct;
    /* As vxd_plat.asm's: EAX, at most the bytes asked. */
    if (WkPlatFileCall(&c)) return 0;
    return c.Eax > bytes ? (unsigned long)bytes : (unsigned long)c.Eax;
}
void WkFileClose(unsigned long handle) { WK_FILE_CALL c = { 0xD700, (ULONG)handle, 0, 0, 0 }; ++direct; WkPlatFileCall(&c); }

/* ------------------------------------------------------------- exports */

static PVOID findIn(const WK_EXPORT *table, const char *name)
{
    for (; table->Name; ++table) if (!strcmp(table->Name, name)) return table->Address;
    return NULL;
}
static PVOID find(const char *name)
{
    PVOID p = findIn(WkFileExports, name);
    if (!p) p = findIn(WkIoExports, name);
    if (!p) p = findIn(WkSchedExports, name);
    if (!p) p = findIn(WkObjectExports, name);
    if (!p) { printf("FAIL: export %s missing\n", name); exit(1); }
    return p;
}
typedef NTSTATUS (*ZW_CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG,
    ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (*IO_CREATE)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG,
    ULONG, ULONG, PVOID, ULONG, CREATE_FILE_TYPE, PVOID, ULONG);
typedef NTSTATUS (*ZW_RW)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER, PULONG);
typedef NTSTATUS (*ZW_QUERY)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, FILE_INFORMATION_CLASS);
typedef NTSTATUS (*ZW_CLOSE)(HANDLE);
typedef NTSTATUS (*ZW_WAIT)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (*CREATE_LINK)(PUNICODE_STRING, PUNICODE_STRING);
static ZW_CREATE zwCreate;
static IO_CREATE ioCreate;
static ZW_RW zwRead, zwWrite;
static ZW_QUERY zwQuery, zwSet;
static ZW_CLOSE zwClose;
static ZW_WAIT zwWait;

static WCHAR nameBuffer[400];
static UNICODE_STRING nameString;
static OBJECT_ATTRIBUTES attributes;
static POBJECT_ATTRIBUTES named(const char *text, HANDLE root)
{
    size_t i;
    for (i = 0; text[i]; ++i) nameBuffer[i] = (WCHAR)(unsigned char)text[i];
    nameString.Buffer = nameBuffer;
    nameString.Length = (USHORT)(i * 2);
    nameString.MaximumLength = (USHORT)(i * 2);
    memset(&attributes, 0, sizeof(attributes));
    attributes.Length = sizeof(attributes);
    attributes.ObjectName = &nameString;
    attributes.RootDirectory = root;
    attributes.Attributes = OBJ_CASE_INSENSITIVE;
    return &attributes;
}
static void counted(UNICODE_STRING *s, const char *text, WCHAR *buffer)
{
    size_t i;
    for (i = 0; text[i]; ++i) buffer[i] = (WCHAR)text[i];
    s->Buffer = buffer;
    s->Length = s->MaximumLength = (USHORT)(i * 2);
}

/* Opens a file of the system's or a device's by name. */
static NTSTATUS open_(HANDLE *h, const char *name, ACCESS_MASK access, ULONG share, ULONG disposition, ULONG options,
    PIO_STATUS_BLOCK iosb)
{
    return zwCreate(h, access, named(name, NULL), iosb, NULL, 0, share, disposition, options, NULL, 0);
}

/* ------------------------------------------------------------- threads */

typedef void (*JOB)(void);
static volatile LONG jobDone;
static JOB currentJob;
static VOID jobThread(PVOID context)
{
    (void)context;
    currentJob();
    jobDone = 1;
}
/* Runs job in a WINWDM thread; passes and the worker between them. */
static void inThread(JOB job)
{
    int i;
    jobDone = 0;
    currentJob = job;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 2000 && !jobDone; ++i) { WkSchedPass(); runWorker(); }
    CHECK(jobDone);
    WkSchedPass();
}

/* A caller that pumps makes the native calls that wait, each once, and no
 * other request; not above PASSIVE_LEVEL and not in a floating-point pair. */
static int fileCalls;
static void jobFileCall(void)
{
    CHECK(!WkImageFileOpen("C:\\NONE.SYS"));
    ++fileCalls;
}
static void queueFromEvent(JOB job)
{
    int i;
    jobDone = 0;
    currentJob = job;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 5; ++i) WkSchedPassFromEvent();
    CHECK(!jobDone);
}
static void callerServeTests(void)
{
    int i, probes = eventProbes;
    KIRQL old;
    queueFromEvent(jobFileCall);
    queueFromEvent(jobFromEvent);
    queueFromEvent(jobFromEvent);
    old = WkIrql;
    WkIrql = DISPATCH_LEVEL;
    WkSchedPass();
    WkIrql = old;
    CHECK(eventProbes == probes);
    WkFpuDepth = 1;
    WkSchedPass();
    WkFpuDepth = 0;
    CHECK(eventProbes == probes);
    WkSchedPass();
    CHECK(eventProbes == probes + 2);                  /* both, once */
    CHECK(fileCalls == 0);                             /* the file request still waits */
    runWorker();
    for (i = 0; i < 20; ++i) WkSchedPassFromEvent();
    CHECK(eventProbes == probes + 2 && fileCalls == 1);
}

/* While the worker is in such a call, a caller that can block makes none
 * itself; one that only pumps does. */
static void serveWhileBusy(void)
{
    int probes = eventProbes;
    CHECK(WkFileNativeBusy() && !WkFileCallerWaiting());
    CHECK(!WkFileCallerYields());
    CHECK(WkFileCallerBegins());
    CHECK(WkFileCallerWaiting() && WkFileCallerYields() && WkFileCallerBlocks());
    WkSchedCallerServe();
    CHECK(eventProbes == probes);
    WkFileCallerEnds(TRUE);
    CHECK(!WkFileCallerWaiting());
    /* One that cannot block itself leaves nothing to the worker. */
    WkFpuDepth = 1;
    CHECK(!WkFileCallerBegins());
    WkFpuDepth = 0;
    CHECK(WkFileCallerWaiting() && !WkFileCallerYields());
    WkFileCallerEnds(FALSE);
    WkSchedCallerServe();
    CHECK(eventProbes == probes + 1);
}
static int ownRan;
static void ownNative(void)
{
    CHECK(WkFileNativeBusy() && !WkFileNativeHeld());
    clockMs += 1000;
    CHECK(WkFileNativeHeld());
    clockMs += 8999;
    CHECK(!WkFileLeaveCaller());
    clockMs += 1;                      /* 10 s: it waits for the caller */
    CHECK(WkFileLeaveCaller() == WK_FILE_LEAVE_LOCKED);
    clockMs -= 10000;
    ++ownRan;
}
static void fileHeld(void)
{
    clockMs += 29999;
    CHECK(!WkFileNativeBusy() && !WkFileLeaveCaller());
    clockMs += 1;                          /* 30 s: it waits for the caller */
    CHECK(WkFileLeaveCaller() == WK_FILE_LEAVE_LOCKED);
    clockMs -= 30000;
}
static void busyServeTests(void)
{
    int i, probes = eventProbes;
    queueFromEvent(jobFileCall);
    duringFile = fileHeld;
    runWorker();
    CHECK(!duringFile && !WkFileLeaveCaller());
    for (i = 0; i < 20; ++i) WkSchedPassFromEvent();
    CHECK(jobDone);
    WkFileOwnNative(ownNative);
    CHECK(ownRan == 1 && !WkFileNativeBusy());
    queueFromEvent(jobFromEvent);
    queueFromEvent(jobFromEvent);
    duringNative = serveWhileBusy;
    runWorker();
    CHECK(!duringNative && eventProbes == probes + 2);
    for (i = 0; i < 20; ++i) WkSchedPassFromEvent();
    CHECK(jobDone);
}

/* A caller that must wait blocks while the worker has a request or another
 * VMM thread's pass is open, until the next tick (record 0021, 3.5). */
static volatile LONG callerDone;
static int turns;
static void othersTick(void) { if (++turns == 3) WkFileTick(); }
static void othersWorker(void) { if (++turns == 3) { runWorker(); WkFileTick(); } }
/* A second caller blocks behind the first one's wake and takes its token:
 * its own count is left, and the next tick frees the first. */
static void othersSteal(void)
{
    if (++turns == 1) {
        WkFileTick();
        CHECK(callerTokens == 1);
        CHECK(WkFileBlockCaller(&callerDone) && !callerTokens);
    } else if (turns == 3) WkFileTick();
}
static void othersExit(void) { if (++turns == 3) WkFileExit(); }
static void jobBlockedPass(void)
{
    int waits = callerWaits;
    CHECK(WkSchedInPass() && WkSchedCallerThread() == WkSchedCurrentThread());
    vmmThread = 2;
    CHECK(WkSchedCurrentThread() && !WkSchedCallerThread());
    turns = 0;
    othersRun = othersTick;
    CHECK(WkFileBlockCaller(&callerDone) && callerWaits == waits + 1 && turns == 3);
    vmmThread = 1;
}
static void blockCallerTests(void)
{
    int waits = callerWaits, i, probes = eventProbes;
    KIRQL old = WkIrql;
    callerDone = 0;
    othersRun = NULL;
    WkFileTick();                                      /* no one blocked: no token */
    CHECK(!callerTokens && !WkFileBlockCaller(&callerDone));   /* nothing to block for */
    CHECK(WkFileCallerBegins() && !WkFileCallerBlocks());
    WkFileCallerEnds(TRUE);
    queueFromEvent(jobFileCall);
    CHECK(!WkFileCallerBlocks());                      /* no caller waits */
    CHECK(WkFileCallerBegins() && WkFileCallerBlocks());       /* a file request too */
    WkFileCallerEnds(TRUE);
    callerDone = 1;
    CHECK(!WkFileBlockCaller(&callerDone));
    callerDone = 0;
    WkIrql = DISPATCH_LEVEL;
    CHECK(!WkFileBlockCaller(&callerDone));
    WkIrql = old;
    WkFpuDepth = 1;
    CHECK(!WkFileBlockCaller(&callerDone));
    WkFpuDepth = 0;
    CHECK(callerWaits == waits);
    turns = 0;
    othersRun = othersSteal;
    CHECK(WkFileBlockCaller(&callerDone) && callerWaits == waits + 2 && turns == 3 && !callerTokens);
    turns = 0;
    othersRun = othersWorker;
    CHECK(WkFileBlockCaller(&callerDone));             /* the worker runs only now */
    CHECK(callerWaits == waits + 3 && turns == 3 && !WkFileBlockCaller(&callerDone));
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPass();
    CHECK(jobDone);
    inThread(jobBlockedPass);
    othersRun = NULL;
    WkFileTick();
    CHECK(callerTokens == 0);
    /* In a pass of a caller that can block, the call goes to the worker too,
     * and no pass of the caller's takes it back. */
    CHECK(WkFileCallerBegins());
    jobDone = 0;
    currentJob = jobFromEvent;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 5; ++i) WkSchedPass();
    CHECK(!jobDone && eventProbes == probes);
    turns = 0;
    othersRun = othersWorker;
    CHECK(WkFileBlockCaller(&jobDone));
    othersRun = NULL;
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPass();
    CHECK(jobDone && eventProbes == probes + 1);
    WkFileCallerEnds(TRUE);
}

/* Kernel32_Shutdown: what waits is made, nothing more is given to the worker. */
static void closeTests(void)
{
    int i, probes = eventProbes, refused = eventRefused;
    CHECK(!WkFileLeaveCaller());
    queueFromEvent(jobFromEvent);
    WkFileKernel32Shutdown();
    CHECK(eventProbes == probes + 1);                  /* made without the worker */
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPassFromEvent();
    CHECK(jobDone && eventRefused == refused);
    jobDone = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPassFromEvent();
    CHECK(jobDone && eventProbes == probes + 1 && eventRefused == refused + 1);
    /* 10 s after it a waiting caller is left, however often it is told. */
    CHECK(!WkFileLeaveCaller());
    clockMs += 9000;
    WkFileKernel32Shutdown();
    CHECK(!WkFileLeaveCaller());
    clockMs += 1000;
    CHECK(WkFileLeaveCaller());
    /* System_Exit: the last wake, and nothing blocks after it. */
    queueFromEvent(jobFileCall);
    callerDone = 0;
    turns = 0;
    othersRun = othersExit;
    CHECK(WkFileBlockCaller(&callerDone) && turns == 3);
    CHECK(WkFileLeaveCaller() && !WkFileBlockCaller(&callerDone));
    CHECK(WkFileCallerBegins() && !WkFileCallerBlocks());
    WkFileCallerEnds(TRUE);
    othersRun = NULL;
}

/* The thread an event interrupted gets its processor back while the service
 * waits: the event's pass returns with the call not made, and the worker
 * makes it. A pass a caller pumps, and any after shutdown begins, call it
 * directly (record 0021, section 3.5). */
static void eventPassTests(void)
{
    int i;
    CHECK(!WkSchedInEventPass());
    inThread(jobFromEvent);
    CHECK(eventProbes == 0 && eventRefused == 1);      /* a caller's pass */
    jobDone = 0;
    currentJob = jobFromEvent;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 20; ++i) WkSchedPassFromEvent();   /* returns: nothing blocks in it */
    CHECK(!jobDone && eventProbes == 0 && eventRefused == 1);
    runWorker();
    CHECK(eventProbes == 1);
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPassFromEvent();
    CHECK(jobDone && eventRefused == 1 && !WkSchedInEventPass());
    inThread(jobForeign);                              /* a caller's pass */
    jobDone = 0;
    currentJob = jobForeign;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPassFromEvent();
    CHECK(jobDone && foreignRuns == 2);
    currentJob = jobFromEvent;
    shutdownModel = TRUE;
    jobDone = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    for (i = 0; i < 20 && !jobDone; ++i) WkSchedPassFromEvent();
    CHECK(jobDone && eventProbes == 1 && eventRefused == 2);
    shutdownModel = FALSE;
    callerServeTests();
    busyServeTests();
    blockCallerTests();
}

/* --------------------------------------------------- files of the system's */

static void jobNoWorker(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    CHECK(open_(&h, "\\??\\C:\\A.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_NOT_SUPPORTED);
}

static void jobXpOpen(void)
{
    typedef NTSTATUS (NTAPI *OPEN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
    OPEN open = (OPEN)WkVxdXpOpenFile();
    HANDLE h = (HANDLE)1;
    IO_STATUS_BLOCK iosb;
    POBJECT_ATTRIBUTES name = named("\\??\\C:\\XPABSENT.TXT", NULL);
    ULONG before = calls;
    CHECK(open(&h, GENERIC_READ, name, &iosb, FILE_SHARE_READ, 0) ==
          STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(calls == before + 1 && lastAction == 1 && findFile("C:\\XPABSENT.TXT") < 0);
    CHECK(h == (HANDLE)1 && iosb.Status == STATUS_OBJECT_NAME_NOT_FOUND && iosb.Information == 0);
    name = named("\\??\\C:\\NEW.TXT", NULL);
    CHECK(open(&h, GENERIC_READ, name, &iosb, FILE_SHARE_READ,
                         FILE_SYNCHRONOUS_IO_NONALERT) == STATUS_SUCCESS);
    CHECK(iosb.Status == STATUS_SUCCESS && iosb.Information == FILE_OPENED);
    CHECK((lastMode & 0x70) == 0x20 && (lastMode & 3) == 0);
    CHECK(zwClose(h) == STATUS_SUCCESS);
    before = calls;
    CHECK(open(&h, GENERIC_READ, name, &iosb, FILE_SHARE_READ, FILE_DIRECTORY_FILE) ==
          STATUS_NOT_SUPPORTED);
    name->SecurityDescriptor = &iosb;
    CHECK(open(&h, GENERIC_READ, name, &iosb, FILE_SHARE_READ, 0) == STATUS_NOT_SUPPORTED);
    name->SecurityDescriptor = NULL;
    CHECK(calls == before);
    {
        KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
        CHECK(open(&h, GENERIC_READ, (POBJECT_ATTRIBUTES)1, &iosb, FILE_SHARE_READ, 0) ==
              STATUS_INVALID_DEVICE_STATE);
        WvKfLowerIrql(old);
        CHECK(calls == before);
    }
}

static void jobDispositions(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    ACCESS_MASK rw = GENERIC_READ | GENERIC_WRITE;
    CHECK(open_(&h, "\\??\\C:\\NEW.TXT", rw, 0, FILE_OPEN, 0, &iosb) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(open_(&h, "\\??\\C:\\NEW.TXT", rw, 0, FILE_CREATE, 0, &iosb) == STATUS_SUCCESS && iosb.Information == FILE_CREATED);
    CHECK(lastAction == 0x10 && (lastMode & 0x70) == 0x10 && (lastMode & 3) == 2 && (lastMode & 0x2000));
    CHECK(zwClose(h) == STATUS_SUCCESS);
    CHECK(open_(&h, "\\??\\C:\\NEW.TXT", rw, 0, FILE_CREATE, 0, &iosb) == STATUS_OBJECT_NAME_COLLISION);
    /* An overwrite of a file that is not there fails; open-if creates it. */
    CHECK(open_(&h, "\\??\\C:\\GONE.TXT", rw, 0, FILE_OVERWRITE, 0, &iosb) == STATUS_OBJECT_NAME_NOT_FOUND &&
          findFile("C:\\GONE.TXT") < 0 && iosb.Information == 0);
    CHECK(open_(&h, "\\??\\C:\\GONE.TXT", rw, 0, FILE_OPEN_IF, 0, &iosb) == STATUS_SUCCESS &&
          iosb.Information == FILE_CREATED && findFile("C:\\GONE.TXT") >= 0 && lastAction == 0x11);
    zwClose(h);
    CHECK(open_(&h, "\\DosDevices\\C:\\NEW.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS &&
          iosb.Information == FILE_OPENED && (lastMode & 0x70) == 0x20 && (lastMode & 3) == 0);
    CHECK(zwClose(h) == STATUS_SUCCESS);
    CHECK(open_(&h, "\\??\\C:\\NEW.TXT", rw, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF, 0, &iosb) == STATUS_SUCCESS &&
          iosb.Information == FILE_OPENED && (lastMode & 0x70) == 0x40);
    zwClose(h);
    CHECK(open_(&h, "\\??\\C:\\NEW.TXT", rw, 0, FILE_OVERWRITE, FILE_WRITE_THROUGH, &iosb) == STATUS_SUCCESS &&
          iosb.Information == FILE_OVERWRITTEN && lastAction == 0x02 && (lastMode & 0x4000));
    zwClose(h);
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", rw, 0, FILE_OVERWRITE_IF, 0, &iosb) == STATUS_SUCCESS && iosb.Information == FILE_CREATED);
    zwClose(h);
    /* Record 0186: FILE_DIRECTORY_FILE and FILE_OPEN_BY_FILE_ID stay refused,
     * with no IFSMgr call; FILE_DELETE_ON_CLOSE needs DELETE as given. */
    calls = 0;
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", rw, 0, FILE_OPEN, FILE_DIRECTORY_FILE, &iosb) == STATUS_NOT_SUPPORTED);
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", rw, 0, FILE_OPEN, FILE_OPEN_BY_FILE_ID, &iosb) == STATUS_NOT_SUPPORTED);
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", rw, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE, &iosb) == STATUS_INVALID_PARAMETER);
    CHECK(calls == 0);
    /* A sharing violation: the first open shares nothing. */
    {
        HANDLE first;
        CHECK(open_(&first, "\\??\\C:\\OTHER.TXT", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
        CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SHARING_VIOLATION);
        zwClose(first);
    }
    /* What is checked before IFSMgr is called. */
    calls = 0;
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", FILE_READ_DATA, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, &iosb) ==
          STATUS_INVALID_PARAMETER);
    CHECK(open_(&h, "\\??\\C:\\OTHER.TXT", GENERIC_READ, 0, FILE_OVERWRITE_IF, 0, &iosb) == STATUS_ACCESS_DENIED);
    {
        LARGE_INTEGER size;
        size.QuadPart = 4096;
        CHECK(zwCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, &size, 0, 0, FILE_OVERWRITE_IF, 0, NULL, 0) ==
              STATUS_NOT_SUPPORTED);
        CHECK(calls == 0);
        CHECK(zwCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, &size, 0, 0, FILE_OPEN, 0, NULL, 0) ==
              STATUS_SUCCESS);
        zwClose(h);
        size.QuadPart = 0;
        CHECK(zwCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, &size, 0, 0, FILE_OVERWRITE_IF, 0, NULL, 0) ==
              STATUS_SUCCESS && iosb.Information == FILE_OVERWRITTEN);
        zwClose(h);
    }
    /* EaBuffer, IoCreateFile's own parameters. */
    {
        char ea[4];
        CHECK(zwCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, NULL, 0, 0, FILE_OPEN, 0, ea, 4) ==
              STATUS_EAS_NOT_SUPPORTED);
        CHECK(ioCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, NULL, 0, 0, FILE_OPEN, 0, NULL, 0,
                       CreateFileTypeNamedPipe, NULL, 0) == STATUS_NOT_SUPPORTED);
        CHECK(ioCreate(&h, rw, named("\\??\\C:\\OTHER.TXT", NULL), &iosb, NULL, 0, 0, FILE_OPEN, 0, NULL, 0,
                       CreateFileTypeNone, NULL, 0) == STATUS_SUCCESS);
        zwClose(h);
    }
}

static void jobNames(void)
{
    HANDLE h, root;
    IO_STATUS_BLOCK iosb;
    char longName[300];
    CHECK(open_(&h, "\\SystemRoot\\SYSTEM\\SYS.INI", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN_IF, 0, &iosb) == STATUS_SUCCESS &&
          !strcmp(lastPath, "C:\\WINDOWS\\SYSTEM\\SYS.INI"));
    zwClose(h);
    CHECK(open_(&root, "\\??\\C:\\NEW.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(zwCreate(&h, GENERIC_READ, named("X.TXT", root), &iosb, NULL, 0, 0, FILE_OPEN, 0, NULL, 0) == STATUS_INVALID_PARAMETER);
    CHECK(zwCreate(&h, GENERIC_READ, named("X.TXT", (HANDLE)0x7777), &iosb, NULL, 0, 0, FILE_OPEN, 0, NULL, 0) == STATUS_INVALID_HANDLE);
    zwClose(root);
    memset(longName, 'A', sizeof(longName));
    memcpy(longName, "\\??\\C:\\", 7);
    longName[299] = 0;
    CHECK(open_(&h, longName, GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_OBJECT_NAME_INVALID);
    CHECK(open_(&h, "\\??\\C:\\\xe9.TXT", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_OBJECT_NAME_INVALID);
    CHECK(open_(&h, "\\Device\\Harddisk0\\X.TXT", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(open_(&h, "\\??\\CC\\X.TXT", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_OBJECT_PATH_NOT_FOUND);
}

static void jobTransfers(void)
{
    HANDLE h, plain, append, ro;
    IO_STATUS_BLOCK iosb;
    char buffer[32];
    LARGE_INTEGER at, end;
    FILE_STANDARD_INFORMATION standard;
    FILE_POSITION_INFORMATION position;
    FILE_BASIC_INFORMATION basic;
    addFile("C:\\DATA.TXT", "0123456789");
    CHECK(open_(&h, "\\??\\C:\\DATA.TXT", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    /* At the file object's position, which moves by the bytes read. */
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 4, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 4 &&
          !memcmp(buffer, "0123", 4) && locked == 0);
    at.HighPart = -1; at.LowPart = FILE_USE_FILE_POINTER_POSITION;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 3, &at, NULL) == STATUS_SUCCESS && !memcmp(buffer, "456", 3));
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "ab", 2, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 2);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 9);
    /* At a position given, moving the position past it; reaching the end. */
    at.QuadPart = 8;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 10, &at, NULL) == STATUS_SUCCESS && iosb.Information == 2 &&
          !memcmp(buffer, "b9", 2));
    at.QuadPart = 10;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 4, &at, NULL) == STATUS_END_OF_FILE && iosb.Information == 0);
    at.HighPart = 1; at.LowPart = 0;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 4, &at, NULL) == STATUS_INVALID_PARAMETER);
    /* At the end, on any handle. */
    end.HighPart = -1; end.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "Z", 1, &end, NULL) == STATUS_SUCCESS);
    CHECK(zwQuery(h, &iosb, &standard, sizeof(standard), FileStandardInformation) == STATUS_SUCCESS &&
          standard.EndOfFile.QuadPart == 11 && standard.AllocationSize.QuadPart == 0 && standard.NumberOfLinks == 1 &&
          iosb.Information == sizeof(standard));
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 11);
    CHECK(zwQuery(h, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS &&
          basic.FileAttributes == FILE_ATTRIBUTE_NORMAL && basic.LastWriteTime.QuadPart == 0);
    CHECK(zwQuery(h, &iosb, &basic, 4, FileBasicInformation) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(zwQuery(h, &iosb, &basic, sizeof(basic), FileNameInformation) == STATUS_INVALID_INFO_CLASS);
    /* The handle waited on: its event set when a call is done. */
    CHECK(zwWait(h, FALSE, NULL) == STATUS_SUCCESS);
    /* The buffer locked for the call; refused when it cannot be. */
    at.QuadPart = 0;
    lockFail = 1;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 4, &at, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    lockFail = 0;
    /* Without synchronous I/O: no position, NULL refused. */
    CHECK(open_(&plain, "\\??\\C:\\DATA.TXT", FILE_READ_DATA | FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(zwRead(plain, NULL, NULL, NULL, &iosb, buffer, 4, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(zwQuery(plain, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    CHECK(zwQuery(plain, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_ACCESS_DENIED);
    {
        LARGE_INTEGER zero;
        zero.QuadPart = 0;
        CHECK(zwWait(plain, FALSE, &zero) == STATUS_TIMEOUT);
        CHECK(zwRead(plain, NULL, NULL, NULL, &iosb, buffer, 1, &at, NULL) == STATUS_SUCCESS);
        CHECK(zwWait(plain, FALSE, &zero) == STATUS_SUCCESS);
    }
    /* Append only: at the end whatever ByteOffset says. */
    CHECK(open_(&append, "\\??\\C:\\DATA.TXT", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SUCCESS);
    at.QuadPart = 0;
    CHECK(zwWrite(append, NULL, NULL, NULL, &iosb, "!", 1, &at, NULL) == STATUS_SUCCESS);
    CHECK(files[findFile("C:\\DATA.TXT")].Size == 12 && files[findFile("C:\\DATA.TXT")].Data[11] == '!' &&
          files[findFile("C:\\DATA.TXT")].Data[0] == '0');
    CHECK(zwRead(append, NULL, NULL, NULL, &iosb, buffer, 4, &at, NULL) == STATUS_ACCESS_DENIED);
    /* A write without write access. */
    CHECK(open_(&ro, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(zwWrite(ro, NULL, NULL, NULL, &iosb, "x", 1, &at, NULL) == STATUS_ACCESS_DENIED);
    /* An event given is set when the call is done. */
    {
        PRKEVENT done = WkObjectCreate(sizeof(KEVENT), WK_OBJECT_OTHER, NULL);
        HANDLE e;
        WvKeInitializeEvent(done, NotificationEvent, FALSE);
        e = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)done);
        CHECK(zwRead(ro, e, NULL, NULL, &iosb, buffer, 2, &at, NULL) == STATUS_SUCCESS && done->Header.SignalState);
        zwClose(e);
    }
    /* An APC routine is refused. */
    CHECK(zwRead(ro, NULL, (PIO_APC_ROUTINE)jobTransfers, NULL, &iosb, buffer, 1, &at, NULL) == STATUS_NOT_SUPPORTED);
    zwClose(ro); zwClose(append); zwClose(plain); zwClose(h);
}

static void checkZeroRead(HANDLE h, ULONG offset)
{
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER at;
    char byte = '.';
    ULONG before = calls;

    at.QuadPart = offset;
    readLength = 1;
    lockBytes = unlockBytes = 0;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, &byte, 0, &at, NULL) == STATUS_SUCCESS);
    CHECK(iosb.Status == STATUS_SUCCESS && iosb.Information == 0);
    CHECK(calls == before + 1 && readLength == 0);
    CHECK(locked == 0 && lockBytes == 0 && unlockBytes == 0 && byte == '.');
}

static void jobReadEndOfFile(void)
{
    static const struct {
        ULONG Offset, Length, Moved;
        NTSTATUS Status;
        const char *Bytes;
    } cases[] = {
        { 0, 8, 2, STATUS_SUCCESS, "OK......" },
        { 0, 1, 1, STATUS_SUCCESS, "O......." },
        { 0, 2, 2, STATUS_SUCCESS, "OK......" },
        { 1, 8, 1, STATUS_SUCCESS, "K......." },
        { 2, 8, 0, STATUS_END_OF_FILE, "........" },
        { 5, 8, 0, STATUS_END_OF_FILE, "........" }
    };
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER at;
    char buffer[8];
    ULONG i, before;

    addFile("C:\\EOF.TXT", "OK");
    CHECK(open_(&h, "\\??\\C:\\EOF.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        at.QuadPart = cases[i].Offset;
        memset(buffer, '.', sizeof(buffer));
        readLength = lockBytes = unlockBytes = 0;
        before = calls;
        CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, cases[i].Length, &at, NULL) == cases[i].Status);
        CHECK(iosb.Status == cases[i].Status && iosb.Information == cases[i].Moved);
        CHECK(!memcmp(buffer, cases[i].Bytes, sizeof(buffer)));
        CHECK(calls == before + (cases[i].Moved ? 2 : 1) && readLength == cases[i].Moved);
        CHECK(locked == 0 && lockBytes == cases[i].Moved && unlockBytes == lockBytes);
    }

    checkZeroRead(h, 0);
    checkZeroRead(h, 5);

    /* The failed size call leaves the full request; the count is the
     * read's EAX, not the requested count ECX still holds. */
    sizeError = 5;
    at.QuadPart = 1;
    memset(buffer, '.', sizeof(buffer));
    before = calls;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, sizeof(buffer), &at, NULL) == STATUS_SUCCESS &&
          iosb.Information == 1 && !memcmp(buffer, "K.......", sizeof(buffer)));
    CHECK(calls == before + 2 && readLength == sizeof(buffer) &&
          locked == 0 && lockBytes == sizeof(buffer) && unlockBytes == lockBytes);
    /* A read shorter than the bounded count reports the read's EAX. */
    sizeError = 0;
    moveLimit = 1;
    at.QuadPart = 0;
    memset(buffer, '.', sizeof(buffer));
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, sizeof(buffer), &at, NULL) == STATUS_SUCCESS &&
          iosb.Information == 1 && !memcmp(buffer, "O.......", sizeof(buffer)));
    moveLimit = 0;
    /* An EAX above the request reports the request. */
    sizeError = 0;
    overReport = 0x80000000;                  /* above the request when compared unsigned */
    at.QuadPart = 0;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 1, &at, NULL) == STATUS_SUCCESS && iosb.Information == 1);
    overReport = 0;
    sizeError = 5;
    /* At the end of the file with no size: EAX 0 is the end of the file. */
    at.QuadPart = 2;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, sizeof(buffer), &at, NULL) == STATUS_END_OF_FILE &&
          iosb.Information == 0);
    sizeError = 0;
    CHECK(zwClose(h) == STATUS_SUCCESS);

    addFile("C:\\EMPTY.TXT", "");
    CHECK(open_(&h, "\\??\\C:\\EMPTY.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    checkZeroRead(h, 0);
    CHECK(zwClose(h) == STATUS_SUCCESS);
}

/* A short write: the bytes written are R0_WRITEFILE's EAX, with ECX left
 * at the requested count; the position moves by EAX, at a position and at
 * the end. */
static void jobShortWrite(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER end;
    FILE_POSITION_INFORMATION position;
    int f;

    f = addFile("C:\\SHORT.TXT", "abcd");
    CHECK(open_(&h, "\\??\\C:\\SHORT.TXT",GENERIC_READ | GENERIC_WRITE, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT,
                &iosb) == STATUS_SUCCESS);
    moveLimit = 2;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "WXYZ", 4, NULL, NULL) == STATUS_SUCCESS);
    CHECK(iosb.Status == STATUS_SUCCESS && iosb.Information == 2);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 2);
    CHECK(files[f].Size == 4 && !memcmp(files[f].Data, "WXcd", 4));
    end.HighPart = -1; end.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "12345", 5, &end, NULL) == STATUS_SUCCESS);
    CHECK(iosb.Status == STATUS_SUCCESS && iosb.Information == 2);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 6);
    CHECK(files[f].Size == 6 && !memcmp(files[f].Data, "WXcd12", 6));
    /* Nothing written at all is a success with no bytes moved. */
    writeNone = TRUE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "Q", 1, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 0);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 6);
    writeNone = FALSE;
    moveLimit = 0;
    /* An EAX above the request: the request, the position moved by it. */
    overReport = 100;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "AB", 2, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 2);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 8);
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "C", 1, &end, NULL) == STATUS_SUCCESS && iosb.Information == 1);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 9);
    overReport = 0;
    CHECK(files[f].Size == 9 && !memcmp(files[f].Data, "WXcd12ABC", 9));
    CHECK(zwClose(h) == STATUS_SUCCESS);
}

/* Two threads on one synchronous handle, the first held in the worker. */
static HANDLE shared;
static volatile LONG secondDone;
static VOID secondWriter(PVOID context)
{
    IO_STATUS_BLOCK iosb;
    (void)context;
    CHECK(zwWrite(shared, NULL, NULL, NULL, &iosb, "BB", 2, NULL, NULL) == STATUS_SUCCESS);
    secondDone = 1;
}
static void jobOpenShared(void)
{
    IO_STATUS_BLOCK iosb;
    addFile("C:\\SHARE.TXT", "");
    CHECK(open_(&shared, "\\??\\C:\\SHARE.TXT", GENERIC_WRITE, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
}
static void jobFirstWriter(void)
{
    IO_STATUS_BLOCK iosb;
    CHECK(zwWrite(shared, NULL, NULL, NULL, &iosb, "AAA", 3, NULL, NULL) == STATUS_SUCCESS);
}
static void jobCloseShared(void) { zwClose(shared); }

/* Two writers at the end through separate opens, without synchronous I/O. */
static HANDLE endA, endB;
static VOID endWriter(PVOID context)
{
    IO_STATUS_BLOCK iosb;
    LARGE_INTEGER end;
    end.HighPart = -1; end.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(context ? endB : endA, NULL, NULL, NULL, &iosb, context ? "yy" : "xx", 2, &end, NULL) == STATUS_SUCCESS);
}
static void jobOpenEnds(void)
{
    IO_STATUS_BLOCK iosb;
    addFile("C:\\LOG.TXT", "start");
    CHECK(open_(&endA, "\\??\\C:\\LOG.TXT", FILE_WRITE_DATA, FILE_SHARE_WRITE | FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(open_(&endB, "\\??\\C:\\LOG.TXT", FILE_APPEND_DATA, FILE_SHARE_WRITE | FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
}
static void jobCloseEnds(void) { zwClose(endA); zwClose(endB); }

/* An event given whose handle is closed, and its slot taken, while the call
 * waits: the event resolved at the call is the one set. */
static HANDLE evFile;
static volatile NTSTATUS evStatus = 1;
static HANDLE evHandle;
static int evRemoved;
static VOID evRemove(PVOID body) { (void)body; ++evRemoved; }
static void jobOpenEvFile(void)
{
    IO_STATUS_BLOCK iosb;
    CHECK(open_(&evFile, "\\??\\C:\\DATA.TXT", FILE_READ_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SUCCESS);
}
static VOID evReader(PVOID context)
{
    IO_STATUS_BLOCK iosb;
    char buffer[4];
    LARGE_INTEGER at;
    (void)context;
    at.QuadPart = 0;
    evStatus = zwRead(evFile, evHandle, NULL, NULL, &iosb, buffer, 2, &at, NULL);
}
static void jobCloseEvFile(void)
{
    IO_STATUS_BLOCK iosb;
    char buffer[4];
    LARGE_INTEGER at;
    HANDLE notEvent;
    at.QuadPart = 0;
    /* A handle that is no event's is refused before anything is sent. */
    CHECK(open_(&notEvent, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SUCCESS);
    calls = 0;
    CHECK(zwRead(evFile, notEvent, NULL, NULL, &iosb, buffer, 2, &at, NULL) == STATUS_OBJECT_TYPE_MISMATCH && calls == 0);
    zwClose(notEvent);
    zwClose(evFile);
}

/* A request whose thread waits while a DPC runs. */
static int dpcRan;
static KDPC sideDpc;
static VOID NTAPI sideRoutine(PKDPC d, PVOID c, PVOID a, PVOID b) { (void)d; (void)c; (void)a; (void)b; ++dpcRan; }
static void jobWaitWithDpc(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    WvKeInitializeDpc(&sideDpc, sideRoutine, NULL);
    WvKeInsertQueueDpc(&sideDpc, NULL, NULL);
    CHECK(open_(&h, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(dpcRan == 1);
    zwClose(h);
}

/* The close queued by a last reference dropped in a DPC. */
static PVOID lastObject;
static KDPC dropDpc;
static VOID NTAPI dropRoutine(PKDPC d, PVOID c, PVOID a, PVOID b) { (void)d; (void)c; (void)a; (void)b; WkObjectDereference(lastObject); }
static void jobOpenForDrop(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    ULONG_PTR value;
    CHECK(open_(&h, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(WkHandleLookup(h, WK_HANDLE_OBJECT, &value));
    lastObject = (PVOID)value;
    WkObjectReference(lastObject);
    zwClose(h);
}

static int creates, cleanups, closesIrp;    /* the model driver's counts, below */

/* A wait on a file handle that is closed while the wait lasts. */
static HANDLE waited;
static volatile NTSTATUS waitStatus = 1;
static void jobOpenWaited(void)
{
    IO_STATUS_BLOCK iosb;
    CHECK(open_(&waited, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SUCCESS);
}
static VOID waiter(PVOID context)
{
    LARGE_INTEGER timeout;
    (void)context;
    timeout.QuadPart = -100000;            /* 10 ms */
    waitStatus = zwWait(waited, FALSE, &timeout);
}
static void jobCloseWaited(void) { CHECK(zwClose(waited) == STATUS_SUCCESS); }

/* A hosted device's file whose last reference goes in a DPC: its cleanup
 * and close are sent later, from the work queue. */
static PVOID hostedObject;
static void jobOpenHostedForDrop(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    ULONG_PTR value;
    CHECK(open_(&h, "\\Device\\WkFileDev\\drop", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(WkHandleLookup(h, WK_HANDLE_OBJECT, &value));
    hostedObject = (PVOID)value;
    WkObjectReference(hostedObject);
    zwClose(h);
}
static VOID NTAPI dropHosted(PKDPC d, PVOID c, PVOID a, PVOID b) { (void)d; (void)c; (void)a; (void)b; WkObjectDereference(hostedObject); }

/* No memory for a hosted open's teardown: refused before the driver is asked. */
static int createsBefore;
static void jobHostedNoMemory(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    long before = blocksOut;
    createsBefore = creates;
    poolCountdown = 4;                     /* the object, its name, the first IRP, then the second */
    CHECK(open_(&h, "\\Device\\WkFileDev\\pin", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_INSUFFICIENT_RESOURCES);
    poolCountdown = 0;
    CHECK(creates == createsBefore && blocksOut == before);
}

/* An image read before the worker has run is made directly. */
static volatile ULONG imageHandle = 1;
static VOID imageOpen(PVOID context)
{
    (void)context;
    imageHandle = WkImageFileOpen("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\A.SYS");
}

/* Refused above PASSIVE_LEVEL. */
static void jobRaised(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    CHECK(open_(&h, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_INVALID_DEVICE_STATE);
    WvKfLowerIrql(old);
}

/* A request queued while the worker's create is pending, the create then failing. */
static volatile NTSTATUS pendingStatus = 1;
static VOID pendingOpen(PVOID context)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    (void)context;
    pendingStatus = open_(&h, "\\??\\C:\\DATA.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb);
}

/* Stage 2's image reads. */
static ULONG imageBytes;
static void jobImage(void)
{
    char buffer[16];
    ULONG h = WkImageFileOpen("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\A.SYS"), size;
    CHECK(h != 0);
    size = WkImageFileSize(h);
    CHECK(size == 7);
    /* More asked than the file holds: the bytes read are the read's EAX. */
    memset(buffer, '.', sizeof(buffer));
    imageBytes = WkImageFileRead(h, 0, buffer, sizeof(buffer));
    CHECK(!memcmp(buffer, "MZimage.", 8));
    WkImageFileClose(h);
}

/* --------------------------------------------------- a hosted device's files */

static int creates, cleanups, closesIrp, reads, writes, queries, createInformation = FILE_OPENED;
static FILE_INFORMATION_CLASS seenSetClass;
static ULONG setRequests;
static LONGLONG seenSetValue;
static ACCESS_MASK seenAccess;
static LONGLONG seenAllocation, seenOffset;
static WCHAR seenName[32];
static PFILE_OBJECT seenRelated;
static unsigned char deviceData[64];
static ULONG seenIrpFlags;

static KDPC endDpc;
static VOID NTAPI cancelRead(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    WvKfLowerIrql(irp->CancelIrql);
    irp->IoStatus.Status = STATUS_CANCELLED;
    irp->IoStatus.Information = 0;
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
}
static VOID NTAPI endRead(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PIRP irp = context;
    (void)dpc; (void)a; (void)b;
    if (readEnding == READ_CANCELLED) { CHECK(WvIoCancelIrp(irp)); return; }
    if (readEnding == READ_PENDED_FAILED) {
        irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
        irp->IoStatus.Information = 0;
    }
    WvIofCompleteRequest(irp, IO_NO_INCREMENT);
}

static NTSTATUS NTAPI deviceDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    ULONG n = 0;
    (void)device;
    irp->IoStatus.Status = STATUS_SUCCESS;
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE: {
        PIO_SECURITY_CONTEXT security = s->Parameters.Create.SecurityContext;
        ++creates;
        seenAccess = security->DesiredAccess;
        seenAllocation = irp->Overlay.AllocationSize.QuadPart;
        memset(seenName, 0, sizeof(seenName));
        memcpy(seenName, s->FileObject->FileName.Buffer, s->FileObject->FileName.Length < 60 ? s->FileObject->FileName.Length : 60);
        seenRelated = s->FileObject->RelatedFileObject;
        n = (ULONG)createInformation;
        break;
    }
    case IRP_MJ_CLEANUP: ++cleanups; break;
    case IRP_MJ_CLOSE: ++closesIrp; break;
    case IRP_MJ_READ:
        ++reads;
        seenIrpFlags = irp->Flags;
        seenOffset = s->Parameters.Read.ByteOffset.QuadPart;
        n = s->Parameters.Read.Length > 4 ? 4 : s->Parameters.Read.Length;
        memcpy(irp->MdlAddress ? irp->MdlAddress->MappedSystemVa : irp->AssociatedIrp.SystemBuffer, "dev!", n);
        useMdl(irp);
        if (readEnding == READ_FAILED) { irp->IoStatus.Status = STATUS_UNSUCCESSFUL; n = 0; }
        if (readEnding >= READ_PENDED) {
            irp->IoStatus.Information = n;
            IoMarkIrpPending(irp);
            if (readEnding == READ_CANCELLED) irp->CancelRoutine = cancelRead;
            WvKeInitializeDpc(&endDpc, endRead, irp);
            WvKeInsertQueueDpc(&endDpc, NULL, NULL);
            return STATUS_PENDING;
        }
        break;
    case IRP_MJ_WRITE:
        ++writes;
        seenOffset = s->Parameters.Write.ByteOffset.QuadPart;
        n = s->Parameters.Write.Length;
        memcpy(deviceData, irp->MdlAddress ? irp->MdlAddress->MappedSystemVa : irp->AssociatedIrp.SystemBuffer,
               n < 64 ? n : 64);
        break;
    case IRP_MJ_SET_INFORMATION:
        ++setRequests;
        seenSetClass = s->Parameters.SetFile.FileInformationClass;
        CHECK(s->Parameters.SetFile.Length >= 8);
        CHECK(irp->AssociatedIrp.SystemBuffer != NULL && !(irp->Flags & IRP_INPUT_OPERATION));
        seenSetValue = ((LARGE_INTEGER *)irp->AssociatedIrp.SystemBuffer)->QuadPart;
        break;
    case IRP_MJ_QUERY_INFORMATION:
        ++queries;
        if (s->Parameters.QueryFile.FileInformationClass == FileStandardInformation &&
            s->Parameters.QueryFile.Length >= sizeof(FILE_STANDARD_INFORMATION)) {
            FILE_STANDARD_INFORMATION *f = irp->AssociatedIrp.SystemBuffer;
            f->EndOfFile.QuadPart = 77;
            n = sizeof(*f);
        } else irp->IoStatus.Status = STATUS_INVALID_INFO_CLASS;
        break;
    }
    irp->IoStatus.Information = n;
    {
        NTSTATUS status = irp->IoStatus.Status;
        WvIofCompleteRequest(irp, IO_NO_INCREMENT);
        return status;
    }
}

static void jobHostedSyncOpen(void)
{
    typedef NTSTATUS (NTAPI *OPEN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
    OPEN open = (OPEN)WkVxdXpOpenFile();
    POBJECT_ATTRIBUTES name = named("\\Device\\WkFileDev", NULL);
    const ULONG options[] = {FILE_SYNCHRONOUS_IO_ALERT, FILE_SYNCHRONOUS_IO_NONALERT};
    const ACCESS_MASK syncRead = FILE_READ_DATA | SYNCHRONIZE;
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    ULONG i;
    int before;

    for (i = 0; i < sizeof(options) / sizeof(options[0]); ++i) {
        before = creates;
        h = (HANDLE)1;
        CHECK(zwCreate(&h, FILE_READ_DATA, name, &iosb, NULL, 0, 0, FILE_OPEN, options[i], NULL, 0) ==
              STATUS_INVALID_PARAMETER);
        CHECK(iosb.Status == STATUS_INVALID_PARAMETER && iosb.Information == 0);
        iosb.Status = STATUS_SUCCESS;
        CHECK(open(&h, FILE_READ_DATA, name, &iosb, 0, options[i]) ==
              (options[i] == FILE_SYNCHRONOUS_IO_ALERT ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER));
        if (options[i] == FILE_SYNCHRONOUS_IO_NONALERT)
            CHECK(iosb.Status == STATUS_INVALID_PARAMETER && iosb.Information == 0);
        CHECK(creates == before && h == (HANDLE)1);

        CHECK(zwCreate(&h, syncRead, name, &iosb, NULL, 0, 0, FILE_OPEN, options[i], NULL, 0) == STATUS_SUCCESS);
        CHECK(creates == before + 1 && seenAccess == syncRead && iosb.Information == FILE_OPENED);
        CHECK(zwClose(h) == STATUS_SUCCESS);

        if (options[i] == FILE_SYNCHRONOUS_IO_ALERT) {
            h = (HANDLE)1;
            CHECK(open(&h, syncRead, name, &iosb, 0, options[i]) == STATUS_NOT_SUPPORTED);
            CHECK(creates == before + 1 && h == (HANDLE)1);
        } else {
            CHECK(open(&h, syncRead, name, &iosb, 0, options[i]) == STATUS_SUCCESS);
            CHECK(creates == before + 2 && seenAccess == syncRead && iosb.Information == FILE_OPENED);
            CHECK(zwClose(h) == STATUS_SUCCESS);
        }
    }
}

/* A read and a write of a direct I/O device leave no MDL behind, and one
 * the driver freed, or one of its own, is not freed for it. */
static PDEVICE_OBJECT fileDevice;
static void jobHostedDirect(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    char buffer[8];
    long before = blocksOut, held;
    ULONG flags = fileDevice->Flags;
    fileDevice->Flags = DO_DIRECT_IO;
    CHECK(open_(&h, "\\Device\\WkFileDev", GENERIC_READ | GENERIC_WRITE, 0, FILE_OPEN,
                FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    held = blocksOut;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 8, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 4 &&
          !memcmp(buffer, "dev!", 4));
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "hi", 2, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 2);
    CHECK(blocksOut == held);
    for (mdlUse = MDL_FREED; mdlUse < MDL_KEPT; ++mdlUse) {
        long was = blocksOut;
        driverMdl = NULL;
        CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 8, NULL, NULL) == STATUS_SUCCESS);
        CHECK(blocksOut == was + (mdlUse > MDL_FREED));
        if (driverMdl) WvIoFreeMdl(driverMdl);
        CHECK(blocksOut == was);
    }
    /* However the read ends: the MDL left in place goes with it, and one the
     * driver took out stays the driver's, to be freed after the read. */
    for (readEnding = READ_AT_ONCE; readEnding < READ_ENDINGS; ++readEnding) {
        const NTSTATUS ends[] = { STATUS_SUCCESS, STATUS_UNSUCCESSFUL, STATUS_SUCCESS, STATUS_UNSUCCESSFUL, STATUS_CANCELLED };
        long was = blocksOut;
        mdlUse = MDL_LEFT;
        CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 8, NULL, NULL) == ends[readEnding]);
        CHECK(blocksOut == was && !poolWatched);
        mdlUse = MDL_KEPT;
        driverMdl = NULL;
        CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 8, NULL, NULL) == ends[readEnding]);
        CHECK(driverMdl && blocksOut == was + 1 && !poolWatched);
        if (driverMdl && blocksOut == was + 1) WvIoFreeMdl(driverMdl);
        CHECK(blocksOut == was);
    }
    readEnding = READ_AT_ONCE;
    mdlUse = MDL_LEFT;
    CHECK(zwClose(h) == STATUS_SUCCESS);
    CHECK(blocksOut == before);
    fileDevice->Flags = flags;
}

static void jobHosted(void)
{
    HANDLE h, child, plain;
    IO_STATUS_BLOCK iosb;
    char buffer[8];
    LARGE_INTEGER at, size;
    FILE_STANDARD_INFORMATION standard;
    creates = cleanups = closesIrp = reads = writes = queries = 0;
    /* A name with a suffix: the device and FileName. */
    CHECK(open_(&h, "\\Device\\WkFileDev\\pin", GENERIC_READ | GENERIC_WRITE, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, &iosb) ==
          STATUS_SUCCESS && iosb.Information == FILE_OPENED && creates == 1);
    CHECK(seenName[0] == '\\' && seenName[1] == 'p' && seenName[3] == 'n' && seenName[4] == 0 && seenAllocation == 0);
    CHECK(seenAccess == (FILE_GENERIC_READ | FILE_GENERIC_WRITE));
    /* The driver's Information passed back. */
    createInformation = FILE_CREATED;
    size.QuadPart = 1234;
    CHECK(zwCreate(&child, GENERIC_READ, named("\\DosDevices\\WkFile\\sub", NULL), &iosb, &size, 0, 0, FILE_OPEN_IF, 0, NULL, 0) ==
          STATUS_SUCCESS && iosb.Information == FILE_CREATED && seenAllocation == 1234 && seenName[1] == 's');
    zwClose(child);
    size.QuadPart = 0;
    CHECK(zwCreate(&child, GENERIC_READ, named("\\Device\\WkFileDev", NULL), &iosb, &size, 0, 0, FILE_OPEN, 0, NULL, 0) ==
          STATUS_SUCCESS && seenAllocation == 0 && seenName[0] == 0);
    zwClose(child);
    createInformation = FILE_OPENED;
    /* Relative to a hosted device's file. */
    CHECK(zwCreate(&child, GENERIC_READ, named("rel", h), &iosb, NULL, 0, 0, FILE_OPEN, 0, NULL, 0) == STATUS_SUCCESS &&
          seenRelated != NULL && seenName[0] == 'r');
    /* Read and write, buffered; the position moves on a synchronous handle. */
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 8, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 4 &&
          !memcmp(buffer, "dev!", 4) && seenOffset == 0);
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "hi", 2, NULL, NULL) == STATUS_SUCCESS && seenOffset == 4 &&
          !memcmp(deviceData, "hi", 2));
    at.HighPart = -1; at.LowPart = FILE_USE_FILE_POINTER_POSITION;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 2, &at, NULL) == STATUS_SUCCESS && seenOffset == 6);
    /* A write at the end: refused on a synchronous handle, sent otherwise. */
    at.HighPart = -1; at.LowPart = FILE_WRITE_TO_END_OF_FILE;
    writes = 0;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, "e", 1, &at, NULL) == STATUS_NOT_SUPPORTED && writes == 0);
    CHECK(open_(&plain, "\\Device\\WkFileDev", FILE_WRITE_DATA, 0, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(zwWrite(plain, NULL, NULL, NULL, &iosb, "e", 1, &at, NULL) == STATUS_SUCCESS && writes == 1 &&
          seenOffset == (LONGLONG)(((ULONGLONG)0xffffffff << 32) | FILE_WRITE_TO_END_OF_FILE));
    size.QuadPart = 4096;
    setRequests = 0;
    CHECK(zwSet(h, &iosb, &size, sizeof(size), FileEndOfFileInformation) == STATUS_SUCCESS && setRequests == 1 &&
        seenSetClass == FileEndOfFileInformation && seenSetValue == 4096);
    CHECK(zwSet(h, &iosb, &size, sizeof(size), FileAllocationInformation) == STATUS_SUCCESS && setRequests == 2 &&
        seenSetClass == FileAllocationInformation);
    /* The position on a synchronous handle is the backend's: no request
     * reaches the driver, and the next read starts there. */
    { FILE_POSITION_INFORMATION position;
      position.CurrentByteOffset.QuadPart = 0x100000003LL;
      CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS && setRequests == 2);
      CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer, 2, NULL, NULL) == STATUS_SUCCESS && seenOffset == 0x100000003LL); }
    /* A query through the system buffer. */
    CHECK(zwQuery(h, &iosb, &standard, sizeof(standard), FileStandardInformation) == STATUS_SUCCESS &&
          standard.EndOfFile.QuadPart == 77 && iosb.Information == sizeof(standard) && queries == 1);
    zwClose(plain);
    zwClose(child);
    zwClose(h);
    CHECK(cleanups == creates && closesIrp == creates);
}

static void jobSetSystem(void)
{
    HANDLE handle, async, readonly;
    IO_STATUS_BLOCK iosb;
    FILE_BASIC_INFORMATION basic;
    FILE_POSITION_INFORMATION position, queried;
    FILE_DISPOSITION_INFORMATION disposition;
    LARGE_INTEGER size;
    ULONG i, before;
    CHECK(open_(&handle, "\\??\\C:\\SET.TXT", GENERIC_READ | GENERIC_WRITE | DELETE, 0,
        FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    position.CurrentByteOffset.QuadPart = 19;
    CHECK(zwSet(handle, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS && iosb.Information == 0);
    CHECK(zwQuery(handle, &iosb, &queried, sizeof(queried), FilePositionInformation) == STATUS_SUCCESS && queried.CurrentByteOffset.QuadPart == 19);
    CHECK(zwSet(handle, &iosb, &position, sizeof(position) - 1, FilePositionInformation) == STATUS_INFO_LENGTH_MISMATCH);
    position.CurrentByteOffset.QuadPart = -1;
    CHECK(zwSet(handle, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    /* The worker's offsets are 32 bits: a position past them refused. */
    position.CurrentByteOffset.QuadPart = 0x100000000LL;
    CHECK(zwSet(handle, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    CHECK(zwQuery(handle, &iosb, &queried, sizeof(queried), FilePositionInformation) == STATUS_SUCCESS && queried.CurrentByteOffset.QuadPart == 19);
    size.QuadPart = 50;
    before = calls;
    CHECK(zwSet(handle, &iosb, &size, sizeof(size), FileEndOfFileInformation) == STATUS_INVALID_PARAMETER);
    CHECK(zwSet(handle, &iosb, &size, sizeof(size), FileAllocationInformation) == STATUS_INVALID_PARAMETER && calls == before);
    CHECK(zwSet(handle, &iosb, &size, sizeof(size), FileRenameInformation) == STATUS_INVALID_INFO_CLASS);
    memset(&basic, 0, sizeof(basic));
    /* Nothing asked: nothing called. */
    before = calls;
    dosCalls = 0;
    CHECK(zwSet(handle, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && calls == before && dosCalls == 0);
    basic.FileAttributes = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_ARCHIVE;
    basic.LastWriteTime.QuadPart = 125963423980000000LL + (LONGLONG)localBiasMinutes * 600000000;
    basic.LastAccessTime = basic.CreationTime = basic.LastWriteTime;
    attributeCount = 0;
    trace[0] = 0;
    /* A local fixed drive: its class asked once, then the four sets. */
    CHECK(zwSet(handle, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_SUCCESS && attributeCount == 4);
    CHECK(!strcmp(trace, "mraaaa") && lastDosDrive == 3);
    for (i = 0; i < attributeCount; ++i) {
        CHECK(attributeCalls[i].Eax == (i ? 0x4301 + i * 2 : 0x4301));
        if (i) CHECK(attributeCalls[i].Ecx == 0xbf7d && attributeCalls[i].Edx == 0x285d);
    }
    attributeCount = 0;
    conversionOff = 1;
    CHECK(zwSet(handle, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_NOT_IMPLEMENTED && attributeCount == 0);
    conversionOff = 0;
    basic.LastWriteTime.QuadPart = 1;
    CHECK(zwSet(handle, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_INVALID_PARAMETER && attributeCount == 0);
    basic.LastWriteTime.QuadPart = basic.LastAccessTime.QuadPart = basic.CreationTime.QuadPart = 0;
    attributeError = 5;
    CHECK(zwSet(handle, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_ACCESS_DENIED);
    attributeError = 0;
    /* Any other drive (record 0186, section 4.9): refused with nothing set,
     * the attributes or a time alone, logged the first time only. */
    {
        static const struct { ULONG Removable, Attributes, Error, RemoteError; } drives[5] = {
            { 0, 0, 0, 0 }, { 1, 0x1000, 0, 0 }, { 1, 0x8000, 0, 0 }, { 1, 0, 0x0F, 0 }, { 1, 0, 0, 1 } };
        FILE_BASIC_INFORMATION one;
        int f = findFile("C:\\SET.TXT");
        ULONG attributes = files[f].Attributes;
        for (i = 0; i < 5; ++i) {
            dosRemovable = drives[i].Removable;
            dosAttributes = drives[i].Attributes;
            dosError = drives[i].Error;
            dosRemoteError = drives[i].RemoteError;
            strcpy(lastLog, "none");
            attributeCount = 0;
            before = calls;
            memset(&one, 0, sizeof(one));
            one.FileAttributes = FILE_ATTRIBUTE_SYSTEM;
            CHECK(zwSet(handle, &iosb, &one, sizeof(one), FileBasicInformation) == STATUS_NOT_SUPPORTED &&
                  iosb.Status == STATUS_NOT_SUPPORTED && attributeCount == 0);
            CHECK((strstr(lastLog, "set only on a local hard disk") != NULL) == (i == 0));
            one.FileAttributes = 0;
            one.LastWriteTime.QuadPart = 125963423980000000LL + (LONGLONG)localBiasMinutes * 600000000;
            CHECK(zwSet(handle, &iosb, &one, sizeof(one), FileBasicInformation) == STATUS_NOT_SUPPORTED && attributeCount == 0);
            CHECK(calls == before && files[f].Attributes == attributes);
        }
        dosRemovable = 1;
        dosAttributes = dosError = dosRemoteError = 0;
    }
    CHECK(open_(&async, "\\??\\C:\\ASYNC.TXT", GENERIC_READ | GENERIC_WRITE, 0, FILE_OPEN_IF, 0, &iosb) == STATUS_SUCCESS);
    position.CurrentByteOffset.QuadPart = 0;
    CHECK(zwSet(async, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    CHECK(open_(&readonly, "\\??\\C:\\ROSET.TXT", GENERIC_READ, 0, FILE_OPEN_IF, 0, &iosb) == STATUS_SUCCESS);
    CHECK(zwSet(readonly, &iosb, &basic, sizeof(basic), FileBasicInformation) == STATUS_ACCESS_DENIED);
    disposition.DeleteFile = TRUE;
    CHECK(zwSet(readonly, &iosb, &disposition, sizeof(disposition), FileDispositionInformation) == STATUS_ACCESS_DENIED);
    before = deletedFiles;
    CHECK(zwSet(handle, &iosb, &disposition, sizeof(disposition), FileDispositionInformation) == STATUS_SUCCESS && deletedFiles == before);
    disposition.DeleteFile = FALSE;
    CHECK(zwSet(handle, &iosb, &disposition, sizeof(disposition), FileDispositionInformation) == STATUS_SUCCESS);
    zwClose(handle);
    /* Its queued close completes before the next open, and cancellation
     * of delete disposition leaves the file there. */
    CHECK(open_(&handle, "\\??\\C:\\SET.TXT", GENERIC_READ | DELETE, 0, FILE_OPEN,
        FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS && deletedFiles == before);
    disposition.DeleteFile = TRUE;
    CHECK(zwSet(handle, &iosb, &disposition, sizeof(disposition), FileDispositionInformation) == STATUS_SUCCESS);
    zwClose(handle);
    zwClose(async);
    zwClose(readonly);
}


/* ------------------------------------------------ record 0186's options */

/* The file object a handle names: vxd_file.c's object begins with it. */
static PFILE_OBJECT fileObjectOf(HANDLE h)
{
    ULONG_PTR value = 0;
    CHECK(WkHandleLookup(h, WK_HANDLE_OBJECT, &value));
    return (PFILE_OBJECT)value;
}

/* The I/O manager's checks (section 4.7): nothing called, no CREATE sent. */
static void jobCreateChecks(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    ACCESS_MASK rw = GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE;
    int creates0 = creates;
    calls = 0;
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", rw, 0, FILE_OPEN_IF,
                FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_INVALID_PARAMETER &&
          iosb.Status == STATUS_INVALID_PARAMETER && iosb.Information == 0);
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", rw, 0, FILE_OPEN, FILE_DIRECTORY_FILE | FILE_NON_DIRECTORY_FILE, &iosb) ==
          STATUS_INVALID_PARAMETER);
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", rw, 0, FILE_OVERWRITE_IF, FILE_DIRECTORY_FILE, &iosb) == STATUS_INVALID_PARAMETER);
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", rw, 0, FILE_OPEN, FILE_DIRECTORY_FILE | FILE_NO_INTERMEDIATE_BUFFERING, &iosb) ==
          STATUS_INVALID_PARAMETER);
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", rw, 0, FILE_OPEN_IF, FILE_DELETE_ON_CLOSE, &iosb) == STATUS_INVALID_PARAMETER);
    /* GENERIC_ALL maps to DELETE only later: refused, as NT refuses it. */
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", GENERIC_ALL, 0, FILE_OPEN_IF, FILE_DELETE_ON_CLOSE, &iosb) == STATUS_INVALID_PARAMETER);
    /* FILE_APPEND_DATA as given refuses no buffering; GENERIC_WRITE does not. */
    CHECK(open_(&h, "\\??\\C:\\CHK.TXT", FILE_APPEND_DATA, 0, FILE_OPEN_IF, FILE_NO_INTERMEDIATE_BUFFERING, &iosb) ==
          STATUS_INVALID_PARAMETER);
    CHECK(calls == 0 && dosCalls == 0);
    /* The same checks for a hosted device: no CREATE reaches its driver. */
    CHECK(open_(&h, "\\Device\\WkFileDev", rw, 0, FILE_OVERWRITE, FILE_DIRECTORY_FILE, &iosb) == STATUS_INVALID_PARAMETER);
    CHECK(open_(&h, "\\Device\\WkFileDev", GENERIC_READ, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE, &iosb) == STATUS_INVALID_PARAMETER);
    CHECK(creates == creates0);
    /* Hosted: FILE_DELETE_ON_CLOSE with DELETE reaches the driver as an option. */
    CHECK(open_(&h, "\\Device\\WkFileDev", GENERIC_READ | DELETE, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE, &iosb) == STATUS_SUCCESS &&
          creates == creates0 + 1);
    zwClose(h);
}

/* Supersede (section 4.2): one ACTION_CREATEALWAYS call. */
static void jobSupersede(void)
{
    HANDLE h, first;
    IO_STATUS_BLOCK iosb;
    ACCESS_MASK rw = GENERIC_READ | GENERIC_WRITE;
    ULONG before;
    int f;
    CHECK(findFile("C:\\SUP.TXT") < 0);
    before = calls;
    CHECK(zwCreate(&h, rw, named("\\??\\C:\\SUP.TXT", NULL), &iosb, NULL, FILE_ATTRIBUTE_HIDDEN, 0, FILE_SUPERSEDE, 0, NULL, 0) ==
          STATUS_SUCCESS && iosb.Information == FILE_CREATED && (lastAction & 0xFF) == 0x12 && calls == before + 1);
    f = findFile("C:\\SUP.TXT");
    CHECK(f >= 0 && files[f].Attributes == FILE_ATTRIBUTE_HIDDEN && (lastMode & 3) == 2);
    zwClose(h);
    /* An existing file: truncated, its attributes kept (a stated difference).
     * The close just queued is served first and counted apart. */
    f = addFile("C:\\SUPX.TXT", "old data");
    files[f].Attributes = FILE_ATTRIBUTE_ARCHIVE;
    before = calls - closes;
    CHECK(zwCreate(&h, FILE_WRITE_DATA, named("\\??\\C:\\SUPX.TXT", NULL), &iosb, NULL, FILE_ATTRIBUTE_SYSTEM, 0, FILE_SUPERSEDE, 0,
                   NULL, 0) == STATUS_SUCCESS && iosb.Information == FILE_SUPERSEDED && calls - closes == before + 1);
    CHECK(files[f].Size == 0 && files[f].Attributes == FILE_ATTRIBUTE_ARCHIVE && (lastMode & 3) == 1);
    zwClose(h);
    /* Without write access: refused with no call, the file whole. */
    memcpy(files[f].Data, "keep", 4);
    files[f].Size = 4;
    before = calls;
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", GENERIC_READ, 0, FILE_SUPERSEDE, 0, &iosb) == STATUS_ACCESS_DENIED &&
          calls == before && files[f].Size == 4);
    /* A read-only file: refused by IFSMgr, the file whole. */
    files[f].Attributes = FILE_ATTRIBUTE_READONLY;
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", rw, 0, FILE_SUPERSEDE, 0, &iosb) == STATUS_ACCESS_DENIED && files[f].Size == 4);
    files[f].Attributes = 0;
    /* A sharer that denies writing only: a reader is let in beside it, the
     * supersede is not. Then one that denies nothing. */
    CHECK(open_(&first, "\\??\\C:\\SUPX.TXT", GENERIC_READ, FILE_SHARE_READ, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS &&
          (lastMode & 0x70) == 0x20);
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    zwClose(h);
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", rw, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SUPERSEDE, 0, &iosb) ==
          STATUS_SHARING_VIOLATION && files[f].Size == 4);
    zwClose(first);
    CHECK(open_(&first, "\\??\\C:\\SUPX.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) == STATUS_SUCCESS);
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", rw, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SUPERSEDE, 0, &iosb) == STATUS_SUCCESS &&
          files[f].Size == 0);
    zwClose(h);
    zwClose(first);
    CHECK(open_(&h, "\\??\\C:\\SUPX.TXT", rw, 0, FILE_SUPERSEDE, 0, &iosb) == STATUS_SUCCESS && files[f].Size == 0);
    CHECK(open_(&first, "\\??\\C:\\SUPX.TXT", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SHARING_VIOLATION);
    zwClose(h);
}

/* Delete on close (section 4.3): the delete by path at the last close. */
static HANDLE dcHandle;
static void jobDeleteOnCloseOpen(void)
{
    IO_STATUS_BLOCK iosb;
    FILE_DISPOSITION_INFORMATION disposition;
    addFile("C:\\DOC.TXT", "temp");
    CHECK(open_(&dcHandle, "\\??\\C:\\DOC.TXT", GENERIC_READ | GENERIC_WRITE | DELETE, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE,
                &iosb) == STATUS_SUCCESS);
    /* A disposition of FALSE does not cancel it. */
    disposition.DeleteFile = FALSE;
    CHECK(zwSet(dcHandle, &iosb, &disposition, sizeof(disposition), FileDispositionInformation) == STATUS_SUCCESS);
    CHECK(zwClose(dcHandle) == STATUS_SUCCESS);
}

/* No intermediate buffering (section 4.4). */
static void jobUncached(void)
{
    HANDLE h, plain;
    IO_STATUS_BLOCK iosb;
    FILE_POSITION_INFORMATION position;
    LARGE_INTEGER at;
    static char data[2048];
    ACCESS_MASK rw = GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE;
    const ULONG sync = FILE_SYNCHRONOUS_IO_NONALERT;
    ULONG before;
    int f;
    /* A local fixed drive: the class, then the sector size, then the open. */
    dosCalls = spaceCalls = 0;
    dosRemovable = 1;
    dosAttributes = 0;
    before = calls;
    trace[0] = 0;
    CHECK(open_(&h, "\\??\\C:\\NC.TXT", rw, 0, FILE_OPEN_IF, FILE_NO_INTERMEDIATE_BUFFERING | sync, &iosb) == STATUS_SUCCESS);
    CHECK(dosCalls == 2 && dosFunctions[0] == 0x08 && dosFunctions[1] == 0x09 && lastDosDrive == 3);
    CHECK(spaceCalls == 1 && calls == before + 1 && (lastAction & 0xFF00) == 0x0100 && (lastAction & 0xFF) == 0x11);
    CHECK(!strcmp(trace, "mrso"));         /* the class, the sector size, the open */
    f = findFile("C:\\NC.TXT");
    if (f < 0) return;                     /* counted above: no handle to go on with */
    /* Length, explicit offset and position held to 512, with no call. */
    before = calls;
    at.QuadPart = 0;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 100, &at, NULL) == STATUS_INVALID_PARAMETER && calls == before);
    at.QuadPart = 100;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 512, &at, NULL) == STATUS_INVALID_PARAMETER && calls == before);
    position.CurrentByteOffset.QuadPart = 100;
    CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 0);
    at.QuadPart = 0;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 1024, &at, NULL) == STATUS_SUCCESS && iosb.Information == 1024);
    /* A file whose end is not a whole sector: a read up to it leaves an
     * unaligned position, and the next transfer there is refused. */
    files[f].Size = 700;
    at.QuadPart = 0;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, data, 1024, &at, NULL) == STATUS_SUCCESS && iosb.Information == 700 &&
          readLength == 700);
    before = calls;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, data, 512, NULL, NULL) == STATUS_INVALID_PARAMETER && calls == before);
    /* A short write leaves one too. */
    position.CurrentByteOffset.QuadPart = 0;
    CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS);
    moveLimit = 300;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 512, NULL, NULL) == STATUS_SUCCESS && iosb.Information == 300);
    moveLimit = 0;
    before = calls;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 512, NULL, NULL) == STATUS_INVALID_PARAMETER && calls == before);
    /* A write at an end that is not a whole sector: refused by the worker,
     * nothing written. */
    files[f].Size = 700;
    at.HighPart = -1;
    at.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 512, &at, NULL) == STATUS_INVALID_PARAMETER && files[f].Size == 700);
    /* A write of no bytes is held to the same offsets: an unaligned end, an
     * unaligned explicit offset, an unaligned position, each refused with the
     * position kept; at an aligned end it succeeds and moves there. */
    position.CurrentByteOffset.QuadPart = 512;
    CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS);
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 0, &at, NULL) == STATUS_INVALID_PARAMETER && files[f].Size == 700);
    CHECK(fileObjectOf(h)->CurrentByteOffset.QuadPart == 512);
    files[f].Size = 1024;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 0, &at, NULL) == STATUS_SUCCESS && iosb.Information == 0 &&
          files[f].Size == 1024 && fileObjectOf(h)->CurrentByteOffset.QuadPart == 1024);
    at.QuadPart = 700;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 0, &at, NULL) == STATUS_INVALID_PARAMETER);
    fileObjectOf(h)->CurrentByteOffset.QuadPart = 700;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 0, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(fileObjectOf(h)->CurrentByteOffset.QuadPart == 700);
    at.HighPart = -1;
    at.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 512, &at, NULL) == STATUS_SUCCESS && files[f].Size == 1536);
    zwClose(h);
    /* A removable drive, a remote and a substituted one, or IOCTLs that fail:
     * uncached with no rule, no free-space call. */
    {
        static const ULONG removable[4] = { 0, 1, 1, 1 }, attributes[4] = { 0, 0x1000, 0x8000, 0 }, errors[4] = { 0, 0, 0, 1 };
        int k;
        for (k = 0; k < 4; ++k) {
            dosRemovable = removable[k];
            dosAttributes = attributes[k];
            dosError = errors[k];
            spaceCalls = 0;
            CHECK(open_(&h, "\\??\\C:\\NC.TXT", rw, 0, FILE_OPEN, FILE_NO_INTERMEDIATE_BUFFERING | sync, &iosb) == STATUS_SUCCESS &&
                  spaceCalls == 0 && (lastAction & 0x0100));
            at.QuadPart = 3;
            CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 100, &at, NULL) == STATUS_SUCCESS && iosb.Information == 100);
            files[f].Size = 700;
            at.HighPart = -1;
            at.LowPart = FILE_WRITE_TO_END_OF_FILE;
            CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, data, 0, &at, NULL) == STATUS_SUCCESS && files[f].Size == 700);
            zwClose(h);
        }
        dosRemovable = 1;
        dosAttributes = 0;
        dosError = 0;
    }
    /* A free-space failure, or a sector of no bytes, refuses the open before
     * IFSMgr's open. */
    spaceError = 1;
    before = calls - closes;              /* the loop's last close is served first */
    CHECK(open_(&h, "\\??\\C:\\NC.TXT", rw, 0, FILE_OPEN, FILE_NO_INTERMEDIATE_BUFFERING | sync, &iosb) == STATUS_UNSUCCESSFUL &&
          calls - closes == before);
    spaceError = 0;
    sectorBytes = 0;
    CHECK(open_(&h, "\\??\\C:\\NC.TXT", rw, 0, FILE_OPEN, FILE_NO_INTERMEDIATE_BUFFERING | sync, &iosb) == STATUS_UNSUCCESSFUL &&
          calls - closes == before);
    sectorBytes = 512;
    /* GENERIC_WRITE (FILE_APPEND_DATA only once mapped) is accepted. */
    CHECK(open_(&h, "\\??\\C:\\NC.TXT", GENERIC_WRITE, 0, FILE_OPEN, FILE_NO_INTERMEDIATE_BUFFERING, &iosb) == STATUS_SUCCESS);
    zwClose(h);
    /* A cached open makes no drive call. */
    dosCalls = 0;
    CHECK(open_(&plain, "\\??\\C:\\NC.TXT", rw, 0, FILE_OPEN, sync, &iosb) == STATUS_SUCCESS && dosCalls == 0 &&
          !(lastAction & 0xFF00));
    at.QuadPart = 3;
    CHECK(zwWrite(plain, NULL, NULL, NULL, &iosb, data, 100, &at, NULL) == STATUS_SUCCESS);
    zwClose(plain);
}

/* A zero-length write (section 4.6): no R0_WRITEFILE, NT's position. */
static void jobZeroWrite(void)
{
    HANDLE h, async, append;
    IO_STATUS_BLOCK iosb;
    FILE_POSITION_INFORMATION position;
    LARGE_INTEGER at;
    static const LONGLONG offsets[3] = { 0, 2, 100 };
    char byte = 'x';
    int f = addFile("C:\\ZERO.TXT", "hello"), k;
    ULONG zeros = zeroCountWrites;
    CHECK(open_(&h, "\\??\\C:\\ZERO.TXT", GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    for (k = 0; k < 3; ++k) {
        at.QuadPart = offsets[k];
        iosb.Information = 77;
        CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, &byte, 0, &at, NULL) == STATUS_SUCCESS && iosb.Information == 0);
        CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
              position.CurrentByteOffset.QuadPart == offsets[k]);
    }
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, &byte, 0, NULL, NULL) == STATUS_SUCCESS);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 100);
    at.HighPart = -1;
    at.LowPart = FILE_WRITE_TO_END_OF_FILE;
    CHECK(zwWrite(h, NULL, NULL, NULL, &iosb, &byte, 0, &at, NULL) == STATUS_SUCCESS);
    CHECK(zwQuery(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS &&
          position.CurrentByteOffset.QuadPart == 5);
    zwClose(h);
    CHECK(open_(&async, "\\??\\C:\\ZERO.TXT", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN, 0, &iosb) ==
          STATUS_SUCCESS);
    at.QuadPart = 1;
    CHECK(zwWrite(async, NULL, NULL, NULL, &iosb, &byte, 0, &at, NULL) == STATUS_SUCCESS && iosb.Information == 0);
    zwClose(async);
    CHECK(open_(&append, "\\??\\C:\\ZERO.TXT", FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN,
                FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    at.QuadPart = 0;
    CHECK(zwWrite(append, NULL, NULL, NULL, &iosb, &byte, 0, &at, NULL) == STATUS_SUCCESS);
    CHECK(fileObjectOf(append)->CurrentByteOffset.QuadPart == 5);
    zwClose(append);
    CHECK(zeroCountWrites == zeros && files[f].Size == 5 && !memcmp(files[f].Data, "hello", 5));
}

/* A hosted device's uncached file (section 4.8). */
static PDEVICE_OBJECT fileDevice;
static void jobHostedUncached(void)
{
    HANDLE h;
    IO_STATUS_BLOCK iosb;
    FILE_POSITION_INFORMATION position;
    LARGE_INTEGER at;
    static union { char bytes[1024]; LONGLONG align; } buffer;
    fileDevice->SectorSize = 512;
    fileDevice->AlignmentRequirement = 3;
    CHECK(open_(&h, "\\Device\\WkFileDev", GENERIC_READ | SYNCHRONIZE, 0, FILE_OPEN,
                FILE_NO_INTERMEDIATE_BUFFERING | FILE_SYNCHRONOUS_IO_NONALERT, &iosb) == STATUS_SUCCESS);
    reads = 0;
    at.QuadPart = 0;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes, 100, &at, NULL) == STATUS_INVALID_PARAMETER && reads == 0);
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes + 1, 512, &at, NULL) == STATUS_INVALID_PARAMETER && reads == 0);
    at.QuadPart = 100;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes, 512, &at, NULL) == STATUS_INVALID_PARAMETER && reads == 0);
    at.QuadPart = 512;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes, 512, &at, NULL) == STATUS_SUCCESS && reads == 1 &&
          (seenIrpFlags & IRP_NOCACHE));
    /* The driver moved 4 bytes: the position 516 is refused next. */
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes, 512, NULL, NULL) == STATUS_INVALID_PARAMETER && reads == 1);
    position.CurrentByteOffset.QuadPart = 1000;
    CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_INVALID_PARAMETER);
    CHECK(fileObjectOf(h)->CurrentByteOffset.QuadPart == 516);
    position.CurrentByteOffset.QuadPart = 1024;
    CHECK(zwSet(h, &iosb, &position, sizeof(position), FilePositionInformation) == STATUS_SUCCESS);
    zwClose(h);
    /* A cached file of the same device: no rule, no IRP_NOCACHE. */
    CHECK(open_(&h, "\\Device\\WkFileDev", GENERIC_READ | SYNCHRONIZE, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT, &iosb) ==
          STATUS_SUCCESS);
    at.QuadPart = 3;
    CHECK(zwRead(h, NULL, NULL, NULL, &iosb, buffer.bytes + 1, 100, &at, NULL) == STATUS_SUCCESS && !(seenIrpFlags & IRP_NOCACHE));
    zwClose(h);
    fileDevice->SectorSize = 0;
    fileDevice->AlignmentRequirement = 0;
}

/* The reserved handle slot (section 4.1): invisible to every lookup and to
 * ZwClose until published. */
static void reservedHandleTests(void)
{
    ULONG_PTR value = 0;
    PVOID object = NULL, body = WkObjectCreate(16, WK_OBJECT_EVENT, NULL);
    HANDLE again, r = WkHandleReserve();
    CHECK(r != NULL && body != NULL);
    CHECK(!WkHandleLookup(r, 0, &value) && !WkHandleLookup(r, WK_HANDLE_OBJECT, &value) &&
          !WkHandleLookup(r, WK_HANDLE_RESERVED, &value));
    CHECK(!NT_SUCCESS(WkHandleReferenceObject(r, 0, 0, &object, NULL)));
    CHECK(zwClose(r) == STATUS_INVALID_HANDLE);
    again = WkHandleReserve();
    CHECK(again != r);                     /* the slot still taken */
    WkHandleCancel(again);
    WkHandleCancel(r);
    again = WkHandleReserve();
    CHECK(again == r);                     /* given back */
    WkHandlePublish(again, WK_HANDLE_OBJECT, (ULONG_PTR)body, 0);
    CHECK(WkHandleLookup(again, WK_HANDLE_OBJECT, &value) && value == (ULONG_PTR)body);
    WkHandleCancel(again);                 /* a published slot, still open, is not cancelled */
    value = 0;
    CHECK(WkHandleLookup(again, WK_HANDLE_OBJECT, &value) && value == (ULONG_PTR)body);
    CHECK(zwClose(again) == STATUS_SUCCESS);   /* drops the creation's reference: freed */
}

/* ------------------------------------------------------------------ main */

#ifdef WK_VMM_LOG_HOST_TEST
static int ifsPresent, kitOpens, kitCloses;

/* The exit callbacks make no registry call (record 0093, section 4). */

LONG WkPlatRegOpenKey(WK_HKEY root, PCSTR path, WK_HKEY *key)
{
    CHECK(root == WK_HKEY_LOCAL_MACHINE);
    CHECK(!strcmp(path, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"));
    ++kitOpens;
    *key = 1;
    return WK_ERROR_SUCCESS;
}

LONG WkPlatRegCloseKey(WK_HKEY key)
{
    CHECK(key == 1);
    ++kitCloses;
    return WK_ERROR_SUCCESS;
}

int WkVxdLoaded(const char *name)
{
    CHECK(!strcmp(name, "IFSMGR"));
    return ifsPresent;
}

VOID WkCmTraceLog(PCSTR format, ...) { (void)format; }
#ifdef WK_QA_LOG_PORT
VOID WkCmTracePort(PCSTR format, ...) { (void)format; }
VOID WkCmTraceRing(PCSTR format, ...) { (void)format; }
VOID WkCmTracePair(BOOLEAN port, BOOLEAN ring, PCSTR format, ...)
{ (void)port; (void)ring; (void)format; }
#endif
BOOLEAN WkCmTraceShutdownActive(VOID) { return FALSE; }
unsigned int WkCmTracePhysicalIf(VOID) { return 1; }

static BOOLEAN started, stopping;
static ULONG tickTimeOut, passTimeOut, passEvent;
void WkAudioShutdown(void) { }
void WkPnpShutdown(void) { }
void WkIrqStop(void) { }
void WkPnpContain(void) { CHECK(dmaExitStep++ == 0 && !irqFlags); }

PVOID WkDmaDetachDevice(PDEVICE_OBJECT pdo, BOOLEAN removal)
{
    CHECK(dmaExitStep++ == 1 && !irqFlags && !pdo && removal);
    return &detachedDma;
}
VOID WkPnpSetDmaRetire(VOID (*retire)(PDEVICE_OBJECT, BOOLEAN))
{
    CHECK(dmaExitStep++ == 2 && !irqFlags && !retire);
}
VOID WkDmaReserveStop(VOID) { CHECK(dmaExitStep++ == 3 && !irqFlags); }
/* Record 0184: the pairs are shut masked, the timer hold is let go after. */
VOID WkFpuExit(VOID) { CHECK(dmaExitStep++ == 4 && !irqFlags); }
VOID WkVxdTimerExit(ULONG token)
{
    CHECK(dmaExitStep++ == 6 && irqFlags == WK_PLAT_INTERRUPT_FLAG && token == WK_PLAT_INTERRUPT_FLAG);
}
VOID WkDmaReleaseDetached(PVOID detached)
{
    CHECK(dmaExitStep++ == 7 && irqFlags == WK_PLAT_INTERRUPT_FLAG && detached == &detachedDma);
}
static void WkVmmCancelTimeOut(ULONG id) { (void)id; }
static void WkVmmCancelEvent(ULONG id) { (void)id; }
void WkTree31Reset(void) { }
static int wakesAtSehStop, wakesAtPlatExit;
static void sehStop(void) { wakesAtSehStop = wakes; }
void WkPlat31Exit(void) { wakesAtPlatExit = wakes; }
static void format(char *line, unsigned size, const char *fmt, ...)
{ line[0] = 0; (void)size; (void)fmt; }

/* Count the shutdown restore separately from the log's own IRQ restores. */
static void exitRestore(ULONG token)
{
    CHECK(dmaExitStep++ == 5 && !irqFlags && token == WK_PLAT_INTERRUPT_FLAG);
    WkPlatRestore(token);
}

void WK_CDECL WkFileQueueLogSave(void);
#define WkPlatRestore exitRestore
#include "vmm_log_exit.inc"
#undef WkPlatRestore

static unsigned long logTime(void) { return WkPlatMilliseconds(); }
static unsigned long logDisable(void) { return WkPlatDisable(); }
static void logRestore(unsigned long token) { WkPlatRestore((ULONG)token); }

static int fileEquals(const char *name, const char *contents)
{
    int f = findFile(name);
    return f >= 0 && files[f].Size == strlen(contents) &&
           !memcmp(files[f].Data, contents, files[f].Size);
}

enum log_scenario {
    SHUTDOWN, RESTART, DEFAULT_OFF, RESTART_OFF, NO_WORKER, FAIL_WRITE, SHORT_COUNT, NO_IFS, RETIRE_BUSY, RETIRED
};

static int countOf(const char *text, const char *part)
{
    int n = 0;
    while ((text = strstr(text, part)) != NULL) { ++n; text += strlen(part); }
    return n;
}

/* Windows 95: System_Exit and Device_Reboot_Notify save nothing, AutoSave 1
 * included (the queued save never ran on 95 retail or OSR2, record 0093,
 * section 4); one line says why, and KITCHK /LOG still saves. */
static void exitSaveCase(enum log_scenario scenario)
{
    static const WK_LOG_ENV env = { logTime, logDisable, logRestore };
    static const char logPath[] = "C:\\WINDOWS\\WINWDM.LOG";
    static const char oldPath[] = "C:\\WINDOWS\\WINWDM.OLD";
    static const char offHere[] = "WINWDM: automatic log save is off on this system, use KITCHK /LOG";
    static const char offByKey[] = "WINWDM: automatic log save is off (Diagnostics\\AutoSave), use KITCHK /LOG";
    int autoSave = scenario != DEFAULT_OFF && scenario != RESTART_OFF;
    int restart = scenario == RESTART || scenario == RESTART_OFF;
    int saved = scenario == SHUTDOWN || restart || scenario == DEFAULT_OFF ||
                scenario == NO_WORKER || scenario == RETIRE_BUSY;
    int wrote = scenario != NO_IFS && scenario != RETIRED;
    ULONG beforeCalls;
    int beforeWakes, f, result;
    char ring[512];
    unsigned long total, bytes;
    WK_LOG_INFO_REPLY info;

    testLog = 1;
    WkLogInit(&env);
    WkLogSetAutoSave(autoSave);
    WkLogWrite("this run\r\n");
    addFile(logPath, "previous");
    addFile(oldPath, "older");
    if (scenario == NO_WORKER) WkFileWorkerFailed();
    ifsPresent = 1;
    logWouldBlock = 1;                  /* no file call in the exit callbacks */
    started = scenario != NO_WORKER;
    beforeCalls = calls;
    beforeWakes = wakes;

    dmaExitStep = 0;
    if (restart) WkFileQueueLogSave();            /* Device_Reboot_Notify */
    else WkStage2Exit();
    CHECK(dmaExitStep == (!restart && scenario != NO_WORKER ? 8 : 0));
    /* WkStage2Exit clears started: the case says whether it ran the teardown. */
    if (!restart && scenario != NO_WORKER)
        CHECK(wakesAtSehStop == beforeWakes && wakesAtPlatExit == beforeWakes);
    /* The exit callback itself wrote the line: the key's when AutoSave is
     * off, this system's when it is on. */
    bytes = WkLogRead(0, ring, sizeof(ring) - 1, &total);
    ring[bytes] = 0;
    CHECK(countOf(ring, "automatic log save is off") == 1);
    CHECK(countOf(ring, autoSave ? offHere : offByKey) == 1);
    WkFileQueueLogSave();                         /* duplicate notification */
    if (scenario != NO_WORKER) runWorker();       /* nothing queued for it */
    CHECK(calls == beforeCalls && wakes == beforeWakes);
    CHECK(kitOpens == 0 && kitCloses == 0);

    WkLogInfo(&info);
    CHECK(info.Saves == 0);
    CHECK(fileEquals(logPath, "previous") && fileEquals(oldPath, "older"));
    bytes = WkLogRead(0, ring, sizeof(ring) - 1, &total);
    ring[bytes] = 0;
    /* Once per run: the duplicate adds nothing. */
    CHECK(countOf(ring, "automatic log save is off") == 1);
    CHECK(strstr(ring, "log not saved") == NULL);

    /* KITCHK /LOG at task time is unchanged. */
    logWouldBlock = 0;
    ifsPresent = scenario != NO_IFS;
    logWriteFails = scenario == FAIL_WRITE;
    logShortCount = scenario == SHORT_COUNT;
    retireAtClose = scenario == RETIRE_BUSY;
    if (scenario == RETIRED) CHECK(WkLogRetire());
    beforeCalls = calls;
    result = WkLogSaveNow();
    CHECK(result == saved);
    CHECK((calls != beforeCalls) == wrote);
    WkLogInfo(&info);
    CHECK(info.Saves == (unsigned long)saved);
    if (saved) {
        f = findFile(logPath);
        CHECK(f >= 0 && files[f].Size >= 21);
        if (f >= 0) CHECK(!memcmp(files[f].Data + 11, "this run\r\n", 10));
        CHECK(fileEquals(oldPath, "previous"));
    } else {
        CHECK(fileEquals(logPath, "previous"));
        CHECK(fileEquals(oldPath, "older"));
    }
    if (scenario == SHORT_COUNT) {
        bytes = WkLogRead(0, ring, sizeof(ring) - 1, &total);
        ring[bytes] = 0;
        CHECK(info.LastSaveError == 4 && strstr(ring, "could not write WINWDM.NEW") != NULL);
    }
    /* Retire waits for a save under way and stops every later one. */
    if (scenario == RETIRE_BUSY)
        CHECK(retireRefused && WkLogRetire() && !WkLogSaveNow());
    CHECK(kitOpens == 0);
}

/* Record 0198: WkStage2Exit's two points are asked for with interrupts on and
 * before any containment, and nothing after them reaches the file. */
static int hangCalls;
static char hangLines[512];
static int hangMayWrite(void) { CHECK(dmaExitStep == 0 && irqFlags == WK_PLAT_INTERRUPT_FLAG); return 1; }
static const char *hangDirectory(void) { return "C:\\WINDOWS\\"; }
static int hangFileSystem(void) { return 1; }
static void hangLine(const char *text) { WkLogWrite(text); strcat(hangLines, text); }
static unsigned long WK_CDECL hangFileCall(WK_FILE_CALL *call)
{
    CHECK(dmaExitStep == 0 && irqFlags == WK_PLAT_INTERRUPT_FLAG);
    ++hangCalls;
    call->Eax = 32;                     /* in use: tried again at the next point */
    return 1;
}

static void hangExitCase(BOOLEAN stage2)
{
    static const WK_LOG_ENV env = { logTime, logDisable, logRestore };
    static const WK_HANG_ENV hang = { logDisable, logRestore, hangMayWrite, hangDirectory,
                                      hangFileSystem, hangLine, hangFileCall, NULL, NULL, NULL };
    testLog = 1;
    WkLogInit(&env);
    WkHangStart(&hang, "0123456789ABCDEF");
    WkHangReady();
    hangLines[0] = 0;
    started = stage2;
    dmaExitStep = 0;
    WkStage2Exit();
    CHECK(!strcmp(hangLines, stage2 ? "WINWDM: hang log point: System_Exit\r\n"
                                      "WINWDM: hang log point: System_Exit, devices shut down\r\n"
                                    : "WINWDM: hang log point: System_Exit\r\n"));
    CHECK(hangCalls == (stage2 ? 2 : 1) && dmaExitStep == (stage2 ? 8 : 0));
    dmaExitStep = 0;
    CHECK(!WkHangWrite());
    CHECK(hangCalls == (stage2 ? 2 : 1));
}

static void exitSaveTests(void)
{
    enum log_scenario scenario;

    /* Each child gets the same ready worker and a fresh one-shot latch. */
    for (scenario = SHUTDOWN; scenario <= RETIRED; ++scenario) {
        pid_t child;
        int status = 0;

        fflush(stdout);
        child = fork();
        if (!child) {
            exitSaveCase(scenario);
            fflush(stdout);
            _exit(failures ? 1 : 0);
        }
        CHECK(child > 0 && waitpid(child, &status, 0) == child &&
              WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    {
        int stage2;
        for (stage2 = 0; stage2 < 2; ++stage2) {
            pid_t child;
            int status = 0;

            fflush(stdout);
            child = fork();
            if (!child) {
                hangExitCase((BOOLEAN)stage2);
                fflush(stdout);
                _exit(failures ? 1 : 0);
            }
            CHECK(child > 0 && waitpid(child, &status, 0) == child &&
                  WIFEXITED(status) && WEXITSTATUS(status) == 0);
        }
    }
    if (!failures) printf("PASS: Windows 95 exit and restart: no automatic log save, KITCHK /LOG saves\n");
}
#endif

int main(void)
{
    WCHAR b1[64], b2[64];
    UNICODE_STRING devName, linkName;
    PDRIVER_OBJECT driver;
    PDEVICE_OBJECT device;
    long blocksBefore;
    ULONG closesBefore;
    int i;

    zwCreate = (ZW_CREATE)find("ZwCreateFile");
    ioCreate = (IO_CREATE)find("IoCreateFile");
    zwRead = (ZW_RW)find("ZwReadFile");
    zwWrite = (ZW_RW)find("ZwWriteFile");
    zwQuery = (ZW_QUERY)find("ZwQueryInformationFile");
    zwSet = (ZW_QUERY)find("ZwSetInformationFile");
    zwClose = (ZW_CLOSE)find("ZwClose");
    zwWait = (ZW_WAIT)find("ZwWaitForSingleObject");
    WkSchedInitialize();
    WkSchedPass();

    /* The model device and a link to it. */
    driver = WkIoCreateDriver((PCWSTR)u"\\Driver\\WkFileTest");
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = deviceDispatch;
    counted(&devName, "\\Device\\WkFileDev", b1);
    counted(&linkName, "\\DosDevices\\WkFile", b2);
    CHECK(WvIoCreateDevice(driver, 0, &devName, FILE_DEVICE_UNKNOWN, 0, FALSE, &device) == STATUS_SUCCESS);
    device->Flags = DO_BUFFERED_IO;
    fileDevice = device;
    CHECK(((CREATE_LINK)find("IoCreateSymbolicLink"))(&linkName, &devName) == STATUS_SUCCESS);

    /* Outside a WINWDM thread: refused. */
    {
        HANDLE h;
        IO_STATUS_BLOCK iosb;
        CHECK(open_(&h, "\\??\\C:\\A.TXT", GENERIC_READ, 0, FILE_OPEN, 0, &iosb) == STATUS_INVALID_DEVICE_STATE);
    }

    /* No worker: files of the system's refused, the image read directly,
     * the hosted half unaffected; Kernel32_Initialized makes nothing. */
    workerOffer = 0;
    WkFileStart();
    WkFileKernel32();
    CHECK(workerStarts == 0);
    addFile("C:\\WINDOWS\\SYSTEM32\\DRIVERS\\A.SYS", "MZimage");
    inThread(jobNoWorker);
    direct = 0;
    inThread(jobImage);
    CHECK(direct == 4 && imageBytes == 7);
    overReport = 100;                         /* EAX above the request: the request */
    inThread(jobImage);
    CHECK(imageBytes == 16);
    overReport = 0;
    blocksBefore = blocksOut;
    inThread(jobHostedSyncOpen);
    inThread(jobHostedDirect);
    inThread(jobHosted);
    CHECK(blocksOut == blocksBefore);

    /* Init_Complete asks for the worker and makes nothing (record 0021):
     * a request waits for its first run; the create at Kernel32_Initialized
     * refused answers it as refused. */
    workerOffer = 1;
    workerHeld = 1;
    WkFileStart();
    CHECK(workerStarts == 0 && serveFn == NULL);
    inThread(jobNativeTooEarly);           /* requested, not made */
    CHECK(NT_SUCCESS(WkSchedCreateThread(pendingOpen, NULL, NULL)));
    for (i = 0; i < 20; ++i) WkSchedPass();
    CHECK(pendingStatus == 1);
    workerCreate = 0;
    {
        int changes = workerChanges;
        WkFileKernel32();
        CHECK(WkFileWorkerStatus() == WK_FILE_WORKER_ABSENT && workerChanges == changes + 1);
    }
    workerCreate = 1;
    CHECK(workerStarts == 1 && serveFn == NULL);
    for (i = 0; i < 20 && pendingStatus == 1; ++i) WkSchedPass();
    CHECK(pendingStatus == STATUS_NOT_SUPPORTED);
    inThread(jobNativeTooEarly);              /* refused, back to WORKER_NONE */
    WkFileKernel32();
    CHECK(workerStarts == 1);                 /* none asked for: nothing made */
    /* Between Init_Complete and Kernel32_Initialized an image is read
     * directly, nothing queued; once the worker has run, through it. */
    workerHeld = 0;
    WkFileStart();
    direct = 0;
    calls = 0;
    inThread(jobImage);
    CHECK(direct == 4 && calls == 4 && imageBytes == 7);
    WkFileKernel32();
    CHECK(workerStarts == 2 && serveFn != NULL);
    WkFileKernel32();
    CHECK(workerStarts == 2);                 /* made once */
    direct = 0;
    calls = 0;
    workerHeld = 1;
    inThread(jobImage);                       /* made, not yet run: still direct */
    CHECK(direct == 4 && calls == 4 && imageBytes == 7);
    inThread(jobNativeTooEarly);              /* made, not yet run */
    workerHeld = 0;
    runWorker();                              /* its first run, as it starts */
    inThread(jobNative);
    eventPassTests();
    direct = 0;
    calls = 0;
    inThread(jobImage);
    CHECK(direct == 0 && calls == 4 && imageBytes == 7);
    overReport = 0x80000000;
    inThread(jobImage);
    CHECK(direct == 0 && imageBytes == 16);
    overReport = 0;

    /* The worker running. */
    blocksBefore = blocksOut;
    inThread(jobDispositions);
    inThread(jobXpOpen);
    inThread(jobNames);
    inThread(jobTransfers);
    inThread(jobReadEndOfFile);
    inThread(jobShortWrite);
    /* Record 0186's options. */
    {
        long blocks0 = blocksOut;
        ULONG deleted0 = deletedFiles;
        reservedHandleTests();
        CHECK(blocksOut == blocks0);
        inThread(jobCreateChecks);
        inThread(jobSupersede);
        inThread(jobDeleteOnCloseOpen);
        for (i = 0; i < 5; ++i) { WkSchedPass(); runWorker(); }
        CHECK(deletedFiles == deleted0 + 1 && findFile("C:\\DOC.TXT") < 0);
        CHECK(strstr(lastLog, "deleted by its name at its last close") != NULL);
        inThread(jobUncached);
        inThread(jobZeroWrite);
        inThread(jobHostedUncached);
    }
    CHECK(blocksOut == blocksBefore);

    /* Two threads on one synchronous handle: the second's position is taken
     * after the first's move. */
    inThread(jobOpenShared);
    workerHeld = 1;
    secondDone = 0;
    jobDone = 0;
    currentJob = jobFirstWriter;
    CHECK(NT_SUCCESS(WkSchedCreateThread(jobThread, NULL, NULL)));
    CHECK(NT_SUCCESS(WkSchedCreateThread(secondWriter, NULL, NULL)));
    for (i = 0; i < 20; ++i) WkSchedPass();
    CHECK(!jobDone && !secondDone);
    workerHeld = 0;
    for (i = 0; i < 200 && !(jobDone && secondDone); ++i) { WkSchedPass(); runWorker(); }
    CHECK(jobDone && secondDone);
    CHECK(files[findFile("C:\\SHARE.TXT")].Size == 5 && !memcmp(files[findFile("C:\\SHARE.TXT")].Data, "AAABB", 5));
    inThread(jobCloseShared);

    /* Two writers at the end, both queued before the worker runs. */
    inThread(jobOpenEnds);
    workerHeld = 1;
    CHECK(NT_SUCCESS(WkSchedCreateThread(endWriter, NULL, NULL)));
    CHECK(NT_SUCCESS(WkSchedCreateThread(endWriter, (PVOID)1, NULL)));
    for (i = 0; i < 20; ++i) WkSchedPass();
    workerHeld = 0;
    for (i = 0; i < 50; ++i) { WkSchedPass(); runWorker(); }
    /* Each pair whole after the start, in either order. */
    CHECK(files[findFile("C:\\LOG.TXT")].Size == 9 &&
          (!memcmp(files[findFile("C:\\LOG.TXT")].Data, "startxxyy", 9) ||
           !memcmp(files[findFile("C:\\LOG.TXT")].Data, "startyyxx", 9)));
    inThread(jobCloseEnds);

    /* An event given whose handle is closed and its slot taken while the
     * call waits in the worker. */
    inThread(jobOpenEvFile);
    {
        PRKEVENT ev = WkObjectCreate(sizeof(KEVENT), WK_OBJECT_OTHER, evRemove);
        unsigned char *filler = WkObjectCreate(64, WK_OBJECT_OTHER, NULL), copyOf[64];
        HANDLE fillerHandle;
        WvKeInitializeEvent(ev, NotificationEvent, TRUE);   /* set: cleared when the call begins */
        WkObjectReference(ev);                 /* the test's own, to look at it after */
        evHandle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)ev);
        memset(filler, 0xAB, 64);
        memcpy(copyOf, filler, 64);
        workerHeld = 1;
        CHECK(NT_SUCCESS(WkSchedCreateThread(evReader, NULL, NULL)));
        for (i = 0; i < 10; ++i) WkSchedPass();
        CHECK(evStatus == 1 && !ev->Header.SignalState);
        CHECK(zwClose(evHandle) == STATUS_SUCCESS && !evRemoved);
        fillerHandle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)filler);
        CHECK(fillerHandle == evHandle);       /* the slot given again */
        workerHeld = 0;
        for (i = 0; i < 50 && evStatus == 1; ++i) { WkSchedPass(); runWorker(); }
        CHECK(evStatus == STATUS_SUCCESS && ev->Header.SignalState && !evRemoved && !memcmp(filler, copyOf, 64));
        WkObjectDereference(ev);
        CHECK(evRemoved == 1);
        zwClose(fillerHandle);
    }
    inThread(jobCloseEvFile);

    /* Other DPCs run while a thread waits for the worker. */
    inThread(jobWaitWithDpc);

    /* A last reference dropped in a DPC with the worker held: the close is
     * queued, not waited for, and the request freed after it. */
    inThread(jobOpenForDrop);
    blocksBefore = blocksOut;
    closes = 0;
    workerHeld = 1;
    WvKeInitializeDpc(&dropDpc, dropRoutine, NULL);
    WvKeInsertQueueDpc(&dropDpc, NULL, NULL);
    WkSchedPass();
    CHECK(closes == 0);
    workerHeld = 0;
    runWorker();
    CHECK(closes == 1 && blocksOut < blocksBefore);

    /* A wait on a file handle closed meanwhile: the object kept for the
     * wait, which times out, and freed after it. */
    inThread(jobOpenWaited);
    blocksBefore = blocksOut;
    CHECK(NT_SUCCESS(WkSchedCreateThread(waiter, NULL, NULL)));
    for (i = 0; i < 5; ++i) WkSchedPass();
    CHECK(waitStatus == 1);
    closesBefore = closes;
    inThread(jobCloseWaited);
    CHECK(waitStatus == 1 && closes == closesBefore);
    clockMs += 50;
    for (i = 0; i < 20 && waitStatus == 1; ++i) { WkSchedTick(); WkSchedPass(); runWorker(); }
    CHECK(waitStatus == STATUS_TIMEOUT);
    for (i = 0; i < 5; ++i) { WkSchedPass(); runWorker(); }
    CHECK(closes == closesBefore + 1 && blocksOut < blocksBefore);

    /* A hosted device's file dropped in a DPC: cleanup and close come from
     * the work queue, with the object kept until they are done. */
    inThread(jobOpenHostedForDrop);
    cleanups = closesIrp = 0;
    blocksBefore = blocksOut;
    WvKeInitializeDpc(&dropDpc, dropHosted, NULL);
    WvKeInsertQueueDpc(&dropDpc, NULL, NULL);
    for (i = 0; i < 20 && closesIrp == 0; ++i) WkSchedPass();
    CHECK(cleanups == 1 && closesIrp == 1 && blocksOut < blocksBefore);
    inThread(jobHostedNoMemory);

    /* Asked for again and not yet run (the worker held): an image read is
     * made directly at once, not queued behind the worker's first run. */
    workerHeld = 1;
    WkFileWorkerFailed();
    WkFileStart();
    direct = 0;
    imageHandle = 1;
    CHECK(NT_SUCCESS(WkSchedCreateThread(imageOpen, NULL, NULL)));
    for (i = 0; i < 10 && imageHandle == 1; ++i) WkSchedPass();
    CHECK(imageHandle >= 5 && direct == 1);
    WkFileClose(imageHandle);
    workerHeld = 0;
    WkFileKernel32();

    /* A worker that runs before its create returns: the made state set
     * first is not written over, and image reads go through it at once. */
    WkFileWorkerFailed();
    WkFileStart();
    serveInCreate = 1;
    WkFileKernel32();
    serveInCreate = 0;
    direct = 0;
    calls = 0;
    workerHeld = 1;                           /* no run of the test's own */
    imageHandle = 1;
    CHECK(NT_SUCCESS(WkSchedCreateThread(imageOpen, NULL, NULL)));
    for (i = 0; i < 10; ++i) WkSchedPass();
    CHECK(imageHandle == 1 && direct == 0);   /* queued to the worker, not read directly */
    workerHeld = 0;
    for (i = 0; i < 10 && imageHandle == 1; ++i) { WkSchedPass(); runWorker(); }
    CHECK(imageHandle >= 5 && direct == 0 && calls == 1);
    CHECK((imageHandle & 0xFFFF0000UL) == HANDLE_HIGH);   /* the whole of EAX, not its low word */
    WkFileClose(imageHandle);

    closesBefore = deletedFiles;
    inThread(jobSetSystem);
    CHECK(deletedFiles == closesBefore + 1 && findFile("C:\\SET.TXT") < 0);
    inThread(jobRaised);
    inThread(jobHosted);
    CHECK(tree31Calls == 0);
#ifdef WK_VMM_LOG_HOST_TEST
    exitSaveTests();
#endif

    closeTests();

    /* Losing the worker can leave an IFSMgr file open. Its handle belongs
     * to the legacy port diagnostic because it carries an address. */
    {
        ULONG handle;

        inThread(jobOpenForDrop);
        handle = lastOpened;
        CHECK((handle & 0xFFFF0000UL) == HANDLE_HIGH);
        WkObjectDereference(lastObject);
        WkFileWorkerFailed();
        CHECK(!strcmp(lastLog, "WINWDM: no file worker: a file of the system's left open\r\n"));
#ifdef WK_QA_LOG_PORT
        {
            char expected[160];
            snprintf(expected, sizeof(expected),
                "WINWDM: no file worker: a file of the system's left open, handle %08lXh\r\n",
                (unsigned long)handle);
            CHECK(!strcmp(lastPort, expected));
        }
#endif
        WkFileClose(handle);
    }

    if (failures) { printf("vmm_file: %d failure(s) of %d checks\n", failures, checks); return 1; }
    printf("PASS: %d file checks: files of the system's through a worker of the VMM's own (dispositions, access, sharing,\n"
           "the checks before IFSMgr, names, positions, writes at the end as one request, append only, queries, waits on\n"
           "the handle and one closed while it lasts, two threads on one handle, closes from a DPC, no worker, a worker\n"
           "asked for at Init_Complete and made at Kernel32_Initialized or refused there, image reads direct until it has\n"
           "run and through it after)\n"
           "and a hosted device's (names with a suffix, links, relative opens, the driver's create result, its allocation\n"
           "size, buffered transfers, queries, cleanup and close, from the work queue after a DPC, no memory for them);\n"
           "record 0186: supersede, delete on close, uncached opens with the fixed drive's sector rule, zero-length\n"
           "writes, the create checks of both halves, the reserved handle, a hosted device's uncached rules;\n"
           "no pool block left by them.\n", checks);
    return 0;
}
