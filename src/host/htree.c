/* Pure parts of the driver host's Plug and Play manager; see htree.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "htree.h"
#include "../include/wkvercap.h"
#include "../include/wkpcipub.h"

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

static int startsWith(const WH_WCHAR *text, const char *with)
{
    for (; *with; ++text, ++with) if (upper(*text) != upper((WH_WCHAR)(unsigned char)*with)) return 0;
    return 1;
}

static WH_U32 addText(WH_WCHAR *out, WH_U32 n, WH_U32 capacity, const char *text)
{
    for (; *text && n < capacity; ++text) out[n++] = (WH_WCHAR)(unsigned char)*text;
    return n;
}

WH_U32 WhUsbSymbolicName(const WH_WCHAR *deviceId, const WH_WCHAR *key, WH_WCHAR *out, WH_U32 capacity)
{
    static const char tail[] = "#{a5dcbf10-6530-11d2-901f-00c04fb951ed}";
    const WH_WCHAR *id = deviceId, *instance = key, *p;
    WH_U32 n, i, h;
    if (!key || !*key || !startsWith(id, "USB\\VID_") || length(id) < 21 || !startsWith(id + 12, "&PID_")) return 0;
    for (p = id + 21; *p; ++p) if (startsWith(p, "&MI_")) return 0;
    if (id[21] && id[21] != '&') return 0;
    /* What follows the device ID; a key of another form (hpnp_pdo.c's
     * Usb.Serial.<ID>.<hash>, or a number) is taken from its last dot. */
    for (i = 0; id[i] && upper(key[i]) == upper((WH_WCHAR)(id[i] == '\\' ? '#' : id[i])); ++i) ;
    if (!id[i] && key[i] == '#' && key[i + 1]) instance = key + i + 1;
    else for (p = key; *p; ++p) if (*p == '.' && p[1]) instance = p + 1;
    n = addText(out, 0, capacity, "\\??\\USB#Vid_");
    for (i = 8; i < 12 && n < capacity; ++i) out[n++] = id[i];
    n = addText(out, n, capacity, "&Pid_");
    for (i = 17; i < 21 && n < capacity; ++i) out[n++] = id[i];
    n = addText(out, n, capacity, "#");
    if (n + 32 + sizeof(tail) > capacity) return 0;
    /* ftdibus.sys reads 32 characters at most, and none from a '#' on. */
    for (p = instance; *p && *p != '#' && *p != '\\'; ++p) ;
    if (!*p && p - instance <= 32)
        for (; *instance; ++instance) out[n++] = *instance;
    else
        for (h = WhKeyHash(key), i = 0; i < 8; ++i, h <<= 4) out[n++] = (WH_WCHAR)"0123456789ABCDEF"[h >> 28];
    n = addText(out, n, capacity, tail);
    out[n] = 0;
    return n;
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
    if (level == WH_LEVEL_NONE) return 0;
    /* At 6.00 too: Windows 7 answers TRUE for (6,0) and FALSE for (6,1)
     * (design record 0192, section 4). */
    return major < (level >> 8) || (major == (level >> 8) && minor <= (level & 0xffu));
}

int WhWdmVersionAvailable(unsigned major, unsigned minor)
{
    return WhLevelAvailable(WH_LEVEL_HOST, major, minor);
}

static int isLevel(unsigned value)
{
    return value == WH_LEVEL_10 || value == WH_LEVEL_105 || value == WH_LEVEL_110 ||
           value == WH_LEVEL_120 || value == WH_LEVEL_600;
}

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
    /* WdmMaxLevel's set stays 1.0 to 1.20 on NT (record 0086); the shared
     * set's 6.00 is Windows 95's ceiling only (record 0083). */
    if (!ignore) effective = WkVerCapApply(WKVC_WDM, host, cap.Have,
                                           cap.Value == WH_LEVEL_600 ? 0UL : cap.Value, capNotes);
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
unsigned WhLevelImplemented(int optedLevel)
{
    if (optedLevel == WH_LEVEL_600) return WH_LEVEL_600;
    return optedLevel == WH_LEVEL_120 || optedLevel == 1 ? WH_LEVEL_120 : WH_LEVEL_HOST;
}

