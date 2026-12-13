/* WKN6R.SYS loader: route B on Windows 98 Second Edition and Me (design
 * record 0119, sections 4.2 and 4.3). NDIS.VXD loads a copy of this image as
 * an adopted Net instance's miniport; the loader takes the vendor image from
 * its record 0044 companion, binds it (the layer first, then the route's local
 * forms, then the native names the system's loader bound into the companion)
 * and calls the vendor's entry with this driver object.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6_ROUTE_9X
#define WKN6_ROUTE_9X
#endif
#include "wkn6sys.h"
#include "../kernel/wkw120vxd.h"
#include "../include/wkn51path.h"
#include "../rt/rtsha256.h"
#ifdef WK_W120_THREAD_ROUTE_0150
#include "../kernel/wkcc.h"
#endif

#ifndef WK6L9_TEST
#define WK6L9_API __stdcall
PVOID WK6L9_API WkN51NativeProbe(unsigned, PVOID, const char *);
#endif

#include "wkn9xroute.h"

#define LOAD_TAG 0x52364e57UL
#define WK6L9_STATUS_WMI_GUID_NOT_FOUND ((NTSTATUS)0xc0000295L)

typedef NTSTATUS (NTAPI *VENDOR_ENTRY)(PDRIVER_OBJECT, PUNICODE_STRING);
#ifndef WKN6_CALL_ENTRY
#define WKN6_CALL_ENTRY(address, object, path) ((VENDOR_ENTRY)(address))(object, path)
#endif

static PUCHAR image;
/* VMM's handle of the image's pages (0: the image is pool). */
static ULONG imageHandle;
static PVOID nativeLease;
static PDEVICE_OBJECT workDevice;
static PDRIVER_UNLOAD chainedUnload;
static int unloadReferenced;
static char levelText[8];
static int levelRead;
/* The WPA door's OID buffer is 127 bytes, including the answer's NUL. */
static char driverDescription[127];
static WCHAR driverInstanceName[sizeof(driverDescription)];

/* NTKERN's DbgPrint does not reach the guest's debug console. */
static void routeText(const char *text)
{
    while (*text) WkCcOutByte(0xe9, (unsigned char)*text++);
}

static void routeHex(const char *label, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int bit;
    routeText(label);
    for (bit = 28; bit >= 0; bit -= 4) WkCcOutByte(0xe9, (unsigned char)digits[(value >> bit) & 15]);
}

static void routeLine(const char *label, ULONG value)
{
    routeHex(label, value);
    routeText("\n");
}

/* The glue can trace at DISPATCH_LEVEL. These lines use only port I/O
 * and read-only text. */
void WkN6Sys9xTrace(const char *label, ULONG value)
{
    routeLine(label, value);
}

void WkN6Sys9xTracePair(const char *first, ULONG one, const char *second, ULONG two)
{
    routeHex(first, one);
    routeLine(second, two);
}

#ifdef WKN6_TRACE
/* The trace build's line parts (wkn6trace.h) on the same port. */
void WkN6SysTrace(const char *text)
{
    routeText(text);
}

void WkN6SysTraceValue(const char *label, ULONG value)
{
    routeHex(label, value);
}
#endif

static void routeName(const char *label, const UNICODE_STRING *name)
{
    unsigned i, count = name && name->Buffer ? name->Length / sizeof(WCHAR) : 0;
    routeText(label);
    if (count > 300) count = 300;
    for (i = 0; i < count; ++i) {
        WCHAR c = name->Buffer[i];
        WkCcOutByte(0xe9, (unsigned char)(c >= 32 && c <= 126 ? c : '?'));
    }
    routeText("\n");
}

static void zeroBytes(PVOID p, ULONG n)
{
    PUCHAR q = p;
    while (n--) *q++ = 0;
}

static int sameName(const char *a, const char *b)
{
    unsigned x, y;
    do {
        x = (unsigned char)*a++; y = (unsigned char)*b++;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    } while (x);
    return 1;
}

/* ------------------------------------------------------------------ */
/* The route's local kernel forms (record 0119, section 4.3, question */
/* 923), bound for the routed image only.                             */
/* ------------------------------------------------------------------ */

/* Windows' answer for a block no provider registered: on the 98 family the
 * kit can register none (the supplement holds these names for that reason). */
static NTSTATUS NTAPI localWmiOpenBlock(PVOID guid, ULONG access, PVOID *object)
{
    (void)guid; (void)access;
    if (object) *object = NULL;
    return WK6L9_STATUS_WMI_GUID_NOT_FOUND;
}

static NTSTATUS NTAPI localWmiQueryAllData(PVOID block, PULONG size, PVOID buffer)
{
    (void)block; (void)size; (void)buffer;
    return STATUS_INVALID_HANDLE;
}

/* RtlRandomEx: a value in [0, MAXLONG - 1], the caller's seed updated.
 * Park and Miller's minimal standard generator by Schrage's method, so no
 * 64-bit helper is imported. A seed of 0 or MAXLONG is moved into the
 * generator's domain first. */
static ULONG NTAPI localRandomEx(PULONG seed)
{
    LONG x = (LONG)(*seed & 0x7fffffffUL), hi, lo;
    if (x == 0 || x == 0x7fffffffL) x = 1;
    hi = x / 127773L;
    lo = x % 127773L;
    x = 16807L * lo - 2836L * hi;
    if (x <= 0) x += 0x7fffffffL;
    *seed = (ULONG)x;
    return (ULONG)x;
}

/* KeRegisterBugCheckReasonCallback: NTKERN keeps no list of bug-check
 * reason callbacks, so the record is refused (FALSE, Windows' answer for a
 * record it does not take) and its deregistration finds nothing. */
static BOOLEAN NTAPI localRegisterBugCheckReason(PVOID record, PVOID routine, ULONG reason, PUCHAR component)
{
    (void)record; (void)routine; (void)reason; (void)component;
    return FALSE;
}

static BOOLEAN NTAPI localDeregisterBugCheckReason(PVOID record)
{
    (void)record;
    return FALSE;
}

/* KeFlushQueuedDpcs, at PASSIVE_LEVEL: the 98 family runs on one processor,
 * so a marker DPC queued behind the DPCs already queued (KeInsertQueueDpc
 * puts a medium-importance DPC at the tail) has run once they have. The
 * kernel-mode wait keeps the stack's marker and event resident. */
static VOID NTAPI localDpcMarker(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    (void)dpc; (void)first; (void)second;
    KeSetEvent((PKEVENT)context, 0, FALSE);
}

static VOID NTAPI localFlushQueuedDpcs(VOID)
{
    KDPC marker;
    KEVENT done;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    KeInitializeDpc(&marker, localDpcMarker, &done);
    KeInsertQueueDpc(&marker, NULL, NULL);
    KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
}

/* KeGetCurrentProcessorNumberEx, a Windows 7 name the 98 family's WDM
 * supplement registers only at the WDM 6.00 level: the 98 family runs on
 * one processor, so the number is group 0, processor 0. With the WDM 1.20
 * level (the RTL8157 reading on 98 SE, autoadopt-r5) the companion carried
 * the name and the system's loader refused it as undefined. */
typedef struct { USHORT Group; UCHAR Number; UCHAR Reserved; } WK6L9_PROCESSOR_NUMBER;

static ULONG NTAPI localGetCurrentProcessorNumberEx(PVOID number)
{
    WK6L9_PROCESSOR_NUMBER *n = number;
    if (n) { n->Group = 0; n->Number = 0; n->Reserved = 0; }
    return 0;
}

/* IoVolumeDeviceToDosName (Realtek's rt86win7.sys imports it): the 98
 * family has no mount manager and no service that ties a device object to a
 * drive letter (record 0094, RtlVolumeDeviceToDosName), and the supplement
 * holds the name there (record 0090). Windows asks the mount manager and
 * returns its failure when there is none to open; here that answer, object
 * name not found, the caller's string untouched. */
#define WK6L9_STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034L)

static NTSTATUS NTAPI localVolumeDeviceToDosName(PVOID volume, PUNICODE_STRING dosName)
{
    (void)volume; (void)dosName;
    return WK6L9_STATUS_OBJECT_NAME_NOT_FOUND;
}

