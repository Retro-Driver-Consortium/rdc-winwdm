/* Host tests of HOSTCTL ndis6 adopt, release and list over every Net
 * instance (hostctl_ndis6_scan.h): selection, the disabled detection,
 * skip and continue, and the exit codes.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "hostctl_ndis6_scan.h"

typedef struct {
    const char *name;
    int inspect;                /* inspect's answer */
    int state, device, loaded;
    const char *vendor, *why;
    int answer;                 /* adopt or release: 1, 0 or -1 */
    int calls;
} Scan6Entry;

typedef struct {
    Scan6Entry *net, *pending;
    unsigned netCount, pendingCount;
    int netError, pendingError;
    char lines[16][900];
    unsigned lineCount;
    int wpa;
} Scan6World;

static int scan6Wpa(void *context)
{
    return ((Scan6World *)context)->wpa;
}

static int scan6Next(void *context, unsigned index, char *name, int capacity)
{
    Scan6World *w = context;
    if (index >= w->netCount) return w->netError ? -1 : 0;
    snprintf(name, (size_t)capacity, "%s", w->net[index].name);
    return 1;
}

static int scan6NextPending(void *context, unsigned index, char *name, int capacity)
{
    Scan6World *w = context;
    if (index >= w->pendingCount) return w->pendingError ? -1 : 0;
    snprintf(name, (size_t)capacity, "%s", w->pending[index].name);
    return 1;
}

static Scan6Entry *scan6Find(Scan6World *w, const char *name, int pending)
{
    unsigned i, n = pending ? w->pendingCount : w->netCount;
    Scan6Entry *e = pending ? w->pending : w->net;
    for (i = 0; i < n; ++i)
        if (!strcmp(e[i].name, name)) return &e[i];
    return NULL;
}

static int scan6Inspect(void *context, const char *instance, int pending, HcN6ScanItem *item)
{
    Scan6Entry *e = scan6Find(context, instance, pending);
    if (!e) return 0;
    item->state = e->state;
    item->device = e->device;
    item->loaded = e->loaded;
    sprintf(item->desc, "Adapter %s", instance);
    if (e->vendor) strcpy(item->vendor, e->vendor);
    if (e->why) item->why = e->why;
    if (item->device == HC_N6D_DISABLED || item->device == HC_N6D_ENABLED)
        sprintf(item->identity, "Enum\\PCI\\NIC\\%s", instance);
    return e->inspect;
}

static int scan6Apply(void *context, const HcN6ScanItem *item, const char **why)
{
    Scan6Entry *e = scan6Find(context, item->instance, 0);
    ++e->calls;
    *why = e->answer == 1 ? "done" : "transaction refused";
    return e->answer;
}

static void scan6Print(void *context, const char *line)
{
    Scan6World *w = context;
    if (w->lineCount < 16) snprintf(w->lines[w->lineCount++], 900, "%s", line);
}

static HcN6ScanOps scan6Ops(Scan6World *w)
{
    HcN6ScanOps ops = { NULL, scan6Next, scan6NextPending, scan6Inspect, scan6Apply, scan6Apply, scan6Print, scan6Wpa };
    ops.context = w;
    w->lineCount = 0;
    return ops;
}

static int scan6Has(const Scan6World *w, const char *line)
{
    unsigned i;
    for (i = 0; i < w->lineCount; ++i)
        if (!strcmp(w->lines[i], line)) return 1;
    return 0;
}

