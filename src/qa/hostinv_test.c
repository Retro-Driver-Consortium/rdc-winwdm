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

_Static_assert(offsetof(WK_HOST_INV_HEADER_V2, DiskCount) == 32, "v2 disk count");
_Static_assert(offsetof(WK_HOST_INV_HEADER_V2, DiskSize) == 36, "v2 disk stride");
_Static_assert(offsetof(WK_HOST_INV_DISK, DiskNumber) == 24, "v2 disk layout");
_Static_assert(WK_IOCTL_HOST_CONTROLLERS_V2 == 0x00226434UL, "v2 read access");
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

static void diskClassAliases(void)
{
    static const struct {
        const unsigned short *Name;
        int Matches;
    } cases[] = {
        {u"\\Driver\\RdcUsbDiskClassAlias", 1},
        {u"\\dRiVeR\\rDcUsbDiskClassAlias1", 1},
        {u"\\Driver\\RdcUsbDiskClassAlias4294967295", 1},
        {u"\\Driver\\RdcUsbDiskClassAlias4294967296", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias11111111111", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias0", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias01", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias-1", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias\\1", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias1x", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias123456789x", 0},
        {u"\\Driver\\RdcUsbDiskClassAlias9999999999", 0},
        {u"Alias", 0},
        {u"\\Driver\\Other", 0},
        {u"\\Device\\RdcUsbDiskClassAlias", 0},
        {u"\\Driver\\RdcUsbDiskClassAlia", 0},
        {u"", 0}
    };
    static const unsigned short countedNul[] = u"\\Driver\\RdcUsbDiskClassAlias12";
    unsigned int i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const unsigned short *name = cases[i].Name;
        unsigned int chars = 0;
        while (name[chars]) ++chars;
        assert(WhInventoryDiskClassAlias(name, chars) == cases[i].Matches);
    }
    assert(WhInventoryDiskClassAlias(countedNul, sizeof(countedNul) / sizeof(countedNul[0]) - 1));
    assert(!WhInventoryDiskClassAlias(countedNul, sizeof(countedNul) / sizeof(countedNul[0])));
    assert(!WhInventoryDiskClassAlias(NULL, 28));
}

