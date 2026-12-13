/* IPortWaveRTStream: the memory services a WaveRT miniport uses for its cyclic buffer
 * (AllocatePagesForMdl / AllocateContiguousPagesForMdl, MapAllocatedPages, ...).
 * NT 3.1 - 4.0 have no MmAllocatePagesForMdl, so every allocation is one block of
 * contiguous nonpaged memory below the given address with an MDL built for it; it is
 * already mapped in system space, so MapAllocatedPages returns that address. The pin
 * (PC_PIN.RtStreamVtbl) shares the pin's reference count. */
#include "pcint.h"

NTKERNELAPI PVOID NTAPI MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest);
NTKERNELAPI VOID NTAPI MmFreeContiguousMemory(PVOID base);

#define RT_MAX_BLOCKS 32

static struct { PMDL Mdl; PVOID Base; } blocks[RT_MAX_BLOCKS];
static KSPIN_LOCK blockLock;
static BOOLEAN blockInit;

static void lockInit(void)
{
    if (!blockInit) { KeInitializeSpinLock(&blockLock); blockInit = TRUE; }
}

static BOOLEAN remember(PMDL mdl, PVOID base)
{
    KIRQL old;
    ULONG i;
    lockInit();
    KeAcquireSpinLock(&blockLock, &old);
    for (i = 0; i < RT_MAX_BLOCKS && blocks[i].Mdl; ++i) ;
    if (i < RT_MAX_BLOCKS) { blocks[i].Mdl = mdl; blocks[i].Base = base; }
    KeReleaseSpinLock(&blockLock, old);
    return i < RT_MAX_BLOCKS;
}

static PVOID lookup(PMDL mdl, BOOLEAN remove)
{
    KIRQL old;
    ULONG i;
    PVOID base = NULL;
    lockInit();
    KeAcquireSpinLock(&blockLock, &old);
    for (i = 0; i < RT_MAX_BLOCKS; ++i)
        if (blocks[i].Mdl == mdl && mdl) {
            base = blocks[i].Base;
            if (remove) blocks[i].Mdl = NULL, blocks[i].Base = NULL;
            break;
        }
    KeReleaseSpinLock(&blockLock, old);
    return base;
}

/* The system address of a buffer that came from these services (the port maps the
 * miniport's AllocateAudioBuffer result with it). */
PVOID PcRtBufferAddress(PMDL mdl)
{
    return lookup(mdl, FALSE);
}

static PMDL allocate(PHYSICAL_ADDRESS high, SIZE_T bytes)
{
    PVOID base;
    PMDL mdl;
    if (!bytes || bytes > 0x1000000) return NULL;
    bytes = (bytes + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1);
    if (!high.QuadPart) high.QuadPart = 0xFFFFFFFF;
    base = MmAllocateContiguousMemory(bytes, high);
    if (!base) { WhLog("portcls: WaveRT: no %u contiguous bytes\n", (ULONG)bytes); return NULL; }
    WhZero(base, (ULONG)bytes);
    mdl = IoAllocateMdl(base, (ULONG)bytes, FALSE, FALSE, NULL);
    if (!mdl) { MmFreeContiguousMemory(base); return NULL; }
    MmBuildMdlForNonPagedPool(mdl);
    if (!remember(mdl, base)) { IoFreeMdl(mdl); MmFreeContiguousMemory(base); return NULL; }
    return mdl;
}

static NTSTATUS NTAPI rtQuery(PPORTWAVERTSTREAM iface, REFIID id, PVOID *out)
{
    static const GUID own = {0x1809ce5a, 0x64bc, 0x4e62, {0xbd, 0x7d, 0x95, 0xbc, 0xe4, 0x3d, 0xe3, 0x93}};
    if (PcIsUnknown(id) || PcGuidEqual(id, &own)) {
        PcPinAddRef(PC_PIN_FROM_RT(iface));
        *out = iface;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI rtAddRef(PPORTWAVERTSTREAM iface) { return PcPinAddRef(PC_PIN_FROM_RT(iface)); }
static ULONG NTAPI rtRelease(PPORTWAVERTSTREAM iface) { return PcPinRelease(PC_PIN_FROM_RT(iface)); }

static PMDL NTAPI rtAllocatePages(PPORTWAVERTSTREAM iface, PHYSICAL_ADDRESS high, SIZE_T bytes)
{
    (void)iface;
    return allocate(high, bytes);
}

static PMDL NTAPI rtAllocateContiguous(PPORTWAVERTSTREAM iface, PHYSICAL_ADDRESS low, PHYSICAL_ADDRESS high, SIZE_T bytes)
{
    PMDL mdl;
    (void)iface;
    mdl = allocate(high, bytes);
    /* MmAllocateContiguousMemory has no lower bound: refuse a block below LowAddress */
    if (mdl && low.QuadPart && ((ULONGLONG)((PPFN_NUMBER)(mdl + 1))[0] << PAGE_SHIFT) < (ULONGLONG)low.QuadPart) {
        PVOID base = lookup(mdl, TRUE);
        IoFreeMdl(mdl);
        MmFreeContiguousMemory(base);
        mdl = NULL;
    }
    return mdl;
}

static PVOID NTAPI rtMap(PPORTWAVERTSTREAM iface, PMDL mdl, MEMORY_CACHING_TYPE cache)
{
    (void)iface; (void)cache;
    return lookup(mdl, FALSE);
}

static VOID NTAPI rtUnmap(PPORTWAVERTSTREAM iface, PVOID base, PMDL mdl)
{
    (void)iface; (void)base; (void)mdl;              /* stays mapped until FreePagesFromMdl */
}

static VOID NTAPI rtFree(PPORTWAVERTSTREAM iface, PMDL mdl)
{
    PVOID base = lookup(mdl, TRUE);
    (void)iface;
    if (!base) return;
    IoFreeMdl(mdl);
    MmFreeContiguousMemory(base);
}

static ULONG NTAPI rtPageCount(PPORTWAVERTSTREAM iface, PMDL mdl)
{
    (void)iface;
    return mdl ? ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(mdl), MmGetMdlByteCount(mdl)) : 0;
}

static PPHYSICAL_ADDRESS NTAPI rtPageAddress(PPORTWAVERTSTREAM iface, PPHYSICAL_ADDRESS result, PMDL mdl, ULONG index)
{
    result->QuadPart = 0;
    if (mdl && index < rtPageCount(iface, mdl))
        result->QuadPart = (LONGLONG)((PPFN_NUMBER)(mdl + 1))[index] << PAGE_SHIFT;
    return result;
}

const IPortWaveRTStreamVtbl PcRtStreamVtbl = {
    rtQuery, rtAddRef, rtRelease, rtAllocatePages, rtAllocateContiguous, rtMap, rtUnmap, rtFree,
    rtPageCount,
    (PHYSICAL_ADDRESS (STDMETHODCALLTYPE *)(IPortWaveRTStream *, PMDL, ULONG))(PVOID)rtPageAddress
};
