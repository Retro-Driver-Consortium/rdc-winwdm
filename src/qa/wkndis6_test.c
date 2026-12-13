/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/wkvercap.h"
#include "../ndis/wkn6lookup.h"

/* Use the real reference, configuration and completion paths. Seed the
 * live adapter list directly so this test does not duplicate registration. */
#define pause corePause
#include "../ndis/wkn6core.c"
#undef pause

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define CHECK(expr) do { ++checks; assert(expr); } while (0)
static unsigned checks, locked, closed, forwarded, removed, logged, resetDone;
static WK6_ADAPTER adapter;
static WK6_DRIVER driver;
static int lowerAdapter, lowerConfig, failAllocation, sharedCalls;

#include "wkn6_library_test.h"

static unsigned spinInits;
static int waitingForWatchdog;
VOID KeInitializeSpinLock(KSPIN_LOCK *spin) { *spin = 0; ++spinInits; }
LONG InterlockedExchange(volatile LONG *target, LONG value)
{
    LONG old = *target;
    *target = value;
    return old;
}

VOID KeAcquireSpinLock(KSPIN_LOCK *spin, PKIRQL old)
{
    (void)spin;
    CHECK(!locked++);
    *old = PASSIVE_LEVEL;
}

VOID KeReleaseSpinLock(KSPIN_LOCK *spin, KIRQL old)
{
    (void)spin;
    CHECK(locked-- == 1 && old == PASSIVE_LEVEL);
}

static KIRQL irql;

VOID KeRaiseIrql(KIRQL to, PKIRQL old)
{
    CHECK(to >= irql);
    *old = irql;
    irql = to;
}

VOID KeLowerIrql(KIRQL to)
{
    CHECK(to <= irql);
    irql = to;
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)item; (void)type;
    abort();
}

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signaled)
{
    event->Type = type;
    event->Signaled = signaled;
}

LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    (void)increment;
    (void)wait;
    event->Signaled = TRUE;
    return 0;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)object; (void)reason; (void)mode; (void)alertable; (void)timeout;
    CHECK(!locked && irql == PASSIVE_LEVEL);
    if (waitingForWatchdog) pause();
    abort();
}

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    (void)type; (void)tag;
    if (failAllocation) return NULL;
    return malloc(bytes);
}

VOID ExFreePool(PVOID block) { free(block); }

KIRQL KeGetCurrentIrql(VOID) { return irql; }
VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    USHORT chars = 0;
    while (text[chars]) ++chars;
    name->Buffer = (PWSTR)text;
    name->Length = chars * sizeof(WCHAR);
    name->MaximumLength = name->Length + sizeof(WCHAR);
}
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name) { (void)name; return NULL; }
LONG ObfReferenceObject(PVOID object) { (void)object; return 1; }
LONG ObfDereferenceObject(PVOID object) { (void)object; return 0; }
ULONG DbgPrint(PCSTR format, ...) { (void)format; return 0; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
VOID NTAPI WkNdisSetBootLevels(ULONG, ULONG);

typedef VOID (WK6_API *READ_CONF)(WKN_STATUS *, PVOID *, PVOID, PUNICODE_STRING, ULONG);
typedef VOID (WK6_API *CLOSE_CONF)(PVOID);
typedef WKN_STATUS (WK6_API *REMOVE)(PVOID);
typedef VOID (__cdecl *ERROR_LOG)(PVOID, ULONG, ULONG, ...);
typedef VOID (WK6_API *SLEEP)(ULONG);

static void *nblAllocStub(size_t bytes, WKN6_U32 tag)
{
    return ExAllocatePoolWithTag(NonPagedPool, bytes, tag);
}
static PVOID mdlStub(PVOID data, WKN6_U32 bytes)
{
    (void)data; (void)bytes;
    abort();
}
static VOID mdlBuildStub(PVOID mdl) { (void)mdl; abort(); }
static int mdlDescribeStub(PVOID mdl, PVOID *next, const WKN6_U8 **data, WKN6_U32 *bytes)
{
    PMDL m = mdl;
    if (data) abort();
    *next = m->Next;
    *bytes = MmGetMdlByteCount(m);
    return 1;
}
static PVOID mdlPartialStub(PVOID mdl, WKN6_U32 start, WKN6_U32 length)
{
    (void)mdl; (void)start; (void)length;
    abort();
}
static VOID mdlLinkStub(PVOID mdl, PVOID next) { (void)mdl; (void)next; abort(); }
static KIRQL currentIrql(void) { return PASSIVE_LEVEL; }
/* Record 0119, processor-counts amendment */
static WKN6_U64 countsTime;
static WKN6_U64 countsInterruptTime(void) { return countsTime; }

static const WK6_KERNEL ops = {
    .InterruptTime = countsInterruptTime,
    .Allocate = nblAllocStub, .Free = ExFreePool, .AllocateMdl = mdlStub,
    .BuildMdl = mdlBuildStub, .FreeMdl = mdlBuildStub, .DescribeMdl = mdlDescribeStub,
    .PartialMdl = mdlPartialStub, .LinkMdl = mdlLinkStub, .Irql = currentIrql
};

static VOID WK6_API lowerRead(WKN_STATUS *status, PVOID *parameter, PVOID handle,
    PUNICODE_STRING key, ULONG type)
{
    CHECK(!locked && handle == &lowerConfig && !key && type == 5);
    *parameter = &lowerConfig;
    *status = WKN6_STATUS_SUCCESS;
}

static VOID WK6_API lowerClose(PVOID config)
{
    CHECK(!locked && config == &lowerConfig);
    ++closed;
}

static WKN_STATUS WK6_API lowerRemove(PVOID handle)
{
    CHECK(!locked && handle == &lowerAdapter && adapter.Refs == 1);
    ++removed;
    return WKN6_STATUS_SUCCESS;
}

static VOID __cdecl lowerLog(PVOID handle, ULONG code, ULONG count, ...)
{
    va_list args;
    CHECK(!locked && handle == &lowerAdapter && adapter.Refs == 1 && code == 3 && count == 2);
    va_start(args, count);
    CHECK(va_arg(args, ULONG) == 9);
    CHECK(va_arg(args, ULONG) == 17);
    va_end(args);
    ++logged;
}

static VOID WK6_API lowerSleep(ULONG delay)
{
    CHECK(!locked && delay == 7);
    ++forwarded;
}

static VOID WK6_API lowerReset(PVOID handle, ULONG status, BOOLEAN addressing)
{
    CHECK(!locked && handle == &lowerAdapter && adapter.Refs == 1);
    CHECK(status == WKN6_STATUS_SUCCESS && addressing);
    ++resetDone;
}

static VOID WK6_API lowerOpenChild(WKN_STATUS *status, PVOID parent,
    PUNICODE_STRING name, PVOID *child)
{
    CHECK(!locked && parent == &lowerConfig && name);
    *child = &lowerConfig;
    *status = WKN6_STATUS_SUCCESS;
}

static VOID WK6_API lowerOpenIndex(WKN_STATUS *status, PVOID parent, ULONG index,
    PUNICODE_STRING name, PVOID *child)
{
    static WCHAR text[] = { 'A', 0 };
    CHECK(!locked && parent == &lowerConfig && name && child);
    *status = WKN6_STATUS_FAILURE;
    if (index != 2) return;
    name->Buffer = text;
    name->Length = sizeof(WCHAR);
    name->MaximumLength = sizeof(text);
    *child = &lowerConfig;
    *status = WKN6_STATUS_SUCCESS;
}

static VOID WK6_API lowerShared(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID *address, PHYSICAL_ADDRESS *physical)
{
    CHECK(!locked && handle == &lowerAdapter && adapter.Refs == 1);
    CHECK(bytes == 32 && cached && address && physical);
    CHECK(!*address && !physical->QuadPart);
    ++sharedCalls;
}

/* Record 0119, easy-names amendment: the lower free and timer the easy names reach. */
static PVOID easyFreed, easyTimer;
static UINT easyFreeBytes = 99, easyFreeFlags = 99, easyMilliseconds;

static VOID WK6_API lowerFree(PVOID address, UINT bytes, UINT flags)
{
    easyFreed = address;
    easyFreeBytes = bytes;
    easyFreeFlags = flags;
}

static unsigned easySingleArms;
static BOOLEAN legacyLower;

static VOID WK6_API lowerSetPeriodicTimer(PVOID timer, UINT milliseconds)
{
    easyTimer = timer;
    easyMilliseconds = milliseconds;
}

static VOID WK6_API lowerSetTimer(PVOID timer, UINT milliseconds)
{
    easyTimer = timer;
    easyMilliseconds = milliseconds;
    ++easySingleArms;
}

/* Record 0119, section 4.3: WKNDIS.SYS's alignment pair beneath route A. */
PVOID WK6_API Wk6RouteGetRoutineAddress(PUNICODE_STRING);
static ULONG WK6_API lowerSharedAlignment(void) { return 128; }
static ULONG WK6_API lowerDmaAlignment(PVOID handle) { (void)handle; return 4; }

static VOID WK6_API lowerAllocateSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(lock->SpinLock == 99);
    lock->SpinLock = 0;
}

static VOID WK6_API lowerAcquireSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(!lock->SpinLock && irql == PASSIVE_LEVEL);
    lock->OldIrql = irql;
    irql = DISPATCH_LEVEL;
    lock->SpinLock = 1;
}

static VOID WK6_API lowerReleaseSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(lock->SpinLock == 1 && irql == DISPATCH_LEVEL);
    lock->SpinLock = 0;
    irql = lock->OldIrql;
}

static VOID WK6_API lowerDprAcquireSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(!lock->SpinLock && irql == DISPATCH_LEVEL);
    lock->SpinLock = 2;
    lock->OldIrql = DISPATCH_LEVEL;
}

static VOID WK6_API lowerDprReleaseSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(lock->SpinLock == 2 && irql == DISPATCH_LEVEL);
    lock->SpinLock = 0;
}

static VOID WK6_API lowerFreeSpinLock(WKN_SPIN_LOCK *lock)
{
    CHECK(!lock->SpinLock && irql == PASSIVE_LEVEL);
    lock->SpinLock = 99;
}

static char legacyBlock[32];
static WKN_NDIS_TIMER legacyTimer;
static WKN_MINIPORT_TIMER legacyMiniportTimer;
static WK6_TIMER_FUNCTION legacyCallback;
static PVOID legacyContext;
static BOOLEAN legacyArmed;
static unsigned legacyMiniportInits;

