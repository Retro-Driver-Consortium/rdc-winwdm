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
#include "vxd_plat31.h"
#include <stddef.h>
#include "wdmsvc.h"
#include "wdm600.h"
#include "wdmsd.h"
#include "wdremovedbg.h"
#ifndef WK_HOST_TEST
#include "vxd_plat31.h"
#include "wdmkmdf.h"
#include "wkmoduleinfo.h"

/* Keep these cells in the VxD's resident sections. MSVC 6 otherwise
 * emits the portable table's tentative definitions as COFF communals. */
BOOLEAN WkKmdfDebuggerEnabled = FALSE;
ULONG_PTR WkKmdfBugCheckData[5] = { 0 };
PVOID WkKmdfDeviceObjectType = NULL;
#include "wdmkmdf.c"
#endif

/* ------------------------------------------------------------------ */
/* Hooks of the portable routines                                      */
/* ------------------------------------------------------------------ */

extern WK_U64 WK_CDECL WhUnsignedDiv(WK_U64, WK_U64);

static PVOID service(const char *name) { return WkLoaderLookup("ntoskrnl.exe", name); }

void *WkRtlAllocate(unsigned long bytes) { return WkPoolAllocate(bytes); }
PVOID WkSvcAllocate(ULONG bytes) { return WkPoolAllocate(bytes); }
VOID WkSvcFree(PVOID block) { WkPoolFree(block); }
BOOLEAN WkSvcHoldDriver(PDRIVER_OBJECT driver) { WkObjectReference(driver); return TRUE; }
VOID Wk600ReferenceObject(PVOID object) { WkObjectReference(object); }
VOID Wk600DereferenceObject(PVOID object) { WkObjectDereference(object); }
VOID WkSvcReleaseDriver(PDRIVER_OBJECT driver) { WkObjectDereference(driver); }
KIRQL WkSvcLock(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }
VOID WkSvcUnlock(KIRQL old) { WvKfLowerIrql(old); }

#ifndef WK_HOST_TEST
ULONG WkKmdfSelectedLevel(VOID) { return WkPlat31WdmLevel(); }

NTSTATUS NTAPI WkKmdfQuerySystemInformation(ULONG infoClass, PVOID buffer, ULONG size, PULONG returned)
{
    if (infoClass == WK_SYSTEM_MODULE_INFORMATION && WkPlat31IsWindows95())
        return WkLoaderQueryModules(buffer, size, returned);
    if (returned) *returned = 0;
    return STATUS_NOT_SUPPORTED;
}

WCHAR NTAPI WkKmdfAnsiCharToUnicodeChar(PUCHAR *source)
{
    UCHAR bytes[2] = { 0, 0 };
    WCHAR result[2] = { ' ', ' ' };
    ULONG flags;

    bytes[0] = *(*source)++;
    if (WkIrql != PASSIVE_LEVEL)
        return (WCHAR)(bytes[0] < 0x80 ? bytes[0] : '?');

    /* OSR2 IFSMgr fetches the next byte before reporting a truncated
     * lead byte. Give that one-byte probe its own readable padding.
     * IFS.H defines MAP_FLAG_TRUNCATE (2) and MAP_FLAG_LOSS (1). */
    flags = WkPlatBcsToUni(result, bytes, 1);
    if (flags & 2) {
        bytes[1] = *(*source)++;
        flags = WkPlatBcsToUni(result, bytes, 2);
    }
    return (flags & 1) ? ' ' : result[0];
}

PVOID WkKmdfAllocateSecurityDescriptor(ULONG pool, ULONG size)
{
    /* Like ExAllocatePoolWithTag, all allocations are from the locked pool. */
    (void)pool;
    return WkPoolAllocate(size);
}

NTSTATUS WkKmdfCaptureUserSecurityDescriptor(PVOID input, ULONG pool, PVOID *output)
{
    /* Absolute descriptors can point to other user buffers. Without a
     * capture that probes each component, only kernel capture is served. */
    (void)input; (void)pool;
    *output = NULL;
    return STATUS_NOT_SUPPORTED;
}
#endif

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
    if (!lock || (size != WK_REMOVE_RETAIL_SIZE && size != WK_REMOVE_CHECKED_SIZE))
        return;
    WkRemoveInitializeDebug(lock, size, tag, minutes, high);
    lock->Common.Removed = FALSE;
    lock->Common.IoCount = 1;
    WvKeInitializeEvent(&lock->Common.RemoveEvent, SynchronizationEvent, FALSE);
}

