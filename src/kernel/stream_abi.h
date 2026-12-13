/* The stream class interface between STREAM.SYS and its minidrivers, declared
 * here in this project's own names (design record 0033): the request block,
 * the stream object, the initialization data, the stream descriptor's two
 * parts, the configuration information, the property and intersection
 * descriptors, the request codes, the notification types and the
 * priorities. Facts of layout and value taken from the Windows 2000 DDK's
 * inc/ddk/wdm/strmini.h (docs/references/README.md, "The stream class");
 * nothing of it is copied. Each name is the DDK's with WKS_ in front, the
 * fields keep the DDK's names. src/kernel/stream_layout.c checks, when the
 * image is built, that every offset and size here is the DDK's on i386.
 *
 * The includer gives the NT base types (ULONG, PVOID, NTSTATUS, BOOLEAN,
 * LONGLONG): ntddk.h in the image, qa/stream_host/wks_types.h on the build
 * host, where pointers may be wider and only the logic is read.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_STREAM_ABI_H
#define WINWDM_STREAM_ABI_H

#ifndef WKS_STREAMAPI
#define WKS_STREAMAPI __stdcall
#endif

struct WKS_SRB;
typedef VOID (WKS_STREAMAPI *WKS_SRB_ROUTINE)(struct WKS_SRB *Srb);
typedef VOID (WKS_STREAMAPI *WKS_CONTEXT_ROUTINE)(PVOID Context);
typedef BOOLEAN (WKS_STREAMAPI *WKS_INTERRUPT_ROUTINE)(PVOID DeviceExtension);

typedef struct WKS_CLOCK_OBJECT {
    PVOID HwClockFunction;
    ULONG ClockSupportFlags;
    ULONG Reserved[2];
} WKS_CLOCK_OBJECT;

typedef struct WKS_STREAM_OBJECT {
    ULONG SizeOfThisPacket;
    ULONG StreamNumber;
    PVOID HwStreamExtension;
    WKS_SRB_ROUTINE ReceiveDataPacket;
    WKS_SRB_ROUTINE ReceiveControlPacket;
    WKS_CLOCK_OBJECT HwClockObject;
    BOOLEAN Dma;
    BOOLEAN Pio;
    PVOID HwDeviceExtension;
    ULONG StreamHeaderMediaSpecific;
    ULONG StreamHeaderWorkspace;
    BOOLEAN Allocator;
    PVOID HwEventRoutine;
    ULONG Reserved[2];
} WKS_STREAM_OBJECT;

/* CommandData: one pointer or one 32-bit value (a state, a power state). */
typedef union WKS_COMMAND_DATA {
    PVOID Pointer;
    ULONG Value;
    PVOID OpenFormat;
} WKS_COMMAND_DATA;

typedef struct WKS_SCATTER_GATHER {
    LONGLONG PhysicalAddress;
    ULONG Length;
} WKS_SCATTER_GATHER;

#define WKS_DMA_REQUEST_EXTENSION 0
#define WKS_DMA_COMMON_BUFFER     1
#define WKS_DMA_SRB_DATA          2

typedef struct WKS_SRB {
    ULONG SizeOfThisPacket;
    ULONG Command;                  /* SRB_COMMAND, an enumeration: 4 bytes */
    NTSTATUS Status;
    WKS_STREAM_OBJECT *StreamObject;
    PVOID HwDeviceExtension;
    PVOID SRBExtension;
    WKS_COMMAND_DATA CommandData;
    ULONG NumberOfBuffers;
    ULONG TimeoutCounter;
    ULONG TimeoutOriginal;
    struct WKS_SRB *NextSRB;
    PVOID Irp;
    ULONG Flags;
    PVOID HwInstanceExtension;
    ULONG NumberOfBytesToTransfer;  /* also ActualBytesTransferred: one union */
    WKS_SCATTER_GATHER *ScatterGatherBuffer;
    ULONG NumberOfPhysicalPages;
    ULONG NumberOfScatterGatherElements;
    ULONG Reserved[1];
} WKS_SRB;

