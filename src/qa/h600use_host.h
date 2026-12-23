/* Legacy NT stand-ins for the host test of h600use.c.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_600USE_TEST_HOST_H
#define WH_600USE_TEST_HOST_H

#include "wkw120_host/ntddk.h"

#ifndef STATUS_NOT_FOUND
#define STATUS_NOT_FOUND ((NTSTATUS)0xc0000225L)
#endif

#define KeRaiseIrql(to, old) (*(old) = KfRaiseIrql(to))
#define KeLowerIrql(to) KfLowerIrql(to)
#define InitializeListHead(head) ((head)->Flink = (head)->Blink = (head))
#define InsertTailList(head, entry) do { \
    (entry)->Flink = (head); (entry)->Blink = (head)->Blink; \
    (head)->Blink->Flink = (entry); (head)->Blink = (entry); \
} while (0)
#define RemoveEntryList(entry) do { \
    (entry)->Blink->Flink = (entry)->Flink; (entry)->Flink->Blink = (entry)->Blink; \
} while (0)

/* The rest of a resource list, as the DDK's ntddk.h has it on x86. */
enum { CmResourceTypeInterrupt = 2, CmResourceTypeMemory = 3, CmResourceTypeDeviceSpecific = 5 };
enum { CmResourceShareDeviceExclusive = 1, CmResourceShareShared = 3 };
#define CM_RESOURCE_INTERRUPT_LATCHED 1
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

VOID FASTCALL KfLowerIrql(KIRQL irql);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
VOID WhFree(PVOID block);

#endif
