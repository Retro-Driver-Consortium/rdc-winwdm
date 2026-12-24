/* The drivers that use the kit on NT 3.1 to 4.0 and Windows 95, for Info
 * (design record 0170, section 13).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "hosted.h"
#include "../include/wkvercap.h"
#include <string.h>

/* winnt.h */
#define TYPE_SZ 1UL
#define TYPE_EXPAND_SZ 2UL
#define TYPE_BINARY 3UL
#define TYPE_DWORD 4UL
/* ntstatus.h: what the host records for a driver with no device. */
#define NO_SUCH_DEVICE 0xC000000EUL
/* CONFIGMG.H, the Windows 95 DDK. */
#define DN_STARTED 0x00000008UL
#define DN_HAS_PROBLEM 0x00000400UL

#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST"
#define CLASS_KEY "System\\CurrentControlSet\\Services\\"

enum { NT_DRIVERS, ENUM_BUSES, ENUM_DEVICES, ENUM_INSTANCES, PRESENT, DONE };
enum { FILE_NONE, FILE_THERE, FILE_MISSING, FILE_UNKNOWN };
enum { PRESENT_UNKNOWN, PRESENT_NO, PRESENT_YES };

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static int same(const char *a, const char *b)
{
    for (; *a && lower(*a) == lower(*b); ++a, ++b) {}
    return !*a && !*b;
}

static const char *after(const char *text, const char *prefix)
{
    for (; *prefix; ++text, ++prefix)
        if (lower(*text) != lower(*prefix)) return NULL;
    return text;
}

static const char *leafOf(const char *path)
{
    const char *leaf = path;
    for (; *path; ++path)
        if (*path == '\\' || *path == '/' || *path == ':') leaf = path + 1;
    return leaf;
}

/* 0 when the text does not fit, which leaves out as it was. */
static int append(char *out, unsigned capacity, const char *text)
{
    size_t used = strlen(out), more = strlen(text);
    if (used + more >= capacity) return 0;
    memcpy(out + used, text, more + 1);
    return 1;
}

static int join(char *out, unsigned capacity, const char *folder, const char *name)
{
    size_t n;
    *out = 0;
    if (!append(out, capacity, folder)) return 0;
    n = strlen(out);
    if ((!n || out[n - 1] != '\\') && !append(out, capacity, "\\")) return 0;
    return append(out, capacity, name);
}

/* A whole string value. One of another type or without its end is an error. */
static int textValue(const WkHostedOps *ops, void *key, const char *name, char *out, unsigned capacity)
{
    unsigned long type = 0, bytes = capacity;
    int result = ops->value(ops->context, key, name, &type, out, &bytes);
    if (result == WK_HOSTED_FOUND && ((type != TYPE_SZ && type != TYPE_EXPAND_SZ) || !bytes ||
        bytes > capacity || out[bytes - 1] || strlen(out) + 1 != bytes)) result = WK_HOSTED_ERROR;
    if (result != WK_HOSTED_FOUND) *out = 0;
    return result;
}

static int numberValue(const WkHostedOps *ops, void *key, const char *name, int binary, unsigned long *out)
{
    unsigned value = 0;
    unsigned long type = 0, bytes = sizeof(value);
    int result = ops->value(ops->context, key, name, &type, &value, &bytes);
    *out = 0;
    if (result != WK_HOSTED_FOUND) return result;
    if (bytes != sizeof(value) || (type != TYPE_DWORD && !(binary && type == TYPE_BINARY)))
        return WK_HOSTED_ERROR;
    *out = value;
    return WK_HOSTED_FOUND;
}

static unsigned fileState(const WkHostedOps *ops, const char *path)
{
    int seen = ops->file(ops->context, path);
    return seen == WK_HOSTED_FOUND ? FILE_THERE : seen == WK_HOSTED_NONE ? FILE_MISSING : FILE_UNKNOWN;
}

/* ------------------------------------------------------------------- NT */

