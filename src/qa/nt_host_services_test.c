/* NT host service contracts with a controllable I/O manager.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/hunload.h"
#include "../host/h600pure.h"

typedef unsigned char BOOLEAN, UCHAR, KIRQL;
typedef signed char CCHAR;
typedef unsigned short USHORT, WCHAR;
typedef unsigned int ULONG, ULONG_PTR, KSPIN_LOCK, *PULONG, *PULONG_PTR;
typedef int NTSTATUS, LONG;
typedef size_t SIZE_T;
typedef void VOID, *PVOID, *PFILE_OBJECT;
typedef const WCHAR *PCWSTR;
typedef struct { USHORT Length; const WCHAR *Buffer; } UNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

#define NTAPI
#define TRUE 1
#define FALSE 0
#define NT_SUCCESS(s) ((s) >= 0)
#define STATUS_SUCCESS 0
#define STATUS_PENDING 0x103
#define STATUS_INSUFFICIENT_RESOURCES (-1)
#define STATUS_INVALID_PARAMETER (-2)
#define STATUS_OBJECT_NAME_COLLISION (-3)
#define STATUS_MORE_PROCESSING_REQUIRED (-4)
#define STATUS_INVALID_PARAMETER_2 (-5)
#define STATUS_NOT_SUPPORTED (-6)
#define STATUS_DELETE_PENDING (-7)
#define STATUS_INVALID_DEVICE_REQUEST (-8)
#define STATUS_CANCELLED (-10)
#define NonPagedPool 0
#define KernelMode 0
#define DISPATCH_LEVEL 2
#define NotificationEvent 0
#define Executive 0
#define IO_NO_INCREMENT 0
#define PCI_COMMON_HDR_LENGTH 0x40
#define DelayedWorkQueue 0
#define __try if (1)
#define __except(x) else
#define __finally if (1)
#define GetExceptionCode() (-9)

#define IRP_MN_WAIT_WAKE 0
#define IRP_MN_SET_POWER 2
#define IRP_MN_QUERY_POWER 3
#define IRP_MJ_POWER 22
#define DO_POWER_PAGABLE 1
#define DO_POWER_INRUSH 2
#define DevicePowerState 1
#define PowerDeviceD0 1
#define PowerActionNone 0

typedef ULONG DEVICE_POWER_STATE;
typedef union { ULONG DeviceState, SystemState; } POWER_STATE;
typedef struct { NTSTATUS Status; ULONG Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef struct _IRP IRP, *PIRP;
typedef struct _DEVICE DEVICE, *PDEVICE_OBJECT;
typedef struct {
    int Refs;
    int MajorFunction[IRP_MJ_POWER + 1];
} DRIVER, *PDRIVER_OBJECT;
struct _DEVICE {
    int Refs;
    PDRIVER_OBJECT DriverObject;
    PDEVICE_OBJECT AttachedDevice;
    CCHAR StackSize;
    ULONG Flags;
};
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(PDEVICE_OBJECT, PIRP, PVOID);
typedef struct {
    UCHAR MajorFunction, MinorFunction;
    union {
        struct { ULONG Type; POWER_STATE State; ULONG ShutdownType; } Power;
        struct { ULONG PowerState; } WaitWake;
    } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
struct _IRP {
    UCHAR CurrentLocation, StackCount, Cancel, PendingReturned, Marked, Success, Error, OnCancel;
    IO_STATUS_BLOCK IoStatus;
    PIO_COMPLETION_ROUTINE Completion;
    PVOID Context;
    IO_STACK_LOCATION Stack;
};
typedef struct { void (*Call)(PVOID); PVOID Context; } WORK_QUEUE_ITEM;
typedef int KEVENT, *PKEVENT;

typedef struct WH_EXTENSION {
    struct WH_EXTENSION *Next;
    PVOID Id;
    ULONG Size;
} WH_EXTENSION;
typedef struct {
    UCHAR *Base;
    ULONG Size;
    BOOLEAN Retiring;
} WH_MODULE;
typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    WH_UNLOAD Unload;
    WH_UNLOAD_RUNDOWN Rundown;
    WH_EXTENSION *Extensions;
    WH_MODULE *Image;
    ULONG Registrations;
    BOOLEAN Ready;
} WH_DRIVER;

typedef struct { ULONG Words[4]; } GUID;
typedef NTSTATUS (*WK_NOTIFY_CALL)(PVOID, PVOID);
typedef struct WK_NOTICE { struct WK_NOTICE *Next; } WK_NOTICE;
typedef struct WK_REGISTRATION {
    struct WK_REGISTRATION *Next;
    WK_NOTICE *Kept;
    PVOID Target, Context;
    PFILE_OBJECT File;
    PDRIVER_OBJECT Driver;
    WK_NOTIFY_CALL Call;
    GUID Class;
    ULONG Category, Holds, Sequence;
    BOOLEAN Priming, Removed, Asked, Rundown;
    ULONG AskedIn;
    WH600_NOTIFY_CALL *Active;
    PKEVENT Drained;
    const void *DrainThread;
} WK_REGISTRATION;
#define WK_HOST
#define WK_NOTIFY_INTERFACE 2
#define WK_NOTIFY_TARGET 3

typedef int BUS_DATA_TYPE;
#define PCIConfiguration 4
typedef struct { union {
    ULONG AsULONG;
    struct { unsigned DeviceNumber:5, FunctionNumber:3; } bits;
} u; } PCI_SLOT_NUMBER;
typedef ULONG (*WH_BUS_DATA_OFFSET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
typedef struct { const char *Name; PVOID Address; } WH_EXPORT;

static DRIVER hosted, nativeDriver;
static DEVICE origin, filter;
static WH_MODULE image;
static WH_DRIVER owner;
static WH_DRIVER *WhDrivers = &owner;
static int WhApproximate600, WhSystemLevel;
#define WH_LEVEL_600 0x0600
static KSPIN_LOCK WhGlobalLock, treeLock, serviceLock;
static ULONG_PTR mockFs[12];
static WK_REGISTRATION *registrations;
static ULONG sequence;
static int allocs, outstanding, failAlloc, copies, forwards, forwardCompletions;
static int detaching, nativeWait, nativeWrites, rawWrites, rawAccess;
static int powerCalls, powerCallbacks, pendingDispatch, usedNt3, powerIrql;
static int queueRead, queueWrite, mask, legacyRoute = 1;
static KIRQL irql;
static int WhNtVersion = 0x0310;
static int hostTickCount;
static PDRIVER_OBJECT WhBusDriver;
static WORK_QUEUE_ITEM *queued[8];
static PIRP activePower;
static UCHAR pciConfig[8][256];
static void (*onAlloc)(void);
static const char *currentCase;

#define CHECK(c) do { if (!(c)) { printf("%s: line %d: %s\n", currentCase, __LINE__, #c); return 1; } } while (0)

static void KeAcquireSpinLock(KSPIN_LOCK *lock, KIRQL *old)
{
    assert(!*lock);
    *lock = 1;
    *old = irql;
    irql = DISPATCH_LEVEL;
}
static void KeReleaseSpinLock(KSPIN_LOCK *lock, KIRQL old)
{
    assert(*lock);
    *lock = 0;
    irql = old;
}
static void KeRaiseIrql(KIRQL next, KIRQL *old) { *old = irql; irql = next; }
static void KeLowerIrql(KIRQL old) { irql = old; }

static void *WhAlloc(int pool, SIZE_T size)
{
    void (*hook)(void) = onAlloc;
    (void)pool;
    assert(!WhGlobalLock);
    ++allocs;
    onAlloc = NULL;
    if (hook) hook();
    if (failAlloc) return NULL;
    ++outstanding;
    return calloc(1, size ? size : 1);
}
static void WhFree(PVOID p)
{
    assert(!WhGlobalLock);
    if (p) { --outstanding; free(p); }
}
static WH_DRIVER *WhDriverFromObject(PDRIVER_OBJECT d)
{
    assert(WhGlobalLock);
    return d == &hosted ? &owner : NULL;
}
/* host_raise_test.py binds RtlRaiseException. */
static PVOID WhRaiseRoutine(void) { return NULL; }
static PVOID WhSingleTargetDpc(void) { return NULL; }
/* The bus's side of a power request's admission is hbus_remove_test's. */
static PVOID findDetach(PDEVICE_OBJECT d) { assert(treeLock); (void)d; return NULL; }
static PDEVICE_OBJECT deletingDevice;
static BOOLEAN deletionBegun(PDEVICE_OBJECT d) { assert(treeLock); return d == deletingDevice; }
static BOOLEAN WhDeletionBegun(PDEVICE_OBJECT d) { assert(!WhGlobalLock); return d == deletingDevice; }
static DEVICE_POWER_STATE WhNodePower(PDEVICE_OBJECT d) { (void)d; return 1; }
static LONG WhInterlockedAdd(volatile LONG *value, LONG add) { return *value = (LONG)((ULONG)*value + (ULONG)add); }
/* As NT 3.1 to 3.51 have it: the sign of the result, not the result. */
static LONG InterlockedIncrement(volatile LONG *value) { ++*value; return *value < 0 ? -1 : *value > 0; }
static void WhRequestUnload(void) { assert(!WhGlobalLock); }
static void WhLog(const char *format, ...) { (void)format; }
static PVOID KeGetCurrentThread(void) { return &WhGlobalLock; }
static void WhDropDriverWork(WH_DRIVER *d)
{
    if (d) --d->Rundown.Work;
}
static NTSTATUS ObReferenceObjectByPointer(PVOID p, int access, PVOID type, int mode)
{
    (void)access; (void)type; (void)mode;
    if (p == &filter) assert(treeLock);
    if (p == &origin || p == &filter) ++((PDEVICE_OBJECT)p)->Refs;
    else ++((PDRIVER_OBJECT)p)->Refs;
    return STATUS_SUCCESS;
}
static void ObDereferenceObject(PVOID p)
{
    if (p == &origin || p == &filter) --((PDEVICE_OBJECT)p)->Refs;
    else --((PDRIVER_OBJECT)p)->Refs;
}
static void IoCopyCurrentIrpStackLocationToNext(PIRP irp) { (void)irp; ++copies; }
static void KeSetEvent(KEVENT *event, int increment, BOOLEAN wait)
{
    assert(!increment && !wait && !*event);
    *event = TRUE;
    ++forwardCompletions;
}
static void IoSetCompletionRoutine(PIRP irp, PIO_COMPLETION_ROUTINE call, PVOID ctx,
                                   BOOLEAN ok, BOOLEAN error, BOOLEAN cancel)
{
    irp->Completion = call;
    irp->Context = ctx;
    irp->Success = ok;
    irp->Error = error;
    irp->OnCancel = cancel;
}
#define IoMarkIrpPending(i) ((i)->Marked = 1)

