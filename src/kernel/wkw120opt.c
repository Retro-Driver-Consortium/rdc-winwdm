/* WKW120.SYS's approximations under the option (design record 0042,
 * sections 4.3 and 4.4).
 *
 * Each name here is recorded none on at least one of Windows 98, 98 Second
 * Edition, Millennium Edition and 2000 (docs/testing/wdm-120-surface/
 * native.csv, its Approx this file). It is supplied only with the option:
 * on the 98 family WKW120.VXD registers it only then (its option flag), and
 * on 2000 the lookup answers it, and a stub binds it, only with the option
 * in force for that load of the supplement. Every one is approximate: each
 * says where it is written what it does less than Windows XP does, and the
 * user documents name each limit. The systems in brackets are those where
 * the name is recorded none.
 *
 * Every system routine called here is one of the common import set
 * (kernel/wkw120.common), as the supplement's other forms are.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wdmrtl.h"
#include "wkcc.h"
#include "wkw120opt.h"
#include "wdmsvc.h"
#include "wdm600.h"
#include "wkw120mdl2k.h"
#include "wdxpmdl.h"
#include "wdxp9xpages.h"

/* The build's freestanding memset (kernel/memory.c). */
void *WK_CDECL memset(void *destination, int value, size_t count);

/* The tag of the pool this file takes, as wkw120.c's. */
#define WK_W120A_TAG 0x6b4b7731UL

/* Statuses the 2000 DDK's ntstatus.h gives, named here so that the host's
 * stand-in needs none of its own. */
#define W120A_STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034L)
#define W120A_STATUS_NOT_FOUND             ((NTSTATUS)0xc0000225L)
#define W120A_STATUS_WMI_GUID_NOT_FOUND    ((NTSTATUS)0xc0000295L)
#define W120A_REG_DWORD 4

/* The interrupt flag. The image is built with MSVC; the host test gives a
 * fake flag of its own. */
#if defined(_MSC_VER)
#define W120A_SAVE_DISABLE() WkCcSaveDisable()
#define W120A_ENABLE() WkCcEnable()
#else
unsigned long WkW120HostSaveDisable(void);
void WkW120HostEnable(void);
#define W120A_SAVE_DISABLE() WkW120HostSaveDisable()
#define W120A_ENABLE() WkW120HostEnable()
#endif

/* ------------------------------------------------------------------ */
/* Executive resources (98 family)                                     */
/* ------------------------------------------------------------------ */

/* The resource is NTKERN.VXD's, made by its ExInitializeResourceLite, and
 * no 98-family kit declares its layout, so each name is written over the
 * system's own shared acquire and release. Wait FALSE is kept: an acquire
 * that would wait answers FALSE at once. */

/* Approximate: the contract admits another shared owner even past a waiting
 * exclusive owner; this waits behind that waiter, so a caller holding what
 * the exclusive waiter needs deadlocks where XP would not. */
static BOOLEAN NTAPI W120A_ExAcquireSharedStarveExclusive(PERESOURCE resource, BOOLEAN wait)
{
    return ExAcquireResourceSharedLite(resource, wait);
}

/* Approximate: right only when the thread named is the current one; a
 * release for another thread (an owner moved by ExSetResourceOwnerPointer)
 * is not supported, logged, and released as the current thread's. */
static VOID NTAPI W120A_ExReleaseResourceForThreadLite(PERESOURCE resource, ERESOURCE_THREAD thread)
{
    if (thread != (ERESOURCE_THREAD)KeGetCurrentThread())
        DbgPrint("WKW120: ExReleaseResourceForThreadLite for another thread, released as the current one's\n");
    ExReleaseResourceLite(resource);
}

/* Approximate: does nothing; the owner stays the acquiring thread, so a
 * release from another thread, which XP allows after this call, is not
 * supported. */
static VOID NTAPI W120A_ExSetResourceOwnerPointer(PERESOURCE resource, PVOID owner)
{
    (void)resource;
    (void)owner;
}

/* Approximate: a release, then a shared acquire that waits; the ownership
 * is not kept unbroken, and another thread can take the resource
 * exclusively between the two. */
static VOID NTAPI W120A_ExConvertExclusiveToSharedLite(PERESOURCE resource)
{
    ExReleaseResourceLite(resource);
    (void)ExAcquireResourceSharedLite(resource, TRUE);
}

/* ------------------------------------------------------------------ */
/* Time (98 family)                                                    */
/* ------------------------------------------------------------------ */

/* The bias, read once at initialization from ActiveTimeBias (minutes, local
 * time = UTC - bias), kept in 100 ns units; 0 when missing or malformed.
 * Approximate: the system time is taken as UTC, wrong by the bias if
 * NTKERN.VXD's system time is local, and stale after a change of time zone
 * or of daylight saving time until the next start. The conversions are
 * arithmetic only, so any IRQL may call them, as the contract allows. */
static LONGLONG W120ABias;

LONGLONG WkW120OptBias(void)
{
    return W120ABias;
}

static VOID NTAPI W120A_ExSystemTimeToLocalTime(PLARGE_INTEGER system, PLARGE_INTEGER local)
{
    local->QuadPart = system->QuadPart - W120ABias;
}

static VOID NTAPI W120A_ExLocalTimeToSystemTime(PLARGE_INTEGER local, PLARGE_INTEGER system)
{
    system->QuadPart = local->QuadPart + W120ABias;
}

typedef struct {
    ULONG Found;            /* 0 none, 1 a REG_DWORD, 2 another form */
    LONG Minutes;
} W120A_BIAS_READ;

