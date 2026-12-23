/* Host test of the driver host's pure Plug and Play logic (src/host/htree.c,
 * design record 0003): driver ranking by IDs, the PCI walk through bridges,
 * BAR decoding with 64-bit BARs, the post-order of a teardown and the WDM
 * version answer; the published PCI functions of design record 0037.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include "../host/htree.h"
#include "../include/wkvercap.h"
#include "../include/wkpcipub.h"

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
                   bad = { 1, 0x106 }, zero = { 1, 0 };
    unsigned why, notes;
    CHECK(WH_LEVEL_HOST == 0x110);
    CHECK(!WhLevelAvailable(WH_LEVEL_NONE, 1, 0));
    CHECK(!WhLevelAvailable(WH_LEVEL_NONE, 0, 0));
    /* Automatic without a value. */
    CHECK(WhLevelChoose(none, none, 0x110, 0, &why, &notes) == 0x110 && why == WH_WHY_AUTOMATIC && !notes);
    /* 1.05 can be chosen for an image or as the system-wide default. */
    {
        WH_LEVEL_VALUE level105 = { 1, WH_LEVEL_105 };
        CHECK(WhLevelChoose(level105, own110, WH_LEVEL_HOST, 0, &why, &notes) == WH_LEVEL_105 &&
              why == WH_WHY_OWN && !notes);
        CHECK(WhLevelChoose(none, level105, WH_LEVEL_HOST, 0, &why, &notes) == WH_LEVEL_105 &&
              why == WH_WHY_SYSTEM && !notes);
    }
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
                   cap10 = { 1, 0x100 }, cap110 = { 1, 0x110 }, cap120 = { 1, 0x120 }, capBad = { 1, 0x106 },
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

static void testLevel600(void)
{
    WH_LEVEL_VALUE none = {0, 0}, value = {1, WH_LEVEL_600}, cap = {1, WH_LEVEL_120};
    WH_LEVEL_MARK_OPS ops = {&markWrites, writeMark, flushMark};
    unsigned why, notes, cn, level;
    CHECK(WhLevelImplemented(WH_LEVEL_120) == WH_LEVEL_120);
    CHECK(WhLevelNeedsMark(WH_LEVEL_600, WH_LEVEL_600, WH_LEVEL_600));
    markWrites = markFlushes = 0;
    writeOk = 1;
    flushOk = 0;
    CHECK(!WhLevelStartOptIn(WH_LEVEL_600, 0, &ops) && markWrites == 1 && markFlushes == 1);
    CHECK(!WhLevelStartOptIn(WH_LEVEL_600, 1, &ops) && markWrites == 1 && markFlushes == 1);
    flushOk = 1;
    level = WhLevelImplemented(WhLevelStartOptIn(WH_LEVEL_600, 0, &ops) ? WH_LEVEL_600 : 0);
    CHECK(level == WH_LEVEL_600 && markWrites == 2 && markFlushes == 2);
    CHECK(WhLevelChoose(value, none, level, 0, &why, &notes) == level && why == WH_WHY_OWN && !notes);
    CHECK(WhLevelChoose(none, value, level, 0, &why, &notes) == level && why == WH_WHY_SYSTEM && !notes);
    CHECK(WhLevelChoose(none, value, WH_LEVEL_120, 0, &why, &notes) == WH_LEVEL_120 && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChoose(value, none, WH_LEVEL_HOST, 0, &why, &notes) == WH_LEVEL_HOST && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChooseCapped(value, none, level, cap, 0, &why, &notes, &cn) == WH_LEVEL_120 &&
          cn == WKVC_NOTE_LOWERED && notes == WH_NOTE_NOT_RAISED);
    CHECK(WhLevelChooseCapped(none, none, level, value, 0, &why, &notes, &cn) == level &&
          cn == WKVC_NOTE_NOT_UNDERSTOOD);
    CHECK(WhLevelAvailable(level, 6, 0) && !WhLevelAvailable(level, 6, 1) && !WhLevelAvailable(level, 7, 0));
    CHECK(WhLevelAvailable(level, 1, 0x20) && !WhLevelAvailable(WH_LEVEL_120, 6, 0) &&
          !WhWdmVersionAvailable(6, 0));
    CHECK(WhLevelNtDdi(level) == 0x06010000UL && WhLevelNtDdi(WH_LEVEL_120) == 0x05010000UL &&
          WhLevelNtDdi(WH_LEVEL_HOST) == 0x05000000UL);
}

/* ------------------------------------------- published PCI functions */

/* A function's BARs: each register's value and its size mask (the bits that
 * stick under all ones); a register that takes no all-ones write, one whose
 * value reads back changed, one whose access fails; a count of the writes. */
typedef struct {
    WH_U32 Value[6], Mask[6];
    int NoSizing[6];
    int Drift[6];
    int Fail[6];                       /* 1: reads fail, 2: writes fail, 3: the third read fails,
                                          4: the all-ones write changes the low half and fails */
    int Written[6], Reads[6];
} MODEL;

