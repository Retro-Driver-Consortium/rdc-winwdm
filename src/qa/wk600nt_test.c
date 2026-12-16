/* Windows 2000 primitives and the NT backend readiness gate.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "../kernel/wdm600.h"
#include "../kernel/wkmodquery.h"   /* its bounds; wk600nt.c holds the reader under test */

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *));
VOID Wk600BuildBarrierThunk(UCHAR *code, ULONG slotAddress, ULONG setEvent);
BOOLEAN Wk600NtReady(VOID);

static unsigned checks, failures, criticalDepth, nativeFlushes;
static KAFFINITY activeMask, queuedMask, completedMask;
static KIRQL irql;
static const char *missing;
static BOOLEAN nativeFlush;
static PKDPC queuedMarker;
static PKDEFERRED_ROUTINE markerRoutine;
static PVOID markerContext;
static CCHAR targetCpu;
static KDPC_IMPORTANCE markerImportance;

#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

KAFFINITY KeQueryActiveProcessors(VOID) { return activeMask; }
static unsigned poolBlocks;
PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    (void)type; (void)tag;
    ++poolBlocks;
    return malloc(bytes);
}
VOID ExFreePool(PVOID block) { --poolBlocks; free(block); }
VOID ObfDereferenceObject(PVOID object) { (void)object; }
/* The current thread: on 2000 and XP its KernelApcDisable counts down for
 * each critical region and each kernel mutex held (mutexesHeld). */
static ULONG thread[0x80];
static unsigned mutexesHeld, guardedDepth, fieldOffset = 0xD0;
static void syncThread(void)
{
    memset(thread, 0, sizeof(thread));
    thread[fieldOffset / 4] = (ULONG)-(LONG)(criticalDepth + mutexesHeld);
}
VOID KeEnterCriticalRegion(VOID) { ++criticalDepth; syncThread(); }
VOID KeLeaveCriticalRegion(VOID) { --criticalDepth; syncThread(); }
PKTHREAD KeGetCurrentThread(VOID) { return (PKTHREAD)thread; }
VOID KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
VOID KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }

static KIRQL NTAPI currentIrql(VOID) { return irql; }
static KIRQL NTAPI raiseToDpc(VOID)
{
    KIRQL old = irql;
    irql = DISPATCH_LEVEL;
    return old;
}
static VOID NTAPI lowerIrql(KIRQL old) { irql = old; }
static VOID NTAPI flushNative(VOID) { ++nativeFlushes; }
/* KeAreApcsDisabled as each system answers it: XP's tests the thread's
 * critical-region count, Server 2003's the combined critical and guarded
 * count, and on 2000 WKW120.SYS serves one that reads IRQL alone. */
enum { APC_NONE, APC_IRQL_ONLY, APC_XP, APC_2003 };
static int apcExport = APC_XP;
static BOOLEAN NTAPI apcXp(VOID) { return criticalDepth + mutexesHeld != 0; }
static BOOLEAN NTAPI apc2003(VOID) { return criticalDepth + mutexesHeld + guardedDepth != 0; }
static BOOLEAN NTAPI apcIrqlOnly(VOID) { return irql >= APC_LEVEL; }
static VOID NTAPI enterGuarded(VOID) { ++guardedDepth; }
static VOID NTAPI leaveGuarded(VOID) { --guardedDepth; }
/* KeEnterCriticalRegion's code: 2000's (dec dword [eax+0D0h]), XP's
 * (0D4h), 2003's (dec word [eax+70h]), a hooked entry (jmp), or none (the
 * lookup answers a name string). The code lies in a fake loaded kernel
 * image, kernelImage, whose headers name the system's version, and which
 * ZwQuerySystemInformation names as the first module. */
