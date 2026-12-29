/* Host test of the stage-2 memory services (src/kernel/vxd_mem.c): pool,
 * contiguous memory and its limits, physical addresses, MMIO mapping, MDLs
 * (full, partial, chained, mapped and unmapped), register access and the
 * run-time memory routines, against the modelled platform of
 * qa/vmm_mem_host/model.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "model.h"

static ULONG wdmLevel = WK_WDM_IMPLEMENTED;
ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }
ULONG Wk600IoSpaceActive(PHYSICAL_ADDRESS, SIZE_T);

static PVOID find(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkMemoryExports; e->Name; ++e)
        if (!strcmp(e->Name, name))
            return e->Address;
    printf("FAIL no export %s\n", name);
    exit(1);
}

typedef PVOID (*ALLOC_TAG)(POOL_TYPE, SIZE_T, ULONG);
typedef VOID (*FREE_POOL)(PVOID);
typedef PVOID (*CONTIG)(SIZE_T, PHYSICAL_ADDRESS);
typedef PVOID (*CONTIG_CACHE)(SIZE_T, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, MEMORY_CACHING_TYPE);
typedef VOID (*CONTIG_FREE)(PVOID);
typedef VOID (*CONTIG_FREE_CACHE)(PVOID, SIZE_T, MEMORY_CACHING_TYPE);
typedef PVOID (*MAP_IO)(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);
typedef VOID (*UNMAP_IO)(PVOID, SIZE_T);
typedef BOOLEAN (*VALID)(PVOID);
typedef SIZE_T (*SIZE_MDL)(PVOID, SIZE_T);
typedef VOID (*PARTIAL)(PMDL, PMDL, PVOID, ULONG);
typedef VOID (*PROBE)(PMDL, KPROCESSOR_MODE, LOCK_OPERATION);
typedef VOID (*UNLOCK)(PMDL);
typedef PVOID (*MAP_LOCKED)(PMDL, KPROCESSOR_MODE);
typedef PVOID (*MAP_LOCKED_CACHE)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE, PVOID, ULONG, ULONG);
typedef VOID (*UNMAP_LOCKED)(PVOID, PMDL);
typedef ULONG (*READ_ULONG)(volatile ULONG *);
typedef VOID (*WRITE_USHORT)(volatile USHORT *, USHORT);
typedef VOID (*READ_BUFFER_UCHAR)(volatile UCHAR *, PUCHAR, ULONG);
typedef SIZE_T (*COMPARE)(const VOID *, const VOID *, SIZE_T);
typedef VOID (*FILL)(PVOID, SIZE_T, UCHAR);
typedef VOID (*MOVE)(PVOID, const VOID *, SIZE_T);

static PHYSICAL_ADDRESS pa(LONGLONG v) { PHYSICAL_ADDRESS p; p.QuadPart = v; return p; }

static void testOwnedProtection(void)
{
    typedef NTSTATUS (*PROTECT)(PMDL, ULONG);
    PROTECT protect = (PROTECT)find("MmProtectMdlSystemAddress");
    PROBE probe = (PROBE)find("MmProbeAndLockPages");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    NTSTATUS (*advance)(PMDL, ULONG) = find("MmAdvanceMdl");
    PUCHAR block = WkPoolAllocate(4 * 4096);
    PMDL mdl = WvIoAllocateMdl(block, 3 * 4096, FALSE, FALSE, NULL);
    PVOID original;

    CHECK(protect(NULL, 2) == (NTSTATUS)0xc0000019L);
    CHECK(protect(mdl, 2) == (NTSTATUS)0xc0000019L);
    CHECK(protect(mdl, 0x80) == (NTSTATUS)0xc0000019L);
    mdl->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
    CHECK(protect(mdl, 0x80) == (NTSTATUS)0xc0000045L);
    CHECK(protect(mdl, 1) == STATUS_NOT_SUPPORTED);
    CHECK(protect(mdl, 0x10) == STATUS_NOT_SUPPORTED);
    CHECK(protect(mdl, 2) == STATUS_NOT_SUPPORTED && !protectedBase);
    supervisorWp = FALSE;
    CHECK(protect(mdl, 4) == STATUS_SUCCESS && !protectedBase);
    CHECK(protect(mdl, 0x40) == STATUS_SUCCESS && !protectedBase);
    CHECK(protect(mdl, 2) == STATUS_NOT_SUPPORTED && !protectedBase);
    CHECK(protect(mdl, 0x20) == STATUS_NOT_SUPPORTED && !protectedBase);
    supervisorWp = TRUE;
    mdl->MdlFlags = 0;
    probe(mdl, 0, IoReadAccess);
    {
        MAP_LOCKED_CACHE mapCache = (MAP_LOCKED_CACHE)find("MmMapLockedPagesSpecifyCache");
        exceptionActive = 1;
        CHECK(!mapCache(mdl, 1, MmCached, (PVOID)0x10000, 1, 0));
        CHECK(mapRaises == 1 && !bugCheckCode && !liveMapped);
        exceptionActive = 0;
        CHECK(!mapCache(mdl, 0, (MEMORY_CACHING_TYPE)6, NULL, 0, 0) && !bugCheckCode);
        failPool = 1;
        CHECK(!mapCache(mdl, 0, MmCached, NULL, 1, 0) && bugCheckCode == 0x3f);
        bugCheckCode = 0;
        mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
        failPool = 1;
        CHECK(!mapCache(mdl, 0, MmCached, NULL, 1, 0) && !bugCheckCode);
        mdl->MdlFlags &= ~MDL_MAPPING_CAN_FAIL;
        {
            UNMAP_LOCKED unmap = (UNMAP_LOCKED)find("MmUnmapLockedPages");
            PPFN_NUMBER frames = (PPFN_NUMBER)(mdl + 1);
            PFN_NUMBER originalFrame = frames[0];
            PVOID ioMap, wcMap;
            mdl->MdlFlags |= MDL_IO_SPACE;
            frames[0] = 0xf0000;
            ioMap = mapCache(mdl, 0, MmNonCached, NULL, 0, 0);
            CHECK(!ioMap);
            if (ioMap) unmap(ioMap, mdl);
            ioMap = mapCache(mdl, 0, MmWriteCombined, NULL, 0, 0);
            CHECK(!ioMap);
            if (ioMap) unmap(ioMap, mdl);
            ioMap = mapCache(mdl, 0, MmCached, NULL, 0, 0);
            CHECK(ioMap != NULL);
            if (ioMap) unmap(ioMap, mdl);
            frames[0] = originalFrame;
            mdl->MdlFlags &= ~MDL_IO_SPACE;
            wcMap = mapCache(mdl, 0, MmWriteCombined, NULL, 0, 0);
            CHECK(wcMap != NULL);
            if (wcMap) unmap(wcMap, mdl);
        }
        original = mapCache(mdl, 0, MmNonCached, (PVOID)0x10000, 0, 0);
        CHECK(original && original != (PVOID)0x10000);
    }
    supervisorWp = FALSE;
    failProtect = TRUE;
    CHECK(protect(mdl, 4) == STATUS_SUCCESS && !protectedBase);
    CHECK(protect(mdl, 0x40) == STATUS_SUCCESS && !protectedBase);
    CHECK(protect(mdl, 2) == STATUS_NOT_SUPPORTED && !protectedBase);
    supervisorWp = TRUE;
    CHECK(protect(mdl, 2) == STATUS_NOT_SUPPORTED && !protectedBase);
    failProtect = FALSE;
    WkIrql = DISPATCH_LEVEL + 1;
    CHECK(protect(mdl, 2) == STATUS_INVALID_PARAMETER);
    WkIrql = PASSIVE_LEVEL;
    CHECK(advance(mdl, 4096) == STATUS_SUCCESS);
    CHECK(protect(mdl, 2) == STATUS_SUCCESS && !protectedWritable);
    CHECK((ULONG_PTR)protectedBase == (((ULONG_PTR)original & ~(ULONG_PTR)4095) + 4096) && protectedPages == 3);
    supervisorWp = FALSE;
    CHECK(protect(mdl, 0x40) == STATUS_SUCCESS && protectedWritable);
    supervisorWp = TRUE;
    unlock(mdl);
    WvIoFreeMdl(mdl);
    WkPoolFree(block);
    CHECK(!liveBlocks && !liveMapped && !lockedPages);
}

static void testPool(void)
{
    typedef PVOID (*ALLOC_POOL)(POOL_TYPE, SIZE_T);
    typedef VOID (*FREE_TAG)(PVOID, ULONG);
    ALLOC_POOL allocPool = (ALLOC_POOL)find("ExAllocatePool");
    ALLOC_TAG allocTag = (ALLOC_TAG)find("ExAllocatePoolWithTag");
    ALLOC_TAG allocQuotaTag = (ALLOC_TAG)find("ExAllocatePoolWithQuotaTag");
    FREE_POOL freePool = (FREE_POOL)find("ExFreePool");
    FREE_TAG freeTag = (FREE_TAG)find("ExFreePoolWithTag");
    PUCHAR p = allocTag(NonPagedPool, 100, 0x4b57);
    PVOID raw = lastHeapAllocation, otherRaw, other, foreign;
    ULONG bits = (ULONG)(ULONG_PTR)p;
    ULONG handle = bits ^ 0xfffffff8UL;
    ULONG attempts, frees;
    int i, zero = 1;

    CHECK(p != NULL && ((ULONG_PTR)p & 7) == 0);
    CHECK(((ULONG_PTR)raw & 7) == 4);
    CHECK(((~handle) & 0xfffffff8UL) == bits);
    for (i = 0; p && i < 100; ++i)
        zero &= p[i] == 0;
    CHECK(zero);

    other = allocPool(NonPagedPool, 1);
    otherRaw = lastHeapAllocation;
    CHECK(other != NULL && ((ULONG_PTR)other & 7) == 0);
    forgets = 0;
    freePool(p);
    CHECK(lastHeapFree == raw);
    /* The held mutexes in the block, as long as it was asked for, before it goes. */
    CHECK(forgets == 1 && forgotten == p && forgottenBytes == 100);
    freeTag(other, 0x4b57);
    CHECK(forgets == 2 && forgotten == other && forgottenBytes == 1);
    CHECK(lastHeapFree == otherRaw);

    p = allocQuotaTag(PagedPool, 16, 0x4b57);
    raw = lastHeapAllocation;
    CHECK(p != NULL && ((ULONG_PTR)p & 7) == 0);
    freeTag(p, 0x4b57);
    CHECK(lastHeapFree == raw);

    foreign = WkPlatAllocate(32);
    forgets = 0;
    freePool(foreign);
    CHECK(!forgets);                    /* a block of unknown length */
    CHECK(lastHeapFree == foreign);
    foreign = WkPlatAllocate(32);
    freeTag(foreign, 0x4b57);
    CHECK(lastHeapFree == foreign);

    frees = heapFrees;
    freePool(NULL);
    freeTag(NULL, 0x4b57);
    CHECK(heapFrees == frees);

    attempts = heapAttempts;
    failPool = 3;
    CHECK(WkPoolAllocate(0) == NULL);
    CHECK(WkPoolAllocate(0x7fffffffUL) == NULL);
    CHECK(WkPoolAllocate((SIZE_T)-1) == NULL);
    CHECK(heapAttempts == attempts && failPool == 3);
    failPool = 1;
    CHECK(allocTag(NonPagedPool, 16, 0x4b57) == NULL);
    CHECK(heapAttempts == attempts + 1 && failPool == 0);
    CHECK(liveBlocks == 0 && disableDepth == 0);
}

