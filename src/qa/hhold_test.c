/* Which drivers wait while the host starts with Windows (host/hhold.h,
 * design record 0190, section 6).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/hhold.h"

static unsigned checks, failures;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++failures; printf("line %d: %s\n", __LINE__, #expr); } } while (0)

/* '|' ends a string of a list. */
static const WH_WCHAR *wide(int slot, const char *text)
{
    static WH_WCHAR out[3][256];
    unsigned i;
    memset(out[slot], 0, sizeof(out[slot]));
    for (i = 0; text[i]; ++i) out[slot][i] = text[i] == '|' ? 0 : (unsigned char)text[i];
    return out[slot];
}

/* As holdEarly in hmain.c: any ID does. */
static int early(const WH_WCHAR *ids, const WH_WCHAR *name, const WH_WCHAR *guid)
{
    int found = 0;
    for (; *ids; ++ids) {
        found |= WhHoldEarly(ids, name, guid);
        while (*ids) ++ids;
    }
    return found;
}

int main(void)
{
    static const struct { const char *ids, *name, *guid; int early; } drivers[] = {
        /* the drivers of rdc-usb-windows, by their INFs: controllers, hubs' and input */
        { "PCI\\CC_0C0330|PCI\\VEN_1002&DEV_7316", "USB", "{36FC9E60-C465-11CF-8056-444553540000}", 1 },
        { "PCI\\CC_0C0300|PCI\\CC_0C0310|PCI\\CC_0C0320|USB\\RDCUEHCI_COMPOSITE", "USB", "", 1 },
        { "PCI\\CC_0C0340|PCI\\VEN_1022&DEV_1120", "System", "{4D36E97D-E325-11CE-BFC1-08002BE10318}", 1 },
        { "USB\\CLASS_03|USB\\CLASS_03&SUBCLASS_01", "HIDClass", "{745a17a0-74d3-11d0-b6fe-00a0c90f57da}", 1 },
        /* and storage, printer, serial, sound */
        { "USB\\CLASS_08|USB\\VID_0BDA&PID_0129", "USB", "{36FC9E60-C465-11CF-8056-444553540000}", 0 },
        { "USB\\CLASS_07&SUBCLASS_01&PROT_01", "USB", "{36FC9E60-C465-11CF-8056-444553540000}", 0 },
        { "USB\\CLASS_02&SUBCLASS_02|USB\\VID_0403&PID_6001", "Ports", "{4D36E978-E325-11CE-BFC1-08002BE10318}", 0 },
        { "USB\\CLASS_01", "MEDIA", "{4D36E96C-E325-11CE-BFC1-08002BE10318}", 0 },
        /* a touch screen of rdc-winhid: by its INF, and by a HID child's ID without one */
        { "USB\\VID_0430&PID_056A", "HIDClass", "", 1 }, { "HID\\VID_0430&PID_056A", "", "", 1 },
        /* input by its class alone, by name or by GUID, in any case */
        { "USB\\VID_0430&PID_0005", "Keyboard", "", 1 }, { "USB\\VID_0430&PID_0100", "mouse", "", 1 },
        { "ROOT\\X", "", "{4d36e96b-e325-11ce-bfc1-08002be10318}", 1 }, { "ROOT\\X", "", "{4D36E96F-E325-11CE-BFC1-08002BE10318}", 1 },
        { "ROOT\\X", "", "{745A17A0-74D3-11D0-B6FE-00A0C90F57DA}", 1 },
        /* another maker's controller, by class and a PCI ID, and hub */
        { "PCI\\VEN_1033&DEV_0194", "USB", "", 1 }, { "PCI\\VEN_1033&DEV_0194", "", "{36fc9e60-c465-11cf-8056-444553540000}", 1 },
        { "USB\\VID_1&PID_1|USB\\ROOT_HUB", "", "", 1 }, { "USB\\Class_09&SubClass_00", "", "", 1 },
        { "PCI\\CC_0604", "", "", 1 }, { "PCI\\VEN_8086&DEV_1133&CC_0604", "System", "", 1 },
        { "USB\\VID_1&CC_06", "", "", 0 }, { "PCI\\VEN_1&DEV_1&CC_0106", "", "", 0 },
        /* unknown, or nothing said: later */
        { "PCI\\VEN_1033&DEV_0194", "", "", 0 }, { "PCI\\CC_0100", "SCSIAdapter", "", 0 }, { "PCI\\CC_0C04", "", "", 0 },
        { "PCI\\CC_0401", "MEDIA", "", 0 }, { "ROOT\\HIDDEN", "System", "", 0 }, { "HIDX\\1", "Mouse2", "", 0 },
        { "", "", "", 0 }, { "", "USB", "", 0 },
    };
    static const unsigned short guarded = 0x5a5a;
    WH_WCHAR list[12];
    unsigned i;
    memset(list, 0, sizeof(list));
    CHECK(!list[WhHoldFind(list, wide(0, "a"))]);
    CHECK(WhHoldAdd(list, 10, wide(0, "abc")) && WhHoldAdd(list, 10, wide(0, "")) && WhHoldAdd(list, 10, wide(0, "ABC")));
    list[10] = guarded;
    CHECK(WhHoldFind(list, wide(0, "x")) == 4 && !WhHoldAdd(list, 10, wide(0, "defgh")) && !list[4]);
    CHECK(WhHoldAdd(list, 10, wide(0, "defg")) && list[10] == guarded && !list[8] && !list[9]);
    CHECK(list[WhHoldFind(list, wide(0, "DEFG"))] && list[WhHoldFind(list, wide(0, "Abc"))]);
    CHECK(!list[WhHoldFind(list, wide(0, "ab"))] && !list[WhHoldFind(list, wide(0, "defgh"))] && !WhHoldAdd(list, 10, wide(0, "h")));
    for (i = 0; i < sizeof(drivers) / sizeof(drivers[0]); ++i) {
        CHECK(early(wide(0, drivers[i].ids), wide(1, drivers[i].name), wide(2, drivers[i].guid)) == drivers[i].early);
        if (failures) { printf("  driver %u\n", i); break; }
    }
    CHECK(WhHoldWanted(0x0310, 1, 0) && WhHoldWanted(0x0400, 1, 0) && !WhHoldWanted(0x0500, 1, 0));
    CHECK(!WhHoldWanted(0x0400, 0, 0) && !WhHoldWanted(0x0400, 2, 0) && !WhHoldWanted(0x0400, 3, 0));
    CHECK(!WhHoldWanted(0x0400, 1, 1));
    CHECK(WhHoldStep(0, 0, 0) == WH_HOLD_WAIT && WhHoldStep(0, 0, WH_HOLD_LIMIT_MS - 1) == WH_HOLD_WAIT);
    CHECK(WhHoldStep(0, 0, WH_HOLD_LIMIT_MS) == WH_HOLD_TIMEOUT && WhHoldStep(0, 1, WH_HOLD_LIMIT_MS) == WH_HOLD_LETTERS);
    CHECK(WhHoldStep(0, 1, 0) == WH_HOLD_LETTERS && WhHoldStep(1, 1, WH_HOLD_LIMIT_MS) == WH_HOLD_STOP);
    printf("hhold_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
