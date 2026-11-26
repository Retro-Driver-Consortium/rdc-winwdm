/* Host test of WKW120.SYS over a fake system (design record 0041, section
 * 10): every exported name found by WkW120Initialize, the S-list forms with a
 * system pop and a supplement push on one header and the CMPXCHG8B fallback,
 * the work item and completion context holding the device object referenced,
 * the asynchronous report's callback, KeRemoveByKeyDeviceQueueIfBusy busy and
 * idle, ZwDeleteValueKey's copy of an unterminated name, ExVerifySuite's
 * strings, MmMapLockedPagesSpecifyCache's flags, the lookup on both paths,
 * and WkW120Initialize's states.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <ntddk.h>
#include "wdmrtl.h"
#include "wdmsvc.h"
#include "wdmext.h"
#include "wdmsd.h"
#include "wkcc.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------------ */
/* The fake system                                                     */
/* ------------------------------------------------------------------ */

static void bump(void *object, long n) { ((long *)object)[-1] += n; }
static long refs(void *object) { return ((long *)object)[-1]; }

PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag)
{
    (void)type;
    (void)tag;
    return calloc(1, bytes);
}
VOID ExFreePool(PVOID block) { free(block); }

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
    queued = *item;
    ++queuedCount;
}

VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    (void)type;
    event->Header.SignalState = state;
}
LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    (void)increment;
    (void)wait;
    event->Header.SignalState = 1;
    return 0;
}
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    (void)object;
    (void)reason;
    (void)mode;
    (void)alertable;
    (void)timeout;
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
VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock) { (void)lock; }
KIRQL FASTCALL KfRaiseIrql(KIRQL to)
{
    KIRQL old = irql;
    if (to > irql) irql = to;
    return old;
}
VOID FASTCALL KfLowerIrql(KIRQL to) { irql = to; }
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock) { (void)lock; return irql; }
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL to) { (void)lock; irql = to; }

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
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mode;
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
static NTSTATUS createStatus = STATUS_SUCCESS;
NTSTATUS ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state)
{
    (void)access;
    (void)attributes;
    (void)state;
    createdType = type;
    *handle = (HANDLE)0x77;
    return createStatus;
}
NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID info)
{
    (void)handle;
    (void)access;
    (void)type;
    (void)mode;
    (void)info;
    *object = (PVOID)0x5000;
    return STATUS_SUCCESS;
}
NTSTATUS ZwClose(HANDLE handle) { (void)handle; return STATUS_SUCCESS; }

VOID IoInitializeIrp(PIRP irp, USHORT size, CCHAR stack)
{
    (void)size;
    (void)stack;
    irp->MdlAddress = NULL;
    irp->Flags = 0;
    irp->Cancel = FALSE;
    irp->CancelRoutine = NULL;
}

static PWSTR deletedName;
static ULONG deletedRelative;
NTSTATUS RtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value)
{
    deletedRelative = relative;
    deletedName = (PWSTR)value;
    return STATUS_SUCCESS;
}

ULONG KeQueryTimeIncrement(void) { return 100000; }
VOID ExAcquireFastMutex(PFAST_MUTEX mutex) { (void)mutex; }
VOID ExReleaseFastMutex(PFAST_MUTEX mutex) { (void)mutex; }
VOID KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d)
{
    (void)code;
    (void)a;
    (void)b;
    (void)c;
    (void)d;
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
NTSTATUS IoReportTargetDeviceChange(PDEVICE_OBJECT device, PVOID structure)
{
    (void)device;
    (void)structure;
    return STATUS_SUCCESS;
}
NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    (void)access;
    (void)attributes;
    *key = (HANDLE)0x88;
    return STATUS_SUCCESS;
}
static WCHAR suiteStrings[256];
static ULONG suiteBytes;
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, KEY_VALUE_INFORMATION_CLASS class,
    PVOID info, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *k = info;
    (void)key;
    (void)value;
    (void)class;
    (void)bytes;
    memcpy(k->Data, suiteStrings, suiteBytes);
    k->DataLength = suiteBytes;
    k->Type = REG_MULTI_SZ;
    *result = sizeof(*k) + suiteBytes;
    return STATUS_SUCCESS;
}
BOOLEAN IoIsWdmVersionAvailable(USHORT major, USHORT minor)
{
    (void)minor;
    return major == 1;
}
VOID IoReleaseCancelSpinLock(KIRQL to) { irql = to; }

typedef struct { const char *Name; ULONG Module; PVOID *Slot; } WK_W120_IMPORT;
static PVOID slotExFreePool = (PVOID)0x1000;
static PVOID slotKeFlush = (PVOID)0x2000;
const WK_W120_IMPORT WkW120Imports[] = {
    { "ExFreePool", 0, &slotExFreePool },
    { "KeFlushWriteBuffer", 1, &slotKeFlush },
    { 0, 0, 0 }
};

/* ------------------------------------------------------------------ */
/* Helpers over the generated table and the forms                      */
/* ------------------------------------------------------------------ */

