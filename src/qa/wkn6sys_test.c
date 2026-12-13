/* Native NDIS 5.1 boundary tests for route C.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../ndis/wkn6sys.c"

/* Many cases below have the vendor deregister after a successful entry, outside its unload, to exercise the
 * route's withdrawal; the image retention that brings (sysKeepImages) is checked by its own cases, which set
 * keepImagesChecked, and is a restart's to clear in the others. */
static int keepImagesChecked;
#define WkN6SysStop() (keepImagesChecked ? WkN6SysStop() :     (sysKeepImages = 0, sysOrphanObject = sysStagedObject = NULL, sysOrphanUnload = sysStagedUnload = NULL, WkN6SysStop()))

#define CHECK(condition) do { ++checks; assert(condition); } while (0)
#define TEST_OID 0xff010203U

static DRIVER_OBJECT object;
static DRIVER_EXTENSION extension;
static DEVICE_OBJECT pdo, fdo, vendorDevice, controlDevice, lowerFilter;
static DRIVER_OBJECT lowerDriver;      /* a lower filter's driver: copies its location and calls down */
static UNICODE_STRING registryPath;
static NDIS_MINIPORT_CHARACTERISTICS native;
static PVOID driverHandle, adapterHandle, nativeContext;
static WKN6_NET_BUFFER_LIST *pendingSend;
static WKN6_OID_REQUEST *pendingOid;
static PDRIVER_DISPATCH savedDispatch;
static PDRIVER_ADD_DEVICE savedAddDevice;
static PDRIVER_UNLOAD savedUnload;
static unsigned lateDispatchCalls, lateAddCalls, lateUnloadCalls, driverReferences;
static int inShutdown, failStop, pendingStop, failControlDelete, failSetupKey, failImageInitialize;
static int growValue;
static unsigned mdlMaps;
static PVOID testGetSystemAddressForMdl(PMDL mdl)
{
    ++mdlMaps;
    return mdl->MappedSystemVa;
}
static ULONG settingType = REG_DWORD, settingBytes = sizeof(WKN6_U32);
static int failImageAdd, failVendorAdd, failNativeAdd, failConfiguration;
#ifdef WKN6_NATIVE_WIFI
static int nativeWifi;
#endif
static unsigned checks, allocations, registerCalls, terminated, nativeUnloads;
#include "wkn6_library_test.h"

static PVOID NTAPI libraryNative(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    const unsigned char *present = context;
    unsigned i;
    (void)module; (void)ordinal;
    for (i = 0; i < sizeof(libraryNames) / sizeof(libraryNames[0]); ++i)
        if (!strcmp(name, libraryNames[i].Name) && present[i]) return (PVOID)libraryNative;
    return NULL;
}

static void checkLibraryImports(void)
{
#ifdef WKN6_ROUTE_9X
    static const char *const profiles[] = { "w98se", "me" };
    const unsigned route = COV_B, expected = 9;
#elif defined(WKN6_NDIS50)
    static const char *const profiles[] = { "w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4" };
    const unsigned route = COV_C, expected = 40;
#else
    static const char *const profiles[] = { "xp-x86", "w2k3-x86", "w2k3-x64" };
    const unsigned route = COV_C, expected = 48;
#endif
    unsigned p, i;
    char path[100];
    unsigned char present[sizeof(libraryNames) / sizeof(libraryNames[0])];
    const WKPB_RESOLVER native = { "ndis.sys", NULL, 0, libraryNative, present };
    for (p = 0; p < sizeof(profiles) / sizeof(profiles[0]); ++p) {
        unsigned served = 0;
        snprintf(path, sizeof(path), "../scripts/imports/systems/%s/ndis.exp", profiles[p]);
        libraryCatalog(path, present);
        for (i = 0; i < sizeof(libraryNames) / sizeof(libraryNames[0]); ++i) {
            const char *name = libraryNames[i].Name;
            PVOID address = sysResolveImport((PVOID)&native, "ndis.sys", name, 0);
            if (libraryNames[i].Routes & COV_LOCAL) {
                CHECK(address && address != (PVOID)libraryNative);
            } else if ((libraryNames[i].Routes & route) && present[i]) {
                CHECK(address == (PVOID)libraryNative);
                ++served;
            } else {
                CHECK(!address);
            }
        }
        CHECK(served == expected);
    }
}

static unsigned vendorAddCalls, nativeAddCalls, vendorIrps, nativeIrps;
static unsigned haltCalls, upperUnloads, vendorUnloads, addCalls, removeCalls;
static unsigned startDeviceCalls, filterCalls, busFilterCalls;
static WKN6_STATUS startDeviceStatus, filterStatus;
static NTSTATUS busFilterStatus = STATUS_NOT_SUPPORTED;
static int filteredList, busPending, pendingStart, allocateInOptions, closeDuringAllocation;
static PIRP deferredFilter;            /* a lower answer completed only when the route waits */
static unsigned driverRefs, belowStarts, filterDevices, nativePowerIrps, nativeOtherIrps, powerStarts;
static PDEVICE_OBJECT heldDevice;        /* a late requester's reference keeps this device object */
static unsigned watchAttaches, attachRefusals;
static unsigned enumerations, enumeratedReferences;
static int irpDuringAttach, raceAttach, failWorkItem;
static struct SYS_DRIVER *removeDuringUnloadDrain;
static VOID dispatchIrp(PDEVICE_OBJECT, unsigned, unsigned);
static unsigned removeLockOps;
static PIRP heldPower;                 /* a device power IRP the native NDIS completes later */
static int holdPower, withoutStartDevice;
static int nativeKeepsEntries;           /* the 98 family's registration: no AddDevice or unload set */
static DEVICE_OBJECT upperFilter;      /* an upper filter attached above the route's watch */
static PDEVICE_OBJECT upperLower;
static DRIVER_OBJECT upperDriver;
static NTSTATUS NTAPI nativeBelowDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device; (void)irp; (void)context;
    ++belowStarts;
    return STATUS_MORE_PROCESSING_REQUIRED;
}
static PIRP heldStart;                 /* a start the native NDIS keeps to complete later */
static VOID allocateDriverObjects(PVOID handle);
static unsigned sendDone, receiveCalls, returnCalls, queryDone, setDone, surpriseCalls, cancelCalls;
static unsigned shutdownCalls, configOpens, configCloses, workCalls, timerCalls;
#ifdef WKN6_ROUTE_9X
/* The loader's stall form held quiet over the image's shutdown (record 0119,
 * amendment "Stall polls at PASSIVE_LEVEL"). */
static int stallQuietNow;
static unsigned stallQuietSets;
void WkN6Sys9xStallQuiet(int quiet)
{
    CHECK(quiet == !stallQuietNow);
    stallQuietNow = quiet;
    if (quiet) ++stallQuietSets;
}
#endif
static int failRegistration, failWrapper, failControl, haltOnNativeUnload, withSetting;
#define SYS_TEST_OVERRUN_TAG 0x45464748UL
static ULONG failAllocationTag;
#ifdef WKN6_ROUTE_9X
static int (*refusePoolAllocation)(SIZE_T bytes, ULONG tag);
#endif
static PVOID controlAtUnload;
static SYS_DRIVER *pendingRouteCall;
static SYS_CONTROL *pendingControlCall;
static unsigned controlIrps, routeWaits, controlWaits;
static int checkControlPublication;
static unsigned nativeDeviceDeletes;
#ifdef WKN6_NDIS50
static ADAPTER_SHUTDOWN_HANDLER nativeShutdown;
static PVOID shutdownContext;
#else
static ULONG systemNdis = 0x00050001UL;
#endif
static WKN6_U32 setting;
static KIRQL currentIrql;
static unsigned irqlChanges;
static PKSPIN_LOCK initializedSpin;
static int wrapper, lowerAdapter, configuration, configHandle, poolToken, controlHandle;
static int nativeInitializing, protocolHandle;
/* What NDIS's handle gives is NDIS's until that handle is closed: the
 * fake spoils it then. */
static NDIS_CONFIGURATION_PARAMETER nativeParameter;
static int vendorContext, addContext, cancelToken;
static WKN6_U32 lastHalt;
static UCHAR frame[64];
static PKTIMER armedTimer;
static PVOID haltTimer, haltWork;
static unsigned haltDrainWaits;
static VOID finishHaltCallbacks(WK6_ADAPTER *);
static ULONGLONG ticks = 30000;

static NTSTATUS callDispatch(PDRIVER_DISPATCH, PDEVICE_OBJECT, unsigned, unsigned);

#ifdef WKN6_ROUTE_9X
static PVOID liveSlabMemory[64];
static unsigned liveSlabs;
static SIZE_T lastPoolBytes;
#endif

PVOID ExAllocatePoolWithTag(POOL_TYPE kind, SIZE_T bytes, ULONG tag)
{
    PVOID memory;
    CHECK(kind == NonPagedPool || (kind == PagedPool && currentIrql == PASSIVE_LEVEL));
    if (tag && tag == failAllocationTag) {
        failAllocationTag = 0;
        return NULL;
    }
#ifdef WKN6_ROUTE_9X
    if (refusePoolAllocation && refusePoolAllocation(bytes, tag)) return NULL;
    lastPoolBytes = bytes;
#endif
    if (bytes == 0xffffffffUL) return NULL;
    /* Give the overrun case writable backing past the requested length. */
    if (tag == SYS_TEST_OVERRUN_TAG) bytes += sizeof(PVOID);
    memory = malloc(bytes ? bytes : 1);
    CHECK(memory != NULL);
#ifdef WKN6_ROUTE_9X
    /* The route's record slabs (wkn6rlive.h) are counted apart, so the
     * counts of the cases stay those of the blocks they make. */
    if (tag == SYS9X_LIVE_TAG) {
        unsigned i;
        for (i = 0; i < sizeof(liveSlabMemory) / sizeof(liveSlabMemory[0]) && liveSlabMemory[i]; ++i) ;
        CHECK(i < sizeof(liveSlabMemory) / sizeof(liveSlabMemory[0]));
        liveSlabMemory[i] = memory;
        ++liveSlabs;
        return memory;
    }
#endif
    ++allocations;
    return memory;
}

VOID ExFreePool(PVOID memory)
{
#ifdef WKN6_ROUTE_9X
    unsigned i;
    for (i = 0; memory && i < sizeof(liveSlabMemory) / sizeof(liveSlabMemory[0]); ++i)
        if (liveSlabMemory[i] == memory) {
            liveSlabMemory[i] = NULL;
            --liveSlabs;
            free(memory);
            return;
        }
#endif
    CHECK(allocations > 0);
    --allocations;
    free(memory);
}
VOID KeInitializeSpinLock(KSPIN_LOCK *spin)
{
#ifdef WK6SYS_NATIVE_DIAG_TEST
    if (spin == &lock)
#endif
    {
        assert(!initializedSpin);
        initializedSpin = spin;
    }
    *spin = 0;
}
/* stopWhenUnlisted: a finalizer finishing a deferred unload; the loader's stop check runs at the first
 * lock taken after that route has left the list, as the loader's unload can on another processor. */
static struct SYS_DRIVER *stopWhenUnlisted;
static int raceStops, raceStopResult;
static VOID raceStop(void);
VOID KeAcquireSpinLock(KSPIN_LOCK *spin, PKIRQL irql)
{
    if (stopWhenUnlisted && spin == initializedSpin && !*spin) {
        struct SYS_DRIVER *r;
        for (r = sysDrivers; r && r != stopWhenUnlisted; r = r->Next) ;
        if (!r) {
            stopWhenUnlisted = NULL;
            raceStop();
        }
    }
#ifndef WK6SYS_NATIVE_DIAG_TEST
    assert(spin == initializedSpin);
#endif
    assert(!*spin && !inShutdown);
    *spin = 1;
    *irql = currentIrql;
    irqlChanges += currentIrql != DISPATCH_LEVEL;
    currentIrql = DISPATCH_LEVEL;
}
VOID KeReleaseSpinLock(KSPIN_LOCK *spin, KIRQL irql)
{
    assert(*spin);
    *spin = 0;
    irqlChanges += currentIrql != irql;
    currentIrql = irql;
}
KIRQL KeGetCurrentIrql(void) { return currentIrql; }
VOID KeRaiseIrql(KIRQL to, PKIRQL old)
{
    assert((!initializedSpin || !*initializedSpin) && to >= currentIrql);
    *old = currentIrql;
    irqlChanges += currentIrql != to;
    currentIrql = to;
}
VOID KeLowerIrql(KIRQL to)
{
    assert((!initializedSpin || !*initializedSpin) && to <= currentIrql);
    irqlChanges += currentIrql != to;
    currentIrql = to;
}
/* The core queues OID drains only from DISPATCH_LEVEL; a test runs the item at PASSIVE_LEVEL. */
static PWORK_QUEUE_ITEM queuedWorkItem;
#ifdef WKN6_ROUTE_9X
/* Route B queues the core's items (OID drain, hang check) on the critical
 * queue and the image's on the delayed queue (record 0115, section 3.7). */
static unsigned criticalWorkItems, imageDelayedItems;
#endif
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
#ifdef WKN6_ROUTE_9X
    assert(!*initializedSpin && (type == DelayedWorkQueue || type == CriticalWorkQueue) && !queuedWorkItem);
    criticalWorkItems += type == CriticalWorkQueue;
    /* a layer work record: the image's (its Done set by sysQueueWork) on the
     * delayed queue, the core's on the critical one */
    if (item->WorkerRoutine == sysItemRun && ((SYS_ITEM *)item->Parameter)->Routine == sysWorkRoutine) {
        const SYS_WORK *record = ((SYS_ITEM *)item->Parameter)->Context;
        assert(type == (record->Done ? DelayedWorkQueue : CriticalWorkQueue));
        imageDelayedItems += record->Done != NULL;
    }
#else
    assert(!*initializedSpin && type == DelayedWorkQueue && !queuedWorkItem);
#endif
    queuedWorkItem = item;
}
VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signaled)
{
    event->Type = type;
    event->Signaled = signaled;
}
static WK6_DRIVER *checkDeferredEntries;
LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait)
{
    (void)increment; (void)wait;
    if (checkDeferredEntries && event == &sysListChanged) {
        CHECK(*initializedSpin && sysDrivers->DeferredWithdraw);
        CHECK(sysDrivers->Vendor.AddDevice == checkDeferredEntries->Original.AddDevice);
        checkDeferredEntries = NULL;
    }
    event->Signaled = 1;
    return 0;
}
/* The lower driver completes the filter request: completion unwinds to the FDO's location first. */
static VOID completeFilter(PIRP irp)
{
    irp->IoStatus.Status = busFilterStatus;
    irp->IoStatus.Information = NT_SUCCESS(busFilterStatus) ? 1 : 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}
static PVOID deregisterOnListWait;
static int reopenOnListWait;
static WK6_DRIVER *rundownHeld;          /* a vendor callback holding the core driver through the deregistration */
static WK6_DRIVER *normalRundownHeld;
static WK6_DRIVER *stagedWaitDriver;
static unsigned rundownWaits;        /* the vendor's deregistration, finishing while an unload waits for it */
static void sysDeregisterMiniportDriverForward(PVOID handle);
static void (*waitHook)(PVOID event);  /* another processor's work, done while this one waits */
NTSTATUS KeWaitForSingleObject(PVOID event, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    if (waitHook) waitHook(event);
    if (rundownHeld && event == &rundownHeld->Changed) {
        /* The core runs the driver down after the route's withdrawal: the vendor's unload entry is staged, not
         * yet an orphan an unload could run, while a callback still holds the driver. */
        WK6_DRIVER *held = rundownHeld;
        rundownHeld = NULL;
        CHECK(!sysDrivers && sysStagedObject == &object && !sysOrphanObject && sysKeepImages);
        --held->Refs;
        KeSetEvent(&held->Changed, IO_NO_INCREMENT, FALSE);
        ++rundownWaits;
    }
    if (normalRundownHeld && event == &normalRundownHeld->Changed) {
        WK6_DRIVER *held = normalRundownHeld;
        CHECK(!sysDrivers && drivers == held && held->Refs == 1 && !sysKeepImages);
        normalRundownHeld = NULL;
        --held->Refs;
        KeSetEvent(&held->Changed, IO_NO_INCREMENT, FALSE);
    }
    if (stagedWaitDriver && event == &sysListChanged) {
        WK6_DRIVER *held = stagedWaitDriver;
        CHECK(!sysDrivers && sysStagedObject == &object && !sysOrphanObject && !((PKEVENT)event)->Signaled);
        stagedWaitDriver = NULL;
        sysReleaseDriver(held);
    }
    if (deregisterOnListWait && event == &sysListChanged) {
        PVOID handle = deregisterOnListWait;
        deregisterOnListWait = NULL;
        CHECK(sysKeepImages && sysDrivers && sysDrivers->Closing);
        sysDrivers->Closing = 0;            /* the in-flight call, replayed here from its start */
        failControlDelete = reopenOnListWait;
        sysDeregisterMiniportDriverForward(handle);
        if (reopenOnListWait) CHECK(sysDrivers && !sysDrivers->Closing && !sysDrivers->DeferredWithdraw);
        failControlDelete = 0;
    }
    (void)reason; (void)mode; (void)alertable; (void)timeout;
    CHECK(currentIrql == PASSIVE_LEVEL);
    if (deferredFilter && event == (deferredFilter->Current + 1)->Context) {
        PIRP irp = deferredFilter;
        CHECK(!((PKEVENT)event)->Signaled);  /* the route waits before the lower answer */
        deferredFilter = NULL;
        completeFilter(irp);
    }
    if (pendingRouteCall && event == &pendingRouteCall->Changed) {
        SYS_DRIVER *s = pendingRouteCall;
        CHECK(s->Closing && s->Calls == 1 && currentIrql == PASSIVE_LEVEL);
        pendingRouteCall = NULL;
        ++routeWaits;
        sysDropCall(s);
    }
    if (removeDuringUnloadDrain && event == &removeDuringUnloadDrain->Changed) {
        SYS_DRIVER *s = removeDuringUnloadDrain;
        CHECK(s->SystemUnloading && !s->UnloadPending && s->Calls == 1 && currentIrql == PASSIVE_LEVEL);
        removeDuringUnloadDrain = NULL;
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        sysDropCall(s);
    }
    if (pendingControlCall && event == &pendingControlCall->Changed) {
        SYS_CONTROL *control = pendingControlCall;
        KIRQL irql;
        CHECK(control->Removing && control->Calls == 1);
        CHECK(NdisGetDeviceReservedExtension(control->Object) != NULL);
        CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], control->Object,
            IRP_MJ_DEVICE_CONTROL, 0) == STATUS_INVALID_DEVICE_REQUEST);
        pendingControlCall = NULL;
        ++controlWaits;
        Wk6Lock(&irql);
        --control->Calls;
        KeSetEvent(&control->Changed, IO_NO_INCREMENT, FALSE);
        Wk6Unlock(irql);
    }
    if (haltTimer && event == &((WK6_ADAPTER *)adapterHandle)->Changed)
        finishHaltCallbacks(adapterHandle);
    CHECK(((PKEVENT)event)->Signaled);
    if (((PKEVENT)event)->Type == -1) ((PKEVENT)event)->Signaled = 0;
    return STATUS_SUCCESS;
}
VOID KeInitializeMutex(KMUTEX *mutex, ULONG level)
{ (void)level; mutex->Signaled = 1; mutex->Type = -1; }
LONG KeReleaseMutex(KMUTEX *mutex, BOOLEAN wait)
{
    CHECK(!wait && !mutex->Signaled);
    mutex->Signaled = 1;
    if (checkControlPublication && mutex == &sysDrivers->ControlMutex) {
        checkControlPublication = 0;
        CHECK(sysControls && !NdisGetDeviceReservedExtension(&controlDevice));
        CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], &controlDevice,
            IRP_MJ_DEVICE_CONTROL, 0) == STATUS_INVALID_DEVICE_REQUEST);
    }
    return 0;
}
LONG InterlockedIncrement(volatile LONG *value) { return ++*value; }
LONG InterlockedDecrement(volatile LONG *value) { return --*value; }
LONG InterlockedExchange(volatile LONG *dst, LONG value)
{
    LONG old = *dst;
    *dst = value;
    return old;
}

static int failListHelperMdl;

PMDL IoAllocateMdl(PVOID address, ULONG bytes, BOOLEAN secondary, BOOLEAN charge, PIRP irp)
{
    PMDL mdl;
    assert(!*initializedSpin && currentIrql <= DISPATCH_LEVEL);
    if (failListHelperMdl) {
        failListHelperMdl = 0;
        return NULL;
    }
    mdl = ExAllocatePoolWithTag(NonPagedPool, sizeof(*mdl), 0);
    (void)secondary; (void)charge; (void)irp;
    memset(mdl, 0, sizeof(*mdl));
    mdl->StartVa = address;
    mdl->ByteCount = bytes;
    return mdl;
}
VOID MmBuildMdlForNonPagedPool(PMDL mdl)
{
    assert(!*initializedSpin && currentIrql <= DISPATCH_LEVEL);
    mdl->MappedSystemVa = MmGetMdlVirtualAddress(mdl);
    mdl->MdlFlags = (CSHORT)(mdl->MdlFlags | MDL_SOURCE_IS_NONPAGED_POOL);
}
VOID IoFreeMdl(PMDL mdl) { ExFreePool(mdl); }
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID address, ULONG bytes)
{
    CHECK((PUCHAR)address >= (PUCHAR)source->StartVa && bytes <= source->ByteCount);
    target->MappedSystemVa = address;
    target->MdlFlags = (CSHORT)(target->MdlFlags | (source->MdlFlags & (MDL_SOURCE_IS_NONPAGED_POOL | MDL_MAPPED_TO_SYSTEM_VA)));
}
ULONGLONG KeQueryInterruptTime(void) { return ticks; }
VOID KeQuerySystemTime(PLARGE_INTEGER time) { time->QuadPart = 2000000; }

/* closeDuringAllocation: a withdrawal begins between the owner reference and publication. */
VOID KeInitializeTimer(PKTIMER timer)
{
    memset(timer, 0, sizeof(*timer));
    if (closeDuringAllocation) drivers->Closing = TRUE;
}
VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context)
{
    dpc->DeferredRoutine = routine;
    dpc->DeferredContext = context;
}
BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc)
{
    CHECK(!*initializedSpin && due.QuadPart < 0 && !armedTimer);
    armedTimer = timer;
    timer->Dpc = dpc;
    return FALSE;
}
static LONG armedPeriod;
static PKDPC queuedTimerDpc;             /* a timer DPC the kernel has queued, not yet run */
static BOOLEAN timerDpcLeaving;          /* another processor is dequeuing it */
static unsigned removeQueueCalls;
/* As on 2000, XP and 2003: TRUE when the DPC was seen queued before the lock
 * was taken, also when another processor dequeued it meanwhile and runs it. */
BOOLEAN KeRemoveQueueDpc(PKDPC dpc)
{
    ++removeQueueCalls;
    if (dpc != queuedTimerDpc) return FALSE;
    if (!timerDpcLeaving) queuedTimerDpc = NULL;
    return TRUE;
}
static unsigned delays;
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    CHECK(mode == KernelMode && !alertable && interval && interval->QuadPart < 0);
    ++delays;
    if (sysTimerCallbacks) InterlockedDecrement(SYS_INTERLOCKED_TARGET(sysTimerCallbacks));
    return STATUS_SUCCESS;
}
BOOLEAN KeSetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    armedPeriod = period;
    return KeSetTimer(timer, due, dpc);
}
BOOLEAN KeCancelTimer(PKTIMER timer)
{
    CHECK(!*initializedSpin);
    if (armedTimer != timer) return FALSE;
    armedTimer = NULL;
    return TRUE;
}
struct SYS_TEST_WORK {
    PDEVICE_OBJECT Device;
    PIO_WORKITEM_ROUTINE Routine;
    PVOID Context;
};
static PIO_WORKITEM queuedWork;
PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT device)
{
    PIO_WORKITEM work;
    if (failWorkItem) {
        failWorkItem = 0;
        return NULL;
    }
    work = ExAllocatePoolWithTag(NonPagedPool, sizeof(*work), 0);
    work->Device = device;
    if (closeDuringAllocation) drivers->Closing = TRUE;
    return work;
}
VOID IoQueueWorkItem(PIO_WORKITEM work, PIO_WORKITEM_ROUTINE routine, int queue, PVOID context)
{
    CHECK(!*initializedSpin && queue == DelayedWorkQueue && !queuedWork);
    queuedWork = work;
    work->Routine = routine;
    work->Context = context;
}
static unsigned ioWorkFrees;
VOID IoFreeWorkItem(PIO_WORKITEM work) { ++ioWorkFrees; ExFreePool(work); }

VOID RtlInitUnicodeString(PUNICODE_STRING string, PCWSTR text)
{
    unsigned length = 0;
    while (text[length]) ++length;
    string->Length = (USHORT)(length * sizeof(WCHAR));
    string->MaximumLength = string->Length + sizeof(WCHAR);
    string->Buffer = (PWSTR)text;
}
/* The adapter's driver key, with one subkey "Sub", for the configuration
 * served after Initialize: a few values by name. */
static int driverKey, subKey, failDriverKey;
static unsigned keyOpens, keyCloses;
typedef struct { WCHAR Name[24]; HANDLE Key; ULONG Type, Size; UCHAR Data[64]; } TEST_VALUE;
static TEST_VALUE testValues[16];
static unsigned testValueCount;
#ifdef WKN6_ROUTE_9X
static int failNativeTtlBinary;
static unsigned nativeBinaryReads, nativeNumericReads;
#endif
static int sameName(const UNICODE_STRING * name, const WCHAR *text)
{
    unsigned length = 0;
    while (text[length]) ++length;
    return name->Length == length * sizeof(WCHAR) && !memcmp(name->Buffer, text, name->Length);
}
static TEST_VALUE *findValue(HANDLE key, const UNICODE_STRING * name)
{
    unsigned i;
    for (i = 0; i < testValueCount; ++i)
        if (testValues[i].Key == key && sameName(name, testValues[i].Name)) return &testValues[i];
    return NULL;
}
static VOID putValue(HANDLE key, const WCHAR *name, ULONG type, const VOID *data, ULONG size)
{
    UNICODE_STRING text;
    TEST_VALUE *v;
    RtlInitUnicodeString(&text, name);
    v = findValue(key, &text);
    if (!v) {
        CHECK(testValueCount < sizeof(testValues) / sizeof(testValues[0]) && text.Length < sizeof(v->Name));
        v = &testValues[testValueCount++];
        memset(v, 0, sizeof(*v));
        memcpy(v->Name, name, text.Length);
        v->Key = key;
    }
    CHECK(size <= sizeof(v->Data));
    v->Type = type;
    v->Size = size;
    memcpy(v->Data, data, size);
}
/* IoOpenDeviceRegistryKey gives rawKey; the route reopens its object as a
 * kernel handle, driverKey. */
static int rawKey, keyObject;
static unsigned rawOpens, rawCloses, keyObjectRefs;
NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT device, ULONG which, ACCESS_MASK access, PHANDLE key)
{
    CHECK(currentIrql == PASSIVE_LEVEL && device == &pdo && which == PLUGPLAY_REGKEY_DRIVER);
    CHECK(access == (KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS));
    if (failDriverKey) return STATUS_OBJECT_NAME_NOT_FOUND;
#ifdef WKN6_ROUTE_9X
    /* The 98 family: NTKERN's key handle is kept as it is (record 0119). */
    ++keyOpens;
    *key = &driverKey;
#else
    ++rawOpens;
    *key = &rawKey;
#endif
    return STATUS_SUCCESS;
}
NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode,
    PVOID *object, PVOID information)
{
    CHECK(handle == &rawKey && access == (KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS));
    CHECK(!type && mode == KernelMode && !information);
    ++keyObjectRefs;
    *object = &keyObject;
    return STATUS_SUCCESS;
}
NTSTATUS ObOpenObjectByPointer(PVOID object, ULONG attributes, PVOID access, ACCESS_MASK desired, PVOID type,
    KPROCESSOR_MODE mode, PHANDLE handle)
{
    CHECK(object == &keyObject && attributes == OBJ_KERNEL_HANDLE && !access && !type && mode == KernelMode);
    CHECK(desired == (KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS));
    ++keyOpens;
    *handle = &driverKey;
    return STATUS_SUCCESS;
}
NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID data, ULONG size)
{
    WCHAR text[16];
    CHECK(currentIrql == PASSIVE_LEVEL && (key == &driverKey || key == &subKey) && !index);
    CHECK(name->Length < sizeof(text));
    memcpy(text, name->Buffer, name->Length);
    text[name->Length / sizeof(WCHAR)] = 0;
    putValue(key, text, type, data, size);
    return STATUS_SUCCESS;
}
NTSTATUS ZwEnumerateKey(HANDLE key, ULONG index, KEY_INFORMATION_CLASS type, PVOID result, ULONG size,
    PULONG returned)
{
    static const WCHAR name[] = L"Sub";
    PKEY_BASIC_INFORMATION info = result;
    ULONG needed = offsetof(KEY_BASIC_INFORMATION, Name) + sizeof(name) - sizeof(WCHAR);
    CHECK(currentIrql == PASSIVE_LEVEL && key == &driverKey && type == KeyBasicInformation);
    if (index) return STATUS_OBJECT_NAME_NOT_FOUND;
    *returned = needed;
    if (size < needed) return STATUS_BUFFER_TOO_SMALL;
    info->NameLength = sizeof(name) - sizeof(WCHAR);
    memcpy(info->Name, name, info->NameLength);
    return STATUS_SUCCESS;
}
NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    static const WCHAR expected[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    if (attributes->RootDirectory) {
        CHECK(currentIrql == PASSIVE_LEVEL && attributes->RootDirectory == &driverKey);
        CHECK(access == (KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_ENUMERATE_SUB_KEYS));
        CHECK(attributes->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
        if (!sameName(attributes->ObjectName, L"Sub")) return STATUS_OBJECT_NAME_NOT_FOUND;
        ++keyOpens;
        *key = &subKey;
        return STATUS_SUCCESS;
    }
    CHECK(currentIrql == PASSIVE_LEVEL && access == KEY_QUERY_VALUE);
    CHECK(attributes->ObjectName->Length + sizeof(WCHAR) == sizeof(expected) &&
        !memcmp(attributes->ObjectName->Buffer, expected, sizeof(expected)));
    if (failSetupKey) return STATUS_OBJECT_NAME_NOT_FOUND;
    *key = &setting;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS type,
    PVOID result, ULONG size, PULONG returned)
{
    static const WCHAR expected[] = L"NdisMaxLevel";
    PKEY_VALUE_PARTIAL_INFORMATION info = result;
    if (key != &setting) {
        TEST_VALUE *v = findValue(key, name);
        ULONG needed;
        CHECK(currentIrql == PASSIVE_LEVEL && (key == &driverKey || key == &subKey));
        CHECK(type == KeyValuePartialInformation);
        if (!v) return STATUS_OBJECT_NAME_NOT_FOUND;
        needed = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + v->Size;
        *returned = needed;
        if (growValue == 1) {
            CHECK(size == sizeof(KEY_VALUE_PARTIAL_INFORMATION) && v->Type == REG_BINARY);
            v->Data[v->Size++] = 0x42;
            growValue = 2;
            return STATUS_BUFFER_TOO_SMALL;
        }
        if (growValue == 2) {
            CHECK(size == needed - 1);
            growValue = 3;
        }
        if (size < offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data)) return STATUS_BUFFER_TOO_SMALL;
        info->Type = v->Type;
        info->DataLength = v->Size;
        if (size < needed) return STATUS_BUFFER_OVERFLOW;
        memcpy(info->Data, v->Data, v->Size);
        return STATUS_SUCCESS;
    }
    CHECK(key == &setting && type == KeyValuePartialInformation &&
        size >= offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting));
    CHECK(!memcmp(name->Buffer, expected, sizeof(expected)));
    if (!withSetting) return STATUS_OBJECT_NAME_NOT_FOUND;
    info->Type = settingType;
    info->DataLength = settingBytes;
    memcpy(info->Data, &setting, settingBytes);
    *returned = offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + settingBytes;
    return STATUS_SUCCESS;
}
NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &setting || key == &driverKey || key == &subKey || key == &rawKey);
    if (key == &rawKey) ++rawCloses;
    else if (key != &setting) ++keyCloses;
    return STATUS_SUCCESS;
}

PDEVICE_OBJECT IoGetAttachedDeviceReference(PDEVICE_OBJECT device)
{
    while (device->AttachedDevice) device = device->AttachedDevice;
    return device;
}
static VOID freeDevice(PDEVICE_OBJECT device);
LONG ObfReferenceObject(PVOID reference)
{
    if (reference == &object) return ++driverReferences;
    return ++((PDEVICE_OBJECT)reference)->References;
}
LONG ObfDereferenceObject(PVOID reference)
{
    if (reference == &keyObject) {
        CHECK(keyObjectRefs);
        return (LONG)--keyObjectRefs;
    }
    if (reference == &object) {
        CHECK(driverReferences);
        return --driverReferences;
    }
    if (((PDEVICE_OBJECT)reference)->References) {
        PDEVICE_OBJECT device = reference;
        LONG left = --device->References;
        if (!left && device->Deleted) freeDevice(device);
        return left;
    }
    CHECK(reference == &pdo || reference == &fdo || reference == &lowerFilter ||
        ((PDEVICE_OBJECT)reference)->DriverObject == &object);
    if (enumeratedReferences && ((PDEVICE_OBJECT)reference)->DriverObject == &object &&
            reference != &fdo) --enumeratedReferences;
    return 0;
}
/* Completion runs the routine a caller set on the completing location (route C's start watch). */
/* Completion unwinds location by location, calling the routine each caller set on the location below
 * it, until a routine keeps the IRP (STATUS_MORE_PROCESSING_REQUIRED) or the top is passed. */
VOID IofCompleteRequest(PIRP irp, CCHAR boost)
{
    (void)boost;
    while (irp->CurrentLocation <= irp->StackCount) {
        PIO_STACK_LOCATION done = irp->Current;
        PIO_COMPLETION_ROUTINE routine = done->CompletionRoutine;
        irp->PendingReturned = (BOOLEAN)irp->MarkedPending;
        irp->MarkedPending = 0;
        ++irp->Current;
        ++irp->CurrentLocation;
        if (routine && routine(irp->CurrentLocation <= irp->StackCount ? irp->Current->DeviceObject : NULL,
                irp, done->Context) == STATUS_MORE_PROCESSING_REQUIRED) return;
    }
}
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name, ULONG type,
    ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    /* As on Windows: the extension follows the device object, the object extension follows it. */
    PDEVICE_OBJECT d = ExAllocatePoolWithTag(NonPagedPool, sizeof(*d) + extension + 16, 0);
    CHECK(!name && !exclusive);
    memset(d, 0, sizeof(*d) + extension + 16);
    d->DriverObject = driver;
    d->DeviceExtension = extension ? (PVOID)(d + 1) : NULL;
    d->DeviceObjectExtension = (PUCHAR)(d + 1) + extension;
    d->NextDevice = driver->DeviceObject;
    driver->DeviceObject = d;
    d->DeviceType = type;
    d->Characteristics = characteristics;
    d->Flags = DO_DEVICE_INITIALIZING;
    d->StackSize = 1;
    ++filterDevices;
    *device = d;
    return STATUS_SUCCESS;
}
/* Windows XP and later: the driver's device list, each device referenced; Windows 2000 (the 5.0
 * route's builds) has no such call, and the route reads the list itself. */
