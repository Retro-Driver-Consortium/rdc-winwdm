/* hostctl_template_test.c - HOSTCTL's writing of the no-clobber markers and
 * the host's use of them (design record 0188, sections 3.2 to 3.4): the
 * registry adapter, installHeld and removeDriver of hostctl.c, extracted by
 * hostctl_template_test.py, over a fake registry whose ANSI functions show a
 * stored name in another form, as Windows does for a character it cannot
 * map. A replay is played in steps with the host's own decision,
 * WhAddRegKeep, so that it can be stopped between any two; copyTree itself is
 * read by hpnp_addreg_test.py. Each check has a name, which the altered
 * copies are held to.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hostctl_inf.h"
static int infNames(const char *name);      /* for the altered copies of the rule */
static int inStack(const char *driver);
#include "hostctl_consumer.h"
#include "../host/hpure.h"

static int checks, failures;

static void check(int ok, const char *name, int line)
{
    ++checks;
    if (ok) return;
    ++failures;
    printf("FAIL %s (line %d)\n", name, line);
}
#define CHECK(ok, name) check((ok) != 0, name, __LINE__)

/* ---------------------------------------------------- the fake registry */
typedef unsigned int DWORD;
typedef unsigned char BYTE;
typedef int LONG;
typedef struct KEY KEY, *HKEY;
typedef struct VALUE { char name[256], seen[256]; char data[5000]; unsigned size, type; struct VALUE *next; } VALUE;
struct KEY { char name[256], seen[256]; KEY *parent, *child, *next; VALUE *value; int handles; };

#define ERROR_SUCCESS 0
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_MORE_DATA 234
#define ERROR_NO_MORE_ITEMS 259
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define MAX_PATH 260

static KEY machine;
#define HKEY_LOCAL_MACHINE (&machine)
#define HOST_KEY "WDMHOST"

enum { OP_CREATE = 1, OP_SET, OP_DROP, OP_DROPKEY, OP_ENUM };
static int failOp;                          /* the kind that fails, 0 none */
static const char *failKey, *failName;      /* part of its key's path; its name, NULL any */
static int openHandles;
static void (*afterWrite)(int op, const char *path, const char *name);

static void pathOf(KEY *key, char *out)
{
    if (!key || key == &machine) { *out = 0; return; }
    pathOf(key->parent, out);
    if (*out) strcat(out, "\\");
    strcat(out, key->name);
}

static int refused(int op, KEY *key, const char *name)
{
    char path[2048];
    if (op != failOp) return 0;
    pathOf(key, path);
    return strstr(path, failKey) != NULL && (!failName || !strcmp(failName, name));
}

static void wrote(int op, KEY *key, const char *name)
{
    static int inside;
    char path[2048];
    if (!afterWrite || inside) return;
    inside = 1;
    pathOf(key, path);
    afterWrite(op, path, name);
    inside = 0;
}

/* The registry's own comparison, apart from the code under test. It folds
 * more than ASCII, as NT does: here the letters of a Western code page, and
 * 0xFD, the dotless i of the Turkish one, with I. */
static int regFold(int c)
{
    if (c == 0xfd) return 'I';
    return (c >= 'a' && c <= 'z') || (c >= 0xe0 && c <= 0xfe && c != 0xf7) ? c - 0x20 : c;
}

static int regSame(const char *a, const char *b)
{
    for (; regFold((unsigned char)*a) == regFold((unsigned char)*b); ++a, ++b) if (!*a) return 1;
    return 0;
}

static KEY *childOf(KEY *key, const char *name)
{
    KEY *c;
    for (c = key->child; c; c = c->next) if (regSame(c->name, name)) return c;
    return NULL;
}

static KEY *addKey(KEY *parent, const char *name, const char *seen)
{
    KEY *key = calloc(1, sizeof(*key)), **at;
    strcpy(key->name, name);
    strcpy(key->seen, seen);
    key->parent = parent;
    for (at = &parent->child; *at; at = &(*at)->next) ;
    *at = key;
    return key;
}

static LONG walk(KEY *key, const char *path, int create, HKEY *out)
{
    KEY *start = key;
    if (*path == '\\') return ERROR_ACCESS_DENIED;
    while (*path) {
        char part[256];
        size_t n = strcspn(path, "\\");
        KEY *c;
        memcpy(part, path, n);
        part[n] = 0;
        path += n + (path[n] == '\\');
        c = childOf(key, part);
        if (!c) {
            if (!create) return ERROR_FILE_NOT_FOUND;
            if (refused(OP_CREATE, key, part)) return ERROR_ACCESS_DENIED;
            c = addKey(key, part, part);
            wrote(OP_CREATE, key, part);
        }
        key = c;
    }
    if (create && refused(OP_CREATE, key->parent ? key->parent : start, key->name)) return ERROR_ACCESS_DENIED;
    ++key->handles;
    ++openHandles;
    *out = key;
    return ERROR_SUCCESS;
}

/* A path as the import hands it to the registry; the fixture itself splits
 * it at every 5Ch, as no ANSI code page here has two-byte characters. */
static const char *wantedPath;
static int sawPath;
static LONG RegCreateKey(HKEY key, const char *path, HKEY *out)
{
    if (wantedPath && !strcmp(path, wantedPath)) sawPath = 1;
    return walk(key, path, 1, out);
}
static LONG RegOpenKey(HKEY key, const char *path, HKEY *out) { return walk(key, path, 0, out); }
static LONG RegCloseKey(HKEY key) { --key->handles; --openHandles; return ERROR_SUCCESS; }

static VALUE *valueOf(KEY *key, const char *name)
{
    VALUE *v;
    for (v = key->value; v; v = v->next) if (regSame(v->name, name)) return v;
    return NULL;
}

static VALUE *addValue(KEY *key, const char *name, const char *seen)
{
    VALUE *v = calloc(1, sizeof(*v)), **at;
    strcpy(v->name, name);
    strcpy(v->seen, seen);
    for (at = &key->value; *at; at = &(*at)->next) ;
    *at = v;
    return v;
}

static LONG RegSetValueEx(HKEY key, const char *name, DWORD zero, DWORD type, const BYTE *data, DWORD size)
{
    VALUE *v;
    (void)zero;
    if (refused(OP_SET, key, name)) return ERROR_ACCESS_DENIED;
    v = valueOf(key, name);
    if (!v) v = addValue(key, name, name);
    v->size = size > sizeof(v->data) ? sizeof(v->data) : size;
    memcpy(v->data, data, v->size);
    v->type = type;
    wrote(OP_SET, key, name);
    return ERROR_SUCCESS;
}

static LONG RegQueryValueEx(HKEY key, const char *name, DWORD *zero, DWORD *type, BYTE *data, DWORD *size)
{
    VALUE *v = valueOf(key, name);
    (void)zero;
    if (!v) return ERROR_FILE_NOT_FOUND;
    *type = v->type ? v->type : REG_SZ;
    if (data && *size >= v->size) memcpy(data, v->data, v->size);
    *size = v->size;
    return ERROR_SUCCESS;
}

static LONG RegDeleteValue(HKEY key, const char *name)
{
    VALUE *v, **at;
    if (refused(OP_DROP, key, name)) return ERROR_ACCESS_DENIED;
    v = valueOf(key, name);
    if (!v) return ERROR_FILE_NOT_FOUND;
    for (at = &key->value; *at != v; at = &(*at)->next) ;
    *at = v->next;
    free(v);
    wrote(OP_DROP, key, name);
    return ERROR_SUCCESS;
}

/* As NT: a key with subkeys stays, one with values goes with them. */
static LONG RegDeleteKey(HKEY parent, const char *path)
{
    KEY *key, **at;
    HKEY found;
    LONG result = walk(parent, path, 0, &found);
    if (result) return result;
    RegCloseKey(found);
    key = found;
    if (key->child || key->handles || refused(OP_DROPKEY, key->parent, key->name)) return ERROR_ACCESS_DENIED;
    for (at = &key->parent->child; *at != key; at = &(*at)->next) ;
    *at = key->next;
    while (key->value) { VALUE *v = key->value; key->value = v->next; free(v); }
    wrote(OP_DROPKEY, key->parent, key->name);
    free(key);
    return ERROR_SUCCESS;
}

static LONG RegEnumKey(HKEY key, DWORD index, char *name, DWORD capacity)
{
    KEY *c = key->child;
    if (refused(OP_ENUM, key, "")) return ERROR_ACCESS_DENIED;
    while (c && index--) c = c->next;
    if (!c) return ERROR_NO_MORE_ITEMS;
    if (strlen(c->seen) >= capacity) return ERROR_MORE_DATA;
    strcpy(name, c->seen);
    return ERROR_SUCCESS;
}