/* The name a program opens for an ImagePath the host opens itself. */
static int hostImage(const WkHostedOps *ops, const char *value, char *out)
{
    const char *rest;
    if ((rest = after(value, "\\SystemRoot\\")) != NULL || (rest = after(value, "%SystemRoot%\\")) != NULL)
        return join(out, WK_HOSTED_PATH, ops->windows, rest);
    if ((rest = after(value, "\\??\\")) == NULL && (rest = after(value, "\\DosDevices\\")) == NULL) rest = value;
    *out = 0;
    return append(out, WK_HOSTED_PATH, rest) && out[0] && out[1] == ':';
}

/* The choice of WhLevelChooseCapped (src/host/htree.c), which the host test
 * holds it to. have is a WK_HOSTED_ answer: a value that is there and is no
 * level counts as none. */
static unsigned chooseLevel(const WkHosted *list, int have, unsigned long own)
{
    if (list->ignore) return list->reported;
    if (have == WK_HOSTED_FOUND && WkVerCapIsLevel(WKVC_WDM, own))
        return own < list->reported ? (unsigned)own : list->reported;
    return list->system && list->system < list->reported ? list->system : list->reported;
}

static void hostLevels(WkHosted *list, void *key)
{
    const WkHostedOps *ops = list->ops;
    unsigned long value;
    unsigned notes, implemented = 0x110;
    int have = numberValue(ops, key, "IgnoreLevels", 0, &value);
    list->ignore = have == WK_HOSTED_FOUND && value == 1;
    have = numberValue(ops, key, "WdmApproximate", 0, &value);
    if (!list->ignore && have == WK_HOSTED_FOUND) {
        value = WkVerCapOptInLevel(1, TYPE_DWORD, 4, value, &notes);
        if (value) implemented = (unsigned)value;
    }
    list->reported = implemented;
    have = numberValue(ops, key, "WdmMaxLevel", 0, &value);
    if (!list->ignore && have == WK_HOSTED_FOUND)
        list->reported = WkVerCapApply(WKVC_WDM, implemented, 1, value == 0x600 ? 0 : value, &notes);
    have = numberValue(ops, key, "WdmLevel", 0, &value);
    if (have == WK_HOSTED_FOUND && value != 0x100 && WkVerCapIsLevel(WKVC_WDM, value))
        list->system = (unsigned)value;
}

/* A line of HOSTCTL level's text: the image's file name, three spaces and
 * the level it was told at this start. */
static unsigned runningLevel(const char *levels, const char *file)
{
    char text[8];
    unsigned long level;
    unsigned n;
    while (*levels) {
        const char *rest = after(levels, file);
        if (rest && (rest = after(rest, "   ")) != NULL) {
            for (n = 0; n + 1 < sizeof(text) && ((rest[n] >= '0' && rest[n] <= '9') || rest[n] == '.'); ++n)
                text[n] = rest[n];
            text[n] = 0;
            return WkVerCapParseText(WKVC_WDM, text, &level) ? (unsigned)level : 0;
        }
        while (*levels && *levels != '\n') ++levels;
        if (*levels) ++levels;
    }
    return 0;
}

static void hostedDriver(WkHosted *list, const char *name)
{
    const WkHostedOps *ops = list->ops;
    WkHostedRow *row;
    char value[WK_HOSTED_PATH];
    unsigned long type, bytes = 0, own, start;
    void *key;
    int image, level;
    if (ops->open(ops->context, WK_HOSTED_MACHINE, list->keys[0], name, &key) != WK_HOSTED_FOUND) {
        ++list->unreadable;
        return;
    }
    image = textValue(ops, key, "ImagePath", value, sizeof(value));
    level = numberValue(ops, key, "WdmLevel", 0, &own);
    /* A library's key holds its level alone (docs/using/wdmhost-keys.md). */
    if (image == WK_HOSTED_NONE && level != WK_HOSTED_NONE &&
        ops->value(ops->context, key, "HardwareIds", &type, NULL, &bytes) == WK_HOSTED_NONE) goto done;
    if (list->total++ >= WK_HOSTED_ROWS) goto done;
    row = &list->rows[list->count++];
    memset(row, 0, sizeof(*row));
    append(row->name, sizeof(row->name), name);
    if (image == WK_HOSTED_FOUND) {
        if (hostImage(ops, value, row->image)) row->imageFile = (unsigned char)fileState(ops, row->image);
        else {
            row->image[0] = 0;
            append(row->image, sizeof(row->image), value);
            row->imageFile = FILE_UNKNOWN;
        }
    }
    row->imageRead = (unsigned char)(image == WK_HOSTED_ERROR);
    row->disabled = (unsigned char)(numberValue(ops, key, "Start", 0, &start) == WK_HOSTED_FOUND && start == 4);
    row->hasStatus = (unsigned char)(numberValue(ops, key, "HostStatus", 0, &row->status) == WK_HOSTED_FOUND);
    row->hasDevices = (unsigned char)(numberValue(ops, key, "HostDevices", 0, &row->devices) == WK_HOSTED_FOUND);
    if (ops->running) row->level = *row->image ? runningLevel(ops->levels, leafOf(row->image)) : 0;
    else row->level = chooseLevel(list, level, own);
done:
    ops->close(ops->context, key);
}

