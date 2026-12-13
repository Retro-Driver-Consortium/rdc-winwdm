/* Host test of the WKN6.SYS name-table shim itself (ndis/wkn6xp2.c, design record 0089, section 3a): the
 * backend, the work lock, the driver references, the image holds and the guarded system lookup are fakes that
 * check the contract the shim keeps with kernel/wdm600.c and w120/wk600nt.c: the lock is held when a hold is
 * asked for and never taken before the backend is set up, a release is made with no lock, the last release of
 * an unload that found items pending finishes it once, and the system is asked only behind the guard.
 * Built for XP (-DWKN6_XP_TABLE) and for 2000 (-DWKN6_NDIS50 as well).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ntddk.h>
#include "wdm_csq.h"
PVOID ExAllocatePool(POOL_TYPE type, SIZE_T bytes);
#include "../ndis/wkn6xp2.c"

#define CHECK(x) do { ++checks; assert(x); } while (0)
static unsigned checks;

static int tableValue, supplementValue, svcValue, rtlValue, nativeValue, dataCell, workFamily;
static PVOID badPointerValue = (PVOID)(ULONG_PTR)0x7fff0000;
const WK_RTL_EXPORT Wk600Exports[] = {
    { "Table600Name", &tableValue }, { "MmBadPointer", &badPointerValue }, { 0, 0 }
};
const WK_RTL_EXPORT WkSvcExports[] = { { "IoWMIQueryAllData", &svcValue }, { 0, 0 } };
const WK_RTL_EXPORT WkRtlExports[] = { { "_vsnwprintf", &rtlValue }, { 0, 0 } };

static unsigned setLookups, clearedLookups, holdsSet, holdsCleared, systemAsks, lockDepth;
static unsigned nativeAsks;
static int nativeExt, nativeXp, cx8 = 1;
static const WK_RTL_EXPORT csqNames[] = {
    { "IoCsqInitialize", (PVOID)IoCsqInitialize },
    { "IoCsqInsertIrp", (PVOID)IoCsqInsertIrp },
    { "IoCsqRemoveIrp", (PVOID)IoCsqRemoveIrp },
    { "IoCsqRemoveNextIrp", (PVOID)IoCsqRemoveNextIrp },
    { NULL, NULL }
};

static PVOID nativeExtAddress(const char *name)
{
    const WK_RTL_EXPORT *entry;
    if (nativeExt && !strcmp(name, "SeSinglePrivilegeCheck")) return &nativeValue;
    for (entry = csqNames; nativeExt && entry->Name; ++entry)
        if (!strcmp(name, entry->Name)) return &nativeValue;
    return nativeXp && tableAddress(WkXpExports, name) ? &nativeValue : NULL;
}
static PVOID (*lookupFn)(const char *);
static PVOID (*holdFn)(PVOID);
static PVOID (*releaseFn)(PVOID);
static unsigned references;
static DRIVER_OBJECT driver;
PVOID Wk600NtDereference;

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name))
{
    if (lookup) { ++setLookups; lookupFn = lookup; }
    else { ++clearedLookups; lookupFn = NULL; }
}
BOOLEAN Wk600NtReady(VOID) { return lookupFn != NULL; }
PVOID Wk600NtLookupSupplement(const char *name) { return !strcmp(name, "SupplementName") ? &supplementValue : NULL; }
PVOID Wk600LookupWorkItemOverride(const char *name) { return !strcmp(name, "IoAllocateWorkItem") ? &workFamily : NULL; }
VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry)
{
    (void)entry;
    holdFn = hold; releaseFn = release;
    if (hold) ++holdsSet; else ++holdsCleared;
}
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID)
{
    Wk600NtDereference = (PVOID)ObfDereferenceObject;
    return NULL;
}
/* The backend's work lock is its spin lock over lookups made at the set-up: before the set-up it must not be taken. */
ULONG Wk600WorkLock(VOID) { CHECK(lookupFn != NULL); CHECK(!lockDepth); ++lockDepth; return 7; }
VOID Wk600WorkUnlock(ULONG token) { CHECK(token == 7 && lockDepth == 1); --lockDepth; }
static unsigned delays, exchanges;
static WK_XP_COMPLETION_DROP *delayedDrop;
static DEVICE_OBJECT completionDevice;
static unsigned deviceReferences, allocations;
static unsigned allocationsUntilFailure;
static PWORK_QUEUE_ITEM queuedDrop;

LONG ObfReferenceObject(PVOID object)
{
    if (object == &completionDevice) return (LONG)++deviceReferences;
    CHECK(object == &driver);
    return (LONG)++references;
}

LONG ObfDereferenceObject(PVOID object)
{
    if (object == &completionDevice) {
        CHECK(deviceReferences == 1);
        return (LONG)--deviceReferences;
    }
    CHECK(object == &driver && references != 0 && lockDepth == 0);
    return (LONG)--references;
}

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    PVOID memory;
    CHECK(type == NonPagedPool && tag == WK_W120_TAG);
    if (allocationsUntilFailure && !--allocationsUntilFailure) return NULL;
    memory = malloc(bytes);
    CHECK(memory != NULL);
    ++allocations;
    return memory;
}

