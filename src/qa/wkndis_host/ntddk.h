/* Stand-in WDM declarations for the host test of WKNDIS.SYS's kernel side
 * (src/ndis/wkndis.c, design record 0030): the DDK's names for what the
 * host image calls of the NT kernel and HAL, over the test kernel of
 * qa/wkndis_kern.c, which schedules the processors, DPCs, timers and IRQL
 * of a test deterministically. The DDK's field names; sizes are the build
 * host's, and every structure here fits inside the i386 layout
 * src/ndis/wkndisabi.h gives it, so that the host's casts between them hold.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKNDIS_NTDDK_H
#define WINWDM_QA_WKNDIS_NTDDK_H
#include <stddef.h>
#include <stdint.h>

#define NTKERNELAPI
#define NTAPI
#define NTSYSAPI
#define FASTCALL
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __cdecl
#define __cdecl
#endif
#define IN
#define OUT
#define OPTIONAL

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR, *PCHAR;
typedef const char *PCSTR;
typedef int16_t SHORT, CSHORT;
typedef uint16_t USHORT, *PUSHORT, WCHAR, *PWSTR, *PWCH;
typedef const uint16_t *PCWSTR;
#ifdef WKN_WPA_HOST_LLP64
typedef unsigned int ULONG, *PULONG, ACCESS_MASK;
typedef int LONG, *PLONG;
#else
typedef unsigned long ULONG, *PULONG, ACCESS_MASK;
typedef long LONG, *PLONG;
#endif
typedef int32_t NTSTATUS;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR, SIZE_T;
/* Match WKN_SPIN_LOCK's SpinLock field so the simulated kernel cannot
 * overwrite OldIrql on a host with wider pointers. */
#ifdef WKN_HOST_NDIS_SPIN_LOCK
typedef unsigned long KSPIN_LOCK, *PKSPIN_LOCK;
#else
typedef ULONG_PTR KSPIN_LOCK, *PKSPIN_LOCK;
#endif
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;

typedef union {
    struct { ULONG LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER, PHYSICAL_ADDRESS;

typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define HIGH_LEVEL 31

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define STATUS_PENDING ((NTSTATUS)0x00000103)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xC0000018)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_DEVICE_NOT_CONNECTED ((NTSTATUS)0xC000009D)
#define STATUS_DELETE_PENDING ((NTSTATUS)0xC0000056)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3)
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xC000000E)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define FIELD_OFFSET(t, f) ((LONG)offsetof(t, f))
#define CONTAINING_RECORD(a, t, f) ((t *)((PUCHAR)(a) - offsetof(t, f)))

typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum { Executive } KWAIT_REASON;
#define KernelMode 0
#define UserMode 1

/* ---------------------------------------------------------- the kernel */

typedef ULONG KAFFINITY;
typedef struct _KINTERRUPT *PKINTERRUPT;
typedef enum { LevelSensitive, Latched } KINTERRUPT_MODE;
typedef BOOLEAN (NTAPI *PKSERVICE_ROUTINE)(PKINTERRUPT, PVOID);
typedef BOOLEAN (NTAPI *PKSYNCHRONIZE_ROUTINE)(PVOID);
NTSTATUS IoConnectInterrupt(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID, PKSPIN_LOCK,
    ULONG, KIRQL, KIRQL, KINTERRUPT_MODE, BOOLEAN, KAFFINITY, BOOLEAN);
VOID IoDisconnectInterrupt(PKINTERRUPT);
BOOLEAN KeSynchronizeExecution(PKINTERRUPT, PKSYNCHRONIZE_ROUTINE, PVOID);

struct _KDPC;
typedef VOID (*PKDEFERRED_ROUTINE)(struct _KDPC *dpc, PVOID context, PVOID a1, PVOID a2);
typedef struct _KDPC {
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID DeferredContext, SystemArgument1, SystemArgument2;
    struct _KDPC *Next;
    int Inserted;
    int Target;                          /* KeSetTargetProcessorDpc; -1 for none */
    int Origin;                          /* the processor that queued it */
} KDPC, *PKDPC;

typedef struct _KTIMER {
    ULONGLONG Due;
    PKDPC Dpc;
    struct _KTIMER *Next;
    int Set, Signaled;
} KTIMER, *PKTIMER;

typedef struct { int Signaled, Type; } KEVENT, *PKEVENT, *PRKEVENT;

