/*
 * rdckmdfdma.h - Windows 8 version 3 DMA declarations for the WDK 7.1 build.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#define DEVICE_DESCRIPTION_VERSION3 3
#define DMA_TRANSFER_INFO_VERSION1 1
#define DMA_TRANSFER_CONTEXT_SIZE_V1 64
#define DMA_SYNCHRONOUS_CALLBACK 1

typedef enum _DMA_COMPLETION_STATUS {
    DmaComplete, DmaAborted, DmaError, DmaCancelled
} DMA_COMPLETION_STATUS;

typedef VOID NTAPI DMA_COMPLETION_ROUTINE(PDMA_ADAPTER, PDEVICE_OBJECT, PVOID,
                                          DMA_COMPLETION_STATUS);
typedef DMA_COMPLETION_ROUTINE *PDMA_COMPLETION_ROUTINE;

/* DEVICE_DESCRIPTION version 3 extends the WDK 7.1 layout at its tail. */
typedef struct _RDC_DEVICE_DESCRIPTION_V3 {
    ULONG Version;
    BOOLEAN Master, ScatterGather, DemandMode, AutoInitialize;
    BOOLEAN Dma32BitAddresses, IgnoreCount, Reserved1, Dma64BitAddresses;
    ULONG BusNumber, DmaChannel;
    INTERFACE_TYPE InterfaceType;
    DMA_WIDTH DmaWidth;
    DMA_SPEED DmaSpeed;
    ULONG MaximumLength, DmaPort;
    ULONG DmaAddressWidth, DmaControllerInstance, DmaRequestLine;
    PHYSICAL_ADDRESS DeviceAddress;
} RDC_DEVICE_DESCRIPTION_V3, *PRDC_DEVICE_DESCRIPTION_V3;

C_ASSERT(FIELD_OFFSET(RDC_DEVICE_DESCRIPTION_V3, DmaAddressWidth) ==
         sizeof(DEVICE_DESCRIPTION));

typedef struct _DMA_TRANSFER_INFO {
    ULONG Version;
    struct {
        ULONG MapRegisterCount;
        ULONG ScatterGatherElementCount;
        ULONG ScatterGatherListSize;
    } V1;
} DMA_TRANSFER_INFO, *PDMA_TRANSFER_INFO;

/* The original table is the prefix. Unused slots retain their ABI positions. */
typedef struct _RDC_DMA_OPERATIONS_V3 {
    DMA_OPERATIONS V2;
    PVOID GetDmaAdapterInfoSlot;
    NTSTATUS (NTAPI *GetDmaTransferInfo)(PDMA_ADAPTER, PMDL, ULONGLONG, ULONG,
                                        BOOLEAN, PDMA_TRANSFER_INFO);
    NTSTATUS (NTAPI *InitializeDmaTransferContext)(PDMA_ADAPTER, PVOID);
    PVOID AllocateCommonBufferExSlot;
    NTSTATUS (NTAPI *AllocateAdapterChannelEx)(PDMA_ADAPTER, PDEVICE_OBJECT,
        PVOID, ULONG, ULONG, PDRIVER_CONTROL, PVOID, PVOID *);
    PVOID ConfigureAdapterChannelSlot;
    BOOLEAN (NTAPI *CancelAdapterChannel)(PDMA_ADAPTER, PDEVICE_OBJECT, PVOID);
    NTSTATUS (NTAPI *MapTransferEx)(PDMA_ADAPTER, PMDL, PVOID, ULONGLONG, ULONG,
        PULONG, BOOLEAN, PSCATTER_GATHER_LIST, ULONG, PDMA_COMPLETION_ROUTINE,
        PVOID);
    NTSTATUS (NTAPI *GetScatterGatherListEx)(PDMA_ADAPTER, PDEVICE_OBJECT,
        PVOID, PMDL, ULONGLONG, ULONG, ULONG, PDRIVER_LIST_CONTROL, PVOID,
        BOOLEAN, PDMA_COMPLETION_ROUTINE, PVOID, PSCATTER_GATHER_LIST *);
    NTSTATUS (NTAPI *BuildScatterGatherListEx)(PDMA_ADAPTER, PDEVICE_OBJECT,
        PVOID, PMDL, ULONGLONG, ULONG, ULONG, PDRIVER_LIST_CONTROL, PVOID,
        BOOLEAN, PVOID, ULONG, PDMA_COMPLETION_ROUTINE, PVOID, PVOID);
    NTSTATUS (NTAPI *FlushAdapterBuffersEx)(PDMA_ADAPTER, PMDL, PVOID,
        ULONGLONG, ULONG, BOOLEAN);
    VOID (NTAPI *FreeAdapterObject)(PDMA_ADAPTER, IO_ALLOCATION_ACTION);
    NTSTATUS (NTAPI *CancelMappedTransfer)(PDMA_ADAPTER, PVOID);
} RDC_DMA_OPERATIONS_V3, *PRDC_DMA_OPERATIONS_V3;

C_ASSERT(FIELD_OFFSET(RDC_DEVICE_DESCRIPTION_V3, DeviceAddress) == 56);
#ifdef _WIN64
C_ASSERT(FIELD_OFFSET(RDC_DMA_OPERATIONS_V3, GetDmaTransferInfo) == 136);
C_ASSERT(FIELD_OFFSET(RDC_DMA_OPERATIONS_V3, CancelMappedTransfer) == 224);
#else
C_ASSERT(FIELD_OFFSET(RDC_DMA_OPERATIONS_V3, GetDmaTransferInfo) == 68);
C_ASSERT(FIELD_OFFSET(RDC_DMA_OPERATIONS_V3, CancelMappedTransfer) == 112);
#endif

#define RDC_DMA_OPERATIONS(operations) ((PRDC_DMA_OPERATIONS_V3)(operations))

#define DEVICE_DESCRIPTION RDC_DEVICE_DESCRIPTION_V3
#define PDEVICE_DESCRIPTION PRDC_DEVICE_DESCRIPTION_V3
#define IoGetDmaAdapter(device, description, registers) \
    IoGetDmaAdapter(device, (struct _DEVICE_DESCRIPTION *)(description), registers)
