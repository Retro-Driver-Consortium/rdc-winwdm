/* Pure parts of the driver host's Plug and Play manager; see htree.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "htree.h"
#include "../include/wkvercap.h"

#ifndef NULL
#define NULL ((void *)0)
#endif

/* ------------------------------------------------------------ driver IDs */

static WH_WCHAR upper(WH_WCHAR c) { return (WH_WCHAR)(c >= 'a' && c <= 'z' ? c - 32 : c); }

static WH_U32 length(const WH_WCHAR *s)
{
    WH_U32 n = 0;
    while (s[n]) ++n;
    return n;
}

WH_U32 WhMultiLength(const WH_WCHAR *multi)
{
    WH_U32 n = 0;
    if (!multi) return 0;
    while (multi[n]) n += length(multi + n) + 1;
    return n + 1;
}

int WhIdEqual(const WH_WCHAR *a, const WH_WCHAR *b)
{
    while (*a && upper(*a) == upper(*b)) ++a, ++b;
    return !*a && !*b;
}

static int named(const WH_WCHAR *list, const WH_WCHAR *id)
{
    const WH_WCHAR *p;
    for (p = list; *p; p += length(p) + 1)
        if (WhIdEqual(p, id)) return 1;
    return 0;
}

WH_U32 WhIdRank(const WH_WCHAR *driverIds, const WH_WCHAR *hardwareIds, const WH_WCHAR *compatibleIds)
{
    const WH_WCHAR *p;
    WH_U32 i;
    if (!driverIds) return WH_RANK_NONE;
    if (hardwareIds)
        for (p = hardwareIds, i = 0; *p; p += length(p) + 1, ++i)
            if (named(driverIds, p)) return i;
    if (compatibleIds)
        for (p = compatibleIds, i = 0; *p; p += length(p) + 1, ++i)
            if (named(driverIds, p)) return WH_RANK_COMPATIBLE + i;
    return WH_RANK_NONE;
}

WH_U32 WhIdKeyName(const WH_WCHAR *id, WH_WCHAR *out, WH_U32 capacity)
{
    WH_U32 n = 0;
    if (!capacity) return 0;
    for (; *id && n + 1 < capacity; ++id) out[n++] = (WH_WCHAR)(*id == '\\' ? '#' : *id);
    out[n] = 0;
    return n;
}

WH_U32 WhKeyHash(const WH_WCHAR *text)
{
    WH_U32 h = 2166136261u;
    for (; text && *text; ++text) {
        h ^= upper(*text);
        h *= 16777619u;
    }
    return h;
}

/* ---------------------------------------------------------------- PCI walk */

void WhPciWalkInit(WH_PCI_WALK *walk)
{
    WH_U32 i;
    for (i = 0; i < sizeof(walk->Queued); ++i) walk->Queued[i] = 0;
    walk->Count = 0;
}

void WhPciWalkAddBus(WH_PCI_WALK *walk, WH_U32 bus)
{
    if (bus > 255 || walk->Queued[bus >> 3] & (1u << (bus & 7))) return;
    walk->Queued[bus >> 3] |= (unsigned char)(1u << (bus & 7));
    walk->Order[walk->Count++] = (unsigned char)bus;
}

WH_U32 WhPciWalk(WH_PCI_WALK *walk, WH_PCI_READ read, void *readContext, WH_PCI_VISIT visit, void *visitContext)
{
    WH_U32 next, seen = 0;
    /* Order grows while it is walked: a bridge's secondary bus is appended
     * and reached after the buses already queued, each bus once, so a
     * misprogrammed bridge that names an earlier bus cannot loop. */
    for (next = 0; next < walk->Count; ++next) {
        WH_U32 bus = walk->Order[next], slot, function;
        for (slot = 0; slot < 32; ++slot)
            for (function = 0; function < 8; ++function) {
                WH_U32 id = read(readContext, bus, slot, function, 0), header;
                if ((id & 0xffff) == 0xffff || (id & 0xffff) == 0) {
                    if (!function) break;      /* no function 0: nothing in the slot */
                    continue;
                }
                ++seen;
                if (visit) visit(visitContext, bus, slot, function);
                header = (read(readContext, bus, slot, function, 0x0c) >> 16) & 0xff;
                if ((header & 0x7f) == 1 || (header & 0x7f) == 2) {
                    /* PCI-to-PCI (type 1) and CardBus (type 2) bridges hold
                     * their secondary bus number at 0x19. */
                    WH_U32 secondary = (read(readContext, bus, slot, function, 0x18) >> 8) & 0xff;
                    if (secondary && secondary != bus) WhPciWalkAddBus(walk, secondary);
                }
                if (!function && !(header & 0x80)) break;   /* single-function device */
            }
    }
    return seen;
}

