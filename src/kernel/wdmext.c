/* WDM 1.20 names whose code the tree already has: the bitmap routines of
 * bitmap.c and the cancel-safe queue routines of csq.c, under the names a
 * driver imports (docs/testing/wdm-120-trivial-names.md). Both backends link
 * this file: WINWDM.386's loader resolves a hosted image's imports in it,
 * and WDMHOST.SYS takes it after the system's own exports, so that a system
 * that exports a name keeps its own.
 *
 * Declared here without the DDK's types: the routines are linked as they
 * are, stdcall and of the widths the DDK gives them, and only their
 * addresses are taken. wdm_bitmap.h gives the calling convention and the
 * bitmap types that need no DDK header.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdm_bitmap.h"
#include "wdmext.h"

/* csq.c, by the names wdm_csq.h gives them. The queue, the IRP and the
 * context are pointers here; the routines read them with their own types. */
long WK_CALL WkIoCsqInitialize(void *, void *, void *, void *, void *, void *, void *);
void WK_CALL WkIoCsqInsertIrp(void *, void *, void *);
void *WK_CALL WkIoCsqRemoveIrp(void *, void *);
void *WK_CALL WkIoCsqRemoveNextIrp(void *, void *);

const WK_RTL_EXPORT WkExtExports[] = {
    { "RtlInitializeBitMap", (void *)WkRtlInitializeBitMap },
    { "RtlSetAllBits", (void *)WkRtlSetAllBits },
    { "RtlClearAllBits", (void *)WkRtlClearAllBits },
    { "RtlSetBit", (void *)WkRtlSetBit },
    { "RtlClearBit", (void *)WkRtlClearBit },
    { "RtlTestBit", (void *)WkRtlTestBit },
    { "RtlSetBits", (void *)WkRtlSetBits },
    { "RtlClearBits", (void *)WkRtlClearBits },
    { "RtlAreBitsSet", (void *)WkRtlAreBitsSet },
    { "RtlAreBitsClear", (void *)WkRtlAreBitsClear },
    { "RtlNumberOfSetBits", (void *)WkRtlNumberOfSetBits },
    { "RtlNumberOfClearBits", (void *)WkRtlNumberOfClearBits },
    { "RtlFindSetBits", (void *)WkRtlFindSetBits },
    { "RtlFindClearBits", (void *)WkRtlFindClearBits },
    { "RtlFindSetBitsAndClear", (void *)WkRtlFindSetBitsAndClear },
    { "RtlFindClearBitsAndSet", (void *)WkRtlFindClearBitsAndSet },
    { "RtlFindFirstRunClear", (void *)WkRtlFindFirstRunClear },
    { "RtlFindLongestRunClear", (void *)WkRtlFindLongestRunClear },
    { "RtlFindLastBackwardRunClear", (void *)WkRtlFindLastBackwardRunClear },
    { "RtlFindClearRuns", (void *)WkRtlFindClearRuns },
    { "RtlFindLeastSignificantBit", (void *)WkRtlFindLeastSignificantBit },
    { "IoCsqInitialize", (void *)WkIoCsqInitialize },
    { "IoCsqInsertIrp", (void *)WkIoCsqInsertIrp },
    { "IoCsqRemoveIrp", (void *)WkIoCsqRemoveIrp },
    { "IoCsqRemoveNextIrp", (void *)WkIoCsqRemoveNextIrp },
    { 0, 0 }
};
