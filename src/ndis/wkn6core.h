/* Shared NDIS 6.20 miniport core, design record 0085, sections 3.3-3.8a.
 * Callback layouts and object revisions are from WDK 7.1 ndis.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6_CORE_H
#define WINWDM_WKN6_CORE_H

#ifdef WK6_TEST
#include "../qa/wkndis_host/ntddk.h"
#endif
#include "wkndis.h"
#include "ndis6pure.h"

#ifdef WK6_EMBEDDED
#define WK6_LIBRARY static
#else
#define WK6_LIBRARY
#endif
#define WK6_API __stdcall
#define WK6_DRIVER_SIGNATURE  0x44364b57U
/* The first ULONG of a layer adapter handle is 0x41364b57 ("WK6A").
 * Identify a live handle before examining its signature. */
#define WK6_ADAPTER_SIGNATURE 0x41364b57U
#define WK6_CONFIGURATION_SIGNATURE 0x43364b57U
#define WK6_DEVICE_SIGNATURE  0x56364b57U
/* NdisReserved[1] of a NET_BUFFER the layer built for a send ("WK6S"):
 * its bytes and the NET_BUFFER itself go with the send's completion, so
 * nothing is copied back into it from the device's side (record 0119,
 * section 4.10). The layer's pools clear NdisReserved at allocation. */
#define WK6_NB_LAYER_SEND     0x53364b57U

#define WK6_OBJECT_INIT          0x81
#define WK6_OBJECT_PNP_OPTIONS   0x92
#define WK6_OBJECT_OFFLOAD       0xa0
#define WK6_OBJECT_NATIVE_WIFI   0xa1
#define WK6_OBJECT_ADD_DEVICE    0xa4
#define WK6_OBJECT_HW_ASSIST     0xaf
#define WK6_OBJECT_NDK           0xb3
#define WK6_OBJECT_SS            0xb4
#define WK6_OBJECT_PACKET_DIRECT 0xc5
#define WK6_PNP_SURPRISE          2
#define WK6_PNP_POWER_PROFILE     5
#define WK6_POWER_AC              1
#define WK6_HALT_STOPPED           6


/* WDK 7.1 ifdef.h NET_LUID and ndis.h NDIS_IF_PROVIDER_CHARACTERISTICS. */
typedef union WK6_NET_LUID { WKN6_U64 Value; } WK6_NET_LUID;
typedef WKN6_STATUS (*WK6_IF_QUERY)(PVOID, WKN6_U32, PULONG, PVOID);
typedef WKN6_STATUS (*WK6_IF_SET)(PVOID, WKN6_U32, ULONG, PVOID);
typedef struct WK6_IF_PROVIDER_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WK6_IF_QUERY QueryObjectHandler;
    WK6_IF_SET SetObjectHandler;
    PVOID Reserved1, Reserved2;
} WK6_IF_PROVIDER_CHARACTERISTICS;

