/* Stage 2 of the VMM backend: PCI configuration space through
 * configuration mechanism 1 (ports CF8h and CFCh), with the HAL's bus-data
 * calls on top (design record 0004, section 3.3).
 * Configuration mechanism 2 chipsets are not handled.
 *
 * The HAL calls follow HalpValidPCISlot, HalpGetPCIData and HalpSetPCIData.
 * PCIConfiguration requires zero reserved slot bits. Nonzero functions
 * require a present function 0 with the multifunction bit in its header byte.
 * Bus 0 always exists. Other buses must fall within a PCI-to-PCI or CardBus
 * bridge's secondary-to-subordinate range, walking from bus 0 up to eight
 * bridges deep. The walk is repeated for each request to allow for hot plug.
 * Invalid PCI buses and slots, zero lengths and offsets at or
 * beyond 256 return zero. An empty slot returns two bytes of invalid vendor
 * ID only for a read of at least two bytes at offset zero. Writes to empty
 * slots return zero. Transfers stop at byte 256 and return the byte count.
 * The forms without an offset start at zero. WkPciRead and WkPciWrite are raw
 * accessors independent of HAL bus and slot validation. The CMOS bus uses
 * its own transfer protocol.
 *
 * Each access uses the narrowest naturally aligned width the request
 * allows, never a read-modify-write of a wider register: a dword written
 * back over the Status register would clear its write-one-to-clear bits.
 * The address and data cycles of one access run with interrupts masked, so
 * an ISR touching configuration space cannot slip between them. Restore
 * the selector before unmasking so a system PCI owner can resume a cycle
 * interrupted by a WINWDM handler.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "vxd_cmos.h"

#include "vxd_pci1.h"

#define PCI_CONFIGURATION 4

static VOID writeOne(ULONG bus, ULONG device, ULONG function, ULONG offset, ULONG width, ULONG value)
{
    ULONG token = WkPlatDisable();
    ULONG selector = WkPlatPortRead(CONFIG_ADDRESS, 4);
    WkPlatPortWrite(CONFIG_ADDRESS, 4, addressOf(bus, device, function, offset));
    WkPlatPortWrite((USHORT)(CONFIG_DATA + (offset & 3)), width, value);
    WkPlatPortWrite(CONFIG_ADDRESS, 4, selector);
    WkPlatRestore(token);
}

static BOOLEAN validAddress(ULONG bus, ULONG device, ULONG function)
{
    return bus <= 255 && device <= 31 && function <= 7;
}

ULONG WkPciRead(ULONG bus, ULONG device, ULONG function, ULONG offset, PVOID buffer, ULONG length)
{
    if (!validAddress(bus, device, function) || offset >= CONFIG_BYTES || !present(bus, device, function))
        return 0;
    return readTransfer(bus, device, function, offset, buffer, length);
}

BOOLEAN WkPciRoot(VOID)
{
    ULONG device;
    if (!pciMechanism1Present()) return FALSE;
    for (device = 0; device < 32; ++device) {
        ULONG vendor = readOne(0, device, 0, 0, 2) & 0xffff;
        if (vendor && vendor != 0xffff) return TRUE;
    }
    return FALSE;
}

ULONG WkPciWrite(ULONG bus, ULONG device, ULONG function, ULONG offset, const VOID *buffer, ULONG length)
{
    const UCHAR *from = buffer;
    ULONG done = 0;
    if (!validAddress(bus, device, function) || offset >= CONFIG_BYTES || !present(bus, device, function))
        return 0;
    if (length > CONFIG_BYTES - offset)
        length = CONFIG_BYTES - offset;
    while (done < length) {
        ULONG width = widthAt(offset + done, length - done), value = 0, i;
        for (i = 0; i < width; ++i)
            value |= (ULONG)from[done + i] << (8 * i);
        writeOne(bus, device, function, offset + done, width, value);
        done += width;
    }
    return done;
}

/* PCI-to-CardBus Bridge Specification, type 2 configuration header.
 * There are two windows per space; the limit includes the last unit. */
static BOOLEAN cardBusWindow(ULONG bus, ULONG device, ULONG function, ULONG space, ULONG address)
{
    ULONG offset = space ? 0x2c : 0x1c, i;
    ULONG mask = space ? 3UL : 0xfffUL;
    for (i = 0; i < 2; ++i, offset += 8) {
        ULONG base = readOne(bus, device, function, offset, 4);
        ULONG limit = readOne(bus, device, function, offset + 4, 4);
        if (space) {
            if ((base & 3) != (limit & 3) || (base & 2)) continue;
            if (!(base & 1)) {
                base &= 0xffff;
                limit &= 0xffff;
            }
        }
        if (address >= (base & ~mask) && address <= (limit | mask))
            return TRUE;
    }
    return FALSE;
}

/* PCI-to-PCI Bridge Architecture Specification: Type 1 Command and
 * Bridge Control, and the class code's subtractive-decode interface. */
