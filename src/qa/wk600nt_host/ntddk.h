/* NT types and declarations for the WDM 6.00 backend host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WK600NT_NTDDK_H
#define WINWDM_QA_WK600NT_NTDDK_H
#include "../wkw120_host/ntddk.h"

#define MAXULONG UINT32_MAX
#define HIGH_LEVEL 31
typedef KAFFINITY *PKAFFINITY;
typedef PKTHREAD PETHREAD;
typedef enum { LowImportance, MediumImportance, HighImportance } KDPC_IMPORTANCE;
typedef PVOID (*PALLOCATE_FUNCTION)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (*PFREE_FUNCTION)(PVOID);
typedef struct {
    SLIST_HEADER ListHead;
    USHORT Depth, MaximumDepth;
    ULONG TotalAllocates, AllocateMisses, TotalFrees, FreeMisses;
    POOL_TYPE Type;
    ULONG Tag, Size;
    PALLOCATE_FUNCTION Allocate;
    PFREE_FUNCTION Free;
} GENERAL_LOOKASIDE, *PGENERAL_LOOKASIDE;

enum { CmResourceTypeInterrupt, CmResourceTypeDeviceSpecific, CmResourceShareShared,
    CM_RESOURCE_INTERRUPT_LATCHED, DevicePropertyDeviceDescription };
typedef struct {
    struct {
        ULONG Count;
        CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
    } PartialResourceList;
} CM_FULL_RESOURCE_DESCRIPTOR;
typedef struct { ULONG Count; CM_FULL_RESOURCE_DESCRIPTOR List[1]; } CM_RESOURCE_LIST;

#define PsGetCurrentThread KeGetCurrentThread
#define ObReferenceObject ObfReferenceObject
#define ObDereferenceObject ObfDereferenceObject
#define KeAcquireSpinLockAtDpcLevel KefAcquireSpinLockAtDpcLevel
#define KeReleaseSpinLockFromDpcLevel KefReleaseSpinLockFromDpcLevel
#define ExInitializeSListHead(head) ((head)->Alignment = 0)

VOID KeEnterCriticalRegion(VOID);
VOID KeLeaveCriticalRegion(VOID);
KAFFINITY KeQueryActiveProcessors(VOID);
ULONG KeGetCurrentProcessorNumber(VOID);
ULONGLONG KeQueryInterruptTime(VOID);
ULONG_PTR IoGetRemainingStackSize(VOID);
NTSTATUS IoGetDeviceProperty(PDEVICE_OBJECT, ULONG, ULONG, PVOID, PULONG);
SIZE_T RtlCompareMemory(const VOID *, const VOID *, SIZE_T);
LONG InterlockedCompareExchange(volatile LONG *, LONG, LONG);
VOID KeInitializeDpc(PKDPC, PKDEFERRED_ROUTINE, PVOID);
VOID KeSetImportanceDpc(PKDPC, KDPC_IMPORTANCE);
BOOLEAN KeInsertQueueDpc(PKDPC, PVOID, PVOID);
#endif