/* ---------------------------------------------------------------- BARs */

WH_U32 WhBarDecode(WH_U32 value, WH_U32 sized, WH_U32 valueHigh, WH_U32 sizedHigh, WH_BAR *bar)
{
    bar->Kind = WH_BAR_NONE;
    bar->Prefetchable = 0;
    bar->Base = bar->Length = 0;
    if (value & 1) {
        WH_U32 mask = sized & ~3u;
        if (!mask) return 1;           /* no bit sticks: not implemented */
        /* Devices may leave the upper 16 address bits of an I/O BAR at 0. */
        if (!(mask & 0xffff0000u)) mask |= 0xffff0000u;
        bar->Kind = WH_BAR_IO;
        bar->Base = value & ~3u;
        bar->Length = (WH_U32)(~mask + 1);
        return 1;
    }
    if (((value >> 1) & 3) == 2) {
        WH_U64 base = ((WH_U64)valueHigh << 32) | (value & ~15u);
        WH_U64 mask = ((WH_U64)sizedHigh << 32) | (sized & ~15u);
        if (!mask) return 2;
        bar->Kind = WH_BAR_MEM64;
        bar->Prefetchable = (value >> 3) & 1;
        bar->Base = base;
        bar->Length = ~mask + 1;
        return 2;
    }
    if (!(sized & ~15u)) return 1;
    bar->Kind = WH_BAR_MEM32;
    bar->Prefetchable = (value >> 3) & 1;
    bar->Base = value & ~15u;
    bar->Length = (WH_U32)(~(sized & ~15u) + 1);
    return 1;
}

int WhBarUsable(const WH_BAR *bar)
{
    if (bar->Kind == WH_BAR_IO) return bar->Base + bar->Length <= WK_U64C(0x10000);
    if (bar->Kind == WH_BAR_MEM32 || bar->Kind == WH_BAR_MEM64)
        return bar->Length && bar->Length <= WK_U64C(0xffffffff) && bar->Base + bar->Length <= WK_U64C(0x100000000);
    return 0;
}

/* ------------------------------------------------------------- teardown */

static void *deepestFirst(const WH_TREE_OPS *ops, void *node)
{
    void *child;
    while ((child = ops->FirstChild(node)) != NULL) node = child;
    return node;
}

void *WhPostOrderFirst(const WH_TREE_OPS *ops, void *root)
{
    return root ? deepestFirst(ops, root) : NULL;
}

void *WhPostOrderNext(const WH_TREE_OPS *ops, void *root, void *current)
{
    void *sibling;
    if (!current || current == root) return NULL;
    sibling = ops->NextSibling(current);
    if (sibling) return deepestFirst(ops, sibling);
    return ops->Parent(current);
}

/* --------------------------------------------------------------- version */

int WhLevelAvailable(unsigned level, unsigned major, unsigned minor)
{
    return major < (level >> 8) || (major == (level >> 8) && minor <= (level & 0xffu));
}

int WhWdmVersionAvailable(unsigned major, unsigned minor)
{
    return WhLevelAvailable(WH_LEVEL_HOST, major, minor);
}

static int isLevel(unsigned value) { return value == WH_LEVEL_10 || value == WH_LEVEL_110 || value == WH_LEVEL_120; }

