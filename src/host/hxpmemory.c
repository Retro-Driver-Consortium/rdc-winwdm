/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_XP_MEMORY_TEST
#include <ntddk.h>
PVOID WhSystemRoutine(const char *name);
BOOLEAN WhHostedImageAddress(PVOID address);
#else
#include "host.h"
#endif
#include "../kernel/wdxpmemory.h"

BOOLEAN WhXpNt4SingleSession(VOID);

typedef PVOID (NTAPI *WH_MAP_IO)(PHYSICAL_ADDRESS, ULONG, BOOLEAN);
typedef VOID (NTAPI *WH_UNLOCK_SECTION)(PVOID);
typedef NTSTATUS (NTAPI *WH_MAP_SYSTEM_VIEW)(PVOID, PVOID *, SIZE_T *);
typedef NTSTATUS (NTAPI *WH_UNMAP_SYSTEM_VIEW)(PVOID);
typedef PVOID (NTAPI *WH_TAGGED_POOL)(ULONG, SIZE_T, ULONG);
typedef PVOID (NTAPI *WH_LEGACY_POOL)(ULONG, SIZE_T);
typedef VOID (NTAPI *WH_RAISE_POOL)(NTSTATUS);

static WH_MAP_IO mapVideoIo;
static WH_TAGGED_POOL allocateTaggedPool;
static WH_LEGACY_POOL allocateLegacyPool;
static WH_RAISE_POOL raisePoolStatus;

VOID WhXpMemoryInit(VOID)
{
    /* The export directory may be paged out when a hosted driver calls. */
    mapVideoIo = (WH_MAP_IO)WhSystemRoutine("MmMapIoSpace");
    allocateTaggedPool = (WH_TAGGED_POOL)WhSystemRoutine("ExAllocatePoolWithTag");
    allocateLegacyPool = (WH_LEGACY_POOL)WhSystemRoutine("ExAllocatePool");
    raisePoolStatus = (WH_RAISE_POOL)WhSystemRoutine("ExRaiseStatus");
}

/* NT 3.1 through 3.51 consume a BOOLEAN CacheEnable in the low byte.
 * Passing the XP WC selector through would silently request cached I/O. */
PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS physical, SIZE_T bytes,
                            MEMORY_CACHING_TYPE type)
{
    ULONG cache = WkXpVideoCache((ULONG)type);
    if (!mapVideoIo || cache > WK_VIDEO_WB || !WkXpVideoRange(physical, bytes)) return NULL;
    return mapVideoIo(physical, (ULONG)bytes, (BOOLEAN)(cache == WK_VIDEO_WB));
}

VOID NTAPI WhUnlockResidentImageSection(PVOID handle)
{
    WH_UNLOCK_SECTION unlock;
    /* WkSvcExports returns the resident hosted image address as its handle.
     * NT 3.5's native unlock expects its own opaque section descriptor. */
    if (WhHostedImageAddress(handle)) return;
    unlock = (WH_UNLOCK_SECTION)WhSystemRoutine("MmUnlockPagableImageSection");
    if (unlock) unlock(handle);
}

/* XP DDK ntddk.h, 14437-14461: both pairs consume referenced section
 * objects. On these single-session profiles the system view is the
 * only shared kernel view. Keep the native section and view owner. */
static NTSTATUS NTAPI mapSessionView(PVOID section, PVOID *base, SIZE_T *bytes)
{
    WH_MAP_SYSTEM_VIEW map = (WH_MAP_SYSTEM_VIEW)WhSystemRoutine("MmMapViewInSystemSpace");
    return map ? map(section, base, bytes) : STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI unmapSessionView(PVOID base)
{
    WH_UNMAP_SYSTEM_VIEW unmap = (WH_UNMAP_SYSTEM_VIEW)WhSystemRoutine("MmUnmapViewInSystemSpace");
    return unmap ? unmap(base) : STATUS_NOT_SUPPORTED;
}

PVOID WhXpSessionView(ULONG version, BOOLEAN map)
{
    if ((version != 0x0351 && (version != 0x0400 || !WhXpNt4SingleSession())) ||
        !WhSystemRoutine("MmMapViewInSystemSpace") ||
        !WhSystemRoutine("MmUnmapViewInSystemSpace"))
        return NULL;
    return map ? (PVOID)mapSessionView : (PVOID)unmapSessionView;
}

/* XP DDK wdm.h:7797-7857. Use the native tag and pool type wherever
 * available. Strip the XP-only cold hint and implement the raise flag
 * via ExRaiseStatus so the oldest allocator never sees unknown bits. */
PVOID NTAPI WhAllocatePriorityPool(ULONG type, SIZE_T bytes, ULONG tag, ULONG priority)
{
    ULONG pool = type & ~0x110UL;
    PVOID block;
    (void)priority;
    if (pool > 6 || pool == 3 || !bytes) return NULL;
    if (allocateTaggedPool) block = allocateTaggedPool(pool, bytes, tag);
    else block = allocateLegacyPool ? allocateLegacyPool(pool, bytes) : NULL;
    if (!block && (type & 16) && raisePoolStatus) raisePoolStatus(STATUS_INSUFFICIENT_RESOURCES);
    return block;
}
