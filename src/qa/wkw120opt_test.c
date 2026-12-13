/* Host test of WKW120.SYS's approximations under the option (design record
 * 0042, sections 4.4 and 4.8; src/kernel/wkw120opt.c) over a fake system:
 * each approximation's answer and its calls of the system's names, the
 * limits section 4.4 states shown where a test can show them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <ntddk.h>
#include "wdmrtl.h"
#include "wdmsvc.h"
#include "wkw120opt.h"
#include "wkw120mdl2k.h"
#include "wdxpmdlcache.h"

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
static int failPowerAlloc;
static KSPIN_LOCK powerLock;
PVOID WkSvcAllocate(ULONG bytes) { return failPowerAlloc ? NULL : malloc(bytes); }
VOID WkSvcFree(PVOID block) { free(block); }
KIRQL WkSvcLock(VOID) { return KfAcquireSpinLock(&powerLock); }
VOID WkSvcUnlock(KIRQL old) { KfReleaseSpinLock(&powerLock, old); }

ULONG WkPoRegisteredState(void);

static jmp_buf powerBugCheck;
static int expectPowerBugCheck;
static jmp_buf mappingBugCheck;
static int expectMappingBugCheck;
static unsigned mappingBugChecks;
static ULONG mappingBugCode;
static ULONG_PTR mappingBugArgs[4];

VOID KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    if (expectMappingBugCheck) {
        ++mappingBugChecks;
        mappingBugCode = code;
        mappingBugArgs[0] = a;
        mappingBugArgs[1] = b;
        mappingBugArgs[2] = c;
        mappingBugArgs[3] = d;
        longjmp(mappingBugCheck, 1);
    }
    if (!expectPowerBugCheck)
        abort();
    CHECK(code == 0xa0 && a == 2 && b == 0x20078 && c == 0 && d == 0);
    CHECK(WkPoRegisteredState() == 3);
    longjmp(powerBugCheck, 1);
}

static void checkBadExecutionState(PVOID handle, ULONG flags)
{
    expectPowerBugCheck = 1;
    if (!setjmp(powerBugCheck)) {
        WkPoRegisterSystemState(handle, flags);
        CHECK(!"PoRegisterSystemState returned after invalid flags");
    }
    expectPowerBugCheck = 0;
}

BOOLEAN WkW600StackLimits(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high)
{
    (void)sp; (void)low; (void)high;
    return FALSE;
}

/* The 2000 route is exercised with the generated table by wkw120_test. */
BOOLEAN WkW120Mdl2kActive(void) { return FALSE; }
NTSTATUS NTAPI WkW120Mdl2kProtect(PMDL mdl, ULONG protect)
{
    (void)mdl;
    (void)protect;
    abort();
}

static int logged;
static char lastLog[128];
ULONG DbgPrint(PCSTR format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(lastLog, sizeof(lastLog), format, args);
    va_end(args);
    ++logged;
    return 0;
}

static KIRQL irql;
KIRQL KeGetCurrentIrql(void) { return irql; }
KIRQL FASTCALL KfRaiseIrql(KIRQL to) { KIRQL old = irql; irql = to; return old; }
VOID FASTCALL KfLowerIrql(KIRQL to) { irql = to; }
static int lockHeld, lockAcquires;
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    (void)lock;
    CHECK(irql <= DISPATCH_LEVEL);
    CHECK(!lockHeld);
    lockHeld = 1;
    ++lockAcquires;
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

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    (void)type;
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
        CHECK(strcmp(e->Name, "ExAcquireSharedWaitForExclusive"));
        CHECK(strcmp(e->Name, "KeEnterCriticalRegion"));
        CHECK(strcmp(e->Name, "KeLeaveCriticalRegion"));
        if (e[1].Name)
            CHECK(strcmp(e->Name, e[1].Name) < 0);
    }
    CHECK(n == 52);
    CHECK(form("IoRequestDeviceEject") != NULL);
    CHECK(form("PoRegisterSystemState") != NULL);
    CHECK(form("PoUnregisterSystemState") != NULL);
}

static void resources(void)
{
    BOOLEAN (*starve)(PERESOURCE, BOOLEAN) = form("ExAcquireSharedStarveExclusive");
    VOID (*releaseFor)(PERESOURCE, ERESOURCE_THREAD) = form("ExReleaseResourceForThreadLite");
    VOID (*setOwner)(PERESOURCE, PVOID) = form("ExSetResourceOwnerPointer");
    VOID (*convert)(PERESOURCE) = form("ExConvertExclusiveToSharedLite");
    /* No waiter: shared at once. */
    exclusiveWaiting = 0;
    CHECK(starve(&resource, TRUE) == TRUE && resource.ActiveCount == 1);
    /* An exclusive waiter: Wait FALSE answers FALSE at once; Wait TRUE
     * waits behind it, the starve form's stated limit (the contract would
     * admit it past the waiter). */
    exclusiveWaiting = 1;
    sharedWaits = 0;
    CHECK(starve(&resource, FALSE) == FALSE);
    CHECK(starve(&resource, TRUE) == TRUE && sharedWaits == 1);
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
    /* Option 2 inherits the existing 1.20 forms and their initialization. */
    WkW120OptInitialize(TRUE, 2);
    CHECK(registryReads == reads + 1 && WkW120OptBias() == 300LL * 600000000LL);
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
    WkW120OptInitialize(TRUE, 3);
    WkW120OptInitialize(FALSE, 1);
    WkW120OptInitialize(FALSE, 2);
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
    UCHAR first[0x26] = { 0 }, second[0x26] = { 0 };
    KIRQL outer, inner;
    first[0x24] = 5; first[0x25] = 10;
    second[0x24] = 8; second[0x25] = 14;
    interruptsOn = 1;
    enables = 0;
    irql = DISPATCH_LEVEL;
    outer = acquire(first);
    CHECK(outer == DISPATCH_LEVEL && irql == 10 && !interruptsOn);
    inner = acquire(second);
    CHECK(inner == 10 && irql == 14 && !interruptsOn);
    release(second, inner);
    CHECK(!interruptsOn && enables == 0 && irql == 10);
    release(first, outer);
    CHECK(interruptsOn && enables == 1 && irql == DISPATCH_LEVEL);
    interruptsOn = 0;
    outer = acquire(first);
    release(first, outer);
    CHECK(!interruptsOn && enables == 1 && irql == DISPATCH_LEVEL);
    interruptsOn = 1;
    irql = PASSIVE_LEVEL;
}

VOID NTAPI W120_PoSetSystemState(ULONG flags) { (void)flags; }

NTSTATUS NTAPI W120_PoRequestShutdownEvent(PVOID *event)
{
    if (event) *event = NULL;
    return STATUS_NOT_SUPPORTED;
}

