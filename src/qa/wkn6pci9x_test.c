/* Host test of design record 0119, section 4.10: a PCI NDIS 6 miniport over
 * the layer's hardware code built for the 98 family (WK6_HW_ROUTE_9X), with
 * WKNDIS.SYS and the test kernel standing in for the native NDIS 5.0 and
 * NTKERN: the resource lists and the partial-list fallback, scatter-gather
 * lists through the bounce pages of native shared memory (question 933),
 * shared memory under the native map registers, and bus data through the
 * native slot names.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis_kern.h"
#include "wkn6core.h"
#include "wkn6routea.h"
#include "wkndisif.h"
#include "wkndisnode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define CHECK(test) do { ++checks; KCHECK(test); } while (0)
#define CONFLICT 0xC001001EU

PVOID NTAPI NdisGetRoutineAddress(PUNICODE_STRING);
const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void);
VOID NTAPI WkNdisRouteARequestReset(PVOID);
VOID NTAPI WkNdisDeviceDeleted(PVOID);
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostOwns(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
BOOLEAN NTAPI WkNdisHostRetired(PDEVICE_OBJECT, PIRP, NTSTATUS *);
VOID NTAPI Wk6HostedEntryResult(PDRIVER_OBJECT, NTSTATUS);

/* As the route A test: the bridge's partial MDL over one mapped page. */
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes);
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes)
{
    size_t offset = (PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(source);
    KCHECK(!target->Next && offset + bytes <= source->ByteCount && target->ByteCount == bytes);
    target->MappedSystemVa = (PUCHAR)source->MappedSystemVa + offset;
    target->MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
}

/* WDK 7.1 ndis.h layouts, as the miniport sees them. */
typedef BOOLEAN (WK6_API *ISR)(PVOID, PBOOLEAN, PULONG);
typedef VOID (WK6_API *IDPC)(PVOID, PVOID, PVOID, PVOID);
typedef struct {
    WKN6_OBJECT_HEADER Header;
    ISR InterruptHandler;
    IDPC InterruptDpcHandler;
    PVOID DisableInterruptHandler, EnableInterruptHandler;
    BOOLEAN MsiSupported, MsiSyncWithAllMessages;
    PVOID MessageInterruptHandler, MessageInterruptDpcHandler;
    PVOID DisableMessageInterruptHandler, EnableMessageInterruptHandler;
    WKN6_U32 InterruptType;
    PVOID MessageInfoTable;
} INTERRUPT_CHARS;
typedef VOID (WK6_API *PROCESS_SG)(PDEVICE_OBJECT, PVOID, PSCATTER_GATHER_LIST, PVOID);
typedef struct {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, MaximumPhysicalMapping;
    PROCESS_SG ProcessSGListHandler;
    PVOID SharedMemAllocateCompleteHandler;
    WKN6_U32 ScatterGatherListSize;
} SG_DESCRIPTION;

/* What the miniport does in its initialize. */
enum { DO_USB, DO_FULL, DO_NOBOUNCE, DO_NOMAPS };
static unsigned checks, todo;
static PDRIVER_OBJECT driverObject;
static PVOID driverHandle, adapterHandle, interruptHandle, dmaHandle;
static UNICODE_STRING path;
static int adapterContext;
static unsigned initializes, halts, processCalls;
static PSCATTER_GATHER_LIST lastList, held[80];
static unsigned heldCount;
static WKN6_STATUS lastDmaStatus;
static ULONG lastListSize;
static PVOID sharedVa;
static PHYSICAL_ADDRESS sharedPa;
static PCM_PARTIAL_RESOURCE_LIST initResources;
static struct { CM_RESOURCE_LIST List; CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[2]; } raw, translated;
static const UCHAR address[6] = { 2, 1, 2, 3, 4, 9 };

/* The native NDIS of the 98 family, as the layer looks its names up: the
 * device property lists may be absent (hideLists), the partial list's
 * interrupt broken (breakPartial), its memory refused (refuseMap), and the
 * slot number is ignored, as the native NDIS 5.0 ignores it. */
static BOOLEAN hideLists, breakPartial, emptyPartial, refuseMap, refuseMaps;
static BOOLEAN stickyBar, oddInterrupt, otherLine, failQuery, slotFails, slotEmpty, breakFull;
static unsigned mapRegisterCalls, mapRegisterFrees, queryCalls, slotWrites;
typedef VOID (*PROPERTY)(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PVOID *, PVOID *);
typedef VOID (*QUERY)(WKN_STATUS *, PVOID, PVOID, PUINT);
typedef ULONG (*SLOT)(PVOID, ULONG, ULONG, PVOID, ULONG);
typedef WKN_STATUS (*MAP)(PVOID *, PVOID, PHYSICAL_ADDRESS, UINT);
typedef WKN_STATUS (*MAPS)(PVOID, UINT, ULONG, ULONG, ULONG);
typedef VOID (*FREE_MAPS)(PVOID);
static PROPERTY hostProperty;
static QUERY hostQuery;
static SLOT hostRead, hostWrite;
static MAP hostMap;
static MAPS hostMaps;
static FREE_MAPS hostFreeMaps;
/* The native shared memory: every page it gives is listed with its
 * physical address, so that a list's bytes can be read through it; a
 * budget of allocations (sharedLeft, -1 for any) refuses the rest. */
typedef VOID (*ALLOC_SHARED)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
typedef VOID (*FREE_SHARED)(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
static ALLOC_SHARED hostAllocShared;
static FREE_SHARED hostFreeShared;
static struct { PUCHAR Va; LONGLONG Pa; } pages[2048];
static unsigned pageCount, sharedFrees;
static int sharedLeft = -1;
/* Record 0129: the next lowNext blocks the native NDIS gives lie below
 * 1 MB, as the 98 family's lowest-page-first allocator gives them while
 * conventional pages are free; their frees are counted apart. */
static unsigned lowNext, lowGiven, lowFrees;
static struct { PVOID Va; LONGLONG Pa; } lowBlocks[512];

/* NTKERN's contiguous memory, for the layer's own shared memory where the
 * native NDIS refuses: below 4 GB as the layer asks, each call counted. */
static unsigned contiguousAllocs, contiguousFrees;
static int contiguousRefuse;
static void (*contiguousOnAllocate)(void);
static BOOLEAN contiguousPast4Gb;
static struct { PVOID Va; ULONG Bytes; BOOLEAN Low; } contiguous[8];
/* Record 0129: the next contiguousLowNext blocks lie below 1 MB. */
static unsigned contiguousLowNext;
static LONGLONG contiguousPhysical(PVOID address)
{
    unsigned i;
    for (i = 0; i < sizeof(contiguous) / sizeof(contiguous[0]); ++i)
        if (contiguous[i].Va && contiguous[i].Va == address) {
            if (contiguousPast4Gb) return 0xfffff000LL;
            if (contiguous[i].Low) return 0x40000LL + (LONGLONG)i * 0x10000LL;
            return 0x02000000LL + (LONGLONG)i * 0x10000LL;
        }
    return 0;
}

PVOID MmAllocateContiguousMemory(ULONG bytes, PHYSICAL_ADDRESS highest)
{
    unsigned i;
    PVOID va;
    CHECK(kern_irql() == PASSIVE_LEVEL && highest.QuadPart == 0xffffffffLL && bytes);
    if (contiguousRefuse) return NULL;
    for (i = 0; i < sizeof(contiguous) / sizeof(contiguous[0]) && contiguous[i].Va; ++i) {}
    if (i == sizeof(contiguous) / sizeof(contiguous[0])) return NULL;
    va = mmap(NULL, (bytes + 0xfff) & ~0xfffUL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    if (va == MAP_FAILED) return NULL;
    contiguous[i].Va = va;
    contiguous[i].Bytes = bytes;
    contiguous[i].Low = (BOOLEAN)(contiguousLowNext != 0);
    if (contiguousLowNext) --contiguousLowNext;
    ++contiguousAllocs;
    if (contiguousOnAllocate) {
        void (*interleave)(void) = contiguousOnAllocate;
        contiguousOnAllocate = NULL;
        interleave();
    }
    return va;
}

VOID MmFreeContiguousMemory(PVOID base)
{
    unsigned i;
    for (i = 0; i < sizeof(contiguous) / sizeof(contiguous[0]); ++i)
        if (base && contiguous[i].Va == base) {
            munmap(base, (contiguous[i].Bytes + 0xfff) & ~0xfffUL);
            contiguous[i].Va = NULL;
            ++contiguousFrees;
            return;
        }
    CHECK(!"MmFreeContiguousMemory of a block not allocated");
}

static PVOID hostName(const char *name)
{
    UNICODE_STRING key;
    WCHAR wide[80];
    unsigned i;
    if (!strcmp(name, "WkNdisRouteA2")) return (PVOID)WkNdisRouteA2;
    if (!strcmp(name, "WkNdisRouteARequestReset")) return (PVOID)WkNdisRouteARequestReset;
    /* As WDMHOST.SYS: the host loaded and told that deletions are reported,
     * and this test's kernel reporting them, before the layer reads it. */
    if (!strcmp(name, "WkNdisHostOwns")) {
        WkNdisDeviceDeleted(NULL);
        kern_delete_report(WkNdisDeviceDeleting, WkNdisDeviceDeleted);
        return (PVOID)WkNdisHostOwns;
    }
    if (!strcmp(name, "WkNdisHostDispatch")) return (PVOID)WkNdisHostDispatch;
    if (!strcmp(name, "WkNdisHostRetired")) return (PVOID)WkNdisHostRetired;
    for (i = 0; name[i]; ++i) {
        if (i + 1 >= sizeof(wide) / sizeof(wide[0])) return NULL;
        wide[i] = (WCHAR)name[i];
    }
    wide[i] = 0;
    RtlInitUnicodeString(&key, wide);
    return NdisGetRoutineAddress(&key);
}

static VOID nativeProperty(PVOID h, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo, PDEVICE_OBJECT *next,
    PVOID *rawOut, PVOID *cookedOut)
{
    hostProperty(h, pdo, fdo, next, rawOut, cookedOut);
    /* Full lists that name PCIBus but fail record 0112's checks (no
     * interrupt vector): positive PCI evidence, no usable list. */
    if (breakFull && rawOut && *rawOut && cookedOut && *cookedOut) {
        static struct { CM_RESOURCE_LIST List; CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[2]; } broken;
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
        memcpy(&broken, &translated, sizeof(broken));
        d = broken.List.List[0].PartialResourceList.PartialDescriptors;
        d[2].u.Interrupt.Vector = 0;
        *cookedOut = &broken.List;
    }
    if (hideLists) {
        if (rawOut) *rawOut = NULL;
        if (cookedOut) *cookedOut = NULL;
    }
}

/* The lower initialize's wrapper configuration context, as the route hands
 * it out: a token distinct from the lower handle, which the native query
 * insists on (NdisMQueryAdapterResources takes the context, not the handle). */
static PVOID nativeConfiguration(PVOID lower)
{
    return lower ? (PVOID)((ULONG_PTR)lower | 1) : NULL;
}

static VOID nativeQuery(WKN_STATUS *status, PVOID h, PVOID out, PUINT size)
{
    CHECK(((ULONG_PTR)h & 1) != 0);
    ++queryCalls;
    hostQuery(status, (PVOID)((ULONG_PTR)h & ~(ULONG_PTR)1), out, size);
    if (failQuery) *status = WKN6_STATUS_FAILURE;
    if (emptyPartial && *status == WKN6_STATUS_SUCCESS) ((PCM_PARTIAL_RESOURCE_LIST)out)->Count = 0;
    if ((oddInterrupt || otherLine) && *status == WKN6_STATUS_SUCCESS) {
        PCM_PARTIAL_RESOURCE_LIST part = out;
        ULONG i;
        for (i = 0; i < part->Count; ++i)
            if (part->PartialDescriptors[i].Type == CmResourceTypeInterrupt) {
                if (oddInterrupt) {
                    /* As NDIS.VXD might write it: undetermined, latched. */
                    part->PartialDescriptors[i].ShareDisposition = 0;
                    part->PartialDescriptors[i].Flags = CM_RESOURCE_INTERRUPT_LATCHED;
                }
                if (otherLine) part->PartialDescriptors[i].u.Interrupt.Level = part->PartialDescriptors[i].u.Interrupt.Vector = 10;
            }
    }
    if (breakPartial && *status == WKN6_STATUS_SUCCESS) {
        PCM_PARTIAL_RESOURCE_LIST part = out;
        ULONG i;
        for (i = 0; i < part->Count; ++i)
            if (part->PartialDescriptors[i].Type == CmResourceTypeInterrupt)
                part->PartialDescriptors[i].u.Interrupt.Vector = 0;
    }
}

static ULONG nativeRead(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{
    CHECK(slot == 0);
    /* The read NDIS.VXD may give a device it finds no configuration space
     * for: none at all, or a vendor word of FFFFh. */
    if (slotFails) return 0;
    if (slotEmpty) {
        memset(buffer, 0xff, length);
        return length;
    }
    return hostRead(h, 3, offset, buffer, length);
}

static ULONG nativeWrite(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{
    CHECK(slot == 0);
    ++slotWrites;
    /* A BAR that keeps the sizing ones: its restore is dropped. */
    if (stickyBar && offset == 0x14 && length == 4 && *(ULONG *)buffer != 0xffffffffUL) return length;
    return hostWrite(h, 3, offset, buffer, length);
}

static WKN_STATUS nativeMap(PVOID *va, PVOID h, PHYSICAL_ADDRESS pa, UINT length)
{
    if (refuseMap) {
        *va = NULL;
        return WKN6_STATUS_RESOURCES;
    }
    return hostMap(va, h, pa, length);
}

static WKN_STATUS nativeMaps(PVOID h, UINT channel, ULONG size, ULONG count, ULONG maximum)
{
    ++mapRegisterCalls;
    CHECK(kern_irql() == PASSIVE_LEVEL && !channel && size == 1 && count == 1 && maximum == 0x4000);
    if (refuseMaps) return WKN6_STATUS_RESOURCES;
    return hostMaps(h, channel, size, count, maximum);
}

static VOID nativeFreeMaps(PVOID h)
{
    ++mapRegisterFrees;
    hostFreeMaps(h);
}

static VOID nativeAllocShared(PVOID h, ULONG bytes, BOOLEAN cached, PVOID *va, PHYSICAL_ADDRESS *pa)
{
    if (!sharedLeft) {
        *va = NULL;
        pa->QuadPart = 0;
        return;
    }
    if (sharedLeft > 0) --sharedLeft;
    hostAllocShared(h, bytes, cached, va, pa);
    if (*va && lowNext && lowGiven < sizeof(lowBlocks) / sizeof(lowBlocks[0])) {
        --lowNext;
        lowBlocks[lowGiven].Va = *va;
        lowBlocks[lowGiven].Pa = pa->QuadPart;
        pa->QuadPart = 0x9000LL + (LONGLONG)(lowGiven % 100) * 0x2000LL;
        ++lowGiven;
    }
    if (*va && pageCount < sizeof(pages) / sizeof(pages[0])) {
        pages[pageCount].Va = *va;
        pages[pageCount++].Pa = pa->QuadPart;
    }
}

static VOID nativeFreeShared(PVOID h, ULONG bytes, BOOLEAN cached, PVOID va, PHYSICAL_ADDRESS pa)
{
    unsigned i;
    for (i = 0; i < lowGiven; ++i)
        if (lowBlocks[i].Va == va) {
            CHECK(pa.QuadPart == 0x9000LL + (LONGLONG)(i % 100) * 0x2000LL);
            pa.QuadPart = lowBlocks[i].Pa;
            lowBlocks[i].Va = NULL;
            ++lowFrees;
            break;
        }
    ++sharedFrees;
    hostFreeShared(h, bytes, cached, va, pa);
}

/* The page of native shared memory at a physical address, the latest given. */
static PUCHAR pageOf(LONGLONG pa)
{
    unsigned i = pageCount;
    while (i--)
        if (pages[i].Pa == pa) return pages[i].Va;
    CHECK(!"a list element outside the native shared memory");
    return NULL;
}

static BOOLEAN WK6_API nativeLater(WK6_LATER *, VOID (WK6_API *)(WK6_LATER *));
static BOOLEAN WK6_API nativeLaterCancel(WK6_LATER *);

static PVOID nativeLookup(const char *name)
{
    if (!strcmp(name, "NdisMGetDeviceProperty")) {
        hostProperty = (PROPERTY)hostName(name);
        return (PVOID)nativeProperty;
    }
    if (!strcmp(name, "WkN6Sys9xConfiguration")) return (PVOID)nativeConfiguration;
    if (!strcmp(name, "WkN6Sys9xLater")) return (PVOID)nativeLater;
    if (!strcmp(name, "WkN6Sys9xLaterCancel")) return (PVOID)nativeLaterCancel;
    if (!strcmp(name, "NdisMQueryAdapterResources")) {
        hostQuery = (QUERY)hostName(name);
        return (PVOID)nativeQuery;
    }
    if (!strcmp(name, "NdisReadPciSlotInformation")) {
        hostRead = (SLOT)hostName(name);
        return (PVOID)nativeRead;
    }
    if (!strcmp(name, "NdisWritePciSlotInformation")) {
        hostWrite = (SLOT)hostName(name);
        return (PVOID)nativeWrite;
    }
    if (!strcmp(name, "NdisMMapIoSpace")) {
        hostMap = (MAP)hostName(name);
        return (PVOID)nativeMap;
    }
    if (!strcmp(name, "NdisMAllocateMapRegisters")) {
        hostMaps = (MAPS)hostName(name);
        return (PVOID)nativeMaps;
    }
    if (!strcmp(name, "NdisMAllocateSharedMemory")) {
        hostAllocShared = (ALLOC_SHARED)hostName(name);
        return (PVOID)nativeAllocShared;
    }
    if (!strcmp(name, "NdisMFreeSharedMemory")) {
        hostFreeShared = (FREE_SHARED)hostName(name);
        return (PVOID)nativeFreeShared;
    }
    if (!strcmp(name, "NdisMFreeMapRegisters")) {
        hostFreeMaps = (FREE_MAPS)hostName(name);
        return (PVOID)nativeFreeMaps;
    }
    return hostName(name);
}

static WKN6_OBJECT_HEADER header(unsigned type, unsigned revision, unsigned size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = (WKN6_U8)type;
    h.Revision = (WKN6_U8)revision;
    h.Size = (WKN6_U16)size;
    return h;
}

static BOOLEAN WK6_API isr(PVOID context, PBOOLEAN queueDefault, PULONG targets)
{
    (void)context;
    *queueDefault = TRUE;
    *targets = 0;
    return TRUE;
}

BOOLEAN NTAPI WkN6Sys9xInsertPrivateDpc(PKDPC dpc, PVOID first, PVOID second);

static KDPC privateDpc;
static unsigned privateRuns;
static int continueRing;

static VOID NTAPI privateCallback(PKDPC dpc, PVOID context, PVOID first, PVOID second)
{
    CHECK(kern_irql() == DISPATCH_LEVEL && dpc == &privateDpc && context == &continueRing);
    CHECK(first == &privateRuns && second == &privateDpc);
    if (++privateRuns == 1)
        CHECK(WkN6Sys9xInsertPrivateDpc(dpc, first, second));
}

static unsigned dpcRuns;
static PVOID dpcContextSeen;
static VOID WK6_API interruptDpc(PVOID context, PVOID dpcContext, PVOID throttle, PVOID reserved)
{
    (void)context; (void)throttle; (void)reserved;
    CHECK(kern_irql() == DISPATCH_LEVEL);
    ++dpcRuns;
    dpcContextSeen = dpcContext;
    if (continueRing) {
        CHECK(WkN6Sys9xInsertPrivateDpc(&privateDpc, &privateRuns, &privateDpc));
        CHECK(!WkN6Sys9xInsertPrivateDpc(&privateDpc, &privateRuns, &privateDpc));
    }
}

/* Record 0119, section 4.12: the route's event-time queue as the hardware
 * code is given it, one entry at a time here. An entry that waits is not
 * taken twice; a waiting entry can be taken off. */
static WK6_LATER *laterWaiting;
static unsigned laterQueued, laterMerged, laterCancelled;

static BOOLEAN WK6_API nativeLater(WK6_LATER *later, VOID (WK6_API *run)(WK6_LATER *))
{
    CHECK(kern_irql() == DISPATCH_LEVEL && run != NULL);
    if (later->Next) {
        ++laterMerged;
        return FALSE;
    }
    CHECK(!laterWaiting);
    later->Next = later;
    later->Run = run;
    laterWaiting = later;
    ++laterQueued;
    return TRUE;
}

static BOOLEAN WK6_API nativeLaterCancel(WK6_LATER *later)
{
    if (laterWaiting != later) return FALSE;
    laterWaiting = NULL;
    later->Next = NULL;
    ++laterCancelled;
    return TRUE;
}

/* Event time: the native timer's function runs the waiting entry at
 * DISPATCH_LEVEL. */
static void runLater(void)
{
    WK6_LATER *later = laterWaiting;
    KIRQL old;
    CHECK(later != NULL);
    if (!later) return;
    laterWaiting = NULL;
    later->Next = NULL;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    later->Run(later);
    KeLowerIrql(old);
}

static INTERRUPT_CHARS interruptChars(void)
{
    INTERRUPT_CHARS c;
    memset(&c, 0, sizeof(c));
    c.Header = header(0x84, 1, sizeof(c));
    c.InterruptHandler = isr;
    c.InterruptDpcHandler = interruptDpc;
    return c;
}

static VOID WK6_API processList(PDEVICE_OBJECT device, PVOID reserved, PSCATTER_GATHER_LIST list, PVOID context)
{
    CHECK(device && !reserved && list && kern_irql() == DISPATCH_LEVEL);
    (void)context;
    ++processCalls;
    lastList = list;
    if (heldCount < sizeof(held) / sizeof(held[0])) held[heldCount++] = list;
}

/* Record 0149: a request as the test miniport tracks it. */
typedef struct {
    unsigned Done;
    PVOID Va;
    PHYSICAL_ADDRESS Pa;
    ULONG Bytes;
    unsigned HaltsAtDone;
    BOOLEAN FreeInline;
} ASYNC_REQUEST;
static unsigned asyncCompletions;
extern volatile BOOLEAN Wk6HwTestHoldShared;

static VOID WK6_API sharedDone(PVOID ctx, PVOID va, PHYSICAL_ADDRESS *pa, ULONG bytes, PVOID context)
{
    ASYNC_REQUEST *r = context;
    CHECK(ctx == &adapterContext && kern_irql() == PASSIVE_LEVEL && !kern_locks());
    CHECK(r && pa && ++r->Done == 1);
    ++asyncCompletions;
    r->Va = va;
    r->Pa = *pa;
    r->Bytes = bytes;
    r->HaltsAtDone = halts;
    CHECK(va || !pa->QuadPart);
    CHECK(!va || (ULONGLONG)pa->QuadPart + bytes - 1 <= 0xffffffffULL);
    if (va && r->FreeInline) {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMFreeSharedMemory(adapterHandle, bytes, TRUE, va, *pa);
        KeLowerIrql(old);
        r->Va = NULL;
    }
}

static void waitAsync(unsigned count)
{
    unsigned waited;
    for (waited = 0; waited < 1000 && (asyncCompletions < count || kern_work_pending()); ++waited) kern_sleep(1);
    CHECK(asyncCompletions == count && !kern_work_pending());
}

static SG_DESCRIPTION sgDescription(void)
{
    SG_DESCRIPTION d;
    memset(&d, 0, sizeof(d));
    d.Header = header(0x83, 1, sizeof(d));
    d.Flags = 1;                         /* NDIS_SG_DMA_64_BIT_ADDRESS: held to 32 bits here */
    d.MaximumPhysicalMapping = 0x4000;
    d.ProcessSGListHandler = processList;
    d.SharedMemAllocateCompleteHandler = (PVOID)sharedDone;
    return d;
}

/* ------------------------------------------------------------ the miniport */

static int initFails;                       /* record 0129: a failing MiniportInitializeEx */
static WKN6_STATUS WK6_API imageInitialize(PVOID adapter, PVOID context, WK6_INIT_PARAMETERS *init)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES r;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES g;
    WKN6_U32 oids[] = { 0xff010201U };
    WKN6_STATUS status;
    CHECK(context == &driverHandle && kern_irql() == PASSIVE_LEVEL);
    ++initializes;
    adapterHandle = adapter;
    initResources = init->AllocatedResources;
    memset(&r, 0, sizeof(r));
    r.Header = header(WKN6_OBJECT_ADAPTER_REGISTRATION, 1, WKN6_SIZE_REGISTRATION_1);
    r.MiniportAdapterContext = &adapterContext;
    r.AttributeFlags = WKN6_SURPRISE_REMOVE_OK | WKN6_BUS_MASTER;
    r.InterfaceType = PCIBus;
    CHECK(NdisMSetMiniportAttributes(adapter, &r.Header) == WKN6_STATUS_SUCCESS);
    memset(&g, 0, sizeof(g));
    g.Header = header(WKN6_OBJECT_ADAPTER_GENERAL, 2, WKN6_SIZE_GENERAL_2);
    g.MediaType = WKN6_MEDIUM_802_3;
    g.MtuSize = 1500;
    g.LookaheadSize = 128;
    g.MaxMulticastListSize = 1;
    g.SupportedPacketFilters = 1;
    g.MacAddressLength = sizeof(address);
    g.MaxXmitLinkSpeed = g.MaxRcvLinkSpeed = 100000000;
    g.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    g.SupportedOidList = oids;
    g.SupportedOidListLength = sizeof(oids);
    memcpy(g.PermanentMacAddress, address, sizeof(address));
    memcpy(g.CurrentMacAddress, address, sizeof(address));
    status = NdisMSetMiniportAttributes(adapter, &g.Header);
    {
        SG_DESCRIPTION d = sgDescription();
        PVOID handle = &handle;
        unsigned before = mapRegisterCalls, frees = mapRegisterFrees;
        lastDmaStatus = NdisMRegisterScatterGatherDma(adapter, &d, &handle);
        dmaHandle = lastDmaStatus == WKN6_STATUS_SUCCESS ? handle : NULL;
        lastListSize = d.ScatterGatherListSize;
        if (todo == DO_USB) {
            CHECK(lastDmaStatus == WKN6_STATUS_NOT_SUPPORTED && !handle && !initResources);
            return status;
        }
        if (todo == DO_NOBOUNCE) {
            /* Too few bounce pages: refused before any handle, the native
             * map registers it took given back at once, so a second
             * registration asks for them again. */
            CHECK(lastDmaStatus == WKN6_STATUS_RESOURCES && !handle && mapRegisterCalls == before + 1);
            CHECK(mapRegisterFrees == frees + 1);
            lastDmaStatus = NdisMRegisterScatterGatherDma(adapter, &d, &handle);
            CHECK(lastDmaStatus == WKN6_STATUS_RESOURCES && !handle && mapRegisterCalls == before + 2);
            CHECK(mapRegisterFrees == frees + 2);
            return status;
        }
        if (todo == DO_NOMAPS) {
            /* The native map registers refused: the registration fails with
             * their status, nothing left. */
            CHECK(lastDmaStatus == WKN6_STATUS_RESOURCES && !handle && mapRegisterCalls == before + 1);
            sharedVa = &sharedVa;
            NdisMAllocateSharedMemory(adapter, 4096, TRUE, &sharedVa, &sharedPa);
            CHECK(!sharedVa && !sharedPa.QuadPart);
            return status;
        }
        CHECK(lastDmaStatus == WKN6_STATUS_SUCCESS && handle && mapRegisterCalls == before + 1);
        /* One element per page of the 16 KB maximum mapping. */
        CHECK(lastListSize == offsetof(SCATTER_GATHER_LIST, Elements) + 4 * sizeof(SCATTER_GATHER_ELEMENT));
        NdisMAllocateSharedMemory(adapter, 4096, TRUE, &sharedVa, &sharedPa);
        CHECK(sharedVa && sharedPa.QuadPart);
    }
    {
        INTERRUPT_CHARS c = interruptChars();
        PVOID handle = NULL;
        PCM_PARTIAL_RESOURCE_DESCRIPTOR line = NULL;
        ULONG i;
        CHECK(initResources != NULL);
        for (i = 0; initResources && i < initResources->Count; ++i)
            if (initResources->PartialDescriptors[i].Type == CmResourceTypeInterrupt)
                line = &initResources->PartialDescriptors[i];
        CHECK(line != NULL);
        if (line) kern_irq_expect(line->u.Interrupt.Vector, (KIRQL)line->u.Interrupt.Level, 1, TRUE, LevelSensitive);
        CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_SUCCESS && handle);
        interruptHandle = handle;
    }
    return initFails ? WKN6_STATUS_FAILURE : status;
}

static VOID WK6_API imageHalt(PVOID ctx, WKN6_U32 action)
{
    (void)action;
    CHECK(ctx == &adapterContext && kern_irql() == PASSIVE_LEVEL);
    ++halts;
    /* Everything is left for the layer to take back after the halt. */
}

static WKN6_STATUS WK6_API imageSucceed2(PVOID ctx, PVOID parameters) { (void)ctx; (void)parameters; return WKN6_STATUS_SUCCESS; }
static WKN6_STATUS WK6_API imageOid(PVOID ctx, WKN6_OID_REQUEST *request) { (void)ctx; (void)request; return WKN6_STATUS_SUCCESS; }
static VOID WK6_API imageSend(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 flags)
{ (void)ctx; (void)list; (void)port; (void)flags; }
static VOID WK6_API imageReturn(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags) { (void)ctx; (void)list; (void)flags; }
static WKN6_STATUS WK6_API imageReset(PVOID ctx, PBOOLEAN addressing) { (void)ctx; *addressing = FALSE; return WKN6_STATUS_SUCCESS; }
static VOID WK6_API imageTwo(PVOID ctx, PVOID x) { (void)ctx; (void)x; }
static VOID WK6_API imageAction(PVOID ctx, WKN6_U32 action) { (void)ctx; (void)action; }
static VOID WK6_API imageUnload(PDRIVER_OBJECT object) { (void)object; NdisMDeregisterMiniportDriver(driverHandle); }

static WKN6_MINIPORT_DRIVER_CHARACTERISTICS characteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    memset(&c, 0, sizeof(c));
    c.Header = header(WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, 2, WKN6_SIZE_CHARACTERISTICS_2);
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = 20;
    c.InitializeHandlerEx = (PVOID)imageInitialize;
    c.HaltHandlerEx = (PVOID)imageHalt;
    c.UnloadHandler = (PVOID)imageUnload;
    c.PauseHandler = (PVOID)imageSucceed2;
    c.RestartHandler = (PVOID)imageSucceed2;
    c.OidRequestHandler = (PVOID)imageOid;
    c.SendNetBufferListsHandler = (PVOID)imageSend;
    c.ReturnNetBufferListsHandler = (PVOID)imageReturn;
    c.CancelSendHandler = (PVOID)imageTwo;
    c.ResetHandlerEx = (PVOID)imageReset;
    c.DevicePnPEventNotifyHandler = (PVOID)imageTwo;
    c.ShutdownHandlerEx = (PVOID)imageAction;
    c.CancelOidRequestHandler = (PVOID)imageTwo;
    c.DirectOidRequestHandler = (PVOID)imageOid;
    c.CancelDirectOidRequestHandler = (PVOID)imageTwo;
    return c;
}

/* ------------------------------------------------------------ the scenario */

static void buildLists(void)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
    memset(&raw, 0, sizeof(raw));
    raw.List.Count = 1;
    raw.List.List[0].InterfaceType = PCIBus;
    raw.List.List[0].BusNumber = 2;
    raw.List.List[0].PartialResourceList.Version = raw.List.List[0].PartialResourceList.Revision = 1;
    raw.List.List[0].PartialResourceList.Count = 3;
    d = raw.List.List[0].PartialResourceList.PartialDescriptors;
    d[0].Type = CmResourceTypePort;
    d[0].Flags = CM_RESOURCE_PORT_IO;
    d[0].u.Port.Start.QuadPart = 0x100;
    d[0].u.Port.Length = 16;
    d[1].Type = CmResourceTypeMemory;
    d[1].u.Memory.Start.QuadPart = 0x8000;
    d[1].u.Memory.Length = 256;
    d[2].Type = CmResourceTypeInterrupt;
    d[2].ShareDisposition = CmResourceShareShared;
    d[2].u.Interrupt.Level = 11;
    d[2].u.Interrupt.Vector = 11;
    d[2].u.Interrupt.Affinity = 1;
    memcpy(&translated, &raw, sizeof(translated));
    d = translated.List.List[0].PartialResourceList.PartialDescriptors;
    d[2].u.Interrupt.Level = 0x10;
    d[2].u.Interrupt.Vector = 0x3b;
}

static PDEVICE_OBJECT startAdapter(unsigned what, int pci, int succeeds)
{
    PDEVICE_OBJECT pdo = kern_make_pdo();
    NTSTATUS status;
    kern_dma_count = 0;                     /* the event log holds 256: 64 bounce pages a start */
    todo = what;
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    if (!pci) status = kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE);
    else {
        kern_pci_location(pdo, 2, 3, 0);
        status = kern_pci_start(pdo->AttachedDevice, &raw.List, &translated.List);
    }
    CHECK(succeeds ? NT_SUCCESS(status) : !NT_SUCCESS(status));
    return pdo;
}