static LONG RegEnumValue(HKEY key, DWORD index, char *name, DWORD *length, DWORD *zero, DWORD *type,
                         BYTE *data, DWORD *size)
{
    VALUE *v = key->value;
    (void)zero;
    (void)data;
    (void)size;
    if (refused(OP_ENUM, key, "")) return ERROR_ACCESS_DENIED;
    while (v && index--) v = v->next;
    if (!v) return ERROR_NO_MORE_ITEMS;
    *type = REG_SZ;
    if (strlen(v->seen) >= *length) return ERROR_MORE_DATA;
    strcpy(name, v->seen);
    *length = (DWORD)strlen(name);
    return ERROR_SUCCESS;
}

/* -------------------------------------- the rest of Windows and of HOSTCTL */
typedef void *HANDLE;
typedef struct { int unused; } HcHost;
#define FALSE 0
#define WAIT_OBJECT_0 0u
#define WAIT_ABANDONED 128u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xffffffffu
enum { HC_HOST_FAILED, HC_HOST_CREATED, HC_HOST_PRESENT };
typedef struct { const char *inf; const char *drivers; int failed; } DATAPLACE;

static HcHost hostOps;
static char printed[16384];
static int mutexHeld, mutexOther, mutexFails, mutexAbandoned, mutexHandles, hostInstalls, fileCopies, dataFiles, waited;

static int capture(const char *format, ...)
{
    va_list args;
    size_t n = strlen(printed);
    int result;
    va_start(args, format);
    result = vsnprintf(printed + n, sizeof(printed) - n, format, args);
    va_end(args);
    return result;
}

static DWORD GetLastError(void) { return 5; }
static HANDLE CreateMutex(void *security, int owned, const char *name)
{
    CHECK(!security && !owned && !strcmp(name, "RdcWdmHostTemplates"), "the mutex's name");
    if (mutexFails) return NULL;
    ++mutexHandles;
    return &mutexHeld;
}
static DWORD WaitForSingleObject(HANDLE mutex, DWORD milliseconds)
{
    CHECK(mutex == &mutexHeld && milliseconds == 30000, "the mutex's wait");
    ++waited;
    if (mutexHeld || mutexOther) return WAIT_TIMEOUT;
    mutexHeld = 1;
    return mutexAbandoned ? WAIT_ABANDONED : WAIT_OBJECT_0;
}
static void ReleaseMutex(HANDLE mutex) { CHECK(mutex == &mutexHeld && mutexHeld, "the mutex's release"); mutexHeld = 0; }
static void CloseHandle(HANDLE mutex) { CHECK(mutex == &mutexHeld, "the mutex's handle"); --mutexHandles; }
static DWORD GetModuleFileName(void *module, char *out, DWORD size)
{ (void)module; (void)size; strcpy(out, "A:\\HOST\\HOSTCTL.EXE"); return 19; }
static DWORD GetSystemDirectory(char *out, DWORD size) { (void)size; strcpy(out, "C:\\SYSTEM32"); return 11; }
static DWORD GetFullPathName(const char *name, DWORD size, char *out, char **base)
{ (void)size; sprintf(out, "A:\\%s", name); *base = out + 3; return (DWORD)strlen(out); }
#define ERROR_FILENAME_EXCED_RANGE 206u
static void SetLastError(DWORD error) { (void)error; }
static int driversFolder(char *folder) { strcpy(folder, "C:\\SYSTEM32\\drivers"); return 1; }
static int replaceDriver(const char *drivers, const char *from, const char *to)
{ (void)drivers; (void)from; (void)to; CHECK(mutexHeld, "a file copied without the mutex"); ++fileCopies; return 1; }
/* hostctl_early.h's, tested by hostearly_win_test: the last step, the mutex still held. */
static void earlyAutomatic(void) { CHECK(mutexHeld, "the early start without the mutex"); }
static int HcHostInstall(const HcHost *ops, const char *drivers, const char *source)
{ (void)ops; (void)drivers; (void)source; ++hostInstalls; return HC_HOST_PRESENT; }
static int applySetupLevels(const char *drivers) { (void)drivers; return 1; }
static void applySetupAudio(void) {}                  /* setup_storage_test's */
static void placeStreamLibrary(const char *file) { (void)file; }
static void placeDataFile(const char *dest, const char *source, int result, int dirid, int subdir, void *context)
{ (void)dest; (void)source; (void)result; (void)dirid; (void)subdir; (void)context; ++dataFiles; }
static int fail(const char *what) { printf("%s failed\n", what); return 1; }
static int stricmp(const char *a, const char *b) { return !infSameName(a, b); }

/* The summary lines go to a stream; the rest is kept in printed. */
static FILE *summary;
static const char *lastSummary(void)
{
    static char text[1024];
    size_t n;
    rewind(summary);
    n = fread(text, 1, sizeof(text) - 1, summary);
    text[n] = 0;
    rewind(summary);
    return text;
}

#undef stdout
#define stdout summary
#define printf capture
#define HC_INSTALL_NO_SOUND 3
#include "hostctl_install_under_test.h"
/* The [Drivers32] side is hostctl_test.c's. */
static int registered, released, registerResult;
static int winmmRegister(void) { ++registered; return registerResult; }
static int winmmRelease(void) { ++released; return 1; }
#undef printf
#undef stdout

/* ------------------------------------------------------------ the INFs */
#define DRIVERS HOST_KEY "\\Drivers\\"
#define ONE "PCI\\VEN_1&DEV_1"
#define ID1 DRIVERS "Demo\\AddReg\\PCI#VEN_1&DEV_1"

/* An INF of one install section: its models line's IDs, the AddReg list of
 * the section, that of its .HW section, and the sections themselves. */
#define INF_TEXT(ids, driver, hardware, sections) \
    "[Version]\r\nClass=System\r\n[Manufacturer]\r\nM=Models\r\n[Models]\r\nD=Main," ids "\r\n" \
    "[Main]\r\nAddReg=" driver "\r\n[Main.HW]\r\nAddReg=" hardware "\r\n" sections
#define SIMPLE(lines) INF_TEXT(ONE, "R", "", "[R]\r\n" lines)
#define PLAIN(name, data) "HKR,," name ",," data "\r\n"
#define KEEP(name, data) "HKR,," name ",0x00000002," data "\r\n"

static INFHELD held;
static INFHELDFILE heldFiles[2];
static char heldPath[1024];
static char *argvInstall[] = { "HOSTCTL", "install", "Demo", "demo.sys", NULL };
static char *driverName = "Demo";

static void hold(const char *first, const char *second)
{
    const char *text[2];
    int i;
    text[0] = first;
    text[1] = second;
    for (i = 0; i < held.count; ++i) infFree(&held.inf[i].doc);
    memset(heldFiles, 0, sizeof(heldFiles));
    held.inf = heldFiles;
    held.count = second ? 2 : 1;
    held.name = driverName;
    held.idPath = heldPath;
    memset(heldPath, 0, sizeof(heldPath));
    sprintf(heldPath, "%s%s\\AddReg\\", DRIVERS, driverName);
    for (i = 0; i < held.count; ++i) {
        heldFiles[i].path = i ? "two.inf" : "one.inf";
        heldFiles[i].doc.text = strcpy(malloc(strlen(text[i]) + 1), text[i]);
        if (infSplit(&heldFiles[i].doc) != INF_OK) abort();
    }
}

static int installNow(void)
{
    static char ids[] = "X\0";
    IDLIST list = { ids, 2, 3 };
    argvInstall[2] = driverName;
    return installHeld(argvInstall, &held, &list, 0);
}

static int install(const char *first, const char *second)
{
    int result;
    hold(first, second);
    result = installNow();
    CHECK(!openHandles && !mutexHeld && !mutexHandles, "handles and mutex released");
    return result;
}

static void freeKeys(KEY *key)
{
    while (key->child) {
        KEY *c = key->child;
        key->child = c->next;
        freeKeys(c);
        free(c);
    }
    while (key->value) { VALUE *v = key->value; key->value = v->next; free(v); }
}

static void fresh(void)
{
    freeKeys(&machine);
    failOp = 0;
    afterWrite = NULL;
    printed[0] = 0;
    driverName = "Demo";
    hostInstalls = fileCopies = dataFiles = waited = 0;
}

static KEY *keyAt(const char *path)
{
    HKEY key;
    if (walk(&machine, path, 0, &key)) return NULL;
    RegCloseKey(key);
    return key;
}

static const char *dataAt(const char *path, const char *name)
{
    KEY *key = keyAt(path);
    VALUE *v = key ? valueOf(key, name) : NULL;
    return v ? v->data : "(none)";
}

