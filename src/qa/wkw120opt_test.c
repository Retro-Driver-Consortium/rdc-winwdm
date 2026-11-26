/* Host test of WKW120.SYS's approximations under the option (design record
 * 0042, sections 4.4 and 4.8; src/kernel/wkw120opt.c) over a fake system:
 * each approximation's answer and its calls of the system's names, the
 * limits section 4.4 states shown where a test can show them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "wdmrtl.h"
#include "wkw120opt.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------------ */
/* The fake system                                                     */
/* ------------------------------------------------------------------ */

PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    (void)type;
    (void)tag;
    return calloc(1, bytes ? bytes : 1);
}
VOID ExFreePool(PVOID block) { free(block); }

static int logged;
ULONG DbgPrint(PCSTR format, ...) { (void)format; ++logged; return 0; }

static KIRQL irql;
KIRQL KeGetCurrentIrql(void) { return irql; }
static int lockHeld;
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    (void)lock;
    CHECK(!lockHeld);
    lockHeld = 1;
    irql = DISPATCH_LEVEL;
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL to)
{
    (void)lock;
    CHECK(lockHeld);
    lockHeld = 0;
    irql = to;
}

static PKTHREAD currentThread = (PKTHREAD)0x1000;
PKTHREAD KeGetCurrentThread(void) { return currentThread; }

/* A resource of the system's: its shared owners and whether an exclusive
 * owner waits. A shared acquire waits behind the waiter, as the system's
 * ExAcquireResourceSharedLite does, so with Wait FALSE it answers FALSE. */
static ERESOURCE resource;
static int exclusiveWaiting, sharedCalls, sharedWaits, releases;
static char calls[16];
static int ncalls;
BOOLEAN ExAcquireResourceSharedLite(PERESOURCE r, BOOLEAN wait)
{
    CHECK(r == &resource);
    ++sharedCalls;
    if (ncalls < 15) calls[ncalls++] = wait ? 'S' : 's';
    if (exclusiveWaiting) {
        if (!wait) return FALSE;
        ++sharedWaits;                  /* would wait behind the exclusive waiter */
    }
    ++r->ActiveCount;
    return TRUE;
}
VOID ExReleaseResourceLite(PERESOURCE r)
{
    CHECK(r == &resource);
    ++releases;
    if (ncalls < 15) calls[ncalls++] = 'R';
    --r->ActiveCount;
}

static ULONG eventType;
static LONG eventState = -1;
VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    eventType = type;
    eventState = state;
    event->Header.SignalState = state;
}

/* The time zone's value as the registry holds it. */
static int biasPresent;
static ULONG biasType = 4;
static ULONG biasLength = 4;
static LONG biasMinutes;
static int registryReads;
static NTSTATUS registryStatus = STATUS_SUCCESS;
static const WCHAR wantPath[] = { 'T', 'i', 'm', 'e', 'Z', 'o', 'n', 'e', 'I', 'n', 'f', 'o', 'r', 'm',
    'a', 't', 'i', 'o', 'n', 0 };
static const WCHAR wantName[] = { 'A', 'c', 't', 'i', 'v', 'e', 'T', 'i', 'm', 'e', 'B', 'i', 'a', 's', 0 };
static int wideEq(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
NTSTATUS RtlQueryRegistryValues(ULONG relative, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment)
{
    (void)environment;
    ++registryReads;
    CHECK(relative == RTL_REGISTRY_CONTROL);
    CHECK(wideEq(path, wantPath));
    CHECK(table[0].QueryRoutine && wideEq(table[0].Name, wantName));
    CHECK(table[1].QueryRoutine == NULL && table[1].Name == NULL);
    if (!NT_SUCCESS(registryStatus)) return registryStatus;
    if (biasPresent)
        table[0].QueryRoutine(table[0].Name, biasType, &biasMinutes, biasLength, context, table[0].EntryContext);
    return STATUS_SUCCESS;
}

/* The interrupt flag, bit 9 of the flags as EFLAGS has it. */
static int interruptsOn = 1, enables;
unsigned long WkW120HostSaveDisable(void)
{
    unsigned long flags = interruptsOn ? 0x202 : 0x002;
    interruptsOn = 0;
    return flags;
}
void WkW120HostEnable(void) { interruptsOn = 1; ++enables; }

/* The system's map, which may fail, and its unmap. */
static PVOID mapAnswer = (PVOID)0x50000;
static CSHORT mapFlagsSeen;
static int maps, unmaps;
static PVOID unmappedBase;
static PMDL unmappedMdl;
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    CHECK(mode == KernelMode);
    CHECK(!lockHeld);                   /* the system is called with no lock held */
    mapFlagsSeen = mdl->MdlFlags;
    ++maps;
    return mapAnswer;
}
VOID MmUnmapLockedPages(PVOID base, PMDL mdl)
{
    CHECK(!lockHeld);
    ++unmaps;
    unmappedBase = base;
    unmappedMdl = mdl;
}

