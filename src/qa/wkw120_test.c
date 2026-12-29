/* Host test of WKW120.SYS over a fake system (design record 0041, section
 * 10; design record 0042, section 4.8): every exported name found by
 * WkW120Initialize on both families, each thunk's target chosen by family
 * and option, IoIsWdmVersionAvailable's static and looked-up answers
 * together with and without the option on a complete and an incomplete
 * system, the option names answered on 2000 only with the option, the S-list forms
 * delegating to the system's Ex* forms on one header, the work item and
 * completion context holding the device object referenced, the asynchronous
 * report's copy and callback, KeRemoveByKeyDeviceQueueIfBusy busy and idle,
 * IoReuseIrp's initializer arguments, status and allocation flags,
 * ZwDeleteValueKey's private handle and copy of an unterminated name,
 * ExVerifySuite's strings, MmMapLockedPagesSpecifyCache's flags, the event
 * forms and state, lookup on both paths, and WkW120Initialize's states.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../kernel/wkw120vxd.h"
#include "../kernel/wkw120cold.h"
#include <pthread.h>
#include <setjmp.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <malloc.h>
#include <unistd.h>
#include <ucontext.h>
#include <ntddk.h>
#include "wdxpcmbus.h"
#include "wdxppciread.h"
#include "wdmrtl.h"
#include "wdm600.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wkw120opt.h"
#include "wdmsd.h"
#include "wdxpversion.h"
#include "wdxp9xpages.h"
#include "wdm600.h"
#include "wdm600irq.h"
#include "wkcc.h"
#define wkExExtendZone __attribute__((unused)) wkExExtendZone
#include "wdxpzone.h"
#undef wkExExtendZone
#include "wkddk.h"
#include "wdmrange.h"
#include "wkw69t/resource.h"
#include "wkw120_private.h"
#include "wkw120vxd.h"
#include "wkw120thread_if.h"
#ifdef WK_W120_THREAD_CANDIDATE
#include "wkw120thprint.h"
#endif
#include "wdmkmdf.h"
#include "wkmoduleinfo.h"
#include "wdmdpfilter.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------------ */
/* The fake system                                                     */
/* ------------------------------------------------------------------ */

static void bump(void *object, long n) { ((long *)object)[-1] += n; }
static long refs(void *object) { return ((long *)object)[-1]; }

static int poolPoison;                  /* fresh pool filled with a pattern */
static unsigned poolRequests;
static int poolFails;                   /* every allocation answering NULL */
static unsigned failPoolCall;           /* counted down to one failing call */
static _Atomic unsigned poolFrees, poolNullFrees;
static PVOID lastPoolFree;
static _Thread_local PVOID lastPoolAllocation;
PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    void *p;
    (void)type;
    (void)tag;
    ++poolRequests;
    if (poolFails || (failPoolCall && --failPoolCall == 0))
        return NULL;
    p = malloc(bytes ? bytes : 1);
    lastPoolAllocation = p;
    if (p && poolPoison) memset(p, 0xa5, bytes);
    else if (p) memset(p, 0, bytes);
    return p;
}
VOID ExFreePool(PVOID block)
{
    /* Poisoned and never handed back, so that a read of freed pool sees the
     * poison rather than the allocator's own reuse of the block. */
    if (block) {
        ++poolFrees;
        lastPoolFree = block;
        memset(block, 0xcc, malloc_usable_size(block));
    } else {
        ++poolNullFrees;
    }
}

static DEVICE_OBJECT *makeDevice(void)
{
    long *base = calloc(1, sizeof(long) + sizeof(DEVICE_OBJECT));
    base[0] = 0;
    return (DEVICE_OBJECT *)(base + 1);
}
static void freeDevice(DEVICE_OBJECT *d) { free((long *)d - 1); }
VOID ObfReferenceObject(PVOID object) { bump(object, 1); }
VOID ObfDereferenceObject(PVOID object) { bump(object, -1); }

static KIRQL irql;
static WORK_QUEUE_ITEM queued;
static int queuedCount;
static struct {
    PWORK_QUEUE_ITEM Item;
    WORK_QUEUE_TYPE Type;
} pendingWork[80];
static unsigned workHead, workTail;
static int batchWork;
static void runNextWork(void)
{
    PWORK_QUEUE_ITEM item = pendingWork[workHead++].Item;
    item->List.Flink = NULL;
    item->WorkerRoutine(item->Parameter);
}
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(item->List.Flink == NULL);        /* ExInitializeWorkItem's NULL */
    if (batchWork) {
        CHECK(workTail < sizeof(pendingWork) / sizeof(pendingWork[0]));
        item->List.Flink = &item->List;
        pendingWork[workTail].Item = item;
        pendingWork[workTail++].Type = type;
    }
    queued = *item;
    ++queuedCount;

}

static EVENT_TYPE initializedEventType;
static BOOLEAN initializedEventState;

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    initializedEventType = type;
    initializedEventState = state;
    event->Header.SignalState = state;
    event->Header.Type = 0x5a;           /* the mark ExAcquireFastMutex checks */
}
/* The poll fixture keeps native state outside the DDK header. */
static PRKEVENT polledEvent;
static EVENT_TYPE polledKind;
static BOOLEAN polledSignaled;
static int pollCalls, restoreCalls;
static PIO_REMOVE_LOCK kmdfWaitingLock;
static unsigned kmdfWaitCalls, kmdfOutstandingReleases;

static void NTAPI kmdfReleaseNativeLock(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size);

LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    if (event == polledEvent) {
        LONG previous = polledSignaled;

        CHECK(increment == IO_NO_INCREMENT && wait == FALSE);
        CHECK(pollCalls == 1 && restoreCalls == 0);
        CHECK(polledSignaled == (polledKind == NotificationEvent));
        polledSignaled = TRUE;
        ++restoreCalls;
        return previous;
    }
    event->Header.SignalState = 1;
    return 0;
}
static PVOID waitMutex;
static PLARGE_INTEGER waitTimeout;
static NTSTATUS waitResult;
static unsigned waitCalls;
static PRKMUTEX uuidMutex;
static BOOLEAN uuidCheckLock;
static NTSTATUS uuidWaitStatus;
static NTSTATUS (*usbLower)(PDEVICE_OBJECT device, PIRP irp);
static NTSTATUS usbWait(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout);

VOID NTAPI KeInitializeMutex(PRKMUTEX mutex, ULONG level)
{
    CHECK(level == 0);
    uuidMutex = mutex;
    mutex->Header.SignalState = 1;
}

LONG NTAPI KeReleaseMutex(PRKMUTEX mutex, BOOLEAN wait)
{
    CHECK(mutex == uuidMutex && !wait && irql == PASSIVE_LEVEL);
    CHECK(mutex->Header.SignalState == 0);
    mutex->Header.SignalState = 1;
    return 0;
}

NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    if (usbLower) return usbWait(object, reason, mode, alertable, timeout);
    if (uuidMutex && object == uuidMutex) {
        CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout && irql == PASSIVE_LEVEL);
        NTSTATUS status = uuidWaitStatus;
        uuidWaitStatus = STATUS_SUCCESS;
        CHECK(uuidMutex->Header.SignalState == 1);
        if (status == STATUS_SUCCESS || status == (NTSTATUS)0x80)
            uuidMutex->Header.SignalState = 0;
        return status;
    }
    if (waitMutex) {
        ++waitCalls;
        CHECK(object == waitMutex && timeout == waitTimeout);
        CHECK(reason == Executive && mode == KernelMode && alertable == TRUE);
        return waitResult;
    }
    if (kmdfWaitingLock) {
        CHECK(object == &kmdfWaitingLock->Common.RemoveEvent);
        CHECK(reason == Executive && mode == KernelMode && !alertable && !timeout);
        CHECK(kmdfWaitingLock->Common.Removed);
        CHECK(kmdfWaitingLock->Common.IoCount == (LONG)kmdfOutstandingReleases);
        CHECK(kmdfWaitingLock->Common.RemoveEvent.Header.SignalState == !kmdfOutstandingReleases);
        ++kmdfWaitCalls;
        /* Schedule the other holders only after the remover enters the wait. */
        while (kmdfOutstandingReleases) {
            CHECK(!kmdfWaitingLock->Common.RemoveEvent.Header.SignalState);
            --kmdfOutstandingReleases;
            kmdfReleaseNativeLock(kmdfWaitingLock, NULL, 0x18);
        }
        CHECK(kmdfWaitingLock->Common.RemoveEvent.Header.SignalState == 1);
        kmdfWaitingLock->Common.RemoveEvent.Header.SignalState = 0;
    }
    if (polledEvent) {
        CHECK(object == polledEvent);
        CHECK(reason == Executive && mode == KernelMode && alertable == FALSE);
        CHECK(timeout && timeout->QuadPart == 0);
        ++pollCalls;
        if (!polledSignaled)
            return STATUS_TIMEOUT;
        if (polledKind == SynchronizationEvent)
            polledSignaled = FALSE;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS forwardStatus = STATUS_PENDING;
static PDEVICE_OBJECT forwardedDevice;
static PIRP forwardedIrp;
NTSTATUS FASTCALL IofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    if (usbLower) return usbLower(device, irp);
    forwardedDevice = device;
    forwardedIrp = irp;
    return forwardStatus;
}

static int watchSpinLock;
static PKSPIN_LOCK heldSpinLock;
VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
KIRQL FASTCALL KfRaiseIrql(KIRQL to)
{
    KIRQL old = irql;
    if (to > irql) irql = to;
    return old;
}
VOID FASTCALL KfLowerIrql(KIRQL to) { irql = to; }
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    if (watchSpinLock) {
        CHECK(!heldSpinLock && old <= DISPATCH_LEVEL);
        heldSpinLock = lock;
        irql = DISPATCH_LEVEL;
    }
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL to)
{
    if (watchSpinLock) {
        CHECK(heldSpinLock == lock);
        heldSpinLock = NULL;
    }
    irql = to;
}

volatile KSYSTEM_TIME KeTickCount;
static PKSPIN_LOCK interlockedLock;

ULONG FASTCALL ExInterlockedAddUlong(PULONG addend, ULONG value, PKSPIN_LOCK lock)
{
    ULONG old = *addend;
    CHECK(lock == interlockedLock);
    *addend += value;
    return old;
}

static PLIST_ENTRY insertBetween(PLIST_ENTRY head, PLIST_ENTRY entry,
    PLIST_ENTRY before, PLIST_ENTRY after, PLIST_ENTRY old)
{
    entry->Flink = after;
    entry->Blink = before;
    after->Blink = before->Flink = entry;
    return old == head ? NULL : old;
}

PLIST_ENTRY FASTCALL ExInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    CHECK(lock == interlockedLock);
    return insertBetween(head, entry, head, head->Flink, head->Flink);
}

PLIST_ENTRY FASTCALL ExInterlockedInsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    CHECK(lock == interlockedLock);
    return insertBetween(head, entry, head->Blink, head, head->Blink);
}

PLIST_ENTRY FASTCALL ExInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock)
{
    PLIST_ENTRY first = head->Flink;
    CHECK(lock == interlockedLock);
    if (first == head) return NULL;
    head->Flink = first->Flink;
    first->Flink->Blink = head;
    return first;
}

static PKDEVICE_QUEUE_ENTRY removedEntry;
static ULONG removedKey;
static PKDEVICE_QUEUE removedQueue;
PKDEVICE_QUEUE_ENTRY KeRemoveByKeyDeviceQueue(PKDEVICE_QUEUE queue, ULONG key)
{
    removedQueue = queue;
    removedKey = key;
    return removedEntry;
}

static PVOID mappedVa = (PVOID)0x4000;
static int mapSetsMappedBit;
static KPROCESSOR_MODE mappedMode;
static CSHORT mappedFlagsSeen;
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    mappedMode = mode;
    mappedFlagsSeen = mdl->MdlFlags;
    if (mapSetsMappedBit) mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    return mappedVa;
}

static unsigned nextFrame, finalFrame, pageCalls, pageFrees, pagesHeld;
static unsigned pageFirst, pageLast;
static int badFrame;

/* Optional host pages below 4 GiB for the linear addresses (MAP_32BIT),
 * and one page number given no linear address. */
static unsigned char *linearPages;
static unsigned linearMissing, linearNext;

static unsigned WK_CDECL allocateFixedPage(unsigned first, unsigned last, unsigned *frame, unsigned *linear)
{
    *linear = 0;
    if (linearPages && ++linearNext != linearMissing)
        *linear = (unsigned)(ULONG_PTR)(linearPages + (linearNext - 1) * PAGE_SIZE);
    ++pageCalls;
    pageFirst = first;
    pageLast = last;
    if (nextFrame < first)
        nextFrame = first;
    if (nextFrame > last || nextFrame > finalFrame)
        return 0;
    *frame = nextFrame++;
    if (badFrame < 0)
        *frame = first - 1;
    if (badFrame > 0)
        *frame = last + 1;
    ++pagesHeld;
    return *frame + 1;
}

static void WK_CDECL freeFixedPage(unsigned handle)
{
    CHECK(handle && pagesHeld);
    --pagesHeld;
    ++pageFrees;
}

static ULONG createdType;
static BOOLEAN createdState;
static ULONG eventAttributes, eventCreates;
static KPROCESSOR_MODE eventPreviousMode;
static KPROCESSOR_MODE NTAPI eventMode(VOID) { return eventPreviousMode; }
static NTSTATUS createStatus = STATUS_SUCCESS;
NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state)
{
    (void)access;
    ++eventCreates;
    eventAttributes = attributes->Attributes;
    createdType = type;
    createdState = state;
    *handle = (HANDLE)0x77;
    return createStatus;
}
/* VXDLDR puts the object pointer in the import slot. Its first word is a decoy. */
static POBJECT_TYPE decoyTypeObject, otherTypeObject;
static POBJECT_TYPE eventTypeObject = (POBJECT_TYPE)&decoyTypeObject;
POBJECT_TYPE *ExEventObjectType = &eventTypeObject;
static POBJECT_TYPE referencedType, openedType;
static NTSTATUS refStatus = STATUS_SUCCESS;
static long eventObject[8];             /* [0] the count bump() keeps */
static HANDLE lastClosedHandle;
static int closedCount;
NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID info)
{
    (void)handle;
    (void)access;
    referencedType = type;
    (void)mode;
    (void)info;
    if (!NT_SUCCESS(refStatus))
        return refStatus;
    if (type != openedType)
        return STATUS_OBJECT_TYPE_MISMATCH;
    *object = (PVOID)&eventObject[1];
    ++eventObject[0];
    return STATUS_SUCCESS;
}
#define DELETE_CALLER ((HANDLE)0x99)
#define DELETE_PRIVATE ((HANDLE)0x98)
static int watchDelete, callerOpen, privateOpen, valuePresent;
static int watchFriendly;
static const WCHAR friendlyName[] = u"FriendlyName", friendlyText[] = u"Probe";
static int debugFilterKey;
static int privateOpens, deleteCalls, deleteQueries, reusedHandleOpen;
static NTSTATUS privateOpenStatus, deleteQueryStatus, deleteStatus;
static ULONG deleteValueDataBytes;
static PCWSTR queriedDeleteName;

NTSTATUS ZwClose(HANDLE handle)
{
    if (handle == &debugFilterKey) CHECK(irql == PASSIVE_LEVEL);
    lastClosedHandle = handle;
    ++closedCount;
    if (watchFriendly && handle == DELETE_CALLER) {
        CHECK(callerOpen);
        callerOpen = 0;
        return STATUS_SUCCESS;
    }
    if (watchDelete) {
        CHECK(handle == DELETE_PRIVATE);
        if (handle != DELETE_PRIVATE)
            return STATUS_INVALID_HANDLE;
        if (reusedHandleOpen) {
            reusedHandleOpen = 0;
            return STATUS_SUCCESS;
        }
        if (!privateOpen)
            return STATUS_INVALID_HANDLE;
        privateOpen = 0;
    }
    return STATUS_SUCCESS;
}

static int irpInitializations;
VOID IoInitializeIrp(PIRP irp, USHORT size, CCHAR stack)
{
    ++irpInitializations;
    irp->Size = size;
    irp->StackCount = stack;
    irp->AllocationFlags = 0;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->MdlAddress = NULL;
    irp->Flags = 0;
    irp->Cancel = FALSE;
    irp->CancelRoutine = NULL;
}

/* The name is copied: the form frees its terminated copy after the call. */
static WCHAR deletedCopy[16];
NTSTATUS RtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value)
{
    HANDLE key = (HANDLE)path;
    int *open = key == DELETE_CALLER ? &callerOpen : &privateOpen;
    int i;
    ++deleteCalls;
    CHECK(watchDelete && relative == RTL_REGISTRY_HANDLE && key == DELETE_PRIVATE);
    if ((key != DELETE_CALLER && key != DELETE_PRIVATE) || !*open)
        return STATUS_INVALID_HANDLE;
    CHECK(value == queriedDeleteName);
    for (i = 0; i < 15 && value[i]; ++i) deletedCopy[i] = value[i];
    deletedCopy[i] = 0;
    *open = 0;
    /* Another owner immediately opens the consumed handle value. */
    reusedHandleOpen = 1;
    if (!valuePresent)
        return STATUS_OBJECT_NAME_NOT_FOUND;
    if (NT_SUCCESS(deleteStatus))
        valuePresent = 0;
    return deleteStatus;
}

ULONG KeQueryTimeIncrement(void) { return 100000; }
VOID ExAcquireFastMutex(PFAST_MUTEX mutex)
{
    /* A fast mutex whose event KeInitializeEvent never initialized (a zero
     * count reads free, its event reads zero) must not be entered. */
    if (mutex->Event.Header.Type != 0x5a || mutex->Count != 1) {
        ++failures;
        printf("FAIL %s:%d: fast mutex used before its event was initialized\n", __FILE__, __LINE__);
    }
}
VOID ExReleaseFastMutex(PFAST_MUTEX mutex) { (void)mutex; }
static int bugChecks;                   /* counted, the call returning, when allowed */
static int bugCheckAllowed;
static jmp_buf xpTerminal;
static int xpTerminalArmed;
static ULONG xpStopCode;
static ULONG_PTR xpStopParameters[4];
VOID KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    xpStopCode = code;
    xpStopParameters[0] = a;
    xpStopParameters[1] = b;
    xpStopParameters[2] = c;
    xpStopParameters[3] = d;
    if (xpTerminalArmed) {
        longjmp(xpTerminal, 1);
    }
    if (bugCheckAllowed) { ++bugChecks; return; }
    abort();
}
static void (*kmdfDelay)(void);
static void (*initDelay)(void);
static _Thread_local PLARGE_INTEGER expectedDelay;
static _Thread_local NTSTATUS delayStatus;
static _Thread_local unsigned delayCalls;

NTSTATUS NTAPI KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    if (expectedDelay) {
        CHECK(mode == UserMode && alertable == TRUE && interval == expectedDelay);
        ++delayCalls;
        return delayStatus;
    }
    if (kmdfDelay) {
        CHECK(irql == PASSIVE_LEVEL && mode == KernelMode && !alertable &&
              interval->QuadPart == -100000);
        kmdfDelay();
    } else if (initDelay) {
        CHECK(mode == KernelMode && !alertable && interval->QuadPart == -10000);
        initDelay();
    } else {
        sched_yield();
    }
    return STATUS_SUCCESS;
}
static int associatedAllocationFails;
static _Thread_local ULONG attachInterruptFlags = 0x200;
static PDEVICE_OBJECT dispatchLower, dispatchFilter, *dispatchLink;

ULONG WkW120TestSaveDisable(void)
{
    ULONG saved = attachInterruptFlags;
    attachInterruptFlags &= ~0x200UL;
    return saved;
}

void WkW120TestRestore(ULONG flags)
{
    CHECK(!(attachInterruptFlags & 0x200));
    if (dispatchLower) {
        CHECK(dispatchLower->AttachedDevice == dispatchFilter);
        CHECK(*dispatchLink == dispatchLower);
        dispatchLower = NULL;
    }
    attachInterruptFlags = flags;
}

static unsigned irpFrees;
VOID IoFreeIrp(PIRP irp)
{
    ++irpFrees;
    free(irp);
}

PIRP IoAllocateIrp(CCHAR stack, BOOLEAN quota)
{
    PIRP irp;
    CHECK(!quota);
    if (associatedAllocationFails)
        return NULL;
    irp = calloc(1, IoSizeOfIrp(stack));
    if (irp) {
        IoInitializeIrp(irp, IoSizeOfIrp(stack), stack);
        /* As the system's IoAllocateIrp: the first location is the next. */
        irp->CurrentLocation = (CHAR)(stack + 1);
        irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)(irp + 1) + stack;
    }
    return irp;
}

static int watchRegistry, registryExists, registryOpens, registryCreates;
static const WCHAR registryPath[] = u"\\Registry\\Machine\\Software\\WkXpProbe";

static void checkRegistryAccess(ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, ACCESS_MASK expected)
{
    CHECK(access == expected && !attributes->RootDirectory &&
          attributes->Attributes == OBJ_CASE_INSENSITIVE);
    CHECK(attributes->ObjectName->Length == sizeof(registryPath) - sizeof(WCHAR));
    CHECK(!memcmp(attributes->ObjectName->Buffer, registryPath, sizeof(registryPath) - sizeof(WCHAR)));
}

NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    CHECK(watchRegistry && !title && !className && !options && !disposition);
    checkRegistryAccess(access, attributes, KEY_WRITE);
    ++registryCreates;
    registryExists = 1;
    *key = (HANDLE)0x99;
    return STATUS_SUCCESS;
}

static int xpFilePresent;

NTSTATUS ZwCreateFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition,
    ULONG options, PVOID ea, ULONG eaLength)
{
    CHECK(disposition == FILE_OPEN && !allocation && !fileAttributes && !ea && !eaLength);
    CHECK(access == 0x123 && attributes && attributes->RootDirectory == (HANDLE)0x456);
    CHECK(share == 1 && options == 0x20);
    iosb->Status = xpFilePresent ? STATUS_SUCCESS : STATUS_OBJECT_NAME_NOT_FOUND;
    iosb->Information = xpFilePresent ? 1 : 0;
    if (xpFilePresent) *handle = (HANDLE)0x789;
    return iosb->Status;
}

PVOID ExAllocatePool(ULONG type, SIZE_T bytes)
{
    return ExAllocatePoolWithTag(type, bytes, 0);
}

static int debugFilterPresent;
static unsigned debugFilterQueries, debugFilterOverflows;
static int debugFilterName(PCWSTR wide, const char *name)
{
    while (*wide && *wide == (unsigned char)*name) { ++wide; ++name; }
    return !*wide && !*name;
}

NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    if (watchDelete) {
        PUNICODE_STRING name = attributes->ObjectName;
        ++privateOpens;
        CHECK(access == (KEY_SET_VALUE | KEY_QUERY_VALUE));
        CHECK(attributes->RootDirectory == DELETE_CALLER && callerOpen);
        CHECK(name && name->Length == 0);
        if (NT_SUCCESS(privateOpenStatus)) {
            CHECK(!privateOpen);
            *key = DELETE_PRIVATE;
            privateOpen = 1;
        }
        return privateOpenStatus;
    }
    if (access == KEY_QUERY_VALUE && attributes->ObjectName &&
        debugFilterName(attributes->ObjectName->Buffer,
            "\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Session Manager\\Debug Print Filter")) {
        CHECK(irql == PASSIVE_LEVEL);
        if (!debugFilterPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &debugFilterKey;
        return STATUS_SUCCESS;
    }
    if (watchRegistry) {
        checkRegistryAccess(access, attributes, KEY_READ);
        ++registryOpens;
        if (!registryExists) return STATUS_OBJECT_NAME_NOT_FOUND;
    }
    (void)access;
    (void)attributes;
    *key = (HANDLE)0x88;
    return STATUS_SUCCESS;
}

static WCHAR suiteStrings[256];
static ULONG suiteBytes;
static ULONG peServicePack;
static ULONG suiteClaimed;               /* a DataLength beyond what was read */
static ULONG queryType = REG_MULTI_SZ;

#define KMDF_VALUE_KEY ((HANDLE)0x91)
static NTSTATUS kmdfProbeStatus, kmdfShortStatus;
static unsigned kmdfValueCalls;
static int kmdfValueGrows;
static PUNICODE_STRING kmdfValueName;
static PVOID kmdfNativeBuffer;
static ULONG kmdfNativeBytes;

static NTSTATUS queryKmdfValue(PUNICODE_STRING value, KEY_VALUE_INFORMATION_CLASS kind,
    PVOID info, ULONG bytes, PULONG result)
{
    ULONG fields[] = { 0, REG_SZ, 0, 0, 0 };
    ULONG header, required;
    static const WCHAR extra[] = { 'X', 0 };
    ++kmdfValueCalls;
    CHECK(value == kmdfValueName);
    kmdfNativeBuffer = info;
    kmdfNativeBytes = bytes;
    switch (kind) {
    case KeyValueBasicInformation:
        header = offsetof(KEY_VALUE_BASIC_INFORMATION, Name);
        fields[2] = sizeof(extra);
        break;
    case KeyValueFullInformation:
        header = offsetof(KEY_VALUE_FULL_INFORMATION, Name);
        fields[2] = header + sizeof(extra);
        fields[3] = fields[4] = sizeof(extra);
        break;
    case KeyValuePartialInformation:
        header = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);
        fields[2] = sizeof(extra);
        break;
    default:
        *result = 123;
        return STATUS_INVALID_PARAMETER;
    }
    required = header + sizeof(extra);
    if (kind == KeyValueFullInformation) required += sizeof(extra);
    if (!bytes && kmdfProbeStatus == STATUS_INVALID_PARAMETER)
        return kmdfProbeStatus;
    if (kmdfValueGrows && kmdfValueCalls == 1) --required;
    *result = required;
    if (!bytes) return kmdfProbeStatus;
    CHECK(info && bytes >= header);
    if (!info || bytes < header) return STATUS_INVALID_PARAMETER;
    if (bytes < required && kmdfShortStatus != STATUS_BUFFER_OVERFLOW)
        return kmdfShortStatus;
    memcpy(info, fields, header);
    memcpy((char *)info + header, extra, bytes > header + sizeof(extra) ?
           sizeof(extra) : bytes - header);
    if (kind == KeyValueFullInformation && bytes > fields[2])
        memcpy((char *)info + fields[2], extra, bytes < required ? bytes - fields[2] : sizeof(extra));
    return bytes < required ? STATUS_BUFFER_OVERFLOW : STATUS_SUCCESS;
}

NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, KEY_VALUE_INFORMATION_CLASS class,
    PVOID info, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *k = info;
    if (key == KMDF_VALUE_KEY) return queryKmdfValue(value, class, info, bytes, result);
    if (watchFriendly) {
        CHECK(value->Length == sizeof(friendlyName) - sizeof(WCHAR) &&
              !memcmp(value->Buffer, friendlyName, value->Length));
        if (!valuePresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        if (key == DELETE_PRIVATE) {
            CHECK(privateOpen && class == KeyValueBasicInformation);
            queriedDeleteName = value->Buffer;
            return STATUS_SUCCESS;
        }
        CHECK(key == DELETE_CALLER && callerOpen && class == KeyValuePartialInformation);
        *result = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(friendlyText);
        if (bytes < *result) return STATUS_BUFFER_TOO_SMALL;
        k->Type = 1; /* REG_SZ */
        k->DataLength = sizeof(friendlyText);
        memcpy(k->Data, friendlyText, sizeof(friendlyText));
        return STATUS_SUCCESS;
    }
    if (key == &debugFilterKey) {
        static const unsigned char data[] = { 8, 1, 0, 0, 0xff };
        ULONG count;
        ++debugFilterQueries;
        CHECK(irql == PASSIVE_LEVEL && class == KeyValuePartialInformation);
        if (debugFilterName(value->Buffer, "IHVDRIVER")) count = sizeof(data);
        else if (debugFilterName(value->Buffer, "IHVAUDIO")) count = 1;
        else return STATUS_OBJECT_NAME_NOT_FOUND;
        *result = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + count;
        if (bytes < *result) {
            k->Type = 3;
            ++debugFilterOverflows;
            return STATUS_BUFFER_OVERFLOW;
        }
        k->Type = 3;
        k->DataLength = count;
        memcpy(k->Data, data, count);
        return STATUS_SUCCESS;
    }
    if (watchDelete) {
        ++deleteQueries;
        CHECK(key == DELETE_PRIVATE && privateOpen && !reusedHandleOpen);
        CHECK(value->Length == 2 * sizeof(WCHAR) &&
              value->Buffer[0] == 'A' && value->Buffer[1] == 'B' && value->Buffer[2] == 0);
        queriedDeleteName = value->Buffer;
        if (key != DELETE_PRIVATE || !privateOpen)
            return STATUS_INVALID_HANDLE;
        if (!valuePresent)
            return STATUS_OBJECT_NAME_NOT_FOUND;
        if (class == KeyValueBasicInformation) {
            *result = offsetof(KEY_VALUE_BASIC_INFORMATION, Name) + value->Length;
            CHECK(bytes >= *result);
        } else {
            /* The status of a short data query on NTKERN is unread. */
            *result = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + deleteValueDataBytes;
            if (bytes < *result)
                return STATUS_UNSUCCESSFUL;
        }
        return deleteQueryStatus;
    }
    if (peServicePack && value->Length == 10 * sizeof(WCHAR) &&
            value->Buffer[0] == 'C' && value->Buffer[1] == 'S') {
        ULONG version = peServicePack << 8;
        *result = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(version);
        CHECK(bytes >= *result && class == KeyValuePartialInformation);
        k->Type = 4;   /* REG_DWORD */
        k->DataLength = sizeof(version);
        memcpy(k->Data, &version, sizeof(version));
        return STATUS_SUCCESS;
    }
    (void)value;
    (void)class;
    (void)bytes;
    memcpy(k->Data, suiteStrings, suiteBytes);
    k->DataLength = suiteClaimed ? suiteClaimed : suiteBytes;
    k->Type = queryType;
    *result = sizeof(*k) + suiteBytes;
    return STATUS_SUCCESS;
}
/* The system's own level: 1.0 on 98 first edition, as the fake is set. */
static USHORT systemMinor;
BOOLEAN IoIsWdmVersionAvailable(USHORT major, USHORT minor)
{
    return major == 1 && minor <= systemMinor;
}

/* What kernel/wkw120opt.c calls, enough for its initialization; its own
 * host test (qa/wkw120opt_test.c) drives each approximation. */
BOOLEAN ExAcquireResourceSharedLite(PERESOURCE resource, BOOLEAN wait) { (void)resource; return wait; }
VOID ExReleaseResourceLite(PERESOURCE resource) { (void)resource; }
KIRQL KeGetCurrentIrql(void) { return irql; }

static long shutdownThread[2];
static PKTHREAD kmdfThread = (PKTHREAD)0x10;
PKTHREAD KeGetCurrentThread(void) { return kmdfThread; }
static int biasReads;
NTSTATUS RtlQueryRegistryValues(ULONG relative, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment)
{
    (void)relative;
    (void)path;
    (void)table;
    (void)context;
    (void)environment;
    ++biasReads;
    return STATUS_SUCCESS;
}
#ifdef WKW120_ELF_TEST
#if !defined(__i386__)
#error The ELF thunk harness requires i386.
#endif
static const char *expectedRefusal;
static const char *expectedRefusalFormat;
static unsigned refusalLogs, namedRefusalLogs;
#endif
NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING out, PANSI_STRING in, BOOLEAN allocate)
{
    CHECK(!allocate && out->MaximumLength >= 2 * sizeof(WCHAR) && in->Length == 1);
    out->Buffer[0] = (unsigned char)*in->Buffer;
    out->Buffer[1] = 0;
    out->Length = sizeof(WCHAR);
    return STATUS_SUCCESS;
}
NTSTATUS RtlUnicodeToMultiByteN(char *out, ULONG capacity, ULONG *written, PCWSTR in, ULONG bytes)
{
    CHECK(irql == PASSIVE_LEVEL && capacity >= 1 && bytes == sizeof(*in) && *in == 0xe9);
    *written = 1;
    *out = (char)0xe9;
    return STATUS_SUCCESS;
}
static unsigned privilegeLogs, eventLogs, kmdfWaitWarnings, kmdfEjectLogs, unheldLogs;
static unsigned mdl2kUnknownLogs, kmdfUsbMissLogs;
ULONG DbgPrint(PCSTR format, ...)
{
    if (!strcmp(format, "WKW120: KMDF USB default pipe not known; control transfer passed unchanged\n"))
        ++kmdfUsbMissLogs;
    if (!strcmp(format, "WKW120: Windows 2000 MDL write layout unknown: %s\n"))
        ++mdl2kUnknownLogs;
    if (!strcmp(format, "WKW120: KMDF remove lock released above PASSIVE_LEVEL without waiting\n"))
        ++kmdfWaitWarnings;
    if (!strcmp(format, "WKW120: KMDF IoRequestDeviceEject: no eject on this system\n"))
        ++kmdfEjectLogs;
    if (strstr(format, "IoInitializeWorkItem image unavailable")) ++unheldLogs;
#ifdef WKW120_ELF_TEST
    if (expectedRefusal)
        ++refusalLogs;
    if (expectedRefusal && !strcmp(format, expectedRefusalFormat)) {
        va_list arguments;
        va_start(arguments, format);
        namedRefusalLogs += !strcmp(va_arg(arguments, const char *), expectedRefusal);
        va_end(arguments);
    }
#endif
    if (!strcmp(format, "%s")) {
        va_list arguments;
        const char *reason;
        va_start(arguments, format);
        reason = va_arg(arguments, const char *);
        va_end(arguments);
        privilegeLogs += strstr(reason, "no effective process or impersonation token") != NULL;
        eventLogs += strstr(reason, "no Win32 named-object namespace") != NULL;
    }
    return 0;
}
static void mdl2kNativeUnmap(PVOID base, PMDL mdl);
VOID MmUnmapLockedPages(PVOID base, PMDL mdl) { mdl2kNativeUnmap(base, mdl); }
unsigned long WkW120HostSaveDisable(void) { return 0x200; }
void WkW120HostEnable(void) { }
VOID IoReleaseCancelSpinLock(KIRQL to) { irql = to; }
VOID IoAcquireCancelSpinLock(PKIRQL to) { *to = irql; }

/* Interrupt connection: one distinct object per call. With interruptEarly
 * set, the service routine runs once inside the call before the object is
 * given back, as the system may run it once the interrupt is connected. */
static KINTERRUPT fakeInterrupts[8];
static int fakeInterruptNext;
static NTSTATUS connectStatus = STATUS_SUCCESS;
static int interruptEarly;
static PKSERVICE_ROUTINE connectedRoutine;     /* what the system would call */
static PVOID connectedContext;
NTSTATUS IoConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    PKINTERRUPT made = &fakeInterrupts[fakeInterruptNext++ & 7];
    (void)lock; (void)vector; (void)irql; (void)synchronize;
    (void)mode; (void)share; (void)mask; (void)floating;
    /* interruptEarly 2: a second processor's object of the set, the next
     * slot, the one the routine runs with. */
    if (interruptEarly) (void)routine(interruptEarly == 2 ? &fakeInterrupts[fakeInterruptNext++ & 7] : made, context);
    *object = made;
    connectedRoutine = routine;
    connectedContext = context;
    return connectStatus;
}
/* The system's disconnect, which the test can hold inside the call for one
 * object, as a thread preempted there would be. */
static PKINTERRUPT holdDisconnect;
static volatile int disconnectHeld, disconnectGo;
VOID IoDisconnectInterrupt(PKINTERRUPT object)
{
    if (object == holdDisconnect) {
        __atomic_store_n(&disconnectHeld, 1, __ATOMIC_SEQ_CST);
        while (!__atomic_load_n(&disconnectGo, __ATOMIC_SEQ_CST)) sched_yield();
    }
}
/* The native delete, recorded with the guard's mark at the time. */
static int nativeDeletes, guardCalls, guardedAtDelete;
static PDEVICE_OBJECT nativeDeleted;
static PDRIVER_OBJECT guardedDriver;
VOID IoDeleteDevice(PDEVICE_OBJECT device)
{
    ++nativeDeletes;
    nativeDeleted = device;
    guardedAtDelete = guardCalls;
}

BOOLEAN IoCancelIrp(PIRP irp)
{
    PDRIVER_CANCEL cancel;
    KIRQL old;
    IoAcquireCancelSpinLock(&old);
    irp->Cancel = TRUE;
    cancel = irp->CancelRoutine;
    if (!cancel) {
        IoReleaseCancelSpinLock(old);
        return FALSE;
    }
    irp->CancelRoutine = NULL;
    irp->CancelIrql = old;
    cancel(irp->Tail.Overlay.CurrentStackLocation->DeviceObject, irp);
    return TRUE;
}

/* The system takes its own packet at write time. */
static int logAllocationFails, logAllocations, logWrites;
static PVOID logObject;
static UCHAR logSize;
static UCHAR logWritten[ERROR_LOG_MAXIMUM_SIZE];
PVOID IoAllocateErrorLogEntry(PVOID object, UCHAR size)
{
    ++logAllocations;
    logObject = object;
    logSize = size;
    if (logAllocationFails) return NULL;
    return malloc(size);
}
VOID IoWriteErrorLogEntry(PVOID packet)
{
    ++logWrites;
    memcpy(logWritten, packet, logSize);
    free(packet);
}

static NTSTATUS NTAPI openFriendly(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    CHECK(watchFriendly && link && !callerOpen &&
          (access == KEY_SET_VALUE || access == KEY_QUERY_VALUE));
    *key = DELETE_CALLER;
    callerOpen = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI setFriendly(HANDLE key, PUNICODE_STRING name, ULONG index,
                                 ULONG type, PVOID data, ULONG size)
{
    CHECK(watchFriendly && key == DELETE_CALLER && callerOpen && !index && type == 1); /* REG_SZ */
    CHECK(name->Length == sizeof(friendlyName) - sizeof(WCHAR) &&
          !memcmp(name->Buffer, friendlyName, name->Length));
    CHECK(size == sizeof(friendlyText) && !memcmp(data, friendlyText, size));
    valuePresent = 1;
    return STATUS_SUCCESS;
}

typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
static PVOID slotExFreePool = (PVOID)0x1000;
static PVOID slotHalExFreePool = (PVOID)0x1100;
static PVOID slotWait = (PVOID)KeWaitForSingleObject;
static PVOID slotMode = (PVOID)eventMode;
static PVOID slotRaise = (PVOID)KfRaiseIrql, slotLower = (PVOID)KfLowerIrql;
static PVOID slotDelay = (PVOID)KeDelayExecutionThread;
static PVOID slotKeFlush = (PVOID)0x2000;
static PVOID slotLevel = (PVOID)0x3000;
static PVOID slotBugCheckWork = (PVOID)KeBugCheckEx;
static PVOID slotGetIrql = (PVOID)KeGetCurrentIrql;
static PVOID slotOpenFriendly = (PVOID)openFriendly, slotSetFriendly = (PVOID)setFriendly;
static PVOID slotQueryValue = (PVOID)ZwQueryValueKey, slotClose = (PVOID)ZwClose;
static PVOID kmdfSection[2];
static int kmdfSectionLocks;
static PVOID NTAPI kmdfNativeLockSection(PVOID address)
{
    CHECK(address == kmdfSection[0]);
    ++kmdfSectionLocks;
    return kmdfSection;
}
static PVOID slotLockSection = (PVOID)kmdfNativeLockSection;
static int kmdfDbcs;

static ULONG NTAPI kmdfAnsiUnicodeSize(PANSI_STRING from)
{
    UCHAR trail = (UCHAR)from->Buffer[1];
    CHECK(irql == PASSIVE_LEVEL && from->Length == 2 && from->MaximumLength == 2);
    CHECK(trail == 0x41);
    /* Model a page where 0x81 0x40 does not form a DBCS character. */
    return (kmdfDbcs && (UCHAR)from->Buffer[0] == 0x81 && trail == 0x41 ? 2 : 3) * sizeof(WCHAR);
}

static NTSTATUS NTAPI kmdfAnsiToUnicode(PUNICODE_STRING to, PANSI_STRING from, BOOLEAN allocate)
{
    UCHAR first = (UCHAR)from->Buffer[0];

    CHECK(irql == PASSIVE_LEVEL && !allocate && to->MaximumLength >= 2 * sizeof(WCHAR));
    if (kmdfDbcs && first == 0x81) {
        CHECK(from->Length == 2 && (from->Buffer[1] == 0x41 || from->Buffer[1] == 0));
        to->Buffer[0] = from->Buffer[1] ? 0x3001 : 0xfffd;
    } else {
        CHECK(from->Length == 1);
        to->Buffer[0] = first == 0x80 ? 0x20ac : first;
    }
    to->Buffer[1] = 0;
    to->Length = sizeof(WCHAR);
    return STATUS_SUCCESS;
}

static PVOID slotAnsiUnicodeSize = (PVOID)kmdfAnsiUnicodeSize;
static PVOID slotAnsiToUnicode = (PVOID)kmdfAnsiToUnicode;

static unsigned targetReports, targetCallbacks;
SIZE_T NTAPI RtlCompareMemory(const VOID *left, const VOID *right, SIZE_T bytes)
{
    SIZE_T i;
    for (i = 0; i < bytes && ((const UCHAR *)left)[i] == ((const UCHAR *)right)[i]; ++i)
        ;
    return i;
}

static const GUID targetEvent = {
    0xcb3a4010, 0x46f0, 0x11d0, {0xb0, 0x8f, 0, 0x60, 0x97, 0x13, 5, 0x3f}
};
static LONG targetNameOffset;
static FILE_OBJECT targetFile;

static NTSTATUS NTAPI reportTarget(PDEVICE_OBJECT device, PVOID structure)
{
    const TARGET_DEVICE_CUSTOM_NOTIFICATION *message = structure;
    CHECK(irql == PASSIVE_LEVEL && refs(device) == 1);
    CHECK(message->Size == offsetof(TARGET_DEVICE_CUSTOM_NOTIFICATION, CustomDataBuffer) + 1);
    CHECK(message->Version == 7 && message->FileObject == &targetFile);
    CHECK(!memcmp(&message->Event, &targetEvent, sizeof(targetEvent)));
    CHECK(message->NameBufferOffset == targetNameOffset && message->CustomDataBuffer[0] == 0x5a);
    ++targetReports;
    return STATUS_NOT_IMPLEMENTED;
}

static PVOID slotReportTarget = (PVOID)reportTarget;
static PVOID slotSnprintf = (PVOID)0x3100;
static PVOID slotThreadMultiple = (PVOID)0x3200;
static PVOID slotThreadRefHandle = (PVOID)0x3210;
static PVOID slotThreadRefPointer = (PVOID)0x3220;
static PVOID slotThreadDeref = (PVOID)0x3230;
static PVOID slotThreadRef = (PVOID)0x3240;
static PVOID slotThreadCreate = (PVOID)0x3250;
static PVOID slotThreadTerminate = (PVOID)0x3260;
static PVOID slotThreadCurrent = (PVOID)0x3270;
static PVOID slotThreadInitEvent = (PVOID)0x3280;
static PVOID slotThreadSetEvent = (PVOID)0x3290;

#ifdef WK_W120_THREAD_CANDIDATE
#define TEST_THREAD_ABI WK_W120_THREAD_CANDIDATE_ABI
#else
#define TEST_THREAD_ABI WK_W120_THREAD_QUALIFIED_ABI
#endif
static unsigned threadReady, threadPrepares, reenterThreadPrepare;
static unsigned threadPoolAllocations, threadPoolFrees;
static ULONG threadPoolMemory[32];
static PVOID threadPoolAnswer;
static int threadPrepareRefused;

static PVOID NTAPI threadNativeAllocate(POOL_TYPE type, SIZE_T bytes, ULONG tag)
{
    CHECK(type == NonPagedPool && bytes == sizeof(threadPoolMemory) && tag == 0x74546B57UL);
    ++threadPoolAllocations;
    return threadPoolAnswer;
}

static VOID NTAPI threadNativeFree(PVOID address)
{
    CHECK(address && address == threadPoolAnswer);
    ++threadPoolFrees;
}

static PVOID slotThreadAllocate = (PVOID)threadNativeAllocate;

#ifdef WK_W120_THREAD_CANDIDATE
static unsigned threadPrintEnabled, threadPrintReads, threadPrintLogs;
VOID NTAPI WkW120SetThreadPrintLog(WK_W120_THREAD_PRINT_LOG log);

static int WK_CDECL readMismatchedThreadPrint(WK_W120_THREAD_WORD address, unsigned char *bytes)
{
    CHECK(address == WK_THREAD_PRINT_FIRST);
    ++threadPrintReads;
    memset(bytes, 0, WK_THREAD_PRINT_BYTES);
    return 1;
}

int WkW120TestCheckThreadPrint(unsigned profile,
    const WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT], WK_W120_THREAD_PRINT_LOG log)
{
    /* The other preparation tests install callable host pool functions. */
    if (!threadPrintEnabled) return 1;
    return WkW120CheckThreadPrint(profile, addresses, readMismatchedThreadPrint, log);
}

static void WK_CDECL logMismatchedThreadPrint(const char *line)
{
    static const char first[] = "WKW120: thread provider refused PsCreateSystemThread offset=0 live=";

    if (!threadPrintLogs)
        CHECK(!strncmp(line, first, sizeof(first) - 1));
    else
        CHECK(strstr(line, " offset=unavailable live=unavailable address=0x") != NULL);
    ++threadPrintLogs;
}
#endif

static unsigned long WK_CDECL modelVmmThread(void) { return 15; }

unsigned NTAPI WkW120ThreadPrepare(const WKW120_THREAD_BOOT *boot, const WKW120_THREAD_PLATFORM *platform)
{
    ++threadPrepares;
    if (reenterThreadPrepare) {
        reenterThreadPrepare = 0;
        CHECK(!WkW120PrepareThreadGroup(platform));
    }
    CHECK(platform->Abi == TEST_THREAD_ABI &&
          (platform->Profile == WKW120_THREAD_SE || platform->Profile == WKW120_THREAD_ME));
    CHECK(platform->CurrentVmmThread() == 15);
    CHECK((PVOID)boot->Create == slotThreadCreate && (PVOID)boot->Terminate == slotThreadTerminate);
    CHECK((PVOID)boot->ReferenceHandle == slotThreadRefHandle &&
          (PVOID)boot->ReferencePointer == slotThreadRefPointer);
    CHECK((PVOID)boot->Reference == slotThreadRef && (PVOID)boot->Dereference == slotThreadDeref);
    CHECK((PVOID)boot->Close == slotClose && (PVOID)boot->Wait == slotWait &&
          (PVOID)boot->WaitMultiple == slotThreadMultiple && boot->RawZwWait == slotWait);
    CHECK((PVOID)boot->CurrentThread == slotThreadCurrent &&
          (PVOID)boot->InitializeEvent == slotThreadInitEvent && (PVOID)boot->SetEvent == slotThreadSetEvent);
    CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
    return !threadPrepareRefused;
}

unsigned NTAPI WkW120ThreadReady(VOID) { return threadReady; }

#ifdef WK_W120_THREAD_ROUTE_0150
const WKW120_ROUTE_THREAD_TABLE_V1 WkW120RouteThreadTableV1 = {
    sizeof(WKW120_ROUTE_THREAD_TABLE_V1),
#define EMPTY_ROUTE_SLOT(name) NULL,
    WKW120_THREAD_NAMES(EMPTY_ROUTE_SLOT)
#undef EMPTY_ROUTE_SLOT
    NULL, NULL
};
#endif

static const char *const threadGroupNames[] = {
    "KeWaitForMultipleObjects", "KeWaitForSingleObject",
    "ObReferenceObjectByHandle", "ObReferenceObjectByPointer",
    "ObfDereferenceObject", "ObfReferenceObject", "PsCreateSystemThread",
    "PsTerminateSystemThread", "ZwClose", "ZwWaitForSingleObject",
};

static unsigned prepareModelThread(void)
{
    const WKW120_THREAD_PLATFORM platform = {
        TEST_THREAD_ABI, WKW120_THREAD_SE, modelVmmThread
    };
    return WkW120PrepareThreadGroup(&platform);
}

static void mockThreadGroup(WK_W120_REGISTERED *regs)
{
    unsigned i;
    for (i = 0; i < WKW120_THREAD_COUNT; ++i) {
        regs[i].Module = "ntoskrnl.exe";
        regs[i].Name = threadGroupNames[i];
        regs[i].Address = (PVOID)(ULONG_PTR)(0x4000 + i * 16);
    }
}
WK_W120_IMPORT WkW120Imports[] = {
    { "IoReportTargetDeviceChange", 0, &slotReportTarget },
    { "RtlxAnsiStringToUnicodeSize", 0, &slotAnsiUnicodeSize },
    { "RtlAnsiStringToUnicodeString", 0, &slotAnsiToUnicode },
    { "IoOpenDeviceInterfaceRegistryKey", 0, &slotOpenFriendly },
    { "ZwSetValueKey", 0, &slotSetFriendly },
    { "ZwQueryValueKey", 0, &slotQueryValue },
    { "ZwClose", 0, &slotClose },
    { "ExFreePool", 1, &slotHalExFreePool },
    { "ExFreePool", 0, &slotExFreePool },
    { "ExAllocatePoolWithTag", 0, &slotThreadAllocate },
    { "KeFlushWriteBuffer", 1, &slotKeFlush },
    { "KeWaitForSingleObject", 0, &slotWait },
    { "KeWaitForMultipleObjects", 0, &slotThreadMultiple },
    { "ObReferenceObjectByHandle", 0, &slotThreadRefHandle },
    { "ObReferenceObjectByPointer", 0, &slotThreadRefPointer },
    { "ObfDereferenceObject", 0, &slotThreadDeref },
    { "ObfReferenceObject", 0, &slotThreadRef },
    { "PsCreateSystemThread", 0, &slotThreadCreate },
    { "PsTerminateSystemThread", 0, &slotThreadTerminate },
    { "ZwWaitForSingleObject", 0, &slotWait },
    { "KeGetCurrentThread", 0, &slotThreadCurrent },
    { "KeInitializeEvent", 0, &slotThreadInitEvent },
    { "KeSetEvent", 0, &slotThreadSetEvent },
    { "KeDelayExecutionThread", 0, &slotDelay },
    { "ExGetPreviousMode", 0, &slotMode },
    { "KfRaiseIrql", 1, &slotRaise },
    { "KfLowerIrql", 1, &slotLower },
    { "IoIsWdmVersionAvailable", 0, &slotLevel },
    { "KeGetCurrentIrql", 1, &slotGetIrql },
    { "KeBugCheckEx", 1, &slotBugCheckWork },
    { "MmLockPagableDataSection", 0, &slotLockSection },
    { "_snprintf", 0, &slotSnprintf },
    { 0, 0, 0 }
};

/* ------------------------------------------------------------------ */
/* Helpers over the generated table and the forms                      */
/* ------------------------------------------------------------------ */

extern volatile LONG WkW120State;
extern volatile NTSTATUS WkW120InitStatus;
typedef struct { const char *Name; ULONG Form; ULONG In2000; ULONG Approx; ULONG Override; } WK_W120_TABENT;
extern WK_W120_TABENT WkW120Table[];
extern const ULONG WkW120Count;
extern ULONG WkW120Complete2000;
extern const WK_RTL_EXPORT WkW120ApproxForms[];
extern PVOID W120Target[];
/* The interrupt and MDL tables, exposed for their host checks. */
extern volatile LONG WkW120IrqReaders;
extern volatile LONG WkW120IrqCount;
extern void *WkW120Irqs;
void WkSdLock(void);
void WkSdUnlock(void);

static ULONG indexOf(const char *name)
{
    ULONG i;
    for (i = 0; i < WkW120Count; ++i)
        if (!strcmp(WkW120Table[i].Name, name))
            return i;
    CHECK(!"name in the table");
    return WkW120Count;
}
static PVOID form(const char *name)
{
    ULONG i = indexOf(name);
    return i < WkW120Count ? W120Target[i] : NULL;
}
static PVOID approxForm(const char *name)
{
    const WK_RTL_EXPORT *e;
    if (!strcmp(name, "RtlCheckRegistryKey")) return (PVOID)W120_RtlCheckRegistryKey;
    if (!strcmp(name, "RtlCreateRegistryKey")) return (PVOID)W120_RtlCreateRegistryKey;
    for (e = WkW120ApproxForms; e->Name; ++e)
        if (!strcmp(e->Name, name))
            return e->Address;
    CHECK(WkRtlXpApproximateLookup(name, FALSE) == NULL);
    return WkRtlXpApproximateLookup(name, TRUE);
}
static PVOID portableForm(const char *name)
{
    const WK_RTL_EXPORT *e;
    for (e = WkSvcExports; e->Name; ++e)
        if (!strcmp(e->Name, name))
            return e->Address;
    CHECK(!"name in wdmsvc.c's table");
    return NULL;
}

/* ------------------------------------------------------------------ */
/* The checks                                                          */
/* ------------------------------------------------------------------ */

static PVOID NTAPI fakeSystemLookup(PUNICODE_STRING name);
PVOID WkW120AvsAccessCheckRoutine(VOID);
PVOID WkW120AvsSafeMapRoutine(VOID);

typedef ULONG (NTAPI *HAL_SET_BUS_DATA)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG);
static ULONG halWriteCalls, halWriteResult;
static UCHAR halWriteBuffer[8];

ULONG HalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ++halWriteCalls;
    CHECK((type == PCIConfiguration || type == EisaConfiguration) && bus == 2 && slot == 35);
    CHECK(buffer == halWriteBuffer && offset == 0 && length == sizeof(halWriteBuffer));
    return halWriteResult;
}

static void halSetBusData(void)
{
    HAL_SET_BUS_DATA write = (HAL_SET_BUS_DATA)form("HalSetBusData");
    halWriteResult = 3;
    CHECK(write(PCIConfiguration, 2, 35, halWriteBuffer, sizeof(halWriteBuffer)) == 3);
    halWriteResult = 0;
    CHECK(write(EisaConfiguration, 2, 35, halWriteBuffer, sizeof(halWriteBuffer)) == 0);
    CHECK(halWriteCalls == 2);
}

static void xpCrash(void)
{
    typedef VOID (NTAPI *BUGCHECK)(ULONG);
    BUGCHECK stop = (BUGCHECK)form("KeBugCheck");
    CHECK(stop != NULL);
    if (!stop) return;
    xpTerminalArmed = 1;
    if (!setjmp(xpTerminal)) {
        stop(0xffffffffUL);
        CHECK(0 && "KeBugCheck must enter the terminal native path");
    }
    xpTerminalArmed = 0;
    CHECK(xpStopCode == 0xffffffffUL);
    CHECK((xpStopParameters[0] | xpStopParameters[1] |
           xpStopParameters[2] | xpStopParameters[3]) == 0);
}

static void everyName(void)
{
    ULONG i;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120AvsAccessCheckRoutine() == NULL);
    for (i = 0; i < WkW120Count; ++i)
        CHECK(W120Target[i] != NULL);
    /* The level name is exported, and every approximation the table marks
     * selects a portable approximation (records 0042 and 0063). The error
     * log target shared with 2000 is exercised by errorLog(). */
    CHECK(form("IoIsWdmVersionAvailable") != NULL);
    xpCrash();
    {
        typedef BOOLEAN (NTAPI *VALIDATE)(ULONG, PVOID);
        VALIDATE validate = (VALIDATE)form("SeValidSecurityDescriptor");
        ULONG descriptor[8] = {0x80040001, 20, 0, 0, 0, 0x101, 0x05000000, 18};
        CHECK(validate && validate(sizeof(descriptor), descriptor));
        CHECK(validate && !validate(sizeof(descriptor) - 1, descriptor));
    }
    for (i = 0; i < WkW120Count; ++i)
        if ((WkW120Table[i].Approx & 1) && strcmp(WkW120Table[i].Name, "IoFreeErrorLogEntry"))
            CHECK(W120Target[i] == approxForm(WkW120Table[i].Name));
    {
        typedef NTSTATUS (NTAPI *OPEN)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
        OPEN open = (OPEN)form("ZwOpenFile");
        OBJECT_ATTRIBUTES attributes = {0};
        HANDLE handle = NULL;
        IO_STATUS_BLOCK iosb;
        attributes.RootDirectory = (HANDLE)0x456;
        CHECK(open && open(&handle, 0x123, &attributes, &iosb, 1, 0x20) == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(!handle && iosb.Status == STATUS_OBJECT_NAME_NOT_FOUND && iosb.Information == 0);
        xpFilePresent = 1;
        CHECK(open && open(&handle, 0x123, &attributes, &iosb, 1, 0x20) == STATUS_SUCCESS);
        CHECK(handle == (HANDLE)0x789 && iosb.Status == STATUS_SUCCESS && iosb.Information == 1);
        xpFilePresent = 0;
    }
    /* On 2000 too, the stub's lookup given. */
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120AvsAccessCheckRoutine() == (PVOID)0x8A00);
    CHECK(WkW120AvsSafeMapRoutine() == (PVOID)0x8B00);
    for (i = 0; i < WkW120Count; ++i)
        CHECK(W120Target[i] != NULL);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120AvsAccessCheckRoutine() == NULL);
#ifdef WK_AVS_QEMU_MAP98
    CHECK(WkW120AvsSafeMapRoutine() == form("MmMapLockedPagesSpecifyCache"));
#else
    CHECK(WkW120AvsSafeMapRoutine() == NULL);
#endif
}

/* ------------------------------------------------------------------ */
/* The option (record 0042, sections 4.2, 4.3 and 4.8)               */
/* ------------------------------------------------------------------ */

typedef BOOLEAN (NTAPI *LEVEL)(UCHAR, UCHAR);
typedef PVOID (NTAPI *LOOKUP_FN)(PUNICODE_STRING);
static const WCHAR sLevel[] = { 'I', 'o', 'I', 's', 'W', 'd', 'm', 'V', 'e', 'r', 's', 'i', 'o', 'n',
    'A', 'v', 'a', 'i', 'l', 'a', 'b', 'l', 'e', 0 };
static const WCHAR sCm[] = { 'C', 'm', 'R', 'e', 'g', 'i', 's', 't', 'e', 'r', 'C', 'a', 'l', 'l',
    'b', 'a', 'c', 'k', 0 };

/* One start of the 98 family, in a child process of its own so that its
 * one publication is fresh: the option as given, the VxD's registration of
 * the level name done or not, and the static answer and the lookup's
 * answer compared. Exits with the number of failed checks. */
/* Only the portable export selection and version answers are exercised here.
 * The scheduler and I/O contracts are exercised by wdm600_test. */
ULONG Wk600GuardedRegion(LONG change) { (void)change; return 0; }
VOID Wk600InitializeGate(PKEVENT gate) { (void)gate; }
VOID FASTCALL Wk600AcquireMutex(PFAST_MUTEX mutex) { (void)mutex; }
VOID FASTCALL Wk600ReleaseMutex(PFAST_MUTEX mutex) { (void)mutex; }
BOOLEAN Wk600TryMutex(PFAST_MUTEX mutex) { (void)mutex; return FALSE; }
static ULONGLONG nativeInterruptTime;
ULONGLONG KeQueryInterruptTime(VOID) { return nativeInterruptTime; }
static LONGLONG systemTime = 0x01d0000000000000LL;
VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER time)
{
    if (uuidCheckLock) CHECK(uuidMutex && !uuidMutex->Header.SignalState && irql == PASSIVE_LEVEL);
    time->QuadPart = systemTime += 10;
}
/* The VMM's ExRaiseStatus does not return: the test's own jump stands in. */
static jmp_buf raised;
static int raiseArmed;
static NTSTATUS raisedStatus;
VOID NTAPI ExRaiseStatus(NTSTATUS status)
{
    raisedStatus = status;
    if (raiseArmed) longjmp(raised, 1);
    CHECK(!"ExRaiseStatus outside an armed case");
}
BOOLEAN Wk600TestCpuId(ULONG leaf, ULONG subleaf, ULONG registers[4])
{
    (void)leaf; (void)subleaf; (void)registers;
    return FALSE;
}
VOID Wk600ReferenceObject(PVOID object) { (void)object; }
VOID Wk600DereferenceObject(PVOID object) { (void)object; }
VOID Wk600QueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type) { ExQueueWorkItem(item, type); }
VOID NTAPI Wk600FlushQueuedDpcs(VOID) {}
static ULONG lookasideType600;
static PVOID lookasideAllocator600;
VOID Wk600InitLookaside(PVOID list, ULONG type, PVOID allocate, PVOID release,
    SIZE_T size, ULONG tag, USHORT depth)
{
    (void)list; (void)release; (void)size; (void)tag; (void)depth;
    lookasideType600 = type;
    lookasideAllocator600 = allocate;
}
VOID Wk600EmptyLookaside(PVOID list) { (void)list; }
#ifdef WK_W600_LINE_TEST
#include "wkw600_line_under_test.h"
#else
NTSTATUS Wk600InterruptLine(PDEVICE_OBJECT pdo, WK_600_IRQ *line)
{ (void)pdo; (void)line; return STATUS_NOT_SUPPORTED; }
#endif
NTSTATUS NTAPI Wk600ConnectInterrupt(PKINTERRUPT *result, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY processors, BOOLEAN floatingSave)
{
    return IoConnectInterrupt(result, routine, context, lock, vector, irql, synchronize,
                              mode, share, processors, floatingSave);
}
VOID NTAPI Wk600DisconnectInterrupt(PKINTERRUPT object) { (void)object; }
PVOID NTAPI WkW600AllocateContiguous(SIZE_T bytes, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high,
    PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache)
{ (void)bytes; (void)low; (void)high; (void)boundary; (void)cache; return NULL; }

static void version600(ULONG level)
{
    typedef BOOLEAN (NTAPI *NTDDI)(ULONG);
    NTSTATUS (NTAPI *get)(WK_XP_VERSION *) = form("RtlGetVersion");
    BOOLEAN (NTAPI *ps)(PULONG, PULONG, PULONG, PUNICODE_STRING) = form("PsGetVersion");
    NTSTATUS (NTAPI *verify)(WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS) = form("RtlVerifyVersionInfo");
    NTDDI ddi = form("RtlIsNtDdiVersionAvailable");
    NTDDI sp = form("RtlIsServicePackVersionInstalled");
    WK_XP_VERSION_EX v;
    ULONG major, minor, build;
    UNICODE_STRING csd;
    int win7 = level == 0x600;
    v.Basic.Size = sizeof(v);
    CHECK(get(&v.Basic) == STATUS_SUCCESS);
    CHECK(v.Basic.Major == (win7 ? 6 : level ? 5 : 4));
    CHECK(v.Basic.Minor == (level ? 1 : 10) && v.Basic.Build == (win7 ? 7601 : level ? 2600 : 2222));
    CHECK(v.Basic.Platform == (level ? 2 : 1) && v.ServicePackMajor == (win7 ? 1 : 0));
    CHECK(!ps(&major, &minor, &build, &csd));
    CHECK(major == v.Basic.Major && minor == v.Basic.Minor && build == v.Basic.Build);
    CHECK(verify(&v, 0x2, 1ULL << 3) == STATUS_SUCCESS);
    v.Basic.Major++;
    CHECK(verify(&v, 0x2, 1ULL << 3) != STATUS_SUCCESS);
    CHECK(ddi(0x05010000) == !!level && ddi(0x06010000) == win7 && !ddi(0x06020000));
    CHECK(ddi(0x06010100) == win7 && !ddi(0x06010200));
    CHECK(!sp(0x06000000) && sp(0x06010000) == win7);
    CHECK(sp(0x06010100) == win7 && !sp(0x06010200) && !sp(0x06020000));
}

typedef struct {
    WORK_QUEUE_ITEM Work;
    PIO_WORKITEM_ROUTINE Legacy;
    PDEVICE_OBJECT Device;
    PVOID Context;
} NATIVE_WORK_600;

static PIO_WORKITEM nativeItem;
static unsigned nativeRuns, extendedRuns, nativeFrees;

static VOID observeNativeWork(PDEVICE_OBJECT device, PVOID context)
{
    CHECK((PVOID)device == context);
    ++nativeRuns;
}

static VOID runNative(PVOID parameter)
{
    NATIVE_WORK_600 *item = parameter;
    PDEVICE_OBJECT device = item->Device;
    CHECK(item->Work.List.Flink == NULL);
    item->Legacy(device, item->Context);
    ObfDereferenceObject(device);
}

static VOID NTAPI queueNative(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE callback,
    WORK_QUEUE_TYPE type, PVOID context)
{
    NATIVE_WORK_600 *native = (NATIVE_WORK_600 *)item;
    CHECK(item == nativeItem && type == CriticalWorkQueue);
    native->Legacy = callback;
    native->Context = context;
    ObfReferenceObject(native->Device);
    ExQueueWorkItem(&native->Work, type);
}

static VOID NTAPI freeNative(PIO_WORKITEM item)
{
    CHECK(item == nativeItem);
    ++nativeFrees;
}

/* Mock the bind/hold/release contract (record 0083, section 3.3).
 * Dropping Base stands in for NTKERN freeing the image. */
static PVOID heldImage, imageObject;
static int imageBinds, imageHolds, imageReleases, imageCallbacks, imagePassive;
static int imageBindAnswer, imageRefuseHold, imageHoldAttempts;
static int imageBase, imagesHeld, imageOwed, imageFrees, imageDrains;
static long imageRefsAtRelease;

static LONG NTAPI testImageBind(PVOID init, int passive, PVOID *slot)
{
    ++imageBinds;
    imagePassive = passive;
    *slot = NULL;
    if (imageBindAnswer) return imageBindAnswer;
    CHECK(init != NULL && (imageBase || imagesHeld));
    heldImage = init;
    *slot = (PVOID)((ULONG_PTR)init + 1);
    return 0;
}

static int NTAPI testImageHold(PVOID slot)
{
    CHECK(slot == (PVOID)((ULONG_PTR)heldImage + 1));
    ++imageHoldAttempts;
    if (imageRefuseHold || (!imageBase && !imagesHeld)) return 0;
    ++imageHolds;
    ++imagesHeld;
    return 1;
}

static int NTAPI testImageRelease(PVOID token)
{
    CHECK(token == (PVOID)((ULONG_PTR)heldImage + 1) && imagesHeld > 0);
    --imagesHeld;
    ++imageReleases;
    imageRefsAtRelease = refs(imageObject);
    if (imageBase || imagesHeld) return 0;
    ++imageOwed;
    return 1;
}

static VOID NTAPI testImageFreeOwed(VOID)
{
    CHECK(irql == PASSIVE_LEVEL && imageOwed);
    ++imageDrains;
    imageFrees += imageOwed;
    imageOwed = 0;
}

static void bindImageHold(void)
{
    WkW120SetImageHold((PVOID)testImageBind, (PVOID)testImageHold,
        (PVOID)testImageRelease, (PVOID)testImageFreeOwed);
}

static void unbindImageHold(void) { WkW120SetImageHold(NULL, NULL, NULL, NULL); }
static int imageReleasesInCallback;
static VOID imageWork(PDEVICE_OBJECT device, PVOID context)
{
    CHECK(!imageFrees);
    CHECK((PVOID)device == imageObject && context == (PVOID)0x5a);
    imageReleasesInCallback = imageReleases;        /* still held while it runs */
    ++imageCallbacks;
}
static VOID NTAPI imageWorkEx(PVOID object, PVOID context, PVOID item)
{
    (void)item;
    imageWork(object, context);
}
typedef struct { long References; DRIVER_OBJECT Driver; } COUNTED_DRIVER;
static void imageReset(PVOID object)
{
    CHECK(!imagesHeld && !imageOwed);
    heldImage = NULL;
    imageBinds = imageHolds = imageReleases = imageCallbacks = imagePassive = 0;
    imageBindAnswer = imageRefuseHold = imageHoldAttempts = 0;
    imageFrees = imageDrains = 0;
    imageBase = 1;
    imageObject = object;
    imageRefsAtRelease = -2;
}

static BOOLEAN (NTAPI *tryWork600)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);
static VOID (NTAPI *releaseWork600)(PIO_WORKITEM);
static VOID (NTAPI *queueEx600)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID);

typedef struct {
    PDEVICE_OBJECT Device;
    PVOID Item;
    unsigned Runs, ExpectedRuns;
    BOOLEAN FreeInside;
} WORK_RUN_600;

static VOID NTAPI observeWork600(PVOID object, PVOID context, PVOID item)
{
    WORK_RUN_600 *reading = context;
    CHECK(object == reading->Device && item == reading->Item);
    ++reading->Runs;
    if (reading->Runs < reading->ExpectedRuns)
        queueEx600(item, observeWork600, CriticalWorkQueue, reading);
    else if (reading->FreeInside)
        releaseWork600(item);
    ++extendedRuns;
}

static VOID observeLegacyWork600(PDEVICE_OBJECT object, PVOID context)
{
    WORK_RUN_600 *reading = context;
    observeWork600(object, context, reading->Item);
}

static void workItem600(void)
{
    enum { Items = 40 };
    VOID (NTAPI *queueEx)(PVOID, WK_600_WORK_ROUTINE, WORK_QUEUE_TYPE, PVOID) = form("IoQueueWorkItemEx");
    VOID (NTAPI *queue)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID) = form("IoQueueWorkItem");
    VOID (NTAPI *initialize)(PVOID, WK_600_WORK_ITEM *) = form("IoInitializeWorkItem");
    VOID (NTAPI *uninitialize)(WK_600_WORK_ITEM *) = form("IoUninitializeWorkItem");
    ULONG (NTAPI *size)(VOID) = form("IoSizeofWorkItem");
    PIO_WORKITEM (NTAPI *allocate)(PDEVICE_OBJECT) = form("IoAllocateWorkItem");
    PDEVICE_OBJECT device = makeDevice();
    WK_600_WORK_ITEM storage[Items / 2];
    WORK_RUN_600 calls[Items] = { 0 };
    NATIVE_WORK_600 native = { 0 };
    WORK_RUN_600 nativeCall = { device, &native, 0, 2, FALSE };
    unsigned i, requests;
    int expectedStops = bugChecks;

    queueEx600 = queueEx;
    tryWork600 = form("IoTryQueueWorkItem");
    releaseWork600 = form("IoFreeWorkItem");
    CHECK(size() == sizeof(storage[0]));
    irql = DISPATCH_LEVEL + 1;
    watchSpinLock = 1;
    initialize(device, &storage[0]);
    CHECK(irql == DISPATCH_LEVEL + 1);
    uninitialize(&storage[0]);
    CHECK(irql == DISPATCH_LEVEL + 1);
    watchSpinLock = 0;
    irql = PASSIVE_LEVEL;
    for (i = 0; i < Items; ++i) {
        calls[i].Device = device;
        calls[i].ExpectedRuns = i ? 1 : 2;
        if (i < Items / 2) {
            calls[i].Item = &storage[i];
            initialize(device, calls[i].Item);
        } else {
            calls[i].Item = allocate(device);
            CHECK(calls[i].Item);
            calls[i].FreeInside = TRUE;
        }
    }

    CHECK(!refs(device));
    poolFails = batchWork = bugCheckAllowed = 1;
    workHead = workTail = 0;
    requests = poolRequests;
    for (i = 0; i < Items; ++i) {
        CHECK(!tryWork600(calls[i].Item, observeWork600, CriticalWorkQueue, &calls[i]));
        if (i && i % 3 == 0)
            queue(calls[i].Item, observeLegacyWork600, CriticalWorkQueue, &calls[i]);
        else
            queueEx(calls[i].Item, observeWork600, CriticalWorkQueue, &calls[i]);
        CHECK(!tryWork600(calls[i].Item, observeWork600, CriticalWorkQueue, &calls[i]));
    }
    CHECK(workTail == Items && workHead == 0 && bugChecks == expectedStops + Items);
    while (workHead < workTail) runNextWork();
    CHECK(extendedRuns == Items + 1);
    for (i = 0; i < Items; ++i) CHECK(calls[i].Runs == calls[i].ExpectedRuns);
    CHECK(refs(device) == 0);

    nativeItem = (PIO_WORKITEM)&native;
    native.Device = device;
    native.Work.Parameter = &native;
    native.Work.WorkerRoutine = runNative;
    WkW120SetNativeWorkFamily((PVOID)queueNative, (PVOID)freeNative);
    queue(nativeItem, observeNativeWork, CriticalWorkQueue, device);
    CHECK(workTail == Items + 2 && refs(device) == 1);
    runNextWork();
    CHECK(nativeRuns == 1 && !refs(device));
    CHECK(!tryWork600(nativeItem, observeWork600, CriticalWorkQueue, &nativeCall));
    CHECK(bugChecks == expectedStops + Items);
    queueEx(nativeItem, observeWork600, CriticalWorkQueue, &nativeCall);
    CHECK(workTail == Items + 3);
    CHECK(!tryWork600(nativeItem, observeWork600, CriticalWorkQueue, &nativeCall));
    while (workHead < workTail) runNextWork();
    CHECK(nativeCall.Runs == 2 && !refs(device));
    queue(nativeItem, observeNativeWork, CriticalWorkQueue, device);
    runNextWork();
    releaseWork600(nativeItem);
    CHECK(nativeRuns == 2 && nativeFrees == 1);
    WkW120SetNativeWorkFamily(NULL, NULL);

    queueEx(calls[1].Item, observeWork600, CriticalWorkQueue, &calls[1]);
    uninitialize(calls[1].Item);
    CHECK(!tryWork600(calls[1].Item, observeWork600, CriticalWorkQueue, &calls[1]));
    while (workHead < workTail) runNextWork();
    CHECK(calls[1].Runs == 1 && !refs(device));
    CHECK(requests == poolRequests);
    CHECK(bugChecks == expectedStops + Items + 1);
    bugChecks = expectedStops;
    poolFails = batchWork = bugCheckAllowed = 0;

    /* Image holds through both 6.00 queue forms (record 0083, section 3.3). */
    {
        COUNTED_DRIVER driver = { 0 };
        PIO_WORKITEM allocated;
        int before, refusal;
        unsigned freed;
        WORK_RUN_600 again = { device, NULL, 0, 2, TRUE };
        driver.Driver.Type = IO_TYPE_DRIVER;
        driver.Driver.DriverInit = (PVOID)0x1600;
        device->Type = IO_TYPE_DEVICE;
        device->DriverObject = &driver.Driver;
        bindImageHold();

        imageReset(&driver.Driver);
        initialize(&driver.Driver, &storage[0]);
        CHECK(imageBinds == 1 && imagePassive && !imageHolds && !refs(&driver.Driver));
        queueEx(&storage[0], imageWorkEx, CriticalWorkQueue, (PVOID)0x5a);
        CHECK(imageHolds == 1 && heldImage == (PVOID)0x1600 && !imageReleases && refs(&driver.Driver) == 1);
        imageBase = 0;
        queued.WorkerRoutine(queued.Parameter);
        CHECK(imageCallbacks == 1 && !imageReleasesInCallback);
        CHECK(imageReleases == 1 && imageRefsAtRelease == 0 && imageFrees == 1);
        uninitialize(&storage[0]);

        imageReset(device);
        allocated = allocate(device);
        CHECK(allocated && imageBinds == 1 && !imageHolds && !refs(device));
        again.Item = allocated;
        queue(allocated, observeLegacyWork600, CriticalWorkQueue, &again);
        CHECK(imageHolds == 1 && imagesHeld == 1);
        imageBase = 0;
        queued.WorkerRoutine(queued.Parameter);
        CHECK(again.Runs == 1 && imageHolds == 2 && imageReleases == 1 &&
              imagesHeld == 1 && refs(device) == 1 && !imageFrees);
        queued.WorkerRoutine(queued.Parameter);
        CHECK(again.Runs == 2 && imageReleases == 2 && !imagesHeld &&
              imageRefsAtRelease == 0 && imageFrees == 1 && lastPoolFree == allocated);

        imageReset(device);
        allocated = allocate(device);
        releaseWork600(allocated);
        CHECK(!imageHolds && !imageReleases && lastPoolFree == allocated);
        allocated = allocate(device);
        queue(allocated, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        releaseWork600(allocated);
        CHECK(imagesHeld == 1 && refs(device) == 1);
        queued.WorkerRoutine(queued.Parameter);
        CHECK(!imagesHeld && !imageCallbacks && !refs(device) && lastPoolFree == allocated);

        imageReset(device);
        initialize(device, &storage[1]);
        queueEx(&storage[1], imageWorkEx, CriticalWorkQueue, (PVOID)0x5a);
        uninitialize(&storage[1]);
        CHECK(imagesHeld == 1 && refs(device) == 1 && !imageReleases);
        imageBase = 0;
        queued.WorkerRoutine(queued.Parameter);
        CHECK(!imageCallbacks && imageReleases == 1 && imageRefsAtRelease == 0 && imageFrees == 1);

        imageReset(device);
        before = queuedCount;
        allocated = allocate(device);
        imageRefuseHold = 1;
        queue(allocated, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        imageRefuseHold = 0;
        queueEx(allocated, imageWorkEx, CriticalWorkQueue, (PVOID)0x5a);
        CHECK(queuedCount == before && !refs(device) && imageHoldAttempts == 1 && !imageHolds);
        freed = poolFrees;
        releaseWork600(allocated);
        CHECK(poolFrees == freed + 1 && lastPoolFree == allocated);

        initialize(device, &storage[1]);
        imageRefuseHold = 1;
        queueEx(&storage[1], imageWorkEx, CriticalWorkQueue, (PVOID)0x5a);
        imageRefuseHold = 0;
        queue((PIO_WORKITEM)&storage[1], imageWork, CriticalWorkQueue, (PVOID)0x5a);
        CHECK(queuedCount == before && !refs(device) && imageHoldAttempts == 2 && !imageHolds);
        uninitialize(&storage[1]);

        for (refusal = -2; refusal <= -1; ++refusal) {
            imageBindAnswer = refusal;
            CHECK(!allocate(device) && !refs(device));
        }
        imageBindAnswer = -2;
        initialize(device, &storage[2]);
        queue((PIO_WORKITEM)&storage[2], imageWork, CriticalWorkQueue, (PVOID)0x5a);
        queueEx(&storage[2], imageWorkEx, CriticalWorkQueue, (PVOID)0x5a);
        CHECK(queuedCount == before && !refs(device) && imageHoldAttempts == 2);
        uninitialize(&storage[2]);

        imageBindAnswer = -1;
        irql = DISPATCH_LEVEL;
        initialize(device, &storage[2]);
        initialize(device, &storage[3]);
        CHECK(!imagePassive && unheldLogs == 1);
        queue((PIO_WORKITEM)&storage[2], imageWork, CriticalWorkQueue, (PVOID)0x5a);
        irql = PASSIVE_LEVEL;
        CHECK(queuedCount == before + 1 && refs(device) == 1 && imageHoldAttempts == 2);
        queued.WorkerRoutine(queued.Parameter);
        CHECK(imageCallbacks == 1 && !refs(device) && !imageReleases);
        uninitialize(&storage[2]);
        uninitialize(&storage[3]);

        unbindImageHold();
        imageReset(device);
        allocated = allocate(device);
        queue(allocated, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        queued.WorkerRoutine(queued.Parameter);
        CHECK(imageCallbacks == 1 && !imageBinds && !imageHolds && !imageReleases && !refs(device));
        releaseWork600(allocated);
        imageObject = NULL;
        device->Type = 0;
        device->DriverObject = NULL;
    }
    freeDevice(device);
}

typedef struct {
    PDEVICE_OBJECT Pdo;
    PDRIVER_OBJECT Driver;
    NTSTATUS Status;
    unsigned Calls;
} EJECT_RESULT;

static unsigned ejectCalls;
static ULONG ejectResult;

static ULONG WK_CDECL ejectService(ULONG node, ULONG flags)
{
    CHECK(node == 0x42 && flags == 1 && irql == PASSIVE_LEVEL);
    ++ejectCalls;
    return ejectResult;
}

static VOID NTAPI ejectComplete(NTSTATUS status, PVOID context)
{
    EJECT_RESULT *result = context;
    CHECK(irql == PASSIVE_LEVEL);
    CHECK(refs(result->Pdo) == 1 && refs(result->Driver) == 1);
    CHECK(status == result->Status);
    if (heldImage && imageObject == result->Driver) CHECK(imagesHeld == 1 && !imageReleases);
    ++result->Calls;
}

static void eject600(void)
{
    typedef NTSTATUS (NTAPI *EJECT)(PDEVICE_OBJECT, WK_W120_EJECT_CALLBACK, PVOID, PDRIVER_OBJECT);
    EJECT eject = form("IoRequestDeviceEjectEx");
    PDEVICE_OBJECT pdo = makeDevice();
    struct { long References; DRIVER_OBJECT Driver; } driver = { 0 };
    ULONG ext[3] = { 0, 0, 0x42 };
    EJECT_RESULT result = { pdo, &driver.Driver, STATUS_PLUGPLAY_QUERY_VETOED, 0 };

    pdo->DeviceObjectExtension = (PVOID)ext;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_NOT_SUPPORTED);
    WkW120SetDeviceEject(ejectService);
    poolFails = 1;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!refs(pdo) && !refs(result.Driver) && !result.Calls);
    poolFails = 0;

    batchWork = 1;
    workHead = workTail = ejectCalls = 0;
    ejectResult = 0x17;
    irql = DISPATCH_LEVEL;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_SUCCESS);
    CHECK(workTail == 1 && !ejectCalls && !result.Calls);
    CHECK(refs(pdo) == 1 && refs(result.Driver) == 1);
    irql = PASSIVE_LEVEL;
    runNextWork();
    CHECK(ejectCalls == 1 && result.Calls == 1);
    CHECK(!refs(pdo) && !refs(result.Driver));

    ejectResult = 0;
    result.Status = STATUS_SUCCESS;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_SUCCESS);
    runNextWork();
    CHECK(ejectCalls == 2 && result.Calls == 2 && !refs(pdo) && !refs(result.Driver));

    ext[2] = 0;
    result.Status = STATUS_INVALID_DEVICE_REQUEST;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_SUCCESS);
    runNextWork();
    CHECK(ejectCalls == 2 && result.Calls == 3 && !refs(pdo) && !refs(result.Driver));

    ext[2] = 0x42;
    CHECK(eject(pdo, NULL, NULL, NULL) == STATUS_SUCCESS);
    runNextWork();
    CHECK(ejectCalls == 3 && result.Calls == 3 && !refs(pdo));

    /* The callback's driver image stays held until it has returned. */
    driver.Driver.Type = IO_TYPE_DRIVER;
    driver.Driver.DriverInit = (PVOID)0xe1ec;
    bindImageHold();
    imageReset(result.Driver);
    result.Status = STATUS_SUCCESS;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_SUCCESS);
    CHECK(imageHolds == 1 && heldImage == (PVOID)0xe1ec && !imageReleases);
    imageBase = 0;
    runNextWork();
    CHECK(result.Calls == 4 && imageReleases == 1 && imageRefsAtRelease == 0);
    CHECK(imageFrees == 1 && !refs(pdo));
    imageBindAnswer = -1;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(workTail == workHead && !refs(pdo) && !refs(result.Driver) && result.Calls == 4);
    imageBindAnswer = -2;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(workTail == workHead && !refs(pdo) && !refs(result.Driver) && result.Calls == 4);
    imageBindAnswer = 0;
    imageBase = 1;
    imageRefuseHold = 1;
    CHECK(eject(pdo, ejectComplete, &result, result.Driver) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(workTail == workHead && !refs(pdo) && !refs(result.Driver));
    /* Without a driver object, no binding is needed. */
    CHECK(eject(pdo, NULL, NULL, NULL) == STATUS_SUCCESS);
    runNextWork();
    CHECK(imageBinds == 4 && imageHolds == 1 && imageHoldAttempts == 2);
    unbindImageHold();
    batchWork = 0;
    WkW120SetDeviceEject(NULL);
    freeDevice(pdo);
}

static void friendlyProperty600(void)
{
    typedef NTSTATUS (NTAPI *SET)(PVOID, PVOID, ULONG, ULONG, ULONG, ULONG, PVOID);
    typedef NTSTATUS (NTAPI *GET)(PVOID, PVOID, ULONG, ULONG, ULONG, PVOID, PULONG, PULONG);
    SET set = form("IoSetDeviceInterfacePropertyData");
    GET get = form("IoGetDeviceInterfacePropertyData");
    struct { GUID Format; ULONG Id; } key = { { 0x026e516e, 0xb814, 0x414b,
        { 0x83, 0xcd, 0x85, 0x6d, 0x6f, 0xef, 0x48, 0x22 } }, 2 };
    UNICODE_STRING link = { 0 };
    WCHAR result[sizeof(friendlyText) / sizeof(WCHAR)];
    ULONG required, type;

    watchFriendly = watchDelete = 1;
    callerOpen = privateOpen = valuePresent = 0;
    privateOpenStatus = deleteStatus = STATUS_SUCCESS;
    CHECK(set(&link, &key, 0, 0, WK_600_PROP_STRING, sizeof(friendlyText),
              (PVOID)friendlyText) == STATUS_SUCCESS && valuePresent);
    CHECK(get(&link, &key, 0, 0, sizeof(result), result, &required, &type) == STATUS_SUCCESS);
    CHECK(required == sizeof(result) && type == WK_600_PROP_STRING &&
          !memcmp(result, friendlyText, sizeof(result)));
    CHECK(set(&link, &key, 0, 0, 0, 0, NULL) == STATUS_SUCCESS && !valuePresent);
    CHECK(get(&link, &key, 0, 0, sizeof(result), result, &required, &type) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(!callerOpen && !privateOpen && reusedHandleOpen);
    watchFriendly = watchDelete = reusedHandleOpen = 0;
}

static BOOLEAN levelIsr(PKINTERRUPT interrupt, PVOID context)
{
    (void)interrupt;
    (void)context;
    return TRUE;
}

static void interruptRoutes600(void)
{
    NTSTATUS (NTAPI *connect)(WK_600_CONNECT *) = form("IoConnectInterruptEx");
    WK_600_CONNECT request = { 0 };
    DEVICE_OBJECT pdo = { 0 };
    PKINTERRUPT interrupt = NULL;

    request.Version = WK_600_CONNECT_LINE;
    request.u.line.Pdo = &pdo;
    request.u.line.Routine = levelIsr;
    request.u.line.Interrupt = &interrupt;
    CHECK(connect(&request) == STATUS_NOT_SUPPORTED && !interrupt &&
          request.Version == WK_600_CONNECT_FULLY);
    request.Version = WK_600_CONNECT_MESSAGE;
    request.u.message.Fallback = levelIsr;
    CHECK(connect(&request) == STATUS_NOT_SUPPORTED && !interrupt &&
          request.Version == WK_600_CONNECT_FULLY);

    memset(&request, 0, sizeof(request));
    request.Version = WK_600_CONNECT_FULLY;
    request.u.fully.Pdo = &pdo;
    request.u.fully.Interrupt = &interrupt;
    request.u.fully.Routine = levelIsr;
    request.u.fully.Vector = 11;
    request.u.fully.Irql = request.u.fully.Synchronize = 5;
    request.u.fully.Mask = 1;
    CHECK(connect(&request) == STATUS_SUCCESS && interrupt);
}

typedef VOID (NTAPI *PLATFORM_NOTIFY)(ULONG event, ULONG_PTR thread);
typedef VOID (WK_CDECL *STACK_ENTRY)(PVOID);
typedef VOID (WK_CDECL *STACK_SWITCH)(STACK_ENTRY, PVOID, PVOID, ULONG);
extern PLATFORM_NOTIFY NTAPI WkW600SetPlatform(ULONG_PTR (WK_CDECL *current)(VOID), STACK_SWITCH stack);

static ULONG_PTR vmmThread600;
static STACK_ENTRY switchEntry600;
static PVOID switchParameter600;
static ULONG_PTR switchLow600, switchHigh600;

static ULONG_PTR WK_CDECL currentThread600(VOID) { return vmmThread600; }

static void activeStack600(void) { switchEntry600(switchParameter600); }

static VOID WK_CDECL switchStack600(STACK_ENTRY entry, PVOID parameter, PVOID top, ULONG bytes)
{
    ucontext_t caller, expanded;
    int read = getcontext(&expanded);
    CHECK(read == 0);
    if (read) return;
    switchEntry600 = entry;
    switchParameter600 = parameter;
    switchHigh600 = (ULONG_PTR)top;
    switchLow600 = switchHigh600 - bytes;
    expanded.uc_link = &caller;
    expanded.uc_stack.ss_sp = (PVOID)switchLow600;
    expanded.uc_stack.ss_size = bytes;
    expanded.uc_stack.ss_flags = 0;
    makecontext(&expanded, activeStack600, 0);
    CHECK(swapcontext(&caller, &expanded) == 0);
}

static VOID NTAPI noteCallout(PVOID parameter) { ++*(int *)parameter; }

static VOID NTAPI readExpandedBounds(PVOID parameter)
{
    VOID (NTAPI *limits)(PULONG_PTR, PULONG_PTR) = Wk600LookupBase("IoGetStackLimits");
    ULONG (NTAPI *within)(ULONG_PTR, SIZE_T) = form("IoWithinStackLimits");
    ULONG_PTR low, high;
    limits(&low, &high);
    CHECK(low == switchLow600 && high == switchHigh600);
    CHECK(within(low, high - low) && !within(low - 1, 1) && !within(high - 1, 2));
    noteCallout(parameter);
}

static void activityAndClock600(void)
{
    NTSTATUS (NTAPI *control)(ULONG, GUID *) = form("EtwActivityIdControl");
    PLATFORM_NOTIFY notify = WkW600SetPlatform(currentThread600, NULL);
    const GUID empty = { 0 };
    GUID id = { 0 }, value = { 0 }, other = { 0 };
    vmmThread600 = 100;
    CHECK(control(5, &value) == STATUS_SUCCESS && !memcmp(&value, &empty, sizeof(value)));
    CHECK(control(1, &id) == STATUS_SUCCESS && id.Data1);
    vmmThread600 = 101;
    CHECK(control(1, &value) == STATUS_SUCCESS && !memcmp(&value, &empty, sizeof(value)));
    CHECK(control(5, &value) == STATUS_SUCCESS && !memcmp(&value, &empty, sizeof(value)));
    CHECK(control(1, &other) == STATUS_SUCCESS && other.Data1 && other.Data1 != id.Data1);
    notify(0, 100);
    vmmThread600 = 100;
    CHECK(control(1, &value) == STATUS_SUCCESS && !memcmp(&value, &empty, sizeof(value)));
    vmmThread600 = 101;
    CHECK(control(1, &value) == STATUS_SUCCESS && !memcmp(&value, &other, sizeof(value)));
    notify(0, 101);
    nativeInterruptTime = 10000;
    CHECK(Wk600InterruptTime() == 10000);
    notify(1, 0);
    nativeInterruptTime = 410000;
    CHECK(Wk600InterruptTime() == 10000);
    notify(2, 0);
    nativeInterruptTime += 10000;
    CHECK(Wk600InterruptTime() == 20000);
    WkW600SetPlatform(NULL, NULL);
}

static PVOID NTAPI allocateLookaside600(POOL_TYPE type, SIZE_T bytes, ULONG tag, PVOID list)
{
    (void)list;
    return ExAllocatePoolWithTag(type, bytes, tag);
}

static void lookasideRaise600(void)
{
    NTSTATUS (NTAPI *init)(PVOID, PVOID, PVOID, ULONG, ULONG, SIZE_T, ULONG, USHORT) =
        form("ExInitializeLookasideListEx");
    ULONG list[64]; /* room for a whole lookaside list head */
    CHECK(Wk600LookupBase("ExRaiseStatus") == NULL);
    CHECK(init(list, NULL, NULL, 0, 1, 32, 0, 0) == STATUS_NOT_SUPPORTED);
    CHECK(init(list, (PVOID)allocateLookaside600, NULL, 0, 1, 32, 0, 0) == STATUS_SUCCESS);
    CHECK(lookasideType600 == WK_600_POOL_RAISE && lookasideAllocator600 == (PVOID)allocateLookaside600);
}

static void stack600(void)
{
    NTSTATUS (NTAPI *call)(WK_600_CALLOUT, PVOID, SIZE_T) = form("KeExpandKernelStackAndCallout");
    int calls = 0;
    WkW600SetPlatform(currentThread600, switchStack600);
    poolFails = 1;
    CHECK(call(noteCallout, &calls, 4096) == (NTSTATUS)0xc0000017L && calls == 0);
    poolFails = 0;
    CHECK(call(noteCallout, &calls, WK_600_MAX_EXPANSION + 1) == (NTSTATUS)0xc00000f1L && calls == 0);
    CHECK(call(readExpandedBounds, &calls, 16384) == STATUS_SUCCESS && calls == 1);
    {
        ULONG_PTR low, high;
        CHECK(!WkW600StackLimits(switchLow600, &low, &high));
    }
    calls = 0;
    irql = DISPATCH_LEVEL;
    CHECK(call(noteCallout, &calls, 16384) == (NTSTATUS)0xc00000f2L && calls == 0);
    CHECK(call(noteCallout, &calls, 40000) == (NTSTATUS)0xc00000f2L && calls == 0);
    CHECK(call(noteCallout, &calls, WK_600_MAX_EXPANSION + 1) == (NTSTATUS)0xc00000f1L && calls == 0);
    irql = DISPATCH_LEVEL + 1;
    CHECK(call(noteCallout, &calls, 0) == STATUS_INVALID_PARAMETER && calls == 0);
    irql = PASSIVE_LEVEL;
    {
        ULONG (NTAPI *within)(ULONG_PTR, SIZE_T) = form("IoWithinStackLimits");
        VOID (NTAPI *limits)(PULONG_PTR, PULONG_PTR) = Wk600LookupBase("IoGetStackLimits");
        ULONG_PTR low, high;
        limits(&low, &high);
        /* Align the host stack away from the page edge so the two calls
         * can sample the same page even with different-sized frames. */
        if ((ULONG_PTR)&calls < low + 1024 || (ULONG_PTR)&calls >= high - 1024) {
            volatile char *space = __builtin_alloca(2048);
            space[0] = 0;
            limits(&low, &high);
        }
        CHECK(within(high - 1, 1));
        CHECK(!within(low, 1) && !within(high - 1, 2));
        CHECK(!within(high, 1) && !within((ULONG_PTR)-5, 16));
    }
    WkW600SetPlatform(NULL, NULL);
}

/* The native resource is opaque to the supplement. Model only its
 * exclusive owner and the release operation NTKERN actually exposes. */
static BOOLEAN NTAPI legacyResourceExclusive(PERESOURCE resource)
{
    return resource->ActiveCount == 1 && resource->Owner == 4;
}

static VOID FASTCALL legacyResourceRelease(PERESOURCE resource)
{
    CHECK(legacyResourceExclusive(resource));
    resource->ActiveCount = 0;
    resource->Owner = 0;
}

static VOID NTAPI legacyResourceReleaseFor(PERESOURCE resource, ULONG_PTR owner)
{
    (void)resource;
    (void)owner;
    CHECK(!"NTKERN cannot release by owner pointer");
}

typedef struct {
    ULONG State;
    ULONG NtNumber;
    NTSTATUS Status;
    WK_600_PROCESSOR_NUMBER Processor;
} PROCESSOR_CHANGE98;
/* The layout kernel/wdm600p2.h asserts for WK_600_PROCESSOR_CHANGE. */
WK_STATIC_ASSERT(sizeof(PROCESSOR_CHANGE98) == 3 * sizeof(ULONG) + sizeof(WK_600_PROCESSOR_NUMBER));
WK_STATIC_ASSERT(offsetof(PROCESSOR_CHANGE98, NtNumber) == 4);
WK_STATIC_ASSERT(offsetof(PROCESSOR_CHANGE98, Status) == 8);
WK_STATIC_ASSERT(offsetof(PROCESSOR_CHANGE98, Processor) == 12);

static VOID NTAPI processorChange98(PVOID context, PROCESSOR_CHANGE98 *change,
                                    NTSTATUS *status)
{
    ULONG *calls = context;

    CHECK(change->State == *calls);
    ++*calls;
    CHECK(change->NtNumber == 0 && change->Processor.Number == 0);
    CHECK(change->Processor.Group == 0 && change->Processor.Reserved == 0);
    CHECK(change->Status == STATUS_SUCCESS && *status == STATUS_SUCCESS);
}

static void processorRegistration600(void)
{
    typedef VOID (NTAPI *NOTIFY)(PVOID, PROCESSOR_CHANGE98 *, NTSTATUS *);
    PVOID (NTAPI *reg)(NOTIFY, PVOID, ULONG) = form("KeRegisterProcessorChangeCallback");
    VOID (NTAPI *dereg)(PVOID) = form("KeDeregisterProcessorChangeCallback");
    ULONG calls = 0;
    unsigned freed = poolFrees;
    PVOID handle;

    CHECK(reg && dereg);
    if (!reg || !dereg) return;
    CHECK(Wk600LookupBase("KeQueryActiveProcessors") == NULL);
    handle = reg(processorChange98, &calls, 1); /* KE_PROCESSOR_CHANGE_ADD_EXISTING */
    CHECK(handle && calls == 2);
    if (!handle) return;
    dereg(handle);
    CHECK(calls == 2 && poolFrees == freed + 1 && lastPoolFree == handle);
}

static void resourceOwner600(void)
{
    WK_PROBE_SET_OWNER setOwner = form("ExSetResourceOwnerPointerEx");
    ERESOURCE resource = { 1, 4 };
    ULONG_PTR owner = (ULONG_PTR)&resource | 3;

    setOwner(&resource, (PVOID)(resource.Owner | 3), 1);
    CHECK(legacyResourceExclusive(&resource));
    CHECK(WkProbeResourceOwner(&resource, owner, setOwner, legacyResourceExclusive,
        legacyResourceRelease, legacyResourceReleaseFor, TRUE));
    CHECK(!resource.ActiveCount && !resource.Owner);
}

static void workItem(void);

static const WCHAR sSnprintf[] = { '_', 's', 'n', 'p', 'r', 'i', 'n', 't', 'f', 0 };

static BOOLEAN NTAPI nativeLevel(UCHAR major, UCHAR minor)
{
    return IoIsWdmVersionAvailable(major, minor);
}

static int start98(ULONG options, int registerLevel, int setAfter)
{
    static WK_W120_REGISTERED regs[3 + WKW120_THREAD_COUNT];
    UNICODE_STRING level, snprintfName;
    LEVEL staticLevel;
    LOOKUP_FN lookup;
    LEVEL looked;
    unsigned major, minor, directMismatches = 0, lookupMismatches = 0;
    slotLevel = (PVOID)nativeLevel;
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetNativeVersion(4, 10, 2222);
    WkW120Set9xFacts(0, 0, 0);
    WkW120SetOptions(setAfter ? 0 : options);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    WkW120Set9xFacts(10, 2222, 0);
    if (setAfter)
        WkW120SetOptions(options);          /* after the initialization: ignored */
    version600(0); /* No compatibility version before registration commits. */
    if (options == 2 && !setAfter) {
        workItem600();
        eject600();
        friendlyProperty600();
        interruptRoutes600();
        activityAndClock600();
        stack600();
        lookasideRaise600();
        processorRegistration600();
        resourceOwner600();
    } else {
        workItem();
    }
    staticLevel = (LEVEL)form("IoIsWdmVersionAvailable");
    lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
    RtlInitUnicodeString(&level, sLevel);
    /* Before any publication the lookup answers the system's level. */
    CHECK(lookup(&level) == slotLevel);
    RtlInitUnicodeString(&snprintfName, sSnprintf);
    CHECK(lookup(&snprintfName) == slotSnprintf);
    regs[0].Module = "ntoskrnl.exe";
    regs[0].Name = "CmRegisterCallback";
    regs[0].Address = form("CmRegisterCallback");
    regs[1].Module = "ntoskrnl.exe";
    regs[1].Name = "IoIsWdmVersionAvailable";
    regs[1].Address = (PVOID)staticLevel;
    regs[2].Module = "ntoskrnl.exe";
    regs[2].Name = "_snprintf";
    regs[2].Address = form("_snprintf");
    if (registerLevel >= 0) {
        int formatterOnly = !registerLevel && !options;
        if (formatterOnly) regs[1] = regs[2];
        mockThreadGroup(regs + 3);
        if (registerLevel && options && !setAfter) CHECK(prepareModelThread());
        threadReady = 1;
        WkW120SetRegisteredLevel(regs, registerLevel ? 3 + WKW120_THREAD_COUNT : formatterOnly ? 2 : 1,
            registerLevel && options && !setAfter ? (options == 2 && registerLevel == 1 ? 0x600 : 0x120) : 0);
        CHECK(lookup(&snprintfName) == (registerLevel || formatterOnly ? regs[2].Address : slotSnprintf));
    }
    version600(registerLevel > 0 && options && !setAfter ?
        (options == 2 && registerLevel == 1 ? 0x600 : 0x120) : 0);
    /* The native routine also wins over a snapshot with the old override. */
    looked = (LEVEL)lookup(&level);
    CHECK(looked == nativeLevel);
    for (major = 0; major <= 0xff; ++major) {
        for (minor = 0; minor <= 0xff; ++minor) {
            BOOLEAN native = nativeLevel((UCHAR)major, (UCHAR)minor);
            directMismatches += staticLevel((UCHAR)major, (UCHAR)minor) != native;
            if (looked)
                lookupMismatches += looked((UCHAR)major, (UCHAR)minor) != native;
        }
    }
    CHECK(directMismatches == 0);
    CHECK(lookupMismatches == 0);
    /* A refusal of record 0109 is never answered with a form of the
     * supplement's, even one in the registered snapshot: NULL where the
     * system has none (record 0083, section 4.3). */
    {
        static WK_W120_REGISTERED refusedRegs[1];
        extern const char *const WkW120Refused98[];
        const char *const *n;
        UNICODE_STRING refusedName;
        WCHAR wide[64];
        int count = 0, composite = 0;
        refusedRegs[0].Module = "ntoskrnl.exe";
        refusedRegs[0].Name = "IoWMIOpenBlock";
        refusedRegs[0].Address = form("CmRegisterCallback");
        WkW120SetRegisteredLevel(refusedRegs, 1, 0);
        for (n = WkW120Refused98; *n; ++n) {
            size_t i;
            for (i = 0; (*n)[i] && i < 63; ++i) wide[i] = (WCHAR)(*n)[i];
            wide[i] = 0;
            RtlInitUnicodeString(&refusedName, wide);
            CHECK(lookup(&refusedName) == NULL);
            /* The 6.00 composite over a refused base name (record 0109). */
            if (strcmp(*n, "ExEnterCriticalRegionAndAcquireSharedWaitForExclusive") == 0) ++composite;
            ++count;
        }
        /* The four reserved mappings are now published with the option. */
        CHECK(count == 18 && composite == 1);
    }
    return failures;
}

static void child(int (*run)(ULONG, int, int), ULONG options, int registerLevel, int setAfter)
{
    pid_t pid = fork();
    int status = 0;
    if (pid == 0) {
        failures = 0;
        run(options, registerLevel, setAfter);
        fflush(stdout);
        _exit(failures > 255 ? 255 : failures);
    }
    ++checks;
    if (pid < 0 || waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) {
        ++failures;
        printf("FAIL %s:%d: the start with options %lu, level %d, set after %d\n", __FILE__, __LINE__,
               (unsigned long)options, registerLevel, setAfter);
    }
}


/* The 2000 path: the stub's lookup given, the option as given, the 2000
 * set complete or not. */
static const WCHAR sIoVolume[] = {
    'I','o','V','o','l','u','m','e','D','e','v','i','c','e','T','o','D','o','s','N','a','m','e',0
};
static const WCHAR sRtlVolume[] = {
    'R','t','l','V','o','l','u','m','e','D','e','v','i','c','e','T','o','D','o','s','N','a','m','e',0
};
static int nativeVolume;
static NTSTATUS NTAPI volumeFixture(PVOID device, PUNICODE_STRING name)
{
    if (!device) return STATUS_INVALID_PARAMETER;
    name->Buffer = ExAllocatePoolWithTag(PagedPool, 3 * sizeof(WCHAR), 0);
    if (!name->Buffer) return STATUS_INSUFFICIENT_RESOURCES;
    name->Buffer[0] = 'C';
    name->Buffer[1] = ':';
    name->Buffer[2] = 0;
    name->Length = 2 * sizeof(WCHAR);
    name->MaximumLength = 3 * sizeof(WCHAR);
    return STATUS_SUCCESS;
}

static int start2000(ULONG options, int complete, int setAfter)
{
    UNICODE_STRING level, cm;
    LOOKUP_FN lookup;
    LEVEL looked;
    WkW120Complete2000 = (ULONG)complete;
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    WkW120SetOptions(setAfter ? 0 : options);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    if (setAfter)
        WkW120SetOptions(options);
    lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
    RtlInitUnicodeString(&level, sLevel);
    RtlInitUnicodeString(&cm, sCm);
    /* The level name is the supplement's on 2000 (the stub's override), its
     * answer the static one. */
    looked = (LEVEL)lookup(&level);
    CHECK(looked == (LEVEL)form("IoIsWdmVersionAvailable"));
    if (looked) {
        CHECK(looked(1, 0x20) == (options && complete && !setAfter));
        CHECK(looked(1, 0x11) == (options && complete && !setAfter));
        CHECK(looked(1, 0x10) == TRUE);
        CHECK(looked(1, 0) == TRUE);
        CHECK(looked(1, 0x21) == FALSE);
        CHECK(looked(2, 0) == FALSE);
        CHECK(looked(6, 0) == FALSE);
        CHECK(looked(6, 1) == FALSE);
    }
    /* An option name: answered only with the option in force for this load,
     * its target the approximation. */
    if ((options & 1) && !setAfter)
        CHECK(lookup(&cm) == form("CmRegisterCallback") && form("CmRegisterCallback") == approxForm("CmRegisterCallback"));
    else
        CHECK(lookup(&cm) == NULL);
    {
        typedef NTSTATUS (NTAPI *VOLUME)(PVOID, PUNICODE_STRING);
        UNICODE_STRING request, output = {0};
        VOLUME volume;
        RtlInitUnicodeString(&request, sIoVolume);
        CHECK(lookup(&request) == NULL);
        nativeVolume = 1;
        volume = (VOLUME)lookup(&request);
        CHECK(volume == volumeFixture);
        if (volume) {
            CHECK(volume(NULL, &output) == STATUS_INVALID_PARAMETER && output.Buffer == NULL);
            CHECK(volume((PVOID)1, &output) == STATUS_SUCCESS);
            CHECK(output.Length == 2 * sizeof(WCHAR) && output.Buffer && output.Buffer[1] == ':');
            ExFreePool(output.Buffer);
        }
        nativeVolume = 0;
    }
    return failures;
}

extern VOID NTAPI WkW120Set9xCsd(const unsigned short *);

/* Model the PELDR table and the snapshot that publishes those same addresses. */
static int version98Known(ULONG option, int complete, int me)
{
    static const char *const names[] = { "PsGetVersion", "RtlGetVersion", "RtlVerifyVersionInfo" };
    static WK_W120_REGISTERED published[3];
    static const unsigned short nativeCsd[] = { 'A', 0 };
    typedef BOOLEAN (NTAPI *PS)(PULONG, PULONG, PULONG, PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *GET)(WK_XP_VERSION *);
    typedef NTSTATUS (NTAPI *VERIFY)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    LOOKUP_FN lookup;
    WK_XP_VERSION_EX v, expected = {0};
    ULONG nativeMinor = me ? 90 : 10, nativeBuild = me ? 3000 : 2222;
    ULONG major, minor, build, level = complete ? (option == 2 ? 0x600 : 0x120) : 0;
    UNICODE_STRING csd, name;
    WCHAR wide[32];
    unsigned i, j;

    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(option);
    WkW120Set9xFacts(nativeMinor, nativeBuild, 0);
    WkW120Set9xCsd(nativeCsd);
    WkW120SetNativeVersion(4, nativeMinor, nativeBuild);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
    for (i = 0; i < 3; ++i) {
        published[i].Module = "ntoskrnl.exe";
        published[i].Name = names[i];
        published[i].Address = form(names[i]);
        CHECK(published[i].Address != NULL);
    }

    v.Basic.Size = sizeof(v);
    CHECK(((GET)published[1].Address)(&v.Basic) == STATUS_SUCCESS);
    CHECK(v.Basic.Major == 4 && v.Basic.Minor == nativeMinor && v.Basic.Build == nativeBuild);
    WkW120SetRegisteredLevel(published, 3, level);

    for (i = 0; i < 3; ++i) {
        for (j = 0; names[i][j]; ++j) wide[j] = (WCHAR)names[i][j];
        wide[j] = 0;
        RtlInitUnicodeString(&name, wide);
        CHECK(lookup(&name) == published[i].Address);
    }
    CHECK(((GET)published[1].Address)(&v.Basic) == STATUS_SUCCESS);
    CHECK(v.Basic.Major == (level == 0x600 ? 6U : level ? 5U : 4U));
    CHECK(v.Basic.Minor == (level ? 1U : nativeMinor));
    CHECK(v.Basic.Build == (level == 0x600 ? 7601U : level ? 2600U : nativeBuild));
    CHECK(v.Basic.Platform == (level ? 2U : 1U) && v.ServicePackMajor == (level == 0x600));
    if (option != 2)
        CHECK(v.Basic.Csd[0] == (level ? 0 : 'A'));
    CHECK(!((PS)published[0].Address)(&major, &minor, &build, &csd));
    CHECK(major == v.Basic.Major && minor == v.Basic.Minor && build == v.Basic.Build);
    if (level != 0x600)
        CHECK(!csd.Length && !csd.MaximumLength && !csd.Buffer);
    expected.Basic.Size = sizeof(expected);
    expected.Basic.Major = level == 0x600 ? 6 : level ? 5 : 4;
    expected.Basic.Platform = level ? 2 : 1;
    CHECK(((VERIFY)published[2].Address)(&expected, 0x02, 1ULL << 3) == STATUS_SUCCESS);
    CHECK(((VERIFY)published[2].Address)(&expected, 0x08, 1ULL << 9) == STATUS_SUCCESS);
    expected.Basic.Major++;
    CHECK(((VERIFY)published[2].Address)(&expected, 0x02, 1ULL << 3) != STATUS_SUCCESS);
    return failures;
}

static void option(void)
{
    systemMinor = 0x00;                     /* 98 FE and SE */
    child(start98, 0, 0, 0);                /* default formatter alone */
    child(start98, 0, 1, 0);                /* old snapshot with the option off */
    child(start98, 1, 1, 0);
    child(start98, 1, 0, 0);
    child(start98, 1, -1, 0);               /* registration failed */
    child(start98, 2, 1, 0);
    child(start98, 2, 0, 0);
    child(start98, 2, -1, 0);
    child(start98, 2, 2, 0);
    child(start98, 2, 1, 1);
    child(start98, 1, 1, 1);                /* option set after initialization */
    systemMinor = 0x05;                     /* Me */
    child(start98, 1, 1, 0);
    child(start98, 2, 1, 0);
    child(version98Known, 0, 0, 0);
    child(version98Known, 1, 0, 0);
    child(version98Known, 1, 1, 0);
    child(version98Known, 1, 0, 1);
    child(version98Known, 1, 1, 1);
    child(version98Known, 2, 0, 1);
    child(version98Known, 2, 1, 0);
    child(version98Known, 2, 1, 1);
    systemMinor = 0x10;                     /* 2000 */
    child(start2000, 0, 1, 0);
    child(start2000, 1, 1, 0);
    child(start2000, 1, 0, 0);
    child(start2000, 1, 1, 1);
    WkW120Complete2000 = 0;
    systemMinor = 0;
}

/* Each thunk's target by family (record 0042, section 4.3): on the 98
 * family a name the family lacks is the approximation, a name the family
 * has exactly (the verifier's) the portable form; on 2000 the verifier's
 * name is an option name and so the approximation, and a name of the 98
 * family alone keeps a target that is never bound there. */
static void targets(void)
{
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(1);
    biasReads = 0;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(biasReads == 1);                  /* the bias read once, with the option on 98 */
    CHECK(form("KeAcquireInterruptSpinLock") == approxForm("KeAcquireInterruptSpinLock"));
    CHECK(form("MmAddVerifierThunks") == portableForm("MmAddVerifierThunks"));
    CHECK(form("WmiTraceMessage") == portableForm("WmiTraceMessage"));
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    WkW120SetOptions(1);
    biasReads = 0;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(biasReads == 0);                  /* 2000 has the conversions of its own */
    CHECK(form("MmAddVerifierThunks") == approxForm("MmAddVerifierThunks"));
    CHECK(form("WmiTraceMessage") == approxForm("WmiTraceMessage"));
    CHECK(form("ZwDeleteValueKey") != NULL);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(0);
    biasReads = 0;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(biasReads == 0);                  /* no option: no bias read */
}

/* A name of the table that nothing implements: the initialization fails
 * and stays failed, and no address is stored for it. */
static void noImplementation(void)
{
    const char *kept = WkW120Table[0].Name;
    ULONG form0 = WkW120Table[0].Form;
    WkW120Table[0].Name = "WkW120NoSuchName";
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    WkW120Table[0].Form = form0 ? 0 : 1;
    WkW120State = 0;
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    WkW120Table[0].Name = kept;
    WkW120Table[0].Form = form0;
    WkW120State = 0;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

/* The depth as the 32-bit header lays it out (Next in the low 32 bits, then
 * Depth, then Sequence), which the host's own SLIST_HEADER does not. */
static USHORT depthOf(const SLIST_HEADER *head)
{
    USHORT depth;
    memcpy(&depth, (const unsigned char *)head + 4, sizeof(depth));
    return depth;
}

/* The system's Ex* S-list forms, over that same packed 32-bit header. The
 * supplement's Interlocked forms delegate to them, so both agree on one
 * header; the entries lie below 4 GB, so their pointers fit the low 32 bits. */
typedef struct { ULONG Next; USHORT Depth; USHORT Sequence; } PACKED_SLIST;

static PKSPIN_LOCK slistLockSeen;
PSLIST_ENTRY FASTCALL ExInterlockedPopEntrySList(PSLIST_HEADER head, PKSPIN_LOCK lock)
{
    PACKED_SLIST *h = (PACKED_SLIST *)head;
    slistLockSeen = lock;
    ULONG next = h->Next;
    if (!next)
        return NULL;
    h->Next = *(ULONG *)(uintptr_t)next;
    h->Depth = (USHORT)(h->Depth - 1);
    h->Sequence = (USHORT)(h->Sequence + 1);
    return (PSLIST_ENTRY)(uintptr_t)next;
}

PSLIST_ENTRY FASTCALL ExInterlockedPushEntrySList(PSLIST_HEADER head, PSLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    PACKED_SLIST *h = (PACKED_SLIST *)head;
    slistLockSeen = lock;
    PSLIST_ENTRY first = (PSLIST_ENTRY)(uintptr_t)h->Next;
    *(ULONG *)entry = h->Next;
    h->Next = (ULONG)(uintptr_t)entry;
    h->Depth = (USHORT)(h->Depth + 1);
    h->Sequence = (USHORT)(h->Sequence + 1);
    return first;
}

static void slist(void)
{
    typedef PSLIST_ENTRY (FASTCALL *POP)(PSLIST_HEADER);
    typedef PSLIST_ENTRY (FASTCALL *PUSH)(PSLIST_HEADER, PSLIST_ENTRY);
    SLIST_HEADER head;
    /* The packed word holds the Next pointer in 32 bits, so the entries lie
     * below 4 GB; MAP_32BIT asks for that where the host has it. */
    SLIST_ENTRY *entries = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
                                MAP_PRIVATE | MAP_ANONYMOUS
#ifdef MAP_32BIT
                                | MAP_32BIT
#endif
                                , -1, 0);
    SLIST_ENTRY *a, *b, *c;
    POP pop = (POP)form("InterlockedPopEntrySList");
    PUSH push = (PUSH)form("InterlockedPushEntrySList");
    if (entries == MAP_FAILED)
        entries = NULL;
    if (!entries
#if UINTPTR_MAX > UINT32_MAX
        || (uintptr_t)entries >= 0x100000000UL
#endif
        ) {
        if (entries) munmap(entries, 4096);
        CHECK(!"S-list entries below 4 GB");
        return;
    }
    a = entries;
    b = entries + 1;
    c = entries + 2;
    memset(&head, 0, sizeof(head));
    slistLockSeen = NULL;
    CHECK(pop(&head) == NULL);
    CHECK(slistLockSeen != NULL);   /* the supplement's lock given to the system */
    CHECK(push(&head, a) == NULL);
    CHECK(depthOf(&head) == 1);
    CHECK(push(&head, b) == a);
    CHECK(depthOf(&head) == 2);
    CHECK(pop(&head) == b);
    CHECK(depthOf(&head) == 1);
    CHECK(pop(&head) == a);
    CHECK(depthOf(&head) == 0);
    CHECK(pop(&head) == NULL);
    /* The supplement's names are the system's own, so a supplement push and a
     * system pop, and a system push and a supplement pop, meet on one header
     * with its depth and sequence kept together. */
    memset(&head, 0, sizeof(head));
    CHECK(push(&head, a) == NULL);
    CHECK(ExInterlockedPopEntrySList(&head, NULL) == a);
    CHECK(ExInterlockedPopEntrySList(&head, NULL) == NULL);
    CHECK(ExInterlockedPushEntrySList(&head, b, NULL) == NULL);
    CHECK(ExInterlockedPushEntrySList(&head, c, NULL) == b);
    CHECK(pop(&head) == c);
    CHECK(pop(&head) == b);
    CHECK(pop(&head) == NULL);
    CHECK(depthOf(&head) == 0);
    munmap(entries, 4096);
}

static int workRan;
static PDEVICE_OBJECT workRanDevice;
static PVOID workRanContext;
static VOID workRoutine(PDEVICE_OBJECT d, PVOID ctx)
{
    workRan = 1;
    workRanDevice = d;
    workRanContext = ctx;
}

static int workFreeRan;
static PDEVICE_OBJECT workFreeDevice;
static PIO_WORKITEM workFreeItem;
static VOID workFreeRoutine(PDEVICE_OBJECT d, PVOID ctx)
{
    (void)ctx;
    workFreeRan = 1;
    workFreeDevice = d;
    /* Free the work item before the wrapper reads anything of it again. */
    ((VOID (NTAPI *)(PIO_WORKITEM))form("IoFreeWorkItem"))(workFreeItem);
    CHECK(refs(d) == 1);
}

static void workItem(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef PIO_WORKITEM (NTAPI *ALLOC)(PDEVICE_OBJECT);
    typedef VOID (NTAPI *QUEUE)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
    typedef VOID (NTAPI *FREE)(PIO_WORKITEM);
    PIO_WORKITEM item;
    long beforeFree;
    typedef struct {
        WORK_QUEUE_ITEM Item;
        PIO_WORKITEM_ROUTINE Routine;
        PVOID Context;
        PDEVICE_OBJECT Device;
    } LEGACY_WORK;
    poolPoison = 1;                     /* the item's fields the code sets, read */
    irql = DISPATCH_LEVEL;
    poolFails = 1;
    CHECK(((ALLOC)form("IoAllocateWorkItem"))(device) == NULL && refs(device) == 0);
    poolFails = 0;
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 0);
    beforeFree = refs(device);
    ((FREE)form("IoFreeWorkItem"))(item);
    CHECK(refs(device) == beforeFree && lastPoolFree == item);
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 0);
    CHECK(((LEGACY_WORK *)item)->Item.WorkerRoutine != NULL &&
          ((LEGACY_WORK *)item)->Item.Parameter == item &&
          ((LEGACY_WORK *)item)->Device == device);
    workRan = 0;
    queuedCount = 0;
    ((QUEUE)form("IoQueueWorkItem"))(item, workRoutine, CriticalWorkQueue, (PVOID)0xaa);
    CHECK(refs(device) == 1 && queuedCount == 1);
    irql = PASSIVE_LEVEL;
    queued.WorkerRoutine(queued.Parameter);
    CHECK(workRan && workRanDevice == device && workRanContext == (PVOID)0xaa && refs(device) == 0);
    ((FREE)form("IoFreeWorkItem"))(item);
    CHECK(refs(device) == 0);
    /* A routine may free its own work item: the wrapper must release the
     * queued reference with the device it saved, reading nothing of the work
     * item after the call. */
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 0);
    workFreeItem = item;
    workFreeRan = 0;
    workFreeDevice = NULL;
    ((QUEUE)form("IoQueueWorkItem"))(item, workFreeRoutine, CriticalWorkQueue, NULL);
    CHECK(refs(device) == 1);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(workFreeRan && workFreeDevice == device && refs(device) == 0);
    poolPoison = 0;
    /* 1.20 holds at queue time, even if the item frees itself from its
     * callback (record 0083, section 3.3). */
    {
        COUNTED_DRIVER driver = { 0 };
        int before, refusal;
        unsigned freed;
        driver.Driver.Type = IO_TYPE_DRIVER;
        driver.Driver.DriverInit = (PVOID)0x1200;
        device->Type = IO_TYPE_DEVICE;
        device->DriverObject = &driver.Driver;
        imageReset(device);
        item = ((ALLOC)form("IoAllocateWorkItem"))(device);
        ((QUEUE)form("IoQueueWorkItem"))(item, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        queued.WorkerRoutine(queued.Parameter);
        CHECK(imageCallbacks == 1 && !imageBinds && !imageHolds && !imageReleases && !refs(device));
        ((FREE)form("IoFreeWorkItem"))(item);

        bindImageHold();
        imageReset(device);
        item = ((ALLOC)form("IoAllocateWorkItem"))(device);
        CHECK(item && imageBinds == 1 && heldImage == (PVOID)0x1200 && !imageHolds && !refs(device));
        workFreeItem = item;
        ((QUEUE)form("IoQueueWorkItem"))(item, workFreeRoutine, CriticalWorkQueue, NULL);
        CHECK(imageHolds == 1 && !imageReleases && refs(device) == 1);
        imageBase = 0;
        workFreeRan = 0;
        queued.WorkerRoutine(queued.Parameter);
        CHECK(workFreeRan && lastPoolFree == item && imageReleases == 1 &&
              imageRefsAtRelease == 0 && imageFrees == 1);

        imageReset(device);
        for (refusal = -2; refusal <= -1; ++refusal) {
            imageBindAnswer = refusal;
            CHECK(!((ALLOC)form("IoAllocateWorkItem"))(device) && !refs(device));
        }
        imageBindAnswer = 0;
        irql = DISPATCH_LEVEL;
        item = ((ALLOC)form("IoAllocateWorkItem"))(device);
        CHECK(item && !imagePassive);
        before = queuedCount;
        imageRefuseHold = 1;
        ((QUEUE)form("IoQueueWorkItem"))(item, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        imageRefuseHold = 0;
        ((QUEUE)form("IoQueueWorkItem"))(item, imageWork, CriticalWorkQueue, (PVOID)0x5a);
        CHECK(queuedCount == before && !refs(device) && imageHoldAttempts == 1 && !imageHolds);
        freed = poolFrees;
        ((FREE)form("IoFreeWorkItem"))(item);
        CHECK(poolFrees == freed + 1 && lastPoolFree == item);
        irql = PASSIVE_LEVEL;
        unbindImageHold();
        device->Type = 0;
        device->DriverObject = NULL;
    }
    freeDevice(device);
}

static void freePoolTag(void)
{
    typedef VOID (NTAPI *FREE)(PVOID, ULONG);
    FREE freeTag = (FREE)form("ExFreePoolWithTag");
    PVOID block = ExAllocatePoolWithTag(NonPagedPool, 64, 0x41414141);
    unsigned before = poolFrees;
    freeTag(block, 0x42424242);
    CHECK(poolFrees == before + 1 && lastPoolFree == block);
}

static PHYSICAL_ADDRESS physicalAddress(WK_U64 address)
{
    PHYSICAL_ADDRESS result;
    result.QuadPart = (LONGLONG)address;
    return result;
}

static unsigned criticalDepth, aggregateCalls, powerCounts[4], lastPowerFlags;
static KIRQL criticalOld;

static VOID WKW120_STDCALL enterFe(VOID)
{
    if (criticalDepth++ == 0) {
        criticalOld = irql;
        irql = APC_LEVEL;
    }
}

static VOID WKW120_STDCALL leaveFe(VOID)
{
    CHECK(criticalDepth > 0);
    if (--criticalDepth == 0)
        irql = criticalOld;
}

static VOID WKW120_STDCALL unlockFe(unsigned processPending)
{
    CHECK(processPending == 1);
    leaveFe();
}

static VOID WKW120_STDCALL updateFe(unsigned flags, unsigned previous)
{
    unsigned i;
    CHECK(criticalDepth && irql == APC_LEVEL && (previous & 0x80000000u));
    ++aggregateCalls;
    lastPowerFlags = flags;
    if (!(flags & 0x80000000u)) return;
    for (i = 0; i < 4; ++i) {
        unsigned bit = 1u << i;
        if ((flags ^ previous) & bit)
            powerCounts[i] += (flags & bit) ? 1 : -1;
    }
}

static void platform98(void)
{
    VOID (NTAPI *enter)(VOID) = form("KeEnterCriticalRegion");
    VOID (NTAPI *leave)(VOID) = form("KeLeaveCriticalRegion");
    PVOID (NTAPI *reg)(PVOID, ULONG) = form("PoRegisterSystemState");
    VOID (NTAPI *unreg)(PVOID) = form("PoUnregisterSystemState");
    PVOID a, b;
    PULONG callerState = calloc(1, sizeof(*callerState));
    unsigned frees = poolFrees;
    irql = PASSIVE_LEVEL;
    CHECK(enter && leave && reg && unreg);
    if (!enter || !leave || !reg || !unreg) return;
    enter();
    enter();
    CHECK(criticalDepth == 2 && irql == APC_LEVEL);
    leave();
    CHECK(criticalDepth == 1 && irql == APC_LEVEL);
    leave();
    CHECK(!criticalDepth && irql == PASSIVE_LEVEL);

    failPoolCall = 1;
    CHECK(!reg(NULL, 0x80000001u) && !aggregateCalls);
    xpTerminalArmed = 1;
    if (setjmp(xpTerminal) == 0) {
        reg(NULL, 0x10);
        CHECK(0);
    } else {
        CHECK(xpStopCode == 0xa0 && xpStopParameters[0] == 2 && xpStopParameters[1] == 0x20078);
        CHECK(!aggregateCalls);
    }
    xpTerminalArmed = 0;
    powerCounts[0] = 1; /* a thread request is already registered */
    a = reg(NULL, 0x80000001u);
    b = reg(NULL, 0x80000002u);
    CHECK(a && b && a != b && aggregateCalls == 2);
    CHECK(powerCounts[0] == 2 && powerCounts[1] == 1);
    CHECK(reg(a, 4) == a && lastPowerFlags == 4 && powerCounts[0] == 2);
    CHECK(reg(a, 0x80000002u) == a && powerCounts[0] == 1 && powerCounts[1] == 2);
    unreg(a);
    CHECK(lastPowerFlags == 0x80000000u && poolFrees == frees + 1 && powerCounts[1] == 1);
    unreg(b);
    CHECK(poolFrees == frees + 2 && powerCounts[0] == 1 && powerCounts[1] == 0);
    CHECK(!criticalDepth && irql == PASSIVE_LEVEL && aggregateCalls == 6);
    CHECK(callerState != NULL);
    if (!callerState) return;
    CHECK(reg(callerState, 0x80000002u) == callerState && powerCounts[1] == 1);
    CHECK(reg(callerState, 1) == callerState && lastPowerFlags == 1 &&
          *callerState == 0x80000002u && powerCounts[1] == 1);
    unreg(callerState);
    CHECK(*callerState == 0x80000000u && powerCounts[1] == 0 && poolFrees == frees + 2);
    free(callerState);
    unreg(NULL);
    CHECK(aggregateCalls == 9 && poolFrees == frees + 2);
}

BOOLEAN WkW120ZeroOwnedMdl(PMDL mdl);

static void mdlPages(void)
{
    typedef PMDL (NTAPI *ALLOC)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, SIZE_T);
    typedef VOID (NTAPI *FREE)(PMDL);
    ALLOC alloc = (ALLOC)form("MmAllocatePagesForMdl");
    FREE release = (FREE)form("MmFreePagesFromMdl");
    const unsigned largeFrames = 0x10000u / sizeof(PFN_NUMBER) + 2;
    PHYSICAL_ADDRESS low = physicalAddress(0x3123), high = physicalAddress(0x3976);
    PHYSICAL_ADDRESS zero = physicalAddress(0);
    unsigned before;
    PMDL mdl;

    irql = DISPATCH_LEVEL;
    CHECK(!alloc(low, high, zero, PAGE_SIZE) && pageCalls == 0);
    irql = APC_LEVEL;
    CHECK(!alloc(low, high, zero, 0));
    CHECK(!alloc(low, high, physicalAddress(1), PAGE_SIZE));
    CHECK(!alloc(physicalAddress(0x4000), high, zero, PAGE_SIZE));
    CHECK(!alloc(physicalAddress(WK_U64C(0x100000000)), physicalAddress(~(WK_U64)0), zero, PAGE_SIZE));
    CHECK(pageCalls == 0 && pagesHeld == 0);
    before = poolFrees;
    failPoolCall = 1;
    CHECK(!alloc(low, high, zero, PAGE_SIZE));
    CHECK(poolFrees == before + 1 && pageCalls == 0);
    failPoolCall = 2;
    CHECK(!alloc(low, high, zero, PAGE_SIZE));
    CHECK(poolFrees == before + 2 && pageCalls == 0);
    CHECK(!alloc(low, high, zero, PAGE_SIZE));
    CHECK(poolFrees == before + 4 && pagesHeld == 0 && pageCalls == 1);

    nextFrame = 0;
    finalFrame = 3;
    mdl = alloc(low, high, zero, PAGE_SIZE + 1);
    CHECK(mdl && pageFirst == 3 && pageLast == 3 && pagesHeld == 1);
    if (mdl) {
        CHECK(mdl->Size == sizeof(MDL) + sizeof(PFN_NUMBER) && mdl->ByteCount == PAGE_SIZE);
        CHECK(!mdl->Next && !mdl->StartVa && !mdl->MappedSystemVa && !mdl->ByteOffset);
        CHECK(mdl->MdlFlags == MDL_PAGES_LOCKED && ((PFN_NUMBER *)(mdl + 1))[0] == 3);
        release(mdl);
        CHECK(pageFrees == 1 && pagesHeld == 0 && !(mdl->MdlFlags & MDL_PAGES_LOCKED));
        CHECK(((PFN_NUMBER *)(mdl + 1))[0] == (PFN_NUMBER)-1);
        release(mdl);
        CHECK(pageFrees == 1);
        ExFreePool(mdl);
    }

    nextFrame = 0;
    finalFrame = 7;
    mdl = alloc(low, high, physicalAddress(0x4000), PAGE_SIZE + 1);
    CHECK(mdl && pageFirst == 7 && pageLast == 7 && pagesHeld == 2);
    if (mdl) {
        CHECK(mdl->ByteCount == 2 * PAGE_SIZE && mdl->Size == sizeof(MDL) + 2 * sizeof(PFN_NUMBER));
        CHECK(((PFN_NUMBER *)(mdl + 1))[0] == 3 && ((PFN_NUMBER *)(mdl + 1))[1] == 7);
        release(mdl);
        ExFreePool(mdl);
    }
    CHECK(pagesHeld == 0);

    before = pageFrees;
    for (badFrame = -1; badFrame <= 1; badFrame += 2) {
        nextFrame = finalFrame = 3;
        mdl = alloc(low, high, zero, PAGE_SIZE);
        CHECK(!mdl && pagesHeld == 0);
        if (mdl) {
            release(mdl);
            ExFreePool(mdl);
        }
    }
    CHECK(pageFrees == before + 2);
    badFrame = 0;
    nextFrame = 1;
    finalFrame = largeFrames;
    mdl = alloc(zero, physicalAddress(~(WK_U64)0), zero, ~(SIZE_T)0);
    CHECK(mdl && pageFirst == 0 && pageLast == 0xfffff && pagesHeld == largeFrames);
    if (mdl) {
        CHECK(mdl->Size == (CSHORT)(sizeof(MDL) + largeFrames * sizeof(PFN_NUMBER)));
        CHECK(mdl->ByteCount == largeFrames * PAGE_SIZE);
        CHECK(((PFN_NUMBER *)(mdl + 1))[largeFrames - 1] == largeFrames);
        release(mdl);
        ExFreePool(mdl);
    }
    CHECK(pageFrees == before + 2 + largeFrames && pagesHeld == 0);

    /* MmAllocatePagesForMdlEx's zeroing (WkW120ZeroOwnedMdl): all pages or
     * none, and only for an MDL this supplement allocated. */
    linearPages = mmap(NULL, 2 * PAGE_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    CHECK(linearPages != MAP_FAILED);
    if (linearPages != MAP_FAILED) {
        MDL foreign = { 0 };
        unsigned i, set;
        CHECK(!WkW120ZeroOwnedMdl(&foreign));
        for (linearMissing = 0; linearMissing <= 2; linearMissing += 2) {
            linearNext = 0;
            nextFrame = 1;
            finalFrame = 2;
            memset(linearPages, 0xa5, 2 * PAGE_SIZE);
            mdl = alloc(zero, physicalAddress(~(WK_U64)0), zero, 2 * PAGE_SIZE);
            CHECK(mdl && mdl->ByteCount == 2 * PAGE_SIZE);
            if (!mdl) continue;
            CHECK(WkW120ZeroOwnedMdl(mdl) == (linearMissing == 0));
            for (i = set = 0; i < 2 * PAGE_SIZE; ++i) set += linearPages[i] != 0;
            CHECK(set == (linearMissing ? 2 * PAGE_SIZE : 0));
            release(mdl);
            CHECK(!WkW120ZeroOwnedMdl(mdl));
            ExFreePool(mdl);
        }
        munmap(linearPages, 2 * PAGE_SIZE);
    }
    linearPages = NULL;
    linearMissing = linearNext = 0;
    CHECK(pagesHeld == 0);
    irql = PASSIVE_LEVEL;
}

static int innerCalls, innerHeld;
static PVOID innerContext;
static NTSTATUS NTAPI inner(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    ++innerCalls;
    innerContext = context;
    innerHeld = imagesHeld;
    return STATUS_SUCCESS;
}

static void completionContext(void)
{
    DEVICE_OBJECT *device = makeDevice();
    IRP *irp = calloc(1, IoSizeOfIrp(2));
    PIO_STACK_LOCATION next;
    typedef NTSTATUS (NTAPI *SET)(PDEVICE_OBJECT, PIRP, PIO_COMPLETION_ROUTINE, PVOID, BOOLEAN, BOOLEAN, BOOLEAN);
    irp->StackCount = 2;
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)((char *)irp + IoSizeOfIrp(2) - sizeof(IO_STACK_LOCATION));
    irp->CurrentLocation = 2;
    innerCalls = 0;
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x33, TRUE, TRUE, TRUE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    CHECK(next->CompletionRoutine != NULL && next->Context != NULL);
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 1 && innerContext == (PVOID)0x33 && refs(device) == 0);
    /* Asked for success only, the IRP failing: the routine is not run, the
     * context and the reference still go, the pending mark carried up. */
    innerCalls = 0;
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x34, TRUE, FALSE, FALSE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    CHECK((next->Control & (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL)) ==
          (SL_INVOKE_ON_SUCCESS | SL_INVOKE_ON_ERROR | SL_INVOKE_ON_CANCEL));
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    irp->PendingReturned = TRUE;
    irp->CurrentLocation = 2;
    IoGetCurrentIrpStackLocation(irp)->Control = 0;
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 0 && refs(device) == 0);
    CHECK(IoGetCurrentIrpStackLocation(irp)->Control & SL_PENDING_RETURNED);
    /* A canceled, failed IRP with OnCancel asked: the routine still runs. */
    innerCalls = 0;
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x35, FALSE, FALSE, TRUE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    irp->Cancel = TRUE;
    irp->PendingReturned = FALSE;
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 1 && innerContext == (PVOID)0x35 && refs(device) == 0);
    /* A canceled, failed IRP with OnError asked and OnCancel not: the error
     * flag still selects the routine. */
    innerCalls = 0;
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x37, FALSE, TRUE, FALSE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    irp->Cancel = TRUE;
    irp->PendingReturned = FALSE;
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 1 && innerContext == (PVOID)0x37 && refs(device) == 0);
    /* No caller stack location left: a skipped routine must not mark it. */
    innerCalls = 0;
    irp->Cancel = FALSE;
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    irp->PendingReturned = TRUE;
    irp->CurrentLocation = 3;            /* beyond StackCount 2 */
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x36, TRUE, FALSE, FALSE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    IoGetCurrentIrpStackLocation(irp)->Control = 0;
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 0 && refs(device) == 0);
    CHECK((IoGetCurrentIrpStackLocation(irp)->Control & SL_PENDING_RETURNED) == 0);
    /* Completion drops the object reference after the callback, then
     * defers any loader frees to one static item (record 0083, section 3.3). */
    {
        COUNTED_DRIVER driver = { 0 };
        SET set = (SET)form("IoSetCompletionRoutineEx");
        unsigned i, requests;
        const int errors[] = { -1, -2, 0 };
        driver.Driver.Type = IO_TYPE_DRIVER;
        driver.Driver.DriverInit = (PVOID)0x2c00;
        device->Type = IO_TYPE_DEVICE;
        device->DriverObject = &driver.Driver;
        bindImageHold();
        imageReset(device);
        innerCalls = 0;
        irp->Cancel = FALSE;
        irp->IoStatus.Status = STATUS_SUCCESS;
        irp->PendingReturned = FALSE;
        irp->CurrentLocation = 2;
        next = IoGetNextIrpStackLocation(irp);
        batchWork = 1;
        workHead = workTail = 0;
        for (i = 0; i != 2; ++i) {
            imageBase = 1;    /* a new base can arrive with a prior free owed */
            irql = i ? DISPATCH_LEVEL : PASSIVE_LEVEL;
            CHECK(set(device, irp, inner, (PVOID)0x38, TRUE, TRUE, TRUE) == STATUS_SUCCESS);
            CHECK(imageBinds == (int)i + 1 && imagePassive == !i &&
                  imagesHeld == 1 && heldImage == (PVOID)0x2c00 && refs(device) == 1);
            imageBase = 0;
            requests = poolRequests;
            CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
            CHECK(innerCalls == (int)i + 1 && innerHeld == 1 && imageRefsAtRelease == 0 &&
                  imageReleases == (int)i + 1 && imageOwed == (int)i + 1);
            CHECK(!imageFrees && poolRequests == requests && workTail == 1 && !workHead);
        }
        irql = PASSIVE_LEVEL;
        runNextWork();
        CHECK(imageFrees == 2 && imageDrains == 1 && workHead == workTail);
        imageBase = 1;
        CHECK(set(device, irp, inner, (PVOID)0x38, TRUE, TRUE, TRUE) == STATUS_SUCCESS);
        imageBase = 0;
        CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
        CHECK(workTail == 2 && pendingWork[0].Item == pendingWork[1].Item && imageFrees == 2);
        runNextWork();
        CHECK(imageFrees == 3 && imageDrains == 2);
        batchWork = 0;

        imageBase = 1;
        imageRefuseHold = 1;
        next->CompletionRoutine = NULL;
        next->Context = NULL;
        next->Control = 0;
        for (i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i) {
            imageBindAnswer = errors[i];
            CHECK(set(device, irp, inner, NULL, TRUE, TRUE, TRUE) == STATUS_INSUFFICIENT_RESOURCES);
            CHECK(!next->CompletionRoutine && !next->Context && !next->Control);
            CHECK(!refs(device) && imageHolds == 3 && imageReleases == 3);
        }
        CHECK(imageHoldAttempts == 4);
        unbindImageHold();
        device->Type = 0;
        device->DriverObject = NULL;
    }
    free(irp);
    freeDevice(device);
}

static void attachAndAssociate(void)
{
    typedef NTSTATUS (NTAPI *ATTACH)(PDEVICE_OBJECT, PDEVICE_OBJECT, PDEVICE_OBJECT *);
    typedef PIRP (NTAPI *ASSOCIATE)(PIRP, CCHAR);
    ATTACH attach = form("IoAttachDeviceToDeviceStackSafe");
    ASSOCIATE associate = form("IoMakeAssociatedIrp");
    DEVICE_OBJECT base = {0}, top = {0}, filter = {0};
    PDEVICE_OBJECT lower = NULL;
    ULONG topExtension[4] = {0}, baseExtension[4] = {0};
    IRP master = {0};
    PIRP child, sibling;
    ULONG i;

    for (i = 0; i < WkW120Count; ++i) {
        const char *name = WkW120Table[i].Name;
        CHECK(strcmp(name, "ZwYieldExecution") != 0);
        CHECK(strcmp(name, "KeRegisterBugCheckReasonCallback") != 0);
        CHECK(strcmp(name, "KeDeregisterBugCheckReasonCallback") != 0);
        CHECK(strcmp(name, "StreamClassFilterReenumerateStreams") != 0);
    }

    if (attach) {
        base.AttachedDevice = &top;
        base.DeviceObjectExtension = baseExtension;
        top.DeviceObjectExtension = topExtension;
        top.Flags = DO_DEVICE_INITIALIZING;
        top.StackSize = 4;
        top.AlignmentRequirement = 15;
        top.SectorSize = 4096;
        lower = &base;
        CHECK(attach(&filter, &base, &lower) == STATUS_NO_SUCH_DEVICE);
        CHECK(!lower && !top.AttachedDevice && !filter.StackSize);
        CHECK(attachInterruptFlags == 0x200);
        top.Flags = 0;
        topExtension[3] = 0x02;
        lower = &base;
        CHECK(attach(&filter, &base, &lower) == STATUS_NO_SUCH_DEVICE);
        CHECK(!lower && !top.AttachedDevice && !filter.StackSize &&
            attachInterruptFlags == 0x200);
        top.DeviceObjectExtension = NULL;
        lower = &base;
        CHECK(attach(&filter, &base, &lower) == STATUS_NO_SUCH_DEVICE && !lower);
        top.AttachedDevice = NULL;
        top.DeviceObjectExtension = topExtension;
        topExtension[3] = 0x1d; /* only the native delete bit is established */
        dispatchLower = &top;
        dispatchFilter = &filter;
        dispatchLink = &lower;
        CHECK(attach(&filter, &base, &lower) == STATUS_SUCCESS);
        CHECK(!dispatchLower && base.AttachedDevice == &top && top.AttachedDevice == &filter && lower == &top);
        CHECK(filter.StackSize == 5 && filter.AlignmentRequirement == 15 && filter.SectorSize == 4096);
        CHECK(attachInterruptFlags == 0x200);

        base.AttachedDevice = NULL;
        lower = NULL;
        attachInterruptFlags = 0;
        CHECK(attach(&filter, &base, &lower) == STATUS_SUCCESS);
        CHECK(base.AttachedDevice == &filter && lower == &base && !attachInterruptFlags);
        attachInterruptFlags = 0x200;
    }

    if (associate) {
        master.Tail.Overlay.Thread = &master;
        master.AssociatedIrp.IrpCount = 2;
        associatedAllocationFails = 1;
        CHECK(associate(&master, 3) == NULL && master.AssociatedIrp.IrpCount == 2);
        associatedAllocationFails = 0;
        child = associate(&master, 3);
        sibling = associate(&master, 1);
        CHECK(child && sibling && child != sibling);
        if (child && sibling) {
            CHECK(child->StackCount == 3 && sibling->StackCount == 1);
            CHECK((child->Flags & IRP_ASSOCIATED_IRP) && (sibling->Flags & IRP_ASSOCIATED_IRP));
            CHECK(child->AssociatedIrp.MasterIrp == &master && sibling->AssociatedIrp.MasterIrp == &master);
            CHECK(child->Tail.Overlay.Thread == &master && sibling->Tail.Overlay.Thread == &master);
            CHECK(master.AssociatedIrp.IrpCount == 2);
        }
        free(child);
        free(sibling);
    }
}

static void busyQueue(void)
{
    KDEVICE_QUEUE queue;
    KDEVICE_QUEUE_ENTRY entry;
    typedef PKDEVICE_QUEUE_ENTRY (NTAPI *REMOVE)(PKDEVICE_QUEUE, ULONG);
    REMOVE remove = (REMOVE)form("KeRemoveByKeyDeviceQueueIfBusy");
    memset(&queue, 0, sizeof(queue));
    memset(&entry, 0, sizeof(entry));
    queue.Busy = FALSE;
    CHECK(remove(&queue, 5) == NULL);
    /* A busy queue with one entry: the entry is taken out and its inserted
     * mark cleared (kernel/devqueue.c, the packet start group of record 0041,
     * section 4.4). */
    queue.Busy = TRUE;
    queue.DeviceListHead.Flink = queue.DeviceListHead.Blink = &entry.DeviceListEntry;
    entry.DeviceListEntry.Flink = entry.DeviceListEntry.Blink = &queue.DeviceListHead;
    entry.Inserted = TRUE;
    CHECK(remove(&queue, 7) == &entry);
    CHECK(entry.Inserted == FALSE && queue.DeviceListHead.Flink == &queue.DeviceListHead);
}

/* IoSetStartIoAttributes on a device of the bound IoCreateDevice, pool
 * failing after the create: the record taken at the create keeps the
 * deferred attribute for the starts. With no pool at the create, the create
 * fails and creates nothing. */
static int startIoRuns, startIoDepth, startIoDeepest;
static IRP startIrps[3];
static VOID NTAPI startIoNext(PDEVICE_OBJECT device, PIRP irp)
{
    typedef VOID (NTAPI *NEXT)(PDEVICE_OBJECT, BOOLEAN);
    typedef VOID (NTAPI *START)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
    (void)irp;
    ++startIoRuns;
    if (++startIoDepth > startIoDeepest) startIoDeepest = startIoDepth;
    if (startIoRuns == 1) {             /* two more queued behind the first */
        ((START)form("IoStartPacket"))(device, &startIrps[1], NULL, NULL);
        ((START)form("IoStartPacket"))(device, &startIrps[2], NULL, NULL);
    }
    if (startIoRuns < 5) ((NEXT)form("IoStartNextPacket"))(device, FALSE);
    --startIoDepth;
}

static int createdDevices;
static PDEVICE_OBJECT shutdownDevice;
static NTSTATUS shutdownCreateStatus = STATUS_SUCCESS, shutdownRegisterStatus = STATUS_SUCCESS;
static int shutdownCompletions;
NTSTATUS KeWaitForMultipleObjects(ULONG count, PVOID *objects, WAIT_TYPE type, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER time, PKWAIT_BLOCK blocks)
{
    (void)count; (void)objects; (void)type; (void)reason;
    (void)mode; (void)alertable; (void)time; (void)blocks;
    CHECK(0); /* The fixture's registered thread already ended. */
    return STATUS_SUCCESS;
}
VOID FASTCALL IofCompleteRequest(PIRP irp, KPRIORITY boost)
{
    CHECK(irp->IoStatus.Status == STATUS_SUCCESS && boost == IO_NO_INCREMENT);
    ++shutdownCompletions;
}
NTSTATUS IoRegisterShutdownNotification(PDEVICE_OBJECT device)
{
    shutdownDevice = device;
    return shutdownRegisterStatus;
}
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    (void)extension; (void)name; (void)type; (void)characteristics; (void)exclusive;
    if (!NT_SUCCESS(shutdownCreateStatus)) return shutdownCreateStatus;
    *device = makeDevice();
    (*device)->DriverObject = driver;
    ++createdDevices;
    return STATUS_SUCCESS;
}

/* The 98-family IoDeleteDevice form (record 0083, section 3.3): without
 * the guard it is the plain delete; with it the guard sees the device's
 * driver before the native delete, a device without a driver is deleted
 * unguarded, and the 98-family lookup answers the form only while the
 * guard is bound. */
static VOID NTAPI testDeleteGuard(PDRIVER_OBJECT driver)
{
    ++guardCalls;
    guardedDriver = driver;
}

static void deleteGuard98(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    LOOKUP lookup;
    static WCHAR deleteName[] = { 'I','o','D','e','l','e','t','e','D','e','v','i','c','e',0 };
    UNICODE_STRING name;
    DRIVER_OBJECT driver;
    PDEVICE_OBJECT device = makeDevice();
    memset(&driver, 0, sizeof(driver));
    device->DriverObject = &driver;
    RtlInitUnicodeString(&name, deleteName);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetNativeVersion(4, 10, 2222);
    WkW120SetOptions(1);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    nativeDeletes = guardCalls = 0;
    W120_IoDeleteDevice98(device);
    CHECK(nativeDeletes == 1 && nativeDeleted == device && !guardCalls);
    CHECK(lookup(&name) != (PVOID)W120_IoDeleteDevice98);
    WkW120SetDeleteGuard((PVOID)testDeleteGuard);
    W120_IoDeleteDevice98(device);
    CHECK(nativeDeletes == 2 && guardCalls == 1 && guardedAtDelete == 1 && guardedDriver == &driver);
    CHECK(lookup(&name) == (PVOID)W120_IoDeleteDevice98);
    device->DriverObject = NULL;
    W120_IoDeleteDevice98(device);
    CHECK(nativeDeletes == 3 && guardCalls == 1);
    WkW120SetDeleteGuard(NULL);
    CHECK(lookup(&name) != (PVOID)W120_IoDeleteDevice98);
    /* The default level: no guard is given, the lookup is the system's. */
    WkW120State = 0;
    WkW120SetOptions(0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    CHECK(lookup(&name) != (PVOID)W120_IoDeleteDevice98);
    WkW120State = 0;
    freeDevice(device);
}

static void shutdownRegistration(void)
{
    extern NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT, PUNICODE_STRING);
    NTSTATUS (NTAPI *request)(PVOID *) = W120_PoRequestShutdownEvent;
    DRIVER_OBJECT driver = {0};
    IRP irp = {0};
    PVOID event = (PVOID)1;
    USHORT savedMinor = systemMinor;

    systemMinor = 5;
    CHECK(DriverEntry(&driver, NULL) == STATUS_SUCCESS && shutdownDevice == NULL);
    CHECK(request(&event) == STATUS_NOT_SUPPORTED && event == NULL);
    systemMinor = 0x10;
    shutdownCreateStatus = STATUS_INSUFFICIENT_RESOURCES;
    CHECK(DriverEntry(&driver, NULL) == STATUS_SUCCESS && !shutdownDevice);
    CHECK(request(NULL) == STATUS_NOT_SUPPORTED && !driver.MajorFunction[IRP_MJ_SHUTDOWN]);
    shutdownCreateStatus = STATUS_SUCCESS;
    shutdownRegisterStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&driver, NULL) == STATUS_SUCCESS);
    CHECK(driver.MajorFunction[IRP_MJ_SHUTDOWN] == NULL);
    freeDevice(shutdownDevice);
    CHECK(request(NULL) == STATUS_NOT_SUPPORTED);
    shutdownRegisterStatus = STATUS_SUCCESS;
    CHECK(DriverEntry(&driver, NULL) == STATUS_SUCCESS);
    CHECK(initializedEventType == NotificationEvent && initializedEventState == FALSE);
    kmdfThread = (PKTHREAD)&shutdownThread[1];
    poolFails = 1;
    CHECK(request(&event) == STATUS_NO_MEMORY && event == NULL);
    poolFails = 0;
    irql = DISPATCH_LEVEL;
    CHECK(request(&event) == STATUS_INVALID_DEVICE_STATE && event == NULL);
    irql = PASSIVE_LEVEL;
    CHECK(request(NULL) == STATUS_SUCCESS);
    CHECK(request(&event) == STATUS_SUCCESS && event != NULL);
    CHECK(shutdownThread[0] == 2 && ((PKEVENT)event)->Header.SignalState == 0);
    CHECK(driver.MajorFunction[IRP_MJ_SHUTDOWN](shutdownDevice, &irp) == STATUS_SUCCESS);
    CHECK(shutdownThread[0] == 0 && ((PKEVENT)event)->Header.SignalState == 1);
    CHECK(request(&event) == STATUS_UNSUCCESSFUL && event == NULL);
    CHECK(driver.MajorFunction[IRP_MJ_SHUTDOWN](shutdownDevice, &irp) == STATUS_SUCCESS);
    CHECK(shutdownCompletions == 2);
    kmdfThread = (PKTHREAD)0x10;
    systemMinor = savedMinor;
    freeDevice(shutdownDevice);
}

static void startRecord(void)
{
    typedef NTSTATUS (NTAPI *CREATE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE, ULONG,
        BOOLEAN, PDEVICE_OBJECT *);
    typedef VOID (NTAPI *ATTRS)(PDEVICE_OBJECT, BOOLEAN, BOOLEAN);
    typedef VOID (NTAPI *START)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
    typedef VOID (NTAPI *DELETE)(PDEVICE_OBJECT);
    typedef VOID (NTAPI *QINIT)(PKDEVICE_QUEUE);
    CREATE create = (CREATE)form("IoCreateDevice");
    ATTRS attrs = (ATTRS)form("IoSetStartIoAttributes");
    START start = (START)form("IoStartPacket");
    DELETE del = (DELETE)form("IoDeleteDevice");
    QINIT qinit = (QINIT)form("KeInitializeDeviceQueue");
    PDEVICE_OBJECT device = NULL;
    DRIVER_OBJECT driver;
    int round;
    memset(&driver, 0, sizeof(driver));
    driver.DriverStartIo = startIoNext;
    /* No pool at the create: refused, nothing created. */
    createdDevices = 0;
    poolFails = 1;
    CHECK(create(&driver, 0, NULL, 0, 0, FALSE, &device) == STATUS_INSUFFICIENT_RESOURCES);
    poolFails = 0;
    CHECK(createdDevices == 0);
    for (round = 0; round < 2; ++round) {
        CHECK(create(&driver, 0, NULL, 0, 0, FALSE, &device) == STATUS_SUCCESS && device);
        qinit(&device->DeviceQueue);
        poolFails = 1;                  /* the attributes set with no pool */
        attrs(device, TRUE, FALSE);
        attrs(device, FALSE, FALSE);
        poolFails = 0;
        /* The deferred attribute held: StartIo is not entered again from
         * within itself, and all three packets run. */
        memset(startIrps, 0, sizeof(startIrps));
        startIoRuns = startIoDepth = startIoDeepest = 0;
        start(device, &startIrps[0], NULL, NULL);
        CHECK(startIoRuns == 3 && startIoDeepest == 1);
        del(device);
        freeDevice(device);
    }
}

static void reuseIrp(void)
{
    typedef VOID (NTAPI *REUSE)(PIRP, NTSTATUS);
    REUSE reuse = (REUSE)form("IoReuseIrp");
    IRP irp;
    const CCHAR stackCount = 4;
    const USHORT size = sizeof(irp) + stackCount * sizeof(IO_STACK_LOCATION);
    const UCHAR allocationFlags = 0x05;
    int initializationsBefore = irpInitializations;

    CHECK(reuse != NULL);
    if (!reuse)
        return;
    memset(&irp, 0, sizeof(irp));
    irp.Size = size;
    irp.StackCount = stackCount;
    irp.AllocationFlags = allocationFlags;
    reuse(&irp, STATUS_UNSUCCESSFUL);
    CHECK(irpInitializations == initializationsBefore + 1);
    CHECK(irp.Size == size);
    CHECK(irp.StackCount == stackCount);
    CHECK(irp.AllocationFlags == allocationFlags);
    CHECK(irp.IoStatus.Status == STATUS_UNSUCCESSFUL);
}

static void deleteValue(void)
{
    typedef NTSTATUS (NTAPI *DEL)(HANDLE, PUNICODE_STRING);
    static const struct {
        const char *label;
        NTSTATUS open, query, deletion, expected;
        int present, queries, deletes, closes;
        ULONG dataBytes;
    } cases[] = {
        { "present", STATUS_SUCCESS, STATUS_SUCCESS, STATUS_SUCCESS,
            STATUS_SUCCESS, 1, 1, 1, 0, sizeof(ULONG) },
        { "long value, query overflow", STATUS_SUCCESS, STATUS_BUFFER_OVERFLOW, STATUS_SUCCESS,
            STATUS_SUCCESS, 1, 1, 1, 0, 201 * sizeof(WCHAR) },
        { "long value, query buffer too small", STATUS_SUCCESS, STATUS_BUFFER_TOO_SMALL, STATUS_SUCCESS,
            STATUS_SUCCESS, 1, 1, 1, 0, 201 * sizeof(WCHAR) },
        { "missing", STATUS_SUCCESS, STATUS_SUCCESS, STATUS_SUCCESS,
            STATUS_OBJECT_NAME_NOT_FOUND, 0, 1, 0, 1, 0 },
        { "query failed", STATUS_SUCCESS, STATUS_UNSUCCESSFUL, STATUS_SUCCESS,
            STATUS_UNSUCCESSFUL, 1, 1, 0, 1, sizeof(ULONG) },
        { "delete failed", STATUS_SUCCESS, STATUS_SUCCESS, STATUS_UNSUCCESSFUL,
            STATUS_UNSUCCESSFUL, 1, 1, 1, 0, sizeof(ULONG) },
        { "value disappeared after query", STATUS_SUCCESS, STATUS_SUCCESS, STATUS_OBJECT_NAME_NOT_FOUND,
            STATUS_OBJECT_NAME_NOT_FOUND, 1, 1, 1, 0, sizeof(ULONG) },
        { "open failed", STATUS_INVALID_PARAMETER, STATUS_SUCCESS, STATUS_SUCCESS,
            STATUS_INVALID_PARAMETER, 1, 0, 0, 0, sizeof(ULONG) }
    };
    WCHAR raw[] = { 'A', 'B', 'C', 0 };   /* C is past Length. */
    UNICODE_STRING name;
    DEL del = (DEL)form("ZwDeleteValueKey");
    size_t i;

    name.Buffer = raw;
    name.Length = 4;
    name.MaximumLength = sizeof(raw);
    watchDelete = 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int closesBefore = closedCount;
        int failuresBefore = failures;
        callerOpen = 1;
        valuePresent = cases[i].present;
        privateOpen = privateOpens = deleteCalls = deleteQueries = reusedHandleOpen = 0;
        memset(deletedCopy, 0, sizeof(deletedCopy));
        privateOpenStatus = cases[i].open;
        deleteStatus = cases[i].deletion;
        deleteQueryStatus = cases[i].query;
        deleteValueDataBytes = cases[i].dataBytes;
        queriedDeleteName = NULL;
        CHECK(del(DELETE_CALLER, &name) == cases[i].expected);
        CHECK(callerOpen && !privateOpen);
        CHECK(reusedHandleOpen == cases[i].deletes);
        CHECK(deleteQueries == cases[i].queries);
        CHECK(valuePresent == (cases[i].present && !NT_SUCCESS(cases[i].expected)));
        CHECK(privateOpens == 1 && deleteCalls == cases[i].deletes);
        CHECK(closedCount - closesBefore == cases[i].closes);
        if (cases[i].closes)
            CHECK(lastClosedHandle == DELETE_PRIVATE);
        if (cases[i].deletes)
            CHECK(deletedCopy[0] == 'A' && deletedCopy[1] == 'B' && deletedCopy[2] == 0);
        if (failures != failuresBefore)
            printf("  ZwDeleteValueKey case: %s\n", cases[i].label);
    }
    CHECK(del(DELETE_CALLER, NULL) == STATUS_INVALID_PARAMETER);
    raw[1] = 0;
    CHECK(del(DELETE_CALLER, &name) == STATUS_INVALID_PARAMETER);
    CHECK(privateOpens == 1 && deleteQueries == 0 && deleteCalls == 0);
    watchDelete = 0;
}

static const WCHAR suiteEnterprise[] = { 'E', 'n', 't', 'e', 'r', 'p', 'r', 'i', 's', 'e', 0 };

static void verifySuite(void)
{
    typedef BOOLEAN (NTAPI *SUITE)(ULONG);
    SUITE suite = (SUITE)form("ExVerifySuite");
    memcpy(suiteStrings, suiteEnterprise, sizeof(suiteEnterprise));
    suiteBytes = sizeof(suiteEnterprise) + sizeof(WCHAR);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(!suite(1));                    /* Enterprise: no ProductSuite on 98 */
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(suite(1) && !suite(0));        /* Enterprise present, Small Business not */
    /* A value that is not a multi-string is not read. */
    queryType = 1;                       /* REG_SZ */
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(!suite(1));
    queryType = REG_MULTI_SZ;
    /* A length past the buffer the value was read into is not read. */
    suiteClaimed = 4096;
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(!suite(1));
    suiteClaimed = 0;
}

ULONG NTAPI WkW120QualifyPageQuery(ULONG (WK_CDECL *query)(ULONG, ULONG, PULONG, ULONG));

static ULONG mdlSourcePte = 0x51003UL;
static ULONG WK_CDECL mapQueryPtes(ULONG first, ULONG count, PULONG entry, ULONG flags)
{
    if (first != 0xc0800UL || count != 1 || flags) return 0;
    *entry = mdlSourcePte;
    return 1;
}

static void mapSpecifyCache(void)
{
    typedef PVOID (NTAPI *MAP)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE, PVOID, ULONG, MM_PAGE_PRIORITY);
    MAP map = (MAP)form("MmMapLockedPagesSpecifyCache");
    struct { MDL Mdl; PFN_NUMBER Frame; } source;
    MDL mdl;
    memset(&mdl, 0, sizeof(mdl));
    memset(&source, 0, sizeof(source));
    source.Mdl.Size = sizeof(source);
    source.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    source.Mdl.StartVa = (PVOID)0xc0800000;
    source.Mdl.ByteCount = 4096;
    source.Frame = 0x51;
    CHECK(!WkW120QualifyPageQuery(mapQueryPtes));
    mapSetsMappedBit = 1;
    mappedVa = (PVOID)0x4000;
    mappedMode = (KPROCESSOR_MODE)0xff;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) == mappedVa);
    CHECK(mappedMode == KernelMode);
    CHECK((mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0 && (mdl.MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl.MdlFlags = MDL_MAPPING_CAN_FAIL;
    CHECK(map(&mdl, UserMode, MmCached, NULL, FALSE, NormalPagePriority) == mappedVa);
    CHECK(mappedMode == UserMode);
    CHECK(mdl.MdlFlags & MDL_MAPPING_CAN_FAIL);
    CHECK(map(&mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) == NULL);
    CHECK(map(&source.Mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority) == mappedVa);
    source.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    CHECK(map(&source.Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority) == mappedVa);
    source.Mdl.MdlFlags = MDL_PAGES_LOCKED | MDL_IO_SPACE;
    mappedMode = (KPROCESSOR_MODE)0xff;
    CHECK(!map(&source.Mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority));
    CHECK(!map(&source.Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority));
    CHECK(mappedMode == (KPROCESSOR_MODE)0xff);
    source.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    mdlSourcePte |= 0x10;
    CHECK(!map(&source.Mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority));
    mdlSourcePte &= ~0x10UL;
    ++source.Frame;
    CHECK(!map(&source.Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority));
    --source.Frame;
    source.Mdl.Size = sizeof(MDL);
    CHECK(!map(&source.Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority));
    source.Mdl.Size = sizeof(source);
    CHECK(!map(&source.Mdl, UserMode, MmWriteCombined, NULL, FALSE, NormalPagePriority));
    CHECK(!map(&source.Mdl, KernelMode, (MEMORY_CACHING_TYPE)6, NULL, FALSE, NormalPagePriority));
    mdl.MdlFlags = 0;
    mappedVa = NULL;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) == NULL);
    CHECK((mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0);
    /* A user mapping is the system's own: the kernel mapping's bit is not
     * touched. */
    mdl.MdlFlags = 0;
    CHECK(map(&mdl, UserMode, MmCached, NULL, FALSE, NormalPagePriority) == NULL);
    CHECK((mappedFlagsSeen & MDL_MAPPING_CAN_FAIL) == 0 && (mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0);
    /* XP gives the MDL's can-fail flag precedence over BugCheckOnFailure. */
    mdl.MdlFlags = MDL_MAPPING_CAN_FAIL;
    bugChecks = 0;
    bugCheckAllowed = 1;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, TRUE, NormalPagePriority) == NULL);
    CHECK(bugChecks == 0);
    CHECK(!map(&source.Mdl, KernelMode, MmWriteCombined, NULL, TRUE, NormalPagePriority));
    CHECK(bugChecks == 1);
    source.Mdl.MdlFlags |= MDL_MAPPING_CAN_FAIL;
    CHECK(!map(&source.Mdl, KernelMode, MmNonCached, NULL, TRUE, NormalPagePriority));
    CHECK(bugChecks == 1);
    bugCheckAllowed = 0;
    (void)WkW120QualifyPageQuery(NULL);
    /* With BugCheckOnFailure the system's map is given the caller's flags,
     * MDL_MAPPING_CAN_FAIL not added. */
    mdl.MdlFlags = 0;
    mappedVa = (PVOID)0x4000;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, TRUE, NormalPagePriority) == mappedVa);
    CHECK((mappedFlagsSeen & MDL_MAPPING_CAN_FAIL) == 0);
}

/* Record 0090, section 3.2: the try form raises to APC_LEVEL and saves
 * the prior IRQL in OldIrql's low byte, where the HAL's release reads it,
 * leaving Owner alone; a model of that release (XP SP3 x86 HAL) pairs
 * with it. A failed try changes nothing. */
static void halModelRelease(PFAST_MUTEX mutex)
{
    CHECK(mutex->Count == 0 && irql == APC_LEVEL);
    ++mutex->Count;
    KfLowerIrql(*(KIRQL *)&mutex->OldIrql);
}

static void tryFastMutex(void)
{
    typedef BOOLEAN (FASTCALL *TRY)(PFAST_MUTEX);
    TRY acquire = (TRY)form("ExTryToAcquireFastMutex");
    FAST_MUTEX mutex, snapshot;
    KIRQL before = irql, tryIrql;
    memset(&mutex, 0, sizeof(mutex));
    CHECK(acquire != NULL);
    if (!acquire) return;
    mutex.Count = 1;
    mutex.Owner = (PVOID)&mutex;
    mutex.OldIrql = 0x5a5a5a00UL | APC_LEVEL;
    irql = PASSIVE_LEVEL;
    CHECK(acquire(&mutex));
    CHECK(mutex.Count == 0 && mutex.Owner == (PVOID)&mutex);
    CHECK(mutex.OldIrql == (0x5a5a5a00UL | PASSIVE_LEVEL) && irql == APC_LEVEL);
    memcpy(&snapshot, &mutex, sizeof(mutex));
    tryIrql = irql;
    CHECK(!acquire(&mutex));
    CHECK(!memcmp(&snapshot, &mutex, sizeof(mutex)) && irql == tryIrql);
    halModelRelease(&mutex);
    CHECK(mutex.Count == 1 && mutex.Owner == (PVOID)&mutex && irql == PASSIVE_LEVEL);
    mutex.Count = -1;
    mutex.Contention = 3;
    memcpy(&snapshot, &mutex, sizeof(mutex));
    tryIrql = irql;
    CHECK(!acquire(&mutex));
    CHECK(!memcmp(&snapshot, &mutex, sizeof(mutex)) && irql == tryIrql);
    irql = before;
}

/* Record 0090, section 3.19: unsigned operands, an optional remainder, and
 * a zero divisor raised before the remainder is written. */
static void largeIntegerDivide(void)
{
    typedef ULONGLONG (NTAPI *DIVIDE)(ULONGLONG, ULONGLONG, ULONGLONG *);
    DIVIDE divide = (DIVIDE)form("RtlLargeIntegerDivide");
    static ULONGLONG rest;
    CHECK(divide != NULL);
    if (!divide) return;
    CHECK(divide(~0ULL, 0x8000000000000000ULL, &rest) == 1 && rest == 0x7fffffffffffffffULL);
    CHECK(divide(0xfffffffffffffff9ULL, 2, &rest) == 0x7ffffffffffffffcULL && rest == 1);
    CHECK(divide(29, 4, NULL) == 7);
    rest = 0x1234;
    raisedStatus = 0;
    raiseArmed = 1;
    if (!setjmp(raised)) {
        (void)divide(7, 0, &rest);
        CHECK(!"a zero divisor returned");
    }
    raiseArmed = 0;
    CHECK(raisedStatus == STATUS_INTEGER_DIVIDE_BY_ZERO && rest == 0x1234);
}

/* Record 0090, section 3.21: a version 1 UUID with the local-only status,
 * the clock sequence written to the store, STATUS_RETRY above PASSIVE_LEVEL. */
extern unsigned long WkW120TestUuidSequence;
extern int WkW120TestUuidStored;
static void uuidCreate98(void)
{
    typedef NTSTATUS (NTAPI *CREATE)(GUID *);
    CREATE create = (CREATE)form("ExUuidCreate");
    GUID first, second;
    KIRQL before = irql;
    CHECK(create != NULL);
    if (!create) return;
    irql = PASSIVE_LEVEL;
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    WkW120TestUuidStored = 0;
    uuidCheckLock = TRUE;
    uuidWaitStatus = (NTSTATUS)0x100;                        /* STATUS_KERNEL_APC: no owner */
    CHECK(create(&first) == (NTSTATUS)0x40020056L);
    uuidWaitStatus = (NTSTATUS)0x80;                         /* STATUS_ABANDONED_WAIT_0: acquired */
    CHECK(create(&second) == (NTSTATUS)0x40020056L);
    uuidCheckLock = FALSE;
    CHECK(uuidMutex && uuidMutex->Header.SignalState == 1);
    CHECK((first.Data3 >> 12) == 1 && (first.Data4[0] & 0xc0) == 0x80 && (first.Data4[2] & 1));
    CHECK(memcmp(&first, &second, sizeof(first)) != 0);
    CHECK(WkW120TestUuidStored &&
          WkW120TestUuidSequence % 0x4000 == (unsigned long)(((first.Data4[0] & 0x3f) << 8) | first.Data4[1]));
    irql = DISPATCH_LEVEL;
    CHECK(create(&first) == (NTSTATUS)0xc000022dL);
    irql = before;
}

static void nativeEventState(void)
{
    typedef LONG (NTAPI *READ_STATE)(PRKEVENT);
    READ_STATE readState = (READ_STATE)form("KeReadStateEvent");
    const EVENT_TYPE kinds[] = { NotificationEvent, SynchronizationEvent };
    KEVENT event = { 0 };
    unsigned i, state;

    polledEvent = &event;
    event.Header.Type = 2;  /* NTKERN reports the same byte for both kinds. */
    for (i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        polledKind = kinds[i];
        for (state = 0; state <= 1; ++state) {
            polledSignaled = (BOOLEAN)state;
            pollCalls = restoreCalls = 0;
            CHECK(readState(&event) == (LONG)state);
            CHECK(polledSignaled == state);
            CHECK(pollCalls == 1);
            CHECK(restoreCalls == (int)state);
        }
    }
    polledEvent = NULL;
}

static void events(int family98)
{
    typedef PKEVENT (NTAPI *CREATE)(PUNICODE_STRING, PHANDLE);
    HANDLE handle = (HANDLE)0;
    static WCHAR local[] = {'\\','W','k','E','v','e','n','t',0};
    static WCHAR global[] = {'\\','b','A','s','E','N','a','m','e','d',
        'O','b','j','e','c','t','s','\\','X',0};
    static WCHAR namespaceRoot[] = {'\\','b','A','s','E','N','a','m','e','d',
        'O','b','j','e','c','t','s','\\',0};
    static WCHAR adjacent[] = {'\\','B','a','s','e','N','a','m','e','d',
        'O','b','j','e','c','t','s','F','o','o',0};
    static WCHAR nested[] = {'\\','S','e','s','s','i','o','n','s','\\','X',0};
    UNICODE_STRING name, globalName, nestedName, rootName, adjacentName;
    PKEVENT event;
    ULONG creates;

    RtlInitUnicodeString(&name, local);
    RtlInitUnicodeString(&globalName, global);
    RtlInitUnicodeString(&nestedName, nested);
    createStatus = STATUS_SUCCESS;
    refStatus = STATUS_SUCCESS;
    closedCount = 0;
    createdType = 0;
    createdState = FALSE;
    eventObject[0] = 0;
    openedType = (POBJECT_TYPE)&eventTypeObject;
    referencedType = (POBJECT_TYPE)eventObject;
    event = ((CREATE)form("IoCreateNotificationEvent"))(&name, &handle);
    CHECK(referencedType == openedType);
    CHECK(event == (PKEVENT)&eventObject[1] && handle == (HANDLE)0x77);
    CHECK(eventObject[0] == 0);         /* the reference given back; the handle keeps it */
    CHECK(createdType == NotificationEvent && createdState == TRUE && closedCount == 0);
    CHECK(eventAttributes == (OBJ_OPENIF | OBJ_CASE_INSENSITIVE));
    referencedType = (POBJECT_TYPE)eventObject;
    event = ((CREATE)form("IoCreateSynchronizationEvent"))(&name, &handle);
    CHECK(referencedType == openedType);
    CHECK(event == (PKEVENT)&eventObject[1] && handle == (HANDLE)0x77 && eventObject[0] == 0);
    CHECK(createdType == SynchronizationEvent && createdState == TRUE && closedCount == 0);
    CHECK(eventAttributes == (OBJ_OPENIF | OBJ_CASE_INSENSITIVE));
    if (family98) {
        HANDLE saved = handle;
        static const char *const eventForms[] = {
            "IoCreateNotificationEvent", "IoCreateSynchronizationEvent"
        };
        unsigned i;

        RtlInitUnicodeString(&rootName, namespaceRoot);
        RtlInitUnicodeString(&adjacentName, adjacent);
        creates = eventCreates;
        for (i = 0; i < sizeof(eventForms) / sizeof(eventForms[0]); ++i) {
            CREATE create = form(eventForms[i]);

            rootName.Length = (sizeof(namespaceRoot) / sizeof(WCHAR) - 1) * sizeof(WCHAR);
            CHECK(create(&rootName, &handle) == NULL);
            rootName.Length -= sizeof(WCHAR); /* counted string, no trailing slash */
            CHECK(create(&rootName, &handle) == NULL);
            CHECK(handle == saved && eventCreates == creates + i);
            CHECK(create(&adjacentName, &handle) == (PKEVENT)&eventObject[1]);
            CHECK(handle == saved && eventCreates == creates + i + 1);
        }
        creates = eventCreates;
        CHECK(((CREATE)form("IoCreateNotificationEvent"))(&globalName, &handle) == NULL);
        CHECK(((CREATE)form("IoCreateSynchronizationEvent"))(&nestedName, &handle) == NULL);
        eventPreviousMode = UserMode;
        CHECK(((CREATE)form("IoCreateNotificationEvent"))(&name, &handle) == NULL);
        eventPreviousMode = KernelMode;
        slotMode = NULL;
        CHECK(((CREATE)form("IoCreateSynchronizationEvent"))(&name, &handle) == NULL);
        slotMode = (PVOID)eventMode;
        CHECK(handle == saved && eventCreates == creates && eventLogs == 1);
    }
    /* A failed create answers NULL. */
    createStatus = STATUS_UNSUCCESSFUL;
    handle = (HANDLE)0x88;
    CHECK(((CREATE)form("IoCreateNotificationEvent"))(&name, &handle) == NULL);
    CHECK(handle == (HANDLE)0x88 && closedCount == 0);
    /* A failed reference closes the handle and answers NULL. */
    createStatus = STATUS_SUCCESS;
    refStatus = STATUS_UNSUCCESSFUL;
    closedCount = 0;
    CHECK(((CREATE)form("IoCreateNotificationEvent"))(&name, &handle) == NULL);
    CHECK(handle == (HANDLE)0x88 && closedCount == 1 && lastClosedHandle == (HANDLE)0x77);
    CHECK(eventObject[0] == 0);
    refStatus = STATUS_SUCCESS;
    /* A handle to another type must also be closed. */
    openedType = (POBJECT_TYPE)&otherTypeObject;
    closedCount = 0;
    CHECK(((CREATE)form("IoCreateSynchronizationEvent"))(&name, &handle) == NULL);
    CHECK(referencedType == (POBJECT_TYPE)&eventTypeObject);
    CHECK(handle == (HANDLE)0x88 && closedCount == 1 && lastClosedHandle == (HANDLE)0x77 && eventObject[0] == 0);
}

static void forwardSync(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef BOOLEAN (NTAPI *FORWARD)(PDEVICE_OBJECT, PIRP);
    FORWARD forward = (FORWARD)form("IoForwardIrpSynchronously");
    IRP *irp = calloc(1, IoSizeOfIrp(2));
    PIO_STACK_LOCATION next;
    irp->StackCount = 2;
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)((char *)irp + IoSizeOfIrp(2) - sizeof(IO_STACK_LOCATION));
    irp->CurrentLocation = 2;
    irp->Tail.Overlay.CurrentStackLocation->MajorFunction = 0x21;
    forwardStatus = STATUS_PENDING;
    forwardedDevice = NULL;
    forwardedIrp = NULL;
    CHECK(forward(device, irp) == TRUE);
    CHECK(forwardedDevice == device && forwardedIrp == irp);
    /* The current location's parameters were copied before the call. */
    next = IoGetNextIrpStackLocation(irp);
    CHECK(next->CompletionRoutine != NULL && next->MajorFunction == 0x21);
    forwardStatus = STATUS_SUCCESS;
    CHECK(forward(device, irp) == TRUE);
    /* An exhausted stack is refused with FALSE. */
    irp->CurrentLocation = 1;           /* the last location: no next one */
    CHECK(forward(device, irp) == FALSE);
    free(irp);
    freeDevice(device);
}

static void sdLock(void)
{
    /* wdmsd.c's cache lock is made ready by WkW120Initialize. */
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    WkSdLock();
    WkSdUnlock();
}

static const WCHAR sCommon[] = { 'E', 'x', 'F', 'r', 'e', 'e', 'P', 'o', 'o', 'l', 0 };
static const WCHAR sReg[] = { 'R', 'e', 'g', 'N', 'a', 'm', 'e', 0 };
static const WCHAR sReg2[] = { 'A', 'n', 'o', 't', 'h', 'e', 'r', 'R', 'e', 'g', 0 };
static const WCHAR sAbsent[] = { 'N', 'o', 't', 'T', 'h', 'e', 'r', 'e', 0 };

static const WCHAR sNative[] = { 'K', 'e', 'N', 'a', 't', 'i', 'v', 'e', 0 };
static const WCHAR sOverride[] = { 'I', 'o', 'S', 't', 'a', 'r', 't', 'P', 'a', 'c', 'k', 'e', 't', 0 };
static const WCHAR sLookup[] = { 'M', 'm', 'G', 'e', 't', 'S', 'y', 's', 't', 'e', 'm',
    'R', 'o', 'u', 't', 'i', 'n', 'e', 'A', 'd', 'd', 'r', 'e', 's', 's', 0 };
static const WCHAR sBelow[] = { 'C', 'm', 'R', 'e', 'g', 'i', 's', 't', 'e', 'r',
    'C', 'a', 'l', 'l', 'b', 'a', 'c', 'k', 0 };
static const WCHAR sBelowHas[] = { 'D', 'b', 'g', 'P', 'r', 'i', 'n', 't', 0 };
static const WCHAR sFirst[] = { 'E', 'x', 'A', 'c', 'q', 'u', 'i', 'r', 'e', 'F', 'a', 's', 't',
    'M', 'u', 't', 'e', 'x', 0 };
WK_TEST_SHARED_DATA WkTestSharedUserData;
static ULONG versionBuild = 2195;
static USHORT versionCsdLength;
static int nativeVersion, noPsVersion;
static int systemLookups;
static int systemFaults;                /* 2000's search of a name below hal.dll's first */

static BOOLEAN NTAPI fakePsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    static WCHAR text[] = { 'S','P','4',0 };
    *major = 5;
    *minor = 0;
    *build = versionBuild;
    csd->Buffer = text;
    csd->Length = versionCsdLength;
    csd->MaximumLength = sizeof(text);
    return FALSE;
}

static const WCHAR versionName[] = { 'R','t','l','G','e','t','V','e','r','s','i','o','n',0 };

static const WCHAR sPsGetCurrentProcess[] = { 'P','s','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s',0 };
static const WCHAR sIoGetCurrentProcess[] = { 'I','o','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s',0 };
static const WCHAR sPsGetCurrentThread[] = { 'P','s','G','e','t','C','u','r','r','e','n','t','T','h','r','e','a','d',0 };
static const WCHAR sKeGetCurrentThread[] = { 'K','e','G','e','t','C','u','r','r','e','n','t','T','h','r','e','a','d',0 };
static const WCHAR sRtlVerifyVersionInfo[] = { 'R','t','l','V','e','r','i','f','y','V','e','r','s','i','o','n','I','n','f','o',0 };
static const WCHAR sPsGetCurrentProcessId[] = { 'P','s','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s','I','d',0 };
static const WCHAR sPsGetCurrentThreadId[] = { 'P','s','G','e','t','C','u','r','r','e','n','t','T','h','r','e','a','d','I','d',0 };
static const WCHAR sPsGetVersion[] = { 'P','s','G','e','t','V','e','r','s','i','o','n',0 };

static int aliasAvailable;
static int processObjects[2], threadObject;
static void *attachedProcess;
static PVOID NTAPI currentProcessFixture(VOID) { return attachedProcess; }
static PVOID NTAPI currentThreadFixture(VOID) { return &threadObject; }
static PVOID NTAPI creatorIdFixture(VOID) { return (PVOID)81; }

static int versionNameIs(PUNICODE_STRING name, const WCHAR *expected, size_t bytes)
{
    return name->Length == bytes - sizeof(WCHAR) && !memcmp(name->Buffer, expected, name->Length);
}

static unsigned upcaseCalls;
static int noUpcase;

static WCHAR NTAPI RtlUpcaseUnicodeChar(WCHAR ch)
{
    ++upcaseCalls;
    if (ch == 0x0430) return 0x0410;
    if (ch == 0x00e9) return 0x00c9;
    return ch;
}

static PVOID NTAPI fakeSystemLookup(PUNICODE_STRING name)
{
    static const WCHAR upcase[] = { 'R','t','l','U','p','c','a','s','e','U','n','i','c','o','d','e','C','h','a','r',0 };
    static const WCHAR psName[] = { 'P','s','G','e','t','V','e','r','s','i','o','n' };
    static const WCHAR accessName[] = { 'S','e','A','c','c','e','s','s','C','h','e','c','k' };
    static const WCHAR mapName[] = {
        'M','m','M','a','p','L','o','c','k','e','d','P','a','g','e','s','S','p','e','c','i','f','y','C','a','c','h','e'
    };
    ULONG i;
    ++systemLookups;
    if (versionNameIs(name, upcase, sizeof(upcase)))
        return noUpcase ? NULL : (PVOID)RtlUpcaseUnicodeChar;
    if (versionNameIs(name, sRtlVolume, sizeof(sRtlVolume)))
        return nativeVolume ? (PVOID)volumeFixture : NULL;
    if (versionNameIs(name, sIoGetCurrentProcess, sizeof(sIoGetCurrentProcess)))
        return aliasAvailable ? (PVOID)currentProcessFixture : NULL;
    if (versionNameIs(name, sKeGetCurrentThread, sizeof(sKeGetCurrentThread)))
        return aliasAvailable ? (PVOID)currentThreadFixture : NULL;
    if (versionNameIs(name, sPsGetCurrentProcessId, sizeof(sPsGetCurrentProcessId)))
        return (PVOID)creatorIdFixture;
    if (name->Length == sizeof(psName) && !memcmp(name->Buffer, psName, sizeof(psName)))
        return noPsVersion ? NULL : (PVOID)fakePsGetVersion;
    if (name->Length == sizeof(versionName) - sizeof(WCHAR) &&
        !memcmp(name->Buffer, versionName, name->Length))
        return nativeVersion ? (PVOID)0x8C00 : NULL;
    if (name->Length == sizeof(accessName) && !memcmp(name->Buffer, accessName, sizeof(accessName)))
        return (PVOID)0x8A00;
    if (name->Length == sizeof(mapName) && !memcmp(name->Buffer, mapName, sizeof(mapName)))
        return (PVOID)0x8B00;
    for (i = 0; sBelowHas[i] && i < name->Length / sizeof(WCHAR) && name->Buffer[i] == sBelowHas[i]; ++i)
        ;
    if (!sBelowHas[i] && i == name->Length / sizeof(WCHAR))
        return (PVOID)0x8900;
    /* A name sorting before ExAcquireFastMutex that ntoskrnl.exe lacks: the
     * system's search of hal.dll underflows. */
    for (i = 0; sFirst[i] && i < name->Length / sizeof(WCHAR) && name->Buffer[i] == sFirst[i]; ++i)
        ;
    if (i < name->Length / sizeof(WCHAR) ? sFirst[i] && name->Buffer[i] < sFirst[i] : sFirst[i] != 0) {
        ++systemFaults;
        return (PVOID)0xDEAD;
    }
    for (i = 0; sNative[i] && i < name->Length / sizeof(WCHAR) && name->Buffer[i] == sNative[i]; ++i)
        ;
    if (!sNative[i] && i == name->Length / sizeof(WCHAR))
        return (PVOID)0x8800;
    for (i = 0; sOverride[i] && i < name->Length / sizeof(WCHAR) && name->Buffer[i] == sOverride[i]; ++i)
        ;
    if (!sOverride[i] && i == name->Length / sizeof(WCHAR))
        return (PVOID)0x9900;
    return NULL;
}

static void identity2000(PVOID (NTAPI *lookup)(PUNICODE_STRING))
{
    typedef PVOID (NTAPI *IDENTITY)(VOID);
    UNICODE_STRING name;
    IDENTITY process, thread, creator;
    RtlInitUnicodeString(&name, sPsGetCurrentProcess);
    attachedProcess = &processObjects[0];
    CHECK(lookup(&name) == NULL);
    CHECK(attachedProcess == &processObjects[0]);
    aliasAvailable = 1;
    process = (IDENTITY)lookup(&name);
    CHECK(process == currentProcessFixture);
    RtlInitUnicodeString(&name, sPsGetCurrentThread);
    thread = (IDENTITY)lookup(&name);
    CHECK(thread == currentThreadFixture);
    RtlInitUnicodeString(&name, sPsGetCurrentProcessId);
    creator = (IDENTITY)lookup(&name);
    CHECK(creator == creatorIdFixture);
    if (process && thread && creator) {
        CHECK(process() == &processObjects[0] && thread() == &threadObject && creator() == (PVOID)81);
        attachedProcess = &processObjects[1];
        CHECK(process() == &processObjects[1] && thread() == &threadObject && creator() == (PVOID)81);
        attachedProcess = &processObjects[0];
        CHECK(process() == &processObjects[0] && creator() == (PVOID)81);
    }
    aliasAvailable = 0;
}

static void heldIdentity98(PVOID (NTAPI *lookup)(PUNICODE_STRING))
{
    UNICODE_STRING name;
    BOOLEAN (NTAPI *advanced)(VOID) = (BOOLEAN (NTAPI *)(VOID))form("MmIsThisAnNtAsSystem");
    WK_XP_CONDITIONS (NTAPI *mask)(WK_XP_CONDITIONS, ULONG, UCHAR) =
        (WK_XP_CONDITIONS (NTAPI *)(WK_XP_CONDITIONS, ULONG, UCHAR))form("VerSetConditionMask");
    int lookups = systemLookups;
    const WCHAR *held[] = { sPsGetCurrentProcessId, sPsGetCurrentThreadId, sPsGetVersion,
                           sRtlVerifyVersionInfo };
    static const WCHAR readMutex[] = {
        'K','e','R','e','a','d','S','t','a','t','e','M','u','t','e','x',0
    };
    unsigned int i;
    RtlInitUnicodeString(&name, readMutex);
    CHECK(lookup(&name) == NULL);
    CHECK(advanced != NULL && !advanced() && !advanced());
    CHECK(mask != NULL && mask(27, 0x80, 1) == 0x800000000020001bULL && mask(27, 0, 1) == 0);
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
        RtlInitUnicodeString(&name, held[i]);
        CHECK(lookup(&name) == NULL);
        CHECK(systemLookups == lookups);
    }
}

static void versionSecurity9x(void)
{
    static const ULONG minor[] = { 10, 90 };
    static const ULONG build[] = { 2222, 3000 };
    BOOLEAN (NTAPI *version)(PULONG, PULONG, PULONG, PUNICODE_STRING);
    NTSTATUS (NTAPI *get)(PVOID, PVOID *, PBOOLEAN);
    VOID (NTAPI *release)(PVOID, BOOLEAN);
    extern VOID NTAPI WkW120Set9xFacts(ULONG, ULONG, ULONG);
    extern VOID NTAPI WkW120SetSeLater(VOID);
    extern PVOID WkW120HighestUserAddress;
    extern PVOID const WkW120SystemRangeStart;
    extern ULONG const WkW120UserProbeAddress;
    extern BOOLEAN WkW120DebuggerEnabled;
    const volatile BOOLEAN *debugger;
    ULONG i, mask;
    PVOID descriptor = (PVOID)1;
    BOOLEAN allocated = TRUE;

    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(0);
    WkW120Set9xFacts(minor[0], build[0], 0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    version = (BOOLEAN (NTAPI *)(PULONG, PULONG, PULONG, PUNICODE_STRING))form("PsGetVersion");
    get = (NTSTATUS (NTAPI *)(PVOID, PVOID *, PBOOLEAN))form("ObGetObjectSecurity");
    release = (VOID (NTAPI *)(PVOID, BOOLEAN))form("ObReleaseObjectSecurity");
    CHECK(version && get && release);
    if (!version || !get || !release) return;
    CHECK(get((PVOID)2, &descriptor, &allocated) == STATUS_SUCCESS);
    CHECK(!descriptor && !allocated);
    release(descriptor, allocated);
    release(NULL, TRUE);

    CHECK((ULONG_PTR)WkW120HighestUserAddress == 0x7fffffffUL);
    WkW120SetSeLater();
    CHECK((ULONG_PTR)WkW120HighestUserAddress == 0xbfffffffUL);
    CHECK((ULONG_PTR)WkW120SystemRangeStart == 0xc0000000UL);
    CHECK(WkW120UserProbeAddress == 0xc0000000UL);
    debugger = &WkW120DebuggerEnabled;
    for (i = 0; i < 2; ++i) {
        WkW120Set9xFacts(minor[i], build[i], i ? 0 : 0xffffffffUL);
        CHECK(*debugger == (i == 0));
        for (mask = 0; mask < 16; ++mask) {
            ULONG majorOut = 99, minorOut = 99, buildOut = 99;
            UNICODE_STRING csd = { 2, 4, (PWSTR)1 };
            CHECK(!version(mask & 1 ? &majorOut : NULL, mask & 2 ? &minorOut : NULL,
                           mask & 4 ? &buildOut : NULL, mask & 8 ? &csd : NULL));
            CHECK(majorOut == (mask & 1 ? 4U : 99U));
            CHECK(minorOut == (mask & 2 ? minor[i] : 99U));
            CHECK(buildOut == (mask & 4 ? build[i] : 99U));
            if (mask & 8) CHECK(!csd.Length && !csd.MaximumLength && !csd.Buffer);
            else CHECK(csd.Length == 2 && csd.MaximumLength == 4 && csd.Buffer == (PWSTR)1);
        }
    }
}

static unsigned nativeExportCalls, eisaReadCalls, rootReadCalls;
static ULONG rootSlot = 32;

static ULONG NTAPI readBus98(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    if (type == EisaConfiguration) {
        ++eisaReadCalls;
        CHECK(bus == 0 && slot == 2 && length >= 12);
        if (length < 12) return 0;
        memset(buffer, 0x3c, 12);
        return 12;
    }
    if (type == PCIConfiguration && bus == 0 && length == 2) {
        PUCHAR id = buffer;
        ++rootReadCalls;
        CHECK(slot < 32);
        id[0] = slot == rootSlot ? 0x86 : 0xff;
        id[1] = slot == rootSlot ? 0x80 : 0xff;
        return 2;
    }
    CHECK(type == PCIConfiguration && bus == 2 && slot == 4 && length == 8);
    memset(buffer, 0x5a, length);
    return length;
}

/* The supplement's boot import hal.dll!HalGetBusData (wkw120.common). */
ULONG NTAPI HalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    return readBus98(type, bus, slot, buffer, length);
}

static void *WK_CDECL export98(const char *name)
{
    ++nativeExportCalls;
    if (!strcmp(name, "NativeOnly")) return (void *)0x8d00;
    if (!strcmp(name, "IoAllocateWorkItem")) return (void *)0x8d20;
    if (!strcmp(name, "RtlGetVersion")) return form("RtlGetVersion");
    if (!strcmp(name, "IoIsWdmVersionAvailable")) return (void *)0x8d01;
    return NULL;
}

static int WK_CDECL readTree98(WK_XP_CM_VISIT visit, void *context)
{
    visit(1, "ROOT\\*PNP0A00\\0000", context);
    visit(2, "PCI\\VEN_1234&DEV_5678\\BUS_02&DEV_04&FUNC_00", context);
    return 1;
}

/* Me starts a ROOT devnode before ACPI has enumerated the PCI bus. */
static int WK_CDECL readTreeEarly(WK_XP_CM_VISIT visit, void *context)
{
    visit(1, "HTREE\\ROOT\\0", context);
    visit(2, "ROOT\\*PNP0C08\\0000", context);
    visit(3, "ROOT\\*WWXPRBD\\0000", context);
    return 1;
}

static NTSTATUS busCallbackZero(PVOID context, PUNICODE_STRING path, INTERFACE_TYPE type, ULONG bus,
    PKEY_VALUE_FULL_INFORMATION *data, CONFIGURATION_TYPE controller, ULONG controllerNumber,
    PKEY_VALUE_FULL_INFORMATION *controllerData, CONFIGURATION_TYPE peripheral, ULONG peripheralNumber,
    PKEY_VALUE_FULL_INFORMATION *peripheralData)
{
    CHECK(path && !path->Length && type == PCIBus && bus == 0);
    CHECK(data && data[IoQueryDeviceIdentifier] && !data[IoQueryDeviceConfigurationData]);
    CHECK(controller == ArcSystem && !controllerNumber && !controllerData);
    CHECK(peripheral == ArcSystem && !peripheralNumber && !peripheralData);
    ++*(ULONG *)context;
    return STATUS_SUCCESS;
}

static NTSTATUS busCallback98(PVOID context, PUNICODE_STRING path, INTERFACE_TYPE type, ULONG bus,
    PKEY_VALUE_FULL_INFORMATION *data, CONFIGURATION_TYPE controller, ULONG controllerNumber,
    PKEY_VALUE_FULL_INFORMATION *controllerData, CONFIGURATION_TYPE peripheral, ULONG peripheralNumber,
    PKEY_VALUE_FULL_INFORMATION *peripheralData)
{
    CHECK(path && !path->Length && type == PCIBus && bus == 2);
    CHECK(data && data[IoQueryDeviceIdentifier] && !data[IoQueryDeviceConfigurationData]);
    CHECK(controller == ArcSystem && !controllerNumber && !controllerData);
    CHECK(peripheral == ArcSystem && !peripheralNumber && !peripheralData);
    ++*(ULONG *)context;
    return STATUS_SUCCESS;
}

/* Weak so the same test also runs against a supplement predating the setter. */
extern VOID NTAPI WkW120SetPciReader(WK_XP_PCI_READ) __attribute__((weak));

static unsigned pciReadCalls;
static unsigned long WKW120_STDCALL readPciBeforeEnumeration(
    unsigned long bus, unsigned long slot, void *buffer, unsigned long offset, unsigned long length)
{
    UCHAR *bytes = buffer;
    ++pciReadCalls;
    if (bus || offset >= 256 || !length) return 0;
    if (slot != 3) {
        if (offset || length < 2) return 0;
        bytes[0] = bytes[1] = 0xff;
        return 2;
    }
    if (!offset && length == 2) {
        bytes[0] = 0x86;
        bytes[1] = 0x80;
        return 2;
    }
    if (offset == 255) {
        bytes[0] = 0xa5;
        return 1;
    }
    return 0;
}

static void lookup98(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    typedef ULONG (NTAPI *SETLOOKUP)(void *(WK_CDECL *)(const char *));
    extern ULONG NTAPI WkW120Set9xLookup(void *(WK_CDECL *)(const char *));
    extern VOID NTAPI WkW120SetCmBusSource(WK_XP_CM_SOURCE);
    LOOKUP lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    ULONG (NTAPI *readBus)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
    NTSTATUS (NTAPI *query)(INTERFACE_TYPE *, PULONG, PCONFIGURATION_TYPE, PULONG, PCONFIGURATION_TYPE,
        PULONG, PIO_QUERY_DEVICE_ROUTINE, PVOID);
    static WCHAR exported[] = { 'N','a','t','i','v','e','O','n','l','y' };
    UNICODE_STRING name = { sizeof(exported), sizeof(exported), exported };
    WCHAR ordinal[] = { '#','1' };
    ULONG calls, delivered = 0;
    UCHAR bytes[6] = {0};
    INTERFACE_TYPE type = PCIBus;
    SETLOOKUP set = WkW120Set9xLookup;

    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    readBus = (ULONG (NTAPI *)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG))form("HalGetBusDataByOffset");
    query = (NTSTATUS (NTAPI *)(INTERFACE_TYPE *, PULONG, PCONFIGURATION_TYPE, PULONG,
        PCONFIGURATION_TYPE, PULONG, PIO_QUERY_DEVICE_ROUTINE, PVOID))form("IoQueryDeviceDescription");
    CHECK(readBus && query);
    if (!readBus || !query) return;
    /* No resident resolver: _PELDR_GetModuleHandle answers 0 for hal.dll
     * on the 98 family, so the bus read is the boot import's. */
    CHECK(readBus(PCIConfiguration, 2, 4, bytes, 3, 5) == 5 && bytes[0] == 0x5a &&
        bytes[4] == 0x5a && !bytes[5]);
    memset(bytes, 0, sizeof(bytes));
    CHECK(query(&type, NULL, NULL, NULL, NULL, NULL, busCallback98, &delivered) == STATUS_NOT_SUPPORTED);
    CHECK(!lookup(&name));  /* no resident resolver */
    {
        /* PCI bus zero answers from configuration space with no resident
         * resolver, before any CONFIGMG PCI node exists. */
        ULONG zero = 0;
        WkW120SetCmBusSource(readTreeEarly);
        rootSlot = 0;
        CHECK(query(&type, &zero, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) == STATUS_SUCCESS);
        CHECK(delivered == 1);
        rootSlot = 32;
        delivered = 0;
        WkW120SetCmBusSource(NULL);
    }
    {
        ULONG zero = 0, reads = rootReadCalls;
        if (WkW120SetPciReader) WkW120SetPciReader(readPciBeforeEnumeration);
        CHECK(readBus(PCIConfiguration, 0, 3, bytes, 255, 2) == 1 &&
            bytes[0] == 0xa5 && !bytes[1]);
        CHECK(!readBus(PCIConfiguration, 0, 3, bytes, 256, 1) && pciReadCalls == 2);
        CHECK(readBus(PCIConfiguration, 0, 3, bytes, 0, 2) == 2 &&
            bytes[0] == 0x86 && bytes[1] == 0x80 && rootReadCalls == reads);
        CHECK(readBus(PCIConfiguration, 0, 4, bytes, 0, 2) == 2 &&
            bytes[0] == 0xff && bytes[1] == 0xff && rootReadCalls == reads);
        WkW120SetCmBusSource(readTreeEarly);
        CHECK(query(&type, &zero, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) == STATUS_SUCCESS);
        CHECK(delivered == 1 && pciReadCalls == 8 && rootReadCalls == reads);
        delivered = 0;
        WkW120SetCmBusSource(NULL);
        if (WkW120SetPciReader) WkW120SetPciReader(NULL);
        CHECK(pciReadCalls == 8 && !readBus(PCIConfiguration, 0, 3, bytes, 255, 1));
        memset(bytes, 0, sizeof(bytes));
    }
    calls = nativeExportCalls;
    CHECK(!set(export98));  /* resolver exists, OEM converter absent */
    CHECK(readBus(PCIConfiguration, 2, 4, bytes, 3, 5) == 5 && bytes[0] == 0x5a &&
        bytes[4] == 0x5a && !bytes[5]);
    CHECK(nativeExportCalls == calls + 3);  /* the converters only, no bus read */
    CHECK(readBus(EisaConfiguration, 0, 2, bytes, 4, 1) == 1 &&
        bytes[0] == 0x3c && bytes[1] == 0x5a);
    CHECK(readBus(EisaConfiguration, 0, 2, bytes, 10, 4) == 2 &&
        bytes[0] == 0x3c && bytes[1] == 0x3c && bytes[2] == 0x5a);
    calls = eisaReadCalls;
    poolFails = 1;
    CHECK(!readBus(EisaConfiguration, 0, 2, bytes, 4, 1) && eisaReadCalls == calls);
    poolFails = 0;
    irql = DISPATCH_LEVEL;
    CHECK(!readBus(EisaConfiguration, 0, 2, bytes, 7, 3) && eisaReadCalls == calls);
    irql = PASSIVE_LEVEL;
    WkW120SetCmBusSource(readTree98);
    CHECK(query(&type, NULL, NULL, NULL, NULL, NULL, busCallback98, &delivered) == STATUS_SUCCESS);
    CHECK(delivered == 1);
    {
        /* PCI bus zero from configuration space when the snapshot
         * precedes PCI enumeration, as XP's firmware entry precedes it. */
        ULONG zero = 0, absent = 255, reads;
        INTERFACE_TYPE isa = Isa;
        delivered = 0;
        WkW120SetCmBusSource(readTreeEarly);
        reads = rootReadCalls;
        CHECK(query(&type, &zero, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) ==
            STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(!delivered && rootReadCalls == reads + 32);
        rootSlot = 3;
        reads = rootReadCalls;
        CHECK(query(&type, &zero, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) == STATUS_SUCCESS);
        CHECK(delivered == 1 && rootReadCalls == reads + 4);
        CHECK(query(&type, NULL, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) == STATUS_SUCCESS);
        CHECK(delivered == 2);
        reads = rootReadCalls;
        CHECK(query(&type, &absent, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) ==
            STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(query(&isa, NULL, NULL, NULL, NULL, NULL, busCallbackZero, &delivered) ==
            STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(delivered == 2 && rootReadCalls == reads);
        rootSlot = 32;
        delivered = 0;
    }
    WkW120SetCmBusSource(NULL);
    calls = nativeExportCalls;
    CHECK(lookup(&name) == (void *)0x8d00);
    CHECK(nativeExportCalls == calls + 1);
    name.MaximumLength = 0;
    CHECK(lookup(&name) == (void *)0x8d00);
    CHECK(nativeExportCalls == calls + 2);
    exported[0] = 'n';
    CHECK(!lookup(&name));
    exported[0] = 'N';
    {
        static const WCHAR workItem[] = {
            'I','o','A','l','l','o','c','a','t','e','W','o','r','k','I','t','e','m',0
        };
        RtlInitUnicodeString(&name, workItem);
    }
    CHECK(lookup(&name) == (void *)0x8d20);
    RtlInitUnicodeString(&name, versionName);
    calls = nativeExportCalls;
    CHECK(!lookup(&name) && nativeExportCalls == calls + 1); /* unregistered thunk */
    calls = nativeExportCalls;
    name.Buffer = ordinal;
    name.Length = name.MaximumLength = sizeof(ordinal);
    CHECK(!lookup(&name) && nativeExportCalls == calls);
    name.Length = 1;
    CHECK(!lookup(&name) && nativeExportCalls == calls);
    name.Buffer = NULL;
    CHECK(!lookup(&name) && !lookup(NULL) && nativeExportCalls == calls);
    name.Buffer = exported;
    name.Length = name.MaximumLength = sizeof(exported);
    irql = DISPATCH_LEVEL;
    CHECK(!lookup(&name) && nativeExportCalls == calls);
    irql = PASSIVE_LEVEL;
}

static void version2000(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    LOOKUP lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    NTSTATUS (NTAPI *version)(WK_XP_VERSION *);
    NTSTATUS (NTAPI *verify)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS);
    WK_XP_VERSION_EX result;
    UNICODE_STRING name, verifyName;
    WK_TEST_SHARED_DATA savedSharedData = WkTestSharedUserData;
    RtlInitUnicodeString(&name, versionName);
    RtlInitUnicodeString(&verifyName, sRtlVerifyVersionInfo);

    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    WkW120SetOptions(0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(lookup(&name) == NULL);
    CHECK(lookup(&verifyName) == NULL);
    identity2000(lookup);
    nativeVersion = 1;
    CHECK(lookup(&name) == (PVOID)0x8C00);
    nativeVersion = 0;

    WkW120State = 0;
    WkW120SetOptions(1);
    noPsVersion = 1;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(lookup(&name) == NULL);
    CHECK(lookup(&verifyName) == NULL);
    noPsVersion = 0;
    WkW120State = 0;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    version = (NTSTATUS (NTAPI *)(WK_XP_VERSION *))lookup(&name);
    CHECK(version != NULL);
    verify = (NTSTATUS (NTAPI *)(const WK_XP_VERSION_EX *, ULONG, WK_XP_CONDITIONS))lookup(&verifyName);
    CHECK(verify != NULL);
    if (verify) {
        memset(&result, 0, sizeof(result));
        result.Basic.Size = sizeof(result);
        result.Basic.Build = 2195;
        CHECK(verify(&result, 4, 1U << 6) == STATUS_SUCCESS);
        versionBuild = 2196;
        CHECK(verify(&result, 4, 1U << 6) == (NTSTATUS)0xc0000059U);
        CHECK(verify(&result, 32, 1U << 15) == STATUS_NOT_SUPPORTED);
        CHECK(result.Basic.Build == 2195);
        versionBuild = 2195;
    }
    if (version) {
        result.Basic.Size = sizeof(result.Basic);
        versionCsdLength = 6;
        CHECK(version(&result.Basic) == STATUS_SUCCESS && result.Basic.Build == 2195);
        CHECK(result.Basic.Csd[2] == '4' && result.Basic.Csd[3] == 0);
        versionBuild = 2196;
        CHECK(version(&result.Basic) == STATUS_SUCCESS && result.Basic.Build == 2196);
        versionBuild = 2195;
        result.Basic.Size = sizeof(result);
        WkTestSharedUserData.ProductTypeIsValid = TRUE;
        WkTestSharedUserData.NtProductType = 3;
        WkTestSharedUserData.SuiteMask = 0x82;
        CHECK(version(&result.Basic) == STATUS_NOT_SUPPORTED);
        versionCsdLength = 0;
        CHECK(version(&result.Basic) == STATUS_SUCCESS);
        CHECK(result.ProductType == 3 && result.SuiteMask == 0x82 &&
              !result.ServicePackMajor && !result.ServicePackMinor);
        WkTestSharedUserData.NtProductType = 1;
        CHECK(version(&result.Basic) == STATUS_SUCCESS && result.ProductType == 1);
        WkTestSharedUserData.ProductTypeIsValid = FALSE;
        CHECK(version(&result.Basic) == STATUS_NOT_SUPPORTED);
        result.Basic.Size++;
        CHECK(version(&result.Basic) == STATUS_INVALID_PARAMETER);
    }
    WkTestSharedUserData = savedSharedData;
    WkW120State = 0;
    WkW120SetOptions(0);
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    heldIdentity98(lookup);
    WkW120State = 0;
    WkW120SetOptions(1);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    heldIdentity98(lookup);
    WkW120State = 0;
    WkW120SetOptions(0);
}

/* The 2000 path: the system's names first, then the supplement's 2000
 * names, an unknown name NULL, and the lookup's own name the supplement's
 * without asking the system. */
static void lookup2000(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    LOOKUP lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    static const char cx8Name[] = "ExfInterlockedCompareExchange64";
    WCHAR cx8Wide[sizeof(cx8Name)];
    UNICODE_STRING native, absent, self, override, below, belowHas, first, cx8;
    ULONG i;
    int seen = 0;
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    RtlInitUnicodeString(&native, sNative);
    RtlInitUnicodeString(&absent, sAbsent);
    RtlInitUnicodeString(&self, sLookup);
    RtlInitUnicodeString(&override, sOverride);
    RtlInitUnicodeString(&below, sBelow);
    RtlInitUnicodeString(&belowHas, sBelowHas);
    RtlInitUnicodeString(&first, sFirst);
    systemFaults = 0;
    CHECK(lookup(&native) == (PVOID)0x8800);
    CHECK(lookup(&absent) == NULL);
    /* A name below hal.dll's first name is asked only when every 2000
     * catalog has it: CmRegisterCallback answers NULL without asking. */
    systemLookups = 0;
    CHECK(lookup(&below) == NULL && systemLookups == 0);
    CHECK(lookup(&belowHas) == (PVOID)0x8900 && systemLookups == 1);
    CHECK(lookup(&first) == NULL && systemLookups == 2);
    below.Length -= sizeof(WCHAR);              /* cut short, still below */
    CHECK(lookup(&below) == NULL && systemLookups == 2);
    CHECK(systemFaults == 0);
    /* An override name answers the supplement's form before the system's. */
    CHECK(lookup(&override) == form("IoStartPacket"));
    CHECK(lookup(&override) != (PVOID)0x9900);
    systemLookups = 0;
    CHECK(lookup(&self) == (PVOID)lookup && systemLookups == 0);
    for (i = 0; i < sizeof(cx8Name); ++i)
        cx8Wide[i] = (WCHAR)cx8Name[i];
    RtlInitUnicodeString(&cx8, cx8Wide);
    CHECK(lookup(&cx8) == NULL && systemLookups == 0);  /* host CPU fixture has no CX8 */
    for (i = 0; i < WkW120Count && !seen; ++i)
        if (WkW120Table[i].In2000 == 1) {
            WCHAR wide[64];
            UNICODE_STRING own;
            ULONG j;
            for (j = 0; WkW120Table[i].Name[j] && j < 63; ++j)
                wide[j] = (WCHAR)WkW120Table[i].Name[j];
            wide[j] = 0;
            RtlInitUnicodeString(&own, wide);
            CHECK(lookup(&own) == W120Target[i] && W120Target[i] != NULL);
            seen = 1;
        }
    CHECK(seen);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
}

static void asDefault(void);

static void lookup(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    LOOKUP lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    static WK_W120_REGISTERED regs[] = {
        { "ntoskrnl.exe", "RegName", (PVOID)0x7000 },
        { "hal.dll", "AnotherReg", (PVOID)0x7100 },
        { "ntoskrnl.exe", "IoCreateNotificationEvent", NULL },
        { "ntoskrnl.exe", "IoCreateSynchronizationEvent", NULL },
        { "ntoskrnl.exe", "ZwDeleteValueKey", NULL },
        { "ntoskrnl.exe", "KeWaitForMutexObject", NULL },
        { "ntoskrnl.exe", "ExEnterCriticalRegionAndAcquireResourceExclusive", NULL },
        { "ntoskrnl.exe", "ExEnterCriticalRegionAndAcquireResourceShared", NULL },
        { "ntoskrnl.exe", "ExReleaseResourceAndLeaveCriticalRegion", NULL },
        { "ntoskrnl.exe", "IoReportTargetDeviceChangeAsynchronous", NULL },
    };
    ULONG i;
    UNICODE_STRING common;
    UNICODE_STRING reg;
    UNICODE_STRING reg2;
    UNICODE_STRING absent;
    UNICODE_STRING delay;
    static const WCHAR sDelay[] = {
        'K','e','D','e','l','a','y','E','x','e','c','u','t','i','o','n','T','h','r','e','a','d',0
    };
    RtlInitUnicodeString(&delay, sDelay);
    RtlInitUnicodeString(&common, sCommon);
    RtlInitUnicodeString(&reg, sReg);
    RtlInitUnicodeString(&reg2, sReg2);
    RtlInitUnicodeString(&absent, sAbsent);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    /* A system lookup given after the initialization is not taken: the 98
     * path stays (the address 0x1 would be called on the 2000 path). */
    WkW120SetSystemLookup((PVOID)0x1);
    CHECK(lookup(&common) == slotExFreePool);
    {
        PVOID saved = slotExFreePool;
        slotExFreePool = NULL;
        CHECK(lookup(&common) == slotHalExFreePool);
        slotExFreePool = saved;
    }
    /* Generic kernel lookup keeps the native delay address. The scoped
     * wrapper is available separately from the WKW120 export. */
    CHECK(lookup(&reg) == NULL);
    CHECK(slotDelay == (PVOID)KeDelayExecutionThread);
    CHECK(lookup(&delay) == slotDelay && form("KeDelayExecutionThread") != slotDelay);
    {
        static const WCHAR sAcquire[] = {
            'K','e','A','c','q','u','i','r','e','S','p','i','n','L','o','c','k',
            'R','a','i','s','e','T','o','S','y','n','c','h',0
        };
        UNICODE_STRING acquire;
        RtlInitUnicodeString(&acquire, sAcquire);
        CHECK(lookup(&acquire) == NULL);
    }
    {
        ULONG i;
        int seen = 0;
        for (i = 0; i < WkW120Count && !seen; ++i)
            if (WkW120Table[i].In2000 == 1) {
                WCHAR wide[64];
                UNICODE_STRING own;
                ULONG j;
                for (j = 0; WkW120Table[i].Name[j] && j < 63; ++j)
                    wide[j] = (WCHAR)WkW120Table[i].Name[j];
                wide[j] = 0;
                RtlInitUnicodeString(&own, wide);
                CHECK(lookup(&own) == NULL);
                seen = 1;
            }
        CHECK(seen);
    }
    /* Published after the initialization, as the VxD does; a second call
     * changes nothing. */
    for (i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        static const char exclusive[] = "ExEnterCriticalRegionAndAcquireResourceExclusive";
        static const char shared[] = "ExEnterCriticalRegionAndAcquireResourceShared";
        WCHAR wide[64];
        UNICODE_STRING name;
        ULONG j;
        if (strcmp(regs[i].Name, exclusive) && strcmp(regs[i].Name, shared) &&
            strcmp(regs[i].Name, "ExReleaseResourceAndLeaveCriticalRegion") &&
            strcmp(regs[i].Name, "IoReportTargetDeviceChangeAsynchronous")) continue;
        for (j = 0; regs[i].Name[j]; ++j)
            wide[j] = (WCHAR)regs[i].Name[j];
        wide[j] = 0;
        RtlInitUnicodeString(&name, wide);
        CHECK(lookup(&name) == NULL);
    }
    for (i = 2; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        regs[i].Address = form(regs[i].Name);
        CHECK(regs[i].Address != NULL);
    }
    WkW120SetRegisteredLevel(regs, sizeof(regs) / sizeof(regs[0]), 0);
    WkW120SetRegisteredLevel(regs, 1, 0);
    for (i = 2; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        WCHAR wide[64];
        UNICODE_STRING name;
        ULONG j;
        for (j = 0; regs[i].Name[j]; ++j)
            wide[j] = (WCHAR)regs[i].Name[j];
        wide[j] = 0;
        RtlInitUnicodeString(&name, wide);
        if (!strcmp(regs[i].Name, "IoReportTargetDeviceChangeAsynchronous")) {
            CHECK(lookup(&name) == NULL);    /* even with a published address */
            bindImageHold();
            CHECK(lookup(&name) == NULL);
            WkW120State = 0;
            WkW120SetOptions(1);
            asDefault();
            CHECK(lookup(&name) == regs[i].Address);
            slotReportTarget = NULL;
            CHECK(lookup(&name) == NULL);
            slotReportTarget = (PVOID)reportTarget;
            unbindImageHold();
            CHECK(lookup(&name) == NULL);
            WkW120State = 0;
            WkW120SetOptions(0);
            asDefault();
        } else {
            CHECK(lookup(&name) == regs[i].Address);
        }
    }
    CHECK(lookup(&common) == slotExFreePool);
    CHECK(lookup(&reg) == (PVOID)0x7000);
    CHECK(lookup(&reg2) == (PVOID)0x7100);
    CHECK(lookup(&absent) == NULL);
}

static void initCompleter(void)
{
    WkW120InitStatus = STATUS_SUCCESS;
    WkW120State = 2;
    initDelay = NULL;
}

static void initStates(void)
{
    /* lookup98 installed a native resolver before this test. */
    WkW120InitStatus = STATUS_UNSUCCESSFUL;
    WkW120State = 1;
    initDelay = initCompleter;
    CHECK(WkW120Initialize() == STATUS_SUCCESS && !initDelay);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    WkW120State = 3;
    initDelay = initCompleter;
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL && initDelay == initCompleter);
    initDelay = NULL;
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

static PKINTERRUPT lastIrq;
static volatile int irqFreeDone;
static void *irqFreeFn(void *unused)
{
    (void)unused;
    irqFreeDone = 0;
    ((VOID (NTAPI *)(PKINTERRUPT))form("IoDisconnectInterrupt"))(lastIrq);
    irqFreeDone = 1;
    return NULL;
}

/* A service routine that takes the interrupt's spin lock by the object it
 * is called with, as a DPC it queued would, and notes the level reached. */
static KIRQL isrLevel;
static PVOID isrContext;
static int isrCalls;
static BOOLEAN isrTakesLock(PKINTERRUPT interrupt, PVOID context)
{
    typedef KIRQL (NTAPI *ACQUIRE)(PKINTERRUPT);
    typedef VOID (NTAPI *RELEASE)(PKINTERRUPT, KIRQL);
    KIRQL old;
    ++isrCalls;
    isrContext = context;
    irql = 0;
    old = ((ACQUIRE)form("KeAcquireInterruptSpinLock"))(interrupt);
    isrLevel = irql;
    ((RELEASE)form("KeReleaseInterruptSpinLock"))(interrupt, old);
    return TRUE;
}

/* The reader's hook: once armed, the held disconnect is let finish between
 * a reader's reading of a record's objects and its second reading of the
 * state. */
extern void (*WkW120IrqFindHook)(void);
static int findHookArmed;
static void finishHeldDisconnect(void)
{
    if (!findHookArmed) return;
    findHookArmed = 0;
    __atomic_store_n(&disconnectGo, 1, __ATOMIC_SEQ_CST);
    while (!__atomic_load_n(&irqFreeDone, __ATOMIC_SEQ_CST)) sched_yield();
}

static void interruptTable(void)
{
    typedef NTSTATUS (NTAPI *CONNECT)(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID, PKSPIN_LOCK,
        ULONG, KIRQL, KIRQL, KINTERRUPT_MODE, BOOLEAN, KAFFINITY, BOOLEAN);
    typedef VOID (NTAPI *DISCONNECT)(PKINTERRUPT);
    typedef KIRQL (NTAPI *ACQUIRE)(PKINTERRUPT);
    CONNECT connect = (CONNECT)form("IoConnectInterrupt");
    DISCONNECT disconnect = (DISCONNECT)form("IoDisconnectInterrupt");
    ACQUIRE acquire = (ACQUIRE)form("KeAcquireInterruptSpinLock");
    KIRQL entryIrql = irql;
    PKINTERRUPT a = NULL, b = NULL;
    pthread_t t;

    CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);
    /* A connect adds a record, found by its interrupt object. */
    CHECK(connect(&a, NULL, NULL, NULL, 0, 0, 8, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    CHECK(WkW120IrqCount == 1 && WkW120Irqs != NULL);
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 8);                          /* raised to the recorded level */
    /* A second interrupt, its own record. */
    CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    CHECK(WkW120IrqCount == 2);

    /* A disconnect while another record is read: b's record is marked free
     * but not freed while a is live. */
    disconnect(b);
    CHECK(WkW120IrqCount == 2 && WkW120Irqs != NULL);
    irql = 0;
    (void)acquire(b);
    CHECK(irql == 0);                          /* b no longer answers */
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 8);                          /* a still answers */

    /* No free while a reader is in flight: the last disconnect unlinks the
     * table, waits for the reader count, then frees. */
    WK_STORE(&WkW120IrqReaders, 1);
    lastIrq = a;
    irqFreeDone = 0;
    pthread_create(&t, NULL, irqFreeFn, NULL);
    while (WK_LOAD_PTR(&WkW120Irqs) != NULL) sched_yield();
    {   /* time for a free that does not wait to happen */
        int y;
        for (y = 0; y < 20000; ++y) sched_yield();
    }
    CHECK(WkW120IrqCount == 2 && irqFreeDone == 0);   /* unlinked, not yet freed */
    WK_STORE(&WkW120IrqReaders, 0);
    pthread_join(t, NULL);
    CHECK(irqFreeDone == 1 && WkW120IrqCount == 0 && WkW120Irqs == NULL);

    /* Two disconnects: a is held inside the system's disconnect, and b's
     * disconnect, the last other record, must not free a's record, whose
     * lock the system's interrupt object still holds; a's record still
     * answers. Once a's system disconnect returns, both are freed. */
    a = b = NULL;
    CHECK(connect(&a, NULL, NULL, NULL, 0, 0, 8, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    CHECK(WkW120IrqCount == 2);
    holdDisconnect = a;
    disconnectHeld = disconnectGo = 0;
    lastIrq = a;
    irqFreeDone = 0;
    pthread_create(&t, NULL, irqFreeFn, NULL);
    while (!__atomic_load_n(&disconnectHeld, __ATOMIC_SEQ_CST)) sched_yield();
    disconnect(b);
    CHECK(WkW120IrqCount == 2 && WkW120Irqs != NULL && irqFreeDone == 0);
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 8);                          /* a still answers */
    __atomic_store_n(&disconnectGo, 1, __ATOMIC_SEQ_CST);
    pthread_join(t, NULL);
    holdDisconnect = NULL;
    CHECK(irqFreeDone == 1 && WkW120IrqCount == 0 && WkW120Irqs == NULL);

    /* a held connected while b is connected and disconnected again and
     * again: b's free record is taken again, the table stays at two, and a
     * still answers. A connect the system refuses leaves the table so. */
    {
        int cycle, slot;
        a = NULL;
        CHECK(connect(&a, NULL, NULL, NULL, 0, 0, 8, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        slot = (int)(a - fakeInterrupts);
        for (cycle = 0; cycle < 100; ++cycle) {
            fakeInterruptNext = slot + 1;      /* never a's object */
            b = NULL;
            CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
            disconnect(b);
        }
        CHECK(WkW120IrqCount == 2);
        fakeInterruptNext = slot + 1;
        connectStatus = STATUS_UNSUCCESSFUL;
        CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_UNSUCCESSFUL);
        connectStatus = STATUS_SUCCESS;
        CHECK(WkW120IrqCount == 2);
        irql = 0;
        (void)acquire(b);
        CHECK(irql == 0);                      /* the refused connect not answered */
        irql = 0;
        (void)acquire(a);
        CHECK(irql == 8);
        disconnect(a);
        CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);
    }

    /* The service routine run inside the system's connect, before the
     * object is given back: the driver's routine gets its own context, and
     * the lock it takes by its object raises to the recorded level. */
    a = NULL;
    isrCalls = 0;
    isrLevel = 0;
    interruptEarly = 1;
    CHECK(connect(&a, isrTakesLock, (PVOID)0x5150, NULL, 0, 0, 7, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    interruptEarly = 0;
    CHECK(isrCalls == 1 && isrContext == (PVOID)0x5150 && isrLevel == 7);
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 7);
    disconnect(a);
    CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);

    /* A connection of two objects, the routine run with the second
     * processor's: the lock taken by either object raises to the recorded
     * level, the object connect returned stays the connection's, and its
     * disconnect frees the record. */
    a = NULL;
    isrCalls = 0;
    isrLevel = 0;
    fakeInterruptNext = 0;
    interruptEarly = 2;
    CHECK(connect(&a, isrTakesLock, (PVOID)0x5151, NULL, 0, 0, 6, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
    interruptEarly = 0;
    CHECK(a == &fakeInterrupts[0] && isrCalls == 1 && isrLevel == 6);
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 6);
    irql = 0;
    (void)acquire(&fakeInterrupts[1]);
    CHECK(irql == 6);
    /* An interrupt on a third processor after the connect returned: its
     * object answers too, and the connection's own still does. */
    (void)connectedRoutine(&fakeInterrupts[2], connectedContext);
    CHECK(isrCalls == 2 && isrLevel == 6);
    irql = 0;
    (void)acquire(a);
    CHECK(irql == 6);
    disconnect(a);
    CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);

    /* An address given again while its old record is still held: b's
     * disconnect is held inside the system's call, its record at the head,
     * and a new connect takes the free record behind it and is given b's
     * address, its service routine running inside the connect. The lock
     * taken by that address is the new connection's. */
    {
        PKINTERRUPT c = NULL, old;
        fakeInterruptNext = 0;
        a = b = NULL;
        CHECK(connect(&a, NULL, NULL, NULL, 0, 0, 8, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        disconnect(a);                          /* a's record, behind b's, free */
        CHECK(WkW120IrqCount == 2);
        holdDisconnect = b;
        disconnectHeld = disconnectGo = 0;
        lastIrq = b;
        irqFreeDone = 0;
        pthread_create(&t, NULL, irqFreeFn, NULL);
        while (!__atomic_load_n(&disconnectHeld, __ATOMIC_SEQ_CST)) sched_yield();
        old = b;
        fakeInterruptNext = (int)(old - fakeInterrupts);  /* b's address again */
        isrCalls = 0;
        isrLevel = 0;
        interruptEarly = 1;
        CHECK(connect(&c, isrTakesLock, NULL, NULL, 0, 0, 5, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        interruptEarly = 0;
        CHECK(c == old && isrCalls == 1 && isrLevel == 5);
        CHECK(WkW120IrqCount == 2);
        __atomic_store_n(&disconnectGo, 1, __ATOMIC_SEQ_CST);
        pthread_join(t, NULL);
        holdDisconnect = NULL;
        irql = 0;
        (void)acquire(c);
        CHECK(irql == 5);
        disconnect(c);
        CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);

        /* The same, but the held disconnect ends while the new connection's
         * routine is reading the old record: between its reading of the
         * record's objects and its second reading of the state. */
        fakeInterruptNext = 0;
        a = b = c = NULL;
        CHECK(connect(&a, NULL, NULL, NULL, 0, 0, 8, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        CHECK(connect(&b, NULL, NULL, NULL, 0, 0, 9, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        disconnect(a);
        holdDisconnect = b;
        disconnectHeld = disconnectGo = 0;
        lastIrq = b;
        irqFreeDone = 0;
        pthread_create(&t, NULL, irqFreeFn, NULL);
        while (!__atomic_load_n(&disconnectHeld, __ATOMIC_SEQ_CST)) sched_yield();
        old = b;
        fakeInterruptNext = (int)(old - fakeInterrupts);
        isrCalls = 0;
        isrLevel = 0;
        findHookArmed = 1;
        WkW120IrqFindHook = finishHeldDisconnect;
        interruptEarly = 1;
        CHECK(connect(&c, isrTakesLock, NULL, NULL, 0, 0, 5, 0, FALSE, 0, FALSE) == STATUS_SUCCESS);
        interruptEarly = 0;
        WkW120IrqFindHook = NULL;
        CHECK(findHookArmed == 0 && irqFreeDone == 1);
        CHECK(c == old && isrCalls == 1 && isrLevel == 5);
        pthread_join(t, NULL);
        holdDisconnect = NULL;
        irql = 0;
        (void)acquire(c);
        CHECK(irql == 5);
        disconnect(c);
        CHECK(WkW120IrqCount == 0 && WkW120Irqs == NULL);
    }
    irql = entryIrql;
}

static void mdlAdvance(void)
{
    typedef NTSTATUS (NTAPI *ADVANCE)(PMDL, ULONG);
    ADVANCE advance = (ADVANCE)form("MmAdvanceMdl");
    PMDL mdl;
    PFN_NUMBER *frames;
    ULONG i;
    static const char *const notOwn[] = { "MmUnlockPages", "MmUnmapLockedPages", "IoFreeMdl" };

    /* The system's MDL names stay the system's: the supplement keeps no
     * record of an advanced MDL for them to restore. */
    for (i = 0; i < sizeof(notOwn) / sizeof(notOwn[0]); ++i) {
        ULONG j;
        int found = 0;
        for (j = 0; j < WkW120Count; ++j)
            if (!strcmp(WkW120Table[j].Name, notOwn[i]))
                found = 1;
        CHECK(!found);
    }

    /* A foreign probe lock cannot lose pages during native completion.
     * Within-page advances preserve its page count and PFN list. */
    mdl = calloc(1, sizeof(MDL) + 3 * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->StartVa = (PVOID)0x4000;
    mdl->ByteCount = 3 * PAGE_SIZE;
    frames = (PFN_NUMBER *)(mdl + 1);
    frames[0] = 0x1000; frames[1] = 0x1001; frames[2] = 0x1002;
    CHECK(advance(mdl, PAGE_SIZE) == STATUS_NOT_SUPPORTED);
    CHECK(advance(mdl, 0) == STATUS_SUCCESS);
    CHECK(mdl->StartVa == (PVOID)0x4000 && mdl->ByteOffset == 0 && mdl->ByteCount == 3 * PAGE_SIZE);
    CHECK(advance(mdl, 0x100) == STATUS_SUCCESS);
    CHECK(mdl->StartVa == (PVOID)0x4000 && mdl->ByteOffset == 0x100 &&
          mdl->ByteCount == 3 * PAGE_SIZE - 0x100);
    CHECK(frames[0] == 0x1000 && frames[1] == 0x1001 && frames[2] == 0x1002);
    CHECK(advance(mdl, 3 * PAGE_SIZE) == STATUS_INVALID_PARAMETER_2);
    CHECK(advance(mdl, 3 * PAGE_SIZE - 0x100) == STATUS_INVALID_PARAMETER_2);
    CHECK(mdl->StartVa == (PVOID)0x4000 && mdl->ByteOffset == 0x100 &&
          mdl->ByteCount == 3 * PAGE_SIZE - 0x100);
    CHECK(mdl->MdlFlags == MDL_PAGES_LOCKED && mdl->MappedSystemVa == NULL);
    CHECK(frames[0] == 0x1000 && frames[1] == 0x1001 && frames[2] == 0x1002);
    free(mdl);

    /* An MDL mapped to a system address: refused, unchanged. */
    mdl = calloc(1, sizeof(MDL) + 2 * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED | MDL_MAPPED_TO_SYSTEM_VA;
    mdl->StartVa = (PVOID)0x4000;
    mdl->ByteCount = 2 * PAGE_SIZE;
    mdl->MappedSystemVa = (PVOID)0x80004000;
    frames = (PFN_NUMBER *)(mdl + 1);
    frames[0] = 0x2000; frames[1] = 0x2001;
    CHECK(advance(mdl, PAGE_SIZE) == STATUS_NOT_SUPPORTED);
    CHECK(mdl->StartVa == (PVOID)0x4000 && mdl->ByteCount == 2 * PAGE_SIZE &&
          mdl->MappedSystemVa == (PVOID)0x80004000);
    CHECK(frames[0] == 0x2000 && frames[1] == 0x2001);

    /* A nonpaged pool MDL keeps its original MappedSystemVa on XP. */
    mdl->MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    CHECK(advance(mdl, 0x10) == STATUS_SUCCESS);
    CHECK(mdl->MappedSystemVa == (PVOID)0x80004000 && mdl->ByteOffset == 0x10 &&
          mdl->ByteCount == 2 * PAGE_SIZE - 0x10);
    free(mdl);
}

/* The 2000 override groups' forms are the thunks' targets on 2000 only (on
 * the 98 family the section 4.4 names take their approximation): their
 * checks run with the supplement initialized as the 2000 stub initializes
 * it, and the default state is restored after them. */
static void as2000(void)
{
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

static void asDefault(void)
{
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

static void targetComplete(PVOID context)
{
    (void)context;
    ++targetCallbacks;
}

static void nativeEjectLookup(void)
{
    static const WCHAR name[] = {
        'I','o','R','e','q','u','e','s','t','D','e','v','i','c','e','E','j','e','c','t',0
    };
    extern VOID NTAPI WkW120SetNativeEject(PVOID);
    PVOID (NTAPI *lookup)(PUNICODE_STRING) = form("MmGetSystemRoutineAddress");
    UNICODE_STRING eject;

    WkW120State = 0;
    WkW120SetOptions(0);
    asDefault();
    RtlInitUnicodeString(&eject, name);
    CHECK(lookup(&eject) == NULL);
    WkW120SetNativeEject((PVOID)0x9500);
    CHECK(lookup(&eject) == (PVOID)0x9500);
    WkW120SetNativeEject(NULL);
    CHECK(lookup(&eject) == NULL);
}

static void targetChange98(void)
{
    typedef NTSTATUS (NTAPI *REPORT)(PDEVICE_OBJECT, PVOID, PDEVICE_CHANGE_COMPLETE_CALLBACK, PVOID);
    static const char name[] = "IoReportTargetDeviceChangeAsynchronous";
    static const WCHAR targetName[] = {
        'I','o','R','e','p','o','r','t','T','a','r','g','e','t','D','e','v','i','c','e',
        'C','h','a','n','g','e','A','s','y','n','c','h','r','o','n','o','u','s',0
    };
    extern unsigned NTAPI WkW120CanSupply98(const char *);
    PVOID (NTAPI *lookup)(PUNICODE_STRING) = form("MmGetSystemRoutineAddress");
    UNICODE_STRING target;
    REPORT report;
    TARGET_DEVICE_CUSTOM_NOTIFICATION message = {0};
    COUNTED_DRIVER driver = {0};
    ULONG extension[3] = {0, 0, 7};
    DEVICE_OBJECT *pdo = makeDevice();
    unsigned fixed = offsetof(TARGET_DEVICE_CUSTOM_NOTIFICATION, CustomDataBuffer);
    ULONG guid;
    int refusal;
    unsigned freed;

    WkW120State = 0;
    WkW120SetOptions(0);
    asDefault();
    RtlInitUnicodeString(&target, targetName);
    CHECK(lookup(&target) == NULL);
    report = form(name);
    CHECK(report != NULL);
    if (!report) {
        freeDevice(pdo);
        return;
    }
    bindImageHold();
    CHECK(!WkW120CanSupply98(name) && lookup(&target) == NULL);
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_NOT_SUPPORTED);
    unbindImageHold();
    WkW120State = 0;
    WkW120SetOptions(2);
    asDefault();
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_NOT_SUPPORTED);
    CHECK(!WkW120CanSupply98(name) && lookup(&target) == NULL);
    bindImageHold();
    CHECK(WkW120CanSupply98(name) && lookup(&target) == NULL);
    imageReset(pdo);
    targetReports = targetCallbacks = 0;
    pdo->Type = IO_TYPE_DEVICE;
    pdo->DriverObject = &driver.Driver;
    driver.Driver.Type = IO_TYPE_DRIVER;
    driver.Driver.DriverInit = (PVOID)0x71;
    pdo->DeviceObjectExtension = (PVOID)extension;
    message.Size = (USHORT)(fixed + 1);
    message.Version = 7;
    message.FileObject = &targetFile;
    message.NameBufferOffset = targetNameOffset = -1;
    message.CustomDataBuffer[0] = 0x5a;
    batchWork = 1;
    workHead = workTail = 0;

    /* The supplement rejects clearly invalid pointers before inspecting a
     * native device extension. An actual device with no devnode stops. */
    bugCheckAllowed = 1;
    {
        int previous = bugChecks;
        CHECK(report(NULL, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
        pdo->Type = IO_TYPE_DRIVER;
        CHECK(report(pdo, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
        pdo->Type = IO_TYPE_DEVICE;
        pdo->DeviceObjectExtension = NULL;
        CHECK(report(pdo, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
        pdo->DeviceObjectExtension = (PVOID)extension;
        CHECK(bugChecks == previous);
    }
    bugCheckAllowed = 0;
    extension[2] = 0;
    xpTerminalArmed = 1;
    if (!setjmp(xpTerminal)) {
        (void)report(pdo, &message, NULL, NULL);
        CHECK(0);
    } else {
        CHECK(xpStopCode == 0xCA && xpStopParameters[0] == 2 && xpStopParameters[1] == (ULONG_PTR)pdo);
        CHECK(xpStopParameters[2] == 0 && xpStopParameters[3] == 0);
    }
    xpTerminalArmed = 0;
    extension[2] = 7;
    CHECK(report(pdo, NULL, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
    message.Size = (USHORT)(fixed - 1);
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
    message.Size = (USHORT)(fixed + 1);
    message.NameBufferOffset = 2;
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
    message.NameBufferOffset = -1;
    message.Event = targetEvent;
    for (guid = 0xcb3a4006; guid <= 0xcb3a4008; ++guid) {
        message.Event.Data1 = guid;
        CHECK(report(pdo, &message, NULL, NULL) == STATUS_INVALID_DEVICE_REQUEST);
    }
    message.Event.Data1 = 0xcb3a4010;
    slotReportTarget = NULL;
    CHECK(!WkW120CanSupply98(name) && lookup(&target) == NULL);
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_NOT_SUPPORTED);
    slotReportTarget = (PVOID)reportTarget;
    poolFails = 1;
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    poolFails = 0;
    /* Refuse both unavailable and zero-count images before attempting a hold. */
    for (refusal = -2; refusal <= -1; ++refusal) {
        imageReset(pdo);
        imageBindAnswer = refusal;
        freed = poolFrees;
        CHECK(report(pdo, &message, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(imageBinds == 1 && imagePassive && !imageHoldAttempts);
        CHECK(!workTail && !refs(pdo) && poolFrees == freed + 1);
    }

    /* A failed hold leaves no PDO reference, queued work, or owed free. */
    imageReset(pdo);
    imageRefuseHold = 1;
    freed = poolFrees;
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(imageBinds == 1 && imageHoldAttempts == 1 && !imageHolds && !imageReleases);
    CHECK(!workTail && !refs(pdo) && !imagesHeld && !imageOwed && !imageFrees);
    CHECK(poolFrees == freed + 1);

    /* Without DriverInit there is no image to hold. */
    imageReset(pdo);
    driver.Driver.DriverInit = NULL;
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_PENDING);
    CHECK(workTail == 1 && refs(pdo) == 1 && !imageBinds && !imageHoldAttempts);
    if (workTail == 1) runNextWork();
    CHECK(targetReports == 1 && !refs(pdo) && !imageReleases && !imageFrees);
    driver.Driver.DriverInit = (PVOID)0x71;

    imageReset(pdo);
    workHead = workTail = 0;
    targetReports = 0;

    irql = DISPATCH_LEVEL;
    CHECK(report(pdo, &message, targetComplete, pdo) == STATUS_NOT_SUPPORTED);
    CHECK(!workTail && !refs(pdo) && !imageBinds && !targetCallbacks);
    message.NameBufferOffset = targetNameOffset = 1;
    CHECK(report(pdo, &message, NULL, pdo) == STATUS_PENDING);
    CHECK(workTail == 1 && refs(pdo) == 1 && imagesHeld == 1 && !targetReports);
    CHECK(imageBinds == 1 && !imagePassive && heldImage == (PVOID)0x71);
    imageBase = 0;
    memset(&message, 0, sizeof(message));
    irql = PASSIVE_LEVEL;
    if (workTail == 1) {
        CHECK(pendingWork[0].Type == DelayedWorkQueue);
        runNextWork();
    }
    CHECK(targetReports == 1 && !targetCallbacks && refs(pdo) == 0);
    CHECK(imageReleases == 1 && imageRefsAtRelease == 0 && !imagesHeld);
    CHECK(imageFrees == 1 && imageDrains == 1 && !imageOwed && workTail == 1);
    imageReset(pdo);
    workHead = workTail = 0;
    targetReports = 0;
    message.Size = (USHORT)(fixed + 1);
    message.Version = 7;
    message.Event = targetEvent;
    message.FileObject = &targetFile;
    message.NameBufferOffset = targetNameOffset;
    message.CustomDataBuffer[0] = 0x5a;
    CHECK(report(pdo, &message, NULL, NULL) == STATUS_PENDING);
    CHECK(workTail == 1 && imagesHeld == 1 && imageBinds == 1 && imagePassive);
    imageBase = 0;
    if (workTail == 1) runNextWork();
    CHECK(targetReports == 1 && !refs(pdo));
    CHECK(imageReleases == 1 && imageRefsAtRelease == 0 && !imagesHeld);
    CHECK(imageFrees == 1 && imageDrains == 1 && !imageOwed && workTail == 1);
    batchWork = 0;
    unbindImageHold();
    freeDevice(pdo);
    WkW120State = 0;
    WkW120SetOptions(0);
    asDefault();
}

static PDEVICE_OBJECT ownedQueue;
static int ownedStarts, ownedCancels;
static VOID NTAPI queueStarted(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == ownedQueue && device->CurrentIrp == irp);
    CHECK(irql == DISPATCH_LEVEL && !irp->CancelRoutine);
    ++ownedStarts;
}

static VOID NTAPI queueCancelled(PDEVICE_OBJECT device, PIRP irp)
{
    BOOLEAN (NTAPI *remove)(PKDEVICE_QUEUE, PKDEVICE_QUEUE_ENTRY) = form("KeRemoveEntryDeviceQueue");
    CHECK(device == ownedQueue && irp->Cancel && irp->CancelRoutine == NULL);
    CHECK(remove(&device->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry));
    IoReleaseCancelSpinLock(irp->CancelIrql);
    ++ownedCancels;
}

static void ownedQueueFamily(void)
{
    extern PVOID WkW120PrivateIo(const char *);
    typedef NTSTATUS (NTAPI *CREATE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, DEVICE_TYPE, ULONG,
        BOOLEAN, PDEVICE_OBJECT *);
    typedef VOID (NTAPI *ATTRS)(PDEVICE_OBJECT, BOOLEAN, BOOLEAN);
    typedef VOID (NTAPI *START)(PDEVICE_OBJECT, PIRP, PULONG, PDRIVER_CANCEL);
    typedef VOID (NTAPI *NEXT)(PDEVICE_OBJECT, BOOLEAN, ULONG);
    typedef VOID (NTAPI *DELETE)(PDEVICE_OBJECT);
    typedef BOOLEAN (NTAPI *CANCEL)(PIRP);
    DRIVER_OBJECT driver = {0};
    IRP requests[4] = {0};
    IO_STACK_LOCATION stack = {0};
    ULONG low = 3, high = 9;
    CREATE create;
    ATTRS attrs;
    START start;
    NEXT next;
    DELETE retire;
    CANCEL cancel;
    PDEVICE_OBJECT foreign = makeDevice();

    CHECK(WkW120PrivateIo("IoStartPacket") == NULL); /* native 2000 path */
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(1);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    create = (CREATE)WkW120PrivateIo("IoCreateDevice");
    attrs = (ATTRS)WkW120PrivateIo("IoSetStartIoAttributes");
    start = (START)WkW120PrivateIo("IoStartPacket");
    next = (NEXT)WkW120PrivateIo("IoStartNextPacketByKey");
    retire = (DELETE)WkW120PrivateIo("IoDeleteDevice");
    cancel = (CANCEL)WkW120PrivateIo("IoCancelIrp");
    CHECK(create && attrs && start && next && retire && cancel);
    if (!create || !attrs || !start || !next || !retire || !cancel) { freeDevice(foreign); return; }

    driver.DriverStartIo = queueStarted;
    foreign->DriverObject = &driver;
    start(foreign, &requests[0], NULL, queueCancelled);
    CHECK(!foreign->CurrentIrp && !ownedStarts);
    freeDevice(foreign);

    CHECK(create(&driver, 0, NULL, 0, 0, FALSE, &ownedQueue) == STATUS_SUCCESS);
    attrs(ownedQueue, FALSE, TRUE);
    attrs(ownedQueue, FALSE, FALSE);
    start(ownedQueue, &requests[0], NULL, queueCancelled);
    CHECK(ownedStarts == 1 && !cancel(&requests[0]));
    stack.DeviceObject = ownedQueue;
    requests[1].Tail.Overlay.CurrentStackLocation = &stack;
    start(ownedQueue, &requests[1], &low, queueCancelled);
    CHECK(requests[1].CancelRoutine == queueCancelled && cancel(&requests[1]));
    CHECK(ownedCancels == 1);
    start(ownedQueue, &requests[2], &low, queueCancelled);
    start(ownedQueue, &requests[3], &high, queueCancelled);
    next(ownedQueue, TRUE, 8);
    CHECK(ownedQueue->CurrentIrp == &requests[3] && !cancel(&requests[3]));
    next(ownedQueue, TRUE, 8);
    CHECK(ownedQueue->CurrentIrp == &requests[2] && ownedStarts == 3);
    next(ownedQueue, TRUE, 0);
    retire(ownedQueue);
    start(ownedQueue, &requests[1], NULL, NULL);
    CHECK(!ownedQueue->CurrentIrp && ownedStarts == 3);
    freeDevice(ownedQueue);
    as2000();
}

static void errorLog(void)
{
    typedef PVOID (NTAPI *ALLOCATE)(PVOID, UCHAR);
    typedef VOID (NTAPI *CONSUME)(PVOID);
    ALLOCATE allocate = (ALLOCATE)form("IoAllocateErrorLogEntry");
    CONSUME discard = (CONSUME)form("IoFreeErrorLogEntry");
    CONSUME write = (CONSUME)form("IoWriteErrorLogEntry");
    DEVICE_OBJECT *object = makeDevice();
    unsigned frees = poolFrees, nullFrees = poolNullFrees;
    int allocations, writes;
    PUCHAR native, first, second, quota[52];
    long driverStorage[1 + (sizeof(DRIVER_OBJECT) + sizeof(long) - 1) / sizeof(long)] = {0};
    PDRIVER_OBJECT driver = (PDRIVER_OBJECT)(driverStorage + 1);
    unsigned i;
    object->Type = 3;

    native = IoAllocateErrorLogEntry(object, sizeof(IO_ERROR_LOG_PACKET));
    CHECK(native != NULL);
    if (!native) { freeDevice(object); return; }
    memset(native, 0x5a, sizeof(IO_ERROR_LOG_PACKET));
    allocations = logAllocations;
    writes = logWrites;

    watchSpinLock = 1;
    irql = DISPATCH_LEVEL;
    CHECK(!allocate(object, 0));
    CHECK(!allocate(object, sizeof(IO_ERROR_LOG_PACKET) - 1));
    CHECK(!allocate(object, ERROR_LOG_MAXIMUM_SIZE + 1));
    poolFails = 1;
    CHECK(!allocate(object, sizeof(IO_ERROR_LOG_PACKET)));
    poolFails = 0;
    discard(NULL);
    discard(native);
    write(NULL);
    write(native);
    CHECK(refs(object) == 0 && poolFrees == frees && poolNullFrees == nullFrees);
    CHECK(logAllocations == allocations && logWrites == writes);
    CHECK(native[0] == 0x5a && native[sizeof(IO_ERROR_LOG_PACKET) - 1] == 0x5a);

    poolPoison = 1;
    first = allocate(object, sizeof(IO_ERROR_LOG_PACKET));
    second = allocate(object, ERROR_LOG_MAXIMUM_SIZE);
    poolPoison = 0;
    CHECK(first && second);
    if (first && second) {
        CHECK(refs(object) == 2);
        discard(first + 1);
        CHECK(refs(object) == 2 && poolFrees == frees);
        discard(first);                 /* remove a packet behind the head */
        discard(first);
        write(first);
        CHECK(refs(object) == 1 && poolFrees == frees + 1);
        CHECK(logAllocations == allocations && logWrites == writes);
        for (i = 0; i < ERROR_LOG_MAXIMUM_SIZE; ++i)
            CHECK(second[i] == 0);
        memset(second, 0xb6, ERROR_LOG_MAXIMUM_SIZE);
        write(second);
        discard(second);
        CHECK(refs(object) == 0 && poolFrees == frees + 2);
        CHECK(logAllocations == allocations + 1 && logWrites == writes + 1);
        CHECK(logObject == object && logSize == ERROR_LOG_MAXIMUM_SIZE);
        for (i = 0; i < ERROR_LOG_MAXIMUM_SIZE; ++i)
            CHECK(logWritten[i] == 0xb6);
    } else {
        discard(first);
        discard(second);
    }

    first = allocate(object, sizeof(IO_ERROR_LOG_PACKET));
    CHECK(first && refs(object) == 1);
    frees = poolFrees;
    allocations = logAllocations;
    writes = logWrites;
    logAllocationFails = 1;
    write(first);
    logAllocationFails = 0;
    discard(first);
    CHECK(refs(object) == 0 && poolFrees == frees + 1);
    CHECK(logAllocations == allocations + 1 && logWrites == writes);
    for (i = 0; i < 52; ++i) {
        quota[i] = allocate(object, 0x30);
        CHECK(quota[i] != NULL);
    }
    CHECK(!allocate(object, 0x30));
    discard(quota[0]);
    quota[0] = allocate(object, 0x30);
    CHECK(quota[0] != NULL);
    for (i = 0; i < 52; ++i) discard(quota[i]);
    CHECK(refs(object) == 0);
    CHECK(!allocate(NULL, 0x30));
    object->Type = 5;
    CHECK(!allocate(object, 0x30));
    object->Type = 3;
    object->DriverObject = driver;
    first = allocate(object, 0x30);
    CHECK(first && refs(object) == 1 && refs(driver) == 1);
    discard(first);
    CHECK(refs(object) == 0 && refs(driver) == 0);
    driver->Type = 4;
    first = allocate(driver, 0x30);
    CHECK(first && refs(driver) == 1);
    discard(first);
    CHECK(refs(driver) == 0);
    object->Type = 4;
    discard(allocate(object, 0x30));
    CHECK(refs(object) == 0);
    CHECK(!heldSpinLock && irql == DISPATCH_LEVEL);
    watchSpinLock = 0;
    irql = PASSIVE_LEVEL;
    free(native);
    freeDevice(object);
}

typedef struct {
    struct IInterruptSync Interface;
    PKINTERRUPT Interrupt;
} PORTCLS_OBJECT;

static PINTERRUPTSYNC factoryResult, syncExpectedSelf;
static int syncCalls, syncNativeCalls, syncReleases;
static int syncContext, syncOuter, syncResources;
static NTSTATUS factoryStatus;

static NTSTATUS NTAPI syncRoutine(PINTERRUPTSYNC self, PVOID context)
{
    ++syncCalls;
    CHECK(self == syncExpectedSelf && context == &syncContext);
    CHECK(heldSpinLock && irql == DISPATCH_LEVEL);
    return STATUS_INVALID_PARAMETER;
}

static NTSTATUS NTAPI syncNativeCall(PINTERRUPTSYNC self, PINTERRUPTSYNCROUTINE routine, PVOID context)
{
    ++syncNativeCalls;
    CHECK(self == syncExpectedSelf && routine == syncRoutine && context == &syncContext);
    CHECK(!heldSpinLock && irql == DISPATCH_LEVEL + 1);
    return STATUS_PENDING;
}

typedef NTSTATUS (NTAPI *SYNC_CALL)(PINTERRUPTSYNC, PINTERRUPTSYNCROUTINE, PVOID);

static const UCHAR sync98Code[] = {
    0x83, 0xec, 0x10, 0x8b, 0x44, 0x24, 0x18, 0x8b,
    0x4c, 0x24, 0x1c, 0x89, 0x44, 0x24, 0x00, 0x8b,
    0x44, 0x24, 0x14, 0x8d, 0x54, 0x24, 0x00, 0x89,
    0x44, 0x24, 0x08, 0x8b, 0x40, 0x24, 0x52, 0x68
};

static const UCHAR syncMeCode[] = {
    0x55, 0x8b, 0xec, 0x83, 0xec, 0x10, 0x53, 0x56,
    0x8b, 0x75, 0x08, 0x8b, 0x46, 0x24, 0x85, 0xc0,
    0x74, 0x2a, 0x8b, 0x4d, 0x0c, 0x89, 0x75, 0xf8,
    0x89, 0x4d, 0xf0, 0x8b, 0x4d, 0x10, 0x89, 0x4d,
    0xf4, 0x8d, 0x4d, 0xf0, 0x51, 0x68
};

const UCHAR *WkW120TestInterruptSyncCode(PVOID method)
{
    if (method == (PVOID)syncNativeCall) return sync98Code;
    return (const UCHAR *)method;
}

static ULONG NTAPI syncRelease(PINTERRUPTSYNC self)
{
    CHECK(self == factoryResult);
    ++syncReleases;
    return 0;
}

static NTSTATUS NTAPI syncConnect(PINTERRUPTSYNC self)
{
    ((PORTCLS_OBJECT *)self)->Interrupt = (PKINTERRUPT)&syncContext;
    return STATUS_SUCCESS;
}

static PVOID NTAPI syncGetKInterrupt(PINTERRUPTSYNC self)
{
    CHECK(self == syncExpectedSelf && !heldSpinLock);
    return ((PORTCLS_OBJECT *)self)->Interrupt;
}

static NTSTATUS NTAPI syncFactory(PINTERRUPTSYNC *out, PUNKNOWN outer,
    PRESOURCELIST resources, ULONG index, INTERRUPTSYNCMODE mode)
{
    CHECK(outer == (PUNKNOWN)&syncOuter && resources == (PRESOURCELIST)&syncResources);
    CHECK(index == 7 && mode == InterruptSyncModeRepeat);
    *out = factoryResult;
    return factoryStatus;
}

static NTSTATUS newSync(PORTCLS_OBJECT *object, PINTERRUPTSYNC *out)
{
    factoryResult = &object->Interface;
    return W120_PcNewInterruptSync(out, (PUNKNOWN)&syncOuter, (PRESOURCELIST)&syncResources,
        7, InterruptSyncModeRepeat);
}

static void initSlot(void) { }

static void portCls(void)
{
    static struct {
        IInterruptSyncVtbl Table;
        void (*Init)(void);
    } native = {
        { .Release = syncRelease, .CallSynchronizedRoutine = syncNativeCall,
          .GetKInterrupt = syncGetKInterrupt, .Connect = syncConnect },
        initSlot
    }, other = {
        { .Release = syncRelease, .CallSynchronizedRoutine = syncNativeCall },
        initSlot
    }, unknown, me;
    UCHAR altered[sizeof(syncMeCode)];
    PORTCLS_OBJECT first = { { &native.Table }, NULL }, second = { { &native.Table }, NULL };
    PORTCLS_OBJECT unfamiliar = { { &unknown.Table }, NULL }, different = { { &other.Table }, NULL };
    PINTERRUPTSYNC out = NULL;
    PORTCLS_OBJECT meObject = { { &me.Table }, NULL };
    IInterruptSyncVtbl *copy;
    KIRQL at;

    memcpy(altered, syncMeCode, sizeof(altered));
    altered[sizeof(altered) - 1] ^= 1;
    unknown.Table.CallSynchronizedRoutine = (SYNC_CALL)(PVOID)altered;
    me.Table.CallSynchronizedRoutine = (SYNC_CALL)(PVOID)syncMeCode;
    CHECK(newSync(&first, &out) == STATUS_UNSUCCESSFUL && !out);

    CHECK(WkW120SetPortClsFactory((PVOID)syncFactory) == STATUS_UNSUCCESSFUL);
    WkW120State = 0;
    WkW120SetOptions(1);
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120SetPortClsFactory((PVOID)syncFactory) == STATUS_UNSUCCESSFUL);
    WkW120State = 0;
    WkW120SetOptions(1);
    WkW120SetSystemLookup(NULL);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120SetPortClsFactory((PVOID)syncFactory) == STATUS_SUCCESS);
    irql = PASSIVE_LEVEL;
    watchSpinLock = 1;

    factoryStatus = STATUS_INVALID_PARAMETER;
    CHECK(newSync(&first, &out) == STATUS_INVALID_PARAMETER && first.Interface.lpVtbl == &native.Table);
    factoryStatus = STATUS_PENDING;
    CHECK(newSync(&first, &out) == STATUS_PENDING && out == &first.Interface);
    copy = out->lpVtbl;
    CHECK(copy != &native.Table && copy->CallSynchronizedRoutine != syncNativeCall);
    CHECK(copy->Release == syncRelease && copy->Connect == syncConnect);
    CHECK(((PVOID *)copy)[8] == (PVOID)initSlot);
    CHECK(native.Table.CallSynchronizedRoutine == syncNativeCall);

    poolFails = 1;
    CHECK(newSync(&second, &out) == STATUS_PENDING && out == &second.Interface && out->lpVtbl == copy);
    CHECK(newSync(&unfamiliar, &out) == STATUS_PENDING && out == &unfamiliar.Interface && out->lpVtbl == &unknown.Table);
    CHECK(newSync(&different, &out) == STATUS_INSUFFICIENT_RESOURCES && !out && syncReleases == 1);
    poolFails = 0;
    CHECK(newSync(&different, &out) == STATUS_PENDING && out->lpVtbl != copy);
    CHECK(newSync(&meObject, &out) == STATUS_PENDING && out->lpVtbl != &me.Table);
    CHECK(out->lpVtbl->CallSynchronizedRoutine == copy->CallSynchronizedRoutine);

    syncExpectedSelf = &first.Interface;
    for (at = PASSIVE_LEVEL; at <= DISPATCH_LEVEL; ++at) {
        unsigned before = syncCalls;
        irql = at;
        CHECK(copy->CallSynchronizedRoutine(syncExpectedSelf, syncRoutine, &syncContext) == STATUS_INVALID_PARAMETER);
        CHECK((unsigned)syncCalls == before + 1 && !heldSpinLock && irql == at);
    }
    irql = DISPATCH_LEVEL + 1;
    CHECK(copy->CallSynchronizedRoutine(syncExpectedSelf, syncRoutine, &syncContext) == STATUS_UNSUCCESSFUL);
    CHECK(syncCalls == 3 && syncNativeCalls == 0 && !heldSpinLock && irql == DISPATCH_LEVEL + 1);

    irql = PASSIVE_LEVEL;
    CHECK(copy->Connect(syncExpectedSelf) == STATUS_SUCCESS);
    irql = DISPATCH_LEVEL + 1;
    CHECK(copy->CallSynchronizedRoutine(syncExpectedSelf, syncRoutine, &syncContext) == STATUS_PENDING);
    CHECK(syncCalls == 3 && syncNativeCalls == 1 && irql == DISPATCH_LEVEL + 1);
    irql = PASSIVE_LEVEL;
    watchSpinLock = 0;
    CHECK(WkW120SetPortClsFactory(NULL) == STATUS_SUCCESS);
}

static void dispatcherStep6(void)
{
    typedef KIRQL (NTAPI *RAISE)(VOID);
    typedef VOID (NTAPI *ACQUIRE)(PKSPIN_LOCK, PKIRQL);
    typedef VOID (NTAPI *RELEASE)(PKSPIN_LOCK, KIRQL);
    typedef LONG (FASTCALL *ADD)(volatile LONG *, LONG);
    KSPIN_LOCK lock = 0;
    KIRQL old;
    LONG value = 2147483647L;
    RAISE raise = (RAISE)form("KeRaiseIrqlToDpcLevel");
    ACQUIRE acquire = (ACQUIRE)form("KeAcquireSpinLock");
    RELEASE release = (RELEASE)form("KeReleaseSpinLock");
    ADD add = (ADD)form("InterlockedExchangeAdd");

    CHECK(raise && acquire && release && add);
    if (!raise || !acquire || !release || !add) return;
    CHECK(add(&value, 1) == 2147483647L && value == (-2147483647L - 1));
    CHECK(add(&value, -1) == (-2147483647L - 1) && value == 2147483647L);
    irql = PASSIVE_LEVEL;
    old = raise();
    CHECK(old == PASSIVE_LEVEL && irql == DISPATCH_LEVEL);
    KfLowerIrql(old);
    watchSpinLock = 1;
    acquire(&lock, &old);
    CHECK(old == PASSIVE_LEVEL && irql == DISPATCH_LEVEL && heldSpinLock == &lock);
    release(&lock, old);
    CHECK(irql == PASSIVE_LEVEL && heldSpinLock == NULL);
    watchSpinLock = 0;
}

static void registryStep9(void)
{
    typedef NTSTATUS (NTAPI *REGISTRY_KEY)(ULONG, PCWSTR);
    REGISTRY_KEY check = (REGISTRY_KEY)form("RtlCheckRegistryKey");
    REGISTRY_KEY create = (REGISTRY_KEY)form("RtlCreateRegistryKey");
    int closes = closedCount;

    CHECK(check && create);
    if (!check || !create) return;
    watchRegistry = 1;
    irql = PASSIVE_LEVEL;
    CHECK(check(RTL_REGISTRY_ABSOLUTE, registryPath) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(!registryExists && registryOpens == 1 && closedCount == closes);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, registryPath) == STATUS_SUCCESS);
    CHECK(registryExists && registryCreates == 1 && closedCount == closes + 1 &&
          lastClosedHandle == (HANDLE)0x99);
    CHECK(check(RTL_REGISTRY_ABSOLUTE, registryPath) == STATUS_SUCCESS);
    CHECK(registryOpens == 2 && closedCount == closes + 2 && lastClosedHandle == (HANDLE)0x88);
    CHECK(check(RTL_REGISTRY_HANDLE, (PCWSTR)0x44) == STATUS_NOT_SUPPORTED);
    CHECK(create(RTL_REGISTRY_CONTROL, registryPath) == STATUS_NOT_SUPPORTED);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, u"\\Registry\\User\\Default") == STATUS_NOT_SUPPORTED);
    irql = DISPATCH_LEVEL;
    CHECK(check(RTL_REGISTRY_ABSOLUTE, registryPath) == STATUS_INVALID_DEVICE_STATE);
    CHECK(create(RTL_REGISTRY_ABSOLUTE, registryPath) == STATUS_INVALID_DEVICE_STATE);
    CHECK(registryOpens == 2 && registryCreates == 1 && closedCount == closes + 2);
    irql = PASSIVE_LEVEL;
    watchRegistry = 0;
}

static void hash98(void)
{
    typedef NTSTATUS (NTAPI *HASH)(PCUNICODE_STRING, BOOLEAN, ULONG, PULONG);
    WCHAR chars[] = { 0x0430, 0x00e9 };
    UNICODE_STRING text = { sizeof(chars), sizeof(chars), chars };
    const WK_RTL_EXPORT *entry;
    HASH provider;
    ULONG hash;

    asDefault();
    provider = (HASH)form("RtlHashUnicodeString");
    for (entry = WkRtlExports; entry->Name; ++entry)
        if (!strcmp(entry->Name, "RtlHashUnicodeString")) break;
    /* The 98 family uses the same simple case table as the hosted VMM. */
    CHECK(provider && (PVOID)provider == entry->Address);
    if (!provider || (PVOID)provider != entry->Address) return;
    CHECK(provider(&text, TRUE, 1, &hash) == STATUS_SUCCESS);
    CHECK(hash == 0x0410u * 65599u + 0x00c9u);
}

static void downcase98(void)
{
    typedef WCHAR (NTAPI *DOWNCASE)(WCHAR);
    DOWNCASE downcase;
    ULONG ch, changed = 0, hash = 2166136261UL;
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(2);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    downcase = (DOWNCASE)form("RtlDowncaseUnicodeChar");
    CHECK(downcase != NULL);
    if (!downcase) return;

    CHECK(downcase(0x00c9) == 0x00e9);
    CHECK(downcase(0x00d7) == 0x00d7);
    CHECK(downcase(0x023a) == 0x2c65);
    CHECK(downcase(0x03a3) == 0x03c3);
    CHECK(downcase(0x0130) == 0x0130);
    CHECK(downcase(0x212a) == 0x212a);
    /* FNV-1a of the reversible Unicode 5.1.0 simple lowercase results,
     * with each of the 65536 WCHARs taken low byte first. */
    for (ch = 0; ch < 0x10000UL; ++ch) {
        WCHAR lower = downcase((WCHAR)ch);
        if (lower != ch) ++changed;
        hash = (hash ^ (lower & 0xff)) * 16777619UL;
        hash = (hash ^ (lower >> 8)) * 16777619UL;
    }
    CHECK(changed == 973);
    CHECK(hash == 0xd87a049bUL);
}

static void step3Gate(void)
{
    typedef NTSTATUS (NTAPI *HASH)(PCUNICODE_STRING, BOOLEAN, ULONG, PULONG);
    PVOID (NTAPI *lookup)(PUNICODE_STRING);
    static WCHAR advance[] = { 'M','m','A','d','v','a','n','c','e','M','d','l',0 };
    static WCHAR hashName[] = { 'R','t','l','H','a','s','h','U','n','i','c','o','d','e','S','t','r','i','n','g',0 };
    static WCHAR held[] = { 'K','e','R','e','g','i','s','t','e','r','B','u','g','C','h','e','c','k',
                            'R','e','a','s','o','n','C','a','l','l','b','a','c','k',0 };
    WCHAR chars[] = { 0x0430, 0x00e9, 0, 0x0430 };
    UNICODE_STRING name, mdlName, text = { sizeof(chars), sizeof(chars), chars };
    ULONG hash, algorithm, opted;

    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)fakeSystemLookup);
    noUpcase = 1;
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    noUpcase = 0;
    for (opted = 0; opted <= 1; ++opted) {
        HASH provider;
        WkW120State = 0;
        WkW120SetSystemLookup((PVOID)fakeSystemLookup);
        WkW120SetOptions(opted);
        {
            NTSTATUS status = WkW120Initialize();
            CHECK(status == STATUS_SUCCESS);
            if (status != STATUS_SUCCESS) continue;
        }
        lookup = form("MmGetSystemRoutineAddress");
        RtlInitUnicodeString(&mdlName, advance);
        if (opted)
            CHECK(lookup(&mdlName) == form("MmAdvanceMdl"));
        else
            CHECK(lookup(&mdlName) == NULL);
        RtlInitUnicodeString(&name, held);
        CHECK(lookup(&name) == NULL);
        RtlInitUnicodeString(&name, sNative);
        CHECK(lookup(&name) == (PVOID)0x8800);
        RtlInitUnicodeString(&name, hashName);
        provider = (HASH)lookup(&name);
        CHECK(provider && (PVOID)provider == form("RtlHashUnicodeString"));
        if (!provider) continue;
        upcaseCalls = 0;
        for (algorithm = 0; algorithm <= 1; ++algorithm) {
            CHECK(provider(&text, FALSE, algorithm, &hash) == STATUS_SUCCESS);
            CHECK(hash == (((0x0430u * 65599u + 0x00e9u) * 65599u) * 65599u + 0x0430u));
            CHECK(upcaseCalls == algorithm * 4);
            CHECK(provider(&text, TRUE, algorithm, &hash) == STATUS_SUCCESS);
            CHECK(hash == (((0x0410u * 65599u + 0x00c9u) * 65599u) * 65599u + 0x0410u));
            CHECK(upcaseCalls == (algorithm + 1) * 4);
        }
        CHECK(provider(NULL, TRUE, 0, &hash) == STATUS_INVALID_PARAMETER);
        CHECK(provider(&text, TRUE, 0, NULL) == STATUS_INVALID_PARAMETER);
        CHECK(provider(&text, TRUE, 2, &hash) == STATUS_INVALID_PARAMETER);
    }
}

typedef ULONG (NTAPI *W120_VPRINT)(ULONG, ULONG, PCSTR, va_list);

VOID NTAPI WkW120SetDebugSink(void (WK_CDECL *sink)(const char *));
VOID WkW120TestDebugMask(ULONG component, ULONG mask);

static char debugLine[513];
static unsigned debugCalls;

static void WK_CDECL debugSink(const char *line)
{
    ++debugCalls;
    strcpy(debugLine, line);
}

static ULONG invokeVPrint(W120_VPRINT print, ULONG component, ULONG level, PCSTR format, ...)
{
    va_list args;
    ULONG status;
    va_start(args, format);
    status = print(component, level, format, args);
    va_end(args);
    return status;
}

static ULONG invokePrefix(ULONG (NTAPI *print)(PCSTR, ULONG, ULONG, PCSTR, va_list),
                          PCSTR prefix, ULONG component, ULONG level, PCSTR format, ...)
{
    va_list args;
    ULONG status;
    va_start(args, format);
    status = print(prefix, component, level, format, args);
    va_end(args);
    return status;
}

static void xpDebugFormats(void)
{
    typedef ULONG (WK_CDECL *PRINT)(ULONG, ULONG, PCSTR, ...);
    typedef ULONG (WK_CDECL *PLAIN)(PCSTR, ...);
    typedef int (WK_CDECL *SNPRINT)(char *, size_t, const char *, ...);
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, ULONG);
    typedef NTSTATUS (NTAPI *SET)(ULONG, ULONG, BOOLEAN);
    typedef ULONG (NTAPI *PREFIX)(PCSTR, ULONG, ULONG, PCSTR, va_list);
    QUERY query = (QUERY)form("DbgQueryDebugFilterState");
    SET set = (SET)form("DbgSetDebugFilterState");
    PREFIX prefix = (PREFIX)form("vDbgPrintExWithPrefix");
    PRINT print = (PRINT)form("DbgPrintEx");
    PLAIN plain = (PLAIN)form("DbgPrint");
    W120_VPRINT vprint = (W120_VPRINT)form("vDbgPrintEx");
    typedef int (WK_CDECL *SNWPRINT)(PWSTR, size_t, PCWSTR, ...);
    SNPRINT snprint = (SNPRINT)form("_snprintf");
    SNWPRINT snwprint = (SNWPRINT)form("_snwprintf");
    static const WCHAR wideFormat[] = { '%', 'C', 0 };
    WCHAR wideBuffer[8];
    char buffer[40];
    unsigned i;
    static const WCHAR wide[] = { 0xe9, 0 };
    CHECK(print && vprint && snprint);
    if (!print || !vprint || !snprint) return;

    WkW120SetDebugSink(debugSink);
    CHECK(print(77, 0, "legacy %u", 7U) == 1 && debugCalls == 1 &&
          !strcmp(debugLine, "legacy 7"));
    CHECK(invokeVPrint(vprint, 77, 1, "filtered %u", 9U) == 0 && debugCalls == 1);
    CHECK(invokeVPrint(vprint, 77, 33, "error %x", 42U) == 1 && debugCalls == 2 &&
          !strcmp(debugLine, "error 2a"));
    CHECK(invokeVPrint(vprint, WK_DP_END, 1, "out of range") == 1 && debugCalls == 3 &&
          !strcmp(debugLine, "out of range"));
    CHECK(invokeVPrint(vprint, WK_DP_END, 33, "global mask") == 1 && debugCalls == 4 &&
          !strcmp(debugLine, "global mask"));
    debugCalls = 0;
    CHECK(print(3, 1, "filtered") == STATUS_SUCCESS && debugCalls == 0);
    CHECK(invokeVPrint(vprint, 3, 0x40, "filtered") == STATUS_SUCCESS && debugCalls == 0);
    CHECK(print(WK_DP_WIN2000, 0, "%Iu %s", 42u, "10% %x") == 1);
    CHECK(debugCalls == 1 && !strcmp(debugLine, "42 10% %x"));

    WkW120TestDebugMask(3, levelMask(6));
    CHECK(print(3, 6, "bit") == 1 && debugCalls == 2 && !strcmp(debugLine, "bit"));
    CHECK(invokeVPrint(vprint, 3, 0x40, "mask") == 1);
    CHECK(debugCalls == 3 && !strcmp(debugLine, "mask"));
    CHECK(print(4, 6, "other component") == STATUS_SUCCESS && debugCalls == 3);

    CHECK(print(3, 6, "%0512u", 7u) == 1 && debugCalls == 4);
    CHECK(strlen(debugLine) == 512 && debugLine[511] == '7');
    CHECK(print(3, 6, "%0513u", 7u) == 1 && debugCalls == 5);
    CHECK(strlen(debugLine) == 512 && debugLine[511] == '\n');
    for (i = 0; i < 511 && debugLine[i] == '0'; ++i) ;
    CHECK(i == 511);

    irql = PASSIVE_LEVEL;
    CHECK(print(3, 6, "%S", wide) == 1 && (unsigned char)debugLine[0] == 0xe9);
    irql = DISPATCH_LEVEL;
    CHECK(print(3, 6, "%ws", wide) == 1 && !strcmp(debugLine, "?"));
    irql = PASSIVE_LEVEL;
    CHECK(query && set && prefix);
    if (query && set && prefix) {
        CHECK(set(WK_DP_WIN2000, 0, FALSE) == STATUS_SUCCESS && !query(WK_DP_WIN2000, 0));
        CHECK(print(WK_DP_WIN2000, 3, "ex") == 1 && !strcmp(debugLine, "ex"));
        CHECK(invokeVPrint(vprint, WK_DP_WIN2000, 3, "v") == 1 && !strcmp(debugLine, "v"));
        CHECK(invokePrefix(prefix, "prefix: ", WK_DP_WIN2000, 3, "v") == 1 &&
              !strcmp(debugLine, "prefix: v"));
        CHECK(set(WK_DP_WIN2000, 0, TRUE) == STATUS_SUCCESS);
        debugFilterPresent = 1;
        asDefault();
        CHECK(WkW120Initialize() == STATUS_SUCCESS && debugFilterQueries == 96 && debugFilterOverflows == 1);
        CHECK(query(WK_DP_IHVDRIVER, 8) && query(WK_DP_IHVDRIVER, 3));
        CHECK(query(WK_DP_IHVAUDIO, 3) && !query(WK_DP_IHVAUDIO, 8) && !query(WK_DP_SMSS, 3));
        CHECK(query(WK_DP_WIN2000, 0) && !query(WK_DP_WIN2000, 3));
        CHECK(set(WK_DP_IHVDRIVER, 8, FALSE) == STATUS_SUCCESS && !query(WK_DP_IHVDRIVER, 8));
        CHECK(WkW120Initialize() == STATUS_SUCCESS && debugFilterQueries == 96);
    }
    CHECK(plain && plain("plain %u", 7U) == STATUS_SUCCESS && !strcmp(debugLine, "plain 7"));
    WkW120SetDebugSink(NULL);
    debugCalls = 0;
    CHECK(print(77, 0, "no sink, filter pass") == 1 && !debugCalls);
    CHECK(print(77, 1, "no sink, filtered") == 0 && !debugCalls);
    CHECK(print(WK_DP_WIN2000, 1, "no sink, bypass") == 1 && !debugCalls);
    WkW120TestDebugMask(3, 0);

    memset(buffer, '!', sizeof(buffer));
    CHECK(snprint(buffer, 4, "%s", "ABCD") == 4 && !memcmp(buffer, "ABCD!", 5));
    CHECK(snprint(buffer, 4, "%s", "abcde") == -1 && !memcmp(buffer, "abcd!", 5));
    CHECK(snprint(buffer, sizeof(buffer), "%Iu/%I64x", 42u, WK_U64C(0x123456789abcdef0)) == 19);
    CHECK(!strcmp(buffer, "42/123456789abcdef0"));
    CHECK(snprint(buffer, sizeof(buffer), "%08s/%#p", "AB", (void *)0xabc) == 11 + 2 * (int)sizeof(void *));
    CHECK(!strcmp(buffer, sizeof(void *) == 4 ? "000000AB/0X00000ABC" : "000000AB/0X0000000000000ABC"));
    {
        int written = -1;
        CHECK(snprint(buffer, sizeof(buffer), "ab%nX", &written) == 4);
        CHECK(written == -1 && !strcmp(buffer, "abnX"));
    }
    CHECK(snprint(buffer, sizeof(buffer), "%f/%u/%Is/%llx", 1.0, 5u, 6UL) == 7);
    CHECK(!strcmp(buffer, "/5/Is/6"));
    CHECK(snwprint && snwprint(wideBuffer, 8, wideFormat, 0xe9) == 1 &&
          wideBuffer[0] == 0xe9 && wideBuffer[1] == 0);
}

static void delayCompletion(void)
{
    NTSTATUS (NTAPI *delay)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER) =
        form("KeDelayExecutionThread");
    static const NTSTATUS statuses[] = {
        STATUS_TIMEOUT, STATUS_SUCCESS, STATUS_ALERTED, STATUS_USER_APC, STATUS_UNSUCCESSFUL
    };
    LARGE_INTEGER interval;
    unsigned i;

    CHECK(delay && delay != KeDelayExecutionThread);
    if (!delay || delay == KeDelayExecutionThread)
        return;
    interval.QuadPart = -10000;
    expectedDelay = &interval;
    for (i = 0; i < sizeof(statuses) / sizeof(statuses[0]); ++i) {
        delayStatus = statuses[i];
        delayCalls = 0;
        CHECK(delay(UserMode, TRUE, &interval) ==
              (delayStatus == STATUS_TIMEOUT ? STATUS_SUCCESS : delayStatus));
        CHECK(delayCalls == 1);
    }
    expectedDelay = NULL;
}

static void mutexWaitAlias(void)
{
    static const NTSTATUS statuses[] = {
        STATUS_SUCCESS, STATUS_TIMEOUT, STATUS_ALERTED, STATUS_USER_APC
    };
    NTSTATUS (NTAPI *wait)(PRKMUTEX, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN,
        PLARGE_INTEGER) = form("KeWaitForMutexObject");
    KMUTEX mutex = {0};
    LARGE_INTEGER timeout;
    unsigned i;

    CHECK(wait != NULL);
    if (!wait)
        return;
    timeout.QuadPart = 0;
    waitMutex = &mutex;
    waitTimeout = &timeout;
    for (i = 0; i < sizeof(statuses) / sizeof(statuses[0]); ++i) {
        waitCalls = 0;
        waitResult = statuses[i];
        CHECK(wait(&mutex, Executive, KernelMode, TRUE, &timeout) == statuses[i]);
        CHECK(waitCalls == 1);
    }
    waitMutex = NULL;
    waitTimeout = NULL;
}

static void heldImports(void)
{
    NTSTATUS (NTAPI *dispatch)(PDEVICE_OBJECT, PIRP) = form("IoCallDriver");
    PDEVICE_OBJECT (NTAPI *top)(PDEVICE_OBJECT) = form("IoGetAttachedDevice");
    KIRQL (FASTCALL *acquireSynch)(PKSPIN_LOCK) = form("KeAcquireSpinLockRaiseToSynch");
    KIRQL (NTAPI *raiseSynch)(VOID) = form("KeRaiseIrqlToSynchLevel");
    VOID (NTAPI *lower)(KIRQL) = form("KeLowerIrql");
    VOID (NTAPI *tick)(PLARGE_INTEGER) = form("KeQueryTickCount");
    VOID (FASTCALL *acquire)(PKSPIN_LOCK, PKLOCK_QUEUE_HANDLE) = form("KeAcquireInStackQueuedSpinLock");
    VOID (FASTCALL *release)(PKLOCK_QUEUE_HANDLE) = form("KeReleaseInStackQueuedSpinLock");
    VOID (FASTCALL *acquireDpc)(PKSPIN_LOCK, PKLOCK_QUEUE_HANDLE) = form("KeAcquireInStackQueuedSpinLockAtDpcLevel");
    VOID (FASTCALL *releaseDpc)(PKLOCK_QUEUE_HANDLE) = form("KeReleaseInStackQueuedSpinLockFromDpcLevel");
    ULONG (NTAPI *add)(PULONG, ULONG, PKSPIN_LOCK) = form("ExInterlockedAddUlong");
    PLIST_ENTRY (NTAPI *insertHead)(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK) = form("ExInterlockedInsertHeadList");
    PLIST_ENTRY (NTAPI *insertTail)(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK) = form("ExInterlockedInsertTailList");
    PLIST_ENTRY (NTAPI *removeHead)(PLIST_ENTRY, PKSPIN_LOCK) = form("ExInterlockedRemoveHeadList");
    NTSTATUS (NTAPI *extend)(WK_ZONE *, PVOID, ULONG, PKSPIN_LOCK) = form("ExInterlockedExtendZone");
    DEVICE_OBJECT stack[3] = {{0}};
    IRP irp = {0};
    LARGE_INTEGER count;
    KSPIN_LOCK lock = 0;
    KLOCK_QUEUE_HANDLE handle = {{NULL, NULL}, 0xff};
    LIST_ENTRY head, a, b, c;
    ULONG value = 0xffffffffUL;
    WK_ZONE zone;
    _Alignas(8) unsigned char initial[64], extension[64], headerOnly[32];

    if (!dispatch || !top || !acquireSynch || !raiseSynch || !lower || !tick ||
        !acquire || !release || !acquireDpc || !releaseDpc || !add || !insertHead ||
        !insertTail || !removeHead || !extend)
        return;

    CHECK(top(&stack[0]) == &stack[0]);
    stack[0].AttachedDevice = &stack[1];
    stack[1].AttachedDevice = &stack[2];
    CHECK(top(&stack[0]) == &stack[2]);
    forwardStatus = STATUS_UNSUCCESSFUL;
    CHECK(dispatch(&stack[2], &irp) == STATUS_UNSUCCESSFUL);
    CHECK(forwardedDevice == &stack[2] && forwardedIrp == &irp);
    forwardStatus = STATUS_PENDING;
    CHECK(dispatch(&stack[2], &irp) == STATUS_PENDING);

    irql = APC_LEVEL;
    {
        KIRQL old = acquireSynch(&lock);
        CHECK(old == APC_LEVEL && irql == DISPATCH_LEVEL && lock == 0);
        KeReleaseSpinLock(&lock, old);
        CHECK(irql == APC_LEVEL && lock == 0);
    }
    lower(PASSIVE_LEVEL);
    CHECK(irql == PASSIVE_LEVEL);
    CHECK(raiseSynch() == PASSIVE_LEVEL && irql == DISPATCH_LEVEL);
    acquireDpc(&lock, &handle);
    CHECK(irql == DISPATCH_LEVEL && handle.OldIrql == 0xff && lock == 0);
    releaseDpc(&handle);
    CHECK(irql == DISPATCH_LEVEL);
    lower(APC_LEVEL);
    acquire(&lock, &handle);
    CHECK(irql == DISPATCH_LEVEL && handle.OldIrql == APC_LEVEL && lock == 0);
    release(&handle);
    CHECK(irql == APC_LEVEL);
    lower(PASSIVE_LEVEL);

    KeTickCount.High1Time = KeTickCount.High2Time = 3;
    KeTickCount.LowPart = 0xffffffffUL;
    tick(&count);
    CHECK(count.HighPart == 3 && count.LowPart == 0xffffffffUL);
    KeTickCount.High1Time = KeTickCount.High2Time = 4;
    KeTickCount.LowPart = 0;
    tick(&count);
    CHECK(count.HighPart == 4 && count.LowPart == 0);

    interlockedLock = &lock;
    CHECK(add(&value, 2, &lock) == 0xffffffffUL && value == 1);
    head.Flink = head.Blink = &head;
    CHECK(removeHead(&head, &lock) == NULL);
    CHECK(insertHead(&head, &a, &lock) == NULL);
    CHECK(insertHead(&head, &b, &lock) == &a);
    CHECK(insertTail(&head, &c, &lock) == &a);
    CHECK(removeHead(&head, &lock) == &b);
    CHECK(removeHead(&head, &lock) == &a);
    CHECK(removeHead(&head, &lock) == &c);
    CHECK(head.Flink == &head && head.Blink == &head);
    CHECK(insertTail(&head, &a, &lock) == NULL);
    CHECK(removeHead(&head, &lock) == &a);

    CHECK(wkExInitializeZone(&zone, 32, initial, sizeof(initial)) == STATUS_SUCCESS);
    watchSpinLock = 1;
    CHECK(extend(&zone, extension + 1, sizeof(extension), &lock) == STATUS_UNSUCCESSFUL);
    CHECK(extend(&zone, extension, sizeof(extension) - 1, &lock) == STATUS_UNSUCCESSFUL);
    CHECK(extend(&zone, extension, 24, &lock) == STATUS_UNSUCCESSFUL);
    CHECK(zone.SegmentList.Next == (WK_SINGLE *)initial && irql == PASSIVE_LEVEL && !heldSpinLock);
    {
        WK_SINGLE *free = zone.FreeList.Next;
        ULONG total = zone.TotalSegmentSize;
        CHECK(extend(&zone, headerOnly, sizeof(headerOnly), &lock) == STATUS_SUCCESS);
        CHECK(zone.FreeList.Next == free && zone.SegmentList.Next == (WK_SINGLE *)headerOnly);
        CHECK(zone.TotalSegmentSize == total + sizeof(WK_ZONE_SEGMENT));
        zone.TotalSegmentSize = 0xfffffff8UL;
        CHECK(extend(&zone, extension, sizeof(extension), &lock) == STATUS_SUCCESS);
        CHECK(zone.FreeList.Next == (WK_SINGLE *)(extension + sizeof(WK_ZONE_SEGMENT)));
        CHECK(zone.TotalSegmentSize == sizeof(WK_ZONE_SEGMENT) + 24);
        CHECK(((WK_SINGLE *)extension)->Next == (WK_SINGLE *)headerOnly);
    }
    CHECK(irql == PASSIVE_LEVEL && !heldSpinLock);
    watchSpinLock = 0;
}

static unsigned char WK_RANGE_CALLBACK acceptRangeOwner(void *owner, WK_RANGE *range)
{
    return range->Owner == owner;
}

static void rangeLists(void)
{
    void (WK_RANGE_CALL *init)(WK_RANGE_LIST *) = form("RtlInitializeRangeList");
    void (WK_RANGE_CALL *clear)(WK_RANGE_LIST *) = form("RtlFreeRangeList");
    int (WK_RANGE_CALL *copy)(WK_RANGE_LIST *, WK_RANGE_LIST *) = form("RtlCopyRangeList");
    int (WK_RANGE_CALL *invert)(WK_RANGE_LIST *, WK_RANGE_LIST *) = form("RtlInvertRangeList");
    int (WK_RANGE_CALL *add)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned char, unsigned int, void *, void *) = form("RtlAddRange");
    int (WK_RANGE_CALL *del)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND, void *) =
        form("RtlDeleteRange");
    int (WK_RANGE_CALL *owners)(WK_RANGE_LIST *, void *) = form("RtlDeleteOwnersRanges");
    int (WK_RANGE_CALL *first)(WK_RANGE_LIST *, WK_RANGE_ITERATOR *, WK_RANGE **) =
        form("RtlGetFirstRange");
    int (WK_RANGE_CALL *next)(WK_RANGE_ITERATOR *, WK_RANGE **, unsigned char) =
        form("RtlGetNextRange");
    int (WK_RANGE_CALL *available)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned int, unsigned char, void *, WK_RANGE_CHECK, unsigned char *) =
        form("RtlIsRangeAvailable");
    int (WK_RANGE_CALL *find)(WK_RANGE_LIST *, WK_RANGE_BOUND, WK_RANGE_BOUND,
        unsigned int, unsigned int, unsigned int, unsigned char, void *, WK_RANGE_CHECK,
        WK_RANGE_BOUND *) = form("RtlFindRange");
    const WK_RANGE_BOUND last = ~(WK_RANGE_BOUND)0;
    const int noMore = (int)0x8000001a;
    const int conflict = (int)0xc0000282;
    const int missing = (int)0xc000028c;
    WK_RANGE_LIST list, result;
    WK_RANGE_ITERATOR it;
    WK_RANGE *range = NULL;
    WK_RANGE_BOUND found = 77;
    unsigned char freeRange = 0;
    unsigned int frees, stamp;

    if (!init || !clear || !copy || !invert || !add || !del || !owners ||
        !first || !next || !available || !find)
        return;
    memset(&list, 0xa5, sizeof(list));
    init(&list);
    CHECK(list.Head.Next == &list.Head && list.Head.Previous == &list.Head);
    CHECK(!list.Flags && !list.Count && !list.Stamp);
    CHECK(first(&list, &it, &range) == noMore && !range);
    CHECK(next(&it, &range, 1) == noMore && !range);
    CHECK(add(&list, 5, 4, 0, 0, NULL, NULL) == STATUS_INVALID_PARAMETER);
    poolFails = 1;
    CHECK(add(&list, 0, 0, 0, 0, NULL, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    poolFails = 0;
    CHECK(!list.Count && !list.Stamp);
    CHECK(add(&list, 4, 8, 4, WK_RANGE_ADD_SHARED, &result, &list) == STATUS_SUCCESS);
    CHECK(add(&list, 6, 9, 8, WK_RANGE_ADD_SHARED, NULL, &result) == STATUS_SUCCESS);
    CHECK(add(&list, 7, 10, 0, 0, NULL, NULL) == conflict);
    CHECK(first(&list, &it, &range) == STATUS_SUCCESS && range &&
        range->Flags == WK_RANGE_SHARED && range->UserData == &result);
    stamp = list.Stamp;
    CHECK(add(&list, 9, 10, 0, WK_RANGE_ADD_IF_CONFLICT, NULL, NULL) == STATUS_SUCCESS);
    CHECK(list.Count == 3 && list.Stamp == stamp + 1);
    CHECK(next(&it, &range, 1) == STATUS_INVALID_PARAMETER);
    CHECK(first(&list, &it, &range) == STATUS_SUCCESS && range && range->Start == 4);
    CHECK(next(&it, &range, 1) == STATUS_SUCCESS && range && range->Start == 6 &&
        range->Flags == (WK_RANGE_SHARED | WK_RANGE_CONFLICT));
    CHECK(next(&it, &range, 1) == STATUS_SUCCESS && range && range->Start == 9 &&
        range->Flags == WK_RANGE_CONFLICT);
    CHECK(next(&it, &range, 0) == STATUS_SUCCESS && range && range->Start == 6);
    CHECK(available(&list, 6, 6, 0, 0, NULL, NULL, &freeRange) == STATUS_SUCCESS && !freeRange);
    CHECK(available(&list, 6, 6, WK_RANGE_SHARED_OK, 0, NULL, NULL, &freeRange) ==
        STATUS_SUCCESS && freeRange);
    CHECK(available(&list, 6, 6, 0, 4, &result, acceptRangeOwner, &freeRange) ==
        STATUS_SUCCESS && freeRange);
    CHECK(available(&list, 9, 9, WK_RANGE_SHARED_OK | WK_RANGE_NULL_CONFLICT_OK,
        0, NULL, NULL, &freeRange) == STATUS_SUCCESS && freeRange);
    CHECK(find(&list, 0, 19, 4, 3, 0, 0, NULL, NULL, &found) == STATUS_SUCCESS && found == 15);
    CHECK(find(&list, 0, 12, 4, 1, 0, 0, NULL, NULL, &found) == STATUS_SUCCESS && found == 0);
    CHECK(find(&list, 4, 8, 1, 1, 0, 0, NULL, NULL, &found) == STATUS_UNSUCCESSFUL && found == 0);
    CHECK(find(&list, 0, 8, 0, 1, 0, 0, NULL, NULL, &found) == STATUS_INVALID_PARAMETER);
    CHECK(find(&list, 0, 8, 1, 0, 0, 0, NULL, NULL, &found) == STATUS_INVALID_PARAMETER);
    CHECK(find(&list, 0, 8, 10, 1, 0, 0, NULL, NULL, &found) == STATUS_INVALID_PARAMETER);
    CHECK(add(&list, last, last, 0, 0, NULL, &list) == STATUS_SUCCESS);
    init(&result);
    frees = poolFrees;
    failPoolCall = 2;
    CHECK(copy(&result, &list) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!result.Count && result.Head.Next == &result.Head && poolFrees == frees + 1);
    CHECK(copy(&result, &list) == STATUS_SUCCESS && result.Count == 4 && result.Stamp == list.Stamp);
    CHECK(copy(&result, &list) == STATUS_INVALID_PARAMETER);
    CHECK(del(&list, 9, 10, &result) == missing);
    CHECK(del(&list, 9, 10, NULL) == STATUS_SUCCESS && list.Count == 3 && result.Count == 4);
    CHECK(first(&list, &it, &range) == STATUS_SUCCESS);
    CHECK(next(&it, &range, 1) == STATUS_SUCCESS && range && range->Flags == WK_RANGE_SHARED);
    CHECK(owners(&list, &list) == STATUS_SUCCESS && list.Count == 1);
    stamp = list.Stamp;
    CHECK(owners(&list, &list) == STATUS_SUCCESS && list.Stamp == stamp);
    clear(&list);
    CHECK(!list.Count && list.Head.Next == &list.Head);
    frees = poolFrees;
    failPoolCall = 2;
    CHECK(invert(&list, &result) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(list.Count == 1 && poolFrees == frees);
    clear(&list);
    CHECK(invert(&list, &result) == STATUS_SUCCESS && list.Count == 2);
    CHECK(first(&list, &it, &range) == STATUS_SUCCESS && range && range->Start == 0 && range->End == 3);
    CHECK(next(&it, &range, 1) == STATUS_SUCCESS && range &&
        range->Start == 11 && range->End == last - 1);
    stamp = list.Stamp;
    clear(&list);
    CHECK(list.Stamp == stamp);
    CHECK(next(&it, &range, 1) == noMore && !range);
    clear(&result);
    CHECK(invert(&list, &result) == STATUS_SUCCESS && !list.Count);
    CHECK(first(&list, &it, &range) == noMore && !range);
    clear(&list);
}

extern const unsigned char *NTAPI WkW120Get98Anchor(VOID);
extern VOID NTAPI WkW120Set98Platform(const WKW120_PLATFORM98 *);
extern unsigned NTAPI WkW120CanSupply98(const char *);
extern const unsigned char *NTAPI WkW120Get98IrqlTarget(unsigned selector);

static void privilegeModes(void)
{
    typedef BOOLEAN (NTAPI *PRIVILEGE)(LUID, KPROCESSOR_MODE);
    LUID privilege = { 20, 0 };
    PRIVILEGE check = (PRIVILEGE)form("SeSinglePrivilegeCheck");

    CHECK(check && check(privilege, KernelMode) == TRUE);
    CHECK(privilegeLogs == 0);
    CHECK(check && check(privilege, UserMode) == FALSE);
    CHECK(check && check(privilege, UserMode) == FALSE);
    CHECK(privilegeLogs == 1);
}

extern VOID NTAPI WkW120SetSeLater(VOID);
extern VOID WkW120TestResetSeLater(VOID);
extern VOID WkW120TestResetPageServices(VOID);
extern ULONG NTAPI WkW120SetPageServices(const WK_XP_9X_PAGES *);

static void initializePeProfile(unsigned profile, unsigned option, int qualified,
                                const WK_XP_9X_PAGES *pages,
                                ULONG (WK_CDECL *query)(ULONG, ULONG, PULONG, ULONG))
{
    static const ULONG minor[] = { 10, 10, 90 };
    static const ULONG build[] = { 1998, 2222, 3000 };
    static const ULONG servicePack[] = { 0, 1, 3, 4 };
    static const unsigned short noCsd[] = { 0 };
    int family98 = profile < 3;

    WkW120State = 0;
    WkW120TestResetSeLater();
    WkW120TestResetPageServices();
    peServicePack = family98 ? 0 : servicePack[profile - 3];
    WkW120SetSystemLookup(family98 ? NULL : (PVOID)fakeSystemLookup);
    WkW120Set9xCsd(noCsd);
    WkW120Set9xFacts(family98 ? minor[profile] : 0,
                    family98 ? build[profile] + !qualified : 0, 0);
    /* The VxD gives the first edition the later family too (record 0109,
     * section 12); the refusals then go by the edition. */
    if (family98)
        WkW120SetSeLater();
    if (family98 && qualified && pages) {
        WkW120QualifyPageQuery(query);
        WkW120SetPageServices(pages);
    }
    WkW120SetOptions(option);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

#ifdef WKW120_ELF_TEST
static int directPlatformThunk(const char *name)
{
    unsigned short i, j;
    /* Opt-in platform gates still use initialized PE target slots. */
    for (i = 0; i < WkW120EntryCount; ++i) {
        const WKW120_ENTRY *entry = &WkW120Entries[i];
        if (strcmp(entry->Library, WKW120_SUPPLEMENT))
            continue;
        for (j = 0; j < entry->Count; ++j)
            if ((entry->Names[j].Flags & (WKW120_FLAG_PLATFORM | WKW120_FLAG_OPTION)) ==
                WKW120_FLAG_PLATFORM &&
                !strcmp(entry->Names[j].Name, name))
                return 1;
    }
    return 0;
}

extern PVOID const WkW120HostThunks[];
extern const struct { ULONG Mask; PVOID Address; } WkW120PeRefusal[];

enum peRefusalReason { PE_ON_98, PE_NO_MAPPING_SERVICES };

typedef struct {
    const char *name;
    unsigned mask, bytes;
    ULONG result;
    int hasResult;
    enum peRefusalReason reason;
} PE_REFUSAL;

static const PE_REFUSAL peRefusals[] = {
#include "W120/wkw120refusal-test.h"
};

static void callPeRefusal(const PE_REFUSAL *entry, PVOID thunk)
{
    ULONG_PTR result = (ULONG_PTR)thunk;
    ULONG_PTR bytes = entry->bytes, saved, imbalance;

    expectedRefusal = entry->name;
    expectedRefusalFormat = entry->reason == PE_ON_98 ?
        "WKW120: refusing %s on the 98 family\n" :
        "WKW120: refusing %s without qualified VMM page services\n";
    refusalLogs = namedRefusalLogs = 0;
    /* Compare ESP after RET with the position before pushing arguments.
     * Recover the real ESP even when testing a broken target. */
    __asm__ volatile (
        "movl %%esp, %[saved]\n\t"
        "subl %[bytes], %%esp\n\t"
        "andl $-16, %%esp\n\t"
        "leal (%%esp,%[bytes]), %[before]\n\t"
        "testl %[bytes], %[bytes]\n\t"
        "jz 2f\n\t"
        "1: subl $4, %[bytes]\n\t"
        "movl $0, (%%esp,%[bytes])\n\t"
        "jnz 1b\n\t"
        "2: call *%%eax\n\t"
        "subl %%esp, %[before]\n\t"
        "movl %[saved], %%esp"
        : "+a"(result), [bytes] "+c"(bytes), [saved] "=&S"(saved), [before] "=&D"(imbalance)
        : : "edx", "cc", "memory");
    if (imbalance || (entry->hasResult && result != entry->result) ||
            refusalLogs != 1 || namedRefusalLogs != 1)
        printf("%s: result=%08lx ESP delta=%ld refusal logs=%u named=%u\n",
               entry->name, (unsigned long)result, (long)imbalance, refusalLogs, namedRefusalLogs);
    CHECK(!imbalance);
    CHECK(!entry->hasResult || result == entry->result);
    CHECK(refusalLogs == 1 && namedRefusalLogs == 1);
    expectedRefusal = NULL;
}

static void peUnqualifiedMappings(void)
{
    static const PE_REFUSAL mappings[] = {
        { "MmAllocateMappingAddress", 0, 8, 0, 1, PE_NO_MAPPING_SERVICES },
        { "MmFreeMappingAddress", 0, 8, 0, 0, PE_NO_MAPPING_SERVICES },
        { "MmMapLockedPagesWithReservedMapping", 0, 16, 0, 1, PE_NO_MAPPING_SERVICES },
        { "MmUnmapReservedMapping", 0, 12, 0, 0, PE_NO_MAPPING_SERVICES }
    };
    pid_t child = fork();
    int status;

    if (!child) {
        unsigned i, qualified;
        for (qualified = 0; qualified <= 1; ++qualified) {
            initializePeProfile(0, 1, qualified, NULL, NULL);
            for (i = 0; i < sizeof(mappings) / sizeof(mappings[0]); ++i) {
                const PE_REFUSAL *entry = &mappings[i];
                ULONG slot = indexOf(entry->name);
                CHECK(!WkW120CanSupply98(entry->name));
                if (slot < WkW120Count)
                    callPeRefusal(entry, WkW120HostThunks[slot]);
            }
        }
        _exit(failures != 0);
    }
    CHECK(child > 0 && waitpid(child, &status, 0) == child &&
          WIFEXITED(status) && !WEXITSTATUS(status));
}

static ULONG_PTR peExpectedEntry;

static void peEntryTrap(int signum, siginfo_t *info, void *context)
{
    const ucontext_t *state = context;
    (void)signum;
    (void)info;
    _exit((ULONG_PTR)state->uc_mcontext.gregs[REG_EIP] != peExpectedEntry + 1);
}

static void callPeProvider(unsigned slot)
{
    struct sigaction action = {0};
    unsigned char *entry = W120Target[slot];
    long pageSize = sysconf(_SC_PAGESIZE);

    if (!entry || entry == WkW120PeRefusal[slot].Address || pageSize <= 0)
        _exit(1);
    peExpectedEntry = (ULONG_PTR)entry;
    action.sa_sigaction = peEntryTrap;
    action.sa_flags = SA_SIGINFO;
    if (sigemptyset(&action.sa_mask) || sigaction(SIGTRAP, &action, NULL) ||
            mprotect((void *)(peExpectedEntry & ~((ULONG_PTR)pageSize - 1)),
                     (size_t)pageSize, PROT_READ | PROT_WRITE | PROT_EXEC))
        _exit(1);

    /* Stop at the selected form's entry in this child so it never sees
     * dummy arguments. The real PE thunk and its target slot stay intact. */
    *(volatile unsigned char *)entry = 0xcc; /* int3 */
    ((void (*)(void))WkW120HostThunks[slot])();
    _exit(1);
}

static unsigned pePageReserved, pePageCommitted, pePageLocked;
#define PE_MAPPING_BASE 0xc1000000UL

static unsigned long WK_CDECL pePageReserve(unsigned long arena, unsigned long count, unsigned long flags)
{
    CHECK(arena == 0x80080000UL && count == 1 && flags == 8 && !pePageReserved);
    pePageReserved = 1;
    return PE_MAPPING_BASE;
}

static unsigned long WK_CDECL pePageCommit(unsigned long page, unsigned long count,
    unsigned long handle, unsigned long pager, unsigned long flags)
{
    (void)page; (void)count; (void)handle; (void)pager; (void)flags;
    CHECK(!"reserved MDLs use CommitPhys");
    return 0;
}

static unsigned long WK_CDECL pePageFree(unsigned long linear, unsigned long flags)
{
    CHECK(linear == PE_MAPPING_BASE && !flags && pePageReserved &&
          !pePageCommitted && !pePageLocked);
    pePageReserved = 0;
    return 1;
}

static unsigned long WK_CDECL pePageCommitPhys(unsigned long page, unsigned long count,
    unsigned long frame, unsigned long flags)
{
    CHECK(page == PE_MAPPING_BASE / PAGE_SIZE && count == 1 && frame == 0x51 &&
          flags == 0x20000 && pePageReserved && !pePageCommitted);
    pePageCommitted = 1;
    return 1;
}

static unsigned long WK_CDECL pePageDecommit(unsigned long page, unsigned long count, unsigned long flags)
{
    CHECK(page == PE_MAPPING_BASE / PAGE_SIZE && count == 1 && !flags &&
          pePageCommitted && !pePageLocked);
    pePageCommitted = 0;
    return 1;
}

static unsigned long WK_CDECL pePageLock(unsigned long page, unsigned long count, unsigned long flags)
{
    CHECK(page == PE_MAPPING_BASE / PAGE_SIZE && count == 1 && !flags &&
          pePageCommitted && !pePageLocked);
    pePageLocked = 1;
    return 1;
}

static unsigned long WK_CDECL pePageUnlock(unsigned long page, unsigned long count, unsigned long flags)
{
    CHECK(page == PE_MAPPING_BASE / PAGE_SIZE && count == 1 && !flags && pePageLocked);
    pePageLocked = 0;
    return 1;
}

static ULONG WK_CDECL pePageQuery(ULONG page, ULONG count, PULONG entry, ULONG flags)
{
    if (page == PE_MAPPING_BASE / PAGE_SIZE && count == 1 && !flags) {
        *entry = pePageCommitted ? 0x51003UL : 0;
        return 1;
    }
    return mapQueryPtes(page, count, entry, flags);
}

static void peQualifiedMappings(void)
{
    typedef PVOID (NTAPI *ALLOCATE)(SIZE_T, ULONG);
    typedef VOID (NTAPI *FREE)(PVOID, ULONG);
    typedef PVOID (NTAPI *MAP)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE);
    typedef VOID (NTAPI *UNMAP)(PVOID, ULONG, PMDL);
    static const WK_XP_9X_PAGES pages = { pePageReserve, pePageCommit, pePageFree,
        pePageCommitPhys, pePageDecommit, pePageLock, pePageUnlock, NULL, NULL, NULL, 0 };
    static const char *const names[] = { "MmAllocateMappingAddress", "MmFreeMappingAddress",
        "MmMapLockedPagesWithReservedMapping", "MmUnmapReservedMapping" };
    unsigned profile;

    for (profile = 0; profile < 3; ++profile) {
        struct { MDL Mdl; PFN_NUMBER Frame; } mdl = {0};
        ULONG slots[4], i;
        PVOID base, mapped;

        initializePeProfile(profile, 1, 1, &pages, pePageQuery);
        for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
            slots[i] = indexOf(names[i]);
            if (slots[i] >= WkW120Count)
                return;
            CHECK(WkW120CanSupply98(names[i]));
            CHECK(approxForm(names[i]) && W120Target[slots[i]] == approxForm(names[i]));
        }
        base = ((ALLOCATE)WkW120HostThunks[slots[0]])(PAGE_SIZE, 7);
        CHECK(base == (PVOID)PE_MAPPING_BASE && pePageReserved);
        if (base != (PVOID)PE_MAPPING_BASE)
            return;
        mdl.Mdl.Size = sizeof(mdl);
        mdl.Mdl.StartVa = (PVOID)0xc0800000UL;
        mdl.Mdl.ByteOffset = 0x100;
        mdl.Mdl.ByteCount = 0x200;
        mdl.Mdl.MdlFlags = MDL_PAGES_LOCKED;
        mdl.Frame = 0x51;
        mapped = ((MAP)WkW120HostThunks[slots[2]])(base, 7, &mdl.Mdl, MmCached);
        CHECK(mapped == (PUCHAR)base + 0x100 && pePageCommitted && pePageLocked);
        ((UNMAP)WkW120HostThunks[slots[3]])(mapped, 7, &mdl.Mdl);
        CHECK(!pePageCommitted && !pePageLocked && !mdl.Mdl.MappedSystemVa &&
              mdl.Mdl.MdlFlags == MDL_PAGES_LOCKED);
        ((FREE)WkW120HostThunks[slots[1]])(base, 7);
        CHECK(!pePageReserved);
    }
    puts("Qualified FE, SE and Me reserved mapping PE providers exercised");
}

extern VOID WkW120TestDropMappingQuery(PVOID address);

static void peMissingTeardownService(void)
{
    /* The first four lose the saved callback; the last four keep every
     * wrapper callable and have the running VMM report the slot gone, as a
     * reload without it does. */
    enum { MISSING_QUERY, MISSING_UNLOCK, MISSING_DECOMMIT, MISSING_FREE,
           GONE_QUERY, GONE_UNLOCK, GONE_DECOMMIT, GONE_FREE };
    volatile unsigned service;
    for (service = MISSING_QUERY; service <= GONE_FREE; ++service) {
        int status;
        pid_t child = fork();
        if (child == 0) {
            static WK_XP_9X_PAGES pages = { pePageReserve, pePageCommit, pePageFree,
                pePageCommitPhys, pePageDecommit, pePageLock, pePageUnlock, NULL, NULL, NULL, 0 };
            static struct { MDL Mdl; PFN_NUMBER Frame; } mdl;
            PVOID (NTAPI *allocate)(SIZE_T, ULONG);
            PVOID (NTAPI *map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE);
            VOID (NTAPI *unmap)(PVOID, ULONG, PMDL);
            VOID (NTAPI *release)(PVOID, ULONG);
            PVOID base;
            initializePeProfile(1, 1, 1, &pages, pePageQuery);
            allocate = (PVOID (NTAPI *)(SIZE_T, ULONG))form("MmAllocateMappingAddress");
            map = (PVOID (NTAPI *)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE))
                form("MmMapLockedPagesWithReservedMapping");
            unmap = (VOID (NTAPI *)(PVOID, ULONG, PMDL))form("MmUnmapReservedMapping");
            release = (VOID (NTAPI *)(PVOID, ULONG))form("MmFreeMappingAddress");
            mdl.Mdl.Size = sizeof(mdl);
            mdl.Mdl.StartVa = (PVOID)0xc0800000UL;
            mdl.Mdl.ByteCount = PAGE_SIZE;
            mdl.Mdl.MdlFlags = MDL_PAGES_LOCKED;
            mdl.Frame = 0x51;
            base = allocate(PAGE_SIZE, 7);
            CHECK(base && map(base, 7, &mdl.Mdl, MmCached) == base);
            switch (service) {
            case MISSING_QUERY: WkW120TestDropMappingQuery(base); break;
            case MISSING_UNLOCK: pages.Unlock = NULL; break;
            case MISSING_DECOMMIT: pages.Decommit = NULL; break;
            case MISSING_FREE: pages.Free = NULL; break;
            case GONE_QUERY: pages.Missing = WK_9X_SLOT_QUERY; break;
            case GONE_UNLOCK: pages.Missing = WK_9X_SLOT_UNLOCK; break;
            case GONE_DECOMMIT: pages.Missing = WK_9X_SLOT_DECOMMIT; break;
            case GONE_FREE: pages.Missing = WK_9X_SLOT_FREE; break;
            }
            irql = APC_LEVEL;
            xpTerminalArmed = 1;
            if (!setjmp(xpTerminal)) {
                if (service == MISSING_FREE || service == GONE_FREE) release(base, 7);
                else unmap(base, 7, &mdl.Mdl);
                CHECK(!"teardown returned without its VMM services");
            } else {
                CHECK(xpStopCode == 0xe1200001UL &&
                    xpStopParameters[0] == PE_MAPPING_BASE &&
                    xpStopParameters[1] == PE_MAPPING_BASE / PAGE_SIZE &&
                    xpStopParameters[2] == 4 && !xpStopParameters[3]);
                CHECK(pePageLocked && pePageCommitted && mdl.Mdl.MappedSystemVa == base &&
                    (mdl.Mdl.MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
            }
            _exit(failures != 0);
        }
        CHECK(child > 0 && waitpid(child, &status, 0) == child &&
            WIFEXITED(status) && !WEXITSTATUS(status));
    }
}

static PVOID WK_CDECL peRetainedExport(const char *name)
{
    if (!strcmp(name, "MmUnmapReservedMapping"))
        return WkW120HostThunks[indexOf(name)];
    return NULL;
}

static void peRequalifyMappings(void)
{
    typedef PVOID (NTAPI *ALLOCATE)(SIZE_T, ULONG);
    typedef VOID (NTAPI *FREE)(PVOID, ULONG);
    static const WK_XP_9X_PAGES pages = { pePageReserve, pePageCommit, pePageFree,
        pePageCommitPhys, pePageDecommit, pePageLock, pePageUnlock, NULL, NULL, NULL, 0 };
    static const PE_REFUSAL mapping = { "MmAllocateMappingAddress", 0, 8, 0, 1,
        PE_NO_MAPPING_SERVICES };
    static const char *const names[] = { "MmAllocateMappingAddress", "MmFreeMappingAddress",
        "MmMapLockedPagesWithReservedMapping", "MmUnmapReservedMapping" };
    static WK_W120_REGISTERED published[sizeof(names) / sizeof(names[0])];
    struct { MDL Mdl; PFN_NUMBER Frame; } mdl = {0};
    PVOID (NTAPI *map)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE);
    VOID (NTAPI *unmap)(PVOID, ULONG, PMDL);
    UNICODE_STRING name;
    WCHAR wide[48];
    LOOKUP_FN lookup;
    LEVEL level;
    unsigned i, j, slot = indexOf(mapping.name);
    int before = failures;
    PVOID base;

    if (slot >= WkW120Count)
        return;
    initializePeProfile(1, 1, 1, &pages, pePageQuery);
    CHECK(WkW120MdlReservationServices() == &pages);
    {
        extern ULONG NTAPI WkW120Set9xLookup(void *(WK_CDECL *)(const char *));
        WkW120Set9xLookup(peRetainedExport);
    }
    lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
    level = (LEVEL)form("IoIsWdmVersionAvailable");
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        CHECK(WkW120CanSupply98(names[i]));
        published[i].Module = "ntoskrnl.exe";
        published[i].Name = names[i];
        published[i].Address = form(names[i]);
    }
    WkW120SetRegisteredLevel(published, i, 0x120);
    CHECK(Wk600ReportedLevel() == 0x120 && !level(1, 0x20));
    base = ((ALLOCATE)WkW120HostThunks[slot])(PAGE_SIZE, 7);
    map = (PVOID (NTAPI *)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE))
        WkW120HostThunks[indexOf(names[2])];
    unmap = (VOID (NTAPI *)(PVOID, ULONG, PMDL))WkW120HostThunks[indexOf(names[3])];
    mdl.Mdl.Size = sizeof(mdl);
    mdl.Mdl.StartVa = (PVOID)0xc0800000UL;
    mdl.Mdl.ByteCount = PAGE_SIZE;
    mdl.Mdl.MdlFlags = MDL_PAGES_LOCKED;
    mdl.Frame = 0x51;
    CHECK(base && map(base, 7, &mdl.Mdl, MmCached) == base);

    for (i = 0; i < 2; ++i) {
        if (i) {
            CHECK(!WkW120QualifyPageQuery(NULL));
            CHECK(!WkW120SetPageServices(NULL));
            CHECK(!WkW120MdlReservationServices());
            CHECK(Wk600ReportedLevel() == 0 && !level(1, 0x20));
            CHECK(level(1, 0));
        }
        for (j = 0; j < sizeof(names) / sizeof(names[0]); ++j) {
            unsigned c;
            for (c = 0; names[j][c]; ++c) wide[c] = (WCHAR)names[j][c];
            wide[c] = 0;
            RtlInitUnicodeString(&name, wide);
            CHECK(lookup(&name) == (i ? NULL : published[j].Address));
            CHECK(WkW120CanSupply98(names[j]) == !i);
        }
    }
    if (!WkW120MdlReservationServices())
        callPeRefusal(&mapping, WkW120HostThunks[slot]);
    irql = APC_LEVEL;
    unmap(base, 7, &mdl.Mdl);
    CHECK(!pePageCommitted && !pePageLocked && !mdl.Mdl.MappedSystemVa &&
          mdl.Mdl.MdlFlags == MDL_PAGES_LOCKED);
    CHECK(!map(base, 7, &mdl.Mdl, MmCached));
    ((FREE)WkW120HostThunks[indexOf(names[1])])(base, 7);
    CHECK(!pePageReserved);
    irql = PASSIVE_LEVEL;

    WkW120QualifyPageQuery(pePageQuery);
    WkW120SetPageServices(&pages);
    CHECK(WkW120MdlReservationServices() == &pages);
    CHECK(!lookup(&name) && Wk600ReportedLevel() == 0 && !level(1, 0x20));
    WkW120SetRegisteredLevel(published, 1, 0);
    CHECK(!lookup(&name) && Wk600ReportedLevel() == 0 && !level(1, 0x20));
    WkW120SetRegisteredLevel(published, sizeof(published) / sizeof(published[0]), 0x120);
    CHECK(lookup(&name) == published[3].Address && Wk600ReportedLevel() == 0x120 && !level(1, 0x20));
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(WkW120CanSupply98(names[i]));
    base = ((ALLOCATE)WkW120HostThunks[slot])(PAGE_SIZE, 7);
    CHECK(base == (PVOID)PE_MAPPING_BASE && pePageReserved);
    if (base)
        ((FREE)WkW120HostThunks[indexOf(names[1])])(base, 7);
    CHECK(!pePageReserved);
    if (failures == before)
        puts("Resident WKW120.SYS mapping detector and direct PE entry requalified");
}

static void peRemoveLocks(void)
{
    typedef VOID (NTAPI *INIT)(PIO_REMOVE_LOCK, ULONG, ULONG, ULONG, ULONG);
    typedef NTSTATUS (NTAPI *ACQUIRE)(PIO_REMOVE_LOCK, PVOID, PCSTR, ULONG, ULONG);
    typedef VOID (NTAPI *RELEASE)(PIO_REMOVE_LOCK, PVOID, ULONG);
    INIT init = WkW120HostThunks[indexOf("IoInitializeRemoveLockEx")];
    ACQUIRE acquire = WkW120HostThunks[indexOf("IoAcquireRemoveLockEx")];
    RELEASE release = WkW120HostThunks[indexOf("IoReleaseRemoveLockEx")];
    RELEASE releaseAndWait = WkW120HostThunks[indexOf("IoReleaseRemoveLockAndWaitEx")];
    IO_REMOVE_LOCK lock;

    init(&lock, 0, 0, 0, sizeof(lock));
    CHECK(acquire(&lock, NULL, __FILE__, __LINE__, sizeof(lock)) == STATUS_SUCCESS);
    release(&lock, NULL, sizeof(lock));
    CHECK(acquire(&lock, NULL, __FILE__, __LINE__, sizeof(lock)) == STATUS_SUCCESS);
    releaseAndWait(&lock, NULL, sizeof(lock));
    CHECK(acquire(&lock, NULL, __FILE__, __LINE__, sizeof(lock)) == STATUS_DELETE_PENDING);
}

static void peRefusalProfiles(void)
{
    static const char *const names[] = { "98 FE", "98 SE", "Me" };
    unsigned profile, option;
    for (profile = 0; profile < 3; ++profile) {
        for (option = 0; option <= 1; ++option) {
            int status;
            pid_t child = fork();
            if (!child) {
                unsigned i, refused = 0;
                unsigned mask = option ? 4 : 4 | (profile ? 2 : 1);
                initializePeProfile(6, 2, 0, NULL, NULL);
                initializePeProfile(1, 1, 1, NULL, NULL);
                initializePeProfile(profile, option, 1, NULL, NULL);
                for (i = 0; i < sizeof(peRefusals) / sizeof(peRefusals[0]); ++i) {
                    const PE_REFUSAL *entry = &peRefusals[i];
                    unsigned slot = indexOf(entry->name);
                    if (slot >= WkW120Count)
                        continue;
                    if (entry->mask & mask) {
                        int callStatus;
                        pid_t call = fork();
                        ++refused;
                        if (!call) {
                            callPeRefusal(entry, WkW120HostThunks[slot]);
                            _exit(failures != 0);
                        }
                        if (call < 0 || waitpid(call, &callStatus, 0) != call ||
                                !WIFEXITED(callStatus) || WEXITSTATUS(callStatus)) {
                            printf("%s option %u refusal failed for %s\n", names[profile], option, entry->name);
                            CHECK(0);
                        }
                    } else {
                        pid_t call = fork();
                        int callStatus;
                        if (!call)
                            callPeProvider(slot);
                        CHECK(call > 0 && waitpid(call, &callStatus, 0) == call &&
                              WIFEXITED(callStatus) && !WEXITSTATUS(callStatus));
                    }
                }
                {
                    typedef NTSTATUS (NTAPI *REGISTER)(PVOID, PVOID, PLARGE_INTEGER);
                    REGISTER reg = WkW120HostThunks[indexOf("CmRegisterCallback")];
                    LARGE_INTEGER cookie;
                    cookie.QuadPart = 0;
                    if (option)
                        CHECK(reg((PVOID)1, NULL, &cookie) == STATUS_SUCCESS && cookie.QuadPart != 0);
                }
                if (profile == 0 || option)
                    peRemoveLocks();
                /* The target-change worker is refused with the option off (record 0109). */
                CHECK(refused == (option ? 11u : profile ? 63u : 61u));
                {
                    /* Without the option the installed version of each edition,
                     * with it the version the level reports. */
                    static const ULONG installed[3][3] = {
                        { 4, 10, 1998 }, { 4, 10, 2222 }, { 4, 90, 3000 }
                    };
                    static const ULONG level120[3] = { 5, 1, 2600 };
                    const ULONG *want = option ? level120 : installed[profile];
                    typedef BOOLEAN (NTAPI *VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
                    ULONG major = 0, minor = 0, build = 0;
                    /* The VxD gives the level it registered before a driver asks. */
                    if (option)
                        WkW120SetRegisteredLevel(NULL, 0, 0x120);
                    (void)((VERSION)WkW120HostThunks[indexOf("PsGetVersion")])(&major, &minor, &build,
                                                                              NULL);
                    CHECK(major == want[0] && minor == want[1] && build == want[2]);
                }
                printf("%s option %u: %u PE refusal calls checked\n", names[profile], option, refused);
                _exit(failures != 0);
            }
            CHECK(child > 0 && waitpid(child, &status, 0) == child &&
                  WIFEXITED(status) && !WEXITSTATUS(status));
        }
    }
}

static void scopedExportAbi(void)
{
    typedef KIRQL (FASTCALL *XP_ACQUIRE)(PKSPIN_LOCK);
    typedef NTSTATUS (NTAPI *XP_DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
    XP_ACQUIRE acquire = WkW120HostThunks[indexOf("KeAcquireSpinLockRaiseToSynch")];
    XP_DELAY delay = WkW120HostThunks[indexOf("KeDelayExecutionThread")];
    KSPIN_LOCK lock = 0;
    LARGE_INTEGER interval;
    void *argument = &lock;
    ULONG_PTR result, saved, imbalance;

    /* Force the XP argument locations and check ESP before compiler cleanup
     * could conceal a mismatched RET. Restore ESP even on an ABI failure. */
    irql = APC_LEVEL;
    result = (ULONG_PTR)acquire;
    __asm__ volatile (
        "movl %%esp, %[saved]\n\t"
        "andl $-16, %%esp\n\t"
        "movl %%esp, %[imbalance]\n\t"
        "call *%%eax\n\t"
        "subl %%esp, %[imbalance]\n\t"
        "movl %[saved], %%esp"
        : "+a"(result), "+c"(argument), [saved] "=&S"(saved), [imbalance] "=&D"(imbalance)
        : : "edx", "cc", "memory");
    CHECK(!imbalance && (KIRQL)result == APC_LEVEL && irql == DISPATCH_LEVEL);
    irql = PASSIVE_LEVEL;

    interval.QuadPart = -10000;
    expectedDelay = &interval;
    delayStatus = STATUS_TIMEOUT;
    delayCalls = 0;
    argument = &interval;
    result = (ULONG_PTR)delay;
    __asm__ volatile (
        "movl %%esp, %[saved]\n\t"
        "andl $-16, %%esp\n\t"
        "subl $4, %%esp\n\t"
        "movl %%esp, %[imbalance]\n\t"
        "pushl %%ecx\n\t"
        "pushl $1\n\t"  /* Alertable */
        "pushl $1\n\t"  /* UserMode */
        "call *%%eax\n\t"
        "subl %%esp, %[imbalance]\n\t"
        "movl %[saved], %%esp"
        : "+a"(result), "+c"(argument), [saved] "=&S"(saved), [imbalance] "=&D"(imbalance)
        : : "edx", "cc", "memory");
    CHECK(!imbalance && (NTSTATUS)result == STATUS_SUCCESS && delayCalls == 1);
    expectedDelay = NULL;
}

static void thunkReachedSlot(void)
{
    _exit(0);
}

static void unmatchedExports(BOOLEAN initialize)
{
    WKW120_PLATFORM98 unmatched = {0};
    ULONG i;
    unsigned gated = 0;

    WkW120Set98Platform(&unmatched);
    if (initialize)
        CHECK(WkW120Initialize() == STATUS_SUCCESS);
    /* Execute the actual generated x86 jumps. Platform entries keep their
     * real targets and use typed calls. For other DDIs, substitute a target
     * in the child only, so the test exercises dispatch without making
     * unrelated kernel API calls with incomplete guest objects. */
    for (i = 0; i < WkW120Count; ++i) {
        const char *name = WkW120Table[i].Name;
        PVOID target = WkW120HostThunks[i];
        pid_t child;
        int status;
        unsigned signature;

        if (initialize)
            CHECK(W120Target[i] != NULL);
        CHECK(target != NULL);
        if (!directPlatformThunk(name)) {
            if (!initialize)
                continue;
            signature = 4;
        } else {
            ++gated;
            if (!strcmp(name, "KeEnterCriticalRegion") ||
                !strcmp(name, "KeLeaveCriticalRegion"))
                signature = 0;
            else if (!strcmp(name, "PoRegisterSystemState"))
                signature = 1;
            else if (!strcmp(name, "PoUnregisterSystemState") ||
                     !strcmp(name, "MmFreePagesFromMdl"))
                signature = 2;
            else if (!strcmp(name, "MmAllocatePagesForMdl"))
                signature = 3;
            else if (!strcmp(name, "ExEnterCriticalRegionAndAcquireResourceExclusive") ||
                     !strcmp(name, "ExEnterCriticalRegionAndAcquireResourceShared")) {
                /* These exports have no callable target before initialization. */
                if (!initialize) continue;
                signature = 5;
            } else if (!strcmp(name, "ExReleaseResourceAndLeaveCriticalRegion")) {
                if (!initialize) continue;
                signature = 6;
            } else {
                CHECK(!"the new platform export needs a typed invocation");
                continue;
            }
        }
        child = fork();
        if (!child) {
            ULONG value = 0;
            PHYSICAL_ADDRESS low, high, skip;
            MDL mdl = {0};

            low.QuadPart = skip.QuadPart = 0;
            high.QuadPart = 0xffffff;
            switch (signature) {
            case 0: ((VOID (NTAPI *)(VOID))target)(); break;
            case 1: {
                PVOID (NTAPI *reg)(PVOID, ULONG) = target;
                if (reg(&value, 0x80000001u) || value)
                    _exit(1);
                xpTerminalArmed = 1;
                if (setjmp(xpTerminal) == 0) {
                    reg(NULL, 0x10);
                    xpTerminalArmed = 0;
                    _exit(1);
                }
                xpTerminalArmed = 0;
                if (xpStopCode != 0xa0 || xpStopParameters[0] != 2 ||
                        xpStopParameters[1] != 0x20078 || xpStopParameters[2] ||
                        xpStopParameters[3] || aggregateCalls)
                    _exit(1);
                break;
            }
            case 2:
                ((VOID (NTAPI *)(PVOID))target)(!strcmp(name, "PoUnregisterSystemState") ?
                    (PVOID)&value : (PVOID)&mdl);
                if (value)
                    _exit(1);
                break;
            case 3:
                if (((PMDL (NTAPI *)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
                        SIZE_T))target)(low, high, skip, 4096))
                    _exit(1);
                break;
            case 4:
                memset(W120Target, 0, WkW120Count * sizeof(W120Target[0]));
                W120Target[i] = (PVOID)thunkReachedSlot;
                ((VOID (*)(VOID))target)();
                _exit(1);
            case 5:
                if (((PVOID (NTAPI *)(PERESOURCE))target)(NULL))
                    _exit(1);
                break;
            case 6:
                ((VOID (FASTCALL *)(PERESOURCE))target)(NULL);
                break;
            }
            _exit(0);
        }
        if (child < 0 || waitpid(child, &status, 0) != child ||
                !WIFEXITED(status) || WEXITSTATUS(status)) {
            printf("unmatched export failed: %s\n", name);
            CHECK(0);
        }
    }
    /* The option-only platform names (the four reserved mappings and the
     * target-change worker) take the generated option refusal for a direct
     * importer, checked with the PE refusals, so they are not gated here. */
    CHECK(gated == 9);
    WkW120State = 0;
}

#endif

/* The production forms take both I/O-space routines from the boot imports.
 * qa/wdxp_memory_test.c exercises the map and unmap call paths. */
PVOID NTAPI MmMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    (void)physical;
    (void)bytes;
    (void)cache;
    return NULL;
}
VOID NTAPI MmUnmapIoSpace(PVOID address, SIZE_T bytes)
{
    (void)address;
    (void)bytes;
}

#include "halbeep_test.h"

ULONG WkTestBeepDisable(VOID) { CHECK(beepActive); return beepTestDisable(); }
VOID WkTestBeepRestore(ULONG flags) { beepTestRestore(flags); }
UCHAR WkTestBeepRead(USHORT port) { return beepTestRead(port); }
VOID WkTestBeepWrite(USHORT port, UCHAR value) { beepTestWrite(port, value); }

#define CONTROLLER_TEST_IRQL irql
#define CONTROLLER_TEST_ALLOW_ALLOC() (poolFails = 0)
#define CONTROLLER_TEST_SET_IRQL(level) irql = (level)
#include "controller_test.h"

static void controllerObjects(void)
{
    unsigned before = poolFrees;
    poolFails = 1;
    poolPoison = 1;
    testController(form);
    poolPoison = 0;
    poolFails = 0;
    CHECK(poolFrees == before + 2);
}

#include "wkw120mdl2k_test.h"
enum { KMDF_WAIT_PRESENT, KMDF_WAIT_ABSENT, KMDF_WAIT_UNKNOWN };

static struct {
    int missing, noEntry, badImage, entryFails, tableFails, removalFails, missingExport;
    int removeLockDetection, missingNativeRelease, nativeReleaseLookups;
    PVOID removeLockWait, requestEject;
    int nativeEject;
    int takeDriverReference;
    ULONG *driverCount;
    int noColdContext, notReady, loads, entryLookups, validations, starts, freed, removed, stopped, kernel, wdf;
    char lastLog[320], previousLog[320];
    void *bindPath;
    long bindStatus, entryStatus;
    char entryReturnLog[320], driverObjectLog[80];
    char entryStartLog[320], entryObjectLog[80];
    char order[16];
    unsigned at;
    PVOID zwLoad, zwUnload, zwQuery, zwQueryValue;
    void *exports[8];
    int exportCalls, logCalls, yields, exitWhileWaiting;
    int callOpen, callOpens, callCloses, callAddFails, callRemoveFails;
    PVOID callForm;
    WKW120_KMDF_BRIDGE *bridge;
} kmdf;

typedef long (WKW120_STDCALL *KMDF_DIAGNOSTICS)(void *, void *);
typedef long (WKW120_STDCALL *KMDF_QUERY)(void *);
typedef long (WKW120_STDCALL *KMDF_REGISTER)(void *, void *, void *);
typedef long (WKW120_STDCALL *KMDF_BIND)(void *, void *, void *, void **);

unsigned wkKmdfTestResolvedExports(void);
void wkKmdfTestHoldBusy(void *owner, int clearReady);
void wkKmdfTestReset(void);

static void kmdfEvent(char event)
{
    kmdf.order[kmdf.at++] = event;
    kmdf.order[kmdf.at] = 0;
}

static void kmdfUnload(PDRIVER_OBJECT driver)
{
    CHECK(driver->DriverExtension->DriverObject == driver);
    ++kmdf.stopped;
    kmdfEvent(kmdf.stopped == 1 && kmdf.starts == 2 ? 'F' : 'L');
}

static void kmdfCheckName(PUNICODE_STRING path, const char *name)
{
    unsigned i;
    CHECK(path->Length == strlen(name) * sizeof(WCHAR));
    for (i = 0; name[i] && i < path->Length / sizeof(WCHAR); ++i)
        CHECK(path->Buffer[i] == (WCHAR)(unsigned char)name[i]);
}

static NTSTATUS NTAPI kmdfEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    /* Check the offset before reading the header so a bare allocation is safe to test. */
    CHECK((UCHAR *)driver == (UCHAR *)lastPoolAllocation + 0x18);
    if ((UCHAR *)driver == (UCHAR *)lastPoolAllocation + 0x18) {
        ULONG *count = (ULONG *)((UCHAR *)driver - 0x18);
        CHECK(*(ULONG *)((UCHAR *)driver - 4) == 0x53535353UL);
        CHECK(*count == 0x40000000UL);
        if (kmdf.takeDriverReference) {
            ++*count;
            kmdf.driverCount = count;
        }
    }
    CHECK(driver->Flags & 1);
    CHECK(!strcmp(kmdf.lastLog,
                  "WKW120: KMDF driver object count 0x40000000 flags 0x00000001"));
    CHECK(strstr(kmdf.entryStartLog, kmdf.starts ? "wdf01000.sys DriverEntry start" :
                                                "wdfldr.sys DriverEntry start"));
    CHECK(driver->Type == 4 && driver->Size == sizeof(*driver));
    CHECK(driver->DriverExtension->DriverObject == driver && driver->DriverSize == 4096);
    CHECK(driver->DriverStart == (PVOID)((ULONG_PTR)kmdfEntry - 0x30) && driver->DriverUnload == NULL);
    CHECK(path->Length > 0 && path->Buffer[path->Length / sizeof(WCHAR)] == 0);
    kmdfCheckName(path, kmdf.starts ? WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE :
        WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\WkWdfLdr");
    kmdfCheckName(&driver->DriverName, kmdf.starts ? "\\Driver\\WkWdf01000" : "\\Driver\\WkWdfLdr");
    CHECK(kmdf.kernel && kmdf.wdf && irql == PASSIVE_LEVEL);
    if (!kmdf.starts) {
        int yields = kmdf.yields;
        CHECK(((KMDF_DIAGNOSTICS)kmdf.exports[0])(NULL, NULL) == WKW120_KMDF_UNSUPPORTED);
        CHECK(kmdf.yields == yields);
    } else {
        int logCalls = kmdf.logCalls;
        CHECK(((KMDF_REGISTER)kmdf.exports[3])(&kmdf, path, driver) == 33);
        CHECK(!strcmp(kmdf.lastLog, "WKW120: KMDF WdfRegisterLibrary returned 33"));
        CHECK(kmdf.logCalls == logCalls + 1);
    }
    ++kmdf.starts;
    driver->DriverUnload = kmdfUnload;
    return kmdf.entryFails ? STATUS_UNSUCCESSFUL : kmdf.entryStatus;
}

static long kmdfValidateImage(int framework, const char *path, const void *entry,
    WKW120_KMDF_IMAGE *image)
{
    CHECK(strstr(kmdf.lastLog, "KMDF image check start"));
    CHECK(kmdf.entryLookups == ++kmdf.validations && entry == (PVOID)kmdfEntry);
    CHECK(strstr(path, framework ? "wdf01000.sys" : "wdfldr.sys") != NULL);
    if (kmdf.badImage) return WKW120_KMDF_BAD_IMAGE;
    image->EntryRva = 0x30;
    image->Size = 4096;
    return 0;
}

static long kmdfLoad(void *ctx, const char *path, unsigned long *module)
{
    (void)ctx;
    ++kmdf.loads;
    CHECK(strstr(kmdf.lastLog, "KMDF PELDR load start"));
    CHECK(kmdf.kernel && (!strstr(path, "wdf01000.sys") || kmdf.wdf));
    /* Only wdf01000.sys is bound while the IofCallDriver table is open. */
    CHECK(kmdf.callOpen == (strstr(path, "wdf01000.sys") && !kmdf.callAddFails));
    if (kmdf.missing) return -3;
    if (!strcmp(path, "C:\\Kit\\KMDF\\Build1\\wdfldr.sys")) *module = 11;
    else if (!strcmp(path, "C:\\Kit\\KMDF\\Build1\\wdf01000.sys")) *module = 12;
    else CHECK(0);
    return 0;
}

/* As wkLoadOwnKmdf answers: a file or image PELDR cannot open is not found. */
static long kmdfOwnLoad(int framework, const char *path, unsigned long *module)
{
    long rc;
    CHECK(!!strstr(path, "wdf01000.sys") == framework);
    if (kmdf.notReady) return WKW120_KMDF_NOT_READY;
    rc = kmdfLoad(NULL, path, module);
    return rc == -3 ? WKW120_KMDF_NOT_FOUND : rc;
}

static void *kmdfGetEntry(unsigned long module)
{
    CHECK(module == 11 || module == 12);
    CHECK(strstr(kmdf.lastLog, "KMDF entry lookup start"));
    ++kmdf.entryLookups;
    return kmdf.noEntry ? NULL : (PVOID)kmdfEntry;
}

static void kmdfBridge(const WKW120_REGISTERED *names, unsigned long count, unsigned long level)
{
    WKW120_KMDF_BRIDGE *bridge = (WKW120_KMDF_BRIDGE *)(void *)names;
    CHECK(count == WKW120_KMDF_REGISTERED);
    CHECK(level == 0);
    WkW120SetRegisteredLevel((const void *)names, (ULONG)count, (ULONG)level);
    CHECK(bridge->Api != NULL);
    kmdf.bridge = bridge;
}

static long WKW120_STDCALL kmdfDiagnostics(void *name, void *value)
{
    CHECK(name == &kmdf && value == &kmdf.exportCalls && kmdf.starts == 1);
    CHECK(strstr(kmdf.lastLog, "deferred loader returned 0"));
    ++kmdf.exportCalls;
    return 11;
}

static long WKW120_STDCALL kmdfQueryInterface(void *request)
{
    CHECK(request == &kmdf);
    ++kmdf.exportCalls;
    return 22;
}

static long WKW120_STDCALL kmdfRegisterClass(void *info, void *path, void *bind)
{
    CHECK(info == &kmdf && path == &kmdf.order && bind == &kmdf.exports);
    ++kmdf.exportCalls;
    return -32;
}

static long WKW120_STDCALL kmdfRegister(void *info, void *path, void *driver)
{
    CHECK(info == &kmdf && path && driver && kmdf.starts == 1);
    kmdfCheckName(path, WKW120_KMDF_REGISTRY WKW120_KMDF_OWN_SERVICE);
    ++kmdf.exportCalls;
    return 33;
}

static long WKW120_STDCALL kmdfBind(void *driver, void *path, void *bind, void **globals)
{
    CHECK(driver == &kmdf && path == (kmdf.bindPath ? kmdf.bindPath : (void *)&kmdf.order) &&
          bind == &kmdf.exports && kmdf.starts == 1);
    ++kmdf.exportCalls;
    *globals = bind;
    return kmdf.bindStatus ? kmdf.bindStatus : 44;
}

static long WKW120_STDCALL kmdfBindClass(void *bind, void *classBind, void *globals)
{
    CHECK(bind == &kmdf.exports && classBind == &kmdf.order && globals == &kmdf);
    ++kmdf.exportCalls;
    return 0;
}

static long WKW120_STDCALL kmdfUnbind(void *path, void *bind, void *globals)
{
    CHECK(path == &kmdf.order && bind == &kmdf.exports && globals == &kmdf);
    ++kmdf.exportCalls;
    return 66;
}

static long WKW120_STDCALL kmdfUnbindClass(void *bind, void *classBind, void *globals)
{
    CHECK(bind == &kmdf.exports && classBind == &kmdf.order && globals == &kmdf);
    ++kmdf.exportCalls;
    return 77;
}

static void *kmdfExport(const char *name)
{
    if (!strcmp(name, "WdfLdrDiagnosticsValueByNameAsULONG")) return (PVOID)kmdfDiagnostics;
    if (!strcmp(name, "WdfLdrQueryInterface")) return (PVOID)kmdfQueryInterface;
    if (!strcmp(name, "WdfRegisterClassLibrary")) return (PVOID)kmdfRegisterClass;
    if (!strcmp(name, "WdfRegisterLibrary")) return (PVOID)kmdfRegister;
    if (!strcmp(name, "WdfVersionBind")) return (PVOID)kmdfBind;
    if (!strcmp(name, "WdfVersionBindClass")) return (PVOID)kmdfBindClass;
    if (!strcmp(name, "WdfVersionUnbind")) return (PVOID)kmdfUnbind;
    if (!strcmp(name, "WdfVersionUnbindClass")) return (PVOID)kmdfUnbindClass;
    return NULL;
}

static void *kmdfResolve(void *ctx, unsigned long module, const char *name)
{
    (void)ctx;
    if (module == 10 && !strcmp(name, WKW120_SET_REGISTERED_LEVEL)) return (PVOID)kmdfBridge;
    CHECK(module == 11);
    CHECK(kmdf.validations == 1 && strstr(kmdf.lastLog, "KMDF export lookup start"));
    if (kmdf.missingExport && !strcmp(name, "WdfVersionUnbind")) return NULL;
    return kmdfExport(name);
}

static unsigned kmdfTaggedReleases, kmdfSignals;

static void NTAPI kmdfReleaseNativeLock(PIO_REMOVE_LOCK lock, PVOID tag, ULONG size)
{
    CHECK(lock == kmdfWaitingLock && lock->Common.Removed && lock->Common.IoCount > 0);
    if (tag) {
        CHECK(tag == &kmdf && size == 0x58 && !kmdfTaggedReleases);
        ++kmdfTaggedReleases;
    } else {
        CHECK(size == 0x18);
    }
    if (--lock->Common.IoCount == 0) {
        ++kmdfSignals;
        KeSetEvent(&lock->Common.RemoveEvent, IO_NO_INCREMENT, FALSE);
    }
}

static void *kmdfFindNativeRelease(void)
{
    ++kmdf.nativeReleaseLookups;
    return kmdf.missingNativeRelease ? NULL : (PVOID)kmdfReleaseNativeLock;
}

static long kmdfDetect(void *ctx, unsigned short detector)
{
    (void)ctx;
    CHECK(detector >= 1 && detector <= 4);
    if (detector == 4) return kmdf.nativeEject;
    if (detector == 3)
        return kmdf.removeLockDetection == KMDF_WAIT_UNKNOWN ? -1 :
               kmdf.removeLockDetection == KMDF_WAIT_PRESENT;
    return detector == 2;
}

static long kmdfAdd(void *ctx, unsigned long *table, const char *module, unsigned long functions,
                    unsigned long names, unsigned long base, const char **list,
                    const unsigned short *ordinals, void **addresses)
{
    unsigned long i;
    (void)ctx;
    CHECK(names == functions && base == 1);
    for (i = 0; i < names; ++i) {
        CHECK(ordinals[i] == i && addresses[i] != NULL);
        if (i) CHECK(strcmp(list[i - 1], list[i]) < 0);
    }
    if (!strcmp(module, "ntoskrnl.exe") && names == 1 && !strcmp(list[0], "IofCallDriver")) {
        CHECK(!kmdf.callOpen && kmdf.kernel && kmdf.wdf);
        kmdf.callForm = addresses[0];
        ++kmdf.callOpens;
        if (kmdf.callAddFails) return -11;
        kmdf.callOpen = 1;
        *table = 22;
        return 0;
    }
    if (!strcmp(module, "ntoskrnl.exe")) {
        typedef ULONG_PTR (NTAPI *QUERY_ACTIVE_PROCESSORS)(VOID);
        typedef VOID (NTAPI *SET_TARGET)(PKDPC, CCHAR);
        typedef VOID (NTAPI *LOCK_SECTION)(PVOID);
        typedef USHORT (NTAPI *CAPTURE_STACK)(ULONG, ULONG, PVOID *, PULONG);
        LOCK_SECTION lock;
        CAPTURE_STACK capture;
        ULONG hash = 17;
        KDPC dpc;
        PVOID frame = &dpc;
        CHECK(names == 11u + (kmdf.removeLockDetection == KMDF_WAIT_ABSENT) +
              !kmdf.nativeEject && kmdf.starts == 0);
        if (kmdf.removeLockDetection == KMDF_WAIT_ABSENT) {
            CHECK(!strcmp(*list, "IoReleaseRemoveLockAndWaitEx"));
            kmdf.removeLockWait = *addresses;
            ++list;
            ++addresses;
        }
        if (!kmdf.nativeEject) {
            CHECK(!strcmp(*list, "IoRequestDeviceEject"));
            kmdf.requestEject = *addresses;
            ++list;
            ++addresses;
        }
        CHECK(!strcmp(list[0], "KeNumberProcessors"));
        CHECK(!strcmp(list[1], "KeQueryActiveProcessors"));
        CHECK(!strcmp(list[2], "KeSetTargetProcessorDpc"));
        CHECK(!strcmp(list[3], "MmLockPagableSectionByHandle"));
        CHECK(*(const CCHAR *)addresses[0] == 1);
        CHECK(((QUERY_ACTIVE_PROCESSORS)addresses[1])() == 1);
        dpc.unused = 17;
        ((SET_TARGET)addresses[2])(&dpc, 0);
        CHECK(dpc.unused == 17);
        lock = (LOCK_SECTION)addresses[3];
        kmdfSection[0] = &dpc;
        kmdfSectionLocks = 0;
        lock(NULL);
        CHECK(kmdfSectionLocks == 0);
        lock(kmdfSection);
        lock(kmdfSection);
        CHECK(kmdfSectionLocks == 2);
        slotLockSection = NULL;
        lock(kmdfSection);
        CHECK(kmdfSectionLocks == 2);
        slotLockSection = (PVOID)kmdfNativeLockSection;
        kmdfSection[0] = NULL;
        CHECK(!strcmp(list[4], "PsGetVersion") && !strcmp(list[5], "RtlCaptureStackBackTrace"));
        capture = (CAPTURE_STACK)addresses[5];
        CHECK(capture(1, 1, &frame, &hash) == 0 && frame == &dpc && hash == 0);
        CHECK(capture(0, 0, NULL, NULL) == 0);
        CHECK(!strcmp(list[6], "RtlLengthSid") && !strcmp(list[7], "ZwLoadDriver"));
        CHECK(!strcmp(list[8], "ZwQuerySystemInformation") && !strcmp(list[9], "ZwQueryValueKey"));
        CHECK(!strcmp(list[10], "ZwUnloadDriver"));
        kmdf.zwLoad = addresses[7];
        kmdf.zwQuery = addresses[8];
        kmdf.zwQueryValue = addresses[9];
        kmdf.zwUnload = addresses[10];
        kmdf.kernel = 1;
        *table = 20;
    } else {
        CHECK(!strcmp(module, "wdfldr.sys") && names == 8 && kmdf.starts == 0);
        CHECK(strstr(kmdf.lastLog, "KMDF loader table registration start"));
        for (i = 0; i < names; ++i) {
            CHECK(addresses[i] != kmdfExport(list[i]));
            kmdf.exports[i] = addresses[i];
        }
        if (kmdf.tableFails) return -10;
        kmdf.wdf = 1;
        *table = 21;
    }
    return 0;
}

static long kmdfRemove(void *ctx, unsigned long table)
{
    (void)ctx;
    if (table == 22) {
        CHECK(kmdf.callOpen);
        ++kmdf.callCloses;
        if (kmdf.callRemoveFails) return -1;
        kmdf.callOpen = 0;
        return 0;
    }
    if (kmdf.removalFails) return -1;
    ++kmdf.removed;
    if (table == 21) {
        CHECK(kmdf.wdf);
        kmdf.wdf = 0;
        kmdfEvent('w');
    } else {
        CHECK(table == 20 && kmdf.kernel && !kmdf.wdf);
        kmdf.kernel = 0;
        kmdfEvent('k');
    }
    return 0;
}

static long kmdfFree(void *ctx, unsigned long module)
{
    (void)ctx;
    ++kmdf.freed;
    CHECK(module == 11 || module == 12);
    if (module == 11) {
        CHECK(!kmdf.wdf || !kmdf.starts);
        CHECK(wkKmdfTestResolvedExports() == 0);
    }
    kmdfEvent(module == 12 ? 'f' : 'l');
    return 0;
}

static void kmdfLog(void *ctx, const char *message)
{
    static const char prefix[] = "WKW120: KMDF driver object count ";
    (void)ctx;
    CHECK(message && *message);
    ++kmdf.logCalls;
    if (!strncmp(message, prefix, sizeof(prefix) - 1)) {
        if (strstr(kmdf.lastLog, "DriverEntry start")) {
            snprintf(kmdf.entryStartLog, sizeof(kmdf.entryStartLog), "%s", kmdf.lastLog);
            snprintf(kmdf.entryObjectLog, sizeof(kmdf.entryObjectLog), "%s", message);
        } else {
            snprintf(kmdf.entryReturnLog, sizeof(kmdf.entryReturnLog), "%s", kmdf.lastLog);
            snprintf(kmdf.driverObjectLog, sizeof(kmdf.driverObjectLog), "%s", message);
        }
    }
    strcpy(kmdf.previousLog, kmdf.lastLog);
    snprintf(kmdf.lastLog, sizeof(kmdf.lastLog), "%s", message);
}

static void kmdfCheckDriverObjectLog(const char *returned, const char *object)
{
    CHECK(!strcmp(kmdf.entryReturnLog, returned) && !strcmp(kmdf.driverObjectLog, object));
    /* The entry snapshot follows the start line: the bias and the unload flag. */
    CHECK(strstr(kmdf.entryStartLog, "DriverEntry start") != NULL);
    CHECK(!strcmp(kmdf.entryObjectLog,
                  "WKW120: KMDF driver object count 0x40000000 flags 0x00000001"));
}

static long kmdfColdStatus;
static unsigned kmdfColdCalls;
static long WK_CDECL kmdfColdContext(void) { ++kmdfColdCalls; return kmdfColdStatus; }

static void kmdfPublish(void)
{
    static const WKW120_LOADER loader = {
        .Resolve = kmdfResolve, .Detect = kmdfDetect, .AddTable = kmdfAdd,
        .RemoveTable = kmdfRemove, .FreeLibrary = kmdfFree, .Log = kmdfLog
    };
    static WKW120_KMDF_LOADER platform = {
        &loader, kmdfGetEntry, kmdfValidateImage, kmdfFindNativeRelease, kmdfOwnLoad, NULL
    };
    static const WKW120_NAME names[] = {
        { "IoReleaseRemoveLockAndWaitEx", 3, 0, -1 },
        { "IoRequestDeviceEject", 4, 0, -1 },
        { "KeNumberProcessors", 1, 0, -1 }, { "KeQueryActiveProcessors", 1, 0, -1 },
        { "KeSetTargetProcessorDpc", 1, 0, -1 }, { "MmLockPagableSectionByHandle", 1, 0, -1 },
        { "PsGetVersion", 0, 0, -1 }, { "RtlAnsiCharToUnicodeChar", 2, 0, -1 },
        { "RtlCaptureStackBackTrace", 0, 0, -1 }, { "RtlLengthSid", 1, 0, -1 },
        { "ZwLoadDriver", 0, 0, -1 }, { "ZwQuerySystemInformation", 0, 0, -1 },
        { "ZwQueryValueKey", 0, 0, -1 }, { "ZwUnloadDriver", 0, 0, -1 }
    };
    platform.ColdContext = kmdf.noColdContext ? NULL : kmdfColdContext;
    CHECK(WkW120KmdfPrepareOwn(&platform, "C:\\Kit\\KMDF\\Build1\\", NULL, kmdfColdStatus != 0));
    WkW120KmdfPublish(10, 0, names, sizeof(names) / sizeof(names[0]));
}

static void kmdfAnsiChar(void)
{
    UCHAR single[] = { 0x80 };
    UCHAR pair[] = { 0x81, 0x41, 0x81, 0, '_' };
    PUCHAR cursor = single;

    CHECK(irql == PASSIVE_LEVEL);
    CHECK(WkKmdfAnsiCharToUnicodeChar(&cursor) == 0x20ac && cursor == single + 1);

    kmdfDbcs = 1;
    cursor = pair;
    CHECK(WkKmdfAnsiCharToUnicodeChar(&cursor) == 0x3001 && cursor == pair + 2);
    CHECK(WkKmdfAnsiCharToUnicodeChar(&cursor) == ' ' && cursor == pair + 4);
    CHECK(WkKmdfAnsiCharToUnicodeChar(&cursor) == '_' && cursor == pair + 5);
    irql = APC_LEVEL;
    cursor = pair;
    CHECK(WkKmdfAnsiCharToUnicodeChar(&cursor) == 0x81 && cursor == pair + 1);
    irql = PASSIVE_LEVEL;
    kmdfDbcs = 0;
}

static long kmdfCallBind(void)
{
    void *globals = NULL;
    long rc = ((KMDF_BIND)kmdf.exports[4])(&kmdf, &kmdf.order, &kmdf.exports, &globals);
    CHECK(globals == (rc == 44 ? &kmdf.exports : NULL));
    return rc;
}

static PKTHREAD const kmdfOtherThread = (PKTHREAD)0x20;

static void kmdfFinishWhileWaiting(void)
{
    PKTHREAD waiter = kmdfThread;

    if (++kmdf.yields != 1 || waiter == kmdfOtherThread) abort();
    kmdfThread = kmdfOtherThread;
    if (kmdf.exitWhileWaiting) {
        /* Cleanup clears Ready before releasing the guard. */
        wkKmdfTestHoldBusy(kmdfOtherThread, 1);
    } else {
        wkKmdfTestHoldBusy(NULL, 0);
        CHECK(kmdfCallBind() == (kmdf.entryFails ? STATUS_UNSUCCESSFUL : 44));
    }
    kmdfThread = waiter;
}

static void kmdfLoaderContention(void)
{
    int i;

    asDefault();
    kmdfDelay = kmdfFinishWhileWaiting;
    for (i = 0; i < 4; ++i) {
        memset(&kmdf, 0, sizeof(kmdf));
        kmdf.entryFails = i == 1;
        kmdf.exitWhileWaiting = i == 3;
        kmdfPublish();
        wkKmdfTestHoldBusy(kmdfOtherThread, 0);
        irql = i == 2 ? DISPATCH_LEVEL : PASSIVE_LEVEL;
        CHECK(kmdfCallBind() == (i == 0 ? 44 : i == 1 ? STATUS_UNSUCCESSFUL : WKW120_KMDF_UNSUPPORTED));
        irql = PASSIVE_LEVEL;
        CHECK(kmdf.yields == (i != 2));
        CHECK(kmdf.starts == (i < 2) && kmdf.exportCalls == (i == 0 ? 2 : 0));
        wkKmdfTestHoldBusy(NULL, 0);
        wkKmdfTestReset();
    }
    kmdfDelay = NULL;
    puts("PASS: WKW120.VXD KMDF deferred loader contention and re-entry");
}

static void kmdfUnicode(UNICODE_STRING *name, WCHAR *buffer, const char *ascii)
{
    WCHAR *p = buffer;
    while (*ascii) *p++ = (WCHAR)(unsigned char)*ascii++;
    *p = 0;
    RtlInitUnicodeString(name, buffer);
}

static void kmdfModules(unsigned count)
{
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, PVOID, ULONG, PULONG);
    static const char *const paths[] = { "C:\\Kit\\KMDF\\Build1\\wdfldr.sys", "C:\\Kit\\KMDF\\Build1\\wdf01000.sys" };
    static const char *const names[] = { "wdfldr.sys", "wdf01000.sys" };
    struct { unsigned int count; WK_MODULE_INFORMATION entries[2]; } result = { 0 };
    WK_MODULE_INFORMATION *item;
    ULONG needed = 0, size = WK_MODULE_HEADER + count * sizeof(*item);
    QUERY query = (QUERY)kmdf.zwQuery;
    unsigned i;
    CHECK(query != NULL);
    if (!query) return;
    CHECK(query(11, NULL, 0, &needed) == STATUS_INFO_LENGTH_MISMATCH && needed == size);
    CHECK(query(11, &result, sizeof(result), NULL) == STATUS_SUCCESS && result.count == count);
    if (result.count != count) return;
    for (i = 0; i < count; ++i) {
        item = &result.entries[i];
        CHECK(item->ImageBase == (ULONG)((ULONG_PTR)kmdfEntry - 0x30) && item->ImageSize == 4096);
        CHECK(item->LoadOrderIndex == i && item->InitOrderIndex == i && item->LoadCount == 1);
        CHECK(!strcmp((const char *)item->FullPathName, paths[i]));
        CHECK(!strcmp((const char *)item->FullPathName + item->OffsetToFileName, names[i]));
    }
    CHECK(query(12, &result, sizeof(result), &needed) == STATUS_NOT_SUPPORTED && needed == 0);
}

void wkKmdfRecordModule(int framework, const char *path, const void *entry,
    const WKW120_KMDF_IMAGE *image);

static void kmdfValueQuery(void)
{
    typedef NTSTATUS (NTAPI *QUERY)(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS,
        PVOID, ULONG, PULONG);
    static const struct {
        NTSTATUS status;
        const char *log;
    } probes[] = {
        { STATUS_SUCCESS, "WKW120: KMDF ZwQueryValueKey probe native 0x00000000 length 16 answered 0xC0000023" },
        { STATUS_BUFFER_OVERFLOW, "WKW120: KMDF ZwQueryValueKey probe native 0x80000005 length 16 answered 0xC0000023" },
        { STATUS_BUFFER_TOO_SMALL, "WKW120: KMDF ZwQueryValueKey probe native 0xC0000023 length 16 answered 0xC0000023" },
        { STATUS_INVALID_PARAMETER, "WKW120: KMDF ZwQueryValueKey probe native 0xC000000D length 0 answered 0xC0000023" }
    };
    static const struct {
        KEY_VALUE_INFORMATION_CLASS kind;
        ULONG header;
    } classes[] = {
        { KeyValueBasicInformation, offsetof(KEY_VALUE_BASIC_INFORMATION, Name) },
        { KeyValueFullInformation, offsetof(KEY_VALUE_FULL_INFORMATION, Name) },
        { KeyValuePartialInformation, offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) }
    };
    QUERY query = (QUERY)kmdf.zwQueryValue;
    UNICODE_STRING name;
    WCHAR value[16];
    ULONG data[12], expected[12], needed, header, required;
    unsigned i;
    int logs = kmdf.logCalls;

    kmdfUnicode(&name, value, "ImagePath");
    kmdfValueName = &name;
    for (i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        kmdfProbeStatus = probes[i].status;
        kmdfShortStatus = kmdfProbeStatus == STATUS_INVALID_PARAMETER ? STATUS_BUFFER_OVERFLOW : kmdfProbeStatus;
        kmdfValueCalls = 0;
        needed = 0;
        CHECK(query(KMDF_VALUE_KEY, &name, KeyValuePartialInformation,
                    NULL, 0, &needed) == STATUS_BUFFER_TOO_SMALL);
        CHECK(needed == 16 && kmdfValueCalls == 2 && kmdfNativeBytes == 12);
        CHECK(kmdf.logCalls == ++logs && !strcmp(kmdf.lastLog, probes[i].log));
    }

    kmdfUnicode(&name, value, "Other");
    for (i = 0; i < sizeof(classes) / sizeof(classes[0]); ++i) {
        KEY_VALUE_INFORMATION_CLASS kind = classes[i].kind;
        header = classes[i].header;
        kmdfValueCalls = 0;
        CHECK(query(KMDF_VALUE_KEY, &name, kind, expected, sizeof(expected), &required) == STATUS_SUCCESS);
        CHECK(kmdfValueCalls == 1 && kmdfNativeBuffer == expected && kmdfNativeBytes == sizeof(expected));
        CHECK(required > header + sizeof(WCHAR));

        memset(data, 0xa5, sizeof(data));
        kmdfValueCalls = 0;
        CHECK(query(KMDF_VALUE_KEY, &name, kind, data, header - 1, &needed) == STATUS_BUFFER_TOO_SMALL);
        CHECK(needed == required && kmdfValueCalls == 1 && kmdfNativeBytes == header);
        CHECK(data[0] == 0xa5a5a5a5);

        kmdfShortStatus = STATUS_BUFFER_TOO_SMALL;
        kmdfValueCalls = 0;
        CHECK(query(KMDF_VALUE_KEY, &name, kind, data, header + sizeof(WCHAR), &needed) == STATUS_BUFFER_OVERFLOW);
        CHECK(needed == required && kmdfValueCalls == 2 && kmdfNativeBytes == required);
        CHECK(!memcmp(data, expected, header + sizeof(WCHAR)));
        CHECK(((unsigned char *)data)[header + sizeof(WCHAR)] == 0xa5);

        memset(data, 0xa5, sizeof(data));
        kmdfShortStatus = STATUS_BUFFER_OVERFLOW;
        kmdfValueCalls = 0;
        CHECK(query(KMDF_VALUE_KEY, &name, kind, data, header, &needed) == STATUS_BUFFER_OVERFLOW);
        CHECK(needed == required && kmdfValueCalls == 1 && kmdfNativeBuffer == data);
        CHECK(!memcmp(data, expected, header) && ((unsigned char *)data)[header] == 0xa5);
    }
    header = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data);
    CHECK(ZwQueryValueKey(KMDF_VALUE_KEY, &name, KeyValuePartialInformation,
                          expected, sizeof(expected), &required) == STATUS_SUCCESS);
    kmdfValueGrows = 1;
    kmdfShortStatus = STATUS_SUCCESS;
    kmdfValueCalls = 0;
    memset(data, 0xa5, sizeof(data));
    CHECK(query(KMDF_VALUE_KEY, &name, KeyValuePartialInformation,
                data, header + sizeof(WCHAR), &needed) == STATUS_BUFFER_OVERFLOW);
    CHECK(kmdfValueCalls == 3 && needed == required && !memcmp(data, expected, header + sizeof(WCHAR)));
    kmdfValueGrows = 0;
    kmdfValueCalls = 0;
    CHECK(query(KMDF_VALUE_KEY, &name, (KEY_VALUE_INFORMATION_CLASS)99,
                data, 1, &needed) == STATUS_INVALID_PARAMETER);
    CHECK(needed == 123 && kmdfValueCalls == 1 && kmdfNativeBuffer == data && kmdfNativeBytes == 1);
    CHECK(kmdf.logCalls == logs);
}

static PVOID kmdfCallForm;

static void kmdfLoader(void)
{
    typedef NTSTATUS (NTAPI *ZW_DRIVER)(PUNICODE_STRING);
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    UNICODE_STRING path;
    WCHAR buffer[100];
    ZW_DRIVER load, unload;
    KMDF_DIAGNOSTICS diagnostics;
    int logCalls;
    const WKW120_KMDF_IMAGE image = { 0x30, 4096 };
    int i;

    asDefault();
    /* Publication maps nothing; a loader table refused stops it. */
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.tableFails = 1;
    kmdfPublish();
    CHECK(!kmdf.kernel && !kmdf.wdf && !kmdf.loads && kmdf.removed == 1 && !kmdf.freed);
    /* The first passive call maps the loader; each failure is kept. */
    for (i = 0; i < 4; ++i) {
        static const long expected[] = {
            WKW120_KMDF_NOT_FOUND, WKW120_KMDF_BAD_IMAGE, WKW120_KMDF_BAD_IMAGE, WKW120_KMDF_BAD_IMAGE
        };
        memset(&kmdf, 0, sizeof(kmdf));
        kmdf.missing = i == 0;
        kmdf.noEntry = i == 1;
        kmdf.badImage = i == 2;
        kmdf.missingExport = i == 3;
        kmdfPublish();
        CHECK(kmdf.kernel && kmdf.wdf && !kmdf.loads);
        CHECK(((KMDF_DIAGNOSTICS)kmdf.exports[0])(NULL, NULL) == expected[i]);
        CHECK(((KMDF_DIAGNOSTICS)kmdf.exports[0])(NULL, NULL) == expected[i]);
        CHECK(kmdf.loads == 1 && kmdf.entryLookups == (i >= 1) && kmdf.validations == (i >= 2));
        CHECK(!kmdf.removed && kmdf.freed == (i >= 1));
        CHECK(kmdf.starts == 0 && kmdf.stopped == 0);
        wkKmdfTestReset();
        CHECK(kmdf.removed == 2 && !kmdf.kernel && !kmdf.wdf);
    }
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.entryFails = 1;
    kmdfPublish();
    CHECK(kmdf.kernel && kmdf.wdf && kmdf.starts == 0);
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    CHECK(diagnostics(NULL, NULL) == STATUS_UNSUCCESSFUL);
    kmdfCheckDriverObjectLog("WKW120: KMDF wdfldr.sys DriverEntry returned -1073741823",
                            "WKW120: KMDF driver object count 0x40000000 flags 0x00000001");
    logCalls = kmdf.logCalls;
    CHECK(((KMDF_BIND)kmdf.exports[4])(NULL, NULL, NULL, NULL) == STATUS_UNSUCCESSFUL);
    CHECK(kmdf.logCalls == logCalls);
    CHECK(kmdf.starts == 1 && kmdf.exportCalls == 0);
    wkKmdfTestReset();
    CHECK(kmdf.stopped == 0 && !strcmp(kmdf.order, "wlk"));

    memset(&kmdf, 0, sizeof(kmdf));
    kmdfPublish();
    CHECK(kmdf.kernel && kmdf.wdf && !kmdf.loads && kmdf.starts == 0);
    kmdfValueQuery();
    kmdfModules(0);
    load = (ZW_DRIVER)kmdf.zwLoad;
    unload = (ZW_DRIVER)kmdf.zwUnload;
    kmdfUnicode(&path, buffer, "ZwLoadDriver");
    CHECK(((LOOKUP)form("MmGetSystemRoutineAddress"))(&path) == kmdf.zwLoad);
    kmdfUnicode(&path, buffer, WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\Other");
    CHECK(load(&path) == STATUS_NOT_SUPPORTED && unload(&path) == STATUS_NOT_SUPPORTED);
    /* Microsoft's service is not served (record 0180). */
    kmdfUnicode(&path, buffer, WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\wDF01000");
    CHECK(load(&path) == STATUS_NOT_SUPPORTED && !kmdf.loads);
    CHECK(strstr(kmdf.lastLog, "service does not match the boot route") != NULL);
    kmdfUnicode(&path, buffer, WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\wKwDF01000");
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    irql = DISPATCH_LEVEL;
    CHECK(diagnostics(NULL, NULL) == WKW120_KMDF_UNSUPPORTED);
    CHECK(kmdf.starts == 0 && kmdf.exportCalls == 0);
    irql = PASSIVE_LEVEL;
    CHECK(diagnostics(&kmdf, &kmdf.exportCalls) == 11);
    CHECK(kmdf.loads == 1);
    kmdfModules(1);
    kmdfCheckDriverObjectLog("WKW120: KMDF wdfldr.sys DriverEntry returned 0",
                            "WKW120: KMDF driver object count 0x40000000 flags 0x00000001");
    logCalls = kmdf.logCalls;
    CHECK(((KMDF_QUERY)kmdf.exports[1])(&kmdf) == 22);
    CHECK(((KMDF_REGISTER)kmdf.exports[2])(&kmdf, &kmdf.order, &kmdf.exports) == -32);
    CHECK(!strcmp(kmdf.lastLog, "WKW120: KMDF WdfRegisterClassLibrary returned -32"));
    CHECK(kmdfCallBind() == 44);
    CHECK(!strcmp(kmdf.lastLog, "WKW120: KMDF WdfVersionBind returned 44"));
    CHECK(((KMDF_REGISTER)kmdf.exports[5])(&kmdf.exports, &kmdf.order, &kmdf) == 0);
    CHECK(!strcmp(kmdf.lastLog, "WKW120: KMDF WdfVersionBindClass returned 0"));
    CHECK(((KMDF_REGISTER)kmdf.exports[6])(&kmdf.order, &kmdf.exports, &kmdf) == 66);
    CHECK(((KMDF_REGISTER)kmdf.exports[7])(&kmdf.exports, &kmdf.order, &kmdf) == 77);
    CHECK(kmdf.logCalls == logCalls + 3);
    CHECK(kmdf.starts == 1 && kmdf.exportCalls == 7);
    kmdf.missing = 1;
    CHECK(load(&path) == STATUS_OBJECT_NAME_NOT_FOUND && kmdf.loads == 2 && kmdf.freed == 0);
    kmdf.missing = 0;
    CHECK(unload(&path) == STATUS_OBJECT_NAME_NOT_FOUND);
    kmdf.takeDriverReference = 1;
    CHECK(load(&path) == STATUS_SUCCESS);
    kmdfCheckDriverObjectLog("WKW120: KMDF wdf01000.sys DriverEntry returned 0",
                            "WKW120: KMDF driver object count 0x40000001 flags 0x00000001");
    kmdf.takeDriverReference = 0;
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    CHECK(unload(&path) == STATUS_INVALID_DEVICE_REQUEST && kmdf.freed == 0);
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    CHECK(kmdf.loads == 3 && kmdf.starts == 2 && kmdf.exportCalls == 8);
    kmdfModules(2);
    wkKmdfRecordModule(0, "C:\\Kit\\KMDF\\Build1\\wdfldr.sys", (PVOID)kmdfEntry, &image);
    kmdfModules(2);
    wkKmdfRecordModule(-1, NULL, NULL, NULL);
    wkKmdfRecordModule(2, NULL, NULL, NULL);
    kmdfModules(2);
    irql = DISPATCH_LEVEL;
    WkW120KmdfExit();
    {
        unsigned long exitLogs = (unsigned long)kmdf.logCalls;
        WkW120KmdfExit();
        CHECK((unsigned long)kmdf.logCalls == exitLogs);
    }
    CHECK(!kmdf.stopped && !kmdf.freed && !kmdf.removed && kmdf.kernel && kmdf.wdf);
    CHECK(((KMDF_QUERY)kmdf.exports[1])(&kmdf) == 22);
    irql = PASSIVE_LEVEL;
    kmdfModules(2);
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED && kmdf.starts == 2);
    CHECK(kmdf.driverCount != NULL);
    if (kmdf.driverCount) {
        unsigned freesBeforeStop = poolFrees;
        wkKmdfTestReset();
        CHECK(kmdf.stopped == 1 && !kmdf.freed && !kmdf.removed);
        CHECK(poolFrees == freesBeforeStop);
        CHECK(strstr(kmdf.lastLog, "KMDF driver still in use") != NULL);
        CHECK(*kmdf.driverCount == 0x40000001UL);
        --*kmdf.driverCount;
    }
    kmdf.removalFails = 1;
    wkKmdfTestReset();
    if (kmdf.driverCount) CHECK(lastPoolFree == kmdf.driverCount);
    CHECK(kmdf.freed == 1 && kmdf.kernel && kmdf.wdf);
    kmdf.removalFails = 0;
    wkKmdfTestReset();
    CHECK(kmdf.stopped == 2 && kmdf.freed == 2 && kmdf.removed == 2);
    CHECK(!strcmp(kmdf.order, "FfwLlk"));
    kmdfModules(0);

    memset(&kmdf, 0, sizeof(kmdf));
    kmdfPublish();
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    CHECK(diagnostics(&kmdf, &kmdf.exportCalls) == 11);
    load = (ZW_DRIVER)kmdf.zwLoad;
    CHECK(load(&path) == STATUS_SUCCESS);
    kmdfCheckDriverObjectLog("WKW120: KMDF wdf01000.sys DriverEntry returned 0",
                            "WKW120: KMDF driver object count 0x40000000 flags 0x00000001");
    /* The framework alone is bound while the IofCallDriver table is open. */
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 1 && !kmdf.callOpen && kmdf.callForm != NULL);
    kmdfCallForm = kmdf.callForm;
    wkKmdfTestReset();

    /* Neither a refused table nor one that cannot be removed stops the load. */
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.callAddFails = 1;
    kmdfPublish();
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    CHECK(diagnostics(&kmdf, &kmdf.exportCalls) == 11);
    load = (ZW_DRIVER)kmdf.zwLoad;
    CHECK(load(&path) == STATUS_SUCCESS);
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 0 && !kmdf.callOpen && kmdf.starts == 2);
    wkKmdfTestReset();
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.callRemoveFails = 1;
    kmdfPublish();
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    CHECK(diagnostics(&kmdf, &kmdf.exportCalls) == 11);
    load = (ZW_DRIVER)kmdf.zwLoad;
    CHECK(load(&path) == STATUS_SUCCESS);
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 1 && kmdf.callOpen && kmdf.starts == 2);
    /* The next client's bind tries the removal again. */
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    CHECK(kmdf.callCloses == 2 && kmdf.callOpen);
    kmdf.callRemoveFails = 0;
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    CHECK(kmdf.callCloses == 3 && !kmdf.callOpen && kmdf.callOpens == 1);
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED && kmdf.callCloses == 3);
    wkKmdfTestReset();
    /* A failed framework load whose table stays: the next load registers
     * no second table, and the one left is removed later. */
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.callRemoveFails = 1;
    kmdfPublish();
    diagnostics = (KMDF_DIAGNOSTICS)kmdf.exports[0];
    CHECK(diagnostics(&kmdf, &kmdf.exportCalls) == 11);
    load = (ZW_DRIVER)kmdf.zwLoad;
    kmdf.missing = 1;
    CHECK(load(&path) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 1 && kmdf.callOpen);
    kmdf.missing = 0;
    CHECK(load(&path) == STATUS_SUCCESS);
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 2 && kmdf.callOpen);
    kmdf.callRemoveFails = 0;
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    CHECK(kmdf.callOpens == 1 && kmdf.callCloses == 3 && !kmdf.callOpen);
    wkKmdfTestReset();

    puts("PASS: WKW120.VXD KMDF publication, passive first call, failure cache and resident exit");
}

static void kmdfOwnThunksUnavailable(long status)
{
    CHECK(((KMDF_DIAGNOSTICS)kmdf.exports[0])(NULL, NULL) == status);
    CHECK(((KMDF_QUERY)kmdf.exports[1])(NULL) == status);
    CHECK(((KMDF_REGISTER)kmdf.exports[2])(NULL, NULL, NULL) == status);
    CHECK(((KMDF_REGISTER)kmdf.exports[3])(NULL, NULL, NULL) == status);
    CHECK(kmdfCallBind() == status);
    CHECK(((KMDF_REGISTER)kmdf.exports[5])(NULL, NULL, NULL) == status);
    CHECK(((KMDF_REGISTER)kmdf.exports[6])(NULL, NULL, NULL) == status);
    CHECK(((KMDF_REGISTER)kmdf.exports[7])(NULL, NULL, NULL) == status);
    CHECK(!kmdf.starts && !kmdf.exportCalls);
}

static void kmdfOwnMissingExport(void)
{
    asDefault();
    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.missingExport = 1;
    kmdfPublish();
    CHECK(kmdf.wdf && !kmdf.loads);
    kmdfOwnThunksUnavailable(WKW120_KMDF_BAD_IMAGE);
    CHECK(kmdf.wdf && kmdf.loads == 1 && kmdf.freed == 1);
    CHECK(wkKmdfTestResolvedExports() == 0);
    wkKmdfTestReset();
    puts("PASS: a partial own KMDF export set is discarded before unmapping");
}

#define REFUSED_PATH "System\\CurrentControlSet\\Services\\Class\\"
#define REFUSED_CLASS32 "ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"
#define REFUSED_HAS_PROBLEM 0x400
#define REFUSED_WILL_BE_REMOVED 0x00040000UL
#define REFUSED_NO_NODE 0x0d

typedef struct {
    const char *Driver;
    unsigned long Child, Sibling, Parent, Status, Problem;
    unsigned long ReadRc, StatusRc;
    int ByteDelta;
} REFUSED_NODE;

static REFUSED_NODE refusedTree[8];
enum refused_after_setup {
    NODE_STAYS, HANDLE_REUSED, NODE_GONE, NODE_MOVED, LOOKUP_FAILED,
    DRIVER_CHANGED, DRIVER_UNREADABLE, NODE_WILL_BE_REMOVED
};
static struct {
    unsigned Locates, IdLocates, Reads, ReadsAtSetup, Statuses, Setups, IdReads[8], Nodes;
    unsigned long Started[4], SetupRc, AfterRc, RootRc, ChildRc, ParentRc, SiblingRc;
    unsigned long LastStatusNode;
    enum refused_after_setup AfterSetup;
    int ZeroChild, MoveAndBind, ChangeDriver, IdFails, ReplaceId, LongId, UnterminatedId;
} refused;

static void checkColdBind(const UNICODE_STRING *path, const char *message)
{
    void *globals = &kmdf;
    CHECK(((KMDF_BIND)kmdf.exports[4])(&kmdf, (void *)path, &kmdf.exports, &globals) ==
          WK_COLD_UNABLE);
    CHECK(!globals && !kmdf.loads && !kmdf.starts);
    CHECK(strstr(kmdf.previousLog, "WKW120: KMDF WdfVersionBind returned") == kmdf.previousLog);
    CHECK(!strcmp(kmdf.lastLog, message));
}

static void refuseDriver(const char *text, const char *message)
{
    WCHAR buffer[128];
    UNICODE_STRING path;
    kmdfUnicode(&path, buffer, text);
    checkColdBind(&path, message);
}

static unsigned long WK_CDECL refusedLocate(unsigned long *node, const char *id, unsigned long flags)
{
    CHECK(!flags);
    if (id) {
        ++refused.IdLocates;
        CHECK(refused.Setups > 0);
        if (refused.LongId) {
            CHECK(strlen(id) == 200 && strspn(id, "X") == 200);
        } else {
            char expected[32];
            snprintf(expected, sizeof(expected), "TEST-DEVICE-%lu", refused.Started[refused.Setups - 1]);
            CHECK(!strcmp(id, expected));
        }
        if (refused.AfterSetup == LOOKUP_FAILED) return 0x1e;
        if (refused.AfterSetup == NODE_GONE || refused.AfterSetup == HANDLE_REUSED)
            return REFUSED_NO_NODE;
        *node = refused.AfterSetup == NODE_MOVED ? 5 : refused.Started[refused.Setups - 1];
        return 0;
    }
    ++refused.Locates;
    *node = 1;
    return refused.RootRc;
}

static unsigned long refusedLink(unsigned long *out, unsigned long link, unsigned long flags)
{
    CHECK(!flags);
    *out = link;
    return link ? 0 : REFUSED_NO_NODE;
}

static unsigned long WK_CDECL refusedParent(unsigned long *out, unsigned long node, unsigned long flags)
{
    if (refused.ParentRc) return refused.ParentRc;
    return refusedLink(out, refused.Nodes ? node - 1 : refusedTree[node].Parent, flags);
}

static unsigned long WK_CDECL refusedChild(unsigned long *out, unsigned long node, unsigned long flags)
{
    if (refused.ChildRc) return refused.ChildRc;
    if (refused.ZeroChild) { *out = 0; return 0; }
    return refusedLink(out, refused.Nodes ? (node < refused.Nodes ? node + 1 : 0) : refusedTree[node].Child, flags);
}

static unsigned long WK_CDECL refusedSibling(unsigned long *out, unsigned long node, unsigned long flags)
{
    return refused.SiblingRc ? refused.SiblingRc :
        refusedLink(out, refused.Nodes ? 0 : refusedTree[node].Sibling, flags);
}

static unsigned long WK_CDECL refusedValue(unsigned long node, const char *subkey, const char *name,
    unsigned long type, void *data, unsigned long *bytes, unsigned long flags)
{
    const REFUSED_NODE *entry;
    size_t length;
    CHECK(node && !subkey && !strcmp(name, "Driver") && type == 1 && !flags && *bytes == 38);
    ++refused.Reads;
    if (refused.Nodes && node >= sizeof(refusedTree) / sizeof(refusedTree[0])) return 0x25;
    entry = &refusedTree[node];
    if (entry->ReadRc) return entry->ReadRc;
    if (!entry->Driver) return 0x25;
    length = strlen(entry->Driver) + 1;
    if (length + (entry->ByteDelta > 0) > *bytes) return 0x1a;
    memcpy(data, entry->Driver, length);
    if (entry->ByteDelta > 0) ((char *)data)[length] = 'x';
    *bytes = length + entry->ByteDelta;
    return 0;
}

static unsigned long WK_CDECL refusedStatus(unsigned long *status, unsigned long *problem,
    unsigned long node, unsigned long flags)
{
    REFUSED_NODE *entry = &refusedTree[node];
    CHECK(!flags);
    ++refused.Statuses;
    refused.LastStatusNode = node;
    if (node == 3 && refused.ChangeDriver) entry->Driver = "Other\\0002";
    *status = entry->Status;
    *problem = entry->Problem;
    return entry->StatusRc;
}

static unsigned long WK_CDECL refusedId(unsigned long node, char *id, unsigned long bytes,
    unsigned long flags)
{
    unsigned reads;
    CHECK(node < sizeof(refused.IdReads) / sizeof(refused.IdReads[0]) && bytes == 201 && !flags);
    reads = refused.IdReads[node]++;
    if (refused.LongId) {
        if (bytes < 201) return 0x1a;
        memset(id, reads ? 'x' : 'X', bytes);
        if (!refused.UnterminatedId) id[200] = 0;
    } else {
        unsigned long identity = node + (reads ? refused.ReplaceId : 0);
        if (refused.Setups && refused.AfterSetup == HANDLE_REUSED) identity = 99;
        if (refused.Setups && refused.AfterSetup == NODE_MOVED && node == 5) identity = 3;
        snprintf(id, bytes, reads ? "test-device-%lu" : "TEST-DEVICE-%lu", identity);
    }
    return refused.IdFails ? REFUSED_NO_NODE : 0;
}

static unsigned long WK_CDECL refusedSetup(unsigned long node, unsigned long flags)
{
    CHECK(!flags && refused.Setups < sizeof(refused.Started) / sizeof(refused.Started[0]));
    if (refused.Setups < sizeof(refused.Started) / sizeof(refused.Started[0]))
        refused.Started[refused.Setups] = node;
    ++refused.Setups;
    refused.ReadsAtSetup = refused.Reads;
    refusedTree[node].Status = 8;
    refusedTree[node].Problem = 0;
    refusedTree[node].StatusRc = refused.AfterRc;
    if (refused.AfterSetup == HANDLE_REUSED) {
        /* The new device has even acquired the same Driver value. */
        refusedTree[node].Status = REFUSED_HAS_PROBLEM;
        refusedTree[node].Problem = 7;
    } else if (refused.AfterSetup == NODE_GONE || refused.AfterSetup == NODE_MOVED) {
        if (refused.AfterSetup == NODE_MOVED) {
            refusedTree[5].Driver = refusedTree[node].Driver;
            refusedTree[5].Status = 8;
            refusedTree[5].Problem = 0;
        }
        refusedTree[2].Child = 0;
    }
    if (refused.AfterSetup == NODE_WILL_BE_REMOVED)
        refusedTree[node].Status |= REFUSED_WILL_BE_REMOVED;
    if (refused.AfterSetup == DRIVER_CHANGED) refusedTree[node].Driver = "Other\\0002";
    if (refused.AfterSetup == DRIVER_UNREADABLE) refusedTree[node].ReadRc = 2;
    if (refused.MoveAndBind && refused.Setups == 1) {
        refusedTree[4].Driver = NULL;
        refusedTree[5].Driver = "Other\\0001";
        /* A bind during Setup still fails if its context cannot use IFSMgr. */
        kmdfColdStatus = WK_COLD_UNABLE;
        refuseDriver(REFUSED_PATH "Third\\0001", "WKW120: KMDF refusal table closed third\\0001");
        kmdfColdStatus = WK_COLD_USE_PELDR;
    }
    return refused.SetupRc;
}

static const WKW120_CM refusedCm = {
    refusedLocate, refusedParent, refusedChild, refusedSibling,
    refusedValue, refusedStatus, refusedSetup, refusedId
};

static void kmdfRefusedBoot(int noColdContext)
{
    static const REFUSED_NODE tree[] = {
        {0},
        { .Child = 2 },
        { "Usb\\00012", 3, 4, 1, REFUSED_HAS_PROBLEM, 2, 0, 0, 0 },
        { "USB\\0001", 0, 0, 2, REFUSED_HAS_PROBLEM, 2, 0, 0, 0 },
        { "Other\\0001", 0, 5, 1, REFUSED_HAS_PROBLEM, 2, 0, 0, 0 },
        { "Us\\0001", 0, 6, 1, REFUSED_HAS_PROBLEM, 2, 0, 0, 0 },
        { "Third\\0001", 0, 0, 1, REFUSED_HAS_PROBLEM, 2, 0, 0, 0 },
    };
    wkKmdfTestReset();
    memset(&kmdf, 0, sizeof(kmdf));
    memset(&refused, 0, sizeof(refused));
    memset(refusedTree, 0, sizeof(refusedTree));
    memcpy(refusedTree, tree, sizeof(tree));
    kmdf.noColdContext = noColdContext;
    kmdfColdStatus = WK_COLD_UNABLE;
    kmdfPublish();
    kmdfColdCalls = 0;
}

static void kmdfRefusedPaths(void)
{
    static const char *const invalid[] = {
        "", "X" REFUSED_PATH "Usb\\0001", "\\Registry\\User\\" REFUSED_PATH "Usb\\0001",
        "System\\ControlSet001\\Services\\Class\\Usb\\0001",
        REFUSED_PATH "\\0001", REFUSED_PATH REFUSED_CLASS32 "x\\0001",
        REFUSED_PATH "Usb\\000", REFUSED_PATH "Usb\\00001", REFUSED_PATH "Usb\\000A",
        REFUSED_PATH "Usb\\0001\\", REFUSED_PATH "Usb\\Other\\0001",
        REFUSED_PATH "U\tb\\0001", REFUSED_PATH "U\177b\\0001", REFUSED_PATH "U\200b\\0001",
        REFUSED_PATH "Usb"
    };
    static const char invalidLog[] = "WKW120: KMDF refusal has no valid driver key";
    WCHAR buffer[128];
    UNICODE_STRING path;
    unsigned i, logs;

    kmdfRefusedBoot(0);
    for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) refuseDriver(invalid[i], invalidLog);
    checkColdBind(NULL, invalidLog);
    kmdfUnicode(&path, buffer, REFUSED_PATH "Usb\\0001");
    ++path.Length;
    checkColdBind(&path, invalidLog);
    --path.Length;
    path.MaximumLength = path.Length - 2;
    checkColdBind(&path, invalidLog);
    path.MaximumLength = path.Length;
    buffer[sizeof(REFUSED_PATH)] = 0;
    checkColdBind(&path, invalidLog);
    path.Buffer = NULL;
    checkColdBind(&path, invalidLog);

    /* A delegated bind, a loader start and its cached result can all
     * return the gate's status without recording a refusal. */
    kmdfUnicode(&path, buffer, REFUSED_PATH "USB\\0001");
    for (i = 0; i < 2; ++i) {
        void *globals = NULL;
        kmdfRefusedBoot(0);
        kmdf.bindPath = &path;
        kmdf.bindStatus = WK_COLD_UNABLE;
        if (i) kmdf.entryStatus = WK_COLD_UNABLE;
        kmdfColdStatus = WK_COLD_USE_PELDR;
        CHECK(((KMDF_BIND)kmdf.exports[4])(&kmdf, &path, &kmdf.exports, &globals) == WK_COLD_UNABLE);
        CHECK(globals == (i ? NULL : (void *)&kmdf.exports));
        if (i)
            CHECK(((KMDF_BIND)kmdf.exports[4])(&kmdf, &path, &kmdf.exports, &globals) == WK_COLD_UNABLE);
        CHECK(kmdf.loads == 1 && kmdf.starts == 1 && kmdf.exportCalls == !i);
        kmdfColdCalls = 0;
        logs = kmdf.logCalls;
        WkW120KmdfStartRefused(&refusedCm, 1);
        CHECK(!refused.Locates && !kmdfColdCalls && (unsigned)kmdf.logCalls == logs);
    }

    kmdfRefusedBoot(0);
    WkW120KmdfStartRefused(&refusedCm, 1);
    refuseDriver(REFUSED_PATH "Usb\\0001", "WKW120: KMDF refusal table closed usb\\0001");
    kmdfColdStatus = WK_COLD_USE_PELDR;
    WkW120KmdfStartRefused(&refusedCm, 1);
    CHECK(!refused.Locates && !refused.Setups);

    kmdfRefusedBoot(0);
    refuseDriver("\\rEgIsTrY\\mAcHiNe\\sYsTeM\\cUrReNtCoNtRoLsEt\\sErViCeS\\cLaSs\\"
                 REFUSED_CLASS32 "\\0000",
                 "WKW120: KMDF refusal recorded abcdefghijklmnopqrstuvwxyz012345\\0000");
    refuseDriver(REFUSED_PATH REFUSED_CLASS32 "\\0000",
                 "WKW120: KMDF refusal already recorded abcdefghijklmnopqrstuvwxyz012345\\0000");
    for (i = 1; i <= 16; ++i) {
        char input[96], message[80];
        snprintf(input, sizeof(input), REFUSED_PATH "X\\%04u", i);
        snprintf(message, sizeof(message), "WKW120: KMDF refusal %s x\\%04u",
                 i < 16 ? "recorded" : "table full", i);
        refuseDriver(input, message);
    }
    kmdfColdStatus = WK_COLD_USE_PELDR;
    WkW120KmdfStartRefused(&refusedCm, 1);
    CHECK(refused.Locates == 16 && !refused.Setups);
}

static void kmdfRefusedPass(void)
{
    unsigned i;
    static const struct {
        unsigned long Status, Problem, StatusRc;
        const char *Log;
    } skipped[] = {
        { 0, 2, 0, "status 0x00000000 problem 2" },
        { REFUSED_HAS_PROBLEM, 3, 0, "status 0x00000400 problem 3" },
        { REFUSED_HAS_PROBLEM | 8, 2, 0, "status 0x00000408 problem 2" },
        { REFUSED_HAS_PROBLEM | 0x40000, 2, 0, "status 0x00040400 problem 2" },
        { REFUSED_HAS_PROBLEM, 2, REFUSED_NO_NODE, "status failed for usb\\0001 13" },
    };
    enum {
        SUCCESS, SWITCH_OFF, UNREADY, NO_CONTEXT, NO_MATCH, TWO_MATCHES, WRONG_TYPE, SHORT_VALUE, BUFFER_SMALL,
        LONG_VALUE, UNKNOWN_PROBLEM, UNKNOWN_ROOT, UNKNOWN_STATUS, CHANGED_DRIVER,
        ROOT_GONE, CHILD_ERROR, SIBLING_ERROR, PARENT_GONE, WRONG_CHILD_PARENT, WRONG_SIBLING_PARENT,
        ZERO_LINK, LIMIT_OK, OVER_LIMIT, ID_UNREADABLE, ID_REPLACED, ID_MAX_LENGTH, ID_NO_NUL,
        SETUP_FAILED, STATUS_LOST, SEVERAL_KEYS, BOTH_KEYS
    };
    static const char *const outcomes[] = {
        "retry returned 0x00000000, status 0x00000008 problem 0 for usb\\0001",
        "retry switched off", "retry IFSMgr not ready", "retry IFSMgr not ready",
        "retry found no node for usb\\0001",
        "retry found two nodes for usb\\0001", "retry found no node for usb\\0001",
        "retry found no node for usb\\0001", "retry found no node for usb\\0001",
        "retry found no node for usb\\0001",
        "retry Driver unreadable at problem 2 for usb\\0001",
        "retry returned 0x00000000, status 0x00000008 problem 0 for usb\\0001",
        "retry Driver and status unreadable for usb\\0001 2",
        "retry Driver changed or unreadable for usb\\0001",
        "retry found no node for usb\\0001", "retry tree invalid for usb\\0001 14", "retry tree invalid for usb\\0001 14",
        "retry tree invalid for usb\\0001 13", "retry tree invalid for usb\\0001 0",
        "retry tree invalid for usb\\0001 0", "retry tree invalid for usb\\0001 0",
        "retry returned 0x00000000, status 0x00000008 problem 0 for usb\\0001",
        "retry tree limit for usb\\0001 4097",
        "retry device ID unreadable for usb\\0001",
        "retry device ID changed or unreadable for usb\\0001",
        "retry returned 0x00000000, status 0x00000008 problem 0 for usb\\0001",
        "retry device ID unreadable for usb\\0001",
        "retry returned 0x0000000D, status 0x00000008 problem 0 for usb\\0001",
        "retry returned 0x00000000, status read failed 0x0000000D for usb\\0001",
        "retry device ID changed or unreadable for other\\0001",
        "retry returned 0x00000000, status 0x00000008 problem 0 for other\\0001",
    };

    for (i = SUCCESS; i <= BOTH_KEYS; ++i) {
        unsigned expected = i == BOTH_KEYS ? 2 :
            (i == SUCCESS || i == SETUP_FAILED || i == STATUS_LOST ||
             i == UNKNOWN_ROOT || i == LIMIT_OK || i == ID_MAX_LENGTH || i == SEVERAL_KEYS);
        unsigned statuses = 2 * expected + (i == UNKNOWN_PROBLEM || i == UNKNOWN_STATUS ||
            i == CHANGED_DRIVER) + 2 * (i == UNKNOWN_ROOT);
        unsigned walks = i != SUCCESS && i <= NO_CONTEXT ? 0 : 1;
        if (i == SEVERAL_KEYS || i == BOTH_KEYS) walks = 4;
        else if (expected || i == CHANGED_DRIVER || i == ID_REPLACED) walks = 2;
        kmdfRefusedBoot(i == NO_CONTEXT);
        refuseDriver(REFUSED_PATH "Usb\\0001", "WKW120: KMDF refusal recorded usb\\0001");
        switch (i) {
        case NO_MATCH: refusedTree[3].Driver = NULL; break;
        case TWO_MATCHES: refusedTree[5].Driver = "USB\\0001"; break;
        case WRONG_TYPE: refusedTree[3].ReadRc = 0x26; break;
        case BUFFER_SMALL: refusedTree[3].ReadRc = 0x1a; break;
        case SHORT_VALUE: refusedTree[3].ByteDelta = -1; break;
        case LONG_VALUE: refusedTree[3].ByteDelta = 1; break;
        case UNKNOWN_PROBLEM: refusedTree[5].ReadRc = 2; break;
        case UNKNOWN_ROOT: refusedTree[1].ReadRc = 2; break;
        case UNKNOWN_STATUS:
            refusedTree[5].ReadRc = 2;
            refusedTree[5].Problem = 3;
            refusedTree[5].StatusRc = 2;
            break;
        case CHANGED_DRIVER: refused.ChangeDriver = 1; break;
        case ROOT_GONE: refused.RootRc = REFUSED_NO_NODE; break;
        case CHILD_ERROR: refused.ChildRc = 14; break;
        case SIBLING_ERROR: refused.SiblingRc = 14; break;
        case PARENT_GONE: refused.ParentRc = REFUSED_NO_NODE; break;
        case WRONG_CHILD_PARENT: refusedTree[3].Parent = 1; break;
        case WRONG_SIBLING_PARENT: refusedTree[4].Parent = 2; break;
        case ZERO_LINK: refused.ZeroChild = 1; break;
        case LIMIT_OK: refused.Nodes = 4096; break;
        case OVER_LIMIT: refused.Nodes = 4097; break;
        case ID_UNREADABLE: refused.IdFails = 1; break;
        case ID_REPLACED: refused.ReplaceId = 1; break;
        case ID_MAX_LENGTH: refused.LongId = 1; break;
        case ID_NO_NUL: refused.LongId = refused.UnterminatedId = 1; break;
        case SETUP_FAILED: refused.SetupRc = REFUSED_NO_NODE; break;
        case STATUS_LOST: refused.AfterRc = REFUSED_NO_NODE; break;
        case SEVERAL_KEYS:
        case BOTH_KEYS:
            refuseDriver(REFUSED_PATH "USB\\0001", "WKW120: KMDF refusal already recorded usb\\0001");
            refuseDriver(REFUSED_PATH "Other\\0001", "WKW120: KMDF refusal recorded other\\0001");
            refused.MoveAndBind = i == SEVERAL_KEYS;
            break;
        }
        kmdfColdStatus = i == UNREADY ? WK_COLD_UNABLE : WK_COLD_USE_PELDR;
        kmdfColdCalls = 0;
        WkW120KmdfStartRefused(&refusedCm, i != SWITCH_OFF);
        CHECK(strstr(kmdf.lastLog, "WKW120: KMDF ") == kmdf.lastLog &&
              !strcmp(kmdf.lastLog + sizeof("WKW120: KMDF ") - 1, outcomes[i]));
        CHECK(refused.Statuses == statuses && refused.Setups == expected);
        if (expected) CHECK(refused.Started[0] == 3);
        if (expected == 2) CHECK(refused.Started[1] == 4);
        if (i == SUCCESS)
            CHECK(!strcmp(kmdf.previousLog, "WKW120: KMDF retrying status 0x00000400 problem 2 for usb\\0001"));
        CHECK(refused.Locates == walks && refused.IdLocates == expected);
        CHECK(kmdfColdCalls == (i == SWITCH_OFF || i == NO_CONTEXT ? 0u : i == SEVERAL_KEYS ? 2u : 1u));
        if (i == LIMIT_OK) {
            CHECK(refused.ReadsAtSetup == 2 * 4096 + 1);
            CHECK(refused.Reads == refused.ReadsAtSetup + 1);
        }
        if (i == OVER_LIMIT) CHECK(refused.Reads == 4096);
        if (i == ID_UNREADABLE || i == ID_NO_NUL) CHECK(refused.IdReads[3] == 1);
        if (i == ID_MAX_LENGTH) CHECK(refused.IdReads[3] == 2);
        if (i == SEVERAL_KEYS) CHECK(refused.IdReads[4] == 1 && refused.IdReads[5] == 1);
        WkW120KmdfStartRefused(&refusedCm, 1);
        CHECK(refused.Setups == expected && refused.Statuses == statuses);
    }
    for (i = 0; i < sizeof(skipped) / sizeof(skipped[0]); ++i) {
        kmdfRefusedBoot(0);
        refuseDriver(REFUSED_PATH "Usb\\0001", "WKW120: KMDF refusal recorded usb\\0001");
        refusedTree[3].Status = skipped[i].Status;
        refusedTree[3].Problem = skipped[i].Problem;
        refusedTree[3].StatusRc = skipped[i].StatusRc;
        kmdfColdStatus = WK_COLD_USE_PELDR;
        WkW120KmdfStartRefused(&refusedCm, 1);
        CHECK(refused.Statuses == 1 && !refused.Setups && strstr(kmdf.lastLog, skipped[i].Log));
    }
    wkKmdfTestReset();
    kmdfColdStatus = 0;
}

static void kmdfRefusedAfterSetup(void)
{
    static const struct {
        enum refused_after_setup After;
        unsigned long StatusNode;
        unsigned DriverReads;
        const char *Result;
    } cases[] = {
        { NODE_WILL_BE_REMOVED, 3, 1, "status 0x00040008 problem 0 for usb\\0001" },
        { NODE_STAYS, 3, 1, "status 0x00000008 problem 0 for usb\\0001" },
        { HANDLE_REUSED, 0, 0, "node gone for slot 0" },
        { NODE_GONE, 0, 0, "node gone for slot 0" },
        { NODE_MOVED, 5, 1, "status 0x00000008 problem 0 for usb\\0001" },
        { LOOKUP_FAILED, 0, 0, "node lookup failed 0x0000001E for slot 0" },
        { DRIVER_CHANGED, 0, 1, "Driver changed or unreadable for slot 0" },
        { DRIVER_UNREADABLE, 0, 1, "Driver changed or unreadable for slot 0" },
    };
    unsigned i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        char line[112];
        kmdfRefusedBoot(0);
        refused.AfterSetup = cases[i].After;
        refuseDriver(REFUSED_PATH "Usb\\0001", "WKW120: KMDF refusal recorded usb\\0001");
        kmdfColdStatus = WK_COLD_USE_PELDR;
        WkW120KmdfStartRefused(&refusedCm, 1);
        CHECK(refused.Setups == 1 && refused.Started[0] == 3);
        CHECK(refused.Locates == 2 && refused.IdLocates == 1);
        CHECK(refused.Reads == refused.ReadsAtSetup + cases[i].DriverReads);
        CHECK(refused.Statuses == (cases[i].StatusNode ? 2u : 1u));
        CHECK(refused.LastStatusNode == (cases[i].StatusNode ? cases[i].StatusNode : 3));
        snprintf(line, sizeof(line), "WKW120: KMDF retry returned 0x00000000, %s", cases[i].Result);
        CHECK(!strcmp(kmdf.lastLog, line));
    }
    wkKmdfTestReset();
    kmdfColdStatus = 0;
}

static void kmdfOwnService(void)
{
    typedef NTSTATUS (NTAPI *ZW_DRIVER)(PUNICODE_STRING);
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    typedef BOOLEAN (NTAPI *NO_OBJECT_SECURITY)(VOID);
    WCHAR buffer[100];
    UNICODE_STRING path;
    ZW_DRIVER load;
    LOOKUP lookup = form("MmGetSystemRoutineAddress");
    NO_OBJECT_SECURITY capability;

    asDefault();
    memset(&kmdf, 0, sizeof(kmdf));
    kmdfPublish();
    CHECK(!kmdf.loads);
    kmdfUnicode(&path, buffer, "WkKmdfHasNoObjectSecurity");
    capability = (NO_OBJECT_SECURITY)lookup(&path);
    CHECK(capability && capability());
    irql = DISPATCH_LEVEL;
    kmdfOwnThunksUnavailable(WKW120_KMDF_UNSUPPORTED);
    irql = PASSIVE_LEVEL;
    kmdf.notReady = 1;
    kmdfOwnThunksUnavailable(WKW120_KMDF_NOT_READY);
    CHECK(!kmdf.loads);
    kmdf.notReady = 0;
    CHECK(kmdfCallBind() == 44 && kmdf.loads == 1);
    load = (ZW_DRIVER)kmdf.zwLoad;
    /* Microsoft's Wdf01000 is never served (record 0180). */
    kmdfUnicode(&path, buffer, WKW120_KMDF_REGISTRY "System\\CurrentControlSet\\Services\\Wdf01000");
    CHECK(load(&path) == STATUS_NOT_SUPPORTED && kmdf.loads == 1);
    CHECK(strstr(kmdf.lastLog, "service does not match the boot route") != NULL);
    kmdfUnicode(&path, buffer, WKW120_KMDF_REGISTRY "system\\currentcontrolset\\Services\\wkwdf01000");
    /* WKW120.SYS serves no service for a bridge that did not take the own
     * offer, and starts no image but the own pair's (record 0180). */
    CHECK(kmdf.bridge && (kmdf.bridge->Level & WKW120_KMDF_OWN_ACCEPTED));
    if (kmdf.bridge) {
        const WKW120_KMDF_IMAGE image = { 0x30, 4096 };
        void *driver = &kmdf;
        unsigned long level = kmdf.bridge->Level;
        kmdf.bridge->Level &= ~WKW120_KMDF_OWN_ACCEPTED;
        CHECK(load(&path) == STATUS_NOT_SUPPORTED && kmdf.loads == 1);
        kmdf.bridge->Level = level;
        CHECK(kmdf.bridge->Api->Start((void *)kmdfEntry, &image, WKW120_KMDF_START_FRAMEWORK,
                                      &driver, NULL) == STATUS_NOT_SUPPORTED);
        CHECK(driver == NULL && kmdf.starts == 1);
    }
    CHECK(load(&path) == STATUS_SUCCESS && kmdf.loads == 2 && kmdf.starts == 2);
    CHECK(load(&path) == WKW120_KMDF_ALREADY_LOADED);
    wkKmdfTestReset();
    puts("PASS: WKW120.VXD KMDF own route serves only its own service and registration path");
}

static void kmdfRequestEject(void)
{
    typedef VOID (NTAPI *REQUEST_EJECT)(PDEVICE_OBJECT);
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    UNICODE_STRING name;
    WCHAR nameBuffer[sizeof("IoRequestDeviceEject")];
    DEVICE_OBJECT pdo = { 0 };
    ULONG extension[3] = { 0, 0, 1 };
    static const char ejectLog[] = "WKW120: KMDF IoRequestDeviceEject: no eject on this system";
    volatile unsigned debugLogs = kmdfEjectLogs;

    asDefault();
    memset(&kmdf, 0, sizeof(kmdf));
    kmdfPublish();
    CHECK(kmdf.kernel && kmdf.requestEject);
    CHECK(!WkW120CanSupply98("IoRequestDeviceEject"));
    kmdfUnicode(&name, nameBuffer, "IoRequestDeviceEject");
    CHECK(((LOOKUP)form("MmGetSystemRoutineAddress"))(&name) == NULL);
    if (kmdf.requestEject) {
        REQUEST_EJECT eject = (REQUEST_EJECT)kmdf.requestEject;
        volatile int logCalls = kmdf.logCalls;
        pdo.DeviceObjectExtension = extension;
        eject(&pdo);
        ++debugLogs;
        CHECK(kmdfEjectLogs == debugLogs && kmdf.logCalls == logCalls && extension[2] == 1);

        CHECK(((KMDF_DIAGNOSTICS)kmdf.exports[0])(&kmdf, &kmdf.exportCalls) == 11);
        CHECK(kmdf.starts == 1);
        logCalls = kmdf.logCalls;
        eject(&pdo);
        CHECK(kmdf.logCalls == logCalls + 1 && !strcmp(kmdf.lastLog, ejectLog));
        CHECK(kmdfEjectLogs == debugLogs && extension[2] == 1);
        extension[2] = 0;
        xpTerminalArmed = 1;
        if (!setjmp(xpTerminal)) {
            eject(&pdo);
        } else {
            CHECK(0);
        }
        CHECK(kmdf.logCalls == logCalls + 2 && !strcmp(kmdf.lastLog, ejectLog));
        CHECK(kmdfEjectLogs == debugLogs && extension[2] == 0);

        pdo.DeviceObjectExtension = NULL;
        if (!setjmp(xpTerminal)) {
            eject(&pdo);
            CHECK(0);
        } else {
            CHECK(xpStopCode == 0xCA && xpStopParameters[0] == 2 &&
                  xpStopParameters[1] == (ULONG_PTR)&pdo &&
                  xpStopParameters[2] == 0 && xpStopParameters[3] == 0);
        }
        if (!setjmp(xpTerminal)) {
            eject(NULL);
            CHECK(0);
        } else {
            CHECK(xpStopCode == 0xCA && xpStopParameters[0] == 2 &&
                  xpStopParameters[1] == 0 && xpStopParameters[2] == 0 &&
                  xpStopParameters[3] == 0);
        }
        xpTerminalArmed = 0;
        CHECK(kmdf.logCalls == logCalls + 2 && kmdfEjectLogs == debugLogs);
    }
    wkKmdfTestReset();

    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.nativeEject = 1;
    kmdfPublish();
    CHECK(kmdf.kernel && !kmdf.requestEject);
    wkKmdfTestReset();
    puts("PASS: WKW120.VXD KMDF eject binding and FE call");
}

static void kmdfRemoveLockWait(void)
{
    typedef VOID (NTAPI *WAIT_REMOVE_LOCK)(PIO_REMOVE_LOCK, PVOID, ULONG);
    IO_REMOVE_LOCK lock;
    unsigned outstanding;

    asDefault();
    irql = PASSIVE_LEVEL;
    memset(&kmdf, 0, sizeof(kmdf));
    kmdfPublish();
    CHECK(kmdf.kernel && !kmdf.removeLockWait && !kmdf.nativeReleaseLookups);
    wkKmdfTestReset();

    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.removeLockDetection = KMDF_WAIT_UNKNOWN;
    kmdfPublish();
    CHECK(!kmdf.kernel && !kmdf.removeLockWait && !kmdf.nativeReleaseLookups && !kmdf.loads);

    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.removeLockDetection = KMDF_WAIT_ABSENT;
    kmdf.missingNativeRelease = 1;
    kmdfPublish();
    CHECK(!kmdf.kernel && !kmdf.removeLockWait && kmdf.nativeReleaseLookups == 1 && !kmdf.loads);

    memset(&kmdf, 0, sizeof(kmdf));
    kmdf.removeLockDetection = KMDF_WAIT_ABSENT;
    kmdfPublish();
    CHECK(kmdf.kernel && kmdf.removeLockWait && kmdf.nativeReleaseLookups == 1);
    if (kmdf.removeLockWait) {
        CHECK(offsetof(IO_REMOVE_LOCK, Common.Removed) == 0);
        CHECK(offsetof(IO_REMOVE_LOCK, Common.IoCount) == 4);
        CHECK(offsetof(IO_REMOVE_LOCK, Common.RemoveEvent) == 8);
        for (outstanding = 0; outstanding <= 2; outstanding += 2) {
            memset(&lock, 0, sizeof(lock));
            lock.Common.IoCount = 2 + outstanding;
            kmdfWaitingLock = &lock;
            kmdfOutstandingReleases = outstanding;
            kmdfTaggedReleases = kmdfSignals = kmdfWaitCalls = 0;
            ((WAIT_REMOVE_LOCK)kmdf.removeLockWait)(&lock, &kmdf, 0x58);
            CHECK(lock.Common.Removed && lock.Common.IoCount == 0);
            CHECK(kmdfTaggedReleases == 1 && kmdfSignals == 1 && kmdfWaitCalls == 1);
            CHECK(kmdfOutstandingReleases == 0);
            kmdfWaitingLock = NULL;
        }
    }
    if (kmdf.removeLockWait) {
        memset(&lock, 0, sizeof(lock));
        lock.Common.IoCount = 3;
        kmdfWaitingLock = &lock;
        kmdfOutstandingReleases = 1;
        kmdfTaggedReleases = kmdfSignals = kmdfWaitCalls = kmdfWaitWarnings = 0;
        irql = DISPATCH_LEVEL;
        ((WAIT_REMOVE_LOCK)kmdf.removeLockWait)(&lock, &kmdf, 0x58);
        CHECK(lock.Common.Removed && lock.Common.IoCount == 1);
        CHECK(kmdfTaggedReleases == 1 && !kmdfSignals && !kmdfWaitCalls && kmdfWaitWarnings == 1);
        kmdfReleaseNativeLock(&lock, NULL, 0x18);
        CHECK(lock.Common.IoCount == 0 && kmdfSignals == 1);
        irql = PASSIVE_LEVEL;
        kmdfWaitingLock = NULL;
        kmdfOutstandingReleases = 0;
    }
    wkKmdfTestReset();
    if (kmdf.removeLockWait) {
        memset(&lock, 0, sizeof(lock));
        lock.Common.IoCount = 2;
        ((WAIT_REMOVE_LOCK)kmdf.removeLockWait)(&lock, &kmdf, 0x58);
        CHECK(!lock.Common.Removed && lock.Common.IoCount == 2);
    }
    puts("PASS: WKW120.VXD KMDF native remove-lock wait and publication gates");
}

#ifdef WK_W120_THREAD_ROUTE_0150
static unsigned threadPrintPageQueries;

static ULONG WK_CDECL threadPrintQueryPages(ULONG page, ULONG count, PULONG entry, ULONG flags)
{
    /* Leave the recursive view unavailable. The first source page is
     * present in the fixture and the second is absent. */
    if (page == 0xffbfeUL) return 0;
    CHECK(count == 1 && !flags && page == 0xc0000UL + threadPrintPageQueries);
    *entry = !threadPrintPageQueries;
    ++threadPrintPageQueries;
    return 1;
}

static void testThreadPrintRefusal(void)
{
    pid_t pid;
    int status;

    fflush(stdout);
    pid = fork();
    if (!pid) {
        const WKW120_ROUTE_THREAD_TABLE_V1 *table = &WkW120RouteThreadTableV1;
        PVOID nativeCreate = slotThreadCreate;
        unsigned char bytes[WK_THREAD_PRINT_BYTES];

        failures = 0;
        CHECK(!WkW120QualifyPageQuery(threadPrintQueryPages));
        CHECK(!WkW120ReadThreadPrint(WK_THREAD_PRINT_FIRST + 0xff0, bytes));
        CHECK(threadPrintPageQueries == 2);
        CHECK(!WkW120QualifyPageQuery(NULL));
        WkW120Set9xFacts(10, 2222, 0);
        WkW120SetOptions(1);
        CHECK(WkW120Initialize() == STATUS_SUCCESS);
        WkW120SetThreadPrintLog(logMismatchedThreadPrint);
        threadPrintEnabled = 1;
        threadReady = 1;
        slotThreadCreate = (PVOID)WK_THREAD_PRINT_FIRST;
        CHECK(!prepareModelThread());
        CHECK(threadPrintReads == 1 && threadPrintLogs == WK_THREAD_PRINT_COUNT && !threadPrepares);
        CHECK(WkW120RouteThreadQueryV1(&table) == WKW120_ROUTE_THREAD_NOT_READY && !table);
        CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
        WkW120ThreadFree(NULL, threadPoolMemory);
        CHECK(!threadPoolAllocations && !threadPoolFrees);
        slotThreadCreate = nativeCreate;
        threadPrintEnabled = 0;
        CHECK(prepareModelThread() && threadPrepares == 1);
        CHECK(WkW120RouteThreadQueryV1(&table) == WKW120_ROUTE_THREAD_READY);
        if (failures) fflush(stdout);
        _exit(failures != 0);
    }
    if (pid > 0 && waitpid(pid, &status, 0) == pid &&
        WIFEXITED(status) && WEXITSTATUS(status) == 0)
        puts("PASS: WKW120 thread fingerprint refusal leaves preparation unchanged and skips unreadable windows");
    else
        CHECK(0 && "thread fingerprint refusal case");
}
#endif

static void testThreadPoolAdapters(void)
{
    int status;
    pid_t pid;

    fflush(stdout);
    pid = fork();
    if (!pid) {
        failures = 0;
        WkW120Set9xFacts(10, 2222, 0);
        WkW120SetOptions(1);
        CHECK(WkW120Initialize() == STATUS_SUCCESS);
        CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
        WkW120ThreadFree(NULL, threadPoolMemory);
        slotThreadAllocate = NULL;
        CHECK(!prepareModelThread() && !threadPrepares);
        slotThreadAllocate = (PVOID)threadNativeAllocate;
        slotExFreePool = NULL;
        CHECK(!prepareModelThread() && !threadPrepares);

        slotExFreePool = (PVOID)threadNativeFree;
        threadPrepareRefused = 1;
        CHECK(!prepareModelThread() && threadPrepares == 1);
        CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
        WkW120ThreadFree(NULL, threadPoolMemory);
        CHECK(!threadPoolAllocations && !threadPoolFrees);

        threadPrepareRefused = 0;
        CHECK(prepareModelThread() && threadPrepares == 2);
        /* The private adapters retain the prepared originals, even if the
         * slots used by the model change after binding. */
        slotThreadAllocate = NULL;
        slotExFreePool = NULL;
        CHECK(!WkW120ThreadAllocate(NULL, 0));
        WkW120ThreadFree(NULL, NULL);
        CHECK(!threadPoolAllocations && !threadPoolFrees);
        CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
        CHECK(threadPoolAllocations == 1 && !threadPoolFrees);
        threadPoolAnswer = (char *)threadPoolMemory + 1;
        CHECK(!WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)));
        CHECK(threadPoolAllocations == 2 && threadPoolFrees == 1);
        threadPoolAnswer = threadPoolMemory;
        CHECK(WkW120ThreadAllocate(NULL, sizeof(threadPoolMemory)) == threadPoolMemory);
        WkW120ThreadFree(NULL, threadPoolMemory);
        CHECK(threadPoolAllocations == 3 && threadPoolFrees == 2);
        if (failures) fflush(stdout);
        _exit(failures != 0);
    }
    CHECK(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
}

static void testThreadPublication(void)
{
    static const WCHAR byPointer[] = {'O','b','R','e','f','e','r','e','n','c','e','O','b','j','e','c','t',
        'B','y','P','o','i','n','t','e','r',0};
    unsigned mode;

    for (mode = 0; mode < 14; ++mode) {
        int status;
        pid_t pid;
        fflush(stdout);
        pid = fork();
        if (!pid) {
            WKW120_THREAD_PLATFORM platform = { TEST_THREAD_ABI, WKW120_THREAD_SE, modelVmmThread };
            WK_W120_REGISTERED list[WKW120_THREAD_COUNT + 1];
            PVOID original = slotThreadRefPointer;
            UNICODE_STRING pointerName, levelName;
            LOOKUP_FN lookup;
            LEVEL level;
            unsigned count = WKW120_THREAD_COUNT + 1;
            int fe = mode == 7 || mode >= 11;
            int prepared = mode != 5 && !fe && mode != 8 && mode != 10;
            int option = mode == 0 || (fe && mode != 13) ? 1 : mode == 5 ? 0 : 2;

            failures = 0;
            if (mode == 9) platform.Profile = WKW120_THREAD_ME;
            WkW120Set9xFacts(mode == 9 ? 90 : 10,
                mode == 9 ? 3000 : fe ? 1998 : mode == 8 ? 2223 : 2222, 0);
            if (mode == 12) WkW120SetSeLater(); /* later-family detection with conflicting version facts */
            WkW120SetOptions(option);
            CHECK(WkW120Initialize() == STATUS_SUCCESS);
#ifdef WK_W120_THREAD_ROUTE_0150
            {
                const WKW120_ROUTE_THREAD_TABLE_V1 *table = &WkW120RouteThreadTableV1;
                unsigned answer = fe || mode == 8 ? WKW120_ROUTE_THREAD_OUT_OF_SCOPE :
                    option ? WKW120_ROUTE_THREAD_NOT_READY : WKW120_ROUTE_THREAD_OPTION_OFF;

                CHECK(WkW120RouteThreadQueryV1(NULL) == WKW120_ROUTE_THREAD_UNAVAILABLE);
                CHECK(WkW120RouteThreadQueryV1(&table) == answer && !table);
            }
#endif
            lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
            level = (LEVEL)form("IoIsWdmVersionAvailable");
            RtlInitUnicodeString(&pointerName, byPointer);
            RtlInitUnicodeString(&levelName, sLevel);
            CHECK(lookup(&pointerName) == original && lookup(&levelName) == slotLevel);
            CHECK(!level(1, 0x10) && !level(1, 0x20));
            slotThreadRefPointer = NULL;
            CHECK(!WkW120PrepareThreadGroup(&platform) && threadPrepares == 0);
            slotThreadRefPointer = original;
            reenterThreadPrepare = mode == 0;
            if (mode != 10)
                CHECK(WkW120PrepareThreadGroup(&platform) == (unsigned)prepared);
            CHECK(threadPrepares == (unsigned)prepared);
            if (prepared) {
#ifdef WK_W120_THREAD_ROUTE_0150
                const WKW120_ROUTE_THREAD_TABLE_V1 *table = &WkW120RouteThreadTableV1;
                CHECK(WkW120RouteThreadQueryV1(&table) == WKW120_ROUTE_THREAD_NOT_READY && !table);
#endif
                threadReady = 1;
#ifdef WK_W120_THREAD_ROUTE_0150
                CHECK(WkW120RouteThreadQueryV1(&table) == WKW120_ROUTE_THREAD_READY &&
                    table == &WkW120RouteThreadTableV1);
#endif
                CHECK(lookup(&pointerName) == original && lookup(&levelName) == slotLevel);
                CHECK(level(1, 0) && !level(1, 0x10) && !level(1, 0x20) && !level(6, 0));
                systemMinor = 0x10;
                CHECK(level(1, 0x10) && !level(1, 0x20) && !level(6, 0));
                systemMinor = 0;
            }
            mockThreadGroup(list + 1);
            list[0] = (WK_W120_REGISTERED){ "ntoskrnl.exe", "IoIsWdmVersionAvailable", (PVOID)level };
            if (mode == 2) list[4] = list[3]; /* ten names with a duplicate replacing pointer reference */
            if (mode == 3) list[4].Address = NULL;
            if (mode == 4 || mode == 7) count = 0;
            if (mode >= 11) count = 1; /* stale level name without any thread overrides */
            threadReady = mode != 6;
            WkW120SetRegisteredLevel(list, count, option == 1 ? 0x120 : option == 2 ? 0x600 : 0);
            CHECK(lookup(&pointerName) == ((mode >= 2 && mode <= 4) || fe ? original : list[4].Address));
            CHECK(lookup(&levelName) == slotLevel);
            CHECK(!level(1, 0x10) && !level(1, 0x20) && !level(6, 0));
            CHECK(Wk600ReportedLevel() == (option == 1 ? 0x120UL : option == 2 ? 0x600UL : 0));
            if (mode == 10) {
                /* Public lookup now answers the wrapper. Preparation still
                 * has to capture the native original from its boot slot. */
                CHECK(WkW120PrepareThreadGroup(&platform) && threadPrepares == 1);
                CHECK(!level(1, 0x20));
            } else {
                CHECK(!WkW120PrepareThreadGroup(&platform));
                CHECK(threadPrepares == (unsigned)prepared);
            }
            threadReady = 0;
            CHECK(Wk600ReportedLevel() == (option == 1 ? 0x120UL : option == 2 ? 0x600UL : 0));
            CHECK(level(1, 0) && !level(1, 0x10) && !level(1, 0x20) && !level(6, 0));
            systemMinor = 0x10;
            CHECK(level(1, 0x10) && !level(1, 0x20) && !level(6, 0));
            if (failures) fflush(stdout);
            _exit(failures != 0);
        }
        if (pid <= 0 || waitpid(pid, &status, 0) != pid) {
            CHECK(0 && "could not run thread publication case");
        } else if (!WIFEXITED(status) || WEXITSTATUS(status)) {
            fprintf(stderr, "thread publication case %u failed (wait status %d)\n", mode, status);
            CHECK(0 && "thread publication case");
        }
    }
#ifdef WK_W120_THREAD_ROUTE_0150
    puts("PASS: WKW120 route thread query scope, options, readiness and native lookup");
#endif
}

/* wdf01000.sys's IofCallDriver on the 98 family (record 0084, section 3.4):
 * a stack that answers the USBDI bus interface (Me) gets KMDF's control
 * transfers with the default pipe handle and without the default-pipe flag;
 * a stack that refuses it (98 SE) sees only the form's interface query. */
typedef struct {
    USHORT Length, Function;
    LONG Status;
    PVOID DeviceHandle;
    ULONG Flags;
    PVOID Pipe;
    ULONG TransferFlags;
    ULONG Rest[24];
} USB_TEST_URB;

static struct {
    int answerBus, failDescriptor, noHandle;
    UCHAR pendingMajor, timeoutMajor;
    int timeout, completeOnTimeout, completeOnCancel, cancelledInline;
    PIRP pendingIrp;
    NTSTATUS pendingStatus;
    PIO_COMPLETION_ROUTINE completion;
    PVOID completionContext;
    unsigned ownQueries, ownDescriptors, derefs, forwarded;
    PVOID lastArgument;
    PDEVICE_OBJECT lastDevice;
} usb;

#define USB_TEST_PIPE ((PVOID)(ULONG_PTR)0xc1468accUL)
#define USB_TEST_IO_TIMEOUT ((NTSTATUS)0xc00000b5L) /* ntstatus.h */
#define USB_TEST_CANCELLED ((NTSTATUS)0xc0000120L) /* ntstatus.h */

static VOID NTAPI usbDeref(PVOID context)
{
    CHECK(context == &usb);
    ++usb.derefs;
}

static void usbComplete(void)
{
    PIRP irp = usb.pendingIrp;

    CHECK(irp != NULL && usb.completion != NULL);
    if (!irp || !usb.completion) return;
    usb.pendingIrp = NULL;
    irp->IoStatus.Status = usb.pendingStatus;
    CHECK(usb.completion(usb.lastDevice, irp, usb.completionContext) ==
          STATUS_MORE_PROCESSING_REQUIRED);
}

static VOID NTAPI usbCancel(PDEVICE_OBJECT device, PIRP irp)
{
    unsigned frees = irpFrees, pool = poolFrees;
    PRKEVENT done = usb.completionContext;

    CHECK(device == usb.lastDevice && irp == usb.pendingIrp);
    CHECK(irp->Cancel && irp->CancelRoutine == NULL);
    IoReleaseCancelSpinLock(irp->CancelIrql);
    usb.pendingStatus = USB_TEST_CANCELLED;
    usbComplete();
    CHECK(irpFrees == frees && poolFrees == pool);
    if (poolFrees == pool) CHECK(done->Header.SignalState == 1);
    ++usb.cancelledInline;
}

static NTSTATUS usbWait(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    CHECK(usb.pendingIrp != NULL && object == usb.completionContext);
    CHECK(reason == Executive && mode == KernelMode && !alertable && irql == PASSIVE_LEVEL);
    CHECK(timeout && timeout->QuadPart == -50000000L);
    if (!usb.timeout || usb.completeOnTimeout) {
        usbComplete();
        CHECK(((PRKEVENT)object)->Header.SignalState == 1);
    }
    return usb.timeout ? STATUS_TIMEOUT : STATUS_SUCCESS;
}

static NTSTATUS usbAnswer(PIRP irp, NTSTATUS status)
{
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);

    if (next->MajorFunction != usb.pendingMajor) {
        irp->IoStatus.Status = status;
        return status;
    }
    CHECK(usb.pendingIrp == NULL && next->CompletionRoutine != NULL);
    CHECK(next->Context == lastPoolAllocation);
    usb.pendingIrp = irp;
    usb.pendingStatus = status;
    usb.completion = next->CompletionRoutine;
    usb.completionContext = next->Context;
    if (usb.completeOnCancel) {
        next->DeviceObject = usb.lastDevice;
        IoSetNextIrpStackLocation(irp);
        irp->CancelRoutine = usbCancel;
    }
    return STATUS_PENDING;
}

static NTSTATUS usbLowerFake(PDEVICE_OBJECT device, PIRP irp)
{
    static const GUID usbdi = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    usb.lastDevice = device;
    if (next->CompletionRoutine == NULL || next->Context == NULL) {
        /* The client's own request, passed on. */
        ++usb.forwarded;
        usb.lastArgument = next->Parameters.Others.Argument1;
        return STATUS_SUCCESS;
    }
    CHECK(irp->StackCount == device->StackSize);
    CHECK(irql == PASSIVE_LEVEL);
    if (next->MajorFunction == 0x1b) {
        USHORT *iface = next->Parameters.Others.Argument3;
        CHECK(next->MinorFunction == 0x08);
        CHECK(!memcmp(next->Parameters.Others.Argument1, &usbdi, sizeof(usbdi)));
        CHECK(irp->IoStatus.Status == STATUS_NOT_SUPPORTED);
        CHECK(((ULONG_PTR)next->Parameters.Others.Argument2 & 0xffff) == iface[0]);
        CHECK(((ULONG_PTR)next->Parameters.Others.Argument2 >> 16) == iface[1]);
        ++usb.ownQueries;
        if (usb.timeoutMajor == next->MajorFunction) return usbAnswer(irp, USB_TEST_IO_TIMEOUT);
        if (!usb.answerBus) return usbAnswer(irp, STATUS_NOT_SUPPORTED);
        {
            PVOID *fields = (PVOID *)((char *)iface + sizeof(PVOID));
            fields[0] = &usb;                       /* Context */
            fields[2] = (PVOID)usbDeref;            /* InterfaceDereference */
        }
        return usbAnswer(irp, STATUS_SUCCESS);
    }
    CHECK(next->MajorFunction == 0x0f);
    CHECK((ULONG)(ULONG_PTR)next->Parameters.Others.Argument3 == 0x00220003UL);
    {
        USB_TEST_URB *urb = next->Parameters.Others.Argument1;
        CHECK(urb->Function == 0x000b && urb->Pipe == NULL);
        CHECK(urb->Rest[0] == 18);              /* TransferBufferLength */
        ++usb.ownDescriptors;
        if (usb.timeoutMajor == next->MajorFunction) return usbAnswer(irp, USB_TEST_IO_TIMEOUT);
        if (usb.failDescriptor) return usbAnswer(irp, STATUS_UNSUCCESSFUL);
        if (!usb.noHandle) urb->Pipe = USB_TEST_PIPE;
        return usbAnswer(irp, STATUS_SUCCESS);
    }
}

static NTSTATUS usbClient(PDEVICE_OBJECT device, UCHAR major, UCHAR minor, PVOID a1, PVOID a2, PVOID a3)
{
    typedef NTSTATUS (FASTCALL *CALL)(PDEVICE_OBJECT, PIRP);
    PIRP irp = IoAllocateIrp(4, FALSE);
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = major;
    next->MinorFunction = minor;
    next->Parameters.Others.Argument1 = a1;
    next->Parameters.Others.Argument2 = a2;
    next->Parameters.Others.Argument3 = a3;
    status = ((CALL)kmdfCallForm)(device, irp);
    free(irp);
    return status;
}

static void usbTransfer(PDEVICE_OBJECT device, USB_TEST_URB *urb, USHORT function, ULONG flags, PVOID pipe)
{
    memset(urb, 0, sizeof(*urb));
    urb->Length = sizeof(*urb);
    urb->Function = function;
    urb->TransferFlags = flags;
    urb->Pipe = pipe;
    CHECK(usbClient(device, 0x0f, 0, urb, NULL, (PVOID)(ULONG_PTR)0x00220003UL) == STATUS_SUCCESS);
}

static void kmdfUsbDefaultPipe(void)
{
    static const GUID usbdi = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    static const GUID other = {0x12345678, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
    DEVICE_OBJECT *se = makeDevice(), *me = makeDevice(), *late = makeDevice();
    USB_TEST_URB urb;
    PVOID v1 = (PVOID)(ULONG_PTR)(0x24 | 1 << 16), big = (PVOID)(ULONG_PTR)(0x400 | 1 << 16);
    unsigned frees = irpFrees, pool = poolFrees;

    CHECK(kmdfCallForm != NULL);
    if (!kmdfCallForm) return;
    se->StackSize = me->StackSize = late->StackSize = 3;
    memset(&usb, 0, sizeof(usb));
    usbLower = usbLowerFake;
    irql = PASSIVE_LEVEL;

    /* Cancellation completes the timed-out query inside IoCancelIrp. */
    {
        unsigned misses = kmdfUsbMissLogs;
        usb.answerBus = 1;
        usb.pendingMajor = 0x1b;
        usb.timeout = usb.completeOnCancel = 1;
        CHECK(usbClient(se, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.cancelledInline == 1 && usb.pendingIrp == NULL);
        CHECK(irpFrees == frees + 1 && poolFrees == pool + 1 &&
              lastPoolFree == usb.completionContext);
        CHECK(usb.ownQueries == 1 && usb.ownDescriptors == 0 && usb.derefs == 0 &&
              usb.forwarded == 1);
        usb.pendingMajor = 0;
        usb.answerBus = usb.timeout = usb.completeOnCancel = 0;
        irql = DISPATCH_LEVEL;
        usbTransfer(se, &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && kmdfUsbMissLogs == misses + 1);
        irql = PASSIVE_LEVEL;
    }

    /* 98 SE: the retry probes again and the stack refuses the interface. */
    CHECK(usbClient(se, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 2 && usb.ownDescriptors == 0 && usb.derefs == 0 &&
          usb.forwarded == 3);
    CHECK(irpFrees == frees + 2 && poolFrees == pool + 2);
    /* KMDF's USBD form passes unchanged. */
    usbTransfer(se, &urb, 0x0008, 0x03, USB_TEST_PIPE);
    CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03 && usb.forwarded == 4);

    /* Me: the interface is answered, dereferenced, the handle learnt once. */
    usb.answerBus = 1;
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 3 && usb.derefs == 1 && usb.ownDescriptors == 1 && usb.forwarded == 5);
    CHECK(irpFrees == frees + 4 && poolFrees == pool + 4);
    /* Another interface, a size beyond the form's buffer, or a raised IRQL: not asked. */
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&other, v1, NULL) == STATUS_SUCCESS);
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, big, NULL) == STATUS_SUCCESS);
    irql = DISPATCH_LEVEL;
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 3 && usb.forwarded == 8);
    /* The USBPORT form at DISPATCH_LEVEL: the handle filled, the flag taken out. */
    usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03 && usb.forwarded == 9);
    CHECK(usb.lastArgument == &urb);
    /* A transfer with its own handle, or not a control transfer: unchanged. */
    usbTransfer(me, &urb, 0x0008, 0x0b, (PVOID)(ULONG_PTR)0x1234);
    CHECK(urb.Pipe == (PVOID)(ULONG_PTR)0x1234 && urb.TransferFlags == 0x0b);
    usbTransfer(me, &urb, 0x0009, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
    usbTransfer(me, &urb, 0x0008, 0x03, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x03);
    /* Another device's transfer at DISPATCH_LEVEL is not given Me's handle. */
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.ownDescriptors == 1);
    /* At PASSIVE_LEVEL an unknown device also passes unchanged. */
    irql = PASSIVE_LEVEL;
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.ownDescriptors == 1);
    /* Prefetch learns the handle when the descriptor completes during the wait. */
    usb.pendingMajor = 0x0f;
    CHECK(usbClient(late, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 4 && usb.derefs == 2 && usb.ownDescriptors == 2);
    usb.pendingMajor = 0;
    /* A removal forgets the device; a failed request leaves it unknown. */
    CHECK(usbClient(me, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
    usb.failDescriptor = 1;
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    usb.failDescriptor = 0;
    usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.ownDescriptors == 3);
    irql = DISPATCH_LEVEL;
    usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.ownDescriptors == 3);
    irql = PASSIVE_LEVEL;
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03 && usb.ownDescriptors == 3);
    CHECK(irpFrees == frees + 8 && poolFrees == pool + 8);
    CHECK(usbClient(late, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);

    /* A successful descriptor with no handle is remembered until a removal
     * or the next bus-interface query. */
    usb.noHandle = 1;
    CHECK(usbClient(late, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 6 && usb.ownDescriptors == 4);
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
    irql = DISPATCH_LEVEL;
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
    irql = PASSIVE_LEVEL;
    {
        unsigned forwarded = usb.forwarded;
        CHECK(usbClient(late, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.forwarded == forwarded + 1);
    }
    CHECK(usb.ownQueries == 7 && usb.ownDescriptors == 5);
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
    CHECK(usbClient(late, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
    CHECK(usbClient(late, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 8 && usb.ownDescriptors == 6);
    usb.noHandle = 0;
    CHECK(usbClient(late, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.ownQueries == 9 && usb.ownDescriptors == 7 && usb.derefs == 7);
    CHECK(irpFrees == frees + 16 && poolFrees == pool + 16);
    irql = DISPATCH_LEVEL;
    usbTransfer(late, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
    irql = PASSIVE_LEVEL;
    CHECK(usbClient(late, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);

    /* A late bus reply still owns its IRP, pool and interface reference. */
    {
        unsigned derefs = usb.derefs;
        PVOID call;
        frees = irpFrees;
        pool = poolFrees;
        usb.pendingMajor = 0x1b;
        usb.timeout = 1;
        poolPoison = 1;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        poolPoison = 0;
        call = lastPoolAllocation;
        CHECK(usb.ownQueries == 10 && usb.ownDescriptors == 7);
        CHECK(irpFrees == frees && poolFrees == pool && usb.derefs == derefs);
        CHECK(usb.pendingIrp && usb.pendingIrp->Cancel && usb.completionContext == call);
        usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.ownDescriptors == 7);
        CHECK(irpFrees == frees && poolFrees == pool);
        usbComplete();
        CHECK(irpFrees == frees + 1 && poolFrees == pool + 1 && lastPoolFree == call);
        CHECK(usb.derefs == derefs + 1);
    }

    /* A timeout can race a completed descriptor. Its result is still used. */
    frees = irpFrees;
    pool = poolFrees;
    usb.pendingMajor = 0x0f;
    usb.completeOnTimeout = 1;
    CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
    CHECK(usb.pendingIrp == NULL && usb.ownQueries == 11 && usb.ownDescriptors == 8);
    CHECK(irpFrees == frees + 2 && poolFrees == pool + 2 &&
          lastPoolFree == usb.completionContext);
    usb.pendingMajor = 0;
    usb.timeout = usb.completeOnTimeout = 0;
    usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
    CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03 && usb.ownDescriptors == 8);
    CHECK(usbClient(me, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);

    /* An abandoned descriptor owns its IRP and call until completion. */
    {
        unsigned queries = usb.ownQueries, descriptors = usb.ownDescriptors;
        unsigned derefs = usb.derefs, forwarded = usb.forwarded;
        PVOID call;
        frees = irpFrees;
        pool = poolFrees;
        usb.pendingMajor = 0x0f;
        usb.timeout = usb.noHandle = 1;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        call = lastPoolAllocation;
        CHECK(usb.ownQueries == queries + 1 && usb.ownDescriptors == descriptors + 1);
        CHECK(irpFrees == frees + 1 && poolFrees == pool + 1 && lastPoolFree != call);
        CHECK(usb.derefs == derefs + 1 && usb.forwarded == forwarded + 1);
        CHECK(usb.pendingIrp && usb.pendingIrp->Cancel && usb.completionContext == call);
        irql = DISPATCH_LEVEL;
        usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.forwarded == forwarded + 2);
        CHECK(usb.ownQueries == queries + 1 && usb.ownDescriptors == descriptors + 1);
        CHECK(irpFrees == frees + 1 && poolFrees == pool + 1);
        irql = PASSIVE_LEVEL;
        if (usb.pendingIrp) {
            PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(usb.pendingIrp);
            USB_TEST_URB *descriptor = next->Parameters.Others.Argument1;
            CHECK(descriptor->Pipe == NULL && usb.pendingStatus == STATUS_SUCCESS);
            descriptor->Pipe = USB_TEST_PIPE;
            usbComplete();
        }
        CHECK(usb.pendingIrp == NULL);
        CHECK(irpFrees == frees + 2 && poolFrees == pool + 2 && lastPoolFree == call);
        CHECK(usb.derefs == derefs + 1);
        usb.pendingMajor = 0;
        usb.timeout = usb.noHandle = 0;
        irql = DISPATCH_LEVEL;
        usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b && usb.forwarded == forwarded + 3);
        CHECK(usb.ownQueries == queries + 1 && usb.ownDescriptors == descriptors + 1);
        CHECK(irpFrees == frees + 2 && poolFrees == pool + 2 && usb.derefs == derefs + 1);
        irql = PASSIVE_LEVEL;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.ownQueries == queries + 2 && usb.ownDescriptors == descriptors + 2);
        CHECK(irpFrees == frees + 4 && poolFrees == pool + 4);
        CHECK(usb.derefs == derefs + 2 && usb.forwarded == forwarded + 4);
        CHECK(usbClient(me, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
    }

    /* The stack's own timeout completes the request and permits a retry. */
    {
        unsigned queries = usb.ownQueries, descriptors = usb.ownDescriptors;
        unsigned derefs = usb.derefs, forwarded = usb.forwarded;
        frees = irpFrees;
        pool = poolFrees;
        usb.timeoutMajor = 0x1b;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.ownQueries == queries + 1 && usb.ownDescriptors == descriptors);
        CHECK(irpFrees == frees + 1 && poolFrees == pool + 1 && lastPoolFree == lastPoolAllocation);
        CHECK(usb.pendingIrp == NULL && usb.derefs == derefs && usb.forwarded == forwarded + 1);

        usb.timeoutMajor = usb.pendingMajor = 0x0f;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.ownQueries == queries + 2 && usb.ownDescriptors == descriptors + 1);
        CHECK(irpFrees == frees + 3 && poolFrees == pool + 3 && lastPoolFree == usb.completionContext);
        CHECK(usb.pendingIrp == NULL && usb.derefs == derefs + 1 && usb.forwarded == forwarded + 2);

        usb.timeoutMajor = usb.pendingMajor = 0;
        CHECK(usbClient(me, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        CHECK(usb.ownQueries == queries + 3 && usb.ownDescriptors == descriptors + 2);
        CHECK(irpFrees == frees + 5 && poolFrees == pool + 5);
        CHECK(usb.pendingIrp == NULL && usb.derefs == derefs + 2 && usb.forwarded == forwarded + 3);
        irql = DISPATCH_LEVEL;
        usbTransfer(me, &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03 && usb.forwarded == forwarded + 4);
        irql = PASSIVE_LEVEL;
        CHECK(usbClient(me, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
    }

    /* Seventeen targets that never pass a removal down: the oldest entry
     * goes, and a target asking for the bus again is learnt again. */
    {
        DEVICE_OBJECT *many[17];
        unsigned i, learnt = usb.ownDescriptors;
        usb.answerBus = 1;
        for (i = 0; i < 17; ++i) {
            many[i] = makeDevice();
            many[i]->StackSize = 3;
            CHECK(usbClient(many[i], 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        }
        CHECK(usb.ownDescriptors == learnt + 17);
        irql = DISPATCH_LEVEL;
        usbTransfer(many[16], &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
        usbTransfer(many[0], &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
        irql = PASSIVE_LEVEL;
        CHECK(usbClient(many[0], 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
        irql = DISPATCH_LEVEL;
        usbTransfer(many[0], &urb, 0x0008, 0x0b, NULL);
        CHECK(urb.Pipe == USB_TEST_PIPE && usb.ownDescriptors == learnt + 18);
        irql = PASSIVE_LEVEL;
        /* A slot freed and filled again holds the newest entry: a full
         * table then gives up the oldest (many[3]), not that one. */
        {
            DEVICE_OBJECT *newer = makeDevice(), *newest = makeDevice();
            newer->StackSize = newest->StackSize = 3;
            CHECK(usbClient(many[2], 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
            CHECK(usbClient(newer, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
            irql = DISPATCH_LEVEL;
            usbTransfer(many[3], &urb, 0x0008, 0x0b, NULL);
            CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
            irql = PASSIVE_LEVEL;
            CHECK(usbClient(newest, 0x1b, 0x08, (PVOID)&usbdi, v1, NULL) == STATUS_SUCCESS);
            irql = DISPATCH_LEVEL;
            usbTransfer(newer, &urb, 0x0008, 0x0b, NULL);
            CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
            usbTransfer(newest, &urb, 0x0008, 0x0b, NULL);
            CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
            usbTransfer(many[3], &urb, 0x0008, 0x0b, NULL);
            CHECK(urb.Pipe == NULL && urb.TransferFlags == 0x0b);
            usbTransfer(many[4], &urb, 0x0008, 0x0b, NULL);
            CHECK(urb.Pipe == USB_TEST_PIPE && urb.TransferFlags == 0x03);
            irql = PASSIVE_LEVEL;
            CHECK(usbClient(newer, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
            CHECK(usbClient(newest, 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
            freeDevice(newer);
            freeDevice(newest);
        }
        for (i = 0; i < 17; ++i) {
            CHECK(usbClient(many[i], 0x1b, 0x02, NULL, NULL, NULL) == STATUS_SUCCESS);
            freeDevice(many[i]);
        }
    }

    usbLower = NULL;
    freeDevice(se);
    freeDevice(me);
    freeDevice(late);
    puts("PASS: WKW120.SYS KMDF USB default pipe on the 98 family");
}

int main(int argc, char **argv)
{
    POBJECT_TYPE ntEventCell = (POBJECT_TYPE)&eventTypeObject;
    WKW120_PLATFORM98 incomplete = { allocateFixedPage, NULL, enterFe, NULL, NULL, NULL, updateFe };
    WKW120_PLATFORM98 platform = {
        allocateFixedPage, freeFixedPage, enterFe, leaveFe, enterFe, unlockFe, updateFe
    };
    unsigned anchor;
    PVOID *slot;
    alarm(60);
    setvbuf(stdout, NULL, _IONBF, 0);
    (void)argc;
    (void)argv;
    if (argc == 4 && !strcmp(argv[1], "--pe-targets")) {
        ULONG i;
        unsigned profile = (unsigned)atoi(argv[2]), option = (unsigned)atoi(argv[3]);
        if (profile > 6 || option > 2)
            return 2;
        initializePeProfile(profile, option, 1, NULL, NULL);
        for (i = 0; i < WkW120Count; ++i)
            printf("%s %p\n", WkW120Table[i].Name, W120Target[i]);
        return failures != 0;
    }
#ifdef WKW120_ELF_TEST
    if (argc == 1) {
        peRefusalProfiles();
        int status;
        pid_t child = fork();
        if (!child) {
            peQualifiedMappings();
            peMissingTeardownService();
            peRequalifyMappings();
            _exit(failures != 0);
        }
        CHECK(child > 0 && waitpid(child, &status, 0) == child &&
              WIFEXITED(status) && !WEXITSTATUS(status));
        peUnqualifiedMappings();
        unmatchedExports(FALSE);
        unmatchedExports(TRUE);
        CHECK(WkW120Initialize() == STATUS_SUCCESS);
        scopedExportAbi();
        printf("WKW120 x86 export thunks: %u entries, %d checks, %d failures\n",
            WkW120Count, checks, failures);
        return failures != 0;
    }
#endif
#ifdef WK_W120_THREAD_ROUTE_0150
    testThreadPrintRefusal();
#endif
    testThreadPoolAdapters();
    testThreadPublication();
    CHECK(WkW120Get98Anchor() == slotWait);
    CHECK(WkW120Get98IrqlTarget(0x8000010fu) == slotRaise);
    CHECK(WkW120Get98IrqlTarget(0x8000010eu) == slotLower);
    CHECK(!WkW120Get98IrqlTarget(0x0001010fu));
    for (anchor = 0; WkW120Imports[anchor].Name; ++anchor)
        if (!strcmp(WkW120Imports[anchor].Name, "KeWaitForSingleObject"))
            break;
    CHECK(WkW120Imports[anchor].Name != NULL);
    slot = WkW120Imports[anchor].Slot;
    CHECK(!WkW120CanSupply98("MmAllocatePagesForMdl"));
    WkW120Set98Platform(&incomplete);
    CHECK(!WkW120CanSupply98("MmFreePagesFromMdl"));
    CHECK(!WkW120CanSupply98("KeEnterCriticalRegion"));
    CHECK(!WkW120CanSupply98("KeLeaveCriticalRegion"));
    CHECK(!WkW120CanSupply98("ExEnterCriticalRegionAndAcquireResourceExclusive"));
    CHECK(!WkW120CanSupply98("ExEnterCriticalRegionAndAcquireResourceShared"));
    CHECK(!WkW120CanSupply98("ExReleaseResourceAndLeaveCriticalRegion"));
    CHECK(!WkW120CanSupply98("PoRegisterSystemState"));
    CHECK(!WkW120CanSupply98("PoUnregisterSystemState"));
    incomplete = platform;
    incomplete.EnterCritical = NULL;
    WkW120Set98Platform(&incomplete);
    CHECK(!WkW120CanSupply98("KeEnterCriticalRegion"));
    CHECK(!WkW120CanSupply98("KeLeaveCriticalRegion"));
    CHECK(!WkW120CanSupply98("ExReleaseResourceAndLeaveCriticalRegion"));
    CHECK(WkW120CanSupply98("PoRegisterSystemState"));
    CHECK(WkW120CanSupply98("PoUnregisterSystemState"));
    incomplete = platform;
    incomplete.UnlockPower = NULL;
    WkW120Set98Platform(&incomplete);
    CHECK(WkW120CanSupply98("KeEnterCriticalRegion"));
    CHECK(WkW120CanSupply98("KeLeaveCriticalRegion"));
    CHECK(WkW120CanSupply98("ExEnterCriticalRegionAndAcquireResourceExclusive"));
    CHECK(WkW120CanSupply98("ExEnterCriticalRegionAndAcquireResourceShared"));
    CHECK(WkW120CanSupply98("ExReleaseResourceAndLeaveCriticalRegion"));
    CHECK(!WkW120CanSupply98("PoRegisterSystemState"));
    CHECK(!WkW120CanSupply98("PoUnregisterSystemState"));
    WkW120Set98Platform(&platform);
    memset(&platform, 0, sizeof(platform));
    CHECK(WkW120CanSupply98("MmAllocatePagesForMdl"));
    CHECK(WkW120CanSupply98("MmFreePagesFromMdl"));
    CHECK(WkW120CanSupply98("KeEnterCriticalRegion"));
    CHECK(WkW120CanSupply98("KeLeaveCriticalRegion"));
    CHECK(WkW120CanSupply98("PoRegisterSystemState"));
    CHECK(WkW120CanSupply98("PoUnregisterSystemState"));
    CHECK(!WkW120CanSupply98("IoRequestDeviceEject"));
    CHECK(!WkW120CanSupply98("KeReadStateMutex"));
    everyName();
    rangeLists();
    mutexWaitAlias();
    heldImports();
    privilegeModes();
    delayCompletion();
    controllerObjects();
    testHalBeep(form("HalMakeBeep"));
    errorLog();
    halSetBusData();
    dispatcherStep6();
    registryStep9();
    noImplementation();
    slist();
    workItem();
    freePoolTag();
    mdlPages();
    platform98();
    WkW120Imports[anchor].Slot = NULL;
    CHECK(WkW120Get98Anchor() == NULL);
    WkW120Imports[anchor].Slot = slot;
    completionContext();
    attachAndAssociate();
    busyQueue();
    as2000();
    startRecord();
    deleteGuard98();
    asDefault();
    reuseIrp();
    deleteValue();
    nativeEventState();
    tryFastMutex();
    largeIntegerDivide();
    uuidCreate98();
    verifySuite();
    asDefault();
    mapSpecifyCache();
    events(1);
    as2000();
    ExEventObjectType = &ntEventCell;
    events(0);
    ExEventObjectType = &eventTypeObject;
    asDefault();
    forwardSync();
    sdLock();
    option();
    targets();
    nativeEjectLookup();
    targetChange98();
    lookup();
    lookup2000();
    versionSecurity9x();
    lookup98();
    version2000();
    as2000();
    errorLog();
    shutdownRegistration();
    interruptTable();
    mdlAdvance();
    asDefault();
    initStates();
    asDefault();
    portCls();
    hash98();
    downcase98();
    step3Gate();
    kmdfAnsiChar();
    kmdfLoaderContention();
    kmdfLoader();
    kmdfRemoveLockWait();
    kmdfOwnService();
    kmdfOwnMissingExport();
    kmdfRequestEject();
    kmdfUsbDefaultPipe();
    asDefault();
    xpDebugFormats();
    as2000();
    ownedQueueFamily();
    testMdl2k();
    asDefault();
    kmdfRefusedPaths();
    kmdfRefusedPass();
    kmdfRefusedAfterSetup();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.SYS checks\n", checks);
    return 0;
}