VOID ExFreePool(PVOID memory)
{
    CHECK(allocations != 0);
    --allocations;
    free(memory);
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(!queuedDrop && type == DelayedWorkQueue && !lockDepth);
    queuedDrop = item;
}

static BOOLEAN debugKeyPresent;
static unsigned debugKeyReads, debugKeyCloses;
static int debugKey;

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    static const WCHAR path[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter";
    CHECK(access == KEY_QUERY_VALUE && !lockDepth);
    CHECK(attributes->ObjectName->Length == sizeof(path) - sizeof(WCHAR) &&
          !memcmp(attributes->ObjectName->Buffer, path, sizeof(path) - sizeof(WCHAR)));
    if (!debugKeyPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = &debugKey;
    return STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls,
                         PVOID buffer, ULONG capacity, PULONG used)
{
    static const WCHAR nameFilter[] = L"IHVDRIVER";
    KEY_VALUE_PARTIAL_INFORMATION *info = buffer;
    static const UCHAR mask[] = { 0x40, 0, 0, 0 };
    CHECK(key == &debugKey && cls == KeyValuePartialInformation);
    if (name->Length != sizeof(nameFilter) - sizeof(WCHAR) ||
        memcmp(name->Buffer, nameFilter, sizeof(nameFilter) - sizeof(WCHAR)))
        return STATUS_OBJECT_NAME_NOT_FOUND;
    *used = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(mask);
    CHECK(capacity >= *used);
    ++debugKeyReads;
    info->Type = REG_DWORD;
    info->DataLength = sizeof(mask);
    memcpy(info->Data, mask, sizeof(mask));
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &debugKey);
    ++debugKeyCloses;
    return STATUS_SUCCESS;
}

PVOID ExAllocatePool(POOL_TYPE type, SIZE_T bytes)
{
    (void)type;
    (void)bytes;
    CHECK(FALSE); /* The seeded registry value fits in the first query buffer. */
    return NULL;
}

BOOLEAN NTAPI ExIsProcessorFeaturePresent(ULONG feature)
{
    CHECK(feature == WK_PF_COMPARE_EXCHANGE_DOUBLE);
    return cx8 != 0;
}

static const char wmiName[] = "IoWMIRegistrationControl";
static WCHAR wmiWideName[] = L"IoWMIRegistrationControl";

#ifdef WKN6_NDIS50
static DEVICE_OBJECT wmiDevice;
static ULONG wppControlBlock[4];
static ULONG wmiAction;
static unsigned wmiCalls, wmiMissing;

static NTSTATUS NTAPI nativeWmiRegister(PDEVICE_OBJECT object, ULONG action)
{
    CHECK(object == &wmiDevice && action == wmiAction);
    ++wmiCalls;
    return STATUS_UNSUCCESSFUL;
}
#endif

PVOID WkN6NativeKernelName(const char *name)
{
    ++nativeAsks;
#ifdef WKN6_NDIS50
    if (!strcmp(name, wmiName)) return wmiMissing ? NULL : (PVOID)nativeWmiRegister;
#endif
    if (!strcmp(name, "NativeName")) return &nativeValue;
    if (!strcmp(name, "KeNumberProcessors")) return &dataCell;
    return nativeExtAddress(name);
}
#ifndef WKN6_NDIS50
PVOID Wk600NativeData(const char *name, int (*same)(const char *, const char *))
{
    return same(name, "KeNumberProcessors") ? (PVOID)&dataCell : NULL;
}
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    char narrow[128];
    unsigned i, length = name->Length / sizeof(WCHAR);
    ++systemAsks;
    if (name->Length == sizeof(wmiWideName) - sizeof(WCHAR) &&
        !memcmp(name->Buffer, wmiWideName, name->Length))
        return &nativeValue;
    if (length == 14 && name->Buffer[0] == 'N') return &nativeValue;   /* "NativeName0000" only */
    CHECK(length < sizeof(narrow));
    for (i = 0; i < length; ++i) narrow[i] = (char)name->Buffer[i];
    narrow[length] = 0;
    return nativeExtAddress(narrow);
}
#endif

/* What kernel/wdm600.c's submitWorkItem does: the hold under the work lock, the release with none. */
static PVOID queueItem(void)
{
    ULONG token = Wk600WorkLock();
    PVOID hold = holdFn(NULL);
    Wk600WorkUnlock(token);
    return hold;
}

static IO_CSQ csq;
static IRP firstIrp, secondIrp, racingIrp, preCanceledIrp;
static PIRP head, tail;
static unsigned csqAcquires, csqReleases, csqDepth, csqCompletions;
static unsigned csqInserts, csqRemoves, cancelLockReleases;
static int peekKey;

static VOID NTAPI csqAcquire(PIO_CSQ queue, PKIRQL irql)
{
    CHECK(queue == &csq && csqDepth == 0);
    ++csqAcquires;
    ++csqDepth;
    *irql = 2;
}