static const UCHAR enter2000[13] = { 0x64, 0xA1, 0x24, 0x01, 0x00, 0x00, 0xFF, 0x88, 0xD0, 0x00, 0x00, 0x00, 0xC3 };
static const UCHAR enterXp[13] = { 0x64, 0xA1, 0x24, 0x01, 0x00, 0x00, 0xFF, 0x88, 0xD4, 0x00, 0x00, 0x00, 0xC3 };
static const UCHAR enter2003[13] = { 0x64, 0xA1, 0x24, 0x01, 0x00, 0x00, 0x66, 0xFF, 0x48, 0x70, 0xC3, 0x90, 0x90 };
static const UCHAR enterHooked[13] = { 0xE9, 0x10, 0x20, 0x30, 0x40, 0x00, 0xFF, 0x88, 0xD0, 0x00, 0x00, 0x00, 0xC3 };
static const UCHAR *enterCode;
static UCHAR kernelImage[0x2000], outsideImage[16];
static BOOLEAN queryPresent, queryFails, queryEmpty;
static unsigned queryCalls, queryGrows;   /* calls made; reads still answered "longer" by 8 KB (modules loaded) */
static ULONG queryFirstLength, queryLastLength;
static BOOLEAN queryShort;   /* a success whose length holds the header only, the count still 1 */
static ULONG moduleSize = sizeof(kernelImage);

typedef struct {
    HANDLE Section;
    PVOID MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    UCHAR FullPathName[256];
} MODULE_ENTRY;
typedef struct { ULONG Count; MODULE_ENTRY Modules[1]; } MODULE_LIST;

static NTSTATUS NTAPI querySystem(ULONG kind, PVOID buffer, ULONG length, PULONG returned)
{
    MODULE_LIST *list = (MODULE_LIST *)buffer;
    CHECK(kind == 11 && irql == PASSIVE_LEVEL);
    if (!queryCalls++) queryFirstLength = buffer ? length : 0;
    queryLastLength = buffer ? length : 0;
    /* As Windows 2000 answers (issue 0009): no size for a buffer that cannot hold the count. */
    if (!buffer || length < sizeof(ULONG)) return STATUS_INFO_LENGTH_MISMATCH;
    *returned = sizeof(MODULE_LIST);
    if (length < sizeof(MODULE_LIST)) return STATUS_INFO_LENGTH_MISMATCH;
    if (queryFails) {   /* the list grew past the slack, every time */
        *returned = length + 0x2000;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (queryGrows) {
        --queryGrows;
        *returned = length + 0x2000;
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    memset(list, 0, sizeof(*list));
    if (queryEmpty) return STATUS_SUCCESS;   /* a list of no modules */
    list->Count = 1;
    list->Modules[0].ImageBase = kernelImage;
    list->Modules[0].ImageSize = moduleSize;
    if (queryShort) *returned = offsetof(MODULE_LIST, Modules);
    return STATUS_SUCCESS;
}

static void put16(UCHAR *p, unsigned v) { p[0] = (UCHAR)v; p[1] = (UCHAR)(v >> 8); }
static void put32(UCHAR *p, ULONG v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

/* The kernel at Windows 5.MINOR with CODE at RVA 0x1000 in a section of
 * FLAGS (0x68000020: .text, code, executable, not paged). */
static void useKernel(unsigned minor, const UCHAR *code, ULONG flags)
{
    memset(kernelImage, 0, sizeof(kernelImage));
    put16(kernelImage, 0x5A4D);
    put32(kernelImage + 0x3C, 0x80);
    put32(kernelImage + 0x80, 0x4550);
    put16(kernelImage + 0x84, 0x14C);
    put16(kernelImage + 0x86, 1);
    put16(kernelImage + 0x94, 0xE0);
    put16(kernelImage + 0x98, 0x10B);
    put16(kernelImage + 0x98 + 40, 5);
    put16(kernelImage + 0x98 + 42, minor);
    memcpy(kernelImage + 0x178, ".text", 5);
    put32(kernelImage + 0x178 + 8, 0x100);
    put32(kernelImage + 0x178 + 12, 0x1000);
    put32(kernelImage + 0x178 + 36, flags);
    memcpy(kernelImage + 0x1000, code, 13);
    enterCode = kernelImage + 0x1000;
    queryPresent = TRUE;
}
static VOID NTAPI targetDpc(PKDPC dpc, CCHAR cpu) { (void)dpc; targetCpu = cpu; }

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signaled)
{
    CHECK(type == NotificationEvent && !signaled);
    event->Header.SignalState = signaled;
}

LONG KeSetEvent(PKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    CHECK(increment == 0 && !wait);
    event->Header.SignalState = TRUE;
    return 0;
}

VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    CHECK(!queuedMarker);
    (void)dpc;
    markerRoutine = routine;
    markerContext = context;
    targetCpu = -1;
    markerImportance = HighImportance;
}

VOID KeSetImportanceDpc(PKDPC dpc, KDPC_IMPORTANCE importance)
{
    (void)dpc;
    markerImportance = importance;
}

BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID first, PVOID second)
{
    CHECK(!queuedMarker && !first && !second);
    CHECK(targetCpu >= 0 && targetCpu < 32 && ((activeMask >> targetCpu) & 1));
    queuedMarker = dpc;
    return TRUE;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    KAFFINITY bit = targetCpu >= 0 && targetCpu < 32 ? (KAFFINITY)1 << targetCpu : 0;
    CHECK(queuedMarker && markerContext == object && (queuedMask & bit));
    CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout);
    if (markerImportance != HighImportance) {
        completedMask |= queuedMask & bit;
        queuedMask &= ~bit;
    }
    markerRoutine(queuedMarker, markerContext, NULL, NULL);
    queuedMarker = NULL;
    CHECK(((PKEVENT)object)->Header.SignalState && markerImportance == MediumImportance);
    return STATUS_SUCCESS;
}

