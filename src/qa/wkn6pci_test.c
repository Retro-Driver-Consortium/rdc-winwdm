/* Route A host test of design record 0112: a PCI NDIS 6 miniport over the
 * layer, WKNDIS.SYS and the test kernel (interrupts, DPCs, scatter-gather
 * DMA, shared memory, ports and memory space, bus data, the reader-writer
 * locks and processor information).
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
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(test) do { ++checks; KCHECK(test); } while (0)
#define CONFLICT 0xC001001EU

#ifdef WK6_HW_ROUTE_C
extern const WKN_ANCHOR WkNdisAnchor;
#endif
PVOID NTAPI NdisGetRoutineAddress(PUNICODE_STRING);
NTSTATUS NTAPI Wk5_DllInitialize(PUNICODE_STRING);
const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void);
VOID NTAPI WkNdisRouteARequestReset(PVOID);
VOID NTAPI Wk6HostedEntryResult(PDRIVER_OBJECT, NTSTATUS);
PKDPC Wk6HwTestDpc(PVOID, ULONG);
extern volatile BOOLEAN Wk6HwTestHoldShared;
VOID WK6_API NdisMUnmapIoSpace(PVOID, PVOID, UINT);

/* WDK 7.1 ndis.h layouts, as the miniport sees them. */
typedef BOOLEAN (WK6_API *ISR)(PVOID, PBOOLEAN, PULONG);
typedef VOID (WK6_API *IDPC)(PVOID, PVOID, PVOID, PVOID);
typedef VOID (WK6_API *IHANDLER)(PVOID);
typedef struct {
    WKN6_OBJECT_HEADER Header;
    ISR InterruptHandler;
    IDPC InterruptDpcHandler;
    IHANDLER DisableInterruptHandler, EnableInterruptHandler;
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
typedef struct { ULONG MaxNblsToIndicate, Flags; } THROTTLE;
typedef struct { ULONG_PTR Mask; USHORT Group, Reserved[3]; } GROUP_AFFINITY;
typedef struct { KIRQL OldIrql; UCHAR LockState, Flags; } LOCK_STATE_EX;
typedef struct {
    WKN6_OBJECT_HEADER Header;
    ULONG Flags, ProcessorVendor, NumSockets, NumCores, NumCoresPerSocket;
    ULONG MaxHyperThreadingProcsPerCore, ProcessorInfoOffset, NumberOfProcessors, ProcessorInfoEntrySize;
} PROCESSOR_INFO;
typedef struct { USHORT Group; UCHAR Number, Reserved; ULONG SocketId, CoreId, HyperThreadId; USHORT NodeId, NodeDistance; } PROCESSOR_ENTRY;

enum { MODE_USB, MODE_PCI, MODE_FAIL, MODE_NOBM };
static unsigned checks, mode, variantNoServices, variantNoProcessor;
static PDRIVER_OBJECT driverObject;
static PVOID driverHandle, adapterHandle, interruptHandle, dmaHandle;
static UNICODE_STRING path;
static int adapterContext;
static unsigned initializes, halts, dpcCalls, isrCalls, processCalls, syncCalls;
static int lastDpcCpu;
static PVOID lastDpcContext;
static ULONG legacyIsrMask, legacyIsrResult;
static ULONG lastThrottleMax, lastThrottleFlags;
static BOOLEAN isrRecognize, isrQueueDefault, holdIsr, isrEntered;
static ULONG isrTargets, requeues;
static PSCATTER_GATHER_LIST lastList;
static PVOID lastProcessContext;
static BOOLEAN freeInline, completeInline, deregisterInside, deregisterGo, deregisterDone;
static BOOLEAN deregisterInHalt, syncInHalt;
static volatile BOOLEAN holdHandler, handlerIn, handlerOut, stopSawHandlerOut;
#ifdef WK6_HW_ROUTE_C
static WKN6_NET_BUFFER_LIST *pendingSgSend;
static BOOLEAN sendWithSg, sgSendPaused;
static unsigned sgCancels, sgSendCompletions, sgWithdrawals;
#endif
static PCM_PARTIAL_RESOURCE_LIST initResources;
static struct { CM_RESOURCE_LIST List; CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[5]; } raw, translated;
static PVOID sharedVa;
static PHYSICAL_ADDRESS sharedPa;
static PSCATTER_GATHER_LIST rawHaltList;
static const UCHAR address[6] = { 2, 1, 2, 3, 4, 7 };

/* As the route A test: the bridge's partial MDL over one mapped page. */
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes);
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes)
{
    size_t offset = (PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(source);
    CHECK(!target->Next && offset + bytes <= source->ByteCount && target->ByteCount == bytes);
    target->MappedSystemVa = (PUCHAR)source->MappedSystemVa + offset;
    target->MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
}

static WKN6_OBJECT_HEADER header(unsigned type, unsigned revision, unsigned size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = (WKN6_U8)type;
    h.Revision = (WKN6_U8)revision;
    h.Size = (WKN6_U16)size;
    return h;
}

VOID NTAPI WkNdisDeviceDeleted(PVOID);
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostOwns(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
BOOLEAN NTAPI WkNdisHostRetired(PDEVICE_OBJECT, PIRP, NTSTATUS *);

static PVOID hostLookup(const char *name)
{
    UNICODE_STRING key;
    WCHAR wide[80];
    unsigned i;
    if (variantNoServices && !strcmp(name, "NdisSetPeriodicTimer")) return NULL;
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

/* ------------------------------------------------------------ the miniport's interrupt */

static BOOLEAN WK6_API isr(PVOID context, PBOOLEAN queueDefault, PULONG targets)
{
    CHECK(context == &adapterContext && kern_irql() > DISPATCH_LEVEL);
    CHECK(!*queueDefault && !*targets);
    ++isrCalls;
    isrEntered = TRUE;
    while (holdIsr) kern_stall(1);
    if (legacyIsrMask)
        legacyIsrResult = NdisMQueueDpc(interruptHandle, 0, legacyIsrMask, &legacyIsrResult);
    *queueDefault = isrQueueDefault;
    *targets = isrTargets;
    return isrRecognize;
}

static VOID WK6_API interruptDpc(PVOID context, PVOID dpcContext, PVOID throttle, PVOID reserved)
{
    THROTTLE *t = throttle;
    CHECK(context == &adapterContext && kern_irql() == DISPATCH_LEVEL && !reserved && t);
    ++dpcCalls;
    lastDpcCpu = kern_cpu();
    lastDpcContext = dpcContext;
    lastThrottleMax = t->MaxNblsToIndicate;
    lastThrottleFlags = t->Flags;
    if (requeues) {
        --requeues;
        t->Flags |= 1;
    }
}

static VOID WK6_API interruptMask(PVOID context) { (void)context; }

static BOOLEAN WK6_API synchronized(PVOID context)
{
    CHECK(kern_irql() > DISPATCH_LEVEL);
    ++syncCalls;
    return context == &syncCalls;
}

static INTERRUPT_CHARS interruptChars(void)
{
    INTERRUPT_CHARS c;
    memset(&c, 0, sizeof(c));
    c.Header = header(0x84, 1, sizeof(c));
    c.InterruptHandler = isr;
    c.InterruptDpcHandler = interruptDpc;
    c.DisableInterruptHandler = interruptMask;
    c.EnableInterruptHandler = interruptMask;
    return c;
}

static VOID WK6_API processList(PDEVICE_OBJECT device, PVOID reserved, PSCATTER_GATHER_LIST list, PVOID context)
{
    CHECK(device && !reserved && list && kern_irql() == DISPATCH_LEVEL);
    ++processCalls;
    lastList = list;
    lastProcessContext = context;
    if (holdHandler) {
        /* The handler frees its list inline, as a send completed inside it
         * does, and is still on the stack when the halt begins on another
         * processor. */
        NdisMFreeNetBufferSGList(dmaHandle, list, context);
#ifdef WK6_HW_ROUTE_C
        if (pendingSgSend) {
            WKN6_NET_BUFFER_LIST *send = pendingSgSend;
            CHECK(send->FirstNetBuffer == context && sgSendPaused && sgCancels == 1);
            pendingSgSend = NULL;
            send->Status = WKN6_STATUS_REQUEST_ABORTED;
            NdisMSendNetBufferListsComplete(adapterHandle, send, WKN6_SEND_DISPATCH_LEVEL);
        }
#endif
        handlerIn = TRUE;
        while (holdHandler) kern_stall(1);
        handlerOut = TRUE;
        return;
    }
    if (deregisterInside) {
        /* Another processor ends the registration while this list is out. */
        deregisterGo = TRUE;
        while (!deregisterDone) kern_stall(1);
    }
    if (freeInline || completeInline || deregisterInside) NdisMFreeNetBufferSGList(dmaHandle, list, context);
    /* The send completes inline and its NET_BUFFER goes back to its pool,
     * where another user writes over it. */
    if (completeInline) memset(context, 0xff, sizeof(WKN6_NET_BUFFER));
}

/* Record 0149: one NdisMAllocateSharedMemoryAsync request as the test
 * miniport tracks it; each is completed exactly once. */
typedef struct {
    unsigned Done;
    PVOID Va;
    PHYSICAL_ADDRESS Pa;
    ULONG Bytes;
    unsigned HaltsAtDone;
    BOOLEAN FreeInline, Resubmit;
    volatile BOOLEAN Hold, Entered;
} ASYNC_REQUEST;
static unsigned asyncCompletions;
static ASYNC_REQUEST asyncAgain;

static VOID WK6_API sharedDone(PVOID ctx, PVOID va, PHYSICAL_ADDRESS *pa, ULONG bytes, PVOID context)
{
    ASYNC_REQUEST *r = context;
    /* WDK 10 ndis.h: MINIPORT_ALLOCATE_SHARED_MEM_COMPLETE at PASSIVE_LEVEL;
     * outside the layer's locks, with the miniport's context. */
    CHECK(ctx == &adapterContext && kern_irql() == PASSIVE_LEVEL && !kern_locks());
    CHECK(r && pa && ++r->Done == 1);
    ++asyncCompletions;
    r->Va = va;
    r->Pa = *pa;
    r->Bytes = bytes;
    r->HaltsAtDone = halts;
    CHECK(va || !pa->QuadPart);
    if (va && r->FreeInline) {
        /* Freed inside the completion, at DISPATCH_LEVEL as bcmwl6.sys does
         * under its own spin lock. */
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMFreeSharedMemory(adapterHandle, bytes, TRUE, va, *pa);
        KeLowerIrql(old);
        r->Va = NULL;
    }
    r->Entered = TRUE;
    while (r->Hold) kern_stall(1);
    if (r->Resubmit) {
        r->Resubmit = FALSE;
        CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 8192, TRUE, &asyncAgain) == WKN6_STATUS_PENDING);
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
    d.MaximumPhysicalMapping = 0x4000;
    d.ProcessSGListHandler = processList;
    d.SharedMemAllocateCompleteHandler = (PVOID)sharedDone;
    return d;
}

/* ------------------------------------------------------------ the miniport */

static void usbChecks(PVOID adapter)
{
    INTERRUPT_CHARS c = interruptChars();
    SG_DESCRIPTION d = sgDescription();
    PVOID handle = &handle, va = &va, offset = &offset;
    PHYSICAL_ADDRESS pa;
    UCHAR byte = 0xab;
    unsigned irqLines = kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c00000bb): no PCI resources\n");
    unsigned sgLines = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): no PCI resources\n");
    unsigned sharedLines = kern_logged_line("wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no PCI resources\n");
    pa.QuadPart = 0x8000;
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_NOT_SUPPORTED && !handle);
    handle = &handle;
    CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_NOT_SUPPORTED && !handle);
    pa.QuadPart = 1;
    NdisMAllocateSharedMemory(adapter, 4096, TRUE, &va, &pa);
    CHECK(!va && !pa.QuadPart);
    /* Each refusal names its status and reason on the debugger. */
    CHECK(kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c00000bb): no PCI resources\n") == irqLines + 1);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): no PCI resources\n") == sgLines + 1);
    CHECK(kern_logged_line("wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no PCI resources\n") == sharedLines + 1);
    CHECK(!NdisMGetBusData(adapter, PCI_WHICHSPACE_CONFIG, 0, &byte, 1) && byte == 0xab);
    CHECK(NdisMRegisterIoPortRange(&offset, adapter, 0x100, 16) == WKN6_STATUS_RESOURCES && !offset);
    pa.QuadPart = 0x8000;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == WKN6_STATUS_RESOURCES && !va);
}

