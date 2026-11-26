/* Host test of the driver host's pure Plug and Play logic (src/host/htree.c,
 * design record 0003): driver ranking by IDs, the PCI walk through bridges,
 * BAR decoding with 64-bit BARs, the post-order of a teardown and the WDM
 * version answer.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/htree.h"
#include "../include/wkvercap.h"

static int failures, checks;

#define CHECK(cond) do { ++checks; if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

/* An ASCII multi-string ("a\0b\0\0") as WH_WCHAR. */
static const WH_WCHAR *wide(const char *text, size_t bytes, WH_WCHAR *out)
{
    size_t i;
    for (i = 0; i < bytes; ++i) out[i] = (unsigned char)text[i];
    return out;
}
#define W(buf, lit) wide(lit, sizeof(lit), buf)

static void testIds(void)
{
    WH_WCHAR d[256], h[256], c[256], k[64];
    const WH_WCHAR *driver = W(d, "PCI\\CC_0C0330\0USB\\RDCUXHCI_ROOT_HUB\0PCI\\VEN_1B36&DEV_000D\0");
    const WH_WCHAR *hw = W(h, "PCI\\VEN_1B36&DEV_000D&SUBSYS_11001AF4&REV_01\0pci\\ven_1b36&dev_000d\0");
    const WH_WCHAR *compat = W(c, "PCI\\VEN_1B36&CC_0C03\0PCI\\CC_0C0330\0PCI\\CC_0C03\0");
    CHECK(WhIdRank(driver, hw, compat) == 1);                       /* second hardware ID, any case */
    CHECK(WhIdRank(W(d, "PCI\\CC_0C0330\0"), hw, compat) == WH_RANK_COMPATIBLE + 1);
    CHECK(WhIdRank(W(d, "PCI\\CC_0C0320\0"), hw, compat) == WH_RANK_NONE);
    CHECK(WhIdRank(NULL, hw, compat) == WH_RANK_NONE);
    CHECK(WhIdRank(W(d, "WKBUS\\CHILD\0"), W(h, "WKBUS\\CHILD1\0WKBUS\\CHILD\0"), NULL) == 1);
    CHECK(WhMultiLength(W(h, "AB\0C\0")) == 6);
    CHECK(WhMultiLength(W(h, "\0")) == 1);
    CHECK(WhIdEqual(W(h, "usb\\Root_Hub\0"), W(c, "USB\\ROOT_HUB\0")));
    CHECK(!WhIdEqual(W(h, "USB\\ROOT\0"), W(c, "USB\\ROOT_HUB\0")));
    CHECK(WhIdKeyName(W(h, "USB\\RDCUXHCI_ROOT_HUB\0"), k, 64) == 21);
    CHECK(k[3] == '#' && k[21] == 0);
    CHECK(WhIdKeyName(W(h, "ABCDEF\0"), k, 4) == 3 && k[3] == 0);
    /* FNV-1a of "A" is 0xc40bf6cc; case does not change a key's hash. */
    CHECK(WhKeyHash(W(h, "A\0")) == 0xc40bf6ccu);
    CHECK(WhKeyHash(W(h, "pci#3\0")) == WhKeyHash(W(c, "PCI#3\0")));
    CHECK(WhKeyHash(W(h, "0\0")) != WhKeyHash(W(c, "1\0")));
    CHECK(WhKeyHash(NULL) == 2166136261u);
}

/* A configuration space: bus 0 holds a host bridge, a multifunction device
 * with functions 0 and 2, a bridge to bus 5, an unconfigured bridge
 * (secondary 0) and a bridge naming bus 0 again; bus 5 a bridge to bus 9 and
 * a device; bus 9 an xHCI and a bridge back to bus 5. */
typedef struct { unsigned bus, slot, function, header, secondary; } FAKE;
static const FAKE fakes[] = {
    { 0, 0, 0, 0x00, 0 },
    { 0, 1, 0, 0x80, 0 }, { 0, 1, 2, 0x00, 0 },
    { 0, 2, 0, 0x01, 5 },
    { 0, 3, 0, 0x01, 0 },
    { 0, 4, 0, 0x01, 0 },
    { 5, 0, 0, 0x01, 9 }, { 5, 1, 0, 0x00, 0 },
    { 9, 0, 0, 0x00, 0 }, { 9, 1, 0, 0x01, 5 },
    { 7, 0, 0, 0x00, 0 },                       /* not behind any bridge: not reached */
};
#define FAKES (sizeof(fakes) / sizeof(fakes[0]))
static unsigned reads;