static VOID NTAPI csqRelease(PIO_CSQ queue, KIRQL irql)
{
    CHECK(queue == &csq && csqDepth == 1 && irql == 2);
    ++csqReleases;
    --csqDepth;
}

static VOID NTAPI csqInsert(PIO_CSQ queue, PIRP irp)
{
    CHECK(queue == &csq && csqDepth == 1);
    ++csqInserts;
    if (head) {
        CHECK(tail == NULL);
        tail = irp;
    } else {
        head = irp;
    }
    /* Force the cancel request between insertion and publication of the
     * cancel routine. At that point IoCancelIrp has no routine to call. */
    if (irp == &racingIrp) {
        irp->Cancel = TRUE;
        CHECK(IoSetCancelRoutine(irp, NULL) == NULL);
    }
}

static VOID NTAPI csqRemove(PIO_CSQ queue, PIRP irp)
{
    CHECK(queue == &csq && csqDepth == 1);
    ++csqRemoves;
    if (irp == head) {
        head = tail;
        tail = NULL;
    } else {
        CHECK(irp == tail);
        tail = NULL;
    }
}

static PIRP NTAPI csqPeek(PIO_CSQ queue, PIRP previous, PVOID context)
{
    CHECK(queue == &csq && csqDepth == 1);
    if (previous) return previous == head && !context ? tail : NULL;
    return context == &peekKey ? tail : head;
}

static VOID NTAPI csqComplete(PIO_CSQ queue, PIRP irp)
{
    CHECK(queue == &csq && csqDepth == 0);
    CHECK(irp == &racingIrp || irp == &preCanceledIrp || irp == &firstIrp);
    CHECK(irp->Cancel && irp->MarkedPending);
    ++csqCompletions;
}

VOID IoReleaseCancelSpinLock(KIRQL irql)
{
    CHECK(irql == firstIrp.CancelIrql && csqDepth == 0);
    ++cancelLockReleases;
}

static void checkExtLookup(void)
{
    static const char *const bitNames[] = { "RtlClearBit", "RtlSetBit", "RtlTestBit", NULL };
    const WK_RTL_EXPORT *entry;
    const char *const *bit;
    for (entry = csqNames; entry->Name; ++entry)
        CHECK(WkXp2Lookup(entry->Name) == entry->Address);
    for (bit = bitNames; *bit; ++bit) {
        PVOID address = tableAddress(WkExtExports, *bit);
        CHECK(address && WkXp2Lookup(*bit) == address);
    }

    CHECK(WkXp2Lookup("SeSinglePrivilegeCheck") == NULL);

    nativeExt = 1;
    for (entry = csqNames; entry->Name; ++entry)
        CHECK(WkXp2Lookup(entry->Name) == &nativeValue);
    CHECK(WkXp2Lookup("SeSinglePrivilegeCheck") == &nativeValue);
    nativeExt = 0;
}

static void checkResolvedCsq(void)
{
    IO_CSQ_IRP_CONTEXT first = {0}, second = {0}, racing = {0}, preCanceled = {0};
    PDRIVER_CANCEL routine;
    __typeof__(&IoCsqInitialize) initialize = WkXp2Lookup("IoCsqInitialize");
    __typeof__(&IoCsqInsertIrp) insert = WkXp2Lookup("IoCsqInsertIrp");
    __typeof__(&IoCsqRemoveIrp) remove = WkXp2Lookup("IoCsqRemoveIrp");
    __typeof__(&IoCsqRemoveNextIrp) removeNext = WkXp2Lookup("IoCsqRemoveNextIrp");

    CHECK(initialize && insert && remove && removeNext);
    CHECK(initialize(&csq, csqInsert, csqRemove, csqPeek, csqAcquire, csqRelease,
                     csqComplete) == STATUS_SUCCESS);
    insert(&csq, &firstIrp, &first);
    insert(&csq, &secondIrp, &second);
    CHECK(first.Irp == &firstIrp && second.Irp == &secondIrp);
    CHECK(removeNext(&csq, &peekKey) == &secondIrp && !second.Irp);
    CHECK(remove(&csq, &first) == &firstIrp && !first.Irp);
    CHECK(remove(&csq, &first) == NULL);

    insert(&csq, &racingIrp, &racing);
    CHECK(csqCompletions == 1 && !racing.Irp && !racingIrp.CancelRoutine);
    CHECK(csqInserts == 3 && csqRemoves == 3);

    preCanceledIrp.Cancel = TRUE;
    insert(&csq, &preCanceledIrp, &preCanceled);
    CHECK(csqInserts == 4 && csqRemoves == 4);
    CHECK(csqCompletions == 2 && !preCanceled.Irp && !preCanceledIrp.CancelRoutine);
    CHECK(!head && !tail && cancelLockReleases == 0);

    insert(&csq, &firstIrp, &first);
    firstIrp.CancelIrql = 1;
    firstIrp.Cancel = TRUE;
    routine = IoSetCancelRoutine(&firstIrp, NULL);
    CHECK(routine != NULL);
    routine(NULL, &firstIrp);
    CHECK(csqCompletions == 3 && cancelLockReleases == 1);
    CHECK(csqInserts == 5 && csqRemoves == 5 && !first.Irp);
    CHECK(!firstIrp.Tail.Overlay.DriverContext[3] && !firstIrp.CancelRoutine);
    CHECK(removeNext(&csq, NULL) == NULL && !head && !tail);
    CHECK(csqDepth == 0 && csqAcquires == 10 && csqReleases == csqAcquires);
}

