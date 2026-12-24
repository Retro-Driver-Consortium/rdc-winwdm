/* hostctl_record_test.c - HOSTCTL install /record and remove /files (design
 * record 0197, section 4) over a registry of two hives and a disk in memory.
 * Every single write is one step. The run is cut after each step, with each
 * hive once as written and once as last committed, and each step is made to
 * fail once, alone and together with every later one. After each of these the
 * state is judged, and Install and Uninstall are run from it.
 * hostctl_record_test.py builds it from the commands' own source.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hostctl_inf.h"

typedef unsigned int DWORD;
typedef unsigned char BYTE;
typedef int LONG;
typedef struct KEY KEY, *HKEY;
typedef struct VALUE { char name[128]; unsigned char data[512]; unsigned size, type; struct VALUE *next; } VALUE;
struct KEY { char name[128]; KEY *child, *next; VALUE *value; };
#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_WRITE_FAULT 29
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define REG_OPTION_VOLATILE 1
#define KEY_SET_VALUE 2
#define MAX_PATH 260
#define HOST_KEY "System\\CurrentControlSet\\Services\\WDMHOST"
#define HKEY_LOCAL_MACHINE ((HKEY)NULL)

static const char *testing;
static int failures, checks;
static long step, cutAt, failAt, failAll;
static jmp_buf cut;

static void check(int ok, const char *name)
{
    ++checks;
    if (ok) return;
    if (++failures < 20) printf("FAIL %s: %s (cut %ld, fail %ld)\n", name, testing, cutAt, failAt);
}

/* Before a write: 1 when it fails. After it: the power goes. */
static int refused(void) { ++step; return failAt && (step == failAt || (failAll && step > failAt)); }
static void written(void) { if (cutAt && step == cutAt) longjmp(cut, 1); }

/* ------------------------------------------------------------- the world */
#define FILES 8
typedef struct { char Name[48], Text[32]; } DISKFILE;
typedef struct { KEY Hive[2]; DISKFILE Disk[FILES]; } WORLD;        /* hive 0 System, 1 Software */
static WORLD world, saved;                                          /* saved: the hives as committed */

static void freeKey(KEY *key)
{
    while (key->child) { KEY *c = key->child; key->child = c->next; freeKey(c); free(c); }
    while (key->value) { VALUE *v = key->value; key->value = v->next; free(v); }
}

static void copyKey(KEY *to, const KEY *from)
{
    const KEY *c;
    const VALUE *v;
    KEY **key = &to->child;
    VALUE **value = &to->value;
    memset(to, 0, sizeof(*to));
    strcpy(to->name, from->name);
    for (v = from->value; v; v = v->next, value = &(*value)->next) { *value = malloc(sizeof(VALUE)); **value = *v; (*value)->next = NULL; }
    for (c = from->child; c; c = c->next, key = &(*key)->next) { *key = malloc(sizeof(KEY)); copyKey(*key, c); }
}

static void copyWorld(WORLD *to, const WORLD *from)
{
    int i;
    for (i = 0; i < 2; ++i) { freeKey(&to->Hive[i]); copyKey(&to->Hive[i], &from->Hive[i]); }
    memcpy(to->Disk, from->Disk, sizeof(to->Disk));
}

static int same(const char *a, const char *b) { return infSameName(a, b); }

static KEY *childOf(KEY *key, const char *name)
{
    KEY *c;
    for (c = key->child; c; c = c->next) if (same(c->name, name)) return c;
    return NULL;
}

static LONG walk(HKEY from, const char *path, int create, HKEY *out)
{
    KEY *key = from;
    int volatileKey = strstr(path, "InstalledAway") != NULL;
    while (*path) {
        char part[128];
        size_t n = strcspn(path, "\\");
        KEY *c, **at;
        memcpy(part, path, n);
        part[n] = 0;
        path += n + (path[n] == '\\');
        if (!key) { key = &world.Hive[same(part, "Software")]; continue; }
        c = childOf(key, part);
        if (!c) {
            if (!create) return ERROR_FILE_NOT_FOUND;
            if (refused()) return ERROR_ACCESS_DENIED;
            c = calloc(1, sizeof(*c));
            strcpy(c->name, part);
            for (at = &key->child; *at; at = &(*at)->next) ;
            *at = c;
            written();
        }
        key = c;
    }
    (void)volatileKey;
    *out = key;
    return ERROR_SUCCESS;
}

