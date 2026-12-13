/* Stand-in WDM declarations for the host test of WKW120.SYS
 * (src/kernel/wkw120.c and the portable files it links). Only what those
 * files use is declared, with the DDK's field names; sizes are the 64-bit
 * host's, which the logic under test does not depend on.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKW120_NTDDK_H
#define WINWDM_QA_WKW120_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

/* Use the shared XP queue-handle declaration with the host pointer size. */
#define WK_XP_QUEUE_HOST_TEST 1

#ifdef WKW120_ELF_TEST
#define NTAPI __attribute__((stdcall))
#define FASTCALL __attribute__((fastcall))
#else
#define NTAPI
#define FASTCALL
#endif
#define __cdecl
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
typedef uint32_t ULONG, *PULONG, ACCESS_MASK, PFN_NUMBER, *PPFN_NUMBER;
typedef int32_t LONG, *PLONG, NTSTATUS, KPRIORITY;
typedef uint64_t ULONGLONG;
typedef int64_t LONGLONG;
typedef struct { ULONG LowPart; LONG High1Time, High2Time; } KSYSTEM_TIME;
extern volatile KSYSTEM_TIME KeTickCount;
typedef uintptr_t ULONG_PTR, SIZE_T, *PSIZE_T, KSPIN_LOCK, *PKSPIN_LOCK;
typedef PVOID HANDLE, *PHANDLE;
typedef CCHAR KPROCESSOR_MODE;
typedef enum { NotificationTimer, SynchronizationTimer } TIMER_TYPE;
typedef enum {
    ConfigurationSpaceUndefined = -1,
    Cmos,
    EisaConfiguration,
    Pos,
    CbusConfiguration,
    PCIConfiguration
} BUS_DATA_TYPE;
ULONG NTAPI HalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG length);
ULONG HalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length);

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
typedef struct _UNICODE_STRING { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef const UNICODE_STRING *PCUNICODE_STRING;
typedef enum { InterfaceTypeUndefined = -1, Internal, Isa, Eisa, MicroChannel, TurboChannel, PCIBus } INTERFACE_TYPE;
#include "../wdxpbusquery_model.h"

typedef struct { ULONG NtProductType; BOOLEAN ProductTypeIsValid; ULONG SuiteMask; } WK_TEST_SHARED_DATA;
extern WK_TEST_SHARED_DATA WkTestSharedUserData;
#define SharedUserData (&WkTestSharedUserData)
typedef struct { USHORT Length, MaximumLength; PCHAR Buffer; } ANSI_STRING, *PANSI_STRING;
typedef struct { ULONG Length; HANDLE RootDirectory; PUNICODE_STRING ObjectName; ULONG Attributes;
    PVOID SecurityDescriptor, SecurityQualityOfService; } OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
#ifdef WK_W120_THREAD_HOST
typedef struct { HANDLE UniqueProcess, UniqueThread; } CLIENT_ID, *PCLIENT_ID;
typedef struct { ULONG HandleAttributes; ACCESS_MASK GrantedAccess; }
    OBJECT_HANDLE_INFORMATION, *POBJECT_HANDLE_INFORMATION;
typedef VOID (NTAPI *PKSTART_ROUTINE)(PVOID);
#define SYNCHRONIZE 0x00100000L
#define MAXIMUM_WAIT_OBJECTS 64
#endif

#define TRUE 1
#define FALSE 0
#define PASSIVE_LEVEL 0
#define APC_LEVEL 1
#define DISPATCH_LEVEL 2

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_WAIT_0 ((NTSTATUS)0x00000000)
#define STATUS_USER_APC ((NTSTATUS)0x000000C0)
#define STATUS_ALERTED ((NTSTATUS)0x00000101)
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102)
#define STATUS_PENDING ((NTSTATUS)0x00000103)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000dL)
#define STATUS_INVALID_PARAMETER_2 ((NTSTATUS)0xc00000f0L)
#define STATUS_INVALID_PARAMETER_4 ((NTSTATUS)0xc00000f2L)
#define STATUS_INVALID_PARAMETER_6 ((NTSTATUS)0xc00000f4L)
#define STATUS_TIMER_RESUME_IGNORED ((NTSTATUS)0x40000025L)
#define STATUS_NO_MEMORY ((NTSTATUS)0xc0000017L)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xc000009aL)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xc0000010L)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022L)
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008L)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xc0000002L)
#define STATUS_UNSUCCESSFUL ((NTSTATUS)0xc0000001L)
#define STATUS_MORE_PROCESSING_REQUIRED ((NTSTATUS)0xc0000016L)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbL)
#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_OBJECT_TYPE_MISMATCH ((NTSTATUS)0xc0000024L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#define STATUS_DELETE_PENDING ((NTSTATUS)0xc0000056L)
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)