/* ObDereferenceObjectDeferDelete (rt86win7.sys): drop a reference so that a
 * final delete never runs in the caller's context, at any IRQL (the caller
 * may hold locks the delete needs), but later at PASSIVE_LEVEL in a worker.
 * NTKERN has no deferred form. The drop goes to the executive's delayed queue
 * through one of a fixed set of the stub's own work items, taken without
 * allocating (record 0086 found no allocation-free hand-off on NT, which is
 * why the NT backend keeps the name native-only). With every item busy the
 * drop is made in place and traced. */
#define LOCAL_DEFER_ITEMS 16

typedef struct {
    WORK_QUEUE_ITEM Item;
    PVOID Object;
    volatile LONG Busy;
} LOCAL_DEFER;

static LOCAL_DEFER localDefer[LOCAL_DEFER_ITEMS];

static VOID NTAPI localDeferredDrop(PVOID context)
{
    LOCAL_DEFER *d = context;
    PVOID object = d->Object;
    d->Object = NULL;
    ObfDereferenceObject(object);
    InterlockedExchange((PLONG)&d->Busy, 0);
}

static VOID NTAPI localDereferenceDeferDelete(PVOID object)
{
    unsigned i;
    for (i = 0; i < LOCAL_DEFER_ITEMS; ++i) {
        LOCAL_DEFER *d = &localDefer[i];
        if (InterlockedExchange((PLONG)&d->Busy, 1)) continue;
        d->Object = object;
        ExInitializeWorkItem(&d->Item, localDeferredDrop, d);
        ExQueueWorkItem(&d->Item, DelayedWorkQueue);
        return;
    }
    routeLine("WKN6R: deferred dereference in place, items busy, object=", (ULONG)(ULONG_PTR)object);
    ObfDereferenceObject(object);
}

/* memcmp (Realtek's rt630x86.sys imports it from ntoskrnl.exe, which on the
 * 98 family exports none): the C library's contract, the sign of the first
 * differing byte pair read as unsigned char. */
static int __cdecl localMemcmp(const void *first, const void *second, SIZE_T bytes)
{
    const UCHAR *a = first, *b = second;
    for (; bytes; --bytes, ++a, ++b)
        if (*a != *b) return *a < *b ? -1 : 1;
    return 0;
}

/* KeRaiseIrql as an export of hal.dll (LANWIN6.SYS imports it; the x86 HALs
 * of NT export it, the 98 family's HAL exports only KfRaiseIrql, which the
 * DDK's KeRaiseIrql macro calls): the old level written, the new one set. */
static VOID NTAPI localRaiseIrql(KIRQL level, PKIRQL old)
{
    KeRaiseIrql(level, old);
}

/* KeStallExecutionProcessor for the routed image (record 0119, amendment
 * "Stall polls at PASSIVE_LEVEL"). NT preempts a thread that polls with
 * stalls at PASSIVE_LEVEL when its quantum ends, so the thread it waits for
 * runs; the 98 family preempts no ring-0 code but for interrupts, so the
 * same poll spins for ever when the awaited thread is blocked. Windows 7's
 * netr28u.sys polls its command queue so from its OID path while its worker
 * waits in a synchronous control transfer. After a run of PASSIVE_LEVEL
 * stalls as long as a quantum, the form waits once, as preemption would. */
#define STALL_RUN_LIMIT ((ULONGLONG)100000)  /* 10 ms, KeQueryInterruptTime's 100 ns units */
#define STALL_RUN_GAP ((ULONGLONG)10000)     /* 1 ms of other work between stalls ends a run */
#define STALL_YIELD_INTERVAL (-10000)        /* 1 ms, relative */
static ULONGLONG stallRunStart, stallRunEnd, stallRunSum;
static int stallRunOpen;
/* Set while the glue calls the image's ShutdownHandlerEx at the system's
 * exit (wkn6sys.c, sysShutdown): the system is going down and no wait is
 * to be made then. */
static volatile LONG stallQuiet;

/* Both the clock and the stalls asked for count, so a clock that does not
 * advance while stalling still ends the run. */
static int stallRunExpired(ULONGLONG before, ULONGLONG after, ULONG microseconds)
{
    if (!stallRunOpen || before < stallRunEnd || before - stallRunEnd > STALL_RUN_GAP) {
        stallRunOpen = 1;
        stallRunStart = before;
        stallRunSum = 0;
    }
    stallRunEnd = after;
    stallRunSum += (ULONGLONG)microseconds * 10;
    return after - stallRunStart >= STALL_RUN_LIMIT || stallRunSum >= STALL_RUN_LIMIT;
}

static VOID NTAPI localStallExecutionProcessor(ULONG microseconds)
{
    LARGE_INTEGER interval;
    ULONGLONG before;
    /* ntddk.h: KeDelayExecutionThread at PASSIVE_LEVEL only; a stall above
     * it is not preemptible on NT either. */
    if (stallQuiet || KeGetCurrentIrql() != PASSIVE_LEVEL) {
        KeStallExecutionProcessor(microseconds);
        return;
    }
    before = KeQueryInterruptTime();
    KeStallExecutionProcessor(microseconds);
    if (!stallRunExpired(before, KeQueryInterruptTime(), microseconds)) return;
    stallRunOpen = 0;
    interval.QuadPart = STALL_YIELD_INTERVAL;
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

/* The glue's NdisStallExecution on the 98 family: the same form, so a poll
 * through NDIS waits as one through hal.dll does. */
void WkN6Sys9xStall(ULONG microseconds)
{
    localStallExecutionProcessor(microseconds);
}

void WkN6Sys9xStallQuiet(int quiet)
{
    stallRunOpen = 0;
    stallQuiet = quiet ? 1 : 0;
}

/* Not in WkN6RLocalHal: the companion keeps binding the native name, and
 * the installer's and the converter's name sets stay as they are. */
static PVOID localStallImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    (void)context; (void)ordinal;
    if (!name || !sameName(module, "hal.dll") || !sameName(name, "KeStallExecutionProcessor"))
        return NULL;
    return (PVOID)localStallExecutionProcessor;
}

#ifndef WK6L9_TEST
#include "wkn6lmath.h"
#endif

/* Native targets are taken from the same companion binding the vendor would
 * use. In particular ExFreePoolWithTag must receive the original tag. */
typedef PVOID (NTAPI *POOL_ALLOCATE)(POOL_TYPE, SIZE_T);
typedef PVOID (NTAPI *POOL_ALLOCATE_TAG)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (NTAPI *POOL_FREE)(PVOID);
typedef VOID (NTAPI *POOL_FREE_TAG)(PVOID, ULONG);

enum { LOCAL_ALLOCATE, LOCAL_ALLOCATE_TAG, LOCAL_FREE, LOCAL_FREE_TAG, LOCAL_POOL_COUNT };
static PVOID nativePool[LOCAL_POOL_COUNT];

/* The trace build logs each vendor pool allocation and free, so the last
 * lines before a fault in VMM's heap name the block involved. */
#ifdef WKN6_TRACE
#define LOCAL_POOL_TRACE(label, value) WkN6Sys9xTrace(label, (ULONG)(ULONG_PTR)(value))
#else
#define LOCAL_POOL_TRACE(label, value) ((void)0)
#endif

/* The reserve stands in for NonPagedPool (0) and NonPagedPoolMustSucceed (2)
 * only: its blocks are 8-byte aligned, not cache aligned (types 4 and 6). */
static int localReserved(POOL_TYPE pool)
{
    return pool == NonPagedPool || (ULONG)pool == 2;
}

/* Every block given out is recorded, and a free is passed on only for a
 * recorded block (wkn6rlive.h): VMM's heap faults on a second free. */
static PVOID localRecord(PVOID result, int zero, PVOID pc)
{
    WkN6Sys9xLiveAdd(result, zero);
    LOCAL_POOL_TRACE("WKN6R: pool alloc va=", result);
    SYS9X_WATCH_NOTE("pool alloc", result, pc, 'A');
    SYS9X_PAGE_WATCH("pool alloc", pc);
    (void)pc;
    return result;
}

