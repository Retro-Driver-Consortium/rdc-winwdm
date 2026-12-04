/* The kernel names src/kernel/usbd_legacy.c takes, for its host test
 * (qa/usbd_legacy_test.c): the build host's types and allocator.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_QA_USBD_NTDDK_H
#define WK_QA_USBD_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NTAPI
typedef void VOID;
typedef void *PVOID;
typedef char CHAR;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef uint16_t USHORT, *PUSHORT;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR;
typedef enum { NonPagedPool } POOL_TYPE;
#define TRUE 1
#define FALSE 0
#define FIELD_OFFSET(type, field) ((LONG)offsetof(type, field))
#define RtlZeroMemory(p, n) memset((p), 0, (n))
PVOID ExAllocatePool(POOL_TYPE pool, size_t bytes);
VOID ExFreePool(PVOID block);
#endif