struct _NET_IF_INFORMATION;
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfRegisterProvider(WK6_IF_PROVIDER_CHARACTERISTICS *, PVOID, PVOID *);
WK6_LIBRARY VOID WK6_API NdisIfDeregisterProvider(PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfAllocateNetLuidIndex(WKN6_U16, WKN6_U32 *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfFreeNetLuidIndex(WKN6_U16, WKN6_U32);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfRegisterInterface(PVOID, WK6_NET_LUID, PVOID, struct _NET_IF_INFORMATION *, WKN6_U32 *);
WK6_LIBRARY VOID WK6_API NdisIfDeregisterInterface(WKN6_U32);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfGetInterfaceIndexFromNetLuid(WK6_NET_LUID, WKN6_U32 *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfGetNetLuidFromInterfaceIndex(WKN6_U32, WK6_NET_LUID *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisIfAddIfStackEntry(WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisIfDeleteIfStackEntry(WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID Wk6FreeInterfaces(VOID);

typedef struct WK6_INIT_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags;
    PVOID AllocatedResources, IMDeviceInstanceContext, MiniportAddDeviceContext;
    WKN6_U32 IfIndex;
    WKN6_U64 NetLuid;
    PVOID DefaultPortAuthStates, PciDeviceCustomProperties;
} WK6_INIT_PARAMETERS;

typedef struct WK6_PAUSE_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, PauseReason;
} WK6_PAUSE_PARAMETERS;

typedef struct WK6_RESTART_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    PVOID RestartAttributes;
    WKN6_U32 Flags;
} WK6_RESTART_PARAMETERS;

typedef struct WK6_DEVICE_PNP_EVENT {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 PortNumber, DevicePnPEvent;
    PVOID InformationBuffer;
    WKN6_U32 InformationBufferLength;
    WKN6_U8 NdisReserved[2 * sizeof(PVOID)];
} WK6_DEVICE_PNP_EVENT;

/* WDK 7.1 ndis.h: MINIPORT_PNP_IRP is shared by both callbacks. */
typedef WKN6_STATUS (WK6_API *WKN6_PNP_IRP_HANDLER)(PVOID, PIRP);

typedef struct WK6_PNP_OPTIONS {
    WKN6_OBJECT_HEADER Header;
    WKN6_STATUS (WK6_API *AddDevice)(PVOID, PVOID);
    VOID (WK6_API *RemoveDevice)(PVOID);
    WKN6_PNP_IRP_HANDLER FilterResourceRequirements, StartDevice;
    WKN6_U32 Flags;
} WK6_PNP_OPTIONS;

typedef struct WK6_ADD_DEVICE_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    PVOID MiniportAddDeviceContext;
    WKN6_U32 Flags;
} WK6_ADD_DEVICE_ATTRIBUTES;

typedef struct WK6_DRIVER WK6_DRIVER;
typedef struct WK6_ADAPTER WK6_ADAPTER;
typedef struct WK6_REQUEST WK6_REQUEST;
typedef struct WK6_TX WK6_TX;
typedef struct WK6_RX WK6_RX;
typedef struct WK6_RX_ITEM WK6_RX_ITEM;
typedef struct WK6_DEVICE_ATTRIBUTES WK6_DEVICE_ATTRIBUTES;

typedef struct WK6_INIT_INFO {
    PDRIVER_OBJECT DriverObject;
    PVOID DeviceKey;                     /* same key as Wk6AddDevice */
    const char *Description;             /* borrowed through lower Initialize */
    WKN6_U32 IfIndex;
    WKN6_U64 NetLuid;
} WK6_INIT_INFO;

typedef struct WK6_DRIVER_ENTRIES {
    PDRIVER_DISPATCH Dispatch[IRP_MJ_MAXIMUM_FUNCTION + 1];
    PDRIVER_ADD_DEVICE AddDevice;
    PDRIVER_UNLOAD Unload;
} WK6_DRIVER_ENTRIES;

/* BindDriver chains lower dispatch/add-device with the saved vendor entries.
 * It must leave a callable chain on success; Withdraw stops all lower entry
 * points and synchronously drains its devices, even for a host whose
 * wrapper cannot be terminated. ReleaseDriver can dispose of the wrapper
 * after the core's references have drained. Routes providing it also get
 * Withdraw when entry fails before InitializeWrapper.
 * ResolveInitialize identifies the owner without holding a bridge lock.
 * The route serializes AddDevice, PnP IRPs, Initialize, Pause, Restart, Halt
 * and RemoveDevice per device, and calls Wk6DriverEntryFailed before
 * releasing a failed image.
 * An NDIS 5.0 registration excludes all slots introduced in 5.1. Route PnP
 * calls Wk6PnPEvent before draining I/O and Wk6Halt with the actual reason.
 * ReadVersion returns the compact result of applying the shared Setup setting
 * (WkN6ReportedLevel or WkN6ReportedLevelIni), or zero for the default. */
typedef struct WK6_BENEATH {
    VOID (WK6_API *InitializeWrapper)(PVOID *, PVOID, PVOID, PVOID);
    ULONG (WK6_API *RegisterMiniport)(PVOID, WKN_CHARS *, unsigned);
    WKN6_STATUS (*BindDriver)(WK6_DRIVER *, const WK6_DRIVER_ENTRIES *);
    VOID (*Withdraw)(WK6_DRIVER *);
    VOID (*ReleaseDriver)(WK6_DRIVER *);
    int (*ResolveInitialize)(PVOID, PVOID, WK6_INIT_INFO *);
    VOID (WK6_API *SetAttributes)(PVOID, PVOID, unsigned, ULONG, int);
    VOID (WK6_API *RegisterShutdown)(PVOID, PVOID, PVOID);
    VOID (WK6_API *DeregisterShutdown)(PVOID);
    VOID (WK6_API *IndicateStatus)(PVOID, ULONG, PVOID, unsigned);
    VOID (WK6_API *StatusComplete)(PVOID);
    VOID (WK6_API *QueryComplete)(PVOID, ULONG);
    VOID (WK6_API *SetComplete)(PVOID, ULONG);
    VOID (WK6_API *ResetComplete)(PVOID, ULONG, BOOLEAN);
    unsigned (*ReadVersion)(void);       /* must be safe at DISPATCH_LEVEL */
    VOID (*LogStatus)(WKN6_STATUS);
    WKN6_U32 TxPoolPackets, RxPoolPackets;
    /* CopyPackets selects legacy non-MDL buffers. CopySendMdls is needed
     * when a lower reset or withdrawal can release a borrowed MDL before
     * the image returns its NBL. CopyReceivePackets and the route frame ceiling
     * express the lower route's receive constraints independently. */
    int CopyPackets, CopyReceivePackets, CopySendMdls;
    WKN6_U32 FrameLimit;
    int (*DescribePacketBuffer)(PVOID, PVOID *, const WKN6_U8 **, WKN6_U32 *);
    PVOID (*PacketCancelId)(WKN_PACKET *);
    WKN_PACKET *(*AllocateReceivePacket)(PVOID, PVOID, WKN6_U32, WKN6_STATUS);
    VOID (*FreeReceivePacket)(WKN_PACKET *);
    VOID (WK6_API *IndicateReceivePacket)(PVOID, WKN_PACKET **, unsigned);
    VOID (WK6_API *SendComplete)(PVOID, WKN_PACKET *, ULONG);
    WKN6_STATUS (*OpenConfiguration)(WK6_DRIVER *, WK6_ADAPTER *, PVOID *);
    VOID (WK6_API *CloseConfiguration)(PVOID);
    WKN6_STATUS (WK6_API *RegisterDevice)(PVOID, PUNICODE_STRING,
        PUNICODE_STRING, PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *);
    VOID (WK6_API *DeregisterDevice)(PVOID);
    WKN6_STATUS (*RegisterSecureDevice)(PVOID, const WK6_DEVICE_ATTRIBUTES *,
        PDEVICE_OBJECT *, PVOID *);
    PDEVICE_OBJECT (*WorkDevice)(WK6_DRIVER *, WK6_ADAPTER *);
    int WorkWithoutDevice;              /* provider queues work that pins its owner */
    VOID (*RequestReset)(PVOID);
    /* Optional: the core's own deferred work (the OID drain) through a
     * device-backed work item, so an unloadable image stays loaded while
     * the item is queued. Without it the core uses an executive item (a
     * resident bridge). Free may run inside the item's own callback. */
    PVOID (*AllocateCoreWork)(VOID (*)(PVOID), PVOID);
    VOID (*QueueCoreWork)(PVOID);
    VOID (*FreeCoreWork)(PVOID);
    /* Record 0112: a route serving PCI adapters. PrepareHardware runs at
     * PASSIVE_LEVEL before InitializeHandlerEx and gives AllocatedResources;
     * BusMaster passes the registration attribute down during initialize;
     * ReleaseHardware runs after HaltHandlerEx or a failed initialize, after
     * the adapter drains its other references. NULL on a route without them. */
    WKN6_STATUS (*PrepareHardware)(WK6_ADAPTER *, PVOID *);
    VOID (*BusMaster)(WK6_ADAPTER *);
    VOID (*ReleaseHardware)(WK6_ADAPTER *);
    /* A debugger line from the layer: what failed and its status. NULL on a
     * route without a debugger channel. */
    VOID (*Trace)(const char *, WKN6_STATUS);
    /* Nonzero: the lower NDIS calls Query/SetInformation while it holds its
     * own per-miniport serialization (98/Me NDIS.VXD's byte at miniport+2Dh)
     * and reports PASSIVE_LEVEL there. The core queues accepted requests,
     * kicks the OID worker and returns PENDING. An inline answer can
     * switch threads before the holder releases the byte. Me's binding-open
     * completion can then restore 1 with no owner, stalling the next halt
     * (record 0119). */
    int DeferRequests;
    /* Runs as soon as InitializeHandlerEx returns, whatever it returned,
     * before any failure handling (record 0129: the 98 family's hold on
     * shared memory below 1 MB ends there). NULL on a route without it.
     * Last, so the positional initializers keep their order. */
    VOID (*InitializeReturned)(WK6_ADAPTER *);
    /* Record 0149: in a halt at PASSIVE_LEVEL, once new requests are refused
     * and before callbacks close, the route completes the shared-memory
     * requests still queued with the failure form. NULL on a route without
     * PCI hardware. After InitializeReturned for the same reason. */
    VOID (*HaltSharedAsync)(WK6_ADAPTER *);
    VOID (*StopInterruptRegistration)(WK6_ADAPTER *);
} WK6_BENEATH;

struct WK6_DRIVER {
    WKN6_U32 Signature;
    WK6_DRIVER *Next;
    const WK6_BENEATH *Beneath;
    PDRIVER_OBJECT Object;
    PUNICODE_STRING RegistryPath;        /* valid through SetOptions only */
    PVOID Context, Wrapper, RouteContext;
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS Chars;
    WK6_PNP_OPTIONS Pnp;
    WK6_DRIVER_ENTRIES Original;
    KEVENT Changed;
    unsigned Refs, RouteCalls;
    BOOLEAN Registering, Registered, Closing, UnloadCalled;
};

typedef struct WK6_STATUS_ENTRY WK6_STATUS_ENTRY;

#ifdef WKN6_NATIVE_WIFI
/* The build option of design record 0115: a Native 802.11 miniport is
 * presented upward as an NDIS 5.1 802.11 adapter (src/ndis/wkn6wglue.h). */
struct WK6_WIFI;

/* WDK 8.1 ndis.h and windot11.h at default packing (x86 offsets in the
 * layout check of src/qa/wkn6core_test.c), read through the fields used. */
typedef struct WK6_NATIVE_WIFI_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 OpModeCapability, NumOfTXBuffers, NumOfRXBuffers;
    BOOLEAN MultiDomainCapabilityImplemented;
    WKN6_U32 NumSupportedPhys;
    PVOID SupportedPhyAttributes, ExtSTAAttributes;
} WK6_NATIVE_WIFI_ATTRIBUTES;

typedef struct WK6_EXTSTA_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 uScanSSIDListSize, uDesiredBSSIDListSize, uDesiredSSIDListSize;
    WKN6_U32 uExcludedMacAddressListSize, uPrivacyExemptionListSize;
    WKN6_U32 uKeyMappingTableSize, uDefaultKeyTableSize, uWEPKeyValueMaxLength;
    WKN6_U32 uPMKIDCacheSize, uMaxNumPerSTADefaultKeyTables;
    BOOLEAN bStrictlyOrderedServiceClassImplemented;
    WKN6_U8 ucSupportedQoSProtocolFlags;
    BOOLEAN bSafeModeImplemented;
    WKN6_U32 uNumSupportedCountryOrRegionStrings;
    PVOID pSupportedCountryOrRegionStrings;
    WKN6_U32 uInfraNumSupportedUcastAlgoPairs;
    const WKN6_U32 (*pInfraSupportedUcastAlgoPairs)[2];
} WK6_EXTSTA_ATTRIBUTES;

