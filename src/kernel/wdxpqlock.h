/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_QLOCK_H
#define WK_XP_QLOCK_H

#include <ntddk.h>
#include "wkddk.h"

/* Only locks used exclusively by this queue protocol may enter it.
 * The backend supplies the IRQL transitions. A uniprocessor backend
 * without CMPXCHG supplies a compare under its interrupt mask. */
typedef KSPIN_LOCK (*WK_XP_COMPARE_TAIL)(PKSPIN_LOCK, KSPIN_LOCK, KSPIN_LOCK);

typedef VOID (FASTCALL *WK_XP_QUEUE_ACQUIRE)(PKSPIN_LOCK, PKLOCK_QUEUE_HANDLE);
typedef VOID (FASTCALL *WK_XP_QUEUE_RELEASE)(PKLOCK_QUEUE_HANDLE);

void WkXpAcquireQueuedLock(PKSPIN_LOCK lock, PKLOCK_QUEUE_HANDLE handle);
void WkXpReleaseQueuedLock(PKLOCK_QUEUE_HANDLE handle, WK_XP_COMPARE_TAIL compareTail);

#endif
