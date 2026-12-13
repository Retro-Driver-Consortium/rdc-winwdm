/* Stand-in of the Windows 2000 DDK's ndis.h for the host test of WKNWPAP.SYS
 * (src/ndis/wknwpap.c, design record 0036, section 3.3): just what that file
 * uses of NDIS 5.0, over the test kernel of qa/wkndis_kern.c. The names and
 * the status values are the Windows 2000 DDK's (docs/references/README.md,
 * "NDIS"); the sizes are the build host's, as qa/wkndis_host/ntddk.h gives
 * them. NdisSend and NdisRequest are functions here, not the DDK's macros
 * over the open block: the model in qa/wknwpap_test.c implements them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKNWPAP_NDIS_H
#define WINWDM_QA_WKNWPAP_NDIS_H
#include "../wkndis_host/ntddk.h"

typedef unsigned int UINT, *PUINT;
typedef ULONG NDIS_STATUS, *PNDIS_STATUS;
typedef ULONG NDIS_OID;
typedef PVOID NDIS_HANDLE;
typedef NDIS_HANDLE *PNDIS_HANDLE;

#define NDIS_STATUS_SUCCESS         ((NDIS_STATUS)0x00000000)
#define NDIS_STATUS_PENDING         ((NDIS_STATUS)0x00000103)
#define NDIS_STATUS_FAILURE         ((NDIS_STATUS)0xC0000001)
#define NDIS_STATUS_RESOURCES       ((NDIS_STATUS)0xC000009A)
#define NDIS_STATUS_NOT_SUPPORTED   ((NDIS_STATUS)0xC00000BB)
#define NDIS_STATUS_NOT_ACCEPTED    ((NDIS_STATUS)0x00010003)
#define NDIS_STATUS_ADAPTER_REMOVED ((NDIS_STATUS)0xC0010018)
#define NDIS_STATUS_REQUEST_ABORTED ((NDIS_STATUS)0xC001000CL)
#define NDIS_STATUS_RESET_START     ((NDIS_STATUS)0x40010004)
#define NDIS_STATUS_RESET_END       ((NDIS_STATUS)0x40010005)
#define NDIS_STATUS_MEDIA_CONNECT   ((NDIS_STATUS)0x4001000B)

#define NDIS_FLAGS_DONT_LOOPBACK 0x80

typedef enum _NDIS_MEDIUM { NdisMedium802_3 } NDIS_MEDIUM, *PNDIS_MEDIUM;

typedef UNICODE_STRING NDIS_STRING, *PNDIS_STRING;

typedef struct _NET_PNP_EVENT {
    NDIS_STATUS NetEvent;
    PVOID Buffer;
    UINT BufferLength;
} NET_PNP_EVENT, *PNET_PNP_EVENT;

typedef enum _NDIS_REQUEST_TYPE {
    NdisRequestQueryInformation,
    NdisRequestSetInformation
} NDIS_REQUEST_TYPE;

typedef struct _NDIS_REQUEST {
    UCHAR MacReserved[4 * sizeof(PVOID)];
    NDIS_REQUEST_TYPE RequestType;
    union {
        struct {
            NDIS_OID Oid;
            PVOID InformationBuffer;
            UINT InformationBufferLength;
            UINT BytesWritten;
            UINT BytesNeeded;
        } QUERY_INFORMATION;
        struct {
            NDIS_OID Oid;
            PVOID InformationBuffer;
            UINT InformationBufferLength;
            UINT BytesRead;
            UINT BytesNeeded;
        } SET_INFORMATION;
    } DATA;
} NDIS_REQUEST, *PNDIS_REQUEST;

/* NDIS_BUFFER is an MDL, as the DDK has it. */
typedef MDL NDIS_BUFFER, *PNDIS_BUFFER;

typedef struct _NDIS_PACKET {
    struct {
        UINT Flags;
        PNDIS_BUFFER Head, Tail;
        UINT Count, TotalLength;
    } Private;
    PVOID ProtocolReserved[4];           /* the protocol requests four native pointers */
} NDIS_PACKET, *PNDIS_PACKET;

