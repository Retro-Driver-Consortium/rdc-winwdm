/* Further kernel services for hosted drivers, used where the running NT
 * 3.1 - 4.0 kernel does not export the name: executive resources (NT 3.1
 * has only the older, differently sized ERESOURCE routines), lookaside
 * lists, interlocked singly linked lists, executive reader/writer spin
 * locks, Plug and Play notification for device interfaces, stack limits and
 * a set of RTL string, GUID and resource-descriptor helpers. */
#include "host.h"
#include "../kernel/wdmsvc.h"
#include "../kernel/wdmnotify.h"
#include "../kernel/wdmcpu.h"
#include "../kernel/wdxpntversion.h"
#include "haffinity.h"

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
static ULONG processorCount(BOOLEAN *known)
{
    PCCHAR count = WhSystemRoutine("KeNumberProcessors");
    if (known) *known = count && *count > 0;
    return count && *count > 0 ? (ULONG)*count : 0;
}

static ULONG processors(void)
{
    BOOLEAN known;
    ULONG n = processorCount(&known);
    return known ? n : 1;
}

/* Interrupt-safe global lock for the list primitives (uniprocessor hosts). */
static ULONG lockAll(void)
{
    return WkCcSaveDisable();
}
static void unlockAll(ULONG flags) { WkCcRestore(flags); }

/* ------------------------------------------------- executive resources */

typedef struct {
    KSPIN_LOCK Lock;
    LONG Shared;                       /* shared owners (counting recursion) */
    PVOID Owner;                       /* exclusive owner thread */
    ULONG Recursion;                   /* exclusive recursion count */
    ULONG ExclusiveWaiters, SharedWaiters;
    KEVENT Wake;
} WH_RESOURCE;
typedef char whResourceFits[sizeof(WH_RESOURCE) <= sizeof(ERESOURCE) ? 1 : -1];