static WKN_STATUS WK6_API lowerAllocateMemory(PVOID *address, UINT bytes, UINT flags,
    PHYSICAL_ADDRESS highest)
{
    CHECK(bytes == sizeof(legacyBlock) && highest.QuadPart == 0x1234567887654321LL);
    *address = flags ? NULL : legacyBlock;
    return flags ? WKN6_STATUS_FAILURE : WKN6_STATUS_SUCCESS;
}

static VOID WK6_API lowerCancelTimer(WKN_NDIS_TIMER *timer, PBOOLEAN cancelled)
{
    CHECK(timer == &legacyTimer);
    *cancelled = legacyArmed;
    legacyArmed = FALSE;
}

static BOOLEAN WK6_API lowerEqualString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{
    CHECK(a->Length == sizeof(WCHAR) && b->Length == sizeof(WCHAR));
    CHECK(a->Buffer[0] == 'a' && b->Buffer[0] == 'A');
    return insensitive;
}

static VOID WK6_API lowerInitAnsi(PANSI_STRING dest, PCSZ src)
{
    dest->Buffer = (char *)src;
    dest->Length = src ? (USHORT)strlen(src) : 0;
    dest->MaximumLength = src ? dest->Length + 1 : 0;
}

static VOID WK6_API lowerInitUnicode(PUNICODE_STRING dest, PCWSTR src)
{
    CHECK(src && src[0] == 'a' && src[1] == 0);
    dest->Buffer = (PWSTR)src;
    dest->Length = sizeof(WCHAR);
    dest->MaximumLength = 2 * sizeof(WCHAR);
}

static VOID WK6_API legacyTimerFunction(PVOID first, PVOID context, PVOID third, PVOID fourth)
{
    CHECK(!first && context == legacyBlock && !third && !fourth);
}

static VOID WK6_API lowerInitTimer(WKN_NDIS_TIMER *timer, WK6_TIMER_FUNCTION callback, PVOID context)
{
    CHECK(timer == &legacyTimer);
    legacyCallback = callback;
    legacyContext = context;
}

static VOID WK6_API lowerInitMiniportTimer(PVOID timer, PVOID adapter, PVOID callback, PVOID context)
{
    CHECK(timer == &legacyMiniportTimer && callback == &legacyTimer && context == legacyBlock);
    legacyMiniportTimer.Miniport = adapter;
    ++legacyMiniportInits;
}

static VOID WK6_API lowerSetMiniportTimer(WKN_MINIPORT_TIMER *timer, UINT delay)
{
    CHECK(timer == &legacyMiniportTimer && timer->Miniport == legacyBlock);
    easyMilliseconds = delay;
}

static PVOID lowerLookup(const char *name)
{
    if (!strcmp(name, "NdisFreeMemory")) return (PVOID)lowerFree;
    if (!strcmp(name, "NdisSetTimer")) return (PVOID)lowerSetTimer;
    if (!legacyLower && !strcmp(name, "NdisSetPeriodicTimer")) return (PVOID)lowerSetPeriodicTimer;
    if (!strcmp(name, "NdisGetSharedDataAlignment")) return (PVOID)lowerSharedAlignment;
    if (!strcmp(name, "NdisMGetDmaAlignment")) return (PVOID)lowerDmaAlignment;
    if (!strcmp(name, "NdisAcquireSpinLock")) return (PVOID)lowerAcquireSpinLock;
    if (!strcmp(name, "NdisAllocateSpinLock")) return (PVOID)lowerAllocateSpinLock;
    if (!strcmp(name, "NdisDprAcquireSpinLock")) return (PVOID)lowerDprAcquireSpinLock;
    if (!strcmp(name, "NdisDprReleaseSpinLock")) return (PVOID)lowerDprReleaseSpinLock;
    if (!strcmp(name, "NdisFreeSpinLock")) return (PVOID)lowerFreeSpinLock;
    if (!strcmp(name, "NdisReleaseSpinLock")) return (PVOID)lowerReleaseSpinLock;
    if (!strcmp(name, "NdisReadConfiguration")) return (PVOID)lowerRead;
    if (!strcmp(name, "NdisOpenConfigurationKeyByName")) return (PVOID)lowerOpenChild;
    if (!strcmp(name, "NdisOpenConfigurationKeyByIndex")) return (PVOID)lowerOpenIndex;
    /* The test only compares addresses for these two names. */
    if (!strcmp(name, "NdisGetRoutineAddress") || !strcmp(name, "NdisGetSystemUpTime"))
        return (PVOID)lowerSleep;
    if (!strcmp(name, "NdisMAllocateSharedMemory")) return (PVOID)lowerShared;
    if (!strcmp(name, "NdisMRemoveMiniport")) return (PVOID)lowerRemove;
    if (!strcmp(name, "NdisWriteErrorLogEntry")) return (PVOID)lowerLog;
    if (!strcmp(name, "NdisMSleep")) return (PVOID)lowerSleep;
    if (!strcmp(name, "NdisAllocateMemory")) return (PVOID)lowerAllocateMemory;
    if (!strcmp(name, "NdisCancelTimer")) return (PVOID)lowerCancelTimer;
    if (!strcmp(name, "NdisEqualString")) return (PVOID)lowerEqualString;
    if (!strcmp(name, "NdisInitAnsiString")) return (PVOID)lowerInitAnsi;
    if (!strcmp(name, "NdisInitUnicodeString")) return (PVOID)lowerInitUnicode;
    if (!strcmp(name, "NdisInitializeTimer")) return (PVOID)lowerInitTimer;
    if (!strcmp(name, "NdisMInitializeTimer")) return (PVOID)lowerInitMiniportTimer;
    if (!strcmp(name, "NdisMSetTimer")) return (PVOID)lowerSetMiniportTimer;
    /* Lookup only, as with NdisGetSystemUpTime above. */
    if (!strcmp(name, "NdisIMCopySendCompletePerPacketInfo")) return (PVOID)lowerSleep;
    return NULL;
}

/* Measured imports in record 0085, sections 2 and 3.8. The required
 * restart completion is additional to the 47 new measured names. */
static const char *const newNames[] = {
    "NdisAdvanceNetBufferDataStart",
    "NdisAllocateIoWorkItem",
    "NdisAllocateMdl",
    "NdisAllocateMemoryWithTagPriority",
    "NdisAllocateNetBuffer",
    "NdisAllocateNetBufferAndNetBufferList",
    "NdisAllocateNetBufferList",
    "NdisAllocateNetBufferListPool",
    "NdisAllocateNetBufferPool",
    "NdisAllocateTimerObject",
    "NdisCancelTimerObject",
    "NdisConvertNdisStatusToNtStatus",
    "NdisConvertNtStatusToNdisStatus",
    "NdisCopyFromNetBufferToNetBuffer",
    "NdisDeregisterDeviceEx",
    "NdisFreeIoWorkItem",
    "NdisFreeMdl",
    "NdisFreeNetBuffer",
    "NdisFreeNetBufferList",
    "NdisFreeNetBufferListPool",
    "NdisFreeNetBufferPool",
    "NdisFreeTimerObject",
    "NdisGetDataBuffer",
    "NdisGetDeviceReservedExtension",
    "NdisGetSystemUpTimeEx",
    "NdisAcquireRWLockRead",
    "NdisAcquireRWLockWrite",
    "NdisAllocateRWLock",
    "NdisFreeRWLock",
    "NdisGetProcessorInformationEx",
    "NdisMQueueDpcEx",
    "NdisMAllocateSharedMemoryAsyncEx",    /* record 0149 */
    "NdisMRegisterInterruptEx",
    "NdisMRegisterScatterGatherDma",
    "NdisReleaseRWLock",
    "NdisMAllocateNetBufferSGList",
    "NdisMAllocatePort",
    "NdisMDeregisterInterruptEx",
    "NdisMDeregisterMiniportDriver",
    "NdisMDeregisterScatterGatherDma",
    "NdisMFreeNetBufferSGList",
    "NdisMFreePort",
    "NdisMGetBusData",
    "NdisMIdleNotificationComplete",
    "NdisMIdleNotificationCompleteEx",
    "NdisMIdleNotificationConfirm",
    "NdisMIndicateReceiveNetBufferLists",
    "NdisMIndicateStatusEx",
    "NdisMNetPnPEvent",
    "NdisMOidRequestComplete",
    "NdisMPauseComplete",
    "NdisMRegisterMiniportDriver",
    "NdisMResetMiniport",
    "NdisMRestartComplete",
    "NdisMSendNetBufferListsComplete",
    "NdisMSetBusData",
    "NdisMSetMiniportAttributes",
    "NdisMSynchronizeWithInterruptEx",
    "NdisOpenConfigurationEx",
    "NdisQueueIoWorkItem",
    "NdisRegisterDeviceEx",
    "NdisRetreatNetBufferDataStart",
    "NdisSetOptionalHandlers",
    "NdisSetTimerObject",
};
static const char *const commonNames[] = {
    "NdisAcquireReadWriteLock",
    "NdisAllocateMemoryWithTag",
    "NdisCloseConfiguration",
    "NdisCloseFile",
    "NdisFreeMemory",
    "NdisGetRoutineAddress",
    "NdisGetSharedDataAlignment",
    "NdisGetVersion",
    "NdisInitializeEvent",
    "NdisInitializeReadWriteLock",
    "NdisInitializeString",
    "NdisMAllocateSharedMemory",
    "NdisMAllocateSharedMemoryAsync",      /* record 0149 */
    "NdisMCancelTimer",
    "NdisMFreeSharedMemory",
    "NdisMGetDeviceProperty",
    "NdisMGetDmaAlignment",
    "NdisMInitializeTimer",
    "NdisMQueryAdapterInstanceName",
    "NdisMRemoveMiniport",
    "NdisMResetComplete",
    "NdisMSetPeriodicTimer",
    "NdisMSleep",
    "NdisMUnmapIoSpace",
    "NdisMDeregisterIoPortRange",
    "NdisMMapIoSpace",
    "NdisMRegisterIoPortRange",
    "NdisMapFile",
    "NdisOpenConfigurationKeyByIndex",
    "NdisOpenConfigurationKeyByName",
    "NdisOpenFile",
    "NdisReadConfiguration",
    "NdisReadNetworkAddress",
    "NdisReleaseReadWriteLock",
    "NdisResetEvent",
    "NdisSetEvent",
    "NdisSetTimer",
    "NdisSystemProcessorCount",
    "NdisUnmapFile",
    "NdisWaitEvent",
    "NdisWriteConfiguration",
    "NdisWriteErrorLogEntry",
};

