"""Exercise the Windows 95 loader's dispatcher-related bindings and PIT stall.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import subprocess
import tempfile
from pathlib import Path

from wdxp_step1_alter import CC, FLAGS, SRC


def test_sharers():
    sync = (SRC / "kernel/vxd_sync.c").read_text(encoding="ascii")
    start = sync.index("#define WK_RESOURCE_SIGNATURE")
    end = sync.index("static ULONG NTAPI exGetExclusiveWaiterCount", start)
    source = r"""
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_host.h"

static ULONG_PTR identity = 4;
static ULONG mask;
static int poison;
volatile KIRQL WkIrql;
BOOLEAN WkPlat31IsWindows95(VOID) { return TRUE; }
PVOID WkSchedSelf(VOID) { return (PVOID)identity; }
BOOLEAN WkSchedInThread(VOID) { return FALSE; }
BOOLEAN WkSchedInPass(VOID) { return FALSE; }
ULONG WkPlatDisable(VOID) { ULONG old = mask; mask = 1; return old; }
VOID WkPlatRestore(ULONG old) { mask = old; }
VOID WkPlatDebug(PCSTR text) { (void)text; }
PVOID WkPoolAllocate(SIZE_T bytes)
{
    PVOID allocation = malloc(bytes);
    if (allocation) memset(allocation, poison ? 0xa5 : 0, bytes);
    return allocation;
}
VOID WkPoolFree(PVOID allocation) { free(allocation); }
VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{ (void)event; (void)type; (void)state; }
LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{ (void)event; (void)increment; (void)wait; return 0; }
VOID NTAPI WvKeClearEvent(PRKEVENT event) { (void)event; }
NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID event, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)event; (void)reason; (void)mode; (void)alertable; (void)timeout;
    abort();
}
""" + sync[start:end] + r"""
static void checkShared(WK_RESOURCE *r)
{
    ULONG i, owners = 0;
    for (i = 0; i < r->Slots; ++i) {
        const WK_SHARER *s = &r->Sharers[i];
        assert((s->Owner != NULL) == (s->Count != 0 || s->Reserved != 0));
        if (s->Owner) assert(slotOf(r, s->Owner) == s);
        if (s->Count) ++owners;
    }
    assert(r->Shared == owners);
}

static void testPoisonedGrowth(void)
{
    ERESOURCE resource;
    WK_RESOURCE *r = (WK_RESOURCE *)&resource;
    ULONG i;
    assert(exInitializeResourceLite(&resource) == STATUS_SUCCESS);
    assert(exAcquireResourceSharedLite(&resource, FALSE));
    assert(reserveSharer(r, owner()));
    identity = 8;
    assert(exAcquireResourceSharedLite(&resource, FALSE));
    assert(r->Slots == 2 && r->Shared == 2);

    identity = 4;
    poison = TRUE;
    exSetResourceOwnerPointer(&resource, (PVOID)(ULONG_PTR)7);
    poison = FALSE;
    assert(r->Slots == 4 && r->Shared == 2);
    for (i = 3; i < r->Slots; ++i)
        assert(!r->Sharers[i].Owner && !r->Sharers[i].Count && !r->Sharers[i].Reserved);
    checkShared(r);
    assert(exDeleteResourceLite(&resource) == STATUS_SUCCESS);
}

static void testReservations(void)
{
    ERESOURCE resource;
    WK_RESOURCE *r = (WK_RESOURCE *)&resource;
    PVOID me = owner(), tag = (PVOID)(ULONG_PTR)7;
    WK_SHARER *slot;
    assert(exInitializeResourceLite(&resource) == STATUS_SUCCESS);
    assert(exAcquireResourceSharedLite(&resource, FALSE));
    assert(reserveSharer(r, me));
    exSetResourceOwnerPointer(&resource, tag);
    slot = slotOf(r, me);
    assert(slot && !slot->Count && slot->Reserved == 1 && r->Shared == 1);

    assert(exAcquireResourceSharedLite(&resource, FALSE));
    assert(slot->Count == 1 && slot->Reserved == 1 && r->Shared == 2);
    assert(exIsResourceAcquiredSharedLite(&resource) == 1);
    checkShared(r);
    exReleaseResourceLite(&resource);
    assert(!slot->Count && slot->Reserved == 1 && r->Shared == 1);
    checkShared(r);
    unreserveSharer(r, me, TRUE);
    assert(slot->Count == 1 && !slot->Reserved && r->Shared == 2);
    checkShared(r);
    exReleaseResourceForThreadLite(&resource, (ULONG_PTR)tag);
    checkShared(r);
    exReleaseResourceLite(&resource);
    checkShared(r);
    assert(!r->Shared && exDeleteResourceLite(&resource) == STATUS_SUCCESS);
}

static void testSequence(void)
{
    ERESOURCE resource;
    WK_RESOURCE *r = (WK_RESOURCE *)&resource;
    uint32_t random = 0x40c0ffeeu;
    ULONG i;
    assert(exInitializeResourceLite(&resource) == STATUS_SUCCESS);
    for (i = 0; i < 4096; ++i) {
        PVOID me, tag;
        random = random * 1664525u + 1013904223u;
        identity = 4 + 4 * ((random >> 16) % 8);
        me = owner();
        tag = (PVOID)(identity | 3);
        switch (random >> 28) {
        case 0: exAcquireResourceSharedLite(&resource, FALSE); break;
        case 1: exAcquireSharedStarveExclusive(&resource, FALSE); break;
        case 2: exAcquireSharedWaitForExclusive(&resource, FALSE); break;
        case 3: exAcquireResourceExclusiveLite(&resource, FALSE); break;
        case 4: exTryToAcquireResourceExclusiveLite(&resource); break;
        case 5: exReleaseResourceLite(&resource); break;
        case 6: exReleaseResourceForThreadLite(&resource, (ULONG_PTR)tag); break;
        case 7: exConvertExclusiveToSharedLite(&resource); break;
        case 8:
            if (!slotOf(r, tag) && r->Owner != tag)
                exSetResourceOwnerPointer(&resource, tag);
            break;
        case 9: reserveSharer(r, me); break;
        case 10: unreserveSharer(r, me, FALSE); break;
        case 11:
            if (!r->Owner) unreserveSharer(r, me, TRUE);
            break;
        case 12:
            if (exIsResourceAcquiredExclusiveLite(&resource))
                exConvertExclusiveToSharedLite(&resource);
            break;
        case 13: assert(exReinitializeResourceLite(&resource) == STATUS_SUCCESS); break;
        case 14: exAcquireResourceSharedLite(&resource, FALSE); break;
        case 15: exReleaseResourceLite(&resource); break;
        }
        checkShared(r);
    }
    assert(exDeleteResourceLite(&resource) == STATUS_SUCCESS);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "growth")) testPoisonedGrowth();
    else if (!strcmp(argv[1], "reservations")) testReservations();
    else if (!strcmp(argv[1], "sequence")) testSequence();
    else abort();
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as directory:
        fixture = Path(directory) / "vmm_sharers.c"
        executable = fixture.with_suffix(".exe")
        fixture.write_bytes(source.encode("ascii"))
        subprocess.run([*CC, *FLAGS, "-DWK_HOST_TEST",
                        "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
                        "-I" + str(SRC / "qa/vmm_sync_host"), str(fixture),
                        "-o", str(executable)], check=True)
        for case in ("growth", "reservations", "sequence"):
            subprocess.run([str(executable), case], check=True, timeout=5)


