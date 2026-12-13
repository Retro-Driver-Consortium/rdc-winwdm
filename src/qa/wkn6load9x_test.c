/* Host test of WKN6R.SYS's loader pieces (design record 0119, sections 4.3
 * and 4.8): the local kernel forms, the companion resolver's refusal of
 * ndis.sys names outside the layer, the image name rules, the level probe and
 * the unresolved-import record, loader lifetime with deferred drops and the
 * record 0150 bind over a synthetic PE.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>

#define NTSYSAPI
#define OBJ_KERNEL_HANDLE 0x200
#define KEY_READ 0x20019
#ifndef STATUS_DRIVER_UNABLE_TO_LOAD
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xc000036b)
#endif
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008)
#endif
#ifndef STATUS_OBJECT_PATH_NOT_FOUND
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003a)
#endif
#ifndef STATUS_OBJECT_PATH_SYNTAX_BAD
#define STATUS_OBJECT_PATH_SYNTAX_BAD ((NTSTATUS)0xc000003b)
#endif
#define WK6L9_API

BOOLEAN NTAPI WkN6Sys9xInsertPrivateDpc(PKDPC dpc, PVOID first, PVOID second)
{
    (void)dpc; (void)first; (void)second;
    return FALSE;
}

static char console[2048];
static unsigned consoleLength;
static void testOutByte(unsigned short port, unsigned char value)
{
    assert(port == 0xe9);
    if (consoleLength + 1 < sizeof(console)) console[consoleLength++] = (char)value;
}

static const char *levelAnswer;
static char lastSymbol[256];
static unsigned finds;
PVOID WkN51NativeProbe(unsigned operation, PVOID lease, const char *symbol);

/* The two MSVC helper forms (ndis/wkn6lmath.h) are naked x86 assembly the
 * host compiler does not build; their table rows point here. */
static void localAulldvrm(void) { }
static void localChkstk(void) { }

static unsigned callsThroughEntryMacro;
#ifdef WK_W120_THREAD_ROUTE_0150
static NTSTATUS fixtureEntry(void *, PDRIVER_OBJECT, PUNICODE_STRING);
#define WKN6_CALL_ENTRY(address, object, path) \
    (++callsThroughEntryMacro, fixtureEntry(address, object, path))
#else
#define WKN6_CALL_ENTRY(address, object, path) \
    (++callsThroughEntryMacro, ((VENDOR_ENTRY)(address))(object, path))
#endif
#include "../rt/rtsha256.h"
static void fixtureSha256(const void *, size_t, unsigned char [32]);
#define WkSha256 fixtureSha256
#ifdef WK_W120_THREAD_ROUTE_0150
/* Keep the host DDK's declarations separate from the unused x86 intrinsics. */
#define WkCcSaveDisable fixtureSaveDisable
#define WkCcRestore fixtureRestore
#define WkCcHasXadd fixtureHasXadd
#include "../kernel/wkcc.h"
#undef WkCcSaveDisable
#undef WkCcRestore
#undef WkCcHasXadd
#endif
#define WkCcOutByte testOutByte
#define WK6L9_TEST
#include "../ndis/wkn6load9x.c"
#undef WkCcOutByte
#undef WkSha256

static unsigned checks;
#define CHECK(x) do { ++checks; assert(x); } while (0)

static int dummyCell;
#ifdef WK_W120_THREAD_ROUTE_0150
static int nativeWaitTarget, providerWaitTarget, nativeWaitAvailable;
static DEVICE_OBJECT entryDevice;
static int failStartedEntry;
static UCHAR *routeFixture;
static unsigned mapAttempts, delayCalls;
static int failMapping, eventAfterDelay;
#define FIXTURE_ENTRY_RVA 0x1700
#define FIXTURE_MAP_SIZE 0x37e000
static unsigned deletedEntryDevice;
static KEVENT ownerEvent;
static ULONG stoppingCount;
static unsigned stoppingCalls;
static int stoppingNoEvent;
static unsigned routeAnswer, routeStoppingAvailable, routeTableProbes;
static WKW120_ROUTE_THREAD_TABLE_V1 fakeRouteTable;
void WK_CDECL WkN6RKeWaitEntry(void) { }
static ULONG NTAPI fakeStopping(ULONG_PTR owner, PKEVENT *event);
#endif
static const WCHAR *driverDescValue;
static unsigned driverDescQueries;
static WKW120_KMDF_ADOPTED_CALL adoptedEntry;
static int seRegistration, meSafeQuery;
static int nativeOpenAvailable;
static const char *windowsDirectory;
static KIRQL testIrql;
static VOID NTAPI fakeOpenFile(WKN6_STATUS *, PVOID *, unsigned *, PUNICODE_STRING, PHYSICAL_ADDRESS);

static int testSePages, poolNativeAvailable, poolOwns, poolRefuse;
static unsigned poolNativeAllocations, poolNativeFrees;
static unsigned leaseCloses, imageReturns;
static int withdrawalPending;
static PVOID dropOnStop;
static unsigned objectReferences;
static PVOID lastReferenced;
static DEVICE_OBJECT testWorkDevice;
static UCHAR entryImage[0x400];
static int entryFixture;
static unsigned listenerStops;
static int listenerBusy;
static ULONG poolTag;
static POOL_TYPE poolType;
static SIZE_T poolSize;
static char nativeBlock, pageBlock;

static int poolNativeRefuse;
static PVOID NTAPI fakePoolAllocate(POOL_TYPE pool, SIZE_T size)
{
    if (poolNativeRefuse) return NULL;
    ++poolNativeAllocations;
    poolType = pool;
    poolSize = size;
    poolTag = 0;
    return &nativeBlock;
}

static PVOID NTAPI fakePoolAllocateWithTag(POOL_TYPE pool, SIZE_T size, ULONG tag)
{
    PVOID result = fakePoolAllocate(pool, size);
    poolTag = tag;
    return result;
}

static VOID NTAPI fakePoolFree(PVOID address)
{
    CHECK(address == &nativeBlock);
    ++poolNativeFrees;
    poolTag = 0;
}

static VOID NTAPI fakePoolFreeWithTag(PVOID address, ULONG tag)
{
    fakePoolFree(address);
    poolTag = tag;
}

static const WKPB_ENTRY testPoolNative[] = {
    { "ntoskrnl.exe!ExAllocatePool", (PVOID)fakePoolAllocate },
    { "ntoskrnl.exe!ExAllocatePoolWithTag", (PVOID)fakePoolAllocateWithTag },
    { "ntoskrnl.exe!ExFreePool", (PVOID)fakePoolFree },
    { "ntoskrnl.exe!ExFreePoolWithTag", (PVOID)fakePoolFreeWithTag }
};

/* A companion the system's loader refused (job shots4965-me-a2), and the
 * driver's Flags when the work device was deleted. */
static int companionRefused;
static ULONG deleteFlags;

PVOID WkN51NativeProbe(unsigned operation, PVOID lease, const char *symbol)
{
    if (operation == WK51_REMOVAL_LISTEN) {
        CHECK(!lease && !symbol);
        ++listenerStops;
        return listenerBusy ? NULL : &dummyCell;
    }
    if (operation == WK51_KMDF_ADOPTED_ENTRY_V1) return (PVOID)adoptedEntry;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture) {
        switch (operation) {
        case WK51_NATIVE_OPEN:
            CHECK(!lease && !strcmp(symbol, "FIXTURE.SYS.W51.SYS"));
            return &dummyCell;
        case WK51_IMAGE_START:
            CHECK(lease == &dummyCell);
            return routeFixture;
        case WK51_IMAGE_END:
            CHECK(lease == &dummyCell);
            return routeFixture + ROUTE_IMAGE_SIZE;
        case WK51_IMAGE_SECTION_BYTES:
            CHECK(lease == &dummyCell && (const UCHAR *)symbol == routeFixture);
            return (PVOID)(ULONG_PTR)ROUTE_IMAGE_SIZE;
        case WK51_NATIVE_CLOSE:
            CHECK(lease == &dummyCell && !image);
            ++leaseCloses;
            return NULL;
        }
    }
    if (operation == WK51_ROUTE_THREAD_TABLE_V1) {
        CHECK(lease && !symbol);
        ++routeTableProbes;
        *(const WKW120_ROUTE_THREAD_TABLE_V1 **)lease =
            routeAnswer == WKW120_ROUTE_THREAD_READY ? &fakeRouteTable : NULL;
        return (PVOID)(ULONG_PTR)routeAnswer;
    }
    if (operation == WK51_ROUTE_THREAD_STOPPING_V1)
        return routeStoppingAvailable ? (PVOID)fakeStopping : NULL;
#endif
    if (operation == WK51_NDIS_LEVEL) return (PVOID)levelAnswer;
    if (operation == WK51_NATIVE_DIRECTORY) return (PVOID)windowsDirectory;
    if (operation == WK51_SE_REGISTRATION) return (PVOID)(ULONG_PTR)seRegistration;
    if (operation == WK51_NATIVE_SAFE_QUERY) return meSafeQuery ? &dummyCell : NULL;
    if (entryFixture) {
        if (operation == WK51_NATIVE_OPEN) {
            CHECK(!lease && !strcmp(symbol, "test.sys.W51.SYS"));
            return companionRefused ? NULL : entryImage;
        }
        if (operation == WK51_IMAGE_START) return entryImage;
        if (operation == WK51_IMAGE_END) return entryImage + sizeof(entryImage);
        if (operation == WK51_IMAGE_SECTION_BYTES) return (PVOID)(ULONG_PTR)sizeof(entryImage);
    }
    if (operation == WK51_NATIVE_CLOSE) {
        CHECK(lease && !image && imageReturns == leaseCloses + 1);
        if (!entryFixture) CHECK(nativePool[LOCAL_FREE] == (PVOID)fakePoolFree);
        ++leaseCloses;
        return NULL;
    }
    if (operation == WK51_NATIVE_FIND) {
        unsigned i;
        assert(lease);
        ++finds;
        assert(strlen(symbol) < sizeof(lastSymbol));
        strcpy(lastSymbol, symbol);
#ifdef WK_W120_THREAD_ROUTE_0150
        if (!strcmp(symbol, "ntoskrnl.exe!KeWaitForSingleObject"))
            return nativeWaitAvailable ? &nativeWaitTarget : NULL;
#endif
        if (!strcmp(symbol, "ndis.sys!NdisOpenFile"))
            return nativeOpenAvailable ? (PVOID)fakeOpenFile : NULL;
        for (i = 0; i < sizeof(testPoolNative) / sizeof(testPoolNative[0]); ++i)
            if (!strcmp(symbol, testPoolNative[i].Name))
                return poolNativeAvailable ? testPoolNative[i].Address : NULL;
        return &dummyCell;
    }
    return NULL;
}

/* Glue and loader names the unit pieces do not reach. */
WKN6_STATUS WkN6SysStart(PDEVICE_OBJECT d)
{
#ifdef WK_W120_THREAD_ROUTE_0150
    if (failStartedEntry) {
        CHECK(d == &entryDevice);
        return STATUS_UNSUCCESSFUL;
    }
#endif
    (void)d;
    return 0;
}
int WkN6SysStop(void)
{
    if (withdrawalPending || !WkN6Sys9xListenRemoval(NULL, 0)) return 0;
    if (dropOnStop) {
        localDereferenceDeferDelete(dropOnStop);
        dropOnStop = NULL;
    }
    return 1;
}
int WkN6Sys9xSePages(void) { return testSePages; }
int WkN6Sys9xTryPool(POOL_TYPE pool, SIZE_T size, PVOID *result)
{
    if (!testSePages) return 0;
    if (pool != NonPagedPool || size < 4096 || testIrql != PASSIVE_LEVEL) return 0;
    *result = poolRefuse ? NULL : &pageBlock;
    poolOwns = !poolRefuse;
    return 1;
}
int WkN6Sys9xTryFree(PVOID address)
{
    if (!testSePages) return 0;
    if (!poolOwns || address != &pageBlock) return 0;
    poolOwns = 0;
    return 1;
}
/* The glue's record of live blocks (wkn6rlive.h), as a small set. */
static PVOID liveSet[8];
static PVOID liveFreed[8];
static unsigned liveRefused, livePassed, liveAdds, liveFreedAt;
static unsigned liveZero;
void WkN6Sys9xLiveAdd(PVOID address, int zero)
{
    if (zero & 1) ++liveZero;
    unsigned i;
    if (!address) return;
    ++liveAdds;
    for (i = 0; i < sizeof(liveSet) / sizeof(liveSet[0]); ++i)
        if (!liveSet[i]) {
            liveSet[i] = address;
            return;
        }
    CHECK(0);
}
/* The reserve behind the pool wrappers: one block, handed out above
 * PASSIVE_LEVEL when the pool refuses. */
static char reserveBlock;
static int reserveOut;
PVOID WkN6Sys9xReserveFallback(SIZE_T bytes)
{
    (void)bytes;
    if (testIrql == PASSIVE_LEVEL || reserveOut) return NULL;
    reserveOut = 1;
    return &reserveBlock;
}
/* Inside the reserve: kept from the native free; given back only when the
 * live record took the free. */
