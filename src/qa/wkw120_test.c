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
#define _GNU_SOURCE
#include <pthread.h>
#include <setjmp.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <malloc.h>
#include <unistd.h>
#include <ntddk.h>
#include "wdmrtl.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wkw120opt.h"
#include "wdmsd.h"
#include "wdxpversion.h"
#include "wkcc.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------------ */
/* The fake system                                                     */
/* ------------------------------------------------------------------ */

static void bump(void *object, long n) { ((long *)object)[-1] += n; }
static long refs(void *object) { return ((long *)object)[-1]; }

static int poolPoison;                  /* fresh pool filled with a pattern */
static int poolFails;                   /* every allocation answering NULL */
PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    void *p;
    (void)type;
    (void)tag;
    if (poolFails)
        return NULL;
    p = malloc(bytes ? bytes : 1);
    if (p && poolPoison) memset(p, 0xa5, bytes);
    else if (p) memset(p, 0, bytes);
    return p;
}
VOID ExFreePool(PVOID block)
{
    /* Poisoned and never handed back, so that a read of freed pool sees the
     * poison rather than the allocator's own reuse of the block. */
    if (block) memset(block, 0xcc, malloc_usable_size(block));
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

static WORK_QUEUE_ITEM queued;
static int queuedCount;
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    (void)type;
    CHECK(item->List.Flink == NULL);        /* ExInitializeWorkItem's NULL */
    queued = *item;
    ++queuedCount;
}

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    (void)type;
    event->Header.SignalState = state;
    event->Header.Type = 0x5a;           /* the mark ExAcquireFastMutex checks */
}
/* The poll fixture keeps native state outside the DDK header. */
static PRKEVENT polledEvent;
static EVENT_TYPE polledKind;
static BOOLEAN polledSignaled;
static int pollCalls, restoreCalls;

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
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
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
    forwardedDevice = device;
    forwardedIrp = irp;
    return forwardStatus;
}

static KIRQL irql;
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

static ULONG nextFrame = 0x1000;
static int contiguousFails;
PVOID MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    (void)bytes;
    (void)highest;
    if (contiguousFails) return NULL;
    return (PVOID)(uintptr_t)(nextFrame++ << 12);
}
VOID MmFreeContiguousMemory(PVOID base) { (void)base; }
PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID base)
{
    PHYSICAL_ADDRESS a;
    a.QuadPart = (LONGLONG)(uintptr_t)base;
    return a;
}