def selftest(loader_path=SRC / "kernel/vxd_loader.c"):
    loader = loader_path.read_text(encoding="ascii")
    tier = (SRC / "kernel/wdm600.c").read_text(encoding="ascii")
    start = tier.index("const WK_RTL_EXPORT Wk95ReasonExports[]")
    reason_exports = tier[start:tier.index("\n};", start) + 3]
    tables = (SRC / "kernel/vxd_lookup.c").read_text(encoding="ascii")
    compare = tables[tables.index("static char lookupLower("):tables.index("PVOID WkLoaderLookupTables(")]
    start = tables.index("static PVOID lookup95Kernel(")
    first = tables.index("PVOID WkLoaderLookupVersions(", start)
    second = tables.index("/* A lower reporting ceiling", first)
    lookup600 = tables[start:first] + tables[second:tables.index("PVOID WkLoaderLookupWdm(", second)]
    platform = (SRC / "kernel/vxd_plat31.c").read_text(encoding="ascii")
    start = platform.index("BOOLEAN WkPlat31IsWindows95(")
    predicate = platform[start:platform.index("\n}", start) + 2]
    seh = (SRC / "kernel/vxd_sehx.c").read_text(encoding="ascii")
    start = loader.index("static VOID NTAPI keStallExecutionProcessor")
    stall = loader[start:loader.index("static VOID NTAPI rtlInitAnsiString", start)]
    start = loader.index("static PVOID win95AddressLimit(")
    lookup = loader[start:loader.index("\n#else", start)]
    sched = (SRC / "kernel/vxd_sched.c").read_text(encoding="ascii")
    start = sched.index("PVOID WkVxdXpDpcLookup(")
    dpc_lookup = sched[start:sched.index("\n}", start) + 2]
    start = sched.index("static ULONGLONG sampleMilliseconds(")
    end = sched.index("ULONGLONG Wk600InterruptTime(", start)
    system_time = sched[start:end]
    start = sched.index("VOID NTAPI WvKeQuerySystemTime(")
    system_time += sched[start:sched.index("\n}", start) + 2]
    bindings = "".join(line + "\n" for line in sched.splitlines()
                       if line.strip().startswith(('{ "KeQuerySystemTime",',
                                                   '{ "KeQueryRuntimeThread",')))
    memory = (SRC / "kernel/vxd_mem.c").read_text(encoding="ascii")
    bindings += "".join(line + "\n" for line in memory.splitlines()
                        if line.strip().startswith(('{ "MmAllocateContiguousMemorySpecifyCache",',
                                                    '{ "MmFreeContiguousMemorySpecifyCache",')))
    io = (SRC / "kernel/vxd_hio.c").read_text(encoding="ascii")
    bindings += "".join(line + "\n" for line in io.splitlines()
                        if line.strip().startswith(('{ "IoGetDeviceToVerify",',
                                                    '{ "IoSetThreadHardErrorMode",',
                                                    '{ "IoSetHardErrorOrVerifyDevice",')))
    clock = (SRC / "kernel/vxd_plat.c").read_text(encoding="ascii")
    start = clock.index("static ULONG countPhysicalPages(")
    size = clock[start:clock.index("\n}", start) + 2]
    frame_reader = seh[seh.index("static BOOLEAN callerFrameValid("):seh.index("#pragma optimize(")]
    start = seh.index("WK_U64 WK_CDECL WhUnsignedDivRem(")
    raise_lookup = seh[start:seh.index("typedef VOID (NTAPI *BUG_CHECK)", start)]
    source = r"""
#include <assert.h>
#include <stdint.h>
#include <setjmp.h>
#include <string.h>

#ifdef __i386__
#define NTAPI __attribute__((stdcall))
#else
#define NTAPI
#endif
#define WK_CDECL
#define FALSE 0
#define TRUE 1
typedef uint64_t WK_U64, ULONGLONG;
typedef int64_t LONGLONG;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef uint32_t *PULONG;
typedef void VOID;
typedef void *PVOID;
typedef uint32_t ULONG;
typedef uintptr_t ULONG_PTR;
typedef PVOID HANDLE;
typedef int32_t NTSTATUS;
typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef VOID (NTAPI *PIO_APC_ROUTINE)(PVOID, PIO_STATUS_BLOCK, ULONG);
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbL)
typedef unsigned char *PUCHAR;
typedef int BOOLEAN;
static ULONG modeledVersion;
#define WK_WDM_IMPLEMENTED_600 0x0600
static ULONG modeledLevel;
static ULONG WkPlat31WdmLevel(void) { return modeledLevel; }
static BOOLEAN optedIn;
static ULONG WkPlat31VmmVersion(void) { return modeledVersion; }
static ULONG ticks, phase, divisor, count, masked, phaseStep, reads, latches, stale;
static int square, stuck;
static ULONG fallbackReads, fallbackMask;

static ULONG WkPlatDisable(void)
{
    ULONG was = masked;
    masked = 1;
    return was;
}

static void WkPlatRestore(ULONG was)
{
    assert(masked && (!latches || reads == 2));
    masked = was;
}

static void WkCcOutByte(unsigned short port, unsigned char value)
{
    assert(port == 0x43 && value == 0 && masked);
    assert(!latches || reads == 2);
    reads = 0;
    ++latches;
    phase += phaseStep;
    ticks += phaseStep;
    assert(latches < 150000);
    if (stuck) {
        count = 0x4321;
        return;
    }
    if (stale) {
        count = stale;
        stale = 0;
        return;
    }
    if (square) {
        ULONG half = (divisor + 1) / 2;
        ULONG position = phase % divisor;
        count = position < half ? divisor - 2 * position :
            divisor - 1 - 2 * (position - half);
    } else {
        count = divisor - phase % divisor;
    }
}

static unsigned char WkCcInByte(unsigned short port)
{
    assert(port == 0x40 && reads < 2 && masked);
    return (unsigned char)(count >> (8 * reads++));
}

static unsigned char readPortUchar(PUCHAR port)
{
    assert((uintptr_t)port == 0x61 && masked == fallbackMask);
    ++fallbackReads;
    return 0;
}

static PVOID WkSehBlock;
static ULONG WkSehSelector;
static jmp_buf raised;
static volatile ULONG raisedStatus;
static void WkExRaiseStatus(unsigned long code)
{
    raisedStatus = (ULONG)code;
    longjmp(raised, 1);
}
static void WkExRaiseAccessViolation(void) {}
static void WkExRaiseDatatypeMisalignment(void) {}
static void fpStub(void) {}
static void firstRunClear95(void) {}
static void profileVersionStub(void) {}
static void profileRangeStub(void) {}
enum { Wk600VersionExports = 1, Wk600Exports };
static ULONG clockMs, lastMilliseconds, wraps;
static ULONG WkPlatMilliseconds(void) { return clockMs; }
static ULONGLONG WkPlatBootSystemTime(void) { return UINT64_C(125000000000000000); }
typedef struct { const char *Name; PVOID Address; } WK_EXPORT;
static const WK_EXPORT rangeTable[] = { { "RtlAddRange", (PVOID)profileRangeStub }, { NULL, NULL } };
static const WK_EXPORT emptyTable[] = { { NULL, NULL } };
static const WK_EXPORT *const rangeExports[] = { rangeTable, NULL };
static const WK_EXPORT *const resourceExports[] = { emptyTable, NULL };
static const WK_EXPORT *const beepExports[] = { emptyTable, NULL };
static const WK_EXPORT *const controllerExports[] = { emptyTable, NULL };
/* The 95 tables of the XP approximations (section objects, owned access)
 * stay empty here: these cases reach the names through the shared table. */
#define WkSectionExports emptyTable
#define ownedAccessExports emptyTable
static PVOID WkLoaderLookupTables(const WK_EXPORT *const *tables, BOOLEAN option, const char *name)
{
    const WK_EXPORT *e;
    assert(!option);
    for (; *tables; ++tables)
        for (e = *tables; e->Name; ++e)
            if (!strcmp(name, e->Name)) return e->Address;
    return NULL;
}
/* The debugger cell, crash dump, video, frame walk, slot and version
 * bindings of the 95 lookup: inert here (no data names, no narrowed SEH). */
static BOOLEAN vmmDebuggerEnabled, vmmDebuggerSampled;
static ULONG WkVmmTestDebugInstalled(void) { return 0; }
static BOOLEAN WkDmaCrashReady(void) { return 0; }
static int WkSehNarrowed(void) { return 0; }
static ULONG vmm95Version;
static unsigned short vmm95Csd[8];
#define vmmVersionOpen 0
#define vmmVersionRead 0
#define vmmVersionClose 0
static ULONG Wk9xQueryVersionAndCsd(int open, int read, int close, unsigned *minor, unsigned short *csd)
{
    (void)open; (void)read; (void)close; (void)csd;
    *minor = 0;
    return 0;
}
#define WkHalAllocateCrashDumpRegisters fpStub
#define WkVxdMapTrackedVideo fpStub
#define WkVxdUnmapIoSpace fpStub
#define WkVxdXpWalkFrameChain fpStub
#define WkVxdXpCallersAddress fpStub
#define WkQueryDeviceDescription fpStub
#define WkAssignSlotResources fpStub
#define vmmPsGetVersion fpStub
BOOLEAN WkPlat31IsWindows95(VOID);
static PVOID WkLoaderLookupVersions(int table, BOOLEAN halModule,
    BOOLEAN enabled, const char *name)
{
    assert(table == Wk600VersionExports);
    if (WkPlat31IsWindows95() && !halModule && enabled &&
        (!strcmp(name, "PsGetVersion") || !strcmp(name, "RtlGetVersion") ||
         !strcmp(name, "RtlVerifyVersionInfo"))) return (PVOID)profileVersionStub;
    return NULL;
}
static int same(const char *a, const char *b) { return !strcmp(a, b); }
static void WkVxd95SharedAlignment(void) {}
/* Record 0123: the two Windows 95 names. */
static void WkVxd95RandomEx(void) {}
static void *WkVxd95BadPointerAddress(void) { return WkVxd95RandomEx; }
static void WkVxdUnregisterPlugPlayNotificationEx(void) {}
static void WkVxdDereferenceObjectDeferDelete(void) {}
static void WkVxd95CaptureStackBackTrace(void) {}
static ULONG WkVmmGetPhysPageInfo(ULONG first, ULONG count, ULONG flags)
{
    static const ULONG populated[][2] = {{0, 3}, {6, 8}, {12, 16}};
    ULONG i, last = first + count;
    BOOLEAN overlap = FALSE;
    assert(!flags && count);
    for (i = 0; i < sizeof(populated) / sizeof(populated[0]); ++i) {
        if (first >= populated[i][0] && last <= populated[i][1]) return 2;
        if (first < populated[i][1] && last > populated[i][0]) overlap = TRUE;
    }
    return overlap ? 1 : 0;
}
""" + size + r"""
static void WkVxd95GetCallersAddress(PVOID *first, PVOID *second) { (void)first; (void)second; }
static PVOID WkVxd95VersionLookup(const char *name, int (*match)(const char *, const char *))
{
    return match(name, "RtlGetVersion") ? (PVOID)fpStub : NULL;
}
static PVOID WkVxd95Prefetch(void) { return (PVOID)fpStub; }
static BOOLEAN WkVxd95AnsiOverride(const char *name, int (*match)(const char *, const char *), PVOID *address)
{
    if (!match(name, "RtlAnsiStringToUnicodeString")) return 0;
    *address = NULL;
    return 1;
}
static PVOID WkVxd95RangeLookup(const char *name, int (*match)(const char *, const char *))
{
    return match(name, "RtlAddRange") ? (PVOID)fpStub : NULL;
}
static PVOID WkRtl95UnicodeLookup(const char *name, int option)
{
    if (same(name, "RtlUpcaseUnicodeChar") ||
        (option && same(name, "RtlPrefixUnicodeString"))) return (PVOID)fpStub;
    return NULL;
}
static BOOLEAN WkVxd95ExecutiveOverride(const char *name, PVOID *address)
{
    if (same(name, "ExSetTimerResolution")) *address = (PVOID)fpStub;
    else if (same(name, "ExIsProcessorFeaturePresent")) *address = (PVOID)fpStub;
    else return 0;
    return 1;
}
/* Record 0090: the processor features bound without the option, and the
 * UUID allocator the loader's own entry. */
static BOOLEAN __attribute__((unused)) WkVxd95ExecutiveDefault(const char *name) { return same(name, "ExIsProcessorFeaturePresent"); }
static ULONG NTAPI WkVxd95UuidCreate(PVOID uuid) { (void)uuid; return 0; }
""" + predicate + "\n" + raise_lookup + frame_reader + stall + r"""
""" + system_time + r"""
#define WvIoGetDeviceToVerify fpStub
#define WvIoSetThreadHardErrorMode fpStub
#define ioSetHardErrorOrVerifyDevice fpStub
#define keQueryRuntimeThread fpStub
#define wkMmAllocateContiguousMemorySpecifyCache fpStub
#define wkMmFreeContiguousMemorySpecifyCache fpStub
typedef struct { const char *Name; PVOID Address; } EXPORT;
static const EXPORT stage2Exports[] = {
""" + bindings + r"""
    { "RtlAssert", (PVOID)fpStub },
    { "MmProtectMdlSystemAddress", (PVOID)fpStub },
    { "MmPageEntireDriver", (PVOID)fpStub },
    { "MmResetDriverPaging", (PVOID)fpStub },
    { "MmLockPagableDataSection", (PVOID)fpStub },
    { "MmLockPagableSectionByHandle", (PVOID)fpStub },
    { "MmUnlockPagableImageSection", (PVOID)fpStub },
    { "RtlAnsiStringToUnicodeString", (PVOID)fpStub },
    { "ExSetTimerResolution", (PVOID)fpStub },
    { "ExRaiseStatus", (PVOID)WkExRaiseStatus },
    { "KeSaveFloatingPointState", (PVOID)fpStub },
    { "KeRestoreFloatingPointState", (PVOID)fpStub },
    { NULL, NULL }
};
static const EXPORT kernelExports[] = {
    { "KeStallExecutionProcessor", (PVOID)keStallExecutionProcessor },
    { NULL, NULL }
};
typedef struct { PVOID (*Lookup)(const char *); } WK_MODULE_HOOK;
#define WK_MODULE_HOOKS(tables) 0
#define WkModuleHookFind(tables, name, match) NULL
static ULONG WkVxdNumberProcessors;
/* The KMDF step (record 0084) stays off in this fixture. */
static BOOLEAN kmdfEnabled;
static BOOLEAN WkKmdfDebuggerEnabled;
#define kmdfLoadDriver fpStub
#define kmdfUnloadDriver fpStub
static PVOID WkKmdfLookup(BOOLEAN load, const char *name, int (*match)(const char *, const char *))
{
    (void)load; (void)name; (void)match;
    assert(kmdfEnabled);
    return NULL;
}
static ULONG WkPlat31WdmOptedIn(void) { return optedIn; }
#define WkXpDataSize(name, match) 0
#define vmmIsNtAsSystem fpStub
#define vmmSetConditionMask fpStub
#define WkVxdXpCompareExchange64() NULL
#define WkVxdXpLockLookup(hal, name, match) NULL
static int basePriorityProvider;
static VOID Wk600FlushQueuedDpcs(VOID) {}
#define keSetBasePriorityThread (&basePriorityProvider)
#define keAcquireSpinLock fpStub
#define keReleaseSpinLock fpStub
#define exfi386InterlockedDecrementLong fpStub
#define keSetTargetProcessorDpc fpStub
""" + dpc_lookup + r"""
#define WkRtlXpApproximateLookup(name, enabled) NULL
#define WkVxdXpOpenFile() NULL
#define WkVxdXpDebugLookup(name, match) (match(name, "vDbgPrintEx") ? (PVOID)fpStub : NULL)
static PVOID WkVxdXpMemoryLookup(BOOLEAN hal, BOOLEAN enabled, const char *name)
{
    return !hal && enabled && WkPlat31IsWindows95() &&
           same(name, "MmIsNonPagedSystemAddressValid") ? (PVOID)fpStub : NULL;
}
static PVOID WkLoaderLookupWdm(const EXPORT *base, int tier, BOOLEAN hal, BOOLEAN enabled,
    ULONG level, const char *name)
{
    assert(tier == Wk600Exports);
    if (hal) return NULL;
    (void)enabled;
    (void)level;
    for (; base->Name; ++base)
        if (same(name, base->Name)) return base->Address;
    return NULL;
}
typedef EXPORT WK_RTL_EXPORT;
#include "wdmbugreason.h"
""" + reason_exports + "\n" + compare + lookup600 + lookup + r"""
static PVOID lookup(ULONG vmmVersion, const char *name)
{
    modeledVersion = vmmVersion;
    return WkLoaderLookup("ntoskrnl.exe", name);
}

static void checkBugCheckReasons(ULONG version)
{
    typedef BOOLEAN (NTAPI *REGISTER)(PVOID, PVOID, ULONG, PUCHAR);
    typedef BOOLEAN (NTAPI *DEREGISTER)(PVOID);
    const char *registration = "KeRegisterBugCheckReasonCallback";
    const char *removal = "KeDeregisterBugCheckReasonCallback";
    ULONG record[8] = { 0 }, empty[8] = { 0 };
    unsigned char component[] = "probe";
    REGISTER reg;
    DEREGISTER dereg;

    modeledLevel = 0x120;
    assert(!lookup(version, registration) && !lookup(version, removal));
    modeledLevel = WK_WDM_IMPLEMENTED_600;
    reg = (REGISTER)lookup(version, registration);
    dereg = (DEREGISTER)lookup(version, removal);
    assert(reg && dereg);
    assert(!reg(record, (PVOID)fpStub, 2, component));
    assert(!dereg(record));
    assert(!memcmp(record, empty, sizeof(record)));
    assert(!WkLoaderLookup("hal.dll", registration));
    assert(!WkLoaderLookup("hal.dll", removal));
}

typedef NTSTATUS (NTAPI *DEVICE_CONTROL)(HANDLE, HANDLE, PIO_APC_ROUTINE,
    PVOID, PIO_STATUS_BLOCK, ULONG, PVOID, ULONG, PVOID, ULONG);
_Static_assert(__builtin_types_compatible_p(__typeof__(&win95DeviceIoControlFile), DEVICE_CONTROL),
               "Windows 95 device-control prototype");

static VOID NTAPI deviceControlApc(PVOID context, PIO_STATUS_BLOCK status, ULONG reserved)
{
    (void)context; (void)status; (void)reserved;
    assert(0);
}

static void checkDeviceControl(ULONG version)
{
    const char *name = "ZwDeviceIoControlFile";
    IO_STATUS_BLOCK io = { 0, 7 };
    unsigned char input = 0x12, output = 0x34;
    DEVICE_CONTROL control;
    unsigned i;
    static const ULONG lowerLevels[] = { 0x100, 0x110, 0x120 };

    for (i = 0; i < sizeof(lowerLevels) / sizeof(lowerLevels[0]); ++i) {
        modeledLevel = lowerLevels[i];
        assert(!lookup(version, name));
    }
    modeledLevel = WK_WDM_IMPLEMENTED_600;
    assert(!lookup(0x030a, name));
    assert(!lookup(0x040a, name));
    control = (DEVICE_CONTROL)lookup(version, name);
    assert(control);
    assert(!WkLoaderLookup("hal.dll", name));
    assert(control(&input, &output, deviceControlApc, &io, &io, 1, &input, 1, &output, 1)
           == STATUS_NOT_SUPPORTED);
    assert(io.Status == STATUS_NOT_SUPPORTED && io.Information == 0);
    assert(input == 0x12 && output == 0x34);
    assert(control(NULL, NULL, NULL, NULL, NULL, 0, NULL, 0, NULL, 0)
           == STATUS_NOT_SUPPORTED);
}

static void checkClocks(ULONG version)
{
    typedef VOID (NTAPI *SYSTEM_TIME)(PLARGE_INTEGER);
    LARGE_INTEGER before, after, repeated;
    SYSTEM_TIME system = (SYSTEM_TIME)lookup(version, "KeQuerySystemTime");
    assert(system && system == WvKeQuerySystemTime);
    clockMs = UINT32_MAX;
    system(&before);
    assert((ULONGLONG)before.QuadPart == WkPlatBootSystemTime() + (ULONGLONG)clockMs * 10000);
    clockMs = 0;
    system(&after);
    system(&repeated);
    assert(after.QuadPart == before.QuadPart + 10000);
    assert(repeated.QuadPart == after.QuadPart);
    clockMs = 3;
    system(&after);
    assert(after.QuadPart == repeated.QuadPart + 30000);
    wraps = lastMilliseconds = 0;
    assert(lookup(version, "KeQueryRuntimeThread"));
}

static void checkDelay(ULONG version, ULONG duration, ULONG start, ULONG step, ULONG period, int mode3, ULONG initialMask)
{
    typedef void (*STALL)(ULONG);
    STALL stall = (STALL)lookup(version, "KeStallExecutionProcessor");
    assert(stall);
    ticks = latches = 0;
    phase = start;
    phaseStep = step;
    divisor = period;
    square = mode3;
    masked = initialMask;
    stall(duration);
    assert(masked == initialMask && !fallbackReads);
    if (!duration) assert(!latches);
    else assert(latches > 1 && ticks * 5 >= duration * 6);
}

static void checkDivide(ULONG version)
{
    typedef WK_U64 (*EXTENDED_DIVIDE)(WK_U64, ULONG, PULONG);
    typedef WK_U64 (*DIVIDE)(WK_U64, WK_U64, WK_U64 *);
    static ULONG rest32;
    static WK_U64 rest64;
    EXTENDED_DIVIDE extended = (EXTENDED_DIVIDE)lookup(version, "RtlExtendedLargeIntegerDivide");
    DIVIDE full = (DIVIDE)lookup(version, "RtlLargeIntegerDivide");

    assert(extended && full);
    assert(extended(UINT64_MAX, 2, &rest32) == UINT64_MAX / 2 && rest32 == 1);
    assert(extended(28, 4, NULL) == 7);
    assert(full(UINT64_MAX, UINT64_C(0x8000000000000000), &rest64) == 1 &&
           rest64 == UINT64_C(0x7fffffffffffffff));
    assert(full(29, 4, NULL) == 7);
    if (!setjmp(raised)) {
        extended(1, 0, &rest32);
        assert(0);
    }
    assert(raisedStatus == 0xc0000094 && rest32 == 1);
    raisedStatus = 0;
    if (!setjmp(raised)) {
        full(1, 0, &rest64);
        assert(0);
    }
    assert(raisedStatus == 0xc0000094 && rest64 == UINT64_C(0x7fffffffffffffff));
}

static void checkCallers(void)
{
    ULONG_PTR frames[6];
    ULONG_PTR low = (ULONG_PTR)frames, high = low + sizeof(frames);
    PVOID first, second;
    frames[0] = (ULONG_PTR)(frames + 2);
    frames[1] = 0x10;
    frames[2] = (ULONG_PTR)(frames + 4);
    frames[3] = 0x20;
    frames[4] = 0;
    frames[5] = 0x30;
    getCallerFrames(low, low, high, &first, &second);
    assert(first == (PVOID)(ULONG_PTR)0x20 && second == (PVOID)(ULONG_PTR)0x30);
    frames[2] = (ULONG_PTR)(frames + 5);
    getCallerFrames(low, low, high, &first, &second);
    assert(first == (PVOID)(ULONG_PTR)0x20 && !second);
    frames[0] = low;
    getCallerFrames(low, low, high, &first, &second);
    assert(!first && !second);
    getCallerFrames(1, 0, 0, NULL, &second);
    assert(!second);
}

#include <stdio.h>
#define CHECK_PORTABLE(c) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", #c); ++portableFailures; } } while (0)

int main(void)
{
    unsigned portableFailures = 0;
    checkCallers();
    assert(countPhysicalPages(0, 16, 16) == 9);
    assert(countPhysicalPages(0, 16, 5) == 5);
    assert(countPhysicalPages(16, 16, 16) == 0);
    assert(*(PVOID *)win95AddressLimit("MmHighestUserAddress") == (PVOID)(ULONG_PTR)0x7ffeffff);
    assert(*(ULONG *)win95AddressLimit("MmUserProbeAddress") == 0x7fff0000);
    assert(*(PVOID *)win95AddressLimit("MmSystemRangeStart") == (PVOID)(ULONG_PTR)0xc0000000);
    assert(!win95AddressLimit("KeNumberProcessors"));
    checkClocks(0x0400);
    checkClocks(0x0403);
    assert(lookup(0x0400, "MmAllocateContiguousMemorySpecifyCache"));
    assert(lookup(0x0400, "MmFreeContiguousMemorySpecifyCache"));
    assert(!lookup(0x0400, "MmIsNonPagedSystemAddressValid"));
    assert(lookup(0x0400, "MmProtectMdlSystemAddress") == (PVOID)fpStub);
    assert(lookup(0x0403, "MmProtectMdlSystemAddress") == (PVOID)fpStub);
    assert(!lookup(0x0403, "MmPageEntireDriver"));
    assert(lookup(0x040a, "MmPageEntireDriver") == (PVOID)fpStub);
    assert(!lookup(0x0403, "MmResetDriverPaging"));
    assert(lookup(0x040a, "MmResetDriverPaging") == (PVOID)fpStub);
    /* wdf01000.sys imports the section locks; resident images bind them on every 95 VMM. */
    assert(lookup(0x0400, "MmLockPagableDataSection") == (PVOID)fpStub);
    assert(lookup(0x0403, "MmLockPagableDataSection") == (PVOID)fpStub);
    assert(lookup(0x0403, "MmLockPagableSectionByHandle") == (PVOID)fpStub);
    assert(lookup(0x0403, "MmUnlockPagableImageSection") == (PVOID)fpStub);
    assert(lookup(0x0403, "KeGetRecommendedSharedDataAlignment") == (PVOID)WkVxd95SharedAlignment);
    assert(lookup(0x0400, "RtlGetCallersAddress") == (PVOID)WkVxd95GetCallersAddress);
    assert(!lookup(0x0400, "RtlAnsiStringToUnicodeString"));
    assert(lookup(0x040a, "RtlAnsiStringToUnicodeString") == (PVOID)fpStub);
    assert(lookup(0x0403, "RtlAddRange") == (PVOID)fpStub);
    assert(!lookup(0x040a, "RtlAddRange"));
    assert(lookup(0x0400, "RtlFindFirstRunClear") == (PVOID)firstRunClear95);
    assert(lookup(0x0403, "RtlFindFirstRunClear") == (PVOID)firstRunClear95);
    assert(lookup(0x0400, "RtlGetVersion") == (PVOID)fpStub);
    assert(lookup(0x0400, "RtlUpcaseUnicodeChar") == (PVOID)fpStub);
    assert(!lookup(0x0400, "RtlPrefixUnicodeString"));
    assert(!lookup(0x040a, "RtlUpcaseUnicodeChar"));
    assert(!lookup(0x0400, "ExSetTimerResolution"));
    assert(!lookup(0x0403, "ExSetTimerResolution"));
    assert(lookup(0x040a, "ExSetTimerResolution"));
    CHECK_PORTABLE(lookup(0x0400, "KeSetBasePriorityThread") == &basePriorityProvider);
    CHECK_PORTABLE(lookup(0x0403, "KeSetBasePriorityThread") == &basePriorityProvider);
    CHECK_PORTABLE(lookup(0x0400, "KeFlushQueuedDpcs") == (PVOID)Wk600FlushQueuedDpcs);
    CHECK_PORTABLE(lookup(0x0403, "KeFlushQueuedDpcs") == (PVOID)Wk600FlushQueuedDpcs);
    CHECK_PORTABLE(!WkLoaderLookup("hal.dll", "KeSetBasePriorityThread"));
    CHECK_PORTABLE(!WkLoaderLookup("hal.dll", "KeFlushQueuedDpcs"));
    CHECK_PORTABLE(!lookup(0x030a, "KeSetBasePriorityThread"));
    CHECK_PORTABLE(!lookup(0x040a, "KeFlushQueuedDpcs"));
    CHECK_PORTABLE(lookup(0x0400, "vDbgPrintEx") == (PVOID)fpStub);
    CHECK_PORTABLE(lookup(0x0403, "vDbgPrintEx") == (PVOID)fpStub);
    CHECK_PORTABLE(!lookup(0x040a, "vDbgPrintEx"));
    CHECK_PORTABLE(!WkLoaderLookup("hal.dll", "vDbgPrintEx"));
    CHECK_PORTABLE(lookup(0x0400, "ExIsProcessorFeaturePresent") == (PVOID)fpStub);
    CHECK_PORTABLE(lookup(0x0403, "ExIsProcessorFeaturePresent") == (PVOID)fpStub);
    CHECK_PORTABLE(lookup(0x0400, "ExUuidCreate") == (PVOID)WkVxd95UuidCreate);
    CHECK_PORTABLE(lookup(0x0403, "ExUuidCreate") == (PVOID)WkVxd95UuidCreate);
    assert(lookup(0x0400, "IoGetDeviceToVerify") == (PVOID)fpStub);
    assert(lookup(0x0403, "IoSetThreadHardErrorMode") == (PVOID)fpStub);
    assert(lookup(0x0403, "IoSetHardErrorOrVerifyDevice") == (PVOID)fpStub);
    assert(!WkLoaderLookup("hal.dll", "IoSetThreadHardErrorMode"));
    assert(!lookup(0x030a, "IoGetDeviceToVerify"));
    assert(!lookup(0x040a, "IoSetThreadHardErrorMode"));
    assert(!lookup(0x0403, "IoSetDeviceToVerify"));
    optedIn = 1;
    assert(lookup(0x0403, "IoGetDeviceToVerify") == (PVOID)fpStub);
    assert(!lookup(0x0403, "IoSetDeviceToVerify"));
    assert(lookup(0x0400, "MmIsNonPagedSystemAddressValid"));
    assert(lookup(0x0400, "RtlGetVersion") == (PVOID)profileVersionStub);
    assert(lookup(0x0403, "RtlGetVersion") == (PVOID)profileVersionStub);
    assert(!lookup(0x040a, "RtlGetVersion"));
    assert(lookup(0x0400, "PsGetVersion") == (PVOID)profileVersionStub);
    assert(!lookup(0x0400, "RtlRandomEx"));
    assert(!lookup(0x0400, "MmBadPointer"));
    assert(!lookup(0x0400, "IoUnregisterPlugPlayNotificationEx"));
    assert(!lookup(0x0403, "ObDereferenceObjectDeferDelete"));
    modeledLevel = WK_WDM_IMPLEMENTED_600;
    assert(lookup(0x0400, "RtlRandomEx") == (PVOID)WkVxd95RandomEx);
    assert(lookup(0x0403, "RtlRandomEx") == (PVOID)WkVxd95RandomEx);
    assert(lookup(0x0400, "MmBadPointer") == WkVxd95BadPointerAddress());
    assert(lookup(0x0400, "IoUnregisterPlugPlayNotificationEx") ==
        (PVOID)WkVxdUnregisterPlugPlayNotificationEx);
    assert(lookup(0x0403, "ObDereferenceObjectDeferDelete") ==
        (PVOID)WkVxdDereferenceObjectDeferDelete);
    assert(lookup(0x0400, "RtlGetVersion") == (PVOID)profileVersionStub);
    assert(lookup(0x0400, "RtlAddRange") == (PVOID)profileRangeStub);
    assert(lookup(0x0403, "RtlAddRange") == (PVOID)profileRangeStub);
    assert(!lookup(0x040a, "RtlAddRange"));
    checkBugCheckReasons(0x0400);
    checkBugCheckReasons(0x0403);
    checkDeviceControl(0x0400);
    checkDeviceControl(0x0403);
    modeledLevel = 0;
    /* RtlCaptureStackBackTrace only with KMDF on, which only Windows 95's
     * start turns on (test_kmdf_start). */
    assert(!lookup(0x0400, "RtlCaptureStackBackTrace"));
    kmdfEnabled = TRUE;
    assert(lookup(0x0400, "RtlCaptureStackBackTrace") == (PVOID)WkVxd95CaptureStackBackTrace);
    assert(lookup(0x0403, "RtlCaptureStackBackTrace") == (PVOID)WkVxd95CaptureStackBackTrace);
    kmdfEnabled = FALSE;
    assert(!lookup(0x0403, "RtlCaptureStackBackTrace"));
    assert(lookup(0x0403, "RtlPrefixUnicodeString") == (PVOID)fpStub);
    CHECK_PORTABLE(lookup(0x0403, "ExIsProcessorFeaturePresent"));
    assert(lookup(0x0400, "ExSetTimerResolution"));
    assert(lookup(0x0403, "ExSetTimerResolution"));
    static const ULONG versions[] = { 0x0400, 0x0403 };
    for (unsigned i = 0; i < sizeof(versions) / sizeof(versions[0]); ++i) {
        ULONG version = versions[i];
        checkDelay(version, 0, 0, 1, 65536, 0, 0);
        checkDelay(version, 1, 65534, 1, 65536, 0, 0);
        checkDelay(version, 32, 80, 1, 83, 0, 1);
        stale = 60000;
        checkDelay(version, 32, 10, 1, 83, 0, 0);
        checkDelay(version, 95, 40, 2, 83, 1, 0);
        checkDelay(version, 250, 82, 11, 83, 1, 1);
        WkSehBlock = NULL;
        WkSehSelector = 0;
        assert(!lookup(version, "ExRaiseStatus"));
        assert(!lookup(version, "RtlExtendedLargeIntegerDivide"));
        assert(!lookup(version, "RtlLargeIntegerDivide"));
        assert(!lookup(version, "RtlAssert"));
        WkSehBlock = &WkSehSelector;
        assert(!lookup(version, "ExRaiseStatus"));
        WkSehSelector = 1;
        checkDivide(version);
        assert(lookup(version, "ExRaiseStatus") == (PVOID)WkExRaiseStatus);
        assert(!lookup(version, "KeSaveFloatingPointState"));
        assert(!lookup(version, "KeRestoreFloatingPointState"));
    }
    stuck = 1;
    masked = fallbackMask = 0;
    latches = 0;
    win95StallExecutionProcessor(97);
    assert(!masked && latches >= 1000 * 32 && fallbackReads == 97);
    masked = fallbackMask = 1;
    latches = fallbackReads = 0;
    win95StallExecutionProcessor(1);
    assert(masked && fallbackReads == 1);
    assert(lookup(0x030a, "KeStallExecutionProcessor") == (PVOID)keStallExecutionProcessor);

    assert(lookup(0x0409, "KeStallExecutionProcessor") == (PVOID)win95StallExecutionProcessor);
    assert(lookup(0x040a, "KeStallExecutionProcessor") == (PVOID)keStallExecutionProcessor);
    WkSehBlock = NULL;
    assert(lookup(0x030a, "ExRaiseStatus") == (PVOID)WkExRaiseStatus);
    assert(!WkVxdXpRaiseLookup("ExRaiseAccessViolation", same));
    assert(!WkVxdXpRaiseLookup("ExRaiseDatatypeMisalignment", same));
    WkSehBlock = &WkSehSelector;
    assert(WkVxdXpRaiseLookup("ExRaiseAccessViolation", same) == (PVOID)WkExRaiseAccessViolation);
    assert(WkVxdXpRaiseLookup("ExRaiseDatatypeMisalignment", same) == (PVOID)WkExRaiseDatatypeMisalignment);

    assert(lookup(0x040a, "RtlAssert") == (PVOID)fpStub);
    assert(lookup(0x030a, "KeSaveFloatingPointState") == (PVOID)fpStub);
    assert(lookup(0x030a, "KeRestoreFloatingPointState") == (PVOID)fpStub);
    return portableFailures != 0;
}
"""
    with tempfile.TemporaryDirectory() as directory:
        fixture = Path(directory) / "vmm_95ke.c"
        executable = fixture.with_suffix(".exe")
        fixture.write_text(source, encoding="ascii")
        subprocess.run([*CC, *FLAGS, "-I" + str(SRC / "kernel"), str(fixture),
                        str(SRC / "host/hmathc.c"), "-o", str(executable)], check=True, capture_output=True)
        subprocess.run([str(executable)], cwd=directory, check=True, timeout=5, capture_output=True)