static ULONG verifierFlags;
static NTSTATUS verifierStatus;
static int verifierCalls;

static NTSTATUS NTAPI nativeVerifier(PULONG flags)
{
    ++verifierCalls;
    *flags = verifierFlags;
    return verifierStatus;
}

static void verifier(void)
{
    WK_XP_VERIFIER_QUERY query = form("MmIsVerifierEnabled");
    ULONG flags = 0xffffffffUL;
    CHECK(query(&flags) == STATUS_NOT_SUPPORTED && flags == 0);
    WkW120SetVerifierQuery(nativeVerifier);
    verifierStatus = STATUS_SUCCESS;
    verifierFlags = 0x81234567UL;
    CHECK(query(&flags) == STATUS_SUCCESS && flags == verifierFlags);
    verifierFlags = 0;
    CHECK(query(&flags) == STATUS_SUCCESS && flags == 0);
    verifierFlags = 0xffffffffUL;
    verifierStatus = STATUS_NOT_SUPPORTED;
    CHECK(query(&flags) == STATUS_NOT_SUPPORTED && flags == 0);
    CHECK(query(NULL) == STATUS_NOT_SUPPORTED && verifierCalls == 4);
    WkW120SetVerifierQuery(NULL);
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
    PVOID handle, other, event = NULL, descriptor = (PVOID)1;
    HANDLE link = (HANDLE)1;
    BOOLEAN allocated = TRUE;
    MDL mdl;
    UCHAR packet[64], original[sizeof(packet)];
    memset(packet, 0x5a, sizeof(packet));
    memcpy(original, packet, sizeof(packet));
    attributes(NULL, TRUE, TRUE);
    freeEntry(packet);
    CHECK(!memcmp(packet, original, sizeof(packet)));
    /* Keep coverage of the shared fallback used by the other hosts. */
    handle = WkPoRegisterSystemState(NULL, 1);
    CHECK(handle != NULL && WkPoRegisterSystemState(handle, 2) == handle);
    other = WkPoRegisterSystemState(NULL, 0x80000002UL);
    CHECK(other != NULL && other != handle);
    CHECK(WkPoRegisterSystemState(handle, 0x80000001UL) == handle && WkPoRegisteredState() == 3);
    CHECK(WkPoRegisterSystemState(handle, 2) == handle && WkPoRegisteredState() == 3);
    checkBadExecutionState(handle, 0x100);
    checkBadExecutionState(NULL, 0x80000010UL);
    CHECK(WkPoRegisterSystemState(&mdl, 1) == NULL);
    failPowerAlloc = 1;
    CHECK(WkPoRegisterSystemState(NULL, 1) == NULL && WkPoRegisteredState() == 3);
    failPowerAlloc = 0;
    WkPoUnregisterSystemState(handle);
    CHECK(WkPoRegisterSystemState(handle, 1) == NULL && WkPoRegisteredState() == 2);
    WkPoUnregisterSystemState(other);
    CHECK(!WkPoRegisteredState());
    logged = 0;
    eject(NULL);
    CHECK(logged == 1);
    handle = registerState(NULL, 1);
    CHECK(handle != NULL && registerState(handle, 2) == handle);
    unregisterState(handle);
    setState(4);
    CHECK(shutdown(&event) == STATUS_NOT_SUPPORTED && event == NULL);
    CHECK(shutdown(NULL) == STATUS_NOT_SUPPORTED);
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
    CHECK(protect(&mdl, 2) == (NTSTATUS)0xc0000019L && mdl.MdlFlags == 0);
    CHECK(protect(&mdl, 3) == (NTSTATUS)0xc0000019L);
    mdl.MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
    mdl.MappedSystemVa = (PVOID)0xc0100100;
    CHECK(protect(&mdl, 2) == STATUS_NOT_SUPPORTED);
    CHECK(protect(&mdl, 0x20) == STATUS_NOT_SUPPORTED);
    CHECK(protect(&mdl, 3) == (NTSTATUS)0xc0000045L);
    CHECK(protect(&mdl, 4) == STATUS_SUCCESS);
    CHECK(protect(&mdl, 0x40) == STATUS_SUCCESS);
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
    m->Mdl.Size = sizeof(*m);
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
    before = m;
    CHECK(adv(&m.Mdl, 0xe00) == STATUS_NOT_SUPPORTED);
    CHECK(adv(&m.Mdl, m.Mdl.ByteCount) == STATUS_INVALID_PARAMETER_2);
    CHECK(adv(&m.Mdl, 0) == STATUS_SUCCESS);
    CHECK(!memcmp(&before, &m, sizeof(m)));

    fakeMdl(&m, 0x100, 0x3000, MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA);
    before = m;
    CHECK(adv(&m.Mdl, 0x200) == STATUS_NOT_SUPPORTED);
    CHECK(!memcmp(&before, &m, sizeof(m)));
    fakeMdl(&m, 0x100, 0x3000, MDL_PARTIAL | MDL_PARENT_MAPPED_SYSTEM_VA);
    CHECK(adv(&m.Mdl, 0x1200) == STATUS_SUCCESS);
    CHECK(m.Mdl.StartVa == (PVOID)0x101000 && m.Mdl.ByteOffset == 0x300 &&
          m.Mdl.ByteCount == 0x1e00 && m.Frames[0] == 0x41 && m.Mdl.MappedSystemVa == (PVOID)0x900100);
    /* Nonpaged pool: the span moves without changing MappedSystemVa. */
    fakeMdl(&m, 0x100, 0x3000, MDL_SOURCE_IS_NONPAGED_POOL);
    CHECK(adv(&m.Mdl, 0x200) == STATUS_SUCCESS && m.Mdl.MappedSystemVa == (PVOID)0x900100);
    CHECK(adv(&m.Mdl, 0x1000) == STATUS_SUCCESS);
    CHECK(m.Mdl.MappedSystemVa == (PVOID)0x900100 && m.Frames[0] == 0x41);
    /* A bounded advance of an ordinary lock leaves the mapping alone. */
    fakeMdl(&m, 0x100, 0x3000, MDL_PAGES_LOCKED);
    CHECK(adv(&m.Mdl, 0x200) == STATUS_SUCCESS && m.Mdl.MappedSystemVa == (PVOID)0x900100);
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
    /* Direct calls must refuse before looking up or creating a reservation. */
    WkW120OptInitialize(TRUE, 0);
    logged = maps = unmaps = lockAcquires = 0;
    base = alloc(0x4000, 0x77);
    CHECK(base == NULL && logged == 1);
    CHECK(map(base, 0x77, &m.Mdl, MmCached) == NULL && logged == 2);
    unmap(base, 0x77, &m.Mdl);
    CHECK(logged == 3);
    freeMapping(base, 0x77);
    CHECK(logged == 4);
    CHECK(!maps && !unmaps && !lockAcquires && !lockHeld);
    /* Clean up if a regression let the allocation and map through. */
    if (base) {
        unmap(base, 0x77, &m.Mdl);
        freeMapping(base, 0x77);
    }

    WkW120OptInitialize(FALSE, 0);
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

#include "../kernel/wdxp9xpages.h"

static const ULONG reservedBase = 0xc1000000UL;
static ULONG lockedSource = 0xc2000000UL;
static unsigned reservationCalls, liveReservation, committedPages, lockedPages;
static unsigned failReserve, failCommitAt, failLock, failUnlock, failDecommit, failFree, badCache;
static unsigned unlockCalls, decommitCalls, freeCalls, livePtes, leavePresent;
static unsigned pageServiceCalls, modifyCalls;
static unsigned long missingServices;
static int useNativeReservation;
static unsigned supervisorWriteProtect, permission, failPermission;

static unsigned long WK_CDECL reserveVa(unsigned long arena, unsigned long count, unsigned long flags)
{
    CHECK(!lockHeld && arena == 0x80080000UL && count == 2 && flags == 8);
    ++pageServiceCalls;
    ++reservationCalls;
    if (failReserve) return 0xffffffffUL;
    CHECK(!liveReservation);
    liveReservation = 1;
    return reservedBase;
}

static unsigned long WK_CDECL freeVa(unsigned long linear, unsigned long flags)
{
    CHECK(!lockHeld && liveReservation && linear == reservedBase && !flags &&
          !lockedPages && !committedPages && !livePtes);
    ++pageServiceCalls;
    ++freeCalls;
    if (failFree) return 0;
    liveReservation = 0;
    return 1;
}

static unsigned long WK_CDECL commitFrame(unsigned long page, unsigned long count,
                                         unsigned long frame, unsigned long flags)
{
    CHECK(!lockHeld && liveReservation && !lockedPages && count == 1 && flags == 0x20000UL &&
          page == reservedBase / PAGE_SIZE + committedPages && frame == 0x40 + committedPages);
    ++pageServiceCalls;
    if (failCommitAt == committedPages + 1) return 0;
    livePtes |= 1U << committedPages++;
    return 1;
}

static unsigned long WK_CDECL lockVa(unsigned long page, unsigned long count, unsigned long flags)
{
    CHECK(!lockHeld && !lockedPages && !flags && page == reservedBase / PAGE_SIZE &&
          count == committedPages && committedPages);
    ++pageServiceCalls;
    if (failLock) return 0;
    lockedPages = 1;
    return 1;
}

static unsigned long WK_CDECL unlockVa(unsigned long page, unsigned long count, unsigned long flags)
{
    CHECK(!lockHeld && lockedPages && !flags && page == reservedBase / PAGE_SIZE && count == committedPages);
    ++pageServiceCalls;
    ++unlockCalls;
    if (failUnlock) {
        --failUnlock;
        return 0;
    }
    lockedPages = 0;
    return 1;
}

static unsigned long WK_CDECL decommitVa(unsigned long page, unsigned long count, unsigned long flags)
{
    unsigned long first = reservedBase / PAGE_SIZE;
    unsigned mask;
    CHECK(!lockHeld && !lockedPages && !flags && page >= first && count &&
          page - first + count <= committedPages);
    ++pageServiceCalls;
    ++decommitCalls;
    if (lockedPages) return 0;
    if (failDecommit) {
        --failDecommit;
        return 0;
    }
    mask = ((1U << count) - 1) << (page - first);
    if (leavePresent && decommitCalls == 2) CHECK(mask == leavePresent);
    livePtes &= ~(mask & ~leavePresent);
    if (!livePtes) committedPages = 0;
    return 1;
}

static unsigned long protectedFirst, protectedCount;
static void (*duringModify)(void);

static unsigned long WK_CDECL modifyVa(unsigned long page, unsigned long count,
                                      unsigned long andMask, unsigned long orMask)
{
    unsigned long previous = permission;
    unsigned long first = reservedBase / PAGE_SIZE;
    CHECK(!lockHeld && lockedPages && page >= first && count &&
          page - first + count == committedPages &&
          !andMask && (!orMask || orMask == 0x20000UL));
    ++pageServiceCalls;
    ++modifyCalls;
    protectedFirst = page;
    protectedCount = count;
    if (duringModify) duringModify();
    if (failPermission) return 0xffffffffUL;
    permission = (unsigned)orMask;
    return previous;
}

static unsigned long WK_CDECL writeProtect(void)
{
    ++pageServiceCalls;
    return supervisorWriteProtect;
}

const WK_XP_9X_PAGES *WkW120ReservedPageServices(void)
{
    static WK_XP_9X_PAGES vmm = { reserveVa, NULL, freeVa, commitFrame, decommitVa, lockVa, unlockVa, modifyVa, writeProtect, NULL, 0 };
    vmm.Missing = missingServices;
    return useNativeReservation ? &vmm : NULL;
}

const WK_XP_9X_PAGES *WkW120MdlReservationServices(void)
{
    return WkW120ReservedPageServices();
}

static int queryWithdrawn;

static BOOLEAN queryPageEntry(ULONG page, PULONG entry)
{
    ++pageServiceCalls;
    if (page >= lockedSource / PAGE_SIZE && page < lockedSource / PAGE_SIZE + 2) {
        *entry = ((0x40 + page - lockedSource / PAGE_SIZE) << 12) |
            (badCache == 1 ? 0x11 : (badCache == 3 ? 7 : 3));
        return TRUE;
    }
    if (page >= reservedBase / PAGE_SIZE && page < reservedBase / PAGE_SIZE + 2) {
        ULONG offset = page - reservedBase / PAGE_SIZE;
        if (!(livePtes & (1U << offset))) {
            /* Model _CopyPageTable's zero output with an absent PDE. */
            *entry = 0;
            return FALSE;
        }
        *entry = ((0x40 + offset) << 12) | (badCache == 2 ? 0x11 : 3);
        return TRUE;
    }
    return FALSE;
}

static ULONG WK_CDECL copyAliasEntry(ULONG page, ULONG pages, PULONG entry, ULONG flags)
{
    CHECK(pages == 1 && !flags);
    return queryPageEntry(page, entry);
}

WK_W120_COPY_PTES WkW120MdlReservationQuery(void)
{
    return queryWithdrawn ? NULL : copyAliasEntry;
}

static PMDL ownerMdl;
PVOID WkW120OwnedMdlPage(PMDL mdl, ULONG index)
{
    ULONG page;
    if (mdl != ownerMdl || !mdl) return NULL;
    page = (ULONG)((ULONG_PTR)mdl->StartVa / PAGE_SIZE) + index;
    return page < 2 ? (PVOID)(ULONG_PTR)(lockedSource + page * PAGE_SIZE) : NULL;
}

static void reservedVmm(void)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    NTSTATUS (*protect)(PMDL, ULONG) = form("MmProtectMdlSystemAddress");
    NTSTATUS (*advance)(PMDL, ULONG) = form("MmAdvanceMdl");
    FAKE_MDL m;
    PVOID base, va;
    unsigned modifies;
    int logs;

    WkW120OptInitialize(TRUE, 1);
    useNativeReservation = 1;
    {
        PVOID invalid = alloc(0x2000, 0);
        CHECK(!invalid);
        if (invalid) {
            freeMapping(invalid, 0);
            --reservationCalls;
        }
    }
    failReserve = 1;
    CHECK(!alloc(0x2000, 7) && !liveReservation);
    failReserve = 0;
    base = alloc(0x1f00, 7);
    CHECK(base != NULL);
    if (!base) {
        useNativeReservation = 0;
        return;
    }
    CHECK((ULONG_PTR)base == reservedBase && liveReservation && reservationCalls == 2);
    fakeMdl(&m, 0x100, 0x1f01, MDL_PAGES_LOCKED);
    m.Mdl.MappedSystemVa = NULL;
    CHECK(protect(&m.Mdl, 2) == (NTSTATUS)0xc0000019L);
    CHECK(protect(&m.Mdl, 3) == (NTSTATUS)0xc0000019L);
    m.Mdl.MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS);
    CHECK(protect(&m.Mdl, 0x40) == STATUS_SUCCESS);
    CHECK(protect(&m.Mdl, 2) == STATUS_NOT_SUPPORTED);
    m.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    CHECK(!map(base, 7, &m.Mdl, MmCached)); /* private VA */
    m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
    CHECK(!map(base, 8, &m.Mdl, MmCached));
    CHECK(!map(base, 7, &m.Mdl, MmNonCached));
    CHECK(!map(base, 7, &m.Mdl, MmCached)); /* crosses reservation */
    m.Mdl.ByteCount = 0x1f00;
    m.Mdl.MdlFlags = 0;
    CHECK(!map(base, 7, &m.Mdl, MmCached));
    m.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    badCache = 1;
    CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
    badCache = 2;
    CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages && !lockedPages);
    badCache = 0;
    failCommitAt = 2;
    CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages && liveReservation);
    failCommitAt = 0;
    failLock = 1;
    CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages && liveReservation);
    failLock = 0;
    va = map(base, 7, &m.Mdl, MmCached);
    CHECK((ULONG_PTR)va == reservedBase + 0x100 && reservationCalls == 2 &&
          lockedPages && committedPages == 2 && m.Mdl.MappedSystemVa == va &&
          (m.Mdl.MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    CHECK(!map(base, 7, &m.Mdl, MmCached));
    CHECK(protect(&m.Mdl, 3) == (NTSTATUS)0xc0000045L);
    CHECK(protect(&m.Mdl, 1) == STATUS_NOT_SUPPORTED);
    CHECK(protect(&m.Mdl, 0x10) == STATUS_NOT_SUPPORTED);
    CHECK(protect(&m.Mdl, 2) == STATUS_NOT_SUPPORTED); /* CR0.WP clear */
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && !permission);
    CHECK(protect(&m.Mdl, 0x40) == STATUS_SUCCESS && !permission);
    supervisorWriteProtect = 1;
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && permission == 0x20000UL);
    modifies = modifyCalls;
    logs = logged;
    irql = DISPATCH_LEVEL;
    CHECK(protect(&m.Mdl, 2) == STATUS_NOT_SUPPORTED);
    CHECK(modifyCalls == modifies && !lockHeld && irql == DISPATCH_LEVEL);
    CHECK(logged == logs + 1 &&
          !strcmp(lastLog, "WKW120: refusing MmProtectMdlSystemAddress above APC_LEVEL\n"));
    irql = PASSIVE_LEVEL;
    modifies = modifyCalls;
    /* A successful retry also proves the high-IRQL call did not pin the record. */
    CHECK(protect(&m.Mdl, 2) == STATUS_SUCCESS && modifyCalls == modifies + 1);
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && permission == 0x20000UL);
    supervisorWriteProtect = 0;
    irql = DISPATCH_LEVEL;
    modifies = modifyCalls;
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && modifyCalls == modifies);
    irql = PASSIVE_LEVEL;
    supervisorWriteProtect = 1;
    failPermission = 1;
    CHECK(protect(&m.Mdl, 2) == STATUS_NOT_SUPPORTED && permission == 0x20000UL);
    failPermission = 0;
    CHECK(protect(&m.Mdl, 2) == STATUS_SUCCESS && !permission);
    CHECK(protect(&m.Mdl, 0x40) == STATUS_SUCCESS && permission == 0x20000UL);
    CHECK(protect(&m.Mdl, 0x20) == STATUS_SUCCESS && !permission);
    CHECK(advance(&m.Mdl, 0xf00) == STATUS_NOT_SUPPORTED);
    CHECK(advance(&m.Mdl, 0x10) == STATUS_SUCCESS && m.Mdl.MappedSystemVa == (PUCHAR)va + 0x10);
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && permission == 0x20000UL);
    freeMapping(base, 8);
    unmap(va, 8, &m.Mdl);
    unmap(va, 7, NULL);
    CHECK(liveReservation && lockedPages);
    unmap(va, 7, &m.Mdl);
    CHECK(!committedPages && !m.Mdl.MappedSystemVa && liveReservation);
    m.Mdl.ByteOffset = 0x100;
    m.Mdl.ByteCount = 0x1f00;
    m.Mdl.MdlFlags |= MDL_PARTIAL;
    CHECK(map(base, 7, &m.Mdl, MmCached) == va && reservationCalls == 2);
    CHECK(advance(&m.Mdl, 0xf00) == STATUS_SUCCESS &&
          (ULONG_PTR)m.Mdl.MappedSystemVa == reservedBase + PAGE_SIZE && m.Frames[0] == 0x41);
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS);
    CHECK(protectedFirst == reservedBase / PAGE_SIZE + 1 && protectedCount == 1);
    unmap(va, 7, &m.Mdl);
    failFree = 1;
    freeMapping(base, 7);
    CHECK(liveReservation);
    m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
    m.Mdl.ByteOffset = 0x100;
    m.Mdl.ByteCount = 0x1f00;
    m.Frames[0] = 0x40;
    CHECK(map(base, 7, &m.Mdl, MmCached) == va);
    unmap(va, 7, &m.Mdl);
    failFree = 0;
    fakeMdl(&m, 0x100, 0x1f00, MDL_PAGES_LOCKED);
    m.Mdl.StartVa = NULL;
    m.Mdl.MappedSystemVa = NULL;
    CHECK(!map(base, 7, &m.Mdl, MmCached));
    ownerMdl = &m.Mdl;
    CHECK(map(base, 7, &m.Mdl, MmCached) == va);
    CHECK(advance(&m.Mdl, 0xf00) == STATUS_SUCCESS && m.Frames[0] == 0x41 &&
          m.Mdl.MappedSystemVa == (PUCHAR)base + PAGE_SIZE);
    unmap(va, 7, &m.Mdl);
    CHECK(!m.Mdl.MappedSystemVa && !lockedPages && !committedPages);
    ownerMdl = NULL;

    /* NTKERN can retain the original system address in the locked MDL. */
    {
        FAKE_MDL original;
        CSHORT nativeFlags = MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA |
                             MDL_SOURCE_IS_NONPAGED_POOL | MDL_MAPPING_CAN_FAIL;
        fakeMdl(&m, 0x100, 0x1f00, nativeFlags);
        m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
        m.Mdl.MappedSystemVa = (PVOID)(ULONG_PTR)(lockedSource + 0x100);
        original = m;
        m.Mdl.MdlFlags |= MDL_PARTIAL_HAS_BEEN_MAPPED;
        CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
        m = original;
        m.Mdl.MdlFlags |= MDL_IO_SPACE;
        CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
        m = original;
        m.Mdl.MappedSystemVa = (PVOID)0xc0400100;
        CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
        m = original;
        m.Frames[1]++;
        CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
        m = original;
        failCommitAt = 2;
        CHECK(!map(base, 7, &m.Mdl, MmCached) && !committedPages);
        CHECK(!memcmp(&m, &original, sizeof(m)));
        failCommitAt = 0;
        CHECK(map(base, 7, &m.Mdl, MmCached) == va && m.Mdl.MappedSystemVa == va);
        if (m.Mdl.MappedSystemVa == va)
            CHECK(advance(&m.Mdl, 1) == STATUS_NOT_SUPPORTED);
        unmap(va, 7, &m.Mdl);
        CHECK(!memcmp(&m, &original, sizeof(m)) && !committedPages && !lockedPages);
        CHECK(map(base, 7, &m.Mdl, MmCached) == va);
        unmap(base, 7, &m.Mdl);
        CHECK(!memcmp(&m, &original, sizeof(m)) && !committedPages && !lockedPages);
        /* XP compares rounded page counts, including the MDL byte offset. */
        m.Mdl.MdlFlags = MDL_PAGES_LOCKED | 0x80; /* NTKERN IoModifyAccess */
        lockedSource = 0xb2000000UL;
        m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
        m.Mdl.ByteOffset = 0;
        m.Mdl.ByteCount = 0x2000;
        /* IoAllocateMdl and MmProbeAndLockPages leave this field alone. */
        m.Mdl.MappedSystemVa = (PVOID)0xc0400100;
        original = m;
        badCache = 3; /* A WB source need not have the alias's permissions. */
        CHECK(map(base, 7, &m.Mdl, MmCached) == base);
        unmap(base, 6, &m.Mdl);
        CHECK(!memcmp(&m, &original, sizeof(m)) && !committedPages && !lockedPages);
        badCache = 0;
        CHECK(map(base, 6, &m.Mdl, MmCached) == base);
        unmap(base, 7, &m.Mdl);
        CHECK(!memcmp(&m, &original, sizeof(m)) && !committedPages && !lockedPages);
    }
    freeMapping(base, 7);
    CHECK(!liveReservation && !committedPages && !lockedPages);

    WkW120OptInitialize(TRUE, 2);
    base = alloc(0x1f00, 7);
    CHECK((ULONG_PTR)base == reservedBase && liveReservation);
    if (base)
        freeMapping(base, 7);
    CHECK(!liveReservation);
    useNativeReservation = 0;
}