static KIRQL WkSvcLock(void) { KIRQL old; KeAcquireSpinLock(&serviceLock, &old); return old; }
static void WkSvcUnlock(KIRQL old) { KeReleaseSpinLock(&serviceLock, old); }
static PVOID WkSvcAllocate(ULONG bytes) { return WhAlloc(NonPagedPool, bytes); }
static void WkSvcFree(PVOID block) { WhFree(block); }
static BOOLEAN sameGuid(const GUID *a, const GUID *b) { return !memcmp(a, b, sizeof(*a)); }

static void ExQueueWorkItem(WORK_QUEUE_ITEM *item, int queue)
{
    assert(queue == DelayedWorkQueue && queueWrite < 8);
    queued[queueWrite++] = item;
}
#define ExInitializeWorkItem(i, r, c) ((i)->Call = (r), (i)->Context = (c))
#define IoSetNextIrpStackLocation(i) (--(i)->CurrentLocation)
#define IoGetNextIrpStackLocation(i) (&(i)->Stack)
static ULONG WhMajorFunctions(PDRIVER_OBJECT d) { (void)d; return IRP_MJ_POWER + 1; }

static PIRP IoAllocateIrp(CCHAR count, BOOLEAN quota)
{
    PIRP irp = WhAlloc(NonPagedPool, sizeof(*irp));
    (void)quota;
    if (irp) irp->CurrentLocation = count + 1;
    return irp;
}
static void IoFreeIrp(PIRP irp) { WhFree(irp); }
static NTSTATUS IoCallDriver(PDEVICE_OBJECT top, PIRP irp)
{
    if (top == &origin) {
        ++forwards;
        irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
        irp->IoStatus.Information = 17;
        if (irp->Completion && irp->Error)
            assert(irp->Completion(top, irp, irp->Context) == STATUS_MORE_PROCESSING_REQUIRED);
        return STATUS_NOT_SUPPORTED;
    }
    assert(top == &filter && top->Refs);
    assert(irp->Stack.MajorFunction == IRP_MJ_POWER);
    ++powerCalls;
    powerIrql = irql;
    if (pendingDispatch) {
        activePower = irp;
        return STATUS_PENDING;
    }
    irp->Completion(top, irp, irp->Context);
    assert(top->Refs && owner.Rundown.Work);
    return STATUS_SUCCESS;
}
/* The host's marked call (hmain.c, record 0098) and its marks. */
static NTSTATUS WhCallDriver(PDEVICE_OBJECT top, PIRP irp) { return IoCallDriver(top, irp); }
static BOOLEAN WhHostOutsideBegin(void) { return FALSE; }
static void WhHostOutsideEnd(BOOLEAN marked) { (void)marked; }
/* The host's synchronous send (hpnp.c, record 0098): a wait block is
 * always available here; the lower driver is called and its completion
 * counted. */
