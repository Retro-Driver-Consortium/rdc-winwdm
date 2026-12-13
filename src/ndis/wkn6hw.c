/* PCI NDIS 6 miniports on route A, design record 0112: interrupts and
 * per-processor DPCs, scatter-gather DMA, shared memory, ports and memory
 * space, bus data, the reader-writer locks and processor information.
 * Layouts and calling forms from WDK 7.1 ndis.h, ntddndis.h and wdm.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"
#include "wkn6sgalign.h"
#include "../kernel/wkcc.h"
#ifdef WK6_HW_ROUTE_9X
#define WKN_LOW_API WK6_API
#include "wknchunk.h"
#endif
#if defined(_MSC_VER) && _MSC_VER >= 1500
/* The compiler intrinsic (VS2008 SP1 and later); the WDK 7.1 kit has no intrin.h. */
void __cpuidex(int info[4], int leaf, int subleaf);
#pragma intrinsic(__cpuidex)
#endif

#ifdef WK6_PCI_HW

/* The Windows 2000 DDK aliases this to ExfInterlockedAddUlong, which NT 3.1
 * does not export; import the original name (as wkndishw.h does). */
#if defined(ExInterlockedAddUlong) && !defined(WK6_HW_ROUTE_9X)
#undef ExInterlockedAddUlong
NTKERNELAPI ULONG NTAPI ExInterlockedAddUlong(PULONG value, ULONG increment, PKSPIN_LOCK lock);
#endif

/* Route C counts active processors (record 0118); the 98 family has one
 * and exports neither KeNumberProcessors nor ExInterlockedAddUlong
 * (record 0119, section 4.10). Route A reads the import slot. */
#if !defined(WK6_HW_ROUTE_C) && !defined(WK6_HW_ROUTE_9X)
#ifdef _MSC_VER
#define processorSlot KeNumberProcessors
#else
extern const CCHAR * const processorSlot __asm__("__imp__KeNumberProcessors");
#endif
#endif

#define HW_TAG 0x77484b57UL                       /* "WKHw" */
#define WK6_DMA_SIGNATURE 0x44364b44U
#define WK6_MAX_CPUS 32
#define WK6_RESOURCE_CONFLICT 0xC001001EU         /* NDIS_STATUS_RESOURCE_CONFLICT */
#define WK6_OBJECT_SG_DMA 0x83
#define WK6_OBJECT_INTERRUPT 0x84
#define WK6_OBJECT_DEFAULT 0x80
#define WK6_SG_64BIT 1                            /* NDIS_SG_DMA_64_BIT_ADDRESS */
#define WK6_SG_WRITE 1                            /* NDIS_SG_LIST_WRITE_TO_DEVICE */
#define WK6_RWL_AT_DISPATCH 1                     /* NDIS_RWL_AT_DISPATCH_LEVEL */
#define WK6_ALL_NBLS 0xffffffffUL                 /* NDIS_INDICATE_ALL_NBLS */
#define WK6_LINE_BASED 1                          /* NDIS_CONNECT_LINE_BASED */
#define WK6_DMA_LIMIT_32 ((ULONGLONG)0xffffffffUL)

/* WDK 7.1 ndis.h: NDIS_MINIPORT_INTERRUPT_CHARACTERISTICS, revision 1. */
typedef BOOLEAN (WK6_API *WK6_ISR)(PVOID, PBOOLEAN, PULONG);
typedef VOID (WK6_API *WK6_INTERRUPT_DPC)(PVOID, PVOID, PVOID, PVOID);
typedef VOID (WK6_API *WK6_INTERRUPT_HANDLER)(PVOID);
typedef struct WK6_INTERRUPT_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WK6_ISR InterruptHandler;
    WK6_INTERRUPT_DPC InterruptDpcHandler;
    WK6_INTERRUPT_HANDLER DisableInterruptHandler, EnableInterruptHandler;
    BOOLEAN MsiSupported, MsiSyncWithAllMessages;
    PVOID MessageInterruptHandler, MessageInterruptDpcHandler;
    PVOID DisableMessageInterruptHandler, EnableMessageInterruptHandler;
    WKN6_U32 InterruptType;
    PVOID MessageInfoTable;
} WK6_INTERRUPT_CHARACTERISTICS;
#define WK6_SIZE_INTERRUPT_1 (offsetof(WK6_INTERRUPT_CHARACTERISTICS, MessageInfoTable) + sizeof(PVOID))

/* NDIS_RECEIVE_THROTTLE_PARAMETERS: MoreNblsPending is bit 0 of the second ULONG. */
typedef struct WK6_THROTTLE {
    ULONG MaxNblsToIndicate;
    ULONG Flags;
} WK6_THROTTLE;

/* GROUP_AFFINITY of the Windows 7 headers. */
typedef struct WK6_GROUP_AFFINITY {
    ULONG_PTR Mask;
    USHORT Group;
    USHORT Reserved[3];
} WK6_GROUP_AFFINITY;

/* NDIS_SG_DMA_DESCRIPTION, revision 1. */
typedef struct WK6_SG_DMA_DESCRIPTION {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, MaximumPhysicalMapping;
    WK6_PROCESS_SG ProcessSGListHandler;
    PVOID SharedMemAllocateCompleteHandler;
    WKN6_U32 ScatterGatherListSize;
} WK6_SG_DMA_DESCRIPTION;
#define WK6_SIZE_SG_DMA_1 (offsetof(WK6_SG_DMA_DESCRIPTION, ScatterGatherListSize) + sizeof(WKN6_U32))

/* The version 2 operations past PutScatterGatherList (XP DDK wdm.h); the
 * Windows 2000 DDK's DMA_OPERATIONS ends before them, so read them by Size. */
typedef NTSTATUS (NTAPI *WK6_CALCULATE_SG)(PDMA_ADAPTER, PMDL, PVOID, ULONG, PULONG, PULONG);
typedef NTSTATUS (NTAPI *WK6_BUILD_SG)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
    PDRIVER_LIST_CONTROL, PVOID, BOOLEAN, PVOID, ULONG);
typedef struct WK6_DMA_OPERATIONS_2 {
    ULONG Size;
    PVOID Version1[12];                  /* PutDmaAdapter through PutScatterGatherList */
    WK6_CALCULATE_SG CalculateScatterGatherList;
    WK6_BUILD_SG BuildScatterGatherList;
} WK6_DMA_OPERATIONS_2;

/* LOCK_STATE_EX (WDK 7.1 ndis.h, NDIS 6.20). */
typedef struct WK6_LOCK_STATE_EX {
    KIRQL OldIrql;
    UCHAR LockState;
    UCHAR Flags;
} WK6_LOCK_STATE_EX;
#define WK6_LOCK_READ 1
#define WK6_LOCK_WRITE 2

typedef struct WK6_RW_LOCK {
    KSPIN_LOCK Lock;
    ULONG Readers;
    ULONG Writer;                        /* processor number + 1, 0 for none */
    ULONG Depth;
} WK6_RW_LOCK;

/* NDIS_SYSTEM_PROCESSOR_INFO_EX and NDIS_PROCESSOR_INFO_EX (ntddndis.h). */
typedef struct WK6_PROCESSOR_INFO_EX {
    USHORT Group;
    UCHAR Number, Reserved;
    ULONG SocketId, CoreId, HyperThreadId;
    USHORT NodeId, NodeDistance;
} WK6_PROCESSOR_INFO_EX;
typedef struct WK6_SYSTEM_PROCESSOR_INFO_EX {
    WKN6_OBJECT_HEADER Header;
    ULONG Flags, ProcessorVendor, NumSockets, NumCores, NumCoresPerSocket;
    ULONG MaxHyperThreadingProcsPerCore, ProcessorInfoOffset, NumberOfProcessors;
    ULONG ProcessorInfoEntrySize;
} WK6_SYSTEM_PROCESSOR_INFO_EX;
#define WK6_SIZE_PROCESSOR_INFO_1 (offsetof(WK6_SYSTEM_PROCESSOR_INFO_EX, ProcessorInfoEntrySize) + sizeof(ULONG))
#define WK6_VENDOR_UNKNOWN 0
#define WK6_VENDOR_INTEL 1                        /* NdisProcessorVendorGenuinIntel */
#define WK6_VENDOR_AMD 2                          /* NdisProcessorVendorAuthenticAMD */

typedef struct WK6_INTERRUPT WK6_INTERRUPT;
typedef struct WK6_DMA WK6_DMA;

typedef struct WK6_CPU_DPC {
    KDPC Dpc;
    WK6_INTERRUPT *Owner;
    ULONG Number;
#ifdef WK6_HW_ROUTE_9X
    WK6_LATER Later;                     /* section 4.12: the DPC's run waits for event time */
    PVOID LaterContext;                  /* the context the waiting run was queued with */
#endif
} WK6_CPU_DPC;

struct WK6_INTERRUPT {
    ULONG Slot;
    struct WK6_HARDWARE *Hardware;
    PVOID Context;
    WK6_ISR Isr;
    WK6_INTERRUPT_DPC Dpc;
    PKINTERRUPT Object;
    KSPIN_LOCK CountLock;
    ULONG Count;                         /* queued or running DPCs */
    ULONG Closing, IsrEntries, SyncUsers, Producers;
    ULONG Processors;
    BOOLEAN Throttled;                   /* 6.20: the miniport's DPC reads the throttle */
#ifdef WK6_HW_ROUTE_9X
    WK6_LATER Continuation;
    PKDPC PrivateDpc;
    PVOID PrivateFirst, PrivateSecond;
#endif
    WK6_CPU_DPC Cpu[WK6_MAX_CPUS];
};

struct WK6_DMA {
    WK6_DMA *NextOpen;                    /* registrations under the core lock */
    WKN6_U32 Signature;
    PDMA_ADAPTER Adapter;
    PDEVICE_OBJECT Fdo;
    WK6_PROCESS_SG Process;
    struct WK6_HARDWARE *Owner;          /* cleared when the registration ends */
    KSPIN_LOCK RefsLock;
    ULONG Refs;                          /* the registration, calls in progress, lists out */
    ULONG Closed, Maximum;
#ifdef WK6_HW_ROUTE_C
    ULONG MapRegisters;
    ULONG Quarantined;                   /* HAL mapping left in former caller storage */
#endif
    BOOLEAN Wide;
    BOOLEAN Version2;                    /* the provider has the calculate and build operations */
#ifdef WK6_HW_ROUTE_9X
    struct WK6_BOUNCE *Bounce;           /* record 0119: the hardware's bounce pool, no DMA adapter */
#endif
    /* Record 0149: NdisMAllocateSharedMemoryAsync's adapter and the
     * description's SharedMemAllocateCompleteHandler (NULL: none given). */
    WK6_ADAPTER *Miniport;
    PVOID SharedComplete;
};

/* Raw mappings use caller storage; the provider call, execution routine and
 * mapping each hold the side record, independently of the registration. */
typedef struct WK6_RAW_SG {
    struct WK6_RAW_SG *Next;
    WK6_DMA *Dma;
    WK6_ADAPTER *Miniport;
    PSCATTER_GATHER_LIST Buffer;
    WK6_PROCESS_SG Complete;
    PVOID Context;
    ULONG Refs;
    BOOLEAN Write, Ready, Returning;
#ifdef WK6_HW_ROUTE_9X
    struct WK6_RAW_BOUNCE *Bounce;
#endif
} WK6_RAW_SG;

static WK6_DMA *openDmas;

/* One NdisMAllocateNetBufferSGList call (section 3.6): the caller's and
 * the execution routine's references, so neither reads the NET_BUFFER after
 * the handler may have completed its send; the refusal is kept here. */
typedef struct WK6_SG_CALL {
    WK6_DMA *Dma;
    PVOID Context;
    KSPIN_LOCK Lock;
    ULONG Refs;
    BOOLEAN Write, Refused;
#ifdef WK6_HW_ROUTE_C
    struct WK6_HARDWARE *Hw;             /* counted in its SgCalls until the routine returns */
#endif
} WK6_SG_CALL;

#ifdef WK6_HW_ROUTE_C
/* Record 0118: one common buffer the layer allocated for the miniport. */
typedef struct WK6_COMMON {
    struct WK6_COMMON *Next;
    PVOID Address;
    PHYSICAL_ADDRESS Physical;
    ULONG Bytes;
    BOOLEAN Cached;
} WK6_COMMON;
#endif

typedef struct WK6_HARDWARE {
    PCM_RESOURCE_LIST Raw, Translated;
    PDEVICE_OBJECT Pdo, Fdo, Next;
    BUS_INTERFACE_STANDARD Bus;
    BOOLEAN HaveBus, BusMaster;
    WK6_INTERRUPT *Interrupt;            /* reserved through connect and rundown */
    BOOLEAN InterruptAdmissionClosed, InterruptClosePending;
    WK6_DMA *Dma;
    BOOLEAN DmaRegistering;
    WK6_RAW_SG *RawLists;                 /* core lock, including pending buffer reservations */
    ULONG RawCalls, RawCallbacks, RawOutstanding;
    /* Record 0149: NdisMAllocateSharedMemoryAsync requests queued and not
     * yet started, under the core lock; the release orphans them. */
    struct WK6_SHARED_ASYNC *SharedAsync;
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: the lists are the layer's copies; shared memory comes
     * from the layer's own common-buffer adapter, which lives as long as
     * the hardware state, so a free after the scatter-gather deregistration
     * still finds it. */
    PDMA_ADAPTER Common;
    KSPIN_LOCK CommonLock;
    WK6_COMMON *Buffers;
    /* A free asked above PASSIVE_LEVEL (NDIS 6 allows DISPATCH_LEVEL; the
     * HAL's FreeCommonBuffer needs PASSIVE_LEVEL) waits here for the next
     * shared-memory call at PASSIVE_LEVEL or for the release of the state. */
    WK6_COMMON *Deferred;
    /* Record 0118: list requests whose execution routine has not returned
     * from the image's ProcessSGListHandler; the release waits for none, so
     * the image (unloadable on route C) is not left while its handler runs. */
    ULONG SgCalls;
#elif defined(WK6_HW_ROUTE_9X)
    /* Record 0119, section 4.10: the lists are the layer's copies; the
     * native map registers set up for shared memory, and what the miniport
     * holds of it. */
    BOOLEAN MapRegisters;
    KSPIN_LOCK SharedLock;
    struct WK6_SHARED *Shared;
    WKN_CHUNK_POOL OwnPool;             /* under SharedLock */
    struct WK6_BOUNCE *Bounce;           /* the pages scatter-gather lists are copied through */
    /* Record 0129: shared memory below 1 MB held back while the miniport's
     * MiniportInitializeEx runs (wknlowhold.h). */
    WKN_LOW_HOLD LowHold;
    /* The same for the layer's contiguous chunks and large blocks,
     * taken from NTKERN where NDIS refuses. */
    WKN_LOW_HOLD OwnHold;
#endif
} WK6_HARDWARE;