static NTSTATUS NTAPI exInitializeResourceLite(PVOID r)
{
    WH_RESOURCE *x = r;
    WhZero(r, sizeof(ERESOURCE));
    KeInitializeSpinLock(&x->Lock);
    KeInitializeEvent(&x->Wake, SynchronizationEvent, FALSE);
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI exReinitializeResourceLite(PVOID r) { return exInitializeResourceLite(r); }
static NTSTATUS NTAPI exDeleteResourceLite(PVOID r) { (void)r; return STATUS_SUCCESS; }

static void sleepShort(WH_RESOURCE *x)
{
    LARGE_INTEGER t;
    t.QuadPart = -100000;              /* 10 ms: one waiter is woken per release, the others poll */
    KeWaitForSingleObject(&x->Wake, Executive, KernelMode, FALSE, &t);
}

/* mode 0: exclusive; 1: shared, waits behind exclusive owners only;
 * 2: shared, also waits while exclusive waiters exist. */
static BOOLEAN acquire(PVOID r, BOOLEAN wait, int mode)
{
    WH_RESOURCE *x = r;
    PVOID self = currentThread();
    KIRQL old;
    for (;;) {
        BOOLEAN ok;
        KeAcquireSpinLock(&x->Lock, &old);
        if (mode == 0) {
            ok = (!x->Owner && !x->Shared) || x->Owner == self;
            if (ok) { x->Owner = self; x->Recursion++; }
        } else {
            ok = x->Owner == self || (!x->Owner && (mode == 1 || !x->ExclusiveWaiters || x->Shared));
            if (ok) { if (x->Owner == self) x->Recursion++; else x->Shared++; }
        }
        if (ok || !wait) { KeReleaseSpinLock(&x->Lock, old); return ok; }
        if (mode == 0) x->ExclusiveWaiters++; else x->SharedWaiters++;
        KeReleaseSpinLock(&x->Lock, old);
        sleepShort(x);
        KeAcquireSpinLock(&x->Lock, &old);
        if (mode == 0) x->ExclusiveWaiters--; else x->SharedWaiters--;
        KeReleaseSpinLock(&x->Lock, old);
    }
}
static BOOLEAN NTAPI exAcquireResourceExclusiveLite(PVOID r, BOOLEAN wait) { return acquire(r, wait, 0); }
static BOOLEAN NTAPI exAcquireResourceSharedLite(PVOID r, BOOLEAN wait) { return acquire(r, wait, 2); }
static BOOLEAN NTAPI exAcquireSharedStarveExclusive(PVOID r, BOOLEAN wait) { return acquire(r, wait, 1); }
static BOOLEAN NTAPI exAcquireSharedWaitForExclusive(PVOID r, BOOLEAN wait) { return acquire(r, wait, 2); }

static void release(PVOID r)
{
    WH_RESOURCE *x = r;
    KIRQL old;
    BOOLEAN wake;
    KeAcquireSpinLock(&x->Lock, &old);
    if (x->Owner) { if (!--x->Recursion) x->Owner = NULL; }
    else if (x->Shared > 0) x->Shared--;
    wake = !x->Owner && !x->Shared && (x->ExclusiveWaiters || x->SharedWaiters);
    if (!x->Owner && x->Shared && x->SharedWaiters && !x->ExclusiveWaiters) wake = TRUE;
    KeReleaseSpinLock(&x->Lock, old);
    if (wake) KeSetEvent(&x->Wake, 0, FALSE);
}
static VOID __fastcall exReleaseResourceLite(PVOID r) { release(r); }
static VOID NTAPI exReleaseResourceForThreadLite(PVOID r, ULONG_PTR thread) { (void)thread; release(r); }

static VOID NTAPI exConvertExclusiveToSharedLite(PVOID r)
{
    WH_RESOURCE *x = r;
    KIRQL old;
    KeAcquireSpinLock(&x->Lock, &old);
    if (x->Owner) { x->Shared += (LONG)x->Recursion; x->Recursion = 0; x->Owner = NULL; }
    KeReleaseSpinLock(&x->Lock, old);
    KeSetEvent(&x->Wake, 0, FALSE);
}
static BOOLEAN NTAPI exIsResourceAcquiredExclusiveLite(PVOID r) { return ((WH_RESOURCE *)r)->Owner == currentThread(); }
/* Per-thread shared ownership is not tracked: reports the owners' count. */
static ULONG NTAPI exIsResourceAcquiredSharedLite(PVOID r)
{
    WH_RESOURCE *x = r;
    return x->Owner == currentThread() ? x->Recursion : (ULONG)x->Shared;
}
static ULONG NTAPI exGetExclusiveWaiterCount(PVOID r) { return ((WH_RESOURCE *)r)->ExclusiveWaiters; }
static ULONG NTAPI exGetSharedWaiterCount(PVOID r) { return ((WH_RESOURCE *)r)->SharedWaiters; }
static VOID NTAPI exSetResourceOwnerPointer(PVOID r, PVOID owner)
{
    WH_RESOURCE *x = r;
    if (x->Owner) x->Owner = owner;
}

/* ------------------------------------------------- singly linked lists */

static PSLIST_ENTRY push(PSLIST_HEADER h, PSLIST_ENTRY e)
{
    ULONG f = lockAll();
    PSLIST_ENTRY first = h->Next.Next;
    e->Next = first;
    h->Next.Next = e;
    h->Depth++;
    h->Sequence++;
    unlockAll(f);
    return first;
}
static PSLIST_ENTRY pop(PSLIST_HEADER h)
{
    ULONG f = lockAll();
    PSLIST_ENTRY first = h->Next.Next;
    if (first) { h->Next.Next = first->Next; h->Depth--; h->Sequence++; }
    unlockAll(f);
    return first;
}
static PSLIST_ENTRY __fastcall exInterlockedPushEntrySList(PSLIST_HEADER h, PSLIST_ENTRY e, PKSPIN_LOCK lock)
{ (void)lock; return push(h, e); }
static PSLIST_ENTRY __fastcall exInterlockedPopEntrySList(PSLIST_HEADER h, PKSPIN_LOCK lock) { (void)lock; return pop(h); }
static PSLIST_ENTRY __fastcall expInterlockedPushEntrySList(PSLIST_HEADER h, PSLIST_ENTRY e) { return push(h, e); }
static PSLIST_ENTRY __fastcall expInterlockedPopEntrySList(PSLIST_HEADER h) { return pop(h); }
static PSLIST_ENTRY __fastcall exInterlockedFlushSList(PSLIST_HEADER h)
{
    ULONG f = lockAll();
    PSLIST_ENTRY first = h->Next.Next;
    h->Next.Next = NULL;
    h->Depth = 0;
    h->Sequence++;
    unlockAll(f);
    return first;
}
static VOID __fastcall exInterlockedAddLargeStatistic(PLARGE_INTEGER addend, ULONG increment)
{
    ULONG f = lockAll();
    addend->QuadPart += increment;
    unlockAll(f);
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
        if (!v && WK_CMPXCHG(lock, EX_EXCLUSIVE, 0) == 0) return;
        WkCcPause();
    }
}
static void spinShared(volatile LONG *lock)
{
    for (;;) {
        LONG v = *lock;
        if (!(v & (LONG)EX_EXCLUSIVE) && WK_CMPXCHG(lock, v + 1, v) == v) return;
        WkCcPause();
    }
}
static KIRQL NTAPI exAcquireSpinLockExclusive(volatile LONG *lock) { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); spinExclusive(lock); return old; }
static VOID NTAPI exAcquireSpinLockExclusiveAtDpcLevel(volatile LONG *lock) { spinExclusive(lock); }
static KIRQL NTAPI exAcquireSpinLockShared(volatile LONG *lock) { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); spinShared(lock); return old; }
static VOID NTAPI exAcquireSpinLockSharedAtDpcLevel(volatile LONG *lock) { spinShared(lock); }
static VOID NTAPI exReleaseSpinLockExclusiveFromDpcLevel(volatile LONG *lock) { WK_STORE(lock, 0); }
static VOID NTAPI exReleaseSpinLockExclusive(volatile LONG *lock, KIRQL old) { exReleaseSpinLockExclusiveFromDpcLevel(lock); KeLowerIrql(old); }
static VOID NTAPI exReleaseSpinLockSharedFromDpcLevel(volatile LONG *lock) { WK_FETCH_ADD(lock, -1); }
static VOID NTAPI exReleaseSpinLockShared(volatile LONG *lock, KIRQL old) { exReleaseSpinLockSharedFromDpcLevel(lock); KeLowerIrql(old); }
static ULONG NTAPI exTryConvertSharedSpinLockExclusive(volatile LONG *lock)
{
    return WK_CMPXCHG(lock, EX_EXCLUSIVE, 1) == 1;
}

