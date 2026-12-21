/* Host test of Info's driver list for NT 3.1 to 4.0 and Windows 95
 * (gui/hosted.c; design record 0170, section 13) over a made registry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gui/hosted.h"
#include "../host/htree.h"

#define HOST "System\\CurrentControlSet\\Services\\WDMHOST"
#define CLASS "System\\CurrentControlSet\\Services\\Class\\"
#define DYN "*Config Manager\\Enum"
#define VALUES 2000
#define KEYS 4000

/* A key is a path; "*" in front is HKEY_DYN_DATA. A value makes its key and
 * every key above it. */
typedef struct { char path[320], name[24], data[300]; unsigned long type, bytes; } Value;
typedef struct { char path[480]; int open; } Key;

static Value values[VALUES];
static Key keys[KEYS];
static unsigned valueCount, keyCount, openKeys, checks, failures;
static const char *denied, *badName, *files[8], *approximate, *maximum;
static WkHostedOps ops;
static WkHosted list;
static char out[WK_HOSTED_TEXT];

static void check(int ok, const char *what)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

static void has(const char *text) { check(strstr(out, text) != NULL, text); }
static void lacks(const char *text) { check(strstr(out, text) == NULL, text); }

static void addValue(const char *path, const char *name, unsigned long type, const void *data, unsigned long bytes)
{
    Value *v = &values[valueCount++];
    if (valueCount > VALUES || bytes > sizeof(v->data)) abort();
    snprintf(v->path, sizeof(v->path), "%s", path);
    snprintf(v->name, sizeof(v->name), "%s", name);
    v->type = type;
    v->bytes = bytes;
    memcpy(v->data, data, bytes);
}

static void sz(const char *path, const char *name, const char *text) { addValue(path, name, 1, text, strlen(text) + 1); }
static void dw(const char *path, const char *name, unsigned n) { addValue(path, name, 4, &n, 4); }
static void bin(const char *path, const char *name, unsigned n) { addValue(path, name, 3, &n, 4); }
static void emptyKey(const char *path) { addValue(path, "", 1, "", 1); }

static int under(const char *path, const char *key)
{
    size_t n = strlen(key);
    return !strncmp(path, key, n) && (!path[n] || path[n] == '\\');
}

static int openOp(void *c, int root, void *parent, const char *name, void **key)
{
    Key *k;
    unsigned i;
    (void)c;
    if (keyCount == KEYS) abort();
    k = &keys[keyCount];
    if (parent) snprintf(k->path, sizeof(k->path), "%.270s\\%.200s", ((Key *)parent)->path, name);
    else snprintf(k->path, sizeof(k->path), "%s%s", root == WK_HOSTED_DYNAMIC ? "*" : "", name);
    if (denied && !strcmp(k->path, denied)) return WK_HOSTED_ERROR;
    for (i = 0; i < valueCount && !under(values[i].path, k->path); ++i) {}
    if (i == valueCount) return WK_HOSTED_NONE;
    k->open = 1;
    ++keyCount;
    ++openKeys;
    *key = k;
    return WK_HOSTED_FOUND;
}

static int subkeyOp(void *c, void *key, unsigned long index, char *name, unsigned long capacity)
{
    static char seen[512][200];
    const char *path = ((Key *)key)->path;
    size_t n = strlen(path), length;
    unsigned i, j, count = 0;
    (void)c;
    for (i = 0; i < valueCount; ++i) {
        const char *rest = values[i].path + n + 1;
        if (!under(values[i].path, path) || !values[i].path[n]) continue;
        length = strcspn(rest, "\\");
        for (j = 0; j < count; ++j)
            if (strlen(seen[j]) == length && !strncmp(seen[j], rest, length)) break;
        if (j < count) continue;
        if (count == 512 || length >= sizeof(seen[0])) abort();
        memcpy(seen[count], rest, length);
        seen[count++][length] = 0;
    }
    if (index >= count) return WK_HOSTED_NONE;
    if ((badName && !strcmp(seen[index], badName)) || strlen(seen[index]) >= capacity) return WK_HOSTED_ERROR;
    strcpy(name, seen[index]);
    return WK_HOSTED_FOUND;
}

static int valueOp(void *c, void *key, const char *name, unsigned long *type, void *data, unsigned long *bytes)
{
    unsigned i;
    (void)c;
    check(((Key *)key)->open, "a value is read through an open key");
    for (i = 0; i < valueCount; ++i) {
        Value *v = &values[i];
        unsigned long capacity = *bytes;
        if (!*v->name || strcmp(v->path, ((Key *)key)->path) || strcmp(v->name, name)) continue;
        *type = v->type;
        *bytes = v->bytes;
        if (!data) return WK_HOSTED_FOUND;
        if (v->bytes > capacity) return WK_HOSTED_ERROR;
        memcpy(data, v->data, v->bytes);
        return WK_HOSTED_FOUND;
    }
    return WK_HOSTED_NONE;
}