extern volatile LONG WkW120State;
extern volatile NTSTATUS WkW120InitStatus;
extern volatile LONG WkW120Cx8;
typedef struct { const char *Name; ULONG Form; ULONG In2000; } WK_W120_TABENT;
extern WK_W120_TABENT WkW120Table[];
extern const ULONG WkW120Count;
extern PVOID W120Target[];

static ULONG indexOf(const char *name)
{
    ULONG i;
    for (i = 0; i < WkW120Count; ++i)
        if (!strcmp(WkW120Table[i].Name, name))
            return i;
    CHECK(!"name in the table");
    return 0;
}
static PVOID form(const char *name) { return W120Target[indexOf(name)]; }

/* ------------------------------------------------------------------ */
/* The checks                                                          */
/* ------------------------------------------------------------------ */

static void everyName(void)
{
    ULONG i;
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    for (i = 0; i < WkW120Count; ++i)
        CHECK(W120Target[i] != NULL);
}

static void slist(void)
{
    typedef PSLIST_ENTRY (NTAPI *POP)(PSLIST_HEADER);
    typedef PSLIST_ENTRY (NTAPI *PUSH)(PSLIST_HEADER, PSLIST_ENTRY);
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
    WkW120Cx8 = 0;
    CHECK(pop(&head) == NULL);
    CHECK(push(&head, a) == NULL);
    CHECK(push(&head, b) == a);
    CHECK(pop(&head) == b);
    CHECK(pop(&head) == a);
    CHECK(pop(&head) == NULL);
    WkW120Cx8 = 1;
    CHECK(push(&head, c) == NULL);
    CHECK(push(&head, b) == c);
    CHECK(pop(&head) == b);
    CHECK(pop(&head) == c);
    CHECK(pop(&head) == NULL);
    /* A system pop and a supplement push on one header: the header left empty
     * and its depth and sequence kept together. */
    memset(&head, 0, sizeof(head));
    CHECK(push(&head, a) == NULL && push(&head, b) == a);
    CHECK(pop(&head) == b && pop(&head) == a);
    WkW120Cx8 = 0;
    munmap(entries, 4096);
}