static int modelRead(void *context, WH_U32 offset, WH_U32 *value)
{
    MODEL *m = context;
    WH_U32 i = (offset - 0x10) / 4;
    if (m->Fail[i] == 1 || (m->Fail[i] == 3 && ++m->Reads[i] >= 3)) return 0;
    *value = m->Value[i];
    return 1;
}

static int modelWrite(void *context, WH_U32 offset, WH_U32 value)
{
    MODEL *m = context;
    WH_U32 i = (offset - 0x10) / 4;
    if (m->Fail[i] == 2) return 0;
    ++m->Written[i];
    if (m->Fail[i] == 4 && value == 0xffffffffu) { m->Value[i] |= 0xffffu; return 0; }
    if (value == 0xffffffffu) {
        if (!m->NoSizing[i]) m->Value[i] = m->Mask[i] | (m->Value[i] & ~m->Mask[i] & 0xf);
        return 1;
    }
    m->Value[i] = m->Drift[i] ? value ^ 0x10000u : value;
    return 1;
}

static WH_U32 bars(MODEL *m, WH_PUB_BAR *out, WH_U32 *count)
{
    WH_PUB_CONFIG c;
    c.Read = modelRead;
    c.Write = modelWrite;
    c.Context = m;
    return WhPubBars(&c, out, count);
}

static WH_U32 bridgeNumbers[4];
static WH_U32 numbersRead(void *context, WH_U32 bus, WH_U32 slot, WH_U32 function, WH_U32 offset)
{
    (void)context; (void)slot; (void)function;
    return offset == 0x18 && bus < 4 ? bridgeNumbers[bus] : 0xffffffffu;
}