static void portAndMemoryChecks(PVOID adapter)
{
    PVOID offset = NULL, va = NULL;
    PHYSICAL_ADDRESS pa;
    /* A raw span, then the translated one of the same descriptor. */
    CHECK(NdisMRegisterIoPortRange(&offset, adapter, 0x100, 16) == WKN6_STATUS_SUCCESS && offset);
    NdisMDeregisterIoPortRange(adapter, 0x100, 16, offset);
    offset = NULL;
    CHECK(NdisMRegisterIoPortRange(&offset, adapter, 0x300, 16) == WKN6_STATUS_SUCCESS && offset);
    NdisMDeregisterIoPortRange(adapter, 0x300, 16, offset);
    /* Past a descriptor's end: the host refuses it. */
    offset = NULL;
    CHECK(NdisMRegisterIoPortRange(&offset, adapter, 0x108, 16) != WKN6_STATUS_SUCCESS && !offset);
    pa.QuadPart = (LONGLONG)raw.Extra[1].u.Memory.Start.QuadPart;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 256) == WKN6_STATUS_SUCCESS && va);
    NdisMUnmapIoSpace(adapter, va, 256);
    va = NULL;
    pa.QuadPart = translated.Extra[1].u.Memory.Start.QuadPart + 0x10;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == WKN6_STATUS_SUCCESS && va);
    NdisMUnmapIoSpace(adapter, va, 16);
    /* A span in raw index 2 and in translated index 1 (memory there, a
     * port in the raw list): ambiguous, refused. */
    va = &va;
    pa.QuadPart = 0x8000;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == CONFLICT && !va);
    /* Translated index 4 alone, inside its raw partner: made raw. */
    va = NULL;
    pa.QuadPart = 0x12010;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == WKN6_STATUS_SUCCESS && va);
    NdisMUnmapIoSpace(adapter, va, 16);
    /* In translated indices 4 and 5 (the second match after the first):
     * ambiguous, refused. */
    va = &va;
    pa.QuadPart = 0x12190;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == CONFLICT && !va);
    /* Translated index 4 is longer than its raw partner: the span made raw
     * would leave raw index 4 (and land in raw index 5), refused. */
    va = &va;
    pa.QuadPart = 0x12100;
    CHECK(NdisMMapIoSpace(&va, adapter, pa, 16) == CONFLICT && !va);
}

static void busDataChecks(PVOID adapter)
{
    UCHAR bytes[8] = {0};
    USHORT vendor = 0;
    CHECK(NdisMGetBusData(adapter, PCI_WHICHSPACE_CONFIG, 0, &vendor, 2) == 2 && vendor == 0x10ec);
    CHECK(!NdisMGetBusData(adapter, PCI_WHICHSPACE_ROM, 0, bytes, 4));
    CHECK(NdisMGetBusData(adapter, PCI_WHICHSPACE_CONFIG, 254, bytes, 8) == 2);
    bytes[0] = 0x5a;
    CHECK(NdisMSetBusData(adapter, PCI_WHICHSPACE_CONFIG, 0x40, bytes, 1) == 1);
    bytes[0] = 0;
    CHECK(NdisMGetBusData(adapter, PCI_WHICHSPACE_CONFIG, 0x40, bytes, 1) == 1 && bytes[0] == 0x5a);
    CHECK(!NdisMGetBusData(adapter, PCI_WHICHSPACE_CONFIG, 0, NULL, 1));
}

static void interruptRegistration(PVOID adapter)
{
    INTERRUPT_CHARS c = interruptChars();
    PVOID handle = &handle;
    unsigned isrBefore = isrCalls, dpcBefore = dpcCalls;
    unsigned lines = kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c000000d): characteristics\n");
    c.Header.Size = (WKN6_U16)(sizeof(c) - 1);
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_INVALID_PARAMETER && !handle);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c000000d): characteristics\n") == lines + 1);
    c = interruptChars();
    c.Header.Type = 0x83;
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_INVALID_PARAMETER);
    c = interruptChars();
    c.InterruptDpcHandler = NULL;
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_INVALID_PARAMETER);
    c = interruptChars();
    c.MsiSupported = TRUE;
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_INVALID_PARAMETER);
    /* MSI-capable without the message disable and enable handlers: refused,
     * as Microsoft's MSI contract asks all four (the line compatibility
     * behaviour does not extend to them). */
    c.MessageInterruptHandler = c.MessageInterruptDpcHandler = (PVOID)interruptMask;
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_INVALID_PARAMETER);
    /* MSI-capable, given a line: the line handlers and a line-based answer. */
    c.DisableMessageInterruptHandler = c.EnableMessageInterruptHandler = (PVOID)interruptMask;
    c.InterruptType = 7;
    c.MessageInfoTable = &c;
    isrRecognize = TRUE;
    isrQueueDefault = TRUE;
    kern_irq_expect(0x3b, 0x10, 1, TRUE, LevelSensitive);
    kern_irq_fire_on_connect();
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_SUCCESS && handle);
    CHECK(c.InterruptType == 1 && !c.MessageInfoTable);
    CHECK(isrCalls == isrBefore + 1);
    interruptHandle = handle;
    /* The DPC of an interrupt taken during initialize runs before it returns. */
    kern_quiesce();
    CHECK(dpcCalls == dpcBefore + 1 && !lastDpcContext && lastThrottleMax == 0xffffffffUL && !lastThrottleFlags);
    c = interruptChars();
    lines = kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c0000001): already registered or halting\n");
    CHECK(NdisMRegisterInterruptEx(adapter, &adapterContext, &c, &handle) == WKN6_STATUS_FAILURE);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterInterruptEx refused (c0000001): already registered or halting\n") == lines + 1);
}

/* Route C (record 0118) allocates shared memory from its own common-buffer
 * adapter; route A forwards it to WKNDIS.SYS. */
#ifdef WK6_HW_ROUTE_C
#define SHARED_FAILED_LINE "wkndis6: NdisMAllocateSharedMemory of 8192 bytes refused: the common buffer was not allocated\n"
#define LEFT_SHARED_LINE "wkndis6: NdisMFreeSharedMemory of 4096 bytes after the halt, for the miniport\n"
#else
#define SHARED_FAILED_LINE "wkndis6: NdisMAllocateSharedMemory of 8192 bytes refused: the host's allocation failed\n"
#endif

static void dmaRegistration(PVOID adapter)
{
    SG_DESCRIPTION d = sgDescription();
    PVOID handle = &handle;
    unsigned lines = kern_logged_line("wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no scatter-gather registration\n");
    sharedVa = &sharedVa;
    NdisMAllocateSharedMemory(adapter, 4096, TRUE, &sharedVa, &sharedPa);
    CHECK(!sharedVa);                    /* section 3.6: no registration yet */
    CHECK(kern_logged_line("wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no scatter-gather registration\n") == lines + 1);
    d.Header.Type = 0x84;
    lines = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000000d): description\n");
    CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_INVALID_PARAMETER && !handle);
    CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c000000d): description\n") == lines + 1);
    d = sgDescription();
    d.MaximumPhysicalMapping = 0;
    CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_INVALID_PARAMETER);
    d = sgDescription();
    CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_SUCCESS && handle);
    CHECK(d.ScatterGatherListSize >= sizeof(SCATTER_GATHER_LIST));
    CHECK(kern_dma_description.Master && kern_dma_description.ScatterGather &&
        !kern_dma_description.Dma64BitAddresses && kern_dma_description.MaximumLength == 0x4000 &&
        kern_dma_description.InterfaceType == PCIBus && kern_dma_description.BusNumber == 2);
    dmaHandle = handle;
    CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_FAILURE);
    /* The host's allocation failing under a registration. */
    lines = kern_logged_line(SHARED_FAILED_LINE);
    kern_dma_fault |= KD_REFUSE_COMMON;
    sharedVa = &sharedVa;
    NdisMAllocateSharedMemory(adapter, 8192, TRUE, &sharedVa, &sharedPa);
    kern_dma_fault &= ~(unsigned)KD_REFUSE_COMMON;
    CHECK(!sharedVa);
    CHECK(kern_logged_line(SHARED_FAILED_LINE) == lines + 1);
    NdisMAllocateSharedMemory(adapter, 4096, TRUE, &sharedVa, &sharedPa);
    CHECK(sharedVa && sharedPa.QuadPart && kern_dma_description.Dma32BitAddresses);
#ifdef WK6_HW_ROUTE_C
    {
        /* Record 0118: version 2 asked first; an allocation above
         * PASSIVE_LEVEL refused; a free at DISPATCH_LEVEL done by the next
         * shared-memory call at PASSIVE_LEVEL. */
        PVOID va = &va;
        PHYSICAL_ADDRESS pa;
        KIRQL old;
        unsigned frees = 0, i, first;
        CHECK(kern_dma_description.Version == 2);
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMAllocateSharedMemory(adapter, 8192, TRUE, &va, &pa);
        KeLowerIrql(old);
        CHECK(!va);
        NdisMAllocateSharedMemory(adapter, 8192, TRUE, &va, &pa);
        CHECK(va != NULL);
        first = kern_dma_count;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMFreeSharedMemory(adapter, 8192, TRUE, va, pa);
        KeLowerIrql(old);
        for (i = first; i < kern_dma_count; ++i) frees += kern_dma_events[i] == KD_FREE_COMMON;
        CHECK(frees == 0);
        NdisMAllocateSharedMemory(adapter, 8192, TRUE, &va, &pa);
        for (i = first, frees = 0; i < kern_dma_count; ++i) frees += kern_dma_events[i] == KD_FREE_COMMON;
        CHECK(va != NULL && frees == 1);
        /* Left freed at DISPATCH_LEVEL until the state goes: released then. */
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMFreeSharedMemory(adapter, 8192, TRUE, va, pa);
        KeLowerIrql(old);
    }
#endif
}

static WKN6_STATUS WK6_API imageInitialize(PVOID adapter, PVOID context, WK6_INIT_PARAMETERS *init)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES r;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES g;
    WKN6_U32 oids[] = { 0xff010201U };
    WKN6_STATUS status;
    CHECK(context == &driverHandle && kern_irql() == PASSIVE_LEVEL);
    ++initializes;
    adapterHandle = adapter;
    {
        /* As Windows 7's E1G60I32.SYS reads its parameters first: revision 1
         * with NDIS_CONFIG_FLAG_FILTER_INSTANCE_CONFIGURATION set, on the
         * adapter handle, failing its initialize with the status if refused. */
        WK6_CONFIGURATION_OBJECT config;
        PVOID key = NULL;
        VOID (WK6_API *close)(PVOID) = (VOID (WK6_API *)(PVOID))Wk6Lookup("NdisCloseConfiguration");
        memset(&config, 0, sizeof(config));
        config.Header = header(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
        config.NdisHandle = adapter;
        config.Flags = 1;
        status = NdisOpenConfigurationEx(&config, &key);
        CHECK(status == WKN6_STATUS_SUCCESS && key);
        if (status != WKN6_STATUS_SUCCESS) return status;
        CHECK(close != NULL);
        close(key);
    }
    initResources = init->AllocatedResources;
    memset(&r, 0, sizeof(r));
    r.Header = header(WKN6_OBJECT_ADAPTER_REGISTRATION, 1, WKN6_SIZE_REGISTRATION_1);
    r.MiniportAdapterContext = &adapterContext;
    r.AttributeFlags = WKN6_SURPRISE_REMOVE_OK | (mode == MODE_NOBM ? 0 : WKN6_BUS_MASTER);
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
    if (mode == MODE_USB) {
        CHECK(!initResources);
        usbChecks(adapter);
        return status;
    }
    /* The translated list, as the host keeps its copy. */
    CHECK(initResources && initResources->Count == 6 &&
        initResources->PartialDescriptors[0].u.Port.Start.QuadPart == 0x300 &&
        initResources->PartialDescriptors[3].u.Interrupt.Vector == 0x3b);
    if (mode == MODE_NOBM) {
        SG_DESCRIPTION d = sgDescription();
        PVOID handle = &handle;
        unsigned lines = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): no bus-master attribute\n");
        CHECK(NdisMRegisterScatterGatherDma(adapter, &d, &handle) == WKN6_STATUS_NOT_SUPPORTED && !handle);
        CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): no bus-master attribute\n") == lines + 1);
        return status;
    }
    dmaRegistration(adapter);
    interruptRegistration(adapter);
    if (mode == MODE_FAIL) return WKN6_STATUS_RESOURCES;   /* left registered */
    portAndMemoryChecks(adapter);
    busDataChecks(adapter);
    return status;
}

static VOID WK6_API imageHalt(PVOID ctx, WKN6_U32 action)
{
    (void)action;
    CHECK(ctx == &adapterContext && kern_irql() == PASSIVE_LEVEL);
    ++halts;
    if (rawHaltList) {
        NdisFreeScatterGatherList(adapterHandle, rawHaltList, TRUE);
        rawHaltList = NULL;
    }
    if (syncInHalt && interruptHandle)
        CHECK(NdisMSynchronizeWithInterruptEx(interruptHandle, 0, synchronized, &syncCalls));
    if (deregisterInHalt) {
        if (sharedVa) NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, sharedVa, sharedPa);
        if (interruptHandle) NdisMDeregisterInterruptEx(interruptHandle);
        if (dmaHandle) NdisMDeregisterScatterGatherDma(dmaHandle);
        sharedVa = NULL;
        interruptHandle = dmaHandle = NULL;
    }
}

static WKN6_STATUS WK6_API imageSucceed2(PVOID ctx, PVOID parameters) { (void)ctx; (void)parameters; return WKN6_STATUS_SUCCESS; }
static WKN6_STATUS WK6_API imageOid(PVOID ctx, WKN6_OID_REQUEST *request) { (void)ctx; (void)request; return WKN6_STATUS_SUCCESS; }
static VOID WK6_API imageSend(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 flags)
{
#ifdef WK6_HW_ROUTE_C
    if (sendWithSg) {
        WKN6_NET_BUFFER *nb = list->FirstNetBuffer;
        CHECK(ctx == &adapterContext && !list->Next && !pendingSgSend);
        /* The PCI fixture uses the hosted 5.0 face. Supply the ID the native 5.1 face would forward. */
        list->NetBufferListInfo[WKN6_INFO_CANCEL_ID] = &sgCancels;
        pendingSgSend = list;
        CHECK(NdisMAllocateNetBufferSGList(dmaHandle, nb, nb, 1, NULL, 0) == WKN6_STATUS_SUCCESS);
    }
#endif
    (void)ctx; (void)list; (void)port; (void)flags;
}
#ifdef WK6_HW_ROUTE_C
static WKN6_STATUS WK6_API imagePause(PVOID ctx, PVOID parameters)
{
    if (sendWithSg) {
        CHECK(ctx == &adapterContext && pendingSgSend && !sgSendPaused);
        sgSendPaused = TRUE;
    }
    return imageSucceed2(ctx, parameters);
}