static void summaryChanges(void)
{
    WH_INV_SUMMARY summary = {0};
    assert(WhInventorySummaryChanged(&summary, 0, 0, 0));
    assert(!WhInventorySummaryChanged(&summary, 0, 0, 0));
    assert(WhInventorySummaryChanged(&summary, 1, 0, 0));
    assert(WhInventorySummaryChanged(&summary, 1, 1, 0));
    assert(WhInventorySummaryChanged(&summary, 1, 1, 1));
    assert(!WhInventorySummaryChanged(&summary, 1, 1, 1));
    assert(WhInventorySummaryChanged(&summary, 0, 0, 0));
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
    assert(WhInventoryReply(&output, 31, headerSize, 0, 1, 1, 0, 0, &got) == WH_INV_REPLY_SMALL);
    assert(got == 0 && output.bytes[0] == 0xa5);
    assert(WhInventoryReply(NULL, 32, headerSize, 0, 1, 1, 0, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 32, headerSize, 0,
                            WK_HOST_INV_UNKNOWN, 0, 0, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 32, headerSize, 0,
                            0, WK_HOST_INV_UNKNOWN, 0, 0, &got) == WH_INV_REPLY_INVALID && !got);
    assert(WhInventoryReply(&output, 103, headerSize, 0,
                            1, 1, WK_HOST_INV_PCI_OVERFLOW, 0, &got) == WH_INV_REPLY_HEADER);
    assert(got == 32 && output.header.Size == 104 && output.header.Flags == WK_HOST_INV_PCI_OVERFLOW);
    assert(hcInventoryCheck(&output.header, got, 103) == HC_INV_RETRY);
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    for (i = got; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(WhInventoryReply(&output, 104, headerSize, 0, 1, 1, 0, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == 104 && hcInventoryCheck(&output.header, got, 104) == HC_INV_FULL);
    for (i = sizeof(output.header); i < got; ++i) assert(output.bytes[i] == 0);
    for (; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(hcInventoryCheck(&output.header, 104, 103) == HC_INV_BAD);
    assert(hcInventoryCheck(&output.header, 100, 104) == HC_INV_BAD);
    output.header.Version = 3;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.Version = 1;
    output.header.ControllerSize = 43;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.ControllerSize = 45;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    output.header.ControllerSize = 44;
    output.header.PortCount = WK_HOST_INV_UNKNOWN;
    assert(hcInventoryCheck(&output.header, got, 104) == HC_INV_BAD);
    assert(WhInventoryReply(&output, 32, headerSize, 0, 0, 0, 0, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == 32 && hcInventoryCheck(&output.header, got, 32) == HC_INV_FULL);

    /* A client with only the stable prefix can probe a grown header. */
    memset(&output, 0xa5, sizeof(output));
    assert(WhInventoryReply(&output, WK_HOST_INV_PREFIX_SIZE, grownHeaderSize, 0,
                            0, 0, 0, 0, &got) == WH_INV_REPLY_HEADER);
    assert(got == WK_HOST_INV_PREFIX_SIZE && output.header.Size == grownHeaderSize &&
           output.header.HeaderSize == grownHeaderSize);
    assert(hcInventoryCheck(&output.header, got, WK_HOST_INV_PREFIX_SIZE) == HC_INV_RETRY);
    for (i = got; i < sizeof(output.bytes); ++i) assert(output.bytes[i] == 0xa5);
    assert(WhInventoryReply(&output, grownHeaderSize, grownHeaderSize, 0,
                            0, 0, 0, 0, &got) == WH_INV_REPLY_FULL);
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

/* The deployed v1 parser, which expects the reply to end at the port array. */
static int oldInventoryCheck(const WK_HOST_INV_HEADER *h, unsigned int received, unsigned int capacity)
{
    unsigned int rest;
    if (received < 32 || received > capacity || h->Version != 1 ||
        h->HeaderSize < 32 || h->ControllerSize < 44 || h->PortSize < 28 ||
        ((h->HeaderSize | h->ControllerSize | h->PortSize) & 3) || h->Size < h->HeaderSize)
        return HC_INV_BAD;
    rest = h->Size - h->HeaderSize;
    if (h->ControllerCount > rest / h->ControllerSize) return HC_INV_BAD;
    rest -= h->ControllerCount * h->ControllerSize;
    if (rest % h->PortSize || rest / h->PortSize != h->PortCount) return HC_INV_BAD;
    if (received == h->Size) return HC_INV_FULL;
    if (h->Size > capacity && received == 32) return HC_INV_RETRY;
    return HC_INV_BAD;
}

struct endpoint {
    unsigned long V2Error;
    unsigned int V1Calls, V2Calls;
};

static unsigned long endpointQuery(void *context, unsigned long code, void *buffer,
    unsigned long capacity, unsigned long *received)
{
    struct endpoint *endpoint = context;
    unsigned int got;
    int v2 = code == WK_IOCTL_HOST_CONTROLLERS_V2;
    if (v2) {
        ++endpoint->V2Calls;
        if (endpoint->V2Error) return endpoint->V2Error;
    } else {
        assert(code == WK_IOCTL_HOST_CONTROLLERS);
        ++endpoint->V1Calls;
    }
    assert(WhInventoryReply(buffer, capacity, v2 ? 40 : 32, v2, 1, 1, 0,
        v2 ? 2 : 0, &got) >= WH_INV_REPLY_HEADER);
    *received = got;
    return 0;
}

static void compatibility(void)
{
    union {
        WK_HOST_INV_HEADER_V2 Header;
        unsigned char Buffer[192];
    } reply;
    struct endpoint newHost = {0}, oldHost = {HC_INV_INVALID_FUNCTION, 0, 0};
    struct endpoint busyHost = {170, 0, 0};
    unsigned long got, code = WK_IOCTL_HOST_CONTROLLERS_V2;

    /* A v1 HOSTCTL uses the old request and its unchanged parser. */
    assert(!endpointQuery(&newHost, WK_IOCTL_HOST_CONTROLLERS, &reply, 32, &got));
    assert(oldInventoryCheck(&reply.Header.Prefix, got, 32) == HC_INV_RETRY);
    assert(!endpointQuery(&newHost, WK_IOCTL_HOST_CONTROLLERS, &reply, reply.Header.Prefix.Size, &got));
    assert(oldInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_FULL);
    assert(newHost.V1Calls == 2 && newHost.V2Calls == 0);
    assert(!hcInventoryQuery(endpointQuery, &newHost, &code, &reply, 40, &got));
    assert(hcInventoryCheck(&reply.Header.Prefix, got, 40) == HC_INV_RETRY);
    assert(oldInventoryCheck(&reply.Header.Prefix, got, 40) == HC_INV_BAD);
    assert(!hcInventoryQuery(endpointQuery, &newHost, &code, &reply, reply.Header.Prefix.Size, &got));
    assert(got == 168 && hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_FULL);

    /* The new HOSTCTL falls back once, then retries the v1 request. */
    assert(!hcInventoryQuery(endpointQuery, &oldHost, &code, &reply, 40, &got));
    assert(code == WK_IOCTL_HOST_CONTROLLERS && hcInventoryCheck(&reply.Header.Prefix, got, 40) == HC_INV_RETRY);
    assert(!hcInventoryQuery(endpointQuery, &oldHost, &code, &reply, reply.Header.Prefix.Size, &got));
    assert(hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_FULL);
    assert(oldHost.V1Calls == 2 && oldHost.V2Calls == 1);
    code = WK_IOCTL_HOST_CONTROLLERS_V2;
    assert(hcInventoryQuery(endpointQuery, &busyHost, &code, &reply, 40, &got) == 170);
    assert(code == WK_IOCTL_HOST_CONTROLLERS_V2 && busyHost.V1Calls == 0 && busyHost.V2Calls == 1);
}

static void registrations(void)
{
    WH_INV_REGISTRATION units[WH_INV_UNIT_MAX] = {0};
    unsigned char retired[WH_INV_ADDRESS_PORTS] = {0};
    unsigned char dedicated = 1, otherDedicated = 0;
    int port = 0, otherPort = 0, function = 0, otherFunction = 0, driver = 0, otherDriver = 0;
    unsigned int changes = 0, i;

    assert(WhInventoryPortAvailable(2, retired));
    assert(!WhInventoryPortAvailable(WK_HOST_INV_UNKNOWN, retired));
    assert(!WhInventorySharePort(NULL, &changes) && !changes);
    assert(WhInventorySharePort(&dedicated, &changes) && !dedicated && changes == 1);
    assert(WhInventorySharePort(&dedicated, &changes) && changes == 1);

    dedicated = 1;
    changes = 0;
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, NULL, &driver, NULL, 1, 2, 3, 1, &changes) == WH_INV_UNIT_INVALID);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &otherFunction, &driver, &driver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_INVALID);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &function, &driver, &otherDriver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_INVALID);
    assert(dedicated && !changes && !units[0].Port);

    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &function, &driver, &driver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_OK);
    assert(!dedicated && changes == 2 && units[0].Port == &port && units[0].Node == 33);
    assert(units[0].Path == 1 && units[0].Target == 2 && units[0].Lun == 3);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &function, &driver, &driver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_OK);
    assert(changes == 2 && !units[1].Port);

    /* Keep both claims so the disk join can reject the conflict. */
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 46,
        &otherFunction, &otherFunction, &driver, &driver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_OK);
    assert(changes == 3 && units[0].Node == 33 && units[1].Port == &port && units[1].Node == 46);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &function, &driver, &driver, 1, 2, 3, 0, &changes) == WH_INV_UNIT_OK);
    assert(changes == 4 && !units[0].Port && units[1].Port == &port);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 33,
        &function, &function, &driver, &driver, 1, 2, 3, 0, &changes) == WH_INV_UNIT_OK);
    assert(changes == 4);

    for (i = 0; i < WH_INV_UNIT_MAX - 1; ++i)
        assert(WhInventoryUpdateUnit(units, &otherPort, &otherDedicated, 33,
            &function, &function, &driver, &driver, 0, (unsigned char)i, 0, 1, &changes) == WH_INV_UNIT_OK);
    assert(changes == 4 + WH_INV_UNIT_MAX - 1);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 46,
        &otherFunction, &otherFunction, &driver, &driver, 1, 2, 3, 1, &changes) == WH_INV_UNIT_OK);
    assert(WhInventoryUpdateUnit(units, &port, &dedicated, 46,
        &otherFunction, &otherFunction, &driver, &driver, 1, 2, 4, 1, &changes) == WH_INV_UNIT_FULL);
    assert(changes == 4 + WH_INV_UNIT_MAX - 1);

    assert(WhInventoryRetirePort(units, &port, 2, retired) == 1);
    assert(!WhInventoryPortAvailable(2, retired) && WhInventoryPortAvailable(3, retired));
    assert(!units[1].Port && units[0].Port == &otherPort);
    assert(WhInventoryUpdateUnit(units, &otherPort, &otherDedicated, 46,
        &otherFunction, &otherFunction, &driver, &driver, 0, 0, 0, 1, &changes) == WH_INV_UNIT_OK);
    assert(WhInventoryRemoveNodeUnits(units, 33) == WH_INV_UNIT_MAX - 1);
    assert(units[1].Port == &otherPort && units[1].Node == 46);
    assert(WhInventoryRemoveNodeUnits(units, 46) == 1);
    for (i = 0; i < WH_INV_UNIT_MAX; ++i) assert(!units[i].Port);
}