/* Record 0119, easy-names amendment: the miniport-callable names added for v1.3. */
static const char *const easyNames[] = {
    "NdisActiveGroupCount",
    "NdisMaxGroupCount",
    "NdisGroupMaxProcessorCount",
    "NdisGroupActiveProcessorCount",
    "NdisGroupActiveProcessorMask",
    "NdisSystemActiveProcessorCount",
    "NdisCurrentGroupAndProcessor",
    "NdisCurrentProcessorIndex",
    "NdisProcessorNumberToIndex",
    "NdisProcessorIndexToNumber",
    "NdisGetProcessorInformation",
    "NdisGetRssProcessorInformation",
    "NdisGetHypervisorInfo",
    "NdisFreeMemoryWithTag",
    "NdisFreeMemoryWithTagPriority",
    "NdisSetPeriodicTimer",
    "NdisSetCoalescableTimerObject",
    "NdisGetPoolFromNetBufferList",
    "NdisGetPoolFromNetBuffer",
    "NdisGetNetBufferListProtocolId",
    "NdisQueryNetBufferPhysicalCount",
    "NdisAdjustNetBufferCurrentMdl",
    "NdisAdvanceNetBufferListDataStart",
    "NdisRetreatNetBufferListDataStart",
};

/* Record 0119, spin-lock and CPU-usage amendment */
static const char *const spinCpuNames[] = {
    "NdisAcquireSpinLock",
    "NdisAllocateSpinLock",
    "NdisDprAcquireSpinLock",
    "NdisDprReleaseSpinLock",
    "NdisFreeSpinLock",
    "NdisReleaseSpinLock",
    "NdisGetCurrentProcessorCpuUsage",
};

static const char *const coverageNames[] = {
    "NdisAllocateMemory", "NdisCancelTimer", "NdisEqualString", "NdisInitAnsiString",
    "NdisInitUnicodeString", "NdisInitializeTimer", "NdisMSetTimer"
};
static const unsigned coverageStackBytes[] = {20, 8, 12, 8, 8, 12, 8};

static const char *const listHelperNames[] = {
    "NdisAllocateNetBufferListContext",
    "NdisFreeNetBufferListContext",
    "NdisAllocateNetBufferMdlAndData",
    "NdisCopySendNetBufferListInfo",
    "NdisCopyReceiveNetBufferListInfo",
    "NdisAllocateCloneOidRequest",
    "NdisFreeCloneOidRequest",
    "NdisAllocateGenericObject",
    "NdisFreeGenericObject",
    "NdisGetPacketFromNetBufferList",
};
static const unsigned listHelperStackBytes[] = {16, 8, 4, 8, 8, 16, 8, 12, 4, 8};

static const struct {
    const char *Name;
    unsigned StackBytes;
} derivedNames[] = {
    { "NdisAllocateCloneNetBufferList", 16 },
    { "NdisFreeCloneNetBufferList", 8 },
    { "NdisAllocateFragmentNetBufferList", 32 },
    { "NdisFreeFragmentNetBufferList", 12 },
    { "NdisAllocateReassembledNetBufferList", 24 },
    { "NdisFreeReassembledNetBufferList", 12 },
    { "NdisBuildScatterGatherList", 8 },
    { "NdisFreeScatterGatherList", 12 },
    { "NdisMConfigMSIXTableEntry", 8 },
};

static int nameIndex(const char *const *names, unsigned count, const char *name)
{
    unsigned i;
    for (i = 0; i < count; ++i) if (!strcmp(names[i], name)) return (int)i;
    return -1;
}

static PVOID imageLookup(const char *name);

static const char *const lockDpcNames[] = {
    "NdisDprAcquireReadWriteLock", "NdisDprReleaseReadWriteLock", "NdisMQueueDpc",
    "NdisMRequestDpc", "NdisMDirectOidRequestComplete"
};
static const unsigned lockDpcStackBytes[] = {12, 8, 16, 8, 12};

static void checkManifest(void)
{
    FILE *file = fopen("ndis/wkndis6.def", "r");
    unsigned char seenNew[COUNT(newNames)] = {0}, seenCommon[COUNT(commonNames)] = {0};
    unsigned char seenEasy[COUNT(easyNames)] = {0};
    unsigned char seenCoverage[COUNT(coverageNames)] = {0};
    unsigned char seenListHelper[COUNT(listHelperNames)] = {0};
    unsigned char seenLockDpc[COUNT(lockDpcNames)] = {0};
    unsigned i, privateCount = 0, libraryCount = 0;
    unsigned char seenLibrary[COUNT(libraryNames)] = {0};
    unsigned char seenDerived[COUNT(derivedNames)] = {0};
    /* Record 0119, processor-counts amendment */
    unsigned countsSeen = 0;
    unsigned char seenSpinCpu[COUNT(spinCpuNames)] = {0};
    char line[128], name[96], decorated[99];
    CHECK(file != NULL);
    CHECK(COUNT(newNames) == 64 && COUNT(commonNames) == 42 && COUNT(easyNames) == 24);
    while (fgets(line, sizeof(line), file)) {
        int j;
        if (line[0] != ' ' || sscanf(line, " %95[^=@ \t\r\n]", name) != 1) continue;
        for (i = 0; i < COUNT(derivedNames); ++i) {
            if (!strcmp(name, derivedNames[i].Name)) {
                unsigned bytes;
                const char *decoration = strchr(line, '@');
                CHECK(!seenDerived[i]++ && decoration && sscanf(decoration, "@%u", &bytes) == 1 &&
                    bytes == derivedNames[i].StackBytes);
                CHECK(Wk6Lookup(name) != NULL);
                break;
            }
        }
        if (i < COUNT(derivedNames)) continue;
        j = nameIndex(newNames, COUNT(newNames), name);
        if (j >= 0) CHECK(!seenNew[j]++);
        else {
            j = nameIndex(commonNames, COUNT(commonNames), name);
            if (j >= 0) CHECK(!seenCommon[j]++);
            else if ((j = nameIndex(easyNames, COUNT(easyNames), name)) >= 0) CHECK(!seenEasy[j]++);
            else if ((j = nameIndex(coverageNames, COUNT(coverageNames), name)) >= 0) {
                const char *suffix = strchr(line, '@');
                unsigned bytes;
                CHECK(!seenCoverage[j]++ && suffix && sscanf(suffix + 1, "%u", &bytes) == 1 &&
                    bytes == coverageStackBytes[j]);
            } else if ((j = nameIndex(listHelperNames, COUNT(listHelperNames), name)) >= 0) {
                const char *suffix = strchr(line, '@');
                unsigned bytes;
                CHECK(!seenListHelper[j]++ && suffix && sscanf(suffix + 1, "%u", &bytes) == 1 &&
                    bytes == listHelperStackBytes[j]);
                CHECK(Wk6LookupForImage(imageLookup, lowerLookup, name) == Wk6Lookup(name));
            }
            else if ((j = nameIndex(lockDpcNames, COUNT(lockDpcNames), name)) >= 0) {
                const char *suffix = strchr(line, '@');
                unsigned bytes;
                CHECK(!seenLockDpc[j]++ && suffix && sscanf(suffix + 1, "%u", &bytes) == 1 &&
                    bytes == lockDpcStackBytes[j]);
                CHECK(Wk6LookupForImage(imageLookup, lowerLookup, name) == Wk6Lookup(name));
            } else if ((j = nameIndex(spinCpuNames, COUNT(spinCpuNames), name)) >= 0) {
                CHECK(!seenSpinCpu[j]++);
                snprintf(decorated, sizeof(decorated), "%s@4", spinCpuNames[j]);
                CHECK(strstr(line, decorated));
            } else if (!strcmp(name, "NdisGetCurrentProcessorCounts")) {
                CHECK(!countsSeen++ && strstr(line, "NdisGetCurrentProcessorCounts@12"));
            } else {
                for (i = 0; i < COUNT(libraryNames); ++i)
                    if ((libraryNames[i].Routes & COV_LOCAL) && !strcmp(name, libraryNames[i].Name))
                        break;
                if (i != COUNT(libraryNames)) {
                    CHECK(!seenLibrary[i]++ && Wk6Lookup(name));
                    ++libraryCount;
                    continue;
                }
                CHECK(!strcmp(name, "DllInitialize") || !strcmp(name, "Wk6BindRoute") ||
                    !strcmp(name, "Wk6BindLowerNames") || !strcmp(name, "Wk6Lookup") ||
                    !strcmp(name, "Wk6HostedEntryResult") ||
                    !strcmp(name, "WkNdisSetBootLevels"));
                ++privateCount;
                continue;
            }
        }
        CHECK(Wk6Lookup(name) != NULL);
    }
    CHECK(!ferror(file) && !fclose(file));
    CHECK(privateCount == 6 && libraryCount == 10);
    CHECK(countsSeen == 1);
    for (i = 0; i < COUNT(seenSpinCpu); ++i) CHECK(seenSpinCpu[i] == 1);
    for (i = 0; i < COUNT(seenNew); ++i) CHECK(seenNew[i] == 1);
    for (i = 0; i < COUNT(seenCommon); ++i) CHECK(seenCommon[i] == 1);
    for (i = 0; i < COUNT(seenEasy); ++i) CHECK(seenEasy[i] == 1);
    for (i = 0; i < COUNT(seenCoverage); ++i) CHECK(seenCoverage[i] == 1);
    for (i = 0; i < COUNT(seenListHelper); ++i) CHECK(seenListHelper[i] == 1);
    for (i = 0; i < COUNT(seenLockDpc); ++i) CHECK(seenLockDpc[i] == 1);
    for (i = 0; i < COUNT(seenDerived); ++i) CHECK(seenDerived[i] == 1);
    CHECK(!Wk6Lookup(NULL) && !Wk6Lookup("ndisGetVersion") && !Wk6Lookup("NdisGetVersionEx"));
}

static PVOID imageLookup(const char *name) { return Wk6Lookup(name); }