static NTSTATUS NTAPI enumerateDevices(PDRIVER_OBJECT driver, PDEVICE_OBJECT *list, ULONG bytes, PULONG count)
{
    PDEVICE_OBJECT device;
    ULONG n = 0;
    ++enumerations;
    for (device = driver->DeviceObject; device; device = device->NextDevice) ++n;
    *count = n;
    if (bytes < n * sizeof(*list)) return STATUS_BUFFER_TOO_SMALL;
    for (device = driver->DeviceObject, n = 0; device; device = device->NextDevice) {
        list[n++] = device;
        ++enumeratedReferences;
    }
    return STATUS_SUCCESS;
}
/* Record 0119, processor-counts amendment */
#ifndef WKN6_ROUTE_9X
static unsigned exCountsLookups, incrementLookups;
static int haveExCounts, haveCountsIncrement;

static VOID WK6_API fakeExCounts(PULONG idle, PULONG total, PULONG index)
{
    CHECK(idle && total && index);
    *idle = 16;
    *total = 33;
    *index = 1;
}

static ULONG NTAPI fakeCountsIncrement(VOID) { return 100000; }
#endif

#ifndef WKN6_ROUTE_9X
/* Route C's answers for the retail NDIS.SYS forwarders (sysForwards). */
static char kernelForwardMarks[6];
static const WCHAR *const kernelForwardNames[] = {
    L"RtlCompareString", L"RtlCompareUnicodeString", L"RtlEqualUnicodeString",
    L"RtlInitAnsiString", L"RtlInitUnicodeString", L"ExInterlockedAddLargeInteger"
};
static unsigned kernelForwardLookups;
static unsigned stallCalls;
static ULONG stalledFor;

VOID KeStallExecutionProcessor(ULONG microseconds)
{
    ++stallCalls;
    stalledFor = microseconds;
}

static PVOID kernelForward(PUNICODE_STRING name)
{
    unsigned i, n;
    for (i = 0; i < sizeof(kernelForwardNames) / sizeof(kernelForwardNames[0]); ++i) {
        for (n = 0; kernelForwardNames[i][n]; ++n) ;
        if (name->Length == n * sizeof(WCHAR) && !memcmp(name->Buffer, kernelForwardNames[i], name->Length)) {
            CHECK(currentIrql == PASSIVE_LEVEL);
            ++kernelForwardLookups;
            return &kernelForwardMarks[i];
        }
    }
    return NULL;
}
#endif

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name)
{
    static const WCHAR expected[] = L"IoEnumerateDeviceObjectList";
    /* Record 0119, processor-counts amendment */
#ifndef WKN6_ROUTE_9X
    static const WCHAR exCountsName[] = L"ExGetCurrentProcessorCounts";
    static const WCHAR incrementName[] = L"KeQueryTimeIncrement";
    if (name->Length == sizeof(exCountsName) - sizeof(WCHAR) &&
        !memcmp(name->Buffer, exCountsName, name->Length)) {
        CHECK(currentIrql == PASSIVE_LEVEL);
        ++exCountsLookups;
        return haveExCounts ? (PVOID)fakeExCounts : NULL;
    }
    if (name->Length == sizeof(incrementName) - sizeof(WCHAR) &&
        !memcmp(name->Buffer, incrementName, name->Length)) {
        CHECK(currentIrql == PASSIVE_LEVEL);
        ++incrementLookups;
        return haveCountsIncrement ? (PVOID)fakeCountsIncrement : NULL;
    }
#endif
#ifndef WKN6_ROUTE_9X
    {
        PVOID forward = kernelForward(name);
        if (forward) return forward;
    }
#endif
    CHECK(name->Length == sizeof(expected) - sizeof(WCHAR) && !memcmp(name->Buffer, expected, name->Length));
#ifdef WKN6_NDIS50
    (void)enumerateDevices;
    return NULL;
#else
    return (PVOID)enumerateDevices;
#endif
}
static VOID freeDevice(PDEVICE_OBJECT device)
{
    PDEVICE_OBJECT *link;
    for (link = &device->DriverObject->DeviceObject; *link != device; link = &(*link)->NextDevice) ;
    *link = device->NextDevice;
    --filterDevices;
    ExFreePool(device);
}
/* A device deleted while one is still attached above it goes when that one detaches, as on Windows;
 * one a late requester still holds (opened) stays, on the driver's list, until that goes. */
VOID IoDeleteDevice(PDEVICE_OBJECT device)
{
    CHECK(filterDevices && !device->Deleted);
    device->Deleted = 1;
    if (device->References || device->AttachedDevice || device == heldDevice) return;
    freeDevice(device);
}
static NTSTATUS callDispatch(PDRIVER_DISPATCH, PDEVICE_OBJECT, unsigned, unsigned);
static SYS_FILTER *watchOf(void)
{
    return sysDrivers && sysDrivers->Adapters ? sysDrivers->Adapters->Watch : NULL;
}
static ULONG filterState(PDEVICE_OBJECT device)
{
    SYS_FILTER *f = sysFilterOf(device);
    return f ? f->State : 0;
}
PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target)
{
    PDEVICE_OBJECT top = IoGetAttachedDeviceReference(target);
    int watch = source->DriverObject == &object && source != &fdo;
    if (watch) {
        /* The route's watch: identified, and attaching, before it can be reached in the stack. */
        CHECK(filterState(source) == SYS_FILTER_ATTACHING);
        ++watchAttaches;
        if (raceAttach) {
            /* Another device lands on the stack first: the watch would attach above it. */
            raceAttach = 0;
            top->AttachedDevice = &upperFilter;
            upperFilter.StackSize = (CCHAR)(top->StackSize + 1);
            top = &upperFilter;
        }
    }
    top->AttachedDevice = source;
    source->StackSize = (CCHAR)(top->StackSize + 1);
    if (watch && irpDuringAttach) {
        /* A request reaching the watch before the attachment returns is refused, and nothing goes down;
         * a power query still starts the next power IRP. */
        unsigned others = nativeOtherIrps, natives = nativePowerIrps, starts = powerStarts;
        irpDuringAttach = 0;
        CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], source, IRP_MJ_DEVICE_CONTROL, 0) ==
            STATUS_DEVICE_NOT_READY);
        CHECK(callDispatch(object.MajorFunction[IRP_MJ_POWER], source, IRP_MJ_POWER, IRP_MN_QUERY_POWER) ==
            STATUS_DEVICE_NOT_READY);
        CHECK(nativeOtherIrps == others && nativePowerIrps == natives && powerStarts == starts + 1);
        attachRefusals += 2;
    }
    return top;
}
VOID IoDetachDevice(PDEVICE_OBJECT lower)
{
    CHECK(lower->AttachedDevice);
    lower->AttachedDevice = NULL;
    if (lower->Deleted && lower->DriverObject == &object && lower != &fdo && lower != heldDevice)
        freeDevice(lower);
}
/* Counts the next-power-IRP starts; a device query or set must start the next one only on completion. */
VOID PoStartNextPowerIrp(PIRP irp) { (void)irp; ++powerStarts; }
VOID IoInitializeRemoveLock(PIO_REMOVE_LOCK lock, ULONG tag, ULONG minutes, ULONG highWater)
{
    (void)tag; (void)minutes; (void)highWater;
    lock->Count = 1;
    lock->Removed = FALSE;
}
NTSTATUS IoAcquireRemoveLock(PIO_REMOVE_LOCK lock, PVOID tag)
{
    (void)tag;
    ++removeLockOps;
    if (lock->Removed) return STATUS_DELETE_PENDING;
    ++lock->Count;
    return STATUS_SUCCESS;
}
VOID IoReleaseRemoveLock(PIO_REMOVE_LOCK lock, PVOID tag)
{
    (void)tag;
    CHECK(lock->Count > 1 || (lock->Removed && lock->Count > 0));
    --lock->Count;
}
static VOID completeHeldPower(void);
/* Release-and-wait: closes the lock and drops the caller's and the initial count; a request still holding it
 * (a held power IRP) is completed first, as the wait would let it. */
VOID IoReleaseRemoveLockAndWait(PIO_REMOVE_LOCK lock, PVOID tag)
{
    (void)tag;
    lock->Removed = TRUE;
    lock->Count -= 2;
    if (lock->Count && heldPower) completeHeldPower();
    CHECK(lock->Count == 0);
}
NTSTATUS PoCallDriver(PDEVICE_OBJECT device, PIRP irp) { return IofCallDriver(device, irp); }
/* IoCallDriver: one location down (no location left is bugcheck 0x35), then the device's dispatch.
 * The PDO answers the filter and start requests a stack sends down. */
NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp)
{
    unsigned major, minor;
    CHECK(irp->CurrentLocation > 1);     /* NO_MORE_IRP_STACK_LOCATIONS otherwise */
    --irp->Current;
    --irp->CurrentLocation;
    irp->Current->DeviceObject = device;
    major = irp->Current->MajorFunction;
    minor = irp->Current->MinorFunction;
    if (device != &pdo) return device->DriverObject->MajorFunction[major](device, irp);
    CHECK(major == IRP_MJ_PNP);
    if (minor == IRP_MN_START_DEVICE) {
        irp->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    CHECK(minor == IRP_MN_FILTER_RESOURCE_REQUIREMENTS);
    ++busFilterCalls;
    if (busPending) {
        deferredFilter = irp;
        IoMarkIrpPending(irp);
        return STATUS_PENDING;
    }
    completeFilter(irp);
    return busFilterStatus;
}
static NTSTATUS lowerFilterDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &lowerFilter);
    IoCopyCurrentIrpStackLocationToNext(irp);
    return IoCallDriver(&pdo, irp);
}
static NTSTATUS upperFilterDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    unsigned major = irp->Current->MajorFunction, minor = irp->Current->MinorFunction;
    NTSTATUS status;
    CHECK(device == &upperFilter && upperLower);
    IoSkipCurrentIrpStackLocation(irp);
    status = IoCallDriver(upperLower, irp);
    if (major == IRP_MJ_PNP && minor == IRP_MN_REMOVE_DEVICE) {
        IoDetachDevice(upperLower);
        upperLower = NULL;
    }
    return status;
}
static IRP powerIrp;
static NTSTATUS sendPowerMinor(unsigned minor, POWER_STATE_TYPE type);
static NTSTATUS sendPower(POWER_STATE_TYPE type) { return sendPowerMinor(IRP_MN_SET_POWER, type); }
static NTSTATUS sendPowerMinor(unsigned minor, POWER_STATE_TYPE type)
{
    PDEVICE_OBJECT top = IoGetAttachedDeviceReference(&fdo);
    memset(&powerIrp, 0, sizeof(powerIrp));
    powerIrp.StackCount = powerIrp.CurrentLocation = top->StackSize;
    powerIrp.Current = &powerIrp.Stack[powerIrp.StackCount - 1];
    powerIrp.Current->MajorFunction = IRP_MJ_POWER;
    powerIrp.Current->MinorFunction = (UCHAR)minor;
    powerIrp.Current->Parameters.Power.Type = type;
    powerIrp.Current->DeviceObject = top;
    return top->DriverObject->MajorFunction[IRP_MJ_POWER](top, &powerIrp);
}
static VOID completeHeldPower(void)
{
    PIRP irp = heldPower;
    heldPower = NULL;
    holdPower = 0;
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}
PVOID IoAllocateErrorLogEntry(PVOID owner, UCHAR bytes) { (void)owner; (void)bytes; return NULL; }
VOID IoWriteErrorLogEntry(PVOID entry) { (void)entry; assert(0); }

static NTSTATUS vendorDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    (void)irp;
    CHECK(device == &vendorDevice);
    ++vendorIrps;
    return STATUS_SUCCESS;
}
static NTSTATUS vendorAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    CHECK(driver == &object && device == &pdo);
    ++vendorAddCalls;
    return failVendorAdd ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
static VOID vendorUnload(PDRIVER_OBJECT driver)
{
    CHECK(driver == &object);
    if (controlAtUnload) {
        CHECK(upperUnloads == 1 && nativeUnloads == 0);
        CHECK(NdisGetDeviceReservedExtension(&controlDevice) != NULL);
        sysDeregisterDeviceEx(controlAtUnload);
        sysDeregisterDeviceEx(controlAtUnload);
        controlAtUnload = NULL;
    }
    ++vendorUnloads;
}
static NTSTATUS lateDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(++lateDispatchCalls <= 4);
    return savedDispatch(device, irp);
}

static NTSTATUS lateAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    CHECK(++lateAddCalls == 1);
    return savedAddDevice(driver, device);
}

static VOID lateUnload(PDRIVER_OBJECT driver)
{
    CHECK(++lateUnloadCalls == 1);
    savedUnload(driver);
    vendorUnload(driver);
}

static VOID haltNative(void)
{
    native.HaltHandler(nativeContext);
    nativeContext = NULL;
#ifdef WKN6_NDIS50
    CHECK(!nativeShutdown && !shutdownContext);
#endif
}

static ULONG initializeNative(void)
{
    unsigned media = WKN6_MEDIUM_802_3, selected = 99;
    ULONG error;
    ULONG status;
    nativeInitializing = 1;
    status = native.InitializeHandler(&error, &selected, &media, 1, &lowerAdapter, &configuration);
    nativeInitializing = 0;
    if (status == WKN6_STATUS_SUCCESS) CHECK(!error && !selected && nativeContext);
    return status;
}

static NTSTATUS nativeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    if (irp->Current->MajorFunction == IRP_MJ_POWER) {
        CHECK(device == &fdo && irp->Current->DeviceObject == &fdo);
        ++nativePowerIrps;
        if (holdPower) {
            heldPower = irp;
            IoMarkIrpPending(irp);
            return STATUS_PENDING;
        }
        irp->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    if (irp->Current->MajorFunction != IRP_MJ_PNP) {
        CHECK(device == &fdo && irp->Current->DeviceObject == &fdo);
        ++nativeOtherIrps;
        return STATUS_SUCCESS;
    }
    ++nativeIrps;
    CHECK(device == &fdo && irp->Current->MajorFunction == IRP_MJ_PNP);
    if (irp->Current->MinorFunction == IRP_MN_START_DEVICE) {
        if (pendingStart) {                  /* the test completes it later */
            heldStart = irp;
            IoMarkIrpPending(irp);
            return STATUS_PENDING;
        }
        /* The native NDIS sends the start down with its own completion routine, then initializes and
         * completes it upward through the route's filter. */
        IoCopyCurrentIrpStackLocationToNext(irp);
        IoSetCompletionRoutine(irp, nativeBelowDone, NULL, TRUE, TRUE, TRUE);
        CHECK(IoCallDriver(&lowerFilter, irp) == STATUS_SUCCESS && irp->Current->DeviceObject == &fdo);
        CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
        irp->IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(irp, IO_NO_INCREMENT);
    } else if (irp->Current->MinorFunction == IRP_MN_STOP_DEVICE ||
        irp->Current->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        if (irp->Current->MinorFunction == IRP_MN_STOP_DEVICE) {
            if (failStop) return STATUS_UNSUCCESSFUL;
            if (pendingStop) return STATUS_PENDING;
        }
        if (nativeContext) haltNative();
        if (irp->Current->MinorFunction == IRP_MN_REMOVE_DEVICE) lowerFilter.AttachedDevice = NULL;
    }
    return STATUS_SUCCESS;
}
static NTSTATUS nativeAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    CHECK(driver == &object && device == &pdo);
    ++nativeAddCalls;
    if (failNativeAdd) return STATUS_UNSUCCESSFUL;
    CHECK(IoAttachDeviceToDeviceStack(&fdo, &pdo) == &lowerFilter && fdo.StackSize == 3);
    return STATUS_SUCCESS;
}
static VOID nativeUnload(PDRIVER_OBJECT driver)
{
    CHECK(driver == &object && !sysDrivers->Registered);
    if (haltOnNativeUnload) {
        SYS_DRIVER *s = sysDrivers;
        unsigned selected, media = WKN6_MEDIUM_802_3;
        ULONG error;
        CHECK(s->Closing && !s->NativeStopped && s->Calls == 0);
        CHECK(native.InitializeHandler(&error, &selected, &media, 1, &lowerAdapter, &configuration) ==
            WKN6_STATUS_FAILURE);
#ifdef WKN6_NDIS50
        CHECK(surpriseCalls == 1);         /* the earlier surprise of this run (record 0118) */
#else
        {
            /* The route closes but the native teardown is live: the surprise reaches the core. */
            unsigned surprises = surpriseCalls;
            CHECK(surprises == 1);         /* the earlier surprise of this run */
            native.PnPEventNotifyHandler(nativeContext, NdisDevicePnPEventSurpriseRemoved, NULL, 0);
            CHECK(surpriseCalls == 2);
        }
#endif
        haltNative();
        lowerFilter.AttachedDevice = NULL;
        CHECK(s->Calls == 0);
    }
    CHECK(!nativeContext && !lowerFilter.AttachedDevice);
    ++nativeUnloads;
}
VOID NdisMInitializeWrapper(PVOID *out, PVOID driver, PVOID path, PVOID reserved)
{
    CHECK(driver == &object && path == &registryPath && !reserved);
    *out = failWrapper ? NULL : &wrapper;
}
#ifdef WKN6_ROUTE_9X
static void seNativeRegistration(const NDIS_MINIPORT_CHARACTERISTICS *);
#endif
NDIS_STATUS NdisMRegisterMiniport(PVOID handle, NDIS_MINIPORT_CHARACTERISTICS *c, unsigned bytes)
{
    unsigned i;
    CHECK(handle == &wrapper && bytes == sizeof(native));
#ifdef WKN6_NDIS50
    CHECK(bytes == offsetof(WKN_CHARS, CancelSendPacketsHandler));
    CHECK(c->MajorNdisVersion == 5 && c->MinorNdisVersion == 0);
    /* The check is needed for the image's handler or for the Wi-Fi face. */
    CHECK(c->InitializeHandler && c->HaltHandler && c->CheckForHangHandler &&
        c->ResetHandler && c->QueryInformationHandler && c->SetInformationHandler &&
        c->ReturnPacketHandler && c->SendPacketsHandler);
    CHECK(!c->SendHandler && !c->CoCreateVcHandler && !c->CoDeleteVcHandler &&
        !c->CoActivateVcHandler && !c->CoDeactivateVcHandler && !c->CoSendPacketsHandler &&
        !c->CoRequestHandler);
#else
    CHECK(c->MajorNdisVersion == 5 && c->MinorNdisVersion == 1);
    CHECK(c->InitializeHandler && c->HaltHandler && c->CheckForHangHandler &&
        c->PnPEventNotifyHandler && c->CancelSendPacketsHandler && c->ResetHandler &&
        c->QueryInformationHandler && c->SetInformationHandler && c->ReturnPacketHandler &&
        c->SendPacketsHandler && c->AdapterShutdownHandler);
#endif
    native = *c;
    ++registerCalls;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = nativeDispatch;
    if (!nativeKeepsEntries) {
        extension.AddDevice = nativeAdd;
        object.DriverUnload = nativeUnload;
    }
#ifdef WKN6_ROUTE_9X
    seNativeRegistration(c);
#endif
    return failRegistration ? WKN6_STATUS_FAILURE : NDIS_STATUS_SUCCESS;
}
VOID NdisTerminateWrapper(PVOID handle, PVOID reserved)
{
    CHECK(handle == &wrapper && !reserved);
    ++terminated;
}
VOID NdisMSetAttributesEx(PVOID handle, PVOID context, unsigned seconds, ULONG flags,
    NDIS_INTERFACE_TYPE type)
{
    ULONG expected = NDIS_ATTRIBUTE_DESERIALIZE;
#ifndef WKN6_NDIS50
    expected |= WK6_LOWER_SURPRISE_OK;
#endif
#ifdef WKN6_NATIVE_WIFI
    /* NDIS_ATTRIBUTE_IGNORE_REQUEST_TIMEOUT in the Windows 2000 DDK ndis.h. */
    if (nativeWifi) expected |= 0x00000002U;
#endif
    CHECK(handle == &lowerAdapter && context == adapterHandle && seconds == 3 &&
        flags == expected && (int)type == 15);
    nativeContext = context;
}
VOID NdisMGetDeviceProperty(PVOID handle, PDEVICE_OBJECT *physical, PDEVICE_OBJECT *functional,
    PDEVICE_OBJECT *next, PCM_RESOURCE_LIST *resources, PCM_RESOURCE_LIST *translated)
{
    CHECK(handle == &lowerAdapter);
    if (physical) *physical = &pdo;
    if (functional) *functional = &fdo;
    if (next) *next = NULL;
    if (resources) *resources = NULL;
    if (translated) *translated = NULL;
}
#ifndef WKN6_ROUTE_9X
static const WCHAR *nativeInstanceName;
static int failInstanceNameAllocation;

NDIS_STATUS NdisMQueryAdapterInstanceName(PUNICODE_STRING name, PVOID handle)
{
    UNICODE_STRING source;

    CHECK(handle == &lowerAdapter && !name->Buffer && !name->Length && !name->MaximumLength);
    if (!nativeInstanceName) return SYS_NDIS_FAILURE;
    if (failInstanceNameAllocation) return (NDIS_STATUS)WKN6_STATUS_RESOURCES;
    RtlInitUnicodeString(&source, nativeInstanceName);
    name->Buffer = malloc(source.MaximumLength);
    CHECK(name->Buffer);
    memcpy(name->Buffer, source.Buffer, source.MaximumLength);
    name->Length = source.Length;
    name->MaximumLength = source.MaximumLength;
    return NDIS_STATUS_SUCCESS;
}
#endif

NDIS_STATUS NdisMRemoveMiniport(PVOID handle) { CHECK(handle == &lowerAdapter); return 0; }
VOID NdisMRegisterAdapterShutdownHandler(PVOID handle, PVOID context, ADAPTER_SHUTDOWN_HANDLER routine)
{
#ifdef WKN6_NDIS50
    CHECK(handle == &lowerAdapter && context == nativeContext && routine && !nativeShutdown);
    nativeShutdown = routine;
    shutdownContext = context;
#else
    (void)handle; (void)context; (void)routine;
    CHECK(0);
#endif
}
VOID NdisMDeregisterAdapterShutdownHandler(PVOID handle)
{
#ifdef WKN6_NDIS50
    CHECK(handle == &lowerAdapter && nativeShutdown && shutdownContext == nativeContext);
    nativeShutdown = NULL;
    shutdownContext = NULL;
#else
    (void)handle;
    CHECK(0);
#endif
}
VOID NdisMIndicateStatus(PVOID handle, NDIS_STATUS status, PVOID data, unsigned bytes)
{ CHECK(handle == &lowerAdapter); (void)status; (void)data; (void)bytes; }
VOID NdisMIndicateStatusComplete(PVOID handle) { CHECK(handle == &lowerAdapter); }
VOID NdisMQueryInformationComplete(PVOID handle, NDIS_STATUS status)
{ CHECK(handle == &lowerAdapter && status == NDIS_STATUS_SUCCESS); ++queryDone; }
/* The native NDIS starts its next request from inside a completion, at
 * DISPATCH_LEVEL (the multicast list after a filter in the XP reading). */
static int nestOnSetDone;
static unsigned nestUsed, nestNeeded, setDoneLow;
static WKN6_U32 nestValue = 39;
static int answerSetAtOnce, abortedSetAllowed;              /* the image answers TEST_OID sets synchronously */
static int imageCompleting;              /* inside the image's NdisMOidRequestComplete call */
VOID NdisMSetInformationComplete(PVOID handle, NDIS_STATUS status)
{
    CHECK(handle == &lowerAdapter &&
        (status == NDIS_STATUS_SUCCESS || (abortedSetAllowed && status == (NDIS_STATUS)WKN6_STATUS_REQUEST_ABORTED)));
    ++setDone;
    if (currentIrql < DISPATCH_LEVEL) ++setDoneLow;
    if (nestOnSetDone) {
        KIRQL old = currentIrql;
        nestOnSetDone = 0;
        currentIrql = DISPATCH_LEVEL;
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &nestValue, sizeof(nestValue),
            &nestUsed, &nestNeeded) == WKN6_STATUS_PENDING);
        currentIrql = old;
    }
}

#undef NdisGetVersion
#ifndef WKN6_NDIS50
ULONG NdisGetVersion(void) { return systemNdis; }
#endif

#undef NdisMResetComplete
VOID NdisMResetComplete(PVOID handle, NDIS_STATUS status, BOOLEAN addressing)
{ CHECK(handle == &lowerAdapter); (void)status; (void)addressing; }

VOID NdisMIndicateReceivePacket(PVOID handle, PNDIS_PACKET *packets, unsigned count)
{
    PMDL mdl;
    CHECK(handle == &lowerAdapter && count == 1 && packets[0]->HeaderSize == 14 &&
        packets[0]->Status == NDIS_STATUS_SUCCESS);
    mdl = packets[0]->Private.Head;
    CHECK(mdl && mdl->ByteCount == sizeof(frame) && !memcmp(mdl->MappedSystemVa, frame, sizeof(frame)));
    ++receiveCalls;
    native.ReturnPacketHandler(nativeContext, packets[0]);
}
VOID NdisMSendComplete(PVOID handle, PNDIS_PACKET packet, NDIS_STATUS status)
{
    CHECK(handle == &lowerAdapter && packet && status == NDIS_STATUS_SUCCESS);
    ++sendDone;
}
#ifdef WKN6_NDIS50
VOID NdisAllocatePacketPool(PNDIS_STATUS status, PVOID *out, unsigned count, unsigned reserved)
{
    CHECK(count == SYS_PACKETS && reserved == 4 * sizeof(PVOID));
#else
VOID NdisAllocatePacketPoolEx(PNDIS_STATUS status, PVOID *out, unsigned count, unsigned overflow, unsigned reserved)
{
    CHECK(count == SYS_PACKETS && !overflow && reserved == 4 * sizeof(PVOID));
#endif
    *out = &poolToken;
    *status = NDIS_STATUS_SUCCESS;
}
VOID NdisFreePacketPool(PVOID handle) { CHECK(handle == &poolToken); }
VOID NdisAllocatePacket(PNDIS_STATUS status, PNDIS_PACKET *packet, PVOID handle)
{
    CHECK(handle == &poolToken);
    *packet = ExAllocatePoolWithTag(NonPagedPool, sizeof(**packet), 0);
    memset(*packet, 0, sizeof(**packet));
    *status = NDIS_STATUS_SUCCESS;
}
VOID NdisUnchainBufferAtFront(PNDIS_PACKET packet, PNDIS_BUFFER *mdl)
{
    *mdl = packet->Private.Head;
    CHECK(*mdl && !(*mdl)->Next);
    packet->Private.Head = NULL;
}

VOID NdisFreePacket(PNDIS_PACKET packet)
{
    CHECK(!packet->Private.Head);
    ExFreePool(packet);
}
/* NDIS 5's handle over the wrapper context is valid only while the native
 * Initialize runs; a protocol configuration's handle at any time. */
static int nativeHandleLive(PVOID handle)
{
    return handle == &protocolHandle || (handle == &configHandle && nativeInitializing);
}
VOID NdisOpenConfiguration(PNDIS_STATUS status, PVOID *out, PVOID wrapperContext)
{
    CHECK(wrapperContext == &configuration);
    if (failConfiguration) {
        *out = NULL;
        *status = SYS_NDIS_FAILURE;
        return;
    }
    ++configOpens;
    *out = &configHandle;
    *status = NDIS_STATUS_SUCCESS;
}
VOID NdisOpenProtocolConfiguration(PNDIS_STATUS status, PVOID *out, PUNICODE_STRING path)
{
    CHECK(path->Length == registryPath.Length && !memcmp(path->Buffer, registryPath.Buffer, path->Length));
    NdisOpenConfiguration(status, out, &configuration);
    if (*status == NDIS_STATUS_SUCCESS) *out = &protocolHandle;
}
VOID NdisCloseConfiguration(PVOID handle)
{
    CHECK(nativeHandleLive(handle));        /* the adapter's is closed inside Initialize, failed or not */
    nativeParameter.ParameterData.IntegerData = 0xdead;
    ++configCloses;
}
#ifdef WKN6_ROUTE_9X
typedef struct TEST_NATIVE_STRING {
    const WCHAR *Name;
    WCHAR Data[40];
    int Wide;
    unsigned Reads;
} TEST_NATIVE_STRING;
static TEST_NATIVE_STRING nativeStrings[] = { { L"DefaultKey0", { 0 }, 0, 0 },
    { L"NetCfgInstanceId", { 0 }, 0, 0 } };
static int testNativeStrings;

static TEST_NATIVE_STRING *findNativeString(PVOID handle, PUNICODE_STRING keyword)
{
    unsigned i;
    if (!testNativeStrings || handle != &configHandle) return NULL;
    for (i = 0; i < sizeof(nativeStrings) / sizeof(nativeStrings[0]); ++i) {
        UNICODE_STRING name;
        RtlInitUnicodeString(&name, nativeStrings[i].Name);
        if (sysSameKeyword(keyword, name.Buffer, name.Length / sizeof(WCHAR))) return &nativeStrings[i];
    }
    return NULL;
}

static VOID setNativeString(TEST_NATIVE_STRING *entry, const char *text)
{
    size_t bytes = strlen(text) + 1;
    CHECK(bytes <= sizeof(entry->Data) / sizeof(entry->Data[0]));
    memcpy(entry->Data, text, bytes);
    entry->Wide = 0;
}

static NDIS_STATUS readNativeString(TEST_NATIVE_STRING *entry, PNDIS_CONFIGURATION_PARAMETER *out)
{
    const UCHAR *ansi = (const UCHAR *)entry->Data;
    unsigned chars = 0, i;
    ++entry->Reads;
    while (ansi[chars]) ++chars;
    /* A reread treats the UTF-16 bytes as ANSI. The empty result would
     * request zero bytes from VMM. */
    if (entry->Wide && !chars) return SYS_NDIS_FAILURE;
    for (i = chars; i; --i) entry->Data[i - 1] = ansi[i - 1];
    entry->Data[chars] = 0;
    entry->Wide = 1;
    nativeParameter.ParameterType = NdisParameterString;
    RtlInitUnicodeString(&nativeParameter.ParameterData.StringData, entry->Data);
    *out = &nativeParameter;
    return NDIS_STATUS_SUCCESS;
}
#endif

VOID NdisReadConfiguration(PNDIS_STATUS status, PNDIS_CONFIGURATION_PARAMETER *out,
    PVOID handle, PUNICODE_STRING keyword, NDIS_PARAMETER_TYPE type)
{
    CHECK(nativeHandleLive(handle) && keyword);
    if (keyword->Length == 14 && !memcmp(keyword->Buffer, L"Missing", 14)) {
        *status = (NDIS_STATUS)WKN6_STATUS_FAILURE;    /* Windows leaves *out as it was */
        return;
    }
#ifdef WKN6_ROUTE_9X
    {
        TEST_VALUE *v = findValue(&driverKey, keyword);
        TEST_NATIVE_STRING *entry = findNativeString(handle, keyword);
        if (entry && type == NdisParameterString) {
            *status = readNativeString(entry, out);
            return;
        }
        if (type == NdisParameterBinary) ++nativeBinaryReads;
        if (type == NdisParameterInteger || type == NdisParameterHexInteger) {
            ++nativeNumericReads;
            if (entry) {
                /* NDIS.VXD still parses bytes after converting the string. */
                nativeParameter.ParameterType = type;
                nativeParameter.ParameterData.IntegerData = (ULONG)strtoul((const char *)entry->Data,
                    NULL, type == NdisParameterHexInteger ? 16 : 10);
                *out = &nativeParameter;
                *status = NDIS_STATUS_SUCCESS;
                return;
            }
        }
        if (type == NdisParameterBinary && (!v || v->Type != REG_BINARY ||
            (failNativeTtlBinary && sameName(keyword, L"DefaultTtl")))) {
            *status = SYS_NDIS_FAILURE;
            return;
        }
        if (v) {
            nativeParameter.ParameterType = type;
            if (v->Type == REG_BINARY) {
                /* NDIS.VXD sets the requested type but keeps the binary payload. */
                nativeParameter.ParameterData.IntegerData = 0;
                nativeParameter.ParameterData.BinaryData.Length = (USHORT)v->Size;
                nativeParameter.ParameterData.BinaryData.Buffer = v->Data;
            } else {
                CHECK(v->Type == REG_SZ && type == NdisParameterInteger && v->Size == sizeof(L"7") &&
                    !memcmp(v->Data, L"7", v->Size));
                nativeParameter.ParameterData.IntegerData = 7;
            }
            *out = &nativeParameter;
            *status = NDIS_STATUS_SUCCESS;
            return;
        }
    }
#endif
    nativeParameter.ParameterType = type;
    nativeParameter.ParameterData.IntegerData = 23;
    *out = &nativeParameter;
    *status = NDIS_STATUS_SUCCESS;
}
VOID NdisWriteConfiguration(PNDIS_STATUS status, PVOID handle, PUNICODE_STRING keyword,
    PNDIS_CONFIGURATION_PARAMETER value)
{
    CHECK(nativeHandleLive(handle) && keyword && value);
#ifdef WKN6_ROUTE_9X
    {
        TEST_NATIVE_STRING *entry = findNativeString(handle, keyword);
        if (entry) {
            CHECK(value->ParameterType == NdisParameterInteger && value->ParameterData.IntegerData == 8);
            setNativeString(entry, "8");
        }
    }
#endif
    *status = NDIS_STATUS_SUCCESS;
}
VOID NdisOpenConfigurationKeyByName(PNDIS_STATUS status, PVOID handle, PUNICODE_STRING name, PVOID *out)
{
    CHECK(nativeHandleLive(handle) && name);
    NdisOpenConfiguration(status, out, &configuration);
    if (*status == NDIS_STATUS_SUCCESS && handle == &protocolHandle) *out = &protocolHandle;
}
VOID NdisOpenConfigurationKeyByIndex(PNDIS_STATUS status, PVOID handle, ULONG index,
    PUNICODE_STRING name, PVOID *out)
{ (void)index; NdisOpenConfigurationKeyByName(status, handle, name, out); }
VOID NdisReadNetworkAddress(PNDIS_STATUS status, PVOID *address, unsigned *bytes, PVOID handle)
{
    CHECK(nativeHandleLive(handle));
    *address = frame;
    *bytes = 6;
    *status = NDIS_STATUS_SUCCESS;
}
static NTSTATUS callDispatch(PDRIVER_DISPATCH dispatch, PDEVICE_OBJECT device,
    unsigned major, unsigned minor)
{
    IRP irp;
    memset(&irp, 0, sizeof(irp));
    if (device == &fdo) {
        /* PnP sends to the top of the stack, with an IRP of its StackSize (the route's filter, if any). */
        device = IoGetAttachedDeviceReference(&fdo);
        dispatch = device->DriverObject->MajorFunction[major];
    }
    irp.StackCount = (CCHAR)(device == &vendorDevice || device == &controlDevice ? 3 : device->StackSize);
    irp.CurrentLocation = irp.StackCount;
    irp.Current = &irp.Stack[irp.StackCount - 1];
    irp.Current->MajorFunction = major;
    irp.Current->MinorFunction = minor;
    irp.Current->DeviceObject = device;
    return dispatch(device, &irp);
}

static NTSTATUS controlDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &controlDevice && irp->Current->MajorFunction == IRP_MJ_DEVICE_CONTROL);
    CHECK(NdisGetDeviceReservedExtension(device) != NULL && sysControls->Calls == 1);
    ++controlIrps;
    return STATUS_SUCCESS;
}