static VOID WK6_API imageCancelSend(PVOID ctx, PVOID id)
{
    CHECK(ctx == &adapterContext && id == &sgCancels && pendingSgSend && sgSendPaused);
    ++sgCancels;
}
#endif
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
#ifdef WK6_HW_ROUTE_C
    c.PauseHandler = (PVOID)imagePause;
    c.CancelSendHandler = (PVOID)imageCancelSend;
#endif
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
    memset(&raw, 0, sizeof(raw));
    raw.List.Count = 1;
    raw.List.List[0].InterfaceType = PCIBus;
    raw.List.List[0].BusNumber = 2;
    raw.List.List[0].PartialResourceList.Version = raw.List.List[0].PartialResourceList.Revision = 1;
    raw.List.List[0].PartialResourceList.Count = 6;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].Type = CmResourceTypePort;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].Flags = CM_RESOURCE_PORT_IO;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Start.QuadPart = 0x100;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Length = 16;
    raw.Extra[0].Type = CmResourceTypePort;
    raw.Extra[0].Flags = CM_RESOURCE_PORT_IO;
    raw.Extra[0].u.Port.Start.QuadPart = 0x200;
    raw.Extra[0].u.Port.Length = 16;
    raw.Extra[1].Type = CmResourceTypeMemory;
    raw.Extra[1].u.Memory.Start.QuadPart = 0x8000;
    raw.Extra[1].u.Memory.Length = 256;
    raw.Extra[2].Type = CmResourceTypeInterrupt;
    raw.Extra[2].ShareDisposition = CmResourceShareShared;
    raw.Extra[2].u.Interrupt.Level = 11;
    raw.Extra[2].u.Interrupt.Vector = 11;
    raw.Extra[2].u.Interrupt.Affinity = 1;
    raw.Extra[3].Type = CmResourceTypeMemory;
    raw.Extra[3].u.Memory.Start.QuadPart = 0x9000;
    raw.Extra[3].u.Memory.Length = 0x100;
    raw.Extra[4].Type = CmResourceTypeMemory;
    raw.Extra[4].u.Memory.Start.QuadPart = 0x9100;
    raw.Extra[4].u.Memory.Length = 0x100;
    memcpy(&translated, &raw, sizeof(translated));
    /* Indices 4 and 5 translated: 4 longer than its raw partner, 5 inside 4. */
    translated.Extra[3].u.Memory.Start.QuadPart = 0x12000;
    translated.Extra[3].u.Memory.Length = 0x200;
    translated.Extra[4].u.Memory.Start.QuadPart = 0x12180;
    translated.Extra[4].u.Memory.Length = 0x80;
    translated.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Start.QuadPart = 0x300;
    translated.Extra[0].Type = CmResourceTypeMemory;
    translated.Extra[0].Flags = 0;
    translated.Extra[0].u.Memory.Start.QuadPart = 0x8000;
    translated.Extra[0].u.Memory.Length = 16;
    translated.Extra[1].u.Memory.Start.QuadPart = 0x11000;
    translated.Extra[2].u.Interrupt.Level = 0x10;
    translated.Extra[2].u.Interrupt.Vector = 0x3b;
}

static PDEVICE_OBJECT startAdapter(unsigned how, NTSTATUS expected)
{
    PDEVICE_OBJECT pdo = kern_make_pdo();
    mode = how;
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    if (how == MODE_USB) CHECK(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE) == expected);
    else {
        kern_pci_location(pdo, 2, 3, 0);
        CHECK(kern_pci_start(pdo->AttachedDevice, &raw.List, &translated.List) == expected);
    }
    return pdo;
}

static void stopAdapter(PDEVICE_OBJECT pdo)
{
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    kern_quiesce();
}

static void deregisterThread(void *handle)
{
    NdisMDeregisterInterruptEx(handle);
}

static void interruptChecks(void)
{
    GROUP_AFFINITY affinity;
    PKDPC dpc;
    unsigned before, removes;
    int thread;
    /* The ISR's two outputs: queueDefault wins over targets; targets alone;
     * a FALSE answer may still ask for work. */
    isrQueueDefault = TRUE;
    isrTargets = 2;
    isrRecognize = FALSE;
    before = dpcCalls;
    kern_set_cpu(0);
    CHECK(!kern_irq_fire());
    kern_quiesce();
    CHECK(dpcCalls == before + 1 && lastDpcCpu == 0);
    isrQueueDefault = FALSE;
    isrRecognize = TRUE;
    CHECK(kern_irq_fire());
    kern_quiesce();
    if (variantNoServices) CHECK(dpcCalls == before + 1);   /* processor 1 declined */
    else CHECK(dpcCalls == before + 2 && lastDpcCpu == 1);
    isrTargets = 0;
    CHECK(kern_irq_fire());
    kern_quiesce();
    CHECK(dpcCalls == before + (variantNoServices ? 1 : 2));
    /* NdisMQueueDpcEx: newly queued processors only; another group; a message. */
    memset(&affinity, 0, sizeof(affinity));
    affinity.Mask = 3;
    before = dpcCalls;
    CHECK(NdisMQueueDpcEx(interruptHandle, 0, &affinity, &affinity) == (variantNoServices ? 1U : 3U));
    CHECK(NdisMQueueDpcEx(interruptHandle, 0, &affinity, &affinity) == 0);
    kern_quiesce();
    CHECK(dpcCalls == before + (variantNoServices ? 1 : 2) && lastDpcContext == &affinity);
    affinity.Group = 1;
    CHECK(!NdisMQueueDpcEx(interruptHandle, 0, &affinity, NULL));
    affinity.Group = 0;
    CHECK(!NdisMQueueDpcEx(interruptHandle, 1, &affinity, NULL));
    /* The legacy mask fills the same queue from the line ISR. */
    before = dpcCalls;
    legacyIsrMask = 0x80000001U;
    CHECK(kern_irq_fire() && legacyIsrResult == 1);
    legacyIsrMask = 0;
    CHECK(!NdisMQueueDpc(interruptHandle, 0, 0, NULL));
    CHECK(!NdisMQueueDpc(interruptHandle, 1, 1, NULL));
    CHECK(!NdisMQueueDpc(interruptHandle, 0, 1, NULL)); /* already queued */
    CHECK(!NdisMRequestDpc(interruptHandle, 2));
    kern_quiesce();
    CHECK(dpcCalls == before + 1 && lastDpcCpu == 0 && lastDpcContext == &legacyIsrResult);
    {
        KIRQL old;
        before = dpcCalls;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        CHECK(NdisMQueueDpc(interruptHandle, 0, 1, &affinity) == 1);
        KeLowerIrql(old);
        kern_quiesce();
        CHECK(dpcCalls == before + 1 && lastDpcContext == &affinity);
    }
    /* MoreNblsPending: queued again, the throttle set afresh for each call. */
    before = dpcCalls;
    requeues = 2;
    affinity.Mask = 1;
    CHECK(NdisMQueueDpcEx(interruptHandle, 0, &affinity, NULL) == 1);
    kern_quiesce();
    CHECK(dpcCalls == before + 3 && !lastThrottleFlags && !requeues);
    /* Synchronize. */
    before = syncCalls;
    CHECK(NdisMSynchronizeWithInterruptEx(interruptHandle, 0, synchronized, &syncCalls) && syncCalls == before + 1);
    CHECK(!NdisMSynchronizeWithInterruptEx(interruptHandle, 0, synchronized, NULL));
    CHECK(!NdisMSynchronizeWithInterruptEx(NULL, 0, synchronized, &syncCalls));
    /* Deregistration with a DPC queued: it runs after closing and the
     * miniport's handler is not called. */
    affinity.Mask = 1;
    before = dpcCalls;
    CHECK(NdisMQueueDpcEx(interruptHandle, 0, &affinity, NULL) == 1);
    /* The shared line fires between the synchronized close and the
     * disconnect: the miniport's ISR is not called. */
    kern_irq_fire_on_disconnect();
    {
        unsigned isrBefore = isrCalls;
        NdisMDeregisterInterruptEx(interruptHandle);
        CHECK(isrCalls == isrBefore);
    }
    kern_quiesce();
    CHECK(dpcCalls == before && !kern_irq_connected());
    {
        PVOID stale = interruptHandle;
        interruptHandle = NULL;
    /* A reset worker's registration again, after initialize, in the shape of
     * Windows 7's E1G60I32.SYS: no disable or enable handler. */
    {
        INTERRUPT_CHARS c = interruptChars();
        PVOID handle = NULL;
        c.DisableInterruptHandler = c.EnableInterruptHandler = NULL;
        kern_irq_expect(0x3b, 0x10, 1, TRUE, LevelSensitive);
        CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &handle) == WKN6_STATUS_SUCCESS);
        interruptHandle = handle;
        CHECK(handle != stale && !NdisMQueueDpc(stale, 0, 1, NULL));
        CHECK(!NdisMSynchronizeWithInterruptEx(stale, 0, synchronized, &syncCalls));
        NdisMDeregisterInterruptEx(stale);
        CHECK(kern_irq_connected());
    }
    }
    /* A DPC dequeued but not yet entered, for which KeRemoveQueueDpc answers
     * TRUE as on 2000, XP and 2003 (record 0118): the deregistration asks no
     * removal and waits until the DPC has run, and the miniport's handler is
     * not called. */
    dpc = Wk6HwTestDpc(interruptHandle, 0);
    kern_hold_dpc(dpc);
    before = dpcCalls;
    removes = kern_remove_queue_calls();
    CHECK(NdisMQueueDpcEx(interruptHandle, 0, &affinity, NULL) == 1);
    while (!kern_dpc_waiting()) kern_sleep(1);
    thread = kern_spawn(deregisterThread, interruptHandle, "deregister");
    kern_sleep(20);
    CHECK(!kern_done(thread) && !kern_irq_connected());
    kern_hold_dpc(NULL);
    while (!kern_done(thread)) kern_sleep(1);
    CHECK(dpcCalls == before && kern_remove_queue_calls() == removes);
    NdisMDeregisterInterruptEx(interruptHandle);     /* not live: nothing */
    interruptHandle = NULL;
    kern_quiesce();
}

static unsigned heldPoint = (unsigned)-1;
static int closeThread, closeEntered, blockingClose, closeAgain;
static PDEVICE_OBJECT removePdo;
static unsigned haltBefore;

static void interruptStopThread(void *arg)
{
    stopAdapter(arg);
}

static void interruptRaceHook(unsigned point)
{
    if (point == WK6_IRQ_TEST_CLOSE) {
        closeEntered = 1;
        if (closeAgain) {
            int loser;
            closeAgain = 0;
            loser = kern_spawn(deregisterThread, interruptHandle, "second public close");
            while (!kern_done(loser)) kern_sleep(1);
            CHECK(kern_irq_connected());
        }
        if (blockingClose) {
            while (blockingClose) kern_stall(1);
        }
        return;
    }
    if (point != heldPoint) return;
    heldPoint = (unsigned)-1;
    if (point == WK6_IRQ_TEST_CONNECT) {
        closeThread = kern_spawn(interruptStopThread, removePdo, "remove during connect");
        while (halts == haltBefore) kern_stall(1);
        CHECK(!kern_done(closeThread));
    } else {
        closeThread = kern_spawn(deregisterThread, interruptHandle, "close during interrupt call");
        while (!closeEntered) kern_stall(1);
        if (point != WK6_IRQ_TEST_LOOKUP) CHECK(!kern_done(closeThread));
        else while (!kern_done(closeThread)) kern_stall(1);
    }
}

static PVOID registerLine(void)
{
    INTERRUPT_CHARS c = interruptChars();
    PVOID handle;
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &handle) == WKN6_STATUS_SUCCESS);
    return handle;
}

static void registerFailedLine(void *arg)
{
    INTERRUPT_CHARS c = interruptChars();
    PVOID *result = arg;
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, result) == WKN6_STATUS_RESOURCES);
}

static void fireLine(void *unused)
{
    (void)unused;
    CHECK(kern_irq_fire());
}

static BOOLEAN NTAPI closeWhileSynchronized(PVOID context)
{
    CHECK(context == &syncCalls && kern_irql() > DISPATCH_LEVEL);
    ++syncCalls;
    closeThread = kern_spawn(deregisterThread, interruptHandle, "close during synchronized callback");
    while (!closeEntered) kern_stall(1);
    CHECK(!kern_done(closeThread));
    return TRUE;
}