static WH_U32 fakeRead(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset)
{
    size_t i;
    (void)context;
    ++reads;
    for (i = 0; i < FAKES; ++i)
        if (fakes[i].bus == bus && fakes[i].slot == slot && fakes[i].function == function) {
            if (offset == 0) return 0x00d1b36u;
            if (offset == 0x0c) return fakes[i].header << 16;
            if (offset == 0x18) return (fakes[i].secondary << 8) | bus;
            return 0;
        }
    return 0xffffffffu;
}

static char order[256];
static void fakeVisit(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function)
{
    char item[16];
    (void)context;
    sprintf(item, "%u:%u.%u ", bus, slot, function);
    strcat(order, item);
}

static void testWalk(void)
{
    WH_PCI_WALK walk;
    WhPciWalkInit(&walk);
    WhPciWalkAddBus(&walk, 0);
    WhPciWalkAddBus(&walk, 0);
    CHECK(walk.Count == 1);
    order[0] = 0;
    CHECK(WhPciWalk(&walk, fakeRead, NULL, fakeVisit, NULL) == 10);
    CHECK(!strcmp(order, "0:0.0 0:1.0 0:1.2 0:2.0 0:3.0 0:4.0 5:0.0 5:1.0 9:0.0 9:1.0 "));
    CHECK(walk.Count == 3 && walk.Order[1] == 5 && walk.Order[2] == 9);
    /* A root the HAL names (bus 7) is walked when it is added. */
    WhPciWalkInit(&walk);
    WhPciWalkAddBus(&walk, 7);
    order[0] = 0;
    CHECK(WhPciWalk(&walk, fakeRead, NULL, fakeVisit, NULL) == 1);
    CHECK(!strcmp(order, "7:0.0 "));
    WhPciWalkAddBus(&walk, 256);
    CHECK(walk.Count == 1);
}

static void testBars(void)
{
    WH_BAR b;
    /* I/O BAR of 32 ports at 0xc000, upper bits not implemented. */
    CHECK(WhBarDecode(0xc001, 0xffe1, 0, 0, &b) == 1);
    CHECK(b.Kind == WH_BAR_IO && b.Base == 0xc000 && b.Length == 32 && WhBarUsable(&b));
    /* 32-bit memory, 16 KB, prefetchable. */
    CHECK(WhBarDecode(0xfebf0008u, 0xffffc008u, 0, 0, &b) == 1);
    CHECK(b.Kind == WH_BAR_MEM32 && b.Prefetchable && b.Base == 0xfebf0000u && b.Length == 0x4000 && WhBarUsable(&b));
    /* 64-bit memory below 4 GB (qemu-xhci's BAR 0): two registers. */
    CHECK(WhBarDecode(0xfebf4004u, 0xffffc004u, 0, 0xffffffffu, &b) == 2);
    CHECK(b.Kind == WH_BAR_MEM64 && b.Base == 0xfebf4000u && b.Length == 0x4000 && WhBarUsable(&b));
    /* The same BAR placed above 4 GB: decoded whole, not usable here. */
    CHECK(WhBarDecode(0x00000004u, 0xffffc004u, 0x8u, 0xffffffffu, &b) == 2);
    CHECK(b.Base == 0x800000000ull && !WhBarUsable(&b));
    /* A 64-bit BAR of 8 GB: its length cannot be carried. */
    CHECK(WhBarDecode(0x0000000cu, 0x0000000cu, 0x0u, 0xfffffffeu, &b) == 2);
    CHECK(b.Length == 0x200000000ull && !WhBarUsable(&b));
    /* A 64-bit BAR ending exactly at 4 GB is usable; one byte more is not. */
    CHECK(WhBarDecode(0xffffc004u, 0xffffc004u, 0, 0xffffffffu, &b) == 2 && WhBarUsable(&b));
    /* An unimplemented register. */
    CHECK(WhBarDecode(0, 0, 0, 0, &b) == 1 && b.Kind == WH_BAR_NONE && !WhBarUsable(&b));
}

