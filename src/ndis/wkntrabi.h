/* What the NT translators (design record 0030, section 3.7) take of the
 * system's NDIS 3.0: the names they import from NDIS.SYS, the miniport and
 * MAC characteristics they register, and the few structures they read.
 * Declared here, not taken from a DDK's ndis.h, so that no macro reaches a
 * structure of the system's NDIS whose layout on NT 3.1 to 4.0 no held
 * source gives (question 274); names used by each translator must be
 * exported on its target (NT 3.1 has no NDIS spin lock routines). Every
 * layout is a fact of the Windows 2000 DDK's ndis.h, read
 * for facts only (docs/references/README.md, "NDIS"), with the NT 3.1 MAC
 * characteristics as RLTKLAN 1.1 records them (record 0030, section 2).
 * For the i386 images only.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKNTRABI_H
#define WINWDM_WKNTRABI_H

#include "wkndisabi.h"

#define WKT_API __stdcall
typedef WKN_U32 WKT_STATUS;
typedef void *WKT_HANDLE;
typedef WKN_PTR WKT_BUFFER;              /* NDIS_BUFFER: the NT MDL, its Next first */

/* NDIS_CONFIGURATION_PARAMETER: its type and an integer or a string. */
typedef struct {
    int ParameterType;                   /* NdisParameterInteger 0, ...HexInteger 1, ...String 2 */
    union { WKN_U32 IntegerData; WKN_USTRING StringData; } ParameterData;
} WKT_CONFIG_PARAMETER;

/* NDIS_REQUEST: the MAC's reserved area, the type, and the query or set. */
typedef struct {
    WKN_U8 MacReserved[16];
    int RequestType;                     /* NdisRequestQueryInformation 0, ...SetInformation 1 */
    WKN_U32 Oid;
    WKN_PTR InformationBuffer;
    unsigned InformationBufferLength;
    unsigned BytesDone;                  /* BytesWritten or BytesRead */
    unsigned BytesNeeded;
} WKT_REQUEST;

#define WKT_REQUEST_QUERY 0
#define WKT_REQUEST_SET   1
#define WKT_REQUEST_QUERY_STATISTICS 2

/* NDIS_ADAPTER_INFORMATION as NdisRegisterAdapter reads it, room for one
 * port descriptor: DMA channel, master, 32-bit addresses, the activate
 * callback, adapter type (at 0Ch), map registers (10h), maximum mapping,
 * the number of port descriptors (18h) and the descriptors (1Ch). */
typedef struct {
    unsigned DmaChannel;
    WKN_U8 Master, Dma32BitAddresses, Pad[2];
    WKN_PTR ActivateCallback;
    int AdapterType;                     /* NdisInterfaceInternal 0 */
    WKN_U32 PhysicalMapRegistersNeeded;
    WKN_U32 MaximumPhysicalMapping;
    unsigned NumberOfPortDescriptors;
    WKN_U32 PortDescriptor[3];
} WKT_ADAPTER_INFORMATION;

/* NDIS 3.0 miniport characteristics: 3Ch bytes on x86 (ndispure.h). */
typedef struct {
    WKN_U8 MajorNdisVersion, MinorNdisVersion;
    WKN_U16 Filler;
    unsigned Reserved;
    WKN_PTR CheckForHangHandler, DisableInterruptHandler, EnableInterruptHandler, HaltHandler,
        HandleInterruptHandler, InitializeHandler, ISRHandler, QueryInformationHandler,
        ReconfigureHandler, ResetHandler, SendHandler, SetInformationHandler, TransferDataHandler;
} WKT_MINIPORT_CHARS;

/* NDIS 3.0 MAC characteristics: a reserved UINT at 4, ten handlers and the
 * name, 38h bytes on x86. */
typedef struct {
    WKN_U8 MajorNdisVersion, MinorNdisVersion;
    WKN_U16 Filler;
    unsigned Reserved;
    WKN_PTR OpenAdapterHandler, CloseAdapterHandler, SendHandler, TransferDataHandler, ResetHandler,
        RequestHandler, QueryGlobalStatisticsHandler, UnloadMacHandler, AddAdapterHandler, RemoveAdapterHandler;
    WKN_USTRING Name;
} WKT_MAC_CHARS;

/* The part of the system's NDIS_MINIPORT_BLOCK a miniport's receive
 * indication reads: the Ethernet filter at D8h, as NdisMEthIndicateReceive
 * passes it to EthFilterDprIndicateReceive on x86 (record 0030, section
 * 3.4; RLTKLAN 1.1 reads the same offset on NT 3.50 to 4.0). */
#define WKT_BLOCK_ETHDB 0xD8U

/* The filter library's actions and the timers' functions are called by
 * NDIS.SYS as stdcall routines, the DDK's build default. */

/* NDIS.SYS: the names both translators import. */
WKN_U32 WKT_API NdisAllocateMemory(WKN_PTR *address, unsigned length, unsigned flags, WKN_U32 highestLow, long highestHigh);
void WKT_API NdisFreeMemory(WKN_PTR address, unsigned length, unsigned flags);
void WKT_API NdisAllocateSpinLock(WKN_SPIN_LOCK *lock);
void WKT_API NdisFreeSpinLock(WKN_SPIN_LOCK *lock);
void WKT_API NdisAcquireSpinLock(WKN_SPIN_LOCK *lock);
void WKT_API NdisReleaseSpinLock(WKN_SPIN_LOCK *lock);
void WKT_API NdisInitializeWrapper(WKT_HANDLE *wrapper, WKN_PTR system1, WKN_PTR system2, WKN_PTR system3);
void WKT_API NdisTerminateWrapper(WKT_HANDLE wrapper, WKN_PTR system);
void WKT_API NdisOpenConfiguration(WKT_STATUS *status, WKT_HANDLE *handle, WKT_HANDLE wrapperContext);
void WKT_API NdisCloseConfiguration(WKT_HANDLE handle);
void WKT_API NdisReadConfiguration(WKT_STATUS *status, WKT_CONFIG_PARAMETER **parameter, WKT_HANDLE handle,
    WKN_USTRING *keyword, int type);
