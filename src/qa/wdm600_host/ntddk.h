/* WDM types used by the host test of the portable 6.00 services.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WDM600_NTDDK_H
#define WINWDM_QA_WDM600_NTDDK_H

#include "../vmm_hio_host/ntddk.h"
#include "resource.h"

typedef struct _SINGLE_LIST_ENTRY { struct _SINGLE_LIST_ENTRY *Next; } SINGLE_LIST_ENTRY;
typedef union {
    ULONGLONG Alignment;
    struct { SINGLE_LIST_ENTRY Next; USHORT Depth, Sequence; };
} SLIST_HEADER;

typedef NTSTATUS (NTAPI *PRTL_QUERY_REGISTRY_ROUTINE)(PWSTR, ULONG, PVOID, ULONG, PVOID, PVOID);
typedef struct {
    PRTL_QUERY_REGISTRY_ROUTINE QueryRoutine;
    ULONG Flags;
    PWSTR Name;
    PVOID EntryContext;
    ULONG DefaultType;
    PVOID DefaultData;
    ULONG DefaultLength;
} RTL_QUERY_REGISTRY_TABLE, *PRTL_QUERY_REGISTRY_TABLE;

typedef ULONG_PTR KAFFINITY;
typedef LARGE_INTEGER PHYSICAL_ADDRESS;
typedef enum { NonPagedPool, PagedPool } POOL_TYPE;
typedef enum { MmNonCached, MmCached, MmWriteCombined } MEMORY_CACHING_TYPE;
typedef struct _ERESOURCE { int unused; } ERESOURCE, *PERESOURCE;
typedef struct _KINTERRUPT { int unused; } KINTERRUPT, *PKINTERRUPT;
typedef BOOLEAN (NTAPI *PKSERVICE_ROUTINE)(PKINTERRUPT, PVOID);
typedef enum { LevelSensitive, Latched } KINTERRUPT_MODE;

#define STATUS_BUFFER_OVERFLOW ((NTSTATUS)0x80000005L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xc0000023L)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004L)
#define STATUS_NOT_FOUND ((NTSTATUS)0xc0000225L)
VOID IoReleaseCancelSpinLock(KIRQL irql);

#endif