static NTSTATUS WhCallSyncSent(PDEVICE_OBJECT device, PIRP irp, BOOLEAN *sent)
{
    NTSTATUS status;
    *sent = TRUE;
    status = IoCallDriver(device, irp);
    ++forwardCompletions;
    return status;
}

static NTSTATUS WhNt3CallDriver(PDEVICE_OBJECT top, PIRP irp)
{
    ++usedNt3;
    return IoCallDriver(top, irp);
}

/* The host's PoCallDriver (hkernel.c): its per-device queue is
 * hpower_test's; the requests here reach it one at a time. */
static NTSTATUS WhPoCallDriver(PDEVICE_OBJECT top, PIRP irp)
{
    return WhNtVersion < 0x0400 ? WhNt3CallDriver(top, irp) : WhCallDriver(top, irp);
}

static int WhStrICmp(const char *a, const char *b) { return strcmp(a, b); }
#define sameImport(a, b) (!WhStrICmp(a, b))
/* The resolver's other NT kernel names (record 0097), present here. */
static BOOLEAN WhPriorityAvailable(void) { return TRUE; }
static BOOLEAN WhRuntimeAvailable(void) { return TRUE; }
static BOOLEAN WhActiveMaskAvailable(void) { return TRUE; }
static PVOID WhNt31ZoneRoutine(void) { return NULL; }
static PVOID WhNpxTimerLookup(const char *name) { (void)name; return NULL; }   /* hnpxtimer.c's, tested by hnpxtimer_test */
static PVOID WhNt4SuiteRoutine(void) { return NULL; }
/* The hosted S-list family (hkernel2.c) answers none of these names. */
static BOOLEAN WhXpSListLookup(const char *name, BOOLEAN beforeNative, PVOID *address)
{
    (void)name;
    (void)beforeNative;
    *address = NULL;
    return FALSE;
}
/* Nor do the pulse and flush providers of record 0090 (hkernel2.c, hwdm600.c). */
static PVOID WhXpPulseEvent(void) { return NULL; }
static PVOID WhFlushQueuedDpcsRoutine(void) { return NULL; }
static ULONG keQueryInterruptTime(void) { return 0; }
static PVOID real(const char *module, const char *name)
{
    if (strcmp(module, "ntoskrnl.exe")) return NULL;
    if (!strcmp(name, "NtWaitForSingleObject") ||
        (WhNtVersion > 0x0310 && !strcmp(name,"ZwWaitForSingleObject"))) return &nativeWait;
    return NULL;
}
static PVOID waitTrap;
PVOID WhNt31ZwWait(void) { return waitTrap; }
static void exCreateCallback(void) {}
static void exRegisterCallback(void) {}
static void exUnregisterCallback(void) {}
static void exNotifyCallback(void) {}

