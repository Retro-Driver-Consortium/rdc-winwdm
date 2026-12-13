/* NDIS 6.20 binary layouts, from WDK 7.1 ndis.h and ntddndis.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6_ABI_H
#define WKN6_ABI_H

#include <stddef.h>

typedef unsigned char WKN6_U8;
typedef unsigned short WKN6_U16;
typedef unsigned int WKN6_U32;
typedef int WKN6_I32;
typedef void *WKN6_PTR;
typedef WKN6_U32 WKN6_STATUS;

#ifdef _MSC_VER
#if _MSC_VER < 1300
/* MSVC 6 can lay out these fields with natural 64-bit alignment.
 * Its code generator cannot use explicitly aligned aggregates. */
#define WKN6_ALIGN(n)
#define WKN6_NATURAL_X86_ALIGN
#else
#define WKN6_ALIGN(n) __declspec(align(n))
#endif
typedef unsigned __int64 WKN6_U64;
#else
#define WKN6_ALIGN(n) __attribute__((aligned(n)))
typedef unsigned long long WKN6_U64;
#endif

#if defined(_WIN64) || defined(__x86_64__)
#define WKN6_ALLOCATION_ALIGNMENT 16
#else
#define WKN6_ALLOCATION_ALIGNMENT 8
#endif

#define WKN6_THROUGH(type, field) \
    (offsetof(type, field) + sizeof(((type *)0)->field))

#define WKN6_STATUS_SUCCESS              0x00000000U
#define WKN6_STATUS_PENDING              0x00000103U
#define WKN6_STATUS_FAILURE              0xC0000001U
#define WKN6_STATUS_RESOURCES            0xC000009AU
#define WKN6_STATUS_NOT_SUPPORTED        0xC00000BBU
#define WKN6_STATUS_BAD_VERSION          0xC0010004U
#define WKN6_STATUS_BAD_CHARACTERISTICS  0xC0010005U
#define WKN6_STATUS_REQUEST_ABORTED      0xC001000CU
/* WDK 7.1 ndis.h and ntstatus.h. */
#define WKN6_STATUS_SEND_ABORTED         0xC023000CU
#define WKN6_STATUS_RESET_IN_PROGRESS    0xC001000DU
#define WKN6_STATUS_INVALID_LENGTH       0xC0010014U
#define WKN6_STATUS_INVALID_PARAMETER    0xC000000DU
#define WKN6_STATUS_INVALID_DATA         0xC0010015U
#define WKN6_STATUS_INVALID_PORT         0xC023002DU
#define WKN6_STATUS_INVALID_PORT_STATE   0xC023002EU
#define WKN6_STATUS_BUFFER_TOO_SHORT     0xC0010016U
#define WKN6_STATUS_INVALID_OID         0xC0010017U
#define WKN6_STATUS_PAUSED              0xC023002AU

#define WKN6_STATUS_RESET_START          0x40010004U
#define WKN6_STATUS_RESET_END            0x40010005U
#define WKN6_STATUS_MEDIA_CONNECT        0x4001000BU
#define WKN6_STATUS_MEDIA_DISCONNECT     0x4001000CU
#define WKN6_STATUS_LINK_SPEED_CHANGE    0x40010013U
#define WKN6_STATUS_LINK_STATE           0x40010017U
#define WKN6_STATUS_OPER_STATUS          0x40010023U
#define WKN6_STATUS_PACKET_FILTER        0x40010024U

#define WKN6_OBJECT_DEFAULT                       0x80
#define WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS 0x8A
#define WKN6_OBJECT_OID_REQUEST                   0x96
#define WKN6_OBJECT_STATUS_INDICATION             0x98
#define WKN6_OBJECT_ADAPTER_REGISTRATION          0x9E
#define WKN6_OBJECT_ADAPTER_GENERAL               0x9F

#define WKN6_SEND_DISPATCH_LEVEL    0x00000001U
#define WKN6_RECEIVE_DISPATCH_LEVEL 0x00000001U
#define WKN6_RECEIVE_RESOURCES      0x00000002U
#define WKN6_RETURN_DISPATCH_LEVEL  0x00000001U
#define WKN6_PAUSE_NDIS_INTERNAL    0x00000001U

