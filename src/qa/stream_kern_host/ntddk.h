/* Stand-in WDM declarations for the host test of STREAM.SYS's WDM side
 * (src/kernel/stream.c, design record 0033; test src/qa/stream_kern_test.c):
 * the DDK's names for what the image calls of the NT kernel, over the test
 * kernel of src/qa/stream_kern.c, whose threads are coroutines of which one
 * runs at a time, switched only where a thread waits, sleeps or is made to
 * give way at a point the test chooses; whose DPCs, timers and work items run
 * when the test or an idle kernel says, on a virtual clock. The DDK's field
 * names; sizes are the build host's, the test reads the image's logic and not
 * the i386 layout (src/kernel/stream_layout.c checks that against the DDK).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_STREAM_KERN_NTDDK_H
#define WINWDM_QA_STREAM_KERN_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NTAPI
#define FASTCALL
#define __stdcall
#define __cdecl
#define IN
#define OUT
#define OPTIONAL
#define WKS_STREAMAPI
#define PAGE_SIZE 4096UL

typedef void VOID;
typedef void *PVOID;
typedef const void *PCVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR, *PCHAR;
typedef int16_t SHORT, CSHORT;
typedef uint16_t USHORT, *PUSHORT;
typedef wchar_t WCHAR, *PWSTR;
typedef const wchar_t *PCWSTR;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, *PLONG, NTSTATUS;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR, SIZE_T;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;
typedef ULONG ACCESS_MASK;

typedef union _LARGE_INTEGER {
    struct { ULONG LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER, PHYSICAL_ADDRESS;

typedef struct _GUID { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#define IsEqualGUID(a, b) (memcmp((a), (b), sizeof(GUID)) == 0)

typedef struct _UNICODE_STRING { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define KernelMode 0
#define UserMode 1

#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#define STATUS_PENDING ((NTSTATUS)0x00000103L)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010L)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011L)
#define STATUS_INVALID_BUFFER_SIZE ((NTSTATUS)0xC0000206L)
#define STATUS_INVALID_USER_BUFFER ((NTSTATUS)0xC00000E8L)
#define STATUS_TOO_MANY_NODES ((NTSTATUS)0xC000020EL)
#define STATUS_DELETE_PENDING ((NTSTATUS)0xC0000056L)
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120L)
#define STATUS_NOT_FOUND ((NTSTATUS)0xC0000225L)
#define STATUS_NO_MATCH ((NTSTATUS)0xC000001EL)
#define STATUS_REVISION_MISMATCH ((NTSTATUS)0xC0000059L)
#define STATUS_DEVICE_REMOVED ((NTSTATUS)0xC00002B6L)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184L)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define CONTAINING_RECORD(a, t, f) ((t *)((PUCHAR)(a) - offsetof(t, f)))

typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum { Executive } KWAIT_REASON;
typedef enum { IoReadAccess, IoWriteAccess } LOCK_OPERATION;
typedef enum { DelayedWorkQueue, CriticalWorkQueue } WORK_QUEUE_TYPE;
typedef enum { Internal = 0, Isa = 1, PCIBus = 5 } INTERFACE_TYPE;
typedef enum { LevelSensitive, Latched } KINTERRUPT_MODE;

/* ---------------------------------------------------------- lists */

typedef struct _LIST_ENTRY { struct _LIST_ENTRY *Flink, *Blink; } LIST_ENTRY, *PLIST_ENTRY;
static inline VOID InitializeListHead(PLIST_ENTRY h) { h->Flink = h->Blink = h; }
static inline BOOLEAN IsListEmpty(PLIST_ENTRY h) { return h->Flink == h; }
static inline VOID InsertTailList(PLIST_ENTRY h, PLIST_ENTRY e)
{
    e->Flink = h; e->Blink = h->Blink; h->Blink->Flink = e; h->Blink = e;
}
/* A second removal of an entry faults, as it would corrupt a list. */
static inline BOOLEAN RemoveEntryList(PLIST_ENTRY e)
{
    PLIST_ENTRY f = e->Flink, b = e->Blink;
    b->Flink = f; f->Blink = b;
    e->Flink = e->Blink = NULL;
    return f == b;
}
static inline PLIST_ENTRY RemoveHeadList(PLIST_ENTRY h)
{
    PLIST_ENTRY e = h->Flink;
    RemoveEntryList(e);
    return e;
}