static PVOID NTAPI localAllocatePool(POOL_TYPE pool, SIZE_T size)
{
    PVOID result;
    int zero = WkN6Sys9xLiveKind(size);
    LOCAL_POOL_TRACE("WKN6R: pool alloc size=", size);
    size = WkN6Sys9xPoolBytes(size);
    if (!WkN6Sys9xTryPool(pool, size, &result))
        result = ((POOL_ALLOCATE)nativePool[LOCAL_ALLOCATE])(pool, size);
    if (!result && localReserved(pool)) result = WkN6Sys9xReserveFallback(size);
    return localRecord(result, zero, SYS9X_WATCH_CALLER(pool));
}

static PVOID NTAPI localAllocatePoolWithTag(POOL_TYPE pool, SIZE_T size, ULONG tag)
{
    PVOID result;
    int zero = WkN6Sys9xLiveKind(size);
    LOCAL_POOL_TRACE("WKN6R: pool alloc size=", size);
    size = WkN6Sys9xPoolBytes(size);
    if (!WkN6Sys9xTryPool(pool, size, &result))
        result = ((POOL_ALLOCATE_TAG)nativePool[LOCAL_ALLOCATE_TAG])(pool, size, tag);
    if (!result && localReserved(pool)) result = WkN6Sys9xReserveFallback(size);
    return localRecord(result, zero, SYS9X_WATCH_CALLER(pool));
}

/* After the record's decision (live: passed on): 1, the caller passes
 * the free on to the system. */
static int localReleasable(PVOID address, int live)
{
    if (WkN6Sys9xReserveFree(address, live)) {
        SYS9X_WATCH_NOTE("pool free", address, NULL, 'R');
        return 0;
    }
    if (!live && WkN6Sys9xHeld(address)) {             /* its first free is held */
        SYS9X_WATCH_NOTE("pool free", address, NULL, 'H');
        return 0;
    }
    if (WkN6Sys9xTryFree(address)) {
        SYS9X_WATCH_NOTE("pool free", address, NULL, 'P');
        return 0;
    }
    SYS9X_WATCH_NOTE("pool free", address, NULL, live ? 'N' : 'X');
    return live;
}

/* A free held while MiniportInitializeEx ran (wkn6sys.c), made now. */
static VOID localFreeHeld(PVOID address, ULONG_PTR tagged, ULONG_PTR tag)
{
    if (!localReleasable(address, 1)) return;
    if (tagged) ((POOL_FREE_TAG)nativePool[LOCAL_FREE_TAG])(address, (ULONG)tag);
    else ((POOL_FREE)nativePool[LOCAL_FREE])(address);
}

static VOID NTAPI localFreePool(PVOID address)
{
    int live;
    LOCAL_POOL_TRACE("WKN6R: pool free va=", address);
    SYS9X_WATCH_NOTE("pool free", address, SYS9X_WATCH_CALLER(address), 'E');
    SYS9X_PAGE_WATCH("pool free", SYS9X_WATCH_CALLER(address));
    live = WkN6Sys9xLiveTake(address);
    if (live && WkN6Sys9xHoldFree(localFreeHeld, address, 0, 0)) return;
    if (localReleasable(address, live)) ((POOL_FREE)nativePool[LOCAL_FREE])(address);
}

static VOID NTAPI localFreePoolWithTag(PVOID address, ULONG tag)
{
    int live;
    LOCAL_POOL_TRACE("WKN6R: pool free va=", address);
    SYS9X_WATCH_NOTE("pool free", address, SYS9X_WATCH_CALLER(address), 'E');
    SYS9X_PAGE_WATCH("pool free", SYS9X_WATCH_CALLER(address));
    live = WkN6Sys9xLiveTake(address);
    if (live && WkN6Sys9xHoldFree(localFreeHeld, address, 1, tag)) return;
    if (localReleasable(address, live)) ((POOL_FREE_TAG)nativePool[LOCAL_FREE_TAG])(address, tag);
}

/* The names from _aulldvrm on are for the 98 and Me Wi-Fi import plan
 * (record 0122, section 5.1): Windows 7's netr28u.sys, netw5v32.sys and
 * NETw4v32.sys import them. */
const WKPB_ENTRY WkN6RLocal[] = {
    { "IoWMIOpenBlock", (PVOID)localWmiOpenBlock },
    { "IoWMIQueryAllData", (PVOID)localWmiQueryAllData },
    { "RtlRandomEx", (PVOID)localRandomEx },
    { "_aulldvrm", (PVOID)localAulldvrm },
    { "_chkstk", (PVOID)localChkstk },
    { "KeFlushQueuedDpcs", (PVOID)localFlushQueuedDpcs },
    { "KeRegisterBugCheckReasonCallback", (PVOID)localRegisterBugCheckReason },
    { "KeDeregisterBugCheckReasonCallback", (PVOID)localDeregisterBugCheckReason },
    { "KeGetCurrentProcessorNumberEx", (PVOID)localGetCurrentProcessorNumberEx },
    /* Record 0119, section 4.3: Realtek's rt86win7.sys and rt630x86.sys,
     * Atheros' arusb_win7.sys. */
    { "IoVolumeDeviceToDosName", (PVOID)localVolumeDeviceToDosName },
    { "ObDereferenceObjectDeferDelete", (PVOID)localDereferenceDeferDelete },
    { "memcmp", (PVOID)localMemcmp }
};
const unsigned long WkN6RLocalCount = sizeof(WkN6RLocal) / sizeof(WkN6RLocal[0]);

/* The local forms of hal.dll names, bound for the routed image only. */
const WKPB_ENTRY WkN6RLocalHal[] = {
    { "KeRaiseIrql", (PVOID)localRaiseIrql }
};

/* Keep these out of the unconditional table. The companion generator
 * omits that table's names, and these wrappers need the original imports. */
static const WKPB_ENTRY WkN6RLocalSePool[LOCAL_POOL_COUNT] = {
    { "ExAllocatePool", (PVOID)localAllocatePool },
    { "ExAllocatePoolWithTag", (PVOID)localAllocatePoolWithTag },
    { "ExFreePool", (PVOID)localFreePool },
    { "ExFreePoolWithTag", (PVOID)localFreePoolWithTag }
};

/* ------------------------------------------------------------------ */
/* The companion's bound native names                                 */
/* ------------------------------------------------------------------ */

/* Context NULL: called by the layer's resolver for an ndis.sys name on its
 * native-forward list. Context non-NULL: the generic resolver, which never
 * answers ndis.sys, so no handle-taking native name binds past the layer. */
static PVOID companionFind(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    char symbol[256], digits[6];
    unsigned i = 0, n = 0;
    int ndis = sameName(module, "ndis.sys");
    if (!nativeLease || (context && ndis) || (ndis && !name)) return NULL;
    while (*module && i < sizeof(symbol) - 8) {
        char c = *module++;
        symbol[i++] = c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
    }
    if (*module) return NULL;
    symbol[i++] = '!';
    if (name) {
        while (*name && i < sizeof(symbol) - 1) symbol[i++] = *name++;
        if (*name) return NULL;
    } else {
        if (ordinal > 0xffff) return NULL;
        symbol[i++] = '#';
        do { digits[n++] = (char)('0' + ordinal % 10); ordinal /= 10; } while (ordinal);
        while (n) symbol[i++] = digits[--n];
    }
    symbol[i] = 0;
    return WkN51NativeProbe(WK51_NATIVE_FIND, nativeLease, symbol);
}

#ifdef WK_W120_THREAD_ROUTE_0150
/* The private bridge supplies these only for the gated mapping. */
static ULONG (NTAPI *routeStopping)(ULONG_PTR, PKEVENT *);
static ULONG_PTR routeOwner;

/* Record 0150, sections 2 and 4.5. The ordinary sites need the native
 * dispatcher. The provider can wait only on tracked bodies. */
static const struct {
    ULONG ReturnRva;
    int Native;
} waitSites[] = {
    { 0x034ed4, 1 },
    { 0x3719df, 1 },
    { 0x37256e, 0 },
    { 0x372627, 1 },
    { 0x3745f8, 1 },
    { 0x375cdd, 0 }
};
#define WAIT_SITE_COUNT (sizeof(waitSites) / sizeof(waitSites[0]))
#define WAIT_CALL_BYTES 6
#define WAIT_IAT_BYTES 4

/* Resident data, set at bind before DriverEntry can publish any caller. */
static struct {
    ULONG_PTR Base;
    ULONG Size;
    PVOID Native;
    PVOID Provider;
} waitTargets;
static volatile LONG unknownWaitLogged;