static ULONG createdType;
static BOOLEAN createdState;
static NTSTATUS createStatus = STATUS_SUCCESS;
NTSTATUS ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state)
{
    (void)access;
    (void)attributes;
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
static int privateOpens, deleteCalls, deleteQueries, reusedHandleOpen;
static NTSTATUS privateOpenStatus, deleteQueryStatus, deleteStatus;
static ULONG deleteValueDataBytes;
static PCWSTR queriedDeleteName;

NTSTATUS ZwClose(HANDLE handle)
{
    lastClosedHandle = handle;
    ++closedCount;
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
    if (xpTerminalArmed) {
        xpStopCode = code;
        xpStopParameters[0] = a;
        xpStopParameters[1] = b;
        xpStopParameters[2] = c;
        xpStopParameters[3] = d;
        longjmp(xpTerminal, 1);
    }
    if (bugCheckAllowed) { ++bugChecks; return; }
    abort();
}
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval)
{
    (void)mode;
    (void)alertable;
    (void)interval;
    sched_yield();
    return STATUS_SUCCESS;
}
static PVOID reportSeen;
static USHORT reportSeenSize;
static USHORT reportSeenVersion;
NTSTATUS IoReportTargetDeviceChange(PDEVICE_OBJECT device, PVOID structure)
{
    (void)device;
    reportSeen = structure;
    reportSeenSize = structure ? ((PLUGPLAY_NOTIFICATION_HEADER *)structure)->Size : 0;
    reportSeenVersion = structure ? ((PLUGPLAY_NOTIFICATION_HEADER *)structure)->Version : 0;
    return STATUS_SUCCESS;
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
static ULONG suiteClaimed;               /* a DataLength beyond what was read */
static ULONG queryType = REG_MULTI_SZ;
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, KEY_VALUE_INFORMATION_CLASS class,
    PVOID info, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *k = info;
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
PKTHREAD KeGetCurrentThread(void) { return (PKTHREAD)0x10; }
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
ULONG DbgPrint(PCSTR format, ...) { (void)format; return 0; }
VOID MmUnmapLockedPages(PVOID base, PMDL mdl) { (void)base; (void)mdl; }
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
VOID IoDeleteDevice(PDEVICE_OBJECT device) { (void)device; }

/* The error log: the system's packet, cut to what the forms call. */
PVOID IoAllocateErrorLogEntry(PVOID object, UCHAR size)
{
    (void)object;
    return malloc(size);
}
VOID IoWriteErrorLogEntry(PVOID packet) { (void)packet; }

typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
static PVOID slotExFreePool = (PVOID)0x1000;
static PVOID slotKeFlush = (PVOID)0x2000;
static PVOID slotLevel = (PVOID)0x3000;
const WK_W120_IMPORT WkW120Imports[] = {
    { "ExFreePool", 0, &slotExFreePool },
    { "KeFlushWriteBuffer", 1, &slotKeFlush },
    { "IoIsWdmVersionAvailable", 0, &slotLevel },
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
     * selects a portable approximation (records 0042 and 0063). */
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
        if (WkW120Table[i].Approx & 1)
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
static int start98(ULONG options, int registerLevel, int setAfter)
{
    static WK_W120_REGISTERED regs[2];
    UNICODE_STRING level;
    LEVEL staticLevel;
    LOOKUP_FN lookup;
    PVOID looked;
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetOptions(setAfter ? 0 : options);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    if (setAfter)
        WkW120SetOptions(options);          /* after the initialization: ignored */
    staticLevel = (LEVEL)form("IoIsWdmVersionAvailable");
    lookup = (LOOKUP_FN)form("MmGetSystemRoutineAddress");
    RtlInitUnicodeString(&level, sLevel);
    /* Before any publication the lookup answers the system's level. */
    CHECK(lookup(&level) == slotLevel);
    regs[0].Module = "ntoskrnl.exe";
    regs[0].Name = "CmRegisterCallback";
    regs[0].Address = form("CmRegisterCallback");
    regs[1].Module = "ntoskrnl.exe";
    regs[1].Name = "IoIsWdmVersionAvailable";
    regs[1].Address = (PVOID)staticLevel;
    if (registerLevel >= 0)
        WkW120SetRegistered(regs, registerLevel ? 2 : 1);
    looked = lookup(&level);
    if (registerLevel > 0) {
        CHECK(looked == (PVOID)staticLevel);
    } else {
        CHECK(looked == slotLevel);
    }
    return failures;
}

static void child(int (*run)(ULONG, int, int), ULONG options, int registerLevel, int setAfter,
    int expect120)
{
    pid_t pid = fork();
    int status = 0;
    if (pid == 0) {
        LEVEL staticLevel;
        failures = 0;
        run(options, registerLevel, setAfter);
        staticLevel = (LEVEL)form("IoIsWdmVersionAvailable");
        /* The static answer: 1.20 only with the option and a complete set;
         * 1.0 always (the system's); above 1.20 and another major the
         * system's. */
        CHECK(staticLevel(1, 0x20) == (expect120 ? TRUE : FALSE));
        CHECK(staticLevel(1, 0x10) == (expect120 ? TRUE : FALSE));
        CHECK(staticLevel(1, 0x00) == TRUE);
        CHECK(staticLevel(1, 0x30) == FALSE);
        CHECK(staticLevel(2, 0x00) == FALSE);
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

static void option(void)
{
    systemMinor = 0x00;                     /* 98 first edition's 1.0 */
    child(start98, 0, 1, 0, 0);             /* no option, the level registered by hand: the system's */
    child(start98, 1, 1, 0, 1);             /* the option and a complete set: 1.20 */
    child(start98, 1, 0, 0, 0);             /* the option, the set not complete: not registered */
    child(start98, 1, -1, 0, 0);            /* the registration failed, nothing published */
    child(start98, 1, 1, 1, 0);             /* the option set after the initialization: ignored */
    child(start2000, 0, 1, 0, 0);           /* 2000, no option */
    child(start2000, 1, 1, 0, 1);           /* 2000, the option and a complete set */
    child(start2000, 1, 0, 0, 0);           /* 2000, the option, the set not complete */
    child(start2000, 1, 1, 1, 0);           /* 2000, the option set after the initialization */
    WkW120Complete2000 = 0;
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
    if (!entries || (uintptr_t)entries >= 0x100000000UL) {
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
}

static void workItem(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef PIO_WORKITEM (NTAPI *ALLOC)(PDEVICE_OBJECT);
    typedef VOID (NTAPI *QUEUE)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
    typedef VOID (NTAPI *FREE)(PIO_WORKITEM);
    PIO_WORKITEM item;
    poolPoison = 1;                     /* the item's fields the code sets, read */
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 1);
    workRan = 0;
    queuedCount = 0;
    ((QUEUE)form("IoQueueWorkItem"))(item, workRoutine, CriticalWorkQueue, (PVOID)0xaa);
    CHECK(refs(device) == 2 && queuedCount == 1);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(workRan && workRanDevice == device && workRanContext == (PVOID)0xaa && refs(device) == 1);
    ((FREE)form("IoFreeWorkItem"))(item);
    CHECK(refs(device) == 0);
    /* A routine may free its own work item: the wrapper must release the
     * queued reference with the device it saved, reading nothing of the work
     * item after the call. */
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 1);
    workFreeItem = item;
    workFreeRan = 0;
    workFreeDevice = NULL;
    ((QUEUE)form("IoQueueWorkItem"))(item, workFreeRoutine, CriticalWorkQueue, NULL);
    CHECK(refs(device) == 2);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(workFreeRan && workFreeDevice == device && refs(device) == 0);
    poolPoison = 0;
    freeDevice(device);
}

static int innerCalls;
static PVOID innerContext;
static NTSTATUS inner(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    ++innerCalls;
    innerContext = context;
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
    free(irp);
    freeDevice(device);
}

static PVOID reportContext;
static VOID reportCallback(PVOID ctx)
{
    reportContext = ctx;
}

static void report(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef NTSTATUS (NTAPI *REPORT)(PDEVICE_OBJECT, PVOID, PDEVICE_CHANGE_COMPLETE_CALLBACK, PVOID);
    PLUGPLAY_NOTIFICATION_HEADER notification;
    memset(&notification, 0, sizeof(notification));
    notification.Version = 1;
    notification.Size = (USHORT)(sizeof(notification) + 1);
    reportContext = NULL;
    reportSeen = NULL;
    reportSeenSize = 0;
    poolPoison = 1;
    CHECK(((REPORT)form("IoReportTargetDeviceChangeAsynchronous"))(device, &notification, reportCallback, (PVOID)0x22) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    queued.WorkerRoutine(queued.Parameter);
    /* The worker reported the copy, not the caller's notification. */
    CHECK(reportContext == (PVOID)0x22 && reportSeen != &notification &&
          reportSeenSize == notification.Size && reportSeenVersion == 1 && refs(device) == 0);
    /* A NULL callback is skipped, the reference still released. */
    reportContext = NULL;
    CHECK(((REPORT)form("IoReportTargetDeviceChangeAsynchronous"))(device, &notification, NULL, (PVOID)0x23) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(refs(device) == 0);
    poolPoison = 0;
    freeDevice(device);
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
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device)
{
    (void)extension; (void)name; (void)type; (void)characteristics; (void)exclusive;
    *device = makeDevice();
    (*device)->DriverObject = driver;
    ++createdDevices;
    return STATUS_SUCCESS;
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

static void mapSpecifyCache(void)
{
    typedef PVOID (NTAPI *MAP)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE, PVOID, ULONG, MM_PAGE_PRIORITY);
    MAP map = (MAP)form("MmMapLockedPagesSpecifyCache");
    MDL mdl;
    memset(&mdl, 0, sizeof(mdl));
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
    mdl.MdlFlags = 0;
    mappedVa = NULL;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) == NULL);
    CHECK((mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0);
    /* A user mapping is the system's own: the kernel mapping's bit is not
     * touched. */
    mdl.MdlFlags = 0;
    CHECK(map(&mdl, UserMode, MmCached, NULL, FALSE, NormalPagePriority) == NULL);
    CHECK((mappedFlagsSeen & MDL_MAPPING_CAN_FAIL) == 0 && (mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0);
    /* BugCheckOnFailure with the caller's own bit set: a NULL map bug
     * checks. */
    mdl.MdlFlags = MDL_MAPPING_CAN_FAIL;
    bugChecks = 0;
    bugCheckAllowed = 1;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, TRUE, NormalPagePriority) == NULL);
    bugCheckAllowed = 0;
    CHECK(bugChecks == 1);
    /* With BugCheckOnFailure the system's map is given the caller's flags,
     * MDL_MAPPING_CAN_FAIL not added. */
    mdl.MdlFlags = 0;
    mappedVa = (PVOID)0x4000;
    CHECK(map(&mdl, KernelMode, MmCached, NULL, TRUE, NormalPagePriority) == mappedVa);
    CHECK((mappedFlagsSeen & MDL_MAPPING_CAN_FAIL) == 0);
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

static void events(void)
{
    typedef PKEVENT (NTAPI *CREATE)(PUNICODE_STRING, PHANDLE);
    HANDLE handle = (HANDLE)0;
    PKEVENT event;
    createStatus = STATUS_SUCCESS;
    refStatus = STATUS_SUCCESS;
    closedCount = 0;
    createdType = 0;
    createdState = FALSE;
    eventObject[0] = 0;
    openedType = (POBJECT_TYPE)&eventTypeObject;
    referencedType = (POBJECT_TYPE)eventObject;
    event = ((CREATE)form("IoCreateNotificationEvent"))(NULL, &handle);
    CHECK(referencedType == openedType);
    CHECK(event == (PKEVENT)&eventObject[1] && handle == (HANDLE)0x77);
    CHECK(eventObject[0] == 0);         /* the reference given back; the handle keeps it */
    CHECK(createdType == NotificationEvent && createdState == TRUE && closedCount == 0);
    referencedType = (POBJECT_TYPE)eventObject;
    event = ((CREATE)form("IoCreateSynchronizationEvent"))(NULL, &handle);
    CHECK(referencedType == openedType);
    CHECK(event == (PKEVENT)&eventObject[1] && handle == (HANDLE)0x77 && eventObject[0] == 0);
    CHECK(createdType == SynchronizationEvent && createdState == TRUE && closedCount == 0);
    /* A failed create answers NULL. */
    createStatus = STATUS_UNSUCCESSFUL;
    CHECK(((CREATE)form("IoCreateNotificationEvent"))(NULL, &handle) == NULL);
    /* A failed reference closes the handle and answers NULL. */
    createStatus = STATUS_SUCCESS;
    refStatus = STATUS_UNSUCCESSFUL;
    closedCount = 0;
    CHECK(((CREATE)form("IoCreateNotificationEvent"))(NULL, &handle) == NULL);
    CHECK(closedCount == 1 && lastClosedHandle == (HANDLE)0x77);
    CHECK(eventObject[0] == 0);
    refStatus = STATUS_SUCCESS;
    /* A handle to another type must also be closed. */
    openedType = (POBJECT_TYPE)&otherTypeObject;
    closedCount = 0;
    CHECK(((CREATE)form("IoCreateSynchronizationEvent"))(NULL, &handle) == NULL);
    CHECK(referencedType == (POBJECT_TYPE)&eventTypeObject);
    CHECK(closedCount == 1 && lastClosedHandle == (HANDLE)0x77 && eventObject[0] == 0);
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
    unsigned int i;
    CHECK(advanced != NULL && !advanced() && !advanced());
    CHECK(mask != NULL && mask(27, 0x80, 1) == 0x20001b && mask(27, 0, 1) == 27);
    for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
        RtlInitUnicodeString(&name, held[i]);
        CHECK(lookup(&name) == NULL);
        CHECK(systemLookups == lookups);
    }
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
    };
    ULONG i;
    UNICODE_STRING common;
    UNICODE_STRING reg;
    UNICODE_STRING reg2;
    UNICODE_STRING absent;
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
    /* Before the VxD publishes what it registered, only the common table:
     * not the supplement's own names, which on 98 the VxD registers. */
    CHECK(lookup(&common) == slotExFreePool);
    CHECK(lookup(&reg) == NULL);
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
    for (i = 2; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        regs[i].Address = form(regs[i].Name);
        CHECK(regs[i].Address != NULL);
    }
    WkW120SetRegistered(regs, sizeof(regs) / sizeof(regs[0]));
    WkW120SetRegistered(regs, 1);
    for (i = 2; i < sizeof(regs) / sizeof(regs[0]); ++i) {
        WCHAR wide[32];
        UNICODE_STRING name;
        ULONG j;
        for (j = 0; regs[i].Name[j]; ++j)
            wide[j] = (WCHAR)regs[i].Name[j];
        wide[j] = 0;
        RtlInitUnicodeString(&name, wide);
        CHECK(lookup(&name) == regs[i].Address);
    }
    CHECK(lookup(&common) == slotExFreePool);
    CHECK(lookup(&reg) == (PVOID)0x7000);
    CHECK(lookup(&reg2) == (PVOID)0x7100);
    CHECK(lookup(&absent) == NULL);
}

static void *initCompleter(void *unused)
{
    (void)unused;
    {   /* give the waiter time to see the state running */
        int i;
        for (i = 0; i < 1000; ++i) sched_yield();
    }
    WkW120InitStatus = STATUS_UNSUCCESSFUL;
    WkW120State = 2;
    return NULL;
}

static void initStates(void)
{
    pthread_t t;
    WkW120InitStatus = STATUS_SUCCESS;
    WkW120State = 1;
    pthread_create(&t, NULL, initCompleter, NULL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    pthread_join(t, NULL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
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

    /* A probed MDL of three pages, advanced by one page and then by a part
     * of one: the span and frames move, the pages passed are not touched. */
    mdl = calloc(1, sizeof(MDL) + 3 * sizeof(PFN_NUMBER));
    mdl->MdlFlags = MDL_PAGES_LOCKED;
    mdl->StartVa = (PVOID)0x4000;
    mdl->ByteCount = 3 * PAGE_SIZE;
    frames = (PFN_NUMBER *)(mdl + 1);
    frames[0] = 0x1000; frames[1] = 0x1001; frames[2] = 0x1002;
    CHECK(advance(mdl, PAGE_SIZE) == STATUS_SUCCESS);
    CHECK(mdl->StartVa == (PVOID)0x5000 && mdl->ByteOffset == 0 && mdl->ByteCount == 2 * PAGE_SIZE);
    CHECK(frames[0] == 0x1001 && frames[1] == 0x1002);
    CHECK(mdl->MdlFlags == MDL_PAGES_LOCKED && mdl->MappedSystemVa == NULL);
    CHECK(advance(mdl, 0x100) == STATUS_SUCCESS);
    CHECK(mdl->StartVa == (PVOID)0x5000 && mdl->ByteOffset == 0x100 &&
          mdl->ByteCount == 2 * PAGE_SIZE - 0x100);
    CHECK(frames[0] == 0x1001 && frames[1] == 0x1002);
    /* Past the end: refused, unchanged. */
    CHECK(advance(mdl, 2 * PAGE_SIZE) == STATUS_INVALID_PARAMETER_2);
    CHECK(mdl->StartVa == (PVOID)0x5000 && mdl->ByteOffset == 0x100);
    /* To the end: no page left. */
    CHECK(advance(mdl, 2 * PAGE_SIZE - 0x100) == STATUS_SUCCESS);
    CHECK(mdl->ByteCount == 0);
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

    /* A nonpaged pool MDL: its system address is the pool's and moves. */
    mdl->MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    CHECK(advance(mdl, 0x10) == STATUS_SUCCESS);
    CHECK(mdl->MappedSystemVa == (PVOID)0x80004010 && mdl->ByteOffset == 0x10 &&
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
    typedef LONG (NTAPI *READ_MUTEX)(PRKMUTEX);
    typedef KIRQL (NTAPI *RAISE)(VOID);
    typedef VOID (NTAPI *ACQUIRE)(PKSPIN_LOCK, PKIRQL);
    typedef VOID (NTAPI *RELEASE)(PKSPIN_LOCK, KIRQL);
    typedef LONG (FASTCALL *ADD)(volatile LONG *, LONG);
    KMUTEX mutex;
    KSPIN_LOCK lock = 0;
    KIRQL old;
    LONG value = 2147483647L;
    READ_MUTEX readMutex = (READ_MUTEX)form("KeReadStateMutex");
    RAISE raise = (RAISE)form("KeRaiseIrqlToDpcLevel");
    ACQUIRE acquire = (ACQUIRE)form("KeAcquireSpinLock");
    RELEASE release = (RELEASE)form("KeReleaseSpinLock");
    ADD add = (ADD)form("InterlockedExchangeAdd");

    CHECK(readMutex && raise && acquire && release && add);
    if (!readMutex || !raise || !acquire || !release || !add) return;
    mutex.Header.SignalState = -2;
    CHECK(readMutex(&mutex) == -2);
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
    /* The 98 family has no native upcase pointer to call. */
    CHECK(provider && (PVOID)provider == entry->Address);
    if (!provider || (PVOID)provider != entry->Address) return;
    CHECK(provider(&text, TRUE, 1, &hash) == STATUS_SUCCESS);
    CHECK(hash == 0x0430u * 65599u + 0x00c9u);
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

int main(void)
{
    POBJECT_TYPE ntEventCell = (POBJECT_TYPE)&eventTypeObject;
    alarm(60);
    everyName();
    halSetBusData();
    dispatcherStep6();
    registryStep9();
    noImplementation();
    slist();
    workItem();
    completionContext();
    report();
    busyQueue();
    as2000();
    startRecord();
    asDefault();
    reuseIrp();
    deleteValue();
    nativeEventState();
    verifySuite();
    mapSpecifyCache();
    asDefault();
    events();
    as2000();
    ExEventObjectType = &ntEventCell;
    events();
    ExEventObjectType = &eventTypeObject;
    asDefault();
    forwardSync();
    sdLock();
    option();
    targets();
    lookup();
    lookup2000();
    version2000();
    as2000();
    interruptTable();
    mdlAdvance();
    asDefault();
    initStates();
    asDefault();
    portCls();
    hash98();
    step3Gate();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.SYS checks\n", checks);
    return 0;
}
