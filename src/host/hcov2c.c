/* Legacy NT WDM 6.00 executive, memory and share access.
 * ABI and IRQL: WDK 7.1 inc/ddk/wdm.h and ntddk.h. See record 0083,
 * section 12 and wdm-600-nt-readings.md for the legacy provider limits.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_COV2C_TEST
#include "../qa/hcov2c_host.h"
#else
#include "host.h"
#endif
#include "hcov2c.h"

typedef VOID (NTAPI *WH_REGION)(VOID);
typedef BOOLEAN (NTAPI *WH_ACQUIRE)(PERESOURCE, BOOLEAN);
typedef VOID (FASTCALL *WH_RELEASE)(PERESOURCE);
typedef VOID (NTAPI *WH_SET_OWNER)(PERESOURCE, PVOID);
typedef PVOID (NTAPI *WH_GET_WIN32_THREAD)(VOID);
typedef PVOID (NTAPI *WH_ALLOCATE_CACHE)(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS,
    PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE);
typedef PVOID (NTAPI *WH_MAP_IO)(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
typedef VOID (NTAPI *WH_UNMAP_IO)(PVOID, SIZE_T);

PVOID NTAPI WhMapVideoDisplay(PHYSICAL_ADDRESS start, SIZE_T bytes, MEMORY_CACHING_TYPE cache);

static WH_REGION enterRegion, leaveRegion;
static WH_ACQUIRE acquireExclusive, acquireShared, acquireWaiting;
static WH_RELEASE releaseResource;
typedef NTSTATUS (NTAPI *WH_DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
static WH_DELAY delayThread;
static WH_SET_OWNER setOwner;
static WH_GET_WIN32_THREAD getWin32Thread;
static WH_ALLOCATE_CACHE allocateCache;
static WH_MAP_IO mapIo;
static WH_UNMAP_IO unmapIo;

typedef struct WH_COV2_IO_MAPPING {
    struct WH_COV2_IO_MAPPING *Next;
    PVOID Address;
    SIZE_T Bytes;
    ULONGLONG FirstPage, LastPage;
} WH_COV2_IO_MAPPING;

static WH_COV2_IO_MAPPING *mappings;
static KSPIN_LOCK mappingLock;

static PVOID base(const char *name)
{
    return WhResolveImport("ntoskrnl.exe", name);
}

void WhCov2cInit(void)
{
    /* This runs after WhIo120Init has verified NT 3.1's enter/leave pair. */
    if (WhNtVersion < 0x0310 || WhNtVersion >= 0x0500) return;
    enterRegion = leaveRegion = NULL;
    if (!WhNt3RegionIsApproximate()) {
        enterRegion = (WH_REGION)base("KeEnterCriticalRegion");
        leaveRegion = (WH_REGION)base("KeLeaveCriticalRegion");
    }
    acquireExclusive = (WH_ACQUIRE)base("ExAcquireResourceExclusiveLite");
    acquireShared = (WH_ACQUIRE)base("ExAcquireResourceSharedLite");
    delayThread = (WH_DELAY)WhSystemRoutine("KeDelayExecutionThread");
    acquireWaiting = (WH_ACQUIRE)base("ExAcquireSharedWaitForExclusive");
    releaseResource = (WH_RELEASE)base("ExReleaseResourceLite");
    setOwner = (WH_SET_OWNER)base("ExSetResourceOwnerPointer");
    getWin32Thread = (WH_GET_WIN32_THREAD)WhSystemRoutine("PsGetCurrentThreadWin32Thread");
    allocateCache = (WH_ALLOCATE_CACHE)base("MmAllocateContiguousMemorySpecifyCache");

    KeInitializeSpinLock(&mappingLock);
    mapIo = (WH_MAP_IO)WhSystemRoutine("MmMapIoSpace");
    unmapIo = (WH_UNMAP_IO)WhSystemRoutine("MmUnmapIoSpace");
    if (mapIo && WhNtVersion < 0x0400) mapIo = WhMapVideoDisplay;
}

BOOLEAN WhCov2cRegionReady(void)
{ return enterRegion && leaveRegion && acquireExclusive && acquireShared && releaseResource && delayThread; }

BOOLEAN WhCov2cWaitReady(void)
{ return WhCov2cRegionReady() && acquireWaiting; }

BOOLEAN WhCov2cOwnerReady(void)
{ return setOwner != NULL; }

BOOLEAN WhCov2cIoSpaceReady(void)
{ return mapIo && unmapIo; }

