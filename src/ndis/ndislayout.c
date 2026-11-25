/* The offsets and sizes of wkndisabi.h's structures, checked when the host
 * is built for i386 (design record 0030, section 3.4): the values the
 * Windows 2000 DDK's ndis.h gives on x86, and, for the miniport block's
 * handler fields at E8h, F4h, 17Ch and 18Ch, the offsets a built NDIS 5.0
 * miniport calls through (record 0030, section 2). Compiled only; it makes
 * no code.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>
#include "wkndisabi.h"
#include "ndispure.h"

#define AT(type, field, offset) _Static_assert(offsetof(type, field) == (offset), #type "." #field)
#define SIZE(type, size) _Static_assert(sizeof(type) == (size), "sizeof " #type)

_Static_assert(sizeof(void *) == 4, "i386 only");

SIZE(WKN_KTIMER, 0x28);
SIZE(WKN_KDPC, 0x20);
SIZE(WKN_NDIS_TIMER, 0x48);
SIZE(WKN_MINIPORT_TIMER, 0x58);
AT(WKN_SPIN_LOCK, OldIrql, 4);
SIZE(WKN_SPIN_LOCK, 8);

SIZE(WKN_PACKET_PRIVATE, 0x20);
AT(WKN_PACKET_PRIVATE, Head, 0x08);
AT(WKN_PACKET_PRIVATE, Count, 0x14);
AT(WKN_PACKET_PRIVATE, NdisPacketFlags, 0x1D);
AT(WKN_PACKET_PRIVATE, NdisPacketOobOffset, 0x1E);
AT(WKN_PACKET, MiniportReserved, 0x20);
AT(WKN_PACKET, WrapperReserved, 0x28);
AT(WKN_PACKET, ProtocolReserved, 0x38);
SIZE(WKN_PACKET_OOB, 0x20);
AT(WKN_PACKET_OOB, HeaderSize, 0x10);
AT(WKN_PACKET_OOB, Status, 0x1C);

AT(WKN_MINIPORT_BLOCK, MiniportAdapterContext, 0x0C);
AT(WKN_MINIPORT_BLOCK, DeviceContext, 0x28);
AT(WKN_MINIPORT_BLOCK, Lock, 0x30);
AT(WKN_MINIPORT_BLOCK, WakeUpDpcTimer, 0x70);
AT(WKN_MINIPORT_BLOCK, BaseName, 0xB8);
AT(WKN_MINIPORT_BLOCK, EthDB, 0xD8);
AT(WKN_MINIPORT_BLOCK, PacketIndicateHandler, 0xE8);
AT(WKN_MINIPORT_BLOCK, SendCompleteHandler, 0xEC);
AT(WKN_MINIPORT_BLOCK, SendResourcesHandler, 0xF0);
AT(WKN_MINIPORT_BLOCK, ResetCompleteHandler, 0xF4);
AT(WKN_MINIPORT_BLOCK, MediaType, 0xF8);
AT(WKN_MINIPORT_BLOCK, DeviceObject, 0x108);
AT(WKN_MINIPORT_BLOCK, PhysicalDeviceObject, 0x10C);
AT(WKN_MINIPORT_BLOCK, NextDeviceObject, 0x110);
AT(WKN_MINIPORT_BLOCK, MapRegisters, 0x114);
AT(WKN_MINIPORT_BLOCK, SetInfoBufLen, 0x124);
AT(WKN_MINIPORT_BLOCK, MacOptions, 0x138);
AT(WKN_MINIPORT_BLOCK, CurrentLookahead, 0x148);
AT(WKN_MINIPORT_BLOCK, SendPacketsHandler, 0x15C);
AT(WKN_MINIPORT_BLOCK, EthRxIndicateHandler, 0x164);
AT(WKN_MINIPORT_BLOCK, EthRxCompleteHandler, 0x170);
AT(WKN_MINIPORT_BLOCK, StatusHandler, 0x17C);
AT(WKN_MINIPORT_BLOCK, StatusCompleteHandler, 0x180);
AT(WKN_MINIPORT_BLOCK, TDCompleteHandler, 0x184);
AT(WKN_MINIPORT_BLOCK, QueryCompleteHandler, 0x188);
AT(WKN_MINIPORT_BLOCK, SetCompleteHandler, 0x18C);
AT(WKN_MINIPORT_BLOCK, WanRcvCompleteHandler, 0x198);
SIZE(WKN_MINIPORT_BLOCK, 0x19C);