static void net6ScanFlags(void)
{
    HcValue config, profile;
    unsigned long flags;
    memset(&config, 0, sizeof(config));
    memset(&profile, 0, sizeof(profile));
    CHECK(HcN6ScanDisabled(&config, &profile) == 0);
    config.present = 1; config.type = 3; config.size = 4;
    config.data[0] = 0x01;
    CHECK(HcN6ScanDisabled(&config, &profile) == 1);
    config.data[0] = 0x04;                      /* another bit only */
    CHECK(HcN6ScanDisabled(&config, &profile) == 0);
    profile.present = 1; profile.type = 4; profile.size = 4;
    profile.data[0] = 0x01;
    CHECK(HcN6ScanDisabled(&config, &profile) == 1);
    profile.data[0] = 0x02;                     /* CSCONFIGFLAG_DO_NOT_CREATE */
    CHECK(HcN6ScanDisabled(&config, &profile) == 0);
    profile.type = 1;                           /* a string is malformed */
    CHECK(HcN6ScanDisabled(&config, &profile) == -1);
    profile.type = 3; profile.size = 5;
    CHECK(HcN6ScanDisabled(&config, &profile) == -1);
    profile.size = 1; profile.data[0] = 1;
    CHECK(HcN6ScanDisabled(&config, &profile) == 1);
    config.size = 2; config.data[0] = 0; config.data[1] = 1;
    CHECK(HcN6ScanFlags(&config, &flags) == 1 && flags == 0x100);
    CHECK(HcN6ScanLoaded(DN_STARTED) && HcN6ScanLoaded(DN_DRIVER_LOADED) && !HcN6ScanLoaded(0x400));
}

static void net6ScanAdopt(void)
{
    Scan6Entry net[] = {
        { "0000", 1, HC_N6S_ADOPTED, HC_N6D_ENABLED, 0, "a.sys", NULL, 1, 0 },
        { "0001", 1, HC_N6S_ELIGIBLE, HC_N6D_ENABLED, 0, "b.sys", NULL, 1, 0 },
        { "0002", 0, 0, 0, 0, NULL, NULL, 1, 0 },                 /* not Route B */
        { "0003", 1, HC_N6S_UNFIT, HC_N6D_DISABLED, 0, "c.sys", NULL, 0, 0 },
        { "0004", 1, HC_N6S_UNFIT, HC_N6D_ENABLED, 0, NULL, "no vendor SYS is named", 1, 0 },
        { "0005", 1, HC_N6S_ELIGIBLE, HC_N6D_DISABLED, 0, "d.sys", NULL, 1, 0 },
        { "0006", 1, HC_N6S_PENDING, HC_N6D_NONE, 0, "e.sys", NULL, 1, 0 },
        { "x007", 1, HC_N6S_ELIGIBLE, HC_N6D_ENABLED, 0, "f.sys", NULL, 1, 0 }, /* not a Net number */
    };
    Scan6World w;
    HcN6ScanOps ops;
    memset(&w, 0, sizeof(w));
    w.net = net;
    w.netCount = sizeof(net) / sizeof(net[0]);
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1);
    CHECK(!net[0].calls && net[1].calls == 1 && !net[2].calls && net[3].calls == 1 &&
          !net[4].calls && net[5].calls == 1 && !net[6].calls && !net[7].calls);
    CHECK(scan6Has(&w, "0000 Adapter 0000: already adopted"));
    CHECK(scan6Has(&w, "0001 Adapter 0001: adopted"));
    CHECK(scan6Has(&w, "0003 Adapter 0003: refused: transaction refused"));
    CHECK(scan6Has(&w, "0004 Adapter 0004: refused: no vendor SYS is named"));
    CHECK(scan6Has(&w, "0005 Adapter 0005: adopted"));
    CHECK(scan6Has(&w, "0006 Adapter 0006: refused: removal cleanup pending; restart Windows first"));
    CHECK(scan6Has(&w, "Restart Windows now to use the adopted adapters."));
    CHECK(!strcmp(w.lines[w.lineCount - 1], HC_N6S_ADOPT_RESTART));
    CHECK(!strcmp(w.lines[w.lineCount - 2], "For a Wi-Fi adapter, add the WPA protocol after the restart: Control Panel, "
          "Network, Add, Protocol, Have Disk, C:\\WINDOWS\\WINWDM\\NDIS, WINWDM WPA supplicant protocol."));
    CHECK(w.lineCount == 8);
    /* The protocol installed: no hint; cannot tell: the hint. */
    w.wpa = 1;
    net[1].calls = net[3].calls = net[5].calls = 0;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1 && w.lineCount == 7 && !scan6Has(&w, HC_N6S_WPA_HINT));
    w.wpa = -1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1 && scan6Has(&w, HC_N6S_WPA_HINT));
    w.wpa = 0;
    /* Every candidate adopted or already adopted: 0. */
    w.netCount = 2;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 0);
    /* Only adopted ones: 0, and no restart is needed. */
    w.netCount = 1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 0 && w.lineCount == 2 &&
          !strcmp(w.lines[1], "Nothing changed: no restart is needed."));
    /* None: 0 with a line. */
    w.net = net + 2;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 0 && scan6Has(&w, "ndis6: no network adapter to adopt"));
    /* An outstanding recovery and an enumeration error both fail. */
    w.net = net;
    net[1].answer = -1;
    w.netCount = 2;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1 && !scan6Has(&w, HC_N6S_ADOPT_RESTART) &&
          scan6Has(&w, HC_N6S_NO_RESTART));
    net[1].answer = 1;
    w.netError = 1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1 && scan6Has(&w, "ndis6: cannot enumerate Net class instances"));
    /* An unreadable instance fails and the next is still adopted. */
    w.netError = 0;
    net[0].inspect = -1;
    net[1].calls = 0;
    ops = scan6Ops(&w);
    CHECK(HcNdis6AdoptAll(&ops) == 1 && net[1].calls == 1 &&
          scan6Has(&w, "0000 Adapter 0000: refused: cannot read its settings"));
}

