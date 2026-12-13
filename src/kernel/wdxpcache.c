/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"
#include "vxd_xpvideo.h"

typedef struct WK_IO_MAPPING {
    struct WK_IO_MAPPING *Next;
    PVOID Address;
    SIZE_T Bytes;
    ULONG Physical, FirstFrame, LastFrame, Policy, Users;
    BOOLEAN Busy;
} WK_IO_MAPPING;
static WK_IO_MAPPING *ioMappings;

static VOID unlinkIoMapping(WK_IO_MAPPING *mapping)
{
    WK_IO_MAPPING **link;
    for (link = &ioMappings; *link != mapping; link = &(*link)->Next)
        ;
    *link = mapping->Next;
}

static PVOID legacyIoMapping(PHYSICAL_ADDRESS physical, SIZE_T bytes)
{
    ULONG offset = physical.LowPart & 4095UL;
    ULONG pages = ((offset + (ULONG)(bytes - 1)) >> 12) + 1;
    PUCHAR linear;
    if (pages > (0xffffffffUL >> 12)) return NULL;
    linear = WkPlatMapPhysical(physical.LowPart - offset, pages << 12);
    return linear ? linear + offset : NULL;
}

PVOID NTAPI WkVxdMapIoSpace(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    ULONG token, policy = WkXpVideoCache((ULONG)cache);
    WK_IO_MAPPING *mapping, *existing;
    PVOID linear;
    if (!WkXpVideoRange(physical, bytes))
        return NULL;

    /* VMM 3.x has no reversible system VA reservation. */
    if (WkPlatKind() == WK_PLATFORM_3X && WkPlat31WdmLevel() != WK_WDM_IMPLEMENTED_600)
        return legacyIoMapping(physical, bytes);
    /* VMM 3.x at WDM 6.0 maps MmWriteCombined as it maps MmNonCached:
     * through the VMM device mapping, whose cache policy is the VMM's.
     * The 98 family has no such answer and refuses it. */
    if (policy == WK_VIDEO_WC && WkPlatKind() == WK_PLATFORM_3X)
        policy = WK_VIDEO_UC;
    if (policy != WK_VIDEO_WB && policy != WK_VIDEO_UC)
        return NULL;

    mapping = WkPoolAllocate(sizeof(*mapping));
    if (!mapping) return NULL;
    mapping->Physical = physical.LowPart;
    mapping->FirstFrame = physical.LowPart >> 12;
    mapping->LastFrame = (physical.LowPart + (ULONG)(bytes - 1)) >> 12;
    mapping->Policy = policy;
    mapping->Bytes = bytes;
    mapping->Address = NULL;
    mapping->Busy = TRUE;
    mapping->Users = 1;
    token = WkPlatDisable();
    linear = NULL;
    for (existing = ioMappings; existing; existing = existing->Next) {
        if (existing->Policy != policy && existing->FirstFrame <= mapping->LastFrame &&
            mapping->FirstFrame <= existing->LastFrame)
            break;
        if (policy == WK_VIDEO_UC && existing->Policy == policy && existing->Physical == mapping->Physical &&
            existing->Bytes == bytes) {
            linear = existing->Address;
            if (linear) ++existing->Users;
            break;
        }
    }
    if (!existing) {
        mapping->Next = ioMappings;
        ioMappings = mapping;
    }
    WkPlatRestore(token);
    if (existing) {
        WkPoolFree(mapping);
        return linear;
    }

    /* Existing device drivers request MmNonCached. Keep the historical
     * VMM device mapping for those calls. Its actual cache policy and
     * lifetime belong to the VMM. Hold its range in the ledger until
     * shutdown so a reversible WB mapping cannot overlap it. */
    if (policy == WK_VIDEO_UC)
        linear = legacyIoMapping(physical, bytes);
    else
        linear = WkVxdMapVideoDisplay(physical, bytes, cache);
    token = WkPlatDisable();
    if (linear) {
        mapping->Address = linear;
        mapping->Busy = FALSE;
    } else {
        unlinkIoMapping(mapping);
    }
    WkPlatRestore(token);
    if (!linear) WkPoolFree(mapping);
    return linear;
}

PVOID NTAPI WkVxdMapTrackedVideo(PHYSICAL_ADDRESS physical, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    if (WkXpVideoCache((ULONG)cache) != WK_VIDEO_WB) return NULL;
    return WkVxdMapIoSpace(physical, bytes, cache);
}

VOID NTAPI WkVxdUnmapIoSpace(PVOID address, SIZE_T bytes)
{
    WK_IO_MAPPING *mapping;
    BOOLEAN released;
    ULONG token = WkPlatDisable();
    for (mapping = ioMappings; mapping; mapping = mapping->Next)
        if (!mapping->Busy && mapping->Users &&
            mapping->Address == address && mapping->Bytes == bytes)
            break;
    if (mapping && mapping->Policy == WK_VIDEO_UC) {
        BOOLEAN retire = --mapping->Users == 0 && WkPlatKind() == WK_PLATFORM_3X;
        if (retire) unlinkIoMapping(mapping);
        WkPlatRestore(token);
        if (retire) WkPoolFree(mapping);
        return;
    }
    if (mapping) mapping->Busy = TRUE;
    WkPlatRestore(token);
    if (!mapping) return;

    released = WkVxdReleaseVideoMapping(address, bytes);
    token = WkPlatDisable();
    if (released) {
        unlinkIoMapping(mapping);
    } else {
        mapping->Busy = FALSE;
    }
    WkPlatRestore(token);
    if (released) WkPoolFree(mapping);
}

ULONG WkVxd95IoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes);

/* WDK 7.1 wdm.h: LOGICAL result for a physical byte interval; the
 * Windows 95 ledger (vxd_mem.c) answers for its own mappings. */
ULONG Wk600IoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes)
{
    WK_IO_MAPPING *mapping;
    ULONGLONG end;
    ULONG token;
    BOOLEAN active = FALSE;
    if (start.HighPart || !bytes) return FALSE;
    end = (ULONGLONG)start.LowPart + bytes;
    token = WkPlatDisable();
    for (mapping = ioMappings; mapping; mapping = mapping->Next) {
        if (mapping->Address && mapping->Users && mapping->Physical < end &&
            start.LowPart < (ULONGLONG)mapping->Physical + mapping->Bytes) {
            active = TRUE;
            break;
        }
    }
    WkPlatRestore(token);
    return active || WkVxd95IoSpaceActive(start, bytes);
}