/* The binder supplies the RVA of this image's named single-wait IAT cell
 * after relocation and before replacing any import. */
int WkN6RPrepareWait(const UCHAR *base, ULONG size, ULONG waitIatRva, PVOID providerWait)
{
    ULONG_PTR cell;
    unsigned i, byte;
    PVOID native;

    if (!base || !providerWait || waitIatRva > size || size - waitIatRva < WAIT_IAT_BYTES)
        return 0;
    cell = (ULONG_PTR)(base + waitIatRva);
    for (i = 0; i < WAIT_SITE_COUNT; ++i) {
        const UCHAR *call;
        if (waitSites[i].ReturnRva >= size) return 0;
        call = base + (waitSites[i].ReturnRva - WAIT_CALL_BYTES);
        if (call[0] != 0xff || call[1] != 0x15) return 0;
        for (byte = 0; byte < WAIT_IAT_BYTES; ++byte)
            if (call[2 + byte] != (UCHAR)(cell >> (8 * byte))) return 0;
    }

    /* WK51_NATIVE_FIND returns the NTKERN target, which outlives the lease. */
    native = companionFind(NULL, "ntoskrnl.exe", "KeWaitForSingleObject", 0);
    if (!native) return 0;
    waitTargets.Base = (ULONG_PTR)base;
    waitTargets.Size = size;
    waitTargets.Native = native;
    waitTargets.Provider = providerWait;
    unknownWaitLogged = 0;
    return 1;
}

PVOID NTAPI WkN6RKeWaitSelect(ULONG_PTR returnPc)
{
    ULONG_PTR rva = returnPc - waitTargets.Base;
    unsigned i;

    if (returnPc >= waitTargets.Base && rva < waitTargets.Size)
        for (i = 0; i < WAIT_SITE_COUNT; ++i)
            if (rva == waitSites[i].ReturnRva) {
                if (waitSites[i].Native) return waitTargets.Native;
                /* Only the two joins come here, at PASSIVE_LEVEL. */
                routeLine("WKN6R: route 0150 join rva=", (ULONG)rva);
                return waitTargets.Provider;
            }

    if (!WK_XCHG(&unknownWaitLogged, 1))
        routeLine("WKN6R: unknown single-wait caller ", (ULONG)returnPc);
    return waitTargets.Provider;
}

/* Record 0150, section 4.1: the one image the route serves, its size and
 * full SHA-256, and the RVA of its KeWaitForSingleObject IAT cell (the
 * cell its six relocated wait sites address). */
#define ROUTE_IMAGE_SIZE 9730040UL
#define ROUTE_WAIT_CELL_RVA 0x37d0f0UL
static const unsigned char routeImageDigest[32] = {
    0x29, 0x39, 0xce, 0xa2, 0xd2, 0x04, 0x1c, 0x9b, 0x82, 0xfb, 0xe3, 0x44,
    0x63, 0xec, 0xd0, 0x61, 0xa9, 0xa8, 0x28, 0x60, 0x93, 0x63, 0xac, 0x2f,
    0x09, 0x7f, 0x31, 0xb8, 0x5c, 0xd8, 0x91, 0xd0
};

typedef NTSTATUS (NTAPI *ROUTE_CREATE_OWNED)(ULONG_PTR, PHANDLE, ULONG,
    POBJECT_ATTRIBUTES, HANDLE, PVOID, PVOID, PVOID);
/* NASM symbol _WkN6RKeWaitEntry: cdecl decoration, the build defaults to stdcall. */
void WK_CDECL WkN6RKeWaitEntry(void);

/* Set by the gate for the mapping being bound; NULL leaves every image on
 * today's resolution. The table and entries are boot-lifetime borrows. */
static const WKW120_ROUTE_THREAD_TABLE_V1 *routeTable;
static ULONG (NTAPI *routeStoppingEntry)(ULONG_PTR, PKEVENT *);

static int routeImageIs(const UCHAR *file, ULONG size, ULONG expectedSize,
    const unsigned char *expected)
{
    unsigned char actual[32];
    unsigned i;
    if (size != expectedSize) return 0;
    WkSha256(file, size, actual);
    for (i = 0; i < sizeof(actual); ++i)
        if (actual[i] != expected[i]) return 0;
    return 1;
}

static void clearRouteBinding(void)
{
    routeTable = NULL;
    routeStoppingEntry = NULL;
    routeStopping = NULL;
    routeOwner = 0;
}

/* 1: bind through the route table; 0: today's resolution; -1: refuse.
 * SE and Me with option 1 or 2 can answer ready. The first edition and
 * option 0 keep today's binding. */
static int routeGateAnswer(int imageMatches, int intel)
{
    const WKW120_ROUTE_THREAD_TABLE_V1 *table = NULL;
    unsigned answer;
    PVOID stopping;

    routeTable = NULL;
    routeStoppingEntry = NULL;
    if (intel || !imageMatches) return 0;
    answer = (unsigned)(ULONG_PTR)WkN51NativeProbe(WK51_ROUTE_THREAD_TABLE_V1, (PVOID)&table, NULL);
    routeLine("WKN6R: route 0150 image, table answer=", answer);
    if (answer == WKW120_ROUTE_THREAD_OUT_OF_SCOPE || answer == WKW120_ROUTE_THREAD_OPTION_OFF)
        return 0;
    if (answer != WKW120_ROUTE_THREAD_READY || !table || table->Size != sizeof(*table) ||
        !table->CreateOwned || !table->NewOwner || !table->KeWaitForSingleObject)
        return -1;
    stopping = WkN51NativeProbe(WK51_ROUTE_THREAD_STOPPING_V1, NULL, NULL);
    if (!stopping) return -1;
    routeTable = table;
    routeStoppingEntry = (ULONG (NTAPI *)(ULONG_PTR, PKEVENT *))stopping;
    return 1;
}

static NTSTATUS NTAPI routeCreate(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES attributes,
    HANDLE process, PVOID client, PVOID start, PVOID context)
{
    NTSTATUS status = ((ROUTE_CREATE_OWNED)routeTable->CreateOwned)(routeOwner, handle,
        access, attributes, process, client, start, context);
    /* The start routine's RVA names the vendor helper; every refusal on the
     * gated image is a fault of record 0150 (section 5). */
    routeLine("WKN6R: route 0150 create start rva=",
        (ULONG)((ULONG_PTR)start - (ULONG_PTR)image));
    routeLine("WKN6R: route 0150 create status=", (ULONG)status);
    return status;
}

/* The ntoskrnl.exe names of record 0137's table, for the gated mapping only. */
static PVOID routeThreadImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    const WKW120_ROUTE_THREAD_TABLE_V1 *table = routeTable;
    PVOID found = NULL;
    (void)context; (void)ordinal;
    if (!table || !name || !sameName(module, "ntoskrnl.exe")) return NULL;
    if (sameName(name, "PsCreateSystemThread")) found = (PVOID)routeCreate;
    else if (sameName(name, "KeWaitForSingleObject")) found = (PVOID)WkN6RKeWaitEntry;
#define ROUTE_THREAD_NAME(n) else if (sameName(name, #n)) found = table->n;
    WKW120_THREAD_NAMES(ROUTE_THREAD_NAME)
#undef ROUTE_THREAD_NAME
    if (found) {
        routeText("WKN6R: route 0150 binds ");
        routeLine(name, (ULONG)(ULONG_PTR)found);
    }
    return found;
}

/* After relocation and before DriverEntry: the cell holds the adapter and
 * the six sites address it. Then the mapping gets its owner tag from the
 * resident provider: unique for the boot, so a reloaded WKN6R never meets
 * the stopped owner of its previous load. */
static int routeFinishBind(ULONG imageSize)
{
    ULONG_PTR owner;
    if (!routeTable) return 1;
    if (imageSize < ROUTE_WAIT_CELL_RVA + sizeof(PVOID) ||
        *(PVOID *)(image + ROUTE_WAIT_CELL_RVA) != (PVOID)WkN6RKeWaitEntry ||
        !WkN6RPrepareWait(image, imageSize, ROUTE_WAIT_CELL_RVA, routeTable->KeWaitForSingleObject)) {
        routeText("WKN6R: route 0150 site check refused the bind\n");
        clearRouteBinding();
        return 0;
    }
    owner = ((ULONG_PTR (NTAPI *)(VOID))routeTable->NewOwner)();
    if (!owner) {
        routeText("WKN6R: route 0150 provider gave no owner, bind refused\n");
        clearRouteBinding();
        return 0;
    }
    routeOwner = owner;
    routeStopping = routeStoppingEntry;
    routeLine("WKN6R: route 0150 bound, owner=", (ULONG)routeOwner);
    return 1;
}