static void stopAdapter(PDEVICE_OBJECT pdo)
{
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    kern_quiesce();
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}

/* At DISPATCH_LEVEL (raise) or the caller's PASSIVE_LEVEL; flags 1 toward
 * the device. */
static WKN6_STATUS allocSg(PVOID dma, WKN6_NET_BUFFER *nb, WKN6_U32 flags, int raise)
{
    KIRQL old = PASSIVE_LEVEL;
    WKN6_STATUS status;
    if (raise) KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = NdisMAllocateNetBufferSGList(dma, nb, nb, flags, NULL, 0);
    if (raise) KeLowerIrql(old);
    return status;
}

static VOID freeSg(PVOID dma, PVOID list, WKN6_NET_BUFFER *nb)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    NdisMFreeNetBufferSGList(dma, list, nb);
    KeLowerIrql(old);
}

/* The test's data, page aligned, and NET_BUFFERs over MDL chains of it. */
static UCHAR data[0x7000];
static PUCHAR dataBase(void)
{
    return (PUCHAR)(((ULONG_PTR)data + PAGE_SIZE - 1) & ~((ULONG_PTR)PAGE_SIZE - 1));
}

static PMDL makeMdl(PUCHAR va, ULONG bytes)
{
    PMDL m = IoAllocateMdl(va, bytes, FALSE, FALSE, NULL);
    CHECK(m != NULL);
    MmBuildMdlForNonPagedPool(m);
    return m;
}