NDIS_STATUS NdisMRegisterDevice(PVOID handle, PUNICODE_STRING name, PUNICODE_STRING symbolic,
    PDRIVER_DISPATCH *functions, PDEVICE_OBJECT *device, PVOID *registration)
{
    CHECK(handle == &wrapper && name && symbolic && functions);
    CHECK(functions[IRP_MJ_DEVICE_CONTROL]);
    CHECK(!functions[IRP_MJ_PNP] && !functions[IRP_MJ_POWER]);
    CHECK(callDispatch(functions[IRP_MJ_DEVICE_CONTROL], &controlDevice,
        IRP_MJ_DEVICE_CONTROL, 0) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], &vendorDevice,
        IRP_MJ_DEVICE_CONTROL, 0) == STATUS_SUCCESS);
    object.MajorFunction[IRP_MJ_DEVICE_CONTROL] = nativeDispatch;
    if (failControl) return SYS_NDIS_FAILURE;
    *device = &controlDevice;
    *registration = &controlHandle;
    checkControlPublication = 1;
    return NDIS_STATUS_SUCCESS;
}

NDIS_STATUS NdisMDeregisterDevice(PVOID handle)
{
    CHECK(handle == &controlHandle && sysControls->Removing);
    CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], &controlDevice,
        IRP_MJ_DEVICE_CONTROL, 0) == STATUS_INVALID_DEVICE_REQUEST);
    object.MajorFunction[IRP_MJ_DEVICE_CONTROL] = nativeDispatch;
    if (failControlDelete) return SYS_NDIS_FAILURE;
    ++nativeDeviceDeletes;
    return NDIS_STATUS_SUCCESS;
}

static WKN6_OBJECT_HEADER makeHeader(unsigned type, unsigned revision, size_t bytes)
{
    WKN6_OBJECT_HEADER h;
    h.Type = type;
    h.Revision = revision;
    h.Size = bytes;
    return h;
}

#ifdef WKN6_ROUTE_9X
static VOID check9xDefaultTtl(PVOID opened, HANDLE key)
{
    static const UCHAR adapterTtl[] = { 0xff, 0xff, 0xff, 0xff };
    static const UCHAR subkeyTtl[] = { 0x78, 0x56, 0x34, 0x12 };
    const UCHAR *bytes = key == &driverKey ? adapterTtl : subkeyTtl;
    ULONG expected = key == &driverKey ? 0xffffffffUL : 0x12345678UL;
    UNICODE_STRING name;
    NDIS_CONFIGURATION_PARAMETER *parameter = NULL;
    NDIS_STATUS status;
    unsigned binaryReads = nativeBinaryReads, numericReads = nativeNumericReads;

    RtlInitUnicodeString(&name, L"DefaultTtl");
    putValue(key, L"DefaultTtl", REG_BINARY, bytes, sizeof(adapterTtl));
    /* Without binary data from NDIS, its successful numeric read yields 4. */
    failNativeTtlBinary = 1;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == expected);
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == expected);
    CHECK(nativeBinaryReads == binaryReads && nativeNumericReads == numericReads);
    failNativeTtlBinary = 0;
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterBinary);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterBinary &&
        parameter->ParameterData.BinaryData.Length == sizeof(adapterTtl) &&
        parameter->ParameterData.BinaryData.Buffer &&
        !memcmp(parameter->ParameterData.BinaryData.Buffer, bytes, sizeof(adapterTtl)));
}

static VOID check9xIntegerConfiguration(PVOID opened, int late)
{
    static const WCHAR keyword[] = L"RateMask";
    static const UCHAR rates[] = { 0xff, 0x0f, 0, 0 };
    static const UCHAR wide[] = { 0x78, 0x56, 0x34, 0x92 };
    UNICODE_STRING name;
    PNDIS_CONFIGURATION_PARAMETER parameter = NULL, kept;
    NDIS_STATUS status;
    unsigned binaryReads = nativeBinaryReads, numericReads = nativeNumericReads;

    RtlInitUnicodeString(&name, keyword);
    putValue(&driverKey, keyword, REG_BINARY, rates, sizeof(rates));
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 4095);
    kept = parameter;
    putValue(&driverKey, keyword, REG_BINARY, wide, sizeof(wide));
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == 0x92345678UL && kept->ParameterData.IntegerData == 4095);
    kept = parameter;
    failAllocationTag = SYS_TAG;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && parameter == kept && !failAllocationTag);
    CHECK(nativeBinaryReads == binaryReads + (!late && failDriverKey ? 3U : 0U) &&
        nativeNumericReads == numericReads);
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterBinary);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterBinary &&
        parameter->ParameterData.BinaryData.Length == sizeof(wide) &&
        parameter->ParameterData.BinaryData.Buffer &&
        !memcmp(parameter->ParameterData.BinaryData.Buffer, wide, sizeof(wide)));

    binaryReads = nativeBinaryReads;
    putValue(&driverKey, keyword, REG_BINARY, rates, 3);
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter);
    if (late) {
        CHECK(parameter->ParameterType == NdisParameterBinary &&
            parameter->ParameterData.BinaryData.Length == 3 && parameter->ParameterData.BinaryData.Buffer &&
            !memcmp(parameter->ParameterData.BinaryData.Buffer, rates, 3));
    } else {
        CHECK(parameter->ParameterType == NdisParameterInteger && parameter->ParameterData.IntegerData == 3);
    }
    /* The string fits the direct query buffer but has the wrong type. */
    putValue(&driverKey, keyword, REG_SZ, L"7", sizeof(L"7"));
    parameter = NULL;
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 7);
    CHECK(nativeBinaryReads == binaryReads + (late ? 0U : 2U) &&
        nativeNumericReads == numericReads + (late ? 0U : 2U));
}
#endif

static VOID checkConfiguration(PVOID handle)
{
    WK6_CONFIGURATION_OBJECT config;
    NDIS_CONFIGURATION_PARAMETER *parameter;
    NDIS_STATUS status;
    PVOID opened;
    UNICODE_STRING versionName;
    unsigned before, closes;
    PVOID child = NULL;
    UNICODE_STRING subName, found;
    int keyed;
    config.Header = makeHeader(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
    config.NdisHandle = handle;
    config.Flags = 0;
    CHECK(NdisOpenConfigurationEx(&config, &opened) == WKN6_STATUS_SUCCESS);
    sysReadConfiguration(&status, &parameter, opened, &registryPath, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 23);
    RtlInitUnicodeString(&versionName, L"NDISVersion");
    sysReadConfiguration(&status, &parameter, opened, &versionName, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 0x00060014);
    {   /* a predefined answer is the configuration's own copy: a write through it changes no later answer */
        PNDIS_CONFIGURATION_PARAMETER first = parameter;
        first->ParameterData.IntegerData = 0;
        first->ParameterType = NdisParameterString;
        sysReadConfiguration(&status, &parameter, opened, &versionName, NdisParameterHexInteger);
        CHECK(status == NDIS_STATUS_SUCCESS && parameter != first &&
            parameter->ParameterType == NdisParameterHexInteger && parameter->ParameterData.IntegerData == 0x00060014);
        first = parameter;
        failAllocationTag = SYS_TAG;
        sysReadConfiguration(&status, &parameter, opened, &versionName, NdisParameterHexInteger);
        CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && parameter == first && !failAllocationTag);
    }
    {
        UNICODE_STRING missing;
        PNDIS_CONFIGURATION_PARAMETER kept = parameter;
        RtlInitUnicodeString(&missing, L"Missing");
        sysReadConfiguration(&status, &parameter, opened, &missing, NdisParameterInteger);
        CHECK(status == (NDIS_STATUS)WKN6_STATUS_FAILURE && parameter == kept);   /* left as it was, as Windows */
    }
    /* An adapter's subkeys open on its driver key even during Initialize
     * (none is left on NDIS's handle); a protocol configuration's natively. */
    keyed = handle == adapterHandle;
#ifdef WKN6_ROUTE_9X
    if (keyed) check9xIntegerConfiguration(opened, 0);
#endif
    RtlInitUnicodeString(&subName, L"Sub");
    if (keyed && failDriverKey) {
        /* no driver key: no subkey, and none on NDIS's handle either */
        closes = configOpens;
        sysOpenKeyByName(&status, opened, &subName, &child);
        CHECK(status == SYS_NDIS_FAILURE && !child && configOpens == closes);
        sysOpenKeyByIndex(&status, opened, 0, &found, &child);
        CHECK(status == SYS_NDIS_FAILURE && !child && configOpens == closes);
        Wk6CloseConfiguration(opened);
        return;
    }
#ifdef WKN6_ROUTE_9X
    if (keyed) {
        check9xDefaultTtl(opened, &driverKey);
        sysOpenKeyByName(&status, opened, &subName, &child);
        CHECK(status == NDIS_STATUS_SUCCESS && child);
        check9xDefaultTtl(child, &subKey);
        Wk6CloseConfiguration(child);
    }
#endif
    before = allocations;
    closes = configCloses + keyCloses;
    failAllocationTag = WK6_NBL_TAG;
    sysOpenKeyByName(&status, opened, keyed ? &subName : &registryPath, &child);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && !child);
    CHECK(allocations == before && configCloses + keyCloses == closes + 1);
    failAllocationTag = WK6_NBL_TAG;
    if (keyed) memset(&found, 0, sizeof(found));    /* the subkey keeps the name */
    else found = registryPath;
    sysOpenKeyByIndex(&status, opened, 0, &found, &child);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && !child);
    CHECK(allocations == before && configCloses + keyCloses == closes + 2);
    CHECK(keyed ? !found.Buffer && !found.Length : found.Buffer == registryPath.Buffer);
    Wk6CloseConfiguration(opened);
}

/* An open the image keeps past Initialize, and the late configuration. */
static int keepConfiguration;
static PVOID keptConfiguration, keptSubkey, keptSecond;
static PNDIS_CONFIGURATION_PARAMETER keptParameter;
static PVOID keptAddress;

static PVOID openLate(PVOID handle)
{
    WK6_CONFIGURATION_OBJECT config;
    PVOID opened = NULL;
    config.Header = makeHeader(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
    config.NdisHandle = handle;
    config.Flags = 0;
    return NdisOpenConfigurationEx(&config, &opened) == WKN6_STATUS_SUCCESS ? opened : NULL;
}

static VOID exerciseLateConfiguration(void)
{
    static const WCHAR decimal[] = L"1234", hex[] = L"1A2B", text[] = L"abc", multi[] = L"a\0b\0";
    static const UCHAR bytes[] = { 0xff, 0x0f, 0, 0 };
    static const UCHAR growing[] = { 1, 2, 3 };
    NDIS_CONFIGURATION_PARAMETER value, *parameter;
    NDIS_STATUS status;
    UNICODE_STRING name, found, versionName;
    PVOID opened, child, address;
    unsigned before = allocations, opens = keyOpens, closes = keyCloses, natives = configOpens, count;
    ULONG dword = 77, sensitivity = 70;
    TEST_VALUE *v;
    CHECK(!sysDrivers->Adapters->Configuration->Native && sysDrivers->Adapters->Configuration->Late);
    /* The open the image kept from Initialize writes the driver key: NDIS 5's
     * Initialize-time handle is never used again (nativeHandleLive). */
    CHECK(keptConfiguration && keptSecond);
    CHECK(keptParameter->ParameterData.IntegerData == 23 && nativeParameter.ParameterData.IntegerData == 0xdead);
    CHECK(!memcmp(keptAddress, frame, 6));
    RtlInitUnicodeString(&name, L"RFOff");
    value.ParameterType = NdisParameterInteger;
    value.ParameterData.IntegerData = 1234;
    sysWriteConfiguration(&status, keptConfiguration, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && (v = findValue(&driverKey, &name)) != NULL);
    CHECK(v->Type == REG_SZ && v->Size == sizeof(decimal) && !memcmp(v->Data, decimal, sizeof(decimal)));
    /* and so does the subkey it kept: it was opened on the driver key */
    RtlInitUnicodeString(&name, L"Kept");
    sysWriteConfiguration(&status, keptSubkey, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && findValue(&subKey, &name));
    Wk6CloseConfiguration(keptSubkey);
    keptSubkey = NULL;
    CHECK(keyCloses == closes + 1);
    /* two kept opens close apart: each frees what it read, the driver key stays */
    before = allocations;
    Wk6CloseConfiguration(keptConfiguration);
    keptConfiguration = NULL;
    CHECK(keyCloses == closes + 1 && allocations < before);
    RtlInitUnicodeString(&name, L"RFOff");
    sysReadConfiguration(&status, &parameter, keptSecond, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 1234);
    Wk6CloseConfiguration(keptSecond);
    keptSecond = NULL;
    CHECK(keyCloses == closes + 1);
    ++closes;
    before = allocations;
    /* A new open after Initialize is its own over the adapter's driver key: no key of its own. */
    opened = openLate(adapterHandle);
    CHECK(opened && keyOpens == opens && configOpens == natives);
    RtlInitUnicodeString(&name, L"RFOff");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 1234);
    {
        unsigned live = allocations;
        putValue(&driverKey, L"Growing", REG_BINARY, growing, sizeof(growing));
        RtlInitUnicodeString(&name, L"Growing");
        growValue = 1;
        parameter = &value;
        sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterBinary);
        CHECK(status != NDIS_STATUS_SUCCESS && parameter == &value && growValue == 3 && allocations == live);
        growValue = 0;
        sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterBinary);
        CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.BinaryData.Length == sizeof(growing) + 1);
        CHECK(!memcmp(parameter->ParameterData.BinaryData.Buffer, growing, sizeof(growing)) &&
            ((const UCHAR *)parameter->ParameterData.BinaryData.Buffer)[sizeof(growing)] == 0x42);
    }
    value.ParameterType = NdisParameterHexInteger;
    value.ParameterData.IntegerData = 0x1a2b;
    RtlInitUnicodeString(&name, L"Hex");
    sysWriteConfiguration(&status, opened, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && (v = findValue(&driverKey, &name)) != NULL);
    CHECK(v->Type == REG_SZ && v->Size == sizeof(hex) && !memcmp(v->Data, hex, sizeof(hex)));
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == 0x1a2b);
    putValue(&driverKey, L"Plain", REG_SZ, L" 0x10", 12);
    RtlInitUnicodeString(&name, L"Plain");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 0x10);
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 0);
    putValue(&driverKey, L"Word", REG_DWORD, &dword, sizeof(dword));
    RtlInitUnicodeString(&name, L"Word");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterString);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 77);
    value.ParameterType = NdisParameterString;
    RtlInitUnicodeString(&value.ParameterData.StringData, text);
    RtlInitUnicodeString(&name, L"Text");
    sysWriteConfiguration(&status, opened, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && (v = findValue(&driverKey, &name)) != NULL);
    CHECK(v->Type == REG_SZ && v->Size == sizeof(text) && !memcmp(v->Data, text, sizeof(text)));
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterString);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterString);
    CHECK(parameter->ParameterData.StringData.Length == sizeof(text) - sizeof(WCHAR) &&
        !memcmp(parameter->ParameterData.StringData.Buffer, text, sizeof(text)));
    value.ParameterType = NdisParameterMultiString;
    value.ParameterData.StringData.Buffer = (PWSTR)multi;
    value.ParameterData.StringData.Length = value.ParameterData.StringData.MaximumLength = sizeof(multi);
    RtlInitUnicodeString(&name, L"Multi");
    sysWriteConfiguration(&status, opened, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && (v = findValue(&driverKey, &name)) != NULL);
    CHECK(v->Type == REG_MULTI_SZ && v->Size == sizeof(multi));
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterMultiString);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterMultiString &&
        parameter->ParameterData.StringData.Length == sizeof(multi) &&
        !memcmp(parameter->ParameterData.StringData.Buffer, multi, sizeof(multi)));
    /* a stored list with no terminator, and an odd byte count, still end in two NULs */
    putValue(&driverKey, L"Bare", REG_MULTI_SZ, L"ab", 5);
    RtlInitUnicodeString(&name, L"Bare");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterMultiString);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterMultiString &&
        parameter->ParameterData.StringData.Length == 4 * sizeof(WCHAR) &&
        !memcmp(parameter->ParameterData.StringData.Buffer, L"ab\0", 4 * sizeof(WCHAR)));
    value.ParameterType = NdisParameterBinary;
    value.ParameterData.BinaryData.Buffer = (PVOID)bytes;
    value.ParameterData.BinaryData.Length = sizeof(bytes);
    RtlInitUnicodeString(&name, L"Bytes");
    sysWriteConfiguration(&status, opened, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && (v = findValue(&driverKey, &name)) != NULL && v->Type == REG_BINARY);
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterBinary &&
        parameter->ParameterData.BinaryData.Length == sizeof(bytes) &&
        !memcmp(parameter->ParameterData.BinaryData.Buffer, bytes, sizeof(bytes)));
    RtlInitUnicodeString(&name, L"Missing");
    {
        PNDIS_CONFIGURATION_PARAMETER kept = parameter;
        sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
        CHECK(status == SYS_NDIS_FAILURE && parameter == kept);   /* left as it was, as Windows */
    }
    RtlInitUnicodeString(&versionName, L"NDISVersion");
    sysReadConfiguration(&status, &parameter, opened, &versionName, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 0x00060014);
    RtlInitUnicodeString(&name, L"ProcessorType");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 0);
    RtlInitUnicodeString(&name, L"environment");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == 1);
    putValue(&driverKey, L"RegROAMSensitiveLevel", REG_DWORD, &sensitivity, sizeof(sensitivity));
    RtlInitUnicodeString(&name, L"regroamsensitivelevel");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 127);
    putValue(&driverKey, L"RegROAMSensitiveLevel", REG_SZ, L"70", sizeof(L"70"));
    RtlInitUnicodeString(&name, L"REGROAMSENSITIVELEVEL");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == 127);
    putValue(&driverKey, L"RegROAMSensitiveLevel", REG_BINARY, bytes, sizeof(bytes));
    RtlInitUnicodeString(&name, L"RegROAMSensitiveLevel");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterBinary);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterBinary &&
        parameter->ParameterData.BinaryData.Length == sizeof(bytes) &&
        !memcmp(parameter->ParameterData.BinaryData.Buffer, bytes, sizeof(bytes)));
    putValue(&driverKey, L"RegROAMSensitiveLevelX", REG_DWORD, &sensitivity, sizeof(sensitivity));
    RtlInitUnicodeString(&name, L"RegROAMSensitiveLevelX");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == sensitivity);
    RtlInitUnicodeString(&name, L"RoamAlgo");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == SYS_NDIS_FAILURE);
    sysReadNetworkAddress(&status, &address, &count, opened);
    CHECK(status == SYS_NDIS_FAILURE && !address && !count);
    /* Above PASSIVE_LEVEL the registry is not touched. */
    currentIrql = DISPATCH_LEVEL;
    RtlInitUnicodeString(&name, L"Word");
    sysReadConfiguration(&status, &parameter, opened, &name, NdisParameterInteger);
    CHECK(status == SYS_NDIS_FAILURE);
    currentIrql = PASSIVE_LEVEL;
    /* Subkeys of a late configuration are late too. */
    RtlInitUnicodeString(&name, L"Sub");
    sysOpenKeyByName(&status, opened, &name, &child);
    CHECK(status == NDIS_STATUS_SUCCESS && child && keyOpens == opens + 1);
    RtlInitUnicodeString(&name, L"Word");
    sysReadConfiguration(&status, &parameter, child, &name, NdisParameterInteger);
    CHECK(status == SYS_NDIS_FAILURE);
    value.ParameterType = NdisParameterInteger;
    value.ParameterData.IntegerData = 5;
    sysWriteConfiguration(&status, child, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && findValue(&subKey, &name) && !findValue(&subKey, &versionName));
    Wk6CloseConfiguration(child);
    CHECK(keyCloses == closes + 1);
    RtlInitUnicodeString(&name, L"None");
    sysOpenKeyByName(&status, opened, &name, &child);
    CHECK(status == SYS_NDIS_FAILURE && !child);
    /* by index with no buffer of the caller's: the subkey keeps the name */
    memset(&found, 0, sizeof(found));
    sysOpenKeyByIndex(&status, opened, 0, &found, &child);
    CHECK(status == NDIS_STATUS_SUCCESS && child && sameName(&found, L"Sub") && !found.Buffer[3]);
    Wk6CloseConfiguration(child);
    CHECK(keyCloses == closes + 2);
    {
        /* with the caller's buffer: the name goes there; too short, the open fails with the bytes needed */
        WCHAR room[8];
        memset(room, 0x55, sizeof(room));
        found.Buffer = room;
        found.Length = 0;
        found.MaximumLength = sizeof(room);
        sysOpenKeyByIndex(&status, opened, 0, &found, &child);
        CHECK(status == NDIS_STATUS_SUCCESS && child && found.Buffer == room && sameName(&found, L"Sub") &&
            !room[3] && found.MaximumLength == sizeof(room));
        Wk6CloseConfiguration(child);
        CHECK(keyCloses == closes + 3);
        found.MaximumLength = 3 * sizeof(WCHAR);
        found.Length = 0;
        sysOpenKeyByIndex(&status, opened, 0, &found, &child);
        CHECK(status == (NDIS_STATUS)WKN6_STATUS_BUFFER_TOO_SHORT && !child && found.Buffer == room &&
            found.Length == 4 * sizeof(WCHAR) && keyOpens == opens + 3);
    }
    memset(&found, 0, sizeof(found));
    sysOpenKeyByIndex(&status, opened, 1, &found, &child);
    CHECK(status == SYS_NDIS_FAILURE && !child);
    Wk6CloseConfiguration(opened);
    CHECK(keyCloses == closes + 3 && keyOpens == opens + 3 && allocations == before);
    CHECK(configOpens == natives);
}

static WKN6_STATUS imageAdd(PVOID handle, PVOID ctx)
{
    WK6_ADD_DEVICE_ATTRIBUTES options;
    CHECK(ctx == &vendorContext);
    ++addCalls;
    if (failImageAdd) return WKN6_STATUS_FAILURE;
    options.Header = makeHeader(WK6_OBJECT_ADD_DEVICE, 1, WKN6_THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags));
    options.MiniportAddDeviceContext = &addContext;
    options.Flags = 0;
    return NdisMSetMiniportAttributes(handle, &options.Header);
}
static VOID imageRemove(PVOID ctx) { CHECK(ctx == &addContext); ++removeCalls; }
static WKN6_STATUS imageStartDevice(PVOID ctx, PIRP irp)
{
    CHECK(ctx == &addContext && irp->Current->MinorFunction == IRP_MN_START_DEVICE);
    ++startDeviceCalls;
    return startDeviceStatus;
}
static WKN6_STATUS imageFilter(PVOID ctx, PIRP irp)
{
    CHECK(ctx == &addContext && irp->Current->MinorFunction == IRP_MN_FILTER_RESOURCE_REQUIREMENTS);
    CHECK(irp->Current->DeviceObject == &fdo);  /* the FDO's location, with the lower answer */
    CHECK(irp->IoStatus.Information == (NT_SUCCESS(busFilterStatus) ? 1U : 0U));
    ++filterCalls;
    if (filterStatus == WKN6_STATUS_SUCCESS) irp->IoStatus.Information = (ULONG_PTR)&filteredList;
    return filterStatus;
}
static WKN6_STATUS imageOptions(PVOID handle, PVOID ctx)
{
    WK6_PNP_OPTIONS options;
    CHECK(ctx == &vendorContext);
    checkConfiguration(handle);
    memset(&options, 0, sizeof(options));
    options.Header = makeHeader(WK6_OBJECT_PNP_OPTIONS, 1, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags));
    options.AddDevice = imageAdd;
    options.RemoveDevice = imageRemove;
    options.StartDevice = withoutStartDevice ? NULL : imageStartDevice;
    options.FilterResourceRequirements = imageFilter;
    if (allocateInOptions) allocateDriverObjects(handle);
    return NdisSetOptionalHandlers(handle, &options.Header);
}
static VOID timerCallback(PVOID a, PVOID ctx, PVOID b, PVOID c);
static VOID workCallback(PVOID ctx, PVOID handle);
static PKDPC failedStartDpc;
static VOID (*beforeFailedStartDpc)(VOID);
static int failAsyncInitialize;

static VOID queueFailedStartAsync(PVOID handle)
{
    WK6_TIMER_CHARACTERISTICS chars;
    LARGE_INTEGER due;
    PVOID timer, work;
    chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    chars.AllocationTag = SYS_TAG;
    chars.TimerFunction = timerCallback;
    chars.FunctionContext = &vendorContext;
    due.QuadPart = -10000;
    if (beforeFailedStartDpc) {
        /* 9x can already have an event-time entry while another timer's
         * kernel DPC is dequeued. Only the former can still be cancelled. */
        CHECK(NdisAllocateTimerObject(handle, &chars, &timer) == WKN6_STATUS_SUCCESS);
        NdisSetTimerObject(timer, due, 0, NULL);
        beforeFailedStartDpc();
    }
    CHECK(NdisAllocateTimerObject(handle, &chars, &timer) == WKN6_STATUS_SUCCESS);
    NdisSetTimerObject(timer, due, 0, NULL);
    CHECK(armedTimer);
    failedStartDpc = armedTimer->Dpc;
    armedTimer = NULL;
    work = NdisAllocateIoWorkItem(handle);
    CHECK(work);
    NdisQueueIoWorkItem(work, workCallback, &vendorContext);
}

static VOID runFailedStartDpc(void)
{
    PKDPC dpc = failedStartDpc;
    CHECK(dpc && !*initializedSpin && currentIrql == PASSIVE_LEVEL);
    failedStartDpc = NULL;
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
}

static WKN6_STATUS imageInitialize(PVOID handle, PVOID ctx, WK6_INIT_PARAMETERS *parameters)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES registration;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES general;
    static WKN6_U32 oids[] = { TEST_OID };
    CHECK(sysDrivers->Calls >= 1 && sysDrivers->Calls <= 3); /* initialize, PnP dispatch, the start watch */
    CHECK(ctx == &vendorContext && parameters->MiniportAddDeviceContext == &addContext);
    CHECK(!((WK6_ADAPTER *)handle)->HaltImageClosed);
    if (failAsyncInitialize) {
        queueFailedStartAsync(handle);
        return WKN6_STATUS_FAILURE;
    }
    if (failImageInitialize) {
        if (keepConfiguration && !keptConfiguration) {
            keptConfiguration = openLate(handle);
            CHECK(keptConfiguration);
        }
        return WKN6_STATUS_FAILURE;
    }
    adapterHandle = handle;
    if (failConfiguration) {
        WK6_CONFIGURATION_OBJECT config;
        PVOID opened;
        config.Header = makeHeader(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
        config.NdisHandle = handle;
        config.Flags = 0;
        CHECK(NdisOpenConfigurationEx(&config, &opened) == WKN6_STATUS_NOT_SUPPORTED && !opened);
    } else {
        checkConfiguration(handle);
        if (keepConfiguration && !keptConfiguration) {
            UNICODE_STRING subName;
            NDIS_STATUS status;
            keptConfiguration = openLate(handle);
            CHECK(keptConfiguration);
            RtlInitUnicodeString(&subName, L"Sub");
            sysOpenKeyByName(&status, keptConfiguration, &subName, &keptSubkey);
            CHECK(status == NDIS_STATUS_SUCCESS && keptSubkey);
            /* a parameter and the address read now stay the open's after Initialize */
            sysReadConfiguration(&status, &keptParameter, keptConfiguration, &registryPath, NdisParameterInteger);
            CHECK(status == NDIS_STATUS_SUCCESS && keptParameter != &nativeParameter &&
                keptParameter->ParameterData.IntegerData == 23);
            {
                unsigned length;
                sysReadNetworkAddress(&status, &keptAddress, &length, keptConfiguration);
                CHECK(status == NDIS_STATUS_SUCCESS && keptAddress != frame && length == 6 &&
                    !memcmp(keptAddress, frame, 6));
            }
            keptSecond = openLate(handle);
            CHECK(keptSecond);
        }
    }
    memset(&registration, 0, sizeof(registration));
    registration.Header = makeHeader(WKN6_OBJECT_ADAPTER_REGISTRATION, 1, WKN6_SIZE_REGISTRATION_1);
    registration.MiniportAdapterContext = ctx;
    registration.CheckForHangTimeInSeconds = 3;
    registration.InterfaceType = 15;
    registration.AttributeFlags = WKN6_SURPRISE_REMOVE_OK;
    CHECK(NdisMSetMiniportAttributes(handle, &registration.Header) == WKN6_STATUS_SUCCESS);
    memset(&general, 0, sizeof(general));
    general.Header = makeHeader(WKN6_OBJECT_ADAPTER_GENERAL, 1, WKN6_SIZE_GENERAL_1);
    general.MediaType = WKN6_MEDIUM_802_3;
    general.MtuSize = 1500;
    general.LookaheadSize = 128;
    general.MacAddressLength = WKN6_ETHERNET_ADDRESS;
    general.PermanentMacAddress[0] = general.CurrentMacAddress[0] = 2;
    general.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    general.SupportedPacketFilters = 15;
    general.SupportedOidList = oids;
    general.SupportedOidListLength = sizeof(oids);
#ifdef WKN6_NATIVE_WIFI
    if (nativeWifi) {
        WK6_NATIVE_WIFI_ATTRIBUTES wifi;
        WK6_EXTSTA_ATTRIBUTES ext;
        memset(&ext, 0, sizeof(ext));
        ext.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1,
            WKN6_THROUGH(WK6_EXTSTA_ATTRIBUTES, pInfraSupportedUcastAlgoPairs));
        ext.uPMKIDCacheSize = 8;
        memset(&wifi, 0, sizeof(wifi));
        wifi.Header = makeHeader(WK6_OBJECT_NATIVE_WIFI, 1,
            WKN6_THROUGH(WK6_NATIVE_WIFI_ATTRIBUTES, ExtSTAAttributes));
        wifi.OpModeCapability = WK6_OPMODE_EXTSTA;
        wifi.ExtSTAAttributes = &ext;
        CHECK(NdisMSetMiniportAttributes(handle, &wifi.Header) == WKN6_STATUS_SUCCESS);
        general.MediaType = WK6_MEDIUM_NATIVE_802_11;
    }
#endif
    return NdisMSetMiniportAttributes(handle, &general.Header);
}
static unsigned hangCalls;
static BOOLEAN imageHang(PVOID ctx)
{
    CHECK(ctx == &vendorContext && currentIrql == PASSIVE_LEVEL);
    ++hangCalls;
    return FALSE;
}
/* A hang handler needs a reset handler (record 0085); no test resets. */
static WKN6_STATUS imageReset(PVOID ctx, PBOOLEAN addressing)
{
    (void)ctx;
    (void)addressing;
    CHECK(0);
    return WKN6_STATUS_SUCCESS;
}
static VOID runQueuedWork(void);

static VOID fireHaltTimer(void)
{
    PKDPC dpc;
    CHECK(armedTimer && currentIrql == PASSIVE_LEVEL);
    ticks += 10000;
    dpc = armedTimer->Dpc;
    armedTimer = NULL;
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
}

static VOID finishHaltCallbacks(WK6_ADAPTER *a)
{
    unsigned timersBefore = timerCalls, workBefore = workCalls;
    KIRQL irql;
    CHECK(!*initializedSpin && !a->Changed.Signaled);
    CHECK(a->Signature == WK6_ADAPTER_SIGNATURE && a->HaltImageClosed && a->Calls == 1);
    fireHaltTimer();
    CHECK(timerCalls == timersBefore && !armedTimer);
    runQueuedWork();
    CHECK(workCalls == workBefore);
    NdisFreeTimerObject(haltTimer);
    NdisFreeIoWorkItem(haltWork);
    haltTimer = haltWork = NULL;

    Wk6Lock(&irql);
    --a->Calls;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
    ++haltDrainWaits;
}

static int haltTimerTest;
static VOID imageHalt(PVOID ctx, WKN6_U32 reason)
{
    CHECK(ctx == &vendorContext && sysDrivers->Calls >= 1 && sysDrivers->Calls <= 4); /* halt, PnP dispatch, the watch, a held call */
    ++haltCalls;
    lastHalt = reason;
    if (haltTimerTest) {
        WK6_TIMER_CHARACTERISTICS chars;
        LARGE_INTEGER due;
        PVOID work;
        WK6_ADAPTER *a = adapterHandle;
        unsigned timersBefore = timerCalls, workBefore = workCalls;
        KIRQL irql;

        chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
        chars.AllocationTag = SYS_TAG;
        chars.TimerFunction = timerCallback;
        chars.FunctionContext = &vendorContext;
        CHECK(NdisAllocateTimerObject(a, &chars, &haltTimer) == WKN6_STATUS_SUCCESS);
        due.QuadPart = -10000;
        NdisSetTimerObject(haltTimer, due, 1, NULL);
        fireHaltTimer();
        CHECK(timerCalls == timersBefore + 1 && armedTimer);
        work = NdisAllocateIoWorkItem(a);
        CHECK(work);
        NdisQueueIoWorkItem(work, workCallback, &vendorContext);
        runQueuedWork();
        CHECK(workCalls == workBefore + 1 && queuedWork);
        runQueuedWork();

        haltWork = NdisAllocateIoWorkItem(a);
        CHECK(haltWork);
        NdisQueueIoWorkItem(haltWork, workCallback, &vendorContext);
        /* Model an admitted callback on another processor. It completes in
         * the fake wait, which also dispatches the rearmed timer and queued work. */
        Wk6Lock(&irql);
        CHECK(!a->Calls && a->HaltCallbacksClosed && !a->HaltImageClosed);
        ++a->Calls;
        Wk6Unlock(irql);
        haltTimerTest = 0;
    }
}
static VOID imageUnload(PDRIVER_OBJECT driver)
{
    unsigned unloads = nativeUnloads;
    CHECK(driver == &object);
    ++upperUnloads;
    sysDeregisterMiniportDriver(driverHandle);
    CHECK(sysDrivers && nativeUnloads == unloads);
}
static unsigned pauseCalls, pauseAtNativeIrps;
static WKN6_STATUS imagePause(PVOID ctx, WK6_PAUSE_PARAMETERS *parameters)
{
    CHECK(ctx == &vendorContext && parameters);
    ++pauseCalls;
    pauseAtNativeIrps = nativeIrps;
    return WKN6_STATUS_SUCCESS;
}
static WKN6_STATUS imageRestart(PVOID ctx, WK6_RESTART_PARAMETERS *parameters)
{ CHECK(ctx == &vendorContext && parameters); return WKN6_STATUS_SUCCESS; }
static WKN6_STATUS imageOid(PVOID ctx, WKN6_OID_REQUEST *request)
{
    CHECK(ctx == &vendorContext && request);
    CHECK(!imageCompleting);              /* NDIS 6 never re-enters the image from its completion */
    if (request->RequestType == WKN6_REQUEST_QUERY && request->Data.Query.Oid == TEST_OID) {
        CHECK(request->Data.Query.InformationBufferLength == sizeof(WKN6_U32) && !pendingOid);
        pendingOid = request;
        return WKN6_STATUS_PENDING;
    }
    if (request->RequestType == WKN6_REQUEST_SET) {
        request->Data.Set.BytesRead = request->Data.Set.InformationBufferLength;
        if (request->Data.Set.Oid == TEST_OID) {
            CHECK(*(WKN6_U32 *)request->Data.Set.InformationBuffer == 39);
            if (answerSetAtOnce) return WKN6_STATUS_SUCCESS;
            pendingOid = request;
            return WKN6_STATUS_PENDING;
        }
    }
    return WKN6_STATUS_SUCCESS;
}
static VOID imageSend(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 flags)
{
    PMDL mdl;
    CHECK(ctx == &vendorContext && !port && !flags && !list->Next && !pendingSend);
    mdl = ((WKN6_NET_BUFFER *)list->FirstNetBuffer)->CurrentMdl;
    CHECK(mdl->MappedSystemVa != frame && mdl->ByteCount == sizeof(frame) &&
        !memcmp(mdl->MappedSystemVa, frame, sizeof(frame)));
    /* The layer's own send is marked, so no list copies into it after its
     * completion (record 0119, section 4.10). */
    CHECK((ULONG)(ULONG_PTR)((WKN6_NET_BUFFER *)list->FirstNetBuffer)->NdisReserved[1] == WK6_NB_LAYER_SEND);
    pendingSend = list;
}
static VOID imageReturn(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    CHECK(ctx == &vendorContext && list &&
        flags == (currentIrql == DISPATCH_LEVEL ? WKN6_RETURN_DISPATCH_LEVEL : 0));
    ++returnCalls;
}
static VOID imageCancel(PVOID ctx, PVOID id)
{ CHECK(ctx == &vendorContext && id == &cancelToken); ++cancelCalls; }
/* Route calls held while the image hears of a surprise removal: the
 * notification's own; on 2000 the halt's, inside the removal request, which
 * holds one at the watch and one at the FDO (record 0118). */