static void closeOp(void *c, void *key)
{
    (void)c;
    check(((Key *)key)->open, "a key is closed once");
    ((Key *)key)->open = 0;
    --openKeys;
}

static int fileOp(void *c, const char *path)
{
    unsigned i;
    (void)c;
    if (strstr(path, "locked")) return WK_HOSTED_ERROR;
    for (i = 0; i < 8; ++i)
        if (files[i] && !strcmp(files[i], path)) return WK_HOSTED_FOUND;
    return WK_HOSTED_NONE;
}

static int settingOp(void *c, const char *name, char *text, unsigned capacity)
{
    const char *from = !strcmp(name, "WdmApproximate") ? approximate : !strcmp(name, "WdmMaxLevel") ? maximum : NULL;
    (void)c;
    if (!from) return 0;
    snprintf(text, capacity, "%s", from);
    return 1;
}

static void reset(int nt)
{
    valueCount = keyCount = 0;
    memset(files, 0, sizeof(files));
    denied = badName = approximate = maximum = NULL;
    memset(&ops, 0, sizeof(ops));
    ops.open = openOp; ops.subkey = subkeyOp; ops.value = valueOp;
    ops.close = closeOp; ops.file = fileOp; ops.setting = settingOp;
    ops.nt = nt;
    ops.levels = "";
    strcpy(ops.windows, nt ? "C:\\WINNT" : "C:\\WINDOWS");
}

static void run(void)
{
    keyCount = 0;
    WkHostedBegin(&list, &ops);
    while (WkHostedStep(&list)) {}
    WkHostedRender(&list, out, sizeof(out));
    check(!openKeys, "every key is closed");
}

/* ------------------------------------------------------------------- NT */

static void nt(void)
{
    reset(1);
    run();
    has("(WDMHOST) is not installed");
    has("No driver uses RDC WinWDM.");
    sz(HOST, "ImagePath", "x");
    run();
    has("(WDMHOST) is not running");
    has("No driver uses RDC WinWDM.");
    ops.running = 1;
    run();
    lacks("not running");

    reset(1);
    files[0] = "C:\\WINNT\\System32\\DRIVERS\\good.sys";
    files[1] = "D:\\kit\\other.sys";
    sz(HOST "\\Drivers\\good", "ImagePath", "\\SystemRoot\\System32\\DRIVERS\\good.sys");
    dw(HOST "\\Drivers\\good", "HostStatus", 0);
    dw(HOST "\\Drivers\\good", "HostDevices", 2);
    sz(HOST "\\Drivers\\other", "ImagePath", "\\??\\D:\\kit\\other.sys");
    dw(HOST "\\Drivers\\other", "HostStatus", 0xC000000E);
    dw(HOST "\\Drivers\\other", "WdmLevel", 0x105);
    sz(HOST "\\Drivers\\gone", "ImagePath", "%SystemRoot%\\gone.sys");
    dw(HOST "\\Drivers\\gone", "HostStatus", 0xC0000034);
    sz(HOST "\\Drivers\\lock", "ImagePath", "\\DosDevices\\C:\\locked.sys");
    sz(HOST "\\Drivers\\device", "ImagePath", "\\Device\\Harddisk0\\a.sys");
    dw(HOST "\\Drivers\\off", "Start", 4);
    addValue(HOST "\\Drivers\\torn", "ImagePath", 1, "abc", 3);
    dw(HOST "\\Drivers\\number", "ImagePath", 7);
    dw(HOST "\\Drivers\\ks.sys", "WdmLevel", 0x110);
    sz(HOST "\\Drivers\\hid", "HardwareIds", "PCI\\X");
    dw(HOST "\\Drivers\\hid", "WdmLevel", 0x110);
    run();
    check(list.count == 9, "a library's level key is not a driver");
    has("good\r\n  Image:     C:\\WINNT\\System32\\DRIVERS\\good.sys\r\n");
    has("service good\r\n  Status:    loaded, devices: 2 (last host start)\r\n  WDM level: 1.10");
    has("D:\\kit\\other.sys\r\n");
    has("loaded, no device found (last host start)\r\n  WDM level: 1.05");
    has("C:\\WINNT\\gone.sys (the file is missing)");
    has("failed, status C0000034");
    has("C:\\locked.sys (not checked)");
    has("\\Device\\Harddisk0\\a.sys (not checked)");
    has("disabled (Start is 4)");
    has("torn\r\n  Image:     the record cannot be read");
    has("number\r\n  Image:     the record cannot be read");
    has("hid\r\n  Image:     none recorded");
    lacks("ks.sys");
    lacks("could not be read");

    ops.running = 1;
    ops.levels = "header\ngood.sys   1.05   own\nother.sys   1.10   automatic\n";
    run();
    lacks("last host start");
    has("devices: 2\r\n  WDM level: 1.05");
    has("not told");
    ops.levels = "";
    run();
    has("WDM level: restart Windows to see this");
    lacks("not told");

    ops.running = 0;
    denied = HOST "\\Drivers\\good";
    badName = "gone";
    run();
    check(list.count == 7, "an unreadable record does not end the list");
    has("Some records could not be read.");
    denied = HOST;
    badName = NULL;
    run();
    lacks("not installed");
    has("No driver found.");
    denied = HOST "\\Drivers";
    run();
    has("No driver found.");
}