static void checkLookup(void)
{
    unsigned char image[80] = {0};
    /* First thunk by ordinal. The signature is in the next named thunk. */
    image[7] = 0x80;
    image[8] = 28;
    strcpy((char *)image + 30, "NdisMRegisterMiniportDriver");
    CHECK(Wk6ImportsRegistration(image, sizeof(image), 4));
    CHECK(!Wk6ImportsRegistration(image, 56, 4));
    CHECK(!Wk6ImportsRegistration(image, sizeof(image), sizeof(image) - 2));
    image[30] = 'n';
    CHECK(!Wk6ImportsRegistration(image, sizeof(image), 4));
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisMSleep") == Wk6Lookup("NdisMSleep"));
    CHECK(Wk6LookupForImage(NULL, lowerLookup, "NdisMSleep") == (PVOID)lowerSleep);
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisGetSystemUpTime") == (PVOID)lowerSleep);
    /* Record 0119, section 4.3: the layer's own lookup, never the lower one. */
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisGetRoutineAddress") ==
        (PVOID)Wk6RouteGetRoutineAddress);
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisIMCopySendCompletePerPacketInfo") ==
        (PVOID)lowerSleep);
    CHECK(Wk6LookupForImage(NULL, lowerLookup, "NdisGetRoutineAddress") == (PVOID)lowerSleep);
    CHECK(!Wk6LookupForImage(NULL, lowerLookup, "NdisMRegisterMiniportDriver"));
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisMIdleNotificationCompleteEx") ==
        (PVOID)NdisMIdleNotificationCompleteEx);
    CHECK(Wk6LookupForImage(imageLookup, lowerLookup, "NdisMResetMiniport") ==
        (PVOID)NdisMResetMiniport);
}

static void checkDispatch(void)
{
    const WK6_BENEATH lower = { .CloseConfiguration = lowerClose, .ResetComplete = lowerReset };
    READ_CONF readConfig = (READ_CONF)Wk6Lookup("NdisReadConfiguration");
    CLOSE_CONF closeConfig = (CLOSE_CONF)Wk6Lookup("NdisCloseConfiguration");
    REMOVE remove = (REMOVE)Wk6Lookup("NdisMRemoveMiniport");
    ERROR_LOG logError = (ERROR_LOG)Wk6Lookup("NdisWriteErrorLogEntry");
    WK6_CONFIGURATION *held;
    PVOID config, child, parameter = &adapter;
    typedef VOID (WK6_API *OPEN_CHILD)(WKN_STATUS *, PVOID, PUNICODE_STRING, PVOID *);
    typedef VOID (WK6_API *ALLOC_SHARED)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
    OPEN_CHILD openChild = (OPEN_CHILD)Wk6Lookup("NdisOpenConfigurationKeyByName");
    typedef VOID (WK6_API *OPEN_INDEX)(WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *);
    OPEN_INDEX openIndex = (OPEN_INDEX)Wk6LookupForImage(imageLookup, lowerLookup,
        "NdisOpenConfigurationKeyByIndex");
    typedef VOID (WK6_API *IDLE_COMPLETE_EX)(PVOID, WKN6_STATUS);
    IDLE_COMPLETE_EX idleCompleteEx = (IDLE_COMPLETE_EX)Wk6Lookup("NdisMIdleNotificationCompleteEx");
    ALLOC_SHARED allocShared = (ALLOC_SHARED)Wk6Lookup("NdisMAllocateSharedMemory");
    PHYSICAL_ADDRESS physical;
    UNICODE_STRING childName = {0};
    WKN_STATUS status;
    CHECK(!Wk6BindLowerNames(NULL) && Wk6BindLowerNames(lowerLookup));
    CHECK(Wk6BindLowerNames(lowerLookup) && !Wk6BindLowerNames(NULL));
    ((SLEEP)Wk6Lookup("NdisMSleep"))(7);
    CHECK(forwarded == 1);
    {
        /* Record 0119, section 4.3: WKNDIS.SYS's shared-data answer; the DMA
         * alignment of the adapter beneath, 1 for a handle that is no adapter;
         * the routine lookup over the layer's own names only. */
        typedef ULONG (WK6_API *SHARED)(void);
        typedef ULONG (WK6_API *DMA)(PVOID);
        typedef PVOID (WK6_API *ROUTINE)(PUNICODE_STRING);
        ROUTINE routine = (ROUTINE)Wk6Lookup("NdisGetRoutineAddress");
        UNICODE_STRING routineName;
        WCHAR wide[40];
#define ROUTINE_NAME(text) do { unsigned n_; for (n_ = 0; (text)[n_]; ++n_) wide[n_] = (WCHAR)(text)[n_]; \
            routineName.Buffer = wide; routineName.Length = routineName.MaximumLength = (USHORT)(n_ * 2); } while (0)
        CHECK(((SHARED)Wk6Lookup("NdisGetSharedDataAlignment"))() == 128);
        CHECK(((DMA)Wk6Lookup("NdisMGetDmaAlignment"))(NULL) == 1);
        CHECK(((DMA)Wk6Lookup("NdisMGetDmaAlignment"))(&routineName) == 1);
        CHECK(routine == (ROUTINE)Wk6RouteGetRoutineAddress);
        ROUTINE_NAME("NdisGetDataBuffer");
        CHECK(routine(&routineName) == Wk6Lookup("NdisGetDataBuffer") && routine(&routineName));
        ROUTINE_NAME("NdisMGetDmaAlignment");
        CHECK(routine(&routineName) == Wk6Lookup("NdisMGetDmaAlignment"));
        ROUTINE_NAME("NdisGetSystemUpTime");    /* a lower name */
        CHECK(!routine(&routineName));
        routineName.Buffer = NULL;
        CHECK(!routine(&routineName) && !routine(NULL));
#undef ROUTINE_NAME
    }
    CHECK(Wk6BindNbl(&ops));
    CHECK(!Wk6AdoptConfiguration(&lower, &lowerConfig, &config));
    CHECK(((WK6_CONFIGURATION *)config)->Signature == WK6_CONFIGURATION_SIGNATURE);
    readConfig(&status, &parameter, &lowerConfig, NULL, 5);
    CHECK(status == WKN6_STATUS_FAILURE && parameter == &adapter);   /* untouched on failure, as Windows */
    readConfig(&status, &parameter, config, NULL, 5);
    CHECK(status == WKN6_STATUS_SUCCESS && parameter == &lowerConfig);
    ((WK6_CONFIGURATION *)config)->Signature = WK6_DRIVER_SIGNATURE;
    readConfig(&status, &parameter, config, NULL, 5);
    CHECK(status == WKN6_STATUS_FAILURE && parameter == &lowerConfig);
    ((WK6_CONFIGURATION *)config)->Signature = WK6_CONFIGURATION_SIGNATURE;
    held = Wk6ReferenceConfiguration(config);
    CHECK(held && held->References == 2);
    closeConfig(config);
    CHECK(!closed && !Wk6ReferenceConfiguration(config));
    Wk6ReleaseConfiguration(held);
    CHECK(closed == 1);

    CHECK(!Wk6AdoptConfiguration(&lower, &lowerConfig, &config));
    failAllocation = 1;
    openChild(&status, config, &childName, &parameter);
    failAllocation = 0;
    CHECK(status == WKN6_STATUS_RESOURCES && !parameter && closed == 2);
    closeConfig(config);
    CHECK(closed == 3);

    CHECK(openIndex && openIndex != lowerOpenIndex);
    CHECK(!Wk6AdoptConfiguration(&lower, &lowerConfig, &config));
    child = &adapter;
    openIndex(&status, &lowerConfig, 2, &childName, &child);
    CHECK(status == WKN6_STATUS_FAILURE && !child && !childName.Buffer);
    openIndex(&status, config, 2, &childName, &child);
    CHECK(status == WKN6_STATUS_SUCCESS && child != &lowerConfig && childName.Buffer[0] == 'A');
    readConfig(&status, &parameter, child, NULL, 5);
    CHECK(status == WKN6_STATUS_SUCCESS && parameter == &lowerConfig);
    closeConfig(child);
    CHECK(closed == 4);
    openIndex(&status, config, 3, &childName, &child);
    CHECK(status == WKN6_STATUS_FAILURE && !child && !childName.Buffer);
    failAllocation = 1;
    openIndex(&status, config, 2, &childName, &child);
    failAllocation = 0;
    CHECK(status == WKN6_STATUS_RESOURCES && !child && !childName.Buffer && closed == 5);
    closeConfig(config);
    CHECK(closed == 6);

    driver.Beneath = &lower;
    adapter.Driver = &driver;
    adapter.Lower = &lowerAdapter;
    adapters = &adapter;
    adapter.Signature = WK6_DRIVER_SIGNATURE;
    CHECK(remove(&adapter) == WKN6_STATUS_NOT_SUPPORTED && !removed);
    adapter.Signature = WK6_ADAPTER_SIGNATURE;
    CHECK(remove(config) == WKN6_STATUS_NOT_SUPPORTED && !removed);
    CHECK(remove(&lowerAdapter) == WKN6_STATUS_NOT_SUPPORTED && !removed);
    CHECK(remove(&adapter) == WKN6_STATUS_SUCCESS && removed == 1 && !adapter.Refs);
    parameter = &adapter;
    allocShared(&adapter, 32, TRUE, &parameter, NULL);
    CHECK(!parameter && !sharedCalls && !adapter.Refs);
    physical.QuadPart = 99;
    allocShared(&adapter, 32, TRUE, NULL, &physical);
    CHECK(!physical.QuadPart && !sharedCalls && !adapter.Refs);
    allocShared(&adapter, 32, TRUE, &parameter, &physical);
    CHECK(sharedCalls == 1 && !adapter.Refs);
    logError(&lowerAdapter, 3, 2, (ULONG)9, (ULONG)17);
    CHECK(!logged);
    logError(&adapter, 3, 2, (ULONG)9, (ULONG)17);
    CHECK(logged == 1 && !adapter.Refs);
    adapter.State.State = WKN6_RUNNING;
    CHECK(idleCompleteEx == NdisMIdleNotificationCompleteEx);
    idleCompleteEx(&adapter, WKN6_STATUS_SUCCESS);
    idleCompleteEx(&adapter, WKN6_STATUS_FAILURE);
    idleCompleteEx(&lowerAdapter, WKN6_STATUS_SUCCESS);
    CHECK(adapter.State.State == WKN6_RUNNING && !adapter.Refs && !resetDone);
    CHECK(WkN6ResetBegin(&adapter.State) == WKN6_STATUS_SUCCESS);
    NdisMResetComplete(&lowerAdapter, WKN6_STATUS_SUCCESS, TRUE);
    CHECK(!resetDone);
    NdisMResetComplete(&adapter, WKN6_STATUS_SUCCESS, TRUE);
    NdisMResetComplete(&adapter, WKN6_STATUS_SUCCESS, TRUE);
    CHECK(resetDone == 1 && !adapter.Refs);
    adapters = NULL;
}