def test_kmdf_start():
    """KMDF startup on every Windows 95 VMM (record 0084 with record 0094's predicate)."""
    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    plat = (SRC / "kernel/vxd_plat31.c").read_text(encoding="ascii")
    start = loader.index("static char kmdfFolder[")
    end = loader.index("    kmdfEnabled = TRUE;\n}\n", start) + len("    kmdfEnabled = TRUE;\n}\n")
    kmdf_start = loader[start:end]
    start = plat.index("BOOLEAN WkPlat31IsWindows95(VOID)")
    predicate = plat[start:plat.index("\n}\n", start) + 3]
    source = r"""
#include <assert.h>
#include <stdint.h>
typedef void VOID;
typedef void *PVOID;
typedef uint32_t ULONG;
typedef unsigned char BOOLEAN;
#define FALSE 0
#define TRUE 1
#define WK_CDECL
#define WK_LIB_PATH_CHARS 260
#define WK_OBJECT_DEVICE 1
static ULONG modeledVersion;
static int marker, folderCalls, ownFolderCalls, ownFolderFits = 1, routeReads;
static ULONG WkPlat31VmmVersion(VOID) { return modeledVersion; }
static BOOLEAN WkPlat31IsWindows95(VOID) __attribute__((unused));
/* Record 0123: the route read once, the own build's folder. */
enum { WK_KMDF_ROUTE_OFF, WK_KMDF_ROUTE_MICROSOFT, WK_KMDF_ROUTE_OWN };
typedef struct { char Build[33]; } WK_KMDF_OWN;
static int kmdfRoute = 77;
static WK_KMDF_OWN kmdfOwn;
static int WkLibKmdfRoute(WK_KMDF_OWN *own)
{
    ++routeReads;
    own->Build[0] = marker == WK_KMDF_ROUTE_OWN ? 'B' : 0;
    own->Build[1] = 0;
    return marker;
}
static int WkLibKmdfOwnFolder(char *out, const char *kit, const char *build)
{
    (void)kit;
    ++ownFolderCalls;
    assert(build == kmdfOwn.Build && build[0] == 'B');
    out[0] = 'O';
    out[1] = 0;
    return ownFolderFits;
}
static void WkLibKmdfLog(const char *what, const char *value) { (void)what; (void)value; }
static const char *folder(void) { return "C:/WINDOWS/SYSTEM"; }
static int WkLibKmdfFolder(char *out, const char *kit)
{
    (void)kit;
    ++folderCalls;
    out[0] = 'C';
    out[1] = 0;
    return 1;
}
static ULONG WkVmmTestDebugInstalled(VOID) { return 1; }
static BOOLEAN kmdfEnabled = TRUE;
static BOOLEAN WkKmdfDebuggerEnabled;
static PVOID WkKmdfDeviceObjectType;
static """ + predicate + kmdf_start + r"""
static void start(ULONG version, int route, BOOLEAN expected)
{
    BOOLEAN windows95 = version >= 0x0400 && version < 0x040a;
    modeledVersion = version;
    marker = route;
    folderCalls = ownFolderCalls = routeReads = 0;
    kmdfRoute = 77;
    WkKmdfDeviceObjectType = 0;
    WkKmdfDebuggerEnabled = FALSE;
    kmdfEnabled = !expected;
    WkVxdKmdfStart();
    assert(kmdfEnabled == expected);
    assert((WkKmdfDeviceObjectType != 0) == expected);
    assert(WkKmdfDebuggerEnabled == expected);
    assert(routeReads == (windows95 ? 1 : 0));
    assert(folderCalls == (windows95 && route == WK_KMDF_ROUTE_MICROSOFT ? 1 : 0));
    assert(ownFolderCalls == (windows95 && route == WK_KMDF_ROUTE_OWN ? 1 : 0));
    assert(kmdfRoute == (expected ? route : WK_KMDF_ROUTE_OFF));
}

int main(void)
{
    start(0x0400, WK_KMDF_ROUTE_MICROSOFT, TRUE);
    start(0x0403, WK_KMDF_ROUTE_MICROSOFT, TRUE);   /* OSR2.1 with Setup's Versions\1 marker */
    start(0x0403, WK_KMDF_ROUTE_OFF, FALSE);        /* OSR2.1 without it */
    start(0x0409, WK_KMDF_ROUTE_MICROSOFT, TRUE);
    start(0x0400, WK_KMDF_ROUTE_OWN, TRUE);         /* record 0123: the own route */
    start(0x0403, WK_KMDF_ROUTE_OWN, TRUE);
    ownFolderFits = 0;
    start(0x0403, WK_KMDF_ROUTE_OWN, FALSE);        /* the build's folder does not fit: off */
    ownFolderFits = 1;
    start(0x040a, WK_KMDF_ROUTE_MICROSOFT, FALSE);  /* Windows 98 */
    start(0x040a, WK_KMDF_ROUTE_OWN, FALSE);
    start(0x030a, WK_KMDF_ROUTE_MICROSOFT, FALSE);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as directory:
        fixture = Path(directory) / "vmm_kmdf_start.c"
        executable = fixture.with_suffix(".exe")
        fixture.write_text(source, encoding="ascii")
        subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True, timeout=5)


def test_dispatcher_snapshot():
    sched = (SRC / "kernel/vxd_sched.c").read_text(encoding="ascii")
    start = sched.index("static WK_THREAD *dispatcherThread(VOID)")
    end = sched.index("\n}", start) + 2
    source = r"""
