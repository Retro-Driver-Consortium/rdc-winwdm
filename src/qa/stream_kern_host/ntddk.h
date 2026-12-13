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
#define NTKERNELAPI
#define NTHALAPI
#define FIELD_OFFSET(type, field) offsetof(type, field)
#define FASTCALL
#define __stdcall
#define __cdecl
#define IN
#define OUT
#define OPTIONAL
#define WKS_STREAMAPI
#define PAGE_SHIFT 12
#define PAGE_SIZE 4096UL

typedef void VOID;
typedef void *PVOID;
typedef const void *PCVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef char CHAR, CCHAR, *PCHAR;
typedef int16_t SHORT, CSHORT;
typedef uint16_t USHORT, *PUSHORT;
typedef wchar_t WCHAR, *PWSTR, *PWCHAR;
typedef const wchar_t *PCWSTR;
typedef PVOID PSECURITY_DESCRIPTOR, POBJECT_TYPE, PEPROCESS;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, *PLONG, NTSTATUS, KPRIORITY;
typedef int64_t LONGLONG, *PLONGLONG;
typedef uint64_t ULONGLONG;
typedef uintptr_t ULONG_PTR, SIZE_T;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;
typedef ULONG ACCESS_MASK;

typedef union _LARGE_INTEGER {
    struct { ULONG LowPart; LONG HighPart; };
    struct { ULONG LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER, PHYSICAL_ADDRESS, *PPHYSICAL_ADDRESS;

ULONG KeQueryTimeIncrement(void);
VOID KeQuerySystemTime(PLARGE_INTEGER time);
LARGE_INTEGER RtlExtendedIntegerMultiply(LARGE_INTEGER number, LONG multiplier);

typedef struct _GUID { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
#define IsEqualGUID(a, b) (memcmp((a), (b), sizeof(GUID)) == 0)

typedef struct _UNICODE_STRING { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define FILE_READ_DATA 0x0001
#define FILE_WRITE_DATA 0x0002
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2
#define KernelMode 0
#define UserMode 1

#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xC0000018UL)
#define MAXULONG UINT32_MAX
#define STATUS_NAME_TOO_LONG ((NTSTATUS)0xC0000106L)
#define STATUS_OBJECT_NAME_INVALID ((NTSTATUS)0xC0000033L)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xC0000024L)
#define STATUS_INTEGER_OVERFLOW ((NTSTATUS)0xC0000095L)
#define STATUS_NOINTERFACE ((NTSTATUS)0xC00002B9L)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102L)
#define STATUS_PENDING ((NTSTATUS)0x00000103L)
#define STATUS_END_OF_FILE ((NTSTATUS)0xC0000011L)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xC0000001L)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002L)
#define STATUS_DATATYPE_MISALIGNMENT ((NTSTATUS)0x80000002L)
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xC0000005L)
#define STATUS_SEMAPHORE_LIMIT_EXCEEDED ((NTSTATUS)0xC0000047L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xC000000EL)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xC0000010L)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xC0000016L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xC0000035L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009AL)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3L)
#define STATUS_DEVICE_NOT_CONNECTED ((NTSTATUS)0xC000009DL)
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
typedef enum { Executive, Suspended = 5 } KWAIT_REASON;
typedef enum { IoReadAccess, IoWriteAccess, IoModifyAccess } LOCK_OPERATION;
typedef enum { DelayedWorkQueue, CriticalWorkQueue, HyperCriticalWorkQueue, MaximumWorkQueue } WORK_QUEUE_TYPE;
typedef enum { Internal = 0, Isa = 1, PCIBus = 5 } INTERFACE_TYPE;
typedef enum { LevelSensitive, Latched } KINTERRUPT_MODE;

struct _KSPIN_LOCK;
typedef struct _KINTERRUPT *PKINTERRUPT;
typedef BOOLEAN (*PKSERVICE_ROUTINE)(PKINTERRUPT, PVOID);
typedef BOOLEAN (*PKSYNCHRONIZE_ROUTINE)(PVOID);
NTSTATUS IoConnectInterrupt(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID, struct _KSPIN_LOCK *, ULONG,
                            KIRQL, KIRQL, KINTERRUPT_MODE, BOOLEAN, ULONG, BOOLEAN);
BOOLEAN KeSynchronizeExecution(PKINTERRUPT, PKSYNCHRONIZE_ROUTINE, PVOID);
VOID IoDisconnectInterrupt(PKINTERRUPT);
PVOID MmAllocateContiguousMemory(SIZE_T, PHYSICAL_ADDRESS);
VOID MmFreeContiguousMemory(PVOID);
PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID);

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

#define K_MAGIC_MUTEX 0x4b4d5458UL
#define K_MAGIC_LOCK  0x4b4c4f43UL
#define K_MAGIC_EVENT 0x4b455654UL
#define K_MAGIC_TIMER 0x4b54494dUL
#define K_MAGIC_DPC   0x4b445043UL

typedef struct _KSPIN_LOCK { ULONG Magic; PVOID Owner; int Held; } KSPIN_LOCK, *PKSPIN_LOCK;
typedef struct _KMUTEX {
    ULONG Magic;
    LONG Type;
    LONG State;
    PVOID Owner;
    ULONG Depth, Level;
} KMUTEX, *PKMUTEX;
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
#define ExAllocatePool(type, bytes) ExAllocatePoolWithTag(type, bytes, 0)
void ExFreePool(PVOID p);
#define RtlZeroMemory(p, n) memset((p), 0, (n))
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))
void DbgPrint(const char *format, ...);