#define OBJ_KERNEL_HANDLE 0x00000200L
#define OBJ_CASE_INSENSITIVE 0x00000040L
#define OBJ_OPENIF 0x00000080L
#define EVENT_ALL_ACCESS 0x1f0003
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define RTL_REGISTRY_ABSOLUTE 0
#define REG_OPTION_NON_VOLATILE 0
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184L)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034L)
#define STATUS_NOT_FOUND ((NTSTATUS)0xc0000225L)
#define STATUS_DEVICE_BUSY ((NTSTATUS)0x80000011L)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004L)
#define STATUS_NAME_TOO_LONG ((NTSTATUS)0xc0000106L)
#define IO_NO_INCREMENT 0
#define PAGE_SIZE 4096

typedef enum { NotificationEvent, SynchronizationEvent } EVENT_TYPE;
typedef enum { Executive } KWAIT_REASON;
typedef enum { KernelMode, UserMode } MODE;
typedef enum { DelayedWorkQueue, CriticalWorkQueue } WORK_QUEUE_TYPE;
typedef enum { MmNonCached, MmCached, MmWriteCombined } MEMORY_CACHING_TYPE;
typedef enum { LowPagePriority, NormalPagePriority, HighPagePriority } MM_PAGE_PRIORITY;
typedef enum { NonPagedPool, PagedPool } POOL_TYPE;

typedef struct {
    UCHAR Type;
    UCHAR Absolute;
    UCHAR Size;
    UCHAR Inserted;
    LONG SignalState;
    LIST_ENTRY WaitListHead;
} DISPATCHER_HEADER;
typedef struct _KEVENT { DISPATCHER_HEADER Header; } KEVENT, *PKEVENT, *PRKEVENT;
typedef struct _FAST_MUTEX {
    volatile LONG Count;
    PVOID Owner;
    ULONG Contention;
    KEVENT Event;
    ULONG OldIrql;
} FAST_MUTEX, *PFAST_MUTEX;
typedef struct _SINGLE_LIST_ENTRY { struct _SINGLE_LIST_ENTRY *Next; } SINGLE_LIST_ENTRY, *PSINGLE_LIST_ENTRY, *PSLIST_ENTRY;
typedef SINGLE_LIST_ENTRY SLIST_ENTRY;
typedef union _SLIST_HEADER {
    ULONGLONG Alignment;
    struct { SINGLE_LIST_ENTRY Next; USHORT Depth; USHORT Sequence; };
} SLIST_HEADER, *PSLIST_HEADER;
typedef VOID (*PWORKER_THREAD_ROUTINE)(PVOID);
typedef struct _WORK_QUEUE_ITEM { LIST_ENTRY List; PWORKER_THREAD_ROUTINE WorkerRoutine; PVOID Parameter; }
    WORK_QUEUE_ITEM, *PWORK_QUEUE_ITEM;
typedef struct _IO_WORKITEM *PIO_WORKITEM;
struct _DEVICE_OBJECT;
struct _IRP;
struct _DRIVER_OBJECT;
struct _FILE_OBJECT;
typedef VOID (*PIO_WORKITEM_ROUTINE)(struct _DEVICE_OBJECT *, PVOID);

typedef struct _KDEVICE_QUEUE { CSHORT Type; CSHORT Size; LIST_ENTRY DeviceListHead; KSPIN_LOCK Lock; BOOLEAN Busy; }
    KDEVICE_QUEUE, *PKDEVICE_QUEUE;
typedef struct { DISPATCHER_HEADER Header; } KMUTEX, *PRKMUTEX;
typedef struct _KDEVICE_QUEUE_ENTRY { LIST_ENTRY DeviceListEntry; ULONG SortKey; BOOLEAN Inserted; }
    KDEVICE_QUEUE_ENTRY, *PKDEVICE_QUEUE_ENTRY;
typedef struct { struct { BOOLEAN Removed; LONG IoCount; KEVENT RemoveEvent; } Common; } IO_REMOVE_LOCK, *PIO_REMOVE_LOCK;

