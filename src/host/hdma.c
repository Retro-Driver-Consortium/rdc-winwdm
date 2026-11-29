/* The WDM DMA adapter interface (IoGetDmaAdapter, DMA_OPERATIONS) on top of
 * the NT 3.1 - 4.0 HAL adapter objects. Scatter/gather lists for bus-master
 * adapters are built from the MDL page frames: x86 NT before PAE has no
 * physical memory above 4 GB, so a 32-bit bus master reaches every page. */
#include "host.h"


typedef struct {
    DMA_ADAPTER Public;
    PADAPTER_OBJECT Hal;
    ULONG MapRegisters;
    BOOLEAN Master, ScatterGather, Wide;
} WH_DMA;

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

static PVOID NTAPI allocateCommon(PDMA_ADAPTER adapter, ULONG length, PPHYSICAL_ADDRESS logical, BOOLEAN cached)
{
    PVOID p = HalAllocateCommonBuffer(((WH_DMA *)adapter)->Hal, length, logical, cached);
    WhLog("host: common buffer %u bytes at %p (%x)\n", length, p, p ? logical->LowPart : 0);
    return p;
}

static VOID NTAPI freeCommon(PDMA_ADAPTER adapter, ULONG length, PHYSICAL_ADDRESS logical, PVOID virt, BOOLEAN cached)
{
    HalFreeCommonBuffer(((WH_DMA *)adapter)->Hal, length, logical, virt, cached);
}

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
    if (d.Master && d.Dma64BitAddresses) d.Dma32BitAddresses = TRUE;
    if (!d.MaximumLength) d.MaximumLength = 0x10000;
    dma = WhAlloc(NonPagedPool, sizeof(*dma));
    if (!dma) return NULL;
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
    dma->Master = d.Master;
    dma->ScatterGather = d.ScatterGather;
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