static NTSTATUS NTAPI W120A_BiasValue(PWSTR name, ULONG type, PVOID data, ULONG length,
    PVOID context, PVOID entry)
{
    W120A_BIAS_READ *read = (W120A_BIAS_READ *)context;
    (void)name;
    (void)entry;
    if (type == W120A_REG_DWORD && length == sizeof(ULONG) && data) {
        read->Minutes = *(LONG *)data;
        read->Found = 1;
    } else {
        read->Found = 2;
    }
    return STATUS_SUCCESS;
}

/* The path and the value, as WCHAR arrays so that no host needs a wide
 * literal; RTL_REGISTRY_CONTROL is System\CurrentControlSet\Control. */
static const WCHAR W120ATimeZonePath[] = {
    'T', 'i', 'm', 'e', 'Z', 'o', 'n', 'e', 'I', 'n', 'f', 'o', 'r', 'm', 'a', 't', 'i', 'o', 'n', 0
};
static const WCHAR W120AActiveTimeBias[] = {
    'A', 'c', 't', 'i', 'v', 'e', 'T', 'i', 'm', 'e', 'B', 'i', 'a', 's', 0
};

static void W120AReadBias(void)
{
    RTL_QUERY_REGISTRY_TABLE table[2];
    W120A_BIAS_READ read;
    NTSTATUS status;
    read.Found = 0;
    read.Minutes = 0;
    (void)memset(table, 0, sizeof(table));
    table[0].QueryRoutine = W120A_BiasValue;
    table[0].Name = (PWSTR)W120AActiveTimeBias;
    status = RtlQueryRegistryValues(RTL_REGISTRY_CONTROL, (PCWSTR)W120ATimeZonePath, table, &read, NULL);
    if (!NT_SUCCESS(status) || read.Found != 1) {
        DbgPrint("WKW120: no REG_DWORD ActiveTimeBias, the time zone's bias taken as 0\n");
        W120ABias = 0;
        return;
    }
    W120ABias = (LONGLONG)read.Minutes * 600000000;      /* minutes in 100 ns */
}

/* ------------------------------------------------------------------ */
/* Stacks (98 family)                                                  */
/* ------------------------------------------------------------------ */

/* Approximate: no measured bound of NTKERN.VXD's stacks exists, so the
 * answer is the 4 KB page that holds the stack pointer at the call: the
 * bottom its start, the top its end. A caller that estimates its remaining
 * stack is told less than it has, which makes it refuse or defer work, never
 * overrun; a pointer elsewhere on the real stack tests outside the bounds;
 * and IoGetInitialStack changes when a later call is on another page. */
VOID WkW120OptStackPage(ULONG_PTR sp, PULONG_PTR low, PULONG_PTR high)
{
    *low = sp & ~(ULONG_PTR)(PAGE_SIZE - 1);
    *high = *low + PAGE_SIZE;
}

static VOID NTAPI W120A_IoGetStackLimits(PULONG_PTR low, PULONG_PTR high)
{
    volatile ULONG_PTR here = 0;
    if (!WkW600StackLimits((ULONG_PTR)&here, low, high))
        WkW120OptStackPage((ULONG_PTR)&here, low, high);
}

static PVOID NTAPI W120A_IoGetInitialStack(VOID)
{
    volatile ULONG_PTR here = 0;
    ULONG_PTR low, high;
    if (!WkW600StackLimits((ULONG_PTR)&here, &low, &high))
        WkW120OptStackPage((ULONG_PTR)&here, &low, &high);
    return (PVOID)high;
}

/* ------------------------------------------------------------------ */
/* Threads (98 family; KeAreApcsDisabled and KeQueryRuntimeThread on    */
/* 2000 too)                                                           */
/* ------------------------------------------------------------------ */

/* Approximate: TRUE at APC_LEVEL or above, FALSE below; the thread's
 * critical region is not seen. */
static BOOLEAN NTAPI W120A_KeAreApcsDisabled(VOID)
{
    return KeGetCurrentIrql() >= APC_LEVEL;
}

/* Approximate: 8, the default priority, for every thread at every IRQL; the
 * thread's real priority is not observed and nothing is changed. */
static KPRIORITY NTAPI W120A_KeQueryPriorityThread(PVOID thread)
{
    (void)thread;
    return 8;
}

