/* Stand-in WDM declarations for the host tests of the stage-2 memory, PCI
 * and DMA services (src/kernel/vxd_mem.c, vxd_pci.c, vxd_dma.c). Only what
 * those modules and kernel/vxd_host.h use is declared; layouts follow the
 * DDK's field names, not its sizes, since the tests run on a 64-bit host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_MEM_NTDDK_H
#define WINWDM_QA_VMM_MEM_NTDDK_H
#include <stddef.h>
#include <stdint.h>

#define NTAPI
#define FASTCALL
#define IN
#define OUT
#define OPTIONAL

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR, *PCHAR, *PSTR;
typedef const char *PCSTR;
typedef int16_t SHORT, CSHORT;
typedef uint16_t USHORT, *PUSHORT, WCHAR, *PWSTR;
typedef const uint16_t *PCWSTR;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, *PLONG, NTSTATUS, KPRIORITY;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef uintptr_t ULONG_PTR, SIZE_T, *PSIZE_T, PFN_NUMBER, *PPFN_NUMBER;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;
typedef ULONG ACCESS_MASK;
#define STATUS_NOT_MAPPED_VIEW ((NTSTATUS)0xc0000019L)
#define STATUS_INVALID_VIEW_SIZE ((NTSTATUS)0xc000001fL)
typedef enum _MODE { KernelMode, UserMode, MaximumMode } MODE;

typedef union {
    struct { ULONG LowPart; LONG HighPart; } u;
    struct { ULONG LowPart; LONG HighPart; };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER, PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;

typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
/* Named by kernel/vxd_host.h's WkNameForObject (design record 0025). */
typedef struct { ULONG Length; HANDLE RootDirectory; PUNICODE_STRING ObjectName; ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService; } OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000dL)
#define STATUS_INVALID_PARAMETER_2 ((NTSTATUS)0xc00000f0L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009aL)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbL)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbL)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define PAGE_SIZE 0x1000
#define PAGE_SHIFT 12

typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum { Executive } KWAIT_REASON;
typedef enum { DelayedWorkQueue, CriticalWorkQueue } WORK_QUEUE_TYPE;
typedef enum { BusRelations, EjectionRelations, PowerRelations, RemovalRelations,
    TargetDeviceRelation } DEVICE_RELATION_TYPE;
typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef enum { MmNonCached, MmCached, MmWriteCombined } MEMORY_CACHING_TYPE;
typedef enum { IoReadAccess, IoWriteAccess, IoModifyAccess } LOCK_OPERATION;
typedef enum { InterfaceTypeUndefined = -1, Internal, Isa, Eisa, MicroChannel, TurboChannel, PCIBus, PNPBus = 15 } INTERFACE_TYPE;
typedef enum { Cmos, EisaConfiguration, Pos, CbusConfiguration, PCIConfiguration } BUS_DATA_TYPE;
typedef ULONG DEVICE_TYPE;

typedef struct { LONG SignalState; LIST_ENTRY WaitListHead; } DISPATCHER_HEADER;
typedef struct _KEVENT { DISPATCHER_HEADER Header; } KEVENT, *PKEVENT, *PRKEVENT;
struct _KDPC;
typedef VOID (*PKDEFERRED_ROUTINE)(struct _KDPC *, PVOID, PVOID, PVOID);
typedef struct _KDPC { PKDEFERRED_ROUTINE DeferredRoutine; PVOID DeferredContext; } KDPC, *PKDPC, *PRKDPC;
typedef VOID (*PKSTART_ROUTINE)(PVOID);
typedef struct _WORK_QUEUE_ITEM { LIST_ENTRY List; PVOID WorkerRoutine; PVOID Parameter; } WORK_QUEUE_ITEM, *PWORK_QUEUE_ITEM;

typedef struct _MDL {
    struct _MDL *Next;
    CSHORT Size;
    CSHORT MdlFlags;
    PVOID Process;
    PVOID MappedSystemVa;
    PVOID StartVa;
    ULONG ByteCount;
    ULONG ByteOffset;
} MDL, *PMDL;
#define MDL_MAPPED_TO_SYSTEM_VA     0x0001
#define MDL_PAGES_LOCKED            0x0002
#define MDL_SOURCE_IS_NONPAGED_POOL 0x0004
#define MDL_PARTIAL                 0x0010
#define MDL_PARTIAL_HAS_BEEN_MAPPED 0x0020
#define MDL_WRITE_OPERATION         0x0080
#define MDL_PARENT_MAPPED_SYSTEM_VA 0x0100
#define MDL_IO_SPACE                 0x0800
#define MDL_MAPPING_CAN_FAIL        0x2000