/* ------------------------------------------------------------ binding */

typedef VOID (WK6_API *HW_DEVICE_PROPERTY)(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *,
    PDEVICE_OBJECT *, PVOID *, PVOID *);
typedef VOID (WK6_API *HW_SET_ATTRIBUTES)(PVOID, PVOID, UINT, ULONG, ULONG);
typedef WKN_STATUS (WK6_API *HW_REGISTER_PORTS)(PVOID *, PVOID, UINT, UINT);
typedef VOID (WK6_API *HW_DEREGISTER_PORTS)(PVOID, UINT, UINT, PVOID);
typedef WKN_STATUS (WK6_API *HW_MAP)(PVOID *, PVOID, PHYSICAL_ADDRESS, UINT);
typedef VOID (WK6_API *HW_ALLOCATE_SHARED)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
typedef VOID (WK6_API *HW_FREE_SHARED)(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
typedef ULONG (NTAPI *HW_CURRENT_PROCESSOR)(VOID);
typedef VOID (NTAPI *HW_TARGET_DPC)(PKDPC, CCHAR);
typedef VOID (NTAPI *HW_SET_AFFINITY)(KAFFINITY);
typedef VOID (NTAPI *HW_REVERT_AFFINITY)(VOID);

static HW_DEVICE_PROPERTY lowerProperty;
static HW_SET_ATTRIBUTES lowerAttributes;
static HW_REGISTER_PORTS lowerRegisterPorts;
static HW_DEREGISTER_PORTS lowerDeregisterPorts;
static HW_MAP lowerMap;
static HW_ALLOCATE_SHARED lowerAllocateShared;
static HW_FREE_SHARED lowerFreeShared;
static HW_CURRENT_PROCESSOR currentProcessor;
static HW_TARGET_DPC targetDpc;
static HW_SET_AFFINITY setAffinity;
static HW_REVERT_AFFINITY revertAffinity;
/* Record 0119, easy-names amendment: NdisSetPeriodicTimer on route A. */
typedef BOOLEAN (NTAPI *HW_SET_TIMER_EX)(PKTIMER, LARGE_INTEGER, LONG, PKDPC);
static HW_SET_TIMER_EX setTimerEx;
static ULONG_PTR lastInterruptHandle;
#if defined(WK6_TEST) || defined(_M_AMD64)
static KSPIN_LOCK interruptRegistryLock;
#else
static volatile long interruptRegistryLock;
#endif
static struct {
    PVOID Handle;                       /* nonzero only while published */
    WK6_INTERRUPT *Record;              /* reserved through rundown */
} liveInterrupts[64];

static WK6_SYSTEM_PROCESSOR_INFO_EX topology;
static WK6_PROCESSOR_INFO_EX processors[WK6_MAX_CPUS];
static BOOLEAN topologyRead;

static PVOID systemRoutine(PCWSTR text)
{
#ifdef WK6_HW_ROUTE_9X
    /* No MmGetSystemRoutineAddress on the 98 family (record 0119, section
     * 4.1): the processor and affinity routines are absent, one processor. */
    (void)text;
    return NULL;
#else
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, text);
    return MmGetSystemRoutineAddress(&name);
#endif
}

static ULONG processorCount(void)
{
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: the DDKs of 2000 and XP declare KeNumberProcessors in
     * different forms; the active set is numbered from 0 without gaps. */
    KAFFINITY active = KeQueryActiveProcessors();
    ULONG count = 0;
    while (active) {
        count += (ULONG)(active & 1);
        active >>= 1;
    }
#elif defined(WK6_HW_ROUTE_9X)
    ULONG count = 1;
#else
    ULONG count = (ULONG)(UCHAR)*processorSlot;
#endif
    if (!count) count = 1;
    return count > WK6_MAX_CPUS ? WK6_MAX_CPUS : count;
}

static ULONG thisProcessor(void)
{
    ULONG number = currentProcessor ? currentProcessor() : 0;
    return number < WK6_MAX_CPUS ? number : 0;
}

/* Record 0119, processor-counts amendment */
WK6_LIBRARY ULONG Wk6CountsProcessorIndex(void)
{
    ULONG index = thisProcessor();
    return index < processorCount() ? index : 0;
}

static void hwZero(PVOID memory, size_t bytes)
{
    PUCHAR p = memory;
    while (bytes--) *p++ = 0;
}

static VOID readTopology(void);
#ifdef WK6_HW_ROUTE_9X
static VOID hw9xBind(PVOID (*lookup)(const char *));
static BOOLEAN hw9xHaveLater(void);
#endif

#ifdef WK6_HW_ROUTE_C
static ULONG NTAPI inlineProcessor(VOID)
{
    return (ULONG)KeGetCurrentProcessorNumber();
}

/* The first full descriptor of a list, copied into the layer's pool: the
 * native NDIS owns the start request's lists (record 0118). */
static PCM_RESOURCE_LIST copyList(PCM_RESOURCE_LIST list)
{
    PCM_RESOURCE_LIST copy;
    ULONG count = list->List[0].PartialResourceList.Count, bytes, i;
    if (count > 0x1000) return NULL;
    bytes = (ULONG)FIELD_OFFSET(CM_RESOURCE_LIST, List[0].PartialResourceList.PartialDescriptors) +
        count * (ULONG)sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
    copy = ExAllocatePoolWithTag(NonPagedPool, bytes, HW_TAG);
    if (!copy) return NULL;
    for (i = 0; i < bytes; ++i) ((PUCHAR)copy)[i] = ((const UCHAR *)list)[i];
    copy->Count = 1;
    return copy;
}

static VOID freeBuffer(WK6_HARDWARE *hw, WK6_COMMON *buffer)
{
    hw->Common->DmaOperations->FreeCommonBuffer(hw->Common, buffer->Bytes, buffer->Physical,
        buffer->Address, buffer->Cached);
    ExFreePool(buffer);
}

/* At PASSIVE_LEVEL, inside a shared-memory call or the release of the state:
 * the frees asked above PASSIVE_LEVEL since the last one. No worker is used,
 * so nothing outlives the hardware state or runs after the image is gone. */
static VOID freeDeferred(WK6_HARDWARE *hw)
{
    WK6_COMMON *list;
    KIRQL old;
    KeAcquireSpinLock(&hw->CommonLock, &old);
    list = hw->Deferred;
    hw->Deferred = NULL;
    KeReleaseSpinLock(&hw->CommonLock, old);
    while (list) {
        WK6_COMMON *next = list->Next;
        freeBuffer(hw, list);
        list = next;
    }
}
#endif

/* Section 3.11: a refusal is traced only at DISPATCH_LEVEL or below; above
 * it DbgPrint can deadlock with the debugger, so nothing is printed. */
static BOOLEAN traceable(void)
{
    return KeGetCurrentIrql() <= DISPATCH_LEVEL;
}

/* Route A's lower names come from WKNDIS.SYS through the host's lookup;
 * the kernel names that a system may lack are looked up here, once. */
BOOLEAN Wk6HwBind(PVOID (*lookup)(const char *))
{
#define HW_BIND(field, type, name) field = (type)lookup(name)
    HW_BIND(lowerProperty, HW_DEVICE_PROPERTY, "NdisMGetDeviceProperty");
    HW_BIND(lowerAttributes, HW_SET_ATTRIBUTES, "NdisMSetAttributesEx");
    HW_BIND(lowerRegisterPorts, HW_REGISTER_PORTS, "NdisMRegisterIoPortRange");
    HW_BIND(lowerDeregisterPorts, HW_DEREGISTER_PORTS, "NdisMDeregisterIoPortRange");
    HW_BIND(lowerMap, HW_MAP, "NdisMMapIoSpace");
    HW_BIND(lowerAllocateShared, HW_ALLOCATE_SHARED, "NdisMAllocateSharedMemory");
    HW_BIND(lowerFreeShared, HW_FREE_SHARED, "NdisMFreeSharedMemory");
#undef HW_BIND
#ifdef WK6_HW_ROUTE_9X
    hw9xBind(lookup);
#endif
    currentProcessor = (HW_CURRENT_PROCESSOR)systemRoutine(L"KeGetCurrentProcessorNumber");
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: x86 XP and 2000 export no KeGetCurrentProcessorNumber;
     * the DDK reads it from the processor control region. */
    if (!currentProcessor) currentProcessor = inlineProcessor;
#endif
    targetDpc = (HW_TARGET_DPC)systemRoutine(L"KeSetTargetProcessorDpc");
    setAffinity = (HW_SET_AFFINITY)systemRoutine(L"KeSetSystemAffinityThread");
    revertAffinity = (HW_REVERT_AFFINITY)systemRoutine(L"KeRevertToUserAffinityThread");
    setTimerEx = (HW_SET_TIMER_EX)systemRoutine(L"KeSetTimerEx");
    if (!topologyRead) readTopology();
#ifdef WK6_HW_ROUTE_9X
    /* Section 4.12: without the event-time queue the interrupt DPC would run
     * above interrupted protocol code; PCI adapters are then served without
     * hardware, as with any other name missing. */
    if (!hw9xHaveLater()) return FALSE;
#endif
    return lowerProperty != NULL;
}

/* ------------------------------------------------------------ the adapter's resources */

static PCM_PARTIAL_RESOURCE_LIST partialList(PCM_RESOURCE_LIST list)
{
    return list && list->Count ? &list->List[0].PartialResourceList : NULL;
}

static WK6_HARDWARE *enterHardware(PVOID handle, WK6_ADAPTER **out)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    *out = a;
    if (a && a->Hardware) return a->Hardware;
    if (a) Wk6ReleaseAdapter(a);
    *out = NULL;
    return NULL;
}

static VOID leaveHardware(WK6_ADAPTER *a)
{
    if (a) Wk6ReleaseAdapter(a);
}

static NTSTATUS NTAPI interfaceDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static const GUID busInterfaceStandard =
    { 0x496b8280, 0x6f25, 0x11d0, { 0xbe, 0xaf, 0x08, 0x00, 0x2b, 0xe2, 0x09, 0x2f } };

/* Record 0112, section 3.4: the standard bus interface of the PDO, asked of
 * the next lower device at PASSIVE_LEVEL; kept with a PDO reference. */
static VOID queryBusInterface(WK6_HARDWARE *hw)
{
    KEVENT done;
    PIRP irp;
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    if (!hw->Next) return;
    irp = IoAllocateIrp(hw->Next->StackSize, FALSE);
    if (!irp) return;
    hwZero(&hw->Bus, sizeof(hw->Bus));
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;
    irp->IoStatus.Information = 0;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_PNP;
    next->MinorFunction = IRP_MN_QUERY_INTERFACE;
    next->Parameters.QueryInterface.InterfaceType = &busInterfaceStandard;
    next->Parameters.QueryInterface.Size = sizeof(BUS_INTERFACE_STANDARD);
    next->Parameters.QueryInterface.Version = 1;
    next->Parameters.QueryInterface.Interface = (PINTERFACE)&hw->Bus;
    next->Parameters.QueryInterface.InterfaceSpecificData = NULL;
    IoSetCompletionRoutine(irp, interfaceDone, &done, TRUE, TRUE, TRUE);
    if (IoCallDriver(hw->Next, irp) == STATUS_PENDING)
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = irp->IoStatus.Status;
    IoFreeIrp(irp);
    if (NT_SUCCESS(status) && hw->Bus.GetBusData && hw->Bus.SetBusData) {
        ObReferenceObject(hw->Pdo);
        hw->HaveBus = TRUE;
    } else {
        hwZero(&hw->Bus, sizeof(hw->Bus));
    }
}

static BOOLEAN pciLists(PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    PCM_PARTIAL_RESOURCE_LIST r = partialList(raw), t = partialList(translated);
    return r && t && raw->List[0].InterfaceType == PCIBus && r->Count == t->Count && r->Count;
}

static VOID retireInterrupts(WK6_HARDWARE *hw);
static VOID stopInterruptRegistration(WK6_ADAPTER *a);
static BOOLEAN closeDma(PVOID handle, WK6_HARDWARE *owner);
static VOID abandonRawLists(WK6_HARDWARE *hw);

/* Record 0149: one NdisMAllocateSharedMemoryAsync request. While queued it
 * holds no adapter reference (a halt or start can run on the worker ahead of
 * it, as the core's hang and OID items allow); it is listed on the hardware
 * state instead, and the release of that state orphans it (Adapter NULL), so
 * the item, when it runs, only frees itself. */
typedef VOID (WK6_API *WK6_SHARED_DONE)(PVOID, PVOID, PHYSICAL_ADDRESS *, ULONG, PVOID);
typedef struct WK6_SHARED_ASYNC {
    struct WK6_SHARED_ASYNC *Next;
    WORK_QUEUE_ITEM Item;                /* the executive item of a resident route */
    PVOID Lower;                         /* the route's core work, else NULL */
    const WK6_BENEATH *Beneath;
    WK6_ADAPTER *Adapter;                /* under the core lock; NULL once orphaned */
    WK6_SHARED_DONE Complete;
    ULONG Bytes;
    BOOLEAN Cached;
    PVOID Context;
} WK6_SHARED_ASYNC;

static VOID orphanSharedAsync(WK6_HARDWARE *hw)
{
    KIRQL irql;
    Wk6Lock(&irql);
    while (hw->SharedAsync) {
        WK6_SHARED_ASYNC *request = hw->SharedAsync;
        hw->SharedAsync = request->Next;
        request->Next = NULL;
        request->Adapter = NULL;
    }
    Wk6Unlock(irql);
}

/* The halt's hook (wkn6core.h, HaltSharedAsync): each request still queued
 * is taken off the list and completed here with the failure form, one at a
 * time, its fields copied under the lock since its own item, once orphaned,
 * frees it. The halt already refuses new requests; one whose item has
 * started is the item's to complete, and the halt waits for its call. */
static VOID haltSharedAsync(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    for (;;) {
        WK6_SHARED_ASYNC *request;
        WK6_SHARED_DONE complete = NULL;
        ULONG bytes = 0;
        PVOID context = NULL;
        PHYSICAL_ADDRESS pa;
        KIRQL irql;
        Wk6Lock(&irql);
        request = hw->SharedAsync;
        if (request) {
            hw->SharedAsync = request->Next;
            request->Next = NULL;
            request->Adapter = NULL;
            complete = request->Complete;
            bytes = request->Bytes;
            context = request->Context;
        }
        Wk6Unlock(irql);
        if (!request) break;
        pa.QuadPart = 0;
        complete(a->Context, NULL, &pa, bytes, context);
    }
}

