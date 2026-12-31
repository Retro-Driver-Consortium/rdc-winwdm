/* Further kernel services for hosted drivers, used where the running NT
 * 3.1 - 4.0 kernel does not export the name: executive resources (NT 3.1
 * has only the older, differently sized ERESOURCE routines), lookaside
 * lists, interlocked singly linked lists, executive reader/writer spin
 * locks, Plug and Play notification for device interfaces, stack limits and
 * a set of RTL string, GUID and resource-descriptor helpers. */
#ifndef WH_LINK_HOST_TEST
#include "host.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "../kernel/wdmcpu.h"
#include "../kernel/wdmrtl.h"
#include "../kernel/wdxpntversion.h"
#include "haffinity.h"
#include "h600pure.h"
#include "h600more.h"
#include "hpure.h"
#include "hactive.h"
#include "hx86stat.h"
#include "hntversion.h"
#include "hdispatcher.h"

NTKERNELAPI VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER time);

#undef KeGetCurrentIrql
NTHALAPI KIRQL NTAPI KeGetCurrentIrql(VOID);

typedef PVOID (NTAPI *GETTHREAD)(VOID);
static PVOID currentThread(void)
{
    static GETTHREAD get;
    if (!get) get = (GETTHREAD)WhSystemRoutine("KeGetCurrentThread");
    return get ? get() : NULL;
}

/* The processor count with whether it was read (design record 0045, section
 * 3.1): 0 and FALSE where *KeNumberProcessors is absent or not
 * positive. */
ULONG WhProcessorCount(BOOLEAN *known)
{
    /* The W2K DDK wdm.h declares the import slot as PCCHAR. Looking it
     * up through WhSystemRoutine would acquire a lock at DISPATCH_LEVEL. */
#ifdef _MSC_VER
    PCCHAR count = KeNumberProcessors;
#else
    extern const CCHAR * const importedCount __asm__("__imp__KeNumberProcessors");
    const CCHAR *count = importedCount;
#endif
    if (known) *known = count && *count > 0;
    return count && *count > 0 ? (ULONG)*count : 0;
}

static ULONG processors(void)
{
    BOOLEAN known;
    ULONG n = WhProcessorCount(&known);
    return known ? n : 1;
}

/* These flags mask interrupts on the current processor only. */
static ULONG lockAll(void)
{
    return WkCcSaveDisable();
}
static void unlockAll(ULONG flags) { WkCcRestore(flags); }

/* ------------------------------------------------- executive resources */

typedef ULONG_PTR WH_RESOURCE_ID;
#include "hresource.h"

/* Windows 2000 DDK, ntddk.h, x86 Lite ABI. The two waiter pointers
 * hold private queues and are never passed to native resource routines. */
typedef char whResourceFits[sizeof(WH_RESOURCE) <= sizeof(ERESOURCE) ? 1 : -1];
#define WH_RESOURCE_OFFSET(field) \
    typedef char whResource_##field[FIELD_OFFSET(WH_RESOURCE, field) == FIELD_OFFSET(ERESOURCE, field) ? 1 : -1]
WH_RESOURCE_OFFSET(OwnerTable);
WH_RESOURCE_OFFSET(ActiveCount);
WH_RESOURCE_OFFSET(Flag);
WH_RESOURCE_OFFSET(SharedWaiters);
WH_RESOURCE_OFFSET(ExclusiveWaiters);
WH_RESOURCE_OFFSET(OwnerThreads);
WH_RESOURCE_OFFSET(ContentionCount);
WH_RESOURCE_OFFSET(NumberOfSharedWaiters);
WH_RESOURCE_OFFSET(NumberOfExclusiveWaiters);
WH_RESOURCE_OFFSET(SpinLock);
#undef WH_RESOURCE_OFFSET

typedef struct {
    WH_RESOURCE_WAIT Request;
    KEVENT Event;
} WH_RESOURCE_PENDING;

static void *allocateResourceTable(unsigned int bytes)
{
    return ExAllocatePool(NonPagedPool, bytes);
}

static void freeResourceTable(void *table)
{
    ExFreePool(table);
}

static void wakeResourceWaiter(WH_RESOURCE_WAIT *request)
{
    WH_RESOURCE_PENDING *pending = CONTAINING_RECORD(request, WH_RESOURCE_PENDING, Request);
    KeSetEvent(&pending->Event, 0, FALSE);
}

static const WH_RESOURCE_OPS resourceOps = {
    allocateResourceTable, freeResourceTable, wakeResourceWaiter
};

