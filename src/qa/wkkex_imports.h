/* Named import slots for WKKEX.SYS (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IMPORT(name) extern PVOID _imp__##name;
IMPORT(DbgBreakPointWithStatus)
IMPORT(DbgPrint)
IMPORT(KeCancelTimer)
IMPORT(KeInitializeTimer)
IMPORT(KeInitializeTimerEx)
IMPORT(KePulseEvent)
IMPORT(KeSetTimer)
IMPORT(KeWaitForSingleObject)
IMPORT(PsGetVersion)
#undef IMPORT

#define HAL_IMPORT(name) extern PVOID _imp__##name;
HAL_IMPORT(KeRaiseIrqlToSynchLevel)
#undef HAL_IMPORT