#ifdef WK6_HW_ROUTE_9X
/* Record 0119, section 4.10: the 98 family's resources, scatter-gather
 * bounce pages, shared memory and bus data over its native NDIS 5.0. */
#include "wkn6hw9x.c"
#else
static WKN6_STATUS prepareHardware(WK6_ADAPTER *a, PVOID *resources)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL, next = NULL;
    PVOID raw = NULL, translated = NULL;
    WK6_HARDWARE *hw;
    *resources = NULL;
    if (!lowerProperty) return WKN6_STATUS_SUCCESS;
    lowerProperty(a->Lower, &pdo, &fdo, &next, &raw, &translated);
    if (!pdo || !pciLists(raw, translated)) return WKN6_STATUS_SUCCESS;   /* a USB adapter */
    hw = ExAllocatePoolWithTag(NonPagedPool, sizeof(*hw), HW_TAG);
    if (!hw) return WKN6_STATUS_RESOURCES;
    hwZero(hw, sizeof(*hw));
#ifdef WK6_HW_ROUTE_C
    KeInitializeSpinLock(&hw->CommonLock);
    hw->Raw = copyList(raw);
    hw->Translated = copyList(translated);
    if (!hw->Raw || !hw->Translated) {
        if (hw->Raw) ExFreePool(hw->Raw);
        if (hw->Translated) ExFreePool(hw->Translated);
        ExFreePool(hw);
        return WKN6_STATUS_RESOURCES;
    }
#else
    hw->Raw = raw;
    hw->Translated = translated;
#endif
    hw->Pdo = pdo;
    hw->Fdo = fdo;
    hw->Next = next;
    queryBusInterface(hw);
    a->Hardware = hw;
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: the native attributes before any claim the image makes in
     * its MiniportInitializeEx, bus master or not (deserialized, PCI); the
     * layer's call at the end of the initialize sets them in full. */
    if (lowerAttributes) lowerAttributes(a->Lower, a, 0, 0x20UL, (ULONG)PCIBus);
#endif
    *resources = partialList(hw->Translated);
    DbgPrint("wkndis6: PCI adapter, %lu descriptors, bus interface %s\n",
        (ULONG)partialList(hw->Translated)->Count, hw->HaveBus ? "kept" : "absent");
    return WKN6_STATUS_SUCCESS;
}
#endif

/* Record 0112, section 3.2: inside NdisMSetMiniportAttributes, while the
 * NDIS 5 host still takes NdisMSetAttributesEx for the initializing adapter. */
static VOID busMaster(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    hw->BusMaster = TRUE;
    if (lowerAttributes) lowerAttributes(a->Lower, a, 0, 0x20UL | 0x08UL, (ULONG)PCIBus);
}

#ifndef WK6_HW_ROUTE_9X
#ifdef WK6_HW_ROUTE_C
static VOID pause1ms(void);
#endif

static VOID releaseHardware(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    orphanSharedAsync(hw);
#ifdef WK6_HW_ROUTE_C
    while (ExInterlockedAddUlong(&hw->SgCalls, 0, &hw->CommonLock)) pause1ms();
#endif
    retireInterrupts(hw);
    if (closeDma(NULL, hw))
        DbgPrint("wkndis6: NdisMDeregisterScatterGatherDma after the halt, for the miniport\n");
    abandonRawLists(hw);
#ifdef WK6_HW_ROUTE_C
    /* What the miniport left after its halt, as WKNDIS.SYS releases it on
     * route A (record 0069, section 3.5); before the PDO reference goes. */
    freeDeferred(hw);
    while (hw->Buffers) {
        WK6_COMMON *left = hw->Buffers;
        hw->Buffers = left->Next;
        DbgPrint("wkndis6: NdisMFreeSharedMemory of %lu bytes after the halt, for the miniport\n", left->Bytes);
        hw->Common->DmaOperations->FreeCommonBuffer(hw->Common, left->Bytes, left->Physical,
            left->Address, left->Cached);
        ExFreePool(left);
    }
    if (hw->Common) hw->Common->DmaOperations->PutDmaAdapter(hw->Common);
    ExFreePool(hw->Raw);
    ExFreePool(hw->Translated);
#endif
    if (hw->HaveBus) {
        if (hw->Bus.InterfaceDereference) hw->Bus.InterfaceDereference(hw->Bus.Context);
        ObDereferenceObject(hw->Pdo);
        hw->HaveBus = FALSE;
    }
    a->Hardware = NULL;
    ExFreePool(hw);
}
#endif

VOID Wk6HwRoute(WK6_BENEATH *route)
{
    route->PrepareHardware = prepareHardware;
    route->BusMaster = busMaster;
    route->ReleaseHardware = releaseHardware;
    route->StopInterruptRegistration = stopInterruptRegistration;
    route->HaltSharedAsync = haltSharedAsync;
#ifdef WK6_HW_ROUTE_9X
    route->InitializeReturned = hw9xLowClose;
#endif
}

/* ------------------------------------------------------------ ports and memory space */

/* Whether [address, address + length) lies wholly inside the descriptor;
 * the port and memory forms share one layout. */
static BOOLEAN spanInside(PCM_PARTIAL_RESOURCE_DESCRIPTOR d, UCHAR type, ULONGLONG address, ULONG length)
{
    ULONGLONG base = (ULONGLONG)d->u.Memory.Start.QuadPart;
    ULONG size = d->u.Memory.Length;
    return d->Type == type && length && length <= size && address >= base && address - base <= size - length;
}

/* Section 3.3: every index is looked at. A span in one raw descriptor goes
 * down as it is, unless a translated descriptor of another index holds it
 * too; a span in no raw descriptor and in exactly one translated one goes
 * down as the raw descriptor at the same index, of the same type, only if
 * the whole span fits that raw descriptor. Anything else that matches is
 * ambiguous or invalid: FALSE. A span in no descriptor goes down unchanged,
 * for the host to refuse. */
static BOOLEAN rawSpan(WK6_HARDWARE *hw, UCHAR type, ULONGLONG *address, ULONG length)
{
    PCM_PARTIAL_RESOURCE_LIST raw = partialList(hw->Raw), cooked = partialList(hw->Translated);
    PCM_PARTIAL_RESOURCE_DESCRIPTOR r, t;
    ULONG i, inRaw = 0, inCooked = 0, rawAt = 0, cookedAt = 0;
    ULONGLONG offset;
    for (i = 0; i < raw->Count; ++i) {
        if (spanInside(&raw->PartialDescriptors[i], type, *address, length)) {
            ++inRaw;
            rawAt = i;
        }
        if (spanInside(&cooked->PartialDescriptors[i], type, *address, length)) {
            ++inCooked;
            cookedAt = i;
        }
    }
    if (inRaw > 1) return FALSE;
    if (inRaw == 1) {
        /* A translated match at any index but the raw one is ambiguous. */
        for (i = 0; i < raw->Count; ++i)
            if (i != rawAt && spanInside(&cooked->PartialDescriptors[i], type, *address, length)) return FALSE;
        return TRUE;
    }
    if (!inCooked) return TRUE;
    if (inCooked > 1) return FALSE;
    r = &raw->PartialDescriptors[cookedAt];
    t = &cooked->PartialDescriptors[cookedAt];
    offset = *address - (ULONGLONG)t->u.Memory.Start.QuadPart;
    if (r->Type != type || offset > r->u.Memory.Length || length > r->u.Memory.Length - offset ||
        (ULONGLONG)r->u.Memory.Start.QuadPart > ~(ULONGLONG)0 - offset)
        return FALSE;
    *address = (ULONGLONG)r->u.Memory.Start.QuadPart + offset;
    return TRUE;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterIoPortRange(PVOID *offset, PVOID handle, UINT port, UINT count)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw = enterHardware(handle, &a);
    ULONGLONG start = port;
    WKN6_STATUS status = WKN6_STATUS_RESOURCES;
    if (offset) *offset = NULL;
    if (hw && offset && lowerRegisterPorts) {
        if (!rawSpan(hw, CmResourceTypePort, &start, count)) status = WK6_RESOURCE_CONFLICT;
        else status = (WKN6_STATUS)lowerRegisterPorts(offset, a->Lower, (UINT)start, count);
    }
    leaveHardware(a);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterIoPortRange(PVOID handle, UINT port, UINT count, PVOID offset)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw = enterHardware(handle, &a);
    ULONGLONG start = port;
    if (hw && lowerDeregisterPorts && rawSpan(hw, CmResourceTypePort, &start, count))
        lowerDeregisterPorts(a->Lower, (UINT)start, count, offset);
    leaveHardware(a);
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMMapIoSpace(PVOID *address, PVOID handle,
    PHYSICAL_ADDRESS physical, UINT length)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw = enterHardware(handle, &a);
    ULONGLONG start = (ULONGLONG)physical.QuadPart;
    WKN6_STATUS status = WKN6_STATUS_RESOURCES;
    if (address) *address = NULL;
    if (hw && address && lowerMap) {
        if (!rawSpan(hw, CmResourceTypeMemory, &start, length)) status = WK6_RESOURCE_CONFLICT;
        else {
            physical.QuadPart = (LONGLONG)start;
            status = (WKN6_STATUS)lowerMap(address, a->Lower, physical, length);
        }
    }
    leaveHardware(a);
    return status;
}

/* Section 3.6: after a scatter-gather registration, the order of
 * MiniportInitializeEx; a free always reaches the host. */
WK6_LIBRARY VOID WK6_API NdisMAllocateSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID *address, PHYSICAL_ADDRESS *physical)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    const char *why = NULL;
    if (address) *address = NULL;
    if (physical) physical->QuadPart = 0;
    /* Above DISPATCH_LEVEL (a caller bug: the call is PASSIVE_LEVEL only)
     * refused silently, before the adapter lookup takes a spin lock and
     * before any DbgPrint (section 3.11). */
    if (!traceable()) return;
    if (!address || !physical) {
        DbgPrint("wkndis6: NdisMAllocateSharedMemory of %lu bytes refused: no output pointer\n", bytes);
        return;
    }
    hw = enterHardware(handle, &a);
    if (!hw) why = "no PCI resources";
    else if (!hw->Dma) why = "no scatter-gather registration";
#ifdef WK6_HW_ROUTE_C
    else if (!bytes || !hw->Common) why = "no common-buffer adapter";
    else if (KeGetCurrentIrql() != PASSIVE_LEVEL) why = "not at PASSIVE_LEVEL";
    else {
        WK6_COMMON *buffer;
        KIRQL old;
        freeDeferred(hw);
        buffer = ExAllocatePoolWithTag(NonPagedPool, sizeof(*buffer), HW_TAG);
        if (buffer) buffer->Address = hw->Common->DmaOperations->AllocateCommonBuffer(hw->Common, bytes,
            &buffer->Physical, cached);
        if (!buffer || !buffer->Address) {
            if (buffer) ExFreePool(buffer);
            why = "the common buffer was not allocated";
        } else {
            buffer->Bytes = bytes;
            buffer->Cached = cached;
            KeAcquireSpinLock(&hw->CommonLock, &old);
            buffer->Next = hw->Buffers;
            hw->Buffers = buffer;
            KeReleaseSpinLock(&hw->CommonLock, old);
            *address = buffer->Address;
            *physical = buffer->Physical;
        }
    }
#else
    else if (!lowerAllocateShared) why = "no lower allocator";
#ifdef WK6_HW_ROUTE_9X
    else why = hw9xAllocateShared(a, hw, bytes, cached, address, physical);
#else
    else {
        lowerAllocateShared(a->Lower, bytes, cached, address, physical);
        if (!*address) why = "the host's allocation failed";
    }
#endif
#endif
    if (why) DbgPrint("wkndis6: NdisMAllocateSharedMemory of %lu bytes refused: %s\n", bytes, why);
    leaveHardware(a);
}

WK6_LIBRARY VOID WK6_API NdisMFreeSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID address, PHYSICAL_ADDRESS physical)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw = enterHardware(handle, &a);
#ifdef WK6_HW_ROUTE_C
    /* A buffer the layer allocated for this adapter is freed with the size
     * and caching it was allocated with; anything else is not touched. */
    if (hw && address) {
        WK6_COMMON **link, *found = NULL;
        KIRQL old;
        KeAcquireSpinLock(&hw->CommonLock, &old);
        for (link = &hw->Buffers; *link; link = &(*link)->Next)
            if ((*link)->Address == address) {
                found = *link;
                *link = found->Next;
                break;
            }
        if (found && old != PASSIVE_LEVEL) {       /* the caller's level, before the lock */
            found->Next = hw->Deferred;
            hw->Deferred = found;
            found = NULL;
            KeReleaseSpinLock(&hw->CommonLock, old);
        } else {
            KeReleaseSpinLock(&hw->CommonLock, old);
            if (found) freeBuffer(hw, found);
            else if (traceable())
                DbgPrint("wkndis6: NdisMFreeSharedMemory of %lu bytes ignored: not allocated here\n", bytes);
            if (old == PASSIVE_LEVEL) freeDeferred(hw);
        }
    }
    (void)cached;
    (void)physical;
#elif defined(WK6_HW_ROUTE_9X)
    if (hw && address && lowerFreeShared) hw9xFreeShared(a, hw, bytes, address);
    (void)cached;
    (void)physical;
#else
    if (hw && address && lowerFreeShared) lowerFreeShared(a->Lower, bytes, cached, address, physical);
#endif
    leaveHardware(a);
}

/* ------------------------------------------------------------ bus data */

static WKN6_U32 busData(PVOID handle, WKN6_U32 space, WKN6_U32 offset, PVOID data, WKN6_U32 length, int write)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    WKN6_U32 done = 0;
    if (!data || !length || KeGetCurrentIrql() > DISPATCH_LEVEL) return 0;
    hw = enterHardware(handle, &a);
    if (hw && hw->HaveBus)
        done = write ? hw->Bus.SetBusData(hw->Bus.Context, space, data, offset, length) :
            hw->Bus.GetBusData(hw->Bus.Context, space, data, offset, length);
#ifdef WK6_HW_ROUTE_9X
    else if (hw) done = hw9xSlotData(a, space, offset, data, length, write);
#endif
    leaveHardware(a);
    return done;
}

WK6_LIBRARY WKN6_U32 WK6_API NdisMGetBusData(PVOID handle, WKN6_U32 space,
    WKN6_U32 offset, PVOID data, WKN6_U32 length)
{
    return busData(handle, space, offset, data, length, 0);
}

WK6_LIBRARY WKN6_U32 WK6_API NdisMSetBusData(PVOID handle, WKN6_U32 space,
    WKN6_U32 offset, PVOID data, WKN6_U32 length)
{
    return busData(handle, space, offset, data, length, 1);
}