static NTSTATUS NTAPI exInitializeResourceLite(PVOID r)
{
    WH_RESOURCE *x = r;
    WhZero(r, sizeof(ERESOURCE));
    x->SystemResourcesList[0] = x->SystemResourcesList[1] = x->SystemResourcesList;
    KeInitializeSpinLock(&x->SpinLock);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI exReinitializeResourceLite(PVOID r)
{
    WH_RESOURCE *x = r;
    KIRQL old;
    int reset;
    KeAcquireSpinLock(&x->SpinLock, &old);
    reset = whResourceReset(x, &resourceOps);
    KeReleaseSpinLock(&x->SpinLock, old);
    return reset ? STATUS_SUCCESS : STATUS_INVALID_DEVICE_STATE;
}

static NTSTATUS NTAPI exDeleteResourceLite(PVOID r)
{
    return exReinitializeResourceLite(r);
}

static BOOLEAN acquire(PVOID r, BOOLEAN wait, WH_RESOURCE_MODE mode)
{
    WH_RESOURCE *x = r;
    WH_RESOURCE_ID self = (WH_RESOURCE_ID)KeGetCurrentThread();
    WH_RESOURCE_PENDING pending;
    WH_RESOURCE_RESULT result;
    KIRQL old;

    wait = wait && KeGetCurrentIrql() <= APC_LEVEL;
    if (wait) KeInitializeEvent(&pending.Event, SynchronizationEvent, FALSE);
    KeAcquireSpinLock(&x->SpinLock, &old);
    result = whResourceAcquire(x, &resourceOps, self, mode, wait ? &pending.Request : NULL);
    KeReleaseSpinLock(&x->SpinLock, old);
    if (result != WhResourceQueued) return result == WhResourceGranted;

    /* A KernelMode wait keeps this stack resident. Alerts leave the
     * request queued. Its private event is signaled only after grant. */
    while (WhWaitForSingleObject(&pending.Event, Executive, KernelMode, TRUE, NULL) != STATUS_SUCCESS) {
    }
    /* The signaler holds this lock until it is done with our stack. */
    KeAcquireSpinLock(&x->SpinLock, &old);
    KeReleaseSpinLock(&x->SpinLock, old);
    return TRUE;
}

static BOOLEAN NTAPI exAcquireResourceExclusiveLite(PVOID r, BOOLEAN wait)
{ return acquire(r, wait, WhResourceExclusive); }

static BOOLEAN NTAPI exAcquireResourceSharedLite(PVOID r, BOOLEAN wait)
{ return acquire(r, wait, WhResourceShared); }

static BOOLEAN NTAPI exAcquireSharedStarveExclusive(PVOID r, BOOLEAN wait)
{ return acquire(r, wait, WhResourceStarveExclusive); }

static BOOLEAN NTAPI exAcquireSharedWaitForExclusive(PVOID r, BOOLEAN wait)
{ return acquire(r, wait, WhResourceWaitForExclusive); }

static BOOLEAN NTAPI exTryToAcquireResourceExclusiveLite(PVOID r)
{ return acquire(r, FALSE, WhResourceExclusive); }

static VOID NTAPI exReleaseResourceForThreadLite(PVOID r, ULONG_PTR thread)
{
    WH_RESOURCE *x = r;
    KIRQL old;
    KeAcquireSpinLock(&x->SpinLock, &old);
    whResourceRelease(x, &resourceOps, thread);
    KeReleaseSpinLock(&x->SpinLock, old);
}

static VOID __fastcall exReleaseResourceLite(PVOID r)
{
    exReleaseResourceForThreadLite(r, (WH_RESOURCE_ID)KeGetCurrentThread());
}

/* NT 3.50 exports the Lite family, ExReleaseResourceForThreadLite among
 * it, but not the fastcall ExReleaseResourceLite, which NT 3.51 adds
 * (design record 0096, "NT 3.50"). A resource there is the kernel's own,
 * made by its ExInitializeResourceLite, so only the kernel may release it:
 * the release for the current thread, the owner the kernel's acquire
 * records (KeGetCurrentThread). Found when an image is bound; the kernel's
 * routine does not move, so a second binding stores the same address. */
typedef VOID (NTAPI *WH_NATIVE_RELEASE_FOR_THREAD)(PVOID, ULONG_PTR);
static WH_NATIVE_RELEASE_FOR_THREAD nativeReleaseForThread;

static VOID __fastcall nativeReleaseResourceLite(PVOID r)
{
    nativeReleaseForThread(r, (ULONG_PTR)KeGetCurrentThread());
}

PVOID WhNativeReleaseResourceLite(VOID)
{
    WH_NATIVE_RELEASE_FOR_THREAD release =
        (WH_NATIVE_RELEASE_FOR_THREAD)WhSystemRoutine("ExReleaseResourceForThreadLite");
    if (!release) return NULL;
    nativeReleaseForThread = release;
    return (PVOID)nativeReleaseResourceLite;
}

static VOID NTAPI exConvertExclusiveToSharedLite(PVOID r)
{
    WH_RESOURCE *x = r;
    WH_RESOURCE_ID self = (WH_RESOURCE_ID)KeGetCurrentThread();
    KIRQL old;
    KeAcquireSpinLock(&x->SpinLock, &old);
    whResourceConvert(x, &resourceOps, self);
    KeReleaseSpinLock(&x->SpinLock, old);
}

static BOOLEAN NTAPI exIsResourceAcquiredExclusiveLite(PVOID r)
{
    WH_RESOURCE *x = r;
    WH_RESOURCE_ID self = (WH_RESOURCE_ID)KeGetCurrentThread();
    KIRQL old;
    BOOLEAN owned;
    KeAcquireSpinLock(&x->SpinLock, &old);
    owned = (BOOLEAN)whResourceIsExclusive(x, self);
    KeReleaseSpinLock(&x->SpinLock, old);
    return owned;
}

static ULONG NTAPI exIsResourceAcquiredSharedLite(PVOID r)
{
    WH_RESOURCE *x = r;
    WH_RESOURCE_ID self = (WH_RESOURCE_ID)KeGetCurrentThread();
    KIRQL old;
    ULONG count;
    KeAcquireSpinLock(&x->SpinLock, &old);
    count = whResourceRecursion(x, self);
    KeReleaseSpinLock(&x->SpinLock, old);
    return count;
}

static ULONG resourceWaiterCount(WH_RESOURCE *x, BOOLEAN exclusive)
{
    KIRQL old;
    ULONG count;
    KeAcquireSpinLock(&x->SpinLock, &old);
    count = exclusive ? x->NumberOfExclusiveWaiters : x->NumberOfSharedWaiters;
    KeReleaseSpinLock(&x->SpinLock, old);
    return count;
}

static ULONG NTAPI exGetExclusiveWaiterCount(PVOID r)
{ return resourceWaiterCount(r, TRUE); }

static ULONG NTAPI exGetSharedWaiterCount(PVOID r)
{ return resourceWaiterCount(r, FALSE); }

static VOID NTAPI exSetResourceOwnerPointer(PVOID r, PVOID owner)
{
    WH_RESOURCE *x = r;
    WH_RESOURCE_ID self = (WH_RESOURCE_ID)KeGetCurrentThread();
    KIRQL old;
    KeAcquireSpinLock(&x->SpinLock, &old);
    whResourceTransfer(x, self, (WH_RESOURCE_ID)owner);
    KeReleaseSpinLock(&x->SpinLock, old);
}


/* ------------------------------------------------- singly linked lists */

#include "hslistpure.h"

static volatile LONG slistLock;
static BOOLEAN slistCx8;

static void cpuInfo(WK_CPU_INFO *info);

VOID WhSListInitialize(VOID)
{
    WK_CPU_INFO info = { 0 };
    cpuInfo(&info);
    slistCx8 = (BOOLEAN)WkCpuFeature(WK_PF_COMPARE_EXCHANGE_DOUBLE, &info);
}

static ULONG lockSList(BOOLEAN *mp)
{
    ULONG flags;

    /* Without a readable count, another CPU can still enter this family. */
    *mp = WhProcessorCount(NULL) != 1;
    flags = lockAll();
    if (*mp) {
        while (WK_XCHG(&slistLock, 1)) WkCcPause();
    }
    return flags;
}

static void unlockSList(ULONG flags, BOOLEAN mp)
{
    if (mp) WK_STORE(&slistLock, 0);
    unlockAll(flags);
}

/* With CMPXCHG8B every hosted operation exchanges the whole header, as
 * XP SP3 x86 does, so a native compare-exchange user on another processor
 * cannot interleave. Without it every hosted operation takes slistLock. */
static PSLIST_ENTRY pushAtomic(PSLIST_HEADER h, PSLIST_ENTRY e)
{
    volatile LONGLONG *word = (volatile LONGLONG *)&h->Alignment;
    SLIST_HEADER before, after;
    LONGLONG observed = WkCcCompareExchange64(word, 0, 0);
    for (;;) {
        before.Alignment = (ULONGLONG)observed;
        after.Alignment = before.Alignment;
        e->Next = before.Next.Next;
        WhSListPushHeader(&after, e);
        observed = WkCcCompareExchange64(word, (LONGLONG)after.Alignment,
                                        (LONGLONG)before.Alignment);
        if ((ULONGLONG)observed == before.Alignment) return before.Next.Next;
    }
}

static PSLIST_ENTRY popAtomic(PSLIST_HEADER h)
{
    volatile LONGLONG *word = (volatile LONGLONG *)&h->Alignment;
    SLIST_HEADER before, after;
    PSLIST_ENTRY next;
    LONGLONG observed = WkCcCompareExchange64(word, 0, 0);
    for (;;) {
        before.Alignment = (ULONGLONG)observed;
        if (!before.Next.Next) return NULL;
#if defined(_MSC_VER)
        /* Another processor can pop and free the first entry before this
         * read; as XP's pop does, retry only when the header has moved. */
        __try {
            next = ((volatile SLIST_ENTRY *)before.Next.Next)->Next;
        } __except (GetExceptionCode() == STATUS_ACCESS_VIOLATION &&
                    (ULONGLONG)WkCcCompareExchange64(word, 0, 0) != before.Alignment ?
                    EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
            observed = WkCcCompareExchange64(word, 0, 0);
            continue;
        }
#else
        next = ((volatile SLIST_ENTRY *)before.Next.Next)->Next;
#endif
        after.Alignment = before.Alignment;
        WhSListPopHeader(&after, next);
        observed = WkCcCompareExchange64(word, (LONGLONG)after.Alignment,
                                        (LONGLONG)before.Alignment);
        if ((ULONGLONG)observed == before.Alignment) return before.Next.Next;
    }
}

static PSLIST_ENTRY push(PSLIST_HEADER h, PSLIST_ENTRY e)
{
    BOOLEAN mp;
    ULONG f;
    PSLIST_ENTRY first;
    if (slistCx8) return pushAtomic(h, e);
    f = lockSList(&mp);
    first = h->Next.Next;
    e->Next = first;
    WhSListPushHeader(h, e);
    unlockSList(f, mp);
    return first;
}
static PSLIST_ENTRY pop(PSLIST_HEADER h)
{
    BOOLEAN mp;
    ULONG f;
    PSLIST_ENTRY first;
    if (slistCx8) return popAtomic(h);
    f = lockSList(&mp);
    first = h->Next.Next;
    if (first) WhSListPopHeader(h, first->Next);
    unlockSList(f, mp);
    return first;
}
static PSLIST_ENTRY __fastcall exInterlockedPushEntrySList(PSLIST_HEADER h, PSLIST_ENTRY e, PKSPIN_LOCK lock)
{ (void)lock; return push(h, e); }
static PSLIST_ENTRY __fastcall exInterlockedPopEntrySList(PSLIST_HEADER h, PKSPIN_LOCK lock) { (void)lock; return pop(h); }
static PSLIST_ENTRY __fastcall expInterlockedPushEntrySList(PSLIST_HEADER h, PSLIST_ENTRY e) { return push(h, e); }
static PSLIST_ENTRY __fastcall expInterlockedPopEntrySList(PSLIST_HEADER h) { return pop(h); }
/* The x86 W2K DDK SLIST_HEADER places Next, Depth and Sequence in the
 * same eight bytes. An NT kernel's native push and pop can change those
 * bytes without taking slistLock, so detach by comparing the entire header.
 * An empty header is left as it is. */
static PSLIST_ENTRY flushSListAtomic(PSLIST_HEADER h)
{
    volatile LONGLONG *word = (volatile LONGLONG *)&h->Alignment;
    SLIST_HEADER before, after;
    LONGLONG observed;

    observed = WkCcCompareExchange64(word, 0, 0);
    for (;;) {
        before.Alignment = (ULONGLONG)observed;
        if (!before.Next.Next) return NULL;
        after.Alignment = before.Alignment;
        WhClearNonemptySList(&after);
        observed = WkCcCompareExchange64(word, (LONGLONG)after.Alignment,
                                        (LONGLONG)before.Alignment);
        if ((ULONGLONG)observed == before.Alignment) return before.Next.Next;
    }
}

static PSLIST_ENTRY __fastcall exInterlockedFlushSList(PSLIST_HEADER h)
{
    BOOLEAN mp;
    ULONG f;
    PSLIST_ENTRY first;

    if (slistCx8) return flushSListAtomic(h);
    f = lockSList(&mp);
    first = h->Next.Next;
    if (first) WhClearNonemptySList(h);
    unlockSList(f, mp);
    return first;
}
static VOID __fastcall exInterlockedAddLargeStatistic(PLARGE_INTEGER addend, ULONG increment)
{
    WhAddLargeStatistic(addend, increment, WhInterlockedFetchAdd);
}

/* The hosted S-list family is bound whole or not at all (record 0090,
 * section 3.2): the flush and the push and pop aliases come from the
 * host's resolver, never from the generic fallback tables. */
/* NT 3.1 and 3.50 have no KePulseEvent; the host's held-lock form is
 * XP's on one processor and on several (record 0090, section 3.4). */
PVOID WhXpPulseEvent(void)
{
    return WhPulseEventHosted(WhNtVersion, WhSystemRoutine("KePulseEvent") != NULL) ?
        (PVOID)kePulseEventEarly : NULL;
}

static const WH_EXPORT slistFamily[] = {
    { "ExInterlockedPushEntrySList", (PVOID)exInterlockedPushEntrySList },
    { "ExInterlockedPopEntrySList", (PVOID)exInterlockedPopEntrySList },
    { "ExpInterlockedPushEntrySList", (PVOID)expInterlockedPushEntrySList },
    { "ExpInterlockedPopEntrySList", (PVOID)expInterlockedPopEntrySList },
    { "InterlockedPushEntrySList", (PVOID)expInterlockedPushEntrySList },
    { "InterlockedPopEntrySList", (PVOID)expInterlockedPopEntrySList },
    { "ExInterlockedFlushSList", (PVOID)exInterlockedFlushSList },
    { NULL, NULL }
};

static BOOLEAN nativeSListFamily(void)
{
    const WH_EXPORT *entry;
    for (entry = slistFamily; entry->Name; ++entry)
        if (WhSystemRoutine(entry->Name)) return TRUE;
    return WhSystemRoutine("ExpInterlockedFlushSList") != NULL ||
           WhSystemRoutine("InterlockedFlushSList") != NULL;
}

/* beforeNative: whether the hosted family replaces the kernel's
 * (legacy uniprocessor kernels without CMPXCHG8B, where the hosted family
 * masks interrupts as a whole). After the native lookup a recognized name
 * ends the search even when its binding is withheld. */
BOOLEAN WhXpSListLookup(const char *name, BOOLEAN beforeNative, PVOID *address)
{
    const WH_EXPORT *entry;
    for (entry = slistFamily; entry->Name; ++entry) {
        if (!WhStrICmp(name, entry->Name)) {
            int cx8 = slistCx8;
            ULONG count = WhProcessorCount(NULL);
            int native = !beforeNative && !cx8 && count != 1 && nativeSListFamily();
            if (WhSListBindPair(beforeNative, WhNtVersion < 0x0500, cx8, count, native)) {
                *address = entry->Address;
                return TRUE;
            }
            *address = NULL;
            return (BOOLEAN)!beforeNative;
        }
    }
    return FALSE;
}

/* ------------------------------------------------------ lookaside lists */

typedef PVOID (NTAPI *LA_ALLOCATE)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (NTAPI *LA_FREE)(PVOID);
static PVOID NTAPI laAllocate(POOL_TYPE pool, SIZE_T bytes, ULONG tag) { (void)tag; return ExAllocatePool(pool, bytes); }
static VOID NTAPI laFree(PVOID p) { ExFreePool(p); }

static void initLookaside(PGENERAL_LOOKASIDE l, POOL_TYPE pool, PVOID allocate, PVOID free, SIZE_T size, ULONG tag, USHORT depth)
{
    WhZero(l, sizeof(*l));
    l->Type = pool;
    l->Tag = tag;
    l->Size = (ULONG)size;
    l->Depth = depth ? depth : 4;
    l->MaximumDepth = 256;
    l->Allocate = allocate ? allocate : (PVOID)laAllocate;
    l->Free = free ? free : (PVOID)laFree;
}
static VOID NTAPI exInitializeNPagedLookasideList(PNPAGED_LOOKASIDE_LIST l, PVOID allocate, PVOID free, ULONG flags,
                                                   SIZE_T size, ULONG tag, USHORT depth)
{
    (void)flags;
    initLookaside(&l->L, NonPagedPool, allocate, free, size, tag, depth);
#if defined(_MSC_VER)
    KeInitializeSpinLock(&l->Lock);    /* the 2000 DDK's name of the field */
#else
    KeInitializeSpinLock((PKSPIN_LOCK)&l->Lock__ObsoleteButDoNotDelete);
#endif
}
static VOID NTAPI exInitializePagedLookasideList(PPAGED_LOOKASIDE_LIST l, PVOID allocate, PVOID free, ULONG flags,
                                                  SIZE_T size, ULONG tag, USHORT depth)
{
    (void)flags;
    initLookaside(&l->L, PagedPool, allocate, free, size, tag, depth);
}
static void deleteLookaside(PGENERAL_LOOKASIDE l)
{
    PSLIST_ENTRY e;
    while ((e = pop(&l->ListHead))) ((LA_FREE)l->Free)(e);
}
static VOID NTAPI exDeleteNPagedLookasideList(PNPAGED_LOOKASIDE_LIST l) { deleteLookaside(&l->L); }
static VOID NTAPI exDeletePagedLookasideList(PPAGED_LOOKASIDE_LIST l) { deleteLookaside(&l->L); }
static PVOID allocateFrom(PGENERAL_LOOKASIDE l)
{
    PVOID e;
    l->TotalAllocates++;
    if ((e = pop(&l->ListHead))) return e;
    l->AllocateMisses++;
    return ((LA_ALLOCATE)l->Allocate)(l->Type, l->Size, l->Tag);
}
static void freeTo(PGENERAL_LOOKASIDE l, PVOID e)
{
    l->TotalFrees++;
    if (l->ListHead.Depth >= l->Depth) { l->FreeMisses++; ((LA_FREE)l->Free)(e); }
    else push(&l->ListHead, e);
}
static PVOID NTAPI exAllocateFromPagedLookasideList(PPAGED_LOOKASIDE_LIST l) { return allocateFrom(&l->L); }
static VOID NTAPI exFreeToPagedLookasideList(PPAGED_LOOKASIDE_LIST l, PVOID e) { freeTo(&l->L, e); }

/* ------------------------------------------- executive reader/writer locks */

#define EX_EXCLUSIVE 0x80000000UL
static void spinExclusive(volatile LONG *lock)
{
    for (;;) {
        LONG v = *lock;
        if (!v && WhInterlockedCompareExchange(lock, EX_EXCLUSIVE, 0) == 0) return;
        WkCcPause();
    }
}
static void spinShared(volatile LONG *lock)
{
    for (;;) {
        LONG v = *lock;
        if (!(v & (LONG)EX_EXCLUSIVE) && WhInterlockedCompareExchange(lock, v + 1, v) == v) return;
        WkCcPause();
    }
}
static KIRQL NTAPI exAcquireSpinLockExclusive(volatile LONG *lock) { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); spinExclusive(lock); return old; }
static VOID NTAPI exAcquireSpinLockExclusiveAtDpcLevel(volatile LONG *lock) { spinExclusive(lock); }
static KIRQL NTAPI exAcquireSpinLockShared(volatile LONG *lock) { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); spinShared(lock); return old; }
static VOID NTAPI exAcquireSpinLockSharedAtDpcLevel(volatile LONG *lock) { spinShared(lock); }
static VOID NTAPI exReleaseSpinLockExclusiveFromDpcLevel(volatile LONG *lock) { WK_STORE(lock, 0); }
static VOID NTAPI exReleaseSpinLockExclusive(volatile LONG *lock, KIRQL old) { exReleaseSpinLockExclusiveFromDpcLevel(lock); KeLowerIrql(old); }
static VOID NTAPI exReleaseSpinLockSharedFromDpcLevel(volatile LONG *lock) { WhInterlockedFetchAdd(lock, -1); }
static VOID NTAPI exReleaseSpinLockShared(volatile LONG *lock, KIRQL old) { exReleaseSpinLockSharedFromDpcLevel(lock); KeLowerIrql(old); }
static ULONG NTAPI exTryConvertSharedSpinLockExclusive(volatile LONG *lock)
{
    return WhInterlockedCompareExchange(lock, EX_EXCLUSIVE, 1) == 1;
}

/* ------------------------------------------------------- spin lock tests */

static BOOLEAN __fastcall keTestSpinLock(PKSPIN_LOCK lock) { return *(volatile KSPIN_LOCK *)lock == 0; }
/* Uniprocessor kernels do not mark their spin locks at DISPATCH_LEVEL. */
static BOOLEAN __fastcall keTryToAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    return processors() == 1 || !WK_XCHG((volatile LONG *)lock, 1);
}
static WH_QUERY_ACTIVE nativeActiveProcessors;
static const volatile KAFFINITY *activeProcessors;

KAFFINITY WhActiveProcessorMask(BOOLEAN *verified)
{
    KAFFINITY mask = WhActiveMaskValue(nativeActiveProcessors, activeProcessors);
    if (verified) *verified = mask != 0;
    return mask;
}

BOOLEAN WhActiveMaskAvailable(VOID) { return WhActiveProcessorMask(NULL) != 0; }

static KAFFINITY NTAPI keQueryActiveProcessors(VOID)
{
    return WhActiveProcessorMask(NULL);
}

/* ------------------------------------------------------- processor affinity */

/* The system service that binds a thread (no NT 3.1 kernel exports it) and
 * the wait of the arrival loop, resolved once at the host's start. */