unsigned WhLevelChoose(WH_LEVEL_VALUE own, WH_LEVEL_VALUE system, unsigned host, int ignore,
                       unsigned *why, unsigned *notes)
{
    *why = WH_WHY_AUTOMATIC;
    *notes = 0;
    if (ignore) {
        if (own.Have || system.Have) *notes = WH_NOTE_IGNORED;
        return host;
    }
    if (own.Have && !isLevel(own.Value)) *notes |= WH_NOTE_OWN_NOT_UNDERSTOOD;
    else if (own.Have) {
        *why = WH_WHY_OWN;
        if (own.Value > host) { *notes |= WH_NOTE_NOT_RAISED; return host; }
        return own.Value;
    }
    if (system.Have && !isLevel(system.Value)) *notes |= WH_NOTE_SYSTEM_NOT_UNDERSTOOD;
    else if (system.Have && system.Value == WH_LEVEL_10 && host > WH_LEVEL_10) *notes |= WH_NOTE_SYSTEM_10;
    else if (system.Have) {
        *why = WH_WHY_SYSTEM;
        if (system.Value > host) { *notes |= WH_NOTE_NOT_RAISED; return host; }
        return system.Value;
    }
    return host;
}

WH_LEVEL_VALUE WhLevelValueOf(int found, WH_U32 type, WH_U32 bytes, WH_U32 value)
{
    WH_LEVEL_VALUE v;
    v.Have = found;
    v.Value = found && type == 4 && bytes == 4 ? value : 0;
    return v;
}

unsigned WhLevelChooseCapped(WH_LEVEL_VALUE own, WH_LEVEL_VALUE system, unsigned host, WH_LEVEL_VALUE cap,
                             int ignore, unsigned *why, unsigned *notes, unsigned *capNotes)
{
    unsigned effective = host, chosen;
    *capNotes = 0;
    if (!ignore) effective = WkVerCapApply(WKVC_WDM, host, cap.Have, cap.Value, capNotes);
    chosen = WhLevelChoose(own, system, effective, ignore, why, notes);
    if (ignore && cap.Have) *notes |= WH_NOTE_IGNORED;
    if (effective < host && *why == WH_WHY_AUTOMATIC) *why = WH_WHY_CAP;
    return chosen;
}

unsigned WhLibraryEntryLength(const char *file)
{
    unsigned i, dot = 0;
    for (i = 0; file[i]; ++i)
        if (file[i] == '.') dot = i;
    return dot ? dot : i;
}

unsigned WhLevelAfterMark(unsigned chosen, unsigned host, int written, int flushed,
                          unsigned *why, unsigned *notes)
{
    if (chosen == host || (written && flushed)) return chosen;
    *why = WH_WHY_AUTOMATIC;
    *notes |= WH_NOTE_NO_MARK;
    return host;
}

/* --------------------------------------------------- WINUSB beside the host */

int WhWinUsbPresent(int deviceFound, int serviceKey, WH_REG_READ start)
{
    if (deviceFound || serviceKey == WH_REG_UNKNOWN) return 1;
    if (serviceKey == WH_REG_ABSENT) return 0;
    return !(start.Kind == WH_REG_VALUE && start.Value == 4);
}

WH_U32 WhWinUsbSetting(WH_REG_READ parameters, WH_REG_READ service, int *fromService)
{
    *fromService = 0;
    if (parameters.Kind == WH_REG_UNKNOWN) return WH_WINUSB_NOT_SET;
    if (parameters.Kind == WH_REG_VALUE && parameters.Value != WH_WINUSB_NOT_SET) return parameters.Value;
    if (service.Kind == WH_REG_UNKNOWN) return WH_WINUSB_NOT_SET;
    if (service.Kind == WH_REG_VALUE && service.Value != WH_WINUSB_NOT_SET) {
        *fromService = 1;
        return service.Value;
    }
    return WH_WINUSB_NOT_SET;
}

int WhWinUsbLoaded(int deviceKind)
{
    return deviceKind != WH_REG_ABSENT;
}