/* ------------------------------------------------------- spin lock tests */

static BOOLEAN __fastcall keTestSpinLock(PKSPIN_LOCK lock) { return *(volatile KSPIN_LOCK *)lock == 0; }
/* Uniprocessor kernels do not mark their spin locks at DISPATCH_LEVEL. */
static BOOLEAN __fastcall keTryToAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock)
{
    return processors() == 1 || !WK_XCHG((volatile LONG *)lock, 1);
}
static KAFFINITY NTAPI keQueryActiveProcessors(VOID) { return WhAffinityMask(processors()); }

/* ------------------------------------------------------- processor affinity */

/* The system service that binds a thread (no NT 3.1 kernel exports it) and
 * the wait of the arrival loop, resolved once at the host's start. */
typedef NTSTATUS (NTAPI *WH_SET_INFO)(HANDLE, THREADINFOCLASS, PVOID, ULONG);
typedef NTSTATUS (NTAPI *WH_DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
static WH_SET_INFO setInfoThread;
static WH_DELAY delayThread;
static volatile LONG irqlLogged;        /* the above-PASSIVE_LEVEL line, once per boot: the first to count it logs */

/* The processor's number at any IRQL, answered where the kernel lacks the
 * name (design record 0045, section 3.7). On NT 3.1, whose kit's layout is
 * not read here, 0: its supported Standard PC HAL has processor 0. */
static ULONG NTAPI keGetCurrentProcessorNumber(VOID)
{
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
    if (delayThread) delayThread(KernelMode, FALSE, &delay);   /* absent: the looks go on with no wait */
}

/* The caller on a processor of the mask, at PASSIVE_LEVEL (section 3.1). */
static VOID NTAPI keSetSystemAffinityThread(KAFFINITY affinity)
{
    ULONG count, waits;
    BOOLEAN known;
    KAFFINITY m;
    NTSTATUS status;
    count = processorCount(&known);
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
    setInfoThread = (WH_SET_INFO)WhSystemRoutine("ZwSetInformationThread");
    delayThread = (WH_DELAY)WhSystemRoutine("KeDelayExecutionThread");
}

/* ----------------------------------------------------------- stack limits */

/* KTHREAD keeps InitialStack at 0x18 and StackLimit at 0x1C from NT 3.1 to XP. */
static VOID NTAPI ioGetStackLimits(PULONG_PTR low, PULONG_PTR high)
{
    PUCHAR t = currentThread();
    ULONG_PTR sp = (ULONG_PTR)&t, top = t ? *(PULONG_PTR)(t + 0x18) : 0, bottom = t ? *(PULONG_PTR)(t + 0x1c) : 0;
    if (!(bottom < sp && sp <= top && top - bottom <= 0x10000)) {
        top = (sp | 0x0fff) + 1;
        bottom = top - 0x3000;
    }
    *low = bottom;
    *high = top;
}
static PVOID NTAPI ioGetInitialStack(VOID) { ULONG_PTR low, high; ioGetStackLimits(&low, &high); return (PVOID)high; }
static BOOLEAN NTAPI ioWithinStackLimits(ULONG_PTR region, SIZE_T size)
{
    ULONG_PTR low, high;
    ioGetStackLimits(&low, &high);
    return region >= low && region + size <= high && region + size >= region;
}

/* --------------------------------------------------------- I/O manager */

static BOOLEAN NTAPI ioForwardIrpSynchronously(PDEVICE_OBJECT device, PIRP irp)
{
    IoCopyCurrentIrpStackLocationToNext(irp);
    WhCallSync(device, irp);
    return TRUE;
}

static NTSTATUS NTAPI ioSetCompletionRoutineEx(PDEVICE_OBJECT device, PIRP irp, PIO_COMPLETION_ROUTINE routine,
                                               PVOID context, BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    (void)device;
    IoSetCompletionRoutine(irp, routine, context, success, error, cancel);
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
static VOID NTAPI ioInvalidateDeviceState(PDEVICE_OBJECT device) { (void)device; }
static VOID NTAPI ioRequestDeviceEject(PDEVICE_OBJECT device) { (void)device; }

/* A driver's own event on a device of a node's stack (design record 0005,
 * section 3.8), told in the caller's thread; no lock is taken. */
static NTSTATUS NTAPI ioReportTargetDeviceChange(PDEVICE_OBJECT device, PVOID structure)
{
    PVOID target = WhNodeTarget(device);
    if (!target) return STATUS_INVALID_DEVICE_REQUEST;
    return WkNotifyCustom(target, structure);
}

/* Up to DISPATCH_LEVEL; told later by the host's PnP work, then the routine
 * called. */
static NTSTATUS NTAPI ioReportTargetDeviceChangeAsynchronous(PDEVICE_OBJECT device, PVOID structure, PVOID callback, PVOID context)
{
    PVOID target = WhNodeTarget(device);
    NTSTATUS status;
    if (!target) return STATUS_INVALID_DEVICE_REQUEST;
    status = WkNotifyCustomCheck(structure);
    return NT_SUCCESS(status) ? WhQueueCustom(target, structure, callback, context) : status;
}

typedef NTSTATUS (NTAPI *ZWCREATEEVENT)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, EVENT_TYPE, BOOLEAN);
static PKEVENT NTAPI ioCreateNotificationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    ZWCREATEEVENT create = (ZWCREATEEVENT)WhSystemRoutine("ZwCreateEvent");
    POBJECT_TYPE *type = (POBJECT_TYPE *)WhSystemRoutine("ExEventObjectType");
    OBJECT_ATTRIBUTES a;
    PKEVENT event = NULL;
    HANDLE h;
    /* NT 3.1 exports no ZwCreateEvent. NtCreateEvent is the same service,
     * which takes the caller's previous mode: from a user's thread it
     * refuses the kernel's pointers, and the answer is none. */
    if (!create) create = (ZWCREATEEVENT)WhSystemRoutine("NtCreateEvent");
    if (!create) return NULL;
    InitializeObjectAttributes(&a, name, OBJ_OPENIF | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (!NT_SUCCESS(create(&h, EVENT_ALL_ACCESS, &a, NotificationEvent, TRUE))) return NULL;
    if (!NT_SUCCESS(ObReferenceObjectByHandle(h, 0, type ? *type : NULL, KernelMode, (PVOID *)&event, NULL))) { ZwClose(h); return NULL; }
    ObDereferenceObject(event);        /* valid while the handle is open */
    *handle = h;
    return event;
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

static BOOLEAN NTAPI psGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    PULONG number = WhResolveImport("ntoskrnl.exe", "NtBuildNumber");   /* host value on NT 3.1 */
    if (major) *major = WhNtVersion >> 8;
    if (minor) *minor = WhNtVersion == 0x0310 ? 10 : WhNtVersion == 0x0350 ? 50 : WhNtVersion == 0x0351 ? 51 : WhNtVersion & 0xff;
    if (build) *build = number ? *number & 0x3fff : 0;
    if (csd) csd->Length = 0;
    return FALSE;                      /* free build */
}

static NTSTATUS NTAPI whRtlGetVersion(WK_XP_VERSION *version)
{
    return WkXpNtGetVersion((WK_XP_PS_VERSION)WhSystemRoutine("PsGetVersion"), version, 0, 0);
}

static WK_XP_CONDITIONS NTAPI whVerSetConditionMask(WK_XP_CONDITIONS mask, ULONG type, UCHAR condition)
{
    return WkXpSetCondition(mask, type, condition);
}

static NTSTATUS NTAPI whRtlVerifyVersionInfo(const WK_XP_VERSION_EX *wanted, ULONG types,
                                            WK_XP_CONDITIONS mask)
{
    WK_XP_VERSION current;
    NTSTATUS status;
    current.Size = sizeof(current);
    status = whRtlGetVersion(&current);
    return NT_SUCCESS(status) ? WkXpVerifyBasicVersion(&current, wanted, types, mask) : status;
}

PVOID WhXpVerifyVersionFallback(void)
{
    return WhSystemRoutine("PsGetVersion") ? (PVOID)whRtlVerifyVersionInfo : NULL;
}

PVOID WhXpConditionMask(void)
{
    return (PVOID)whVerSetConditionMask;
}

PVOID WhXpVersionFallback(void)
{
    WK_XP_GET_VERSION version = whRtlGetVersion;
    /* The older host's PsGetVersion shim does not report native CSD facts. */
    return WhSystemRoutine("PsGetVersion") ? (PVOID)version : NULL;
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
    ULONG before = 0, after = 0, max = 0, features = 0, featuresEcx = 0, extended = 0, cr4val = 0;
    info->Features = 0;
    info->FeaturesEcx = 0;
    info->Extended = 0;
    info->Cr4 = 0;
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
     * EBX kept by hand: the compiler does not see what an _emit changes. */
    __asm { push ebx }
    __asm { xor eax, eax }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    if (max < 1) return;
    __asm { push ebx }
    __asm { mov eax, 1 }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { mov features, edx }
    __asm { mov featuresEcx, ecx }
    __asm { pop ebx }
    info->Features = features;
    info->FeaturesEcx = featuresEcx;
    /* The extended leaf, where the processor has one. */
    __asm { push ebx }
    __asm { mov eax, 0x80000000 }
    __asm { xor ecx, ecx }
    __asm { _emit 0x0f } __asm { _emit 0xa2 }
    __asm { pop ebx }
    __asm { mov max, eax }
    /* The emitted CPUID wrote EDX and ECX unseen; a write the compiler sees
     * keeps it from holding a variable in either across it. */
    __asm { xor edx, edx }
    __asm { xor ecx, ecx }
    if (max >= 0x80000001UL) {
        __asm { push ebx }
        __asm { mov eax, 0x80000001 }
        __asm { xor ecx, ecx }
        __asm { _emit 0x0f } __asm { _emit 0xa2 }
        __asm { mov extended, edx }
        __asm { pop ebx }
        __asm { xor edx, edx }
        __asm { xor ecx, ecx }
        info->Extended = extended;
    }
    /* CR4 exists where leaf 1 reports one of the features it controls (VME,
     * DE, PSE or PAE); a 486 with CPUID may have none, and MOV from CR4 is
     * then an invalid opcode. */
    if (info->Features & 0x4EUL) {
        /* MOV EAX, CR4 as its bytes: MSVC 6.0's inline assembler has no CR4. */
        __asm { _emit 0x0f } __asm { _emit 0x20 } __asm { _emit 0xe0 }
        __asm { mov cr4val, eax }
        info->Cr4 = cr4val;
    }
#else
    {
        unsigned long ecx = 0;
        __asm__ volatile ("pushfl; popl %0; movl %0, %1; xorl $0x200000, %1; pushl %1; popfl; pushfl; popl %1; pushl %0; popfl"
                          : "=&r"(before), "=&r"(after));
        if (!((before ^ after) & 0x200000)) return;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0) : "ebx", "ecx", "edx");
        if (max < 1) return;
        __asm__ volatile ("cpuid" : "=d"(info->Features), "+c"(ecx) : "a"(1) : "ebx");
        info->FeaturesEcx = ecx;
        __asm__ volatile ("cpuid" : "=a"(max) : "a"(0x80000000) : "ebx", "ecx", "edx");
        if (max >= 0x80000001U)
            __asm__ volatile ("cpuid" : "=d"(info->Extended) : "a"(0x80000001), "c"(0) : "ebx");
        if (info->Features & 0x4EUL) __asm__ volatile ("movl %%cr4, %0" : "=r"(info->Cr4));
    }
