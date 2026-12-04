/* Host definitions for the First Edition supplement.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis_host/ntddk.h"

#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xC000000D)
#define STATUS_INVALID_DEVICE_STATE ((NTSTATUS)0xC0000184)
typedef struct { int Held; } KMUTEX;
void KeInitializeMutex(KMUTEX *mutex, ULONG level);
LONG KeReleaseMutex(KMUTEX *mutex, BOOLEAN wait);
VOID NdisQueryBuffer(PMDL buffer, PVOID *address, unsigned *length);

static inline void InitializeListHead(PLIST_ENTRY list)
{
    list->Flink = list->Blink = list;
}

static inline void InsertTailList(PLIST_ENTRY list, PLIST_ENTRY entry)
{
    entry->Flink = list;
    entry->Blink = list->Blink;
    list->Blink->Flink = entry;
    list->Blink = entry;
}

static inline void RemoveEntryList(PLIST_ENTRY entry)
{
    entry->Flink->Blink = entry->Blink;
    entry->Blink->Flink = entry->Flink;
}
