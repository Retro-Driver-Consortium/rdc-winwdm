/* Stage 2 of the VMM backend: PCI configuration space through
 * configuration mechanism 1 (ports CF8h and CFCh), with the HAL's bus-data
 * calls on top (design record 0004, section 3.3).
 *
 * Each access uses the narrowest naturally aligned width the request
 * allows, never a read-modify-write of a wider register: a dword written
 * back over the Status register would clear its write-one-to-clear bits.
 * The address and data cycles of one access run with interrupts masked, so
 * an ISR touching configuration space cannot slip between them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"

#define CONFIG_ADDRESS 0xcf8
#define CONFIG_DATA    0xcfc
#define CONFIG_BYTES   256UL
#define PCI_CONFIGURATION 4

static ULONG addressOf(ULONG bus, ULONG device, ULONG function, ULONG offset)
{
    return 0x80000000UL | (bus << 16) | (device << 11) | (function << 8) | (offset & 0xfc);
}

static ULONG readOne(ULONG bus, ULONG device, ULONG function, ULONG offset, ULONG width)
{
    ULONG token = WkPlatDisable(), value;
    WkPlatPortWrite(CONFIG_ADDRESS, 4, addressOf(bus, device, function, offset));
    value = WkPlatPortRead((USHORT)(CONFIG_DATA + (offset & 3)), width);
    WkPlatRestore(token);
    return value;
}

static VOID writeOne(ULONG bus, ULONG device, ULONG function, ULONG offset, ULONG width, ULONG value)
{
    ULONG token = WkPlatDisable();
    WkPlatPortWrite(CONFIG_ADDRESS, 4, addressOf(bus, device, function, offset));
    WkPlatPortWrite((USHORT)(CONFIG_DATA + (offset & 3)), width, value);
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

static ULONG NTAPI wkHalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot), function = slotFunction(slot);
    if ((ULONG)type != PCI_CONFIGURATION || bus > 255 || !length)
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
    if ((ULONG)type != PCI_CONFIGURATION || bus > 255)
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
