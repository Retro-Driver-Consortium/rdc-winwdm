/* Host stand-ins for ndis/wkn51kern.c: the NT types it reads, with the
 * system routines recorded by qa/wkn51kern_test.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKN51KERN_HOST_H
#define WINWDM_QA_WKN51KERN_HOST_H
#include <stdint.h>

#define _NTDDK_
#define NTAPI
#define STATUS_SUCCESS 0
#define NT_SUCCESS(s) ((int32_t)(s) >= 0)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000dL)
typedef void VOID, *PVOID, *PDEVICE_OBJECT;
typedef uint32_t ULONG, *PULONG;
typedef unsigned char UCHAR, BOOLEAN, KIRQL, *PKIRQL;
typedef char CCHAR;
typedef unsigned short USHORT;
typedef long NTSTATUS;
typedef uintptr_t KSPIN_LOCK, *PKSPIN_LOCK;
typedef struct _SINGLE_LIST_ENTRY { struct _SINGLE_LIST_ENTRY *Next; } SINGLE_LIST_ENTRY, *PSINGLE_LIST_ENTRY;
typedef union { uint64_t Alignment; struct { SINGLE_LIST_ENTRY Next; USHORT Depth, Sequence; } s; } SLIST_HEADER, *PSLIST_HEADER;
/* The fields of the Windows 2000 DDK IRP that the stubs use. */
typedef struct _IRP IRP, *PIRP;
typedef void (NTAPI *PDRIVER_CANCEL)(PDEVICE_OBJECT, PIRP);
struct _IRP {
    short Type;
    USHORT Size;
    UCHAR AllocationFlags;
    CCHAR StackCount, CurrentLocation;
    struct { NTSTATUS Status; uintptr_t Information; } IoStatus;
    BOOLEAN Cancel;
    BOOLEAN PendingMarked; /* Records the IoMarkIrpPending macro. */
    KIRQL CancelIrql;
    PDRIVER_CANCEL CancelRoutine;
    struct { struct { PVOID DriverContext[4]; } Overlay; } Tail;
};
#define IoMarkIrpPending(i) ((void)((i)->PendingMarked = 1))
void IoReleaseCancelSpinLock(KIRQL);
void KeInitializeSpinLock(PKSPIN_LOCK);
void ExFreePool(void *);
PSINGLE_LIST_ENTRY ExInterlockedPopEntrySList(PSLIST_HEADER, PKSPIN_LOCK);
PSINGLE_LIST_ENTRY ExInterlockedPushEntrySList(PSLIST_HEADER, PSINGLE_LIST_ENTRY, PKSPIN_LOCK);
void IoInitializeIrp(PIRP, USHORT, CCHAR);
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xc00000bbL)
#define DISPATCH_LEVEL 2
#define FILE_OPEN 1
typedef void *HANDLE, **PHANDLE, *POBJECT_ATTRIBUTES, *PIO_STATUS_BLOCK;
typedef unsigned long ACCESS_MASK;
KIRQL KfRaiseIrql(KIRQL);
void KfLowerIrql(KIRQL);
void KeBugCheckEx(ULONG, ULONG, ULONG, ULONG, ULONG);
NTSTATUS ZwCreateFile(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK,
    PVOID, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
#endif
