/* Test declarations for the native services used by the route C glue.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKN6SYS_HOST_H
#define WINWDM_QA_WKN6SYS_HOST_H

#include "../ndis/wkndis.h"

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING name);

#ifdef WKN6_TRACE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ndis/wkn6sys.h"

static char traceLog[131072];
static size_t traceLength;

void WkN6SysTrace(const char *text)
{
    size_t length = strlen(text);
    assert(length < sizeof(traceLog) - traceLength);
    memcpy(traceLog + traceLength, text, length + 1);
    traceLength += length;
}

void WkN6SysTraceValue(const char *label, ULONG value)
{
    char hex[9];
    snprintf(hex, sizeof(hex), "%08lx", value & 0xffffffffUL);
    WkN6SysTrace(label);
    WkN6SysTrace(hex);
}
#endif

typedef int32_t NDIS_STATUS, *PNDIS_STATUS;
typedef PVOID NDIS_HANDLE;
typedef enum { NdisInterfaceInternal } NDIS_INTERFACE_TYPE;
#ifndef WKN6_NDIS50
typedef enum {
    NdisDevicePnPEventSurpriseRemoved, NdisDevicePnPEventPowerProfileChanged
} NDIS_DEVICE_PNP_EVENT;
#endif
typedef KEVENT KMUTEX;
VOID KeInitializeMutex(KMUTEX *, ULONG);
LONG KeReleaseMutex(KMUTEX *, BOOLEAN);

typedef struct {
    WKN_PACKET_PRIVATE Private;
#ifndef WKN6_NDIS50
    PVOID CancelId;
#endif
    NDIS_STATUS Status;
    unsigned HeaderSize;
} NDIS_PACKET, *PNDIS_PACKET;
typedef MDL *PNDIS_BUFFER;
typedef enum {
    NdisParameterInteger, NdisParameterHexInteger, NdisParameterString, NdisParameterMultiString,
    NdisParameterBinary
} NDIS_PARAMETER_TYPE;
typedef struct { USHORT Length; PVOID Buffer; } BINARY_DATA;
typedef struct {
    NDIS_PARAMETER_TYPE ParameterType;
    union { ULONG IntegerData; UNICODE_STRING StringData; BINARY_DATA BinaryData; } ParameterData;
} NDIS_CONFIGURATION_PARAMETER, *PNDIS_CONFIGURATION_PARAMETER;

typedef BOOLEAN (*W_CHECK_FOR_HANG_HANDLER)(PVOID);
typedef ULONG (*W_INITIALIZE_HANDLER)(PULONG, unsigned *, unsigned *, unsigned, PVOID, PVOID);
typedef ULONG (*W_QUERY_INFORMATION_HANDLER)(PVOID, ULONG, PVOID, unsigned, unsigned *, unsigned *);
typedef W_QUERY_INFORMATION_HANDLER W_SET_INFORMATION_HANDLER;
typedef ULONG (*W_RESET_HANDLER)(PBOOLEAN, PVOID);
typedef VOID (*W_RETURN_PACKET_HANDLER)(PVOID, PNDIS_PACKET);
typedef VOID (*W_SEND_PACKETS_HANDLER)(PVOID, PNDIS_PACKET *, unsigned);
typedef VOID (*ADAPTER_SHUTDOWN_HANDLER)(PVOID);

typedef struct {
    UCHAR MajorNdisVersion, MinorNdisVersion;
#ifdef WKN6_NDIS50
    USHORT Filler;
    unsigned Reserved;
#endif
    W_CHECK_FOR_HANG_HANDLER CheckForHangHandler;
#ifdef WKN6_NDIS50
    PVOID DisableInterruptHandler, EnableInterruptHandler;
    VOID (*HaltHandler)(PVOID);
    PVOID HandleInterruptHandler;
    W_INITIALIZE_HANDLER InitializeHandler;
    PVOID ISRHandler;
    W_QUERY_INFORMATION_HANDLER QueryInformationHandler;
    PVOID ReconfigureHandler;
    W_RESET_HANDLER ResetHandler;
    PVOID SendHandler;
    W_SET_INFORMATION_HANDLER SetInformationHandler;
    PVOID TransferDataHandler;
    W_RETURN_PACKET_HANDLER ReturnPacketHandler;
    W_SEND_PACKETS_HANDLER SendPacketsHandler;
    PVOID AllocateCompleteHandler;
    PVOID CoCreateVcHandler, CoDeleteVcHandler, CoActivateVcHandler, CoDeactivateVcHandler,
        CoSendPacketsHandler, CoRequestHandler;
} NDIS50_MINIPORT_CHARACTERISTICS;
typedef NDIS50_MINIPORT_CHARACTERISTICS NDIS_MINIPORT_CHARACTERISTICS;
#else
    W_INITIALIZE_HANDLER InitializeHandler;
    VOID (*HaltHandler)(PVOID);
    W_QUERY_INFORMATION_HANDLER QueryInformationHandler;
    W_SET_INFORMATION_HANDLER SetInformationHandler;
    W_RESET_HANDLER ResetHandler;
    W_RETURN_PACKET_HANDLER ReturnPacketHandler;
    W_SEND_PACKETS_HANDLER SendPacketsHandler;
    VOID (*CancelSendPacketsHandler)(PVOID, PVOID);
    VOID (*PnPEventNotifyHandler)(PVOID, NDIS_DEVICE_PNP_EVENT, PVOID, ULONG);
    ADAPTER_SHUTDOWN_HANDLER AdapterShutdownHandler;
} NDIS_MINIPORT_CHARACTERISTICS;
#endif

#define NDIS_STATUS_SUCCESS 0
#define NDIS_ATTRIBUTE_DESERIALIZE 0x20
#define NDIS_SET_PACKET_STATUS(packet, status) ((packet)->Status = (status))
#define NDIS_SET_PACKET_HEADER_SIZE(packet, size) ((packet)->HeaderSize = (size))
#ifndef WKN6_ROUTE_9X
NDIS_STATUS NdisMQueryAdapterInstanceName(PUNICODE_STRING, PVOID);
#endif
NDIS_STATUS NdisMRemoveMiniport(PVOID);
#ifndef WKN6_NDIS50
#define NdisGetPacketCancelId(packet) ((packet)->CancelId)
ULONG NdisGetVersion(void);
VOID NdisAllocatePacketPoolEx(PNDIS_STATUS, PVOID *, unsigned, unsigned, unsigned);
#else
VOID NdisAllocatePacketPool(PNDIS_STATUS, PVOID *, unsigned, unsigned);
#endif
#define NdisChainBufferAtBack(packet, mdl) ((packet)->Private.Head = (mdl))

VOID NdisMInitializeWrapper(PVOID *, PVOID, PVOID, PVOID);
NDIS_STATUS NdisMRegisterMiniport(PVOID, NDIS_MINIPORT_CHARACTERISTICS *, unsigned);
VOID NdisTerminateWrapper(PVOID, PVOID);
VOID NdisMSetAttributesEx(PVOID, PVOID, unsigned, ULONG, NDIS_INTERFACE_TYPE);
VOID NdisMGetDeviceProperty(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PDEVICE_OBJECT *,
    PCM_RESOURCE_LIST *, PCM_RESOURCE_LIST *);
VOID NdisMRegisterAdapterShutdownHandler(PVOID, PVOID, ADAPTER_SHUTDOWN_HANDLER);
VOID NdisMDeregisterAdapterShutdownHandler(PVOID);
VOID NdisMIndicateStatus(PVOID, NDIS_STATUS, PVOID, unsigned);
VOID NdisMIndicateStatusComplete(PVOID);
VOID NdisMQueryInformationComplete(PVOID, NDIS_STATUS);
VOID NdisMSetInformationComplete(PVOID, NDIS_STATUS);
VOID NdisMResetComplete(PVOID, NDIS_STATUS, BOOLEAN);
VOID NdisMIndicateReceivePacket(PVOID, PNDIS_PACKET *, unsigned);
VOID NdisMSendComplete(PVOID, PNDIS_PACKET, NDIS_STATUS);
VOID NdisFreePacketPool(PVOID);
VOID NdisAllocatePacket(PNDIS_STATUS, PNDIS_PACKET *, PVOID);
VOID NdisFreePacket(PNDIS_PACKET);
VOID NdisUnchainBufferAtFront(PNDIS_PACKET, PNDIS_BUFFER *);
VOID NdisOpenConfiguration(PNDIS_STATUS, PVOID *, PVOID);
VOID NdisOpenProtocolConfiguration(PNDIS_STATUS, PVOID *, PUNICODE_STRING);
VOID NdisCloseConfiguration(PVOID);
VOID NdisReadConfiguration(PNDIS_STATUS, PNDIS_CONFIGURATION_PARAMETER *, PVOID,
    PUNICODE_STRING, NDIS_PARAMETER_TYPE);
VOID NdisWriteConfiguration(PNDIS_STATUS, PVOID, PUNICODE_STRING, PNDIS_CONFIGURATION_PARAMETER);
VOID NdisOpenConfigurationKeyByName(PNDIS_STATUS, PVOID, PUNICODE_STRING, PVOID *);
VOID NdisOpenConfigurationKeyByIndex(PNDIS_STATUS, PVOID, ULONG, PUNICODE_STRING, PVOID *);
VOID NdisReadNetworkAddress(PNDIS_STATUS, PVOID *, unsigned *, PVOID);
NDIS_STATUS NdisMRegisterDevice(PVOID, PUNICODE_STRING, PUNICODE_STRING,
    PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *);
NDIS_STATUS NdisMDeregisterDevice(PVOID);

#define OBJ_KERNEL_HANDLE 0x200
#define KEY_QUERY_VALUE 1
#define KEY_SET_VALUE 2
NTSTATUS ObReferenceObjectByHandle(HANDLE, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PVOID *, PVOID);
NTSTATUS ObOpenObjectByPointer(PVOID, ULONG, PVOID, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PHANDLE);
#define KEY_ENUMERATE_SUB_KEYS 8
#define NormalPagePriority 16
static PVOID testGetSystemAddressForMdl(PMDL mdl);
#define MmGetSystemAddressForMdlSafe(mdl, priority) testGetSystemAddressForMdl(mdl)
VOID IoBuildPartialMdl(PMDL, PMDL, PVOID, ULONG);
PDEVICE_OBJECT IoGetAttachedDeviceReference(PDEVICE_OBJECT);
ULONGLONG KeQueryInterruptTime(void);

typedef struct SYS_TEST_WORK *PIO_WORKITEM;
typedef VOID (*PIO_WORKITEM_ROUTINE)(PDEVICE_OBJECT, PVOID);
PIO_WORKITEM IoAllocateWorkItem(PDEVICE_OBJECT);
VOID IoQueueWorkItem(PIO_WORKITEM, PIO_WORKITEM_ROUTINE, int, PVOID);
VOID IoFreeWorkItem(PIO_WORKITEM);

/* NDIS 5.0 and 5.1 DDK ndis.h: timer storage (records 0118 and 0119). */
typedef struct _NDIS_TIMER { KTIMER Timer; KDPC Dpc; } NDIS_TIMER, *PNDIS_TIMER;
typedef VOID (*PNDIS_TIMER_FUNCTION)(PVOID, PVOID, PVOID, PVOID);
typedef struct _NDIS_MINIPORT_BLOCK *PNDIS_MINIPORT_BLOCK;
typedef struct _NDIS_MINIPORT_TIMER {
    KTIMER Timer;
    KDPC Dpc;
    PNDIS_TIMER_FUNCTION MiniportTimerFunction;
    PVOID MiniportTimerContext;
    PNDIS_MINIPORT_BLOCK Miniport;
    struct _NDIS_MINIPORT_TIMER *NextDeferredTimer;
} NDIS_MINIPORT_TIMER, *PNDIS_MINIPORT_TIMER;
BOOLEAN KeSetTimerEx(PKTIMER, LARGE_INTEGER, LONG, PKDPC);