static NTSTATUS NTAPI ioAcquireRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, PCSTR file, ULONG line, ULONG size)
{
    ULONG token = WkPlatDisable();
    NTSTATUS status = STATUS_SUCCESS;
    if (lock->Common.Removed) status = STATUS_DELETE_PENDING;
    else ++lock->Common.IoCount;
    WkPlatRestore(token);
    if (status == STATUS_SUCCESS)
        WkRemoveTrack(lock, size, tag, file, line);
    return status;
}

static VOID NTAPI ioReleaseRemoveLockEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    ULONG token;
    LONG left;
    WkRemoveUntrack(lock, size, tag);
    token = WkPlatDisable();
    left = --lock->Common.IoCount;
    WkPlatRestore(token);
    if (!left) WvKeSetEvent(&lock->Common.RemoveEvent, IO_NO_INCREMENT, FALSE);
}

static VOID NTAPI ioReleaseRemoveLockAndWaitEx(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    ULONG token;
    LONG left;
    token = WkPlatDisable();
    lock->Common.Removed = TRUE;
    left = lock->Common.IoCount -= 2;
    WkPlatRestore(token);
    if (left > 0) WvKeWaitForSingleObject(&lock->Common.RemoveEvent, Executive, KernelMode, FALSE, NULL);
    /* XP SP3 IoReleaseRemoveLockAndWaitEx, RVAs 0x142c29-0x142c42:
     * retain the remover's tracking record until outstanding references drain. */
    WkRemoveUntrack(lock, size, tag);
}

/* ------------------------------------------------------------------ */
/* Device queues and StartIo                                           */
/* ------------------------------------------------------------------ */

#define DQ_START WK_DEVICE_EXTRA
#define dqExtra WkIoExtra
static KIRQL dqRaise(VOID) { return WvKfRaiseIrql(DISPATCH_LEVEL); }
static VOID dqLower(KIRQL old) { WvKfLowerIrql(old); }
static ULONG dqQueueLock(PKDEVICE_QUEUE q, BOOLEAN raise)
{ (void)q; (void)raise; return WkPlatDisable(); }
static VOID dqQueueUnlock(PKDEVICE_QUEUE q, ULONG old, BOOLEAN raise)
{ (void)q; (void)raise; WkPlatRestore(old); }
static ULONG dqStateLock(DQ_START *s) { (void)s; return WkPlatDisable(); }
static VOID dqStateUnlock(DQ_START *s, ULONG old) { (void)s; WkPlatRestore(old); }
/* One processor: raising to DISPATCH_LEVEL is the cancel spin lock
 * (vxd_hio.c), so holding it and being at DISPATCH_LEVEL are one thing. */
static KIRQL dqCancelLock(VOID) { return dqRaise(); }
static VOID dqCancelUnlock(KIRQL old) { dqLower(old); }
static VOID dqNoRecord(VOID) { WkPlatDebug("WINWDM: IoSetStartIoAttributes on a device stage 2 did not make\r\n"); }
#define DQ_PRESERVE_FIFO_KEY() (WkPlat31IsWindows95())
#include "devqueue.c"
#undef DQ_PRESERVE_FIFO_KEY

static BOOLEAN NTAPI vxdRemoveEntryDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry)
{
    KIRQL old = WkIrql;
    BOOLEAN raise = WkPlat31IsWindows95() && old < DISPATCH_LEVEL;
    BOOLEAN removed;
    if (raise) dqRaise();
    removed = keRemoveEntryDeviceQueue(queue, entry);
    if (raise) dqLower(old);
    return removed;
}

static PVOID controllerAllocate(ULONG bytes)
{
    return WkObjectCreate(bytes, WK_OBJECT_OTHER, NULL);
}
#define controllerFree WkObjectDereference
#include "controller.c"

#define beepDisable WkPlatDisable
#define beepRestore WkPlatRestore
#define beepRead(port) ((UCHAR)WkPlatPortRead((port), 1))
#define beepWrite(port, value) WkPlatPortWrite((port), 1, (value))
#include "halbeep.c"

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
static WK_IO_TIMER *ioTimerNext;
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