static PVOID acquireInRegion(PERESOURCE resource, WH_ACQUIRE acquire)
{
    enterRegion();
    /* A waiting acquire fails only where NT 3.1's hosted resource has no
     * memory for another owner. The caller is told to ignore the value
     * returned, so it can only be let go with the resource. */
    while (!acquire(resource, TRUE)) {
        LARGE_INTEGER pause;
        pause.QuadPart = -10 * 10000;
        delayThread(KernelMode, FALSE, &pause);
    }
    return getWin32Thread ? getWin32Thread() : NULL;
}

PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireResourceExclusive(PERESOURCE resource)
{ return acquireInRegion(resource, acquireExclusive); }

PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireResourceShared(PERESOURCE resource)
{ return acquireInRegion(resource, acquireShared); }

PVOID NTAPI WhCov2ExEnterCriticalRegionAndAcquireSharedWaitForExclusive(PERESOURCE resource)
{ return acquireInRegion(resource, acquireWaiting); }

VOID FASTCALL WhCov2ExReleaseResourceAndLeaveCriticalRegion(PERESOURCE resource)
{
    releaseResource(resource);
    leaveRegion();
}

VOID NTAPI WhCov2ExSetResourceOwnerPointerEx(PERESOURCE resource, PVOID owner, ULONG flags)
{
    /* The tagged owner remains usable for release by owner. The legacy
     * scheduler cannot preserve the Ex flag's thread-owner boosts. */
    if ((flags & 1) && ((ULONG_PTR)owner & ~(ULONG_PTR)3) != (ULONG_PTR)KeGetCurrentThread())
        return;
    setOwner(resource, owner);
}

SIZE_T NTAPI WhCov2ExSizeOfRundownProtectionCacheAware(VOID)
{ return sizeof(ULONG_PTR); }

VOID NTAPI WhCov2ExInitializeRundownProtectionCacheAware(PVOID rundown, SIZE_T bytes)
{
    /* Phase 1's ExAllocateCacheAwareRundownProtection allocates this same
     * opaque cell. The initialization runs before the caller publishes it. */
    if (bytes >= WhCov2ExSizeOfRundownProtectionCacheAware()) *(ULONG_PTR *)rundown = 0;
}

PVOID NTAPI WhCov2MmAllocateContiguousMemorySpecifyCacheNode(SIZE_T bytes, PHYSICAL_ADDRESS low,
    PHYSICAL_ADDRESS high, PHYSICAL_ADDRESS boundary, MEMORY_CACHING_TYPE cache, ULONG node)
{
    /* Non-NUMA NT has no node preference. Keep the lower allocator's
     * physical bounds and cache policy, and its legacy IRQL ceiling. */
    (void)node;
    if (!allocateCache || !bytes || KeGetCurrentIrql() > APC_LEVEL ||
        (boundary.LowPart & (PAGE_SIZE - 1))) return NULL;
    return allocateCache(bytes, low, high, boundary, cache);
}

static BOOLEAN pageRange(PHYSICAL_ADDRESS start, SIZE_T bytes, ULONGLONG *first, ULONGLONG *last)
{
    ULONGLONG address, end;
    if (!bytes || start.QuadPart < 0) return FALSE;
    address = (ULONGLONG)start.QuadPart;
    end = address + bytes - 1;
    if (end < address) return FALSE;
    *first = address >> PAGE_SHIFT;
    *last = end >> PAGE_SHIFT;
    return TRUE;
}

static PVOID NTAPI mapTrackedIo(PHYSICAL_ADDRESS start, SIZE_T bytes, MEMORY_CACHING_TYPE cache)
{
    WH_COV2_IO_MAPPING *entry;
    ULONGLONG first, last;
    KIRQL old;
    PVOID address;

    if (!pageRange(start, bytes, &first, &last)) return NULL;
    entry = WhAlloc(NonPagedPool, sizeof(*entry));
    if (!entry) return NULL;
    address = mapIo(start, bytes, cache);
    if (!address) {
        WhFree(entry);
        return NULL;
    }

    entry->Address = address;
    entry->Bytes = bytes;
    entry->FirstPage = first;
    entry->LastPage = last;
    KeAcquireSpinLock(&mappingLock, &old);
    entry->Next = mappings;
    mappings = entry;
    KeReleaseSpinLock(&mappingLock, old);
    return address;
}