#define WhCopy memcpy
#define WhZero(p, n) memset((p), 0, (n))
static ULONG locationOf(ULONG bus, ULONG slot, ULONG fn) { return (bus << 8) | (slot << 3) | fn; }
static ULONG WkCcSaveDisable(void) { assert(!mask); mask = 1; return 0; }
static void WkCcRestore(ULONG flags) { assert(!flags && mask); mask = 0; }
static BOOLEAN pciLegacyCall(BUS_DATA_TYPE type, ULONG bus, ULONG slot)
{
    (void)bus; (void)slot;
    return legacyRoute && type == PCIConfiguration;
}
static ULONG mech1Config(ULONG location, PVOID p, ULONG offset, ULONG n, BOOLEAN write)
{
    UCHAR *bytes = pciConfig[location & 7] + offset;
    assert(mask && offset + n <= 256);
    ++rawAccess;
    if (write) { memcpy(bytes, p, n); ++rawWrites; }
    else memcpy(p, bytes, n);
    return n;
}
static ULONG HalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG len)
{
    assert(type == PCIConfiguration && bus <= 255);
    memcpy(buffer, pciConfig[slot & 7], len);
    return len;
}
static ULONG halWrite(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG offset, ULONG len)
{
    (void)type; (void)bus; (void)slot; (void)buffer; (void)offset;
    ++nativeWrites;
    return len;
}
static PVOID WhSystemRoutine(const char *name)
{
    return !strcmp(name, "HalSetBusDataByOffset") ? (PVOID)halWrite : NULL;
}

BOOLEAN WhHoldDriverObjectWork(PDRIVER_OBJECT object, WH_DRIVER **driver);
BOOLEAN WhHoldDriverCallback(PDRIVER_OBJECT object);
void WhReleaseDriverCallback(PDRIVER_OBJECT object);

/* The wait scan only needs these PE header fields from the fixture. */
#define IMAGE_SCN_CNT_INITIALIZED_DATA 0x00000040UL
#define IMAGE_SCN_MEM_DISCARDABLE 0x02000000UL
#define IMAGE_SCN_MEM_EXECUTE 0x20000000UL
#define IMAGE_SCN_MEM_READ 0x40000000UL
#define IMAGE_SCN_MEM_WRITE 0x80000000UL
typedef struct {
    union { ULONG VirtualSize; } Misc;
    ULONG VirtualAddress, SizeOfRawData, Characteristics;
} IMAGE_SECTION_HEADER, *PIMAGE_SECTION_HEADER;
typedef struct {
    struct { USHORT NumberOfSections; } FileHeader;
    IMAGE_SECTION_HEADER Section;
} IMAGE_NT_HEADERS, *PIMAGE_NT_HEADERS;
#define IMAGE_FIRST_SECTION(nt) (&(nt)->Section)

typedef struct {
    IMAGE_NT_HEADERS Headers;
    UCHAR CloseCode[14], WriteCode[14];
    PVOID Services[290];
} WAIT_IMAGE;

static PIMAGE_NT_HEADERS headers(UCHAR *base)
{
    return &((WAIT_IMAGE *)base)->Headers;
}

static PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    WAIT_IMAGE *pe = (WAIT_IMAGE *)module->Base;
    assert(!ordinal && !byOrdinal);
    if (!strcmp(name, "ZwClose")) return pe->CloseCode;
    if (!strcmp(name, "ZwWriteFile")) return pe->WriteCode;
    return NULL;
}

#include "nt_host_services_under_test.h"

BOOLEAN WhReadable(const VOID *address, ULONG bytes)
{
    return address != NULL && bytes != 0;
}

static int testStack(void)
{
    ULONG_PTR low = 0, high = 0;
    mockFs[8] = 0x12345000;
    mockFs[4] = 0x1234a000;
    ioGetStackLimits(&low, &high);
    CHECK(low == mockFs[8] && high == mockFs[4]);
    return 0;
}

static int testForward(void)
{
    IRP irp = {0};
    irp.CurrentLocation = 1;
    CHECK(!ioForwardIrpSynchronously(&origin, &irp) && !copies && !forwards);
    irp.CurrentLocation = 2;
    CHECK(ioForwardIrpSynchronously(&origin, &irp) && copies == 1 && forwards == 1);
    CHECK(irp.IoStatus.Status == STATUS_NOT_SUPPORTED && irp.IoStatus.Information == 17);
    CHECK(forwardCompletions == 1);
    return 0;
}

