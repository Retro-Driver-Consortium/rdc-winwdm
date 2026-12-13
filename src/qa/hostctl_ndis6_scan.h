/* HOSTCTL ndis6 adopt, release and list over every Net class instance
 * (Windows 98 SE/Me, Route B). Each instance goes through the existing
 * per-instance transaction; this file only selects, reports and counts.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* The disabled bits of a devnode, as the DDK's cfg.h defines them: the
 * global ConfigFlags under HKLM\Enum and the hardware profile's
 * CSConfigFlags under HKLM\Config\<profile>\Enum; and the devnode status
 * bits that Configuration Manager reports for a loaded, started node. */
#ifndef CONFIGFLAG_DISABLED
#define CONFIGFLAG_DISABLED 0x00000001UL
#endif
#ifndef CSCONFIGFLAG_DISABLED
#define CSCONFIGFLAG_DISABLED 0x00000001UL
#endif
#ifndef DN_DRIVER_LOADED
#define DN_DRIVER_LOADED 0x00000002UL
#endif
#ifndef DN_STARTED
#define DN_STARTED 0x00000008UL
#endif

/* A flags value as the registry holds it on 98: REG_BINARY or REG_DWORD,
 * one to four bytes, little-endian. 1 read, 0 absent, -1 malformed. */
static int HcN6ScanFlags(const HcValue *v, unsigned long *flags)
{
    unsigned long i;
    *flags = 0;
    if (!v->present) return 0;
    if ((v->type != 3 && v->type != 4) || v->size < 1 || v->size > 4) return -1;
    for (i = 0; i < v->size; ++i) *flags |= (unsigned long)v->data[i] << (8 * i);
    return 1;
}

/* Device Manager's Disable: either bit set. 1 disabled, 0 enabled, -1
 * a flags value cannot be read. */
static int HcN6ScanDisabled(const HcValue *config, const HcValue *profile)
{
    unsigned long global, local;
    int a = HcN6ScanFlags(config, &global), b = HcN6ScanFlags(profile, &local);
    if (a < 0 || b < 0) return -1;
    return (global & CONFIGFLAG_DISABLED) || (local & CSCONFIGFLAG_DISABLED) ? 1 : 0;
}

/* The driver of a devnode Configuration Manager lists is still loaded. */
static int HcN6ScanLoaded(unsigned long status)
{
    return (status & (DN_DRIVER_LOADED | DN_STARTED)) != 0;
}

/* The closing line of the two commands. Draft wording for the maintainers. */
#define HC_N6S_ADOPT_RESTART "Restart Windows now to use the adopted adapters."
#define HC_N6S_RELEASE_RESTART "Now update the driver of each released adapter (or remove it) in " \
    "Device Manager, run Adopt network adapters, enable the adapters and restart Windows."
#define HC_N6S_NO_RESTART "Nothing changed: no restart is needed."
#define HC_N6S_WPA_HINT "For a Wi-Fi adapter, add the WPA protocol after the restart: Control Panel, " \
    "Network, Add, Protocol, Have Disk, C:\\WINDOWS\\WINWDM\\NDIS, WINWDM WPA supplicant protocol."

enum {
    HC_N6S_ADOPTED,         /* a cleanup record of either scheme */
    HC_N6S_ELIGIBLE,        /* converted package, not adopted, vendor SYS matches */
    HC_N6S_UNFIT,           /* converted package, not adopted, WHY says what fails */
    HC_N6S_INTERRUPTED,     /* an adoption journal: the transaction finishes it */
    HC_N6S_PENDING,         /* a pending removal cleanup */
    HC_N6S_CONFLICT         /* records that the commands do not touch; WHY */
};
enum { HC_N6D_ENABLED, HC_N6D_DISABLED, HC_N6D_NONE, HC_N6D_UNKNOWN };

typedef struct {
    char instance[5];
    char desc[128];
    char vendor[256];       /* the vendor SYS leaf, empty when unknown */
    char identity[HC_N6_IDENTITY_CAP];  /* Enum\... of the one devnode, or empty */
    int state, device;
    int loaded;             /* 1 still loaded, 0 not, -1 cannot tell */
    const char *why;
} HcN6ScanItem;

/* next and nextPending: 1 a name, 0 the end, -1 an error. inspect: 1 a
 * candidate described in ITEM, 0 nothing of Route B, -1 unreadable.
 * PENDING asks about a pending removal found without a Net key. adopt and
 * release: the transaction's 1, 0 or -1, with its reason. */
