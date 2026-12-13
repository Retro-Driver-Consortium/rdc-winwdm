/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define COV_A 1
#define COV_B 2
#define COV_C 4
#define COV_LOCAL 8

static const struct {
    const char *Name;
    unsigned Routes;
} libraryNames[] = {
    { "NDIS_BUFFER_TO_SPAN_PAGES", COV_A | COV_C },
    { "NdisAdjustBufferLength", COV_A | COV_C },
    { "NdisBufferLength", COV_A | COV_C },
    { "NdisBufferVirtualAddress", COV_A | COV_C },
    { "NdisGetBufferPhysicalArraySize", COV_A | COV_C },
    { "NdisGetFirstBufferFromPacket", COV_A | COV_C },
    { "NdisGetFirstBufferFromPacketSafe", COV_A | COV_C },
    { "NdisGetPacketCancelId", COV_A | COV_C },
    { "NdisPacketSize", COV_A | COV_C },
    { "NdisQueryBuffer", COV_A | COV_C },
    { "NdisQueryBufferOffset", COV_A | COV_C },
    { "NdisQueryBufferSafe", COV_A | COV_C },
    { "NdisSetPacketCancelId", COV_A | COV_C },
    { "NdisSetPacketStatus", 0 },
    { "NdisUnchainBufferAtBack", COV_A | COV_C },
    { "NdisUnchainBufferAtFront", COV_A | COV_C },
    { "NdisAllocateBuffer", COV_A | COV_C },
    { "NdisAllocateBufferPool", COV_A | COV_C },
    { "NdisAllocatePacket", COV_A | COV_C },
    { "NdisAllocatePacketPool", COV_A | COV_C },
    { "NdisAllocatePacketPoolEx", COV_A | COV_C },
    { "NdisDprAllocatePacket", COV_A | COV_C },
    { "NdisDprAllocatePacketNonInterlocked", COV_A | COV_C },
    { "NdisDprFreePacket", COV_A | COV_C },
    { "NdisDprFreePacketNonInterlocked", COV_A | COV_C },
    { "NdisFreeBuffer", COV_A | COV_C },
    { "NdisFreeBufferPool", COV_A | COV_C },
    { "NdisFreePacket", COV_A | COV_C },
    { "NdisFreePacketPool", COV_A | COV_C },
    { "NdisGetPoolFromPacket", COV_A | COV_C },
    { "NdisPacketPoolUsage", COV_A | COV_C },
    { "NdisSetPacketPoolProtocolId", COV_A | COV_C },
    { "NdisInterlockedAddLargeInterger", COV_A | COV_C },
    { "NdisInterlockedAddUlong", COV_A | COV_B | COV_C },
    { "NdisInterlockedDecrement", COV_A | COV_B | COV_C },
    { "NdisInterlockedIncrement", COV_A | COV_B | COV_C },
    { "NdisInterlockedInsertHeadList", COV_A | COV_B | COV_C },
    { "NdisInterlockedInsertTailList", COV_A | COV_B | COV_C },
    { "NdisInterlockedPopEntryList", COV_A | COV_B | COV_C },
    { "NdisInterlockedPushEntryList", COV_A | COV_B | COV_C },
    { "NdisInterlockedRemoveHeadList", COV_A | COV_B | COV_C },
    { "NdisCopyBuffer", COV_A | COV_C },
    { "NdisCopyFromPacketToPacket", COV_A | COV_C },
    { "NdisCopyFromPacketToPacketSafe", COV_A | COV_C },
    { "NdisIMCopySendPerPacketInfo", COV_A | COV_C },
    { "NdisIMCopySendCompletePerPacketInfo", COV_A | COV_C },
    { "NdisIMGetCurrentPacketStack", COV_A | COV_C },
    { "NdisScheduleWorkItem", COV_A | COV_B | COV_C },
    { "NdisSetTimerEx", COV_A },
    { "NdisGeneratePartialCancelId", COV_A | COV_C },
    { "NdisWriteEventLogEntry", 0 },
    { "NdisIfRegisterProvider", COV_LOCAL },
    { "NdisIfDeregisterProvider", COV_LOCAL },
    { "NdisIfRegisterInterface", COV_LOCAL },
    { "NdisIfDeregisterInterface", COV_LOCAL },
    { "NdisIfAllocateNetLuidIndex", COV_LOCAL },
    { "NdisIfFreeNetLuidIndex", COV_LOCAL },
    { "NdisIfGetInterfaceIndexFromNetLuid", COV_LOCAL },
    { "NdisIfGetNetLuidFromInterfaceIndex", COV_LOCAL },
    { "NdisIfAddIfStackEntry", COV_LOCAL },
    { "NdisIfDeleteIfStackEntry", COV_LOCAL },
    { "NdisGetSessionCompartmentId", 0 },
    { "NdisSetSessionCompartmentId", 0 },
    { "NdisGetThreadObjectCompartmentId", 0 },
    { "NdisSetThreadObjectCompartmentId", 0 },
    { "NdisGetSessionToCompartmentMappingEpochAndZero", 0 },
    { "NdisIfQueryBindingIfIndex", 0 },
};

/* Populate the fake native resolver from the same named-export catalogs
 * used by the binary import audit. The matrix above independently states
 * which resolver is permitted to use a provider hit. */
static void libraryCatalog(const char *path, unsigned char *present)
{
    char line[256], *end;
    unsigned i;
    FILE *file = fopen(path, "r");
    CHECK(file != NULL);
    memset(present, 0, sizeof(libraryNames) / sizeof(libraryNames[0]));
    while (fgets(line, sizeof(line), file)) {
        char *name = line + strspn(line, " \t");
        end = name + strcspn(name, "@ \t\r\n");
        *end = 0;
        for (i = 0; i < sizeof(libraryNames) / sizeof(libraryNames[0]); ++i)
            if (!strcmp(name, libraryNames[i].Name)) present[i] = 1;
    }
    CHECK(!ferror(file) && !fclose(file));
}