/* ------------------------------------------------------------ interrupts */

#ifdef WK6_ROUTE_A_TEST
static void (*interruptTestHook)(unsigned);

void Wk6HwTestInterruptHook(void (*hook)(unsigned))
{
    interruptTestHook = hook;
}
#define WK6_INTERRUPT_TEST(point) do { if (interruptTestHook) interruptTestHook(point); } while (0)
#else
#define WK6_INTERRUPT_TEST(point) ((void)0)
#endif

static ULONG countAdd(WK6_INTERRUPT *irq, ULONG increment)
{
    return ExInterlockedAddUlong(&irq->Count, increment, &irq->CountLock);
}

static BOOLEAN isClosing(WK6_INTERRUPT *irq)
{
    return ExInterlockedAddUlong(&irq->Closing, 0, &irq->CountLock) != 0;
}

/* Count each successful insertion through dispatch or confirmed cancellation. */
static BOOLEAN queueOn(WK6_INTERRUPT *irq, ULONG cpu, PVOID context)
{
    countAdd(irq, 1);
    if (isClosing(irq) || cpu >= irq->Processors || (!targetDpc && cpu != thisProcessor()) ||
        !KeInsertQueueDpc(&irq->Cpu[cpu].Dpc, context, NULL)) {
        countAdd(irq, (ULONG)-1);
        return FALSE;
    }
    return TRUE;
}

#ifdef WK6_HW_ROUTE_9X
/* The 98 family has one CPU. Only the image's registered event-time DPC
 * and its continuation can submit to this interrupt's private slot. */
static WK6_INTERRUPT *hw9xEventInterrupt;

static VOID WK6_API hw9xRunPrivateDpc(WK6_LATER *later)
{
    WK6_INTERRUPT *irq = CONTAINING_RECORD(later, WK6_INTERRUPT, Continuation);
    PKDPC dpc = irq->PrivateDpc;
    WK6_INTERRUPT *previous = hw9xEventInterrupt;
    irq->PrivateDpc = NULL;
    if (!isClosing(irq)) {
        hw9xEventInterrupt = irq;
        dpc->DeferredRoutine(dpc, dpc->DeferredContext, irq->PrivateFirst, irq->PrivateSecond);
        hw9xEventInterrupt = previous;
    }
    countAdd(irq, (ULONG)-1);
}

/* Record 0119, section 4.12: NETW5V32's INTA ring-budget continuation
 * inserts at DISPATCH_LEVEL, already on the event stack. Keep the object
 * initialized by the kernel but never insert it on the kernel queue. */
BOOLEAN NTAPI WkN6Sys9xInsertPrivateDpc(PKDPC dpc, PVOID first, PVOID second)
{
    WK6_INTERRUPT *irq;
    if (KeGetCurrentIrql() != DISPATCH_LEVEL) return FALSE;
    irq = hw9xEventInterrupt;
    if (!irq || !dpc || irq->PrivateDpc || isClosing(irq)) return FALSE;
    irq->PrivateDpc = dpc;
    irq->PrivateFirst = first;
    irq->PrivateSecond = second;
    countAdd(irq, 1);
    if (lowerLater(&irq->Continuation, hw9xRunPrivateDpc)) return TRUE;
    irq->PrivateDpc = NULL;
    countAdd(irq, (ULONG)-1);
    return FALSE;
}
#endif

/* Run the miniport's interrupt DPC. The caller drops the queued count
 * after finishing its deferred work. */
static VOID runInterruptDpc(WK6_CPU_DPC *cpu, PVOID dpcContext)
{
    WK6_INTERRUPT *irq = cpu->Owner;
    WK6_THROTTLE throttle;
    if (!isClosing(irq)) {
        throttle.MaxNblsToIndicate = WK6_ALL_NBLS;
        throttle.Flags = 0;
        irq->Dpc(irq->Context, dpcContext, &throttle, NULL);
        if (irq->Throttled && (throttle.Flags & 1)) queueOn(irq, cpu->Number, dpcContext);
    }
}

#ifdef WK6_HW_ROUTE_9X
static VOID WK6_API hw9xRunLater(WK6_LATER *later)
{
    WK6_CPU_DPC *cpu = CONTAINING_RECORD(later, WK6_CPU_DPC, Later);
    WK6_INTERRUPT *irq = cpu->Owner;
    WK6_INTERRUPT *previous = hw9xEventInterrupt;
    hw9xEventInterrupt = irq;
    runInterruptDpc(cpu, cpu->LaterContext);
    hw9xEventInterrupt = previous;
    countAdd(irq, (ULONG)-1);
}
#endif

static VOID NTAPI interruptDpc(PKDPC dpc, PVOID context, PVOID dpcContext, PVOID unused)
{
    WK6_CPU_DPC *cpu = context;
    (void)dpc;
    (void)unused;
#ifdef WK6_HW_ROUTE_9X
    /* Record 0119, section 4.12: on the 98 family the kernel runs this DPC
     * when the interrupt returns, above whatever ring 0 code it interrupted,
     * the protocol's included; the miniport's DPC, which completes sends and
     * indicates receives, waits for event time as a native miniport's does.
     * A run that already waits takes this one in, as a DPC object still
     * queued would, and this one's count is given back. */
    if (lowerLater) {
        if (!isClosing(cpu->Owner) && lowerLater(&cpu->Later, hw9xRunLater)) cpu->LaterContext = dpcContext;
        else countAdd(cpu->Owner, (ULONG)-1);
        return;
    }
#endif
    runInterruptDpc(cpu, dpcContext);
    countAdd(cpu->Owner, (ULONG)-1);
}

static BOOLEAN NTAPI serviceInterrupt(PKINTERRUPT object, PVOID context)
{
    WK6_INTERRUPT *irq = context;
    BOOLEAN queueDefault = FALSE, recognized = FALSE;
    ULONG targets = 0, i;
    (void)object;
    /* Closing is set under the registry lock before ISR rundown, so a service
     * routine that runs after it, before the disconnect, sees it: the line's
     * other devices are served and the miniport, whose halt may have freed
     * its context, is not called (section 3.5). */
    ExInterlockedAddUlong(&irq->IsrEntries, 1, &irq->CountLock);
    if (!isClosing(irq)) {
        recognized = irq->Isr(irq->Context, &queueDefault, &targets);
        if (queueDefault) queueOn(irq, thisProcessor(), NULL);
        else for (i = 0; i < irq->Processors; ++i) if (targets & (1UL << i)) queueOn(irq, i, NULL);
    }
    ExInterlockedAddUlong(&irq->IsrEntries, (ULONG)-1, &irq->CountLock);
    return recognized;
}

/* Record 0119: callers include the line ISR. Mask local interrupts before
 * taking the lock, including on an x86 uniprocessor. No provider or vendor
 * code runs under this lock. */
#if defined(WK6_TEST) || defined(_M_AMD64)
typedef KIRQL WK6_IRQ_FLAGS;
#else
typedef unsigned long WK6_IRQ_FLAGS;
#endif

static WK6_IRQ_FLAGS lockInterruptRegistry(void)
{
    WK6_IRQ_FLAGS old;
#if defined(WK6_TEST) || defined(_M_AMD64)
    KeRaiseIrql(HIGH_LEVEL, &old);
    KeAcquireSpinLockAtDpcLevel(&interruptRegistryLock);
#else
    old = WkCcSaveDisable();
    while (WkCcExchange(&interruptRegistryLock, 1)) WkCcPause();
#endif
    return old;
}

static VOID unlockInterruptRegistry(WK6_IRQ_FLAGS old)
{
#if defined(WK6_TEST) || defined(_M_AMD64)
    KeReleaseSpinLockFromDpcLevel(&interruptRegistryLock);
    KeLowerIrql(old);
#else
    WkCcExchange(&interruptRegistryLock, 0);
    WkCcRestore(old);
#endif
}

static VOID stopInterruptRegistration(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    WK6_IRQ_FLAGS flags = lockInterruptRegistry();
    hw->InterruptAdmissionClosed = TRUE;
    unlockInterruptRegistry(flags);
}

/* Called only under the registry lock. Reserved and closing records
 * occupy a slot but have no public handle. */
static WK6_INTERRUPT *findInterrupt(PVOID handle)
{
    ULONG i;
    if (handle) for (i = 0; i < sizeof(liveInterrupts) / sizeof(liveInterrupts[0]); ++i)
        if (liveInterrupts[i].Handle == handle) return liveInterrupts[i].Record;
    return NULL;
}

static VOID claimInterrupt(WK6_INTERRUPT *irq)
{
    liveInterrupts[irq->Slot].Handle = NULL;
    irq->Hardware->InterruptClosePending = TRUE;
    ExInterlockedAddUlong(&irq->Closing, 1, &irq->CountLock);
}

static BOOLEAN NTAPI joinIsr(PVOID context)
{
    (void)context;
    return TRUE;
}

static VOID pause1ms(void)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

/* Section 3.5: no later service routine queues; synchronize callers inside
 * finish; disconnect; then drain the counted DPCs. One that reaches its
 * closing check skips the miniport, and one already inside it finishes.
 * On 2000, XP and 2003 KeRemoveQueueDpc's TRUE reports a DPC seen queued
 * before its lock was taken, which another processor may have dequeued.
 * Let those DPCs run and drop their counts as their last touch. On the
 * single-processor 98 family, also take waiting runs off the event-time
 * queue so the close can finish before the native timer fires. */
static VOID closeInterrupt(WK6_HARDWARE *hw, WK6_INTERRUPT *irq, BOOLEAN connected)
{
    WK6_IRQ_FLAGS flags;
    WK6_INTERRUPT_TEST(WK6_IRQ_TEST_CLOSE);
    /* IoConnectInterrupt has returned, so on failure the provider has
     * stopped admitting ISRs on failure, but an ISR already entered may
     * still hold the context. Join successful connections before disconnect
     * and drain service routine entries on both paths. */
    if (connected) {
        KeSynchronizeExecution(irq->Object, joinIsr, NULL);
        while (ExInterlockedAddUlong(&irq->SyncUsers, 0, &irq->CountLock)) pause1ms();
        IoDisconnectInterrupt(irq->Object);
    }
    while (ExInterlockedAddUlong(&irq->IsrEntries, 0, &irq->CountLock)) pause1ms();
    while (ExInterlockedAddUlong(&irq->Producers, 0, &irq->CountLock)) pause1ms();
#ifdef WK6_HW_ROUTE_9X
    for (;;) {
        ULONG i;
        for (i = 0; i < irq->Processors; ++i) {
            if (KeRemoveQueueDpc(&irq->Cpu[i].Dpc)) countAdd(irq, (ULONG)-1);
            if (lowerLaterCancel && lowerLaterCancel(&irq->Cpu[i].Later)) countAdd(irq, (ULONG)-1);
        }
        if (lowerLaterCancel && lowerLaterCancel(&irq->Continuation)) {
            irq->PrivateDpc = NULL;
            countAdd(irq, (ULONG)-1);
        }
        if (!countAdd(irq, 0)) break;
        pause1ms();
    }
#else
    while (countAdd(irq, 0)) pause1ms();
#endif
    flags = lockInterruptRegistry();
    liveInterrupts[irq->Slot].Record = NULL;
    hw->Interrupt = NULL;
    unlockInterruptRegistry(flags);
    ExFreePool(irq);
    /* The adapter slot stays reserved until the record is gone. */
    flags = lockInterruptRegistry();
    hw->InterruptClosePending = FALSE;
    unlockInterruptRegistry(flags);
}

static VOID retireInterrupts(WK6_HARDWARE *hw)
{
    for (;;) {
        WK6_IRQ_FLAGS flags = lockInterruptRegistry();
        WK6_INTERRUPT *irq = hw->Interrupt;
        BOOLEAN own = irq && liveInterrupts[irq->Slot].Handle;
        BOOLEAN busy = irq || hw->InterruptClosePending;
        hw->InterruptAdmissionClosed = TRUE;
        if (own) claimInterrupt(irq);
        unlockInterruptRegistry(flags);
        if (!busy) return;
        if (own) {
            DbgPrint("wkndis6: NdisMDeregisterInterruptEx after the halt, for the miniport\n");
            closeInterrupt(hw, irq, TRUE);
            return;
        }
        pause1ms();
    }
}