static WKN6_NET_BUFFER chainOf(PMDL *mdls, unsigned count, ULONG offset)
{
    WKN6_NET_BUFFER nb;
    ULONG total = 0;
    unsigned i;
    for (i = 0; i < count; ++i) {
        mdls[i]->Next = i + 1 < count ? mdls[i + 1] : NULL;
        total += MmGetMdlByteCount(mdls[i]);
    }
    memset(&nb, 0, sizeof(nb));
    nb.CurrentMdl = mdls[0];
    nb.CurrentMdlOffset = offset;
    nb.DataLength = total - offset;
    return nb;
}

static void freeMdls(PMDL *mdls, unsigned count)
{
    while (count--) IoFreeMdl(mdls[count]);
}

/* A list over the bounce pages: one element per page of the bytes from the
 * start of CurrentMdl, each page of the native shared memory, the bytes
 * those of the chain (expect, length). */
static void listHolds(PSCATTER_GATHER_LIST list, const UCHAR *expect, ULONG length)
{
    ULONG i, at = 0;
    CHECK(list->NumberOfElements == (length + PAGE_SIZE - 1) / PAGE_SIZE);
    for (i = 0; i < list->NumberOfElements; ++i) {
        ULONG run = length - at < PAGE_SIZE ? length - at : PAGE_SIZE;
        PUCHAR page = pageOf(list->Elements[i].Address.QuadPart);
        CHECK(list->Elements[i].Length == run && list->Elements[i].Address.QuadPart < 0x100000000LL);
        CHECK(page && !memcmp(page, expect + at, run));
        at += run;
    }
}