typedef struct _IRP {
    PMDL MdlAddress;
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
} IRP, *PIRP;

typedef struct _DEVICE_OBJECT {
    struct _DEVICE_OBJECT *NextDevice;
    PIRP CurrentIrp;
    PVOID DeviceExtension;
} DEVICE_OBJECT, *PDEVICE_OBJECT;

typedef struct _DRIVER_OBJECT { PDEVICE_OBJECT DeviceObject; } DRIVER_OBJECT, *PDRIVER_OBJECT;

enum { Width8Bits, Width16Bits, Width32Bits };
enum { Compatible, TypeA, TypeB, TypeC };

typedef struct _DEVICE_DESCRIPTION {
    ULONG Version;
    BOOLEAN Master, ScatterGather, DemandMode, AutoInitialize, Dma32BitAddresses,
        IgnoreCount, Reserved1, Dma64BitAddresses;
    ULONG BusNumber, DmaChannel;
    INTERFACE_TYPE InterfaceType;
    ULONG DmaWidth, DmaSpeed, MaximumLength, DmaPort;
} DEVICE_DESCRIPTION, *PDEVICE_DESCRIPTION;

typedef struct _SCATTER_GATHER_ELEMENT {
    PHYSICAL_ADDRESS Address;
    ULONG Length;
    ULONG_PTR Reserved;
} SCATTER_GATHER_ELEMENT, *PSCATTER_GATHER_ELEMENT;
typedef struct _SCATTER_GATHER_LIST {
    ULONG NumberOfElements;
    ULONG_PTR Reserved;
    SCATTER_GATHER_ELEMENT Elements[1];
} SCATTER_GATHER_LIST, *PSCATTER_GATHER_LIST;

typedef enum { KeepObject = 1, DeallocateObject, DeallocateObjectKeepRegisters } IO_ALLOCATION_ACTION;
typedef IO_ALLOCATION_ACTION (*PDRIVER_CONTROL)(PDEVICE_OBJECT, PIRP, PVOID, PVOID);
typedef VOID (*PDRIVER_LIST_CONTROL)(PDEVICE_OBJECT, PIRP, PSCATTER_GATHER_LIST, PVOID);

typedef struct _DMA_ADAPTER {
    USHORT Version;
    USHORT Size;
    struct _DMA_OPERATIONS *DmaOperations;
} DMA_ADAPTER, *PDMA_ADAPTER;
typedef struct _DMA_OPERATIONS {
    ULONG Size;
    VOID (*PutDmaAdapter)(PDMA_ADAPTER);
    PVOID (*AllocateCommonBuffer)(PDMA_ADAPTER, ULONG, PPHYSICAL_ADDRESS, BOOLEAN);
    VOID (*FreeCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
    NTSTATUS (*AllocateAdapterChannel)(PDMA_ADAPTER, PDEVICE_OBJECT, ULONG, PDRIVER_CONTROL, PVOID);
    BOOLEAN (*FlushAdapterBuffers)(PDMA_ADAPTER, PMDL, PVOID, PVOID, ULONG, BOOLEAN);
    VOID (*FreeAdapterChannel)(PDMA_ADAPTER);
    VOID (*FreeMapRegisters)(PDMA_ADAPTER, PVOID, ULONG);
    PHYSICAL_ADDRESS (*MapTransfer)(PDMA_ADAPTER, PMDL, PVOID, PVOID, PULONG, BOOLEAN);
    ULONG (*GetDmaAlignment)(PDMA_ADAPTER);
    ULONG (*ReadDmaCounter)(PDMA_ADAPTER);
    NTSTATUS (*GetScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
        PDRIVER_LIST_CONTROL, PVOID, BOOLEAN);
    VOID (*PutScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, BOOLEAN);
} DMA_OPERATIONS, *PDMA_OPERATIONS;

#define PCI_INVALID_VENDORID 0xFFFF

typedef struct _CALLBACK_OBJECT *PCALLBACK_OBJECT;

#endif