unsigned long WhLevelNtDdi(unsigned level)
{
    if (level == WH_LEVEL_600) return 0x06010000UL;
    return level == WH_LEVEL_120 ? 0x05010000UL : 0x05000000UL;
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

/* ------------------------------------------- published PCI functions */

WH_U32 WhPubLayout(const struct WK_PCI_PUBLICATION *request, WH_U32 length)
{
    if (!request || length != sizeof(WK_PCI_PUBLICATION) || request->Size != sizeof(WK_PCI_PUBLICATION) ||
        request->Version != WK_PCIPUB_VERSION || request->Bus > 255 || request->Device > 31 || request->Function > 7)
        return WK_PCIPUB_WHY_LAYOUT;
    return 0;
}

int WhPubRangeHas(WH_U32 bridgeBus, WH_U32 secondary, WH_U32 subordinate, WH_U32 bus)
{
    return secondary && secondary > bridgeBus && secondary <= subordinate && bus >= secondary && bus <= subordinate;
}

WH_U32 WhPubCheckBridge(const WH_PUB_FACTS *f, WH_U32 bus)
{
    if (!f->BridgeStarted) return WK_PCIPUB_WHY_BRIDGE;
    if (!WhPubRangeHas(f->BridgeBus, f->Secondary, f->Subordinate, bus)) return WK_PCIPUB_WHY_RANGE;
    return 0;
}

WH_U32 WhPubCheck(const WH_PUB_FACTS *f, WH_U32 bus, WH_U32 identity)
{
    WH_U32 why = WhPubCheckBridge(f, bus);
    if (why) return why;
    if (f->Busy) return WK_PCIPUB_WHY_BUSY;
    if ((f->Dword0 & 0xffff) == 0xffff || !(f->Dword0 & 0xffff) || f->Dword0 != identity) return WK_PCIPUB_WHY_IDENTITY;
    if (f->Header & 0x7f) return WK_PCIPUB_WHY_HEADER;
    if (f->Command & 7) return WK_PCIPUB_WHY_DECODING;
    if (!f->HaveDriver) return WK_PCIPUB_WHY_NODRIVER;
    if (f->WinUsbTakes) return WK_PCIPUB_WHY_WINUSB;
    return 0;
}

/* One register sized: all ones written, read, the value written back and read
 * back again. 0, or the reason. */
static WH_U32 sizeOne(const WH_PUB_CONFIG *c, WH_U32 offset, WH_U32 value, WH_U32 *sized)
{
    WH_U32 back;
    /* Once the sizing write is issued the value is written back, whatever
     * the write answered: a write that failed may have changed part of it. */
    if (!c->Write(c->Context, offset, 0xffffffffu)) { c->Write(c->Context, offset, value); return WK_PCIPUB_WHY_CONFIG; }
    if (!c->Read(c->Context, offset, sized)) { c->Write(c->Context, offset, value); return WK_PCIPUB_WHY_CONFIG; }
    if (!c->Write(c->Context, offset, value) || !c->Read(c->Context, offset, &back)) return WK_PCIPUB_WHY_CONFIG;
    return back == value ? 0 : WK_PCIPUB_WHY_BAR_READBACK;
}

WH_U32 WhPubBars(const WH_PUB_CONFIG *c, WH_PUB_BAR *out, WH_U32 *count)
{
    WH_U32 i, n = 0;
    *count = 0;
    for (i = 0; i < 6; ++i) {
        WH_U32 offset = 0x10 + 4 * i, value, sized, high = 0, sizedHigh = 0, used, why;
        int wide;
        WH_BAR bar;
        if (!c->Read(c->Context, offset, &value)) return WK_PCIPUB_WHY_CONFIG | i << 16;
        if (value & 1) continue;               /* I/O: the handle places none; left as it is */
        wide = ((value >> 1) & 3) == 2 && i < 5;
        if (wide && !c->Read(c->Context, offset + 4, &high)) return WK_PCIPUB_WHY_CONFIG | i << 16;
        if ((why = sizeOne(c, offset, value, &sized)) != 0) return why | i << 16;
        if (wide && (why = sizeOne(c, offset + 4, high, &sizedHigh)) != 0) return why | i << 16;
        used = WhBarDecode(value, sized, high, sizedHigh, &bar);
        if (bar.Kind == WH_BAR_NONE) { i += used - 1; continue; }   /* no bit sticks: not implemented */
        if (sized == value && (!wide || sizedHigh == high)) return WK_PCIPUB_WHY_BAR_SIZE | i << 16;
        if (!bar.Base) return WK_PCIPUB_WHY_BAR_UNPLACED | i << 16;   /* decoded, both halves */
        if (!WhBarUsable(&bar)) return WK_PCIPUB_WHY_BAR_ABOVE_4G | i << 16;
        out[n].Index = i;
        out[n].Base = (WH_U32)bar.Base;
        out[n].Length = (WH_U32)bar.Length;
        out[n].Prefetchable = bar.Prefetchable;
        ++n;
        i += used - 1;
    }
    *count = n;
    return 0;
}

WH_U32 WhPubStep(WH_PUB_ENTRY *e, unsigned event, WH_U32 *queued)
{
    switch (event) {
    case WH_PUB_RESERVE:
        if (e->HaveNode || e->Queue != WH_PUB_QUEUE_NONE) return WK_PCIPUB_WHY_BUSY;
        e->Queue = WH_PUB_QUEUE_PREPARING;
        return 0;
    case WH_PUB_COMMIT:
        if (e->Queue != WH_PUB_QUEUE_PREPARING) return WK_PCIPUB_WHY_LAYOUT;
        e->Queue = WH_PUB_QUEUE_PUBLISH;
        e->Published = 1;
        e->Withdrawn = e->Cancel = 0;
        ++*queued;
        return 0;
    case WH_PUB_CANCEL:
        if (e->Queue != WH_PUB_QUEUE_PREPARING) return WK_PCIPUB_WHY_LAYOUT;
        e->Queue = WH_PUB_QUEUE_NONE;
        return 0;
    case WH_PUB_TAKE:
        if (e->Queue != WH_PUB_QUEUE_PUBLISH) return WK_PCIPUB_WHY_LAYOUT;
        e->Queue = WH_PUB_QUEUE_INFLIGHT;
        --*queued;
        return 0;
    case WH_PUB_INSTALL:
        if (e->Queue != WH_PUB_QUEUE_INFLIGHT) return WK_PCIPUB_WHY_LAYOUT;
        e->HaveNode = 1;
        if (e->Cancel) {
            /* A withdrawal came while it was in flight: departed, not started. */
            e->Cancel = 0;
            e->Withdrawn = 1;
            e->Queue = WH_PUB_QUEUE_WITHDRAW;
            ++*queued;
        } else e->Queue = WH_PUB_QUEUE_NONE;
        return 0;
    case WH_PUB_DROP:
        if (e->Queue != WH_PUB_QUEUE_INFLIGHT) return WK_PCIPUB_WHY_LAYOUT;
        e->Queue = WH_PUB_QUEUE_NONE;
        e->Cancel = 0;
        return 0;
    case WH_PUB_TAKE_WITHDRAW:
        if (e->Queue != WH_PUB_QUEUE_WITHDRAW) return WK_PCIPUB_WHY_LAYOUT;
        e->Queue = WH_PUB_QUEUE_NONE;
        --*queued;
        return 0;
    case WH_PUB_WITHDRAW:
        if (e->Queue == WH_PUB_QUEUE_PREPARING) return WK_PCIPUB_WHY_BUSY;
        if (!e->Published) return WK_PCIPUB_WHY_NOT_PUBLISHED;
        if (e->Queue == WH_PUB_QUEUE_PUBLISH) {
            /* Not taken yet: dropped, no node ever made. */
            e->Queue = WH_PUB_QUEUE_NONE;
            --*queued;
            return 0;
        }
        if (e->Queue == WH_PUB_QUEUE_INFLIGHT) { e->Cancel = 1; return 0; }
        if (!e->HaveNode) return WK_PCIPUB_WHY_NOT_PUBLISHED;
        if (e->Withdrawn || e->Queue == WH_PUB_QUEUE_WITHDRAW) return 0;   /* already */
        e->Withdrawn = 1;
        e->Queue = WH_PUB_QUEUE_WITHDRAW;
        ++*queued;
        return 0;
    case WH_PUB_RELEASED:
        if (!e->HaveNode) return WK_PCIPUB_WHY_LAYOUT;
        e->HaveNode = 0;
        e->Withdrawn = 0;
        return 0;
    default:
        return WK_PCIPUB_WHY_LAYOUT;
    }
}

WH_U32 WhPubState(const WH_PUB_ENTRY *e)
{
    if (!e) return WK_PCIPUB_NONE;
    switch (e->Queue) {
    case WH_PUB_QUEUE_PREPARING: case WH_PUB_QUEUE_PUBLISH: return WK_PCIPUB_QUEUED;
    case WH_PUB_QUEUE_INFLIGHT: return e->Cancel ? WK_PCIPUB_WITHDRAWING : WK_PCIPUB_QUEUED;
    case WH_PUB_QUEUE_WITHDRAW: return WK_PCIPUB_WITHDRAWING;
    default: break;
    }
    if (e->HaveNode) return e->Withdrawn ? WK_PCIPUB_WITHDRAWING : WK_PCIPUB_PRESENT;
    return e->Published ? WK_PCIPUB_GONE : WK_PCIPUB_NONE;
}

WH_U32 WhPubStatus(WH_U32 reason)
{
    switch (WK_PCIPUB_WHY_OF(reason)) {
    case 0: return 0;
    case WK_PCIPUB_WHY_LAYOUT: return 0xC000000Du;            /* STATUS_INVALID_PARAMETER */
    case WK_PCIPUB_WHY_BRIDGE: case WK_PCIPUB_WHY_RANGE: case WK_PCIPUB_WHY_DECODING:
        return 0xC0000184u;                                   /* STATUS_INVALID_DEVICE_STATE */
    case WK_PCIPUB_WHY_BUSY: case WK_PCIPUB_WHY_WINUSB: return 0x80000011u;   /* STATUS_DEVICE_BUSY */
    case WK_PCIPUB_WHY_IDENTITY: case WK_PCIPUB_WHY_NODRIVER: case WK_PCIPUB_WHY_NOT_PUBLISHED:
        return 0xC000000Eu;                                   /* STATUS_NO_SUCH_DEVICE */
    case WK_PCIPUB_WHY_NO_PDO: return 0xC000009Au;            /* STATUS_INSUFFICIENT_RESOURCES */
    default: return 0xC0000182u;                              /* STATUS_DEVICE_CONFIGURATION_ERROR */
    }
}

static WH_U32 putDecimal(WH_WCHAR *out, WH_U32 at, WH_U32 capacity, WH_U32 value)
{
    WH_WCHAR digits[10];
    WH_U32 n = 0;
    do { digits[n++] = (WH_WCHAR)('0' + value % 10); value /= 10; } while (value && n < 10);
    while (n && at + 1 < capacity) out[at++] = digits[--n];
    return at;
}

WH_U32 WhPubKeyName(WH_U32 bus, WH_U32 device, WH_U32 function, WH_WCHAR *out, WH_U32 capacity)
{
    static const char prefix[] = "Pci.";
    WH_U32 at = 0, i;
    if (!capacity) return 0;
    for (i = 0; prefix[i] && at + 1 < capacity; ++i) out[at++] = (WH_WCHAR)prefix[i];
    at = putDecimal(out, at, capacity, bus);
    if (at + 1 < capacity) out[at++] = '.';
    at = putDecimal(out, at, capacity, device);
    if (at + 1 < capacity) out[at++] = '.';
    at = putDecimal(out, at, capacity, function);
    out[at] = 0;
    return at;
}

int WhTunnelRange(WH_U32 root, WH_U32 identity, WH_U32 live, WH_U32 header, WH_U32 numbers)
{
    WH_U32 secondary = (numbers >> 8) & 0xff;
    return identity == live && (live & 0xffffu) != 0xffffu &&
           (live & 0xffffu) != 0 && ((header >> 16) & 0x7f) == 1 &&
           (numbers & 0xff) == (root >> 8) &&
           WhPubRangeHas(root >> 8, secondary, (numbers >> 16) & 0xff, secondary);
}

int WhTunnelContains(WH_U32 root, WH_U32 numbers, WH_U32 target)
{
    return target == root ||
           WhPubRangeHas(root >> 8, (numbers >> 8) & 0xff, (numbers >> 16) & 0xff, target >> 8);
}

WH_U32 WhPciAccessWidth(WH_U32 offset, WH_U32 remaining)
{
    if (remaining >= 4 && (offset & 3) == 0) return 4;
    if (remaining >= 2 && (offset & 1) == 0) return 2;
    return 1;
}

int WhPubBusForwarded(const WH_U32 *bridges, WH_U32 count, WH_PCI_READ read, void *context, WH_U32 bus)
{
    WH_U32 i;
    for (i = 0; i < count; ++i) {
        WH_U32 b = bridges[i] >> 8, slot = (bridges[i] >> 3) & 31, function = bridges[i] & 7;
        WH_U32 numbers = read(context, b, slot, function, 0x18);
        if (numbers == 0xffffffffu) continue;   /* the bridge does not answer */
        if (WhPubRangeHas(b, (numbers >> 8) & 0xff, (numbers >> 16) & 0xff, bus)) return 1;
    }
    return 0;
}

WH_U32 WhPciRoute(WH_U32 bus, int walked, int forwarded, int hal, int hidden, int legacyConfig, int mech1)
{
    if (bus > 255 || (!walked && !forwarded)) return WH_ROUTE_NONE;
    if (!walked) return mech1 ? WH_ROUTE_MECH1 : WH_ROUTE_NONE;   /* behind a walked bridge: no HAL handler */
    if (legacyConfig) return mech1 ? WH_ROUTE_MECH1 : WH_ROUTE_NONE;
    if (hidden) return WH_ROUTE_MECH1;         /* mechanism 1 found it, so it works */
    if (hal) return WH_ROUTE_HAL;
    return mech1 ? WH_ROUTE_MECH1 : WH_ROUTE_HAL;
}

WH_U32 WhWaitHold(WH_U32 wait, WH_U32 hold, WH_U32 *count)
{
    if (!wait && hold) ++*count;
    return hold;
}

WH_U32 WhWaitRelease(WH_U32 wait, WH_U32 *count)
{
    if (wait) --*count;
    return 0;
}

WH_U32 WhInvAdd(WH_INV *v, WH_U32 location, WH_U32 header, WH_U32 secondary)
{
    WH_U32 i, bus = location >> 8, parent = WH_INV_ROOT;
    for (i = 0; i < v->Count; ++i) if (v->Entry[i].Location == location) return i;
    if (v->Count >= WH_INV_MAX) { v->Overflow = 1; return WH_INV_ROOT; }
    for (i = 0; i < v->Count; ++i)
        if (v->Entry[i].Secondary && v->Entry[i].Secondary == bus) { parent = i; break; }
    v->Entry[v->Count].Location = location;
    v->Entry[v->Count].Parent = parent;
    v->Entry[v->Count].Secondary =
        ((header & 0x7f) == 1 || (header & 0x7f) == 2) && secondary && secondary != bus ? secondary & 0xff : 0;
    return v->Count++;
}

void WhInvRoot(WH_INV *v, WH_U32 bus)
{
    if (bus < 256) v->Root[bus >> 3] |= (unsigned char)(1u << (bus & 7));
}

/* The inventory's bridge whose secondary bus is bus, WH_INV_ROOT for none. */
static WH_U32 bridgeAbove(const WH_INV *v, WH_U32 bus)
{
    WH_U32 i;
    for (i = 0; i < v->Count; ++i) if (v->Entry[i].Secondary && v->Entry[i].Secondary == bus) return i;
    return WH_INV_ROOT;
}

int WhInvMayConfigure(const WH_INV *v, WH_U32 index, int (*driven)(void *context, WH_U32 location), void *context)
{
    WH_U32 steps, bus;
    if (index >= v->Count || v->Overflow) return 0;
    for (steps = 0, bus = v->Entry[index].Location >> 8;; ) {
        WH_U32 above = bridgeAbove(v, bus);
        if (above == WH_INV_ROOT) return bus < 256 && (v->Root[bus >> 3] & (1u << (bus & 7))) != 0;
        if (++steps > v->Count) return 0;
        if (driven(context, v->Entry[above].Location)) return 0;
        bus = v->Entry[above].Location >> 8;
    }
}