/* The two fields consumed by the hosted shared-page probe. */
typedef struct { ULONG NtMajorVersion, NtMinorVersion; } KUSER_SHARED_DATA;
extern const KUSER_SHARED_DATA *SharedUserData;
BOOLEAN PsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd);

void RtlInitUnicodeString(PUNICODE_STRING dest, PCWSTR source);
BOOLEAN RtlEqualUnicodeString(const UNICODE_STRING *a, const UNICODE_STRING *b, BOOLEAN caseInsensitive);
void RtlFreeUnicodeString(PUNICODE_STRING s);

/* ---------------------------------------------------------- the I/O manager */

#define IRP_MJ_CREATE 0x00
#define IRP_MJ_READ 0x03
#define IRP_MJ_WRITE 0x04
#define IRP_MJ_CLOSE 0x02
#define IRP_MJ_DEVICE_CONTROL 0x0e
#define IRP_MJ_CLEANUP 0x12
#define IRP_MJ_POWER 0x16
#define IRP_MJ_SYSTEM_CONTROL 0x17
#define IRP_MJ_PNP 0x1b
#define IRP_MJ_MAXIMUM_FUNCTION 0x1b

#define IRP_MN_START_DEVICE 0x00
#define IRP_MN_QUERY_REMOVE_DEVICE 0x01
#define IRP_MN_QUERY_INTERFACE 0x08
#define IRP_MN_REMOVE_DEVICE 0x02
#define IRP_MN_STOP_DEVICE 0x04
#define IRP_MN_QUERY_STOP_DEVICE 0x05
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define IRP_MN_SET_POWER 0x02
#define IRP_MN_QUERY_POWER 0x03

#define FILE_DEVICE_KS 0x2f
#define DO_BUFFERED_IO 0x4
#define DO_DIRECT_IO 0x10
#define DO_DEVICE_INITIALIZING 0x80
#define DO_POWER_PAGABLE 0x2000
#define IO_NO_INCREMENT 0
#define MDL_MAPPED_TO_SYSTEM_VA 0x01
#define MDL_PAGES_LOCKED 0x02