#define WKN6_INTERMEDIATE_DRIVER          0x00000001U
#define WKN6_WDM_DRIVER                   0x00000002U
#define WKN6_SURPRISE_REMOVE_OK           0x00000004U
#define WKN6_NO_HALT_ON_SUSPEND           0x00000020U
#define WKN6_BUS_MASTER                   0x00000040U
#define WKN6_CONTROLS_DEFAULT_PORT        0x00000080U
/* WDK 10 ndis.h registration attributes revision 2. */
#define WKN6_NO_PAUSE_ON_SUSPEND          0x00000100U
#define WKN6_NO_OID_INTERCEPT_ON_NONDEFAULT_PORTS 0x00000200U
#define WKN6_REGISTER_BUGCHECK_CALLBACK   0x00000400U

#define WKN6_MEDIUM_802_3    0
#define WKN6_MEDIA_UNKNOWN   0
#define WKN6_MEDIA_CONNECTED 1
#define WKN6_MEDIA_DISCONNECTED 2

#define WKN6_REQUEST_QUERY       0
#define WKN6_REQUEST_SET         1
#define WKN6_REQUEST_QUERY_STATS 2
#define WKN6_REQUEST_METHOD      12

#define WKN6_HALT_DISABLED            0
#define WKN6_HALT_DEINITIALIZED       1
#define WKN6_HALT_SURPRISE_REMOVED    3
#define WKN6_HALT_INIT_FAILED         5

#define WKN6_OID_GEN_SUPPORTED_LIST            0x00010101U
#define WKN6_OID_GEN_HARDWARE_STATUS           0x00010102U
#define WKN6_OID_GEN_MEDIA_SUPPORTED           0x00010103U
#define WKN6_OID_GEN_MEDIA_IN_USE              0x00010104U
#define WKN6_OID_GEN_MAXIMUM_LOOKAHEAD         0x00010105U
#define WKN6_OID_GEN_MAXIMUM_FRAME_SIZE        0x00010106U
#define WKN6_OID_GEN_LINK_SPEED                0x00010107U
#define WKN6_OID_GEN_TRANSMIT_BUFFER_SPACE     0x00010108U
#define WKN6_OID_GEN_RECEIVE_BUFFER_SPACE      0x00010109U
#define WKN6_OID_GEN_TRANSMIT_BLOCK_SIZE       0x0001010AU
#define WKN6_OID_GEN_RECEIVE_BLOCK_SIZE        0x0001010BU
#define WKN6_OID_GEN_VENDOR_ID                 0x0001010CU
#define WKN6_OID_GEN_VENDOR_DESCRIPTION        0x0001010DU
#define WKN6_OID_GEN_CURRENT_PACKET_FILTER     0x0001010EU
#define WKN6_OID_GEN_CURRENT_LOOKAHEAD         0x0001010FU
#define WKN6_OID_GEN_DRIVER_VERSION            0x00010110U
#define WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE        0x00010111U
#define WKN6_OID_GEN_MAC_OPTIONS               0x00010113U
#define WKN6_OID_GEN_MEDIA_CONNECT_STATUS      0x00010114U
#define WKN6_OID_GEN_VENDOR_DRIVER_VERSION     0x00010116U
#define WKN6_OID_GEN_LINK_PARAMETERS           0x00010208U
#define WKN6_OID_GEN_INTERRUPT_MODERATION      0x00010209U
#define WKN6_OID_GEN_XMIT_OK                   0x00020101U
#define WKN6_OID_GEN_RCV_OK                    0x00020102U
#define WKN6_OID_GEN_XMIT_ERROR                0x00020103U
#define WKN6_OID_GEN_RCV_ERROR                 0x00020104U
#define WKN6_OID_GEN_RCV_NO_BUFFER             0x00020105U
#define WKN6_OID_GEN_STATISTICS                0x00020106U
#define WKN6_OID_802_3_PERMANENT_ADDRESS       0x01010101U
#define WKN6_OID_802_3_CURRENT_ADDRESS         0x01010102U
#define WKN6_OID_802_3_MULTICAST_LIST          0x01010103U
#define WKN6_OID_802_3_MAXIMUM_LIST_SIZE       0x01010104U
#define WKN6_OID_802_3_RCV_ERROR_ALIGNMENT     0x01020101U
#define WKN6_OID_802_3_XMIT_ONE_COLLISION      0x01020102U
#define WKN6_OID_802_3_XMIT_MORE_COLLISIONS    0x01020103U
#define WKN6_OID_PNP_CAPABILITIES              0xFD010100U
#define WKN6_OID_PNP_SET_POWER                 0xFD010101U
#define WKN6_OID_PNP_QUERY_POWER               0xFD010102U
#define WKN6_OID_PNP_ADD_WAKE_UP_PATTERN       0xFD010103U
#define WKN6_OID_PNP_REMOVE_WAKE_UP_PATTERN    0xFD010104U
#define WKN6_OID_PNP_WAKE_UP_PATTERN_LIST      0xFD010105U
#define WKN6_OID_PNP_ENABLE_WAKE_UP            0xFD010106U
#define WKN6_OID_PNP_WAKE_UP_OK                0xFD020200U
#define WKN6_OID_PNP_WAKE_UP_ERROR             0xFD020201U