static unsigned surpriseRouteCalls = 1;
static VOID imagePnP(PVOID ctx, WK6_DEVICE_PNP_EVENT *event)
{
    CHECK(ctx == &vendorContext && event);
    if (event->DevicePnPEvent == WK6_PNP_SURPRISE) {
        CHECK(sysDrivers->Calls == surpriseRouteCalls);
        ++surpriseCalls;
    }
}
static VOID imageShutdown(PVOID ctx, WKN6_U32 action)
{
    CHECK(ctx == &vendorContext && inShutdown);
#ifdef WKN6_ROUTE_9X
    CHECK(action == 0);                  /* always NdisShutdownPowerOff on the 98 family */
    CHECK(stallQuietNow);                /* the stall form makes no wait now */
#else
    CHECK(action == (currentIrql == PASSIVE_LEVEL ? 0U : 1U));
#endif
    ++shutdownCalls;
}
static VOID imageCancelOid(PVOID ctx, PVOID id) { (void)ctx; (void)id; }

static WKN6_MINIPORT_DRIVER_CHARACTERISTICS imageCharacteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    memset(&c, 0, sizeof(c));
    c.Header = makeHeader(WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, 2, WKN6_SIZE_CHARACTERISTICS_2);
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = 20;
    c.SetOptionsHandler = imageOptions;
    c.InitializeHandlerEx = imageInitialize;
    c.HaltHandlerEx = imageHalt;
    c.UnloadHandler = imageUnload;
    c.PauseHandler = imagePause;
    c.RestartHandler = imageRestart;
    c.OidRequestHandler = imageOid;
    c.SendNetBufferListsHandler = imageSend;
    c.ReturnNetBufferListsHandler = imageReturn;
    c.CancelSendHandler = imageCancel;
    c.DevicePnPEventNotifyHandler = imagePnP;
    c.ShutdownHandlerEx = imageShutdown;
    c.CheckForHangHandlerEx = imageHang;
    c.ResetHandlerEx = imageReset;
    c.CancelOidRequestHandler = imageCancelOid;
    c.DirectOidRequestHandler = imageOid;
    c.CancelDirectOidRequestHandler = imageCancelOid;
    return c;
}

static VOID dispatchIrp(PDEVICE_OBJECT device, unsigned major, unsigned minor)
{
    CHECK(callDispatch(object.MajorFunction[major], device, major, minor) == STATUS_SUCCESS);
}

/* A request reaching the watch after its removal (through a reference taken before): the filter's
 * identity holds, and its closed remove lock refuses it before anything below or the vendor sees it;
 * a power query or set still starts the next power IRP. */
static VOID lateRequestRefused(PDEVICE_OBJECT late)
{
    unsigned others = nativeOtherIrps, natives = nativePowerIrps, starts = powerStarts, calls = sysDrivers->Calls;
    CHECK(callDispatch(object.MajorFunction[IRP_MJ_DEVICE_CONTROL], late, IRP_MJ_DEVICE_CONTROL, 0) ==
        STATUS_DELETE_PENDING);
    CHECK(callDispatch(object.MajorFunction[IRP_MJ_POWER], late, IRP_MJ_POWER, IRP_MN_QUERY_POWER) ==
        STATUS_DELETE_PENDING);
    CHECK(nativeOtherIrps == others && nativePowerIrps == natives && powerStarts == starts + 1);
    CHECK(sysDrivers->Calls == calls);
}
static VOID releaseHeld(void)
{
    PDEVICE_OBJECT late = heldDevice;
    heldDevice = NULL;                   /* the reference goes; so does the device object */
    freeDevice(late);
}
static VOID lateRequestToRemovedWatch(void)
{
    lateRequestRefused(heldDevice);
    releaseHeld();
}
static VOID runQueuedWork(void)
{
    PIO_WORKITEM work = queuedWork;
    CHECK(work && currentIrql == PASSIVE_LEVEL);
    queuedWork = NULL;
    work->Routine(work->Device, work->Context);
}

#ifdef WKN6_ROUTE_9X
/* The 98 family (WK6_BENEATH.DeferRequests): NDIS.VXD's Query/Set call only
 * queues an image-bound request and returns PENDING; the image is entered
 * from the route's worker, outside NDIS.VXD's miniport gate. */
static VOID imageFromWorker(void)
{
    PWORK_QUEUE_ITEM item = queuedWorkItem;
    CHECK(item != NULL && !pendingOid);
    queuedWorkItem = NULL;
    if (item) item->WorkerRoutine(item->Parameter);
}
#define IMAGE_FROM_WORKER() imageFromWorker()
#else
#define IMAGE_FROM_WORKER() ((void)0)
#endif

typedef NDIS_STATUS (__stdcall *QUERY_INSTANCE_NAME)(PUNICODE_STRING, PVOID);

#ifndef WKN6_ROUTE_9X
static void checkNativeInstanceName(PVOID adapter)
{
    static const WCHAR description[] = L"Native adapter";
    QUERY_INSTANCE_NAME query = (QUERY_INSTANCE_NAME)
        sysResolveImport(NULL, "ndis.sys", "NdisMQueryAdapterInstanceName", 0);
    UNICODE_STRING name;

    CHECK(query && query != NdisMQueryAdapterInstanceName);
    nativeInstanceName = description;
    CHECK(query(&name, adapter) == NDIS_STATUS_SUCCESS);
    CHECK(name.Buffer && name.Buffer != description && !memcmp(name.Buffer, description, sizeof(description)));
    CHECK(name.Length == sizeof(description) - sizeof(WCHAR) && name.MaximumLength == sizeof(description));
    free(name.Buffer);

    failInstanceNameAllocation = 1;
    CHECK(query(&name, adapter) == (NDIS_STATUS)WKN6_STATUS_RESOURCES);
    CHECK(!name.Buffer && !name.Length && !name.MaximumLength);
    failInstanceNameAllocation = 0;
    nativeInstanceName = NULL;
    RtlInitUnicodeString(&name, description);
    CHECK(query(&name, adapter) == SYS_NDIS_FAILURE);
    CHECK(!name.Buffer && !name.Length && !name.MaximumLength);
}
#endif

static VOID exercisePacketsAndOids(void)
{
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS parameters;
    WKN6_NET_BUFFER_LIST *list;
    PVOID mdl, pool;
    NDIS_PACKET tx, *packet = &tx;
    WKN6_U32 answer = 0;
    unsigned used = 0, needed = 0;
#ifndef WKN6_ROUTE_9X
    checkNativeInstanceName(adapterHandle);
#endif
    memset(frame, 0x4a, sizeof(frame));
    currentIrql = DISPATCH_LEVEL;
    mdl = NdisAllocateMdl(adapterHandle, frame, sizeof(frame));
    assert(currentIrql == DISPATCH_LEVEL);
    currentIrql = PASSIVE_LEVEL;
    CHECK(mdl != NULL);
    memset(&tx, 0, sizeof(tx));
    tx.Private.Head = mdl;
#ifdef WKN6_NDIS50
    CHECK(!sysCancelId((WKN_PACKET *)&tx));
#else
    tx.CancelId = &cancelToken;
#endif
    native.SendPacketsHandler(nativeContext, &packet, 1);
    CHECK(pendingSend && !sendDone);
#ifdef WKN6_NDIS50
    CHECK(!cancelCalls);
    CHECK(sysRemoveMiniport(adapterHandle) == NDIS_STATUS_SUCCESS && nativeContext && !haltCalls);
#else
    native.CancelSendPacketsHandler(nativeContext, &cancelToken);
    CHECK(cancelCalls == 1);
#endif
    pendingSend->Status = WKN6_STATUS_SUCCESS;
    NdisMSendNetBufferListsComplete(adapterHandle, pendingSend, 0);
    pendingSend = NULL;
    CHECK(sendDone == 1);
    memset(&parameters, 0, sizeof(parameters));
    parameters.Header = makeHeader(0x80, 1, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    parameters.AllocateNetBuffer = TRUE;
    pool = NdisAllocateNetBufferListPool(adapterHandle, &parameters);
    CHECK(pool != NULL);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(frame));
    CHECK(list != NULL);
    NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, 0);
    CHECK(receiveCalls == 1 && returnCalls == 1);
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    NdisFreeMdl(mdl);
    /* A guest reading (XP): the RTL8157 driver hands NdisAllocateNetBufferAndNetBufferList an IoAllocateMdl chain
     * whose pages are built later; only its byte count may be read at allocation. */
    {
        MDL raw;
        memset(&raw, 0, sizeof(raw));
        raw.ByteCount = 9 * 4096;
        pool = NdisAllocateNetBufferListPool(adapterHandle, &parameters);
        CHECK(pool != NULL);
        list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, &raw, 0, 4096);
        CHECK(list != NULL && list->FirstNetBuffer != NULL);
        NdisFreeNetBufferList(list);
        list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, &raw, 9 * 4096, 1);
        CHECK(list == NULL);
        /* A page-less MDL is not handed on as a partial MDL by the no-copy receive path. */
        list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, &raw, 0, 4096);
        CHECK(list != NULL);
#ifndef WKN6_TRACE /* the trace test counts the indications of the packet exercise */
        {
            unsigned received = receiveCalls;
            NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, 0);
            CHECK(receiveCalls == received);
        }
#endif
        NdisFreeNetBufferList(list);
        NdisFreeNetBufferListPool(pool);
    }
    CHECK(native.QueryInformationHandler(nativeContext, TEST_OID, &answer, sizeof(answer), &used, &needed) ==
        WKN6_STATUS_PENDING);
    IMAGE_FROM_WORKER();
    CHECK(pendingOid && !queryDone);
    {
        WKN6_OID_REQUEST before;
        memcpy(&before, pendingOid, sizeof(before));
        NdisMDirectOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_FAILURE);
        CHECK(pendingOid && !queryDone && !memcmp(pendingOid, &before, sizeof(before)));
    }
    *(WKN6_U32 *)pendingOid->Data.Query.InformationBuffer = 39;
    pendingOid->Data.Query.BytesWritten = sizeof(answer);
    NdisMOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_SUCCESS);
    pendingOid = NULL;
    CHECK(queryDone == 1 && used == sizeof(answer) && answer == 39);
    CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &answer, sizeof(answer), &used, &needed) ==
        WKN6_STATUS_PENDING);
    IMAGE_FROM_WORKER();
    CHECK(pendingOid && !setDone);
    NdisMOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_SUCCESS);
    pendingOid = NULL;
    CHECK(setDone == 1 && used == sizeof(answer));
    {
        /* A set the native NDIS issues inside the previous completion is
         * queued behind the notification; the image then answers it at once
         * from the drain. It completes to the native NDIS exactly once, and
         * every completion reaches it at DISPATCH_LEVEL as from NDIS itself. */
        setDone = setDoneLow = 0;
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &answer, sizeof(answer), &used, &needed) ==
            WKN6_STATUS_PENDING);
        IMAGE_FROM_WORKER();
        CHECK(pendingOid && !setDone);
        nestOnSetDone = answerSetAtOnce = imageCompleting = 1;
        NdisMOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_SUCCESS);
        imageCompleting = 0;
        pendingOid = NULL;
        /* The drain is queued on the loader's work device (an I/O work item
         * that pins the image), not as an executive item inside it. */
#ifdef WKN6_ROUTE_9X
        /* The late completion answers native NDIS directly. Its nested
         * Set takes the route's executive work item. */
        CHECK(!nestOnSetDone && setDone == 1 && queuedWorkItem && !queuedWork);
        IMAGE_FROM_WORKER();
#else
        CHECK(!nestOnSetDone && setDone == 1 && queuedWork && !queuedWorkItem);
        if (queuedWork) runQueuedWork();
#endif
        CHECK(!nestOnSetDone && setDone == 2 && nestUsed == sizeof(nestValue));
#ifdef WK6_INIT_TRACE
        CHECK(!strstr(traceLog, "WKN6T: oid nested data="));
#elif defined(WKN6_TRACE)
        /* The nested set's completion depth remains visible without its data. */
        CHECK(strstr(traceLog, "WKN6T: oid nested oid=ff010203 set.length=01000004\n") != NULL);
        CHECK(strstr(traceLog, "WKN6T: oid nested data=") == NULL);
        CHECK(strstr(traceLog, "WKN6T: oid nested thread=00000000 depth.cpu.irql=00010002\n") != NULL);
#endif
        CHECK(setDoneLow == 0);
        /* A later set can finish as soon as it is submitted to the image. */
        setDone = 0;
#ifdef WKN6_ROUTE_9X
        /* the 98 family still answers from the worker, never inline */
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &nestValue, sizeof(nestValue),
            &nestUsed, &nestNeeded) == WKN6_STATUS_PENDING);
        CHECK(setDone == 0);
        IMAGE_FROM_WORKER();
        CHECK(setDone == 1);
#else
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &nestValue, sizeof(nestValue),
            &nestUsed, &nestNeeded) == WKN6_STATUS_SUCCESS);
        CHECK(setDone == 0);
#endif
        answerSetAtOnce = 0;
    }
}


static VOID timerCallback(PVOID a, PVOID ctx, PVOID b, PVOID c)
{ (void)a; (void)b; (void)c; CHECK(ctx == &vendorContext); ++timerCalls; }
static VOID workCallback(PVOID ctx, PVOID handle)
{ CHECK(ctx == &vendorContext); ++workCalls; NdisFreeIoWorkItem(handle); }

static VOID checkTimerInDpc(PVOID context)
{
    SYS_TIMER *timer = *(SYS_TIMER **)context;
    CHECK(timer->References == 2);
}

static VOID checkTimerDone(PVOID context)
{
    SYS_TIMER *timer = *(SYS_TIMER **)context;
    CHECK(timer->References == 1);
}

static VOID exerciseTimerReference(void)
{
    SYS_TIMER *timer = sysAllocateTimer(checkTimerInDpc, checkTimerDone, &timer);
    PKDPC dpc;
    unsigned before = allocations;
    CHECK(timer != NULL);
    sysSetTimer(timer, 1);
    CHECK(armedTimer == &timer->Timer && timer->References == 2);
    dpc = armedTimer->Dpc;
    armedTimer = NULL;
    CHECK(!sysCancelTimer(timer));
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
    CHECK(timer->References == 1 && allocations == before);
    sysFreeTimer(timer);
    CHECK(allocations == before - 1);
}

static VOID exerciseAsync(void)
{
    WK6_TIMER_CHARACTERISTICS chars;
    LARGE_INTEGER due, uptime;
    PVOID timer, work;
    PKDPC dpc;
    PIO_WORKITEM ready;
    unsigned before = allocations;
    chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    chars.AllocationTag = SYS_TAG;
    chars.TimerFunction = timerCallback;
    chars.FunctionContext = &vendorContext;
    CHECK(NdisAllocateTimerObject(adapterHandle, &chars, &timer) == WKN6_STATUS_SUCCESS);
    due.QuadPart = -10000;
    NdisSetTimerObject(timer, due, 0, NULL);
    CHECK(armedTimer && NdisCancelTimerObject(timer) && !armedTimer);
    NdisSetTimerObject(timer, due, 0, NULL);
    CHECK(armedTimer != NULL);
    ticks += 10000;
    dpc = armedTimer->Dpc;
    armedTimer = NULL;
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
    CHECK(timerCalls == 1);
    NdisFreeTimerObject(timer);
    CHECK(allocations == before);

    CHECK(NdisAllocateTimerObject(adapterHandle, &chars, &timer) == WKN6_STATUS_SUCCESS);
    NdisSetTimerObject(timer, due, 0, NULL);
    dpc = armedTimer->Dpc;
    armedTimer = NULL;
    CHECK(!NdisCancelTimerObject(timer));
    NdisFreeTimerObject(timer);
    CHECK(allocations > before);
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
    CHECK(timerCalls == 1 && allocations > before && queuedWork);
    runQueuedWork();
    CHECK(allocations == before);

    NdisGetSystemUpTimeEx(&uptime);
    CHECK(uptime.QuadPart == 4);
    work = NdisAllocateIoWorkItem(adapterHandle);
    CHECK(work != NULL);
    NdisQueueIoWorkItem(work, workCallback, &vendorContext);
    ready = queuedWork;
    queuedWork = NULL;
    CHECK(ready && ready->Device == &fdo);
    ready->Routine(ready->Device, ready->Context);
    CHECK(workCalls == 1 && queuedWork);
    runQueuedWork();
    CHECK(allocations == before);
}

/* The loader, its stop check passed, frees the vendor image and puts its own entries in (wkn6load.c,
 * stopLoader and unload); nothing of the route may write them afterwards. */
static NTSTATUS loaderDispatch(PDEVICE_OBJECT device, PIRP irp) { (void)device; (void)irp; assert(0); return 0; }
static NTSTATUS loaderAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT device) { (void)driver; (void)device; assert(0); return 0; }
static VOID loaderUnload(PDRIVER_OBJECT driver) { (void)driver; assert(0); }
static VOID raceStop(void)
{
    unsigned i;
    ++raceStops;
    CHECK(object.DriverUnload == loaderUnload);   /* the loader's own unload entry is not the route's to restore */
    raceStopResult = WkN6SysStop();
    if (!raceStopResult) return;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = loaderDispatch;
    extension.AddDevice = loaderAdd;
    object.DriverUnload = NULL;
}
static VOID expectLoaderEntries(void)
{
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        CHECK(object.MajorFunction[i] == loaderDispatch);
    CHECK(extension.AddDevice == loaderAdd && object.DriverUnload == NULL);
}

static VOID expectRestored(void)
{
    unsigned i;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        CHECK(object.MajorFunction[i] == vendorDispatch);
    CHECK(extension.AddDevice == vendorAdd && object.DriverUnload == vendorUnload);
}