static int completions;
static NTSTATUS completion(PDEVICE_OBJECT d, PIRP irp, PVOID ctx)
{
    assert(d == &filter && irp && ctx == origin.DriverObject && origin.Refs == 1);
    assert(owner.Rundown.Work == (ctx == &hosted));
    ++completions;
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static int testCompletion(void)
{
    IRP irp = {0};
    int flag;
    irp.CurrentLocation = irp.StackCount = 2;
    failAlloc = 1;
    CHECK(ioSetCompletionRoutineEx(&origin, &irp, completion, NULL, TRUE, TRUE, TRUE) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!irp.Completion && !origin.Refs && !owner.Rundown.Work);
    failAlloc = 0;
    image.Retiring = TRUE;
    CHECK(ioSetCompletionRoutineEx(&origin, &irp, completion, NULL, TRUE, TRUE, TRUE) == STATUS_DELETE_PENDING);
    CHECK(!irp.Completion && !outstanding && !origin.Refs && !owner.Rundown.Work);
    image.Retiring = FALSE;
    for (flag = 0; flag < 4; ++flag) {
        irp.Cancel = flag == 2;
        irp.IoStatus.Status = flag == 1 ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
        irp.PendingReturned = TRUE;
        CHECK(ioSetCompletionRoutineEx(&origin, &irp, completion, &hosted,
                                      flag == 0, flag == 1, flag == 2) == STATUS_SUCCESS);
        CHECK(irp.Completion != completion && irp.Success && irp.Error && irp.OnCancel);
        CHECK(origin.Refs == 1 && owner.Rundown.Work == 1);
        CHECK(irp.Completion(&filter, &irp, irp.Context) ==
              (flag == 3 ? STATUS_SUCCESS : STATUS_MORE_PROCESSING_REQUIRED));
        CHECK(!origin.Refs && !owner.Rundown.Work && !outstanding);
    }
    CHECK(completions == 3 && irp.Marked);
    origin.DriverObject = &nativeDriver;
    CHECK(ioSetCompletionRoutineEx(&origin, &irp, completion, &nativeDriver,
                                  TRUE, FALSE, FALSE) == STATUS_SUCCESS);
    CHECK(origin.Refs == 1 && !owner.Rundown.Work);
    CHECK(irp.Completion(&filter, &irp, irp.Context) == STATUS_MORE_PROCESSING_REQUIRED);
    CHECK(completions == 4 && !origin.Refs && !owner.Rundown.Work && !outstanding);
    origin.DriverObject = &hosted;
    return 0;
}

static int notices;
static NTSTATUS notified(PVOID state, PVOID ctx)
{
    assert(owner.Registrations == 1);
    assert(owner.Rundown.Work == (WhSystemLevel == WH_LEVEL_600));
    if (state) {
        assert(ioUnregisterPlugPlayNotification(*(PVOID *)ctx) == STATUS_SUCCESS);
        assert(owner.Registrations == 1);
    }
    ++notices;
    return STATUS_SUCCESS;
}

static int testNotify(void)
{
    PVOID entry = NULL;
    WK_WALK walk = {0};
    WK_REGISTRATION *selected;
    walk.Category = WK_NOTIFY_INTERFACE;
    CHECK(WkNotifyAdd(walk.Category, NULL, NULL, NULL, &hosted, notified,
                      &entry, FALSE, &entry) == STATUS_SUCCESS);
    CHECK(owner.Registrations == 1);
    walk.Before = sequence + 1;
    selected = nextOf(&walk);
    CHECK(selected == entry && ioUnregisterPlugPlayNotification(entry) == STATUS_SUCCESS);
    CHECK(owner.Registrations == 1 && callHeld(selected, NULL) == STATUS_SUCCESS);
    CHECK(!owner.Registrations && !registrations);
    WhApproximate600 = TRUE;
    WhSystemLevel = WH_LEVEL_600;
    CHECK(WkNotifyAdd(walk.Category, NULL, NULL, NULL, &hosted, notified,
                      &entry, FALSE, &entry) == STATUS_SUCCESS);
    walk.Before = sequence + 1;
    selected = nextOf(&walk);
    CHECK(selected == entry && callHeld(selected, &walk) == STATUS_SUCCESS);
    CHECK(notices == 2 && !owner.Registrations && !owner.Rundown.Work && !registrations);
    WhApproximate600 = FALSE;
    WhSystemLevel = 0;
    image.Retiring = TRUE;
    CHECK(WkNotifyAdd(walk.Category, NULL, NULL, NULL, &hosted, notified,
                      &entry, FALSE, &entry) == STATUS_DELETE_PENDING && !entry);
    image.Retiring = FALSE;
    CHECK(WkNotifyAdd(walk.Category, NULL, NULL, NULL, &nativeDriver, notified,
                      &entry, FALSE, &entry) == STATUS_SUCCESS && nativeDriver.Refs == 1);
    CHECK(ioUnregisterPlugPlayNotification(entry) == STATUS_SUCCESS && !nativeDriver.Refs && !outstanding);
    return 0;
}

static PVOID winner;
static int key;
static void otherAllocator(void)
{
    assert(ioAllocateDriverObjectExtension(&hosted, &key, 8, &winner) == STATUS_SUCCESS);
}

static int testExtensionSize(void)
{
    int before = allocs;
    PVOID out = &key;
    failAlloc = 1;
    CHECK(ioAllocateDriverObjectExtension(&hosted, &key, (ULONG)-1, &out) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!out && allocs == before);
    failAlloc = 0;
    return 0;
}

static int testExtensionRace(void)
{
    PVOID out = &key;
    ULONG zeros[2] = {0};
    onAlloc = otherAllocator;
    CHECK(ioAllocateDriverObjectExtension(&hosted, &key, 8, &out) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(!out && winner && !memcmp(winner, zeros, sizeof(zeros)));
    CHECK(ioGetDriverObjectExtension(&hosted, &key) == winner && outstanding == 1);
    WhFree(owner.Extensions);
    owner.Extensions = NULL;
    return 0;
}

static void powerCallback(PDEVICE_OBJECT device, UCHAR minor, POWER_STATE state, PVOID ctx, PIO_STATUS_BLOCK status)
{
    assert(device == &origin && device->Refs && filter.Refs && owner.Rundown.Work >= 2);
    assert(minor <= IRP_MN_QUERY_POWER && state.SystemState && ctx == device && status);
    ++powerCallbacks;
}
static void work(void)
{
    WORK_QUEUE_ITEM *item;
    assert(queueRead < queueWrite);
    item = queued[queueRead++];
    item->Call(item->Context);
}

static int testPowerMinor(void)
{
    POWER_STATE state;
    IRP untouched = {0};
    PIRP out = &untouched;
    state.DeviceState = PowerDeviceD0;
    CHECK(poRequestPowerIrp(&origin, 1, state, NULL, NULL, &out) == STATUS_INVALID_PARAMETER_2);
    CHECK(!out && !queueWrite && !outstanding);
    return 0;
}

static int testPowerWake(void)
{
    POWER_STATE state;
    PIRP out = NULL;
    state.SystemState = 4;
    filter.Flags = 0;
    CHECK(poRequestPowerIrp(&origin, IRP_MN_WAIT_WAKE, state, powerCallback, &origin, &out) == STATUS_PENDING);
    CHECK(out && out->Stack.Parameters.WaitWake.PowerState == state.SystemState);
    CHECK(out->Stack.MinorFunction == IRP_MN_WAIT_WAKE && queueWrite == queueRead + 1);
    work();
    CHECK(powerIrql == 0 && !outstanding);
    {
        int dispatched = powerCalls;
        int completed = powerCallbacks;
        CHECK(poRequestPowerIrp(&origin, IRP_MN_WAIT_WAKE, state, powerCallback, &origin, &out) == STATUS_PENDING);
        out->Cancel = TRUE;
        work();
        CHECK(powerCalls == dispatched && powerCallbacks == completed + 1 && !outstanding);
    }
    {
        WH_DRIVER *held;
        image.Retiring = TRUE;
        CHECK(!WhTryHoldDriverWork((PVOID)powerCallback, &held) && !held && !owner.Rundown.Work);
        image.Retiring = FALSE;
    }
    return 0;
}

static void detachDuringAllocation(void)
{
    assert(!treeLock);
    detaching = 1;
    origin.AttachedDevice = NULL;
}

static int testPowerDetach(void)
{
    POWER_STATE state;
    PIRP out = NULL;
    state.DeviceState = PowerDeviceD0;
    filter.Flags = DO_POWER_PAGABLE;
    onAlloc = detachDuringAllocation;
    CHECK(poRequestPowerIrp(&origin, IRP_MN_QUERY_POWER, state, powerCallback, &origin, &out) == STATUS_PENDING);
    CHECK(detaching && !origin.AttachedDevice && filter.Refs == 1 && owner.Rundown.Work == 2);
    CHECK(out && out->Stack.Parameters.Power.Type == DevicePowerState);
    CHECK(out->Stack.Parameters.Power.State.DeviceState == PowerDeviceD0 && queueWrite == queueRead + 1);
    pendingDispatch = 1;
    usedNt3 = 0;
    work();
    CHECK(activePower == out && usedNt3 == 1 && powerIrql == 0 && filter.Refs == 1);
    activePower->Completion(&filter, activePower, activePower->Context);
    activePower = NULL;
    pendingDispatch = 0;
    CHECK(!filter.Refs && !origin.Refs && !owner.Rundown.Work && !outstanding);
    origin.AttachedDevice = &filter;
    return 0;
}

static int testPowerInrush(void)
{
    POWER_STATE state;
    state.DeviceState = PowerDeviceD0;
    filter.Flags = DO_POWER_INRUSH;
    CHECK(poRequestPowerIrp(&origin, IRP_MN_SET_POWER, state, powerCallback, &origin, NULL) == STATUS_PENDING);
    CHECK(poRequestPowerIrp(&origin, IRP_MN_SET_POWER, state, powerCallback, &origin, NULL) == STATUS_PENDING);
    CHECK(queueWrite == queueRead + 1);
    work();
    CHECK(powerIrql == DISPATCH_LEVEL && queueWrite == queueRead + 1 && filter.Refs == 1);
    work();
    CHECK(queueWrite == queueRead && !outstanding);
    return 0;
}

static int testIdleIncrement(void)
{
    volatile ULONG cell = 40;
    CHECK(InterlockedIncrement((volatile LONG *)&cell) == 1);
    CHECK(WkSvcIncrement(&cell) == 42 && cell == 42);
    cell = 0x7fffffffu;
    CHECK(WkSvcIncrement(&cell) == 0x80000000u && WkSvcIncrement(&cell) == 0x80000001u);
    return 0;
}

static int testIdleRefused(void)
{
    DEVICE foreign;
    memset(&foreign, 0, sizeof(foreign));
    foreign.DriverObject = &nativeDriver;
    CHECK(!WkSvcDeviceRefused(&origin) && WkSvcDeviceRefused(&foreign));
    WhBusDriver = &nativeDriver;
    CHECK(!WkSvcDeviceRefused(&foreign));
    WhBusDriver = NULL;
    deletingDevice = &origin;
    CHECK(WkSvcDeviceRefused(&origin));
    CHECK(WkSvcRequestPower(&origin, 4) == STATUS_DELETE_PENDING);
    deletingDevice = &filter;
    CHECK(WkSvcRequestPower(&origin, 4) == STATUS_DELETE_PENDING);
    deletingDevice = NULL;
    CHECK(WkSvcDevicePowerState(&origin) == 1);
    CHECK(!outstanding && !origin.Refs && !filter.Refs && !owner.Rundown.Work);
    return 0;
}

static int testIntegerTab(void)
{
    static const WCHAR chars[] = {'\t', ' ', '-', '0', 'x', '8','0','0','0','0','0','0','0','9'};
    UNICODE_STRING s = { sizeof(chars) - sizeof(WCHAR), chars };
    ULONG value = 99;
    CHECK(rtlUnicodeStringToInteger(&s, 0, &value) == STATUS_SUCCESS && value == 0x80000000u);
    s.Length = 0;
    CHECK(rtlUnicodeStringToInteger(&s, 10, &value) == STATUS_SUCCESS && !value);
    return 0;
}

static int testIntegerBase(void)
{
    static const WCHAR chars[] = {'1', '0'};
    UNICODE_STRING s = { sizeof(chars), chars };
    static const ULONG bases[] = { 2, 8, 10, 16 };
    unsigned i;
    ULONG value = 99;
    CHECK(rtlUnicodeStringToInteger(&s, 3, &value) == STATUS_INVALID_PARAMETER && value == 99);
    for (i = 0; i < sizeof(bases)/sizeof(bases[0]); ++i)
        CHECK(rtlUnicodeStringToInteger(&s, bases[i], &value) == STATUS_SUCCESS && value == bases[i]);
    return 0;
}

static int testPciAbsent(void)
{
    UCHAR data[4] = {0};
    int before = rawAccess;
    memset(pciConfig, 0xff, sizeof(pciConfig));
    for (legacyRoute = 1; legacyRoute >= 0; --legacyRoute) {
        CHECK(!WhHalSetBusData(PCIConfiguration, 0, 0, data, sizeof(data)));
        CHECK(!WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x40, sizeof(data)));
        CHECK(!rawWrites && !nativeWrites);
    }
    legacyRoute = 1;
    CHECK(!WhHalSetBusDataByOffset(PCIConfiguration, 0, 0x100, data, 4, sizeof(data)));
    CHECK(rawAccess == before + 2 && !rawWrites);
    pciConfig[0][0] = pciConfig[1][0] = 0x34;
    pciConfig[0][0x0e] = pciConfig[1][0x0e] = 0;
    CHECK(!WhHalSetBusDataByOffset(PCIConfiguration, 0, 32, data, 4, sizeof(data)));
    pciConfig[0][0x0e] = 0x80;
    CHECK(WhHalSetBusDataByOffset(PCIConfiguration, 0, 32, data, 254, sizeof(data)) == 2);
    CHECK(rawWrites == 1);
    for (legacyRoute = 1; legacyRoute >= 0; --legacyRoute) {
        pciConfig[0][0] = pciConfig[0][1] = 0;
        pciConfig[0][0x0e] = 0;
        CHECK(WhHalSetBusData(PCIConfiguration, 0, 0, data, sizeof(data)) == sizeof(data));
        pciConfig[0][0] = pciConfig[0][1] = 0;
        CHECK(WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x40, sizeof(data)) == sizeof(data));
    }
    legacyRoute = 1;
    rawWrites = nativeWrites = 0;
    return 0;
}

