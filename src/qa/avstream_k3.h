/* Guest probe for the KS rebind (qa/avstream_k3.c), linked into the
 * WKKSK3 build of the synthetic AVStream source (qa/avstream_mini.c with
 * WK_KS_K3). DriverEntry calls WkK3Entry before KsInitializeDriver.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_K3_H
#define AVSTREAM_K3_H

VOID WkK3Entry(VOID);
PVOID WkK3References(ULONG which);

#endif