typedef struct NODE { const char *Name; struct NODE *Parent, *Child, *Sibling; } NODE;
static void *firstChild(void *n) { return ((NODE *)n)->Child; }
static void *nextSibling(void *n) { return ((NODE *)n)->Sibling; }
static void *parent(void *n) { return ((NODE *)n)->Parent; }
static const WH_TREE_OPS ops = { firstChild, nextSibling, parent };

static void walkTree(NODE *root, char *out)
{
    void *n;
    out[0] = 0;
    for (n = WhPostOrderFirst(&ops, root); n; n = WhPostOrderNext(&ops, root, n)) strcat(out, ((NODE *)n)->Name);
}

static void testPostOrder(void)
{
    /* A(B(D,E),C(F)) */
    NODE a = { "A", NULL, NULL, NULL }, b = { "B", &a, NULL, NULL }, c = { "C", &a, NULL, NULL };
    NODE d = { "D", &b, NULL, NULL }, e = { "E", &b, NULL, NULL }, f = { "F", &c, NULL, NULL };
    char out[16];
    a.Child = &b; b.Sibling = &c; b.Child = &d; d.Sibling = &e; c.Child = &f;
    walkTree(&a, out);
    CHECK(!strcmp(out, "DEBFCA"));
    walkTree(&b, out);                         /* a subtree stops at its root */
    CHECK(!strcmp(out, "DEB"));
    walkTree(&f, out);
    CHECK(!strcmp(out, "F"));
    CHECK(WhPostOrderFirst(&ops, NULL) == NULL);
}

static void testVersion(void)
{
    CHECK(WhWdmVersionAvailable(1, 0x00));
    CHECK(WhWdmVersionAvailable(1, 0x05));
    CHECK(WhWdmVersionAvailable(1, 0x10));
    CHECK(!WhWdmVersionAvailable(1, 0x20));
    CHECK(!WhWdmVersionAvailable(6, 0));
    CHECK(WhWdmVersionAvailable(0, 0xff));
    CHECK(WH_USBDI_VERSION == 0x300 && WH_USB_VERSION == 0x110);
}