static int testPciBridge(void)
{
    UCHAR data[4] = {0x11, 0x22, 0x33, 0x44};
    memset(pciConfig, 0, sizeof(pciConfig));
    pciConfig[0][0] = 0x34;
    for (legacyRoute = 1; legacyRoute >= 0; --legacyRoute) {
        pciConfig[0][0x0e] = 2;
        CHECK(!WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x3e, sizeof(data)));
        pciConfig[0][0x0e] = 1;
        CHECK(!WhHalSetBusData(PCIConfiguration, 0, 0, data, sizeof(data)));
        CHECK(!WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x18, sizeof(data)));
        CHECK(!rawWrites && !nativeWrites);
        CHECK(!pciConfig[0][0x3e] && !pciConfig[0][0x40]);
        CHECK(WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x40, sizeof(data)) == sizeof(data));
        pciConfig[0][0x0e] = 2;
        CHECK(WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x44, sizeof(data)) == sizeof(data));
        pciConfig[0][0x0e] = 0x80;
        CHECK(WhHalSetBusDataByOffset(PCIConfiguration, 0, 0, data, 0x3e, sizeof(data)) == sizeof(data));
        if (legacyRoute) {
            CHECK(rawWrites && !memcmp(pciConfig[0] + 0x3e, data, sizeof(data)));
            CHECK(!memcmp(pciConfig[0] + 0x44, data, sizeof(data)));
        } else CHECK(nativeWrites == 3);
        memset(pciConfig[0] + 0x3e, 0, sizeof(data));
        rawWrites = nativeWrites = 0;
    }
    legacyRoute = 1;
    return 0;
}