#endif
}

static BOOLEAN NTAPI exIsProcessorFeaturePresent(ULONG feature)
{
    WK_CPU_INFO info;
    cpuInfo(&info);
    return (BOOLEAN)WkCpuFeature(feature, &info);
}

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
    return WkCcDecrementResult(value);
}

PVOID WhXpDecrementLongFallback(VOID)
{
    return (PVOID)exfi386InterlockedDecrementLong;
}

static BOOLEAN NTAPI keRegisterBugCheckCallback(PKBUGCHECK_CALLBACK_RECORD record, PVOID routine, PVOID buffer, ULONG length, PUCHAR component)
{
    /* Accepted and recorded but never called: the host has no hook into
     * the NT 3.1 bug check path. */
    (void)routine; (void)buffer; (void)length; (void)component;
    if (record) record->State = BufferInserted;
    return TRUE;
}
static BOOLEAN NTAPI keDeregisterBugCheckCallback(PKBUGCHECK_CALLBACK_RECORD record)
{
    if (!record || record->State != BufferInserted) return FALSE;
    record->State = BufferEmpty;
    return TRUE;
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

static VOID NTAPI dbgBreakPointWithStatus(ULONG status) { (void)status; WhLog("host: DbgBreakPointWithStatus(%x) ignored\n", status); }
static NTSTATUS NTAPI kdDisableDebugger(VOID) { return STATUS_SUCCESS; }
static NTSTATUS NTAPI kdEnableDebugger(VOID) { return STATUS_SUCCESS; }
static NTSTATUS NTAPI kdChangeOption(ULONG option, ULONG inLength, PVOID in, ULONG outLength, PVOID out, PULONG outNeeded)
{ (void)option; (void)inLength; (void)in; (void)outLength; (void)out; if (outNeeded) *outNeeded = 0; return STATUS_DEBUGGER_INACTIVE; }
static BOOLEAN NTAPI kdRefreshDebuggerNotPresent(VOID) { return TRUE; }
static ULONG NTAPI vDbgPrintEx(ULONG component, ULONG level, PCCH format, va_list args)
{ (void)component; (void)level; WhLogV(format, args); return STATUS_SUCCESS; }
static ULONG NTAPI vDbgPrintExWithPrefix(PCCH prefix, ULONG component, ULONG level, PCCH format, va_list args)
{ (void)component; (void)level; WhLog("%s", prefix); WhLogV(format, args); return STATUS_SUCCESS; }

/* ------------------------------------------------------------------ RTL */

static ULONG NTAPI rtlxAnsiStringToUnicodeSize(PANSI_STRING s) { return (s->Length + 1u) * 2; }
static ULONG NTAPI rtlxUnicodeStringToAnsiSize(PUNICODE_STRING s) { return s->Length / 2u + 1; }
static WCHAR NTAPI rtlDowncaseUnicodeChar(WCHAR c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7)) return c + 32;
    return c;
}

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
    PWCHAR p = ExAllocatePool(PagedPool, 39 * 2);
    ULONG i, n = 0;
    if (!p) return STATUS_NO_MEMORY;
    p[n++] = '{';
    for (i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) p[n++] = '-';
        p[n++] = (WCHAR)hex[b[guidOrder[i]] >> 4];
        p[n++] = (WCHAR)hex[b[guidOrder[i]] & 15];
    }
    p[n++] = '}';
    p[n] = 0;
    out->Buffer = p;
    out->Length = 38 * 2;
    out->MaximumLength = 39 * 2;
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
KEVENT WhInterfaceLock;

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
    KeWaitForSingleObject(&WhInterfaceLock, Executive, KernelMode, FALSE, NULL);
    status = WkNotifyAdd(category, &class, NULL, NULL, driver, callback, context, TRUE, entry);
    made = NT_SUCCESS(status) ? *entry : NULL;
    listed = made ? WhListInterfaces(&class, NULL, 0, TRUE, &list) : status;
    KeSetEvent(&WhInterfaceLock, IO_NO_INCREMENT, FALSE);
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
const WH_EXPORT WhKernelFallback3[] = {
    E("ExInitializeResourceLite", exInitializeResourceLite), E("ExReinitializeResourceLite", exReinitializeResourceLite),
    E("ExDeleteResourceLite", exDeleteResourceLite), E("ExAcquireResourceExclusiveLite", exAcquireResourceExclusiveLite),
    E("ExAcquireResourceSharedLite", exAcquireResourceSharedLite), E("ExAcquireSharedStarveExclusive", exAcquireSharedStarveExclusive),
    E("ExAcquireSharedWaitForExclusive", exAcquireSharedWaitForExclusive), E("ExReleaseResourceLite", exReleaseResourceLite),
    E("ExReleaseResourceForThreadLite", exReleaseResourceForThreadLite), E("ExConvertExclusiveToSharedLite", exConvertExclusiveToSharedLite),
    E("ExIsResourceAcquiredExclusiveLite", exIsResourceAcquiredExclusiveLite), E("ExIsResourceAcquiredSharedLite", exIsResourceAcquiredSharedLite),
    E("ExGetExclusiveWaiterCount", exGetExclusiveWaiterCount), E("ExGetSharedWaiterCount", exGetSharedWaiterCount),
    E("ExSetResourceOwnerPointer", exSetResourceOwnerPointer),
    E("ExInterlockedPushEntrySList", exInterlockedPushEntrySList), E("ExInterlockedPopEntrySList", exInterlockedPopEntrySList),
    E("ExpInterlockedPushEntrySList", expInterlockedPushEntrySList), E("ExpInterlockedPopEntrySList", expInterlockedPopEntrySList),
    E("InterlockedPushEntrySList", expInterlockedPushEntrySList), E("InterlockedPopEntrySList", expInterlockedPopEntrySList),
    E("ExInterlockedFlushSList", exInterlockedFlushSList), E("ExInterlockedAddLargeStatistic", exInterlockedAddLargeStatistic),
    E("ExInitializeNPagedLookasideList", exInitializeNPagedLookasideList), E("ExInitializePagedLookasideList", exInitializePagedLookasideList),
    E("ExDeleteNPagedLookasideList", exDeleteNPagedLookasideList), E("ExDeletePagedLookasideList", exDeletePagedLookasideList),
    E("ExAllocateFromPagedLookasideList", exAllocateFromPagedLookasideList), E("ExFreeToPagedLookasideList", exFreeToPagedLookasideList),
    E("ExAcquireSpinLockExclusive", exAcquireSpinLockExclusive), E("ExAcquireSpinLockExclusiveAtDpcLevel", exAcquireSpinLockExclusiveAtDpcLevel),
    E("ExAcquireSpinLockShared", exAcquireSpinLockShared), E("ExAcquireSpinLockSharedAtDpcLevel", exAcquireSpinLockSharedAtDpcLevel),
    E("ExReleaseSpinLockExclusive", exReleaseSpinLockExclusive), E("ExReleaseSpinLockExclusiveFromDpcLevel", exReleaseSpinLockExclusiveFromDpcLevel),
    E("ExReleaseSpinLockShared", exReleaseSpinLockShared), E("ExReleaseSpinLockSharedFromDpcLevel", exReleaseSpinLockSharedFromDpcLevel),
    E("ExTryConvertSharedSpinLockExclusive", exTryConvertSharedSpinLockExclusive),
    E("ExIsProcessorFeaturePresent", exIsProcessorFeaturePresent),
    E("KeTestSpinLock", keTestSpinLock), E("KeTryToAcquireSpinLockAtDpcLevel", keTryToAcquireSpinLockAtDpcLevel),
    E("KeQueryActiveProcessors", keQueryActiveProcessors), E("KeSetSystemAffinityThread", keSetSystemAffinityThread),
    E("KeGetCurrentProcessorNumber", keGetCurrentProcessorNumber),
    E("KeRegisterBugCheckCallback", keRegisterBugCheckCallback), E("KeDeregisterBugCheckCallback", keDeregisterBugCheckCallback),
    E("IoGetStackLimits", ioGetStackLimits), E("IoGetInitialStack", ioGetInitialStack), E("IoWithinStackLimits", ioWithinStackLimits),
    E("IoForwardIrpSynchronously", ioForwardIrpSynchronously), E("IoSetCompletionRoutineEx", ioSetCompletionRoutineEx),
    E("IoValidateDeviceIoControlAccess", ioValidateDeviceIoControlAccess),
    E("IoInvalidateDeviceRelations", WhIoInvalidateDeviceRelations), E("IoInvalidateDeviceState", ioInvalidateDeviceState),
    E("IoRequestDeviceEject", ioRequestDeviceEject), E("IoReportTargetDeviceChange", ioReportTargetDeviceChange),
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
    E("RtlxAnsiStringToUnicodeSize", rtlxAnsiStringToUnicodeSize), E("RtlxUnicodeStringToAnsiSize", rtlxUnicodeStringToAnsiSize),
    E("RtlDowncaseUnicodeChar", rtlDowncaseUnicodeChar), E("RtlInitStringEx", rtlInitStringEx),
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
    exReleaseResourceForThreadLite(&resource, 0);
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
    if (text.Buffer) { WhLog("selftest: %Z\n", &text); ExFreePool(text.Buffer); }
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
              keQueryActiveProcessors(), exIsProcessorFeaturePresent(8), exIsProcessorFeaturePresent(2), exIsProcessorFeaturePresent(3));
        CHECK(major == (WhNtVersion >> 8) && build > 0, "PsGetVersion");
    }
#undef CHECK
    WhLog("selftest: %u failure(s)\n", failures);
    return failures;
}
