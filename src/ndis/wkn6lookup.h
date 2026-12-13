/* Provider selection for the NT and VMM import linkers, record 0085, 3.8a.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6_LOOKUP_H
#define WINWDM_WKN6_LOOKUP_H

#include "../include/wkn6imports.h"

typedef void *(*WK6_NAME_LOOKUP)(const char *);

/* PE32 directory entries and strings must stay inside the mapped image. */
static __inline unsigned long Wk6ImportSlots(unsigned long bytes, unsigned long rva,
    unsigned long size, unsigned long stride)
{
    if (!rva || rva >= bytes || size > bytes - rva) return 0;
    return size / stride;
}

static __inline int Wk6ImportString(const unsigned char *image, unsigned long bytes,
    unsigned long rva, unsigned long prefix)
{
    if (rva >= bytes || prefix >= bytes - rva) return 0;
    for (rva += prefix; rva < bytes; ++rva) if (!image[rva]) return 1;
    return 0;
}

/* PE32 lookup thunks are four bytes, including in the 64-bit host test.
 * Scan the original names before the linker overwrites a shared IAT. */
static __inline int Wk6ImportsRegistration(const unsigned char *image,
    unsigned long bytes, unsigned long thunks)
{
    while (thunks <= bytes && bytes - thunks >= 4) {
        const unsigned char *entry = image + thunks;
        unsigned long rva = (unsigned long)entry[0] | ((unsigned long)entry[1] << 8) |
            ((unsigned long)entry[2] << 16) | ((unsigned long)entry[3] << 24);
        if (!rva) break;
        if (!(rva & 0x80000000UL) && rva <= bytes && bytes - rva >= 2 &&
            Wk6IsRegistrationName((const char *)image + rva + 2, bytes - rva - 2))
            return 1;
        thunks += 4;
    }
    return 0;
}

static __inline void *Wk6LookupForImage(WK6_NAME_LOOKUP upper,
    WK6_NAME_LOOKUP lower, const char *name)
{
    /* Only names with provider-independent arguments may bypass the layer.
     * In particular, NdisGetRoutineAddress could expose unwrapped names. */
    static const char *const compatible[] = {
        "NdisAcquireReadWriteLock", "NdisAllocateMemoryWithTag",
        "NdisAnsiStringToUnicodeString", "NdisCloseFile",
        "NdisCompareAnsiString", "NdisCompareUnicodeString",
        "NdisFreeMemory", "NdisGetCurrentSystemTime", "NdisGetSystemUpTime",
        "NdisInitializeEvent", "NdisInitializeReadWriteLock", "NdisInitializeString",
        "NdisMSleep", "NdisMapFile", "NdisOpenFile", "NdisReleaseReadWriteLock",
        "NdisResetEvent", "NdisSetEvent", "NdisSystemProcessorCount",
        "NdisUnicodeStringToAnsiString", "NdisUnmapFile", "NdisUpcaseUnicodeString",
        "NdisWaitEvent",
        "NdisAcquireSpinLock", "NdisAllocateSpinLock",
        "NdisDprAcquireSpinLock", "NdisDprReleaseSpinLock",
        "NdisFreeSpinLock", "NdisReleaseSpinLock",
        "NdisAllocateMemory", "NdisCancelTimer", "NdisEqualString",
        "NdisInitAnsiString", "NdisInitUnicodeString", "NdisInitializeTimer",
        "NdisMSetTimer",
        "NdisDprAcquireReadWriteLock", "NdisDprReleaseReadWriteLock",
        /* Record 0085, section 13: both packets belong to the lower provider. */
        "NdisIMCopySendCompletePerPacketInfo",
        "NDIS_BUFFER_TO_SPAN_PAGES",
        "NdisAdjustBufferLength",
        "NdisBufferLength",
        "NdisBufferVirtualAddress",
        "NdisGetBufferPhysicalArraySize",
        "NdisGetFirstBufferFromPacket",
        "NdisGetFirstBufferFromPacketSafe",
        "NdisGetPacketCancelId",
        "NdisPacketSize",
        "NdisQueryBuffer",
        "NdisQueryBufferOffset",
        "NdisQueryBufferSafe",
        "NdisSetPacketCancelId",
        "NdisUnchainBufferAtBack",
        "NdisUnchainBufferAtFront",
        "NdisAllocateBuffer",
        "NdisAllocateBufferPool",
        "NdisAllocatePacket",
        "NdisAllocatePacketPool",
        "NdisAllocatePacketPoolEx",
        "NdisDprAllocatePacket",
        "NdisDprAllocatePacketNonInterlocked",
        "NdisDprFreePacket",
        "NdisDprFreePacketNonInterlocked",
        "NdisFreeBuffer",
        "NdisFreeBufferPool",
        "NdisFreePacket",
        "NdisFreePacketPool",
        "NdisGetPoolFromPacket",
        "NdisPacketPoolUsage",
        "NdisSetPacketPoolProtocolId",
        "NdisInterlockedAddLargeInterger",
        "NdisInterlockedAddUlong",
        "NdisInterlockedDecrement",
        "NdisInterlockedIncrement",
        "NdisInterlockedInsertHeadList",
        "NdisInterlockedInsertTailList",
        "NdisInterlockedPopEntryList",
        "NdisInterlockedPushEntryList",
        "NdisInterlockedRemoveHeadList",
        "NdisCopyBuffer",
        "NdisCopyFromPacketToPacket",
        "NdisCopyFromPacketToPacketSafe",
        "NdisIMCopySendPerPacketInfo",
        "NdisIMGetCurrentPacketStack",
        "NdisScheduleWorkItem",
        "NdisSetTimerEx",
        "NdisGeneratePartialCancelId",
    };
    unsigned i;
    void *address;
    if (!upper) return lower(name);
    address = upper(name);
    if (address) return address;
    for (i = 0; i < sizeof(compatible) / sizeof(compatible[0]); ++i) {
        const char *a = name, *b = compatible[i];
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) return lower(name);
    }
    return 0;
}

#endif
