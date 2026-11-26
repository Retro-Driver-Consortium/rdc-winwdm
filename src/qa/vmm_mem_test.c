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

static void testPool(void)
{
    ALLOC_TAG allocTag = (ALLOC_TAG)find("ExAllocatePoolWithTag");
    FREE_POOL freePool = (FREE_POOL)find("ExFreePool");
    PUCHAR p = allocTag(NonPagedPool, 100, 0x4b57);
    int i, zero = 1;
    CHECK(p != NULL);
    for (i = 0; p && i < 100; ++i)
        zero &= p[i] == 0;
    CHECK(zero);
    freePool(p);
    CHECK(WkPoolAllocate(0) == NULL);
    failPool = 1;
    CHECK(WkPoolAllocate(16) == NULL);
    CHECK(liveBlocks == 0);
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
    /* Refused: a segment, size or block size not 8-byte aligned, a block
     * larger than the segment, a block size of 0; the zone untouched. */
    CHECK(init(&z, 1, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 12, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 24, (PUCHAR)one + 4, 64) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 24, one, 60) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 200, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 0, one, sizeof(one)) == STATUS_INVALID_PARAMETER);
    CHECK(extend(&z, (PUCHAR)two + 4, 32) == STATUS_INVALID_PARAMETER && z.TotalSegmentSize == 3 * H + (N1 + N2 + 1) * 24);
    /* A segment with no room for a block after its header, and one smaller
     * than the header; a total that the segment would carry past 32 bits. */
    CHECK(init(&z, 64, one, 64) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 8, one, 8) == STATUS_INVALID_PARAMETER);
    CHECK(init(&z, 8, one, H) == STATUS_INVALID_PARAMETER);
    {
        ULONG total = z.TotalSegmentSize;
        z.BlockSize = 24;
        z.TotalSegmentSize = 0xFFFFFFF8UL;
        CHECK(extend(&z, three, sizeof(three)) == STATUS_INVALID_PARAMETER && z.TotalSegmentSize == 0xFFFFFFF8UL && z.SegmentList.Next == (SINGLE *)three);
        z.TotalSegmentSize = total;
    }
    z.BlockSize = 64;
    CHECK(extend(&z, three, sizeof(three)) == STATUS_INVALID_PARAMETER && z.SegmentList.Next == (SINGLE *)three);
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

    CHECK(contigCache(4096, pa(0x7fff0000LL), pa(0xffffffffLL), pa(0), MmCached) == NULL);
    CHECK(contigCache(4096, pa(0x100000000LL), pa(0xffffffffLL), pa(0), MmCached) == NULL);
    contigBase = 0x30f;                                   /* 2 pages across 0x310000 */
    CHECK(contigCache(8192, pa(0), pa(0xffffffffLL), pa(0x10000), MmCached) == NULL);
    contigBase = 0x31e;
    b = contigCache(8192, pa(0), pa(0xffffffffLL), pa(0x10000), MmCached);
    CHECK(b != NULL);
    contigFree(b);
    CHECK(liveContiguous == 1);
    /* WDM 1.20's free of the SpecifyCache form gives the block back by its
     * address, whatever length and type it is told. */
    b = contigCache(8192, pa(0), pa(0xffffffffLL), pa(0), MmNonCached);
    CHECK(b != NULL && liveContiguous == 2);
    contigFreeCache(b, 8192, MmNonCached);
    CHECK(liveContiguous == 1);
    b = contigCache(4096, pa(0), pa(0xffffffffLL), pa(0), MmCached);
    CHECK(b != NULL && liveContiguous == 2);
    contigFreeCache(b, 1, MmWriteCombined);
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

static void testAddresses(void)
{
    MAP_IO mapIo = (MAP_IO)find("MmMapIoSpace");
    VALID valid = (VALID)find("MmIsAddressValid");
    PUCHAR p = WkPoolAllocate(64);
    ULONG frame = 0;
    PHYSICAL_ADDRESS physical;
    PUCHAR linear;

    WkPlatPageFrame(p, &frame);
    physical = WvMmGetPhysicalAddress(p + 5);
    CHECK(physical.HighPart == 0 && physical.LowPart == ((frame << 12) | (ULONG)(((uintptr_t)p + 5) & 4095)));
    CHECK(WvMmGetPhysicalAddress((PVOID)0x1000).QuadPart == 0);
    CHECK(valid(p) && !valid((PVOID)0x1000));
    WkPoolFree(p);

    linear = mapIo(pa(0xfebf1234LL), 0x10, MmNonCached);
    CHECK(lastMapPhysical == 0xfebf1000UL && lastMapBytes == 0x1000);
    CHECK(linear == (PUCHAR)(uintptr_t)(0x40000000ULL + 0xfebf1234ULL));
    linear = mapIo(pa(0xfebf1ff0LL), 0x20, MmNonCached);
    CHECK(lastMapPhysical == 0xfebf1000UL && lastMapBytes == 0x2000);
    CHECK(mapIo(pa(0x1febf1000LL), 0x10, MmNonCached) == NULL);   /* high part */
    CHECK(mapIo(pa(0xfffff000LL), 0x2000, MmNonCached) == NULL);  /* past 4 GB */
    CHECK(mapIo(pa(0xfebf1000LL), 0, MmNonCached) == NULL);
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
    WvMmBuildMdlForNonPagedPool(source);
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

int main(void)
{
    testPool();
    testContiguous();
    testZones();
    testAddresses();
    testMdls();
    testRegistersAndRuntime();
    CHECK(liveBlocks == 0 && liveContiguous == 0 && liveMapped == 0 && disableDepth == 0);
    if (failures) {
        printf("FAIL: %d check(s) of the stage-2 memory services\n", failures);
        return 1;
    }
    printf("PASS: stage-2 memory: pool, contiguous limits (4 GB, 16 MB, lower and boundary), "
           "physical addresses, MMIO rounding and refusals, full, partial, chained, mapped and "
           "unmapped MDLs, page locks (dirty for device writes, failures marked and refused), registers and run-time routines, "
           "zones initialized and extended; nothing leaked.\n");
    return 0;
}
