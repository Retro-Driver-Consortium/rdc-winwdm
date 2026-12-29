/* What wdmwmilib.c takes from ntddk.h, for its host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stddef.h>
#define NTAPI
#define VOID void
typedef void *PVOID;
typedef uint8_t UCHAR, *PUCHAR, BOOLEAN;
typedef char CCHAR;
typedef uint16_t USHORT, WCHAR;
typedef uint32_t ULONG, *PULONG;
typedef uintptr_t ULONG_PTR;
typedef int32_t NTSTATUS;
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS ((NTSTATUS)0)
typedef struct { uint32_t Data1; uint16_t Data2, Data3; uint8_t Data4[8]; } GUID;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING, *PUNICODE_STRING;
typedef struct _DEVICE_OBJECT { int unused; } DEVICE_OBJECT, *PDEVICE_OBJECT;
typedef struct {
    UCHAR MinorFunction;
    struct { struct { PVOID Argument1, Argument2, Argument3, Argument4; } Others; } Parameters;
} IO_STACK_LOCATION, *PIO_STACK_LOCATION;
typedef struct _IRP {
    struct { NTSTATUS Status; ULONG_PTR Information; } IoStatus;
    IO_STACK_LOCATION stack;
    int completed;
} IRP, *PIRP;
#define IoGetCurrentIrpStackLocation(irp) (&(irp)->stack)
void IoCompleteRequest(PIRP irp, CCHAR boost);
void ExFreePool(PVOID p);