void WKT_API NdisQueryBuffer(WKT_BUFFER buffer, WKN_PTR *address, unsigned *length);
void WKT_API NdisSetTimer(WKN_NDIS_TIMER *timer, unsigned ms);

/* The NDIS 3.0 miniport's (WKNDIS3.SYS). */
WKT_STATUS WKT_API NdisMRegisterMiniport(WKT_HANDLE wrapper, WKT_MINIPORT_CHARS *chars, unsigned length);
void WKT_API NdisMSetAttributes(WKT_HANDLE handle, WKT_HANDLE context, WKN_U8 busMaster, int adapterType);
void WKT_API NdisMInitializeTimer(WKN_MINIPORT_TIMER *timer, WKT_HANDLE handle, WKN_PTR function, WKN_PTR context);
void WKT_API NdisMCancelTimer(WKN_MINIPORT_TIMER *timer, WKN_U8 *cancelled);
void WKT_API NdisMIndicateStatus(WKT_HANDLE handle, WKT_STATUS status, WKN_PTR buffer, unsigned length);
void WKT_API NdisMIndicateStatusComplete(WKT_HANDLE handle);
void WKT_API NdisMSendResourcesAvailable(WKT_HANDLE handle);
void WKT_API NdisMQueryInformationComplete(WKT_HANDLE handle, WKT_STATUS status);
void WKT_API NdisMSetInformationComplete(WKT_HANDLE handle, WKT_STATUS status);
void WKT_API NdisMResetComplete(WKT_HANDLE handle, WKT_STATUS status, WKN_U8 addressingReset);
void WKT_API EthFilterDprIndicateReceive(WKN_PTR filter, WKT_HANDLE receiveContext, char *address, WKN_PTR header,
    unsigned headerSize, WKN_PTR lookahead, unsigned lookaheadSize, unsigned packetSize);
void WKT_API EthFilterDprIndicateReceiveComplete(WKN_PTR filter);

/* The NDIS 3.0 MAC's (WKNDIS31.SYS). */
void WKT_API NdisRegisterMac(WKT_STATUS *status, WKT_HANDLE *macHandle, WKT_HANDLE wrapper, WKT_HANDLE macContext,
    WKT_MAC_CHARS *chars, unsigned length);
WKT_STATUS WKT_API NdisRegisterAdapter(WKT_HANDLE *adapterHandle, WKT_HANDLE macHandle, WKT_HANDLE adapterContext,
    WKT_HANDLE configuration, WKN_USTRING *name, WKN_PTR information);
WKT_STATUS WKT_API NdisDeregisterAdapter(WKT_HANDLE adapterHandle);
void WKT_API NdisCompleteCloseAdapter(WKT_HANDLE bindingContext, WKT_STATUS status);
void WKT_API NdisInitializeTimer(WKN_NDIS_TIMER *timer, WKN_PTR function, WKN_PTR context);

typedef WKT_STATUS (WKT_API *WKT_ADDRESS_CHANGE)(unsigned oldCount, char (*oldAddresses)[6], unsigned newCount,
    char (*newAddresses)[6], WKT_HANDLE binding, WKT_REQUEST *request, WKN_U8 set);
typedef WKT_STATUS (WKT_API *WKT_FILTER_CHANGE)(unsigned oldFilters, unsigned newFilters, WKT_HANDLE binding,
    WKT_REQUEST *request, WKN_U8 set);
typedef void (WKT_API *WKT_DEFERRED_CLOSE)(WKT_HANDLE binding);

WKN_U8 WKT_API EthCreateFilter(unsigned maximumMulticast, WKT_ADDRESS_CHANGE addressChange, WKT_FILTER_CHANGE filterChange,
    WKT_DEFERRED_CLOSE closeAction, WKN_U8 *adapterAddress, WKN_SPIN_LOCK *lock, WKN_PTR *filter);
void WKT_API EthDeleteFilter(WKN_PTR filter);
WKN_U8 WKT_API EthNoteFilterOpenAdapter(WKN_PTR filter, WKT_HANDLE binding, WKT_HANDLE bindingContext, WKT_HANDLE *filterHandle);
WKT_STATUS WKT_API EthDeleteFilterOpenAdapter(WKN_PTR filter, WKT_HANDLE filterHandle, WKT_REQUEST *request);
WKT_STATUS WKT_API EthChangeFilterAddresses(WKN_PTR filter, WKT_HANDLE filterHandle, WKT_REQUEST *request, unsigned count,
    char (*addresses)[6], WKN_U8 set);
WKT_STATUS WKT_API EthFilterAdjust(WKN_PTR filter, WKT_HANDLE filterHandle, WKT_REQUEST *request, unsigned filters, WKN_U8 set);
void WKT_API EthFilterIndicateReceive(WKN_PTR filter, WKT_HANDLE receiveContext, char *address, WKN_PTR header,
    unsigned headerSize, WKN_PTR lookahead, unsigned lookaheadSize, unsigned packetSize);
void WKT_API EthFilterIndicateReceiveComplete(WKN_PTR filter);

#endif