static int testWait(void)
{
    const unsigned char closeCode[] = { 0xb8, 2, 0, 0, 0, 0x8d, 0x54, 0x24, 4, 0xcd, 0x2e, 0xc2, 4, 0 };
    const unsigned char writeCode[] = { 0xb8, 11, 1, 0, 0, 0x8d, 0x54, 0x24, 4, 0xcd, 0x2e, 0xc2, 36, 0 };
    const unsigned char expected[] = { 0xb8, 6, 1, 0, 0, 0x8d, 0x54, 0x24, 4, 0xcd, 0x2e, 0xc2, 12, 0 };
    unsigned char emitted[WH_ZW_STUB_BYTES];
    WAIT_IMAGE pe = {0};
    WH_MODULE kernel = { (UCHAR *)&pe, sizeof(pe), FALSE };
    ULONG first, last, index;
    int closeNt, writeNt;

    pe.Headers.FileHeader.NumberOfSections = 1;
    pe.Headers.Section.VirtualAddress = offsetof(WAIT_IMAGE, Services);
    pe.Headers.Section.Misc.VirtualSize = sizeof(pe.Services);
    pe.Headers.Section.Characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA |
        IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;
    memcpy(pe.CloseCode, closeCode, sizeof(closeCode));
    memcpy(pe.WriteCode, writeCode, sizeof(writeCode));
    pe.Services[1] = &closeNt;          /* decoy without the second anchor */
    pe.Services[3 + 2] = &closeNt;
    pe.Services[3 + 0x10b] = &writeNt;
    pe.Services[3 + 0x106] = &nativeWait;
    first = nt31ZwIndex(nt31NativeStub(&kernel, "ZwClose"), 4);
    last = nt31ZwIndex(nt31NativeStub(&kernel, "ZwWriteFile"), 36);
    CHECK(first == 2 && last == 0x10b);
    index = nt31WaitIndex(&kernel, first, &closeNt, last, &writeNt, &nativeWait);
    CHECK(index == 0x106);
    nt31WriteZwStub(emitted, index, 12);
    CHECK(!memcmp(emitted, expected, sizeof(emitted)));
    waitTrap = emitted;
    CHECK(bindWait("ZwWaitForSingleObject") == emitted);
    WhNtVersion = 0x0350;
    CHECK(bindWait("ZwWaitForSingleObject") == &nativeWait);
    WhNtVersion = 0x0310;
    waitTrap = NULL;
    return 0;
}