static const char *const required[] = {
    "ExAcquireFastMutexUnsafe", "ExReleaseFastMutexUnsafe", "ExInterlockedFlushSList",
    "KeEnterCriticalRegion", "KeLeaveCriticalRegion", "KeInitializeDpc", "IoGetStackLimits",
    "ExAcquireResourceExclusiveLite", "ExAcquireResourceSharedLite", "ExAcquireSharedWaitForExclusive"
};


static PVOID NTAPI lookup(const char *name)
{
    unsigned i;
    if (missing && !strcmp(name, missing)) return NULL;
    if (!strcmp(name, "KeFlushQueuedDpcs")) return nativeFlush ? (PVOID)flushNative : NULL;
    if (!strcmp(name, "KeSetTargetProcessorDpc")) return (PVOID)targetDpc;
    CHECK(strcmp(name, "KeSetSystemAffinityThread") && strcmp(name, "KeRevertToUserAffinityThread"));
    if (!strcmp(name, "KeGetCurrentIrql")) return (PVOID)currentIrql;
    if (!strcmp(name, "KeRaiseIrqlToDpcLevel")) return (PVOID)raiseToDpc;
    if (!strcmp(name, "KeLowerIrql")) return (PVOID)lowerIrql;
    if (!strcmp(name, "KeAreApcsDisabled"))
        return apcExport == APC_XP ? (PVOID)apcXp : apcExport == APC_2003 ? (PVOID)apc2003 :
               apcExport == APC_IRQL_ONLY ? (PVOID)apcIrqlOnly : NULL;
    if (apcExport == APC_2003 && !strcmp(name, "KeEnterGuardedRegion")) return (PVOID)enterGuarded;
    if (apcExport == APC_2003 && !strcmp(name, "KeLeaveGuardedRegion")) return (PVOID)leaveGuarded;
    if (enterCode && !strcmp(name, "KeEnterCriticalRegion")) return (PVOID)enterCode;
    if (!strcmp(name, "ZwQuerySystemInformation")) return queryPresent ? (PVOID)querySystem : NULL;
    for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i)
        if (!strcmp(name, required[i])) return (PVOID)required[i];
    return NULL;
}


static void flushCase(KAFFINITY mask)
{
    activeMask = queuedMask = mask;
    completedMask = 0;
    Wk600NtSetLookup(lookup);
    CHECK(Wk600NtReady());
    Wk600FlushQueuedDpcs();
    CHECK(completedMask == mask && !queuedMask && !nativeFlushes);
}

/* Whether the load probe took the thread's field: with no exported
 * routine, a kernel mutex held outside the supplement is seen only through
 * the field. */
static BOOLEAN fieldTaken(void)
{
    BOOLEAN seen;
    int system = apcExport;
    apcExport = APC_NONE;
    Wk600NtSetLookup(lookup);
    ++mutexesHeld;
    syncThread();
    seen = Wk600NormalApcsDisabled();
    --mutexesHeld;
    syncThread();
    Wk600NtSetLookup(NULL);
    apcExport = system;
    return seen;
}

/* One system's KeAreApcsDisabled as the portable table serves it: entered
 * and left at PASSIVE_LEVEL, a kernel mutex held outside the supplement, and
 * a raised IRQL alone (normal APCs are then held off, but the call answers
 * from the thread's count, as Windows XP's does). */
