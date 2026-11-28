/* Host checks for the WDMHOST controller inventory wire format and HOSTCTL.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../host/hinventory.h"
#include "../host/hcontrol.h"
#include "hostctl_inventory.h"

_Static_assert(offsetof(WK_HOST_INV_HEADER, Flags) == 28, "header layout");
_Static_assert(offsetof(WK_HOST_INV_CONTROLLER, BaseClass) == 24, "PCI layout");
_Static_assert(offsetof(WK_HOST_INV_CONTROLLER, State) == 40, "controller layout");
_Static_assert(offsetof(WK_HOST_INV_PORT, PortNumber) == 8, "port layout");
_Static_assert(offsetof(WK_HOST_INV_PORT, DiskNumber) == 24, "disk layout");

_Static_assert(WH_IOCTL_REMOVE == (0x00222414UL | (2UL << 14)), "eject needs write access");
_Static_assert(WH_IOCTL_RESTART == (0x00222418UL | (2UL << 14)), "restart needs write access");
_Static_assert(WH_IOCTL_RESCAN == (0x0022241CUL | (2UL << 14)), "rescan needs write access");

static void names(void)
{
    static const unsigned short zero[] = { '0', 0 };
    static const unsigned short digits[] = { '2', '5', '5', 0 };
    static const unsigned short leadingZero[] = { '0', '1', 0 };
    static const unsigned short invalid[] = { '1', 'x', 0 };
    static const unsigned short overflow[] = { '4','2','9','4','9','6','7','2','9','6',0 };
    assert(WhInventoryPortNumber(zero) == 0);
    assert(WhInventoryPortNumber(digits) == 255);
    assert(WhInventoryPortNumber(leadingZero) == WK_HOST_INV_UNKNOWN);
    assert(WhInventoryPortNumber(invalid) == WK_HOST_INV_UNKNOWN);
    assert(WhInventoryPortNumber(overflow) == WK_HOST_INV_UNKNOWN);
    assert(WhInventoryPortNumber(NULL) == WK_HOST_INV_UNKNOWN);
}

static void negotiation(void)
{
    union {
        WK_HOST_INV_HEADER header;
        unsigned char bytes[128];
    } output;
    unsigned int got, i;
    const unsigned int headerSize = sizeof(output.header);
    const unsigned int grownHeaderSize = headerSize + sizeof(unsigned int);
    memset(&output, 0xa5, sizeof(output));
    assert(WhInventoryReply(&output, 31, headerSize, 1, 1, 0, &got) == WH_INV_REPLY_SMALL);
    assert(got == 0 && output.bytes[0] == 0xa5);
    assert(WhInventoryReply(NULL, 32, headerSize, 1, 1, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 32, headerSize,
                            WK_HOST_INV_UNKNOWN, 0, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 32, headerSize,
                            0, WK_HOST_INV_UNKNOWN, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 103, headerSize,
                            1, 1, WK_HOST_INV_PCI_OVERFLOW, &got) == WH_INV_REPLY_HEADER);
    assert(got == 32 && output.header.Size == 104 && output.header.Flags == WK_HOST_INV_PCI_OVERFLOW);
    assert(hcInventoryCheck(&output.header, got, 103) == HC_INV_RETRY);
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    for (i = got; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(WhInventoryReply(&output, 104, headerSize, 1, 1, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == 104 && hcInventoryCheck(&output.header, got, 104) == HC_INV_FULL);
    for (i = sizeof(output.header); i < got; ++i) assert(output.bytes[i] == 0);
    for (; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(hcInventoryCheck(&output.header, 104, 103) == HC_INV_BAD);
    assert(hcInventoryCheck(&output.header, 100, 104) == HC_INV_BAD);
    output.header.Version = 2;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.Version = 1;
    output.header.ControllerSize = 43;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.ControllerSize = 45;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.ControllerSize = 44;
    output.header.PortCount = WK_HOST_INV_UNKNOWN;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    assert(WhInventoryReply(&output, 32, headerSize, 0, 0, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == 32 && hcInventoryCheck(&output.header, got, 32) == HC_INV_FULL);

    /* A client with only the stable prefix can probe a grown header. */
    memset(&output, 0xa5, sizeof(output));
    assert(WhInventoryReply(&output, WK_HOST_INV_PREFIX_SIZE, grownHeaderSize,
                            0, 0, 0, &got) == WH_INV_REPLY_HEADER);
    assert(got == WK_HOST_INV_PREFIX_SIZE && output.header.Size == grownHeaderSize &&
           output.header.HeaderSize == grownHeaderSize);
    assert(hcInventoryCheck(&output.header, got, WK_HOST_INV_PREFIX_SIZE) == HC_INV_RETRY);
    for (i = got; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(WhInventoryReply(&output, grownHeaderSize, grownHeaderSize,
                            0, 0, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == grownHeaderSize && hcInventoryCheck(&output.header, got, got) == HC_INV_FULL);
    for (i = headerSize; i < got; ++i) assert(output.bytes[i] == 0);
    assert(output.bytes[got] == 0xa5);
}

static void capture(void)
{
    WK_HOST_INV_CONTROLLER snapshot[1], output[2], guard;
    unsigned char usb[12] = {0x34, 0x12, 0x78, 0x56, 0, 0, 0, 0, 0, 0x30, 0x03, 0x0c};
    unsigned char other[12] = {0};
    unsigned int count = 0;

    assert(WhInventoryCapture(snapshot, 1, &count, 0x3ff, usb, 7, WK_HOST_USB_STARTED));
    assert(WhInventoryCapture(snapshot, 1, &count, 0x400, other, 8, WK_HOST_USB_STARTED));
    assert(count == 1);

    /* Simulate both classification flips after the counted snapshot. */
    usb[0x0b] = 0xff;
    other[0x0b] = 0x0c;
    other[0x0a] = 0x03;
    assert(!WhInventoryIsUsb(usb) && WhInventoryIsUsb(other));
    memset(output, 0xa5, sizeof(output));
    guard = output[1];
    assert(!WhInventoryFill(output, 0, snapshot, count));
    assert(!memcmp(&output[0], &guard, sizeof(guard)));
    assert(WhInventoryFill(output, 1, snapshot, count));
    assert(!memcmp(&output[1], &guard, sizeof(guard)));
    assert(output[0].Node == 7 && output[0].VendorId == 0x1234 &&
           output[0].BaseClass == 0x0c && output[0].Kind == WK_HOST_USB_XHCI);
    assert(WhInventoryHasNode(snapshot, count, 7));
    assert(!WhInventoryHasNode(snapshot, count, 8));
    assert(!WhInventoryCapture(snapshot, 1, &count, 0x400, other, 8, WK_HOST_USB_STARTED));
    assert(count == 1 && snapshot[0].Node == 7);
}

static void format(void)
{
    struct {
        WK_HOST_INV_HEADER Header;
        unsigned int HeaderExtra;
        WK_HOST_INV_CONTROLLER Controller;
        unsigned int ControllerExtra;
        WK_HOST_INV_PORT Port;
        unsigned int PortExtra;
    } snapshot = {0};
    static const char expected[] = "H\t1\t2\t1\t1\n"
        "C\t7\t3\t31\t7\t4660\t22136\t12\t3\t48\t4\t2\n"
        "P\t4294967295\t4294967295\t10\t4294967295\t4294967295\t4294967295\t4294967295\n";
    unsigned char config[64] = {0x34, 0x12, 0x78, 0x56};
    char *text = NULL;
    size_t length = 0;
    FILE *out;
    unsigned int kind;
    snapshot.Header.Size = sizeof(snapshot);
    snapshot.Header.Version = 1;
    snapshot.Header.HeaderSize = 36;
    snapshot.Header.ControllerCount = snapshot.Header.PortCount = 1;
    snapshot.Header.ControllerSize = 48;
    snapshot.Header.PortSize = 32;
    snapshot.Header.Flags = WK_HOST_INV_PORT_RECORD_LOST;
    assert(!WhInventoryIsUsb(config));
    config[0x0b] = 0x0c;
    config[0x0a] = 0x03;
    assert(WhInventoryIsUsb(config));
    for (kind = 1; kind <= 5; ++kind) {
        config[0x09] = (unsigned char)((kind - 1) * 16);
        WhInventoryController(&snapshot.Controller, 0x3ff, config, 7, WK_HOST_USB_STARTED);
        assert(snapshot.Controller.Kind == (kind == 5 ? WK_HOST_USB_UNKNOWN : kind));
    }
    config[0x09] = 0x30;
    WhInventoryController(&snapshot.Controller, 0x3ff, config, 7, WK_HOST_USB_STARTED);
    snapshot.Port.ControllerNode = snapshot.Port.StorageNode = WK_HOST_INV_UNKNOWN;
    snapshot.Port.PathId = snapshot.Port.TargetId = snapshot.Port.Lun = snapshot.Port.DiskNumber = WK_HOST_INV_UNKNOWN;
    snapshot.Port.PortNumber = 10;
    assert(hcInventoryCheck(&snapshot.Header, 32, 32) == HC_INV_RETRY);
    assert(hcInventoryCheck(&snapshot.Header, 32, 35) == HC_INV_RETRY);
    assert(hcInventoryCheck(&snapshot.Header, 32, 36) == HC_INV_RETRY);
    assert(hcInventoryCheck(&snapshot.Header, 36, 36) == HC_INV_BAD);
    assert(hcInventoryCheck(&snapshot.Header, sizeof(snapshot), sizeof(snapshot)) == HC_INV_FULL);
    out = open_memstream(&text, &length);
    assert(out && hcInventoryPrint(out, &snapshot.Header, 1));
    assert(!fclose(out) && length == sizeof(expected) - 1 && !strcmp(text, expected));
    free(text);
    text = NULL;
    out = open_memstream(&text, &length);
    assert(out && hcInventoryPrint(out, &snapshot.Header, 0));
    assert(!fclose(out) && strstr(text, "xHCI, started") && strstr(text, "ScsiPort10: controller association unavailable"));
    free(text);
}

int main(void)
{
    names();
    negotiation();
    capture();
    format();
    puts("WDMHOST controller inventory checks passed");
    return 0;
}
