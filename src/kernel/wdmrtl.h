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
unsigned short WkRtlDowncaseLatin1(unsigned short ch);
#include "wdxpnls.h"
int WkRtlSetXpByteCase(WK_XP_DECODE decode, WK_XP_ENCODE encode);
void *WkRtlXpUnicodeLookup(const char *name);
void *WkRtlXpApproximateLookup(const char *name, int optedIn);
void *WkRtl95UnicodeLookup(const char *name, int optedIn);
int WkRtlValidCapturedSecurity(const void *descriptor, unsigned int length);

/* Supplied by each backend. The block is one the backend's ExFreePool and
 * RtlFreeUnicodeString free; 0 when there is none. */
void *WkRtlAllocate(unsigned long bytes);
/* A pure virtual function was called: does not return on a real system. */
void WkRtlPureCall(void);

/* The descriptor validators' page check: 1 when the 4 KB linear page of the
 * page number (an address shifted right by 12) may be read. Set once by a
 * backend that can tell (WINWDM.386); without one the validators read as
 * the backend guards them. */
typedef int (*WK_RTL_DESCRIPTOR_PAGE)(unsigned long page);
void WkRtlSetDescriptorPageCheck(WK_RTL_DESCRIPTOR_PAGE check);

/* ExUuidCreate's portable core (wdmrtl.c), over the backend's clock (UTC in
 * 100 ns units since 1601, 0 when it cannot be read), its persistent clock
 * sequence (read, write: 1 on success) and its entropy sample. */
typedef struct {
    unsigned long Low[3];
    unsigned long High[3];
} WK_UUID_ENTROPY;
typedef int (*WK_UUID_READ)(unsigned long *sequence);
typedef int (*WK_UUID_WRITE)(unsigned long sequence);
typedef void (*WK_UUID_CLOCK)(unsigned long *low, unsigned long *high);
typedef void (*WK_UUID_SAMPLE)(WK_UUID_ENTROPY *entropy);
typedef struct {
    volatile long Busy;
    unsigned long LastClock[2], LastTime[2];
    unsigned long Sequence;
    unsigned char Node[6];
    int Initialized;
} WK_UUID_STATE;
long WkUuidCreate(WK_UUID_STATE *state, void *uuid, WK_UUID_CLOCK clock,
                  WK_UUID_READ read, WK_UUID_WRITE write, WK_UUID_SAMPLE sample);
#endif