static void checkHighIrqlUnmap(PVOID base, PMDL mdl, KIRQL level)
{
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    PVOID previousVa = mdl->MappedSystemVa;
    CSHORT previousFlags = mdl->MdlFlags;
    unsigned bugs = mappingBugChecks, services = pageServiceCalls;
    unsigned unlocks = unlockCalls, decommits = decommitCalls, frees = freeCalls;

    irql = level;
    expectMappingBugCheck = 1;
    if (!setjmp(mappingBugCheck)) {
        unmap(base, 6, mdl);
        CHECK(!"high-IRQL unmap returned with a live alias");
    } else {
        CHECK(mappingBugCode == 0xe1200001UL);
        CHECK(mappingBugArgs[0] == (ULONG_PTR)base && mappingBugArgs[1] == (ULONG_PTR)mdl &&
              mappingBugArgs[2] == 3 && mappingBugArgs[3] == level);
    }
    expectMappingBugCheck = 0;
    CHECK(mappingBugChecks == bugs + 1 && !lockHeld && irql == level);
    CHECK(unlockCalls == unlocks && decommitCalls == decommits && freeCalls == frees &&
          pageServiceCalls == services);
    CHECK(mdl->MappedSystemVa == previousVa && mdl->MdlFlags == previousFlags &&
          liveReservation && lockedPages && committedPages == 2 && livePtes == 3);
}