static void checkCoverageNames(void)
{
    typedef WKN_STATUS (WK6_API *ALLOCATE)(PVOID *, UINT, UINT, PHYSICAL_ADDRESS);
    typedef VOID (WK6_API *CANCEL)(WKN_NDIS_TIMER *, PBOOLEAN);
    typedef BOOLEAN (WK6_API *EQUAL)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN);
    typedef VOID (WK6_API *INIT_ANSI)(PANSI_STRING, PCSZ);
    typedef VOID (WK6_API *INIT_UNICODE)(PUNICODE_STRING, PCWSTR);
    typedef VOID (WK6_API *INIT_TIMER)(WKN_NDIS_TIMER *, WK6_TIMER_FUNCTION, PVOID);
    typedef VOID (WK6_API *INIT_MINIPORT_TIMER)(PVOID, PVOID, PVOID, PVOID);
    typedef VOID (WK6_API *SET_MINIPORT_TIMER)(WKN_MINIPORT_TIMER *, UINT);
    ALLOCATE allocate = (ALLOCATE)Wk6Lookup("NdisAllocateMemory");
    CANCEL cancel = (CANCEL)Wk6Lookup("NdisCancelTimer");
    EQUAL equal = (EQUAL)Wk6Lookup("NdisEqualString");
    INIT_ANSI initAnsi = (INIT_ANSI)Wk6Lookup("NdisInitAnsiString");
    INIT_UNICODE initUnicode = (INIT_UNICODE)Wk6Lookup("NdisInitUnicodeString");
    INIT_TIMER initTimer = (INIT_TIMER)Wk6Lookup("NdisInitializeTimer");
    INIT_MINIPORT_TIMER initMiniport = (INIT_MINIPORT_TIMER)Wk6Lookup("NdisMInitializeTimer");
    SET_MINIPORT_TIMER setMiniport = (SET_MINIPORT_TIMER)Wk6Lookup("NdisMSetTimer");
    WK6_ADAPTER adapter = {0};
    PHYSICAL_ADDRESS highest;
    PVOID address;
    BOOLEAN cancelled;
    ANSI_STRING ansi;
    WCHAR lowerText[] = {'a', 0}, upperText[] = {'A', 0};
    UNICODE_STRING wide, upper = {sizeof(WCHAR), sizeof(upperText), upperText};
    const char *text = "Ab";
    unsigned i;

    for (i = 0; i < COUNT(coverageNames); ++i) {
        const char *name = coverageNames[i];
        PVOID entry = Wk6Lookup(name);
        CHECK(entry && Wk6LookupForImage(imageLookup, lowerLookup, name) == entry);
        CHECK(lowerLookup(name) && lowerLookup(name) != entry);
    }
    highest.QuadPart = 0x1234567887654321LL;
    CHECK(allocate(&address, sizeof(legacyBlock), 0, highest) == WKN6_STATUS_SUCCESS &&
        address == legacyBlock);
    CHECK(allocate(&address, sizeof(legacyBlock), 1, highest) == WKN6_STATUS_FAILURE && !address);

    initAnsi(&ansi, text);
    CHECK(ansi.Buffer == text && ansi.Length == 2 && ansi.MaximumLength == 3);
    initAnsi(&ansi, NULL);
    CHECK(!ansi.Buffer && !ansi.Length && !ansi.MaximumLength);
    initUnicode(&wide, lowerText);
    CHECK(wide.Buffer == lowerText && wide.Length == sizeof(WCHAR) &&
        wide.MaximumLength == sizeof(lowerText));
    CHECK(!equal(&wide, &upper, FALSE) && equal(&wide, &upper, TRUE));

    initTimer(&legacyTimer, legacyTimerFunction, legacyBlock);
    CHECK(legacyCallback == legacyTimerFunction && legacyContext == legacyBlock);
    legacyCallback(NULL, legacyContext, NULL, NULL);
    legacyArmed = TRUE;
    cancel(&legacyTimer, &cancelled);
    CHECK(cancelled);
    cancel(&legacyTimer, &cancelled);
    CHECK(!cancelled);

    adapter.Signature = WK6_ADAPTER_SIGNATURE;
    adapter.Lower = legacyBlock;
    adapters = &adapter;
    CHECK(initMiniport && initMiniport != lowerInitMiniportTimer);
    initMiniport(&legacyMiniportTimer, legacyBlock, &legacyTimer, legacyBlock);
    CHECK(!legacyMiniportInits);
    initMiniport(&legacyMiniportTimer, &adapter, &legacyTimer, legacyBlock);
    CHECK(legacyMiniportInits == 1 && !adapter.Refs);
    setMiniport(&legacyMiniportTimer, 125);
    CHECK(easyMilliseconds == 125 && !adapter.Refs);
    adapters = NULL;
}

static void checkImage(void)
{
    unsigned long level;
    unsigned notes;
    DRIVER_OBJECT object = {0};
    CHECK(DriverEntry(&object, NULL) == STATUS_SUCCESS && object.DriverUnload);
    object.DriverUnload(&object);
    CHECK(NdisGetVersion() == 0x00060014);
    CHECK(WkVerCapParseText(WKVC_NDIS, " 6.20 ", &level) && level == 0x614);
    CHECK(!WkVerCapParseText(WKVC_NDIS, "6.2", &level));
    CHECK(WkVerCapApply(WKVC_NDIS, 0x501, 1, level, &notes) == 0x501 && notes == WKVC_NOTE_ABOVE);
    WkNdisSetBootLevels(0x600, 0);
    CHECK(NdisGetVersion() == 0x00060000);
    WkNdisSetBootLevels(0x601, 0);
    CHECK(NdisGetVersion() == 0x00060001);
    WkNdisSetBootLevels(0x61e, 0);
    CHECK(NdisGetVersion() == 0x00060014);
    WkNdisSetBootLevels(0x601, 2);
    CHECK(NdisGetVersion() == 0x00060001);
    WkNdisSetBootLevels(0x600, 1);
    CHECK(NdisGetVersion() == 0x00060014);
}

/* These providers are validated by the binder. A call into them would
 * mean image setup tried to register a vendor miniport on its own. */
static VOID WK6_API stubWrapper(PVOID *w, PVOID a, PVOID b, PVOID c)
{ (void)w; (void)a; (void)b; (void)c; abort(); }
static ULONG WK6_API stubRegister(PVOID w, WKN_CHARS *c, unsigned n)
{ (void)w; (void)c; (void)n; abort(); }
static WKN6_STATUS stubBind(WK6_DRIVER *d, const WK6_DRIVER_ENTRIES *e)
{ (void)d; (void)e; abort(); }
static VOID stubWithdraw(WK6_DRIVER *d) { (void)d; abort(); }
static int stubInitialize(PVOID a, PVOID c, WK6_INIT_INFO *i)
{ (void)a; (void)c; (void)i; abort(); }
static VOID WK6_API stubAttributes(PVOID a, PVOID c, unsigned t, ULONG f, int i)
{ (void)a; (void)c; (void)t; (void)f; (void)i; abort(); }
static VOID WK6_API stubRegisterShutdown(PVOID a, PVOID c, PVOID f)
{ (void)a; (void)c; (void)f; abort(); }
static VOID WK6_API stubComplete(PVOID a) { (void)a; abort(); }
static VOID WK6_API stubStatus(PVOID a, ULONG s, PVOID p, unsigned n)
{ (void)a; (void)s; (void)p; (void)n; abort(); }
static VOID WK6_API stubOidDone(PVOID a, ULONG s) { (void)a; (void)s; abort(); }

static void checkRoute(void)
{
    WK6_BENEATH lower = {
        .InitializeWrapper = stubWrapper, .RegisterMiniport = stubRegister,
        .BindDriver = stubBind, .Withdraw = stubWithdraw, .ResolveInitialize = stubInitialize,
        .SetAttributes = stubAttributes, .RegisterShutdown = stubRegisterShutdown,
        .DeregisterShutdown = stubComplete, .IndicateStatus = stubStatus,
        .StatusComplete = stubComplete, .QueryComplete = stubOidDone, .SetComplete = stubOidDone,
        .ResetComplete = lowerReset, .RxPoolPackets = 8
    };
    CHECK(!Wk6BindRoute(&lower, &ops, 0x0400) && !beneath);
    lower.TxPoolPackets = 8;
    CHECK(Wk6BindRoute(&lower, &ops, 0x0400) && spinInits == 1);
    CHECK(beneath != &lower && beneath->CopyPackets && beneath->CopySendMdls);
    CHECK(!lower.CopyPackets && !lower.CopySendMdls);
    CHECK(!Wk6BindRoute(&lower, &ops, 0) && beneath->CopyPackets);
    CHECK(Wk6Bind(beneath) && spinInits == 1); /* a rebind never initializes the lock again */
}

static WKN_CHARS registered;
static DRIVER_OBJECT rundownDriver;
static unsigned timerAllocations, timerFrees, vendorHalts, adds, removes, timerCalls;

typedef struct RUNDOWN_DEVICE {
    WK6_ADAPTER *Adapter;
    PVOID Timer;
    int Fail;
} RUNDOWN_DEVICE;

typedef struct RUNDOWN_ASYNC {
    VOID (*Run)(PVOID), (*Done)(PVOID);
    PVOID Context;
    int Armed;
} RUNDOWN_ASYNC;

static RUNDOWN_ASYNC *rundownArmed;

static PVOID rundownAllocateTimer(VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    RUNDOWN_ASYNC *timer = calloc(1, sizeof(*timer));
    CHECK(!locked && irql == PASSIVE_LEVEL && timer);
    timer->Run = run;
    timer->Done = done;
    timer->Context = context;
    ++timerAllocations;
    return timer;
}

static VOID rundownSetTimer(PVOID handle, WKN6_U32 milliseconds)
{
    RUNDOWN_ASYNC *timer = handle;
    CHECK(!locked && !timer->Armed && !milliseconds);
    timer->Armed = 1;
    CHECK(!rundownArmed);
    rundownArmed = timer;
}

static VOID rundownFireTimer(void)
{
    RUNDOWN_ASYNC *timer = rundownArmed;
    CHECK(timer && timer->Armed && !locked);
    rundownArmed = NULL;
    timer->Armed = 0;
    timer->Run(timer->Context);
    timer->Done(timer->Context);
}