static void testPriorityPool(void)
{
    typedef PVOID (NTAPI *ALLOC)(POOL_TYPE, SIZE_T, ULONG, ULONG);
    typedef VOID (NTAPI *FREE_TAG)(PVOID, ULONG);
    ALLOC alloc = (ALLOC)WkMemoryApproximateExports[1].Address;
    FREE_TAG release = (FREE_TAG)find("ExFreePoolWithTag");
    FREE_POOL releaseAny = (FREE_POOL)find("ExFreePool");
    ULONG tag = 0x504f4f4c;
    PVOID p;

    CHECK(!strcmp(WkMemoryApproximateExports[1].Name, "ExAllocatePoolWithTagPriority"));
    lockablePages = 16;
    CHECK(!alloc(NonPagedPool, 16, tag, 0));
    p = alloc(NonPagedPool, 16, tag, 16);
    CHECK(p && liveBlocks == 1);
    release(p, tag + 1);
    CHECK(liveBlocks == 1);
    release(p, tag);
    CHECK(liveBlocks == 0);
    lockablePages = 4;
    CHECK(!alloc(NonPagedPool, 16, tag, 16));
    lockablePages = 0;
    p = alloc(NonPagedPool, 4095, tag, 40);
    CHECK(p && ((ULONG_PTR)p & 4095) <= 1);
    releaseAny(p);
    p = alloc(NonPagedPool, 4096, tag, 41);
    CHECK(p && !((ULONG_PTR)p & 4095));
    releaseAny(p);
    CHECK(!alloc(NonPagedPool, 16, tag, 1));
    CHECK(!alloc(NonPagedPool, (SIZE_T)-1, tag, 32));
    WkIrql = DISPATCH_LEVEL;
    CHECK(!alloc(PagedPool, 16, tag, 32));
    WkIrql = PASSIVE_LEVEL;
    failPool = 1;
    CHECK(!alloc((POOL_TYPE)16, 16, tag, 32) && poolRaises == 0);
    exceptionActive = 1;
    failPool = 1;
    CHECK(!alloc((POOL_TYPE)16, 16, tag, 32) && poolRaises == 1);
    CHECK(!alloc((POOL_TYPE)16, 16, tag, 0) && poolRaises == 2);
    exceptionActive = 0;
    lockablePages = 128;
    CHECK(!liveBlocks);
}

/* The DDK's zone layout and its two macros, as a driver's code has them. */
typedef struct _SINGLE { struct _SINGLE *Next; } SINGLE;
typedef struct { SINGLE SegmentList; PVOID Reserved; } ZONE_SEGMENT;
typedef struct { SINGLE FreeList; SINGLE SegmentList; ULONG BlockSize; ULONG TotalSegmentSize; } ZONE;
static PVOID fromZone(ZONE *z)
{
    PVOID b = z->FreeList.Next;
    if (z->FreeList.Next) z->FreeList.Next = z->FreeList.Next->Next;
    return b;
}
static void toZone(ZONE *z, PVOID b) { ((SINGLE *)b)->Next = z->FreeList.Next; z->FreeList.Next = b; }

