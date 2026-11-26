/* Stage 2 of the VMM backend: the WDM 1.10 services the other modules do
 * not carry (design record 0005, section 3.4): remove locks, device queues
 * and StartIo, I/O timers, share access, lookaside lists, notification
 * events, error log entries, port buffers, the performance counter, system
 * routine lookup, and the hooks of the portable routines.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wdmsvc.h"
#include "wdmsd.h"

/* ------------------------------------------------------------------ */
/* Hooks of the portable routines                                      */
/* ------------------------------------------------------------------ */

static PVOID service(const char *name) { return WkLoaderLookup("ntoskrnl.exe", name); }

void *WkRtlAllocate(unsigned long bytes) { return WkPoolAllocate(bytes); }
PVOID WkSvcAllocate(ULONG bytes) { return WkPoolAllocate(bytes); }
VOID WkSvcFree(PVOID block) { WkPoolFree(block); }
VOID WkSvcHoldDriver(PDRIVER_OBJECT driver) { WkObjectReference(driver); }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { WkObjectDereference(driver); }
KIRQL WkSvcLock(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }
VOID WkSvcUnlock(KIRQL old) { WvKfLowerIrql(old); }

/* The security descriptor cache's memory and lock (kernel/wdmsd.c): the
 * locked pool, and a fast mutex of the backend's own, made ready at its
 * first use with interrupts masked, the one processor's whole lock. */
static FAST_MUTEX sdMutex;
static BOOLEAN sdMutexReady;
void *WkSdAllocate(unsigned long bytes) { return WkPoolAllocate(bytes); }
void WkSdFree(void *block) { WkPoolFree(block); }
void WkSdLock(void)
{
    ULONG token = WkPlatDisable();
    if (!sdMutexReady) {
        sdMutex.Count = 1;
        sdMutex.Owner = NULL;
        sdMutex.Contention = 0;
        WvKeInitializeEvent(&sdMutex.Event, SynchronizationEvent, FALSE);
        sdMutexReady = TRUE;
    }
    WkPlatRestore(token);
    WvExAcquireFastMutex(&sdMutex);
}
void WkSdUnlock(void) { WvExReleaseFastMutex(&sdMutex); }

typedef VOID (NTAPI *BUG_CHECK)(ULONG code);
void WkRtlPureCall(void)
{
    BUG_CHECK bugCheck = (BUG_CHECK)service("KeBugCheck");
    WkPlatDebug("WINWDM: pure virtual function called\r\n");
    if (bugCheck) bugCheck(0x1e);      /* KMODE_EXCEPTION_NOT_HANDLED */
}

typedef ULONG (NTAPI *TIME_INCREMENT)(VOID);
ULONG WkSvcTimeIncrement(VOID)
{
    TIME_INCREMENT increment = (TIME_INCREMENT)service("KeQueryTimeIncrement");
    return increment ? increment() : 0;
}

typedef NTSTATUS (NTAPI *DEVICE_PROPERTY)(PDEVICE_OBJECT pdo, ULONG property, ULONG bytes, PVOID buffer, PULONG needed);
NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    DEVICE_PROPERTY get = (DEVICE_PROPERTY)service("IoGetDeviceProperty");
    return get ? get(pdo, 0, bytes, buffer, needed) : STATUS_NOT_IMPLEMENTED;
}

/* ------------------------------------------------------------------ */
/* Remove locks                                                        */
/* ------------------------------------------------------------------ */

/* The retail rules of kernel/remove_lock.c over the scheduler's events: a
 * hosted driver's wait must let the dispatch pass run the thread that holds
 * the last reference. The stage-1 routines wait on a VMM semaphore, which
 * would hold the pass. */
static VOID NTAPI ioInitializeRemoveLockEx(PIO_REMOVE_LOCK lock, ULONG tag, ULONG minutes, ULONG high, ULONG size)
{
    (void)tag; (void)minutes; (void)high; (void)size;
    lock->Common.Removed = FALSE;
    lock->Common.IoCount = 1;
    WvKeInitializeEvent(&lock->Common.RemoveEvent, SynchronizationEvent, FALSE);
}

static NTSTATUS NTAPI ioAcquireRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, PCSTR file, ULONG line, ULONG size)
{
    ULONG token = WkPlatDisable();
    NTSTATUS status = STATUS_SUCCESS;
    (void)tag; (void)file; (void)line; (void)size;
    if (lock->Common.Removed) status = STATUS_DELETE_PENDING;
    else ++lock->Common.IoCount;
    WkPlatRestore(token);
    return status;
}

static VOID NTAPI ioReleaseRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    ULONG token = WkPlatDisable();
    LONG left = --lock->Common.IoCount;
    (void)tag; (void)size;
    WkPlatRestore(token);
    if (!left) WvKeSetEvent(&lock->Common.RemoveEvent, IO_NO_INCREMENT, FALSE);
}

static VOID NTAPI ioReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    ULONG token = WkPlatDisable();
    LONG left;
    (void)tag; (void)size;
    lock->Common.Removed = TRUE;
    left = lock->Common.IoCount -= 2;
    WkPlatRestore(token);
    if (left) WvKeWaitForSingleObject(&lock->Common.RemoveEvent, Executive, KernelMode, FALSE, NULL);
}

/* ------------------------------------------------------------------ */
/* Device queues and StartIo                                           */
/* ------------------------------------------------------------------ */

/* A device object's own queue is made zeroed with the object: a list head
 * of zero is an empty list. */
static PLIST_ENTRY queueHead(PKDEVICE_QUEUE queue)
{
    PLIST_ENTRY head = &queue->DeviceListHead;
    if (!head->Flink) head->Flink = head->Blink = head;
    return head;
}

