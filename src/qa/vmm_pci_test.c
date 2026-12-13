/* Host test of the stage-2 PCI configuration services
 * (src/kernel/vxd_pci.c) against a modelled configuration space behind
 * ports CF8h and CFCh (qa/vmm_mem_host/model.h): reads and writes at odd
 * offsets and lengths, the narrow writes that keep a neighbouring register
 * untouched, NT's answers for an empty slot, a bus out of range and other
 * bus types.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WK_PCI_CMOS_TEST
#include "model.h"
#include "vxd_plat31.h"

typedef ULONG (*GET_BY_OFFSET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG, ULONG);
typedef ULONG (*GET)(BUS_DATA_TYPE, ULONG, ULONG, PVOID, ULONG);

static PVOID find(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkPciExports; e->Name; ++e)
        if (!strcmp(e->Name, name))
            return e->Address;
    printf("FAIL no export %s\n", name);
    exit(1);
}

static ULONG slot(ULONG device, ULONG function) { return device | (function << 5); }

static void testCmos(GET get, GET set, GET_BY_OFFSET getAt, GET_BY_OFFSET setAt)
{
    ULONG before, originalPlatform = memoryPlatform;
    int badBefore = badPortAccess;
    UCHAR input[] = {0x11, 0x22, 0x33}, tail[] = {0x33, 0x44, 0x55}, output[] = {0xee, 0xee, 0xee};

    memoryPlatform = WK_PLATFORM_95;
    CHECK(set(Cmos, 0, 0xfe, input, sizeof(input)) == 2);
    CHECK(getAt(Cmos, 0, 0xfe, output, 9, sizeof(output)) == 0);
    CHECK(output[0] == 0xee && output[1] == 0xee && output[2] == 0xee);
    CHECK(cmosOperations == 4);
    CHECK(getAt(Cmos, 0, 0xfe, output, 0, sizeof(output)) == 2);
    CHECK(output[0] == 0x11 && output[1] == 0x22 && output[2] == 0xee);
    CHECK(cmosOperations == 8 && !disableDepth);
    CHECK(cmosIndex == 0xff && cmosBytes[0x7e] == 0x11 && cmosBytes[0x7f] == 0x22);

    CHECK(setAt(Cmos, 1, 0xffff, tail, 9, sizeof(tail)) == 0);
    CHECK(cmosOperations == 8 && extendedCmosBytes[0xffff] == 0);
    CHECK(setAt(Cmos, 1, 0xffff, tail, 0, sizeof(tail)) == 1);
    CHECK(get(Cmos, 1, 0xffff, output, sizeof(output)) == 1);
    CHECK(output[0] == 0x33 && output[1] == 0x22);
    CHECK(cmosOperations == 14 && !disableDepth);
    CHECK(setAt(Cmos, 1, 0xff, input, 0, sizeof(input)) == 3);
    CHECK(extendedCmosBytes[0xfe] == 0 && extendedCmosBytes[0xff] == 0x11 &&
          extendedCmosBytes[0x100] == 0x22 && extendedCmosBytes[0x101] == 0x33);

    before = cmosOperations;
    CHECK(get(Cmos, 2, 0, output, 1) == 0);
    CHECK(set(Cmos, 2, 0, input, 1) == 0);
    CHECK(get(Cmos, 0, 0x100, output, 1) == 0);
    CHECK(set(Cmos, 1, 0x10000, input, 1) == 0);
    CHECK(get(Cmos, 0, 0, output, 0) == 0);
    CHECK(set(Cmos, 0, 0, NULL, 1) == 0);
    memoryPlatform = WK_PLATFORM_3X;
    CHECK(get(Cmos, 0, 0, output, 1) == 0);
    CHECK(set(Cmos, 0, 0, input, 1) == 0);
    CHECK(cmosOperations == before && output[0] == 0x33 && !disableDepth);
    CHECK(badPortAccess == badBefore);
    memoryPlatform = originalPlatform;
}

static void testCacheLineWrite(GET_BY_OFFSET get, GET_BY_OFFSET set, ULONG offset, ULONG length)
{
    UCHAR before[6] = {0}, after[6] = {0}, data[4], changed;
    ULONG i;

    CHECK(get(PCIConfiguration, 0, slot(4, 0), before, 0x0a, sizeof(before)) == sizeof(before));
    for (i = 0; i < length; ++i)
        data[i] = before[offset - 0x0a + i];
    changed = (UCHAR)(before[2] ^ 0x10);
    data[0x0c - offset] = changed;
    CHECK(set(PCIConfiguration, 0, slot(4, 0), data, offset, length) == length);
    CHECK(get(PCIConfiguration, 0, slot(4, 0), after, 0x0a, sizeof(after)) == sizeof(after));
    for (i = 0; i < sizeof(after); ++i)
        CHECK(after[i] == (i == 2 ? changed : before[i]));
    CHECK(set(PCIConfiguration, 0, slot(4, 0), before, 0x0a, sizeof(before)) == sizeof(before));
    CHECK(get(PCIConfiguration, 0, slot(4, 0), after, 0x0a, sizeof(after)) == sizeof(after));
    CHECK(memcmp(before, after, sizeof(before)) == 0);
}

static void testBridgeDecode(FUNCTION_MODEL *bridge, FUNCTION_MODEL *nested)
{
    ULONG port;

    bridge->space[0x3e] = 0x00;
    CHECK(!WkPciBusWindow(2, 0, 0xa0000) && !WkPciBusWindow(2, 1, 0x3b0));
    CHECK(!WkPciBusWindow(2, 1, 0x7b0));
    bridge->space[0x3e] = 0x08;
    CHECK(!WkPciBusWindow(2, 0, 0x9ffff) && !WkPciBusWindow(2, 0, 0xc0000));
    CHECK(WkPciBusWindow(2, 0, 0xa0000) && WkPciBusWindow(2, 0, 0xbffff));
    CHECK(WkPciBusWindow(2, 1, 0x3b0) && WkPciBusWindow(2, 1, 0x3bb));
    CHECK(WkPciBusWindow(2, 1, 0x3c0) && WkPciBusWindow(2, 1, 0x3df));
    CHECK(!WkPciBusWindow(2, 1, 0x3af) && !WkPciBusWindow(2, 1, 0x3e0));
    for (port = 0x3bc; port <= 0x3bf; ++port) {
        CHECK(!WkPciBusWindow(2, 1, port));
        CHECK(!WkPciBusWindow(2, 1, port + 0x400));
    }
    CHECK(WkPciBusWindow(2, 1, 0x7b0) && WkPciBusWindow(2, 1, 0xffdf));
    CHECK(!WkPciBusWindow(2, 1, 0x103b0));
    bridge->space[0x3e] = 0x18;
    CHECK(WkPciBusWindow(2, 1, 0x3b0) && !WkPciBusWindow(2, 1, 0x7b0));
    bridge->space[4] = 1;
    CHECK(!WkPciBusWindow(2, 0, 0xa0000));
    bridge->space[4] = 2;
    CHECK(!WkPciBusWindow(2, 1, 0x3b0));
    bridge->space[4] = 3;

    /* The positive I/O window covers 2000h-3FFFh. */
    CHECK(WkPciBusWindow(2, 1, 0x2100));
    bridge->space[0x3e] = 0x04;
    CHECK(WkPciBusWindow(2, 1, 0x20ff) && !WkPciBusWindow(2, 1, 0x2100));
    CHECK(!WkPciBusWindow(2, 1, 0x23ff) && WkPciBusWindow(2, 1, 0x2400));
    CHECK(!WkPciBusWindow(2, 1, 0x1000));
    CHECK(!WkPciBusWindow(2, 1, 0x23b0));
    bridge->space[0x3e] = 0x0c;
    CHECK(WkPciBusWindow(2, 1, 0x3b0) && WkPciBusWindow(2, 1, 0x23b0));
    CHECK(!WkPciBusWindow(2, 1, 0x23bc));

    bridge->space[0x3e] = 0x04;
    bridge->space[0x09] = 1;
    bridge->space[0x0a] = 4;
    bridge->space[0x0b] = 5;
    CHECK(!WkPciBusWindow(2, 1, 0x1100));
    bridge->space[0x0b] = 6;
    CHECK(WkPciBusWindow(2, 1, 0x1100) && WkPciBusWindow(2, 0, 0xe0000000));
    CHECK(!WkPciBusWindow(2, 1, 0x10000));
    bridge->space[4] = 1;
    CHECK(!WkPciBusWindow(2, 0, 0xe0000000));
    bridge->space[4] = 2;
    CHECK(!WkPciBusWindow(2, 1, 0x1100));
    bridge->space[4] = 3;

    /* The first hop is positive; the second has closed windows. */
    bridge->space[0x09] = 0;
    bridge->space[0x3e] = 0;
    nested->space[0x0e] = 1;
    nested->space[0x09] = 1;
    nested->space[0x0a] = 4;
    nested->space[0x0b] = 6;
    nested->space[0x1c] = 0xf0;
    nested->space[0x1d] = 0;
    nested->space[0x20] = nested->space[0x24] = 0xf0;
    nested->space[0x21] = nested->space[0x25] = 0xff;
    nested->space[0x22] = nested->space[0x23] = 0;
    nested->space[0x26] = nested->space[0x27] = 0;
    nested->space[4] = 3;
    CHECK(WkPciBusWindow(3, 1, 0x2100) && WkPciBusWindow(3, 0, 0xf0000000));
    CHECK(!WkPciBusWindow(3, 1, 0x1100) && !WkPciBusWindow(3, 0, 0xe0000000));
    nested->space[4] = 1;
    CHECK(!WkPciBusWindow(3, 0, 0xf0000000));
}