typedef struct _IO_STATUS_BLOCK { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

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

typedef enum { PowerSystemUnspecified = 0, PowerSystemWorking, PowerSystemSleeping1 } SYSTEM_POWER_STATE;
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

#define CmResourceShareShared 3
#define DEVICE_DESCRIPTION_VERSION 0
#define MmGetMdlVirtualAddress(mdl) ((PVOID)((PUCHAR)(mdl)->StartVa + (mdl)->ByteOffset))

typedef struct _DEVICE_DESCRIPTION {
    ULONG Version;
    BOOLEAN Master, ScatterGather, Dma32BitAddresses;
    INTERFACE_TYPE InterfaceType;
    ULONG BusNumber, DmaChannel, MaximumLength;
} DEVICE_DESCRIPTION;

typedef struct _SCATTER_GATHER_ELEMENT {
    PHYSICAL_ADDRESS Address;
    ULONG Length;
    ULONG_PTR Reserved;
} SCATTER_GATHER_ELEMENT;
typedef struct _SCATTER_GATHER_LIST {
    ULONG NumberOfElements;
    SCATTER_GATHER_ELEMENT Elements[1];
} SCATTER_GATHER_LIST, *PSCATTER_GATHER_LIST;

struct _DMA_ADAPTER;
typedef struct _DMA_ADAPTER *PDMA_ADAPTER;
typedef VOID (*PDRIVER_LIST_CONTROL)(struct _DEVICE_OBJECT *, struct _IRP *, PSCATTER_GATHER_LIST, PVOID);
typedef struct _DMA_OPERATIONS {
    VOID (*PutDmaAdapter)(PDMA_ADAPTER);
    PVOID (*AllocateCommonBuffer)(PDMA_ADAPTER, ULONG, PPHYSICAL_ADDRESS, BOOLEAN);
    VOID (*FreeCommonBuffer)(PDMA_ADAPTER, ULONG, PHYSICAL_ADDRESS, PVOID, BOOLEAN);
    NTSTATUS (*GetScatterGatherList)(PDMA_ADAPTER, struct _DEVICE_OBJECT *, PMDL, PVOID, ULONG,
                                    PDRIVER_LIST_CONTROL, PVOID, BOOLEAN);
    VOID (*PutScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, BOOLEAN);
} DMA_OPERATIONS;
typedef struct _DMA_ADAPTER { const DMA_OPERATIONS *DmaOperations; } DMA_ADAPTER;
PDMA_ADAPTER IoGetDmaAdapter(struct _DEVICE_OBJECT *, DEVICE_DESCRIPTION *, PULONG);

typedef ULONG FILE_INFORMATION_CLASS;
#define FileBasicInformation 4
#define FileStandardInformation 5
typedef ULONG POWER_ACTION;
typedef PVOID PDEVICE_CAPABILITIES;
typedef struct _FILE_OBJECT {
    PVOID FsContext, FsContext2, PrivateCacheMap;
    KEVENT Event;
    NTSTATUS FinalStatus;
    ULONG Flags, References;
    LARGE_INTEGER CurrentByteOffset;
    UNICODE_STRING FileName;
    struct _FILE_OBJECT *RelatedFileObject;
    struct _DEVICE_OBJECT *DeviceObject;
} FILE_OBJECT, *PFILE_OBJECT;

typedef struct _IO_SECURITY_CONTEXT {
    PVOID SecurityQos, AccessState;
    ACCESS_MASK DesiredAccess;
    ULONG FullCreateOptions;
} IO_SECURITY_CONTEXT, *PIO_SECURITY_CONTEXT;

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction, MinorFunction, Flags, Control;
    union {
        struct { PIO_SECURITY_CONTEXT SecurityContext; ULONG Options; USHORT FileAttributes, ShareAccess; ULONG EaLength; } Create;
        struct { ULONG OutputBufferLength, InputBufferLength, IoControlCode; PVOID Type3InputBuffer; } DeviceIoControl;
        struct { PVOID Argument1; } Others;
        struct { const GUID *InterfaceType; USHORT Size, Version; PVOID Interface, InterfaceSpecificData; } QueryInterface;
        struct { PVOID AllocatedResources; PCM_RESOURCE_LIST AllocatedResourcesTranslated; } StartDevice;
        struct { ULONG SystemContext; POWER_STATE_TYPE Type; POWER_STATE State; POWER_ACTION ShutdownType; } Power;
        struct { ULONG Length; FILE_INFORMATION_CLASS FileInformationClass; } QueryFile;
        struct { ULONG Length, Key; LARGE_INTEGER ByteOffset; } Read, Write;
    } Parameters;
    struct _DEVICE_OBJECT *DeviceObject;
    PFILE_OBJECT FileObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

#define K_IRP_STACK 6
typedef struct _IRP {
    ULONG Magic, Flags;
    CCHAR CurrentLocation, StackCount;
    IO_STATUS_BLOCK IoStatus;
    union { PVOID SystemBuffer; } AssociatedIrp;
    union { struct { PVOID UserApcContext; } AsynchronousParameters; } Overlay;
    PKEVENT UserEvent;
    PIO_STATUS_BLOCK UserIosb;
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
            PKTHREAD Thread;
            PFILE_OBJECT OriginalFileObject;
            PIO_STACK_LOCATION CurrentStackLocation;
        } Overlay;
    } Tail;
    IO_STACK_LOCATION Stack[K_IRP_STACK];
    /* The test's. */
    BOOLEAN BuiltRequest;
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
    USHORT Size;
    ULONG Characteristics;
    struct _DRIVER_OBJECT *DriverObject;
    PVOID DeviceExtension;
    ULONG Flags, DeviceType, References;
    CCHAR StackSize;
    struct _DEVICE_OBJECT *AttachedDevice, *AttachedTo;
    int Deleted;
    struct _DEVICE_OBJECT *NextAll;
} DEVICE_OBJECT, *PDEVICE_OBJECT;