typedef struct {
    void *context;
    int (*next)(void *, unsigned, char *, int);
    int (*nextPending)(void *, unsigned, char *, int);
    int (*inspect)(void *, const char *instance, int pending, HcN6ScanItem *item);
    int (*adopt)(void *, const HcN6ScanItem *, const char **why);
    int (*release)(void *, const HcN6ScanItem *, const char **why);
    void (*print)(void *, const char *line);
    /* The WPA protocol is installed: 1 yes, 0 no, -1 cannot tell. NULL: no. */
    int (*wpa)(void *);
} HcN6ScanOps;

static void hcN6ScanLine(const HcN6ScanOps *ops, const HcN6ScanItem *item, const char *a, const char *b)
{
    char line[900];
    const char *desc = item && *item->desc ? item->desc : "(no description)";
    if (!item && !*a) sprintf(line, "%.300s", b);
    else if (!item) sprintf(line, "ndis6: %.200s%.200s", a, b ? b : "");
    else sprintf(line, "%s %.127s: %.500s%.200s", item->instance, desc, a, b ? b : "");
    ops->print(ops->context, line);
}

static void hcN6ScanClear(HcN6ScanItem *item, const char *instance)
{
    memset(item, 0, sizeof(*item));
    memcpy(item->instance, instance, 4);
    item->device = HC_N6D_NONE;
    item->why = "";
}

static int hcN6ScanName(const char *name)
{
    return strlen(name) == 4 && hcN6Instance(name);
}

/* HOSTCTL ndis6 adopt: every converted, not yet adopted instance. 0 when
 * every candidate is adopted afterwards or there is none. */
static int HcNdis6AdoptAll(const HcN6ScanOps *ops)
{
    char name[256];
    unsigned i;
    int next, failed = 0, adopted = 0, seen = 0;
    for (i = 0; (next = ops->next(ops->context, i, name, sizeof(name))) == 1; ++i) {
        HcN6ScanItem item;
        const char *why;
        int rc;
        if (!hcN6ScanName(name)) continue;
        hcN6ScanClear(&item, name);
        rc = ops->inspect(ops->context, name, 0, &item);
        if (!rc) continue;
        ++seen;
        if (rc < 0) {
            hcN6ScanLine(ops, &item, "refused: ", "cannot read its settings");
            failed = 1;
            continue;
        }
        switch (item.state) {
        case HC_N6S_ADOPTED:
            hcN6ScanLine(ops, &item, "already adopted", NULL);
            continue;
        case HC_N6S_PENDING:
            hcN6ScanLine(ops, &item, "refused: ", "removal cleanup pending; restart Windows first");
            failed = 1;
            continue;
        case HC_N6S_CONFLICT:
            hcN6ScanLine(ops, &item, "refused: ", item.why);
            failed = 1;
            continue;
        default:
            break;
        }
        if (!*item.vendor) {
            hcN6ScanLine(ops, &item, "refused: ", *item.why ? item.why : "no vendor SYS is named");
            failed = 1;
            continue;
        }
        why = "cannot complete the Route B transaction";
        rc = ops->adopt(ops->context, &item, &why);
        if (rc == 1) {
            hcN6ScanLine(ops, &item, "adopted", NULL);
            ++adopted;
        } else {
            hcN6ScanLine(ops, &item, "refused: ", why);
            failed = 1;
        }
    }
    if (next < 0) {
        hcN6ScanLine(ops, NULL, "cannot enumerate Net class instances", NULL);
        failed = 1;
    } else if (!seen) hcN6ScanLine(ops, NULL, "no network adapter to adopt", NULL);
    /* Whether an adopted adapter is a Wi-Fi one is not read: the hint is
     * shown whenever the WPA protocol is not known to be installed. */
    if (adopted && (!ops->wpa || ops->wpa(ops->context) != 1))
        hcN6ScanLine(ops, NULL, "", HC_N6S_WPA_HINT);
    if (adopted) hcN6ScanLine(ops, NULL, "", HC_N6S_ADOPT_RESTART);
    else hcN6ScanLine(ops, NULL, "", HC_N6S_NO_RESTART);
    return failed;
}

/* HOSTCTL ndis6 release: every adopted instance whose device is disabled
 * and no longer loaded. 0 when each of those is released or there is none. */