typedef struct _MDL {
    struct _MDL *Next;
    CSHORT Size;
    CSHORT MdlFlags;
    PVOID MappedSystemVa;
    PVOID StartVa;
    ULONG ByteCount;
    ULONG ByteOffset;
} MDL, *PMDL;
#define MDL_MAPPED_TO_SYSTEM_VA 0x0001
#define MDL_PAGES_LOCKED 0x0002
#define MDL_SOURCE_IS_NONPAGED_POOL 0x0004
#define MDL_PARTIAL 0x0010
#define MDL_PARTIAL_HAS_BEEN_MAPPED 0x0020
#define MDL_PARENT_MAPPED_SYSTEM_VA 0x0100
#define MDL_IO_SPACE 0x0800
#define MDL_MAPPING_CAN_FAIL 0x2000

static inline PPFN_NUMBER MmGetMdlPfnArray(PMDL mdl) { return (PPFN_NUMBER)(mdl + 1); }

typedef struct _IO_STATUS_BLOCK { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;

struct _IRP;
struct _DEVICE_OBJECT;
struct _DRIVER_OBJECT;
struct _FILE_OBJECT;

typedef NTSTATUS (NTAPI *PDRIVER_DISPATCH)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef VOID (NTAPI *PDRIVER_CANCEL)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef NTSTATUS (NTAPI *PIO_COMPLETION_ROUTINE)(struct _DEVICE_OBJECT *, struct _IRP *, PVOID);
typedef VOID (NTAPI *PDRIVER_STARTIO)(struct _DEVICE_OBJECT *, struct _IRP *);
typedef VOID (*PDRIVER_UNLOAD)(struct _DRIVER_OBJECT *);
typedef VOID (*PDEVICE_CHANGE_COMPLETE_CALLBACK)(PVOID);
typedef PVOID POBJECT_TYPE;
typedef intptr_t LONG_PTR;
typedef struct _GUID { ULONG Data1; USHORT Data2; USHORT Data3; UCHAR Data4[8]; } GUID;
typedef struct _PLUGPLAY_NOTIFICATION_HEADER { USHORT Version; USHORT Size; GUID Event; }
    PLUGPLAY_NOTIFICATION_HEADER, *PPLUGPLAY_NOTIFICATION_HEADER;

typedef struct _KINTERRUPT { UCHAR Reserved[32]; } KINTERRUPT, *PKINTERRUPT;
typedef BOOLEAN (*PKSERVICE_ROUTINE)(struct _KINTERRUPT *Interrupt, PVOID ServiceContext);
typedef enum { LevelSensitive, Latched } KINTERRUPT_MODE;
typedef ULONG_PTR KAFFINITY;

typedef struct _IO_ERROR_LOG_PACKET {
    UCHAR MajorFunctionCode;
    UCHAR RetryCount;
    USHORT DumpDataSize;
    USHORT NumberOfStrings;
    USHORT StringOffset;
    USHORT EventCategory;
    NTSTATUS ErrorCode;
    ULONG UniqueErrorValue;
    NTSTATUS FinalStatus;
    ULONG SequenceNumber;
    ULONG IoControlCode;
    LARGE_INTEGER DeviceOffset;
    ULONG DumpData[1];
} IO_ERROR_LOG_PACKET;
#define ERROR_LOG_MAXIMUM_SIZE 0x98

#define CONTAINING_RECORD(address, type, field) \
    ((type *)((char *)(address) - (uintptr_t)(&((type *)0)->field)))

#define IRP_MJ_MAXIMUM_FUNCTION 0x1b
#define IRP_MJ_SHUTDOWN 0x10
#define FILE_DEVICE_UNKNOWN 0x22
#define DO_DEVICE_INITIALIZING 0x80
#define SL_PENDING_RETURNED 0x01
#define SL_INVOKE_ON_CANCEL 0x20
#define SL_INVOKE_ON_SUCCESS 0x40
#define SL_INVOKE_ON_ERROR 0x80

typedef struct _IO_STACK_LOCATION {
    UCHAR MajorFunction;
    UCHAR MinorFunction;
    UCHAR Flags;
    UCHAR Control;
    union { struct { PVOID Argument1, Argument2, Argument3, Argument4; } Others; } Parameters;
    struct _DEVICE_OBJECT *DeviceObject;
    struct _FILE_OBJECT *FileObject;
    PIO_COMPLETION_ROUTINE CompletionRoutine;
    PVOID Context;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;

typedef struct _IRP {
    CSHORT Type;
    USHORT Size;
    PMDL MdlAddress;
    ULONG Flags;
    union { struct _IRP *MasterIrp; LONG IrpCount; PVOID SystemBuffer; } AssociatedIrp;
    LIST_ENTRY ThreadListEntry;
    IO_STATUS_BLOCK IoStatus;
    KPROCESSOR_MODE RequestorMode;
    BOOLEAN PendingReturned;
    CHAR StackCount;
    CHAR CurrentLocation;
    BOOLEAN Cancel;
    KIRQL CancelIrql;
    CCHAR ApcEnvironment;
    UCHAR AllocationFlags;
    PIO_STATUS_BLOCK UserIosb;
    PKEVENT UserEvent;
    volatile PDRIVER_CANCEL CancelRoutine;
    PVOID UserBuffer;
    union {
        struct {
            union { KDEVICE_QUEUE_ENTRY DeviceQueueEntry; PVOID DriverContext[4]; };
            PVOID Thread;
            PCHAR AuxiliaryBuffer;
            struct { LIST_ENTRY ListEntry; struct _IO_STACK_LOCATION *CurrentStackLocation; };
        } Overlay;
    } Tail;
} IRP, *PIRP;

typedef struct _LUID { ULONG LowPart; LONG HighPart; } LUID;
#define IO_TYPE_DEVICE 0x00000003
#define IO_TYPE_DRIVER 0x00000004
#define IO_TYPE_FILE 0x00000005
/* 2000 DDK ntddk.h and wdm.h controller and DMA callback types. */
typedef enum { KeepObject = 1, DeallocateObject, DeallocateObjectKeepRegisters } IO_ALLOCATION_ACTION;
typedef IO_ALLOCATION_ACTION (NTAPI *PDRIVER_CONTROL)(struct _DEVICE_OBJECT *,
    struct _IRP *, PVOID, PVOID);
typedef struct _WAIT_CONTEXT_BLOCK {
    KDEVICE_QUEUE_ENTRY WaitQueueEntry;
    PDRIVER_CONTROL DeviceRoutine;
    PVOID DeviceContext;
    ULONG NumberOfMapRegisters;
    PVOID DeviceObject, CurrentIrp;
    struct _KDPC *BufferChainingDpc;
} WAIT_CONTEXT_BLOCK, *PWAIT_CONTEXT_BLOCK;
typedef struct _CONTROLLER_OBJECT {
    CSHORT Type, Size;
    PVOID ControllerExtension;
    KDEVICE_QUEUE DeviceWaitQueue;
    ULONG Spare1;
    LARGE_INTEGER Spare2;
} CONTROLLER_OBJECT, *PCONTROLLER_OBJECT;
#define IO_TYPE_CONTROLLER 2

typedef struct _DEVICE_OBJECT {
    CSHORT Type;
    USHORT Size;
    LONG ReferenceCount;
    struct _DRIVER_OBJECT *DriverObject;
    struct _DEVICE_OBJECT *NextDevice;
    struct _DEVICE_OBJECT *AttachedDevice;
    struct _IRP *CurrentIrp;
    ULONG Flags;
    ULONG Characteristics;
    PVOID DeviceExtension;
    ULONG DeviceType;
    CCHAR StackSize;
    union { LIST_ENTRY ListEntry; WAIT_CONTEXT_BLOCK Wcb; } Queue;
    ULONG AlignmentRequirement;
    KDEVICE_QUEUE DeviceQueue;
    KEVENT DeviceLock;
    USHORT SectorSize;
    PVOID DeviceObjectExtension;
} DEVICE_OBJECT, *PDEVICE_OBJECT;

typedef struct _DRIVER_EXTENSION {
    struct _DRIVER_OBJECT *DriverObject;
    PVOID AddDevice;
    ULONG Count;
} DRIVER_EXTENSION, *PDRIVER_EXTENSION;

typedef struct _DRIVER_OBJECT {
    CSHORT Type;
    CSHORT Size;
    PDEVICE_OBJECT DeviceObject;
    ULONG Flags;
    PVOID DriverStart;
    ULONG DriverSize;
    PVOID DriverSection;
    PDRIVER_EXTENSION DriverExtension;
    UNICODE_STRING DriverName;
    PUNICODE_STRING HardwareDatabase;
    PVOID FastIoDispatch;
    PVOID DriverInit;
    PDRIVER_STARTIO DriverStartIo;
    PDRIVER_UNLOAD DriverUnload;
    PDRIVER_DISPATCH MajorFunction[IRP_MJ_MAXIMUM_FUNCTION + 1];
} DRIVER_OBJECT, *PDRIVER_OBJECT;

typedef struct _FILE_OBJECT {
    CSHORT Type;
    CSHORT Size;
    PDEVICE_OBJECT DeviceObject;
} FILE_OBJECT, *PFILE_OBJECT;

typedef struct _TARGET_DEVICE_CUSTOM_NOTIFICATION {
    USHORT Version, Size;
    GUID Event;
    PFILE_OBJECT FileObject;
    LONG NameBufferOffset;
    UCHAR CustomDataBuffer[1];
} TARGET_DEVICE_CUSTOM_NOTIFICATION, *PTARGET_DEVICE_CUSTOM_NOTIFICATION;
SIZE_T NTAPI RtlCompareMemory(const VOID *left, const VOID *right, SIZE_T bytes);

typedef struct _KEY_VALUE_BASIC_INFORMATION {
    ULONG TitleIndex;
    ULONG Type;
    ULONG NameLength;
    WCHAR Name[1];
} KEY_VALUE_BASIC_INFORMATION;

typedef struct _KEY_VALUE_PARTIAL_INFORMATION {
    ULONG TitleIndex;
    ULONG Type;
    ULONG DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION;
typedef enum { KeyValueBasicInformation, KeyValueFullInformation, KeyValuePartialInformation } KEY_VALUE_INFORMATION_CLASS;
#define REG_SZ 1
#define REG_MULTI_SZ 7
#define RTL_REGISTRY_HANDLE 1

/* The cancel-safe queue's types come from include/wdm_csq.h, as for the
 * Windows 2000 DDK, which declares none. */

static inline PIO_STACK_LOCATION IoGetCurrentIrpStackLocation(PIRP irp) { return irp->Tail.Overlay.CurrentStackLocation; }
static inline PIO_STACK_LOCATION IoGetNextIrpStackLocation(PIRP irp) { return irp->Tail.Overlay.CurrentStackLocation - 1; }
static inline VOID IoSetNextIrpStackLocation(PIRP irp) { irp->CurrentLocation--; irp->Tail.Overlay.CurrentStackLocation--; }
static inline VOID IoSkipCurrentIrpStackLocation(PIRP irp) { irp->CurrentLocation++; irp->Tail.Overlay.CurrentStackLocation++; }
static inline VOID IoCopyCurrentIrpStackLocationToNext(PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp), n = IoGetNextIrpStackLocation(irp);
    *n = *s;
    n->CompletionRoutine = NULL;
    n->Context = NULL;
    n->Control = 0;
}
static inline VOID IoSetCompletionRoutine(PIRP irp, PIO_COMPLETION_ROUTINE routine, PVOID context,
    BOOLEAN success, BOOLEAN error, BOOLEAN cancel)
{
    PIO_STACK_LOCATION n = IoGetNextIrpStackLocation(irp);
    n->CompletionRoutine = routine;
    n->Context = context;
    n->Control = 0;
    if (success) n->Control |= SL_INVOKE_ON_SUCCESS;
    if (error) n->Control |= SL_INVOKE_ON_ERROR;
    if (cancel) n->Control |= SL_INVOKE_ON_CANCEL;
}
static inline VOID IoMarkIrpPending(PIRP irp) { IoGetCurrentIrpStackLocation(irp)->Control |= SL_PENDING_RETURNED; }
static inline PDRIVER_CANCEL IoSetCancelRoutine(PIRP irp, PDRIVER_CANCEL routine)
{
    PDRIVER_CANCEL old = irp->CancelRoutine;
    irp->CancelRoutine = routine;
    return old;
}
#define DO_DEVICE_INITIALIZING 0x80
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xc000000eL)
#define IRP_ASSOCIATED_IRP 0x00000008
#define IoSizeOfIrp(n) ((USHORT)(sizeof(IRP) + (n) * sizeof(IO_STACK_LOCATION)))

static inline VOID RtlInitUnicodeString(PUNICODE_STRING s, PCWSTR source)
{
    ULONG n = 0;
    while (source && source[n]) ++n;
    s->Buffer = (PWSTR)source;
    s->Length = (USHORT)(n * sizeof(WCHAR));
    s->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
}
static inline VOID InitializeObjectAttributes(POBJECT_ATTRIBUTES a, PUNICODE_STRING n, ULONG flags,
    HANDLE root, PVOID security)
{
    a->Length = sizeof(*a);
    a->RootDirectory = root;
    a->ObjectName = n;
    a->Attributes = flags;
    a->SecurityDescriptor = security;
    a->SecurityQualityOfService = NULL;
}

/* The system names the supplement calls, defined by the test. */
extern NTSTATUS RtlAnsiStringToUnicodeString(PUNICODE_STRING, PANSI_STRING, BOOLEAN);
extern PVOID ExAllocatePool(ULONG type, SIZE_T bytes);
extern PVOID ExAllocatePoolWithTag(ULONG type, SIZE_T bytes, ULONG tag);
extern VOID ExFreePool(PVOID block);
extern VOID ObfReferenceObject(PVOID object);
extern VOID ObfDereferenceObject(PVOID object);
extern VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type);
extern VOID KeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state);
extern LONG KeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait);
extern VOID NTAPI KeInitializeMutex(PRKMUTEX mutex, ULONG level);
extern LONG NTAPI KeReleaseMutex(PRKMUTEX mutex, BOOLEAN wait);
extern NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout);
extern ULONG FASTCALL ExInterlockedAddUlong(PULONG addend, ULONG value, PKSPIN_LOCK lock);
extern PLIST_ENTRY FASTCALL ExInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock);
extern PLIST_ENTRY FASTCALL ExInterlockedInsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock);
extern PLIST_ENTRY FASTCALL ExInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock);
extern NTSTATUS FASTCALL IofCallDriver(PDEVICE_OBJECT device, PIRP irp);
extern VOID FASTCALL KefAcquireSpinLockAtDpcLevel(PKSPIN_LOCK lock);
extern VOID FASTCALL KefReleaseSpinLockFromDpcLevel(PKSPIN_LOCK lock);
extern KIRQL FASTCALL KfRaiseIrql(KIRQL irql);
extern VOID FASTCALL KfLowerIrql(KIRQL irql);
extern KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock);
extern VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL irql);
extern PKDEVICE_QUEUE_ENTRY KeRemoveByKeyDeviceQueue(PKDEVICE_QUEUE queue, ULONG key);
extern PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode);
#define KeInitializeSpinLock(lock) (*(lock) = 0)
extern ULONG DbgPrint(const char *format, ...);
extern PSLIST_ENTRY FASTCALL ExInterlockedPopEntrySList(PSLIST_HEADER head, PKSPIN_LOCK lock);
extern PSLIST_ENTRY FASTCALL ExInterlockedPushEntrySList(PSLIST_HEADER head, PSLIST_ENTRY entry, PKSPIN_LOCK lock);
extern PVOID MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest);
extern VOID MmFreeContiguousMemory(PVOID base);
extern PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID base);
extern PMDL NTAPI IoAllocateMdl(PVOID base, ULONG length, BOOLEAN secondary,
                              BOOLEAN chargeQuota, PIRP irp);