/* A key made if need be, for an entry the registry shows in another form. */
static KEY *madeKey(const char *path)
{
    HKEY key;
    if (walk(&machine, path, 1, &key)) abort();
    RegCloseKey(key);
    return key;
}

static int has(const char *path, const char *name)
{
    KEY *key = keyAt(path);
    return key && valueOf(key, name);
}

static int is(const char *path, const char *name, const char *data) { return !strcmp(dataAt(path, name), data); }

static void put(const char *path, const char *name, const char *data)
{
    HKEY key;
    void (*hook)(int, const char *, const char *) = afterWrite;
    int op = failOp;
    afterWrite = NULL;
    failOp = 0;
    if (walk(&machine, path, 1, &key)) abort();
    RegSetValueEx(key, name, 0, REG_SZ, (const BYTE *)data, (DWORD)strlen(data) + 1);
    RegCloseKey(key);
    afterWrite = hook;
    failOp = op;
}

static void drop(const char *path, const char *name)
{
    KEY *key = keyAt(path);
    if (key) RegDeleteValue(key, name);
}

static void dump(KEY *key, char *out)
{
    char path[2048];
    KEY *c;
    VALUE *v;
    pathOf(key, path);
    sprintf(out + strlen(out), "[%s]\n", path);
    for (v = key->value; v; v = v->next)
        sprintf(out + strlen(out), "%s=%02x %.40s\n", v->name, v->size ? (unsigned char)v->data[0] : 0,
                v->size > 4 ? v->data : "");
    for (c = key->child; c; c = c->next) dump(c, out);
}

static void picture(char *out)
{
    KEY *key = keyAt(HOST_KEY "\\Drivers");
    *out = 0;
    if (key) dump(key, out);
}

static int bytesAt(const char *name, unsigned type, const void *data, unsigned size)
{
    KEY *key = keyAt(ID1 "\\Hardware");
    VALUE *v = key ? valueOf(key, name) : NULL;
    return v && v->type == type && v->size == size && !memcmp(v->data, data, size);
}

/* The data of a line whole, and every AddReg line of a section. */
static void longData(void)
{
    static char text[40000], want[6000];
    char *p;
    int i;
    CHECK(!install(INF_TEXT(ONE, "R", "H",
        "AddReg=\r\nAddReg=K,L\r\n[R]\r\n" PLAIN("Mode", "1") "[H]\r\n"
        "HKR,,Table,1,11,00,3F,3F,10,27,00,00,\\ ; the first piece\r\n   88,13,00,00,\\\r\nC4,09\r\n"
        "HKR,,Four,0x00010001,78,56,34,12\r\nHKR,,One,0x00010001,0x14\r\n"
        "HKR,,List,0x00010000,first,\"b,c\",,third,fourth,\r\nHKR,,None,1\r\n"
        "[K]\r\nHKR,,FromK,,k\r\nHKR,,Folder,,\"C:\\\"\r\n[L]\r\n" KEEP("FromL", "l") "HKR,,One,0x00010001,0x15\r\n"), NULL), "install succeeds");
    CHECK(bytesAt("Table", REG_BINARY, "\x11\0\x3f\x3f\x10\x27\0\0\x88\x13\0\0\xc4\x09", 14), "binary data whole");
    CHECK(bytesAt("Four", REG_DWORD, "\x78\x56\x34\x12", 4), "a number in four bytes");
    CHECK(bytesAt("List", REG_MULTI_SZ, "first\0b,c\0third\0fourth\0", 24), "a list of strings whole");
    CHECK(bytesAt("None", REG_BINARY, "", 0), "binary data of no byte");
    CHECK(is(ID1 "\\Hardware", "FromK", "k") && is(ID1 "\\Hardware", "FromL", "l"), "every AddReg line is read");
    CHECK(has(ID1 "\\Hardware.NoClobber", "FromL"), "a later AddReg line's marker");
    CHECK(is(ID1 "\\Hardware", "Folder", "C:\\"), "a backslash within quotes joins nothing");
    CHECK(bytesAt("One", REG_DWORD, "\x15\0\0\0", 4), "the last of the AddReg lines decides");

    fresh();
    CHECK(!install(INF_TEXT(ONE, "R", "%Lists%", "[R]\r\n" PLAIN("Mode", "1") "[K]\r\nHKR,,FromK,,k\r\n[L]\r\nHKR,,FromL,,l\r\n"
        "[Strings]\r\nLists=\"K , L\"\r\n"), NULL), "install succeeds");
    CHECK(is(ID1 "\\Hardware", "FromK", "k") && is(ID1 "\\Hardware", "FromL", "l"), "a string that names two lists");
    fresh();
#define LONG_LIST "A_list_that_has_a_long_name_of_its_own_so_that_a_few_of_them_fill_a_line"
    CHECK(!install(INF_TEXT(ONE, "R", "%Lists%", "[R]\r\n" PLAIN("Mode", "1") "[L]\r\nHKR,,FromL,,l\r\n"
        "[Strings]\r\nLists=\"" LONG_LIST "," LONG_LIST "," LONG_LIST "," LONG_LIST ",L\"\r\n"), NULL), "install succeeds");
    CHECK(is(ID1 "\\Hardware", "FromL", "l"), "a long string that names lists");

    p = text + sprintf(text, INF_TEXT(ONE, "R", "H", "[R]\r\n[H]\r\nHKR,,Table,1"));
    for (i = 0; i < 4097; ++i) { p += sprintf(p, ",%02X", i & 255); want[i] = (char)i; }
    fresh();
    CHECK(!install(text, NULL), "install succeeds");
    CHECK(bytesAt("Table", REG_BINARY, want, 4096), "4096 bytes and no more");
    CHECK(strstr(printed, "value \"Table\" is longer than 4096 bytes; the rest was not stored"), "cut data is told of");
    p = text + sprintf(text, INF_TEXT(ONE, "R", "H", "[R]\r\n[H]\r\nHKR,,List,0x00010000"));
    for (i = 0; i < 100; ++i) { p += sprintf(p, ",%050d", i); sprintf(want + 51 * i, "%050d", i); }
    want[51 * 80] = 0;
    fresh();
    CHECK(!install(text, NULL), "install succeeds");
    CHECK(bytesAt("List", REG_MULTI_SZ, want, 51 * 80 + 1), "a list ends with a whole string");
    sprintf(p, "\r\nHKR,,List,0x00010008,short\r\n");
    fresh();
    CHECK(!install(text, NULL), "install succeeds");
    CHECK(bytesAt("List", REG_MULTI_SZ, want, 51 * 80 + 1), "nothing is added to a list that was cut");
    fresh();
}

/* The flags of Windows 2000's setup beside the types: on lines of one list,
 * of two lists of one AddReg line, and of two AddReg lines. */