static VOID NTAPI unmapTrackedIo(PVOID address, SIZE_T bytes)
{
    WH_COV2_IO_MAPPING **link, *entry;
    KIRQL old;

    /* Retire before unmapping so a recycled VA cannot remove a new
     * mapping's record. The native unmap needs no host lock held. */
    KeAcquireSpinLock(&mappingLock, &old);
    for (link = &mappings; (entry = *link) != NULL; link = &entry->Next) {
        if (entry->Address == address && entry->Bytes == bytes) {
            *link = entry->Next;
            break;
        }
    }
    KeReleaseSpinLock(&mappingLock, old);
    unmapIo(address, bytes);
    WhFree(entry);
}

PVOID WhCov2cMappingRoutine(const char *name)
{
    if (!WhCov2cIoSpaceReady()) return NULL;
    if (!WhStrICmp(name, "MmMapIoSpace")) return (PVOID)mapTrackedIo;
    if (!WhStrICmp(name, "MmUnmapIoSpace")) return (PVOID)unmapTrackedIo;
    return NULL;
}

ULONG NTAPI WhCov2MmIsIoSpaceActive(PHYSICAL_ADDRESS start, SIZE_T bytes)
{
    WH_COV2_IO_MAPPING *entry;
    ULONGLONG first, last;
    KIRQL old;
    BOOLEAN active = FALSE;

    if (!pageRange(start, bytes, &first, &last)) return FALSE;
    KeAcquireSpinLock(&mappingLock, &old);
    for (entry = mappings; entry; entry = entry->Next) {
        if (entry->FirstPage <= last && first <= entry->LastPage) {
            active = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&mappingLock, old);
    return active;
}

/* Windows 7 derives these fields before checking the share counts. Metadata
 * opens never participate, and a caller without write permission shares reads. */
static BOOLEAN setFileAccess(PFILE_OBJECT file, ACCESS_MASK access, ULONG share,
    PBOOLEAN writePermission)
{
    file->ReadAccess = (access & (FILE_READ_DATA | FILE_EXECUTE)) != 0;
    file->WriteAccess = (access & (FILE_WRITE_DATA | FILE_APPEND_DATA)) != 0;
    file->DeleteAccess = (access & DELETE) != 0;
    if (!file->ReadAccess && !file->WriteAccess && !file->DeleteAccess) return FALSE;
    file->SharedRead = (share & FILE_SHARE_READ) || (writePermission && !*writePermission);
    file->SharedWrite = (share & FILE_SHARE_WRITE) != 0;
    file->SharedDelete = (share & FILE_SHARE_DELETE) != 0;
    return TRUE;
}

NTSTATUS NTAPI WhCov2IoCheckShareAccessEx(ACCESS_MASK access, ULONG share,
    PFILE_OBJECT file, PSHARE_ACCESS counts, BOOLEAN update, PBOOLEAN writePermission)
{
    if (!setFileAccess(file, access, share, writePermission)) return STATUS_SUCCESS;
    if ((file->ReadAccess && counts->SharedRead < counts->OpenCount) ||
        (file->WriteAccess && counts->SharedWrite < counts->OpenCount) ||
        (file->DeleteAccess && counts->SharedDelete < counts->OpenCount) ||
        (counts->Readers && !file->SharedRead) ||
        (counts->Writers && !file->SharedWrite) ||
        (counts->Deleters && !file->SharedDelete)) return STATUS_SHARING_VIOLATION;
    if (update) {
        ++counts->OpenCount;
        counts->Readers += file->ReadAccess;
        counts->Writers += file->WriteAccess;
        counts->Deleters += file->DeleteAccess;
        counts->SharedRead += file->SharedRead;
        counts->SharedWrite += file->SharedWrite;
        counts->SharedDelete += file->SharedDelete;
    }
    return STATUS_SUCCESS;
}

VOID NTAPI WhCov2IoSetShareAccessEx(ACCESS_MASK access, ULONG share,
    PFILE_OBJECT file, PSHARE_ACCESS counts, PBOOLEAN writePermission)
{
    BOOLEAN participates = setFileAccess(file, access, share, writePermission);
    counts->OpenCount = participates;
    counts->Readers = file->ReadAccess;
    counts->Writers = file->WriteAccess;
    counts->Deleters = file->DeleteAccess;
    counts->SharedRead = participates && file->SharedRead;
    counts->SharedWrite = participates && file->SharedWrite;
    counts->SharedDelete = participates && file->SharedDelete;
}