/* ---------------------------------------------------------- kernel objects */

#define K_MAGIC_LOCK  0x4b4c4f43UL
#define K_MAGIC_EVENT 0x4b455654UL
#define K_MAGIC_TIMER 0x4b54494dUL
#define K_MAGIC_DPC   0x4b445043UL

typedef struct _KSPIN_LOCK { ULONG Magic; PVOID Owner; int Held; } KSPIN_LOCK, *PKSPIN_LOCK;
typedef struct _KEVENT { ULONG Magic; LONG Type; LONG State; } KEVENT, *PKEVENT;

struct _KDPC;
typedef VOID (*PKDEFERRED_ROUTINE)(struct _KDPC *dpc, PVOID context, PVOID a1, PVOID a2);
typedef struct _KDPC {
    ULONG Magic;
    PKDEFERRED_ROUTINE DeferredRoutine;
    PVOID DeferredContext;
    LIST_ENTRY Link;
    int Queued;
} KDPC, *PKDPC;
typedef struct _KTIMER {
    ULONG Magic;
    LONGLONG Due;                       /* virtual 100 ns ticks */
    int Set, Signaled;
    PKDPC Dpc;
    LIST_ENTRY Link;
} KTIMER, *PKTIMER;

typedef struct _KTHREAD *PKTHREAD;
typedef PKTHREAD PETHREAD;

void KeInitializeSpinLock(PKSPIN_LOCK lock);
void KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old);
void KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old);
KIRQL KeGetCurrentIrql(void);
void KeRaiseIrql(KIRQL irql, PKIRQL old);
void KeLowerIrql(KIRQL old);
PKTHREAD KeGetCurrentThread(void);

void KeInitializeEvent(PKEVENT ev, EVENT_TYPE type, BOOLEAN state);
LONG KeSetEvent(PKEVENT ev, LONG increment, BOOLEAN wait);
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout);
NTSTATUS KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval);

void KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context);
BOOLEAN KeInsertQueueDpc(PKDPC dpc, PVOID a1, PVOID a2);
BOOLEAN KeRemoveQueueDpc(PKDPC dpc);
void KeInitializeTimer(PKTIMER timer);
BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc);
BOOLEAN KeCancelTimer(PKTIMER timer);
BOOLEAN KeReadStateTimer(PKTIMER timer);

LONG InterlockedIncrement(volatile LONG *v);
LONG InterlockedDecrement(volatile LONG *v);
LONG InterlockedExchange(volatile LONG *v, LONG value);

PVOID ExAllocatePoolWithTag(POOL_TYPE type, SIZE_T bytes, ULONG tag);
void ExFreePool(PVOID p);
#define RtlZeroMemory(p, n) memset((p), 0, (n))
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))
void DbgPrint(const char *format, ...);

void RtlInitUnicodeString(PUNICODE_STRING dest, PCWSTR source);
BOOLEAN RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, BOOLEAN caseInsensitive);
void RtlFreeUnicodeString(PUNICODE_STRING s);

/* ---------------------------------------------------------- the I/O manager */

#define IRP_MJ_CREATE 0x00
#define IRP_MJ_CLOSE 0x02
#define IRP_MJ_DEVICE_CONTROL 0x0e
#define IRP_MJ_CLEANUP 0x12
#define IRP_MJ_POWER 0x16
#define IRP_MJ_SYSTEM_CONTROL 0x17
#define IRP_MJ_PNP 0x1b
#define IRP_MJ_MAXIMUM_FUNCTION 0x1b

#define IRP_MN_START_DEVICE 0x00
#define IRP_MN_QUERY_REMOVE_DEVICE 0x01
#define IRP_MN_REMOVE_DEVICE 0x02
#define IRP_MN_STOP_DEVICE 0x04
#define IRP_MN_QUERY_STOP_DEVICE 0x05
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define IRP_MN_SET_POWER 0x02

#define FILE_DEVICE_KS 0x2f
#define DO_DIRECT_IO 0x10
#define DO_DEVICE_INITIALIZING 0x80
#define DO_POWER_PAGABLE 0x2000
#define IO_NO_INCREMENT 0
#define MDL_MAPPED_TO_SYSTEM_VA 0x01
#define MDL_PAGES_LOCKED 0x02