typedef struct {
    ULONG TitleIndex, Type, DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;
typedef enum { KeyValueBasicInformation, KeyValueFullInformation, KeyValuePartialInformation } KEY_VALUE_INFORMATION_CLASS;
#define REG_NONE 0
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define KEY_QUERY_VALUE 1
#define KEY_ALL_ACCESS 0xF003F
#define PLUGPLAY_REGKEY_DRIVER 2

/* ---------------------------------------------------------- the I/O manager */

typedef struct _MDL {
    struct _MDL *Next;
    CSHORT Size, MdlFlags;
    PVOID MappedSystemVa, StartVa;
    ULONG ByteCount, ByteOffset;
} MDL, *PMDL;
#define MDL_MAPPED_TO_SYSTEM_VA 0x0001
#define MDL_PAGES_LOCKED 0x0002
#define MDL_PARTIAL 0x0010
#define MDL_PARTIAL_HAS_BEEN_MAPPED 0x0020
#define MDL_SOURCE_IS_NONPAGED_POOL 0x0004
#define MDL_ALLOCATED_FIXED_SIZE 0x0008
#define MDL_ALLOCATED_MUST_SUCCEED 0x4000
#define PAGE_SIZE 4096UL
#define PAGE_SHIFT 12
#define MmGetMdlByteCount(m) ((m)->ByteCount)
#define MmGetMdlByteOffset(m) ((m)->ByteOffset)
#define MmGetMdlVirtualAddress(m) ((PVOID)((PUCHAR)(m)->StartVa + (m)->ByteOffset))
#define ADDRESS_AND_SIZE_TO_SPAN_PAGES(va, n) \
    ((ULONG)((((ULONG_PTR)(va) & (PAGE_SIZE - 1)) + (n) + PAGE_SIZE - 1) / PAGE_SIZE))

struct _DEVICE_OBJECT;
struct _IRP;
struct _DRIVER_OBJECT;
typedef NTSTATUS (*PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *device, struct _IRP *irp);
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct _DRIVER_OBJECT *driver, struct _DEVICE_OBJECT *pdo);
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(struct _DEVICE_OBJECT *device, struct _IRP *irp, PVOID context);
typedef VOID (*PDRIVER_CANCEL)(struct _DEVICE_OBJECT *device, struct _IRP *irp);
/* What the supplicant's door (src/ndis/wkndwpa.c) reads of a file object. */
typedef struct _FILE_OBJECT {
    PVOID FsContext, FsContext2;
#ifdef WK6SYS_NATIVE_DIAG_TEST
    UNICODE_STRING FileName;
    struct _FILE_OBJECT *RelatedFileObject;
#endif
} FILE_OBJECT, *PFILE_OBJECT;

#ifdef WK6SYS_NATIVE_DIAG_TEST
typedef struct {
    ACCESS_MASK DesiredAccess;
} IO_SECURITY_CONTEXT, *PIO_SECURITY_CONTEXT;
#define FILE_OPENED 1
#define FILE_READ_ACCESS 1
#define FILE_DEVICE_SECURE_OPEN 0x100
#define METHOD_BUFFERED 0
#define GENERIC_READ 0x80000000UL
#define FILE_GENERIC_READ 0x00120089UL
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184)
#define CTL_CODE(type, function, method, access) \
    (((type) << 16) | ((access) << 14) | ((function) << 2) | (method))
#define ASSERT assert
#endif

#define IRP_MJ_CREATE 0x00
#define IRP_MJ_CLOSE 0x02
#define IRP_MJ_DEVICE_CONTROL 0x0e
#define IRP_MJ_INTERNAL_DEVICE_CONTROL 0x0f
#define IRP_MJ_CLEANUP 0x12
#define IRP_MJ_POWER 0x16
#define IRP_MJ_SYSTEM_CONTROL 0x17
#define IRP_MJ_PNP 0x1b
#define IRP_MJ_MAXIMUM_FUNCTION 0x1b
#define IRP_MN_START_DEVICE 0x00
#define IRP_MN_QUERY_REMOVE_DEVICE 0x01
#define IRP_MN_REMOVE_DEVICE 0x02
#define IRP_MN_CANCEL_REMOVE_DEVICE 0x03
#define IRP_MN_STOP_DEVICE 0x04
#define IRP_MN_QUERY_STOP_DEVICE 0x05
#define IRP_MN_CANCEL_STOP_DEVICE 0x06
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define IRP_MN_QUERY_DEVICE_RELATIONS 0x07
#define IRP_MN_QUERY_CAPABILITIES 0x09
#define IRP_MN_QUERY_DEVICE_TEXT 0x0C
#define IRP_MN_FILTER_RESOURCE_REQUIREMENTS 0x0D
#define IRP_MN_QUERY_ID 0x13
#define IRP_MN_QUERY_INTERFACE 0x08
#define IRP_MN_SET_POWER 0x02
#define IRP_MN_WAIT_WAKE 0x00
#define IRP_MN_QUERY_POWER 0x03

