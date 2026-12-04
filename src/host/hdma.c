/* The WDM DMA adapter interface (IoGetDmaAdapter, DMA_OPERATIONS) on top of
 * the NT 3.1 - 4.0 HAL adapter objects. Scatter/gather lists for bus-master
 * adapters are built from the MDL page frames: x86 NT before PAE has no
 * physical memory above 4 GB, so a 32-bit bus master reaches every page. */
#ifndef WH_DMA_TEST
#include "host.h"
#define WK_NATIVE_TYPES
#endif
#include "wdm_bitmap.h"


typedef struct {
    DMA_ADAPTER Public;
    PADAPTER_OBJECT Hal;
    ULONG MapRegisters;
    BOOLEAN Master, ScatterGather, Wide, Narrow;
} WH_DMA;

static VOID setDmaCapabilities(WH_DMA *dma, PDEVICE_DESCRIPTION description)
{
    /* The legacy description expresses a narrow aperture by clearing both
     * address capability flags. Keep that limit across HAL normalisation. */
    dma->Narrow = !description->Dma32BitAddresses && !description->Dma64BitAddresses;
    /* The legacy HAL gets a 32-bit description for every bus master. */
    if (description->Master) description->Dma32BitAddresses = TRUE;
    dma->Master = description->Master;
    dma->ScatterGather = description->ScatterGather;
    dma->Wide = description->Dma32BitAddresses;
}

NTKERNELAPI PVOID NTAPI MmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest);
NTKERNELAPI VOID NTAPI MmFreeContiguousMemory(PVOID base);

#define WH_DMA_RESERVE_BYTES (1024u * 1024u)
#define WH_DMA_RESERVE_PAGES (WH_DMA_RESERVE_BYTES / PAGE_SIZE)
#define WH_DMA_NO_RUN ((ULONG)0xffffffffUL)
static unsigned char *commonBase;
static RTL_BITMAP commonMap;
static ULONG commonBits[(WH_DMA_RESERVE_PAGES + 31) / 32];
static ULONG commonLengths[WH_DMA_RESERVE_PAGES];
static KSPIN_LOCK commonLock;

void WhDmaReserveInit(ULONG version)
{
    static const ULONG sizes[] = { WH_DMA_RESERVE_BYTES, 768u * 1024u, 512u * 1024u };
    PHYSICAL_ADDRESS highest;
    ULONG i;

    if (version != 0x0310 && version != 0x0350) return;
    KeInitializeSpinLock(&commonLock);
    highest.HighPart = 0;
    highest.LowPart = 0xFFFFFFFFUL;
    for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
        unsigned char *base = MmAllocateContiguousMemory(sizes[i], highest);
        if (base) {
            PHYSICAL_ADDRESS physical = MmGetPhysicalAddress(base);
            RtlInitializeBitMap(&commonMap, commonBits, sizes[i] >> PAGE_SHIFT);
            RtlClearAllBits(&commonMap);
            WhZero(commonLengths, sizeof(commonLengths));
            commonBase = base;
            WhLog("host: common buffer reserve %u bytes at %p physical=%08x:%08x\n",
                  sizes[i], commonBase, (ULONG)physical.HighPart, physical.LowPart);
            return;
        }
        WhLog("host: common buffer reserve %u bytes: MmAllocateContiguousMemory returned NULL\n", sizes[i]);
    }
}

/* Startup failure, or teardown after all DMA clients have drained. */
void WhDmaReserveExit(void)
{
    if (commonBase) {
        MmFreeContiguousMemory(commonBase);
        commonBase = NULL;
        commonMap.SizeOfBitMap = 0;
    }
}

static BOOLEAN commonSpan(PVOID buffer, ULONG length, PHYSICAL_ADDRESS *address)
{
    ULONG page, pages = ((length - 1) >> PAGE_SHIFT) + 1;

    *address = MmGetPhysicalAddress(buffer);
    if (((ULONG_PTR)buffer & (PAGE_SIZE - 1)) || (address->LowPart & (PAGE_SIZE - 1))) {
        WhLog("host: common buffer path failed: unaligned base page=0 virtual=%p physical=%08x:%08x\n",
              buffer, (ULONG)address->HighPart, address->LowPart);
        return FALSE;
    }
    if (address->HighPart) {
        WhLog("host: common buffer path failed: above 4 GiB page=0 physical=%08x:%08x\n",
              (ULONG)address->HighPart, address->LowPart);
        return FALSE;
    }
    if (length - 1 > 0xFFFFFFFFUL - address->LowPart) {
        page = ((0xFFFFFFFFUL - address->LowPart) >> PAGE_SHIFT) + 1;
        WhLog("host: common buffer path failed: span crosses 4 GiB page=%u physical=00000001:00000000 base=%08x\n",
              page, address->LowPart);
        return FALSE;
    }
    for (page = 1; page < pages; ++page) {
        ULONG offset = page << PAGE_SHIFT;
        PHYSICAL_ADDRESS physical = MmGetPhysicalAddress((unsigned char *)buffer + offset);
        if (physical.HighPart || physical.LowPart != address->LowPart + offset) {
            WhLog("host: common buffer path failed: noncontiguous page=%u physical=%08x:%08x expected=00000000:%08x\n",
                  page, (ULONG)physical.HighPart, physical.LowPart, address->LowPart + offset);
            return FALSE;
        }
    }
    return TRUE;
}