static VOID insertBefore(PLIST_ENTRY at, PLIST_ENTRY entry)
{
    entry->Flink = at;
    entry->Blink = at->Blink;
    at->Blink->Flink = entry;
    at->Blink = entry;
}

static VOID takeOut(PLIST_ENTRY entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
}

static VOID NTAPI keInitializeDeviceQueue(PKDEVICE_QUEUE queue)
{
    queue->Type = 20;                  /* DeviceQueueObject */
    queue->Size = (CSHORT)sizeof(*queue);
    queue->DeviceListHead.Flink = queue->DeviceListHead.Blink = &queue->DeviceListHead;
    queue->Lock = 0;
    queue->Busy = FALSE;
}

static BOOLEAN insertQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry, BOOLEAN sorted, ULONG key)
{
    ULONG token = WkPlatDisable();
    PLIST_ENTRY head = queueHead(queue), at = head;
    BOOLEAN inserted = queue->Busy;
    entry->SortKey = key;
    if (inserted) {
        /* Sorted: behind the entries of the same key. */
        if (sorted)
            for (at = head->Flink; at != head; at = at->Flink)
                if (((PKDEVICE_QUEUE_ENTRY)at)->SortKey > key) break;
        insertBefore(at, &entry->DeviceListEntry);
    }
    queue->Busy = TRUE;
    entry->Inserted = inserted;
    WkPlatRestore(token);
    return inserted;
}

static BOOLEAN NTAPI keInsertDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry)
{
    return insertQueue(queue, entry, FALSE, 0);
}

static BOOLEAN NTAPI keInsertByKeyDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry, ULONG key)
{
    return insertQueue(queue, entry, TRUE, key);
}

static PKDEVICE_QUEUE_ENTRY removeQueue(PKDEVICE_QUEUE queue, BOOLEAN keyed, ULONG key, BOOLEAN onlyIfBusy)
{
    ULONG token = WkPlatDisable();
    PLIST_ENTRY head = queueHead(queue), at = head->Flink;
    PKDEVICE_QUEUE_ENTRY entry = NULL;
    if (onlyIfBusy && !queue->Busy) {
        WkPlatRestore(token);
        return NULL;
    }
    if (at == head) queue->Busy = FALSE;
    else {
        /* The first at or past the key, else the lowest. */
        if (keyed) {
            while (at != head && ((PKDEVICE_QUEUE_ENTRY)at)->SortKey < key) at = at->Flink;
            if (at == head) at = head->Flink;
        }
        entry = (PKDEVICE_QUEUE_ENTRY)at;
        takeOut(at);
        entry->Inserted = FALSE;
    }
    WkPlatRestore(token);
    return entry;
}

static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveDeviceQueue(PKDEVICE_QUEUE queue) { return removeQueue(queue, FALSE, 0, FALSE); }
static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveByKeyDeviceQueue(PKDEVICE_QUEUE queue, ULONG key) { return removeQueue(queue, TRUE, key, FALSE); }
/* A queue that is not busy has nothing to hand on: NULL, and it stays not busy. */
static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveByKeyDeviceQueueIfBusy(PKDEVICE_QUEUE queue, ULONG key)
{
    return removeQueue(queue, TRUE, key, TRUE);
}

static BOOLEAN NTAPI keRemoveEntryDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry)
{
    ULONG token = WkPlatDisable();
    BOOLEAN inserted = entry->Inserted;
    (void)queue;
    if (inserted) {
        takeOut(&entry->DeviceListEntry);
        entry->Inserted = FALSE;
    }
    WkPlatRestore(token);
    return inserted;
}

/* IoSetStartIoAttributes's flags (WDM 1.20), kept in the device's extra:
 * a non-cancelable StartIo is handed its packet with the cancel routine
 * cleared, where the start was made cancelable; a deferred StartIo is not
 * entered again by an IoStartNextPacket it makes itself, the start waiting
 * until it returns (the order of the Windows XP DDK's description, read
 * against ReactOS 0.4.16's io/iomgr/device.c for the sequence: facts only).
 * The last three are a deferred start's, kept while StartIo runs. */
#define WK_SIO_DEFERRED   0x01
#define WK_SIO_NO_CANCEL  0x02
#define WK_SIO_WITH_KEY   0x04
#define WK_SIO_NO_KEY     0x08
#define WK_SIO_CANCELABLE 0x10
#define WK_SIO_PENDING    (WK_SIO_WITH_KEY | WK_SIO_NO_KEY | WK_SIO_CANCELABLE)

static BOOLEAN noCancel(PDEVICE_OBJECT device)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    return extra && (extra->StartIoFlags & WK_SIO_NO_CANCEL);
}

static VOID NTAPI ioSetStartIoAttributes(PDEVICE_OBJECT device, BOOLEAN deferred, BOOLEAN nonCancelable)
{
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    if (!extra) {
        WkPlatDebug("WINWDM: IoSetStartIoAttributes on a device stage 2 did not make\r\n");
        return;
    }
    /* Set, never cleared, as on XP. */
    if (deferred) extra->StartIoFlags |= WK_SIO_DEFERRED;
    if (nonCancelable) extra->StartIoFlags |= WK_SIO_NO_CANCEL;
}

static VOID deferredStarts(PDEVICE_OBJECT device, WK_DEVICE_EXTRA *extra, UCHAR flags, ULONG key);

/* One processor: raising to DISPATCH_LEVEL is the cancel spin lock
 * (vxd_hio.c), so holding it and being at DISPATCH_LEVEL are one thing. */