static void lineFlags(void)
{
    static const char *const joints[] = { "", "[I]\r\n", "[J]\r\n" };
    char text[2048], many[8192], *p;
    int i;
#define FLAGGED(first, second) \
    sprintf(text, INF_TEXT(ONE, "R", "%s", "%s[R]\r\n[H]\r\n%s%s%s"), i == 1 ? "H,I" : "H", i == 2 ? "AddReg=J\r\n" : "", first, joints[i], second); \
    fresh(); \
    CHECK(!install(text, NULL), "install succeeds")
    for (i = 0; i < 3; ++i) {
        FLAGGED("HKR,,F,0x10000,one,two\r\n", "HKR,,F,0x10008,TWO,three\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "one\0two\0three\0", 15) && !keyAt(ID1 "\\Hardware.NoClobber"), "an appended list is joined");
        FLAGGED("HKR,,F,0x10008,one\r\n", "HKR,,F,0x10008,two\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "one\0two\0", 9), "an appended list is joined");
        FLAGGED("HKR,,F,0x10000,one\r\n", "HKR,,F,0x1000A,two\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "one\0", 5), "a no-clobber list adds nothing");
        FLAGGED("HKR,,F,0x10000,one\r\nHKR,,F,0x1000A,two\r\n", "HKR,,F,0x10008,three\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "one\0three\0", 11), "a no-clobber list adds nothing");
        FLAGGED("HKR,,F,0x10002,one\r\n", "HKR,,F,0x10008,two\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "one\0two\0", 9) && has(ID1 "\\Hardware.NoClobber", "F"), "a marked list stays marked");
        FLAGGED("HKR,,F,0x10000,one\r\n", "HKR,,F,0x10000,two\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "two\0", 5), "a list without the flag replaces");
        FLAGGED("HKR,,F,,one\r\n", "HKR,,F,0x10008,two\r\n");
        CHECK(bytesAt("F", REG_MULTI_SZ, "two\0", 5), "a list is not joined to a string");
        FLAGGED("HKR,Sub,,,default\r\n", "HKR,Sub,,0x10\r\nHKR,New,,0x10\r\n");
        CHECK(is(ID1 "\\Hardware\\Sub", "", "default") && !has(ID1 "\\Hardware\\New", ""), "a line for the key alone gives no value");
        CHECK(keyAt(ID1 "\\Hardware\\New"), "a line for the key alone makes the key");
        FLAGGED("HKR,,Old,,1\r\n", "HKR,,Old,0x20,2\r\nHKR,,New,0x20,2\r\n");
        CHECK(is(ID1 "\\Hardware", "Old", "2") && !has(ID1 "\\Hardware", "New"), "overwriting makes no value");
    }
    /* An interface's lines by the same rule, without a marker. */
    fresh();
    CHECK(!install(INF_TEXT(ONE, "R", "", "[R]\r\n[Main.Interfaces]\r\nAddInterface={i},Wave,S\r\n[S]\r\nAddReg=T\r\nAddReg=U\r\n"
        "[T]\r\n" PLAIN("Mode", "1") "[U]\r\n" KEEP("Mode", "2") KEEP("Own", "3")), NULL), "install succeeds");
    CHECK(is(ID1 "\\Interfaces\\Wave", "Mode", "1") && is(ID1 "\\Interfaces\\Wave", "Own", "3"), "an interface's lines by the same rule");
    p = many + sprintf(many, INF_TEXT(ONE, "R", "X", "[R]\r\n[Main.HW]\r\n"));
    p = strstr(many, "AddReg=X");
    p += sprintf(p, "AddReg=S0");
    for (i = 1; i < 65; ++i) p += sprintf(p, ",S%d", i);
    p += sprintf(p, "\r\n[R]\r\n");
    for (i = 0; i < 65; ++i) p += sprintf(p, "[S%d]\r\nHKR,,V%d,,1\r\n", i, i);
    fresh();
    printed[0] = 0;
    CHECK(!install(many, NULL), "install succeeds");
    CHECK(has(ID1 "\\Hardware", "V63") && !has(ID1 "\\Hardware", "V64") &&
          strstr(printed, "names more than 64 sections; the rest were not read"), "lists left out are told of");
    fresh();
}

/* ------------------------------------------------------ a replay by steps */
#define NODE HOST_KEY "\\Devices\\Pci.0.5.0"
#define NODEHW NODE "\\Device Parameters"
enum { MISSING = (int)0xC0000034, THERE = 0 };

typedef struct { char target[1024], name[256], data[64]; unsigned size; int marker, present, live; } STEP;

/* Reads a template value and its marker, as copyTree does first. treeFound
 * is what the opening of the marker key had found; sub is empty or starts
 * with a backslash. */
static void stepRead(STEP *s, const char *id, int hardware, const char *sub, const char *name, int treeFound)
{
    char path[1024];
    VALUE *v;
    KEY *key;
    memset(s, 0, sizeof(*s));
    sprintf(path, "%.400s\\%s%.400s", id, hardware ? "Hardware" : "Driver", sub);
    key = keyAt(path);
    v = key ? valueOf(key, name) : NULL;
    if (!v) return;
    s->live = 1;
    sprintf(s->target, "%s%.400s", hardware ? NODEHW : NODE, sub);
    strcpy(s->name, name);
    memcpy(s->data, v->data, sizeof(s->data));
    s->size = v->size;
    sprintf(path, "%.400s\\%s.NoClobber%.400s", id, hardware ? "Hardware" : "Driver", sub);
    s->marker = treeFound && has(path, name) ? THERE : MISSING;
}

static void stepTarget(STEP *s) { s->present = has(s->target, s->name) ? THERE : MISSING; }

static void stepWrite(STEP *s)
{
    if (s->live && !WhAddRegKeep(s->marker, s->present)) put(s->target, s->name, s->data);
}

static void replayKey(const char *id, int hardware, const char *sub)
{
    char path[1024];
    VALUE *v;
    KEY *key, *c;
    sprintf(path, "%.400s\\%s%.400s", id, hardware ? "Hardware" : "Driver", sub);
    if (!(key = keyAt(path))) return;
    for (v = key->value; v; v = v->next) {
        STEP s;
        stepRead(&s, id, hardware, sub, v->name, 1);
        stepTarget(&s);
        stepWrite(&s);
    }
    for (c = key->child; c; c = c->next) {
        char below[512];
        sprintf(below, "%.200s\\%.255s", sub, c->name);
        replayKey(id, hardware, below);
    }
}

/* A whole replay of one template, Driver then Hardware. */
static void replay(const char *id)
{
    replayKey(id, 0, "");
    replayKey(id, 1, "");
}

/* -------------------------------------------------- what the import writes */
static int order, lastMarker, firstValue, lastValue, firstUnmark;

static void ordering(int op, const char *path, const char *name)
{
    int marker = strstr(path, ".NoClobber") != NULL;
    (void)name;
    if (!strstr(path, "\\AddReg\\")) return;
    ++order;
    if (marker && op == OP_SET) lastMarker = order;
    if (marker && (op == OP_DROP || op == OP_DROPKEY) && !firstUnmark) firstUnmark = order;
    if (!marker && (op == OP_SET || op == OP_DROP)) {
        if (!firstValue) firstValue = order;
        lastValue = order;
    }
}

static void effectiveLines(void)
{
    fresh();
    CHECK(install(INF_TEXT(ONE, "R", "H",
                  "[R]\r\n" PLAIN("Plain", "p") KEEP("Mode", "1") "HKR,,Count,0x00010003,7\r\nHKR,Sub\\Deep,Low,2,x\r\nHKR,,,2,default\r\n"
                  "[H]\r\n" KEEP("Tuning", "t")), NULL) == 0, "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && has(ID1 "\\Driver.NoClobber", "Count") &&
          has(ID1 "\\Driver.NoClobber\\Sub\\Deep", "Low") && has(ID1 "\\Driver.NoClobber", "") &&
          has(ID1 "\\Hardware.NoClobber", "Tuning"), "no-clobber marker written");
    CHECK(!has(ID1 "\\Driver.NoClobber", "Plain"), "plain value has no marker");
    CHECK(is(ID1 "\\Driver", "Mode", "1") && is(ID1 "\\Driver", "", "default") && is(ID1 "\\Driver\\Sub\\Deep", "Low", "x"),
          "marked values stay where older hosts read them");
    CHECK(strstr(lastSummary(), "Function 0 for 0; no-clobber 5\n") != NULL, "summary counts the no-clobber values");

    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1") KEEP("MODE", "2")), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && is(ID1 "\\Driver", "Mode", "1"), "plain then marked stays plain");
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1") KEEP("Mode", "2")), NULL), "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && is(ID1 "\\Driver", "Mode", "1"), "the first of two marked lines decides");
    fresh();
    CHECK(!install(SIMPLE("HKR,,Mode,4\r\n" KEEP("Mode", "2")), NULL), "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && is(ID1 "\\Driver", "Mode", "2"), "marked after a deletion is written");
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1") PLAIN("mode", "2")), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && is(ID1 "\\Driver", "Mode", "2"), "marked then plain ends plain");
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1") "HKR,,Mode,4\r\n"), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && !has(ID1 "\\Driver", "Mode"), "marked then deleted ends plain");
    fresh();
    CHECK(!install(SIMPLE("HKR,A\\B,Mode,2,1\r\nHKR,a\\\\b\\,MODE,,2\r\n"), NULL), "install succeeds");
    CHECK(!has(ID1 "\\Driver.NoClobber\\A\\B", "Mode"), "case-folded names are one");
    CHECK(is(ID1 "\\Driver\\A\\B", "Mode", "2"), "one path for every spelling");
    CHECK(keyAt(ID1 "\\Driver\\A") && !childOf(keyAt(ID1 "\\Driver\\A"), ""), "no key without a name");
    /* 5Ch as the second byte of a character, at the end and inside. */
    {
        static const char *const path[] = { "Q\x83\x5C", "\x83\x5C\\Sub" };
        int k;
        for (k = 0; k < 2; ++k) {
            fresh();
            wantedPath = path[k];
            sawPath = 0;
            CHECK(!install(k ? SIMPLE("HKR,\x83\x5C\\Sub,Mode,,2\r\n") : SIMPLE("HKR,Q\x83\x5C,Mode,,1\r\n"), NULL), "install succeeds");
            CHECK(sawPath, "a character's second byte is no separator");
        }
        wantedPath = NULL;
    }
    /* The other way round, with a leading backslash: the marker too. */
    fresh();
    CHECK(!install(INF_TEXT(ONE, "R", "H", "[R]\r\nHKR,A\\B,Mode,4\r\nHKR,\\a\\\\b\\\\,Mode,2,2\r\nHKR,\\,Root,2,r\r\n"
                                          "[H]\r\nHKR,H\\\\K,Mode,2,3\r\n"), NULL), "install succeeds");
    CHECK(is(ID1 "\\Driver\\A\\B", "Mode", "2") && is(ID1 "\\Hardware\\H\\K", "Mode", "3") && is(ID1 "\\Driver", "Root", "r"),
          "one path for every spelling");
    CHECK(has(ID1 "\\Driver.NoClobber\\A\\B", "Mode") && has(ID1 "\\Hardware.NoClobber\\H\\K", "Mode") &&
          has(ID1 "\\Driver.NoClobber", "Root"), "one path for every marker");
    put(NODE "\\A\\B", "Mode", "user");
    replay(ID1);
    CHECK(is(NODE "\\A\\B", "Mode", "user"), "a marker is found where its value is");

    /* AddReg=B,A with [A] above [B]: A's line is the last. */
    fresh();
    CHECK(!install(INF_TEXT(ONE, "B,A", "", "[A]\r\n" PLAIN("Mode", "a") "[B]\r\n" PLAIN("Mode", "b")), NULL), "install succeeds");
    CHECK(is(ID1 "\\Driver", "Mode", "a"), "directive order decides");
    fresh();
    CHECK(!install(INF_TEXT(ONE, "B,A", "", "[A]\r\n" KEEP("Mode", "a") "[B]\r\n" PLAIN("Mode", "b")), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && is(ID1 "\\Driver", "Mode", "b"), "plain then marked stays plain");

    /* Two INFs: across them, and two names of one ID. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), SIMPLE(KEEP("Mode", "2"))), "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && is(ID1 "\\Driver", "Mode", "2"), "plain then marked ends marked");
    fresh();
    CHECK(!install(SIMPLE(KEEP("One", "1")), SIMPLE(KEEP("Two", "2"))), "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "One") && has(ID1 "\\Driver.NoClobber", "Two") &&
          is(ID1 "\\Driver", "One", "1") && is(ID1 "\\Driver", "Two", "2"), "two INFs keep both markers");
    fresh();
    CHECK(!install(INF_TEXT("A\\B", "R", "", "[R]\r\n" KEEP("Mode", "1")),
                   INF_TEXT("A#B", "R", "", "[R]\r\n" PLAIN("Mode", "2"))), "install succeeds");
    CHECK(!keyAt(DRIVERS "Demo\\AddReg\\A#B\\Driver.NoClobber") && is(DRIVERS "Demo\\AddReg\\A#B\\Driver", "Mode", "2"),
          "mapped IDs share lines");
    fresh();
    CHECK(!install(INF_TEXT("A\\B", "R", "", "[R]\r\n" PLAIN("Mode", "1")),
                   INF_TEXT("A#B", "R", "", "[R]\r\n" KEEP("Mode", "2"))), "install succeeds");
    CHECK(has(DRIVERS "Demo\\AddReg\\A#B\\Driver.NoClobber", "Mode"), "mapped IDs share lines");
}

static void phaseOrder(void)
{
    fresh();
    CHECK(!install(SIMPLE(KEEP("Old", "1") KEEP("Mode", "1")), NULL), "install succeeds");
    order = lastMarker = firstValue = lastValue = firstUnmark = 0;
    afterWrite = ordering;
    CHECK(!install(SIMPLE(PLAIN("Old", "1") KEEP("Mode", "1") KEEP("New", "1")), NULL), "install succeeds");
    CHECK(lastMarker && firstValue && lastMarker < firstValue, "first-time marker precedes value");
    CHECK(firstUnmark && lastValue < firstUnmark, "no marker removed before the last value");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && has(ID1 "\\Driver.NoClobber", "New") &&
          !has(ID1 "\\Driver.NoClobber", "Old"), "the sweep takes the stale marker only");
}

static void namesOutside(void)
{
    KEY *key;
    fresh();
    CHECK(!install(SIMPLE("HKR,,M\xf6" "de,2,1\r\nHKR,S\xf6,Mode,2,1\r\n"), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && has(ID1 "\\Driver", "M\xf6" "de"), "non-ASCII no-clobber imported plain");
    CHECK(strstr(printed, "value \"M\\xF6de\"") && strstr(printed, "subkey \"S\\xF6\""), "the unmarked names are told");
    fresh();
    CHECK(!install(SIMPLE("HKR,,Mode?,2,1\r\n"), NULL), "install succeeds");
    CHECK(!keyAt(ID1 "\\Driver.NoClobber") && is(ID1 "\\Driver", "Mode?", "1"), "question mark imported plain");
    CHECK(strstr(printed, "value \"Mode?\"") != NULL, "the unmarked names are told");

    /* Told once for a section that several hardware IDs share. */
    fresh();
    CHECK(!install(INF_TEXT(ONE "," ONE "&REV_1", "R", "", "[R]\r\nHKR,,Mode?,2,1\r\n"), NULL), "install succeeds");
    {
        const char *first = strstr(printed, "Mode?");
        CHECK(first && !strstr(first + 1, "Mode?"), "an unmarked name is told once");
    }

    /* Stored markers outside the set stay; the stale one beside them goes. */
    fresh();
    put(ID1 "\\Driver.NoClobber", "Mode?", "1");
    put(ID1 "\\Driver.NoClobber\\S\xf6", "Mode", "1");
    put(ID1 "\\Driver.NoClobber", "Stale", "1");
    CHECK(install(SIMPLE(PLAIN("Mode", "1")), NULL) == 0, "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode?") && has(ID1 "\\Driver.NoClobber\\S\xf6", "Mode"), "outside marker left");
    CHECK(strstr(printed, "is left under " ID1) != NULL, "outside marker told");
    CHECK(!has(ID1 "\\Driver.NoClobber", "Stale"), "stale marker swept");
    fresh();
    addValue(madeKey(ID1 "\\Driver.NoClobber"), "Speed\x01", "Speed");       /* seen as an ASCII name it is not */
    CHECK(install(SIMPLE(PLAIN("Mode", "1")), NULL) == 0, "install succeeds");
    CHECK(has(ID1 "\\Driver.NoClobber", "Speed\x01") && strstr(printed, "is left under " ID1), "look-alike marker left");

    /* A genuine marker and a look-alike of the same name: neither is touched
     * and the install says so. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    addValue(madeKey(ID1 "\\Driver.NoClobber"), "Mode\x01", "Mode");
    CHECK(install(SIMPLE(PLAIN("Mode", "1")), NULL) == 1, "ambiguous names fail the install");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && has(ID1 "\\Driver.NoClobber", "Mode\x01"), "ambiguous names are left");
    CHECK(strstr(printed, "ambiguous marker names under " ID1 "; remove the marker key by hand and run the install again") != NULL,
          "ambiguous names are told");
    /* The same for marker subkeys. */
    fresh();
    CHECK(!install(SIMPLE("HKR,Sub,Mode,2,1\r\n"), NULL), "install succeeds");
    key = addKey(madeKey(ID1 "\\Driver.NoClobber"), "Sub\x01", "Sub");
    addValue(key, "Mode", "Mode");
    CHECK(install(SIMPLE("HKR,Sub,Mode,,1\r\n"), NULL) == 1, "ambiguous names fail the install");
    CHECK(has(ID1 "\\Driver.NoClobber\\Sub", "Mode") && has(ID1 "\\Driver.NoClobber\\Sub\x01", "Mode"),
          "ambiguous names are left");
    /* A marker name longer than any INF gives is not HOSTCTL's. */
    fresh();
    {
        char name[256];
        memset(name, 'n', 255);
        name[255] = 0;
        put(ID1 "\\Driver.NoClobber\\Sub", name, "1");
        put(ID1 "\\Driver.NoClobber\\Gone", "Mode", "1");
        CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
        CHECK(!keyAt(ID1 "\\Driver.NoClobber"), "emptied marker keys go");
    }
}

/* ------------------------------------------------------ failures injected */
static void failing(void)
{
    static char after[65536], clean[65536];
    static const char old[] = SIMPLE(KEEP("Mode", "1") KEEP("A", "1") KEEP("B", "1") PLAIN("Plain", "1"));
    static const char newer[] = SIMPLE(KEEP("Mode", "2") KEEP("First", "2") "HKR,Sub,Last,2,2\r\n" PLAIN("Plain", "2")
                                       PLAIN("A", "2") PLAIN("B", "2") "HKR,,Gone,4\r\n");
    static const char *const markers[] = { "First", "Last" };
    unsigned i;

    fresh();
    CHECK(!install(old, NULL) && !install(newer, NULL), "install succeeds");
    picture(clean);

    for (i = 0; i < 2; ++i) {
        fresh();
        CHECK(!install(old, NULL), "install succeeds");
        failOp = OP_SET;
        failKey = "Driver.NoClobber";
        failName = markers[i];
        printed[0] = 0;
        CHECK(install(newer, NULL) == 1, "failed marker write exits 1");
        CHECK(is(ID1 "\\Driver", "Mode", "1") && is(ID1 "\\Driver", "Plain", "1") && !has(ID1 "\\Driver", "First") &&
              !keyAt(ID1 "\\Driver\\Sub"), "failed marker write changes nothing");
        CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && has(ID1 "\\Driver.NoClobber", "A") &&
              has(ID1 "\\Driver.NoClobber", "B"), "failed marker write keeps the markers");
        CHECK(strstr(printed, "INF settings: 1 marker write(s) failed; no INF setting was changed, the driver files and "
                              "service values are installed; run the install again\n") && !strstr(printed, "installed Demo"),
              "failed marker write is told");
        CHECK(hostInstalls == 2 && fileCopies == 2 && has(DRIVERS "Demo", "ImagePath"), "failed marker write leaves the files in place");
        failOp = 0;
        CHECK(install(newer, NULL) == 0, "retry converges");
        picture(after);
        CHECK(!strcmp(after, clean), "retry converges");
    }
    /* The marker key itself cannot be made. */
    fresh();
    failOp = OP_CREATE;
    failKey = "PCI#VEN_1&DEV_1";
    failName = "Driver.NoClobber";
    CHECK(install(newer, NULL) == 1 && !keyAt(ID1 "\\Driver"), "failed marker write changes nothing");

    {
        static const struct { int op; const char *key, *name; } cases[] = {
            { OP_CREATE, "PCI#VEN_1&DEV_1", "Hardware" }, { OP_CREATE, "DEV_1\\Driver", "Sub" },
            { OP_SET, "DEV_1\\Driver", "Plain" }, { OP_DROP, "DEV_1\\Driver", "Gone" }
        };
        static const char withHardware[] = INF_TEXT(ONE, "R", "H", "[R]\r\n" KEEP("Mode", "2") "HKR,Sub,Last,,2\r\n" PLAIN("Plain", "2")
                                                    PLAIN("A", "2") PLAIN("B", "2") "HKR,,Gone,4\r\n" "[H]\r\n" PLAIN("H", "2"));
        for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
            fresh();
            CHECK(!install(old, NULL), "install succeeds");
            failOp = cases[i].op;
            failKey = cases[i].key;
            failName = cases[i].name;
            printed[0] = 0;
            CHECK(install(withHardware, NULL) == 1, "failed setting write exits 1");
            CHECK(has(ID1 "\\Driver.NoClobber", "Mode") && has(ID1 "\\Driver.NoClobber", "A") &&
                  has(ID1 "\\Driver.NoClobber", "B"), "failure suppresses sweep");
            CHECK(strstr(printed, "1 setting write(s) failed; no marker was removed; run the install again\n") != NULL,
                  "failed setting write is told");
            failOp = 0;
            CHECK(!install(withHardware, NULL) && !has(ID1 "\\Driver.NoClobber", "A"), "retry converges");
        }
    }

    /* Partway through the sweep: A goes, B cannot. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("A", "1") KEEP("B", "1") KEEP("Mode", "1")), NULL), "install succeeds");
    failOp = OP_DROP;
    failKey = "Driver.NoClobber";
    failName = "B";
    printed[0] = 0;
    CHECK(install(SIMPLE(PLAIN("A", "2") PLAIN("B", "2") KEEP("Mode", "2")), NULL) == 1, "partial sweep exits 1");
    CHECK(has(ID1 "\\Driver.NoClobber", "Mode"), "partial sweep keeps required");
    CHECK(!has(ID1 "\\Driver.NoClobber", "A") && has(ID1 "\\Driver.NoClobber", "B"), "partial sweep removes the rest");
    CHECK(strstr(printed, "the stale marker " ID1 "\\Driver.NoClobber\\B could not be removed; run the install again\n") != NULL,
          "partial sweep names the marker");
    failOp = 0;
    CHECK(!install(SIMPLE(PLAIN("A", "2") PLAIN("B", "2") KEEP("Mode", "2")), NULL) &&
          !has(ID1 "\\Driver.NoClobber", "B"), "retry converges");
    failOp = OP_ENUM;
    failKey = "Driver.NoClobber";
    failName = NULL;
    printed[0] = 0;
    CHECK(install(SIMPLE(PLAIN("Mode", "2")), NULL) == 1 && has(ID1 "\\Driver.NoClobber", "Mode") &&
          strstr(printed, "could not all be read or removed"), "unreadable markers fail the install");

    /* The template removal of a value that is not there is no failure. */
    fresh();
    CHECK(install(SIMPLE("HKR,,Gone,4\r\n"), NULL) == 0, "retry converges");
}

/* -------------------------------------------- replays during the import */
static int inPhase, overwritten, seededTwo, seededOne, replays;

static void replayAlways(int op, const char *path, const char *name)
{
    (void)op;
    (void)path;
    (void)name;
    ++replays;
    replay(ID1);
    if (!is(NODE, "Mode", "user")) overwritten = 1;
}

/* From the first value of the template on, so after phase A. */
static void replayAfterMarkers(int op, const char *path, const char *name)
{
    if (strstr(path, "\\AddReg\\") && strstr(path, ".NoClobber") && op == OP_SET) inPhase = 1;
    if (inPhase && !strstr(path, ".NoClobber")) replayAlways(op, path, name);
}

static void replaySeeds(int op, const char *path, const char *name)
{
    drop(NODE, "Mode");
    replayAlways(op, path, name);
    if (is(NODE, "Mode", "2")) seededTwo = 1;
    if (is(NODE, "Mode", "1")) seededOne = 1;
}

static void replaysDuring(void)
{
    STEP paused, late;

    /* Protected before and by the new INF, a deletion first. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1") PLAIN("Other", "1")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    overwritten = replays = 0;
    afterWrite = replayAlways;
    CHECK(!install(SIMPLE("HKR,,Mode,4\r\n" KEEP("Mode", "3") PLAIN("Other", "2")), NULL), "install succeeds");
    CHECK(!overwritten && replays > 4, "G2 value never overwritten");

    /* Protected for the first time. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    overwritten = replays = inPhase = 0;
    afterWrite = replayAfterMarkers;
    CHECK(!install(SIMPLE(KEEP("Mode", "2") PLAIN("Other", "2")), NULL), "install succeeds");
    CHECK(!overwritten && replays > 1, "first-time value kept after phase A");
    afterWrite = NULL;
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "marked value kept after the install");

    /* A replay stopped after it found no marker key, and one after it found
     * no marker, both going on after the install: a first-time value may be
     * copied once more, one protected before is not. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1") KEEP("Old", "1")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    put(NODE, "Old", "user");
    stepRead(&paused, ID1, 0, "", "Mode", 0);
    stepRead(&late, ID1, 0, "", "Mode", 1);
    {
        STEP old;
        stepRead(&old, ID1, 0, "", "Old", 1);
        CHECK(!install(SIMPLE(KEEP("Mode", "2") KEEP("Old", "2")), NULL), "install succeeds");
        stepTarget(&old);
        stepWrite(&old);
        CHECK(is(NODE, "Old", "user"), "G2 value never overwritten");
    }
    stepTarget(&paused);
    stepWrite(&paused);
    CHECK(is(NODE, "Mode", "1"), "a replay that found no marker key copies once");
    put(NODE, "Mode", "user");
    stepTarget(&late);
    stepWrite(&late);
    CHECK(is(NODE, "Mode", "1"), "a replay that found no marker copies once");
    put(NODE, "Mode", "user");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "marked value kept after the install");

    /* The same replay ending during a second install: the stated limit. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    stepRead(&paused, ID1, 0, "", "Mode", 1);
    CHECK(!install(SIMPLE(KEEP("Mode", "2")), NULL), "install succeeds");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "marked value kept after the install");
    CHECK(!install(SIMPLE(KEEP("Mode", "3")), NULL), "install succeeds");
    stepTarget(&paused);
    stepWrite(&paused);
    CHECK(is(NODE, "Mode", "1"), "a replay older than both installs copies once");
}

static void between(int op, const char *path, const char *name)
{
    /* The last marker is written, no value yet. */
    if (op == OP_SET && strstr(path, "Driver.NoClobber") && !strcmp(name, "Mode")) replay(ID1);
}

static void seeding(void)
{
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
    afterWrite = between;
    CHECK(!install(SIMPLE(KEEP("Mode", "2")), NULL), "install succeeds");
    afterWrite = NULL;
    CHECK(is(NODE, "Mode", "1"), "a replay before the values seeds the old one");
    replay(ID1);
    CHECK(is(NODE, "Mode", "1"), "a seeded value is kept");
    drop(NODE, "Mode");
    replay(ID1);
    CHECK(is(NODE, "Mode", "2"), "a deleted value is seeded again");

    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "0")), NULL), "install succeeds");
    seededOne = seededTwo = replays = 0;
    afterWrite = replaySeeds;
    CHECK(!install(SIMPLE(PLAIN("Mode", "1") PLAIN("Mode", "2") PLAIN("Mode", "3")), NULL), "install succeeds");
    afterWrite = NULL;
    CHECK(!seededOne && !seededTwo && replays, "no intermediate value seeded");
    drop(NODE, "Mode");
    replay(ID1);
    CHECK(is(NODE, "Mode", "3"), "a deleted value is seeded again");
}