typedef NTSTATUS (NTAPI *WH_SET_INFO)(HANDLE, THREADINFOCLASS, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WH_DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
static WH_SET_INFO setInfoThread;
static WH_DELAY delayThread;
typedef VOID (NTAPI *WH_NATIVE_SET_AFFINITY)(KAFFINITY);
typedef VOID (NTAPI *WH_NATIVE_REVERT_AFFINITY)(VOID);
typedef KAFFINITY (NTAPI *WH_SET_THREAD_AFFINITY)(PKTHREAD, KAFFINITY);
static WH_NATIVE_SET_AFFINITY nativeSetAffinity;
static WH_NATIVE_REVERT_AFFINITY nativeRevertAffinity;
static WH_SET_THREAD_AFFINITY setThreadAffinity;
typedef HANDLE (NTAPI *WH_CURRENT_PROCESS_ID)(VOID);
typedef HANDLE (NTAPI *WH_PROCESS_ID)(PEPROCESS);
static WH_CURRENT_PROCESS_ID currentProcessId;
static HANDLE systemProcessId;

typedef struct {
    PKTHREAD Thread;
    WH_AFFINITY_STATE State;
} WH_THREAD_AFFINITY;

static WH_THREAD_AFFINITY affinityRecords[32];
static volatile LONG affinityUntrackedLogged, affinityRestoreLogged, affinitySetterLogged;
static volatile LONG irqlLogged;        /* the above-PASSIVE_LEVEL line, once per boot: the first to count it logs */

/* The processor's number at any IRQL, answered where the kernel lacks the
 * name (design record 0045, section 3.7). On a multiprocessor NT 3.1 or
 * 3.50 whose per-processor flush verified, the index whose recorded PCR fs
 * addresses now (hwdm600.c, WhSmpProcessorNumber; record 0101, amendment
 * for NT 3.1 to 3.51, "Processors"). Otherwise on NT 3.1, whose kit's
 * layout is not read here, 0: its Standard PC HAL has processor 0. */
static ULONG NTAPI keGetCurrentProcessorNumber(VOID)
{
    ULONG mapped;
    if (WhNtVersion < 0x0351 && WhSmpProcessorNumber(&mapped)) return mapped;
    if (WhNtVersion < 0x0350) return 0;
#if defined(_MSC_VER)
    {
        ULONG number = 0;
        /* NT 4.0 DDK ntddk.h, line 4329: KeGetCurrentProcessorNumber reads
         * `movzx eax, _PCR KPCR.Number`; KPCR.Number (line 4128) is the byte
         * at offset 0x51 of the processor control region, which fs addresses
         * on x86. */
        __asm { movzx eax, byte ptr fs:[0x51] }
        __asm { mov number, eax }
        return number;
    }
#else
    {
        unsigned long number;
        __asm__ volatile ("movzbl %%fs:0x51, %0" : "=r"(number));
        return number;
    }
#endif
}

typedef struct { KAFFINITY mask; ULONG last; } WH_ARRIVE;   /* last: the processor the latest look found */
/* One look (section 3.2): the number read at DISPATCH_LEVEL, where the
 * thread cannot move between the read and the test, then back to
 * PASSIVE_LEVEL before any wait. */
static int arriveLook(void *context)
{
    KIRQL old;
    ULONG number;
    ULONG m = ((WH_ARRIVE *)context)->mask;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    number = keGetCurrentProcessorNumber();
    KeLowerIrql(old);
    ((WH_ARRIVE *)context)->last = number;
    return number < 32 && (m >> number) & 1;
}
static void arriveWait(void *context)
{
    LARGE_INTEGER delay;
    (void)context;
    delay.QuadPart = -1;                /* the shortest relative interval */
    if (delayThread) {
        BOOLEAN marked = WhHostOutsideBegin();
        __try {
            delayThread(KernelMode, FALSE, &delay);
        } __finally {
            WhHostOutsideEnd(marked);
        }
    }
}

/* The caller on a processor of the mask, at PASSIVE_LEVEL (section 3.1). */
static VOID NTAPI keSetSystemAffinityThread(KAFFINITY affinity)
{
    ULONG count, waits;
    BOOLEAN known;
    KAFFINITY m;
    NTSTATUS status;
    count = WhProcessorCount(&known);
    if (!known || count == 1) return;   /* one processor, or none known: nothing, as now */
    if (KeGetCurrentIrql() > PASSIVE_LEVEL) {
        if (!irqlLogged && WhInterlockedAdd(&irqlLogged, 1) == 1) {
            WhLog("host: KeSetSystemAffinityThread at IRQL %u, not bound\n", (ULONG)KeGetCurrentIrql());
        }
        return;
    }
    m = affinity & WhAffinityMask(count);
    if (!m) { WhLog("host: KeSetSystemAffinityThread with no running processor (mask %x)\n", affinity); return; }
    if (!setInfoThread) { WhLog("host: KeSetSystemAffinityThread: no ZwSetInformationThread, not bound\n"); return; }
    status = setInfoThread(NtCurrentThread(), ThreadAffinityMask, &m, sizeof(KAFFINITY));
    if (!NT_SUCCESS(status)) { WhLog("host: KeSetSystemAffinityThread bind -> %x\n", status); return; }
    {
        WH_ARRIVE arrive;
        arrive.mask = m;
        arrive.last = 0;
        if (!WhAffinityArrive(arriveLook, arriveWait, &arrive, &waits))
            WhLog("host: KeSetSystemAffinityThread did not arrive on mask %x after %u waits, on processor %u\n", m, waits, arrive.last);
    }
}

typedef struct {
    KIRQL Irql;
    KAFFINITY ArrivalMask;
} WH_AFFINITY_BIND;

static int bindAffinity(void *context, unsigned long affinity, unsigned long *previous)
{
    WH_AFFINITY_BIND *bind = context;
    KIRQL irql = bind->Irql;
    /* NT 3.1 through 4.0 lack the native pair that Windows 2000 exports.
     * These calls at DISPATCH_LEVEL are unreachable on the supported
     * kernels. Keep the exact native path for a kernel offering the pair. */
    if (!affinity) {
        nativeRevertAffinity();
        return TRUE;
    }
    if (nativeSetAffinity && nativeRevertAffinity) {
        nativeSetAffinity(affinity);
        return TRUE;
    }
    /* Checking the owning PID excludes user threads attached to System.
     * The active-mask gate avoids a bugcheck outside System's affinity. */
    if (Wh600AffinitySetter(setThreadAffinity != NULL,
            irql <= DISPATCH_LEVEL && setThreadAffinity &&
            IoGetCurrentProcess() == PsInitialSystemProcess &&
            (!currentProcessId || (systemProcessId && currentProcessId() == systemProcessId)) &&
            (affinity & keQueryActiveProcessors()) == affinity) == WH600_AFFINITY_SET_THREAD) {
        KAFFINITY oldMask = setThreadAffinity(KeGetCurrentThread(), affinity);
        if (previous) *previous = oldMask;
        bind->ArrivalMask = affinity;
        return TRUE;
    }
    if (!affinitySetterLogged && WhInterlockedAdd(&affinitySetterLogged, 1) == 1)
        WhLog("host: no exact thread affinity setter for this call (IRQL %u, mask %x); legacy NT cannot query the thread mask or set it exactly outside System\n",
            (ULONG)irql, affinity);
    return FALSE;
}

/* The state is committed before lowering. Only the non-native setter
 * supplies an arrival mask, and only a PASSIVE caller can wait. */
static void finishAffinityBind(const WH_AFFINITY_BIND *bind, KIRQL outer)
{
    if (bind->Irql < DISPATCH_LEVEL) KeLowerIrql(outer);
    if (bind->Irql == PASSIVE_LEVEL && bind->ArrivalMask) {
        ULONG waits;
        WH_ARRIVE arrive;
        arrive.mask = bind->ArrivalMask;
        arrive.last = 0;
        if (!WhAffinityArrive(arriveLook, arriveWait, &arrive, &waits))
            WhLog("host: KeSetSystemAffinityThread did not arrive on mask %x after %u waits, on processor %u\n",
                arrive.mask, waits, arrive.last);
    }
}

/* Keep a reference so an unmatched entry cannot alias a new thread. */
KAFFINITY WhAffinityChange(KAFFINITY affinity)
{
    KAFFINITY active, saved = 0;
    PKTHREAD thread, release[sizeof(affinityRecords) / sizeof(affinityRecords[0])];
    WH_THREAD_AFFINITY *record = NULL, *current = NULL;
    LARGE_INTEGER poll;
    ULONG i, releases = 0;
    KIRQL old, outer = DISPATCH_LEVEL;
    WH_AFFINITY_BIND bind;
    bind.Irql = KeGetCurrentIrql();
    bind.ArrivalMask = 0;
    if (bind.Irql > DISPATCH_LEVEL) {
        if (!affinitySetterLogged && WhInterlockedAdd(&affinitySetterLogged, 1) == 1)
            WhLog("host: thread affinity set refused above DISPATCH_LEVEL\n");
        return 0;
    }
    active = keQueryActiveProcessors();
    if (active == 1) return 0;
    thread = KeGetCurrentThread();
    poll.QuadPart = 0;
    /* Exclude DPCs on this thread through the state write, without
     * holding WhGlobalLock across the kernel affinity setter. */
    if (bind.Irql < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &outer);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (i = 0; i < sizeof(affinityRecords) / sizeof(affinityRecords[0]); ++i) {
        WH_THREAD_AFFINITY *entry = &affinityRecords[i];
        PKTHREAD saved = entry->Thread;
        /* A thread is signalled on exit. A zero timeout permits polling
         * at DISPATCH_LEVEL while the reference still belongs to the slot. */
        int exited = saved && saved != thread &&
            KeWaitForSingleObject(saved, Executive, KernelMode, FALSE, &poll) == STATUS_SUCCESS;
        int slot = WhAffinitySlot(saved, thread, exited);
        if (slot == WH_AFFINITY_CURRENT) current = entry;
        if (slot == WH_AFFINITY_REAP) {
            release[releases++] = saved;
            entry->Thread = NULL;
        }
        if (!record && !entry->Thread) record = entry;
    }
    /* Reserve before setting affinity. Only this running
     * thread uses the slot's state, and it cannot be reaped. */
    if (!current && record && NT_SUCCESS(ObReferenceObjectByPointer(thread, 0, NULL, KernelMode))) {
        WhZero(&record->State, sizeof(record->State));
        record->Thread = thread;
    } else record = NULL;
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (current || record)
        saved = WhAffinitySet(current ? &current->State : &record->State,
            current == NULL, affinity, affinity && (affinity & active) == affinity,
            nativeSetAffinity && nativeRevertAffinity, bindAffinity, &bind);
    else if (!affinityUntrackedLogged && WhInterlockedAdd(&affinityUntrackedLogged, 1) == 1)
        WhLog("host: no affinity record, set refused\n");
    finishAffinityBind(&bind, outer);
    /* Only callers already at DISPATCH_LEVEL dereference here at that IRQL.
     * The slot held a thread reference and ObDereferenceObject allows
     * DISPATCH_LEVEL (ObDereferenceObject DDI). */
    for (i = 0; i < releases; ++i) ObDereferenceObject(release[i]);
    return saved;
}

void WhAffinityRestore(KAFFINITY affinity)
{
    PKTHREAD thread;
    WH_THREAD_AFFINITY *record = NULL;
    ULONG i;
    KIRQL old, outer = DISPATCH_LEVEL;
    BOOLEAN released = FALSE;
    WH_AFFINITY_BIND bind;
    bind.Irql = KeGetCurrentIrql();
    bind.ArrivalMask = 0;
    if (bind.Irql > DISPATCH_LEVEL) return;
    thread = KeGetCurrentThread();
    if (bind.Irql < DISPATCH_LEVEL) KeRaiseIrql(DISPATCH_LEVEL, &outer);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    for (i = 0; i < sizeof(affinityRecords) / sizeof(affinityRecords[0]); ++i)
        if (affinityRecords[i].Thread == thread) {
            record = &affinityRecords[i];
            break;
        }
    KeReleaseSpinLock(&WhGlobalLock, old);
    if (record && (!record->State.Native || !affinity || (affinity & keQueryActiveProcessors()) == affinity)) {
        if (WhAffinityRevert(&record->State, affinity, bindAffinity, &bind)) {
            KeAcquireSpinLock(&WhGlobalLock, &old);
            record->Thread = NULL;
            KeReleaseSpinLock(&WhGlobalLock, old);
            released = TRUE;
        } else if (!affinity && !affinityRestoreLogged && WhInterlockedAdd(&affinityRestoreLogged, 1) == 1) {
            WhLog("host: final affinity restore refused at IRQL %u (original %x, current %x); record kept\n",
                (ULONG)bind.Irql, record->State.Original, record->State.Current);
        }
    }
    finishAffinityBind(&bind, outer);
    if (released) ObDereferenceObject(thread);
}

VOID NTAPI WhSetHostedSystemAffinityThread(KAFFINITY affinity)
{
    if (WhApproximate600 && WhSystemLevel == WH_LEVEL_600) WhAffinityChange(affinity);
    else keSetSystemAffinityThread(affinity);
}

/* PsCreateSystemThread answered on NT 3.1 to 4.0 (section 3.6): the caller's
 * OBJECT_ATTRIBUTES copied, OBJ_KERNEL_HANDLE cleared there, the kernel's
 * routine then called with the copy. Reached before the kernel's export
 * (hexport.c), the one stated exception. */
typedef NTSTATUS (NTAPI *WH_CREATE_SYSTEM_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID, PKSTART_ROUTINE, PVOID);
/* The forwarding's context: the kernel's routine and the arguments besides
 * the attributes. */
typedef struct {
    WH_CREATE_SYSTEM_THREAD Create;
    PHANDLE Thread;
    ULONG Access;
    HANDLE Process;
    PCLIENT_ID Client;
    PKSTART_ROUTINE Start;
    PVOID Context;
} WH_PS_CREATE_CTX;
static long psCreateCall(void *context, void *attributes)
{
    WH_PS_CREATE_CTX *ctx = (WH_PS_CREATE_CTX *)context;
    return ctx->Create(ctx->Thread, ctx->Access, (POBJECT_ATTRIBUTES)attributes,
                       ctx->Process, ctx->Client, ctx->Start, ctx->Context);
}
static NTSTATUS NTAPI psCreateSystemThread(PHANDLE thread, ULONG access, POBJECT_ATTRIBUTES attributes,
                                           HANDLE process, PCLIENT_ID client, PKSTART_ROUTINE start, PVOID context)
{
    WH_PS_CREATE_CTX ctx;
    ctx.Create = (WH_CREATE_SYSTEM_THREAD)WhSystemRoutine("PsCreateSystemThread");
    ctx.Thread = thread;
    ctx.Access = access;
    ctx.Process = process;
    ctx.Client = client;
    ctx.Start = start;
    ctx.Context = context;
    return (NTSTATUS)WhAttributesForward(ctx.Create ? psCreateCall : NULL, &ctx,
                                         (const WH_OBJECT_ATTRIBUTES *)attributes, WhNtVersion);
}

const WH_EXPORT WhPsCreateOverride[] = {
    { "PsCreateSystemThread", (PVOID)psCreateSystemThread },
    { NULL, NULL }
};

/* The OBJECT_ATTRIBUTES-shaped block the pure header copies is the DDK's. */
typedef char whObjectAttributesFits[sizeof(WH_OBJECT_ATTRIBUTES) == sizeof(OBJECT_ATTRIBUTES) ? 1 : -1];

/* Resolved once at the host's start, after the kernel's version and the
 * processor count are known and before any hosted image's entry runs. */
void WhAffinityInit(void)
{
    WH_PROCESS_ID processId = (WH_PROCESS_ID)WhSystemRoutine("PsGetProcessId");
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    PIMAGE_NT_HEADERS nt = kernel ? WhImageHeaders(kernel->Base) : NULL;
    currentProcessId = (WH_CURRENT_PROCESS_ID)WhSystemRoutine("PsGetCurrentProcessId");
    if (currentProcessId) {
        if (processId) systemProcessId = processId(PsInitialSystemProcess);
        /* DriverEntry runs in a System thread. Use its owning ID when the
         * kernel has no PsGetProcessId. */
        else if (IoGetCurrentProcess() == PsInitialSystemProcess)
            systemProcessId = currentProcessId();
    }
    nativeActiveProcessors = (WH_QUERY_ACTIVE)WhSystemRoutine("KeQueryActiveProcessors");
    activeProcessors = WhSystemData("KeActiveProcessors", sizeof(*activeProcessors));
    if (!activeProcessors && nt) {
        ULONG rva = WhActiveMaskRva(nt->FileHeader.TimeDateStamp, nt->OptionalHeader.CheckSum);
        activeProcessors = WhKernelDataAt(rva, sizeof(*activeProcessors));
    }
    if (!WhActiveMaskAvailable())
        WhLog("host: KeQueryActiveProcessors unavailable: kernel active mask not verified\n");
    setInfoThread = (WH_SET_INFO)WhSystemRoutine("ZwSetInformationThread");
    delayThread = (WH_DELAY)WhSystemRoutine("KeDelayExecutionThread");
    nativeSetAffinity = (WH_NATIVE_SET_AFFINITY)WhSystemRoutine("KeSetSystemAffinityThread");
    nativeRevertAffinity = (WH_NATIVE_REVERT_AFFINITY)WhSystemRoutine("KeRevertToUserAffinityThread");
    setThreadAffinity = (WH_SET_THREAD_AFFINITY)WhSystemRoutine("KeSetAffinityThread");
}

/* ----------------------------------------------------------- stack limits */

/* The x86 stack bounds used by the kernels in design record 0105. */
static VOID NTAPI ioGetStackLimits(PULONG_PTR low, PULONG_PTR high)
{
    ULONG_PTR bottom, top;
    __asm {
        mov eax, fs:[8]
        mov bottom, eax
        mov eax, fs:[4]
        mov top, eax
    }
    *low = bottom;
    *high = top;
}
static PVOID NTAPI ioGetInitialStack(VOID)
{
    PUCHAR thread = currentThread();
    /* Record 0090: the older kernels have no native accessor, and the
     * stack pointer alone cannot give the exact initial stack. See the
     * x86 InitialStack layouts in Geoff Chappell's KTHREAD studies:
     * https://geoffchappell.com/studies/windows/km/ntoskrnl/inc/ntos/ke/kthread/310.htm
     * https://www.geoffchappell.com/studies/windows/km/ntoskrnl/structs/kthread/original.htm */
    ULONG offset = WhNtVersion == 0x0310 ? 0x178 : WhNtVersion == 0x0350 ? 0x168 : 0x18;
    return *(PVOID *)(thread + offset);
}
/* LOGICAL, a full register, in the WDK 7.1 wdm.h. Below DISPATCH_LEVEL, where
 * the page allows the call, the thread's one stack is all there is. */
static ULONG NTAPI ioWithinStackLimits(ULONG_PTR region, SIZE_T size)
{
    ULONG_PTR low, high;
    ioGetStackLimits(&low, &high);
    return Wh600WithinLimits(low, high, region, size);
}

/* --------------------------------------------------------- I/O manager */

static BOOLEAN NTAPI ioForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    BOOLEAN sent;
    if (irp->CurrentLocation <= 1) return FALSE;
    IoCopyCurrentIrpStackLocationToNext(irp);
    WhCallSyncSent(device, irp, &sent);
    if (!sent) {
        /* No wait block: not forwarded, and the IRP still the caller's. */
        irp->IoStatus.Status = STATUS_INSUFFICIENT_RESOURCES;
        irp->IoStatus.Information = 0;
    }
    return sent;
}