static void checkXpLookup(void)
{
    static const char *const names[] = {
        "DbgPrintEx", "vDbgPrintEx", "vDbgPrintExWithPrefix",
        "DbgQueryDebugFilterState", "DbgSetDebugFilterState",
        "ExfInterlockedCompareExchange64", "VerSetConditionMask",
        "IoForwardIrpSynchronously", "IoSetCompletionRoutineEx",
        "KeAcquireInterruptSpinLock", "KeReleaseInterruptSpinLock"
    };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        PVOID fallback = tableAddress(WkXpExports, names[i]);
        CHECK(fallback && WkXp2Lookup(names[i]) == fallback);
        nativeXp = 1;
        CHECK(WkXp2Lookup(names[i]) == &nativeValue);
        nativeXp = 0;
    }
    cx8 = 0;
    CHECK(WkXp2Lookup("ExfInterlockedCompareExchange64") == NULL);
    nativeXp = 1;
    CHECK(WkXp2Lookup("ExfInterlockedCompareExchange64") == &nativeValue);
    nativeXp = 0;
    cx8 = 1;
}

static void checkVersionAndAtomic(void)
{
    typedef WK_XP_CONDITIONS (NTAPI *MASK)(WK_XP_CONDITIONS, ULONG, UCHAR);
    typedef LONGLONG (FASTCALL *COMPARE)(volatile LONGLONG *, LONGLONG *, LONGLONG *);
    MASK mask = (MASK)WkXp2Lookup("VerSetConditionMask");
    COMPARE compare = (COMPARE)WkXp2Lookup("ExfInterlockedCompareExchange64");
    WK_XP_CONDITIONS marked = (WK_XP_CONDITIONS)1 << 63;
    volatile LONGLONG destination = 0x100000002LL;
    LONGLONG exchange = 0x300000004LL, comparand = 2;
    CHECK(mask(5, 0, 7) == 0);
    CHECK(mask(5, 0x84, 0x0a) == (marked | 5 | (2u << 21)));
    CHECK(mask(marked | (3u << 21), 0x80, 4) == (marked | (7u << 21)));
    CHECK(compare(&destination, &exchange, &comparand) == 0x100000002LL);
    CHECK(destination == 0x100000002LL);
    comparand = destination;
    CHECK(compare(&destination, &exchange, &comparand) == comparand);
    CHECK(destination == exchange && comparand == 0x100000002LL);
}

static KSPIN_LOCK actualLock;
static KIRQL irql = PASSIVE_LEVEL;
static unsigned lockSteps;
static char debugLine[WK_DEBUG_BYTES + 1];
static unsigned debugPrints, debugBytes, conversions;
static ULONG debugStatus;

KIRQL KeGetCurrentIrql(VOID) { return irql; }

KIRQL FASTCALL KfRaiseIrql(KIRQL to)
{
    KIRQL old = irql;
    CHECK(lockSteps++ == 0 && to == 0x17 && !actualLock);
    irql = to;
    return old;
}

VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    CHECK(lockSteps++ == 1 && lock == &actualLock && irql == 0x17 && !*lock);
    *lock = 1;
}

VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock)
{
    CHECK(lockSteps++ == 2 && lock == &actualLock && irql == 0x17 && *lock == 1);
    *lock = 0;
}

VOID FASTCALL KfLowerIrql(KIRQL to)
{
    CHECK(lockSteps++ == 3 && to == 2 && !actualLock);
    irql = to;
}

static void checkInterruptSpinLock(void)
{
    typedef KIRQL (NTAPI *ACQUIRE)(PKINTERRUPT);
    typedef VOID (NTAPI *RELEASE)(PKINTERRUPT, KIRQL);
    ACQUIRE acquire = (ACQUIRE)WkXp2Lookup("KeAcquireInterruptSpinLock");
    RELEASE release = (RELEASE)WkXp2Lookup("KeReleaseInterruptSpinLock");
    UCHAR nativeInterrupt[0x30] = { 0 };
    PKSPIN_LOCK lock = &actualLock;
    KIRQL old;
    memcpy(nativeInterrupt + 0x1c, &lock, sizeof(lock));
    nativeInterrupt[0x28] = 0x12;
    nativeInterrupt[0x29] = 0x17;
    irql = 2;
    old = acquire((PKINTERRUPT)nativeInterrupt);
    CHECK(old == 2 && actualLock == 1 && irql == 0x17);
    release((PKINTERRUPT)nativeInterrupt, old);
    CHECK(lockSteps == 4 && irql == 2 && !actualLock);
    irql = PASSIVE_LEVEL;
}