typedef enum { SystemPowerState, DevicePowerState } POWER_STATE_TYPE;
typedef enum { PowerSystemUnspecified, PowerSystemWorking, PowerSystemSleeping1, PowerSystemSleeping2, PowerSystemSleeping3, PowerSystemHibernate, PowerSystemShutdown } SYSTEM_POWER_STATE;
typedef union { SYSTEM_POWER_STATE SystemState; int DeviceState; } POWER_STATE;

typedef enum { BusRelations, EjectionRelations, PowerRelations, RemovalRelations, TargetDeviceRelation } DEVICE_RELATION_TYPE;
typedef enum { BusQueryDeviceID, BusQueryHardwareIDs, BusQueryCompatibleIDs, BusQueryInstanceID } BUS_QUERY_ID_TYPE;
typedef enum { DeviceTextDescription, DeviceTextLocationInformation } DEVICE_TEXT_TYPE;

typedef struct { PDRIVER_ADD_DEVICE AddDevice; } DRIVER_EXTENSION, *PDRIVER_EXTENSION;
typedef VOID (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *driver);
typedef struct _DRIVER_OBJECT {
    PDRIVER_UNLOAD DriverUnload;
    PDRIVER_EXTENSION DriverExtension;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
    struct _DEVICE_OBJECT *DeviceObject;
    PVOID DriverStart;
    ULONG DriverSize;
    ULONG Flags; /* the DDK's member; bit 0 DRVO_UNLOAD_INVOKED */
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef struct _DEVICE_OBJECT {
    PDRIVER_OBJECT DriverObject;
    struct _DEVICE_OBJECT *AttachedDevice;
    PVOID DeviceExtension;
    ULONG Flags;
    CCHAR StackSize;
    int Deleted;
    ULONG DeviceType, Characteristics, AlignmentRequirement;
    LONG References;
    struct _DEVICE_OBJECT *NextDevice;
    PVOID DeviceObjectExtension;
} DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef enum { PNPBus = 0, Isa = 1, PCIBus = 5 } INTERFACE_TYPE;

/* WDM DMA adapter operations used by the NDIS host. */
typedef enum { Width8Bits, Width16Bits, Width32Bits } DMA_WIDTH;
typedef enum { Compatible, TypeA, TypeB, TypeC } DMA_SPEED;
typedef struct {
    ULONG Version;
    BOOLEAN Master, ScatterGather, DemandMode, AutoInitialize, Dma32BitAddresses;
    BOOLEAN IgnoreCount, Reserved, Dma64BitAddresses;
    ULONG BusNumber, DmaChannel;
    INTERFACE_TYPE InterfaceType;
    DMA_WIDTH DmaWidth;
    DMA_SPEED DmaSpeed;
    ULONG MaximumLength, DmaPort;
} DEVICE_DESCRIPTION, *PDEVICE_DESCRIPTION;
#define DEVICE_DESCRIPTION_VERSION 0
typedef struct {
    PHYSICAL_ADDRESS Address;
    ULONG Length;
    ULONG_PTR Reserved;
} SCATTER_GATHER_ELEMENT;
typedef struct {
    ULONG NumberOfElements;
    ULONG_PTR Reserved;
    SCATTER_GATHER_ELEMENT Elements[1];
} SCATTER_GATHER_LIST, *PSCATTER_GATHER_LIST;
typedef enum { KeepObject = 1, DeallocateObject, DeallocateObjectKeepRegisters } IO_ALLOCATION_ACTION;
typedef IO_ALLOCATION_ACTION (NTAPI *PDRIVER_CONTROL)(PDEVICE_OBJECT, struct _IRP *, PVOID, PVOID);
typedef VOID (NTAPI *PDRIVER_LIST_CONTROL)(PDEVICE_OBJECT, struct _IRP *, PSCATTER_GATHER_LIST, PVOID);
typedef struct _DMA_ADAPTER {
    USHORT Version, Size;
    struct _DMA_OPERATIONS *DmaOperations;
} DMA_ADAPTER, *PDMA_ADAPTER;
typedef struct _DMA_OPERATIONS {
    ULONG Size;
    VOID (NTAPI *PutDmaAdapter)(PDMA_ADAPTER);
    PVOID (NTAPI *AllocateCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS *, BOOLEAN);
    VOID (NTAPI *FreeCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
    NTSTATUS (NTAPI *AllocateAdapterChannel)(PDMA_ADAPTER, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID);
    BOOLEAN (NTAPI *FlushAdapterBuffers)(PDMA_ADAPTER, PMDL, PVOID, PVOID, ULONG, BOOLEAN);
    VOID (NTAPI *FreeAdapterChannel)(PDMA_ADAPTER);
    VOID (NTAPI *FreeMapRegisters)(PDMA_ADAPTER, PVOID, ULONG);
    PHYSICAL_ADDRESS (NTAPI *MapTransfer)(PDMA_ADAPTER, PMDL, PVOID, PVOID, PULONG, BOOLEAN);
    ULONG (NTAPI *GetDmaAlignment)(PDMA_ADAPTER);
    ULONG (NTAPI *ReadDmaCounter)(PDMA_ADAPTER);
    NTSTATUS (NTAPI *GetScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
                                          PDRIVER_LIST_CONTROL, PVOID, BOOLEAN);
    VOID (NTAPI *PutScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, BOOLEAN);
    /* Version 2 (record 0112): the layer reads these only within Size. */
    NTSTATUS (NTAPI *CalculateScatterGatherList)(PDMA_ADAPTER, PMDL, PVOID, ULONG, PULONG, PULONG);
    NTSTATUS (NTAPI *BuildScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
                                            PDRIVER_LIST_CONTROL, PVOID, BOOLEAN, PVOID, ULONG);
} DMA_OPERATIONS;
PDMA_ADAPTER IoGetDmaAdapter(PDEVICE_OBJECT, PDEVICE_DESCRIPTION, PULONG);

#define DO_BUFFERED_IO 0x00000004
#define DO_DIRECT_IO 0x00000010
#define DO_POWER_PAGABLE 0x00002000
#define DO_POWER_INRUSH 0x00004000
#define DO_DEVICE_INITIALIZING 0x00000080
#define FILE_DEVICE_NETWORK 0x00000012

/* Start IRP resource lists, in the DDK's field order. Host sizes only. */
typedef enum { PCIConfiguration = 4 } BUS_DATA_TYPE;
typedef enum { DevicePropertyBusNumber, DevicePropertyAddress, DevicePropertyDriverKeyName, DevicePropertyHardwareID,
    DevicePropertyFriendlyName, DevicePropertyDeviceDescription } DEVICE_REGISTRY_PROPERTY;
typedef enum { MmNonCached, MmCached } MEMORY_CACHING_TYPE;
#define CmResourceTypePort 1
#define CmResourceTypeInterrupt 2
#define CmResourceTypeMemory 3
#define CmResourceTypeDeviceSpecific 5
#define CM_RESOURCE_PORT_IO 1
#define CM_RESOURCE_INTERRUPT_LATCHED 1
#define CmResourceShareDeviceExclusive 1
#define CmResourceShareShared 3
#define PCI_WHICHSPACE_CONFIG 0x0
#define PCI_WHICHSPACE_ROM 0x52696350
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#ifdef WK6SYS_NATIVE_DIAG_TEST
typedef const GUID *LPCGUID;
typedef const UNICODE_STRING *PCUNICODE_STRING;
#endif
typedef VOID (NTAPI *PINTERFACE_REFERENCE)(PVOID);
typedef VOID (NTAPI *PINTERFACE_DEREFERENCE)(PVOID);
typedef struct {
    USHORT Size, Version;
    PVOID Context;
    PINTERFACE_REFERENCE InterfaceReference;
    PINTERFACE_DEREFERENCE InterfaceDereference;
} INTERFACE, *PINTERFACE;
typedef ULONG (NTAPI *PGET_SET_DEVICE_DATA)(PVOID, ULONG, PVOID, ULONG, ULONG);
typedef struct {
    USHORT Size, Version;
    PVOID Context;
    PINTERFACE_REFERENCE InterfaceReference;
    PINTERFACE_DEREFERENCE InterfaceDereference;
    PVOID TranslateBusAddress, GetDmaAdapter;
    PGET_SET_DEVICE_DATA SetBusData, GetBusData;
} BUS_INTERFACE_STANDARD, *PBUS_INTERFACE_STANDARD;
typedef struct {
    UCHAR Type, ShareDisposition;
    USHORT Flags;
    union {
        struct { PHYSICAL_ADDRESS Start; uint32_t Length; } Port, Memory;
        struct { uint32_t Level, Vector, Affinity; } Interrupt;
        struct { uint32_t DataSize, Reserved1, Reserved2; } DeviceSpecificData;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;
typedef struct {
    USHORT Version, Revision;
    uint32_t Count;
    CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
} CM_PARTIAL_RESOURCE_LIST, *PCM_PARTIAL_RESOURCE_LIST;
typedef struct {
    INTERFACE_TYPE InterfaceType;
    uint32_t BusNumber;
    CM_PARTIAL_RESOURCE_LIST PartialResourceList;
} CM_FULL_RESOURCE_DESCRIPTOR;
typedef struct {
    uint32_t Count;
    CM_FULL_RESOURCE_DESCRIPTOR List[1];
} CM_RESOURCE_LIST, *PCM_RESOURCE_LIST;

NTSTATUS IoGetDeviceProperty(PDEVICE_OBJECT, DEVICE_REGISTRY_PROPERTY, ULONG, PVOID, PULONG);
ULONG HalGetBusDataByOffset(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
ULONG HalGetInterruptVector(INTERFACE_TYPE, ULONG, ULONG, ULONG, PKIRQL, KAFFINITY *);
ULONG HalSetBusDataByOffset(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
PVOID MmMapIoSpace(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
VOID MmUnmapIoSpace(PVOID, SIZE_T);
UCHAR READ_PORT_UCHAR(PUCHAR);
USHORT READ_PORT_USHORT(PUSHORT);
ULONG READ_PORT_ULONG(PULONG);
VOID WRITE_PORT_UCHAR(PUCHAR, UCHAR);
VOID WRITE_PORT_USHORT(PUSHORT, USHORT);
VOID WRITE_PORT_ULONG(PULONG, ULONG);

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction, Control;
    union {
        struct { ULONG SystemContext; POWER_STATE_TYPE Type; POWER_STATE State; ULONG ShutdownType; } Power;
        struct { PCM_RESOURCE_LIST AllocatedResources, AllocatedResourcesTranslated; } StartDevice;
        struct { DEVICE_RELATION_TYPE Type; } QueryDeviceRelations;
        struct { BUS_QUERY_ID_TYPE IdType; } QueryId;
        struct { DEVICE_TEXT_TYPE DeviceTextType; ULONG LocaleId; } QueryDeviceText;
        struct { ULONG OutputBufferLength, InputBufferLength, IoControlCode; PVOID Type3InputBuffer; } DeviceIoControl;
#ifdef WK6SYS_NATIVE_DIAG_TEST
        struct { PIO_SECURITY_CONTEXT SecurityContext; } Create;
#endif
        struct { PVOID Argument1, Argument2, Argument3, Argument4; } Others;
        struct { const GUID *InterfaceType; USHORT Size, Version; PINTERFACE Interface; PVOID InterfaceSpecificData; } QueryInterface;
    } Parameters;
    PDEVICE_OBJECT DeviceObject;
    PFILE_OBJECT FileObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

typedef struct { ULONG Count; PDEVICE_OBJECT Objects[1]; } DEVICE_RELATIONS, *PDEVICE_RELATIONS;
#define SL_INVOKE_ON_SUCCESS 0x40
#define SL_INVOKE_ON_ERROR 0x80
#define SL_INVOKE_ON_CANCEL 0x20

typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK;
typedef struct _IRP {
    IO_STATUS_BLOCK IoStatus;
    CCHAR StackCount, CurrentLocation;
    BOOLEAN PendingReturned;
    PIO_STACK_LOCATION Current;
    union { PVOID SystemBuffer; } AssociatedIrp;
    KPROCESSOR_MODE RequestorMode;
    BOOLEAN Cancel;
    KIRQL CancelIrql;
    PDRIVER_CANCEL CancelRoutine;
    struct { struct { PVOID DriverContext[4]; } Overlay; } Tail;
    int MarkedPending;
    IO_STACK_LOCATION Stack[8];
} IRP, *PIRP;
#define IO_NO_INCREMENT 0
#define IoMarkIrpPending(i) ((i)->MarkedPending = 1)
static inline PDRIVER_CANCEL IoSetCancelRoutine(PIRP irp, PDRIVER_CANCEL routine)
{
    return __atomic_exchange_n(&irp->CancelRoutine, routine, __ATOMIC_SEQ_CST);
}

#define IoGetCurrentIrpStackLocation(i) ((i)->Current)
#define IoGetNextIrpStackLocation(i) ((i)->Current - 1)
#define IoSkipCurrentIrpStackLocation(i) ((i)->CurrentLocation++, (i)->Current++)
#define IoSetNextIrpStackLocation(i) ((i)->CurrentLocation--, (i)->Current--)
#define IoCopyCurrentIrpStackLocationToNext(i) do { \
    PIO_STACK_LOCATION n_ = IoGetNextIrpStackLocation(i); \
    *n_ = *(i)->Current; n_->CompletionRoutine = NULL; n_->Context = NULL; n_->Control = 0; } while (0)
#define IoSetCompletionRoutine(i, r, c, s, e, x) do { \
    PIO_STACK_LOCATION n_ = IoGetNextIrpStackLocation(i); \
    n_->CompletionRoutine = (r); n_->Context = (c); \
    n_->Control = (UCHAR)(((s) ? SL_INVOKE_ON_SUCCESS : 0) | ((e) ? SL_INVOKE_ON_ERROR : 0) | ((x) ? SL_INVOKE_ON_CANCEL : 0)); } while (0)
#define IoCallDriver(d, i) IofCallDriver(d, i)
#define IoCompleteRequest(i, b) IofCompleteRequest(i, b)

/* ---------------------------------------------------------- the services */

ULONG WknTestSaveFlags(VOID);
VOID WknTestRestoreFlags(ULONG flags);
ULONG ExInterlockedAddUlong(PULONG value, ULONG increment, PKSPIN_LOCK lock);
LARGE_INTEGER ExInterlockedAddLargeInteger(PLARGE_INTEGER value, LARGE_INTEGER increment, PKSPIN_LOCK lock);
VOID KeInitializeSpinLock(PKSPIN_LOCK lock);
struct _LIST_ENTRY *ExInterlockedInsertHeadList(struct _LIST_ENTRY *head, struct _LIST_ENTRY *entry, PKSPIN_LOCK lock);
VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old);
VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old);
VOID KeAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock);
VOID KeReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock);
KIRQL KeGetCurrentIrql(VOID);
KIRQL FASTCALL KfRaiseIrql(KIRQL to);
VOID FASTCALL KfLowerIrql(KIRQL to);
VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock);
VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock);
BOOLEAN NTAPI ExIsProcessorFeaturePresent(ULONG feature);
VOID KeRaiseIrql(KIRQL to, PKIRQL old);
VOID KeLowerIrql(KIRQL to);
LONG InterlockedIncrement(volatile LONG *p);
LONG InterlockedDecrement(volatile LONG *p);
LONG InterlockedExchange(volatile LONG *p, LONG v);

VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context);
BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2);
BOOLEAN KeRemoveQueueDpc(PKDPC dpc);
VOID KeStallExecutionProcessor(ULONG microseconds);
PIRP IoAllocateIrp(CCHAR stackSize, BOOLEAN charge);
VOID IoFreeIrp(PIRP irp);
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name);
/* Route C's forms (record 0118): the DDK's inline processor number and the
 * active set. */
KAFFINITY KeQueryActiveProcessors(VOID);
ULONG KeGetCurrentProcessorNumber(VOID);
VOID KeInitializeTimer(PKTIMER timer);
BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc);
BOOLEAN KeCancelTimer(PKTIMER timer);
VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN state);
LONG KeSetEvent(PKEVENT event, LONG increment, BOOLEAN wait);
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout);
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval);
VOID KeQuerySystemTime(PLARGE_INTEGER time);
ULONG KeQueryTimeIncrement(void);
ULONGLONG KeQueryInterruptTime(VOID);
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102)
typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
static inline BOOLEAN IsListEmpty(PLIST_ENTRY head) { return head->Flink == head; }
static inline void InsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry)
{
    entry->Flink = head->Flink;
    entry->Blink = head;
    head->Flink->Blink = entry;
    head->Flink = entry;
}
#define KeClearEvent(e) ((e)->Signaled = 0)
/* KeTickCount as an i386 image reads it: a KSYSTEM_TIME through its import slot. */
typedef struct { ULONG LowPart; LONG High1Time; LONG High2Time; } KSYSTEM_TIME, *PKSYSTEM_TIME;
extern const PKSYSTEM_TIME kernTickCountSlot __asm__("__imp__KeTickCount");
#define KeQueryTickCount(c) do { (c)->QuadPart = (LONGLONG)(((ULONGLONG)kernTickCountSlot->High1Time << 32) | kernTickCountSlot->LowPart); } while (0)
typedef VOID (NTAPI *PWORKER_THREAD_ROUTINE)(PVOID parameter);
typedef struct _WORK_QUEUE_ITEM {
    LIST_ENTRY List;
    PWORKER_THREAD_ROUTINE WorkerRoutine;
    PVOID Parameter;
} WORK_QUEUE_ITEM, *PWORK_QUEUE_ITEM;
typedef enum { CriticalWorkQueue, DelayedWorkQueue } WORK_QUEUE_TYPE;
#define ExInitializeWorkItem(item, routine, context) \
    do { (item)->WorkerRoutine = (routine); (item)->Parameter = (context); } while (0)
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type);

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag);
VOID ExFreePool(PVOID p);
typedef struct {
    UCHAR MajorFunctionCode, RetryCount;
    USHORT DumpDataSize, NumberOfStrings, StringOffset, EventCategory;
    NTSTATUS ErrorCode;
    ULONG UniqueErrorValue;
    NTSTATUS FinalStatus;
    ULONG SequenceNumber, IoControlCode;
    LARGE_INTEGER DeviceOffset;
    ULONG DumpData[1];
} IO_ERROR_LOG_PACKET, *PIO_ERROR_LOG_PACKET;
#define ERROR_LOG_MAXIMUM_SIZE 0x98

PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN charge, PIRP irp);
VOID IoFreeMdl(PMDL mdl);
VOID MmBuildMdlForNonPagedPool(PMDL mdl);
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
PVOID MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode,
    MEMORY_CACHING_TYPE cache, PVOID base, ULONG bugCheck, ULONG priority);
int WkCcHasXadd(void);
unsigned long WkCcSaveDisable(void);
void WkCcRestore(unsigned long flags);

NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name, ULONG type,
    ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
VOID IoDeleteDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
VOID IoDetachDevice(PDEVICE_OBJECT lower);
NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp);
VOID IofCompleteRequest(PIRP irp, CCHAR boost);
VOID PoStartNextPowerIrp(PIRP irp);
/* The WDM remove lock (the DDK's macros over the Ex routines); a host fake implements it. */
typedef struct { LONG Count; BOOLEAN Removed; KEVENT Done; } IO_REMOVE_LOCK, *PIO_REMOVE_LOCK;
VOID IoInitializeRemoveLock(PIO_REMOVE_LOCK lock, ULONG tag, ULONG minutes, ULONG highWater);
NTSTATUS IoAcquireRemoveLock(PIO_REMOVE_LOCK lock, PVOID tag);
VOID IoReleaseRemoveLock(PIO_REMOVE_LOCK lock, PVOID tag);
VOID IoReleaseRemoveLockAndWait(PIO_REMOVE_LOCK lock, PVOID tag);
NTSTATUS PoCallDriver(PDEVICE_OBJECT device, PIRP irp);
VOID IoInvalidateDeviceRelations(PDEVICE_OBJECT device, DEVICE_RELATION_TYPE type);
LONG ObfReferenceObject(PVOID object);
LONG ObfDereferenceObject(PVOID object);
#define ObReferenceObject(o) ObfReferenceObject(o)
#define ObDereferenceObject(o) ObfDereferenceObject(o)
NTSTATUS IoOpenDeviceRegistryKey(PDEVICE_OBJECT pdo, ULONG which, ACCESS_MASK access, PHANDLE key);
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS cls, PVOID info,
    ULONG length, PULONG result);
NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG index, ULONG type, PVOID data, ULONG size);
NTSTATUS ZwClose(HANDLE key);
VOID RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR text);
typedef struct { USHORT Length, MaximumLength; char *Buffer; } ANSI_STRING, *PANSI_STRING;
typedef const char *PCSZ;
#define MDL_MAPPING_CAN_FAIL 0x2000
VOID RtlInitAnsiString(PANSI_STRING s, PCSZ text);
NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING d, PANSI_STRING s, BOOLEAN allocate);
ULONG DbgPrint(const char *format, ...);
BOOLEAN MmIsAddressValid(PVOID address);

/* ---------------------------------------------------------- files, keys, links (record 0030, section 3.4d) */

typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    PUNICODE_STRING ObjectName;
    ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService;
} OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
#define OBJ_CASE_INSENSITIVE 0x00000040L
#define InitializeObjectAttributes(p, n, a, r, s) do { \
    (p)->Length = sizeof(OBJECT_ATTRIBUTES); (p)->RootDirectory = (r); (p)->Attributes = (a); \
    (p)->ObjectName = (n); (p)->SecurityDescriptor = (s); (p)->SecurityQualityOfService = NULL; } while (0)
typedef IO_STATUS_BLOCK *PIO_STATUS_BLOCK;
typedef VOID (*PIO_APC_ROUTINE)(PVOID context, PIO_STATUS_BLOCK iosb, ULONG reserved);
typedef struct {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
} FILE_STANDARD_INFORMATION;
typedef enum { FileDirectoryInformation = 1, FileStandardInformation = 5 } FILE_INFORMATION_CLASS;
#define FILE_READ_DATA 0x0001
#define FILE_READ_ATTRIBUTES 0x0080
#define SYNCHRONIZE 0x00100000L
#define FILE_ATTRIBUTE_NORMAL 0x00000080
#define FILE_SHARE_READ 0x00000001
#define FILE_OPEN 0x00000001
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020
#define STATUS_END_OF_FILE ((NTSTATUS)0xC0000011)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035)
NTSTATUS ZwCreateFile(PHANDLE file, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes, PIO_STATUS_BLOCK iosb,
    PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaLength);