static VOID NTAPI ioStartPacket(PDEVICE_OBJECT device, PIRP irp, PULONG key, PDRIVER_CANCEL cancel)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    PKDEVICE_QUEUE_ENTRY entry = &irp->Tail.Overlay.DeviceQueueEntry;
    if (cancel) irp->CancelRoutine = cancel;
    if (key ? keInsertByKeyDeviceQueue(&device->DeviceQueue, entry, *key) : keInsertDeviceQueue(&device->DeviceQueue, entry)) {
        /* Cancelled before it was queued, when it had no routine yet. */
        if (cancel && irp->Cancel && irp->CancelRoutine) {
            irp->CancelRoutine = NULL;
            irp->CancelIrql = old;
            cancel(device, irp);       /* releases the cancel lock to CancelIrql */
            return;
        }
    } else {
        WK_DEVICE_EXTRA *extra = WkIoExtra(device);
        device->CurrentIrp = irp;
        if (cancel && noCancel(device)) irp->CancelRoutine = NULL;
        /* A deferred StartIo is running from here as from a start of the
         * next packet: a start it asks is kept and made when it returns. */
        if (extra && (extra->StartIoFlags & WK_SIO_DEFERRED)) {
            ++extra->StartIoCount;
            if (device->DriverObject->DriverStartIo) device->DriverObject->DriverStartIo(device, irp);
            if (!--extra->StartIoCount && (extra->StartIoFlags & (WK_SIO_WITH_KEY | WK_SIO_NO_KEY)))
                deferredStarts(device, extra, (UCHAR)(extra->StartIoFlags & WK_SIO_PENDING), extra->StartIoKey);
        } else if (device->DriverObject->DriverStartIo) device->DriverObject->DriverStartIo(device, irp);
    }
    WvKfLowerIrql(old);
}

/* At DISPATCH_LEVEL: the next packet to StartIo. */
static VOID startNextNow(PDEVICE_OBJECT device, BOOLEAN keyed, ULONG key, BOOLEAN cancelable)
{
    PKDEVICE_QUEUE_ENTRY entry;
    device->CurrentIrp = NULL;
    entry = removeQueue(&device->DeviceQueue, keyed, key, FALSE);
    if (entry) {
        PIRP irp = CONTAINING_RECORD(entry, IRP, Tail.Overlay.DeviceQueueEntry);
        device->CurrentIrp = irp;
        if (cancelable && noCancel(device)) irp->CancelRoutine = NULL;
        if (device->DriverObject->DriverStartIo) device->DriverObject->DriverStartIo(device, irp);
    }
}

/* A deferred StartIo: a start asked while one runs is kept (the last one's
 * key and kind) and made when the running one returns; one processor at
 * DISPATCH_LEVEL, so only StartIo itself asks while it runs. */
static VOID deferredStarts(PDEVICE_OBJECT device, WK_DEVICE_EXTRA *extra, UCHAR flags, ULONG key)
{
    for (;;) {
        if (++extra->StartIoCount > 1) {
            extra->StartIoFlags = (UCHAR)((extra->StartIoFlags & ~WK_SIO_PENDING) | flags);
            extra->StartIoKey = key;
        } else {
            extra->StartIoFlags &= (UCHAR)~WK_SIO_PENDING;
            extra->StartIoKey = 0;
            startNextNow(device, (BOOLEAN)((flags & WK_SIO_WITH_KEY) != 0), key, (BOOLEAN)((flags & WK_SIO_CANCELABLE) != 0));
        }
        if (--extra->StartIoCount) break;
        flags = (UCHAR)(extra->StartIoFlags & WK_SIO_PENDING);
        key = extra->StartIoKey;
        if (!(flags & (WK_SIO_WITH_KEY | WK_SIO_NO_KEY))) break;
    }
}

static VOID startNext(PDEVICE_OBJECT device, BOOLEAN keyed, ULONG key, BOOLEAN cancelable)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    UCHAR flags = (UCHAR)((keyed ? WK_SIO_WITH_KEY : WK_SIO_NO_KEY) | (cancelable ? WK_SIO_CANCELABLE : 0));
    if (!extra || !(extra->StartIoFlags & WK_SIO_DEFERRED)) startNextNow(device, keyed, key, cancelable);
    else deferredStarts(device, extra, flags, key);
    WvKfLowerIrql(old);
}

static VOID NTAPI ioStartNextPacket(PDEVICE_OBJECT device, BOOLEAN cancelable) { startNext(device, FALSE, 0, cancelable); }
static VOID NTAPI ioStartNextPacketByKey(PDEVICE_OBJECT device, BOOLEAN cancelable, ULONG key)
{
    startNext(device, TRUE, key, cancelable);
}

/* ------------------------------------------------------------------ */
/* I/O timers: one a device, once a second at DISPATCH_LEVEL           */
/* ------------------------------------------------------------------ */

typedef VOID (NTAPI *IO_TIMER_CALL)(PDEVICE_OBJECT device, PVOID context);
typedef struct _WK_IO_TIMER {
    struct _WK_IO_TIMER *Next;
    PDEVICE_OBJECT Device;             /* referenced */
    IO_TIMER_CALL Routine;
    PVOID Context;
    BOOLEAN Running;
} WK_IO_TIMER;
static WK_IO_TIMER *ioTimers;
static KTIMER ioTimer;
static KDPC ioTimerDpc;
static BOOLEAN ioTimerMade, ioTimerSet;

typedef VOID (NTAPI *INITIALIZE_TIMER)(PKTIMER timer);
typedef BOOLEAN (NTAPI *SET_TIMER_EX)(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc);
typedef BOOLEAN (NTAPI *CANCEL_TIMER)(PKTIMER timer);

static WK_IO_TIMER *timerOf(PDEVICE_OBJECT device)
{
    WK_IO_TIMER *t;
    for (t = ioTimers; t && t->Device != device; t = t->Next) ;
    return t;
}

/* A deleted device's timer goes at the next look at the list: its routine
 * is never called again, and its reference is given back then. Called at
 * DISPATCH_LEVEL; TRUE while any timer runs. */
