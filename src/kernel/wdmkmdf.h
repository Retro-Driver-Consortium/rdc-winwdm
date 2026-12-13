/* Portable KMDF service table (design record 0084, section 3.3).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDMKMDF_H
#define WINWDM_WDMKMDF_H

#include "wdmrtl.h"

/* Register only with the KMDF step on. Existing names come from their
 * original tables, with the version name selected via WkKmdfLookup. */
extern const WK_RTL_EXPORT WkKmdfExports[];
PVOID WkKmdfLookup(BOOLEAN enabled, const char *name,
                   int (*same)(const char *, const char *));

/* The backend publishes these at initialization and records the bug check
 * in place before invoking callbacks. Data imports bind to these cells. */
extern BOOLEAN WkKmdfDebuggerEnabled;
extern ULONG_PTR WkKmdfBugCheckData[5];
extern PVOID WkKmdfDeviceObjectType;

/* The level selected by the user, excluding options implied by the KMDF
 * step. A level below 1.20 yields the Windows 2000 version (question 711). */
ULONG WkKmdfSelectedLevel(VOID);

/* WDK 7.1 wdm.h: register at <= APC_LEVEL and dispatch at system exit.
 * The backend uses its registration/unregistration mechanism. */
NTSTATUS NTAPI WkKmdfRegisterLastChanceShutdown(PDEVICE_OBJECT device);

/* The backend answers SystemModuleInformation (class 11) in NT's layout and
 * length rules and returns STATUS_NOT_SUPPORTED for every other class
 * (record 0084, section 3.3). */
NTSTATUS NTAPI WkKmdfQuerySystemInformation(ULONG infoClass, PVOID buffer,
                                           ULONG size, PULONG returned);

/* Use the backend's ANSI code page and advance the source by one character
 * (which can take two bytes), per the WDK RtlAnsiCharToUnicodeChar contract. */
WCHAR NTAPI WkKmdfAnsiCharToUnicodeChar(PUCHAR *source);

/* Capture allocates from the requested pool at <= APC_LEVEL. The result
 * is freed with the backend's ExFreePool. User addresses must be probed
 * and copied by the backend under its fault handling. */
PVOID WkKmdfAllocateSecurityDescriptor(ULONG pool, ULONG size);
NTSTATUS WkKmdfCaptureUserSecurityDescriptor(PVOID input, ULONG pool, PVOID *output);

#endif