static void testPublished(void)
{
    WK_PCI_PUBLICATION r;
    WH_PUB_FACTS f, g;
    MODEL m;
    WH_PUB_BAR out[6];
    WH_U32 count, i, bridges[3], held;
    WH_WCHAR key[16];

    /* The layout and the codes. */
    memset(&r, 0, sizeof(r));
    r.Size = sizeof(r); r.Version = 1; r.Bus = 255; r.Device = 31; r.Function = 7;
    CHECK(sizeof(WK_PCI_PUBLICATION) == 32);
    CHECK(WhPubLayout(&r, 32) == 0);
    CHECK(WhPubLayout(&r, 28) == WK_PCIPUB_WHY_LAYOUT && WhPubLayout(NULL, 32) == WK_PCIPUB_WHY_LAYOUT);
    r.Size = 28; CHECK(WhPubLayout(&r, 32) == WK_PCIPUB_WHY_LAYOUT); r.Size = 32;
    r.Version = 2; CHECK(WhPubLayout(&r, 32) == WK_PCIPUB_WHY_LAYOUT); r.Version = 1;
    r.Bus = 256; CHECK(WhPubLayout(&r, 32) == WK_PCIPUB_WHY_LAYOUT); r.Bus = 255;
    r.Device = 32; CHECK(WhPubLayout(&r, 32) == WK_PCIPUB_WHY_LAYOUT); r.Device = 31;
    r.Function = 8; CHECK(WhPubLayout(&r, 32) == WK_PCIPUB_WHY_LAYOUT);
    CHECK(WK_IOCTL_PCI_PUBLISH == ((0x2Au << 16) | (0x8A0u << 2) | 3u));
    CHECK(WK_IOCTL_PCI_WITHDRAW == ((0x2Au << 16) | (0x8A1u << 2) | 3u));
    CHECK(WK_IOCTL_PCI_QUERY == ((0x2Au << 16) | (0x8A2u << 2) | 3u));

    /* The range: both ends in; secondary 0, at or below the bridge's own
     * bus, or above subordinate forwards nothing. */
    CHECK(WhPubRangeHas(1, 2, 5, 2) && WhPubRangeHas(1, 2, 5, 5) && WhPubRangeHas(1, 2, 5, 3));
    CHECK(!WhPubRangeHas(1, 2, 5, 1) && !WhPubRangeHas(1, 2, 5, 6));
    CHECK(!WhPubRangeHas(0, 0, 5, 0) && !WhPubRangeHas(3, 3, 5, 4) && !WhPubRangeHas(3, 2, 5, 4));
    CHECK(!WhPubRangeHas(1, 5, 4, 5) && WhPubRangeHas(1, 5, 5, 5));

    /* The checks, each alone, then several together, the first in the
     * record's order winning. */
    memset(&f, 0, sizeof(f));
    f.BridgeStarted = 1; f.BridgeBus = 1; f.Secondary = 2; f.Subordinate = 4;
    f.Dword0 = 0x00151b36u; f.Header = 0; f.Command = 0x0400; f.HaveDriver = 1;
    CHECK(WhPubCheck(&f, 3, 0x00151b36u) == 0);
    g = f; g.BridgeStarted = 0; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_BRIDGE);
    CHECK(WhPubCheck(&f, 5, 0x00151b36u) == WK_PCIPUB_WHY_RANGE && WhPubCheck(&f, 1, 0x00151b36u) == WK_PCIPUB_WHY_RANGE);
    g = f; g.Busy = 1; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_BUSY);
    CHECK(WhPubCheck(&f, 3, 0x00161b36u) == WK_PCIPUB_WHY_IDENTITY);
    g = f; g.Dword0 = 0xffffffffu; CHECK(WhPubCheck(&g, 3, 0xffffffffu) == WK_PCIPUB_WHY_IDENTITY);
    g = f; g.Dword0 = 0; CHECK(WhPubCheck(&g, 3, 0) == WK_PCIPUB_WHY_IDENTITY);
    g = f; g.Header = 0x81; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_HEADER);
    g = f; g.Header = 0x80; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == 0);      /* multi-function, type 0 */
    for (i = 0; i < 3; ++i) { g = f; g.Command = 1u << i; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_DECODING); }
    g = f; g.HaveDriver = 0; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_NODRIVER);
    g = f; g.WinUsbTakes = 1; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_WINUSB);
    g = f; g.BridgeStarted = 0; g.Busy = 1; g.Command = 6; CHECK(WhPubCheck(&g, 3, 0) == WK_PCIPUB_WHY_BRIDGE);
    g = f; g.Busy = 1; g.Command = 6; CHECK(WhPubCheck(&g, 3, 0) == WK_PCIPUB_WHY_BUSY);
    g = f; g.Command = 6; g.HaveDriver = 0; g.Header = 1; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_HEADER);
    g = f; g.Command = 6; g.HaveDriver = 0; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_DECODING);
    g = f; g.HaveDriver = 0; g.WinUsbTakes = 1; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_NODRIVER);
    g = f; g.Busy = 1; g.Dword0 = 0; CHECK(WhPubCheck(&g, 3, 0x00151b36u) == WK_PCIPUB_WHY_BUSY);

    /* The BARs: a 64-bit memory BAR, an I/O BAR, a 32-bit prefetchable one,
     * two unimplemented registers; I/O never written, every value back. */
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0xc0000004u; m.Mask[0] = 0xffff0000u;   /* 64-bit, 64 KB at C0000000 */
    m.Value[1] = 0;           m.Mask[1] = 0xffffffffu;
    m.Value[2] = 0x0000e001u; m.Mask[2] = 0xffffffe0u;   /* I/O */
    m.Value[3] = 0xc0100008u; m.Mask[3] = 0xfffff000u;   /* 32-bit prefetchable, 4 KB */
    CHECK(bars(&m, out, &count) == 0 && count == 2);
    CHECK(out[0].Index == 0 && out[0].Base == 0xc0000000u && out[0].Length == 0x10000u && !out[0].Prefetchable);
    CHECK(out[1].Index == 3 && out[1].Base == 0xc0100000u && out[1].Length == 0x1000u && out[1].Prefetchable);
    CHECK(m.Written[2] == 0 && m.Written[0] == 2 && m.Written[1] == 2 && m.Written[3] == 2);
    CHECK(m.Value[0] == 0xc0000004u && m.Value[1] == 0 && m.Value[2] == 0x0000e001u && m.Value[3] == 0xc0100008u);
    CHECK(m.Written[4] == 2 && m.Written[5] == 2 && m.Value[4] == 0 && m.Value[5] == 0);
    /* No memory BAR at all: none carried. */
    memset(&m, 0, sizeof(m));
    CHECK(bars(&m, out, &count) == 0 && count == 0);
    /* Unplaced, by the decoded address: 0, a prefetchable 00000008h, a
     * 64-bit 00000004h with an upper half of 0; each value written back. */
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0xc0000000u; m.Mask[0] = 0xffff0000u;
    m.Value[1] = 0;           m.Mask[1] = 0xfff00000u;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_UNPLACED | 1u << 16) && count == 0);
    CHECK(m.Value[0] == 0xc0000000u && m.Value[1] == 0);
    memset(&m, 0, sizeof(m));
    m.Value[2] = 0x00000008u; m.Mask[2] = 0xfff00000u;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_UNPLACED | 2u << 16) && m.Value[2] == 8);
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0x00000004u; m.Mask[0] = 0xfff00000u; m.Mask[1] = 0xffffffffu;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_UNPLACED | 0u << 16) && m.Value[0] == 4 && m.Value[1] == 0);
    /* A register that does not read back: the low half, then the high. */
    memset(&m, 0, sizeof(m));
    m.Value[2] = 0xc0000000u; m.Mask[2] = 0xffff0000u; m.Drift[2] = 1;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_READBACK | 2u << 16));
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0xc0000004u; m.Mask[0] = 0xffff0000u; m.Mask[1] = 0xffffffffu; m.Drift[1] = 1;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_READBACK | 0u << 16));
    /* A sizing write that does not take. */
    memset(&m, 0, sizeof(m));
    m.Value[5] = 0xc0000000u; m.Mask[5] = 0xffff0000u; m.NoSizing[5] = 1;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_SIZE | 5u << 16));
    /* An access that does not complete: never an all-ones or I/O register. */
    memset(&m, 0, sizeof(m));
    m.Value[1] = 0xc0000000u; m.Mask[1] = 0xffff0000u; m.Fail[1] = 1;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_CONFIG | 1u << 16) && count == 0);
    memset(&m, 0, sizeof(m));
    m.Value[1] = 0xc0000000u; m.Mask[1] = 0xffff0000u; m.Fail[1] = 2;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_CONFIG | 1u << 16) && m.Value[1] == 0xc0000000u);
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0xc0000004u; m.Mask[0] = 0xffff0000u; m.Mask[1] = 0xffffffffu; m.Fail[1] = 1;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_CONFIG | 0u << 16));
    memset(&m, 0, sizeof(m));
    m.Value[3] = 0xc0000000u; m.Mask[3] = 0xffff0000u; m.Fail[3] = 3;     /* the read back fails */
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_CONFIG | 3u << 16) && m.Value[3] == 0xc0000000u);
    memset(&m, 0, sizeof(m));
    m.Value[2] = 0xc0000000u; m.Mask[2] = 0xffff0000u; m.Fail[2] = 4;     /* a sizing write half done, then failed */
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_CONFIG | 2u << 16) && m.Value[2] == 0xc0000000u && m.Written[2] == 2);
    /* Check 1 alone, before the location is reserved. */
    g = f; g.BridgeStarted = 0; CHECK(WhPubCheckBridge(&g, 3) == WK_PCIPUB_WHY_BRIDGE);
    CHECK(WhPubCheckBridge(&f, 5) == WK_PCIPUB_WHY_RANGE && WhPubCheckBridge(&f, 3) == 0);
    g = f; g.Dword0 = 0; g.Busy = 1; g.Command = 7; CHECK(WhPubCheckBridge(&g, 3) == 0);
    /* A 64-bit BAR at 4 GB. */
    memset(&m, 0, sizeof(m));
    m.Value[0] = 0x0000000cu; m.Mask[0] = 0xffff0000u; m.Value[1] = 1; m.Mask[1] = 0xffffffffu;
    CHECK(bars(&m, out, &count) == (WK_PCIPUB_WHY_BAR_ABOVE_4G | 0u << 16) && m.Value[0] == 0xc && m.Value[1] == 1);
    CHECK(WK_PCIPUB_WHY_OF(WK_PCIPUB_WHY_BAR_ABOVE_4G | 5u << 16) == WK_PCIPUB_WHY_BAR_ABOVE_4G);
    CHECK(WK_PCIPUB_BAR_OF(WK_PCIPUB_WHY_BAR_ABOVE_4G | 5u << 16) == 5);

    /* The publication's steps and the state each leaves. */
    {
        WH_PUB_ENTRY e, walk;
        WH_U32 q = 0;
        memset(&e, 0, sizeof(e));
        memset(&walk, 0, sizeof(walk));
        walk.HaveNode = 1;                               /* the walk's own PDO */
        CHECK(WhPubState(NULL) == WK_PCIPUB_NONE && WhPubState(&walk) == WK_PCIPUB_PRESENT);
        CHECK(WhPubStep(&walk, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&walk, WH_PUB_WITHDRAW, &q) == WK_PCIPUB_WHY_NOT_PUBLISHED && q == 0);
        /* A new entry: reserved, then cancelled; no state left but none. */
        CHECK(WhPubState(&e) == WK_PCIPUB_NONE);
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubState(&e) == WK_PCIPUB_QUEUED);
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == WK_PCIPUB_WHY_BUSY && WhPubState(&e) == WK_PCIPUB_QUEUED);
        CHECK(WhPubStep(&e, WH_PUB_CANCEL, &q) == 0 && WhPubState(&e) == WK_PCIPUB_NONE && q == 0);
        /* Reserved, committed, taken, installed, withdrawn, taken, released. */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubStep(&e, WH_PUB_COMMIT, &q) == 0 && q == 1);
        CHECK(WhPubState(&e) == WK_PCIPUB_QUEUED && WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&e, WH_PUB_TAKE, &q) == 0 && q == 0 && WhPubState(&e) == WK_PCIPUB_QUEUED);
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&e, WH_PUB_INSTALL, &q) == 0 && WhPubState(&e) == WK_PCIPUB_PRESENT && q == 0);
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && WhPubState(&e) == WK_PCIPUB_WITHDRAWING && q == 1);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && q == 1);           /* a second: the same */
        CHECK(WhPubStep(&e, WH_PUB_TAKE_WITHDRAW, &q) == 0 && q == 0 && WhPubState(&e) == WK_PCIPUB_WITHDRAWING);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && q == 0);           /* held: still the same */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);     /* not reused before its release */
        CHECK(WhPubStep(&e, WH_PUB_RELEASED, &q) == 0 && WhPubState(&e) == WK_PCIPUB_GONE);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == WK_PCIPUB_WHY_NOT_PUBLISHED && q == 0);
        /* Withdrawn while queued, before the work took it: dropped, gone. */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubStep(&e, WH_PUB_COMMIT, &q) == 0 && q == 1);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && q == 0 && WhPubState(&e) == WK_PCIPUB_GONE);
        CHECK(WhPubStep(&e, WH_PUB_TAKE, &q) == WK_PCIPUB_WHY_LAYOUT && q == 0);
        /* Withdrawn while in flight: WITHDRAWING, never GONE; the install
         * turns it into a queued withdrawal, the node not started. */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubStep(&e, WH_PUB_COMMIT, &q) == 0);
        CHECK(WhPubStep(&e, WH_PUB_TAKE, &q) == 0 && q == 0);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && e.Cancel && WhPubState(&e) == WK_PCIPUB_WITHDRAWING);
        CHECK(WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0 && WhPubState(&e) == WK_PCIPUB_WITHDRAWING && q == 0);
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == WK_PCIPUB_WHY_BUSY);
        CHECK(WhPubStep(&e, WH_PUB_INSTALL, &q) == 0 && !e.Cancel && e.Queue == WH_PUB_QUEUE_WITHDRAW && q == 1);
        CHECK(WhPubState(&e) == WK_PCIPUB_WITHDRAWING);
        CHECK(WhPubStep(&e, WH_PUB_TAKE_WITHDRAW, &q) == 0 && q == 0 && WhPubStep(&e, WH_PUB_RELEASED, &q) == 0);
        CHECK(WhPubState(&e) == WK_PCIPUB_GONE);
        /* In flight, the bridge found not started: dropped, gone, a
         * cancellation mark with it cleared. */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubStep(&e, WH_PUB_COMMIT, &q) == 0);
        CHECK(WhPubStep(&e, WH_PUB_TAKE, &q) == 0 && WhPubStep(&e, WH_PUB_WITHDRAW, &q) == 0);
        CHECK(WhPubStep(&e, WH_PUB_DROP, &q) == 0 && !e.Cancel && WhPubState(&e) == WK_PCIPUB_GONE && q == 0);
        /* A reused entry: a new commit clears the old withdrawal. */
        CHECK(WhPubStep(&e, WH_PUB_RESERVE, &q) == 0 && WhPubStep(&e, WH_PUB_COMMIT, &q) == 0 && !e.Withdrawn);
        CHECK(WhPubStep(&e, WH_PUB_TAKE, &q) == 0 && WhPubStep(&e, WH_PUB_INSTALL, &q) == 0);
        CHECK(WhPubState(&e) == WK_PCIPUB_PRESENT && q == 0);
        /* Steps the state does not allow change nothing. */
        CHECK(WhPubStep(&e, WH_PUB_COMMIT, &q) == WK_PCIPUB_WHY_LAYOUT && WhPubStep(&e, WH_PUB_CANCEL, &q) == WK_PCIPUB_WHY_LAYOUT);
        CHECK(WhPubStep(&e, WH_PUB_INSTALL, &q) == WK_PCIPUB_WHY_LAYOUT && WhPubStep(&e, WH_PUB_DROP, &q) == WK_PCIPUB_WHY_LAYOUT);
        CHECK(WhPubStep(&e, WH_PUB_TAKE_WITHDRAW, &q) == WK_PCIPUB_WHY_LAYOUT && WhPubStep(&e, 99, &q) == WK_PCIPUB_WHY_LAYOUT);
        CHECK(WhPubState(&e) == WK_PCIPUB_PRESENT && q == 0);
        memset(&e, 0, sizeof(e));
        CHECK(WhPubStep(&e, WH_PUB_RELEASED, &q) == WK_PCIPUB_WHY_LAYOUT);
    }

    /* The statuses. */
    CHECK(WhPubStatus(0) == 0 && WhPubStatus(WK_PCIPUB_WHY_LAYOUT) == 0xC000000Du);
    CHECK(WhPubStatus(WK_PCIPUB_WHY_BRIDGE) == 0xC0000184u && WhPubStatus(WK_PCIPUB_WHY_RANGE) == 0xC0000184u &&
          WhPubStatus(WK_PCIPUB_WHY_DECODING) == 0xC0000184u);
    CHECK(WhPubStatus(WK_PCIPUB_WHY_BUSY) == 0x80000011u && WhPubStatus(WK_PCIPUB_WHY_WINUSB) == 0x80000011u);
    CHECK(WhPubStatus(WK_PCIPUB_WHY_IDENTITY) == 0xC000000Eu && WhPubStatus(WK_PCIPUB_WHY_NODRIVER) == 0xC000000Eu &&
          WhPubStatus(WK_PCIPUB_WHY_NOT_PUBLISHED) == 0xC000000Eu);
    CHECK(WhPubStatus(WK_PCIPUB_WHY_HEADER) == 0xC0000182u && WhPubStatus(WK_PCIPUB_WHY_BAR_SIZE | 3u << 16) == 0xC0000182u &&
          WhPubStatus(WK_PCIPUB_WHY_CONFIG) == 0xC0000182u && WhPubStatus(WK_PCIPUB_WHY_BAR_UNPLACED) == 0xC0000182u);
    CHECK(WhPubStatus(WK_PCIPUB_WHY_NO_PDO) == 0xC000009Au);

    /* The key name. */
    CHECK(WhPubKeyName(255, 31, 7, key, 16) == 12 && key[0] == 'P' && key[3] == '.' && key[4] == '2' && key[11] == '7' && !key[12]);
    CHECK(WhPubKeyName(3, 0, 0, key, 16) == 9 && key[4] == '3' && key[5] == '.' && key[6] == '0' && key[7] == '.' && key[8] == '0' && !key[9]);
    CHECK(WhPubKeyName(255, 31, 7, key, 6) == 5 && !key[5]);

    /* The count of held removals: a first hold counted, one taken over from
     * WH_WAIT_BELOW (2) as WH_WAIT_SUBTREE (1) not counted again, nor a
     * second withdrawal; the release back to 0. */
    held = 0;
    CHECK(WhWaitHold(0, 2, &held) == 2 && held == 1);
    CHECK(WhWaitHold(2, 1, &held) == 1 && held == 1);
    CHECK(WhWaitHold(1, 1, &held) == 1 && held == 1);
    CHECK(WhWaitHold(0, 1, &held) == 1 && held == 2);
    CHECK(WhWaitRelease(1, &held) == 0 && held == 1);
    CHECK(WhWaitRelease(0, &held) == 0 && held == 1);
    CHECK(WhWaitRelease(1, &held) == 0 && held == 0);

    /* W2: inside a bridge's range as read now; a range changed between
     * two calls is followed. */
    bridges[0] = 0u << 8 | 1u << 3; bridges[1] = 1u << 8 | 2u << 3 | 1; bridges[2] = 3u << 8;
    bridgeNumbers[0] = 0x00010100u;       /* bus 0: secondary 1, subordinate 1 */
    bridgeNumbers[1] = 0x00060201u;       /* bus 1: secondary 2, subordinate 6 */
    bridgeNumbers[3] = 0xffffffffu;       /* bus 3: does not answer */
    CHECK(WhPubBusForwarded(bridges, 3, numbersRead, NULL, 2) && WhPubBusForwarded(bridges, 3, numbersRead, NULL, 6));
    CHECK(WhPubBusForwarded(bridges, 3, numbersRead, NULL, 1) && !WhPubBusForwarded(bridges, 3, numbersRead, NULL, 7));
    CHECK(!WhPubBusForwarded(bridges, 0, numbersRead, NULL, 2));
    bridgeNumbers[1] = 0x00080201u;
    CHECK(WhPubBusForwarded(bridges, 3, numbersRead, NULL, 8));
    bridgeNumbers[1] = 0x00000001u;       /* secondary 0 */
    CHECK(!WhPubBusForwarded(bridges, 3, numbersRead, NULL, 2));
    bridgeNumbers[1] = 0x00030101u;       /* secondary at its own bus */
    CHECK(!WhPubBusForwarded(bridges, 3, numbersRead, NULL, 2));

    /* The route: (bus, walked, forwarded, hal, hidden, legacyConfig, mech1). */
    CHECK(WhPciRoute(1, 1, 0, 1, 0, 0, 1) == WH_ROUTE_HAL);
    CHECK(WhPciRoute(1, 1, 0, 1, 1, 0, 1) == WH_ROUTE_MECH1);
    CHECK(WhPciRoute(1, 1, 0, 0, 0, 0, 1) == WH_ROUTE_MECH1);
    CHECK(WhPciRoute(1, 1, 0, 0, 0, 0, 0) == WH_ROUTE_HAL);
    CHECK(WhPciRoute(1, 1, 0, 1, 0, 0, 0) == WH_ROUTE_HAL);
    CHECK(WhPciRoute(0, 1, 0, 0, 0, 1, 1) == WH_ROUTE_MECH1);
    CHECK(WhPciRoute(0, 1, 0, 0, 0, 1, 0) == WH_ROUTE_NONE);
    CHECK(WhPciRoute(5, 0, 1, 0, 0, 0, 1) == WH_ROUTE_MECH1);
    CHECK(WhPciRoute(5, 0, 1, 0, 0, 1, 1) == WH_ROUTE_MECH1);
    CHECK(WhPciRoute(5, 0, 1, 0, 0, 0, 0) == WH_ROUTE_NONE);
    CHECK(WhPciRoute(5, 0, 0, 0, 0, 0, 1) == WH_ROUTE_NONE);
    CHECK(WhPciRoute(5, 0, 0, 0, 0, 1, 1) == WH_ROUTE_NONE);
    CHECK(WhPciRoute(256, 1, 1, 1, 0, 0, 1) == WH_ROUTE_NONE);
}

