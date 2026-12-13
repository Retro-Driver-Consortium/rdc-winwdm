/* Shared WDM 6.00 memory fallback policy.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDM600_MEMORY_H
#define WK_WDM600_MEMORY_H

/* WDK 7.1 wdm.h: only the allocation and free calls are needed here.
 * Each fallback allocates one zero-initialized, opaque rundown reference. */
typedef PVOID (NTAPI *WK600_TAGGED_POOL)(POOL_TYPE, SIZE_T, ULONG);

static __inline PVOID wk600AllocateRundown(WK600_TAGGED_POOL allocate, POOL_TYPE type, ULONG tag)
{
    ULONG_PTR *count;
    if (!allocate || (type != NonPagedPool && type != PagedPool)) return NULL;
    count = allocate(type, sizeof(*count), tag);
    if (count) *count = 0;
    return count;
}

/* WDK 7.1 wdm.h: FULLY_REQUIRED rolls back a short allocation.
 * LOCAL_NODE_ONLY is implicit on a single node. PREFER_CONTIGUOUS
 * permits the ordinary page allocator when no contiguous run is selected. */
#define WK600_MDL_DONT_ZERO  0x01u
#define WK600_MDL_FULL       0x04u
#define WK600_MDL_FLAGS      0x17u

static __inline BOOLEAN wk600MdlRequest(SIZE_T size, MEMORY_CACHING_TYPE cache, ULONG flags)
{
    return (BOOLEAN)(size != 0 && cache == MmCached && !(flags & ~WK600_MDL_FLAGS));
}

static __inline BOOLEAN wk600MdlShort(PMDL mdl, SIZE_T size, ULONG flags)
{
    return (BOOLEAN)((flags & WK600_MDL_FULL) && mdl->ByteCount < size);
}

#endif