/* The owner exists from a successful bind through native withdrawal. */
int WkN6Sys9xRoute0150Bound(void)
{
    return routeOwner != 0;
}
#endif

static PVOID localPoolImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    PVOID found;
    unsigned i;
    /* All three systems: the frees are checked everywhere (wkn6rlive.h);
     * only 98 SE also routes large blocks to VMM pages (record 0134). */
    if (!name || !sameName(module, "ntoskrnl.exe")) return NULL;
    for (i = 0; i < LOCAL_POOL_COUNT; ++i) {
        if (!sameName(name, WkN6RLocalSePool[i].Name)) continue;
        /* A later image's failed lookup leaves the bound wrappers their target. */
        found = companionFind(context, module, name, ordinal);
        if (!found) return NULL;
        nativePool[i] = found;
        return WkN6RLocalSePool[i].Address;
    }
    return NULL;
}

/* The generic resolver continues to supply the kernel KDPC initializer
 * and all other kernel imports. Only the Intel INTA insert is redirected. */
static PVOID imageImport(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    if (sameName(module, "ntoskrnl.exe") && name && sameName(name, "KeInsertQueueDpc"))
        return (PVOID)WkN6Sys9xInsertPrivateDpc;
    return companionFind(context, module, name, ordinal);
}


/* Record 0136. The Windows 2000 DDK ndis.h defines the stdcall file
 * signature. Only NdisOpenFile changes; its handle belongs to NDIS.VXD. */
typedef VOID (NTAPI *NATIVE_OPEN_FILE)(WKN6_STATUS *, PVOID *, unsigned *,
    PUNICODE_STRING, PHYSICAL_ADDRESS);
static NATIVE_OPEN_FILE nativeFirmwareOpen;

/* The 98 SE DDK VMM.H gives the native OpenFile buffer size. */
#define FIRMWARE_PATH_CHARS 260

static WCHAR firmwareFold(WCHAR c)
{
    if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
    return c;
}

static int firmwareNameEqual(const WCHAR *name, unsigned count, const char *key)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        if (!key[i] || firmwareFold(name[i]) != firmwareFold(key[i])) return 0;
    return !key[count];
}

static int firmwareLeaf(const UNICODE_STRING *name)
{
    static const char *const devices[] = { "CON", "PRN", "AUX", "NUL",
        "CLOCK$", "CONIN$", "CONOUT$" };
    unsigned i, count, stem;
    const WCHAR *text;
    if (!name || !name->Buffer || !name->Length ||
        name->Length > name->MaximumLength ||
        name->Length % sizeof(WCHAR) || name->MaximumLength % sizeof(WCHAR))
        return 0;
    count = name->Length / sizeof(WCHAR);
    text = name->Buffer;
    if (count >= FIRMWARE_PATH_CHARS || text[0] == L' ' ||
        text[count - 1] == L'.' || text[count - 1] == L' ') return 0;
    stem = count;
    for (i = 0; i < count; ++i) {
        WCHAR c = text[i];
        if (c < L' ' || c > L'~' || c == L'\\' || c == L'/' || c == L':' ||
            c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' ||
            c == L'|') return 0;
        if (c == L'.' && stem == count) stem = i;
    }
    /* DOS also recognizes devices followed by an extension. */
    while (stem && text[stem - 1] == L' ') --stem;
    for (i = 0; i < sizeof(devices) / sizeof(*devices); ++i)
        if (firmwareNameEqual(text, stem, devices[i])) return 0;
    if (stem == 4 && text[3] >= L'0' && text[3] <= L'9' &&
        (firmwareNameEqual(text, 3, "COM") || firmwareNameEqual(text, 3, "LPT")))
        return 0;
    return 1;
}

static int firmwarePath(const char *leaf, WCHAR *buffer, UNICODE_STRING *path)
{
    static const WCHAR system[] = L"\\SYSTEM\\";
    const char *dir = (const char *)WkN51NativeProbe(WK51_NATIVE_DIRECTORY, NULL, NULL);
    ANSI_STRING source;
    unsigned bytes = 0, n, i, leafChars = 0;
    WCHAR drive;

    if (!dir) return 0;
    while (bytes < FIRMWARE_PATH_CHARS && dir[bytes]) ++bytes;
    if (bytes < 3 || bytes == FIRMWARE_PATH_CHARS) return 0;

    source.Buffer = (PCHAR)dir;
    source.Length = (USHORT)bytes;
    source.MaximumLength = (USHORT)(bytes + 1);
    path->Buffer = buffer;
    path->Length = 0;
    path->MaximumLength = FIRMWARE_PATH_CHARS * sizeof(WCHAR);
    if (!NT_SUCCESS(RtlAnsiStringToUnicodeString(path, &source, FALSE))) return 0;
    n = path->Length / sizeof(WCHAR);
    if (n < 3 || n >= FIRMWARE_PATH_CHARS) return 0;
    drive = firmwareFold(buffer[0]);
    if (drive < L'a' || drive > L'z' || buffer[1] != L':' || buffer[2] != L'\\')
        return 0;
    if (buffer[n - 1] == L'\\') {
        --n;
        --bytes;
    }
    while (leaf[leafChars]) ++leafChars;
    /* The native provider narrows the path before giving it to VMM. */
    if (bytes + sizeof(system) / sizeof(*system) + leafChars > FIRMWARE_PATH_CHARS)
        return 0;
    for (i = 0; system[i]; ++i) buffer[n++] = system[i];
    for (i = 0; i < leafChars; ++i) buffer[n++] = (WCHAR)leaf[i];
    buffer[n] = 0;
    path->Length = (USHORT)(n * sizeof(WCHAR));
    path->MaximumLength = (USHORT)(path->Length + sizeof(WCHAR));
    return 1;
}

static VOID NTAPI openFirmwareFile(WKN6_STATUS *status, PVOID *handle, unsigned *length,
    PUNICODE_STRING name, PHYSICAL_ADDRESS highest)
{
    static const struct {
        const char *Requested;
        const char *Target;
    } leaves[] = {
        { "Patch_7662.bin", "PAT7662.BIN" }
    };
    WCHAR buffer[FIRMWARE_PATH_CHARS];
    UNICODE_STRING path;
    unsigned i;

    *status = WKN6_STATUS_FAILURE;
    *handle = NULL;
    *length = 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !firmwareLeaf(name)) return;
    for (i = 0; i < sizeof(leaves) / sizeof(*leaves); ++i) {
        if (!firmwareNameEqual(name->Buffer, name->Length / sizeof(WCHAR), leaves[i].Requested))
            continue;
        if (!firmwarePath(leaves[i].Target, buffer, &path)) return;
        name = &path;
        break;
    }
    nativeFirmwareOpen(status, handle, length, name, highest);
    if (*status != WKN6_STATUS_SUCCESS) {
        *handle = NULL;
        *length = 0;
    }
#ifdef WKN6_TRACE
    if (name == &path) routeLine("WKN6R: native firmware path open ", *status);
#endif
}

static PVOID firmwareFind(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    if (!context && name && sameName(module, "ndis.sys") && sameName(name, "NdisOpenFile"))
        return (PVOID)openFirmwareFile;
    return companionFind(context, module, name, ordinal);
}

static int pinnedFirmwareImage(const UCHAR *file, ULONG size)
{
    static const unsigned char expected[] = {
        0xce, 0xd3, 0xa6, 0xd6, 0x73, 0xd4, 0x60, 0x46, 0x29, 0xdf, 0xa1, 0x98,
        0x0a, 0x74, 0x93, 0xfd, 0xa4, 0x5a, 0x1d, 0x13, 0x20, 0xdb, 0x18, 0x3b,
        0x4a, 0xfb, 0xe1, 0xd4, 0x27, 0xa2, 0xd4, 0xc6
    };
    unsigned char actual[sizeof(expected)];
    unsigned i;
    if (size != 1742512UL) return 0;
    WkSha256(file, size, actual);
    for (i = 0; i < sizeof(expected); ++i)
        if (actual[i] != expected[i]) return 0;
    return 1;
}

