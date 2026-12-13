/* Stand-in WDM declarations for the host test of the pure parts of the
 * stage-2 Plug and Play manager (src/kernel/vxd_pnpid.c), on the base of
 * the scheduler test's (src/qa/vmm_sched_host/ntddk.h). Only what those modules and
 * kernel/vxd_host.h use is declared, with the DDK's field names; sizes are
 * the 64-bit host's, which the logic under test does not depend on.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_PNP_NTDDK_H
#define WINWDM_QA_VMM_PNP_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

#define NTAPI
#define FASTCALL
#define __cdecl
#define IN
#define OUT
#define OPTIONAL

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR, *PCHAR, *PSTR;
typedef const char *PCSTR, *PCSZ;
typedef int16_t SHORT, CSHORT;
typedef uint16_t USHORT, *PUSHORT, WCHAR, *PWSTR, *PWCH;
typedef const uint16_t *PCWSTR;
typedef uint32_t ULONG, *PULONG, ACCESS_MASK;
typedef int32_t LONG, *PLONG, NTSTATUS, KPRIORITY;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef uintptr_t ULONG_PTR, SIZE_T, *PSIZE_T, KSPIN_LOCK, *PKSPIN_LOCK;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;

typedef union {
    struct { ULONG LowPart; LONG HighPart; } u;
    struct { ULONG LowPart; LONG HighPart; };
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER, PHYSICAL_ADDRESS;
typedef union {
    struct { ULONG LowPart; ULONG HighPart; };
    ULONGLONG QuadPart;
} ULARGE_INTEGER;

typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
typedef struct { USHORT Length, MaximumLength; PCHAR Buffer; } ANSI_STRING, *PANSI_STRING;
typedef struct { ULONG Length; HANDLE RootDirectory; PUNICODE_STRING ObjectName; ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService; } OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
typedef struct { HANDLE UniqueProcess, UniqueThread; } CLIENT_ID, *PCLIENT_ID;

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_WAIT_0 ((NTSTATUS)0x00000000)
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102)
#define STATUS_PENDING ((NTSTATUS)0x00000103)
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000dL)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009aL)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xc0000024L)
#define STATUS_OBJECT_NAME_INVALID ((NTSTATUS)0xc0000033L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034L)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xc0000035L)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xc0000002L)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define OBJ_OPENIF 0x00000080L

typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum { NotificationTimer, SynchronizationTimer } TIMER_TYPE;
typedef enum { WaitAll, WaitAny } WAIT_TYPE;
typedef enum { Executive } KWAIT_REASON;
typedef enum { KernelMode, UserMode } MODE;
typedef enum { DelayedWorkQueue, CriticalWorkQueue } WORK_QUEUE_TYPE;
typedef enum { LowImportance, MediumImportance, HighImportance } KDPC_IMPORTANCE;
typedef enum { BusRelations, EjectionRelations, PowerRelations, RemovalRelations,
    TargetDeviceRelation } DEVICE_RELATION_TYPE;
typedef ULONG DEVICE_TYPE;

typedef struct {
    UCHAR Type;
    UCHAR Absolute;
    UCHAR Size;
    UCHAR Inserted;
    LONG SignalState;
    LIST_ENTRY WaitListHead;
} DISPATCHER_HEADER;
typedef struct _KEVENT { DISPATCHER_HEADER Header; } KEVENT, *PKEVENT, *PRKEVENT;
typedef struct _KSEMAPHORE { DISPATCHER_HEADER Header; LONG Limit; } KSEMAPHORE, *PKSEMAPHORE, *PRKSEMAPHORE;
struct _KTHREAD;
typedef struct _KTHREAD *PKTHREAD, *PETHREAD;
typedef struct _KMUTANT {
    DISPATCHER_HEADER Header;
    LIST_ENTRY MutantListEntry;
    struct _KTHREAD *OwnerThread;
    BOOLEAN Abandoned;
    UCHAR ApcDisable;
} KMUTANT, *PKMUTANT, KMUTEX, *PKMUTEX, *PRKMUTEX;
typedef struct _FAST_MUTEX {
    volatile LONG Count;
    PKTHREAD Owner;
    ULONG Contention;
    KEVENT Event;
    ULONG OldIrql;
} FAST_MUTEX, *PFAST_MUTEX;
struct _KDPC;
typedef VOID (*PKDEFERRED_ROUTINE)(struct _KDPC *, PVOID, PVOID, PVOID);
typedef struct _KDPC {
    UCHAR Type;
    UCHAR Importance;
    volatile USHORT Number;
    LIST_ENTRY DpcListEntry;
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID DeferredContext;
    PVOID SystemArgument1;
    PVOID SystemArgument2;
    volatile PVOID DpcData;
} KDPC, *PKDPC, *PRKDPC;
typedef struct _KTIMER {
    DISPATCHER_HEADER Header;
    ULARGE_INTEGER DueTime;
    LIST_ENTRY TimerListEntry;
    struct _KDPC *Dpc;
    ULONG Period;
} KTIMER, *PKTIMER;
typedef struct _KWAIT_BLOCK { LIST_ENTRY WaitListEntry; } KWAIT_BLOCK, *PKWAIT_BLOCK;
typedef VOID (*PKSTART_ROUTINE)(PVOID);
typedef VOID (*PWORKER_THREAD_ROUTINE)(PVOID);
typedef struct _WORK_QUEUE_ITEM { LIST_ENTRY List; PWORKER_THREAD_ROUTINE WorkerRoutine; PVOID Parameter; }
    WORK_QUEUE_ITEM, *PWORK_QUEUE_ITEM;

struct _IRP;
typedef struct _IRP IRP, *PIRP;
typedef struct _MDL { struct _MDL *Next; } MDL, *PMDL;
typedef struct _DEVICE_OBJECT {
    struct _DEVICE_OBJECT *NextDevice;
    PVOID DeviceExtension;
    struct _DRIVER_OBJECT *DriverObject;
} DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct _DRIVER_OBJECT { PDEVICE_OBJECT DeviceObject; } DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct _IO_WORKITEM *PIO_WORKITEM;
typedef VOID (*PIO_WORKITEM_ROUTINE)(PDEVICE_OBJECT, PVOID);
typedef VOID (*PCALLBACK_FUNCTION)(PVOID, PVOID, PVOID);
typedef struct _CALLBACK_OBJECT *PCALLBACK_OBJECT;
typedef PVOID POBJECT_TYPE;
typedef intptr_t LONG_PTR;

typedef enum { InterfaceTypeUndefined = -1, Internal, Isa, Eisa, MicroChannel, TurboChannel, PCIBus } INTERFACE_TYPE;
typedef ULONG_PTR KAFFINITY;
#define CmResourceTypePort 1
#define CmResourceTypeInterrupt 2
#define CmResourceTypeMemory 3
#define CmResourceTypeDma 4
#define CmResourceTypeDeviceSpecific 5
#define CmResourceShareDeviceExclusive 1
#define CmResourceShareDriverExclusive 2
#define CmResourceShareShared 3
#define CM_RESOURCE_PORT_IO 0x0001
#define CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE 0x0000
#define CM_RESOURCE_INTERRUPT_LATCHED 0x0001
#define CM_RESOURCE_MEMORY_READ_WRITE 0x0000
#define CM_RESOURCE_MEMORY_PREFETCHABLE 0x0004
typedef struct {
    UCHAR Type;
    UCHAR ShareDisposition;
    USHORT Flags;
    union {
        struct { PHYSICAL_ADDRESS Start; ULONG Length; } Port;
        struct { ULONG Level; ULONG Vector; KAFFINITY Affinity; } Interrupt;
        struct { PHYSICAL_ADDRESS Start; ULONG Length; } Memory;
        struct { ULONG Channel; ULONG Port; ULONG Reserved1; } Dma;
        struct { ULONG DataSize; ULONG Reserved1; ULONG Reserved2; } DeviceSpecificData;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;
typedef struct { USHORT Version; USHORT Revision; ULONG Count; CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1]; }
    CM_PARTIAL_RESOURCE_LIST;
typedef struct { INTERFACE_TYPE InterfaceType; ULONG BusNumber; CM_PARTIAL_RESOURCE_LIST PartialResourceList; }
    CM_FULL_RESOURCE_DESCRIPTOR;
typedef struct { ULONG Count; CM_FULL_RESOURCE_DESCRIPTOR List[1]; } CM_RESOURCE_LIST, *PCM_RESOURCE_LIST;
typedef struct {
    UCHAR Option, Type, ShareDisposition, Spare1;
    USHORT Flags, Spare2;
    union {
        struct { ULONG Length, Alignment; PHYSICAL_ADDRESS MinimumAddress, MaximumAddress; } Port;
        struct { ULONG Length, Alignment; PHYSICAL_ADDRESS MinimumAddress, MaximumAddress; } Memory;
        struct { ULONG MinimumVector, MaximumVector; } Interrupt;
        struct { ULONG MinimumChannel, MaximumChannel; } Dma;
    } u;
} IO_RESOURCE_DESCRIPTOR, *PIO_RESOURCE_DESCRIPTOR;
typedef struct { USHORT Version, Revision; ULONG Count; IO_RESOURCE_DESCRIPTOR Descriptors[1]; } IO_RESOURCE_LIST;
typedef struct {
    ULONG ListSize;
    INTERFACE_TYPE InterfaceType;
    ULONG BusNumber, SlotNumber, Reserved[3], AlternativeLists;
    IO_RESOURCE_LIST List[1];
} IO_RESOURCE_REQUIREMENTS_LIST, *PIO_RESOURCE_REQUIREMENTS_LIST;

#endif