/* ----------------------------------------------------------- Windows 95 */

static void iniLevels(WkHosted *list)
{
    char text[32];
    unsigned notes, implemented = 0;
    if (list->ops->setting(list->ops->context, "WdmApproximate", text, sizeof(text)))
        implemented = (unsigned)WkVerCapOptInIniLevel(text, &notes);
    if (!implemented) implemented = 0x100;
    list->reported = implemented;
    if (list->ops->setting(list->ops->context, "WdmMaxLevel", text, sizeof(text)))
        list->reported = WkVerCapFromText(WKVC_WDM, implemented, text, &notes);
}

/* WINWDM.386 serves a device whose DevLoader is *WDMKIT and whose software
 * key names an NTMPDriver. A DevLoader in the hardware key hides the one in
 * the software key (readDevloaderKey, src/kernel/vxd_pnp.c). Another WDM
 * layer's device names its own loader, *NTKERN for Microsoft's, and is not
 * listed, whatever else it holds. */
static void boundDevice(WkHosted *list, const char *instance)
{
    const WkHostedOps *ops = list->ops;
    WkHostedRow *row;
    char loader[32], driver[64], file[64], path[WK_HOSTED_PATH], text[WK_HOSTED_PATH];
    void *hardware, *software = NULL;
    unsigned long own;
    int result, level;
    if (ops->open(ops->context, WK_HOSTED_MACHINE, list->keys[2], instance, &hardware) != WK_HOSTED_FOUND) {
        ++list->unreadable;
        return;
    }
    if (textValue(ops, hardware, "Driver", driver, sizeof(driver)) != WK_HOSTED_FOUND || !*driver) goto done;
    result = textValue(ops, hardware, "DevLoader", loader, sizeof(loader));
    if (result == WK_HOSTED_ERROR || (result == WK_HOSTED_FOUND && !same(loader, "*WDMKIT"))) goto done;
    strcpy(path, CLASS_KEY "Class\\");
    if (!append(path, sizeof(path), driver) ||
        ops->open(ops->context, WK_HOSTED_MACHINE, NULL, path, &software) != WK_HOSTED_FOUND) {
        software = NULL;
        goto done;
    }
    if (result == WK_HOSTED_NONE && (textValue(ops, software, "DevLoader", loader, sizeof(loader)) !=
        WK_HOSTED_FOUND || !same(loader, "*WDMKIT"))) goto done;
    if (textValue(ops, software, "NTMPDriver", file, sizeof(file)) != WK_HOSTED_FOUND || !*file) goto done;
    if (list->total++ >= WK_HOSTED_ROWS) goto done;
    row = &list->rows[list->count++];
    memset(row, 0, sizeof(*row));
    row->device[0] = 0;
    append(row->device, sizeof(row->device), list->names[0]);
    append(row->device, sizeof(row->device), "\\");
    append(row->device, sizeof(row->device), list->names[1]);
    append(row->device, sizeof(row->device), "\\");
    append(row->device, sizeof(row->device), instance);
    append(row->driver, sizeof(row->driver), driver);
    if (textValue(ops, hardware, "DeviceDesc", row->name, sizeof(row->name)) != WK_HOSTED_FOUND || !*row->name)
        textValue(ops, software, "DriverDesc", row->name, sizeof(row->name));
    if (!*row->name) append(row->name, sizeof(row->name), row->device);
    strcpy(text, "SYSTEM32\\DRIVERS\\");
    append(text, sizeof(text), file);
    if (join(row->image, sizeof(row->image), ops->windows, text)) {
        row->imageFile = (unsigned char)fileState(ops, row->image);
        if (row->imageFile == FILE_MISSING) {
            strcpy(text, "SYSTEM\\");
            append(text, sizeof(text), file);
            if (join(path, sizeof(path), ops->windows, text) && fileState(ops, path) == FILE_THERE) {
                strcpy(row->image, path);
                row->imageFile = FILE_THERE;
            }
        }
    }
    level = numberValue(ops, software, "WdmLevel", 1, &own);
    row->level = list->reported;
    if (level == WK_HOSTED_FOUND && own < 0x600 && WkVerCapIsLevel(WKVC_WDM, own) && own < list->reported)
        row->level = (unsigned)own;
done:
    if (software) ops->close(ops->context, software);
    ops->close(ops->context, hardware);
}