static void interruptRaces(PDEVICE_OBJECT device)
{
    GROUP_AFFINITY affinity = {0};
    unsigned api, point, before, disconnected;
    KIRQL old;
    INTERRUPT_CHARS c;
    PVOID result;

    NdisMDeregisterInterruptEx(interruptHandle);
    for (api = 0; api != 2; ++api) {
        for (point = WK6_IRQ_TEST_LOOKUP; point <= WK6_IRQ_TEST_INSERT; ++point) {
            WKN6_U32 queued;
            interruptHandle = registerLine();
            affinity.Mask = 3;
            heldPoint = point;
            closeEntered = 0;
            before = dpcCalls;
            Wk6HwTestInterruptHook(interruptRaceHook);
            KeRaiseIrql(0x10, &old);
            queued = api ? NdisMQueueDpc(interruptHandle, 0, 3, &affinity) :
                (WKN6_U32)NdisMQueueDpcEx(interruptHandle, 0, &affinity, &affinity);
            CHECK(kern_irql() == 0x10);
            KeLowerIrql(old);
            CHECK(queued == (point == WK6_IRQ_TEST_INSERT ? 1U : 0U));
            while (!kern_done(closeThread)) kern_sleep(1);
            /* The already inserted DPC can run before the close claims it. */
            CHECK(dpcCalls >= before && dpcCalls <= before + queued);
            CHECK(!NdisMSynchronizeWithInterruptEx(interruptHandle, 0, synchronized, &syncCalls));
        }
    }
    interruptHandle = registerLine();
    heldPoint = WK6_IRQ_TEST_SYNC;
    closeEntered = 0;
    before = syncCalls;
    CHECK(!NdisMSynchronizeWithInterruptEx(interruptHandle, 0, synchronized, &syncCalls));
    while (!kern_done(closeThread)) kern_sleep(1);
    CHECK(syncCalls == before);

    interruptHandle = registerLine();
    closeEntered = 0;
    CHECK(NdisMSynchronizeWithInterruptEx(interruptHandle, 0, closeWhileSynchronized, &syncCalls));
    while (!kern_done(closeThread)) kern_sleep(1);
    CHECK(syncCalls == before + 1);

    /* Reverse the public callers: the main thread claims while the other
     * caller attempts to close the same handle. */
    interruptHandle = registerLine();
    disconnected = kern_irq_disconnects();
    closeAgain = 1;
    NdisMDeregisterInterruptEx(interruptHandle);
    CHECK(!closeAgain && kern_irq_disconnects() == disconnected + 1);

    /* Public close claims once, even while hardware teardown is waiting. */
    interruptHandle = registerLine();
    blockingClose = 1;
    closeEntered = 0;
    disconnected = kern_irq_disconnects();
    closeThread = kern_spawn(deregisterThread, interruptHandle, "first public close");
    while (!closeEntered) kern_sleep(1);
    NdisMDeregisterInterruptEx(interruptHandle);
    haltBefore = halts;
    {
        int remover = kern_spawn(interruptStopThread, device, "remove during public close");
        while (halts == haltBefore) kern_sleep(1);
        CHECK(!kern_done(remover) && !kern_done(closeThread));
        blockingClose = 0;
        while (!kern_done(remover) || !kern_done(closeThread)) kern_sleep(1);
    }
    CHECK(kern_irq_disconnects() == disconnected + 1);

    /* Failed connect keeps the private context live until its DPC drains.
     * A successful connect whose publication loses to teardown rolls back. */
    device = startAdapter(MODE_PCI, STATUS_SUCCESS);
    NdisMDeregisterInterruptEx(interruptHandle);
    c = interruptChars();
    kern_irq_fire_on_connect();
    kern_irq_status(STATUS_INSUFFICIENT_RESOURCES);
    disconnected = kern_irq_disconnects();
    before = isrCalls;
    result = &result;
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &result) == WKN6_STATUS_RESOURCES);
    CHECK(!result && !kern_irq_connected() && isrCalls == before + 1);
    CHECK(kern_irq_disconnects() == disconnected);
    /* Failure stops new calls but leaves the entered ISR running.  No DPC
     * is queued, so only ISR rundown can keep registration from returning. */
    {
        int isrThread, registerThread;
        unsigned synchronizes = kern_irq_synchronizes();
        isrQueueDefault = FALSE;
        isrTargets = 0;
        isrRecognize = TRUE;
        isrEntered = FALSE;
        holdIsr = TRUE;
        closeEntered = 0;
        result = &result;
        isrThread = kern_irq_fire_async_on_connect(&isrEntered);
        registerThread = kern_spawn(registerFailedLine, &result, "failed connect with active ISR");
        while (!closeEntered) kern_sleep(1);
        kern_sleep(3);
        CHECK(isrEntered && !kern_done(isrThread) && !kern_done(registerThread));
        CHECK(!result && !kern_irq_connected() && kern_irq_disconnects() == disconnected);
        CHECK(kern_irq_synchronizes() == synchronizes);
        holdIsr = FALSE;
        while (!kern_done(isrThread) || !kern_done(registerThread)) kern_sleep(1);
    }
    kern_irq_status(STATUS_SUCCESS);

    /* Normal close joins an entered ISR before disconnecting the line. */
    {
        int isrThread;
        interruptHandle = registerLine();
        isrEntered = FALSE;
        holdIsr = TRUE;
        isrThread = kern_spawn(fireLine, NULL, "ISR during deregistration");
        while (!isrEntered) kern_sleep(1);
        closeEntered = 0;
        closeThread = kern_spawn(deregisterThread, interruptHandle, "close with active ISR");
        while (!closeEntered) kern_sleep(1);
        kern_sleep(3);
        CHECK(!kern_done(closeThread) && kern_irq_connected());
        holdIsr = FALSE;
        while (!kern_done(isrThread) || !kern_done(closeThread)) kern_sleep(1);
        CHECK(!kern_irq_connected() && kern_irq_disconnects() == ++disconnected);
    }

    removePdo = device;
    haltBefore = halts;
    heldPoint = WK6_IRQ_TEST_CONNECT;
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &result) == WKN6_STATUS_FAILURE);
    CHECK(!result);
    while (!kern_done(closeThread)) kern_sleep(1);
    CHECK(!kern_irq_connected() && kern_irq_disconnects() == disconnected + 1);
    Wk6HwTestInterruptHook(NULL);

    /* Hardware claims first on a published record; the public close loses. */
    device = startAdapter(MODE_PCI, STATUS_SUCCESS);
    Wk6HwTestInterruptHook(interruptRaceHook);
    blockingClose = 1;
    closeEntered = 0;
    disconnected = kern_irq_disconnects();
    closeThread = kern_spawn(interruptStopThread, device, "first hardware close");
    while (!closeEntered) kern_sleep(1);
    NdisMDeregisterInterruptEx(interruptHandle);
    CHECK(!kern_done(closeThread));
    blockingClose = 0;
    while (!kern_done(closeThread)) kern_sleep(1);
    CHECK(kern_irq_disconnects() == disconnected + 1 && !kern_irq_connected());
    Wk6HwTestInterruptHook(NULL);
}

/* The miniport calls these at DISPATCH_LEVEL (WDK 7.1 ndis.h). */
static WKN6_STATUS allocSg(PVOID dma, WKN6_NET_BUFFER *nb, PVOID context, WKN6_U32 flags, PVOID buffer, WKN6_U32 size)
{
    KIRQL old;
    WKN6_STATUS status;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    status = NdisMAllocateNetBufferSGList(dma, nb, context, flags, buffer, size);
    KeLowerIrql(old);
    return status;
}

static VOID freeSg(PVOID dma, PVOID list, WKN6_NET_BUFFER *nb)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    NdisMFreeNetBufferSGList(dma, list, nb);
    KeLowerIrql(old);
}

static void dmaChecks(void)
{
    static UCHAR data[0x6000];
    static UCHAR listBuffer[256];
    WKN6_NET_BUFFER nb, nb2, nb3;
    PMDL mdl = IoAllocateMdl(data + 0x10, 0x2000, FALSE, FALSE, NULL);
    PMDL big = IoAllocateMdl(data + 0x10, 0x5000, FALSE, FALSE, NULL);
    PSCATTER_GATHER_LIST held;
    unsigned events, before;
    CHECK(mdl != NULL && big != NULL);
    MmBuildMdlForNonPagedPool(mdl);
    MmBuildMdlForNonPagedPool(big);
    {
        WKN6_NET_BUFFER source = { 0 }, destination = { 0 };
        WKN6_U32 copied;
        source.CurrentMdl = mdl;
        source.DataLength = mdl->ByteCount + 1;
        destination.CurrentMdl = big;
        destination.CurrentMdlOffset = 1;
        destination.DataLength = 1;
        mdl->Next = big;
        data[0x10] = 0x5a;
        CHECK(NdisCopyFromNetBufferToNetBuffer(&destination, 0, 1, &source, mdl->ByteCount, &copied) ==
            WKN6_STATUS_SUCCESS && copied == 1 && data[0x11] == 0x5a);
        mdl->Next = NULL;
    }
    kern_dma_layer = TRUE;
    memset(&nb, 0, sizeof(nb));
    nb.CurrentMdl = mdl;
    nb.CurrentMdlOffset = 0x20;
    nb.DataLength = 0x100;
    nb2 = nb;
    /* Built into the miniport's buffer, from the start of the current MDL. */
    events = kern_dma_count;
    before = processCalls;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, listBuffer, sizeof(listBuffer)) == WKN6_STATUS_SUCCESS);
    CHECK(processCalls == before + 1 && lastList == (PSCATTER_GATHER_LIST)listBuffer && lastProcessContext == &nb);
    CHECK(kern_dma_events[events] == KD_BUILD_SCATTER && kern_dma_length == 0x120 &&
        kern_dma_va == MmGetMdlVirtualAddress(mdl) && kern_dma_write);
    freeSg(dmaHandle, lastList, &nb);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT_SCATTER);
    /* No buffer, or one too small: got from the provider; read direction. */
    CHECK(allocSg(dmaHandle, &nb, &nb, 0, NULL, 0) == WKN6_STATUS_SUCCESS);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_GET_SCATTER && !kern_dma_write);
    freeSg(dmaHandle, lastList, &nb);
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, listBuffer, 8) == WKN6_STATUS_SUCCESS);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_GET_SCATTER);
    freeSg(dmaHandle, lastList, &nb);
    /* Over the maximum mapping, and no data: refused before the provider. */
    nb.DataLength = 0x4001;
    events = kern_dma_count;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_RESOURCES && kern_dma_count == events);
    nb.DataLength = 0;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_RESOURCES);
    nb.DataLength = 0x100;
    /* The span from the start of the current MDL counts against the maximum
     * mapping: at the limit mapped, a byte past it refused before the provider. */
    nb3 = nb;
    nb3.CurrentMdl = big;
    nb3.CurrentMdlOffset = 0x20;
    nb3.DataLength = 0x4000 - 0x20;
    CHECK(allocSg(dmaHandle, &nb3, &nb3, 1, NULL, 0) == WKN6_STATUS_SUCCESS && kern_dma_length == 0x4000);
    freeSg(dmaHandle, lastList, &nb3);
    nb3.DataLength = 0x4000 - 0x1f;
    events = kern_dma_count;
    CHECK(allocSg(dmaHandle, &nb3, &nb3, 1, NULL, 0) == WKN6_STATUS_RESOURCES && kern_dma_count == events);
    /* The send completes inside the handler and its NET_BUFFER is reused:
     * the answer does not come from it. */
    nb3 = nb;
    completeInline = TRUE;
    CHECK(allocSg(dmaHandle, &nb3, &nb3, 1, NULL, 0) == WKN6_STATUS_SUCCESS);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT_SCATTER);
    completeInline = FALSE;
    nb3 = nb;
    CHECK(allocSg(dmaHandle, &nb3, &nb3, 1, listBuffer, sizeof(listBuffer)) == WKN6_STATUS_SUCCESS);
    freeSg(dmaHandle, lastList, &nb3);
    /* An element past 4 GB without 64-bit addressing: put back, not given. */
    kern_dma_fault |= KD_ABOVE_LIMIT;
    before = processCalls;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_RESOURCES);
    CHECK(processCalls == before && kern_dma_events[kern_dma_count - 1] == KD_PUT_SCATTER);
    kern_dma_fault &= ~(unsigned)KD_ABOVE_LIMIT;
    /* Freed inline from the handler. */
    freeInline = TRUE;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_SUCCESS);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT_SCATTER);
    freeInline = FALSE;
    /* A provider that runs the routine after returning, past 4 GB: answered
     * with success, the list put back later and the handler not called. */
    kern_dma_fault |= KD_DEFER | KD_ABOVE_LIMIT;
    before = processCalls;
    CHECK(allocSg(dmaHandle, &nb2, &nb2, 1, NULL, 0) == WKN6_STATUS_SUCCESS && processCalls == before);
    events = kern_dma_count;
    CHECK(kern_dma_run_deferred() && processCalls == before);
    CHECK(kern_dma_count == events + 1 && kern_dma_events[events] == KD_PUT_SCATTER);
    kern_dma_fault &= ~(unsigned)KD_ABOVE_LIMIT;
    /* Lists out when the registration ends, one of them still pending in
     * the provider: the adapter waits for both. */
    CHECK(allocSg(dmaHandle, &nb2, &nb2, 1, NULL, 0) == WKN6_STATUS_SUCCESS && processCalls == before);
    kern_dma_fault &= ~(unsigned)KD_DEFER;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_SUCCESS && processCalls == before + 1);
    held = lastList;
    NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, sharedVa, sharedPa);
    sharedVa = NULL;
    NdisMDeregisterScatterGatherDma(dmaHandle);
    CHECK(kern_dma_events[kern_dma_count - 1] != KD_PUT);
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_RESOURCES);
    freeSg(dmaHandle, held, &nb);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT_SCATTER);
    CHECK(kern_dma_run_deferred() && processCalls == before + 2 && lastProcessContext == &nb2);
    CHECK(kern_dma_events[kern_dma_count - 1] != KD_PUT);
    freeSg(dmaHandle, lastList, &nb2);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT);
    dmaHandle = NULL;
    kern_dma_layer = FALSE;
    IoFreeMdl(big);
    IoFreeMdl(mdl);
}

