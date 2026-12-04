/* The portable WDM run-time routines (design record 0005, section 3.2): the
 * string, character, number, time, GUID and interlocked routines a WDM
 * driver may import that need nothing of the system they run on. Both
 * backends link wdmrtl.c: WINWDM.386's loader for a hosted image's imports,
 * WDMHOST.SYS for the names the running kernel does not export.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMRTL_H
#define WINWDM_WDMRTL_H

typedef struct {
    const char *Name;
    void *Address;
} WK_RTL_EXPORT;

/* Ends with { 0, 0 }. The layout is the one of WK_EXPORT and WH_EXPORT. */
extern const WK_RTL_EXPORT WkRtlExports[];
void *WkRtlXpApproximateLookup(const char *name, int optedIn);

/* Supplied by each backend. The block is one the backend's ExFreePool and
 * RtlFreeUnicodeString free; 0 when there is none. */
void *WkRtlAllocate(unsigned long bytes);
/* A pure virtual function was called: does not return on a real system. */
void WkRtlPureCall(void);
#endif