static LONG RegCreateKey(HKEY key, const char *path, HKEY *out) { return walk(key, path, 1, out); }
static LONG RegCreateKeyEx(HKEY key, const char *path, DWORD zero, char *cls, DWORD options, DWORD access, void *sd, HKEY *out, DWORD *made)
{ (void)zero; (void)cls; (void)options; (void)access; (void)sd; *made = 1; return walk(key, path, 1, out); }
static LONG RegOpenKey(HKEY key, const char *path, HKEY *out) { return walk(key, path, 0, out); }
static LONG RegCloseKey(HKEY key) { (void)key; return ERROR_SUCCESS; }

static VALUE *valueOf(KEY *key, const char *name)
{
    VALUE *v;
    for (v = key->value; v; v = v->next) if (same(v->name, name)) return v;
    return NULL;
}

static LONG RegSetValueEx(HKEY key, const char *name, DWORD zero, DWORD type, const BYTE *data, DWORD size)
{
    VALUE *v, **at;
    (void)zero;
    if (refused()) return ERROR_ACCESS_DENIED;
    v = valueOf(key, name);
    if (!v) {
        v = calloc(1, sizeof(*v));
        strcpy(v->name, name);
        for (at = &key->value; *at; at = &(*at)->next) ;
        *at = v;
    }
    if (size > sizeof(v->data)) abort();
    memset(v->data, 0, sizeof(v->data));
    memcpy(v->data, data, size);
    v->size = size;
    v->type = type;
    written();
    return ERROR_SUCCESS;
}

static LONG RegQueryValueEx(HKEY key, const char *name, DWORD *zero, DWORD *type, BYTE *data, DWORD *size)
{
    VALUE *v = valueOf(key, name);
    (void)zero;
    if (!v) return ERROR_FILE_NOT_FOUND;
    if (type) *type = v->type;
    if (*size < v->size) { *size = v->size; return ERROR_MORE_DATA; }
    if (data) memcpy(data, v->data, v->size);
    *size = v->size;
    return ERROR_SUCCESS;
}

static LONG RegDeleteValue(HKEY key, const char *name)
{
    VALUE *v = valueOf(key, name), **at;
    if (!v) return ERROR_FILE_NOT_FOUND;
    if (refused()) return ERROR_ACCESS_DENIED;
    for (at = &key->value; *at != v; at = &(*at)->next) ;
    *at = v->next;
    free(v);
    written();
    return ERROR_SUCCESS;
}

static LONG RegDeleteKey(HKEY parent, const char *path)
{
    char above[512];
    const char *leaf = strrchr(path, '\\');
    KEY *key, *c, **at;
    if (leaf) {
        memcpy(above, path, (size_t)(leaf - path));
        above[leaf - path] = 0;
        if (walk(parent, above, 0, &key)) return ERROR_FILE_NOT_FOUND;
        ++leaf;
    } else { key = parent; leaf = path; }
    c = childOf(key, leaf);
    if (!c) return ERROR_FILE_NOT_FOUND;
    if (c->child || refused()) return ERROR_ACCESS_DENIED;
    for (at = &key->child; *at != c; at = &(*at)->next) ;
    *at = c->next;
    freeKey(c);
    free(c);
    written();
    return ERROR_SUCCESS;
}

static LONG RegEnumKey(HKEY key, DWORD index, char *name, DWORD capacity)
{
    KEY *c = key->child;
    while (c && index--) c = c->next;
    if (!c) return ERROR_NO_MORE_ITEMS;
    if (strlen(c->name) >= capacity) return ERROR_MORE_DATA;
    strcpy(name, c->name);
    return ERROR_SUCCESS;
}

static LONG RegEnumValue(HKEY key, DWORD index, char *name, DWORD *length, DWORD *zero, DWORD *type, BYTE *data, DWORD *size)
{
    VALUE *v = key->value;
    (void)zero; (void)data; (void)size;
    while (v && index--) v = v->next;
    if (!v) return ERROR_NO_MORE_ITEMS;
    if (strlen(v->name) >= *length) return ERROR_MORE_DATA;
    strcpy(name, v->name);
    *length = (DWORD)strlen(name);
    *type = v->type;
    return ERROR_SUCCESS;
}

/* The disk: the package on A:, the drivers folder on C:. */
static DISKFILE *onDisk(const char *path)
{
    int i;
    for (i = 0; i < FILES; ++i) if (world.Disk[i].Name[0] && same(world.Disk[i].Name, path)) return &world.Disk[i];
    return NULL;
}

static void put(const char *path, const char *text)
{
    DISKFILE *file = onDisk(path);
    int i;
    for (i = 0; !file && i < FILES; ++i) if (!world.Disk[i].Name[0]) file = &world.Disk[i];
    if (!file) abort();
    strcpy(file->Name, path);
    strcpy(file->Text, text);
}