int WkN6Sys9xReserveFree(PVOID address, int live)
{
    if (address != &reserveBlock) return 0;
    if (live) reserveOut = 0;
    return 1;
}
/* Frees held while an initialize runs: off unless a test turns it on. */
static int holdOn;
static WKN6_SYS9X_HELD_FREE heldFree;
static PVOID heldAddress;
static ULONG_PTR heldOne, heldTwo;
int WkN6Sys9xHoldFree(WKN6_SYS9X_HELD_FREE free, PVOID address, ULONG_PTR one, ULONG_PTR two)
{
    if (!holdOn || heldFree) return 0;
    heldFree = free;
    heldAddress = address;
    heldOne = one;
    heldTwo = two;
    return 1;
}
int WkN6Sys9xHeld(PVOID address)
{
    return heldFree && heldAddress == address;
}
/* Recorded: passed on; among the recent frees: refused; else passed on. */
int WkN6Sys9xLiveTake(PVOID address)
{
    unsigned i;
    if (!address) return 0;
    for (i = 0; i < sizeof(liveSet) / sizeof(liveSet[0]); ++i)
        if (liveSet[i] == address) {
            liveSet[i] = NULL;
            liveFreed[liveFreedAt++ % 8] = address;
            return 1;
        }
    for (i = 0; i < sizeof(liveFreed) / sizeof(liveFreed[0]); ++i)
        if (liveFreed[i] == address) {
            ++liveRefused;
            return 0;
        }
    ++livePassed;
    liveFreed[liveFreedAt++ % 8] = address;
    return 1;
}
VOID WkN6SysReadSetup(void) { }
int WkN6SysSelectResolver(const char *const *n, unsigned c, const WKPB_RESOLVER *a, WKPB_RESOLVER *b)
{
    static const WKPB_ENTRY registration = { "NdisMRegisterMiniportDriver", &dummyCell };
    (void)a;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture) {
        CHECK(c == 1 && !strcmp(n[0], registration.Name));
        *b = (WKPB_RESOLVER){ "ndis.sys", &registration, 1, NULL, NULL };
        return 1;
    }
#endif
    CHECK(entryFixture && c == 1 && !strcmp(n[0], registration.Name));
    *b = (WKPB_RESOLVER){ "ndis.sys", &registration, 1, NULL, NULL };
    return 1;
}
VOID WkN6SysDriverEntryComplete(PDRIVER_OBJECT o, NTSTATUS s)
{
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture || failStartedEntry) return;
#endif
    CHECK(entryFixture && o == testWorkDevice.DriverObject && s == STATUS_UNSUCCESSFUL);
}
NTSTATUS IoCreateDevice(PDRIVER_OBJECT o, ULONG e, PUNICODE_STRING n, ULONG t, ULONG c, BOOLEAN x, PDEVICE_OBJECT *d)
{
    (void)e; (void)n; (void)t; (void)c; (void)x;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (failStartedEntry || routeFixture) {
        *d = &entryDevice;
        return STATUS_SUCCESS;
    }
#endif
    CHECK(entryFixture);
    memset(&testWorkDevice, 0, sizeof(testWorkDevice));
    testWorkDevice.DriverObject = o;
    *d = &testWorkDevice;
    return STATUS_SUCCESS;
}
VOID IoDeleteDevice(PDEVICE_OBJECT d)
{
#ifdef WK_W120_THREAD_ROUTE_0150
    if (d == &entryDevice) {
        ++deletedEntryDevice;
        return;
    }
#endif
    CHECK(d == &testWorkDevice && !d->Deleted);
    deleteFlags = d->DriverObject ? d->DriverObject->Flags : 0;
    d->Deleted = 1;
}
PVOID ExAllocatePoolWithTag(POOL_TYPE p, SIZE_T b, ULONG t)
{
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture && p == NonPagedPool && b == FIXTURE_MAP_SIZE) {
        ++mapAttempts;
        if (failMapping) return NULL;
    }
#endif
    (void)p; (void)t;
    return malloc(b);
}
VOID ExFreePool(PVOID p)
{
    if (p == image) ++imageReturns;
    free(p);
}
/* VMM calls for the image's own pages. */
static void *vmmRaw;
static ULONG vmmPages, vmmFrees, vmmFreeHandle, vmmPteReads;
static int vmmRefuse, vmmMisalign, vmmBadPte, vmmFreeFail;
ULONG WK_CDECL WkN6RVmmPageAllocate(ULONG pages, PVOID *base)
{
    CHECK(pages && !vmmRaw);
    vmmPages = pages;
    vmmPteReads = 0;
    *base = (PVOID)(ULONG_PTR)1;         /* EDX is undefined on failure */
    if (vmmRefuse) return 0;
    vmmRaw = malloc(pages * 0x1000UL + 0x1000UL);
    CHECK(vmmRaw);
    *base = (PVOID)((((ULONG_PTR)vmmRaw + 0xfffUL) & ~(ULONG_PTR)0xfffUL) + (vmmMisalign ? 8 : 0));
    return 0x5a5a;
}
ULONG WK_CDECL WkN6RVmmPageFree(ULONG handle, ULONG flags)
{
    CHECK(handle == 0x5a5a && !flags && vmmRaw);
    ++vmmFrees;
    vmmFreeHandle = handle;
    if (vmmFreeFail) return 0;
    free(vmmRaw);
    vmmRaw = NULL;
    return 1;
}
ULONG WK_CDECL WkN6RVmmCopyPtes(ULONG page, ULONG count, PULONG pte, ULONG flags)
{
    ULONG firstPage = (ULONG)(((ULONG_PTR)vmmRaw + 0xfffUL) >> 12);
    CHECK(vmmRaw && !vmmMisalign && count == 1 && !flags);
    CHECK(vmmPteReads < vmmPages && page == firstPage + vmmPteReads);
    *pte = vmmBadPte && vmmPteReads == 1 ? 0x265 : 0x267;
    ++vmmPteReads;
    return 1;
}
PVOID WkCngTestAllocate(ULONG bytes) { return malloc(bytes); }
VOID WkCngTestFree(PVOID p) { free(p); }
VOID RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR t)
{ USHORT n = 0; if (t) while (t[n]) ++n; s->Buffer = (PWSTR)t; s->Length = (USHORT)(n * 2); s->MaximumLength = (USHORT)(n * 2 + 2); }
NTSTATUS ZwOpenKey(PHANDLE k, ACCESS_MASK a, POBJECT_ATTRIBUTES o)
{
    (void)a; (void)o;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture) {
        *k = &dummyCell;
        return STATUS_SUCCESS;
    }
#endif
    CHECK(entryFixture);
    *k = &dummyCell;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryValueKey(HANDLE k, PUNICODE_STRING n, KEY_VALUE_INFORMATION_CLASS c, PVOID i, ULONG l, PULONG r)
{
    static const WCHAR keyword[] = L"DriverDesc", imageKeyword[] = L"WkNdis6Image";
    const WCHAR *text;
    KEY_VALUE_PARTIAL_INFORMATION *value = i;
    ULONG chars = 0;
    if (k != &dummyCell) return STATUS_UNSUCCESSFUL;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeFixture && n->Length == sizeof(L"WkNdis6Image") - sizeof(WCHAR) &&
        !memcmp(n->Buffer, L"WkNdis6Image", n->Length)) {
        text = L"FIXTURE.SYS";
    } else
#endif
    if (n->Length == sizeof(keyword) - sizeof(WCHAR) && !memcmp(n->Buffer, keyword, n->Length)) {
        ++driverDescQueries;
        text = driverDescValue;
    } else if (entryFixture && n->Length == sizeof(imageKeyword) - sizeof(WCHAR) &&
               !memcmp(n->Buffer, imageKeyword, n->Length)) {
        text = L"test.sys";
    } else {
#ifdef WK_W120_THREAD_ROUTE_0150
        if (routeFixture) return STATUS_OBJECT_NAME_NOT_FOUND;
#endif
        return entryFixture ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_UNSUCCESSFUL;
    }
    CHECK(c == KeyValuePartialInformation);
    if (!text) return STATUS_OBJECT_NAME_NOT_FOUND;
    while (text[chars]) ++chars;
    *r = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + (chars + 1) * sizeof(WCHAR);
    if (l < *r) return STATUS_BUFFER_TOO_SMALL;
    value->Type = REG_SZ;
    value->DataLength = (chars + 1) * sizeof(WCHAR);
    memcpy(value->Data, text, value->DataLength);
    return STATUS_SUCCESS;
}
NTSTATUS ZwClose(HANDLE k) { (void)k; return 0; }
KIRQL KeGetCurrentIrql(VOID) { return testIrql; }

/* The stall form's kernel calls: the clock advances by each stall unless
 * frozen, and a delay is recorded with its level and interval. */
static ULONGLONG testClock;
static int clockFrozen, stallTesting;
static ULONG stalledMicroseconds;
static unsigned stallDelays;
static LONGLONG stallDelayInterval;
VOID KeStallExecutionProcessor(ULONG microseconds)
{
    stalledMicroseconds += microseconds;
    if (!clockFrozen) testClock += (ULONGLONG)microseconds * 10;
}
ULONGLONG KeQueryInterruptTime(VOID) { return testClock; }
static NTSTATUS stallDelay(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    CHECK(stallTesting && mode == KernelMode && !alertable && KeGetCurrentIrql() == PASSIVE_LEVEL);
    stallDelayInterval = interval->QuadPart;
    ++stallDelays;
    testClock += 10000;    /* the wait itself takes time */
    return STATUS_SUCCESS;
}
#ifndef WK_W120_THREAD_ROUTE_0150
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    return stallDelay(mode, alertable, interval);
}
#endif

VOID KeRaiseIrql(KIRQL to, PKIRQL old)
{
    CHECK(to >= testIrql);
    *old = testIrql;
    testIrql = to;
}

/* The deferred dereference's kernel calls: drops counted, queued items kept
 * for the test to run as the delayed queue would. */
static unsigned drops, queuedCount;
static PVOID lastDropped;
static PWORK_QUEUE_ITEM queuedItems[LOCAL_DEFER_ITEMS + 1];
LONG InterlockedExchange(volatile LONG *p, LONG v)
{
    LONG old = *p;
    *p = v;
    return old;
}
LONG ObfReferenceObject(PVOID object)
{
    ++objectReferences;
    lastReferenced = object;
    return 0;
}
LONG ObfDereferenceObject(PVOID object)
{
    ++drops;
    lastDropped = object;
    return 0;
}
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(type == DelayedWorkQueue && queuedCount <= LOCAL_DEFER_ITEMS && item->WorkerRoutine);
    queuedItems[queuedCount++] = item;
}
NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s, BOOLEAN allocate)
{
    unsigned i;
    CHECK(!allocate && s->Length + 1 == s->MaximumLength && !s->Buffer[s->Length]);
    CHECK((s->Length + 1) * sizeof(WCHAR) <= d->MaximumLength);
    for (i = 0; i < s->Length; ++i) d->Buffer[i] = (unsigned char)s->Buffer[i];
    d->Buffer[i] = 0;
    d->Length = (USHORT)(i * sizeof(WCHAR));
    return STATUS_SUCCESS;
}

/* One processor's DPC queue, first in first out, run by the wait. */
static PKDPC dpcHead, dpcTail;
static unsigned dpcRuns, waits;
static PKDPC lastRun;
VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    memset(dpc, 0, sizeof(*dpc));
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
}
BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2)
{
    if (dpc->Inserted) return FALSE;
    dpc->Inserted = 1;
    dpc->SystemArgument1 = a1;
    dpc->SystemArgument2 = a2;
    dpc->Next = NULL;
    if (dpcTail) dpcTail->Next = dpc; else dpcHead = dpc;
    dpcTail = dpc;
    return TRUE;
}
VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    event->Type = (int)type;
    event->Signaled = state;
}
LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    LONG old = event->Signaled;
    (void)increment; (void)wait;
    event->Signaled = 1;
    return old;
}
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable,
    PLARGE_INTEGER timeout)
{
    PKEVENT event = object;
    assert(reason == Executive && mode == KernelMode && !alertable && !timeout);
    ++waits;
    while (!event->Signaled && dpcHead) {
        PKDPC dpc = dpcHead;
        dpcHead = dpc->Next;
        if (!dpcHead) dpcTail = NULL;
        dpc->Inserted = 0;
        ++dpcRuns;
        lastRun = dpc;
        dpc->DeferredRoutine(dpc, dpc->DeferredContext, dpc->SystemArgument1, dpc->SystemArgument2);
    }
    assert(event->Signaled);
    return STATUS_SUCCESS;
}

static void randomForm(void)
{
    ULONG seed = 0, previous, value;
    unsigned i;
    /* Park and Miller: 16807 from 1, then the published 10,000th value. */
    value = localRandomEx(&seed);
    CHECK(value == 16807 && seed == 16807);
    seed = 1;
    for (i = 0; i < 10000; ++i) value = localRandomEx(&seed);
    CHECK(value == 1043618065UL && seed == value);
    seed = 0x7fffffffUL;                 /* outside the domain: moved in */
    value = localRandomEx(&seed);
    CHECK(value == 16807);
    seed = 0xffffffffUL;                 /* high bit ignored, then moved in */
    value = localRandomEx(&seed);
    CHECK(value == 16807);
    for (i = 0, seed = 12345; i < 1000; ++i) {
        previous = seed;
        value = localRandomEx(&seed);
        CHECK(value <= 0x7ffffffeUL && value == seed && value != previous);
    }
}

