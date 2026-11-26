/* The NT base types the stream class's core reads (kernel/stream_abi.h,
 * kernel/stream_core.h), for its host test (qa/stream_test.c) on the build
 * host, where they come from no DDK. Sizes are the build host's: the test
 * reads the core's logic, not the i386 layout, which kernel/stream_layout.c
 * checks against the DDK when the image is built.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKS_TYPES_H
#define WINWDM_QA_WKS_TYPES_H
#include <stddef.h>
#include <stdint.h>

typedef void VOID;
typedef void *PVOID;
typedef unsigned char UCHAR, *PUCHAR, BOOLEAN;
typedef uint32_t ULONG;
typedef int32_t LONG, NTSTATUS;
typedef int64_t LONGLONG;
typedef uintptr_t ULONG_PTR;

#define TRUE 1
#define FALSE 0
#define WKS_STREAMAPI

#endif