static int swapped;             /* another file comes under the name at the second look */
static int recHashDisk(const char *path, unsigned long *size, char *hash)
{
    DISKFILE *file = onDisk(path);
    unsigned h = 5381;
    const char *p;
    if (!file) return 0;
    if (swapped && strstr(path, "C:") && strstr(path, "demo.sys") && ++swapped == 3) strcpy(file->Text, "swapped");
    for (p = file->Text; *p; ++p) h = h * 33 + (unsigned char)*p;
    *size = (unsigned long)strlen(file->Text);
    sprintf(hash, "%064x", h);
    return 1;
}

static int late;
static const char *race;        /* what another installer puts there first */
static int recPlaceDisk(const char *drivers, const char *from, const char *to)
{
    char text[32];
    (void)drivers;
    if (race && strstr(to, "demo.sys")) put(to, race);
    if (late) put("C:\\DRV\\table.dat", "table");
    if (onDisk(to)) return 0;
    if (refused()) return -1;
    strcpy(text, onDisk(from)->Text);
    put(to, text);
    written();
    return 1;
}

static int recDeleteDisk(const char *path, const char *hash)
{
    DISKFILE *file = onDisk(path);
    unsigned long size;
    char now[65];
    if (!file) return 1;
    if (recHashDisk(path, &size, now) != 1) return -1;
    if (strcmp(now, hash)) return 0;
    if (refused()) return -1;
    file->Name[0] = 0;
    written();
    return 1;
}

static const char *shortName;   /* demo.sys has this one too */
static int unnamed;
static int recNamesDisk(const char *path, char *whole, char *alias)
{
    *whole = *alias = 0;
    if (unnamed || !onDisk(path)) return 0;
    strcpy(whole, strrchr(path, '\\') + 1);
    if (shortName && same(whole, "demo.sys")) strcpy(alias, shortName);
    return 1;
}

static int recFlushDisk(const char *drivers) { (void)drivers; if (refused()) return 0; written(); return 1; }

static int recCommit(void)
{
    int i;
    if (refused()) return 0;
    for (i = 0; i < 2; ++i) { freeKey(&saved.Hive[i]); copyKey(&saved.Hive[i], &world.Hive[i]); }
    memcpy(saved.Disk, world.Disk, sizeof(saved.Disk));
    written();
    return 1;
}

static const char *hostAnswer;
static int recHostMake(const char *drivers);
static const char *recHostLook(const char *drivers, int *there)
{
    HKEY key;
    (void)drivers;
    *there = RegOpenKey(NULL, HOST_KEY, &key) == ERROR_SUCCESS && valueOf(key, "Start") != NULL;
    return hostAnswer;
}
static int recHostMake(const char *drivers)
{
    HKEY key;
    DWORD one = 1;
    (void)drivers;
    return !RegCreateKey(NULL, HOST_KEY, &key) && !RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&one, 4) &&
           !RegSetValueEx(key, "Levels", 0, REG_DWORD, (BYTE *)&one, 4) && recCommit();
}
static int recStreamDisk(const char *driverFile) { (void)driverFile; return 1; }
static DWORD GetLastError(void) { return 5; }

/* The rest of HOSTCTL that the commands stand on. */
static char printed[65536];
static int capture(const char *format, ...)
{
    va_list args;
    int n;
    va_start(args, format);
    n = vsnprintf(printed, sizeof(printed), format, args);
    va_end(args);
    return n;
}
#define printf capture
typedef struct { int unused; } HcHost;
typedef void *HANDLE;
static int stricmp(const char *a, const char *b) { return !same(a, b); }
#define hcSame same
#define HC_PATH_CAP 520
#define HC_STREAM_NAME "STREAM.SYS"
static int hcJoin(char *out, const char *folder, const char *name)
{ if (strlen(folder) + strlen(name) + 2 > HC_PATH_CAP) return 0; sprintf(out, "%s\\%s", folder, name); return 1; }
static int hcSibling(char *out, const char *path, const char *name)
{ const char *s = strrchr(path, '\\'); size_t n = s ? (size_t)(s - path) + 1 : 0; memcpy(out, path, n); strcpy(out + n, name); return 1; }
static int winmmLeft;
#include "hostctl_record_under_test.h"
#undef printf

