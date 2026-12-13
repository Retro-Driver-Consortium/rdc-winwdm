/* XP DDK PoSetSystemState (portn_4kfm.htm), transient notifications.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKW120_TEST_HOOKS
#include <ntddk.h>
#else
#include "nt_legacy.h"
#endif
#include "wdxppower.h"

VOID WkXpPowerRequest(WK_XP_POWER *state, const WK_XP_POWER_OPS *ops, KIRQL irql, ULONG flags)
{
    ULONG old;
    BOOLEAN schedule;
    /* XP SP3 x86 RVA 0x3a67e rejects bits outside the low nibble.
     * The backend declares which transient bits its policy can consume. */
    if (irql > DISPATCH_LEVEL || (flags & ~0xfUL) || !ops->Activity) return;
    flags &= ops->Supported;
    if (!flags) return;
    old = ops->Lock();
    state->Pending |= flags;
    schedule = (BOOLEAN)!state->Armed;
    state->Armed = TRUE;
    ops->Unlock(old);
    if (schedule) ops->Schedule();
}

VOID WkXpPowerDrain(WK_XP_POWER *state, const WK_XP_POWER_OPS *ops)
{
    for (;;) {
        ULONG old = ops->Lock();
        ULONG flags = state->Pending;
        state->Pending = 0;
        if (!flags) state->Armed = FALSE;
        ops->Unlock(old);
        if (!flags) return;
        ops->Activity(flags);
    }
}