static PCM_PARTIAL_RESOURCE_DESCRIPTOR lineResource(WK6_HARDWARE *hw)
{
    PCM_PARTIAL_RESOURCE_LIST raw = partialList(hw->Raw), cooked = partialList(hw->Translated);
    ULONG i;
    for (i = 0; i < cooked->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR t = &cooked->PartialDescriptors[i];
        if (t->Type == CmResourceTypeInterrupt && raw->PartialDescriptors[i].Type == CmResourceTypeInterrupt &&
            t->u.Interrupt.Vector && t->u.Interrupt.Level > DISPATCH_LEVEL &&
            t->u.Interrupt.Level <= HIGH_LEVEL && t->u.Interrupt.Affinity) return t;
    }
    return NULL;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterInterruptEx(PVOID handle,
    PVOID context, PVOID description, PVOID *result)
{
    WK6_INTERRUPT_CHARACTERISTICS *c = description;
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    WK6_INTERRUPT *irq;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line;
    NTSTATUS status;
    WKN6_STATUS answer;
    ULONG i;
    WK6_IRQ_FLAGS flags;
    ULONG_PTR token;
    const char *why;
    if (result) *result = NULL;
    /* Section 3.5: Microsoft's contract asks for all four line callbacks,
     * and all four message callbacks with MsiSupported. Route A always
     * connects a line interrupt, keeps only the line service and DPC
     * handlers and calls neither disable/enable pair; as a compatibility
     * behaviour it accepts NULL line disable and enable handlers, as
     * Windows 7 accepts them from its own E1G60I32.SYS. */
    a = NULL;
    answer = WKN6_STATUS_INVALID_PARAMETER;
    why = "characteristics";
    if (!result || !c || c->Header.Type != WK6_OBJECT_INTERRUPT || c->Header.Revision < 1 ||
        c->Header.Size < WK6_SIZE_INTERRUPT_1 || !c->InterruptHandler || !c->InterruptDpcHandler ||
        (c->MsiSupported && (!c->MessageInterruptHandler || !c->MessageInterruptDpcHandler ||
            !c->DisableMessageInterruptHandler || !c->EnableMessageInterruptHandler)))
        goto done;
    answer = WKN6_STATUS_FAILURE;
    why = "not at PASSIVE_LEVEL";
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) goto done;
    hw = enterHardware(handle, &a);
    answer = WKN6_STATUS_NOT_SUPPORTED;
    why = "no PCI resources";
    if (!hw) goto done;
    answer = WK6_RESOURCE_CONFLICT;
    why = "no line interrupt resource";
    line = lineResource(hw);
    if (!line) goto done;
    answer = WKN6_STATUS_RESOURCES;
    why = "no pool";
    irq = ExAllocatePoolWithTag(NonPagedPool, sizeof(*irq), HW_TAG);
    if (!irq) goto done;
    hwZero(irq, sizeof(*irq));
    irq->Hardware = hw;
    irq->Context = context;
    irq->Isr = c->InterruptHandler;
    irq->Dpc = c->InterruptDpcHandler;
    irq->Processors = processorCount();
    irq->Throttled = a->Driver->Chars.MinorNdisVersion >= 20;
    KeInitializeSpinLock(&irq->CountLock);
    for (i = 0; i < irq->Processors; ++i) {
        irq->Cpu[i].Owner = irq;
        irq->Cpu[i].Number = i;
        KeInitializeDpc(&irq->Cpu[i].Dpc, interruptDpc, &irq->Cpu[i]);
        if (targetDpc) targetDpc(&irq->Cpu[i].Dpc, (CCHAR)i);
    }
    why = "already registered or halting";
    answer = WKN6_STATUS_FAILURE;
    flags = lockInterruptRegistry();
    for (i = 0; i < sizeof(liveInterrupts) / sizeof(liveInterrupts[0]) && liveInterrupts[i].Record; ++i) ;
    if (hw->InterruptAdmissionClosed || hw->Interrupt || hw->InterruptClosePending ||
        lastInterruptHandle == (ULONG_PTR)-1 ||
        i == sizeof(liveInterrupts) / sizeof(liveInterrupts[0])) {
        unlockInterruptRegistry(flags);
        ExFreePool(irq);
        goto done;
    }
    token = ++lastInterruptHandle;
    irq->Slot = i;
    liveInterrupts[i].Record = irq;
    hw->Interrupt = irq;
    unlockInterruptRegistry(flags);

    /* The ISR may run through the private context during connect. */
    status = IoConnectInterrupt(&irq->Object, serviceInterrupt, irq, NULL,
        line->u.Interrupt.Vector, (KIRQL)line->u.Interrupt.Level, (KIRQL)line->u.Interrupt.Level,
        (line->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive,
        (BOOLEAN)(line->ShareDisposition == CmResourceShareShared), line->u.Interrupt.Affinity, FALSE);
    WK6_INTERRUPT_TEST(WK6_IRQ_TEST_CONNECT);
    flags = lockInterruptRegistry();
    if (NT_SUCCESS(status) && !hw->InterruptAdmissionClosed) {
        c->InterruptType = WK6_LINE_BASED;
        c->MessageInfoTable = NULL;
        liveInterrupts[irq->Slot].Handle = (PVOID)token;
        *result = (PVOID)token;
        unlockInterruptRegistry(flags);
        answer = WKN6_STATUS_SUCCESS;
    } else {
        claimInterrupt(irq);
        unlockInterruptRegistry(flags);
        closeInterrupt(hw, irq, (BOOLEAN)NT_SUCCESS(status));
        if (!NT_SUCCESS(status)) {
            answer = status == STATUS_INSUFFICIENT_RESOURCES ? WKN6_STATUS_RESOURCES : WK6_RESOURCE_CONFLICT;
            why = "IoConnectInterrupt failed";
        }
    }
done:
    if (answer != WKN6_STATUS_SUCCESS && traceable())
        DbgPrint("wkndis6: NdisMRegisterInterruptEx refused (%08lx): %s\n", (ULONG)answer, why);
    leaveHardware(a);
    return answer;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterInterruptEx(PVOID handle)
{
    WK6_INTERRUPT *irq;
    WK6_IRQ_FLAGS flags;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    flags = lockInterruptRegistry();
    irq = findInterrupt(handle);
    if (irq) claimInterrupt(irq);
    unlockInterruptRegistry(flags);
    if (irq) closeInterrupt(irq->Hardware, irq, TRUE);
}

typedef struct WK6_INTERRUPT_SYNC {
    WK6_INTERRUPT *Interrupt;
    PKSYNCHRONIZE_ROUTINE Callback;
    PVOID Context;
} WK6_INTERRUPT_SYNC;

static BOOLEAN NTAPI runInterruptSync(PVOID context)
{
    WK6_INTERRUPT_SYNC *call = context;
    if (isClosing(call->Interrupt)) return FALSE;
    return call->Callback(call->Context);
}

WK6_LIBRARY BOOLEAN WK6_API NdisMSynchronizeWithInterruptEx(PVOID handle,
    WKN6_U32 messageId, PVOID callback, PVOID context)
{
    WK6_INTERRUPT_SYNC call;
    WK6_INTERRUPT *irq;
    WK6_IRQ_FLAGS flags;
    BOOLEAN result;
    (void)messageId;                     /* ignored for a line interrupt */
    if (!callback) return FALSE;
    flags = lockInterruptRegistry();
    irq = findInterrupt(handle);
    if (irq) ExInterlockedAddUlong(&irq->SyncUsers, 1, &irq->CountLock);
    unlockInterruptRegistry(flags);
    if (!irq) return FALSE;
    WK6_INTERRUPT_TEST(WK6_IRQ_TEST_SYNC);
    call.Interrupt = irq;
    call.Callback = (PKSYNCHRONIZE_ROUTINE)callback;
    call.Context = context;
    result = KeSynchronizeExecution(irq->Object, runInterruptSync, &call);
    ExInterlockedAddUlong(&irq->SyncUsers, (ULONG)-1, &irq->CountLock);
    return result;
}

#ifdef WK6_ROUTE_A_TEST
/* The host test holds a DPC between its dequeue and its routine. */
PKDPC Wk6HwTestDpc(PVOID handle, ULONG cpu)
{
    WK6_IRQ_FLAGS flags = lockInterruptRegistry();
    WK6_INTERRUPT *irq = findInterrupt(handle);
    PKDPC dpc = irq && cpu < irq->Processors ? &irq->Cpu[cpu].Dpc : NULL;
    unlockInterruptRegistry(flags);
    return dpc;
}
#endif

WK6_LIBRARY ULONG_PTR WK6_API NdisMQueueDpcEx(PVOID handle, WKN6_U32 messageId,
    PVOID affinity, PVOID context)
{
    WK6_INTERRUPT *irq;
    WK6_IRQ_FLAGS flags;
    const WK6_GROUP_AFFINITY *group = affinity;
    ULONG_PTR queued = 0, mask;
    ULONG i;
    if (!group || messageId || group->Group || !group->Mask) return 0;
    mask = group->Mask;
    WK6_INTERRUPT_TEST(WK6_IRQ_TEST_LOOKUP);
    flags = lockInterruptRegistry();
    irq = findInterrupt(handle);
    if (irq) ExInterlockedAddUlong(&irq->Producers, 1, &irq->CountLock);
    unlockInterruptRegistry(flags);
    if (!irq) return 0;
    WK6_INTERRUPT_TEST(WK6_IRQ_TEST_ADMIT);
    for (i = 0; i < irq->Processors; ++i)
        if ((mask & ((ULONG_PTR)1 << i)) && queueOn(irq, i, context)) {
            queued |= (ULONG_PTR)1 << i;
            WK6_INTERRUPT_TEST(WK6_IRQ_TEST_INSERT);
        }
    ExInterlockedAddUlong(&irq->Producers, (ULONG)-1, &irq->CountLock);
    return queued;
}

WK6_LIBRARY WKN6_U32 WK6_API NdisMQueueDpc(PVOID handle, WKN6_U32 messageId,
    WKN6_U32 mask, PVOID context)
{
    WK6_GROUP_AFFINITY affinity;
    affinity.Mask = mask;
    affinity.Group = affinity.Reserved[0] = affinity.Reserved[1] = affinity.Reserved[2] = 0;
    return (WKN6_U32)NdisMQueueDpcEx(handle, messageId, &affinity, context);
}

/* ------------------------------------------------------------ scatter-gather DMA */

static ULONG dmaRefs(WK6_DMA *dma, ULONG increment)
{
    ULONG left = ExInterlockedAddUlong(&dma->Refs, increment, &dma->RefsLock) + increment;
    if (!left) {
#ifndef WK6_HW_ROUTE_9X
#ifdef WK6_HW_ROUTE_C
        /* The HAL requires its mappings returned before the adapter. */
        if (!dma->Quarantined)
#endif
            dma->Adapter->DmaOperations->PutDmaAdapter(dma->Adapter);
#endif
        dma->Signature = 0;
        ExFreePool(dma);
    }
    return left;
}

static BOOLEAN closeDma(PVOID handle, WK6_HARDWARE *owner)
{
    WK6_DMA **link, *dma;
    WK6_ADAPTER *a = NULL;
    KIRQL irql;
    Wk6Lock(&irql);
    for (link = &openDmas; (dma = *link) != NULL; link = &dma->NextOpen) {
        if ((PVOID)dma == handle || (owner && dma->Owner == owner)) {
            if (handle) {
                a = dma->Miniport;
                if (a->Signature != WK6_ADAPTER_SIGNATURE || a->HaltImageClosed) {
                    /* Adapter teardown now owns the registration. */
                    dma = NULL;
                    break;
                }
                ++a->Calls;
                ++a->Refs;
            }
            *link = dma->NextOpen;
            dma->Owner->Dma = NULL;
            dma->Owner = NULL;
            ExInterlockedAddUlong(&dma->Closed, 1, &dma->RefsLock);
            break;
        }
    }
    Wk6Unlock(irql);
    if (!dma) return FALSE;
    dmaRefs(dma, (ULONG)-1);
    if (a) {
        Wk6Lock(&irql);
        --a->Calls;
        --a->Refs;
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
    }
    return TRUE;
}

static VOID abandonRawLists(WK6_HARDWARE *hw)
{
    /* Adapter rundown has withdrawn the handle and drained its references,
     * including admitted builds, callbacks and frees. The caller's list and
     * MDLs may already be gone. Drop our references without touching them. */
    while (hw->RawLists) {
        WK6_RAW_SG *left = hw->RawLists;
        hw->RawLists = left->Next;
#ifdef WK6_HW_ROUTE_9X
        hw9xRawAbandon(left);
#elif defined(WK6_HW_ROUTE_C)
        /* PutScatterGatherList would access the caller's old buffer and
         * possibly its MDLs. Keep the HAL adapter with that mapping. */
        ExInterlockedAddUlong(&left->Dma->Quarantined, 1, &left->Dma->RefsLock);
#endif
        dmaRefs(left->Dma, (ULONG)-1);
        ExFreePool(left);
    }
    if (hw->RawOutstanding)
        DbgPrint("wkndis6: %lu raw scatter-gather mappings abandoned by miniport at halt\n",
            hw->RawOutstanding);
}

#ifndef WK6_HW_ROUTE_9X
static const WK6_DMA_OPERATIONS_2 *operations2(WK6_DMA *dma)
{
    return (const WK6_DMA_OPERATIONS_2 *)dma->Adapter->DmaOperations;
}

static BOOLEAN haveVersion2(PDMA_ADAPTER adapter)
{
    const WK6_DMA_OPERATIONS_2 *ops = (const WK6_DMA_OPERATIONS_2 *)adapter->DmaOperations;
    return ops->Size >= offsetof(WK6_DMA_OPERATIONS_2, BuildScatterGatherList) + sizeof(PVOID) &&
        ops->CalculateScatterGatherList && ops->BuildScatterGatherList;
}
#endif

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterScatterGatherDma(PVOID handle,
    PVOID description, PVOID *result)
{
    WK6_SG_DMA_DESCRIPTION *d = description;
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    WK6_DMA *dma;
#ifndef WK6_HW_ROUTE_9X
    DEVICE_DESCRIPTION device;
    ULONG registers = 0;
#endif
    ULONG size = 0;
    BOOLEAN registering = FALSE;
    KIRQL irql;
    WKN6_STATUS answer;
    const char *why;
    if (result) *result = NULL;
    a = NULL;
    answer = WKN6_STATUS_INVALID_PARAMETER;
    why = "description";
    if (!result || !d || d->Header.Type != WK6_OBJECT_SG_DMA || d->Header.Revision < 1 ||
        d->Header.Size < WK6_SIZE_SG_DMA_1 || !d->MaximumPhysicalMapping || !d->ProcessSGListHandler)
        goto done;
    answer = WKN6_STATUS_FAILURE;
    why = "not at PASSIVE_LEVEL";
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) goto done;
    hw = enterHardware(handle, &a);
    answer = WKN6_STATUS_NOT_SUPPORTED;
    why = "no PCI resources";
    if (!hw) goto done;
    why = "no bus-master attribute";
    if (!hw->BusMaster) goto done;
    answer = WKN6_STATUS_FAILURE;
    why = "already registered or halting";
    Wk6Lock(&irql);
    if (!hw->Dma && !hw->DmaRegistering && !a->Halting) {
        hw->DmaRegistering = registering = TRUE;
        ++a->Calls;
    }
    Wk6Unlock(irql);
    if (!registering) goto done;
    answer = WKN6_STATUS_RESOURCES;
    why = "no pool";
    dma = ExAllocatePoolWithTag(NonPagedPool, sizeof(*dma), HW_TAG);
    if (!dma) goto done;
    hwZero(dma, sizeof(*dma));
#ifdef WK6_HW_ROUTE_9X
    /* Record 0119, section 4.10 and question 933: no DMA adapter; every list
     * is copied through the hardware's bounce pages of native shared memory,
     * whose physical addresses the native NDIS gives, below 4 GB. */
    answer = hw9xRegisterDma(a, hw, dma, d->MaximumPhysicalMapping, &size, &why);
    if (answer != WKN6_STATUS_SUCCESS) {
        ExFreePool(dma);
        goto done;
    }
    dma->Wide = FALSE;
#else
    hwZero(&device, sizeof(device));
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: version 2 asks the XP HAL for the calculate and build
     * operations; the 2000 HAL refuses it, and version 1 is asked then. */
    device.Version = 2;                  /* DEVICE_DESCRIPTION_VERSION2 (XP DDK wdm.h) */
#else
    device.Version = DEVICE_DESCRIPTION_VERSION;
#endif
    device.Master = device.ScatterGather = device.Dma32BitAddresses = TRUE;
    device.Dma64BitAddresses = (d->Flags & WK6_SG_64BIT) != 0;
    device.InterfaceType = hw->Raw->List[0].InterfaceType;
    device.BusNumber = hw->Raw->List[0].BusNumber;
    device.MaximumLength = d->MaximumPhysicalMapping;
    why = "no DMA adapter";
    dma->Adapter = IoGetDmaAdapter(hw->Pdo, &device, &registers);
#ifdef WK6_HW_ROUTE_C
    if (!dma->Adapter) {
        device.Version = DEVICE_DESCRIPTION_VERSION;
        dma->Adapter = IoGetDmaAdapter(hw->Pdo, &device, &registers);
    }
#endif
    if (!dma->Adapter) {
        ExFreePool(dma);
        goto done;
    }
    /* Section 3.6: a chain-capable provider only, found by the version 2
     * build and calculate operations its table's Size covers. The NT host's
     * operations and, since record 0120, the Windows 95 VMM backend's walk
     * the MDL chain and carry both; a provider without them is refused, and
     * with it shared memory. The provider's map register count is not used:
     * both map page frames directly and reserve none for a list. */
    answer = WKN6_STATUS_NOT_SUPPORTED;
    why = "the DMA provider walks no MDL chain";
    dma->Version2 = haveVersion2(dma->Adapter);
#ifdef WK6_HW_ROUTE_C
    /* Record 0118, section 4: the 2000 HAL's version 1 operations walk the
     * MDL chain in GetScatterGatherList (the native NDIS 5.0 maps chained
     * packets with it); the layer sizes the list itself and never builds. */
    if (!dma->Adapter->DmaOperations->GetScatterGatherList || !dma->Adapter->DmaOperations->PutScatterGatherList) {
#else
    if (!dma->Adapter->DmaOperations->GetScatterGatherList || !dma->Adapter->DmaOperations->PutScatterGatherList ||
            !dma->Version2) {
#endif
        dma->Adapter->DmaOperations->PutDmaAdapter(dma->Adapter);
        ExFreePool(dma);
        goto done;
    }
    /* The worst page offset: a mapping that starts one byte before a page
     * end; the layer's own figure where the provider gives none, the page
     * count in 64 bits (with a 32-bit maximum the size itself stays under
     * 32 bits: at most 0x100001 elements). */
    if (!dma->Version2 || !NT_SUCCESS(operations2(dma)->CalculateScatterGatherList(dma->Adapter, NULL,
            (PVOID)(ULONG_PTR)(PAGE_SIZE - 1), d->MaximumPhysicalMapping, &size, NULL)))
        size = (ULONG)((ULONGLONG)FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) +
            (ULONGLONG)sizeof(SCATTER_GATHER_ELEMENT) *
            (((ULONGLONG)PAGE_SIZE - 1 + d->MaximumPhysicalMapping + PAGE_SIZE - 1) / PAGE_SIZE));
#ifdef WK6_HW_ROUTE_C
    /* Record 0118: the common-buffer adapter, below 4 GB as on route A
     * (record 0069), made once per hardware state at PASSIVE_LEVEL. */
    if (!hw->Common) {
        ULONG commonRegisters = 0;
        device.Dma64BitAddresses = FALSE;
        hw->Common = IoGetDmaAdapter(hw->Pdo, &device, &commonRegisters);
        device.Dma64BitAddresses = (d->Flags & WK6_SG_64BIT) != 0;
        if (!hw->Common) {
            dma->Adapter->DmaOperations->PutDmaAdapter(dma->Adapter);
            ExFreePool(dma);
            answer = WKN6_STATUS_RESOURCES;
            why = "no common-buffer DMA adapter";
            goto done;
        }
    }
#endif
    dma->Wide = device.Dma64BitAddresses;
#ifdef WK6_HW_ROUTE_C
    dma->MapRegisters = registers;
#endif
#endif
    dma->Signature = WK6_DMA_SIGNATURE;
    dma->Fdo = hw->Fdo;
    dma->Process = d->ProcessSGListHandler;
    dma->Miniport = a;
    dma->SharedComplete = d->SharedMemAllocateCompleteHandler;
    dma->Maximum = d->MaximumPhysicalMapping;
    dma->Refs = 1;
    dma->Owner = hw;
    KeInitializeSpinLock(&dma->RefsLock);
    d->ScatterGatherListSize = size;
    Wk6Lock(&irql);
    dma->NextOpen = openDmas;
    openDmas = dma;
    hw->Dma = dma;
    *result = dma;
    Wk6Unlock(irql);
    answer = WKN6_STATUS_SUCCESS;
done:
    if (registering) {
        Wk6Lock(&irql);
        hw->DmaRegistering = FALSE;
        --a->Calls;
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
    }
    if (answer != WKN6_STATUS_SUCCESS && traceable())
        DbgPrint("wkndis6: NdisMRegisterScatterGatherDma refused (%08lx): %s\n", (ULONG)answer, why);
    leaveHardware(a);
    return answer;
}

WK6_LIBRARY VOID WK6_API NdisMDeregisterScatterGatherDma(PVOID handle)
{
    if (handle && KeGetCurrentIrql() == PASSIVE_LEVEL) closeDma(handle, NULL);
}

/* ------------------------------------------------------------ asynchronous shared memory */

/* Record 0149: the request's run, at PASSIVE_LEVEL on a worker. Allocation
 * and completion are one admission: the image is entered only while the
 * adapter is live and its halt has not closed callbacks (the halt waits for
 * the call count before MiniportHaltEx). An orphaned or closed request is
 * freed with no call: the image is not entered after its halt has begun
 * to release what the completion would touch. */
#ifdef WK6_ROUTE_A_TEST
/* The host test holds a request's run before it starts. */
volatile BOOLEAN Wk6HwTestHoldShared;
#endif

static VOID sharedAsyncRun(PVOID context)
{
    WK6_SHARED_ASYNC *request = context, **link;
    WK6_ADAPTER *a;
    PVOID va = NULL;
    PHYSICAL_ADDRESS pa;
    BOOLEAN deliver = FALSE;
    KIRQL irql;
#ifdef WK6_ROUTE_A_TEST
    while (Wk6HwTestHoldShared) pause1ms();
#endif
    pa.QuadPart = 0;
    Wk6Lock(&irql);
    a = request->Adapter;
    if (a) {
        /* Still listed: the hardware state and the adapter record exist. */
        for (link = &a->Hardware->SharedAsync; *link && *link != request; link = &(*link)->Next) ;
        if (*link) *link = request->Next;
        request->Adapter = NULL;
        deliver = a->Signature == WK6_ADAPTER_SIGNATURE && a->Lower &&
            !a->HaltCallbacksClosed && !a->HaltImageClosed;
        if (deliver) {
            ++a->Refs;
            ++a->Calls;
        }
    }
    Wk6Unlock(irql);
    if (deliver) {
        NdisMAllocateSharedMemory(a, request->Bytes, request->Cached, &va, &pa);
        if (!va) pa.QuadPart = 0;
        /* WDK 7.1 MINIPORT_ALLOCATE_SHARED_MEM_COMPLETE, the miniport's
         * context first, outside every lock; a failure is a NULL address
         * with a zero physical address behind a valid pointer, as WKNDIS.SYS
         * completes its NDIS 5 requests (record 0069). */
        request->Complete(a->Context, va, &pa, request->Bytes, request->Context);
        Wk6Lock(&irql);
        --a->Calls;
        --a->Refs;
        Wk6ChangedLocked(a);
        Wk6Unlock(irql);
    }
    /* The core work's free may run inside its own item (wkn6core.h). */
    if (request->Lower) request->Beneath->FreeCoreWork(request->Lower);
    ExFreePool(request);
}

static VOID NTAPI sharedAsyncItem(PVOID context)
{
    sharedAsyncRun(context);
}

/* WDK 7.1 ndis.h: NdisMAllocateSharedMemoryAsync at or below DISPATCH_LEVEL;
 * an NDIS 6 miniport passes its scatter-gather DMA handle (the kit's
 * NdisMAllocateSharedMemoryAsyncEx is a macro for this name). PENDING: one
 * completion follows through the registration's
 * SharedMemAllocateCompleteHandler. FAILURE: none follows; Broadcom's
 * bcmwl6.sys counts any other answer as a request in flight. */
WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateSharedMemoryAsync(PVOID handle, ULONG bytes,
    BOOLEAN cached, PVOID context)
{
    WK6_DMA *dma = handle;
    WK6_SHARED_ASYNC *request = NULL;
    WK6_ADAPTER *a = NULL;
    PVOID miniport = NULL;
    WK6_SHARED_DONE complete = NULL;
    const WK6_BENEATH *ops;
    PVOID lower;
    const char *why;
    KIRQL irql;
    /* Above DISPATCH_LEVEL refused silently (section 3.11 of record 0112). */
    if (!traceable()) return WKN6_STATUS_FAILURE;
    why = "not a scatter-gather registration";
    if (!dma || dma->Signature != WK6_DMA_SIGNATURE) goto refused;
    KeAcquireSpinLock(&dma->RefsLock, &irql);
    if (!dma->Closed) {
        miniport = dma->Miniport;
        complete = (WK6_SHARED_DONE)dma->SharedComplete;
    }
    KeReleaseSpinLock(&dma->RefsLock, irql);
    if (miniport) a = Wk6ReferenceAdapter(miniport);
    why = "the registration has ended";
    if (!a) goto refused;
    why = "no SharedMemAllocateCompleteHandler";
    if (!complete) goto refused;
    why = "no length";
    if (!bytes) goto refused;
    why = "no pool";
    request = ExAllocatePoolWithTag(NonPagedPool, sizeof(*request), HW_TAG);
    if (!request) goto refused;
    hwZero(request, sizeof(*request));
    ops = a->Driver->Beneath;
    request->Beneath = ops;
    request->Complete = complete;
    request->Bytes = bytes;
    request->Cached = cached;
    request->Context = context;
    /* An unloadable route's item on its loader's device, which keeps the
     * image while queued; a resident route's executive item (wkn6core.h). */
    if (ops->AllocateCoreWork && ops->QueueCoreWork && ops->FreeCoreWork) {
        request->Lower = ops->AllocateCoreWork(sharedAsyncRun, request);
        why = "no work item";
        if (!request->Lower) goto refused;
    } else {
        ExInitializeWorkItem(&request->Item, sharedAsyncItem, request);
    }
    lower = request->Lower;
    why = "the adapter is stopping, halting or not started";
    Wk6Lock(&irql);
    if (a->Hardware && a->Lower && !a->Stopping && !a->Halting &&
            !a->HaltCallbacksClosed && !a->HaltImageClosed) {
        request->Adapter = a;
        request->Next = a->Hardware->SharedAsync;
        a->Hardware->SharedAsync = request;
        why = NULL;
    }
    Wk6Unlock(irql);
    if (why) goto refused;
    /* The request may run, complete and be freed from here on. */
    if (lower) ops->QueueCoreWork(lower);
    else ExQueueWorkItem(&request->Item, DelayedWorkQueue);
    Wk6ReleaseAdapter(a);
    return WKN6_STATUS_PENDING;
refused:
    if (request) {
        if (request->Lower) request->Beneath->FreeCoreWork(request->Lower);
        ExFreePool(request);
    }
    if (a) Wk6ReleaseAdapter(a);
    DbgPrint("wkndis6: NdisMAllocateSharedMemoryAsync of %lu bytes refused: %s\n", bytes, why);
    return WKN6_STATUS_FAILURE;
}

/* The NET_BUFFER's NdisReserved[0]: the DMA record with the direction in
 * bit 0, for NdisMFreeNetBufferSGList; written before the provider is
 * called and never read by the allocation after it. */
#define NB_WRITE 1

#ifndef WK6_HW_ROUTE_9X
static VOID releaseCall(WK6_SG_CALL *call)
{
    if (ExInterlockedAddUlong(&call->Refs, (ULONG)-1, &call->Lock) == 1) ExFreePool(call);
}

/* The execution routine is done with the image (or will not run). */
static VOID routineDone(WK6_SG_CALL *call)
{
#ifdef WK6_HW_ROUTE_C
    WK6_HARDWARE *hw = call->Hw;
    if (hw) ExInterlockedAddUlong(&hw->SgCalls, (ULONG)-1, &hw->CommonLock);
#else
    (void)call;
#endif
}

/* The execution routine owns the call's second reference and the DMA
 * record's mapping reference: it keeps the latter as the list's, or drops
 * it with a refused list. After the handler it touches neither the record
 * nor the NET_BUFFER, since the handler may free the list and complete the
 * send inline. */
static VOID NTAPI listReady(PDEVICE_OBJECT device, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    WK6_SG_CALL *call = context;
    WK6_DMA *dma = call->Dma;
    (void)device;
    (void)irp;
    if (!dma->Wide) {
        ULONG i;
        for (i = 0; i < list->NumberOfElements; ++i) {
            ULONGLONG start = (ULONGLONG)list->Elements[i].Address.QuadPart;
            ULONG length = list->Elements[i].Length;
            if (start > WK6_DMA_LIMIT_32 || (length && length - 1 > WK6_DMA_LIMIT_32 - start)) {
                dma->Adapter->DmaOperations->PutScatterGatherList(dma->Adapter, list, call->Write);
                call->Refused = TRUE;
                DbgPrint("wkndis6: a scatter-gather list past 4 GB refused\n");
                dmaRefs(dma, (ULONG)-1);
                routineDone(call);
                releaseCall(call);
                return;
            }
        }
    }
    dma->Process(dma->Fdo, NULL, list, call->Context);
    routineDone(call);
    releaseCall(call);
}
#endif

WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateNetBufferSGList(PVOID handle,
    WKN6_NET_BUFFER *nb, PVOID context, WKN6_U32 flags, PVOID buffer, WKN6_U32 size)
{
    WK6_DMA *dma = handle;
#ifdef WK6_HW_ROUTE_9X
    (void)buffer;
    (void)size;
    if (!dma || !nb || dma->Signature != WK6_DMA_SIGNATURE || !nb->CurrentMdl || !nb->DataLength)
        return WKN6_STATUS_RESOURCES;
    /* Record 0119, question 933: through the bounce pages. */
    return hw9xBounceAllocate(dma, nb, context, (BOOLEAN)((flags & WK6_SG_WRITE) != 0));
#else
    WK6_SG_CALL *call;
    PMDL mdl;
    PVOID va;
    ULONG length, needed = 0;
    BOOLEAN write = (flags & WK6_SG_WRITE) != 0, refused;
    NTSTATUS status;
    if (!dma || !nb || dma->Signature != WK6_DMA_SIGNATURE || !nb->CurrentMdl || !nb->DataLength)
        return WKN6_STATUS_RESOURCES;
    /* The caller's reference, held until the provider returns, and the
     * mapping's, passed to the execution routine (section 3.6). */
    dmaRefs(dma, 2);
    /* Section 3.6: from the start of CurrentMdl, the miniport skipping the
     * offset; the whole span is held to the maximum mapping the provider
     * was configured and the list sized for. */
    if (ExInterlockedAddUlong(&dma->Closed, 0, &dma->RefsLock) ||
            nb->CurrentMdlOffset > (WKN6_U32)~0UL - nb->DataLength ||
            nb->CurrentMdlOffset + nb->DataLength > dma->Maximum)
        goto refuse;
    call = ExAllocatePoolWithTag(NonPagedPool, sizeof(*call), HW_TAG);
    if (!call) goto refuse;
    call->Dma = dma;
    call->Context = context;
    call->Write = write;
    call->Refused = FALSE;
    call->Refs = 2;
    KeInitializeSpinLock(&call->Lock);
#ifdef WK6_HW_ROUTE_C
    call->Hw = dma->Owner;
    if (call->Hw) ExInterlockedAddUlong(&call->Hw->SgCalls, 1, &call->Hw->CommonLock);
#endif
    mdl = (PMDL)nb->CurrentMdl;
    va = MmGetMdlVirtualAddress(mdl);
    length = nb->CurrentMdlOffset + nb->DataLength;
    nb->NdisReserved[0] = (PVOID)((ULONG_PTR)dma | (write ? NB_WRITE : 0));
    if (buffer && dma->Version2 &&
            NT_SUCCESS(operations2(dma)->CalculateScatterGatherList(dma->Adapter, mdl, va, length, &needed, NULL)) &&
            size >= needed)
        status = operations2(dma)->BuildScatterGatherList(dma->Adapter, dma->Fdo, mdl, va, length,
            listReady, call, write, buffer, size);
    else
        status = dma->Adapter->DmaOperations->GetScatterGatherList(dma->Adapter, dma->Fdo, mdl, va, length,
            listReady, call, write);
    if (!NT_SUCCESS(status)) {
        /* No execution routine follows: its references come back here. */
        routineDone(call);
        ExFreePool(call);
        goto refuse;
    }
    refused = call->Refused;
    releaseCall(call);
    dmaRefs(dma, (ULONG)-1);
    return refused ? WKN6_STATUS_RESOURCES : WKN6_STATUS_SUCCESS;
refuse:
    dmaRefs(dma, (ULONG)-2);
    return WKN6_STATUS_RESOURCES;
#endif
}

WK6_LIBRARY VOID WK6_API NdisMFreeNetBufferSGList(PVOID handle, PVOID list, WKN6_NET_BUFFER *nb)
{
    WK6_DMA *dma = handle;
    BOOLEAN write = TRUE;
    if (!dma || !list || dma->Signature != WK6_DMA_SIGNATURE) return;
#ifdef WK6_HW_ROUTE_9X
    (void)write;
    hw9xBounceFree(dma, (PSCATTER_GATHER_LIST)list, nb);
    return;
#endif
    if (nb && ((ULONG_PTR)nb->NdisReserved[0] & ~(ULONG_PTR)3) == (ULONG_PTR)dma)
        write = (BOOLEAN)(((ULONG_PTR)nb->NdisReserved[0] & NB_WRITE) != 0);
    dma->Adapter->DmaOperations->PutScatterGatherList(dma->Adapter, (PSCATTER_GATHER_LIST)list, write);
    dmaRefs(dma, (ULONG)-1);
}

/* ------------------------------------------------------------ raw scatter-gather DMA */

static WK6_RAW_SG **rawLink(WK6_HARDWARE *hw, PSCATTER_GATHER_LIST buffer)
{
    WK6_RAW_SG **link;
    for (link = &hw->RawLists; *link && (*link)->Buffer != buffer; link = &(*link)->Next) ;
    return link;
}

static VOID rawUnref(WK6_RAW_SG *raw, ULONG count)
{
    ULONG left;
    KIRQL irql;
    Wk6Lock(&irql);
    left = (raw->Refs -= count);
    Wk6Unlock(irql);
    if (!left) {
        dmaRefs(raw->Dma, (ULONG)-1);
        ExFreePool(raw);
    }
}

/* A pending execution routine and each provider call hold the adapter's
 * rundown separately. Halt closes admission and waits for both before
 * invoking HaltHandlerEx. That handler can still return its mappings. */
static VOID rawDone(WK6_ADAPTER *a, ULONG *counter)
{
    KIRQL irql;
    Wk6Lock(&irql);
    --*counter;
    --a->Calls;
    --a->Refs;
    Wk6ChangedLocked(a);
    Wk6Unlock(irql);
}

static VOID rawReady(WK6_RAW_SG *raw)
{
    WK6_ADAPTER *a = raw->Miniport;
    WK6_HARDWARE *hw = a->Hardware;
    KIRQL irql, previous;
    Wk6Lock(&irql);
    raw->Ready = TRUE;
    ++hw->RawOutstanding;
    Wk6Unlock(irql);

    /* Ownership is visible before the handler runs. It can retire the
     * mapping inline, even before the provider call returns. */
    KeRaiseIrql(DISPATCH_LEVEL, &previous);
    raw->Complete(raw->Dma->Fdo, NULL, raw->Buffer, raw->Context);
    KeLowerIrql(previous);
    rawUnref(raw, 1);
    rawDone(a, &hw->RawCallbacks);
}

#ifndef WK6_HW_ROUTE_9X
static VOID NTAPI rawListReady(PDEVICE_OBJECT device, PIRP irp, PSCATTER_GATHER_LIST list, PVOID context)
{
    (void)device;
    (void)irp;
    /* Build's execution routine receives the same storage passed at
     * submission, including the provider's private data for Put. */
    (void)list;
    rawReady(context);
}

static WKN6_STATUS rawProviderStatus(NTSTATUS status)
{
    if (NT_SUCCESS(status)) return WKN6_STATUS_SUCCESS;
    if (status == STATUS_BUFFER_TOO_SMALL) return WKN6_STATUS_BUFFER_TOO_SHORT;
    if (status == STATUS_INVALID_PARAMETER) return WKN6_STATUS_INVALID_PARAMETER;
    if (status == STATUS_NOT_SUPPORTED) return WKN6_STATUS_NOT_SUPPORTED;
    return WKN6_STATUS_RESOURCES;
}

static WKN6_STATUS rawProviderBuild(WK6_DMA *dma, WK6_RAW_SG *raw, WK6_RAW_SG_PARAMETERS *p)
{
    const WK6_DMA_OPERATIONS_2 *ops = operations2(dma);
    ULONG needed = 0, registers = 0;
    NTSTATUS status;
    KIRQL irql;
    KeRaiseIrql(DISPATCH_LEVEL, &irql);
    status = ops->CalculateScatterGatherList(dma->Adapter, p->Mdl, p->CurrentVa,
        p->Length, &needed, &registers);
    if (status == STATUS_BUFFER_TOO_SMALL ||
            (NT_SUCCESS(status) && needed < FIELD_OFFSET(SCATTER_GATHER_LIST, Elements)))
        status = STATUS_INSUFFICIENT_RESOURCES;
    if (NT_SUCCESS(status)) {
        p->ScatterGatherListBufferSizeNeeded = needed;
        if (p->ScatterGatherListBufferSize < needed) status = STATUS_BUFFER_TOO_SMALL;
#ifdef WK6_HW_ROUTE_C
        else if (registers > dma->MapRegisters) status = STATUS_INSUFFICIENT_RESOURCES;
#endif
        else status = ops->BuildScatterGatherList(dma->Adapter, dma->Fdo, p->Mdl,
            p->CurrentVa, p->Length, rawListReady, raw, raw->Write, raw->Buffer,
            p->ScatterGatherListBufferSize);
    }
    KeLowerIrql(irql);
    return rawProviderStatus(status);
}
#endif

static WKN6_STATUS rawWindow(WK6_DMA *dma, const WK6_RAW_SG_PARAMETERS *p, ULONG *offset, ULONG *count)
{
    PMDL mdl = p->Mdl, slow = mdl;
    ULONG_PTR va = (ULONG_PTR)p->CurrentVa;
    ULONG_PTR base = (ULONG_PTR)MmGetMdlVirtualAddress(mdl);
    ULONG left = p->Length, skip;
    if (va < base || va - base >= MmGetMdlByteCount(mdl) || left > dma->Maximum)
        return WKN6_STATUS_INVALID_PARAMETER;
    *offset = skip = (ULONG)(va - base);
    *count = 0;
    while (mdl && left) {
        ULONG bytes = MmGetMdlByteCount(mdl), pageOffset = MmGetMdlByteOffset(mdl), span;
        base = (ULONG_PTR)MmGetMdlVirtualAddress(mdl);
        if (!bytes || pageOffset >= PAGE_SIZE || base < (ULONG_PTR)mdl->StartVa ||
                !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARTIAL)))
            return WKN6_STATUS_INVALID_PARAMETER;
        span = bytes - skip;
        if (span > left) span = left;
        if (base > ~(ULONG_PTR)0 - skip - (span - 1))
            return WKN6_STATUS_INVALID_PARAMETER;
#ifndef WK6_HW_ROUTE_9X
        {
            /* The direct providers read the PFN array following the MDL.
             * Check narrow mappings before submission so even a delayed
             * completion can always be delivered after a successful call. */
            ULONGLONG start = (ULONGLONG)pageOffset + skip;
            ULONG first = (ULONG)(start >> PAGE_SHIFT);
            ULONG last = (ULONG)((start + span - 1) >> PAGE_SHIFT);
            const ULONG_PTR *frames = (const ULONG_PTR *)(mdl + 1);
            USHORT size = (USHORT)mdl->Size;
            if (size < sizeof(*mdl) || last >= (size - sizeof(*mdl)) / sizeof(*frames))
                return WKN6_STATUS_INVALID_PARAMETER;
#ifdef WK6_HW_ROUTE_C
            if (!dma->Wide)
#endif
                for (; first <= last; ++first)
                    if (frames[first] > (WK6_DMA_LIMIT_32 >> PAGE_SHIFT))
                        return WKN6_STATUS_NOT_SUPPORTED;
        }
#endif
        left -= span;
        skip = 0;
        mdl = mdl->Next;
        if ((++*count & 1) == 0) slow = slow->Next;
        if (left && mdl == slow) return WKN6_STATUS_INVALID_PARAMETER;
    }
    return left ? WKN6_STATUS_INVALID_PARAMETER : WKN6_STATUS_SUCCESS;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisBuildScatterGatherList(PVOID handle, WK6_RAW_SG_PARAMETERS *p)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    WK6_DMA *dma;
    WK6_RAW_SG *raw, **link;
    WKN6_STATUS status = WKN6_STATUS_NOT_SUPPORTED;
    ULONG offset, count;
    KIRQL irql;
    if (!traceable() || !p || p->Header.Type != WK6_OBJECT_DEFAULT ||
            p->Header.Revision != 1 || p->Header.Size < WK6_SIZE_RAW_SG_1 ||
            (p->Flags & ~WK6_SG_WRITE) || !p->Mdl || !p->Length || !p->ProcessSGListHandler ||
            !p->ScatterGatherListBuffer || !WK6_SG_LIST_ALIGNED(p->ScatterGatherListBuffer) ||
            p->ScatterGatherListBufferSize > ~(ULONG_PTR)0 - (ULONG_PTR)p->ScatterGatherListBuffer)
        return WKN6_STATUS_INVALID_PARAMETER;
    p->ScatterGatherListBufferSizeNeeded = 0;
    a = Wk6ReferenceAdapter(handle);
    if (!a) return WKN6_STATUS_INVALID_PARAMETER;
    if (p->QueueId || p->SharedMemoryUsage) goto done;
    raw = ExAllocatePoolWithTag(NonPagedPool, sizeof(*raw), HW_TAG);
    if (raw) hwZero(raw, sizeof(*raw));

    Wk6Lock(&irql);
    hw = a->Hardware;
    dma = hw ? hw->Dma : NULL;
    if (dma && dma->Fdo && !a->Halting && !a->Stopping && !a->HaltImageClosed
#ifndef WK6_HW_ROUTE_9X
            && dma->Version2
#endif
            ) {
        link = rawLink(hw, p->ScatterGatherListBuffer);
        if (*link) status = WKN6_STATUS_INVALID_PARAMETER;
        else if (!raw) status = WKN6_STATUS_RESOURCES;
        else {
            raw->Miniport = a;
            raw->Buffer = p->ScatterGatherListBuffer;
            raw->Complete = p->ProcessSGListHandler;
            raw->Context = p->Context;
            raw->Write = (BOOLEAN)((p->Flags & WK6_SG_WRITE) != 0);
            raw->Dma = dma;
            raw->Refs = 3;
            *link = raw;
            dmaRefs(dma, 1);
            ++hw->RawCalls;
            ++hw->RawCallbacks;
            a->Calls += 2;
            a->Refs += 2;
        }
    }
    Wk6Unlock(irql);
    if (!raw || !raw->Dma) {
        if (raw) ExFreePool(raw);
        goto done;
    }

    status = rawWindow(dma, p, &offset, &count);
    if (status == WKN6_STATUS_SUCCESS) {
#ifdef WK6_HW_ROUTE_9X
        status = hw9xRawBuild(raw, p, offset, count);
        if (status == WKN6_STATUS_SUCCESS) rawReady(raw);
#else
        status = rawProviderBuild(dma, raw, p);
#endif
    }
    if (status != WKN6_STATUS_SUCCESS) {
        /* A failed submission cannot have an execution routine. Retire
         * its reservation and the two references which did not transfer. */
        Wk6Lock(&irql);
        *rawLink(hw, raw->Buffer) = raw->Next;
        Wk6Unlock(irql);
        rawUnref(raw, 2);
        rawDone(a, &hw->RawCallbacks);
    }
    rawUnref(raw, 1);
    rawDone(a, &hw->RawCalls);
