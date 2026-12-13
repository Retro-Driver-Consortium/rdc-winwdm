/* WKW120 object-type imports shared by the supplement and private KS.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WKW120_PRIVATE_H
#define WK_WKW120_PRIVATE_H

#include "wkcc.h"

BOOLEAN WkW120UsesNtTypeImports(void);
PVOID WkW120PrivateIo(const char *name);

typedef ULONG (WK_CDECL *WK_W120_EJECT_SERVICE)(ULONG devnode, ULONG flags);
typedef VOID (NTAPI *WK_W120_EJECT_CALLBACK)(NTSTATUS status, PVOID context);
VOID NTAPI WkW120SetDeviceEject(WK_W120_EJECT_SERVICE service);
/* Counted loader references (record 0083, section 3.3).
 * bind(init, passive, &token) returns 0 and a token, -1 if unavailable,
 * or -2 if the slot's count is zero. hold(token) succeeds only while
 * the count is positive. release(token) reports whether a loader free
 * became due. freeOwed() drains owed frees at PASSIVE_LEVEL. */
VOID NTAPI WkW120SetImageHold(PVOID bind, PVOID hold, PVOID release, PVOID freeOwed);
/* WKW120.VXD's guard for the 98-family IoDeleteDevice form (record 0083,
 * section 3.3): VOID NTAPI guard(PDRIVER_OBJECT driver). */
VOID NTAPI WkW120SetDeleteGuard(PVOID guard);
VOID NTAPI W120_IoDeleteDevice98(PDEVICE_OBJECT device);

/* ntstatus.h for Windows 7 defines this status; the older headers may not. */
#ifndef STATUS_PLUGPLAY_QUERY_VETOED
#define STATUS_PLUGPLAY_QUERY_VETOED ((NTSTATUS)0x80000028L)
#endif

/* VXDLDR puts the type pointer itself in the DATA IAT slot (record 0041,
 * section 4.2, question 502 x2/x3). The Windows 2000 slot holds a cell address. */
#define W120_TYPE_IMPORT(slot) (WkW120UsesNtTypeImports() ? *(slot) : (POBJECT_TYPE)(slot))

#if defined(WK_AVS_NATIVE) || defined(WK_AVS_NATIVE_TEST)
#define AVS_TYPE_IMPORT(slot) W120_TYPE_IMPORT(slot)
#else
#define AVS_TYPE_IMPORT(slot) (*(slot))
#endif

#endif