typedef VOID (*OPEN_ADAPTER_COMPLETE_HANDLER)(NDIS_HANDLE, NDIS_STATUS, NDIS_STATUS);
typedef VOID (*CLOSE_ADAPTER_COMPLETE_HANDLER)(NDIS_HANDLE, NDIS_STATUS);
typedef VOID (*SEND_COMPLETE_HANDLER)(NDIS_HANDLE, PNDIS_PACKET, NDIS_STATUS);
typedef VOID (*TRANSFER_DATA_COMPLETE_HANDLER)(NDIS_HANDLE, PNDIS_PACKET, NDIS_STATUS, UINT);
typedef VOID (*RESET_COMPLETE_HANDLER)(NDIS_HANDLE, NDIS_STATUS);
typedef VOID (*REQUEST_COMPLETE_HANDLER)(NDIS_HANDLE, PNDIS_REQUEST, NDIS_STATUS);
typedef NDIS_STATUS (*RECEIVE_HANDLER)(NDIS_HANDLE, NDIS_HANDLE, PVOID, UINT, PVOID, UINT, UINT);
typedef VOID (*RECEIVE_COMPLETE_HANDLER)(NDIS_HANDLE);
typedef VOID (*STATUS_HANDLER)(NDIS_HANDLE, NDIS_STATUS, PVOID, UINT);
typedef VOID (*STATUS_COMPLETE_HANDLER)(NDIS_HANDLE);
typedef VOID (*BIND_HANDLER)(PNDIS_STATUS, NDIS_HANDLE, PNDIS_STRING, PVOID, PVOID);
typedef VOID (*UNBIND_HANDLER)(PNDIS_STATUS, NDIS_HANDLE, NDIS_HANDLE);
typedef NDIS_STATUS (*PNP_EVENT_HANDLER)(NDIS_HANDLE, PNET_PNP_EVENT);

typedef struct _NDIS_PROTOCOL_CHARACTERISTICS {
    UCHAR MajorNdisVersion;
    UCHAR MinorNdisVersion;
    USHORT Filler;
    UINT Reserved;
    OPEN_ADAPTER_COMPLETE_HANDLER OpenAdapterCompleteHandler;
    CLOSE_ADAPTER_COMPLETE_HANDLER CloseAdapterCompleteHandler;
    SEND_COMPLETE_HANDLER SendCompleteHandler;
    TRANSFER_DATA_COMPLETE_HANDLER TransferDataCompleteHandler;
    RESET_COMPLETE_HANDLER ResetCompleteHandler;
    REQUEST_COMPLETE_HANDLER RequestCompleteHandler;
    RECEIVE_HANDLER ReceiveHandler;
    RECEIVE_COMPLETE_HANDLER ReceiveCompleteHandler;
    STATUS_HANDLER StatusHandler;
    STATUS_COMPLETE_HANDLER StatusCompleteHandler;
    BIND_HANDLER BindAdapterHandler;
    UNBIND_HANDLER UnbindAdapterHandler;
    PNP_EVENT_HANDLER PnPEventHandler;
    NDIS_STRING Name;
} NDIS_PROTOCOL_CHARACTERISTICS, *PNDIS_PROTOCOL_CHARACTERISTICS;

VOID NdisRegisterProtocol(PNDIS_STATUS Status, PNDIS_HANDLE NdisProtocolHandle,
    PNDIS_PROTOCOL_CHARACTERISTICS ProtocolCharacteristics, UINT CharacteristicsLength);
VOID NdisOpenAdapter(PNDIS_STATUS Status, PNDIS_STATUS OpenErrorStatus, PNDIS_HANDLE NdisBindingHandle,
    PUINT SelectedMediumIndex, PNDIS_MEDIUM MediumArray, UINT MediumArraySize, NDIS_HANDLE NdisProtocolHandle,
    NDIS_HANDLE ProtocolBindingContext, PNDIS_STRING AdapterName, UINT OpenOptions, PVOID AddressingInformation);
VOID NdisCloseAdapter(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle);
VOID NdisRequest(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle, PNDIS_REQUEST NdisRequest);
VOID NdisSend(PNDIS_STATUS Status, NDIS_HANDLE NdisBindingHandle, PNDIS_PACKET Packet);
VOID NdisAllocatePacketPool(PNDIS_STATUS Status, PNDIS_HANDLE PoolHandle, UINT NumberOfDescriptors,
    UINT ProtocolReservedLength);
VOID NdisAllocatePacket(PNDIS_STATUS Status, PNDIS_PACKET *Packet, NDIS_HANDLE PoolHandle);
VOID NdisFreePacket(PNDIS_PACKET Packet);
VOID NdisAllocateBufferPool(PNDIS_STATUS Status, PNDIS_HANDLE PoolHandle, UINT NumberOfDescriptors);
VOID NdisAllocateBuffer(PNDIS_STATUS Status, PNDIS_BUFFER *Buffer, NDIS_HANDLE PoolHandle, PVOID VirtualAddress,
    UINT Length);
VOID NdisFreeBuffer(PNDIS_BUFFER Buffer);
VOID NdisFreeBufferPool(NDIS_HANDLE PoolHandle);
VOID NdisFreePacketPool(NDIS_HANDLE PoolHandle);
VOID NdisChainBufferAtFront(PNDIS_PACKET Packet, PNDIS_BUFFER Buffer);
VOID NdisSetPacketFlags(PNDIS_PACKET Packet, UINT Flags);

#endif
