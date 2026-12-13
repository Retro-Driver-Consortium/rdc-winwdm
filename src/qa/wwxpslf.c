/* WWXPSLF: ExInterlockedFlushSList against the XP contract (record 0090,
 * section 3.2): an empty header flushed to NULL, the whole chain returned
 * in LIFO order, the depth cleared and the sequence kept, and the list
 * left empty for the system's own pop.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern PSINGLE_LIST_ENTRY (FASTCALL *_imp__ExInterlockedFlushSList)(PSLIST_HEADER);

typedef struct {
    SINGLE_LIST_ENTRY Entry;
    ULONG Value;
} ITEM;

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    SLIST_HEADER head;
    ITEM items[3];
    PSINGLE_LIST_ENTRY chain, p;
    KSPIN_LOCK lock;
    ULONG failures = 0, count = 0, i;
    USHORT sequence;
    (void)driver;
    (void)registry;
    KeInitializeSpinLock(&lock);
    ExInitializeSListHead(&head);
    if (_imp__ExInterlockedFlushSList(&head) != NULL || head.Alignment != 0) ++failures;
    for (i = 0; i < 3; ++i) {
        items[i].Value = i + 1;
        ExInterlockedPushEntrySList(&head, &items[i].Entry, &lock);
    }
    if (ExQueryDepthSList(&head) != 3) ++failures;
    sequence = head.Sequence;
    chain = _imp__ExInterlockedFlushSList(&head);
    if (ExQueryDepthSList(&head) != 0 || head.Next.Next || head.Sequence != sequence) ++failures;
    if (ExInterlockedPopEntrySList(&head, &lock) != NULL) ++failures;
    for (p = chain; p && count < 5; p = p->Next) {
        if (((ITEM *)p)->Value != 3 - count) ++failures;
        ++count;
    }
    if (count != 3) ++failures;
    if (_imp__ExInterlockedFlushSList(&head) != NULL) ++failures;
    DbgPrint("WWXPSLF: failures=%lu sequence=%u\r\n", failures, (ULONG)sequence);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