/* WINUSB 1.4's tbt.c, Generation and SharedIds: Intel's Thunderbolt and
 * USB4 host interfaces by device ID, and the three IDs a host interface
 * shares with its own bridges, of which only the function of class 0880 is
 * the host interface. */
static int intelTbtId(WH_U32 device)
{
    static const unsigned short ids[] = {
        0x1513, 0x1547, 0x1548, 0x1566, 0x1568, 0x157D, 0x156A, 0x156C, 0x1575, 0x1577, 0x15BF, 0x15D2,
        0x15D9, 0x15DC, 0x15DD, 0x15DE, 0x15E8, 0x15EB, 0x1134, 0x1137, 0x8A17, 0x8A0D, 0x9A1B, 0x9A1D,
        0x9A1F, 0x9A21, 0x463E, 0x466D, 0xA73E, 0xA76D, 0x7EB2, 0x7EC2, 0x7EC3, 0xA833, 0xA834, 0xE333,
        0xE334, 0xE433, 0xE434, 0x4D33, 0x5781, 0x5784
    };
    unsigned i;
    if (device == 0x1513 || device == 0x1547 || device == 0x1548) return 0;
    for (i = 0; i < sizeof(ids) / sizeof(ids[0]); ++i)
        if (ids[i] == device) return 1;
    return 0;
}

/* As WINUSB 1.4's NT driver chooses at its start (src/nt/src/usbcore.c,
 * UsbInit; tbt.c, TbtProbe), read from its source: a USB host controller of
 * programming interface 00, 10, 20 or 30 whose bit of DisableControllers is
 * clear; a Thunderbolt or USB4 host interface unless DisableTbt. Every Intel
 * function of class 0880 counts too, beside the IDs of WINUSB's table, so
 * that a host interface the table does not name yet goes to neither rather
 * than to both. */
int WhWinUsbTakes(const WH_WINUSB *w, WH_U32 vendor, WH_U32 device, WH_U32 classCode)
{
    WH_U32 off = w->DisableControllers == WH_WINUSB_NOT_SET ? 0 : w->DisableControllers;
    int tbt = w->DisableTbt == WH_WINUSB_NOT_SET || w->DisableTbt == 0;
    int usb = 0;
    if (!w->Present) return 0;
    if ((classCode >> 8) == 0x0c03) {
        switch (classCode & 0xff) {
        case 0x00: usb = !(off & 1); break;
        case 0x10: usb = !(off & 2); break;
        case 0x20: usb = !(off & 4); break;
        case 0x30: usb = !(off & 8); break;
        case 0x40: usb = tbt; break;
        default: break;
        }
    }
    /* Both scans see every function: one WINUSB takes as a controller may
     * also be a host interface its table names, and is WINUSB's if either
     * takes it. */
    return usb || (tbt && vendor == 0x8086 && ((classCode >> 8) == 0x0880 || intelTbtId(device)));
}

/* The opt-in is published only after its start mark is durable. */
unsigned WhLevelImplemented(int optedIn)
{
    return optedIn ? (WH_WDM_MAJOR << 8 | WH_WDM_MINOR_OPTED) : WH_LEVEL_HOST;
}

int WhLevelOptIn(int requested, int ignore, int written, int flushed)
{
    return requested && !ignore && written && flushed;
}

int WhLevelNeedsMark(int optedIn, unsigned chosen, unsigned host)
{
    return optedIn || chosen != host;
}

int WhLevelStartOptIn(int requested, int ignore, const WH_LEVEL_MARK_OPS *ops)
{
    int written, flushed;
    if (!requested || ignore) return 0;
    written = ops->Write(ops->Context);
    flushed = written && ops->Flush(ops->Context);
    return WhLevelOptIn(requested, ignore, written, flushed);
}

const void *WhLevelApproximateTable(int optedIn, const void *table)
{
    return optedIn ? table : 0;
}

int WhLevelRemoveMark(int marked, int tried, int found)
{
    return marked || tried || found;
}