static void wmiForms(void)
{
    PVOID object = (PVOID)1;
    ULONG size = 4;
    CHECK(localWmiOpenBlock(NULL, 0, &object) == WK6L9_STATUS_WMI_GUID_NOT_FOUND && !object);
    CHECK(localWmiOpenBlock(NULL, 0, NULL) == WK6L9_STATUS_WMI_GUID_NOT_FOUND);
    CHECK(localWmiQueryAllData(NULL, &size, NULL) == STATUS_INVALID_HANDLE && size == 4);
}

/* The forms for the 98 and Me Wi-Fi import plan (record 0122, section 5.1). */
static unsigned earlierRuns;
static VOID NTAPI earlierDpc(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc; (void)first; (void)second;
    CHECK(context == &earlierRuns && waits == 1);
    ++earlierRuns;
}

static void wifiForms(void)
{
    static const char *const names[] = {
        "IoWMIOpenBlock", "IoWMIQueryAllData", "RtlRandomEx", "_aulldvrm", "_chkstk",
        "KeFlushQueuedDpcs", "KeRegisterBugCheckReasonCallback", "KeDeregisterBugCheckReasonCallback",
        "KeGetCurrentProcessorNumberEx", "IoVolumeDeviceToDosName", "ObDereferenceObjectDeferDelete",
        "memcmp"
    };
    WK6L9_PROCESSOR_NUMBER number;
    KDPC first, second;
    unsigned i;
    UCHAR component[] = "x";
    CHECK(WkN6RLocalCount == sizeof(names) / sizeof(names[0]));
    for (i = 0; i < WkN6RLocalCount; ++i) CHECK(!strcmp(WkN6RLocal[i].Name, names[i]) && WkN6RLocal[i].Address);
    CHECK(WkN6RLocal[3].Address == (PVOID)localAulldvrm && WkN6RLocal[4].Address == (PVOID)localChkstk);

    /* One processor: group 0, number 0, the reserved byte cleared. */
    number.Group = 7; number.Number = 9; number.Reserved = 5;
    CHECK(localGetCurrentProcessorNumberEx(&number) == 0 && !number.Group && !number.Number && !number.Reserved);
    CHECK(localGetCurrentProcessorNumberEx(NULL) == 0);
    CHECK(WkN6RLocal[8].Address == (PVOID)localGetCurrentProcessorNumberEx);

    /* A bug-check reason record is refused; its deregistration finds none. */
    CHECK(!localRegisterBugCheckReason(&first, (PVOID)earlierDpc, 1, component));
    CHECK(!localDeregisterBugCheckReason(&first));

    /* The flush returns once every DPC queued before it has run, its own
     * marker last; with none queued only the marker runs. */
    KeInitializeDpc(&first, earlierDpc, &earlierRuns);
    KeInitializeDpc(&second, earlierDpc, &earlierRuns);
    CHECK(KeInsertQueueDpc(&first, NULL, NULL) && KeInsertQueueDpc(&second, NULL, NULL));
    localFlushQueuedDpcs();
    CHECK(waits == 1 && earlierRuns == 2 && dpcRuns == 3 && !dpcHead && !dpcTail);
    CHECK(lastRun != &first && lastRun != &second);
    localFlushQueuedDpcs();
    CHECK(waits == 2 && earlierRuns == 2 && dpcRuns == 4 && !dpcHead);
}

/* Realtek's rt86win7.sys forms (record 0119, section 4.3). */
static void realtekForms(void)
{
    UNICODE_STRING dos;
    WCHAR text[4] = { 'x', 0, 0, 0 };
    int objects[LOCAL_DEFER_ITEMS + 2];
    unsigned i;
    KIRQL saved = testIrql;
    CHECK(WkN6RLocal[9].Address == (PVOID)localVolumeDeviceToDosName);
    CHECK(WkN6RLocal[10].Address == (PVOID)localDereferenceDeferDelete);

    /* No mount manager: object name not found, the caller's string as it was. */
    dos.Buffer = text; dos.Length = 2; dos.MaximumLength = 8;
    CHECK(localVolumeDeviceToDosName(&objects[0], &dos) == (NTSTATUS)0xc0000034L);
    CHECK(dos.Buffer == text && dos.Length == 2 && dos.MaximumLength == 8 && text[0] == 'x');

    /* The routine queues drops regardless of IRQL while a slot is free.
     * With every slot busy, it drops the next object in place and traces it. */
    drops = queuedCount = 0;
    consoleLength = 0;
    for (i = 0; i < LOCAL_DEFER_ITEMS; ++i) {
        testIrql = i == 0 ? PASSIVE_LEVEL : i == 1 ? APC_LEVEL : DISPATCH_LEVEL;
        localDereferenceDeferDelete(&objects[i]);
    }
    CHECK(drops == 0 && queuedCount == LOCAL_DEFER_ITEMS && !consoleLength);
    testIrql = PASSIVE_LEVEL;
    localDereferenceDeferDelete(&objects[LOCAL_DEFER_ITEMS]);
    CHECK(drops == 1 && lastDropped == &objects[LOCAL_DEFER_ITEMS] && queuedCount == LOCAL_DEFER_ITEMS);
    CHECK(consoleLength && strstr(console, "deferred dereference in place"));
    for (i = 0; i < LOCAL_DEFER_ITEMS; ++i) {
        queuedItems[i]->WorkerRoutine(queuedItems[i]->Parameter);
        CHECK(lastDropped == &objects[i]);
    }
    CHECK(drops == 1 + LOCAL_DEFER_ITEMS);
    for (i = 0; i < LOCAL_DEFER_ITEMS; ++i) CHECK(!localDefer[i].Busy && !localDefer[i].Object);
    /* A freed item is taken again. */
    queuedCount = 0;
    testIrql = DISPATCH_LEVEL;
    localDereferenceDeferDelete(&objects[LOCAL_DEFER_ITEMS + 1]);
    CHECK(queuedCount == 1 && drops == 1 + LOCAL_DEFER_ITEMS);
    testIrql = PASSIVE_LEVEL;
    queuedItems[0]->WorkerRoutine(queuedItems[0]->Parameter);
    CHECK(lastDropped == &objects[LOCAL_DEFER_ITEMS + 1] && drops == 2 + LOCAL_DEFER_ITEMS);
    consoleLength = 0;

    /* memcmp: the sign of the first differing pair, unsigned. */
    {
        typedef int (*COMPARE)(const void *, const void *, SIZE_T);
        COMPARE compare = (COMPARE)WkN6RLocal[11].Address;
        static const UCHAR x[] = { 1, 2, 0x80 }, y[] = { 1, 2, 0x7f }, z[] = { 1, 3, 0 };
        CHECK(compare == (COMPARE)localMemcmp);
        CHECK(!compare(x, y, 2) && !compare(x, x, 3) && !compare(x, z, 0));
        CHECK(compare(x, y, 3) == 1 && compare(y, x, 3) == -1 && compare(x, z, 3) == -1);
    }

    /* KeRaiseIrql, hal.dll's export: the old level written. */
    {
        KIRQL old = 0xff;
        CHECK(!strcmp(WkN6RLocalHal[0].Name, "KeRaiseIrql") && WkN6RLocalHal[0].Address == (PVOID)localRaiseIrql);
        testIrql = PASSIVE_LEVEL;
        localRaiseIrql(DISPATCH_LEVEL, &old);
        CHECK(old == PASSIVE_LEVEL && testIrql == DISPATCH_LEVEL);
    }
    testIrql = saved;
}

/* hal.dll's KeStallExecutionProcessor for the routed image (record 0119,
 * amendment "Stall polls at PASSIVE_LEVEL"). */
static void stallForm(void)
{
    typedef VOID (NTAPI *STALL)(ULONG);
    KIRQL saved = testIrql;
    STALL stall;
    unsigned i;

    /* The resolver answers this one hal.dll name only, and the companion's
     * table of local hal.dll forms (which the companion omits) keeps it out. */
    stall = (STALL)localStallImport(NULL, "HAL.DLL", "KeStallExecutionProcessor", 0);
    CHECK(stall == localStallExecutionProcessor);
    CHECK(!localStallImport(NULL, "ntoskrnl.exe", "KeStallExecutionProcessor", 0));
    CHECK(!localStallImport(NULL, "hal.dll", "KfRaiseIrql", 0));
    CHECK(!localStallImport(NULL, "hal.dll", NULL, 7));
    for (i = 0; i < sizeof(WkN6RLocalHal) / sizeof(WkN6RLocalHal[0]); ++i)
        CHECK(strcmp(WkN6RLocalHal[i].Name, "KeStallExecutionProcessor"));

    stallTesting = 1;
    stallRunOpen = 0;
    testClock = 1000000;
    stallDelays = 0;
    stalledMicroseconds = 0;

    /* netr28u.sys's poll: 50 us stalls back to back at PASSIVE_LEVEL. Every
     * stall is made, and the form waits once per 10 ms of polling, 1 ms. */
    testIrql = PASSIVE_LEVEL;
    for (i = 0; i < 199; ++i) stall(50);
    CHECK(stallDelays == 0 && stalledMicroseconds == 9950);
    stall(50);
    CHECK(stallDelays == 1 && stallDelayInterval == -10000 && stalledMicroseconds == 10000);
    for (i = 0; i < 199; ++i) stall(50);
    CHECK(stallDelays == 1);
    stall(50);
    CHECK(stallDelays == 2);

    /* Another 10 ms run of one long stall: one wait at its end. */
    stall(10000);
    CHECK(stallDelays == 3);

    /* Stalls far apart (other work, or a block, between them) never add up
     * to a run, however many there are. */
    stallRunOpen = 0;
    for (i = 0; i < 1000; ++i) {
        stall(50);
        testClock += 20000;
    }
    CHECK(stallDelays == 3);

    /* A clock that does not move while stalling: the stalls asked for still
     * end the run. */
    stallRunOpen = 0;
    clockFrozen = 1;
    for (i = 0; i < 199; ++i) stall(50);
    CHECK(stallDelays == 3);
    stall(50);
    CHECK(stallDelays == 4);
    clockFrozen = 0;

    /* Above PASSIVE_LEVEL the stall is only a stall, and leaves no run. */
    stallRunOpen = 0;
    testIrql = DISPATCH_LEVEL;
    stalledMicroseconds = 0;
    for (i = 0; i < 1000; ++i) stall(50);
    CHECK(stallDelays == 4 && stalledMicroseconds == 50000 && !stallRunOpen);
    testIrql = APC_LEVEL;
    stall(20000);
    CHECK(stallDelays == 4 && !stallRunOpen);

    /* The glue's NdisStallExecution form on the 98 family is the same form. */
    testIrql = PASSIVE_LEVEL;
    stalledMicroseconds = 0;
    for (i = 0; i < 199; ++i) WkN6Sys9xStall(50);
    CHECK(stallDelays == 4 && stalledMicroseconds == 9950);
    WkN6Sys9xStall(50);
    CHECK(stallDelays == 5 && stalledMicroseconds == 10000 && !stallRunOpen);

    /* Quiet (the image's shutdown at the system's exit): every stall made,
     * no wait and no run; the wait comes back once quiet is cleared. */
    WkN6Sys9xStall(50);
    CHECK(stallRunOpen);
    WkN6Sys9xStallQuiet(1);
    CHECK(!stallRunOpen);
    stalledMicroseconds = 0;
    for (i = 0; i < 1000; ++i) stall(50);
    WkN6Sys9xStall(20000);
    CHECK(stallDelays == 5 && stalledMicroseconds == 70000 && !stallRunOpen);
    WkN6Sys9xStallQuiet(0);
    for (i = 0; i < 200; ++i) stall(50);
    CHECK(stallDelays == 6);

    /* A gap of exactly 1 ms continues the run: the clock's 10 ms is reached
     * at the eleventh stall, the gaps counted. */
    stallRunOpen = 0;
    for (i = 0; i < 10; ++i) {
        stall(50);
        testClock += 10000;
    }
    CHECK(stallDelays == 6);
    stall(50);
    CHECK(stallDelays == 7);

    /* A clock that goes back starts a new run: what came before it counts
     * for nothing. */
    stallRunOpen = 0;
    for (i = 0; i < 150; ++i) stall(50);
    testClock -= 1000000;
    for (i = 0; i < 150; ++i) stall(50);
    CHECK(stallDelays == 7);
    for (i = 0; i < 50; ++i) stall(50);
    CHECK(stallDelays == 8);

    stallTesting = 0;
    testIrql = saved;
}

