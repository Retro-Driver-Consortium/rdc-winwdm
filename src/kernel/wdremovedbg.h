/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_REMOVE_DEBUG_H
#define WK_REMOVE_DEBUG_H

/* XP DDK ntddk.h:18087-18114. Use the checked extension even when the
 * DDK types for this build declare only the retail prefix. */
typedef struct WK_REMOVE_TRACK WK_REMOVE_TRACK;
typedef struct {
    ULONG Signature, HighWatermark;
    ULONGLONG MaxLockedTicks;
    ULONG Tag;
    LIST_ENTRY LockList;
    KSPIN_LOCK Spin;
    LONG LowMemory;
    ULONG Reserved[4];
    PVOID ReservedPointer;
    WK_REMOVE_TRACK *Blocks;
} WK_REMOVE_DEBUG;

#define WK_REMOVE_RETAIL_SIZE ((ULONG)sizeof(((PIO_REMOVE_LOCK)0)->Common))
#define WK_REMOVE_CHECKED_SIZE (WK_REMOVE_RETAIL_SIZE + (ULONG)sizeof(WK_REMOVE_DEBUG))
#define WK_REMOVE_SIGNATURE 0x434f4c52UL

void WkRemoveInitializeDebug(PIO_REMOVE_LOCK lock, ULONG size, ULONG tag, ULONG minutes, ULONG high);
void WkRemoveTrack(PIO_REMOVE_LOCK lock, ULONG size, PVOID tag, PCSTR file, ULONG line);
void WkRemoveUntrack(PIO_REMOVE_LOCK lock, ULONG size, PVOID tag);

#endif