typedef struct _IO_STATUS_BLOCK { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK;

typedef struct _MDL {
    struct _MDL *Next;
    CSHORT Size, MdlFlags;
    PVOID StartVa;                      /* the page */
    PVOID MappedSystemVa;
    ULONG ByteOffset, ByteCount;
    PVOID KMapped;                      /* what MmMapLockedPages returned (test) */
    ULONG Magic;
    int Owner;                          /* test: 1 a caller's */
} MDL, *PMDL;

struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _IRP;
struct _FILE_OBJECT;
typedef NTSTATUS (*PIO_COMPLETION_ROUTINE)(struct _DEVICE_OBJECT *device, struct _IRP *irp, PVOID context);
typedef NTSTATUS (*PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *device, struct _IRP *irp);
typedef VOID (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *driver);
typedef NTSTATUS (*PDRIVER_ADD_DEVICE)(struct _DRIVER_OBJECT *driver, struct _DEVICE_OBJECT *pdo);
typedef VOID (*PDRIVER_CANCEL)(struct _DEVICE_OBJECT *device, struct _IRP *irp);
typedef VOID (*PKSTART_ROUTINE)(PVOID context);

typedef enum { PowerSystemUnspecified = 0 } SYSTEM_POWER_STATE;
typedef enum { PowerDeviceUnspecified = 0, PowerDeviceD0 = 1, PowerDeviceD1, PowerDeviceD2, PowerDeviceD3 } DEVICE_POWER_STATE;
typedef enum { SystemPowerState, DevicePowerState } POWER_STATE_TYPE;
typedef union _POWER_STATE { SYSTEM_POWER_STATE SystemState; DEVICE_POWER_STATE DeviceState; } POWER_STATE;

#define CmResourceTypePort 1
#define CmResourceTypeInterrupt 2
#define CmResourceTypeMemory 3
#define CmResourceTypeDma 4
#define CM_RESOURCE_INTERRUPT_LATCHED 1
typedef struct _CM_PARTIAL_RESOURCE_DESCRIPTOR {
    UCHAR Type, ShareDisposition;
    USHORT Flags;
    union {
        struct { PHYSICAL_ADDRESS Start; ULONG Length; } Generic;
        struct { ULONG Level, Vector, Affinity; } Interrupt;
        struct { ULONG Channel, Port, Reserved1; } Dma;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;
typedef struct _CM_PARTIAL_RESOURCE_LIST {
    USHORT Version, Revision;
    ULONG Count;
    CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
} CM_PARTIAL_RESOURCE_LIST, *PCM_PARTIAL_RESOURCE_LIST;
typedef struct _CM_FULL_RESOURCE_DESCRIPTOR {
    INTERFACE_TYPE InterfaceType;
    ULONG BusNumber;
    CM_PARTIAL_RESOURCE_LIST PartialResourceList;
} CM_FULL_RESOURCE_DESCRIPTOR;
typedef struct _CM_RESOURCE_LIST { ULONG Count; CM_FULL_RESOURCE_DESCRIPTOR List[1]; } CM_RESOURCE_LIST, *PCM_RESOURCE_LIST;

typedef struct _FILE_OBJECT {
    PVOID FsContext;
    UNICODE_STRING FileName;
    struct _FILE_OBJECT *RelatedFileObject;
    struct _DEVICE_OBJECT *DeviceObject;
} FILE_OBJECT, *PFILE_OBJECT;

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction, Flags, Control;
    union {
        struct { ULONG OutputBufferLength, InputBufferLength, IoControlCode; PVOID Type3InputBuffer; } DeviceIoControl;
        struct { PVOID AllocatedResources; PCM_RESOURCE_LIST AllocatedResourcesTranslated; } StartDevice;
        struct { ULONG SystemContext; POWER_STATE_TYPE Type; POWER_STATE State; } Power;
    } Parameters;
    struct _DEVICE_OBJECT *DeviceObject;
    PFILE_OBJECT FileObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

#define K_IRP_STACK 6
typedef struct _IRP {
    ULONG Magic;
    IO_STATUS_BLOCK IoStatus;
    KPROCESSOR_MODE RequestorMode;
    BOOLEAN PendingReturned;
    volatile BOOLEAN Cancel;
    KIRQL CancelIrql;
    PMDL MdlAddress;
    PVOID UserBuffer;
    volatile PDRIVER_CANCEL CancelRoutine;
    struct {
        struct {
            PVOID DriverContext[4];
            LIST_ENTRY ListEntry;
            PIO_STACK_LOCATION CurrentStackLocation;
        } Overlay;
    } Tail;
    IO_STACK_LOCATION Stack[K_IRP_STACK];
    /* The test's. */
    int Completed;                      /* times it reached its originator */
    int MarkedPending;
    PKTHREAD CompletedBy;
    PMDL MdlAtCompletion;
    PVOID TestConnect;                  /* a pin create's KSPIN_CONNECT and format */
    ULONG TestConnectSize;
    int Id;
} IRP, *PIRP;

typedef struct _DEVICE_OBJECT {
    ULONG Magic;
    struct _DRIVER_OBJECT *DriverObject;
    PVOID DeviceExtension;
    ULONG Flags, DeviceType;
    struct _DEVICE_OBJECT *AttachedDevice, *AttachedTo;
    int Deleted;
    struct _DEVICE_OBJECT *NextAll;
} DEVICE_OBJECT, *PDEVICE_OBJECT;

typedef struct _DRIVER_EXTENSION { struct _DRIVER_OBJECT *DriverObject; PDRIVER_ADD_DEVICE AddDevice; } DRIVER_EXTENSION, *PDRIVER_EXTENSION;
typedef struct _DRIVER_OBJECT {
    PDRIVER_EXTENSION DriverExtension;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_UNLOAD DriverUnload;
    DRIVER_EXTENSION ExtensionStorage;
    PVOID Exts;
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef struct _IO_WORKITEM *PIO_WORKITEM;
typedef VOID (*PIO_WORKITEM_ROUTINE)(PDEVICE_OBJECT device, PVOID context);

#define IoGetCurrentIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation)
#define IoGetNextIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation + 1)
#define IoSkipCurrentIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation--)
#define IoMarkIrpPending(irp) ((irp)->MarkedPending = 1, IoGetCurrentIrpStackLocation(irp)->Control |= 1)
#define IoSetCompletionRoutine(irp, routine, context, ok, err, cancel) \
    do { PIO_STACK_LOCATION k_s = IoGetNextIrpStackLocation(irp); k_s->CompletionRoutine = (routine); k_s->Context = (context); (void)(ok); (void)(err); (void)(cancel); } while (0)
#define IoCopyCurrentIrpStackLocationToNext(irp) \
    do { PIO_STACK_LOCATION k_c = IoGetCurrentIrpStackLocation(irp), k_n = IoGetNextIrpStackLocation(irp); \
         *k_n = *k_c; k_n->CompletionRoutine = NULL; k_n->Context = NULL; k_n->Control = 0; } while (0)
#define IoCompleteRequest(irp, boost) IofCompleteRequest((irp), (CCHAR)(boost))
#define IoCallDriver(device, irp) IofCallDriver((device), (irp))
#define PoCallDriver(device, irp) IofCallDriver((device), (irp))

NTSTATUS IofCallDriver(PDEVICE_OBJECT device, PIRP irp);
void IofCompleteRequest(PIRP irp, CCHAR boost);
PDRIVER_CANCEL IoSetCancelRoutine(PIRP irp, PDRIVER_CANCEL routine);
void IoReleaseCancelSpinLock(KIRQL irql);
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key, ULONG size, PVOID *extension);
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key);
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extSize, PUNICODE_STRING name, ULONG type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
void IoDeleteDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
void IoDetachDevice(PDEVICE_OBJECT target);
NTSTATUS IoRegisterDeviceInterface(PDEVICE_OBJECT pdo, const GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link);
NTSTATUS IoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable);
void PoStartNextPowerIrp(PIRP irp);
void PoSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state);
PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT device);
void IoFreeWorkItem(PIO_WORKITEM item);
void IoQueueWorkItem(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context);
PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN chargeQuota, PIRP irp);
void IoFreeMdl(PMDL mdl);
void MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation);
void MmUnlockPages(PMDL mdl);
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
void MmUnmapLockedPages(PVOID base, PMDL mdl);
NTSTATUS PsCreateSystemThread(PHANDLE handle, ACCESS_MASK access, PVOID attributes, HANDLE process, PVOID clientId, PKSTART_ROUTINE routine, PVOID context);
NTSTATUS PsTerminateSystemThread(NTSTATUS status);
NTSTATUS ZwClose(HANDLE handle);

#include "kern.h"

#endif