static PVOID reserveCommon(ULONG length, ULONG pages, PHYSICAL_ADDRESS highest,
                           PHYSICAL_ADDRESS *logical)
{
    PHYSICAL_ADDRESS physical;
    PVOID buffer;
    ULONG first;
    KIRQL old;

    if (!commonBase) {
        WhLog("host: common buffer path failed: no early reserve\n");
        return NULL;
    }
    KeAcquireSpinLock(&commonLock, &old);
    first = RtlFindClearBitsAndSet(&commonMap, pages, 0);
    if (first != WH_DMA_NO_RUN) commonLengths[first] = length;
    KeReleaseSpinLock(&commonLock, old);
    if (first == WH_DMA_NO_RUN) {
        WhLog("host: common buffer path failed: reserve has no free run of %u pages\n", pages);
        return NULL;
    }
    buffer = commonBase + (first << PAGE_SHIFT);
    /* The first free run is the lowest. A later run cannot fit a ceiling
     * this run exceeds. A ceiling with a nonzero high part, -1 ("no limit")
     * included, leaves only the 4 GiB limit commonSpan enforces. */
    if (!commonSpan(buffer, length, &physical) ||
        (!highest.HighPart && (physical.LowPart > highest.LowPart ||
         ((pages << PAGE_SHIFT) - 1) > highest.LowPart - physical.LowPart))) {
        KeAcquireSpinLock(&commonLock, &old);
        commonLengths[first] = 0;
        RtlClearBits(&commonMap, first, pages);
        KeReleaseSpinLock(&commonLock, old);
        return NULL;
    }
    WhZero(buffer, length);
    *logical = physical;
    return buffer;
}

static PVOID NTAPI allocateCommon(PDMA_ADAPTER adapter, ULONG length, PPHYSICAL_ADDRESS logical, BOOLEAN cached)
{
    WH_DMA *dma = (WH_DMA *)adapter;
    ULONG pages = length ? ((length - 1) >> PAGE_SHIFT) + 1 : 0;
    PHYSICAL_ADDRESS halLogical, highest;
    KIRQL irql;
    PVOID buffer;

    halLogical.QuadPart = -1;
    buffer = HalAllocateCommonBuffer(dma->Hal, length, &halLogical, cached);
    WhLog("host: HalAllocateCommonBuffer %u bytes (%u pages) -> %p logical=%08x:%08x\n",
          length, pages, buffer, (ULONG)halLogical.HighPart, halLogical.LowPart);
    if (buffer) {
        *logical = halLogical;
        WhLog("host: common buffer path HAL\n");
        return buffer;
    }
    irql = KeGetCurrentIrql();
    if (!dma->Master || !dma->Wide || dma->Narrow || !length || irql != PASSIVE_LEVEL) {
        WhLog("host: common buffer path skipped: Master=%u Wide=%u Narrow=%u length=%u IRQL=%u\n",
              (ULONG)dma->Master, (ULONG)dma->Wide, (ULONG)dma->Narrow, length, (ULONG)irql);
        return NULL;
    }
    highest.QuadPart = 0xFFFFFFFFUL;
    buffer = reserveCommon(length, pages, highest, logical);
    if (buffer)
        WhLog("host: common buffer path reserve -> %p logical=%08x\n", buffer, logical->LowPart);
    return buffer;
}

/* Even a mismatched free inside the reserve belongs to the host: a pointer
 * into the reserve is never passed to a system free. */
