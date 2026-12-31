/* The NT host's opt-in WDM 6.00 compatibility services.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "h600pure.h"
#include "h600gmutex.h"
#include "hcov2a.h"
#include "hcov2b.h"
#include "hcov2c.h"
#include "hcov2d.h"
#include "h600use.h"
#include "h600more.h"
#include "../include/wdm_csq.h"
#include "../kernel/wdmnotify.h"
#include "../kernel/wdmscanf.h"
#include "../kernel/wkcc.h"
#include "../kernel/wdm600.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdm600memory.h"
#include <stddef.h>

static PVOID kernel(const char *name) { return WhResolveImport("ntoskrnl.exe", name); }

/* Windows 2000 DDK ntddk.h and WDK 7.1 wdm.h: the x86 layouts
 * overlap, with OldIrql in the guarded mutex's APC-disable slot. */
WK_STATIC_ASSERT(sizeof(FAST_MUTEX) == 32);
WK_STATIC_ASSERT(offsetof(FAST_MUTEX, Event) == 12);
WK_STATIC_ASSERT(offsetof(FAST_MUTEX, OldIrql) == 28);

static VOID initializeGuardedEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    KeInitializeEvent(event, type, state);
}

static WH600_GUARDED_OPS guardedOps = { NULL, NULL, NULL, initializeGuardedEvent };

static VOID FASTCALL keInitializeGuardedMutex(PFAST_MUTEX mutex)
{
    Wh600GuardedInit(&guardedOps, mutex);
}

static VOID FASTCALL keAcquireGuardedMutex(PFAST_MUTEX mutex)
{
    Wh600GuardedAcquire(&guardedOps, mutex);
}

static VOID FASTCALL keReleaseGuardedMutex(PFAST_MUTEX mutex)
{
    Wh600GuardedRelease(&guardedOps, mutex);
}

static BOOLEAN FASTCALL keTryToAcquireGuardedMutex(PFAST_MUTEX mutex)
{
    return Wh600GuardedTry(&guardedOps, mutex);
}

/* The reported WDM level implies a base NTDDI and no service packs. */
static BOOLEAN NTAPI rtlIsNtDdiVersionAvailable(ULONG version)
{
    return (BOOLEAN)Wh600NtDdiAvailable(version, WhLevelNtDdi(WhSystemLevel));
}

static BOOLEAN NTAPI rtlIsServicePackVersionInstalled(ULONG version)
{
    return (BOOLEAN)Wh600ServicePackInstalled(version, WhLevelNtDdi(WhSystemLevel));
}

/* The extended list has the same prefix as the legacy GENERAL_LOOKASIDE
 * (WDK 7.1 wdm.h). Do not register it with the system's legacy list trimmer. */
typedef PSLIST_ENTRY (FASTCALL *WH_SLIST_FLUSH)(PSLIST_HEADER);
typedef VOID (NTAPI *WH_LOOKASIDE_FREE)(PVOID, PVOID);
static WK600_TAGGED_POOL taggedAllocate;

static PVOID NTAPI allocateLookaside(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    PVOID block;
    type = (POOL_TYPE)((ULONG)type & 5u);
    block = taggedAllocate ? taggedAllocate(type, bytes, tag) : ExAllocatePool(type, bytes);
    if (!block && (((PGENERAL_LOOKASIDE)list)->Type & WK_600_POOL_RAISE))
        ExRaiseStatus(STATUS_INSUFFICIENT_RESOURCES);
    return block;
}

static VOID NTAPI freeLookaside(PVOID block, PVOID list)
{
    (void)list;
    ExFreePool(block);
}

VOID Wk600InitLookaside(PVOID storage, ULONG type, PVOID allocate, PVOID release,
                              SIZE_T size, ULONG tag, USHORT depth)
{
    PGENERAL_LOOKASIDE list = storage;
    RtlZeroMemory(list, sizeof(*list));
    list->Depth = 4;
    list->MaximumDepth = depth ? depth : 256;
    list->Type = (POOL_TYPE)type;
    list->Tag = tag;
    list->Size = (ULONG)(size < sizeof(SLIST_ENTRY) ? sizeof(SLIST_ENTRY) : size);
    list->Allocate = (PALLOCATE_FUNCTION)(allocate ? allocate : (PVOID)allocateLookaside);
    list->Free = (PFREE_FUNCTION)(release ? release : (PVOID)freeLookaside);
}

VOID Wk600EmptyLookaside(PVOID storage)
{
    PGENERAL_LOOKASIDE list = storage;
    /* Found when the driver was bound: this can run at DISPATCH_LEVEL. */
    WH_SLIST_FLUSH flush = (WH_SLIST_FLUSH)Wh600FlushList();
    PSLIST_ENTRY entry = flush(&list->ListHead);
    WH_LOOKASIDE_FREE release = (WH_LOOKASIDE_FREE)list->Free;
    while (entry) {
        PSLIST_ENTRY next = entry->Next;
        release(entry, storage);
        entry = next;
    }
}

#define WK_600_OWN_REQUESTS
#define WK600_CAN_RAISE() TRUE
#include "../kernel/wdm600compat.h"
#undef WK600_CAN_RAISE

/* ---------------------------------------------------------- processors */

typedef ULONG (NTAPI *CURRENT_PROCESSOR)(VOID);
typedef VOID (NTAPI *SETTARGET)(PRKDPC, CCHAR);

static KAFFINITY activeMask = 1, knownActive;
static ULONG processorCount;
KAFFINITY WhInterruptMask(PKINTERRUPT object);          /* hio120.c */
extern POBJECT_TYPE WhKeyType;                          /* hobjtype.c */
static CURRENT_PROCESSOR currentProcessor;
static SETTARGET targetDpc;
typedef struct { KDPC Dpc; KEVENT Done; } FLUSH;
static FLUSH flushMarkers[32];
static KEVENT flushLock;
static KAFFINITY flushMask;
static VOID NTAPI flushDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b);

typedef VOID (NTAPI *REGIONFN)(VOID);
static REGIONFN criticalEnter, criticalLeave;
static ULONG nt31ApcOffset;
static int registryApcMode;
static KEVENT WhInterfaceLock;
static PKTHREAD volatile interfaceOwner;
static volatile LONG interfaceReentryLogged;
ULONG WhNt31ApcOffset(ULONG stamp, ULONG checksum);
typedef ULONGLONG (NTAPI *INTERRUPTTIME)(VOID);
static INTERRUPTTIME interruptTime;
/* Binary semaphores, not KMUTEXes: NT 3.1 checks mutex levels against the ones the calling thread holds
 * (bug check MUTEX_LEVEL_NUMBER_VIOLATION) and a hosted driver's thread may hold the host's own. */
static KSEMAPHORE propertyLock, activityLock;
static KSPIN_LOCK compatLock;
static PVOID badPointer = (PVOID)0x7fff0000UL;
static LIST_ENTRY bugChecks, powerSettings, activities;
static ULONG nextPowerHandle;
static WH600_ETW_TABLE etwProviders;
static WH600_DEREFERENCE dereferenceHosted;
static GUID activitySeed;
static volatile LONG activitySequence;
static BOOLEAN etwLog;

void WhWdm600Settings(HANDLE hostKey)
{
    ULONG type, value, bytes = sizeof(value);
    etwLog = (BOOLEAN)(NT_SUCCESS(WhQueryValue(hostKey, L"EtwLog", &type, &value, &bytes)) &&
        type == REG_DWORD && bytes == sizeof(value) && value != 0);
}

/* Legacy NT has no processor hot-add. Resolve the providers during
 * startup so processor and DPC queries at raised IRQL avoid export walks. */
void WhWdm600Init(void)
{
    KAFFINITY knownMask = WhActiveProcessorMask(NULL);
    LARGE_INTEGER now;
    ULONG cpu;
    const ULONG *probe = WhSystemData("MmUserProbeAddress", sizeof(ULONG));
    if (probe && *probe) badPointer = (PVOID)(ULONG_PTR)*probe;
    taggedAllocate = (WK600_TAGGED_POOL)WhSystemRoutine("ExAllocatePoolWithTag");
    criticalEnter = (REGIONFN)WhSystemRoutine("KeEnterCriticalRegion");
    criticalLeave = (REGIONFN)WhSystemRoutine("KeLeaveCriticalRegion");
    if (WhNtVersion == 0x0310 && !criticalEnter && criticalLeave) {
        PIMAGE_NT_HEADERS nt = WhImageHeaders(WhFindModule("ntoskrnl.exe")->Base);
        nt31ApcOffset = WhNt31ApcOffset(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
    }
    /* Shared by both registry locks, even when WDM 6.00 is off. */
    registryApcMode = Wh600LockApcMode(TRUE, criticalEnter != NULL, criticalLeave != NULL, nt31ApcOffset);
    KeInitializeSemaphore(&propertyLock, 1, 1);
    KeInitializeSemaphore(&activityLock, 1, 1);
    KeInitializeSpinLock(&compatLock);
    InitializeListHead(&bugChecks);
    InitializeListHead(&powerSettings);
    Wh600LinesInit();
    Wh600MoreInit();
    InitializeListHead(&activities);
    KeQuerySystemTime(&now);
    activitySeed.Data2 = (USHORT)now.HighPart;
    activitySeed.Data3 = (USHORT)((now.HighPart >> 16 & 0xfff) | 0x4000);
    WhCopy(activitySeed.Data4, &now.LowPart, sizeof(now.LowPart));
    activitySeed.Data4[0] = (UCHAR)((activitySeed.Data4[0] & 0x3f) | 0x80);
    interruptTime = (INTERRUPTTIME)kernel("KeQueryInterruptTime");
    guardedOps.Acquire = (WH600_FAST_MUTEX_ACTION)kernel("ExAcquireFastMutex");
    guardedOps.Release = (WH600_FAST_MUTEX_ACTION)kernel("ExReleaseFastMutex");
    guardedOps.Try = (WH600_FAST_MUTEX_TRY)kernel("ExTryToAcquireFastMutex");
    activeMask = knownMask ? knownMask : 1;
    knownActive = knownMask;
    processorCount = WhProcessorCount(NULL);
    WhCov2Init(knownMask, processorCount);
    currentProcessor = (CURRENT_PROCESSOR)kernel("KeGetCurrentProcessorNumber");
    targetDpc = (SETTARGET)WhSystemRoutine("KeSetTargetProcessorDpc");
    flushMask = Wh600FlushMask(knownMask, targetDpc != NULL);
    KeInitializeEvent(&flushLock, SynchronizationEvent, TRUE);
    for (cpu = 0; cpu < 32; ++cpu) {
        FLUSH *f = &flushMarkers[cpu];
        if (!(flushMask & Wh600ProcessorBit(cpu))) continue;
        KeInitializeEvent(&f->Done, SynchronizationEvent, FALSE);
        KeInitializeDpc(&f->Dpc, flushDpc, f);
        if (targetDpc) targetDpc(&f->Dpc, (CCHAR)cpu);
    }
}

BOOLEAN WhWdm600MaySupplyExport(int requirement, const char *name)
{
    if (requirement == WH600_NATIVE_FIRST && Wh600IsGuardedName(name))
        return Wh600GuardedReady(&guardedOps, WhInterlockedSupported());
    if (requirement == WH600_DEFER_DELETE) {
        /* The caller's own dereference, which knows the host's private
         * timer objects. The level that picks it is settled only once
         * images are loaded, and the call itself may come at DISPATCH_LEVEL. */
        dereferenceHosted = (WH600_DEREFERENCE)kernel("ObDereferenceObject");
        return (BOOLEAN)(dereferenceHosted != NULL);
    }
    if (requirement == WH600_KEY_TYPE) return (BOOLEAN)(WhKeyType != NULL);
    if (requirement == WH600_FORWARD) return Wh600ForwardReady(name, kernel);
    /* NT 4.0's own pair keeps the control words and loses the register stack
     * (record 0183, section 3.1). The host's pair on the earlier three keeps
     * the whole x87 state; where it is not in use the names give a refusal. */
    if (requirement == WH600_FLOAT_STATE)
        return (BOOLEAN)(WhNtVersion < 0x0400 && WhNpxAvailable() && Wh600ForwardReady(name, kernel));
    if (requirement == WH600_LEGACY_NT) return WhNtVersion >= 0x0310 && WhNtVersion < 0x0500;
    if (requirement == WH600_RESOURCE_REGION) return WhCov2cRegionReady();
    if (requirement == WH600_RESOURCE_WAIT) return WhCov2cWaitReady();
    if (requirement == WH600_RESOURCE_OWNER) return WhCov2cOwnerReady();
    if (requirement == WH600_IO_SPACE) return WhCov2cIoSpaceReady();
    if (requirement == WH600_NODE_AFFINITY) return WhCov2HasActiveMask();
    if (requirement == WH600_PNP_UNREGISTER) {
        /* A native registration handle belongs to the native PnP manager. */
        if (WhSystemRoutine("IoRegisterPlugPlayNotification")) return FALSE;
    }
    return (BOOLEAN)Wh600MaySupplyExport(requirement, flushMask, registryApcMode);
}

static ULONG NTAPI keQueryActiveProcessorCount(PKAFFINITY set)
{
    KAFFINITY a = activeMask;
    if (set) *set = a;
    return Wh600ProcessorCount(a);
}

static ULONG NTAPI keQueryActiveProcessorCountEx(USHORT group)
{
    return group == 0 || group == 0xffff ? keQueryActiveProcessorCount(NULL) : 0;
}

/* The legacy HAL exposes one group and no separate hot-add capacity. */
static ULONG NTAPI keQueryMaximumProcessorCount(void) { return keQueryActiveProcessorCount(NULL); }
static ULONG NTAPI keQueryMaximumProcessorCountEx(USHORT group) { return keQueryActiveProcessorCountEx(group); }
static USHORT NTAPI keQueryActiveGroupCount(void) { return 1; }

/* The existing current-processor fallback reads the x86 KPCR on NT 3.5
 * and later and accounts for the NT 3.1 uniprocessor HAL. */

typedef struct { USHORT Group; UCHAR Number, Reserved; } WH_PROCESSOR_NUMBER;

static ULONG NTAPI keGetCurrentProcessorNumberEx(WH_PROCESSOR_NUMBER *number)
{
    ULONG n = currentProcessor ? currentProcessor() : 0;
    if (number) { number->Group = 0; number->Number = (UCHAR)n; number->Reserved = 0; }
    return n;
}

/* WDK 7.1 wdm.h exposes one legacy processor group on this host. */
typedef struct { KAFFINITY Mask; USHORT Group, Reserved[3]; } WH_GROUP_AFFINITY;
WK_STATIC_ASSERT(sizeof(WH_GROUP_AFFINITY) == 12);
WK_STATIC_ASSERT(sizeof(WH_PROCESSOR_NUMBER) == 4);

static KAFFINITY NTAPI keQueryGroupAffinity(USHORT group)
{
    return Wh600GroupMask(group, activeMask);
}

static USHORT NTAPI keQueryMaximumGroupCount(void) { return 1; }

static KAFFINITY NTAPI keSetSystemAffinityThreadEx(KAFFINITY mask)
{
    return WhAffinityChange(mask);
}

static VOID NTAPI keRevertToUserAffinityThreadEx(KAFFINITY mask)
{
    WhAffinityRestore(mask);
}

static VOID NTAPI keSetSystemGroupAffinityThread(WH_GROUP_AFFINITY *requested, WH_GROUP_AFFINITY *previous)
{
    KAFFINITY mask = Wh600GroupMask(requested->Group, requested->Mask);
    KAFFINITY saved = WhAffinityChange(mask);
    if (previous) {
        WhZero(previous, sizeof(*previous));
        previous->Mask = saved;
    }
}

static VOID NTAPI keRevertToUserGroupAffinityThread(WH_GROUP_AFFINITY *previous)
{
    if (!previous->Group)
        WhAffinityRestore(previous->Mask);
}

/* Each active processor's legacy bit position is its index and number. */
static NTSTATUS NTAPI keGetProcessorNumberFromIndex(ULONG index, WH_PROCESSOR_NUMBER *number)
{
    if (!Wh600ValidProcessor(0, index, activeMask)) return STATUS_INVALID_PARAMETER;
    number->Group = 0;
    number->Number = (UCHAR)index;
    number->Reserved = 0;
    return STATUS_SUCCESS;
}

static ULONG NTAPI keGetProcessorIndexFromNumber(WH_PROCESSOR_NUMBER *number)
{
    return Wh600ValidProcessor(number->Group, number->Number, activeMask) ? number->Number : (ULONG)-1;
}

/* Where the mask could not be read the number of processors decides. */
static NTSTATUS NTAPI keSetTargetProcessorDpcEx(PKDPC dpc, WH_PROCESSOR_NUMBER *number)
{
    if (knownActive ? !Wh600ValidProcessor(number->Group, number->Number, knownActive) :
        number->Group || number->Number >= processorCount) return STATUS_INVALID_PARAMETER;
    switch (Wh600TargetEx(targetDpc != NULL, (int)processorCount)) {
    case WH600_TARGET_NATIVE: targetDpc(dpc, (CCHAR)number->Number); return STATUS_SUCCESS;
    case WH600_TARGET_HOST: return STATUS_SUCCESS;
    default: return STATUS_NOT_IMPLEMENTED;
    }
}

static VOID NTAPI flushDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    FLUSH *f = context;
    (void)dpc; (void)a; (void)b;
    KeSetEvent(&f->Done, 0, FALSE);
}