static void companionResolver(void)
{
    WKPB_RESOLVER generic;
    nativeLease = NULL;
    CHECK(!companionFind(NULL, "ntoskrnl.exe", "KeSetEvent", 0));   /* no lease */
    nativeLease = (PVOID)0x1000;
    finds = 0;
    CHECK(companionFind(&generic, "NTOSKRNL.EXE", "KeSetEvent", 0) == &dummyCell);
    CHECK(!strcmp(lastSymbol, "ntoskrnl.exe!KeSetEvent"));
    CHECK(companionFind(&generic, "wdfldr.sys", "WdfVersionBind", 0) == &dummyCell);
    CHECK(!strcmp(lastSymbol, "wdfldr.sys!WdfVersionBind"));
    CHECK(companionFind(&generic, "usbd.sys", NULL, 42) == &dummyCell);
    CHECK(!strcmp(lastSymbol, "usbd.sys!#42"));
    /* The generic resolver never answers ndis.sys: a handle-taking native
     * name cannot bind past the layer's checks. */
    CHECK(!companionFind(&generic, "ndis.sys", "NdisReadConfiguration", 0));
    CHECK(!companionFind(&generic, "NDIS.SYS", "NdisMSleep", 0));
    /* The layer's own call (NULL context) for a forwarded name is served. */
    CHECK(companionFind(NULL, "ndis.sys", "NdisMSleep", 0) == &dummyCell);
    CHECK(!strcmp(lastSymbol, "ndis.sys!NdisMSleep"));
    CHECK(!companionFind(NULL, "ndis.sys", NULL, 7));                 /* no NDIS ordinals */
    CHECK(!companionFind(&generic, "ntoskrnl.exe", NULL, 0x10000));   /* ordinal bound */
    CHECK(companionFind(&generic, "ntoskrnl.exe", "KeInsertQueueDpc", 0) == &dummyCell);
    CHECK(imageImport(&generic, "ntoskrnl.exe", "KeInsertQueueDpc", 0) ==
        (PVOID)WkN6Sys9xInsertPrivateDpc);
    CHECK(imageImport(&generic, "ntoskrnl.exe", "KeInitializeDpc", 0) == &dummyCell);
    CHECK(!strcmp(lastSymbol, "ntoskrnl.exe!KeInitializeDpc"));
    CHECK(finds == 6);
    nativeLease = NULL;
}

/* The vendor image is not distributed with the test. Supply the pinned
 * digest for one synthetic image and hash the changed fixture normally. */
static unsigned char firmwareImage[1742512];
static unsigned firmwareHashes;
static void fixtureSha256(const void *data, size_t size, unsigned char digest[32])
{
    static const char hex[] = "ced3a6d673d4604629dfa1980a7493fda45a1d1320db183b4afbe1d427a2d4c6";
    unsigned i, value;
#ifdef WK_W120_THREAD_ROUTE_0150
    if (data == routeFixture) {
        CHECK(size == ROUTE_IMAGE_SIZE);
        memcpy(digest, routeImageDigest, sizeof(routeImageDigest));
        return;
    }
    if (data != firmwareImage) {
        WkSha256(data, size, digest);
        return;
    }
#endif
    CHECK(data == firmwareImage && size == sizeof(firmwareImage));
    ++firmwareHashes;
    if (firmwareImage[0]) {
        WkSha256(data, size, digest);
        return;
    }
    for (i = 0; i < 32; ++i) {
        CHECK(sscanf(hex + 2 * i, "%2x", &value) == 1);
        digest[i] = (unsigned char)value;
    }
}

static unsigned openCalls;
static WKN6_STATUS openStatus;
static const char *expectedOpenPath;
static PUNICODE_STRING expectedOriginal;
static VOID NTAPI fakeOpenFile(WKN6_STATUS *status, PVOID *handle, unsigned *length,
    PUNICODE_STRING name, PHYSICAL_ADDRESS highest)
{
    unsigned i;
    ++openCalls;
    CHECK(highest.QuadPart == 0x1122334455667788LL);
    CHECK(expectedOpenPath && name->Length == strlen(expectedOpenPath) * sizeof(WCHAR));
    for (i = 0; expectedOpenPath[i]; ++i)
        CHECK(name->Buffer[i] == (unsigned char)expectedOpenPath[i]);
    if (expectedOriginal) CHECK(name == expectedOriginal);
    else {
        CHECK(!name->Buffer[i]);
        CHECK(name->MaximumLength == name->Length + sizeof(WCHAR));
    }
    *status = openStatus;
    *handle = &dummyCell;
    *length = 20626;
}

static void checkFirmwareOpen(NATIVE_OPEN_FILE open, PUNICODE_STRING name,
    const char *path, int passthrough, WKN6_STATUS expectedStatus)
{
    PHYSICAL_ADDRESS highest;
    WKN6_STATUS status = 0x12345678;
    PVOID handle = &dummyCell;
    unsigned length = 99;
    highest.QuadPart = 0x1122334455667788LL;
    expectedOpenPath = path;
    expectedOriginal = passthrough ? name : NULL;
    openCalls = 0;
    open(&status, &handle, &length, name, highest);
    CHECK(openCalls == (path ? 1U : 0U) && status == expectedStatus);
    if (status == WKN6_STATUS_SUCCESS) CHECK(handle == &dummyCell && length == 20626);
    else CHECK(!handle && !length);
}

static void firmwareOpens(void)
{
    static const WCHAR *const invalid[] = {
        L"", L"Patch_7662.bin\0suffix", L"sub\\Patch_7662.bin", L"sub/Patch_7662.bin",
        L"C:Patch_7662.bin", L"C:\\Patch_7662.bin", L"Patch_*.bin", L"Patch_7662.bi?",
        L"CON", L"nUl.txt", L"COM1 .bin", L"LPT9", L"CLOCK$", L"CONOUT$",
        L"..", L"file.", L"file ", L"nonascii\x00e9.bin"
    };
    static const char *const otherFileImports[] = { "NdisMapFile", "NdisUnmapFile", "NdisCloseFile" };
    static const WCHAR patch[] = L"Patch_7662.bin";
    WCHAR overlong[FIRMWARE_PATH_CHARS];
    char longDirectory[FIRMWARE_PATH_CHARS];
    WKPB_RESOLVER native;
    NATIVE_OPEN_FILE open;
    UNICODE_STRING name;
    unsigned i;

    nativeLease = &dummyCell;
    nativeOpenAvailable = 1;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage));
    CHECK(native.Callback == companionFind && !firmwareHashes);         /* First Edition */
    CHECK(native.Callback(native.Context, "ndis.sys", "NdisOpenFile", 0) == (PVOID)fakeOpenFile);
    seRegistration = 2;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage) - 1);
    CHECK(native.Callback == companionFind && !firmwareHashes);         /* Other size */
    firmwareImage[0] = 1;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage));
    CHECK(native.Callback == companionFind && firmwareHashes == 1);    /* Same size, different image */
    firmwareImage[0] = 0;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage));
    CHECK(native.Callback == firmwareFind);                            /* 98 SE */
    seRegistration = 0;
    meSafeQuery = 1;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage));
    CHECK(native.Callback == firmwareFind);                            /* Me */
    open = (NATIVE_OPEN_FILE)native.Callback(native.Context, "NDIS.SYS", "NdisOpenFile", 0);
    CHECK(open == openFirmwareFile);
    for (i = 0; i < sizeof(otherFileImports) / sizeof(*otherFileImports); ++i)
        CHECK(native.Callback(native.Context, "ndis.sys", otherFileImports[i], 0) == &dummyCell);

    windowsDirectory = "D:\\Win98";
    RtlInitUnicodeString(&name, patch);
    checkFirmwareOpen(open, &name, "D:\\Win98\\SYSTEM\\PAT7662.BIN", 0, WKN6_STATUS_SUCCESS);
    windowsDirectory = "E:\\Other Win\\";
    RtlInitUnicodeString(&name, L"pAtCh_7662.BiN!");
    name.Length -= sizeof(WCHAR);                    /* No NUL is required after the counted name. */
    name.MaximumLength = name.Length;
    checkFirmwareOpen(open, &name, "E:\\Other Win\\SYSTEM\\PAT7662.BIN", 0, WKN6_STATUS_SUCCESS);
    RtlInitUnicodeString(&name, L"FW_7662.bin");
    checkFirmwareOpen(open, &name, "FW_7662.bin", 1, WKN6_STATUS_SUCCESS);
    RtlInitUnicodeString(&name, L"Patch_7662.binX");
    checkFirmwareOpen(open, &name, "Patch_7662.binX", 1, WKN6_STATUS_SUCCESS);
    RtlInitUnicodeString(&name, L"Pat7662.BIN");
    checkFirmwareOpen(open, &name, "Pat7662.BIN", 1, WKN6_STATUS_SUCCESS);

    RtlInitUnicodeString(&name, patch);
    openStatus = 0xc000009aU;
    checkFirmwareOpen(open, &name, "E:\\Other Win\\SYSTEM\\PAT7662.BIN", 0, openStatus);
    RtlInitUnicodeString(&name, L"Unknown.bin");
    checkFirmwareOpen(open, &name, "Unknown.bin", 1, openStatus);
    openStatus = WKN6_STATUS_SUCCESS;
    for (i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i) {
        RtlInitUnicodeString(&name, invalid[i]);
        if (i == 1) name.Length = name.MaximumLength = sizeof(L"Patch_7662.bin\0suffix") - sizeof(WCHAR);
        checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    }
    RtlInitUnicodeString(&name, patch);
    --name.Length;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    ++name.Length;
    name.MaximumLength = name.Length - sizeof(WCHAR);
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    name.MaximumLength = name.Length + 1;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    name.Buffer = NULL;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    checkFirmwareOpen(open, NULL, NULL, 0, WKN6_STATUS_FAILURE);
    for (i = 0; i < FIRMWARE_PATH_CHARS; ++i) overlong[i] = L'a';
    name.Buffer = overlong;
    name.Length = name.MaximumLength = sizeof(overlong);
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);

    RtlInitUnicodeString(&name, patch);
    testIrql = DISPATCH_LEVEL;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    testIrql = PASSIVE_LEVEL;
    windowsDirectory = NULL;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    windowsDirectory = "C:relative";
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);
    memset(longDirectory, 'x', sizeof(longDirectory));
    memcpy(longDirectory, "C:\\", 3);
    longDirectory[sizeof(longDirectory) - 1] = 0;
    windowsDirectory = longDirectory;
    checkFirmwareOpen(open, &name, NULL, 0, WKN6_STATUS_FAILURE);

    nativeOpenAvailable = 0;
    selectNativeResolver(&native, firmwareImage, sizeof(firmwareImage));
    CHECK(native.Callback == companionFind);
    CHECK(!native.Callback(native.Context, "ndis.sys", "NdisOpenFile", 0));
    meSafeQuery = 0;
    windowsDirectory = NULL;
    nativeLease = NULL;
}

static void setName(KEY_VALUE_PARTIAL_INFORMATION *v, const WCHAR *text, ULONG bytes)
{
    v->Type = REG_SZ;
    v->DataLength = bytes;
    memcpy(v->Data, text, bytes);
}

static void imageNames(void)
{
    ULONG buffer[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + 3) / 4];
    KEY_VALUE_PARTIAL_INFORMATION *v = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    char out[264];
    static const WCHAR good[] = L"rtump62x86.sys", dotdot[] = L"..\\x.sys", slash[] = L"a/b.sys",
        lead[] = L".sys", colon[] = L"c:x.sys", back[] = { 'a', '\\', 'b', '.', 's', 'y', 's', 0 }, doubled[] = L"a..sys", wide[] = { 'a', 0x100, '.', 's', 'y', 's', 0 };
    setName(v, good, sizeof(good));
    CHECK(imageName(v, header + sizeof(good), sizeof(buffer), out) && !strcmp(out, "rtump62x86.sys"));
    CHECK(!imageName(v, header + sizeof(good) - 2, sizeof(buffer), out));    /* truncated */
    CHECK(!imageName(v, sizeof(buffer) + 1, sizeof(buffer), out));           /* over capacity */
    v->Type = REG_DWORD;
    CHECK(!imageName(v, header + sizeof(good), sizeof(buffer), out));
    setName(v, good, sizeof(good) - 2);                                     /* no terminator */
    CHECK(!imageName(v, header + sizeof(good), sizeof(buffer), out));
    setName(v, dotdot, sizeof(dotdot));
    CHECK(!imageName(v, header + sizeof(dotdot), sizeof(buffer), out));
    setName(v, slash, sizeof(slash));
    CHECK(!imageName(v, header + sizeof(slash), sizeof(buffer), out));
    setName(v, lead, sizeof(lead));
    CHECK(!imageName(v, header + sizeof(lead), sizeof(buffer), out));
    setName(v, colon, sizeof(colon));
    CHECK(!imageName(v, header + sizeof(colon), sizeof(buffer), out));
    setName(v, back, sizeof(back));
    CHECK(!imageName(v, header + sizeof(back), sizeof(buffer), out));
    setName(v, doubled, sizeof(doubled));
    CHECK(!imageName(v, header + sizeof(doubled), sizeof(buffer), out));
    setName(v, wide, sizeof(wide));
    CHECK(!imageName(v, header + sizeof(wide), sizeof(buffer), out));
}