static void net6ScanRelease(void)
{
    Scan6Entry net[] = {
        { "0000", 1, HC_N6S_ADOPTED, HC_N6D_ENABLED, 1, "a.sys", NULL, 1, 0 },
        { "0001", 1, HC_N6S_ADOPTED, HC_N6D_DISABLED, 0, "b.sys", NULL, 1, 0 },
        { "0002", 1, HC_N6S_ADOPTED, HC_N6D_DISABLED, 1, "c.sys", NULL, 1, 0 },
        { "0003", 1, HC_N6S_ADOPTED, HC_N6D_DISABLED, -1, "d.sys", NULL, 1, 0 },
        { "0004", 1, HC_N6S_ADOPTED, HC_N6D_DISABLED, 0, "e.sys", NULL, 0, 0 },
        { "0005", 1, HC_N6S_ELIGIBLE, HC_N6D_DISABLED, 0, "f.sys", NULL, 1, 0 },
        { "0006", 1, HC_N6S_ADOPTED, HC_N6D_NONE, -1, "g.sys", NULL, 1, 0 },
        { "0007", 1, HC_N6S_ADOPTED, HC_N6D_UNKNOWN, -1, "h.sys", NULL, 1, 0 },
        { "0008", 1, HC_N6S_ADOPTED, HC_N6D_DISABLED, 0, "i.sys", NULL, 1, 0 },
    };
    Scan6World w;
    HcN6ScanOps ops;
    memset(&w, 0, sizeof(w));
    w.net = net;
    w.netCount = sizeof(net) / sizeof(net[0]);
    ops = scan6Ops(&w);
    CHECK(HcNdis6ReleaseAll(&ops) == 1);
    CHECK(!net[0].calls && net[1].calls == 1 && !net[2].calls && !net[3].calls && net[4].calls == 1 &&
          !net[5].calls && !net[6].calls && !net[7].calls && net[8].calls == 1);
    CHECK(scan6Has(&w, "0000 Adapter 0000: enabled: skipped (disable it in Device Manager and restart first)"));
    CHECK(scan6Has(&w, "0001 Adapter 0001: released"));
    CHECK(scan6Has(&w, "0002 Adapter 0002: disabled: restart first (its driver is still loaded)"));
    CHECK(scan6Has(&w, "0003 Adapter 0003: disabled: restart first (cannot tell whether its driver is still loaded)"));
    CHECK(scan6Has(&w, "0004 Adapter 0004: refused: transaction refused"));
    CHECK(scan6Has(&w, "0006 Adapter 0006: no device: skipped (use HOSTCTL ndis6 release NNNN)"));
    CHECK(scan6Has(&w, "0007 Adapter 0007: refused: cannot read whether its device is disabled"));
    CHECK(scan6Has(&w, "0008 Adapter 0008: released"));
    CHECK(!strcmp(w.lines[w.lineCount - 1], "Now update the driver of each released adapter (or remove it) in "
          "Device Manager, run Adopt network adapters, enable the adapters and restart Windows."));
    /* Enabled and released only: 0. */
    w.netCount = 2;
    ops = scan6Ops(&w);
    CHECK(HcNdis6ReleaseAll(&ops) == 0);
    /* Enabled only: skipped, 0, no restart is needed. */
    w.netCount = 1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6ReleaseAll(&ops) == 0 && w.lineCount == 2 && !strcmp(w.lines[1], HC_N6S_NO_RESTART));
    /* Nothing adopted: 0 with a line. */
    w.net = net + 5;
    ops = scan6Ops(&w);
    CHECK(HcNdis6ReleaseAll(&ops) == 0 && scan6Has(&w, "ndis6: no adopted network adapter to release") &&
          scan6Has(&w, HC_N6S_NO_RESTART));
}