ULONG DbgPrint(const char *format, ...)
{
    const ANSI_STRING *text;
    va_list args;
    CHECK(!strcmp(format, "%Z"));
    va_start(args, format);
    text = va_arg(args, const ANSI_STRING *);
    CHECK(text->Length <= WK_DEBUG_BYTES && text->MaximumLength == text->Length + 1);
    debugBytes = text->Length;
    memcpy(debugLine, text->Buffer, debugBytes);
    debugLine[debugBytes] = 0;
    va_end(args);
    ++debugPrints;
    return debugStatus;
}

NTSTATUS NTAPI RtlUnicodeToMultiByteN(PCHAR out, ULONG capacity, PULONG written,
    PCWSTR in, ULONG bytes)
{
    CHECK(capacity == 2 && bytes == sizeof(WCHAR) && *in == 0xe9);
    *out = (char)*in;
    *written = 1;
    ++conversions;
    return STATUS_SUCCESS;
}

typedef ULONG (NTAPI *VPRINT)(ULONG, ULONG, PCSTR, va_list);
typedef ULONG (NTAPI *PREFIX)(PCSTR, ULONG, ULONG, PCSTR, va_list);

static ULONG invokeDebug(VPRINT print, ULONG component, ULONG level, PCSTR format, ...)
{
    ULONG result;
    va_list args;
    va_start(args, format);
    result = print(component, level, format, args);
    va_end(args);
    return result;
}

static ULONG invokePrefix(PREFIX print, PCSTR prefix, ULONG component, ULONG level, PCSTR format, ...)
{
    ULONG result;
    va_list args;
    va_start(args, format);
    result = print(prefix, component, level, format, args);
    va_end(args);
    return result;
}

static void checkDebugProviders(void)
{
    typedef ULONG (WK_CDECL *PRINT)(ULONG, ULONG, PCSTR, ...);
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, ULONG);
    typedef NTSTATUS (NTAPI *SET)(ULONG, ULONG, BOOLEAN);
    PRINT print = (PRINT)WkXp2Lookup("DbgPrintEx");
    VPRINT vprint = (VPRINT)WkXp2Lookup("vDbgPrintEx");
    PREFIX prefix = (PREFIX)WkXp2Lookup("vDbgPrintExWithPrefix");
    QUERY query = (QUERY)WkXp2Lookup("DbgQueryDebugFilterState");
    SET set = (SET)WkXp2Lookup("DbgSetDebugFilterState");
    static const WCHAR wide[] = { 0xe9, 0 };
    char bytes[] = { 'A', 0, '%', 'Z' };
    ANSI_STRING counted = { sizeof(bytes), sizeof(bytes), bytes };

    CHECK(query(WK_DP_IHVDRIVER, 6) == TRUE && query(WK_DP_IHVDRIVER, 7) == FALSE);
    CHECK(debugKeyReads == 1 && debugKeyCloses == 1);
    CHECK(query(WK_DP_SYSTEM, 0) == TRUE && query(WK_DP_SYSTEM, 6) == FALSE);
    CHECK(query(WK_DP_END, 0) == STATUS_INVALID_PARAMETER_1);
    CHECK(set(WK_DP_END, 0, TRUE) == STATUS_INVALID_PARAMETER_1);
    CHECK(print(WK_DP_SYSTEM, 6, "filtered") == STATUS_SUCCESS && debugPrints == 0);
    CHECK(set(WK_DP_SYSTEM, 6, TRUE) == STATUS_SUCCESS);
    CHECK(query(WK_DP_SYSTEM, 0x40) == TRUE && query(WK_DP_SMSS, 6) == FALSE);
    CHECK(print(WK_DP_SYSTEM, 6, "%s:%u", "10% %x", 42u) == 1);
    CHECK(debugPrints == 1 && !strcmp(debugLine, "10% %x:42"));
    CHECK(invokeDebug(vprint, WK_DP_SYSTEM, 0x40, "%S", wide) == 1);
    CHECK(debugPrints == 2 && conversions == 1 && (unsigned char)debugLine[0] == 0xe9);
    CHECK(invokePrefix(prefix, "prefix ", WK_DP_SYSTEM, 6, "%s", "text") == 1);
    CHECK(debugPrints == 3 && !strcmp(debugLine, "prefix text"));
    CHECK(set(WK_DP_SYSTEM, 0x40, FALSE) == STATUS_SUCCESS && query(WK_DP_SYSTEM, 6) == FALSE);
    CHECK(invokeDebug(vprint, WK_DP_SYSTEM, 6, "filtered") == STATUS_SUCCESS && debugPrints == 3);
    CHECK(set(WK_DP_WIN2000, 0, FALSE) == STATUS_SUCCESS && query(WK_DP_SYSTEM, 0) == FALSE);
    CHECK(invokePrefix(prefix, NULL, WK_DP_WIN2000, 3, "%0513u", 4u) == 1);
    CHECK(debugPrints == 4 && strlen(debugLine) == WK_DEBUG_BYTES && debugLine[511] == '\n');
    CHECK(set(WK_DP_WIN2000, 0, TRUE) == STATUS_SUCCESS);
    CHECK(print(WK_DP_END, 3, "%Z", &counted) == 1);
    CHECK(debugPrints == 5 && debugBytes == sizeof(bytes) && !memcmp(debugLine, bytes, sizeof(bytes)));
    debugStatus = STATUS_UNSUCCESSFUL;
    CHECK(print(WK_DP_SYSTEM, 0, "sink error") == 1 && debugPrints == 6);
}