static int rundownCancelTimer(PVOID handle)
{
    RUNDOWN_ASYNC *timer = handle;
    CHECK(!locked && !timer->Armed);
    return 0;
}

static VOID rundownFreeTimer(PVOID handle)
{
    RUNDOWN_ASYNC *timer = handle;
    CHECK(!locked && irql == PASSIVE_LEVEL && !timer->Armed);
    ++timerFrees;
    free(timer);
}

static unsigned driverWorkCalls, driverWorkFrees;
static RUNDOWN_ASYNC *driverWorkQueued;

static PVOID rundownAllocateWork(PDEVICE_OBJECT device)
{
    CHECK(!locked && !device);
    return calloc(1, sizeof(RUNDOWN_ASYNC));
}

static VOID rundownQueueWork(PVOID handle, VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID context)
{
    RUNDOWN_ASYNC *lower = handle;
    CHECK(!locked && irql == PASSIVE_LEVEL && !driverWorkQueued);
    lower->Run = run;
    lower->Done = done;
    lower->Context = context;
    driverWorkQueued = lower;
}

static VOID rundownRunWork(void)
{
    RUNDOWN_ASYNC *lower = driverWorkQueued;
    CHECK(lower && !locked && irql == PASSIVE_LEVEL);
    driverWorkQueued = NULL;
    lower->Run(lower->Context);
    lower->Done(lower->Context);
}

static VOID rundownFreeWork(PVOID lower)
{
    CHECK(!locked && irql == PASSIVE_LEVEL && lower != driverWorkQueued);
    ++driverWorkFrees;
    free(lower);
}

static VOID WK6_API rundownDriverWork(PVOID context, PVOID handle)
{
    CHECK(!locked && irql == PASSIVE_LEVEL && handle == context);
    ++driverWorkCalls;
}

static WKN6_U64 rundownTime(void)
{
    CHECK(!locked);
    return 10;
}

static VOID WK6_API rundownTimerCallback(PVOID a, PVOID ctx, PVOID b, PVOID c)
{
    (void)a; (void)b; (void)c;
    CHECK(!locked && ctx == &timerCalls);
    ++timerCalls;
}

static PVOID rundownTimer(PVOID owner)
{
    WK6_TIMER_CHARACTERISTICS chars = {0};
    PVOID handle;
    header(&chars.Header, 0x97, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    chars.TimerFunction = rundownTimerCallback;
    chars.FunctionContext = &timerCalls;
    CHECK(NdisAllocateTimerObject(owner, &chars, &handle) == WKN6_STATUS_SUCCESS);
    return handle;
}

static WKN6_STATUS WK6_API rundownAdd(PVOID handle, PVOID ctx)
{
    WK6_ADAPTER *a = handle;
    RUNDOWN_DEVICE *device = a->DeviceKey;
    WK6_ADD_DEVICE_ATTRIBUTES attrs = {0};
    CHECK(!ctx && !device->Adapter);
    device->Adapter = a;
    ++adds;
    header(&attrs.Header, WK6_OBJECT_ADD_DEVICE, WKN6_THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags));
    attrs.MiniportAddDeviceContext = device;
    return NdisMSetMiniportAttributes(a, &attrs.Header);
}

static VOID WK6_API rundownRemove(PVOID ctx)
{
    RUNDOWN_DEVICE *device = ctx;
    CHECK(device->Adapter && !device->Timer);
    device->Adapter = NULL;
    ++removes;
}

static WKN6_STATUS WK6_API rundownOptions(PVOID handle, PVOID ctx)
{
    WK6_PNP_OPTIONS attrs = {0};
    CHECK(!ctx);
    header(&attrs.Header, WK6_OBJECT_PNP_OPTIONS, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags));
    attrs.AddDevice = rundownAdd;
    attrs.RemoveDevice = rundownRemove;
    return NdisSetOptionalHandlers(handle, &attrs.Header);
}

static WKN6_STATUS WK6_API rundownInitialize(PVOID handle, PVOID ctx, WK6_INIT_PARAMETERS *params)
{
    RUNDOWN_DEVICE *device = params->MiniportAddDeviceContext;
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES registration = {0};
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES general = {0};
    CHECK(!locked && irql == PASSIVE_LEVEL && !ctx && device->Adapter == handle && !device->Timer);
    if (device->Fail) {
        rundownTimer(handle);
        rundownTimer(handle);
        return 0xc0000001U;
    }
    device->Timer = rundownTimer(handle);
    header(&registration.Header, WKN6_OBJECT_ADAPTER_REGISTRATION, WKN6_SIZE_REGISTRATION_1);
    registration.MiniportAdapterContext = device;
    CHECK(NdisMSetMiniportAttributes(handle, &registration.Header) == WKN6_STATUS_SUCCESS);
    header(&general.Header, WKN6_OBJECT_ADAPTER_GENERAL, WKN6_SIZE_GENERAL_1);
    general.MediaType = WKN6_MEDIUM_802_3;
    general.MtuSize = 1500;
    general.MacAddressLength = WKN6_ETHERNET_ADDRESS;
    return NdisMSetMiniportAttributes(handle, &general.Header);
}

static VOID WK6_API rundownHalt(PVOID ctx, WKN6_U32 action)
{
    RUNDOWN_DEVICE *device = ctx;
    (void)action;
    CHECK(!locked && irql == PASSIVE_LEVEL && device && device->Timer);
    NdisFreeTimerObject(device->Timer);
    device->Timer = NULL;
    ++vendorHalts;
}

static WKN6_STATUS WK6_API rundownTransition(PVOID ctx, PVOID parameters)
{
    (void)ctx; (void)parameters;
    return WKN6_STATUS_SUCCESS;
}

static VOID WK6_API rundownEvent(PVOID ctx, PVOID event)
{
    CHECK(ctx && event);
}

static WKN6_STATUS WK6_API rundownOid(PVOID ctx, WKN6_OID_REQUEST *request)
{
    CHECK(!locked && ctx && request);
    return WKN6_STATUS_NOT_SUPPORTED;
}

static VOID WK6_API rundownUnused(void) { abort(); }

static VOID WK6_API rundownWrapper(PVOID *wrapper, PVOID object, PVOID path, PVOID unused)
{
    (void)path; (void)unused;
    *wrapper = object;
}