static void testTunnelConfig(void)
{
    const WH_U32 root = 0x0208u, dockBridge = 0x0400u;
    const WH_U32 id = 0x15d38086u, type1 = 0x00010000u;
    const WH_U32 numbers = 0x00280402u;

    /* Bus 4 has a HAL handler even though the dock arrived after the walk.
     * It is reached through the tunnel only under the live upstream port. */
    CHECK(WhPciRoute(4, 1, 0, 1, 0, 0, 1) == WH_ROUTE_HAL);
    CHECK(WhTunnelRange(root, id, id, type1, numbers));
    CHECK(WhTunnelContains(root, numbers, dockBridge));
    CHECK(WhTunnelContains(root, numbers, root));
    CHECK(!WhTunnelContains(root, numbers, root + 1));
    CHECK(!WhTunnelContains(root, numbers, 0x2900u));
    CHECK(!WhTunnelContains(root, 0x00030302u, dockBridge));
    CHECK(!WhTunnelRange(root, id, 0xffffffffu, type1, numbers));
    CHECK(!WhTunnelRange(root, id, id + 1, type1, numbers));
    CHECK(!WhTunnelRange(root, id, id, 0, numbers));
    CHECK(!WhTunnelRange(root, id, id, type1, 0x00030402u));
    CHECK(!WhTunnelRange(root, id, id, type1, numbers ^ 1u));

    /* Forwarding and restore use a single dword at 18h. A command word
     * write at 04h never writes the adjacent RW1C status at 06h. */
    CHECK(WhPciAccessWidth(0x18, 4) == 4);
    CHECK(WhPciAccessWidth(0x04, 2) == 2);
    CHECK(WhPciAccessWidth(0x05, 1) == 1);
    CHECK(WhPciAccessWidth(0x07, 5) == 1 && WhPciAccessWidth(0x08, 4) == 4);
}