typedef struct WKS_INIT_DATA {
    ULONG HwInitializationDataSize;
    WKS_INTERRUPT_ROUTINE HwInterrupt;
    WKS_SRB_ROUTINE HwReceivePacket;
    WKS_SRB_ROUTINE HwCancelPacket;
    WKS_SRB_ROUTINE HwRequestTimeoutHandler;
    ULONG DeviceExtensionSize;
    ULONG PerRequestExtensionSize;
    ULONG PerStreamExtensionSize;
    ULONG FilterInstanceExtensionSize;
    BOOLEAN BusMasterDMA;
    BOOLEAN Dma24BitAddresses;
    ULONG BufferAlignment;
    BOOLEAN TurnOffSynchronization;
    ULONG DmaBufferSize;
    ULONG Reserved[2];
} WKS_INIT_DATA;

/* The part of HW_INITIALIZATION_DATA a minidriver must give: up to and with
 * DmaBufferSize (record 0033, section 3.2). */
#define WKS_INIT_DATA_MINIMUM (sizeof(WKS_INIT_DATA) - 2 * sizeof(ULONG))

typedef struct WKS_STREAM_HEADER {
    ULONG NumberOfStreams;
    ULONG SizeOfHwStreamInformation;
    ULONG NumDevPropArrayEntries;
    PVOID DevicePropertiesArray;    /* PKSPROPERTY_SET */
    ULONG NumDevEventArrayEntries;
    PVOID DeviceEventsArray;
    PVOID Topology;                 /* PKSTOPOLOGY */
    PVOID DeviceEventRoutine;
    ULONG Reserved[2];
} WKS_STREAM_HEADER;

typedef struct WKS_STREAM_INFORMATION {
    ULONG NumberOfPossibleInstances;
    ULONG DataFlow;                 /* KSPIN_DATAFLOW */
    BOOLEAN DataAccessible;
    ULONG NumberOfFormatArrayEntries;
    PVOID *StreamFormatsArray;      /* PKSDATARANGE *, the DDK's PKSDATAFORMAT * */
    PVOID ClassReserved[4];
    ULONG NumStreamPropArrayEntries;
    PVOID StreamPropertiesArray;
    ULONG NumStreamEventArrayEntries;
    PVOID StreamEventsArray;
    PVOID Category;                 /* GUID * */
    PVOID Name;
    ULONG MediumsCount;
    const VOID *Mediums;            /* const KSPIN_MEDIUM * */
    BOOLEAN BridgeStream;
    ULONG Reserved[2];
} WKS_STREAM_INFORMATION;

typedef struct WKS_STREAM_DESCRIPTOR {
    WKS_STREAM_HEADER StreamHeader;
    WKS_STREAM_INFORMATION StreamInfo;
} WKS_STREAM_DESCRIPTOR;

typedef struct WKS_ACCESS_RANGE {
    LONGLONG RangeStart;            /* PHYSICAL_ADDRESS */
    ULONG RangeLength;
    BOOLEAN RangeInMemory;
    ULONG Reserved;
} WKS_ACCESS_RANGE;

typedef struct WKS_PORT_CONFIGURATION {
    ULONG SizeOfThisPacket;
    PVOID HwDeviceExtension;
    PVOID ClassDeviceObject;
    PVOID PhysicalDeviceObject;
    ULONG SystemIoBusNumber;
    ULONG AdapterInterfaceType;     /* INTERFACE_TYPE */
    ULONG BusInterruptLevel;
    ULONG BusInterruptVector;
    ULONG InterruptMode;            /* KINTERRUPT_MODE */
    ULONG DmaChannel;
    ULONG NumberOfAccessRanges;
    WKS_ACCESS_RANGE *AccessRanges;
    ULONG StreamDescriptorSize;
    PVOID Irp;
    PVOID InterruptObject;
    PVOID DmaAdapterObject;
    PVOID RealPhysicalDeviceObject;
    ULONG Reserved[1];
} WKS_PORT_CONFIGURATION;

