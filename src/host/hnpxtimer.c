/* KeSaveFloatingPointState and KeRestoreFloatingPointState on NT 3.1, 3.5
 * and 3.51, and ExSetTimerResolution on NT 3.5, 3.51 and 4.0: the kernel's
 * side of hnpx.h and htimerres.h, the checks at the host's start, and the
 * shutdown step (design record 0183).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hnpx.h"
#include "htimerres.h"
#include "../kernel/wkcc.h"

/* A section flag of the PE format (Microsoft PE and COFF specification); the
 * DDK's ntimage.h does not carry it. */
#ifndef IMAGE_SCN_MEM_EXECUTE
#define IMAGE_SCN_MEM_EXECUTE 0x20000000
#endif

/* The token must fit the caller's KFLOATING_SAVE (2000 DDK wdm.h: 32 bytes). */
typedef char whNpxTokenFits[sizeof(WH_NPX_TOKEN) <= 32 ? 1 : -1];

/* ------------------------------------------------------------------ */
/* The processor (record 0183, section 3.1)                            */
/* ------------------------------------------------------------------ */

static WH_NPX npx;
static KSPIN_LOCK npxLock;
static BOOLEAN npxVerified;

static unsigned long npxIrql(void *context) { (void)context; return KeGetCurrentIrql(); }

static unsigned char *npxThread(void *context)
{
    unsigned char *thread;
    (void)context;
    __asm {
        mov eax, fs:[124h]
        mov thread, eax
    }
    return thread;
}

static void *npxIdle(void *context)
{
    void *thread;
    (void)context;
    __asm {
        mov eax, fs:[12ch]
        mov thread, eax
    }
    return thread;
}

static unsigned char *npxArea(void *context)
{
    unsigned char *area;
    (void)context;
    __asm {
        mov eax, fs:[4]
        mov area, eax
    }
    return area;
}

static void *npxOwner(void *context)
{
    void *owner;
    (void)context;
    __asm {
        mov eax, fs:[2dch]
        mov owner, eax
    }
    return owner;
}

static void npxSetOwner(void *context, void *thread)
{
    (void)context;
    __asm {
        mov eax, thread
        mov fs:[2dch], eax
    }
}

static unsigned long npxCr0(void *context)
{
    unsigned long value;
    (void)context;
    __asm {
        mov eax, cr0
        mov value, eax
    }
    return value;
}

static void npxSetCr0(void *context, unsigned long value)
{
    (void)context;
    __asm {
        mov eax, value
        mov cr0, eax
    }
}

static unsigned long npxDisable(void *context)
{
    unsigned long flags;
    (void)context;
    __asm {
        pushfd
        pop eax
        mov flags, eax
        cli
    }
    return flags;
}

static void npxEnable(void *context, unsigned long flags)
{
    (void)context;
    __asm {
        mov eax, flags
        push eax
        popfd
    }
}

static void npxFnsave(void *context, unsigned char *area)
{
    (void)context;
    __asm {
        mov ecx, area
        fnsave [ecx]
        fwait
    }
}

/* fninit first: a pending exception of the state replaced is not raised. */
static void npxFrstor(void *context, const unsigned char *area)
{
    (void)context;
    __asm {
        mov ecx, area
        fninit
        frstor [ecx]
    }
}

static void *npxAllocate(void *context, unsigned long bytes) { (void)context; return ExAllocatePool(NonPagedPool, bytes); }
static void npxFree(void *context, void *block) { (void)context; ExFreePool(block); }
static unsigned long npxLockAcquire(void *context)
{
    KIRQL old;
    (void)context;
    KeAcquireSpinLock(&npxLock, &old);
    return old;
}
static void npxLockRelease(void *context, unsigned long old) { (void)context; KeReleaseSpinLock(&npxLock, (KIRQL)old); }

static const WH_NPX_OPS npxOps = {
    NULL, npxIrql, npxThread, npxIdle, npxArea, npxOwner, npxSetOwner, npxCr0, npxSetCr0, npxDisable, npxEnable,
    npxFnsave, npxFrstor, npxAllocate, npxFree, npxLockAcquire, npxLockRelease
};

static NTSTATUS NTAPI keSaveFloatingPointState(PVOID save)
{
    return (NTSTATUS)WhNpxSave(&npx, &npxOps, (WH_NPX_TOKEN *)save);
}

