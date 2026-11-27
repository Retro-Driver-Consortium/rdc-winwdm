/*
 * WkHostVouch: how a hosted image learns that it runs under WDMHOST.SYS and
 * what the host vouches for (design record 0045, section 3.3). Include after
 * the DDK's wdm.h, which gives ULONG and NTAPI.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKVOUCH_H
#define WINWDM_WKVOUCH_H
#define WK_VOUCH_AFFINITY 1UL
#define WK_VOUCH_PIC 2UL      /* msi4nt's PIC-mode path (design record 0045, section 3.9) */
typedef ULONG (NTAPI *WK_HOST_VOUCH)(ULONG Service);
/* ULONG NTAPI WkHostVouch(ULONG Service); returns the version of the
 * host's word for Service, 0 when it gives none. */
#endif