/* ------------------------------------------------------------------ */
/* The forms, by name                                                  */
/* ------------------------------------------------------------------ */

static PVOID form(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkW120ApproxForms; e->Name; ++e)
        if (!strcmp(e->Name, name))
            return e->Address;
    printf("FAIL: no approximation %s\n", name);
    ++failures;
    exit(1);
}

/* ------------------------------------------------------------------ */
/* The checks                                                          */
/* ------------------------------------------------------------------ */

/* Every name of record 0042, section 4.4, in the table once, in order. */
static void table(void)
{
    const WK_RTL_EXPORT *e;
    int n = 0;
    for (e = WkW120ApproxForms; e->Name; ++e, ++n) {
        CHECK(e->Address != NULL);
        if (e[1].Name)
            CHECK(strcmp(e->Name, e[1].Name) < 0);
    }
    CHECK(n == 55);
}

static void resources(void)
{
    BOOLEAN (*starve)(PERESOURCE, BOOLEAN) = form("ExAcquireSharedStarveExclusive");
    BOOLEAN (*waitExcl)(PERESOURCE, BOOLEAN) = form("ExAcquireSharedWaitForExclusive");
    VOID (*releaseFor)(PERESOURCE, ERESOURCE_THREAD) = form("ExReleaseResourceForThreadLite");
    VOID (*setOwner)(PERESOURCE, PVOID) = form("ExSetResourceOwnerPointer");
    VOID (*convert)(PERESOURCE) = form("ExConvertExclusiveToSharedLite");
    /* No waiter: shared at once, either form. */
    exclusiveWaiting = 0;
    CHECK(starve(&resource, TRUE) == TRUE && resource.ActiveCount == 1);
    CHECK(waitExcl(&resource, FALSE) == TRUE && resource.ActiveCount == 2);
    /* An exclusive waiter: Wait FALSE answers FALSE at once; Wait TRUE
     * waits behind it, the starve form's stated limit (the contract would
     * admit it past the waiter). */
    exclusiveWaiting = 1;
    sharedWaits = 0;
    CHECK(starve(&resource, FALSE) == FALSE);
    CHECK(starve(&resource, TRUE) == TRUE && sharedWaits == 1);
    /* A recursive shared acquisition admitted by the system's shared
     * acquire past the waiter is the wait form's stated limit: it is the
     * system's call, unchanged. */
    CHECK(waitExcl(&resource, TRUE) == TRUE && sharedWaits == 2);
    exclusiveWaiting = 0;
    /* A release for the current thread is the system's release; for another
     * thread it is logged and released as the current one's. */
    logged = releases = 0;
    releaseFor(&resource, (ERESOURCE_THREAD)currentThread);
    CHECK(releases == 1 && logged == 0);
    releaseFor(&resource, (ERESOURCE_THREAD)0x2000);
    CHECK(releases == 2 && logged == 1);
    /* The owner pointer changes nothing. */
    {
        LONG before = resource.ActiveCount;
        releases = sharedCalls = 0;
        setOwner(&resource, (PVOID)0x3003);
        CHECK(resource.ActiveCount == before && releases == 0 && sharedCalls == 0);
    }
    /* The conversion: a release, then a shared acquire that waits. */
    ncalls = 0;
    convert(&resource);
    CHECK(ncalls == 2 && calls[0] == 'R' && calls[1] == 'S');
}