static PVOID busyReservation;
static PMDL busyMdl;

static void unmapDuringProtection(void)
{
    KIRQL previous = irql;
    checkHighIrqlUnmap(busyMdl->MappedSystemVa, busyMdl, DISPATCH_LEVEL);
    checkHighIrqlUnmap(busyReservation, busyMdl, DISPATCH_LEVEL + 1);
    irql = previous;
}

static void checkRefusedUnmap(PVOID base, ULONG tag, PMDL mdl)
{
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    MDL before = *mdl;
    unsigned bugs = mappingBugChecks, services = pageServiceCalls;
    unsigned ptes = livePtes, committed = committedPages, locked = lockedPages;
    int logs = logged;
    KIRQL previous = irql;

    unmap(base, tag, mdl);
    CHECK(irql == previous);
    CHECK(mappingBugChecks == bugs && pageServiceCalls == services && !lockHeld);
    CHECK(logged == logs + 1 &&
          !strcmp(lastLog, "WKW120: approximate reserved unmap refused\n"));
    CHECK(liveReservation && livePtes == ptes && committedPages == committed &&
          lockedPages == locked && mdl->MappedSystemVa == before.MappedSystemVa &&
          mdl->MdlFlags == before.MdlFlags);
}

static void mappingIrql(void)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    FAKE_MDL m, other;
    PVOID base, va, refused;
    unsigned level;
    int locks, logs;

    WkW120OptInitialize(TRUE, 1);
    fakeMdl(&m, 0, 0x2000, MDL_PAGES_LOCKED);
    locks = lockAcquires;
    logs = logged;
    refused = alloc(0x2000, 7);
    CHECK(!refused);
    CHECK(!map(refused, 7, &m.Mdl, MmCached));
    CHECK(lockAcquires == locks && logged == logs + 2);
    unmap(refused, 7, &m.Mdl);
    freeMapping(refused, 7);
    CHECK(logged == logs + 4);

    useNativeReservation = 1;
    for (level = PASSIVE_LEVEL; level <= APC_LEVEL; ++level) {
        irql = level;
        fakeMdl(&m, 0x100, 0x1f00, MDL_PAGES_LOCKED);
        m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
        m.Mdl.MappedSystemVa = NULL;
        base = alloc(0x2000, 7);
        CHECK((ULONG_PTR)base == reservedBase);
        irql = DISPATCH_LEVEL;
        locks = lockAcquires;
        logs = logged;
        freeMapping(base, 7);
        CHECK(liveReservation && lockAcquires == locks && logged == logs + 1);
        if (!liveReservation) {
            irql = level;
            base = alloc(0x2000, 7);
            irql = DISPATCH_LEVEL;
        }
        locks = lockAcquires;
        logs = logged;
        refused = map(base, 7, &m.Mdl, MmCached);
        CHECK(!refused && !committedPages && lockAcquires == locks && logged == logs + 1);
        irql = level;
        if (refused) unmap(refused, 7, &m.Mdl);
        if (level == PASSIVE_LEVEL) {
            irql = DISPATCH_LEVEL;
            checkRefusedUnmap(base, 7, &m.Mdl); /* Never mapped. */
            irql = PASSIVE_LEVEL;
        }
        va = map(base, 7, &m.Mdl, MmCached);
        CHECK((ULONG_PTR)va == reservedBase + 0x100 && committedPages == 2);
        if (level == PASSIVE_LEVEL) {
            checkHighIrqlUnmap(va, &m.Mdl, DISPATCH_LEVEL);
            checkHighIrqlUnmap(base, &m.Mdl, DISPATCH_LEVEL + 1);

            /* Only the test stub can resume with the caller's MDL still valid. */
            irql = DISPATCH_LEVEL;
            other = m;
            checkRefusedUnmap((PVOID)(ULONG_PTR)0xc3000000UL, 7, &m.Mdl);
            checkRefusedUnmap(va, 8, &m.Mdl);
            checkRefusedUnmap(va, 7, &other.Mdl);
            irql = DISPATCH_LEVEL + 1;
            checkRefusedUnmap(va, 8, &m.Mdl);
            CHECK(m.Mdl.MappedSystemVa == va &&
                  m.Mdl.MdlFlags == (MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA));
            irql = APC_LEVEL;
            unmap(va, 7, &m.Mdl);
            CHECK(liveReservation && !livePtes && !lockedPages && !committedPages &&
                  !m.Mdl.MappedSystemVa && m.Mdl.MdlFlags == MDL_PAGES_LOCKED);
            freeMapping(base, 7);
            CHECK(!liveReservation);
            continue;
        }
        /* Free a live alias at APC while its MDL still belongs to the caller. */
        CHECK(!map(base, 7, &m.Mdl, MmCached));
        failFree = 1;
        freeMapping(base, 7);
        CHECK(liveReservation && !livePtes && !lockedPages && !committedPages &&
              !m.Mdl.MappedSystemVa && m.Mdl.MdlFlags == MDL_PAGES_LOCKED);
        failFree = 0;
        freeMapping(base, 7);
        CHECK(!liveReservation);
        if (liveReservation) {
            unmap(va, 7, &m.Mdl);
            freeMapping(base, 7);
        }
    }
    irql = DISPATCH_LEVEL;
    locks = lockAcquires;
    logs = logged;
    refused = alloc(0x2000, 7);
    CHECK(!refused && !liveReservation && lockAcquires == locks && logged == logs + 1);
    irql = PASSIVE_LEVEL;
    if (refused) freeMapping(refused, 7);
    useNativeReservation = 0;

    WkW120OptInitialize(FALSE, 1);
    for (level = PASSIVE_LEVEL; level <= DISPATCH_LEVEL; ++level) {
        irql = level <= APC_LEVEL ? level : APC_LEVEL;
        base = alloc(0x2000, 7);
        CHECK(base != NULL);
        irql = DISPATCH_LEVEL;
        locks = lockAcquires;
        logs = logged;
        refused = alloc(0x2000, 7);
        CHECK(!refused);
        freeMapping(base, 7);
        CHECK(lockAcquires == locks && logged == logs + 2);
        irql = level;
        if (refused) freeMapping(refused, 7);
        irql = level;
        va = map(base, 7, &m.Mdl, MmCached);
        CHECK(va == mapAnswer);
        irql = DISPATCH_LEVEL + 1;
        locks = lockAcquires;
        logs = logged;
        CHECK(!map(base, 7, &m.Mdl, MmCached));
        unmap(va, 7, &m.Mdl);
        CHECK(lockAcquires == locks && logged == logs + 2);
        irql = level;
        locks = unmaps;
        unmap(va, 7, &m.Mdl);
        CHECK(unmaps == locks + 1 && unmappedBase == mapAnswer && unmappedMdl == &m.Mdl);
        irql = level <= APC_LEVEL ? level : APC_LEVEL;
        freeMapping(base, 7);
    }
    irql = PASSIVE_LEVEL;
}