static ULONG WK6_API rundownRegister(PVOID wrapper, WKN_CHARS *chars, unsigned size)
{
    CHECK(wrapper == &rundownDriver && size == WK6_LOWER_50_SIZE);
    registered = *chars;
    return WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS rundownBind(WK6_DRIVER *d, const WK6_DRIVER_ENTRIES *entries)
{
    CHECK(d->Object == &rundownDriver && entries);
    return WKN6_STATUS_SUCCESS;
}

static VOID rundownWithdraw(WK6_DRIVER *d)
{
    CHECK(d->Object == &rundownDriver);
}

static int rundownResolve(PVOID lower, PVOID config, WK6_INIT_INFO *info)
{
    CHECK(!locked && !config && lower);
    info->DriverObject = &rundownDriver;
    info->DeviceKey = lower;
    return 1;
}

static VOID WK6_API rundownAttributes(PVOID lower, PVOID ctx, unsigned seconds, ULONG flags, int iface)
{
    RUNDOWN_DEVICE *device = lower;
    (void)seconds; (void)flags; (void)iface;
    CHECK(!locked && device->Adapter == ctx);
}

static VOID WK6_API rundownShutdown(PVOID lower, PVOID ctx, PVOID func)
{
    CHECK(lower && ctx && func);
}

static VOID WK6_API rundownUnregisterShutdown(PVOID lower) { CHECK(lower); }

static WKN6_STATUS startDevice(RUNDOWN_DEVICE *device)
{
    ULONG error = 0;
    unsigned selected = 99, media = WKN6_MEDIUM_802_3;
    ULONG (WK6_API *start)(PULONG, unsigned *, unsigned *, unsigned, PVOID, PVOID);
    WKN6_STATUS status;
    start = registered.InitializeHandler;
    status = start(&error, &selected, &media, 1, device, NULL);
    CHECK(!error && !selected);
    return status;
}

static void failedStartChild(void)
{
    const WK6_BENEATH lower = {
        .InitializeWrapper = rundownWrapper, .RegisterMiniport = rundownRegister,
        .BindDriver = rundownBind, .Withdraw = rundownWithdraw, .ResolveInitialize = rundownResolve,
        .SetAttributes = rundownAttributes, .RegisterShutdown = rundownShutdown,
        .DeregisterShutdown = rundownUnregisterShutdown, .IndicateStatus = stubStatus,
        .StatusComplete = stubComplete, .QueryComplete = stubOidDone, .SetComplete = stubOidDone,
        .ResetComplete = lowerReset, .RxPoolPackets = 8, .TxPoolPackets = 8, .WorkWithoutDevice = 1
    };
    WK6_KERNEL timerOps = ops;
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = {0};
    RUNDOWN_DEVICE first = {0}, second = {0};
    PVOID driverHandle, driverTimer, driverWork;
    WK6_ADAPTER *original;
    VOID (WK6_API *stop)(PVOID);
    LARGE_INTEGER due;
    unsigned i;

    timerOps.AllocateTimer = rundownAllocateTimer;
    timerOps.SetTimer = rundownSetTimer;
    timerOps.CancelTimer = rundownCancelTimer;
    timerOps.FreeTimer = rundownFreeTimer;
    timerOps.AllocateWorkItem = rundownAllocateWork;
    timerOps.QueueWorkItem = rundownQueueWork;
    timerOps.FreeWorkItem = rundownFreeWork;
    timerOps.SystemTime = timerOps.InterruptTime = rundownTime;
    CHECK(Wk6BindRoute(&lower, &timerOps, 0));
    header(&c.Header, WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, WKN6_SIZE_CHARACTERISTICS_1);
    c.MajorNdisVersion = 6;
    c.SetOptionsHandler = (PVOID)rundownOptions;
    c.InitializeHandlerEx = (PVOID)rundownInitialize;
    c.HaltHandlerEx = (PVOID)rundownHalt;
    c.PauseHandler = c.RestartHandler = (PVOID)rundownTransition;
    c.DevicePnPEventNotifyHandler = (PVOID)rundownEvent;
    c.OidRequestHandler = (PVOID)rundownOid;
    c.UnloadHandler = c.SendNetBufferListsHandler =
        c.ReturnNetBufferListsHandler = c.CancelSendHandler = c.ShutdownHandlerEx =
        c.CancelOidRequestHandler = (PVOID)rundownUnused;
    CHECK(NdisMRegisterMiniportDriver(&rundownDriver, NULL, NULL, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&rundownDriver, &first) == WKN6_STATUS_SUCCESS);
    CHECK(Wk6AddDevice(&rundownDriver, &second) == WKN6_STATUS_SUCCESS);
    CHECK(startDevice(&second) == WKN6_STATUS_SUCCESS);
    original = first.Adapter;
    driverTimer = rundownTimer(driverHandle);
    driverWork = NdisAllocateIoWorkItem(driverHandle);
    CHECK(driverWork);
    stop = registered.HaltHandler;
    waitingForWatchdog = 1;
    for (i = 0; i < 2; ++i) {
        unsigned freed = timerFrees;
        first.Fail = 1;
        CHECK(startDevice(&first) == 0xc0000001U);
        CHECK(timerFrees == freed + 2 && vendorHalts == i && !removes);
        CHECK(first.Adapter == original && original->AddContext == &first && !original->Lower &&
            !original->Signature && !original->Refs && !original->Context && !original->HaltImageClosed);
        first.Fail = 0;
        CHECK(startDevice(&first) == WKN6_STATUS_SUCCESS && first.Adapter == original);
        CHECK(second.Adapter->Initialized && second.Adapter->Refs == 1);
        due.QuadPart = 10;
        NdisSetTimerObject(second.Timer, due, 0, NULL);
        rundownFireTimer();
        NdisSetTimerObject(driverTimer, due, 0, NULL);
        rundownFireTimer();
        NdisQueueIoWorkItem(driverWork, rundownDriverWork, driverWork);
        rundownRunWork();
        CHECK(timerCalls == 2 * (i + 1) && driverWorkCalls == i + 1 && !driverWorkFrees);
        stop(first.Adapter);
    }
    stop(second.Adapter);
    CHECK(vendorHalts == 3 && adds == 2);
    Wk6RemoveDevice(&rundownDriver, &first);
    Wk6RemoveDevice(&rundownDriver, &second);
    NdisMDeregisterMiniportDriver(driverHandle);
    CHECK(removes == 2 && timerAllocations == 8 && timerFrees == timerAllocations);
    CHECK(driverWorkFrees == 1);
}

static void checkFailedInitialize(void)
{
    struct timespec interval = {0, 10000000};
    pid_t child = fork();
    int status;
    unsigned polls;
    CHECK(child >= 0);
    if (!child) {
        failedStartChild();
        _exit(0);
    }
    for (polls = 0; polls < 200; ++polls) {
        pid_t reaped = waitpid(child, &status, WNOHANG);
        CHECK(reaped >= 0);
        if (reaped == child) {
            CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
            puts("wkndis6: failed initialize returned vendor status and restarted twice");
            return;
        }
        nanosleep(&interval, NULL);
    }
    CHECK(kill(child, SIGKILL) == 0 && waitpid(child, &status, 0) == child);
    fputs("wkndis6: failed initialize regression timed out (2 second watchdog)\n", stderr);
    exit(1);
}


static void checkStatusConversions(void)
{
    static const struct {
        WKN6_STATUS Input, ToNt, ToNdis;
    } cases[] = {
        {0, 0, 0},
        {1, 0xc0000001U, 0},
        {0x103, 0x103, 0x103},
        {0x102, 0xc0000001U, 0},
        {0x104, 0xc0000001U, 0},
        {0x40230001U, 0x40230001U, 0x40230001U},
        {0x40230000U, 0xc0000001U, 0},
        {0x7fffffffU, 0xc0000001U, 0},
        {0x80000000U, 0x80000000U, 0x80000000U},
        {0x80000005U, 0x80000005U, 0x80000005U},
        {0xc0000001U, 0xc0000001U, 0xc0000001U},
        {0xc0010016U, 0xc0000023U, 0xc0010016U},
        {0xc0000023U, 0xc0000023U, 0xc0010016U}
    };
    unsigned i;
    for (i = 0; i < COUNT(cases); ++i) {
        CHECK((WKN6_STATUS)NdisConvertNdisStatusToNtStatus(cases[i].Input) == cases[i].ToNt);
        CHECK(NdisConvertNtStatusToNdisStatus((NTSTATUS)cases[i].Input) == cases[i].ToNdis);
    }
    printf("wkndis6 status conversions: %u rows passed\n", (unsigned)(2 * COUNT(cases)));
}

/* Record 0119, processor-counts amendment */
static VOID WK6_API fakeExProcessorCounts(PULONG idle, PULONG total, PULONG index)
{
    CHECK(idle && total && index);
    *idle = 12;
    *total = 29;
    *index = 1;
}

static void checkProcessorCounts(void)
{
    static const struct {
        WKN6_U64 Time;
        ULONG Increment;
    } cases[] = {
        {0x8000000087654321ULL, 1},
        {0x80000000fedcba98ULL, 100000},
        {0xffffffffffffffffULL, 156250},
        {0xfffffffdffffffffULL, 0x7fffffff}
    };
    WK6_PROCESSOR_COUNTS counts = (WK6_PROCESSOR_COUNTS)Wk6Lookup("NdisGetCurrentProcessorCounts");
    ULONG idle, total, index;
    unsigned i;

    CHECK(counts != NULL);
    Wk6BindProcessorCounts(NULL, 0);
    countsTime = 156250 * (WKN6_U64)21 + 1;
    counts(&idle, &total, &index);
    CHECK(idle == 21 && total == 21 && index == 0);

    Wk6BindProcessorCounts(NULL, 0x80000000UL);
    countsTime = 156250 * (WKN6_U64)21 + 1;
    counts(&idle, &total, &index);
    CHECK(idle == 21 && total == 21 && index == 0);

    Wk6BindProcessorCounts(NULL, 100000);
    countsTime = 100000 * ((WKN6_U64)0xffffffffUL + 4);
    counts(&idle, &total, NULL);
    CHECK(idle == 3 && total == 3);

    for (i = 0; i < COUNT(cases); ++i) {
        WKN6_U32 expected = (WKN6_U32)(cases[i].Time / cases[i].Increment);
        Wk6BindProcessorCounts(NULL, cases[i].Increment);
        countsTime = cases[i].Time;
        counts(&idle, &total, &index);
        CHECK(idle == expected && total == expected && index == 0);
    }

    Wk6BindProcessorCounts(fakeExProcessorCounts, 100000);
    counts(&idle, &total, &index);
    CHECK(idle == 12 && total == 29 && index == 1);
    total = 0;
    counts(NULL, &total, NULL);
    CHECK(total == 29);
    counts(NULL, NULL, NULL);
    Wk6BindProcessorCounts(NULL, 0);
}

/* Record 0119, easy-names amendment: route A's names, here without the hardware
 * code (one processor, no KeSetTimerEx). */
static void checkEasyNames(void)
{
    typedef VOID (WK6_API *FREE_TAG)(PVOID, ULONG);
    typedef VOID (WK6_API *PERIODIC)(PVOID, UINT);
    typedef ULONG (WK6_API *COUNT_ACTIVE)(KAFFINITY *);
    FREE_TAG freeTag = (FREE_TAG)Wk6Lookup("NdisFreeMemoryWithTag");
    PERIODIC periodic = (PERIODIC)Wk6Lookup("NdisSetPeriodicTimer");
    COUNT_ACTIVE active = (COUNT_ACTIVE)Wk6Lookup("NdisSystemActiveProcessorCount");
    int block[4];
    KAFFINITY mask = 0;
    CHECK(freeTag && periodic && active);
    freeTag(block, 0x1234);
    CHECK(easyFreed == block && !easyFreeBytes && !easyFreeFlags);
    easyFreed = NULL;
    freeTag(NULL, 0x1234);
    CHECK(!easyFreed);
    periodic(block, 25);
    CHECK(easyTimer == block && easyMilliseconds == 25 && easySingleArms == (legacyLower ? 1u : 0u));
    CHECK(active(&mask) == 1 && mask == 1);
    CHECK(Wk6Lookup("NdisFreeMemoryWithTagPriority") == (PVOID)NdisFreeMemoryWithTagPriority);
    CHECK(Wk6Lookup("NdisSetCoalescableTimerObject") == (PVOID)NdisSetCoalescableTimerObject);
    CHECK(Wk6Lookup("NdisRetreatNetBufferListDataStart") == (PVOID)NdisRetreatNetBufferListDataStart);
    CHECK(Wk6Lookup("NdisGetHypervisorInfo") == (PVOID)NdisGetHypervisorInfo);
    {
        WKN6_OID_REQUEST request, saved;
        CHECK(Wk6Lookup("NdisDprAcquireReadWriteLock") && Wk6Lookup("NdisDprReleaseReadWriteLock"));
        CHECK(Wk6Lookup("NdisMQueueDpc") == (PVOID)NdisMQueueDpc && !NdisMQueueDpc((PVOID)1, 0, 1, NULL));
        CHECK(Wk6Lookup("NdisMRequestDpc") == (PVOID)NdisMRequestDpc && !NdisMRequestDpc((PVOID)1, 1));
        CHECK(!Wk6Lookup("NdisMGetMiniportInitAttributes"));
        memset(&request, 0x5a, sizeof(request));
        memcpy(&saved, &request, sizeof(saved));
        CHECK(Wk6Lookup("NdisMDirectOidRequestComplete") == (PVOID)NdisMDirectOidRequestComplete);
        NdisMDirectOidRequestComplete((PVOID)1, &request, WKN6_STATUS_FAILURE);
        CHECK(!memcmp(&request, &saved, sizeof(request)));
    }
}

static PVOID noImageName(const char *name)
{
    (void)name;
    return NULL;
}

static void checkSpinLocksAndCpuUsage(void)
{
    typedef VOID (WK6_API *SPIN)(WKN_SPIN_LOCK *);
    typedef VOID (WK6_API *CPU_USAGE)(PULONG);
    SPIN allocate = (SPIN)Wk6Lookup("NdisAllocateSpinLock");
    SPIN acquire = (SPIN)Wk6Lookup("NdisAcquireSpinLock");
    SPIN release = (SPIN)Wk6Lookup("NdisReleaseSpinLock");
    SPIN acquireDpr = (SPIN)Wk6Lookup("NdisDprAcquireSpinLock");
    SPIN releaseDpr = (SPIN)Wk6Lookup("NdisDprReleaseSpinLock");
    SPIN freeLock = (SPIN)Wk6Lookup("NdisFreeSpinLock");
    CPU_USAGE cpuUsage = (CPU_USAGE)Wk6Lookup("NdisGetCurrentProcessorCpuUsage");
    WKN_SPIN_LOCK lock = {99, 0};
    ULONG usage = 101;
    unsigned i;

    CHECK(allocate && acquire && release && acquireDpr && releaseDpr && freeLock && cpuUsage);
    for (i = 0; i < COUNT(spinCpuNames) - 1; ++i) {
        const char *name = spinCpuNames[i];
        CHECK(Wk6LookupForImage(imageLookup, lowerLookup, name) == Wk6Lookup(name));
        CHECK(Wk6LookupForImage(noImageName, lowerLookup, name) == lowerLookup(name));
    }
    CHECK(irql == PASSIVE_LEVEL);
    allocate(&lock);
    CHECK(!lock.SpinLock);
    acquire(&lock);
    CHECK(lock.SpinLock == 1 && irql == DISPATCH_LEVEL);
    release(&lock);
    CHECK(!lock.SpinLock && irql == PASSIVE_LEVEL);

    irql = DISPATCH_LEVEL;
    acquireDpr(&lock);
    CHECK(lock.SpinLock == 2 && lock.OldIrql == DISPATCH_LEVEL && irql == DISPATCH_LEVEL);
    releaseDpr(&lock);
    CHECK(!lock.SpinLock && irql == DISPATCH_LEVEL);
    irql = PASSIVE_LEVEL;
    freeLock(&lock);
    CHECK(lock.SpinLock == 99);

    cpuUsage(&usage);
    CHECK(usage == 0);
}


static WKN6_STATUS unusedIfQuery(PVOID context, WKN6_U32 oid, PULONG bytes, PVOID out)
{
    (void)context; (void)oid; (void)bytes; (void)out;
    CHECK(0);
    return WKN6_STATUS_FAILURE;
}

static WKN6_STATUS unusedIfSet(PVOID context, WKN6_U32 oid, ULONG bytes, PVOID data)
{
    (void)context; (void)oid; (void)bytes; (void)data;
    CHECK(0);
    return WKN6_STATUS_FAILURE;
}

static void checkInterfaceRegistry(void)
{
    WK6_IF_PROVIDER_CHARACTERISTICS chars = {0};
    WKN6_OBJECT_HEADER info = { WKN6_OBJECT_DEFAULT, 1, 96 };
    struct _NET_IF_INFORMATION *ifInfo = (struct _NET_IF_INFORMATION *)&info;
    WK6_NET_LUID first, second, back;
    WKN6_U32 a, b, other, again, x, y, index;
    PVOID provider, secondProvider;
    const WKN6_STATUS missing = 0xc0000034U, collision = 0xc0000035U;

    CHECK(NdisIfRegisterProvider(&chars, NULL, &provider) == WKN6_STATUS_INVALID_PARAMETER);
    chars.Header.Type = WKN6_OBJECT_DEFAULT;
    chars.Header.Revision = 1;
    chars.Header.Size = sizeof(chars);
    chars.QueryObjectHandler = unusedIfQuery;
    CHECK(NdisIfRegisterProvider(&chars, NULL, &provider) == WKN6_STATUS_INVALID_PARAMETER);
    chars.QueryObjectHandler = NULL;
    chars.SetObjectHandler = unusedIfSet;
    CHECK(NdisIfRegisterProvider(&chars, NULL, &provider) == WKN6_STATUS_INVALID_PARAMETER);
    chars.QueryObjectHandler = unusedIfQuery;
    failAllocation = 1;
    CHECK(NdisIfRegisterProvider(&chars, NULL, &provider) == WKN6_STATUS_RESOURCES);
    failAllocation = 0;
    CHECK(NdisIfRegisterProvider(&chars, NULL, &provider) == WKN6_STATUS_SUCCESS && provider);
    CHECK(NdisIfRegisterProvider(&chars, NULL, &secondProvider) == WKN6_STATUS_SUCCESS &&
        secondProvider && provider != secondProvider);
    CHECK(NdisIfAllocateNetLuidIndex(6, &a) == WKN6_STATUS_SUCCESS && a == 0);
    CHECK(NdisIfAllocateNetLuidIndex(6, &b) == WKN6_STATUS_SUCCESS && b == 1);
    CHECK(NdisIfAllocateNetLuidIndex(24, &other) == WKN6_STATUS_SUCCESS && other == 0);
    CHECK(NdisIfFreeNetLuidIndex(6, a) == WKN6_STATUS_SUCCESS);
    CHECK(NdisIfFreeNetLuidIndex(6, a) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisIfAllocateNetLuidIndex(6, &again) == WKN6_STATUS_SUCCESS && again == a);
    first.Value = ((WKN6_U64)6 << 48) | ((WKN6_U64)a << 24);
    second.Value = ((WKN6_U64)6 << 48) | ((WKN6_U64)b << 24);

    NdisIfDeregisterProvider(secondProvider);
    CHECK(NdisIfRegisterInterface(secondProvider, first, NULL, ifInfo, &x) ==
        WKN6_STATUS_INVALID_PARAMETER);
    info.Revision = 2;
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &x) ==
        WKN6_STATUS_INVALID_PARAMETER);
    info.Revision = 1;
    info.Size = 95;
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &x) ==
        WKN6_STATUS_INVALID_PARAMETER);
    info.Size = 96;
    back.Value = first.Value | 1;
    CHECK(NdisIfRegisterInterface(provider, back, NULL, ifInfo, &x) ==
        WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisIfGetInterfaceIndexFromNetLuid(first, &x) == missing);
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &x) == WKN6_STATUS_SUCCESS && x);
    CHECK(NdisIfRegisterInterface(provider, second, NULL, ifInfo, &y) ==
        WKN6_STATUS_SUCCESS && y && y != x);
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &index) == collision);
    CHECK(NdisIfFreeNetLuidIndex(6, a) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisIfGetInterfaceIndexFromNetLuid(first, &index) == WKN6_STATUS_SUCCESS && index == x);
    CHECK(NdisIfGetNetLuidFromInterfaceIndex(y, &back) == WKN6_STATUS_SUCCESS && back.Value == second.Value);
    CHECK(NdisIfGetNetLuidFromInterfaceIndex(0, &back) == missing);

    CHECK(NdisIfAddIfStackEntry(x, y) == WKN6_STATUS_SUCCESS);
    CHECK(NdisIfAddIfStackEntry(x, y) == collision);
    NdisIfDeleteIfStackEntry(x, y);
    CHECK(NdisIfAddIfStackEntry(x, y) == WKN6_STATUS_SUCCESS);
    NdisIfDeregisterInterface(x);
    CHECK(NdisIfGetNetLuidFromInterfaceIndex(x, &back) == missing);
    CHECK(NdisIfAddIfStackEntry(x, y) == missing);
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &index) ==
        WKN6_STATUS_SUCCESS && index == x);
    CHECK(NdisIfAddIfStackEntry(x, y) == WKN6_STATUS_SUCCESS);
    NdisIfDeregisterInterface(x);
    CHECK(NdisIfFreeNetLuidIndex(6, a) == WKN6_STATUS_SUCCESS);

    /* Leave allocations in all four lists to exercise registry teardown. */
    CHECK(NdisIfRegisterInterface(provider, second, NULL, ifInfo, &index) == collision);
    CHECK(NdisIfAllocateNetLuidIndex(6, &again) == WKN6_STATUS_SUCCESS && again == a);
    CHECK(NdisIfRegisterInterface(provider, first, NULL, ifInfo, &index) == WKN6_STATUS_SUCCESS);
    CHECK(NdisIfAddIfStackEntry(index, y) == WKN6_STATUS_SUCCESS);
    Wk6FreeInterfaces();
    CHECK(NdisIfGetInterfaceIndexFromNetLuid(first, &index) == missing);
    CHECK(NdisIfGetNetLuidFromInterfaceIndex(y, &back) == missing);
    CHECK(NdisIfFreeNetLuidIndex(24, other) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(!ifEntries && !ifProviders && !ifLuidIndices && !ifStack);
}

