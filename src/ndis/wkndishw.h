/* PCI resources and hardware entry points (design record 0069).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKNDISHW_H
#define WKNDISHW_H

#include "wkndis.h"

/* The Windows 2000 DDK aliases AddUlong to ExfInterlockedAddUlong;
 * import the original NT 3.1 to 4.0 export (portcls_x86.h does likewise).
 * Its ndis.h maps both NDIS additions to these executive routines. */
#ifdef ExInterlockedAddUlong
#undef ExInterlockedAddUlong
NTKERNELAPI ULONG NTAPI ExInterlockedAddUlong(PULONG value, ULONG increment, PKSPIN_LOCK lock);
#endif

#ifndef NDISAPI
#define NDISAPI __stdcall
#endif

#ifdef WKN_PCI_TRACE
BOOLEAN WkNdisPciTrace(WKN_ADAPTER *);
void WkNdisPciRecord(const char *format, ...);
void WkNdisPciDump(WKN_ADAPTER *);
void WkNdisPciDumpHardware(WKN_ADAPTER *);
ULONG WkNdisPciFormat(char *out, ULONG size, const char *format, const ULONG_PTR *value, ULONG count);
/* The trace keeps its lines in a ring, the last 256, so that the build runs at the speed of the default
 * one; the ring is printed when the miniport's hang check answers TRUE. LOGR also prints at once. PRINT
 * only prints: for a line with more arguments than a ring record keeps (WKN_PCI_ARGS). */
#define WKN_PCI_LOG(a, args) do { if (WkNdisPciTrace(a)) WkNdisPciRecord args; } while (0)
#define WKN_PCI_LOGR(a, args) do { if (WkNdisPciTrace(a)) WkNdisPciRecord args; DbgPrint args; } while (0)
#define WKN_PCI_PRINT(a, args) do { (void)(a); DbgPrint args; } while (0)
#define WKN_PCI_RESET_CAUSE(a, cause) ((a)->PciResetCause = (cause))
#define WKN_PCI_DUMP(a) do { WkNdisPciDump(a); WkNdisPciDumpHardware(a); } while (0)
#else
#define WKN_PCI_LOG(a, args) ((void)0)
#define WKN_PCI_LOGR(a, args) ((void)0)
#define WKN_PCI_PRINT(a, args) ((void)0)
#define WKN_PCI_RESET_CAUSE(a, cause) ((void)0)
#define WKN_PCI_DUMP(a) ((void)0)
#endif

typedef struct _WKN_HW_RESOURCE {
    struct _WKN_HW_RESOURCE *Next;
    const char *Name;
    void (*Release)(struct _WKN_HW_RESOURCE *);
} WKN_HW_RESOURCE;

void WkNdisTrackHardwareLocked(WKN_ADAPTER *, WKN_HW_RESOURCE *);
void WkNdisUntrackHardwareLocked(WKN_ADAPTER *, WKN_HW_RESOURCE *);
WKN_ADAPTER *WkNdisEnterHardware(PVOID handle);
WKN_ADAPTER *WkNdisEnterDma(PVOID handle);
void WkNdisHardwareAbsent(const char *, BOOLEAN *);
struct _WKN_DMA_CHANNEL *WkNdisFindDmaChannel(PVOID handle);
struct _WKN_DMA_CHANNEL *WkNdisTakeDmaChannelLocked(WKN_ADAPTER *, PVOID handle);
void WkNdisReleaseDmaAdapter(WKN_ADAPTER *);
void WkNdisStartDmaWork(WKN_ADAPTER *, BOOLEAN);
void WkNdisPostDmaWorkLocked(WKN_ADAPTER *, WKN_WORK *);
void WkNdisCompleteDmaWork(WKN_ADAPTER *, WKN_WORK *);
BOOLEAN WkNdisMapSend(WKN_ADAPTER *, WKN_SEND *);
void WkNdisUnmapSend(WKN_SEND *);