/* The running VMM has lost a service the live reservation needs: a
 * permission change is refused before any service call (a teardown call
 * stops the system instead, see below). */
static void lostServiceStop(ULONG bit, int release, ULONG protectBit)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    NTSTATUS (*protect)(PMDL, ULONG) = form("MmProtectMdlSystemAddress");
    FAKE_MDL m, mapped;
    PVOID base, va;
    unsigned services, modifies;

    useNativeReservation = 1;
    supervisorWriteProtect = 1;
    WkW120OptInitialize(TRUE, 1);
    fakeMdl(&m, 0x100, 0x1f00, MDL_PAGES_LOCKED);
    m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
    m.Mdl.MappedSystemVa = NULL;
    base = alloc(0x2000, 7);
    va = map(base, 7, &m.Mdl, MmCached);
    CHECK((ULONG_PTR)va == reservedBase + 0x100 && livePtes == 3);
    mapped = m;
    services = pageServiceCalls;
    modifies = modifyCalls;
    missingServices = bit | protectBit;
    (void)WkW120ReservedPageServices(); /* the fake table carries the mask */
    if (protectBit) {
        CHECK(protect(&m.Mdl, 2) == STATUS_NOT_SUPPORTED && modifyCalls == modifies);
    }
    if (bit) {
        irql = APC_LEVEL;
        expectMappingBugCheck = 1;
        if (!setjmp(mappingBugCheck)) {
            if (release) freeMapping(base, 7);
            else unmap(va, 7, &m.Mdl);
            CHECK(!"teardown returned although a VMM service is gone");
        } else {
            CHECK(mappingBugCode == 0xe1200001UL && mappingBugArgs[2] == 4);
        }
        expectMappingBugCheck = 0;
        CHECK(pageServiceCalls == services && !memcmp(&m, &mapped, sizeof(m)) &&
              livePtes == 3 && committedPages == 2 && lockedPages);
    }
    missingServices = 0;
    (void)WkW120ReservedPageServices();
    irql = APC_LEVEL;
    unmap(va, 7, &m.Mdl);
    CHECK(!livePtes && !committedPages && !lockedPages);
    irql = PASSIVE_LEVEL;
    freeMapping(base, 7);
    CHECK(!liveReservation);
    useNativeReservation = 0;
}