done:
    Wk6ReleaseAdapter(a);
    return status;
}

WK6_LIBRARY VOID WK6_API NdisFreeScatterGatherList(PVOID handle, PSCATTER_GATHER_LIST list, BOOLEAN write)
{
    WK6_ADAPTER *a;
    WK6_HARDWARE *hw;
    WK6_RAW_SG *raw = NULL;
    KIRQL irql;
#ifndef WK6_HW_ROUTE_9X
    KIRQL previous;
#endif
    /* The provider must receive the direction used to build its mapping. */
    (void)write;
    if (!traceable() || !list) return;
    a = Wk6ReferenceAdapter(handle);
    if (!a) return;
    Wk6Lock(&irql);
    hw = a->Hardware;
    if (hw && !a->HaltImageClosed) {
        raw = *rawLink(hw, list);
        if (raw && raw->Ready && !raw->Returning) {
            /* Reserve the address until Put completes, even if another
             * CPU attempts to build or free at that address. */
            raw->Returning = TRUE;
            ++hw->RawCalls;
            ++a->Calls;
            ++a->Refs;
        } else raw = NULL;
    }
    Wk6Unlock(irql);
    if (raw) {
#ifdef WK6_HW_ROUTE_9X
        hw9xRawPut(raw);
#else
        PDMA_ADAPTER provider = raw->Dma->Adapter;
        KeRaiseIrql(DISPATCH_LEVEL, &previous);
        provider->DmaOperations->PutScatterGatherList(provider, raw->Buffer, raw->Write);
        KeLowerIrql(previous);
#endif
        Wk6Lock(&irql);
        *rawLink(hw, list) = raw->Next;
        --hw->RawOutstanding;
        Wk6Unlock(irql);
        rawUnref(raw, 1);
        rawDone(a, &hw->RawCalls);
    }
    Wk6ReleaseAdapter(a);
}