/* The sound entries: another hive, the made part recorded first (winmmKeep). */
#define ENTRIES "Software\\Drivers32"
static LONG setText(const char *path, const char *name, const char *text)
{
    HKEY key;
    LONG result = RegCreateKey(NULL, path, &key);
    return result ? result : text ? RegSetValueEx(key, name, 0, REG_SZ, (const BYTE *)text, (DWORD)strlen(text) + 1) :
           (result = RegDeleteValue(key, name)) == ERROR_FILE_NOT_FOUND ? 0 : result;
}
static const char *textOf(const char *path, const char *name)
{
    HKEY key;
    VALUE *v;
    if (RegOpenKey(NULL, path, &key)) return "";
    v = valueOf(key, name);
    return v ? (const char *)v->data : "";
}
static int winmmRegister(void)
{
    winmmLeft = 0;
    if (same(textOf(ENTRIES, "wave"), "wdmwave.dll")) return 0;
    if (setText(HOST_KEY, "WinMMAuto", "1") || !recCommit() || setText(ENTRIES, "wdmwave.prev", textOf(ENTRIES, "wave")) ||
        setText(ENTRIES, "wave", "wdmwave.dll")) return 3;
    return 0;
}
static int winmmRelease(void)
{
    char old[64];
    if (!textOf(HOST_KEY, "WinMMAuto")[0]) return 1;
    strcpy(old, textOf(ENTRIES, "wdmwave.prev"));
    if (same(textOf(ENTRIES, "wave"), "wdmwave.dll") && setText(ENTRIES, "wave", old)) return 0;
    if (setText(ENTRIES, "wdmwave.prev", NULL) || !recCommit() || setText(HOST_KEY, "WinMMAuto", NULL)) return 0;
    return recCommit();
}

/* ------------------------------------------------------------- the runs */
#define DRIVERS "C:\\DRV"
#define PACKAGE "[Version]\r\nClass=Media\r\n[Manufacturer]\r\nM=Models\r\n[Models]\r\nD=Main,PCI\\VEN_1&DEV_1\r\n" \
    "[Main]\r\nAddReg=R\r\nCopyFiles=F\r\n[R]\r\nHKR,,One,,1\r\nHKR,,Two,0x00000002,2\r\n[F]\r\ntable.dat\r\n" \
    "[DestinationDirs]\r\nDefaultDestDir=12\r\n"
#define KEY_NAME HOST_KEY "\\Drivers\\Demo"
static INFHELD held;
static INFHELDFILE heldFile;
static char idPath[1024];
static RECRESULT q;

static void installNow(const char *name)
{
    static char ids[] = "PCI\\VEN_1&DEV_1\0";
    IDLIST list = { ids, sizeof(ids) - 2, sizeof(ids) };
    memset(&q, 0, sizeof(q));
    sprintf(idPath, "%s\\Drivers\\%s\\AddReg\\", HOST_KEY, name);
    held.name = name;
    recInstall(name, "Demo device", "A:\\demo.sys", DRIVERS, &held, &list, 0, &q);
}
static int asked;       /* /foreign */
static void removeNow(const char *name) { memset(&q, 0, sizeof(q)); recRemove(name, DRIVERS, asked, &q); }
static int outcome(const char *word) { return q.Outcome && !strcmp(q.Outcome, word); }

static void restart(void)
{
    HKEY key;
    if (!RegOpenKey(NULL, "Software\\WdmKit", &key)) {
        KEY *c = childOf(key, "InstalledAway"), **at;
        if (c) { for (at = &key->child; *at != c; at = &(*at)->next) ; *at = c->next; freeKey(c); free(c); }
    }
}

/* Equal trees, whatever the order; empty keys do not count, and neither does
 * the driver host, which an install leaves and an uninstall does not remove
 * (judge looks at it). */
static int within(const KEY *a, const KEY *b)
{
    const KEY *c;
    const VALUE *v;
    for (v = a->value; v; v = v->next) {
        VALUE *w = b ? valueOf((KEY *)b, v->name) : NULL;
        if (same(v->name, "Levels") || same(v->name, "Host") || (same(a->name, "WDMHOST") && same(v->name, "Start"))) continue;
        if (!w || w->size != v->size || memcmp(w->data, v->data, v->size)) return 0;
    }
    for (c = a->child; c; c = c->next) if (!within(c, b ? childOf((KEY *)b, c->name) : NULL)) return 0;
    return 1;
}
static int equal(const WORLD *a, const WORLD *b, int hives)
{
    int i, j;
    for (i = 0; i < 2; ++i) if (hives & (1 << i)) if (!within(&a->Hive[i], &b->Hive[i]) || !within(&b->Hive[i], &a->Hive[i])) return 0;
    for (i = 0; i < FILES; ++i) {
        const DISKFILE *f = &a->Disk[i], *g = &b->Disk[i];
        for (j = 0; f->Name[0] && j < FILES; ++j) if (!strcmp(f->Name, b->Disk[j].Name) && !strcmp(f->Text, b->Disk[j].Text)) break;
        if (f->Name[0] && j == FILES) return 0;
        for (j = 0; g->Name[0] && j < FILES; ++j) if (!strcmp(g->Name, a->Disk[j].Name) && !strcmp(g->Text, a->Disk[j].Text)) break;
        if (g->Name[0] && j == FILES) return 0;
    }
    return 1;
}

