/* Resolve both debugger operations under the same native debugger owner.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPKD_H
#define WK_WDXPKD_H

typedef NTSTATUS (NTAPI *WK_XP_KD_CONTROL)(VOID);
typedef PVOID (*WK_XP_KD_LOOKUP)(PVOID, const char *);

typedef struct {
    WK_XP_KD_CONTROL Enable, Disable;
} WK_XP_KD_PAIR;

static VOID WkXpKdCapture(WK_XP_KD_PAIR *pair, WK_XP_KD_LOOKUP lookup, PVOID owner)
{
    pair->Enable = (WK_XP_KD_CONTROL)lookup(owner, "KdEnableDebugger");
    pair->Disable = (WK_XP_KD_CONTROL)lookup(owner, "KdDisableDebugger");
}

static NTSTATUS WkXpKdCall(const WK_XP_KD_PAIR *pair, BOOLEAN on)
{
    /* Existing hosted ABI when the system has no matching transitions. */
    if (!pair->Enable || !pair->Disable) return STATUS_SUCCESS;
    return on ? pair->Enable() : pair->Disable();
}
#endif