static unsigned char libraryAvailable[COUNT(libraryNames)];
static PVOID libraryLower(const char *name)
{
    unsigned i;
    for (i = 0; i < COUNT(libraryNames); ++i)
        if (!strcmp(name, libraryNames[i].Name) && libraryAvailable[i]) return (PVOID)lowerSleep;
    return NULL;
}

static void checkLibraryLookup(void)
{
    unsigned i;
    libraryCatalog("ndis/wkndis.def", libraryAvailable);
    for (i = 0; i < COUNT(libraryNames); ++i) {
        const char *name = libraryNames[i].Name;
        PVOID address = Wk6LookupForImage(imageLookup, libraryLower, name);
        if (libraryNames[i].Routes & COV_A)
            CHECK(libraryAvailable[i] && address == (PVOID)lowerSleep);
        else if (libraryNames[i].Routes & COV_LOCAL)
            CHECK(address && address == Wk6Lookup(name));
        else
            CHECK(!address);
    }
    memset(libraryAvailable, 0, sizeof(libraryAvailable));
    for (i = 0; i < COUNT(libraryNames); ++i)
        if (libraryNames[i].Routes & COV_A)
            CHECK(!Wk6LookupForImage(imageLookup, libraryLower, libraryNames[i].Name));
}

int main(int argc, char **argv)
{
    if (argc == 1) {
        int status;
        pid_t child = fork();
        if (child == 0) {
            execlp(argv[0], argv[0], "legacy", (char *)NULL);
            perror(argv[0]);
            _exit(1);
        }
        if (child < 0 || waitpid(child, &status, 0) != child ||
            !WIFEXITED(status) || WEXITSTATUS(status) != 0) return 1;
    }
    legacyLower = argc > 1 && !strcmp(argv[1], "legacy");
    checkFailedInitialize();
    checkManifest();
    checkStatusConversions();
    checkLookup();
    checkDispatch();
    checkEasyNames();
    checkCoverageNames();
    checkImage();
    checkRoute();
    checkProcessorCounts();
    checkSpinLocksAndCpuUsage();
    checkLibraryLookup();
    checkInterfaceRegistry();
    printf("wkndis6: %u checks passed (%u NDIS exports)\n", checks,
        (unsigned)(COUNT(newNames) + COUNT(commonNames) + COUNT(easyNames) +
        COUNT(spinCpuNames) + COUNT(coverageNames) + COUNT(listHelperNames) +
        COUNT(lockDpcNames) + 11));
    return 0;
}