/* Approximate: no time is counted; 0 in kernel mode and 0 in user mode. */
static ULONG NTAPI W120A_KeQueryRuntimeThread(PVOID thread, PULONG user)
{
    (void)thread;
    if (user)
        *user = 0;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Interrupt lock (98 family)                                          */
/* ------------------------------------------------------------------ */

/* Windows 98 FE, SE and Me IoConnectInterrupt write SynchronizeIrql
 * at +0x25. KeSynchronizeExecution uses the same HAL raise/lower stubs
 * but reads the line IRQL at +0x24. The public lock uses +0x25.
 *
 * Interrupts are masked on one CPU, so only the outer acquisition can
 * own the saved enabled flag. Keep it with that interrupt identity. */
static PVOID WkW120InterruptWithEnabledIf;

static KIRQL NTAPI W120A_KeAcquireInterruptSpinLock(PVOID interrupt)
{
    KIRQL previous = KfRaiseIrql(((const UCHAR *)interrupt)[0x25]);
    ULONG flags = W120A_SAVE_DISABLE();
    if (flags & 0x200) WkW120InterruptWithEnabledIf = interrupt;
    return previous;
}

static VOID NTAPI W120A_KeReleaseInterruptSpinLock(PVOID interrupt, KIRQL previous)
{
    if (WkW120InterruptWithEnabledIf == interrupt) {
        WkW120InterruptWithEnabledIf = NULL;
        W120A_ENABLE();
    }
    KfLowerIrql(previous);
}

/* ------------------------------------------------------------------ */
/* Device queue, error log, eject and power (98 family)                */
/* ------------------------------------------------------------------ */

/* Approximate: the attributes are accepted and ignored; StartIo is called as
 * the system calls it. */
static VOID NTAPI W120A_IoSetStartIoAttributes(PDEVICE_OBJECT device, BOOLEAN deferred, BOOLEAN nonCancelable)
{
    (void)device;
    (void)deferred;
    (void)nonCancelable;
}

/* Approximate: nothing is freed; the packet is left to the system, a small
 * loss of pool per call. */
static VOID NTAPI W120A_IoFreeErrorLogEntry(PVOID entry)
{
    (void)entry;
}

/* Approximate (98 first edition): nothing is ejected; logged. */
static VOID NTAPI W120A_IoRequestDeviceEject(PDEVICE_OBJECT device)
{
    (void)device;
    DbgPrint("WKW120: IoRequestDeviceEject does nothing on this system\n");
}

/* Approximate (98 first edition): a handle of the supplement's own, one for
 * every caller, which needs no freeing; the system's idle policy is not
 * told. */
static ULONG W120ASystemState;
static PVOID NTAPI W120A_PoRegisterSystemState(PVOID handle, ULONG flags)
{
    (void)flags;
    return handle ? handle : (PVOID)&W120ASystemState;
}

static VOID NTAPI W120A_PoUnregisterSystemState(PVOID handle)
{
    (void)handle;
}

/* ------------------------------------------------------------------ */
/* Callbacks: bug check (98 family) and registry (all four)            */
/* ------------------------------------------------------------------ */

/* Approximate: accepted and never called, as the driver host does. */
static BOOLEAN NTAPI W120A_KeRegisterBugCheckCallback(PVOID record, PVOID routine, PVOID buffer,
    ULONG length, PUCHAR component)
{
    (void)record;
    (void)routine;
    (void)buffer;
    (void)length;
    (void)component;
    return TRUE;
}

static BOOLEAN NTAPI W120A_KeDeregisterBugCheckCallback(PVOID record)
{
    (void)record;
    return TRUE;
}

/* Approximate: a cookie given and the routine never called; a cookie this
 * gave is taken back, any other refused. */
static volatile LONG W120ACookies;
static NTSTATUS NTAPI W120A_CmRegisterCallback(PVOID routine, PVOID context, PLARGE_INTEGER cookie)
{
    LONG n;
    (void)context;
    if (!routine || !cookie)
        return STATUS_INVALID_PARAMETER;
    n = WK_ADD_FETCH(&W120ACookies, 1);
    cookie->QuadPart = (LONGLONG)(ULONG)n;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI W120A_CmUnRegisterCallback(LARGE_INTEGER cookie)
{
    LONG issued = WK_CMPXCHG(&W120ACookies, 0, 0);
    if (cookie.QuadPart < 1 || cookie.QuadPart > (LONGLONG)(ULONG)issued)
        return STATUS_INVALID_PARAMETER;
    return STATUS_SUCCESS;
}

/* ------------------------------------------------------------------ */
/* Registry, namespace and objects (98 family)                         */
/* ------------------------------------------------------------------ */

/* Approximate: success; the registry is flushed when the system flushes it. */
static NTSTATUS NTAPI W120A_ZwFlushKey(HANDLE key)
{
    (void)key;
    return STATUS_SUCCESS;
}

/* Approximate: the links are NTKERN.VXD's namespace, which nothing exported
 * opens, so no link is found. */
static NTSTATUS NTAPI W120A_ZwOpenSymbolicLinkObject(PHANDLE handle, ACCESS_MASK access, PVOID attributes)
{
    (void)access;
    (void)attributes;
    if (handle)
        *handle = NULL;
    return W120A_STATUS_OBJECT_NAME_NOT_FOUND;
}

static NTSTATUS NTAPI W120A_ZwQuerySymbolicLinkObject(HANDLE handle, PVOID target, PULONG length)
{
    (void)handle;
    (void)target;
    (void)length;
    return STATUS_INVALID_HANDLE;
}

/* Approximate: no file's information is set. */
static NTSTATUS NTAPI W120A_ZwSetInformationFile(HANDLE file, PIO_STATUS_BLOCK status, PVOID buffer,
    ULONG length, ULONG information)
{
    (void)file;
    (void)status;
    (void)buffer;
    (void)length;
    (void)information;
    return STATUS_NOT_SUPPORTED;
}

/* Approximate: no descriptor, the VMM backend's answer, and nothing to
 * free. */
static NTSTATUS NTAPI W120A_ObGetObjectSecurity(PVOID object, PVOID *descriptor, PBOOLEAN allocated)
{
    (void)object;
    if (descriptor)
        *descriptor = NULL;
    if (allocated)
        *allocated = FALSE;
    return STATUS_SUCCESS;
}

static VOID NTAPI W120A_ObReleaseObjectSecurity(PVOID descriptor, BOOLEAN allocated)
{
    (void)descriptor;
    (void)allocated;
}

/* ------------------------------------------------------------------ */
/* Memory descriptor lists                                             */
/* ------------------------------------------------------------------ */

/* Native fallback: the driver host's reserved mappings (record 0040,
 * section 5.2): a pool record, never reserved address space; the map is the
 * system's MmMapLockedPages, made only when asked, which can fail, under the
 * MDL_MAPPING_CAN_FAIL rule of record 0041, section 4.7 (the bit set around
 * the call only where the caller's flags lack it). The records are found by
 * the handle the allocation gave or by the address the map gave, and none
 * is dereferenced until found in the live list. The system is called with
 * no lock held: a record being mapped or unmapped is marked busy. */
typedef struct _W120A_MAPPING {
    struct _W120A_MAPPING *Next;
    ULONG Tag;
    SIZE_T Bytes;
    PVOID Mapped;               /* the address the system's map gave */
    PMDL Mdl;
    PVOID OriginalVa;
    CSHORT OriginalFlags;
    BOOLEAN MayBeReadOnly;
    ULONG Busy;
    ULONG Linear, Committed;
    BOOLEAN Locked;
    const WK_XP_9X_PAGES *Pages;
    WK_W120_COPY_PTES Query;
} W120A_MAPPING;

#include "wdxpreserved.h"

static KSPIN_LOCK W120AMappingLock;
static W120A_MAPPING *W120AMappings;
static BOOLEAN W120AMappingsEnabled, W120AMappingFamily98;

/* Direct PE imports bypass the VxD's option-filtered publication. */
static BOOLEAN W120AMappingEnabledFor(const char *name)
{
    if (!W120AMappingsEnabled) {
        DbgPrint("WKW120: refusing %s on the 98 family\n", name);
        return FALSE;
    }
    return TRUE;
}

static BOOLEAN W120AMappingQualified(const char *name, const WK_XP_9X_PAGES *pages)
{
    if (W120AMappingFamily98 && !pages) {
        DbgPrint("WKW120: refusing %s without qualified VMM page services\n", name);
        return FALSE;
    }
    return TRUE;
}

static BOOLEAN W120AMappingAllowed(const char *name, KIRQL xpLimit)
{
    KIRQL limit = W120AMappingFamily98 ? APC_LEVEL : xpLimit;
    if (!W120AMappingEnabledFor(name))
        return FALSE;
    /* WDK wdm.h DDI reference: allocate/free through APC_LEVEL and
     * map/unmap through DISPATCH_LEVEL, starting with XP.
     * VMM.VXD _PageDecommit can block on the memory-manager mutex
     * (98 FE/SE 14:0178c, Me 7:01712); the same mutex is used by reserve,
     * commit and free. The 98 family qualifies only through APC_LEVEL. */
    if (KeGetCurrentIrql() > limit) {
        DbgPrint("WKW120: refusing %s above the supported IRQL\n", name);
        return FALSE;
    }
    return TRUE;
}

static W120A_MAPPING *W120AMappingFind(PVOID address, BOOLEAN mapped)
{
    W120A_MAPPING *r;
    for (r = W120AMappings; r; r = r->Next)
        if (mapped ? (r->Mapped && r->Mapped == address) : (r->Pages ? (PVOID)(ULONG_PTR)r->Linear : (PVOID)r) == address)
            return r;
    return NULL;
}

#ifdef WKW120_TEST_HOOKS
VOID WkW120TestDropMappingQuery(PVOID address)
{
    KIRQL old = KfAcquireSpinLock(&W120AMappingLock);
    W120A_MAPPING *record = W120AMappingFind(address, FALSE);
    if (record) record->Query = NULL;
    KfReleaseSpinLock(&W120AMappingLock, old);
}
#endif

/* The original mapping address remains usable for unmap even after the
 * published MDL span has moved. Use the mapping lock except for the
 * read-only unmap lookup above DISPATCH_LEVEL on the 98 family. */
static W120A_MAPPING *findOwnedMdl(PMDL mdl)
{
    W120A_MAPPING *record;
    for (record = W120AMappings; record; record = record->Next)
        if (record->Pages && record->Mdl == mdl)
            return record;
    return NULL;
}

NTSTATUS NTAPI WkW120AdvanceMdl(PMDL mdl, ULONG bytes)
{
    NTSTATUS status;
    W120A_MAPPING *record;
    KIRQL old;
    BOOLEAN owned;
    if (!mdl) return STATUS_INVALID_PARAMETER;
    owned = (BOOLEAN)(WkW120OwnedMdlPage(mdl, 0) != NULL);
    if (!(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return WkXpAdvanceMdlSpan(mdl, bytes, FALSE, owned);
    old = KfAcquireSpinLock(&W120AMappingLock);
    record = findOwnedMdl(mdl);
    /* NTKERN will later tear down its original mapping. Leave its span
     * intact while a reservation temporarily borrows that MDL. */
    if (bytes && record && (record->Busy ||
        (record->OriginalFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)))) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        return STATUS_NOT_SUPPORTED;
    }
    status = WkXpAdvanceMdlSpan(mdl, bytes,
        (BOOLEAN)(record && !record->Busy && record->Locked), owned);
    KfReleaseSpinLock(&W120AMappingLock, old);
    return status;
}

static PVOID NTAPI W120A_MmAllocateMappingAddress(SIZE_T bytes, ULONG tag)
{
    W120A_MAPPING *r;
    KIRQL old;
    const WK_XP_9X_PAGES *pages = W120AMappingFamily98 ? WkW120MdlReservationServices() : NULL;
    WK_W120_COPY_PTES query = pages ? WkW120MdlReservationQuery() : NULL;
    if (!W120AMappingAllowed("MmAllocateMappingAddress", APC_LEVEL) ||
        !W120AMappingQualified("MmAllocateMappingAddress", query ? pages : NULL))
        return NULL;
    if (!tag || !bytes || bytes > 0xfffff000UL)
        return NULL;
    r = ExAllocatePoolWithTag(NonPagedPool, sizeof(*r), WK_W120A_TAG);
    if (!r)
        return NULL;
    r->Tag = tag & ~1UL; /* XP SP3 RVA f27d7 reserves the low bit. */
    r->Bytes = bytes;
    r->Mapped = NULL;
    r->Mdl = NULL;
    r->Busy = 0;
    r->Linear = r->Committed = 0;
    r->Locked = FALSE;
    r->MayBeReadOnly = FALSE;
    r->Pages = pages;
    r->Query = query;
    if (r->Pages && !reserveMapping(r)) {
        ExFreePool(r);
        return NULL;
    }
    old = KfAcquireSpinLock(&W120AMappingLock);
    r->Next = W120AMappings;
    W120AMappings = r;
    KfReleaseSpinLock(&W120AMappingLock, old);
    return r->Pages ? (PVOID)(ULONG_PTR)r->Linear : (PVOID)r;
}

static VOID W120ARetireAlias(W120A_MAPPING *r)
{
    clearReservation(r, r->Committed, WK_W120_ALIAS_UNMAP);
    if (r->Mdl) {
        r->Mdl->MappedSystemVa = r->OriginalVa;
        r->Mdl->MdlFlags = r->OriginalFlags;
    }
    r->MayBeReadOnly = FALSE;
}

static VOID NTAPI W120A_MmFreeMappingAddress(PVOID base, ULONG tag)
{
    W120A_MAPPING *r, **link;
    KIRQL old;
    if (!W120AMappingAllowed("MmFreeMappingAddress", APC_LEVEL))
        return;
    old = KfAcquireSpinLock(&W120AMappingLock);
    r = W120AMappingFind(base, FALSE);
    if (!r || r->Tag != (tag & ~1UL) || r->Busy ||
        (!r->Pages && (W120AMappingFamily98 || r->Mapped))) {
        BOOLEAN missingPages = W120AMappingFamily98 && (!r || !r->Pages);
        KfReleaseSpinLock(&W120AMappingLock, old);
        if (missingPages &&
            !W120AMappingQualified("MmFreeMappingAddress", WkW120MdlReservationServices()))
            return;
        DbgPrint("WKW120: approximate mapping free refused (unknown, tag, or still mapped)\n");
        return;
    }
    r->Busy = 1;
    KfReleaseSpinLock(&W120AMappingLock, old);
    /* Retire any live alias at this IRQL before giving the address to VMM. */
    if (r->Pages && (!r->Pages->Free || (r->Pages->Missing & WK_9X_SLOT_FREE)))
        KeBugCheckEx(WK_W120_LIVE_MDL_ALIAS, r->Linear, r->Linear / PAGE_SIZE,
                     WK_W120_ALIAS_MISSING_SERVICE, 0);
    if (r->Pages && (r->Committed || r->Locked))
        W120ARetireAlias(r);
    if (r->Pages && !r->Pages->Free(r->Linear, 0)) {
        old = KfAcquireSpinLock(&W120AMappingLock);
        r->Mapped = NULL;
        r->Mdl = NULL;
        r->Busy = 0;
        KfReleaseSpinLock(&W120AMappingLock, old);
        return;
    }
    old = KfAcquireSpinLock(&W120AMappingLock);
    for (link = &W120AMappings; *link != r; link = &(*link)->Next)
        ;
    *link = r->Next;
    KfReleaseSpinLock(&W120AMappingLock, old);
    ExFreePool(r);
}

static PVOID NTAPI W120A_MmMapLockedPagesWithReservedMapping(PVOID base, ULONG tag, PMDL mdl,
    MEMORY_CACHING_TYPE cache)
{
    W120A_MAPPING *r;
    PVOID mapped;
    BOOLEAN setBit;
    KIRQL old;
    if (!W120AMappingAllowed("MmMapLockedPagesWithReservedMapping", DISPATCH_LEVEL) ||
        !W120AMappingQualified("MmMapLockedPagesWithReservedMapping",
                              W120AMappingFamily98 ? WkW120MdlReservationServices() : NULL))
        return NULL;
    old = KfAcquireSpinLock(&W120AMappingLock);
    r = W120AMappingFind(base, FALSE);
    /* MmCached only (the contract's other types are refused, as the host's). */
    if (!r || !mdl || r->Tag != (tag & ~1UL) || !mdl->ByteCount || cache != MmCached ||
        r->Mapped || r->Busy || r->Committed || r->Locked ||
        (W120AMappingFamily98 && !r->Pages) ||
        (r->Pages ? findOwnedMdl(mdl) != NULL : mdl->ByteCount > r->Bytes)) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        DbgPrint("WKW120: approximate reserved mapping refused\n");
        return NULL;
    }
    r->Busy = 1;
    if (r->Pages) r->Mdl = mdl;
    KfReleaseSpinLock(&W120AMappingLock, old);
    if (r->Pages) {
        mapped = populateReservation(r, mdl);
    } else {
        setBit = (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL) == 0;
        if (setBit)
            mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
        mapped = MmMapLockedPages(mdl, KernelMode);
        if (setBit)
            mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    }
    old = KfAcquireSpinLock(&W120AMappingLock);
    r->Mapped = mapped;
    r->Mdl = mapped ? mdl : NULL;
    r->Busy = 0;
    KfReleaseSpinLock(&W120AMappingLock, old);
    if (!mapped)
        DbgPrint("WKW120: approximate reserved mapping failed\n");
    return mapped;
}

/* XP DDK wdm.h and XP SP3 RVAs 5f86d and 5f8bd: check the mapping
 * first and use its current span. VMM _PageModifyPermissions is used
 * on the supplement's reservation, whose lifetime we can pin, at
 * APC_LEVEL or below. It takes the memory-manager mutex
 * (98 FE/SE 15:00315 -> 1:040a0, Me 8:002d0). */
static NTSTATUS NTAPI W120A_MmProtectMdlSystemAddress(PMDL mdl, ULONG protect)
{
    const WK_XP_9X_PAGES *pages = W120AMappingFamily98 ? NULL : WkW120MdlReservationServices();
    W120A_MAPPING *record;
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    ULONG writable, first, offset, count;
    ULONG_PTR address;
    BOOLEAN wp = FALSE;
    KIRQL old;

    if (WkW120Mdl2kActive())
        return WkW120Mdl2kProtect(mdl, protect);
    if (!mdl || !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return (NTSTATUS)0xc0000019L; /* STATUS_NOT_MAPPED_VIEW */
    switch (protect) {
    case 0x02: /* PAGE_READONLY */
    case 0x20: /* PAGE_EXECUTE_READ */
        writable = 0;
        break;
    case 0x04: /* PAGE_READWRITE */
    case 0x40: /* PAGE_EXECUTE_READWRITE */
        writable = 0x20000UL; /* PC_WRITEABLE */
        break;
    case 0x01: /* PAGE_NOACCESS */
    case 0x10: /* PAGE_EXECUTE */
        return STATUS_NOT_SUPPORTED;
    default:
        return (NTSTATUS)0xc0000045L; /* STATUS_INVALID_PAGE_PROTECTION */
    }
    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if (!W120AMappingFamily98) {
        wp = (BOOLEAN)(pages && pages->SupervisorWriteProtect && pages->SupervisorWriteProtect());
        if (!writable && !wp)
            return STATUS_NOT_SUPPORTED;
    }

    old = KfAcquireSpinLock(&W120AMappingLock);
    record = findOwnedMdl(mdl);
    if (!record) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        if (W120AMappingFamily98) {
            pages = WkW120MdlReservationServices();
            wp = (BOOLEAN)(pages && pages->SupervisorWriteProtect && pages->SupervisorWriteProtect());
        }
        return writable && !wp ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
    }
    if (record->Busy || !record->Locked) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        return STATUS_NOT_SUPPORTED;
    }
    /* A live reservation keeps its provider even if qualification is
     * withdrawn. SupervisorWriteProtect only reads CR0 (record 0109). */
    pages = record->Pages;
    wp = (BOOLEAN)(pages->SupervisorWriteProtect && pages->SupervisorWriteProtect());
    if (!writable && !wp) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        return STATUS_NOT_SUPPORTED;
    }
    if (writable && !wp && !record->MayBeReadOnly) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        return STATUS_SUCCESS;
    }
    address = (ULONG_PTR)mdl->MappedSystemVa;
    first = (ULONG)(address / PAGE_SIZE);
    offset = first - record->Linear / PAGE_SIZE;
    count = WkXpMdlFrameCount(mdl);
    if (!pages->ModifyPermissions || (pages->Missing & WK_9X_SLOT_MODIFY) || !count ||
        offset >= record->Committed ||
        count > record->Committed - offset) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        return STATUS_NOT_SUPPORTED;
    }
    if (old > APC_LEVEL) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        DbgPrint("WKW120: refusing MmProtectMdlSystemAddress above APC_LEVEL\n");
        return STATUS_NOT_SUPPORTED;
    }
    record->Busy = 1;
    KfReleaseSpinLock(&W120AMappingLock, old);
    if ((ULONG)pages->ModifyPermissions(first, count, 0, writable) != 0xffffffffUL)
        status = STATUS_SUCCESS;
    old = KfAcquireSpinLock(&W120AMappingLock);
    if (status == STATUS_SUCCESS)
        record->MayBeReadOnly = !writable ||
            (record->MayBeReadOnly && count != record->Committed);
    record->Busy = 0;
    KfReleaseSpinLock(&W120AMappingLock, old);
    return status;
}