typedef struct {
    PSCATTER_GATHER_LIST List;
    const UCHAR *Expected;
    ULONG Length;
    unsigned Calls;
    BOOLEAN Write, FreeInline;
} RAW_9X_COMPLETION;

static VOID WK6_API raw9xComplete(PDEVICE_OBJECT fdo, PVOID reserved, PSCATTER_GATHER_LIST list, PVOID context)
{
    RAW_9X_COMPLETION *done = context;
    CHECK(fdo && !reserved && list == done->List && kern_irql() == DISPATCH_LEVEL);
    ++done->Calls;
    listHolds(list, done->Expected, done->Length);
    if (done->FreeInline) NdisFreeScatterGatherList(adapterHandle, list, done->Write);
}

static void raw9xChecks(PUCHAR base)
{
    ULONGLONG storage[64];
    UCHAR expect[0x1010];
    const ULONG first = 0xfe0, second = sizeof(expect) - first;
    PMDL a = makeMdl(base + 0x10, 0xff0), b = makeMdl(base + 0x3000, 0x40);
    WK6_RAW_SG_PARAMETERS p;
    RAW_9X_COMPLETION done;
    PVOID replacement;
    SG_DESCRIPTION d = sgDescription();
    unsigned mapsBefore = mapRegisterCalls, i;
    UCHAR prefix = base[0x1f], suffix = base[0x3000 + second];
    a->Next = b;
    memcpy(expect, base + 0x20, first);
    memcpy(expect + first, base + 0x3000, second);
    memset(&done, 0, sizeof(done));
    done.List = (PSCATTER_GATHER_LIST)storage;
    done.Expected = expect;
    done.Length = sizeof(expect);
    memset(&p, 0, sizeof(p));
    p.Header.Type = 0x80;
    p.Header.Revision = 1;
    p.Header.Size = WK6_SIZE_RAW_SG_1;
    p.Flags = 1;
    p.Mdl = a;
    p.CurrentVa = base + 0x20;
    p.Length = sizeof(expect);
    p.ProcessSGListHandler = raw9xComplete;
    p.Context = &done;
    p.ScatterGatherListBuffer = done.List;
    p.ScatterGatherListBufferSize = 1;
    CHECK(NdisBuildScatterGatherList(dmaHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_BUFFER_TOO_SHORT);
    CHECK(p.ScatterGatherListBufferSizeNeeded == FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) +
        2 * sizeof(SCATTER_GATHER_ELEMENT));
    CHECK(!done.Calls);
    p.ScatterGatherListBufferSize = p.ScatterGatherListBufferSizeNeeded;
    storage[0] = 0x1234;
    p.Length = 0;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.Length = sizeof(expect);
    a->Next = NULL;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    a->Next = b;
    p.ScatterGatherListBuffer = NULL;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(!done.Calls && storage[0] == 0x1234);
    p.ScatterGatherListBuffer = done.List;
    done.FreeInline = done.Write = TRUE;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_SUCCESS && done.Calls == 1);
    CHECK(!memcmp(base + 0x20, expect, first) && !memcmp(base + 0x3000, expect + first, second));

    done.FreeInline = done.Write = FALSE;
    p.Flags = 0;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_SUCCESS && done.Calls == 2);
    NdisMDeregisterScatterGatherDma(dmaHandle);
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &replacement) == WKN6_STATUS_SUCCESS);
    CHECK(replacement != dmaHandle && mapRegisterCalls == mapsBefore);
    dmaHandle = replacement;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    for (i = 0; i < done.List->NumberOfElements; ++i)
        memset(pageOf(done.List->Elements[i].Address.QuadPart), 0xa5, done.List->Elements[i].Length);
    NdisFreeScatterGatherList(adapterHandle, done.List, TRUE);
    for (i = 0; i < first; ++i) CHECK(base[0x20 + i] == 0xa5);
    for (i = 0; i < second; ++i) CHECK(base[0x3000 + i] == 0xa5);
    CHECK(base[0x1f] == prefix && base[0x3000 + second] == suffix);
    pageOf(done.List->Elements[0].Address.QuadPart)[0] = 0x23;
    NdisFreeScatterGatherList(adapterHandle, done.List, FALSE);
    CHECK(base[0x20] == 0xa5);
    memcpy(base + 0x20, expect, first);
    memcpy(base + 0x3000, expect + first, second);
    IoFreeMdl(b);
    IoFreeMdl(a);
}