/* The level shown for a host that does not run is the one the host would
 * choose at its next start. */
static void hostLevels(void)
{
    static const unsigned level[] = { 0, 0x100, 0x105, 0x110, 0x120, 0x600, 0x130 };
    unsigned a, c, s, o, i;
    for (a = 0; a < 4; ++a) for (c = 0; c < 7; ++c) for (s = 0; s < 7; ++s) for (o = 0; o < 7; ++o) for (i = 0; i < 2; ++i) {
        unsigned why, notes, capNotes, host = i ? 0x110 : a == 1 ? 0x120 : a == 2 ? 0x600 : 0x110, want;
        reset(1);
        sz(HOST "\\Drivers\\d", "ImagePath", "\\SystemRoot\\d.sys");
        if (a) dw(HOST, "WdmApproximate", a);
        if (c) dw(HOST, "WdmMaxLevel", level[c]);
        if (s) dw(HOST, "WdmLevel", level[s]);
        if (o) dw(HOST "\\Drivers\\d", "WdmLevel", level[o]);
        if (i) dw(HOST, "IgnoreLevels", 1);
        run();
        want = WhLevelChooseCapped(WhLevelValueOf(o != 0, 4, 4, level[o]), WhLevelValueOf(s != 0, 4, 4, level[s]),
                                   host, WhLevelValueOf(c != 0, 4, 4, level[c]), (int)i, &why, &notes, &capNotes);
        ++checks;
        if (list.rows[0].level != want) {
            ++failures;
            printf("FAIL: level approx=%u cap=%x system=%x own=%x ignore=%u: %x, host %x\n",
                   a, level[c], level[s], level[o], i, list.rows[0].level, want);
        }
    }
}

/* ----------------------------------------------------------- Windows 95 */

static void device(const char *id, const char *hardLoader, const char *driver, const char *softLoader, const char *file)
{
    char path[320];
    snprintf(path, sizeof(path), "Enum\\%s", id);
    sz(path, "DeviceDesc", id);
    if (hardLoader) sz(path, "DevLoader", hardLoader);
    if (!driver) return;
    sz(path, "Driver", driver);
    snprintf(path, sizeof(path), CLASS "%s", driver);
    emptyKey(path);
    if (softLoader) sz(path, "DevLoader", softLoader);
    if (file) sz(path, "NTMPDriver", file);
}

static void present(const char *number, const char *id, unsigned status, unsigned problem)
{
    char path[64];
    snprintf(path, sizeof(path), DYN "\\%s", number);
    sz(path, "HardWareKey", id);
    bin(path, "Status", status);
    bin(path, "Problem", problem);
}