typedef struct {
    PIO_COMPLETION_ROUTINE Routine;
    PVOID Context;
    PDEVICE_OBJECT RegisteredDevice;
    WH_DRIVER *Owner;
    BOOLEAN Success, Error, Cancel;
} WH_COMPLETION_EX;

static NTSTATUS NTAPI completionExThunk(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    WH_COMPLETION_EX *completion = context;
    NTSTATUS status = STATUS_SUCCESS;
    /* Keep the I/O manager's callback arguments. The registration device
     * identifies the image to pin even when this device argument is NULL. */
    if (Wh600InvokeCompletion(NT_SUCCESS(irp->IoStatus.Status), irp->Cancel,
            completion->Success, completion->Error, completion->Cancel))
        status = completion->Routine(device, irp, completion->Context);
    else if (irp->PendingReturned && irp->CurrentLocation <= irp->StackCount)
        IoMarkIrpPending(irp);
    ObDereferenceObject(completion->RegisteredDevice);
    WhDropDriverWork(completion->Owner);
    WhFree(completion);
    return status;
}

NTSTATUS NTAPI ioSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp, PIO_COMPLETION_ROUTINE routine,
    PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    typedef NTSTATUS (NTAPI *WH_NATIVE_COMPLETION_EX)(PDEVICE_OBJECT, PIRP, PIO_COMPLETION_ROUTINE,
        PVOID, BOOLEAN, BOOLEAN, BOOLEAN);
    WH_COMPLETION_EX *completion;
    WH_DRIVER *owner;
    NTSTATUS status;
    if (!device || !routine || !irp || irp->CurrentLocation <= 1) return STATUS_INVALID_PARAMETER;
    if (!WhHoldDriverObjectWork(device->DriverObject, &owner)) return STATUS_DELETE_PENDING;
    if (!owner) {
        WH_NATIVE_COMPLETION_EX native = (WH_NATIVE_COMPLETION_EX)WhSystemRoutine("IoSetCompletionRoutineEx");
        if (native) return native(device, irp, routine, context, success, error, cancel);
    }
    completion = WhAlloc(NonPagedPool, sizeof(*completion));
    if (!completion) {
        WhDropDriverWork(owner);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    status = ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) {
        WhFree(completion);
        WhDropDriverWork(owner);
        return status;
    }
    completion->Routine = routine;
    completion->Context = context;
    completion->RegisteredDevice = device;
    completion->Owner = owner;
    completion->Success = success;
    completion->Error = error;
    completion->Cancel = cancel;
    /* Run the thunk even when the driver declined this outcome, so the
     * last stack location needs only its ordinary routine and context. */
    IoSetCompletionRoutine(irp, completionExThunk, completion, TRUE, TRUE, TRUE);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioValidateDeviceIoControlAccess(PIRP irp, ULONG required)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    if (irp->RequestorMode == KernelMode) return STATUS_SUCCESS;
    if (!s->FileObject) return STATUS_ACCESS_DENIED;
    if ((required & FILE_READ_ACCESS) && !s->FileObject->ReadAccess) return STATUS_ACCESS_DENIED;
    if ((required & FILE_WRITE_ACCESS) && !s->FileObject->WriteAccess) return STATUS_ACCESS_DENIED;
    return STATUS_SUCCESS;
}

/* The host's PnP manager enumerates once; there is nothing to re-query. */
static VOID NTAPI ioRequestDeviceEject(PDEVICE_OBJECT device) { (void)device; }

/* Both WDK target notifications are dispatched by the PnP notification
 * thread. The synchronous entry waits for its result at PASSIVE_LEVEL. */
static NTSTATUS NTAPI ioReportTargetDeviceChange(PDEVICE_OBJECT device, PVOID structure)
{
    return WhQueueCustom(device, structure, NULL, NULL, TRUE);
}

static NTSTATUS NTAPI ioReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT device, PVOID structure, PVOID callback, PVOID context)
{
    return WhQueueCustom(device, structure, callback, context, FALSE);
}

/* Store exactly Length bytes plus a terminator. The caller may pass a
 * counted volume name with no terminator in its own buffer (record 0090). */
static NTSTATUS NTAPI ioSetSystemPartition(PUNICODE_STRING volume)
{
    static const WCHAR setup[] = L"\\Registry\\Machine\\System\\Setup";
    PWCHAR name;
    ULONG bytes;
    HANDLE key;
    NTSTATUS status;

    if (!volume || (volume->Length & 1) || volume->Length > volume->MaximumLength ||
        (volume->Length && !volume->Buffer)) return STATUS_INVALID_PARAMETER;
    bytes = volume->Length + sizeof(WCHAR);
    name = WhAlloc(PagedPool, bytes);
    if (!name) return STATUS_INSUFFICIENT_RESOURCES;
    if (volume->Length) WhCopy(name, volume->Buffer, volume->Length);
    name[volume->Length / sizeof(WCHAR)] = 0;
    status = WhOpenKeyAccess(&key, NULL, setup, TRUE, KEY_SET_VALUE);
    if (NT_SUCCESS(status)) {
        status = WhSetValue(key, L"SystemPartition", REG_SZ, name, bytes);
        ZwClose(key);
    }
    WhFree(name);
    return status;
}

typedef NTSTATUS (NTAPI *ZWCREATEEVENT)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, EVENT_TYPE, BOOLEAN);
typedef struct {
    PUNICODE_STRING Name;
    PKEVENT Event;
    HANDLE Handle;
    BOOLEAN Direct;
} WH_NOTIFICATION_EVENT;

static NTSTATUS openImageEvent(PVOID context)
{
    typedef NTSTATUS (NTAPI *OPEN)(PVOID, ULONG, PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);
    WH_NOTIFICATION_EVENT *request = context;
    OPEN open = (OPEN)WhSystemRoutine("ObOpenObjectByPointer");
    if (!open) return STATUS_PROCEDURE_NOT_FOUND;
    return open(request->Event, 0, NULL, EVENT_ALL_ACCESS, NULL, KernelMode, &request->Handle);
}

extern POBJECT_TYPE WhEventType;        /* the host's own, where the kernel exports none (hobjtype.c) */
static NTSTATUS createNotificationEvent(PVOID context)
{
    WH_NOTIFICATION_EVENT *request = context;
    ZWCREATEEVENT create = (ZWCREATEEVENT)WhSystemRoutine("ZwCreateEvent");
    POBJECT_TYPE *type = (POBJECT_TYPE *)WhSystemRoutine("ExEventObjectType");
    OBJECT_ATTRIBUTES attributes;
    HANDLE handle;
    NTSTATUS status;
    /* NT 3.1 exports only NtCreateEvent, whose previous-mode check needs
     * the System thread when the caller came from user mode. */
    if (!create) create = (ZWCREATEEVENT)WhSystemRoutine("NtCreateEvent");
    if (!create) return STATUS_PROCEDURE_NOT_FOUND;
    InitializeObjectAttributes(&attributes, request->Name, OBJ_OPENIF | OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = create(&handle, EVENT_ALL_ACCESS, &attributes, NotificationEvent, TRUE);
    if (!NT_SUCCESS(status)) return status;
    status = ObReferenceObjectByHandle(handle, 0, type ? *type : WhEventType, KernelMode,
        (PVOID *)&request->Event, NULL);
    if (NT_SUCCESS(status)) {
        if (request->Direct) {
            request->Handle = handle;
            ObDereferenceObject(request->Event);
            return STATUS_SUCCESS;
        }
        /* The temporary System handle keeps the name present until the
         * image owns its own handle. */
        status = WhCallOnSystemCaller(openImageEvent, request);
        ObDereferenceObject(request->Event);
    }
    ZwClose(handle);
    return status;
}

static PKEVENT NTAPI ioCreateNotificationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    WH_NOTIFICATION_EVENT request;
    request.Name = name;
    request.Direct = IoGetCurrentProcess() == PsInitialSystemProcess && KeGetCurrentIrql() == PASSIVE_LEVEL;
    if (!NT_SUCCESS(WhRunInSystemWithCaller(createNotificationEvent, &request))) return NULL;
    *handle = request.Handle;
    return request.Event;                /* valid while the image's handle is open */
}

typedef NTSTATUS (NTAPI *PSCREATESYSTEMTHREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PVOID, PVOID, PVOID);
static NTSTATUS NTAPI ioCreateSystemThread(PVOID object, PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES attributes,
                                           HANDLE process, PVOID client, PVOID start, PVOID context)
{
    PSCREATESYSTEMTHREAD create = (PSCREATESYSTEMTHREAD)WhSystemRoutine("PsCreateSystemThread");
    (void)object;
    return create ? create(handle, access, attributes, process, client, start, context) : STATUS_NOT_SUPPORTED;
}

/* ----------------------------------------------- miscellaneous kernel */

static PVOID NTAPI mmPageEntireDriver(PVOID address) { return address; }    /* host images are non-paged */
static VOID NTAPI mmResetDriverPaging(PVOID address) { (void)address; }
/* A DPC's importance only orders its queue; where the system has no such routine (NT 3.1 and 3.5) the DPC keeps the default one, and the layout of its DPC is not written to. */
static VOID NTAPI keSetImportanceDpc(PVOID dpc, ULONG importance) { (void)dpc; (void)importance; }

static PVOID NTAPI psGetCurrentThread(VOID) { return currentThread(); }

static WK_XP_VERSION_FACTS whVersion;
static WCHAR whVersionCsd[128];
static const WCHAR versionCurrent[] = L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion";
static ULONG versionImageBuild;
static volatile LONG versionCachedBuild, versionMissingLogged;
static KSPIN_LOCK versionBuildLock;

PVOID WhXpVersionFallback(void);