static BOOLEAN freeReserve(PVOID virt, ULONG length, BOOLEAN checkLength)
{
    ULONG_PTR offset = (ULONG_PTR)virt - (ULONG_PTR)commonBase;
    ULONG first, recorded, pages;
    KIRQL old;

    if (!commonBase || offset >= ((ULONG_PTR)commonMap.SizeOfBitMap << PAGE_SHIFT))
        return FALSE;
    first = (ULONG)(offset >> PAGE_SHIFT);
    KeAcquireSpinLock(&commonLock, &old);
    recorded = commonLengths[first];
    if (recorded && (!checkLength || recorded == length) && !(offset & (PAGE_SIZE - 1))) {
        pages = ((recorded - 1) >> PAGE_SHIFT) + 1;
        commonLengths[first] = 0;
        RtlClearBits(&commonMap, first, pages);
        KeReleaseSpinLock(&commonLock, old);
        WhLog("host: common buffer path reserve freed -> %p (%u pages)\n", virt, pages);
        return TRUE;
    }
    KeReleaseSpinLock(&commonLock, old);
    WhLog("host: common buffer reserve free refused: %p length=%u\n", virt, length);
    return TRUE;
}

static VOID NTAPI freeCommon(PDMA_ADAPTER adapter, ULONG length, PHYSICAL_ADDRESS logical, PVOID virt, BOOLEAN cached)
{
    if (!freeReserve(virt, length, TRUE))
        HalFreeCommonBuffer(((WH_DMA *)adapter)->Hal, length, logical, virt, cached);
}

/* A hosted image's own MmAllocateContiguousMemory on NT 3.1 and 3.5
 * (design record 0077, section 6), as the 2000 DDK's inc/ddk/ntddk.h
 * declares it: the kernel first, then the reserve at PASSIVE_LEVEL below
 * the caller's ceiling. */
PVOID NTAPI WhMmAllocateContiguousMemory(SIZE_T bytes, PHYSICAL_ADDRESS highest)
{
    PHYSICAL_ADDRESS physical;
    PVOID buffer = MmAllocateContiguousMemory(bytes, highest);

    /* Bound the request before SIZE_T is narrowed to ULONG below. */
    if (buffer || KeGetCurrentIrql() != PASSIVE_LEVEL || !bytes ||
        bytes > ((SIZE_T)commonMap.SizeOfBitMap << PAGE_SHIFT))
        return buffer;
    buffer = reserveCommon((ULONG)bytes, (((ULONG)bytes - 1) >> PAGE_SHIFT) + 1,
                           highest, &physical);
    if (buffer)
        WhLog("host: MmAllocateContiguousMemory path reserve -> %p physical=%08x\n",
              buffer, physical.LowPart);
    return buffer;
}

VOID NTAPI WhMmFreeContiguousMemory(PVOID base)
{
    if (!freeReserve(base, 0, FALSE))
        MmFreeContiguousMemory(base);
}

#ifndef WH_DMA_TEST
#if defined(_MSC_VER)
/* The 2000 DDK's DMA_OPERATIONS ends at PutScatterGatherList; Windows XP's
 * goes on with three routines, which the host gives (the layout of WDK 7.1's
 * inc/ddk/wdm.h). */
typedef struct {
    ULONG Size;
    PPUT_DMA_ADAPTER PutDmaAdapter;
    PALLOCATE_COMMON_BUFFER AllocateCommonBuffer;
    PFREE_COMMON_BUFFER FreeCommonBuffer;
    PALLOCATE_ADAPTER_CHANNEL AllocateAdapterChannel;
    PFLUSH_ADAPTER_BUFFERS FlushAdapterBuffers;
    PFREE_ADAPTER_CHANNEL FreeAdapterChannel;
    PFREE_MAP_REGISTERS FreeMapRegisters;
    PMAP_TRANSFER MapTransfer;
    PGET_DMA_ALIGNMENT GetDmaAlignment;
    PREAD_DMA_COUNTER ReadDmaCounter;
    PGET_SCATTER_GATHER_LIST GetScatterGatherList;
    PPUT_SCATTER_GATHER_LIST PutScatterGatherList;
    NTSTATUS (NTAPI *CalculateScatterGatherList)(PDMA_ADAPTER, PMDL, PVOID, ULONG, PULONG, PULONG);
    NTSTATUS (NTAPI *BuildScatterGatherList)(PDMA_ADAPTER, PDEVICE_OBJECT, PMDL, PVOID, ULONG,
                                             PDRIVER_LIST_CONTROL, PVOID, BOOLEAN, PVOID, ULONG);
    NTSTATUS (NTAPI *BuildMdlFromScatterGatherList)(PDMA_ADAPTER, PSCATTER_GATHER_LIST, PMDL, PMDL *);
} WH_DMA_OPERATIONS;
static WH_DMA_OPERATIONS operations;
#else
static DMA_OPERATIONS operations;
#endif

static VOID NTAPI putAdapter(PDMA_ADAPTER adapter) { WhFree(adapter); }