typedef struct {
    MDL Mdl;
    ULONG_PTR Frames[2];
} RAW_MDL;

typedef struct {
    unsigned Completions;
    PSCATTER_GATHER_LIST Buffer;
    BOOLEAN InlineFree, Write;
    PDEVICE_OBJECT Device;
} RAW_COMPLETION;

static VOID WK6_API rawComplete(PDEVICE_OBJECT device, PVOID reserved, PSCATTER_GATHER_LIST list, PVOID context)
{
    RAW_COMPLETION *completion = context;
    CHECK(kern_irql() == DISPATCH_LEVEL && device && device == completion->Device && !reserved);
    CHECK(list == completion->Buffer && list->NumberOfElements == 2);
    CHECK(list->Elements[0].Length + list->Elements[1].Length == 40);
    ++completion->Completions;
    if (completion->InlineFree) NdisFreeScatterGatherList(adapterHandle, list, completion->Write);
}

static void initRaw(WK6_RAW_SG_PARAMETERS *p, RAW_MDL mdls[2], RAW_COMPLETION *completion,
    PSCATTER_GATHER_LIST list)
{
    memset(mdls, 0, 2 * sizeof(*mdls));
    mdls[0].Mdl.Next = &mdls[1].Mdl;
    mdls[0].Mdl.StartVa = (PVOID)(ULONG_PTR)0x1000;
    mdls[0].Mdl.ByteCount = 32;
    mdls[1].Mdl.StartVa = (PVOID)(ULONG_PTR)0x4000;
    mdls[1].Mdl.ByteCount = 32;
    mdls[0].Mdl.MdlFlags = MDL_PAGES_LOCKED;
    mdls[1].Mdl.MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    mdls[0].Mdl.Size = mdls[1].Mdl.Size = sizeof(*mdls);
    mdls[0].Frames[0] = 0x60;
    mdls[1].Frames[0] = 0x100;
    memset(p, 0, sizeof(*p));
    p->Header.Type = 0x80;
    p->Header.Revision = 1;
    p->Header.Size = WK6_SIZE_RAW_SG_1;
    p->Mdl = &mdls[0].Mdl;
    p->CurrentVa = (PVOID)(ULONG_PTR)0x1010;
    p->Length = 40;
    p->ProcessSGListHandler = rawComplete;
    p->Context = completion;
    p->ScatterGatherListBuffer = list;
    memset(completion, 0, sizeof(*completion));
    completion->Buffer = list;
    ((VOID (WK6_API *)(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PVOID *, PVOID *))
        Wk6Lookup("NdisMGetDeviceProperty"))(adapterHandle, NULL, &completion->Device, NULL, NULL, NULL);
}

static void msixChecks(void)
{
    WK6_MSIX_PARAMETERS p = { {WKN6_OBJECT_DEFAULT, 1, WK6_SIZE_MSIX_1}, 0, 3, 1 };
    KIRQL lockIrql, old;
    WKN6_STATUS (WK6_API *configure)(PVOID, const WK6_MSIX_PARAMETERS *) =
        (WKN6_STATUS (WK6_API *)(PVOID, const WK6_MSIX_PARAMETERS *))Wk6Lookup("NdisMConfigMSIXTableEntry");
    CHECK(configure && WK6_SIZE_MSIX_1 == 16);
    for (; p.ConfigOperation < 3; ++p.ConfigOperation)
        CHECK(configure(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.ConfigOperation = 1;
    CHECK(configure(&p, &p) == WKN6_STATUS_INVALID_PARAMETER);
    CHECK(configure(adapterHandle, NULL) == WKN6_STATUS_INVALID_PARAMETER);
    --p.Header.Size;
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    ++p.Header.Size;
    ++p.Header.Revision;
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    --p.Header.Revision;
    p.ConfigOperation = (WKN6_U32)-1;
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.ConfigOperation = 1;
    /* An ISR can interrupt a caller that holds the adapter table lock. */
    Wk6Lock(&lockIrql);
    KeRaiseIrql(HIGH_LEVEL, &old);
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(configure(NULL, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.Header.Type = 0x83;
    CHECK(configure(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    KeLowerIrql(old);
    Wk6Unlock(lockIrql);
}

static void rawChecks(void)
{
    ULONGLONG storage[64];
    WK6_RAW_SG_PARAMETERS p;
    RAW_MDL mdls[2];
    RAW_COMPLETION completion;
    SG_DESCRIPTION d = sgDescription();
    PVOID old, current;
    unsigned events, registrationEvents;
    WKN6_STATUS (WK6_API *build)(PVOID, WK6_RAW_SG_PARAMETERS *) =
        (WKN6_STATUS (WK6_API *)(PVOID, WK6_RAW_SG_PARAMETERS *))Wk6Lookup("NdisBuildScatterGatherList");
    VOID (WK6_API *put)(PVOID, PSCATTER_GATHER_LIST, BOOLEAN) =
        (VOID (WK6_API *)(PVOID, PSCATTER_GATHER_LIST, BOOLEAN))Wk6Lookup("NdisFreeScatterGatherList");
    CHECK(build && put && WK6_SIZE_RAW_SG_1 == (sizeof(PVOID) == 8 ? 72 : 48));
    initRaw(&p, mdls, &completion, (PSCATTER_GATHER_LIST)storage);

#ifdef WK6_HW_ROUTE_C
    kern_dma_fault |= KD_REFUSE_V2 | KD_NO_BUILD;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &old) == WKN6_STATUS_SUCCESS);
    p.ScatterGatherListBufferSize = sizeof(storage);
    events = kern_dma_count;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(kern_dma_count == events && !completion.Completions && !p.ScatterGatherListBufferSizeNeeded);
    NdisMDeregisterScatterGatherDma(old);
    kern_dma_fault &= ~(unsigned)(KD_REFUSE_V2 | KD_NO_BUILD);

    kern_dma_fault |= KD_FEW_REGISTERS;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &old) == WKN6_STATUS_SUCCESS);
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_RESOURCES && !completion.Completions);
    NdisMDeregisterScatterGatherDma(old);
    kern_dma_fault &= ~(unsigned)KD_FEW_REGISTERS;
#endif
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &old) == WKN6_STATUS_SUCCESS);
    events = kern_dma_count;
    CHECK(build(old, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.ScatterGatherListBufferSize = 1;
    p.QueueId = 1;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    p.QueueId = 0;
    p.SharedMemoryUsage = 1;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    p.SharedMemoryUsage = 0;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_BUFFER_TOO_SHORT);
    CHECK(p.ScatterGatherListBufferSizeNeeded == d.ScatterGatherListSize);
    p.ScatterGatherListBufferSize = p.ScatterGatherListBufferSizeNeeded;
    p.CurrentVa = mdls[1].Mdl.StartVa;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.CurrentVa = (PVOID)(ULONG_PTR)0x1010;
    p.Length = 49;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.Length = 40;
    mdls[1].Mdl.MdlFlags = 0;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    mdls[1].Mdl.MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    mdls[1].Frames[0] = 0x100000;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    mdls[1].Frames[0] = 0x100;
    kern_dma_fault |= KD_REFUSE_SCATTER;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_RESOURCES);
    kern_dma_fault &= ~(unsigned)KD_REFUSE_SCATTER;
    CHECK(kern_dma_count == events && !completion.Completions);

    /* Record 0119, hard-names amendment: caller storage at pointer
     * alignment. A list at a 4-byte offset is built on x86 and refused on
     * x64; less than that is refused on both. */
    p.ScatterGatherListBuffer = (PSCATTER_GATHER_LIST)((char *)storage + 2);
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    p.ScatterGatherListBuffer = (PSCATTER_GATHER_LIST)((char *)storage + 4);
    completion.Buffer = p.ScatterGatherListBuffer;
    completion.InlineFree = completion.Write = TRUE;
    p.Flags = 1;
    if (sizeof(PVOID) == 8) {
        CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
        CHECK(kern_dma_count == events && !completion.Completions);
    } else {
        CHECK(build(adapterHandle, &p) == WKN6_STATUS_SUCCESS && completion.Completions == 1);
        CHECK(kern_dma_count == events + 2 && kern_dma_events[events] == KD_BUILD_SCATTER &&
            kern_dma_events[events + 1] == KD_PUT_SCATTER);
        events = kern_dma_count;
        completion.Completions = 0;
    }
    p.ScatterGatherListBuffer = completion.Buffer = (PSCATTER_GATHER_LIST)storage;

    completion.InlineFree = completion.Write = TRUE;
    p.Flags = 1;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_SUCCESS && completion.Completions == 1);
    CHECK(kern_dma_count == events + 2 && kern_dma_events[events] == KD_BUILD_SCATTER &&
        kern_dma_events[events + 1] == KD_PUT_SCATTER);
    CHECK(kern_dma_va == p.CurrentVa && kern_dma_length == p.Length && kern_dma_write);
    put(adapterHandle, completion.Buffer, TRUE);
    CHECK(kern_dma_count == events + 2);

    /* Delayed completion carries the original provider across deregistration
     * and a new registration on the same miniport. */
    completion.InlineFree = completion.Write = FALSE;
    p.Flags = 0;
    kern_dma_layer = TRUE;
    kern_dma_fault |= KD_DEFER;
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_SUCCESS && completion.Completions == 1);
    kern_dma_fault &= ~(unsigned)KD_DEFER;
    put(adapterHandle, completion.Buffer, FALSE);
    CHECK(build(adapterHandle, &p) == WKN6_STATUS_INVALID_PARAMETER);
    registrationEvents = kern_dma_count;
    NdisMDeregisterScatterGatherDma(old);
    CHECK(kern_dma_count == registrationEvents);
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &current) == WKN6_STATUS_SUCCESS && current != old);
    events = kern_dma_count;
    NdisMDeregisterScatterGatherDma(old);
    CHECK(kern_dma_count == events);
    CHECK(kern_dma_run_deferred() && completion.Completions == 2);
    events = kern_dma_count;
    put(current, completion.Buffer, FALSE);
    CHECK(kern_dma_count == events);
    put(adapterHandle, completion.Buffer, TRUE);
    CHECK(kern_dma_count == events + 2 && kern_dma_events[events] == KD_PUT_SCATTER &&
        kern_dma_events[events + 1] == KD_PUT);
    put(adapterHandle, completion.Buffer, FALSE);
    CHECK(kern_dma_count == events + 2);
    NdisMDeregisterScatterGatherDma(current);
    kern_dma_layer = FALSE;
}

static void rawStop(void *pdo)
{
    stopAdapter(pdo);
}

static void rawHaltChecks(void)
{
    ULONGLONG storage[64];
    WK6_RAW_SG_PARAMETERS p;
    RAW_MDL mdls[2];
    RAW_COMPLETION completion;
    PDEVICE_OBJECT pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(adapterHandle);
    BOOLEAN halting;
    KIRQL old;
    unsigned before = halts;
    int stop;
    CHECK(adapter != NULL);
    initRaw(&p, mdls, &completion, (PSCATTER_GATHER_LIST)storage);
    p.Flags = 1;
    p.ScatterGatherListBufferSize = sizeof(storage);
    CHECK(!rawHaltList);
    rawHaltList = p.ScatterGatherListBuffer;
    kern_dma_fault |= KD_DEFER;
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_SUCCESS);
    kern_dma_fault &= ~(unsigned)KD_DEFER;
    stop = kern_spawn(rawStop, pdo, "raw SG halt");
    do {
        kern_sleep(1);
        Wk6Lock(&old);
        halting = adapter->Halting;
        Wk6Unlock(old);
    } while (!halting);
    Wk6ReleaseAdapter(adapter);
    CHECK(halts == before && !kern_done(stop));
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_NOT_SUPPORTED);
    CHECK(kern_dma_run_deferred() && completion.Completions == 1);
    while (!kern_done(stop)) kern_sleep(1);
    CHECK(halts == before + 1 && !rawHaltList);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}

static void rawAbandonChecks(void)
{
    ULONGLONG storage[64];
    WK6_RAW_SG_PARAMETERS p;
    RAW_MDL mdls[2];
    RAW_COMPLETION completion;
    long pool = kern_outstanding(KM_POOL);
    PDEVICE_OBJECT pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    unsigned at, before;
    static const char abandoned[] =
        "wkndis6: 1 raw scatter-gather mappings abandoned by miniport at halt\n";

    initRaw(&p, mdls, &completion, (PSCATTER_GATHER_LIST)storage);
    p.Flags = 1;
    p.ScatterGatherListBufferSize = sizeof(storage);
    CHECK(NdisBuildScatterGatherList(adapterHandle, &p) == WKN6_STATUS_SUCCESS &&
        completion.Completions == 1);
#ifdef WK6_HW_ROUTE_C
    kern_dma_mark_abandoned(FALSE);
#else
    kern_dma_mark_abandoned(TRUE);
#endif
    before = kern_logged_line(abandoned);
    at = kern_dma_count;
    stopAdapter(pdo);
    CHECK(kern_logged_line(abandoned) == before + 1);
    for (; at < kern_dma_count; ++at) CHECK(kern_dma_events[at] != KD_PUT_SCATTER);
#ifdef WK6_HW_ROUTE_C
    CHECK(kern_dma_reap_abandoned() == 1);
#else
    CHECK(kern_dma_reap_abandoned() == 0);
#endif
    CHECK(kern_outstanding(KM_POOL) == pool);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}