static void sharedDisks(void)
{
    WH_INV_STORAGE before = {0}, after;
    const WK_HOST_INV_DISK candidates[] = {
        {0, 0, 2, 0, 0, 0, 1}, {0, 0, 2, 0, 1, 0, 5},
        {0, 0, 2, 0, 2, 1, 6}, {0, 0, 2, 0, 2, 0, 8}, {0, 0, 2, 1, 0, 0, 9}
    };
    const WH_INV_UNIT units[] = {{2, 0, 0, 0, 9, 33}, {2, 0, 1, 0, 12, 46}, {2, 0, 2, 1, 12, 46}};
    WK_HOST_INV_DISK rows[sizeof(candidates) / sizeof(candidates[0])];
    unsigned int n = sizeof(rows) / sizeof(rows[0]);

    /* Even a single known creation origin cannot stand in for a shared unit. */
    WhInventoryPortOrigin(&before.Ports[2], 9, 33, 0);
    memcpy(rows, candidates, sizeof(rows));
    assert(!WhInventoryBindDisks(rows, n, &before, &before, 1));

    memcpy(before.Units, units, sizeof(units));
    before.Count = sizeof(units) / sizeof(units[0]);
    after = before;
    assert(WhInventoryBindDisks(rows, n, &before, &after, 1) == 3);
    assert(rows[0].DiskNumber == 1 && rows[0].StorageNode == 33 && rows[0].ControllerNode == 9);
    assert(rows[1].DiskNumber == 5 && rows[1].StorageNode == 46 && rows[1].ControllerNode == 12);
    assert(rows[2].DiskNumber == 6 && rows[2].Lun == 1);

    memcpy(rows, candidates, sizeof(rows));
    assert(!WhInventoryBindDisks(rows, n, &before, &after, 0)); /* withdrawal and republish */
    after.Units[0].Controller = 17;
    --after.Count;                 /* withdrawn unit */
    assert(WhInventoryBindDisks(rows, n, &before, &after, 1) == 1 && rows[0].DiskNumber == 5);

    memcpy(rows, candidates, sizeof(rows));
    after.Units[after.Count++] = after.Units[1];
    after.Units[after.Count - 1].Storage = 67;
    assert(!WhInventoryBindDisks(rows, n, &before, &after, 1)); /* conflicting target */
    after = before;
    WhInventoryPortOrigin(&after.Ports[2], 9, 33, 0);
    assert(!WhInventoryBindDisks(rows, n, &before, &after, 1)); /* conflicting port */
}