static PVOID registerControl(int fail)
{
    WK6_DEVICE_ATTRIBUTES attrs;
    PDRIVER_DISPATCH functions[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    PDEVICE_OBJECT device;
    PVOID result;
    memset(&attrs, 0, sizeof(attrs));
    attrs.Header = makeHeader(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    attrs.DeviceName = attrs.SymbolicName = &registryPath;
    functions[IRP_MJ_DEVICE_CONTROL] = controlDispatch;
    functions[IRP_MJ_PNP] = controlDispatch;
    attrs.MajorFunctions = functions;
    attrs.ExtensionSize = 16;
    attrs.DefaultSddl = &registryPath;
    CHECK(sysRegisterDeviceEx(driverHandle, &attrs, &device, &result) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(!device && !result);
    attrs.DefaultSddl = NULL;
    failControl = fail;
    CHECK(sysRegisterDeviceEx(driverHandle, &attrs, &device, &result) ==
        (fail ? WKN6_STATUS_FAILURE : WKN6_STATUS_SUCCESS));
    CHECK(object.MajorFunction[IRP_MJ_DEVICE_CONTROL] == sysDispatch);
    CHECK(!checkControlPublication);
    if (fail) CHECK(!device && !result && !sysControls);
    else CHECK(device == &controlDevice && result && NdisGetDeviceReservedExtension(device));
    return result;
}

/* A start the native NDIS keeps: issued on an IRP that outlives the call, completed later. */
static IRP startIrp;
static NTSTATUS issueHeldStart(void)
{
    PDEVICE_OBJECT top = IoGetAttachedDeviceReference(&fdo);
    memset(&startIrp, 0, sizeof(startIrp));
    startIrp.StackCount = top->StackSize;
    startIrp.CurrentLocation = startIrp.StackCount;
    startIrp.Current = &startIrp.Stack[startIrp.StackCount - 1];
    startIrp.Current->MajorFunction = IRP_MJ_PNP;
    startIrp.Current->MinorFunction = IRP_MN_START_DEVICE;
    startIrp.Current->DeviceObject = top;
    pendingStart = 1;
    heldStart = NULL;
    return top->DriverObject->MajorFunction[IRP_MJ_PNP](top, &startIrp);
}
static VOID completeHeldStart(NTSTATUS status)
{
    PIRP irp = heldStart;
    CHECK(irp == &startIrp && irp->Current->DeviceObject == &fdo);  /* held by the native NDIS */
    heldStart = NULL;
    pendingStart = 0;
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    /* unwound past the route's filter, which marked its level pending */
    CHECK(irp->CurrentLocation == irp->StackCount + 1 && irp->PendingReturned);
}

/* A timer object and an I/O work item owned by the driver handle: no adapter halt retires them. */
static VOID allocateDriverObjects(PVOID handle)
{
    WK6_TIMER_CHARACTERISTICS chars;
    PVOID timer;
    chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    chars.AllocationTag = SYS_TAG;
    chars.TimerFunction = timerCallback;
    chars.FunctionContext = &vendorContext;
    CHECK(NdisAllocateTimerObject(handle, &chars, &timer) == WKN6_STATUS_SUCCESS);
    CHECK(NdisAllocateIoWorkItem(handle) != NULL);
    CHECK(asyncHandles && asyncHandles->Next);
}

/* Record 0118: an NDIS 6 image's NDIS 5 miniport timer runs on the kernel,
 * not through the native NdisMInitializeTimer with the lower handle. */
static int minitimerCalls;
static PVOID minitimerContext;
static VOID minitimerFunction(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    CHECK(!s1 && !s2 && !s3);
    ++minitimerCalls;
    minitimerContext = context;
}

static void miniportTimerChecks(const WKPB_RESOLVER *route)
{
    typedef VOID (*INIT)(PNDIS_MINIPORT_TIMER, PVOID, PNDIS_TIMER_FUNCTION, PVOID);
    typedef VOID (*SET)(PNDIS_MINIPORT_TIMER, UINT);
    typedef VOID (*CANCEL)(PNDIS_MINIPORT_TIMER, PBOOLEAN);
    INIT init = (INIT)route->Callback(route->Context, "NDIS.SYS", "NdisMInitializeTimer", 0);
    SET set = (SET)route->Callback(route->Context, "NDIS.SYS", "NdisMSetTimer", 0);
    SET periodic = (SET)route->Callback(route->Context, "NDIS.SYS", "NdisMSetPeriodicTimer", 0);
    CANCEL cancel = (CANCEL)route->Callback(route->Context, "NDIS.SYS", "NdisMCancelTimer", 0);
    NDIS_MINIPORT_TIMER timer;
    BOOLEAN cancelled = TRUE;
    int context = 0;
    unsigned removes = removeQueueCalls;
    CHECK(init && set && periodic && cancel);
    CHECK(!armedTimer);
    memset(&timer, 0xcc, sizeof(timer));
    init(&timer, (PVOID)0x1234, minitimerFunction, &context);
    CHECK(timer.MiniportTimerFunction == minitimerFunction && timer.MiniportTimerContext == &context);
    periodic(&timer, 500);
    CHECK(armedTimer == &timer.Timer && timer.Timer.Dpc == &timer.Dpc && armedPeriod == 500);
    timer.Dpc.DeferredRoutine(&timer.Dpc, timer.Dpc.DeferredContext, NULL, NULL);
    CHECK(minitimerCalls == 1 && minitimerContext == &context);
    cancel(&timer, &cancelled);
    CHECK(cancelled && !armedTimer);
    cancel(&timer, &cancelled);
    CHECK(!cancelled);
    /* Expired, its DPC being dequeued by another processor: KeRemoveQueueDpc
     * would answer TRUE there (record 0118), so the answer is KeCancelTimer's
     * alone, FALSE as natively, and the callback runs. */
    queuedTimerDpc = &timer.Dpc;
    timerDpcLeaving = TRUE;
    cancelled = TRUE;
    cancel(&timer, &cancelled);
    CHECK(!cancelled && removeQueueCalls == removes);
    timer.Dpc.DeferredRoutine(&timer.Dpc, timer.Dpc.DeferredContext, NULL, NULL);
    CHECK(minitimerCalls == 2 && minitimerContext == &context);
    queuedTimerDpc = NULL;
    timerDpcLeaving = FALSE;
    set(&timer, 20);
    CHECK(armedTimer == &timer.Timer && armedPeriod == 500);
    cancel(&timer, NULL);
    CHECK(!armedTimer);
}

#ifdef WKN6_ROUTE_9X
static unsigned stringBlocks;          /* wkn6sys9x_test.c: NDIS.VXD's blocks out */
#endif

/* Record 0119, question 1047: each allocate/free pairing reaches the allocator
 * that made the block. The system's tagged blocks are NDIS.VXD's on the 98
 * family (the mocks of wkn6sys9x_test.c) and the native NDIS's here. */
#ifdef WKN6_ROUTE_9X
#define SYS_TEST_TAG SYS9X_STRING_TAG
#define nativeLive() stringBlocks
#else
#define SYS_TEST_TAG 0x31323334UL
static unsigned nativeBlocks, nativeFrees;
static PVOID nativeFreed;
static UINT nativeFreedLength, nativeFreedFlags;
#define nativeLive() nativeBlocks

static NDIS_STATUS __stdcall nativeAllocateWithTag(PVOID *address, UINT length, ULONG tag)
{
    CHECK(tag == SYS_TEST_TAG);
    *address = malloc(length ? length : 1);
    CHECK(*address != NULL);
    ++nativeBlocks;
    return NDIS_STATUS_SUCCESS;
}

static VOID __stdcall nativeFreeMemory(PVOID address, UINT length, UINT flags)
{
    CHECK(address && nativeBlocks);
    --nativeBlocks;
    ++nativeFrees;
    nativeFreed = address;
    nativeFreedLength = length;
    nativeFreedFlags = flags;
    free(address);
}
#endif

#ifndef WKN6_ROUTE_9X
/* Route C against a native NDIS.SYS that, like retail 2000, XP and Server
 * 2003, exports none of the six forwarded names (its forwarders are not
 * followed) and has no NdisFreeString or NdisStallExecution. */
static void checkNativeAbsentNames(void)
{
    typedef VOID (__stdcall *FREE_STRING)(UNICODE_STRING);
    typedef VOID (__stdcall *STALL)(UINT);
    static const char *const forwarded[] = {
        "NdisCompareAnsiString", "NdisCompareUnicodeString", "NdisEqualString",
        "NdisInitAnsiString", "NdisInitUnicodeString", "NdisInterlockedAddLargeInterger"
    };
    static const WKPB_ENTRY table[] = {
        { "NdisAllocateMemoryWithTag", (PVOID)nativeAllocateWithTag },
        { "NdisFreeMemory", (PVOID)nativeFreeMemory },
        { "NdisUpcaseUnicodeString", (PVOID)nativeAllocateWithTag }
    };
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER native, route;
    FREE_STRING freeString;
    STALL stall;
    UNICODE_STRING string;
    PVOID block = NULL;
    unsigned i, lookups = kernelForwardLookups;

    memset(&native, 0, sizeof(native));
    native.Module = "ndis.sys";
    native.Table = table;
    native.Count = sizeof(table) / sizeof(table[0]);
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    for (i = 0; i < sizeof(forwarded) / sizeof(forwarded[0]); ++i)
        CHECK(route.Callback(route.Context, "ndis.sys", forwarded[i], 0) == &kernelForwardMarks[i]);
    CHECK(kernelForwardLookups == lookups + 6);
    /* A name the system exports stays the system's. */
    CHECK(route.Callback(route.Context, "ndis.sys", "NdisUpcaseUnicodeString", 0) == (PVOID)nativeAllocateWithTag);
    CHECK(kernelForwardLookups == lookups + 6);
    freeString = (FREE_STRING)route.Callback(route.Context, "ndis.sys", "NdisFreeString", 0);
    stall = (STALL)route.Callback(route.Context, "ndis.sys", "NdisStallExecution", 0);
    CHECK(freeString == sysFreeString && stall == sysStallExecution);
    CHECK(sysNativeFreeMemory == nativeFreeMemory);
    CHECK(nativeAllocateWithTag(&block, 12, SYS_TEST_TAG) == NDIS_STATUS_SUCCESS);
    string.Buffer = block;
    string.Length = 4;
    string.MaximumLength = 12;
    nativeFrees = 0;
    freeString(string);
    CHECK(nativeFrees == 1 && nativeFreed == block && nativeFreedLength == 12 && !nativeFreedFlags);
    string.Buffer = NULL;
    freeString(string);
    CHECK(nativeFrees == 1);
    stallCalls = 0;
    stall(7);
    CHECK(stallCalls == 1 && stalledFor == 7);
    /* No native resolver: nothing is answered. */
    CHECK(WkN6SysSelectResolver(modern, 1, NULL, &route));
    CHECK(!route.Callback(route.Context, "ndis.sys", "NdisCompareAnsiString", 0));
}
#endif

static unsigned sysBlockCount(void)
{
    SYS_BLOCK *record;
    unsigned i, count = 0;
    for (i = 0; i < SYS_BLOCK_BUCKETS; ++i)
        for (record = sysBlocks[i]; record; record = record->Next) ++count;
    return count;
}

static void memoryPairChecks(void)
{
    typedef PVOID (WK6_API *ALLOC_PRIORITY)(PVOID, WKN6_U32, WKN6_U32, int);
    typedef NDIS_STATUS (__stdcall *ALLOC_TAG)(PVOID *, UINT, ULONG);
    typedef VOID (__stdcall *FREE_MEMORY)(PVOID, UINT, UINT);
    typedef VOID (__stdcall *FREE_TAG)(PVOID, ULONG);
    typedef VOID (WK6_API *FREE_PRIORITY)(PVOID, PVOID, WKN6_U32);
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
#ifdef WKN6_ROUTE_9X
    static const WKPB_ENTRY table[] = { { "NdisMSleep", NULL } };
#else
    static const WKPB_ENTRY table[] = {
        { "NdisAllocateMemoryWithTag", (PVOID)nativeAllocateWithTag },
        { "NdisFreeMemory", (PVOID)nativeFreeMemory }
    };
#endif
    WKPB_RESOLVER native, route;
    ALLOC_PRIORITY allocPriority;
    ALLOC_TAG allocTag;
    FREE_MEMORY freeMemory;
    FREE_TAG freeTag;
    FREE_PRIORITY freePriority;
    PVOID blocks[200], p;
    unsigned records = sysBlockCount(), live = nativeLive(), poolCount, pass, i;
    memset(&native, 0, sizeof(native));
    native.Module = "ndis.sys";
    native.Table = table;
    native.Count = sizeof(table) / sizeof(table[0]);
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    allocPriority = (ALLOC_PRIORITY)route.Callback(route.Context, "ndis.sys", "NdisAllocateMemoryWithTagPriority", 0);
    allocTag = (ALLOC_TAG)route.Callback(route.Context, "ndis.sys", "NdisAllocateMemoryWithTag", 0);
    freeTag = (FREE_TAG)route.Callback(route.Context, "ndis.sys", "NdisFreeMemoryWithTag", 0);
    freeMemory = (FREE_MEMORY)route.Callback(route.Context, "ndis.sys", "NdisFreeMemory", 0);
    freePriority = (FREE_PRIORITY)route.Callback(route.Context, "ndis.sys", "NdisFreeMemoryWithTagPriority", 0);
    CHECK(allocPriority && allocTag && freeTag && freeMemory && freePriority);
    CHECK(freeMemory == (FREE_MEMORY)sysFreeMemory);
#ifdef WKN6_ROUTE_9X
    CHECK(allocTag == sys9xAllocateMemoryWithTag);
#else
    CHECK(allocTag == nativeAllocateWithTag && sysNativeFreeMemory == nativeFreeMemory);
#endif
    for (pass = 0; pass < 3; ++pass) {
        /* The layer's block, through each free: back to the layer, the system's free not called. */
        p = allocPriority(NULL, 40, 0x41424344, 16);
        CHECK(p && sysBlockCount() == records + 1);
        memset(p, 0x5a, 40);
#ifndef WKN6_ROUTE_9X
        nativeFrees = 0;
#endif
        if (pass == 0) freeMemory(p, 40, 0);
        else if (pass == 1) freeTag(p, 0x57585960);    /* the tag is not checked */
        else freePriority(NULL, p, 0x41424344);
        CHECK(sysBlockCount() == records && nativeLive() == live);
#ifndef WKN6_ROUTE_9X
        CHECK(!nativeFrees);
#endif
        /* The system's block, through each free: back to the system. */
        p = NULL;
        CHECK(allocTag(&p, 12, SYS_TEST_TAG) == NDIS_STATUS_SUCCESS && p && nativeLive() == live + 1);
        if (pass == 0) freeMemory(p, 12, 0);
        else if (pass == 1) freeTag(p, SYS_TEST_TAG);
        else freePriority(NULL, p, SYS_TEST_TAG);
        CHECK(nativeLive() == live && sysBlockCount() == records);
#ifndef WKN6_ROUTE_9X
        CHECK(nativeFrees == 1 && nativeFreed == p && nativeFreedLength == (pass ? 0U : 12U) && !nativeFreedFlags);
#endif
    }
    /* NULL is no block on every free. */
    freeMemory(NULL, 12, 0);
    freeTag(NULL, SYS_TEST_TAG);
    freePriority(NULL, NULL, SYS_TEST_TAG);
    CHECK(nativeLive() == live && sysBlockCount() == records);
    /* The vendor request and its record must both succeed. */
    poolCount = allocations;
    failAllocationTag = SYS_BLOCK_TAG;
    CHECK(!allocPriority(NULL, 40, 0x41424344, 16) && !failAllocationTag);
    CHECK(sysBlockCount() == records && allocations == poolCount);
    failAllocationTag = 0x41424344;
    CHECK(!allocPriority(NULL, 40, 0x41424344, 16) && !failAllocationTag);
    CHECK(sysBlockCount() == records && allocations == poolCount);

    /* A short overrun does not hide the block from the layer's free. */
    p = allocPriority(NULL, 40, SYS_TEST_OVERRUN_TAG, 16);
    CHECK(p && sysBlockCount() == records + 1 && allocations == poolCount + 2);
    memset(p, 0x5a, 40 + sizeof(PVOID));
#ifndef WKN6_ROUTE_9X
    nativeFrees = 0;
#endif
    freeMemory(p, 40, 0);
    CHECK(sysBlockCount() == records && allocations == poolCount && nativeLive() == live);
#ifndef WKN6_ROUTE_9X
    CHECK(!nativeFrees);
#endif

    p = allocPriority(NULL, 0xffffffffUL, 0x41424344, 16);
    if (p) freeTag(p, 0);
    CHECK(sysBlockCount() == records && allocations == poolCount);
    /* A length of 0 is a block. */
    p = allocPriority(NULL, 0, 0x41424344, 16);
    CHECK(p && sysBlockCount() == records + 1);
    freeTag(p, 0);
    /* Many blocks share each list: freed out of order and by every name. */
    for (i = 0; i < 200; ++i) {
        blocks[i] = allocPriority(NULL, 1 + i % 37, 0x41424344, 16);
        CHECK(blocks[i] != NULL);
    }
    CHECK(sysBlockCount() == records + 200);
    for (i = 0; i < 200; i += 2) freePriority(NULL, blocks[i], 0);
    for (i = 199; i < 200; i -= 2) {
        if (i % 4 == 1) freeMemory(blocks[i], 1 + i % 37, 0);
        else freeTag(blocks[i], 0);
    }
    CHECK(sysBlockCount() == records && nativeLive() == live);
#ifndef WKN6_ROUTE_9X
    {
        SYS_NATIVE_FREE savedNativeFree = sysNativeFreeMemory;
        sysNativeFreeMemory = NULL;
        CHECK(WkN6SysSelectResolver(modern, 1, NULL, &route));
        CHECK(route.Callback(route.Context, "ndis.sys", "NdisFreeMemoryWithTag", 0) && !sysNativeFreeMemory);
        CHECK(route.Callback(route.Context, "ndis.sys", "NdisFreeMemory", 0) == NULL);
        sysNativeFreeMemory = savedNativeFree;
    }
#endif
}

/* Both routed suites exercise PE name resolution after binding. */
static void derivedNameChecks(const WKPB_RESOLVER *route)
{
    WKN6_NET_BUFFER_LIST empty = {0}, *result;
    static const WKPB_ENTRY names[] = {
        { "NdisAllocateCloneNetBufferList", (PVOID)NdisAllocateCloneNetBufferList },
        { "NdisFreeCloneNetBufferList", (PVOID)NdisFreeCloneNetBufferList },
        { "NdisAllocateFragmentNetBufferList", (PVOID)NdisAllocateFragmentNetBufferList },
        { "NdisFreeFragmentNetBufferList", (PVOID)NdisFreeFragmentNetBufferList },
        { "NdisAllocateReassembledNetBufferList", (PVOID)NdisAllocateReassembledNetBufferList },
        { "NdisFreeReassembledNetBufferList", (PVOID)NdisFreeReassembledNetBufferList },
    };
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(route->Callback(route->Context, "ndis.sys", names[i].Name, 0) == names[i].Address);
    CHECK(route->Callback(route->Context, "ndis.sys", "NdisBuildScatterGatherList", 0));
    CHECK(route->Callback(route->Context, "ndis.sys", "NdisFreeScatterGatherList", 0) ==
        (PVOID)NdisFreeScatterGatherList);
    CHECK(route->Callback(route->Context, "ndis.sys", "NdisMConfigMSIXTableEntry", 0));
    result = NdisAllocateCloneNetBufferList(&empty, NULL, NULL, 0);
    CHECK(result && !result->FirstNetBuffer);
    NdisFreeCloneNetBufferList(result, 0);
}

/* Record 0119, easy-names amendment: every name of the block in the route's table,
 * the route's own forms called through it. */
typedef struct TEST_RW_LOCK {
    unsigned Readers, Writer;
} TEST_RW_LOCK;

typedef struct TEST_RW_STATE {
    KIRQL Old;
    BOOLEAN Write;
} TEST_RW_STATE;

static VOID WK6_API fakeRwAcquire(PVOID opaque, BOOLEAN write, PVOID token)
{
    TEST_RW_LOCK *lock = opaque;
    TEST_RW_STATE *state = token;
    CHECK(!lock->Writer && (!write || !lock->Readers));
    state->Write = write;
    KeRaiseIrql(DISPATCH_LEVEL, &state->Old);
    if (write) lock->Writer = 1;
    else ++lock->Readers;
}

static VOID WK6_API fakeRwRelease(PVOID opaque, PVOID token)
{
    TEST_RW_LOCK *lock = opaque;
    TEST_RW_STATE *state = token;
    CHECK(currentIrql == DISPATCH_LEVEL);
    if (state->Write) {
        CHECK(lock->Writer == 1 && !lock->Readers);
        lock->Writer = 0;
    } else {
        CHECK(lock->Readers && !lock->Writer);
        --lock->Readers;
    }
    KeLowerIrql(state->Old);
}

static VOID WK6_API fakeRwInitialize(PVOID opaque)
{
    TEST_RW_LOCK *lock = opaque;
    lock->Readers = lock->Writer = 0;
}

static VOID WK6_API otherRwRelease(PVOID lock, PVOID state)
{
    (void)lock;
    (void)state;
    CHECK(0);
}

#ifdef WKN6_ROUTE_9X
/* Record 0119, route B reader-writer lock amendment: on 98 SE and Me the
 * ordinary pair is the route's own, raising to DISPATCH_LEVEL with the entry
 * level kept in the caller's LOCK_STATE; the Dpr pair leaves DISPATCH_LEVEL
 * as it is. The native pair and the caller's lock storage are not touched. */
static void route9xLockChecks(const WKPB_RESOLVER *selected, SYS_RW_ACQUIRE dprAcquire,
    SYS_RW_RELEASE dprRelease, TEST_RW_LOCK *lock)
{
    SYS_RW_ACQUIRE acquire;
    SYS_RW_RELEASE releaseLock;
    SYS9X_LOCK_STATE outer, inner, dpr;
    unsigned changes;

    acquire = (SYS_RW_ACQUIRE)selected->Callback(selected->Context, "ndis.sys", "NdisAcquireReadWriteLock", 0);
    releaseLock = (SYS_RW_RELEASE)selected->Callback(selected->Context, "ndis.sys", "NdisReleaseReadWriteLock", 0);
    CHECK(acquire == sys9xAcquireReadWriteLock && releaseLock == sys9xReleaseReadWriteLock);
    CHECK(sysRwAcquire == sys9xAcquireReadWriteLock && sysRwRelease == sys9xReleaseReadWriteLock);
    /* The system's initialize still owns the storage. */
    CHECK(selected->Callback(selected->Context, "ndis.sys", "NdisInitializeReadWriteLock", 0) == (PVOID)fakeRwInitialize);

    /* Ordinary pair: raised from PASSIVE_LEVEL and restored. */
    CHECK(currentIrql == PASSIVE_LEVEL);
    memset(&outer, 0x5a, sizeof(outer));
    acquire(lock, FALSE, &outer);
    CHECK(currentIrql == DISPATCH_LEVEL && outer.OldIrql == PASSIVE_LEVEL && outer.LockState == 0);
    /* Nested: the inner acquire saves DISPATCH_LEVEL and its release keeps it. */
    acquire(lock, TRUE, &inner);
    CHECK(currentIrql == DISPATCH_LEVEL && inner.OldIrql == DISPATCH_LEVEL && inner.LockState == 1);
    releaseLock(lock, &inner);
    CHECK(currentIrql == DISPATCH_LEVEL && !inner.LockState);
    /* A Dpr pair inside an ordinary hold: no IRQL change at all. */
    changes = irqlChanges;
    dprAcquire(lock, FALSE, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL && dpr.OldIrql == DISPATCH_LEVEL && dpr.LockState == 0);
    dprRelease(lock, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL && irqlChanges == changes);
    releaseLock(lock, &outer);
    CHECK(currentIrql == PASSIVE_LEVEL && !outer.LockState);

    /* Ordinary pair from APC_LEVEL restores APC_LEVEL. */
    currentIrql = APC_LEVEL;
    acquire(lock, TRUE, &outer);
    CHECK(currentIrql == DISPATCH_LEVEL && outer.OldIrql == APC_LEVEL && outer.LockState == 1);
    releaseLock(lock, &outer);
    CHECK(currentIrql == APC_LEVEL);
    currentIrql = PASSIVE_LEVEL;

    /* Dpr pair at DISPATCH_LEVEL: no raise, no restore, the state kept. */
    currentIrql = DISPATCH_LEVEL;
    changes = irqlChanges;
    memset(&dpr, 0x5a, sizeof(dpr));
    dprAcquire(lock, TRUE, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL && dpr.OldIrql == DISPATCH_LEVEL && dpr.LockState == 1);
    dprAcquire(lock, FALSE, &inner);
    CHECK(inner.OldIrql == DISPATCH_LEVEL && inner.LockState == 0);
    dprRelease(lock, &inner);
    dprRelease(lock, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL && irqlChanges == changes && !dpr.LockState);
    /* An ordinary pair at DISPATCH_LEVEL changes nothing either. */
    acquire(lock, TRUE, &outer);
    releaseLock(lock, &outer);
    CHECK(currentIrql == DISPATCH_LEVEL && irqlChanges == changes);
    currentIrql = PASSIVE_LEVEL;

    /* A Dpr pair below DISPATCH_LEVEL (outside its contract) still holds
     * the processor at DISPATCH_LEVEL and restores the entry level. */
    dprAcquire(lock, TRUE, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL && dpr.OldIrql == PASSIVE_LEVEL);
    dprRelease(lock, &dpr);
    CHECK(currentIrql == PASSIVE_LEVEL);

    /* Mixed: a Dpr acquire released by the ordinary release stays at DISPATCH_LEVEL. */
    currentIrql = DISPATCH_LEVEL;
    dprAcquire(lock, FALSE, &dpr);
    releaseLock(lock, &dpr);
    CHECK(currentIrql == DISPATCH_LEVEL);
    currentIrql = PASSIVE_LEVEL;

    /* The caller's storage belongs to the system's initialize. */
    CHECK(!lock->Readers && !lock->Writer);
}

static VOID WK6_API fakeNativeSpin(PVOID lock)
{
    (void)lock;
}

/* Record 0119, amendment "Route B reader-writer and spin locks on the 98 family": the 98 family's six spin-lock
 * exports are no-ops; the ordinary pair is the route's own, raising and
 * restoring, the other four stay the system's. */
static void route9xSpinChecks(void)
{
    static const WKPB_ENTRY spins[] = {
        { "NdisAllocateSpinLock", (PVOID)fakeNativeSpin },
        { "NdisFreeSpinLock", (PVOID)fakeNativeSpin },
        { "NdisAcquireSpinLock", (PVOID)fakeNativeSpin },
        { "NdisReleaseSpinLock", (PVOID)fakeNativeSpin },
        { "NdisDprAcquireSpinLock", (PVOID)fakeNativeSpin },
        { "NdisDprReleaseSpinLock", (PVOID)fakeNativeSpin }
    };
    WKPB_RESOLVER native = {NULL, spins, sizeof(spins) / sizeof(spins[0]), NULL, NULL};
    WKPB_RESOLVER none = {NULL, spins, 0, NULL, NULL};
    VOID (WK6_API *acquire)(PVOID);
    VOID (WK6_API *releaseLock)(PVOID);
    SYS9X_SPIN_LOCK outer, inner;
    unsigned changes;

    acquire = (VOID (WK6_API *)(PVOID))sysResolveImport(&native, "ndis.sys", "NdisAcquireSpinLock", 0);
    releaseLock = (VOID (WK6_API *)(PVOID))sysResolveImport(&native, "NDIS.SYS", "NdisReleaseSpinLock", 0);
    CHECK(acquire == sys9xAcquireSpinLock && releaseLock == sys9xReleaseSpinLock);
    CHECK(sysResolveImport(&native, "ndis.sys", "NdisAllocateSpinLock", 0) == (PVOID)fakeNativeSpin);
    CHECK(sysResolveImport(&native, "ndis.sys", "NdisFreeSpinLock", 0) == (PVOID)fakeNativeSpin);
    CHECK(sysResolveImport(&native, "ndis.sys", "NdisDprAcquireSpinLock", 0) == (PVOID)fakeNativeSpin);
    CHECK(sysResolveImport(&native, "ndis.sys", "NdisDprReleaseSpinLock", 0) == (PVOID)fakeNativeSpin);
    /* A provider without the names still refuses them. */
    CHECK(!sysResolveImport(&none, "ndis.sys", "NdisAcquireSpinLock", 0));
    CHECK(!sysResolveImport(&none, "ndis.sys", "NdisReleaseSpinLock", 0));

    CHECK(currentIrql == PASSIVE_LEVEL);
    memset(&outer, 0x5a, sizeof(outer));
    acquire(&outer);
    CHECK(currentIrql == DISPATCH_LEVEL && outer.OldIrql == PASSIVE_LEVEL);
    acquire(&inner);
    CHECK(currentIrql == DISPATCH_LEVEL && inner.OldIrql == DISPATCH_LEVEL);
    changes = irqlChanges;
    releaseLock(&inner);
    CHECK(currentIrql == DISPATCH_LEVEL && irqlChanges == changes);
    releaseLock(&outer);
    CHECK(currentIrql == PASSIVE_LEVEL);
    currentIrql = APC_LEVEL;
    acquire(&outer);
    CHECK(currentIrql == DISPATCH_LEVEL && outer.OldIrql == APC_LEVEL);
    releaseLock(&outer);
    CHECK(currentIrql == APC_LEVEL);
    currentIrql = DISPATCH_LEVEL;
    changes = irqlChanges;
    acquire(&outer);
    releaseLock(&outer);
    CHECK(currentIrql == DISPATCH_LEVEL && irqlChanges == changes);
    currentIrql = PASSIVE_LEVEL;
}
#endif

static void lockDpcChecks(const WKPB_RESOLVER *route)
{
    static const WKPB_ENTRY pair[] = {
        { "NdisAcquireReadWriteLock", (PVOID)fakeRwAcquire },
        { "NdisReleaseReadWriteLock", (PVOID)fakeRwRelease },
        { "NdisInitializeReadWriteLock", (PVOID)fakeRwInitialize }
    };
    static const WKPB_ENTRY other[] = {
        { "NdisAcquireReadWriteLock", (PVOID)fakeRwAcquire },
        { "NdisReleaseReadWriteLock", (PVOID)otherRwRelease }
    };
    const char *modern[] = { "NdisMRegisterMiniportDriver", "NdisDprReleaseReadWriteLock" };
    WKPB_RESOLVER native = {NULL, pair, 1, NULL, NULL}, selected;
    TEST_RW_LOCK lock = {0, 0};
    TEST_RW_STATE first, second;
    SYS_RW_ACQUIRE acquire;
    SYS_RW_RELEASE releaseLock;
    WKN6_OID_REQUEST request, copy;
    unsigned i;
    static const WKPB_ENTRY entries[] = {
        { "NdisMQueueDpc", (PVOID)NdisMQueueDpc },
        { "NdisMRequestDpc", (PVOID)NdisMRequestDpc },
        { "NdisMQueryAdapterInstanceName", (PVOID)sysQueryAdapterInstanceName },
        { "NdisMDirectOidRequestComplete", (PVOID)NdisMDirectOidRequestComplete }
    };
    for (i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i)
        CHECK(route->Callback(route->Context, "NDIS.SYS", entries[i].Name, 0) == entries[i].Address);
    CHECK(WkN6SysSelectResolver(modern, 2, &native, &selected));
    CHECK(!selected.Callback(selected.Context, "ndis.sys", "NdisDprAcquireReadWriteLock", 0));
    CHECK(!selected.Callback(selected.Context, "ndis.sys", "NdisDprReleaseReadWriteLock", 0));
    native.Count = sizeof(pair) / sizeof(pair[0]);
#ifdef WKN6_ROUTE_9X
    nativeRwLock = 0; /* The supplement's ordinary pair is still reachable. */
    CHECK(selected.Callback(selected.Context, "ndis.sys", "NdisAcquireReadWriteLock", 0) == (PVOID)fakeRwAcquire);
    CHECK(selected.Callback(selected.Context, "ndis.sys", "NdisReleaseReadWriteLock", 0) == (PVOID)fakeRwRelease);
    CHECK(selected.Callback(selected.Context, "ndis.sys", "NdisInitializeReadWriteLock", 0) == (PVOID)fakeRwInitialize);
    CHECK(!selected.Callback(selected.Context, "ndis.sys", "NdisDprAcquireReadWriteLock", 0));
    CHECK(!selected.Callback(selected.Context, "ndis.sys", "NdisDprReleaseReadWriteLock", 0));
    nativeRwLock = 1;
#endif
    releaseLock = (SYS_RW_RELEASE)selected.Callback(selected.Context, "NDIS.SYS", modern[1], 0);
    acquire = (SYS_RW_ACQUIRE)selected.Callback(selected.Context, "ndis.sys", "NdisDprAcquireReadWriteLock", 0);
    CHECK(acquire == sysDprAcquireReadWriteLock && releaseLock == sysDprReleaseReadWriteLock);
#ifdef WKN6_ROUTE_9X
    route9xLockChecks(&selected, acquire, releaseLock, &lock);
    route9xSpinChecks();
    native.Table = other;
    native.Count = sizeof(other) / sizeof(other[0]);
    /* The route's own forms serve any provider with the pair. */
    CHECK(selected.Callback(selected.Context, "ndis.sys", modern[1], 0) == (PVOID)sysDprReleaseReadWriteLock);
    CHECK(sysRwRelease == sys9xReleaseReadWriteLock && sysRwAcquire == sys9xAcquireReadWriteLock);
    (void)first;
    (void)second;
#else
    native.Table = other;
    native.Count = sizeof(other) / sizeof(other[0]);
    CHECK(!selected.Callback(selected.Context, "ndis.sys", modern[1], 0));
    CHECK(sysRwRelease == fakeRwRelease && sysRwAcquire == fakeRwAcquire);
    fakeRwAcquire(&lock, FALSE, &first);
    acquire(&lock, FALSE, &second);
    CHECK(currentIrql == DISPATCH_LEVEL && lock.Readers == 2);
    releaseLock(&lock, &second);
    CHECK(currentIrql == DISPATCH_LEVEL && lock.Readers == 1);
    fakeRwRelease(&lock, &first);
    CHECK(currentIrql == PASSIVE_LEVEL && !lock.Readers);
    currentIrql = DISPATCH_LEVEL;
    acquire(&lock, TRUE, &second);
    CHECK(lock.Writer == 1 && !lock.Readers);
    releaseLock(&lock, &second);
    CHECK(!lock.Writer && currentIrql == DISPATCH_LEVEL);
    currentIrql = PASSIVE_LEVEL;
    acquire(&lock, TRUE, &second);
    CHECK(currentIrql == DISPATCH_LEVEL && lock.Writer == 1);
    releaseLock(&lock, &second);
    CHECK(currentIrql == PASSIVE_LEVEL && !lock.Writer);
#endif
    CHECK(!NdisMQueueDpc((PVOID)1, 0, 1, NULL) && !NdisMRequestDpc((PVOID)1, 1));
    memset(&request, 0x5a, sizeof(request));
    memcpy(&copy, &request, sizeof(copy));
    NdisMDirectOidRequestComplete((PVOID)1, &request, WKN6_STATUS_FAILURE);
    CHECK(!memcmp(&request, &copy, sizeof(request)));
}

static void easyNameChecks(const WKPB_RESOLVER *route)
{
    static const char *const names[] = {
        "NdisActiveGroupCount", "NdisMaxGroupCount", "NdisGroupMaxProcessorCount",
        "NdisGroupActiveProcessorCount", "NdisGroupActiveProcessorMask",
        "NdisSystemActiveProcessorCount", "NdisCurrentGroupAndProcessor",
        "NdisCurrentProcessorIndex", "NdisProcessorNumberToIndex", "NdisProcessorIndexToNumber",
        "NdisGetProcessorInformation", "NdisGetRssProcessorInformation", "NdisGetHypervisorInfo",
        "NdisFreeMemoryWithTag", "NdisFreeMemoryWithTagPriority", "NdisSetPeriodicTimer",
        "NdisSetCoalescableTimerObject", "NdisGetPoolFromNetBufferList", "NdisGetPoolFromNetBuffer",
        "NdisGetNetBufferListProtocolId", "NdisQueryNetBufferPhysicalCount",
        "NdisAdjustNetBufferCurrentMdl", "NdisAdvanceNetBufferListDataStart",
        "NdisRetreatNetBufferListDataStart"
    };
    typedef VOID (__stdcall *FREE_TAG)(PVOID, ULONG);
    typedef VOID (__stdcall *PERIODIC)(PNDIS_TIMER, UINT);
    typedef ULONG (__stdcall *ACTIVE)(KAFFINITY *);
    FREE_TAG freeTag = (FREE_TAG)route->Callback(route->Context, "ndis.sys", "NdisFreeMemoryWithTag", 0);
    PERIODIC periodic = (PERIODIC)route->Callback(route->Context, "NDIS.SYS", "NdisSetPeriodicTimer", 0);
    ACTIVE active = (ACTIVE)route->Callback(route->Context, "ndis.sys", "NdisSystemActiveProcessorCount", 0);
    NDIS_TIMER timer;
    KAFFINITY mask = 0;
    unsigned i;
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        CHECK(route->Callback(route->Context, "ndis.sys", names[i], 0) != NULL);
    CHECK(!route->Callback(route->Context, "ndis.sys", "NdisMGetMiniportInitAttributes", 0));
    CHECK(route->Callback(route->Context, "ndis.sys", "NdisGetHypervisorInfo", 0) == (PVOID)NdisGetHypervisorInfo);
    CHECK(route->Callback(route->Context, "ndis.sys", "NdisRetreatNetBufferListDataStart", 0) ==
        (PVOID)NdisRetreatNetBufferListDataStart);
    /* The host suite has no hardware code: one processor. */
    CHECK(active(&mask) == 1 && mask == 1);
    /* NDIS_TIMER armed with its period, as Windows 7 arms it. */
    memset(&timer, 0, sizeof(timer));
    periodic(&timer, 40);
    CHECK(armedTimer == &timer.Timer && timer.Timer.Dpc == &timer.Dpc && armedPeriod == 40);
    CHECK(KeCancelTimer(&timer.Timer) && !armedTimer);
    freeTag(NULL, 0);
    memoryPairChecks();
}

/* Record 0119, section 4.3: the NDIS 5.1 names Windows 7 images import,
 * answered by the layer on every route that shares this table: the DMA
 * alignment, the routine lookup over the layer's own names and
 * NdisGetDataBuffer; the processor count is the system's own; the
 * shared-data alignment the system's own on 2000, XP and 2003 where its NDIS
 * exports it, else 64, and 64 on the 98 family. */
static ULONG __stdcall nativeSharedAlignment(void) { return 128; }
static CCHAR __stdcall nativeProcessorCount(void) { return 2; }

static void checkNdis51Names(void)
{
    typedef ULONG (__stdcall *SHARED)(void);
    typedef ULONG (__stdcall *DMA)(PVOID);
    typedef PVOID (__stdcall *ROUTINE)(PUNICODE_STRING);
    static const WKPB_ENTRY full[] = {
        { "NdisGetSharedDataAlignment", (PVOID)nativeSharedAlignment },
        { "NdisSystemProcessorCount", (PVOID)nativeProcessorCount },
        { "NdisGetRoutineAddress", (PVOID)nativeSharedAlignment },
        { "NdisMGetDmaAlignment", (PVOID)nativeSharedAlignment }
    };
    const WKPB_RESOLVER withAll = { "ndis.sys", full, 4, NULL, NULL };
    const WKPB_RESOLVER without = { "ndis.sys", full + 1, 1, NULL, NULL };
    SHARED shared;
    DMA dma;
    ROUTINE routine;
    UNICODE_STRING name;
    WCHAR shortName[] = L"NdisMGetDmaAlignmentX";

    shared = (SHARED)sysResolveImport((PVOID)&withAll, "ndis.sys", "NdisGetSharedDataAlignment", 0);
#ifdef WKN6_ROUTE_9X
    CHECK(shared == (SHARED)sysGetSharedDataAlignment && shared() == 64);
#else
    CHECK(shared == nativeSharedAlignment && shared() == 128);
#endif
    shared = (SHARED)sysResolveImport((PVOID)&without, "ndis.sys", "NdisGetSharedDataAlignment", 0);
    CHECK(shared == (SHARED)sysGetSharedDataAlignment && shared() == 64);
    CHECK(sysResolveImport((PVOID)&withAll, "NDIS.SYS", "NdisSystemProcessorCount", 0) == (PVOID)nativeProcessorCount);
    CHECK(sysResolveImport((PVOID)&without, "ndis.sys", "NdisSystemProcessorCount", 0) == (PVOID)nativeProcessorCount);

    /* The layer's own, whatever the native NDIS would answer. */
    dma = (DMA)sysResolveImport((PVOID)&withAll, "ndis.sys", "NdisMGetDmaAlignment", 0);
    CHECK(dma == (DMA)sysGetDmaAlignment && dma(NULL) == 1 && dma((PVOID)&withAll) == 1);
    CHECK(sysResolveImport((PVOID)&withAll, "ndis.sys", "NdisGetDataBuffer", 0) == (PVOID)NdisGetDataBuffer);
    routine = (ROUTINE)sysResolveImport((PVOID)&withAll, "ndis.sys", "NdisGetRoutineAddress", 0);
    CHECK(routine == (ROUTINE)sysGetRoutineAddress);

    /* The lookup answers as the static import binds a layer name, NULL else. */
    RtlInitUnicodeString(&name, L"NdisMGetDmaAlignment");
    CHECK(routine(&name) == (PVOID)sysGetDmaAlignment);
    RtlInitUnicodeString(&name, L"NdisMQueryAdapterInstanceName");
    CHECK(routine(&name) == (PVOID)sysQueryAdapterInstanceName);
    RtlInitUnicodeString(&name, L"NdisGetRoutineAddress");
    CHECK(routine(&name) == (PVOID)sysGetRoutineAddress);
    RtlInitUnicodeString(&name, L"NdisMRegisterMiniportDriver");
    CHECK(routine(&name) == sysResolveImport(NULL, "ndis.sys", "NdisMRegisterMiniportDriver", 0) && routine(&name));
    RtlInitUnicodeString(&name, L"NdisMSleep");                 /* a native-forward name */
    CHECK(!routine(&name));
    RtlInitUnicodeString(&name, L"ndismgetdmaalignment");       /* the name as written */
    CHECK(!routine(&name));
    RtlInitUnicodeString(&name, shortName);
    name.Length -= sizeof(WCHAR);                               /* counted, not terminated */
    CHECK(routine(&name) == (PVOID)sysGetDmaAlignment);
    name.Length -= sizeof(WCHAR);
    CHECK(!routine(&name));
    name.Buffer = NULL;
    CHECK(!routine(&name) && !routine(NULL));
}

static void listHelperChecks(PVOID handle)
{
    static const WKPB_ENTRY helpers[] = {
        { "NdisAllocateNetBufferListContext", (PVOID)NdisAllocateNetBufferListContext },
        { "NdisFreeNetBufferListContext", (PVOID)NdisFreeNetBufferListContext },
        { "NdisAllocateNetBufferMdlAndData", (PVOID)NdisAllocateNetBufferMdlAndData },
        { "NdisCopySendNetBufferListInfo", (PVOID)NdisCopySendNetBufferListInfo },
        { "NdisCopyReceiveNetBufferListInfo", (PVOID)NdisCopyReceiveNetBufferListInfo },
        { "NdisAllocateCloneOidRequest", (PVOID)NdisAllocateCloneOidRequest },
        { "NdisFreeCloneOidRequest", (PVOID)NdisFreeCloneOidRequest },
        { "NdisAllocateGenericObject", (PVOID)NdisAllocateGenericObject },
        { "NdisFreeGenericObject", (PVOID)NdisFreeGenericObject },
        { "NdisGetPacketFromNetBufferList", (PVOID)NdisGetPacketFromNetBufferList },
    };
    WKPB_ENTRY nativeEntries[sizeof(helpers) / sizeof(helpers[0])];
    const WKPB_RESOLVER native = { "ndis.sys", nativeEntries,
        sizeof(nativeEntries) / sizeof(nativeEntries[0]), NULL, NULL };
    const char *const modern[] = { "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER route;
    WKN6_NET_BUFFER_LIST list = {0}, dest = {0};
    WK6_NB_POOL_PARAMETERS p = {0};
    WKN6_NET_BUFFER *buffer;
    WK6_GENERIC_OBJECT *object;
    WKN6_OID_REQUEST source = {0}, *clone;
    unsigned i, live = allocations;
    const ULONG tag = 0x41364354;
    PVOID pool;

    CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL);
    for (i = 0; i < sizeof(helpers) / sizeof(helpers[0]); ++i) {
        nativeEntries[i].Name = helpers[i].Name;
        nativeEntries[i].Address = &object;
    }
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    for (i = 0; i < sizeof(helpers) / sizeof(helpers[0]); ++i)
        CHECK(route.Callback(route.Context, "ndis.sys", helpers[i].Name, 0) == helpers[i].Address);

    /* At PASSIVE_LEVEL, route B cannot satisfy a pool failure from its reserve. */
    failAllocationTag = tag;
    CHECK(NdisAllocateNetBufferListContext(&list, sizeof(PVOID), 0, tag) == WKN6_STATUS_RESOURCES &&
        !list.Context && !failAllocationTag);
    currentIrql = DISPATCH_LEVEL;
    CHECK(NdisAllocateNetBufferListContext(&list, sizeof(PVOID), 0, tag) == WKN6_STATUS_SUCCESS);
    NdisFreeNetBufferListContext(&list, sizeof(PVOID));
    CHECK(!list.Context);
    p.Header.Type = WKN6_OBJECT_DEFAULT;
    p.Header.Revision = 1;
    p.Header.Size = sizeof(p);
    p.DataSize = 32;
    p.PoolTag = tag;
    pool = NdisAllocateNetBufferPool(handle, &p);
    CHECK(pool);
    failListHelperMdl = 1;
    CHECK(!NdisAllocateNetBufferMdlAndData(pool) && !failListHelperMdl);
    buffer = NdisAllocateNetBufferMdlAndData(pool);
    CHECK(buffer && buffer->CurrentMdl == buffer->MdlChain &&
        buffer->CurrentMdlOffset == 32 && !buffer->DataLength);
    NdisFreeNetBuffer(buffer);
    NdisFreeNetBufferPool(pool);
    list.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0xf9;
    dest.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0xabc0;
    NdisCopySendNetBufferListInfo(&dest, &list);
    CHECK((ULONG_PTR)dest.NetBufferListInfo[7] == 0xabc9);
    NdisCopyReceiveNetBufferListInfo(&dest, &list);
    CHECK(dest.NetBufferListInfo[7] == list.NetBufferListInfo[7]);
    CHECK(!NdisGetPacketFromNetBufferList(handle, &list));
    source.Header.Type = WKN6_OBJECT_OID_REQUEST;
    source.Header.Revision = 1;
    source.Header.Size = WKN6_SIZE_OID_REQUEST_1;
    currentIrql = PASSIVE_LEVEL;
    failAllocationTag = tag;
    CHECK(NdisAllocateCloneOidRequest(handle, &source, tag, &clone) == WKN6_STATUS_RESOURCES &&
        !clone && !failAllocationTag);
    currentIrql = DISPATCH_LEVEL;
    CHECK(NdisAllocateCloneOidRequest(handle, &source, tag, &clone) == WKN6_STATUS_SUCCESS);
    NdisFreeCloneOidRequest(handle, clone);
    currentIrql = PASSIVE_LEVEL;
    failAllocationTag = tag;
    CHECK(!NdisAllocateGenericObject(NULL, tag, 12) && !failAllocationTag);
    currentIrql = DISPATCH_LEVEL;
    object = NdisAllocateGenericObject(NULL, tag, 12);
    CHECK(object && object->Header.Size == sizeof(*object) + 12);
    NdisFreeGenericObject(object);
    CHECK(allocations == live && currentIrql == DISPATCH_LEVEL);
    currentIrql = PASSIVE_LEVEL;
}

#ifndef WKN6_ROUTE_9X
static const WCHAR *usbHardwareIds;

NTSTATUS IoGetDeviceProperty(PDEVICE_OBJECT device, DEVICE_REGISTRY_PROPERTY property,
    ULONG size, PVOID data, PULONG returned)
{
    const WCHAR *id = usbHardwareIds;
    CHECK(device == &pdo && currentIrql == PASSIVE_LEVEL);
    CHECK(property == DevicePropertyHardwareID && id != NULL);
    while (*id) {
        while (*id) ++id;
        ++id;
    }
    *returned = (ULONG)((id - usbHardwareIds + 1) * sizeof(*id));
    if (*returned > size) return STATUS_BUFFER_TOO_SMALL;
    memcpy(data, usbHardwareIds, *returned);
    return STATUS_SUCCESS;
}

static DEVICE_OBJECT usbLower;
static unsigned usbCalls, usbCompletions, usbLocalCompletions;
static ULONG usbExpectedCap, usbDescriptorLength;
static ULONG usbExpectedOtherCap = 4096, usbExpectedBulkLength = 8200, usbExpectedBulkFlags;
static USHORT usbDescriptorCompletionLength;
static int usbTranslateDescriptor, usbGoneStatus;
static SYS_USB_PIPE *usbTarget, *usbOtherPipe;
#ifdef WKN6_TRACE
static int usbReturnWrongType;
#endif
static PVOID usbExpectedUrb;
static NTSTATUS usbLowerStatus;

static NTSTATUS usbLowerDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    SYS_URB_HEADER *urb = irp->Current->Parameters.Others.Argument1;
    CHECK(device == &usbLower && urb == usbExpectedUrb && usbLower.References > 0);
    ++usbCalls;
    if (urb->Function == SYS_URB_SELECT_CONFIG) {
        CHECK(usbOtherPipe->MaximumTransferSize == usbExpectedOtherCap &&
            usbTarget->MaximumTransferSize == usbExpectedCap);
#ifdef WKN6_TRACE
        if (usbReturnWrongType) {
            usbTarget->EndpointAddress = SYS_USB_BULK_OUT;
            usbTarget->PipeType = 3;
        }
#endif
    } else if (urb->Function == SYS_URB_SELECT_INTERFACE) {
        CHECK(usbOtherPipe->MaximumTransferSize == usbExpectedOtherCap &&
            usbTarget->MaximumTransferSize == usbExpectedCap);
    } else if (urb->Function == SYS_URB_GET_DESCRIPTOR) {
        SYS_URB_DESCRIPTOR *get = (SYS_URB_DESCRIPTOR *)urb;
        get->Transfer.TransferBufferLength = usbDescriptorLength;
        if (usbDescriptorCompletionLength) urb->Length = usbDescriptorCompletionLength;
        if (usbTranslateDescriptor) urb->Function = SYS_URB_CONTROL_TRANSFER;
    } else {
        SYS_URB_TRANSFER *bulk = (SYS_URB_TRANSFER *)urb;
        CHECK(bulk->TransferBufferLength == usbExpectedBulkLength && bulk->TransferBuffer == &usbLower &&
            !bulk->TransferBufferMdl && bulk->TransferFlags == usbExpectedBulkFlags);
    }
    if (usbLowerStatus == STATUS_PENDING) {
        IoMarkIrpPending(irp);
        return STATUS_PENDING;
    }
    irp->IoStatus.Status = usbLowerStatus;
    if (!NT_SUCCESS(usbLowerStatus))
        urb->Status = usbGoneStatus || usbLowerStatus == STATUS_DEVICE_NOT_CONNECTED ?
            (LONG)SYS_USBD_DEVICE_GONE : (LONG)0x80000300UL;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return usbLowerStatus;
}

static NTSTATUS NTAPI usbUpperDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)context;
    if (irp->IoStatus.Status == STATUS_INVALID_DEVICE_REQUEST ||
            irp->IoStatus.Status == STATUS_DELETE_PENDING) {
        ++usbLocalCompletions;
        CHECK(!irp->PendingReturned);
    } else {
        ++usbCompletions;
        CHECK(!!irp->PendingReturned == (usbLowerStatus == STATUS_PENDING));
    }
    return STATUS_SUCCESS;
}