/* Record 0112, section 3.11: a registration made at the wrong level is
 * refused; at DISPATCH_LEVEL the refusal is traced, above it nothing is
 * printed (DbgPrint can deadlock there). */
static void irqlTraceChecks(void)
{
    static const char irqLine[] = "wkndis6: NdisMRegisterInterruptEx refused (c0000001): not at PASSIVE_LEVEL\n";
    static const char sgLine[] = "wkndis6: NdisMRegisterScatterGatherDma refused (c0000001): not at PASSIVE_LEVEL\n";
    static const char sharedLine[] = "wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no output pointer\n";
    INTERRUPT_CHARS c = interruptChars();
    SG_DESCRIPTION d = sgDescription();
    PVOID handle = &handle;
    PHYSICAL_ADDRESS pa;
    KIRQL old;
    unsigned irqLines = kern_logged_line(irqLine), sgLines = kern_logged_line(sgLine);
    unsigned sharedLines = kern_logged_line(sharedLine), before;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &handle) == WKN6_STATUS_FAILURE && !handle);
    handle = &handle;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_FAILURE && !handle);
    NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, NULL, &pa);
    KeLowerIrql(old);
    CHECK(kern_logged_line(irqLine) == irqLines + 1 && kern_logged_line(sgLine) == sgLines + 1);
    CHECK(kern_logged_line(sharedLine) == sharedLines + 1);
    /* The shared-memory refusal after the adapter is entered, at
     * DISPATCH_LEVEL with both outputs: traced (no registration now). */
    {
        static const char noRegistration[] =
            "wkndis6: NdisMAllocateSharedMemory of 4096 bytes refused: no scatter-gather registration\n";
        unsigned lines = kern_logged_line(noRegistration);
        PVOID va = &va;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &va, &pa);
        KeLowerIrql(old);
        CHECK(!va && kern_logged_line(noRegistration) == lines + 1);
    }
    /* At device level: the same refusals, and no DbgPrint at all. */
    kern_quiesce();
    before = kern_log_count();
    KeRaiseIrql(0x10, &old);
    handle = &handle;
    CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &handle) == WKN6_STATUS_FAILURE && !handle);
    handle = &handle;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_FAILURE && !handle);
    NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, NULL, &pa);
    {
        /* Both outputs valid: refused before the adapter lookup's spin lock
         * (which the test kernel refuses above DISPATCH_LEVEL). */
        PVOID va = &va;
        pa.QuadPart = 1;
        NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &va, &pa);
        CHECK(!va && !pa.QuadPart);
    }
    KeLowerIrql(old);
    CHECK(kern_log_count() == before);
}

static void lateDeregistration(void *unused)
{
    (void)unused;
    kern_set_cpu(1);
    while (!deregisterGo) kern_sleep(1);
    NdisMDeregisterScatterGatherDma(dmaHandle);
    deregisterDone = TRUE;
}

/* After the initialize: registrations a provider cannot serve, the list size
 * where the provider cannot calculate it, and a registration ended while
 * the provider's call is still on the stack. */
static void dmaAdmissionChecks(void)
{
    static UCHAR data[0x2000];
    SG_DESCRIPTION d;
    PVOID handle;
    WKN6_NET_BUFFER nb;
    PMDL mdl;
    int thread;
    unsigned shape, events, lines;
    ULONGLONG expected;
    /* The Windows 95 provider's operations, by either header: Get and Put
     * but no build or calculate, so no chain walk; refused, and with it
     * shared memory. */
    for (shape = 0; shape < 2; ++shape) {
        d = sgDescription();
        handle = &handle;
        kern_dma_fault |= shape ? KD_NULL_BUILD : KD_NO_BUILD;
        events = kern_dma_count;
#ifdef WK6_HW_ROUTE_C
        {
            /* Record 0118, section 4: route C takes a version 1 provider (the
             * 2000 HAL), sizes the list itself and maps with Get only. */
            static UCHAR v1data[0x3000];
            static UCHAR v1list[512];
            PMDL v1mdl = IoAllocateMdl(v1data + 0x10, 0x2000, FALSE, FALSE, NULL);
            CHECK(v1mdl != NULL);
            MmBuildMdlForNonPagedPool(v1mdl);
            kern_dma_fault |= KD_REFUSE_V2;
            CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS && handle);
            kern_dma_fault &= ~(unsigned)KD_REFUSE_V2;
            CHECK(kern_dma_description.Version == DEVICE_DESCRIPTION_VERSION);
            CHECK(d.ScatterGatherListSize == (ULONG)((ULONGLONG)offsetof(SCATTER_GATHER_LIST, Elements) +
                (ULONGLONG)sizeof(SCATTER_GATHER_ELEMENT) *
                (((ULONGLONG)PAGE_SIZE - 1 + d.MaximumPhysicalMapping + PAGE_SIZE - 1) / PAGE_SIZE)));
            memset(&nb, 0, sizeof(nb));
            nb.CurrentMdl = v1mdl;
            nb.DataLength = 0x100;
            kern_dma_layer = TRUE;
            CHECK(allocSg(handle, &nb, &nb, 1, v1list, sizeof(v1list)) == WKN6_STATUS_SUCCESS);
            CHECK(kern_dma_events[kern_dma_count - 1] == KD_GET_SCATTER);
            freeSg(handle, lastList, &nb);
            sharedVa = &sharedVa;
            NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &sharedVa, &sharedPa);
            CHECK(sharedVa && sharedPa.QuadPart);
            NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, sharedVa, sharedPa);
            sharedVa = NULL;
            NdisMDeregisterScatterGatherDma(handle);
            kern_dma_fault &= ~(unsigned)(KD_NO_BUILD | KD_NULL_BUILD);
            IoFreeMdl(v1mdl);
            (void)lines;
            continue;
        }
#endif
        lines = kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): the DMA provider walks no MDL chain\n");
        CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_NOT_SUPPORTED && !handle);
        CHECK(kern_logged_line("wkndis6: NdisMRegisterScatterGatherDma refused (c00000bb): the DMA provider walks no MDL chain\n") == lines + 1);
        CHECK(kern_dma_count == events + 1 && kern_dma_events[events] == KD_PUT);
        kern_dma_fault &= ~(unsigned)(KD_NO_BUILD | KD_NULL_BUILD);
        sharedVa = &sharedVa;
        NdisMAllocateSharedMemory(adapterHandle, 4096, TRUE, &sharedVa, &sharedPa);
        CHECK(!sharedVa && !sharedPa.QuadPart);
    }
    /* The largest maximum mapping, and no calculate answer: the layer's size,
     * at the worst page offset, without wrapping. */
    d = sgDescription();
    d.MaximumPhysicalMapping = 0xffffffffUL;
    kern_dma_fault |= KD_REFUSE_CALCULATE;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS && handle);
    kern_dma_fault &= ~(unsigned)KD_REFUSE_CALCULATE;
    expected = (ULONGLONG)offsetof(SCATTER_GATHER_LIST, Elements) + (ULONGLONG)sizeof(SCATTER_GATHER_ELEMENT) *
        (((ULONGLONG)PAGE_SIZE - 1 + 0xffffffffULL + PAGE_SIZE - 1) / PAGE_SIZE);
    CHECK(d.ScatterGatherListSize == expected);
    NdisMDeregisterScatterGatherDma(handle);
    /* The registration ends on another processor while the handler holds
     * the list: the DMA adapter outlives the provider's call. */
    d = sgDescription();
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS);
    dmaHandle = handle;
    mdl = IoAllocateMdl(data + 0x10, 0x1000, FALSE, FALSE, NULL);
    CHECK(mdl != NULL);
    MmBuildMdlForNonPagedPool(mdl);
    kern_dma_layer = TRUE;
    memset(&nb, 0, sizeof(nb));
    nb.CurrentMdl = mdl;
    nb.DataLength = 0x100;
    deregisterGo = deregisterDone = FALSE;
    thread = kern_spawn(lateDeregistration, NULL, "deregister");
    deregisterInside = TRUE;
    events = kern_dma_count;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_SUCCESS);
    deregisterInside = FALSE;
    while (!kern_done(thread)) kern_sleep(1);
    CHECK(kern_dma_events[kern_dma_count - 1] == KD_PUT && kern_dma_events[kern_dma_count - 2] == KD_PUT_SCATTER);
    CHECK(kern_dma_count == events + 3);
    dmaHandle = NULL;
    kern_dma_layer = FALSE;
    IoFreeMdl(mdl);
}

/* Record 0149: NdisMAllocateSharedMemoryAsync on a live adapter: refusals
 * (NDIS_STATUS_FAILURE, no completion), requests from DISPATCH_LEVEL
 * completed later at PASSIVE_LEVEL exactly once, the allocation's failure
 * completed with a NULL address, a free and a new request inside the
 * completion, and a registration ended before the request runs. */
static void asyncChecks(void)
{
    static const char noHandler[] =
        "wkndis6: NdisMAllocateSharedMemoryAsync of 4096 bytes refused: no SharedMemAllocateCompleteHandler\n";
    static const char notRegistration[] =
        "wkndis6: NdisMAllocateSharedMemoryAsync of 4096 bytes refused: not a scatter-gather registration\n";
    static const char noLength[] = "wkndis6: NdisMAllocateSharedMemoryAsync of 0 bytes refused: no length\n";
    SG_DESCRIPTION d = sgDescription();
    ASYNC_REQUEST one, two, failed, freed, deregistered;
    PVOID handle = NULL, bogus = NULL;
    unsigned base = asyncCompletions, lines, before;
    KIRQL old;
    memset(&one, 0, sizeof(one));
    memset(&two, 0, sizeof(two));
    memset(&failed, 0, sizeof(failed));
    memset(&freed, 0, sizeof(freed));
    memset(&deregistered, 0, sizeof(deregistered));
    memset(&asyncAgain, 0, sizeof(asyncAgain));
    lines = kern_logged_line(notRegistration);
    CHECK(NdisMAllocateSharedMemoryAsync(NULL, 4096, TRUE, &one) == WKN6_STATUS_FAILURE);
    CHECK(NdisMAllocateSharedMemoryAsync(&bogus, 4096, TRUE, &one) == WKN6_STATUS_FAILURE);
    CHECK(kern_logged_line(notRegistration) == lines + 2);
    /* A registration without SharedMemAllocateCompleteHandler. */
    d.SharedMemAllocateCompleteHandler = NULL;
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS && handle);
    lines = kern_logged_line(noHandler);
    CHECK(NdisMAllocateSharedMemoryAsync(handle, 4096, TRUE, &one) == WKN6_STATUS_FAILURE);
    CHECK(kern_logged_line(noHandler) == lines + 1);
    NdisMDeregisterScatterGatherDma(handle);
    d = sgDescription();
    CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS && handle);
    dmaHandle = handle;
    lines = kern_logged_line(noLength);
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 0, TRUE, &one) == WKN6_STATUS_FAILURE);
    CHECK(kern_logged_line(noLength) == lines + 1);
    /* Above DISPATCH_LEVEL: refused, nothing printed. */
    kern_quiesce();
    before = kern_log_count();
    KeRaiseIrql(0x10, &old);
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &one) == WKN6_STATUS_FAILURE);
    KeLowerIrql(old);
    CHECK(kern_log_count() == before);
    CHECK(asyncCompletions == base && !kern_work_pending());
    /* From DISPATCH_LEVEL: pending, completed later on a worker. */
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &one) == WKN6_STATUS_PENDING);
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 8192, FALSE, &two) == WKN6_STATUS_PENDING);
    CHECK(!one.Done && !two.Done);
    KeLowerIrql(old);
    waitAsync(base + 2);
    CHECK(one.Done == 1 && one.Va && one.Pa.QuadPart && one.Bytes == 4096);
    CHECK(two.Done == 1 && two.Va && two.Pa.QuadPart && two.Bytes == 8192);
    NdisMFreeSharedMemory(adapterHandle, 4096, TRUE, one.Va, one.Pa);
    NdisMFreeSharedMemory(adapterHandle, 8192, FALSE, two.Va, two.Pa);
    /* The allocation fails: completed with a NULL address. */
    kern_dma_fault |= KD_REFUSE_COMMON;
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 8192, TRUE, &failed) == WKN6_STATUS_PENDING);
    waitAsync(base + 3);
    kern_dma_fault &= ~(unsigned)KD_REFUSE_COMMON;
    CHECK(failed.Done == 1 && !failed.Va && !failed.Pa.QuadPart && failed.Bytes == 8192);
    /* Freed and asked again inside the completion. */
    freed.FreeInline = freed.Resubmit = TRUE;
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &freed) == WKN6_STATUS_PENDING);
    waitAsync(base + 5);
    CHECK(freed.Done == 1 && !freed.Va && asyncAgain.Done == 1 && asyncAgain.Va && asyncAgain.Bytes == 8192);
    NdisMFreeSharedMemory(adapterHandle, 8192, TRUE, asyncAgain.Va, asyncAgain.Pa);
    /* The registration ends before the request runs: the allocation has no
     * registration, and the completion carries the failure form. */
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &deregistered) == WKN6_STATUS_PENDING);
    CHECK(!deregistered.Done);
    NdisMDeregisterScatterGatherDma(dmaHandle);
    dmaHandle = NULL;
    waitAsync(base + 6);
    CHECK(deregistered.Done == 1 && !deregistered.Va);
}