static void apcSystem(int system, BOOLEAN seesMutex)
{
    apcExport = system;
    syncThread();
    Wk600NtSetLookup(lookup);
    CHECK(Wk600NtReady() && irql == PASSIVE_LEVEL && !Wk600NormalApcsDisabled());
    CHECK(Wk600CriticalRegion(1) == 1 && criticalDepth == 1 && Wk600NormalApcsDisabled());
    CHECK(Wk600CriticalRegion(1) && criticalDepth == 2 && Wk600NormalApcsDisabled());
    Wk600CriticalRegion(-1);
    CHECK(!Wk600CriticalRegion(-1) && !criticalDepth && !Wk600NormalApcsDisabled());
    ++mutexesHeld;
    syncThread();
    CHECK(Wk600NormalApcsDisabled() == seesMutex);
    --mutexesHeld;
    syncThread();
    CHECK(!Wk600NormalApcsDisabled());
    irql = APC_LEVEL;
    CHECK(!Wk600NormalApcsDisabled());
    irql = PASSIVE_LEVEL;
    Wk600NtSetLookup(NULL);
}

static void apcCases(void)
{
    /* XP: the system's own routine. The probe does not run on XP. */
    enterCode = NULL;
    apcSystem(APC_XP, TRUE);
    useKernel(1, enterXp, 0x68000020);
    fieldOffset = 0xD4;
    apcSystem(APC_XP, TRUE);
    CHECK(!fieldTaken());
    fieldOffset = 0xD0;
    /* 2000 (the verified body), with WKW120.SYS's IRQL-only routine present
     * and absent: the thread's field. */
    useKernel(0, enter2000, 0x68000020);
    CHECK(fieldTaken());
    apcSystem(APC_IRQL_ONLY, TRUE);
    apcSystem(APC_NONE, TRUE);
    /* What leaves the probe out on 2000: a hooked entry, the code outside
     * the kernel image, a section that is not executable or is discardable,
     * no ZwQuerySystemInformation, another version, a raised IRQL at load. */
    useKernel(0, enterHooked, 0x68000020);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x68000020);
    memcpy(outsideImage, enter2000, 13);
    enterCode = outsideImage;
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x40000040);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0xE2000020);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x68000020);
    queryPresent = FALSE;
    CHECK(!fieldTaken());
    useKernel(2, enter2000, 0x68000020);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x68000020);   /* the 13 bytes cross the section's end */
    put32(kernelImage + 0x178 + 8, 8);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x68000020);   /* no PE signature */
    put32(kernelImage + 0x80, 0x4551);
    CHECK(!fieldTaken());
    useKernel(0, enter2000, 0x68000020);   /* the module list cannot be read: a bounded number of reads */
    (void)WkModQueryList;
    queryFails = TRUE;
    queryCalls = 0;
    CHECK(!fieldTaken() && !poolBlocks && queryCalls == 1 + WK_MODQUERY_TRIES);
    queryFails = FALSE;
    useKernel(0, enter2000, 0x68000020);   /* the size from a one-ULONG buffer, as 2000 gives it */
    queryCalls = 0;
    CHECK(fieldTaken() && !poolBlocks && queryCalls == 2 && queryFirstLength == sizeof(ULONG) &&
          queryLastLength == sizeof(MODULE_LIST) + WK_MODQUERY_SLACK);
    useKernel(0, enter2000, 0x68000020);   /* a length that does not hold the first entry: not read */
    queryShort = TRUE;
    CHECK(!fieldTaken() && !poolBlocks);
    queryShort = FALSE;
    useKernel(0, enter2000, 0x68000020);   /* the list outgrew the slack once: read again at its size */
    queryGrows = 1;
    queryCalls = 0;
    CHECK(fieldTaken() && !poolBlocks && queryCalls == 3);
    /* Headers the probe refuses before the routine is read, and an empty
     * module list: no offset, and the list's pool block freed each time. */
    useKernel(0, enter2000, 0x68000020);   /* an image shorter than its headers */
    moduleSize = 0x300;
    CHECK(!fieldTaken() && !poolBlocks);
    moduleSize = sizeof(kernelImage);
    useKernel(0, enter2000, 0x68000020);   /* the PE offset past the first page */
    put32(kernelImage + 0x3C, 0x1800);
    CHECK(!fieldTaken() && !poolBlocks);
    useKernel(0, enter2000, 0x68000020);   /* an optional header below 0x60 bytes */
    put16(kernelImage + 0x94, 0x40);
    CHECK(!fieldTaken() && !poolBlocks);
    useKernel(0, enter2000, 0x68000020);   /* the section table past the first page */
    put16(kernelImage + 0x94, 0xF00);
    CHECK(!fieldTaken() && !poolBlocks);
    useKernel(0, enter2000, 0x68000020);
    queryEmpty = TRUE;
    CHECK(!fieldTaken() && !poolBlocks);
    queryEmpty = FALSE;
    useKernel(0, enter2000, 0x68000020);   /* the same image, whole, is taken */
    CHECK(fieldTaken() && !poolBlocks);
    useKernel(0, enter2000, 0x68000020);
    irql = APC_LEVEL;
    apcExport = APC_NONE;
    Wk600NtSetLookup(lookup);
    irql = PASSIVE_LEVEL;
    ++mutexesHeld;
    syncThread();
    CHECK(!Wk600NormalApcsDisabled());
    --mutexesHeld;
    syncThread();
    Wk600NtSetLookup(NULL);
    /* A 2000 entry left out of the probe, with WKW120.SYS's routine: IRQL
     * alone (approximate). A critical region at PASSIVE_LEVEL is not seen,
     * APC_LEVEL with no region is; a guarded region the supplement entered
     * stays visible through its count, which wdm600.c's KeAreApcsDisabled
     * adds. */
    useKernel(0, enterHooked, 0x68000020);
    apcExport = APC_IRQL_ONLY;
    Wk600NtSetLookup(lookup);
    CHECK(Wk600CriticalRegion(1) == 1 && criticalDepth == 1 && !Wk600NormalApcsDisabled());
    Wk600CriticalRegion(-1);
    irql = APC_LEVEL;
    CHECK(!criticalDepth && Wk600NormalApcsDisabled());
    irql = PASSIVE_LEVEL;
    CHECK(Wk600GuardedRegion(1) == 1 && criticalDepth == 1);
    CHECK(!Wk600NormalApcsDisabled() && Wk600GuardedRegion(0) == 1);
    CHECK(!Wk600GuardedRegion(-1) && !criticalDepth);
    Wk600NtSetLookup(NULL);
    /* An unread routine on 2000 and no export: the supplement's own regions,
     * which a mutex taken outside the supplement does not reach. */
    apcSystem(APC_NONE, FALSE);
    /* Server 2003: its own combined routine; a guarded region alone, entered
     * through the system's KeEnterGuardedRegion, also holds off normal APCs. */
    useKernel(2, enter2003, 0x68000020);
    apcSystem(APC_2003, TRUE);
    apcExport = APC_2003;
    Wk600NtSetLookup(lookup);
    CHECK(Wk600GuardedRegion(1) == 1 && guardedDepth == 1 && !criticalDepth);
    CHECK(Wk600NormalApcsDisabled());
    CHECK(!Wk600GuardedRegion(-1) && !guardedDepth && !Wk600NormalApcsDisabled());
    Wk600NtSetLookup(NULL);
    apcExport = APC_XP;
    enterCode = NULL;
    queryPresent = FALSE;
}