/* --------------------------------------------------------- the one writer */
static int secondResult, secondRan;
static INFHELD secondHeld;

static void secondInstall(int op, const char *path, const char *name)
{
    static char before[65536], after[65536];
    int copies = fileCopies, installs = hostInstalls;
    static char ids[] = "X\0";
    IDLIST list = { ids, 2, 3 };
    (void)op;
    (void)path;
    (void)name;
    if (secondRan) return;
    secondRan = 1;
    picture(before);
    printed[0] = 0;
    secondResult = installHeld(argvInstall, &secondHeld, &list, 0);
    picture(after);
    CHECK(secondResult == 2, "second install waits");
    CHECK(!strcmp(before, after) && copies == fileCopies && installs == hostInstalls, "timeout changes nothing");
    CHECK(strstr(printed, "install: another install is writing hosted driver settings; nothing was changed\n") != NULL,
          "the timeout is told");
}

static void oneWriter(void)
{
    fresh();
    mutexOther = 1;
    CHECK(install(SIMPLE(PLAIN("Mode", "1")), NULL) == 2, "second install waits");
    CHECK(!machine.child && !hostInstalls && !fileCopies && !dataFiles, "timeout changes nothing");
    CHECK(removeDriver("Demo") == 2 && strstr(printed, "remove: another install"), "remove waits too");
    mutexOther = 0;
    fresh();
    mutexFails = 1;
    CHECK(install(SIMPLE(PLAIN("Mode", "1")), NULL) == 2 && !machine.child && !hostInstalls, "no mutex, no install");
    CHECK(strstr(printed, "cannot be taken, error 5; nothing was changed") != NULL, "no mutex is told");
    mutexFails = 0;
    fresh();
    mutexAbandoned = 1;
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "an abandoned mutex is taken");
    mutexAbandoned = 0;

    fresh();
    secondRan = 0;
    hold(SIMPLE(KEEP("Mode", "1")), NULL);
    secondHeld = held;
    afterWrite = secondInstall;
    CHECK(installNow() == 0 && secondRan, "second install waits");
    afterWrite = NULL;
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    CHECK(!removeDriver("Demo") && !keyAt(DRIVERS "Demo") && !mutexHeld && !mutexHandles, "remove takes the markers too");
    CHECK(removeDriver("a\\b") == 2, "remove refuses a path");
}