static void windows95(void)
{
    reset(0);
    run();
    has("No driver found.");                    /* no Enum: unreadable, not "none" */
    device("ROOT\\NET\\0000", NULL, NULL, NULL, NULL);
    run();
    has("No driver uses RDC WinWDM.");
    lacks("WDMHOST");

    files[0] = "C:\\WINDOWS\\SYSTEM32\\DRIVERS\\snd.sys";
    files[1] = "C:\\WINDOWS\\SYSTEM\\cam.sys";
    device("PCI\\SND\\1", NULL, "MEDIA\\0001", "*WDMKIT", "snd.sys");
    device("PCI\\CAM\\1", "*wdmkit", "IMAGE\\0000", "*NTKERN", "cam.sys");
    device("PCI\\SER\\1", NULL, "PORTS\\0001", "*WDMKIT", "ser.sys");
    device("PCI\\FAIL\\1", NULL, "PORTS\\0002", "*WDMKIT", "locked.sys");
    device("PCI\\AWAY\\1", NULL, "PORTS\\0003", "*WDMKIT", "snd.sys");
    /* Other loaders and halves of a binding. */
    device("PCI\\NTK\\1", NULL, "USB\\0000", "*NTKERN", "usbhub.sys");
    device("PCI\\MASK\\1", "*NTKERN", "USB\\0001", "*WDMKIT", "masked.sys");
    device("PCI\\NOFILE\\1", NULL, "USB\\0002", "*WDMKIT", NULL);
    device("PCI\\WIN\\1", NULL, "MEDIA\\0002", "mmdevldr.vxd", NULL);
    sz("Enum\\PCI\\LOST\\1", "Driver", "USB\\0099");
    dw("Enum\\PCI\\ODD\\1", "Driver", 5);
    device("PCI\\EMPTY\\1", NULL, "USB\\0003", "*WDMKIT", "");
    device("PCI\\TYPED\\1", NULL, "USB\\0004", "*WDMKIT", NULL);
    dw(CLASS "USB\\0004", "NTMPDriver", 1);
    dw(CLASS "PORTS\\0001", "WdmLevel", 0x105);
    bin(CLASS "PORTS\\0002", "WdmLevel", 0x105);
    approximate = "1";
    present("C1", "PCI\\SND\\1", 8, 0);
    present("C2", "pci\\cam\\1", 0x408, 28);
    present("C3", "PCI\\SER\\1", 0, 0);
    present("C4", "PCI\\FAIL\\1", 8, 0);
    present("C5", "PCI\\NTK\\1", 8, 0);
    run();
    check(list.count == 5, "only the devices whose loader is *WDMKIT");
    has("PCI\\SND\\1\r\n  Image:     C:\\WINDOWS\\SYSTEM32\\DRIVERS\\snd.sys\r\n  Device:    PCI\\SND\\1\r\n"
        "  Binding:   DevLoader *WDMKIT, driver key MEDIA\\0001\r\n  Status:    started\r\n  WDM level: 1.20");
    has("C:\\WINDOWS\\SYSTEM\\cam.sys\r\n");
    has("problem code 28");
    has("ser.sys (the file is missing)");
    has("Status:    not started\r\n  WDM level: 1.05");
    has("locked.sys (not checked)");
    has("Status:    not connected");
    lacks("usbhub");
    lacks("masked");
    lacks("NOFILE");
    lacks("EMPTY");
    lacks("TYPED");
    lacks("LOST");

    maximum = "1.10";
    run();
    has("WDM level: 1.10");
    approximate = maximum = NULL;
    run();
    has("WDM level: 1.0\r\n");

    denied = DYN;
    run();
    has("Status:    not known");
    denied = "Enum\\PCI\\CAM";
    run();
    check(list.count == 4, "a denied device key does not end the walk");
    has("Some records could not be read.");
}

static void many(void)
{
    char id[64], driver[32], small[900];
    unsigned i, n;
    reset(0);
    for (i = 0; i < 260; ++i) {
        snprintf(id, sizeof(id), "PCI\\DEV%03u\\1", i);
        snprintf(driver, sizeof(driver), "MEDIA\\%04u", i);
        device(id, NULL, driver, "*WDMKIT", "a.sys");
    }
    run();
    check(list.count == WK_HOSTED_ROWS && list.total == 260, "200 rows of 260");
    has("DEV199");
    lacks("DEV200");
    has("More drivers, not shown: 60\r\n");
    for (i = 0; i <= sizeof(small); ++i) {
        memset(small, 'x', sizeof(small));
        WkHostedRender(&list, small, i);
        n = i ? (unsigned)strlen(small) : 0;
        ++checks;
        if (i && (n >= i || (n && strcmp(small + n - 2, "\r\n"))) ) {
            ++failures;
            printf("FAIL: cut text at %u\n", i);
        }
    }
    check(strstr(small, "longer than this window can show") != NULL, "a cut list says so");
    /* Closing Info in the middle of the walk. */
    for (i = 0; i < 600; i += 7) {
        keyCount = 0;
        WkHostedBegin(&list, &ops);
        for (n = 0; n < i && WkHostedStep(&list); ++n) {}
        WkHostedEnd(&list);
        WkHostedEnd(&list);
        check(!openKeys, "an early end closes every key");
        check(!WkHostedStep(&list), "nothing is read after the end");
    }
}

static void longNames(void)
{
    char name[196], path[320], data[300];
    reset(1);
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = 0;
    snprintf(path, sizeof(path), HOST "\\Drivers\\%s", name);
    memset(data, 'p', sizeof(data));
    memcpy(data, "\\SystemRoot\\", 12);
    data[258] = 0;
    addValue(path, "ImagePath", 1, data, 259);
    sz(HOST "\\Drivers\\next", "ImagePath", "C:\\a\tb.sys");
    run();
    has("next\r\n");
    has("C:\\a?b.sys");
    check(list.count == 2, "a long record does not end the list");
}

int main(void)
{
    nt();
    hostLevels();
    windows95();
    many();
    longNames();
    printf("hosted_test: %u checks, %u failures\n", checks, failures);
    return failures != 0;
}