static WORLD before, installed, removed;       /* the clean states of a case */

static int driverOn(void)
{
    char leaf[64];
    return recDriver("Demo", leaf, sizeof(leaf)) == REC_DRIVER_ON;
}

/* What must hold at any moment, on a disk found after a cut too. */
static void judge(void)
{
    HKEY key, whole;
    static RECORD r;
    int on = driverOn(), i;
    long cutWas = cutAt, failWas = failAt;
    cutAt = failAt = 0;
    if (on) {
        WORLD *full = &installed;
        KEY *k = &full->Hive[0];
        const char *p = KEY_NAME + 7;
        while (*p) { char part[64]; size_t n = strcspn(p, "\\"); memcpy(part, p, n); part[n] = 0; k = childOf(k, part); p += n + (p[n] == '\\'); }
        whole = k;
        check(!RegOpenKey(NULL, KEY_NAME, &key) && within(whole, key) && within(key, whole), "a driver that is on has every setting");
        check(onDisk(DRIVERS "\\demo.sys") && !strcmp(onDisk(DRIVERS "\\demo.sys")->Text, "driver one"), "a driver that is on has its file");
        check(onDisk(DRIVERS "\\table.dat") && !strcmp(onDisk(DRIVERS "\\table.dat")->Text, "table"), "a driver that is on has its data");
        check(recRead("Demo", &r) == 1, "a driver that is on has its record");
        check(!RegOpenKey(NULL, HOST_KEY, &key) && valueOf(key, "Levels"), "a driver that is on has a whole host");
    }
    if (recRead("Demo", &r) != 1) {
        for (i = 0; i < FILES; ++i)
            if (world.Disk[i].Name[0]) {
                int j;
                for (j = 0; j < FILES; ++j) if (!strcmp(before.Disk[j].Name, world.Disk[i].Name)) break;
                check(j < FILES, "a file that was placed has a record");
            }
        check(RegOpenKey(NULL, KEY_NAME, &key) || !RegOpenKey(&before.Hive[0], KEY_NAME + 7, &key), "a driver's key has a record");
    }
    for (i = 0; i < FILES; ++i)
        if (before.Disk[i].Name[0])
            check(onDisk(before.Disk[i].Name) && !strcmp(onDisk(before.Disk[i].Name)->Text, before.Disk[i].Text), "a file from before is as it was");
    check(!same(textOf(ENTRIES, "wave"), "wdmwave.dll") || textOf(HOST_KEY, "WinMMAuto")[0], "a sound entry that was taken is written down");
    cutAt = cutWas;
    failAt = failWas;
}

/* Both commands finish from here, and the end is a clean one. */
static void goOn(void)
{
    static WORLD here, savedHere;
    long cutWas = cutAt, failWas = failAt;
    int all = failAll;
    copyWorld(&here, &world);
    copyWorld(&savedHere, &saved);
    cutAt = failAt = failAll = 0;
    restart();
    if (!driverOn()) {
        installNow("Demo");
        check(outcome("done"), "Install goes on");
        restart();
        judge();
        check(equal(&world, &installed, 3), "Install ends as from the start");
    }
    copyWorld(&world, &here);
    restart();
    removeNow("Demo");
    check(outcome("done") || (outcome("refused") && !strcmp(q.Reason, "none")), "Uninstall goes on");
    restart();
    if (outcome("done")) check(equal(&world, &removed, 3) || equal(&world, &before, 3), "Uninstall leaves nothing");
    copyWorld(&world, &here);
    copyWorld(&saved, &savedHere);
    cutAt = cutWas; failAt = failWas; failAll = all;
}