static DEVICE_OBJECT forwardDevice;
static KEVENT *forwardEvent;
static NTSTATUS dispatchStatus;
static unsigned forwardCalls, waitCalls;
static PIRP forwardedIrp;

VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    CHECK(type == NotificationEvent && !state);
    event->Signaled = state;
    forwardEvent = event;
}

LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    CHECK(event == forwardEvent && increment == IO_NO_INCREMENT && !wait);
    event->Signaled = TRUE;
    return 0;
}

static void completeForward(void)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(forwardedIrp);
    CHECK(next->CompletionRoutine(&forwardDevice, forwardedIrp, next->Context) ==
          STATUS_MORE_PROCESSING_REQUIRED);
}

NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    CHECK(device == &forwardDevice && next->MajorFunction == 0x0e);
    CHECK(next->Parameters.DeviceIoControl.IoControlCode == 0x1234);
    CHECK(next->CompletionRoutine && next->Context == forwardEvent &&
          next->Control == (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL));
    CHECK(!forwardEvent->Signaled);
    ++forwardCalls;
    forwardedIrp = irp;
    if (dispatchStatus != STATUS_PENDING) completeForward();
    return dispatchStatus;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
                               BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    CHECK(object == forwardEvent && reason == Executive && mode == KernelMode && !alertable && !timeout);
    CHECK(!forwardEvent->Signaled);
    ++waitCalls;
    completeForward();
    CHECK(forwardEvent->Signaled);
    return STATUS_SUCCESS;
}

static void checkForwardIrp(void)
{
    typedef BOOLEAN (NTAPI *FORWARD)(PDEVICE_OBJECT, PIRP);
    FORWARD forward = (FORWARD)WkXp2Lookup("IoForwardIrpSynchronously");
    IRP irp = { 0 };
    irp.Current = &irp.Stack[1];
    irp.CurrentLocation = 1;
    CHECK(!forward(&forwardDevice, &irp) && forwardCalls == 0 && waitCalls == 0);
    irp.CurrentLocation = 2;
    irp.Current->MajorFunction = 0x0e;
    irp.Current->Parameters.DeviceIoControl.IoControlCode = 0x1234;
    dispatchStatus = STATUS_UNSUCCESSFUL;
    CHECK(forward(&forwardDevice, &irp) && forwardCalls == 1 && waitCalls == 0);
    dispatchStatus = STATUS_PENDING;
    CHECK(forward(&forwardDevice, &irp) && forwardCalls == 2 && waitCalls == 1);
}

static unsigned callbackCalls;
static int callbackContext;

static NTSTATUS NTAPI completed(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    CHECK(device == &forwardDevice && context == &callbackContext);
    CHECK(irp->CurrentLocation == 2 && references == 1 && deviceReferences == 1);
    ++callbackCalls;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* A routine whose status equals the record's mark: the I/O manager reads only MORE_PROCESSING_REQUIRED, so the
 * entry gives it back as STATUS_SUCCESS. */
static NTSTATUS NTAPI completedMark(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp; (void)context;
    ++callbackCalls;
    return WK_XP_DROP_LEFT;
}

/* The worker must keep the driver reference until the completing thread has made the kernel's exchange, its
 * last act: a worker that runs first waits, with the reference held, until the record is marked. */
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    CHECK(mode == KernelMode && !alertable && interval->QuadPart == -10000 && !lockDepth);
    CHECK(references == 1 && delayedDrop && delayedDrop->Left != WK_XP_DROP_LEFT);
    ++delays;
    if (delays == 2) delayedDrop->Left = WK_XP_DROP_LEFT;
    return STATUS_SUCCESS;
}

LONG InterlockedExchange(volatile LONG *target, LONG value)
{
    LONG old = *target;
    *target = value;
    ++exchanges;
    return old;
}

static void runCompletionDrop(BOOLEAN early)
{
    PWORK_QUEUE_ITEM item = queuedDrop;
    WK_XP_COMPLETION_DROP *drop;
    CHECK(references == 1 && allocations == 1 && !deviceReferences && item);
    drop = item->Parameter;
    CHECK(drop->Left == WK_XP_DROP_LEFT && drop->Driver == &driver);
    queuedDrop = NULL;
    delays = 0;
    if (early) {   /* as if the worker ran before the completing thread reached the exchange */
        drop->Left = STATUS_SUCCESS;
        delayedDrop = drop;
    }
    item->WorkerRoutine(item->Parameter);
    delayedDrop = NULL;
    CHECK(delays == (early ? 2u : 0u));
    CHECK(!references && !allocations && !queuedDrop);
}