static NTSTATUS NTAPI keRestoreFloatingPointState(PVOID save)
{
    NTSTATUS status = (NTSTATUS)WhNpxRestore(&npx, &npxOps, (WH_NPX_TOKEN *)save);
    static LONG logged;
    if (!NT_SUCCESS(status) && !WK_XCHG(&logged, 1))
        WhLog("host: KeRestoreFloatingPointState refused a save it does not know\n");
    return status;
}

/* ------------------------------------------------------------------ */
/* The checks at the host's start (record 0183, section 3.4)           */
/* ------------------------------------------------------------------ */

#define NPX_MARKER 0x067f               /* all exceptions masked, 53-bit, round down */

typedef struct {
    KEVENT Go, Ready, Spilled;
    PVOID Object;
    volatile BOOLEAN Abort, AbortB;     /* the thread could not be referenced: end at once */
    WH_NPX_PROBE Probe;
    unsigned int Result;
} NPX_PROBE;

typedef NTSTATUS (NTAPI *NPX_CREATE)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
static NPX_CREATE npxCreate;

static WH_WAIT_HANDLE npxWaitHandle;    /* NtWaitForSingleObject, exported by every NT release */

/* A thread of the checks. The handle stays open until npxJoin, so a thread
 * that could not be referenced is still waited for by its handle. */
static PVOID npxStart(PKSTART_ROUTINE routine, PVOID context, PHANDLE handle)
{
    PVOID object = NULL;
    *handle = NULL;
    if (!NT_SUCCESS(npxCreate(handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, routine, context))) {
        *handle = NULL;
        return NULL;
    }
    if (!NT_SUCCESS(ObReferenceObjectByHandle(*handle, SYNCHRONIZE, NULL, KernelMode, &object, NULL))) object = NULL;
    return object;
}

/* Waits for the thread's end, by its object or else by its handle. */
static void npxJoin(PVOID object, HANDLE handle)
{
    if (object) {
        KeWaitForSingleObject(object, Executive, KernelMode, FALSE, NULL);
        ObDereferenceObject(object);
    } else if (handle) {
        WhWaitForHandle(npxWaitHandle, handle);
    }
    if (handle) ZwClose(handle);
}

/* B: once A waits, an x87 instruction of B's own; then A's state as the
 * kernel left it, read only. */