static void asyncStopThread(void *pdo)
{
    stopAdapter(pdo);
}

/* Record 0149: requests outstanding at the halt. One still queued is
 * completed by the halt, with the failure form, before MiniportHaltEx; one
 * whose completion is running holds the halt until it returns. Neither is
 * completed twice, and no completion follows the halt. */
static void asyncHaltChecks(void)
{
    ASYNC_REQUEST queued, held;
    PDEVICE_OBJECT pdo;
    unsigned base = asyncCompletions, haltsBefore, waited;
    int stop;
    memset(&queued, 0, sizeof(queued));
    memset(&held, 0, sizeof(held));
    pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    CHECK(dmaHandle != NULL);
    haltsBefore = halts;
    Wk6HwTestHoldShared = TRUE;
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &queued) == WKN6_STATUS_PENDING);
    CHECK(!queued.Done && kern_work_pending() == 1);
    stopAdapter(pdo);
    CHECK(halts == haltsBefore + 1);
    CHECK(queued.Done == 1 && !queued.Va && queued.Bytes == 4096 && queued.HaltsAtDone == haltsBefore);
    /* Its own item, run after the halt, completes nothing again. */
    Wk6HwTestHoldShared = FALSE;
    waitAsync(base + 1);
    CHECK(queued.Done == 1);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;

    pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    CHECK(dmaHandle != NULL);
    haltsBefore = halts;
    held.Hold = TRUE;
    CHECK(NdisMAllocateSharedMemoryAsync(dmaHandle, 4096, TRUE, &held) == WKN6_STATUS_PENDING);
    for (waited = 0; waited < 1000 && !held.Entered; ++waited) kern_sleep(1);
    CHECK(held.Entered && held.Done == 1 && held.Va);
    stop = kern_spawn(asyncStopThread, pdo, "async-stop");
    kern_sleep(20);
    CHECK(halts == haltsBefore && !kern_done(stop));
    held.Hold = FALSE;
    for (waited = 0; waited < 1000 && !kern_done(stop); ++waited) kern_sleep(1);
    CHECK(kern_done(stop) && halts == haltsBefore + 1 && held.HaltsAtDone == haltsBefore);
    waitAsync(base + 2);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}

static volatile int otherState;

static void otherWriter(void *lock)
{
    LOCK_STATE_EX state;
    kern_set_cpu(1);
    otherState = 1;
    NdisAcquireRWLockWrite(lock, &state, 0);
    otherState = 2;
    NdisReleaseRWLock(lock, &state);
    otherState = 3;
}

static void lockChecks(void)
{
    PVOID lock = NdisAllocateRWLock(driverHandle);
    LOCK_STATE_EX a, b, c;
    int thread;
    CHECK(lock != NULL);
    kern_set_cpu(0);
    NdisAcquireRWLockRead(lock, &a, 0);
    CHECK(kern_irql() == DISPATCH_LEVEL && a.OldIrql == PASSIVE_LEVEL);
    NdisAcquireRWLockRead(lock, &b, 1);           /* recursion, already at dispatch */
    thread = kern_spawn(otherWriter, lock, "writer");
    while (otherState != 1) kern_stall(1);
    kern_stall(5);
    CHECK(otherState == 1);                       /* readers keep the other processor out */
    NdisReleaseRWLock(lock, &b);
    CHECK(kern_irql() == DISPATCH_LEVEL);
    NdisReleaseRWLock(lock, &a);
    CHECK(kern_irql() == PASSIVE_LEVEL);
    while (!kern_done(thread)) kern_sleep(1);
    CHECK(otherState == 3);
    NdisAcquireRWLockWrite(lock, &a, 0);
    NdisAcquireRWLockWrite(lock, &b, 1);          /* write recursion on one processor */
    NdisAcquireRWLockRead(lock, &c, 1);           /* read under its own write */
    NdisReleaseRWLock(lock, &c);
    NdisReleaseRWLock(lock, &b);
    otherState = 0;
    thread = kern_spawn(otherWriter, lock, "writer");
    while (otherState != 1) kern_stall(1);
    kern_stall(5);
    CHECK(otherState == 1);
    NdisReleaseRWLock(lock, &a);
    CHECK(kern_irql() == PASSIVE_LEVEL);
    while (!kern_done(thread)) kern_sleep(1);
    CHECK(otherState == 3);
    NdisFreeRWLock(lock);
}

static void processorChecks(void)
{
    UCHAR buffer[256];
    SIZE_T size = 0, needed;
    PROCESSOR_INFO *info = (PROCESSOR_INFO *)(void *)buffer;
    PROCESSOR_ENTRY *entry;
    CHECK(NdisGetProcessorInformationEx(NULL, NULL, &size) == WKN6_STATUS_BUFFER_TOO_SHORT);
    needed = size;
    CHECK(needed == sizeof(PROCESSOR_INFO) + 2 * sizeof(PROCESSOR_ENTRY));
    size = needed - 1;
    CHECK(NdisGetProcessorInformationEx(NULL, buffer, &size) == WKN6_STATUS_BUFFER_TOO_SHORT && size == needed);
    CHECK(NdisGetProcessorInformationEx(driverHandle, buffer, &size) == WKN6_STATUS_SUCCESS && size == needed);
    CHECK(info->Header.Type == 0x80 && info->Header.Revision == 1 && info->Header.Size == sizeof(PROCESSOR_INFO));
    CHECK(info->NumberOfProcessors == 2 && info->ProcessorInfoOffset == sizeof(PROCESSOR_INFO) &&
        info->ProcessorInfoEntrySize == sizeof(PROCESSOR_ENTRY));
    CHECK(info->NumSockets >= 1 && info->NumCores >= 1 && info->NumCores <= 2 &&
        info->NumCoresPerSocket >= 1 && info->MaxHyperThreadingProcsPerCore >= 1);
    entry = (PROCESSOR_ENTRY *)(void *)(buffer + info->ProcessorInfoOffset);
    CHECK(entry[0].Number == 0 && entry[1].Number == 1 && !entry[0].Group && !entry[1].Group);
    CHECK(entry[1].SocketId < info->NumSockets && entry[1].CoreId < info->NumCores);
    if (variantNoServices) CHECK(!kern_affinity_sets() && !kern_affinity_reverts());
    else CHECK(kern_affinity_sets() == 2 && kern_affinity_reverts() == 1);
}

#ifdef WK6_HW_ROUTE_C
static void runDeferredList(void *unused)
{
    (void)unused;
    kern_set_cpu(1);
    CHECK(kern_dma_run_deferred());
}

static void stopThread(void *pdo)
{
    stopAdapter(pdo);
    stopSawHandlerOut = handlerOut;
}

static void pauseThread(void *adapter)
{
    Wk6Pause(adapter);
}

static void sgSendDone(PVOID context, PVOID cookie, ULONG status)
{
    CHECK(context == &adapterContext && cookie == &sgCancels && status == WKN_REQUEST_ABORTED);
    CHECK(!sgWithdrawals && ++sgSendCompletions == 1);
}

static void sgWithdrawn(PVOID context)
{
    CHECK(context == &adapterContext && sgSendCompletions == 1 && ++sgWithdrawals == 1);
}

/* Record 0118: a pending HAL list holds a cancelled send through pause. The
 * list handler completes it, but teardown still waits for the handler to leave. */
static void sgSendTeardownChecks(void)
{
    static const UCHAR frame[64] = { 0 };
    static const WKN_CLIENT client = {
        &adapterContext, NULL, NULL, NULL, sgSendDone, NULL, NULL, sgWithdrawn, NULL
    };
    const WKN_HOST_INTERFACE *table = WkNdisAnchor.Table;
    WKN_PIECE piece = { frame, sizeof(frame) };
    PDEVICE_OBJECT pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    PVOID claim;
    unsigned waited, number, calls = processCalls, haltsBefore = halts;
    int pause, sg, stop;

    CHECK(table->Find(address, &number) == WKN_SUCCESS);
    CHECK(table->Claim(1, TRUE, number, TRUE, &client, &claim) == WKN_SUCCESS);
    sendWithSg = kern_dma_layer = TRUE;
    kern_dma_fault |= KD_DEFER;
    CHECK(table->Send(claim, &piece, 1, &sgCancels) == WKN_PENDING);
    for (waited = 0; waited < 1000 && !pendingSgSend; ++waited) kern_sleep(1);
    CHECK(pendingSgSend);
    kern_dma_fault &= ~(unsigned)KD_DEFER;
    pause = kern_spawn(pauseThread, adapterHandle, "sg-pause");
    for (waited = 0; waited < 1000 && !sgSendPaused; ++waited) kern_sleep(1);
    CHECK(sgSendPaused);
    Wk6CancelSendPackets(adapterHandle, &sgCancels);
    Wk6CancelSendPackets(adapterHandle, &sgCancels);
    CHECK(sgCancels == 1 && !kern_done(pause) && processCalls == calls && !sgSendCompletions);

    holdHandler = TRUE;
    handlerIn = handlerOut = stopSawHandlerOut = FALSE;
    sg = kern_spawn(runDeferredList, NULL, "sg-send");
    for (waited = 0; waited < 1000 && (!handlerIn || !kern_done(pause) || !sgSendCompletions); ++waited)
        kern_sleep(1);
    CHECK(handlerIn && kern_done(pause) && sgSendCompletions == 1);
    CHECK(!pendingSgSend && processCalls == calls + 1 && !handlerOut);
    stop = kern_spawn(stopThread, pdo, "sg-stop");
    for (waited = 0; waited < 1000 && halts == haltsBefore; ++waited) kern_sleep(1);
    CHECK(halts == haltsBefore + 1);
    kern_sleep(20);
    CHECK(!kern_done(stop) && !handlerOut);
    holdHandler = FALSE;
    for (waited = 0; waited < 1000 && (!kern_done(stop) || !kern_done(sg)); ++waited) kern_sleep(1);
    CHECK(kern_done(stop) && kern_done(sg));
    CHECK(stopSawHandlerOut && sgWithdrawals == 1 && sgSendCompletions == 1);
    CHECK(!kern_dma_run_deferred() && processCalls == calls + 1);
    table->Release(1);
    sendWithSg = kern_dma_layer = FALSE;
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}

/* Record 0118: the image's ProcessSGListHandler still on another processor's
 * stack after it freed its list inline (a list requested directly, no send
 * submitted); the halt that follows returns only after the handler has. */
static void sgTeardownChecks(void)
{
    static UCHAR data[0x1000];
    WKN6_NET_BUFFER nb;
    PDEVICE_OBJECT pdo;
    PMDL mdl;
    int sg, stop;
    unsigned haltsBefore;
    pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    CHECK(dmaHandle != NULL);
    mdl = IoAllocateMdl(data + 0x10, 0x800, FALSE, FALSE, NULL);
    CHECK(mdl != NULL);
    MmBuildMdlForNonPagedPool(mdl);
    memset(&nb, 0, sizeof(nb));
    nb.CurrentMdl = mdl;
    nb.DataLength = 0x100;
    kern_dma_layer = TRUE;
    kern_dma_fault |= KD_DEFER;
    CHECK(allocSg(dmaHandle, &nb, &nb, 1, NULL, 0) == WKN6_STATUS_SUCCESS);
    kern_dma_fault &= ~(unsigned)KD_DEFER;
    holdHandler = TRUE;
    handlerIn = handlerOut = stopSawHandlerOut = FALSE;
    sg = kern_spawn(runDeferredList, NULL, "sg");
    while (!handlerIn) kern_sleep(1);
    haltsBefore = halts;
    stop = kern_spawn(stopThread, pdo, "stop");
    while (halts == haltsBefore) kern_sleep(1);
    kern_sleep(20);
    CHECK(!kern_done(stop) && !handlerOut);
    holdHandler = FALSE;
    while (!kern_done(stop) || !kern_done(sg)) kern_sleep(1);
    CHECK(handlerOut && stopSawHandlerOut);
    kern_dma_layer = FALSE;
    IoFreeMdl(mdl);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
}
#endif

/* Record 0119, easy-names amendment: the processor and group names over this
 * system's two processors (route A's KeNumberProcessors, route C's active
 * set), and periodic timer dispatch with current and older lower hosts. */
static PKTIMER easyTimer;
static PKDPC easyDpc;
static LONG easyPeriod;
static LONGLONG easyDue;
static unsigned fallbackArms;
static BOOLEAN bindingLower, raceVariant, nameVariant;

static BOOLEAN NTAPI easySetTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    easyTimer = timer;
    easyDpc = dpc;
    easyPeriod = period;
    easyDue = due.QuadPart;
    return FALSE;
}

static BOOLEAN NTAPI easyFallbackTimerEx(PKTIMER timer, LARGE_INTEGER due, LONG period, PKDPC dpc)
{
    ++fallbackArms;
    return easySetTimerEx(timer, due, period, dpc);
}

typedef VOID (WK6_API *LEGACY_ACQUIRE)(PVOID, BOOLEAN, PVOID);
typedef VOID (WK6_API *LEGACY_RELEASE)(PVOID, PVOID);
static LEGACY_ACQUIRE dprAcquire;
static LEGACY_RELEASE dprRelease;
static unsigned legacyWriterState;