PVOID Wk600NtLookupSupplement(const char *name);
/* The supplement's other entries link these; the random cases call none of them. */
ULONG KeGetCurrentProcessorNumber(VOID) { return 0; }
NTSTATUS IoConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL level, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    (void)object; (void)routine; (void)context; (void)lock; (void)vector; (void)level;
    (void)synchronize; (void)mode; (void)share; (void)mask; (void)floating;
    return STATUS_NOT_SUPPORTED;
}

/* RtlRandomEx for Windows 2000: Park and Miller's minimal standard generator, its published check
 * value (seed 1, the 10000th result 1043618065), the seed updated to the result, every result in
 * [0, MAXLONG - 1], and the fixed point 0 (and any seed congruent to it) taken as 1. */
static void randomCases(void)
{
    typedef ULONG (NTAPI *RANDOM_EX)(PULONG);
    RANDOM_EX random = (RANDOM_EX)Wk600NtLookupSupplement("RtlRandomEx");
    ULONG seed, value = 0, i;
    CHECK(random != NULL);
    if (!random) return;
    seed = 1;
    CHECK(random(&seed) == 16807UL && seed == 16807UL);
    CHECK(random(&seed) == 282475249UL && seed == 282475249UL);
    seed = 1;
    for (i = 0; i < 10000; ++i) {
        value = random(&seed);
        if (value > 0x7FFFFFFEUL || value != seed) break;
    }
    CHECK(i == 10000 && value == 1043618065UL);
    seed = 0x7FFFFFFEUL;
    CHECK(random(&seed) == 0x7FFFFFFFUL - 16807UL);
    seed = 0;
    CHECK(random(&seed) == 16807UL);
    seed = 0x7FFFFFFFUL;
    CHECK(random(&seed) == 16807UL);
    seed = 0xFFFFFFFFUL;               /* 2^32 - 1 is 1 modulo 2^31 - 1 */
    CHECK(random(&seed) == 16807UL);
    seed = 0x80000000UL;               /* 2^31 is 1 modulo 2^31 - 1 too */
    CHECK(random(&seed) == 16807UL);
}