/* Runs or stops the one system timer as the list asks, at DISPATCH_LEVEL. */
static VOID armTimers(VOID)
{
    WK_IO_TIMER *t;
    BOOLEAN running;
    for (t = ioTimers; t && !t->Running; t = t->Next) ;
    running = t != NULL;
    if (running && !ioTimerSet) {
        LARGE_INTEGER due;
        due.QuadPart = -10000000;
        ((SET_TIMER_EX)service("KeSetTimerEx"))(&ioTimer, due, 1000, &ioTimerDpc);
    } else if (!running && ioTimerSet)
        ((CANCEL_TIMER)service("KeCancelTimer"))(&ioTimer);
    ioTimerSet = running;
}

static VOID NTAPI ioDeleteTimer(PDEVICE_OBJECT device)
{
    KIRQL old = WvKfRaiseIrql(DISPATCH_LEVEL);
    WK_IO_TIMER **link = &ioTimers, *t;
    while ((t = *link) != NULL && t->Device != device) link = &t->Next;
    if (t) {
        *link = t->Next;
        if (ioTimerNext == t) ioTimerNext = t->Next;
        WkObjectDereference(device);
        WkPoolFree(t);
        armTimers();
    }
    WvKfLowerIrql(old);
}

static VOID NTAPI timerTick(PKDPC dpc, PVOID context, PVOID argument1, PVOID argument2)
{
    WK_IO_TIMER *t;
    (void)dpc; (void)context; (void)argument1; (void)argument2;
    armTimers();
    for (ioTimerNext = ioTimers; (t = ioTimerNext) != NULL;) {
        WK_DEVICE_EXTRA *extra = WkIoExtra(t->Device);
        /* A routine may free this entry or the next one. The deletion
         * hook advances the cursor if it removes the next entry. */
        ioTimerNext = t->Next;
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
    WK_DEVICE_EXTRA *extra = WkIoExtra(device);
    KIRQL old;
    WK_IO_TIMER *t, *fresh;
    if (!extra || !routine) return STATUS_INVALID_PARAMETER;
    fresh = WkPoolAllocate(sizeof(*fresh));
    old = WvKfRaiseIrql(DISPATCH_LEVEL);
    if (extra->Deleted) {
        WvKfLowerIrql(old);
        if (fresh) WkPoolFree(fresh);
        return STATUS_INVALID_PARAMETER;
    }
    if (!ioTimerMade) {
        ((INITIALIZE_TIMER)service("KeInitializeTimer"))(&ioTimer);
        WvKeInitializeDpc(&ioTimerDpc, timerTick, NULL);
        WkIoDeleteTimerHook = ioDeleteTimer;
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

#ifdef WK_PO_IDLE
/* ------------------------------------------------------------------ */
/* Idle detection's thread and clock (wdmpower.c)                      */
/* ------------------------------------------------------------------ */

static KEVENT idleWake;

/* One processor: an increment with interrupts masked is whole. */
ULONG WkSvcIncrement(volatile ULONG *cell)
{
    ULONG token = WkPlatDisable();
    ULONG value = *cell + 1;
    *cell = value;
    WkPlatRestore(token);
    return value;
}

VOID WkSvcIdleWake(VOID) { WvKeSetEvent(&idleWake, 0, FALSE); }

VOID WkSvcIdleWait(ULONG milliseconds)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)milliseconds * 10000;
    WvKeWaitForSingleObject(&idleWake, Executive, KernelMode, FALSE,
        milliseconds == WK_IDLE_FOREVER ? NULL : &due);
}

ULONG WkSvcIdleClock(VOID) { return WkPlatMilliseconds(); }

static VOID NTAPI idleThread(PVOID context)
{
    (void)context;
    WkPoIdleRun();
}

/* With stage 2's other threads; the shutdown's beginning ends it
 * (WkPoIdleClose), and nothing waits for that. */
VOID WkSvcIdleStart(VOID)
{
    WvKeInitializeEvent(&idleWake, SynchronizationEvent, FALSE);
    WkPoIdleOpen();
    if (!NT_SUCCESS(WkSchedCreateThread(idleThread, NULL, NULL))) {
        WkPoIdleClose();
        WkPlatDebug("WINWDM: no thread for idle detection\r\n");
    }
}
#endif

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
#ifdef _MSC_VER
/* Windows 2000 DDK ntddk.h, x86: the XP prefix ends before Lock. */
typedef char wkLookasidePrefix[sizeof(GENERAL_LOOKASIDE) == 0x48 ? 1 : -1];
typedef char wkLookasideNpLock[offsetof(NPAGED_LOOKASIDE_LIST, Lock) == 0x48 ? 1 : -1];
#endif
static PVOID NTAPI listAllocate(POOL_TYPE type, SIZE_T bytes, ULONG tag) { (void)type; (void)tag; return WkPoolAllocate(bytes); }
static VOID NTAPI listFree(PVOID block) { WkPoolFree(block); }

typedef struct _WK_LINK { struct _WK_LINK *Next; } WK_LINK;
/* The head's first word, whatever the headers call its members. */
typedef WK_LINK *WK_MAY_ALIAS WK_FIRST;
#define LIST_FIRST(list) (*(WK_FIRST *)(PVOID)&(list)->ListHead)

static LIST_ENTRY lookasides95[2];
static ULONG lastLookasideScan, lookasidePhase;
/* XP's descriptor ends at L. Use a resident lock outside the caller's
 * storage so a pageable entry is never accessed with interrupts masked. */
static FAST_MUTEX pagedLookasideLock;
static BOOLEAN lookasideScanStarted;

static PVOID NTAPI deletedLookaside(POOL_TYPE type, SIZE_T size, ULONG tag)
{
    (void)type;
    (void)size;
    (void)tag;
    return NULL;
}

static VOID registerLookaside(PGENERAL_LOOKASIDE list, BOOLEAN paged)
{
    LIST_ENTRY *head = &lookasides95[paged];
    ULONG flags = WkPlatDisable();
    if (!lookasideScanStarted) {
        lastLookasideScan = WkPlatMilliseconds();
        pagedLookasideLock.Count = 1;
        WvKeInitializeEvent(&pagedLookasideLock.Event, SynchronizationEvent, FALSE);
        lookasideScanStarted = TRUE;
    }
    if (!head->Flink) head->Flink = head->Blink = head;
    list->ListEntry.Flink = head;
    list->ListEntry.Blink = head->Blink;
    head->Blink->Flink = &list->ListEntry;
    head->Blink = &list->ListEntry;
    WkPlatRestore(flags);
}

static VOID unregisterLookaside(PGENERAL_LOOKASIDE list)
{
    ULONG flags = WkPlatDisable();
    list->ListEntry.Flink->Blink = list->ListEntry.Blink;
    list->ListEntry.Blink->Flink = list->ListEntry.Flink;
    list->ListEntry.Flink = list->ListEntry.Blink = NULL;
    list->Allocate = (PVOID)deletedLookaside;
    WkPlatRestore(flags);
}

VOID WkWdmAdjustLookasides(ULONG now)
{
    LIST_ENTRY *head, *entry;
    ULONG phase, flags = WkPlatDisable();
    if (!lookasideScanStarted || now - lastLookasideScan < 1000) {
        WkPlatRestore(flags);
        return;
    }
    phase = lookasidePhase;
    lookasidePhase = (phase + 1) % 3;
    lastLookasideScan = now;
    /* XP scans nonpaged and paged driver lists on separate passes. Its
     * third pass is for internal NT pool lists. */
    if (phase < 2) {
        head = &lookasides95[phase];
        for (entry = head->Flink; entry && entry != head; entry = entry->Flink) {
            PGENERAL_LOOKASIDE list = (PGENERAL_LOOKASIDE)((PUCHAR)entry -
                offsetof(GENERAL_LOOKASIDE, ListEntry));
            ULONG calls = list->TotalAllocates - list->LastTotalAllocates;
            ULONG misses = list->AllocateMisses - list->LastAllocateMisses;
            ULONG target = list->Depth;
            list->LastTotalAllocates = list->TotalAllocates;
            list->LastAllocateMisses = list->AllocateMisses;
            if (calls < 75) target = target > 14 ? target - 10 : 4;
            else {
                ULONG ratio = misses >= calls ? 1000 :
                    (ULONG)WhUnsignedDiv((ULONGLONG)misses * 1000, calls);
                if (ratio < 5) target = target > 4 ? target - 1 : 4;
                else if (target < list->MaximumDepth) {
                    ULONG increase = ratio * (list->MaximumDepth - target) / 2000 + 5;
                    target += increase > 30 ? 30 : increase;
                    if (target > list->MaximumDepth) target = list->MaximumDepth;
                }
            }
            list->Depth = (USHORT)(target > list->MaximumDepth ? list->MaximumDepth : target);
        }
    }
    WkPlatRestore(flags);
}

static PVOID popList(PGENERAL_LOOKASIDE list)
{
    WK_LINK *first = LIST_FIRST(list);
    if (first) {
        LIST_FIRST(list) = first->Next;
        --list->ListHead.Depth;
        ++list->ListHead.Sequence;
    }
    return first;
}

static VOID pushList(PGENERAL_LOOKASIDE list, PVOID block)
{
    ((WK_LINK *)block)->Next = LIST_FIRST(list);
    LIST_FIRST(list) = block;
    ++list->ListHead.Depth;
    ++list->ListHead.Sequence;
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
    BOOLEAN hosted95 = WkPlat31IsWindows95();
    makeList(&list->L, hosted95 ? (POOL_TYPE)flags : NonPagedPool,
        allocate, release,
        size, tag, (USHORT)(hosted95 ? 0 : depth));
    if (hosted95) {
        PVOID defaultAllocate = allocate ? NULL : service("ExAllocatePoolWithTag");
        PVOID defaultFree = release ? NULL : service("ExFreePool");
        if (defaultAllocate) list->L.Allocate = defaultAllocate;
        if (defaultFree) list->L.Free = defaultFree;
        if (depth) list->L.MaximumDepth = depth;
        if (list->L.Depth > list->L.MaximumDepth) list->L.Depth = list->L.MaximumDepth;
        list->L.Size = (ULONG)size;
        registerLookaside(&list->L, FALSE);
    } else {
        /* Windows 2000 inlines pass this slot. The XP list ends at L,
         * and WINWDM's UP SList routines do not dereference the lock. */
#ifdef _MSC_VER
        list->Lock = 0;
#else
        *(PKSPIN_LOCK)&list->Lock__ObsoleteButDoNotDelete = 0;
#endif
    }
}

static VOID NTAPI exInitializePagedLookasideList(PPAGED_LOOKASIDE_LIST list, PVOID allocate, PVOID release,
    ULONG flags, SIZE_T size, ULONG tag, USHORT depth)
{
    BOOLEAN hosted95 = WkPlat31IsWindows95();
    makeList(&list->L, hosted95 ? (POOL_TYPE)(PagedPool | flags) : PagedPool,
        allocate, release,
        size, tag, (USHORT)(hosted95 ? 0 : depth));
    if (hosted95) {
        PVOID defaultAllocate = allocate ? NULL : service("ExAllocatePoolWithTag");
        PVOID defaultFree = release ? NULL : service("ExFreePool");
        if (defaultAllocate) list->L.Allocate = defaultAllocate;
        if (defaultFree) list->L.Free = defaultFree;
        if (depth) list->L.MaximumDepth = depth;
        if (list->L.Depth > list->L.MaximumDepth) list->L.Depth = list->L.MaximumDepth;
        list->L.Size = (ULONG)size;
        registerLookaside(&list->L, TRUE);
    }
}

typedef VOID (NTAPI *LIST_FREE_EX)(PVOID, PVOID);

static PVOID NTAPI listAllocateEx(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    typedef VOID (NTAPI *RAISE)(NTSTATUS);
    PVOID block = listAllocate(type, bytes, tag);
    (void)list;
    if (!block && (type & WK_600_POOL_RAISE)) {
        RAISE raise = (RAISE)Wk600LookupBase("ExRaiseStatus");
        if (raise) raise(STATUS_INSUFFICIENT_RESOURCES);
    }
    return block;
}

static VOID NTAPI listFreeEx(PVOID block, PVOID list)
{
    (void)list;
    listFree(block);
}

VOID Wk600InitLookaside(PVOID storage, ULONG type, PVOID allocate, PVOID release,
                       SIZE_T size, ULONG tag, USHORT depth)
{
    PGENERAL_LOOKASIDE list = storage;
#ifndef WK_HOST_TEST
    /* WDK 7.1 wdm.h: GENERAL_LOOKASIDE_POOL on x86. */
    WK_STATIC_ASSERT(sizeof(GENERAL_LOOKASIDE) == 72);
    WK_STATIC_ASSERT(offsetof(GENERAL_LOOKASIDE, Allocate) == 40);
#endif
    makeList(list, (POOL_TYPE)type, allocate ? allocate : (PVOID)listAllocateEx,
             release ? release : (PVOID)listFreeEx, size, tag, 0);
    list->MaximumDepth = depth ? depth : 256;
}

VOID Wk600EmptyLookaside(PVOID storage)
{
    PGENERAL_LOOKASIDE list = (PGENERAL_LOOKASIDE)storage;
    PVOID block;
    while ((block = popList(list)) != NULL) ((LIST_FREE_EX)list->Free)(block, storage);
}

static PVOID allocateFromList(PGENERAL_LOOKASIDE list, PFAST_MUTEX lock)
{
    ULONG flags = 0;
    PVOID block;
    if (lock) WvExAcquireFastMutex(lock);
    else flags = WkPlatDisable();
    ++list->TotalAllocates;
    block = popList(list);
    if (!block) ++list->AllocateMisses;
    if (lock) WvExReleaseFastMutex(lock);
    else WkPlatRestore(flags);
    if (block) return block;
    return ((LIST_ALLOCATE)list->Allocate)(list->Type, list->Size, list->Tag);
}

static PVOID NTAPI exAllocateFromPagedLookasideList(PPAGED_LOOKASIDE_LIST list)
{
    return allocateFromList(&list->L, WkPlat31IsWindows95() ? &pagedLookasideLock : NULL);
}

static VOID emptyLegacyList(PGENERAL_LOOKASIDE list)
{
    for (;;) {
        ULONG flags = WkPlatDisable();
        PVOID block = popList(list);
        WkPlatRestore(flags);
        if (!block) break;
        ((LIST_FREE)list->Free)(block);
    }
}

static VOID NTAPI exDeleteNPagedLookasideList(PNPAGED_LOOKASIDE_LIST list)
{
    PVOID block;
    if (WkPlat31IsWindows95()) {
        unregisterLookaside(&list->L);
        while ((block = allocateFromList(&list->L, NULL)) != NULL) ((LIST_FREE)list->L.Free)(block);
    } else emptyLegacyList(&list->L);
}

static VOID NTAPI exDeletePagedLookasideList(PPAGED_LOOKASIDE_LIST list)
{
    PVOID block;
    if (WkPlat31IsWindows95()) {
        unregisterLookaside(&list->L);
        while ((block = exAllocateFromPagedLookasideList(list)) != NULL) ((LIST_FREE)list->L.Free)(block);
    } else emptyLegacyList(&list->L);
}

static VOID NTAPI exFreeToPagedLookasideList(PPAGED_LOOKASIDE_LIST list, PVOID block)
{
    BOOLEAN hosted95 = WkPlat31IsWindows95(), full;
    ULONG flags = 0;
    if (hosted95) WvExAcquireFastMutex(&pagedLookasideLock);
    else flags = WkPlatDisable();
    ++list->L.TotalFrees;
    full = list->L.ListHead.Depth >= list->L.Depth;
    if (full) ++list->L.FreeMisses;
    else pushList(&list->L, block);
    if (hosted95) WvExReleaseFastMutex(&pagedLookasideLock);
    else WkPlatRestore(flags);
    if (full) ((LIST_FREE)list->L.Free)(block);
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
        event = WkObjectCreate((ULONG)(sizeof(*event) + chars * sizeof(WCHAR)), WK_OBJECT_IO_EVENT, removeEvent);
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
    if (size < sizeof(IO_ERROR_LOG_PACKET) || size > ERROR_LOG_MAXIMUM_SIZE) return NULL;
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
    if (WkPlat31IsWindows95()) {
        static ULONGLONG previous;
        ULONG flags = WkPlatDisable();
        ULONGLONG sample = WkPlatPerformanceTicks();
        if (sample < previous) sample = previous;
        previous = sample;
        WkPlatRestore(flags);
        if (frequency) frequency->QuadPart = 1193182;
        return (LONGLONG)sample;
    }
    if (frequency) frequency->QuadPart = 10000000;
    return (LONGLONG)WkSchedInterruptTime();
}

static KPROCESSOR_MODE NTAPI exGetPreviousMode(VOID) { return KernelMode; }
static PVOID NTAPI exAllocatePoolWithQuota(POOL_TYPE type, SIZE_T bytes) { (void)type; return WkPoolAllocate(bytes); }
static ULONG NTAPI mmQuerySystemSize(VOID)
{
    ULONG pages;
    if (!WkPlat31IsWindows95()) return 0;
    pages = WkPlatPhysicalPages();
    if (pages >= 0x2000) return 2;  /* MmLargeSystem, XP client */
    return pages > 0x1300 ? 1 : 0;
}

static PMDL NTAPI mmCreateMdl(PMDL mdl, PVOID base, SIZE_T length)
{
    ULONG_PTR start = (ULONG_PTR)base;
    SIZE_T capacity = ((0x7fff - sizeof(MDL)) / sizeof(ULONG)) << 12;
    if (length > capacity - (start & 4095) ||
        (length && length - 1 > (ULONG_PTR)-1 - start))
        return NULL;
    if (!mdl) return WvIoAllocateMdl(base, (ULONG)length, FALSE, FALSE, NULL);
    mdl->Next = NULL;
    mdl->Size = (CSHORT)(sizeof(MDL) + sizeof(ULONG) * (((start & 4095) + length + 4095) >> 12));
    mdl->MdlFlags = 0;
    mdl->StartVa = (PVOID)(start & ~(ULONG_PTR)4095);
    mdl->ByteOffset = (ULONG)(start & 4095);
    mdl->ByteCount = (ULONG)length;
    return mdl;
}

/* The own framework's secure device create asks for this by name: there is no
 * object security here to set on the device it made (as in wkw120kmdf.c). */
static BOOLEAN NTAPI kmdfHasNoObjectSecurity(VOID)
{
    return TRUE;
}

static BOOLEAN sameText(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static PVOID NTAPI mmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    char text[64];
    PVOID address;
    if (!name || !name->Buffer || !name->Length) return NULL;
    if (WkPlat31IsWindows95()) {
        ULONG i, count = name->Length / sizeof(WCHAR);
        if (name->Length % sizeof(WCHAR) || name->Length > name->MaximumLength) return NULL;
        for (i = 0; i < count; ++i)
            if (!name->Buffer[i]) return NULL;
    }
    if (!WkUnicodeToAnsi(name, text, sizeof(text))) return NULL;
    if (sameText(text, "WkKmdfHasNoObjectSecurity")) return (PVOID)kmdfHasNoObjectSecurity;
    address = service(text);
    return address ? address : WkLoaderLookup("hal.dll", text);
}

/* WINWDM's loader binds shared NT/VMM images here even when Windows 95
 * has NTKERN.VXD from the USB supplement (design record 0055). */
static NTSTATUS NTAPI zwLoadDriver(PUNICODE_STRING serviceName)
{
    (void)serviceName;
    return STATUS_NOT_IMPLEMENTED;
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
 * is given one. The VMM maps physical memory and cannot unmap it
 * (_MapPhysToLinear), so each mapping made is kept, and serves a later view
 * whose range it contains, one open view at a time. Two open views can still
 * share addresses, since the VMM may give a range that it has mapped already
 * its address again (design record 0185, section 5.3). The list changes with
 * interrupts masked, and no service of the VMM is called then. */
#define VIEW_UNIT 0x10000UL            /* NT's allocation granularity */
typedef struct _WK_MAPPING {
    struct _WK_MAPPING *Next;
    ULONG Physical, Bytes;
    PUCHAR Base;
    ULONG ViewAt, ViewBytes;           /* the open view, from Base; ViewBytes 0: none */
} WK_MAPPING;
static WK_MAPPING *mappings;
static PVOID physicalMemory;           /* the section object, while one is open */

/* The smallest mapping with no open view that contains the range, taken for
 * a view of it; NULL when there is none. */
static WK_MAPPING *takeMapping(ULONG physical, ULONG bytes)
{
    ULONG token = WkPlatDisable();
    WK_MAPPING *mapping, *best = NULL;
    for (mapping = mappings; mapping; mapping = mapping->Next)
        if (!mapping->ViewBytes && physical >= mapping->Physical && bytes <= mapping->Bytes &&
            physical - mapping->Physical <= mapping->Bytes - bytes && (!best || mapping->Bytes < best->Bytes))
            best = mapping;
    if (best) {
        best->ViewAt = physical - best->Physical;
        best->ViewBytes = bytes;
    }
    WkPlatRestore(token);
    return best;
}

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
    ULONG physical = 0, below, bytes, token;
    WK_MAPPING *mapping;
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
    mapping = takeMapping(physical, bytes);
    if (!mapping) {
        mapping = WkPoolAllocate(sizeof(*mapping));
        if (!mapping) return STATUS_INSUFFICIENT_RESOURCES;
        mapping->Base = WkPlatMapPhysical(physical, bytes);
        if (!mapping->Base) {
            WkPoolFree(mapping);
            return STATUS_NO_MEMORY;
        }
        mapping->Physical = physical;
        mapping->Bytes = bytes;
        mapping->ViewAt = 0;
        mapping->ViewBytes = bytes;    /* in use as it is linked */
        token = WkPlatDisable();
        mapping->Next = mappings;
        mappings = mapping;
        WkPlatRestore(token);
    }
    *base = mapping->Base + mapping->ViewAt;
    *size = bytes;
    if (offset) offset->QuadPart = physical;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI zwUnmapViewOfSection(HANDLE process, PVOID address)
{
    WK_MAPPING *mapping, *found = NULL;
    ULONG_PTR into, at = 0;            /* the address in a view, and in the one found */
    ULONG token;
    if (process != (HANDLE)(LONG_PTR)-1) return STATUS_INVALID_HANDLE;
    token = WkPlatDisable();
    /* The view's own extent, not the rest of a larger mapping behind it. Of
     * several open ones there, first one that begins at the address, so that
     * views let go by their bases are each found in any order; then the
     * smallest, so that the ones left hold the most addresses. */
    for (mapping = mappings; mapping; mapping = mapping->Next) {
        if (!mapping->ViewBytes || (PUCHAR)address < mapping->Base + mapping->ViewAt) continue;
        into = (ULONG_PTR)((PUCHAR)address - (mapping->Base + mapping->ViewAt));
        if (into >= mapping->ViewBytes) continue;
        if (!found || (!into && at) || (!into == !at && mapping->ViewBytes < found->ViewBytes)) {
            found = mapping;
            at = into;
        }
    }
    if (found) found->ViewBytes = 0;
    WkPlatRestore(token);
    return found ? STATUS_SUCCESS : STATUS_NOT_MAPPED_VIEW;
}

static BOOLEAN debuggerNotPresent = TRUE;

/* The critical region is nothing here (no APC is delivered to a thread of
 * this backend), so no thread has its APCs disabled. */

const WK_EXPORT WkBeepExports[] = {
    { "HalMakeBeep", (PVOID)wkHalMakeBeep },
    { NULL, NULL }
};

const WK_EXPORT WkControllerExports[] = {
    { "IoAllocateController", (PVOID)wkAllocateController },
    { "IoCreateController", (PVOID)wkCreateController },
    { "IoDeleteController", (PVOID)wkDeleteController },
    { "IoFreeController", (PVOID)wkFreeController },
    { NULL, NULL }
};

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
    { "KeRemoveEntryDeviceQueue", (PVOID)vxdRemoveEntryDeviceQueue },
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
    { "ExGetPreviousMode", (PVOID)exGetPreviousMode },
    { "ExAllocatePoolWithQuota", (PVOID)exAllocatePoolWithQuota },
    { "MmQuerySystemSize", (PVOID)mmQuerySystemSize },
    { "MmCreateMdl", (PVOID)mmCreateMdl },
    { "MmGetSystemRoutineAddress", (PVOID)mmGetSystemRoutineAddress },
    { "IoAttachDevice", (PVOID)ioAttachDevice },
    { "ZwLoadDriver", (PVOID)zwLoadDriver },
    { "ZwOpenSection", (PVOID)zwOpenSection },
    { "ZwMapViewOfSection", (PVOID)zwMapViewOfSection },
    { "ZwUnmapViewOfSection", (PVOID)zwUnmapViewOfSection },
    { "KdDebuggerNotPresent", (PVOID)&debuggerNotPresent },
    { "NlsMbCodePageTag", (PVOID)&WkVxd95MultiByte },
    { NULL, NULL }
};
