/* The security descriptor cache of WDM 1.20 (design record 0040, section
 * 3.8): ObLogSecurityDescriptor, ObReferenceSecurityDescriptor and
 * ObDereferenceSecurityDescriptor, portable, for both backends. No kit read
 * declares the three (the XP DDK, WDK 7.1, the Windows 2000 DDK, the WDK 8.1
 * and 10 headers); they are exports of the level's wdm.lib, supplied as
 * ReactOS 0.4.16's ntoskrnl.spec and use describe them (question 435):
 *
 *   NTSTATUS ObLogSecurityDescriptor(PSECURITY_DESCRIPTOR Input,
 *       PSECURITY_DESCRIPTOR *Output, ULONG RefBias);
 *   VOID ObReferenceSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, ULONG Count);
 *   VOID ObDereferenceSecurityDescriptor(PSECURITY_DESCRIPTOR Descriptor, ULONG Count);
 *
 * all __stdcall, the log and the last dereference at PASSIVE_LEVEL.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMSD_H
#define WINWDM_WDMSD_H
#include "wdmrtl.h"

/* Ends with { 0, 0 }; the layout of WK_EXPORT and WH_EXPORT. */
extern const WK_RTL_EXPORT WkSdExports[];

/* Supplied by each backend: nonpaged memory (NULL when none), and a lock
 * that blocks at PASSIVE_LEVEL, a fast mutex, never a spin lock: the cache
 * is walked and compared under it. */
void *WkSdAllocate(unsigned long bytes);
void WkSdFree(void *block);
void WkSdLock(void);
void WkSdUnlock(void);
#endif