static void mappingLostServices(void)
{
    /* The stops of a lost teardown service end the process: the x86 thunk
     * suite covers them (peMissingTeardownService). */
    lostServiceStop(0, 0, WK_9X_SLOT_MODIFY);
}

static void mappingRequalification(void)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    NTSTATUS (*protect)(PMDL, ULONG) = form("MmProtectMdlSystemAddress");
    FAKE_MDL m, original, mapped;
    PVOID base, va, unknown = (PVOID)(ULONG_PTR)0x1000;
    unsigned services, unlocks, decommits, frees, modifies, bugs;
    int logs, systemUnmaps;

    WkW120OptInitialize(TRUE, 1);
    useNativeReservation = 1;
    supervisorWriteProtect = 1;
    fakeMdl(&m, 0x100, 0x1f00, MDL_PAGES_LOCKED);
    m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
    m.Mdl.MappedSystemVa = NULL;
    original = m;
    base = alloc(0x2000, 7);
    va = map(base, 7, &m.Mdl, MmCached);
    CHECK((ULONG_PTR)va == reservedBase + 0x100 && livePtes == 3);
    busyReservation = base;
    busyMdl = &m.Mdl;
    modifies = modifyCalls;
    duringModify = unmapDuringProtection;
    CHECK(protect(&m.Mdl, 2) == STATUS_SUCCESS && modifyCalls == modifies + 1);
    duringModify = NULL;

    useNativeReservation = 0;
    services = pageServiceCalls;
    logs = logged;
    CHECK(!alloc(0x2000, 7) && logged == logs + 1 && pageServiceCalls == services);
    CHECK(!strcmp(lastLog, "WKW120: refusing MmAllocateMappingAddress without qualified VMM page services\n"));
    mapped = m;
    bugs = mappingBugChecks;
    systemUnmaps = unmaps;
    logs = logged;
    freeMapping(unknown, 7);
    CHECK(logged == logs + 1 &&
          !strcmp(lastLog, "WKW120: refusing MmFreeMappingAddress without qualified VMM page services\n"));
    CHECK(pageServiceCalls == services && mappingBugChecks == bugs &&
          irql == PASSIVE_LEVEL && !lockHeld);
    logs = logged;
    unmap(unknown, 7, &m.Mdl);
    CHECK(logged == logs + 1 &&
          !strcmp(lastLog, "WKW120: refusing MmUnmapReservedMapping without qualified VMM page services\n"));
    CHECK(pageServiceCalls == services && mappingBugChecks == bugs && unmaps == systemUnmaps &&
          irql == PASSIVE_LEVEL && !lockHeld && !memcmp(&m, &mapped, sizeof(m)));
    modifies = modifyCalls;
    CHECK(protect(&m.Mdl, 4) == STATUS_SUCCESS && modifyCalls == modifies + 1 &&
          permission == 0x20000UL);
    CHECK(protect(&m.Mdl, 2) == STATUS_SUCCESS && modifyCalls == modifies + 2 && !permission);
    checkHighIrqlUnmap(va, &m.Mdl, DISPATCH_LEVEL);
    checkHighIrqlUnmap(base, &m.Mdl, DISPATCH_LEVEL + 1);

    unlocks = unlockCalls;
    decommits = decommitCalls;
    services = pageServiceCalls;
    irql = APC_LEVEL;
    queryWithdrawn = 1;
    unmap(va, 7, &m.Mdl);
    queryWithdrawn = 0;
    CHECK(irql == APC_LEVEL && unlockCalls == unlocks + 1 && decommitCalls == decommits + 1 &&
          pageServiceCalls == services + 4);
    CHECK(liveReservation && !livePtes && !committedPages && !lockedPages &&
          !memcmp(&m, &original, sizeof(m)));

    irql = PASSIVE_LEVEL;
    services = pageServiceCalls;
    logs = logged;
    CHECK(!map(base, 7, &m.Mdl, MmCached) && logged == logs + 1 && pageServiceCalls == services);
    CHECK(!strcmp(lastLog, "WKW120: refusing MmMapLockedPagesWithReservedMapping without qualified VMM page services\n"));
    frees = freeCalls;
    freeMapping(base, 7);
    CHECK(freeCalls == frees + 1 && !liveReservation);

    if (liveReservation) {
        useNativeReservation = 1;
        freeMapping(base, 7);
    }

    /* Free must also retire an alias when it is still mapped. */
    useNativeReservation = 1;
    base = alloc(0x2000, 7);
    va = map(base, 7, &m.Mdl, MmCached);
    CHECK((ULONG_PTR)va == reservedBase + 0x100 && livePtes == 3);
    useNativeReservation = 0;
    frees = freeCalls;
    unlocks = unlockCalls;
    decommits = decommitCalls;
    services = pageServiceCalls;
    irql = APC_LEVEL;
    freeMapping(base, 7);
    CHECK(irql == APC_LEVEL && freeCalls == frees + 1 && unlockCalls == unlocks + 1 &&
          decommitCalls == decommits + 1 && pageServiceCalls == services + 5);
    CHECK(!liveReservation && !livePtes && !committedPages && !lockedPages &&
          !memcmp(&m, &original, sizeof(m)));
    if (liveReservation) {
        useNativeReservation = 1;
        freeMapping(base, 7);
    }
    irql = PASSIVE_LEVEL;
    supervisorWriteProtect = 0;
    useNativeReservation = 0;
}