static BOOLEAN sweepTimers(VOID)
{
    WK_IO_TIMER **link = &ioTimers, *t;
    BOOLEAN running = FALSE;
    while ((t = *link) != NULL) {
        WK_DEVICE_EXTRA *extra = WkIoExtra(t->Device);
        if (extra && extra->Deleted) {
            *link = t->Next;
            WkObjectDereference(t->Device);
            WkPoolFree(t);
            continue;
        }
        if (t->Running) running = TRUE;
        link = &t->Next;
    }
    return running;
}

/* Runs or stops the one system timer as the list asks. */
static VOID armTimers(VOID)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    BOOLEAN running = sweepTimers();
    if (running && !ioTimerSet) {
        LARGE_INTEGER due;
        due.QuadPart = -10000000;
        ((SET_TIMER_EX)service("KeSetTimerEx"))(&ioTimer, due, 1000, &ioTimerDpc);
    } else if (!running && ioTimerSet)
        ((CANCEL_TIMER)service("KeCancelTimer"))(&ioTimer);
    ioTimerSet = running;
    WvKfLowerIrql(old);
}

static VOID NTAPI timerTick(PKDPC dpc, PVOID context, PVOID argument1, PVOID argument2)
{
    WK_IO_TIMER *t;
    (void)dpc; (void)context; (void)argument1; (void)argument2;
    armTimers();
    for (t = ioTimers; t; t = t->Next) {
        /* A routine may delete a device, whose entry stays until the next
         * sweep. It may start a timer: with the system timer set, as it is
         * in this walk, a start makes no sweep. */
        WK_DEVICE_EXTRA *extra = WkIoExtra(t->Device);
        if (t->Running && extra && !extra->Deleted) t->Routine(t->Device, t->Context);
    }
}

static VOID NTAPI ioStartTimer(PDEVICE_OBJECT device)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    WK_IO_TIMER *t = timerOf(device);
    if (t) t->Running = TRUE;
    /* While the system timer runs its next tick sees the start. */
    if (t && !ioTimerSet) armTimers();
    WvKfLowerIrql(old);
}

/* The next tick stops the system timer when nothing runs. */
static VOID NTAPI ioStopTimer(PDEVICE_OBJECT device)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    WK_IO_TIMER *t = timerOf(device);
    if (t) t->Running = FALSE;
    WvKfLowerIrql(old);
}