static void run(const char *what, const WORLD *from, void (*command)(const char *))
{
    static WORLD now;
    long steps, n;
    volatile int mix;
    testing = what;
    copyWorld(&world, from);
    copyWorld(&saved, from);
    step = cutAt = failAt = failAll = 0;
    command("Demo");
    check(outcome("done"), "the command does its work");
    check(equal(&world, &saved, 3), "nothing is reported before it is on the disk");
    steps = step;
    for (n = 1; n <= steps; ++n)
        for (mix = 0; mix < 4; ++mix) {
            copyWorld(&world, from);
            copyWorld(&saved, from);
            step = 0;
            cutAt = n;
            if (!setjmp(cut)) { command("Demo"); check(0, "the cut comes"); }
            cutAt = 0;
            if (mix & 1) { freeKey(&world.Hive[0]); copyKey(&world.Hive[0], &saved.Hive[0]); }
            if (mix & 2) { freeKey(&world.Hive[1]); copyKey(&world.Hive[1], &saved.Hive[1]); }
            cutAt = n;
            restart();
            judge();
            goOn();
        }
    cutAt = 0;
    for (failAll = 0; failAll < 2; ++failAll)
        for (n = 1; n <= steps; ++n) {
            int all = failAll;
            copyWorld(&world, from);
            copyWorld(&saved, from);
            step = 0;
            failAt = n;
            command("Demo");
            judge();
            if (outcome("done")) check(!all || n > steps, "a failed write is not called done");
            if (outcome("undone") || outcome("refused")) check(!driverOn() || from == &installed, "undone is off");
            if (outcome("undone")) check(!onDisk(DRIVERS "\\demo.sys") || from != &before || before.Disk[2].Name[0], "undone leaves no file");
            if (outcome("unfinished")) check(!driverOn(), "unfinished is off");
            goOn();
            /* And a cut right after, with what was committed. */
            copyWorld(&now, &world);
            for (mix = 1; mix < 4; ++mix) {
                copyWorld(&world, &now);
                if (mix & 1) { freeKey(&world.Hive[0]); copyKey(&world.Hive[0], &saved.Hive[0]); }
                if (mix & 2) { freeKey(&world.Hive[1]); copyKey(&world.Hive[1], &saved.Hive[1]); }
                judge();
                goOn();
            }
            failAt = 0;
        }
    failAll = 0;
}

static void begin(void)
{
    static WORLD none;
    copyWorld(&world, &none);
    cutAt = failAt = failAll = 0;
    hostAnswer = race = shortName = NULL;
    asked = unnamed = swapped = 0;
    put("A:\\demo.sys", "driver one");
    put("A:\\table.dat", "table");
    setText(ENTRIES, "wave", "mmdrv.dll");
}

static void clean(const char *what)
{
    testing = what;
    copyWorld(&before, &world);
    installNow("Demo");
    check(outcome("done") && driverOn(), "installed");
    check(q.Sound && !strcmp(q.Sound, "connected"), "the sound is told");
    copyWorld(&installed, &world);
    removeNow("Demo");
    check(outcome("done") && q.State && !strcmp(q.State, "restart"), "uninstalled");
    installNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "restart"), "not again before the restart");
    restart();
    copyWorld(&removed, &world);
    run(what, &before, installNow);
    run(what, &installed, removeNow);
}