enum teardownFault {
    DECOMMIT_FAILS_ONCE,
    DECOMMIT_FAILS_TWICE,
    DECOMMIT_LEAVES_PTE,
    UNLOCK_FAILS_ONCE,
    UNLOCK_FAILS_TWICE
};

static void mappingTeardownCase(int rollback, enum teardownFault fault)
{
    PVOID (*alloc)(SIZE_T, ULONG) = form("MmAllocateMappingAddress");
    VOID (*freeMapping)(PVOID, ULONG) = form("MmFreeMappingAddress");
    PVOID (*map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE) = form("MmMapLockedPagesWithReservedMapping");
    VOID (*unmap)(PVOID, ULONG, PMDL) = form("MmUnmapReservedMapping");
    static FAKE_MDL m;
    FAKE_MDL original;
    PVOID base, va = NULL;
    int logs;

    useNativeReservation = 1;
    WkW120OptInitialize(TRUE, 1);
    fakeMdl(&m, 0, 0x2000, MDL_PAGES_LOCKED);
    m.Mdl.StartVa = (PVOID)(ULONG_PTR)lockedSource;
    m.Mdl.MappedSystemVa = NULL;
    original = m;
    base = alloc(0x2000, 7);
    CHECK((ULONG_PTR)base == reservedBase);
    if (!rollback) {
        va = map(base, 7, &m.Mdl, MmCached);
        CHECK(va == base && committedPages == 2);
    } else {
        failCommitAt = 2;
    }
    failDecommit = fault == DECOMMIT_FAILS_ONCE ? 1 : fault == DECOMMIT_FAILS_TWICE ? 2 : 0;
    leavePresent = fault == DECOMMIT_LEAVES_PTE ? (rollback ? 1U : 2U) : 0;
    failUnlock = fault == UNLOCK_FAILS_ONCE ? 1 : fault == UNLOCK_FAILS_TWICE ? 2 : 0;
    unlockCalls = decommitCalls = 0;
    logs = logged;
    expectMappingBugCheck = 1;
    if (!setjmp(mappingBugCheck)) {
        if (rollback)
            CHECK(!map(base, 7, &m.Mdl, MmCached));
        else
            unmap(va, 7, &m.Mdl);
        if (fault == DECOMMIT_FAILS_TWICE || fault == DECOMMIT_LEAVES_PTE ||
                fault == UNLOCK_FAILS_TWICE) {
            CHECK(!"returned with an alias instead of stopping");
            return;
        }
        CHECK(!lockedPages && !committedPages && !livePtes && liveReservation);
        CHECK(decommitCalls == (fault == DECOMMIT_FAILS_ONCE ? 2U : 1U));
        CHECK(!memcmp(&m, &original, sizeof(m)));
        if (fault == UNLOCK_FAILS_ONCE) CHECK(unlockCalls == 2 && logged == logs);
        freeMapping(base, 7);
        CHECK(!liveReservation);
    } else {
        ULONG offset = !rollback && fault == DECOMMIT_LEAVES_PTE ? 1U : 0U;
        CHECK(fault == DECOMMIT_FAILS_TWICE || fault == DECOMMIT_LEAVES_PTE ||
              fault == UNLOCK_FAILS_TWICE);
        CHECK(mappingBugCode == 0xe1200001UL);
        CHECK(mappingBugArgs[0] == reservedBase && mappingBugArgs[1] == reservedBase / PAGE_SIZE + offset &&
              mappingBugArgs[2] == (rollback ? 1U : 2U) && mappingBugArgs[3] == 0x40003 + offset * PAGE_SIZE);
        CHECK(committedPages == (rollback ? 1U : 2U));
        if (fault == UNLOCK_FAILS_TWICE)
            CHECK(unlockCalls == 2 && !decommitCalls && lockedPages && livePtes == 3 &&
                  liveReservation && logged == logs + 1);
        else
            CHECK(decommitCalls == 2);
        CHECK(m.Mdl.MappedSystemVa == va &&
              m.Mdl.MdlFlags == (original.Mdl.MdlFlags | (rollback ? 0 : MDL_MAPPED_TO_SYSTEM_VA)));
    }
}