static NTSTATUS NTAPI ioInitializeTimer(PDEVICE_OBJECT device, IO_TIMER_CALL routine, PVOID context)
{
    KIRQL old;
    WK_IO_TIMER *t, *fresh;
    if (!WkIoExtra(device) || !routine) return STATUS_INVALID_PARAMETER;
    fresh = WkPoolAllocate(sizeof(*fresh));
    old = WvKfRaiseIrql(DISPATCH_LEVEL);
    if (!ioTimerMade) {
        ((INITIALIZE_TIMER)service("KeInitializeTimer"))(&ioTimer);
        WvKeInitializeDpc(&ioTimerDpc, timerTick, NULL);
        ioTimerMade = TRUE;
    }
    t = timerOf(device);
    if (!t && fresh) {
        t = fresh;
        fresh = NULL;
        WkObjectReference(device);
        t->Device = device;
        t->Running = FALSE;
        t->Next = ioTimers;
        ioTimers = t;
    }
    if (t) {
        t->Routine = routine;
        t->Context = context;
    }
    WvKfLowerIrql(old);
    if (fresh) WkPoolFree(fresh);
    return t ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

/* ------------------------------------------------------------------ */
/* Share access                                                        */
/* ------------------------------------------------------------------ */

static VOID fileAccess(PFILE_OBJECT file, ACCESS_MASK access, ULONG share)
{
    BOOLEAN any;
    file->ReadAccess = (access & (FILE_READ_DATA | FILE_EXECUTE)) != 0;
    file->WriteAccess = (access & (FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
    file->DeleteAccess = (access & DELETE) != 0;
    any = file->ReadAccess || file->WriteAccess || file->DeleteAccess;
    file->SharedRead = any && (share & FILE_SHARE_READ);
    file->SharedWrite = any && (share & FILE_SHARE_WRITE);
    file->SharedDelete = any && (share & FILE_SHARE_DELETE);
}

static VOID addShare(PFILE_OBJECT file, PSHARE_ACCESS share)
{
    if (!file->ReadAccess && !file->WriteAccess && !file->DeleteAccess) return;
    share->OpenCount++;
    share->Readers += file->ReadAccess;
    share->Writers += file->WriteAccess;
    share->Deleters += file->DeleteAccess;
    share->SharedRead += file->SharedRead;
    share->SharedWrite += file->SharedWrite;
    share->SharedDelete += file->SharedDelete;
}

static NTSTATUS NTAPI ioCheckShareAccess(ACCESS_MASK access, ULONG desired, PFILE_OBJECT file, PSHARE_ACCESS share,
    BOOLEAN update)
{
    fileAccess(file, access, desired);
    if (!file->ReadAccess && !file->WriteAccess && !file->DeleteAccess) return STATUS_SUCCESS;
    if ((file->ReadAccess && share->SharedRead < share->OpenCount) ||
        (file->WriteAccess && share->SharedWrite < share->OpenCount) ||
        (file->DeleteAccess && share->SharedDelete < share->OpenCount) ||
        (share->Readers && !file->SharedRead) || (share->Writers && !file->SharedWrite) ||
        (share->Deleters && !file->SharedDelete)) return STATUS_SHARING_VIOLATION;
    if (update) addShare(file, share);
    return STATUS_SUCCESS;
}

static VOID NTAPI ioSetShareAccess(ACCESS_MASK access, ULONG desired, PFILE_OBJECT file, PSHARE_ACCESS share)
{
    share->OpenCount = share->Readers = share->Writers = share->Deleters = 0;
    share->SharedRead = share->SharedWrite = share->SharedDelete = 0;
    fileAccess(file, access, desired);
    addShare(file, share);
}

/* ------------------------------------------------------------------ */
/* Lookaside lists                                                     */
/* ------------------------------------------------------------------ */

/* The non-paged list's allocate and free are the DDK's inlines, compiled
 * into the driver: they use the list head, the depth, the type, size and
 * tag and the two routines, and ExInterlocked{Pop,Push}EntrySList. */
typedef PVOID (NTAPI *LIST_ALLOCATE)(POOL_TYPE type, SIZE_T bytes, ULONG tag);
typedef VOID (NTAPI *LIST_FREE)(PVOID block);
static PVOID NTAPI listAllocate(POOL_TYPE type, SIZE_T bytes, ULONG tag) { (void)type; (void)tag; return WkPoolAllocate(bytes); }
static VOID NTAPI listFree(PVOID block) { WkPoolFree(block); }

typedef struct _WK_LINK { struct _WK_LINK *Next; } WK_LINK;
/* The head's first word, whatever the headers call its members. */
typedef WK_LINK *WK_MAY_ALIAS WK_FIRST;
#define LIST_FIRST(list) (*(WK_FIRST *)(PVOID)&(list)->ListHead)

static PVOID popList(PGENERAL_LOOKASIDE list)
{
    ULONG token = WkPlatDisable();
    WK_LINK *first = LIST_FIRST(list);
    if (first) {
        LIST_FIRST(list) = first->Next;
        --list->ListHead.Depth;
        ++list->ListHead.Sequence;
    }
    WkPlatRestore(token);
    return first;
}

static VOID pushList(PGENERAL_LOOKASIDE list, PVOID block)
{
    ULONG token = WkPlatDisable();
    ((WK_LINK *)block)->Next = LIST_FIRST(list);
    LIST_FIRST(list) = block;
    ++list->ListHead.Depth;
    ++list->ListHead.Sequence;
    WkPlatRestore(token);
}

static VOID makeList(PGENERAL_LOOKASIDE list, POOL_TYPE type, PVOID allocate, PVOID release, SIZE_T size, ULONG tag,
    USHORT depth)
{
    PUCHAR p = (PUCHAR)list;
    ULONG i;
    for (i = 0; i < sizeof(*list); ++i) p[i] = 0;
    list->Type = type;
    list->Tag = tag;
    /* A freed block carries the list's link. */
    list->Size = (ULONG)(size < sizeof(WK_LINK) ? sizeof(WK_LINK) : size);
    list->Depth = depth ? depth : 4;
    list->MaximumDepth = 256;
    list->Allocate = allocate ? allocate : (PVOID)listAllocate;
    list->Free = release ? release : (PVOID)listFree;
}

static VOID NTAPI exInitializeNPagedLookasideList(PNPAGED_LOOKASIDE_LIST list, PVOID allocate, PVOID release,
    ULONG flags, SIZE_T size, ULONG tag, USHORT depth)
{
    (void)flags;
    makeList(&list->L, NonPagedPool, allocate, release, size, tag, depth);
    /* The spin lock field: Lock in the Windows 2000 DDK's ntddk.h,
     * Lock__ObsoleteButDoNotDelete in MinGW-w64's; the same offset. */
#ifdef _MSC_VER
    list->Lock = 0;
#else
    *(PKSPIN_LOCK)&list->Lock__ObsoleteButDoNotDelete = 0;
#endif
}

static VOID NTAPI exInitializePagedLookasideList(PPAGED_LOOKASIDE_LIST list, PVOID allocate, PVOID release,
    ULONG flags, SIZE_T size, ULONG tag, USHORT depth)
{
    (void)flags;
    makeList(&list->L, PagedPool, allocate, release, size, tag, depth);
}

static VOID emptyList(PGENERAL_LOOKASIDE list)
{
    PVOID block;
    while ((block = popList(list)) != NULL) ((LIST_FREE)list->Free)(block);
}
static VOID NTAPI exDeleteNPagedLookasideList(PNPAGED_LOOKASIDE_LIST list) { emptyList(&list->L); }
static VOID NTAPI exDeletePagedLookasideList(PPAGED_LOOKASIDE_LIST list) { emptyList(&list->L); }

static PVOID NTAPI exAllocateFromPagedLookasideList(PPAGED_LOOKASIDE_LIST list)
{
    PVOID block;
    list->L.TotalAllocates++;
    block = popList(&list->L);
    if (block) return block;
    list->L.AllocateMisses++;
    return ((LIST_ALLOCATE)list->L.Allocate)(list->L.Type, list->L.Size, list->L.Tag);
}

static VOID NTAPI exFreeToPagedLookasideList(PPAGED_LOOKASIDE_LIST list, PVOID block)
{
    list->L.TotalFrees++;
    if (list->L.ListHead.Depth >= list->L.Depth) {
        list->L.FreeMisses++;
        ((LIST_FREE)list->L.Free)(block);
    } else pushList(&list->L, block);
}

/* ------------------------------------------------------------------ */
/* Named notification events                                           */
/* ------------------------------------------------------------------ */

/* The name is stage 2's, shared between hosted drivers: no Win32 program of
 * Windows 95 reaches it. The event lives while a handle to it is open. */
typedef struct _WK_NAMED_EVENT {
    KEVENT Event;
    struct _WK_NAMED_EVENT *Next;
    ULONG Chars;
    WCHAR Name[1];
} WK_NAMED_EVENT;
static WK_NAMED_EVENT *namedEvents;

static WCHAR fold(WCHAR c) { return c >= 'a' && c <= 'z' ? (WCHAR)(c - 32) : c; }

static VOID removeEvent(PVOID body)
{
    WK_NAMED_EVENT **link;
    for (link = &namedEvents; *link; link = &(*link)->Next)
        if (*link == body) {
            *link = (*link)->Next;
            return;
        }
}

/* The name is one namespace for both kinds: a second call with the name of
 * an event made as the other kind gets that event, with its own kind, as
 * the object manager gives the name's object. */
static PKEVENT createNamedEvent(PUNICODE_STRING name, PHANDLE handle, EVENT_TYPE type)
{
    WK_NAMED_EVENT *event;
    ULONG chars, i;
    if (!name || !name->Buffer || !name->Length || !handle) return NULL;
    chars = name->Length / sizeof(WCHAR);
    for (event = namedEvents; event; event = event->Next) {
        if (event->Chars != chars) continue;
        for (i = 0; i < chars && fold(event->Name[i]) == fold(name->Buffer[i]); ++i) ;
        if (i == chars) break;
    }
    if (event) WkObjectReference(event);
    else {
        event = WkObjectCreate((ULONG)(sizeof(*event) + chars * sizeof(WCHAR)), WK_OBJECT_OTHER, removeEvent);
        if (!event) return NULL;
        WvKeInitializeEvent(&event->Event, type, TRUE);
        event->Chars = chars;
        for (i = 0; i < chars; ++i) event->Name[i] = name->Buffer[i];
        event->Next = namedEvents;
        namedEvents = event;
    }
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)event);
    if (*handle) return &event->Event;
    WkObjectDereference(event);
    return NULL;
}

static PKEVENT NTAPI ioCreateNotificationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return createNamedEvent(name, handle, NotificationEvent);
}

