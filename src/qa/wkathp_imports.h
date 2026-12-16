/* Named import slots for the Atheros guest probe.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IMPORT(name) extern PVOID _imp__##name;
IMPORT(KeInitializeGuardedMutex)
IMPORT(KeAcquireGuardedMutex)
IMPORT(KeReleaseGuardedMutex)
IMPORT(KeTryToAcquireGuardedMutex)
IMPORT(KeGetCurrentIrql)
IMPORT(InterlockedPushEntrySList)
IMPORT(InterlockedPopEntrySList)
IMPORT(DbgPrintEx)
IMPORT(DbgQueryDebugFilterState)
IMPORT(DbgSetDebugFilterState)
IMPORT(KeInitializeEvent)
IMPORT(KeSetEvent)
IMPORT(KeWaitForSingleObject)
IMPORT(PsCreateSystemThread)
IMPORT(PsTerminateSystemThread)
IMPORT(ZwClose)
IMPORT(ZwWaitForSingleObject)
#undef IMPORT