static void raw9xAbandonChecks(PUCHAR base)
{
    ULONGLONG storage[16];
    WK6_RAW_SG_PARAMETERS p = {0};
    RAW_9X_COMPLETION done = {0};
    PMDL mdl = makeMdl(base, 32);
    long pool = kern_outstanding(KM_POOL);
    PDEVICE_OBJECT pdo = startAdapter(DO_FULL, 1, 1);
    unsigned shared = sharedFrees, maps = mapRegisterFrees;
    static const char abandoned[] =
        "wkndis6: 1 raw scatter-gather mappings abandoned by miniport at halt\n";
    unsigned lines = kern_logged_line(abandoned);

    done.List = (PSCATTER_GATHER_LIST)storage;
    done.Expected = base;
    done.Length = 32;
    p.Header.Type = 0x80;
    p.Header.Revision = 1;
    p.Header.Size = WK6_SIZE_RAW_SG_1;
    p.Mdl = mdl;
    p.CurrentVa = base;
    p.Length = done.Length;
    p.ProcessSGListHandler = raw9xComplete;
    p.Context = &done;
    p.ScatterGatherListBuffer = done.List;
    p.ScatterGatherListBufferSize = sizeof(storage);
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_SUCCESS && done.Calls == 1);
    IoFreeMdl(mdl);
    stopAdapter(pdo);
    CHECK(kern_logged_line(abandoned) == lines + 1);
    CHECK(sharedFrees == shared + 1 + 63 && mapRegisterFrees == maps + 1);
    CHECK(kern_outstanding(KM_POOL) == pool);
}

static unsigned countEvents(unsigned from, unsigned event)
{
    unsigned i, n = 0;
    for (i = from; i < kern_dma_count; ++i) n += kern_dma_events[i] == event;
    return n;
}

static unsigned ownLeft;
static PVOID competingVa;
static PHYSICAL_ADDRESS competingPa;

static void allocateCompetingSlice(void)
{
    NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &competingVa, &competingPa);
}

static void contiguousSlices(void)
{
    static const ULONG lengths[] = {8192, 1, 20480, 32768};
    static const ULONG offsets[] = {0, 8192, 12288, 32768};
    unsigned allocs = contiguousAllocs, back = contiguousFrees, native = sharedFrees;
    PVOID va[4], next;
    PHYSICAL_ADDRESS pa[4], nextPa;
    unsigned i;

    sharedLeft = 0;
    kern_physical_hook = contiguousPhysical;
    for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        NdisMAllocateSharedMemory(adapterHandle, lengths[i], (BOOLEAN)(i & 1), &va[i], &pa[i]);
        CHECK(va[i] && !((ULONG_PTR)va[i] & 0xfff));
        CHECK(va[i] == (PUCHAR)contiguous[0].Va + offsets[i]);
        CHECK(pa[i].QuadPart == contiguousPhysical(contiguous[0].Va) + (LONGLONG)offsets[i]);
        CHECK(contiguous[0].Bytes == 65536 && contiguousAllocs == allocs + 1);
    }

    NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &next, &nextPa);
    CHECK(next && next == contiguous[1].Va && contiguous[1].Bytes == 65536);
    CHECK(nextPa.QuadPart == contiguousPhysical(next) && contiguousAllocs == allocs + 2);

    for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        NdisMFreeSharedMemory(adapterHandle, lengths[i], (BOOLEAN)(i & 1), va[i], pa[i]);
        CHECK(contiguousFrees == back + (i == 3));
    }
    CHECK(!contiguous[0].Va && contiguous[1].Va == next);
    NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, next, nextPa);
    CHECK(contiguousFrees == back + 2 && !contiguous[1].Va);

    contiguousPast4Gb = TRUE;
    NdisMAllocateSharedMemory(adapterHandle, 8192, TRUE, &next, &nextPa);
    CHECK(!next && !nextPa.QuadPart && !contiguous[0].Va);
    CHECK(contiguousAllocs == allocs + 3 && contiguousFrees == back + 3);
    contiguousPast4Gb = FALSE;

    /* The competing call lists its chunk before the first call can list its own. */
    contiguousOnAllocate = allocateCompetingSlice;
    NdisMAllocateSharedMemory(adapterHandle, 4096, FALSE, &next, &nextPa);
    CHECK(!contiguousOnAllocate && !contiguous[0].Va && contiguousAllocs == allocs + 5);
    CHECK(competingVa && competingVa == contiguous[1].Va && contiguousFrees == back + 4);
    CHECK(next == (PUCHAR)competingVa + 4096 && nextPa.QuadPart == competingPa.QuadPart + 4096);
    CHECK(sharedFrees == native);
    kern_physical_hook = NULL;

    /* Both slices from the surviving chunk are left for halt. */
    sharedLeft = -1;
    ownLeft = 2;
}

/* After the halt: the miniport's block and the 64 bounce pages given back,
 * then the native map registers. */
static void leftBehindChecks(PDEVICE_OBJECT pdo)
{
    unsigned first = kern_dma_count = 0, frees = mapRegisterFrees, shared = sharedFrees;
    unsigned contiguous = contiguousFrees;
    unsigned lines = kern_logged_line("wkndis6: NdisMFreeSharedMemory of 4096 bytes after the halt, for the miniport\n");
    stopAdapter(pdo);
    CHECK(halts && !kern_irq_connected());
    CHECK(kern_logged_line("wkndis6: NdisMFreeSharedMemory of 4096 bytes after the halt, for the miniport\n") == lines + 1 + ownLeft);
    CHECK(sharedFrees == shared + 1 + 64 && mapRegisterFrees == frees + 1);
    CHECK(countEvents(first, KD_FREE_MAP) >= 1);
    if (ownLeft) {
        CHECK(contiguousFrees == contiguous + 1 && contiguousFrees == contiguousAllocs);
        ownLeft = 0;
    }
}