#include <assert.h>
#include <stddef.h>
#define VOID void
typedef struct { int id; } WK_THREAD;
static WK_THREAD active = {1}, other = {2}, *current = &active;
static unsigned nativeThread = 4, passThread = 4;
static int win95(void) { return 1; }
static unsigned WkPlatCurrentThread(void)
{
    current = &other; /* The VMM let another gateway run during the query. */
    return nativeThread;
}
""" + sched[start:end] + r"""
int main(void)
{
    assert(dispatcherThread() == &active && current == &other);
    nativeThread = 5;
    assert(dispatcherThread() == NULL);
    return 0;
}
"""
    with tempfile.TemporaryDirectory() as directory:
        fixture = Path(directory) / "dispatcher_snapshot.c"
        executable = fixture.with_suffix(".exe")
        fixture.write_text(source, encoding="ascii")
        subprocess.run([*CC, *FLAGS, str(fixture), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True, timeout=5)


if __name__ == "__main__":
    test_dispatcher_snapshot()
    try:
        selftest()
    except subprocess.CalledProcessError as error:
        if error.stderr:
            print(error.stderr.decode("ascii", errors="replace"), end="")
        raise
    test_sharers()
    test_kmdf_start()
    approx = SRC / "build/vmm_approx_test"
    if approx.exists():
        for case in ("486", "p5", "mmx", "overdrive", "myb2"):
            subprocess.run([str(approx), case], check=True, timeout=5)
    print("vmm_95ke_test: PIT stall, Windows 95 bindings, KMDF startup and resource sharer accounting checked")