static void checkCompletionIrp(void)
{
    typedef NTSTATUS (NTAPI *SET)(PDEVICE_OBJECT, PIRP, PIO_COMPLETION_ROUTINE, PVOID,
                                BOOLEAN, BOOLEAN, BOOLEAN);
    SET set = (SET)WkXp2Lookup("IoSetCompletionRoutineEx");
    IRP irp = { 0 };
    PIO_STACK_LOCATION next = &irp.Stack[0];
    irp.Current = &irp.Stack[1];
    irp.CurrentLocation = irp.StackCount = 2;

    allocationsUntilFailure = 1;
    CHECK(set(&completionDevice, &irp, completed, &callbackContext, TRUE, TRUE, TRUE) ==
          STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!allocations && !references && !deviceReferences && !next->CompletionRoutine);
    CHECK(set(&completionDevice, &irp, completed, &callbackContext, FALSE, FALSE, TRUE) == STATUS_SUCCESS);
    CHECK(!WkN6TableRetire(FALSE) && references == 1 && !queuedDrop);
    CHECK(next->Control == (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL));
    irp.Cancel = TRUE;
    CHECK(next->CompletionRoutine(&forwardDevice, &irp, next->Context) == STATUS_MORE_PROCESSING_REQUIRED);
    CHECK(callbackCalls == 1 && exchanges == 1);
    runCompletionDrop(FALSE);

    irp.PendingReturned = TRUE;
    CHECK(set(&completionDevice, &irp, completed, &callbackContext, FALSE, TRUE, FALSE) == STATUS_SUCCESS);
    CHECK(next->CompletionRoutine(&forwardDevice, &irp, next->Context) == STATUS_SUCCESS);
    CHECK(irp.MarkedPending && callbackCalls == 1 && exchanges == 2);
    runCompletionDrop(TRUE);

    irp.PendingReturned = FALSE;
    CHECK(set(&completionDevice, &irp, completedMark, &callbackContext, TRUE, TRUE, TRUE) == STATUS_SUCCESS);
    CHECK(next->CompletionRoutine(&forwardDevice, &irp, next->Context) == STATUS_SUCCESS && exchanges == 3);
    CHECK(callbackCalls == 2);
    runCompletionDrop(FALSE);

    allocationsUntilFailure = 2;
    CHECK(set(&completionDevice, &irp, completed, &callbackContext, TRUE, TRUE, TRUE) ==
          STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!allocations && !references && !deviceReferences && !queuedDrop);
}