/* On the 98 family, VMM cannot retire a live alias above APC_LEVEL.
 * Returning would leave a present, locked, supervisor-writable write-back
 * mapping of frames the caller may free for reuse with another memory type.
 * Later retirement would run _LinPageUnLock/_PageDecommit on reused frames.
 * Neither is shown harmless in retail VMM.VXD (record 0109, section 6),
 * and the unmap is VOID. */
static VOID NTAPI W120A_MmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    W120A_MAPPING *r;
    PVOID mapped;
    KIRQL irql = KeGetCurrentIrql(), old = irql;
    BOOLEAN highIrql = W120AMappingFamily98 && irql > APC_LEVEL;
    BOOLEAN takeLock = irql <= DISPATCH_LEVEL;
    if (W120AMappingFamily98) {
        if (!W120AMappingEnabledFor("MmUnmapReservedMapping"))
            return;
    } else if (!W120AMappingAllowed("MmUnmapReservedMapping", DISPATCH_LEVEL))
        return;

    /* On uniprocessor 9x, DISPATCH_LEVEL is only an IRQL byte. Above
     * it the interrupted list cannot be mutated: all writers run at
     * DISPATCH_LEVEL or below under the lock. A mapped or busy record
     * stays allocated while linked, including during teardown. Walk
     * read-only without changing the interrupt state or IRQL. */
    if (takeLock)
        old = KfAcquireSpinLock(&W120AMappingLock);
    /* The address the map gave, or the reservation's own. */
    r = W120AMappingFind(base, TRUE);
    if (!r)
        r = W120AMappingFind(base, FALSE);
    if (!r && mdl && base == mdl->MappedSystemVa)
        r = findOwnedMdl(mdl);
    if (!r || r->Tag != (tag & ~1UL) || !r->Mapped || r->Mdl != mdl ||
        (W120AMappingFamily98 && !r->Pages) || (!highIrql && r->Busy)) {
        BOOLEAN missingPages = W120AMappingFamily98 && (!r || !r->Pages);
        if (takeLock)
            KfReleaseSpinLock(&W120AMappingLock, old);
        if (missingPages &&
            !W120AMappingQualified("MmUnmapReservedMapping", WkW120MdlReservationServices()))
            return;
        DbgPrint("WKW120: approximate reserved unmap refused\n");
        return;
    }
    if (highIrql) {
        if (takeLock)
            KfReleaseSpinLock(&W120AMappingLock, old);
        KeBugCheckEx(WK_W120_LIVE_MDL_ALIAS, (ULONG_PTR)base, (ULONG_PTR)mdl,
                     WK_W120_ALIAS_UNMAP_HIGH_IRQL, (ULONG_PTR)irql);
        return;
    }
    r->Busy = 1;
    mapped = r->Mapped;
    KfReleaseSpinLock(&W120AMappingLock, old);
    if (!r->Pages) {
        MmUnmapLockedPages(mapped, mdl);
    } else
        W120ARetireAlias(r);
    old = KfAcquireSpinLock(&W120AMappingLock);
    r->Mapped = NULL;
    r->Mdl = NULL;
    r->Busy = 0;
    KfReleaseSpinLock(&W120AMappingLock, old);
}