PVOID IoAllocateErrorLogEntry(PVOID, UCHAR);
VOID IoWriteErrorLogEntry(PVOID);

#ifdef WKN6_ROUTE_9X
/* NDIS.VXD's buffer calls (design record 0119, section 4.9). */
typedef unsigned int UINT, *PUINT;
typedef PVOID *PNDIS_HANDLE;
VOID NdisQueryBuffer(PNDIS_BUFFER, PVOID *, PUINT);
VOID NdisAllocateBufferPool(PNDIS_STATUS, PNDIS_HANDLE, UINT);
VOID NdisFreeBufferPool(NDIS_HANDLE);
VOID NdisAllocateBuffer(PNDIS_STATUS, PNDIS_BUFFER *, NDIS_HANDLE, PVOID, UINT);
VOID NdisFreeBuffer(PNDIS_BUFFER);
#define NdisGetNextBuffer(buffer, next) (*(next) = (buffer)->Next)
/* The route's own string and stall forms (section 4.3) over these. */
typedef UNICODE_STRING NDIS_STRING, *PNDIS_STRING;
NDIS_STATUS NdisAllocateMemoryWithTag(PVOID *, UINT, ULONG);
VOID NdisFreeMemory(PVOID, UINT, UINT);
/* NDIS.VXD's own timer, which the event-time queue runs on (section 4.12). */
VOID NdisInitializeTimer(PNDIS_TIMER, PNDIS_TIMER_FUNCTION, PVOID);
VOID NdisSetTimer(PNDIS_TIMER, UINT);
VOID NdisCancelTimer(PNDIS_TIMER, PBOOLEAN);
#endif

#endif