typedef struct WKN6_OBJECT_HEADER {
    WKN6_U8 Type;
    WKN6_U8 Revision;
    WKN6_U16 Size;
} WKN6_OBJECT_HEADER;

enum WKN6_NET_BUFFER_LIST_INFO {
    WKN6_INFO_CHECKSUM = 0,
    WKN6_INFO_LARGE_SEND = 2,
    WKN6_INFO_VLAN = 4,
    WKN6_INFO_CANCEL_ID = 5,
    /* WDK 7.1 ndis.h, NDIS_SUPPORT_NDIS620. */
    WKN6_INFO_WFP = 10,
    WKN6_INFO_ORIGINAL_INTERFACE = 16,
    /* WDK 10 ndis/nblinfo.h, public 6.89 enum.
     * x86 has 4 appended switch slots. x64 places 3 switch slots earlier,
     * adds 2 GFT slots, and has one fewer reserved slot. */
    WKN6_INFO_COUNT = 27,
    /* Slots used by the WDK 7.1 send and receive metadata helpers. */
    WKN6_INFO_IPSEC = 1,
    WKN6_INFO_CLASSIFICATION = 3,
    WKN6_INFO_FRAME_TYPE = 7,
    WKN6_INFO_HASH_VALUE = 8,
    WKN6_INFO_HASH_INFO = 9,
    WKN6_INFO_IPSEC_TUNNEL = 11,
    WKN6_INFO_IPSEC_HEADER = 12,
    WKN6_INFO_TCP_RECEIVE_BYTES = 17
};

typedef struct WKN6_NET_BUFFER {
    /* The data view occupies the same prefix as the system's list header. */
    WKN6_PTR Next;
    WKN6_PTR CurrentMdl;
    WKN6_U32 CurrentMdlOffset;
    #if WKN6_ALLOCATION_ALIGNMENT == 16
    WKN6_U32 LengthPadding;
#endif
    WKN6_U32 DataLength;
#if WKN6_ALLOCATION_ALIGNMENT == 16
    WKN6_U32 DataLengthHigh;
#endif
    WKN6_PTR MdlChain;
    WKN6_U32 DataOffset;
#if WKN6_ALLOCATION_ALIGNMENT == 16
    WKN6_U32 HeaderPadding;
#endif
    WKN6_U16 ChecksumBias;
    WKN6_U16 Reserved;
    WKN6_PTR NdisPoolHandle;
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR NdisReserved[2];
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR ProtocolReserved[6];
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR MiniportReserved[4];
    WKN6_ALIGN(8) WKN6_U64 DataPhysicalAddress;
    WKN6_PTR SharedMemoryOrScatterGather;
} WKN6_NET_BUFFER;

typedef struct WKN6_NET_BUFFER_LIST_CONTEXT {
#ifdef WKN6_NATURAL_X86_ALIGN
    union {
        WKN6_U64 Alignment;
        struct {
            WKN6_PTR Next;
            WKN6_U16 Size;
            WKN6_U16 Offset;
        };
    };
#else
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR Next;
    WKN6_U16 Size;
    WKN6_U16 Offset;
#endif
    /* The aligned ContextData begins at sizeof(WKN6_NET_BUFFER_LIST_CONTEXT). */
} WKN6_NET_BUFFER_LIST_CONTEXT;