/* An older kit's import: values only, no mutex and no markers. */
static void mixedVersions(void)
{
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    put(ID1 "\\Driver", "Mode", "old kit");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "a marker outlives an older install");
    CHECK(!install(SIMPLE(PLAIN("Mode", "3")), NULL) && !keyAt(ID1 "\\Driver.NoClobber"), "the next install sweeps it");
    replay(ID1);
    CHECK(is(NODE, "Mode", "3"), "a plain value is put back");
}

/* -------------------------------------------------------- the consumer rule */
static int kept(const char *subkey, const char *name)
{
    int before = openHandles, result;
    infRegFailCount = 0;
    result = hcSettingKept(&infRegistry, HOST_KEY "\\Drivers", NODE, subkey, name);
    CHECK(before == openHandles, "the rule closes its keys");
    return result == HC_SETTING_KEPT;
}

/* What a rule that read the installed INF, or the stack's drivers alone,
 * would go by; the altered copies use them. */
static int infNames(const char *name)
{
    char field[64];
    int i;
    sprintf(field, ",%.60s,", name);
    for (i = 0; i < held.count; ++i) {
        size_t k;
        for (k = 0; k < held.inf[i].doc.count; ++k) if (strstr(held.inf[i].doc.line[k], field)) return 1;
    }
    return 0;
}
static int inStack(const char *driver) { return infSameName(driver, "Demo"); }