static NTSTATUS sendUsbWithStack(PDEVICE_OBJECT tap, PIRP irp, PVOID urb, unsigned depth)
{
    PIO_STACK_LOCATION stack;
    memset(irp, 0, sizeof(*irp));
    irp->StackCount = depth;
    irp->CurrentLocation = depth + 1;
    irp->Current = &irp->Stack[depth];
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = SYS_URB_SUBMIT;
    stack->Parameters.Others.Argument1 = usbExpectedUrb = urb;
    IoSetCompletionRoutine(irp, usbUpperDone, NULL, TRUE, TRUE, TRUE);
    return IoCallDriver(tap, irp);
}

static NTSTATUS sendUsb(PDEVICE_OBJECT tap, PIRP irp, PVOID urb)
{
    return sendUsbWithStack(tap, irp, urb, 2);
}

#ifdef WKN6_NDIS50
static void checkUsbPipeQualification(void)
{
    UCHAR descriptors[] = {
        9, 2, 64, 0, 2, 1, 0, 0x80, 50,
        9, 4, 3, 0, 1, 0xff, 0, 0, 0,
        7, 5, 0x08, 3, 64, 0, 1,       /* interrupt OUT on the inactive alternate */
        9, 4, 3, 1, 2, 0xff, 0, 0, 0,
        7, 5, 0x88, 2, 64, 0, 0,       /* bulk IN comes before the target */
        7, 5, 0x08, 2, 64, 0, 0,
        9, 4, 7, 0, 1, 0xff, 0, 0, 0,
        7, 5, 0x09, 2, 64, 0, 0
    };
    struct {
        SYS_URB_HEADER Hdr;
        PVOID ConfigurationDescriptor, ConfigurationHandle;
        SYS_USB_INTERFACE Unmatched;
        SYS_USB_INTERFACE First;
        SYS_USB_PIPE Target;
        SYS_USB_INTERFACE Second;
    } select = {0};
    struct {
        SYS_URB_HEADER Hdr;
        PVOID ConfigurationHandle;
        SYS_USB_INTERFACE Interface;
        SYS_USB_PIPE Second;
    } pick = {0};
    SYS_URB_TRANSFER bulk = {0};
    SYS_URB_DESCRIPTOR get = {0};
    UCHAR otherDescriptors[sizeof(descriptors)];
    static const WCHAR matchId[] = L"usb\\vid_0e8d&pid_7612&rev_0100\0";
    WCHAR longIds[300] = {0};
    PDEVICE_OBJECT tap;
    SYS_DRIVER route = {0};
    SYS_ADAPTER adapter = {0};
    DRIVER_OBJECT usbDriver = {0};
    PDRIVER_DISPATCH saved = object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL];
    static const WCHAR *const bulkRaiseIds[] = {
        L"USB\\VID_0BDA&PID_8157&REV_0001\0",
        L"USB\\VID_0BDA&PID_C820&REV_0200\0USB\\VID_0BDA&PID_C820\0"
    };
    IRP irp, late;
    unsigned calls, before, completions, id;
#ifdef WKN6_TRACE
    size_t traceStart;
#endif

    usbDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = usbLowerDispatch;
    usbLower.DriverObject = &usbDriver;
    usbLower.StackSize = 1;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = sysDispatch;
    route.Object = &object;
    route.Adapters = &adapter;
    adapter.Pdo = &pdo;
    sysDrivers = &route;
    select.Hdr.Length = sizeof(select);
    select.Hdr.Function = SYS_URB_SELECT_CONFIG;
    select.ConfigurationDescriptor = descriptors;
    select.Unmatched.Length = sizeof(select.Unmatched);
    select.Unmatched.InterfaceNumber = select.Unmatched.AlternateSetting = 0xff;
    select.First.Length = sizeof(select.First) + sizeof(select.Target);
    select.First.InterfaceNumber = 3;
    select.First.AlternateSetting = 1;
    select.First.NumberOfPipes = 2;
    select.Second.Length = sizeof(select.Second);
    select.Second.InterfaceNumber = 7;
    select.Second.NumberOfPipes = 1;
    select.First.Pipes[0].MaximumTransferSize = select.Target.MaximumTransferSize = 4096;
    select.Second.Pipes[0].MaximumTransferSize = 4096;
    usbTarget = &select.Target;
    usbOtherPipe = &select.First.Pipes[0];
    CHECK(sizeof(descriptors) == descriptors[2]);

    get.Transfer.Hdr.Length = sizeof(get);
    get.Transfer.Hdr.Function = SYS_URB_GET_DESCRIPTOR;
    get.DescriptorType = SYS_USB_CONFIG_DESCRIPTOR;
    get.Transfer.TransferBuffer = descriptors;

    /* A longer product ID is another USB device: the bulk cap raise, not
     * the MT7612U path. */
    usbHardwareIds = L"USB\\VID_0E8D&PID_76120\0";
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    CHECK(tap != &usbLower && ((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Qualify == SYS_USB_BULK_RAISE);
    sysTapRemove(&pdo);
    CHECK(!usbLower.References);
    usbHardwareIds = L"PCI\\VEN_8086&DEV_1229\0USB\0";
    tap = sysTapFor(&pdo, &fdo, &usbLower);
#ifndef WKN6_TRACE
    CHECK(tap == &usbLower && !usbLower.References);
    /* The unqualified request goes straight to the native device. */
    ++usbLower.References;
#endif
    usbExpectedCap = 4096;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
#ifndef WKN6_TRACE
    --usbLower.References;
#endif
    sysTapRemove(&pdo);

    /* The matching ID follows a record larger than the inline buffer. */
    for (calls = 0; calls < 260; ++calls) longIds[calls] = 'X';
    memcpy(&longIds[261], matchId, sizeof(matchId));
    usbHardwareIds = longIds;
    before = allocations;
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    CHECK(tap != &usbLower && usbLower.References == 1 && allocations == before + 1);
    CHECK(sysTapFor(&pdo, &fdo, &usbLower) == tap);

    calls = usbCalls;
    CHECK(sendUsbWithStack(tap, &irp, &select, 1) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(usbCalls == calls && usbLocalCompletions == 1 && usbLower.References == 1);
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);

    /* Both the supplied capacity and the actual length must cover the
     * descriptor, even if the backing test array has spare bytes. */
    get.Transfer.TransferBufferLength = sizeof(descriptors);
    usbDescriptorLength = 9;
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    get.Transfer.TransferBufferLength = sizeof(descriptors) - 1;
    usbDescriptorLength = sizeof(descriptors);
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    get.Transfer.TransferBufferLength = sizeof(descriptors);
    usbLowerStatus = STATUS_INVALID_PARAMETER;
    CHECK(sendUsb(tap, &irp, &get) == STATUS_INVALID_PARAMETER);
    usbLowerStatus = get.Transfer.Hdr.Status = STATUS_SUCCESS;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    /* The lower driver truncates only the completion, after the tap
     * has seen a valid descriptor request. */
    usbDescriptorCompletionLength = sizeof(get) - 1;
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(!((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Config);
    get.Transfer.Hdr.Length = sizeof(get);

    usbTranslateDescriptor = 1;
    usbDescriptorCompletionLength = sizeof(SYS_URB_TRANSFER) - 1;
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(!((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Config);
    get.Transfer.Hdr.Function = SYS_URB_GET_DESCRIPTOR;
    get.Transfer.Hdr.Length = sizeof(get);

    /* The Windows 2000 completion returns the same buffer through a control URB. */
    usbDescriptorCompletionLength = sizeof(SYS_URB_TRANSFER);
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(get.Transfer.Hdr.Function == SYS_URB_CONTROL_TRANSFER);
    {
        SYS_TAP_CONFIG *config = ((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Config;
        CHECK(config && config->Buffer == descriptors && config->Length == sizeof(descriptors));
        CHECK(!memcmp(config->Descriptor, descriptors, sizeof(descriptors)));
    }
    get.Transfer.Hdr.Function = SYS_URB_GET_DESCRIPTOR;
    get.Transfer.Hdr.Length = sizeof(get);
    usbDescriptorCompletionLength = 0;
    usbTranslateDescriptor = 0;

    memcpy(otherDescriptors, descriptors, sizeof(descriptors));
    select.ConfigurationDescriptor = otherDescriptors;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    select.ConfigurationDescriptor = descriptors;

    select.Target.EndpointAddress = 0x88;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    select.Target.EndpointAddress = 0;
    usbExpectedCap = 12288;
#ifdef WKN6_TRACE
    traceStart = traceLength;
    usbReturnWrongType = 1;
#endif
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 12288);
    CHECK(select.Unmatched.Pipes[0].MaximumTransferSize == 0);
    CHECK(select.Second.Pipes[0].MaximumTransferSize == 4096 && usbLower.References == 1);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog + traceStart, "old.limit=00001000\n"));
    CHECK(strstr(traceLog + traceStart, "urb selected unexpected endpoint=00000008 type=00000003\n"));
    usbReturnWrongType = 0;
#endif

    select.Unmatched.InterfaceNumber = 25;
    select.Unmatched.AlternateSetting = 0;
    select.Target.MaximumTransferSize = 4096;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 12288);

    select.Target.MaximumTransferSize = usbExpectedCap = 16384;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 16384);
    select.Target.MaximumTransferSize = usbExpectedCap = 4096;
    select.Second.Length--;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    select.Second.Length++;
    --select.Hdr.Length;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    ++select.Hdr.Length;
    --descriptors[2];
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    ++descriptors[2];
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    select.First.NumberOfPipes = (ULONG)-1;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    select.First.NumberOfPipes = 2;
    select.First.AlternateSetting = 2;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS && select.Target.MaximumTransferSize == 4096);
    select.First.AlternateSetting = 1;

    usbLowerStatus = STATUS_INVALID_PARAMETER;
    usbExpectedCap = 12288;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_INVALID_PARAMETER && select.Target.MaximumTransferSize == 12288);
    CHECK(irp.IoStatus.Status == STATUS_INVALID_PARAMETER && select.Hdr.Status == (LONG)0x80000300UL);
    CHECK(usbLower.References == 1);

    bulk.Hdr.Length = sizeof(bulk);
    bulk.Hdr.Function = SYS_URB_BULK;
    bulk.TransferBuffer = &usbLower;
    bulk.TransferBufferLength = 8200;
    usbLowerStatus = STATUS_SUCCESS;
    calls = usbCalls;
#ifdef WKN6_TRACE
    traceStart = traceLength;
#endif
    CHECK(sendUsb(tap, &irp, &bulk) == STATUS_SUCCESS && usbCalls == calls + 1);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog + traceStart, "urb out done pipe=00000000 length=00002008\n"));
#endif

    select.Target.MaximumTransferSize = 4096;
    select.Hdr.Status = STATUS_SUCCESS;
    usbLowerStatus = STATUS_PENDING;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_PENDING && select.Target.MaximumTransferSize == 12288);
    CHECK(usbLower.References == 2 && tap->References == 1 && usbCompletions + 1 == usbCalls);
    sysTapRemove(&pdo);
    CHECK(usbLower.References == 1 && tap->Deleted && !sysTapReference(tap));
    CHECK(sendUsb(tap, &late, &select) == STATUS_DELETE_PENDING);
    CHECK(usbLocalCompletions == 2 && usbCompletions + 1 == usbCalls);
    irp.IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(&irp, IO_NO_INCREMENT);
    CHECK(!usbLower.References && !object.DeviceObject && usbCompletions == usbCalls);

    /* A descriptor completing after tap removal cannot publish a snapshot. */
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    CHECK(sendUsb(tap, &irp, &get) == STATUS_PENDING);
    sysTapRemove(&pdo);
    irp.IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(&irp, IO_NO_INCREMENT);
    CHECK(allocations == before && !usbLower.References && !object.DeviceObject);

    /* Every other USB device, the RTL8157 and the RTL8821CU among them,
     * has its default-cap bulk pipes raised; its interrupt pipe keeps
     * the default and a cap the client chose stays. */
    descriptors[sizeof(descriptors) - 4] = 3;    /* interrupt in the second interface */
    for (id = 0; id < sizeof(bulkRaiseIds) / sizeof(bulkRaiseIds[0]); ++id) {
        usbHardwareIds = bulkRaiseIds[id];
        usbLowerStatus = STATUS_SUCCESS;
        usbExpectedOtherCap = 4096;
        tap = sysTapFor(&pdo, &fdo, &usbLower);
        CHECK(tap != &usbLower && ((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Qualify == SYS_USB_BULK_RAISE);
        select.Unmatched.InterfaceNumber = select.Unmatched.AlternateSetting = 0xff;
        select.Target.MaximumTransferSize = usbExpectedCap = SYS_USB_DEFAULT_CAP;
        select.First.Pipes[0].MaximumTransferSize = SYS_USB_DEFAULT_CAP;
        select.Second.Pipes[0].MaximumTransferSize = SYS_USB_DEFAULT_CAP;
        /* No descriptor read yet: nothing to associate. */
        CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS);
        CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
        /* One malformed or unmatched interface leaves every pipe alone. */
        --select.Second.Length;
        CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS);
        ++select.Second.Length;
        ++select.Second.AlternateSetting;
        CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS);
        --select.Second.AlternateSetting;

        usbExpectedOtherCap = usbExpectedCap = SYS_USB_BULK_CAP;
        calls = usbCalls;
        completions = usbCompletions;
        usbLowerStatus = STATUS_PENDING;
        CHECK(sendUsb(tap, &irp, &select) == STATUS_PENDING &&
            usbCalls == calls + 1 && usbCompletions == completions);
        irp.IoStatus.Status = STATUS_SUCCESS;
        IoCompleteRequest(&irp, IO_NO_INCREMENT);
        CHECK(usbCompletions == completions + 1);
        usbLowerStatus = STATUS_SUCCESS;
        CHECK(select.Second.Pipes[0].MaximumTransferSize == SYS_USB_DEFAULT_CAP);
        CHECK(select.Unmatched.Pipes[0].MaximumTransferSize == 0);
        select.Target.MaximumTransferSize = usbExpectedCap = 0x2000;
        select.First.Pipes[0].MaximumTransferSize = usbExpectedOtherCap = 0xffffffffUL;
        CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS);

        bulk.TransferBufferLength = usbExpectedBulkLength = 0x8800;
        bulk.TransferFlags = usbExpectedBulkFlags = SYS_URB_IN;
        calls = usbCalls;
        CHECK(sendUsb(tap, &irp, &bulk) == STATUS_SUCCESS && usbCalls == calls + 1);
        bulk.TransferBufferLength = usbExpectedBulkLength = 8200;
        bulk.TransferFlags = usbExpectedBulkFlags = 0;
        sysTapRemove(&pdo);
        CHECK(allocations == before && !usbLower.References && !object.DeviceObject);
    }
    descriptors[sizeof(descriptors) - 4] = 2;

    /* Select interface: configuration selected at alternate 0 (one
     * interrupt pipe), then alternate 1 (bulk IN and bulk OUT). */
    usbHardwareIds = bulkRaiseIds[1];
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    CHECK(tap != &usbLower && ((SYS_TAP_EXTENSION *)tap->DeviceExtension)->Qualify == SYS_USB_BULK_RAISE);
    pick.Hdr.Function = SYS_URB_SELECT_INTERFACE;
    pick.Hdr.Length = sizeof(pick);
    pick.Interface.Length = sizeof(pick.Interface) + sizeof(pick.Second);
    pick.Interface.InterfaceNumber = 3;
    pick.Interface.AlternateSetting = 1;
    pick.Interface.NumberOfPipes = 2;
    pick.Interface.Pipes[0].MaximumTransferSize = pick.Second.MaximumTransferSize = SYS_USB_DEFAULT_CAP;
    usbOtherPipe = &pick.Interface.Pipes[0];
    usbTarget = &pick.Second;
    usbExpectedOtherCap = usbExpectedCap = SYS_USB_DEFAULT_CAP;
    /* No snapshot yet. */
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    CHECK(sendUsb(tap, &irp, &get) == STATUS_SUCCESS);
    select.First.AlternateSetting = 0;
    select.First.NumberOfPipes = 1;
    select.First.Pipes[0].MaximumTransferSize = select.Target.MaximumTransferSize = SYS_USB_DEFAULT_CAP;
    usbOtherPipe = &select.First.Pipes[0];
    usbTarget = &select.Target;
    CHECK(sendUsb(tap, &irp, &select) == STATUS_SUCCESS);
    CHECK(select.First.Pipes[0].MaximumTransferSize == SYS_USB_DEFAULT_CAP);
    usbOtherPipe = &pick.Interface.Pipes[0];
    usbTarget = &pick.Second;
    /* Malformed lengths and an alternate the descriptor lacks change nothing. */
    --pick.Hdr.Length;
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    ++pick.Hdr.Length;
    pick.Interface.Length -= sizeof(pick.Second);
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    pick.Interface.Length += sizeof(pick.Second);
    pick.Interface.AlternateSetting = 2;
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    pick.Interface.AlternateSetting = 1;
    pick.Interface.NumberOfPipes = 1;
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    pick.Interface.NumberOfPipes = 2;
    usbExpectedOtherCap = usbExpectedCap = SYS_USB_BULK_CAP;
    CHECK(sendUsb(tap, &irp, &pick) == STATUS_SUCCESS);
    CHECK(pick.Interface.Pipes[0].MaximumTransferSize == SYS_USB_BULK_CAP &&
        pick.Second.MaximumTransferSize == SYS_USB_BULK_CAP);

    sysTapRemove(&pdo);
    CHECK(allocations == before && !usbLower.References && !object.DeviceObject);

    usbOtherPipe = usbTarget = NULL;
    usbExpectedOtherCap = 4096;
    sysDrivers = NULL;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = saved;
}
#endif

/* Record 0122, section 5.3.2. On every NT route, once the native stack has
 * failed one of the device's URBs as gone and the route has seen the PDO's
 * surprise removal, later URBs fail at the tap at once, so an image's
 * register loop in its halt ends as it would on Windows 7. */
static unsigned usbNativePnpCalls;

static NTSTATUS NTAPI usbNativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &fdo && irp->Current->MajorFunction == IRP_MJ_PNP);
    ++usbNativePnpCalls;
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static void sendUsbPnp(unsigned minor)
{
    IRP irp;
    unsigned calls = usbNativePnpCalls;
    memset(&irp, 0, sizeof(irp));
    irp.StackCount = irp.CurrentLocation = 1;
    irp.Current = &irp.Stack[0];
    irp.Current->MajorFunction = IRP_MJ_PNP;
    irp.Current->MinorFunction = (UCHAR)minor;
    irp.Current->DeviceObject = &fdo;
    CHECK(sysDispatch(&fdo, &irp) == STATUS_SUCCESS && usbNativePnpCalls == calls + 1);
}

/* A dispatch on another processor, counted on the tap before the removal
 * dropped its 1: the removal waits until it holds its own references. */
static SYS_TAP_EXTENSION *tapRacing;
static unsigned tapRaceWaits;

static void tapRaceFinish(PVOID event)
{
    SYS_TAP_EXTENSION *ext = tapRacing, *listed;
    if (!ext || event != &ext->Drained) return;
    for (listed = sysTaps; listed && listed != ext; listed = listed->Link) ;
    CHECK(!listed && ext->Retired && ext->Live == 1 && !ext->Drained.Signaled);
    CHECK(usbLower.References == 1 && !ext->Tap->Deleted);   /* the list's reference is still held */
    ObReferenceObject(ext->Tap);
    ObReferenceObject(ext->Next);
    sysTapRelease(ext);
    CHECK(ext->Drained.Signaled && !ext->Live);
    tapRacing = NULL;
    waitHook = NULL;
    ++tapRaceWaits;
}

static void checkUsbDeviceGone(void)
{
    SYS_DRIVER route = {0};
    SYS_ADAPTER adapter = {0};
    DRIVER_OBJECT usbDriver = {0};
    SYS_URB_TRANSFER control = {0};
    PDRIVER_DISPATCH saved = object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL];
    PDEVICE_OBJECT tap;
    SYS_TAP_EXTENSION *ext;
    IRP irp;
    unsigned calls, completions, locals, before = allocations, i;
#ifdef WKN6_TRACE
    size_t traceStart;
#endif

    usbDriver.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = usbLowerDispatch;
    usbLower.DriverObject = &usbDriver;
    usbLower.StackSize = 1;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = sysDispatch;
    route.Object = &object;
    route.Adapters = &adapter;
    route.Native.Dispatch[IRP_MJ_PNP] = usbNativePnp;
    adapter.Pdo = &pdo;
    adapter.Fdo = &fdo;
    sysDrivers = &route;

    /* A device on another bus keeps its native lower device outside the
     * trace builds. */
    usbHardwareIds = L"PCI\\VEN_14C3&DEV_7612\0";
    tap = sysTapFor(&pdo, &fdo, &usbLower);
#ifdef WKN6_TRACE
    CHECK(tap != &usbLower);
#else
    CHECK(tap == &usbLower && !usbLower.References);
#endif
    sysTapRemove(&pdo);
    CHECK(!usbLower.References && allocations == before);

    usbHardwareIds = L"USB\\VID_0E8D&PID_7612&REV_0100\0USB\\VID_0E8D&PID_7612\0";
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    CHECK(tap != &usbLower && usbLower.References == 1);
    ext = tap->DeviceExtension;
    CHECK(!ext->Gone && !ext->Surprised);

    /* The image's register read: a vendor control transfer. */
    control.Hdr.Length = sizeof(control);
    control.Hdr.Function = SYS_URB_CONTROL_TRANSFER;
    control.TransferBuffer = &usbLower;
    control.TransferBufferLength = usbExpectedBulkLength = 4;
    control.TransferFlags = usbExpectedBulkFlags = SYS_URB_IN;
    usbLowerStatus = STATUS_SUCCESS;
    calls = usbCalls;
    CHECK(sendUsb(tap, &irp, &control) == STATUS_SUCCESS && usbCalls == calls + 1);

    /* A device-gone answer with no surprise removal (a port reset's, say)
     * marks the tap but refuses nothing: the next URB still goes down. */
    usbLowerStatus = STATUS_DEVICE_NOT_CONNECTED;
    CHECK(sendUsb(tap, &irp, &control) == STATUS_DEVICE_NOT_CONNECTED && usbCalls == calls + 2);
    CHECK(ext->Gone && control.Hdr.Status == (LONG)SYS_USBD_DEVICE_GONE);
    CHECK(sendUsb(tap, &irp, &control) == STATUS_DEVICE_NOT_CONNECTED && usbCalls == calls + 3);
    /* A later success clears the mark. */
    usbLowerStatus = STATUS_SUCCESS;
    control.Hdr.Status = 0;
    CHECK(sendUsb(tap, &irp, &control) == STATUS_SUCCESS && usbCalls == calls + 4 && !ext->Gone);

    /* The surprise removal reaches the route at the FDO before the native
     * NDIS; while the stack still answers, URBs still go down. */
    sendUsbPnp(IRP_MN_SURPRISE_REMOVAL);
    CHECK(ext->Surprised && !ext->Gone);
    CHECK(sendUsb(tap, &irp, &control) == STATUS_SUCCESS && usbCalls == calls + 5);

    /* The image's halt reads a register until it answers. The native stack
     * fails the first read as gone; every later one fails at the tap, with
     * the native statuses, without reaching the stack. */
    usbLowerStatus = STATUS_DEVICE_NOT_CONNECTED;
    completions = usbCompletions;
    locals = usbLocalCompletions;
#ifdef WKN6_TRACE
    traceStart = traceLength;
#endif
    for (i = 0; i < 200; ++i) {
        control.Hdr.Status = 0;
        irp.IoStatus.Status = STATUS_SUCCESS;
        CHECK(sendUsb(tap, &irp, &control) == STATUS_DEVICE_NOT_CONNECTED);
        CHECK(irp.IoStatus.Status == STATUS_DEVICE_NOT_CONNECTED && !irp.IoStatus.Information &&
            control.Hdr.Status == (LONG)SYS_USBD_DEVICE_GONE);
    }
    CHECK(usbCalls == calls + 6 && usbCompletions == completions + 200 && usbLocalCompletions == locals);
    /* Every refusal releases what the dispatch took. */
    CHECK(usbLower.References == 1 && !tap->References && ext->Gone && ext->Surprised);
#ifdef WKN6_TRACE
    CHECK(strstr(traceLog + traceStart, "urb refused, device gone") != NULL);
#endif

    /* The removal retires the tap with nothing held. */
    sysTapRemove(&pdo);
    CHECK(tap->Deleted && !usbLower.References && !object.DeviceObject && allocations == before);

    /* The other order: the USBD status alone marks the tap gone, the
     * surprise removal then refuses at once, and a new start clears both. */
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    ext = tap->DeviceExtension;
    calls = usbCalls;
    usbLowerStatus = STATUS_INVALID_PARAMETER;
    usbGoneStatus = 1;
    CHECK(sendUsb(tap, &irp, &control) == STATUS_INVALID_PARAMETER && usbCalls == calls + 1 && ext->Gone);
    usbGoneStatus = 0;
    usbLowerStatus = STATUS_SUCCESS;
    sendUsbPnp(IRP_MN_SURPRISE_REMOVAL);
    CHECK(sendUsb(tap, &irp, &control) == STATUS_DEVICE_NOT_CONNECTED && usbCalls == calls + 1);
    sendUsbPnp(IRP_MN_START_DEVICE);
    CHECK(!ext->Gone && !ext->Surprised);
    control.Hdr.Status = 0;
    CHECK(sendUsb(tap, &irp, &control) == STATUS_SUCCESS && usbCalls == calls + 2);
    sysTapRemove(&pdo);
    CHECK(!usbLower.References && !object.DeviceObject && allocations == before);

    /* The dispatch finds its tap without the list, and a removal racing a
     * dispatch waits only for the references; the IRP that dispatch then
     * forwards completes after the removal and releases the last ones. */
    tap = sysTapFor(&pdo, &fdo, &usbLower);
    ext = tap->DeviceExtension;
    CHECK(ext->Live == 1 && sysTapReference(tap) == ext && ext->Live == 1);
    CHECK(tap->References == 1 && usbLower.References == 2);
    ObDereferenceObject(ext->Next);
    ObDereferenceObject(tap);
    InterlockedIncrement(&ext->Live);    /* the racing dispatch has passed its check of Retired */
    tapRacing = ext;
    waitHook = tapRaceFinish;
    sysTapRemove(&pdo);
    CHECK(tapRaceWaits == 1 && !waitHook && tap->Deleted && tap->References == 1 && usbLower.References == 1);
    CHECK(!sysTapReference(tap) && !ext->Live);
    calls = usbCalls;
    completions = usbCompletions;
    memset(&irp, 0, sizeof(irp));
    irp.StackCount = 2;
    irp.CurrentLocation = 3;
    irp.Current = &irp.Stack[2];
    {
        PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(&irp);
        stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
        stack->Parameters.DeviceIoControl.IoControlCode = SYS_URB_SUBMIT;
        stack->Parameters.Others.Argument1 = usbExpectedUrb = &control;
    }
    IoSetCompletionRoutine(&irp, usbUpperDone, NULL, TRUE, TRUE, TRUE);
    --irp.Current;                       /* as IoCallDriver gives it to the tap */
    --irp.CurrentLocation;
    irp.Current->DeviceObject = tap;
    usbLowerStatus = STATUS_SUCCESS;
    control.Hdr.Status = 0;
    CHECK(sysTapDispatch(tap, ext, &irp) == STATUS_SUCCESS);
    CHECK(usbCalls == calls + 1 && usbCompletions == completions + 1);
    CHECK(!usbLower.References && !object.DeviceObject && allocations == before);

    usbExpectedBulkLength = 8200;
    usbExpectedBulkFlags = 0;
    sysDrivers = NULL;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = saved;
}