static void driverDescriptions(void)
{
    ULONG buffer[512 / sizeof(ULONG)];
    KEY_VALUE_PARTIAL_INFORMATION *value = (KEY_VALUE_PARTIAL_INFORMATION *)buffer;
    WCHAR longDesc[300];
    char expected[127];
    unsigned i;

    driverDescValue = L"Test USB Adapter";
    readDriverDescription(&dummyCell, value, sizeof(buffer));
    CHECK(!strcmp(WkN6Sys9xDriverDescription(), "Test USB Adapter"));
    CHECK(WkN6Sys9xDriverInstanceName() &&
        !memcmp(WkN6Sys9xDriverInstanceName(), driverDescValue, sizeof(L"Test USB Adapter")));
    CHECK(driverDescQueries == 1);

    driverDescValue = NULL;
    readDriverDescription(&dummyCell, value, sizeof(buffer));
    CHECK(!WkN6Sys9xDriverDescription() && !WkN6Sys9xDriverInstanceName() && driverDescQueries == 2);

    for (i = 0; i + 1 < sizeof(longDesc) / sizeof(*longDesc); ++i)
        longDesc[i] = (WCHAR)('A' + i % 26);
    longDesc[1] = 0x00e9;
    longDesc[i] = 0;
    for (i = 0; i + 1 < sizeof(expected); ++i)
        expected[i] = i == 1 ? '?' : (char)longDesc[i];
    expected[i] = 0;
    driverDescValue = longDesc;
    readDriverDescription(&dummyCell, value, sizeof(buffer));
    CHECK(driverDescQueries == 4);
    CHECK(!strcmp(WkN6Sys9xDriverDescription(), expected));
    CHECK(WkN6Sys9xDriverInstanceName() &&
        !memcmp(WkN6Sys9xDriverInstanceName(), longDesc, i * sizeof(WCHAR)) &&
        !WkN6Sys9xDriverInstanceName()[i]);
    driverDescValue = NULL;
}

static void level(void)
{
    levelRead = 0; levelText[0] = 0; levelAnswer = NULL;
    CHECK(WkN6Sys9xLevelText() == NULL);            /* an older VxD: no setting */
    levelAnswer = "6.0";
    CHECK(WkN6Sys9xLevelText() == NULL);            /* read once, at load */
    levelRead = 0;
    CHECK(!strcmp(WkN6Sys9xLevelText(), "6.0"));
    levelRead = 0;
    levelAnswer = "";                              /* an empty value is no setting */
    CHECK(WkN6Sys9xLevelText() == NULL && WkN6Sys9xLevelText() == NULL);
    levelRead = 0;
    levelAnswer = "6.20-and-more";                  /* bounded copy */
    CHECK(strlen(WkN6Sys9xLevelText()) == sizeof(levelText) - 1);
}

static void unresolved(void)
{
    BIND_MISSES misses;
    zeroBytes(&misses, sizeof(misses));
    consoleLength = 0;
    CHECK(recordUnresolved(&misses, "ntoskrnl.exe", "IoWMISetNotificationCallback", 0) == (PVOID)unresolvedImport);
    CHECK(recordUnresolved(&misses, "ndis.sys", "NdisMRegisterScatterGatherDma", 0) == (PVOID)unresolvedImport);
    CHECK(misses.Count == 2 && !strcmp(misses.First.Module, "ntoskrnl.exe") &&
          !strcmp(misses.First.Name, "IoWMISetNotificationCallback"));
    console[consoleLength] = 0;
    CHECK(strstr(console, "WKN6R: unresolved ndis.sys!NdisMRegisterScatterGatherDma") != NULL);
}

static void put32(UCHAR *p, ULONG value)
{
    unsigned i;
    for (i = 0; i < 4; ++i) p[i] = (UCHAR)(value >> (8 * i));
}

#ifdef WK_W120_THREAD_ROUTE_0150
static void routeWaits(void)
{
    static const struct {
        ULONG CallRva;
        ULONG ReturnRva;
        PVOID Target;
    } sites[] = {
        { 0x034ece, 0x034ed4, &nativeWaitTarget },
        { 0x3719d9, 0x3719df, &nativeWaitTarget },
        { 0x372568, 0x37256e, &providerWaitTarget },
        { 0x372621, 0x372627, &nativeWaitTarget },
        { 0x3745f2, 0x3745f8, &nativeWaitTarget },
        { 0x375cd7, 0x375cdd, &providerWaitTarget }
    };
    const ULONG size = 0x376000, iatRva = 0x12000;
    PVOID previousLease = nativeLease;
    UCHAR *mapping = calloc(1, size);
    ULONG_PTR base = (ULONG_PTR)mapping;
    unsigned i, byte, previousFinds = finds, logged;

    CHECK(mapping != NULL);
    for (i = 0; i < sizeof(sites) / sizeof(sites[0]); ++i) {
        UCHAR *call = mapping + sites[i].CallRva;
        call[0] = 0xff;
        call[1] = 0x15;
        put32(call + 2, (ULONG)(base + iatRva));
    }
    nativeLease = &dummyCell;
    for (i = 0; i < sizeof(sites) / sizeof(sites[0]); ++i) {
        UCHAR *call = mapping + sites[i].CallRva;
        for (byte = 0; byte < 6; ++byte) {
            call[byte] ^= 1;
            CHECK(!WkN6RPrepareWait(mapping, size, iatRva, &providerWaitTarget));
            call[byte] ^= 1;
        }
    }
    CHECK(!WkN6RPrepareWait(mapping, 0x375cdc, iatRva, &providerWaitTarget));
    CHECK(!WkN6RPrepareWait(mapping, size, size - 3, &providerWaitTarget));
    CHECK(!WkN6RPrepareWait(mapping, size, iatRva + 4, &providerWaitTarget));
    CHECK(finds == previousFinds);

    CHECK(!WkN6RPrepareWait(mapping, size, iatRva, &providerWaitTarget));
    CHECK(finds == previousFinds + 1);
    CHECK(!waitTargets.Provider);
    nativeWaitAvailable = 1;
    CHECK(WkN6RPrepareWait(mapping, size, iatRva, &providerWaitTarget));
    CHECK(finds == previousFinds + 2);
    CHECK(!strcmp(lastSymbol, "ntoskrnl.exe!KeWaitForSingleObject"));

    nativeLease = NULL;
    nativeWaitAvailable = 0;
    consoleLength = 0;
    for (i = 0; i < sizeof(sites) / sizeof(sites[0]); ++i)
        CHECK(WkN6RKeWaitSelect(base + sites[i].ReturnRva) == sites[i].Target);
    console[consoleLength] = 0;
    /* Only the two joins are traced. */
    CHECK(strstr(console, "join rva=0037256e") && strstr(console, "join rva=00375cdd") &&
        !strstr(console, "unknown"));
    consoleLength = 0;
    CHECK(WkN6RKeWaitSelect(base + sites[0].CallRva) == &providerWaitTarget);
    logged = consoleLength;
    console[logged] = 0;
    CHECK(strstr(console, "WKN6R: unknown single-wait caller ") == console);
    CHECK(WkN6RKeWaitSelect(base - 1) == &providerWaitTarget);
    CHECK(WkN6RKeWaitSelect(base + size) == &providerWaitTarget);
    CHECK(consoleLength == logged && finds == previousFinds + 2);

    nativeLease = previousLease;
    free(mapping);
    puts("wkn6load9x: single-wait selection and relocated sites passed");
}
#endif

/* PE32 with one named import and an empty relocation block. */
static void initTestImage(UCHAR *file, ULONG imageSize)
{
    UCHAR *opt = file + 0x58, *section = opt + 0xe0, *raw = file + 0x200;
    file[0] = 'M';
    file[1] = 'Z';
    put32(file + 0x3c, 0x40);
    put32(file + 0x40, 0x4550);
    put32(file + 0x44, 0x0001014c);
    put32(file + 0x54, 0xe0);
    put32(opt, 0x10b);
    put32(opt + 56, imageSize);
    put32(opt + 60, 0x200);
    put32(opt + 92, 16);
    put32(opt + 104, 0x1000); put32(opt + 108, 40);
    put32(opt + 136, 0x1100); put32(opt + 140, 8);
    put32(section + 8, 0x200); put32(section + 12, 0x1000);
    put32(section + 16, 0x200); put32(section + 20, 0x200);
    put32(raw, 0x1040); put32(raw + 12, 0x1050); put32(raw + 16, 0x1060);
    put32(raw + 0x40, 0x1070);
    put32(raw + 0x104, 8);
}