static void time98(void)
{
    VOID (*toLocal)(PLARGE_INTEGER, PLARGE_INTEGER) = form("ExSystemTimeToLocalTime");
    VOID (*toSystem)(PLARGE_INTEGER, PLARGE_INTEGER) = form("ExLocalTimeToSystemTime");
    LARGE_INTEGER system, local, back;
    int reads;
    /* A positive bias (west of UTC): local = UTC - bias. */
    biasPresent = 1;
    biasType = 4;
    biasLength = 4;
    biasMinutes = 300;
    registryReads = 0;
    WkW120OptInitialize(TRUE, 1);
    CHECK(registryReads == 1);
    CHECK(WkW120OptBias() == 300LL * 600000000LL);
    system.QuadPart = 1000000000000LL;
    reads = registryReads;
    toLocal(&system, &local);
    CHECK(local.QuadPart == 1000000000000LL - 300LL * 600000000LL);
    toSystem(&local, &back);
    CHECK(back.QuadPart == system.QuadPart);
    CHECK(registryReads == reads);      /* the conversions read no registry */
    /* A negative bias (east of UTC). */
    biasMinutes = -540;
    WkW120OptInitialize(TRUE, 1);
    toLocal(&system, &local);
    CHECK(local.QuadPart == 1000000000000LL + 540LL * 600000000LL);
    toSystem(&local, &back);
    CHECK(back.QuadPart == system.QuadPart);
    /* Missing, of another type, of another length, or the read failing:
     * a bias of 0, logged. */
    biasPresent = 0;
    logged = 0;
    WkW120OptInitialize(TRUE, 1);
    CHECK(WkW120OptBias() == 0 && logged == 1);
    toLocal(&system, &local);
    CHECK(local.QuadPart == system.QuadPart);
    biasPresent = 1;
    biasType = 3;                       /* REG_BINARY */
    WkW120OptInitialize(TRUE, 1);
    CHECK(WkW120OptBias() == 0 && logged == 2);
    biasType = 4;
    biasLength = 8;
    WkW120OptInitialize(TRUE, 1);
    CHECK(WkW120OptBias() == 0 && logged == 3);
    biasLength = 4;
    registryStatus = STATUS_UNSUCCESSFUL;
    WkW120OptInitialize(TRUE, 1);
    CHECK(WkW120OptBias() == 0 && logged == 4);
    registryStatus = STATUS_SUCCESS;
    /* Without the option, or on 2000, nothing is read. */
    registryReads = 0;
    WkW120OptInitialize(TRUE, 0);
    WkW120OptInitialize(FALSE, 1);
    CHECK(registryReads == 0 && WkW120OptBias() == 0);
}

static void stacks(void)
{
    VOID (*limits)(PULONG_PTR, PULONG_PTR) = form("IoGetStackLimits");
    PVOID (*initial)(VOID) = form("IoGetInitialStack");
    ULONG_PTR low, high, here = (ULONG_PTR)&low;
    static const ULONG_PTR sps[] = { 0x12345, 0x13000, 0x13fff, 0x14000, 0x14001, 0xfff };
    unsigned i;
    for (i = 0; i < sizeof(sps) / sizeof(sps[0]); ++i) {
        WkW120OptStackPage(sps[i], &low, &high);
        CHECK(low == (sps[i] & ~(ULONG_PTR)0xfff) && high == low + 0x1000);
        CHECK(low <= sps[i] && sps[i] < high);
    }
    /* Across a boundary the page changes, as IoGetInitialStack does. */
    WkW120OptStackPage(0x13fff, &low, &high);
    CHECK(high == 0x14000);
    WkW120OptStackPage(0x14000, &low, &high);
    CHECK(low == 0x14000 && high == 0x15000);
    /* The live forms: the page of the caller's own frame, give or take the
     * call's own frame on a neighbouring page. */
    limits(&low, &high);
    CHECK(high - low == 0x1000 && (low & 0xfff) == 0);
    CHECK(here >= low - 0x2000 && here < high + 0x2000);
    CHECK(((ULONG_PTR)initial() & 0xfff) == 0);
}

