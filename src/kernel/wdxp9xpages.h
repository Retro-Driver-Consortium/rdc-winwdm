/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDXP_9X_PAGES_H
#define WK_WDXP_9X_PAGES_H

#include "wkcc.h"

typedef struct WK_XP_9X_PAGES {
    unsigned long (WK_CDECL *Reserve)(unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Commit)(unsigned long, unsigned long, unsigned long,
                                    unsigned long, unsigned long);
    unsigned long (WK_CDECL *Free)(unsigned long, unsigned long);
    unsigned long (WK_CDECL *CommitPhys)(unsigned long, unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Decommit)(unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Lock)(unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *Unlock)(unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *ModifyPermissions)(unsigned long, unsigned long, unsigned long, unsigned long);
    unsigned long (WK_CDECL *SupervisorWriteProtect)(void);
    unsigned long (WK_CDECL *Allocate)(unsigned long, unsigned long, unsigned long, unsigned long,
                                      unsigned long, unsigned long, unsigned long *, unsigned long);
    /* The VMM services the running system has lost since this table was
     * published (WK_9X_SLOT_* bits, set by the VxD at each load from the
     * service table it reads). The wrappers above stay callable, so a
     * consumer of a live reservation tests this before it calls one. */
    volatile unsigned long Missing;
} WK_XP_9X_PAGES;

#define WK_9X_SLOT_QUERY     0x001UL
#define WK_9X_SLOT_ALLOCATE  0x002UL
#define WK_9X_SLOT_FREE      0x004UL
#define WK_9X_SLOT_RESERVE   0x008UL
#define WK_9X_SLOT_COMMIT    0x010UL
#define WK_9X_SLOT_COMMITPHYS 0x020UL
#define WK_9X_SLOT_DECOMMIT  0x040UL
#define WK_9X_SLOT_LOCK      0x080UL
#define WK_9X_SLOT_UNLOCK    0x100UL
#define WK_9X_SLOT_MODIFY    0x200UL
#define WK_9X_SLOTS_ALL      0x3ffUL

const WK_XP_9X_PAGES *WkW120MdlReservationServices(void);

#if defined(_NTDDK_) || defined(WINWDM_QA_WKW120_NTDDK_H)
typedef ULONG (WK_CDECL *WK_W120_COPY_PTES)(ULONG, ULONG, PULONG, ULONG);
WK_W120_COPY_PTES WkW120MdlReservationQuery(void);
ULONG WkW120MdlReservationGeneration(void);
#endif

#endif