#ifdef WKN6_TRACE
static void checkReceivePathTrace(void)
{
    WKN6_LINK_STATE link = {0};
    WKN6_STATUS_INDICATION ind = {0};
    WKN6_U32 filter = 9, media = 1;
    unsigned used, needed;
    size_t start = traceLength;

#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    WK6_REQUEST method = {0};
#endif

    CHECK(oid(NULL, WKN6_OID_GEN_CURRENT_PACKET_FILTER, (PVOID)(ULONG_PTR)1,
        sizeof(filter), &used, &needed, 1) == WKN6_STATUS_FAILURE);
    CHECK(!used && !needed && traceLength == start);
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    method.Lower.RequestType = WKN6_REQUEST_METHOD;
    method.Lower.Data.Method.Oid = WKN6_OID_GEN_MEDIA_CONNECT_STATUS;
    traceOidRequestResult(&method, WKN6_STATUS_SUCCESS);
    CHECK(traceLength == start);
#endif

    CHECK(native.SetInformationHandler(nativeContext, WKN6_OID_GEN_CURRENT_PACKET_FILTER,
        &filter, sizeof(filter), &used, &needed) == WKN6_STATUS_SUCCESS);
    CHECK(native.SetInformationHandler(nativeContext, WKN6_OID_802_3_MULTICAST_LIST,
        NULL, 0, &used, &needed) == WKN6_STATUS_SUCCESS);
    link.Header = makeHeader(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_LINK_STATE_1);
    link.MediaConnectState = WKN6_MEDIA_CONNECTED;
    ind.Header = makeHeader(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
    ind.StatusCode = WKN6_STATUS_LINK_STATE;
    ind.StatusBuffer = &link;
    ind.StatusBufferSize = sizeof(link);
    NdisMIndicateStatusEx(adapterHandle, &ind);
    CHECK(native.QueryInformationHandler(nativeContext, WKN6_OID_GEN_MEDIA_CONNECT_STATUS,
        &media, sizeof(media), &used, &needed) == WKN6_STATUS_SUCCESS);
    CHECK(media == 0);
    NdisMIndicateStatusEx(adapterHandle, &ind);
    link.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    NdisMIndicateStatusEx(adapterHandle, &ind);
    CHECK(strstr(traceLog + start, "oid filter set oid=0001010e value=00000009\n"));
#if defined(WK6_TRACE_OIDS) && !defined(WK6_INIT_TRACE)
    CHECK(strstr(traceLog + start, "oid legacy oid=0001010e type=00000001\n"));
    CHECK(strstr(traceLog + start, "oid filter complete oid=0001010e status=00000000\n"));
    CHECK(strstr(traceLog + start, "oid multicast oid=01010103 length=00000000\n"));
    CHECK(strstr(traceLog + start, "oid legacy oid=00010114 type=00000000\n"));
    CHECK(strstr(traceLog + start, "oid media result oid=00010114 state=00000000\n"));
#else
    CHECK(!strstr(traceLog + start, "oid legacy oid="));
    CHECK(!strstr(traceLog + start, "oid multicast oid="));
    CHECK(!strstr(traceLog + start, "oid filter complete oid="));
    CHECK(!strstr(traceLog + start, "oid media complete oid="));
    CHECK(!strstr(traceLog + start, "oid media result oid="));
#endif
    CHECK(strstr(traceLog + start, "status in code=40010017 action=00000002\n"));
    CHECK(strstr(traceLog + start, "status in code=40010017 action=00000001\n"));
    CHECK(strstr(traceLog + start, "status native code=4001000b irql=00000000\n"));
    CHECK(strstr(traceLog + start, "status native code=4001000c irql=00000000\n"));
}

#ifdef WKN6_NDIS50
static void checkUsbPipeTrace(void)
{
    struct {
        SYS_URB_CONFIG Config;
        SYS_USB_INTERFACE Second;
    } select = {0};
    SYS_USB_PIPE *pipe = &select.Config.Interface.Pipes[0];
    SYS_TAP_EXTENSION ext = {0};
    SYS_URB_TRANSFER transfer = {0};
    IRP irp = {0};
    unsigned i;
    size_t start = traceLength;

    select.Config.Hdr.Function = SYS_URB_SELECT_CONFIG;
    select.Config.Hdr.Length = sizeof(select);
    select.Config.Interface.Length = sizeof(select.Config.Interface);
    select.Config.Interface.NumberOfPipes = 1;
    select.Second.InterfaceNumber = 1;
    select.Second.Length = sizeof(select.Second);
    select.Second.NumberOfPipes = 1;
    pipe->MaximumTransferSize = 4096;
    select.Second.Pipes[0].MaximumTransferSize = 12288;
    sysTapPipes(&select.Config.Hdr, NULL);
    CHECK(strstr(traceLog + start, "urb select interface.pipe=00000000 limit=00001000\n") != NULL);
    CHECK(strstr(traceLog + start, "urb select interface.pipe=00010000 limit=00003000\n") != NULL);
    CHECK(pipe->MaximumTransferSize == 4096);

    start = traceLength;
    pipe->EndpointAddress = 8;
    pipe->MaximumPacketSize = 64;
    pipe->PipeHandle = (PVOID)(ULONG_PTR)0x1234;
    CHECK(sysTapCompleted(&ext, &irp, (SYS_URB_TRANSFER *)&select.Config) == STATUS_SUCCESS);
    CHECK(strstr(traceLog + start, "urb selected pipe=00001234 endpoint.packet=00080040\n") != NULL);
    CHECK(strstr(traceLog + start, "urb selected pipe=00001234 limit=00001000\n") != NULL);
    start = traceLength;
    irp.IoStatus.Status = STATUS_INVALID_PARAMETER;
    CHECK(sysTapCompleted(&ext, &irp, (SYS_URB_TRANSFER *)&select.Config) == STATUS_SUCCESS);
    CHECK(!strstr(traceLog + start, "urb selected"));

    start = traceLength;
    select.Config.Interface.NumberOfPipes = 2;
    sysTapPipes(&select.Config.Hdr, NULL);
    select.Config.Interface.NumberOfPipes = 1;
    select.Config.Hdr.Length = offsetof(SYS_URB_CONFIG, Interface) + sizeof(SYS_USB_INTERFACE) - 1;
    sysTapPipes(&select.Config.Hdr, NULL);
    CHECK(traceLength == start);

    transfer.Hdr.Length = sizeof(transfer);
    transfer.PipeHandle = pipe->PipeHandle;
    transfer.TransferBufferLength = 8200;
    transfer.TransferBufferMdl = (PMDL)(ULONG_PTR)1;
    sysTapBulkFields(&transfer);
    CHECK(strstr(traceLog + start, "urb bulk pipe=00001234 length=00002008\n") != NULL);
    CHECK(strstr(traceLog + start, "urb bulk flags=00000000 buffer.mdl=00000001\n") != NULL);
    start = traceLength;
    transfer.Hdr.Length = offsetof(SYS_URB_TRANSFER, TransferBufferMdl);
    sysTapBulkFields(&transfer);
    CHECK(traceLength == start);

    select.Config.Hdr.Length = sizeof(select);
    pipe->EndpointAddress = 0x81;
    pipe->PipeType = SYS_USB_PIPE_BULK;
    select.Second.Pipes[0].EndpointAddress = 0x83;
    select.Second.Pipes[0].PipeType = 3;  /* UsbdPipeTypeInterrupt, Windows 2000 DDK usbdi.h */
    select.Second.Pipes[0].PipeHandle = (PVOID)(ULONG_PTR)0x4321;
    irp.IoStatus.Status = STATUS_SUCCESS;
    CHECK(sysTapCompleted(&ext, &irp, (SYS_URB_TRANSFER *)&select.Config) == STATUS_SUCCESS);

    select.Second.NumberOfPipes = 2;
    CHECK(sysTapCompleted(&ext, &irp, (SYS_URB_TRANSFER *)&select.Config) == STATUS_SUCCESS);
    CHECK(ext.In[1].Pipe == pipe->PipeHandle && ext.In[1].Bulk &&
        ext.In[3].Pipe == select.Second.Pipes[0].PipeHandle && !ext.In[3].Bulk);
    select.Second.NumberOfPipes = 1;

    transfer.Hdr.Length = offsetof(SYS_URB_TRANSFER, PipeHandle);
    transfer.Hdr.Function = SYS_URB_BULK;
    sysTapTraceIn(&ext, &transfer, NULL);
    CHECK(!ext.In[0].Submits && !ext.In[1].Submits);

    transfer.Hdr.Length = sizeof(transfer);
    transfer.Hdr.Function = SYS_URB_BULK;
    transfer.TransferFlags = SYS_URB_IN;
    transfer.PipeHandle = select.Second.Pipes[0].PipeHandle;
    sysTapTraceIn(&ext, &transfer, NULL);
    CHECK(ext.In[3].Submits == 0 && ext.In[0].Submits == 0);
    transfer.PipeHandle = pipe->PipeHandle;
    start = traceLength;
    for (i = 0; i < 8; ++i) sysTapTraceIn(&ext, &transfer, NULL);
    for (i = 0; i < 7; ++i) sysTapTraceIn(&ext, &transfer, &irp);
    CHECK(traceLength == start);
    irp.IoStatus.Status = STATUS_INVALID_PARAMETER;
    transfer.Hdr.Status = (LONG)0x80000300UL;
    transfer.TransferBufferLength = 624;
    CHECK(sysTapCompleted(&ext, &irp, &transfer) == STATUS_SUCCESS);
    CHECK(strstr(traceLog + start, "ep=00000081 submit=00000008 complete=00000008 "
        "ntstatus=c000000d usbdstatus=80000300 bytes=00000270\n"));
    CHECK(sysTaps == NULL);
    ext.Pdo = &pdo;
    sysTaps = &ext;
    start = traceLength;
    sysTapTraceHalt(&pdo);
    CHECK(strstr(traceLog + start, "urb rx halt tap=00000000 ep=00000081 submit=00000008 complete=00000008"));
    CHECK(!strstr(traceLog + start, "ep=00000083"));
    select.Config.Hdr.Length = offsetof(SYS_URB_CONFIG, Interface);
    irp.IoStatus.Status = STATUS_SUCCESS;
    CHECK(sysTapCompleted(&ext, &irp, (SYS_URB_TRANSFER *)&select.Config) == STATUS_SUCCESS);
    CHECK(!ext.In[1].Pipe && !ext.In[1].Bulk && ext.In[1].Submits == 8 &&
        !ext.In[3].Pipe && !ext.In[3].Bulk);
    sysTaps = NULL;
}
#endif

static void checkUsbCompletionTrace(void)
{
    SYS_TAP_EXTENSION ext = {0};
    SYS_URB_TRANSFER urb = {0};
    IRP irp = {0};
    size_t start = traceLength;
    urb.Hdr.Function = SYS_URB_BULK;
    irp.PendingReturned = TRUE;
    CHECK(sysTapCompleted(&ext, &irp, &urb) == STATUS_SUCCESS && irp.MarkedPending);
    CHECK(!strstr(traceLog + start, "urb failure"));
#ifdef WK6_INIT_TRACE
    CHECK(strstr(traceLog + start, "ret USB URB function=00000009 status=00000000\n"));
#endif

    irp.IoStatus.Status = STATUS_INVALID_PARAMETER;
    urb.Hdr.Status = (LONG)0x80000300UL;  /* USBD_STATUS_INVALID_PARAMETER, 2000 DDK usbdi.h */
    CHECK(sysTapCompleted(&ext, &irp, &urb) == STATUS_SUCCESS);
    CHECK(strstr(traceLog + start,
        "urb failure ntstatus=c000000d usbdstatus=80000300\n") != NULL);
#ifdef WK6_INIT_TRACE
    CHECK(strstr(traceLog + start, "non-success USB URB function=00000009 NTSTATUS=c000000d\n"));
    CHECK(strstr(traceLog + start, "non-success USB URB function=00000009 USBD status=80000300\n"));
#endif
}
#endif

#ifdef WK6_INIT_TRACE
static VOID __stdcall traceTestMapFile(PNDIS_STATUS status, PVOID *buffer, PVOID file)
{
    *buffer = NULL;
    *status = file ? STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}

/* The vendor's allocations are traced with their length and tag, and a
 * refusal with its priority and the bytes granted before it. */
static void checkInitAllocationTrace(void)
{
    PVOID (WK6_API *alloc)(PVOID, WKN6_U32, WKN6_U32, int) = NULL;
    size_t start = traceLength;
    unsigned i;
    PVOID p;

    for (i = 0; i < WkN6ExportsCount; ++i)
        if (!strcmp(WkN6Exports[i].Name, "NdisAllocateMemoryWithTagPriority"))
            alloc = (PVOID (WK6_API *)(PVOID, WKN6_U32, WKN6_U32, int))WkN6Exports[i].Address;
    CHECK(alloc && alloc != (PVOID)NdisAllocateMemoryWithTagPriority);
    /* The traced entry returns what the direct call returns: memory the
     * caller can use on success, NULL on a refusal. */
    p = alloc(NULL, 0x30, 0x41424344, 16);
    CHECK(p != NULL);
    memset(p, 0x5a, 0x30);
    failAllocationTag = 0x45464748;
    CHECK(!NdisAllocateMemoryWithTagPriority(NULL, 0x123456, 0x45464748, 32));
    CHECK(!failAllocationTag && traceLength == start + strlen(
        "WKN6T: call NdisAllocateMemoryWithTagPriority length=00000030 tag=41424344\n"
        "WKN6T: ret NdisAllocateMemoryWithTagPriority present=00000001\n"));
    failAllocationTag = 0x45464748;
    CHECK(!alloc(NULL, 0x123456, 0x45464748, 32));
    CHECK(!failAllocationTag);
    CHECK(strstr(traceLog + start,
        "call NdisAllocateMemoryWithTagPriority length=00000030 tag=41424344\n"));
    CHECK(strstr(traceLog + start, "ret NdisAllocateMemoryWithTagPriority present=00000001\n"));
    CHECK(strstr(traceLog + start,
        "non-success NdisAllocateMemoryWithTagPriority length=00123456 priority=00000020\n"));
    CHECK(strstr(traceLog + start, "non-success NdisAllocateMemoryWithTagPriority tag=45464748 granted="));
    sysFreeMemoryWithTagPriority(NULL, p, 0x41424344);
}

/* Keyword names once per outcome, case-blind, never values; a full table
 * says so once. */
static void checkInitConfigTrace(void)
{
    static WCHAR upper[] = L"NumRxBuffers", lower[] = L"numrxbuffers", other[] = L"Other";
    UNICODE_STRING a = { sizeof(upper) - 2, sizeof(upper), upper };
    UNICODE_STRING b = { sizeof(lower) - 2, sizeof(lower), lower };
    UNICODE_STRING c = { sizeof(other) - 2, sizeof(other), other };
    NDIS_STATUS status = 0;
    PNDIS_CONFIGURATION_PARAMETER parameter = NULL;
    size_t start = traceLength;
    unsigned saved = sysConfigSeenCount, i;
    const char *p;
    int lines = 0;

    sysTraceConfigRead(&a, 0);
    sysTraceConfigRead(&b, 0);
    sysTraceConfigRead(&a, 1);
    sysTraceConfigRead(&b, 1);
    CHECK(!strcmp(traceLog + start,
        "WKN6T: config read failed keyword=NumRxBuffers\n"
        "WKN6T: config read ok keyword=NumRxBuffers\n"));
    /* Through the service: an unknown handle fails and is named once. */
    start = traceLength;
    sysReadConfiguration(&status, &parameter, (PVOID)&status, &c, NdisParameterInteger);
    sysReadConfiguration(&status, &parameter, (PVOID)&status, &c, NdisParameterInteger);
    CHECK(status != NDIS_STATUS_SUCCESS && !parameter);
    CHECK(!strcmp(traceLog + start, "WKN6T: config read failed keyword=Other\n"));
    /* A full table leaves names out with one line. */
    start = traceLength;
    sysConfigSeenCount = SYS_CONFIG_SEEN;
    sysTraceConfigRead(&c, 1);
    sysTraceConfigRead(&a, 1);
    for (p = traceLog + start; (p = strchr(p, '\n')) != NULL; ++p) ++lines;
    CHECK(lines == 1 && !strcmp(traceLog + start, "WKN6T: config read names left out\n"));
    for (i = saved + 3; i < SYS_CONFIG_SEEN; ++i) sysConfigSeen[i] = 0;
    sysConfigSeenCount = saved + 3;
    sysConfigDropped = 0;
}

static void checkInitImportTrace(void)
{
    static const WKPB_ENTRY names[] = { { "NdisMapFile", (PVOID)traceTestMapFile } };
    const WKPB_RESOLVER native = { "ndis.sys", names, 1, NULL, NULL };
    NDIS_STATUS status;
    PVOID buffer;
    size_t start = traceLength;
    VOID (__stdcall *map)(PNDIS_STATUS, PVOID *, PVOID);

    map = sysResolveImport((PVOID)&native, "ndis.sys", "NdisMapFile", 0);
    CHECK(map && map != traceTestMapFile);
    map(&status, &buffer, NULL);
    CHECK(status == STATUS_SUCCESS && !buffer);
    map(&status, &buffer, &status);
    CHECK(status == STATUS_INVALID_PARAMETER && !buffer);
    CHECK(strstr(traceLog + start, "call NdisMapFile status=00000000\n"));
    CHECK(strstr(traceLog + start, "ret NdisMapFile status=00000000\n"));
    CHECK(strstr(traceLog + start, "non-success NdisMapFile status=c000000d\n"));
    checkInitAllocationTrace();
    checkInitConfigTrace();
}
#endif

/* Record 0119, processor-counts amendment */
static VOID WK6_API fakeNdisCounts(PULONG idle, PULONG total, PULONG index)
{
    CHECK(idle && total && index);
    *idle = 41;
    *total = 65;
    *index = 2;
}

static PVOID nativeCountsResolver(PVOID context, const char *module,
    const char *name, unsigned ordinal)
{
    unsigned *lookups = context;
    CHECK(currentIrql == PASSIVE_LEVEL);
    CHECK(!ordinal && !strcmp(module, "ndis.sys"));
    CHECK(!strcmp(name, "NdisGetCurrentProcessorCounts"));
    ++*lookups;
    return (PVOID)fakeNdisCounts;
}

static void checkProcessorCounts(void)
{
    static const char name[] = "NdisGetCurrentProcessorCounts";
    const char *imports[] = { "NdisMRegisterMiniportDriver", name };
    unsigned lookups = 0;
    WKPB_RESOLVER native = { NULL, NULL, 0, nativeCountsResolver, &lookups }, route;
    WK6_PROCESSOR_COUNTS counts;
    ULONGLONG savedTicks = ticks;
    ULONG idle, total, index;

    CHECK(WkN6SysSelectResolver(imports, 2, &native, &route));
    CHECK(!route.Callback(route.Context, "ntoskrnl.exe", name, 0));
    counts = (WK6_PROCESSOR_COUNTS)route.Callback(route.Context, "ndis.sys", name, 0);
    CHECK(counts != NULL && counts != fakeNdisCounts);
    ticks = 156250 * (ULONGLONG)20 + 10;
    currentIrql = DISPATCH_LEVEL;
    counts(&idle, &total, &index);
    currentIrql = PASSIVE_LEVEL;
    CHECK(lookups == 1 && !exCountsLookups && !incrementLookups);
    CHECK(index == 2 && idle == 41 && total == 65);
    total = 0;
    counts(NULL, &total, NULL);
    CHECK(total == 65 && lookups == 1);

    native.Callback = NULL;
    haveExCounts = 1;
    CHECK(route.Callback(route.Context, "ndis.sys", name, 0) == (PVOID)counts);
    counts(&idle, &total, &index);
    CHECK(exCountsLookups == 1 && !incrementLookups);
    CHECK(index == 1 && idle == 16 && total == 33);

    haveExCounts = 0;
    haveCountsIncrement = 1;
    CHECK(route.Callback(route.Context, "ndis.sys", name, 0) == (PVOID)counts);
    counts(&idle, &total, &index);
    CHECK(exCountsLookups == 2 && incrementLookups == 1);
    CHECK(index == 0 && idle == 31 && total == 31);

    haveCountsIncrement = 0;
    CHECK(route.Callback(route.Context, "ndis.sys", name, 0) == (PVOID)counts);
    counts(&idle, &total, &index);
    CHECK(exCountsLookups == 3 && incrementLookups == 2);
    CHECK(index == 0 && idle == 20 && total == 20);
    ticks = savedTicks;
}

static VOID WK6_API fakeCpuUsage(PULONG usage)
{
    *usage = 63;
}

static void checkCpuUsage(void)
{
    typedef VOID (WK6_API *CPU_USAGE)(PULONG);
    static const char name[] = "NdisGetCurrentProcessorCpuUsage";
    const char *imports[] = { "NdisMRegisterMiniportDriver", name };
    const WKPB_ENTRY entries[] = { { name, (PVOID)fakeCpuUsage } };
    WKPB_RESOLVER native = { NULL, entries, 1, NULL, NULL }, route;
    static const KIRQL levels[] = { PASSIVE_LEVEL, DISPATCH_LEVEL };
    KIRQL savedIrql = currentIrql;
    unsigned i;

    CHECK(WkN6SysSelectResolver(imports, 2, &native, &route));
    CHECK(!route.Callback(route.Context, "ntoskrnl.exe", name, 0));
    for (i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
        CPU_USAGE cpuUsage;
        ULONG usage = 101;
        unsigned changes = irqlChanges;

        /* Count transitions so even a raise followed by a restore fails. */
        currentIrql = levels[i];
        native.Count = 1;
        cpuUsage = (CPU_USAGE)route.Callback(route.Context, "ndis.sys", name, 0);
        CHECK(cpuUsage == fakeCpuUsage);
        cpuUsage(&usage);
        CHECK(usage == 63 && currentIrql == levels[i] && irqlChanges == changes);

        native.Count = 0;
        cpuUsage = (CPU_USAGE)route.Callback(route.Context, "ndis.sys", name, 0);
        CHECK(cpuUsage && cpuUsage != fakeCpuUsage);
        cpuUsage(&usage);
        CHECK(usage == 0 && currentIrql == levels[i] && irqlChanges == changes);
    }
    currentIrql = savedIrql;
}

#ifndef WKN6_ROUTE_9X
static LONG WK6_API fakeCompareAnsi(PANSI_STRING a, PANSI_STRING b, BOOLEAN insensitive)
{
    CHECK(a->Length == 1 && b->Length == 1 && insensitive);
    return 31;
}

static LONG WK6_API fakeCompareUnicode(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{
    CHECK(a->Length == sizeof(WCHAR) && b->Length == sizeof(WCHAR) && !insensitive);
    return -27;
}

static NDIS_STATUS WK6_API fakeUpcaseUnicode(PUNICODE_STRING destination, PUNICODE_STRING source)
{
    CHECK(destination->MaximumLength == sizeof(WCHAR) && source->Buffer[0] == 'a');
    destination->Buffer[0] = 'A';
    destination->Length = sizeof(WCHAR);
    return STATUS_SUCCESS;
}

static void checkNativeCoverageStrings(void)
{
    typedef LONG (WK6_API *COMPARE_ANSI)(PANSI_STRING, PANSI_STRING, BOOLEAN);
    typedef LONG (WK6_API *COMPARE_UNICODE)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN);
    typedef NDIS_STATUS (WK6_API *UPCASE)(PUNICODE_STRING, PUNICODE_STRING);
    static const WKPB_ENTRY table[] = {
        {"NdisCompareAnsiString", (PVOID)fakeCompareAnsi},
        {"NdisCompareUnicodeString", (PVOID)fakeCompareUnicode},
        {"NdisUpcaseUnicodeString", (PVOID)fakeUpcaseUnicode}
    };
    static const char *const imports[] = {
        "NdisMRegisterMiniportDriver", "NdisCompareAnsiString",
        "NdisCompareUnicodeString", "NdisUpcaseUnicodeString"
    };
    WKPB_RESOLVER native = {NULL, table, sizeof(table) / sizeof(table[0]), NULL, NULL}, route;
    COMPARE_ANSI compareAnsi;
    COMPARE_UNICODE compareUnicode;
    UPCASE upcase;
    char byte = 'a';
    WCHAR from = 'a', to = 0;
    ANSI_STRING ansi = {1, 1, &byte};
    UNICODE_STRING source = {sizeof(WCHAR), sizeof(WCHAR), &from};
    UNICODE_STRING destination = {0, sizeof(WCHAR), &to};
    unsigned i;

    CHECK(WkN6SysSelectResolver(imports, sizeof(imports) / sizeof(imports[0]), NULL, &route));
    for (i = 1; i < sizeof(imports) / sizeof(imports[0]); ++i)
        CHECK(!route.Callback(route.Context, "ndis.sys", imports[i], 0));
    CHECK(WkN6SysSelectResolver(imports, sizeof(imports) / sizeof(imports[0]), &native, &route));
    compareAnsi = (COMPARE_ANSI)route.Callback(route.Context, "ndis.sys", imports[1], 0);
    compareUnicode = (COMPARE_UNICODE)route.Callback(route.Context, "ndis.sys", imports[2], 0);
    upcase = (UPCASE)route.Callback(route.Context, "ndis.sys", imports[3], 0);
    CHECK(compareAnsi == fakeCompareAnsi && compareAnsi(&ansi, &ansi, TRUE) == 31);
    CHECK(compareUnicode == fakeCompareUnicode && compareUnicode(&source, &source, FALSE) == -27);
    CHECK(upcase == fakeUpcaseUnicode && upcase(&destination, &source) == STATUS_SUCCESS);
    CHECK(to == 'A' && destination.Length == sizeof(WCHAR));
}
#endif

int main(void)
{
    checkLibraryImports();
    typedef WKN6_STATUS (*REGISTER)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    typedef WKN6_U32 (*VERSION)(void);
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = imageCharacteristics();
    const char *legacy[] = { "NdisMRegisterMiniport", "NdisGetVersion" };
    const char *modern[] = { "NdisGetVersion", "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER route;
    REGISTER reg;
    VERSION version;
    unsigned i;
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Vendor");
    object.DriverExtension = &extension;
    extension.AddDevice = vendorAdd;
    object.DriverUnload = vendorUnload;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
    fdo.DriverObject = vendorDevice.DriverObject = controlDevice.DriverObject = &object;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) lowerDriver.MajorFunction[i] = lowerFilterDispatch;
    lowerFilter.DriverObject = &lowerDriver;
    pdo.StackSize = 1;
    lowerFilter.StackSize = 2;
    pdo.AttachedDevice = &lowerFilter;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) upperDriver.MajorFunction[i] = upperFilterDispatch;
    upperFilter.DriverObject = &upperDriver;
    fdo.Flags = DO_POWER_INRUSH | DO_DIRECT_IO;
    fdo.Characteristics = 0x100;           /* FILE_DEVICE_SECURE_OPEN */
    fdo.DeviceType = 0x17;                 /* FILE_DEVICE_PHYSICAL_NETCARD */
#ifndef WKN6_NDIS50
    systemNdis = 0x00060000;
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_NOT_SUPPORTED);
    systemNdis = 0x00050002;
#endif
    {
        WK6_KERNEL conflictingKernel = sysKernel;
        CHECK(Wk6BindNbl(&conflictingKernel));
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_FAILURE);
        CHECK(kernel == &conflictingKernel && !beneath && !sysPacketPool);
        kernel = NULL;
    }
    {
        WK6_DRIVER blockingDriver;
        drivers = &blockingDriver;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_FAILURE);
        CHECK(!kernel && !beneath && !sysPacketPool);
        drivers = NULL;
    }
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
#ifdef WKN6_NDIS50
    checkUsbPipeQualification();
#endif
#ifndef WKN6_ROUTE_9X
    checkUsbDeviceGone();
#endif
#ifdef WKN6_TRACE
    checkUsbCompletionTrace();
#ifdef SYS_TAP_USB_QUALIFY
    checkUsbPipeTrace();
#endif
#endif
#ifdef WK6_INIT_TRACE
    checkInitImportTrace();
#endif
    CHECK(!WkN6SysSelectResolver(legacy, 2, NULL, &route));
    CHECK(WkN6SysSelectResolver(modern, 2, NULL, &route));
    CHECK(!route.Callback(route.Context, "other.sys", modern[1], 0));
    reg = (REGISTER)route.Callback(route.Context, "NDIS.SYS", modern[1], 0);
    version = (VERSION)route.Callback(route.Context, "ndis.sys", modern[0], 0);
    CHECK(reg && version && version() == 0x00060014);
    miniportTimerChecks(&route);
    easyNameChecks(&route);
    checkNdis51Names();
    lockDpcChecks(&route);
#ifndef WKN6_ROUTE_9X
    checkNativeCoverageStrings();
    checkNativeAbsentNames();
#endif
    derivedNameChecks(&route);
    withSetting = 1;
    setting = WKN6_LEVEL_60;
    CHECK(version() == 0x00060000);
    /* Admission is independent of the reported level (record 0085, section 3.9): the core tests a 6.20
     * registration under each setting; here the setting only changes what the image is told. */
    failSetupKey = 1;
    CHECK(version() == 0x00060014);
    failSetupKey = 0;
    setting = 123;
    CHECK(version() == 0x00060014);
    settingType = REG_DWORD - 1;
    setting = WKN6_LEVEL_60;
    CHECK(version() == 0x00060014);
    settingType = REG_DWORD;
    settingBytes = 2;
    CHECK(version() == 0x00060014);
    settingBytes = sizeof(setting);
    setting = WKN6_LEVEL_61;
    CHECK(version() == 0x00060001);
    setting = WKN6_LEVEL_620;
    WkN6SysReadSetup();
    currentIrql = DISPATCH_LEVEL;
    CHECK(version() == 0x00060014);
    currentIrql = PASSIVE_LEVEL;
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    savedDispatch = object.MajorFunction[IRP_MJ_DEVICE_CONTROL];
    savedAddDevice = extension.AddDevice;
    savedUnload = object.DriverUnload;
    object.MajorFunction[IRP_MJ_DEVICE_CONTROL] = lateDispatch;
    extension.AddDevice = lateAdd;
    object.DriverUnload = lateUnload;
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(sysDrivers->Vendor.Dispatch[IRP_MJ_DEVICE_CONTROL] == lateDispatch &&
        sysDrivers->Vendor.AddDevice == lateAdd && sysDrivers->Vendor.Unload == lateUnload);
    CHECK(registerCalls == 1 && driverHandle);
    irpDuringAttach = 1;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
    CHECK(addCalls == 1 && nativeAddCalls == 1 && vendorAddCalls == 1 && attachRefusals == 2);
    {
        /* The start watch: a filter of the route's driver attached directly above the native FDO, sized
         * by the attachment; the FDO sits on a lower filter that consumes a location of its own. */
        PDEVICE_OBJECT watch = watchOf() ? watchOf()->Self : NULL;
        CHECK(watch && fdo.AttachedDevice == watch && watch->DriverObject == &object && filterDevices == 1);
        CHECK(watchAttaches == 1);
        CHECK(watch->StackSize == fdo.StackSize + 1 && fdo.StackSize == lowerFilter.StackSize + 1);
        CHECK(watchOf()->Lower == &fdo && watchOf()->Adapter == sysDrivers->Adapters && sysDrivers->Adapters->Watched);
        CHECK(filterState(watch) == SYS_FILTER_ACTIVE && sysDrivers->Filters == 1 && sysFilterOf(watch) == watchOf());
        CHECK(!sysFilterOf(&fdo) && !sysFilterOf(&vendorDevice) && !sysFilterOf(&pdo));
        CHECK(!(watch->Flags & DO_DEVICE_INITIALIZING) && (watch->Flags & DO_POWER_INRUSH) &&
            watch->Characteristics == fdo.Characteristics && watch->DeviceType == fdo.DeviceType);
        /* An upper filter attaches above the watch afterwards. */
        upperLower = IoAttachDeviceToDeviceStack(&upperFilter, &fdo);
        CHECK(upperLower == watch && upperFilter.StackSize == watch->StackSize + 1);
    }
    dispatchIrp(&vendorDevice, IRP_MJ_DEVICE_CONTROL, 0);
    {
        PVOID control;
        CHECK(!registerControl(1));
        control = registerControl(0);
        dispatchIrp(&controlDevice, IRP_MJ_DEVICE_CONTROL, 0);
        CHECK(controlIrps == 1);
        pendingControlCall = sysControls;
        ++pendingControlCall->Calls;
        failControlDelete = 1;
        sysDeregisterDeviceEx(control);
        CHECK(sysControls && !sysControls->Removing && !nativeDeviceDeletes);
        CHECK(NdisGetDeviceReservedExtension(&controlDevice));
        dispatchIrp(&controlDevice, IRP_MJ_DEVICE_CONTROL, 0);
        CHECK(controlIrps == 2);
        failControlDelete = 0;
        CHECK(controlWaits == 1 && !pendingControlCall);
        sysDeregisterDeviceEx(control);
        CHECK(nativeDeviceDeletes == 1 && !sysControls);
        CHECK(object.MajorFunction[IRP_MJ_DEVICE_CONTROL] == sysDispatch);
    }
    keepConfiguration = 1;
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    keepConfiguration = 0;
    /* Initialize closed NDIS 5's handle before returning: the adapter's configuration is late. */
    CHECK(vendorIrps == 3 && lateDispatchCalls == 3 && lateAddCalls == 1 && nativeIrps == 1 && configOpens == 4 && configCloses == 4);
    /* the driver key, the two subkeys of checkConfiguration (closed) and the kept subkey */
    CHECK(keyOpens == 4 && keyCloses == 2);
    exerciseLateConfiguration();
    listHelperChecks(adapterHandle);
    CHECK(startDeviceCalls == 1 && belowStarts == 1);
    /* Power passes the watch: a system set starts the next power IRP before it goes down; a device set
     * only when it completes, inline or later. Other requests pass as they are. */
    powerStarts = 0;
    CHECK(sendPower(SystemPowerState) == STATUS_SUCCESS && nativePowerIrps == 1 && powerStarts == 1);
    CHECK(sendPower(DevicePowerState) == STATUS_SUCCESS && nativePowerIrps == 2 && powerStarts == 2);
    holdPower = 1;
    CHECK(sendPower(DevicePowerState) == STATUS_PENDING && nativePowerIrps == 3 && powerStarts == 2);
    completeHeldPower();
    CHECK(powerStarts == 3 && powerIrp.PendingReturned && watchOf()->RemoveLock.Count == 1);
    /* Wait-wake starts no next power IRP: NDIS can keep one pending below while others flow. */
    CHECK(sendPowerMinor(IRP_MN_WAIT_WAKE, SystemPowerState) == STATUS_SUCCESS && powerStarts == 3 &&
        nativePowerIrps == 4);
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_SYSTEM_CONTROL, 0) == STATUS_SUCCESS && nativeOtherIrps == 1);
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_SUCCESS && nativeOtherIrps == 2);
    CHECK(watchOf()->RemoveLock.Count == 1);
    /* A second start without a stop is refused before the native NDIS sees it. */
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
    CHECK(startDeviceCalls == 1 && nativeIrps == 1);
    {
        MDL mdl = { 0 };
        PVOID next;
        const WKN6_U8 *data;
        WKN6_U32 bytes;
        mdl.ByteCount = sizeof(frame);
        CHECK(!sysAllocateReceive(&lowerAdapter, &mdl, WKN6_ETHERNET_HEADER - 1,
            WKN6_STATUS_SUCCESS));
        /* An MDL a miniport has only allocated (no pages, no mapping) describes its byte count and a null
         * mapping; an MDL with locked pages whose mapping fails does not describe; a mapped one gives its address. */
        CHECK(sysDescribeMdl(&mdl, &next, &data, &bytes) && !data && bytes == sizeof(frame) && !next);
        mdl.MdlFlags = MDL_PAGES_LOCKED;
        CHECK(!sysDescribeMdl(&mdl, &next, &data, &bytes) && !data && bytes == sizeof(frame));
        mdl.MappedSystemVa = frame;
        CHECK(sysDescribeMdl(&mdl, &next, &data, &bytes) && data == frame && !next);
        mdl.MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
        CHECK(sysDescribeMdl(&mdl, &next, &data, &bytes) && data == frame && !next);
        /* A partial MDL of a locked, not nonpaged, source carries only MDL_PARTIAL: mapped on demand. */
        mdl.MdlFlags = MDL_PARTIAL;
        CHECK(sysDescribeMdl(&mdl, &next, &data, &bytes) && data == frame && !next);
        mdl.MappedSystemVa = NULL;
        CHECK(!sysDescribeMdl(&mdl, &next, &data, &bytes) && !data);
    }
    {
        /* Skipped locked and partial MDLs need neither a mapping nor mappable pages. */
        UCHAR target[4] = { 0 };
        MDL leadingSource = { 0 }, leadingTarget = { 0 }, empty = { 0 };
        MDL sourceMdl = { 0 }, targetMdl = { 0 };
        WKN6_NET_BUFFER source = { 0 }, destination = { 0 };
        WKN6_U32 copied;
        unsigned maps = mdlMaps;
        leadingSource.MdlFlags = MDL_PAGES_LOCKED;
        leadingSource.ByteCount = 4;
        leadingSource.Next = &empty;
        empty.MdlFlags = MDL_PAGES_LOCKED;
        empty.MappedSystemVa = frame;
        empty.Next = &sourceMdl;
        sourceMdl.MdlFlags = MDL_PAGES_LOCKED;
        sourceMdl.MappedSystemVa = frame;
        sourceMdl.ByteCount = sizeof(target);
        leadingTarget.MdlFlags = MDL_PARTIAL;
        leadingTarget.ByteCount = 2;
        leadingTarget.Next = &targetMdl;
        targetMdl.MdlFlags = MDL_PAGES_LOCKED;
        targetMdl.MappedSystemVa = target;
        targetMdl.ByteCount = sizeof(target);
        source.CurrentMdl = &leadingSource;
        source.CurrentMdlOffset = 1;
        source.DataLength = 7;
        destination.CurrentMdl = &leadingTarget;
        destination.DataLength = 6;
        CHECK(NdisCopyFromNetBufferToNetBuffer(&destination, 2, sizeof(target), &source, 3, &copied) ==
            WKN6_STATUS_SUCCESS && copied == sizeof(target));
        CHECK(mdlMaps == maps + 2 && !memcmp(target, frame, sizeof(target)));
    }
    {
        /* After Initialize the adapter's configuration is late (exerciseLateConfiguration): a late
         * subkey whose upper record cannot be allocated closes its key and keeps nothing. */
        PVOID opened = openLate(adapterHandle), child;
        UNICODE_STRING name;
        NDIS_STATUS status;
        unsigned closes = keyCloses, before = allocations;
        CHECK(opened);
        RtlInitUnicodeString(&name, L"Sub");
        failAllocationTag = WK6_NBL_TAG;
        sysOpenKeyByName(&status, opened, &name, &child);
        CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && !child && keyCloses == closes + 1);
        CHECK(allocations == before);
        failAllocationTag = WK6_NBL_TAG;
        memset(&name, 0, sizeof(name));
        sysOpenKeyByIndex(&status, opened, 0, &name, &child);
        CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && !child && keyCloses == closes + 2);
        CHECK(allocations == before && !name.Buffer && !name.Length);
        Wk6CloseConfiguration(opened);
        CHECK(keyCloses == closes + 2);         /* an upper open has no key of its own */
    }
    checkConfiguration(driverHandle);
    exercisePacketsAndOids();
#ifdef WKN6_TRACE
    checkReceivePathTrace();
#endif
    exerciseTimerReference();
    exerciseAsync();
    inShutdown = 1;
#ifdef WKN6_NDIS50
    CHECK(nativeShutdown && shutdownContext == nativeContext);
    nativeShutdown(shutdownContext);
    currentIrql = DISPATCH_LEVEL;
    nativeShutdown(shutdownContext);
    currentIrql = DISPATCH_LEVEL + 1;
    nativeShutdown(shutdownContext);
#else
    native.AdapterShutdownHandler(nativeContext);
    currentIrql = DISPATCH_LEVEL;
    native.AdapterShutdownHandler(nativeContext);
    currentIrql = DISPATCH_LEVEL + 1;
    native.AdapterShutdownHandler(nativeContext);
#endif
    currentIrql = PASSIVE_LEVEL;
    inShutdown = 0;
    CHECK(shutdownCalls == 3);
#ifdef WKN6_ROUTE_9X
    CHECK(stallQuietSets == 3 && !stallQuietNow);
