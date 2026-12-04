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
#define VOID void
#define HalGetDmaAlignmentRequirement() 1L
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN, *PBOOLEAN, KIRQL;
typedef unsigned short USHORT, WCHAR, *PWSTR;
typedef unsigned long ULONG, *PULONG;
typedef long LONG, *PLONG;
typedef int32_t NTSTATUS;
typedef uintptr_t KSPIN_LOCK;
typedef uintptr_t ULONG_PTR;
typedef uint64_t PHYSICAL_ADDRESS;
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct { int Signaled; pthread_mutex_t Mutex; pthread_cond_t Cond; } KEVENT;
typedef struct _MDL { struct _MDL *Next; unsigned ByteCount; PVOID Address; } MDL, *PMDL;
#define MmGetMdlByteCount(m) ((m)->ByteCount)
struct DEVICE_OBJECT;
struct IRP;
struct DRIVER_OBJECT;
typedef NTSTATUS (*PDRIVER_DISPATCH)(struct DEVICE_OBJECT *, struct IRP *);
typedef struct DRIVER_OBJECT { PDRIVER_DISPATCH MajorFunction[28]; VOID (*DriverUnload)(struct DRIVER_OBJECT *); } DRIVER_OBJECT, *PDRIVER_OBJECT;
typedef struct DEVICE_OBJECT { PDRIVER_OBJECT DriverObject; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct { UCHAR MinorFunction; } IO_STACK_LOCATION;
typedef struct IRP { IO_STACK_LOCATION Stack; } IRP, *PIRP;
#define IoGetCurrentIrpStackLocation(i) (&(i)->Stack)
#define IRP_MJ_PNP 27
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
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xc0000034)
#define NT_SUCCESS(status) ((status) >= 0)
#define REG_SZ 1
#define REG_DWORD 4
typedef struct {
    uint32_t TitleIndex, Type, DataLength;
    UCHAR Data[1];
} KEY_VALUE_PARTIAL_INFORMATION;
#define TRUE 1
#define FALSE 0
#define NonPagedPool 0
#define NotificationEvent 0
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