/* ------------------------------------------------------------ reader-writer locks */

WK6_LIBRARY PVOID WK6_API NdisAllocateRWLock(PVOID handle)
{
    WK6_RW_LOCK *lock = ExAllocatePoolWithTag(NonPagedPool, sizeof(*lock), HW_TAG);
    (void)handle;
    if (lock) {
        hwZero(lock, sizeof(*lock));
        KeInitializeSpinLock(&lock->Lock);
    }
    return lock;
}

WK6_LIBRARY VOID WK6_API NdisFreeRWLock(PVOID lock)
{
    if (lock) ExFreePool(lock);
}

static VOID acquireRW(WK6_RW_LOCK *lock, WK6_LOCK_STATE_EX *state, UCHAR flags, int write)
{
    ULONG me;
    BOOLEAN taken = FALSE;
    if (flags & WK6_RWL_AT_DISPATCH) state->OldIrql = DISPATCH_LEVEL;
    else KeRaiseIrql(DISPATCH_LEVEL, &state->OldIrql);
    state->Flags = flags;
    me = thisProcessor() + 1;
    while (!taken) {
        KeAcquireSpinLockAtDpcLevel(&lock->Lock);
        if (write) {
            if (lock->Writer == me) {
                ++lock->Depth;
                taken = TRUE;
            } else if (!lock->Writer && !lock->Readers) {
                lock->Writer = me;
                lock->Depth = 1;
                taken = TRUE;
            }
        } else if (!lock->Writer || lock->Writer == me) {
            ++lock->Readers;
            taken = TRUE;
        }
        KeReleaseSpinLockFromDpcLevel(&lock->Lock);
        if (!taken) KeStallExecutionProcessor(1);   /* another processor holds it */
    }
    state->LockState = (UCHAR)(write ? WK6_LOCK_WRITE : WK6_LOCK_READ);
}