/* Design record 0006, section 3 and 4.1: the choice of a hosted image's level. */
static void testLevels(void)
{
    WH_LEVEL_VALUE none = { 0, 0 }, own10 = { 1, 0x100 }, own110 = { 1, 0x110 }, own120 = { 1, 0x120 },
                   bad = { 1, 0x105 }, zero = { 1, 0 };
    unsigned why, notes;
    CHECK(WH_LEVEL_HOST == 0x110);
    /* Automatic without a value. */
    CHECK(WhLevelChoose(none, none, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && !notes);
    /* Its own value first, lowering. */
    CHECK(WhLevelChoose(own10, none, 0x110, 0, &why, &notes) == 0x100 && why == WH_WHY_OWN && !notes);
    CHECK(WhLevelChoose(own10, own110, 0x110, 0, &why, &notes) == 0x100 && why == WH_WHY_OWN && !notes);
    CHECK(WhLevelChoose(own110, own10, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_OWN && !notes);
    /* It never raises: above the host's level is the host's, noted. */
    CHECK(WhLevelChoose(own120, none, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_OWN && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChoose(none, own120, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_SYSTEM && notes == WH_NOTE_NOT_RAISED);
    /* Once 1.20 is reported, 1.10 lowers and 1.20 is taken as asked. */
    CHECK(WhLevelChoose(own110, none, 0x120, 0, &why, &notes) == 0x110 && why == WH_WHY_OWN && !notes);
    CHECK(WhLevelChoose(none, own110, 0x120, 0, &why, &notes) == 0x110 && why == WH_WHY_SYSTEM && !notes);
    /* Not understood: as if there were none, the system's value behind it. */
    CHECK(WhLevelChoose(bad, none, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && notes == WH_NOTE_OWN_NOT_UNDERSTOOD);
    CHECK(WhLevelChoose(zero, own110, 0x120, 0, &why, &notes) == 0x110 && why == WH_WHY_SYSTEM && notes == WH_NOTE_OWN_NOT_UNDERSTOOD);
    CHECK(WhLevelChoose(none, bad, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && notes == WH_NOTE_SYSTEM_NOT_UNDERSTOOD);
    CHECK(WhLevelChoose(bad, bad, 0x110, 0, &why, &notes) == 0x110 &&
          notes == (WH_NOTE_OWN_NOT_UNDERSTOOD | WH_NOTE_SYSTEM_NOT_UNDERSTOOD));
    /* A system-wide 1.0 is not honoured (question 51); an image's own is. */
    CHECK(WhLevelChoose(none, own10, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && notes == WH_NOTE_SYSTEM_10);
    CHECK(WhLevelChoose(own10, own10, 0x110, 0, &why, &notes) == 0x100 && why == WH_WHY_OWN && !notes);
    /* Ignored: automatic, noted only where a value was there. */
    CHECK(WhLevelChoose(own10, none, 0x110, 1, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && notes == WH_NOTE_IGNORED);
    CHECK(WhLevelChoose(none, own110, 0x110, 1, &why, &notes) == 0x110 && notes == WH_NOTE_IGNORED);
    CHECK(WhLevelChoose(none, none, 0x110, 1, &why, &notes) == 0x110 && !notes);
    /* The mark: the level kept only when it was written and flushed. */
    why = WH_WHY_OWN; notes = 0;
    CHECK(WhLevelAfterMark(0x100, 0x110, 1, 1, &why, &notes) == 0x100 && why == WH_WHY_OWN && !notes);
    CHECK(WhLevelAfterMark(0x100, 0x110, 0, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && notes == WH_NOTE_NO_MARK);
    why = WH_WHY_SYSTEM; notes = WH_NOTE_NOT_RAISED;
    CHECK(WhLevelAfterMark(0x100, 0x110, 1, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC &&
          notes == (WH_NOTE_NOT_RAISED | WH_NOTE_NO_MARK));
    why = WH_WHY_OWN; notes = 0;
    CHECK(WhLevelAfterMark(0x110, 0x110, 0, 0, &why, &notes) == 0x110 && why == WH_WHY_OWN && !notes);
    /* A library's entry: its file name without the last extension. */
    CHECK(WhLibraryEntryLength("wklvlib.sys") == 7 && WhLibraryEntryLength("foo.bar.sys") == 7 &&
          !strncmp("foo.bar.sys", "foo.bar", WhLibraryEntryLength("foo.bar.sys")));
    CHECK(WhLibraryEntryLength("noext") == 5 && WhLibraryEntryLength(".sys") == 4 && WhLibraryEntryLength("") == 0);
    /* The answers at each level. */
    CHECK(WhLevelAvailable(0x100, 1, 0) && !WhLevelAvailable(0x100, 1, 5) && !WhLevelAvailable(0x100, 1, 0x10));
    CHECK(WhLevelAvailable(0x110, 1, 0x10) && !WhLevelAvailable(0x110, 1, 0x20) && WhLevelAvailable(0x120, 1, 0x20));
    CHECK(WhLevelAvailable(0x100, 0, 0xff) && !WhLevelAvailable(0x120, 2, 0));
}

/* Design record 0006, section 13: the maximum reported level, WdmMaxLevel. */
static void testCap(void)
{
    WH_LEVEL_VALUE none = { 0, 0 }, own10 = { 1, 0x100 }, own110 = { 1, 0x110 }, own120 = { 1, 0x120 },
                   cap10 = { 1, 0x100 }, cap110 = { 1, 0x110 }, cap120 = { 1, 0x120 }, capBad = { 1, 0x105 },
                   capZero = { 1, 0 }, cap5 = { 1, 0x500 };
    unsigned why, notes, capNotes;
    /* No cap: exactly the choice without it. */
    CHECK(WhLevelChooseCapped(none, none, 0x110, none, 0, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && !notes && !capNotes);
    CHECK(WhLevelChooseCapped(own10, none, 0x110, none, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_OWN && !notes && !capNotes);
    /* A cap lowers what is automatic: the image is told it, and why. */
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_CAP && !notes && capNotes == WKVC_NOTE_LOWERED);
    /* A system-wide 1.0 beside a cap of 1.0 is honoured: it is the cap. */
    CHECK(WhLevelChooseCapped(none, own10, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_SYSTEM && !notes);
    /* The same without the cap is still not honoured (question 51). */
    CHECK(WhLevelChooseCapped(none, own10, 0x110, none, 0, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && notes == WH_NOTE_SYSTEM_10);
    /* An image's own value above the cap is lowered to it, noted; below it, its own. */
    CHECK(WhLevelChooseCapped(own110, none, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_OWN && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChooseCapped(own120, none, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_OWN && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChooseCapped(own10, none, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100 &&
          why == WH_WHY_OWN && !notes);
    /* With the host at 1.20 a cap of 1.10 lowers 1.20 and leaves 1.10 and 1.0. */
    CHECK(WhLevelChooseCapped(none, none, 0x120, cap110, 0, &why, &notes, &capNotes) == 0x110 && why == WH_WHY_CAP);
    CHECK(WhLevelChooseCapped(own120, none, 0x120, cap110, 0, &why, &notes, &capNotes) == 0x110 &&
          notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChooseCapped(own10, none, 0x120, cap110, 0, &why, &notes, &capNotes) == 0x100 && why == WH_WHY_OWN);
    /* Never raised: a cap above the host's, or at it, changes nothing; one that is no level too. */
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap120, 0, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && capNotes == WKVC_NOTE_ABOVE);
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap110, 0, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && !capNotes);
    CHECK(WhLevelChooseCapped(none, none, 0x110, capBad, 0, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && capNotes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WhLevelChooseCapped(none, none, 0x110, capZero, 0, &why, &notes, &capNotes) == 0x110 &&
          capNotes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap5, 0, &why, &notes, &capNotes) == 0x110 &&
          capNotes == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WhLevelChooseCapped(own110, none, 0x110, cap120, 0, &why, &notes, &capNotes) == 0x110 && why == WH_WHY_OWN);
    /* Ignored with the other level settings: the host's level, noted where a value was there. */
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap10, 1, &why, &notes, &capNotes) == 0x110 &&
          why == WH_WHY_AUTOMATIC && notes == WH_NOTE_IGNORED && !capNotes);
    CHECK(WhLevelChooseCapped(none, none, 0x110, none, 1, &why, &notes, &capNotes) == 0x110 && !notes);
    /* The mark: a capped level is one that differs from the host's, so it needs the mark and is dropped without it. */
    CHECK(WhLevelChooseCapped(none, none, 0x110, cap10, 0, &why, &notes, &capNotes) == 0x100);
    CHECK(WhLevelAfterMark(0x100, 0x110, 1, 1, &why, &notes) == 0x100 && why == WH_WHY_CAP && !notes);
    CHECK(WhLevelAfterMark(0x100, 0x110, 0, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC &&
          notes == WH_NOTE_NO_MARK);
    /* A registry value as a setting: not found is none; only a REG_DWORD of four bytes is its
     * value; anything else is there and no level, so that it is ignored and said so. */
    {
        WH_LEVEL_VALUE v = WhLevelValueOf(0, 0, 0, 0);
        CHECK(!v.Have);
        v = WhLevelValueOf(1, 4, 4, 0x100);
        CHECK(v.Have && v.Value == 0x100);
        v = WhLevelValueOf(1, 4, 2, 0x100);                    /* a short DWORD: 00 01 read as 0x100 */
        CHECK(v.Have && v.Value == 0);
        v = WhLevelValueOf(1, 4, 8, 0x100);                    /* too long */
        CHECK(v.Have && v.Value == 0);
        v = WhLevelValueOf(1, 1, 4, 0x100);                    /* REG_SZ */
        CHECK(v.Have && v.Value == 0);
        v = WhLevelValueOf(1, 3, 4, 0x110);                    /* REG_BINARY */
        CHECK(v.Have && v.Value == 0);
        v = WhLevelValueOf(1, 0, 0, 0x110);                    /* a failed read of a value that is there */
        CHECK(v.Have && v.Value == 0);
        v = WhLevelValueOf(1, 4, 4, 0x100);
        CHECK(WhLevelChooseCapped(none, none, 0x110, v, 0, &why, &notes, &capNotes) == 0x100 && why == WH_WHY_CAP);
        v = WhLevelValueOf(1, 4, 2, 0x100);
        CHECK(WhLevelChooseCapped(none, none, 0x110, v, 0, &why, &notes, &capNotes) == 0x110 &&
              why == WH_WHY_AUTOMATIC && capNotes == WKVC_NOTE_NOT_UNDERSTOOD);
    }
    /* The answers a capped image gets: 1.10's names are asked for, 1.0 says no. */
    CHECK(!WhLevelAvailable(0x100, 1, 0x10) && WhLevelAvailable(0x100, 1, 0));
}

/* WINUSB beside the host (design record 0026). */
static WH_REG_READ reg(int kind, WH_U32 value) { WH_REG_READ r; r.Kind = kind; r.Value = value; return r; }

static void testWinUsb(void)
{
    static const WH_U32 kinds[4] = { 0x0c0300, 0x0c0310, 0x0c0320, 0x0c0330 };
    WH_REG_READ absent = reg(WH_REG_ABSENT, 0), unknown = reg(WH_REG_UNKNOWN, 0);
    WH_WINUSB w;
    WH_U32 mask, start;
    int from, k, bad;
    /* Present: its device; else its service key with each Start but 4, or
     * none; a key or a Start that cannot be read counts as present. */
    CHECK(WhWinUsbPresent(1, WH_REG_ABSENT, absent) && WhWinUsbPresent(1, WH_REG_VALUE, reg(WH_REG_VALUE, 4)));
    for (start = 0; start < 4; ++start) CHECK(WhWinUsbPresent(0, WH_REG_VALUE, reg(WH_REG_VALUE, start)));
    CHECK(WhWinUsbPresent(0, WH_REG_VALUE, absent) && WhWinUsbPresent(0, WH_REG_VALUE, unknown));
    CHECK(WhWinUsbPresent(0, WH_REG_UNKNOWN, absent) && WhWinUsbPresent(0, WH_REG_UNKNOWN, reg(WH_REG_VALUE, 4)));
    CHECK(!WhWinUsbPresent(0, WH_REG_VALUE, reg(WH_REG_VALUE, 4)) && !WhWinUsbPresent(0, WH_REG_ABSENT, absent));
    /* A setting: Parameters first, then the service key; all ones absent;
     * a read neither absent nor a value stops at not set. */
    CHECK(WhWinUsbSetting(reg(WH_REG_VALUE, 0), reg(WH_REG_VALUE, 8), &from) == 0 && !from);
    CHECK(WhWinUsbSetting(absent, reg(WH_REG_VALUE, 8), &from) == 8 && from);
    CHECK(WhWinUsbSetting(reg(WH_REG_VALUE, WH_WINUSB_NOT_SET), reg(WH_REG_VALUE, 8), &from) == 8 && from);
    CHECK(WhWinUsbSetting(unknown, reg(WH_REG_VALUE, 8), &from) == WH_WINUSB_NOT_SET && !from);
    CHECK(WhWinUsbSetting(absent, unknown, &from) == WH_WINUSB_NOT_SET && !from);
    CHECK(WhWinUsbSetting(absent, absent, &from) == WH_WINUSB_NOT_SET && !from);
    /* Loaded: its device found, or a lookup that failed other than by the
     * name not being there. */
    CHECK(WhWinUsbLoaded(WH_REG_VALUE) && WhWinUsbLoaded(WH_REG_UNKNOWN) && !WhWinUsbLoaded(WH_REG_ABSENT));
    /* Absent: it takes nothing. */
    w.Present = 0; w.DisableControllers = WH_WINUSB_NOT_SET; w.DisableTbt = WH_WINUSB_NOT_SET;
    CHECK(!WhWinUsbTakes(&w, 0x1b36, 0x000d, 0x0c0330) && !WhWinUsbTakes(&w, 0x8086, 0x15bf, 0x088000));
    /* Each kind against every DisableControllers mask: taken exactly when
     * its own bit is clear. */
    w.Present = 1;
    bad = 0;
    for (mask = 0; mask < 16; ++mask) {
        w.DisableControllers = mask;
        for (k = 0; k < 4; ++k)
            if (WhWinUsbTakes(&w, 0x1b36, 0x000d, kinds[k]) != !(mask & (1u << k))) ++bad;
    }
    CHECK(bad == 0);
    w.DisableControllers = WH_WINUSB_NOT_SET;
    for (k = 0; k < 4; ++k) CHECK(WhWinUsbTakes(&w, 0x1b36, 0x000d, kinds[k]));
    /* Present with no settings: every USB4 host interface, every Intel 0880,
     * every Intel ID of the table but the three shared with bridges. */
    CHECK(WhWinUsbTakes(&w, 0x1022, 0x1668, 0x0c0340) && WhWinUsbTakes(&w, 0x8086, 0x1234, 0x088000));
    CHECK(WhWinUsbTakes(&w, 0x8086, 0x15e8, 0x060400) && WhWinUsbTakes(&w, 0x8086, 0x5784, 0x000000));
    CHECK(WhWinUsbTakes(&w, 0x8086, 0x1513, 0x088000) && !WhWinUsbTakes(&w, 0x8086, 0x1513, 0x060400));
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x1547, 0x060400) && !WhWinUsbTakes(&w, 0x8086, 0x1548, 0x060400));
    /* Not its: a USB device controller, an unspecified interface, another
     * vendor's 0880 or table ID, an Intel bridge outside the table. */
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x1234, 0x0c03fe) && !WhWinUsbTakes(&w, 0x8086, 0x1234, 0x0c0380));
    CHECK(!WhWinUsbTakes(&w, 0x1022, 0x1234, 0x088000) && !WhWinUsbTakes(&w, 0x1022, 0x15bf, 0x088000));
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x1234, 0x060400) && !WhWinUsbTakes(&w, 0x1b36, 0x0001, 0x00ff00));
    /* DisableTbt: not set and 0 take, 1 leaves the host interfaces, and
     * only those. */
    w.DisableTbt = 0;
    CHECK(WhWinUsbTakes(&w, 0x1022, 0x1668, 0x0c0340) && WhWinUsbTakes(&w, 0x8086, 0x15bf, 0x088000));
    CHECK(WhWinUsbTakes(&w, 0x8086, 0x1547, 0x088000) && !WhWinUsbTakes(&w, 0x8086, 0x1547, 0x060400));
    w.DisableTbt = 1;
    CHECK(!WhWinUsbTakes(&w, 0x1022, 0x1668, 0x0c0340) && !WhWinUsbTakes(&w, 0x8086, 0x15bf, 0x088000));
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x1547, 0x088000) && !WhWinUsbTakes(&w, 0x8086, 0x1548, 0x060400));
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x15e8, 0x060400) && WhWinUsbTakes(&w, 0x8086, 0x1234, 0x0c0330));
    /* A function both scans see: a table ID of class 0C0330 is WINUSB's if
     * either rule takes it. */
    w.DisableControllers = 8; w.DisableTbt = 0;
    CHECK(WhWinUsbTakes(&w, 0x8086, 0x15dc, 0x0c0330) && !WhWinUsbTakes(&w, 0x8086, 0x1234, 0x0c0330));
    w.DisableTbt = 1;
    CHECK(!WhWinUsbTakes(&w, 0x8086, 0x15dc, 0x0c0330));
    w.DisableControllers = 0;
    CHECK(WhWinUsbTakes(&w, 0x8086, 0x15dc, 0x0c0330));
}



static int markWrites, markFlushes, writeOk, flushOk;
static int writeMark(void *context) { CHECK(context == &markWrites); ++markWrites; return writeOk; }
static int flushMark(void *context) { CHECK(context == &markWrites); ++markFlushes; return flushOk; }
static void testOptInMark(void)
{
    WH_LEVEL_MARK_OPS ops = {&markWrites, writeMark, flushMark};
    int cap;
    for (cap = 0; cap < 2; ++cap) {
        markWrites = markFlushes = 0; writeOk = flushOk = 1;
        CHECK(WhLevelNeedsMark(1, cap ? 0x100 : 0x110, 0x110));
        CHECK(WhLevelStartOptIn(1, 0, &ops));
        CHECK(markWrites == 1 && markFlushes == 1);
    }
    markWrites = markFlushes = 0; writeOk = 0;
    CHECK(!WhLevelStartOptIn(1, 0, &ops) && markWrites == 1 && !markFlushes);
    markWrites = markFlushes = 0; writeOk = 1; flushOk = 0;
    CHECK(!WhLevelStartOptIn(1, 0, &ops) && markWrites == 1 && markFlushes == 1);
    markWrites = markFlushes = 0;
    CHECK(!WhLevelStartOptIn(1, 1, &ops) && !markWrites && !markFlushes);
    CHECK(!WhLevelStartOptIn(0, 0, &ops) && !markWrites && !markFlushes);
    /* A leftover mark ignores this start's opt-in, then is removed even
     * though this start did not try to write a new mark. */
    CHECK(!WhLevelStartOptIn(1, 1, &ops));
    CHECK(WhLevelRemoveMark(0, 0, 1));
    CHECK(WhLevelRemoveMark(0, 1, 0));
    CHECK(WhLevelRemoveMark(1, 1, 0));
    CHECK(!WhLevelRemoveMark(0, 0, 0));
    CHECK(!WhLevelApproximateTable(0, &ops));
    CHECK(WhLevelApproximateTable(1, &ops) == &ops);
}

static void testOptIn(void)
{
    WH_LEVEL_VALUE none = {0, 0}, cap = {1, 0x120};
    unsigned why, notes, cn;
    int opted, ignore, written, flushed;
    /* Step 12 of record 0040: the opt-in reports 1.20, the default 1.10. */
    CHECK(WH_WDM_MINOR == 0x10 && WH_WDM_MINOR_OPTED == 0x20);
    CHECK(WhLevelImplemented(0) == 0x110 && WhLevelImplemented(1) == 0x120);
    for (ignore = 0; ignore < 2; ++ignore)
        for (written = 0; written < 2; ++written)
            for (flushed = 0; flushed < 2; ++flushed) {
                opted = WhLevelOptIn(1, ignore, written, flushed);
                CHECK(opted == (!ignore && written && flushed));
                CHECK(!WhLevelOptIn(0, ignore, written, flushed));
                /* Only a durable mark and no leftover one give 1.20; a
                 * failed LevelsPending write or flush, or a mark found,
                 * gives 1.10. */
                CHECK(WhLevelImplemented(opted) == (opted ? 0x120u : 0x110u));
                CHECK(WhLevelImplemented(WhLevelOptIn(0, ignore, written, flushed)) == 0x110);
            }
    CHECK(WhLevelNeedsMark(1, 0x110, 0x110));
    CHECK(WhLevelNeedsMark(1, 0x100, 0x110));
    CHECK(WhLevelNeedsMark(1, 0x120, 0x120));
    CHECK(!WhLevelNeedsMark(0, 0x110, 0x110));
    CHECK(WhLevelNeedsMark(0, 0x100, 0x110));
    /* Without the opt-in a cap of 1.20 is above what is implemented. */
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(0), cap, 0, &why, &notes, &cn) == 0x110);
    CHECK(cn == WKVC_NOTE_ABOVE);
    /* With it 1.20 is reported, and WdmMaxLevel still only lowers. */
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(1), cap, 0, &why, &notes, &cn) == 0x120);
    CHECK(!(cn & WKVC_NOTE_ABOVE) && !(cn & WKVC_NOTE_LOWERED));
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(1), none, 0, &why, &notes, &cn) == 0x120 && !cn);
    cap.Value = 0x110;
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(1), cap, 0, &why, &notes, &cn) == 0x110);
    CHECK(cn == WKVC_NOTE_LOWERED);
    cap.Value = 0x100;
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(1), cap, 0, &why, &notes, &cn) == 0x100);
    CHECK(cn == WKVC_NOTE_LOWERED);
    /* An image's own 1.10 lowers the opted 1.20; its 1.20 is taken. */
    {
        WH_LEVEL_VALUE own110 = {1, 0x110}, own120 = {1, 0x120};
        CHECK(WhLevelChooseCapped(own110, none, WhLevelImplemented(1), none, 0, &why, &notes, &cn) == 0x110);
        CHECK(WhLevelChooseCapped(own120, none, WhLevelImplemented(1), none, 0, &why, &notes, &cn) == 0x120 && !notes);
        CHECK(WhLevelChooseCapped(own120, none, WhLevelImplemented(0), none, 0, &why, &notes, &cn) == 0x110 &&
              notes == WH_NOTE_NOT_RAISED);
    }
    /* A start whose levels are ignored (a mark found) never opts in, so
     * the cap is ignored at 1.10. */
    CHECK(WhLevelChooseCapped(none, none, WhLevelImplemented(WhLevelOptIn(1, 1, 1, 1)), cap, 1, &why, &notes, &cn) ==
          0x110);
}

int main(void)
{
    testOptInMark();
    testOptIn();
    testIds();
    testWalk();
    testBars();
    testPostOrder();
    testVersion();
    testLevels();
    testCap();
    testWinUsb();
    if (failures) { printf("htree: %d failure(s)\n", failures); return 1; }
    printf("Driver host tree: %d checks of driver ranks, key names, the PCI walk through bridges, BAR decoding,\n"
           "teardown order, the version answer, the choice of an image's level, the maximum reported level and WINUSB's controllers passed.\n", checks);
    return 0;
}
