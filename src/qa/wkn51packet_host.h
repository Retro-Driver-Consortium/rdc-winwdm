/* Fake preallocated packet pool with native-selected spacing.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
static struct {
    WKN_PACKET Packet;
    unsigned char Padding[128];
} nativePackets[4];
static unsigned opened, outstanding, issued, failAt, poolFail, uneven, badOffset;

VOID NdisAllocatePacketPoolEx(PULONG status, PVOID *pool, unsigned count, unsigned overflow, unsigned reserve)
{
    unsigned i;
    CHECK(!opened && count == 3 && !overflow);
    *status = WK51_RESOURCES;
    if (poolFail) return;
    ++opened;
    issued = 0;
    for (i = 0; i < 4; ++i)
        nativePackets[i].Packet.Private.NdisPacketOobOffset =
            (USHORT)(FIELD_OFFSET(WKN_PACKET, ProtocolReserved) + reserve + (badOffset && i == 0));
    *status = WK51_OK;
    *pool = nativePackets;
}

VOID NdisAllocatePacket(PULONG status, WKN_PACKET **packet, PVOID pool)
{
    unsigned index;
    CHECK(pool == nativePackets && opened && issued < 3);
    *status = WK51_RESOURCES;
    if (++issued == failAt) return;
    index = issued == 1 ? (uneven ? 3 : 2) : issued - 2;
    *packet = &nativePackets[index].Packet;
    ++outstanding;
    *status = WK51_OK;
}

VOID NdisFreePacket(WKN_PACKET *packet)
{
    CHECK(opened && outstanding && packet);
    --outstanding;
}

VOID NdisFreePacketPool(PVOID pool)
{
    CHECK(pool == nativePackets && opened && !outstanding);
    --opened;
}

static void packetSizeCases(void)
{
    CHECK(packetSize(0) == sizeof(nativePackets[0]));
    CHECK(packetSize(13) == sizeof(nativePackets[0]));
    CHECK(!packetSize(0xffffffffU));
    for (failAt = 1; failAt <= 3; ++failAt) {
        CHECK(!packetSize(4));
        CHECK(!opened && !outstanding);
    }
    poolFail = 1; CHECK(!packetSize(4) && !opened); poolFail = 0;
    uneven = 1; CHECK(!packetSize(4) && !opened); uneven = 0;
    badOffset = 1; CHECK(!packetSize(4) && !opened); badOffset = 0;
}