int main(void)
{
    GET_BY_OFFSET getByOffset = (GET_BY_OFFSET)find("HalGetBusDataByOffset");
    GET get = (GET)find("HalGetBusData");
    GET_BY_OFFSET setByOffset = (GET_BY_OFFSET)find("HalSetBusDataByOffset");
    GET set = (GET)find("HalSetBusData");
    FUNCTION_MODEL *xhci, *f0, *f3, *bridge, *nested, *alias;
    UCHAR buffer[300], data[8];
    ULONG i, n;
    int same;

    xhci = addFunction(0, 4, 0, 0x1b36, 0x000d);
    xhci->space[0x0e] = 0x00;                            /* single-function header */
    bridge = addFunction(0, 1, 0, 0x8086, 0x244e);       /* PCI-to-PCI bridge: buses 2 to 3 */
    bridge->space[0x0e] = 0x01; bridge->space[0x18] = 0; bridge->space[0x19] = 2; bridge->space[0x1a] = 3;
    f0 = addFunction(2, 1, 0, 0x8086, 0x7112);           /* multi-function device on bus 2 */
    f0->space[0x0e] = 0x80;
    f3 = addFunction(2, 1, 3, 0x8086, 0x7113);
    f3->space[0x0e] = 0x00;
    alias = addFunction(0, 4, 1, 0x1b36, 0x000d);        /* a single-function device answering function 1 too */
    alias->space[0x0e] = 0x00;

    configAddress = 0x80001010;

    /* Whole header and odd pieces, byte-exact. */
    n = get(PCIConfiguration, 0, slot(4, 0), buffer, 64);
    CHECK(n == 64 && buffer[0] == 0x36 && buffer[1] == 0x1b && buffer[2] == 0x0d);
    for (same = 1, i = 4; i < 64; ++i)
        same &= buffer[i] == xhci->space[i];
    CHECK(same);
    memset(buffer, 0xee, sizeof(buffer));
    n = getByOffset(PCIConfiguration, 2, slot(1, 3), buffer, 5, 7);
    CHECK(n == 7 && buffer[7] == 0xee);
    for (same = 1, i = 0; i < 7; ++i)
        same &= buffer[i] == f3->space[5 + i];
    CHECK(same);
    n = getByOffset(PCIConfiguration, 2, slot(1, 0), buffer, 250, 20);   /* clipped at 256 */
    CHECK(n == 6 && buffer[5] == f0->space[255]);
    CHECK(getByOffset(PCIConfiguration, 2, slot(1, 0), buffer, 256, 4) == 0);

    /* Writes: the Command word only, never the Status word beside it. */
    writeCount = 0;
    data[0] = 0x06; data[1] = 0x00;
    CHECK(setByOffset(PCIConfiguration, 0, slot(4, 0), data, 4, 2) == 2);
    CHECK(writeCount == 1 && writes[0].offset == 4 && writes[0].width == 2);
    CHECK(xhci->space[4] == 0x06 && xhci->space[5] == 0x00 && xhci->space[6] == (UCHAR)(6 ^ 0x5a));
    writeCount = 0;
    for (i = 0; i < 7; ++i)
        data[i] = (UCHAR)(0xa0 + i);
    CHECK(setByOffset(PCIConfiguration, 0, slot(4, 0), data, 0x11, 7) == 7);
    /* 0x11 byte, 0x12 word, 0x14 dword */
    CHECK(writeCount == 3 && writes[0].offset == 0x11 && writes[0].width == 1 &&
          writes[1].offset == 0x12 && writes[1].width == 2 && writes[2].offset == 0x14 && writes[2].width == 4);
    for (same = 1, i = 0; i < 7; ++i)
        same &= xhci->space[0x11 + i] == data[i];
    CHECK(same && xhci->space[0x10] == (UCHAR)(0x10 ^ 0x5a) && xhci->space[0x18] == (UCHAR)(0x18 ^ 0x5a));
    data[0] = 0x11; data[1] = 0x22; data[2] = 0x33; data[3] = 0x44;
    CHECK(set(PCIConfiguration, 2, slot(1, 3), data, 4) == 4 && f3->space[3] == 0x71);
    writeCount = 0;
    CHECK(setByOffset(PCIConfiguration, 0, slot(4, 0), data, 255, 0xffffffffUL) == 1);
    CHECK(writeCount == 1 && writes[0].offset == 255 && writes[0].width == 1 &&
          xhci->space[255] == data[0]);
    CHECK(setByOffset(PCIConfiguration, 0, slot(4, 0), data, 256, 1) == 0);
    CHECK(setByOffset(PCIConfiguration, 0, slot(4, 0), data, 255, 0) == 0);
    CHECK(writeCount == 1);
    CHECK(WkPciWrite(0, 4, 0, 0x3c, data, 1) == 1 && xhci->space[0x3c] == 0x11);
    CHECK(WkPciRead(0, 4, 0, 0x3c, data + 4, 1) == 1 && data[4] == 0x11);
    testCacheLineWrite(getByOffset, setByOffset, 0x0c, 1);
    testCacheLineWrite(getByOffset, setByOffset, 0x0b, 2);
    testCacheLineWrite(getByOffset, setByOffset, 0x0b, 4);

    /* An empty slot: the invalid vendor id at offset 0, nothing elsewhere. */
    memset(buffer, 0, 8);
    CHECK(get(PCIConfiguration, 0, slot(5, 0), buffer, 64) == 2 && buffer[0] == 0xff && buffer[1] == 0xff);
    CHECK(get(PCIConfiguration, 0, slot(5, 0), buffer, 1) == 0);
    CHECK(getByOffset(PCIConfiguration, 0, slot(5, 0), buffer, 8, 4) == 0);
    CHECK(get(PCIConfiguration, 2, slot(1, 1), buffer, 4) == 2);    /* a missing function */
    CHECK(set(PCIConfiguration, 0, slot(5, 0), data, 4) == 0);
    CHECK(WkPciRead(0, 5, 0, 0, buffer, 4) == 0);

    /* HalpValidPCISlot: reserved slot bits and a function of a single-function device. */
    memset(buffer, 0, 8);
    CHECK(get(PCIConfiguration, 0, slot(4, 0) | 0x100, buffer, 4) == 0);
    CHECK(get(PCIConfiguration, 0, slot(4, 0) | 0x80000000UL, buffer, 4) == 0);
    CHECK(get(PCIConfiguration, 0, slot(4, 1), buffer, 4) == 0);
    CHECK(set(PCIConfiguration, 0, slot(4, 1), data, 4) == 0);
    writeCount = 0;
    CHECK(set(PCIConfiguration, 0, slot(4, 1), data, 4) == 0 && writeCount == 0);
    CHECK(get(PCIConfiguration, 0, slot(4, 0), buffer, 4) == 4);
    CHECK(get(PCIConfiguration, 0, slot(1, 0), buffer, 4) == 4 && buffer[0] == 0x86);   /* the bridge */
    CHECK(get(PCIConfiguration, 2, slot(1, 3), buffer, 4) == 4);                        /* multi-function */

    /* HalpValidPCISlot at the device limit and the buses a bridge makes. */
    CHECK(get(PCIConfiguration, 0, 32, buffer, 4) == 0);                                /* function 1 of an empty device 0 */
    CHECK(get(PCIConfiguration, 1, slot(1, 0), buffer, 4) == 0);                        /* no bus 1 */
    CHECK(get(PCIConfiguration, 1, slot(1, 0), buffer, 64) == 0);
    CHECK(set(PCIConfiguration, 1, slot(1, 0), data, 4) == 0);
    CHECK(get(PCIConfiguration, 2, slot(7, 0), buffer, 64) == 2 && buffer[0] == 0xff);  /* empty slot on bus 2 */
    CHECK(get(PCIConfiguration, 3, slot(7, 0), buffer, 64) == 2 && buffer[0] == 0xff);  /* bus 3 is behind the bridge too */
    CHECK(get(PCIConfiguration, 4, slot(7, 0), buffer, 64) == 0);                       /* past the subordinate number */
    CHECK(get(PCIConfiguration, 255, slot(7, 0), buffer, 64) == 0);

    writeCount = 0;
    CHECK(set(PCIConfiguration, 0, slot(1, 0), data, sizeof(data)) == 0);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0xff, 1) == 0 && !writeCount);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0x04, 2) == 0);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0x0d, 2) == 0);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0x1a, 2) == 0);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0x1b, 2) == 0 && !writeCount);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data, 0x0c, 2) == 2);
    CHECK(setByOffset(PCIConfiguration, 0, slot(1, 0), data + 2, 0x1b, 1) == 1);
    CHECK(writeCount == 2 && bridge->space[0x0c] == data[0] &&
          bridge->space[0x0d] == data[1] && bridge->space[0x1b] == data[2]);

    /* Actual enabled windows, including every bridge to a nested bus. */
    bridge->space[4] = 3;
    bridge->space[0x3e] = bridge->space[0x3f] = 0;
    bridge->space[0x1c] = 0x20; bridge->space[0x1d] = 0x30;
    bridge->space[0x20] = 0x00; bridge->space[0x21] = 0xf0;
    bridge->space[0x22] = 0x20; bridge->space[0x23] = 0xf0;
    bridge->space[0x24] = 0xf0; bridge->space[0x25] = 0xff;
    bridge->space[0x26] = 0x00; bridge->space[0x27] = 0x00;
    CHECK(WkPciBusWindow(2, 0, 0xf0000000) && WkPciBusWindow(2, 0, 0xf02fffff));
    CHECK(!WkPciBusWindow(2, 0, 0xf0300000) && !WkPciBusWindow(2, 0, 0xefffffff));
    CHECK(WkPciBusWindow(2, 1, 0x2000) && WkPciBusWindow(2, 1, 0x3fff));
    CHECK(!WkPciBusWindow(2, 1, 0x4000) && !WkPciBusWindow(2, 1, 0x10000));
    CHECK(!WkPciBusWindow(3, 0, 0xf0000000) && !WkPciBusWindow(256, 0, 0));
    CHECK(!WkPciBusWindow(0, 2, 0));
    nested = addFunction(2, 2, 0, 0x8086, 0x244e);
    memcpy(nested->space, bridge->space, sizeof(nested->space));
    nested->space[0x18] = 2; nested->space[0x19] = 3;
    nested->space[0x21] = 0xf0; nested->space[0x20] = 0x10;
    CHECK(WkPciBusWindow(3, 0, 0xf0100000) && !WkPciBusWindow(3, 0, 0xf0000000));
    bridge->space[4] = 1;
    CHECK(!WkPciBusWindow(3, 0, 0xf0100000) && WkPciBusWindow(3, 1, 0x2000));
    nested->space[0x1c] |= 1;
    CHECK(!WkPciBusWindow(3, 1, 0x2000));
    nested->space[0x1d] |= 1;
    nested->space[0x30] = nested->space[0x31] = nested->space[0x32] = nested->space[0x33] = 0;
    CHECK(WkPciBusWindow(3, 1, 0x2000));
    nested->space[0x30] = 1;
    CHECK(!WkPciBusWindow(3, 1, 0x2000));
    bridge->space[4] = 3;
    CHECK(!WkPciBusWindow(4, 0, 0xf0100000));

    nested->space[0x0e] = 2;
    memset(nested->space + 0x1c, 0, 0x20);
    nested->space[0x1e] = 0x10; nested->space[0x1f] = 0xf0;
    nested->space[0x22] = 0x10; nested->space[0x23] = 0xf0;
    nested->space[0x2d] = 0x20; nested->space[0x31] = 0x20;
    CHECK(WkPciBusWindow(3, 0, 0xf0100fff) && !WkPciBusWindow(3, 0, 0xf0101000));
    CHECK(WkPciBusWindow(3, 1, 0x2003) && !WkPciBusWindow(3, 1, 0x2004));
    nested->space[4] = 1;
    CHECK(!WkPciBusWindow(3, 0, 0xf0100000) && WkPciBusWindow(3, 1, 0x2000));

    /* A bridge added later makes its bus appear (hot plug). */
    bridge->space[0x1a] = 4;
    CHECK(get(PCIConfiguration, 4, slot(7, 0), buffer, 64) == 2);
    bridge->space[0x1a] = 3;
    CHECK(get(PCIConfiguration, 4, slot(7, 0), buffer, 64) == 0);

    bridge->space[0x18] = 1;
    CHECK(get(PCIConfiguration, 2, slot(1, 3), buffer, 4) == 0);
    bridge->space[0x18] = 0;

    /* Out of range and other bus types. */
    CHECK(get(PCIConfiguration, 256, slot(4, 0), buffer, 4) == 0);
    CHECK(set(PCIConfiguration, 256, slot(4, 0), data, 4) == 0);
    testCmos(get, set, getByOffset, setByOffset);
    CHECK(get(EisaConfiguration, 0, slot(4, 0), buffer, 4) == 0);
    memset(buffer, 0xee, sizeof(buffer));
    CHECK(getByOffset(EisaConfiguration, 0, slot(4, 0), buffer, 5, 7) == 0);
    for (i = 0; i < sizeof(buffer); ++i)
        CHECK(buffer[i] == 0xee);
    CHECK(set(EisaConfiguration, 0, slot(4, 0), data, 4) == 0);
    CHECK(setByOffset(EisaConfiguration, 0, slot(4, 0), data, 4, 2) == 0);
    CHECK(WkPciRead(0, 32, 0, 0, buffer, 4) == 0 && WkPciRead(0, 4, 8, 0, buffer, 4) == 0);
    CHECK(get(PCIConfiguration, 0, slot(4, 0), buffer, 0) == 0);
    CHECK(get(PCIConfiguration, 0, slot(4, 0), NULL, 4) == 0);
    CHECK(getByOffset(PCIConfiguration, 0, slot(4, 0), NULL, 0x0b, 2) == 0);

    testBridgeDecode(bridge, nested);
    CHECK(configAddress == 0x80001010 && badPortAccess == 0 && disableDepth == 0);
    if (failures) {
        printf("FAIL: %d check(s) of the stage-2 PCI configuration services\n", failures);
        return 1;
    }
    printf("PASS: stage-2 PCI: byte-exact reads and narrow writes at odd offsets and lengths, "
           "a multi-function device, clipping at 256, empty slots and functions, bus out of "
           "range and other bus types; positive, subtractive, VGA and CardBus forwarding, "
           "ISA filtering; every access masked and within one dword.\n");
    return 0;
}
