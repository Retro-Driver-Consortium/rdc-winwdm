/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2D_H
#define WH_COV2D_H

/* WDK 7.1 wdm.h, PDEBUG_PRINT_CALLBACK, with the x86 kernel default ABI. */
typedef VOID (NTAPI *WH_DEBUG_PRINT_CALLBACK)(PSTRING, ULONG, ULONG);

NTSTATUS NTAPI WhCov2DbgSetDebugPrintCallback(WH_DEBUG_PRINT_CALLBACK callback, BOOLEAN enable);
VOID WhCov2DebugPrint(PCHAR buffer, USHORT length, ULONG component, ULONG level);
VOID WhCov2ForgetDebugPrint(WH_MODULE *module);
WH_MODULE *WhHostedModuleLocked(PVOID address);

#endif
