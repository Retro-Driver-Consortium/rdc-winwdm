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

#if defined(_MSC_VER)
#define WK_SD_CALL __stdcall
#elif defined(__i386__)
#define WK_SD_CALL __attribute__((stdcall))
#else
#define WK_SD_CALL
#endif

int WK_SD_CALL WkSdLog(const void *input, void **output, unsigned int refs);
void WK_SD_CALL WkSdReference(void *descriptor, unsigned int count);
void WK_SD_CALL WkSdDereference(void *descriptor, unsigned int count);
/* Windows 2000 DDK ntddk.h. Relative offsets are four bytes on all hosts. */
#define WK_SD_DACL_PRESENT 0x0004
#define WK_SD_SACL_PRESENT 0x0010
#define WK_SD_SELF_RELATIVE 0x8000
typedef struct {
    unsigned char Revision, Sbz1;
    unsigned short Control;
    unsigned int Owner, Group, Sacl, Dacl;
} WK_SD_RELATIVE;

/* Span of a trusted self-relative descriptor, including gaps and shared
 * components. Returns zero if a component offset would wrap. */
unsigned int WkSdRelativeLength(const void *descriptor);

/* The caller guards reads from input and frees any buffer published in copy,
 * including when a fault interrupts the capture. */
int WkSdCaptureRelative(const void *input, void **copy, unsigned int *length);

/* Supplied by each backend: nonpaged memory (NULL when none), and a lock
 * that blocks at PASSIVE_LEVEL, a fast mutex, never a spin lock: the cache
 * is walked and compared under it. */
void *WkSdAllocate(unsigned long bytes);
void WkSdFree(void *block);
void WkSdLock(void);
void WkSdUnlock(void);
#endif
