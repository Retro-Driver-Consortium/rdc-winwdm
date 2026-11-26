/* Stand-in WDM declarations for the host test of kernel/portcls_resources.c
 * (qa/portcls_resources_test.c). Only the names that module uses are
 * declared, with the DDK's field names; sizes are the host's, which the logic
 * under test does not depend on. The pool, lock and semaphore routines are
 * the test's own.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_PCRES_NTDDK_H
#define WINWDM_QA_PCRES_NTDDK_H
#include <stddef.h>
#include <string.h>

#define NTAPI
#define NTKERNELAPI

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef unsigned short USHORT;
typedef unsigned int ULONG, *PULONG;
typedef int LONG, NTSTATUS;
typedef unsigned long KSPIN_LOCK, *PKSPIN_LOCK;
typedef struct { ULONG LowPart; LONG HighPart; } LARGE_INTEGER;
typedef struct { LONG Count, Limit; } KSEMAPHORE;

#define FALSE 0
#define TRUE 1
#define MAXULONG 0xffffffffU
#define FIELD_OFFSET(type, field) ((ULONG)offsetof(type, field))
#define CONTAINING_RECORD(address, type, field) ((type *)((PUCHAR)(address) - offsetof(type, field)))
#define NT_SUCCESS(status) ((NTSTATUS)(status) >= 0)
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))
#define IO_NO_INCREMENT 0

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_INTEGER_OVERFLOW ((NTSTATUS)0xC0000095)
#define STATUS_NOINTERFACE ((NTSTATUS)0x80004002)

typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef enum { Executive } KWAIT_REASON;
typedef enum { KernelMode } KPROCESSOR_MODE;

typedef UCHAR CM_RESOURCE_TYPE;
#define CmResourceTypePort 1
#define CmResourceTypeInterrupt 2
#define CmResourceTypeMemory 3
#define CmResourceTypeDeviceSpecific 5

typedef struct {
    UCHAR Type, ShareDisposition;
    USHORT Flags;
    union {
        struct { LARGE_INTEGER Start; ULONG Length; } Port;
        struct { ULONG Level, Vector, Affinity; } Interrupt;
        struct { ULONG DataSize, Reserved1, Reserved2; } DeviceSpecificData;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;
typedef struct {
    USHORT Version, Revision;
    ULONG Count;
    CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1];
} CM_PARTIAL_RESOURCE_LIST;
typedef struct {
    ULONG InterfaceType, BusNumber;
    CM_PARTIAL_RESOURCE_LIST PartialResourceList;
} CM_FULL_RESOURCE_DESCRIPTOR, *PCM_FULL_RESOURCE_DESCRIPTOR;
typedef struct {
    ULONG Count;
    CM_FULL_RESOURCE_DESCRIPTOR List[1];
} CM_RESOURCE_LIST, *PCM_RESOURCE_LIST;

PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes);
VOID ExFreePool(PVOID p);
VOID KeInitializeSpinLock(PKSPIN_LOCK lock);
VOID KeInitializeSemaphore(KSEMAPHORE *s, LONG count, LONG limit);
NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable,
                               PVOID timeout);
LONG KeReleaseSemaphore(KSEMAPHORE *s, LONG increment, LONG adjustment, BOOLEAN wait);
#endif
