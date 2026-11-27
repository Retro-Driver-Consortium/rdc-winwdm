/* One-shot claim for the host's early notification (design record 0048).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HSHUTDOWN_H
#define WINWDM_HSHUTDOWN_H

#include "../kernel/wkcc.h"

static int WhClaimShutdownNotice(volatile long *claimed)
{
    return WK_XCHG(claimed, 1) == 0;
}

#endif