static PKEVENT NTAPI ioCreateSynchronizationEvent(PUNICODE_STRING name, PHANDLE handle)
{
    return createNamedEvent(name, handle, SynchronizationEvent);
}

/* ------------------------------------------------------------------ */
/* Error log entries: written to the debug port                        */
/* ------------------------------------------------------------------ */

static PVOID NTAPI ioAllocateErrorLogEntry(PVOID object, UCHAR size)
{
    (void)object;
    if (size < sizeof(IO_ERROR_LOG_PACKET)) return NULL;
    return WkPoolAllocate(size);
}

/* An entry that is not to be written: nothing else holds it. */
static VOID NTAPI ioFreeErrorLogEntry(PVOID entry) { WkPoolFree(entry); }

static VOID NTAPI ioWriteErrorLogEntry(PVOID entry)
{
    static const char digits[] = "0123456789abcdef", head[] = "WINWDM: error log entry ";
    char line[sizeof(head) + 10];
    ULONG code = (ULONG)((PIO_ERROR_LOG_PACKET)entry)->ErrorCode, i, n;
    for (n = 0; head[n]; ++n) line[n] = head[n];
    for (i = 0; i < 8; ++i) line[n++] = digits[(code >> (28 - 4 * i)) & 15];
    line[n++] = '\r';
    line[n++] = '\n';
    line[n] = 0;
    WkPlatDebug(line);
    WkPoolFree(entry);
}

/* ------------------------------------------------------------------ */
/* Ports, the counter, small services                                  */
/* ------------------------------------------------------------------ */

#define PORTS(NAME, T, WIDTH)                                                                     \
static VOID NTAPI read##NAME(T *port, T *buffer, ULONG count)                                      \
{ while (count--) *buffer++ = (T)WkPlatPortRead((USHORT)(ULONG_PTR)port, WIDTH); }                 \
static VOID NTAPI write##NAME(T *port, T *buffer, ULONG count)                                     \
{ while (count--) WkPlatPortWrite((USHORT)(ULONG_PTR)port, WIDTH, *buffer++); }
PORTS(Uchar, UCHAR, 1)
PORTS(Ushort, USHORT, 2)
PORTS(Ulong, ULONG, 4)

static VOID NTAPI keFlushWriteBuffer(VOID) { }

/* The scheduler's clock: 100 ns units, a millisecond a step. The value is
 * returned in EDX:EAX, as a driver's compiler expects of the union. */
static LONGLONG NTAPI keQueryPerformanceCounter(PLARGE_INTEGER frequency)
{
    if (frequency) frequency->QuadPart = 10000000;
    return (LONGLONG)WkSchedInterruptTime();
}

/* No APC is delivered to a hosted driver's thread. */
static VOID NTAPI criticalRegion(VOID) { }

static KPROCESSOR_MODE NTAPI exGetPreviousMode(VOID) { return KernelMode; }
static PVOID NTAPI exAllocatePoolWithQuota(POOL_TYPE type, SIZE_T bytes) { (void)type; return WkPoolAllocate(bytes); }
static ULONG NTAPI mmQuerySystemSize(VOID) { return 0; }       /* MmSmallSystem */

static PMDL NTAPI mmCreateMdl(PMDL mdl, PVOID base, SIZE_T length)
{
    ULONG_PTR start = (ULONG_PTR)base;
    if (!mdl) return WvIoAllocateMdl(base, (ULONG)length, FALSE, FALSE, NULL);
    mdl->Next = NULL;
    mdl->Size = (CSHORT)(sizeof(MDL) + sizeof(ULONG) * (((start & 4095) + length + 4095) >> 12));
    mdl->MdlFlags = 0;
    mdl->StartVa = (PVOID)(start & ~(ULONG_PTR)4095);
    mdl->ByteOffset = (ULONG)(start & 4095);
    mdl->ByteCount = (ULONG)length;
    return mdl;
}

static PVOID NTAPI mmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    char text[64];
    PVOID address;
    if (!name || !name->Buffer || !name->Length || !WkUnicodeToAnsi(name, text, sizeof(text))) return NULL;
    address = service(text);
    return address ? address : WkLoaderLookup("hal.dll", text);
}