static void selectNativeResolver(WKPB_RESOLVER *native, const UCHAR *file, ULONG fileSize)
{
    native->Module = NULL; native->Table = NULL; native->Count = 0;
    native->Callback = companionFind; native->Context = NULL;
    nativeFirmwareOpen = NULL;
    /* The same supplement probes distinguish SE and Me from First Edition. */
    if (!WkN6Sys9xNativeRwLock())
        return;
    if (!pinnedFirmwareImage(file, fileSize)) return;
    nativeFirmwareOpen = (NATIVE_OPEN_FILE)companionFind(NULL, "ndis.sys", "NdisOpenFile", 0);
    if (nativeFirmwareOpen) native->Callback = firmwareFind;
}

typedef struct { ULONG Count; WKPB_RESULT First; } BIND_MISSES;

static void unresolvedImport(void) { }

static void copyName(char *dest, unsigned size, const char *name)
{
    unsigned i = 0;
    if (name) for (; i + 1 < size && name[i]; ++i) dest[i] = name[i];
    dest[i] = 0;
}

static PVOID recordUnresolved(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    BIND_MISSES *misses = context;
    char moduleText[64], nameText[128];
    copyName(moduleText, sizeof(moduleText), module);
    copyName(nameText, sizeof(nameText), name ? name : "(none)");
    if (!misses->Count) {
        copyName(misses->First.Module, sizeof(misses->First.Module), module);
        copyName(misses->First.Name, sizeof(misses->First.Name), name);
        misses->First.Ordinal = ordinal;
    }
    if (misses->Count != 0xffffffffUL) ++misses->Count;
    routeText("WKN6R: unresolved ");
    routeText(moduleText);
    routeText("!");
    routeText(nameText);
    routeLine(" ordinal=", ordinal);
    /* The binder visits the remaining imports; the image is refused after. */
    return (PVOID)unresolvedImport;
}

/* ------------------------------------------------------------------ */
/* The Net instance and the companion                                  */
/* ------------------------------------------------------------------ */

static int imageName(const KEY_VALUE_PARTIAL_INFORMATION *v, ULONG returned, ULONG capacity, char *out)
{
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data), i, n;
    const WCHAR *text = (const WCHAR *)v->Data;
    if (returned > capacity || returned < header || v->Type != REG_SZ ||
        v->DataLength < 4 || v->DataLength > 512 || (v->DataLength & 1) ||
        v->DataLength > returned - header) return 0;
    n = v->DataLength / sizeof(WCHAR);
    if (text[n - 1] != 0 || n - 1 + sizeof(".W51.SYS") > 264) return 0;
    for (i = 0; i < n - 1; ++i) {
        WCHAR c = text[i];
        if (!c || c > 127 || c == '\\' || c == '/' || c == ':') return 0;
        /* A dot belongs in an extension, never as a path component. */
        if (c == '.' && (i == 0 || text[i - 1] == '.')) return 0;
        out[i] = (char)c;
    }
    out[i] = 0;
    return 1;
}

static NTSTATUS queryNetValue(HANDLE key, PCWSTR keyword, PVOID value, ULONG bytes, PULONG returned)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, keyword);
    return ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, bytes, returned);
}

static void readDriverDescription(HANDLE key, PKEY_VALUE_PARTIAL_INFORMATION value, ULONG capacity)
{
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    ULONG returned = 0, chars, i;
    PKEY_VALUE_PARTIAL_INFORMATION larger = NULL;
    const WCHAR *text;
    NTSTATUS status;

    driverDescription[0] = 0;
    status = queryNetValue(key, L"DriverDesc", value, capacity, &returned);
    /* Read the whole value on overflow; some providers return only its size. */
    if ((status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) &&
        returned > capacity && returned <= 0x10000UL) {
        larger = ExAllocatePoolWithTag(PagedPool, returned, LOAD_TAG);
        if (!larger) return;
        value = larger;
        capacity = returned;
        status = queryNetValue(key, L"DriverDesc", value, capacity, &returned);
    }
    if (NT_SUCCESS(status) && returned >= header && returned <= capacity &&
        value->Type == REG_SZ && !(value->DataLength & 1) && value->DataLength <= returned - header) {
        text = (const WCHAR *)value->Data;
        chars = value->DataLength / sizeof(*text);
        for (i = 0; i + 1 < sizeof(driverDescription) && i < chars && text[i]; ++i) {
            driverDescription[i] = text[i] <= 127 ? (char)text[i] : '?';
            driverInstanceName[i] = text[i];
        }
        driverDescription[i] = 0;
        driverInstanceName[i] = 0;
    }
    if (larger) ExFreePool(larger);
}

const char *WkN6Sys9xDriverDescription(void)
{
    return driverDescription[0] ? driverDescription : NULL;
}

PCWSTR WkN6Sys9xDriverInstanceName(void)
{
    return driverDescription[0] ? driverInstanceName : NULL;
}

/* The companion is the vendor file name with ".W51.SYS" appended, or the
 * DOS alias HOSTCTL stored as WkNdis6Companion. No file is read: the image
 * bytes are the validated extent inside the loaded companion. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size, int *intel)
{
    HANDLE key = NULL;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    WCHAR canonical[80];
    char companion[264];
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i;
    NTSTATUS status = STATUS_DRIVER_UNABLE_TO_LOAD, aliasStatus;
    if (!netInstance(path, canonical)) {
        routeText("WKN6R: Net key refused\n");
        return status;
    }
    for (i = 0; i < sizeof(registryKeyStarts) / sizeof(*registryKeyStarts); ++i) {
        RtlInitUnicodeString(&name, canonical + registryKeyStarts[i]);
        InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        status = ZwOpenKey(&key, KEY_READ, &oa);
        if (!tryOtherPath(status)) break;
    }
    routeLine("WKN6R: Net key open ", (ULONG)status);
    if (!NT_SUCCESS(status)) return status;
    status = queryNetValue(key, L"WkNdis6Image", value, sizeof(value), &returned);
    if (NT_SUCCESS(status) && !imageName(v, returned, sizeof(value), companion))
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (!NT_SUCCESS(status)) goto done;
    *intel = sameName(companion, "NETW5V32.SYS");
    i = 0;
    while (companion[i]) ++i;
    {
        static const char suffix[] = ".W51.SYS";
        unsigned k;
        for (k = 0; k < sizeof(suffix); ++k) companion[i + k] = suffix[k];
    }
    aliasStatus = queryNetValue(key, L"WkNdis6Companion", value, sizeof(value), &returned);
    if (!selectCompanionAlias(aliasStatus, v, returned, sizeof(value), companion)) {
        status = STATUS_DRIVER_UNABLE_TO_LOAD;
        goto done;
    }
    nativeLease = WkN51NativeProbe(WK51_NATIVE_OPEN, NULL, companion);
    routeLine("WKN6R: companion bind ", nativeLease ? 0 : 1);
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (!nativeLease) goto done;
    if (!companionImage(nativeLease, file, size)) {
        routeText("WKN6R: companion extent refused\n");
        goto done;
    }
    routeLine("WKN6R: image size ", *size);
    readDriverDescription(key, v, sizeof(value));
    status = STATUS_SUCCESS;
done:
    ZwClose(key);
    return status;
}

static void closeLease(void)
{
    if (nativeLease) WkN51NativeProbe(WK51_NATIVE_CLOSE, nativeLease, NULL);
    nativeLease = NULL;
    nativeFirmwareOpen = NULL;
    zeroBytes(nativePool, sizeof(nativePool));
}

/* The level Setup wrote in SYSTEM.INI, which WKN51.VXD read at Device_Init
 * (record 0119, section 4.8). NULL from an older VxD reads as no setting. */
const char *WkN6Sys9xLevelText(void)
{
    const char *text;
    unsigned i;
    if (levelRead) return levelText[0] ? levelText : NULL;
    levelRead = 1;
    text = (const char *)WkN51NativeProbe(WK51_NDIS_LEVEL, NULL, NULL);
    if (!text) return NULL;
    for (i = 0; i + 1 < sizeof(levelText) && text[i]; ++i) levelText[i] = text[i];
    levelText[i] = 0;
    return levelText[0] ? levelText : NULL;
}

