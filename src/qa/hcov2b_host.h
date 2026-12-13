/* Windows x86 descriptor layouts for the WDM 6.00 resource tests.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2B_TEST_HOST_H
#define WH_COV2B_TEST_HOST_H

#include "wkw120_host/ntddk.h"

#define FIELD_OFFSET(type, member) offsetof(type, member)
#define STATUS_SOME_NOT_MAPPED ((NTSTATUS)0x107L)
#define STATUS_INVALID_PARAMETER_5 ((NTSTATUS)0xc00000f3L)

typedef ULONGLONG *PULONGLONG;

enum {
    CmResourceTypePort = 1,
    CmResourceTypeInterrupt = 2,
    CmResourceTypeMemory = 3,
    CmResourceTypeMemoryLarge = 7
};

/* qa/wdm600_host/resource.h, through wkw120_host/ntddk.h, already gives
 * the same x86 layouts. */
#ifndef WINWDM_QA_WDM600_RESOURCE_H
typedef struct {
    UCHAR Type;
    UCHAR ShareDisposition;
    USHORT Flags;
    union {
        struct {
            PHYSICAL_ADDRESS Start;
            ULONG Length;
        } Memory;
    } u;
} CM_PARTIAL_RESOURCE_DESCRIPTOR, *PCM_PARTIAL_RESOURCE_DESCRIPTOR;

typedef struct {
    UCHAR Option;
    UCHAR Type;
    UCHAR ShareDisposition;
    UCHAR Spare1;
    USHORT Flags;
    USHORT Spare2;
    union {
        struct {
            ULONG Length;
            ULONG Alignment;
            PHYSICAL_ADDRESS MinimumAddress;
            PHYSICAL_ADDRESS MaximumAddress;
        } Memory;
    } u;
} IO_RESOURCE_DESCRIPTOR, *PIO_RESOURCE_DESCRIPTOR;
#endif

#endif