/* A bug check leaves the reservation busy. Use a fresh address space for
 * each case, as the stopped system would never reuse that record. */
static void mappingTeardown(void)
{
    int rollback;
    static const char *const faults[] = {
        "one decommit failure", "persistent decommit failure", "decommit leaves PTE",
        "one unlock failure", "persistent unlock failure"
    };
    enum teardownFault fault;
    for (rollback = 0; rollback <= 1; ++rollback) {
        for (fault = DECOMMIT_FAILS_ONCE; fault <= (rollback ? DECOMMIT_LEAVES_PTE : UNLOCK_FAILS_TWICE); ++fault) {
            int status;
            pid_t child;
            fflush(stdout);
            child = fork();
            if (child == 0) {
                failures = 0;
                printf("Mapping %s, %s\n", rollback ? "rollback" : "unmap", faults[fault]);
                mappingTeardownCase(rollback, fault);
                fflush(stdout);
                _exit(failures != 0);
            }
            CHECK(child > 0 && waitpid(child, &status, 0) == child &&
                  WIFEXITED(status) && WEXITSTATUS(status) == 0);
        }
    }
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

static void testMdlSpanFrameCount(void)
{
    MDL mdl = {0};
    mdl.ByteOffset = 1;
    mdl.ByteCount = 0x04000000UL;
    mdl.Size = (CSHORT)(sizeof(mdl) + 0x4001UL * sizeof(PFN_NUMBER));
    CHECK(WkXpMdlSpanFrameCount(&mdl) == 0x4001);
    CHECK(WkXpMdlFrameCount(&mdl) == 0);
    mdl.ByteCount = 4096;
    mdl.Size = (CSHORT)(sizeof(mdl) + 2 * sizeof(PFN_NUMBER));
    CHECK(WkXpMdlSpanFrameCount(&mdl) == 2 && WkXpMdlFrameCount(&mdl) == 2);
    mdl.ByteCount = 0xffffffffUL;
    mdl.ByteOffset = 2;
    CHECK(!WkXpMdlSpanFrameCount(&mdl));
    mdl.ByteCount = 0;
    CHECK(!WkXpMdlSpanFrameCount(&mdl));
    mdl.ByteCount = 1;
    mdl.ByteOffset = 4096;
    CHECK(!WkXpMdlSpanFrameCount(&mdl));
}

int main(void)
{
    testMdlSpanFrameCount();
    table();
    resources();
    time98();
    stacks();
    threads();
    interruptLock();
    constants();
    verifier();
    registryCallbacks();
    advance();
    reserved();
    reservedVmm();
    mappingTeardown();
    mappingIrql();
    mappingRequalification();
    mappingLostServices();
    wmi();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of WKW120.SYS's approximations\n", checks);
    return 0;
}
