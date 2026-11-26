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

/* The build's freestanding memset (kernel/memory.c). */
void *WK_CDECL memset(void *destination, int value, size_t count);

/* The tag of the pool this file takes, as wkw120.c's. */
#define WK_W120A_TAG 0x6b4b7731UL

/* Statuses the 2000 DDK's ntstatus.h gives, named here so that the host's
 * stand-in needs none of its own. */
#define W120A_STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034L)
#define W120A_STATUS_INVALID_PARAMETER_2   ((NTSTATUS)0xc00000f0L)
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

/* Approximate: waits behind exclusive waiters as the contract does, but a
 * recursive shared acquisition by a thread already holding the resource
 * shared is admitted where the contract makes it wait. */
static BOOLEAN NTAPI W120A_ExAcquireSharedWaitForExclusive(PERESOURCE resource, BOOLEAN wait)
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
    WkW120OptStackPage((ULONG_PTR)&here, low, high);
}

static PVOID NTAPI W120A_IoGetInitialStack(VOID)
{
    volatile ULONG_PTR here = 0;
    ULONG_PTR low, high;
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

/* Approximate: nothing is done, so normal kernel APCs are not excluded: a
 * driver that enters the region and then holds an executive resource, as
 * the resource contract asks, can be reentered by an APC on that thread and
 * deadlock on the resource it holds. */
static VOID NTAPI W120A_KeEnterCriticalRegion(VOID)
{
}

static VOID NTAPI W120A_KeLeaveCriticalRegion(VOID)
{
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

/* The token: the IRQL with the interrupt flag found at the acquisition in
 * bit 7 (an IRQL is at most 31). */
KIRQL WkW120OptIntToken(KIRQL irql, ULONG flags)
{
    return (KIRQL)((irql & 0x7f) | ((flags & 0x200) ? 0x80 : 0));
}

/* Approximate: interrupts are masked, the system's one processor then
 * running no ISR, which is the exclusion the contract gives; no IRQL is
 * raised and nothing is stored, so nesting needs no storage. The value
 * returned is a token, not only the old IRQL, which a driver that gives it
 * back unchanged never sees; the code inside runs at the caller's IRQL with
 * every interrupt masked rather than at the interrupt's DIRQL. */
static KIRQL NTAPI W120A_KeAcquireInterruptSpinLock(PVOID interrupt)
{
    ULONG flags = W120A_SAVE_DISABLE();
    (void)interrupt;
    return WkW120OptIntToken(KeGetCurrentIrql(), flags);
}

static VOID NTAPI W120A_KeReleaseInterruptSpinLock(PVOID interrupt, KIRQL token)
{
    (void)interrupt;
    if (token & 0x80)
        W120A_ENABLE();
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

static VOID NTAPI W120A_PoSetSystemState(ULONG flags)
{
    (void)flags;
}

/* Approximate (all four): an event of the supplement's own that is never
 * set; the driver is not told of the shutdown. */
static KEVENT W120AShutdown;
static NTSTATUS NTAPI W120A_PoRequestShutdownEvent(PVOID *event)
{
    if (!event)
        return STATUS_INVALID_PARAMETER;
    *event = &W120AShutdown;
    return STATUS_SUCCESS;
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

/* Approximate (all four): success, nothing protected. */
static NTSTATUS NTAPI W120A_MmProtectMdlSystemAddress(PMDL mdl, ULONG protect)
{
    (void)mdl;
    (void)protect;
    return STATUS_SUCCESS;
}

/* Approximate (98 family): an MDL mapped to a system address, or a partial
 * MDL whose parent is mapped, is refused and left unchanged, since the
 * system's unmap of a moved mapping cannot be made right; otherwise the
 * span and the frames move on as the driver host's WhSpanAdvance moves them
 * (record 0040, section 4.4), and the pages passed stay locked for good: the
 * system's MmUnlockPages unlocks only what is left. */
static NTSTATUS NTAPI W120A_MmAdvanceMdl(PMDL mdl, ULONG bytes)
{
    ULONG offset, passed, count, pages, i;
    PPFN_NUMBER frames;
    if (mdl->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_PARENT_MAPPED_SYSTEM_VA)) {
        DbgPrint("WKW120: MmAdvanceMdl refuses a mapped MDL\n");
        return STATUS_NOT_SUPPORTED;
    }
    if (bytes > mdl->ByteCount)
        return W120A_STATUS_INVALID_PARAMETER_2;
    offset = mdl->ByteOffset + bytes;
    passed = offset / PAGE_SIZE;
    count = mdl->ByteCount - bytes;
    pages = count ? ((offset & (PAGE_SIZE - 1)) + count + PAGE_SIZE - 1) / PAGE_SIZE : 0;
    frames = (PPFN_NUMBER)(mdl + 1);
    for (i = 0; i < pages; ++i)
        frames[i] = frames[i + passed];
    mdl->StartVa = (PVOID)((PUCHAR)mdl->StartVa + passed * PAGE_SIZE);
    mdl->ByteOffset = offset & (PAGE_SIZE - 1);
    mdl->ByteCount = count;
    /* Nonpaged pool's system address is the pool's, which moves with the
     * span and needs no unmap. */
    if (mdl->MdlFlags & MDL_SOURCE_IS_NONPAGED_POOL)
        mdl->MappedSystemVa = (PVOID)((PUCHAR)mdl->MappedSystemVa + bytes);
    return STATUS_SUCCESS;
}

/* Approximate (all four): the driver host's reserved mappings (record 0040,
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
    ULONG Busy;
} W120A_MAPPING;

static KSPIN_LOCK W120AMappingLock;
static W120A_MAPPING *W120AMappings;

static W120A_MAPPING *W120AMappingFind(PVOID address, BOOLEAN mapped)
{
    W120A_MAPPING *r;
    for (r = W120AMappings; r; r = r->Next)
        if (mapped ? (r->Mapped && r->Mapped == address) : (PVOID)r == address)
            return r;
    return NULL;
}

static PVOID NTAPI W120A_MmAllocateMappingAddress(SIZE_T bytes, ULONG tag)
{
    W120A_MAPPING *r;
    KIRQL old;
    if (!bytes)
        return NULL;
    r = ExAllocatePoolWithTag(NonPagedPool, sizeof(*r), WK_W120A_TAG);
    if (!r)
        return NULL;
    r->Tag = tag;
    r->Bytes = bytes;
    r->Mapped = NULL;
    r->Mdl = NULL;
    r->Busy = 0;
    old = KfAcquireSpinLock(&W120AMappingLock);
    r->Next = W120AMappings;
    W120AMappings = r;
    KfReleaseSpinLock(&W120AMappingLock, old);
    return r;
}

static VOID NTAPI W120A_MmFreeMappingAddress(PVOID base, ULONG tag)
{
    W120A_MAPPING *r, **link;
    KIRQL old = KfAcquireSpinLock(&W120AMappingLock);
    r = W120AMappingFind(base, FALSE);
    if (!r || r->Tag != tag || r->Mapped || r->Busy) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        DbgPrint("WKW120: approximate mapping free refused (unknown, tag, or still mapped)\n");
        return;
    }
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
    KIRQL old = KfAcquireSpinLock(&W120AMappingLock);
    r = W120AMappingFind(base, FALSE);
    /* MmCached only (the contract's other types are refused, as the host's). */
    if (!r || !mdl || r->Tag != tag || !mdl->ByteCount || mdl->ByteCount > r->Bytes ||
        cache != MmCached || r->Mapped || r->Busy) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        DbgPrint("WKW120: approximate reserved mapping refused\n");
        return NULL;
    }
    r->Busy = 1;
    KfReleaseSpinLock(&W120AMappingLock, old);
    setBit = (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL) == 0;
    if (setBit)
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    mapped = MmMapLockedPages(mdl, KernelMode);
    if (setBit)
        mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
    old = KfAcquireSpinLock(&W120AMappingLock);
    r->Mapped = mapped;
    r->Mdl = mapped ? mdl : NULL;
    r->Busy = 0;
    KfReleaseSpinLock(&W120AMappingLock, old);
    if (!mapped)
        DbgPrint("WKW120: approximate reserved mapping failed\n");
    return mapped;
}

static VOID NTAPI W120A_MmUnmapReservedMapping(PVOID base, ULONG tag, PMDL mdl)
{
    W120A_MAPPING *r;
    PVOID mapped;
    KIRQL old = KfAcquireSpinLock(&W120AMappingLock);
    /* The address the map gave, or the reservation's own. */
    r = W120AMappingFind(base, TRUE);
    if (!r)
        r = W120AMappingFind(base, FALSE);
    if (!r || r->Tag != tag || !r->Mapped || r->Mdl != mdl || r->Busy) {
        KfReleaseSpinLock(&W120AMappingLock, old);
        DbgPrint("WKW120: approximate reserved unmap refused\n");
        return;
    }
    r->Busy = 1;
    mapped = r->Mapped;
    KfReleaseSpinLock(&W120AMappingLock, old);
    MmUnmapLockedPages(mapped, mdl);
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

/* Approximate (2000): no verifier is reported, and no thunk is added; the
 * system's verifier is not reached. */
static NTSTATUS NTAPI W120A_MmIsVerifierEnabled(PULONG flags)
{
    if (flags)
        *flags = 0;
    return STATUS_NOT_SUPPORTED;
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
    { "ExAcquireSharedWaitForExclusive", (PVOID)W120A_ExAcquireSharedWaitForExclusive },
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
    { "KeEnterCriticalRegion", (PVOID)W120A_KeEnterCriticalRegion },
    { "KeLeaveCriticalRegion", (PVOID)W120A_KeLeaveCriticalRegion },
    { "KeQueryPriorityThread", (PVOID)W120A_KeQueryPriorityThread },
    { "KeQueryRuntimeThread", (PVOID)W120A_KeQueryRuntimeThread },
    { "KeRegisterBugCheckCallback", (PVOID)W120A_KeRegisterBugCheckCallback },
    { "KeReleaseInterruptSpinLock", (PVOID)W120A_KeReleaseInterruptSpinLock },
    { "MmAddVerifierThunks", (PVOID)W120A_MmAddVerifierThunks },
    { "MmAdvanceMdl", (PVOID)W120A_MmAdvanceMdl },
    { "MmAllocateMappingAddress", (PVOID)W120A_MmAllocateMappingAddress },
    { "MmFreeMappingAddress", (PVOID)W120A_MmFreeMappingAddress },
    { "MmIsVerifierEnabled", (PVOID)W120A_MmIsVerifierEnabled },
    { "MmMapLockedPagesWithReservedMapping", (PVOID)W120A_MmMapLockedPagesWithReservedMapping },
    { "MmProtectMdlSystemAddress", (PVOID)W120A_MmProtectMdlSystemAddress },
    { "MmUnmapReservedMapping", (PVOID)W120A_MmUnmapReservedMapping },
    { "ObGetObjectSecurity", (PVOID)W120A_ObGetObjectSecurity },
    { "ObReleaseObjectSecurity", (PVOID)W120A_ObReleaseObjectSecurity },
    { "PoRegisterSystemState", (PVOID)W120A_PoRegisterSystemState },
    { "PoRequestShutdownEvent", (PVOID)W120A_PoRequestShutdownEvent },
    { "PoSetSystemState", (PVOID)W120A_PoSetSystemState },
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
    KeInitializeEvent(&W120AShutdown, NotificationEvent, FALSE);
    W120ABias = 0;
    if (family98 && (options & 1))
        W120AReadBias();
}