#define WK6_MEDIUM_NATIVE_802_11    16          /* NdisMediumNative802_11 */
#define WK6_OPMODE_EXTSTA           0x00000004U /* DOT11_OPERATION_MODE_EXTENSIBLE_STATION */
/* DOT11_PHY_ATTRIBUTES: 1092 bytes on x86 and x64 (WDK 7.1's windot11.h,
 * measured with its compilers), bHardwarePhyState at 8, bSoftwarePhyState
 * at 9; SupportedPhyAttributes is an array of NumSupportedPhys of them. */
#define WK6_PHY_ATTRIBUTES_SIZE     1092U
#define WK6_WIFI_MTU                1500U       /* the Ethernet payload reported upward */
#define WK6_WIFI_FILTERS            0x0000002FU /* the data bits (wkn6wglue.h) */
/* The longest MSDU that converts to a 1514-byte Ethernet frame: a
 * four-address QoS header with HT control (36), LLC/SNAP (8), 1500. */
#define WK6_WIFI_RX_LIMIT           1544U
#endif

#define WK6_INFO_MEDIA_SPECIFIC     6           /* NDIS_NET_BUFFER_LIST_INFO MediaSpecificInformation */

typedef void (*WK6_DIAG_PUBLISH)(WK6_ADAPTER *, ULONG);
WK6_LIBRARY void Wk6DiagBind(ULONG route, WK6_DIAG_PUBLISH publish);

struct WK6_ADAPTER {
    WKN6_U32 Signature;
    WK6_ADAPTER *Next;
    WK6_DRIVER *Driver;
    PVOID DeviceKey, AddContext;
    KEVENT Changed;
    unsigned Refs;
    BOOLEAN PnpDevice, Added, Adding, Removing, PnpIrpRunning;
    int StartSeen;
    WK_DIAG_TICKET DiagTicket;
    WK_DIAG_ROW DiagRow;
    ULONG DiagRefresh;