static void cngBinding(void)
{
    UCHAR file[0x400] = { 0 }, mapped[0x2000];
    UCHAR *raw = file + 0x200;
    WKPB_RESOLVER ndis = { NULL, NULL, 0, NULL, NULL };
    BIND_MISSES misses = { 0 };
    WKPB_RESULT result;
    unsigned i, j;
    uint32_t cell;

    initTestImage(file, sizeof(mapped));
    strcpy((char *)raw + 0x50, "CNG.SYS");
    image = mapped;
    nativeLease = &ndis;
    finds = 0;
    CHECK(WkCngExportCount == 12);
    for (i = 0; i < WkCngExportCount; ++i) {
        strcpy((char *)raw + 0x72, WkCngExports[i].Name);
        CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 0) == WKPB_OK);
        memcpy(&cell, mapped + 0x1060, sizeof(cell));
        CHECK(cell == (uint32_t)(ULONG_PTR)WkCngExports[i].Address && !misses.Count && !finds);
    }
    strcpy((char *)raw + 0x50, "NTOSKRNL.EXE");
    strcpy((char *)raw + 0x72, "KeInsertQueueDpc");
    CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 1) == WKPB_OK);
    memcpy(&cell, mapped + 0x1060, sizeof(cell));
    CHECK(cell == (uint32_t)(ULONG_PTR)WkN6Sys9xInsertPrivateDpc && !misses.Count && !finds);
    CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 0) == WKPB_OK);
    memcpy(&cell, mapped + 0x1060, sizeof(cell));
    CHECK(cell == (uint32_t)(ULONG_PTR)&dummyCell && !misses.Count && finds == 1);

    /* hal.dll's stall binds the route's form on both resolver tails, before
     * the companion is asked. */
    strcpy((char *)raw + 0x50, "HAL.DLL");
    strcpy((char *)raw + 0x72, "KeStallExecutionProcessor");
    for (j = 0; j < 2; ++j) {
        finds = 0;
        CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, (int)j) == WKPB_OK);
        memcpy(&cell, mapped + 0x1060, sizeof(cell));
        CHECK(cell == (uint32_t)(ULONG_PTR)localStallExecutionProcessor && !misses.Count && !finds);
    }
    strcpy((char *)raw + 0x50, "NTOSKRNL.EXE");
    finds = 1;

    poolNativeAvailable = 1;
    for (i = 0; i < sizeof(testPoolNative) / sizeof(testPoolNative[0]); ++i) {
        const WKPB_ENTRY *local = &WkN6RLocalSePool[i];
        strcpy((char *)raw + 0x72, local->Name);
        /* Me and First Edition bind the wrappers as well: the frees are checked there too. */
        testSePages = 0;
        nativePool[i] = NULL;
        CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 0) == WKPB_OK);
        memcpy(&cell, mapped + 0x1060, sizeof(cell));
        CHECK(cell == (uint32_t)(ULONG_PTR)local->Address && nativePool[i] == testPoolNative[i].Address);
        testSePages = 1;
        CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 0) == WKPB_OK);
        memcpy(&cell, mapped + 0x1060, sizeof(cell));
        CHECK(cell == (uint32_t)(ULONG_PTR)local->Address && nativePool[i] == testPoolNative[i].Address);
    }
    CHECK(localAllocatePool(NonPagedPool, 4096) == &pageBlock && !poolNativeAllocations);
    localFreePool(&pageBlock);
    CHECK(!poolOwns && !poolNativeFrees);
    CHECK(localAllocatePoolWithTag(NonPagedPool, 4096, 77) == &pageBlock && !poolNativeAllocations);
    localFreePoolWithTag(&pageBlock, 88);
    CHECK(!poolOwns && !poolNativeFrees);
    CHECK(localAllocatePool(NonPagedPool, 4095) == &nativeBlock);
    CHECK(poolNativeAllocations == 1 && poolType == NonPagedPool && poolSize == 4095 && poolTag == 0);
    localFreePool(&nativeBlock);
    CHECK(poolNativeFrees == 1);
    CHECK(localAllocatePoolWithTag(PagedPool, 4096, 77) == &nativeBlock);
    CHECK(poolNativeAllocations == 2 && poolType == PagedPool && poolSize == 4096 && poolTag == 77);
    localFreePoolWithTag(&nativeBlock, 88);
    CHECK(poolNativeFrees == 2 && poolTag == 88);
    testIrql = DISPATCH_LEVEL;
    CHECK(localAllocatePoolWithTag(NonPagedPool, 8192, 99) == &nativeBlock);
    CHECK(poolNativeAllocations == 3 && poolType == NonPagedPool && poolSize == 8192 && poolTag == 99);
    localFreePoolWithTag(&nativeBlock, 100);
    CHECK(poolNativeFrees == 3 && poolTag == 100);
    testIrql = PASSIVE_LEVEL;
    /* While an initialize runs, a free is held and made later with its
     * tag; a second free of the held block reaches nothing. */
    testIrql = DISPATCH_LEVEL;
    CHECK(localAllocatePoolWithTag(NonPagedPool, 8192, 99) == &nativeBlock);
    holdOn = 1;
    j = liveRefused;
    localFreePoolWithTag(&nativeBlock, 101);
    CHECK(heldFree && heldAddress == (PVOID)&nativeBlock && heldOne == 1 && heldTwo == 101);
    CHECK(poolNativeFrees == 3);
    localFreePoolWithTag(&nativeBlock, 102);
    CHECK(poolNativeFrees == 3 && liveRefused == j + 1);
    heldFree(heldAddress, heldOne, heldTwo);
    CHECK(poolNativeFrees == 4 && poolTag == 101);
    heldFree = NULL;
    holdOn = 0;
    --poolNativeAllocations;             /* the counts below as before this case */
    --poolNativeFrees;
    liveRefused = j;
    for (j = 0; j < sizeof(liveFreed) / sizeof(liveFreed[0]); ++j)
        if (liveFreed[j] == (PVOID)&nativeBlock) liveFreed[j] = NULL;
    testIrql = PASSIVE_LEVEL;
    poolRefuse = 1;
    CHECK(!localAllocatePool(NonPagedPool, 4096));
    CHECK(!localAllocatePoolWithTag(NonPagedPool, 4096, 8) && poolNativeAllocations == 3);
    /* Above PASSIVE_LEVEL a refused pool request comes from the reserve,
     * for the nonpaged base types only, and its free goes back there. */
    testIrql = DISPATCH_LEVEL;
    poolNativeRefuse = 1;
    i = poolNativeFrees;
    CHECK(localAllocatePoolWithTag(NonPagedPool, 0x10, 8) == &reserveBlock && reserveOut);
    CHECK(!localAllocatePool(PagedPool, 0x10));
    CHECK(!localAllocatePool((POOL_TYPE)4, 0x10) && !localAllocatePool((POOL_TYPE)6, 0x10));
    localFreePoolWithTag(&reserveBlock, 8);
    CHECK(!reserveOut && poolNativeFrees == i);
    /* The same address given out again unrecorded (no spare record): a
     * second free of the first block is refused and leaves the new owner's
     * block out, with no native free. */
    CHECK(localAllocatePool((POOL_TYPE)2, 0x10) == &reserveBlock);
    localFreePool(&reserveBlock);
    CHECK(!reserveOut && poolNativeFrees == i);
    j = liveRefused;
    CHECK(WkN6Sys9xReserveFallback(0x10) == &reserveBlock && reserveOut);
    localFreePool(&reserveBlock);
    CHECK(reserveOut && liveRefused == j + 1 && poolNativeFrees == i);
    reserveOut = 0;
    liveRefused = j;
    for (j = 0; j < sizeof(liveFreed) / sizeof(liveFreed[0]); ++j)
        if (liveFreed[j] == (PVOID)&reserveBlock) liveFreed[j] = NULL;
    poolNativeRefuse = 0;
    testIrql = PASSIVE_LEVEL;
    poolRefuse = 0;
    /* A second free reaches no native free (VMM's heap faults on it); a
     * refused allocation records nothing. */
    CHECK(localAllocatePoolWithTag(NonPagedPool, 64, 5) == &nativeBlock && poolNativeAllocations == 4);
    localFreePoolWithTag(&nativeBlock, 5);
    CHECK(poolNativeFrees == 4 && !liveRefused);
    localFreePoolWithTag(&nativeBlock, 5);
    localFreePool(&nativeBlock);
    localFreePool(&pageBlock);
    localFreePool(NULL);
    CHECK(poolNativeFrees == 4 && liveRefused == 3 && !poolOwns);
    poolRefuse = 1;
    i = liveAdds;
    CHECK(!localAllocatePool(NonPagedPool, 4096) && !poolOwns && liveAdds == i);
    poolRefuse = 0;
    testSePages = 0;                     /* Me: native, recorded and checked the same way */
    CHECK(localAllocatePool(NonPagedPool, 8192) == &nativeBlock && poolNativeAllocations == 5);
    localFreePool(&nativeBlock);
    localFreePool(&nativeBlock);
    CHECK(poolNativeFrees == 5 && liveRefused == 4);
    /* A block another allocator gave the image (USBD's configuration
     * request, say) reaches the native free. */
    memset(liveFreed, 0, sizeof(liveFreed));
    localFreePool(&nativeBlock);
    CHECK(poolNativeFrees == 6 && livePassed == 1 && liveRefused == 4);
    CHECK(localAllocatePoolWithTag(NonPagedPool, 0, 3) == &nativeBlock && poolSize == 1 && liveZero == 1);  /* VMM faults on 0 */
    localFreePoolWithTag(&nativeBlock, 3);
    CHECK(poolNativeFrees == 7 && poolNativeAllocations == 6);
    testSePages = 1;
    CHECK(localAllocatePool(NonPagedPool, 64) == &nativeBlock && poolNativeAllocations == 7);
    poolNativeAvailable = 0;
    CHECK(!localPoolImport(&ndis, "ntoskrnl.exe", "ExAllocatePool", 0));
    /* A later failed lookup leaves the bound wrappers their target. */
    CHECK(nativePool[LOCAL_ALLOCATE] == testPoolNative[LOCAL_ALLOCATE].Address);
    CHECK(!localPoolImport(&ndis, "ntoskrnl.exe", "ExAllocatePoolWithQuotaTag", 0));
    image = malloc(sizeof(mapped));
    CHECK(image);
    withdrawalPending = 1;
    CHECK(stopLoader(0) == LOADER_WITHDRAWAL_PENDING && image && nativeLease && !leaseCloses && !imageReturns);
    localFreePool(&nativeBlock);
    CHECK(poolNativeFrees == 8);
    CHECK(!listenerStops);
    withdrawalPending = 0;
    listening = listenerBusy = 1;
    CHECK(stopLoader(0) == LOADER_WITHDRAWAL_PENDING && image && nativeLease && !leaseCloses && !imageReturns);
    CHECK(listenerStops == 1);
    listenerBusy = 0;

    queuedCount = 0;
    consoleLength = 0;
    localDereferenceDeferDelete(&dummyCell);
    CHECK(queuedCount == 1 && localDefer[0].Busy);
    CHECK(stopLoader(0) == LOADER_DROPS_PENDING && image && nativeLease && !leaseCloses && !imageReturns);
    CHECK(listenerStops == 1);
    console[consoleLength] = 0;
    CHECK(!strcmp(console, "WKN6R: deferred drops pending\n"));
    queuedItems[0]->WorkerRoutine(queuedItems[0]->Parameter);
    CHECK(lastDropped == &dummyCell && !localDefer[0].Busy);

    queuedCount = 0;
    consoleLength = 0;
    dropOnStop = &pageBlock;
    CHECK(stopLoader(0) == LOADER_DROPS_PENDING && image && nativeLease == &ndis && !leaseCloses && !imageReturns);
    CHECK(listenerStops == 2 && !dropOnStop);
    CHECK(queuedCount == 1 && localDefer[0].Busy);
    console[consoleLength] = 0;
    CHECK(!strcmp(console, "WKN6R: deferred drops pending\n"));
    queuedItems[0]->WorkerRoutine(queuedItems[0]->Parameter);
    CHECK(lastDropped == &pageBlock && !localDefer[0].Busy);
    CHECK(stopLoader(0) == LOADER_STOPPED && !image && !nativeLease && leaseCloses == 1 && imageReturns == 1);
    /* DriverEntry's failed path calls stopLoader after the image is mapped. */
    testSePages = 1;
    image = imageAllocate(sizeof(mapped));
    nativeLease = &ndis;
    leaseCloses = 0;                     /* the close fake counts pool images only */
    nativePool[LOCAL_FREE] = (PVOID)fakePoolFree;
    CHECK(image && imageHandle == 0x5a5a);
    CHECK(stopLoader(0) == LOADER_STOPPED && !image && !imageHandle && !vmmRaw && vmmFrees == 1 && imageReturns == 1);
    CHECK(leaseCloses == 1);
    vmmFrees = 0;

    image = imageAllocate(sizeof(mapped));
    nativeLease = &ndis;
    leaseCloses = 0;
    nativePool[LOCAL_FREE] = (PVOID)fakePoolFree;
    CHECK(image && imageHandle == 0x5a5a);
    withdrawalPending = 1;
    CHECK(stopLoader(0) == LOADER_WITHDRAWAL_PENDING && image && imageHandle == 0x5a5a && vmmRaw &&
          !vmmFrees && imageReturns == 1 && nativeLease == &ndis && !leaseCloses);
    withdrawalPending = 0;
    CHECK(stopLoader(1) == LOADER_STOPPED && !image && !imageHandle && !vmmRaw &&
          vmmFrees == 1 && imageReturns == 1 && !nativeLease && leaseCloses == 1);
    vmmFrees = 0;
    CHECK(listenerStops == 2);
    for (i = 0; i < LOCAL_POOL_COUNT; ++i) CHECK(!nativePool[i]);
    testSePages = 0;

    image = mapped;
    strcpy((char *)raw + 0x50, "CNG.SYS");
    strcpy((char *)raw + 0x72, "BCryptUnknown");
    CHECK(bindImage(file, sizeof(file), sizeof(mapped), &ndis, &misses, &result, 0) == WKPB_OK);
    CHECK(misses.Count == 1 && !strcmp(misses.First.Module, "CNG.SYS") &&
          !strcmp(misses.First.Name, "BCryptUnknown"));
    image = NULL;
}

#ifdef WK_W120_THREAD_ROUTE_0150
static ULONG NTAPI fakeStopping(ULONG_PTR owner, PKEVENT *event)
{
    CHECK(owner == routeOwner && image && nativeLease);
    ++stoppingCalls;
    *event = stoppingCount && !stoppingNoEvent ? &ownerEvent : NULL;
    return stoppingCount;
}

NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    if (stallTesting) return stallDelay(mode, alertable, interval);
    CHECK(mode == KernelMode && !alertable && interval->QuadPart == -100000);
    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL && image && nativeLease &&
        stoppingNoEvent && stoppingCount && delayCalls < 2);
    if (++delayCalls == 2) {
        if (eventAfterDelay) stoppingNoEvent = 0;
        else stoppingCount = 0;
    }
    return STATUS_SUCCESS;
}

static VOID NTAPI finishOwner(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc; (void)context; (void)first; (void)second;
    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL &&
        image && nativeLease && routeStopping == fakeStopping &&
        !ownerEvent.Signaled);
    /* On 98 SE the image is in VMM pages: none is released before the drain. */
    CHECK(testSePages ? imageHandle && !vmmFrees : imageReturns == leaseCloses);
    CHECK(strstr(console, "waiting for route 0150 workers") != NULL);
    KeSetEvent(&ownerEvent, 0, FALSE);
}

static ULONG_PTR createdOwner, nextOwner = 0x150;
static int ownerRefused;
static ULONG_PTR NTAPI fakeNewOwner(VOID)
{
    return ownerRefused ? 0 : nextOwner++;
}
static NTSTATUS NTAPI fakeCreateOwned(ULONG_PTR owner, PHANDLE handle, ULONG access,
    POBJECT_ATTRIBUTES attributes, HANDLE process, PVOID client, PVOID start,
    PVOID context)
{
    CHECK(handle == (PHANDLE)&dummyCell && access == 0x001fffff && !process && !client &&
        context == &dummyCell && attributes && start);
    createdOwner = owner;
    return 0x12345678;
}