/* One devnode of this start, HKEY_DYN_DATA\Config Manager\Enum\<n>. */
static void presentDevice(WkHosted *list, const char *name)
{
    const WkHostedOps *ops = list->ops;
    char id[200];
    unsigned long status, problem;
    unsigned i;
    int have;
    void *key;
    if (ops->open(ops->context, WK_HOSTED_DYNAMIC, list->keys[0], name, &key) != WK_HOSTED_FOUND) return;
    if (textValue(ops, key, "HardWareKey", id, sizeof(id)) == WK_HOSTED_FOUND)
        for (i = 0; i < list->count; ++i) {
            WkHostedRow *row = &list->rows[i];
            if (!same(row->device, id)) continue;
            have = numberValue(ops, key, "Status", 1, &status);
            row->hasStatus = (unsigned char)(have == WK_HOSTED_FOUND);
            row->status = status;
            if (numberValue(ops, key, "Problem", 1, &problem) == WK_HOSTED_FOUND) row->problem = problem;
            row->present = PRESENT_YES;
            break;
        }
    ops->close(ops->context, key);
}

/* ----------------------------------------------------------------- walk */

static void shut(WkHosted *list, unsigned level)
{
    if (list->keys[level]) list->ops->close(list->ops->context, list->keys[level]);
    list->keys[level] = NULL;
}

void WkHostedBegin(WkHosted *list, const WkHostedOps *ops)
{
    void *key;
    int result;
    memset(list, 0, sizeof(*list));
    list->ops = ops;
    list->phase = DONE;
    if (!ops->nt) {
        list->installed = 1;
        iniLevels(list);
        if (ops->open(ops->context, WK_HOSTED_MACHINE, NULL, "Enum", &list->keys[0]) == WK_HOSTED_FOUND)
            list->phase = ENUM_BUSES;
        else {
            list->keys[0] = NULL;
            ++list->unreadable;
        }
        return;
    }
    result = ops->open(ops->context, WK_HOSTED_MACHINE, NULL, HOST_KEY, &key);
    list->installed = (unsigned char)(result != WK_HOSTED_NONE);
    if (result != WK_HOSTED_FOUND) {
        if (result == WK_HOSTED_ERROR) ++list->unreadable;
        return;
    }
    hostLevels(list, key);
    result = ops->open(ops->context, WK_HOSTED_MACHINE, key, "Drivers", &list->keys[0]);
    ops->close(ops->context, key);
    if (result == WK_HOSTED_FOUND) list->phase = NT_DRIVERS;
    else {
        list->keys[0] = NULL;
        if (result == WK_HOSTED_ERROR) ++list->unreadable;
    }
}

/* The next name at a level of the walk. A name that cannot be read is
 * counted and passed over; three in a row end the level. */
static int nextName(WkHosted *list, unsigned level)
{
    int result;
    list->streak = 0;
    do {
        result = list->ops->subkey(list->ops->context, list->keys[level], list->index[level]++,
                                   list->names[level], sizeof(list->names[level]));
        if (result == WK_HOSTED_ERROR) ++list->unreadable;
    } while (result == WK_HOSTED_ERROR && ++list->streak < 3);
    return result == WK_HOSTED_FOUND;
}