/* ------------------------------------------------------------------ */
/* WMI and the verifier                                                */
/* ------------------------------------------------------------------ */

/* Approximate (all four): kernel/wdmsvc.c's answers where no block is
 * registered. Nothing collects data, so no data block opens, and a call
 * that takes one has no valid one to take. Each size of argument list has a
 * routine of its own, since the routines pop their own arguments. */
static NTSTATUS NTAPI W120A_IoWMIOpenBlock(PVOID guid, ULONG access, PVOID *object)
{
    (void)guid;
    (void)access;
    if (object)
        *object = NULL;
    return W120A_STATUS_WMI_GUID_NOT_FOUND;
}
static NTSTATUS NTAPI W120A_WmiNoBlock3(PVOID a, PVOID b, PVOID c)
{
    (void)a; (void)b; (void)c;
    return STATUS_INVALID_HANDLE;
}
static NTSTATUS NTAPI W120A_WmiNoBlock4(PVOID a, PVOID b, PVOID c, PVOID d)
{
    (void)a; (void)b; (void)c; (void)d;
    return STATUS_INVALID_HANDLE;
}
static NTSTATUS NTAPI W120A_WmiNoBlock5(PVOID a, PVOID b, PVOID c, PVOID d, PVOID e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return STATUS_INVALID_HANDLE;
}
static NTSTATUS NTAPI W120A_WmiNoBlock6(PVOID a, PVOID b, PVOID c, PVOID d, PVOID e, PVOID f)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    return STATUS_INVALID_HANDLE;
}