typedef struct _DRIVER_EXTENSION { struct _DRIVER_OBJECT *DriverObject; PDRIVER_ADD_DEVICE AddDevice; } DRIVER_EXTENSION, *PDRIVER_EXTENSION;
typedef struct { LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime; ULONG FileAttributes; } FILE_BASIC_INFORMATION, *PFILE_BASIC_INFORMATION;
typedef struct { LARGE_INTEGER AllocationSize, EndOfFile; ULONG NumberOfLinks; BOOLEAN DeletePending, Directory; } FILE_STANDARD_INFORMATION, *PFILE_STANDARD_INFORMATION;
typedef BOOLEAN (NTAPI *PFAST_IO_QUERY_BASIC_INFO)(PFILE_OBJECT, BOOLEAN, FILE_BASIC_INFORMATION *, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
typedef BOOLEAN (NTAPI *PFAST_IO_QUERY_STANDARD_INFO)(PFILE_OBJECT, BOOLEAN, FILE_STANDARD_INFORMATION *, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
typedef struct _FAST_IO_DISPATCH {
    ULONG SizeOfFastIoDispatch;
    BOOLEAN (NTAPI *FastIoCheckIfPossible)(PFILE_OBJECT, PLARGE_INTEGER, ULONG, BOOLEAN,
                                          ULONG, BOOLEAN, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
    BOOLEAN (NTAPI *FastIoRead)(PFILE_OBJECT, PLARGE_INTEGER, ULONG, BOOLEAN,
                               ULONG, PVOID, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
    BOOLEAN (NTAPI *FastIoWrite)(PFILE_OBJECT, PLARGE_INTEGER, ULONG, BOOLEAN,
                                ULONG, PVOID, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
    PFAST_IO_QUERY_BASIC_INFO FastIoQueryBasicInfo;
    PFAST_IO_QUERY_STANDARD_INFO FastIoQueryStandardInfo;
    BOOLEAN (NTAPI *FastIoDeviceControl)(PFILE_OBJECT, BOOLEAN, PVOID, ULONG, PVOID, ULONG,
                                        ULONG, PIO_STATUS_BLOCK, PDEVICE_OBJECT);
} FAST_IO_DISPATCH, *PFAST_IO_DISPATCH;

typedef struct _DRIVER_OBJECT {
    PDRIVER_EXTENSION DriverExtension;
    PFAST_IO_DISPATCH FastIoDispatch;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_UNLOAD DriverUnload;
    DRIVER_EXTENSION ExtensionStorage;
    PVOID Exts;
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef struct _WORK_QUEUE_ITEM {
    LIST_ENTRY Link;
    VOID (*WorkerRoutine)(PVOID);
    PVOID Parameter;
} WORK_QUEUE_ITEM, *PWORK_QUEUE_ITEM;
#define ExInitializeWorkItem(item, routine, context) \
    do { (item)->Link.Flink = NULL; (item)->WorkerRoutine = (routine); (item)->Parameter = (context); } while (0)
typedef struct _IO_WORKITEM *PIO_WORKITEM;
typedef VOID (*PIO_WORKITEM_ROUTINE)(PDEVICE_OBJECT device, PVOID context);

#define IoGetCurrentIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation)
#define IoGetNextIrpStackLocation(irp) ((irp)->Tail.Overlay.CurrentStackLocation + 1)
#define IoSkipCurrentIrpStackLocation(irp) ((void)(++(irp)->CurrentLocation), (void)((irp)->Tail.Overlay.CurrentStackLocation--))
#define IoSetNextIrpStackLocation(irp) ((void)(--(irp)->CurrentLocation), (void)((irp)->Tail.Overlay.CurrentStackLocation++))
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
void IoAcquireCancelSpinLock(PKIRQL irql);
void IoReleaseCancelSpinLock(KIRQL irql);
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key, ULONG size, PVOID *extension);
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT driver, PVOID key);
NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extSize, PUNICODE_STRING name, ULONG type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
void IoDeleteDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT IoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
void IoDetachDevice(PDEVICE_OBJECT target);
NTSTATUS IoRegisterDeviceInterface(PDEVICE_OBJECT pdo, const GUID *category, PUNICODE_STRING reference, PUNICODE_STRING link);
NTSTATUS IoGetDeviceInterfaces(const GUID *category, PDEVICE_OBJECT pdo, ULONG flags, PWSTR *links);
NTSTATUS IoSetDeviceInterfaceState(PUNICODE_STRING link, BOOLEAN enable);
void PoStartNextPowerIrp(PIRP irp);
void PoSetPowerState(PDEVICE_OBJECT device, POWER_STATE_TYPE type, POWER_STATE state);
PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT device);
void IoFreeWorkItem(PIO_WORKITEM item);
void IoQueueWorkItem(PIO_WORKITEM item, PIO_WORKITEM_ROUTINE routine, WORK_QUEUE_TYPE type, PVOID context);
PMDL IoAllocateMdl(PVOID va, ULONG length, BOOLEAN secondary, BOOLEAN chargeQuota, PIRP irp);
void IoFreeMdl(PMDL mdl);
extern POBJECT_TYPE *IoFileObjectType, *ExEventObjectType, *ExSemaphoreObjectType;
#define FILE_DEVICE_KS 0x2f
#define EVENT_MODIFY_STATE 2
#define SEMAPHORE_MODIFY_STATE 2
#define IRP_SYNCHRONOUS_API 0x00000004
#define FO_SYNCHRONOUS_IO 2
#define KEY_SET_VALUE 2
#define REG_BINARY 3
#define IRP_MJ_QUERY_INFORMATION 5
#define IRP_MJ_INTERNAL_DEVICE_CONTROL 15
#define IRP_MN_CANCEL_STOP_DEVICE 6
#define IRP_MN_CANCEL_REMOVE_DEVICE 3
#define OBJ_CASE_INSENSITIVE 0x40
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_OPEN 1
typedef struct { HANDLE RootDirectory; PUNICODE_STRING ObjectName; } OBJECT_ATTRIBUTES;
#define InitializeObjectAttributes(a,n,f,r,s) \
    do { (a)->RootDirectory = (r); (a)->ObjectName = (n); (void)(f); (void)(s); } while (0)
#define PsGetCurrentThread() KeGetCurrentThread()
#define RtlCompareMemory(a,b,n) ((SIZE_T)(memcmp((a), (b), (n)) == 0 ? (n) : 0))
NTSTATUS ObReferenceObjectByHandle(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *, PVOID);
VOID ObReferenceObject(PVOID);
KPROCESSOR_MODE ExGetPreviousMode(VOID);
NTSTATUS ObReferenceObjectByPointer(PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE);
LONG ObDereferenceObject(PVOID);
#define KEY_QUERY_VALUE 1
#define REG_SZ 1
typedef enum { KeyValuePartialInformation = 2 } KEY_VALUE_INFORMATION_CLASS;
typedef struct { ULONG TitleIndex, Type, DataLength; UCHAR Data[1]; } KEY_VALUE_PARTIAL_INFORMATION;
NTSTATUS ZwOpenKey(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES *);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, KEY_VALUE_INFORMATION_CLASS, PVOID, ULONG, PULONG);

NTSTATUS ZwCreateFile(PHANDLE, ACCESS_MASK, OBJECT_ATTRIBUTES *, PIO_STATUS_BLOCK, PVOID, ULONG,
                      ULONG, ULONG, ULONG, PVOID, ULONG);
NTSTATUS IoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING, ACCESS_MASK, PHANDLE);
NTSTATUS ZwSetValueKey(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
PIRP IoAllocateIrp(CCHAR, BOOLEAN);
VOID IoFreeIrp(PIRP);
BOOLEAN IoCancelIrp(PIRP);
PDEVICE_OBJECT IoGetRelatedDeviceObject(PFILE_OBJECT);
PIRP IoBuildSynchronousFsdRequest(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PLARGE_INTEGER,
                                  PKEVENT, PIO_STATUS_BLOCK);
PIRP IoBuildDeviceIoControlRequest(ULONG, PDEVICE_OBJECT, PVOID, ULONG, PVOID, ULONG,
                                    BOOLEAN, PKEVENT, PIO_STATUS_BLOCK);
VOID KeInitializeMutex(PKMUTEX, ULONG);
LONG KeReleaseMutex(PKMUTEX, BOOLEAN);
LONG KeReleaseSemaphore(PVOID, KPRIORITY, LONG, BOOLEAN);
VOID KeClearEvent(PKEVENT);
LONG KeResetEvent(PKEVENT);
VOID ExQueueWorkItem(PWORK_QUEUE_ITEM, WORK_QUEUE_TYPE);
void MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation);
void MmUnlockPages(PMDL mdl);
typedef enum { MmNonCached, MmCached, MmWriteCombined } MEMORY_CACHING_TYPE;
#define NormalPagePriority 16
PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
PVOID MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE cache,
                                  PVOID address, ULONG bugCheck, ULONG priority);
void MmUnmapLockedPages(PVOID base, PMDL mdl);
NTSTATUS PsCreateSystemThread(PHANDLE handle, ACCESS_MASK access, PVOID attributes, HANDLE process, PVOID clientId, PKSTART_ROUTINE routine, PVOID context);
NTSTATUS PsTerminateSystemThread(NTSTATUS status);
NTSTATUS ZwClose(HANDLE handle);

#include "kern.h"

#endif