VOID NDISAPI NdisMAllocateSharedMemory(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
VOID NDISAPI NdisMFreeSharedMemory(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
WKN_STATUS NDISAPI NdisMAllocateSharedMemoryAsync(PVOID, ULONG, BOOLEAN, PVOID);
WKN_STATUS NDISAPI NdisMAllocateMapRegisters(PVOID, UINT, ULONG, ULONG, ULONG);
VOID NDISAPI NdisMFreeMapRegisters(PVOID);
WKN_STATUS NDISAPI NdisQueryMapRegisterCount(int, PUINT);
VOID NDISAPI NdisMStartBufferPhysicalMapping(PVOID, PMDL, ULONG, BOOLEAN, PVOID, PUINT);
VOID NDISAPI NdisMCompleteBufferPhysicalMapping(PVOID, PMDL, ULONG);
WKN_STATUS NDISAPI NdisMInitializeScatterGatherDma(PVOID, BOOLEAN, ULONG);
ULONG NDISAPI NdisMGetDmaAlignment(PVOID);
WKN_STATUS NDISAPI NdisMRegisterDmaChannel(PVOID *, PVOID, UINT, BOOLEAN, PVOID, ULONG);
VOID NDISAPI NdisMDeregisterDmaChannel(PVOID);
VOID NDISAPI NdisSetupDmaTransfer(WKN_STATUS *, PVOID, PMDL, ULONG, ULONG, BOOLEAN);
VOID NDISAPI NdisCompleteDmaTransfer(WKN_STATUS *, PVOID, PMDL, ULONG, ULONG, BOOLEAN);
ULONG NDISAPI NdisMReadDmaCounter(PVOID);
void WkNdisLeaveHardware(WKN_ADAPTER *adapter);
NTSTATUS WkNdisCaptureHardware(WKN_ADAPTER *adapter, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated);
void WkNdisReleaseHardware(WKN_ADAPTER *adapter);

/* Windows DDK ndis.h, the storage embedded in the vendor's adapter. */
typedef VOID (NDISAPI *WKN_ISR_HANDLER)(PBOOLEAN, PBOOLEAN, PVOID);
typedef VOID (NDISAPI *WKN_INTERRUPT_HANDLER)(PVOID);
typedef struct {
    PKINTERRUPT InterruptObject;
    KSPIN_LOCK DpcCountLock;
    PVOID MiniportIdField;
    WKN_ISR_HANDLER MiniportIsr;
    WKN_INTERRUPT_HANDLER MiniportDpc;
    KDPC InterruptDpc;
    WKN_MINIPORT_BLOCK *Miniport;
    UCHAR DpcCount;
    BOOLEAN Filler1;
    KEVENT DpcsCompletedEvent;
    BOOLEAN SharedInterrupt, IsrRequested;
} WKN_MINIPORT_INTERRUPT;

WKN_ADAPTER *WkNdisFindInterrupt(PVOID interrupt, ULONG *generation);
void WkNdisPostInterruptLocked(WKN_ADAPTER *adapter);
void WkNdisInterruptInitialized(WKN_ADAPTER *adapter);
void WkNdisRunInterrupt(WKN_ADAPTER *adapter);
void WkNdisCloseInterrupt(WKN_ADAPTER *adapter, PVOID interrupt, const ULONG *generation);
BOOLEAN WkNdisRetireLocked(WKN_ADAPTER *adapter, void (*move)(WKN_ADAPTER *));
void WkNdisInterruptHalted(WKN_ADAPTER *adapter);

WKN_STATUS NDISAPI NdisMRegisterInterrupt(PVOID, PVOID, UINT, UINT, BOOLEAN, BOOLEAN, ULONG);
VOID NDISAPI NdisMDeregisterInterrupt(PVOID);
BOOLEAN NDISAPI NdisMSynchronizeWithInterrupt(PVOID, PVOID, PVOID);

VOID NDISAPI NdisMQueryAdapterResources(WKN_STATUS *, PVOID, PVOID, PUINT);
WKN_STATUS NDISAPI NdisMPciAssignResources(PVOID, ULONG, PVOID *);
VOID NDISAPI NdisOverrideBusNumber(PVOID, PVOID, ULONG);
ULONG NDISAPI NdisReadPciSlotInformation(PVOID, ULONG, ULONG, PVOID, ULONG);
ULONG NDISAPI NdisWritePciSlotInformation(PVOID, ULONG, ULONG, PVOID, ULONG);
ULONG NDISAPI NdisImmediateReadPciSlotInformation(PVOID, ULONG, ULONG, PVOID, ULONG);
ULONG NDISAPI NdisImmediateWritePciSlotInformation(PVOID, ULONG, ULONG, PVOID, ULONG);
WKN_STATUS NDISAPI NdisMRegisterIoPortRange(PVOID *, PVOID, UINT, UINT);
VOID NDISAPI NdisMDeregisterIoPortRange(PVOID, UINT, UINT, PVOID);
WKN_STATUS NDISAPI NdisMMapIoSpace(PVOID *, PVOID, PHYSICAL_ADDRESS, UINT);
VOID NDISAPI NdisMUnmapIoSpace(PVOID, PVOID, UINT);
VOID NDISAPI NdisImmediateReadPortUchar(PVOID, ULONG, UCHAR *);
VOID NDISAPI NdisImmediateReadPortUshort(PVOID, ULONG, USHORT *);
VOID NDISAPI NdisImmediateReadPortUlong(PVOID, ULONG, ULONG *);
VOID NDISAPI NdisImmediateWritePortUchar(PVOID, ULONG, UCHAR);
VOID NDISAPI NdisImmediateWritePortUshort(PVOID, ULONG, USHORT);
VOID NDISAPI NdisImmediateWritePortUlong(PVOID, ULONG, ULONG);

#endif