/* ------------------------------------------- the first walk's inventory */

static WH_U32 drivenAt[4];
static WH_U32 drivenCount;
static int drivenTest(void *context, WH_U32 location)
{
    WH_U32 i;
    (void)context;
    for (i = 0; i < drivenCount; ++i) if (drivenAt[i] == location) return 1;
    return 0;
}

static void testInventory(void)
{
    static WH_INV v;
    WH_U32 root, a, b, x, y, z, i;
    memset(&v, 0, sizeof(v));
    WhInvRoot(&v, 0);
    /* bus 0: a function and bridge A (to bus 1); bus 1: bridge B (to bus 2)
     * and a function; bus 2: a function; the walk's order. */
    root = WhInvAdd(&v, 0u << 8 | 2u << 3, 0, 0);
    a = WhInvAdd(&v, 0u << 8 | 1u << 3, 1, 1);
    y = WhInvAdd(&v, 1u << 8 | 3u << 3, 0, 0);
    b = WhInvAdd(&v, 1u << 8 | 0u << 3, 0x81, 2);
    x = WhInvAdd(&v, 2u << 8 | 0u << 3, 0, 0);
    CHECK(v.Count == 5 && v.Entry[root].Parent == WH_INV_ROOT && v.Entry[a].Parent == WH_INV_ROOT);
    CHECK(v.Entry[y].Parent == a && v.Entry[b].Parent == a && v.Entry[x].Parent == b);
    CHECK(v.Entry[a].Secondary == 1 && v.Entry[b].Secondary == 2 && v.Entry[x].Secondary == 0);
    /* The walk again: the same entries, nothing added. */
    CHECK(WhInvAdd(&v, 2u << 8, 0, 0) == x && WhInvAdd(&v, 0u << 8 | 1u << 3, 1, 1) == a && v.Count == 5);
    /* No bridge driven: every function may be configured. */
    drivenCount = 0;
    for (i = 0; i < v.Count; ++i) CHECK(WhInvMayConfigure(&v, i, drivenTest, NULL));
    /* A rerun with a running bridge driver on B: what lies behind B is left
     * to it; B itself, on bus 1, and the rest are not. */
    drivenAt[0] = v.Entry[b].Location; drivenCount = 1;
    CHECK(!WhInvMayConfigure(&v, x, drivenTest, NULL));
    CHECK(WhInvMayConfigure(&v, b, drivenTest, NULL) && WhInvMayConfigure(&v, y, drivenTest, NULL));
    CHECK(WhInvMayConfigure(&v, root, drivenTest, NULL) && WhInvMayConfigure(&v, a, drivenTest, NULL));
    /* A driver on A: everything below it, however deep. */
    drivenAt[0] = v.Entry[a].Location;
    CHECK(!WhInvMayConfigure(&v, y, drivenTest, NULL) && !WhInvMayConfigure(&v, b, drivenTest, NULL) &&
          !WhInvMayConfigure(&v, x, drivenTest, NULL));
    CHECK(WhInvMayConfigure(&v, root, drivenTest, NULL) && WhInvMayConfigure(&v, a, drivenTest, NULL));
    /* An index outside refused; a cycle (A forwarding bus 1 from bus 2,
     * B bus 2 from bus 1) refused. */
    drivenCount = 0;
    CHECK(!WhInvMayConfigure(&v, 5, drivenTest, NULL));
    v.Entry[a].Location = 2u << 8 | 1u << 3;
    CHECK(!WhInvMayConfigure(&v, x, drivenTest, NULL));
    v.Entry[a].Location = 0u << 8 | 1u << 3;
    /* A bridge naming its own bus, and a function that is not a bridge,
     * forward nothing; a full inventory takes no more. */
    z = WhInvAdd(&v, 3u << 8, 1, 3);
    CHECK(v.Entry[z].Secondary == 0 && WhInvAdd(&v, 4u << 8, 0, 9) != WH_INV_ROOT && v.Entry[v.Count - 1].Secondary == 0);
    while (v.Count < WH_INV_MAX) WhInvAdd(&v, 0x10000u + v.Count, 0, 0);
    drivenCount = 0;
    CHECK(WhInvMayConfigure(&v, root, drivenTest, NULL) && !v.Overflow);   /* full, nothing left out yet */
    CHECK(WhInvAdd(&v, 0x20000u, 0, 0) == WH_INV_ROOT && v.Count == WH_INV_MAX && v.Overflow);
    /* A function left out: any bridge may be the one, so nothing is configured again. */
    CHECK(!WhInvMayConfigure(&v, root, drivenTest, NULL) && !WhInvMayConfigure(&v, x, drivenTest, NULL));
    CHECK(WhInvAdd(&v, 2u << 8, 0, 0) == x);
    {
        /* The walk's real order with a HAL root bus behind a bridge: buses 0
         * and 2 queued first, so bus 2 is walked before bus 1, whose bridge
         * forwards it. The function on bus 2 still lies behind both bridges. */
        static WH_INV w;
        WH_U32 f2, p0, p1;
        memset(&w, 0, sizeof(w));
        WhInvRoot(&w, 0); WhInvRoot(&w, 2);
        p0 = WhInvAdd(&w, 0u << 8 | 1u << 3, 1, 1);       /* bus 0: bridge to 1 */
        f2 = WhInvAdd(&w, 2u << 8 | 0u << 3, 0, 0);       /* bus 2, walked second */
        p1 = WhInvAdd(&w, 1u << 8 | 0u << 3, 1, 2);       /* bus 1: bridge to 2 */
        CHECK(w.Entry[f2].Parent == WH_INV_ROOT);          /* not known when it was added */
        drivenCount = 0;
        CHECK(WhInvMayConfigure(&w, f2, drivenTest, NULL));
        drivenAt[0] = w.Entry[p1].Location; drivenCount = 1;
        CHECK(!WhInvMayConfigure(&w, f2, drivenTest, NULL));
        drivenAt[0] = w.Entry[p0].Location;
        CHECK(!WhInvMayConfigure(&w, f2, drivenTest, NULL) && WhInvMayConfigure(&w, p0, drivenTest, NULL));
        /* A bus with no bridge in the inventory that the walk did not begin
         * from (its bridge left out of a full inventory): refused. */
        drivenCount = 0;
        p1 = WhInvAdd(&w, 7u << 8, 0, 0);
        CHECK(!WhInvMayConfigure(&w, p1, drivenTest, NULL));
    }
}

int main(void)
{
    testOptInMark();
    testOptIn();
    testLevel600();
    testIds();
    testWalk();
    testBars();
    testPostOrder();
    testVersion();
    testLevels();
    testCap();
    testWinUsb();
    testPublished();
    testTunnelConfig();
    testInventory();
    if (failures) { printf("htree: %d failure(s)\n", failures); return 1; }
    printf("Driver host tree: %d checks of driver ranks, key names, the PCI walk through bridges, BAR decoding,\n"
           "teardown order, the version answer, the choice of an image's level, the maximum reported level, WINUSB's controllers, published PCI functions and the first walk's inventory passed.\n", checks);
    return 0;
}
