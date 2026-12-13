/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2D_HOST_H
#define WH_COV2D_HOST_H

#include "wkw120_host/ntddk.h"
#undef KeAcquireSpinLock
#undef KeReleaseSpinLock

typedef ANSI_STRING STRING, *PSTRING;
typedef struct { BOOLEAN Retiring; } WH_MODULE;
typedef struct { unsigned Holds; } WH_DRIVER;
extern KSPIN_LOCK WhGlobalLock;
VOID KeAcquireSpinLock(PKSPIN_LOCK lock, PKIRQL old);
VOID KeReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old);
LONG KeResetEvent(PRKEVENT event);
PVOID WhAlloc(POOL_TYPE pool, SIZE_T bytes);
VOID WhFree(PVOID block);
BOOLEAN WhTryHoldDriverWorkLocked(PVOID routine, WH_DRIVER **owner);
VOID WhDropDriverWork(WH_DRIVER *owner);

#endif