typedef enum { IoReadAccess, IoWriteAccess, IoModifyAccess } LOCK_OPERATION;
extern VOID NTAPI MmProbeAndLockPages(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION operation);
extern NTSTATUS NTAPI ZwCreateEvent(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    EVENT_TYPE type, BOOLEAN state);
extern NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID info);
extern NTSTATUS ZwClose(HANDLE handle);
extern VOID IoInitializeIrp(PIRP irp, USHORT size, CCHAR stack);
extern NTSTATUS RtlUnicodeToMultiByteN(char *out, ULONG capacity, ULONG *written, PCWSTR in, ULONG bytes);
extern NTSTATUS RtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value);
extern ULONG KeQueryTimeIncrement(void);
extern VOID ExAcquireFastMutex(PFAST_MUTEX mutex);
extern VOID ExReleaseFastMutex(PFAST_MUTEX mutex);
extern ULONGLONG KeQueryInterruptTime(VOID);
extern VOID NTAPI KeQuerySystemTime(PLARGE_INTEGER time);
extern VOID NTAPI ExRaiseStatus(NTSTATUS status);
#ifndef STATUS_INTEGER_DIVIDE_BY_ZERO
#define STATUS_INTEGER_DIVIDE_BY_ZERO ((NTSTATUS)0xC0000094L)
#endif
extern VOID KeBugCheckEx(ULONG code, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c, ULONG_PTR d);
extern NTSTATUS NTAPI KeDelayExecutionThread(KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER interval);
extern PIRP IoAllocateIrp(CCHAR stack, BOOLEAN quota);
extern VOID IoFreeIrp(PIRP irp);
#define FILE_OPEN 1
extern NTSTATUS ZwCreateFile(PHANDLE handle, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    PIO_STATUS_BLOCK iosb, PLARGE_INTEGER allocation, ULONG fileAttributes, ULONG share, ULONG disposition,
    ULONG options, PVOID ea, ULONG eaLength);
