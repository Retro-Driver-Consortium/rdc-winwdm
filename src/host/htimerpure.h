/* Rearm decision for one generation of a legacy NT periodic timer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_HTIMERPURE_H
#define WH_HTIMERPURE_H

/* The caller holds the timer lock through the decision and native insert.
 * A zero period marks a retired generation. */
static BOOLEAN WhTimerRearmDue(LONG period, LARGE_INTEGER *due)
{
    if (!period) return FALSE;
    due->QuadPart = -(LONGLONG)period * 10000;
    return TRUE;
}

#endif