static void testZones(void)
{
    typedef NTSTATUS (*INIT_ZONE)(ZONE *, ULONG, PVOID, ULONG);
    typedef NTSTATUS (*EXTEND_ZONE)(ZONE *, PVOID, ULONG);
    typedef NTSTATUS (*EXTEND_ZONE_LOCKED)(ZONE *, PVOID, ULONG, PVOID);
    INIT_ZONE init = (INIT_ZONE)find("ExInitializeZone");
    EXTEND_ZONE extend = (EXTEND_ZONE)find("ExExtendZone");
    EXTEND_ZONE_LOCKED extendLocked = (EXTEND_ZONE_LOCKED)find("ExInterlockedExtendZone");
    static ULONGLONG one[16], two[8], three[6];      /* 8-byte aligned */
    ZONE z;
    ZONE_SEGMENT seg;
    const ULONG H = sizeof(ZONE_SEGMENT), N1 = (sizeof(one) - H) / 24, N2 = (sizeof(two) - H) / 24;
    ULONG_PTR lock = 0;
    ULONG savedVersion = vmmVersion;
    PUCHAR first = (PUCHAR)one + sizeof(ZONE_SEGMENT), b;
    int n;
    /* 128 bytes, 24-byte blocks: the header and as many blocks as follow it
     * whole (on x86 an 8-byte header and five blocks), the last carved first
     * out of the free list. */
    CHECK(init(&z, 24, one, sizeof(one)) == STATUS_SUCCESS);
    CHECK(z.BlockSize == 24 && z.TotalSegmentSize == H + N1 * 24 && z.SegmentList.Next == (SINGLE *)one);
    memcpy(&seg, one, sizeof(seg));
    CHECK(seg.SegmentList.Next == NULL && seg.Reserved == NULL);
    CHECK((PUCHAR)z.FreeList.Next == first + (N1 - 1) * 24);
    for (n = 0; (b = fromZone(&z)) != NULL; ++n) CHECK(b >= first && b < (PUCHAR)one + sizeof(one) && (b - first) % 24 == 0);
    CHECK(n == (int)N1 && z.FreeList.Next == NULL);
    toZone(&z, first);
    CHECK(fromZone(&z) == first && !fromZone(&z));
    /* Extended: the new segment first on its list, its blocks on the free
     * list, the total grown by what they and the header take. */
    CHECK(extend(&z, two, sizeof(two)) == STATUS_SUCCESS);
    memcpy(&seg, two, sizeof(seg));
    CHECK(z.SegmentList.Next == (SINGLE *)two && seg.SegmentList.Next == (SINGLE *)one);
    CHECK(z.TotalSegmentSize == H + N1 * 24 + H + N2 * 24);
    for (n = 0; fromZone(&z); ++n) ;
    CHECK(n == (int)N2);
    CHECK(extendLocked(&z, three, sizeof(three), &lock) == STATUS_SUCCESS && z.TotalSegmentSize == 3 * H + (N1 + N2 + 1) * 24);
    for (n = 0; fromZone(&z); ++n) ;
    CHECK(n == 1);
    /* Refused: a segment or block size not 8-byte aligned, a block
     * larger than the segment, a block size of 0; the zone untouched. */
    CHECK(init(&z, 1, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 12, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 24, (PUCHAR)one + 4, 64) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 200, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 0, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(extend(&z, (PUCHAR)two + 4, 32) == STATUS_UNSUCCESSFUL && z.TotalSegmentSize == 3 * H + (N1 + N2 + 1) * 24);
    CHECK(init(&z, 24, one, H + 24 + 7) == STATUS_INVALID_PARAMETER);
    /* A valid segment that fits its header but has no whole block is empty. */
    CHECK(init(&z, 64, one, 64) == STATUS_SUCCESS && z.TotalSegmentSize == H && !z.FreeList.Next);
    CHECK(init(&z, 8, one, H) == STATUS_SUCCESS && z.TotalSegmentSize == H && !z.FreeList.Next);
    CHECK(init(&z, 8, one, 0) == STATUS_INVALID_PARAMETER);
    CHECK(extend(&z, two, H - 1) == STATUS_UNSUCCESSFUL && z.TotalSegmentSize == H);
    {
        ULONG total = z.TotalSegmentSize;
        z.BlockSize = 24;
        z.TotalSegmentSize = 0xFFFFFFF8UL;
        CHECK(extend(&z, three, sizeof(three)) == STATUS_UNSUCCESSFUL && z.TotalSegmentSize == 0xFFFFFFF8UL && z.SegmentList.Next == (SINGLE *)one);
        z.TotalSegmentSize = total;
    }
    z.BlockSize = 64;
    CHECK(extend(&z, three, sizeof(three)) == STATUS_UNSUCCESSFUL && z.SegmentList.Next == (SINGLE *)one);
    for (vmmVersion = 0x0400; vmmVersion <= 0x0403; vmmVersion += 3) {
        CHECK(init(&z, 24, one, H + 31) == STATUS_SUCCESS && z.TotalSegmentSize == H + 24);
        CHECK(extendLocked(&z, two, 31, &lock) == STATUS_UNSUCCESSFUL);
        CHECK(extendLocked(&z, (PUCHAR)two + 4, 32, &lock) == STATUS_UNSUCCESSFUL);
        CHECK(z.TotalSegmentSize == H + 24 && z.SegmentList.Next == (SINGLE *)one);
        CHECK(init(&z, 64, one, 64) == STATUS_SUCCESS && z.TotalSegmentSize == H);
        CHECK(extendLocked(&z, two, 64, &lock) == STATUS_SUCCESS);
        CHECK(z.TotalSegmentSize == 2 * H && !z.FreeList.Next && z.SegmentList.Next == (SINGLE *)two);
        CHECK(disableDepth == 0);
    }
    vmmVersion = savedVersion;
}

static void testContiguous(void)
{
    CONTIG contig = (CONTIG)find("MmAllocateContiguousMemory");
    CONTIG_CACHE contigCache = (CONTIG_CACHE)find("MmAllocateContiguousMemorySpecifyCache");
    CONTIG_FREE contigFree = (CONTIG_FREE)find("MmFreeContiguousMemory");
    CONTIG_FREE_CACHE contigFreeCache = (CONTIG_FREE_CACHE)find("MmFreeContiguousMemorySpecifyCache");
    ULONG physical = 0, frame = 0, before;
    PVOID a, b, c;

    a = WkContiguousAllocate(3 * 4096 + 1, 0xffffffffUL, &physical);
    CHECK(a && lastHighestPage == 0xfffff && lastAlign == 1);
    CHECK(WkPlatPageFrame(a, &frame) && physical == frame << 12);
    b = WkContiguousAllocate(4096, 0x00ffffffUL, NULL);
    CHECK(b && lastHighestPage == 0xfff);
    c = WkContiguousAllocate(4096, 0x01000800UL, NULL);   /* a limit inside a page */
    CHECK(c && lastHighestPage == 0xfff);
    WkContiguousFree(b);
    WkContiguousFree(c);

    before = contigBase;
    contigBase = 0x2000;                                  /* nothing left below 16 MB */
    CHECK(WkContiguousAllocate(4096, 0x00ffffffUL, NULL) == NULL);
    CHECK(liveContiguous == 1);
    contigBase = before;

    b = contig(8192, pa(0x100000000LL));                  /* 4 GB or more: no limit below it */
    CHECK(b && lastHighestPage == 0xfffff);
    contigFree(b);
    b = contig(8192, pa(-1));
    CHECK(b && lastHighestPage == 0xfffff);
    contigFree(b);

    CHECK(contigCache(4096, pa(0x7fff0000LL), pa(0x7ffeffffLL), pa(0), MmCached) == NULL);
    CHECK(contigCache(4096, pa(0x100000000LL), pa(0xffffffffLL), pa(0), MmCached) == NULL);
    CHECK(contigCache(8192, pa(0), pa(-1), pa(4096), MmCached) == NULL);
    CHECK(contigCache(4096, pa(0), pa(-1), pa(0x3000), MmCached) == NULL);
    contigBase = 0x30f;                                   /* first block crosses 0x310000 */
    b = contigCache(8192, pa(0), pa(-1), pa(0x10000), MmCached);
    CHECK(b && lastAlign == 2 && WvMmGetPhysicalAddress(b).QuadPart == 0x312000);
    contigFreeCache(b, 8192, MmCached);
    b = contigCache(8192, pa(0x400001), pa(0x403fff), pa(0), MmCached);
    CHECK(b && WvMmGetPhysicalAddress(b).QuadPart == 0x401000);
    contigFree(b);                                       /* the documented cached free */
    contigBase = 0xfffff;
    b = contigCache(4096, pa(0xfffff000LL), pa(0x100000000LL), pa(0x100000000LL), MmCached);
    CHECK(b && WvMmGetPhysicalAddress(b).QuadPart == 0xfffff000LL);
    contigFreeCache(b, 4096, MmCached);
    CHECK(contigCache(8192, pa(0xfffff000LL), pa(-1), pa(0), MmCached) == NULL);
    contigBase = 0;
    b = contigCache(1, pa(0), pa(0xfff), pa(1), MmCached);
    CHECK(b && WvMmGetPhysicalAddress(b).QuadPart == 0);
    contigFreeCache(b, 1, MmCached);
    CHECK(liveContiguous == 1);

    CHECK(contigCache(8192, pa(0), pa(-1), pa(0), MmNonCached) == NULL);
    CHECK(contigCache(8192, pa(0), pa(-1), pa(0), MmWriteCombined) == NULL);
    CHECK(liveContiguous == 1);
    b = contigCache(4096, pa(0), pa(-1), pa(0), MmCached);
    CHECK(b != NULL && liveContiguous == 2);
    contigFreeCache(b, 4096, MmWriteCombined);
    CHECK(liveContiguous == 2);
    contigFreeCache(b, 1, MmCached);
    CHECK(liveContiguous == 2);
    contigFreeCache(a, 3 * 4096 + 1, MmCached);            /* plain contiguous allocation */
    CHECK(liveContiguous == 2);
    c = WkPoolAllocate(4096);
    contigFreeCache(c, 4096, MmCached);                    /* foreign mapping */
    CHECK(liveBlocks == 1 && liveContiguous == 2);
    WkPoolFree(c);
    contigFreeCache(b, 4096, MmCached);
    CHECK(liveContiguous == 1);
    contigFreeCache(b, 4096, MmCached);
    CHECK(liveContiguous == 1);

    failPages = 1;
    CHECK(WkContiguousAllocate(4096, 0xffffffffUL, NULL) == NULL);
    CHECK(WkContiguousAllocate(0, 0xffffffffUL, NULL) == NULL);
    CHECK(WkContiguousAllocate(4096, 0x800, NULL) == NULL);

    before = debugCount;
    WkContiguousFree((PVOID)0x1234);
    CHECK(debugCount == before + 1);
    WkContiguousFree(a);
    CHECK(liveContiguous == 0);
}

static void testContiguousOwnership(void)
{
    CONTIG allocate = (CONTIG)find("MmAllocateContiguousMemory");
    CONTIG_CACHE allocateCache = (CONTIG_CACHE)find("MmAllocateContiguousMemorySpecifyCache");
    CONTIG_FREE release = (CONTIG_FREE)find("MmFreeContiguousMemory");
    CONTIG_FREE_CACHE releaseCache = (CONTIG_FREE_CACHE)find("MmFreeContiguousMemorySpecifyCache");
    MAP_IO mapIo = (MAP_IO)find("MmMapIoSpace");
    UNMAP_IO unmapIo = (UNMAP_IO)find("MmUnmapIoSpace");
    VALID valid = (VALID)find("MmIsAddressValid");
    VALID nonPaged = (VALID)WkMemoryApproximateExports[0].Address;
    PUCHAR owned, pool;
    PVOID foreign;
    ULONG savedBase = contigBase;

    CHECK(!strcmp(WkMemoryApproximateExports[0].Name, "MmIsNonPagedSystemAddressValid"));
    gapInContiguous = 1;
    CHECK(allocate(8192, pa(0xffffff)) == NULL && liveContiguous == 0);
    gapInContiguous = 0;
    missingContiguousPage = 1;
    CHECK(allocate(8192, pa(0xffffff)) == NULL && liveContiguous == 0);
    missingContiguousPage = 0;
    CHECK(allocate((SIZE_T)-1, pa(-1)) == NULL && liveContiguous == 0);
    contigBase = 0xfffff;
    CHECK(allocate(8192, pa(0x100000000LL)) == NULL && liveContiguous == 0);

    contigBase = 0;
    owned = allocate(4097, pa(0x1fff));
    CHECK(owned && WvMmGetPhysicalAddress(owned).QuadPart == 0 && valid(owned));
    if (!owned) goto restore;
    CHECK(WvMmGetPhysicalAddress(owned + 4096).QuadPart == 4096);
    CHECK(nonPaged(owned) && nonPaged(owned + 4096));
    CHECK(!nonPaged(owned + 4097) && !nonPaged(NULL));
    pool = WkPoolAllocate(4096);
    CHECK(pool && valid(pool) && !nonPaged(pool));
    foreign = mapIo(pa(0x2000000), 4096, MmCached);
    CHECK(foreign && !nonPaged(foreign));
    release(foreign);
    CHECK(liveContiguous == 1 && valid(owned) && nonPaged(owned));
    if (foreign) unmapIo(foreign, 4096);
    release(owned + 1);
    CHECK(liveContiguous == 1 && nonPaged(owned));
    WkPoolFree(pool);
    release(owned);
    CHECK(liveContiguous == 0 && !nonPaged(owned));

    owned = allocateCache(4096, pa(0), pa(0xffffff), pa(0), MmCached);
    CHECK(owned && nonPaged(owned));
    releaseCache(owned, 4096, MmNonCached);
    CHECK(liveContiguous == 1 && nonPaged(owned)); /* cache attributes */
    releaseCache(owned, 4096, MmCached);
    CHECK(liveContiguous == 0 && !nonPaged(owned));
restore:
    contigBase = savedBase;
}

static void testWin95ContiguousLimits(ULONG version)
{
    CONTIG allocate = (CONTIG)find("MmAllocateContiguousMemory");
    CONTIG_FREE release = (CONTIG_FREE)find("MmFreeContiguousMemory");
    VALID nonPaged = (VALID)WkMemoryApproximateExports[0].Address;
    PVOID blocks[65];
    ULONG i, savedBase = contigBase;
    vmmVersion = version;
    contigBase = 0x200;
    for (i = 0; i < 65; ++i) {
        blocks[i] = allocate(4096, pa(-1));
        CHECK(blocks[i] && nonPaged(blocks[i]));
    }
    CHECK(liveContiguous == 65);
    for (i = 0; i < 65; ++i) release(blocks[i]);
    CHECK(!liveContiguous && !liveBlocks);
    failPages = 1;
    CHECK(!allocate(64 * 1024 * 1024 + 1, pa(-1)));
    CHECK(!failPages && lastContiguousPages == 16385 && !liveBlocks);
    failPages = 0;
    failPool = 1;
    CHECK(!allocate(4096, pa(-1)) && !liveContiguous && !liveBlocks);
    CHECK(!failPool);
    failPool = 0;
    vmmVersion = 0x030a;
    contigBase = savedBase;
}

static void testAddresses(void)
{
    MAP_IO mapIo = (MAP_IO)find("MmMapIoSpace");
    UNMAP_IO unmapIo = (UNMAP_IO)find("MmUnmapIoSpace");
    VALID valid = (VALID)find("MmIsAddressValid");
    PUCHAR p = WkPoolAllocate(64);
    ULONG frame = 0;
    PHYSICAL_ADDRESS physical;
    PUCHAR linear, crossing;

    WkPlatPageFrame(p, &frame);
    physical = WvMmGetPhysicalAddress(p + 5);
    CHECK(physical.HighPart == 0 && physical.LowPart == ((frame << 12) | (ULONG)(((uintptr_t)p + 5) & 4095)));
    CHECK(WvMmGetPhysicalAddress((PVOID)0x1000).QuadPart == 0);
    CHECK(valid(p) && !valid((PVOID)0x1000));
    WkPoolFree(p);

    failPool = 1;
    linear = mapIo(pa(0xfebf1234LL), 0x10, MmNonCached);
    CHECK(linear != NULL && failPool && !Wk600IoSpaceActive(pa(0xfebf1234LL), 1));
    unmapIo(linear, 0x10);
    CHECK(failPool && !liveBlocks);

    /* A rounded span of 4 GB cannot be passed to the 32-bit mapper. */
    lastMapPhysical = 0x12345000;
    CHECK(mapIo(pa(0x123), 0xfffffeddUL, MmNonCached) == NULL);
    CHECK(lastMapPhysical == 0x12345000);
    wdmLevel = WK_WDM_IMPLEMENTED_600;
    CHECK(mapIo(pa(0xfebf1234LL), 0x10, MmNonCached) == NULL && !failPool);
    linear = mapIo(pa(0xfebf1234LL), 0x10, MmNonCached);
    CHECK(lastMapPhysical == 0xfebf1000UL && lastMapBytes == 0x1000);
    CHECK(linear == (PUCHAR)(uintptr_t)(0x40000000ULL + 0xfebf1234ULL));
    crossing = mapIo(pa(0xfebf1ff0LL), 0x20, MmNonCached);
    CHECK(lastMapPhysical == 0xfebf1000UL && lastMapBytes == 0x2000);
    CHECK(Wk600IoSpaceActive(pa(0xfebf1233LL), 2));
    CHECK(!Wk600IoSpaceActive(pa(0xfebf1244LL), 1));
    CHECK(Wk600IoSpaceActive(pa(0xfebf2000LL), 1));
    CHECK(!Wk600IoSpaceActive(pa(0x1febf1234LL), 1));
    CHECK(!Wk600IoSpaceActive(pa(0xfebf1234LL), 0));
    CHECK(mapIo(pa(0xfebf1234LL), 0x10, MmNonCached) == linear);
    unmapIo(linear, 0x10);
    CHECK(Wk600IoSpaceActive(pa(0xfebf1234LL), 1));
    unmapIo(linear, 0x10);
    CHECK(!Wk600IoSpaceActive(pa(0xfebf1234LL), 1));
    unmapIo(crossing, 0x20);
    CHECK(!Wk600IoSpaceActive(pa(0xfebf2000LL), 1));
    CHECK(mapIo(pa(0x1febf1000LL), 0x10, MmNonCached) == NULL);   /* high part */
    CHECK(mapIo(pa(0xfffff000LL), 0x2000, MmNonCached) == NULL);  /* past 4 GB */
    linear = mapIo(pa(0xffffffffLL), 1, MmNonCached);
    CHECK(lastMapPhysical == 0xfffff000UL && lastMapBytes == 0x1000);
    CHECK(linear == (PUCHAR)(uintptr_t)(0x40000000ULL + 0xffffffffULL));
    unmapIo(linear, 1);
    CHECK(mapIo(pa(0xffffffffLL), 2, MmNonCached) == NULL);
    CHECK(mapIo(pa(0x1fff), 0xffffffffUL, MmNonCached) == NULL);
    /* At either host width, the unchecked page rounding can wrap to one page. */
    CHECK(mapIo(pa(0x1fff), (SIZE_T)-1, MmNonCached) == NULL);
    CHECK(mapIo(pa(0xfebf1000LL), 1, (MEMORY_CACHING_TYPE)0xff) == NULL);
    CHECK(mapIo(pa(0xfebf1000LL), 1, (MEMORY_CACHING_TYPE)-1) == NULL);
    CHECK(mapIo(pa(0xfebf1000LL), 0, MmNonCached) == NULL);
    linear = mapIo(pa(0xfebf1000LL), 1, MmWriteCombined);
    CHECK(lastMapPhysical == 0xfebf1000UL && lastMapBytes == 0x1000);
    CHECK(linear == (PUCHAR)(uintptr_t)(0x40000000ULL + 0xfebf1000ULL));
    unmapIo(linear, 1);
    wdmLevel = WK_WDM_IMPLEMENTED;
    {
        ULONG before = mapPhysicalCalls;
        unmapIo(crossing, 0x20);
        CHECK(mapIo(pa(0xfebf1ff0LL), 0x20, MmNonCached) == crossing);
        CHECK(mapPhysicalCalls == before + 1);
    }
}

static void testIoMappings(ULONG version, PHYSICAL_ADDRESS first)
{
    MAP_IO mapIo = (MAP_IO)find("MmMapIoSpace");
    UNMAP_IO unmapIo = (UNMAP_IO)find("MmUnmapIoSpace");
    PUCHAR linear, other;
    ULONG frame, baseFrame = first.LowPart >> 12;
    ULONG physicalCalls = mapPhysicalCalls;
    ULONG reserves = reserveCalls, commits = commitCalls;
    ULONG decommits = decommitCalls, releases = releaseCalls;

    vmmVersion = version;
    CHECK(!mapIo(pa(0x100000000LL), 1, MmNonCached));
    CHECK(!mapIo(pa(0xfffffff0LL), 17, MmNonCached));
    CHECK(!mapIo(pa(0x123), 0xfffffeddUL, MmNonCached));  /* rounded length is 4 GB */
    CHECK(!mapIo(first, 0, MmNonCached));
    CHECK(reserveCalls == reserves && commitCalls == commits && liveBlocks == 0);

    failPool = 1;
    CHECK(!mapIo(first, 32, MmNonCached));
    passPool = 1;
    failPool = 1;
    CHECK(!mapIo(first, 32, MmNonCached));
    CHECK(reserveCalls == reserves && liveBlocks == 0);

    failCommitAt = 2;
    CHECK(!mapIo(first, 32, MmNonCached));
    failCommitAt = 0;
    CHECK(reserveCalls == reserves + 1 && commitCalls == commits + 1);
    CHECK(decommitCalls == decommits + 1 && releaseCalls == releases + 1);
    CHECK(!liveReserved && !liveCommitted && !liveBlocks);
    CHECK(!Wk600IoSpaceActive(first, 32));

    linear = mapIo(first, 32, MmNonCached);
    CHECK(linear && ((uintptr_t)linear & 0xfff) == 0xff0);
    CHECK(lastCommitCount == 2 && lastCommitFrames[0] == baseFrame &&
          lastCommitFrames[1] == baseFrame + 1);
    CHECK(WkPlatPageFrame(linear, &frame) && frame == baseFrame);
    CHECK(WkPlatPageFrame(linear + 16, &frame) && frame == baseFrame + 1);
    CHECK(Wk600IoSpaceActive(first, 32));

    other = mapIo(first, 32, MmNonCached);
    CHECK(other && other != linear && liveReserved == 2 && liveCommitted == 4);
    unmapIo((PVOID)(uintptr_t)0x1000, 32);
    unmapIo(linear + 1, 32);
    unmapIo(linear, 31);
    CHECK(decommitCalls == decommits + 1 && releaseCalls == releases + 1);
    unmapIo(linear, 32);
    unmapIo(linear, 32);
    CHECK(decommitCalls == decommits + 2 && releaseCalls == releases + 2);
    CHECK(liveReserved == 1 && liveCommitted == 2 && Wk600IoSpaceActive(first, 32));
    unmapIo(other, 32);
    CHECK(!Wk600IoSpaceActive(first, 32));

    linear = mapIo(first, 32, MmWriteCombined);
    CHECK(linear && liveReserved == 1 && liveCommitted == 2);
    unmapIo(linear, 32);
    linear = mapIo(pa(0xffffffffLL), 1, MmNonCached);
    CHECK(linear && lastCommitCount == 1 && lastCommitFrames[0] == 0xfffff);
    unmapIo(linear, 1);
    CHECK(reserveCalls == reserves + 5 && commitCalls == commits + 5);
    CHECK(decommitCalls == decommits + 5 && releaseCalls == releases + 5);
    CHECK(!liveReserved && !liveCommitted && !liveBlocks && disableDepth == 0);
    CHECK(mapPhysicalCalls == physicalCalls);
    vmmVersion = 0x030a;
}

static void testReversibleIo(void)
{
    MAP_IO map = (MAP_IO)find("MmMapIoSpace");
    UNMAP_IO unmap = (UNMAP_IO)find("MmUnmapIoSpace");
    PHYSICAL_ADDRESS physical = pa(0xfebf1ff0LL);
    PUCHAR address;
    memoryPlatform = 1;
    CHECK(!map(physical, 0x20, (MEMORY_CACHING_TYPE)5));
    CHECK(!map(physical, 0x20, (MEMORY_CACHING_TYPE)6));
    CHECK(!map(physical, 0, MmCached));
    CHECK(!map(physical, (SIZE_T)-1, MmCached));
    CHECK(!map(pa(0xfffffff0LL), 0x20, MmCached));
    CHECK(!map(pa(0x100000000LL), 1, MmCached));
    failPool = 1;
    CHECK(!map(physical, 0x20, MmCached));
    failReserve = 1;
    CHECK(!map(physical, 0x20, MmCached));
    failReserve = 0;
    commitFails = 1;
    CHECK(!map(physical, 0x20, MmCached));
    commitFails = 0;
    ioLockFails = 1;
    CHECK(!map(physical, 0x20, MmCached));
    ioLockFails = 0;
    ioWrongCache = 1;
    CHECK(!map(physical, 0x20, MmCached));
    ioWrongCache = 0;
    CHECK(!ioReserved && !ioCommitted && !ioLocked && !liveBlocks);
    address = map(physical, 0x20, (MEMORY_CACHING_TYPE)0x103);
    CHECK(address == (PUCHAR)(ULONG_PTR)(ioBase + 0xff0) && ioCommitted == 2 && ioLocked == 2);
    CHECK(!map(physical, 0x20, MmNonCached));  /* Cannot create a conflicting alias. */
    unmap(address, 0x10);
    unmap(address + 1, 0x20);
    ioUnlockFails = 1;
    unmap(address, 0x20);
    CHECK(ioReserved == 2 && ioCommitted == 2 && ioLocked == 2 && liveBlocks == 1);
    ioUnlockFails = 0;
    unmap(address, 0x20);
    unmap(address, 0x20);
    CHECK(!ioReserved && !ioCommitted && !ioLocked && !liveBlocks);
    memoryPlatform = 2;

}

static void testMdls(void)
{
    SIZE_MDL sizeOfMdl = (SIZE_MDL)find("MmSizeOfMdl");
    PARTIAL partial = (PARTIAL)find("IoBuildPartialMdl");
    PROBE probe = (PROBE)find("MmProbeAndLockPages");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    MAP_LOCKED mapLocked = (MAP_LOCKED)find("MmMapLockedPages");
    MAP_LOCKED_CACHE mapLockedCache = (MAP_LOCKED_CACHE)find("MmMapLockedPagesSpecifyCache");
    UNMAP_LOCKED unmapLocked = (UNMAP_LOCKED)find("MmUnmapLockedPages");
    PUCHAR buffer, va, mapped;
    PMDL source, target, plain, part, m1, m2, m3, m4;
    PPFN_NUMBER frames;
    ULONG frame, i, before;
    IRP irp;
    int gaps = 0;

    buffer = WkPoolAllocate(5 * 4096);
    va = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095) + 0x18;
    CHECK(sizeOfMdl(va, 0x1000) == sizeof(MDL) + 2 * sizeof(PFN_NUMBER));

    source = WvIoAllocateMdl(va, 3 * 4096, FALSE, FALSE, NULL);
    CHECK(source && source->ByteOffset == 0x18 && source->ByteCount == 3 * 4096);
    CHECK(source->StartVa == va - 0x18 && source->Size == (CSHORT)(sizeof(MDL) + 4 * sizeof(PFN_NUMBER)));
    {
        static const ULONG versions[] = { 0x0400, 0x0403, 0x030a };
        unsigned versionIndex;
        for (versionIndex = 0; versionIndex < sizeof(versions) / sizeof(versions[0]); ++versionIndex) {
            vmmVersion = versions[versionIndex];
            source->Process = (PVOID)1;
            WvMmBuildMdlForNonPagedPool(source);
            CHECK(source->Process == (vmmVersion == 0x030a ? (PVOID)1 : NULL));
        }
    }
    source->Process = NULL;
    frames = (PPFN_NUMBER)(source + 1);
    for (i = 0; i < 4; ++i) {
        CHECK(WkPlatPageFrame(va - 0x18 + i * 4096, &frame) && frames[i] == frame);
        if (i && frames[i] != frames[i - 1] + 1)
            ++gaps;
    }
    CHECK(gaps > 0);                                      /* the model gave a scattered buffer */
    CHECK((source->MdlFlags & MDL_SOURCE_IS_NONPAGED_POOL) && source->MappedSystemVa == va);
    CHECK(mapLocked(source, 0) == va && liveMapped == 0);

    target = WvIoAllocateMdl(va, 3 * 4096, FALSE, FALSE, NULL);
    partial(source, target, va + 0x1f00, 0x200);
    CHECK(target->ByteOffset == ((0x18 + 0x1f00) & 4095) && target->ByteCount == 0x200);
    CHECK(((PPFN_NUMBER)(target + 1))[0] == frames[1] && ((PPFN_NUMBER)(target + 1))[1] == frames[2]);
    CHECK((target->MdlFlags & (MDL_PARTIAL | MDL_PARENT_MAPPED_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) ==
          (MDL_PARTIAL | MDL_PARENT_MAPPED_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL));
    CHECK(target->MappedSystemVa == va + 0x1f00 && mapLocked(target, 0) == va + 0x1f00 && liveMapped == 0);
    partial(source, target, va + 0x100, 0);               /* the rest of the source */
    CHECK(target->ByteCount == 3 * 4096 - 0x100 && ((PPFN_NUMBER)(target + 1))[3] == frames[3]);
    before = debugCount;
    partial(source, target, va + 0x2000, 0x2000);         /* beyond the source */
    CHECK(debugCount == before + 1 && target->ByteCount == 3 * 4096 - 0x100);

    plain = WvIoAllocateMdl(va, 3 * 4096, FALSE, FALSE, NULL);
    probe(plain, 0, IoWriteAccess);
    CHECK((plain->MdlFlags & (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION)) == (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION));
    CHECK(lastLockDirty);                                 /* a device writes these pages: PAGEMARKDIRTY */
    CHECK(lockedPages == 4);                              /* locked through the platform */
    for (i = 0; i < 4; ++i)
        CHECK(((PPFN_NUMBER)(plain + 1))[i] == frames[i]);
    mapped = mapLocked(plain, 0);
    CHECK(mapped && liveMapped == 1 && lastMapCount == 4 && ((uintptr_t)mapped & 4095) == 0x18);
    for (i = 0; i < 4; ++i)
        CHECK(lastMapFrames[i] == frames[i]);
    CHECK(plain->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA);
    CHECK(mapLockedCache(plain, 0, MmCached, NULL, 0, 0) == mapped && liveMapped == 1);
    unmapLocked(mapped, plain);
    CHECK(liveMapped == 0 && !(plain->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && plain->MappedSystemVa == NULL);
    unmapLocked(va, plain);                               /* nothing of ours to unmap */
    CHECK(liveMapped == 0);

    part = WvIoAllocateMdl(va, 4096, FALSE, FALSE, NULL);
    partial(plain, part, va + 0x1000, 0x100);
    CHECK(part->MappedSystemVa == NULL && !(part->MdlFlags & MDL_PARENT_MAPPED_SYSTEM_VA));
    CHECK(part->MdlFlags & MDL_PAGES_LOCKED);
    mapped = mapLocked(part, 0);
    CHECK(mapped && (part->MdlFlags & MDL_PARTIAL_HAS_BEEN_MAPPED) && liveMapped == 1 && lastMapFrames[0] == frames[1]);
    WvIoFreeMdl(part);                                    /* unmaps what it mapped */
    CHECK(liveMapped == 0);

    mapLocked(plain, 0);
    unlock(plain);
    CHECK(liveMapped == 0 && !(plain->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 0);

    /* An unlocked MDL that was never built has no frames to map. */
    {
        PMDL bare = WvIoAllocateMdl(va, 4096, FALSE, FALSE, NULL);
        CHECK(mapLocked(bare, 0) == NULL && liveMapped == 0);
        WvIoFreeMdl(bare);
    }

    /* IoModifyAccess is written by a device too; IoReadAccess is not. */
    probe(plain, 0, IoModifyAccess);
    CHECK(lastLockDirty && (plain->MdlFlags & MDL_PAGES_LOCKED) && !(plain->MdlFlags & WK_MDL_LOCK_FAILED));
    unlock(plain);
    CHECK(lockedPages == 0);

    /* MmProbeAndLockProcessPages is the same lock, whatever the process. */
    {
        typedef VOID (*PROBE_PROCESS)(PMDL, PVOID, KPROCESSOR_MODE, LOCK_OPERATION);
        PROBE_PROCESS probeProcess = (PROBE_PROCESS)find("MmProbeAndLockProcessPages");
        PMDL processMdl = WvIoAllocateMdl(va, 0x1000, FALSE, FALSE, NULL);
        ULONG held = lockedPages;
        probeProcess(processMdl, &held, 0, IoWriteAccess);
        CHECK((processMdl->MdlFlags & MDL_PAGES_LOCKED) && (processMdl->MdlFlags & MDL_WRITE_OPERATION) && lockedPages > held &&
              (ULONG)((PPFN_NUMBER)(processMdl + 1))[0] == (ULONG)(WvMmGetPhysicalAddress(va).LowPart >> 12));
        unlock(processMdl);
        CHECK(lockedPages == held && !(processMdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION)));
        WvIoFreeMdl(processMdl);
    }

    /* A page that will not lock: no flag, no frames, nothing left locked,
     * and the MDL marked so that nothing maps it or gives it to a device. */
    unlockablePage = (void *)(((uintptr_t)va & ~(uintptr_t)4095) + 4096);
    before = debugCount;
    probe(plain, 0, IoReadAccess);
    CHECK(!lastLockDirty);
    CHECK(!(plain->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 0 && debugCount == before + 1);
    CHECK(plain->MdlFlags & WK_MDL_LOCK_FAILED);
    for (i = 0; i < 4; ++i)
        CHECK(((PPFN_NUMBER)(plain + 1))[i] == 0);
    CHECK(mapLocked(plain, 0) == NULL && liveMapped == 0);
    {
        PMDL failedPart = WvIoAllocateMdl(va, 4096, FALSE, FALSE, NULL);
        partial(plain, failedPart, va + 0x1000, 0x100);
        CHECK((failedPart->MdlFlags & WK_MDL_LOCK_FAILED) && mapLocked(failedPart, 0) == NULL);
        WvIoFreeMdl(failedPart);
    }
    unlockablePage = NULL;
    /* Locked, but a page the model has no frame for: unlocked again. */
    {
        PMDL stray = WvIoAllocateMdl((PVOID)(uintptr_t)0x7f000010, 16, FALSE, FALSE, NULL);
        before = debugCount;
        probe(stray, 0, IoReadAccess);
        CHECK(!(stray->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 0 && debugCount == before + 1 &&
              ((PPFN_NUMBER)(stray + 1))[0] == 0);
        WvIoFreeMdl(stray);
    }
    probe(plain, 0, IoReadAccess);
    CHECK((plain->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 4 && !(plain->MdlFlags & WK_MDL_LOCK_FAILED));
    unlock(plain);
    CHECK(lockedPages == 0);

    memset(&irp, 0, sizeof(irp));
    m1 = WvIoAllocateMdl(va, 16, FALSE, FALSE, &irp);
    m2 = WvIoAllocateMdl(va, 16, TRUE, FALSE, &irp);
    m3 = WvIoAllocateMdl(va, 16, TRUE, FALSE, &irp);
    CHECK(irp.MdlAddress == m1 && m1->Next == m2 && m2->Next == m3 && m3->Next == NULL);
    m4 = WvIoAllocateMdl(va, 16, FALSE, FALSE, &irp);
    CHECK(irp.MdlAddress == m4);

    CHECK(WvIoAllocateMdl(va, 0x7fffffffUL, FALSE, FALSE, NULL) == NULL);
    failPool = 1;
    CHECK(WvIoAllocateMdl(va, 16, FALSE, FALSE, NULL) == NULL);

    WvIoFreeMdl(m1); WvIoFreeMdl(m2); WvIoFreeMdl(m3); WvIoFreeMdl(m4);
    WvIoFreeMdl(source); WvIoFreeMdl(target); WvIoFreeMdl(plain);
    WvIoFreeMdl(NULL);
    WkPoolFree(buffer);
}

/* WDM 1.20's MDL names (design record 0040, section 3.6). */
typedef NTSTATUS (*ADVANCE)(PMDL, ULONG);
typedef PVOID (*ALLOC_MAPPING)(SIZE_T, ULONG);
typedef VOID (*FREE_MAPPING)(PVOID, ULONG);
typedef PVOID (*MAP_RESERVED)(PVOID, ULONG, PMDL, MEMORY_CACHING_TYPE);
typedef VOID (*UNMAP_RESERVED)(PVOID, ULONG, PMDL);
typedef PMDL (*PAGES_FOR_MDL)(PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, PHYSICAL_ADDRESS, SIZE_T);
typedef VOID (*FREE_PAGES)(PMDL);

/* MmAdvanceMdl: within a page, across pages, exactly to the end, past it;
 * each page's lock count after the advance and after MmUnlockPages; a
 * mapped MDL's mapping unmapped whole. */
/* Record 0029, section 3.12: a UserMode probe of a program's address is
 * served only from the running thread's user window, its frames those of
 * the range's alias, with no lock of its own; anything else fails as NT's
 * probe does. A system address keeps the plain lock. */
static void testUserWindow(void)
{
    PROBE probe = (PROBE)find("MmProbeAndLockPages");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    MAP_LOCKED mapLocked = (MAP_LOCKED)find("MmMapLockedPages");
    PUCHAR buffer = WkPoolAllocate(4 * 4096), alias, mapped;
    WK_USER_RANGE ranges[2];
    PMDL m;
    ULONG frame, before;
    alias = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095) + 0x123;
    ranges[0].User = 0x00500123UL;      /* a program's address, two pages */
    ranges[0].Bytes = 0x1000;
    ranges[0].Alias = (ULONG_PTR)alias;
    ranges[0].Write = TRUE;
    ranges[1].User = 0x00600000UL;
    ranges[1].Bytes = 0x100;
    ranges[1].Alias = (ULONG_PTR)alias;
    ranges[1].Write = FALSE;
    m = WvIoAllocateMdl((PVOID)0x00500200UL, 0xF00, FALSE, FALSE, NULL);
    /* No window: refused, nothing locked. */
    before = debugCount;
    probe(m, UserMode, IoReadAccess);
    CHECK((m->MdlFlags & WK_MDL_LOCK_FAILED) && !(m->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 0);
    CHECK(debugCount == before + 1 && mapLocked(m, 0) == NULL);
    CHECK(WkMemUserWindow(modelThread, ranges, 2));
    probe(m, UserMode, IoWriteAccess);
    CHECK((m->MdlFlags & (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION)) == (MDL_PAGES_LOCKED | MDL_WRITE_OPERATION));
    CHECK(!(m->MdlFlags & WK_MDL_LOCK_FAILED) && lockedPages == 0);
    CHECK(WkPlatPageFrame(alias + 0xdd, &frame) && ((PPFN_NUMBER)(m + 1))[0] == frame);
    CHECK(WkPlatPageFrame(alias + 0xdd + 0x1000, &frame) && ((PPFN_NUMBER)(m + 1))[1] == frame);
    mapped = mapLocked(m, 0);
    CHECK(mapped && ((uintptr_t)mapped & 4095) == 0x200 && liveMapped == 1);
    unlock(m);
    CHECK(liveMapped == 0 && !(m->MdlFlags & MDL_PAGES_LOCKED) && lockedPages == 0 && unlockedUnder == 0);
    CHECK(m->Process == NULL);
    /* Past the range, write into a read-only range, another thread: refused. */
    WvIoFreeMdl(m);
    m = WvIoAllocateMdl((PVOID)0x00500200UL, 0xF24, FALSE, FALSE, NULL);
    probe(m, UserMode, IoReadAccess);
    CHECK(m->MdlFlags & WK_MDL_LOCK_FAILED);
    WvIoFreeMdl(m);
    m = WvIoAllocateMdl((PVOID)0x00600010UL, 0x10, FALSE, FALSE, NULL);
    probe(m, UserMode, IoModifyAccess);
    CHECK(m->MdlFlags & WK_MDL_LOCK_FAILED);
    probe(m, UserMode, IoReadAccess);
    CHECK((m->MdlFlags & MDL_PAGES_LOCKED) && !(m->MdlFlags & WK_MDL_LOCK_FAILED));
    unlock(m);
    modelThread = (PVOID)2;
    probe(m, UserMode, IoReadAccess);
    CHECK(m->MdlFlags & WK_MDL_LOCK_FAILED);
    modelThread = (PVOID)1;
    /* Cleared: refused again. */
    CHECK(WkMemUserWindow(modelThread, NULL, 0));
    probe(m, UserMode, IoReadAccess);
    CHECK(m->MdlFlags & WK_MDL_LOCK_FAILED);
    WvIoFreeMdl(m);
    /* Eight windows at once, a ninth refused; a clear of none is harmless. */
    {
        ULONG i;
        for (i = 1; i <= WK_MEM_USER_WINDOWS; ++i) CHECK(WkMemUserWindow((PVOID)(uintptr_t)(0x100 + i), ranges, 1));
        CHECK(!WkMemUserWindow((PVOID)0x200, ranges, 1));
        CHECK(WkMemUserWindow((PVOID)0x200, NULL, 0));
        for (i = 1; i <= WK_MEM_USER_WINDOWS; ++i) CHECK(WkMemUserWindow((PVOID)(uintptr_t)(0x100 + i), NULL, 0));
    }
    WkPoolFree(buffer);
}

static void testAdvance(void)
{
    ADVANCE advance = (ADVANCE)find("MmAdvanceMdl");
    PROBE probe = (PROBE)find("MmProbeAndLockPages");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    PARTIAL partial = (PARTIAL)find("IoBuildPartialMdl");
    MAP_LOCKED mapLocked = (MAP_LOCKED)find("MmMapLockedPages");
    UNMAP_LOCKED unmapLocked = (UNMAP_LOCKED)find("MmUnmapLockedPages");
    PUCHAR buffer = WkPoolAllocate(7 * 4096), page0, va, mapped;
    PMDL m, part;
    PFN_NUMBER was[5];
    ULONG i;
    page0 = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095);
    va = page0 + 0x100;
    /* Five pages: 0x100 into the first, 0x4000 bytes. */
    m = WvIoAllocateMdl(va, 0x4000, FALSE, FALSE, NULL);
    probe(m, 0, IoWriteAccess);
    CHECK(lockedPages == 5);
    for (i = 0; i < 5; ++i) { was[i] = ((PPFN_NUMBER)(m + 1))[i]; CHECK(pageLockCount(page0 + i * 4096) == 1); }
    CHECK(advance(m, 0x200) == STATUS_SUCCESS);           /* within the first page */
    CHECK(m->StartVa == page0 && m->ByteOffset == 0x300 && m->ByteCount == 0x3e00 && lockedPages == 5);
    CHECK(((PPFN_NUMBER)(m + 1))[0] == was[0]);
    unlockPagesFails = 1;
    CHECK(advance(m, 0x1000) == STATUS_UNSUCCESSFUL);
    CHECK(m->StartVa == page0 && m->ByteOffset == 0x300 && m->ByteCount == 0x3e00 && lockedPages == 5);
    CHECK(((PPFN_NUMBER)(m + 1))[0] == was[0]);
    unlockPagesFails = 0;
    CHECK(advance(m, 0x1000) == STATUS_SUCCESS);          /* past the first page: it is unlocked */
    CHECK(m->StartVa == page0 + 4096 && m->ByteOffset == 0x300 && m->ByteCount == 0x2e00);
    CHECK(lockedPages == 4 && pageLockCount(page0) == 0 && pageLockCount(page0 + 4096) == 1);
    for (i = 0; i < 4; ++i) CHECK(((PPFN_NUMBER)(m + 1))[i] == was[i + 1]);
    CHECK(advance(m, 0x2100) == STATUS_SUCCESS);          /* two more whole pages */
    CHECK(m->StartVa == page0 + 3 * 4096 && m->ByteOffset == 0x400 && m->ByteCount == 0xd00 && lockedPages == 2);
    CHECK(((PPFN_NUMBER)(m + 1))[0] == was[3] && ((PPFN_NUMBER)(m + 1))[1] == was[4]);
    CHECK(advance(m, 0xd01) == STATUS_INVALID_PARAMETER_2);   /* past the end: nothing changed */
    CHECK(m->StartVa == page0 + 3 * 4096 && m->ByteOffset == 0x400 && m->ByteCount == 0xd00 && lockedPages == 2);
    unlock(m);                                            /* what is left, once */
    CHECK(lockedPages == 0 && unlockedUnder == 0);
    for (i = 0; i < 5; ++i) CHECK(pageLockCount(page0 + i * 4096) == 0);
    WvIoFreeMdl(m);

    /* The end itself is outside the legal span. Neither refusal nor a
     * zero advance may change the locks. */
    m = WvIoAllocateMdl(va, 0x1800, FALSE, FALSE, NULL);
    probe(m, 0, IoReadAccess);
    CHECK(lockedPages == 2);
    CHECK(advance(m, 0x1800) == STATUS_INVALID_PARAMETER_2 && m->ByteCount == 0x1800 && lockedPages == 2);
    CHECK(advance(m, 0) == STATUS_SUCCESS && m->ByteCount == 0x1800 && lockedPages == 2);
    unlock(m);
    CHECK(lockedPages == 0 && unlockedUnder == 0);
    WvIoFreeMdl(m);

    /* Mapped: MappedSystemVa moved on with it, the mapping unmapped whole by
     * its unmap, and by MmUnlockPages's. */
    m = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);
    probe(m, 0, IoWriteAccess);
    mapped = mapLocked(m, 0);
    CHECK(mapped && liveMapped == 1 && lastMapCount == 4);
    CHECK(advance(m, 0x1234) == STATUS_SUCCESS && m->MappedSystemVa == mapped + 0x1234 && lockedPages == 3);
    CHECK(advance(m, 0x10) == STATUS_SUCCESS && m->MappedSystemVa == mapped + 0x1244);
    CHECK(vmmVersion == 0x030a);
    unmapLocked(mapped + 1, m);
    CHECK(liveMapped == 1 && (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    unmapLocked(mapped, m);
    CHECK(liveMapped == 0 && lastUnmapCount == 4 && !(m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    if (liveMapped) unmapLocked(m->MappedSystemVa, m);
    mapped = mapLocked(m, 0);                             /* mapped again after the advance: its span now */
    CHECK(mapped && liveMapped == 1 && lastMapCount == 3);
    CHECK(advance(m, 0x1000) == STATUS_SUCCESS);
    unlock(m);
    CHECK(liveMapped == 0 && lastUnmapCount == 3 && lockedPages == 0 && unlockedUnder == 0);
    WvIoFreeMdl(m);
    /* Advance does not need an allocation after the map succeeded. */
    m = WvIoAllocateMdl(va, 0x2000, FALSE, FALSE, NULL);
    probe(m, 0, IoWriteAccess);
    mapped = mapLocked(m, 0);
    failPool = 1;
    CHECK(advance(m, 0x1000) == STATUS_SUCCESS && m->ByteCount == 0x1000 && m->MappedSystemVa == mapped + 0x1000);
    failPool = 0;
    unlock(m);
    CHECK(liveMapped == 0 && lockedPages == 0);
    WvIoFreeMdl(m);

    /* Nonpaged pool: XP moves the span and retains the pool VA field. */
    m = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);
    WvMmBuildMdlForNonPagedPool(m);
    CHECK(advance(m, 0x100) == STATUS_SUCCESS && m->MappedSystemVa == va && m->ByteOffset == 0x200);
    CHECK(advance(m, 0x1000) == STATUS_SUCCESS && m->MappedSystemVa == va && m->ByteOffset == 0x200 &&
          m->StartVa == page0 + 4096 && unlockedUnder == 0);
    WvIoFreeMdl(m);
    m = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);
    probe(m, 0, IoWriteAccess);
    part = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);
    partial(m, part, va, 0x3000);
    CHECK(advance(part, 0x2000) == STATUS_SUCCESS && lockedPages == 4 && unlockedUnder == 0);
    unlock(part);
    CHECK(lockedPages == 4);
    unlock(m);
    CHECK(lockedPages == 0 && unlockedUnder == 0);
    WvIoFreeMdl(part);
    WvIoFreeMdl(m);

    /* An inherited mapping retains its VA and all of the parent's locks. */
    m = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);
    probe(m, 0, IoWriteAccess);
    mapped = mapLocked(m, 0);
    CHECK(mapped && liveMapped == 1 && lockedPages == 4);
    part = WvIoAllocateMdl(va + 0x80, 0x2000, FALSE, FALSE, NULL);
    partial(m, part, va + 0x80, 0x2000);
    CHECK((part->MdlFlags & (MDL_PARENT_MAPPED_SYSTEM_VA | MDL_MAPPED_TO_SYSTEM_VA)) ==
          MDL_PARENT_MAPPED_SYSTEM_VA && part->MappedSystemVa == mapped + 0x80);
    CHECK(advance(part, 0x100) == STATUS_SUCCESS && part->MappedSystemVa == mapped + 0x80);
    CHECK(advance(part, 0x1000) == STATUS_SUCCESS && part->MappedSystemVa == mapped + 0x80);
    CHECK(part->StartVa == page0 + 4096 && part->ByteCount == 0xf00 && part->ByteOffset == 0x280);
    CHECK(((PPFN_NUMBER)(part + 1))[0] == ((PPFN_NUMBER)(m + 1))[1]);
    WvIoFreeMdl(part);
    CHECK(liveMapped == 1 && lockedPages == 4);
    unlock(m);
    CHECK(liveMapped == 0 && lockedPages == 0 && unlockedUnder == 0);
    WvIoFreeMdl(m);
    WkPoolFree(buffer);
}

/* The reserved mappings: reserve, map, the address returned, a second map
 * refused while mapped, an MDL too large, a wrong tag, unmap and free. */
static void testReserved(void)
{
    ALLOC_MAPPING reserve = (ALLOC_MAPPING)find("MmAllocateMappingAddress");
    FREE_MAPPING release = (FREE_MAPPING)find("MmFreeMappingAddress");
    MAP_RESERVED map = (MAP_RESERVED)find("MmMapLockedPagesWithReservedMapping");
    UNMAP_RESERVED unmap = (UNMAP_RESERVED)find("MmUnmapReservedMapping");
    ADVANCE advance = (ADVANCE)find("MmAdvanceMdl");
    PROBE probe = (PROBE)find("MmProbeAndLockPages");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    PUCHAR buffer = WkPoolAllocate(7 * 4096), page0, va, base, p;
    PMDL m, other, big, bare;
    ULONG before, i, savedVersion = vmmVersion;
    const ULONG tag = 0x31544b57, wrong = 0x32544b57;
    page0 = (PUCHAR)(((uintptr_t)buffer + 4095) & ~(uintptr_t)4095);
    va = page0 + 0x100;
    CHECK(reserve(0, tag) == NULL);
    failReserve = 1;
    CHECK(reserve(4096, tag) == NULL && liveReserved == 0 && liveBlocks == 1);
    failReserve = 0;
    vmmVersion = 0x0403;
    p = reserve(4096, 0);
    CHECK(!p);
    if (p) release(p, 0);
    p = reserve(64 * 1024 * 1024 + 1, tag);
    CHECK(p && liveReserved == 1);
    if (p) release(p, tag);
    poisonPool = 1;
    p = reserve(3 * 4096, tag);
    poisonPool = 0;
    CHECK(p != NULL);
    if (p) release(p, tag);
    CHECK(liveReserved == 0);
    vmmVersion = savedVersion;
    if (liveReserved) {
        WkPoolFree(buffer);
        return;
    }
    base = reserve(3 * 4096, tag);
    CHECK(base && liveReserved == 1);
    m = WvIoAllocateMdl(va, 0x1000, FALSE, FALSE, NULL);  /* two pages */
    probe(m, 0, IoWriteAccess);
    failPool = 100;   /* reserve and MDL already exist; no mapping allocation allowed */
    p = map(base, tag, m, MmCached);
    failPool = 0;
    CHECK(p == base + 0x100 && m->MappedSystemVa == p && (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    CHECK(lastCommitCount == 2 && liveCommitted == 2 && liveMapped == 0);
    for (i = 0; i < 2; ++i) CHECK(lastCommitFrames[i] == (ULONG)((PPFN_NUMBER)(m + 1))[i]);
    other = WvIoAllocateMdl(va, 0x100, FALSE, FALSE, NULL);
    probe(other, 0, IoWriteAccess);
    before = debugCount;
    CHECK(map(base, tag, other, MmCached) == NULL && debugCount == before + 1);   /* mapped already */
    CHECK(map(base, wrong, other, MmCached) == NULL && debugCount == before + 2);
    unmap(p, wrong, m);                                /* not its tag: refused */
    CHECK(liveCommitted == 2 && debugCount == before + 3);
    release(base, tag);                                   /* still mapped: refused */
    CHECK(liveReserved == 1 && debugCount == before + 4);
    unmap(p + 0x1000, tag, m);                            /* another page: refused */
    CHECK(liveCommitted == 2);
    unmap(p, tag, m);
    CHECK(liveCommitted == 0 && !(m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && m->MappedSystemVa == NULL);
    CHECK(map(base, tag, other, MmNonCached) == NULL && liveCommitted == 0);   /* MmCached alone */
    CHECK(map(base, wrong, other, MmCached) == NULL && liveCommitted == 0);    /* not its tag, unmapped */
    big = WvIoAllocateMdl(va, 0x3000, FALSE, FALSE, NULL);  /* four pages */
    probe(big, 0, IoWriteAccess);
    CHECK(map(base, tag, big, MmCached) == NULL && liveCommitted == 0);
    bare = WvIoAllocateMdl(va, 0x100, FALSE, FALSE, NULL);  /* no frames */
    CHECK(map(base, tag, bare, MmCached) == NULL);
    failCommitAt = 1;
    CHECK(map(base, tag, other, MmCached) == NULL && !(other->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA));
    failCommitAt = 0;
    /* Advanced while mapped, then unmapped: its committed pages taken out. */
    p = map(base, tag, m, MmCached);
    CHECK(p == base + 0x100);
    CHECK(advance(m, 0x1000) == STATUS_INVALID_PARAMETER_2 && m->MappedSystemVa == p);
    CHECK(advance(m, 0xf00) == STATUS_SUCCESS && m->MappedSystemVa == base + 0x1000);
    unmap(base, tag, m);                                  /* by the reservation's base too */
    CHECK(liveCommitted == 0 && liveReserved == 1);
    /* An unlock of an MDL still mapped there: the pages taken out, the
     * range kept for its owner. */
    CHECK(map(base, tag, other, MmCached) == base + 0x100 && liveCommitted == 1);
    before = debugCount;
    unlock(other);
    CHECK(liveCommitted == 0 && liveReserved == 1 && debugCount == before + 1);
    CHECK(map(base, tag, big, MmCached) == NULL);
    release(base, wrong);
    CHECK(liveReserved == 1);
    release(base, tag);
    CHECK(liveReserved == 0);
    before = debugCount;
    release(base, tag);                                   /* freed already */
    CHECK(debugCount == before + 1 && liveReserved == 0);
    CHECK(map(base, tag, m, MmCached) == NULL);
    unlock(m); unlock(big);
    CHECK(lockedPages == 0);
    WvIoFreeMdl(m); WvIoFreeMdl(other); WvIoFreeMdl(big); WvIoFreeMdl(bare);
    WkPoolFree(buffer);
}

static void giveFrames(const ULONG *frames, ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i) freeFrames[i] = frames[i];
    freeFrameCount = count;
}

/* Pages for an MDL: within the limits, their contents zero; a first range
 * too small with a SkipBytes that finds the rest; a SkipBytes not page
 * aligned; a range at 4 GB and a step that would overflow; the free; a
 * frame not of the table. */
static void testPagesForMdl(void)
{
    PAGES_FOR_MDL pages = (PAGES_FOR_MDL)find("MmAllocatePagesForMdl");
    FREE_PAGES freePages = (FREE_PAGES)find("MmFreePagesFromMdl");
    MAP_LOCKED_CACHE mapLockedCache = (MAP_LOCKED_CACHE)find("MmMapLockedPagesSpecifyCache");
    UNMAP_LOCKED unmapLocked = (UNMAP_LOCKED)find("MmUnmapLockedPages");
    ADVANCE advance = (ADVANCE)find("MmAdvanceMdl");
    UNLOCK unlock = (UNLOCK)find("MmUnlockPages");
    static const ULONG some[] = { 0x400, 0x500, 0x501, 0x900, 0x901, 0x902, 0x2000 };
    static const ULONG spaced[] = { 0x500, 0x900, 0xd00 };
    PMDL m;
    PUCHAR v;
    ULONG before;
    giveFrames(some, 7);
    poisonPool = 1;
    m = pages(pa(0x500000), pa(0x901fff), pa(0), 3 * 4096);
    poisonPool = 0;
    CHECK(m && !m->Next && !m->Process && !m->MappedSystemVa);
    if (!m || m->Next || m->Process || m->MappedSystemVa) return;
    CHECK(m->ByteCount == 3 * 4096 && m->ByteOffset == 0 && m->StartVa == NULL && m->MdlFlags == MDL_PAGES_LOCKED);
    CHECK(livePages == 3 && lastPageLowest == 0x500 && lastPageHighest == 0x901);
    CHECK(((PPFN_NUMBER)(m + 1))[0] == 0x500 && ((PPFN_NUMBER)(m + 1))[1] == 0x501 && ((PPFN_NUMBER)(m + 1))[2] == 0x900);
    /* Zeroed by the platform (PAGEZEROINIT); mapped by its frames. */
    v = mapLockedCache(m, 0, MmCached, NULL, 0, 0);
    CHECK(v != NULL && liveMapped == 1 && lastMapCount == 3 && lastMapFrames[2] == 0x900);
    /* Advanced and unlocked as a driver might: nothing of it unlocked. */
    CHECK(advance(m, 4096) == STATUS_SUCCESS && unlockedUnder == 0);
    unmapLocked(m->MappedSystemVa, m);
    CHECK(liveMapped == 0 && lastUnmapCount == 3);
    unlock(m);
    CHECK(unlockedUnder == 0 && lockedPages == 0);
    m->MdlFlags |= MDL_PAGES_LOCKED;
    freePages(m);                                         /* every page, the one passed included */
    CHECK(livePages == 0 && !(m->MdlFlags & MDL_PAGES_LOCKED));
    before = debugCount;
    freePages(m);                                         /* the table cleared: not freed twice */
    CHECK(debugCount == before + 1 && livePages == 0);
    WkPoolFree(m);
    /* A first range of one page; SkipBytes 4 MB finds the rest, each range
     * the last moved up. */
    giveFrames(spaced, 3);
    m = pages(pa(0x500000), pa(0x500fff), pa(0x400000), 3 * 4096);
    CHECK(m && m->ByteCount == 3 * 4096 && ((PPFN_NUMBER)(m + 1))[1] == 0x900 && ((PPFN_NUMBER)(m + 1))[2] == 0xd00);
    freePages(m);
    WkPoolFree(m);
    /* The ranges run out: fewer bytes than asked; none at all: NULL. */
    giveFrames(spaced, 2);
    m = pages(pa(0x500000), pa(0x500fff), pa(0x400000), 3 * 4096);
    CHECK(m && m->ByteCount == 2 * 4096 && livePages == 2);
    freePages(m);
    WkPoolFree(m);
    giveFrames(some, 0);
    {
        long blocks = liveBlocks;
        ULONG asks = pageAsks;
        CHECK(pages(pa(0x500000), pa(0x500fff), pa(0), 4096) == NULL && pageAsks == asks + 1 && liveBlocks == blocks);
    }
    /* SkipBytes not page aligned: nothing asked. */
    giveFrames(some, 7);
    before = pageAsks;
    CHECK(pages(pa(0x500000), pa(0x901fff), pa(0x800), 4096) == NULL && pageAsks == before);
    /* At 4 GB: nothing; above it, cut there. */
    CHECK(pages(pa(0x100000000LL), pa(0x1ffffffffLL), pa(0), 4096) == NULL && pageAsks == before);
    m = pages(pa(0x2000000), pa(0x7fffffffffLL), pa(0), 4096);
    CHECK(m && lastPageLowest == 0x2000 && lastPageHighest == 0xfffff && ((PPFN_NUMBER)(m + 1))[0] == 0x2000);
    freePages(m);
    WkPoolFree(m);
    /* A step that would overflow ends the walk: the range it would wrap to
     * is not asked. */
    before = pageAsks;
    CHECK(pages(pa(0x5000), pa(0x5fff), pa(-4096), 2 * 4096) == NULL && pageAsks == before + 1);
    /* The platform's answer outside the range: given back, refused. */
    pageOutOfRange = 1;
    CHECK(pages(pa(0x600000), pa(0x600fff), pa(0), 4096) == NULL);
    pageOutOfRange = 0;
    /* A frame not of the table: refused, nothing freed. */
    {
        PUCHAR buffer = WkPoolAllocate(4096);
        PMDL stray = WvIoAllocateMdl(buffer, 16, FALSE, FALSE, NULL);
        long held = livePages;
        WvMmBuildMdlForNonPagedPool(stray);
        before = debugCount;
        freePages(stray);
        CHECK(debugCount == before + 1 && livePages == held);
        WvIoFreeMdl(stray);
        WkPoolFree(buffer);
    }
    /* Above APC_LEVEL: served, and logged. */
    WkIrql = DISPATCH_LEVEL;
    before = debugCount;
    m = pages(pa(0x500000), pa(0x901fff), pa(0), 4096);
    CHECK(m && debugCount == before + 1);
    WkIrql = PASSIVE_LEVEL;
    if (m) { freePages(m); WkPoolFree(m); }
    /* No memory for the MDL: NULL, no page taken. */
    failPool = 1;
    before = pageAsks;
    CHECK(pages(pa(0x500000), pa(0x901fff), pa(0), 4096) == NULL && pageAsks == before);
    failPool = 0;
}

static void testRegistersAndRuntime(void)
{
    READ_ULONG readUlong = (READ_ULONG)find("READ_REGISTER_ULONG");
    WRITE_USHORT writeUshort = (WRITE_USHORT)find("WRITE_REGISTER_USHORT");
    READ_BUFFER_UCHAR readBuffer = (READ_BUFFER_UCHAR)find("READ_REGISTER_BUFFER_UCHAR");
    COMPARE compare = (COMPARE)find("RtlCompareMemory");
    FILL fill = (FILL)find("RtlFillMemory");
    MOVE move = (MOVE)find("RtlMoveMemory");
    volatile ULONG reg32 = 0x12345678;
    volatile USHORT reg16 = 0;
    volatile UCHAR reg8[3] = { 0xa5, 0x5a, 0x3c };
    UCHAR out[4] = { 0 }, text[8];

    CHECK(readUlong(&reg32) == 0x12345678);
    writeUshort(&reg16, 0xbeef);
    CHECK(reg16 == 0xbeef);
    readBuffer(reg8, out, 3);                            /* a range of registers */
    CHECK(out[0] == 0xa5 && out[1] == 0x5a && out[2] == 0x3c && out[3] == 0);
    CHECK(compare("abcd", "abxd", 4) == 2 && compare("abcd", "abcd", 4) == 4);
    fill(text, 8, 'z');
    CHECK(text[0] == 'z' && text[7] == 'z');
    memcpy(text, "1234567", 8);
    move(text + 1, text, 4);                              /* overlapping, forward */
    CHECK(!memcmp(text, "1123467", 8));
    CHECK(find("memmove") != NULL && find("memset") != NULL && find("memcmp") != NULL);
}

PVOID NTAPI WkVxdMapTrackedVideo(PHYSICAL_ADDRESS, SIZE_T, MEMORY_CACHING_TYPE);

static void testLegacyIoAlias(void)
{
    MAP_IO map = (MAP_IO)find("MmMapIoSpace");
    UNMAP_IO unmap = (UNMAP_IO)find("MmUnmapIoSpace");
    PVOID address;
    /* The previous noncached device mapping remains live through reboot.
     * Preserve that entry point and prevent a differently typed alias. */
    memoryPlatform = 1;
    address = map(pa(0xdeaf0ff0LL), 0x20, MmNonCached);
    CHECK(address != NULL && lastMapPhysical == 0xdeaf0000UL && lastMapBytes == 0x2000);
    CHECK(!map(pa(0xdeaf1000LL), 1, MmCached));
    CHECK(!WkVxdMapTrackedVideo(pa(0xdeaf1000LL), 1, MmCached));
    unmap(address, 0x20);
    CHECK(map(pa(0xdeaf0ff0LL), 0x20, MmNonCached) == address);
    CHECK(!map(pa(0xdeaf1000LL), 1, MmCached));
    address = WkVxdMapTrackedVideo(pa(0xddd00000LL), 4096, MmCached);
    CHECK(address);
    CHECK(!map(pa(0xddd00000LL), 4096, MmNonCached));
    unmap(address, 4096);
    CHECK(liveReserved == 0 && lockedPages == 0);
    memoryPlatform = 0;
    CHECK(liveBlocks == 1);
}

static void testBadPointer(void)
{
    PVOID *cell;
    KIRQL irql = WkIrql;
    /* A failed reservation refuses the name; a lookup never reserves. */
    failReserve = 1;
    WkVxd95BadPointerReserve();
    CHECK(!WkVxd95BadPointerAddress() && !liveReserved && !Wk600BadPointer);
    failReserve = 0;
    CHECK(!WkVxd95BadPointerAddress() && !liveReserved);
    WkVxd95BadPointerReserve();
    CHECK(Wk600BadPointer && liveReserved == 1 && !liveCommitted);
    /* The bound cell does not depend on the importer's IRQL. */
    WkIrql = DISPATCH_LEVEL;
    cell = WkVxd95BadPointerAddress();
    WkIrql = irql;
    CHECK(cell == &Wk600BadPointer && *cell && liveReserved == 1);
    WkVxd95BadPointerReserve();
    CHECK(WkVxd95BadPointerAddress() == cell && liveReserved == 1);
    /* The real reservation stays for the life of the resident loader. */
    if (cell) WkPlatRelease(*cell);
    Wk600BadPointer = NULL;
}

/* A block watched to its free (vxd_file.c's direct requests). */
static void testPoolOwned(void)
{
    WK_POOL_OWNED first, second;
    PVOID a = WkPoolAllocate(24), b = WkPoolAllocate(24);
    CHECK(a && b);
    WkPoolOwn(&first, a);
    WkPoolOwn(&second, b);
    CHECK(WkPoolDisown(&first));        /* the older watch, not the head */
    WkPoolFree(b);
    CHECK(!WkPoolDisown(&second));
    WkPoolOwn(&first, a);
    WkPoolFree(a);
    a = WkPoolAllocate(24);             /* at whatever address: another block */
    CHECK(!WkPoolDisown(&first));
    WkPoolFree(a);
}

int main(void)
{
    testOwnedProtection();
    testPoolOwned();
    testPool();
    testPriorityPool();
    testContiguousOwnership();
    testContiguous();
    testWin95ContiguousLimits(0x0400);
    testWin95ContiguousLimits(0x0403);
    testZones();
    testAddresses();
    testReversibleIo();
    testMdls();
    testUserWindow();
    testAdvance();
    testReserved();
    testPagesForMdl();
    testRegistersAndRuntime();
    CHECK(liveBlocks == 0 && liveContiguous == 0 && liveMapped == 0 && disableDepth == 0);
    CHECK(livePages == 0 && liveReserved == 0 && liveCommitted == 0 && lockedPages == 0 && unlockedUnder == 0);
    testIoMappings(0x0400, pa(0xfebf1ff0LL));
    testIoMappings(0x0409, pa(0xfebf3ff0LL));
    testLegacyIoAlias();
    testBadPointer();
    if (failures) {
        printf("FAIL: %d check(s) of the stage-2 memory services\n", failures);
        return 1;
    }
    printf("PASS: stage-2 memory: pool, contiguous limits (4 GB, 16 MB, lower and boundary), "
           "physical addresses, MMIO rounding, release and rollback, full, partial, chained, mapped and "
           "unmapped MDLs, page locks (dirty for device writes, failures marked and refused), registers and run-time routines, "
           "owned contiguous ranges, foreign free and cache checks, zones initialized and extended; "
           "MDLs advanced, reserved mappings, and pages for an MDL.\n");
    return 0;
}