static NTSTATUS NTAPI ioAttachDevice(PDEVICE_OBJECT source, PUNICODE_STRING target, PDEVICE_OBJECT *attached)
{
    PDEVICE_OBJECT device;
    if (!attached) return STATUS_INVALID_PARAMETER;
    *attached = NULL;
    device = WkNameResolve(target);
    if (!device) return STATUS_OBJECT_NAME_NOT_FOUND;
    *attached = WvIoAttachDeviceToDeviceStack(source, device);
    return *attached ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

/* ------------------------------------------------------------------ */
/* Sections: the one section there is, \Device\PhysicalMemory             */
/* ------------------------------------------------------------------ */

/* A view is at a system address, for ring-0 code: no program of Windows 95
 * is given one. The VMM maps physical memory and cannot unmap it, so a view
 * let go keeps its address for the next view of the same range. */
#define VIEW_UNIT 0x10000UL            /* NT's allocation granularity */
typedef struct _WK_VIEW {
    struct _WK_VIEW *Next;
    ULONG Physical, Bytes;
    PUCHAR Base;
    BOOLEAN Open;
} WK_VIEW;
static WK_VIEW *views;
static PVOID physicalMemory;           /* the section object, while one is open */

static VOID removeSection(PVOID body) { if (physicalMemory == body) physicalMemory = NULL; }

static NTSTATUS NTAPI zwOpenSection(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    static const char wanted[] = "\\DEVICE\\PHYSICALMEMORY";
    PUNICODE_STRING name = attributes ? attributes->ObjectName : NULL;
    ULONG i;
    (void)access;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (!name || !name->Buffer || attributes->RootDirectory) return STATUS_OBJECT_NAME_NOT_FOUND;
    for (i = 0; wanted[i] && i < name->Length / sizeof(WCHAR) && fold(name->Buffer[i]) == (WCHAR)wanted[i]; ++i) ;
    if (wanted[i] || i != name->Length / sizeof(WCHAR)) return STATUS_OBJECT_NAME_NOT_FOUND;
    if (physicalMemory) WkObjectReference(physicalMemory);
    else physicalMemory = WkObjectCreate(sizeof(ULONG), WK_OBJECT_OTHER, removeSection);
    if (!physicalMemory) return STATUS_INSUFFICIENT_RESOURCES;
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)physicalMemory);
    if (*handle) return STATUS_SUCCESS;
    WkObjectDereference(physicalMemory);
    return STATUS_INSUFFICIENT_RESOURCES;
}

/* The offset goes down to 64 KB, as documented, and the view grows by as
 * much, so that the caller finds its bytes at base + (what it asked for - the
 * offset it gets), as drivers do on NT. (NT 4.0 gives this section's offset
 * back as it was, and a base that fits it.) */
