/* PE companion writer for installer/wkn51probe.py's NDIS 5 form (record 0148).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* qa/hostctl_ndis5_probe_test.py holds each table to the names
 * wkn51probe.py reads from ndis/wkn51.c, and the companion to its bytes. */

/* The untagged E("...") names of ndis/wkn51.c: the stub serves them. */
static const char *const hcN5Local[] = {
    "NdisAllocateFromBlockPool",
    "NdisAllocateMemory",
    "NdisAllocateMemoryWithTag",
    "NdisCancelSendPackets",
    "NdisCancelTimer",
    "NdisCopyFromPacketToPacketSafe",
    "NdisCreateBlockPool",
    "NdisDestroyBlockPool",
    "NdisFreeMemory",
    "NdisFreeToBlockPool",
    "NdisGeneratePartialCancelId",
    "NdisGetFirstBufferFromPacketSafe",
    "NdisGetPacketCancelId",
    "NdisGetPoolFromPacket",
    "NdisGetRoutineAddress",
    "NdisGetSharedDataAlignment",
    "NdisGetVersion",
    "NdisIMGetCurrentPacketStack",
    "NdisIMNotifyPnPEvent",
    "NdisMAllocateSharedMemory",
    "NdisMCancelTimer",
    "NdisMDeregisterAdapterShutdownHandler",
    "NdisMFreeSharedMemory",
    "NdisMGetDmaAlignment",
    "NdisMIndicateStatus",
    "NdisMInitializeTimer",
    "NdisMQueryInformationComplete",
    "NdisMRegisterAdapterShutdownHandler",
    "NdisMRegisterMiniport",
    "NdisMRegisterUnloadHandler",
    "NdisMSendComplete",
    "NdisMSetAttributes",
    "NdisMSetAttributesEx",
    "NdisMSetInformationComplete",
    "NdisMSetPeriodicTimer",
    "NdisMSetTimer",
    "NdisPacketSize",
    "NdisQueryPendingIOCount",
    "NdisSend",
    "NdisSetPacketCancelId",
    "NdisSetPacketStatus",
    "NdisSetTimer",
    "NdisSetTimerEx",
    "USBD_CreateConfigurationRequest",
    "USBD_CreateConfigurationRequestEx",
    "WkN51PrepareSend",
    "WkN51ReleaseSend",
    "_USBD_CreateConfigurationRequestEx@8",
    NULL
};

/* The E("...") names tagged se: native providers on 98 SE, served on Me
 * (the FDDI filter library, record 0044, section 3.3.4). */
static const char *const hcN5SeLocal[] = {
    "FddiChangeFilterLongAddresses",
    "FddiChangeFilterShortAddresses",
    "FddiCreateFilter",
    "FddiDeleteFilter",
    "FddiDeleteFilterOpenAdapter",
    "FddiFilterAdjust",
    "FddiFilterDprIndicateReceive",
    "FddiFilterDprIndicateReceiveComplete",
    "FddiFilterIndicateReceive",
    "FddiFilterIndicateReceiveComplete",
    "FddiNoteFilterOpenAdapter",
    "FddiNumberOfOpenFilterLongAddresses",
    "FddiNumberOfOpenFilterShortAddresses",
    "FddiQueryGlobalFilterLongAddresses",
    "FddiQueryGlobalFilterShortAddresses",
    "FddiQueryOpenFilterLongAddresses",
    "FddiQueryOpenFilterShortAddresses",
    "FddiShouldAddressLoopBack",
    NULL
};

/* The E("...") names tagged me: served on 98 SE, native providers on Me. */
static const char *const hcN5MeLocal[] = {
    "NdisClGetProtocolVcContextFromTapiCallId",
    "NdisGetCurrentProcessorCounts",
    "NdisIMCancelInitializeDeviceInstance",
    "NdisIMCopySendPerPacketInfo",
    "NdisInitializeString",
    "NdisMCmRequest",
    "NdisMQueryAdapterInstanceName",
    "NdisQueryBindInstanceName",
    "NdisQueryBufferSafe",
    NULL
};

/* The K("...") kernel names the stub answers itself (Wk51Kernel). */
static const char *const hcN5Kernel[] = {
    "ExFreePoolWithTag",
    "InterlockedPopEntrySList",
    "InterlockedPushEntrySList",
    "IoCsqInitialize",
    "IoCsqInsertIrp",
    "IoCsqRemoveIrp",
    "IoCsqRemoveNextIrp",
    "IoReuseIrp",
    "IoWMIOpenBlock",
    "IoWMIQueryAllData",
    "KeDeregisterBugCheckReasonCallback",
    "KeRegisterBugCheckReasonCallback",
    "WmiQueryTraceInformation",
    "WmiTraceMessage",
    "ZwQuerySystemInformation",
    "_aulldvrm",
    "_chkstk",
    "_vsnwprintf",
    NULL
};

