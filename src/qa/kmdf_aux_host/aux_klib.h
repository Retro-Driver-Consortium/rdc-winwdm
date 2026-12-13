/*
 * aux_klib.h - host stand-in for the WDK 7.1 header and the kernel names
 * kmdf/port/rdckmdfaux.c uses, for qa/kmdf_aux_test.c (built for both
 * pointer sizes). The AUX structures follow the WDK
 * 7.1 aux_klib.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef RDC_KMDF_AUX_HOST_H
#define RDC_KMDF_AUX_HOST_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define VOID void
#define NTAPI
#define NTSYSAPI
typedef void *PVOID;
typedef uint8_t UCHAR;
typedef uint16_t USHORT;
typedef uint32_t ULONG, *PULONG;
typedef int32_t NTSTATUS;
typedef int POOL_TYPE;
typedef struct { ULONG BugCheckCode; } KBUGCHECK_DATA, *PKBUGCHECK_DATA;

#define PagedPool 1
#define ANYSIZE_ARRAY 1
#define FIELD_OFFSET(type, field) ((ULONG)offsetof(type, field))
#define C_ASSERT(e) _Static_assert(e, #e)
#define NT_SUCCESS(status) ((NTSTATUS)(status) >= 0)
#define UNREFERENCED_PARAMETER(p) ((void)(p))
#define RtlZeroMemory(d, n) memset((d), 0, (n))
#define RtlCopyMemory(d, s, n) memcpy((d), (s), (n))

#define STATUS_SUCCESS ((NTSTATUS)0x00000000)
#define STATUS_NOT_IMPLEMENTED ((NTSTATUS)0xC0000002)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xC0000004)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023)
#define STATUS_INSUFFICIENT_RESOURCES ((NTSTATUS)0xC000009A)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BB)

PVOID ExAllocatePoolWithTag(POOL_TYPE pool, size_t bytes, ULONG tag);
VOID ExFreePoolWithTag(PVOID p, ULONG tag);

#define AUX_KLIB_MODULE_PATH_LEN 256
typedef struct _AUX_MODULE_BASIC_INFO {
    PVOID ImageBase;
} AUX_MODULE_BASIC_INFO, *PAUX_MODULE_BASIC_INFO;
typedef struct _AUX_MODULE_EXTENDED_INFO {
    AUX_MODULE_BASIC_INFO BasicInfo;
    ULONG ImageSize;
    USHORT FileNameOffset;
    UCHAR FullPathName[AUX_KLIB_MODULE_PATH_LEN];
} AUX_MODULE_EXTENDED_INFO, *PAUX_MODULE_EXTENDED_INFO;

NTSTATUS NTAPI AuxKlibInitialize(VOID);
NTSTATUS NTAPI AuxKlibQueryModuleInformation(PULONG size, ULONG elementSize, PVOID info);
NTSTATUS NTAPI AuxKlibGetBugCheckData(PKBUGCHECK_DATA data);
VOID NTAPI WdmlibProcgrpInitialize(VOID);

#endif