static void disks(void)
{
    WH_INV_STORAGE before = {0}, after;
    WK_HOST_INV_DISK disks[] = {
        {0, 0, 5, 0, 2, 0, 3}, {0, 0, 5, 0, 2, 1, 8}, {0, 0, 7, 1, 0, 0, 9},
        {0, 0, 6, 0, 0, 0, 10}, {0, 0, 8, 0, 0, 0, 11}, {0, 0, 9, 0, 0, 0, 12},
        {0, 0, 10, 0, 0, 0, 13}, {0, 0, 10, 0, 0, 0, 14}, {0, 0, 256, 0, 0, 0, 15}
    };
    union {
        WK_HOST_INV_HEADER_V2 Header;
        unsigned char Buffer[128];
    } reply;
    unsigned int got, i, count;
    FILE *out;
    char *text = NULL;
    size_t length = 0;

    WhInventoryOrigin(&before.Ports[5], 1, 2);
    WhInventoryOrigin(&before.Ports[6], WK_HOST_INV_UNKNOWN, WK_HOST_INV_UNKNOWN);
    WhInventoryOrigin(&before.Ports[7], 15, 20);
    WhInventoryOrigin(&before.Ports[8], 1, 2);
    WhInventoryOrigin(&before.Ports[9], 1, 2);
    WhInventoryOrigin(&before.Ports[10], 1, 2);
    after = before;
    after.Ports[8].Count = 0;                    /* removed or retired */
    WhInventoryOrigin(&after.Ports[9], 1, 2);    /* ambiguous */
    count = WhInventoryUniqueDisks(disks, sizeof(disks) / sizeof(disks[0]));
    assert(count == 7);
    count = WhInventoryBindDisks(disks, count, &before, &after, 0); /* a shared change leaves dedicated ports eligible */
    assert(count == 3);
    assert(disks[0].DiskNumber == 3 && disks[0].ControllerNode == 1 && disks[0].StorageNode == 2);
    assert(disks[1].DiskNumber == 8 && disks[1].Lun == 1);
    assert(disks[2].DiskNumber == 9 && disks[2].ControllerNode == 15 && disks[2].StorageNode == 20);
    after.Ports[5].StorageNode = 3;
    assert(WhInventoryBindDisks(disks, count, &before, &after, 1) == 1);
    assert(disks[0].DiskNumber == 9);
    assert(!WhInventoryBindDisks(disks, WH_INV_DISK_MAX + 1, &before, &after, 1));

    memset(&reply, 0xa5, sizeof(reply));
    assert(WhInventoryReply(&reply, 31, 40, 1, 0, 0, 0, 1, &got) == WH_INV_REPLY_SMALL && !got);
    assert(WhInventoryReply(&reply, 32, 40, 1, 0, 0, 0, 1, &got) == WH_INV_REPLY_HEADER);
    assert(got == 32 && hcInventoryCheck(&reply.Header.Prefix, got, 32) == HC_INV_RETRY);
    assert(WhInventoryReply(&reply, 40, 44, 1, 0, 0, 0, 1, &got) == WH_INV_REPLY_HEADER);
    assert(got == 32 && hcInventoryCheck(&reply.Header.Prefix, got, 40) == HC_INV_RETRY);
    for (i = got; i < sizeof(reply.Buffer); ++i) assert(reply.Buffer[i] == 0xa5);
    assert(WhInventoryReply(&reply, 72, 44, 1, 0, 0, 0, 1, &got) == WH_INV_REPLY_FULL);
    assert(got == 72 && reply.Header.DiskCount == 1 && reply.Header.DiskSize == 28);
    for (i = sizeof(reply.Header); i < got; ++i) assert(reply.Buffer[i] == 0);
    assert(reply.Buffer[got] == 0xa5);
    assert(hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_FULL);
    memcpy(reply.Buffer + 44, &disks[0], sizeof(disks[0]));
    out = open_memstream(&text, &length);
    assert(out && hcInventoryPrint(out, &reply.Header.Prefix, 1));
    assert(!fclose(out) && !strcmp(text, "H\t2\t0\t0\t0\t1\nD\t15\t20\t7\t1\t0\t0\t9\n"));
    free(text);
    text = NULL;
    out = open_memstream(&text, &length);
    assert(out && hcInventoryPrint(out, &reply.Header.Prefix, 0));
    assert(!fclose(out) && strstr(text, "\\Device\\Harddisk9: SCSI port 7, path 1, target 0, LUN 0"));
    free(text);

    reply.Header.DiskCount = 2;
    assert(hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_BAD);
    reply.Header.DiskCount = 1;
    reply.Header.DiskSize = 0;
    assert(hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_BAD);
    reply.Header.DiskSize = 29;
    assert(hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_BAD);
    assert(WhInventoryReply(&reply, 40, 40, 1, 0, 0, 0, WK_HOST_INV_UNKNOWN, &got) == WH_INV_REPLY_INVALID);
    assert(WhInventoryReply(&reply, 40, 40, 1, 0, 0, 0, 0, &got) == WH_INV_REPLY_FULL);
    assert(got == 40 && hcInventoryCheck(&reply.Header.Prefix, got, got) == HC_INV_FULL);
}

int main(void)
{
    names();
    diskClassAliases();
    summaryChanges();
    negotiation();
    capture();
    format();
    compatibility();
    disks();
    sharedDisks();
    registrations();
    puts("WDMHOST controller inventory checks passed");
    return 0;
}