extern NTSTATUS ZwOpenKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes);
extern NTSTATUS ZwCreateKey(PHANDLE key, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
    ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition);
extern NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, KEY_VALUE_INFORMATION_CLASS class,
    PVOID info, ULONG bytes, PULONG result);
extern BOOLEAN IoIsWdmVersionAvailable(USHORT major, USHORT minor);
extern VOID IoReleaseCancelSpinLock(KIRQL irql);
extern VOID IoAcquireCancelSpinLock(PKIRQL irql);
extern KIRQL KeGetCurrentIrql(void);
extern NTSTATUS IoConnectInterrupt(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context,
    PKSPIN_LOCK lock, ULONG vector, KIRQL irql, KIRQL synchronize, KINTERRUPT_MODE mode,
    BOOLEAN share, KAFFINITY mask, BOOLEAN floating);
extern VOID IoDisconnectInterrupt(PKINTERRUPT object);
extern BOOLEAN IoCancelIrp(PIRP);
extern VOID IoDeleteDevice(PDEVICE_OBJECT device);
extern NTSTATUS IoRegisterShutdownNotification(PDEVICE_OBJECT);
extern VOID FASTCALL IofCompleteRequest(PIRP, KPRIORITY);
extern ULONGLONG KeQueryInterruptTime(VOID);
typedef enum { WaitAll, WaitAny } WAIT_TYPE;
typedef struct { PVOID Object; } KWAIT_BLOCK, *PKWAIT_BLOCK;
extern NTSTATUS KeWaitForMultipleObjects(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER, PKWAIT_BLOCK);
typedef ULONG DEVICE_TYPE;
extern NTSTATUS IoCreateDevice(PDRIVER_OBJECT driver, ULONG extension, PUNICODE_STRING name,
    DEVICE_TYPE type, ULONG characteristics, BOOLEAN exclusive, PDEVICE_OBJECT *device);
