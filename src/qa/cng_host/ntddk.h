/* The kernel names src/kernel/wkcng.c takes, for its host test
 * (qa/wkcng_test.c): the build host's types; the allocator is the test's.
 * Built with -fshort-wchar, so that L"" literals are 16-bit as in the DDK.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_QA_CNG_NTDDK_H
#define WK_QA_CNG_NTDDK_H
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

#define NTAPI
typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG;
typedef uintptr_t ULONG_PTR;
typedef LONG NTSTATUS;
typedef wchar_t WCHAR;

#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#define STATUS_SUCCESS ((NTSTATUS)0x00000000L)
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xC0000008L)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000DL)
#define STATUS_NO_MEMORY ((NTSTATUS)0xC0000017L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023L)
#define STATUS_DATA_ERROR ((NTSTATUS)0xC000003EL)
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)

#endif