WK6_LIBRARY VOID WK6_API NdisAcquireRWLockRead(PVOID lock, PVOID state, UCHAR flags)
{
    acquireRW(lock, state, flags, 0);
}

WK6_LIBRARY VOID WK6_API NdisAcquireRWLockWrite(PVOID lock, PVOID state, UCHAR flags)
{
    acquireRW(lock, state, flags, 1);
}

WK6_LIBRARY VOID WK6_API NdisReleaseRWLock(PVOID handle, PVOID stateHandle)
{
    WK6_RW_LOCK *lock = handle;
    WK6_LOCK_STATE_EX *state = stateHandle;
    KeAcquireSpinLockAtDpcLevel(&lock->Lock);
    if (state->LockState == WK6_LOCK_WRITE) {
        if (lock->Depth && !--lock->Depth) lock->Writer = 0;
    } else if (state->LockState == WK6_LOCK_READ && lock->Readers) {
        --lock->Readers;
    }
    KeReleaseSpinLockFromDpcLevel(&lock->Lock);
    state->LockState = 0;
    if (!(state->Flags & WK6_RWL_AT_DISPATCH)) KeLowerIrql(state->OldIrql);
}

/* ------------------------------------------------------------ processor information */

static void cpuid(ULONG leaf, ULONG subleaf, ULONG out[4])
{
#if defined(_MSC_VER) && _MSC_VER >= 1500
    /* Record 0118: the WDK 7.1 compiler passes this static function's
     * pointer in EDX, which an inline CPUID overwrites (an XP reading
     * stopped there with 0x7E); its intrinsic says what it writes. */
    int r[4];
    __cpuidex(r, (int)leaf, (int)subleaf);
    out[0] = (ULONG)r[0]; out[1] = (ULONG)r[1]; out[2] = (ULONG)r[2]; out[3] = (ULONG)r[3];
#elif defined(_MSC_VER) && defined(_M_IX86)
    ULONG a, b, c, d;
    __asm {
        push ebx                          /* CPUID writes EBX; the compiler cannot see it */
        mov eax, leaf
        mov ecx, subleaf
        _emit 0x0f
        _emit 0xa2
        mov a, eax
        mov b, ebx
        mov c, ecx
        mov d, edx
        pop ebx
    }
    out[0] = a; out[1] = b; out[2] = c; out[3] = d;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    unsigned a, b, c, d;
    __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(subleaf));
    out[0] = a; out[1] = b; out[2] = c; out[3] = d;
#else
    (void)leaf; (void)subleaf;
    out[0] = out[1] = out[2] = out[3] = 0;
#endif
}

/* The ID bit of EFLAGS toggles only where CPUID exists (Intel SDM, vol. 2A, CPUID). */
static int haveCpuid(void)
{
#if defined(_MSC_VER) && defined(_M_X64)
    return 1;
#elif defined(_MSC_VER) && defined(_M_IX86)
    ULONG changed;
    __asm {
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 0x200000
        push eax
        popfd
        pushfd
        pop eax
        push ecx
        popfd
        xor eax, ecx
        mov changed, eax
    }
    return (changed & 0x200000) != 0;
#elif defined(__GNUC__) && (defined(__i386__) || defined(__x86_64__))
    return 1;
#else
    return 0;
#endif
}

static ULONG bitsFor(ULONG count)
{
    ULONG bits = 0;
    while ((1UL << bits) < count) ++bits;
    return bits;
}

/* One processor's place: thread, core and package from its APIC identifier
 * and the widths CPUID gives (leaf 0xB; else leaves 1 and 4 or 0x80000008). */
static VOID placeProcessor(ULONG *package, ULONG *core, ULONG *thread)
{
    ULONG r[4], top, vendor[4], id, logical, cores = 1, smt, coreBits;
    *package = *core = *thread = 0;
    if (!haveCpuid()) return;
    cpuid(0, 0, vendor);
    top = vendor[0];
    if (top >= 0xb) {
        cpuid(0xb, 0, r);
        if (r[1]) {
            ULONG shift0 = r[0] & 0x1f, shift1;
            id = r[3];
            cpuid(0xb, 1, r);
            shift1 = (r[1] ? r[0] & 0x1f : shift0);
            *thread = id & ((1UL << shift0) - 1);
            *core = shift1 > shift0 ? (id >> shift0) & ((1UL << (shift1 - shift0)) - 1) : 0;
            *package = shift1 < 32 ? id >> shift1 : 0;
            return;
        }
    }
    if (top < 1) return;
    cpuid(1, 0, r);
    id = r[1] >> 24;
    logical = (r[3] & (1UL << 28)) ? (r[1] >> 16) & 0xff : 1;
    if (!logical) logical = 1;
    if (vendor[1] == 0x756e6547 && top >= 4) {            /* "Genu" */
        cpuid(4, 0, r);
        if (r[0] & 0x1f) cores = (r[0] >> 26) + 1;
    } else if (vendor[1] == 0x68747541) {                 /* "Auth" */
        cpuid(0x80000000, 0, r);
        if (r[0] >= 0x80000008) {
            cpuid(0x80000008, 0, r);
            cores = (r[2] & 0xff) + 1;
        }
    }
    if (cores > logical) cores = logical;
    smt = bitsFor(logical / cores);
    coreBits = bitsFor(cores);
    *thread = id & ((1UL << smt) - 1);
    *core = (id >> smt) & ((1UL << coreBits) - 1);
    *package = id >> (smt + coreBits);
}

static ULONG vendorOf(void)
{
    ULONG r[4];
    if (!haveCpuid()) return WK6_VENDOR_UNKNOWN;
    cpuid(0, 0, r);
    if (r[1] == 0x756e6547 && r[3] == 0x49656e69 && r[2] == 0x6c65746e) return WK6_VENDOR_INTEL;
    if (r[1] == 0x68747541 && r[3] == 0x69746e65 && r[2] == 0x444d4163) return WK6_VENDOR_AMD;
    return WK6_VENDOR_UNKNOWN;
}

/* Section 3.8: at bind time, PASSIVE_LEVEL, the thread moved to each
 * processor in turn; where it cannot move, the calling processor's place
 * stands for every processor. Numbers are dense, in processor order. */
static VOID readTopology(void)
{
    ULONG count = processorCount(), i, j, package[WK6_MAX_CPUS], core[WK6_MAX_CPUS], thread[WK6_MAX_CPUS];
    ULONG sockets = 0, cores = 0, perSocket = 0, perCore = 0;
    BOOLEAN moved = count == 1 || (setAffinity && revertAffinity && currentProcessor), set = FALSE;
    for (i = 0; i < count; ++i) {
        if (moved && count > 1) {
            setAffinity((KAFFINITY)1 << i);
            set = TRUE;
            if (thisProcessor() != i) moved = FALSE;
        }
        placeProcessor(&package[i], &core[i], &thread[i]);
        if (!moved) {
            package[i] = package[0];
            core[i] = core[0];
            thread[i] = i ? thread[0] : thread[i];
        }
    }
    if (set) revertAffinity();
    if (!moved && count > 1)
        DbgPrint("wkndis6: processor topology read on one processor only (no affinity service)\n");
    hwZero(processors, sizeof(processors));
    for (i = 0; i < count; ++i) {
        ULONG socketId = sockets, coreId = cores, threadId = 0, inSocket = 0;
        for (j = 0; j < i; ++j) {
            if (package[j] == package[i]) {
                socketId = processors[j].SocketId;
                if (core[j] == core[i]) {
                    coreId = processors[j].CoreId;
                    ++threadId;
                }
            }
        }
        if (socketId == sockets) ++sockets;
        if (coreId == cores) ++cores;
        processors[i].Group = 0;
        processors[i].Number = (UCHAR)i;
        processors[i].SocketId = socketId;
        processors[i].CoreId = coreId;
        processors[i].HyperThreadId = threadId;
        if (threadId + 1 > perCore) perCore = threadId + 1;
        for (j = 0; j <= i; ++j)
            if (processors[j].SocketId == socketId && processors[j].HyperThreadId == 0) ++inSocket;
        if (inSocket > perSocket) perSocket = inSocket;
    }
    hwZero(&topology, sizeof(topology));
    topology.Header.Type = WK6_OBJECT_DEFAULT;
    topology.Header.Revision = 1;
    topology.Header.Size = (USHORT)WK6_SIZE_PROCESSOR_INFO_1;
    topology.ProcessorVendor = vendorOf();
    topology.NumSockets = sockets;
    topology.NumCores = cores;
    topology.NumCoresPerSocket = perSocket;
    topology.MaxHyperThreadingProcsPerCore = perCore;
    topology.ProcessorInfoOffset = (ULONG)((sizeof(topology) + sizeof(ULONG) - 1) & ~(sizeof(ULONG) - 1));
    topology.NumberOfProcessors = count;
    topology.ProcessorInfoEntrySize = sizeof(WK6_PROCESSOR_INFO_EX);
    topologyRead = TRUE;
}

WK6_LIBRARY WKN6_STATUS WK6_API NdisGetProcessorInformationEx(PVOID handle, PVOID info, SIZE_T *size)
{
    SIZE_T needed;
    ULONG i;
    PUCHAR out = info;
    (void)handle;
    if (!size) return WKN6_STATUS_INVALID_PARAMETER;
    if (!topologyRead) return WKN6_STATUS_FAILURE;
    needed = topology.ProcessorInfoOffset + (SIZE_T)topology.NumberOfProcessors * sizeof(WK6_PROCESSOR_INFO_EX);
    if (!info || *size < needed) {
        *size = needed;
        return WKN6_STATUS_BUFFER_TOO_SHORT;
    }
    hwZero(out, needed);
    for (i = 0; i < sizeof(topology); ++i) out[i] = ((const UCHAR *)&topology)[i];
    for (i = 0; i < topology.NumberOfProcessors * sizeof(WK6_PROCESSOR_INFO_EX); ++i)
        out[topology.ProcessorInfoOffset + i] = ((const UCHAR *)processors)[i];
    *size = needed;
    return WKN6_STATUS_SUCCESS;
}

/* ------------------------------------------------------------ record 0119, easy-names amendment */

/* The processors this route counts (processorCount: route A the system's
 * KeNumberProcessors, route C its active set, the 98 family one). */
WK6_LIBRARY ULONG Wk6CpuCount(void)
{
    return processorCount();
}

WK6_LIBRARY ULONG Wk6CpuIndex(void)
{
    ULONG index = thisProcessor();
    return index < processorCount() ? index : 0;
}

WK6_LIBRARY VOID Wk6CpuPlace(ULONG index, ULONG *socket, ULONG *core, ULONG *thread)
{
    *socket = *core = *thread = 0;
    if (!topologyRead || index >= topology.NumberOfProcessors) return;
    *socket = processors[index].SocketId;
    *core = processors[index].CoreId;
    *thread = processors[index].HyperThreadId;
}

WK6_LIBRARY VOID Wk6CpuSummary(ULONG *summary)
{
    if (!topologyRead) {
        summary[0] = WK6_VENDOR_UNKNOWN;
        summary[1] = summary[2] = summary[3] = summary[4] = 1;
        return;
    }
    summary[0] = topology.ProcessorVendor;
    summary[1] = topology.NumSockets;
    summary[2] = topology.NumCores;
    summary[3] = topology.NumCoresPerSocket;
    summary[4] = topology.MaxHyperThreadingProcsPerCore;
}

/* NDIS_TIMER is the KTIMER then the KDPC that NdisInitializeTimer set up
 * (WDK 7.1 ndis.h); Windows 7's NdisSetPeriodicTimer arms the pair with a
 * period, as here. */
WK6_LIBRARY BOOLEAN Wk6SetPeriodicKernelTimer(PVOID timer, UINT milliseconds)
{
    LARGE_INTEGER due;
    if (!setTimerEx || !timer) return FALSE;
    due.QuadPart = -(LONGLONG)milliseconds * 10000;
    setTimerEx((PKTIMER)&((WKN_NDIS_TIMER *)timer)->Timer, due, (LONG)milliseconds,
        (PKDPC)&((WKN_NDIS_TIMER *)timer)->Dpc);
    return TRUE;
}

#endif