static void run(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    PDEVICE_OBJECT pdo;
    WKN6_NET_BUFFER nb;
    PUCHAR base;
    long pool;
    unsigned events, before, i;
    (void)unused;
    kern_physical_fold(1);
    kern_dma_layer = TRUE;
    kern_dma_distinct_physical(1);          /* each bounce page its own physical address */
    /* The adapter's configuration space: BAR0 the port, BAR1 the memory,
     * the interrupt line IRQ 11 (the raw list's). */
    kern_pci_config(0x10, 0x101);
    kern_pci_config(0x14, 0x8000);
    kern_pci_config(0x3c, 11);
    kern_pci_bar_size(0x10, 0x20);
    kern_pci_bar_size(0x14, 0x1000);
    kern_host_key("\\Registry\\Machine\\Pci9xTest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Pci9xTest");
    /* Route A requires the host backend to report device deletions before binding. */
    WkNdisDeviceDeleted(NULL);
    kern_delete_report(WkNdisDeviceDeleting, WkNdisDeviceDeleted);
    CHECK(Wk6BindLowerNames(nativeLookup));
    {
        /* Record 0119, easy-names amendment: the 98 family runs one processor, whatever
         * the test kernel's count, and has no KeSetTimerEx to look up. */
        KAFFINITY mask = 0;
        CHECK(NdisSystemActiveProcessorCount(&mask) == 1 && mask == 1);
        CHECK(NdisGroupActiveProcessorCount(0) == 1 && NdisCurrentProcessorIndex() == 0);
        CHECK(!Wk6SetPeriodicKernelTimer(&mask, 10));
    }
    driverObject = kern_make_driver();
    CHECK(NdisMRegisterMiniportDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    WkNdisNodes();
    buildLists();
    pool = kern_outstanding(KM_POOL);

    /* A USB adapter: no lists, no PCI configuration space; nothing PCI, no
     * resource query, no configuration write, even with the lists hidden;
     * served without hardware resources, whether the slot read answers FFFFh
     * (no PCI configuration space) or fails (the bus unknown), each traced. */
    {
        static const char none[] = "wkndis6: no PCI configuration space: the adapter is served without hardware resources\n";
        static const char unknown[] = "wkndis6: the adapter's bus is unknown (no PCI configuration space read): served without hardware resources\n";
        unsigned lines = kern_logged_line(none) + kern_logged_line(unknown);
        before = initializes;
        pdo = startAdapter(DO_USB, 0, 1);
        stopAdapter(pdo);
        /* The first AddDevice creates the host anchor and supplicant door.
         * Their records stay live across adapter removals. */
        CHECK(kern_named("\\Device\\WkNdis") && kern_named("\\Device\\WkNdisWpa"));
        CHECK(kern_outstanding(KM_POOL) == pool + 2);
        pool = kern_outstanding(KM_POOL);
        hideLists = TRUE;
        pdo = startAdapter(DO_USB, 0, 1);
        stopAdapter(pdo);
        CHECK(initializes == before + 2 && kern_logged_line(none) + kern_logged_line(unknown) == lines + 2);
        slotEmpty = TRUE;
        lines = kern_logged_line(none);
        pdo = startAdapter(DO_USB, 0, 1);
        stopAdapter(pdo);
        CHECK(kern_logged_line(none) == lines + 1);
        slotEmpty = FALSE;
        slotFails = TRUE;
        lines = kern_logged_line(unknown);
        pdo = startAdapter(DO_USB, 0, 1);
        stopAdapter(pdo);
        CHECK(kern_logged_line(unknown) == lines + 1);
        slotFails = FALSE;
        hideLists = FALSE;
        CHECK(initializes == before + 4);
    }
    CHECK(!queryCalls && !slotWrites && !mapRegisterCalls);

    /* Lists through 64 bounce pages of native shared memory under the
     * native map registers; the bytes copied in, the handler called at
     * DISPATCH_LEVEL inside the call, at either level of the caller. */
    for (i = 0; i < sizeof(data); ++i) data[i] = (UCHAR)(i * 7 + 3);
    base = dataBase();
    before = kern_logged_line("wkndis6: scatter-gather DMA through 64 bounce pages of native shared memory\n");
    pdo = startAdapter(DO_FULL, 1, 1);
    CHECK(kern_logged_line("wkndis6: scatter-gather DMA through 64 bounce pages of native shared memory\n") == before + 1);
    CHECK(kern_logged_line("wkndis6: PCI adapter, 3 descriptors from the device property lists, bus interface kept\n") >= 1);
    CHECK(initResources->PartialDescriptors[2].u.Interrupt.Vector == 0x3b);
    raw9xChecks(base);
    {
        PMDL two[2], three[3], one[1];
        UCHAR expect[0x2800];
        PVOID dma = dmaHandle;
        /* Two MDLs, the first crossing a page of the data: one page. */
        two[0] = makeMdl(base + 0xff0, 0x20);
        two[1] = makeMdl(base + 0x2100, 0x40);
        nb = chainOf(two, 2, 4);
        memcpy(expect, base + 0xff0, 0x20);
        memcpy(expect + 0x20, base + 0x2100, 0x40);
        heldCount = 0;
        CHECK(allocSg(dma, &nb, 1, 0) == WKN6_STATUS_SUCCESS && processCalls == 1);
        listHolds(lastList, expect, 0x60);
        /* The page count is private even if the public list header changes. */
        lastList->NumberOfElements = 0;
        freeSg(dma, lastList, &nb);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS && processCalls == 2);
        listHolds(lastList, expect, 0x60);
        freeSg(dma, lastList, &nb);
        /* Three MDLs whose bytes cross a bounce page inside the second: two
         * pages, one element each. */
        three[0] = makeMdl(base, 0xff0);
        three[1] = makeMdl(base + 0x3000, 0x30);
        three[2] = makeMdl(base + 0x2000, 0x20);
        nb = chainOf(three, 3, 0x10);
        memcpy(expect, base, 0xff0);
        memcpy(expect + 0xff0, base + 0x3000, 0x30);
        memcpy(expect + 0x1020, base + 0x2000, 0x20);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS && processCalls == 3);
        listHolds(lastList, expect, 0x1040);
        freeSg(dma, lastList, &nb);
        freeMdls(three, 3);
        /* A frame larger than one page: three pages. */
        one[0] = makeMdl(base + 0x10, 0x2800);
        nb = chainOf(one, 1, 0x10);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS && processCalls == 4);
        listHolds(lastList, base + 0x10, 0x2800);
        freeSg(dma, lastList, &nb);
        freeMdls(one, 1);
        /* No bytes: refused, the handler not called. */
        one[0] = makeMdl(base, 0x10);
        nb = chainOf(one, 1, 0);
        nb.DataLength = 0;
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_RESOURCES && processCalls == 4);
        freeMdls(one, 1);
        /* Past the maximum mapping: refused, the handler not called. */
        one[0] = makeMdl(base, 0x4004);
        nb = chainOf(one, 1, 0);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_RESOURCES && processCalls == 4);
        freeMdls(one, 1);
        /* From the device: the bytes copied in as well (a miniport that
         * sends with the flag clear), and the page's bytes copied back out
         * at the free. */
        one[0] = makeMdl(base + 0x5000, 0x100);
        nb = chainOf(one, 1, 0);
        CHECK(allocSg(dma, &nb, 0, 1) == WKN6_STATUS_SUCCESS && processCalls == 5);
        listHolds(lastList, base + 0x5000, 0x100);
        memset(pageOf(lastList->Elements[0].Address.QuadPart), 0xa5, 0x100);
        freeSg(dma, lastList, &nb);
        CHECK(base[0x5000] == 0xa5 && base[0x50ff] == 0xa5);
        freeMdls(one, 1);
        /* A send the layer built, with the flag clear: its bytes go in, and
         * nothing is copied back at the free, so bytes reused after the
         * send's completion keep what they hold. */
        one[0] = makeMdl(base + 0x5000, 0x100);
        nb = chainOf(one, 1, 0);
        nb.NdisReserved[1] = (WKN6_PTR)(ULONG_PTR)WK6_NB_LAYER_SEND;
        memset(base + 0x5000, 0x3c, 0x100);
        CHECK(allocSg(dma, &nb, 0, 1) == WKN6_STATUS_SUCCESS && processCalls == 6);
        listHolds(lastList, base + 0x5000, 0x100);
        memset(base + 0x5000, 0x11, 0x100);
        freeSg(dma, lastList, &nb);
        CHECK(base[0x5000] == 0x11 && base[0x50ff] == 0x11);
        freeMdls(one, 1);
        /* The pool exhausted: NDIS_STATUS_RESOURCES, traced, then the send
         * taken again once a list is freed. */
        nb = chainOf(two, 2, 4);
        heldCount = 0;
        for (i = 0; i < 64; ++i) CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS);
        CHECK(heldCount == 64 && processCalls == 70);
        before = kern_logged_line("wkndis6: no free bounce pages for a scatter-gather list of 96 bytes\n");
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_RESOURCES && processCalls == 70);
        CHECK(kern_logged_line("wkndis6: no free bounce pages for a scatter-gather list of 96 bytes\n") == before + 1);
        freeSg(dma, held[10], &nb);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS && processCalls == 71);
        held[10] = held[64];
        memcpy(expect, base + 0xff0, 0x20);
        memcpy(expect + 0x20, base + 0x2100, 0x40);
        listHolds(held[10], expect, 0x60);
        /* Freed out of order: the odd lists, then the even ones backwards;
         * every page comes back, so a three-page list fits again. */
        for (i = 1; i < 64; i += 2) freeSg(dma, held[i], &nb);
        for (i = 64; i-- > 0; ) if (!(i & 1)) freeSg(dma, held[i], &nb);
        heldCount = 0;
        for (i = 0; i < 21; ++i) {
            one[0] = makeMdl(base + 0x10, 0x2800);
            nb = chainOf(one, 1, 0x10);
            CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS);
            freeMdls(one, 1);
        }
        CHECK(heldCount == 21);
        one[0] = makeMdl(base + 0x10, 0x2800);
        nb = chainOf(one, 1, 0x10);
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_RESOURCES);
        freeMdls(one, 1);
        nb = chainOf(two, 2, 4);
        for (i = 0; i < 21; ++i) freeSg(dma, held[i], &nb);
        /* A list not made here: ignored, traced. */
        {
            static ULONG_PTR fake[64];
            before = kern_logged_line("wkndis6: NdisMFreeNetBufferSGList of a list not allocated here ignored\n");
            freeSg(dma, &fake[32], &nb);
            CHECK(kern_logged_line("wkndis6: NdisMFreeNetBufferSGList of a list not allocated here ignored\n") == before + 1);
            /* A foreign list at the very start of readable memory, the page
             * before it inaccessible: nothing before the list is read. */
            {
                PUCHAR pages = mmap(NULL, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                CHECK(pages != MAP_FAILED);
                if (pages != MAP_FAILED) {
                    CHECK(!mprotect(pages, 0x1000, PROT_NONE));
                    memset(pages + 0x1000, 0, 0x1000);
                    freeSg(dma, pages + 0x1000, &nb);
                    CHECK(kern_logged_line("wkndis6: NdisMFreeNetBufferSGList of a list not allocated here ignored\n") == before + 2);
                    munmap(pages, 0x2000);
                }
            }
        }
        freeMdls(two, 2);
    }
    {
        /* Bus data through the PDO's interface. */
        USHORT vendor = 0;
        CHECK(NdisMGetBusData(adapterHandle, PCI_WHICHSPACE_CONFIG, 0, &vendor, 2) == 2 && vendor == 0x10ec);
    }
    leftBehindChecks(pdo);
    raw9xAbandonChecks(base);

    /* The halt with two lists still out (the miniport breaking its
     * contract): their pages are not given back; the pool goes with the
     * last list freed after the halt. */
    pdo = startAdapter(DO_FULL, 1, 1);
    {
        PMDL two[2];
        PVOID dma = dmaHandle;
        unsigned shared = sharedFrees;
        two[0] = makeMdl(base + 0xff0, 0x20);
        two[1] = makeMdl(base + 0x2100, 0x40);
        nb = chainOf(two, 2, 4);
        heldCount = 0;
        CHECK(allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS && allocSg(dma, &nb, 1, 1) == WKN6_STATUS_SUCCESS);
        before = kern_logged_line("wkndis6: 2 bounce pages still in scatter-gather lists after the halt are not given back\n");
        stopAdapter(pdo);
        CHECK(kern_logged_line("wkndis6: 2 bounce pages still in scatter-gather lists after the halt are not given back\n") == before + 1);
        CHECK(sharedFrees == shared + 1 + 62);
        freeSg(dma, held[1], &nb);
        freeSg(dma, held[0], &nb);
        CHECK(sharedFrees == shared + 1 + 62);
        freeMdls(two, 2);
    }

    /* Too few bounce pages from the native NDIS: the registration refused,
     * the pages it had given back. */
    sharedLeft = 2;
    before = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000009a): the native shared memory gave too few bounce pages\n");
    events = sharedFrees;
    pdo = startAdapter(DO_NOBOUNCE, 1, 1);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000009a): the native shared memory gave too few bounce pages\n") == before + 2);
    CHECK(sharedFrees == events + 2);
    sharedLeft = -1;
    stopAdapter(pdo);
    /* Record 0129: blocks below 1 MB during MiniportInitializeEx are held,
     * the bounce pages and the miniport's block come from above, and the
     * held ones go back as soon as MiniportInitializeEx returns. */
    lowNext = 70;
    lowGiven = lowFrees = 0;
    kern_dma_count = 0;
    events = sharedFrees;
    before = kern_logged_line("wkndis6: shared blocks below 1 MB held back 70\n");
    pdo = startAdapter(DO_FULL, 1, 1);
    CHECK(lowGiven == 70 && lowFrees == 70 && sharedFrees == events + 70);
    CHECK(kern_logged_line("wkndis6: shared blocks below 1 MB held back 70\n") == before + 1);
    CHECK(kern_logged_line("wkndis6: shared blocks below 1 MB given 0\n") >= 1);
    CHECK((ULONGLONG)sharedPa.QuadPart >= 0x100000ULL);
    events = sharedFrees;
    kern_dma_count = 0;
    stopAdapter(pdo);
    CHECK(sharedFrees == events + 1 + 64 && lowFrees == 70);
    kern_dma_count = 0;
    lowNext = 0;
    /* The same when MiniportInitializeEx fails: the held blocks go back as
     * it returns, before the release of the hardware state. */
    lowNext = 40;                       /* the event log holds 256 */
    lowGiven = lowFrees = 0;
    kern_dma_count = 0;
    initFails = 1;
    before = kern_logged_line("wkndis6: shared blocks below 1 MB held back 40\n");
    pdo = startAdapter(DO_FULL, 1, 0);
    CHECK(lowGiven == 40 && lowFrees == 40);
    CHECK(kern_logged_line("wkndis6: shared blocks below 1 MB held back 40\n") == before + 1);
    initFails = 0;
    lowNext = 0;
    kern_dma_count = 0;
    stopAdapter(pdo);
    kern_dma_count = 0;
    /* The layer's own contiguous blocks, where NDIS refuses: those below
     * 1 MB are held the same way, and freed as MiniportInitializeEx returns. */
    kern_physical_hook = contiguousPhysical;
    contiguousLowNext = 3;
    sharedLeft = 64;                    /* the bounce pages, then NDIS refuses */
    {
        unsigned allocs = contiguousAllocs, back = contiguousFrees;
        before = kern_logged_line("wkndis6: contiguous blocks below 1 MB held back 3\n");
        pdo = startAdapter(DO_FULL, 1, 1);
        CHECK(contiguousAllocs == allocs + 4 && contiguousFrees == back + 3);
        CHECK(kern_logged_line("wkndis6: contiguous blocks below 1 MB held back 3\n") == before + 1);
        CHECK((ULONGLONG)sharedPa.QuadPart >= 0x100000ULL);
        sharedLeft = -1;
        kern_dma_count = 0;
        stopAdapter(pdo);
        kern_dma_count = 0;
        CHECK(contiguousFrees == contiguousAllocs);
    }
    contiguousLowNext = 0;
    kern_physical_hook = NULL;
    /* The native map registers refused. */
    refuseMaps = TRUE;
    before = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000009a): the native map registers were not allocated\n");
    pdo = startAdapter(DO_NOMAPS, 1, 1);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000009a): the native map registers were not allocated\n") == before + 1);
    stopAdapter(pdo);
    refuseMaps = FALSE;

    /* No device property lists: the partial list, its interrupt passing the
     * translated checks and its ranges accepted by the native NDIS; the
     * interrupt connected level-sensitive and shared whatever the list said
     * (imageInitialize's kern_irq_expect). */
    hideLists = TRUE;
    oddInterrupt = TRUE;
    pdo = startAdapter(DO_FULL, 1, 1);
    CHECK(kern_logged_line("wkndis6: PCI adapter, 3 descriptors from NdisMQueryAdapterResources, bus interface kept\n") == 1);
    /* The bus-relative IRQ 11 as the HAL translates it. */
    CHECK(initResources->PartialDescriptors[2].u.Interrupt.Vector == 0x3b &&
        initResources->PartialDescriptors[2].u.Interrupt.Level == 0x10);
    CHECK(initResources->PartialDescriptors[2].ShareDisposition == CmResourceShareShared &&
        initResources->PartialDescriptors[2].Flags == 0);
    /* Section 4.12: the kernel's DPC does not run the miniport's interrupt
     * DPC; it leaves the run on the route's event-time queue. A second
     * interrupt before event time is taken in by the waiting run; the run
     * happens once, at event time, with the queued DPC's context, and the
     * next interrupt queues again. */
    {
        unsigned runs = dpcRuns, queued = laterQueued, merged = laterMerged, cancelled = laterCancelled;
        CHECK(!laterWaiting);
        CHECK(!NdisMRequestDpc(interruptHandle, 1));
        CHECK(NdisMQueueDpc(interruptHandle, 0, 0x80000002U, NULL) == 0);
        CHECK(NdisMQueueDpc(interruptHandle, 0, 0x80000001U, NULL) == 1);
        CHECK(NdisMQueueDpc(interruptHandle, 0, 1, NULL) == 0);
        kern_quiesce();
        CHECK(dpcRuns == runs && laterQueued == queued + 1 && laterWaiting != NULL);
        CHECK(kern_irq_fire());
        kern_quiesce();
        CHECK(dpcRuns == runs && laterQueued == queued + 1 && laterMerged == merged + 1);
        dpcContextSeen = &dpcRuns;
        runLater();
        CHECK(dpcRuns == runs + 1 && dpcContextSeen == NULL && !laterWaiting);
        CHECK(kern_irq_fire());
        kern_quiesce();
        CHECK(dpcRuns == runs + 1 && laterQueued == queued + 2 && laterWaiting != NULL);
        runLater();
        CHECK(dpcRuns == runs + 2 && !laterWaiting);
        KeInitializeDpc(&privateDpc, privateCallback, &continueRing);
        continueRing = 1;
        {
            KIRQL old;
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            CHECK(!WkN6Sys9xInsertPrivateDpc(&privateDpc, NULL, NULL));
            KeLowerIrql(old);
        }
        CHECK(kern_irq_fire());
        kern_quiesce();
        CHECK(dpcRuns == runs + 2 && !privateRuns && laterWaiting);
        runLater();
        kern_quiesce();
        CHECK(dpcRuns == runs + 3 && !privateRuns && laterWaiting);
        /* A duplicate cannot reach the lower queue and disturb the pending run. */
        CHECK(laterMerged == merged + 1);
        runLater();
        CHECK(privateRuns == 1 && laterWaiting);
        runLater();
        CHECK(privateRuns == 2 && !laterWaiting);
        /* Close with an image continuation waiting on the event queue. */
        CHECK(kern_irq_fire());
        kern_quiesce();
        runLater();
        CHECK(laterWaiting != NULL && laterCancelled == cancelled);
        leftBehindChecks(pdo);
        CHECK(!laterWaiting && laterCancelled == cancelled + 1 && dpcRuns == runs + 4 && privateRuns == 2);
        continueRing = 0;
    }
    oddInterrupt = FALSE;
    /* Hardware resources not shown to be the adapter's: refused at its
     * initialize, not started without resources. Its interrupt not a line
     * (vector 0), another line than the configuration space's, a port with
     * no BAR, a 64-bit memory BAR with a high half, a memory descriptor
     * longer than its BAR's aperture, a BAR reading back a non-contiguous
     * mask. */
    {
        static const char refusal[] = "wkndis6: PCI adapter refused: no usable resource list (invalid: it does not match the adapter's configuration space)\n";
        unsigned refusals = kern_logged_line(refusal);
        before = initializes;
        breakPartial = TRUE;
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        breakPartial = FALSE;
        otherLine = TRUE;
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        otherLine = FALSE;
        kern_pci_config(0x10, 0x201);
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        kern_pci_config(0x10, 0x101);
        kern_pci_config(0x14, 0x8004);
        kern_pci_config(0x18, 1);
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        kern_pci_config(0x14, 0x8000);
        kern_pci_config(0x18, 0);
        kern_pci_bar_size(0x14, 0x80);
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        kern_pci_bar_size(0x14, 0x1800);
        pdo = startAdapter(DO_FULL, 1, 0);
        stopAdapter(pdo);
        kern_pci_bar_size(0x14, 0x1000);
        CHECK(initializes == before && kern_logged_line(refusal) == refusals + 6);
    }
    /* A BAR that does not read back its value after sizing: decoding left
     * off, the adapter refused. */
    stickyBar = TRUE;
    before = initializes;
    pdo = startAdapter(DO_FULL, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: a BAR was not restored after sizing; decoding left off\n") == 1);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (invalid: a BAR was not restored after sizing)\n") == 1);
    stopAdapter(pdo);
    stickyBar = FALSE;
    kern_pci_config(0x14, 0x8000);
    /* The HAL translating no vector: refused at its initialize. */
    kern_interrupt_vector_refused(1);
    before = initializes;
    pdo = startAdapter(DO_FULL, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (invalid: the HAL does not translate its interrupt)\n") == 1);
    stopAdapter(pdo);
    kern_interrupt_vector_refused(0);
    /* Its memory range refused by the native NDIS: refused likewise. */
    refuseMap = TRUE;
    pdo = startAdapter(DO_FULL, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (invalid: the native NDIS refuses its memory range)\n") == 1);
    stopAdapter(pdo);
    refuseMap = FALSE;
    /* Question 927 as clarified: a PCI answer but no hardware resources in
     * the partial list, or no partial list at all, refuses the adapter
     * before its initialize, the kind of list traced. */
    before = initializes;
    emptyPartial = TRUE;
    pdo = startAdapter(DO_USB, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (the list is empty)\n") == 1);
    stopAdapter(pdo);
    emptyPartial = FALSE;
    failQuery = TRUE;
    pdo = startAdapter(DO_USB, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (the list is absent)\n") == 1);
    stopAdapter(pdo);
    failQuery = FALSE;
    hideLists = FALSE;
    /* Full lists that name PCIBus but fail the checks, the slot read giving
     * nothing: positive PCI evidence still, so refused, not served without
     * resources as an unknown bus would be. */
    breakFull = TRUE;
    slotFails = TRUE;
    pdo = startAdapter(DO_FULL, 1, 0);
    CHECK(initializes == before);
    CHECK(kern_logged_line("wkndis6: PCI adapter refused: no usable resource list (invalid: it does not match the adapter's configuration space)\n") == 7);
    stopAdapter(pdo);
    slotFails = FALSE;
    /* The same broken full lists with the slot read working: the partial
     * list is valid and serves the adapter. */
    pdo = startAdapter(DO_FULL, 1, 1);
    CHECK(initializes == before + 1);
    CHECK(kern_logged_line("wkndis6: PCI adapter, 3 descriptors from NdisMQueryAdapterResources, bus interface kept\n") == 2);
    leftBehindChecks(pdo);
    breakFull = FALSE;

    /* No standard bus interface: configuration space through the native
     * slot names, nothing else. */
    kern_bus_interface(KB_REFUSE);
    pdo = startAdapter(DO_FULL, 1, 1);
    {
        USHORT vendor = 0;
        UCHAR byte = 0x5a;
        CHECK(NdisMGetBusData(adapterHandle, PCI_WHICHSPACE_CONFIG, 0, &vendor, 2) == 2 && vendor == 0x10ec);
        CHECK(!NdisMGetBusData(adapterHandle, PCI_WHICHSPACE_ROM, 0, &vendor, 2));
        CHECK(NdisMSetBusData(adapterHandle, PCI_WHICHSPACE_CONFIG, 0x40, &byte, 1) == 1);
        byte = 0;
        CHECK(NdisMGetBusData(adapterHandle, PCI_WHICHSPACE_CONFIG, 0x40, &byte, 1) == 1 && byte == 0x5a);
    }
    /* Shared memory the native NDIS refuses (its low contiguous heap) comes
     * from the layer's own contiguous memory, page-aligned and below 4 GB,
     * and goes back there, at the miniport's free or after its halt; the
     * native free never sees it. With neither, the call answers nothing. */
    {
        unsigned frees = sharedFrees, allocs = contiguousAllocs, back = contiguousFrees;
        PVOID va = NULL;
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = 0;
        sharedLeft = 0;
        NdisMAllocateSharedMemory(adapterHandle, 1052672, TRUE, &va, &pa);
        CHECK(va && !((ULONG_PTR)va & 0xfff) && pa.QuadPart == (LONGLONG)(ULONG_PTR)va);
        CHECK((ULONGLONG)pa.QuadPart + 1052672 - 1 <= 0xffffffffULL);
        CHECK(contiguousAllocs == allocs + 1 && contiguous[0].Va == va && contiguous[0].Bytes == 1052672);
        if (va) {
            ((PUCHAR)va)[0] = 0x5a;
            ((PUCHAR)va)[1052671] = 0xa5;
        }
        NdisMFreeSharedMemory(adapterHandle, 1052672, TRUE, va, pa);
        CHECK(contiguousFrees == back + 1 && sharedFrees == frees);
        contiguousRefuse = 1;
        va = &va;
        pa.QuadPart = 1;
        NdisMAllocateSharedMemory(adapterHandle, 1052672, TRUE, &va, &pa);
        CHECK(!va && !pa.QuadPart);
        CHECK(contiguousAllocs == allocs + 1 && contiguousFrees == back + 1);
        contiguousRefuse = 0;
    }
    /* Record 0149: NdisMAllocateSharedMemoryAsync over the 98 family's
     * provider (here the layer's contiguous memory, the native NDIS
     * refusing): pending from DISPATCH_LEVEL, completed once at
     * PASSIVE_LEVEL below 4 GB; the provider's refusal completed with a NULL
     * address; a free inside the completion. */
    {
        ASYNC_REQUEST one, failed, freed;
        unsigned base = asyncCompletions, allocs = contiguousAllocs, back = contiguousFrees;
        KIRQL old;
        memset(&one, 0, sizeof(one));
        memset(&failed, 0, sizeof(failed));
        memset(&freed, 0, sizeof(freed));
        CHECK(dmaHandle != NULL);
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 0, TRUE, &one) == WKN6_STATUS_FAILURE);
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 1052672, TRUE, &one) == WKN6_STATUS_PENDING);
        CHECK(!one.Done);
        KeLowerIrql(old);
        waitAsync(base + 1);
        CHECK(one.Done == 1 && one.Va && one.Bytes == 1052672 && contiguousAllocs == allocs + 1);
        NdisMFreeSharedMemory(adapterHandle, 1052672, TRUE, one.Va, one.Pa);
        CHECK(contiguousFrees == back + 1);
        contiguousRefuse = 1;
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 1052672, TRUE, &failed) == WKN6_STATUS_PENDING);
        waitAsync(base + 2);
        contiguousRefuse = 0;
        CHECK(failed.Done == 1 && !failed.Va && !failed.Pa.QuadPart);
        freed.FreeInline = TRUE;
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 1052672, TRUE, &freed) == WKN6_STATUS_PENDING);
        waitAsync(base + 3);
        CHECK(freed.Done == 1 && !freed.Va && contiguousAllocs == allocs + 2 && contiguousFrees == back + 2);
    }
    contiguousSlices();
    /* A free of memory this adapter does not hold is not passed down. */
    {
        PHYSICAL_ADDRESS pa;
        unsigned lines = kern_logged_line("wkndis6: NdisMFreeSharedMemory of 4096 bytes ignored: not allocated here\n");
        pa.QuadPart = 0x1000;
        NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, &pa, pa);
        CHECK(kern_logged_line("wkndis6: NdisMFreeSharedMemory of 4096 bytes ignored: not allocated here\n") == lines + 1);
    }
    leftBehindChecks(pdo);
    kern_bus_interface(KB_ANSWER);

    /* Record 0149: a request still queued at the halt is completed by the
     * halt with the failure form, before MiniportHaltEx; its own item later
     * completes nothing. */
    {
        ASYNC_REQUEST queued;
        unsigned base = asyncCompletions, haltsBefore;
        memset(&queued, 0, sizeof(queued));
        pdo = startAdapter(DO_FULL, 1, 1);
        CHECK(dmaHandle != NULL);
        haltsBefore = halts;
        Wk6HwTestHoldShared = TRUE;
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &queued) == WKN6_STATUS_PENDING);
        CHECK(!queued.Done);
        leftBehindChecks(pdo);
        CHECK(halts == haltsBefore + 1);
        CHECK(queued.Done == 1 && !queued.Va && queued.HaltsAtDone == haltsBefore);
        Wk6HwTestHoldShared = FALSE;
        waitAsync(base + 1);
    }

    kern_dma_fault = 0;
    kern_dma_layer = FALSE;
    CHECK(kern_outstanding(KM_POOL) == pool);
    NdisMDeregisterMiniportDriver(driverHandle);
}

int main(int argc, char **argv)
{
    const char *seed = argc > 1 ? argv[1] : "119";
    kern_start((unsigned)strtoul(seed, NULL, 10), 0, 1);
    kern_spawn(run, NULL, "pci9x");
    kern_run();
    printf("wkn6pci9x_test: %u checks passed\n", checks);
    return 0;
}