static NTSTATUS NTAPI zwMapViewOfSection(HANDLE section, HANDLE process, PVOID *base, ULONG_PTR zeroBits, SIZE_T commit,
    PLARGE_INTEGER offset, PSIZE_T size, SECTION_INHERIT inherit, ULONG type, ULONG protect)
{
    ULONG_PTR object;
    ULONG physical = 0, below, bytes;
    WK_VIEW *view;
    (void)commit; (void)inherit; (void)type; (void)protect;
    if (!WkHandleLookup(section, WK_HANDLE_OBJECT, &object)) return STATUS_INVALID_HANDLE;
    if (!object || (PVOID)object != physicalMemory) return STATUS_OBJECT_TYPE_MISMATCH;
    if (!base || !size) return STATUS_INVALID_PARAMETER;
    /* The current process alone, and an address of the system's choice: the
     * high address bits are never zero. */
    if (process != (HANDLE)(LONG_PTR)-1) return STATUS_INVALID_HANDLE;
    if (*base) return STATUS_CONFLICTING_ADDRESSES;
    if (zeroBits > 20) return STATUS_INVALID_PARAMETER_4;
    if (zeroBits) return STATUS_NO_MEMORY;
    if (offset) {
        if (offset->QuadPart < 0 || offset->QuadPart > WK_S64C(0xffffffff)) return STATUS_INVALID_VIEW_SIZE;
        physical = offset->LowPart;
    }
    below = physical & (VIEW_UNIT - 1);
    physical -= below;
    /* "To the end of the section" would be all 4 GB. */
    if (!*size || *size > 0x7fffffffUL) return STATUS_INVALID_VIEW_SIZE;
    bytes = (ULONG)((*size + below + 4095) & ~(SIZE_T)4095);
    if (bytes > (ULONGLONG)WK_U64C(0x100000000) - physical) return STATUS_INVALID_VIEW_SIZE;
    for (view = views; view; view = view->Next)
        if (!view->Open && view->Physical == physical && view->Bytes == bytes) break;
    if (!view) {
        view = WkPoolAllocate(sizeof(*view));
        if (!view) return STATUS_INSUFFICIENT_RESOURCES;
        view->Base = WkPlatMapPhysical(physical, bytes);
        if (!view->Base) {
            WkPoolFree(view);
            return STATUS_NO_MEMORY;
        }
        view->Physical = physical;
        view->Bytes = bytes;
        view->Next = views;
        views = view;
    }
    view->Open = TRUE;
    *base = view->Base;
    *size = bytes;
    if (offset) offset->QuadPart = physical;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI zwUnmapViewOfSection(HANDLE process, PVOID address)
{
    WK_VIEW *view;
    if (process != (HANDLE)(LONG_PTR)-1) return STATUS_INVALID_HANDLE;
    for (view = views; view; view = view->Next)
        if (view->Open && (PUCHAR)address >= view->Base && (ULONG_PTR)((PUCHAR)address - view->Base) < view->Bytes) {
            view->Open = FALSE;
            return STATUS_SUCCESS;
        }
    return STATUS_NOT_MAPPED_VIEW;
}

/* Object types: ObReferenceObjectByHandle and ByPointer take any. */
static UCHAR typeBodies[3];
static PVOID eventType = &typeBodies[0], semaphoreType = &typeBodies[1], fileType = &typeBodies[2];
static BOOLEAN debuggerNotPresent = TRUE, multiByte = FALSE;

/* The critical region is nothing here (no APC is delivered to a thread of
 * this backend), so no thread has its APCs disabled. */
static BOOLEAN NTAPI keAreApcsDisabled(VOID) { return FALSE; }

const WK_EXPORT WkWdmExports[] = {
    { "IoInitializeRemoveLockEx", (PVOID)ioInitializeRemoveLockEx },
    { "IoAcquireRemoveLockEx", (PVOID)ioAcquireRemoveLockEx },
    { "IoReleaseRemoveLockEx", (PVOID)ioReleaseRemoveLockEx },
    { "IoReleaseRemoveLockAndWaitEx", (PVOID)ioReleaseRemoveLockAndWaitEx },
    { "KeInitializeDeviceQueue", (PVOID)keInitializeDeviceQueue },
    { "KeInsertDeviceQueue", (PVOID)keInsertDeviceQueue },
    { "KeInsertByKeyDeviceQueue", (PVOID)keInsertByKeyDeviceQueue },
    { "KeRemoveDeviceQueue", (PVOID)keRemoveDeviceQueue },
    { "KeRemoveByKeyDeviceQueue", (PVOID)keRemoveByKeyDeviceQueue },
    { "KeRemoveByKeyDeviceQueueIfBusy", (PVOID)keRemoveByKeyDeviceQueueIfBusy },
    { "KeRemoveEntryDeviceQueue", (PVOID)keRemoveEntryDeviceQueue },
    { "IoStartPacket", (PVOID)ioStartPacket },
    { "IoStartNextPacket", (PVOID)ioStartNextPacket },
    { "IoSetStartIoAttributes", (PVOID)ioSetStartIoAttributes },
    { "IoStartNextPacketByKey", (PVOID)ioStartNextPacketByKey },
    { "IoInitializeTimer", (PVOID)ioInitializeTimer },
    { "IoStartTimer", (PVOID)ioStartTimer },
    { "IoStopTimer", (PVOID)ioStopTimer },
    { "IoCheckShareAccess", (PVOID)ioCheckShareAccess },
    { "IoSetShareAccess", (PVOID)ioSetShareAccess },
    { "ExInitializeNPagedLookasideList", (PVOID)exInitializeNPagedLookasideList },
    { "ExInitializePagedLookasideList", (PVOID)exInitializePagedLookasideList },
    { "ExDeleteNPagedLookasideList", (PVOID)exDeleteNPagedLookasideList },
    { "ExDeletePagedLookasideList", (PVOID)exDeletePagedLookasideList },
    { "ExAllocateFromPagedLookasideList", (PVOID)exAllocateFromPagedLookasideList },
    { "ExFreeToPagedLookasideList", (PVOID)exFreeToPagedLookasideList },
    { "IoCreateNotificationEvent", (PVOID)ioCreateNotificationEvent },
    { "IoCreateSynchronizationEvent", (PVOID)ioCreateSynchronizationEvent },
    { "IoAllocateErrorLogEntry", (PVOID)ioAllocateErrorLogEntry },
    { "IoFreeErrorLogEntry", (PVOID)ioFreeErrorLogEntry },
    { "IoWriteErrorLogEntry", (PVOID)ioWriteErrorLogEntry },
    { "READ_PORT_BUFFER_UCHAR", (PVOID)readUchar },
    { "READ_PORT_BUFFER_USHORT", (PVOID)readUshort },
    { "READ_PORT_BUFFER_ULONG", (PVOID)readUlong },
    { "WRITE_PORT_BUFFER_UCHAR", (PVOID)writeUchar },
    { "WRITE_PORT_BUFFER_USHORT", (PVOID)writeUshort },
    { "WRITE_PORT_BUFFER_ULONG", (PVOID)writeUlong },
    { "KeFlushWriteBuffer", (PVOID)keFlushWriteBuffer },
    { "KeQueryPerformanceCounter", (PVOID)keQueryPerformanceCounter },
    { "KeEnterCriticalRegion", (PVOID)criticalRegion },
    { "KeAreApcsDisabled", (PVOID)keAreApcsDisabled },
    { "KeLeaveCriticalRegion", (PVOID)criticalRegion },
    { "ExGetPreviousMode", (PVOID)exGetPreviousMode },
    { "ExAllocatePoolWithQuota", (PVOID)exAllocatePoolWithQuota },
    { "MmQuerySystemSize", (PVOID)mmQuerySystemSize },
    { "MmCreateMdl", (PVOID)mmCreateMdl },
    { "MmGetSystemRoutineAddress", (PVOID)mmGetSystemRoutineAddress },
    { "IoAttachDevice", (PVOID)ioAttachDevice },
    { "ZwOpenSection", (PVOID)zwOpenSection },
    { "ZwMapViewOfSection", (PVOID)zwMapViewOfSection },
    { "ZwUnmapViewOfSection", (PVOID)zwUnmapViewOfSection },
    { "ExEventObjectType", (PVOID)&eventType },
    { "ExSemaphoreObjectType", (PVOID)&semaphoreType },
    { "IoFileObjectType", (PVOID)&fileType },
    { "KdDebuggerNotPresent", (PVOID)&debuggerNotPresent },
    { "NlsMbCodePageTag", (PVOID)&multiByte },
    { NULL, NULL }
};