static void threads(void)
{
    BOOLEAN (*apcs)(VOID) = form("KeAreApcsDisabled");
    VOID (*enter)(VOID) = form("KeEnterCriticalRegion");
    VOID (*leave)(VOID) = form("KeLeaveCriticalRegion");
    KPRIORITY (*priority)(PVOID) = form("KeQueryPriorityThread");
    ULONG (*runtime)(PVOID, PULONG) = form("KeQueryRuntimeThread");
    ULONG user = 77;
    irql = PASSIVE_LEVEL;
    CHECK(apcs() == FALSE);
    irql = APC_LEVEL;
    CHECK(apcs() == TRUE);
    irql = DISPATCH_LEVEL;
    CHECK(apcs() == TRUE);
    irql = PASSIVE_LEVEL;
    /* The region excludes nothing: inside it APCs still read enabled. */
    enter();
    CHECK(apcs() == FALSE);
    leave();
    CHECK(priority((PVOID)0x1000) == 8 && priority(NULL) == 8);
    irql = DISPATCH_LEVEL;
    CHECK(priority((PVOID)0x2000) == 8);
    irql = PASSIVE_LEVEL;
    CHECK(runtime((PVOID)0x1000, &user) == 0 && user == 0);
}

static void interruptLock(void)
{
    KIRQL (*acquire)(PVOID) = form("KeAcquireInterruptSpinLock");
    VOID (*release)(PVOID, KIRQL) = form("KeReleaseInterruptSpinLock");
    KIRQL outer, inner;
    /* The token's IRQL bits and the flag's bit. */
    CHECK(WkW120OptIntToken(2, 0x202) == 0x82);
    CHECK(WkW120OptIntToken(31, 0x002) == 31);
    CHECK(WkW120OptIntToken(0, 0x200) == 0x80);
    /* Nested acquisitions released in order: masked throughout, unmasked
     * by the outer release alone; no IRQL raised. */
    interruptsOn = 1;
    enables = 0;
    irql = DISPATCH_LEVEL;
    outer = acquire((PVOID)0x10);
    CHECK(!interruptsOn && (outer & 0x7f) == DISPATCH_LEVEL && (outer & 0x80));
    CHECK(irql == DISPATCH_LEVEL);
    inner = acquire((PVOID)0x20);
    CHECK(!interruptsOn && !(inner & 0x80));
    release((PVOID)0x20, inner);
    CHECK(!interruptsOn && enables == 0);
    release((PVOID)0x10, outer);
    CHECK(interruptsOn && enables == 1);
    /* Entered with interrupts already masked: masked after the release. */
    interruptsOn = 0;
    outer = acquire((PVOID)0x10);
    release((PVOID)0x10, outer);
    CHECK(!interruptsOn && enables == 1);
    interruptsOn = 1;
    irql = PASSIVE_LEVEL;
}

static void constants(void)
{
    VOID (*attributes)(PDEVICE_OBJECT, BOOLEAN, BOOLEAN) = form("IoSetStartIoAttributes");
    VOID (*freeEntry)(PVOID) = form("IoFreeErrorLogEntry");
    VOID (*eject)(PDEVICE_OBJECT) = form("IoRequestDeviceEject");
    PVOID (*registerState)(PVOID, ULONG) = form("PoRegisterSystemState");
    VOID (*unregisterState)(PVOID) = form("PoUnregisterSystemState");
    VOID (*setState)(ULONG) = form("PoSetSystemState");
    NTSTATUS (*shutdown)(PVOID *) = form("PoRequestShutdownEvent");
    BOOLEAN (*bugRegister)(PVOID, PVOID, PVOID, ULONG, PUCHAR) = form("KeRegisterBugCheckCallback");
    BOOLEAN (*bugDeregister)(PVOID) = form("KeDeregisterBugCheckCallback");
    NTSTATUS (*flush)(HANDLE) = form("ZwFlushKey");
    NTSTATUS (*openLink)(PHANDLE, ACCESS_MASK, PVOID) = form("ZwOpenSymbolicLinkObject");
    NTSTATUS (*queryLink)(HANDLE, PVOID, PULONG) = form("ZwQuerySymbolicLinkObject");
    NTSTATUS (*setFile)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG) = form("ZwSetInformationFile");
    NTSTATUS (*getSecurity)(PVOID, PVOID *, PBOOLEAN) = form("ObGetObjectSecurity");
    VOID (*releaseSecurity)(PVOID, BOOLEAN) = form("ObReleaseObjectSecurity");
    NTSTATUS (*protect)(PMDL, ULONG) = form("MmProtectMdlSystemAddress");
    PVOID handle, event = NULL, descriptor = (PVOID)1;
    HANDLE link = (HANDLE)1;
    BOOLEAN allocated = TRUE;
    MDL mdl;
    unsigned char packet[64];
    memset(packet, 0x5a, sizeof(packet));
    attributes(NULL, TRUE, TRUE);
    freeEntry(packet);
    CHECK(packet[0] == 0x5a);           /* the packet left as it was */
    logged = 0;
    eject(NULL);
    CHECK(logged == 1);
    handle = registerState(NULL, 1);
    CHECK(handle != NULL && registerState(handle, 2) == handle);
    unregisterState(handle);
    setState(4);
    /* The shutdown event: notification, never set. */
    WkW120OptInitialize(FALSE, 0);
    CHECK(eventType == NotificationEvent && eventState == FALSE);
    CHECK(shutdown(&event) == STATUS_SUCCESS && event != NULL);
    CHECK(((PKEVENT)event)->Header.SignalState == 0);
    CHECK(shutdown(NULL) == STATUS_INVALID_PARAMETER);
    CHECK(bugRegister((PVOID)1, (PVOID)2, NULL, 0, (PUCHAR)"x") == TRUE);
    CHECK(bugDeregister((PVOID)1) == TRUE);
    CHECK(flush((HANDLE)5) == STATUS_SUCCESS);
    CHECK(openLink(&link, 0, NULL) == (NTSTATUS)0xc0000034L && link == NULL);
    CHECK(queryLink((HANDLE)5, NULL, NULL) == STATUS_INVALID_HANDLE);
    CHECK(setFile((HANDLE)5, NULL, NULL, 0, 4) == STATUS_NOT_SUPPORTED);
    CHECK(getSecurity((PVOID)7, &descriptor, &allocated) == STATUS_SUCCESS);
    CHECK(descriptor == NULL && allocated == FALSE);
    releaseSecurity(NULL, FALSE);
    memset(&mdl, 0, sizeof(mdl));
    CHECK(protect(&mdl, 2) == STATUS_SUCCESS && mdl.MdlFlags == 0);
}