/* Approximate (2000): the loggers are the system's, which nothing here
 * reaches; a message is taken with nothing logged, and no trace is found.
 * WmiTraceMessage takes a list and so is cdecl. */
static NTSTATUS WK_CDECL W120A_WmiTraceMessage(ULONGLONG logger, ULONG flags, PVOID guid, USHORT number, ...)
{
    (void)logger; (void)flags; (void)guid; (void)number;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI W120A_WmiTraceMessageVa(ULONGLONG logger, ULONG flags, PVOID guid, USHORT number,
    PVOID arguments)
{
    (void)logger; (void)flags; (void)guid; (void)number; (void)arguments;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI W120A_WmiQueryTraceInformation(ULONG information, PVOID buffer, ULONG bytes,
    PULONG needed, PVOID extra)
{
    (void)information; (void)buffer; (void)bytes; (void)extra;
    if (needed)
        *needed = 0;
    return W120A_STATUS_NOT_FOUND;
}

/* Only the global native query can report live active flags. The
 * per-driver verifier predicate has a different ABI and meaning. */
static WK_XP_VERIFIER_QUERY W120VerifierQuery;

VOID WkW120SetVerifierQuery(WK_XP_VERIFIER_QUERY query)
{
    W120VerifierQuery = query;
}

static NTSTATUS NTAPI W120A_MmIsVerifierEnabled(PULONG flags)
{
    ULONG active = 0;
    NTSTATUS status = STATUS_NOT_SUPPORTED;
    if (W120VerifierQuery) status = W120VerifierQuery(&active);
    if (flags) *flags = NT_SUCCESS(status) ? active : 0;
    return status;
}
static NTSTATUS NTAPI W120A_MmAddVerifierThunks(PVOID thunks, ULONG bytes)
{
    (void)thunks;
    (void)bytes;
    return STATUS_NOT_SUPPORTED;
}

/* ------------------------------------------------------------------ */
/* The table and the initialization                                    */
/* ------------------------------------------------------------------ */

const WK_RTL_EXPORT WkW120ApproxForms[] = {
    { "CmRegisterCallback", (PVOID)W120A_CmRegisterCallback },
    { "CmUnRegisterCallback", (PVOID)W120A_CmUnRegisterCallback },
    { "ExAcquireSharedStarveExclusive", (PVOID)W120A_ExAcquireSharedStarveExclusive },
    { "ExConvertExclusiveToSharedLite", (PVOID)W120A_ExConvertExclusiveToSharedLite },
    { "ExLocalTimeToSystemTime", (PVOID)W120A_ExLocalTimeToSystemTime },
    { "ExReleaseResourceForThreadLite", (PVOID)W120A_ExReleaseResourceForThreadLite },
    { "ExSetResourceOwnerPointer", (PVOID)W120A_ExSetResourceOwnerPointer },
    { "ExSystemTimeToLocalTime", (PVOID)W120A_ExSystemTimeToLocalTime },
    { "IoFreeErrorLogEntry", (PVOID)W120A_IoFreeErrorLogEntry },
    { "IoGetInitialStack", (PVOID)W120A_IoGetInitialStack },
    { "IoGetStackLimits", (PVOID)W120A_IoGetStackLimits },
    { "IoRequestDeviceEject", (PVOID)W120A_IoRequestDeviceEject },
    { "IoSetStartIoAttributes", (PVOID)W120A_IoSetStartIoAttributes },
    { "IoWMIDeviceObjectToInstanceName", (PVOID)W120A_WmiNoBlock3 },
    { "IoWMIExecuteMethod", (PVOID)W120A_WmiNoBlock6 },
    { "IoWMIHandleToInstanceName", (PVOID)W120A_WmiNoBlock3 },
    { "IoWMIOpenBlock", (PVOID)W120A_IoWMIOpenBlock },
    { "IoWMIQueryAllData", (PVOID)W120A_WmiNoBlock3 },
    { "IoWMIQueryAllDataMultiple", (PVOID)W120A_WmiNoBlock4 },
    { "IoWMIQuerySingleInstance", (PVOID)W120A_WmiNoBlock4 },
    { "IoWMIQuerySingleInstanceMultiple", (PVOID)W120A_WmiNoBlock5 },
    { "IoWMISetNotificationCallback", (PVOID)W120A_WmiNoBlock3 },
    { "IoWMISetSingleInstance", (PVOID)W120A_WmiNoBlock5 },
    { "IoWMISetSingleItem", (PVOID)W120A_WmiNoBlock6 },
    { "KeAcquireInterruptSpinLock", (PVOID)W120A_KeAcquireInterruptSpinLock },
    { "KeAreApcsDisabled", (PVOID)W120A_KeAreApcsDisabled },
    { "KeDeregisterBugCheckCallback", (PVOID)W120A_KeDeregisterBugCheckCallback },
    { "KeQueryPriorityThread", (PVOID)W120A_KeQueryPriorityThread },
    { "KeQueryRuntimeThread", (PVOID)W120A_KeQueryRuntimeThread },
    { "KeRegisterBugCheckCallback", (PVOID)W120A_KeRegisterBugCheckCallback },
    { "KeReleaseInterruptSpinLock", (PVOID)W120A_KeReleaseInterruptSpinLock },
    { "MmAddVerifierThunks", (PVOID)W120A_MmAddVerifierThunks },
    { "MmAdvanceMdl", (PVOID)WkW120AdvanceMdl },
    { "MmAllocateMappingAddress", (PVOID)W120A_MmAllocateMappingAddress },
    { "MmFreeMappingAddress", (PVOID)W120A_MmFreeMappingAddress },
    { "MmIsVerifierEnabled", (PVOID)W120A_MmIsVerifierEnabled },
    { "MmMapLockedPagesWithReservedMapping", (PVOID)W120A_MmMapLockedPagesWithReservedMapping },
    { "MmProtectMdlSystemAddress", (PVOID)W120A_MmProtectMdlSystemAddress },
    { "MmUnmapReservedMapping", (PVOID)W120A_MmUnmapReservedMapping },
    { "ObGetObjectSecurity", (PVOID)W120A_ObGetObjectSecurity },
    { "ObReleaseObjectSecurity", (PVOID)W120A_ObReleaseObjectSecurity },
    { "PoRegisterSystemState", (PVOID)W120A_PoRegisterSystemState },
    { "PoRequestShutdownEvent", (PVOID)W120_PoRequestShutdownEvent },
    { "PoSetSystemState", (PVOID)W120_PoSetSystemState },
    { "PoUnregisterSystemState", (PVOID)W120A_PoUnregisterSystemState },
    { "WmiQueryTraceInformation", (PVOID)W120A_WmiQueryTraceInformation },
    { "WmiTraceMessage", (PVOID)W120A_WmiTraceMessage },
    { "WmiTraceMessageVa", (PVOID)W120A_WmiTraceMessageVa },
    { "ZwFlushKey", (PVOID)W120A_ZwFlushKey },
    { "ZwOpenSymbolicLinkObject", (PVOID)W120A_ZwOpenSymbolicLinkObject },
    { "ZwQuerySymbolicLinkObject", (PVOID)W120A_ZwQuerySymbolicLinkObject },
    { "ZwSetInformationFile", (PVOID)W120A_ZwSetInformationFile },
    { 0, 0 }
};

VOID WkW120OptInitialize(BOOLEAN family98, ULONG options)
{
    BOOLEAN approximate = (BOOLEAN)(options == 1 || options == 2);

    W120AMappingFamily98 = family98;
    W120AMappingsEnabled = (BOOLEAN)(!family98 || approximate);
    W120ABias = 0;
    if (family98 && approximate)
        W120AReadBias();
}