extern PVOID IoAllocateErrorLogEntry(PVOID object, UCHAR size);
extern VOID IoWriteErrorLogEntry(PVOID packet);
extern VOID MmUnlockPages(PMDL mdl);
extern VOID MmUnmapLockedPages(PVOID base, PMDL mdl);
extern VOID IoFreeMdl(PMDL mdl);

#define KeAcquireSpinLock(a, b) *(b) = KfAcquireSpinLock(a)
#define KeReleaseSpinLock(a, b) KfReleaseSpinLock(a, b)

extern POBJECT_TYPE *ExEventObjectType;

/* What kernel/wkw120opt.c's approximations take of the kit (design record
 * 0042, section 4.4), the 2000 DDK's names and values. */
#define MDL_SOURCE_IS_NONPAGED_POOL 0x0004
#define MDL_PARTIAL 0x0010
#define MDL_PARENT_MAPPED_SYSTEM_VA 0x0100
#define RTL_REGISTRY_CONTROL 2
typedef ULONG_PTR *PULONG_PTR, ERESOURCE_THREAD;
typedef struct _ERESOURCE { LONG ActiveCount; ULONG_PTR Owner; } ERESOURCE, *PERESOURCE;
typedef struct _KTHREAD *PKTHREAD;
typedef struct _KDPC { ULONG unused; } KDPC, *PKDPC;
typedef struct _KTIMER { ULONG unused; } KTIMER, *PKTIMER;
typedef VOID (NTAPI *PKDEFERRED_ROUTINE)(PKDPC, PVOID, PVOID, PVOID);
VOID KeInitializeTimer(PKTIMER timer);
VOID KeInitializeDpc(PKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context);
BOOLEAN KeSetTimer(PKTIMER timer, LARGE_INTEGER due, PKDPC dpc);
typedef NTSTATUS (NTAPI *PRTL_QUERY_REGISTRY_ROUTINE)(PWSTR name, ULONG type, PVOID data, ULONG length,
    PVOID context, PVOID entry);