#endif

    /* Native power Halt/Initialize has no intervening PnP START. */
    failStop = 1;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_STOP_DEVICE) == STATUS_UNSUCCESSFUL);
    failStop = 0;
    {
        /* Halt with the OID drain still queued: halt detaches it, the queued
         * request is retired with no completion to the native NDIS, which
         * waits for none once it has called the halt (record 0119, amendment
         * "Requests at the lower halt"), and the detached item later runs,
         * touches no adapter and frees itself with its I/O work item. */
        WKN6_U32 first = 39, second = 39;
        unsigned firstUsed, firstNeeded, secondUsed, secondNeeded, frees, sets, hangs = hangCalls;
        PIO_WORKITEM hangWork, oidWork;
        KIRQL saved = currentIrql;
        /* A hang check queued before the halt goes on the loader's device (an
         * I/O work item that holds the image), not an executive item; it runs
         * after the halt without calling the image and frees itself. */
        currentIrql = DISPATCH_LEVEL;
        frees = ioWorkFrees;
        failWorkItem = 1;                 /* no item: this check is skipped, nothing kept */
        CHECK(!native.CheckForHangHandler(nativeContext) && !queuedWork && !queuedWorkItem);
        CHECK(!failWorkItem && ioWorkFrees == frees && !((WK6_ADAPTER *)adapterHandle)->HangWork);
        CHECK(!native.CheckForHangHandler(nativeContext));
        currentIrql = saved;
        CHECK(queuedWork && !queuedWorkItem && queuedWork->Device == &vendorDevice);
        hangWork = queuedWork;
        queuedWork = NULL;
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &first, sizeof(first),
            &firstUsed, &firstNeeded) == WKN6_STATUS_PENDING && pendingOid);
        CHECK(native.SetInformationHandler(nativeContext, TEST_OID, &second, sizeof(second),
            &secondUsed, &secondNeeded) == WKN6_STATUS_PENDING);
        sets = setDone;
        abortedSetAllowed = 1;
        NdisMOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_SUCCESS);
        pendingOid = NULL;
        CHECK(setDone == sets + 1 && queuedWork && !queuedWorkItem);
        /* Hold the OID worker so the fake executor can deliver the
         * image's work while the halt handler runs. */
        oidWork = queuedWork;
        queuedWork = NULL;
        haltTimerTest = 1;
        haltNative();
        CHECK(haltDrainWaits == 1 && !haltTimer && !haltWork && !queuedWork && !armedTimer);
        CHECK(setDone == sets + 1 && !pendingOid);
        queuedWork = oidWork;
        frees = ioWorkFrees;
        runQueuedWork();
        CHECK(ioWorkFrees == frees + 1 && !pendingOid && setDone == sets + 1);
        queuedWork = hangWork;
        runQueuedWork();
        CHECK(ioWorkFrees == frees + 2 && hangCalls == hangs);
        abortedSetAllowed = 0;
    }
    CHECK(haltCalls == 1 && lastHalt == WKN6_HALT_DEINITIALIZED && !removeCalls);
    {
        unsigned timersBefore = timerCalls, workBefore = workCalls;
        LONG pinned = fdo.References + vendorDevice.References;
        unsigned refs = drivers->Refs, afterInitialize;
        SYS_TIMER *timer;
        failAsyncInitialize = 1;
        CHECK(initializeNative() == WKN6_STATUS_FAILURE && !nativeContext && haltCalls == 1);
        failAsyncInitialize = 0;
        CHECK(adapters && !adapters->Refs && !adapters->Lower && !adapters->Signature);
        CHECK(failedStartDpc && queuedWork && drivers->Refs == refs + 2 && fdo.References + vendorDevice.References == pinned + 3);
        timer = failedStartDpc->DeferredContext;
        CHECK(timer->References == 2);
        afterInitialize = allocations;
        runQueuedWork();
        CHECK(workCalls == workBefore && queuedWork && allocations == afterInitialize);
        runQueuedWork();
        CHECK(drivers->Refs == refs + 1 && fdo.References + vendorDevice.References == pinned + 1);
        afterInitialize = allocations;
        runFailedStartDpc();
        CHECK(timerCalls == timersBefore && queuedWork && timer->References == 1 &&
            allocations == afterInitialize && drivers->Refs == refs + 1);
        runQueuedWork();
        CHECK(drivers->Refs == refs && fdo.References + vendorDevice.References == pinned && !asyncHandles && !asyncRetiring);
    }
    failImageInitialize = 1;
    keepConfiguration = 1;
    /* The core keeps the PnP device record (and the AddDevice context) across a failed initialize. */
    CHECK(initializeNative() == WKN6_STATUS_FAILURE && adapters && !adapters->Lower && adapters->Added &&
        !adapters->Next && !removeCalls);
    failImageInitialize = 0;
    keepConfiguration = 0;
    {
        /* An open the image kept across its failed Initialize: NDIS's handle was closed inside it, the
         * open is late on the driver key and frees the adapter's configuration with it. */
        SYS_CONFIGURATION *view = ((WK6_CONFIGURATION *)keptConfiguration)->Lower;
        NDIS_CONFIGURATION_PARAMETER *parameter;
        NDIS_STATUS status;
        UNICODE_STRING name;
        unsigned keyed = keyCloses;
        CHECK(view->Root && !view->Root->Native && view->Root->Late && view->Root->Key == &driverKey);
        RtlInitUnicodeString(&name, L"RFOff");
        sysReadConfiguration(&status, &parameter, keptConfiguration, &name, NdisParameterInteger);
        CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 1234);
        Wk6CloseConfiguration(keptConfiguration);
        keptConfiguration = NULL;
        CHECK(keyCloses == keyed + 1);
    }
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS && addCalls == 1 && !removeCalls);

    pendingStop = 1;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_STOP_DEVICE) == STATUS_PENDING);
    pendingStop = 0;
    {
        /* Record 0118: a timer callback still running in the image holds the
         * halt's return to the native NDIS until it ends. */
        unsigned before = delays;
        sysTimerCallbacks = 1;
        haltNative();
        CHECK(delays == before + 1 && !sysTimerCallbacks);
    }
    CHECK(haltCalls == 2 && lastHalt == WK6_HALT_STOPPED && !removeCalls);
    /* Between a stop and the next start the image sees the filter request after the device below: a bus that leaves STATUS_NOT_SUPPORTED, a
     * bus that answers, a bus failure (the image is not called) and an image refusal (the bus answer stands). */
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == STATUS_SUCCESS);
    CHECK(busFilterCalls == 1 && filterCalls == 1);
    busFilterStatus = STATUS_SUCCESS;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == STATUS_SUCCESS);
    CHECK(busFilterCalls == 2 && filterCalls == 2);
    busPending = 1;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == STATUS_SUCCESS);
    busPending = 0;
    CHECK(!deferredFilter);
    CHECK(busFilterCalls == 3 && filterCalls == 3);
    busFilterCalls = filterCalls = 2;
    busFilterStatus = STATUS_INSUFFICIENT_RESOURCES;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) ==
        STATUS_INSUFFICIENT_RESOURCES);
    CHECK(busFilterCalls == 3 && filterCalls == 2);
    busFilterStatus = STATUS_SUCCESS;
    filterStatus = WKN6_STATUS_FAILURE;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == STATUS_SUCCESS);
    CHECK(busFilterCalls == 4 && filterCalls == 3);
    filterStatus = WKN6_STATUS_SUCCESS;
    busFilterStatus = STATUS_NOT_SUPPORTED;
    {
        /* Without the handler the request keeps the native path. */
        unsigned before = nativeIrps;
        WKN6_PNP_IRP_HANDLER saved = drivers->Pnp.FilterResourceRequirements;
        drivers->Pnp.FilterResourceRequirements = NULL;
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS);
        CHECK(busFilterCalls == 4 && filterCalls == 3 && nativeIrps == before + 1);
        drivers->Pnp.FilterResourceRequirements = saved;
    }
    /* After the stop: the image refuses a start (native NDIS not called), then takes the next one. */
    startDeviceStatus = WKN6_STATUS_RESOURCES;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(startDeviceCalls == 2 && !nativeContext);
    startDeviceStatus = WKN6_STATUS_SUCCESS;
    /* A start the native NDIS keeps pending is counted by its final status, not by initialization:
     * an adapter initialized under a start that then fails leaves the cycle open for the retry. */
    driverRefs = drivers->Refs;
    CHECK(issueHeldStart() == STATUS_PENDING);
    CHECK(drivers->Refs == driverRefs + 1); /* held by the start watch */
    CHECK(startDeviceCalls == 3 && !nativeContext && adapters->StartSeen && watchOf()->StartDriver);
    /* A start while the watch is held fails before the image or the native NDIS sees it. */
    {
        unsigned irps = nativeIrps;
        CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
        CHECK(startDeviceCalls == 3 && nativeIrps == irps && drivers->Refs == driverRefs + 1);
    }
    /* A start that reaches the FDO without passing the watch cannot be watched and fails there. */
    {
        IRP direct;
        unsigned irps = nativeIrps;
        memset(&direct, 0, sizeof(direct));
        direct.StackCount = direct.CurrentLocation = fdo.StackSize;
        direct.Current = &direct.Stack[fdo.StackSize - 1];
        direct.Current->MajorFunction = IRP_MJ_PNP;
        direct.Current->MinorFunction = IRP_MN_START_DEVICE;
        sysDrivers->Adapters->Watched = 0;
        CHECK(sysDispatch(&fdo, &direct) == STATUS_UNSUCCESSFUL);
        sysDrivers->Adapters->Watched = 1;
        CHECK(startDeviceCalls == 3 && nativeIrps == irps);
    }
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS && nativeContext);
    completeHeldStart(STATUS_UNSUCCESSFUL);
    CHECK(!adapters->StartSeen && !watchOf()->StartDriver && drivers->Refs == driverRefs);
    haltNative();
    /* A resource filter request between the failed start and its retry. */
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == STATUS_SUCCESS);
    CHECK(filterCalls == 4);
    /* The retry reaches the image; it completes with success while no adapter is initialized, and the
     * start stays counted: a second start is refused before the image. */
    CHECK(issueHeldStart() == STATUS_PENDING);
    CHECK(startDeviceCalls == 4 && adapters->StartSeen);
    completeHeldStart(STATUS_SUCCESS);
    CHECK(!nativeContext && adapters->StartSeen && drivers->Refs == driverRefs);
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
    CHECK(startDeviceCalls == 4);
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
    CHECK(addCalls == 1 && nativeContext && adapters->StartSeen);
    /* While the watch is still in its PnP stack, a deregistration is refused (nothing deleted). */
    {
        /* Refused before the route closes: no wait on the route's calls (one is held here), so the
         * native teardown is never shut out by a close that is then undone. */
        unsigned deletes = nativeDeviceDeletes, waits = routeWaits;
        pendingRouteCall = sysDrivers;
        ++pendingRouteCall->Calls;
        sysDeregisterMiniportDriver(driverHandle);
        CHECK(drivers && sysDrivers && !sysDrivers->Closing && sysDrivers->Filters == 1 && nativeDeviceDeletes == deletes);
        CHECK(routeWaits == waits && pendingRouteCall == sysDrivers);
        pendingRouteCall = NULL;
        sysDropCall(sysDrivers);
    }
    /* A device power IRP still below when the removal arrives: the removal waits for it on the remove
     * lock (the fake completes it there) before the watch detaches. */
    holdPower = 1;
    powerStarts = 0;
    CHECK(sendPower(DevicePowerState) == STATUS_PENDING && heldPower && !powerStarts);
    heldDevice = watchOf()->Self;        /* a requester still holds a reference on the watch */
#ifdef WKN6_NDIS50
    /* Record 0118: 2000's NDIS 5.0 sends no surprise notification; the route
     * marks the adapter at the FDO, so the halt at the removal is notified
     * first and is the surprise-removed one. */
    /* A stop pending when the device goes: the surprise outranks it. The
     * image hears of it at the request, before the native NDIS 5.0 sees it,
     * inside the route calls of the watch and the FDO; once only. */
    sysDrivers->Adapters->StopRequested = 1;
    surpriseRouteCalls = 2;
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_SURPRISE_REMOVAL);
    surpriseRouteCalls = 1;
    CHECK(surpriseCalls == 1 && haltCalls == 3);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(surpriseCalls == 1 && haltCalls == 4 &&
        lastHalt == WKN6_HALT_SURPRISE_REMOVED && removeCalls == 1);
    CHECK(filterDevices == 1 && heldDevice->Deleted && !fdo.AttachedDevice &&
        filterState(heldDevice) == SYS_FILTER_REMOVED && !sysDrivers->Filters && !watchOf());
    CHECK(!heldPower && powerStarts == 1 && !upperLower);
    lateRequestToRemovedWatch();
#else
    native.PnPEventNotifyHandler(nativeContext, NdisDevicePnPEventSurpriseRemoved, NULL, 0);
    CHECK(surpriseCalls == 1);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(haltCalls == 4 && lastHalt == WKN6_HALT_SURPRISE_REMOVED && removeCalls == 1);
    CHECK(filterDevices == 1 && heldDevice->Deleted && !fdo.AttachedDevice &&
        filterState(heldDevice) == SYS_FILTER_REMOVED && !sysDrivers->Filters && !watchOf());
    CHECK(!heldPower && powerStarts == 1 && !upperLower);
    lateRequestToRemovedWatch();
#endif
    keepImagesChecked = 1;
    controlAtUnload = registerControl(0);
    object.DriverUnload(&object);
    CHECK(!sysKeepImages && WkN6SysStop());
    keepImagesChecked = 0;
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    checkProcessorCounts();
    checkCpuUsage();
    CHECK(nativeUnloads == 1 && upperUnloads == 1 && vendorUnloads == 1 && nativeDeviceDeletes == 2);
    CHECK(lateUnloadCalls == 1 && object.DriverUnload == lateUnload);
    object.MajorFunction[IRP_MJ_DEVICE_CONTROL] = vendorDispatch;
    extension.AddDevice = vendorAdd;
    object.DriverUnload = vendorUnload;
    expectRestored();

    failWrapper = 1;
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_RESOURCES);
    CHECK(!driverHandle && !sysDrivers && terminated == 0);
    expectRestored();
    /* MiniportSetOptions allocated a timer and a work item on the driver handle; no wrapper exists. */
    {
        unsigned before = allocations;
        allocateInOptions = 1;
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_RESOURCES);
        allocateInOptions = 0;
        CHECK(!driverHandle && !sysDrivers && !drivers && !asyncHandles && !asyncRetiring && allocations == before);
        expectRestored();
    }
    failWrapper = 0;
#ifdef WKN6_NDIS50
    CHECK(sysRegisterMiniport(NULL, NULL, sizeof(WKN_CHARS)) == WKN6_STATUS_BAD_CHARACTERISTICS);
#endif
    CHECK(sysRegisterMiniport(NULL, NULL, offsetof(WKN_CHARS, CancelSendPacketsHandler)) ==
        WKN6_STATUS_FAILURE);
    failRegistration = 1;
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_FAILURE);
    CHECK(!driverHandle && terminated == 1);
    expectRestored();
    failRegistration = 0;
#ifdef WKN6_TRACE
    assert(strstr(traceLog, "WKN6T: fail WkN6SysStart core-bind status=c0000001\n"));
    assert(strstr(traceLog, "WKN6T: fail sysFindDriver wrapper-lookup status=c0000001\n"));
    assert(strstr(traceLog, "WKN6T: fail sysRegisterMiniport no-driver status=c0000001\n"));
    assert(strstr(traceLog, "WKN6T: fail sysRegisterMiniport native-refused status=c0000001\n"));
    assert(strstr(traceLog, "WKN6T: fail sysInitializeWrapper native-refused status=c000009a\n"));
    /* The shared core's send, OID and status sites trace through the route's line writer. */
    assert(strstr(traceLog, "WKN6T: tx in n=00000001 state.irql.lists="));
    assert(strstr(traceLog, "WKN6T: tx to miniport first="));
    assert(strstr(traceLog, "WKN6T: tx nbl done list="));
    assert(strstr(traceLog, "WKN6T: tx 5.1 done packet="));
    assert(strstr(traceLog, "WKN6T: oid call oid="));
    assert(strstr(traceLog, "WKN6T: restart call state="));
    assert(strstr(traceLog, "WKN6T: Restart return status=00000000 irql=00000000\n"));
    assert(strstr(traceLog, "WKN6T: InitializeEx return status=00000000 irql=00000000\n"));
#endif
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(registerControl(0) != NULL);
    {
        /* Withdrawal starting between the owner reference and publication: nothing is published. */
        WK6_TIMER_CHARACTERISTICS chars;
        PVOID timer = &chars;
        unsigned before = allocations;
        chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
        chars.AllocationTag = SYS_TAG;
        chars.TimerFunction = timerCallback;
        chars.FunctionContext = &vendorContext;
        closeDuringAllocation = 1;
        CHECK(NdisAllocateTimerObject(driverHandle, &chars, &timer) == WKN6_STATUS_FAILURE && !timer);
        drivers->Closing = FALSE;
        CHECK(!NdisAllocateIoWorkItem(driverHandle));
        drivers->Closing = FALSE;
        closeDuringAllocation = 0;
        CHECK(!asyncHandles && !asyncRetiring && allocations == before && drivers->Refs == 0);
    }
    allocateDriverObjects(driverHandle);
    WkN6SysDriverEntryComplete(&object, STATUS_UNSUCCESSFUL);
    CHECK(nativeUnloads == 2 && upperUnloads == 1 && vendorUnloads == 1 && nativeDeviceDeletes == 3);
    CHECK(!sysDrivers && !drivers && !asyncHandles && !asyncRetiring);
    CHECK(WkN6SysStop() && !sysPacketPool && !sysWorkDevice && !allocations);
    expectRestored();
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);

    /* The native unload halting a device still present (no PnP removal): an image without
     * MiniportStartDevice, so no start watch keeps the deregistration back. */
    withoutStartDevice = 1;
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    withoutStartDevice = 0;
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && !sysDrivers->Filters);
    failDriverKey = 1;                       /* an adapter whose driver key cannot be opened */
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    failDriverKey = 0;
    pendingRouteCall = sysDrivers;
    ++pendingRouteCall->Calls;
    haltOnNativeUnload = 1;
    sysDeregisterMiniportDriver(driverHandle);
    sysDeregisterMiniportDriver(driverHandle);
    Wk6DriverEntryFailed(&object);
    CHECK(routeWaits == 1 && !pendingRouteCall && haltCalls == 5 && nativeUnloads == 3);
    CHECK(removeCalls == 2);
    expectRestored();
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(registerControl(0) != NULL);
    haltOnNativeUnload = 0;
    failControlDelete = 1;
    allocateDriverObjects(driverHandle);
    WkN6SysDriverEntryComplete(&object, STATUS_UNSUCCESSFUL);
    /* The control device outlives the withdrawal; the driver's timer and work item do not. */
    CHECK(!asyncHandles && !asyncRetiring);
    CHECK(!WkN6SysStop() && driverReferences == 1 && nativeUnloads == 3 &&
        sysControls && sysPacketPool);
    failControlDelete = 0;
    CHECK(WkN6SysStop() && !driverReferences && nativeUnloads == 4 && nativeDeviceDeletes == 4);
    expectRestored();
    CHECK(!allocations && !sysDrivers && !sysPacketPool && configOpens == configCloses && keyOpens == keyCloses && rawOpens == rawCloses && !keyObjectRefs);
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    failImageAdd = 1;
    CHECK(!NT_SUCCESS(extension.AddDevice(&object, &pdo)));
    CHECK(!sysDrivers->Adapters && !adapters && !lowerFilter.AttachedDevice && removeCalls == 2);
    failImageAdd = 0;
    failVendorAdd = 1;
    CHECK(!NT_SUCCESS(extension.AddDevice(&object, &pdo)));
    CHECK(!sysDrivers->Adapters && !adapters && !lowerFilter.AttachedDevice && removeCalls == 3);
    failVendorAdd = 0;
    failNativeAdd = 1;
    CHECK(!NT_SUCCESS(extension.AddDevice(&object, &pdo)));
    CHECK(!sysDrivers->Adapters && !adapters && !lowerFilter.AttachedDevice && removeCalls == 4);
    failNativeAdd = 0;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
    failConfiguration = 1;
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
    CHECK(initializeNative() == WKN6_STATUS_FAILURE);
    haltNative();
    failConfiguration = 0;
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS && sysDrivers->Filters == 1);
    {
        /* The route closing (a deregistration's close or a withdrawal in progress) while an initialized
         * adapter is still in its stack: the native teardown is still admitted. The power set reaches
         * the native FDO; the removal through the watch halts the adapter (dropping the driver
         * reference it holds), removes it and takes the watch down. */
        unsigned halts = haltCalls, natives = nativePowerIrps;
        sysDrivers->Closing = 1;
        CHECK(sendPower(DevicePowerState) == STATUS_SUCCESS && nativePowerIrps == natives + 1);
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        CHECK(haltCalls == halts + 1 && drivers->Refs == 0 && !sysDrivers->Filters);
        sysDrivers->Closing = 0;
    }
    CHECK(!sysDrivers->Adapters && !adapters && !lowerFilter.AttachedDevice && removeCalls == 5 && !filterDevices);
    sysDeregisterMiniportDriver(driverHandle);
    CHECK(WkN6SysStop() && !allocations && configOpens == configCloses && keyOpens == keyCloses && rawOpens == rawCloses && !keyObjectRefs);
    expectRestored();

    /* The last removal running while a system unload drains the route's calls: the unload finds
     * nothing left and finishes inline (nothing deferred, no work item). */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && sysDrivers->Filters == 1);
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
    {
        unsigned unloads = nativeUnloads, halts = haltCalls, uppers = upperUnloads, vendors = vendorUnloads;
        removeDuringUnloadDrain = sysDrivers;
        ++sysDrivers->Calls;
        object.DriverUnload(&object);
        CHECK(!removeDuringUnloadDrain && haltCalls == halts + 1 && !queuedWork && !driverReferences);
        CHECK(upperUnloads == uppers + 1 && vendorUnloads == vendors + 1 && nativeUnloads == unloads + 1);
        CHECK(!sysDrivers && !drivers && !filterDevices);
    }
    CHECK(WkN6SysStop() && !allocations && configOpens == configCloses && keyOpens == keyCloses && rawOpens == rawCloses && !keyObjectRefs);
    object.DriverUnload = vendorUnload;
    expectRestored();

    /* A system unload before the adapter's halt: the whole tail waits (both vendor unload entries and
     * the deregistration). The removal is still admitted; the call that leaves nothing behind claims
     * the finalizer, which runs from a work item at PASSIVE_LEVEL after the halt. A requester still
     * holding the removed watch keeps the route's withdrawal (and its dispatch) until it lets go. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && sysDrivers->Filters == 1);
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
    {
        unsigned unloads = nativeUnloads, halts = haltCalls, uppers = upperUnloads, vendors = vendorUnloads;
        object.DriverUnload(&object);
        CHECK(sysDrivers && sysDrivers->UnloadPending && !sysDrivers->Finalizing && drivers && driverReferences == 1);
        CHECK(upperUnloads == uppers && vendorUnloads == vendors && nativeUnloads == unloads && haltCalls == halts);
        CHECK(!queuedWork && !WkN6SysStop());     /* stop cannot finish it while the adapter is present */
        heldDevice = watchOf()->Self;
#ifndef WKN6_NDIS50
        {
            /* The adapter is unplugged while the unload waits: the native surprise notification
             * still reaches the core, holding a route call while it is delivered, and the halt
             * that follows is the surprise-removed one. */
            unsigned surprises = surpriseCalls;
            native.PnPEventNotifyHandler(nativeContext, NdisDevicePnPEventSurpriseRemoved, NULL, 0);
            CHECK(surpriseCalls == surprises + 1 && sysDrivers->Calls == 0 && !queuedWork);
        }
#endif
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
#ifndef WKN6_NDIS50
        CHECK(lastHalt == WKN6_HALT_SURPRISE_REMOVED);
#endif
        CHECK(haltCalls == halts + 1 && queuedWork && sysDrivers->Finalizing);
        CHECK(upperUnloads == uppers && vendorUnloads == vendors && nativeUnloads == unloads);
        runQueuedWork();
        CHECK(upperUnloads == uppers + 1 && vendorUnloads == vendors + 1);
#ifndef WKN6_NDIS50
        /* Windows XP and later: the removed watch, still listed for the driver (held open), keeps the
         * withdrawal back, and the route still answers for it. */
        CHECK(sysDrivers && sysDrivers->DeferredWithdraw && nativeUnloads == unloads);
        CHECK(!sysDrivers->Finalizing && !sysDrivers->UnloadPending && !enumeratedReferences);
        CHECK(enumerations >= 2);       /* asked for the size, then the referenced list */
        lateRequestRefused(heldDevice);
        CHECK(!WkN6SysStop() && sysDrivers);
        releaseHeld();
        CHECK(WkN6SysStop() && !sysDrivers && !drivers && nativeUnloads == unloads + 1 && !driverReferences);
#else
        /* Windows 2000: no list is read; the route's own count (no filter attaching or active)
         * lets the withdrawal finish in the finalizer. */
        CHECK(!sysDrivers && !drivers && nativeUnloads == unloads + 1 && !driverReferences && !enumerations);
        releaseHeld();
        CHECK(WkN6SysStop());
#endif
    }
    CHECK(!allocations && configOpens == configCloses && keyOpens == keyCloses && rawOpens == rawCloses && !keyObjectRefs);
    object.DriverUnload = vendorUnload;
    expectRestored();

    /* The same deferred unload, nothing holding the removed watch: the finalizer finishes the withdrawal
     * while the loader's stop check runs beside it. The stop reports the withdrawal complete only once the
     * vendor's entries are back, so the entries the loader then writes (its image freed) stay. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && sysDrivers->Filters == 1);
    CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
    {
        unsigned unloads = nativeUnloads, vendors = vendorUnloads;
        object.DriverUnload(&object);
        CHECK(sysDrivers && sysDrivers->UnloadPending && !queuedWork && !WkN6SysStop());
        object.DriverUnload = loaderUnload;  /* the loader's unload, its stop refused, keeps itself (wkn6load.c) */
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        CHECK(queuedWork && sysDrivers->Finalizing);
        raceStops = 0;
        raceStopResult = 0;
        keepImagesChecked = 1;
        normalRundownHeld = drivers;
        ++drivers->Refs;
        stopWhenUnlisted = sysDrivers;
        runQueuedWork();
        if (stopWhenUnlisted) {           /* no lock after the route left: the stop comes after the finalizer */
            stopWhenUnlisted = NULL;
            raceStop();
        }
        CHECK(raceStops == 1 && !raceStopResult && !normalRundownHeld && !sysKeepImages);
        raceStop();
        CHECK(raceStops == 2 && raceStopResult == 1);
        keepImagesChecked = 0;
        CHECK(!sysDrivers && !drivers && vendorUnloads == vendors + 1 && nativeUnloads == unloads + 1);
        CHECK(!driverReferences);
        expectLoaderEntries();
    }
    CHECK(WkN6SysStop() && !allocations && configOpens == configCloses);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
    extension.AddDevice = vendorAdd;
    object.DriverUnload = vendorUnload;
    expectRestored();

    /* The same deferred unload when the loader's unload has already returned (its stop refused): no second stop
     * comes, so the finalizer itself puts the loader's own entries in, not the vendor's, whose state its unload
     * tore down; a withdrawal outside a system unload still gives the vendor's back (the cases above). */
    {
        static PDRIVER_DISPATCH retired[IRP_MJ_MAXIMUM_FUNCTION + 1];
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) retired[i] = loaderDispatch;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        WkN6SysSetRetiredEntries(retired, loaderAdd);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && sysDrivers->Filters == 1);
        CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
        object.DriverUnload(&object);
        CHECK(sysDrivers && sysDrivers->UnloadPending && !WkN6SysStop());
        object.DriverUnload = loaderUnload;
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        CHECK(queuedWork && sysDrivers->Finalizing);
        runQueuedWork();
        CHECK(!sysDrivers && !drivers && !driverReferences);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) CHECK(object.MajorFunction[i] == loaderDispatch);
        CHECK(extension.AddDevice == loaderAdd && object.DriverUnload == loaderUnload);
        WkN6SysSetRetiredEntries(NULL, NULL);
        CHECK(WkN6SysStop() && !allocations && configOpens == configCloses);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
        extension.AddDevice = vendorAdd;
        object.DriverUnload = vendorUnload;
        expectRestored();
    }

    /* The loader chains the orphaned vendor's unload once, whether the route withdrew fully or still owes
     * native control deletion. The loader's entries take over once the route is gone. */
    for (unsigned deferred = 0; deferred < 2; ++deferred) {
        PDRIVER_DISPATCH retired[IRP_MJ_MAXIMUM_FUNCTION + 1];
        unsigned vendors = vendorUnloads;
        keepImagesChecked = 1;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) retired[i] = loaderDispatch;
        WkN6SysSetRetiredEntries(retired, loaderAdd);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        object.DriverUnload = loaderUnload;
        if (deferred) {
            CHECK(registerControl(0) != NULL);
            failControlDelete = 1;
            /* Drive a core withdrawal that finds a control still held. */
            NdisMDeregisterMiniportDriver(driverHandle);
            CHECK(sysDrivers && sysDrivers->DeferredWithdraw);
        } else {
            sysDeregisterMiniportDriver(driverHandle);
            CHECK(!sysDrivers);
            CHECK(object.MajorFunction[IRP_MJ_DEVICE_CONTROL] == vendorDispatch && extension.AddDevice == vendorAdd);
        }
        CHECK(!drivers && object.DriverUnload == loaderUnload && vendorUnloads == vendors);
        CHECK(sysKeepImages && !WkN6SysStop());   /* the deregistration's caller may still return into the image */
        sysUnload(&object);
        CHECK(vendorUnloads == vendors + 1 && object.DriverUnload == loaderUnload);
        failControlDelete = 0;
        CHECK(!WkN6SysStop() && !sysDrivers);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) CHECK(object.MajorFunction[i] == loaderDispatch);
        CHECK(extension.AddDevice == loaderAdd);
        sysUnload(&object);
        CHECK(vendorUnloads == vendors + 1 && !WkN6SysStop());
        WkN6SysSetRetiredEntries(NULL, NULL);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
        extension.AddDevice = vendorAdd;
        sysKeepImages = 0;                        /* a restart */
        keepImagesChecked = 0;
        CHECK(WkN6SysStop() && !allocations && configOpens == configCloses);
        object.DriverUnload = vendorUnload;
        expectRestored();
    }

    /* The attachment landing elsewhere (another device reached the stack top first) is undone, a
     * request during the attachment refused; the adapter goes unwatched. A later device of the driver
     * at the same address (its extension zeroed) is not taken for the filter. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    attachRefusals = 0;
    irpDuringAttach = 1;
    raceAttach = 1;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
    CHECK(!raceAttach && attachRefusals == 2 && !sysDrivers->Filters && !watchOf());
    CHECK(!sysDrivers->Adapters->Watched && !filterDevices && !upperFilter.AttachedDevice &&
        fdo.AttachedDevice == &upperFilter);
    fdo.AttachedDevice = NULL;
    {
        PDEVICE_OBJECT reused = NULL;
        CHECK(IoCreateDevice(&object, sizeof(SYS_FILTER), NULL, 0, 0, FALSE, &reused) == STATUS_SUCCESS);
        CHECK(!sysFilterOf(reused));
        freeDevice(reused);
    }
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(!sysDrivers->Adapters);
    sysDeregisterMiniportDriver(driverHandle);
    CHECK(WkN6SysStop() && !allocations && configOpens == configCloses && keyOpens == keyCloses && rawOpens == rawCloses && !keyObjectRefs);
    expectRestored();
    /* No route binds without its finalizer's work item. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    failWorkItem = 1;
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) != WKN6_STATUS_SUCCESS);
    CHECK(!failWorkItem && !driverHandle && !sysDrivers && !drivers);
    CHECK(WkN6SysStop() && !allocations);
    expectRestored();
    /* The system's unload arriving while the vendor's own deregistration is in flight (outside the WDK's contract):
     * the deregistration either withdraws or reopens the route. Stop keeps the images in both cases. */
    for (reopenOnListWait = 0; reopenOnListWait < 2; ++reopenOnListWait) {
        unsigned vendors = vendorUnloads, uppers = upperUnloads;
        keepImagesChecked = 1;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        object.DriverUnload = loaderUnload;
        if (reopenOnListWait) CHECK(registerControl(0) != NULL);
        sysDrivers->Closing = 1;               /* the vendor's deregistration has begun */
        deregisterOnListWait = driverHandle;   /* and finishes while the unload waits for it */
        sysUnload(&object);                    /* the loader's unload chains here once */
        CHECK(!deregisterOnListWait && !sysDrivers && !sysOrphanObject && vendorUnloads == vendors + 1);
        CHECK(upperUnloads == uppers + reopenOnListWait);
        CHECK(sysKeepImages && !WkN6SysStop() && !WkN6SysStop());
        sysUnload(&object);
        CHECK(vendorUnloads == vendors + 1);
        sysKeepImages = 0;                     /* a restart */
        keepImagesChecked = 0;
        CHECK(WkN6SysStop() && !allocations && configOpens == configCloses);
        object.DriverUnload = vendorUnload;
        expectRestored();
    }
    reopenOnListWait = 0;
    /* A failed entry whose withdrawal is deferred (a control device still open): the loader keeps the images and
     * puts its own unload entry in; the withdrawal a later stop completes leaves that entry alone. */
    {
        keepImagesChecked = 1;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        CHECK(registerControl(0) != NULL);
        failControlDelete = 1;
        /* Model a failed registration with a control left for deferred withdrawal. */
        drivers->Registered = FALSE;
        sysDrivers->Vendor.AddDevice = loaderAdd;
        checkDeferredEntries = drivers;
        WkN6SysDriverEntryComplete(&object, STATUS_UNSUCCESSFUL);
        CHECK(!checkDeferredEntries);
        CHECK(sysDrivers && sysDrivers->DeferredWithdraw && !WkN6SysStop() && !sysKeepImages);
        object.DriverUnload = loaderUnload;
        failControlDelete = 0;
        CHECK(WkN6SysStop() && !sysDrivers && !sysKeepImages && !driverReferences);
        CHECK(object.DriverUnload == loaderUnload);
        keepImagesChecked = 0;
        CHECK(!allocations && configOpens == configCloses);
        object.DriverUnload = vendorUnload;
        expectRestored();
    }
    /* A callback of the vendor's still holding the driver when it deregisters outside its unload: the unload
     * entry becomes claimable only after the core's rundown. */
    {
        unsigned vendors = vendorUnloads;
        keepImagesChecked = 1;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        object.DriverUnload = loaderUnload;
        rundownHeld = drivers;
        ++drivers->Refs;
        rundownWaits = 0;
        sysDeregisterMiniportDriver(driverHandle);
        CHECK(rundownWaits == 1 && !rundownHeld && !drivers && sysOrphanObject == &object && !sysStagedObject);
        sysUnload(&object);
        CHECK(vendorUnloads == vendors + 1 && !sysOrphanObject && !WkN6SysStop());
        {
            WK6_DRIVER staged = { 0 };
            /* Model ReleaseDriver being scheduled on the deregistering processor while unload waits. */
            staged.Object = &object;
            stagedWaitDriver = &staged;
            sysStagedObject = &object;
            sysStagedUnload = vendorUnload;
            sysUnload(&object);
            CHECK(!stagedWaitDriver && !sysStagedObject && !sysOrphanObject && vendorUnloads == vendors + 2);
            sysUnload(&object);
            CHECK(vendorUnloads == vendors + 2);
        }
        sysKeepImages = 0;
        keepImagesChecked = 0;
        CHECK(WkN6SysStop() && !allocations);
        object.DriverUnload = vendorUnload;
        expectRestored();
    }
    /* A vendor without an unload entry of its own that deregisters after a successful entry: no orphan, the images
     * still stay; a failed entry's deregistration keeps nothing (its loader restores its own entries). */
    {
        keepImagesChecked = 1;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        sysDrivers->Vendor.Unload = NULL;
        object.DriverUnload = loaderUnload;
        sysDeregisterMiniportDriver(driverHandle);
        CHECK(!sysDrivers && !sysOrphanObject && sysKeepImages && !WkN6SysStop());
        sysKeepImages = 0;
        CHECK(WkN6SysStop());
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        object.DriverUnload = loaderUnload;  /* the vendor replaced the route's entry before failing */
        WkN6SysDriverEntryComplete(&object, STATUS_UNSUCCESSFUL);
        CHECK(!sysDrivers && !sysOrphanObject && !sysKeepImages && WkN6SysStop());
        keepImagesChecked = 0;
        CHECK(!allocations && configOpens == configCloses);
        for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
        extension.AddDevice = vendorAdd;
        object.DriverUnload = vendorUnload;
        expectRestored();
    }
#ifdef WKN6_NATIVE_WIFI
    {
        WKN6_U32 data[16];
        unsigned used, needed;
        nativeWifi = 1;
        c.CheckForHangHandlerEx = NULL;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
        WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
        CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
        CHECK(initializeNative() == WKN6_STATUS_SUCCESS);
        CHECK(!native.CheckForHangHandler(nativeContext));
        CHECK(native.QueryInformationHandler(nativeContext, WKN6_OID_GEN_MEDIA_IN_USE,
            data, sizeof(data), &used, &needed) == WKN6_STATUS_SUCCESS);
        CHECK(used == sizeof(data[0]) && data[0] == WKN6_MEDIUM_802_3);
        CHECK(native.QueryInformationHandler(nativeContext, WK6W_OID_802_11_CAPABILITY,
            data, sizeof(data), &used, &needed) == WKN6_STATUS_SUCCESS);
        CHECK(used >= 4 * sizeof(data[0]) && data[2] == 8);
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        sysDeregisterMiniportDriver(driverHandle);
        CHECK(WkN6SysStop() && !allocations && configOpens == configCloses);
        expectRestored();
    }
#ifdef WKN6_NDIS50
    printf("wkn6sys50_wifi_test: %u checks passed\n", checks);
#else
    printf("wkn6sys_wifi_test: %u checks passed\n", checks);
#endif
#elif defined(WKN6_NDIS50)
    printf("wkn6sys50_test: %u checks passed\n", checks);
#else
    printf("wkn6sys_test: %u checks passed\n", checks);
#endif
    return 0;
}
#endif

static void sysDeregisterMiniportDriverForward(PVOID handle) { sysDeregisterMiniportDriver(handle); }