int main(void)
{
    static RECORD leftOver;
    static long cutNow;
    char leaf[64];
    HKEY key;
    DWORD one = 1;
    heldFile.path = "A:\\demo.inf";
    heldFile.doc.text = strcpy(malloc(sizeof(PACKAGE)), PACKAGE);
    if (infSplit(&heldFile.doc) != INF_OK) abort();
    held.inf = &heldFile;
    held.count = 1;
    held.idPath = idPath;

    begin();
    clean("no driver host yet");

    begin();
    RegCreateKey(NULL, HOST_KEY, &key);
    RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&one, 4);
    RegSetValueEx(key, "Levels", 0, REG_DWORD, (BYTE *)&one, 4);
    put(DRIVERS "\\table.dat", "table");                        /* another program's, the same content */
    clean("a host, and a file that is there");
    check(!removed.Disk[2].Name[0] || !strcmp(removed.Disk[2].Text, "table"), "the other program's file stays");

    testing = "refusals";
    begin();
    put(DRIVERS "\\demo.sys", "foreign");
    copyWorld(&before, &world);
    installNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "file") && equal(&world, &before, 3), "a foreign file refuses");
    begin();
    installNow("Demo");
    restart();
    copyWorld(&before, &world);
    installNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "installed") && equal(&world, &before, 3), "a driver that works is left");
    put("A:\\demo.sys", "driver two");
    copyWorld(&before, &world);
    installNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "version") && equal(&world, &before, 3), "another version refuses");
    hostAnswer = "usb";
    removeNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "usb") && equal(&world, &before, 3), "a start from USB refuses");
    hostAnswer = NULL;
    put(DRIVERS "\\demo.sys", "changed since");
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && strstr(q.Kept, "demo.sys"), "a changed file stays and is told");

    testing = "shared";
    begin();
    installNow("Demo");
    installNow("Other");
    check(outcome("done"), "a second driver with the same file");
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && same(textOf(ENTRIES, "wave"), "wdmwave.dll"),
          "a file and the sound that another driver uses stay");
    removeNow("Other");
    check(outcome("done") && same(textOf(ENTRIES, "wave"), "mmdrv.dll"), "the last one gives the sound back");

    testing = "a race";
    begin();
    race = "their own";
    installNow("Demo");
    check(!outcome("done") && !strcmp(onDisk(DRIVERS "\\demo.sys")->Text, "their own"), "a file put there meanwhile stays");
    begin();
    race = "driver one";                        /* the same content: used, and never ours */
    installNow("Demo");
    race = NULL;
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys"), "the same file put there meanwhile stays");
    race = NULL;

    begin();
    race = "their own";                         /* the first file; the second comes from them too */
    late = 1;
    installNow("Demo");
    race = NULL;
    check(outcome("undone") && onDisk(DRIVERS "\\table.dat"), "a file that was only planned is not deleted");
    late = 0;

    testing = "an earlier try with another file";
    begin();
    put(DRIVERS "\\old.dat", "old");
    {
        static RECORD earlier;
        earlier.Count = 1;
        strcpy(earlier.File[0].Name, "old.dat");
        earlier.File[0].Ours = 1;
        recHashDisk(DRIVERS "\\old.dat", &earlier.File[0].Size, earlier.File[0].Hash);
        recWrite("Demo", &earlier);
    }
    race = "their own";
    installNow("Demo");
    race = NULL;
    check(outcome("undone") && !onDisk(DRIVERS "\\old.dat") && recRead("Demo", &leftOver) == 0, "its file goes with the record");

    testing = "by hand";
    begin();
    setText(HOST_KEY "\\Drivers\\Demo", "ImagePath", "\\SystemRoot\\System32\\drivers\\demo.sys");
    put(DRIVERS "\\demo.sys", "driver one");
    copyWorld(&before, &world);
    removeNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "none") && equal(&world, &before, 3), "not without the question about it");
    asked = 1;
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && recDriver("Demo", leaf, sizeof(leaf)) == REC_DRIVER_NONE,
          "one installed by hand loses its key and keeps its file");
    removeNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "none"), "nothing to uninstall");

    testing = "turned off by another";
    begin();
    setText(HOST_KEY "\\Drivers\\Demo", "ImagePath", "\\SystemRoot\\System32\\drivers\\demo.sys");
    setText(HOST_KEY "\\Drivers\\Demo", "Theirs", "1");
    {
        DWORD off = 4;
        RegOpenKey(NULL, KEY_NAME, &key);
        RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&off, 4);
    }
    copyWorld(&before, &world);
    installNow("Demo");
    check(outcome("refused") && !strcmp(q.Reason, "installed") && equal(&world, &before, 3), "its key is not written to");

    testing = "a record that was left";
    begin();
    installNow("Demo");
    restart();
    removeInfKey(NULL, KEY_NAME);               /* HOSTCTL remove Demo, then somebody else's of that name */
    setText(KEY_NAME, "ImagePath", "\\SystemRoot\\System32\\drivers\\demo.sys");
    copyWorld(&before, &world);
    removeNow("Demo");
    check(outcome("refused") && equal(&world, &before, 3), "asked about ours, theirs is left alone");
    asked = 1;
    step = 0;
    for (cutNow = 1; ; ++cutNow) {              /* stopped at every write, then once more */
        copyWorld(&world, &before);
        copyWorld(&saved, &before);
        step = 0;
        cutAt = cutNow;
        if (!setjmp(cut)) { removeNow("Demo"); cutAt = 0; break; }
        cutAt = 0;
        restart();
        removeNow("Demo");
        check(onDisk(DRIVERS "\\demo.sys") && onDisk(DRIVERS "\\table.dat"), "the files of the new one stay after a cut");
    }
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && onDisk(DRIVERS "\\table.dat"), "the files of the new one stay");
    check(recRead("Demo", &leftOver) == 0, "the old record is gone too");

    testing = "a record that was left, and theirs is off";
    {
        static const char *const with[] = { "ImagePath", "HardwareIds", NULL };     /* NULL: settings in a key below */
        DWORD off = 4;
        int i;
        for (i = 0; i < 3; ++i) {
            begin();
            installNow("Demo");
            restart();
            removeInfKey(NULL, KEY_NAME);
            if (with[i]) setText(KEY_NAME, with[i], "\\SystemRoot\\System32\\drivers\\demo.sys");
            else setText(KEY_NAME "\\Theirs", "One", "1");
            RegOpenKey(NULL, KEY_NAME, &key);
            RegSetValueEx(key, "Start", 0, REG_DWORD, (BYTE *)&off, 4);
            copyWorld(&before, &world);
            removeNow("Demo");
            check(outcome("refused") && !strcmp(q.Reason, "none") && equal(&world, &before, 3), "not without the question about theirs");
            installNow("Demo");
            check(outcome("refused") && !strcmp(q.Reason, "installed") && equal(&world, &before, 3), "and not written to");
            asked = 1;
            removeNow("Demo");
            check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && recRead("Demo", &leftOver) == 0 &&
                  recDriver("Demo", leaf, sizeof(leaf)) == REC_DRIVER_NONE, "after it the key goes and the files stay");
        }
        /* Ours, cut before its mark, and the host has looked at it since. */
        for (i = 0; i < 2; ++i) {
            begin();
            installNow("Demo");
            restart();
            removeInfKey(NULL, KEY_NAME);
            RegCreateKey(NULL, KEY_NAME, &key);
            RegSetValueEx(key, "HostStatus", 0, REG_DWORD, (BYTE *)&off, 4);
            RegSetValueEx(key, "HostDevices", 0, REG_DWORD, (BYTE *)&off, 4);
            if (i) installNow("Demo");
            else removeNow("Demo");
            check(outcome("done") && (i ? driverOn() : !onDisk(DRIVERS "\\demo.sys")), "an install cut before its mark is still ours");
        }
    }

    testing = "asked about the other one";
    begin();
    installNow("Demo");
    restart();
    copyWorld(&before, &world);
    asked = 1;
    removeNow("Demo");
    check(outcome("refused") && equal(&world, &before, 3), "asked about theirs, ours is left alone");
    removeInfKey(NULL, KEY_NAME);
    copyWorld(&before, &world);
    removeNow("Demo");
    check(outcome("refused") && equal(&world, &before, 3), "asked about theirs, which is gone, the record's files stay");
    asked = 0;
    removeNow("Demo");
    check(outcome("done") && !onDisk(DRIVERS "\\demo.sys"), "a record alone is cleaned up");

    testing = "a short name";
    begin();
    installNow("Demo");
    restart();
    shortName = "DEMO~1.SYS";
    setText(REC_SERVICES "\\Theirs", "ImagePath", "System32\\drivers\\DEMO~1.SYS");
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && strstr(q.Kept, "demo.sys"), "a service that has the short name keeps the file");

    begin();
    installNow("Demo");
    restart();
    unnamed = 1;
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && strstr(q.Kept, "demo.sys"), "a file whose names cannot be read stays");

    begin();
    installNow("Demo");
    restart();
    swapped = 1;
    removeNow("Demo");
    check(outcome("done") && onDisk(DRIVERS "\\demo.sys") && strstr(q.Kept, "demo.sys"), "a file that was changed meanwhile stays");

    testing = "a second try";
    begin();
    installNow("Demo");
    restart();
    memset(&leftOver, 0, sizeof(leftOver));
    recSetAway("Demo", &leftOver);
    recTurn("Demo", 4);
    removeNow("Demo");
    check(outcome("done") && q.State && !strcmp(q.State, "restart"), "a driver that still runs asks for the restart");

    /* A file of the record that was changed since, and a package that brings
     * the new content: a run that fails before it gets there takes nothing. */
    {
        static WORLD changed;
        long n;
        testing = "a changed file and a failing second try";
        begin();
        installNow("Demo");
        restart();
        recTurn("Demo", 4);
        put(DRIVERS "\\demo.sys", "driver two");
        put("A:\\demo.sys", "driver two");
        copyWorld(&changed, &world);
        for (n = 1; n <= 200; ++n) {
            DISKFILE *file;
            copyWorld(&world, &changed);
            step = cutAt = failAll = 0;
            failAt = n;
            installNow("Demo");
            failAt = 0;
            file = onDisk(DRIVERS "\\demo.sys");
            check(file && !strcmp(file->Text, "driver two"), "the changed file stays");
        }
    }

    printf("hostctl_record_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