static NTSTATUS NTAPI allocateChannel(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, ULONG count,
                                      PDRIVER_CONTROL routine, PVOID context)
{
    return IoAllocateAdapterChannel(((WH_DMA *)adapter)->Hal, device, count, routine, context);
}

static BOOLEAN NTAPI flushBuffers(PDMA_ADAPTER adapter, PMDL mdl, PVOID base, PVOID va, ULONG length, BOOLEAN write)
{
    return IoFlushAdapterBuffers(((WH_DMA *)adapter)->Hal, mdl, base, va, length, write);
}

static VOID NTAPI freeChannel(PDMA_ADAPTER adapter) { IoFreeAdapterChannel(((WH_DMA *)adapter)->Hal); }

static VOID NTAPI freeMapRegisters(PDMA_ADAPTER adapter, PVOID base, ULONG count)
{
    IoFreeMapRegisters(((WH_DMA *)adapter)->Hal, base, count);
}

static PHYSICAL_ADDRESS NTAPI mapTransfer(PDMA_ADAPTER adapter, PMDL mdl, PVOID base, PVOID va, PULONG length, BOOLEAN write)
{
    return IoMapTransfer(((WH_DMA *)adapter)->Hal, mdl, base, va, length, write);
}

static ULONG NTAPI dmaAlignment(PDMA_ADAPTER adapter) { (void)adapter; return 1; }
static ULONG NTAPI readCounter(PDMA_ADAPTER adapter) { return HalReadDmaCounter(((WH_DMA *)adapter)->Hal); }

/* Pages of an MDL chain from CurrentVa for Length bytes, merged when the
 * frames are contiguous. With no output it only counts the elements. */
static ULONG walk(PMDL mdl, PVOID va, ULONG length, PSCATTER_GATHER_LIST list)
{
    ULONG elements = 0;
    while (mdl && length) {
        ULONG_PTR start = (ULONG_PTR)MmGetMdlVirtualAddress(mdl);
        ULONG offset = (ULONG)((ULONG_PTR)va - start), total = MmGetMdlByteCount(mdl);
        PULONG frames = (PULONG)(mdl + 1);
        if (offset >= total) { mdl = mdl->Next; if (mdl) va = MmGetMdlVirtualAddress(mdl); continue; }
        while (offset < total && length) {
            ULONG position = mdl->ByteOffset + offset, page = position >> PAGE_SHIFT;
            ULONG within = position & (PAGE_SIZE - 1), chunk = PAGE_SIZE - within;
            ULONG physical = (frames[page] << PAGE_SHIFT) + within;
            if (chunk > total - offset) chunk = total - offset;
            if (chunk > length) chunk = length;
            if (list && elements && list->Elements[elements - 1].Address.LowPart + list->Elements[elements - 1].Length == physical)
                list->Elements[elements - 1].Length += chunk;
            else {
                if (list) {
                    list->Elements[elements].Address.QuadPart = physical;
                    list->Elements[elements].Length = chunk;
                    list->Elements[elements].Reserved = 0;
                }
                ++elements;
            }
            offset += chunk;
            length -= chunk;
        }
        mdl = mdl->Next;
        if (mdl) va = MmGetMdlVirtualAddress(mdl);
    }
    if (list) list->NumberOfElements = elements;
    return elements;
}

static NTSTATUS NTAPI calculateList(PDMA_ADAPTER adapter, PMDL mdl, PVOID va, ULONG length, PULONG size, PULONG registers)
{
    ULONG pages;
    (void)adapter;
    if (!mdl) {                       /* the DDK allows a virtual range instead of an MDL */
        pages = (ULONG)((((ULONG_PTR)va & (PAGE_SIZE - 1)) + length + PAGE_SIZE - 1) >> PAGE_SHIFT);
    } else pages = walk(mdl, va, length, NULL);
    *size = FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) + pages * sizeof(SCATTER_GATHER_ELEMENT);
    if (registers) *registers = pages;
    return STATUS_SUCCESS;
}

static NTSTATUS deliver(PDEVICE_OBJECT device, PSCATTER_GATHER_LIST list, PDRIVER_LIST_CONTROL routine, PVOID context)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    routine(device, device->CurrentIrp, list, context);
    KeLowerIrql(old);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI buildList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl, PVOID va, ULONG length,
    PDRIVER_LIST_CONTROL routine, PVOID context, BOOLEAN write, PVOID buffer, ULONG bufferLength)
{
    ULONG size;
    (void)write;
    if (!((WH_DMA *)adapter)->Master) return STATUS_NOT_SUPPORTED;
    calculateList(adapter, mdl, va, length, &size, NULL);
    if (bufferLength < size) return STATUS_BUFFER_TOO_SMALL;
    walk(mdl, va, length, buffer);
    return deliver(device, buffer, routine, context);
}