/* ------------------------------------ per-processor flush (NT 3.1, 3.50) */

/* Neither multiprocessor kernel exports KeSetTargetProcessorDpc, and their
 * KDPC (NT 3.1 DDK ntddk.h) has no processor number: an inserted DPC goes to
 * the inserting processor's queue, behind every DPC already there. So each
 * active processor gets a system thread of the host's that binds itself to
 * that processor's bit and inserts that processor's marker (record 0101,
 * amendment for NT 3.1 to 3.51, "Processors"). The threads are made after
 * the last step that can fail the host's load (hmain.c, hostStart), stay
 * bound for the boot and never change affinity. */
NTKERNELAPI BOOLEAN NTAPI MmIsAddressValid(PVOID address);
typedef NTSTATUS (NTAPI *WH_SMP_BIND)(HANDLE, THREADINFOCLASS, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WH_SMP_DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *WH_SMP_CREATE)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID,
    PKSTART_ROUTINE, PVOID);
typedef KPRIORITY (NTAPI *WH_SMP_PRIORITY)(PKTHREAD, KPRIORITY);
static WH600_SMP_REPORT smpReports[32];
static KEVENT smpRequests[32];
static ULONG smpPcrs[32];
static KAFFINITY smpMask;
static volatile LONG smpPending;
static KEVENT smpReported;
static volatile BOOLEAN smpQuit, smpVerified;
static int smpState = WH600_SMP_UNWANTED;
static ULONG smpFailed;
static volatile LONG smpLostLogged;
static WH_SMP_BIND smpBind;
static WH_SMP_DELAY smpDelayRoutine;
static WH_SMP_PRIORITY smpPriority;

/* The PCR that fs addresses on x86 (fs:[1Ch], NT 4.0 DDK KPCR.SelfPcr),
 * read at DISPATCH_LEVEL so the thread cannot move between reads. */
static ULONG pcrSelf(void)
{
    ULONG p;
#if defined(_MSC_VER)
    __asm { mov eax, fs:[1Ch] }
    __asm { mov p, eax }
#else
    __asm__ volatile ("movl %%fs:0x1c, %0" : "=r"(p));
#endif
    return p;
}

/* The dword at p + 1Ch, when it is resident. */
static int pcrSelfAt(ULONG p, ULONG *value)
{
    PUCHAR at = (PUCHAR)(ULONG_PTR)p + WH600_PCR_SELF;
    if (!p || !MmIsAddressValid(at) || !MmIsAddressValid(at + sizeof(ULONG) - 1)) return 0;
    *value = *(volatile ULONG *)at;
    return 1;
}

/* The shortest relative wait, so the thread is dispatched again. */
static void smpDelay(void)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -1;
    if (smpDelayRoutine) smpDelayRoutine(KernelMode, FALSE, &delay);
}

/* The thread's start: its own priority, set and read back by setting it
 * again (the answer is the one before), and bind, then the self check at DISPATCH_LEVEL
 * after one dispatch on the bound mask. The report is complete before the
 * count that tells the host. */
static void smpReport(ULONG index)
{
    WH600_SMP_REPORT *report = &smpReports[index];
    KAFFINITY mask = Wh600ProcessorBit(index);
    ULONG p = 0, atSelf = 0;
    int readable = 0;
    KIRQL old;
    NTSTATUS status;
    smpPriority(KeGetCurrentThread(), WH600_SMP_THREAD_PRIORITY);
    report->PriorityHeld = smpPriority(KeGetCurrentThread(), WH600_SMP_THREAD_PRIORITY) == WH600_SMP_THREAD_PRIORITY;
    status = smpBind(NtCurrentThread(), ThreadAffinityMask, &mask, sizeof(mask));
    if (NT_SUCCESS(status)) {
        smpDelay();
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        p = pcrSelf();
        readable = pcrSelfAt(p, &atSelf);
        KeLowerIrql(old);
    }
    report->BindStatus = status;
    report->Pcr = p;
    report->SelfValid = Wh600SmpSelfValid(p, readable, atSelf);
    report->Reported = 1;
    if (WhInterlockedAdd(&smpPending, -1) == 0) KeSetEvent(&smpReported, IO_NO_INCREMENT, FALSE);
}

/* One flush on the thread's processor: at DISPATCH_LEVEL, on the recorded
 * PCR, the untargeted marker goes to this processor's queue; else lower,
 * the shortest delay and another look. The marker is the only thing that
 * ends the caller's wait: KeFlushQueuedDpcs has no failure to return, and a
 * caller let go without the barrier frees memory a queued DPC still uses.
 * A processor not reached after WH600_SMP_RETRIES looks is logged once,
 * and from then on the thread also binds itself again before each look;
 * after WH600_SMP_REBINDS of those the system stops, the processor, its
 * recorded PCR and the last bind's status named. */
static void smpServe(ULONG index)
{
    unsigned tries = 0;
    NTSTATUS status = STATUS_SUCCESS;
    KIRQL old;
    for (;;) {
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        if (pcrSelf() == smpPcrs[index]) {
            KeInsertQueueDpc(&flushMarkers[index].Dpc, NULL, NULL);
            KeLowerIrql(old);
            return;
        }
        KeLowerIrql(old);
        if (Wh600SmpStop(tries))
            KeBugCheckEx(0x1e /* KMODE_EXCEPTION_NOT_HANDLED */, (ULONG)STATUS_NOT_SUPPORTED, index,
                         smpPcrs[index], (ULONG)status);
        if (!Wh600SmpRetry(tries++)) {
            KAFFINITY mask = Wh600ProcessorBit(index);
            if (!smpLostLogged && WhInterlockedAdd(&smpLostLogged, 1) == 1)
                WhLog("host: KeFlushQueuedDpcs: processor %u's thread not on its PCR %x after %u retries; the system stops after %u more\n",
                      index, smpPcrs[index], (ULONG)WH600_SMP_RETRIES, (ULONG)WH600_SMP_REBINDS);
            status = smpBind(NtCurrentThread(), ThreadAffinityMask, &mask, sizeof(mask));
        }
        smpDelay();
    }
}