typedef struct WKN6_NET_BUFFER_LIST {
    WKN6_PTR Next;
    WKN6_PTR FirstNetBuffer;
    WKN6_PTR Context;
    WKN6_PTR ParentNetBufferList;
    WKN6_PTR NdisPoolHandle;
#ifdef WKN6_NATURAL_X86_ALIGN
    union {
        WKN6_U64 Alignment;
        WKN6_PTR NdisReserved[2];
    };
#else
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR NdisReserved[2];
#endif
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR ProtocolReserved[4];
    WKN6_ALIGN(WKN6_ALLOCATION_ALIGNMENT) WKN6_PTR MiniportReserved[2];
    WKN6_PTR Scratch;
    WKN6_PTR SourceHandle;
    WKN6_U32 NblFlags;
    WKN6_I32 ChildRefCount;
    WKN6_U32 Flags;
    WKN6_STATUS Status;
    WKN6_PTR NetBufferListInfo[WKN6_INFO_COUNT];
} WKN6_NET_BUFFER_LIST;

typedef struct WKN6_NET_BUFFER_LIST_POOL_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U8 ProtocolId;
    WKN6_U8 AllocateNetBuffer;
    WKN6_U16 ContextSize;
    WKN6_U32 PoolTag;
    WKN6_U32 DataSize;
} WKN6_NET_BUFFER_LIST_POOL_PARAMETERS;

typedef struct WKN6_OID_QUERY {
    WKN6_U32 Oid;
    WKN6_PTR InformationBuffer;
    WKN6_U32 InformationBufferLength;
    WKN6_U32 BytesWritten;
    WKN6_U32 BytesNeeded;
} WKN6_OID_QUERY;

typedef struct WKN6_OID_SET {
    WKN6_U32 Oid;
    WKN6_PTR InformationBuffer;
    WKN6_U32 InformationBufferLength;
    WKN6_U32 BytesRead;
    WKN6_U32 BytesNeeded;
} WKN6_OID_SET;

typedef struct WKN6_OID_METHOD {
    WKN6_U32 Oid;
    WKN6_PTR InformationBuffer;
    WKN6_U32 InputBufferLength;
    WKN6_U32 OutputBufferLength;
    WKN6_U32 MethodId;
    WKN6_U32 BytesWritten;
    WKN6_U32 BytesRead;
    WKN6_U32 BytesNeeded;
} WKN6_OID_METHOD;

typedef struct WKN6_OID_REQUEST {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 RequestType;
    WKN6_U32 PortNumber;
    WKN6_U32 Timeout;
    WKN6_PTR RequestId;
    WKN6_PTR RequestHandle;
    union {
        WKN6_OID_QUERY Query;
        WKN6_OID_SET Set;
        WKN6_OID_METHOD Method;
    } Data;
    WKN6_U8 NdisReserved[16 * sizeof(WKN6_PTR)];
    WKN6_U8 MiniportReserved[2 * sizeof(WKN6_PTR)];
    WKN6_U8 SourceReserved[2 * sizeof(WKN6_PTR)];
    WKN6_U8 SupportedRevision;
    WKN6_U8 Reserved1;
    WKN6_U16 Reserved2;
    WKN6_U32 SwitchId, VPortId, Flags;
} WKN6_OID_REQUEST;

#define WKN6_OID_REQUEST_VPORT_ID_VALID 0x0001U

/* WDK 7.1 ndis.h and ntddndis.h: network PnP notification and port payload. */
#define WKN6_NET_EVENT_QUERY_POWER       1
#define WKN6_NET_EVENT_PORT_ACTIVATION   10
#define WKN6_NET_EVENT_PORT_DEACTIVATION 11

typedef struct WKN6_NET_PNP_EVENT {
    WKN6_U32 NetEvent;
    WKN6_PTR Buffer;
    WKN6_U32 BufferLength;
    WKN6_PTR Reserved[16];
} WKN6_NET_PNP_EVENT;

typedef struct WKN6_NET_PNP_EVENT_NOTIFICATION {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 PortNumber;
    WKN6_NET_PNP_EVENT NetPnPEvent;
    WKN6_U32 Flags;
} WKN6_NET_PNP_EVENT_NOTIFICATION;

/* NDIS_PORT_CHARACTERISTICS (WDK 7.1 ntddndis.h), revision 1. */
#define WKN6_PORT_CHARACTERISTICS_REVISION_1 1
typedef struct WKN6_PORT_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 PortNumber, Flags, Type, MediaConnectState;
    WKN6_U64 XmitLinkSpeed, RcvLinkSpeed;
    WKN6_U32 Direction, SendControlState, RcvControlState;
    WKN6_U32 SendAuthorizationState, RcvAuthorizationState;
} WKN6_PORT_CHARACTERISTICS;