    /* Initialize and Halt own the fields starting at Lower. */
    PVOID Lower, Context;
    struct WK6_HANG_WORK *HangWork;
    struct WK6_OID_WORK *OidWork;
    WKN6_U32 FrameSize;
    WK6_STATUS_ENTRY *StatusHead, *StatusTail;
    BOOLEAN HangDetected, StatusDraining, HaltCallbacksClosed, SurpriseNotifying;
    /* HaltHandlerEx has returned: the image's own timers and work items,
     * which run through its halt as NDIS 6 runs them, no longer enter it. */
    BOOLEAN HaltImageClosed, AsyncRundown;
    WK6_TX *Sends;
    WK6_RX *HeldReceives, *HeldReceiveTail;
#ifdef WKN6_ROUTE_9X
    WK6_RX *DeferredReceives, *DeferredReceiveTail;
#endif
    BOOLEAN HoldReceives;
    WK6_RX_ITEM *ReceivePackets;
    unsigned TxLists, RxPackets;
    WKN6_ADAPTER_STATE State;
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES Registration;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES General;
    WKN6_OID_ATTRIBUTES Oids;
    WKN6_OID_VALUES Values;
    WKN6_LINK Link;
    WK6_REQUEST *Requests, *Active;
    unsigned Calls, OidNotifying;
    WKN6_STATUS RestartStatus, ResetStatus;
    BOOLEAN HaveRegistration, HaveGeneral, Initialized, DefaultPortActive;
    WKN6_U32 PortsAllocated, PortsActive;   /* ports 1 to 31 by bit (NdisMAllocatePort) */
    BOOLEAN Stopping, Halting, Surprise, ShutdownRegistered;
    /* The lower NDIS has called its MiniportHalt (record 0119, amendment
     * "Requests at the lower halt"): it no longer waits for any request it
     * gave the bridge, so no query or set completion goes down from here on. */
    BOOLEAN LowerHalted;
    BOOLEAN ResetCalling, ResetEarly, ResetAddressing, ResetSettling, ResetDeferred;
    BOOLEAN ResetWithdrawn, ResetRequested, RestartActive;
    struct WK6_HARDWARE *Hardware;       /* record 0112; the route's own */
#ifdef WKN6_NATIVE_WIFI
    /* Set during Initialize, freed with the adapter's resources. Wifi
     * holds the face's state, read and changed under the bridge lock. */
    struct WK6_WIFI *Wifi;
    ULONG HangImageMs;                   /* registered period in ms, or overflow marker */
    WKN6_U64 HangImageAt;                /* last scheduled time in ms */
    WK6_REQUEST *WifiRequest;            /* the pump's one internal request */
    WKN6_STATUS WifiFailure;             /* a mandatory bring-up request's status */
    BOOLEAN NativeMedium, WifiOut;
    BOOLEAN WifiLinkLost;                /* the image's link went down across its reset */
    BOOLEAN WifiReady;                   /* Initialize returned: statuses may go up */
#ifdef WKN6_TRACE
    WKN6_U32 WifiTraceSends, WifiTraceReceives, WifiTraceEapolSends, WifiTraceEapolReceives;
#endif
    /* an upper SSID set the face holds while its connect runs (WK6W_HOLD):
     * neither Active nor in Requests, completed by the worker or aborted by
     * retireOid */
    WK6_REQUEST *WifiHeld;
#endif
};

/* The core takes a live reference before it trusts a handle. The caller
 * releases it after its last use (including calls into the lower provider).
 * Packet code uses the same lock to change State counts and calls
 * Wk6ChangedLocked before dropping the lock on release of ownership.
 * Stopping closes send admission before surprise withdrawal settles I/O. */
WK6_LIBRARY VOID Wk6Lock(KIRQL *);
WK6_LIBRARY VOID Wk6Unlock(KIRQL);
WK6_LIBRARY VOID Wk6ChangedLocked(WK6_ADAPTER *);
WK6_LIBRARY WK6_DRIVER *Wk6ReferenceDriver(PVOID);
WK6_LIBRARY VOID Wk6ReleaseDriver(WK6_DRIVER *);
WK6_LIBRARY WK6_DRIVER *Wk6ReferenceDriverObject(PDRIVER_OBJECT);
WK6_LIBRARY WK6_ADAPTER *Wk6ReferenceAdapter(PVOID);
WK6_LIBRARY VOID Wk6ReleaseAdapter(WK6_ADAPTER *);

WK6_LIBRARY int Wk6CanBind(const WK6_BENEATH *);
WK6_LIBRARY int Wk6Bind(const WK6_BENEATH *);
WK6_LIBRARY VOID Wk6SetImageLevel(unsigned);
WK6_LIBRARY VOID Wk6DriverEntryFailed(PDRIVER_OBJECT);
WK6_LIBRARY VOID Wk6UnloadDriver(PDRIVER_OBJECT);
WK6_LIBRARY WKN6_STATUS Wk6AddDevice(PDRIVER_OBJECT, PVOID);
WK6_LIBRARY VOID Wk6RemoveDevice(PDRIVER_OBJECT, PVOID);
WK6_LIBRARY WKN6_STATUS Wk6PnpIrp(WK6_DRIVER *, PVOID, PIRP, int);
WK6_LIBRARY VOID Wk6PnpStartResult(WK6_DRIVER *, PVOID, int);
WK6_LIBRARY VOID WK6_API Wk6PnPEvent(PVOID, int, PVOID, ULONG);
WK6_LIBRARY VOID Wk6Halt(PVOID, enum WKN6_BENEATH_HALT);
WK6_LIBRARY VOID Wk6Stop(PVOID);
WK6_LIBRARY VOID Wk6BeforeDrain(PVOID, BOOLEAN);
WK6_LIBRARY VOID Wk6Pause(PVOID);
WK6_LIBRARY WKN6_STATUS Wk6Restart(PVOID);

WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterMiniportDriver(PDRIVER_OBJECT,
    PUNICODE_STRING, PVOID, const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
WK6_LIBRARY VOID WK6_API NdisMDeregisterMiniportDriver(PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisSetOptionalHandlers(PVOID, const WKN6_OBJECT_HEADER *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMSetMiniportAttributes(PVOID, const WKN6_OBJECT_HEADER *);
WK6_LIBRARY WKN6_U32 WK6_API NdisGetVersion(void);
WK6_LIBRARY VOID WK6_API NdisMPauseComplete(PVOID);
WK6_LIBRARY VOID WK6_API NdisMRestartComplete(PVOID, WKN6_STATUS);
WK6_LIBRARY VOID WK6_API NdisMResetComplete(PVOID, WKN6_STATUS, BOOLEAN);
WK6_LIBRARY VOID WK6_API NdisMOidRequestComplete(PVOID, WKN6_OID_REQUEST *, WKN6_STATUS);
WK6_LIBRARY VOID WK6_API NdisMIndicateStatusEx(PVOID, const WKN6_STATUS_INDICATION *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMNetPnPEvent(PVOID, const WKN6_NET_PNP_EVENT_NOTIFICATION *);

/* Restart drains held indications or returns them on failure.
 * SettleSends retires copied sends once and marks borrowed sends aborted.
 * The route preserves borrowed storage until its SendComplete is called.
 * HaltPackets initiates withdrawal; FreePackets runs after ownership drains. */
extern VOID Wk6SendPackets(WK6_ADAPTER *, WKN_PACKET **, unsigned);
extern VOID Wk6ReturnPacket(WK6_ADAPTER *, WKN_PACKET *);
extern VOID Wk6RestartPackets(WK6_ADAPTER *, int);
extern VOID Wk6SettleSends(WK6_ADAPTER *, WKN6_STATUS);
extern VOID Wk6HaltPackets(WK6_ADAPTER *);
extern VOID Wk6FreePackets(WK6_ADAPTER *);
#ifdef WKN6_NATIVE_WIFI
/* The core's: an EAPOL send the packet path counted (Wk6wEapolIssued) has
 * completed or failed; a pairwise key waiting for it may go. */
extern VOID Wk6WifiEapolSettled(WK6_ADAPTER *);
#endif
/* Frees the driver-owned timer objects and I/O work items of a closing driver. */
WK6_LIBRARY VOID Wk6RundownAdapterAsync(WK6_ADAPTER *, KIRQL *);
extern VOID Wk6DrainDriverTimers(WK6_DRIVER *);
WK6_LIBRARY VOID WK6_API Wk6CancelSendPackets(PVOID, PVOID);
WK6_LIBRARY VOID Wk6DrainDriverObjects(WK6_DRIVER *);

#define WK6_MDL_RECORDS 4096U
#define WK6_MDL_BUCKETS 1024U
#define WK6_MDL_RECENT_FREES 64U

typedef struct WK6_MDL_RECORD {
    PMDL Mdl;
    ULONG ByteCount;
    CSHORT Flags, Size;
    USHORT Next;
} WK6_MDL_RECORD;

typedef struct WK6_MDL_TABLE {
    USHORT Bucket[WK6_MDL_BUCKETS];
    WK6_MDL_RECORD Record[WK6_MDL_RECORDS];
    PMDL RecentFree[WK6_MDL_RECENT_FREES];
    USHORT Used, Free;
    unsigned NextRecentFree;
    int Overflowed;
} WK6_MDL_TABLE;

/* The image supplies system primitives through this table. BuildMdl is
 * MmBuildMdlForNonPagedPool; PartialMdl makes a new bounded MDL using
 * IoBuildPartialMdl. DescribeMdl gives only the link and byte count when
 * its address output is NULL. With an address output it may give a null mapping. */
typedef struct WK6_KERNEL {
    PVOID (*Allocate)(size_t, WKN6_U32);
    VOID (*Free)(PVOID);
    PVOID (*AllocateMdl)(PVOID, WKN6_U32);
    VOID (*BuildMdl)(PVOID);
    VOID (*FreeMdl)(PVOID);
    int (*DescribeMdl)(PVOID, PVOID *, const WKN6_U8 **, WKN6_U32 *);
    PVOID (*PartialMdl)(PVOID, WKN6_U32, WKN6_U32);
    VOID (*LinkMdl)(PVOID, PVOID);
    KIRQL (*Irql)(void);
    WKN6_U64 (*InterruptTime)(void);
    WKN6_U64 (*SystemTime)(void);
    /* One-shot timer. Set and cancel do not deliver inline. A true cancel
     * removes the call. For each timer or work delivery the provider calls
     * Done after Run and after its last access to the lower object. */
    PVOID (*AllocateTimer)(VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID);
    VOID (*SetTimer)(PVOID, WKN6_U32);
    int (*CancelTimer)(PVOID);
    VOID (*FreeTimer)(PVOID);
    PVOID (*AllocateWorkItem)(PDEVICE_OBJECT);
    VOID (*QueueWorkItem)(PVOID, VOID (*run)(PVOID), VOID (*done)(PVOID), PVOID);
    VOID (*FreeWorkItem)(PVOID);
    /* Optional ownership tracking. PartialMdl records its built target. */
    WK6_MDL_TABLE *MdlTable;
    VOID (*ReportUnknownMdl)(PVOID);
} WK6_KERNEL;

typedef struct WK6_NB_POOL_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 PoolTag, DataSize;
} WK6_NB_POOL_PARAMETERS;

typedef struct WK6_CONFIGURATION_OBJECT {
    WKN6_OBJECT_HEADER Header;
    PVOID NdisHandle;
    WKN6_U32 Flags;
} WK6_CONFIGURATION_OBJECT;
#define WK6_CONFIG_FILTER_INSTANCE 1  /* NDIS_CONFIG_FLAG_FILTER_INSTANCE_CONFIGURATION */

typedef VOID (WK6_API *WK6_TIMER_FUNCTION)(PVOID, PVOID, PVOID, PVOID);
typedef VOID (WK6_API *WK6_WORK_FUNCTION)(PVOID, PVOID);
typedef PVOID (WK6_API *WK6_ALLOCATE_MDL)(WKN6_U32 *);
typedef VOID (WK6_API *WK6_FREE_MDL)(PVOID);
typedef struct WK6_TIMER_CHARACTERISTICS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 AllocationTag;
    WK6_TIMER_FUNCTION TimerFunction;
    PVOID FunctionContext;
} WK6_TIMER_CHARACTERISTICS;

struct WK6_DEVICE_ATTRIBUTES {
    WKN6_OBJECT_HEADER Header;
    PUNICODE_STRING DeviceName, SymbolicName;
    PDRIVER_DISPATCH *MajorFunctions;
    WKN6_U32 ExtensionSize;
    const UNICODE_STRING *DefaultSddl;
    const VOID *ClassGuid;
};

/* The library loader supplies one lower provider per image. The owning
 * route binds its NDIS 5 callbacks and kernel services before registration.
 * The kernel table lives as long as the hosted library. Pass the detected
 * VMM version on Win9x and zero on NT. */
BOOLEAN WK6_API Wk6BindLowerNames(PVOID (*lookup)(const char *));
BOOLEAN WK6_API Wk6BindRoute(const WK6_BENEATH *, const WK6_KERNEL *, ULONG vmmVersion);
PVOID WK6_API Wk6Lookup(const char *);

WK6_LIBRARY int Wk6BindNbl(const WK6_KERNEL *);
WK6_LIBRARY VOID Wk6RememberMdl(PMDL);
WK6_LIBRARY PVOID WK6_API NdisAllocateNetBufferListPool(PVOID, const WKN6_NET_BUFFER_LIST_POOL_PARAMETERS *);
WK6_LIBRARY VOID WK6_API NdisFreeNetBufferListPool(PVOID);
WK6_LIBRARY PVOID WK6_API NdisAllocateNetBufferPool(PVOID, const WK6_NB_POOL_PARAMETERS *);
WK6_LIBRARY VOID WK6_API NdisFreeNetBufferPool(PVOID);
WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateNetBufferAndNetBufferList(PVOID, WKN6_U16, WKN6_U16, PVOID, WKN6_U32, size_t);
WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateNetBufferList(PVOID, WKN6_U16, WKN6_U16);
WK6_LIBRARY WKN6_NET_BUFFER *WK6_API NdisAllocateNetBuffer(PVOID, PVOID, WKN6_U32, size_t);
WK6_LIBRARY VOID WK6_API NdisFreeNetBufferList(WKN6_NET_BUFFER_LIST *);
WK6_LIBRARY VOID WK6_API NdisFreeNetBuffer(WKN6_NET_BUFFER *);
WK6_LIBRARY PVOID WK6_API NdisAllocateMdl(PVOID, PVOID, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisFreeMdl(PVOID);
WK6_LIBRARY VOID WK6_API NdisAdvanceNetBufferDataStart(WKN6_NET_BUFFER *, WKN6_U32, BOOLEAN, WK6_FREE_MDL);
WK6_LIBRARY WKN6_STATUS WK6_API NdisRetreatNetBufferDataStart(WKN6_NET_BUFFER *, WKN6_U32, WKN6_U32, WK6_ALLOCATE_MDL);
WK6_LIBRARY VOID WK6_API NdisMIndicateReceiveNetBufferLists(PVOID, WKN6_NET_BUFFER_LIST *, WKN6_U32, WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisMSendNetBufferListsComplete(PVOID, WKN6_NET_BUFFER_LIST *, WKN6_U32);

WK6_LIBRARY WKN6_STATUS WK6_API NdisOpenConfigurationEx(const WK6_CONFIGURATION_OBJECT *, PVOID *);
/* Common-name wrappers use this reference pair around lower-provider calls. */
typedef struct WK6_CONFIGURATION {
    WKN6_U32 Signature;
    struct WK6_CONFIGURATION *Next;
    const WK6_BENEATH *Provider;
    PVOID Lower;
    unsigned References;
} WK6_CONFIGURATION;
WK6_LIBRARY WK6_CONFIGURATION *Wk6ReferenceConfiguration(PVOID);
WK6_LIBRARY VOID Wk6ReleaseConfiguration(WK6_CONFIGURATION *);
WK6_LIBRARY VOID Wk6CloseConfiguration(PVOID);
WK6_LIBRARY WKN6_STATUS Wk6AdoptConfiguration(const WK6_BENEATH *, PVOID, PVOID *);
WK6_LIBRARY PVOID WK6_API NdisAllocateMemoryWithTagPriority(PVOID, WKN6_U32, WKN6_U32, int);
WK6_LIBRARY PVOID WK6_API NdisGetDeviceReservedExtension(PDEVICE_OBJECT);
WK6_LIBRARY VOID WK6_API NdisGetSystemUpTimeEx(PLARGE_INTEGER);
WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateTimerObject(PVOID, const WK6_TIMER_CHARACTERISTICS *, PVOID *);
WK6_LIBRARY BOOLEAN WK6_API NdisSetTimerObject(PVOID, LARGE_INTEGER, LONG, PVOID);
WK6_LIBRARY BOOLEAN WK6_API NdisCancelTimerObject(PVOID);
WK6_LIBRARY VOID WK6_API NdisFreeTimerObject(PVOID);
WK6_LIBRARY PVOID WK6_API NdisAllocateIoWorkItem(PVOID);
WK6_LIBRARY VOID WK6_API NdisQueueIoWorkItem(PVOID, WK6_WORK_FUNCTION, PVOID);
WK6_LIBRARY VOID WK6_API NdisFreeIoWorkItem(PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisRegisterDeviceEx(PVOID, const WK6_DEVICE_ATTRIBUTES *, PDEVICE_OBJECT *, PVOID *);
WK6_LIBRARY VOID WK6_API NdisDeregisterDeviceEx(PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisCopyFromNetBufferToNetBuffer(WKN6_NET_BUFFER *, WKN6_U32,
    WKN6_U32, WKN6_NET_BUFFER *, WKN6_U32, WKN6_U32 *);
WK6_LIBRARY PVOID WK6_API NdisGetDataBuffer(WKN6_NET_BUFFER *, WKN6_U32, PVOID, WKN6_U32, WKN6_U32);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocatePort(PVOID, PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMFreePort(PVOID, WKN6_U32);
WK6_LIBRARY WKN6_U32 WK6_API NdisMGetBusData(PVOID, WKN6_U32, WKN6_U32, PVOID, WKN6_U32);
WK6_LIBRARY WKN6_U32 WK6_API NdisMSetBusData(PVOID, WKN6_U32, WKN6_U32, PVOID, WKN6_U32);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterScatterGatherDma(PVOID, PVOID, PVOID *);
WK6_LIBRARY VOID WK6_API NdisMDeregisterScatterGatherDma(PVOID);
/* NDIS_SCATTER_GATHER_LIST_PARAMETERS and NDIS_MSIX_CONFIG_PARAMETERS,
 * revision 1, WDK 7.1 ndis.h. Header.Size ends at the last field. */
typedef VOID (WK6_API *WK6_PROCESS_SG)(PDEVICE_OBJECT, PVOID, PSCATTER_GATHER_LIST, PVOID);
typedef struct WK6_RAW_SG_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 Flags, QueueId, SharedMemoryUsage;
    PMDL Mdl;
    PVOID CurrentVa;
    WKN6_U32 Length;
    WK6_PROCESS_SG ProcessSGListHandler;
    PVOID Context;
    PSCATTER_GATHER_LIST ScatterGatherListBuffer;
    WKN6_U32 ScatterGatherListBufferSize, ScatterGatherListBufferSizeNeeded;
} WK6_RAW_SG_PARAMETERS;
#define WK6_SIZE_RAW_SG_1 (offsetof(WK6_RAW_SG_PARAMETERS, ScatterGatherListBufferSizeNeeded) + sizeof(WKN6_U32))

typedef struct WK6_MSIX_PARAMETERS {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 ConfigOperation, TableEntry, MessageNumber;
} WK6_MSIX_PARAMETERS;
#define WK6_SIZE_MSIX_1 (offsetof(WK6_MSIX_PARAMETERS, MessageNumber) + sizeof(WKN6_U32))

typedef char WK6_RAW_SG_LAYOUT_CHECK[WK6_SIZE_RAW_SG_1 == (sizeof(PVOID) == 8 ? 72 : 48) ? 1 : -1];
typedef char WK6_MSIX_LAYOUT_CHECK[WK6_SIZE_MSIX_1 == 16 ? 1 : -1];

WK6_LIBRARY WKN6_STATUS WK6_API NdisBuildScatterGatherList(PVOID, WK6_RAW_SG_PARAMETERS *);
WK6_LIBRARY VOID WK6_API NdisFreeScatterGatherList(PVOID, PSCATTER_GATHER_LIST, BOOLEAN);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMConfigMSIXTableEntry(PVOID, const WK6_MSIX_PARAMETERS *);

WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateNetBufferSGList(PVOID, WKN6_NET_BUFFER *, PVOID, WKN6_U32, PVOID, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisMFreeNetBufferSGList(PVOID, PVOID, WKN6_NET_BUFFER *);
/* Record 0149: the NDIS 6 form (WDK 7.1 ndis.h: the unsuffixed name, the
 * scatter-gather registration's handle; NdisMAllocateSharedMemoryAsyncEx is
 * its macro there and a separate name in later kits). */
WK6_LIBRARY WKN6_STATUS WK6_API NdisMAllocateSharedMemoryAsync(PVOID, ULONG, BOOLEAN, PVOID);
#ifdef WK6_ROUTE_A_TEST
enum { WK6_IRQ_TEST_LOOKUP, WK6_IRQ_TEST_ADMIT, WK6_IRQ_TEST_INSERT,
    WK6_IRQ_TEST_SYNC, WK6_IRQ_TEST_CONNECT, WK6_IRQ_TEST_CLOSE };
void Wk6HwTestInterruptHook(void (*hook)(unsigned));
#endif
WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterInterruptEx(PVOID, PVOID, PVOID, PVOID *);
WK6_LIBRARY VOID WK6_API NdisMDeregisterInterruptEx(PVOID);
WK6_LIBRARY BOOLEAN WK6_API NdisMSynchronizeWithInterruptEx(PVOID, WKN6_U32, PVOID, PVOID);
/* Record 0112: served on route A by wkn6hw.c (WK6_PCI_HW), else stand-ins. */
WK6_LIBRARY WKN6_U32 WK6_API NdisMQueueDpc(PVOID, WKN6_U32, WKN6_U32, PVOID);
WK6_LIBRARY WKN6_U32 WK6_API NdisMRequestDpc(PVOID, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisMDirectOidRequestComplete(PVOID, WKN6_OID_REQUEST *, WKN6_STATUS);
WK6_LIBRARY ULONG_PTR WK6_API NdisMQueueDpcEx(PVOID, WKN6_U32, PVOID, PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMRegisterIoPortRange(PVOID *, PVOID, UINT, UINT);
WK6_LIBRARY VOID WK6_API NdisMDeregisterIoPortRange(PVOID, UINT, UINT, PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisMMapIoSpace(PVOID *, PVOID, PHYSICAL_ADDRESS, UINT);
WK6_LIBRARY PVOID WK6_API NdisAllocateRWLock(PVOID);
WK6_LIBRARY VOID WK6_API NdisFreeRWLock(PVOID);
WK6_LIBRARY VOID WK6_API NdisAcquireRWLockRead(PVOID, PVOID, UCHAR);
WK6_LIBRARY VOID WK6_API NdisAcquireRWLockWrite(PVOID, PVOID, UCHAR);
WK6_LIBRARY VOID WK6_API NdisReleaseRWLock(PVOID, PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetProcessorInformationEx(PVOID, PVOID, SIZE_T *);
/* Record 0119, section 4.12: a callback of the image that waits for event
 * time on the 98 family. Next is NULL while it does not wait. */
typedef struct WK6_LATER {
    struct WK6_LATER *Next;
    VOID (WK6_API *Run)(struct WK6_LATER *);
} WK6_LATER;
#ifdef WKN6_ROUTE_9X
BOOLEAN WK6_API sys9xLater(WK6_LATER *, VOID (WK6_API *)(WK6_LATER *));
BOOLEAN WK6_API sys9xLaterCancel(WK6_LATER *);
VOID Wk6CancelDeferredReceives(WK6_ADAPTER *);
#endif
#ifdef WK6_PCI_HW
WK6_LIBRARY VOID WK6_API NdisMAllocateSharedMemory(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
WK6_LIBRARY VOID WK6_API NdisMFreeSharedMemory(PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS);
BOOLEAN Wk6HwBind(PVOID (*)(const char *));
VOID Wk6HwRoute(WK6_BENEATH *);
#endif
WK6_LIBRARY VOID WK6_API NdisMIdleNotificationComplete(PVOID);
WK6_LIBRARY VOID WK6_API NdisMIdleNotificationCompleteEx(PVOID, WKN6_STATUS);
WK6_LIBRARY VOID WK6_API NdisMResetMiniport(PVOID);
NTSTATUS WK6_API NdisConvertNdisStatusToNtStatus(WKN6_STATUS);
WKN6_STATUS WK6_API NdisConvertNtStatusToNdisStatus(NTSTATUS);
WK6_LIBRARY VOID WK6_API NdisMIdleNotificationConfirm(PVOID, WKN6_U32);

/* Record 0119, processor-counts amendment */
typedef VOID (WK6_API *WK6_PROCESSOR_COUNTS)(PULONG, PULONG, PULONG);
WK6_LIBRARY ULONG Wk6CountsProcessorIndex(void);
WK6_LIBRARY VOID Wk6ReadProcessorCounts(WK6_PROCESSOR_COUNTS, ULONG, PULONG, PULONG, PULONG);
#ifndef WK6_EMBEDDED
VOID Wk6BindProcessorCounts(WK6_PROCESSOR_COUNTS, ULONG);
VOID WK6_API NdisGetCurrentProcessorCounts(PULONG, PULONG, PULONG);
#endif
/* Record 0119, easy-names amendment: miniport-callable NDIS 6 names over the layer's
 * own state (WDK 7.1 ndis.h). PROCESSOR_NUMBER (four bytes, returned in EAX
 * or RAX and passed in one stack slot or register) is carried as a ULONG:
 * Group in the low word, Number in the third byte. */
#define WK6_PROCESSOR_NUMBER(group, number) ((ULONG)(USHORT)(group) | ((ULONG)(UCHAR)(number) << 16))
/* The processors the route sees, numbered from 0 without gaps in group 0,
 * and where processor i sits (wkn6hw.c; one processor without it). The
 * summary: vendor, packages, cores, cores per package, threads per core. */
WK6_LIBRARY ULONG Wk6CpuCount(void);
WK6_LIBRARY ULONG Wk6CpuIndex(void);
WK6_LIBRARY VOID Wk6CpuPlace(ULONG, ULONG *, ULONG *, ULONG *);
WK6_LIBRARY VOID Wk6CpuSummary(ULONG *);
/* An NDIS_TIMER (KTIMER then KDPC) armed with a period through the
 * kernel's KeSetTimerEx where the route found it; FALSE where it did not. */
WK6_LIBRARY BOOLEAN Wk6SetPeriodicKernelTimer(PVOID, UINT);
WK6_LIBRARY USHORT WK6_API NdisActiveGroupCount(void);
WK6_LIBRARY USHORT WK6_API NdisMaxGroupCount(void);
WK6_LIBRARY ULONG WK6_API NdisGroupMaxProcessorCount(USHORT);
WK6_LIBRARY ULONG WK6_API NdisGroupActiveProcessorCount(USHORT);
WK6_LIBRARY KAFFINITY WK6_API NdisGroupActiveProcessorMask(USHORT);
WK6_LIBRARY ULONG WK6_API NdisSystemActiveProcessorCount(KAFFINITY *);
WK6_LIBRARY ULONG WK6_API NdisCurrentGroupAndProcessor(void);
WK6_LIBRARY ULONG WK6_API NdisCurrentProcessorIndex(void);
WK6_LIBRARY ULONG WK6_API NdisProcessorNumberToIndex(ULONG);
WK6_LIBRARY NTSTATUS WK6_API NdisProcessorIndexToNumber(ULONG, ULONG *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetProcessorInformation(PVOID);
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetRssProcessorInformation(PVOID, PVOID, SIZE_T *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisGetHypervisorInfo(PVOID);
WK6_LIBRARY VOID WK6_API NdisFreeMemoryWithTagPriority(PVOID, PVOID, WKN6_U32);
WK6_LIBRARY BOOLEAN WK6_API NdisSetCoalescableTimerObject(PVOID, LARGE_INTEGER, LONG, PVOID, ULONG);
WK6_LIBRARY PVOID WK6_API NdisGetPoolFromNetBufferList(WKN6_NET_BUFFER_LIST *);
WK6_LIBRARY PVOID WK6_API NdisGetPoolFromNetBuffer(WKN6_NET_BUFFER *);
WK6_LIBRARY UCHAR WK6_API NdisGetNetBufferListProtocolId(WKN6_NET_BUFFER_LIST *);

/* Record 0119, list, buffer and object helpers (WDK 7.1 ndis.h). */
typedef struct WK6_GENERIC_OBJECT {
    WKN6_OBJECT_HEADER Header;
    PVOID Caller;
    PVOID CallersCaller;
    PDRIVER_OBJECT DriverObject;
} WK6_GENERIC_OBJECT;

WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateNetBufferListContext(WKN6_NET_BUFFER_LIST *,
    WKN6_U16, WKN6_U16, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisFreeNetBufferListContext(WKN6_NET_BUFFER_LIST *, WKN6_U16);
WK6_LIBRARY WKN6_NET_BUFFER *WK6_API NdisAllocateNetBufferMdlAndData(PVOID);
WK6_LIBRARY VOID WK6_API NdisCopySendNetBufferListInfo(WKN6_NET_BUFFER_LIST *,
    WKN6_NET_BUFFER_LIST *);
WK6_LIBRARY VOID WK6_API NdisCopyReceiveNetBufferListInfo(WKN6_NET_BUFFER_LIST *,
    WKN6_NET_BUFFER_LIST *);
WK6_LIBRARY WKN6_STATUS WK6_API NdisAllocateCloneOidRequest(PVOID, WKN6_OID_REQUEST *,
    WKN6_U32, WKN6_OID_REQUEST **);
WK6_LIBRARY VOID WK6_API NdisFreeCloneOidRequest(PVOID, WKN6_OID_REQUEST *);
WK6_LIBRARY WK6_GENERIC_OBJECT *WK6_API NdisAllocateGenericObject(PDRIVER_OBJECT,
    WKN6_U32, WKN6_U16);
WK6_LIBRARY VOID WK6_API NdisFreeGenericObject(WK6_GENERIC_OBJECT *);
WK6_LIBRARY PVOID WK6_API NdisGetPacketFromNetBufferList(PVOID, WKN6_NET_BUFFER_LIST *);
WK6_LIBRARY ULONG WK6_API NdisQueryNetBufferPhysicalCount(WKN6_NET_BUFFER *);
WK6_LIBRARY VOID WK6_API NdisAdjustNetBufferCurrentMdl(WKN6_NET_BUFFER *);

#define WK6_CLONE_USE_ORIGINAL_MDLS 2U /* WDK 7.1 NDIS_CLONE_FLAGS_USE_ORIGINAL_MDLS */
WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateCloneNetBufferList(
    WKN6_NET_BUFFER_LIST *, PVOID, PVOID, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisFreeCloneNetBufferList(WKN6_NET_BUFFER_LIST *, WKN6_U32);
WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateFragmentNetBufferList(
    WKN6_NET_BUFFER_LIST *, PVOID, PVOID, WKN6_U32, WKN6_U32, WKN6_U32, WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisFreeFragmentNetBufferList(WKN6_NET_BUFFER_LIST *, WKN6_U32, WKN6_U32);
WK6_LIBRARY WKN6_NET_BUFFER_LIST *WK6_API NdisAllocateReassembledNetBufferList(
    WKN6_NET_BUFFER_LIST *, PVOID, WKN6_U32, WKN6_U32, WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisFreeReassembledNetBufferList(WKN6_NET_BUFFER_LIST *, WKN6_U32, WKN6_U32);
WK6_LIBRARY VOID WK6_API NdisAdvanceNetBufferListDataStart(WKN6_NET_BUFFER_LIST *, WKN6_U32,
    BOOLEAN, WK6_FREE_MDL);
WK6_LIBRARY WKN6_STATUS WK6_API NdisRetreatNetBufferListDataStart(WKN6_NET_BUFFER_LIST *, WKN6_U32,
    WKN6_U32, WK6_ALLOCATE_MDL, WK6_FREE_MDL);

#endif
