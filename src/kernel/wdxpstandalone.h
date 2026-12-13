/* Portable XP forms and the interrupt lock operations shared by the NT routes.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPSTANDALONE_H
#define WK_WDXPSTANDALONE_H

#include "wkcc.h"
#include "wdxpversion.h"

static WK_XP_CONDITIONS NTAPI W120_VerSetConditionMask(WK_XP_CONDITIONS mask, ULONG type, UCHAR condition)
{
    return WkXpSetCondition(mask, type, condition);
}

static LONGLONG FASTCALL W120_ExfInterlockedCompareExchange64(volatile LONGLONG *destination,
    LONGLONG *exchange, LONGLONG *comparand)
{
    return WkCcCompareExchange64(destination, *exchange, *comparand);
}

static __inline KIRQL WkXpAcquireInterruptLock(KIRQL synchronize, PKSPIN_LOCK lock)
{
    KIRQL old = KfRaiseIrql(synchronize);
    KefAcquireSpinLockAtDpcLevel(lock);
    return old;
}

static __inline VOID WkXpReleaseInterruptLock(PKSPIN_LOCK lock, KIRQL old)
{
    KefReleaseSpinLockFromDpcLevel(lock);
    KfLowerIrql(old);
}

#endif
