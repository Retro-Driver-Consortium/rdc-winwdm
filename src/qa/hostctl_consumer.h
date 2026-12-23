/* The rule a program follows before it offers a per-device setting of a
 * hosted driver: whether the host will leave the setting as it is written
 * (design record 0188, section 3.4). No program of this kit offers one; the
 * rule is kept here, with its test, for those that do.
 *
 * Include it after hostctl_inf.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HOSTCTL_CONSUMER_H
#define HOSTCTL_CONSUMER_H

enum { HC_SETTING_NOT_KNOWN, HC_SETTING_KEPT };

/* What a template part's values land under, below the node's key. */
static const char *const hcPartTarget[INF_PARTS] = { "", "Device Parameters" };

typedef struct {
    const INFOPS *ops;
    const char *subkey, *name;              /* the setting, below Devices\<key> */
    int marked, plain, unread;
    char path[INF_MARKER_PATH];             /* where the key being read lands */
} HCSETTING;

/* Whether the key that lands at path is the setting's, or above it: the
 * leading components are the same. */
static int hcSettingAbove(const char *path, const char *subkey, int itself)
{
    for (; *path; ++path, ++subkey)
        if (infFold((unsigned char)*path) != infFold((unsigned char)*subkey)) return 0;
    return itself ? !*subkey : *subkey != 0;
}

/* Reads one key of a template and the marker key that mirrors it, NULL when
 * there is none. */
static void hcSettingKey(HCSETTING *s, void *key, void *markers)
{
    static char name[INF_NAME];
    const INFOPS *ops = s->ops;
    const INFMARKOPS *read = ops->markers;
    size_t length = strlen(s->path);
    int index, result;
    for (index = 0; (result = read->value(ops->context, key, index, name, INF_NAME)) != INF_ENTRY_NONE; ++index) {
        if (result != INF_ENTRY_READ || read->holds(ops->context, key, name, 0) != 1) {
            s->unread = 1;                  /* not all of it can be told */
            if (result == INF_ENTRY_FAILED) return;
            continue;
        }
        if (!hcSettingAbove(s->path, s->subkey, 1)) continue;
        /* The registry may take a name outside the set for the setting's:
         * its folding of such names is not known here. */
        if (!infPlainAscii(name)) { s->unread = 1; continue; }
        if (!infSameName(name, s->name)) continue;
        if (markers && read->holds(ops->context, markers, name, 0) == 1) s->marked = 1;
        else s->plain = 1;
    }
    for (index = 0; (result = read->key(ops->context, key, index, name, INF_NAME)) != INF_ENTRY_NONE; ++index) {
        void *child, *marked;
        if (result != INF_ENTRY_READ || length + strlen(name) + 2 > sizeof(s->path) ||
            !(child = read->open(ops->context, key, name))) {
            s->unread = 1;
            if (result == INF_ENTRY_FAILED) return;
            continue;
        }
        if (!infPlainAscii(name) && hcSettingAbove(s->path, s->subkey, 0) && (!length || s->subkey[length] == '\\'))
            s->unread = 1;                  /* as with a value: it may be a key on the way */
        marked = markers ? read->open(ops->context, markers, name) : NULL;
        sprintf(s->path + length, "%s%s", length ? "\\" : "", name);
        hcSettingKey(s, child, marked);
        s->path[length] = 0;
        if (marked) ops->close(ops->context, marked);
        ops->close(ops->context, child);
    }
}

/* Every AddReg key of one hosted driver. */
static void hcSettingDriver(HCSETTING *s, void *driver)
{
    static char id[INF_NAME];
    const INFOPS *ops = s->ops;
    const INFMARKOPS *read = ops->markers;
    void *ids = read->open(ops->context, driver, "AddReg");
    int index, result, part;
    if (!ids) return;                       /* none, or a failure that was counted */
    for (index = 0; (result = read->key(ops->context, ids, index, id, INF_NAME)) != INF_ENTRY_NONE; ++index) {
        void *key = result == INF_ENTRY_READ ? read->open(ops->context, ids, id) : NULL;
        if (!key) {
            s->unread = 1;
            if (result == INF_ENTRY_FAILED) break;
            continue;
        }
        for (part = 0; part < INF_PARTS; ++part) {
            void *values = read->open(ops->context, key, infPart[part]);
            void *markers = values ? read->open(ops->context, key, infPartMarkers[part]) : NULL;
            strcpy(s->path, hcPartTarget[part]);
            if (values) hcSettingKey(s, values, markers);
            if (markers) ops->close(ops->context, markers);
            if (values) ops->close(ops->context, values);
        }
        ops->close(ops->context, key);
    }
    ops->close(ops->context, ids);
}

/* Whether the value "name" of the subkey below the node's key is left alone
 * by every replay that starts from now on. The templates of every hosted
 * driver are read, since which of them the host replays into a node cannot
 * be seen from outside: one unmarked value that lands on the setting, in any
 * of them, is enough for "not known", and so is a key that cannot be read.
 * A setting whose own name or subkey is not printable ASCII is not known, and
 * neither is one that a template's name outside that set may stand for.
 * The value must also be in the node's key already: a replay under way may
 * have found it missing and be about to write the INF's, over the first one
 * written here. ops is the registry adapter; the caller holds the template
 * mutex. */
static int hcSettingKept(const INFOPS *ops, const char *driversKey, const char *deviceKey,
                         const char *subkey, const char *name)
{
    static HCSETTING s;
    static char driver[INF_NAME], normal[INF_MARKER_PATH];
    const INFMARKOPS *read = ops->markers;
    int before = ops->failures(ops->context), index, result, present;
    void *drivers, *device;
    memset(&s, 0, sizeof(s));
    s.ops = ops;
    if (strlen(subkey) >= sizeof(normal) || !infPlainAscii(subkey) || !infPlainAscii(name)) return HC_SETTING_NOT_KNOWN;
    strcpy(normal, subkey);
    infPathNormal(normal);
    s.subkey = subkey = normal;
    s.name = name;
    drivers = read->open(ops->context, NULL, driversKey);
    if (!drivers) return HC_SETTING_NOT_KNOWN;
    for (index = 0; (result = read->key(ops->context, drivers, index, driver, INF_NAME)) != INF_ENTRY_NONE; ++index) {
        void *key = result == INF_ENTRY_READ ? read->open(ops->context, drivers, driver) : NULL;
        if (!key) {
            s.unread = 1;
            if (result == INF_ENTRY_FAILED) break;
            continue;
        }
        hcSettingDriver(&s, key);
        ops->close(ops->context, key);
    }
    ops->close(ops->context, drivers);
    if (s.unread || s.plain || !s.marked || ops->failures(ops->context) != before) return HC_SETTING_NOT_KNOWN;

    device = read->open(ops->context, NULL, deviceKey);
    if (device && *subkey) {
        void *below = read->open(ops->context, device, subkey);
        ops->close(ops->context, device);
        device = below;
    }
    present = device && read->holds(ops->context, device, name, 0) == 1;
    if (device) ops->close(ops->context, device);
    return present ? HC_SETTING_KEPT : HC_SETTING_NOT_KNOWN;
}

#endif