typedef struct WKN6_PORT {
    struct WKN6_PORT *Next;
    WKN6_PTR Reserved[3];
    WKN6_OBJECT_HEADER CharacteristicsHeader;
    WKN6_U32 PortNumber, Flags, Type, MediaConnectState;
    WKN6_U64 XmitLinkSpeed, RcvLinkSpeed;
    WKN6_U32 Direction, SendControlState, RcvControlState;
    WKN6_U32 SendAuthorizationState, RcvAuthorizationState;
} WKN6_PORT;

typedef struct WKN6_MINIPORT_DRIVER_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U8 MajorNdisVersion;
    WKN6_U8 MinorNdisVersion;
    WKN6_U8 MajorDriverVersion;
    WKN6_U8 MinorDriverVersion;
    WKN6_U32 Flags;
    WKN6_PTR SetOptionsHandler;
    WKN6_PTR InitializeHandlerEx;
    WKN6_PTR HaltHandlerEx;
    WKN6_PTR UnloadHandler;
    WKN6_PTR PauseHandler;
    WKN6_PTR RestartHandler;
    WKN6_PTR OidRequestHandler;
    WKN6_PTR SendNetBufferListsHandler;
    WKN6_PTR ReturnNetBufferListsHandler;
    WKN6_PTR CancelSendHandler;
    WKN6_PTR CheckForHangHandlerEx;
    WKN6_PTR ResetHandlerEx;
    WKN6_PTR DevicePnPEventNotifyHandler;
    WKN6_PTR ShutdownHandlerEx;
    WKN6_PTR CancelOidRequestHandler;
    WKN6_PTR DirectOidRequestHandler;
    WKN6_PTR CancelDirectOidRequestHandler;
    WKN6_PTR SynchronousOidRequestHandler;
} WKN6_MINIPORT_DRIVER_CHARACTERISTICS;

typedef struct WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_PTR MiniportAdapterContext;
    WKN6_U32 AttributeFlags;
    WKN6_U32 CheckForHangTimeInSeconds;
    WKN6_U32 InterfaceType;
} WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES;

/* WDK 10 shared/ntddndis.h, NDIS_PM_CAPABILITIES. */
typedef struct WKN6_PM_CAPABILITIES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_U32 SupportedWoLPacketPatterns, NumTotalWoLPatterns;
    WKN6_U32 MaxWoLPatternSize, MaxWoLPatternOffset, MaxWoLPacketSaveBuffer;
    WKN6_U32 SupportedProtocolOffloads, NumArpOffloadIPv4Addresses, NumNSOffloadIPv6Addresses;
    WKN6_U32 MinMagicPacketWakeUp, MinPatternWakeUp, MinLinkChangeWakeUp;
    WKN6_U32 SupportedWakeUpEvents, MediaSpecificWakeUpEvents;
} WKN6_PM_CAPABILITIES;

typedef struct WKN6_SS_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_PTR IdleNotificationHandler, CancelIdleNotificationHandler;
} WKN6_SS_CHARACTERISTICS;

typedef struct WKN6_HARDWARE_ASSIST_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_PTR HDSplitAttributes;
    WKN6_PTR HardwareReceiveFilterCapabilities, CurrentReceiveFilterCapabilities;
    WKN6_PTR HardwareNicSwitchCapabilities, CurrentNicSwitchCapabilities;
    WKN6_PTR HardwareSriovCapabilities, CurrentSriovCapabilities;
    WKN6_PTR HardwareQosCapabilities, CurrentQosCapabilities;
    WKN6_PTR HardwareGftOffloadCapabilities, CurrentGftOffloadCapabilities;
} WKN6_HARDWARE_ASSIST_ATTRIBUTES;

typedef struct WKN6_NDK_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U8 Enabled;
    WKN6_PTR Capabilities;
} WKN6_NDK_ATTRIBUTES;

typedef struct WKN6_PACKET_DIRECT_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_U8 DmaAddressWidth;
} WKN6_PACKET_DIRECT_ATTRIBUTES;

#define WKN6_MAX_PHYS_ADDRESS_LENGTH 32