static void consumer(void)
{
    STEP paused;
    CHECK(inStack("demo") && !infNames("nothing"), "the test's own helpers");

    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    CHECK(!kept("", "Mode"), "absent value is not known");
    replay(ID1);
    CHECK(kept("", "Mode") && kept("", "MODE") && !kept("", "Speed") && !kept("Sub", "Mode"), "marked value is kept");

    /* A value the current INF no longer names stays in the template. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
    CHECK(!install(SIMPLE(PLAIN("Other", "1")), NULL), "install succeeds");
    driverName = "Filter";
    CHECK(!install(SIMPLE(KEEP("Speed", "2")), NULL), "install succeeds");
    put(DRIVERS "Filter\\AddReg\\PCI#VEN_1&DEV_1\\Driver", "Mode", "2");
    put(DRIVERS "Filter\\AddReg\\PCI#VEN_1&DEV_1\\Driver.NoClobber", "Mode", "1");
    put(NODE, "Mode", "user");
    CHECK(!kept("", "Mode"), "omitted value is not kept");
    replay(DRIVERS "Filter\\AddReg\\PCI#VEN_1&DEV_1");
    replay(ID1);
    CHECK(is(NODE, "Mode", "1"), "the omitted value is put back");

    /* A filter-only template of a driver in no stack is replayed too. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    driverName = "Unused";
    CHECK(!install(INF_TEXT("PCI\\CC_0C0320", "R", "", "[R]\r\n" PLAIN("Mode", "9")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    CHECK(!kept("", "Mode"), "unattached filter template overwrites");
    replay(DRIVERS "Unused\\AddReg\\PCI#CC_0C0320");
    replay(ID1);
    CHECK(is(NODE, "Mode", "9"), "the filter's plain value is put back");

    /* An unrelated driver's plain value: not told apart, so not known. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1")), NULL), "install succeeds");
    driverName = "Else";
    CHECK(!install(INF_TEXT("PCI\\VEN_9&DEV_9", "R", "", "[R]\r\n" PLAIN("Mode", "9")), NULL), "install succeeds");
    put(NODE, "Mode", "user");
    CHECK(!kept("", "Mode"), "an unrelated plain value is not known");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "the replay keeps it all the same");

    /* A key that cannot be read. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Mode", "1") "HKR,Sub,Other,,1\r\n"), NULL), "install succeeds");
    replay(ID1);
    CHECK(kept("", "Mode"), "marked value is kept");
    failOp = OP_ENUM;
    failKey = "Driver\\Sub";
    failName = NULL;
    CHECK(!kept("", "Mode"), "incomplete scan is not known");
    failOp = 0;
    addValue(madeKey(ID1 "\\Driver"), "Speed\x01", "Speed");
    CHECK(!kept("", "Mode"), "a value that cannot be told is not known");

    /* Names whose folding only the registry knows. The setting's own: one
     * template marks it in one case, another has it plain in the other. */
    fresh();
    put(ID1 "\\Driver", "\xe9", "1");
    put(ID1 "\\Driver.NoClobber", "\xe9", "1");
    put(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1\\Driver", "\xc9", "9");
    put(NODE, "\xe9", "user");
    CHECK(!kept("", "\xe9") && !kept("", "\xc9"), "a setting outside ASCII is not known");
    replay(ID1);
    replay(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1");
    CHECK(is(NODE, "\xe9", "9"), "the plain value of the other case is put back");
    CHECK(!kept("S\xe9", "Mode") && !kept("", "Mode?"), "a setting outside ASCII is not known");
    /* A template's name outside the set that is the setting's to the registry. */
    fresh();
    CHECK(!install(SIMPLE(KEEP("Pipe", "1") "HKR,Pin\\X,Mode,2,1\r\n"), NULL), "install succeeds");
    replay(ID1);
    CHECK(kept("", "Pipe") && kept("Pin\\X", "Mode") && kept("\\pin\\\\x", "Mode"), "marked value is kept");
    put(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1\\Driver", "P\xfdpe", "9");
    CHECK(!kept("", "Pipe"), "a stored value outside ASCII is not known");
    CHECK(kept("Pin\\X", "Mode"), "a name that cannot be the setting's does not count");
    put(NODE, "Pipe", "user");
    replay(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1");
    CHECK(is(NODE, "Pipe", "9"), "the registry takes the two for one");
    drop(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1\\Driver", "P\xfdpe");
    put(DRIVERS "Else\\AddReg\\PCI#VEN_1&DEV_1\\Driver\\P\xfdn\\X", "Mode", "9");
    CHECK(kept("", "Pipe") && !kept("Pin\\X", "Mode"), "a stored subkey outside ASCII is not known");
    CHECK(kept("", "Pipe"), "a name that cannot be the setting's does not count");
    fresh();
    CHECK(!install(SIMPLE("HKR,Pin\\X,Mode,2,1\r\n"), NULL), "install succeeds");
    replay(ID1);
    put(ID1 "\\Driver\\Pine\\\xd7", "Mode", "9");
    CHECK(kept("Pin\\X", "Mode"), "a name that cannot be the setting's does not count");
    put(ID1 "\\Driver\\Pin\\\xd7", "Mode", "9");
    CHECK(!kept("Pin\\X", "Mode"), "a stored subkey outside ASCII is not known");

    /* Two parts, one destination. */
    fresh();
    CHECK(!install(INF_TEXT(ONE, "R", "H", "[R]\r\nHKR,Device Parameters,Mode,2,1\r\n[H]\r\n" PLAIN("Mode", "9")), NULL), "install succeeds");
    put(NODEHW, "Mode", "user");
    CHECK(!kept("Device Parameters", "Mode"), "hardware part overwrites driver part");
    replay(ID1);
    CHECK(is(NODEHW, "Mode", "9"), "the hardware part's plain value ends in the key");
    CHECK(!install(INF_TEXT(ONE, "R", "H", "[R]\r\nHKR,Device Parameters,Mode,2,1\r\n[H]\r\n" KEEP("Mode", "9")), NULL), "install succeeds");
    put(NODEHW, "Mode", "user");
    CHECK(kept("Device Parameters", "Mode"), "marked value is kept");
    replay(ID1);
    CHECK(is(NODEHW, "Mode", "user"), "a value both parts mark is kept");

    /* A replay that read the marker as missing, going on after the scan. */
    fresh();
    CHECK(!install(SIMPLE(PLAIN("Mode", "1")), NULL), "install succeeds");
    replay(ID1);
    stepRead(&paused, ID1, 0, "", "Mode", 1);
    CHECK(!install(SIMPLE(KEEP("Mode", "2")), NULL), "install succeeds");
    CHECK(kept("", "Mode"), "marked value is kept");
    put(NODE, "Mode", "user");
    stepTarget(&paused);
    stepWrite(&paused);
    CHECK(is(NODE, "Mode", "1"), "a replay older than the marker copies once");
    put(NODE, "Mode", "user");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user") && kept("", "Mode"), "marked value is kept");

    /* A replay that started after the scan and found the value missing,
     * stopped before its write: the rule had not promised the first write,
     * which is lost, and does once the value is there. */
    drop(NODE, "Mode");
    CHECK(!kept("", "Mode"), "absent value is not known");
    stepRead(&paused, ID1, 0, "", "Mode", 1);
    stepTarget(&paused);
    put(NODE, "Mode", "user");
    stepWrite(&paused);
    CHECK(is(NODE, "Mode", "2"), "the first write to an absent value can be lost");
    CHECK(kept("", "Mode"), "marked value is kept");
    stepRead(&paused, ID1, 0, "", "Mode", 1);
    stepTarget(&paused);
    put(NODE, "Mode", "user");
    stepWrite(&paused);
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "a present value is kept whenever the replay started");

    /* One under way since before the scan, which found the value missing. */
    drop(NODE, "Mode");
    stepRead(&paused, ID1, 0, "", "Mode", 1);
    stepTarget(&paused);
    replay(ID1);
    CHECK(kept("", "Mode"), "marked value is kept");
    put(NODE, "Mode", "user");
    stepWrite(&paused);
    CHECK(is(NODE, "Mode", "2"), "a replay under way at the scan copies once");
    put(NODE, "Mode", "user");
    replay(ID1);
    CHECK(is(NODE, "Mode", "user"), "marked value is kept");
}

/* An INF of the size the xHCI driver's has. */
static void large(void)
{
    static char text[20000];
    char *p = text;
    int i, ids = INF_MODELS > 100 ? 157 : 20;
    p += sprintf(p, "[Manufacturer]\r\nM=Models\r\n[Models]\r\n");
    for (i = 0; i < ids; ++i) p += sprintf(p, "D=Main,PCI\\VEN_1&DEV_%d\r\n", i);
    p += sprintf(p, "D=Other,PCI\\VEN_1&DEV_3\r\n[Main]\r\nAddReg=R\r\n[Other]\r\nAddReg=O\r\n[O]\r\nHKR,,V1,,plain\r\n[R]\r\n");
    for (i = 0; i < 56; ++i) p += sprintf(p, "HKR,,V%d,2,x\r\n", i);
    fresh();
    CHECK(!install(text, NULL), "install succeeds");
    CHECK(has(DRIVERS "Demo\\AddReg\\PCI#VEN_1&DEV_4\\Driver.NoClobber", "V1") &&
          !has(DRIVERS "Demo\\AddReg\\PCI#VEN_1&DEV_3\\Driver.NoClobber", "V1") &&
          has(DRIVERS "Demo\\AddReg\\PCI#VEN_1&DEV_3\\Driver.NoClobber", "V2") &&
          is(DRIVERS "Demo\\AddReg\\PCI#VEN_1&DEV_3\\Driver", "V1", "plain"), "a large INF is marked the same way");
}

/* Which drivers install connects to WinMM, and when that is taken back. */
#define MEDIA(class) "[Version]\r\nClass=" class "\r\n[Manufacturer]\r\nM=Models\r\n[Models]\r\nD=Main," ONE "\r\n[Main]\r\n"
static int installNone(int noWinmm)
{
    int result, files = held.count;
    held.count = 0;
    held.noWinmm = noWinmm;
    result = installNow();
    held.count = files;
    held.noWinmm = 0;
    return result;
}
static void soundDrivers(void)
{
    registered = released = 0;
    hold(MEDIA("Net"), NULL);
    CHECK(!installNow() && !registered && !has(DRIVERS "Demo", "WinMM"), "another class is not connected");
    released = 0;
    hold(MEDIA("Net"), MEDIA("mEDIA"));
    CHECK(!installNow() && registered == 1 && has(DRIVERS "Demo", "WinMM"), "a sound driver is marked and connected");
    registerResult = 3;
    CHECK(installNow() == 3 && registered == 2 && has(DRIVERS "Demo", "WinMM"), "install tells of no connection");
    registerResult = 0;
    CHECK(!installNone(0) && registered == 2 && has(DRIVERS "Demo", "WinMM"), "hardware IDs alone change nothing");
    driverName = "Other";
    hold(MEDIA("MEDIA"), NULL);
    CHECK(!installNow() && registered == 3, "a second sound driver");
    CHECK(!removeDriver("Other") && !released, "one is still there");
    CHECK(!removeDriver("Demo") && released == 1, "the last one takes the connection back");
    driverName = "Demo";
    hold(MEDIA("MEDIA"), NULL);
    CHECK(!installNow() && registered == 4, "a sound driver again");
    held.noWinmm = 1;
    CHECK(!installNow() && registered == 4 && !has(DRIVERS "Demo", "WinMM") && released == 2, "/nowinmm connects nothing and takes back");
    held.noWinmm = 0;
    CHECK(!installNow() && !installNone(1) && !has(DRIVERS "Demo", "WinMM"), "/nowinmm without an INF");
    CHECK(released == 3, "/nowinmm without an INF takes back");
    CHECK(!removeDriver("Demo") && released == 4, "what an earlier install made goes too");
}

int main(void)
{
    summary = tmpfile();
    if (!summary) return 1;
    effectiveLines();
    phaseOrder();
    longData();
    lineFlags();
    namesOutside();
    failing();
    replaysDuring();
    seeding();
    oneWriter();
    mixedVersions();
    consumer();
    large();
    fresh();
    soundDrivers();
    printf("%s: hostctl_template_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