typedef struct _RTL_QUERY_REGISTRY_TABLE {
    PRTL_QUERY_REGISTRY_ROUTINE QueryRoutine;
    ULONG Flags;
    PWSTR Name;
    PVOID EntryContext;
    ULONG DefaultType;
    PVOID DefaultData;
    ULONG DefaultLength;
} RTL_QUERY_REGISTRY_TABLE, *PRTL_QUERY_REGISTRY_TABLE;
extern BOOLEAN ExAcquireResourceSharedLite(PERESOURCE resource, BOOLEAN wait);
extern VOID ExReleaseResourceLite(PERESOURCE resource);
extern KIRQL KeGetCurrentIrql(void);
extern PKTHREAD KeGetCurrentThread(void);
extern NTSTATUS RtlQueryRegistryValues(ULONG relative, PCWSTR path, PRTL_QUERY_REGISTRY_TABLE table,
    PVOID context, PVOID environment);
extern ULONG DbgPrint(PCSTR format, ...);
extern VOID MmUnmapLockedPages(PVOID base, PMDL mdl);

/* WKW120.SYS's private interfaces (design record 0042, section 4.9). */
#define WK_W120_REGISTERED_DECLARED 1
typedef struct { const char *Module; const char *Name; PVOID Address; } WK_W120_REGISTERED;
/* PortCls C interface used by the factory shim (0042, section 4.12). */
typedef struct IUnknown *PUNKNOWN;
typedef struct IResourceList *PRESOURCELIST;
typedef struct IInterruptSync *PINTERRUPTSYNC;
typedef enum {
    InterruptSyncModeNormal = 1,
    InterruptSyncModeAll,
    InterruptSyncModeRepeat
} INTERRUPTSYNCMODE;
typedef NTSTATUS (NTAPI *PINTERRUPTSYNCROUTINE)(PINTERRUPTSYNC, PVOID);
typedef struct {
    NTSTATUS (NTAPI *QueryInterface)(PINTERRUPTSYNC, const void *, PVOID *);
    ULONG (NTAPI *AddRef)(PINTERRUPTSYNC);
    ULONG (NTAPI *Release)(PINTERRUPTSYNC);
    NTSTATUS (NTAPI *CallSynchronizedRoutine)(PINTERRUPTSYNC, PINTERRUPTSYNCROUTINE, PVOID);
    PVOID (NTAPI *GetKInterrupt)(PINTERRUPTSYNC);
    NTSTATUS (NTAPI *Connect)(PINTERRUPTSYNC);
    VOID (NTAPI *Disconnect)(PINTERRUPTSYNC);
    NTSTATUS (NTAPI *RegisterServiceRoutine)(PINTERRUPTSYNC, PINTERRUPTSYNCROUTINE, PVOID, BOOLEAN);
} IInterruptSyncVtbl;
struct IInterruptSync { IInterruptSyncVtbl *lpVtbl; };

extern NTSTATUS NTAPI WkW120SetPortClsFactory(PVOID factory);
extern NTSTATUS NTAPI W120_PcNewInterruptSync(PINTERRUPTSYNC *, PUNKNOWN,
    PRESOURCELIST, ULONG, INTERRUPTSYNCMODE);

extern NTSTATUS NTAPI WkW120Initialize(void);
extern VOID NTAPI WkW120SetOptions(ULONG options);
extern VOID NTAPI WkW120SetSystemLookup(PVOID routine);
extern VOID NTAPI WkW120SetRegisteredLevel(const WK_W120_REGISTERED *names, ULONG count, ULONG level);
extern VOID NTAPI WkW120Set9xFacts(ULONG minor, ULONG build, ULONG debugger);
extern VOID NTAPI WkW120SetNativeVersion(ULONG major, ULONG minor, ULONG build);
extern VOID NTAPI WkW120SetNativeWorkFamily(PVOID queue, PVOID release);

#include "../wdm600_host/resource.h"

#endif