static VOID NTAPI npxProbeB(PVOID context)
{
    NPX_PROBE *probe = context;
    const WH_NPX_ROW *row = npx.Row;
    unsigned char *area = (unsigned char *)probe->Probe.Stack - WH_NPX_AREA;
    LARGE_INTEGER delay;
    KeWaitForSingleObject(&probe->Ready, Executive, KernelMode, FALSE, NULL);
    if (probe->AbortB) PsTerminateSystemThread(STATUS_SUCCESS);
    delay.QuadPart = -200000;          /* 20 ms: A is waiting by then */
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
    __asm {
        fninit
        fld1
        fstp st(0)
    }
    probe->Probe.SpilledState = ((volatile unsigned char *)probe->Object)[row->StateAt];
    probe->Probe.SpilledControl = (unsigned short)(area[0] | area[1] << 8);
    KeSetEvent(&probe->Spilled, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID NTAPI npxProbeA(PVOID context)
{
    NPX_PROBE *probe = context;
    WH_NPX_PROBE *p = &probe->Probe;
    const WH_NPX_ROW *row = npx.Row;
    unsigned short marker = NPX_MARKER, control = 0;
    unsigned long flags;
    unsigned int attempt;
    WH_NPX_TOKEN token;
    KeWaitForSingleObject(&probe->Go, Executive, KernelMode, FALSE, NULL);
    if (probe->Abort) PsTerminateSystemThread(STATUS_SUCCESS);
    p->ThreadObject = probe->Object;
    p->PcrThread = npxThread(NULL);
    p->PcrArea = npxArea(NULL);
    p->Stack = *(PVOID *)((PUCHAR)probe->Object + row->StackAt);
    p->Cr0 = npxCr0(NULL);
    p->AreaCr0 = whNpxAreaCr0(p->PcrArea);
    p->Marker = marker;
    probe->Result = WhNpxJudge(row, p, 1);
    if (probe->Result) PsTerminateSystemThread(STATUS_SUCCESS);
    for (attempt = 0; attempt < 4; ++attempt) {
        PVOID b;
        HANDLE bHandle;
        KeResetEvent(&probe->Ready);
        KeResetEvent(&probe->Spilled);
        p->SpilledState = 0;
        __asm {
            fninit
            fldcw marker
        }
        flags = npxDisable(NULL);
        p->LoadedState = ((volatile unsigned char *)probe->Object)[row->StateAt];
        p->LoadedOwner = npxOwner(NULL);
        p->LoadedCr0 = npxCr0(NULL);
        npxEnable(NULL, flags);
        probe->AbortB = FALSE;
        b = npxStart(npxProbeB, probe, &bHandle);
        if (!bHandle) break;
        if (!b) {
            /* B cannot be read: told to end, and waited for. */
            probe->AbortB = TRUE;
            KeSetEvent(&probe->Ready, IO_NO_INCREMENT, FALSE);
            npxJoin(NULL, bHandle);
            break;
        }
        KeSetEvent(&probe->Ready, IO_NO_INCREMENT, FALSE);
        KeWaitForSingleObject(&probe->Spilled, Executive, KernelMode, FALSE, NULL);
        npxJoin(b, bHandle);
        __asm fnstcw control
        p->Reloaded = control;
        if (p->SpilledState) break;
    }
    probe->Result = WhNpxJudge(row, p, 0);
    if (probe->Result) PsTerminateSystemThread(STATUS_SUCCESS);
    /* Step 5, the first write by the design. */
    if (!NT_SUCCESS(keSaveFloatingPointState(&token))) {
        probe->Result = 5;
        PsTerminateSystemThread(STATUS_SUCCESS);
    }
    __asm {
        fld1
        fstp st(0)
    }
    if (!NT_SUCCESS(keRestoreFloatingPointState(&token))) probe->Result = 5;
    __asm fnstcw control
    if (control != NPX_MARKER) probe->Result = 5;
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* At the host's start, before any hosted driver is loaded (WhWdmInit). */
VOID WhNpxInit(PIMAGE_NT_HEADERS nt)
{
    static NPX_PROBE probe;
    PVOID a;
    HANDLE aHandle;
    KeInitializeSpinLock(&npxLock);
    npx.Row = WhNpxRow(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.SizeOfImage, nt->OptionalHeader.CheckSum);
    npxCreate = (NPX_CREATE)WhSystemRoutine("PsCreateSystemThread");
    npxWaitHandle = (WH_WAIT_HANDLE)WhSystemRoutine("NtWaitForSingleObject");
    if (!npx.Row || !npxCreate || !npxWaitHandle || KeGetCurrentIrql() != PASSIVE_LEVEL) {
        npx.Row = NULL;
        if (WhNtVersion < 0x0400)
            WhLog("host: floating point state refused for kernel %08x %08x: no verified row\n",
                  nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
        return;
    }
    KeInitializeEvent(&probe.Go, NotificationEvent, FALSE);
    KeInitializeEvent(&probe.Ready, NotificationEvent, FALSE);
    KeInitializeEvent(&probe.Spilled, NotificationEvent, FALSE);
    probe.Result = 1;
    probe.Abort = FALSE;
    a = npxStart(npxProbeA, &probe, &aHandle);
    probe.Object = a;
    probe.Abort = !a;
    if (aHandle) {
        KeSetEvent(&probe.Go, IO_NO_INCREMENT, FALSE);
        npxJoin(a, aHandle);        /* A has joined B before it ends */
    }
    npxVerified = a && !probe.Result;
    if (!npxVerified) npx.Row = NULL;
    WhLog("host: floating point state for kernel %08x %08x %s (step %u)\n", nt->FileHeader.TimeDateStamp,
          nt->OptionalHeader.CheckSum, npxVerified ? "is the host's" : "refused", probe.Result);
}

BOOLEAN WhNpxAvailable(VOID) { return npxVerified; }

/* ------------------------------------------------------------------ */
/* Timer resolution (record 0183, section 4)                           */
/* ------------------------------------------------------------------ */

typedef NTSTATUS (NTAPI *TIMER_SET)(ULONG desired, BOOLEAN set, PULONG actual);
typedef NTSTATUS (NTAPI *TIMER_QUERY)(PULONG maximum, PULONG minimum, PULONG current);

static WH_TIMERRES timer;
static const WH_TIMERRES_ROW *timerRow;
static PUCHAR timerBase;
static PIMAGE_NT_HEADERS timerHeaders;
static KEVENT timerEvent;
static BOOLEAN timerPublished;

static BOOLEAN timerContext(void)
{
    return KeGetCurrentIrql() == PASSIVE_LEVEL && IoGetCurrentProcess() == PsInitialSystemProcess;
}

static long timerSet(void *context, unsigned long desired, int set, unsigned long *actual)
{
    ULONG answer = 0;
    NTSTATUS status;
    (void)context;
    if (!timerContext()) {
        WhLog("host: timer resolution: a call outside the System process at PASSIVE_LEVEL refused\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    status = ((TIMER_SET)(timerBase + timerRow->SetStub))(desired, (BOOLEAN)(set != 0), &answer);
    *actual = answer;
    return status;
}

static long timerQuery(void *context, unsigned long *maximum, unsigned long *minimum, unsigned long *current)
{
    ULONG max = 0, min = 0, cur = 0;
    NTSTATUS status;
    (void)context;
    if (!timerContext()) return STATUS_INVALID_DEVICE_STATE;
    status = ((TIMER_QUERY)(timerBase + timerRow->QueryStub))(&max, &min, &cur);
    *maximum = max;
    *minimum = min;
    *current = cur;
    return status;
}

static const WH_TIMERRES_OPS timerOps = { NULL, timerSet, timerQuery };

static const unsigned char *timerBytes(void *context, unsigned long rva, unsigned long bytes)
{
    (void)context;
    return rva < timerHeaders->OptionalHeader.SizeOfImage &&
           bytes <= timerHeaders->OptionalHeader.SizeOfImage - rva ? timerBase + rva : NULL;
}

static int timerExecutable(void *context, unsigned long rva, unsigned long bytes)
{
    PIMAGE_SECTION_HEADER section = IMAGE_FIRST_SECTION(timerHeaders);
    ULONG i, size;
    (void)context;
    for (i = 0; i < timerHeaders->FileHeader.NumberOfSections; ++i, ++section) {
        size = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        if (rva >= section->VirtualAddress && rva - section->VirtualAddress < size &&
            bytes <= size - (rva - section->VirtualAddress))
            return (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0;
    }
    return 0;
}

static ULONG timerRva(PVOID address)
{
    return address ? (ULONG)((PUCHAR)address - timerBase) : 0;
}

/* At the host's start: after the System call machinery (systemFactoryInit),
 * before WhBusInit starts any hosted driver (record 0183, section 4.2,
 * "The start"). On DriverEntry's own thread. */
VOID WhTimerResInit(BOOLEAN systemReady)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe"), *hal = WhFindModule("hal.dll");
    WH_TIMERRES_IMAGE image;
    unsigned long max = 0, min = 0, cur = 0;
    unsigned int step;
    if (!kernel || !hal || !timerContext()) return;
    timerBase = kernel->Base;
    timerHeaders = WhImageHeaders(kernel->Base);
    timerRow = WhTimerResRow(timerHeaders->FileHeader.TimeDateStamp, timerHeaders->OptionalHeader.SizeOfImage,
                             timerHeaders->OptionalHeader.CheckSum);
    image.Context = NULL;
    image.Base = (unsigned long)timerBase;
    image.Size = timerHeaders->OptionalHeader.SizeOfImage;
    image.Bytes = timerBytes;
    image.Executable = timerExecutable;
    image.CloseRva = timerRva(WhDirectKernelRoutine("ZwClose"));
    image.NtCloseRva = timerRva(WhDirectKernelRoutine("NtClose"));
    image.Routines[0] = (unsigned long)WhModuleExport(hal, "HalSetTimeIncrement", 0, FALSE);
    image.Routines[1] = (unsigned long)WhModuleExport(hal, "ExAcquireFastMutex", 0, FALSE);
    image.Routines[2] = (unsigned long)WhModuleExport(hal, "ExReleaseFastMutex", 0, FALSE);
    image.Descriptor = timerRow && timerRow->Descriptor ?
        (const unsigned long *)WhSystemData("KeServiceDescriptorTable", 16) : NULL;
    step = timerRow && image.CloseRva && image.NtCloseRva && image.Routines[0] &&
           image.Routines[1] && image.Routines[2] ?
           WhTimerResCheck(timerRow, &image) : 1;
    if (!step && (timerQuery(NULL, &max, &min, &cur) < 0 || max != KeQueryTimeIncrement() || min > cur || cur > max))
        step = 5;
    if (!step && !systemReady) step = 6;
    if (step) {
        if (WhNtVersion >= 0x0350)
            WhLog("host: ExSetTimerResolution keeps the clock's period for kernel %08x %08x, HAL %08x %08x (step %u)\n",
                  timerHeaders->FileHeader.TimeDateStamp, timerHeaders->OptionalHeader.CheckSum,
                  WhImageHeaders(hal->Base)->FileHeader.TimeDateStamp, WhImageHeaders(hal->Base)->OptionalHeader.CheckSum,
                  step);
        timerRow = NULL;
        return;
    }
    timer.Maximum = max;
    timer.Current = cur;
    KeInitializeEvent(&timerEvent, SynchronizationEvent, TRUE);
    timerPublished = TRUE;
    WhLog("host: ExSetTimerResolution through the kernel's own services, increments %lu..%lu, now %lu\n", min, max, cur);
}

typedef struct {
    ULONG Desired, Answer;
    BOOLEAN Set;
} TIMER_CALL;

/* Takes the event, and checks the context again before any state changes:
 * refused, the event is free and nothing is changed. */
static NTSTATUS timerEnter(void)
{
    KeWaitForSingleObject(&timerEvent, Executive, KernelMode, FALSE, NULL);
    if (timerContext()) return STATUS_SUCCESS;
    KeSetEvent(&timerEvent, IO_NO_INCREMENT, FALSE);
    WhLog("host: timer resolution: work left the System process or PASSIVE_LEVEL, refused\n");
    return STATUS_INVALID_DEVICE_STATE;
}

static NTSTATUS timerWork(PVOID context)
{
    TIMER_CALL *call = context;
    NTSTATUS status;
    if (!timerContext()) {
        WhLog("host: timer resolution: work found outside the System process at PASSIVE_LEVEL\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    status = timerEnter();
    if (status != STATUS_SUCCESS) return status;
    call->Answer = WhTimerResStep(&timer, &timerOps, call->Desired, call->Set);
    KeSetEvent(&timerEvent, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static ULONG NTAPI exSetTimerResolution(ULONG desired, BOOLEAN set)
{
    static LONG loggedLevel, loggedHandoff;
    TIMER_CALL call;
    if (KeGetCurrentIrql() > APC_LEVEL) {
        if (!WK_XCHG(&loggedLevel, 1)) WhLog("host: ExSetTimerResolution above APC_LEVEL changes nothing\n");
        return timer.Current;
    }
    call.Desired = desired;
    call.Set = set;
    call.Answer = timer.Current;
    if (!NT_SUCCESS(WhRunOnNewThread(timerWork, &call))) {
        if (!WK_XCHG(&loggedHandoff, 1)) WhLog("host: ExSetTimerResolution: no thread for the call\n");
        return timer.Current;
    }
    return call.Answer;
}

static NTSTATUS timerShutdownWork(PVOID context)
{
    NTSTATUS status;
    (void)context;
    if (!timerContext()) return STATUS_INVALID_DEVICE_STATE;
    status = timerEnter();
    if (status != STATUS_SUCCESS) return status;
    status = (NTSTATUS)WhTimerResShutdownStep(&timer, &timerOps);
    KeSetEvent(&timerEvent, IO_NO_INCREMENT, FALSE);
    return status;
}

/* In IRP_MJ_SHUTDOWN at APC_LEVEL or below, before either shutdown path
 * (record 0183, section 4.2, "Shutdown"): admission closed, then one
 * bounded release attempt. Where the routine was never published the host
 * has set nothing, so there is nothing to release and nothing to log. */
VOID WhTimerResShutdown(VOID)
{
    NTSTATUS status;
    WK_XCHG(&timer.Closed, 1);
    if (!timerPublished) return;
    status = WhRunOnNewThreadBounded(timerShutdownWork, NULL, 5);
    /* STATUS_TIMEOUT is a success code: the release did not finish in time. */
    if (status != STATUS_SUCCESS) WhLog("host: shutdown: timer resolution not released (%08x)\n", status);
}

/* The resolver (hexport.c), before the shared answers of WkSvcExports. */
PVOID WhNpxTimerLookup(const char *name)
{
    if (npxVerified && !WhStrICmp(name, "KeSaveFloatingPointState")) return (PVOID)keSaveFloatingPointState;
    if (npxVerified && !WhStrICmp(name, "KeRestoreFloatingPointState")) return (PVOID)keRestoreFloatingPointState;
    if (timerPublished && !WhStrICmp(name, "ExSetTimerResolution")) return (PVOID)exSetTimerResolution;
    return NULL;
}