static int descend(WkHosted *list, unsigned level)
{
    const WkHostedOps *ops = list->ops;
    list->index[level + 1] = 0;
    if (ops->open(ops->context, WK_HOSTED_MACHINE, list->keys[level], list->names[level],
                  &list->keys[level + 1]) == WK_HOSTED_FOUND) return 1;
    list->keys[level + 1] = NULL;
    ++list->unreadable;
    return 0;
}

int WkHostedStep(WkHosted *list)
{
    const WkHostedOps *ops = list->ops;
    unsigned i;
    switch (list->phase) {
    case NT_DRIVERS:
        if (nextName(list, 0)) hostedDriver(list, list->names[0]);
        else list->phase = DONE;
        break;
    case ENUM_BUSES:
        if (nextName(list, 0)) {
            if (descend(list, 0)) list->phase = ENUM_DEVICES;
        } else {
            shut(list, 0);
            list->index[0] = 0;
            list->phase = DONE;
            if (list->count && ops->open(ops->context, WK_HOSTED_DYNAMIC, NULL, "Config Manager\\Enum",
                                         &list->keys[0]) == WK_HOSTED_FOUND) {
                for (i = 0; i < list->count; ++i) list->rows[i].present = PRESENT_NO;
                list->phase = PRESENT;
            } else list->keys[0] = NULL;
        }
        break;
    case ENUM_DEVICES:
        if (nextName(list, 1)) {
            if (descend(list, 1)) list->phase = ENUM_INSTANCES;
        } else {
            shut(list, 1);
            list->phase = ENUM_BUSES;
        }
        break;
    case ENUM_INSTANCES:
        if (nextName(list, 2)) boundDevice(list, list->names[2]);
        else {
            shut(list, 2);
            list->phase = ENUM_DEVICES;
        }
        break;
    case PRESENT:
        if (nextName(list, 0)) presentDevice(list, list->names[0]);
        else list->phase = DONE;
        break;
    }
    if (list->phase == DONE) WkHostedEnd(list);
    return list->phase != DONE;
}

void WkHostedEnd(WkHosted *list)
{
    unsigned i;
    list->phase = DONE;
    if (list->ops) for (i = 3; i > 0; --i) shut(list, i - 1);
}

/* ----------------------------------------------------------------- text */

typedef struct {
    char *text;
    unsigned used, size;
    int full;
} Out;

static void put(Out *out, const char *text)
{
    for (; *text; ++text) {
        unsigned char c = (unsigned char)*text;
        if (out->used + 1 >= out->size) {
            out->full = 1;
            break;
        }
        out->text[out->used++] = (c < 32 && c != '\r' && c != '\n') || c == 127 ? '?' : (char)c;
    }
    out->text[out->used] = 0;
}

static void putNumber(Out *out, unsigned long value, unsigned base, unsigned digits)
{
    char text[12];
    unsigned at = sizeof(text) - 1;
    text[at] = 0;
    do {
        text[--at] = "0123456789ABCDEF"[value % base];
        value /= base;
        if (digits) --digits;
    } while ((value || digits) && at);
    put(out, text + at);
}

static void field(Out *out, const char *label, const char *text)
{
    put(out, label);
    put(out, text);
    put(out, "\r\n");
}

static void image(Out *out, const WkHostedRow *row)
{
    put(out, "  Image:     ");
    if (!*row->image) put(out, row->imageRead ? "the record cannot be read" : "none recorded");
    else {
        put(out, row->image);
        if (row->imageFile == FILE_MISSING) put(out, " (the file is missing)");
        else if (row->imageFile == FILE_UNKNOWN) put(out, " (not checked)");
    }
    put(out, "\r\n");
}