static void net6ScanList(void)
{
    Scan6Entry net[] = {
        { "0000", 1, HC_N6S_ADOPTED, HC_N6D_ENABLED, 1, "a.sys", NULL, 1, 0 },
        { "0001", 0, 0, 0, 0, NULL, NULL, 1, 0 },
        { "0002", 1, HC_N6S_ELIGIBLE, HC_N6D_DISABLED, 0, "b.sys", NULL, 1, 0 },
        { "0003", 1, HC_N6S_UNFIT, HC_N6D_ENABLED, 0, "c.sys", "the vendor SYS is not in SYSTEM", 1, 0 },
        { "0004", 1, HC_N6S_PENDING, HC_N6D_NONE, 0, "d.sys", NULL, 1, 0 },
    };
    Scan6Entry pending[] = {
        { "0004", 1, HC_N6S_PENDING, HC_N6D_NONE, 0, "d.sys", NULL, 1, 0 },
        { "0009", 1, HC_N6S_PENDING, HC_N6D_NONE, 0, "e.sys", NULL, 1, 0 },
    };
    Scan6World w;
    HcN6ScanOps ops;
    unsigned i;
    memset(&w, 0, sizeof(w));
    w.net = net;
    w.netCount = sizeof(net) / sizeof(net[0]);
    w.pending = pending;
    w.pendingCount = 2;
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 1);
    CHECK(w.lineCount == 5);
    CHECK(scan6Has(&w, "0000 Adapter 0000: adopted, a.sys, enabled"));
    CHECK(scan6Has(&w, "0002 Adapter 0002: not adopted, b.sys, disabled"));
    CHECK(scan6Has(&w, "0003 Adapter 0003: not adoptable, c.sys, enabled (the vendor SYS is not in SYSTEM)"));
    CHECK(scan6Has(&w, "0004 Adapter 0004: pending cleanup, d.sys, no device"));
    CHECK(scan6Has(&w, "0009 Adapter 0009: pending cleanup, e.sys, no device"));
    /* Read-only: list never adopts or releases. */
    for (i = 0; i < w.netCount; ++i) CHECK(!net[i].calls);
    /* None: 0. */
    w.net = net + 1;
    w.netCount = 1;
    w.pendingCount = 0;
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 0 && scan6Has(&w, "ndis6: no Route B network adapters"));
    /* A read error: 2, the others still listed. */
    w.net = net;
    w.netCount = 3;
    net[2].inspect = -1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 2 && scan6Has(&w, "0000 Adapter 0000: adopted, a.sys, enabled") &&
          scan6Has(&w, "0002 Adapter 0002: cannot read its settings"));
    net[2].inspect = 1;
    w.pendingError = 1;
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 2 && scan6Has(&w, "ndis6: cannot read the pending removals"));
    /* A device state that cannot be read is listed and is a read error. */
    w.pendingError = 0;
    net[2].device = HC_N6D_UNKNOWN;
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 2 && scan6Has(&w, "0002 Adapter 0002: not adopted, b.sys, device state unreadable"));
    /* A long vendor name keeps the device state on the line. */
    net[2].device = HC_N6D_DISABLED;
    net[2].vendor = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
        "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA.SYS";
    ops = scan6Ops(&w);
    CHECK(HcNdis6List(&ops) == 1 && strstr(w.lines[1], ".SYS, disabled") != NULL);
}

static void net6ScanTests(void)
{
    net6ScanFlags();
    net6ScanAdopt();
    net6ScanRelease();
    net6ScanList();
}
