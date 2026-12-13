/* Kernel stand-ins for the Windows 2000 stub's concurrent host tests.
 * Real pthread mutexes protect admission; waits release the mutex so another
 * processor can finish a send or event. No driver lock may span a callback.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKN51_HOST_H
#define WINWDM_QA_WKN51_HOST_H
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __cdecl
#define __cdecl
#endif
#ifndef NTAPI
#define NTAPI WK51_API
#endif
#define VOID void
#define HalGetDmaAlignmentRequirement() 1L
typedef void *PVOID, *HANDLE, **PHANDLE;
/* Provide the DDK types that wdm_csq.h uses for the kernel table. */
#define _NTDDK_
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL, *PKIRQL;
typedef unsigned short USHORT, WCHAR, *PWSTR;
typedef unsigned long ULONG, *PULONG;
typedef uint64_t ULONGLONG;
typedef long LONG, *PLONG;
typedef int32_t NTSTATUS;
typedef uintptr_t KSPIN_LOCK;
typedef uintptr_t ULONG_PTR;
typedef struct { NTSTATUS Status; ULONG_PTR Information; } IO_STATUS_BLOCK, *PIO_STATUS_BLOCK;
typedef union { int64_t QuadPart; } PHYSICAL_ADDRESS;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
#ifdef WK51_9X
struct _NDIS_REQUEST;
int __stdcall WkN51TapiContext(UNICODE_STRING, PVOID *);
int __stdcall WkN51MCmRequest(PVOID, PVOID, PVOID, struct _NDIS_REQUEST *);
int __stdcall WkN51CancelInitialize(PVOID, PUNICODE_STRING);
int __stdcall WkN51QueryBindName(PUNICODE_STRING, PVOID);
#endif
typedef struct { int Signaled, Type; pthread_mutex_t Mutex; pthread_cond_t Cond; } KEVENT;
#ifdef WK51_MDL_TRANSLATION
#include <string.h>
#define RtlCopyMemory memcpy
#define PASSIVE_LEVEL 0
#define DISPATCH_LEVEL 2
KIRQL KeGetCurrentIrql(VOID);
VOID KeRaiseIrql(KIRQL, KIRQL *);
VOID KeLowerIrql(KIRQL);
ULONG NdisMAllocateMapRegisters(PVOID, unsigned, UCHAR, ULONG, ULONG);
VOID NdisMFreeMapRegisters(PVOID);
VOID NdisMAllocateSharedMemory(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
VOID NdisMFreeSharedMemory(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
typedef char KPROCESSOR_MODE;
typedef struct _KDPC KDPC, *PKDPC;
struct _KDPC {
    VOID (*Routine)(PKDPC, PVOID, PVOID, PVOID);
    PVOID Context;
    BOOLEAN Queued;
};
VOID KeInitializeDpc(PKDPC, VOID (*)(PKDPC, PVOID, PVOID, PVOID), PVOID);
BOOLEAN KeInsertQueueDpc(PKDPC, PVOID, PVOID);
typedef struct _MDL {
    struct _MDL *Next;
    short Size, MdlFlags;
    PVOID Process, Address, StartVa;
    unsigned ByteCount, ByteOffset;
} MDL, *PMDL;
#else
typedef struct _MDL { struct _MDL *Next; unsigned ByteCount; PVOID Address; } MDL, *PMDL;
#endif
#define MmGetMdlByteCount(m) ((m)->ByteCount)
struct DEVICE_OBJECT;
struct IRP;
struct DRIVER_OBJECT;
typedef NTSTATUS (*PDRIVER_DISPATCH)(struct DEVICE_OBJECT *, struct IRP *);
typedef VOID (*PDRIVER_UNLOAD)(struct DRIVER_OBJECT *);
typedef struct DRIVER_OBJECT { PDRIVER_DISPATCH MajorFunction[28]; PDRIVER_UNLOAD DriverUnload; } DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct DEVICE_OBJECT { PDRIVER_OBJECT DriverObject; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef ULONG ACCESS_MASK, *PACCESS_MASK;
#ifdef WK51_NT_DIAG_TEST
typedef const WCHAR *PCWSTR;
typedef PVOID PSECURITY_DESCRIPTOR;
typedef struct { UCHAR Revision, Reserved; USHORT AclSize, AceCount, Reserved2; } ACL;
typedef pthread_mutex_t KMUTEX;
typedef struct { ACCESS_MASK Read; } GENERIC_MAPPING, *PGENERIC_MAPPING;
typedef struct { int SubjectSecurityContext; } ACCESS_STATE;
typedef struct { ACCESS_MASK DesiredAccess; ACCESS_STATE *AccessState; } IO_SECURITY_CONTEXT, *PIO_SECURITY_CONTEXT;
typedef struct FILE_OBJECT {
    PVOID FsContext;
    UNICODE_STRING FileName;
    struct FILE_OBJECT *RelatedFileObject;
} FILE_OBJECT, *PFILE_OBJECT;
typedef struct {
    UCHAR MinorFunction, MajorFunction;
    PFILE_OBJECT FileObject;
    union {
        struct { PIO_SECURITY_CONTEXT SecurityContext; } Create;
        struct { ULONG IoControlCode, InputBufferLength, OutputBufferLength; } DeviceIoControl;
    } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
#define C_ASSERT(test) _Static_assert((test), #test)
#define PASSIVE_LEVEL 0
#define UserMode 1
#define FILE_DEVICE_NETWORK 0x12
#define FILE_OPENED 1
#define FILE_READ_ACCESS 1
#define FILE_READ_DATA 1
#define FILE_GENERIC_READ 0x00120089UL
#define GENERIC_READ 0x80000000UL
#define METHOD_BUFFERED 0
#define CTL_CODE(type, fn, method, access) (((type) << 16) | ((access) << 14) | ((fn) << 2) | (method))
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023)
#define STATUS_DELETE_PENDING ((NTSTATUS)0xc0000056)
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xc0000184)
#define STATUS_INVALID_DEVICE_REQUEST ((NTSTATUS)0xc0000010)
#define STATUS_OBJECT_NAME_COLLISION ((NTSTATUS)0xc0000035)
KIRQL KeGetCurrentIrql(void);
ULONGLONG KeQueryInterruptTime(void);
VOID KeInitializeMutex(KMUTEX *, ULONG);
LONG KeReleaseMutex(KMUTEX *, BOOLEAN);
PGENERIC_MAPPING IoGetFileObjectGenericMapping(void);
VOID RtlMapGenericMask(PACCESS_MASK, PGENERIC_MAPPING);
BOOLEAN SeAccessCheck(PSECURITY_DESCRIPTOR, int *, BOOLEAN, ACCESS_MASK, ACCESS_MASK,
    PVOID, PGENERIC_MAPPING, int, PACCESS_MASK, NTSTATUS *);
VOID SeLockSubjectContext(int *);
VOID SeUnlockSubjectContext(int *);
#else
typedef struct { UCHAR MinorFunction; } IO_STACK_LOCATION;
#endif
#if defined(WK51_USBD) && !defined(WK51_WDF)
#include "usbd_host/usb.h"
#include "usbd_host/usbdlib.h"
#endif
#ifdef WK51_TRACE_USB
#define FASTCALL
/* Keep the x86 stack offsets when the host uses 64-bit pointers. */
#pragma pack(push, 4)
typedef struct {
    UCHAR MajorFunction;
    UCHAR MinorFunction;
    UCHAR Flags, Control;
    union {
        struct { uint32_t OutputBufferLength, InputBufferLength, IoControlCode; } DeviceIoControl;
        struct { PVOID Argument1; } Others;
    } Parameters;
} TRACE_STACK_LOCATION, *PIO_STACK_LOCATION;
#pragma pack(pop)
#define IoGetNextIrpStackLocation(i) ((i)->Next)
#define IRP_MJ_INTERNAL_DEVICE_CONTROL 0x0f
#define IOCTL_INTERNAL_USB_SUBMIT_URB 0x220003
#endif
typedef struct IRP {
    IO_STACK_LOCATION Stack;
#ifdef WK51_NT_DIAG_TEST
    IO_STATUS_BLOCK IoStatus;
    struct { PVOID SystemBuffer; } AssociatedIrp;
    int RequestorMode, Completions;
#endif
#ifdef WK51_TRACE_USB
    PIO_STACK_LOCATION Next;
#endif
} IRP, *PIRP;
#define IoGetCurrentIrpStackLocation(i) (&(i)->Stack)
#define IRP_MJ_PNP 27
#ifdef WK51_NT_DIAG_TEST
#define IRP_MJ_CREATE 0
#define IRP_MJ_CLOSE 2
#define IRP_MJ_DEVICE_CONTROL 14
#define IRP_MJ_CLEANUP 18
#define IRP_MJ_MAXIMUM_FUNCTION IRP_MJ_PNP
VOID IoCompleteRequest(PIRP, int);
#endif
typedef struct { VOID (*Routine)(PVOID); PVOID Context; } WORK_QUEUE_ITEM;
#define ExInitializeWorkItem(w, f, c) ((w)->Routine = (f), (w)->Context = (c))
VOID ExQueueWorkItem(WORK_QUEUE_ITEM *, int);
#define DelayedWorkQueue 0
#define PO_CB_AC_STATUS 1
#define IRP_MN_REMOVE_DEVICE 2
#define IRP_MN_STOP_DEVICE 4
#define IRP_MN_QUERY_REMOVE_DEVICE 1
#define IRP_MN_CANCEL_REMOVE_DEVICE 3
#define IRP_MN_SURPRISE_REMOVAL 0x17
#define IO_NO_INCREMENT 0
#define STATUS_SUCCESS 0
#define STATUS_DRIVER_UNABLE_TO_LOAD ((NTSTATUS)0xc000026c)
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034)
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xc000003a)
#define STATUS_OBJECT_PATH_SYNTAX_BAD ((NTSTATUS)0xc000003b)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000d)
#define NT_SUCCESS(status) ((status) >= 0)
#define REG_SZ 1
#define REG_DWORD 4
typedef struct {
    uint32_t TitleIndex, Type, DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION, *PKEY_VALUE_PARTIAL_INFORMATION;
typedef struct { PUNICODE_STRING Name; ULONG Attributes; HANDLE Root; } OBJECT_ATTRIBUTES, *POBJECT_ATTRIBUTES;
#define InitializeObjectAttributes(o, n, a, r, sd) ((o)->Name = (n), (o)->Attributes = (a), (o)->Root = (r))
#define KEY_READ 0x20019
#define OBJ_CASE_INSENSITIVE 0x40
#define OBJ_KERNEL_HANDLE 0x200
#define KeyValuePartialInformation 2
VOID RtlInitUnicodeString(PUNICODE_STRING, const WCHAR *);
/* Registry doubles check the SYSTEM key path and 9x fallback forms. */
NTSTATUS ZwOpenKey(HANDLE *, ULONG, OBJECT_ATTRIBUTES *);
NTSTATUS ZwQueryValueKey(HANDLE, PUNICODE_STRING, int, PVOID, ULONG, PULONG);
NTSTATUS ZwClose(HANDLE);
#ifdef WK51_ROUTE_9X
NTSTATUS Wk51TestImageEntry(const UCHAR *, PDRIVER_OBJECT, PUNICODE_STRING);
#endif
#define TRUE 1
#define FALSE 0
#define NonPagedPool 0
#define NotificationEvent 0
#define SynchronizationEvent 1
#define Executive 0
#define KernelMode 0
#define FIELD_OFFSET(t, f) offsetof(t, f)
PVOID MmGetSystemRoutineAddress(PUNICODE_STRING);
VOID KeInitializeSpinLock(KSPIN_LOCK *);
VOID KeAcquireSpinLock(KSPIN_LOCK *, KIRQL *);
VOID KeReleaseSpinLock(KSPIN_LOCK *, KIRQL);
VOID KeInitializeEvent(KEVENT *, int, BOOLEAN);
LONG KeClearEvent(KEVENT *);
LONG KeSetEvent(KEVENT *, int, BOOLEAN);
NTSTATUS KeWaitForSingleObject(PVOID, int, int, BOOLEAN, PVOID);
PVOID ExAllocatePoolWithTag(int, size_t, ULONG);
VOID ExFreePool(PVOID);
ULONG DbgPrint(const char *, ...);
#endif