static BOOLEAN bridgeWindow(ULONG bus, ULONG device, ULONG function, ULONG header,
                            ULONG space, ULONG address)
{
    ULONG low, high, control, command = readOne(bus, device, function, 4, 2);

    if (!(command & (space ? 1 : 2))) return FALSE;
    if (header == CONFIG_CARDBUS_HEADER)
        return cardBusWindow(bus, device, function, space, address);
    /* Subtractive decode can forward if the primary bus leaves it unclaimed. */
    if ((readOne(bus, device, function, 0x08, 4) >> 8) == 0x060401)
        return TRUE;
    control = readOne(bus, device, function, 0x3e, 2);
    if (space) {
        ULONG legacyPort = address & 0x03ff;
        ULONG vgaPort = (control & 0x10) ? address : legacyPort;
        /* The walk bounds I/O to 64 KB. VGA forwarding precedes the ISA filter. */
        if ((control & 0x08) &&
            ((vgaPort >= 0x3b0 && vgaPort <= 0x3bb) ||
             (vgaPort >= 0x3c0 && vgaPort <= 0x3df))) return TRUE;
        if ((control & 0x04) && legacyPort >= 0x0100) return FALSE;
        low = readOne(bus, device, function, 0x1c, 1);
        high = readOne(bus, device, function, 0x1d, 1);
        if ((low & 15) != (high & 15) || (low & 15) > 1) return FALSE;
        if (low & 1) {
            low |= readOne(bus, device, function, 0x30, 2) << 8;
            high |= readOne(bus, device, function, 0x32, 2) << 8;
        }
        return address >= ((low & ~15UL) << 8) && address <= (((high & ~15UL) << 8) | 0xfff);
    }
    if ((control & 0x08) && address >= 0xa0000 && address <= 0xbffff)
        return TRUE;
    low = readOne(bus, device, function, 0x20, 2);
    high = readOne(bus, device, function, 0x22, 2);
    if (address >= ((low & 0xfff0) << 16) && address <= (((high & 0xfff0) << 16) | 0xfffff))
        return TRUE;
    low = readOne(bus, device, function, 0x24, 2);
    high = readOne(bus, device, function, 0x26, 2);
    if ((low & 15) != (high & 15) || (low & 15) > 1 ||
        ((low & 1) && readOne(bus, device, function, 0x28, 4))) return FALSE;
    return address >= ((low & 0xfff0) << 16) &&
        (((high & 1) && readOne(bus, device, function, 0x2c, 4)) ||
         address <= (((high & 0xfff0) << 16) | 0xfffff));
}

BOOLEAN WkPciBusWindow(ULONG target, ULONG space, ULONG address)
{
    UCHAR depth[256];
    ULONG bus, device, function, functions, header, secondary, subordinate;
    if (target > 255 || space > 1 || (space && address > 0xffff)) return FALSE;
    if (target == 0) return TRUE;
    depth[0] = 1;
    for (bus = 1; bus < target; ++bus) depth[bus] = 0;
    for (bus = 0; bus < target; ++bus) {
        if (!depth[bus] || depth[bus] > MAX_BRIDGE_DEPTH) continue;
        for (device = 0; device < 32; ++device) {
            if (!present(bus, device, 0)) continue;
            header = readOne(bus, device, 0, CONFIG_HEADER_TYPE, 1);
            functions = (header & CONFIG_MULTIFUNCTION) ? 8 : 1;
            for (function = 0; function < functions; ++function) {
                if (function) {
                    if (!present(bus, device, function)) continue;
                    header = readOne(bus, device, function, CONFIG_HEADER_TYPE, 1);
                }
                if ((header & 0x7f) != CONFIG_BRIDGE_HEADER &&
                    (header & 0x7f) != CONFIG_CARDBUS_HEADER) continue;
                if (readOne(bus, device, function, CONFIG_PRIMARY_BUS, 1) != bus) continue;
                secondary = readOne(bus, device, function, CONFIG_SECONDARY_BUS, 1);
                subordinate = readOne(bus, device, function, CONFIG_SUBORDINATE_BUS, 1);
                if (secondary <= bus || secondary > target || subordinate < target ||
                    !bridgeWindow(bus, device, function, header & 0x7f, space, address)) continue;
                if (secondary == target) return TRUE;
                if (!depth[secondary] || depth[secondary] > depth[bus] + 1)
                    depth[secondary] = (UCHAR)(depth[bus] + 1);
            }
        }
    }
    return FALSE;
}

static ULONG NTAPI wkHalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, FALSE) : 0;
    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    return readHalSlot(bus, slot, buffer, offset, length);
}

static ULONG NTAPI wkHalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    return wkHalGetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot), function = slotFunction(slot);
    if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, TRUE) : 0;
    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    if (!present(bus, device, function)) return 0;
    /* PCI Type 1 header: cache-line size and latency timers do not
     * change decode. The HAL retains ownership of routing and windows. */
    if ((readOne(bus, device, function, CONFIG_HEADER_TYPE, 1) & 0x7f) == CONFIG_BRIDGE_HEADER &&
        !((offset >= 0x0c && offset < 0x0e && length <= 0x0e - offset) ||
          (offset == 0x1b && length == 1)))
        return 0;
    return WkPciWrite(bus, device, function, offset, buffer, length);
}

static ULONG NTAPI wkHalSetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    return wkHalSetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

const WK_EXPORT WkPciExports[] = {
    { "HalGetBusData", (PVOID)wkHalGetBusData },
    { "HalGetBusDataByOffset", (PVOID)wkHalGetBusDataByOffset },
    { "HalSetBusData", (PVOID)wkHalSetBusData },
    { "HalSetBusDataByOffset", (PVOID)wkHalSetBusDataByOffset },
    { NULL, NULL }
};