static void registryCallbacks(void)
{
    NTSTATUS (*reg)(PVOID, PVOID, PLARGE_INTEGER) = form("CmRegisterCallback");
    NTSTATUS (*unreg)(LARGE_INTEGER) = form("CmUnRegisterCallback");
    LARGE_INTEGER a, b, never;
    CHECK(reg((PVOID)0x10, NULL, &a) == STATUS_SUCCESS);
    CHECK(reg((PVOID)0x10, NULL, &b) == STATUS_SUCCESS);
    CHECK(a.QuadPart != b.QuadPart && a.QuadPart > 0);
    CHECK(reg(NULL, NULL, &a) == STATUS_INVALID_PARAMETER);
    CHECK(reg((PVOID)0x10, NULL, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(unreg(a) == STATUS_SUCCESS && unreg(b) == STATUS_SUCCESS);
    never.QuadPart = 0;
    CHECK(unreg(never) == STATUS_INVALID_PARAMETER);
    never.QuadPart = b.QuadPart + 100;
    CHECK(unreg(never) == STATUS_INVALID_PARAMETER);
}

/* An MDL with its frame array after it. */
typedef struct { MDL Mdl; PFN_NUMBER Frames[8]; } FAKE_MDL;
static void fakeMdl(FAKE_MDL *m, ULONG offset, ULONG count, CSHORT flags)
{
    ULONG i;
    memset(m, 0, sizeof(*m));
    m->Mdl.StartVa = (PVOID)0x100000;
    m->Mdl.ByteOffset = offset;
    m->Mdl.ByteCount = count;
    m->Mdl.MdlFlags = flags;
    m->Mdl.MappedSystemVa = (PVOID)(uintptr_t)(0x900000 + offset);
    for (i = 0; i < 8; ++i) m->Frames[i] = 0x40 + i;
}

static void advance(void)
{
    NTSTATUS (*adv)(PMDL, ULONG) = form("MmAdvanceMdl");
    FAKE_MDL m, before;
    /* An advance within the first page. */
    fakeMdl(&m, 0x100, 0x3000, MDL_PAGES_LOCKED);
    CHECK(adv(&m.Mdl, 0x200) == STATUS_SUCCESS);
    CHECK(m.Mdl.StartVa == (PVOID)0x100000 && m.Mdl.ByteOffset == 0x300 && m.Mdl.ByteCount == 0x2e00);
    CHECK(m.Frames[0] == 0x40);
    /* Repeated advances across pages: the frames passed drop out, the pages
     * left begin with the right one. */
    CHECK(adv(&m.Mdl, 0xe00) == STATUS_SUCCESS);
    CHECK(m.Mdl.StartVa == (PVOID)0x101000 && m.Mdl.ByteOffset == 0x100 && m.Mdl.ByteCount == 0x2000);
    CHECK(m.Frames[0] == 0x41 && m.Frames[1] == 0x42 && m.Frames[2] == 0x43);
    CHECK(adv(&m.Mdl, 0x1000) == STATUS_SUCCESS);
    CHECK(m.Mdl.StartVa == (PVOID)0x102000 && m.Mdl.ByteOffset == 0x100 && m.Mdl.ByteCount == 0x1000);
    CHECK(m.Frames[0] == 0x42 && m.Frames[1] == 0x43);
    /* What the system's unlock is left: the span's pages from its first
     * frame on, the two passed staying locked. */
    CHECK(((m.Mdl.ByteOffset + m.Mdl.ByteCount + 0xfff) >> 12) == 2);
    /* To the end; past it refused, the MDL unchanged. */
    CHECK(adv(&m.Mdl, 0x1000) == STATUS_SUCCESS && m.Mdl.ByteCount == 0);
    before = m;
    CHECK(adv(&m.Mdl, 1) == (NTSTATUS)0xc00000f0L);
    CHECK(!memcmp(&before, &m, sizeof(m)));
    /* A mapped MDL, and a partial one whose parent is mapped: refused,
     * unchanged, logged. */
    fakeMdl(&m, 0x100, 0x3000, MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA);
    before = m;
    logged = 0;
    CHECK(adv(&m.Mdl, 0x200) == STATUS_NOT_SUPPORTED);
    CHECK(!memcmp(&before, &m, sizeof(m)) && logged == 1);
    fakeMdl(&m, 0x100, 0x3000, MDL_PARTIAL | MDL_PARENT_MAPPED_SYSTEM_VA);
    before = m;
    CHECK(adv(&m.Mdl, 0x200) == STATUS_NOT_SUPPORTED);
    CHECK(!memcmp(&before, &m, sizeof(m)));
    /* Nonpaged pool: its system address moves with the span. */
    fakeMdl(&m, 0x100, 0x3000, MDL_SOURCE_IS_NONPAGED_POOL);
    CHECK(adv(&m.Mdl, 0x1200) == STATUS_SUCCESS);
    CHECK(m.Mdl.MappedSystemVa == (PVOID)(0x900100 + 0x1200) && m.Frames[0] == 0x41);
    /* Without it the system address is left as it was. */
    fakeMdl(&m, 0x100, 0x3000, MDL_PAGES_LOCKED);
    CHECK(adv(&m.Mdl, 0x1200) == STATUS_SUCCESS && m.Mdl.MappedSystemVa == (PVOID)0x900100);
}

static void reserved(void)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    FAKE_MDL m, big;
    PVOID base, va;
    fakeMdl(&m, 0, 0x2000, MDL_PAGES_LOCKED);
    fakeMdl(&big, 0, 0x5000, MDL_PAGES_LOCKED);
    CHECK(alloc(0, 1) == NULL);
    base = alloc(0x4000, 0x77);
    CHECK(base != NULL);
    /* Refusals: the tag, the size, the cache type, an unknown handle. */
    logged = maps = 0;
    CHECK(map(base, 0x78, &m.Mdl, MmCached) == NULL);
    CHECK(map(base, 0x77, &big.Mdl, MmCached) == NULL);
    CHECK(map(base, 0x77, &m.Mdl, MmNonCached) == NULL);
    CHECK(map((PVOID)0x1234, 0x77, &m.Mdl, MmCached) == NULL);
    CHECK(maps == 0 && logged == 4);
    /* The map: MDL_MAPPING_CAN_FAIL set for the call only, where it was
     * not set. */
    va = map(base, 0x77, &m.Mdl, MmCached);
    CHECK(va == mapAnswer && maps == 1);
    CHECK((mapFlagsSeen & MDL_MAPPING_CAN_FAIL) && !(m.Mdl.MdlFlags & MDL_MAPPING_CAN_FAIL));
    /* Mapped already: a second map and the free refused. */
    CHECK(map(base, 0x77, &m.Mdl, MmCached) == NULL && maps == 1);
    freeMapping(base, 0x77);
    /* The unmap: by the address the map gave, the wrong MDL refused first. */
    unmaps = 0;
    unmap(va, 0x77, &big.Mdl);
    CHECK(unmaps == 0);
    unmap(va, 0x77, &m.Mdl);
    CHECK(unmaps == 1 && unmappedBase == mapAnswer && unmappedMdl == &m.Mdl);
    unmap(va, 0x77, &m.Mdl);
    CHECK(unmaps == 1);                 /* not mapped any more */
    /* Mapped again with the caller's own bit set: kept; unmapped by the
     * reservation's handle. */
    m.Mdl.MdlFlags |= MDL_MAPPING_CAN_FAIL;
    va = map(base, 0x77, &m.Mdl, MmCached);
    CHECK(va == mapAnswer && (m.Mdl.MdlFlags & MDL_MAPPING_CAN_FAIL));
    unmap(base, 0x77, &m.Mdl);
    CHECK(unmaps == 2);
    m.Mdl.MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    /* A map that fails: NULL, the record left unmapped, a later map taken. */
    mapAnswer = NULL;
    CHECK(map(base, 0x77, &m.Mdl, MmCached) == NULL);
    mapAnswer = (PVOID)0x50000;
    CHECK(map(base, 0x77, &m.Mdl, MmCached) == mapAnswer);
    unmap(base, 0x77, &m.Mdl);
    /* The free: the wrong tag refused, then freed, then unknown. */
    logged = 0;
    freeMapping(base, 0x78);
    CHECK(logged == 1);
    freeMapping(base, 0x77);
    CHECK(logged == 1);
    CHECK(map(base, 0x77, &m.Mdl, MmCached) == NULL);
    CHECK(!lockHeld);
}

static void wmi(void)
{
    NTSTATUS (*open)(PVOID, ULONG, PVOID *) = form("IoWMIOpenBlock");
    NTSTATUS (*q3)(PVOID, PVOID, PVOID) = form("IoWMIQueryAllData");
    NTSTATUS (*q4)(PVOID, PVOID, PVOID, PVOID) = form("IoWMIQuerySingleInstance");
    NTSTATUS (*q5)(PVOID, PVOID, PVOID, PVOID, PVOID) = form("IoWMISetSingleInstance");
    NTSTATUS (*q6)(PVOID, PVOID, PVOID, PVOID, PVOID, PVOID) = form("IoWMIExecuteMethod");
    NTSTATUS (*trace)(ULONGLONG, ULONG, PVOID, USHORT, ...) = form("WmiTraceMessage");
    NTSTATUS (*traceVa)(ULONGLONG, ULONG, PVOID, USHORT, PVOID) = form("WmiTraceMessageVa");
    NTSTATUS (*query)(ULONG, PVOID, ULONG, PULONG, PVOID) = form("WmiQueryTraceInformation");
    NTSTATUS (*verifier)(PULONG) = form("MmIsVerifierEnabled");
    NTSTATUS (*thunks)(PVOID, ULONG) = form("MmAddVerifierThunks");
    PVOID object = (PVOID)1;
    ULONG needed = 9, flags = 9;
    CHECK(open(NULL, 0, &object) == (NTSTATUS)0xc0000295L && object == NULL);
    CHECK(q3(0, 0, 0) == STATUS_INVALID_HANDLE);
    CHECK(q4(0, 0, 0, 0) == STATUS_INVALID_HANDLE);
    CHECK(q5(0, 0, 0, 0, 0) == STATUS_INVALID_HANDLE);
    CHECK(q6(0, 0, 0, 0, 0, 0) == STATUS_INVALID_HANDLE);
    CHECK(trace(1, 0, NULL, 1, 2, 3) == STATUS_SUCCESS);
    CHECK(traceVa(1, 0, NULL, 1, NULL) == STATUS_SUCCESS);
    CHECK(query(0, NULL, 0, &needed, NULL) == (NTSTATUS)0xc0000225L && needed == 0);
    CHECK(verifier(&flags) == STATUS_NOT_SUPPORTED && flags == 0);
    CHECK(thunks(NULL, 0) == STATUS_NOT_SUPPORTED);
}

int main(void)
{
    table();
    resources();
    time98();
    stacks();
    threads();
    interruptLock();
    constants();
    registryCallbacks();
    advance();
    reserved();
    wmi();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of WKW120.SYS's approximations\n", checks);
    return 0;
}
