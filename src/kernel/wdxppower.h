/* Transient power requests handed to a qualified idle policy owner.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXPPOWER_H
#define WK_WDXPPOWER_H

typedef struct { ULONG Pending; BOOLEAN Armed; } WK_XP_POWER;
typedef struct {
    ULONG (*Lock)(VOID);
    VOID (*Unlock)(ULONG);
    VOID (*Schedule)(VOID);
    VOID (NTAPI *Activity)(ULONG);
    ULONG Supported;
} WK_XP_POWER_OPS;

VOID WkXpPowerRequest(WK_XP_POWER *, const WK_XP_POWER_OPS *, KIRQL, ULONG);
VOID WkXpPowerDrain(WK_XP_POWER *, const WK_XP_POWER_OPS *);
#endif