typedef struct WKS_PROPERTY_DESCRIPTOR {
    PVOID Property;                 /* PKSPROPERTY */
    ULONG PropertySetID;
    PVOID PropertyInfo;
    ULONG PropertyInputSize;
    ULONG PropertyOutputSize;
} WKS_PROPERTY_DESCRIPTOR;

typedef struct WKS_INTERSECT_INFO {
    ULONG StreamNumber;
    PVOID DataRange;                /* PKSDATARANGE */
    PVOID DataFormatBuffer;
    ULONG SizeOfDataFormatBuffer;
} WKS_INTERSECT_INFO;

/* SRB_COMMAND. */
#define WKS_SRB_READ_DATA                0x000
#define WKS_SRB_WRITE_DATA               0x001
#define WKS_SRB_GET_STREAM_STATE         0x002
#define WKS_SRB_SET_STREAM_STATE         0x003
#define WKS_SRB_SET_STREAM_PROPERTY      0x004
#define WKS_SRB_GET_STREAM_PROPERTY      0x005
#define WKS_SRB_UNKNOWN_STREAM_COMMAND   0x008
#define WKS_SRB_PROPOSE_DATA_FORMAT      0x00A
#define WKS_SRB_SET_DATA_FORMAT          0x00D
#define WKS_SRB_GET_DATA_FORMAT          0x00E
#define WKS_SRB_GET_STREAM_INFO          0x100
#define WKS_SRB_OPEN_STREAM              0x101
#define WKS_SRB_CLOSE_STREAM             0x102
#define WKS_SRB_OPEN_DEVICE_INSTANCE     0x103
#define WKS_SRB_CLOSE_DEVICE_INSTANCE    0x104
#define WKS_SRB_GET_DEVICE_PROPERTY      0x105
#define WKS_SRB_SET_DEVICE_PROPERTY      0x106
#define WKS_SRB_INITIALIZE_DEVICE        0x107
#define WKS_SRB_CHANGE_POWER_STATE       0x108
#define WKS_SRB_UNINITIALIZE_DEVICE      0x109
#define WKS_SRB_UNKNOWN_DEVICE_COMMAND   0x10A
#define WKS_SRB_GET_DATA_INTERSECTION    0x10C
#define WKS_SRB_INITIALIZATION_COMPLETE  0x10D
#define WKS_SRB_SURPRISE_REMOVAL         0x10E

/* SRB flags. */
#define WKS_SRB_HW_FLAGS_DATA_TRANSFER   0x00000001
#define WKS_SRB_HW_FLAGS_STREAM_REQUEST  0x00000002

/* STREAM_MINIDRIVER_STREAM_NOTIFICATION_TYPE. */
#define WKS_ReadyForNextStreamDataRequest     0
#define WKS_ReadyForNextStreamControlRequest  1
#define WKS_HardwareStarved                   2
#define WKS_StreamRequestComplete             3
#define WKS_SignalMultipleStreamEvents        4
#define WKS_SignalStreamEvent                 5
#define WKS_DeleteStreamEvent                 6

/* STREAM_MINIDRIVER_DEVICE_NOTIFICATION_TYPE. */
#define WKS_ReadyForNextDeviceRequest         0
#define WKS_DeviceRequestComplete             1
#define WKS_SignalMultipleDeviceEvents        2
#define WKS_SignalDeviceEvent                 3
#define WKS_DeleteDeviceEvent                 4

/* STREAM_PRIORITY. */
#define WKS_PRIORITY_HIGH       0
#define WKS_PRIORITY_DISPATCH   1
#define WKS_PRIORITY_LOW        2
#define WKS_PRIORITY_LOW_TO_HIGH 3

#endif