int main(void)
{
    PVOID hold, hold2;
    UNICODE_STRING wide;
    static WCHAR text[] = L"Table600Name", bad[] = { 'A', 0x100, 0 };

    /* The first lookup alone sets the backend up (a path that never asked WkN6TableReady). */
    WkN6TableAttach(&driver);
    CHECK(WkXp2Lookup("Table600Name") == &tableValue && setLookups == 1 && holdsSet == 1);
    WkN6TableDetach();
    CHECK(clearedLookups == 1 && holdsCleared == 1);
    setLookups = holdsSet = clearedLookups = holdsCleared = 0;

    /* Attach and a Retire before any lookup touch no lock (the backend is not set up). */
    WkN6TableAttach(&driver);
    CHECK(WkN6TableRetire(FALSE) && !setLookups);
    WkN6TableDetach();
    CHECK(!clearedLookups && !holdsCleared);

    /* Seed one filter value before attach sets the masks and lookup sets up the backend. */
    debugKeyPresent = TRUE;
    WkN6TableAttach(&driver);
    CHECK(!ready && WkN6TableReady() && ready && setLookups == 1);   /* once, at the bind */
    CHECK(WkXp2Lookup("Table600Name") == &tableValue);
    CHECK(WkXp2Lookup("MmBadPointer") == &badPointerValue);
    CHECK(setLookups == 1 && holdsSet == 1 && holdFn && releaseFn);
    CHECK(WkXp2Lookup("SupplementName") == &supplementValue);
    CHECK(WkXp2Lookup("IoAllocateWorkItem") == &workFamily);      /* the family comes first, ahead of the system */
    CHECK(WkN6TableOverride("IoAllocateWorkItem") == &workFamily && WkN6TableOverride("Other") == NULL);
    CHECK(WkXp2Lookup("KeNumberProcessors") == &dataCell);
    CHECK(WkXp2Lookup("MmGetSystemRoutineAddress") == (PVOID)WkN6TableGetRoutine);   /* the lookup of the lookup is the table's */
    CHECK(WkXp2Lookup("NoSuchNameAnywhere") == NULL);
    CHECK(setLookups == 1);
    wide.Buffer = wmiWideName;
    wide.Length = sizeof(wmiWideName) - sizeof(WCHAR);
    wide.MaximumLength = sizeof(wmiWideName);
#ifdef WKN6_NDIS50
    CHECK(WkXp2Lookup("NativeName") == &nativeValue);
    CHECK(WkXp2Lookup("IoWMIQueryAllData") == &svcValue && WkXp2Lookup("_vsnwprintf") == &rtlValue);
    CHECK(WkXp2Lookup("RtlRandomEx") == NULL);                       /* none of these fake tables holds it */
    CHECK(systemAsks == 0 && nativeAsks > 0);
    {
        typedef NTSTATUS (NTAPI *WMI_REGISTER)(PDEVICE_OBJECT, ULONG);
        WMI_REGISTER bind = (WMI_REGISTER)WkN6TableOverride(wmiName);
        PDEVICE_OBJECT block = (PDEVICE_OBJECT)wppControlBlock;
        unsigned asked = nativeAsks;

        CHECK(bind && bind != nativeWmiRegister);
        CHECK(WkXp2Lookup(wmiName) == (PVOID)bind);
        CHECK(WkN6TableGetRoutine(&wide) == (PVOID)bind);
        CHECK(bind(block, 0x80010001UL) == STATUS_SUCCESS); /* WPP registration */
        CHECK(bind(block, 0x80000002UL) == STATUS_SUCCESS); /* WPP cleanup of the same block */
        CHECK(wmiCalls == 0 && nativeAsks == asked);
        wmiAction = 1;
        CHECK(bind(&wmiDevice, wmiAction) == STATUS_UNSUCCESSFUL && wmiCalls == 1);
        wmiAction = 2;
        CHECK(bind(&wmiDevice, wmiAction) == STATUS_UNSUCCESSFUL && wmiCalls == 2);
        wmiAction = 4;
        CHECK(bind(&wmiDevice, wmiAction) == STATUS_UNSUCCESSFUL && wmiCalls == 3);
        wmiMissing = 1;
        CHECK(bind(&wmiDevice, wmiAction) == STATUS_NOT_SUPPORTED && wmiCalls == 3);
    }
#else
    /* The system is asked behind the guard only: a name below the first system export is never asked. */
    {
        unsigned asked = systemAsks;
        CHECK(WkXp2Lookup("A0") == NULL && systemAsks == asked);
        CHECK(WkXp2Lookup("NativeName0000") == &nativeValue && systemAsks == asked + 1);
        CHECK(WkXp2Lookup("IoWMIQueryAllData") == NULL);            /* the services' table is the 2000 build's */
        CHECK(systemAsks == asked + 2);
        CHECK(WkN6TableOverride(wmiName) == NULL);
        CHECK(WkXp2Lookup(wmiName) == &nativeValue && systemAsks == asked + 3);
        CHECK(WkN6TableGetRoutine(&wide) == &nativeValue && systemAsks == asked + 4);
        /* A name the guard refuses, which XP exports (DbgPrintEx), is read from the kernel's export table and the
         * system is not asked; one no export table holds stays unresolved. */
        asked = systemAsks;
        nativeXp = 1;
        CHECK(WkXp2Lookup("DbgPrintEx") == &nativeValue && systemAsks == asked && nativeAsks > 0);
        nativeXp = 0;
    }
#endif

    checkExtLookup();
    checkResolvedCsq();
    checkXpLookup();
    checkVersionAndAtomic();
    checkDebugProviders();
    checkInterruptSpinLock();
    checkForwardIrp();
    checkCompletionIrp();

    /* The runtime lookup is the same function over a wide name. */
    wide.Buffer = text; wide.Length = sizeof(L"Table600Name") - sizeof(WCHAR); wide.MaximumLength = wide.Length + 2;
    CHECK(WkN6TableGetRoutine(&wide) == &tableValue);
    wide.Buffer = bad; wide.Length = 2 * sizeof(WCHAR);
    CHECK(WkN6TableGetRoutine(&wide) == NULL && WkN6TableGetRoutine(NULL) == NULL);

    /* Items: the hold is the worker's reference on the driver, taken under the caller's lock; release takes the
     * lock itself and answers the driver the worker drops last. */
    hold = queueItem();
    hold2 = queueItem();
    CHECK(hold && hold2 && references == 2 && !lockDepth);
    CHECK(releaseFn(hold) == &driver && !lockDepth);
    /* An unload that finds one still pending keeps the images; admission stays open for a follow-up item. */
    CHECK(!WkN6TableRetire(FALSE));
    hold = queueItem();
    CHECK(hold != NULL);
    CHECK(releaseFn(hold2) == &driver);
    CHECK(releaseFn(hold) == &driver);
    CHECK(!WkN6TableRetire(TRUE));                                  /* a failed entry that queued an item keeps WKN6 */
    CHECK(WkN6TableRetire(FALSE));                                       /* drained: closed for good */
    CHECK(holdFn(NULL) == NULL && references == 3);                 /* refused, no reference taken */
    WkN6TableDetach();
    CHECK(holdsCleared == 1 && clearedLookups == 1 && holdFn == NULL);
    printf("wkn6xp2_test: %u checks, 0 failures\n", checks);
    return 0;
}