static void routeWiring(void)
{
    static UCHAR small[64];
    static const char *const names[] = {
        "KeWaitForMultipleObjects", "ObReferenceObjectByHandle", "ObReferenceObjectByPointer",
        "ObfDereferenceObject", "ObfReferenceObject", "PsTerminateSystemThread", "ZwClose",
        "ZwWaitForSingleObject"
    };
    static int slots[12];
    static const unsigned outAnswers[] = {
        WKW120_ROUTE_THREAD_OUT_OF_SCOPE, WKW120_ROUTE_THREAD_OPTION_OFF
    };
    static const unsigned refusedAnswers[] = {
        WKW120_ROUTE_THREAD_UNAVAILABLE, WKW120_ROUTE_THREAD_NOT_READY
    };
    static const ULONG callRvas[] = { 0x034ece, 0x3719d9, 0x372568, 0x372621, 0x3745f2, 0x375cd7 };
    unsigned char digest[32];
    const ULONG size = 0x37e000;
    PVOID previousLease = nativeLease;
    PUCHAR previousImage = image;
    OBJECT_ATTRIBUTES attributes;
    UCHAR *mapping;
    unsigned i, probes;

    /* The exact image: size first, then the full digest. */
    for (i = 0; i < sizeof(small); ++i) small[i] = (UCHAR)(i * 7);
    WkSha256(small, sizeof(small), digest);
    CHECK(routeImageIs(small, sizeof(small), sizeof(small), digest));
    CHECK(!routeImageIs(small, sizeof(small) - 1, sizeof(small), digest));
    small[17] ^= 0x40;
    CHECK(!routeImageIs(small, sizeof(small), sizeof(small), digest));
    small[17] ^= 0x40;
    CHECK(!routeImageIs(small, sizeof(small), ROUTE_IMAGE_SIZE, routeImageDigest));

    memset(&fakeRouteTable, 0, sizeof(fakeRouteTable));
    fakeRouteTable.Size = sizeof(fakeRouteTable);
    fakeRouteTable.KeWaitForMultipleObjects = &slots[0];
    fakeRouteTable.KeWaitForSingleObject = &providerWaitTarget;
    fakeRouteTable.ObReferenceObjectByHandle = &slots[2];
    fakeRouteTable.ObReferenceObjectByPointer = &slots[3];
    fakeRouteTable.ObfDereferenceObject = &slots[4];
    fakeRouteTable.ObfReferenceObject = &slots[5];
    fakeRouteTable.PsCreateSystemThread = &slots[6];
    fakeRouteTable.PsTerminateSystemThread = &slots[7];
    fakeRouteTable.ZwClose = &slots[8];
    fakeRouteTable.ZwWaitForSingleObject = &slots[9];
    fakeRouteTable.CreateOwned = (PVOID)fakeCreateOwned;
    fakeRouteTable.NewOwner = (PVOID)fakeNewOwner;

    /* Another image, the Intel path, the first edition and option 0
     * keep today's resolution. */
    probes = routeTableProbes;
    routeAnswer = WKW120_ROUTE_THREAD_READY;
    routeStoppingAvailable = 1;
    CHECK(routeGateAnswer(0, 0) == 0 && !routeTable && routeTableProbes == probes);
    CHECK(routeGateAnswer(1, 1) == 0 && !routeTable && routeTableProbes == probes);
    for (i = 0; i < 2; ++i) {
        routeAnswer = outAnswers[i];
        CHECK(routeGateAnswer(1, 0) == 0 && !routeTable && !routeStoppingEntry);
    }
    CHECK(!routeThreadImport(NULL, "ntoskrnl.exe", "PsCreateSystemThread", 0));
    for (i = 0; i < 2; ++i) {
        routeAnswer = refusedAnswers[i];
        CHECK(routeGateAnswer(1, 0) < 0 && !routeTable);
    }
    routeAnswer = WKW120_ROUTE_THREAD_READY;
    routeStoppingAvailable = 0;
    CHECK(routeGateAnswer(1, 0) < 0 && !routeTable);
    routeStoppingAvailable = 1;
    fakeRouteTable.CreateOwned = NULL;
    CHECK(routeGateAnswer(1, 0) < 0 && !routeTable);
    fakeRouteTable.CreateOwned = (PVOID)fakeCreateOwned;
    fakeRouteTable.NewOwner = NULL;
    CHECK(routeGateAnswer(1, 0) < 0 && !routeTable);
    fakeRouteTable.NewOwner = (PVOID)fakeNewOwner;
    fakeRouteTable.Size = 0;
    CHECK(routeGateAnswer(1, 0) < 0 && !routeTable);
    fakeRouteTable.Size = sizeof(fakeRouteTable);
    CHECK(routeGateAnswer(1, 0) == 1 && routeTable == &fakeRouteTable &&
        routeStoppingEntry == fakeStopping && !routeStopping);

    /* The names: the shim, the adapter, the table; priority and other
     * modules untouched. */
    CHECK(routeThreadImport(NULL, "NTOSKRNL.EXE", "PsCreateSystemThread", 0) == (PVOID)routeCreate);
    CHECK(routeThreadImport(NULL, "ntoskrnl.exe", "KeWaitForSingleObject", 0) == (PVOID)WkN6RKeWaitEntry);
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(routeThreadImport(NULL, "ntoskrnl.exe", names[i], 0) != NULL);
    CHECK(routeThreadImport(NULL, "ntoskrnl.exe", "ZwClose", 0) == &slots[8]);
    CHECK(routeThreadImport(NULL, "ntoskrnl.exe", "ObfDereferenceObject", 0) == &slots[4]);
    CHECK(!routeThreadImport(NULL, "ntoskrnl.exe", "KeSetPriorityThread", 0));
    CHECK(!routeThreadImport(NULL, "ntoskrnl.exe", NULL, 7));
    CHECK(!routeThreadImport(NULL, "hal.dll", "KeWaitForSingleObject", 0));
    CHECK(!routeThreadImport(NULL, "ndis.sys", "ZwClose", 0));

    /* After relocation: the cell and the six sites, then the owner tag. */
    mapping = calloc(1, size);
    CHECK(mapping != NULL);
    for (i = 0; i < sizeof(callRvas) / sizeof(callRvas[0]); ++i) {
        mapping[callRvas[i]] = 0xff;
        mapping[callRvas[i] + 1] = 0x15;
        put32(mapping + callRvas[i] + 2, (ULONG)((ULONG_PTR)mapping + ROUTE_WAIT_CELL_RVA));
    }
    image = mapping;
    nativeLease = &dummyCell;
    nativeWaitAvailable = 1;
    CHECK(!routeFinishBind(size) && !routeTable && !routeStopping);
    *(PVOID *)(mapping + ROUTE_WAIT_CELL_RVA) = (PVOID)WkN6RKeWaitEntry;
    CHECK(routeGateAnswer(1, 0) == 1);
    CHECK(!routeFinishBind(ROUTE_WAIT_CELL_RVA + 2) && !routeTable);
    CHECK(routeGateAnswer(1, 0) == 1);
    mapping[0x3745f2] ^= 1;
    routeOwner = 42;
    routeStopping = fakeStopping;
    CHECK(!routeFinishBind(size) && !routeTable && !routeStoppingEntry &&
        !routeStopping && !routeOwner && !WkN6Sys9xRoute0150Bound());
    mapping[0x3745f2] ^= 1;
    /* An inactive provider gives no owner: the bind is refused. */
    CHECK(routeGateAnswer(1, 0) == 1);
    ownerRefused = 1;
    routeOwner = 43;
    routeStopping = fakeStopping;
    CHECK(!routeFinishBind(size) && !routeTable && !routeStoppingEntry &&
        !routeStopping && !routeOwner);
    ownerRefused = 0;
    CHECK(routeGateAnswer(1, 0) == 1);
    CHECK(routeFinishBind(size) && routeOwner && routeStopping == fakeStopping);
    CHECK(WkN6Sys9xRoute0150Bound());
    CHECK(WkN6RKeWaitSelect((ULONG_PTR)mapping + 0x375cdd) == &providerWaitTarget);
    CHECK(WkN6RKeWaitSelect((ULONG_PTR)mapping + 0x34ed4) == &nativeWaitTarget);

    /* The shim hands the bind's owner to CreateOwned. */
    memset(&attributes, 0, sizeof(attributes));
    CHECK(routeCreate((PHANDLE)&dummyCell, 0x001fffff, &attributes, NULL, NULL,
        (PVOID)(mapping + 0x375b04), &dummyCell) == 0x12345678);
    CHECK(createdOwner == routeOwner);
    {
        ULONG_PTR first = routeOwner;
        CHECK(routeGateAnswer(1, 0) == 1 && routeFinishBind(size) && routeOwner != first);
    }

    routeTable = NULL;
    routeStoppingEntry = NULL;
    routeStopping = NULL;
    routeOwner = 0;
    nativeWaitAvailable = 0;
    nativeLease = previousLease;
    image = previousImage;
    free(mapping);
    puts("wkn6load9x_route_0150_test: gate, names, sites and owner passed");
}

static NTSTATUS fixtureEntry(void *address, PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    if (routeFixture) {
        const PVOID expected[] = {
            (PVOID)WkN6RKeWaitEntry, (PVOID)routeCreate,
            fakeRouteTable.PsTerminateSystemThread, fakeRouteTable.ObReferenceObjectByHandle,
            fakeRouteTable.ZwClose, fakeRouteTable.ObfDereferenceObject, &dummyCell
        };
        const PVOID *iat = (const PVOID *)(image + ROUTE_WAIT_CELL_RVA);
        unsigned i;

        CHECK(address == image + FIXTURE_ENTRY_RVA && object && path);
        CHECK(routeOwner && routeTable == &fakeRouteTable && routeStopping == fakeStopping);
        for (i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i)
            CHECK(iat[i] == expected[i]);
        return STATUS_SUCCESS;
    }
    return ((VENDOR_ENTRY)address)(object, path);
}

static void routeDriverEntry(void)
{
    static const char *const imports[] = {
        "KeWaitForSingleObject", "PsCreateSystemThread", "PsTerminateSystemThread",
        "ObReferenceObjectByHandle", "ZwClose", "ObfDereferenceObject", "KeSetPriorityThread"
    };
    UCHAR *opt, *section, *raw;
    const ULONG sectionRva = 0x1000;
    DRIVER_OBJECT object = { 0 };
    DRIVER_EXTENSION extension = { 0 };
    UNICODE_STRING path;
    unsigned i, calls = callsThroughEntryMacro, oldCloses = leaseCloses;
    unsigned oldReturns = imageReturns, oldFinds = finds, oldProbes = routeTableProbes;

    routeFixture = calloc(1, ROUTE_IMAGE_SIZE);
    CHECK(routeFixture && !nativeLease && !image && !workDevice);
    opt = routeFixture + 0x58;
    section = opt + 0xe0;
    raw = routeFixture + 0x200;
    /* Two import descriptors and PE32 HIGHLOW fixups for the audited sites. */
    memcpy(routeFixture, "MZ", 2);
    put32(routeFixture + 0x3c, 0x40);
    put32(routeFixture + 0x40, 0x4550);
    put32(routeFixture + 0x44, 0x0001014c);
    put32(routeFixture + 0x54, 0xe0);
    put32(opt, 0x10b);
    put32(opt + 16, FIXTURE_ENTRY_RVA);
    put32(opt + 56, FIXTURE_MAP_SIZE);
    put32(opt + 60, 0x200);
    put32(opt + 92, 16);
    put32(opt + 104, sectionRva); put32(opt + 108, 60);
    put32(opt + 136, 0x1500); put32(opt + 140, WAIT_SITE_COUNT * 12);
    put32(section + 8, FIXTURE_MAP_SIZE - sectionRva);
    put32(section + 12, sectionRva);
    put32(section + 16, FIXTURE_MAP_SIZE - sectionRva);
    put32(section + 20, 0x200);

    put32(raw, 0x1080); put32(raw + 12, 0x1040); put32(raw + 16, ROUTE_WAIT_CELL_RVA);
    put32(raw + 20, 0x10a0); put32(raw + 32, 0x1050); put32(raw + 36, 0x10b0);
    strcpy((char *)raw + 0x40, "ntoskrnl.exe");
    strcpy((char *)raw + 0x50, "ndis.sys");
    put32(raw + 0xa0, 0x10c0);
    strcpy((char *)raw + 0xc2, "NdisMRegisterMiniportDriver");
    for (i = 0; i < sizeof(imports) / sizeof(imports[0]); ++i) {
        ULONG nameRva = 0x1100 + i * 0x40;
        put32(raw + 0x80 + i * 4, nameRva);
        strcpy((char *)raw + nameRva - sectionRva + 2, imports[i]);
    }
    for (i = 0; i < WAIT_SITE_COUNT; ++i) {
        ULONG operandRva = waitSites[i].ReturnRva - WAIT_IAT_BYTES;
        UCHAR *operand = raw + operandRva - sectionRva;
        UCHAR *block = raw + 0x500 + i * 12;
        operand[-2] = 0xff;
        operand[-1] = 0x15;
        put32(operand, ROUTE_WAIT_CELL_RVA);
        put32(block, operandRva & ~0xfffUL);
        put32(block + 4, 12);
        put32(block + 8, 0x3000 | (operandRva & 0xfff));
    }

    object.DriverExtension = &extension;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\Net\\0001");
    routeAnswer = WKW120_ROUTE_THREAD_NOT_READY;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!mapAttempts && !image && !nativeLease && !workDevice && !object.DriverUnload);
    CHECK(callsThroughEntryMacro == calls && leaseCloses == oldCloses + 1 &&
        routeTableProbes == oldProbes + 1 && finds == oldFinds);

    routeAnswer = WKW120_ROUTE_THREAD_READY;
    failMapping = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(mapAttempts == 1 && !image && !nativeLease && !workDevice && !object.DriverUnload);
    CHECK(!routeTable && !routeStoppingEntry && !routeStopping && !routeOwner);
    CHECK(callsThroughEntryMacro == calls && leaseCloses == oldCloses + 2 &&
        routeTableProbes == oldProbes + 2 && finds == oldFinds);

    failMapping = 0;
    nativeWaitAvailable = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(mapAttempts == 2 && image && nativeLease && object.DriverUnload == unload);
    /* Only priority and the adapter's separate native wait lookup reach the companion. */
    CHECK(finds == oldFinds + 2 && callsThroughEntryMacro == calls + 1);
    object.DriverUnload(&object);
    CHECK(!image && !nativeLease && !workDevice && !object.DriverUnload &&
        leaseCloses == oldCloses + 3 && imageReturns == oldReturns + 1);
    nativeWaitAvailable = 0;
    free(routeFixture);
    routeFixture = NULL;
    puts("wkn6load9x_route_0150_test: DriverEntry gate refusal, mapping allocation failure and six routed imports passed");
}