NTSTATUS ZwReadFile(HANDLE file, HANDLE event, PIO_APC_ROUTINE apc, PVOID apcContext, PIO_STATUS_BLOCK iosb,
    PVOID buffer, ULONG length, PLARGE_INTEGER offset, PULONG key);
NTSTATUS ZwQueryInformationFile(HANDLE file, PIO_STATUS_BLOCK iosb, PVOID info, ULONG length, FILE_INFORMATION_CLASS cls);
NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes);
NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING device);
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link);
BOOLEAN KeReadStateTimer(PKTIMER timer);
PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID address);

NTSTATUS RtlUnicodeStringToAnsiString(PANSI_STRING d, PUNICODE_STRING s, BOOLEAN allocate);
NTSTATUS RtlUpcaseUnicodeString(PUNICODE_STRING d, PUNICODE_STRING s, BOOLEAN allocate);
LONG RtlCompareUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive);
BOOLEAN RtlEqualUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive);
PLIST_ENTRY ExInterlockedInsertTailList(PLIST_ENTRY h, PLIST_ENTRY e, PKSPIN_LOCK l);
PLIST_ENTRY ExInterlockedRemoveHeadList(PLIST_ENTRY h, PKSPIN_LOCK l);
ULONG KeGetRecommendedSharedDataAlignment(void);
typedef enum { KeyBasicInformation } KEY_INFORMATION_CLASS;
typedef struct { LARGE_INTEGER LastWriteTime; ULONG TitleIndex, NameLength; WCHAR Name[1]; } KEY_BASIC_INFORMATION, *PKEY_BASIC_INFORMATION;
NTSTATUS ZwEnumerateKey(HANDLE key, ULONG index, KEY_INFORMATION_CLASS cls, PVOID info, ULONG length, PULONG result);

/* ---------------------------------------------------------- the supplicant's door (record 0036, section 3.3) */

typedef struct { ULONG LowPart; LONG HighPart; } LUID;
BOOLEAN SeSinglePrivilegeCheck(LUID privilege, KPROCESSOR_MODE mode);
VOID IoAcquireCancelSpinLock(PKIRQL irql);
VOID IoReleaseCancelSpinLock(KIRQL irql);
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120)

#endif