static void legacyWriter(void *lock)
{
    ULONG_PTR state[4];
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    legacyWriterState = 1;
    dprAcquire(lock, TRUE, state);
    CHECK(kern_irql() == DISPATCH_LEVEL);
    legacyWriterState = 2;
    dprRelease(lock, state);
    CHECK(kern_irql() == DISPATCH_LEVEL);
    KeLowerIrql(old);
}

static void legacyLockChecks(void)
{
    typedef VOID (WK6_API *INITIALIZE)(PVOID);
    INITIALIZE initialize = (INITIALIZE)Wk6Lookup("NdisInitializeReadWriteLock");
    LEGACY_ACQUIRE acquire = (LEGACY_ACQUIRE)Wk6Lookup("NdisAcquireReadWriteLock");
    LEGACY_RELEASE releaseLock = (LEGACY_RELEASE)Wk6Lookup("NdisReleaseReadWriteLock");
    ULONG_PTR lock[256], ordinary[4], dpr[4];
    int writer;
    dprAcquire = (LEGACY_ACQUIRE)Wk6Lookup("NdisDprAcquireReadWriteLock");
    dprRelease = (LEGACY_RELEASE)Wk6Lookup("NdisDprReleaseReadWriteLock");
    CHECK(initialize && acquire && releaseLock && dprAcquire && dprRelease);
    initialize(lock);
    acquire(lock, FALSE, ordinary);
    CHECK(kern_irql() == DISPATCH_LEVEL);
    dprAcquire(lock, FALSE, dpr);
    writer = kern_spawn(legacyWriter, lock, "legacy writer");
    while (!legacyWriterState) kern_point();
    dprRelease(lock, dpr);
    CHECK(kern_irql() == DISPATCH_LEVEL && legacyWriterState == 1);
    releaseLock(lock, ordinary);
    CHECK(kern_irql() == PASSIVE_LEVEL);
    while (!kern_done(writer)) kern_sleep(1);
    CHECK(legacyWriterState == 2);
    dprAcquire(lock, TRUE, dpr);
    CHECK(kern_irql() == DISPATCH_LEVEL);
    dprRelease(lock, dpr);
    CHECK(kern_irql() == PASSIVE_LEVEL);
}

static PVOID easySystemLookup(const char *name)
{
    if (strcmp(name, "KeSetTimerEx")) return NULL;
    return bindingLower ? (PVOID)easySetTimerEx : (PVOID)easyFallbackTimerEx;
}

static void easyProcessorChecks(void)
{
    typedef ULONG (WK6_API *CURRENT)(void);
    typedef VOID (WK6_API *PERIODIC)(PVOID, UINT);
    CURRENT current = (CURRENT)Wk6Lookup("NdisCurrentGroupAndProcessor");
    PERIODIC periodic = (PERIODIC)Wk6Lookup("NdisSetPeriodicTimer");
    KAFFINITY mask = 0;
    ULONG number = 0;
    WKN_NDIS_TIMER timer;
    WKN6_U32 rss[16];
    UCHAR info[sizeof(PVOID) == 8 ? 1072 : 552], bytes[64];
    SIZE_T size = sizeof(rss);
    CHECK(current == (CURRENT)NdisCurrentGroupAndProcessor && periodic);
    CHECK(NdisActiveGroupCount() == 1 && NdisMaxGroupCount() == 1);
    CHECK(NdisGroupMaxProcessorCount(0) == 2 && NdisGroupActiveProcessorCount(0) == 2);
    CHECK(!NdisGroupActiveProcessorCount(1) && NdisGroupActiveProcessorMask(0) == 3);
    CHECK(NdisSystemActiveProcessorCount(&mask) == 2 && mask == 3);
    kern_set_cpu(1);
    CHECK(NdisCurrentProcessorIndex() == 1 && current() == WK6_PROCESSOR_NUMBER(0, 1));
    kern_set_cpu(0);
    CHECK(NdisCurrentProcessorIndex() == 0 && current() == 0);
    CHECK(NdisProcessorNumberToIndex(WK6_PROCESSOR_NUMBER(0, 1)) == 1);
    CHECK(NdisProcessorNumberToIndex(WK6_PROCESSOR_NUMBER(0, 2)) == 0xffffffffUL);
    CHECK(NdisProcessorIndexToNumber(1, &number) == 0 && number == WK6_PROCESSOR_NUMBER(0, 1));
    CHECK(NdisProcessorIndexToNumber(2, &number) == (NTSTATUS)WKN6_STATUS_INVALID_PARAMETER);
    memset(info, 0, sizeof(info));
    memset(bytes, 0xcc, sizeof(bytes));
    *(UCHAR **)(void *)(info + (sizeof(PVOID) == 8 ? 40 : 36)) = bytes;
    CHECK(NdisGetProcessorInformation(info) == WKN6_STATUS_SUCCESS);
    CHECK(((WKN6_U32 *)(void *)info)[8] == 2 && bytes[0] == 0 && bytes[1] == 1 && bytes[2] == 0xcc);
    CHECK(((WKN6_U32 *)(void *)(info + (sizeof(PVOID) == 8 ? 48 : 40)))[4] == 1);
    CHECK(NdisGetRssProcessorInformation(NULL, rss, &size) == WKN6_STATUS_SUCCESS && size == 48);
    CHECK(rss[3] == 2 && rss[6] == 2 && rss[8] == 0 && rss[10] == WK6_PROCESSOR_NUMBER(0, 1));
    memset(&timer, 0, sizeof(timer));
    periodic(&timer, 30);
    CHECK(easyTimer == (PKTIMER)(void *)&timer.Timer && easyDpc == (PKDPC)(void *)&timer.Dpc);
    CHECK(easyPeriod == 30 && easyDue == -300000);
    CHECK(fallbackArms == (variantNoServices ? 1u : 0u));
}

static void run(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    PDEVICE_OBJECT pdo;
    long pool;
    unsigned derefs;
    (void)unused;
    if (variantNoProcessor) {
        /* Affinity without KeGetCurrentProcessorNumber: the topology is read
         * on one processor, and an affinity never set is never reverted. */
        SIZE_T size = 0;
        kern_routines_absent(KR_PROCESSOR);
        CHECK(Wk6BindLowerNames(hostLookup));
        CHECK(NdisGetProcessorInformationEx(NULL, NULL, &size) == WKN6_STATUS_BUFFER_TOO_SHORT && size);
#ifdef WK6_HW_ROUTE_C
        /* Route C reads the number inline, as the 2000 and XP DDKs do, so
         * the thread still moves to each processor. */
        CHECK(kern_affinity_sets() && kern_affinity_reverts() == 1);
#else
        CHECK(!kern_affinity_sets() && !kern_affinity_reverts());
#endif
        return;
    }
    if (variantNoServices) kern_routines_absent(KR_TARGET | KR_AFFINITY);
    kern_system_lookup(easySystemLookup);
    kern_host_key("\\Registry\\Machine\\PciTest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\PciTest");
    bindingLower = TRUE;
    CHECK(Wk5_DllInitialize(&path) == STATUS_SUCCESS);
    bindingLower = FALSE;
    CHECK(Wk6BindLowerNames(hostLookup));
    processorChecks();
    easyProcessorChecks();
    driverObject = kern_make_driver();
    CHECK(NdisMRegisterMiniportDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    WkNdisNodes();
    lockChecks();
    buildLists();

    /* A USB adapter: nothing of the PCI path. */
    pdo = startAdapter(MODE_USB, STATUS_SUCCESS);
    if (nameVariant) {
        legacyLockChecks();
        stopAdapter(pdo);
        NdisMDeregisterMiniportDriver(driverHandle);
        return;
    }
    msixChecks();
    stopAdapter(pdo);

    /* A PCI adapter: everything, the miniport cleaning up in its halt. */
    pool = kern_outstanding(KM_POOL);
    derefs = kern_bus_dereferences();
    pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    CHECK(initializes == 2 && kern_bus_references() == 1);
    if (raceVariant) {
        interruptRaces(pdo);
        NdisMDeregisterMiniportDriver(driverHandle);
        return;
    }
    interruptChecks();
    dmaChecks();
    dmaAdmissionChecks();
    rawChecks();
    irqlTraceChecks();
    asyncChecks();
    {
        INTERRUPT_CHARS c = interruptChars();
        SG_DESCRIPTION d = sgDescription();
        PVOID handle = NULL;
        kern_irq_expect(0x3b, 0x10, 1, TRUE, LevelSensitive);
        CHECK(NdisMRegisterInterruptEx(adapterHandle, &adapterContext, &c, &handle) == WKN6_STATUS_SUCCESS);
        interruptHandle = handle;
        CHECK(NdisMRegisterScatterGatherDma(adapterHandle, &d, &handle) == WKN6_STATUS_SUCCESS);
        dmaHandle = handle;
    }
    deregisterInHalt = syncInHalt = TRUE;
    stopAdapter(pdo);
    CHECK(halts == 2 && !kern_irq_connected() && kern_bus_dereferences() == derefs + 1);
    deregisterInHalt = syncInHalt = FALSE;

    /* The miniport leaves its interrupt, DMA and shared memory: the layer
     * deregisters after the halt and the host releases the rest. */
    kern_bus_interface(KB_PEND);
    pdo = startAdapter(MODE_PCI, STATUS_SUCCESS);
    CHECK(kern_irq_connected() && dmaHandle && sharedVa);
    {
        unsigned disconnects = kern_irq_disconnects(), first = kern_dma_count, i, frees = 0, puts = 0;
        unsigned isrBefore = isrCalls;
        /* The shared line fires after MiniportHaltEx has returned, before the
         * layer's disconnect: the miniport's ISR is not called. */
#ifdef WK6_HW_ROUTE_C
        unsigned leftLines = kern_logged_line(LEFT_SHARED_LINE);
#endif
        kern_irq_fire_on_disconnect();
        stopAdapter(pdo);
#ifdef WK6_HW_ROUTE_C
        /* Record 0118: route C frees what the miniport left itself. */
        CHECK(kern_logged_line(LEFT_SHARED_LINE) == leftLines + 1);
#endif
        CHECK(kern_irq_disconnects() == disconnects + 1 && isrCalls == isrBefore);
        for (i = first; i < kern_dma_count; ++i) {
            frees += kern_dma_events[i] == KD_FREE_COMMON;
            puts += kern_dma_events[i] == KD_PUT;
        }
#ifdef WK6_HW_ROUTE_C
        /* The buffer the miniport left, and the one dmaRegistration freed at
         * DISPATCH_LEVEL, released after the halt (record 0118). */
        CHECK(frees == 2 && puts == 2);
#else
        CHECK(frees == 1 && puts == 2);     /* the layer's DMA adapter and the host's common one */
#endif
    }
    kern_bus_interface(KB_ANSWER);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;
#ifdef WK6_HW_ROUTE_C
    sgTeardownChecks();
    sgSendTeardownChecks();
#endif

    rawHaltChecks();
    rawAbandonChecks();
    asyncHaltChecks();

    /* A failed initialize with both registered. */
    pdo = startAdapter(MODE_FAIL, STATUS_UNSUCCESSFUL);
    CHECK(!kern_irq_connected());
    stopAdapter(pdo);
    interruptHandle = dmaHandle = NULL;
    sharedVa = NULL;

    /* No bus-master attribute, and no bus interface. */
    kern_bus_interface(KB_REFUSE);
    pdo = startAdapter(MODE_NOBM, STATUS_SUCCESS);
    {
        UCHAR byte = 0x77;
        CHECK(!NdisMGetBusData(adapterHandle, PCI_WHICHSPACE_CONFIG, 0, &byte, 1) && byte == 0x77);
    }
    stopAdapter(pdo);
    kern_bus_interface(KB_ANSWER);
    CHECK(kern_outstanding(KM_POOL) == pool);
    CHECK(kern_bus_references() == kern_bus_dereferences());
    NdisMDeregisterMiniportDriver(driverHandle);
}

static int runVariant(const char *program, const char *seed, const char *variant)
{
    int status;
    pid_t child = fork();
    if (child == 0) {
        execlp(program, program, seed, variant, (char *)NULL);
        perror(program);
        _exit(1);
    }
    return child > 0 && waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int main(int argc, char **argv)
{
    const char *seed = argc > 1 ? argv[1] : "112";
    if (argc < 3) {
        int full = runVariant(argv[0], seed, "full");
        int bare = runVariant(argv[0], seed, "bare");
        int noProcessor = runVariant(argv[0], seed, "noprocessor");
        int races = runVariant(argv[0], seed, "races");
        int names = runVariant(argv[0], seed, "names");
        return !(full && bare && noProcessor && races && names);
    }
    raceVariant = !strcmp(argv[2], "races");
    nameVariant = !strcmp(argv[2], "names");
    variantNoServices = !strcmp(argv[2], "bare");
    variantNoProcessor = !strcmp(argv[2], "noprocessor");
    kern_start((unsigned)strtoul(seed, NULL, 10), nameVariant ? 30 : 0, 2);
    kern_spawn(run, NULL, "pci");
    kern_run();
    printf("wkn6pci_test: %s: %u checks passed\n", variantNoProcessor ? "no processor number" :
        variantNoServices ? "no target or affinity service" : raceVariant ? "rundown races" :
        nameVariant ? "legacy locks" : "full", checks);
    return 0;
}
