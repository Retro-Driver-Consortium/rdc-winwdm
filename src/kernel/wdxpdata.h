/* XP x86 data import identities and cell sizes (record 0063, section 3.5).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WDXPDATA_H
#define WDXPDATA_H

/* The table's first ULONG is its version. Availability of the whole XP
 * table contract is tracked separately from binding a legacy table. */
static unsigned WkXpDataSize(const char *name, int (*same)(const char *, const char *))
{
    if (same(name, "KeNumberProcessors") || same(name, "KdDebuggerEnabled") ||
        same(name, "NlsMbOemCodePageTag")) return 1;
    if (same(name, "HalDispatchTable") || same(name, "MmHighestUserAddress") ||
        same(name, "MmSystemRangeStart") || same(name, "MmUserProbeAddress")) return 4;
    return 0;
}

#endif