/* The M("...") names the translation resolves for an NT-form image (record 0129). */
static const char *const hcN5Mdl[] = {
    "IoFreeMdl",
    "MmMapLockedPages",
    "MmMapLockedPagesSpecifyCache",
    "MmUnmapLockedPages",
    "NdisAdjustBufferLength",
    "NdisAllocateBuffer",
    "NdisAllocateBufferPool",
    "NdisAllocatePacket",
    "NdisAllocatePacketPool",
    "NdisAllocatePacketPoolEx",
    "NdisBufferLength",
    "NdisBufferVirtualAddress",
    "NdisBufferVirtualAddressSafe",
    "NdisCopyFromPacketToPacket",
    "NdisCopyFromPacketToPacketSafe",
    "NdisDprAllocatePacket",
    "NdisDprAllocatePacketNonInterlocked",
    "NdisDprFreePacket",
    "NdisDprFreePacketNonInterlocked",
    "NdisFreeBuffer",
    "NdisFreeBufferPool",
    "NdisFreePacket",
    "NdisFreePacketPool",
    "NdisGetFirstBufferFromPacket",
    "NdisGetFirstBufferFromPacketSafe",
    "NdisMCompleteBufferPhysicalMapping",
    "NdisMFreeMapRegisters",
    "NdisMIndicateReceivePacket",
    "NdisMInitializeScatterGatherDma",
    "NdisMResetComplete",
    "NdisMStartBufferPhysicalMapping",
    "NdisMTransferDataComplete",
    "NdisQueryBuffer",
    "NdisQueryBufferOffset",
    "NdisQueryBufferSafe",
    "NdisUnchainBufferAtBack",
    "NdisUnchainBufferAtFront",
    NULL
};
/* WKN51R.SYS uses these cells even when the carried miniport imports none
 * (wkn51probe.py, NDIS5_SHARED_PROVIDERS). */
static const char *const hcN5Shared[] = {
    "MmAllocateContiguousMemory",
    "MmFreeContiguousMemory",
    "MmGetPhysicalAddress",
    NULL
};

/* The rows wkn51probe.py's required_imports keeps for ME (the Me form keeps
 * the Me-only native providers), then its shared providers. */
static unsigned char *HcNdis5Companion(const unsigned char *driver, unsigned long length,
                                     const char *leaf, int me, unsigned long *size,
                                     const char **why)
{
    HcN6Import *rows = NULL, *grown;
    HcN5Walk walk;
    unsigned count = 0, from, to, i;
    unsigned char *result = NULL;
    memset(&walk, 0, sizeof(walk));
    walk.local = hcN5Local;
    walk.meLocal = hcN5MeLocal;
    walk.seLocal = hcN5SeLocal;
    walk.kernel = hcN5Kernel;
    walk.me = me;
    for (i = 0; hcN5Mdl[i]; ++i) ;
    walk.slack = i;
    *why = "carried driver image exceeds 16 MiB";
    if (length > HC_N6_IMAGE_CAP) return NULL;
    *why = hcN6Imports(driver, length, &rows, &count, &walk);
    if (*why) goto done;
    /* Record 0129's NT-form signature selects the translation names. */
    if (walk.allocate && walk.ioFree && !walk.nativeFree) {
        for (from = to = 0; from < count; ++from)
            if (rows[from].moduleLength != 8 || memcmp(rows[from].key, "ndis.sys", 8) ||
                !hcN6Listed(rows[from].key + 9, hcN5Mdl)) rows[to++] = rows[from];
        count = to;
    }
    /* The shared rows, and the two export slots hcN6Write adds. */
    *why = "cannot allocate the companion tables";
    grown = (HcN6Import *)malloc((count + 3 + 2) * sizeof(*grown));
    if (!grown) goto done;
    if (count) memcpy(grown, rows, count * sizeof(*grown));
    free(rows);
    rows = grown;
    for (i = 0; hcN5Shared[i]; ++i) {
        HcN6Import *row = &rows[count++];
        memset(row, 0, sizeof(*row));
        row->moduleLength = 12;
        memcpy(row->key, "ntoskrnl.exe!", 13);
        strcpy(row->key + 13, hcN5Shared[i]);
    }
    count = hcN6Unique(rows, count);
    *why = "too many native imports";
    if (count > 65533) goto done;
    result = hcN6Write(rows, count, leaf, driver, length, size);
    *why = result ? NULL : "cannot build the companion";
done:
    free(rows);
    return result;
}