ULONG WkN6Sys9xDevNode(PDEVICE_OBJECT pdo)
{
    return pdo ? (ULONG)(ULONG_PTR)WkN51NativeProbe(WK51_PDO_DEVNODE, pdo, NULL) : 0;
}

static int listening, listeningSe;

int WkN6Sys9xSeRegistration(void)
{
    return (int)(ULONG_PTR)WkN51NativeProbe(WK51_SE_REGISTRATION, NULL, NULL);
}

int WkN6Sys9xNativeRwLock(void)
{
    return WkN6Sys9xSeRegistration() != 0 ||
        WkN51NativeProbe(WK51_NATIVE_SAFE_QUERY, NULL, NULL) != NULL;
}

ULONG WkN6Sys9xRouteSeDevNode(PDEVICE_OBJECT pdo, WKN6_9X_SE_REMOVAL listener)
{
    ULONG node = (ULONG)(ULONG_PTR)WkN51NativeProbe(WK51_SE_ROUTE_DEVNODE_ADD, pdo, (const char *)listener);
    if (node) listeningSe = 1;
    return node;
}

ULONG WkN6Sys9xRouteDevNode(PDEVICE_OBJECT pdo)
{
    return (ULONG)(ULONG_PTR)WkN51NativeProbe(WK51_ROUTE_DEVNODE_ADD, pdo, NULL);
}

void WkN6Sys9xDropDevNode(ULONG node)
{
    WkN51NativeProbe(WK51_ROUTE_DEVNODE_REMOVE, (PVOID)(ULONG_PTR)node, NULL);
}

/* An older WKN51.VXD answers NULL to qualification: removals then reach NDIS.VXD alone.
 * Stopping (NULL) answers nonzero once no call of the listener is under
 * way, so the image stays while one is. */
int WkN6Sys9xListenRemoval(WKN6_9X_REMOVAL listener, ULONG node)
{
    int answer;
    if (!listener && !listening && !listeningSe) return 1;
    answer = WkN51NativeProbe(WK51_REMOVAL_LISTEN, (PVOID)listener, (const char *)(ULONG_PTR)node) != NULL;
    if (listener && answer) listening = 1;
    if (!listener) {
        if (answer) listening = listeningSe = 0;
        else routeText("WKN6R: a removal listener call is under way\n");
    }
    return answer;
}

ULONG WK_CDECL WkN6RVmmPageAllocate(ULONG pages, PVOID *base);
ULONG WK_CDECL WkN6RVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkN6RVmmCopyPtes(ULONG page, ULONG count, PULONG pte, ULONG flags);

/* On 98 SE the adapter block immediately followed the pooled image.
 * Its first page was remapped to a heap page, and the page watch saw
 * the entry change between two allocations. A separate VMM block for
 * the image avoids this overlap. The VMM mechanism remains unproven
 * (record 0134, vendor image amendment). */
static PUCHAR imageAllocate(ULONG bytes)
{
    PVOID address = NULL;
    ULONG_PTR base;
    ULONG handle = 0, pages, i, pte;

    if (WkN6Sys9xSePages()) {
        if (bytes && bytes <= 0x7ffff000UL) {
            pages = (bytes + 0xfffUL) >> 12;
            handle = WkN6RVmmPageAllocate(pages, &address);
            base = (ULONG_PTR)address;
            if (handle && base && !(base & 0xfffUL) &&
                (ULONG_PTR)-1 - base >= ((ULONG_PTR)pages << 12) - 1) {
                for (i = 0; i < pages; ++i) {
                    if (!WkN6RVmmCopyPtes((ULONG)(base >> 12) + i, 1, &pte, 0) ||
                        (pte & 0x9bUL) != 3) break;
                }
                if (i == pages) {
                    imageHandle = handle;
                    return (PUCHAR)address;
                }
            }
        }
        if (handle && !WkN6RVmmPageFree(handle, 0))
            routeLine("WKN6R: image pages refused, pool used, kept handle=", handle);
        else routeText("WKN6R: image pages refused, pool used\n");
    }
    imageHandle = 0;
    return ExAllocatePoolWithTag(NonPagedPool, bytes, LOAD_TAG);
}

static void imageRelease(void)
{
    if (!image) return;
    /* A refused release leaves the pages to the system, traced: never the
     * pool's free. Nothing of the image runs any more, so no retry is owed. */
    if (imageHandle && !WkN6RVmmPageFree(imageHandle, 0))
        routeLine("WKN6R: image pages release refused, kept handle=", imageHandle);
    else {
        if (!imageHandle) ExFreePool(image);
#ifdef WK_W120_THREAD_ROUTE_0150
        /* The proof of the drain: the image goes only after the count. */
        routeText("WKN6R: image freed\n");
#endif
    }
    image = NULL;
    imageHandle = 0;
}

static int deferredDropsPending(void)
{
    unsigned i;
    for (i = 0; i < LOCAL_DEFER_ITEMS; ++i) {
        if (localDefer[i].Busy) {
            routeText("WKN6R: deferred drops pending\n");
            return 1;
        }
    }
    return 0;
}

typedef enum {
    LOADER_STOPPED, LOADER_WITHDRAWAL_PENDING, LOADER_DROPS_PENDING
} LOADER_STOP;