static NTSTATUS NTAPI getList(PDMA_ADAPTER adapter, PDEVICE_OBJECT device, PMDL mdl, PVOID va, ULONG length,
    PDRIVER_LIST_CONTROL routine, PVOID context, BOOLEAN write)
{
    ULONG size;
    PSCATTER_GATHER_LIST list;
    (void)write;
    if (!((WH_DMA *)adapter)->Master) return STATUS_NOT_SUPPORTED;
    calculateList(adapter, mdl, va, length, &size, NULL);
    list = WhAlloc(NonPagedPool, size);
    if (!list) return STATUS_INSUFFICIENT_RESOURCES;
    walk(mdl, va, length, list);
    return deliver(device, list, routine, context);
}

static VOID NTAPI putList(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list, BOOLEAN write)
{
    (void)adapter; (void)write;
    WhFree(list);
}

static NTSTATUS NTAPI buildMdl(PDMA_ADAPTER adapter, PSCATTER_GATHER_LIST list, PMDL original, PMDL *target)
{
    (void)adapter; (void)list; (void)original; (void)target;
    return STATUS_NOT_SUPPORTED;
}

PDMA_ADAPTER WhGetDmaAdapter(PDEVICE_OBJECT device, PDEVICE_DESCRIPTION description, PULONG mapRegisters)
{
    WH_PDO *pdo = WhPdoFromDevice(WhBottomDevice(device));
    DEVICE_DESCRIPTION d;
    WH_DMA *dma;
    ULONG registers = 0;
    if (!operations.Size) {
        operations.Size = sizeof(operations);
        operations.PutDmaAdapter = putAdapter;
        operations.AllocateCommonBuffer = allocateCommon;
        operations.FreeCommonBuffer = freeCommon;
        operations.AllocateAdapterChannel = allocateChannel;
        operations.FlushAdapterBuffers = flushBuffers;
        operations.FreeAdapterChannel = freeChannel;
        operations.FreeMapRegisters = freeMapRegisters;
        operations.MapTransfer = mapTransfer;
        operations.GetDmaAlignment = dmaAlignment;
        operations.ReadDmaCounter = readCounter;
        operations.GetScatterGatherList = getList;
        operations.PutScatterGatherList = putList;
        operations.CalculateScatterGatherList = calculateList;
        operations.BuildScatterGatherList = buildList;
        operations.BuildMdlFromScatterGatherList = buildMdl;
    }
    if (!description) return NULL;
    WhCopy(&d, description, FIELD_OFFSET(DEVICE_DESCRIPTION, DmaPort) + sizeof(d.DmaPort));
    /* The old HALs accept description versions 0 and 1 only. */
    if (d.Version > DEVICE_DESCRIPTION_VERSION1) d.Version = DEVICE_DESCRIPTION_VERSION1;
    if (pdo) {
        d.InterfaceType = pdo->Interface;
        d.BusNumber = pdo->Legacy ? 0 : pdo->Bus;
    } else if (d.InterfaceType == InterfaceTypeUndefined) d.InterfaceType = PCIBus;
    if (!d.MaximumLength) d.MaximumLength = 0x10000;
    dma = WhAlloc(NonPagedPool, sizeof(*dma));
    if (!dma) return NULL;
    setDmaCapabilities(dma, &d);
    dma->Hal = HalGetAdapter(&d, &registers);
    if (!dma->Hal && d.InterfaceType == PCIBus) {
        d.InterfaceType = Isa;
        dma->Hal = HalGetAdapter(&d, &registers);
    }
    if (!dma->Hal) { WhLog("host: HalGetAdapter failed\n"); WhFree(dma); return NULL; }
    dma->Public.Version = 1;
    dma->Public.Size = sizeof(DMA_ADAPTER);
    dma->Public.DmaOperations = (PDMA_OPERATIONS)&operations;
    dma->MapRegisters = registers;
    if (mapRegisters) *mapRegisters = registers;
    WhLog("host: DMA adapter master=%u sg=%u max=%x map registers=%u\n", d.Master, d.ScatterGather, d.MaximumLength, registers);
    return &dma->Public;
}

PVOID NTAPI WhDmaGetLegacyAdapter(PDMA_ADAPTER adapter)
{
    return ((WH_DMA *)adapter)->Hal;
}

PDMA_ADAPTER NTAPI WhIoGetDmaAdapter(PDEVICE_OBJECT pdo, PDEVICE_DESCRIPTION description, PULONG mapRegisters)
{
    return WhGetDmaAdapter(pdo, description, mapRegisters);
}
#endif