static void routeRundown(void)
{
    DRIVER_OBJECT object;
    DRIVER_EXTENSION extension;
    KDPC dpc;
    unsigned i;

    for (i = 0; i < 3; ++i) {
        unsigned oldWaits = waits, oldCloses = leaseCloses;
        memset(&object, 0, sizeof(object));
        memset(&extension, 0, sizeof(extension));
        object.DriverExtension = &extension;
        object.DriverUnload = unload;
        image = malloc(1);
        CHECK(image && !nativeLease && !workDevice);
        nativeLease = &dummyCell;
        nativePool[LOCAL_FREE] = (PVOID)fakePoolFree;
        routeStopping = fakeStopping;
        routeOwner = 0x150;
        stoppingCount = i != 0;
        stoppingCalls = deletedEntryDevice = 0;
        KeInitializeEvent(&ownerEvent, NotificationEvent, FALSE);
        consoleLength = 0;
        console[0] = 0;

        if (i == 2) {
            failStartedEntry = 1;
            CHECK(DriverEntry(&object, NULL) == STATUS_SUCCESS);
            failStartedEntry = 0;
            CHECK(object.DriverUnload == unload && extension.AddDevice == keptAddDevice);
            CHECK(extension.AddDevice(&object, NULL) == STATUS_UNSUCCESSFUL);
            CHECK(stoppingCalls == 1 && waits == oldWaits && image && nativeLease &&
                leaseCloses == oldCloses && workDevice == &entryDevice && !deletedEntryDevice);
        }

        withdrawalPending = 1;
        memset(console, 0, sizeof(console));
        consoleLength = 0;
        CHECK(stopLoader(0) == LOADER_WITHDRAWAL_PENDING);
        CHECK(strstr(console, "failed entry kept loaded until the native withdrawal completes") &&
            !strstr(console, "until route 0150 workers drain"));
        unload(&object);
        CHECK(stoppingCalls == (i == 2) && object.DriverUnload == unload && image && nativeLease);
        withdrawalPending = 0;
        if (stoppingCount) {
            KeInitializeDpc(&dpc, finishOwner, NULL);
            CHECK(KeInsertQueueDpc(&dpc, NULL, NULL));
        }
        unload(&object);
        CHECK(stoppingCalls == 1 + (i == 2) && waits == oldWaits + (i != 0));
        CHECK(!object.DriverUnload && !image && !nativeLease && !workDevice &&
            !routeStopping && !routeOwner && leaseCloses == oldCloses + 1);
        CHECK(deletedEntryDevice == (i == 2));
    }
    /* The poll must keep the mapping live through either exit from polling. */
    for (i = 0; i < 2; ++i) {
        unsigned oldWaits = waits, oldCloses = leaseCloses;
        image = malloc(1);
        CHECK(image);
        nativeLease = &dummyCell;
        nativePool[LOCAL_FREE] = (PVOID)fakePoolFree;
        routeStopping = fakeStopping;
        routeOwner = 0x150;
        stoppingCount = stoppingNoEvent = 1;
        delayCalls = stoppingCalls = 0;
        eventAfterDelay = i;
        KeInitializeEvent(&ownerEvent, NotificationEvent, FALSE);
        consoleLength = 0;
        memset(console, 0, sizeof(console));
        if (eventAfterDelay) {
            KeInitializeDpc(&dpc, finishOwner, NULL);
            CHECK(KeInsertQueueDpc(&dpc, NULL, NULL));
        }
        object.DriverUnload = unload;
        unload(&object);
        CHECK(!object.DriverUnload && !image && !nativeLease && !routeStopping && !routeOwner);
        CHECK(delayCalls == 2 && stoppingCalls == 3 && waits == oldWaits + i &&
            leaseCloses == oldCloses + 1);
        CHECK(strstr(console, "stop without an event, polling"));
    }
    /* Record 0134 on 98 SE: the VMM pages go only after the drain's count. */
    {
        unsigned oldWaits = waits, oldReturns = imageReturns;
        const char *counted, *freed;
        testSePages = 1;
        vmmFrees = 0;
        image = imageAllocate(0x2000);
        CHECK(image && imageHandle == 0x5a5a);
        nativeLease = &dummyCell;
        nativePool[LOCAL_FREE] = (PVOID)fakePoolFree;
        leaseCloses = imageReturns - 1;      /* the close fake counts pool images only */
        routeStopping = fakeStopping;
        routeOwner = 0x150;
        stoppingCount = 1;
        stoppingNoEvent = 0;
        stoppingCalls = 0;
        KeInitializeEvent(&ownerEvent, NotificationEvent, FALSE);
        consoleLength = 0;
        memset(console, 0, sizeof(console));
        KeInitializeDpc(&dpc, finishOwner, NULL);
        CHECK(KeInsertQueueDpc(&dpc, NULL, NULL));
        object.DriverUnload = unload;
        unload(&object);
        CHECK(!object.DriverUnload && !image && !imageHandle && !nativeLease && !routeStopping);
        CHECK(vmmFrees == 1 && vmmFreeHandle == 0x5a5a && !vmmRaw && imageReturns == oldReturns &&
            waits == oldWaits + 1 && leaseCloses == oldReturns);
        counted = strstr(console, "route 0150 stopping count=");
        freed = strstr(console, "WKN6R: image freed");
        CHECK(counted && freed && counted < freed);
        vmmFrees = 0;
        testSePages = 0;
    }
    stoppingCount = stoppingNoEvent = 0;
    puts("wkn6load9x_route_0150_test: owner event, no-event polling, immediate free and kept entry passed");
}
#endif

static NTSTATUS NTAPI vendorEntry(PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    CHECK((PVOID)object == &dummyCell && (PVOID)path == &adoptedEntry);
    return -77;
}

static long WKW120_STDCALL adoptedCall(void *stub, const WKW120_KMDF_VENDOR *vendor,
                                     void *object, void *path)
{
    CHECK(stub == (void *)DriverEntry && vendor->Entry == (void *)vendorEntry);
    return vendor->Invoke(vendor->Entry, object, path) - 1;
}

static void adoptedVendorEntry(void)
{
    CHECK(callVendorEntry((void *)vendorEntry, (void *)&dummyCell, (void *)&adoptedEntry) == -77);
    adoptedEntry = adoptedCall;
    CHECK(callVendorEntry((void *)vendorEntry, (void *)&dummyCell, (void *)&adoptedEntry) == -78);
    adoptedEntry = NULL;
    CHECK(callsThroughEntryMacro == 2);
}

static void unloadWithDeferredDrop(void)
{
    DRIVER_OBJECT object = { 0 };
    object.DriverUnload = unload;
    workDevice = &testWorkDevice;
    testWorkDevice.DriverObject = &object;
    queuedCount = 0;

    withdrawalPending = 1;
    unload(&object);
    CHECK(object.DriverUnload == unload && workDevice == &testWorkDevice);
    CHECK(!testWorkDevice.Deleted && !objectReferences);
    withdrawalPending = 0;

    localDereferenceDeferDelete(&dummyCell);
    CHECK(queuedCount == 1 && localDefer[0].Busy);
    unload(&object);
    CHECK(object.DriverUnload == unload && workDevice == &testWorkDevice);
    CHECK(!testWorkDevice.Deleted && objectReferences == 1 && lastReferenced == &object);
    unload(&object);
    CHECK(object.DriverUnload == unload && objectReferences == 1);

    queuedItems[0]->WorkerRoutine(queuedItems[0]->Parameter);
    unload(&object);
    CHECK(!object.DriverUnload && !workDevice && testWorkDevice.Deleted);
    CHECK(objectReferences == 1 && lastDropped == &object);
}

static long WKW120_STDCALL failVendorEntry(void *stub, const WKW120_KMDF_VENDOR *vendor,
                                          void *object, void *path)
{
    CHECK(stub == (void *)DriverEntry && vendor->Entry == image + 0x1120);
    CHECK(object == testWorkDevice.DriverObject && path && !localDefer[0].Busy);
    localDereferenceDeferDelete(&dummyCell);
    return STATUS_UNSUCCESSFUL;
}

static void failedEntryWithDeferredDrop(void)
{
    DRIVER_OBJECT object = { 0 };
    DRIVER_EXTENSION extension = { 0 };
    UNICODE_STRING path;
    unsigned returns = imageReturns;

    initTestImage(entryImage, 0x2000);
    put32(entryImage + 0x58 + 16, 0x1120);
    strcpy((char *)entryImage + 0x250, "NDIS.SYS");
    strcpy((char *)entryImage + 0x272, "NdisMRegisterMiniportDriver");
    RtlInitUnicodeString(&path, L"System\\CurrentControlSet\\Services\\Class\\Net\\0001");
    object.DriverExtension = &extension;
    queuedCount = 0;
    entryFixture = 1;
    adoptedEntry = failVendorEntry;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(extension.AddDevice == keptAddDevice && object.DriverUnload == unload);
    CHECK(!object.Flags);
    CHECK(image && imageReturns == returns && nativeLease == entryImage);
    CHECK(queuedCount == 1 && localDefer[0].Busy);

    queuedItems[0]->WorkerRoutine(queuedItems[0]->Parameter);
    unload(&object);
    CHECK(!image && imageReturns == returns + 1 && !workDevice && !nativeLease);
    adoptedEntry = NULL;
    entryFixture = 0;
}

/* A companion the system's loader refused fails the entry; the work device,
 * the driver's last, goes with DRVO_UNLOAD_INVOKED set so that NTKERN.VXD
 * runs no unload inside DriverEntry (record 0083, section 3.3), and the
 * driver's Flags are put back. */
static void companionRefusedEntry(void)
{
    DRIVER_OBJECT object = { 0 };
    DRIVER_EXTENSION extension = { 0 };
    UNICODE_STRING path;
    unsigned closes = leaseCloses;
    ULONG flags;

    RtlInitUnicodeString(&path, L"System\\CurrentControlSet\\Services\\Class\\Net\\0001");
    for (flags = 0; flags < 2; ++flags) {
        memset(&object, 0, sizeof(object));
        memset(&extension, 0, sizeof(extension));
        object.DriverExtension = &extension;
        object.Flags = flags | 0x10;
        deleteFlags = 0;
        entryFixture = 1;
        companionRefused = 1;
        consoleLength = 0;
        console[0] = 0;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        companionRefused = 0;
        entryFixture = 0;
        CHECK(testWorkDevice.Deleted && !workDevice && !image && !nativeLease);
        CHECK(deleteFlags == (0x10 | 1));
        CHECK(object.Flags == (flags | 0x10));
        CHECK(!object.DriverUnload && !extension.AddDevice && leaseCloses == closes);
        console[consoleLength] = 0;
        CHECK(strstr(console, "WKN6R: companion bind 00000001\n") != NULL);
    }
}

/* Image placement and release on both paths of record 0134's amendment. */
static void imagePages(void)
{
    static const char fallback[] = "WKN6R: image pages refused, pool used\n";
    unsigned returns = imageReturns, traceStart;

    testSePages = 0;
    vmmPages = 0;
    traceStart = consoleLength;
    image = imageAllocate(0x3000);
    CHECK(image && !imageHandle && !vmmPages && !vmmRaw && consoleLength == traceStart);
    imageRelease();
    CHECK(!image && !vmmFrees && imageReturns == returns + 1);

    testSePages = 1;
    image = imageAllocate(0x9477f8);
    CHECK(image && vmmPages == 0x948 && vmmPteReads == vmmPages &&
          imageHandle == 0x5a5a && !((ULONG_PTR)image & 0xfff));
    image[0x9477f7] = 1;
    imageRelease();
    CHECK(!image && !imageHandle && vmmFrees == 1 && vmmFreeHandle == 0x5a5a && !vmmRaw &&
          imageReturns == returns + 1);
    imageRelease();                      /* nothing left: no second release */
    CHECK(vmmFrees == 1);

    vmmRefuse = 1;
    image = imageAllocate(0x3000);
    CHECK(image && !imageHandle && vmmPages == 3 && !vmmRaw);
    imageRelease();
    CHECK(!image && vmmFrees == 1 && imageReturns == returns + 2);
    vmmRefuse = 0;

    vmmMisalign = 1;
    image = imageAllocate(0x1001);
    CHECK(image && !imageHandle && vmmPages == 2 && vmmFrees == 2 && !vmmRaw);
    imageRelease();
    CHECK(imageReturns == returns + 3);
    vmmMisalign = 0;

    vmmBadPte = 1;
    traceStart = consoleLength;
    image = imageAllocate(0x3000);
    CHECK(image && !imageHandle && vmmPages == 3 && vmmPteReads == 2 &&
          vmmFrees == 3 && vmmFreeHandle == 0x5a5a && !vmmRaw);
    CHECK(consoleLength == traceStart + sizeof(fallback) - 1 &&
          !memcmp(console + traceStart, fallback, sizeof(fallback) - 1));
    imageRelease();
    CHECK(imageReturns == returns + 4);
    vmmBadPte = 0;

    /* A refused release: the pages stay the system's, the pool is not asked. */
    image = imageAllocate(0x2000);
    CHECK(image && imageHandle == 0x5a5a);
    vmmFreeFail = 1;
    imageRelease();
    CHECK(!image && !imageHandle && vmmFrees == 4 && vmmRaw && imageReturns == returns + 4);
    vmmFreeFail = 0;
    free(vmmRaw);
    vmmRaw = NULL;
    imageReturns = returns;
    vmmFrees = 0;
    testSePages = 0;
}

int main(void)
{
    imagePages();
    adoptedVendorEntry();
    randomForm();
    wmiForms();
    wifiForms();
    realtekForms();
    stallForm();
    companionResolver();
    firmwareOpens();
    cngBinding();
    imageNames();
    driverDescriptions();
    level();
    unresolved();
    unloadWithDeferredDrop();
    failedEntryWithDeferredDrop();
    companionRefusedEntry();
#ifdef WK_W120_THREAD_ROUTE_0150
    routeWaits();
    routeWiring();
    routeRundown();
    routeDriverEntry();
#endif
    printf("wkn6load9x: %u checks passed\n", checks);
    return 0;
}
