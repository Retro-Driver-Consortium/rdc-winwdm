/* Named import slots for the NT executive resource probe.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IMPORT(name) extern PVOID _imp__##name;
IMPORT(DbgPrint)
IMPORT(ExAcquireResourceExclusiveLite)
IMPORT(ExAcquireResourceSharedLite)
IMPORT(ExAcquireSharedStarveExclusive)
IMPORT(ExAcquireSharedWaitForExclusive)
IMPORT(ExAllocatePool)
IMPORT(ExConvertExclusiveToSharedLite)
IMPORT(ExDeleteResourceLite)
IMPORT(ExFreePool)
IMPORT(ExGetExclusiveWaiterCount)
IMPORT(ExGetSharedWaiterCount)
IMPORT(ExInitializeResourceLite)
IMPORT(ExIsResourceAcquiredExclusiveLite)
IMPORT(ExIsResourceAcquiredSharedLite)
IMPORT(ExReinitializeResourceLite)
IMPORT(ExReleaseResourceForThreadLite)
IMPORT(ExReleaseResourceLite)
IMPORT(ExSetResourceOwnerPointer)
IMPORT(ExTryToAcquireResourceExclusiveLite)
IMPORT(KeDelayExecutionThread)
IMPORT(KeEnterCriticalRegion)
IMPORT(KeGetCurrentThread)
IMPORT(KeInitializeApc)
IMPORT(KeInitializeEvent)
IMPORT(KeInsertQueueApc)
IMPORT(KeLeaveCriticalRegion)
IMPORT(KeSetEvent)
IMPORT(KeWaitForSingleObject)
IMPORT(ObReferenceObjectByHandle)
IMPORT(ObfDereferenceObject)
IMPORT(PsCreateSystemThread)
IMPORT(PsTerminateSystemThread)
IMPORT(ZwAlertThread)
IMPORT(ZwClose)
#undef IMPORT

#define HAL_IMPORT(name) extern PVOID _imp__##name;
HAL_IMPORT(KeGetCurrentIrql)
HAL_IMPORT(KfLowerIrql)
HAL_IMPORT(KfRaiseIrql)
#undef HAL_IMPORT