static void workItem(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef PIO_WORKITEM (NTAPI *ALLOC)(PDEVICE_OBJECT);
    typedef VOID (NTAPI *QUEUE)(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, WORK_QUEUE_TYPE, PVOID);
    typedef VOID (NTAPI *FREE)(PIO_WORKITEM);
    PIO_WORKITEM item;
    static int ran;
    static PDEVICE_OBJECT ranDevice;
    static PVOID ranContext;
    static VOID routine(PDEVICE_OBJECT d, PVOID ctx)
    {
        ran = 1;
        ranDevice = d;
        ranContext = ctx;
    }
    item = ((ALLOC)form("IoAllocateWorkItem"))(device);
    CHECK(item != NULL && refs(device) == 1);
    ran = 0;
    queuedCount = 0;
    ((QUEUE)form("IoQueueWorkItem"))(item, routine, CriticalWorkQueue, (PVOID)0xaa);
    CHECK(refs(device) == 2 && queuedCount == 1);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(ran && ranDevice == device && ranContext == (PVOID)0xaa && refs(device) == 1);
    ((FREE)form("IoFreeWorkItem"))(item);
    CHECK(refs(device) == 0);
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
    irp->Tail.Overlay.CurrentStackLocation = (PIO_STACK_LOCATION)((char *)irp + IoSizeOfIrp(2) - sizeof(IO_STACK_LOCATION));
    irp->CurrentLocation = 2;
    innerCalls = 0;
    CHECK(((SET)form("IoSetCompletionRoutineEx"))(device, irp, inner, (PVOID)0x33, TRUE, TRUE, TRUE) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    next = IoGetNextIrpStackLocation(irp);
    CHECK(next->CompletionRoutine != NULL && next->Context != NULL);
    CHECK(next->CompletionRoutine(device, irp, next->Context) == STATUS_SUCCESS);
    CHECK(innerCalls == 1 && innerContext == (PVOID)0x33 && refs(device) == 0);
    free(irp);
    freeDevice(device);
}

static void report(void)
{
    DEVICE_OBJECT *device = makeDevice();
    typedef NTSTATUS (NTAPI *REPORT)(PDEVICE_OBJECT, PVOID, PDEVICE_CHANGE_COMPLETE_CALLBACK, PVOID);
    static NTSTATUS gotStatus;
    static PDEVICE_OBJECT gotDevice;
    static PVOID gotContext;
    static VOID cb(PDEVICE_OBJECT d, PVOID ctx, NTSTATUS status)
    {
        gotDevice = d;
        gotContext = ctx;
        gotStatus = status;
    }
    CHECK(((REPORT)form("IoReportTargetDeviceChangeAsynchronous"))(device, (PVOID)0x11, cb, (PVOID)0x22) == STATUS_SUCCESS);
    CHECK(refs(device) == 1);
    queued.WorkerRoutine(queued.Parameter);
    CHECK(gotStatus == STATUS_SUCCESS && gotDevice == device && gotContext == (PVOID)0x22 && refs(device) == 0);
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

static void deleteValue(void)
{
    typedef NTSTATUS (NTAPI *DEL)(HANDLE, PUNICODE_STRING);
    WCHAR raw[8];
    UNICODE_STRING name;
    name.Buffer = raw;
    raw[0] = 'A';
    raw[1] = 'B';
    name.Length = 4;
    name.MaximumLength = 8;
    deletedName = NULL;
    CHECK(((DEL)form("ZwDeleteValueKey"))((HANDLE)0x99, &name) == STATUS_SUCCESS);
    CHECK(deletedRelative == RTL_REGISTRY_HANDLE && deletedName && deletedName[2] == 0);
    CHECK(((DEL)form("ZwDeleteValueKey"))((HANDLE)0x99, NULL) == STATUS_INVALID_PARAMETER);
}

static void verifySuite(void)
{
    typedef BOOLEAN (NTAPI *SUITE)(ULONG);
    SUITE suite = (SUITE)form("ExVerifySuite");
    WCHAR data[4];
    data[0] = 'E';
    data[1] = 'n';
    data[2] = 't';
    data[3] = 0;
    memcpy(suiteStrings, data, sizeof(data));
    suiteBytes = sizeof(data) + sizeof(WCHAR);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetRegistered(NULL, 0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(!suite(0x2));
    WkW120State = 0;
    WkW120SetSystemLookup((PVOID)0x1);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(suite(0x2) && !suite(0x1));
}

static void mapSpecifyCache(void)
{
    typedef PVOID (NTAPI *MAP)(PMDL, PVOID, MEMORY_CACHING_TYPE, PVOID, ULONG);
    MAP map = (MAP)form("MmMapLockedPagesSpecifyCache");
    MDL mdl;
    memset(&mdl, 0, sizeof(mdl));
    mapSetsMappedBit = 1;
    mappedVa = (PVOID)0x4000;
    CHECK(map(&mdl, NULL, MmCached, NULL, 0) == mappedVa);
    CHECK((mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0 && (mdl.MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    mdl.MdlFlags = MDL_MAPPING_CAN_FAIL;
    CHECK(map(&mdl, NULL, MmCached, NULL, 0) == mappedVa);
    CHECK(mdl.MdlFlags & MDL_MAPPING_CAN_FAIL);
    CHECK(map(&mdl, NULL, MmNonCached, NULL, 0) == NULL);
    mdl.MdlFlags = 0;
    mappedVa = NULL;
    CHECK(map(&mdl, NULL, MmCached, NULL, 0) == NULL);
    CHECK((mdl.MdlFlags & MDL_MAPPING_CAN_FAIL) == 0);
}

static void lookup(void)
{
    typedef PVOID (NTAPI *LOOKUP)(PUNICODE_STRING);
    LOOKUP lookup = (LOOKUP)form("MmGetSystemRoutineAddress");
    typedef struct { const char *Module; const char *Name; PVOID Address; } REG;
    static REG regs[2] = {
        { "ntoskrnl.exe", "RegName", (PVOID)0x7000 },
        { "hal.dll", "AnotherReg", (PVOID)0x7100 },
    };
    UNICODE_STRING common;
    UNICODE_STRING reg;
    UNICODE_STRING reg2;
    UNICODE_STRING absent;
    RtlInitUnicodeString(&common, L"ExFreePool");
    RtlInitUnicodeString(&reg, L"RegName");
    RtlInitUnicodeString(&reg2, L"AnotherReg");
    RtlInitUnicodeString(&absent, L"NotThere");
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetRegistered(regs, 2);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
    CHECK(lookup(&common) == slotExFreePool);
    CHECK(lookup(&reg) == (PVOID)0x7000);
    CHECK(lookup(&reg2) == (PVOID)0x7100);
    CHECK(lookup(&absent) == NULL);
}

static void initStates(void)
{
    pthread_t t;
    static void *completer(void *unused)
    {
        (void)unused;
        usleep(10000);
        WkW120InitStatus = STATUS_UNSUCCESSFUL;
        WkW120State = 2;
        return NULL;
    }
    WkW120InitStatus = STATUS_SUCCESS;
    WkW120State = 1;
    pthread_create(&t, NULL, completer, NULL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    pthread_join(t, NULL);
    CHECK(WkW120Initialize() == STATUS_UNSUCCESSFUL);
    WkW120State = 0;
    WkW120SetSystemLookup(NULL);
    WkW120SetRegistered(NULL, 0);
    CHECK(WkW120Initialize() == STATUS_SUCCESS);
}

int main(void)
{
    alarm(60);
    everyName();
    slist();
    workItem();
    completionContext();
    report();
    busyQueue();
    deleteValue();
    verifySuite();
    mapSpecifyCache();
    lookup();
    initStates();
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("PASS: %d WKW120.SYS checks\n", checks);
    return 0;
}