static void hostRow(Out *out, const WkHosted *list, const WkHostedRow *row)
{
    field(out, row->name, "");
    image(out, row);
    field(out, "  Binding:   hosted by WDMHOST.SYS, service ", row->name);
    put(out, "  Status:    ");
    if (row->disabled) put(out, "disabled (Start is 4)");
    else {
        if (!row->hasStatus) put(out, "not loaded yet");
        else if (!row->status) put(out, "loaded");
        else if (row->status == NO_SUCH_DEVICE) put(out, "loaded, no device found");
        else {
            put(out, "failed, status ");
            putNumber(out, row->status, 16, 8);
        }
        if (row->hasStatus && row->hasDevices && row->devices) {
            put(out, ", devices: ");
            putNumber(out, row->devices, 10, 0);
        }
        if (row->hasStatus && !list->ops->running) put(out, " (last host start)");
    }
    put(out, "\r\n");
}

static void deviceRow(Out *out, const WkHostedRow *row)
{
    field(out, row->name, "");
    image(out, row);
    field(out, "  Device:    ", row->device);
    field(out, "  Binding:   DevLoader *WDMKIT, driver key ", row->driver);
    put(out, "  Status:    ");
    if (row->present == PRESENT_UNKNOWN) put(out, "not known");
    else if (row->present == PRESENT_NO) put(out, "not connected");
    else if (row->problem || (row->hasStatus && (row->status & DN_HAS_PROBLEM))) {
        put(out, "problem code ");
        putNumber(out, row->problem, 10, 0);
    } else if (row->hasStatus) put(out, row->status & DN_STARTED ? "started" : "not started");
    else put(out, "connected");
    put(out, "\r\n");
}

static void levelRow(Out *out, const WkHosted *list, const WkHostedRow *row)
{
    put(out, "  WDM level: ");
    /* A host of an earlier kit that does not know the request runs until
     * the next start (record 0177, section 6.7). */
    put(out, row->level ? WkVerCapName(WKVC_WDM, row->level) :
             list->ops->nt && list->ops->running && !*list->ops->levels ?
             "restart Windows to see this" : "not told");
    put(out, "\r\n");
}

void WkHostedRenderOne(const WkHosted *list, unsigned index, char *text, unsigned capacity)
{
    Out out;
    if (!capacity) return;
    out.text = text; out.size = capacity; out.used = 0; out.full = 0;
    *text = 0;
    if (index >= list->count) return;
    if (list->ops->nt) hostRow(&out, list, &list->rows[index]);
    else deviceRow(&out, &list->rows[index]);
    levelRow(&out, list, &list->rows[index]);
}

void WkHostedRender(const WkHosted *list, char *text, unsigned capacity)
{
    static const char cut[] = "The list is longer than this window can show.\r\n";
    Out out;
    unsigned i, whole = 0;
    if (!capacity) return;
    out.text = text; out.size = capacity; out.used = 0; out.full = 0;
    *text = 0;
    if (capacity <= sizeof(cut)) return;
    out.size -= sizeof(cut) - 1;
    if (list->ops->nt) {
        if (!list->installed) put(&out, "The driver host (WDMHOST) is not installed.\r\n\r\n");
        else if (!list->ops->running)
            put(&out, "The driver host (WDMHOST) is not running. This is its last record.\r\n\r\n");
    }
    if (!list->count) put(&out, list->unreadable ? "No driver found.\r\n\r\n" : "No driver uses RDC WinWDM.\r\n\r\n");
    whole = out.used;
    for (i = 0; i < list->count && !out.full; ++i) {
        const WkHostedRow *row = &list->rows[i];
        if (list->ops->nt) hostRow(&out, list, row);
        else deviceRow(&out, row);
        levelRow(&out, list, row);
        put(&out, "\r\n");
        if (!out.full) whole = out.used;
    }
    if (!out.full && list->total > list->count) {
        put(&out, "More drivers, not shown: ");
        putNumber(&out, list->total - list->count, 10, 0);
        put(&out, "\r\n");
        if (!out.full) whole = out.used;
    }
    if (!out.full && list->unreadable) {
        put(&out, "Some records could not be read.\r\n");
        if (!out.full) whole = out.used;
    }
    if (out.full) {
        /* End after the last whole driver and say that there are more. */
        out.used = whole;
        out.size = capacity;
        out.full = 0;
        put(&out, cut);
    }
}