static VOID NTAPI smpThread(PVOID context)
{
    ULONG index = (ULONG)(ULONG_PTR)context;
    smpReport(index);
    for (;;) {
        KeWaitForSingleObject(&smpRequests[index], Executive, KernelMode, FALSE, NULL);
        if (smpQuit) break;
        smpServe(index);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* A failed check: logged by name, and every thread made is told to end. */
static void smpRefuse(int state, ULONG processor, NTSTATUS status, KAFFINITY started)
{
    ULONG cpu;
    smpState = state;
    smpFailed = processor;
    smpQuit = TRUE;
    for (cpu = 0; cpu < 32; ++cpu)
        if (started & Wh600ProcessorBit(cpu)) KeSetEvent(&smpRequests[cpu], IO_NO_INCREMENT, FALSE);
    WhLog("host: per-processor DPC flush unavailable: %s (processor %u, status %x, PCR %x, active processors %x)\n",
          Wh600KmdfDpcCause(smpMask, state), processor, status, smpReports[processor & 31].Pcr, smpMask);
}

/* At the host's start on NT 3.1 and 3.50 with more than one processor of
 * a read mask: one bound thread per active processor, a bounded wait for
 * every report, then the verdict (h600pure.h, Wh600SmpVerdict). Verified,
 * the flush serves every active processor and the map answers
 * KeGetCurrentProcessorNumber; else neither, and the own route is refused
 * with the logged cause. */
void WhSmpFlushStart(void)
{
    KAFFINITY active = WhActiveProcessorMask(NULL), started = 0;
    WH_SMP_CREATE create;
    HANDLE handle;
    LARGE_INTEGER timeout;
    NTSTATUS status;
    ULONG cpu;
    unsigned failed;
    int verdict;
    if (!Wh600SmpWanted(WhNtVersion, targetDpc != NULL, active)) return;
    smpMask = active;
    smpBind = (WH_SMP_BIND)WhSystemRoutine(Wh600SmpBindName(WhSystemRoutine("ZwSetInformationThread") != NULL));
    smpDelayRoutine = (WH_SMP_DELAY)WhSystemRoutine("KeDelayExecutionThread");
    smpPriority = (WH_SMP_PRIORITY)WhSystemRoutine("KeSetPriorityThread");
    create = (WH_SMP_CREATE)WhSystemRoutine("PsCreateSystemThread");
    if (!smpBind || !smpDelayRoutine || !smpPriority || !create) {
        smpRefuse(WH600_SMP_NO_ROUTINE, 0, STATUS_NOT_SUPPORTED, 0);
        return;
    }
    KeInitializeEvent(&smpReported, NotificationEvent, FALSE);
    smpPending = (LONG)Wh600ProcessorCount(active);
    for (cpu = 0; cpu < 32; ++cpu) {
        FLUSH *f = &flushMarkers[cpu];
        if (!(active & Wh600ProcessorBit(cpu))) continue;
        KeInitializeEvent(&f->Done, SynchronizationEvent, FALSE);
        KeInitializeDpc(&f->Dpc, flushDpc, f);
        KeInitializeEvent(&smpRequests[cpu], SynchronizationEvent, FALSE);
    }
    for (cpu = 0; cpu < 32; ++cpu) {
        if (!(active & Wh600ProcessorBit(cpu))) continue;
        status = create(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, smpThread, (PVOID)(ULONG_PTR)cpu);
        if (!NT_SUCCESS(status)) {
            smpRefuse(WH600_SMP_CREATE, cpu, status, started);
            return;
        }
        started |= Wh600ProcessorBit(cpu);
        ZwClose(handle);
    }
    timeout.QuadPart = -(LONGLONG)WH600_SMP_START_MS * 10000;
    status = KeWaitForSingleObject(&smpReported, Executive, KernelMode, FALSE, &timeout);
    if (status != STATUS_SUCCESS) {
        for (failed = 0; failed < 31 && (!(active & Wh600ProcessorBit(failed)) ||
             ((volatile WH600_SMP_REPORT *)&smpReports[failed])->Reported); ++failed) ;
        smpRefuse(WH600_SMP_TIMEOUT, failed, status, started);
        return;
    }
    verdict = Wh600SmpVerdict(smpReports, active, &failed);
    if (verdict != WH600_SMP_VERIFIED) {
        smpRefuse(verdict, failed, smpReports[failed].BindStatus, started);
        return;
    }
    for (cpu = 0; cpu < 32; ++cpu) smpPcrs[cpu] = smpReports[cpu].Pcr;
    smpState = WH600_SMP_VERIFIED;
    flushMask = active;
    smpVerified = TRUE;
    WhLog("host: per-processor DPC flush verified on %u processors (mask %x)\n",
          Wh600ProcessorCount(active), active);
}

/* The own route's DPC state for its refusal's log (hkmdfroute.c, hload.c). */
int WhSmpFlushState(ULONG *processor)
{
    if (processor) *processor = smpFailed;
    return smpState;
}

/* KeGetCurrentProcessorNumber's answer from the verified map (hkernel2.c):
 * the processor whose recorded PCR fs addresses now. */
BOOLEAN WhSmpProcessorNumber(ULONG *number)
{
    int index;
    if (!smpVerified) return FALSE;
    index = Wh600SmpIndex(smpPcrs, smpMask, pcrSelf());
    if (index < 0) return FALSE;
    *number = (ULONG)index;
    return TRUE;
}

/* Each marker goes at the tail of its CPU's ordinary DPC queue: inserted
 * here where the kernel targets it or there is one processor, else by
 * that processor's bound thread. A single caller owns the resident
 * markers until it has consumed every signal. Raise around the wait so an
 * APC cannot reenter on that caller. */
static VOID NTAPI keFlushQueuedDpcs(void)
{
    ULONG cpu;
    KIRQL old;
    if (KeGetCurrentIrql() > PASSIVE_LEVEL) return;
    KeRaiseIrql(APC_LEVEL, &old);
    WhWaitForSingleObject(&flushLock, Executive, KernelMode, FALSE, NULL);
    for (cpu = 0; cpu < 32; ++cpu)
        if (flushMask & Wh600ProcessorBit(cpu)) {
            if (smpVerified) KeSetEvent(&smpRequests[cpu], IO_NO_INCREMENT, FALSE);
            else KeInsertQueueDpc(&flushMarkers[cpu].Dpc, NULL, NULL);
        }
    for (cpu = 0; cpu < 32; ++cpu)
        if (flushMask & Wh600ProcessorBit(cpu))
            WhWaitForSingleObject(&flushMarkers[cpu].Done, Executive, KernelMode, FALSE, NULL);
    KeSetEvent(&flushLock, 0, FALSE);
    KeLowerIrql(old);
}

/* The same barrier for a driver of any reported level (record 0090,
 * section 3.3): every processor where the markers can be targeted, the
 * sole one, or on a multiprocessor NT 3.1 or 3.50 every processor of the
 * verified per-processor flush; withheld where that did not verify and
 * where the processor count is not known (flushMask 0). */
PVOID WhFlushQueuedDpcsRoutine(void)
{
    if (WhSystemRoutine("KeFlushQueuedDpcs")) return NULL;
    return WhWdm600MaySupplyExport(WH600_DPC_FLUSH, "KeFlushQueuedDpcs") ? (PVOID)keFlushQueuedDpcs : NULL;
}

/* The own framework imports KeFlushQueuedDpcs and looks
 * KeSetTargetProcessorDpc up (globals.cpp), only for an ASSERT. Without the
 * kernel's targeting the flush is given on one processor of a read mask or,
 * on a multiprocessor NT 3.1 or 3.50, by the verified bound threads; the
 * lookup answers no routine there (hload.c, kmdfTargetDpcRoutine). Record
 * 0101, amendment for NT 3.1 to 3.51, "Processors". */
BOOLEAN WhKmdfDpcCapable(void)
{
    return (BOOLEAN)Wh600KmdfOwnEligible(WhNtVersion, targetDpc != NULL, WhActiveProcessorMask(NULL),
                                         smpVerified);
}

static void enterRegistryRegion(int mode)
{
    if (mode == WH600_APC_CRITICAL) criticalEnter();
    else if (mode == WH600_APC_NT31) {
        /* The identified NT 3.1 leave increments this current-thread
         * dword (docs/testing/wdm-120-s4.md). Enter must decrement that
         * same count so native leave handles nesting and pending APCs. */
        volatile ULONG *count = (volatile ULONG *)((PUCHAR)KeGetCurrentThread() + nt31ApcOffset);
        *count = Wh600EnterApcCount(*count);
    }
}

static void leaveRegistryRegion(int mode)
{
    if (mode != WH600_APC_UNAVAILABLE) criticalLeave();
}

void WhInterfaceLockInit(void)
{
    KeInitializeEvent(&WhInterfaceLock, SynchronizationEvent, TRUE);
}

NTSTATUS WhInterfaceLockAcquire(void)
{
    PKTHREAD thread;
    KIRQL irql = KeGetCurrentIrql(), old;
    int mode;
    if (irql > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    thread = KeGetCurrentThread();
    mode = WhInterfaceAcquireMode(registryApcMode, interfaceOwner, thread);
    if (mode == WH_INTERFACE_REENTER) {
        if (!interfaceReentryLogged && WhInterlockedAdd(&interfaceReentryLogged, 1) == 1)
            WhLog("host: recursive interface lock refused\n");
        return STATUS_INVALID_DEVICE_STATE;
    }
    enterRegistryRegion(mode);
    /* Exclude APCs until ownership is visible, including when no normal
     * APC exclusion provider is known. An indefinite wait allows APC_LEVEL
     * (KeWaitForSingleObject DDI). Registry calls run at the caller's IRQL. */
    if (irql < APC_LEVEL) KeRaiseIrql(APC_LEVEL, &old);
    WhWaitForSingleObject(&WhInterfaceLock, Executive, KernelMode, FALSE, NULL);
    interfaceOwner = thread;
    if (irql < APC_LEVEL) KeLowerIrql(old);
    return STATUS_SUCCESS;
}

void WhInterfaceLockRelease(void)
{
    KIRQL irql = KeGetCurrentIrql(), old;
    /* An APC on this thread must see its ownership until the event is free. */
    if (irql < APC_LEVEL) KeRaiseIrql(APC_LEVEL, &old);
    interfaceOwner = NULL;
    KeSetEvent(&WhInterfaceLock, IO_NO_INCREMENT, FALSE);
    if (irql < APC_LEVEL) KeLowerIrql(old);
    leaveRegistryRegion(registryApcMode);
}

static void lock600(PKSEMAPHORE lock, int mode, PKIRQL old)
{
    if (mode == WH600_APC_RAISE) KeRaiseIrql(APC_LEVEL, old);
    else enterRegistryRegion(mode);
    WhWaitForSingleObject(lock, Executive, KernelMode, FALSE, NULL);
}

static void unlock600(PKSEMAPHORE lock, int mode, KIRQL old)
{
    KeReleaseSemaphore(lock, IO_NO_INCREMENT, 1, FALSE);
    if (mode == WH600_APC_RAISE) KeLowerIrql(old);
    else leaveRegistryRegion(mode);
}

/* --------------------------------------------------------------- work items */

static ULONG NTAPI ioSizeofWorkItem(void) { return WhWorkItemSize(); }
static VOID NTAPI ioInitializeWorkItem(PVOID ioObject, PVOID item) { WhInitializeWorkItem(item, ioObject); }
/* The idle caller-allocated item owns no resources. */
static VOID NTAPI ioUninitializeWorkItem(PVOID item) { (void)item; }
static VOID NTAPI ioQueueWorkItemEx(PVOID item, WH_WORKITEM_EX_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    if (!WhQueueWorkItemEx(item, routine, type, context))
        WhLog("host: IoQueueWorkItemEx rejected invalid or already queued item %p\n", item);
}
/* ExQueueWorkItem cannot reserve a worker. Leave the item untouched
 * so the caller can choose a way to make progress. */
static BOOLEAN NTAPI ioTryQueueWorkItem(PVOID item, WH_WORKITEM_EX_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context)
{
    (void)item; (void)routine; (void)type; (void)context;
    return (BOOLEAN)Wh600CanTryQueue(FALSE);
}

/* ---------------------------------------------------------- interrupts */

/* IO_CONNECT_INTERRUPT_PARAMETERS and the disconnect layout in WDK 7.1
 * wdm.h. Only line interrupts in group zero can be connected. */
typedef struct {
    ULONG Version;
    union {
        struct {
            PDEVICE_OBJECT PhysicalDeviceObject;
            PKINTERRUPT *InterruptObject;
            PKSERVICE_ROUTINE ServiceRoutine;
            PVOID ServiceContext;
            PKSPIN_LOCK SpinLock;
            KIRQL SynchronizeIrql;
            BOOLEAN FloatingSave;
            BOOLEAN ShareVector;
            ULONG Vector;
            KIRQL Irql;
            KINTERRUPT_MODE InterruptMode;
            KAFFINITY ProcessorEnableMask;
            USHORT Group;
        } FullySpecified;
        struct {
            PDEVICE_OBJECT PhysicalDeviceObject;
            PKINTERRUPT *InterruptObject;       /* ConnectionContext: the union's InterruptObject */
            PKSERVICE_ROUTINE ServiceRoutine;
            PVOID ServiceContext;
            PKSPIN_LOCK SpinLock;
            KIRQL SynchronizeIrql;
            BOOLEAN FloatingSave;
        } LineBased;
        struct {
            PDEVICE_OBJECT PhysicalDeviceObject;
            PKINTERRUPT *ConnectionContext;
            PVOID MessageServiceRoutine;
            PVOID ServiceContext;
            PKSPIN_LOCK SpinLock;
            KIRQL SynchronizeIrql;
            BOOLEAN FloatingSave;
            PKSERVICE_ROUTINE FallBackServiceRoutine;
        } MessageBased;
    } Parameters;
} WH_CONNECT_PARAMETERS;

typedef struct {
    ULONG Version;
    PVOID ConnectionContext;
} WH_DISCONNECT_PARAMETERS;

/* The host's interrupt wrappers are used so that disconnect and the
 * interrupt spin locks agree. */
static NTSTATUS connectLine(PDEVICE_OBJECT pdo, PKINTERRUPT *out, PKSERVICE_ROUTINE isr, PVOID context,
                            PKSPIN_LOCK lock, KIRQL sync, BOOLEAN fp)
{
    WH_PDO *p;
    if (!pdo || !out || !isr) return STATUS_INVALID_PARAMETER;
    p = WhPdoFromDevice(WhBottomDevice(pdo));
    if (!p || !p->Translated) return STATUS_NOT_FOUND;
    return Wh600ConnectLines((WH600_CONNECT_IRQ)kernel("IoConnectInterrupt"),
        (WH600_DISCONNECT_IRQ)kernel("IoDisconnectInterrupt"), p->Translated,
        out, isr, context, lock, sync, fp);
}

static NTSTATUS NTAPI ioConnectInterruptEx(WH_CONNECT_PARAMETERS *p)
{
    WH600_CONNECT_IRQ connect;
    BOOLEAN fallback;
    if (!p) return STATUS_INVALID_PARAMETER;
    fallback = (BOOLEAN)(p->Version == WH600_CONNECT_MESSAGE &&
        p->Parameters.MessageBased.FallBackServiceRoutine != NULL);
    switch (Wh600ConnectMode(p->Version, fallback)) {
    case WH600_CONNECT_FULL:
        if (p->Version == WH600_CONNECT_GROUP && p->Parameters.FullySpecified.Group)
            return STATUS_INVALID_PARAMETER;
        if (!p->Parameters.FullySpecified.ProcessorEnableMask) return STATUS_INVALID_PARAMETER;
        connect = (WH600_CONNECT_IRQ)kernel("IoConnectInterrupt");
        return connect(p->Parameters.FullySpecified.InterruptObject, p->Parameters.FullySpecified.ServiceRoutine,
                                  p->Parameters.FullySpecified.ServiceContext, p->Parameters.FullySpecified.SpinLock, p->Parameters.FullySpecified.Vector,
                                  p->Parameters.FullySpecified.Irql, p->Parameters.FullySpecified.SynchronizeIrql, p->Parameters.FullySpecified.InterruptMode,
                                  p->Parameters.FullySpecified.ShareVector, p->Parameters.FullySpecified.ProcessorEnableMask,
                                  p->Parameters.FullySpecified.FloatingSave);
    case WH600_CONNECT_LINE:
        return connectLine(p->Parameters.LineBased.PhysicalDeviceObject, p->Parameters.LineBased.InterruptObject, p->Parameters.LineBased.ServiceRoutine,
                           p->Parameters.LineBased.ServiceContext, p->Parameters.LineBased.SpinLock, p->Parameters.LineBased.SynchronizeIrql,
                           p->Parameters.LineBased.FloatingSave);
    case WH600_CONNECT_MESSAGE: {
        /* No device here has message interrupts, so the driver's fallback
         * routine serves the lines, as on Windows for such a device. */
        NTSTATUS status;
        status = connectLine(p->Parameters.MessageBased.PhysicalDeviceObject, p->Parameters.MessageBased.ConnectionContext,
                             p->Parameters.MessageBased.FallBackServiceRoutine, p->Parameters.MessageBased.ServiceContext,
                             p->Parameters.MessageBased.SpinLock, p->Parameters.MessageBased.SynchronizeIrql, p->Parameters.MessageBased.FloatingSave);
        if (NT_SUCCESS(status)) p->Version = WH600_CONNECT_LINE;
        return status;
    }
    default:
        return (NTSTATUS)Wh600ConnectRefusal(&p->Version);
    }
}

static VOID NTAPI ioDisconnectInterruptEx(WH_DISCONNECT_PARAMETERS *p)
{
    if (p && p->ConnectionContext && (p->Version == WH600_CONNECT_FULL ||
        p->Version == WH600_CONNECT_LINE || p->Version == WH600_CONNECT_GROUP))
        Wh600DisconnectLines((WH600_DISCONNECT_IRQ)kernel("IoDisconnectInterrupt"),
                             (PKINTERRUPT)p->ConnectionContext);
}

/* WDK 7.1 wdm.h: KBUGCHECK_REASON_CALLBACK_RECORD, x86. */
typedef struct {
    LIST_ENTRY Entry;
    PVOID Routine;
    PUCHAR Component;
    ULONG Checksum, Reason;
    UCHAR State;
} WH_BUGCHECK_RECORD;

/* NT 3.1 - 4.0 offer no reason-callback bug check or dump-writer hook.
 * Keep the caller's registration and state for deregistration. */
static BOOLEAN NTAPI keRegisterBugCheckReasonCallback(WH_BUGCHECK_RECORD *record, PVOID routine,
                                                       ULONG reason, PUCHAR component)
{
    KIRQL irql;
    BOOLEAN added = FALSE;
    if (!record || !routine || !component || !reason || KeGetCurrentIrql() > DISPATCH_LEVEL) return FALSE;
    KeAcquireSpinLock(&compatLock, &irql);
    if (!record->State) {
        record->Routine = routine;
        record->Component = component;
        record->Reason = reason;
        record->Checksum = 0;
        InsertTailList(&bugChecks, &record->Entry);
        record->State = 1;                           /* BufferInserted */
        added = TRUE;
    }
    KeReleaseSpinLock(&compatLock, irql);
    return added;
}

static BOOLEAN NTAPI keDeregisterBugCheckReasonCallback(WH_BUGCHECK_RECORD *record)
{
    KIRQL irql;
    BOOLEAN removed = FALSE;
    PLIST_ENTRY entry;
    if (!record || KeGetCurrentIrql() > DISPATCH_LEVEL) return FALSE;
    KeAcquireSpinLock(&compatLock, &irql);
    for (entry = bugChecks.Flink; entry != &bugChecks; entry = entry->Flink) {
        if (entry != &record->Entry) continue;
        RemoveEntryList(entry);
        record->State = 0;
        removed = TRUE;
        break;
    }
    KeReleaseSpinLock(&compatLock, irql);
    return removed;
}

typedef NTSTATUS (NTAPI *POWER_CALLBACK)(const GUID *, PVOID, ULONG, PVOID);
typedef struct {
    LIST_ENTRY Entry;
    KEVENT Done;
    PVOID Handle;
    PKTHREAD Running;
} WH_POWER_REGISTRATION;

static NTSTATUS NTAPI poRegisterPowerSettingCallback(PDEVICE_OBJECT device, const GUID *setting,
    POWER_CALLBACK callback, PVOID context, PVOID *handle)
{
    WH_POWER_REGISTRATION *registration;
    const VOID *current;
    BOOLEAN notify;
    ULONG value[sizeof(GUID) / sizeof(ULONG)], bytes = 0;
    KIRQL irql;
    (void)device;
    if (!setting || !callback || !handle) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    *handle = NULL;
    registration = WhAlloc(NonPagedPool, sizeof(*registration));
    if (!registration) return STATUS_INSUFFICIENT_RESOURCES;
    /* The callback is given the setting's present value before this call
     * returns. A setting with no value here waits for a first one, as for a
     * lid that a machine does not have. */
    current = Wh600PowerValue(setting, &bytes);
    notify = (BOOLEAN)(current != NULL);
    if (notify) WhCopy(value, current, bytes);
    KeInitializeEvent(&registration->Done, NotificationEvent, (BOOLEAN)!notify);
    registration->Running = notify ? KeGetCurrentThread() : NULL;
    KeAcquireSpinLock(&compatLock, &irql);
    if (!++nextPowerHandle) ++nextPowerHandle;
    registration->Handle = (PVOID)(ULONG_PTR)nextPowerHandle;
    InsertTailList(&powerSettings, &registration->Entry);
    *handle = registration->Handle;
    KeReleaseSpinLock(&compatLock, irql);
    if (notify) {
        callback(setting, value, bytes, context);
        KeAcquireSpinLock(&compatLock, &irql);
        registration->Running = NULL;
        KeSetEvent(&registration->Done, 0, FALSE);
        KeReleaseSpinLock(&compatLock, irql);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI poUnregisterPowerSettingCallback(PVOID handle)
{
    WH_POWER_REGISTRATION *registration = NULL;
    PLIST_ENTRY entry;
    KIRQL irql;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    KeAcquireSpinLock(&compatLock, &irql);
    for (entry = powerSettings.Flink; entry != &powerSettings; entry = entry->Flink) {
        WH_POWER_REGISTRATION *candidate = CONTAINING_RECORD(entry, WH_POWER_REGISTRATION, Entry);
        if (candidate->Handle != handle) continue;
        if (candidate->Running == KeGetCurrentThread()) {
            KeReleaseSpinLock(&compatLock, irql);
            return STATUS_INVALID_DEVICE_STATE;
        }
        RemoveEntryList(entry);
        registration = candidate;
        break;
    }
    KeReleaseSpinLock(&compatLock, irql);
    if (!registration) return STATUS_INVALID_PARAMETER;
    WhWaitForSingleObject(&registration->Done, Executive, KernelMode, FALSE, NULL);
    /* The registering thread can still be leaving KeSetEvent. */
    KeAcquireSpinLock(&compatLock, &irql);
    KeReleaseSpinLock(&compatLock, irql);
    WhFree(registration);
    return STATUS_SUCCESS;
}

/* Wake state is never saved because the host has no wake notifications. */
/* The mark is a bit of the IRP's Flags above every one the kernels and the
 * WDK 7.1 wdm.h use, as kernel/wdm600.c has it on Windows 95. A new or reused
 * IRP starts without it: IoInitializeIrp clears the field (record 0194). */
#define WH_600_SYSTEM_WAKE 0x10000000UL
static VOID NTAPI poSetSystemWake(PIRP irp) { irp->Flags |= WH_600_SYSTEM_WAKE; }
BOOLEAN NTAPI poGetSystemWake(PIRP irp) { return (BOOLEAN)((irp->Flags & WH_600_SYSTEM_WAKE) != 0); }

/* No session can enable a provider here, so its callback is never invoked
 * and is not kept. */
static NTSTATUS NTAPI etwRegister(const GUID *provider, PVOID callback, PVOID context, PULONGLONG handle)
{
    WH600_ETW_CHUNK *spare = NULL;
    ULONGLONG made;
    KIRQL irql;
    (void)callback; (void)context;
    if (!provider || !handle) return STATUS_INVALID_PARAMETER;
    *handle = 0;
    KeAcquireSpinLock(&compatLock, &irql);
    made = Wh600EtwAdd(&etwProviders, &spare);
    KeReleaseSpinLock(&compatLock, irql);
    if (!made) {
        spare = WhAlloc(NonPagedPool, sizeof(*spare));
        if (!spare) return STATUS_INSUFFICIENT_RESOURCES;
        WhZero(spare, sizeof(*spare));
        KeAcquireSpinLock(&compatLock, &irql);
        made = Wh600EtwAdd(&etwProviders, &spare);
        KeReleaseSpinLock(&compatLock, irql);
        if (spare) WhFree(spare);
        if (!made) return STATUS_INSUFFICIENT_RESOURCES;
    }
    *handle = made;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI etwUnregister(ULONGLONG handle)
{
    BOOLEAN removed;
    KIRQL irql;
    KeAcquireSpinLock(&compatLock, &irql);
    removed = Wh600EtwRemove(&etwProviders, handle);
    KeReleaseSpinLock(&compatLock, irql);
    return removed ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

/* The host's diagnostic output cannot enable providers. Legacy NT has
 * no ETW sessions, provider callbacks or trace buffers. */
static BOOLEAN NTAPI etwEventEnabled(ULONGLONG handle, PVOID descriptor) { (void)handle; (void)descriptor; return FALSE; }
static BOOLEAN NTAPI etwProviderEnabled(ULONGLONG handle, UCHAR level, ULONGLONG keyword)
{
    (void)handle; (void)level; (void)keyword;
    return FALSE;
}

/* EVENT_DESCRIPTOR and EVENT_DATA_DESCRIPTOR, WDK 7.1 etwtypes.h. */
typedef struct { USHORT Id; UCHAR Version, Channel, Level, Opcode; USHORT Task; ULONGLONG Keyword; } WH_ETW_EVENT;
typedef struct { ULONGLONG Pointer; ULONG Size, Reserved; } WH_ETW_DATA;

static NTSTATUS NTAPI etwWrite(ULONGLONG handle, const WH_ETW_EVENT *event, const GUID *activity,
                                ULONG count, const WH_ETW_DATA *data)
{
    ULONGLONG bytes = 0;
    ULONG i;
    /* No lock and no allocation: this may be called at HIGH_LEVEL. */
    NTSTATUS status = Wh600EtwWriteStatus(&etwProviders, handle, event, count, data);
    (void)activity;
    if (!NT_SUCCESS(status)) return status;
    if (etwLog) {
        for (i = 0; i < count; ++i) bytes += data[i].Size;
        WhLog("host: ETW event %u, %I64u bytes\n", (ULONG)event->Id, bytes);
    }
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI etwWriteTransfer(ULONGLONG handle, const WH_ETW_EVENT *event, const GUID *activity,
    const GUID *related, ULONG count, const WH_ETW_DATA *data)
{
    (void)related;
    return etwWrite(handle, event, activity, count, data);
}

/* The filter leaves sessions out, and the one flag there is, which keeps the
 * write from faulting on its data, matters to a session that reads them. */
static NTSTATUS NTAPI etwWriteEx(ULONGLONG handle, const WH_ETW_EVENT *event, ULONGLONG filter, ULONG flags,
    const GUID *activity, const GUID *related, ULONG count, const WH_ETW_DATA *data)
{
    (void)filter; (void)flags; (void)related;
    return etwWrite(handle, event, activity, count, data);
}

/* An event of that level and keyword with the text as its one item. */
static NTSTATUS NTAPI etwWriteString(ULONGLONG handle, UCHAR level, ULONGLONG keyword, const GUID *activity,
    PCWSTR string)
{
    WH_ETW_EVENT event;
    WH_ETW_DATA data;
    WhZero(&event, sizeof(event));
    event.Level = level;
    event.Keyword = keyword;
    data.Pointer = (ULONG_PTR)string;
    data.Size = etwLog ? Wh600TextBytes(string) : 0;    /* only the log uses it */
    data.Reserved = 0;
    return etwWrite(handle, &event, activity, 1, string ? &data : NULL);
}

typedef struct {
    LIST_ENTRY Entry;
    PKTHREAD Thread;
    GUID Id;
} WH_ACTIVITY;

/* A boot-time seed and atomic sequence let CREATE_ID run at HIGH_LEVEL.
 * The legacy UUID service is not callable there. */
static void createActivity(GUID *id)
{
    ULONG tick = (ULONG)interruptTime();
    *id = activitySeed;
    id->Data1 = (ULONG)WhInterlockedAdd(&activitySequence, 1);
    WhCopy(id->Data4 + 4, &tick, sizeof(tick));
}

static NTSTATUS NTAPI etwActivityIdControl(ULONG code, GUID *id)
{
    static const GUID zero = { 0 };
    LARGE_INTEGER poll;
    PKTHREAD thread;
    WH_ACTIVITY *current = NULL;
    PLIST_ENTRY entry, next;
    GUID newId, previous;
    BOOLEAN setting;
    KIRQL old;
    /* Activity operations can wait at APC_LEVEL, so exclude special
     * APCs too. The registry lock must stay at PASSIVE_LEVEL. */
    int mode = Wh600LockApcMode(FALSE, FALSE, FALSE, 0);
    /* EVENT_ACTIVITY_CTRL_* in WDK 7.1 etwtypes.h. */
    if (!id || code < 1 || code > 5) return STATUS_INVALID_PARAMETER;
    if (code == 3) { createActivity(id); return STATUS_SUCCESS; }
    if (KeGetCurrentIrql() > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    thread = KeGetCurrentThread();
    setting = (BOOLEAN)(code != 1);
    if (code == 5) createActivity(&newId);
    else if (setting) newId = *id;
    poll.QuadPart = 0;
    lock600(&activityLock, mode, &old);
    /* A referenced thread object cannot be recycled. Reap terminated
     * threads opportunistically on systems without a removable exit hook. */
    for (entry = activities.Flink; entry != &activities; entry = next) {
        WH_ACTIVITY *a = CONTAINING_RECORD(entry, WH_ACTIVITY, Entry);
        next = entry->Flink;
        if (a->Thread == thread) current = a;
        else if (KeWaitForSingleObject(a->Thread, Executive, KernelMode, FALSE, &poll) == STATUS_SUCCESS) {
            RemoveEntryList(entry);
            ObDereferenceObject(a->Thread);
            WhFree(a);
        }
    }
    previous = current ? current->Id : zero;
    if (setting) {
        if (RtlCompareMemory(&zero, &newId, sizeof(GUID)) == sizeof(GUID)) {
            if (current) {
                RemoveEntryList(&current->Entry);
                ObDereferenceObject(current->Thread);
                WhFree(current);
            }
        } else {
            if (!current) {
                current = WhAlloc(NonPagedPool, sizeof(*current));
                if (!current) { unlock600(&activityLock, mode, old); return STATUS_INSUFFICIENT_RESOURCES; }
                if (!NT_SUCCESS(ObReferenceObjectByPointer(thread, 0, NULL, KernelMode))) {
                    WhFree(current);
                    unlock600(&activityLock, mode, old);
                    return STATUS_INVALID_DEVICE_STATE;
                }
                current->Thread = thread;
                InsertTailList(&activities, &current->Entry);
            }
            current->Id = newId;
        }
    }
    unlock600(&activityLock, mode, old);
    if (code != 2) *id = previous;
    return STATUS_SUCCESS;
}

/* Legacy NT has no sleep state that stops the interrupt count. */
static ULONGLONG NTAPI keQueryUnbiasedInterruptTime(void) { return interruptTime(); }

typedef VOID (NTAPI *CALLOUT)(PVOID);
typedef VOID (NTAPI *STACK_LIMITS)(PULONG_PTR, PULONG_PTR);
static NTSTATUS NTAPI keExpandKernelStackAndCallout(CALLOUT callout, PVOID parameter, SIZE_T size)
{
    ULONG_PTR low, high, sp = (ULONG_PTR)&low;
    if (!callout) return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() > APC_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    /* Use the current stack only if the requested space fits, with room
     * for this wrapper and the call frame. A pool stack would leave NT's
     * stack bounds, guard page and exception state tied to the old stack.
     * These kernels expose no supported stack expansion/switch primitive. */
    ((STACK_LIMITS)kernel("IoGetStackLimits"))(&low, &high);
    if (sp < low || sp > high || sp - low < 256 || size > sp - low - 256)
        return STATUS_STACK_OVERFLOW;
    callout(parameter);
    return STATUS_SUCCESS;
}

typedef struct { GUID Format; ULONG Id; } WH_PROPERTY_KEY;

static BOOLEAN missingProperty(NTSTATUS status)
{
    return status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND;
}

/* WDK 7.1 devpkey.h: legacy properties with a matching device property.
 * The host supplies only the system data present on its PDOs; legacy NT
 * has no unified PnP property providers or localized system metadata. */
static NTSTATUS legacyProperty(PDEVICE_OBJECT pdo, const WH_PROPERTY_KEY *key,
    ULONG size, PVOID data, PULONG required, PULONG type)
{
    static const GUID device = { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80,0x20,0x67,0xd1,0x46,0xa8,0x50,0xe0 } };
    static const GUID instance = { 0x78c34fc8, 0x104a, 0x4aca, { 0x9e,0xa4,0x52,0x4d,0x52,0x99,0x6e,0x57 } };
    static const struct { ULONG Id; DEVICE_REGISTRY_PROPERTY Property; ULONG Type; } map[] = {
        { 2, DevicePropertyDeviceDescription, WH600_PROPERTY_STRING },
        { 3, DevicePropertyHardwareID, WH600_PROPERTY_STRING_LIST },
        { 4, DevicePropertyCompatibleIDs, WH600_PROPERTY_STRING_LIST },
        { 9, DevicePropertyClassName, WH600_PROPERTY_STRING },
        { 10, DevicePropertyClassGuid, WH600_PROPERTY_GUID },
        { 11, DevicePropertyDriverKeyName, WH600_PROPERTY_STRING },
        { 13, DevicePropertyManufacturer, WH600_PROPERTY_STRING },
        { 14, DevicePropertyFriendlyName, WH600_PROPERTY_STRING },
        { 15, DevicePropertyLocationInformation, WH600_PROPERTY_STRING },
        { 16, DevicePropertyPhysicalDeviceObjectName, WH600_PROPERTY_STRING },
        { 21, DevicePropertyBusTypeGuid, WH600_PROPERTY_GUID },
        { 22, DevicePropertyLegacyBusType, WH600_PROPERTY_UINT32 },
        { 23, DevicePropertyBusNumber, WH600_PROPERTY_UINT32 },
        { 24, DevicePropertyEnumeratorName, WH600_PROPERTY_STRING },
        { 30, DevicePropertyAddress, WH600_PROPERTY_UINT32 },
        { 33, DevicePropertyRemovalPolicy, WH600_PROPERTY_UINT32 },
        { 36, DevicePropertyInstallState, WH600_PROPERTY_UINT32 }
    };
    ULONG i;
    NTSTATUS status;
    if (key->Id == 256 && RtlCompareMemory(&key->Format, &instance, sizeof(GUID)) == sizeof(GUID)) {
        status = WhDeviceInstanceProperty(pdo, size, data, required);
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_TOO_SMALL) *type = WH600_PROPERTY_STRING;
        return status;
    }
    if (RtlCompareMemory(&key->Format, &device, sizeof(GUID)) != sizeof(GUID))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (map[i].Id != key->Id) continue;
        if (map[i].Property == DevicePropertyClassGuid) {
            typedef NTSTATUS (NTAPI *PARSE_GUID)(PCUNICODE_STRING, GUID *);
            PARSE_GUID parse = (PARSE_GUID)kernel("RtlGUIDFromString");
            WCHAR text[WH_CLASS_CHARS];
            UNICODE_STRING string;
            GUID guid;
            ULONG bytes;
            status = WhIoGetDeviceProperty(pdo, map[i].Property, sizeof(text), text, &bytes);
            if (NT_SUCCESS(status)) {
                RtlInitUnicodeString(&string, text);
                status = parse(&string, &guid);
                if (NT_SUCCESS(status)) {
                    *required = sizeof(guid);
                    if (size < sizeof(guid)) status = STATUS_BUFFER_TOO_SMALL;
                    else WhCopy(data, &guid, sizeof(guid));
                }
            }
        } else status = WhIoGetDeviceProperty(pdo, map[i].Property, size, data, required);
        if (status == STATUS_BUFFER_OVERFLOW) status = STATUS_BUFFER_TOO_SMALL;
        if (NT_SUCCESS(status) || status == STATUS_BUFFER_TOO_SMALL) *type = map[i].Type;
        return status;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

/* Non-neutral locales use distinct keys. Volatile values live in an NT
 * volatile subkey and disappear when the hive is unloaded. A value stores
 * the DEVPROPTYPE and data together so readers never see a mismatched pair. */
static NTSTATUS openProperties(HANDLE parent, ULONG lcid, BOOLEAN transient, BOOLEAN create, PHANDLE key)
{
    WCHAR path[20];
    HANDLE properties, scope = NULL;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    NTSTATUS status;
    ULONG disposition;
    status = WhOpenKey(&properties, parent, L"Properties", create);
    if (!NT_SUCCESS(status)) return status;
    if (!lcid && !transient) { *key = properties; return STATUS_SUCCESS; }
    WhWcsCopy(path, transient ? L"Volatile" : L"Locale", 20);
    if (lcid) WhWcsAppendHex(path, lcid, 8, 20);
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, properties, NULL);
    if (create)
        status = WhCreateKey(&scope, KEY_ALL_ACCESS, &attributes, 0, NULL,
                             transient ? REG_OPTION_VOLATILE : REG_OPTION_NON_VOLATILE, &disposition);
    else status = ZwOpenKey(&scope, KEY_ALL_ACCESS, &attributes);
    ZwClose(properties);
    if (NT_SUCCESS(status)) *key = scope;
    return status;
}

static void propertyName(WCHAR *name, const WH_PROPERTY_KEY *key)
{
    WhGuidText(name, &key->Format, 50);
    WhWcsAppend(name, L",", 50);
    WhWcsAppendDec(name, key->Id, 50);
}

static NTSTATUS readProperty(HANDLE key, PCWSTR name, ULONG size, PVOID data, PULONG required, PULONG type)
{
    ULONG bytes = 0, registryType;
    ULONG *record;
    NTSTATUS status = WhQueryValue(key, name, NULL, NULL, &bytes);
    if (status != STATUS_BUFFER_OVERFLOW && !NT_SUCCESS(status)) return status;
    if (bytes < sizeof(ULONG) || bytes > MAXULONG - sizeof(KEY_VALUE_PARTIAL_INFORMATION))
        return STATUS_DATA_ERROR;
    record = WhAlloc(PagedPool, bytes);
    if (!record) return STATUS_INSUFFICIENT_RESOURCES;
    status = WhQueryValue(key, name, &registryType, record, &bytes);
    if (NT_SUCCESS(status)) {
        if (registryType != REG_BINARY || bytes < sizeof(ULONG)) status = STATUS_DATA_ERROR;
        else {
            *type = record[0];
            *required = bytes - sizeof(ULONG);
            if (size < *required) status = STATUS_BUFFER_TOO_SMALL;
            else if (*required) WhCopy(data, record + 1, *required);
        }
    }
    WhFree(record);
    return status;
}

static NTSTATUS storedProperty(HANDLE parent, const WH_PROPERTY_KEY *property, ULONG lcid,
    ULONG size, PVOID data, PULONG required, PULONG type)
{
    WCHAR name[50];
    HANDLE key;
    NTSTATUS status;
    unsigned i;
    propertyName(name, property);
    for (i = 0; i < 2; ++i) {
        status = openProperties(parent, lcid, (BOOLEAN)(i == 0), FALSE, &key);
        if (NT_SUCCESS(status)) {
            status = readProperty(key, name, size, data, required, type);
            ZwClose(key);
        }
        if (!missingProperty(status)) return status;
    }
    return STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS deleteProperty(HANDLE parent, ULONG lcid, BOOLEAN transient, PCWSTR name)
{
    HANDLE key;
    UNICODE_STRING value;
    NTSTATUS status = openProperties(parent, lcid, transient, FALSE, &key);
    if (NT_SUCCESS(status)) {
        RtlInitUnicodeString(&value, name);
        status = ZwDeleteValueKey(key, &value);
        ZwClose(key);
    }
    return missingProperty(status) ? STATUS_SUCCESS : status;
}

static NTSTATUS writeProperty(HANDLE parent, const WH_PROPERTY_KEY *property, ULONG lcid, ULONG flags,
    ULONG type, ULONG size, PVOID data)
{
    WCHAR name[50];
    HANDLE key;
    ULONG *record;
    BOOLEAN transient = (BOOLEAN)(!(flags & WH600_PROPERTY_PERSISTENT));
    NTSTATUS status;
    propertyName(name, property);
    if (!data) {
        status = deleteProperty(parent, lcid, TRUE, name);
        return NT_SUCCESS(status) ? deleteProperty(parent, lcid, FALSE, name) : status;
    }
    if (size > MAXULONG - sizeof(ULONG)) return STATUS_INVALID_PARAMETER;
    record = WhAlloc(PagedPool, size + sizeof(ULONG));
    if (!record) return STATUS_INSUFFICIENT_RESOURCES;
    record[0] = type;
    if (size) WhCopy(record + 1, data, size);
    status = openProperties(parent, lcid, transient, TRUE, &key);
    if (NT_SUCCESS(status)) {
        status = WhSetValue(key, name, REG_BINARY, record, size + sizeof(ULONG));
        ZwClose(key);
    }
    WhFree(record);
    if (NT_SUCCESS(status)) status = deleteProperty(parent, lcid, (BOOLEAN)!transient, name);
    return status;
}

/* The numeric link is reassigned each start. Its registry entry resolves
 * to storage keyed by the device instance, category and reference. */
static NTSTATUS openInterfaceProperties(PUNICODE_STRING link, BOOLEAN create, PHANDLE key)
{
    WCHAR instance[sizeof(((WH_NODE *)0)->KeyPath) / sizeof(WCHAR)];
    WCHAR category[40], reference[WH600_REFERENCE_MAX + 1], encoded[WH600_REFERENCE_KEY_CHARS];
    const WCHAR *path[3];
    HANDLE entry, parent, child;
    ULONG type, bytes, i, chars, offset;
    NTSTATUS status;
    status = WhOpenInterfaceKey(link, &entry);
    if (!NT_SUCCESS(status)) return status;
    bytes = sizeof(instance);
    status = WhQueryValue(entry, L"PropertyInstance", &type, instance, &bytes);
    if (!NT_SUCCESS(status) || type != REG_SZ || bytes < 2 || bytes % 2 || instance[bytes / 2 - 1]) {
        ZwClose(entry);
        return NT_SUCCESS(status) ? STATUS_DATA_ERROR : status;
    }
    bytes = sizeof(category);
    status = WhQueryValue(entry, L"Category", &type, category, &bytes);
    if (!NT_SUCCESS(status) || type != REG_SZ || bytes != 39 * sizeof(WCHAR) || category[38]) {
        ZwClose(entry);
        return NT_SUCCESS(status) ? STATUS_DATA_ERROR : status;
    }
    bytes = sizeof(reference);
    status = WhQueryValue(entry, L"Reference", &type, reference, &bytes);
    ZwClose(entry);
    if (!NT_SUCCESS(status)) return status;
    if (type != REG_SZ || bytes < sizeof(WCHAR) || bytes % sizeof(WCHAR)) return STATUS_DATA_ERROR;
    chars = bytes / sizeof(WCHAR) - 1;
    if (reference[chars] || !Wh600ReferenceValid(reference, chars)) return STATUS_DATA_ERROR;
    path[0] = L"InterfaceProperties";
    path[1] = instance;
    path[2] = category;
    status = WhOpenKey(&parent, NULL, WhHostRegistryPath.Buffer, FALSE);
    if (!NT_SUCCESS(status)) return status;
    for (i = 0; i < sizeof(path) / sizeof(path[0]); ++i) {
        status = WhOpenKey(&child, parent, path[i], create);
        ZwClose(parent);
        if (!NT_SUCCESS(status)) return status;
        parent = child;
    }
    offset = 0;
    do {
        offset += Wh600ReferenceKeyPart(reference + offset, chars - offset, encoded);
        status = WhOpenKey(&child, parent, encoded, create);
        ZwClose(parent);
        if (!NT_SUCCESS(status)) return status;
        parent = child;
    } while (offset < chars);
    *key = parent;
    return STATUS_SUCCESS;
}

static NTSTATUS openPropertyParent(PDEVICE_OBJECT device, PUNICODE_STRING link, BOOLEAN create, PHANDLE key)
{
    return link ? openInterfaceProperties(link, create, key) :
        WhIoOpenDeviceRegistryKey(device, PLUGPLAY_REGKEY_DEVICE, KEY_ALL_ACCESS, key);
}

static NTSTATUS getProperty(PDEVICE_OBJECT device, PUNICODE_STRING link, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG size, PVOID data, PULONG required, PULONG type)
{
    HANDLE parent;
    NTSTATUS status;
    if (!key || !required || !type || (size && !data) || !Wh600PropertyOptions(lcid, flags, FALSE))
        return STATUS_INVALID_PARAMETER;
    *required = *type = 0;
    /* NT 3.x registry exports are documented for PASSIVE_LEVEL. */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (registryApcMode == WH600_APC_UNAVAILABLE) return STATUS_NOT_SUPPORTED;
    lock600(&propertyLock, registryApcMode, NULL);
    status = openPropertyParent(device, link, FALSE, &parent);
    if (NT_SUCCESS(status)) {
        status = storedProperty(parent, key, lcid, size, data, required, type);
        ZwClose(parent);
    }
    unlock600(&propertyLock, registryApcMode, PASSIVE_LEVEL);
    if (missingProperty(status))
        status = link ? STATUS_OBJECT_NAME_NOT_FOUND : legacyProperty(device, key, size, data, required, type);
    return status;
}

static NTSTATUS setProperty(PDEVICE_OBJECT device, PUNICODE_STRING link, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG type, ULONG size, PVOID data)
{
    HANDLE parent;
    NTSTATUS status;
    if (!key || (!data && size) || !Wh600PropertyOptions(lcid, flags, TRUE))
        return STATUS_INVALID_PARAMETER;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return STATUS_INVALID_DEVICE_STATE;
    if (registryApcMode == WH600_APC_UNAVAILABLE) return STATUS_NOT_SUPPORTED;
    lock600(&propertyLock, registryApcMode, NULL);
    status = openPropertyParent(device, link, (BOOLEAN)(data != NULL), &parent);
    if (NT_SUCCESS(status)) {
        status = writeProperty(parent, key, lcid, flags, type, size, data);
        ZwClose(parent);
    } else if (!data && missingProperty(status)) status = STATUS_SUCCESS;
    unlock600(&propertyLock, registryApcMode, PASSIVE_LEVEL);
    return status;
}

static NTSTATUS NTAPI ioGetDevicePropertyData(PDEVICE_OBJECT pdo, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG size, PVOID data, PULONG required, PULONG type)
{
    return getProperty(pdo, NULL, key, lcid, flags, size, data, required, type);
}

static NTSTATUS NTAPI ioSetDevicePropertyData(PDEVICE_OBJECT pdo, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG type, ULONG size, PVOID data)
{
    return setProperty(pdo, NULL, key, lcid, flags, type, size, data);
}

static NTSTATUS NTAPI ioGetDeviceInterfacePropertyData(PUNICODE_STRING link, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG size, PVOID data, PULONG required, PULONG type)
{
    if (!link) return STATUS_INVALID_PARAMETER;
    return getProperty(NULL, link, key, lcid, flags, size, data, required, type);
}

static NTSTATUS NTAPI ioSetDeviceInterfacePropertyData(PUNICODE_STRING link, const WH_PROPERTY_KEY *key,
    ULONG lcid, ULONG flags, ULONG type, ULONG size, PVOID data)
{
    if (!link) return STATUS_INVALID_PARAMETER;
    return setProperty(NULL, link, key, lcid, flags, type, size, data);
}

/* Each dereference here is the kernel's own or, for the host's private
 * timers, the host's. */
static VOID NTAPI obDereferenceObjectDeferDelete(PVOID object)
{
    Wh600DeferDelete(dereferenceHosted, object);
}

static VOID NTAPI obDereferenceObjectDeferDeleteWithTag(PVOID object, ULONG tag)
{
    (void)tag;
    obDereferenceObjectDeferDelete(object);
}

static USHORT NTAPI keQueryHighestNodeNumber(VOID) { return 0; }

static NTSTATUS NTAPI ioGetAffinityInterrupt(PKINTERRUPT interrupt, WH_GROUP_AFFINITY *affinity)
{
    KAFFINITY mask;
    NTSTATUS status;
    if (!interrupt || !affinity) return STATUS_INVALID_PARAMETER;
    status = Wh600InterruptAffinity(WhInterruptMask(interrupt), knownActive, &mask);
    if (!NT_SUCCESS(status)) return status;
    affinity->Mask = mask;
    affinity->Group = affinity->Reserved[0] = affinity->Reserved[1] = affinity->Reserved[2] = 0;
    return STATUS_SUCCESS;
}

/* A threaded DPC may run at DISPATCH_LEVEL: Windows runs it as an ordinary
 * DPC when threaded DPCs are turned off, and every routine must allow it.
 * These kernels have no other kind. */
static VOID NTAPI keInitializeThreadedDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    KeInitializeDpc(dpc, routine, context);
}

/* The WDK 8 activity call takes one parameter-block pointer. */
static VOID NTAPI ioReportInterruptActive(PVOID parameters) { (void)parameters; }
static VOID NTAPI ioReportInterruptInactive(PVOID parameters) { (void)parameters; }

static NTSTATUS NTAPI ioUnregisterPlugPlayNotificationEx(PVOID handle)
{
    return WkNotifyRemoveEx(handle);
}

/* The old registry API cannot enforce the type of a direct buffer write.
 * RTL_QUERY_REGISTRY_TYPECHECK is 0x100 in the WDK 8 wdm.h. */
static NTSTATUS NTAPI rtlQueryRegistryValuesEx(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    PRTL_QUERY_REGISTRY_TABLE entry;
    for (entry = table; entry->QueryRoutine || entry->Name; ++entry)
        if (entry->Flags & 0x100) return STATUS_NOT_SUPPORTED;
    return RtlQueryRegistryValues(relative, (PWSTR)path, table, context, environment);
}

typedef ULONG (NTAPI *RANDOM_FN)(PULONG);

static PVOID NTAPI allocateRundownPool(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    return taggedAllocate ? taggedAllocate(type, bytes, tag) : ExAllocatePool(type, bytes);
}

static PVOID NTAPI exAllocateCacheAwareRundownProtection(POOL_TYPE type, ULONG tag)
{
    return Wh600RundownAllocate(allocateRundownPool, type, tag);
}

static VOID NTAPI exFreeCacheAwareRundownProtection(PVOID rundown)
{
    ExFreePool(rundown);
}

PMDL NTAPI WhAllocatePagesForMdlEx(PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS skip, SIZE_T bytes, MEMORY_CACHING_TYPE cache, ULONG flags);

/* The range 0 to MAXLONG - 1 and the updated seed are the contract; the
 * sequence is not documented. */
static ULONG NTAPI rtlRandomEx(PULONG seed)
{
    RANDOM_FN random = (RANDOM_FN)WhSystemRoutine("RtlRandom");
    return random ? random(seed) : Wh600NextRandom(seed);
}

/* The run-time routine Windows 7's kernel exports and NT 3.1 to 4.0 lack, the
 * subset of wdmscanf.h (record 0086, amendment 6); cdecl, being variadic. */
static int WK_CDECL sscanfS(const char *input, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = wkScanS(input, format, args);
    va_end(args);
    return result;
}

/* The secure run-time routines and the performance counter library of
 * Windows 7's kernel (record 0086, amendment 8), over the host's nonpaged
 * pool and its compatibility lock. */
static KIRQL pcwLock(VOID)
{
    KIRQL irql;
    KeAcquireSpinLock(&compatLock, &irql);
    return irql;
}
/* Wide text goes through the system's code page. */
unsigned WkFormatAnsiChar(unsigned short c, unsigned char bytes[2]);   /* hlog.c */
#define WK_CRT_ANSI_CHAR WkFormatAnsiChar
#define WK_PCW_ALLOC(bytes) WhAlloc(NonPagedPool, (bytes))
#define WK_PCW_FREE(block) WhFree(block)
#define WK_PCW_LOCK_T KIRQL
#define WK_PCW_LOCK() pcwLock()
#define WK_PCW_UNLOCK(token) KeReleaseSpinLock(&compatLock, (token))
#include "../kernel/wdm7rt.h"

/* The page's status for more counters than there can be, before wdmpcw.h
 * reads the array. */
static NTSTATUS NTAPI pcwRegister(PVOID *registration, PVOID info)
{
    if (info && Wh600PcwTooMany(((const WK_PCW_INFO *)info)->CounterCount, sizeof(WK_PCW_COUNTER)))
        return STATUS_INTEGER_OVERFLOW;
    return w7PcwRegister(registration, info);
}

static NTSTATUS NTAPI pcwCreateInstance(PVOID *instance, PVOID registration, PVOID name, ULONG count, PVOID data)
{
    WK_PCW_REGISTRATION **link;
    WK_PCW_LOCK_T token;
    BOOLEAN more;
    if (Wh600PcwTooMany(count, sizeof(WK_PCW_DATA))) return STATUS_INTEGER_OVERFLOW;
    /* Windows 7 refuses more blocks than the counters use, too. */
    if (instance && name) {
        token = WK_PCW_LOCK();
        link = wkPcwFind(registration);
        more = (BOOLEAN)(link && count > (*link)->Blocks);
        WK_PCW_UNLOCK(token);
        if (more) return STATUS_INVALID_PARAMETER_4;
    }
    return w7PcwCreateInstance(instance, registration, name, count, data);
}

NTSTATUS NTAPI WhRtlGetVersion600(WK_XP_VERSION *version);
PVOID WhXpVersionFallback(void);

#define E(name, fn) { name, (PVOID)(fn) }
#define KMDF_EXPORT(name, fn) E(#name, fn),
const WH_EXPORT WhWdm600Exports[] = {
    E("KeInitializeGuardedMutex", keInitializeGuardedMutex),
    E("KeAcquireGuardedMutex", keAcquireGuardedMutex),
    E("KeReleaseGuardedMutex", keReleaseGuardedMutex),
    E("KeTryToAcquireGuardedMutex", keTryToAcquireGuardedMutex),
    WH600_KMDF_EXPORTS(KMDF_EXPORT)
    E("KeFlushQueuedDpcs", keFlushQueuedDpcs),
    E("KeRegisterBugCheckReasonCallback", keRegisterBugCheckReasonCallback),
    E("KeDeregisterBugCheckReasonCallback", keDeregisterBugCheckReasonCallback),
    E("IoCsqInitializeEx", WkIoCsqInitializeEx), E("IoCsqInsertIrpEx", WkIoCsqInsertIrpEx),
    E("RtlIsNtDdiVersionAvailable", rtlIsNtDdiVersionAvailable),
    E("RtlIsServicePackVersionInstalled", rtlIsServicePackVersionInstalled),
    E("KeQueryActiveProcessorCount", keQueryActiveProcessorCount), E("KeQueryActiveProcessorCountEx", keQueryActiveProcessorCountEx),
    E("KeQueryMaximumProcessorCount", keQueryMaximumProcessorCount), E("KeQueryMaximumProcessorCountEx", keQueryMaximumProcessorCountEx),
    E("IoSizeofWorkItem", ioSizeofWorkItem), E("IoInitializeWorkItem", ioInitializeWorkItem),
    E("IoUninitializeWorkItem", ioUninitializeWorkItem), E("IoQueueWorkItemEx", ioQueueWorkItemEx),
    E("IoTryQueueWorkItem", ioTryQueueWorkItem),
    E("PoRegisterPowerSettingCallback", poRegisterPowerSettingCallback),
    E("PoUnregisterPowerSettingCallback", poUnregisterPowerSettingCallback),
    E("PoSetSystemWake", poSetSystemWake),
    E("EtwRegister", etwRegister), E("EtwUnregister", etwUnregister), E("EtwEventEnabled", etwEventEnabled),
    E("EtwProviderEnabled", etwProviderEnabled), E("EtwWrite", etwWrite), E("EtwWriteTransfer", etwWriteTransfer),
    E("EtwWriteEx", etwWriteEx), E("EtwWriteString", etwWriteString),
    E("EtwActivityIdControl", etwActivityIdControl),
    E("KeQueryUnbiasedInterruptTime", keQueryUnbiasedInterruptTime),
    E("KeExpandKernelStackAndCallout", keExpandKernelStackAndCallout),
    E("IoGetDevicePropertyData", ioGetDevicePropertyData), E("IoSetDevicePropertyData", ioSetDevicePropertyData),
    E("IoGetDeviceInterfacePropertyData", ioGetDeviceInterfacePropertyData),
    E("IoSetDeviceInterfacePropertyData", ioSetDeviceInterfacePropertyData),
    E("KeQueryGroupAffinity", keQueryGroupAffinity), E("KeQueryMaximumGroupCount", keQueryMaximumGroupCount),
    E("KeSetSystemGroupAffinityThread", keSetSystemGroupAffinityThread),
    E("KeRevertToUserGroupAffinityThread", keRevertToUserGroupAffinityThread),
    E("KeSetSystemAffinityThreadEx", keSetSystemAffinityThreadEx),
    E("KeRevertToUserAffinityThreadEx", keRevertToUserAffinityThreadEx),
    E("KeGetProcessorNumberFromIndex", keGetProcessorNumberFromIndex),
    E("KeGetProcessorIndexFromNumber", keGetProcessorIndexFromNumber),
    E("KeSetTargetProcessorDpcEx", keSetTargetProcessorDpcEx),
    E("KeSaveExtendedProcessorState", Wh600SaveExtendedState),
    E("KeRestoreExtendedProcessorState", Wh600RestoreExtendedState),
    E("IoRegisterContainerNotification", Wh600RegisterContainer),
    E("IoUnregisterContainerNotification", Wh600UnregisterContainer),
    E("IoGetContainerInformation", Wh600ContainerInformation),
    E("CmKeyObjectType", &WhKeyType),
    E("IoReportInterruptActive", ioReportInterruptActive), E("IoReportInterruptInactive", ioReportInterruptInactive),
    E("IoUnregisterPlugPlayNotificationEx", ioUnregisterPlugPlayNotificationEx),
    E("RtlQueryRegistryValuesEx", rtlQueryRegistryValuesEx), E("RtlRandomEx", rtlRandomEx),
    E("ObDereferenceObjectDeferDelete", obDereferenceObjectDeferDelete),
    E("ObDereferenceObjectDeferDeleteWithTag", obDereferenceObjectDeferDeleteWithTag),
    E("ObReferenceObjectByHandleWithTag", Wh600ReferenceByHandleTag),
    E("ObReferenceObjectByPointerWithTag", Wh600ReferenceByPointerTag),
    E("ObfReferenceObjectWithTag", Wh600ReferenceTag),
    E("ObfDereferenceObjectWithTag", Wh600DereferenceTag),
    E("KeAreAllApcsDisabled", Wh600AllApcsDisabled),
    E("KeAcquireGuardedMutexUnsafe", Wh600AcquireMutexUnsafe),
    E("KeReleaseGuardedMutexUnsafe", Wh600ReleaseMutexUnsafe),
    E("KeAcquireSpinLockForDpc", Wh600AcquireLockForDpc),
    E("KeReleaseSpinLockForDpc", Wh600ReleaseLockForDpc),
    E("KeAcquireInStackQueuedSpinLockForDpc", Wh600AcquireQueuedLockForDpc),
    E("KeReleaseInStackQueuedSpinLockForDpc", Wh600ReleaseQueuedLockForDpc),
    E("ExAllocateCacheAwareRundownProtection", exAllocateCacheAwareRundownProtection),
    E("ExFreeCacheAwareRundownProtection", exFreeCacheAwareRundownProtection),
    E("ExInitializeRundownProtection", Wh600RundownInitialize),
    E("ExReInitializeRundownProtection", Wh600RundownInitialize),
    E("ExAcquireRundownProtection", Wh600RundownAcquire),
    E("ExAcquireRundownProtectionEx", Wh600RundownAcquireEx),
    E("ExReleaseRundownProtection", Wh600RundownRelease),
    E("ExReleaseRundownProtectionEx", Wh600RundownReleaseEx),
    E("ExRundownCompleted", Wh600RundownCompleted),
    E("ExWaitForRundownProtectionRelease", Wh600RundownWait),
    E("ExReInitializeRundownProtectionCacheAware", Wh600RundownInitialize),
    E("ExAcquireRundownProtectionCacheAware", Wh600RundownAcquire),
    E("ExAcquireRundownProtectionCacheAwareEx", Wh600RundownAcquireEx),
    E("ExReleaseRundownProtectionCacheAware", Wh600RundownRelease),
    E("ExReleaseRundownProtectionCacheAwareEx", Wh600RundownReleaseEx),
    E("ExRundownCompletedCacheAware", Wh600RundownCompleted),
    E("ExWaitForRundownProtectionReleaseCacheAware", Wh600RundownWait),
    E("MmAllocatePagesForMdlEx", WhAllocatePagesForMdlEx),
    E("MmBadPointer", &badPointer),
    E("ExInitializeLookasideListEx", exInitializeLookasideListEx),
    E("ExDeleteLookasideListEx", exDeleteLookasideListEx),
    E("ExFlushLookasideListEx", exFlushLookasideListEx),
    E("IoGetAffinityInterrupt", ioGetAffinityInterrupt),
    E("KeQueryHighestNodeNumber", keQueryHighestNodeNumber),
    E("KeInitializeThreadedDpc", keInitializeThreadedDpc),
    E("KeSetCoalescableTimer", Wh600CoalescableTimer),
    E("PoCreatePowerRequest", Wh600CreatePowerRequest),
    E("PoSetPowerRequest", Wh600SetPowerRequest),
    E("PoClearPowerRequest", Wh600ClearPowerRequest),
    E("PoDeletePowerRequest", Wh600DeletePowerRequest),
    E("RtlCompareUnicodeStrings", Wh600CompareStrings),
    E("sscanf_s", sscanfS),
    E("PcwCloseInstance", w7PcwCloseInstance), E("PcwCreateInstance", pcwCreateInstance),
    E("PcwAddInstance", Wh600PcwAddInstance), E("PcwRegister", pcwRegister), E("PcwUnregister", w7PcwUnregister),
    E("memcpy_s", w7MemcpyS), E("sprintf_s", w7SprintfS), E("strcat_s", w7StrcatS),
    E("strcpy_s", w7StrcpyS), E("strncpy_s", w7StrncpyS), E("strnlen", w7Strnlen),
    E("IoGetDeviceNumaNode", WhCov2IoGetDeviceNumaNode),
    E("KeGetCurrentNodeNumber", WhCov2KeGetCurrentNodeNumber),
    E("KeQueryNodeActiveAffinity", WhCov2KeQueryNodeActiveAffinity),
    E("KeQueryNodeMaximumProcessorCount", WhCov2KeQueryNodeMaximumProcessorCount),
    E("PoStartDeviceBusy", WhCov2PoStartDeviceBusy),
    E("PoEndDeviceBusy", WhCov2PoEndDeviceBusy),
    E("PoSetDeviceBusyEx", WhCov2PoSetDeviceBusyEx),
    E("PoQueryWatchdogTime", WhCov2PoQueryWatchdogTime),
    E("KeQueryDpcWatchdogInformation", WhCov2KeQueryDpcWatchdogInformation),
    E("KeRegisterProcessorChangeCallback", WhCov2KeRegisterProcessorChangeCallback),
    E("KeDeregisterProcessorChangeCallback", WhCov2KeDeregisterProcessorChangeCallback),
    E("MmIsDriverVerifyingByAddress", WhCov2MmIsDriverVerifyingByAddress),
    E("RtlGetEnabledExtendedFeatures", WhCov2RtlGetEnabledExtendedFeatures),
    E("RtlNumberOfSetBitsUlongPtr", WhCov2RtlNumberOfSetBitsUlongPtr),
    E("PsWrapApcWow64Thread", WhCov2PsWrapApcWow64Thread),
    E("RtlUTF8ToUnicodeN", WhCov2RtlUTF8ToUnicodeN),
    E("RtlUnicodeToUTF8N", WhCov2RtlUnicodeToUTF8N),
    E("RtlCmEncodeMemIoResource", WhCov2RtlCmEncodeMemIoResource),
    E("RtlCmDecodeMemIoResource", WhCov2RtlCmDecodeMemIoResource),
    E("RtlIoEncodeMemIoResource", WhCov2RtlIoEncodeMemIoResource),
    E("RtlIoDecodeMemIoResource", WhCov2RtlIoDecodeMemIoResource),
    E("RtlFindClosestEncodableLength", WhCov2RtlFindClosestEncodableLength),
    E("FirstEntrySList", WhCov2FirstEntrySList),
    E("ExEnterCriticalRegionAndAcquireResourceExclusive", WhCov2ExEnterCriticalRegionAndAcquireResourceExclusive),
    E("ExEnterCriticalRegionAndAcquireResourceShared", WhCov2ExEnterCriticalRegionAndAcquireResourceShared),
    E("ExEnterCriticalRegionAndAcquireSharedWaitForExclusive", WhCov2ExEnterCriticalRegionAndAcquireSharedWaitForExclusive),
    E("ExSetResourceOwnerPointerEx", WhCov2ExSetResourceOwnerPointerEx),
    E("ExInitializeRundownProtectionCacheAware", WhCov2ExInitializeRundownProtectionCacheAware),
    E("ExSizeOfRundownProtectionCacheAware", WhCov2ExSizeOfRundownProtectionCacheAware),
    E("MmAllocateContiguousMemorySpecifyCacheNode", WhCov2MmAllocateContiguousMemorySpecifyCacheNode),
    E("MmIsIoSpaceActive", WhCov2MmIsIoSpaceActive),
    E("IoCheckShareAccessEx", WhCov2IoCheckShareAccessEx),
    E("IoSetShareAccessEx", WhCov2IoSetShareAccessEx),
    E("DbgSetDebugPrintCallback", WhCov2DbgSetDebugPrintCallback),
    E("ExReleaseResourceAndLeaveCriticalRegion", WhCov2ExReleaseResourceAndLeaveCriticalRegion),
    { NULL, NULL }
};
#undef KMDF_EXPORT


typedef struct {
    KEVENT Done;
    volatile LONG References;
    LONG Calls;
    PVOID Item;
} WH_WORK_TEST;

static VOID NTAPI testWork(PVOID object, PVOID context, PVOID item)
{
    WH_WORK_TEST *test = context;
    if (object == WhHostDriver && item == test->Item) ++test->Calls;
    ioUninitializeWorkItem(item);
    KeSetEvent(&test->Done, 0, FALSE);
    if (!WhInterlockedAdd(&test->References, -1)) WhFree(test);
}

ULONG WhWdm600SelfTest(void)
{
    typedef BOOLEAN (NTAPI *IS_WDM)(UCHAR, UCHAR);
    typedef BOOLEAN (NTAPI *IS_DDI)(ULONG);
    typedef PVOID (NTAPI *GET_ROUTINE)(PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *VERIFY)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    /* Neither a 6.00 table here nor NT 3.1 to 4.0 supplies these. */
    static const WCHAR *const missing[] = { L"IoCreateDeviceSecure", L"IoGetBootDiskInformationLite" };
    extern const WH_EXPORT WhKernelFallback3[];
    const WH_EXPORT *entry, *legacy;
    ULONG failures = 0, count, cpu, i, seed = 1;
    KAFFINITY mask;
    WH_PROCESSOR_NUMBER number;
    WH_GROUP_AFFINITY requested, previous;
    WK_XP_VERSION_EX version;
    RTL_QUERY_REGISTRY_TABLE registry[2];
    UNICODE_STRING name;
    KDPC dpc;
    WH_WORK_TEST *test;
    LARGE_INTEGER timeout;
    IS_WDM isWdm = (IS_WDM)kernel("IoIsWdmVersionAvailable");
    IS_DDI isDdi;
    GET_ROUTINE find = (GET_ROUTINE)kernel("MmGetSystemRoutineAddress");
    VERIFY verify;
    typedef WK_XP_CONDITIONS (NTAPI *SET_CONDITION)(WK_XP_CONDITIONS, ULONG, UCHAR);
    SET_CONDITION condition;
    WK_XP_CONDITIONS conditions = 0;
    BOOLEAN level600 = WhApproximate600 && WhSystemLevel == WH_LEVEL_600;
#define CHECK(c, what) do { if (!(c)) { ++failures; WhLog("selftest: %s FAILED\n", what); } else WhLog("selftest: %s ok\n", what); } while (0)
    CHECK(find != NULL, "MmGetSystemRoutineAddress");
    for (entry = WhWdm600Exports; entry->Name; ++entry) {
        WCHAR wide[64];
        PVOID address = kernel(entry->Name), expected = entry->Address;
        int requirement = Wh600ExportRequirement(entry->Name);
        if (!WhWdm600MaySupplyExport(requirement, entry->Name)) expected = NULL;
        if ((Wh600PrefersNative(requirement) ||
            !WhStrICmp(entry->Name, "RtlGetVersion") || !WhStrICmp(entry->Name, "PoGetSystemWake")) &&
            WhSystemRoutine(entry->Name))
            expected = WhSystemRoutine(entry->Name);
        for (i = 0; entry->Name[i]; ++i) wide[i] = (WCHAR)entry->Name[i];
        wide[i] = 0;
        RtlInitUnicodeString(&name, wide);
        if (!level600) {
            expected = WhSystemRoutine(entry->Name);
            if (!expected && requirement == WH600_NATIVE_FIRST) {
                for (legacy = WhKernelFallback3; legacy->Name; ++legacy) {
                    if (!WhStrICmp(legacy->Name, entry->Name)) {
                        expected = legacy->Address;
                        break;
                    }
                }
            }
            if (!WhStrICmp(entry->Name, "IoSetCompletionRoutineEx"))
                expected = address;
            if (!expected && WhApproximate && !WhStrICmp(entry->Name, "RtlGetVersion"))
                expected = WhXpVersionFallback();
            if (requirement == WH600_DPC_FLUSH && !expected)
                expected = WhFlushQueuedDpcsRoutine();
        }
        if (requirement == WH600_DPC_FLUSH && !WhSystemRoutine(entry->Name) &&
            WhWdm600MaySupplyExport(requirement, entry->Name))
            CHECK(WhFlushQueuedDpcsRoutine() != NULL, "KeFlushQueuedDpcs fallback");
        if (find && (find(&name) != expected ||
            ((level600 || requirement == WH600_NATIVE_FIRST) && address != expected))) CHECK(FALSE, entry->Name);
    }
    for (i = 0; find && i < sizeof(missing) / sizeof(missing[0]); ++i) {
        RtlInitUnicodeString(&name, missing[i]);
        CHECK(!find(&name), "unavailable dynamic routine");
    }
    RtlInitUnicodeString(&name, L"IoAllocateWorkItem");
    CHECK(find && find(&name) == kernel("IoAllocateWorkItem"), "base routine lookup");
    RtlInitUnicodeString(&name, L"MmAllocateMappingAddress");
    /* The reserved-mapping family is the host's own on every NT version
     * (hwdm.c, WhMdlOverride), not an option-only approximation. */
    CHECK(find && find(&name) && find(&name) == kernel("MmAllocateMappingAddress"),
        "WDM 1.20 reserved-mapping routine lookup");
    CHECK(isWdm && isWdm(6, 0) == (WhSystemLevel == WH_LEVEL_600) &&
        !isWdm(6, 1), "WDM 6.00 availability ceiling");
    if (!level600) return failures;

    isDdi = (IS_DDI)kernel("RtlIsNtDdiVersionAvailable");
    CHECK(isDdi && isDdi(WhLevelNtDdi(WhSystemLevel)) &&
        isDdi(0x06010000) == (WhSystemLevel == WH_LEVEL_600) && !isDdi(0x06020000), "NTDDI availability");
    isDdi = (IS_DDI)kernel("RtlIsServicePackVersionInstalled");
    CHECK(isDdi && isDdi(WhLevelNtDdi(WhSystemLevel)) &&
        isDdi(0x06010000) == (WhSystemLevel == WH_LEVEL_600) && !isDdi(0x06010100), "NTDDI service pack");
    CHECK(kernel("KeEnterGuardedRegion") == WhSystemRoutine("KeEnterGuardedRegion") &&
        kernel("KeLeaveGuardedRegion") == WhSystemRoutine("KeLeaveGuardedRegion"),
        "guarded regions require native APC exclusion");

    count = keQueryActiveProcessorCount(&mask);
    cpu = keGetCurrentProcessorNumberEx(&number);
    CHECK(count && count == Wh600ProcessorCount(mask) && count == keQueryActiveProcessorCountEx(0xffff),
        "active processor count");
    CHECK(number.Group == 0 && number.Reserved == 0 && number.Number == cpu &&
        Wh600ValidProcessor(0, cpu, mask), "current processor number");
    CHECK(keQueryMaximumGroupCount() == 1 && keQueryGroupAffinity(0) == mask &&
        !keQueryGroupAffinity(1), "processor group affinity");
    CHECK(keGetProcessorNumberFromIndex(cpu, &number) == STATUS_SUCCESS &&
        keGetProcessorIndexFromNumber(&number) == cpu, "processor number round trip");
    KeInitializeDpc(&dpc, flushDpc, NULL);          /* Only set the target, without queuing. */
    CHECK(keSetTargetProcessorDpcEx(&dpc, &number) ==
        (targetDpc || processorCount == 1 ? STATUS_SUCCESS : STATUS_NOT_IMPLEMENTED), "DPC target processor");
    number.Group = 1;
    CHECK(keGetProcessorIndexFromNumber(&number) == (ULONG)-1 &&
        keSetTargetProcessorDpcEx(&dpc, &number) == STATUS_INVALID_PARAMETER, "invalid processor group");
    if (Wh600ValidProcessor(0, cpu, mask)) {
        WhZero(&requested, sizeof(requested));
        requested.Mask = Wh600ProcessorBit(cpu);
        keSetSystemGroupAffinityThread(&requested, &previous);
        keRevertToUserGroupAffinityThread(&previous);
        CHECK(!previous.Mask && !previous.Group, "legacy group affinity restore");
        keRevertToUserAffinityThreadEx(keSetSystemAffinityThreadEx(requested.Mask));
    }

    ioReportInterruptActive(NULL);
    ioReportInterruptInactive(NULL);
    CHECK(ioUnregisterPlugPlayNotificationEx(NULL) == STATUS_INVALID_PARAMETER, "PnP unregister validation");
    CHECK(kernel("IoGetIoPriorityHint") == WhSystemRoutine("IoGetIoPriorityHint") &&
        kernel("IoSetIoPriorityHint") == WhSystemRoutine("IoSetIoPriorityHint"),
        "IRP priority hints require native lifetime tracking");
    WhZero(registry, sizeof(registry));
    registry[0].Name = L"SelfTest";
    registry[0].Flags = 0x100;
    CHECK(rtlQueryRegistryValuesEx(0, NULL, registry, NULL, NULL) == STATUS_NOT_SUPPORTED,
        "registry type-check validation");
    (void)rtlRandomEx(&seed);
    CHECK(kernel("ObDereferenceObjectDeferDelete") != NULL, "deferred dereference");
    CHECK(kernel("ZwDeviceIoControlFile") == WhSystemRoutine("ZwDeviceIoControlFile"), "native device I/O");
    verify = (VERIFY)kernel("RtlVerifyVersionInfo");
    version.Basic.Size = sizeof(version);
    condition = (SET_CONDITION)kernel("VerSetConditionMask");
    if (condition) {
        conditions = condition(conditions, VER_MAJORVERSION, VER_EQUAL);
        conditions = condition(conditions, VER_BUILDNUMBER, VER_EQUAL);
        conditions = condition(conditions, VER_SERVICEPACKMAJOR, VER_EQUAL);
        conditions = condition(conditions, VER_SUITENAME, VER_AND);
        conditions = condition(conditions, VER_PRODUCT_TYPE, VER_EQUAL);
    }
    CHECK(condition && verify && WhRtlGetVersion600(&version.Basic) == STATUS_SUCCESS &&
        verify(&version, VER_MAJORVERSION | VER_BUILDNUMBER | VER_SERVICEPACKMAJOR |
               VER_SUITENAME | VER_PRODUCT_TYPE, conditions) == STATUS_SUCCESS, "extended version verification");

    test = WhAlloc(NonPagedPool, sizeof(*test) + ioSizeofWorkItem());
    CHECK(test != NULL, "work item allocation");
    if (test) {
        test->Item = test + 1;
        test->Calls = 0;
        test->References = 2;
        KeInitializeEvent(&test->Done, NotificationEvent, FALSE);
        ioInitializeWorkItem(WhHostDriver, test->Item);
        ioQueueWorkItemEx(test->Item, testWork, DelayedWorkQueue, test);
        timeout.QuadPart = -50000000;
        CHECK(WhWaitForSingleObject(&test->Done, Executive, KernelMode, FALSE, &timeout) == STATUS_SUCCESS &&
            test->Calls == 1, "caller-allocated work item ran once");
        if (!WhInterlockedAdd(&test->References, -1)) WhFree(test);
    }
#undef CHECK
    return failures;
}