typedef struct WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_U32 MediaType;
    WKN6_U32 PhysicalMediumType;
    WKN6_U32 MtuSize;
    WKN6_ALIGN(8) WKN6_U64 MaxXmitLinkSpeed;
    WKN6_U64 XmitLinkSpeed;
    WKN6_U64 MaxRcvLinkSpeed;
    WKN6_U64 RcvLinkSpeed;
    WKN6_U32 MediaConnectState;
    WKN6_U32 MediaDuplexState;
    WKN6_U32 LookaheadSize;
    WKN6_PTR PowerManagementCapabilities;
    WKN6_U32 MacOptions;
    WKN6_U32 SupportedPacketFilters;
    WKN6_U32 MaxMulticastListSize;
    WKN6_U16 MacAddressLength;
    WKN6_U8 PermanentMacAddress[WKN6_MAX_PHYS_ADDRESS_LENGTH];
    WKN6_U8 CurrentMacAddress[WKN6_MAX_PHYS_ADDRESS_LENGTH];
    WKN6_PTR RecvScaleCapabilities;
    WKN6_U32 AccessType;
    WKN6_U32 DirectionType;
    WKN6_U32 ConnectionType;
    WKN6_U16 IfType;
    WKN6_U8 IfConnectorPresent;
    WKN6_U32 SupportedStatistics;
    WKN6_U32 SupportedPauseFunctions;
    WKN6_U32 DataBackFillSize;
    WKN6_U32 ContextBackFillSize;
    WKN6_PTR SupportedOidList;
    WKN6_U32 SupportedOidListLength;
    WKN6_U32 AutoNegotiationFlags;
    WKN6_PM_CAPABILITIES *PowerManagementCapabilitiesEx;
} WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES;

typedef struct WKN6_STATUS_INDICATION {
    WKN6_OBJECT_HEADER Header;
    WKN6_PTR SourceHandle;
    WKN6_U32 PortNumber;
    WKN6_STATUS StatusCode;
    WKN6_U32 Flags;
    WKN6_PTR DestinationHandle;
    WKN6_PTR RequestId;
    WKN6_PTR StatusBuffer;
    WKN6_U32 StatusBufferSize;
    WKN6_U32 Guid[4];
    WKN6_PTR NdisReserved[4];
} WKN6_STATUS_INDICATION;

typedef struct WKN6_LINK_STATE {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 MediaConnectState;
    WKN6_U32 MediaDuplexState;
    WKN6_ALIGN(8) WKN6_U64 XmitLinkSpeed;
    WKN6_U64 RcvLinkSpeed;
    WKN6_U32 PauseFunctions;
    WKN6_U32 AutoNegotiationFlags;
} WKN6_LINK_STATE;

typedef struct WKN6_STATISTICS_INFO {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 SupportedStatistics;
    WKN6_ALIGN(8) WKN6_U64 InDiscards;
    WKN6_U64 InErrors;
    WKN6_U64 InOctets;
    WKN6_U64 InUnicastPackets;
    WKN6_U64 InMulticastPackets;
    WKN6_U64 InBroadcastPackets;
    WKN6_U64 OutOctets;
    WKN6_U64 OutUnicastPackets;
    WKN6_U64 OutMulticastPackets;
    WKN6_U64 OutBroadcastPackets;
    WKN6_U64 OutErrors;
    WKN6_U64 OutDiscards;
    WKN6_U64 InUnicastOctets;
    WKN6_U64 InMulticastOctets;
    WKN6_U64 InBroadcastOctets;
    WKN6_U64 OutUnicastOctets;
    WKN6_U64 OutMulticastOctets;
    WKN6_U64 OutBroadcastOctets;
} WKN6_STATISTICS_INFO;

#define WKN6_STATS_IN_UNICAST_PACKETS    0x00000001U
#define WKN6_STATS_IN_MULTICAST_PACKETS  0x00000002U
#define WKN6_STATS_IN_BROADCAST_PACKETS  0x00000004U
#define WKN6_STATS_IN_DISCARDS           0x00000010U
#define WKN6_STATS_IN_ERRORS             0x00000020U
#define WKN6_STATS_OUT_UNICAST_PACKETS   0x00000040U
#define WKN6_STATS_OUT_MULTICAST_PACKETS 0x00000080U
#define WKN6_STATS_OUT_BROADCAST_PACKETS 0x00000100U
#define WKN6_STATS_OUT_ERRORS            0x00000400U

typedef struct WKN6_LINK_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 MediaDuplexState;
    WKN6_ALIGN(8) WKN6_U64 XmitLinkSpeed;
    WKN6_U64 RcvLinkSpeed;
    WKN6_U32 PauseFunctions;
    WKN6_U32 AutoNegotiationFlags;
} WKN6_LINK_PARAMETERS;

