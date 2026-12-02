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
 * Invalid buses and slots, other bus types, zero lengths and offsets at or
 * beyond 256 return zero. An empty slot returns two bytes of invalid vendor
 * ID only for a read of at least two bytes at offset zero. Writes to empty
 * slots return zero. Transfers stop at byte 256 and return the byte count.
 * The forms without an offset start at zero. WkPciRead and WkPciWrite are raw
 * accessors independent of HAL bus and slot validation.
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

#define CONFIG_ADDRESS 0xcf8
#define CONFIG_DATA    0xcfc
#define CONFIG_BYTES   256UL
#define PCI_CONFIGURATION 4
#define CONFIG_HEADER_TYPE      0x0e
#define CONFIG_MULTIFUNCTION    0x80
#define CONFIG_BRIDGE_HEADER    1
#define CONFIG_CARDBUS_HEADER   2
#define CONFIG_PRIMARY_BUS      0x18
#define CONFIG_SECONDARY_BUS    0x19
#define CONFIG_SUBORDINATE_BUS  0x1a
#define MAX_BRIDGE_DEPTH        8

static ULONG addressOf(ULONG bus, ULONG device, ULONG function, ULONG offset)
{
    return 0x80000000UL | (bus << 16) | (device << 11) | (function << 8) | (offset & 0xfc);
}

static ULONG readOne(ULONG bus, ULONG device, ULONG function, ULONG offset, ULONG width)
{
    ULONG token = WkPlatDisable(), value;
    ULONG selector = WkPlatPortRead(CONFIG_ADDRESS, 4);
    WkPlatPortWrite(CONFIG_ADDRESS, 4, addressOf(bus, device, function, offset));
    value = WkPlatPortRead((USHORT)(CONFIG_DATA + (offset & 3)), width);
    WkPlatPortWrite(CONFIG_ADDRESS, 4, selector);
    WkPlatRestore(token);
    return value;
}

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

static BOOLEAN present(ULONG bus, ULONG device, ULONG function)
{
    return (readOne(bus, device, function, 0, 2) & 0xffff) != 0xffff;
}

static ULONG widthAt(ULONG offset, ULONG left)
{
    if (!(offset & 3) && left >= 4)
        return 4;
    if (!(offset & 1) && left >= 2)
        return 2;
    return 1;
}

ULONG WkPciRead(ULONG bus, ULONG device, ULONG function, ULONG offset, PVOID buffer, ULONG length)
{
    PUCHAR to = buffer;
    ULONG done = 0;
    if (!validAddress(bus, device, function) || offset >= CONFIG_BYTES || !present(bus, device, function))
        return 0;
    if (length > CONFIG_BYTES - offset)
        length = CONFIG_BYTES - offset;
    while (done < length) {
        ULONG width = widthAt(offset + done, length - done), value, i;
        value = readOne(bus, device, function, offset + done, width);
        for (i = 0; i < width; ++i)
            to[done + i] = (UCHAR)(value >> (8 * i));
        done += width;
    }
    return done;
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

/* PCI_SLOT_NUMBER: device in bits 0-4, function in bits 5-7. */
static ULONG slotDevice(ULONG slot) { return slot & 0x1f; }
static ULONG slotFunction(ULONG slot) { return (slot >> 5) & 7; }

static BOOLEAN scanBus(ULONG bus, ULONG target, UCHAR depth, PUCHAR depths)
{
    ULONG device, function, functions, header, secondary, subordinate, next;
    UCHAR nextDepth = (UCHAR)(depth + 1);

    for (device = 0; device < 32; ++device) {
        if (!present(bus, device, 0))
            continue;
        header = readOne(bus, device, 0, CONFIG_HEADER_TYPE, 1);
        functions = (header & CONFIG_MULTIFUNCTION) ? 8 : 1;
        for (function = 0; function < functions; ++function) {
            if (function != 0) {
                if (!present(bus, device, function))
                    continue;
                header = readOne(bus, device, function, CONFIG_HEADER_TYPE, 1);
            }
            header &= 0x7f;
            if (header != CONFIG_BRIDGE_HEADER && header != CONFIG_CARDBUS_HEADER)
                continue;

            if (readOne(bus, device, function, CONFIG_PRIMARY_BUS, 1) != bus)
                continue;
            secondary = readOne(bus, device, function, CONFIG_SECONDARY_BUS, 1);
            subordinate = readOne(bus, device, function, CONFIG_SUBORDINATE_BUS, 1);
            if (secondary <= bus || subordinate < secondary)
                continue;
            if (secondary <= target && target <= subordinate)
                return TRUE;
            if (depth == MAX_BRIDGE_DEPTH)
                continue;
            next = secondary;
            for (; next <= subordinate && next < target; ++next) {
                if (!depths[next] || nextDepth < depths[next])
                    depths[next] = nextDepth;
            }
        }
    }
    return FALSE;
}

static BOOLEAN validBus(ULONG target)
{
    UCHAR depths[256];
    ULONG bus;

    if (target == 0)
        return TRUE;

    /* Each bridge reaches only higher bus numbers. By visiting in order,
     * each reachable bus is scanned once, at its shortest depth. Depth 0
     * marks an undiscovered bus and depth 1 allows the first bridge scan. */
    depths[0] = 1;
    for (bus = 1; bus < target; ++bus)
        depths[bus] = 0;
    for (bus = 0; bus < target; ++bus) {
        if (depths[bus] && scanBus(bus, target, depths[bus], depths))
            return TRUE;
    }
    return FALSE;
}

static BOOLEAN validHalRequest(ULONG bus, ULONG slot, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot);

    if (bus > 255 || slot > 255 ||
        offset >= CONFIG_BYTES || !length || !validBus(bus))
        return FALSE;
    if (slotFunction(slot) == 0)
        return TRUE;
    return present(bus, device, 0) &&
        (readOne(bus, device, 0, CONFIG_HEADER_TYPE, 1) & CONFIG_MULTIFUNCTION) != 0;
}

static ULONG NTAPI wkHalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot), function = slotFunction(slot);
    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    /* NT's answer for an empty slot: the invalid vendor id, two bytes. */
    if (!present(bus, device, function)) {
        if (offset == 0 && length >= 2) {
            ((PUCHAR)buffer)[0] = (UCHAR)PCI_INVALID_VENDORID;
            ((PUCHAR)buffer)[1] = (UCHAR)(PCI_INVALID_VENDORID >> 8);
            return 2;
        }
        return 0;
    }
    return WkPciRead(bus, device, function, offset, buffer, length);
}

static ULONG NTAPI wkHalGetBusData(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer, ULONG length)
{
    return wkHalGetBusDataByOffset(type, bus, slot, buffer, 0, length);
}

static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    return WkPciWrite(bus, slotDevice(slot), slotFunction(slot), offset, buffer, length);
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
