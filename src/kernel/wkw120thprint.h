/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_W120_THREAD_PRINT_H
#define WK_W120_THREAD_PRINT_H

#include "wkw120thread_platform.h"

#define WK_THREAD_PRINT_BYTES 64
#define WK_THREAD_PRINT_FIRST 0xC0000000UL
#define WK_THREAD_PRINT_END   0xC1000000UL

typedef enum {
    WK_THREAD_PRINT_PsCreateSystemThread,
    WK_THREAD_PRINT_PsTerminateSystemThread,
    WK_THREAD_PRINT_ObReferenceObjectByHandle,
    WK_THREAD_PRINT_ObReferenceObjectByPointer,
    WK_THREAD_PRINT_ObfReferenceObject,
    WK_THREAD_PRINT_ObfDereferenceObject,
    WK_THREAD_PRINT_ZwClose,
    WK_THREAD_PRINT_KeWaitForSingleObject,
    WK_THREAD_PRINT_KeWaitForMultipleObjects,
    WK_THREAD_PRINT_ZwWaitForSingleObject,
    WK_THREAD_PRINT_KeGetCurrentThread,
    WK_THREAD_PRINT_KeInitializeEvent,
    WK_THREAD_PRINT_KeSetEvent,
    WK_THREAD_PRINT_IoGetCurrentProcess,
    WK_THREAD_PRINT_KeGetCurrentIrql,
    WK_THREAD_PRINT_ExAllocatePoolWithTag,
    WK_THREAD_PRINT_ExFreePool,
    WK_THREAD_PRINT_COUNT
} WK_THREAD_PRINT_SLOT;

typedef int (WK_CDECL *WK_THREAD_PRINT_READ)(WK_W120_THREAD_WORD, unsigned char *);

/* True only if every entry matches. The reader receives only complete
 * windows in the static VxD arena. The optional logger consumes each line
 * during the callback. */
int WkW120CheckThreadPrint(unsigned profile,
    const WK_W120_THREAD_WORD addresses[WK_THREAD_PRINT_COUNT], WK_THREAD_PRINT_READ read,
    WK_W120_THREAD_PRINT_LOG log);
int WK_CDECL WkW120ReadThreadPrint(WK_W120_THREAD_WORD address, unsigned char *bytes);

#endif
