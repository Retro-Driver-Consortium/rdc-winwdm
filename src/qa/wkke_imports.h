/* Named import slots for WKKE.SYS (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IMPORT(name) extern PVOID _imp__##name;
IMPORT(DbgBreakPoint)
IMPORT(DbgPrint)
IMPORT(ExCreateCallback)
IMPORT(ExInitializeZone)
IMPORT(ExInterlockedAddLargeStatistic)
IMPORT(ExInterlockedExtendZone)
IMPORT(ExNotifyCallback)
IMPORT(ExRegisterCallback)
IMPORT(ExUnregisterCallback)
IMPORT(KeCancelTimer)
IMPORT(KeClearEvent)
IMPORT(KeDelayExecutionThread)
IMPORT(KeEnterCriticalRegion)
IMPORT(KeGetCurrentThread)
IMPORT(KeInitializeApc)
IMPORT(KeInitializeEvent)
IMPORT(KeInitializeSpinLock)
IMPORT(KeInitializeTimer)
IMPORT(KeInsertQueueApc)
IMPORT(KeLeaveCriticalRegion)
IMPORT(KeQueryInterruptTime)
IMPORT(KeQuerySystemTime)
IMPORT(KeQueryTickCount)
IMPORT(KeQueryTimeIncrement)
IMPORT(KeSetEvent)
IMPORT(KeSetTimer)
IMPORT(KeWaitForSingleObject)
IMPORT(MmGetSystemRoutineAddress)
IMPORT(ObReferenceObjectByHandle)
IMPORT(ObfDereferenceObject)
IMPORT(PsCreateSystemThread)
IMPORT(PsGetVersion)
IMPORT(PsTerminateSystemThread)
IMPORT(RtlInitUnicodeString)
IMPORT(ZwClose)
#undef IMPORT

#define HAL_IMPORT(name) extern PVOID _imp__##name;
HAL_IMPORT(ExReleaseFastMutex)
HAL_IMPORT(ExTryToAcquireFastMutex)
#undef HAL_IMPORT