int main(void)
{
    unsigned i;

    randomCases();

    flushCase(1);
    flushCase(0x89);
    {
        /* The x86 marker routine: mov eax,[esp+8]; push 0; push 0; push eax;
         * call [slot]; ret 16; then the slot with KeSetEvent's address. */
        static const UCHAR expect[24] = {
            0x8B, 0x44, 0x24, 0x08, 0x6A, 0x00, 0x6A, 0x00, 0x50, 0xFF, 0x15,
            0x14, 0x33, 0x22, 0x11, 0xC2, 0x10, 0x00, 0xCC, 0xCC, 0x00, 0x00, 0x00, 0x00 };
        UCHAR code[24];
        memset(code, 0x5A, sizeof(code));
        Wk600BuildBarrierThunk(code, 0x11223314UL, 0x80412345UL);
        CHECK(!memcmp(code, expect, 20));
        CHECK(code[20] == 0x45 && code[21] == 0x23 && code[22] == 0x41 && code[23] == 0x80);
    }
    /* CPUs 0 and 2: each marker waited for, no affinity name asked for. */
    activeMask = queuedMask = 0x5;
    completedMask = 0;
    Wk600NtSetLookup(lookup);
    CHECK(Wk600NtReady());
    Wk600FlushQueuedDpcs();
    CHECK(completedMask == 0x5 && !queuedMask);
    for (i = 0; i < sizeof(required) / sizeof(required[0]); ++i) {
        missing = required[i];
        Wk600NtSetLookup(lookup);
        CHECK(!Wk600NtReady());
    }
    missing = "KeSetTargetProcessorDpc";
    Wk600NtSetLookup(lookup);
    CHECK(!Wk600NtReady());
    nativeFlush = TRUE;
    Wk600NtSetLookup(lookup);
    CHECK(Wk600NtReady());
    Wk600FlushQueuedDpcs();
    CHECK(nativeFlushes == 1);

    missing = NULL;
    nativeFlush = FALSE;
    Wk600NtSetLookup(lookup);
    CHECK(!Wk600GuardedRegion(0) && !Wk600CriticalRegion(0));
    CHECK(Wk600GuardedRegion(1) == 1 && criticalDepth == 1);
    CHECK(Wk600GuardedRegion(1) == 2 && criticalDepth == 2);
    CHECK(Wk600GuardedRegion(0) == 2 && Wk600CriticalRegion(0));   /* XP: a guarded region is a critical one */
    CHECK(Wk600GuardedRegion(-1) == 1 && criticalDepth == 1);
    CHECK(!Wk600GuardedRegion(-1) && !criticalDepth);
    CHECK(!Wk600GuardedRegion(0) && !Wk600CriticalRegion(0) && irql == PASSIVE_LEVEL);
    apcCases();
    CHECK(!poolBlocks);   /* the probe frees its module list */
    CHECK(!Wk600NtReady());
    /* After the last backend release the work lock still works: a work item
     * queued with no adopted image left takes it before it is refused. */
    {
        ULONG token = Wk600WorkLock();
        CHECK(irql == DISPATCH_LEVEL && token == PASSIVE_LEVEL);
        Wk600WorkUnlock(token);
        CHECK(irql == PASSIVE_LEVEL);
    }
    printf("wk600nt_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