static ULONG versionValue(PCWSTR path, PCWSTR name, ULONG expected, PVOID data, ULONG capacity)
{
    UNICODE_STRING keyName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    ULONG type, bytes = capacity;
    NTSTATUS status;
    RtlInitUnicodeString(&keyName, path);
    InitializeObjectAttributes(&attributes, &keyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return 0;
    status = WhQueryValue(key, name, &type, data, &bytes);
    ZwClose(key);
    return NT_SUCCESS(status) && type == expected ? bytes : 0;
}

static ULONG versionTextUnits(const WCHAR *text, ULONG bytes)
{
    ULONG units = 0;
    if (bytes & 1) return 0;
    while (units < bytes / sizeof(*text) && text[units]) ++units;
    return units;
}

static NTSTATUS versionRegistryBuildInSystem(PVOID context)
{
    WCHAR text[128];
    unsigned int *result = context;
    ULONG bytes, build, units;
    bytes = versionValue(versionCurrent, L"CurrentBuildNumber", REG_SZ, text, sizeof(text));
    build = WhVersionBuild(text, versionTextUnits(text, bytes));
    if (!build) {
        bytes = versionValue(versionCurrent, L"CurrentBuild", REG_SZ, text, sizeof(text));
        units = versionTextUnits(text, bytes);
        build = WhVersionBuild(text, units);
        if (!build && WhNtVersion == 0x0310) build = WhVersionBuildLabel(text, units);
    }
    *result = build;
    return STATUS_SUCCESS;
}

static unsigned int versionRegistryBuild(void)
{
    unsigned int build = 0;
    WhRunInSystem(versionRegistryBuildInSystem, &build);
    return build;
}

/* The suite names are matched by the shared table (kernel/wdxpversion.c). */
static USHORT versionSuiteBits(WCHAR *text, ULONG bytes)
{
    WCHAR *item, *end = text + bytes / sizeof(WCHAR);
    USHORT suite = 0;

    *end = 0;
    for (item = text; item < end && *item; item += WhWcsLen(item) + 1)
        suite |= WkXpSuiteBit(item, WhWcsLen(item), 1);
    return suite;
}

static const WCHAR versionProduct[] =
    L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\ProductOptions";

VOID WhNtVersionInit(void)
{
    static const WCHAR windows[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Windows";
    WK_XP_PS_VERSION get;
    const ULONG *kernelBuild;
    WH_MODULE *kernel;
    PIMAGE_NT_HEADERS nt;
    typedef BOOLEAN (NTAPI *GET_PRODUCT)(PULONG);
    GET_PRODUCT getProduct;
    HANDLE key;
    ULONG major = 0, minor = 0, build = 0, suites, packed = 0, bytes, product = 0, type;
    UNICODE_STRING csd = { 0, 0, NULL };
    WCHAR text[256];

    if (WhNtVersion >= 0x0500) return;
    KeInitializeSpinLock(&versionBuildLock);
    get = (WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion");
    if (get) (void)get(&major, &minor, &build, &csd);
    if (!major) {
        major = WhNtVersion >> 8;
        minor = WhNtVersion == 0x0310 ? 10 : WhNtVersion == 0x0350 ? 50 :
                WhNtVersion == 0x0351 ? 51 : 0;
    }
    if (!build) {
        kernelBuild = WhSystemData("NtBuildNumber", sizeof(*kernelBuild));
        if (kernelBuild) build = *kernelBuild & 0x3fff;
    }
    if (!build) {
        kernel = WhFindModule("ntoskrnl.exe");
        nt = kernel ? WhImageHeaders(kernel->Base) : NULL;
        if (nt) versionImageBuild = WhVersionImageBuild(nt->FileHeader.TimeDateStamp,
            nt->OptionalHeader.SizeOfImage, nt->OptionalHeader.CheckSum);
        build = versionRegistryBuild();
        if (build && versionImageBuild) build = versionImageBuild;
    }

    bytes = 0;
    if (csd.Buffer && csd.Length && csd.Length <= csd.MaximumLength && !(csd.Length & 1)) {
        bytes = csd.Length < sizeof(whVersionCsd) ? csd.Length : sizeof(whVersionCsd) - sizeof(WCHAR);
        WhCopy(whVersionCsd, csd.Buffer, bytes);
    }
    if (!bytes)
        bytes = versionValue(versionCurrent, L"CSDVersion", REG_SZ, whVersionCsd, sizeof(whVersionCsd));
    whVersion.Csd = whVersionCsd;
    whVersion.CsdUnits = versionTextUnits(whVersionCsd, bytes);
    bytes = versionValue(windows, L"CSDVersion", REG_DWORD, &packed, sizeof(packed));
    WhVersionServicePack(whVersion.Csd, whVersion.CsdUnits, bytes == sizeof(packed), packed,
                         &whVersion.ServicePackMajor, &whVersion.ServicePackMinor);
    getProduct = (GET_PRODUCT)WhSystemRoutine("RtlGetNtProductType");
    if (getProduct && !getProduct(&product)) product = 0;
    whVersion.ProductType = (UCHAR)product;
    (void)WhNtVersionSuite(&suites);
    if (NT_SUCCESS(WhOpenKey(&key, NULL, versionProduct, FALSE))) {
        bytes = sizeof(text);
        if (NT_SUCCESS(WhQueryValue(key, L"ProductType", &type, text, &bytes)) && type == REG_SZ) {
            product = WhVersionProduct(text, versionTextUnits(text, bytes));
            if (product) whVersion.ProductType = (UCHAR)product;
        }
        bytes = sizeof(text) - sizeof(WCHAR);
        if (NT_SUCCESS(WhQueryValue(key, L"ProductSuite", &type, text, &bytes)) &&
            (type == REG_MULTI_SZ || type == REG_SZ) && !(bytes & 1))
            suites |= versionSuiteBits(text, bytes);
        ZwClose(key);
    }
    /* As in the 6.00 provider, absent product and suite metadata is zero. */
    whVersion.ExtendedAvailable = TRUE;
    whVersion.SuiteMask = (USHORT)suites;
    whVersion.Major = major;
    whVersion.Minor = minor;
    versionCachedBuild = build;
    whVersion.Platform = 2;   /* VER_PLATFORM_WIN32_NT */
}

static BOOLEAN NTAPI psGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    PULONG number = WhResolveImport("ntoskrnl.exe", "NtBuildNumber");   /* host value on NT 3.1 */
    if (major) *major = WhNtVersion >> 8;
    if (minor) *minor = WhNtVersion == 0x0310 ? 10 : WhNtVersion == 0x0350 ? 50 : WhNtVersion == 0x0351 ? 51 : WhNtVersion & 0xff;
    if (build) {
        ULONG exact = WK_LOAD(&versionCachedBuild);
        if (!exact) exact = versionImageBuild;
        *build = exact ? exact : number ? *number & 0x3fff : 0;
    }
    /* The service pack string read at start, as the kernel lends its own. */
    if (csd) {
        csd->Length = (USHORT)(whVersion.CsdUnits * sizeof(WCHAR));
        csd->MaximumLength = !whVersion.Csd ? 0 : whVersion.CsdUnits < sizeof(whVersionCsd) / sizeof(WCHAR) ?
            (USHORT)(csd->Length + sizeof(WCHAR)) : csd->Length;
        csd->Buffer = whVersion.Csd ? whVersionCsd : NULL;
    }
    /* A checked kernel only where NtBuildNumber says so (its top nibble C);
     * the registry text alone cannot tell, so a free build is reported. */
    return (BOOLEAN)(number && (*number & 0xf0000000UL) == 0xc0000000UL);
}

static NTSTATUS NTAPI whRtlGetVersion(WK_XP_VERSION *version)
{
    if (WhNtVersion < 0x0500) {
        WK_XP_VERSION_FACTS facts = whVersion;
        ULONG cached = WK_LOAD(&versionCachedBuild);
        BOOLEAN passive;
        if (!version || (version->Size != sizeof(*version) && version->Size != sizeof(WK_XP_VERSION_EX)))
            return STATUS_INVALID_PARAMETER;
        passive = KeGetCurrentIrql() == PASSIVE_LEVEL;
        facts.Build = WhVersionResolveBuild(cached, versionImageBuild,
            passive ? versionRegistryBuild : NULL);
        if (!facts.Build) {
            if (!WK_XCHG(&versionMissingLogged, TRUE))
                WhLog("host: RtlGetVersion/RtlVerifyVersionInfo: kernel build unavailable\n");
            return STATUS_NOT_SUPPORTED;
        }
        /* An image-only answer at elevated IRQL leaves the registry retry
         * available when a caller gets to PASSIVE_LEVEL. */
        if (!cached && passive) {
            KIRQL old;
            KeAcquireSpinLock(&versionBuildLock, &old);
            if (versionCachedBuild) facts.Build = versionCachedBuild;
            else versionCachedBuild = facts.Build;
            KeReleaseSpinLock(&versionBuildLock, old);
        }
        return WkXpGetVersion(&facts, version);
    }
    return WkXpNtGetVersion((WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion"), version, 0, 0, FALSE, 0);
}

typedef struct {
    WK_XP_VERSION Basic;
    ULONG Product;
    USHORT Suite;
} WH_VERSION600_FACTS;

static NTSTATUS version600RegistryInSystem(PVOID context)
{
    WH_VERSION600_FACTS *facts = context;
    HANDLE key;
    WCHAR text[256];
    ULONG type, bytes, recordedProduct;

    if (NT_SUCCESS(WhOpenKey(&key, NULL,
            L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion", FALSE))) {
        bytes = sizeof(facts->Basic.Csd) - sizeof(WCHAR);
        if (NT_SUCCESS(WhQueryValue(key, L"CSDVersion", &type, text, &bytes)) &&
            type == REG_SZ && bytes % sizeof(WCHAR) == 0) {
            text[bytes / sizeof(WCHAR)] = 0;
            WhZero(facts->Basic.Csd, sizeof(facts->Basic.Csd));
            WhCopy(facts->Basic.Csd, text, bytes);
        }
        ZwClose(key);
    }
    if (NT_SUCCESS(WhOpenKey(&key, NULL,
            L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\ProductOptions", FALSE))) {
        bytes = sizeof(text) - sizeof(WCHAR);
        if (NT_SUCCESS(WhQueryValue(key, L"ProductType", &type, text, &bytes)) &&
            type == REG_SZ && bytes % sizeof(WCHAR) == 0) {
            text[bytes / sizeof(WCHAR)] = 0;
            recordedProduct = Wh600ProductType(text);
            if (recordedProduct) facts->Product = recordedProduct;
        }
        bytes = sizeof(text) - sizeof(WCHAR);
        if (NT_SUCCESS(WhQueryValue(key, L"ProductSuite", &type, text, &bytes)) &&
            (type == REG_MULTI_SZ || type == REG_SZ) && bytes % sizeof(WCHAR) == 0) {
            facts->Suite = versionSuiteBits(text, bytes);
        }
        ZwClose(key);
    }
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WhRtlGetVersion600(WK_XP_VERSION *version)
{
    typedef BOOLEAN (NTAPI *GET_PRODUCT)(PULONG);
    WH_VERSION600_FACTS facts;
    WK_XP_VERSION_EX *extended;
    GET_PRODUCT getProduct;
    WK_XP_PS_VERSION get;
    NTSTATUS status;

    if (WhNtVersion < 0x0500) return whRtlGetVersion(version);

    get = (WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion");
    if (!version || version->Size != sizeof(WK_XP_VERSION_EX))
        return WkXpNtGetVersion(get, version, 0, 0, FALSE, 0);
    facts.Basic.Size = sizeof(facts.Basic);
    status = WkXpNtGetVersion(get, &facts.Basic, 0, 0, FALSE, 0);
    if (!NT_SUCCESS(status)) return status;
    facts.Product = 0;
    facts.Suite = 0;
    getProduct = (GET_PRODUCT)WhSystemRoutine("RtlGetNtProductType");
    if (getProduct && !getProduct(&facts.Product)) facts.Product = 0;
    if (KeGetCurrentIrql() == PASSIVE_LEVEL)
        WhRunInSystem(version600RegistryInSystem, &facts);

    facts.Basic.Size = sizeof(WK_XP_VERSION_EX);
    extended = (WK_XP_VERSION_EX *)version;
    extended->Basic = facts.Basic;
    Wh600ServicePack(facts.Basic.Csd, &extended->ServicePackMajor, &extended->ServicePackMinor);
    extended->SuiteMask = facts.Suite;
    extended->ProductType = (UCHAR)facts.Product;
    extended->Reserved = 0;
    return STATUS_SUCCESS;
}

#endif

static BOOLEAN psVersionFields(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd,
                               ULONG number)
{
    if (major) *major = WhNtVersion >> 8;
    if (minor) *minor = WhNtVersion == 0x0310 ? 10 : WhNtVersion == 0x0350 ? 50 : WhNtVersion == 0x0351 ? 51 : WhNtVersion & 0xff;
    if (build) *build = number;
    if (csd) csd->Length = 0;
    return FALSE;                      /* free build */
}

#ifdef WH_LINK_HOST_TEST
static ULONG psBuildNumber(void)
{
    PULONG number = WhResolveImport("ntoskrnl.exe", "NtBuildNumber");   /* host value on NT 3.1 */
    return number ? *number & 0x3fff : 0;
}

static BOOLEAN NTAPI psGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    return psVersionFields(major, minor, build, csd, psBuildNumber());
}

static NTSTATUS NTAPI whRtlGetVersion(WK_XP_VERSION *version)
{
    return WkXpNtGetVersion((WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion"), version, 0, 0, FALSE, 0);
}

#endif

static WK_XP_PS_VERSION wdfLdrPsVersion;
static ULONG wdfLdrBuildNumber;

static BOOLEAN NTAPI WhWdfLdrPsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    BOOLEAN checked;
    if (wdfLdrPsVersion == psGetVersion)
        checked = psVersionFields(major, minor, build, csd, wdfLdrBuildNumber);
    else
        checked = wdfLdrPsVersion(major, minor, build, csd);
    if (major) *major = WH_WDFLDR_VERSION >> 8;
    if (minor) *minor = WH_WDFLDR_VERSION & 0xff;
    return checked;
}

PVOID WhBindWdfLdrPsGetVersion(PVOID address)
{
    WK_XP_PS_VERSION get = address ? (WK_XP_PS_VERSION)address : psGetVersion;
    ULONG number = 0;
    KIRQL old;

    /* Freeze the provider before publishing the IAT entry. The host fallback
     * needs its build number captured here too, while the resolver can page in
     * export data. Both values stay valid for the lifetime of WDMHOST. */
    if (get == psGetVersion) (void)psGetVersion(NULL, NULL, &number, NULL);
    KeAcquireSpinLock(&WhGlobalLock, &old);
    if (!wdfLdrPsVersion) {
        wdfLdrBuildNumber = number;
        wdfLdrPsVersion = get;
    }
    KeReleaseSpinLock(&WhGlobalLock, old);
    return (PVOID)WhWdfLdrPsGetVersion;
}

/* The basic provider from the kernel's PsGetVersion, which wdfldr.sys is
 * told through as 5.0 (WhWdfLdrBasicRtlGetVersion). */
PVOID WhWdfXpVersionFallback(void)
{
    return WhSystemRoutine("PsGetVersion") ? (PVOID)whRtlGetVersion : NULL;
}

static NTSTATUS wdfLdrRtlVersion(WK_XP_GET_VERSION get, WK_XP_VERSION *version)
{
    NTSTATUS status = get(version);
    if (NT_SUCCESS(status)) {
        version->Major = WH_WDFLDR_VERSION >> 8;
        version->Minor = WH_WDFLDR_VERSION & 0xff;
    }
    return status;
}

NTSTATUS NTAPI WhWdfLdrRtlGetVersion(WK_XP_VERSION *version)
{
    return wdfLdrRtlVersion(WhRtlGetVersion600, version);
}

NTSTATUS NTAPI WhWdfLdrXpRtlGetVersion(WK_XP_VERSION *version)
{
    WK_XP_GET_VERSION get = (WK_XP_GET_VERSION)WhXpVersionFallback();
    return get ? wdfLdrRtlVersion(get, version) : STATUS_NOT_SUPPORTED;
}

NTSTATUS NTAPI WhWdfLdrBasicRtlGetVersion(WK_XP_VERSION *version)
{
    return wdfLdrRtlVersion(whRtlGetVersion, version);
}

#ifndef WH_LINK_HOST_TEST
static WK_XP_CONDITIONS NTAPI whVerSetConditionMask(WK_XP_CONDITIONS mask, ULONG type, UCHAR condition)
{
    if (WhNtVersion < 0x0500) return WhVersionSetCondition(mask, type, condition);
    return WkXpSetCondition(mask, type, condition);
}

static NTSTATUS NTAPI whRtlVerifyVersionInfo(const WK_XP_VERSION_EX *wanted, ULONG types,
                                            WK_XP_CONDITIONS mask)
{
    WK_XP_VERSION_EX current = { 0 };
    NTSTATUS status;
    if (WhNtVersion < 0x0500) {
        if (!types) return STATUS_INVALID_PARAMETER;
        current.Basic.Size = sizeof(current);
        status = whRtlGetVersion(&current.Basic);
        return NT_SUCCESS(status) ? WhVersionCheck(&current, wanted, types, mask) : status;
    }
    if (WhApproximate600 && WhSystemLevel == WH_LEVEL_600) {
        current.Basic.Size = sizeof(current);
        status = WhRtlGetVersion600(&current.Basic);
        return NT_SUCCESS(status) ? Wh600VerifyVersion(&current, wanted, types, mask) : status;
    }
    current.Basic.Size = sizeof(current.Basic);
    status = whRtlGetVersion(&current.Basic);
    return NT_SUCCESS(status) ? WkXpVerifyBasicVersion(&current.Basic, wanted, types, mask) : status;
}

PVOID WhXpConditionMask(void)
{
    return (PVOID)whVerSetConditionMask;
}

PVOID WhXpVersionFallback(void)
{
    if (WhNtVersion < 0x0500)
        return whVersion.Major ? (PVOID)whRtlGetVersion : NULL;
    return WhSystemRoutine("PsGetVersion") ? (PVOID)whRtlGetVersion : NULL;
}

PVOID WhXpVerifyVersionFallback(void)
{
    return WhXpVersionFallback() ? (PVOID)whRtlVerifyVersionInfo : NULL;
}

typedef VOID (NTAPI *EXRAISESTATUS)(NTSTATUS);
static VOID NTAPI probeForRead(const volatile VOID *address, SIZE_T length, ULONG alignment)
{
    EXRAISESTATUS raise = (EXRAISESTATUS)WhSystemRoutine("ExRaiseStatus");
    ULONG_PTR a = (ULONG_PTR)address;
    const ULONG *limit = WhSystemData("MmUserProbeAddress", sizeof(ULONG));
    if (!length) return;
    if (alignment > 1 && (a & (alignment - 1))) { if (raise) raise(STATUS_DATATYPE_MISALIGNMENT); return; }
    if (a + length < a || a + length > (limit ? *limit : 0x7fff0000UL)) { if (raise) raise(STATUS_ACCESS_VIOLATION); }
}

/* The CPUID leaves and CR4 the shared core (kernel/wdmcpu.c) answers from,
 * read once per call: the ID flag of EFLAGS toggled says the processor has
 * CPUID, and CR4 is read only then. */
static void cpuInfo(WK_CPU_INFO *info)
{
    ULONG before = 0, after = 0, max = 0, features = 0, featuresEcx = 0, extended = 0, cr4val = 0, signature = 0;
    info->Features = 0;
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->Cr4 = 0;
    info->Signature = 0;
#if defined(_MSC_VER)
    /* EFLAGS.ID toggled: the processor has CPUID if the bit takes. */
    __asm { pushfd }
    __asm { pop eax }
    __asm { mov ecx, eax }
    __asm { xor eax, 0x200000 }
    __asm { push eax }
    __asm { popfd }
    __asm { pushfd }
    __asm { pop eax }
    __asm { push ecx }
    __asm { popfd }
    __asm { mov before, ecx }
    __asm { mov after, eax }
    if (!((before ^ after) & 0x200000)) return;
    /* The maximum leaf, then leaf 1's EDX and ECX. CPUID as its two bytes,
     * with EBX saved. MSVC cannot see the emitted writes, so the
     * parsed setup also marks EAX, ECX and EDX as clobbered. */
    __asm { push ebx }
    __asm { xor eax, eax }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max < 1) return;
    __asm { push ebx }
    __asm { mov eax, 1 }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { mov features, edx }
    __asm { mov featuresEcx, ecx }
    __asm { mov signature, eax }
    __asm { pop ebx }
    info->Features = features;
    info->Signature = signature;
    info->FeaturesEcx = featuresEcx;
    /* The extended leaf, where the processor has one. */
    __asm { push ebx }
    __asm { mov eax, 0x80000000 }
    __asm { xor ecx, ecx }
    __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max >= 0x80000001UL) {
        __asm { push ebx }
        __asm { mov eax, 0x80000001 }
        __asm { xor ecx, ecx }
        __asm { xor edx, edx } __asm { _emit 0x0f } __asm { _emit 0xa2 }
        __asm { mov extended, edx }
        __asm { pop ebx }
        info->Extended = extended;
    }
    /* CR4 exists where leaf 1 reports one of the features it controls (VME,
     * DE, PSE or PAE); a 486 with CPUID may have none, and MOV from CR4 is
     * then an invalid opcode. Reload the leaf 1 bits from memory. */
    if (*(volatile ULONG *)&info->Features & 0x4EUL) {
        /* MSVC 6.0 cannot parse MOV EAX, CR4 or see its emitted write. */
        __asm { xor eax, eax } __asm { _emit 0x0f } __asm { _emit 0x20 } __asm { _emit 0xe0 }
        __asm { mov cr4val, eax }
        info->Cr4 = cr4val;
    }
#else
    {
        unsigned long ecx = 0;
        __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                          : "=&r"(before), "=&r"(after) : : "cc");
        if (!((before ^ after) & 0x200000)) return;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0) : "ebx", "ecx", "edx");
        if (max < 1) return;
        __asm__ volatile ("cpuid" : "=a"(max), "=d"(info->Features), "+c"(ecx) : "0"(1) : "ebx");
        info->FeaturesEcx = ecx;
        info->Signature = max;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0x80000000) : "ebx", "ecx", "edx");
        if (max >= 0x80000001U) {
            ecx = 0;
            __asm__ volatile ("cpuid" : "=a"(max), "=d"(info->Extended), "+c"(ecx)
                              : "0"(0x80000001) : "ebx");
        }
        if (info->Features & 0x4EUL) __asm__ volatile ("movl %%cr4, %0" : "=r"(info->Cr4));
    }
#endif
}

/* CPUID leaf 1 EAX, 0 on a processor without CPUID (record 0181, section 4.7). */
ULONG WhProcessorSignature(VOID)
{
    WK_CPU_INFO info;
    cpuInfo(&info);
    return info.Signature;
}

static BOOLEAN NTAPI exIsProcessorFeaturePresent(ULONG feature)
{
    WK_CPU_INFO info;
    cpuInfo(&info);
    info.IntelSignature = 0;
    WkCpuSystemState(&info);
    return (BOOLEAN)WkCpuFeature(feature, &info);
}

/* ExUuidCreate on NT 3.1 to 4.0, which lack it (NT 5.0 has it): the
 * portable core over the system time, the clock sequence kept under
 * HKEY_LOCAL_MACHINE\Software\WINWDM as UuidSequenceNumber (a REG_DWORD
 * written here and flushed, as XP's kernel keeps its own), and the
 * performance counter and tick count as the start's entropy. */
#undef KeQueryTickCount
NTKERNELAPI VOID NTAPI KeQueryTickCount(PLARGE_INTEGER count);

static int uuidSequence(unsigned long *sequence, int write)
{
    static const WCHAR path[] = L"\\Registry\\Machine\\Software\\WINWDM";
    UNICODE_STRING keyName, valueName;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    NTSTATUS status;
    union { KEY_VALUE_PARTIAL_INFORMATION Info; ULONG Storage[4]; } result;
    ULONG bytes;

    RtlInitUnicodeString(&keyName, path);
    RtlInitUnicodeString(&valueName, L"UuidSequenceNumber");
    InitializeObjectAttributes(&attributes, &keyName, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = write ? WhCreateKey(&key, KEY_SET_VALUE, &attributes, 0, NULL, REG_OPTION_NON_VOLATILE, NULL)
                   : ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return 0;
    if (write) {
        status = WhSetValueKey(key, &valueName, 0, REG_DWORD, sequence, sizeof(*sequence));
        if (NT_SUCCESS(status)) status = WhFlushKey(key);
    } else {
        status = ZwQueryValueKey(key, &valueName, KeyValuePartialInformation, &result, sizeof(result), &bytes);
        if (NT_SUCCESS(status) && (result.Info.Type != REG_DWORD || result.Info.DataLength != sizeof(*sequence)))
            status = STATUS_OBJECT_TYPE_MISMATCH;
        if (NT_SUCCESS(status)) *sequence = *(const ULONG *)result.Info.Data;
    }
    ZwClose(key);
    return NT_SUCCESS(status);
}

static int uuidRead(unsigned long *sequence) { return uuidSequence(sequence, 0); }
static int uuidWrite(unsigned long sequence) { return uuidSequence(&sequence, 1); }

static void uuidClock(unsigned long *low, unsigned long *high)
{
    LARGE_INTEGER now;
    KeQuerySystemTime(&now);
    *low = now.LowPart;
    *high = (unsigned long)now.HighPart;
}

static void uuidSample(WK_UUID_ENTROPY *entropy)
{
    LARGE_INTEGER counter = KeQueryPerformanceCounter(NULL), ticks;
    KeQueryTickCount(&ticks);
    entropy->Low[0] = counter.LowPart;
    entropy->High[0] = (unsigned long)counter.HighPart;
    entropy->Low[1] = ticks.LowPart;
    entropy->High[1] = (unsigned long)ticks.HighPart;
    entropy->Low[2] = (unsigned long)(ULONG_PTR)currentThread();
    entropy->High[2] = (unsigned long)(ULONG_PTR)&counter;
}

#include "huuid.h"

static LONGLONG FASTCALL compareExchange64(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    return WkCcCompareExchange64(destination, *exchange, *comparand);
}

PVOID WhXpCompareExchange64(VOID)
{
    return exIsProcessorFeaturePresent(WK_PF_COMPARE_EXCHANGE_DOUBLE) ?
        (PVOID)compareExchange64 : NULL;
}

static LONG FASTCALL exfi386InterlockedDecrementLong(PLONG value)
{
    LONG result = WhInterlockedAdd(value, -1);
    /* XP DDK ntddk.h:6782-6802 encodes the result in the x86 SF/ZF bits. */
    return result < 0 ? 0x8000 : result == 0 ? 0x4000 : 0;
}

PVOID WhXpDecrementLongFallback(VOID)
{
    return (PVOID)exfi386InterlockedDecrementLong;
}

static BOOLEAN NTAPI keRegisterBugCheckCallback(PKBUGCHECK_CALLBACK_RECORD record, PVOID routine, PVOID buffer, ULONG length, PUCHAR component)
{
    /* The NT 3.1 bug check path has no host registration entry point. */
    (void)record; (void)routine; (void)buffer; (void)length; (void)component;
    return FALSE;
}
static BOOLEAN NTAPI keDeregisterBugCheckCallback(PKBUGCHECK_CALLBACK_RECORD record)
{
    (void)record;
    return FALSE;
}

typedef VOID (NTAPI *WH_RAISE_STATUS)(NTSTATUS);

static VOID xpRaiseStatus(NTSTATUS status)
{
    WH_RAISE_STATUS raise = (WH_RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(status);
    KeBugCheckEx(0x1e, (ULONG)status, 0, 0, 0);
}

static VOID NTAPI xpRaiseAccessViolation(VOID)
{
    xpRaiseStatus(STATUS_ACCESS_VIOLATION);
}

static VOID NTAPI xpRaiseDatatypeMisalignment(VOID)
{
    xpRaiseStatus(STATUS_DATATYPE_MISALIGNMENT);
}

PVOID WhXpRaiseLookup(const char *name)
{
    PVOID address = NULL;
    if (!WhStrICmp(name, "ExRaiseAccessViolation")) address = (PVOID)xpRaiseAccessViolation;
    if (!WhStrICmp(name, "ExRaiseDatatypeMisalignment")) address = (PVOID)xpRaiseDatatypeMisalignment;
    return address && WhSystemRoutine("ExRaiseStatus") ? address : NULL;
}

#include "hxpframe.h"
PVOID WhXpNt4RangeFallback(VOID);
#include "../kernel/wdxpframe.h"
#include "hxpuserframe.h"

typedef VOID (NTAPI *STACK_LIMITS)(PULONG_PTR, PULONG_PTR);
static const WH_USER_FRAME_LAYOUT *frameLayout;
static STACK_LIMITS frameStackLimits;
static ULONG_PTR frameSystemStart = 0x80000000UL;

VOID WhXpFrameInit(VOID)
{
    PULONG_PTR systemStart = (PULONG_PTR)WhSystemData("MmSystemRangeStart", sizeof(*systemStart));
    if (!systemStart) systemStart = (PULONG_PTR)WhXpNt4RangeFallback();
    /* Keep the value and routine in resident host data for raised-IRQL walks. */
    frameSystemStart = systemStart ? *systemStart : 0x80000000UL;
    frameStackLimits = (STACK_LIMITS)WhSystemRoutine("IoGetStackLimits");
    frameLayout = qualifiedUserFrame();
}

/* XP DDK ntddk.h declares this as NTAPI. EAX conveys the status in the
 * breakpoint context. Calling DbgBreakPoint would lose that register. */
__declspec(naked) static VOID NTAPI dbgBreakPointWithStatus(ULONG status)
{
    __asm {
        mov eax, [esp + 4]
        int 3
        ret 4
    }
}

#pragma optimize("y", off)
static ULONG NTAPI xpWalkFrameChain(PVOID *callers, ULONG count, ULONG flags)
{
    ULONG_PTR low = 0, high = 0, frame;
    ULONG irql = KeGetCurrentIrql();
    volatile ULONG walked = 0;

    if (!count || !whFrameWalkAllowed(frameLayout, flags, irql))
        return 0;
    __asm { mov frame, ebp }
    __try {
        if (flags == 1) {
            walked = walkNtUserFrames(frameLayout, frame, frameSystemStart, callers, count);
            return walked;
        }
        if (irql <= APC_LEVEL && frameStackLimits) frameStackLimits(&low, &high);
        if (!WkXpFrameFits(frame, low, high) && !readNtPcrStack(frame, &low, &high))
            return 0;
        walked = WkXpWalkFrames(frame, low, high, frameSystemStart,
                                0, callers, count, WkXpReadFrame, NULL);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return walked;
}
#pragma optimize("y", on)

PVOID WhXpFrameLookup(VOID)
{
    return (PVOID)xpWalkFrameChain;
}

#include "../kernel/wdxpkd.h"

static WK_XP_KD_PAIR nativeDebugger;
static const volatile BOOLEAN *debuggerEnabled, *debuggerAbsent;

static PVOID lookupDebugger(PVOID owner, const char *name)
{
    return WhModuleExport(owner, name, 0, FALSE);
}

VOID WhXpDebuggerInit(VOID)
{
    /* Export lookup can fault in the kernel's export directory. Capture
     * the native pair before hosted drivers can call it at raised IRQL. */
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    if (kernel) WkXpKdCapture(&nativeDebugger, lookupDebugger, kernel);
    debuggerEnabled = WhSystemData("KdDebuggerEnabled", sizeof(BOOLEAN));
    debuggerAbsent = WhSystemData("KdDebuggerNotPresent", sizeof(BOOLEAN));
}

/* NT 3.1 to 4.0 export no pair: no debugger control to report. */
static NTSTATUS setNativeDebugger(BOOLEAN enable)
{
    if (!nativeDebugger.Enable || !nativeDebugger.Disable) return STATUS_NOT_SUPPORTED;
    return WkXpKdCall(&nativeDebugger, enable);
}
static NTSTATUS NTAPI kdDisableDebugger(VOID) { return setNativeDebugger(FALSE); }
static NTSTATUS NTAPI kdEnableDebugger(VOID) { return setNativeDebugger(TRUE); }
static NTSTATUS NTAPI kdChangeOption(ULONG option, ULONG inLength, PVOID in, ULONG outLength, PVOID out, PULONG outNeeded)
{
    if (outNeeded) *outNeeded = 0;
    return Wh600KdOption((BOOLEAN)(debuggerEnabled && *debuggerEnabled), option, inLength, in, outLength, out);
}
/* The kernel's own last word. The host cannot ask the debugger's machine. */
static BOOLEAN NTAPI kdRefreshDebuggerNotPresent(VOID) { return Wh600NoDebugger(debuggerEnabled, debuggerAbsent); }
static ULONG NTAPI vDbgPrintEx(ULONG component, ULONG level, PCCH format, va_list args)
{ return WhLogExV(NULL, component, level, format, args); }
static ULONG NTAPI vDbgPrintExWithPrefix(PCCH prefix, ULONG component, ULONG level, PCCH format, va_list args)
{ return WhLogExV(prefix, component, level, format, args); }

/* ------------------------------------------------------------------ RTL */

static NTSTATUS NTAPI rtlInitStringEx(PSTRING s, PCSZ text)
{
    SIZE_T n = text ? WhStrLen(text) : 0;
    if (n > 0xfffe) return STATUS_NAME_TOO_LONG;
    s->Buffer = (PCHAR)text;
    s->Length = (USHORT)n;
    s->MaximumLength = (USHORT)(text ? n + 1 : 0);
    return STATUS_SUCCESS;
}

static NTSTATUS toUnicode(ULONGLONG value, ULONG base, PUNICODE_STRING out)
{
    WCHAR digits[66];
    ULONG n = 0, i;
    if (!base) base = 10;
    if (base != 2 && base != 8 && base != 10 && base != 16) return STATUS_INVALID_PARAMETER;
    do {
        ULONG d = (ULONG)(value % base);
        digits[n++] = (WCHAR)(d < 10 ? '0' + d : 'A' + d - 10);
        value /= base;
    } while (value && n < 64);
    if ((n + 1) * 2 > out->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < n; ++i) out->Buffer[i] = digits[n - 1 - i];
    out->Buffer[n] = 0;
    out->Length = (USHORT)(n * 2);
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI rtlInt64ToUnicodeString(ULONGLONG value, ULONG base, PUNICODE_STRING out) { return toUnicode(value, base, out); }
static NTSTATUS NTAPI rtlIntPtrToUnicodeString(ULONG_PTR value, ULONG base, PUNICODE_STRING out) { return toUnicode(value, base, out); }

static NTSTATUS NTAPI rtlHashUnicodeString(PCUNICODE_STRING s, BOOLEAN insensitive, ULONG algorithm, PULONG hash)
{
    ULONG h = 0, i;
    if (!s || !hash || algorithm > 1) return STATUS_INVALID_PARAMETER;   /* 0 default, 1 X65599 */
    for (i = 0; i < s->Length / 2u; ++i) {
        WCHAR c = s->Buffer[i];
        if (insensitive) c = RtlUpcaseUnicodeChar(c);
        h = h * 65599 + c;
    }
    *hash = h;
    return STATUS_SUCCESS;
}

static const UCHAR guidOrder[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };
static NTSTATUS NTAPI rtlStringFromGUID(const GUID *g, PUNICODE_STRING out)
{
    static const char hex[] = "0123456789ABCDEF";
    const UCHAR *b = (const UCHAR *)g;
    PWCHAR p;
    ULONG i, n = 0;
    out->Length = 38 * sizeof(WCHAR);
    out->MaximumLength = 39 * sizeof(WCHAR);
    out->Buffer = p = ExAllocatePool(PagedPool, out->MaximumLength);
    if (!p) return STATUS_NO_MEMORY;
    p[n++] = '{';
    for (i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) p[n++] = '-';
        p[n++] = (WCHAR)hex[b[guidOrder[i]] >> 4];
        p[n++] = (WCHAR)hex[b[guidOrder[i]] & 15];
    }
    p[n++] = '}';
    p[n] = 0;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI rtlGUIDFromString(PCUNICODE_STRING s, GUID *g)
{
    UCHAR b[16];
    ULONG i, n = 1;
    if (s->Length != 38 * 2 || s->Buffer[0] != '{' || s->Buffer[37] != '}') return STATUS_INVALID_PARAMETER;
    for (i = 0; i < 16; ++i) {
        int k, v = 0;
        if (i == 4 || i == 6 || i == 8 || i == 10) { if (s->Buffer[n++] != '-') return STATUS_INVALID_PARAMETER; }
        for (k = 0; k < 2; ++k) {
            WCHAR c = s->Buffer[n++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return STATUS_INVALID_PARAMETER;
        }
        b[guidOrder[i]] = (UCHAR)v;
    }
    WhCopy(g, b, 16);
    return STATUS_SUCCESS;
}

/* Preserve the legacy descriptor behavior below WDM 6.00. The opt-in
 * providers in hcov2b.c use the Windows 7 rules for type, flags and status. */
/* Large memory descriptors (CM_RESOURCE_MEMORY_LARGE_40/48/64). */
static ULONG largeShift(USHORT flags) { return flags & 0x200 ? 8 : flags & 0x400 ? 16 : flags & 0x800 ? 32 : 0; }
static ULONGLONG NTAPI rtlCmDecodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR d, PULONGLONG start)
{
    ULONG shift = d->Type == CmResourceTypeMemoryLarge ? largeShift(d->Flags) : 0;
    if (start) *start = (ULONGLONG)d->u.Memory.Start.QuadPart;
    if (d->Type != CmResourceTypeMemory && d->Type != CmResourceTypePort && d->Type != CmResourceTypeMemoryLarge) return 0;
    return (ULONGLONG)d->u.Memory.Length << shift;
}
static NTSTATUS NTAPI rtlCmEncodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR d, UCHAR type, ULONGLONG length, ULONGLONG start)
{
    ULONG shift = 0;
    d->Type = type;
    d->u.Memory.Start.QuadPart = (LONGLONG)start;
    if (type == CmResourceTypeMemoryLarge) {
        d->Flags &= ~0xe00;
        if (length < (WK_U64C(1) << 40)) { d->Flags |= 0x200; shift = 8; }
        else if (length < (WK_U64C(1) << 48)) { d->Flags |= 0x400; shift = 16; }
        else { d->Flags |= 0x800; shift = 32; }
        if (length & ((WK_U64C(1) << shift) - 1)) return STATUS_INVALID_PARAMETER;
    } else if (length > WK_U64C(0xffffffff)) return STATUS_INVALID_PARAMETER;
    d->u.Memory.Length = (ULONG)(length >> shift);
    return STATUS_SUCCESS;
}
static ULONGLONG NTAPI rtlIoDecodeMemIoResource(PIO_RESOURCE_DESCRIPTOR d, PULONGLONG alignment, PULONGLONG minimum, PULONGLONG maximum)
{
    ULONG shift = d->Type == CmResourceTypeMemoryLarge ? largeShift(d->Flags) : 0;
    if (alignment) *alignment = (ULONGLONG)d->u.Memory.Alignment << shift;
    if (minimum) *minimum = (ULONGLONG)d->u.Memory.MinimumAddress.QuadPart;
    if (maximum) *maximum = (ULONGLONG)d->u.Memory.MaximumAddress.QuadPart;
    return (ULONGLONG)d->u.Memory.Length << shift;
}
static NTSTATUS NTAPI rtlIoEncodeMemIoResource(PIO_RESOURCE_DESCRIPTOR d, UCHAR type, ULONGLONG length, ULONGLONG alignment,
                                               ULONGLONG minimum, ULONGLONG maximum)
{
    ULONG shift = 0;
    d->Type = type;
    if (type == CmResourceTypeMemoryLarge) {
        d->Flags &= ~0xe00;
        if (length < (WK_U64C(1) << 40)) { d->Flags |= 0x200; shift = 8; }
        else if (length < (WK_U64C(1) << 48)) { d->Flags |= 0x400; shift = 16; }
        else { d->Flags |= 0x800; shift = 32; }
    } else if (length > WK_U64C(0xffffffff) || alignment > WK_U64C(0xffffffff)) return STATUS_INVALID_PARAMETER;
    d->u.Memory.Length = (ULONG)(length >> shift);
    d->u.Memory.Alignment = (ULONG)(alignment >> shift);
    d->u.Memory.MinimumAddress.QuadPart = (LONGLONG)minimum;
    d->u.Memory.MaximumAddress.QuadPart = (LONGLONG)maximum;
    return STATUS_SUCCESS;
}

/* ----------------------------------------- Plug and Play notification */

static BOOLEAN sameGuid(const GUID *a, const GUID *b)
{
    const ULONG *x = (const ULONG *)a, *y = (const ULONG *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

/* The registrations and their calls are the shared ones (kernel/wdmnotify.c). */

NTSTATUS WhListInterfaces(const GUID *category, PDEVICE_OBJECT device, ULONG flags, BOOLEAN started, PWSTR *out);

static NTSTATUS NTAPI ioRegisterPlugPlayNotification(ULONG category, ULONG flags, PVOID data, PDRIVER_OBJECT driver,
                                                     WK_NOTIFY_CALL callback, PVOID context, PVOID *entry)
{
    PWSTR list = NULL, p;
    PVOID made;
    GUID class;
    NTSTATUS status, listed;
    if (category == WK_NOTIFY_TARGET) {
        /* On the node whose stack holds the file's device (record 0005,
         * section 3.8). A device outside the host's tree, one of the
         * system's own drivers, gives no target: accepted and never told,
         * as before. */
        PFILE_OBJECT file = data;
        if (!file) return STATUS_INVALID_PARAMETER;
        return WkNotifyAdd(category, NULL, WhNodeTarget(file->DeviceObject), file, driver, callback, context, FALSE, entry);
    }
    if (category == WK_NOTIFY_PROFILE)
        /* Accepted; the host does not tell of it (record 0005, section 3.6). */
        return WkNotifyAdd(category, NULL, NULL, data, driver, callback, context, FALSE, entry);
    if (category != WK_NOTIFY_INTERFACE || !data) return STATUS_INVALID_PARAMETER;
    if (!(flags & 1 /* PNPNOTIFY_DEVICE_INTERFACE_INCLUDE_EXISTING_INTERFACES */))
        return WkNotifyAdd(category, data, NULL, NULL, driver, callback, context, FALSE, entry);
    /* The registration and its look at what exists are one against the
     * changes; those whose device has not started are told when it has. */
    class = *(const GUID *)data;
    status = WhInterfaceLockAcquire();
    if (!NT_SUCCESS(status)) {
        if (entry) *entry = NULL;
        return status;
    }
    status = WkNotifyAdd(category, &class, NULL, NULL, driver, callback, context, TRUE, entry);
    made = NT_SUCCESS(status) ? *entry : NULL;
    listed = made ? WhListInterfaces(&class, NULL, 0, TRUE, &list) : status;
    WhInterfaceLockRelease();
    if (!made) return status;
    if (!NT_SUCCESS(listed)) {
        WkNotifyRemove(made);
        WkNotifyPrimed(made);
        *entry = NULL;
        return listed;
    }
    for (p = list; *p; p += WhWcsLen(p) + 1) {
        UNICODE_STRING u;
        RtlInitUnicodeString(&u, p);
        WkNotifyExisting(made, &class, &u);
    }
    WkNotifyPrimed(made);
    ExFreePool(list);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI ioUnregisterPlugPlayNotification(PVOID entry) { return WkNotifyRemove(entry); }

/* --------------------------------------------------------------- table */

extern NTSTATUS NTAPI WhIoGetDeviceInterfaces(const GUID *, PDEVICE_OBJECT, ULONG, PWSTR *);
extern NTSTATUS NTAPI WhIoGetDeviceInterfaceAlias(PUNICODE_STRING, const GUID *, PUNICODE_STRING);

#define E(name, fn) { name, (PVOID)(fn) }
const WH_EXPORT WhNt31ResourceExports[] = {
    E("ExInitializeResourceLite", exInitializeResourceLite), E("ExReinitializeResourceLite", exReinitializeResourceLite),
    E("ExDeleteResourceLite", exDeleteResourceLite), E("ExAcquireResourceExclusiveLite", exAcquireResourceExclusiveLite),
    E("ExAcquireResourceSharedLite", exAcquireResourceSharedLite), E("ExAcquireSharedStarveExclusive", exAcquireSharedStarveExclusive),
    E("ExAcquireSharedWaitForExclusive", exAcquireSharedWaitForExclusive), E("ExReleaseResourceLite", exReleaseResourceLite),
    E("ExReleaseResourceForThreadLite", exReleaseResourceForThreadLite), E("ExConvertExclusiveToSharedLite", exConvertExclusiveToSharedLite),
    E("ExIsResourceAcquiredExclusiveLite", exIsResourceAcquiredExclusiveLite), E("ExIsResourceAcquiredSharedLite", exIsResourceAcquiredSharedLite),
    E("ExGetExclusiveWaiterCount", exGetExclusiveWaiterCount), E("ExGetSharedWaiterCount", exGetSharedWaiterCount),
    E("ExSetResourceOwnerPointer", exSetResourceOwnerPointer),
    E("ExTryToAcquireResourceExclusiveLite", exTryToAcquireResourceExclusiveLite),
    { NULL, NULL }
};

const WH_EXPORT WhKernelFallback3[] = {
    E("ExInterlockedAddLargeStatistic", exInterlockedAddLargeStatistic),
    E("ExInitializeNPagedLookasideList", exInitializeNPagedLookasideList), E("ExInitializePagedLookasideList", exInitializePagedLookasideList),
    E("ExDeleteNPagedLookasideList", exDeleteNPagedLookasideList), E("ExDeletePagedLookasideList", exDeletePagedLookasideList),
    E("ExAllocateFromPagedLookasideList", exAllocateFromPagedLookasideList), E("ExFreeToPagedLookasideList", exFreeToPagedLookasideList),
    E("ExAcquireSpinLockExclusive", exAcquireSpinLockExclusive), E("ExAcquireSpinLockExclusiveAtDpcLevel", exAcquireSpinLockExclusiveAtDpcLevel),
    E("ExAcquireSpinLockShared", exAcquireSpinLockShared), E("ExAcquireSpinLockSharedAtDpcLevel", exAcquireSpinLockSharedAtDpcLevel),
    E("ExReleaseSpinLockExclusive", exReleaseSpinLockExclusive), E("ExReleaseSpinLockExclusiveFromDpcLevel", exReleaseSpinLockExclusiveFromDpcLevel),
    E("ExReleaseSpinLockShared", exReleaseSpinLockShared), E("ExReleaseSpinLockSharedFromDpcLevel", exReleaseSpinLockSharedFromDpcLevel),
    E("ExTryConvertSharedSpinLockExclusive", exTryConvertSharedSpinLockExclusive),
    E("ExIsProcessorFeaturePresent", exIsProcessorFeaturePresent), E("ExUuidCreate", exUuidCreate),
    E("KeTestSpinLock", keTestSpinLock), E("KeTryToAcquireSpinLockAtDpcLevel", keTryToAcquireSpinLockAtDpcLevel),
    E("KeQueryActiveProcessors", keQueryActiveProcessors), E("KeSetSystemAffinityThread", WhSetHostedSystemAffinityThread),
    E("KeGetCurrentProcessorNumber", keGetCurrentProcessorNumber),
    E("KeRegisterBugCheckCallback", keRegisterBugCheckCallback), E("KeDeregisterBugCheckCallback", keDeregisterBugCheckCallback),
    E("IoGetStackLimits", ioGetStackLimits), E("IoGetInitialStack", ioGetInitialStack), E("IoWithinStackLimits", ioWithinStackLimits),
    E("IoForwardIrpSynchronously", ioForwardIrpSynchronously), E("IoSetCompletionRoutineEx", ioSetCompletionRoutineEx),
    E("IoValidateDeviceIoControlAccess", ioValidateDeviceIoControlAccess),
    E("IoInvalidateDeviceRelations", WhIoInvalidateDeviceRelations), E("IoInvalidateDeviceState", WhIoInvalidateDeviceState),
    E("IoRequestDeviceEject", ioRequestDeviceEject), E("IoSetSystemPartition", ioSetSystemPartition),
    E("IoReportTargetDeviceChange", ioReportTargetDeviceChange),
    E("IoReportTargetDeviceChangeAsynchronous", ioReportTargetDeviceChangeAsynchronous),
    E("IoCreateNotificationEvent", ioCreateNotificationEvent), E("IoCreateSystemThread", ioCreateSystemThread),
    E("IoRegisterPlugPlayNotification", ioRegisterPlugPlayNotification),
    E("IoUnregisterPlugPlayNotification", ioUnregisterPlugPlayNotification),
    E("IoGetDeviceInterfaces", WhIoGetDeviceInterfaces), E("IoGetDeviceInterfaceAlias", WhIoGetDeviceInterfaceAlias),
    E("MmPageEntireDriver", mmPageEntireDriver), E("MmResetDriverPaging", mmResetDriverPaging),
    E("KeSetImportanceDpc", keSetImportanceDpc),
    E("PsGetCurrentThread", psGetCurrentThread), E("PsGetVersion", psGetVersion), E("ProbeForRead", probeForRead),
    E("DbgBreakPointWithStatus", dbgBreakPointWithStatus), E("KdDisableDebugger", kdDisableDebugger),
    E("KdEnableDebugger", kdEnableDebugger), E("KdChangeOption", kdChangeOption),
    E("KdRefreshDebuggerNotPresent", kdRefreshDebuggerNotPresent), E("vDbgPrintEx", vDbgPrintEx),
    E("vDbgPrintExWithPrefix", vDbgPrintExWithPrefix),
    E("RtlDowncaseUnicodeChar", Wh600DowncaseChar), E("RtlInitStringEx", rtlInitStringEx),
    E("RtlInt64ToUnicodeString", rtlInt64ToUnicodeString), E("RtlIntPtrToUnicodeString", rtlIntPtrToUnicodeString),
    E("RtlHashUnicodeString", rtlHashUnicodeString), E("RtlStringFromGUID", rtlStringFromGUID),
    E("RtlGUIDFromString", rtlGUIDFromString),
    E("RtlCmDecodeMemIoResource", rtlCmDecodeMemIoResource), E("RtlCmEncodeMemIoResource", rtlCmEncodeMemIoResource),
    E("RtlIoDecodeMemIoResource", rtlIoDecodeMemIoResource), E("RtlIoEncodeMemIoResource", rtlIoEncodeMemIoResource),
    { NULL, NULL }
};

/* ------------------------------------------------------------ self test */

/* Exercises the services above through the same table hosted drivers link
 * against (HOSTCTL selftest); returns the number of failed checks. */
ULONG WhKernel2SelfTest(void)
{
    static const GUID audio = {0x6994ad04, 0x93ef, 0x11d0, {0xa3, 0xcc, 0x00, 0xa0, 0xc9, 0x22, 0x31, 0x96}};
    ULONG failures = 0, hash = 0, i;
    ERESOURCE resource;
    SLIST_HEADER head;
    SLIST_ENTRY a, b;
    NPAGED_LOOKASIDE_LIST np;
    PAGED_LOOKASIDE_LIST pl;
    UNICODE_STRING text, back;
    WCHAR digits[24];
    GUID g;
    PWSTR list = NULL;
    ULONG_PTR low, high;
    LONG rw = 0;
    KIRQL old;
    PVOID p, q;
#define CHECK(c, what) do { if (!(c)) { ++failures; WhLog("selftest: %s FAILED\n", what); } else WhLog("selftest: %s ok\n", what); } while (0)
    exInitializeResourceLite(&resource);
    CHECK(exAcquireResourceExclusiveLite(&resource, TRUE) && exAcquireResourceExclusiveLite(&resource, TRUE) &&
          exIsResourceAcquiredExclusiveLite(&resource), "resource exclusive (recursive)");
    exReleaseResourceLite(&resource);
    exConvertExclusiveToSharedLite(&resource);
    CHECK(!exIsResourceAcquiredExclusiveLite(&resource) && exAcquireResourceSharedLite(&resource, FALSE) &&
          !exAcquireResourceExclusiveLite(&resource, FALSE), "resource convert to shared, shared reentry, exclusive refused");
    exReleaseResourceLite(&resource);
    /* The release names the owning thread, as the kernel's routine requires. */
    exReleaseResourceForThreadLite(&resource, (ULONG_PTR)KeGetCurrentThread());
    CHECK(exAcquireResourceExclusiveLite(&resource, FALSE), "resource free again");
    exReleaseResourceLite(&resource);
    WhZero(&head, sizeof(head));
    expInterlockedPushEntrySList(&head, &a);
    exInterlockedPushEntrySList(&head, &b, NULL);
    CHECK(head.Depth == 2 && exInterlockedPopEntrySList(&head, NULL) == &b && expInterlockedPopEntrySList(&head) == &a &&
          !expInterlockedPopEntrySList(&head), "singly linked list LIFO");
    exInitializeNPagedLookasideList(&np, NULL, NULL, 0, 48, 0x74736554UL, 0);
    p = allocateFrom(&np.L);
    freeTo(&np.L, p);
    q = allocateFrom(&np.L);
    CHECK(p && q == p && np.L.TotalAllocates == 2 && np.L.AllocateMisses == 1, "non-paged lookaside reuse");
    freeTo(&np.L, q);
    exDeleteNPagedLookasideList(&np);
    exInitializePagedLookasideList(&pl, NULL, NULL, 0, 64, 0x74736554UL, 0);
    p = exAllocateFromPagedLookasideList(&pl);
    exFreeToPagedLookasideList(&pl, p);
    CHECK(p && pl.L.ListHead.Depth == 1, "paged lookaside");
    exDeletePagedLookasideList(&pl);
    old = exAcquireSpinLockShared(&rw);
    CHECK(rw == 1 && exTryConvertSharedSpinLockExclusive(&rw), "executive spin lock shared -> exclusive");
    exReleaseSpinLockExclusive(&rw, old);
    CHECK(rtlStringFromGUID(&audio, &text) == STATUS_SUCCESS && NT_SUCCESS(rtlGUIDFromString(&text, &g)) && sameGuid(&g, &audio),
          "GUID string round trip");
    if (text.Buffer) { WhLog("selftest: %wZ\n", &text); ExFreePool(text.Buffer); }
    back.Buffer = digits; back.MaximumLength = sizeof(digits);
    CHECK(NT_SUCCESS(rtlInt64ToUnicodeString(WK_U64C(0x123456789), 16, &back)) && back.Length == 18 && digits[0] == '1' && digits[8] == '9',
          "RtlInt64ToUnicodeString");
    digits[0] = 0x0430; digits[1] = 0x00e9; digits[2] = 0;
    RtlInitUnicodeString(&text, digits);
    CHECK(NT_SUCCESS(rtlHashUnicodeString(&text, TRUE, 1, &hash)) &&
          hash == (ULONG)RtlUpcaseUnicodeChar(digits[0]) * 65599u + RtlUpcaseUnicodeChar(digits[1]),
          "RtlHashUnicodeString algorithm 1");
    CHECK(NT_SUCCESS(rtlHashUnicodeString(&text, TRUE, 0, &hash)) &&
          hash == (ULONG)RtlUpcaseUnicodeChar(digits[0]) * 65599u + RtlUpcaseUnicodeChar(digits[1]),
          "RtlHashUnicodeString algorithm 0");
    CHECK(NT_SUCCESS(rtlHashUnicodeString(&text, FALSE, 1, &hash)) &&
          hash == 0x0430u * 65599u + 0x00e9u, "RtlHashUnicodeString case sensitive");
    CHECK(rtlHashUnicodeString(&text, TRUE, 2, &hash) == STATUS_INVALID_PARAMETER,
          "RtlHashUnicodeString invalid algorithm");
    CHECK(rtlHashUnicodeString(NULL, TRUE, 1, &hash) == STATUS_INVALID_PARAMETER,
          "RtlHashUnicodeString NULL string");
    CHECK(rtlHashUnicodeString(&text, TRUE, 1, NULL) == STATUS_INVALID_PARAMETER,
          "RtlHashUnicodeString NULL hash");
    ioGetStackLimits(&low, &high);
    CHECK(low < (ULONG_PTR)&low && (ULONG_PTR)&low < high && ioWithinStackLimits((ULONG_PTR)&hash, 4), "stack limits");
    WhLog("selftest: stack %p - %p\n", (PVOID)low, (PVOID)high);
    CHECK(NT_SUCCESS(WhIoGetDeviceInterfaces(&audio, NULL, 0, &list)) && list && *list, "IoGetDeviceInterfaces(KSCATEGORY_AUDIO)");
    if (list) {
        PWSTR s;
        for (i = 0, s = list; *s; s += WhWcsLen(s) + 1, ++i) WhLogWide("selftest: interface ", s, (ULONG)WhWcsLen(s));
        ExFreePool(list);
    }
    {
        ULONG major = 0, minor = 0, build = 0;
        psGetVersion(&major, &minor, &build, NULL);
        WhLog("selftest: PsGetVersion %u.%u build %u, processors %x, RDTSC %u CX8 %u MMX %u\n", major, minor, build,
              keQueryActiveProcessors(), exIsProcessorFeaturePresent(8),
              exIsProcessorFeaturePresent(2), exIsProcessorFeaturePresent(3));
        CHECK(major == (WhNtVersion >> 8) && build > 0, "PsGetVersion");
    }
#undef CHECK
    WhLog("selftest: %u failure(s)\n", failures);
    return failures;
}
#endif