typedef struct WKN6_INTERRUPT_MODERATION_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    WKN6_U32 InterruptModeration;
} WKN6_INTERRUPT_MODERATION_PARAMETERS;

#define WKN6_INTERRUPT_MODERATION_DISABLED 3
#define WKN6_LINK_SPEED_UNKNOWN ((WKN6_U64)-1)

#define WKN6_SIZE_STATISTICS_1 WKN6_THROUGH(WKN6_STATISTICS_INFO, OutBroadcastOctets)
#define WKN6_SIZE_LINK_PARAMETERS_1 WKN6_THROUGH(WKN6_LINK_PARAMETERS, AutoNegotiationFlags)
#define WKN6_SIZE_INTERRUPT_MODERATION_1 WKN6_THROUGH(WKN6_INTERRUPT_MODERATION_PARAMETERS, InterruptModeration)

#define WKN6_SIZE_NET_PNP_EVENT_NOTIFICATION_1 WKN6_THROUGH(WKN6_NET_PNP_EVENT_NOTIFICATION, NetPnPEvent)
#define WKN6_SIZE_CHARACTERISTICS_1 WKN6_THROUGH(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelOidRequestHandler)
#define WKN6_SIZE_CHARACTERISTICS_2 WKN6_THROUGH(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, CancelDirectOidRequestHandler)
#define WKN6_SIZE_CHARACTERISTICS_3 WKN6_THROUGH(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, SynchronousOidRequestHandler)
#define WKN6_SIZE_REGISTRATION_1 WKN6_THROUGH(WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES, InterfaceType)
#define WKN6_SIZE_REGISTRATION_2 WKN6_SIZE_REGISTRATION_1
#define WKN6_SIZE_PM_1 WKN6_THROUGH(WKN6_PM_CAPABILITIES, MinLinkChangeWakeUp)
#define WKN6_SIZE_PM_2 WKN6_THROUGH(WKN6_PM_CAPABILITIES, MediaSpecificWakeUpEvents)
#define WKN6_SIZE_SS_1 WKN6_THROUGH(WKN6_SS_CHARACTERISTICS, CancelIdleNotificationHandler)
#define WKN6_SIZE_HW_ASSIST_1 WKN6_THROUGH(WKN6_HARDWARE_ASSIST_ATTRIBUTES, HDSplitAttributes)
#define WKN6_SIZE_HW_ASSIST_2 WKN6_THROUGH(WKN6_HARDWARE_ASSIST_ATTRIBUTES, CurrentNicSwitchCapabilities)
#define WKN6_SIZE_HW_ASSIST_3 WKN6_THROUGH(WKN6_HARDWARE_ASSIST_ATTRIBUTES, CurrentQosCapabilities)
#define WKN6_SIZE_HW_ASSIST_4 WKN6_THROUGH(WKN6_HARDWARE_ASSIST_ATTRIBUTES, CurrentGftOffloadCapabilities)
#define WKN6_SIZE_NDK_1 WKN6_THROUGH(WKN6_NDK_ATTRIBUTES, Capabilities)
#define WKN6_SIZE_PACKET_DIRECT_1 WKN6_THROUGH(WKN6_PACKET_DIRECT_ATTRIBUTES, DmaAddressWidth)
#define WKN6_SIZE_GENERAL_1 WKN6_THROUGH(WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES, AutoNegotiationFlags)
#define WKN6_SIZE_GENERAL_2 WKN6_THROUGH(WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES, PowerManagementCapabilitiesEx)
#define WKN6_SIZE_OID_REQUEST_1 WKN6_THROUGH(WKN6_OID_REQUEST, Reserved2)
#define WKN6_SIZE_OID_REQUEST_2 WKN6_THROUGH(WKN6_OID_REQUEST, Flags)
#define WKN6_SIZE_STATUS_INDICATION_1 WKN6_THROUGH(WKN6_STATUS_INDICATION, NdisReserved)
#define WKN6_SIZE_LINK_STATE_1 WKN6_THROUGH(WKN6_LINK_STATE, AutoNegotiationFlags)
#define WKN6_SIZE_NBL_POOL_PARAMETERS_1 WKN6_THROUGH(WKN6_NET_BUFFER_LIST_POOL_PARAMETERS, DataSize)

#endif
