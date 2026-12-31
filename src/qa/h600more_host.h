/* Legacy NT stand-ins for the host test of h600more.c.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_600MORE_TEST_HOST_H
#define WH_600MORE_TEST_HOST_H

#include "wkw120_host/ntddk.h"

#define KeRaiseIrql(to, old) (*(old) = KfRaiseIrql(to))
#define KeLowerIrql(to) KfLowerIrql(to)
VOID FASTCALL KfLowerIrql(KIRQL irql);

LONG WhInterlockedCompareExchange(volatile LONG *value, LONG exchange, LONG compare);
LONG WhInterlockedFetchAdd(volatile LONG *value, LONG add);
NTSTATUS WhWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER timeout);
VOID NTAPI ExRaiseStatus(NTSTATUS status);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
VOID WhFree(PVOID block);

#define ObReferenceObjectByPointer testReference
#define ObDereferenceObject testDereference
NTSTATUS testReference(PVOID object, ACCESS_MASK access, PVOID type, KPROCESSOR_MODE mode);
VOID testDereference(PVOID object);

/* ntdef.h of the DDK, x86. */
typedef struct { ULONG Length; HANDLE RootDirectory; PVOID ObjectName; ULONG Attributes; PVOID Descriptor, Quality; } TEST_ATTRIBUTES;
#define OBJECT_ATTRIBUTES TEST_ATTRIBUTES
#define POBJECT_ATTRIBUTES TEST_ATTRIBUTES *

#ifndef IO_TYPE_DEVICE
#define IO_TYPE_DEVICE 3
#endif
#ifndef IO_TYPE_DRIVER
#define IO_TYPE_DRIVER 4
#endif
#ifndef IO_TYPE_FILE
#define IO_TYPE_FILE 5
#endif
#ifndef STATUS_ALREADY_COMMITTED
#define STATUS_ALREADY_COMMITTED ((NTSTATUS)0xc0000021L)
#endif
#ifndef STATUS_INVALID_INFO_CLASS
#define STATUS_INVALID_INFO_CLASS ((NTSTATUS)0xc0000003L)
#endif
#ifndef STATUS_DEBUGGER_INACTIVE
#define STATUS_DEBUGGER_INACTIVE ((NTSTATUS)0xc0000354L)
#endif
#ifndef STATUS_INVALID_PARAMETER_2
#define STATUS_INVALID_PARAMETER_2 ((NTSTATUS)0xc00000f0L)
#endif
#ifndef STATUS_INVALID_PARAMETER_3
#define STATUS_INVALID_PARAMETER_3 ((NTSTATUS)0xc00000f1L)
#endif
#ifndef STATUS_INVALID_PARAMETER_4
#define STATUS_INVALID_PARAMETER_4 ((NTSTATUS)0xc00000f2L)
#endif
#ifndef STATUS_INVALID_PARAMETER_1
#define STATUS_INVALID_PARAMETER_1 ((NTSTATUS)0xc00000efL)
#endif

#endif