static int HcNdis6ReleaseAll(const HcN6ScanOps *ops)
{
    char name[256];
    unsigned i;
    int next, failed = 0, released = 0, seen = 0;
    for (i = 0; (next = ops->next(ops->context, i, name, sizeof(name))) == 1; ++i) {
        HcN6ScanItem item;
        const char *why;
        int rc;
        if (!hcN6ScanName(name)) continue;
        hcN6ScanClear(&item, name);
        rc = ops->inspect(ops->context, name, 0, &item);
        if (!rc) continue;
        if (rc < 0) {
            ++seen;
            hcN6ScanLine(ops, &item, "refused: ", "cannot read its settings");
            failed = 1;
            continue;
        }
        if (item.state != HC_N6S_ADOPTED) continue;
        ++seen;
        if (item.device == HC_N6D_ENABLED) {
            hcN6ScanLine(ops, &item, "enabled: skipped ",
                         "(disable it in Device Manager and restart first)");
            continue;
        }
        if (item.device == HC_N6D_NONE) {
            hcN6ScanLine(ops, &item, "no device: skipped ", "(use HOSTCTL ndis6 release NNNN)");
            continue;
        }
        if (item.device != HC_N6D_DISABLED) {
            hcN6ScanLine(ops, &item, "refused: ", "cannot read whether its device is disabled");
            failed = 1;
            continue;
        }
        if (item.loaded) {
            hcN6ScanLine(ops, &item, "disabled: restart first ", item.loaded > 0 ?
                         "(its driver is still loaded)" : "(cannot tell whether its driver is still loaded)");
            failed = 1;
            continue;
        }
        why = "cannot complete the Route B transaction";
        rc = ops->release(ops->context, &item, &why);
        if (rc == 1) {
            hcN6ScanLine(ops, &item, "released", NULL);
            ++released;
        } else {
            hcN6ScanLine(ops, &item, "refused: ", why);
            failed = 1;
        }
    }
    if (next < 0) {
        hcN6ScanLine(ops, NULL, "cannot enumerate Net class instances", NULL);
        failed = 1;
    } else if (!seen) hcN6ScanLine(ops, NULL, "no adopted network adapter to release", NULL);
    if (released) hcN6ScanLine(ops, NULL, "", HC_N6S_RELEASE_RESTART);
    else hcN6ScanLine(ops, NULL, "", HC_N6S_NO_RESTART);
    return failed;
}

static const char *hcN6ScanState(int state)
{
    switch (state) {
    case HC_N6S_ADOPTED: return "adopted";
    case HC_N6S_ELIGIBLE: return "not adopted";
    case HC_N6S_UNFIT: return "not adoptable";
    case HC_N6S_INTERRUPTED: return "adoption interrupted";
    case HC_N6S_PENDING: return "pending cleanup";
    default: return "not managed";
    }
}

static const char *hcN6ScanDevice(int device)
{
    switch (device) {
    case HC_N6D_ENABLED: return "enabled";
    case HC_N6D_DISABLED: return "disabled";
    case HC_N6D_NONE: return "no device";
    default: return "device state unreadable";
    }
}

static void hcN6ScanListLine(const HcN6ScanOps *ops, const HcN6ScanItem *item)
{
    char text[600];
    sprintf(text, "%s, %.255s, %s", hcN6ScanState(item->state),
            *item->vendor ? item->vendor : "(no vendor SYS)", hcN6ScanDevice(item->device));
    if ((item->state == HC_N6S_UNFIT || item->state == HC_N6S_CONFLICT) && *item->why) {
        sprintf(text + strlen(text), " (%.200s)", item->why);
    }
    hcN6ScanLine(ops, item, text, NULL);
}

/* HOSTCTL ndis6 list: read-only. 0 none, 1 some, 2 a read error. */
static int HcNdis6List(const HcN6ScanOps *ops)
{
    static unsigned char listed[10000 / 8 + 1];
    char name[256];
    unsigned i, n;
    int next, count = 0, error = 0, pass;
    memset(listed, 0, sizeof(listed));
    for (pass = 0; pass < 2; ++pass) {
        int (*walk)(void *, unsigned, char *, int) = pass ? ops->nextPending : ops->next;
        for (i = 0; (next = walk(ops->context, i, name, sizeof(name))) == 1; ++i) {
            HcN6ScanItem item;
            int rc;
            if (!hcN6ScanName(name)) continue;
            n = (unsigned)((name[0] - '0') * 1000 + (name[1] - '0') * 100 + (name[2] - '0') * 10 + (name[3] - '0'));
            if (pass && (listed[n / 8] & (1 << (n % 8)))) continue;
            hcN6ScanClear(&item, name);
            rc = ops->inspect(ops->context, name, pass, &item);
            if (!rc) continue;
            listed[n / 8] |= (unsigned char)(1 << (n % 8));
            if (rc < 0) {
                hcN6ScanLine(ops, &item, "cannot read its settings", NULL);
                error = 1;
                continue;
            }
            ++count;
            /* Listed, yet a read of its device state failed. */
            if (item.device == HC_N6D_UNKNOWN) error = 1;
            hcN6ScanListLine(ops, &item);
        }
        if (next < 0) {
            hcN6ScanLine(ops, NULL, pass ? "cannot read the pending removals" :
                         "cannot enumerate Net class instances", NULL);
            error = 1;
        }
    }
    if (!count && !error) hcN6ScanLine(ops, NULL, "no Route B network adapters", NULL);
    return error ? 2 : count ? 1 : 0;
}