static LOADER_STOP stopLoader(int unloading)
{
    if (deferredDropsPending()) return LOADER_DROPS_PENDING;
    if (!WkN6SysStop()) {
        routeText("WKN6R: native withdrawal pending\n");
        if (!unloading)
            routeText("WKN6R: failed entry kept loaded until the native withdrawal completes\n");
        return LOADER_WITHDRAWAL_PENDING;
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    if (routeStopping) {
        PKEVENT drained = NULL;
        ULONG count = routeStopping(routeOwner, &drained);
        routeLine("WKN6R: route 0150 stopping count=", count);
        if (count && !unloading) {
            routeText("WKN6R: failed entry kept loaded until route 0150 workers drain\n");
            return LOADER_WITHDRAWAL_PENDING;
        }
        if (count) {
            /* DriverUnload runs at PASSIVE_LEVEL (Windows 2000 DDK).
             * Even without an event, returning could unmap this loader. */
            routeText("WKN6R: waiting for route 0150 workers\n");
            if (!drained) {
                LARGE_INTEGER interval;
                routeText("WKN6R: route 0150 stop without an event, polling\n");
                while (count && !drained) {
                    interval.QuadPart = -100000; /* 10 ms, in 100 ns units */
                    KeDelayExecutionThread(KernelMode, FALSE, &interval);
                    count = routeStopping(routeOwner, &drained);
                }
            }
            if (count)
                while (KeWaitForSingleObject(drained, Executive, KernelMode,
                    FALSE, NULL) != STATUS_SUCCESS) {
                }
        }
        clearRouteBinding();
    }
#else
    (void)unloading;
#endif
    /* Withdrawal, or a route worker draining above, can queue deferred
     * drops while it runs in the image. */
    if (deferredDropsPending()) return LOADER_DROPS_PENDING;
    /* Bound vendor wrappers need their native targets until the image is gone. */
    imageRelease();
    closeLease();
    driverDescription[0] = 0;
    if (workDevice) { IoDeleteDevice(workDevice); workDevice = NULL; }
    return LOADER_STOPPED;
}

/* NTKERN.VXD unloads a driver when its last device is deleted and its Flags
 * bit 0 (DRVO_UNLOAD_INVOKED) is clear, also inside DriverEntry; when that
 * DriverEntry then fails, the loader frees the image and the driver's name
 * a second time and the boot ends in a Windows protection error (record
 * 0083, section 3.3). WKW120's IoDeleteDevice guard covers this only with
 * the supplement installed; at the system's WDM level a failed entry here
 * (a companion the system's loader refused, say) deleted the work device
 * with the system's IoDeleteDevice. The failed entry sets the bit around its
 * own stop, as Windows never unloads a driver whose DriverEntry failed, and
 * puts back what it found, so that a loader kept loaded keeps the system's
 * unload of its last device. */
#define ROUTE_DRVO_UNLOAD_INVOKED 0x1UL

static LOADER_STOP stopFailedEntry(PDRIVER_OBJECT object)
{
    ULONG held = object->Flags & ROUTE_DRVO_UNLOAD_INVOKED;
    LOADER_STOP stopped;
    object->Flags |= ROUTE_DRVO_UNLOAD_INVOKED;
    stopped = stopLoader(0);
    if (!held) object->Flags &= ~ROUTE_DRVO_UNLOAD_INVOKED;
    return stopped;
}

static NTSTATUS NTAPI keptAddDevice(PDRIVER_OBJECT object, PDEVICE_OBJECT physical)
{
    (void)object; (void)physical;
    return STATUS_UNSUCCESSFUL;
}

extern const WKPB_ENTRY WkCngExports[];
extern const unsigned long WkCngExportCount;

static int bindImage(const UCHAR *file, ULONG fileSize, ULONG imageSize,
    const WKPB_RESOLVER *ndis, BIND_MISSES *misses, WKPB_RESULT *result, int intel)
{
    WKPB_RESOLVER resolvers[] = {
        { NULL, NULL, 0, NULL, NULL },
        { "ntoskrnl.exe", WkN6RLocal, sizeof(WkN6RLocal) / sizeof(WkN6RLocal[0]), NULL, NULL },
        { "hal.dll", WkN6RLocalHal, sizeof(WkN6RLocalHal) / sizeof(WkN6RLocalHal[0]), NULL, NULL },
        { "cng.sys", WkCngExports, 0, NULL, NULL },
        { NULL, NULL, 0, localPoolImport, NULL },
        { NULL, NULL, 0, localStallImport, NULL },
#ifdef WK_W120_THREAD_ROUTE_0150
        /* Record 0150: answers only while the gate holds a table. */
        { NULL, NULL, 0, routeThreadImport, NULL },
#endif
        { NULL, NULL, 0, NULL, NULL },
        { NULL, NULL, 0, recordUnresolved, NULL }
    };
    const unsigned last = sizeof(resolvers) / sizeof(resolvers[0]) - 1;

    resolvers[0] = *ndis;
    resolvers[3].Count = WkCngExportCount;
    resolvers[4].Context = resolvers[last - 1].Context = (PVOID)ndis;
    resolvers[last - 1].Callback = intel ? imageImport : companionFind;
    resolvers[last].Context = misses;
    return WkPbBind(file, fileSize, image, imageSize, (WKPB_ADDR)(ULONG_PTR)image,
        resolvers, sizeof(resolvers) / sizeof(resolvers[0]), result);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING path);

static long WKW120_STDCALL invokeVendor(void *entry, void *object, void *path)
{
    return WKN6_CALL_ENTRY(entry, object, path);
}

static NTSTATUS callVendorEntry(void *entry, PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    WKW120_KMDF_ADOPTED_CALL call =
        (WKW120_KMDF_ADOPTED_CALL)WkN51NativeProbe(WK51_KMDF_ADOPTED_ENTRY_V1, NULL, NULL);
    WKW120_KMDF_VENDOR vendor;
    vendor.Invoke = invokeVendor;
    vendor.Entry = entry;
    if (call) return call((void *)DriverEntry, &vendor, object, path);
    return invokeVendor(entry, object, path);
}

static VOID NTAPI unload(PDRIVER_OBJECT object)
{
    PDRIVER_UNLOAD next = chainedUnload;
    LOADER_STOP stopped;
    chainedUnload = NULL;
    if (next) next(object);
    stopped = stopLoader(1);
    if (stopped == LOADER_STOPPED) {
        object->DriverUnload = NULL;
        if (unloadReferenced) {
            unloadReferenced = 0;
            ObDereferenceObject(object);
        }
        return;
    }
    /* A pending withdrawal still has NDIS.VXD's hold. Deferred drops can
     * outlast that hold, so keep the stub mapped with one reference until
     * a stop succeeds, as on NT (record 0089). */
    if (stopped == LOADER_DROPS_PENDING && !unloadReferenced) {
        ObReferenceObject(object);
        unloadReferenced = 1;
    }
    object->DriverUnload = unload;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    PUCHAR file = NULL;
    ULONG fileSize = 0, imageSize;
    NTSTATUS status;
    const char **names = NULL;
    unsigned count = 0, i;
    int bound, intel = 0;
    WKPB_RESULT result;
    BIND_MISSES misses;
    WKPB_RESOLVER native, ndis;
    PDRIVER_DISPATCH originalDispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_ADD_DEVICE originalAdd = object->DriverExtension->AddDevice;
    PDRIVER_UNLOAD originalUnload = object->DriverUnload;

    zeroBytes(&result, sizeof(result));
    zeroBytes(&misses, sizeof(misses));
    routeName("WKN6R: entry ", path);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) originalDispatch[i] = object->MajorFunction[i];
    status = IoCreateDevice(object, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &workDevice);
    if (!NT_SUCCESS(status)) { workDevice = NULL; return status; }
    status = (NTSTATUS)WkN6SysStart(workDevice);
    if (!NT_SUCCESS(status)) goto failed;
    workDevice->Flags &= ~DO_DEVICE_INITIALIZING;
    status = readImage(path, &file, &fileSize, &intel);
    routeLine("WKN6R: image read status=", (ULONG)status);
    if (!NT_SUCCESS(status)) goto failed;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    imageSize = WkPbImageSize(file, fileSize);
    if (!imageSize) goto failed;
    if (WkPbImportNames(file, fileSize, "ndis.sys", NULL, 0, &count) != WKPB_OK || !count) goto failed;
    names = ExAllocatePoolWithTag(PagedPool, count * sizeof(*names), LOAD_TAG);
    if (!names) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    if (WkPbImportNames(file, fileSize, "ndis.sys", names, count, &count) != WKPB_OK) goto failed;
    selectNativeResolver(&native, file, fileSize);
    /* This route serves NDIS 6 images only: one without the registration
     * import belongs to WKN51R.SYS. */
    if (!WkN6SysSelectResolver(names, count, &native, &ndis)) {
        routeText("WKN6R: not an NDIS 6 image\n");
        goto failed;
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    /* Record 0150, section 4.1: decided before the image is mapped. */
    if (routeGateAnswer(!intel && routeImageIs(file, fileSize, ROUTE_IMAGE_SIZE,
            routeImageDigest), intel) < 0) {
        routeText("WKN6R: route 0150 table not ready, bind refused\n");
        goto failed;
    }
#endif
    image = imageAllocate(imageSize);
    if (!image) { status = STATUS_INSUFFICIENT_RESOURCES; goto failed; }
    bound = bindImage(file, fileSize, imageSize, &ndis, &misses, &result, intel);
    if (misses.Count || bound != WKPB_OK || !result.EntryRva || result.EntryRva >= imageSize) {
        const WKPB_RESULT *failure = misses.Count ? &misses.First : &result;
        routeText("WKN6R: bind refused ");
        routeText(failure->Module);
        routeText("!");
        routeText(failure->Name);
        routeLine(" status=", misses.Count ? (ULONG)WKPB_UNRESOLVED : (ULONG)bound);
        goto failed;
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    if (!routeFinishBind(imageSize)) goto failed;
#endif
    ExFreePool((PVOID)names);
    names = NULL;
    /* Where the vendor image and the stub lie, for a fault address in the
     * readings (the stub's against its map file). */
    routeLine("WKN6R: vendor image base ", (ULONG)(ULONG_PTR)image);
    routeLine("WKN6R: stub DriverEntry at ", (ULONG)(ULONG_PTR)DriverEntry);
    WkN6SysReadSetup();
    status = callVendorEntry(image + result.EntryRva, object, path);
    routeLine("WKN6R: image DriverEntry status=", (ULONG)status);
    WkN6SysDriverEntryComplete(object, status);
    if (!NT_SUCCESS(status)) goto failed;
    chainedUnload = object->DriverUnload;
    object->DriverUnload = unload;
    return status;

failed:
#ifdef WK_W120_THREAD_ROUTE_0150
    if (!routeStopping) clearRouteBinding();
#endif
    if (names) ExFreePool((PVOID)names);
    if (stopFailedEntry(object) == LOADER_STOPPED) {
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object->MajorFunction[i] = originalDispatch[i];
        object->DriverExtension->AddDevice = originalAdd;
        object->DriverUnload = originalUnload;
        return status;
    }
    chainedUnload = NULL;
    object->DriverExtension->AddDevice = keptAddDevice;
    object->DriverUnload = unload;
    return STATUS_SUCCESS;
}