/* The same name imported from HAL.DLL: NT 3.1's trap stub, the native
 * wait on later kernels, and nothing when the trap is refused. */
static int testHalWait(void)
{
    unsigned char stub[WH_ZW_STUB_BYTES];
    waitTrap = stub;
    CHECK(bindHalWait("ZwWaitForSingleObject") == stub);
    CHECK(bindWait("ZwWaitForSingleObject") == stub);
    waitTrap = NULL;
    CHECK(!bindHalWait("ZwWaitForSingleObject"));
    WhNtVersion = 0x0350;
    CHECK(bindHalWait("ZwWaitForSingleObject") == &nativeWait);
    WhNtVersion = 0x0310;
    return 0;
}

static int testWaitRefusal(void)
{
    unsigned char badCode[] = { 0xb8, 2, 0, 0, 0, 0x8d, 0x54, 0x24, 4, 0xcd, 0x2f, 0xc2, 4, 0 };
    PVOID data[10] = {0};
    PVOID const *table = NULL;
    int closeNt, writeNt;

    CHECK(nt31ZwIndex(badCode, 4) == WH_BAD_SERVICE);
    badCode[10] = 0x2e;
    CHECK(nt31ZwIndex(badCode, 12) == WH_BAD_SERVICE);
    CHECK(nt31FindServiceTable(data, 10, 1, &closeNt, 4, &writeNt, &table));
    CHECK(!table && nt31FindService(table, 5, &nativeWait) == WH_BAD_SERVICE);
    data[1] = &closeNt;
    data[4] = &writeNt;
    CHECK(nt31FindServiceTable(data, 10, 1, &closeNt, 4, &writeNt, &table));
    CHECK(table == data && nt31FindService(table, 5, &nativeWait) == WH_BAD_SERVICE);
    data[2] = data[3] = &nativeWait;
    CHECK(nt31FindService(table, 5, &nativeWait) == WH_BAD_SERVICE);
    table = NULL;
    data[6] = &closeNt;
    data[9] = &writeNt;
    CHECK(!nt31FindServiceTable(data, 10, 1, &closeNt, 4, &writeNt, &table));
    CHECK(!bindWait("ZwWaitForSingleObject"));
    return 0;
}

int main(int argc, char **argv)
{
    unsigned i;
    static const struct { const char *Name; int (*Run)(void); } cases[] = {
        {"stack", testStack}, {"forward", testForward}, {"completion", testCompletion},
        {"notify", testNotify}, {"extension-size", testExtensionSize}, {"extension-race", testExtensionRace},
        {"power-minor", testPowerMinor}, {"power-wake", testPowerWake}, {"power-detach", testPowerDetach},
        {"power-inrush", testPowerInrush}, {"idle-increment", testIdleIncrement}, {"idle-refused", testIdleRefused}, {"integer-tab", testIntegerTab}, {"integer-base", testIntegerBase},
        {"pci-absent", testPciAbsent}, {"pci-bridge", testPciBridge}, {"wait", testWait},
        {"wait-refusal", testWaitRefusal}, {"hal-wait", testHalWait}
    };
    image.Base = (PVOID)powerCallback;
    image.Size = 1;
    owner.Image = &image;
    owner.Unload.Phase = WH_UNLOAD_LOADED;
    origin.DriverObject = filter.DriverObject = &hosted;
    origin.AttachedDevice = &filter;
    filter.StackSize = 3;
    hosted.MajorFunction[IRP_MJ_POWER] = 1;
    for (i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i)
        if (argc == 1 || !strcmp(argv[1], cases[i].Name)) {
            currentCase = cases[i].Name;
            if (cases[i].Run()) return 1;
        }
    if (argc == 1) printf("nt_host_services_test: %u cases passed\n", i);
    return 0;
}
