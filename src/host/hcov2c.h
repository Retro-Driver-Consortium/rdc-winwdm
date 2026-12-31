/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_COV2C_H
#define WH_COV2C_H

void WhCov2cInit(void);
BOOLEAN WhCov2cRegionReady(void);
BOOLEAN WhCov2cOwnerReady(void);
BOOLEAN WhCov2cIoSpaceReady(void);
PVOID WhCov2cMappingRoutine(const char *name);

PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireResourceExclusive(PERESOURCE resource);
PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireResourceShared(PERESOURCE resource);
PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireSharedWaitForExclusive(PERESOURCE resource);
BOOLEAN WhCov2cWaitReady(void);
VOID FASTCALL WhCov2ExReleaseResourceAndLeaveCriticalRegion(PERESOURCE resource);
VOID NTAPI WhCov2ExSetResourceOwnerPointerEx(PERESOURCE resource, PVOID owner, ULONG flags);
SIZE_T NTAPI WhCov2ExSizeOfRundownProtectionCacheAware(VOID);
VOID NTAPI WhCov2ExInitializeRundownProtectionCacheAware(PVOID rundown, SIZE_T bytes);
PVOID NTAPI WhCov2MmAllocateContiguousMemorySpecifyCacheNode(SIZE_T bytes, PHYSICAL_ADDRESS low,
    PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache, ULONG node);
ULONG NTAPI WhCov2MmIsIoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes);
NTSTATUS NTAPI WhCov2IoCheckShareAccessEx(ACCESS_MASK access, ULONG share,
    PFILE_OBJECT file, PSHARE_ACCESS counts, BOOLEAN update, PBOOLEAN writePermission);
VOID NTAPI WhCov2IoSetShareAccessEx(ACCESS_MASK access, ULONG share,
    PFILE_OBJECT file, PSHARE_ACCESS counts, PBOOLEAN writePermission);

#endif
